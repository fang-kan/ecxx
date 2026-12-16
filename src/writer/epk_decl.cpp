// ecxx — EPK 声明 `.ec` 生成（W35，G6 下移到 writer）
#include "writer/epk_decl.h"

#include "codec/emit_e.h"
#include "common/encoding.h"
#include "container/container.h"
#include "libmeta/reader.h"
#include "model/module_public.h"
#include "model/module_segment.h"
#include "model/support_limits.h"
#include "writer/container_writer.h"
#include "writer/program_writer.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ecxx::writer {
namespace {

constexpr std::uint32_t kSystemTag = 0x02007319u;
constexpr std::uint32_t kUserTag = 0x01007319u;
constexpr std::uint32_t kResourceTag = 0x04007319u;
constexpr std::uint32_t kProgramTag = 0x03007319u;
constexpr std::uint32_t kEpkgTag = 0x0D007319u;
constexpr std::uint32_t kInitModuleTag = 0x08007319u;
constexpr std::uint32_t kPublicActionTag = 0x0B007319u;
constexpr std::uint32_t kEmptyTag = 0x07007319u;

constexpr std::size_t kSegmentHeaderSize = container::kSegmentHeaderSize;
constexpr std::size_t kNameFieldOffset = 12;

// ECL 声明 `.ec` 的方法空桩：seg0..seg4 = 0，seg5 = 19B。
constexpr std::uint8_t kMethodStub[19] = {
    0x6A, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x01};

// 0x100 无源时的 48B 默认尾部（R10 §3：首字节 1，其余 0）。
constexpr std::uint8_t kDefaultUserTail[48] = {0x01};

void put_u16(std::vector<std::uint8_t>& bytes, std::size_t offset,
             std::uint16_t value) {
    bytes[offset] = static_cast<std::uint8_t>(value & 0xFFu);
    bytes[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
}

void put_u32(std::vector<std::uint8_t>& bytes, std::size_t offset,
             std::uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        bytes[offset + static_cast<std::size_t>(i)] =
            static_cast<std::uint8_t>((value >> (8 * i)) & 0xFFu);
    }
}

std::uint32_t load_u32(std::span<const std::uint8_t> bytes,
                       std::size_t offset) {
    std::uint32_t value = 0;
    for (int i = 3; i >= 0; --i) {
        value = (value << 8) | bytes[offset + static_cast<std::size_t>(i)];
    }
    return value;
}

std::vector<std::uint8_t> gbk_bytes(std::string_view utf8) {
    auto encoded = common::utf8_to_gbk(utf8);
    if (encoded.ok()) {
        const std::string& text = encoded.value();
        return std::vector<std::uint8_t>(text.begin(), text.end());
    }
    return std::vector<std::uint8_t>(utf8.begin(), utf8.end());
}

// 与 writer/container_writer.cpp 的段名编码一致：前 30B 与类型字节做 XOR，
// 空名整段全 0。
std::array<std::uint8_t, 32> encode_name_field(std::string_view utf8,
                                               std::uint32_t type_tag) {
    std::array<std::uint8_t, 32> field{};
    const std::vector<std::uint8_t> gbk = gbk_bytes(utf8);
    if (gbk.empty()) return field;
    const std::size_t count = std::min<std::size_t>(30, gbk.size());
    for (std::size_t i = 0; i < 30; ++i) {
        const std::uint8_t key = static_cast<std::uint8_t>(
            type_tag >> (8 * ((i + 1) & 3)));
        const std::uint8_t plain =
            i < count ? gbk[i] : static_cast<std::uint8_t>(0);
        field[i] = static_cast<std::uint8_t>(plain ^ key);
    }
    return field;
}

struct SourceSegment {
    bool present = false;
    std::uint32_t flags = 0;
    std::array<std::uint8_t, 32> name_field{};
    std::vector<std::uint8_t> data;
};

std::unordered_map<std::uint32_t, SourceSegment> index_source_segments(
    std::span<const std::uint8_t> source_container) {
    std::unordered_map<std::uint32_t, SourceSegment> result;
    if (source_container.empty()) return result;
    container::Container parsed;
    std::vector<std::uint8_t> owned(source_container.begin(),
                                    source_container.end());
    if (!parsed.parse_buffer(std::move(owned)).ok()) return result;
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        const container::SegmentHeader& header = parsed.segments()[i];
        SourceSegment segment;
        segment.present = true;
        segment.flags = header.flags;
        std::memcpy(segment.name_field.data(),
                    header.raw_header.data() + kNameFieldOffset,
                    segment.name_field.size());
        const std::span<const std::uint8_t> data = parsed.data(i);
        segment.data.assign(data.begin(), data.end());
        result.emplace(header.type_tag, std::move(segment));
    }
    return result;
}

bool owner_is_class_assembly(const ast::Program& program, std::uint32_t owner) {
    for (const ast::Assembly& assembly : program.assemblies) {
        if (assembly.tag == owner) return (assembly.tag >> 24) == 0x49u;
    }
    return false;
}

bool is_class_type_code(std::uint32_t type_code) {
    return ((type_code & ~0x20000000u) >> 24) == 0x49u;
}

bool is_user_type_code(std::uint32_t type_code) {
    return ((type_code & ~0x20000000u) >> 24) == 0x41u;
}

