#include "writer/program_writer.h"

#include "common/bytes.h"
#include "common/encoding.h"
#include "model/module_public.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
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

Status fail(std::string message) { return Status::failure(std::move(message)); }

bool range_ok(ast::Range range, std::size_t total) {
    return range.begin <= total && range.count <= total - range.begin;
}

Status encode_gbk(std::string_view text, std::string& out, const char* what) {
    auto encoded = common::utf8_to_gbk(text);
    if (!encoded.ok()) {
        return fail(std::string(what) + ": " + encoded.status().message());
    }
    out = encoded.take();
    return {};
}

void write_lenstr(ByteWriter& out, std::string_view gbk) {
    out.write_u32(static_cast<std::uint32_t>(gbk.size()));
    out.write_bytes(gbk.data(), gbk.size());
}

void write_nulstr(ByteWriter& out, std::string_view gbk) {
    if (!gbk.empty()) out.write_bytes(gbk.data(), gbk.size());
    out.write_u8(0);
}

Status write_count(ByteWriter& out, std::uint64_t bytes, const char* what) {
    if (bytes > 0xFFFFFFFFull) {
        return fail(std::string(what) + ": 字段超过 u32");
    }
    out.write_u32(static_cast<std::uint32_t>(bytes));
    return {};
}

std::uint32_t load_u32(std::span<const std::uint8_t> bytes, std::size_t offset) {
    std::uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
        value |= static_cast<std::uint32_t>(bytes[offset + static_cast<std::size_t>(i)])
                 << (8 * i);
    }
    return value;
}

// 表后保留 u32（IDE 运行期指针样式）。越界时写 0，FromTxt 也写 0。
std::vector<std::uint32_t> read_reserved(std::span<const std::uint8_t> bytes,
                                         std::size_t position,
                                         std::size_t count) {
    std::vector<std::uint32_t> values(count, 0);
    if (count == 0 || bytes.empty()) return values;
    if (position > bytes.size() ||
        count > (bytes.size() - position) / 4) {
        return values;
    }
    for (std::size_t i = 0; i < count; ++i) {
        values[i] = load_u32(bytes, position + i * 4);
    }
    return values;
}

// `.ec` 模块编译的变量名称/备注清空策略。ECL 规则（298 个真实 `.ec`
// 零例外）：私有作用域清空 name+remark；公开作用域保留 name、remark 按
// 原值。局部变量无公开概念，name+remark 恒空。
struct VarNamePolicy {
    bool active = false;            // 关闭时原样写回（`.e`/严格回环）
    bool always_clear = false;      // 局部变量：恒清 name+remark
    bool scope_public = false;      // 程序集成员/类型成员：所属作用域公开
    std::uint16_t public_flag = 0;  // 全局变量：按记录 flags 判定（0x100）
    // R20/A4：写出前清除的 `.e` 专用位。`.ec` 全局写 0x200 掩码（依赖模块
    // 全局在 `.ec` 中为私有，ECL 303 个 `.ec` 零 0x200）；`.e` 严格回写为 0。
    std::uint16_t flags_clear = 0;
};

// 变量表：[u32 n][u32 size][TAG×n][recordStart×n][记录区]。
// 记录：[u32 step][u32 type][u16 flags][u8 dims][u32 dimlen×dims]
//       [名 NUL][备注 NUL][extra]。
Status write_variable_table(ByteWriter& out, const ast::Program& program,
                            ast::Range range, const char* what,
                            const VarNamePolicy& policy = {}) {
    if (!range_ok(range, program.vars.size())) {
        return fail(std::string(what) + ": 变量区间越界");
    }
    if (range.count == 0) {
        out.write_u32(0);
        out.write_u32(0);
        return {};
    }

    struct Encoded {
        const ast::VarDecl* decl = nullptr;
        std::string name;
        std::string remark;
        std::uint32_t step = 0;
    };
    std::vector<Encoded> records;
    records.reserve(range.count);
    std::uint64_t record_bytes = 0;
    for (std::uint32_t i = 0; i < range.count; ++i) {
        const ast::VarDecl& decl = program.vars[range.begin + i];
        if (!range_ok(decl.dim_lens, program.arena.dim_lens.size())) {
            return fail(std::string(what) + ": 维长区间越界");
        }
        if (decl.dim_lens.count != decl.dims) {
            return fail(std::string(what) + ": 维数与维长数量不一致");
        }
        if (!range_ok(decl.extra_bytes, program.arena.blobs.size())) {
            return fail(std::string(what) + ": 扩展字节区间越界");
        }
        if (decl.flags > 0xFFFFu) {
            return fail(std::string(what) + ": 标志超过 u16");
        }

        Encoded record;
        record.decl = &decl;
        bool clear = false;
        if (policy.active) {
            if (policy.always_clear) {
                clear = true;
            } else if (policy.public_flag != 0) {
                clear = (decl.flags & policy.public_flag) == 0;
            } else {
                clear = !policy.scope_public;
            }
        }
        if (clear) {
            record.name.clear();
            record.remark.clear();
        } else {
            if (auto status = encode_gbk(ast::string_at(program, decl.name),
                                         record.name, "变量名");
                !status.ok()) {
                return status;
            }
            if (auto status = encode_gbk(ast::string_at(program, decl.remark),
                                         record.remark, "变量备注");
                !status.ok()) {
                return status;
            }
        }
        const std::uint64_t step = 4ull + 2ull + 1ull +
                                   4ull * static_cast<std::uint64_t>(decl.dims) +
                                   record.name.size() + 1ull +
                                   record.remark.size() + 1ull +
                                   decl.extra_bytes.count;
        if (step > 0xFFFFFFFFull) {
            return fail(std::string(what) + ": 记录步长超过 u32");
        }
        record.step = static_cast<std::uint32_t>(step);
        record_bytes += 4ull + step;
        records.push_back(std::move(record));
    }

    const std::uint64_t size = 8ull * range.count + record_bytes;
    out.write_u32(range.count);
    if (auto status = write_count(out, size, what); !status.ok()) {
        return status;
    }
    for (const Encoded& record : records) {
        out.write_u32(record.decl->tag);
    }
    std::uint32_t start = 0;
    for (const Encoded& record : records) {
        out.write_u32(start);
        start += 4u + record.step;
    }
    for (const Encoded& record : records) {
        const ast::VarDecl& decl = *record.decl;
        out.write_u32(record.step);
        out.write_u32(decl.type);
        const std::uint16_t flags = static_cast<std::uint16_t>(
            static_cast<std::uint16_t>(decl.flags) &
            static_cast<std::uint16_t>(~policy.flags_clear));
        out.write_u16(flags);
        out.write_u8(decl.dims);
        for (std::uint32_t d = 0; d < decl.dims; ++d) {
            out.write_u32(program.arena.dim_lens[decl.dim_lens.begin + d]);
        }
        write_nulstr(out, record.name);
        write_nulstr(out, record.remark);
        if (decl.extra_bytes.count != 0) {
            out.write_bytes(program.arena.blobs.data() + decl.extra_bytes.begin,
                            decl.extra_bytes.count);
        }
    }
    return {};
}

