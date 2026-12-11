// ecxx — 严格 e2t `工程.tagmap.json` 渲染（批 53 从 emit_txt.cpp 拆出）。
#include "text/emit_txt_internal.h"

#include "ast/visit.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecxx::text {

using ast::Assembly;
using ast::ConstDecl;
using ast::DllDecl;
using ast::LitKind;
using ast::Method;
using ast::StmtKind;
using ast::TypeDecl;
using ast::VarDecl;

std::string tagmap_display_name(const ast::Program& program,
                                ast::StringId id, std::uint32_t tag,
                                std::string_view fallback = {}) {
    std::string name = id != 0 ? std::string(ast::string_at(program, id))
                               : std::string();
    if (name.empty()) {
        if (!fallback.empty()) {
            name.assign(fallback);
        } else {
            name = "__E2TMP_" + hex8_upper(tag);
        }
    }
    return name;
}

// 变量/参数/局部/成员列表：按声明表顺序携带名字与 TAG（严格回环 T2）。
Value render_tag_variables(const ast::Program& program, ast::Range range) {
    Value array = Value::array();
    for (std::uint32_t i = 0; i < range.count; ++i) {
        const std::size_t index = range.begin + i;
        if (index >= program.vars.size()) break;
        const ast::VarDecl& var = program.vars[index];
        Value item = Value::object();
        item.set("名", Value::string(
                           tagmap_display_name(program, var.name, var.tag)));
        item.set("TAG", Value::string(tag_hex(var.tag)));
        if (var.flags != 0) item.set("标志", Value::integer(var.flags));
        // 变量记录备注后的尾随字节（test3 的 7 条“指针”参数带 4B 0）文本
        // 无法表达；严格回环以 hex 携带。
        if (var.extra_bytes.count != 0 && var.extra_bytes.begin <
                                              program.arena.blobs.size()) {
            const std::size_t begin = var.extra_bytes.begin;
            const std::size_t count = std::min<std::size_t>(
                var.extra_bytes.count, program.arena.blobs.size() - begin);
            item.set("尾", Value::string(hex_bytes_upper(
                                 std::span<const std::uint8_t>(
                                     program.arena.blobs.data() + begin,
                                     count))));
        }
        if (var.dims > 0) {
            Value lengths = Value::array();
            for (std::uint32_t d = 0; d < var.dims; ++d) {
                const std::size_t at = var.dim_lens.begin + d;
                lengths.push(Value::integer(
                    at < program.arena.dim_lens.size()
                        ? static_cast<std::int64_t>(program.arena.dim_lens[at])
                        : 0));
            }
            item.set("维度", std::move(lengths));
        }
        if (var.remark != 0) {
            item.set("备注", Value::string(
                          std::string(ast::string_at(program, var.remark))));
        }
        array.push(std::move(item));
    }
    return array;
}

// 程序集成员变量在 AST 里可能为空（parse_e 当前丢弃程序集成员，e2t 的
// `.程序集变量` 来自 model）；tagmap 以 model 的名字/TAG 顺序为准。
Value render_model_tag_variables(const model::VariableTable& table) {
    Value array = Value::array();
    for (const model::Variable& var : table.vars) {
        Value item = Value::object();
        std::string name = var.name;
        if (name.empty()) name = "__E2TMP_" + hex8_upper(var.tag);
        item.set("名", Value::string(std::move(name)));
        item.set("TAG", Value::string(tag_hex(var.tag)));
        if (var.flags != 0) item.set("标志", Value::integer(var.flags));
        if (!var.extra.empty()) {
            item.set("尾", Value::string(hex_bytes_upper(var.extra)));
        }
        if (!var.dim_lengths.empty()) {
            Value lengths = Value::array();
            for (const std::uint32_t length : var.dim_lengths) {
                lengths.push(Value::integer(length));
            }
            item.set("维度", std::move(lengths));
        }
        if (!var.remark.empty()) {
            item.set("备注", Value::string(var.remark));
        }
        array.push(std::move(item));
    }
    return array;
}

std::span<const std::uint8_t> ast_blob(const ast::Program& program,
                                      ast::Range range) {
    if (range.count == 0 ||
        range.begin + range.count > program.arena.blobs.size()) {
        return {};
    }
    return std::span<const std::uint8_t>(
        program.arena.blobs.data() + range.begin, range.count);
}