// 类型闭包里是否直接或间接（经用户数据类型 0x41 成员）引用 0x49 类/窗口
// 程序集。visited_types 防止递归类型成环。
bool type_references_class(const ast::Program& program,
                           std::uint32_t type_code,
                           std::unordered_set<std::uint32_t>& visited_types,
                           std::uint32_t& class_tag) {
    type_code &= ~0x20000000u;
    if (type_code == 0) return false;
    if (is_class_type_code(type_code)) {
        class_tag = type_code;
        return true;
    }
    if (!is_user_type_code(type_code)) return false;
    if (!visited_types.insert(type_code).second) return false;
    for (const ast::TypeDecl& type : program.types) {
        if (type.tag != type_code) continue;
        if (type.members.count == 0 ||
            static_cast<std::uint64_t>(type.members.begin) +
                    type.members.count >
                program.vars.size()) {
            return false;
        }
        for (std::uint32_t i = 0; i < type.members.count; ++i) {
            const ast::VarDecl& member =
                program.vars[type.members.begin + i];
            if (type_references_class(program, member.type, visited_types,
                                      class_tag)) {
                return true;
            }
        }
        return false;
    }
    return false;
}

std::string class_display_name(const ast::Program& program,
                               std::uint32_t class_tag) {
    for (const ast::Assembly& assembly : program.assemblies) {
        if (assembly.tag != class_tag) continue;
        const std::string name(ast::string_at(program, assembly.name));
        if (!name.empty()) return name;
        break;
    }
    constexpr char kHex[] = "0123456789ABCDEF";
    std::string text = "0x";
    for (int shift = 28; shift >= 0; shift -= 4) {
        text.push_back(kHex[(class_tag >> shift) & 0xFu]);
    }
    return text;
}

// ECL 同语义拒绝（用户决策 2026-11-14）：ECL `-p` 对公开输出签名中的
// 0x49 类/窗口类型报 10150，ecxx `epk` 也必须拒绝，不生成声明 `.ec`。
// 检查公开方法返回/参数、公开用户数据类型成员、公开 DLL 签名的类型闭包；
// 仅作用于 epk 声明通路，普通 exe 的类类型仍然合法。
common::Status check_public_class_signatures(
    const ast::Program& program,
    const std::vector<std::uint32_t>* imported_method_tags) {
    std::unordered_set<std::uint32_t> imported_set;
    if (imported_method_tags != nullptr) {
        imported_set.insert(imported_method_tags->begin(),
                            imported_method_tags->end());
    }
    const auto reject = [&](std::uint32_t class_tag) {
        return common::Status::failure(
            "错误(10150): 被直接/间接公开输出的数据类型\"" +
            class_display_name(program, class_tag) +
            "\"不能为窗口或类数据类型（ECL 不支持 EPK 类签名）");
    };
    const auto check_type = [&](std::uint32_t type_code) -> common::Status {
        std::unordered_set<std::uint32_t> visited_types;
        std::uint32_t class_tag = 0;
        if (type_references_class(program, type_code, visited_types,
                                  class_tag)) {
            return reject(class_tag);
        }
        return {};
    };

    for (const ast::Method& method : program.methods) {
        if (imported_set.find(method.tag) != imported_set.end()) continue;
        if (!model::method_is_public(method.attr)) continue;
        if (owner_is_class_assembly(program, method.owner)) continue;
        if (auto status = check_type(method.ret_type); !status.ok()) {
            return status;
        }
        if (method.params.count == 0 ||
            static_cast<std::uint64_t>(method.params.begin) +
                    method.params.count >
                program.vars.size()) {
            continue;
        }
        for (std::uint32_t i = 0; i < method.params.count; ++i) {
            const ast::VarDecl& param = program.vars[method.params.begin + i];
            if (auto status = check_type(param.type); !status.ok()) {
                return status;
            }
        }
    }
    for (const ast::TypeDecl& type : program.types) {
        if (!model::type_is_public(type.flag)) continue;
        if (auto status = check_type(type.tag); !status.ok()) {
            return status;
        }
    }
    for (const ast::DllDecl& dll : program.dlls) {
        if (!model::dll_is_public(dll.flag)) continue;
        if (auto status = check_type(dll.ret_type); !status.ok()) {
            return status;
        }
        if (dll.params.count == 0 ||
            static_cast<std::uint64_t>(dll.params.begin) + dll.params.count >
                program.vars.size()) {
            continue;
        }
        for (std::uint32_t i = 0; i < dll.params.count; ++i) {
            const ast::VarDecl& param = program.vars[dll.params.begin + i];
            if (auto status = check_type(param.type); !status.ok()) {
                return status;
            }
        }
    }
    return {};
}

// 把 src 的变量区间复制到 dst.vars，返回新区间。
ast::Range append_vars(ast::Program& dst, const ast::Program& src,
                       ast::Range range) {
    if (range.count == 0 ||
        static_cast<std::uint64_t>(range.begin) + range.count >
            src.vars.size()) {
        return {0, 0};
    }
    const std::uint32_t begin = static_cast<std::uint32_t>(dst.vars.size());
    dst.vars.insert(dst.vars.end(), src.vars.begin() + range.begin,
                    src.vars.begin() + range.begin + range.count);
    return {begin, range.count};
}