// 公共程序集：优先用调用方传入的 0x0B action==1 TAG 集合（edge.e 等
// attr 全 0 的工程只能靠 0x0B 判定）；集合为空时回退 AST 公开类规则
//（attr&1 且 0x49 空间）。
bool assembly_is_public(const ProgramWriteRequest& request,
                        const ast::Assembly& assembly) {
    if (!request.public_assembly_tags.empty()) {
        return std::find(request.public_assembly_tags.begin(),
                         request.public_assembly_tags.end(),
                         assembly.tag) != request.public_assembly_tags.end();
    }
    // 类公开位口径见 model/module_public.h（attr&1 且 0x49 空间）。
    return model::class_attr_is_public(assembly.attr) &&
           model::is_class_assembly(assembly.tag);
}

struct ProgramIndex {
    std::unordered_map<std::uint32_t, std::size_t> assemblies;
    std::unordered_map<std::uint32_t, std::size_t> methods;
    std::unordered_map<std::uint32_t, std::size_t> types;
    std::unordered_map<std::uint32_t, std::size_t> dlls;
};

ProgramIndex index_program(const ast::Program& program) {
    ProgramIndex index;
    index.assemblies.reserve(program.assemblies.size() * 2 + 1);
    index.methods.reserve(program.methods.size() * 2 + 1);
    index.types.reserve(program.types.size() * 2 + 1);
    index.dlls.reserve(program.dlls.size() * 2 + 1);
    for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
        index.assemblies.emplace(program.assemblies[i].tag, i);
    }
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        index.methods.emplace(program.methods[i].tag, i);
    }
    for (std::size_t i = 0; i < program.types.size(); ++i) {
        index.types.emplace(program.types[i].tag, i);
    }
    for (std::size_t i = 0; i < program.dlls.size(); ++i) {
        index.dlls.emplace(program.dlls[i].tag, i);
    }
    return index;
}

// `.ec` 模块编译的支持库尾 tail[1]：ECL 用它记录**模块初始化方法**
// `_启动子程序` 的 TAG（消费者启动时按该 TAG 调用模块初始化）。实测：
//   - ec.e / A3.ec：tail1 = `_启动子程序` 方法 TAG；
//   - mod29 IDE `.ec`：tail1 = 0x04227B88 = 源 `.e` 的 `_启动子程序`；
//   - minmod（无 `_启动子程序`）：ECL 不写 tail1；若误写首个方法 TAG，
//     ECL 消费者把它当初始化调用 → 0xC0000005（emit.ecl_consumer）。
// 规则：源值非零保留（真实 `.ec` 输入）；否则取 AST 原名
// `_启动子程序` 的方法 TAG；找不到写 0。非 `module_ec` 路径保持旧行为。
std::uint32_t module_library_tail1(const ProgramWriteRequest& request,
                                   std::uint32_t original_value) {
    if (!request.module_ec) return original_value;
    if (original_value != 0) return original_value;
    const ast::Program& program = *request.program;
    for (const ast::Method& method : program.methods) {
        if (ast::string_at(program, method.name) == "_启动子程序") {
            return method.tag;
        }
    }
    return 0;
}

