#include "text/form_json.h"

#include "common/file_io.h"
#include "common/hex.h"
#include "common/json.h"
#include "common/string_hash.h"
#include "libmeta/view.h"
#include "text/egrid_gridhead.h"
#include "text/form_font.h"
#include "text/form_list_values.h"
#include "text/iext3_pages.h"
#include "text/iext_listview_cols.h"
#include "text/window_property_probe_client.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecxx::text {

using ecxx::libmeta::LibMetadata;
using ecxx::libmeta::LibMetadataSet;
namespace {

using common::json::Value;

constexpr std::uint32_t kWindowTypeFallback = 0;
constexpr std::uint32_t kControlTagBase = 0x16000001u;
constexpr std::uint32_t kMenuTagBase = 0x26000001u;
constexpr std::size_t kUnknown28Size = 28;
constexpr std::size_t kTailSize = 4;
constexpr std::size_t kMenuMidTailSize = 4;
constexpr std::size_t kEntryHeaderSize = 20;

class Diagnostics {
public:
    Diagnostics(std::string file, std::vector<FormJsonDiagnostic>& out)
        : file_(std::move(file)), out_(out) {}

    void add(std::string path, std::string message) {
        push(std::move(path), std::move(message), true);
    }

    // 可回退诊断（`属性` 动态重建失败等）：t2e 继续并回退空扩展。
    void add_nonfatal(std::string path, std::string message) {
        push(std::move(path), std::move(message), false);
    }

    // 窗口图片引用硬错误（非法 id/缺文件/歧义）：parse_txt rc=3。
    void add_image(std::string path, std::string message) {
        FormJsonDiagnostic diagnostic;
        diagnostic.file = file_;
        diagnostic.path = std::move(path);
        diagnostic.message = std::move(message);
        diagnostic.fatal = true;
        diagnostic.image_error = true;
        out_.push_back(std::move(diagnostic));
    }

private:
    void push(std::string path, std::string message, bool fatal) {
        out_.push_back({file_, std::move(path), std::move(message), fatal});
    }

    std::string file_;
    std::vector<FormJsonDiagnostic>& out_;
};

std::string child_path(const std::string& base, std::string_view key) {
    if (base.empty()) return std::string(key);
    std::string path = base;
    path.push_back('.');
    path.append(key);
    return path;
}

std::string index_path(const std::string& base, std::size_t index) {
    return base + "[" + std::to_string(index) + "]";
}

bool is_hex_digit(char ch) {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') ||
           (ch >= 'A' && ch <= 'F');
}

std::uint8_t hex_value(char ch) {
    if (ch >= '0' && ch <= '9') return static_cast<std::uint8_t>(ch - '0');
    if (ch >= 'a' && ch <= 'f') {
        return static_cast<std::uint8_t>(ch - 'a' + 10);
    }
    return static_cast<std::uint8_t>(ch - 'A' + 10);
}

bool decode_hex(std::string_view text, std::vector<std::uint8_t>& out,
                std::string& error) {
    out.clear();
    if (text.size() % 2 != 0) {
        error = "hex 长度为奇数（" + std::to_string(text.size()) + "）";
        return false;
    }
    out.reserve(text.size() / 2);
    for (std::size_t i = 0; i < text.size(); i += 2) {
        if (!is_hex_digit(text[i]) || !is_hex_digit(text[i + 1])) {
            error = "hex 含非法字符，位置 " + std::to_string(i);
            out.clear();
            return false;
        }
        out.push_back(static_cast<std::uint8_t>(
            (hex_value(text[i]) << 4) | hex_value(text[i + 1])));
    }
    return true;
}

std::uint32_t read_le_u32(const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() < 4) return 0;
    return static_cast<std::uint32_t>(bytes[0]) |
           (static_cast<std::uint32_t>(bytes[1]) << 8) |
           (static_cast<std::uint32_t>(bytes[2]) << 16) |
           (static_cast<std::uint32_t>(bytes[3]) << 24);
}

// ---------- form.json `属性` → 支持库属性更新 ----------
//
// t2e 不写死任何控件属性名/类型字段表：属性名经 libmeta 属性表按名字匹配，
// UD 类型决定更新值的编码方式。与 form_render 的值映射互逆：
// Int32 接受 [-2^31, 2^32) 并按 u32 位模式还原；颜色/日期接受 0..0xFFFFFFFF；
// Text 为字符串；Bytes 为大写 hex；Font 为 LOGFONTA 字段对象。所有错误写
// 诊断并忽略该属性（不中断整批解析）。
//
// UD_*（D:\e\sdk\delphi\e.pas，UNIT_PROPERTY::m_shtType）与
// src/window/property_probe.cpp 的解释表一致。
constexpr std::uint32_t kUdPickSpecInt = 1000;
constexpr std::uint32_t kUdInt = 1001;
constexpr std::uint32_t kUdDouble = 1002;
constexpr std::uint32_t kUdBool = 1003;
constexpr std::uint32_t kUdDateTime = 1004;
constexpr std::uint32_t kUdText = 1005;
constexpr std::uint32_t kUdPickInt = 1006;
constexpr std::uint32_t kUdPickText = 1007;
constexpr std::uint32_t kUdEditPickText = 1008;
constexpr std::uint32_t kUdPic = 1009;
constexpr std::uint32_t kUdIcon = 1010;
constexpr std::uint32_t kUdCursor = 1011;
constexpr std::uint32_t kUdMusic = 1012;
constexpr std::uint32_t kUdFont = 1013;
constexpr std::uint32_t kUdColor = 1014;
constexpr std::uint32_t kUdColorTrans = 1015;
constexpr std::uint32_t kUdFileName = 1016;
constexpr std::uint32_t kUdColorBack = 1017;
constexpr std::uint32_t kUdTextExtra1018 = 1018;
constexpr std::uint32_t kUdTextExtra1019 = 1019;
constexpr std::uint32_t kUdTextExtra1020 = 1020;
constexpr std::uint32_t kUdOdbcConnect = 1021;
constexpr std::uint32_t kUdOdbcSelect = 1022;
constexpr std::uint32_t kUdImageList = 1023;
constexpr std::uint32_t kUdCustomize = 1024;

// ---------- 窗口声明资源目录 `资源/窗口资源/`（P0） ----------
//
// t2e 解析期扫描一次（非递归），建 id(stem) -> 文件路径 索引；form.json
// 图片类属性值 `@<id>` 只查该索引，不读 资源.desc.json、不要求 `.常量`。
// 只扫描 `资源/窗口资源/`（旧 `资源/图片/` 不再作为保留目录）。
// 非法 id / 缺文件 / 同 stem 多个扩展名 → 硬错误（parse_txt rc=3）。
constexpr std::string_view kImageIdPrefix = "img_";
constexpr std::string_view kImageDirectoryRelative = "资源/窗口资源";