std::span<const std::uint8_t> ast_header12(const ast::Program& program,
                                           const ast::NodeExtra* extra) {
    if (extra == nullptr) return {};
    const std::span<const std::uint8_t> raw = ast_blob(program, extra->header_raw);
    return raw.size() == 12 ? raw : std::span<const std::uint8_t>();
}

// emit_e 实际写入的块 kind（FromE 与原头一致；6B 首 u32 非 kind 语义）。
std::uint32_t semantic_block_kind(const Stmt& stmt) {
    switch (stmt.kind) {
        case StmtKind::IfTrue:
            return stmt.u16a != 0 ? stmt.u16a : 1;
        case StmtKind::Judge:
            return stmt.u16a != 0 ? stmt.u16a : 2;
        case StmtKind::Loop:
            return stmt.u16a;
        default:
            return 0;
    }
}

// e2t 严格模式：方法体语句先序（Block 不计数，见 stmt_preorder.h）中，
// 12B 块头非默认（kind 不符 / flags≠0 / 保留域≠0）的 If/IfTrue/Judge/Loop
// 写入 `块头`；Judge 分支零域与 Loop 尾另按分支/尾条目携带。
// 依据 docs/reference/n4-t2e-remaining-evidence.md §2.4。
void append_block_header_entries(const ast::Program& program,
                                 const ast::Method& method, Value& array) {
    std::vector<StmtId> order;
    detail::collect_stmt_preorder(program, method.body, order);
    for (std::size_t i = 0; i < order.size(); ++i) {
        const Stmt* stmt = ast::stmt_at(program, order[i]);
        if (stmt == nullptr) continue;
        if (stmt->kind != StmtKind::If && stmt->kind != StmtKind::IfTrue &&
            stmt->kind != StmtKind::Judge && stmt->kind != StmtKind::Loop) {
            continue;
        }
        const ast::NodeExtra* extra = ast::extra_at(program, stmt->extra);

        // 12B 头原文；缺失时按 emit_e 的合成规则（kind + flags + 4B 零）。
        std::uint8_t raw[12] = {};
        const std::span<const std::uint8_t> source = ast_header12(program, extra);
        if (source.size() == 12) {
            std::memcpy(raw, source.data(), 12);
        } else {
            detail::put_u32_le(raw, semantic_block_kind(*stmt));
            detail::put_u32_le(raw + 4,
                               extra != nullptr ? extra->block_flags : 0u);
        }
        const std::span<const std::uint8_t> raw_span(raw, 12);
        bool non_default = false;
        if (stmt->kind == StmtKind::If) {
            // 6B 首 u32 不是 kind（emit_e 原样写 12B），任何非零字段都
            // 必须由 tagmap 携带，否则 FromTxt 合成头会写 0。
            non_default = detail::load_u32_le(raw_span, 0) != 0 ||
                          detail::load_u32_le(raw_span, 4) != 0 ||
                          detail::load_u32_le(raw_span, 8) != 0;
        } else {
            non_default =
                detail::load_u32_le(raw_span, 0) != semantic_block_kind(*stmt) ||
                detail::load_u32_le(raw_span, 4) != 0 ||
                detail::load_u32_le(raw_span, 8) != 0;
        }
        if (non_default) {
            Value entry = Value::object();
            entry.set("序号", Value::integer(static_cast<std::int64_t>(i)));
            entry.set("头", Value::string(hex_bytes_upper(raw_span)));
            array.push(std::move(entry));
        }

        if (stmt->kind == StmtKind::Judge && stmt->kids2.count != 0) {
            for (std::uint32_t k = 0; k < stmt->kids2.count; ++k) {
                const std::size_t case_index = stmt->kids2.begin + k;
                if (case_index >= program.arena.cases.size()) break;
                const ast::Case& item = program.arena.cases[case_index];
                if (item.is_default != 0) continue;  // 53 6F 无零域
                std::uint8_t zeros[8] = {};
                const std::span<const std::uint8_t> zeros_source =
                    ast_blob(program, item.zeros_raw);
                if (zeros_source.size() == 8) {
                    std::memcpy(zeros, zeros_source.data(), 8);
                } else {
                    detail::put_u32_le(zeros, item.block_flags);
                }
                const std::span<const std::uint8_t> zeros_span(zeros, 8);
                if (item.header_kind == 2 &&
                    detail::load_u32_le(zeros_span, 0) == 0 &&
                    detail::load_u32_le(zeros_span, 4) == 0) {
                    continue;
                }
                Value entry = Value::object();
                entry.set("序号", Value::integer(static_cast<std::int64_t>(i)));
                entry.set("分支序号", Value::integer(k));
                entry.set("零域", Value::string(hex_bytes_upper(zeros_span)));
                if (item.header_kind != 2) {
                    entry.set("种类", Value::integer(
                                          static_cast<std::int64_t>(
                                              item.header_kind)));
                }
                array.push(std::move(entry));
            }
        }

        if (stmt->kind == StmtKind::Loop) {
            const std::uint32_t tail_kind =
                (extra != nullptr && extra->tail_kind != 0) ? extra->tail_kind
                                                            : stmt->u16b;
            std::uint8_t tail[16] = {};
            detail::put_u32_le(tail, tail_kind);
            const std::span<const std::uint8_t> zeros =
                ast_blob(program, stmt->blob);
            if (zeros.size() == 12) {
                std::memcpy(tail + 4, zeros.data(), 12);
            } else {
                detail::put_u32_le(
                    tail + 4, extra != nullptr ? extra->tail_flags : 0u);
            }
            const std::span<const std::uint8_t> tail_span(tail, 16);
            const bool tail_non_default =
                tail_kind != stmt->u16b ||
                detail::load_u32_le(tail_span, 4) != 0 ||
                detail::load_u32_le(tail_span, 8) != 0 ||
                detail::load_u32_le(tail_span, 12) != 0;
            if (tail_non_default) {
                Value entry = Value::object();
                entry.set("序号",
                          Value::integer(static_cast<std::int64_t>(i)));
                entry.set("尾标志", Value::string(hex_bytes_upper(tail_span)));
                array.push(std::move(entry));
            }
        }
    }
}