// 由未裁剪的模块 AST 构造声明 AST：只保留公开普通方法 / 公开类型 /
// 公开常量 / 公开 DLL；方法体为空，参数变量重映射到新变量表。
// imported_method_tags：0x0C 模块导入的方法 TAG（声明桩/克隆/别名），
// 不属于本工程公开接口，ECL `-p` 不写入声明 `.ec`。
// reexport_const_tags/flags：`继续公开` 模块的公开常量（消费者 TAG 与
// 源 `.ec` flags 2/18）；按源 flags 写入声明常量表，导入常量 flags=4 不导出。
ast::Program build_declaration_program(
    ast::Program& program, std::string_view module_name,
    const std::vector<std::uint32_t>* imported_method_tags,
    const std::vector<std::uint32_t>& reexport_const_tags,
    const std::vector<std::uint32_t>& reexport_const_flags) {
    ast::Program decl;

    std::unordered_set<std::uint32_t> imported_set;
    if (imported_method_tags != nullptr) {
        imported_set.insert(imported_method_tags->begin(),
                            imported_method_tags->end());
    }
    const auto is_imported = [&imported_set](std::uint32_t tag) {
        return imported_set.find(tag) != imported_set.end();
    };

    constexpr std::uint32_t kAssemblyTag = 0x09000001u;
    const ast::StringId remark_id = program.arena.strings.intern(
        "_-@M<EPK_" + std::string(module_name) + ">");

    // 公开普通方法（attr&8，排除类程序集与 0x0C 模块导入方法）。
    const std::uint32_t methods_begin = 0;
    for (const ast::Method& method : program.methods) {
        if (is_imported(method.tag)) continue;
        if (!model::method_is_public(method.attr)) continue;
        if (owner_is_class_assembly(program, method.owner)) continue;
        ast::Method copy = method;
        copy.owner = kAssemblyTag;
        copy.params = append_vars(decl, program, method.params);
        // B99：ECL `-p` 把窗口事件方法的空 `this` 类型 0 归一化为整数型
        // （edge.ec 形参 this=0x80000301；返回类型仍为 0=void，b99 §2.5）。
        // 只改公开导出方法复制过来的形参，不动模块内部类型表/返回类型。
        for (std::uint32_t i = 0; i < copy.params.count; ++i) {
            ast::VarDecl& param = decl.vars[copy.params.begin + i];
            if (param.type == 0) param.type = 0x80000301u;
        }
        copy.locals = {0, 0};
        copy.body = 0;
        copy.extra = {};
        decl.methods.push_back(copy);
    }

    // 导出类型闭包（ECL `-p` 声明 `.ec` 口径，2026-12-16）：导出方法的
    // 形参/返回类型引用的自定义数据类型（0x41 空间，含数组位 0x20000000）
    // 都进入声明并置 flag=0x1；沿类型成员（TypeDecl.members 的 VarDecl.type）
    // 做传递闭包。显式 `公开` 类型（原 flag&1）仍作为根。0x49 类程序集
    // 类型不导出（公开签名引用 0x49 由 check_public_class_signatures 先行
    // 10150 拒绝）。ECL 证据：`main_fix.e` 的 4 个 flag=0x0 类型
    // 0x4106C770..0x4106C773 因导出方法形参引用（0x4106C773 成员再引用
    // 770/771/772）全部进入 `bak.ec` 且 flag=0x1。
    std::unordered_map<std::uint32_t, const ast::TypeDecl*> type_by_tag;
    type_by_tag.reserve(program.types.size() * 2 + 1);
    for (const ast::TypeDecl& type : program.types) {
        type_by_tag.emplace(type.tag, &type);
    }
    std::unordered_set<std::uint32_t> exported_types;
    std::vector<std::uint32_t> type_work;
    const auto add_exported_type = [&](std::uint32_t type_code) {
        const std::uint32_t clean = type_code & ~0x20000000u;
        if (!is_user_type_code(clean)) return;
        if (type_by_tag.find(clean) == type_by_tag.end()) return;
        if (exported_types.insert(clean).second) type_work.push_back(clean);
    };
    // 根：导出方法的形参/返回类型（与上面的方法筛选同口径）。
    for (const ast::Method& method : program.methods) {
        if (is_imported(method.tag)) continue;
        if (!model::method_is_public(method.attr)) continue;
        if (owner_is_class_assembly(program, method.owner)) continue;
        add_exported_type(method.ret_type);
        if (method.params.count == 0 ||
            static_cast<std::uint64_t>(method.params.begin) +
                    method.params.count >
                program.vars.size()) {
            continue;
        }
        for (std::uint32_t i = 0; i < method.params.count; ++i) {
            add_exported_type(program.vars[method.params.begin + i].type);
        }
    }
    // 根：显式公开类型（原 flag&1）。
    for (const ast::TypeDecl& type : program.types) {
        if (!model::type_is_public(type.flag)) continue;
        add_exported_type(type.tag);
    }
    // 传递闭包：类型成员类型（含数组位）引用到的类型。
    for (std::size_t at = 0; at < type_work.size(); ++at) {
        const auto found = type_by_tag.find(type_work[at]);
        if (found == type_by_tag.end()) continue;
        const ast::TypeDecl& type = *found->second;
        if (type.members.count == 0 ||
            static_cast<std::uint64_t>(type.members.begin) +
                    type.members.count >
                program.vars.size()) {
            continue;
        }
        for (std::uint32_t i = 0; i < type.members.count; ++i) {
            add_exported_type(program.vars[type.members.begin + i].type);
        }
    }
    // 按 program.types 原序复制（ECL 声明类型按 TAG 升序，与源顺序一致），
    // 保留原 tag/name/备注/成员，只把 flag 的公开位置 1。
    for (const ast::TypeDecl& type : program.types) {
        if (exported_types.find(type.tag) == exported_types.end()) continue;
        ast::TypeDecl copy = type;
        copy.flag |= model::kTypePublicFlag;
        copy.members = append_vars(decl, program, type.members);
        decl.types.push_back(copy);
    }

    // 公开 DLL（flag&2）。
    for (const ast::DllDecl& dll : program.dlls) {
        if (!model::dll_is_public(dll.flag)) continue;
        ast::DllDecl copy = dll;
        copy.params = append_vars(decl, program, dll.params);
        decl.dlls.push_back(copy);
    }

    // 公开常量：本工程 flags&2 + `继续公开` 模块再导出（flags 取源 `.ec`
    // 的 2/18）。导入常量 flags=4 不导出（ECL：未启用 `继续公开` 时模块
    // 常量只作为本模块内部常量，名字清空、flags 0/16）。
    std::unordered_map<std::uint32_t, std::uint32_t> reexport_flags;
    reexport_flags.reserve(reexport_const_tags.size() * 2 + 1);
    for (std::size_t i = 0; i < reexport_const_tags.size(); ++i) {
        const std::uint32_t flag = i < reexport_const_flags.size()
                                       ? reexport_const_flags[i]
                                       : 2u;
        reexport_flags.emplace(reexport_const_tags[i], flag);
    }
    for (const ast::ConstDecl& constant : program.consts) {
        const auto reexport = reexport_flags.find(constant.tag);
        const bool own_public = model::constant_is_public(constant.flags);
        if (!own_public && reexport == reexport_flags.end()) continue;
        ast::ConstDecl copy = constant;
        if (reexport != reexport_flags.end()) {
            // 源 `.ec` 的公开 flags（2/18）取代消费者 `.e` 的导入标记 4。
            copy.flags = static_cast<std::uint16_t>(reexport->second);
            // 消费者常量可能带模块导入时的原始块（raw），块头 `[u32 块长]
            // [u16 flags]` 的 flags 也要同步改写，否则写回会覆盖 flags。
            if (copy.raw.count >= 6 &&
                static_cast<std::uint64_t>(copy.raw.begin) + 6 <=
                    program.arena.blobs.size()) {
                program.arena.blobs[copy.raw.begin + 4] =
                    static_cast<std::uint8_t>(copy.flags & 0xFFu);
                program.arena.blobs[copy.raw.begin + 5] =
                    static_cast<std::uint8_t>((copy.flags >> 8) & 0xFFu);
            }
        }
        decl.consts.push_back(copy);
    }

    ast::Assembly assembly;
    assembly.tag = kAssemblyTag;
    assembly.attr = 0;
    assembly.base = 0;
    assembly.name = 0;  // ECL：声明程序集名为空。
    assembly.remark = remark_id;
    assembly.members = {0, 0};
    assembly.methods = {methods_begin,
                        static_cast<std::uint32_t>(decl.methods.size())};
    decl.assemblies.push_back(assembly);

    decl.globals = {0, 0};
    decl.unowned_methods = {0, 0};
    decl.windows.clear();
    decl.diagnostics.clear();
    decl.registry = {};
    // 支持库表在 prepare_declaration_libraries 中按“本工程接口签名实际
    // 用到的库”重建；这里先保留源表顺序供映射。
    decl.libraries = program.libraries;
    decl.module_libraries = program.module_libraries;

    // 复用源 arena（StringId/Range 均为下标，move 后仍有效）。
    decl.arena = std::move(program.arena);
    return decl;
}