bool is_valid_image_id(std::string_view id) {
    if (id.size() < kImageIdPrefix.size() + 1 ||
        id.size() > kImageIdPrefix.size() + 60) {
        return false;
    }
    if (id.substr(0, kImageIdPrefix.size()) != kImageIdPrefix) return false;
    for (std::size_t i = kImageIdPrefix.size(); i < id.size(); ++i) {
        const char ch = id[i];
        const bool ok = (ch >= 'A' && ch <= 'Z') ||
                        (ch >= 'a' && ch <= 'z') ||
                        (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
        if (!ok) return false;
    }
    return true;
}

std::filesystem::path image_path_from_utf8(std::string_view utf8) {
    std::u8string value;
    value.reserve(utf8.size());
    for (const char ch : utf8) {
        value.push_back(static_cast<char8_t>(static_cast<unsigned char>(ch)));
    }
    return std::filesystem::path(value);
}

std::string image_path_to_utf8(const std::filesystem::path& path) {
    const std::u8string value = path.u8string();
    return std::string(reinterpret_cast<const char*>(value.data()),
                       value.size());
}

struct ImageFile {
    std::string path;     // 绝对路径（UTF-8）
    std::string display;  // `资源/窗口资源/<名>`
};

struct ImageDirectory {
    // id(stem) -> 文件；同 stem 多个扩展名时 >1。
    std::unordered_map<std::string, std::vector<ImageFile>> by_stem;
};

void scan_image_directory_into(const std::string& project_dir,
                               std::string_view relative,
                               ImageDirectory& directory) {
    const std::filesystem::path root =
        image_path_from_utf8(common::path_join(project_dir, relative));
    std::error_code error;
    if (!std::filesystem::exists(root, error) ||
        !std::filesystem::is_directory(root, error)) {
        return;
    }
    std::filesystem::directory_iterator iterator(root, error);
    const std::filesystem::directory_iterator end;
    for (; !error && iterator != end; iterator.increment(error)) {
        const std::filesystem::path& path = iterator->path();
        std::error_code type_error;
        if (!std::filesystem::is_regular_file(path, type_error) ||
            type_error) {
            continue;
        }
        const std::string name = image_path_to_utf8(path.filename());
        const std::size_t dot = name.find_last_of('.');
        const std::string stem =
            dot == std::string::npos ? name : name.substr(0, dot);
        // 非 id 语法文件名忽略（保留目录内允许用户放临时文件）。
        if (!is_valid_image_id(stem)) continue;
        directory.by_stem[stem].push_back(ImageFile{
            image_path_to_utf8(path),
            std::string(relative) + "/" + name});
    }
}

ImageDirectory scan_image_directory(const std::string& project_dir) {
    ImageDirectory directory;
    if (project_dir.empty()) return directory;
    scan_image_directory_into(project_dir, kImageDirectoryRelative, directory);
    for (auto& [stem, files] : directory.by_stem) {
        (void)stem;
        std::sort(files.begin(), files.end(),
                  [](const ImageFile& a, const ImageFile& b) {
                      return a.display < b.display;
                  });
    }
    return directory;
}

// value 已确认以 '@' 开头。成功返回 true 并填 bytes；否则写图片硬诊断并
// 返回 false（禁止回退 hex，避免静默丢图）。
bool resolve_image_reference(const ImageDirectory& directory,
                             std::string_view value, const std::string& path,
                             Diagnostics& diagnostics,
                             std::vector<std::uint8_t>& out) {
    const std::string id(value.substr(1));
    if (!is_valid_image_id(id)) {
        diagnostics.add_image(
            path, "图片引用 id 非法: “" + id +
                      "”（语法 img_[A-Za-z0-9_-]{1,60}，目录 "
                      "资源/窗口资源/）");
        return false;
    }
    const auto found = directory.by_stem.find(id);
    if (found == directory.by_stem.end()) {
        diagnostics.add_image(
            path, "图片文件缺失: id “" + id +
                      "”，期望目录 资源/窗口资源/ 下存在 " + id +
                      ".<扩展名>");
        return false;
    }
    if (found->second.size() > 1) {
        std::string files;
        for (const ImageFile& file : found->second) {
            if (!files.empty()) files += ", ";
            files += file.display;
        }
        diagnostics.add_image(
            path, "图片 id 歧义: “" + id + "” 对应多个文件: " + files);
        return false;
    }
    auto bytes = common::read_all(found->second.front().path);
    if (!bytes.ok()) {
        diagnostics.add_image(path, "读取图片文件失败: id “" + id +
                                        "”，文件 " +
                                        found->second.front().display + ": " +
                                        bytes.status().to_string());
        return false;
    }
    out = bytes.take();
    return true;
}

// JSON 值的通俗类型名（诊断用）。
std::string json_value_type_name(const Value& value) {
    if (value.is_number()) {
        return value.is_integer_number() ? "整数" : "小数";
    }
    if (value.is_string()) return "文本";
    if (value.is_bool()) return "布尔值";
    if (value.is_object()) return "对象";
    if (value.is_array()) return "数组";
    if (value.is_null()) return "空值";
    return "未知类型";
}

// 属性值诊断：带属性名与 JSON 实际类型，直白说明已忽略该属性。
std::string property_failure_message(std::string_view label,
                                     std::string_view expected,
                                     const Value& value) {
    if (label.empty()) return std::string(expected);
    std::string message = "属性 “";
    message += label;
    message += "” ";
    message += expected;
    message += "，实际为";
    message += json_value_type_name(value);
    message += "，已忽略";
    return message;
}

bool property_int32(const Value& value, const std::string& path,
                    Diagnostics& diagnostics, std::int32_t& out,
                    std::string_view label = {}) {
    if (!value.is_number() || !value.is_integer_number()) {
        diagnostics.add_nonfatal(
            path, property_failure_message(label, "应为整数", value));
        return false;
    }
    const std::int64_t number = value.as_int64(0);
    if (number < -2147483648LL || number > 4294967295LL) {
        if (label.empty()) {
            diagnostics.add_nonfatal(path, "超出 32 位整数范围");
        } else {
            diagnostics.add_nonfatal(
                path, "属性 “" + std::string(label) +
                          "” 超出 32 位整数范围，已忽略");
        }
        return false;
    }
    const std::uint32_t bits =
        static_cast<std::uint32_t>(static_cast<std::uint64_t>(number) &
                                   0xFFFFFFFFu);
    std::memcpy(&out, &bits, sizeof(out));
    return true;
}

bool property_uint32(const Value& value, const std::string& path,
                     Diagnostics& diagnostics, std::uint32_t& out,
                     std::string_view label = {}) {
    if (!value.is_number() || !value.is_integer_number()) {
        diagnostics.add_nonfatal(
            path, property_failure_message(label, "应为整数", value));
        return false;
    }
    const std::int64_t number = value.as_int64(-1);
    if (number < 0 || number > 4294967295LL) {
        if (label.empty()) {
            diagnostics.add_nonfatal(path, "超出 32 位无符号整数范围");
        } else {
            diagnostics.add_nonfatal(
                path, "属性 “" + std::string(label) +
                          "” 超出 32 位无符号整数范围，已忽略");
        }
        return false;
    }
    out = static_cast<std::uint32_t>(number);
    return true;
}

bool property_hex_bytes(const Value& value, const std::string& path,
                        Diagnostics& diagnostics,
                        std::vector<std::uint8_t>& out,
                        std::string_view label = {}) {
    out.clear();
    if (!value.is_string()) {
        diagnostics.add_nonfatal(
            path, property_failure_message(label, "应为 hex 字符串", value));
        return false;
    }
    std::string error;
    if (!decode_hex(value.as_string(), out, error)) {
        if (label.empty()) {
            diagnostics.add_nonfatal(path, "非法 hex: " + error);
        } else {
            diagnostics.add_nonfatal(
                path, "属性 “" + std::string(label) + "” 非法 hex: " + error +
                          "，已忽略");
        }
        return false;
    }
    return true;
}

bool property_text(const Value& value, const std::string& path,
                   Diagnostics& diagnostics, std::string& out,
                   std::string_view label = {}) {
    if (!value.is_string()) {
        diagnostics.add_nonfatal(
            path, property_failure_message(label, "应为文本", value));
        return false;
    }
    out = value.as_string();
    return true;
}

// JSON 值 → 一条支持库属性更新。UD 决定编码方式；类型不符写诊断并返回
// false（调用方忽略该属性，其余属性继续）。
bool build_property_update(const libmeta::DataTypePropertyInfo& info,
                           const Value& value, const std::string& path,
                           Diagnostics& diagnostics, ProbeUpdate& out,
                           const ImageDirectory& images,
                           std::string_view label = {}) {
    out = ProbeUpdate{};
    switch (info.ud_type) {
        case kUdPickSpecInt:
        case kUdInt:
        case kUdPickInt:
        case kUdCursor: {
            std::int32_t typed = 0;
            if (!property_int32(value, path, diagnostics, typed, label)) {
                return false;
            }
            out.kind = ProbeValueKind::kInt32;
            out.i32 = typed;
            return true;
        }
        case kUdColor:
        case kUdColorTrans:
        case kUdColorBack: {
            std::uint32_t typed = 0;
            if (!property_uint32(value, path, diagnostics, typed, label)) {
                return false;
            }
            out.kind = ProbeValueKind::kUInt32;
            out.u32 = typed;
            return true;
        }
        case kUdBool:
            if (!value.is_bool()) {
                diagnostics.add_nonfatal(
                    path, property_failure_message(label, "应为布尔值", value));
                return false;
            }
            out.kind = ProbeValueKind::kBool;
            out.boolean = value.as_bool();
            return true;
        case kUdDouble: {
            if (!value.is_number()) {
                diagnostics.add_nonfatal(
                    path, property_failure_message(label, "应为数字", value));
                return false;
            }
            const double number = value.as_number(0.0);
            if (!std::isfinite(number)) {
                diagnostics.add_nonfatal(
                    path, property_failure_message(label, "应为有限数字", value));
                return false;
            }
            out.kind = ProbeValueKind::kDouble;
            out.f64 = number;
            std::memcpy(out.raw8.data(), &number, sizeof(number));
            return true;
        }
        case kUdDateTime: {
            if (!value.is_object()) {
                diagnostics.add_nonfatal(
                    path,
                    property_failure_message(label, "日期应为 {低,高} 对象",
                                             value));
                return false;
            }
            const Value* low = value.find("低");
            const Value* high = value.find("高");
            if (low == nullptr || high == nullptr) {
                diagnostics.add_nonfatal(
                    path, label.empty()
                              ? std::string("日期对象缺少 `低`/`高`")
                              : "属性 “" + std::string(label) +
                                    "” 日期对象缺少 `低`/`高`，已忽略");
                return false;
            }
            std::uint32_t low_value = 0;
            std::uint32_t high_value = 0;
            if (!property_uint32(*low, child_path(path, "低"), diagnostics,
                                 low_value) ||
                !property_uint32(*high, child_path(path, "高"), diagnostics,
                                 high_value)) {
                return false;
            }
            out.kind = ProbeValueKind::kDate;
            out.raw8[0] = static_cast<std::uint8_t>(low_value);
            out.raw8[1] = static_cast<std::uint8_t>(low_value >> 8);
            out.raw8[2] = static_cast<std::uint8_t>(low_value >> 16);
            out.raw8[3] = static_cast<std::uint8_t>(low_value >> 24);
            out.raw8[4] = static_cast<std::uint8_t>(high_value);
            out.raw8[5] = static_cast<std::uint8_t>(high_value >> 8);
            out.raw8[6] = static_cast<std::uint8_t>(high_value >> 16);
            out.raw8[7] = static_cast<std::uint8_t>(high_value >> 24);
            return true;
        }
        case kUdText:
        case kUdPickText:
        case kUdEditPickText:
        case kUdFileName:
        case kUdTextExtra1018:
        case kUdTextExtra1019:
        case kUdTextExtra1020:
        case kUdOdbcConnect:
        case kUdOdbcSelect: {
            std::string typed;
            if (!property_text(value, path, diagnostics, typed, label)) {
                return false;
            }
            out.kind = ProbeValueKind::kText;
            out.text = std::move(typed);
            return true;
        }
        case kUdFont: {
            FormFont font;
            std::string error;
            if (!font_from_json(value, font, error)) {
                diagnostics.add_nonfatal(
                    path, label.empty()
                              ? error
                              : "属性 “" + std::string(label) + "” " + error +
                                    "，已忽略");
                return false;
            }
            std::vector<std::uint8_t> bytes;
            if (!font_to_logfonta_bytes(font, bytes, error)) {
                diagnostics.add_nonfatal(
                    path, label.empty()
                              ? error
                              : "属性 “" + std::string(label) + "” " + error +
                                    "，已忽略");
                return false;
            }
            out.kind = ProbeValueKind::kBytes;
            out.bytes = std::move(bytes);
            return true;
        }
        case kUdPic:
        case kUdIcon:
        case kUdImageList: {
            // `@<id>` = 外置图片引用（只在这三类 UD 解释）；其余按旧 hex。
            if (value.is_string() && !value.as_string().empty() &&
                value.as_string().front() == '@') {
                std::vector<std::uint8_t> typed;
                if (!resolve_image_reference(images, value.as_string(), path,
                                             diagnostics, typed)) {
                    return false;
                }
                out.kind = ProbeValueKind::kBytes;
                out.bytes = std::move(typed);
                return true;
            }
            std::vector<std::uint8_t> typed;
            if (!property_hex_bytes(value, path, diagnostics, typed, label)) {
                return false;
            }
            out.kind = ProbeValueKind::kBytes;
            out.bytes = std::move(typed);
            return true;
        }
        case kUdMusic:
        case kUdCustomize: {
            std::vector<std::uint8_t> typed;
            if (!property_hex_bytes(value, path, diagnostics, typed, label)) {
                return false;
            }
            out.kind = ProbeValueKind::kBytes;
            out.bytes = std::move(typed);
            return true;
        }
        default:
            diagnostics.add_nonfatal(
                path, label.empty()
                          ? "不支持的 UD 类型 " +
                                std::to_string(info.ud_type) +
                                "（无法从 `属性` 写入）"
                          : "属性 “" + std::string(label) +
                                "” 不支持 UD 类型 " +
                                std::to_string(info.ud_type) + "，已忽略");
            return false;
    }
}

// 读取一个对象的已知字段；缺失取默认值，类型错误写诊断。
class Fields {
public:
    Fields(const Value& object, std::string path, Diagnostics& diagnostics)
        : object_(object), path_(std::move(path)), diagnostics_(diagnostics) {}

    const Value* find(std::string_view key) const {
        return object_.find(key);
    }

    // 已解析对象的全部字段（顺序即 JSON 书写顺序）；用于未知键诊断。
    const std::vector<std::pair<std::string, Value>>& members() const {
        return object_.members();
    }

    std::string path_of(std::string_view key) const {
        return child_path(path_, key);
    }

    std::string string_value(std::string_view key,
                             std::string_view fallback) {
        const Value* value = find(key);
        if (value == nullptr) return std::string(fallback);
        if (!value->is_string()) {
            diagnostics_.add(path_of(key), "应为字符串");
            return std::string(fallback);
        }
        return value->as_string();
    }

    bool bool_value(std::string_view key, bool fallback) {
        const Value* value = find(key);
        if (value == nullptr) return fallback;
        if (!value->is_bool()) {
            diagnostics_.add(path_of(key), "应为布尔值");
            return fallback;
        }
        return value->as_bool();
    }

    std::int64_t int_value(std::string_view key, std::int64_t fallback) {
        const Value* value = find(key);
        if (value == nullptr) return fallback;
        if (!value->is_number()) {
            diagnostics_.add(path_of(key), "应为整数");
            return fallback;
        }
        if (!value->is_integer_number()) {
            diagnostics_.add(path_of(key), "应为整数（存在小数部分）");
            return fallback;
        }
        return value->as_int64(fallback);
    }

    // 返回字段是否存在；缺失不是错误。非法 hex 写诊断并返回空。
    bool hex_value(std::string_view key, std::vector<std::uint8_t>& out) {
        out.clear();
        const Value* value = find(key);
        if (value == nullptr) return false;
        if (!value->is_string()) {
            diagnostics_.add(path_of(key), "应为 hex 字符串");
            return true;
        }
        std::string error;
        if (!decode_hex(value->as_string(), out, error)) {
            diagnostics_.add(path_of(key), "非法 hex: " + error);
        }
        return true;
    }

private:
    const Value& object_;
    std::string path_;
    Diagnostics& diagnostics_;
};

// ---------- form.json 已知字段白名单 ----------
//
// 白名单必须覆盖 ecxx e2t 自己写出的全部字段（严格回环 + 非严格属性块），
// 否则会把合法工程误报为未知字段。新增 e2t 字段时必须同步这里。
constexpr std::string_view kWindowKeys[] = {
    "备注",     "鼠标指针", "组件类型", "禁止",     "高度",     "宽度",
    "左边",     "名称",     "标记",     "顶边",     "可视",     "可获焦点",
    "类名",     "绑定程序集", "属性",   "属性版本", "扩展数据", "结构保留",
    "原始标识", "事件",     "菜单",     "子控件",   "属性默认",
};
constexpr std::string_view kControlKeys[] = {
    "备注",     "鼠标指针", "组件类型", "禁止",     "属性",   "属性版本",
    "属性默认", "扩展数据", "高度",     "宽度",     "左边",   "名称",   "标记",
    "顶边",     "可视",     "可获焦点", "子控件",   "结构保留", "条目序号",
    "原始标识", "事件",     "子夹数",   "子夹索引",
};
constexpr std::string_view kMenuKeys[] = {
    "组件类型", "禁止", "热键",   "级别",     "名称",   "原始名称",
    "选中",     "文本", "可视",   "条目序号", "结构保留", "原始标识", "事件",
};
constexpr std::string_view kEventKeys[] = {"事件号", "事件", "方法", "方法TAG"};
constexpr std::string_view kStructureKeys[] = {
    "未知28", "尾", "地址槽", "首控件前尾", "窗口间槽"};
constexpr std::string_view kMenuStructureKeys[] = {"头部", "中段", "链接槽"};

bool is_known_key(std::span<const std::string_view> known,
                  std::string_view key) {
    return std::find(known.begin(), known.end(), key) != known.end();
}

// 结构保留/事件项等无支持库属性表的对象：未知键只 warning。
void warn_unknown_fields(Fields& fields,
                         std::span<const std::string_view> known,
                         std::string_view label, Diagnostics& diagnostics) {
    for (const auto& member : fields.members()) {
        if (is_known_key(known, member.first)) continue;
        diagnostics.add_nonfatal(
            fields.path_of(member.first),
            "未知字段 “" + member.first + "”（不在" + std::string(label) +
                "支持字段中），已忽略");
    }
}

std::string window_stem(std::string_view file) {
    std::size_t begin = file.find_last_of("/\\");
    std::string_view name =
        begin == std::string_view::npos ? file : file.substr(begin + 1);
    constexpr std::string_view kSuffix = ".form.json";
    if (name.size() >= kSuffix.size() &&
        name.substr(name.size() - kSuffix.size()) == kSuffix) {
        name = name.substr(0, name.size() - kSuffix.size());
    }
    if (name.empty()) return "窗口";
    return std::string(name);
}

// 组件类型名 → 类型码。按支持库顺序建立 name→code；同名取首个匹配。
class TypeResolver {
public:
    explicit TypeResolver(const FormJsonOptions& options)
        : lib_names_(options.support_libs) {
        for (std::size_t i = 0; i < options.support_libs.size(); ++i) {
            const std::string& name = options.support_libs[i];
            if (name.empty()) continue;
            if (lib_index_.find(name) == lib_index_.end()) {
                lib_index_.emplace(name, i);
            }
            if (!libs_.load(name, options.project_dir)) continue;
            const LibMetadata* metadata = libs_.find(name);
            if (metadata == nullptr) continue;
            const std::size_t count =
                std::min<std::size_t>(metadata->type_count(), 0xFFFFu - 1);
            for (std::size_t type = 0; type < count; ++type) {
                const std::string* type_name = metadata->type_name(
                    static_cast<std::uint32_t>(type));
                if (type_name == nullptr || type_name->empty()) continue;
                const std::uint32_t code =
                    (static_cast<std::uint32_t>(i + 1) << 16) |
                    static_cast<std::uint32_t>(type + 1);
                by_name_.emplace(*type_name, code);
            }
        }
    }

    std::uint32_t resolve(std::string_view name, std::string& error) const {
        if (name.empty()) {
            error = "组件类型为空";
            return kWindowTypeFallback;
        }
        const auto found = by_name_.find(name);
        if (found != by_name_.end()) return found->second;
        // W26a 元数据缺失时的回退形式：`短名:索引`（索引 0 基）。
        const std::size_t colon = name.find_last_of(':');
        if (colon != std::string_view::npos && colon + 1 < name.size()) {
            const std::string_view short_name = name.substr(0, colon);
            const std::string_view index_text = name.substr(colon + 1);
            bool digits = !index_text.empty();
            for (const char ch : index_text) {
                if (ch < '0' || ch > '9') {
                    digits = false;
                    break;
                }
            }
            const auto library = lib_index_.find(short_name);
            if (digits && library != lib_index_.end()) {
                std::uint64_t index = 0;
                bool overflow = false;
                for (const char ch : index_text) {
                    index = index * 10 + static_cast<std::uint64_t>(ch - '0');
                    if (index > 0xFFFFu - 1) {
                        overflow = true;
                        break;
                    }
                }
                if (!overflow) {
                    return (static_cast<std::uint32_t>(library->second + 1)
                            << 16) |
                           static_cast<std::uint32_t>(index + 1);
                }
            }
        }
        error = "未知组件类型: " + std::string(name);
        return kWindowTypeFallback;
    }

    // 支持库 EVENT_INFO2 事件名 → 事件号（0 基）。库/类型/名称不可用时返回
    // -1，调用方回退 `事件号` 或 0（只 warning，不中断解析）。
    int event_index(std::uint32_t type_code, std::string_view name) const {
        if (type_code == 0 || name.empty()) return -1;
        const std::uint32_t lib = (type_code >> 16) & 0xFFFFu;
        const std::uint32_t type = type_code & 0xFFFFu;
        if (lib == 0 || type == 0 || lib > lib_names_.size()) return -1;
        const std::string& short_name = lib_names_[lib - 1];
        if (short_name.empty()) return -1;
        std::vector<std::string>& names = event_names(type_code, short_name);
        for (std::size_t i = 0; i < names.size(); ++i) {
            if (names[i] == name) return static_cast<int>(i);
        }
        return -1;
    }

    // 类型码所在支持库的元数据是否可用（属性名解析的前提）。
    bool has_type_metadata(std::uint32_t type_code) const {
        return metadata_for(type_code) != nullptr;
    }

    // 类型码 → 支持库短名（按 0x0C/0x0F 模块表顺序，1 基）。
    std::string lib_name(std::uint32_t type_code) const {
        const std::uint32_t code = type_code & ~0x20000000u;
        const std::uint32_t lib = (code >> 16) & 0xFFFFu;
        if (lib == 0 || lib > lib_names_.size()) return {};
        return lib_names_[lib - 1];
    }

    // 属性名 → libmeta 属性表项（按 name 优先、eg_name 兜底匹配）。
    // full_index 返回全表下标（0 基，含 8 个基本属性）；专属下标 = -8。
    const libmeta::DataTypePropertyInfo* find_property(
        std::uint32_t type_code, std::string_view name,
        std::uint32_t& full_index) const {
        const std::uint32_t code = type_code & ~0x20000000u;
        const LibMetadata* metadata = metadata_for(code);
        if (metadata == nullptr || metadata->info == nullptr) return nullptr;
        const std::uint32_t type = code & 0xFFFFu;
        if (type == 0 || type > metadata->info->types.size()) return nullptr;
        const std::vector<libmeta::DataTypePropertyInfo>& properties =
            metadata->info->types[type - 1].properties;
        for (std::size_t i = 0; i < properties.size(); ++i) {
            const libmeta::DataTypePropertyInfo& property = properties[i];
            if ((!property.name.empty() && property.name == name) ||
                (!property.eg_name.empty() && property.eg_name == name)) {
                full_index = static_cast<std::uint32_t>(i);
                return &property;
            }
        }
        return nullptr;
    }

    // 类型码 + libmeta 属性表下标 → 属性名；元数据/表项缺失返回 nullptr。
    const std::string* property_name(std::uint32_t type_code,
                                     std::uint32_t index) const {
        const LibMetadata* metadata = metadata_for(type_code);
        if (metadata == nullptr) return nullptr;
        const std::uint32_t type = (type_code & ~0x20000000u) & 0xFFFFu;
        if (type == 0) return nullptr;
        return metadata->type_property_name(type - 1, index);
    }

private:
    const LibMetadata* metadata_for(std::uint32_t type_code) const {
        const std::uint32_t code = type_code & ~0x20000000u;
        const std::uint32_t lib = (code >> 16) & 0xFFFFu;
        if (lib == 0 || lib > lib_names_.size()) return nullptr;
        const std::string& short_name = lib_names_[lib - 1];
        if (short_name.empty()) return nullptr;
        return libs_.find(short_name);
    }

    std::vector<std::string>& event_names(std::uint32_t type_code,
                                          const std::string& short_name) const {
        const auto cached = event_cache_.find(type_code);
        if (cached != event_cache_.end()) return cached->second;
        std::vector<std::string> names;
        const LibMetadata* metadata = libs_.find(short_name);
        const std::uint32_t type = type_code & 0xFFFFu;
        if (metadata != nullptr && type > 0) {
            const std::size_t count = metadata->type_event_count(type - 1);
            names.reserve(count);
            for (std::size_t i = 0; i < count; ++i) {
                const std::string* name = metadata->type_event_name(
                    type - 1, static_cast<std::uint32_t>(i));
                names.push_back(name == nullptr ? std::string() : *name);
            }
        }
        return event_cache_.emplace(type_code, std::move(names))
            .first->second;
    }

    std::vector<std::string> lib_names_;
    mutable LibMetadataSet libs_;
    std::unordered_map<std::string, std::size_t, common::TransparentStringHash,
                       common::TransparentStringEqual>
        lib_index_;
    std::unordered_map<std::string, std::uint32_t, common::TransparentStringHash,
                       common::TransparentStringEqual>
        by_name_;
    mutable std::unordered_map<std::uint32_t, std::vector<std::string>>
        event_cache_;
};

// 待写属性块请求：解析控件/窗口时先登记 `属性` 对象，整窗解析完再批量交给
// `__winprop write` 子进程重建（属性名/UD/编码方式全部来自 libmeta 与支持库
// 运行时，不写死字段表）。
struct PropertyWriteRequest {
    std::string path;  // JSON 路径（窗口根为空）
    std::uint32_t type_code = 0;
    const Value* properties = nullptr;
    const Value* version = nullptr;  // `属性版本`（可选）
    // `属性默认: true`：全部属性等于支持库默认值，t2e 以空 base、无更新
    // 写回默认块（properties 为空）。
    bool properties_default = false;
    bool is_self = false;
    std::size_t control_index = 0;
};

struct Structure {
    std::vector<std::uint8_t> unknown28;
    std::vector<std::uint8_t> tail;
    bool has_tail = false;
    // 窗口根专有（控件/菜单不会出现）：资源头地址槽、首控件前尾、窗口间槽。
    std::vector<std::uint32_t> address_slots;
    std::vector<std::uint8_t> first_entry_tail;
    bool has_first_entry_tail = false;
    std::vector<std::uint8_t> inter_window_slot;
    bool has_inter_window_slot = false;
};

Structure read_structure(const Value& object, const std::string& path,
                         Diagnostics& diagnostics) {
    Structure structure;
    // W5b 模型总是保留 28 字节；form 省略时视为全零。
    structure.unknown28.assign(kUnknown28Size, 0);
    const Value* keep = object.find("结构保留");
    if (keep == nullptr) return structure;
    if (!keep->is_object()) {
        diagnostics.add(child_path(path, "结构保留"), "应为对象");
        return structure;
    }
    Fields fields(*keep, child_path(path, "结构保留"), diagnostics);
    warn_unknown_fields(fields, kStructureKeys, "结构保留", diagnostics);
    {
        std::vector<std::uint8_t> unknown28;
        if (fields.hex_value("未知28", unknown28)) {
            if (unknown28.size() != kUnknown28Size) {
                diagnostics.add(
                    fields.path_of("未知28"),
                    "长度应为 " + std::to_string(kUnknown28Size) +
                        " 字节，实际 " + std::to_string(unknown28.size()));
            }
            if (!unknown28.empty()) {
                structure.unknown28 = std::move(unknown28);
            }
        }
    }
    structure.has_tail = fields.hex_value("尾", structure.tail);
    if (structure.has_tail && structure.tail.size() != kTailSize) {
        diagnostics.add(fields.path_of("尾"),
                        "长度应为 4 字节，实际 " +
                            std::to_string(structure.tail.size()));
    }
    // 地址槽：窗口 i 的 slots[i]；最后一个窗口的数组含 slots[i+1]。
    if (const Value* slots = fields.find("地址槽"); slots != nullptr) {
        if (!slots->is_array()) {
            diagnostics.add(fields.path_of("地址槽"), "应为数组");
        } else {
            for (std::size_t i = 0; i < slots->items().size(); ++i) {
                const std::string slot_path =
                    index_path(fields.path_of("地址槽"), i);
                const Value& item = slots->items()[i];
                if (!item.is_string()) {
                    diagnostics.add(slot_path, "应为 hex 字符串");
                    structure.address_slots.push_back(0);
                    continue;
                }
                std::vector<std::uint8_t> bytes;
                std::string error;
                if (!decode_hex(item.as_string(), bytes, error) ||
                    bytes.size() != kTailSize) {
                    diagnostics.add(slot_path,
                                    error.empty()
                                        ? "长度应为 4 字节，实际 " +
                                              std::to_string(bytes.size())
                                        : "非法 hex: " + error);
                    structure.address_slots.push_back(0);
                    continue;
                }
                structure.address_slots.push_back(read_le_u32(bytes));
            }
        }
    }
    structure.has_first_entry_tail =
        fields.hex_value("首控件前尾", structure.first_entry_tail);
    if (structure.has_first_entry_tail &&
        structure.first_entry_tail.size() != kTailSize) {
        diagnostics.add(fields.path_of("首控件前尾"),
                        "长度应为 4 字节，实际 " +
                            std::to_string(structure.first_entry_tail.size()));
    }
    structure.has_inter_window_slot =
        fields.hex_value("窗口间槽", structure.inter_window_slot);
    if (structure.has_inter_window_slot &&
        structure.inter_window_slot.size() != kTailSize) {
        diagnostics.add(fields.path_of("窗口间槽"),
                        "长度应为 4 字节，实际 " +
                            std::to_string(structure.inter_window_slot.size()));
    }
    return structure;
}

// 解析 TAG 数值：接受 `0xXXXXXXXX` 字符串、纯数字或 JSON 整数。
bool parse_tag(const Value& value, std::uint32_t& out, std::string& error) {
    if (value.is_number()) {
        if (!value.is_integer_number()) {
            error = "应为整数";
            return false;
        }
        const std::int64_t number = value.as_int64(0);
        if (number < 0 || number > 0xFFFFFFFFll) {
            error = "超出 u32 范围";
            return false;
        }
        out = static_cast<std::uint32_t>(number);
        return true;
    }
    if (!value.is_string()) {
        error = "应为 TAG 字符串或整数";
        return false;
    }
    std::string_view text = value.as_string();
    bool hex = false;
    if (text.size() > 2 && text[0] == '0' &&
        (text[1] == 'x' || text[1] == 'X')) {
        text.remove_prefix(2);
        hex = true;
    }
    if (text.empty() || text.size() > 8) {
        error = "TAG 位数非法";
        return false;
    }
    if (!hex) {
        for (const char ch : text) {
            if ((ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F')) {
                hex = true;
                break;
            }
        }
    }
    std::uint64_t number = 0;
    for (const char ch : text) {
        std::uint32_t digit = 0;
        if (ch >= '0' && ch <= '9') {
            digit = static_cast<std::uint32_t>(ch - '0');
        } else if (hex && ch >= 'a' && ch <= 'f') {
            digit = static_cast<std::uint32_t>(ch - 'a' + 10);
        } else if (hex && ch >= 'A' && ch <= 'F') {
            digit = static_cast<std::uint32_t>(ch - 'A' + 10);
        } else {
            error = "TAG 含非法字符";
            return false;
        }
        number = number * (hex ? 16u : 10u) + digit;
        if (number > 0xFFFFFFFFull) {
            error = "超出 u32 范围";
            return false;
        }
    }
    out = static_cast<std::uint32_t>(number);
    return true;
}

// 控件/菜单 TAG 的工程级分配器（2026-12-04 文本 exe 窗口错绑修复）。
//
// 旧实现每个 form.json 各自从 0x16000001 / 0x26000001 起分配隐式 TAG，
// 于是 7 个工程窗口的 `标签1` 全部是 0x16000001：eform 资源段、方法体
// 引用与 `control_types` 类型表都按 TAG 索引，运行期就会串到别的窗口。
// 这里由 parse_form_jsons 创建**一个**分配器供全部 form 共用：
//   - 预扫描的显式 `原始标识.TAG` 先占位，隐式分配跳过它们；
//   - 显式 TAG 首次出现原样保留，重复时给出非致命诊断并重分配；
//   - 只处理 0x16/0x26 条目空间，模块窗口 0xE0/EPK 导入键不受影响。
class EntryTagAllocator {
public:
    void reserve_explicit(std::uint32_t tag) {
        if (is_entry_tag(tag)) reserved_.insert(tag);
    }

    std::uint32_t allocate(std::uint32_t space) {
        std::uint32_t& next = space == 0x26u ? next_menu_ : next_control_;
        for (;;) {
            const std::uint32_t tag = (space << 24) | (next & 0xFFFFFFu);
            ++next;
            if ((next & 0xFFFFFFu) == 0) next = 0x010001u;
            if (reserved_.insert(tag).second) return tag;
        }
    }

    // 显式 TAG 首次出现返回 true（保留原值）；重复返回 false。
    bool claim_explicit(std::uint32_t tag) {
        return explicit_seen_.insert(tag).second;
    }

    static bool is_entry_tag(std::uint32_t tag) {
        if (tag == 0 || tag == 0xFFFFFFFFu) return false;
        const std::uint32_t space = tag >> 24;
        return space == 0x16u || space == 0x26u;
    }

private:
    std::unordered_set<std::uint32_t> reserved_;
    std::unordered_set<std::uint32_t> explicit_seen_;
    std::uint32_t next_control_ = kControlTagBase;
    std::uint32_t next_menu_ = kMenuTagBase;
};

// 预扫描 form.json 树里全部 `原始标识.TAG`（控件/菜单条目空间），供共享
// 分配器先占位；保证隐式分配不会抢走后面文件手写的显式 TAG。
void collect_explicit_entry_tags(
    const Value& node, std::unordered_map<std::uint32_t, std::size_t>& counts) {
    if (node.is_object()) {
        const Value* ids = node.find("原始标识");
        if (ids != nullptr && ids->is_object()) {
            const Value* tag_value = ids->find("TAG");
            if (tag_value != nullptr) {
                std::uint32_t tag = 0;
                std::string error;
                if (parse_tag(*tag_value, tag, error) &&
                    EntryTagAllocator::is_entry_tag(tag)) {
                    ++counts[tag];
                }
            }
        }
        for (const auto& [key, child] : node.members()) {
            (void)key;
            collect_explicit_entry_tags(child, counts);
        }
    } else if (node.is_array()) {
        for (const Value& child : node.items()) {
            collect_explicit_entry_tags(child, counts);
        }
    }
}

class WindowParser {
public:
    WindowParser(const FormJsonInput& input, const Value& root,
                 const TypeResolver& types, Diagnostics& diagnostics,
                 const ImageDirectory& images, EntryTagAllocator& tags)
        : input_(input),
          root_(root),
          types_(types),
          diagnostics_(diagnostics),
          images_(images),
          tags_(tags) {}

    model::WindowModel parse() {
        model::WindowModel window;
        Fields fields(root_, "", diagnostics_);
        window.name = fields.string_value("名称", window_stem(input_.file));
        window.remark = fields.string_value("备注", "");

        std::string type_error;
        const std::string root_type = fields.string_value("组件类型", "窗口");
        const std::uint32_t root_code = types_.resolve(root_type, type_error);
        if (root_code == 0 && !type_error.empty() && root_type != "窗口") {
            diagnostics_.add("组件类型", type_error);
        }
        check_unknown_keys(fields, kWindowKeys, root_code, "窗口", true);

        model::Control& self = window.self_entry;
        self.type_code = root_code;
        self.x = static_cast<std::int32_t>(fields.int_value("左边", 0));
        self.y = static_cast<std::int32_t>(fields.int_value("顶边", 0));
        self.w = static_cast<std::int32_t>(fields.int_value("宽度", 0));
        self.h = static_cast<std::int32_t>(fields.int_value("高度", 0));
        self.visible = fields.bool_value("可视", true);
        self.disabled = fields.bool_value("禁止", false);
        self.focusable = fields.bool_value("可获焦点", false);
        self.state = state_bits(self.visible, self.disabled, self.focusable);
        self.marker = fields.string_value("标记", "");

        std::vector<std::uint8_t> cursor;
        if (fields.hex_value("鼠标指针", cursor)) {
            apply_cursor(cursor, self, fields.path_of("鼠标指针"));
        }
        // `扩展数据` 优先（旧工程兼容）；否则登记 `属性`/`属性默认`，稍后
        // 批量动态写回。`属性默认` 表示全部属性等于库默认值（空 base 写回）。
        const bool has_extension =
            fields.hex_value("扩展数据", self.extension_raw);
        const bool properties_default = fields.bool_value("属性默认", false);
        const Value* root_properties = root_.find("属性");
        const bool has_root_properties =
            root_properties != nullptr &&
            !(root_properties->is_object() &&
              root_properties->members().empty());
        if (has_extension && properties_default) {
            diagnostics_.add_nonfatal(
                fields.path_of("属性默认"),
                "`扩展数据` 与 `属性默认` 同时存在，忽略 `属性默认`");
        }
        if (!has_extension) {
            if (properties_default && has_root_properties) {
                diagnostics_.add_nonfatal(
                    fields.path_of("属性默认"),
                    "`属性` 与 `属性默认` 同时存在，优先使用 `属性`");
            }
            if (has_root_properties) {
                request_property_write(
                    "", root_code != 0 ? root_code : model::kWindowTypeCode,
                    root_properties, root_.find("属性版本"), true, 0);
            } else if (properties_default) {
                request_default_property_write(
                    "", root_code != 0 ? root_code : model::kWindowTypeCode,
                    root_.find("属性版本"), true, 0);
            }
        }
        // txt 来源的扩展区是属性块（含窗口标题属性），eform 需逐字节追加。
        self.extension_is_property = true;
        const Structure self_structure =
            read_structure(root_, "", diagnostics_);
        self.unknown28 = self_structure.unknown28;
        if (self_structure.has_tail) self.tail_raw = self_structure.tail;
        window.has_first_entry_tail = self_structure.has_first_entry_tail;
        window.first_entry_tail.bytes = self_structure.first_entry_tail;
        window.first_entry_tail.size = self_structure.first_entry_tail.size();
        window.has_inter_window_slot = self_structure.has_inter_window_slot;
        window.inter_window_slot.bytes = self_structure.inter_window_slot;
        window.inter_window_slot.size = self_structure.inter_window_slot.size();
        window.inter_window_slot_value =
            read_le_u32(self_structure.inter_window_slot);
        address_slots_ = self_structure.address_slots;
        has_root_inter_slot_ = self_structure.has_inter_window_slot;
        apply_window_ids(window);
        parse_events(root_, "", self.type_code, window.events);

        parse_menus(window);
        parse_control_array(root_, "", window);
        resolve_property_writes(window);
        finalize(window);
        return window;
    }

    const std::vector<std::uint32_t>& address_slots() const {
        return address_slots_;
    }

private:
    static std::uint32_t state_bits(bool visible, bool disabled,
                                    bool focusable) {
        std::uint32_t state = 0;
        if (visible) state |= 1u;
        if (disabled) state |= 2u;
        if (focusable) state |= 4u;
        return state;
    }

    // 根/控件/菜单对象的未知键诊断。未知键名字若能在该对象类型的支持库
    // 属性表中找到，说明是“写错层级”的控件/窗口属性，给出 `属性` 对象
    // 引导；基本属性（全表下标 < 8）则提示改用对应顶层键。只 warning，
    // 不影响解析结果与产物字节。
    void check_unknown_keys(Fields& fields,
                            std::span<const std::string_view> known,
                            std::uint32_t type_code, std::string_view kind,
                            bool properties_supported) {
        for (const auto& member : fields.members()) {
            if (is_known_key(known, member.first)) continue;
            const std::string path = fields.path_of(member.first);
            std::uint32_t full_index = 0;
            const libmeta::DataTypePropertyInfo* info =
                properties_supported
                    ? types_.find_property(type_code, member.first, full_index)
                    : nullptr;
            if (info != nullptr) {
                if (full_index < 8) {
                    diagnostics_.add_nonfatal(
                        path, "字段 “" + member.first + "” 是基本属性，请改用"
                              "顶层键 “" +
                                  libmeta::unit_property_form_key(full_index) +
                                  "” 设置");
                } else {
                    diagnostics_.add_nonfatal(
                        path, "字段 “" + member.first + "” 是" +
                                  std::string(kind) +
                                  "属性，请放入 `属性` 对象");
                }
                continue;
            }
            diagnostics_.add_nonfatal(
                path, "未知字段 “" + member.first + "”（不在" +
                          std::string(kind) + "支持字段中），已忽略");
        }
    }

    void request_property_write(std::string path, std::uint32_t type_code,
                                const Value* properties, const Value* version,
                                bool is_self, std::size_t control_index) {
        PropertyWriteRequest request;
        request.path = std::move(path);
        request.type_code = type_code;
        request.properties = properties;
        request.version = version;
        request.is_self = is_self;
        request.control_index = control_index;
        property_writes_.push_back(std::move(request));
    }

    // `属性默认: true`：没有 `属性` 对象，由 `__winprop write` 以空 base、
    // 无更新生成支持库默认块。版本检查/失败回退与 `属性` 请求相同。
    void request_default_property_write(std::string path,
                                        std::uint32_t type_code,
                                        const Value* version, bool is_self,
                                        std::size_t control_index) {
        PropertyWriteRequest request;
        request.path = std::move(path);
        request.type_code = type_code;
        request.properties_default = true;
        request.version = version;
        request.is_self = is_self;
        request.control_index = control_index;
        property_writes_.push_back(std::move(request));
    }

    // 整窗解析完成后，一次 `__winprop write` 子进程写回全部 `属性`：
    // 属性名经 libmeta 全表匹配，专属下标 = 全表下标 - 8；UD 决定编码。
    // 单项失败只回退该条目为空扩展（诊断），不中断其余条目。
    void resolve_property_writes(model::WindowModel& window) {
        if (property_writes_.empty()) return;
        std::vector<ProbeWriteItem> items;
        std::vector<std::size_t> item_requests;
        // 与 items 平行：eGrid `表头` 的 GH 载荷旁路槽（不进入 __winprop）。
        std::vector<std::vector<std::uint8_t>> grid_head_slots;
        std::vector<bool> has_grid_head_slots;
        for (std::size_t ri = 0; ri < property_writes_.size(); ++ri) {
            const PropertyWriteRequest& request = property_writes_[ri];
            const std::uint32_t code = request.type_code & ~0x20000000u;
            const std::string props_path = child_path(request.path, "属性");
            const std::string version_path =
                child_path(request.path, "属性版本");
            if (code == 0) {
                diagnostics_.add_nonfatal(
                    props_path,
                    "组件类型未知，无法从 `属性` 重建（按空扩展处理）");
                continue;
            }
            const std::string lib = types_.lib_name(code);
            if (lib.empty() || !types_.has_type_metadata(code)) {
                diagnostics_.add_nonfatal(
                    props_path,
                    "支持库元数据不可用，无法从 `属性` 重建（按空扩展处理）");
                continue;
            }
            if (!request.properties_default &&
                (request.properties == nullptr ||
                 !request.properties->is_object())) {
                diagnostics_.add_nonfatal(props_path, "应为对象");
                continue;
            }
            // `属性版本`：e2t 已不再产生。存在时先校验形态；写入成功后再与
            // 支持库当前版本（块首 4B）比较，不一致则回退空扩展。
            if (request.version != nullptr) {
                if (!request.version->is_number() ||
                    !request.version->is_integer_number()) {
                    diagnostics_.add_nonfatal(version_path,
                                     "`属性版本` 应为整数（按空扩展处理）");
                    continue;
                }
                const std::int64_t number = request.version->as_int64(-1);
                if (number < 0 ||
                    static_cast<std::uint64_t>(number) > 0xFFFFFFFFull) {
                    diagnostics_.add_nonfatal(
                        version_path,
                        "`属性版本` 非法（超出 uint32 范围，按空扩展处理）");
                    continue;
                }
            }
            if (request.properties_default) {
                // 空 base、无 updates：阶段 1 的 scalar.empty 分支由支持库
                // 导出当前版本默认块；版本比较/失败回退与 `属性` 相同。
                ProbeWriteItem item;
                item.lib = lib;
                item.type_code = code;
                has_grid_head_slots.push_back(false);
                grid_head_slots.push_back({});
                items.push_back(std::move(item));
                item_requests.push_back(ri);
                continue;
            }
            ProbeWriteItem item;
            item.lib = lib;
            item.type_code = code;
            // eGrid `表头`（UD1024）不能经 `__winprop write` 写回：库的
            // NotifyPropertyChanged 只处理非 UD_CUSTOMIZE 属性。这里把 GH
            // 载荷存到旁路，标量写完后 splice 回属性块（§11.7）。
            const bool egrid = is_egrid_lib_name(lib);
            bool has_grid_head = false;
            std::vector<std::uint8_t> grid_head;
            bool has_col_count = false;
            std::int64_t col_count = 0;
            for (const auto& [key, value] : request.properties->members()) {
                std::uint32_t full_index = 0;
                const libmeta::DataTypePropertyInfo* info =
                    types_.find_property(code, key, full_index);
                if (info == nullptr) {
                    diagnostics_.add_nonfatal(
                        child_path(props_path, key),
                        "未知属性 “" + key +
                            "”（支持库属性表中没有该名称），已忽略");
                    continue;
                }
                if (full_index < 8) {
                    diagnostics_.add_nonfatal(
                        child_path(props_path, key),
                        "属性 “" + key + "” 是基本属性，请改用顶层键 “" +
                            libmeta::unit_property_form_key(full_index) +
                            "” 设置，已忽略");
                    continue;
                }
                if (egrid && key == "列数" && value.is_number() &&
                    value.is_integer_number()) {
                    has_col_count = true;
                    col_count = value.as_int64(0);
                }
                // eGrid `表头`（UD1024）：对象 = 列结构；字符串 = 旧 hex
                // （GH 载荷）。两条路径都只做 decode/encode 校验，绝不发给
                // `__winprop write`（那会静默丢列）。
                if (egrid && key == "表头" && info->ud_type == kUdCustomize) {
                    std::vector<std::uint8_t> payload;
                    std::string gridhead_error;
                    bool ok = false;
                    if (value.is_object()) {
                        std::vector<std::string> warnings;
                        ok = gridhead_json_to_bytes(value, payload,
                                                    gridhead_error, &warnings);
                        for (const std::string& note : warnings) {
                            diagnostics_.add_nonfatal(
                                child_path(props_path, key), note);
                        }
                    } else if (value.is_string()) {
                        std::vector<std::uint8_t> decoded;
                        EGridGridHead head;
                        if (!decode_hex(value.as_string(), decoded,
                                        gridhead_error)) {
                            ok = false;
                        } else if (!is_egrid_gridhead(decoded, head,
                                                      gridhead_error)) {
                            ok = false;
                        } else {
                            payload = std::move(decoded);
                            ok = true;
                        }
                    } else {
                        gridhead_error = "应为对象或 hex 字符串";
                    }
                    if (!ok) {
                        diagnostics_.add_nonfatal(
                            child_path(props_path, key),
                            "属性 “" + key + "” " + gridhead_error +
                                "，已忽略");
                        continue;
                    }
                    has_grid_head = true;
                    grid_head = std::move(payload);
                    continue;
                }
                // iext3 `子夹管理`（UD1024）：对象 = 页结构（标题/图标/模板），
                // 编码为 bytes 后交给 `__winprop write`（该库已验证能写回
                // UD1024，不需要 splice）。旧 hex 字符串保持原路径。
                if (is_iext3_lib_name(lib) && key == "子夹管理" &&
                    info->ud_type == kUdCustomize && value.is_object()) {
                    ProbeUpdate update;
                    std::vector<std::string> warnings;
                    std::string pages_error;
                    if (!iext3_pages_json_to_bytes(value, update.bytes,
                                                   pages_error, &warnings)) {
                        diagnostics_.add_nonfatal(
                            child_path(props_path, key),
                            "属性 “" + key + "” " + pages_error + "，已忽略");
                        continue;
                    }
                    for (const std::string& note : warnings) {
                        diagnostics_.add_nonfatal(
                            child_path(props_path, key), note);
                    }
                    update.kind = ProbeValueKind::kBytes;
                    update.index = full_index - 8;
                    item.updates.push_back(std::move(update));
                    continue;
                }
                // iext 超级列表框 `报表列`（UD1024）：JSON 列对象数组编码为
                // bytes 后交给 `__winprop write`（Notify 可写回 UD1024）。
                // 旧 hex 字符串保持原路径，不校验内容、原样写字节。
                if (is_iext_lib_name(lib) && key == "报表列" &&
                    info->ud_type == kUdCustomize && value.is_array()) {
                    ProbeUpdate update;
                    std::string error;
                    std::vector<std::string> warnings;
                    if (!iext_listview_columns_json_to_bytes(
                            value, update.bytes, error, &warnings)) {
                        diagnostics_.add_nonfatal(
                            child_path(props_path, key),
                            "属性 “" + key + "” " + error + "，已忽略");
                        continue;
                    }
                    for (const std::string& note : warnings) {
                        diagnostics_.add_nonfatal(
                            child_path(props_path, key), note);
                    }
                    update.kind = ProbeValueKind::kBytes;
                    update.index = full_index - 8;
                    item.updates.push_back(std::move(update));
                    continue;
                }
                // krnln `列表项目` / `项目数值`：JSON 数组按 CStringArray /
                // u32 数组编码为 bytes（结构型，先于标量写入）。旧 hex
                // 字符串路径保持原样，向后兼容。
                const FormListProperty list_property =
                    classify_form_list_property(lib, key, info->ud_type);
                if (list_property != FormListProperty::kNone &&
                    value.is_array()) {
                    ProbeUpdate update;
                    std::string error;
                    const bool ok =
                        list_property == FormListProperty::kListItems
                            ? list_items_json_to_bytes(value, update.bytes,
                                                       error)
                            : item_values_json_to_bytes(value, update.bytes,
                                                        error);
                    if (!ok) {
                        diagnostics_.add_nonfatal(
                            child_path(props_path, key),
                            "属性 “" + key + "” " + error + "，已忽略");
                        continue;
                    }
                    update.kind = ProbeValueKind::kBytes;
                    update.index = full_index - 8;
                    item.updates.push_back(std::move(update));
                    continue;
                }
                ProbeUpdate update;
                if (!build_property_update(*info, value,
                                          child_path(props_path, key),
                                          diagnostics_, update, images_, key)) {
                    continue;
                }
                update.index = full_index - 8;
                item.updates.push_back(std::move(update));
            }
            if (has_grid_head && has_col_count) {
                EGridGridHead head;
                std::string gridhead_error;
                if (decode_gridhead(grid_head, head, gridhead_error) &&
                    col_count !=
                        static_cast<std::int64_t>(head.columns.size())) {
                    diagnostics_.add_nonfatal(
                        child_path(props_path, "列数"),
                        "属性 “列数” (" + std::to_string(col_count) +
                            ") 与 `表头.列` 数 (" +
                            std::to_string(head.columns.size()) +
                            ") 不一致（请保持一致）");
                }
            }
            has_grid_head_slots.push_back(has_grid_head);
            grid_head_slots.push_back(
                has_grid_head ? std::move(grid_head)
                              : std::vector<std::uint8_t>{});
            items.push_back(std::move(item));
            item_requests.push_back(ri);
        }
        if (items.empty()) return;

        // 两阶段写入：先写“结构型”属性（字节/文本：列表项目、字体、图片等），
        // 由支持库导出一个新块；再以该块为 base 写标量属性。部分控件
        // （如组合框的现选择项）只有在条目列表已存在的单元上才能生效。
        struct WritePlan {
            std::size_t request_index = 0;
            std::vector<ProbeUpdate> structural;
            std::vector<ProbeUpdate> scalar;
            bool phase1_done = false;
            bool failed = false;
            std::vector<std::uint8_t> block;
            // eGrid `表头` 旁路：两阶段写完后 splice 回 144B 块。
            std::vector<std::uint8_t> grid_head;
            bool has_grid_head = false;
        };
        std::vector<WritePlan> plans(items.size());
        for (std::size_t i = 0; i < items.size(); ++i) {
            plans[i].request_index = item_requests[i];
            plans[i].has_grid_head = has_grid_head_slots[i];
            if (plans[i].has_grid_head) {
                plans[i].grid_head = std::move(grid_head_slots[i]);
            }
            for (const ProbeUpdate& update : items[i].updates) {
                if (update.kind == ProbeValueKind::kBytes ||
                    update.kind == ProbeValueKind::kText) {
                    plans[i].structural.push_back(update);
                } else {
                    plans[i].scalar.push_back(update);
                }
            }
        }

        WindowPropertyProbe probe;
        std::string warning;

        // 阶段 1：结构型属性（或无任何有效属性时取当前默认块）。
        std::vector<ProbeWriteItem> phase1;
        std::vector<std::size_t> phase1_plans;
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (!plans[i].structural.empty() || plans[i].scalar.empty()) {
                ProbeWriteItem item;
                item.lib = items[i].lib;
                item.type_code = items[i].type_code;
                item.updates = plans[i].structural;
                phase1.push_back(std::move(item));
                phase1_plans.push_back(i);
            }
        }
        if (!phase1.empty()) {
            std::vector<ProbeWriteBlock> results;
            if (!probe.write(phase1, results, warning)) {
                // 阶段 1 子进程失败：只影响结构型条目；仅标量条目仍可尝试。
                for (const std::size_t i : phase1_plans) {
                    WritePlan& plan = plans[i];
                    plan.failed = true;
                    diagnostics_.add_nonfatal(
                        child_path(
                            property_writes_[plan.request_index].path, "属性"),
                        "属性块写回失败（按空扩展处理）: " + warning);
                }
            } else {
                for (std::size_t i = 0; i < results.size(); ++i) {
                    WritePlan& plan = plans[phase1_plans[i]];
                    if (!results[i].ok) {
                        plan.failed = true;
                        diagnostics_.add_nonfatal(
                            child_path(
                                property_writes_[plan.request_index].path,
                                "属性"),
                            "属性块写回失败（按空扩展处理）: " +
                                results[i].error);
                        continue;
                    }
                    plan.phase1_done = true;
                    plan.block = std::move(results[i].block);
                }
            }
        }

        // 阶段 2：标量属性（以阶段 1 的块为 base；仅标量时 base 为空）。
        std::vector<ProbeWriteItem> phase2;
        std::vector<std::size_t> phase2_plans;
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (plans[i].failed || plans[i].scalar.empty()) continue;
            ProbeWriteItem item;
            item.lib = items[i].lib;
            item.type_code = items[i].type_code;
            if (plans[i].phase1_done) item.base_block = plans[i].block;
            item.updates = plans[i].scalar;
            phase2.push_back(std::move(item));
            phase2_plans.push_back(i);
        }
        if (!phase2.empty()) {
            std::vector<ProbeWriteBlock> results;
            if (!probe.write(phase2, results, warning)) {
                for (const std::size_t i : phase2_plans) {
                    WritePlan& plan = plans[i];
                    plan.failed = true;
                    diagnostics_.add_nonfatal(
                        child_path(
                            property_writes_[plan.request_index].path, "属性"),
                        "属性块写回失败（按空扩展处理）: " + warning);
                }
            } else {
                for (std::size_t i = 0; i < results.size(); ++i) {
                    WritePlan& plan = plans[phase2_plans[i]];
                    if (!results[i].ok) {
                        plan.failed = true;
                        diagnostics_.add_nonfatal(
                            child_path(
                                property_writes_[plan.request_index].path,
                                "属性"),
                            "属性块写回失败（按空扩展处理）: " +
                                results[i].error);
                        continue;
                    }
                    plan.block = std::move(results[i].block);
                    plan.phase1_done = true;
                }
            }
        }

        // eGrid `表头`：两阶段标量写完后，把 GH 载荷直接 splice 回 144B
        // 属性块（偏移 132 的 i32 长度 + 载荷）。库不能写 UD1024，任何
        // 非 144B 的块（如 128B 短块）保持失败语义，不写坏块。
        for (WritePlan& plan : plans) {
            if (!plan.has_grid_head || plan.failed || !plan.phase1_done) {
                continue;
            }
            const PropertyWriteRequest& request =
                property_writes_[plan.request_index];
            const std::string props_path = child_path(request.path, "属性");
            if (plan.block.size() != 144) {
                diagnostics_.add_nonfatal(
                    props_path,
                    "`表头` 只能拼接到 144 字节属性块（实际 " +
                        std::to_string(plan.block.size()) +
                        " 字节，按空扩展处理）");
                plan.failed = true;
                continue;
            }
            const std::uint64_t grid_head_bytes = plan.grid_head.size();
            if (grid_head_bytes > 0xFFFFFFFFull) {
                diagnostics_.add_nonfatal(props_path, "`表头` 载荷过大（按空扩展处理）");
                plan.failed = true;
                continue;
            }
            // @116 = 3：非默认 GridHead 必需（form-egrid-extension.md §11.7）。
            plan.block[116] = 3;
            plan.block[117] = 0;
            plan.block[118] = 0;
            plan.block[119] = 0;
            plan.block.resize(132);
            const std::uint32_t length =
                static_cast<std::uint32_t>(plan.grid_head.size());
            plan.block.push_back(static_cast<std::uint8_t>(length));
            plan.block.push_back(static_cast<std::uint8_t>(length >> 8));
            plan.block.push_back(static_cast<std::uint8_t>(length >> 16));
            plan.block.push_back(static_cast<std::uint8_t>(length >> 24));
            plan.block.insert(plan.block.end(), plan.grid_head.begin(),
                              plan.grid_head.end());
        }

        for (const WritePlan& plan : plans) {
            if (plan.failed || !plan.phase1_done) continue;
            const PropertyWriteRequest& request =
                property_writes_[plan.request_index];
            if (request.version != nullptr) {
                const std::uint32_t declared = static_cast<std::uint32_t>(
                    request.version->as_int64(0));
                const std::uint32_t current = read_le_u32(plan.block);
                if (current != declared) {
                    diagnostics_.add_nonfatal(
                        child_path(request.path, "属性版本"),
                        "`属性版本` " + std::to_string(declared) +
                            " 与支持库当前版本 " + std::to_string(current) +
                            " 不一致（按空扩展处理）");
                    continue;
                }
            }
            if (request.is_self) {
                window.self_entry.extension_raw = plan.block;
            } else if (request.control_index < window.controls.size()) {
                window.controls[request.control_index].extension_raw =
                    plan.block;
            }
        }
    }

    void apply_cursor(const std::vector<std::uint8_t>& cursor,
                      model::Control& control, const std::string& path) {
        if (cursor.size() != control.cursor.size()) {
            diagnostics_.add(path,
                             "长度应为 4 字节，实际 " +
                                 std::to_string(cursor.size()));
        }
        for (std::size_t i = 0; i < control.cursor.size(); ++i) {
            control.cursor[i] = i < cursor.size() ? cursor[i] : 0;
        }
    }

    // 从 `原始标识` 读取一个 TAG/整数键；缺失时保持原值。
    void read_tag_field(Fields& fields, std::string_view key,
                        std::uint32_t& out) {
        const Value* value = fields.find(key);
        if (value == nullptr) return;
        std::uint32_t parsed = 0;
        std::string error;
        if (!parse_tag(*value, parsed, error)) {
            diagnostics_.add(fields.path_of(key), error);
            return;
        }
        out = parsed;
    }

    void apply_window_ids(model::WindowModel& window) {
        const Value* ids = root_.find("原始标识");
        if (ids == nullptr) return;
        if (!ids->is_object()) {
            diagnostics_.add("原始标识", "应为对象");
            return;
        }
        Fields fields(*ids, "原始标识", diagnostics_);
        read_tag_field(fields, "对象TAG", window.object_tag);
        read_tag_field(fields, "程序集TAG", window.asm_tag);
        read_tag_field(fields, "自身TAG", window.self_tag);
        window.self_entry.tag = window.self_tag;
        // 窗口自身条目的运行期值（地址/未知字段/状态高位）原样恢复。
        model::Control& self = window.self_entry;
        read_tag_field(fields, "地址", self.address);
        read_tag_field(fields, "未知1", self.unknown1);
        read_tag_field(fields, "常数", self.constant_value);
        read_tag_field(fields, "未知2", self.unknown2);
        if (fields.find("状态原始") != nullptr) {
            const std::int64_t raw_state = fields.int_value("状态原始", 0);
            self.state = (static_cast<std::uint32_t>(raw_state) & ~7u) |
                         state_bits(self.visible, self.disabled,
                                    self.focusable);
        }
        std::vector<std::uint8_t> header;
        if (fields.hex_value("头部", header)) {
            if (header.size() != kEntryHeaderSize) {
                diagnostics_.add(fields.path_of("头部"),
                                 "长度应为 20 字节，实际 " +
                                     std::to_string(header.size()));
            } else {
                self.header_raw = std::move(header);
            }
        }
    }

    // 事件号：支持库事件名优先（非严格 form.json 的 `{ "事件名": "方法" }`
    // 映射），找不到时回退数字；两者都没有时按 0 并给 warning。
    std::uint32_t resolve_event_id(std::uint32_t type_code,
                                   std::string_view name, bool has_number,
                                   std::int64_t number, const std::string& path) {
        if (!name.empty()) {
            const int index = types_.event_index(type_code, name);
            if (index >= 0) return static_cast<std::uint32_t>(index);
            if (has_number) {
                diagnostics_.add(path, "未知事件名「" + std::string(name) +
                                           "」，已回退 事件号 " +
                                           std::to_string(number));
                return static_cast<std::uint32_t>(number);
            }
            diagnostics_.add(path, "未知事件名「" + std::string(name) +
                                       "」，按事件号 0 处理");
            return 0;
        }
        if (has_number) return static_cast<std::uint32_t>(number);
        diagnostics_.add(path, "事件缺少 `事件` 名称与 `事件号`");
        return 0;
    }

    void parse_events(const Value& object, const std::string& path,
                      std::uint32_t type_code,
                      std::vector<model::EntryEvent>& out) {
        const Value* events = object.find("事件");
        if (events == nullptr) return;
        const std::string events_path = child_path(path, "事件");
        // 新格式：{ "事件名": "方法名" } 映射（值也可为 ""）。
        if (events->is_object()) {
            for (const auto& [key, value] : events->members()) {
                const std::string event_path = child_path(events_path, key);
                if (!value.is_string()) {
                    diagnostics_.add(event_path, "事件值应为方法名字符串");
                    continue;
                }
                model::EntryEvent event;
                // `#<数字>` 是渲染端无法解析事件名时的回退键。
                if (key.size() > 1 && key.front() == '#') {
                    std::uint64_t number = 0;
                    bool digits = true;
                    for (std::size_t i = 1; i < key.size(); ++i) {
                        if (key[i] < '0' || key[i] > '9') {
                            digits = false;
                            break;
                        }
                        number = number * 10 +
                                 static_cast<std::uint64_t>(key[i] - '0');
                        if (number > 0xFFFFFFFFull) {
                            digits = false;
                            break;
                        }
                    }
                    if (digits) {
                        event.event_id = static_cast<std::uint32_t>(number);
                    } else {
                        event.event_id = resolve_event_id(
                            type_code, key, false, 0, event_path);
                    }
                } else {
                    event.event_id = resolve_event_id(
                        type_code, key, false, 0, event_path);
                }
                event.method_name = value.as_string();
                event.json_path = event_path;
                out.push_back(std::move(event));
            }
            return;
        }
        if (!events->is_array()) {
            diagnostics_.add(events_path, "应为对象映射或数组");
            return;
        }
        for (std::size_t i = 0; i < events->items().size(); ++i) {
            const std::string event_path = index_path(events_path, i);
            const Value& item = events->items()[i];
            if (!item.is_object()) {
                diagnostics_.add(event_path, "事件项应为对象");
                continue;
            }
            Fields fields(item, event_path, diagnostics_);
            warn_unknown_fields(fields, kEventKeys, "事件", diagnostics_);
            model::EntryEvent event;
            const bool has_number = fields.find("事件号") != nullptr;
            const std::int64_t number = fields.int_value("事件号", 0);
            const std::string name = fields.string_value("事件", "");
            event.event_id = resolve_event_id(type_code, name, has_number,
                                              number, event_path);
            event.method_name = fields.string_value("方法", "");
            event.json_path = event_path;
            read_tag_field(fields, "方法TAG", event.method_tag);
            out.push_back(std::move(event));
        }
    }

    // 控件/菜单 `原始标识.TAG`（存在时沿用，便于后续批次保留 TAG）。
    // TAG 是否与工程内其他条目重复由共享分配器裁决（重复时诊断并重分配）。
    std::uint32_t read_entry_tag(const Value& value, const std::string& path,
                                 std::uint32_t fallback_space) {
        std::uint32_t tag = 0;
        const Value* ids = value.find("原始标识");
        if (ids != nullptr) {
            if (!ids->is_object()) {
                diagnostics_.add(child_path(path, "原始标识"), "应为对象");
            } else {
                Fields fields(*ids, child_path(path, "原始标识"),
                              diagnostics_);
                read_tag_field(fields, "TAG", tag);
            }
        }
        if (tag == 0 || (tag >> 24) != fallback_space) {
            return tags_.allocate(fallback_space);
        }
        if (!tags_.claim_explicit(tag)) {
            const std::uint32_t fresh = tags_.allocate(fallback_space);
            diagnostics_.add_nonfatal(
                child_path(path, "原始标识.TAG"),
                "条目 TAG " + common::format_hex_u32(tag, 8, "0x") +
                    " 与工程内其他控件/菜单重复，已重新分配为 " +
                    common::format_hex_u32(fresh, 8, "0x"));
            return fresh;
        }
        return tag;
    }

    void parse_menus(model::WindowModel& window) {
        const Value* menus = root_.find("菜单");
        if (menus == nullptr) return;
        if (!menus->is_array()) {
            diagnostics_.add("菜单", "应为数组");
            return;
        }
        const std::vector<Value>& items = menus->items();
        window.menus.reserve(items.size());
        for (std::size_t i = 0; i < items.size(); ++i) {
            const std::string path = index_path("菜单", i);
            const Value& item = items[i];
            if (!item.is_object()) {
                diagnostics_.add(path, "菜单项应为对象");
                continue;
            }
            Fields fields(item, path, diagnostics_);

            model::Menu menu;
            menu.tag = read_entry_tag(item, path, 0x26u);
            if (fields.find("条目序号") != nullptr) {
                menu.physical_index = static_cast<std::uint32_t>(
                    fields.int_value("条目序号", 0));
                menu.has_physical_index = true;
            }

            std::string type_error;
            const std::string type_name =
                fields.string_value("组件类型", "菜单");
            menu.type_code = types_.resolve(type_name, type_error);
            if (menu.type_code == 0 && !type_error.empty() &&
                type_name != "菜单") {
                diagnostics_.add(fields.path_of("组件类型"), type_error);
            }
            check_unknown_keys(fields, kMenuKeys, menu.type_code, "菜单",
                               false);

            // `原始名称` 优先：空名菜单的 `名称` 只是 et 兼容占位。
            if (fields.find("原始名称") != nullptr) {
                menu.name = fields.string_value("原始名称", "");
            } else {
                menu.name = fields.string_value("名称", "");
            }
            menu.text = fields.string_value("文本", "");
            menu.hotkey = static_cast<std::uint32_t>(
                fields.int_value("热键", 0));
            menu.level = static_cast<std::uint32_t>(
                fields.int_value("级别", 0));
            menu.visible = fields.bool_value("可视", true);
            menu.disabled = fields.bool_value("禁止", false);
            menu.selected = fields.bool_value("选中", false);
            if (!menu.visible) menu.flags |= 1u;
            if (menu.disabled) menu.flags |= 2u;
            if (menu.selected) menu.flags |= 4u;

            const Value* keep = item.find("结构保留");
            if (keep != nullptr) {
                if (!keep->is_object()) {
                    diagnostics_.add(child_path(path, "结构保留"), "应为对象");
                } else {
                    Fields keep_fields(*keep, child_path(path, "结构保留"),
                                       diagnostics_);
                    warn_unknown_fields(keep_fields, kMenuStructureKeys,
                                        "菜单结构保留", diagnostics_);
                    std::vector<std::uint8_t> header;
                    if (keep_fields.hex_value("头部", header)) {
                        if (header.size() != kEntryHeaderSize) {
                            diagnostics_.add(
                                keep_fields.path_of("头部"),
                                "长度应为 20 字节，实际 " +
                                    std::to_string(header.size()));
                        } else {
                            menu.header_raw = std::move(header);
                        }
                    }
                    (void)keep_fields.hex_value("中段", menu.mid_raw);
                    std::vector<std::uint8_t> link;
                    if (keep_fields.hex_value("链接槽", link)) {
                        if (link.size() != kMenuMidTailSize) {
                            diagnostics_.add(
                                keep_fields.path_of("链接槽"),
                                "长度应为 4 字节，实际 " +
                                    std::to_string(link.size()));
                        } else {
                            menu.mid_raw.insert(menu.mid_raw.end(),
                                                link.begin(), link.end());
                            menu.mid_has_link = true;
                        }
                    }
                }
            }
            parse_events(item, path, menu.type_code, menu.events);
            window.menus.push_back(std::move(menu));
        }
    }

    void parse_control_array(const Value& object, const std::string& path,
                             model::WindowModel& window) {
        const Value* children = object.find("子控件");
        if (children == nullptr) return;
        if (!children->is_array()) {
            diagnostics_.add(child_path(path, "子控件"), "应为数组");
            return;
        }
        const std::vector<Value>& items = children->items();
        for (std::size_t i = 0; i < items.size(); ++i) {
            const std::string child = index_path(child_path(path, "子控件"), i);
            if (!items[i].is_object()) {
                diagnostics_.add(child, "控件应为对象");
                continue;
            }
            (void)parse_control(items[i], child, 0, window);
        }
    }

    std::uint32_t parse_control(const Value& value, const std::string& path,
                                std::uint32_t parent_tag,
                                model::WindowModel& window) {
        Fields fields(value, path, diagnostics_);
        model::Control control;
        control.tag = read_entry_tag(value, path, 0x16u);
        control.parent_tag = parent_tag;
        control.name = fields.string_value("名称", "");
        if (fields.find("条目序号") != nullptr) {
            control.physical_index = static_cast<std::uint32_t>(
                fields.int_value("条目序号", 0));
            control.has_physical_index = true;
        }

        std::string type_error;
        const std::string type_name = fields.string_value("组件类型", "");
        control.type_code = types_.resolve(type_name, type_error);
        if (control.type_code == 0 && !type_error.empty()) {
            diagnostics_.add(fields.path_of("组件类型"), type_error);
        }
        check_unknown_keys(fields, kControlKeys, control.type_code, "控件",
                           true);

        control.x = static_cast<std::int32_t>(fields.int_value("左边", 0));
        control.y = static_cast<std::int32_t>(fields.int_value("顶边", 0));
        control.w = static_cast<std::int32_t>(fields.int_value("宽度", 0));
        control.h = static_cast<std::int32_t>(fields.int_value("高度", 0));
        control.visible = fields.bool_value("可视", true);
        control.disabled = fields.bool_value("禁止", false);
        control.focusable = fields.bool_value("可获焦点", false);
        control.state =
            state_bits(control.visible, control.disabled, control.focusable);
        control.marker = fields.string_value("标记", "");

        // `原始标识` 保存人类字段无法表达的数值；缺失时保持默认。
        // `子TAG` 是父内子顺序/未知子 TAG 的真值（子控件数组只表达树形）；
        // 缺失时回退到 `子控件` 数组顺序（旧 JSON）。
        std::vector<std::uint32_t> explicit_children;
        bool has_explicit_children = false;
        const Value* ids = value.find("原始标识");
        if (ids != nullptr) {
            if (!ids->is_object()) {
                diagnostics_.add(child_path(path, "原始标识"), "应为对象");
            } else {
                Fields id_fields(*ids, child_path(path, "原始标识"),
                                 diagnostics_);
                std::uint32_t address = 0;
                std::uint32_t unknown1 = 0;
                std::uint32_t constant = control.constant_value;
                std::uint32_t unknown2 = 0;
                std::int64_t raw_state = -1;
                std::vector<std::uint8_t> header;
                read_tag_field(id_fields, "地址", address);
                read_tag_field(id_fields, "未知1", unknown1);
                read_tag_field(id_fields, "常数", constant);
                read_tag_field(id_fields, "未知2", unknown2);
                if (id_fields.find("状态原始") != nullptr) {
                    raw_state = id_fields.int_value("状态原始", -1);
                }
                control.address = address;
                control.unknown1 = unknown1;
                control.constant_value = constant;
                control.unknown2 = unknown2;
                if (raw_state >= 0) {
                    // 保留 state 高位/未知位，再用 bool 覆盖 bit0..2。
                    control.state =
                        (static_cast<std::uint32_t>(raw_state) & ~7u) |
                        state_bits(control.visible, control.disabled,
                                   control.focusable);
                }
                if (id_fields.hex_value("头部", header)) {
                    if (header.size() != kEntryHeaderSize) {
                        diagnostics_.add(
                            id_fields.path_of("头部"),
                            "长度应为 20 字节，实际 " +
                                std::to_string(header.size()));
                    } else {
                        control.header_raw = std::move(header);
                    }
                }
                if (const Value* children = id_fields.find("子TAG");
                    children != nullptr) {
                    if (!children->is_array()) {
                        diagnostics_.add(id_fields.path_of("子TAG"),
                                         "应为数组");
                    } else {
                        has_explicit_children = true;
                        for (const Value& item : children->items()) {
                            std::uint32_t child_tag = 0;
                            std::string error;
                            if (!parse_tag(item, child_tag, error)) {
                                diagnostics_.add(
                                    id_fields.path_of("子TAG"), error);
                                continue;
                            }
                            explicit_children.push_back(child_tag);
                        }
                    }
                }
            }
        }

        std::vector<std::uint8_t> cursor;
        if (fields.hex_value("鼠标指针", cursor)) {
            apply_cursor(cursor, control, fields.path_of("鼠标指针"));
        }
        // `扩展数据` 优先（旧工程兼容）；否则登记 `属性`/`属性默认`，稍后
        // 批量动态写回。`属性默认` 表示全部属性等于库默认值（空 base 写回）。
        const bool has_extension =
            fields.hex_value("扩展数据", control.extension_raw);
        const bool properties_default = fields.bool_value("属性默认", false);
        const Value* control_properties = fields.find("属性");
        const bool has_control_properties =
            control_properties != nullptr &&
            !(control_properties->is_object() &&
              control_properties->members().empty());
        if (has_extension && properties_default) {
            diagnostics_.add_nonfatal(
                fields.path_of("属性默认"),
                "`扩展数据` 与 `属性默认` 同时存在，忽略 `属性默认`");
        }
        if (!has_extension) {
            if (properties_default && has_control_properties) {
                diagnostics_.add_nonfatal(
                    fields.path_of("属性默认"),
                    "`属性` 与 `属性默认` 同时存在，优先使用 `属性`");
            }
            if (has_control_properties) {
                request_property_write(path, control.type_code,
                                       control_properties,
                                       fields.find("属性版本"), false,
                                       window.controls.size());
            } else if (properties_default) {
                request_default_property_write(
                    path, control.type_code, fields.find("属性版本"), false,
                    window.controls.size());
            }
        }
        // txt 来源的扩展区是属性块，eform 需逐字节追加；`结构保留.尾`
        // 拆出的 tail_raw 也属于同一份属性数据。
        control.extension_is_property = true;
        const Structure structure = read_structure(value, path, diagnostics_);
        control.unknown28 = structure.unknown28;
        parse_events(value, path, control.type_code, control.events);

        const std::uint32_t tag = control.tag;
        const std::size_t index = window.controls.size();
        window.controls.push_back(std::move(control));
        if (structure.has_tail) {
            tails_.push_back({index, structure.tail});
        }

        std::vector<std::uint32_t> parsed_children;
        std::vector<std::optional<std::int64_t>> parsed_pages;
        const Value* children = value.find("子控件");
        if (children != nullptr && !children->is_array()) {
            diagnostics_.add(child_path(path, "子控件"), "应为数组");
        } else if (children != nullptr) {
            const std::vector<Value>& items = children->items();
            for (std::size_t i = 0; i < items.size(); ++i) {
                const std::string child =
                    index_path(child_path(path, "子控件"), i);
                if (!items[i].is_object()) {
                    diagnostics_.add(child, "控件应为对象");
                    continue;
                }
                parsed_children.push_back(
                    parse_control(items[i], child, tag, window));
                // e2t minimal 为含 0 页分隔符的容器输出 0 基 `子夹索引`；
                // 与 `子控件` 顺序配对收集，递归跳过非法子项不影响对齐。
                std::optional<std::int64_t> page;
                if (const Value* page_value = items[i].find("子夹索引");
                    page_value != nullptr) {
                    if (!page_value->is_integer_number()) {
                        diagnostics_.add(child_path(child, "子夹索引"),
                                         "应为整数");
                    } else {
                        page = page_value->as_int64();
                    }
                }
                parsed_pages.push_back(page);
            }
        }

        // `原始标识.子TAG` 是页边界（含 0 分隔符）的权威表达；缺失时按
        // e2t minimal 的 `子夹数` / 子夹 `子夹索引` 重建：
        //   child_tags = [页0 TAG…, 0, 页1 TAG…, 0, …, 页N-1 TAG…]
        if (has_explicit_children) {
            window.controls[index].child_tags = std::move(explicit_children);
        } else {
            std::vector<std::uint32_t> child_tags = std::move(parsed_children);
            const Value* count_value = value.find("子夹数");
            const bool has_count = count_value != nullptr;
            std::int64_t declared_count = 0;
            bool count_valid = true;
            if (has_count) {
                if (!count_value->is_integer_number()) {
                    diagnostics_.add(child_path(path, "子夹数"), "应为整数");
                    count_valid = false;
                } else {
                    declared_count = count_value->as_int64();
                    // 防止异常 JSON 触发巨量内存分配。
                    if (declared_count < 1 || declared_count > 1000000) {
                        diagnostics_.add(child_path(path, "子夹数"),
                                         "必须为 1..1000000 的整数");
                        count_valid = false;
                    }
                }
            }
            bool any_page = false;
            for (const auto& page : parsed_pages) {
                if (page.has_value()) any_page = true;
            }
            if (any_page) {
                bool valid = count_valid || !has_count;
                for (std::size_t i = 0; i < parsed_pages.size(); ++i) {
                    if (!parsed_pages[i].has_value()) {
                        diagnostics_.add(
                            index_path(child_path(path, "子控件"), i) +
                                ".子夹索引",
                            "存在 `子夹索引` 时每个直接子控件都必须提供");
                        valid = false;
                    }
                }
                std::int64_t max_index = -1;
                std::int64_t previous = -1;
                for (std::size_t i = 0; valid && i < parsed_pages.size(); ++i) {
                    const std::int64_t page = *parsed_pages[i];
                    if (page < 0) {
                        diagnostics_.add(
                            index_path(child_path(path, "子控件"), i) +
                                ".子夹索引",
                            "不能为负数");
                        valid = false;
                        break;
                    }
                    if (page < previous) {
                        diagnostics_.add(
                            index_path(child_path(path, "子控件"), i) +
                                ".子夹索引",
                            "必须随 `子控件` 顺序单调非降");
                        valid = false;
                        break;
                    }
                    previous = page;
                    if (page > max_index) max_index = page;
                }
                const std::int64_t page_total =
                    has_count && count_valid ? declared_count : max_index + 1;
                if (valid && has_count && count_valid) {
                    for (std::size_t i = 0; i < parsed_pages.size(); ++i) {
                        if (*parsed_pages[i] >= page_total) {
                            diagnostics_.add(
                                index_path(child_path(path, "子控件"), i) +
                                    ".子夹索引",
                                "超出 `子夹数` 页范围");
                            valid = false;
                            break;
                        }
                    }
                }
                if (valid) {
                    std::vector<std::uint32_t> rebuilt;
                    rebuilt.reserve(child_tags.size() +
                                    static_cast<std::size_t>(page_total - 1));
                    std::size_t cursor = 0;
                    for (std::int64_t page = 0; page < page_total; ++page) {
                        while (cursor < child_tags.size() &&
                               *parsed_pages[cursor] == page) {
                            rebuilt.push_back(child_tags[cursor++]);
                        }
                        if (page + 1 < page_total) rebuilt.push_back(0);
                    }
                    child_tags = std::move(rebuilt);
                }
            } else if (has_count && count_valid) {
                if (child_tags.empty()) {
                    // 只有页数、没有控件：N 页即 N-1 个 0 分隔符。
                    child_tags.assign(
                        static_cast<std::size_t>(declared_count - 1), 0);
                } else {
                    diagnostics_.add(
                        child_path(path, "子夹数"),
                        "存在 `子夹数` 时每个子控件都必须提供 `子夹索引`");
                }
            }
            window.controls[index].child_tags = std::move(child_tags);
        }
        return tag;
    }

    void finalize(model::WindowModel& window) {
        window.record_count = static_cast<std::uint32_t>(
            1 + window.controls.size() + window.menus.size());
        window.aligned = true;
        // 物理顺序：`条目序号` 存在时按它排序；全部缺失时回退旧行为
        // （控件先序 + 菜单声明序）。同时补齐 physical_index/control_tags。
        model::rebuild_control_tags(window);
        const std::vector<model::WindowEntryRef> entries =
            model::ordered_entries(window);

        // 最后一条物理条目是控件时，其末尾 4B 属于属性扩展（W26a 把
        // 它并入 `扩展数据`），这里拆回 tail_raw 以保持字节回环。
        // 有显式 `结构保留.尾` 时不拆，避免覆盖。
        std::size_t last_control = window.controls.size();
        bool last_is_control = false;
        if (!entries.empty() && !entries.back().menu) {
            last_control = entries.back().index;
            last_is_control = true;
        }
        bool last_has_explicit_tail = false;
        for (const auto& [index, tail] : tails_) {
            if (index == last_control) last_has_explicit_tail = true;
        }
        if (last_is_control && !last_has_explicit_tail &&
            last_control < window.controls.size()) {
            model::Control& last = window.controls[last_control];
            if (last.extension_raw.size() >= kTailSize) {
                const std::size_t split =
                    last.extension_raw.size() - kTailSize;
                last.tail_raw.assign(
                    last.extension_raw.begin() +
                        static_cast<std::ptrdiff_t>(split),
                    last.extension_raw.end());
                last.extension_raw.resize(split);
            }
        }

        for (const auto& [index, tail] : tails_) {
            // 兼容旧 JSON：根没有 `窗口间槽` 时，最后一条控件的 尾 是
            // 窗口之间的 4B 槽位（仅无菜单窗口会出现）。
            if (window.menus.empty() && !has_root_inter_slot_ &&
                last_is_control && index == last_control) {
                window.has_inter_window_slot = true;
                window.inter_window_slot.bytes = tail;
                window.inter_window_slot.size = tail.size();
                window.inter_window_slot_value = read_le_u32(tail);
            } else {
                window.controls[index].tail_raw = tail;
            }
        }

        // eform 追加规则：只有最后一条物理条目的末尾 4B 属于属性块；
        // 非最后控件的末尾 4B 是条目间链接/窗口间槽，不能当扩展数据
        // 追加到 eform（否则菜单前的控件整体多 4B，运行期窗口创建失败）。
        for (std::size_t i = 0; i < window.controls.size(); ++i) {
            model::Control& control = window.controls[i];
            const bool last = last_is_control && i == last_control;
            control.extension_is_property =
                !control.extension_raw.empty() ||
                (last && !control.tail_raw.empty());
            control.extension_tail_is_property = last;
        }
    }

    const FormJsonInput& input_;
    const Value& root_;
    const TypeResolver& types_;
    Diagnostics& diagnostics_;
    const ImageDirectory& images_;
    EntryTagAllocator& tags_;
    std::vector<std::pair<std::size_t, std::vector<std::uint8_t>>> tails_;
    // 根 `结构保留.地址槽`（窗口 i 的 slots[i]；末窗口另含 slots[i+1]）。
    std::vector<std::uint32_t> address_slots_;
    bool has_root_inter_slot_ = false;
    // 待批量动态写回的 `属性`（解析完成后一次子进程处理）。
    std::vector<PropertyWriteRequest> property_writes_;
};