// R14-6：严格 t2e 原 TAG 引用的名字索引。只携带“名字存在多个同类声明”
// 的引用（D2 同名方法、重复 DLL 等）；按名唯一可解析的引用继续由 bind
// 现算，tagmap 不膨胀。
struct RefTagNameIndex {
    std::unordered_map<std::uint32_t, std::string> method_names;
    std::unordered_map<std::uint32_t, std::string> dll_names;
    std::unordered_map<std::uint32_t, std::string> const_names;
    std::unordered_set<std::string> duplicate_methods;
    std::unordered_set<std::string> duplicate_dlls;
    std::unordered_set<std::string> duplicate_consts;
};

RefTagNameIndex build_ref_tag_name_index(const ast::Program& program) {
    RefTagNameIndex index;
    std::unordered_map<std::string, std::uint32_t> counts;
    const auto collect = [&counts](
                             std::unordered_map<std::uint32_t, std::string>&
                                 names,
                             std::uint32_t tag, std::string name) {
        if (tag == 0 || name.empty()) return;
        ++counts[name];
        names.emplace(tag, std::move(name));
    };
    counts.reserve(program.methods.size() * 2 + 1);
    for (const Method& method : program.methods) {
        collect(index.method_names, method.tag,
                method.name != 0
                    ? std::string(ast::string_at(program, method.name))
                    : std::string());
    }
    for (const auto& [name, count] : counts) {
        if (count > 1) index.duplicate_methods.insert(name);
    }
    counts.clear();
    counts.reserve(program.dlls.size() * 2 + 1);
    for (const ast::DllDecl& dll : program.dlls) {
        collect(index.dll_names, dll.tag,
                dll.name != 0 ? std::string(ast::string_at(program, dll.name))
                              : std::string());
    }
    for (const auto& [name, count] : counts) {
        if (count > 1) index.duplicate_dlls.insert(name);
    }
    counts.clear();
    counts.reserve(program.consts.size() * 2 + 1);
    for (const ast::ConstDecl& constant : program.consts) {
        collect(index.const_names, constant.tag,
                constant.name != 0
                    ? std::string(ast::string_at(program, constant.name))
                    : std::string());
    }
    for (const auto& [name, count] : counts) {
        if (count > 1) index.duplicate_consts.insert(name);
    }
    return index;
}