// 声明 `.ec` 的库表：由公开方法/类型/DLL 签名里出现的支持库决定
// （ECL 实测 web.ec = krnln + eDB）。同时把签名里的库下标重写为新表的
// 0 基序号 + 1（ECL 生成声明时会把 eDB 从工程库表 3 改写为 2）。
constexpr std::uint32_t kModuleLibraryTypeBase = 0x4000u;

writer::SupportLibraryDescriptor krnln_descriptor();

std::string library_name_for_type_high(const ast::Program& program,
                                       std::uint32_t high) {
    if (high >= kModuleLibraryTypeBase && high < 0x8000u) {
        const std::size_t at = high - kModuleLibraryTypeBase;
        if (at < program.module_libraries.size()) {
            return std::string(ast::string_at(
                program, program.module_libraries[at]));
        }
        return {};
    }
    if (high >= 1 && high <= program.libraries.size()) {
        return std::string(
            ast::string_at(program, program.libraries[high - 1]));
    }
    return {};
}

void collect_type_library(const ast::Program& program, std::uint32_t type_code,
                          std::unordered_set<std::string>& used) {
    const std::uint32_t clean = type_code & ~0x20000000u;
    if (clean == 0) return;
    std::string name =
        library_name_for_type_high(program, (clean >> 16) & 0xFFFFu);
    if (!name.empty()) used.insert(std::move(name));
}

void collect_var_range_libraries(const ast::Program& program,
                                 const std::vector<ast::VarDecl>& vars,
                                 ast::Range range,
                                 std::unordered_set<std::string>& used) {
    if (range.count == 0) return;
    if (static_cast<std::uint64_t>(range.begin) + range.count > vars.size()) {
        return;
    }
    for (std::uint32_t i = 0; i < range.count; ++i) {
        collect_type_library(program, vars[range.begin + i].type, used);
    }
}

std::uint32_t remap_type_library(const ast::Program& program,
                                 std::uint32_t type_code,
                                 const std::unordered_map<std::string,
                                                          std::uint32_t>&
                                     new_high) {
    const std::uint32_t clean = type_code & ~0x20000000u;
    if (clean == 0) return type_code;
    const std::string name =
        library_name_for_type_high(program, (clean >> 16) & 0xFFFFu);
    if (name.empty()) return type_code;
    const auto found = new_high.find(name);
    if (found == new_high.end()) return type_code;
    return (type_code & 0x20000000u) | (found->second << 16) |
           (clean & 0xFFFFu);
}