// 支持库名串原文优先（FromE）；否则按 \r 五段重编或只写短名（FromTxt）。
Status write_support_libraries(ByteWriter& out,
                               const ProgramWriteRequest& request) {
    const ast::Program& program = *request.program;
    const model::ProgramSegment* original = request.original;
    const bool from_txt_meta =
        original == nullptr &&
        (request.from_txt || !request.support_libraries.empty());
    // C26-3 S1/S2：`.ec` 模块编译整表覆盖（行数可少于原始表）。
    const bool table_override = request.module_ec_libraries_override;
    const std::size_t count =
        table_override    ? request.module_ec_libraries.size()
        : original != nullptr ? original->support_libs.size()
        : from_txt_meta   ? request.support_libraries.size()
                          : program.libraries.size();
    const std::uint64_t marker4 = 4ull * count;
    const std::uint64_t marker2 = 2ull * count;
    if (marker4 > 0xFFFFFFFFull || count > 0xFFFFu) {
        return fail("支持库数超界");
    }

    out.write_u32(original != nullptr ? original->head0 : request.head0);
    out.write_u32(model::kProgramSegmentMagic);

    // C25-5：`.ec` 模块编译按 AST 重算的三上限覆盖对应行；其余字段与行数
    // 保持原样（R5 库表重写不在本任务）。
    const bool override_limits = request.module_ec &&
                                 !request.module_ec_limits.empty();

    out.write_u32(static_cast<std::uint32_t>(marker4));
    for (std::size_t i = 0; i < count; ++i) {
        out.write_u32(
            table_override
                ? request.module_ec_libraries[i].command_count_limit
            : override_limits && i < request.module_ec_limits.size()
                ? request.module_ec_limits[i].command
            : (original != nullptr
                   ? original->support_libs[i].command_count_limit
                   : (from_txt_meta
                          ? request.support_libraries[i].command_count_limit
                          : 0)));
    }

    out.write_u32(static_cast<std::uint32_t>(marker2));
    for (std::size_t i = 0; i < count; ++i) {
        out.write_u16(
            table_override
                ? request.module_ec_libraries[i].object_ref_limit
            : override_limits && i < request.module_ec_limits.size()
                ? request.module_ec_limits[i].object
            : (original != nullptr
                   ? original->support_libs[i].object_ref_limit
                   : (from_txt_meta
                          ? request.support_libraries[i].object_ref_limit
                          : 0)));
    }

    out.write_u32(static_cast<std::uint32_t>(marker2));
    for (std::size_t i = 0; i < count; ++i) {
        out.write_u16(
            table_override
                ? request.module_ec_libraries[i].constant_ref_limit
            : override_limits && i < request.module_ec_limits.size()
                ? request.module_ec_limits[i].constant
            : (original != nullptr
                   ? original->support_libs[i].constant_ref_limit
                   : (from_txt_meta
                          ? request.support_libraries[i].constant_ref_limit
                          : 0)));
    }

    out.write_u16(static_cast<std::uint16_t>(count));

    for (std::size_t i = 0; i < count; ++i) {
        if (table_override) {
            // C26-3 S1：元数据已由调用方刷新为本机库；这里统一重编码五段，
            // 不再走原始字节分支（否则旧版本/旧显示名会回写）。
            const SupportLibraryDescriptor& library =
                request.module_ec_libraries[i];
            std::string whole = library.short_name;
            whole += '\r';
            whole += library.guid;
            whole += '\r';
            whole += library.major;
            whole += '\r';
            whole += library.minor;
            whole += '\r';
            whole += library.display_name;
            std::string gbk;
            if (auto status = encode_gbk(whole, gbk, "支持库名串");
                !status.ok()) {
                return status;
            }
            write_lenstr(out, gbk);
            continue;
        }
        if (from_txt_meta) {
            const SupportLibraryDescriptor& library =
                request.support_libraries[i];
            std::string whole = library.short_name;
            whole += '\r';
            whole += library.guid;
            whole += '\r';
            whole += library.major;
            whole += '\r';
            whole += library.minor;
            whole += '\r';
            whole += library.display_name;
            std::string gbk;
            if (auto status = encode_gbk(whole, gbk, "支持库名串");
                !status.ok()) {
                return status;
            }
            write_lenstr(out, gbk);
            continue;
        }
        if (original == nullptr) {
            std::string gbk;
            if (auto status = encode_gbk(
                    ast::string_at(program, program.libraries[i]), gbk,
                    "支持库短名");
                !status.ok()) {
                return status;
            }
            write_lenstr(out, gbk);
            continue;
        }
        const model::SupportLib& library = original->support_libs[i];
        const std::span<const std::uint8_t> bytes = request.original_bytes;
        const bool raw_ok =
            library.raw_size >= 4 && library.raw_offset <= bytes.size() &&
            library.raw_size <= bytes.size() - library.raw_offset;
        if (raw_ok) {
            out.write_bytes(bytes.data() + library.raw_offset,
                            library.raw_size);
            continue;
        }
        std::string whole = library.short_name;
        whole += '\r';
        whole += library.guid;
        whole += '\r';
        whole += library.major;
        whole += '\r';
        whole += library.minor;
        whole += '\r';
        whole += library.display_name;
        std::string gbk;
        if (auto status = encode_gbk(whole, gbk, "支持库名串"); !status.ok()) {
            return status;
        }
        write_lenstr(out, gbk);
    }

    if (original != nullptr) {
        out.write_u32(original->library_tail[0]);
        out.write_u32(module_library_tail1(request, original->library_tail[1]));
        out.write_u32(static_cast<std::uint32_t>(original->icon.size()));
        if (!original->icon.empty()) {
            out.write_bytes(original->icon.data(), original->icon.size());
        }
        out.write_u32(static_cast<std::uint32_t>(original->extension.size()));
        if (!original->extension.empty()) {
            out.write_bytes(original->extension.data(),
                            original->extension.size());
        }
    } else {
        // 严格回环（S2）：库名串后的 2×u32 与 extension 区原样写回；
        // 非严格 FromTxt 字段为空/0，输出与旧行为一致。
        out.write_u32(request.library_tail[0]);
        out.write_u32(
            module_library_tail1(request, request.library_tail[1]));
        // 图标：`[u32 iconLen][icon]`。
        out.write_u32(static_cast<std::uint32_t>(request.icon.size()));
        if (!request.icon.empty()) {
            out.write_bytes(request.icon.data(), request.icon.size());
        }
        out.write_u32(static_cast<std::uint32_t>(request.extension.size()));
        if (!request.extension.empty()) {
            out.write_bytes(request.extension.data(), request.extension.size());
        }
    }
    return {};
}