// ---------- e2txt 1.2 form JSON 兼容 ----------
// e2txt 的 `.form.json` 与 ecxx 自有 schema 字段名不同：
//   e2txt: Controls/Children(索引)/DataType/ExtensionData/Left/Top/...
//   ecxx : 子控件(嵌套对象)/组件类型/扩展数据/左边/顶边/...
// 这里把 e2txt 形式翻译成 ecxx schema，再复用现有解析器；否则窗口能读出
// 数量但 controls=0，t2e 无法绑定控件名（整段语句退化为 TextCode）。
bool is_e2txt_form(const Value& root) {
    if (!root.is_object()) return false;
    if (root.find("子控件") != nullptr) return false;
    const Value* controls = root.find("Controls");
    return controls != nullptr && controls->is_array() &&
           !controls->items().empty();
}

Value translate_e2txt_entry(const Value& source) {
    Value out = Value::object();
    const auto copy_field = [&source, &out](const char* target,
                                            const char* field) {
        const Value* value = source.find(field);
        if (value != nullptr) out.set(target, *value);
    };
    copy_field("备注", "Comment");
    copy_field("鼠标指针", "Cursor");
    copy_field("组件类型", "DataType");
    copy_field("扩展数据", "ExtensionData");
    copy_field("名称", "Name");
    copy_field("标记", "Tag");
    copy_field("禁止", "Disable");
    copy_field("可视", "Visible");
    copy_field("左边", "Left");
    copy_field("顶边", "Top");
    copy_field("宽度", "Width");
    copy_field("高度", "Height");
    return out;
}

