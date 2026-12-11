#include "writer/container_writer.h"

#include "codec/parse_e.h"
#include "common/bytes.h"
#include "common/encoding.h"
#include "model/module_public.h"
#include "model/module_segment.h"
#include "writer/program_writer.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ecxx::writer {
namespace {

using common::ByteWriter;
using common::Result;
using common::Status;

constexpr std::uint32_t kSystemTag = 0x02007319u;
constexpr std::uint32_t kUserTag = 0x01007319u;
constexpr std::uint32_t kResourceTag = model::kResourceSegmentTypeTag;
constexpr std::uint32_t kProgramTag = model::kProgramSegmentTypeTag;
constexpr std::uint32_t kEpkgTag = 0x0D007319u;
constexpr std::uint32_t kInitModuleTag = 0x08007319u;
constexpr std::uint32_t kModuleTag = 0x0C007319u;
constexpr std::uint32_t kModule2Tag = 0x0F007319u;
constexpr std::uint32_t kAux2Tag = 0x0B007319u;
constexpr std::uint32_t kSymbolTag = 0x05007319u;
constexpr std::uint32_t kEditTag = 0x09007319u;
constexpr std::uint32_t kAux1Tag = 0x0A007319u;
constexpr std::uint32_t kGroupTag = 0x0E007319u;
constexpr std::uint32_t kEmptyTag = 0x07007319u;

constexpr std::uint32_t kSegmentMagic = container::kSegmentMagic;
constexpr std::size_t kSegmentHeaderSize = container::kSegmentHeaderSize;
constexpr std::size_t kFileSignatureSize = container::kFileSignatureSize;
constexpr std::size_t kNameFieldOffset = 12;

constexpr std::uint8_t kDefaultEditBytes[28] = {
    0x00, 0x00, 0x00, 0x00, 0x14, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x00, 0x01, 0x09, 0xFD, 0xFF, 0x03, 0x00, 0x00, 0x80, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

constexpr std::uint8_t kDefaultUserTail[48] = {
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

Status fail(std::string message) { return Status::failure(std::move(message)); }

Status encode_gbk_utf8(std::string_view text, std::string& out,
                       const char* what);

std::uint16_t load_u16(std::span<const std::uint8_t> data, std::size_t offset) {
    return static_cast<std::uint16_t>(
        data[offset] | (static_cast<std::uint16_t>(data[offset + 1]) << 8));
}

std::uint32_t load_u32(std::span<const std::uint8_t> data, std::size_t offset) {
    std::uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
        value |= static_cast<std::uint32_t>(
                     data[offset + static_cast<std::size_t>(i)])
                 << (8 * i);
    }
    return value;
}

void store_u32(std::uint8_t* data, std::uint32_t value) {
    std::memcpy(data, &value, sizeof(value));
}

// 100B 段头（R10 §1）：名占 12..41，42..43 恒 0；空名整段全 0。
Status write_segment_header(
    ByteWriter& out, std::uint32_t type_tag,
    const std::array<std::uint8_t, 32>& name_field, std::uint32_t ordinal,
    std::uint32_t flags, std::span<const std::uint8_t> data,
    bool has_check_override = false, std::uint32_t check_override = 0) {
    std::array<std::uint8_t, kSegmentHeaderSize> header{};
    store_u32(header.data(), kSegmentMagic);
    store_u32(header.data() + 8, type_tag);
    std::memcpy(header.data() + kNameFieldOffset, name_field.data(),
                name_field.size());

    store_u32(header.data() + 44, ordinal);
    store_u32(header.data() + 48, flags);
    store_u32(header.data() + 52, container::segment_checksum(data));
    store_u32(header.data() + 56, static_cast<std::uint32_t>(data.size()));
    // 严格回环：0x0E 段头校验和按源 `.e` 原文回写（历史段名/保留位
    // 可能让重算结果与源不同）。
    store_u32(header.data() + 4,
              has_check_override
                  ? check_override
                  : container::segment_checksum(
                        std::span<const std::uint8_t>(
                            header.data() + 8, kSegmentHeaderSize - 8)));

    out.write_bytes(header.data(), header.size());
    out.write_bytes(data.data(), data.size());
    return {};
}

struct SegmentOut {
    std::uint32_t type_tag = 0;
    std::array<std::uint8_t, 32> name_field{};
    std::uint32_t flags = 0;
    std::uint32_t header_check = 0;
    bool has_header_check = false;
    std::vector<std::uint8_t> data;
};

struct OriginalSegment {
    bool present = false;
    std::span<const std::uint8_t> data;
    std::uint32_t flags = 0;
    std::array<std::uint8_t, 32> raw_name{};
};

OriginalSegment find_original(const container::Container* original,
                              std::uint32_t type_tag) {
    OriginalSegment result;
    if (original == nullptr) return result;
    for (std::size_t i = 0; i < original->segment_count(); ++i) {
        if (original->segments()[i].type_tag == type_tag) {
            result.present = true;
            result.data = original->data(i);
            result.flags = original->segments()[i].flags;
            std::memcpy(result.raw_name.data(),
                        original->segments()[i].raw_header.data() +
                            kNameFieldOffset,
                        result.raw_name.size());
            return result;
        }
    }
    return result;
}

std::span<const std::uint8_t> name_source(const OriginalSegment& segment) {
    if (!segment.present) return {};
    return std::span<const std::uint8_t>(segment.raw_name);
}

std::size_t count_optional(const container::Container& original) {
    static constexpr std::uint32_t kOptional[] = {kModuleTag, kModule2Tag,
                                                  kAux2Tag, kAux1Tag,
                                                  kGroupTag};
    std::size_t count = 0;
    for (const std::uint32_t type_tag : kOptional) {
        if (find_original(&original, type_tag).present) ++count;
    }
    return count;
}

// 规范段名 → 32B 名称字段。空名全 0；非空名对前 30B 连同 0 填充一起
// XOR，42..43 保持 0（真实样本实测）。
Result<std::array<std::uint8_t, 32>> encode_name_field(std::string_view utf8,
                                                       std::uint32_t type_tag) {
    auto encoded = common::utf8_to_gbk(utf8);
    if (!encoded.ok()) {
        return fail("段名 GBK 编码失败: " + encoded.status().message());
    }
    const std::string& gbk = encoded.value();
    std::array<std::uint8_t, 32> field{};
    if (gbk.empty()) return field;
    const std::size_t count = std::min<std::size_t>(30, gbk.size());
    for (std::size_t i = 0; i < 30; ++i) {
        const std::uint8_t key = static_cast<std::uint8_t>(
            type_tag >> (8 * ((i + 1) & 3)));
        const std::uint8_t plain =
            i < count ? static_cast<std::uint8_t>(gbk[i]) : 0;
        field[i] = static_cast<std::uint8_t>(plain ^ key);
    }
    return field;
}

// 0x200：60B 系统信息（R10 §2）。FromE 保留原始字段值；
// FromTxt 取配置（缺省 5.6 / 语言 1 / 内部类型 1 / 工程 0.0 / 程序类型）。
Status build_system(std::span<const std::uint8_t> raw,
                    const FromTxtMeta* from_txt, bool module_ec,
                    std::vector<std::uint8_t>& out) {
    std::uint16_t version_major = 5;
    std::uint16_t version_minor = 6;
    std::uint32_t language = 1;
    std::uint32_t inner_type = 1;
    std::uint16_t project_major = 0;
    std::uint16_t project_minor = 0;
    std::uint32_t constant_one = 1;
    std::uint32_t constant_zero = 0;
    std::uint32_t program_type = 0;
    std::array<std::uint8_t, 32> rest{};

    if (from_txt != nullptr) {
        version_major = static_cast<std::uint16_t>(from_txt->system_major);
        version_minor = static_cast<std::uint16_t>(from_txt->system_minor);
        language = static_cast<std::uint32_t>(from_txt->language);
        inner_type = static_cast<std::uint32_t>(from_txt->inner_type);
        project_major = static_cast<std::uint16_t>(from_txt->project_major);
        project_minor = static_cast<std::uint16_t>(from_txt->project_minor);
        program_type = static_cast<std::uint32_t>(from_txt->program_type);
        if (!from_txt->system_rest.empty()) {
            const std::size_t count =
                std::min(rest.size(), from_txt->system_rest.size());
            std::memcpy(rest.data(), from_txt->system_rest.data(), count);
        }
    } else if (raw.size() >= 28) {
        version_major = load_u16(raw, 0);
        version_minor = load_u16(raw, 2);
        language = load_u32(raw, 4);
        inner_type = load_u32(raw, 8);
        project_major = load_u16(raw, 12);
        project_minor = load_u16(raw, 14);
        constant_one = load_u32(raw, 16);
        constant_zero = load_u32(raw, 20);
        program_type = load_u32(raw, 24);
        for (std::size_t i = 0; i < rest.size(); ++i) {
            rest[i] = 28 + i < raw.size() ? raw[28 + i] : 0;
        }
    }

    // B16-1：`.ec` 文件类型标记 = 3（`.e` 为 1），程序类型 = 1000。
    if (module_ec) {
        constant_one = 3;
        program_type = 1000;
    }

    ByteWriter writer(60);
    writer.write_u16(version_major);
    writer.write_u16(version_minor);
    writer.write_u32(language);
    writer.write_u32(inner_type);
    writer.write_u16(project_major);
    writer.write_u16(project_minor);
    writer.write_u32(constant_one);
    writer.write_u32(constant_zero);
    writer.write_u32(program_type);
    writer.write_bytes(rest.data(), rest.size());
    out = writer.take();
    return {};
}

// 0x100：10 个长度串 + 48B 尾（R10 §3）。
// FromTxt 写 名称/描述/作者 + 7 个空串；FromE 原样重建。
Status build_user(std::span<const std::uint8_t> raw,
                  const FromTxtMeta* from_txt,
                  std::vector<std::uint8_t>& out) {
    if (from_txt != nullptr) {
        std::string strings[10];
        strings[0] = from_txt->name;
        strings[1] = from_txt->description;
        strings[2] = from_txt->author;
        std::vector<std::string> encoded;
        encoded.reserve(10);
        std::size_t capacity = 0;
        for (const std::string& text : strings) {
            auto gbk = common::utf8_to_gbk(text);
            if (!gbk.ok()) {
                return fail("用户信息段 GBK 编码失败: " +
                            gbk.status().message());
            }
            capacity += 4 + gbk.value().size();
            encoded.push_back(gbk.take());
        }
        capacity += sizeof(kDefaultUserTail);
        ByteWriter writer(capacity);
        for (const std::string& text : encoded) {
            writer.write_u32(static_cast<std::uint32_t>(text.size()));
            writer.write_bytes(text.data(), text.size());
        }
        std::array<std::uint8_t, sizeof(kDefaultUserTail)> tail{};
        std::memcpy(tail.data(), kDefaultUserTail, sizeof(kDefaultUserTail));
        if (!from_txt->user_tail.empty()) {
            tail.fill(0);
            const std::size_t count =
                std::min(tail.size(), from_txt->user_tail.size());
            std::memcpy(tail.data(), from_txt->user_tail.data(), count);
        }
        writer.write_bytes(tail.data(), tail.size());
        out = writer.take();
        return {};
    }

    ByteWriter writer(raw.empty() ? 88 : raw.size() * 2 + 8);
    if (raw.empty()) {
        for (int i = 0; i < 10; ++i) writer.write_u32(0);
        writer.write_bytes(kDefaultUserTail, sizeof(kDefaultUserTail));
        out = writer.take();
        return {};
    }

    std::size_t position = 0;
    for (int i = 0; i < 10; ++i) {
        if (position + 4 > raw.size()) {
            return fail("用户信息段: 第 " + std::to_string(i) +
                        " 个长度串头越界");
        }
        const std::uint32_t length = load_u32(raw, position);
        position += 4;
        if (length > raw.size() - position) {
            return fail("用户信息段: 第 " + std::to_string(i) +
                        " 个长度串体越界");
        }
        writer.write_u32(length);
        if (length != 0) {
            writer.write_bytes(raw.data() + position, length);
        }
        position += length;
    }
    if (position < raw.size()) {
        writer.write_bytes(raw.data() + position, raw.size() - position);
    }
    out = writer.take();
    return {};
}

Status gbk_text(const ast::Program& program, ast::StringId id,
                std::string& out, const char* what) {
    auto encoded = common::utf8_to_gbk(ast::string_at(program, id));
    if (!encoded.ok()) {
        return fail(std::string(what) + ": " + encoded.status().message());
    }
    out = encoded.take();
    return {};
}

void append_u16_le(std::vector<std::uint8_t>& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFFu));
}