common::Result<std::vector<writer::SupportLibraryDescriptor>>
prepare_declaration_libraries(ast::Program& decl) {
    std::unordered_set<std::string> used{"krnln"};
    for (const ast::Method& method : decl.methods) {
        collect_type_library(decl, method.ret_type, used);
        collect_var_range_libraries(decl, decl.vars, method.params, used);
    }
    for (const ast::TypeDecl& type : decl.types) {
        collect_var_range_libraries(decl, decl.vars, type.members, used);
    }
    for (const ast::DllDecl& dll : decl.dlls) {
        collect_type_library(decl, dll.ret_type, used);
        collect_var_range_libraries(decl, decl.vars, dll.params, used);
    }

    std::vector<std::string> ordered;
    ordered.reserve(decl.libraries.size() + decl.module_libraries.size() + 1);
    const auto push_if_used = [&used, &ordered](std::string name) {
        if (name.empty() || used.find(name) == used.end()) return;
        if (std::find(ordered.begin(), ordered.end(), name) != ordered.end()) {
            return;
        }
        ordered.push_back(std::move(name));
    };
    for (const ast::StringId id : decl.libraries) {
        push_if_used(std::string(ast::string_at(decl, id)));
    }
    for (const ast::StringId id : decl.module_libraries) {
        push_if_used(std::string(ast::string_at(decl, id)));
    }
    if (std::find(ordered.begin(), ordered.end(), "krnln") == ordered.end()) {
        ordered.insert(ordered.begin(), "krnln");
    }

    std::unordered_map<std::string, std::uint32_t> new_high;
    new_high.reserve(ordered.size() * 2 + 1);
    for (std::size_t i = 0; i < ordered.size(); ++i) {
        new_high.emplace(ordered[i], static_cast<std::uint32_t>(i + 1));
    }
    for (ast::Method& method : decl.methods) {
        method.ret_type = remap_type_library(decl, method.ret_type, new_high);
        if (method.params.count != 0 &&
            static_cast<std::uint64_t>(method.params.begin) +
                    method.params.count <=
                decl.vars.size()) {
            for (std::uint32_t i = 0; i < method.params.count; ++i) {
                ast::VarDecl& var = decl.vars[method.params.begin + i];
                var.type = remap_type_library(decl, var.type, new_high);
            }
        }
    }
    for (ast::TypeDecl& type : decl.types) {
        if (type.members.count != 0 &&
            static_cast<std::uint64_t>(type.members.begin) +
                    type.members.count <=
                decl.vars.size()) {
            for (std::uint32_t i = 0; i < type.members.count; ++i) {
                ast::VarDecl& var = decl.vars[type.members.begin + i];
                var.type = remap_type_library(decl, var.type, new_high);
            }
        }
    }
    for (ast::DllDecl& dll : decl.dlls) {
        dll.ret_type = remap_type_library(decl, dll.ret_type, new_high);
        if (dll.params.count != 0 &&
            static_cast<std::uint64_t>(dll.params.begin) + dll.params.count <=
                decl.vars.size()) {
            for (std::uint32_t i = 0; i < dll.params.count; ++i) {
                ast::VarDecl& var = decl.vars[dll.params.begin + i];
                var.type = remap_type_library(decl, var.type, new_high);
            }
        }
    }

    decl.libraries.clear();
    decl.libraries.reserve(ordered.size());
    for (const std::string& name : ordered) {
        decl.libraries.push_back(decl.arena.strings.intern(name));
    }
    // 声明 `.ec` 的库表是扁平的（0x300 只写共享库表，不区分模块私有库）。
    decl.module_libraries.clear();

    std::vector<writer::SupportLibraryDescriptor> descriptors;
    descriptors.reserve(ordered.size());
    for (const std::string& name : ordered) {
        if (name == "krnln") {
            descriptors.push_back(krnln_descriptor());
            continue;
        }
        auto loaded = libmeta::load_library(name);
        if (!loaded.ok()) {
            return common::Status::failure(
                "epk: 声明 .ec 需要支持库 \"" + name +
                "\" 的元数据（GUID/版本），加载失败: " +
                loaded.status().to_string());
        }
        const libmeta::LibraryInfo& info = *loaded.value();
        writer::SupportLibraryDescriptor descriptor;
        descriptor.short_name = name;
        descriptor.guid = info.guid;
        descriptor.major = std::to_string(info.major_version);
        descriptor.minor = std::to_string(info.minor_version);
        descriptor.display_name = info.name;
        descriptors.push_back(std::move(descriptor));
    }
    return descriptors;
}

writer::SupportLibraryDescriptor krnln_descriptor() {
    // 固定默认身份（非本机安装版本）；与 codegen 静态链接的默认 krnln
    // 描述共用 model::kDefaultKrnlnIdentity，避免两处常量漂移。
    const model::KrnlnLibraryIdentity& info = model::kDefaultKrnlnIdentity;
    writer::SupportLibraryDescriptor descriptor;
    descriptor.short_name = std::string(info.short_name);
    descriptor.guid = std::string(info.guid);
    descriptor.display_name = std::string(info.display_name);
    descriptor.major = std::to_string(info.major);
    descriptor.minor = std::to_string(info.minor);
    descriptor.command_count_limit = 0;
    descriptor.object_ref_limit = 0;
    descriptor.constant_ref_limit = 0;
    return descriptor;
}

