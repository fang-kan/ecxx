#include "text/resource_manifest.h"

#include "common/file_io.h"
#include "common/json.h"
#include "common/text_util.h"

#include <cstdio>

namespace ecxx::text {
namespace {

using common::json::Value;

std::string normalize_slashes(std::string_view text) {
    std::string result(text);
    for (char& ch : result) {
        if (ch == '\\') ch = '/';
    }
    return result;
}

// `kind` 允许大小写混写；其它值按原样保留在诊断里。
std::string normalize_kind(std::string_view kind) {
    std::string result(kind);
    for (char& ch : result) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return result;
}

std::string string_field(const Value& object, std::string_view key,
                         bool& present) {
    present = false;
    const Value* value = object.find(key);
    if (value == nullptr || !value->is_string()) return {};
    present = true;
    if (key == "file") return normalize_slashes(value->as_string());
    return value->as_string();
}

bool bool_field(const Value& object, std::string_view key, bool& present) {
    present = false;
    const Value* value = object.find(key);
    if (value == nullptr) return false;
    present = true;
    if (value->is_bool()) return value->as_bool();
    if (value->is_string()) {
        const std::string& text = value->as_string();
        return text == "是" || text == "true" || text == "True" || text == "1";
    }
    if (value->is_number()) return value->as_int64() != 0;
    return false;
}

ResourceManifestEntry parse_entry(std::string_view name, const Value& object) {
    ResourceManifestEntry entry;
    entry.name = std::string(name);
    bool present = false;
    entry.file = string_field(object, "file", entry.has_file);
    entry.kind = normalize_kind(string_field(object, "kind", present));
    entry.has_kind = present && !entry.kind.empty();
    entry.type = string_field(object, "type", present);
    entry.encoding = string_field(object, "encoding", present);
    entry.sha256 = string_field(object, "sha256", present);
    if (const Value* size = object.find("size");
        size != nullptr && size->is_number() && size->as_int64() >= 0) {
        entry.size = static_cast<std::uint64_t>(size->as_int64());
        entry.has_size = true;
    }
    entry.is_public = bool_field(object, "public", entry.has_public);
    if (!entry.has_public) {
        entry.is_public = bool_field(object, "公开", entry.has_public);
    }
    if (!entry.has_public) {
        entry.is_public = bool_field(object, "IsPublic", entry.has_public);
    }
    entry.remark = string_field(object, "remark", entry.has_remark);
    if (!entry.has_remark) {
        entry.remark = string_field(object, "备注", entry.has_remark);
    }
    if (!entry.has_remark) {
        entry.remark = string_field(object, "Comment", entry.has_remark);
    }
    return entry;
}

}  // namespace

const ResourceManifestEntry* ResourceManifest::find(
    std::string_view name) const {
    const auto found = index.find(name);
    if (found == index.end()) return nullptr;
    return &entries[found->second];
}

common::Result<ResourceManifest> parse_resource_manifest(
    std::string_view json, std::string_view relative_path) {
    auto parsed = common::json::parse(json);
    if (!parsed.ok()) {
        return common::Status::failure(
            std::string(relative_path) + " 解析失败: " +
            parsed.status().to_string());
    }
    const Value& root = parsed.value();
    if (!root.is_object()) {
        return common::Status::failure(std::string(relative_path) +
                                       " 根节点不是对象");
    }
    ResourceManifest manifest;
    manifest.present = true;
    manifest.relative_path = std::string(relative_path);

    const Value* resources = nullptr;
    const Value* schema = root.find("schema");
    if (schema != nullptr && schema->is_string()) {
        if (schema->as_string() != kResourceManifestSchema) {
            return common::Status::failure(
                std::string(relative_path) + " 不支持的 schema: " +
                schema->as_string());
        }
        manifest.structured = true;
        resources = root.find("resources");
        if (resources == nullptr || !resources->is_object()) {
            return common::Status::failure(
                std::string(relative_path) + " 缺少 resources 对象");
        }
    }

    if (resources != nullptr) {
        for (const auto& [name, value] : resources->members()) {
            if (!value.is_object()) {
                return common::Status::failure(
                    std::string(relative_path) + " 资源条目「" + name +
                    "」不是对象");
            }
            if (manifest.index.find(name) != manifest.index.end()) {
                return common::Status::failure(
                    std::string(relative_path) + " 资源名重复: " + name);
            }
            ResourceManifestEntry entry = parse_entry(name, value);
            if (entry.has_kind && entry.kind != "binary" &&
                entry.kind != "text") {
                return common::Status::failure(
                    std::string(relative_path) + " 资源「" + name +
                    "」kind 非法: " + entry.kind +
                    "（应为 binary 或 text）");
            }
            manifest.index.emplace(name, manifest.entries.size());
            manifest.entries.push_back(std::move(entry));
        }
    } else {
        // 旧 map：键即资源名，值只含备注/公开。
        for (const auto& [name, value] : root.members()) {
            if (!value.is_object()) {
                return common::Status::failure(
                    std::string(relative_path) + " 旧格式条目「" + name +
                    "」不是对象");
            }
            if (manifest.index.find(name) != manifest.index.end()) continue;
            manifest.index.emplace(name, manifest.entries.size());
            manifest.entries.push_back(parse_entry(name, value));
        }
    }
    return manifest;
}

common::Result<ResourceManifest> load_resource_manifest(
    std::string_view project_dir) {
    const std::string path =
        common::path_join(project_dir, std::string(kResourceManifestRelativePath));
    if (!common::path_exists(path)) return ResourceManifest{};
    auto bytes = common::read_all(path);
    if (!bytes.ok()) {
        return common::Status::failure("读取 " +
                                       std::string(kResourceManifestRelativePath) +
                                       " 失败: " + bytes.status().to_string());
    }
    const std::vector<std::uint8_t>& data = bytes.value();
    std::string_view text(reinterpret_cast<const char*>(data.data()),
                          data.size());
    if (text.size() >= 3 && static_cast<std::uint8_t>(text[0]) == 0xEF &&
        static_cast<std::uint8_t>(text[1]) == 0xBB &&
        static_cast<std::uint8_t>(text[2]) == 0xBF) {
        text.remove_prefix(3);
    }
    return parse_resource_manifest(text, kResourceManifestRelativePath);
}

namespace {

bool unsafe_file_byte(unsigned char byte, std::size_t index,
                      std::size_t size) {
    if (byte < 0x20 || byte == 0x7F) return true;
    switch (byte) {
        case '%':
        case '\\':
        case '/':
        case ':':
        case '*':
        case '?':
        case '"':
        case '<':
        case '>':
        case '|':
            return true;
        case ' ':
            // 首尾空格在 Windows 上会被吞掉或截断。
            return index == 0 || index + 1 == size;
        case '.':
            return index + 1 == size;  // 末尾点
        default:
            return false;
    }
}

}  // namespace

std::string encode_resource_file_component(std::string_view name) {
    std::string result;
    result.reserve(name.size());
    char escaped[4];
    for (std::size_t i = 0; i < name.size(); ++i) {
        const unsigned char byte = static_cast<unsigned char>(name[i]);
        if (!unsafe_file_byte(byte, i, name.size())) {
            result.push_back(static_cast<char>(byte));
            continue;
        }
        std::snprintf(escaped, sizeof(escaped), "%%%02X", byte);
        result += escaped;
    }
    return result;
}

std::string decode_resource_file_component(std::string_view encoded) {
    const auto hex = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };
    std::string result;
    result.reserve(encoded.size());
    for (std::size_t i = 0; i < encoded.size(); ++i) {
        if (encoded[i] == '%' && i + 2 < encoded.size()) {
            const int high = hex(encoded[i + 1]);
            const int low = hex(encoded[i + 2]);
            if (high >= 0 && low >= 0) {
                result.push_back(static_cast<char>((high << 4) | low));
                i += 2;
                continue;
            }
        }
        result.push_back(encoded[i]);
    }
    return result;
}