void append_u32_le(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFFu));
    }
}

void append_u64_le(std::vector<std::uint8_t>& out, std::uint64_t value) {
    for (int i = 0; i < 8; ++i) {
        out.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFFu));
    }
}

void append_nul(std::vector<std::uint8_t>& out, std::string_view gbk) {
    out.insert(out.end(), gbk.begin(), gbk.end());
    out.push_back(0);
}

// 常量值 6 种编码（R10 §5.2）：0x17 数值、0x18 逻辑、0x19 日期、
// 0x1A 文本、0x16 哨兵/空值、其他 [u32 n][n 字节] 资源。
Status build_constant_value(const ast::Program& program,
                            const ast::ConstDecl& decl,
                            std::vector<std::uint8_t>& value) {
    using ast::LitKind;
    switch (decl.kind) {
        case LitKind::Empty:
            value.push_back(0x16);
            return {};
        case LitKind::Bool:
            value.push_back(0x18);
            append_u16_le(value,
                          decl.value != 0 ? 0xFFFFu : 0x0000u);
            return {};
        case LitKind::Int: {
            value.push_back(0x17);
            const double number =
                static_cast<double>(static_cast<std::int64_t>(decl.value));
            std::uint64_t bits = 0;
            std::memcpy(&bits, &number, sizeof(bits));
            append_u64_le(value, bits);
            return {};
        }
        case LitKind::Double: {
            value.push_back(0x17);
            append_u64_le(value, decl.value);
            return {};
        }
        case LitKind::Date:
            value.push_back(0x19);
            append_u64_le(value, decl.value);
            return {};
        case LitKind::Text: {
            std::string gbk;
            if (auto status = gbk_text(program, decl.text, gbk, "常量文本");
                !status.ok()) {
                return status;
            }
            value.push_back(0x1A);
            append_u32_le(value,
                          static_cast<std::uint32_t>(gbk.size() + 1));
            append_nul(value, gbk);
            return {};
        }
        default:
            break;
    }
    // 资源常量：值 = u32 长度 + 原始字节；0 字节资源也必须写 4B 长度 0，
    // 不能退化成 0x16 空值（官方 JB-ReName 的 NULLBIN 即 len=0）。
    if (decl.kind == LitKind::Const) {
        append_u32_le(value, decl.bytes.count);
        value.insert(value.end(),
                     program.arena.blobs.begin() + decl.bytes.begin,
                     program.arena.blobs.begin() + decl.bytes.begin +
                         decl.bytes.count);
        return {};
    }
    if (!decl.bytes.empty()) {
        append_u32_le(value, decl.bytes.count);
        value.insert(value.end(),
                     program.arena.blobs.begin() + decl.bytes.begin,
                     program.arena.blobs.begin() + decl.bytes.begin +
                         decl.bytes.count);
        return {};
    }
    value.push_back(0x16);
    return {};
}

Status build_txt_constant_block(const ast::Program& program,
                                const ast::ConstDecl& decl,
                                std::vector<std::uint8_t>& block) {
    if (!decl.raw.empty()) {
        block.assign(program.arena.blobs.begin() + decl.raw.begin,
                     program.arena.blobs.begin() + decl.raw.begin +
                         decl.raw.count);
        return {};
    }
    std::string name;
    std::string remark;
    if (auto status = gbk_text(program, decl.name, name, "常量名");
        !status.ok()) {
        return status;
    }
    if (auto status = gbk_text(program, decl.remark, remark, "常量备注");
        !status.ok()) {
        return status;
    }
    std::vector<std::uint8_t> value;
    if (auto status = build_constant_value(program, decl, value);
        !status.ok()) {
        return status;
    }
    const std::uint64_t body = 2ull + name.size() + 1ull + remark.size() +
                               1ull + value.size();
    if (body > 0xFFFFFFFFull) return fail("常量块长度超过 u32");
    block.reserve(4 + static_cast<std::size_t>(body));
    append_u32_le(block, static_cast<std::uint32_t>(body));
    append_u16_le(block, decl.flags);
    append_nul(block, name);
    append_nul(block, remark);
    block.insert(block.end(), value.begin(), value.end());
    return {};
}

Status build_txt_resource(const ast::Program& program,
                          model::ResourceSegment& resource) {
    resource.constants.reserve(program.consts.size());
    for (const ast::ConstDecl& decl : program.consts) {
        if (decl.tag == 0) {
            return fail("常量 TAG 为 0，无法写入资源段");
        }
        model::Constant constant;
        constant.tag = decl.tag;
        constant.flags = decl.flags;
        constant.name = std::string(ast::string_at(program, decl.name));
        constant.remark = std::string(ast::string_at(program, decl.remark));
        if (auto status = build_txt_constant_block(program, decl,
                                                   constant.raw_block);
            !status.ok()) {
            return status;
        }
        resource.constants.push_back(std::move(constant));
    }
    resource.trailing = {0, 0, 0, 0};
    return {};
}

std::uint32_t symbol_name_hash(std::span<const std::uint8_t> gbk) {
    if (gbk.empty()) return 0;
    std::uint32_t sum = 0;
    for (const std::uint8_t byte : gbk) {
        sum += (byte >= 'a' && byte <= 'z')
                   ? static_cast<std::uint32_t>(byte - 32)
                   : static_cast<std::uint32_t>(byte);
    }
    return static_cast<std::uint32_t>(gbk.front()) |
           ((sum & 0xFFFFu) << 8) |
           (static_cast<std::uint32_t>((gbk.size() + 1) & 0xFFu) << 24);
}