Status write_assemblies(ByteWriter& out, const ProgramWriteRequest& request,
                        const ProgramIndex& index) {
    const ast::Program& program = *request.program;
    const model::ProgramSegment* original = request.original;
    const ProgramTableFidelity* fidelity =
        request.tables != nullptr ? &request.tables->assemblies : nullptr;
    const bool fixed_order = fidelity != nullptr && !fidelity->empty();
    const std::size_t count =
        fixed_order
            ? fidelity->tags.size()
            : (original != nullptr ? original->assemblies.size()
                                   : program.assemblies.size());
    if (original != nullptr && program.assemblies.size() != count) {
        return fail("程序集数与原始程序段不一致");
    }
    if (fixed_order && program.assemblies.size() != count) {
        return fail("严格回环：程序集数与 tagmap 记录不一致");
    }
    if (auto status = write_count(out, 8ull * count, "程序集表字节数");
        !status.ok()) {
        return status;
    }

    if (fixed_order) {
        for (const std::uint32_t tag : fidelity->tags) out.write_u32(tag);
    } else if (original != nullptr) {
        for (const model::Assembly& assembly : original->assemblies) {
            out.write_u32(assembly.tag);
        }
    } else {
        for (const ast::Assembly& assembly : program.assemblies) {
            out.write_u32(assembly.tag);
        }
    }

    std::vector<std::uint32_t> reserved;
    if (fixed_order) {
        // 严格回环：第二列原样写回（记录长度在下方逐条校验）。
        if (!fidelity->offsets.empty() &&
            fidelity->offsets.size() != count) {
            return fail("严格回环：程序集第二列数量与 TAG 数不一致");
        }
        reserved.assign(count, 0);
        for (std::size_t i = 0; i < count && i < fidelity->offsets.size();
             ++i) {
            reserved[i] = fidelity->offsets[i];
        }
    } else if (original != nullptr && count != 0) {
        const std::size_t first = original->assemblies.front().raw_offset;
        const std::size_t position =
            first >= 4 * count ? first - 4 * count : first;
        reserved = read_reserved(request.original_bytes, position, count);
    } else {
        reserved.assign(count, 0);
    }
    for (const std::uint32_t value : reserved) out.write_u32(value);

    for (std::size_t i = 0; i < count; ++i) {
        const ast::Assembly* assembly = nullptr;
        const std::uint32_t tag =
            fixed_order ? fidelity->tags[i]
            : original != nullptr ? original->assemblies[i].tag
                                  : program.assemblies[i].tag;
        const auto found = index.assemblies.find(tag);
        if (found == index.assemblies.end()) {
            return fail("程序集 TAG 在 AST 中不存在: " +
                        std::to_string(tag));
        }
        assembly = &program.assemblies[found->second];
        const std::size_t record_start = out.size();

        out.write_u32(assembly->attr);
        out.write_u32(assembly->base);
        const std::string original_name(ast::string_at(program, assembly->name));
        std::string name;
        std::string remark;
        if (auto status =
                encode_gbk(original_name, name, "程序集名");
            !status.ok()) {
            return status;
        }
        if (auto status =
                encode_gbk(ast::string_at(program, assembly->remark), remark,
                           "程序集备注");
            !status.ok()) {
            return status;
        }
        // `.ec`：公共程序集原样；其余 name 清空、显示名迁移到备注
        // `_-@M<原名>`（ECL 模块编译规则）。
        if (request.module_ec && !assembly_is_public(request, *assembly)) {
            name.clear();
            std::string hidden = "_-@M<";
            hidden += original_name;
            hidden += '>';
            if (auto status = encode_gbk(hidden, remark, "程序集备注");
                !status.ok()) {
                return status;
            }
        }
        write_lenstr(out, name);
        const std::size_t after_name = out.size();
        write_lenstr(out, remark);
        const std::size_t after_remark = out.size();

        if (fixed_order) {
            // 严格回环：程序集记录内的方法 TAG 表按原顺序写回。
            if (fidelity->child_tags.size() != count) {
                return fail(
                    "严格回环：程序集方法 TAG 表顺序缺失，无法原样写回");
            }
            const std::vector<std::uint32_t>& method_tags =
                fidelity->child_tags[i];
            for (const std::uint32_t method_tag : method_tags) {
                if (index.methods.find(method_tag) == index.methods.end()) {
                    return fail("严格回环：程序集方法 TAG 在 AST 中不存在: " +
                                std::to_string(method_tag));
                }
            }
            if (auto status = write_count(out, 4ull * method_tags.size(),
                                          "程序集方法表字节数");
                !status.ok()) {
                return status;
            }
            for (const std::uint32_t method_tag : method_tags) {
                out.write_u32(method_tag);
            }
        } else if (original != nullptr) {
            const std::vector<std::uint32_t>& method_tags =
                original->assemblies[i].method_tags;
            if (auto status = write_count(out, 4ull * method_tags.size(),
                                          "程序集方法表字节数");
                !status.ok()) {
                return status;
            }
            for (const std::uint32_t method_tag : method_tags) {
                out.write_u32(method_tag);
            }
        } else {
            if (!range_ok(assembly->methods, program.methods.size())) {
                return fail("程序集方法区间越界");
            }
            if (auto status = write_count(
                    out, 4ull * assembly->methods.count,
                    "程序集方法表字节数");
                !status.ok()) {
                return status;
            }
            for (std::uint32_t m = 0; m < assembly->methods.count; ++m) {
                out.write_u32(
                    program.methods[assembly->methods.begin + m].tag);
            }
        }

        const std::size_t after_methods = out.size();
        // `.ec`：程序集成员继承程序集公开性（公开保留 name/remark，
        // 私有全清）。例外（2026-11-28 用户规则）：类程序集（0x49）的
        // 数据成员一律不导出——类成员没有 `公开` 语义，外部只能经公开
        // 方法访问；name/remark 清空，公开位（0x2）一并清除。类方法仍按
        // method.attr&8 的正常公开规则导出。
        const bool class_assembly = model::is_class_assembly(assembly->tag);
        VarNamePolicy member_policy;
        member_policy.active = request.module_ec;
        member_policy.scope_public =
            assembly_is_public(request, *assembly) && !class_assembly;
        if (request.module_ec && class_assembly) {
            member_policy.flags_clear = 2u;
        }
        if (auto status = write_variable_table(out, program,
                                               assembly->members,
                                               "程序集成员变量表",
                                               member_policy);
            !status.ok()) {
            return status;
        }
        if (fixed_order && i < fidelity->lengths.size()) {
            const std::size_t length = out.size() - record_start;
            if (length != fidelity->lengths[i]) {
                return fail("严格回环：程序集记录布局已变化（TAG " +
                            std::to_string(tag) + " 原长度 " +
                            std::to_string(fidelity->lengths[i]) +
                            "，现长度 " + std::to_string(length) +
                            "；name=" +
                            std::to_string(after_name - record_start) +
                            " remark=" +
                            std::to_string(after_remark - after_name) +
                            " methods=" +
                            std::to_string(after_methods - after_remark) +
                            " members=" +
                            std::to_string(length - (after_methods - record_start)) +
                            "），无法原样写回第二列");
            }
        }
    }
    return {};
}