Value translate_e2txt_form(const Value& root) {
    const Value* controls_value = root.find("Controls");
    const std::vector<Value>& controls = controls_value->items();
    // Children 是扁平 Controls 数组的下标；先建父表，再从窗口根递归。
    std::vector<int> parent(controls.size(), -1);
    for (std::size_t i = 0; i < controls.size(); ++i) {
        const Value* children = controls[i].find("Children");
        if (children == nullptr || !children->is_array()) continue;
        for (const Value& child : children->items()) {
            if (!child.is_number()) continue;
            const std::int64_t index = child.as_int64(-1);
            // e2txt 1.2 对 `外形框`/`分组框` 会把容器自身写进自己的
            // Children（child == i）。自引用不是父关系，跳过，否则容器
            // 永远不可达、整棵子树被丢弃（source-rebuild-followup.md §2.5）。
            if (index >= 0 &&
                static_cast<std::size_t>(index) < controls.size() &&
                static_cast<std::size_t>(index) != i) {
                parent[static_cast<std::size_t>(index)] =
                    static_cast<int>(i);
            }
        }
    }
    std::size_t root_index = 0;
    for (std::size_t i = 0; i < controls.size(); ++i) {
        const Value* type = controls[i].find("DataType");
        if (type != nullptr && type->is_string() &&
            type->as_string() == "窗口") {
            root_index = i;
            break;
        }
    }
    // 每级子表：显式 Children + 顶层无父控件挂到窗口根部（e2txt 的顶层
    // 控件并不写在窗口条目的 Children 里）。
    std::vector<std::vector<std::size_t>> children_of(controls.size());
    for (std::size_t i = 0; i < controls.size(); ++i) {
        const Value* children = controls[i].find("Children");
        if (children == nullptr || !children->is_array()) continue;
        for (const Value& child : children->items()) {
            if (!child.is_number()) continue;
            const std::int64_t at = child.as_int64(-1);
            if (at < 0 ||
                static_cast<std::size_t>(at) >= controls.size() ||
                static_cast<std::size_t>(at) == root_index ||
                // 自引用（容器把自己列为子项）跳过，避免 build 递归重复。
                static_cast<std::size_t>(at) == i) {
                continue;
            }
            children_of[i].push_back(static_cast<std::size_t>(at));
        }
    }
    for (std::size_t i = 0; i < controls.size(); ++i) {
        if (i == root_index || parent[i] != -1) continue;
        children_of[root_index].push_back(i);
    }
    std::function<Value(std::size_t, int)> build =
        [&](std::size_t index, int depth) {
            Value out = translate_e2txt_entry(controls[index]);
            Value kids = Value::array();
            if (depth < 64) {
                for (const std::size_t child : children_of[index]) {
                    kids.push(build(child, depth + 1));
                }
            }
            out.set("子控件", std::move(kids));
            return out;
        };
    Value window = build(root_index, 0);
    if (const Value* name = root.find("Name"); name != nullptr) {
        window.set("名称", *name);
    }
    if (const Value* klass = root.find("Class"); klass != nullptr) {
        window.set("类名", *klass);
    }
    // e2txt 的 Menus 字段结构与控件类似，但当前样本均为空；非空时保留
    // 原数组（不支持时宁可不生成菜单，也不写坏结构）。
    window.set("菜单", Value::array());
    return window;
}