struct SymbolPair {
    std::uint32_t tag = 0;
    std::string name_gbk;
};

// 0x500 FromTxt：常量 → 全局 → 用户类型 → DLL → 程序集 → 窗口对象 →
// 控件 → 菜单，按名字/TAG 去重，跳过空名与 TAG=0，最后按 TAG 升序（R10 §6.2）。
// 不写方法名与窗口自身条目（与 et t2e 一致）。
Status build_txt_symbols(const ast::Program& program,
                         const model::WindowSet* windows,
                         std::vector<std::uint8_t>& out) {
    std::vector<SymbolPair> pairs;
    const auto add = [&pairs, &program](std::uint32_t tag,
                                        ast::StringId name_id) -> Status {
        if (tag == 0 || name_id == 0) return {};
        std::string gbk;
        if (auto status = gbk_text(program, name_id, gbk, "符号名");
            !status.ok()) {
            return status;
        }
        if (!gbk.empty()) pairs.push_back(SymbolPair{tag, std::move(gbk)});
        return {};
    };
    const auto add_name = [&pairs](std::uint32_t tag,
                                   std::string_view name) -> Status {
        if (tag == 0 || name.empty()) return {};
        std::string gbk;
        if (auto status = encode_gbk_utf8(name, gbk, "符号名");
            !status.ok()) {
            return status;
        }
        if (!gbk.empty()) pairs.push_back(SymbolPair{tag, std::move(gbk)});
        return {};
    };
    for (const ast::ConstDecl& decl : program.consts) {
        if (auto status = add(decl.tag, decl.name); !status.ok()) {
            return status;
        }
    }
    for (std::uint32_t i = 0; i < program.globals.count; ++i) {
        const ast::VarDecl& decl = program.vars[program.globals.begin + i];
        if (auto status = add(decl.tag, decl.name); !status.ok()) {
            return status;
        }
    }
    for (const ast::TypeDecl& decl : program.types) {
        if (auto status = add(decl.tag, decl.name); !status.ok()) {
            return status;
        }
    }
    for (const ast::DllDecl& decl : program.dlls) {
        if (auto status = add(decl.tag, decl.name); !status.ok()) {
            return status;
        }
    }
    for (const ast::Assembly& assembly : program.assemblies) {
        if (auto status = add(assembly.tag, assembly.name); !status.ok()) {
            return status;
        }
    }
    if (windows != nullptr) {
        for (const model::WindowModel& window : windows->windows) {
            if (auto status = add_name(window.object_tag, window.name);
                !status.ok()) {
                return status;
            }
        }
        for (const model::WindowModel& window : windows->windows) {
            for (const model::Control& control : window.controls) {
                if (auto status = add_name(control.tag, control.name);
                    !status.ok()) {
                    return status;
                }
            }
            for (const model::Menu& menu : window.menus) {
                if (auto status = add_name(menu.tag, menu.name);
                    !status.ok()) {
                    return status;
                }
            }
        }
    }

    std::unordered_map<std::string, bool> seen_names;
    std::unordered_map<std::uint32_t, bool> seen_tags;
    std::vector<SymbolPair> picked;
    picked.reserve(pairs.size());
    for (SymbolPair& pair : pairs) {
        if (seen_names.find(pair.name_gbk) != seen_names.end() ||
            seen_tags.find(pair.tag) != seen_tags.end()) {
            continue;
        }
        seen_names.emplace(pair.name_gbk, true);
        seen_tags.emplace(pair.tag, true);
        picked.push_back(std::move(pair));
    }
    std::sort(picked.begin(), picked.end(),
              [](const SymbolPair& left, const SymbolPair& right) {
                  return left.tag < right.tag;
              });

    std::uint64_t block_length = 12ull * picked.size();
    for (const SymbolPair& pair : picked) block_length += pair.name_gbk.size() + 1;
    if (block_length > 0xFFFFFFFFull) {
        return fail("符号名段长度超过 u32");
    }

    ByteWriter writer(32 + static_cast<std::size_t>(block_length));
    writer.write_u32(0);  // 路径长
    writer.write_u32(static_cast<std::uint32_t>(picked.size()));
    writer.write_u32(static_cast<std::uint32_t>(block_length));
    for (const SymbolPair& pair : picked) writer.write_u32(pair.tag);
    for (const SymbolPair& pair : picked) {
        const std::span<const std::uint8_t> bytes(
            reinterpret_cast<const std::uint8_t*>(pair.name_gbk.data()),
            pair.name_gbk.size());
        writer.write_u32(symbol_name_hash(bytes));
    }
    std::uint32_t offset = 0;
    for (const SymbolPair& pair : picked) {
        writer.write_u32(offset);
        offset += static_cast<std::uint32_t>(pair.name_gbk.size() + 1);
    }
    for (const SymbolPair& pair : picked) {
        writer.write_bytes(pair.name_gbk.data(), pair.name_gbk.size());
        writer.write_u8(0);
    }
    for (int i = 0; i < 16; ++i) writer.write_u8(0);
    writer.write_u32(0xFFFFFFFFu);
    out = writer.take();
    return {};
}

// 窗口记录内 total 字段的相对偏移。
Status window_total_offset(std::span<const std::uint8_t> record,
                           std::size_t& offset) {
    if (record.size() < 20) return fail("窗口记录过短");
    const std::uint32_t name_length = load_u32(record, 4);
    std::size_t position = 8;
    if (name_length > record.size() - position) {
        return fail("窗口名长度越过记录尾");
    }
    position += name_length;
    if (position + 4 > record.size()) {
        return fail("窗口备注长度字段越界");
    }
    const std::uint32_t remark_length = load_u32(record, position);
    position += 4;
    if (remark_length > record.size() - position) {
        return fail("窗口备注长度越过记录尾");
    }
    position += remark_length;
    // count 字段之后是 total。
    if (position + 8 > record.size()) {
        return fail("窗口 total 字段越界");
    }
    offset = position + 4;
    return {};
}

Status append_constants(ByteWriter& out, const model::ResourceSegment& resource,
                        std::span<const std::uint8_t> original_bytes) {
    const std::size_t count = resource.constants.size();
    if (count == 0) {
        out.write_u32(0);
        out.write_u32(0);
        return {};
    }

    std::uint64_t body = 8ull * count;
    for (const model::Constant& constant : resource.constants) {
        body += constant.raw_block.size();
    }
    if (body > 0xFFFFFFFFull) return fail("常量表体长度超过 u32");

    out.write_u32(static_cast<std::uint32_t>(count));
    out.write_u32(static_cast<std::uint32_t>(body));
    for (const model::Constant& constant : resource.constants) {
        out.write_u32(constant.tag);
    }

    // 常量表保留槽：model 未建模，FromE 从原始字节原样读取。
    std::uint32_t reserved = 0;
    const std::size_t reserved_offset =
        resource.constants_offset + 8 + 4 * count;
    if (reserved_offset <= original_bytes.size() &&
        4 <= original_bytes.size() - reserved_offset) {
        reserved = load_u32(original_bytes, reserved_offset);
    }
    out.write_u32(reserved);

    std::vector<std::uint32_t> offsets;
    offsets.reserve(count > 0 ? count - 1 : 0);
    std::uint64_t block_offset = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (i != 0) {
            if (block_offset > 0xFFFFFFFFull) return fail("常量块偏移超过 u32");
            offsets.push_back(static_cast<std::uint32_t>(block_offset));
        }
        block_offset += resource.constants[i].raw_block.size();
    }
    for (const std::uint32_t value : offsets) out.write_u32(value);
    for (const model::Constant& constant : resource.constants) {
        if (!constant.raw_block.empty()) {
            out.write_bytes(constant.raw_block.data(),
                            constant.raw_block.size());
        }
    }
    return {};
}

// FromTxt 字符串字段：UTF-8 → GBK。
Status encode_gbk_utf8(std::string_view text, std::string& out,
                       const char* what) {
    auto encoded = common::utf8_to_gbk(text);
    if (!encoded.ok()) {
        return fail(std::string(what) + ": " + encoded.status().message());
    }
    out = encoded.take();
    return {};
}