Status write_methods(ByteWriter& out, const ProgramWriteRequest& request,
                     const ProgramIndex& index) {
    const ast::Program& program = *request.program;
    const model::ProgramSegment* original = request.original;
    const ProgramTableFidelity* fidelity =
        request.tables != nullptr ? &request.tables->methods : nullptr;
    const bool fixed_order = fidelity != nullptr && !fidelity->empty();
    const std::size_t count =
        fixed_order
            ? fidelity->tags.size()
            : (original != nullptr ? original->methods.size()
                                   : program.methods.size());
    if (original != nullptr && program.methods.size() != count) {
        return fail("方法数与原始程序段不一致");
    }
    if (fixed_order && program.methods.size() != count) {
        return fail("严格回环：方法数与 tagmap 记录不一致");
    }
    if (!request.method_sections.empty() &&
        request.method_sections.size() != program.methods.size()) {
        return fail("传入的六段数量与 AST 方法数不一致");
    }
    if (auto status = write_count(out, 8ull * count, "方法表字节数");
        !status.ok()) {
        return status;
    }

    if (fixed_order) {
        for (const std::uint32_t tag : fidelity->tags) out.write_u32(tag);
    } else if (original != nullptr) {
        for (const model::Method& method : original->methods) {
            out.write_u32(method.tag);
        }
    } else {
        for (const ast::Method& method : program.methods) {
            out.write_u32(method.tag);
        }
    }

    std::vector<std::uint32_t> reserved;
    if (fixed_order) {
        if (!fidelity->offsets.empty() &&
            fidelity->offsets.size() != count) {
            return fail("严格回环：方法第二列数量与 TAG 数不一致");
        }
        reserved.assign(count, 0);
        for (std::size_t i = 0; i < count && i < fidelity->offsets.size();
             ++i) {
            reserved[i] = fidelity->offsets[i];
        }
    } else if (original != nullptr && count != 0) {
        const std::size_t first = original->methods.front().raw_offset;
        const std::size_t position =
            first >= 4 * count ? first - 4 * count : first;
        reserved = read_reserved(request.original_bytes, position, count);
    } else {
        reserved.assign(count, 0);
    }
    for (const std::uint32_t value : reserved) out.write_u32(value);

    for (std::size_t i = 0; i < count; ++i) {
        const std::uint32_t tag =
            fixed_order ? fidelity->tags[i]
            : original != nullptr ? original->methods[i].tag
                                  : program.methods[i].tag;
        const auto found = index.methods.find(tag);
        if (found == index.methods.end()) {
            return fail("方法 TAG 在 AST 中不存在: " + std::to_string(tag));
        }
        const std::size_t ast_index = found->second;
        const ast::Method& method = program.methods[ast_index];
        const std::size_t record_start = out.size();

        out.write_u32(method.owner);
        out.write_u32(method.attr);
        out.write_u32(method.ret_type);
        const std::string original_name(ast::string_at(program, method.name));
        std::string name;
        std::string remark;
        if (auto status = encode_gbk(original_name, name, "方法名");
            !status.ok()) {
            return status;
        }
        if (auto status = encode_gbk(ast::string_at(program, method.remark),
                                     remark, "方法备注");
            !status.ok()) {
            return status;
        }
        // `.ec`：公开方法（attr&8）原样保留 name+remark；类程序集（0x49）
        // 私有方法保留 name、remark 清空；普通程序集私有方法 name 清空、
        // 原名迁移到备注 `_-@S<原名>`（ECL 模块编译规则）。
        if (request.module_ec && !model::method_is_public(method.attr)) {
            if ((method.owner >> 24) == 0x49u) {
                remark.clear();
            } else {
                name.clear();
                std::string hidden = "_-@S<";
                hidden += original_name;
                hidden += '>';
                if (auto status = encode_gbk(hidden, remark, "方法备注");
                    !status.ok()) {
                    return status;
                }
            }
        }
        write_lenstr(out, name);
        write_lenstr(out, remark);

        // `.ec`：局部变量无公开概念，name+remark 恒清。
        VarNamePolicy local_policy;
        local_policy.active = request.module_ec;
        local_policy.always_clear = true;
        if (auto status = write_variable_table(out, program, method.locals,
                                               "方法局部变量表", local_policy);
            !status.ok()) {
            return status;
        }
        // `.ec`：参数继承方法公开性（attr&8）：公开保留 name/remark，
        // 私有全清。
        VarNamePolicy param_policy;
        param_policy.active = request.module_ec;
        param_policy.scope_public = model::method_is_public(method.attr);
        if (auto status = write_variable_table(
                out, program, method.params, "方法参数表", param_policy);
            !status.ok()) {
            return status;
        }

        codec::MethodCodeBytes computed;
        const codec::MethodCodeBytes* sections = nullptr;
        if (!request.method_sections.empty()) {
            sections = &request.method_sections[ast_index];
        } else {
            auto emitted = codec::emit_method_code(program, method, nullptr,
                                                   request.lossy_gbk);
            if (!emitted.ok()) {
                return fail("方法 " + std::to_string(tag) +
                            " 六段现算失败: " + emitted.status().message());
            }
            computed = std::move(emitted.value());
            sections = &computed;
        }
        // `.ec` 模块编译：seg0/seg1（源码位置/块结构登记）清零。
        // 发布版 `_临时子程序` 不参与模块编译，清空 seg2..seg4 并写 19B
        // 空桩；`--debug-build` 保留其原始六段（供消费者调试版发射）。
        codec::MethodCodeBytes normalized;
        if (request.module_ec) {
            normalized.seg2 = sections->seg2;
            normalized.seg3 = sections->seg3;
            normalized.seg4 = sections->seg4;
            normalized.seg5 = sections->seg5;
            if (original_name == "_临时子程序" && !request.debug_build) {
                static constexpr std::uint8_t kTempSubprogramStub[19] = {
                    0x6A, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00,
                    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36,
                    0x01};
                normalized.seg2.clear();
                normalized.seg3.clear();
                normalized.seg4.clear();
                normalized.seg5.assign(kTempSubprogramStub,
                                      kTempSubprogramStub + 19);
            }
            sections = &normalized;
        }
        for (std::size_t segment = 0; segment < 6; ++segment) {
            const std::size_t length = sections->segment_size(segment);
            if (auto status = write_count(out, length, "方法段长度");
                !status.ok()) {
                return status;
            }
            const std::uint8_t* data = nullptr;
            switch (segment) {
                case 0: data = sections->seg0.data(); break;
                case 1: data = sections->seg1.data(); break;
                case 2: data = sections->seg2.data(); break;
                case 3: data = sections->seg3.data(); break;
                case 4: data = sections->seg4.data(); break;
                default: data = sections->seg5.data(); break;
            }
            if (length != 0) out.write_bytes(data, length);
        }
        // 方法记录体长度允许变化：S4（链形态/成员命令原形态）会改写
        // seg0..seg5，而程序表第二列仍按 TAG 一一配对写回。真正会导致
        // 错位的是 TAG 顺序/数量变化，已在上面按携带顺序查表并校验。
        (void)record_start;
    }
    return {};
}

