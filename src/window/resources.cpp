// ecxx — 窗口 exe 资源（图标 / 清单 / 版本）发射（W25）
#include "window/resources.h"

#include "common/encoding.h"
#include "common/file_io.h"
#include "common/text_util.h"
#include "window/default_icon_data.inc"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace ecxx::window {
namespace {

constexpr std::uint32_t kMaxIconImages = 256;
constexpr const char* kGroupIconNameW = "DEFAULT_ICON";
// 静态 COFF 布局的 RT_ICON 起始 id：krnln_static.res 固定占用 1/2。
// 动态/独立（LinkImage）布局由调用方经 GroupIconLayout 传 1。
constexpr std::uint16_t kIconIdBase = 3;
constexpr std::uint16_t kVersionResourceId = 1;
// ECL RT_VERSION 的语言是 2052（0x0804 zh-CN），不是 0。
constexpr std::uint16_t kVersionLanguage = 2052;
// ECL 1.2.5.7 的 VS_VERSIONINFO 固定文案（UTF-8；写入时转 UTF-16LE）。
// FileDescription/ProductName 为空工程字段时的回退串，与 ECL 一致。
constexpr char kDefaultDescription[] = "易语言程序";
constexpr char kLegalCopyright[] = "作者版权所有 请尊重并使用正版";
constexpr char kCopyrightSuffix[] = " 版权所有";
constexpr char kComments[] = "本程序使用易语言编写(http://www.eyuyan.com)";

// ECL 1.2.5.7 静态编译窗口 exe 的 RT_MANIFEST id 1（lang 0）原文，461B。
constexpr char kManifest[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
    "<assembly xmlns=\"urn:schemas-microsoft-com:asm.v1\" "
    "manifestVersion=\"1.0\">"
    "<assemblyIdentity name=\"E.App\" processorArchitecture=\"x86\" "
    "version=\"5.2.0.0\" type=\"win32\"/>"
    "<dependency><dependentAssembly>"
    "<assemblyIdentity type=\"win32\" "
    "name=\"Microsoft.Windows.Common-Controls\" version=\"6.0.0.0\" "
    "processorArchitecture=\"x86\" "
    "publicKeyToken=\"6595b64144ccf1df\" language=\"*\" />"
    "</dependentAssembly></dependency></assembly>";
static_assert(sizeof(kManifest) - 1 == 461,
              "ECL manifest must be 461 bytes");

struct IconImage {
    std::uint8_t width = 0;
    std::uint8_t height = 0;
    std::uint8_t color_count = 0;
    std::uint8_t reserved = 0;
    std::uint16_t planes = 0;
    std::uint16_t bit_count = 0;
    std::uint32_t bytes = 0;
    std::uint32_t offset = 0;
};

std::uint16_t read_u16(std::span<const std::uint8_t> data,
                       std::size_t offset) {
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(data[offset]) |
        (static_cast<std::uint16_t>(data[offset + 1]) << 8));
}

std::uint32_t read_u32(std::span<const std::uint8_t> data,
                       std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

void append_u16(std::vector<std::uint8_t>& data, std::uint16_t value) {
    data.push_back(static_cast<std::uint8_t>(value & 0xFF));
    data.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
}

void append_u32(std::vector<std::uint8_t>& data, std::uint32_t value) {
    data.push_back(static_cast<std::uint8_t>(value & 0xFF));
    data.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
    data.push_back(static_cast<std::uint8_t>((value >> 16) & 0xFF));
    data.push_back(static_cast<std::uint8_t>((value >> 24) & 0xFF));
}

void pad4(std::vector<std::uint8_t>& data) {
    while ((data.size() % 4) != 0) data.push_back(0);
}

std::size_t align4(std::size_t value) {
    return (value + 3u) & ~static_cast<std::size_t>(3u);
}

void put_u16(std::vector<std::uint8_t>& data, std::size_t offset,
             std::uint16_t value) {
    data[offset] = static_cast<std::uint8_t>(value & 0xFF);
    data[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
}

void put_u32(std::vector<std::uint8_t>& data, std::size_t offset,
             std::uint32_t value) {
    data[offset] = static_cast<std::uint8_t>(value & 0xFF);
    data[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    data[offset + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    data[offset + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
}

// 资源 TYPE/NAME：序号（.res 中 `ff ff <id>`）或 UTF-16 字符串。
struct ResourceName {
    bool is_string = false;
    std::uint16_t id = 0;
    std::wstring wide;  // 仅 is_string 时保存，避免重复转换
    std::string text;   // UTF-8，仅用于诊断/去重
};

struct ResourceEntry {
    ResourceName type;
    ResourceName name;
    std::uint32_t data_version = 0;
    std::uint16_t memory_flags = 0;
    std::uint16_t language = 0;
    std::uint32_t version = 0;
    std::uint32_t characteristics = 0;
    std::vector<std::uint8_t> data;
    std::string source;  // 诊断用（.res 路径）
};

std::string describe_name(const ResourceName& name) {
    if (!name.is_string) return "#" + std::to_string(name.id);
    return "\"" + name.text + "\"";
}

common::Status parse_resource_name(std::span<const std::uint8_t> header,
                                   std::size_t& position,
                                   ResourceName& out) {
    if (position + 2 > header.size()) {
        return common::Status::failure("资源名字越界", position);
    }
    if (header[position] == 0xFF && header[position + 1] == 0xFF) {
        if (position + 4 > header.size()) {
            return common::Status::failure("资源序号名字越界", position);
        }
        out.is_string = false;
        out.id = read_u16(header, position + 2);
        out.wide.clear();
        out.text.clear();
        position += 4;
        return {};
    }
    std::wstring wide;
    while (true) {
        if (position + 2 > header.size()) {
            return common::Status::failure("资源字符串名字未以 NUL 结束",
                                           position);
        }
        const std::uint16_t ch = read_u16(header, position);
        position += 2;
        if (ch == 0) break;
        wide.push_back(static_cast<wchar_t>(ch));
    }
    auto utf8 = common::wide_to_utf8(wide);
    if (!utf8.ok()) {
        return common::Status::failure(
            "资源名字不是合法 UTF-16: " + utf8.status().to_string(),
            position);
    }
    out.is_string = true;
    out.wide = std::move(wide);
    out.text = utf8.take();
    return {};
}

// 解析单个标准 VC `.res`（32B 空资源头 + RESOURCEHEADER 序列）。
common::Status parse_library_res_file(std::string_view path,
                                      std::vector<ResourceEntry>& out) {
    auto file = common::read_all(path);
    if (!file.ok()) {
        return common::Status::failure(
            "读取支持库资源失败: " + std::string(path) + ": " +
            file.status().to_string());
    }
    const std::vector<std::uint8_t>& data = file.value();
    if (data.size() < 32) {
        return common::Status::failure(
            "支持库资源文件小于 32 字节: " + std::string(path));
    }
    const std::span<const std::uint8_t> all(data);
    std::size_t offset = 32;
    while (offset + 8 <= data.size()) {
        const std::uint32_t data_size = read_u32(all, offset);
        const std::uint32_t header_size = read_u32(all, offset + 4);
        if (data_size == 0 && header_size == 0) break;  // 尾部填充
        if (header_size < 32 ||
            static_cast<std::uint64_t>(offset) + header_size > data.size()) {
            return common::Status::failure(
                "支持库资源 header_size 越界: " + std::string(path), offset);
        }
        if (static_cast<std::uint64_t>(offset) + header_size + data_size >
            data.size()) {
            return common::Status::failure(
                "支持库资源 data_size 越界: " + std::string(path), offset);
        }
        const std::span<const std::uint8_t> header(data.data() + offset,
                                                   header_size);
        std::size_t position = 8;
        ResourceEntry entry;
        if (auto status = parse_resource_name(header, position, entry.type);
            !status.ok()) {
            return common::Status::failure(
                "支持库资源 TYPE 解析失败: " + std::string(path) + ": " +
                    status.to_string(),
                offset + position);
        }
        if (auto status = parse_resource_name(header, position, entry.name);
            !status.ok()) {
            return common::Status::failure(
                "支持库资源 NAME 解析失败: " + std::string(path) + ": " +
                    status.to_string(),
                offset + position);
        }
        // VC .res：TYPE 与 NAME 连续存放，两者都读完后才补 4 字节对齐。
        position = align4(position);
        if (position + 16 > header_size) {
            return common::Status::failure(
                "支持库资源头部字段越界: " + std::string(path), offset);
        }
        entry.data_version = read_u32(header, position);
        position += 4;
        entry.memory_flags = read_u16(header, position);
        position += 2;
        entry.language = read_u16(header, position);
        position += 2;
        entry.version = read_u32(header, position);
        position += 4;
        entry.characteristics = read_u32(header, position);
        entry.data.assign(data.begin() + static_cast<std::ptrdiff_t>(
                                             offset + header_size),
                          data.begin() + static_cast<std::ptrdiff_t>(
                                             offset + header_size + data_size));
        entry.source = std::string(path);
        out.push_back(std::move(entry));
        offset = align4(static_cast<std::size_t>(offset) + header_size +
                        data_size);
    }
    return {};
}

void append_resource_name(std::vector<std::uint8_t>& out,
                          const ResourceName& name) {
    if (!name.is_string) {
        out.push_back(0xFF);
        out.push_back(0xFF);
        append_u16(out, name.id);
        return;
    }
    for (const wchar_t ch : name.wide) {
        append_u16(out, static_cast<std::uint16_t>(ch));
    }
    append_u16(out, 0);
}

void append_resource_entry(std::vector<std::uint8_t>& out,
                           const ResourceEntry& entry) {
    std::vector<std::uint8_t> header;
    header.reserve(64);
    append_u32(header, static_cast<std::uint32_t>(entry.data.size()));
    append_u32(header, 0);  // HeaderSize 占位
    // TYPE 与 NAME 连续存放，两者都写完后统一补齐 4 字节。
    append_resource_name(header, entry.type);
    append_resource_name(header, entry.name);
    pad4(header);
    append_u32(header, entry.data_version);
    append_u16(header, entry.memory_flags);
    append_u16(header, entry.language);
    append_u32(header, entry.version);
    append_u32(header, entry.characteristics);
    put_u32(header, 4, static_cast<std::uint32_t>(header.size()));
    out.insert(out.end(), header.begin(), header.end());
    out.insert(out.end(), entry.data.begin(), entry.data.end());
    pad4(out);
}

std::string name_identity(const ResourceName& name) {
    return (name.is_string ? "S" : "O") +
           (name.is_string ? name.text : std::to_string(name.id));
}

std::string entry_identity(const ResourceEntry& entry) {
    return name_identity(entry.type) + "\x1F" + name_identity(entry.name) +
           "\x1F" + std::to_string(entry.language);
}

// RT_GROUP_CURSOR 数据：u16 reserved/type/count + count × 14B
// （width/height/planes/bitcount/bytesInRes/id），id 在每项 +12。
common::Status rewrite_group_cursor(
    ResourceEntry& entry,
    const std::unordered_map<std::uint16_t, std::uint16_t>& cursor_map,
    LibraryResourceMergeStats& stats) {
    if (entry.data.size() < 6) {
        stats.warnings.push_back(entry.source +
                                 ": RT_GROUP_CURSOR 数据小于 6 字节，未重排");
        return {};
    }
    const std::uint16_t count = read_u16(entry.data, 4);
    if (static_cast<std::size_t>(count) * 14u + 6u > entry.data.size()) {
        stats.warnings.push_back(entry.source +
                                 ": RT_GROUP_CURSOR 项数越界，未重排");
        return {};
    }
    for (std::uint16_t i = 0; i < count; ++i) {
        const std::size_t id_offset =
            6u + static_cast<std::size_t>(i) * 14u + 12u;
        const std::uint16_t old_id = read_u16(entry.data, id_offset);
        const auto found = cursor_map.find(old_id);
        if (found == cursor_map.end()) {
            stats.warnings.push_back(
                entry.source + ": RT_GROUP_CURSOR " +
                describe_name(entry.name) + " 引用的光标 #" +
                std::to_string(old_id) + " 不在同一 .res 中，保持原值");
            continue;
        }
        put_u16(entry.data, id_offset, found->second);
    }
    return {};
}

// VS_VERSIONINFO 的键名都是 ASCII；按 UTF-16LE 写并补 NUL。
void append_ascii_utf16(std::vector<std::uint8_t>& data,
                        std::string_view text) {
    for (const char ch : text) {
        append_u16(data, static_cast<std::uint16_t>(
                             static_cast<unsigned char>(ch)));
    }
    append_u16(data, 0);
}

// 构造一个 VS_VERSIONINFO 节点。value_length 按 Win32 约定：根节点/翻译
// 值是字节数，字符串值是 UTF-16 码元数（含 NUL）。child 必须已是 4 字节
// 对齐的完整节点。
std::vector<std::uint8_t> make_version_node(
    std::string_view key, std::uint16_t value_length, std::uint16_t type,
    std::span<const std::uint8_t> value,
    const std::vector<std::vector<std::uint8_t>>& children) {
    std::vector<std::uint8_t> node;
    append_u16(node, 0);  // wLength 占位
    append_u16(node, value_length);
    append_u16(node, type);
    append_ascii_utf16(node, key);
    pad4(node);
    node.insert(node.end(), value.begin(), value.end());
    pad4(node);
    for (const std::vector<std::uint8_t>& child : children) {
        node.insert(node.end(), child.begin(), child.end());
    }
    if (node.size() > 0xFFFF) {
        node.clear();
        return node;
    }
    const auto length = static_cast<std::uint16_t>(node.size());
    node[0] = static_cast<std::uint8_t>(length & 0xFF);
    node[1] = static_cast<std::uint8_t>((length >> 8) & 0xFF);
    return node;
}

std::vector<std::uint8_t> utf16_value(std::string_view utf8,
                                      std::uint16_t* words) {
    std::vector<std::uint8_t> value;
    auto wide = common::utf8_to_wide(utf8);
    if (!wide.ok()) {
        *words = 0;
        return value;
    }
    for (const wchar_t ch : wide.value()) {
        append_u16(value, static_cast<std::uint16_t>(ch));
    }
    append_u16(value, 0);
    *words = static_cast<std::uint16_t>(wide.value().size() + 1);
    return value;
}

std::vector<std::uint8_t> make_string_node(std::string_view key,
                                           std::string_view value_utf8) {
    std::uint16_t words = 0;
    const std::vector<std::uint8_t> value = utf16_value(value_utf8, &words);
    // words==0 表示 UTF-8→UTF-16 失败；返回空让调用方整体失败。
    if (words == 0) return {};
    return make_version_node(key, words, 1, value, {});
}

std::string version_text(const WindowVersion& version) {
    return std::to_string(version.major) + "." +
           std::to_string(version.minor) + "." +
           std::to_string(version.build) + "." +
           std::to_string(version.revision);
}

// ECL 1.2.5.7 的 RT_VERSION。逐字段与 ECL 对齐：
// - VS_FIXEDFILEINFO.dwStrucVersion 为 0（不是标准的 0x00010000）；
// - 文件版本与产品版本取同一个 4 段号；
// - ProductName/FileDescription 来自工程 名称/描述，空回退 `易语言程序`；
// - 作者非空 → CompanyName=作者、LegalCopyright=作者+" 版权所有"；
//   作者空 → 不写 CompanyName、LegalCopyright 用固定串；
// - dwFileType EXE=1 / DLL=2；
// - StringTable 键 "080404B0"（lang 2052 / UTF-16 代码页）；
// - StringFileInfo/VarFileInfo/StringTable 的 wType 为 0，字符串项为 1。
// 任一字符串节点超过 0xFFFF 字节（C++ 限制）时返回空，调用方视为构造失败，
// 不写出非法结构（ECL 的 16 位长度回绕是已知缺陷，不复刻）。
std::vector<std::uint8_t> build_version_resource(
    const WindowVersion& version) {
    std::vector<std::uint8_t> fixed(52, 0);
    auto put_u32 = [&fixed](std::size_t offset, std::uint32_t value) {
        fixed[offset + 0] = static_cast<std::uint8_t>(value & 0xFF);
        fixed[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
        fixed[offset + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
        fixed[offset + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
    };
    const std::uint32_t file_ms =
        (static_cast<std::uint32_t>(version.major) << 16) | version.minor;
    const std::uint32_t file_ls =
        (static_cast<std::uint32_t>(version.build) << 16) | version.revision;
    put_u32(0, 0xFEEF04BD);  // dwSignature
    put_u32(4, 0x00000000);  // dwStrucVersion（ECL 实测为 0）
    put_u32(8, file_ms);     // dwFileVersionMS
    put_u32(12, file_ls);    // dwFileVersionLS
    put_u32(16, file_ms);    // dwProductVersionMS
    put_u32(20, file_ls);    // dwProductVersionLS
    put_u32(24, 0);          // dwFileFlagsMask
    put_u32(28, 0);          // dwFileFlags
    put_u32(32, 4);          // dwFileOS = VOS_WIN32
    put_u32(36, version.file_type == 0 ? 1 : version.file_type);  // fileType
    put_u32(40, 0);          // dwFileSubtype
    put_u32(44, 0);          // dwFileDateMS
    put_u32(48, 0);          // dwFileDateLS

    const std::string text = version_text(version);
    const std::string file_description = version.file_description.empty()
                                             ? std::string(kDefaultDescription)
                                             : version.file_description;
    const std::string product_name = version.product_name.empty()
                                         ? std::string(kDefaultDescription)
                                         : version.product_name;
    const bool has_author = !version.company_name.empty();
    const std::string copyright =
        has_author ? version.company_name + kCopyrightSuffix
                   : std::string(kLegalCopyright);

    std::vector<std::vector<std::uint8_t>> strings;
    strings.push_back(make_string_node("FileVersion", text));
    strings.push_back(make_string_node("FileDescription", file_description));
    strings.push_back(make_string_node("ProductName", product_name));
    strings.push_back(make_string_node("ProductVersion", text));
    if (has_author) {
        strings.push_back(
            make_string_node("CompanyName", version.company_name));
    }
    strings.push_back(make_string_node("LegalCopyright", copyright));
    strings.push_back(make_string_node("Comments", kComments));
    // 任一节点构造失败（超长/编码失败）→ 整体失败，禁止写出非法结构。
    for (const std::vector<std::uint8_t>& node : strings) {
        if (node.empty()) return {};
    }

    std::vector<std::uint8_t> string_table = make_version_node(
        "080404B0", 0, 0, {}, strings);
    if (string_table.empty()) return {};
    std::vector<std::uint8_t> string_file_info =
        make_version_node("StringFileInfo", 0, 0, {}, {string_table});
    if (string_file_info.empty()) return {};

    const std::vector<std::uint8_t> translation = {
        0x04, 0x08, 0xB0, 0x04};  // 0x0804 langID / 0x04B0 codepage
    const std::vector<std::uint8_t> translation_node =
        make_version_node("Translation", 4, 0, translation, {});
    if (translation_node.empty()) return {};
    std::vector<std::uint8_t> var_file_info =
        make_version_node("VarFileInfo", 0, 0, {}, {translation_node});
    if (var_file_info.empty()) return {};

    return make_version_node("VS_VERSION_INFO", 52, 0, fixed,
                             {string_file_info, var_file_info});
}

// 解析标准 .ico（ICONDIR + ICONDIRENTRY[]）。失败返回 false。
bool parse_ico(std::span<const std::uint8_t> ico,
               std::vector<IconImage>& images) {
    images.clear();
    if (ico.size() < 6 || read_u16(ico, 0) != 0 || read_u16(ico, 2) != 1) {
        return false;
    }
    const std::uint16_t count = read_u16(ico, 4);
    if (count == 0 || count > kMaxIconImages ||
        6u + static_cast<std::size_t>(count) * 16u > ico.size()) {
        return false;
    }
    images.reserve(count);
    for (std::uint16_t i = 0; i < count; ++i) {
        const std::size_t entry = 6u + static_cast<std::size_t>(i) * 16u;
        IconImage image;
        image.width = ico[entry + 0];
        image.height = ico[entry + 1];
        image.color_count = ico[entry + 2];
        image.reserved = ico[entry + 3];
        image.planes = read_u16(ico, entry + 4);
        image.bit_count = read_u16(ico, entry + 6);
        image.bytes = read_u32(ico, entry + 8);
        image.offset = read_u32(ico, entry + 12);
        if (image.bytes == 0 ||
            static_cast<std::uint64_t>(image.offset) + image.bytes >
                ico.size()) {
            return false;
        }
        images.push_back(image);
    }
    return true;
}

struct DefaultImage {
    const std::uint8_t* data;
    std::size_t size;
    std::uint8_t width;
    std::uint8_t height;
    std::uint8_t color_count;
    std::uint16_t planes;
    std::uint16_t bit_count;
};

constexpr DefaultImage kDefaultImages[] = {
    {detail::kDefaultIcon3, sizeof(detail::kDefaultIcon3), 16, 16, 16, 0, 0},
    {detail::kDefaultIcon4, sizeof(detail::kDefaultIcon4), 32, 32, 16, 0, 0},
    {detail::kDefaultIcon5, sizeof(detail::kDefaultIcon5), 48, 48, 16, 0, 0},
};

// GRPICONDIR：u16 reserved/type/count + 14B entry（宽/高/色数/保留/
// 平面/位深/字节数/图标 id）。
std::vector<std::uint8_t> build_group_icon(
    const std::vector<IconImage>& images, std::uint16_t icon_id_base) {
    std::vector<std::uint8_t> group;
    group.reserve(6 + images.size() * 14);
    append_u16(group, 0);
    append_u16(group, 1);
    append_u16(group, static_cast<std::uint16_t>(images.size()));
    for (std::size_t i = 0; i < images.size(); ++i) {
        const IconImage& image = images[i];
        group.push_back(image.width);
        group.push_back(image.height);
        group.push_back(image.color_count);
        group.push_back(image.reserved);
        append_u16(group, image.planes);
        append_u16(group, image.bit_count);
        append_u32(group, image.bytes);
        append_u16(group, static_cast<std::uint16_t>(icon_id_base + i));
    }
    return group;
}

#if defined(_WIN32)

common::Status update_status(const char* what) {
    return common::Status::failure(std::string("窗口资源: ") + what +
                                   " 失败（Windows error " +
                                   std::to_string(GetLastError()) + "）");
}

common::Status dll_update_status(const char* what) {
    return common::Status::failure(std::string("DLL 资源: ") + what +
                                   " 失败（Windows error " +
                                   std::to_string(GetLastError()) + "）");
}

// 向已打开的 PE 资源更新会话写入 RT_VERSION id 1 / lang 2052。
// 返回 false 表示构造或 UpdateResourceW 失败（调用方负责回滚）。
bool update_version_resource(HANDLE update, const WindowVersion& version,
                             WindowResourceStats& stats) {
    std::vector<std::uint8_t> resource = build_version_resource(version);
    if (resource.empty()) return false;
    if (UpdateResourceW(update, MAKEINTRESOURCEW(16),
                        MAKEINTRESOURCEW(kVersionResourceId),
                        kVersionLanguage, resource.data(),
                        static_cast<DWORD>(resource.size())) == 0) {
        return false;
    }
    stats.version = true;
    stats.version_bytes = static_cast<std::uint32_t>(resource.size());
    return true;
}

#endif

}  // namespace

common::Result<WindowResourceStats> embed_window_resources(
    std::string_view exe_path, std::span<const std::uint8_t> ico,
    const WindowVersion& version, const GroupIconLayout& layout) {
    WindowResourceStats stats;
#if defined(_WIN32)
    if (exe_path.empty()) {
        return common::Status::failure("窗口资源: exe 路径为空");
    }
    auto wide = common::utf8_to_wide(exe_path);
    if (!wide.ok()) {
        return common::Status::failure("窗口资源: exe 路径编码失败");
    }

    std::vector<IconImage> images;
    std::vector<std::vector<std::uint8_t>> payloads;
    if (!ico.empty()) {
        if (!parse_ico(ico, images)) {
            return common::Status::failure(
                "窗口资源: 工程图标不是有效的 .ico");
        }
        payloads.reserve(images.size());
        for (const IconImage& image : images) {
            payloads.emplace_back(
                ico.begin() + static_cast<std::ptrdiff_t>(image.offset),
                ico.begin() + static_cast<std::ptrdiff_t>(image.offset +
                                                         image.bytes));
        }
    } else {
        stats.used_default_icon = true;
        images.reserve(std::size(kDefaultImages));
        payloads.reserve(std::size(kDefaultImages));
        for (const DefaultImage& image : kDefaultImages) {
            IconImage entry;
            entry.width = image.width;
            entry.height = image.height;
            entry.color_count = image.color_count;
            entry.planes = image.planes;
            entry.bit_count = image.bit_count;
            entry.bytes = static_cast<std::uint32_t>(image.size);
            images.push_back(entry);
            payloads.emplace_back(image.data, image.data + image.size);
        }
    }
    std::vector<std::uint8_t> group =
        build_group_icon(images, layout.icon_id_base);
    std::vector<std::uint8_t> manifest(kManifest,
                                       kManifest + sizeof(kManifest) - 1);
    if (build_version_resource(version).empty()) {
        return common::Status::failure("窗口资源: 版本资源构造失败");
    }

    HANDLE update = BeginUpdateResourceW(wide.value().c_str(), FALSE);
    if (update == nullptr) return update_status("BeginUpdateResourceW");
    bool failed = false;
    for (std::size_t i = 0; i < payloads.size(); ++i) {
        if (UpdateResourceW(
                update, MAKEINTRESOURCEW(3),
                MAKEINTRESOURCEW(
                    static_cast<WORD>(layout.icon_id_base + i)),
                layout.icon_language, payloads[i].data(),
                static_cast<DWORD>(payloads[i].size())) == 0) {
            failed = true;
            break;
        }
        ++stats.icon_count;
        stats.icon_bytes += static_cast<std::uint32_t>(payloads[i].size());
    }
    if (!failed) {
        // 静态布局用字符串组名 "DEFAULT_ICON"；LinkImage 用数字 id 129
        // （krnln.fnr 的默认图标链硬编码 MAKEINTRESOURCE(129)）。
        LPCWSTR group_name = nullptr;
        std::wstring group_name_storage;
        if (layout.numeric_group_name) {
            group_name = MAKEINTRESOURCEW(layout.group_id);
        } else {
            auto wide_group_name = common::utf8_to_wide(kGroupIconNameW);
            if (!wide_group_name.ok()) {
                failed = true;
            } else {
                group_name_storage = std::move(wide_group_name.value());
                group_name = group_name_storage.c_str();
            }
        }
        if (!failed &&
            UpdateResourceW(update, MAKEINTRESOURCEW(14), group_name,
                            layout.group_language, group.data(),
                            static_cast<DWORD>(group.size())) == 0) {
            failed = true;
        }
    }
    if (!failed) {
        if (UpdateResourceW(update, MAKEINTRESOURCEW(24), MAKEINTRESOURCEW(1),
                            layout.manifest_language, manifest.data(),
                            static_cast<DWORD>(manifest.size())) == 0) {
            failed = true;
        } else {
            stats.manifest = true;
        }
    }
    if (!failed) {
        // ECL 的 RT_VERSION：id 1、lang 2052；内容随工程元数据变化。
        if (!update_version_resource(update, version, stats)) failed = true;
    }
    if (EndUpdateResourceW(update, failed ? TRUE : FALSE) == 0) {
        return update_status("EndUpdateResourceW");
    }
    if (failed) return update_status("UpdateResourceW");
    return stats;
#else
    (void)exe_path;
    (void)ico;
    return common::Status::failure("窗口资源: 当前平台不支持 PE 资源写入");
#endif
}

common::Result<WindowResourceStats> embed_dll_resources(
    std::string_view exe_path, const WindowVersion& version) {
    WindowResourceStats stats;
#if defined(_WIN32)
    if (exe_path.empty()) {
        return common::Status::failure("DLL 资源: exe 路径为空");
    }
    auto wide = common::utf8_to_wide(exe_path);
    if (!wide.ok()) {
        return common::Status::failure("DLL 资源: exe 路径编码失败");
    }
    // DLL 恒为 VFT_DLL(2)，与 ECL 静态/默认/独立 DLL 一致；不信任调用方。
    WindowVersion dll_version = version;
    dll_version.file_type = 2;
    if (build_version_resource(dll_version).empty()) {
        return common::Status::failure("DLL 资源: 版本资源构造失败");
    }
    HANDLE update = BeginUpdateResourceW(wide.value().c_str(), FALSE);
    if (update == nullptr) return dll_update_status("BeginUpdateResourceW");
    const bool ok = update_version_resource(update, dll_version, stats);
    if (EndUpdateResourceW(update, ok ? FALSE : TRUE) == 0) {
        return dll_update_status("EndUpdateResourceW");
    }
    if (!ok) return dll_update_status("UpdateResourceW");
    return stats;
#else
    (void)exe_path;
    (void)version;
    return common::Status::failure("DLL 资源: 当前平台不支持 PE 资源写入");
#endif
}

common::Result<MergedLibraryResources> merge_library_resource_files(
    const std::vector<std::string>& res_paths) {
    MergedLibraryResources merged;
    // Windows 路径大小写不敏感：同一 .res 只读一次。
    std::unordered_set<std::string> seen_files;
    std::vector<std::vector<ResourceEntry>> files;
    std::uint64_t estimated_bytes = 32;
    for (const std::string& path : res_paths) {
        if (path.empty()) continue;
        if (!seen_files.insert(common::ascii_lower_copy(path)).second) continue;
        std::vector<ResourceEntry> entries;
        if (auto status = parse_library_res_file(path, entries); !status.ok()) {
            return status;
        }
        estimated_bytes += 32;
        for (const ResourceEntry& entry : entries) {
            estimated_bytes += entry.data.size() + 32;
        }
        files.push_back(std::move(entries));
        ++merged.stats.input_files;
    }

    std::vector<std::uint8_t> out;
    out.reserve(static_cast<std::size_t>(
        std::min<std::uint64_t>(estimated_bytes, 0xFFFFFFFFu)));
    // 标准 VC .res 空资源头（ECL 合并产物同样使用）。
    static constexpr std::uint8_t kResHeader[32] = {
        0x00, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00,
        0xFF, 0xFF, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    out.insert(out.end(), std::begin(kResHeader), std::end(kResHeader));

    std::uint16_t next_cursor_id = 1;
    std::unordered_map<std::string, const ResourceEntry*> identity_owner;
    for (std::vector<ResourceEntry>& entries : files) {
        // 先按输入顺序为本文件的 RT_CURSOR 分配全局 id。
        // 实测 ECL 1.2.5.7：本机 12 个 `.res` 的光标文件顺序与
        // RT_GROUP_CURSOR 引用顺序一致（krnln 3–6、iext2 1–2、
        // iext3 1–3、Figures 1–7、eOALib 1–21），两种顺序不可区分；
        // 这里按文件光标顺序编号。若未来库出现两者不一致，需重新用
        // ECL 对拍确认规则（见 docs/reference/static-lib-resources.md）。
        std::unordered_map<std::uint16_t, std::uint16_t> cursor_map;
        for (ResourceEntry& entry : entries) {
            const bool cursor =
                !entry.type.is_string && entry.type.id == 1;
            if (cursor) {
                ++merged.stats.cursor_count;
                if (entry.name.is_string) {
                    merged.stats.warnings.push_back(
                        entry.source + ": RT_CURSOR 使用字符串名字 " +
                        describe_name(entry.name) + "，按 ECL 规则只重排序号名字");
                    continue;
                }
                if (cursor_map.find(entry.name.id) == cursor_map.end()) {
                    if (next_cursor_id == 0) {
                        return common::Status::failure(
                            "支持库资源合并: RT_CURSOR 数量超过 65535，无法重排");
                    }
                    cursor_map.emplace(entry.name.id, next_cursor_id);
                    ++next_cursor_id;
                }
            }
            if (!entry.type.is_string && entry.type.id == 12) {
                ++merged.stats.group_cursor_count;
            }
            if (!entry.type.is_string && entry.type.id == 3 &&
                !entry.name.is_string) {
                merged.stats.max_icon_id =
                    std::max(merged.stats.max_icon_id,
                             static_cast<std::uint32_t>(entry.name.id));
            }
        }
        // 再应用重排并追加到输出。
        for (ResourceEntry& entry : entries) {
            const bool cursor =
                !entry.type.is_string && entry.type.id == 1;
            if (cursor && !entry.name.is_string) {
                const auto found = cursor_map.find(entry.name.id);
                if (found != cursor_map.end() &&
                    found->second != entry.name.id) {
                    entry.name.id = found->second;
                    ++merged.stats.renumbered_cursors;
                }
            } else if (!entry.type.is_string && entry.type.id == 12) {
                if (auto status =
                        rewrite_group_cursor(entry, cursor_map, merged.stats);
                    !status.ok()) {
                    return status;
                }
            }
            const std::string identity = entry_identity(entry);
            const auto owner = identity_owner.find(identity);
            if (owner != identity_owner.end()) {
                const ResourceEntry& previous = *owner->second;
                const bool identical =
                    previous.data == entry.data &&
                    previous.data_version == entry.data_version &&
                    previous.memory_flags == entry.memory_flags &&
                    previous.version == entry.version &&
                    previous.characteristics == entry.characteristics;
                if (identical) {
                    // ECL 实测：完全相同的重复项只保留一份（krnln+iext6
                    // 的 RT_DIALOG 30721），link.exe 不会报错。
                    ++merged.stats.duplicate_skipped;
                    merged.stats.warnings.push_back(
                        "重复资源 (TYPE=" + describe_name(entry.type) +
                        ", NAME=" + describe_name(entry.name) + ", LANG=" +
                        std::to_string(entry.language) + ") 内容相同，已跳过 " +
                        entry.source);
                    continue;
                }
                return common::Status::failure(
                    "支持库资源冲突: (TYPE=" + describe_name(entry.type) +
                    ", NAME=" + describe_name(entry.name) + ", LANG=" +
                    std::to_string(entry.language) + ") 同时出现在 " +
                    previous.source + " 与 " + entry.source +
                    " 且内容不同；link.exe 会报 CVT1100（重复资源），"
                    "必须在合并阶段解决");
            }
            identity_owner.emplace(identity, &entry);
            append_resource_entry(out, entry);
        }
    }
    merged.stats.entry_count =
        static_cast<std::uint32_t>(identity_owner.size());
    if (merged.stats.max_icon_id >= kIconIdBase) {
        merged.stats.warnings.push_back(
            "合并库资源含 RT_ICON id " +
            std::to_string(merged.stats.max_icon_id) +
            "（>= 3）：链接后写入工程图标的基址必须使用 max(RT_ICON)+1，"
            "否则会覆盖库图标");
    }
    merged.bytes = std::move(out);
    return merged;
}

common::Result<LibraryResourceMergeStats> merge_library_resource_files_to_file(
    const std::vector<std::string>& res_paths, std::string_view output_path) {
    auto merged = merge_library_resource_files(res_paths);
    if (!merged.ok()) return merged.status();
    if (output_path.empty()) {
        return common::Status::failure("合并支持库资源: 输出路径为空");
    }
    if (auto status =
            common::write_all(output_path, merged.value().bytes);
        !status.ok()) {
        return common::Status::failure(
            "写入合并资源失败: " + std::string(output_path) + ": " +
            status.to_string());
    }
    return merged.take().stats;
}

}  // namespace ecxx::window