// 控件/窗口自身条目正文（不含条目之间的 4B 链接槽）。
Status append_control_content(const model::Control& control, bool is_self,
                              bool append_tail, std::vector<std::uint8_t>& out) {
    append_u32_le(out, is_self && control.type_code == 0
                           ? 0x00010001u
                           : control.type_code);
    if (!control.header_raw.empty()) {
        // form JSON 原始标识.头部 / .e decode 的 20B 头原样保留。
        out.insert(out.end(), control.header_raw.begin(),
                   control.header_raw.end());
    } else {
        out.insert(out.end(), 20, 0);
    }
    std::string name;
    if (!is_self) {
        if (auto status = encode_gbk_utf8(control.name, name, "控件名");
            !status.ok()) {
            return status;
        }
    }
    append_nul(out, name);
    out.push_back(0);  // 名称 NUL 后的保留字节
    append_u32_le(out, control.address);
    append_u32_le(out, static_cast<std::uint32_t>(control.x));
    append_u32_le(out, static_cast<std::uint32_t>(control.y));
    append_u32_le(out, static_cast<std::uint32_t>(control.w));
    append_u32_le(out, static_cast<std::uint32_t>(control.h));
    append_u32_le(out, control.unknown1);
    append_u32_le(out, control.parent_tag);
    append_u32_le(out, static_cast<std::uint32_t>(control.child_tags.size()));
    for (const std::uint32_t tag : control.child_tags) {
        append_u32_le(out, tag);
    }
    // 真实样本/et t2e 的 `常数` 恒为 4；原始值由模型保留（默认 4）。
    append_u32_le(out, control.constant_value);
    out.insert(out.end(), control.cursor.begin(), control.cursor.end());
    std::string marker;
    if (auto status = encode_gbk_utf8(control.marker, marker, "控件标记");
        !status.ok()) {
        return status;
    }
    append_nul(out, marker);
    append_u32_le(out, control.unknown2);  // 未知2
    append_u32_le(out, control.state);
    std::vector<std::uint8_t> unknown28(28, 0);
    const std::size_t copied =
        std::min<std::size_t>(unknown28.size(), control.unknown28.size());
    if (copied != 0) {
        std::memcpy(unknown28.data(), control.unknown28.data(), copied);
    }
    out.insert(out.end(), unknown28.begin(), unknown28.end());
    out.insert(out.end(), control.extension_raw.begin(),
               control.extension_raw.end());
    if (append_tail) {
        out.insert(out.end(), control.tail_raw.begin(), control.tail_raw.end());
    }
    return {};
}

// 菜单条目正文（不含条目之间的 4B 链接槽）。
Status append_menu_content(const model::Menu& menu,
                           std::vector<std::uint8_t>& out) {
    append_u32_le(out, menu.type_code == 0 ? 0x00010003u : menu.type_code);
    if (!menu.header_raw.empty()) {
        out.insert(out.end(), menu.header_raw.begin(), menu.header_raw.end());
    } else {
        out.insert(out.end(), 20, 0);
    }
    std::string name;
    if (auto status = encode_gbk_utf8(menu.name, name, "菜单名");
        !status.ok()) {
        return status;
    }
    append_nul(out, name);
    out.push_back(0);
    append_u32_le(out, menu.hotkey);
    append_u32_le(out, menu.level);
    append_u32_le(out, menu.flags);
    std::string text;
    if (auto status = encode_gbk_utf8(menu.text, text, "菜单文本");
        !status.ok()) {
        return status;
    }
    append_nul(out, text);
    // 新 JSON：mid_raw 含链接槽（mid_has_link）；旧 JSON 只有正文，
    // 链接槽由 append_window_record 按原规则补写。
    if (!menu.mid_raw.empty()) {
        out.insert(out.end(), menu.mid_raw.begin(), menu.mid_raw.end());
    } else if (!menu.mid_has_link) {
        out.insert(out.end(), 20, 0);
    }
    return {};
}

// 写一个窗口记录（含窗口间 4B 槽位由调用方处理）。
Status append_window_record(const model::WindowModel& window,
                            std::vector<std::uint8_t>& out) {
    std::string name;
    std::string remark;
    if (auto status = encode_gbk_utf8(window.name, name, "窗口名");
        !status.ok()) {
        return status;
    }
    if (auto status = encode_gbk_utf8(window.remark, remark, "窗口备注");
        !status.ok()) {
        return status;
    }

    std::vector<std::uint8_t> self_content;
    if (auto status =
            append_control_content(window.self_entry, true, false, self_content);
        !status.ok()) {
        return status;
    }
    if (!window.self_entry.tail_raw.empty()) {
        self_content.insert(self_content.end(),
                            window.self_entry.tail_raw.begin(),
                            window.self_entry.tail_raw.end());
    }

    // 条目物理顺序：form JSON `条目序号` / 0x400 原始偏移顺序；缺失时
    // 回退“控件先序 + 菜单声明序”。控件与菜单可交错。
    const std::vector<model::WindowEntryRef> entries =
        model::ordered_entries(window);
    const std::size_t count = entries.size();
    std::vector<std::vector<std::uint8_t>> contents;
    std::vector<bool> content_has_link;  // 正文末尾已含条目间 4B 链接槽
    std::vector<bool> entry_is_menu;
    std::vector<std::uint32_t> entry_tags;
    contents.reserve(count);
    content_has_link.reserve(count);
    entry_is_menu.reserve(count);
    entry_tags.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const model::WindowEntryRef& entry = entries[i];
        const bool last_entry = i + 1 == count;
        std::vector<std::uint8_t> content;
        if (entry.menu) {
            const model::Menu& menu = window.menus[entry.index];
            if (auto status = append_menu_content(menu, content);
                !status.ok()) {
                return status;
            }
            content_has_link.push_back(menu.mid_has_link);
            entry_is_menu.push_back(true);
            entry_tags.push_back(menu.tag);
        } else {
            const model::Control& control = window.controls[entry.index];
            // 最后一条物理条目的末尾 4B 属于属性扩展，接回正文；其余
            // 条目末尾 4B 是条目间链接，由下方按原值/下一长度补写。
            if (auto status = append_control_content(control, false,
                                                     last_entry, content);
                !status.ok()) {
                return status;
            }
            content_has_link.push_back(false);
            entry_is_menu.push_back(false);
            entry_tags.push_back(control.tag);
        }
        contents.push_back(std::move(content));
    }

    std::uint64_t area_size = self_content.size();
    if (count != 0) {
        area_size += 4;  // 自身条目后的首控件前槽
        for (std::size_t i = 0; i < count; ++i) {
            area_size += contents[i].size();
            if (i + 1 != count && !content_has_link[i]) area_size += 4;
        }
    }
    const std::uint64_t n = 1ull + count;
    const std::uint64_t total = 8ull * n + 4ull + area_size;
    if (n > 0xFFFFFFFFull || total > 0xFFFFFFFFull) {
        return fail("窗口「" + window.name + "」记录长度超过 u32");
    }

    append_u32_le(out, window.asm_tag);
    append_u32_le(out, static_cast<std::uint32_t>(name.size()));
    out.insert(out.end(), name.begin(), name.end());
    append_u32_le(out, static_cast<std::uint32_t>(remark.size()));
    out.insert(out.end(), remark.begin(), remark.end());
    append_u32_le(out, static_cast<std::uint32_t>(n));
    append_u32_le(out, static_cast<std::uint32_t>(total));
    append_u32_le(out, window.self_tag);
    for (const std::uint32_t tag : entry_tags) {
        append_u32_le(out, tag);
    }
    append_u32_le(out, 0);  // 控件 TAG 表后的保留槽
    std::uint64_t offset = self_content.size() + (count != 0 ? 4 : 0);
    for (std::size_t i = 0; i < count; ++i) {
        append_u32_le(out, static_cast<std::uint32_t>(offset));
        offset += contents[i].size();
        if (i + 1 != count && !content_has_link[i]) offset += 4;
    }
    append_u32_le(out, static_cast<std::uint32_t>(self_content.size()));
    out.insert(out.end(), self_content.begin(), self_content.end());
    if (count != 0) {
        // 首控件前 4B 槽：有源值（form JSON `结构保留.首控件前尾`）原样写回。
        if (window.has_first_entry_tail &&
            window.first_entry_tail.bytes.size() == 4) {
            out.insert(out.end(), window.first_entry_tail.bytes.begin(),
                       window.first_entry_tail.bytes.end());
        } else {
            append_u32_le(out,
                          static_cast<std::uint32_t>(contents[0].size()));
        }
        for (std::size_t i = 0; i < count; ++i) {
            out.insert(out.end(), contents[i].begin(), contents[i].end());
            if (i + 1 == count) continue;
            // 菜单正文已含链接槽时不再追加（新 JSON）；其余条目按
            // 原规则补写：源 `结构保留.尾` 优先，否则写下一正文长度。
            if (content_has_link[i]) continue;
            if (!entry_is_menu[i]) {
                const model::Control& control =
                    window.controls[entries[i].index];
                if (control.tail_raw.size() == 4) {
                    out.insert(out.end(), control.tail_raw.begin(),
                               control.tail_raw.end());
                    continue;
                }
            }
            std::uint32_t next_size =
                static_cast<std::uint32_t>(contents[i + 1].size());
            if (entry_is_menu[i + 1]) {
                const model::Menu& next_menu =
                    window.menus[entries[i + 1].index];
                if (next_menu.mid_has_link && next_size >= 4) {
                    next_size -= 4;
                }
            }
            append_u32_le(out, next_size);
        }
    }
    return {};
}