std::string ref_tagmap_name(const ast::Program& program, const Ref& ref,
                            const RefTagNameIndex& index) {
    if (ref.name != 0) {
        const std::string_view name = ast::string_at(program, ref.name);
        if (!name.empty()) return std::string(name);
    }
    const std::unordered_map<std::uint32_t, std::string>* names = nullptr;
    switch (ref.kind) {
        case ast::RefKind::Method:
        case ast::RefKind::SubPtr:
            names = &index.method_names;
            break;
        case ast::RefKind::Dll:
            names = &index.dll_names;
            break;
        case ast::RefKind::Constant:
            names = &index.const_names;
            break;
        default:
            return {};
    }
    const auto found = names->find(ref.tag);
    return found == names->end() ? std::string() : found->second;
}

// 按 ast::RecursiveVisitor 先序收集方法体内全部 RefId（CallStmt.ref、
// CallExpr.ref、RefExpr.ref、Literal.ref）。t2e 用同一访问器按名消费，
// 保证同一方法内同名引用的相对顺序一致。
class MethodRefTagCollector : public ast::RecursiveVisitor {
public:
    explicit MethodRefTagCollector(const ast::Program& program)
        : ast::RecursiveVisitor(program) {}

    const std::vector<std::uint32_t>& refs() const noexcept { return refs_; }

protected:
    void enter_expr(ast::ExprId, const ast::Expr& expr) override {
        add(expr.ref);
    }
    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        if (stmt.kind == StmtKind::CallStmt) add(stmt.ref);
    }

private:
    void add(std::uint32_t ref_id) {
        if (ref_id == 0) return;
        if (!seen_.insert(ref_id).second) return;
        refs_.push_back(ref_id);
    }
    std::vector<std::uint32_t> refs_;
    std::unordered_set<std::uint32_t> seen_;
};

// 严格 e2t：方法条目 `引用`。只写源引用 TAG 属于“同名多声明”的
// Method/SubPtr/Dll/Constant；t2e 存入侧表后由 bind 在按名解析产生
// 歧义时按原 TAG 裁决（目标 TAG 必须是当前歧义候选之一）。
void append_ref_tag_entries(const ast::Program& program,
                            const ast::Method& method,
                            const RefTagNameIndex& index, Value& array) {
    MethodRefTagCollector collector(program);
    collector.visit_stmt(method.body);
    for (const std::uint32_t ref_id : collector.refs()) {
        if (ref_id > program.arena.refs.size()) continue;
        const Ref& ref = program.arena.refs[ref_id - 1];
        const std::string name = ref_tagmap_name(program, ref, index);
        if (name.empty()) continue;
        const char* kind = nullptr;
        switch (ref.kind) {
            case ast::RefKind::Method:
            case ast::RefKind::SubPtr:
                if (index.duplicate_methods.count(name) != 0) kind = "方法";
                break;
            case ast::RefKind::Dll:
                if (index.duplicate_dlls.count(name) != 0) kind = "DLL命令";
                break;
            case ast::RefKind::Constant:
                if (index.duplicate_consts.count(name) != 0) kind = "常量";
                break;
            default:
                break;
        }
        if (kind == nullptr || ref.tag == 0) continue;
        Value item = Value::object();
        item.set("名", Value::string(name));
        item.set("种类", Value::string(kind));
        item.set("TAG", Value::string(tag_hex(ref.tag)));
        array.push(std::move(item));
    }
}