model::WindowModel empty_window(std::string_view file) {
    model::WindowModel window;
    window.name = window_stem(file);
    window.record_count = 1;
    window.aligned = true;
    return window;
}

}  // namespace

FormJsonResult parse_form_jsons(std::span<const FormJsonInput> inputs,
                                const FormJsonOptions& options) {
    FormJsonResult result;
    result.files = inputs.size();
    TypeResolver types(options);
    // 窗口图片外置目录只扫描一次，供全部 form 的 `@<id>` 引用共用。
    const ImageDirectory images = scan_image_directory(options.project_dir);
    result.windows.windows.reserve(inputs.size());

    // 第一遍：解析/翻译全部 form，并预扫描显式 `原始标识.TAG`。共享
    // 分配器先占住手写 TAG，隐式分配不会抢走后面文件的显式值。
    struct PreparedForm {
        bool parsed = false;
        std::string error;
        Value root;
    };
    std::vector<PreparedForm> prepared(inputs.size());
    std::unordered_map<std::uint32_t, std::size_t> explicit_tag_counts;
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        auto parsed = common::json::parse(inputs[i].json);
        if (!parsed.ok()) {
            prepared[i].error = parsed.status().to_string();
            continue;
        }
        Value root = std::move(parsed.value());
        if (is_e2txt_form(root)) root = translate_e2txt_form(root);
        collect_explicit_entry_tags(root, explicit_tag_counts);
        prepared[i].parsed = true;
        prepared[i].root = std::move(root);
    }
    EntryTagAllocator tag_allocator;
    for (const auto& [tag, count] : explicit_tag_counts) {
        (void)count;
        tag_allocator.reserve_explicit(tag);
    }

    // 第二遍：按输入顺序产出窗口模型与诊断（顺序与输入严格一致）。
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        const FormJsonInput& input = inputs[i];
        Diagnostics diagnostics(input.file, result.diagnostics);
        if (!prepared[i].parsed) {
            diagnostics.add("", "JSON 解析失败: " + prepared[i].error);
            ++result.failed_files;
            result.windows.windows.push_back(empty_window(input.file));
            continue;
        }
        const Value& root = prepared[i].root;
        if (!root.is_object()) {
            diagnostics.add("", "JSON 根节点不是对象");
            ++result.failed_files;
            result.windows.windows.push_back(empty_window(input.file));
            continue;
        }
        WindowParser parser(input, root, types, diagnostics, images,
                            tag_allocator);
        model::WindowModel window = parser.parse();
        // 地址槽归属：窗口 i 写 slots[i]，最后一个窗口另写 slots[i+1]。
        const std::vector<std::uint32_t>& slots = parser.address_slots();
        if (!slots.empty()) {
            const std::size_t index = result.windows.windows.size();
            std::vector<std::uint32_t>& all =
                result.windows.window_address_slots;
            if (all.size() < index + slots.size()) {
                all.resize(index + slots.size(), 0);
            }
            all[index] = slots[0];
            if (slots.size() >= 2) all[index + 1] = slots[1];
        }
        result.windows.windows.push_back(std::move(window));
    }
    return result;
}

FormJsonResult parse_form_json(std::string_view json, std::string_view file,
                               const FormJsonOptions& options) {
    const FormJsonInput input{std::string(file), std::string(json)};
    const std::span<const FormJsonInput> inputs(&input, 1);
    return parse_form_jsons(inputs, options);
}

}  // namespace ecxx::text