Status write_types(ByteWriter& out, const ProgramWriteRequest& request,
                   const ProgramIndex& index) {
    const ast::Program& program = *request.program;
    const model::ProgramSegment* original = request.original;
    const ProgramTableFidelity* fidelity =
        request.tables != nullptr ? &request.tables->types : nullptr;
    const bool fixed_order = fidelity != nullptr && !fidelity->empty();
    const std::size_t count =
        fixed_order ? fidelity->tags.size()
        : (original != nullptr ? original->types.size()
                               : program.types.size());
    if (original != nullptr && program.types.size() != count) {
        return fail("用户类型数与原始程序段不一致");
    }
    if (fixed_order && program.types.size() != count) {
        return fail("严格回环：用户类型数与 tagmap 记录不一致");
    }
    if (auto status = write_count(out, 8ull * count, "用户类型表字节数");
        !status.ok()) {
        return status;
    }
    if (fixed_order) {
        for (const std::uint32_t tag : fidelity->tags) out.write_u32(tag);
    } else if (original != nullptr) {
        for (const model::TypeDecl& type : original->types) {
            out.write_u32(type.tag);
        }
    } else {
        for (const ast::TypeDecl& type : program.types) {
            out.write_u32(type.tag);
        }
    }

    std::vector<std::uint32_t> reserved;
    if (fixed_order) {
        if (!fidelity->offsets.empty() &&
            fidelity->offsets.size() != count) {
            return fail("严格回环：用户类型第二列数量与 TAG 数不一致");
        }
        reserved.assign(count, 0);
        for (std::size_t i = 0; i < count && i < fidelity->offsets.size();
             ++i) {
            reserved[i] = fidelity->offsets[i];
        }
    } else if (original != nullptr && count != 0) {
        const std::size_t position =
            original->types_offset + 4 + 4 * count;
        reserved = read_reserved(request.original_bytes, position, count);
    } else {
        reserved.assign(count, 0);
    }
    for (const std::uint32_t value : reserved) out.write_u32(value);

    for (std::size_t i = 0; i < count; ++i) {
        const std::uint32_t tag =
            fixed_order ? fidelity->tags[i]
            : original != nullptr ? original->types[i].tag
                                  : program.types[i].tag;
        const auto found = index.types.find(tag);
        if (found == index.types.end()) {
            return fail("用户类型 TAG 在 AST 中不存在: " + std::to_string(tag));
        }
        const ast::TypeDecl& type = program.types[found->second];
        const std::size_t record_start = out.size();
        out.write_u32(type.flag);
        std::string name;
        std::string remark;
        // `.ec`：类型公开（flag&1）保留 name/remark；私有全清。
        const bool type_public = model::type_is_public(type.flag);
        if (!request.module_ec || type_public) {
            if (auto status = encode_gbk(
                    ast::string_at(program, type.name), name, "类型名");
                !status.ok()) {
                return status;
            }
            if (auto status = encode_gbk(ast::string_at(program, type.remark),
                                         remark, "类型备注");
                !status.ok()) {
                return status;
            }
        }
        write_lenstr(out, name);
        write_lenstr(out, remark);
        // `.ec`：类型成员继承类型公开性。
        VarNamePolicy member_policy;
        member_policy.active = request.module_ec;
        member_policy.scope_public = type_public;
        if (auto status = write_variable_table(out, program, type.members,
                                               "类型成员变量表",
                                               member_policy);
            !status.ok()) {
            return status;
        }
        if (fixed_order && i < fidelity->lengths.size()) {
            const std::size_t length = out.size() - record_start;
            if (length != fidelity->lengths[i]) {
                return fail("严格回环：用户类型记录布局已变化（TAG " +
                            std::to_string(tag) + " 原长度 " +
                            std::to_string(fidelity->lengths[i]) +
                            "，现长度 " + std::to_string(length) + "）");
            }
        }
    }
    return {};
}