// FromTxt 窗口区：[u32 8N][对象 TAG×N][地址槽×(N+1)][窗口记录…][窗口间 4B]。
Status append_windows_from_txt(const model::WindowSet& windows,
                               std::vector<std::uint8_t>& out) {
    const std::size_t count = windows.windows.size();
    if (count > 0xFFFFFFFFull / 8) return fail("窗口数超过 u32");
    append_u32_le(out, static_cast<std::uint32_t>(8 * count));
    for (const model::WindowModel& window : windows.windows) {
        append_u32_le(out, window.object_tag);
    }
    for (std::size_t i = 0; i <= count; ++i) {
        const std::uint32_t slot =
            i < windows.window_address_slots.size()
                ? windows.window_address_slots[i]
                : 0;
        append_u32_le(out, slot);
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (auto status = append_window_record(windows.windows[i], out);
            !status.ok()) {
            return status;
        }
        if (i + 1 != count) {
            if (windows.windows[i].has_inter_window_slot &&
                windows.windows[i].inter_window_slot.size == 4) {
                out.insert(out.end(),
                           windows.windows[i].inter_window_slot.bytes.begin(),
                           windows.windows[i].inter_window_slot.bytes.end());
            } else {
                append_u32_le(out, 0);
            }
        }
    }
    return {};
}

// 0x400：无窗口 [0][常量表][尾]；有窗口保留窗口记录原始字节并重算 total。
Status build_resource(const ContainerWriteRequest& request,
                      std::vector<std::uint8_t>& out) {
    if (request.from_txt != nullptr) {
        model::ResourceSegment txt_resource;
        if (auto status =
                build_txt_resource(*request.program, txt_resource);
            !status.ok()) {
            return status;
        }
        std::vector<std::uint8_t> prefix;
        if (request.windows != nullptr && !request.windows->windows.empty()) {
            if (auto status = append_windows_from_txt(*request.windows, prefix);
                !status.ok()) {
                return status;
            }
        } else {
            append_u32_le(prefix, 0);  // 无窗口：对象表字节数 0
        }
        ByteWriter writer(prefix.size() + txt_resource.raw_size + 16);
        writer.write_bytes(prefix.data(), prefix.size());
        if (auto status = append_constants(writer, txt_resource, {});
            !status.ok()) {
            return status;
        }
        if (!txt_resource.trailing.empty()) {
            writer.write_bytes(txt_resource.trailing.data(),
                               txt_resource.trailing.size());
        }
        out = writer.take();
        return {};
    }

    const model::ResourceSegment* resource = request.resource_model;
    if (resource == nullptr) {
        ByteWriter writer(16);
        writer.write_u32(0);  // 窗口对象表字节数
        writer.write_u32(0);  // 常量表 n
        writer.write_u32(0);  // 常量表 body
        writer.write_u32(0);  // 段尾
        out = writer.take();
        return {};
    }

    OriginalSegment original;
    if (request.original != nullptr) {
        original = find_original(request.original, kResourceTag);
    }

    const std::size_t window_count = resource->windows.size();
    if (window_count > 0xFFFFFFFFull / 8) {
        return fail("窗口数超过 u32");
    }
    ByteWriter writer(original.present ? original.data.size()
                                       : resource->raw_size);
    writer.write_u32(static_cast<std::uint32_t>(8 * window_count));
    for (const std::uint32_t tag : resource->window_tags) {
        writer.write_u32(tag);
    }
    for (const std::uint32_t slot : resource->window_address_slots) {
        writer.write_u32(slot);
    }

    if (window_count != 0) {
        if (!original.present) {
            return fail("资源段有窗口但缺少原始字节，无法保留窗口记录");
        }
        for (std::size_t i = 0; i < window_count; ++i) {
            const model::WindowHeader& window = resource->windows[i];
            if (window.raw_offset > original.data.size() ||
                window.raw_length > original.data.size() - window.raw_offset) {
                return fail("窗口 " + std::to_string(i) + " 原始记录越界");
            }
            std::size_t total_offset = 0;
            if (auto status = window_total_offset(
                    original.data.subspan(window.raw_offset, window.raw_length),
                    total_offset);
                !status.ok()) {
                return status;
            }
            const std::uint64_t total = 8ull * window.record_count + 4ull +
                                        window.entry_area_size;
            if (total > 0xFFFFFFFFull) {
                return fail("窗口 " + std::to_string(i) + " total 超过 u32");
            }
            const std::size_t record_start = writer.size();
            writer.write_bytes(original.data.data() + window.raw_offset,
                               window.raw_length);
            if (auto status = writer.patch_u32(
                    record_start + total_offset,
                    static_cast<std::uint32_t>(total));
                !status.ok()) {
                return status;
            }
            if (i + 1 < window_count) {
                const std::size_t gap = window.raw_offset + window.raw_length;
                if (gap + 4 > original.data.size()) {
                    return fail("窗口间槽位越界");
                }
                writer.write_bytes(original.data.data() + gap, 4);
            }
        }
        if (writer.size() != resource->constants_offset) {
            return fail("窗口区结束位置与常量表起点不一致: " +
                        std::to_string(writer.size()) + " != " +
                        std::to_string(resource->constants_offset));
        }
    }

    if (auto status = append_constants(writer, *resource, original.data);
        !status.ok()) {
        return status;
    }
    if (!resource->trailing.empty()) {
        writer.write_bytes(resource->trailing.data(), resource->trailing.size());
    }
    // S3/S4：窗口/控件/菜单条目首 4B 类型码定点改写（不重发窗口记录）。
    for (const ContainerWriteRequest::ResourceTypePatch& patch :
         request.resource_type_patches) {
        if (patch.offset > writer.size() ||
            writer.size() - patch.offset < 4) {
            return fail("资源段类型码 patch 越界: offset=" +
                        std::to_string(patch.offset) + " size=" +
                        std::to_string(writer.size()));
        }
        if (auto status = writer.patch_u32(patch.offset, patch.type_code);
            !status.ok()) {
            return status;
        }
    }
    out = writer.take();
    return {};
}

// 0x500：FromTxt 由声明 TAG 生成；FromE 保留原始段；
// 两者都没有时写 28B 0 + u32 -1。
Status build_symbols(const ContainerWriteRequest& request,
                     std::span<const std::uint8_t> raw,
                     std::vector<std::uint8_t>& out) {
    if (request.from_txt != nullptr) {
        // 严格回环：`保真.符号名段` 原样写出（含陈旧符号/路径/哈希）。
        if (!request.from_txt->faithful.symbol_names.empty()) {
            out = request.from_txt->faithful.symbol_names;
            return {};
        }
        return build_txt_symbols(*request.program, request.windows, out);
    }
    if (!raw.empty()) {
        out.assign(raw.begin(), raw.end());
        return {};
    }
    ByteWriter writer(32);
    writer.write_u32(0);  // 路径长
    writer.write_u32(0);  // N
    writer.write_u32(0);  // 块长
    for (int i = 0; i < 4; ++i) writer.write_u32(0);
    writer.write_u32(0xFFFFFFFFu);
    out = writer.take();
    return {};
}

void build_edit(std::span<const std::uint8_t> raw,
                std::vector<std::uint8_t>& out) {
    if (!raw.empty()) {
        out.assign(raw.begin(), raw.end());
        return;
    }
    out.assign(kDefaultEditBytes, kDefaultEditBytes + sizeof(kDefaultEditBytes));
}

std::vector<std::uint8_t> zeros(std::size_t count) {
    return std::vector<std::uint8_t>(count, 0);
}

// source 非空时原样保留 32B 名称字段（FromE）；否则按规范名生成。
Status add_segment(std::vector<SegmentOut>& segments, std::uint32_t type_tag,
                   std::string_view name_utf8,
                   std::span<const std::uint8_t> source_name,
                   std::uint32_t flags, std::vector<std::uint8_t> data) {
    SegmentOut segment;
    segment.type_tag = type_tag;
    if (source_name.size() == segment.name_field.size()) {
        std::memcpy(segment.name_field.data(), source_name.data(),
                    segment.name_field.size());
    } else {
        auto name = encode_name_field(name_utf8, type_tag);
        if (!name.ok()) return name.status();
        segment.name_field = name.take();
    }
    segment.flags = flags;
    segment.data = std::move(data);
    segments.push_back(std::move(segment));
    return {};
}

Status add_optional(std::vector<SegmentOut>& segments,
                    const container::Container* original,
                    std::uint32_t type_tag, std::string_view name_utf8) {
    const OriginalSegment found = find_original(original, type_tag);
    if (!found.present) return {};
    return add_segment(segments, type_tag, name_utf8, found.raw_name,
                       found.flags,
                       std::vector<std::uint8_t>(found.data.begin(),
                                                 found.data.end()));
}