std::vector<std::uint8_t> build_system_segment(
    const SourceSegment& source) {
    std::vector<std::uint8_t> data(60, 0);
    if (source.present && source.data.size() >= 28) {
        const std::size_t count = std::min<std::size_t>(60, source.data.size());
        std::memcpy(data.data(), source.data.data(), count);
    }
    put_u16(data, 0, 5);   // 系统版本 5.6
    put_u16(data, 2, 6);
    if (!source.present) {
        put_u32(data, 4, 1);   // language
        put_u32(data, 8, 1);   // inner type
    }
    put_u16(data, 12, 1);  // 工程版本 1.7
    put_u16(data, 14, 7);
    put_u32(data, 16, 3);  // ECL 声明 `.ec` 的 +0x10 恒 3
    // 程序类型：模块工程（1000）改写为 0；其余类型（console=1、窗口=0）
    // 按 ECL 实测原样保留。
    std::uint32_t program_type = 0;
    if (source.present && source.data.size() >= 28) {
        program_type = load_u32(source.data, 24);
        if (program_type == 1000u) program_type = 0;
    }
    put_u32(data, 24, program_type);
    return data;
}

// ECL 声明 `.ec` 的用户信息段：第 1 个长度串改写为输出模块名（`-p` 目标
// 基名），其余 9 个串（描述/作者等）与 48B 尾部原样复制。无源时写空串。
std::vector<std::uint8_t> build_user_segment(const SourceSegment& source,
                                             std::string_view module_name) {
    std::array<std::vector<std::uint8_t>, 10> strings;
    std::vector<std::uint8_t> tail(std::begin(kDefaultUserTail),
                                   std::end(kDefaultUserTail));
    if (source.present) {
        std::size_t position = 0;
        bool parsed = true;
        for (std::size_t i = 0; i < strings.size(); ++i) {
            if (position + 4 > source.data.size()) {
                parsed = false;
                break;
            }
            const std::uint32_t length = load_u32(source.data, position);
            position += 4;
            if (length > source.data.size() - position) {
                parsed = false;
                break;
            }
            strings[i].assign(source.data.begin() + position,
                              source.data.begin() + position + length);
            position += length;
        }
        if (parsed) {
            if (position < source.data.size()) {
                tail.assign(source.data.begin() + position,
                            source.data.end());
            } else {
                tail.clear();
            }
        } else {
            return source.data;
        }
    }
    strings[0] = gbk_bytes(module_name);

    std::vector<std::uint8_t> data;
    std::size_t capacity = tail.size();
    for (const std::vector<std::uint8_t>& text : strings) {
        capacity += 4 + text.size();
    }
    data.reserve(capacity);
    for (const std::vector<std::uint8_t>& text : strings) {
        const std::uint32_t length = static_cast<std::uint32_t>(text.size());
        for (int b = 0; b < 4; ++b) {
            data.push_back(
                static_cast<std::uint8_t>((length >> (8 * b)) & 0xFFu));
        }
        data.insert(data.end(), text.begin(), text.end());
    }
    data.insert(data.end(), tail.begin(), tail.end());
    return data;
}

std::vector<std::uint8_t> build_epkg_segment(
    std::string_view module_name, std::size_t method_count) {
    if (method_count == 0) return {};
    const std::vector<std::uint8_t> name = gbk_bytes(module_name);
    std::vector<std::uint8_t> data;
    data.reserve(method_count * (4 + name.size()));
    for (std::size_t i = 0; i < method_count; ++i) {
        const std::uint32_t length = static_cast<std::uint32_t>(name.size());
        for (int b = 0; b < 4; ++b) {
            data.push_back(
                static_cast<std::uint8_t>((length >> (8 * b)) & 0xFFu));
        }
        data.insert(data.end(), name.begin(), name.end());
    }
    return data;
}

void append_segment(std::vector<std::uint8_t>& out, std::uint32_t type_tag,
                    const std::array<std::uint8_t, 32>& name_field,
                    std::uint32_t ordinal, std::uint32_t flags,
                    std::span<const std::uint8_t> data) {
    std::array<std::uint8_t, kSegmentHeaderSize> header{};
    // 小端主机（Windows x86/x64）直接 memcpy 写多字节整数。
    const std::uint32_t magic = container::kSegmentMagic;
    std::memcpy(header.data() + 0, &magic, 4);
    std::memcpy(header.data() + 8, &type_tag, 4);
    std::memcpy(header.data() + kNameFieldOffset, name_field.data(),
                name_field.size());
    std::memcpy(header.data() + 44, &ordinal, 4);
    std::memcpy(header.data() + 48, &flags, 4);
    const std::uint32_t data_check = container::segment_checksum(data);
    std::memcpy(header.data() + 52, &data_check, 4);
    const std::uint32_t length = static_cast<std::uint32_t>(data.size());
    std::memcpy(header.data() + 56, &length, 4);
    const std::uint32_t header_check = container::segment_checksum(
        std::span<const std::uint8_t>(header.data() + 8,
                                      kSegmentHeaderSize - 8));
    std::memcpy(header.data() + 4, &header_check, 4);
    out.insert(out.end(), header.begin(), header.end());
    out.insert(out.end(), data.begin(), data.end());
}

const container::Container* parse_generated_container(
    std::vector<std::uint8_t>& bytes, container::Container& holder) {
    if (!holder.parse_buffer(std::move(bytes)).ok()) return nullptr;
    return &holder;
}

std::optional<std::span<const std::uint8_t>> find_segment(
    const container::Container& parsed, std::uint32_t type_tag) {
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag == type_tag) return parsed.data(i);
    }
    return std::nullopt;
}