Status write_dlls(ByteWriter& out, const ProgramWriteRequest& request,
                  const ProgramIndex& index) {
    const ast::Program& program = *request.program;
    const model::ProgramSegment* original = request.original;
    const ProgramTableFidelity* fidelity =
        request.tables != nullptr ? &request.tables->dlls : nullptr;
    const bool fixed_order = fidelity != nullptr && !fidelity->empty();
    const std::size_t count =
        fixed_order ? fidelity->tags.size()
        : (original != nullptr ? original->dlls.size()
                               : program.dlls.size());
    if (original != nullptr && program.dlls.size() != count) {
        return fail("DLL 命令数与原始程序段不一致");
    }
    if (fixed_order && program.dlls.size() != count) {
        return fail("严格回环：DLL 命令数与 tagmap 记录不一致");
    }
    if (auto status = write_count(out, 8ull * count, "DLL 命令表字节数");
        !status.ok()) {
        return status;
    }
    if (fixed_order) {
        for (const std::uint32_t tag : fidelity->tags) out.write_u32(tag);
    } else if (original != nullptr) {
        for (const model::DllCommand& dll : original->dlls) {
            out.write_u32(dll.tag);
        }
    } else {
        for (const ast::DllDecl& dll : program.dlls) {
            out.write_u32(dll.tag);
        }
    }

    std::vector<std::uint32_t> reserved;
    if (fixed_order) {
        if (!fidelity->offsets.empty() &&
            fidelity->offsets.size() != count) {
            return fail("严格回环：DLL 第二列数量与 TAG 数不一致");
        }
        reserved.assign(count, 0);
        for (std::size_t i = 0; i < count && i < fidelity->offsets.size();
             ++i) {
            reserved[i] = fidelity->offsets[i];
        }
    } else if (original != nullptr && count != 0) {
        const std::size_t position = original->dlls_offset + 4 + 4 * count;
        reserved = read_reserved(request.original_bytes, position, count);
    } else {
        reserved.assign(count, 0);
    }
    for (const std::uint32_t value : reserved) out.write_u32(value);

    for (std::size_t i = 0; i < count; ++i) {
        const std::uint32_t tag =
            fixed_order ? fidelity->tags[i]
            : original != nullptr ? original->dlls[i].tag
                                  : program.dlls[i].tag;
        const auto found = index.dlls.find(tag);
        if (found == index.dlls.end()) {
            return fail("DLL 命令 TAG 在 AST 中不存在: " +
                        std::to_string(tag));
        }
        const ast::DllDecl& dll = program.dlls[found->second];
        const std::size_t record_start = out.size();
        out.write_u32(dll.flag);
        out.write_u32(dll.ret_type);
        std::string name;
        std::string remark;
        std::string dll_name;
        std::string function_name;
        if (auto status = encode_gbk(ast::string_at(program, dll.name), name,
                                     "DLL 命令名");
            !status.ok()) {
            return status;
        }
        if (auto status = encode_gbk(ast::string_at(program, dll.remark),
                                     remark, "DLL 命令备注");
            !status.ok()) {
            return status;
        }
        if (auto status = encode_gbk(ast::string_at(program, dll.dll_name),
                                     dll_name, "DLL 库名");
            !status.ok()) {
            return status;
        }
        if (auto status = encode_gbk(ast::string_at(program, dll.func_name),
                                     function_name, "DLL 函数名");
            !status.ok()) {
            return status;
        }
        // `.ec`：DLL 命令公开（flag&2）保留 name/remark，否则 name+remark
        // 全清；库名/函数名始终保留（真实 `.ec` 实测）。
        const bool dll_public = model::dll_is_public(dll.flag);
        if (request.module_ec && !dll_public) {
            name.clear();
            remark.clear();
        }
        write_lenstr(out, name);
        write_lenstr(out, remark);
        write_lenstr(out, dll_name);
        write_lenstr(out, function_name);
        // `.ec`：DLL 参数继承 DLL 公开性。
        VarNamePolicy param_policy;
        param_policy.active = request.module_ec;
        param_policy.scope_public = dll_public;
        if (auto status = write_variable_table(
                out, program, dll.params, "DLL 参数表", param_policy);
            !status.ok()) {
            return status;
        }
        if (fixed_order && i < fidelity->lengths.size()) {
            const std::size_t length = out.size() - record_start;
            if (length != fidelity->lengths[i]) {
                return fail("严格回环：DLL 命令记录布局已变化（TAG " +
                            std::to_string(tag) + " 原长度 " +
                            std::to_string(fidelity->lengths[i]) +
                            "，现长度 " + std::to_string(length) + "）");
            }
        }
    }
    return {};
}