Result<std::vector<codec::MethodCodeBytes>> sections_from_model(
    const ast::Program& program, const model::ProgramSegment& model) {
    std::unordered_map<std::uint32_t, std::size_t> by_tag;
    by_tag.reserve(model.methods.size() * 2 + 1);
    for (std::size_t i = 0; i < model.methods.size(); ++i) {
        by_tag.emplace(model.methods[i].tag, i);
    }
    std::vector<codec::MethodCodeBytes> sections;
    sections.reserve(program.methods.size());
    for (const ast::Method& method : program.methods) {
        const auto found = by_tag.find(method.tag);
        if (found == by_tag.end()) {
            return fail("方法 TAG 在原始程序段中不存在: " +
                        std::to_string(method.tag));
        }
        const model::Method& source = model.methods[found->second];
        codec::MethodCodeBytes copy;
        copy.seg0 = source.sections.data[0];
        copy.seg1 = source.sections.data[1];
        copy.seg2 = source.sections.data[2];
        copy.seg3 = source.sections.data[3];
        copy.seg4 = source.sections.data[4];
        copy.seg5 = source.sections.data[5];
        sections.push_back(std::move(copy));
    }
    return sections;
}

Status build_program_segment(const ContainerWriteRequest& request,
                             std::vector<std::uint8_t>& out) {
    std::vector<codec::MethodCodeBytes> computed;
    std::span<const codec::MethodCodeBytes> sections = request.method_sections;
    if (sections.empty() && request.program_model != nullptr) {
        auto built = sections_from_model(*request.program, *request.program_model);
        if (!built.ok()) return built.status();
        computed = built.take();
        sections = std::span<const codec::MethodCodeBytes>(computed.data(),
                                                           computed.size());
    }

    ProgramWriteRequest program_request;
    program_request.program = request.program;
    program_request.method_sections = sections;
    program_request.original = request.program_model;
    program_request.module_ec = request.module_ec;
    program_request.debug_build = request.debug_build;
    program_request.lossy_gbk = request.lossy_gbk;
    program_request.module_ec_limits = request.module_ec_limits;
    program_request.module_ec_libraries = std::span<const SupportLibraryDescriptor>(
        request.module_ec_libraries.data(), request.module_ec_libraries.size());
    program_request.module_ec_libraries_override =
        request.module_ec_libraries_override;
    // 公共程序集 TAG：0x0B action==1 优先（edge.e 等 attr 全 0 的工程），
    // 回退 AST 公开类（attr&1 且 0x49 空间）。
    std::vector<std::uint32_t> public_tags;
    if (request.module_ec) {
        std::span<const std::uint8_t> raw_actions;
        if (request.from_txt != nullptr &&
            !request.from_txt->faithful.public_actions.empty()) {
            raw_actions = request.from_txt->faithful.public_actions;
        } else {
            const OriginalSegment source =
                find_original(request.original, kAux2Tag);
            if (source.present) raw_actions = source.data;
        }
        if (!request.module_ec_public_actions.empty()) {
            for (const auto& [tag, action] :
                 request.module_ec_public_actions) {
                if (model::public_action_is_export(action)) {
                    public_tags.push_back(tag);
                }
            }
            raw_actions = {};
        }
        for (std::size_t offset = 0; offset + 8 <= raw_actions.size();
             offset += 8) {
            // 0x0B 只认 action=1（model/module_public.h）。
            if (!model::public_action_is_export(
                    load_u32(raw_actions, offset + 4))) {
                continue;
            }
            public_tags.push_back(load_u32(raw_actions, offset));
        }
        if (public_tags.empty()) {
            for (const ast::Assembly& assembly : request.program->assemblies) {
                if (!model::class_attr_is_public(assembly.attr)) continue;
                if (!model::is_class_assembly(assembly.tag)) continue;
                public_tags.push_back(assembly.tag);
            }
        }
    }
    program_request.public_assembly_tags = public_tags;
    if (request.module_ec_head0 != 0 && request.from_txt == nullptr) {
        program_request.head0 = request.module_ec_head0;
    }
    if (request.from_txt != nullptr) {
        program_request.support_libraries =
            std::span<const SupportLibraryDescriptor>(
                request.from_txt->support_libraries.data(),
                request.from_txt->support_libraries.size());
        program_request.head0 = request.from_txt->program_head0;
        program_request.icon = request.from_txt->icon;
        program_request.trailing = request.from_txt->faithful.program_tail;
        program_request.from_txt = true;
        program_request.library_tail = request.from_txt->library_tail;
        program_request.extension = request.from_txt->extension;
        if (!request.from_txt->tables.empty()) {
            program_request.tables = &request.from_txt->tables;
        }
    }
    if (request.original != nullptr) {
        program_request.original_bytes =
            find_original(request.original, kProgramTag).data;
    }
    auto written = write_program_segment(program_request);
    if (!written.ok()) return written.status();
    out = written.take();
    return {};
}

// 0x0C 长度串：u32 字节数 + GBK 字节（无 NUL）。
Status append_gbk_lenstr(std::vector<std::uint8_t>& out,
                         std::string_view utf8, const char* what) {
    auto gbk = common::utf8_to_gbk(utf8);
    if (!gbk.ok()) {
        return fail(std::string(what) + " GBK 编码失败: " +
                    gbk.status().message());
    }
    const std::string& bytes = gbk.value();
#if SIZE_MAX > 0xFFFFFFFFull
    if (bytes.size() > 0xFFFFFFFFull) {
        return fail(std::string(what) + " 长度超过 u32");
    }
#endif
    append_u32_le(out, static_cast<std::uint32_t>(bytes.size()));
    out.insert(out.end(), bytes.begin(), bytes.end());
    return {};
}

// 0x0C 模块记录（研究 §3.2 实测布局）：
//   u32 count；每模块
//     u32 marker=2, u32 ec_size, u64 FILETIME, u32 flags,
//     lenstr name, lenstr path,
//     u32 tag_bytes(=4*n), u32 tags[n], u32 count_bytes(=4*n), u32 counts[n]
// flags 低 bit0 = `继续公开`；其余位由调用方原样给出。
Status build_module_table(const std::vector<FromTxtModule>& modules,
                          std::vector<std::uint8_t>& out) {
#if SIZE_MAX > 0xFFFFFFFFull
    if (modules.size() > 0xFFFFFFFFull) return fail("模块数超过 u32");
#endif
    std::size_t capacity = 4 + modules.size() * 40;
    for (const FromTxtModule& module : modules) {
        capacity += module.name.size() + module.path.size();
        capacity += module.spaces.size() * 8;
    }
    out.clear();
    out.reserve(capacity);
    append_u32_le(out, static_cast<std::uint32_t>(modules.size()));
    for (const FromTxtModule& module : modules) {
        if (module.spaces.size() > 0x3FFFFFFFull) {
            return fail("模块 TAG 空间数超过 u32");
        }
        append_u32_le(out, 2);  // marker
        append_u32_le(out, module.file_size);
        append_u64_le(out, module.file_time);
        append_u32_le(out, module.flags);  // bit0 = 继续公开
        if (auto status = append_gbk_lenstr(out, module.name, "模块名");
            !status.ok()) {
            return status;
        }
        if (auto status = append_gbk_lenstr(out, module.path, "模块路径");
            !status.ok()) {
            return status;
        }
        const std::uint32_t table_bytes =
            static_cast<std::uint32_t>(module.spaces.size() * 4);
        append_u32_le(out, table_bytes);
        for (const FromTxtModuleSpace& space : module.spaces) {
            append_u32_le(out, space.tag);
        }
        append_u32_le(out, table_bytes);
        for (const FromTxtModuleSpace& space : module.spaces) {
            append_u32_le(out, space.count);
        }
    }
    return {};
}

// 0x0F 易模块记录 2：u32 count + count×8B 0。
Status build_module2_table(std::size_t count, std::vector<std::uint8_t>& out) {
#if SIZE_MAX > 0xFFFFFFFFull
    if (count > 0xFFFFFFFFull) return fail("模块数超过 u32");
#endif
    out.assign(4 + count * 8, 0);
    const std::uint32_t declared = static_cast<std::uint32_t>(count);
    out[0] = static_cast<std::uint8_t>(declared & 0xFFu);
    out[1] = static_cast<std::uint8_t>((declared >> 8) & 0xFFu);
    out[2] = static_cast<std::uint8_t>((declared >> 16) & 0xFFu);
    out[3] = static_cast<std::uint8_t>((declared >> 24) & 0xFFu);
    return {};
}

}  // namespace