// C24-7：源工程 0x0B 公开动作的筛选（只供 LinkPlan 的“公开类整类保活”
// 使用；C91-0(d) 起声明 `.ec` 不再写出 0x0B）。源容器有 0x0B 记录时只取
// action=1；无源容器/无公开动作时回退 attr&1 的 0x49 类程序集。
struct PublicAction {
    std::uint32_t tag = 0;
    std::uint32_t action = 0;
};

struct DeclarationPublicActions {
    std::vector<PublicAction> actions;
    std::array<std::uint8_t, 32> name_field{};
    std::uint32_t flags = 1;
};

DeclarationPublicActions collect_declaration_public_actions(
    const ast::Program& program,
    std::span<const std::uint8_t> source_container) {
    DeclarationPublicActions result;
    if (!source_container.empty()) {
        container::Container source_parsed;
        std::vector<std::uint8_t> owned(source_container.begin(),
                                        source_container.end());
        if (source_parsed.parse_buffer(std::move(owned)).ok()) {
            const model::ModuleInfo info =
                model::parse_module_info(source_parsed);
            for (const model::PublicAction& action : info.public_actions) {
                // N4-3：声明 `.ec` 对齐 ECL 模块编译，只导出 action=1
                // （action=2 是被引入模块的公开类再导出，ECL 不写；
                // mod29 92→15、edge 18 保持）。`-p` 边车不是参考。
                if (!model::public_action_is_export(action.action)) continue;
                result.actions.push_back({action.tag, action.action});
            }
            for (std::size_t i = 0; i < source_parsed.segment_count(); ++i) {
                const container::SegmentHeader& header =
                    source_parsed.segments()[i];
                if (header.type_tag != model::kPublicActionSegmentTag) continue;
                std::memcpy(result.name_field.data(),
                            header.raw_header.data() + kNameFieldOffset,
                            result.name_field.size());
                result.flags = header.flags;
                break;
            }
        }
    }
    if (result.actions.empty()) {
        for (const ast::Assembly& assembly : program.assemblies) {
            if (!model::class_attr_is_public(assembly.attr)) continue;
            if (!model::is_class_assembly(assembly.tag)) continue;
            result.actions.push_back({assembly.tag, 1});
        }
    }
    return result;
}

}  // namespace

// C24-7：声明 `.ec` 会公开的类 TAG 集合（b24-epk-prune §3.2）。按
// collect_declaration_public_actions 同口径筛选，只保留真实的 0x49 类
// 程序集；模块导入合成的内部 stub 类（Assembly::internal_stub）不是公开类。
std::unordered_set<std::uint32_t> exported_class_tags(
    const ast::Program& program,
    std::span<const std::uint8_t> source_container) {
    std::unordered_set<std::uint32_t> class_tags;
    for (const ast::Assembly& assembly : program.assemblies) {
        if (!model::is_class_assembly(assembly.tag)) continue;
        if (assembly.internal_stub) continue;
        class_tags.insert(assembly.tag);
    }
    std::unordered_set<std::uint32_t> result;
    if (class_tags.empty()) return result;
    const DeclarationPublicActions actions =
        collect_declaration_public_actions(program, source_container);
    result.reserve(actions.actions.size());
    for (const PublicAction& action : actions.actions) {
        if (class_tags.find(action.tag) != class_tags.end()) {
            result.insert(action.tag);
        }
    }
    return result;
}