std::size_t estimate_capacity(const ProgramWriteRequest& request) {
    if (request.original != nullptr && request.original->raw_size != 0) {
        return request.original->raw_size;
    }
    const ast::Program& program = *request.program;
    std::size_t size = 64 + program.assemblies.size() * 96 +
                       program.methods.size() * 128 +
                       program.vars.size() * 32 + program.types.size() * 64 +
                       program.dlls.size() * 96;
    for (const ast::Method& method : program.methods) {
        size += 24;
        size += method.locals.count * 32 + method.params.count * 32;
        if (method.extra.code_len != 0) size += method.extra.code_len;
    }
    return size;
}

}  // namespace

common::Result<std::vector<std::uint8_t>> write_program_segment(
    const ProgramWriteRequest& request) {
    if (request.program == nullptr) {
        return fail("write_program_segment: program 为空");
    }
    // 文本工程有损 GBK：本作用域内所有 utf8_to_gbk（方法备注/文本常量/
    // 声明名/支持库名等）遇到不可表示字符自动替换为 '?'。默认不开启。
    std::optional<common::GbkLossyScope> lossy_scope;
    if (request.lossy_gbk) lossy_scope.emplace(true);
    const ast::Program& program = *request.program;
    if (!request.method_sections.empty() &&
        request.method_sections.size() != program.methods.size()) {
        return fail("传入的六段数量与 AST 方法数不一致");
    }

    ByteWriter out(estimate_capacity(request));
    if (auto status = write_support_libraries(out, request); !status.ok()) {
        return status;
    }
    const ProgramIndex index = index_program(program);
    if (auto status = write_assemblies(out, request, index); !status.ok()) {
        return status;
    }
    if (auto status = write_methods(out, request, index); !status.ok()) {
        return status;
    }
    // `.ec`：全局 flags&0x100 公开保留 name/remark，其余全清。
    VarNamePolicy global_policy;
    global_policy.active = request.module_ec;
    global_policy.public_flag = model::kGlobalPublicFlag;
    // `.ec` 永不带 `.e` 专用位 0x200（依赖模块全局在 `.ec` 中按私有处理）。
    global_policy.flags_clear = request.module_ec ? 0x200u : 0u;
    if (auto status = write_variable_table(out, program, program.globals,
                                           "全局变量表", global_policy);
        !status.ok()) {
        return status;
    }
    if (auto status = write_types(out, request, index); !status.ok()) {
        return status;
    }
    if (auto status = write_dlls(out, request, index); !status.ok()) {
        return status;
    }

    if (request.original != nullptr) {
        const std::vector<std::uint8_t>& trailing = request.original->trailing;
        if (!trailing.empty()) {
            out.write_bytes(trailing.data(), trailing.size());
        }
    } else if (!request.trailing.empty()) {
        // 严格回环：`保真.程序段尾` 原样写出。
        out.write_bytes(request.trailing.data(), request.trailing.size());
    } else {
        std::array<std::uint8_t, model::kProgramTrailingSize> zeros{};
        out.write_bytes(zeros.data(), zeros.size());
    }
    return out.take();
}

common::Result<std::vector<std::uint8_t>> write_program_segment(
    const ast::Program& program, const model::ProgramSegment* original,
    std::span<const std::uint8_t> original_bytes) {
    std::vector<codec::MethodCodeBytes> sections;
    sections.reserve(program.methods.size());
    for (const ast::Method& method : program.methods) {
        auto emitted = codec::emit_method_code(program, method);
        if (!emitted.ok()) {
            return fail("方法 " + std::to_string(method.tag) +
                        " 六段现算失败: " + emitted.status().message());
        }
        sections.push_back(emitted.take());
    }
    ProgramWriteRequest request;
    request.program = &program;
    request.method_sections = sections;
    request.original = original;
    request.original_bytes = original_bytes;
    return write_program_segment(request);
}

}  // namespace ecxx::writer