common::Result<std::vector<std::uint8_t>> write_container(
    const ContainerWriteRequest& request) {
    // 文本工程有损 GBK：FromTxt 段（用户信息/0x500 符号名/窗口控件/
    // 0x0C 模块名与路径等）统一替换不可表示字符为 '?'。默认严格。
    std::optional<common::GbkLossyScope> lossy_scope;
    if (request.lossy_gbk) lossy_scope.emplace(true);
    if (request.program == nullptr) {
        return fail("write_container: program 为空");
    }
    const ast::Program& program = *request.program;
    const container::Container* original = request.original;
    // `.ec` 易模块：段名/flags 用真实 `.ec` 的规范默认值（不抄源 `.e`
    // 段头），可选段按 B16-1 规则裁剪。
    const bool module_ec = request.module_ec;
    const std::span<const std::uint8_t> no_name;

    std::vector<SegmentOut> segments;
    segments.reserve(14);

    const OriginalSegment system = find_original(original, kSystemTag);
    const OriginalSegment user = find_original(original, kUserTag);
    const OriginalSegment symbol = find_original(original, kSymbolTag);
    const OriginalSegment edit = find_original(original, kEditTag);

    // 1. 0x200 系统信息。
    {
        std::vector<std::uint8_t> data;
        if (auto status = build_system(system.data, request.from_txt, module_ec,
                                       data);
            !status.ok()) {
            return status;
        }
        if (auto status = add_segment(segments, kSystemTag, "系统信息段",
                                      module_ec ? no_name : name_source(system),
                                      module_ec
                                          ? 0u
                                          : (system.present ? system.flags : 0),
                                      std::move(data));
            !status.ok()) {
            return status;
        }
    }
    // 2. 0x100 用户信息。
    {
        std::vector<std::uint8_t> data;
        if (auto status = build_user(user.data, request.from_txt, data);
            !status.ok()) {
            return status;
        }
        if (auto status = add_segment(segments, kUserTag, "用户信息段",
                                      module_ec ? no_name : name_source(user),
                                      module_ec
                                          ? 1u
                                          : (user.present ? user.flags : 1),
                                      std::move(data));
            !status.ok()) {
            return status;
        }
    }
    // 3. 0x400 资源段。
    {
        std::vector<std::uint8_t> data;
        if (auto status = build_resource(request, data); !status.ok()) {
            return status;
        }
        const OriginalSegment resource = find_original(original, kResourceTag);
        if (auto status = add_segment(
                segments, kResourceTag, "程序资源段",
                module_ec ? no_name : name_source(resource),
                module_ec ? 0u : (resource.present ? resource.flags : 0),
                std::move(data));
            !status.ok()) {
            return status;
        }
    }
    // 4. 0x300 程序段（W27c2）。
    {
        std::vector<std::uint8_t> data;
        if (auto status = build_program_segment(request, data); !status.ok()) {
            return status;
        }
        const OriginalSegment source = find_original(original, kProgramTag);
        if (auto status = add_segment(segments, kProgramTag, "程序段",
                                      module_ec ? no_name : name_source(source),
                                      module_ec
                                          ? 0u
                                          : (source.present ? source.flags : 0),
                                      std::move(data));
            !status.ok()) {
            return status;
        }
    }
    // 5. 0x0D 易包信息：严格模式原样携带，否则 4×方法数 个 0。
    //    `.ec` 模式：源段存在则复制（保留 EPK 方法名——核心模块必需），
    //    缺失写 4×方法数 个 0。
    {
        const std::uint64_t bytes = 4ull * program.methods.size();
        if (bytes > 0xFFFFFFFFull) {
            return fail("易包信息段长度超过 u32");
        }
        const OriginalSegment source = find_original(original, kEpkgTag);
        std::vector<std::uint8_t> data;
        if (module_ec && !request.epk_method_names.empty()) {
            // B18 C18-4：按方法表顺序逐条写 `[u32 len][GBK 易包名]`；
            // 空串=本地方法（写 0）。调用方必须与 program.methods 同序。
            if (request.epk_method_names.size() != program.methods.size()) {
                return fail("易包方法名数量与程序方法数不一致");
            }
            data.reserve(static_cast<std::size_t>(bytes));
            for (const std::string& name : request.epk_method_names) {
                if (auto status =
                        append_gbk_lenstr(data, name, "易包方法名");
                    !status.ok()) {
                    return status;
                }
            }
        } else if (module_ec) {
            data = source.present
                       ? std::vector<std::uint8_t>(source.data.begin(),
                                                   source.data.end())
                       : zeros(static_cast<std::size_t>(bytes));
        } else {
            data = request.from_txt != nullptr &&
                           !request.from_txt->faithful.epkg_info.empty()
                       ? request.from_txt->faithful.epkg_info
                       : zeros(static_cast<std::size_t>(bytes));
        }
        if (auto status = add_segment(
                segments, kEpkgTag, "易包信息段1",
                module_ec ? no_name : name_source(source),
                module_ec ? 1u : (source.present ? source.flags : 1),
                std::move(data));
            !status.ok()) {
            return status;
        }
    }
    // 6. 0x08 初始模块：固定 6B 0；`.ec` 模式复制源段（缺失写 6B 0）。
    {
        const OriginalSegment source = find_original(original, kInitModuleTag);
        std::vector<std::uint8_t> data = zeros(6);
        if (module_ec && !request.module_ec_initial_modules.empty()) {
            const std::size_t count = request.module_ec_initial_modules.size();
            if (count > 0xFFFFu) {
                return fail("0x08 初始模块数超过 u16");
            }
            data.clear();
            append_u16_le(data, static_cast<std::uint16_t>(count));
            for (const std::string& module : request.module_ec_initial_modules) {
                std::string gbk;
                if (auto status =
                        encode_gbk_utf8(module, gbk, "初始模块名");
                    !status.ok()) {
                    return status;
                }
                append_u32_le(data, static_cast<std::uint32_t>(gbk.size()));
                data.insert(data.end(), gbk.begin(), gbk.end());
            }
            data.insert(data.end(), request.module_ec_initial_tail.begin(),
                        request.module_ec_initial_tail.end());
        } else if (module_ec && source.present) {
            data.assign(source.data.begin(), source.data.end());
        }
        if (auto status = add_segment(
                segments, kInitModuleTag, "初始模块段",
                module_ec ? no_name : name_source(source),
                module_ec ? 0u : (source.present ? source.flags : 0),
                std::move(data));
            !status.ok()) {
            return status;
        }
    }

    // 7..9 可选：0x0C / 0x0F / 0x0B。
    // `.ec` 模式完全不写 0x0C/0x0F（真实 `.ec` 238/298 无这两段；
    // 内嵌模块依赖由 0x08 表达）。
    if (module_ec) {
        // 跳过。
    } else if (!request.modules.empty()) {
        std::vector<std::uint8_t> data;
        if (auto status = build_module_table(request.modules, data);
            !status.ok()) {
            return status;
        }
        // IDE 真实样本：0x0C 段名“易模块记录段”、flags=0；0x0F 段名
        // “易模块记录段2”、flags=1（test3/mod29/client/f1 全部一致）。
        if (auto status = add_segment(segments, kModuleTag, "易模块记录段", {},
                                      0, std::move(data));
            !status.ok()) {
            return status;
        }
        std::vector<std::uint8_t> data2;
        if (auto status = build_module2_table(request.modules.size(), data2);
            !status.ok()) {
            return status;
        }
        if (auto status =
                add_segment(segments, kModule2Tag, "易模块记录段2", {}, 1,
                            std::move(data2));
            !status.ok()) {
            return status;
        }
    } else {
        if (auto status =
                add_optional(segments, original, kModuleTag, "模块记录段");
            !status.ok()) {
            return status;
        }
        if (auto status =
                add_optional(segments, original, kModule2Tag, "易模块记录段2");
            !status.ok()) {
            return status;
        }
    }
    // 0x0B 公开动作：严格 `保真.公开动作段` 原样写；FromTxt 无保真段时
    // 按公开类程序集（attr&1、0x49 空间）重建 `(TAG, 1)`；FromE 复制。
    // `.ec` 模式：取源/保真的 8B 记录并只保留 action==1；为空按 AST
    // 重建；仍为空则省略整段（B16-1 §3.1）。
    if (module_ec) {
        std::span<const std::uint8_t> raw_actions;
        const bool override_actions =
            !request.module_ec_public_actions.empty();
        if (!override_actions) {
            if (request.from_txt != nullptr &&
                !request.from_txt->faithful.public_actions.empty()) {
                raw_actions = request.from_txt->faithful.public_actions;
            } else {
                const OriginalSegment source = find_original(original, kAux2Tag);
                if (source.present) raw_actions = source.data;
            }
        }
        std::vector<std::uint8_t> actions;
        if (override_actions) {
            for (const auto& [tag, action] :
                 request.module_ec_public_actions) {
                if (!model::public_action_is_export(action)) continue;
                append_u32_le(actions, tag);
                append_u32_le(actions, action);
            }
        }
        for (std::size_t offset = 0; offset + 8 <= raw_actions.size();
             offset += 8) {
            // 0x0B 只认 action=1（model/module_public.h）。
            if (!model::public_action_is_export(
                    load_u32(raw_actions, offset + 4))) {
                continue;
            }
            actions.insert(actions.end(),
                           raw_actions.begin() +
                               static_cast<std::ptrdiff_t>(offset),
                           raw_actions.begin() +
                               static_cast<std::ptrdiff_t>(offset + 8));
        }
        if (actions.empty()) {
            for (const ast::Assembly& assembly : program.assemblies) {
                if (!model::class_attr_is_public(assembly.attr)) continue;
                if (!model::is_class_assembly(assembly.tag)) continue;
                append_u32_le(actions, assembly.tag);
                append_u32_le(actions, 1);
            }
        }
        if (!actions.empty()) {
            if (auto status = add_segment(segments, kAux2Tag, "辅助信息段2",
                                          no_name, 1, std::move(actions));
                !status.ok()) {
                return status;
            }
        }
    } else if (request.from_txt != nullptr &&
        !request.from_txt->faithful.public_actions.empty()) {
        if (auto status = add_segment(
                segments, kAux2Tag, "辅助信息段2", {}, 1,
                request.from_txt->faithful.public_actions);
            !status.ok()) {
            return status;
        }
    } else if (request.from_txt != nullptr && request.program != nullptr) {
        std::vector<std::uint8_t> actions;
        for (const ast::Assembly& assembly : request.program->assemblies) {
            if (!model::class_attr_is_public(assembly.attr)) continue;
            if (!model::is_class_assembly(assembly.tag)) continue;
            for (int b = 0; b < 4; ++b) {
                actions.push_back(static_cast<std::uint8_t>(
                    (assembly.tag >> (8 * b)) & 0xFFu));
            }
            for (int b = 0; b < 4; ++b) {
                actions.push_back(
                    static_cast<std::uint8_t>((1u >> (8 * b)) & 0xFFu));
            }
        }
        if (!actions.empty()) {
            if (auto status = add_segment(segments, kAux2Tag, "辅助信息段2",
                                          {}, 1, std::move(actions));
                !status.ok()) {
                return status;
            }
        } else if (auto status =
                       add_optional(segments, original, kAux2Tag, "辅助信息段2");
                   !status.ok()) {
            return status;
        }
    } else if (auto status =
                   add_optional(segments, original, kAux2Tag, "辅助信息段2");
               !status.ok()) {
        return status;
    }

    // 10. 0x05 符号名：FromE 原样保留。`.ec` 不写（真实 `.ec` 仅 1/298）。
    if (!module_ec) {
        std::vector<std::uint8_t> data;
        if (auto status = build_symbols(request, symbol.data, data);
            !status.ok()) {
            return status;
        }
        if (auto status = add_segment(segments, kSymbolTag, "可丢失程序段",
                                      name_source(symbol),
                                      symbol.present ? symbol.flags : 1,
                                      std::move(data));
            !status.ok()) {
            return status;
        }
    }
    // 11. 0x09 编辑信息2：严格 `保真.编辑信息段` / 原始内容 / 默认 28B。
    //    `.ec` 不写（真实 `.ec` 仅 1/298）。
    if (!module_ec) {
        std::vector<std::uint8_t> data;
        build_edit(edit.data, data);
        if (request.from_txt != nullptr &&
            !request.from_txt->faithful.edit_info.empty()) {
            data = request.from_txt->faithful.edit_info;
        }
        if (auto status = add_segment(segments, kEditTag, "编辑信息段2",
                                      name_source(edit),
                                      edit.present ? edit.flags : 1,
                                      std::move(data));
            !status.ok()) {
            return status;
        }
    }

    // 12..13 可选：0x0A / 0x0E。`.ec` 两段都不写（真实 `.ec` 均 0/298）。
    if (module_ec) {
        // 跳过 0x0A。
    } else if (request.from_txt != nullptr &&
               !request.from_txt->faithful.events.empty()) {
        // 严格回环：0x0A 原样写回（事件顺序/TAG 与源 `.e` 一致）。
        if (auto status =
                add_segment(segments, kAux1Tag, "辅助信息段1", {}, 1,
                            request.from_txt->faithful.events);
            !status.ok()) {
            return status;
        }
    } else if (request.from_txt != nullptr && !request.events.empty()) {
        std::vector<std::uint8_t> data;
        data.reserve(16 * request.events.size());
        for (const FromTxtEvent& event : request.events) {
            append_u32_le(data, event.window_tag);
            append_u32_le(data, event.target_tag);
            append_u32_le(data, event.event_id);
            append_u32_le(data, event.method_tag);
        }
        if (auto status = add_segment(segments, kAux1Tag, "辅助信息段1", {}, 1,
                                      std::move(data));
            !status.ok()) {
            return status;
        }
    } else if (auto status =
                   add_optional(segments, original, kAux1Tag, "辅助信息段1");
               !status.ok()) {
        return status;
    }
    // 0x0E 分组：严格 `保真.分组段` 原样写；否则 FromE 复制。
    if (module_ec) {
        // 跳过 0x0E。
    } else if (request.from_txt != nullptr &&
               !request.from_txt->faithful.groups.empty()) {
        if (auto status =
                add_segment(segments, kGroupTag, "分组", {}, 1,
                            request.from_txt->faithful.groups);
            !status.ok()) {
            return status;
        }
        if (request.from_txt->faithful.has_group_header) {
            // 严格回环：原文 32B 段名 + header_check 原样写回。
            segments.back().name_field =
                request.from_txt->faithful.group_name;
            segments.back().header_check =
                request.from_txt->faithful.group_header_check;
            segments.back().has_header_check = true;
        }
    } else if (auto status =
                   add_optional(segments, original, kGroupTag, "分组");
               !status.ok()) {
        return status;
    }

    // 14. 0x07 空段。
    {
        const OriginalSegment empty = find_original(original, kEmptyTag);
        if (auto status = add_segment(segments, kEmptyTag, "",
                                      name_source(empty), empty.flags, {});
            !status.ok()) {
            return status;
        }
    }

    // 组装：文件签名 + 有序段。段头从零生成，序号按实际写出顺序 1 基递增。
    static constexpr char kContainerSignature[] = "CNWTEPRG";

    std::size_t total = kFileSignatureSize;
    for (const SegmentOut& segment : segments) {
        total += kSegmentHeaderSize + segment.data.size();
    }
    ByteWriter writer(total);
    writer.write_bytes(kContainerSignature, kFileSignatureSize);
    std::uint32_t ordinal = 1;
    for (const SegmentOut& segment : segments) {
        if (auto status = write_segment_header(
                writer, segment.type_tag, segment.name_field, ordinal++,
                segment.flags, segment.data, segment.has_header_check,
                segment.header_check);
            !status.ok()) {
            return status;
        }
    }
    return writer.take();
}