common::Result<std::vector<std::uint8_t>> emit_declaration_ec(
    ast::Program& program, std::string_view module_name,
    std::span<const std::uint8_t> source_container,
    const std::vector<std::uint32_t>* imported_method_tags,
    const std::vector<std::uint32_t>& reexport_const_tags,
    const std::vector<std::uint32_t>& reexport_const_flags) {
    if (module_name.empty()) {
        return common::Status::failure("epk: 声明模块名为空");
    }
    // ECL 10150 同语义：公开输出签名含 0x49 类/窗口类型时拒绝生成声明。
    if (auto status =
            check_public_class_signatures(program, imported_method_tags);
        !status.ok()) {
        return status;
    }
    const auto source_segments = index_source_segments(source_container);

    ast::Program decl = build_declaration_program(
        program, module_name, imported_method_tags, reexport_const_tags,
        reexport_const_flags);

    // C91-0(d)：ECL `-p` 声明 `.ec` **不写** 0x0B 公开动作
    // （b90-epk-class-return §2.2/§9：同一 `modmethod.e`，ECL 声明 1,223B
    // public_actions=0，ecxx 1,329B public_actions=1）。声明本身不导出
    // 0x49 类程序集（`-p` 对类签名直接 10150），源 0x0B 在声明里只会成为
    // 悬空公开类；ECL 普通模块编译才写 0x0B（eclmod/modcls.ec=1）。
    // 源 0x0B 仍由 exported_class_tags 用于 LinkPlan 公开类整类保活，只
    // 影响 `.ec` 声明字节，不改变 EPK 本体可达性。
    const std::vector<PublicAction> public_actions;
    const std::array<std::uint8_t, 32> public_action_name_field{};
    const std::uint32_t public_action_flags = 0;
    auto libraries = prepare_declaration_libraries(decl);
    if (!libraries.ok()) {
        return common::Status::failure(libraries.status().to_string());
    }
    std::vector<codec::MethodCodeBytes> sections(decl.methods.size());
    for (codec::MethodCodeBytes& section : sections) {
        section.seg5.assign(std::begin(kMethodStub), std::end(kMethodStub));
    }

    const SourceSegment kEmptySource;
    // -fno-exceptions（R13-5/P1）：find 后直取，不再用 count+at 双查。
    const auto system_it = source_segments.find(kSystemTag);
    const SourceSegment& source_system =
        system_it != source_segments.end() ? system_it->second : kEmptySource;
    std::uint32_t head0 = 0;
    const auto program_it = source_segments.find(kProgramTag);
    if (program_it != source_segments.end()) {
        const SourceSegment& source_program = program_it->second;
        if (source_program.data.size() >= 4) {
            head0 = load_u32(source_program.data, 0);
        }
    }

    writer::FromTxtMeta meta;
    meta.program_type = 0;
    meta.language = 1;
    meta.inner_type = 1;
    meta.system_major = 5;
    meta.system_minor = 6;
    meta.project_major = 1;
    meta.project_minor = 7;
    meta.name = std::string(module_name);
    // ECL 实测：声明 `.ec` 的 0x300[0] = 源 head0 + 1
    // （0→1、0x10001→0x10002、0x10005→0x10006）。
    meta.program_head0 = head0 + 1u;
    meta.support_libraries = libraries.take();

    writer::ContainerWriteRequest request;
    request.program = &decl;
    request.from_txt = &meta;
    request.method_sections = sections;

    auto generated = writer::write_container(request);
    if (!generated.ok()) {
        return common::Status::failure(
            "epk: 声明 .ec 生成失败: " + generated.status().to_string());
    }
    container::Container generated_container;
    if (parse_generated_container(generated.value(), generated_container) ==
        nullptr) {
        return common::Status::failure("epk: 声明 .ec 中间容器解析失败");
    }

    const auto generated_resource = find_segment(generated_container, kResourceTag);
    const auto generated_program = find_segment(generated_container, kProgramTag);
    const auto generated_init = find_segment(generated_container, kInitModuleTag);
    if (!generated_resource.has_value() || !generated_program.has_value()) {
        return common::Status::failure("epk: 声明 .ec 缺少资源/程序段");
    }

    struct OutSegment {
        std::uint32_t type_tag = 0;
        std::array<std::uint8_t, 32> name_field{};
        std::uint32_t flags = 0;
        std::vector<std::uint8_t> data;
    };
    std::vector<OutSegment> segments;
    segments.reserve(9);

    const auto add = [&](std::uint32_t type_tag, std::string_view default_name,
                         std::uint32_t default_flags,
                         std::vector<std::uint8_t> data) {
        OutSegment segment;
        segment.type_tag = type_tag;
        segment.flags = default_flags;
        const auto found = source_segments.find(type_tag);
        if (found != source_segments.end()) {
            segment.name_field = found->second.name_field;
            segment.flags = found->second.flags;
        } else {
            segment.name_field = encode_name_field(default_name, type_tag);
        }
        segment.data = std::move(data);
        segments.push_back(std::move(segment));
    };

    const auto user_it = source_segments.find(kUserTag);
    const SourceSegment& source_user =
        user_it != source_segments.end() ? user_it->second : kEmptySource;
    add(kSystemTag, "系统信息段", 0, build_system_segment(source_system));
    add(kUserTag, "用户信息段", 1,
        build_user_segment(source_user, module_name));
    add(kResourceTag, "程序资源段", 0,
        std::vector<std::uint8_t>(generated_resource->begin(),
                                  generated_resource->end()));
    add(kProgramTag, "程序段", 0,
        std::vector<std::uint8_t>(generated_program->begin(),
                                  generated_program->end()));

    std::vector<std::uint8_t> epkg =
        build_epkg_segment(module_name, decl.methods.size());
    if (!epkg.empty()) {
        add(kEpkgTag, "易包信息段1", 1, std::move(epkg));
    }

    std::vector<std::uint8_t> init(6, 0);
    if (generated_init.has_value()) {
        init.assign(generated_init->begin(), generated_init->end());
    }
    add(kInitModuleTag, "初始模块段", 0, std::move(init));
    if (!public_actions.empty()) {
        OutSegment segment;
        segment.type_tag = kPublicActionTag;
        segment.flags = public_action_flags;
        if (public_action_name_field[0] != 0) {
            segment.name_field = public_action_name_field;
        } else {
            segment.name_field =
                encode_name_field("辅助信息段2", kPublicActionTag);
        }
        segment.data.reserve(public_actions.size() * 8);
        for (const PublicAction& action : public_actions) {
            for (int b = 0; b < 4; ++b) {
                segment.data.push_back(static_cast<std::uint8_t>(
                    (action.tag >> (8 * b)) & 0xFFu));
            }
            for (int b = 0; b < 4; ++b) {
                segment.data.push_back(static_cast<std::uint8_t>(
                    (action.action >> (8 * b)) & 0xFFu));
            }
        }
        segments.push_back(std::move(segment));
    }
    add(kEmptyTag, "", 0, {});

    std::size_t total = container::kFileSignatureSize;
    for (const OutSegment& segment : segments) {
        total += kSegmentHeaderSize + segment.data.size();
    }
    std::vector<std::uint8_t> out;
    out.reserve(total);
    out.insert(out.end(), container::kFileSignature,
               container::kFileSignature + container::kFileSignatureSize);
    std::uint32_t ordinal = 1;
    for (const OutSegment& segment : segments) {
        append_segment(out, segment.type_tag, segment.name_field, ordinal++,
                       segment.flags, segment.data);
    }
    return out;
}

}  // namespace ecxx::writer