std::string resource_file_name(std::string_view name,
                               std::string_view extension) {
    std::string encoded = encode_resource_file_component(name);
    if (encoded.empty()) encoded = "资源";
    encoded += extension;
    return encoded;
}

std::string binary_extension_for(std::span<const std::uint8_t> data) {
    const std::size_t n = data.size();
    if (n >= 8 && data[0] == 137 && data[1] == 80 && data[2] == 78 &&
        data[3] == 71) {
        return ".png";
    }
    if (n >= 4 && data[0] == 'G' && data[1] == 'I' && data[2] == 'F' &&
        data[3] == '8') {
        return ".gif";
    }
    if (n >= 2 && data[0] == 0xFF && data[1] == 0xD8) return ".jpg";
    if (n >= 2 && data[0] == 'B' && data[1] == 'M') return ".bmp";
    if (n >= 4 && data[0] == 0 && data[1] == 0 && data[2] == 1 &&
        data[3] == 0) {
        return ".ico";
    }
    if (n >= 12 && data[0] == 'R' && data[1] == 'I' && data[2] == 'F' &&
        data[3] == 'F' && data[8] == 'W' && data[9] == 'A' && data[10] == 'V' &&
        data[11] == 'E') {
        return ".wav";
    }
    if (n >= 3 && data[0] == 'I' && data[1] == 'D' && data[2] == '3') {
        return ".mp3";
    }
    if (n >= 2 && data[0] == 0xFF && data[1] == 0xFB) return ".mp3";
    if (n >= 4 && data[0] == 'M' && data[1] == 'T' && data[2] == 'h' &&
        data[3] == 'd') {
        return ".mid";
    }
    if (n >= 4 && data[0] == 'P' && data[1] == 'K' && data[2] == 0x03 &&
        data[3] == 0x04) {
        return ".zip";
    }
    if (n >= 4 && data[0] == '%' && data[1] == 'P' && data[2] == 'D' &&
        data[3] == 'F') {
        return ".pdf";
    }
    if (n >= 4 && data[0] == 'R' && data[1] == 'a' && data[2] == 'r' &&
        data[3] == '!') {
        return ".rar";
    }
    if (n >= 4 && data[0] == '7' && data[1] == 'z' && data[2] == 0xBC &&
        data[3] == 0xAF) {
        return ".7z";
    }
    if (n >= 2 && data[0] == 0x1F && data[1] == 0x8B) return ".gz";
    if (n >= 16 && data[0] == 'S' && data[1] == 'Q' && data[2] == 'L' &&
        data[3] == 'i') {
        return ".sqlite";
    }
    if (n >= 4 && data[0] == 'O' && data[1] == 'T' && data[2] == 'T' &&
        data[3] == 'O') {
        return ".otf";
    }
    if (n >= 4 && data[0] == 0 && data[1] == 1 && data[2] == 0 &&
        data[3] == 0) {
        return ".ttf";
    }
    if (n >= 4 && data[0] == 0 && data[1] == 'a' && data[2] == 's' &&
        data[3] == 'm') {
        return ".wasm";
    }
    return ".bin";
}

std::string binary_mime_for(std::string_view extension) {
    if (extension == ".png") return "image/png";
    if (extension == ".gif") return "image/gif";
    if (extension == ".jpg" || extension == ".jpeg") return "image/jpeg";
    if (extension == ".bmp") return "image/bmp";
    if (extension == ".ico") return "image/x-icon";
    if (extension == ".wav") return "audio/wav";
    if (extension == ".mp3") return "audio/mpeg";
    if (extension == ".mid") return "audio/midi";
    if (extension == ".zip") return "application/zip";
    if (extension == ".pdf") return "application/pdf";
    if (extension == ".rar") return "application/vnd.rar";
    if (extension == ".7z") return "application/x-7z-compressed";
    if (extension == ".gz") return "application/gzip";
    if (extension == ".sqlite") return "application/vnd.sqlite3";
    if (extension == ".ttf") return "font/ttf";
    if (extension == ".otf") return "font/otf";
    if (extension == ".wasm") return "application/wasm";
    return "application/octet-stream";
}

std::string lowercase_hex(std::string_view hex) {
    std::string result(hex);
    for (char& ch : result) {
        if (ch >= 'A' && ch <= 'F') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return result;
}

}  // namespace ecxx::text