common::Result<ContainerRebuildResult> rebuild_container(
    const container::Container& original) {
    using Clock = std::chrono::steady_clock;
    const auto parse_start = Clock::now();

    std::size_t program_index = original.segment_count();
    std::size_t resource_index = original.segment_count();
    for (std::size_t i = 0; i < original.segment_count(); ++i) {
        if (original.segments()[i].type_tag == kProgramTag) {
            program_index = i;
        } else if (original.segments()[i].type_tag == kResourceTag) {
            resource_index = i;
        }
    }
    if (program_index == original.segment_count()) {
        return fail("rebuild-e: 找不到程序段 0x300");
    }
    auto program_model = model::ProgramSegment::parse(
        original.data(program_index));
    if (!program_model.ok()) return program_model.status();

    model::ResourceSegment resource_model;
    const model::ResourceSegment* resource = nullptr;
    if (resource_index != original.segment_count()) {
        auto parsed_resource =
            model::ResourceSegment::parse(original.data(resource_index));
        if (!parsed_resource.ok()) return parsed_resource.status();
        resource_model = parsed_resource.take();
        resource = &resource_model;
    }

    // R20/A4：parse_e 的旧 0x200 归属迁移依赖当前模块信息（0x0C 0x05
    // 区间）。与其他 `.e` 通路一致，在解析前设置活动上下文，避免把真正的
    // 模块全局误迁移为项目自身公开。
    const model::ModuleInfo module_info = model::parse_module_info(original);
    const model::ModuleInfoScope module_scope(&module_info);

    auto program = codec::parse_e(program_model.value(), resource);
    if (!program.ok()) return program.status();

    ContainerRebuildResult result;
    result.stats.parse_ms =
        std::chrono::duration<double, std::milli>(Clock::now() - parse_start)
            .count();
    result.stats.segments = 9 + count_optional(original);

    ContainerWriteRequest request;
    request.program = &program.value();
    request.original = &original;
    request.program_model = &program_model.value();
    request.resource_model = resource;

    const auto build_start = Clock::now();
    auto written = write_container(request);
    result.stats.build_ms =
        std::chrono::duration<double, std::milli>(Clock::now() - build_start)
            .count();
    if (!written.ok()) return written.status();
    result.bytes = written.take();
    return result;
}

common::Result<std::vector<std::uint8_t>> render_txt_resource_windows(
    const model::WindowSet& windows) {
    std::vector<std::uint8_t> out;
    if (auto status = append_windows_from_txt(windows, out); !status.ok()) {
        return status;
    }
    // 空常量表：[u32 常量数 0][u32 表体长度 0]。
    append_u32_le(out, 0);
    append_u32_le(out, 0);
    return out;
}

}  // namespace ecxx::writer