// e2t 严格模式：`工程.tagmap.json`（docs/reference/t2e-strict-roundtrip-plan.md
// §4.2 B）。数组顺序 = 程序表顺序；t2e 按“名字 + 出现序号”回填。
Value render_tagmap(const ast::Program& program,
                    const model::ProgramSegment& program_model) {
    Value root = Value::object();
    root.set("schema", Value::string("ecxx-tagmap/1"));

    std::unordered_map<std::uint32_t, const model::Assembly*> model_assemblies;
    model_assemblies.reserve(program_model.assemblies.size() * 2 + 1);
    for (const model::Assembly& assembly : program_model.assemblies) {
        model_assemblies.emplace(assembly.tag, &assembly);
    }

    std::unordered_map<std::uint32_t, const model::Method*> model_methods;
    model_methods.reserve(program_model.methods.size() * 2 + 1);
    for (const model::Method& method : program_model.methods) {
        model_methods.emplace(method.tag, &method);
    }
    // R14-6：严格模式的源引用 TAG（只针对同名多声明）。
    const RefTagNameIndex ref_tag_index = build_ref_tag_name_index(program);

    Value assemblies = Value::array();
    for (const ast::Assembly& assembly : program.assemblies) {
        Value item = Value::object();
        item.set("名", Value::string(tagmap_display_name(
                           program, assembly.name, assembly.tag, "程序集")));
        item.set("TAG", Value::string(tag_hex(assembly.tag)));
        item.set("属性", Value::integer(assembly.attr));
        if (assembly.remark != 0) {
            item.set("备注", Value::string(std::string(
                                          ast::string_at(program,
                                                         assembly.remark))));
        }
        if (assembly.base != 0 && assembly.base != 0xFFFFFFFFu) {
            item.set("基类TAG", Value::string(tag_hex(assembly.base)));
        }
        Value methods = Value::array();
        // 与 `render_assembly` 同序（声明序），严格 t2e 的 tagmap 方法数组
        // 必须与文本中出现顺序逐项一致。
        for (const std::uint32_t index :
             ordered_assembly_method_indices(program, assembly)) {
            const ast::Method& method = program.methods[index];
            Value entry = Value::object();
            entry.set("名", Value::string(tagmap_display_name(
                               program, method.name, method.tag)));
            entry.set("TAG", Value::string(tag_hex(method.tag)));
            // 方法属性（0x80 声明桩/0x8 公开/构造析构位）文本只能表达
            // 公开位，严格回环必须原样携带（模块消费者 19B 桩为
            // 0x80/0x88，见 t2e-strict-roundtrip-plan.md §3.7）。
            entry.set("属性", Value::integer(method.attr));
            if (method.remark != 0) {
                entry.set("备注", Value::string(std::string(
                                      ast::string_at(program,
                                                     method.remark))));
            }
            // seg3 登记顺序：IDE 偶尔把后段偏移提前登记（如 test3
            // `通用方法_移到父窗口中间` 的 0x407 在第 9 项）。t2e 现算
            // 恒为升序，只有非升序时原样携带（常见样本不膨胀 tagmap）。
            if (const auto found = model_methods.find(method.tag);
                found != model_methods.end()) {
                const std::vector<std::uint8_t>& seg3 =
                    found->second->sections.data[3];
                bool sorted = seg3.size() % 4 == 0;
                std::uint32_t previous = 0;
                for (std::size_t i = 0; sorted && i < seg3.size();
                     i += 4) {
                    const std::uint32_t value =
                        static_cast<std::uint32_t>(seg3[i]) |
                        (static_cast<std::uint32_t>(seg3[i + 1]) << 8) |
                        (static_cast<std::uint32_t>(seg3[i + 2]) << 16) |
                        (static_cast<std::uint32_t>(seg3[i + 3]) << 24);
                    if (i != 0 && value < previous) sorted = false;
                    previous = value;
                }
                if (!sorted && !seg3.empty()) {
                    entry.set("段3", Value::string(hex_bytes_upper(seg3)));
                }
                // seg2（用户/DLL 调用登记）同样只在非升序时携带：
                // IDE 的登记顺序既非代码顺序也无从 AST 推导，ECL 模块
                // 编译原样保留该表（C10-2 实测），因此严格回环只能原样
                // 携带，不猜测排序规则。
                const std::vector<std::uint8_t>& seg2 =
                    found->second->sections.data[2];
                bool seg2_sorted = seg2.size() % 4 == 0;
                std::uint32_t seg2_previous = 0;
                for (std::size_t i = 0; seg2_sorted && i < seg2.size();
                     i += 4) {
                    const std::uint32_t value =
                        static_cast<std::uint32_t>(seg2[i]) |
                        (static_cast<std::uint32_t>(seg2[i + 1]) << 8) |
                        (static_cast<std::uint32_t>(seg2[i + 2]) << 16) |
                        (static_cast<std::uint32_t>(seg2[i + 3]) << 24);
                    if (i != 0 && value < seg2_previous) seg2_sorted = false;
                    seg2_previous = value;
                }
                if (!seg2_sorted && !seg2.empty()) {
                    entry.set("段2", Value::string(hex_bytes_upper(seg2)));
                }
            }
            entry.set("参数",
                      render_tag_variables(program, method.params));
            entry.set("局部",
                      render_tag_variables(program, method.locals));
            // 非默认语句块头（If/Judge/Loop 的 12B 头、Case 零域、
            // Loop 尾）：文本语法无法表达，严格回环由 tagmap 携带。
            Value blocks = Value::array();
            append_block_header_entries(program, method, blocks);
            if (!blocks.items().empty()) {
                entry.set("块头", std::move(blocks));
            }
            // R14-6：同名多声明引用的源 TAG，t2e 严格模式回填后由
            // bind 按 TAG 唯一命中绑定（不改文本语法）。
            Value refs = Value::array();
            append_ref_tag_entries(program, method, ref_tag_index, refs);
            if (!refs.items().empty()) {
                entry.set("引用", std::move(refs));
            }
            methods.push(std::move(entry));
        }
        item.set("方法", std::move(methods));
        const auto model_assembly = model_assemblies.find(assembly.tag);
        if (model_assembly != model_assemblies.end() &&
            !model_assembly->second->members.vars.empty()) {
            item.set("成员", render_model_tag_variables(
                                 model_assembly->second->members));
        } else {
            item.set("成员", render_tag_variables(program, assembly.members));
        }
        assemblies.push(std::move(item));
    }
    root.set("程序集", std::move(assemblies));

    Value types = Value::array();
    for (const ast::TypeDecl& type : program.types) {
        Value item = Value::object();
        item.set("名", Value::string(
                           tagmap_display_name(program, type.name, type.tag)));
        item.set("TAG", Value::string(tag_hex(type.tag)));
        // 模块导入类型的 marker（2）文本无法表达（`公开` 只给 1）。
        item.set("标志", Value::integer(type.flag));
        if (type.remark != 0) {
            item.set("备注", Value::string(
                          std::string(ast::string_at(program, type.remark))));
        }
        item.set("成员", render_tag_variables(program, type.members));
        types.push(std::move(item));
    }
    root.set("类型", std::move(types));

    Value dlls = Value::array();
    for (const ast::DllDecl& dll : program.dlls) {
        Value item = Value::object();
        item.set("名", Value::string(
                           tagmap_display_name(program, dll.name, dll.tag)));
        item.set("TAG", Value::string(tag_hex(dll.tag)));
        // 模块导入 DLL 的 marker（4）文本 `公开` 只能给 2。
        item.set("标志", Value::integer(dll.flag));
        if (dll.remark != 0) {
            item.set("备注", Value::string(
                          std::string(ast::string_at(program, dll.remark))));
        }
        item.set("参数", render_tag_variables(program, dll.params));
        dlls.push(std::move(item));
    }
    root.set("DLL", std::move(dlls));

    root.set("全局", render_tag_variables(program, program.globals));

    Value constants = Value::array();
    for (const ast::ConstDecl& constant : program.consts) {
        Value item = Value::object();
        item.set("名", Value::string(
                           constant.name != 0
                               ? std::string(ast::string_at(program,
                                                            constant.name))
                               : std::string()));
        item.set("TAG", Value::string(tag_hex(constant.tag)));
        // 导入常量 flags=4、文本常量 0x10 等无法从文本重建，原样携带。
        item.set("标志", Value::integer(constant.flags));
        // 文本常量原文：e2t 为可读性把 CR/LF/TAB 换成空格，严格回环必须
        // 用原值恢复（如精易模块的 HtmlEntitiesTable 含 TAB/NUL）。
        if (constant.kind == ast::LitKind::Text && constant.text != 0) {
            item.set("文本", Value::string(
                                  std::string(ast::string_at(
                                      program, constant.text))));
        }
        // 空资源常量（0x28 且 0 字节）：文本 `<资源>` 无法与普通常量区分，
        // t2e 会写 1 字节 0x16。严格回环原样携带完整常量块（通常十几字节）。
        if ((constant.tag >> 24) == 0x28u && constant.bytes.count == 0 &&
            constant.raw.count != 0 &&
            constant.raw.begin < program.arena.blobs.size()) {
            const std::size_t begin = constant.raw.begin;
            const std::size_t count = std::min<std::size_t>(
                constant.raw.count, program.arena.blobs.size() - begin);
            item.set("原始", Value::string(hex_bytes_upper(
                                 std::span<const std::uint8_t>(
                                     program.arena.blobs.data() + begin,
                                     count))));
        }
        if (constant.remark != 0) {
            item.set("备注", Value::string(std::string(
                                      ast::string_at(program,
                                                     constant.remark))));
        }
        constants.push(std::move(item));
    }
    root.set("常量", std::move(constants));
    return root;
}

}  // namespace ecxx::text
