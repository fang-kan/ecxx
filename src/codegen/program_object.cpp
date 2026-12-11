// ecxx — 真实 AST → W16a 模板 OBJ（W16/W20d）实现
#include "codegen/program_object.h"

#include "ast/visit.h"
#include "codegen/coff.h"
#include "common/hex.h"
#include "codegen/data_layout.h"
#include "codegen/link_plan.h"
#include "codegen/mem_trace.h"
#include "codegen/method_codegen_internal.h"
#include "codegen/templates.h"
#include "codegen/type_table.h"
#include "codegen/x86_emitter.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iostream>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecxx::codegen {
namespace {

constexpr std::uint32_t kMaxDepth = 512;
constexpr std::uint16_t kRelDir32 = 0x0006;
constexpr std::uint16_t kRelRel32 = 0x0014;
constexpr std::string_view kMethodSymbolPrefix = "__ecxx_m_";

// CLASS-MODEL 2b-1 开发期 A/B：`ECXX_CLASS_MODEL_VTABLE=0` 回退 2a
// （对象 +0 = runtime_id），空串/未设置默认开启。
bool class_model_vtable_enabled() {
    const char* raw = std::getenv("ECXX_CLASS_MODEL_VTABLE");
    if (raw == nullptr || *raw == '\0') return true;
    std::string value(raw);
    for (char& ch : value) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return !(value == "0" || value == "no" || value == "false" ||
             value == "off");
}

std::string hex_tag(std::uint32_t tag) {
    return common::format_hex_u32(tag, 8, "0x");
}

// W23b：窗口方法降级的根因分类与建议。只用于诊断文本，不改变降级判定。
struct DegradeDiagnosis {
    std::string cause;
    std::string suggestion;
};

// method_codegen 会把窗口工程的细节错误包一层
// "codegen not implemented for window project method \"名字\": "，
// 分类前先剥掉，避免根因被外层壳挡住。
std::string_view strip_window_project_wrapper(std::string_view message) {
    static constexpr std::string_view kPrefix =
        "codegen not implemented for window project method \"";
    if (message.rfind(kPrefix, 0) != 0) return message;
    const std::size_t close = message.find("\": ", kPrefix.size());
    if (close == std::string_view::npos) return message;
    return message.substr(close + 3);
}

// 外部数据陈旧：模块 .ec/源工程侧已丢失旧 TAG/常量/成员映射，消费者侧
// 没有源码可恢复。用户 2026-11-14 决策不追：保留明确诊断 + 空实现，
// 不阻断编译，待官方 fresh .e/.ec 重新产出。其余任何 codegen 失败
// （实现缺口/未实现命令/未绑定/语法级失败）都必须硬错误，不得发射空桩。
bool is_stale_external_data(std::string_view message) {
    const std::string_view detail = strip_window_project_wrapper(message);
    // 模块方法版本漂移：消费者 `.e` 的 0x500 名能定位到同名声明桩，但
    // 安装的模块 `.ec` 形参/接口已变（0x0C 记录与磁盘 `.ec` 不一致），
    // 桩无实现体。
    // 只在“确实存在同名候选”时视为陈旧外部数据；无任何候选仍是硬错误。
    const bool stale_module_method =
        detail.find("模块方法未绑定") != std::string_view::npos &&
        detail.find("同名方法") != std::string_view::npos;
    return stale_module_method ||
           detail.find("常量表之外的旧常量 TAG") != std::string_view::npos ||
           detail.find("模块常量表之外的常量") != std::string_view::npos ||
           detail.find("预编译体成员引用过期") != std::string_view::npos ||
           detail.find("constant reference not found") !=
               std::string_view::npos;
}

DegradeDiagnosis diagnose_degrade(std::string_view message) {
    const std::string_view detail = strip_window_project_wrapper(message);
    // 模块预编译体内部不一致：数据在模块 .ec/源工程侧已丢失，消费者
    // 侧无法恢复，不允许按名字猜值/偏移。
    if (detail.find("常量表之外的旧常量 TAG") != std::string_view::npos ||
        detail.find("模块常量表之外的常量") != std::string_view::npos) {
        return {"预编译体常量引用失效（无唯一同名常量，值不可恢复）",
                "确认旧 TAG 的 owner 模块；跨模块同名/已删除时不伪造值"};
    }
    if (detail.find("预编译体成员引用过期") != std::string_view::npos) {
        return {"预编译体成员引用过期（owner 别名无法唯一解析到当前类型/成员）",
                "需 IDE 重新保存工程或补齐 0x500 名称；不按偏移/位置猜测"};
    }
    if (detail.find("模块方法未绑定") != std::string_view::npos &&
        detail.find("同名方法") != std::string_view::npos) {
        return {"模块方法版本漂移（0x500 名可定位同名声明桩，但桩无实现体，"
                "安装的模块 .ec 形参/接口与 0x0C 记录不一致）",
                "用与消费者 .e 同版本的模块 .ec 重新产出；不按名猜实现"};
    }
    if (detail.find("constant reference not found") != std::string_view::npos) {
        return {"常量引用未定义（模块常量表之外，值不可恢复）",
                "确认模块常量表是否包含该 TAG；不伪造 0/空文本值"};
    }
    constexpr std::string_view kNotImplemented =
        "codegen not implemented for ";
    const auto not_implemented = [&](std::string_view suffix) {
        if (detail.rfind(kNotImplemented, 0) != 0) return false;
        return detail.substr(kNotImplemented.size()).rfind(suffix, 0) == 0;
    };
    if (not_implemented("library command ")) {
        if (detail.find(" as expression") != std::string_view::npos) {
            return {"库命令仅支持语句调用（表达式返回类型未解析）",
                    "该命令的返回类型/求值路径尚未实现，改为先赋值再使用"};
        }
        return {"支持库命令未实现",
                "在 codegen/支持库命令表中补齐该命令，或改用等价命令"};
    }
    if (not_implemented("byteset operator ")) {
        return {"字节集内联运算符未实现",
                "等待字节集运算符实现，或改用对应库命令绕过"};
    }
    if (not_implemented("module method ")) {
        if (detail.find("无实现体") != std::string_view::npos) {
            return {"模块方法无实现体（19B 声明桩），未发射调用",
                    "该模块只有声明桩；静态编译需模块实现体或 EPK 派发，"
                    "禁止静默空实现"};
        }
        return {"模块方法未绑定（RefKind::Module 未回绑到本地实现）",
                "检查 0x500 旧类/方法 TAG 别名与模块声明桩填充；不按名猜测"};
    }
    if (not_implemented("statement ")) {
        return {"语句未实现（常见于未绑定的模块调用）",
                "确认模块已静态合并/绑定；纯方法体缺口需在 method_codegen 补齐"};
    }
    if (not_implemented("expression ")) {
        return {"表达式未实现（常见于未绑定的模块引用）",
                "确认模块已静态合并/绑定；纯表达式缺口需在 method_codegen 补齐"};
    }
    if (not_implemented("literal ") ||
        not_implemented("array literal element ")) {
        return {"字面量/数组元素类型未支持",
                "该字面量类型尚未进入数组/表达式常量发射路径"};
    }
    if (detail.find("unknown variable tag") != std::string_view::npos) {
        return {"变量 TAG 未进入数据布局（模块占位变量未绑定）",
                "多为模块未静态合并或绑定缺失；见 docs/backlog.md 模块导入项"};
    }
    if (detail.find("组件型支持库对象整体赋值") != std::string_view::npos) {
        return {"组件型支持库对象整体赋值未支持",
                "改为逐属性赋值，或等待组件对象整体赋值实现"};
    }
    if (detail.find("支持库对象数组") != std::string_view::npos) {
        return {"支持库对象数组未支持",
                "该数组元素是支持库对象；等待对象数组实现"};
    }
    if (detail.find("class static variable") != std::string_view::npos ||
        detail.find("static local") != std::string_view::npos) {
        return {"类静态局部变量/静态成员未支持", "改为局部变量或模块全局变量"};
    }
    if (detail.find("class lifecycle method") != std::string_view::npos) {
        return {"类生命周期方法未发射（可达性裁剪或方法体缺失）",
                "program_object 已把全局容器/参数/返回值引用的生命周期方法"
                "纳入发射集合；若仍出现，检查 _初始化/_销毁 是否为空方法体"};
    }
    if (detail.find("is not emitted (unreachable or missing body)") !=
        std::string_view::npos) {
        return {"被调方法未发射（不可达或方法体缺失）",
                "检查调用目标是否被裁剪或来自未合并模块"};
    }
    if (detail.find("属性") != std::string_view::npos &&
        (detail.find("窗口") != std::string_view::npos ||
         detail.find("控件") != std::string_view::npos)) {
        return {"窗口/控件属性读取或写入未实现",
                "控件属性读写属 window-runtime-plan P5；短期可改用支持库命令"};
    }
    if (detail.find("array parameter") != std::string_view::npos ||
        detail.find("non-array variable") != std::string_view::npos ||
        detail.find("unknown array variable") != std::string_view::npos ||
        detail.find("element type mismatch") != std::string_view::npos) {
        return {"数组参数/元素类型不匹配或布局缺失",
                "检查数组声明与实参类型；模块数组需先合并进数据布局"};
    }
    return {"其它 codegen 缺口",
            "查看原始诊断与 docs/reference/window-runtime-plan.md 的未实现清单"};
}

// W9c：字节集字面量块（__ecxx_bin_*）与字节集常量块（__ecxx_binconst_*）
// 必须与文本常量同放 econst，才能被 _krnl_MFree 的常量保护区覆盖。
// 数组字面量块（__ecxx_arr_*）仍留 .rdata。StaticBlock 无节选择字段，
// 这里按发射端约定的符号前缀分类。
bool static_block_in_econst(const StaticBlock& block) {
    return block.symbol.rfind("__ecxx_bin", 0) == 0;
}
// krnln 静态命令“载入”（LoadWin）的 Core TAG（test5/test1 ecode 0x2A）。
constexpr std::uint32_t kLoadWinCommandTag = 200;

bool method_name_is(const ast::Program& program, const ast::Method& method,
                    std::string_view name) {
    return ast::string_at(program, method.name) == name;
}

common::Status collect_expr_range(const ast::Program& program,
                                  ast::Range range,
                                  std::vector<std::uint32_t>& tags,
                                  std::uint32_t depth);

common::Status collect_stmt_range(const ast::Program& program,
                                  ast::Range range,
                                  std::vector<std::uint32_t>& tags,
                                  std::uint32_t depth);

// 子程序指针字面量（`&方法`）的目标 TAG 集合。用于区分两类“未知方法 TAG”：
//   - 真正的未知调用：调用图硬错误（保持既有口径）；
//   - 缺失的 SubPtr 目标：交给 codegen 报原始诊断（窗口工程降级为空实现），
//     不在可达性阶段提前升级为硬错误。
class SubPtrTargetCollector : public ast::RecursiveVisitor {
public:
    explicit SubPtrTargetCollector(const ast::Program& program)
        : ast::RecursiveVisitor(program) {}

    std::unordered_set<std::uint32_t>& tags() noexcept { return tags_; }

protected:
    void enter_expr(ast::ExprId id, const ast::Expr& expr) override {
        (void)id;
        if (expr.kind != ast::ExprKind::Literal) return;
        if (static_cast<ast::LitKind>(expr.lit_kind) != ast::LitKind::SubPtr) {
            return;
        }
        const ast::Ref* ref = ast::ref_at(program(), expr.ref);
        if (ref == nullptr ||
            (ref->kind != ast::RefKind::SubPtr &&
             ref->kind != ast::RefKind::Method) ||
            ref->tag == 0) {
            return;
        }
        tags_.insert(ref->tag);
    }

private:
    std::unordered_set<std::uint32_t> tags_;
};

common::Status collect_expr_calls(const ast::Program& program,
                                  ast::ExprId id,
                                  std::vector<std::uint32_t>& tags,
                                  std::uint32_t depth) {
    if (id == 0) return {};
    if (depth > kMaxDepth) {
        return common::Status::failure(
            "codegen: call graph traversal exceeds 512 levels");
    }
    const ast::Expr* expr = ast::expr_at(program, id);
    if (expr == nullptr) {
        return common::Status::failure(
            "codegen: call graph expression id out of range");
    }
    switch (expr->kind) {
        case ast::ExprKind::CallExpr: {
            const ast::Ref* ref = ast::ref_at(program, expr->ref);
            if (ref != nullptr && ref->kind == ast::RefKind::Method) {
                tags.push_back(ref->tag);
            }
            if (auto status = collect_expr_calls(program, expr->expr_a, tags,
                                                 depth + 1);
                !status.ok()) {
                return status;
            }
            return collect_expr_range(program, expr->kids, tags, depth + 1);
        }
        case ast::ExprKind::Binary:
        case ast::ExprKind::Unary:
        case ast::ExprKind::Array:
            return collect_expr_range(program, expr->kids, tags, depth + 1);
        case ast::ExprKind::Member:
            return collect_expr_calls(program, expr->expr_a, tags, depth + 1);
        case ast::ExprKind::Index:
            if (auto status = collect_expr_calls(program, expr->expr_a, tags,
                                                 depth + 1);
                !status.ok()) {
                return status;
            }
            return collect_expr_calls(program, expr->expr_b, tags, depth + 1);
        case ast::ExprKind::Literal: {
            // 子程序指针字面量（`&方法`）不在 CallExpr 图里，但 method_codegen
            // 会为它发射目标方法的 REL32/DIR32 重定位。可达性必须显式加入
            // 目标，否则 LinkPlan 保留的方法（以及默认裁剪路径）会漏发射，
            // 最终报 "SubPtr target method symbol ... is not emitted"。
            if (static_cast<ast::LitKind>(expr->lit_kind) ==
                ast::LitKind::SubPtr) {
                const ast::Ref* ref = ast::ref_at(program, expr->ref);
                if (ref != nullptr &&
                    (ref->kind == ast::RefKind::SubPtr ||
                     ref->kind == ast::RefKind::Method) &&
                    ref->tag != 0) {
                    tags.push_back(ref->tag);
                }
            }
            return {};
        }
        case ast::ExprKind::RefExpr:
        case ast::ExprKind::RawExpr:
            return {};
    }
    return {};
}

common::Status collect_expr_range(const ast::Program& program,
                                  ast::Range range,
                                  std::vector<std::uint32_t>& tags,
                                  std::uint32_t depth) {
    if (range.begin + range.count >
        program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: call graph expression child index out of range");
    }
    for (std::uint32_t i = 0; i < range.count; ++i) {
        if (auto status = collect_expr_calls(
                program, program.arena.expr_children[range.begin + i], tags,
                depth + 1);
            !status.ok()) {
            return status;
        }
    }
    return {};
}

common::Status collect_stmt_calls(const ast::Program& program,
                                  ast::StmtId id,
                                  std::vector<std::uint32_t>& tags,
                                  std::uint32_t depth) {
    if (id == 0) return {};
    if (depth > kMaxDepth) {
        return common::Status::failure(
            "codegen: call graph traversal exceeds 512 levels");
    }
    const ast::Stmt* stmt = ast::stmt_at(program, id);
    if (stmt == nullptr) {
        return common::Status::failure(
            "codegen: call graph statement id out of range");
    }
    switch (stmt->kind) {
        case ast::StmtKind::Block:
            return collect_stmt_range(program, stmt->kids, tags, depth + 1);
        case ast::StmtKind::CallStmt: {
            const ast::Ref* ref = ast::ref_at(program, stmt->ref);
            if (ref != nullptr && ref->kind == ast::RefKind::Method) {
                tags.push_back(ref->tag);
            }
            if (auto status = collect_expr_calls(program, stmt->expr_a, tags,
                                                 depth + 1);
                !status.ok()) {
                return status;
            }
            return collect_expr_range(program, stmt->kids, tags, depth + 1);
        }
        case ast::StmtKind::Assign:
            if (auto status = collect_expr_calls(program, stmt->expr_a, tags,
                                                 depth + 1);
                !status.ok()) {
                return status;
            }
            return collect_expr_calls(program, stmt->expr_b, tags, depth + 1);
        case ast::StmtKind::AssignChain:
            if (auto status = collect_expr_calls(program, stmt->expr_a, tags,
                                                 depth + 1);
                !status.ok()) {
                return status;
            }
            return collect_expr_range(program, stmt->kids, tags, depth + 1);
        case ast::StmtKind::Return:
            return collect_expr_calls(program, stmt->expr_a, tags, depth + 1);
        case ast::StmtKind::If:
        case ast::StmtKind::IfTrue:
            if (auto status = collect_expr_range(program, stmt->kids, tags,
                                                 depth + 1);
                !status.ok()) {
                return status;
            }
            if (auto status = collect_stmt_range(program, stmt->kids2, tags,
                                                 depth + 1);
                !status.ok()) {
                return status;
            }
            return collect_stmt_range(program, stmt->kids3, tags, depth + 1);
        case ast::StmtKind::Judge: {
            if (auto status = collect_expr_range(program, stmt->kids, tags,
                                                 depth + 1);
                !status.ok()) {
                return status;
            }
            if (auto status = collect_stmt_range(program, stmt->kids3, tags,
                                                 depth + 1);
                !status.ok()) {
                return status;
            }
            if (stmt->kids2.begin + stmt->kids2.count >
                program.arena.cases.size()) {
                return common::Status::failure(
                    "codegen: call graph judge case index out of range");
            }
            for (std::uint32_t i = 0; i < stmt->kids2.count; ++i) {
                const ast::Case& item =
                    program.arena.cases[stmt->kids2.begin + i];
                if (auto status = collect_expr_range(program, item.cond, tags,
                                                     depth + 1);
                    !status.ok()) {
                    return status;
                }
                if (auto status = collect_stmt_range(program, item.body, tags,
                                                     depth + 1);
                    !status.ok()) {
                    return status;
                }
            }
            return {};
        }
        case ast::StmtKind::Loop:
            if (auto status = collect_expr_range(program, stmt->kids, tags,
                                                 depth + 1);
                !status.ok()) {
                return status;
            }
            if (auto status = collect_stmt_range(program, stmt->kids2, tags,
                                                 depth + 1);
                !status.ok()) {
                return status;
            }
            return collect_expr_range(program, stmt->kids3, tags, depth + 1);
        case ast::StmtKind::Empty:
        case ast::StmtKind::Comment:
            return collect_expr_range(program, stmt->kids, tags, depth + 1);
        case ast::StmtKind::Break:
        case ast::StmtKind::Continue:
        case ast::StmtKind::RawStmt:
        case ast::StmtKind::TextCode:
            return {};
    }
    return {};
}

common::Status collect_stmt_range(const ast::Program& program,
                                  ast::Range range,
                                  std::vector<std::uint32_t>& tags,
                                  std::uint32_t depth) {
    if (range.begin + range.count >
        program.arena.stmt_children.size()) {
        return common::Status::failure(
            "codegen: call graph statement child index out of range");
    }
    for (std::uint32_t i = 0; i < range.count; ++i) {
        if (auto status = collect_stmt_calls(
                program, program.arena.stmt_children[range.begin + i], tags,
                depth + 1);
            !status.ok()) {
            return status;
        }
    }
    return {};
}

// W20c2a/W20c2b：方法里声明了局部类变量时，类实例的 _初始化/_销毁 也必须
// 发射（它们不在 AST 调用图里，由 codegen 在序言/尾声自动调用）。
// 继承工程还要覆盖整条继承链，以及所有可能作为运行期类型的派生类
// （基类型变量赋值后按运行期类型析构）。
//
// W34/W23b：与 link_plan.cpp 的 collect_lifecycle_type 同语义——返回类型、
// 参数、局部变量里的数组元素、嵌套结构/类字段同样携带生命周期方法。
void add_lifecycle_tag(const UserMethodTable& methods, std::uint32_t tag,
                       std::vector<std::uint32_t>& tags) {
    if (tag == 0) return;
    // 缺失/重复 TAG 交给 codegen 处理（窗口工程降级、非窗口硬错误）。
    // 这里不把不存在的方法塞进调用图，避免降级路径被提前变成硬错误。
    if (methods.duplicate_tags.find(tag) != methods.duplicate_tags.end()) {
        return;
    }
    if (methods.by_tag.find(tag) == methods.by_tag.end()) return;
    tags.push_back(tag);
}

void collect_lifecycle_type(const ProgramDataLayout& layout,
                            std::uint32_t type_code,
                            std::unordered_set<std::uint32_t>& visited,
                            bool include_ctor, bool include_dtor,
                            const UserMethodTable& methods,
                            std::vector<std::uint32_t>& tags);

void collect_lifecycle_fields(const ProgramDataLayout& layout,
                              const std::vector<StructField>& fields,
                              std::unordered_set<std::uint32_t>& visited,
                              bool include_ctor, bool include_dtor,
                              const UserMethodTable& methods,
                              std::vector<std::uint32_t>& tags) {
    for (const StructField& field : fields) {
        if (!field.is_class && !field.is_struct && !field.is_array) continue;
        collect_lifecycle_type(layout, field.type_code, visited, include_ctor,
                               include_dtor, methods, tags);
    }
}

void collect_lifecycle_type(const ProgramDataLayout& layout,
                            std::uint32_t type_code,
                            std::unordered_set<std::uint32_t>& visited,
                            bool include_ctor, bool include_dtor,
                            const UserMethodTable& methods,
                            std::vector<std::uint32_t>& tags) {
    type_code &= ~0x20000000u;  // 数组标志：按元素类型展开
    if (type_code == 0) return;
    if (!visited.insert(type_code).second) return;
    if (const ClassLayout* cls = layout.find_class(type_code)) {
        for (const ClassLayout& candidate : layout.classes) {
            if (!candidate.derived_from(cls->type_code)) continue;
            for (const std::uint32_t ancestor : candidate.chain) {
                const ClassLayout* layer = layout.find_class(ancestor);
                if (layer == nullptr) continue;
                if (include_ctor) {
                    add_lifecycle_tag(methods, layer->ctor_tag, tags);
                }
                if (include_dtor) {
                    add_lifecycle_tag(methods, layer->dtor_tag, tags);
                }
            }
            collect_lifecycle_fields(layout, candidate.fields, visited,
                                     include_ctor, include_dtor, methods, tags);
        }
        return;
    }
    if (const StructLayout* structure = layout.find_struct(type_code);
        structure != nullptr) {
        collect_lifecycle_fields(layout, structure->fields, visited,
                                 include_ctor, include_dtor, methods, tags);
    }
}

void collect_class_deps(const ast::Program& program,
                        const ProgramDataLayout& layout,
                        const UserMethodTable& methods,
                        const ast::Method& method, bool window_project,
                        std::vector<std::uint32_t>& tags) {
    // 非窗口工程保持 W20c2 的原有行为（只收集局部非数组类变量），
    // 不改变控制台/`ast --emit=obj` 的既有产物与硬错误口径。
    if (!window_project) {
        if (method.locals.begin + method.locals.count > program.vars.size()) {
            return;
        }
        for (std::uint32_t i = 0; i < method.locals.count; ++i) {
            const ast::VarDecl& decl = program.vars[method.locals.begin + i];
            if (decl.dims != 0 || (decl.flags & 8u) != 0) continue;
            const ClassLayout* cls = layout.find_class(decl.type);
            if (cls == nullptr) continue;
            for (const ClassLayout& candidate : layout.classes) {
                if (!candidate.derived_from(cls->type_code)) continue;
                for (const std::uint32_t ancestor : candidate.chain) {
                    const ClassLayout* layer = layout.find_class(ancestor);
                    if (layer == nullptr) continue;
                    if (layer->ctor_tag != 0) tags.push_back(layer->ctor_tag);
                    if (layer->dtor_tag != 0) tags.push_back(layer->dtor_tag);
                }
            }
        }
        return;
    }
    // 窗口工程：返回类型 / 参数 / 局部变量（含数组元素、嵌套结构/类
    // 字段）与 link_plan 的 W34 语义一致。
    std::unordered_set<std::uint32_t> visited;
    collect_lifecycle_type(layout, method.ret_type, visited, true, true,
                           methods, tags);
    const auto scan_vars = [&](ast::Range range) {
        if (range.begin + range.count > program.vars.size()) return;
        for (std::uint32_t i = 0; i < range.count; ++i) {
            collect_lifecycle_type(layout, program.vars[range.begin + i].type,
                                   visited, true, true, methods, tags);
        }
    };
    scan_vars(method.params);
    scan_vars(method.locals);
}

// W23b：窗口工程里，非类生命周期方法的序言会幂等构造全局/程序集容器
// （method_codegen 的 emit_global_struct_initializers），启动方法还会
// 构造定长数组并在安全时析构。这些构造/析构调用的类生命周期方法不在
// AST 调用图里；只按“方法局部类变量”收集会把它们裁掉，codegen 随后报
// "class lifecycle method ... is not emitted" 并把整个方法降级为空实现。
// 全局容器对所有方法相同，预先收集一次，避免逐方法重复扫描数据布局。
// 模块 init 片段是否需要发射：定长数组、结构、类全局变量会产生字节；
// C90-2 起动态数组也在 init 片段分配空块头（ECL 启动桩 `MAlloc` + 空维头，
// b90-module-init.md §2.2），因此同样需要片段。标量由 loader 清零，无需
// 运行期代码。ECL 无此类全局时启动桩不出现 init 片段调用。
bool data_layout_has_global_initializers(const ProgramDataLayout& layout) {
    for (const DataVariable& data : layout.variables) {
        if (data.suppress_lifecycle) continue;
        if (data.is_array) return true;
        if (data.is_struct || data.is_class) return true;
    }
    return false;
}

// B104/T5：LinkImage DLL 的 detach cleanup 片段是否需要发射。判据必须与
// emit_global_cleanup_in_order 一致：数组（含动态）、结构、类、`对象`、
// `变体型` 全局都有需要释放的运行期状态。注意不能直接复用上面的
// data_layout_has_global_initializers：`对象`/`变体型` 的启动构造仍由
// 启动方法内联完成，若扩大 init 判据会改变既有 exe/模块产物字节。
bool data_layout_has_global_cleanup(const ProgramDataLayout& layout) {
    for (const DataVariable& data : layout.variables) {
        if (data.suppress_lifecycle) continue;
        if (data.is_array || data.is_struct || data.is_class ||
            data.type == ValueType::Object ||
            data.type == ValueType::Variant) {
            return true;
        }
    }
    return false;
}

void collect_global_container_deps(const ProgramDataLayout& layout,
                                   const UserMethodTable& methods,
                                   std::vector<std::uint32_t>& ctor_tags,
                                   std::vector<std::uint32_t>& dtor_tags,
                                   std::vector<std::uint32_t>& array_ctor_tags,
                                   std::vector<std::uint32_t>& array_dtor_tags,
                                   bool include_dynamic_array_dtor) {
    std::unordered_set<std::uint32_t> visited_ctor;
    std::unordered_set<std::uint32_t> visited_dtor;
    std::unordered_set<std::uint32_t> visited_array_ctor;
    std::unordered_set<std::uint32_t> visited_array_dtor;
    for (const DataVariable& data : layout.variables) {
        if (data.is_struct || data.is_class) {
            collect_lifecycle_type(layout, data.type_code, visited_ctor, true,
                                   false, methods, ctor_tags);
            collect_lifecycle_type(layout, data.type_code, visited_dtor, false,
                                   true, methods, dtor_tags);
        } else if (data.is_array) {
            // 动态数组不在启动期构造元素（只分配空块头），但模块清理
            // 片段仍可能按运行期块内容析构元素，故只补析构 TAG。
            if (!data.is_dynamic) {
                collect_lifecycle_type(layout, data.type_code,
                                       visited_array_ctor, true, false, methods,
                                       array_ctor_tags);
            }
            if (!data.is_dynamic || include_dynamic_array_dtor) {
                collect_lifecycle_type(layout, data.type_code,
                                       visited_array_dtor, false, true, methods,
                                       array_dtor_tags);
            }
        }
    }
}

// W20c2b：若 target 是类方法，把它在所有派生类里的 most-derived 覆盖加入
// 调用图，确保虚派发 thunk/分支引用的方法符号都已发射。
void collect_virtual_overrides(const ast::Program& program,
                               const ProgramDataLayout& layout,
                               std::uint32_t target_index,
                               std::vector<std::uint32_t>& tags) {
    if (target_index >= program.methods.size()) return;
    const ast::Method& method = program.methods[target_index];
    const std::string_view name = ast::string_at(program, method.name);
    // 构造/析构链由 collect_class_deps 单独处理，避免无谓扩散。
    if (name == "_初始化" || name == "_销毁") return;
    const ClassLayout* owner = layout.find_class(method.owner);
    if (owner == nullptr) return;
    for (const ClassLayout& candidate : layout.classes) {
        if (!candidate.derived_from(owner->type_code)) continue;
        const auto effective = candidate.virtual_methods.find(method.name);
        if (effective == candidate.virtual_methods.end()) continue;
        if (std::find(tags.begin(), tags.end(), effective->second) ==
            tags.end()) {
            tags.push_back(effective->second);
        }
    }
}

// W23a：判断方法体内是否直接出现“载入窗口”命令（Core TAG 200）。
// 只看语法树，不做跨方法分析；找不到时由窗口启动包装兜底。
bool stmt_has_load_win(const ast::Program& program, ast::StmtId id,
                       std::uint32_t depth);

bool expr_has_load_win(const ast::Program& program, ast::ExprId id,
                       std::uint32_t depth) {
    if (id == 0 || depth > kMaxDepth) return false;
    const ast::Expr* expr = ast::expr_at(program, id);
    if (expr == nullptr) return false;
    if (expr->kind == ast::ExprKind::CallExpr) {
        const ast::Ref* ref = ast::ref_at(program, expr->ref);
        if (ref != nullptr && ref->kind == ast::RefKind::Core &&
            ref->tag == kLoadWinCommandTag) {
            return true;
        }
    }
    if (expr_has_load_win(program, expr->expr_a, depth + 1)) return true;
    if (expr_has_load_win(program, expr->expr_b, depth + 1)) return true;
    if (expr->kids.begin + expr->kids.count >
        program.arena.expr_children.size()) {
        return false;
    }
    for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
        if (expr_has_load_win(program,
                              program.arena.expr_children[expr->kids.begin + i],
                              depth + 1)) {
            return true;
        }
    }
    return false;
}

bool stmt_range_has_load_win(const ast::Program& program, ast::Range range,
                             std::uint32_t depth) {
    if (range.begin + range.count > program.arena.stmt_children.size()) {
        return false;
    }
    for (std::uint32_t i = 0; i < range.count; ++i) {
        if (stmt_has_load_win(program,
                              program.arena.stmt_children[range.begin + i],
                              depth + 1)) {
            return true;
        }
    }
    return false;
}

bool expr_range_has_load_win(const ast::Program& program, ast::Range range,
                             std::uint32_t depth) {
    if (range.begin + range.count > program.arena.expr_children.size()) {
        return false;
    }
    for (std::uint32_t i = 0; i < range.count; ++i) {
        if (expr_has_load_win(program,
                              program.arena.expr_children[range.begin + i],
                              depth + 1)) {
            return true;
        }
    }
    return false;
}

bool stmt_has_load_win(const ast::Program& program, ast::StmtId id,
                       std::uint32_t depth) {
    if (id == 0 || depth > kMaxDepth) return false;
    const ast::Stmt* stmt = ast::stmt_at(program, id);
    if (stmt == nullptr) return false;
    if (stmt->kind == ast::StmtKind::CallStmt) {
        const ast::Ref* ref = ast::ref_at(program, stmt->ref);
        if (ref != nullptr && ref->kind == ast::RefKind::Core &&
            ref->tag == kLoadWinCommandTag) {
            return true;
        }
    }
    if (expr_has_load_win(program, stmt->expr_a, depth + 1)) return true;
    if (expr_has_load_win(program, stmt->expr_b, depth + 1)) return true;
    switch (stmt->kind) {
        case ast::StmtKind::Block:
        case ast::StmtKind::Empty:
        case ast::StmtKind::Comment:
            return stmt_range_has_load_win(program, stmt->kids, depth);
        case ast::StmtKind::CallStmt:
            return expr_range_has_load_win(program, stmt->kids, depth) ||
                   stmt_range_has_load_win(program, stmt->kids2, depth);
        case ast::StmtKind::Assign:
            return {};
        case ast::StmtKind::AssignChain:
            return expr_range_has_load_win(program, stmt->kids, depth);
        case ast::StmtKind::Return:
            return {};
        case ast::StmtKind::If:
        case ast::StmtKind::IfTrue:
            return expr_range_has_load_win(program, stmt->kids, depth) ||
                   stmt_range_has_load_win(program, stmt->kids2, depth) ||
                   stmt_range_has_load_win(program, stmt->kids3, depth);
        case ast::StmtKind::Judge: {
            if (expr_range_has_load_win(program, stmt->kids, depth)) {
                return true;
            }
            if (stmt_range_has_load_win(program, stmt->kids3, depth)) {
                return true;
            }
            if (stmt->kids2.begin + stmt->kids2.count >
                program.arena.cases.size()) {
                return false;
            }
            for (std::uint32_t i = 0; i < stmt->kids2.count; ++i) {
                const ast::Case& item =
                    program.arena.cases[stmt->kids2.begin + i];
                if (expr_range_has_load_win(program, item.cond, depth) ||
                    stmt_range_has_load_win(program, item.body, depth)) {
                    return true;
                }
            }
            return false;
        }
        case ast::StmtKind::Loop:
            return expr_range_has_load_win(program, stmt->kids, depth) ||
                   stmt_range_has_load_win(program, stmt->kids2, depth) ||
                   expr_range_has_load_win(program, stmt->kids3, depth);
        case ast::StmtKind::Break:
        case ast::StmtKind::Continue:
        case ast::StmtKind::RawStmt:
        case ast::StmtKind::TextCode:
            return false;
    }
    return false;
}

// W20c2：判断“载入 (窗口, 父窗口, 是否模态)”的第三实参。
// 省略实参或字面量真 = 模态（LoadWin 返回时消息循环已结束，启动方法
// 尾声析构全局对象安全）；字面量假 = 非模态（返回后 _EStartup 才进入
// 消息循环，此时不能提前析构）；其它表达式无法静态判定，按不安全处理。
bool load_win_args_are_modal(const ast::Program& program, ast::Range args) {
    if (args.count < 3) return true;  // 缺省第三实参 = 模态（ECL 默认值）
    const std::uint32_t index = args.begin + 2;
    if (index >= program.arena.expr_children.size()) return false;
    const ast::Expr* arg =
        ast::expr_at(program, program.arena.expr_children[index]);
    if (arg == nullptr) return true;  // 空参 = 缺省 = 模态
    if (arg->kind != ast::ExprKind::Literal) return false;
    switch (static_cast<ast::LitKind>(arg->lit_kind)) {
        case ast::LitKind::Empty:
            return true;
        case ast::LitKind::Bool:
        case ast::LitKind::Int:
            return arg->value != 0;
        default:
            return false;
    }
}

struct LoadWinModality {
    bool found = false;
    bool all_modal = true;
};

bool stmt_load_win_modality(const ast::Program& program, ast::StmtId id,
                            std::uint32_t depth, LoadWinModality& out);
bool expr_load_win_modality(const ast::Program& program, ast::ExprId id,
                            std::uint32_t depth, LoadWinModality& out);
bool stmt_range_load_win_modality(const ast::Program& program,
                                  ast::Range range, std::uint32_t depth,
                                  LoadWinModality& out) {
    if (range.begin + range.count > program.arena.stmt_children.size()) {
        return false;
    }
    bool changed = false;
    for (std::uint32_t i = 0; i < range.count; ++i) {
        changed |= stmt_load_win_modality(
            program, program.arena.stmt_children[range.begin + i], depth + 1,
            out);
    }
    return changed;
}
bool expr_range_load_win_modality(const ast::Program& program,
                                  ast::Range range, std::uint32_t depth,
                                  LoadWinModality& out) {
    if (range.begin + range.count > program.arena.expr_children.size()) {
        return false;
    }
    bool changed = false;
    for (std::uint32_t i = 0; i < range.count; ++i) {
        changed |= expr_load_win_modality(
            program, program.arena.expr_children[range.begin + i], depth + 1,
            out);
    }
    return changed;
}
bool expr_load_win_modality(const ast::Program& program, ast::ExprId id,
                            std::uint32_t depth, LoadWinModality& out) {
    if (id == 0 || depth > kMaxDepth) return false;
    const ast::Expr* expr = ast::expr_at(program, id);
    if (expr == nullptr) return false;
    bool changed = false;
    if (expr->kind == ast::ExprKind::CallExpr) {
        const ast::Ref* ref = ast::ref_at(program, expr->ref);
        if (ref != nullptr && ref->kind == ast::RefKind::Core &&
            ref->tag == kLoadWinCommandTag) {
            out.found = true;
            changed = true;
            if (!load_win_args_are_modal(program, expr->kids)) {
                out.all_modal = false;
            }
        }
    }
    changed |= expr_load_win_modality(program, expr->expr_a, depth + 1, out);
    changed |= expr_load_win_modality(program, expr->expr_b, depth + 1, out);
    changed |=
        expr_range_load_win_modality(program, expr->kids, depth, out);
    return changed;
}
bool stmt_load_win_modality(const ast::Program& program, ast::StmtId id,
                            std::uint32_t depth, LoadWinModality& out) {
    if (id == 0 || depth > kMaxDepth) return false;
    const ast::Stmt* stmt = ast::stmt_at(program, id);
    if (stmt == nullptr) return false;
    bool changed = false;
    if (stmt->kind == ast::StmtKind::CallStmt) {
        const ast::Ref* ref = ast::ref_at(program, stmt->ref);
        if (ref != nullptr && ref->kind == ast::RefKind::Core &&
            ref->tag == kLoadWinCommandTag) {
            out.found = true;
            changed = true;
            if (!load_win_args_are_modal(program, stmt->kids)) {
                out.all_modal = false;
            }
        }
    }
    changed |= expr_load_win_modality(program, stmt->expr_a, depth + 1, out);
    changed |= expr_load_win_modality(program, stmt->expr_b, depth + 1, out);
    switch (stmt->kind) {
        case ast::StmtKind::Block:
        case ast::StmtKind::Empty:
        case ast::StmtKind::Comment:
            changed |= stmt_range_load_win_modality(program, stmt->kids, depth,
                                                    out);
            break;
        case ast::StmtKind::CallStmt:
        case ast::StmtKind::AssignChain:
            changed |= expr_range_load_win_modality(program, stmt->kids, depth,
                                                    out);
            changed |= stmt_range_load_win_modality(program, stmt->kids2,
                                                    depth, out);
            break;
        case ast::StmtKind::Assign:
        case ast::StmtKind::Return:
            break;
        case ast::StmtKind::If:
        case ast::StmtKind::IfTrue:
            changed |= expr_range_load_win_modality(program, stmt->kids, depth,
                                                    out);
            changed |= stmt_range_load_win_modality(program, stmt->kids2,
                                                    depth, out);
            changed |= stmt_range_load_win_modality(program, stmt->kids3,
                                                    depth, out);
            break;
        case ast::StmtKind::Judge:
            changed |= expr_range_load_win_modality(program, stmt->kids, depth,
                                                    out);
            changed |= stmt_range_load_win_modality(program, stmt->kids3,
                                                    depth, out);
            if (stmt->kids2.begin + stmt->kids2.count <=
                program.arena.cases.size()) {
                for (std::uint32_t i = 0; i < stmt->kids2.count; ++i) {
                    const ast::Case& item =
                        program.arena.cases[stmt->kids2.begin + i];
                    changed |= expr_range_load_win_modality(
                        program, item.cond, depth, out);
                    changed |= stmt_range_load_win_modality(
                        program, item.body, depth, out);
                }
            }
            break;
        case ast::StmtKind::Loop:
            changed |= expr_range_load_win_modality(program, stmt->kids, depth,
                                                    out);
            changed |= stmt_range_load_win_modality(program, stmt->kids2,
                                                    depth, out);
            changed |= expr_range_load_win_modality(program, stmt->kids3,
                                                    depth, out);
            break;
        case ast::StmtKind::Break:
        case ast::StmtKind::Continue:
        case ast::StmtKind::RawStmt:
        case ast::StmtKind::TextCode:
            break;
    }
    return changed;
}

void write_u32(std::vector<std::uint8_t>& data, std::size_t offset,
               std::uint32_t value) {
    data[offset] = static_cast<std::uint8_t>(value & 0xFF);
    data[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    data[offset + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    data[offset + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
}

std::uint32_t read_u32(const std::vector<std::uint8_t>& data,
                       std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

}  // namespace

namespace {

// R15-11：是否存在显式 `_启动子程序`。窗口工程没有它时不能把任意用户
// 方法（如第一个事件方法）当作启动方法。无下划线的 `启动子程序` 只是
// 普通方法（ECL 实测），不再作为别名。
bool has_explicit_startup_method(const ast::Program& program) {
    for (const ast::Method& method : program.methods) {
        if (method_name_is(program, method, "_启动子程序")) return true;
    }
    return false;
}

// ---------- 批 61：raw-ret 方法识别 ----------
//
// 用户方法顶部末尾的 `置入代码` 若自带 `ret` / `ret imm16`，返回时由被调方
// 弹掉实参帧；COFF 调用方（cdecl）不得再 `add esp,N`，否则 ESP 每次上漂。
// ECL 用户方法本身是 callee-clean（方法尾声 `ret N`），源码里的 raw `ret N`
// 与 ECL 语义一致。这里只在方法表构建期为每个方法扫描一次顶层尾部。

constexpr std::uint32_t kNoRawRetCleanup = 0xFFFFFFFFu;
constexpr std::uint32_t kInlineMachineCodeTag = 656u;  // krnln 置入代码

// `置入代码` 实参字节取值口径与 codegen::machine_code_bytes /
// LinkPlanBuilder::inline_asm_bytes 一致：数组字面量或字节集常量；
// 其余实参在 codegen 中是 no-op（不发射字节）。
bool inline_asm_stmt_bytes(
    const ast::Program& program, const ast::Stmt& stmt,
    const std::unordered_map<std::uint32_t, const ast::ConstDecl*>& consts,
    std::vector<std::uint8_t>& out) {
    out.clear();
    if (stmt.kids.count == 0 ||
        stmt.kids.begin >= program.arena.expr_children.size()) {
        return false;
    }
    const ast::Expr* expr = ast::expr_at(
        program, program.arena.expr_children[stmt.kids.begin]);
    if (expr == nullptr) return false;
    if (expr->kind == ast::ExprKind::Array) {
        if (expr->kids.begin + expr->kids.count >
            program.arena.expr_children.size()) {
            return false;
        }
        for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
            const ast::Expr* element = ast::expr_at(
                program, program.arena.expr_children[expr->kids.begin + i]);
            if (element == nullptr ||
                element->kind != ast::ExprKind::Literal) {
                return false;
            }
            const auto kind = static_cast<ast::LitKind>(element->lit_kind);
            if (kind == ast::LitKind::Double) {
                double number = 0.0;
                std::memcpy(&number, &element->value, sizeof(number));
                out.push_back(static_cast<std::uint8_t>(
                    static_cast<std::int64_t>(number)));
                continue;
            }
            if (kind != ast::LitKind::Int && kind != ast::LitKind::Bool) {
                return false;
            }
            out.push_back(static_cast<std::uint8_t>(element->value & 0xFFu));
        }
        return true;
    }
    if (expr->kind != ast::ExprKind::Literal ||
        static_cast<ast::LitKind>(expr->lit_kind) != ast::LitKind::ByteSet) {
        return true;  // 非字节集实参：codegen 不发射字节。
    }
    const ast::Ref* ref = ast::ref_at(program, expr->ref);
    if (ref == nullptr) return false;
    const auto found = consts.find(ref->tag);
    if (found == consts.end() || found->second == nullptr) return false;
    const ast::ConstDecl& decl = *found->second;
    if (decl.bytes.count == 0 ||
        decl.bytes.begin + decl.bytes.count > program.arena.blobs.size()) {
        return false;
    }
    out.assign(program.arena.blobs.begin() + decl.bytes.begin,
               program.arena.blobs.begin() + decl.bytes.begin +
                   decl.bytes.count);
    return true;
}

bool stmt_is_inline_machine_code(const ast::Program& program,
                                 const ast::Stmt& stmt) {
    if (stmt.kind != ast::StmtKind::CallStmt) return false;
    const ast::Ref* ref = ast::ref_at(program, stmt.ref);
    return ref != nullptr && ref->bound != 0 &&
           ref->kind == ast::RefKind::Core &&
           ref->tag == kInlineMachineCodeTag;
}

// 返回被调方 `ret N` 已清理的字节数；非 raw-ret 方法返回
// kNoRawRetCleanup。只识别**直线末尾返回**：尾随 Return/Empty/Comment 之外
// 的最后一个可执行语句必须是连续的 `置入代码` 序列，且序列之前的顶层语句
// 不得含 Return/分支/循环/原始语句（早退路径不一定经过末尾 raw ret）。
std::uint32_t user_method_raw_ret_cleanup(
    const ast::Program& program, const ast::Method& method,
    const std::unordered_map<std::uint32_t, const ast::ConstDecl*>& consts) {
    const ast::Stmt* body = ast::stmt_at(program, method.body);
    if (body == nullptr || body->kind != ast::StmtKind::Block) {
        return kNoRawRetCleanup;
    }
    const auto& children = program.arena.stmt_children;
    if (body->kids.begin + body->kids.count > children.size()) {
        return kNoRawRetCleanup;
    }
    const auto stmt_child = [&](std::uint32_t index) -> const ast::Stmt* {
        return ast::stmt_at(program, children[body->kids.begin + index]);
    };
    // 1) 跳过尾随 Return/Empty/Comment，定位最后一个可执行语句。
    std::uint32_t last = body->kids.count;
    while (last > 0) {
        const ast::Stmt* stmt = stmt_child(last - 1);
        if (stmt == nullptr) return kNoRawRetCleanup;
        if (stmt->kind == ast::StmtKind::Return ||
            stmt->kind == ast::StmtKind::Empty ||
            stmt->kind == ast::StmtKind::Comment) {
            --last;
            continue;
        }
        break;
    }
    if (last == 0) return kNoRawRetCleanup;
    const ast::Stmt* tail = stmt_child(last - 1);
    if (tail == nullptr || !stmt_is_inline_machine_code(program, *tail)) {
        return kNoRawRetCleanup;
    }
    // 2) 向前收集连续的 `置入代码` 语句（大字节序列可能拆成多条）。
    std::uint32_t first = last - 1;
    while (first > 0) {
        const ast::Stmt* stmt = stmt_child(first - 1);
        if (stmt == nullptr || !stmt_is_inline_machine_code(program, *stmt)) {
            break;
        }
        --first;
    }
    // 3) 直线性：序列之前的顶层语句只能是顺序执行的简单语句。
    for (std::uint32_t i = 0; i < first; ++i) {
        const ast::Stmt* stmt = stmt_child(i);
        if (stmt == nullptr) return kNoRawRetCleanup;
        switch (stmt->kind) {
            case ast::StmtKind::Empty:
            case ast::StmtKind::Comment:
            case ast::StmtKind::CallStmt:
            case ast::StmtKind::Assign:
            case ast::StmtKind::AssignChain:
                break;
            default:
                // Return/Break/Continue/If/IfTrue/Judge/Loop/RawStmt/
                // TextCode/Block：存在不经过末尾 raw ret 的路径。
                return kNoRawRetCleanup;
        }
    }
    // 4) 按源序拼接字节并只看尾部返回指令。
    std::vector<std::uint8_t> bytes;
    for (std::uint32_t i = first; i < last; ++i) {
        const ast::Stmt* stmt = stmt_child(i);
        if (stmt == nullptr) return kNoRawRetCleanup;
        std::vector<std::uint8_t> part;
        if (!inline_asm_stmt_bytes(program, *stmt, consts, part)) {
            return kNoRawRetCleanup;
        }
        bytes.insert(bytes.end(), part.begin(), part.end());
    }
    if (bytes.empty()) return kNoRawRetCleanup;
    if (bytes.back() == 0xC3) return 0;  // ret
    if (bytes.size() >= 3 && bytes[bytes.size() - 3] == 0xC2) {
        return static_cast<std::uint32_t>(bytes[bytes.size() - 2]) |
               (static_cast<std::uint32_t>(bytes.back()) << 8);  // ret imm16
    }
    return kNoRawRetCleanup;
}

// 批 100：全方法体 raw-ret 扫描。批 61 的 user_method_raw_ret_cleanup 只认
// 顶层直线末尾；分支/循环/判断体里的 `置入代码` raw `ret N` 会漏标，导致
// COFF 调用点仍按 cdecl `add esp,N` 双重清栈（ECL 对普通子程序统一
// callee-clean：方法尾声与 raw 分支都是 `ret N`）。这里按语句块流式遍历，
// 记录每个 raw 出口的清理字节，供方法表决定“整方法 callee-clean”。
// 复杂度 O(方法体节点数)，与已有 collect_stmt_calls 等遍历同阶。
struct RawRetScan {
    bool found = false;
    bool uniform = true;
    std::uint32_t cleanup = 0;
    std::uint32_t conflicting = 0;  // 首个与 cleanup 不同的出口值
    // 只统计不同清理值的个数（封顶 3）：1/2 用于区分“恰好两个值”。
    std::uint32_t distinct = 0;
    // B139：同一语句表内两个内联机器码段仅被注释/空语句分隔（直线相邻），
    // 尾部 `ret N` 却不同。此类第二段常是被第一段 `call` 到达的内部辅助
    // 块（其 `ret M` 返回调用点，不是方法出口），ECL 视作一段连续代码。
    bool internal_helper_conflict = false;
};

void note_raw_ret_cleanup(RawRetScan& scan, std::uint32_t cleanup) {
    if (!scan.found) {
        scan.found = true;
        scan.cleanup = cleanup;
        scan.distinct = 1;
        return;
    }
    if (cleanup == scan.cleanup) return;
    if (scan.uniform) {
        scan.uniform = false;
        scan.conflicting = cleanup;
        scan.distinct = 2;
        return;
    }
    if (cleanup != scan.conflicting) scan.distinct = 3;  // >2 个不同值
}

// 字节序列以 `C3` 或 `C2 iw` 结尾时返回其弹出的字节数。实参帧槽宽恒为
// 4B 的整数倍（文本/参考/数组 4B、双精度/长整数 8B、可空再 +4B），因此
// 对 `C2 iw` 额外要求 iw 按 4 对齐：排除把 `mov r32,imm32` 的立即数字节
// （如 B8 xx C2 yy zz 结尾）误判为 raw ret。误判为 `C3`（N=0）时尾声与
// 调用点的清理量都不变，属无损。
bool trailing_raw_ret_cleanup(const std::vector<std::uint8_t>& bytes,
                              std::uint32_t* cleanup) {
    if (bytes.empty()) return false;
    if (bytes.back() == 0xC3) {
        *cleanup = 0;
        return true;
    }
    if (bytes.size() >= 3 && bytes[bytes.size() - 3] == 0xC2) {
        const std::uint32_t value =
            static_cast<std::uint32_t>(bytes[bytes.size() - 2]) |
            (static_cast<std::uint32_t>(bytes.back()) << 8);
        if ((value & 3u) != 0) return false;
        *cleanup = value;
        return true;
    }
    return false;
}

void scan_raw_ret_stmt_range(
    const ast::Program& program, ast::Range range,
    const std::unordered_map<std::uint32_t, const ast::ConstDecl*>& consts,
    RawRetScan& scan, std::uint32_t depth) {
    if (depth > kMaxDepth) return;
    const auto& children = program.arena.stmt_children;
    if (range.begin + range.count > children.size()) return;
    // B139：同一语句表内仅被注释/空语句分隔的两段内联机器码在产物里仍是
    // 连续字节（注释不产生代码）；记录上一段尾部 raw ret，供辅助块判定。
    bool prev_run_present = false;
    std::uint32_t prev_run_cleanup = 0;
    std::uint32_t i = 0;
    while (i < range.count) {
        const ast::Stmt* stmt =
            ast::stmt_at(program, children[range.begin + i]);
        if (stmt == nullptr) {
            prev_run_present = false;
            ++i;
            continue;
        }
        if (stmt_is_inline_machine_code(program, *stmt)) {
            // 连续的 `置入代码` 视作同一段机器码，只检查拼接后的尾部：
            // 与批 61 顶层检测同口径。段中间的 `ret`（后续字节不可达）
            // 不单独计入——否则会把模块预编译体里 `ret; ret N` 这类
            // 死代码误判成混合出口（edge.ec 实测）。分支/循环体是独立的
            // 语句区间，各自成段，raw ret 仍在段尾被捕获。
            std::vector<std::uint8_t> run;
            bool readable = true;
            std::uint32_t j = i;
            while (j < range.count) {
                const ast::Stmt* item =
                    ast::stmt_at(program, children[range.begin + j]);
                if (item == nullptr ||
                    !stmt_is_inline_machine_code(program, *item)) {
                    break;
                }
                std::vector<std::uint8_t> part;
                if (!inline_asm_stmt_bytes(program, *item, consts, part)) {
                    readable = false;
                } else {
                    run.insert(run.end(), part.begin(), part.end());
                }
                ++j;
            }
            if (readable) {
                std::uint32_t cleanup = 0;
                if (trailing_raw_ret_cleanup(run, &cleanup)) {
                    // 与上一段直线相邻（中间只有注释/空语句）且清理值不同：
                    // 后一段很可能是前一段 `call` 到达的内部辅助块。
                    if (prev_run_present && cleanup != prev_run_cleanup) {
                        scan.internal_helper_conflict = true;
                    }
                    note_raw_ret_cleanup(scan, cleanup);
                    prev_run_present = true;
                    prev_run_cleanup = cleanup;
                } else {
                    prev_run_present = false;
                }
            } else {
                prev_run_present = false;
            }
            i = j;
            continue;
        }
        if (stmt->kind == ast::StmtKind::Comment ||
            stmt->kind == ast::StmtKind::Empty) {
            ++i;  // 注释/空语句不产生代码，不打断直线相邻判定。
            continue;
        }
        // 其它语句（赋值/调用/分支/循环等）：控制流边界，重置相邻判定。
        prev_run_present = false;
        // Block / If / IfTrue / Judge / Loop 的子语句区间；Judge 的后续
        // 分支在 arena.cases 里（Case.body 是语句区间）。
        ast::for_each_stmt_child_list(
            *stmt, [&](const ast::Range& child, ast::ChildList list) {
                if (list == ast::ChildList::Stmt) {
                    scan_raw_ret_stmt_range(program, child, consts, scan,
                                            depth + 1);
                } else if (list == ast::ChildList::Case) {
                    if (child.begin + child.count >
                        program.arena.cases.size()) {
                        return;
                    }
                    for (std::uint32_t k = 0; k < child.count; ++k) {
                        scan_raw_ret_stmt_range(
                            program,
                            program.arena.cases[child.begin + k].body, consts,
                            scan, depth + 1);
                    }
                }
            });
        ++i;
    }
}

RawRetScan scan_method_raw_ret(
    const ast::Program& program, const ast::Method& method,
    const std::unordered_map<std::uint32_t, const ast::ConstDecl*>& consts) {
    RawRetScan scan;
    const ast::Stmt* body = ast::stmt_at(program, method.body);
    if (body == nullptr || body->kind != ast::StmtKind::Block) return scan;
    scan_raw_ret_stmt_range(program, body->kids, consts, scan, 0);
    return scan;
}

}  // namespace

common::Result<std::uint32_t> find_startup_method(
    const ast::Program& program) {
    if (program.methods.empty()) {
        return common::Status::failure(
            "codegen: program has no methods to emit");
    }
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        if (method_name_is(program, program.methods[i], "_启动子程序")) {
            return static_cast<std::uint32_t>(i);
        }
    }
    // 正常路径（exe/ec/epk）已在 CLI 前置校验入口；这里的首方法兜底只供
    // 模块内部代码生成（无进程入口）使用。
    return std::uint32_t{0};
}

common::Result<ProgramObject> generate_program_object(
    const ast::Program& program, const ProgramObjectOptions& options) {
    // R15-10：codegen 分项耗时（仅 ECXX_STAGE_TRACE）。
    const bool cg_trace = std::getenv("ECXX_STAGE_TRACE") != nullptr;
    auto cg_clock = std::chrono::steady_clock::now();
    const auto cg_phase = [&cg_clock, cg_trace](const char* name) {
        if (!cg_trace) return;
        const auto now = std::chrono::steady_clock::now();
        std::fprintf(stderr, "stage-trace: codegen-phase %s %.1fms\n", name,
                     std::chrono::duration<double, std::milli>(now - cg_clock)
                         .count());
        cg_clock = now;
    };
    trace_peak_memory("codegen.entry");
    // W23a 兜底：复杂启动代码无法编译时，只发射“载入窗口”包装，
    // 保证窗口工程仍能启动并显示第一个窗口（事件/控件留 W23b）。
    const bool window_launch =
        options.window_image != nullptr && options.window_image->has_window;
    if (window_launch && options.window_backend == nullptr) {
        return common::Status::failure(
            "codegen: window project requires window_backend");
    }
    std::uint32_t method_index = 0;
    // R15-11：窗口工程无显式启动方法时使用合成空启动（ecode 只含模态
    // LoadWin 包装），不得把任意用户方法当作 `_启动子程序`。
    bool synthetic_startup = false;
    if (options.startup_tag != 0) {
        bool found = false;
        for (std::size_t i = 0; i < program.methods.size(); ++i) {
            if (program.methods[i].tag == options.startup_tag) {
                method_index = static_cast<std::uint32_t>(i);
                found = true;
                break;
            }
        }
        if (!found) {
            return common::Status::failure(
                "codegen: startup method tag not found");
        }
    } else if (window_launch && !options.link_image_module &&
               !has_explicit_startup_method(program)) {
        synthetic_startup = true;
    } else {
        auto selected = find_startup_method(program);
        if (!selected.ok()) return selected.status();
        method_index = selected.value();
    }

    // W34：LinkPlan 非空时只给可达变量分配数据区；结构与类布局仍用完整
    // 声明（Codegen 的成员偏移必须与可达代码一致）。
    const std::unordered_set<std::uint32_t>* keep_data_vars =
        options.link_plan != nullptr ? &options.link_plan->keep_data_vars
                                     : nullptr;
    // C25-1：只在发布期死分支出现的静态局部照常放置数据槽，但不参与
    // 启动构造/退出清理。
    const std::unordered_set<std::uint32_t>* suppress_lifecycle =
        options.link_plan != nullptr
            ? &options.link_plan->suppress_lifecycle_data_vars
            : nullptr;
    auto data_layout =
        build_program_data_layout(program, keep_data_vars, suppress_lifecycle);
    if (!data_layout.ok()) return data_layout.status();
    trace_peak_memory("codegen.data_layout");
    cg_phase("data-layout");

    // W20d：先建立全工程方法表，再按调用图收集可达方法。
    UserMethodTable methods;
    methods.methods.resize(program.methods.size());
    methods.by_tag.reserve(program.methods.size() * 2 + 1);
    // 批 61：`置入代码` 字节集常量的 TAG → 声明（每工程建表一次）。
    std::unordered_map<std::uint32_t, const ast::ConstDecl*> consts_by_tag;
    consts_by_tag.reserve(program.consts.size() * 2 + 1);
    for (const ast::ConstDecl& decl : program.consts) {
        if (decl.tag != 0) consts_by_tag.emplace(decl.tag, &decl);
    }
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        const ast::Method& method = program.methods[i];
        UserMethodTarget& target = methods.methods[i];
        target.tag = method.tag;
        target.index = static_cast<std::uint32_t>(i);
        target.params = method.params;
        target.ret_type = method.ret_type;
        target.name = std::string(ast::string_at(program, method.name));
        target.symbol = std::string(kMethodSymbolPrefix);
        target.symbol += std::to_string(i);
        std::uint32_t tail_cleanup =
            user_method_raw_ret_cleanup(program, method, consts_by_tag);
        RawRetScan scan = scan_method_raw_ret(program, method, consts_by_tag);
        bool internal_helper = false;
        if (scan.found && !scan.uniform) {
            // B139：ECL 把“仅注释/空语句分隔的两段内联机器码”视作一段连续
            // 代码：第一段末尾的 `ret N`（N = 声明形参帧）是方法出口，第二段
            // 是被第一段 `call` 到达的内部辅助块（其 `ret M` 只返回到调用
            // 点）。扫描把两段拆开、各自取尾部 ret，导致 N/M 冲突。
            // 若恰有两个不同值且其中之一等于声明形参帧，则方法清理字节取
            // 形参帧（ECL 普通子程序统一 callee-clean `ret 帧`）；否则仍是
            // 真正的出口冲突，保留硬错误。
            const std::uint32_t frame =
                subptr_thunk_info(program, data_layout.value(), method)
                    .external_bytes;
            if (scan.internal_helper_conflict && scan.distinct == 2 &&
                (frame == scan.cleanup || frame == scan.conflicting)) {
                scan.cleanup = frame;
                scan.uniform = true;
                internal_helper = true;
            } else {
                return common::Status::failure(
                    "codegen: 方法 \"" + target.name +
                    "\" 的 `置入代码` raw ret 清理字节不一致（" +
                    std::to_string(scan.cleanup) + " 与 " +
                    std::to_string(scan.conflicting) + "）");
            }
        }
        if (internal_helper) {
            // 直线尾部那段是辅助块，不是方法出口；按混合出口
            // （callee-clean，N = 形参帧）处理，普通尾声也发 `ret 帧`。
            tail_cleanup = kNoRawRetCleanup;
        }
        if (tail_cleanup != kNoRawRetCleanup) {
            if (scan.found && scan.cleanup != tail_cleanup) {
                return common::Status::failure(
                    "codegen: 方法 \"" + target.name +
                    "\" 的 raw ret 清理字节不一致（直线尾部 " +
                    std::to_string(tail_cleanup) + "，其它出口 " +
                    std::to_string(scan.cleanup) + "）");
            }
            target.raw_ret_cleanup = tail_cleanup;
        } else if (scan.found) {
            // 批 100：混合出口（raw ret 在分支/循环内，方法仍有普通
            // 尾声）。按 ECL 把整个方法切成 callee-clean：尾声发射
            // `ret N`（N = 各 raw 出口一致的清理字节），COFF 调用点不再
            // 为实参 `add esp,N`。纯尾部 raw-ret 方法走上面的旧路径，
            // 产物字节不变。
            target.raw_ret_cleanup = scan.cleanup;
            target.raw_ret_callee_clean = true;
        }
        // 批 68：含 `置入代码` 的 ALL 形参方法保持旧 4B 传参（手写机器码
        // 直接扫描 ECL 形参帧，如 edge 模块的 COM 派发器 `调用com`）。
        target.legacy_all_params =
            detail::method_has_all_param(program, method) &&
            detail::method_has_inline_machine_code(program, method);
        const auto inserted =
            methods.by_tag.emplace(method.tag, static_cast<std::size_t>(i));
        if (!inserted.second) {
            methods.duplicate_tags.emplace(method.tag,
                                           static_cast<std::uint32_t>(i));
        }
    }

    // W22：工程 DLL 命令表按 ecode 首次调用顺序收集（方法生成期间 intern）。
    DllCallTable dll_call_table;
    // P1.2/P1.3：一次编译内的会话级缓存；探测与正式发射共享，方法可复用
    // 库元数据、命令符号与表达式类型工作区（顺序路径串行使用）。
    CodegenSharedCache codegen_shared_cache;
    // C28-2：已保留的全局/程序集成员变量类型码进入 typeinfos（结构/类
    // 字段不收录：ECL 不为未引用类字段建表，test3 ECL OBJ 实测）。
    for (const DataVariable& variable : data_layout.value().variables) {
        // C34-1：模块私有全局（TAG 0x05xxxxxx）也要收录。直接模块导入时
        // ECL 会为其类型建 typeinfos 条目（私有 `变体型 gv` → 取对象类型
        // 输出 `变体型`）；DataVariable 已是裁剪后实际发射集，最坏只多一条
        // 无害名字条目。
        codegen_shared_cache.note_used_type(variable.type_code);
    }
    CodegenWorkspace codegen_workspace;
    MethodCodegenOptions codegen_options;
    codegen_options.skip_call_statements = options.skip_call_statements;
    codegen_options.shared_cache = &codegen_shared_cache;
    codegen_options.workspace = &codegen_workspace;
    // W35：link-image 调试通路用 kLinkImage 生成方法码
    // （`mov ebx,<cmd>; call [help+0xc]` / `mov eax,<index>; call [help+0x4]`）；
    // exe 路径保持 kCoff，字节不变。
    codegen_options.call_abi = options.export_link_image_data
                                   ? CallAbi::kLinkImage
                                   : CallAbi::kCoff;
    // CLASS-MODEL 2b-1/2b-4：COFF/exe 与 LinkImage/EPK 都把对象 `+0` 切到
    // vtable 身份。二者只是落地方式不同：
    //   * COFF：vtable 进独立数据节，槽 → stdcall thunk，DIR32 → ecode；
    //   * LinkImage：vtable 进 const 池，槽 → 裸方法 code 偏移（kind3），
    //     对象头/身份比较的 DIR32 → kind1（const 偏移）。
    // exe 路径的导出视图为 false，仍只走 COFF 分支，字节不变。
    codegen_options.class_model_vtable =
        (codegen_options.call_abi == CallAbi::kCoff ||
         options.export_link_image_data) &&
        class_model_vtable_enabled();
    codegen_options.epk_dispatch = options.epk_dispatch;
    codegen_options.epk_runtime_enabled = options.epk_runtime_enabled;
    codegen_options.static_library_short_names =
        options.static_library_short_names;
    codegen_options.link_image_libraries = options.link_image_libraries;
    codegen_options.link_image_export_tags = options.link_image_export_tags;
    codegen_options.user_methods = &methods;
    codegen_options.windows =
        options.windows.empty() ? nullptr : &options.windows;
    // D3-A：窗口工程（非模块）的非类生命周期方法序言原本对每条方法内联
    // 一份全局/程序集结构/类初始化块（W24a2 兜底，大样本 5,333×6.7KB）。
    // 改为共享幂等 helper：方法序言只发 `call rel32`，helper 由下方在全部
    // 方法码之后发射一次。只有确实存在结构/类全局时启用，无全局容器的
    // 窗口工程保持逐字节不变（内联路径本就发 0 字节）。
    bool has_global_struct_containers = false;
    if (!options.link_image_module && codegen_options.windows != nullptr) {
        for (const DataVariable& data : data_layout.value().variables) {
            if (data.suppress_lifecycle) continue;
            if (data.is_struct &&
                data_layout.value().find_struct(data.type_code) != nullptr) {
                has_global_struct_containers = true;
                break;
            }
            if (data.is_class &&
                data_layout.value().find_class(data.class_type) != nullptr) {
                has_global_struct_containers = true;
                break;
            }
        }
    }
    codegen_options.global_struct_init_helper = has_global_struct_containers;
    codegen_options.dynamic_libraries =
        options.dynamic_libraries.empty() ? nullptr
                                          : &options.dynamic_libraries;
    codegen_options.dll_calls = &dll_call_table;
    // W37-P0：调试版语义透传（probe_options 由本对象复制，自动继承）。
    codegen_options.debug_build = options.debug_build;
    codegen_options.debug_map = options.debug_map;
    codegen_options.debug_locations = options.debug_locations;
    // C10-3 / 批 101c：默认复刻 ECL；strict = 正确 ABI。
    codegen_options.strict_all_return = options.strict_all_return;
    // EPK/模块模式：启动方法与普通方法都不注入全局容器构造。
    codegen_options.module_mode = options.link_image_module;

    const std::size_t method_total = program.methods.size();
    std::vector<std::uint8_t> reachable(method_total, 0);
    std::vector<std::uint32_t> pending;
    if (!synthetic_startup && method_index >= method_total) {
        return common::Status::failure(
            "codegen: startup method index out of range");
    }
    // W20c2：窗口工程的全局析构时机。启动方法在以下两种情况返回时，
    // 消息循环已经结束，尾声可以安全析构全局类/结构/类元素数组：
    //   1) 启动方法不直接载入窗口：ecode 包装层先以模态方式载入窗口，
    //      返回后才调用启动方法；
    //   2) 启动方法内的“载入”全部为模态（省略第三实参或字面量真）。
    // 非模态/无法静态判定的载入在启动方法返回后才进入 _EStartup 的
    // MMessageLoop，此时提前析构会悬空，保持不接管（保守泄漏 + 警告）。
    bool startup_global_cleanup = true;
    bool window_cleanup_skipped = false;
    // B104/T5：只有确实存在需要清理的全局容器时才关闭启动方法内联析构，
    // 避免无全局的 DLL 仅因选项位产生多余 save/restore 字节（保持既有
    // 产物完全不变）。
    const bool link_image_dll_defer_cleanup =
        options.link_image_dll &&
        data_layout_has_global_cleanup(data_layout.value());
    if (window_launch && !synthetic_startup) {
        const bool loads_window = stmt_has_load_win(
            program, program.methods[method_index].body, 0);
        if (loads_window) {
            LoadWinModality modality;
            stmt_load_win_modality(program, program.methods[method_index].body,
                                   0, modality);
            startup_global_cleanup = modality.found && modality.all_modal;
            window_cleanup_skipped = !startup_global_cleanup;
        }
    }
    // 窗口工程先探测启动方法能否独立编译。只有“外部数据陈旧”允许降级为
    // 空桩（并继续发射事件方法闭包）；其余失败（实现缺口/未实现命令/
    // 未绑定/语法级失败）在此直接硬错误，ECL 同样不产出可运行空程序。
    bool startup_stubbed = false;
    if (window_launch && !synthetic_startup) {
        // 可达性尚未确定：探测期间所有用户方法都视为可发射，否则启动方法
        // 里任何对用户方法的调用都会被误判为 unreachable。
        for (UserMethodTarget& target : methods.methods) target.emitted = true;
        MethodCodegenOptions probe_options = codegen_options;
        probe_options.init_global_arrays = !options.link_image_module;
        probe_options.global_cleanup =
            !options.link_image_module && startup_global_cleanup;
        std::vector<std::string> probe_warnings;
        auto probe = generate_method_ex(program, program.methods[method_index],
                                        data_layout.value(), probe_options,
                                        &probe_warnings);
        if (!probe.ok()) {
            const std::string message = probe.status().message();
            if (!is_stale_external_data(message)) {
                const DegradeDiagnosis diagnosis = diagnose_degrade(message);
                return common::Status::failure(
                    message + " [窗口启动方法 \"" +
                    std::string(ast::string_at(
                        program, program.methods[method_index].name)) +
                    "\" TAG " + hex_tag(program.methods[method_index].tag) +
                    "；根因: " + diagnosis.cause + "；建议: " +
                    diagnosis.suggestion + "]");
            }
            startup_stubbed = true;
        }
    }
    if (options.link_plan != nullptr) {
        // W34：LinkPlan 已求出完整闭包；以它为种子。下面的 W20d 遍历继续
        // 运行作为兜底（正常应无新增），避免计划遗漏导致调用目标未发射。
        const LinkPlan& plan = *options.link_plan;
        if (plan.method_keep.size() != method_total) {
            return common::Status::failure(
                "codegen: link plan method set size mismatch");
        }
        if (!startup_stubbed) {
            for (std::size_t i = 0; i < method_total; ++i) {
                if (plan.method_keep[i] == 0) continue;
                reachable[i] = 1;
                pending.push_back(static_cast<std::uint32_t>(i));
            }
        }
        if (!synthetic_startup && reachable[method_index] == 0) {
            reachable[method_index] = 1;
            if (!startup_stubbed) pending.push_back(method_index);
        }
    } else if (!options.prune_methods) {
        // --no-prune：关闭裁剪，发射全部方法（启动方法仍排在最前）。
        for (std::size_t i = 0; i < method_total; ++i) {
            reachable[i] = 1;
            pending.push_back(static_cast<std::uint32_t>(i));
        }
    } else if (!synthetic_startup) {
        reachable[method_index] = 1;
        if (!startup_stubbed) pending.push_back(method_index);
    }
    // W23b：0x0A 事件方法即使未被启动代码调用也必须发射，否则 eform
    // 中的事件偏移无法回填（窗口创建完毕等事件不可触发）。
    const std::vector<std::uint32_t> no_event_methods;
    const std::vector<std::uint32_t>& event_method_tags =
        window_launch ? options.window_image->event_method_tags
                      : no_event_methods;
    for (const std::uint32_t event_tag : event_method_tags) {
        const auto found = methods.by_tag.find(event_tag);
        if (found == methods.by_tag.end()) {
            return common::Status::failure(
                "codegen: window event method tag not found: " +
                std::to_string(event_tag));
        }
        if (methods.duplicate_tags.find(event_tag) !=
            methods.duplicate_tags.end()) {
            return common::Status::failure(
                "codegen: ambiguous window event method tag " +
                std::to_string(event_tag));
        }
        const std::uint32_t target =
            static_cast<std::uint32_t>(found->second);
        if (!reachable[target]) {
            reachable[target] = 1;
            pending.push_back(target);
        }
    }
    // 类 _初始化/_销毁 的 TAG 集合：这些方法自己的序言不会再做全局容器
    // 构造（method_codegen 有同样判定），收集依赖时需要区分。
    std::unordered_set<std::uint32_t> class_lifecycle_tags;
    for (const ClassLayout& cls : data_layout.value().classes) {
        if (cls.ctor_tag != 0) class_lifecycle_tags.insert(cls.ctor_tag);
        if (cls.dtor_tag != 0) class_lifecycle_tags.insert(cls.dtor_tag);
    }
    std::vector<std::uint32_t> global_container_ctor_tags;
    std::vector<std::uint32_t> global_container_dtor_tags;
    std::vector<std::uint32_t> global_array_ctor_tags;
    std::vector<std::uint32_t> global_array_dtor_tags;
    if (window_launch || options.link_image_module) {
        collect_global_container_deps(
            data_layout.value(), methods, global_container_ctor_tags,
            global_container_dtor_tags, global_array_ctor_tags,
            global_array_dtor_tags, options.link_image_module);
    }
    // 模块 init/cleanup 片段会直接调用全局容器的构造/析构链；这些调用不在
    // AST 调用图里，必须作为可达根加入，否则 LinkPlan/codegen 会把
    // _初始化/_销毁 裁掉后报 "class lifecycle method ... is not emitted"。
    // C90-2：模块的 cleanup 片段由 MOtherHelp(3) 在卸载/进程退出时执行
    // （b90-module-init.md §2.3），因此析构同样要收集。
    const auto seed_lifecycle_tag = [&](std::uint32_t tag) {
        if (tag == 0) return;
        if (methods.duplicate_tags.find(tag) != methods.duplicate_tags.end()) {
            return;
        }
        const auto found = methods.by_tag.find(tag);
        if (found == methods.by_tag.end()) return;
        const std::uint32_t target =
            static_cast<std::uint32_t>(found->second);
        if (!reachable[target]) {
            reachable[target] = 1;
            pending.push_back(target);
        }
    };
    if (options.link_image_module) {
        // C90-2：模块 cleanup 片段通过 `MOtherHelp(3)` 在卸载/退出时执行，
        // `_销毁` 不在 AST 调用图里，必须同时作为可达根。
        for (const std::uint32_t tag : global_container_ctor_tags) {
            seed_lifecycle_tag(tag);
        }
        for (const std::uint32_t tag : global_array_ctor_tags) {
            seed_lifecycle_tag(tag);
        }
        for (const std::uint32_t tag : global_container_dtor_tags) {
            seed_lifecycle_tag(tag);
        }
        for (const std::uint32_t tag : global_array_dtor_tags) {
            seed_lifecycle_tag(tag);
        }
    }
    // R15-12：无显式启动方法的窗口工程，合成启动的 init/cleanup 片段
    // 直接调用全局容器构造/析构链。AST 调用图里没有这些边，必须作为
    // 可达根；否则 _初始化/_销毁 会被裁掉（片段调用符号未发射）。
    if (synthetic_startup) {
        for (const std::uint32_t tag : global_container_ctor_tags) {
            seed_lifecycle_tag(tag);
        }
        for (const std::uint32_t tag : global_array_ctor_tags) {
            seed_lifecycle_tag(tag);
        }
        for (const std::uint32_t tag : global_container_dtor_tags) {
            seed_lifecycle_tag(tag);
        }
        for (const std::uint32_t tag : global_array_dtor_tags) {
            seed_lifecycle_tag(tag);
        }
    }
    std::unordered_set<std::uint32_t> subptr_target_tags;
    {
        SubPtrTargetCollector collector(program);
        for (const ast::Method& method : program.methods) {
            collector.visit_stmt(method.body);
        }
        subptr_target_tags = std::move(collector.tags());
    }
    // 方案 B（reachability-parity-plan.md §3）：被可达方法直接调用/SubPtr
    // 引用的方法 TAG。用于判定 0x0C 导入类方法是否真的不可达；SubPtr 目标
    // 保守地按全工程集合并入（与方法级采集共用一次遍历）。
    std::unordered_set<std::uint32_t> referenced_method_tags = subptr_target_tags;
    std::vector<std::uint32_t> called_tags;
    while (!pending.empty()) {
        const std::uint32_t current = pending.back();
        pending.pop_back();
        called_tags.clear();
        if (auto status = collect_stmt_calls(
                program, program.methods[current].body, called_tags, 0);
            !status.ok()) {
            return status;
        }
        collect_class_deps(program, data_layout.value(), methods,
                           program.methods[current], window_launch, called_tags);
        if (window_launch) {
            const bool is_class_lifecycle =
                class_lifecycle_tags.find(program.methods[current].tag) !=
                class_lifecycle_tags.end();
            // 非类生命周期方法的序言会（幂等）构造全局/程序集容器；
            // 启动方法无论是否是生命周期方法都会走 init_global_arrays。
            const bool current_is_startup =
                !synthetic_startup && current == method_index;
            if (!is_class_lifecycle || current_is_startup) {
                called_tags.insert(called_tags.end(),
                                   global_container_ctor_tags.begin(),
                                   global_container_ctor_tags.end());
            }
            if (current_is_startup) {
                called_tags.insert(called_tags.end(),
                                   global_array_ctor_tags.begin(),
                                   global_array_ctor_tags.end());
                if (startup_global_cleanup) {
                    called_tags.insert(called_tags.end(),
                                       global_container_dtor_tags.begin(),
                                       global_container_dtor_tags.end());
                    called_tags.insert(called_tags.end(),
                                       global_array_dtor_tags.begin(),
                                       global_array_dtor_tags.end());
                }
            }
        }
        // 可达方法体里的直接调用/生命周期/虚覆盖引用都算“被引用”。
        referenced_method_tags.insert(called_tags.begin(), called_tags.end());
        for (std::size_t tag_index = 0; tag_index < called_tags.size();
             ++tag_index) {
            const std::uint32_t tag = called_tags[tag_index];
            if (methods.duplicate_tags.find(tag) !=
                methods.duplicate_tags.end()) {
                return common::Status::failure(
                    "codegen: ambiguous user method tag " +
                    std::to_string(tag));
            }
            const auto found = methods.by_tag.find(tag);
            if (found == methods.by_tag.end()) {
                // 缺失的 SubPtr 目标不在这里升级为调用图硬错误：交给
                // codegen 报原始诊断（窗口工程降级、非窗口硬错误）。
                if (subptr_target_tags.find(tag) != subptr_target_tags.end()) {
                    continue;
                }
                return common::Status::failure(
                    "codegen: call to unknown user method tag " +
                    std::to_string(tag) + " from method \"" +
                    methods.methods[current].name + "\"");
            }
            const std::uint32_t target =
                static_cast<std::uint32_t>(found->second);
            collect_virtual_overrides(program, data_layout.value(), target,
                                      called_tags);
            if (!reachable[target]) {
                reachable[target] = 1;
                pending.push_back(target);
            }
        }
    }
    for (std::size_t i = 0; i < method_total; ++i) {
        methods.methods[i].emitted = reachable[i] != 0;
    }
    trace_peak_memory("codegen.reachability");
    cg_phase("reachability");

    // 启动方法固定第一（ecode 偏移 0）；其余按方法 TAG 稳定排序。
    std::vector<std::uint32_t> order;
    order.reserve(method_total);
    if (!synthetic_startup) order.push_back(method_index);
    std::vector<std::uint32_t> rest;
    for (std::size_t i = 0; i < method_total; ++i) {
        if (reachable[i] != 0 &&
            (synthetic_startup || i != method_index)) {
            rest.push_back(static_cast<std::uint32_t>(i));
        }
    }
    std::stable_sort(rest.begin(), rest.end(),
                     [&program](std::uint32_t left, std::uint32_t right) {
                         const std::uint32_t left_tag =
                             program.methods[left].tag;
                         const std::uint32_t right_tag =
                             program.methods[right].tag;
                         if (left_tag != right_tag) return left_tag < right_tag;
                         return left < right;
                     });
    order.insert(order.end(), rest.begin(), rest.end());

    // 探测阶段可能已登记过命令；正式发射从启动方法重新收集，保证表顺序与
    // 实际 ecode 首次调用顺序一致。
    dll_call_table.entries.clear();
    dll_call_table.by_tag.clear();

    // 窗口方法 codegen 失败默认硬错误；仅“外部数据陈旧”降级为空实现
    // （xor eax,eax; ret），启动失败时窗口包装仍负责“载入窗口”。
    std::vector<std::string> warnings;
    if (window_cleanup_skipped) {
        warnings.push_back(
            "窗口启动方法包含非模态或无法静态判定的“载入窗口”："
            "消息循环可能在启动方法返回后才结束，"
            "本次不析构全局类/结构/类元素数组（保守泄漏，避免提前析构）");
    }
    std::vector<GeneratedMethod> generated(order.size());
    // 每方法代码长度。方法码拷贝进 user_code 后立刻释放单方法副本，
    // 避免 --no-prune 全量发射时在 32 位地址空间里同时保留两份全量代码。
    std::vector<std::uint32_t> method_code_sizes(order.size(), 0);
    std::vector<std::uint32_t> method_base(order.size(), 0);
    std::vector<std::uint8_t> user_code;
    std::unordered_map<std::string_view, std::uint32_t, CoffStringHash,
                       CoffStringEqual>
        method_offsets;
    method_offsets.reserve(order.size() * 2 + 1);
    // W23b：窗口事件方法允许先发射空实现，避免单个事件的未实现命令
    // 让整份 eform 退化为“无事件”（窗口创建/关闭事件仍应可绑定）。
    std::unordered_set<std::uint32_t> event_tags(
        event_method_tags.begin(), event_method_tags.end());
    // 降级统计：默认只有“外部数据陈旧”会走到空实现，其余失败硬错误。
    std::size_t degraded_startup_methods = 0;
    std::size_t degraded_event_methods = 0;
    std::size_t degraded_plain_methods = 0;
    std::map<std::string, std::size_t> degraded_causes;

    std::uint64_t source_code_bytes = 0;
    for (const ast::Method& method : program.methods) {
        source_code_bytes += method.extra.code_len;
    }
    // 实际发射方法（LinkPlan keep）的源 ecode 总量，用于估算 user_code。
    std::uint64_t kept_source_bytes = 0;
    for (std::size_t i = 0; i < order.size(); ++i) {
        kept_source_bytes += program.methods[order[i]].extra.code_len;
    }
    // 方法码约为源 ecode 的 14 倍（client 实测 81MB/6.1MB；全量发射
    // 249MB/18MB），也可能小于源（edge 0.93×）。一次预留免去 vector
    // 翻倍造成的数十 MB 拷贝与地址空间碎片；不留 reserve 时 client
    // 会扩容到 128MB 容量，反而比按估算预留更费内存。超大工程限制
    // 预留上限，避免估算把 32 位地址空间一次占满。
    {
        const std::uint64_t estimate =
            options.prune_methods
                ? kept_source_bytes * 14u + (1u << 20)
                : source_code_bytes * 20u + (1u << 20);
        if (estimate < 0x40000000ull) {
            user_code.reserve(static_cast<std::size_t>(estimate));
        }
    }
    // 逐方法拷入 user_code 后立即释放单方法副本；若保留全部单方法 code，
    // 全量发射（--no-prune）时峰值会与 user_code 叠加数倍。
    const bool dump_method_layout =
        std::getenv("ECXX_DUMP_METHOD_LAYOUT") != nullptr;
    const auto record_method_code = [&](std::size_t i,
                                        const ast::Method& method) {
        method_code_sizes[i] =
            static_cast<std::uint32_t>(generated[i].code.size());
        if (dump_method_layout) {
            std::fprintf(
                stderr,
                "method-layout: base=0x%X size=0x%X tag=0x%08X name=\"%s\"\n",
                method_base[i], method_code_sizes[i], method.tag,
                std::string(ast::string_at(program, method.name)).c_str());
        }
        user_code.insert(user_code.end(), generated[i].code.begin(),
                         generated[i].code.end());
        std::vector<std::uint8_t>().swap(generated[i].code);
    };
    // 调试：ECXX_DUMP_AST_TAG=0x........ 时把匹配方法的 AST 树写到 stderr，
    // 用于定位模块合并/降级后的真实表达式形态；默认不产生任何输出。
    std::unordered_set<std::uint32_t> dump_ast_tags;
    if (const char* raw = std::getenv("ECXX_DUMP_AST_TAG"); raw != nullptr) {
        const char* cursor = raw;
        while (*cursor != '\0') {
            char* end = nullptr;
            const unsigned long parsed = std::strtoul(cursor, &end, 0);
            if (end == cursor) break;
            dump_ast_tags.insert(static_cast<std::uint32_t>(parsed));
            cursor = end;
            while (*cursor == ',' || *cursor == ' ') ++cursor;
        }
    }
    // 方案 B：0x49 类程序集 TAG 集合（owner 必须是类程序集）。
    std::unordered_set<std::uint32_t> class_assembly_tags;
    for (const ast::Assembly& assembly : program.assemblies) {
        if ((assembly.tag >> 24) == 0x49u) {
            class_assembly_tags.insert(assembly.tag);
        }
    }
    for (std::size_t i = 0; i < order.size(); ++i) {
        const ast::Method& method = program.methods[order[i]];
        if (!dump_ast_tags.empty() &&
            dump_ast_tags.find(method.tag) != dump_ast_tags.end()) {
            std::fprintf(stderr, "=== AST dump method tag=%s name=\"%s\" ===\n",
                         hex_tag(method.tag).c_str(),
                         std::string(ast::string_at(program, method.name))
                             .c_str());
            ast::print_method_tree(program, order[i], std::cerr);
        }
        method_base[i] = static_cast<std::uint32_t>(user_code.size());
        method_offsets.emplace(methods.methods[order[i]].symbol,
                               method_base[i]);
        // 全量发射可能包含重复 TAG 的方法；静态块/文本常量符号用发射序号
        // 保证唯一（否则同一常量会被多个方法定义，COFF 报 LNK2005）。
        codegen_options.symbol_scope = static_cast<std::uint32_t>(i + 1);
        // W20c3b：进程级定长数组只在启动方法序言初始化一次。
        // EPK/模块模式：启动方法只保留用户方法体，全局构造由独立 init
        // 片段完成；模块没有进程退出点，不生成全局析构。
        const bool is_startup_method =
            !synthetic_startup && order[i] == method_index;
        codegen_options.init_global_arrays =
            !options.link_image_module && is_startup_method;
        // W20c2：运行期消息循环是否已在启动方法返回前结束。
        // B104/T5：LinkImage DLL 的全局析构在 detach 时由 cleanup 片段
        // 执行（loader 保存启动桩返回值），启动方法不得内联析构——否则
        // 首次导出调用返回就会析构全局，后续调用访问悬空状态。
        codegen_options.global_cleanup =
            !options.link_image_module &&
            !(link_image_dll_defer_cleanup && is_startup_method) &&
            (!is_startup_method || startup_global_cleanup);
        auto code = generate_method_ex(program, method, data_layout.value(),
                                       codegen_options, &warnings);
        if (!code.ok()) {
            const std::string method_name(
                ast::string_at(program, method.name));
            const std::string message = code.status().message();
            // 方案 B（reachability-parity-plan.md §3）：ECL 对“未被可达代码
            // 引用的 0x0C 导入类方法”不做急切校验，不报 10051。此类方法在
            // 普通裁剪编译里本就发射 3B 空桩；这里保持产物字节完全相同，
            // 只撤销 warning 与降级计数。--no-prune 全量诊断不生效。
            const bool ecl_unchecked_imported_class_10051 =
                window_launch && options.prune_methods &&
                options.imported_method_tags != nullptr &&
                options.imported_method_tags->find(method.tag) !=
                    options.imported_method_tags->end() &&
                class_assembly_tags.find(method.owner) !=
                    class_assembly_tags.end() &&
                referenced_method_tags.find(method.tag) ==
                    referenced_method_tags.end() &&
                message.find("ECL_10051") != std::string::npos;
            if (ecl_unchecked_imported_class_10051) {
                GeneratedMethod stub;
                stub.code = {0x33, 0xC0, 0xC3};  // xor eax,eax; ret
                generated[i] = std::move(stub);
                record_method_code(i, method);
                if (std::getenv("ECXX_DEBUG_CODEGEN") != nullptr) {
                    std::fprintf(
                        stderr,
                        "debug-skip-ecl-unchecked: tag=%s name=\"%s\"\n",
                        hex_tag(method.tag).c_str(), method_name.c_str());
                }
                continue;
            }
            const bool startup_method =
                !synthetic_startup && order[i] == method_index;
            const bool event_method =
                event_tags.find(method.tag) != event_tags.end();
            // 唯一允许的降级：外部数据陈旧（旧 TAG/缺失常量/过期成员）。
            // 消费者侧没有源码可恢复，用户 2026-11-14 决策不阻断编译；
            // 保留明确诊断 + 空实现，待官方 fresh .e/.ec 重新产出。
            // LinkImage/EPK（export_link_image_data）没有窗口启动包装，但
            // 同样只能看到模块预编译体；陈旧外部数据的语义一致，一并降级
            // （R23-R1）。仍不伪造常量值，warning 说明外部数据陈旧。
            const bool stale_data_degrades =
                window_launch || options.export_link_image_data;
            if (stale_data_degrades && is_stale_external_data(message)) {
                const DegradeDiagnosis diagnosis = diagnose_degrade(message);
                std::string warning;
                if (startup_method) {
                    warning = window_launch ? "窗口启动方法 \""
                                            : "模块启动方法 \"";
                    ++degraded_startup_methods;
                } else if (event_method) {
                    warning = "window event method \"";
                    ++degraded_event_methods;
                } else {
                    warning = window_launch ? "window project method \""
                                            : "module method \"";
                    ++degraded_plain_methods;
                }
                warning += method_name + "\" (TAG " + hex_tag(method.tag) +
                           ") 未编译，发射空实现（外部数据陈旧，待官方 "
                           "fresh .e/.ec 重新产出）: " + message +
                           "；根因: " + diagnosis.cause +
                           "；建议: " + diagnosis.suggestion;
                warnings.push_back(std::move(warning));
                ++degraded_causes[diagnosis.cause];
                GeneratedMethod stub;
                stub.code = {0x33, 0xC0, 0xC3};  // xor eax,eax; ret
                generated[i] = std::move(stub);
                record_method_code(i, method);
                if (startup_method) startup_stubbed = true;
                continue;
            }
            // 其余全部硬错误：codegen 实现缺口/未实现命令/未绑定/语法级
            // 失败。ECL 编译失败时不产出可运行空程序。保留原始状态前缀
            // （codegen not implemented 判定/退出码依赖），尾部补充方法名/
            // TAG/根因/建议，便于定位硬失败点。
            const DegradeDiagnosis diagnosis = diagnose_degrade(message);
            std::string label = "method";
            if (startup_method) {
                label = window_launch ? "窗口启动方法" : "启动方法";
            } else if (event_method) {
                label = "window event method";
            } else if (window_launch) {
                label = "window project method";
            }
            return common::Status::failure(
                message + " [" + label + " \"" + method_name + "\" TAG " +
                hex_tag(method.tag) + "；根因: " + diagnosis.cause +
                "；建议: " + diagnosis.suggestion + "]");
        }
        generated[i] = code.take();
        record_method_code(i, method);
    }
    // 降级汇总一行，避免大量逐方法警告淹没根因分布；逐方法警告仍保留
    // （可定位到方法名/TAG）。降级只来自“外部数据陈旧”。
    const std::size_t degraded_total = degraded_startup_methods +
                                       degraded_event_methods +
                                       degraded_plain_methods;
    if (degraded_total != 0) {
        std::string summary =
            std::string(window_launch
                            ? "窗口降级汇总（外部数据陈旧，待官方 fresh "
                              ".e/.ec）: "
                            : "模块降级汇总（外部数据陈旧，待官方 fresh "
                              ".e/.ec）: ") +
            "本次以空实现替代的方法 " +
            std::to_string(degraded_total) + " 个（启动 " +
            std::to_string(degraded_startup_methods) + "，窗口事件 " +
            std::to_string(degraded_event_methods) + "，普通方法 " +
            std::to_string(degraded_plain_methods) + "）";
        for (const auto& [cause, count] : degraded_causes) {
            summary += "；" + cause + " x" + std::to_string(count);
        }
        warnings.push_back(std::move(summary));
    }
    // D3-A：窗口工程方法序言发出的共享全局结构初始化 helper 调用点
    // （user_code 内 `E8 rel32` 操作码偏移）。helper 在下方全部方法码之后
    // 发射一次，回填 rel32；prefix 插入时两者同步平移、位移不变。
    std::vector<std::uint32_t> global_struct_init_call_sites;
    if (codegen_options.global_struct_init_helper) {
        for (std::size_t i = 0; i < generated.size(); ++i) {
            for (const std::uint32_t offset :
                 generated[i].global_struct_init_calls) {
                global_struct_init_call_sites.push_back(method_base[i] +
                                                        offset);
            }
            std::vector<std::uint32_t>().swap(
                generated[i].global_struct_init_calls);
        }
    }
    trace_peak_memory("codegen.methods");
    cg_phase("methods");

    // `&方法`（RefKind::SubPtr）的 stdcall 适配 thunk。
    //
    // ECL 实测（docs/reference/edge-callback-crash.md §3.1/§3.4）：`&子程序`
    // 的运行期值是“按签名生成的 stdcall thunk”，不是裸方法地址。ecxx 方法
    // 内部是 cdecl（调用方清栈），裸地址交给 COM vtable/DLL 回调/
    // `调用子程序` 时返回少弹参数字节，栈被破坏（edge配置 0xC000041D）。
    // 最小修复：内部调用一律不动，只在 `&方法` 物化处把值换成 thunk：
    //   push ebp; mov ebp,esp; push esi; push edi
    //   lea esi,[ebp+8]; sub esp,N; mov edi,esp; mov ecx,N/4; rep movsd
    //   call <裸方法(cdecl)>
    //   lea esp,[ebp-8]; pop edi; pop esi; pop ebp; ret N
    // N = ECL 外部清理字节（subptr_thunk_info().external_bytes，等于 ECL
    // 实测 `ret N`）；方法布局已完成，thunk 内 call 直接算 rel32。
    //
    // 批 87（C87-0）：LinkImage/EPK 消费者（默认/--independent）的 `&方法`
    // 同样必须是 ECL 适配 thunk（b86-debug-linkimage §2.2：ECL 的 lo 指向
    // thunk，不是裸方法）。LinkImage 方法自身已是 callee-clean `ret N`，
    // 与外部 `ret N` 同值（N == external_bytes == internal_bytes，由
    // subptr_thunk_info().supported 保证），因此转发帧/文本槽逻辑不变；
    // 差别只在：
    //   * 额外保存 ebx（LinkImage 方法用 `mov ebx,<help/cmd>; call` 不恢复，
    //     外部 krnln 回调依赖 ebx = theApp，裸方法实测 0xC0000005）；
    //   * 内层 `ret N` 已弹掉转发帧，thunk 仍用 `lea esp,[ebp-12]` 丢弃
    //     文本槽等残留，再按外部帧 `ret N`。
    // C91-1：文本形参不再“只存外部指针”。ECL 的 `&方法` 适配 thunk 把
    // 外部 char* 复制成 thunk 自有堆块（NULL → econst 空串），方法返回后
    // 按槽**当前值**逐项 MFree；外部指针全程不释放（b91 §2.1/§5：
    // `strlen+1→MMalloc→rep movsb` 入槽，调用后 `MFree([slot])`）。
    // 这样方法体按既有“槽内值归自己所有”规则释放旧值、写新值时，释放的
    // 是副本而不是调用方内存（修复 UAF/0xC0000374 堆损坏）。
    // 复制 helper 在 ecode 内发射一次，thunk 用 rel32 反向调用；
    // `_krnl_MMalloc/_krnl_MFree` 与空串常量通过重定位表解析（COFF 用
    // 符号，LinkImage 走 help+0x18/0x20 与 const kind1）。
    std::uint32_t subptr_text_copy_offset = 0xFFFFFFFFu;
    bool subptr_text_param_used = false;
    // C98-1：vtable/COM 槽的 `字节集` 桥接形参与文本同构的所有权处理。
    // 外部 4B = 块基址（[+0]=ref、[+4]=len、[+8]=数据）；thunk 先按
    // len+8 深拷贝成自有堆块（ref=1），NULL 归一化为 econst 空字节集块
    // （12B {ref=1,size=0}，与 emit_empty_bin_pointer 同形），方法返回后
    // 按槽当前值 MFree 自有副本。外部原始块绝不释放（永不进入槽）。
    std::uint32_t subptr_bin_copy_offset = 0xFFFFFFFFu;
    bool subptr_bin_param_used = false;
    struct SubPtrTextRelocation {
        std::uint32_t offset = 0;
        std::string_view symbol;
        std::uint16_t type = kRelRel32;
    };
    std::vector<SubPtrTextRelocation> subptr_text_relocations;
    // C96-1：每方法“上次返回”槽（Text/Binary 返回目标）。槽符号在 thunk
    // 内用 A1/A3 + DIR32 访问：COFF 解析到专用 `.data` 零初始化节，LinkImage
    // 解析到 var 区 kind2（追加在全部全局之后，不复刻 ECL var+4 重叠缺陷）。
    // deque 保证 string_view 在后续追加时保持稳定。
    std::deque<std::string> subptr_ret_slot_storage;
    std::vector<std::string_view> subptr_ret_slots;
    std::unordered_map<std::string_view, std::size_t, CoffStringHash,
                       CoffStringEqual>
        subptr_ret_slot_by_target;
    const auto ensure_subptr_return_slot =
        [&](const UserMethodTarget& target,
            const SubPtrThunkInfo& signature) -> std::string_view {
        if (signature.return_kind == SubPtrReturnKind::kNone) {
            return std::string_view();
        }
        const auto existing = subptr_ret_slot_by_target.find(target.symbol);
        if (existing != subptr_ret_slot_by_target.end()) {
            return subptr_ret_slots[existing->second];
        }
        static constexpr char kSlotHex[] = "0123456789ABCDEF";
        std::string name = "__ecxx_ret_slot_";
        for (int shift = 28; shift >= 0; shift -= 4) {
            name.push_back(
                kSlotHex[(target.tag >> static_cast<unsigned>(shift)) &
                         0x0Fu]);
        }
        subptr_ret_slot_storage.push_back(std::move(name));
        subptr_ret_slot_by_target.emplace(target.symbol,
                                          subptr_ret_slots.size());
        subptr_ret_slots.push_back(subptr_ret_slot_storage.back());
        return subptr_ret_slots.back();
    };
    // A1/A3 + 4B 占位操作数；操作数偏移 = thunk 起始 + 指令后位移。
    const auto emit_slot_load_eax = [&](X86Emitter& emitter,
                                        std::uint32_t base,
                                        std::string_view symbol) {
        static constexpr std::uint8_t kOpcode[] = {0xA1};
        static constexpr std::uint8_t kZeros[] = {0, 0, 0, 0};
        const std::uint32_t operand =
            base + static_cast<std::uint32_t>(emitter.size() + 1);
        emitter.emit_raw_bytes(kOpcode);
        emitter.emit_raw_bytes(kZeros);
        subptr_text_relocations.push_back({operand, symbol, kRelDir32});
    };
    const auto emit_slot_store_eax = [&](X86Emitter& emitter,
                                         std::uint32_t base,
                                         std::string_view symbol) {
        static constexpr std::uint8_t kOpcode[] = {0xA3};
        static constexpr std::uint8_t kZeros[] = {0, 0, 0, 0};
        const std::uint32_t operand =
            base + static_cast<std::uint32_t>(emitter.size() + 1);
        emitter.emit_raw_bytes(kOpcode);
        emitter.emit_raw_bytes(kZeros);
        subptr_text_relocations.push_back({operand, symbol, kRelDir32});
    };
    // ECL 顺序（b95 §2.3）：形参槽释放之后 → `push eax` → MFree(上次返回)
    // → 保存本次返回 →（字节集）对外返回 block+8。
    const auto emit_return_slot_sequence = [&](X86Emitter& emitter,
                                               std::uint32_t base,
                                               std::string_view slot,
                                               SubPtrReturnKind kind) {
        if (slot.empty()) return;
        emitter.push_r32(Reg::eax);  // 保护返回值
        emit_slot_load_eax(emitter, base, slot);
        emitter.test_r32_r32(Reg::eax, Reg::eax);
        const LabelId skip_free = emitter.create_label();
        emitter.jcc_label(Condition::e, skip_free);
        emitter.push_r32(Reg::eax);
        const std::size_t free_at = emitter.size();
        emitter.call_rel32(0);  // 重定位 → _krnl_MFree
        subptr_text_relocations.push_back(
            {base + static_cast<std::uint32_t>(free_at + 1),
             "_krnl_MFree", kRelRel32});
        emitter.add_r32_imm32(Reg::esp, 4);
        emitter.bind_label(skip_free);
        emitter.pop_r32(Reg::eax);
        emit_slot_store_eax(emitter, base, slot);
        if (kind == SubPtrReturnKind::kBinary) {
            // 槽存块基址；外部 ABI 返回 block+8（长度在 [EAX-4]）。
            emitter.test_r32_r32(Reg::eax, Reg::eax);
            const LabelId skip_add = emitter.create_label();
            emitter.jcc_label(Condition::e, skip_add);
            emitter.add_r32_imm32(Reg::eax, 8);
            emitter.bind_label(skip_add);
        }
    };
    const auto ensure_subptr_text_copy = [&]() -> std::uint32_t {
        if (subptr_text_copy_offset != 0xFFFFFFFFu) {
            return subptr_text_copy_offset;
        }
        subptr_text_copy_offset =
            static_cast<std::uint32_t>(user_code.size());
        subptr_text_param_used = true;
        // `char* __cdecl copy(char* src)`：EAX 入 / EAX 出。NULL → econst
        // 1B NUL（_krnl_MFree 常量保护区跳过）；否则 strlen+1 →
        // _krnl_MMalloc → 复制含 NUL。
        X86Emitter helper;
        helper.set_record_text(false);
        const LabelId null_label = helper.create_label();
        const LabelId scan = helper.create_label();
        const LabelId len_done = helper.create_label();
        const LabelId copy = helper.create_label();
        const LabelId copied = helper.create_label();
        const LabelId done = helper.create_label();
        helper.test_r32_r32(Reg::eax, Reg::eax);
        helper.jcc_label(Condition::e, null_label);
        helper.push_r32(Reg::ebx);
        helper.push_r32(Reg::esi);
        helper.push_r32(Reg::edi);
        helper.mov_r32_r32(Reg::esi, Reg::eax);  // esi = src
        helper.xor_r32_r32(Reg::ebx, Reg::ebx);  // ebx = len
        helper.bind_label(scan);
        helper.movzx_r32_m8(Reg::eax, mem(Reg::esi, Reg::ebx, 1, 0));
        helper.test_r32_r32(Reg::eax, Reg::eax);
        helper.jcc_label(Condition::e, len_done);
        helper.inc_r32(Reg::ebx);
        helper.jmp_label(scan);
        helper.bind_label(len_done);
        helper.lea_r32_mem(Reg::eax, mem(Reg::ebx, 1));  // len+1
        helper.push_r32(Reg::eax);
        {
            const std::size_t call_at = helper.size();
            helper.call_rel32(0);  // E8 rel32 → _krnl_MMalloc（重定位）
            subptr_text_relocations.push_back(
                {subptr_text_copy_offset +
                     static_cast<std::uint32_t>(call_at + 1),
                 "_krnl_MMalloc", kRelRel32});
        }
        helper.add_r32_imm32(Reg::esp, 4);
        helper.mov_r32_r32(Reg::edi, Reg::eax);
        helper.xor_r32_r32(Reg::ecx, Reg::ecx);
        helper.bind_label(copy);
        helper.cmp_r32_r32(Reg::ecx, Reg::ebx);
        helper.jcc_label(Condition::ae, copied);
        helper.movzx_r32_m8(Reg::eax, mem(Reg::esi, Reg::ecx, 1, 0));
        helper.mov_m8_r8(mem(Reg::edi, Reg::ecx, 1, 0), Reg8::al);
        helper.inc_r32(Reg::ecx);
        helper.jmp_label(copy);
        helper.bind_label(copied);
        helper.mov_m8_imm8(mem(Reg::edi, Reg::ebx, 1, 0), 0);
        helper.mov_r32_r32(Reg::eax, Reg::edi);
        helper.jmp_label(done);
        helper.bind_label(null_label);
        {
            const std::size_t mov_at = helper.size();
            helper.mov_r32_imm32(Reg::eax, 0);  // → econst 空串（重定位）
            subptr_text_relocations.push_back(
                {subptr_text_copy_offset +
                     static_cast<std::uint32_t>(mov_at + 1),
                 "__ecxx_subptr_empty_text", kRelDir32});
        }
        // W9：NULL 分支在 `test eax,eax; je null` 时**尚未压入** ebx/esi/
        // edi，因此必须在此直接返回；不能落到非 NULL 路径统一的
        // pop edi/esi/ebx 序列（否则每次外部传 NULL 都多弹 12B，ESP 失衡
        // → 返回地址错乱/崩溃）。与 ensure_subptr_bin_copy 的 NULL 分支同形。
        helper.ret();
        helper.bind_label(done);
        helper.pop_r32(Reg::edi);
        helper.pop_r32(Reg::esi);
        helper.pop_r32(Reg::ebx);
        helper.ret();
        std::vector<std::uint8_t> helper_bytes = helper.take();
        user_code.insert(user_code.end(), helper_bytes.begin(),
                         helper_bytes.end());
        return subptr_text_copy_offset;
    };
    // C98-1：`void* __cdecl copy_bin(void* src)`（EAX 入 / EAX 出）。src 为
    // 外部字节集块基址：NULL → econst 空字节集块；否则 `_krnl_MMalloc(len+8)`
    // → 写块头 ref=1/len 并复制数据区，返回**自有副本块基址**。调用者
    // （vtable thunk）只把副本放进本地 4B 槽，外部块指针不落槽、永不释放。
    // 依据：batch64 §2.6（块头布局/深拷贝 len+8）、b98-ownership §2.1。
    const auto ensure_subptr_bin_copy = [&]() -> std::uint32_t {
        if (subptr_bin_copy_offset != 0xFFFFFFFFu) {
            return subptr_bin_copy_offset;
        }
        subptr_bin_copy_offset =
            static_cast<std::uint32_t>(user_code.size());
        subptr_bin_param_used = true;
        X86Emitter helper;
        helper.set_record_text(false);
        const LabelId null_label = helper.create_label();
        const LabelId copy = helper.create_label();
        const LabelId copied = helper.create_label();
        helper.test_r32_r32(Reg::eax, Reg::eax);
        helper.jcc_label(Condition::e, null_label);
        helper.push_r32(Reg::ebx);
        helper.push_r32(Reg::esi);
        helper.push_r32(Reg::edi);
        helper.mov_r32_r32(Reg::esi, Reg::eax);      // esi = 源块基址
        helper.mov_r32_mem(Reg::ebx, mem(Reg::eax, 4));  // ebx = len
        helper.mov_r32_r32(Reg::eax, Reg::ebx);
        helper.add_r32_imm32(Reg::eax, 8);           // len+8（含块头）
        helper.push_r32(Reg::eax);
        {
            const std::size_t call_at = helper.size();
            helper.call_rel32(0);  // E8 rel32 → _krnl_MMalloc（重定位）
            subptr_text_relocations.push_back(
                {subptr_bin_copy_offset +
                     static_cast<std::uint32_t>(call_at + 1),
                 "_krnl_MMalloc", kRelRel32});
        }
        helper.add_r32_imm32(Reg::esp, 4);
        helper.mov_r32_r32(Reg::edx, Reg::eax);  // edx = 新块基址
        helper.mov_mem_imm32(mem(Reg::edx, 0), 1);   // ref = 1（自有块）
        helper.mov_mem_r32(mem(Reg::edx, 4), Reg::ebx);  // len
        helper.lea_r32_mem(Reg::edi, mem(Reg::edx, 8));
        helper.lea_r32_mem(Reg::esi, mem(Reg::esi, 8));
        helper.xor_r32_r32(Reg::ecx, Reg::ecx);
        helper.bind_label(copy);
        helper.cmp_r32_r32(Reg::ecx, Reg::ebx);
        helper.jcc_label(Condition::ae, copied);
        helper.movzx_r32_m8(Reg::eax, mem(Reg::esi, Reg::ecx, 1, 0));
        helper.mov_m8_r8(mem(Reg::edi, Reg::ecx, 1, 0), Reg8::al);
        helper.inc_r32(Reg::ecx);
        helper.jmp_label(copy);
        helper.bind_label(copied);
        helper.mov_r32_r32(Reg::eax, Reg::edx);
        helper.pop_r32(Reg::edi);
        helper.pop_r32(Reg::esi);
        helper.pop_r32(Reg::ebx);
        helper.ret();
        helper.bind_label(null_label);
        {
            const std::size_t mov_at = helper.size();
            helper.mov_r32_imm32(Reg::eax, 0);  // → econst 空字节集块
            subptr_text_relocations.push_back(
                {subptr_bin_copy_offset +
                     static_cast<std::uint32_t>(mov_at + 1),
                 "__ecxx_bin_subptr_empty", kRelDir32});
        }
        helper.ret();  // NULL 路径未压 callee-saved，单独返回
        std::vector<std::uint8_t> helper_bytes = helper.take();
        user_code.insert(user_code.end(), helper_bytes.begin(),
                         helper_bytes.end());
        return subptr_bin_copy_offset;
    };
    std::unordered_map<std::string_view, std::uint32_t, CoffStringHash,
                       CoffStringEqual>
        subptr_thunk_offsets;
    std::vector<ProgramMethodInfo> subptr_thunks;
    std::vector<std::string> unsupported_subptr_targets;
    const bool subptr_link_image_abi =
        codegen_options.call_abi == CallAbi::kLinkImage;
    if (codegen_options.call_abi == CallAbi::kCoff || subptr_link_image_abi) {
        static constexpr std::uint8_t kRepMovsd[] = {0xF3, 0xA5};
        const auto* const data = &data_layout.value();
        for (std::size_t i = 0; i < methods.methods.size(); ++i) {
            const UserMethodTarget& target = methods.methods[i];
            if (subptr_target_tags.find(target.tag) ==
                subptr_target_tags.end()) {
                continue;
            }
            if (methods.duplicate_tags.find(target.tag) !=
                methods.duplicate_tags.end()) {
                continue;  // 歧义 TAG：SubPtr 发射点已按重复声明报错。
            }
            if (!target.emitted) continue;
            const auto target_offset = method_offsets.find(target.symbol);
            if (target_offset == method_offsets.end()) continue;
            const SubPtrThunkInfo signature = subptr_thunk_info(
                program, *data, program.methods[i]);
            const std::string method_name =
                std::string(ast::string_at(program, program.methods[i].name));
            if (!signature.supported) {
                unsupported_subptr_targets.push_back(
                    method_name + " (TAG " +
                    hex_tag(program.methods[i].tag) + ", 外部 " +
                    std::to_string(signature.external_bytes) + "B / 内部 " +
                    std::to_string(signature.internal_bytes) + "B)");
                continue;
            }
            // C91-1：本目标是否有文本形参（需要复制 helper 与调用后释放）。
            bool has_text_params = false;
            for (const std::uint8_t is_text :
                 signature.text_param_is_text) {
                if (is_text != 0) {
                    has_text_params = true;
                    break;
                }
            }
            // helper 必须先于 thunk 落位，thunk_offset 才是最终起始偏移。
            if (has_text_params) (void)ensure_subptr_text_copy();
            const std::uint32_t thunk_offset =
                static_cast<std::uint32_t>(user_code.size());
            X86Emitter thunk;
            thunk.set_record_text(false);
            thunk.push_r32(Reg::ebp);
            thunk.mov_r32_r32(Reg::ebp, Reg::esp);  // mov ebp, esp
            thunk.push_r32(Reg::esi);
            thunk.push_r32(Reg::edi);
            if (subptr_link_image_abi) {
                // ECL thunk 保存 ebx（§2.2：push esi; push edi; push ebx）。
                // LinkImage 方法内的 `mov ebx,<help/cmd>; call` 不恢复，
                // 外部 krnln 回调（如错误管理器）依赖 ebx = theApp。
                thunk.push_r32(Reg::ebx);
            }
            thunk.lea_r32_mem(Reg::esi, mem(Reg::ebp, 8));
            const std::uint32_t frame_bytes = signature.external_bytes;
            // C39-2：外部 `&方法` 调用者的文本实参是 4B 指针值；cdecl 目标
            // 方法内部接收“文本槽地址”。转发帧后追加每个桥接形参一个 4B
            // 本地槽：文本形参先复制成自有堆块再入槽（C91-1，NULL →
            // econst 空串），实参帧里改传槽地址；方法返回后按槽当前值
            // MFree。
            const std::uint32_t text_slot_bytes =
                static_cast<std::uint32_t>(
                    signature.text_param_offsets.size()) *
                4u;
            const std::uint32_t forward_bytes =
                frame_bytes + text_slot_bytes;
            if (forward_bytes != 0) {
                thunk.sub_r32_imm32(Reg::esp, forward_bytes);
                thunk.mov_r32_r32(Reg::edi, Reg::esp);
                if (frame_bytes != 0) {
                    thunk.mov_r32_imm32(Reg::ecx, frame_bytes / 4u);
                    thunk.emit_raw_bytes(kRepMovsd);
                }
            }
            for (std::size_t k = 0;
                 k < signature.text_param_offsets.size(); ++k) {
                const auto offset = static_cast<std::int32_t>(
                    signature.text_param_offsets[k]);
                const auto slot_offset = static_cast<std::int32_t>(
                    frame_bytes + k * 4u);
                thunk.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                // EAX = 外部 char* → 自有副本（NULL → econst 空串）。
                // helper 为 EAX 入 / EAX 出，cdecl 栈由自身平衡。
                const std::size_t copy_at = thunk.size();
                const std::int64_t copy_next =
                    static_cast<std::int64_t>(thunk_offset) +
                    static_cast<std::int64_t>(copy_at) + 5;
                const std::int64_t copy_disp =
                    static_cast<std::int64_t>(subptr_text_copy_offset) -
                    copy_next;
                if (copy_disp < INT32_MIN || copy_disp > INT32_MAX) {
                    return common::Status::failure(
                        "codegen: SubPtr text copy displacement out of "
                        "range");
                }
                thunk.call_rel32(static_cast<std::int32_t>(copy_disp));
                thunk.mov_mem_r32(mem(Reg::esp, slot_offset), Reg::eax);
                thunk.lea_r32_mem(Reg::eax,
                                  mem(Reg::esp, slot_offset));
                thunk.mov_mem_r32(mem(Reg::esp, offset), Reg::eax);
            }
            const std::size_t call_at = thunk.size();
            const std::int64_t next = static_cast<std::int64_t>(thunk_offset) +
                                      static_cast<std::int64_t>(call_at) + 5;
            const std::int64_t displacement =
                static_cast<std::int64_t>(target_offset->second) - next;
            if (displacement < INT32_MIN || displacement > INT32_MAX) {
                return common::Status::failure(
                    "codegen: SubPtr thunk call displacement out of range");
            }
            thunk.call_rel32(static_cast<std::int32_t>(displacement));
            // C91-1：方法返回后按槽**当前值**逐项释放文本形参副本
            // （ECL §2.1：`MFree([slot])`）。槽基址用 ebp 相对（
            // ebp-(已压 callee-saved)-(文本槽字节)），不依赖被调方 `ret N`
            // 的净效果，对 cdecl/callee-clean/`置入代码` raw-ret 都安全。
            // 保护返回值 EAX（及语句型 EDX 高 dword）；MFree 对 NULL/econst
            // 自身跳过。外部 char* 已在入槽前被复制，永不在此释放。
            if (has_text_params) {
                const std::uint32_t saved_bytes =
                    subptr_link_image_abi ? 12u : 8u;
                const std::int32_t slot_base = -static_cast<std::int32_t>(
                    saved_bytes + text_slot_bytes);
                thunk.push_r32(Reg::eax);
                thunk.push_r32(Reg::edx);
                for (std::size_t k = 0;
                     k < signature.text_param_offsets.size(); ++k) {
                    thunk.mov_r32_mem(
                        Reg::eax,
                        mem(Reg::ebp,
                            slot_base +
                                static_cast<std::int32_t>(k * 4u)));
                    thunk.push_r32(Reg::eax);
                    const std::size_t free_at = thunk.size();
                    // E8 rel32 操作数由重定位表改写（COFF 符号 /
                    // LinkImage help+0x20）。
                    thunk.call_rel32(0);
                    subptr_text_relocations.push_back(
                        {thunk_offset +
                             static_cast<std::uint32_t>(free_at + 1),
                         "_krnl_MFree", kRelRel32});
                    thunk.add_r32_imm32(Reg::esp, 4);
                }
                thunk.pop_r32(Reg::edx);
                thunk.pop_r32(Reg::eax);
            }
            // C96-1：每方法“上次返回”槽（文本/字节集返回；整数/无返回无槽）。
            const std::string_view return_slot =
                ensure_subptr_return_slot(target, signature);
            emit_return_slot_sequence(thunk, thunk_offset, return_slot,
                                      signature.return_kind);
            // 恢复 callee-saved（外部 stdcall 调用者要求）：
            //   COFF：[ebp]=old ebp、[ebp-4]=old esi、[ebp-8]=old edi；
            //   LinkImage 额外 [ebp-12]=old ebx（后压先弹）。
            // LinkImage 的内层 `ret N` 已清掉转发帧，这里仍从 ebp 复位
            // esp，丢弃文本槽等残留，再按**外部**帧 `ret N`。
            if (subptr_link_image_abi) {
                thunk.lea_r32_mem(Reg::esp, mem(Reg::ebp, -12));
                thunk.pop_r32(Reg::ebx);
            } else {
                thunk.lea_r32_mem(Reg::esp, mem(Reg::ebp, -8));
            }
            thunk.pop_r32(Reg::edi);
            thunk.pop_r32(Reg::esi);
            thunk.pop_r32(Reg::ebp);
            thunk.ret_imm16(static_cast<std::uint16_t>(frame_bytes));
            std::vector<std::uint8_t> bytes = thunk.take();
            ProgramMethodInfo entry;
            entry.tag = target.tag;
            entry.index = static_cast<std::uint32_t>(i);
            entry.offset = thunk_offset;
            entry.size = static_cast<std::uint32_t>(bytes.size());
            entry.name = method_name;
            user_code.insert(user_code.end(), bytes.begin(), bytes.end());
            subptr_thunk_offsets.emplace(target.symbol, thunk_offset);
            subptr_thunks.push_back(std::move(entry));
        }
        if (!unsupported_subptr_targets.empty()) {
            std::string warning =
                "`&方法` stdcall 适配 thunk 未覆盖 " +
                std::to_string(unsupported_subptr_targets.size()) +
                " 个目标（数组/通用型形参等）：保留裸 cdecl 方法地址，"
                "外部 stdcall 调用者（COM/DLL/调用子程序）存在栈不平衡风险";
            for (const std::string& item : unsupported_subptr_targets) {
                warning += "；";
                warning += item;
            }
            warnings.push_back(std::move(warning));
        }
    }

    // D3-A：窗口工程每方法序言共享的全局/程序集结构、类幂等初始化 helper。
    // 放在全部用户方法码之后（SubPtr thunk 之后、prefix 插入之前），方法
    // 序言只保留 `call rel32`。helper 与调用点都在同一 code 记录内，prefix
    // 插入时整体平移、相对位移不变；非方法重定位带 ecode 绝对偏移进入
    // COFF/LinkImage 重定位表（与方法的处理完全一致）。
    GeneratedMethod global_struct_init_method;
    std::uint32_t global_struct_init_offset = 0xFFFFFFFFu;
    bool has_global_struct_init = false;
    if (!global_struct_init_call_sites.empty()) {
        ast::Method empty_fragment_template;
        const ast::Method& fragment_template =
            method_total != 0 ? program.methods[0] : empty_fragment_template;
        MethodCodegenOptions fragment_options = codegen_options;
        fragment_options.init_global_arrays = false;
        fragment_options.global_cleanup = false;
        fragment_options.global_struct_init_helper = false;
        // 符号作用域避开全部方法（1..method_total）与两类既有片段
        // （+1 init / +2 cleanup）。
        fragment_options.symbol_scope =
            static_cast<std::uint32_t>(method_total + 3);
        auto fragment = generate_global_struct_init_fragment(
            program, fragment_template, data_layout.value(),
            fragment_options, &warnings);
        if (!fragment.ok()) return fragment.status();
        global_struct_init_method = fragment.take();
        global_struct_init_offset =
            static_cast<std::uint32_t>(user_code.size());
        user_code.insert(user_code.end(),
                         global_struct_init_method.code.begin(),
                         global_struct_init_method.code.end());
        for (const std::uint32_t site : global_struct_init_call_sites) {
            const std::int64_t displacement =
                static_cast<std::int64_t>(global_struct_init_offset) -
                static_cast<std::int64_t>(site) - 5;
            if (displacement < INT32_MIN || displacement > INT32_MAX) {
                return common::Status::failure(
                    "codegen: global struct init helper call displacement "
                    "out of range");
            }
            write_u32(user_code, static_cast<std::size_t>(site) + 1,
                      static_cast<std::uint32_t>(
                          static_cast<std::int32_t>(displacement)));
        }
        has_global_struct_init = true;
        if (dump_method_layout) {
            std::fprintf(
                stderr,
                "method-layout: global-struct-init base=0x%X size=0x%X "
                "calls=%zu\n",
                global_struct_init_offset,
                static_cast<unsigned>(global_struct_init_method.code.size()),
                global_struct_init_call_sites.size());
        }
    }

    // 同节内用户方法调用：链接前直接回填 REL32；其余修正交给 COFF 重定位。
    // 符号按名驻留：全量发射（--no-prune）会有数百万条重定位，逐条保存
    // std::string 会在 32 位进程里耗尽堆；这里只存驻留下标。
    struct PendingRelocation {
        std::uint32_t offset = 0;
        std::uint32_t symbol = 0;  // relocation_symbol_names 下标
        std::uint16_t type = 0x0006;
    };
    std::size_t total_fixups = 0;
    for (const GeneratedMethod& method : generated) {
        total_fixups += method.fixups.size();
    }
    if (has_global_struct_init) {
        total_fixups += global_struct_init_method.fixups.size();
    }
    // 逐条重定位的大表一次预留到精确条数，避免几十 MB 的 vector 反复
    // 翻倍拷贝（client 约 265 万条）。
    std::vector<PendingRelocation> relocations;
    relocations.reserve(total_fixups);
    std::vector<std::string> relocation_symbol_names;
    relocation_symbol_names.reserve(4096);
    std::unordered_map<std::string, std::uint32_t, CoffStringHash,
                       CoffStringEqual>
        relocation_symbol_ids;
    relocation_symbol_ids.reserve(4096);
    const auto relocation_symbol_id =
        [&](std::string_view symbol) -> std::uint32_t {
        // 先查再插：unordered_map::emplace 在重复键时也会先构造节点，
        // 会对每条重定位都复制一次符号串（client 约 265 万次）。
        const auto found = relocation_symbol_ids.find(symbol);
        if (found != relocation_symbol_ids.end()) return found->second;
        const std::uint32_t id =
            static_cast<std::uint32_t>(relocation_symbol_names.size());
        relocation_symbol_names.emplace_back(symbol);
        relocation_symbol_ids.emplace(relocation_symbol_names.back(), id);
        return id;
    };
    // fixup 符号驻留表的稠密 id → 重定位符号 id（0 = 尚未解析）。
    // 所有方法共享同一个 FixupSymbolPool，因此逐条 fixup 不再做字符串
    // 哈希：client 重定位符号从 265 万次查找降到 3.6 万次。
    const FixupSymbolPool* cached_pool = nullptr;
    std::vector<std::uint32_t> pool_relocation_ids;
    const auto fixup_relocation_id =
        [&](const FixupSymbolPool* pool,
            const GlobalFixup& fixup) -> std::uint32_t {
        if (pool == nullptr) return relocation_symbol_id(fixup.symbol);
        if (pool != cached_pool) {
            cached_pool = pool;
            pool_relocation_ids.assign(pool->names.size(), 0);
        }
        if (fixup.symbol_id < pool_relocation_ids.size()) {
            const std::uint32_t cached =
                pool_relocation_ids[fixup.symbol_id];
            if (cached != 0) return cached - 1;
            const std::uint32_t id = relocation_symbol_id(fixup.symbol);
            pool_relocation_ids[fixup.symbol_id] = id + 1;
            return id;
        }
        return relocation_symbol_id(fixup.symbol);
    };
    // C91-1：SubPtr 文本复制 helper / 槽释放的 `_krnl_MMalloc`、
    // `_krnl_MFree` 与 econst 空串引用。偏移已在发射时记为 ecode 绝对
    // 偏移；此处只补符号 id（后续 prefix 插入会统一下移）。
    for (const SubPtrTextRelocation& item : subptr_text_relocations) {
        PendingRelocation relocation;
        relocation.offset = item.offset;
        relocation.symbol = relocation_symbol_id(item.symbol);
        relocation.type = item.type;
        relocations.push_back(relocation);
    }
    std::vector<SubPtrTextRelocation>().swap(subptr_text_relocations);
    trace_peak_memory("codegen.before_fixups");
    cg_phase("pre-fixups");
    // D3-A：方法码与共享全局结构初始化 helper 共用同一套 fixup 解析
    // （base 为该方法/片段在 ecode 内的起点）。
    const auto resolve_code_fixups =
        [&](GeneratedMethod& gen,
            std::uint32_t base) -> common::Status {
        for (const GlobalFixup& fixup : gen.fixups) {
            // W20d+SubPtr：`mov eax,imm32` 的 imm32 是目标在 ecode 内的
            // 偏移（addend）。COFF 路径下优先是 stdcall 适配 thunk 偏移
            // （ECL `&方法` 语义）；LinkImage/异构形参帧时退回方法偏移。
            // 实际地址由链接器按 DIR32 重定位补齐：
            //   目标 = S(ecode 节符号) + A(thunk/方法偏移)。
            // ECL 静态编译的 `push <方法地址>` 也是同样语义的 DIR32。
            if (fixup.type == kRelMethodDelta) {
                const auto target = method_offsets.find(fixup.symbol);
                if (target == method_offsets.end()) {
                    return common::Status::failure(
                        "codegen: SubPtr target method symbol " +
                        std::string(fixup.symbol) +
                        " is not emitted");
                }
                const std::size_t addend_pos =
                    static_cast<std::size_t>(base) + fixup.code_offset;
                if (addend_pos + 4 > user_code.size()) {
                    return common::Status::failure(
                        "codegen: SubPtr fixup offset out of range");
                }
                // `&方法` 指向 stdcall 适配 thunk（ECL 语义）；无 thunk
                // （LinkImage 或形参帧不同构）时保持裸方法地址。
                std::uint32_t addend = target->second;
                const auto thunk = subptr_thunk_offsets.find(fixup.symbol);
                if (thunk != subptr_thunk_offsets.end()) {
                    addend = thunk->second;
                }
                write_u32(user_code, addend_pos, addend);
                PendingRelocation relocation;
                relocation.offset =
                    static_cast<std::uint32_t>(addend_pos);
                relocation.symbol = relocation_symbol_id("ecode");
                relocation.type = kRelDir32;
                relocations.push_back(relocation);
                continue;
            }
            if (fixup.type == kRelRel32 &&
                fixup.symbol.rfind(kMethodSymbolPrefix, 0) == 0) {
                const auto target = method_offsets.find(fixup.symbol);
                if (target == method_offsets.end()) {
                    return common::Status::failure(
                        "codegen: call to method symbol " +
                        std::string(fixup.symbol) + " is not emitted");
                }
                const std::int64_t next =
                    static_cast<std::int64_t>(base) +
                    static_cast<std::int64_t>(fixup.code_offset) + 4;
                const std::int64_t displacement =
                    static_cast<std::int64_t>(target->second) - next;
                if (displacement < INT32_MIN ||
                    displacement > INT32_MAX) {
                    return common::Status::failure(
                        "codegen: method call displacement out of range");
                }
                write_u32(user_code,
                          static_cast<std::size_t>(base) +
                              fixup.code_offset,
                          static_cast<std::uint32_t>(
                              static_cast<std::int32_t>(displacement)));
                continue;
            }
            PendingRelocation relocation;
            relocation.offset = base + fixup.code_offset;
            relocation.symbol = fixup_relocation_id(
                gen.fixup_symbols.get(), fixup);
            relocation.type = fixup.type;
            relocations.push_back(relocation);
        }
        // fixup 已消费，立即释放其符号串，降低全量发射峰值。
        std::vector<GlobalFixup>().swap(gen.fixups);
        return {};
    };
    for (std::size_t i = 0; i < generated.size(); ++i) {
        if (auto status =
                resolve_code_fixups(generated[i], method_base[i]);
            !status.ok()) {
            return status;
        }
    }
    if (has_global_struct_init) {
        if (auto status = resolve_code_fixups(global_struct_init_method,
                                              global_struct_init_offset);
            !status.ok()) {
            return status;
        }
    }
    trace_peak_memory("codegen.after_fixups");
    cg_phase("fixups");

    // R15-12：合成启动是否需要全局容器生命周期片段。判据与
    // emit_global_initializers_in_order / emit_global_cleanup_in_order
    // 一致：定长数组、结构/类、`对象`、`变体型` 需要构造；数组（含动态，
    // 运行期可能分配过块）、结构/类/对象/变体需要析构清理。
    bool synthetic_lifecycle_needed = false;
    if (synthetic_startup) {
        for (const DataVariable& data : data_layout.value().variables) {
            if (data.suppress_lifecycle) continue;
            if (data.is_array || data.is_struct || data.is_class ||
                data.type == ValueType::Object ||
                data.type == ValueType::Variant) {
                synthetic_lifecycle_needed = true;
                break;
            }
        }
    }
    // 合成启动包装里的 init/cleanup 调用点（prefix 内偏移 = ecode 偏移，
    // prefix 从 0 开始）；片段偏移要等前缀插入后才确定，故先记录后回填。
    std::uint32_t synthetic_init_call_at = 0xFFFFFFFFu;
    std::uint32_t synthetic_cleanup_call_at = 0xFFFFFFFFu;
    // 批 82（C82-3）：窗口启动包装只用于合成启动（无显式
    // `_启动子程序`）。显式启动工程无论启动方法内是否含 `载入`，都不再
    // 前置自动载入窗口（用户 2026-11-19 决策“按 ECL 的来”：ECL 实测对
    // 显式启动且方法内无 `载入` 的工程 0 窗口、立即 exit 0）。
    if (synthetic_startup) {
        WindowStartupHooks wrapper;
        EmitContext startup_context;
        startup_context.image = options.window_image;
        startup_context.synthetic_lifecycle = synthetic_lifecycle_needed;
        startup_context.startup_hooks = &wrapper;
        if (auto status =
                options.window_backend->emit_startup_hooks(startup_context);
            !status.ok()) {
            return status;
        }
        synthetic_init_call_at = wrapper.lifecycle_init_call_rel32_offset;
        synthetic_cleanup_call_at =
            wrapper.lifecycle_cleanup_call_rel32_offset;
        std::vector<std::uint8_t> prefix = std::move(wrapper.code);
        const std::uint32_t prefix_size =
            static_cast<std::uint32_t>(prefix.size());
        // 方法偏移与已有重定位整体后移。
        for (std::uint32_t& base : method_base) base += prefix_size;
        for (auto& item : subptr_thunk_offsets) item.second += prefix_size;
        for (ProgramMethodInfo& info : subptr_thunks) info.offset += prefix_size;
        // C92-0：SubPtr 文本复制 helper 若在 prefix 之前发射，其偏移也要
        // 后移。SubPtr thunk 内的 rel32 是发射时算好的相对位移（随整体平移
        // 不变），但之后 vtable/COM thunk 复用该 helper 时需要用最终偏移
        // 重新计算 rel32。
        if (subptr_text_copy_offset != 0xFFFFFFFFu) {
            subptr_text_copy_offset += prefix_size;
        }
        const std::uint32_t ecode_symbol_id =
            relocation_symbol_id("ecode");
        for (PendingRelocation& relocation : relocations) {
            // SubPtr 的 `ecode` DIR32：imm32 是方法在 ecode 内的偏移
            // （addend），必须随整体后移同步 +prefix_size。
            if (relocation.type == kRelDir32 &&
                relocation.symbol == ecode_symbol_id &&
                relocation.offset + 4 <= user_code.size()) {
                write_u32(user_code, relocation.offset,
                          read_u32(user_code, relocation.offset) +
                              prefix_size);
            }
            relocation.offset += prefix_size;
        }
        PendingRelocation loadwin;
        loadwin.offset = wrapper.loadwin_rel32_offset;
        // R15-13：合成启动按 ECL 用 `_krnl_MLoadBeginWin(tag)`（单参、
        // 非模态）。显式启动不再有包装层（C82-3）。
        loadwin.symbol = relocation_symbol_id("_krnl_MLoadBeginWin");
        loadwin.type = kRelRel32;
        relocations.push_back(loadwin);
        if (wrapper.message_loop_rel32_offset != 0xFFFFFFFFu) {
            PendingRelocation loop;
            loop.offset = wrapper.message_loop_rel32_offset;
            loop.symbol = relocation_symbol_id("_krnl_MMessageLoop");
            loop.type = kRelRel32;
            relocations.push_back(loop);
        }
        trace_peak_memory("codegen.before_prefix_insert");
        user_code.insert(user_code.begin(), prefix.begin(), prefix.end());
        if (dump_method_layout) {
            std::fprintf(stderr, "method-layout: prefix=0x%X\n",
                         static_cast<unsigned>(prefix.size()));
        }
        trace_peak_memory("codegen.after_prefix_insert");
    }

    // R15-12：合成启动的全局容器 init/cleanup 片段。位置在全部用户方法
    // （已含 prefix）之后、vtable 节之前；方法与片段调用均为 ecode 内
    // REL32，直接回填；其余重定位带绝对 code 偏移交给 COFF。
    GeneratedMethod synthetic_init_method;
    GeneratedMethod synthetic_cleanup_method;
    std::uint32_t synthetic_init_offset = 0;
    std::uint32_t synthetic_cleanup_offset = 0;
    bool has_synthetic_lifecycle = false;
    if (synthetic_lifecycle_needed) {
        ast::Method empty_fragment_template;
        const ast::Method& fragment_template =
            method_total != 0 ? program.methods[0] : empty_fragment_template;
        MethodCodegenOptions fragment_options = codegen_options;
        fragment_options.init_global_arrays = false;
        fragment_options.global_cleanup = false;
        // 批 81（C81-1b）：LinkImage 导出路径的全局 init/cleanup 片段也走
        // help 向量（片段最终并入 code 记录，不能留 COFF 符号）。
        fragment_options.call_abi = options.export_link_image_data
                                        ? CallAbi::kLinkImage
                                        : CallAbi::kCoff;
        // 片段与方法码共用目标 ABI / 方法表 / 库表；符号作用域避开全部
        // 方法（method_total）与模块 init 片段（+1）。
        std::unordered_map<std::string_view, std::uint32_t, CoffStringHash,
                           CoffStringEqual>
            fragment_method_offsets;
        fragment_method_offsets.reserve(order.size() * 2 + 1);
        for (std::size_t i = 0; i < order.size(); ++i) {
            fragment_method_offsets.emplace(methods.methods[order[i]].symbol,
                                            method_base[i]);
        }
        const auto append_synthetic_fragment =
            [&](GeneratedMethod& fragment, const char* label,
                std::uint32_t& out_base) -> common::Status {
            const std::uint32_t base =
                static_cast<std::uint32_t>(user_code.size());
            out_base = base;
            for (const GlobalFixup& fixup : fragment.fixups) {
                if (fixup.code_offset + 4 > fragment.code.size()) {
                    return common::Status::failure(
                        std::string("codegen: ") + label +
                        " fixup offset out of range");
                }
                if (fixup.type == kRelMethodDelta) {
                    const auto target =
                        fragment_method_offsets.find(fixup.symbol);
                    if (target == fragment_method_offsets.end()) {
                        return common::Status::failure(
                            std::string("codegen: ") + label +
                            " SubPtr target method symbol " +
                            std::string(fixup.symbol) + " is not emitted");
                    }
                    write_u32(fragment.code, fixup.code_offset,
                              target->second);
                    PendingRelocation relocation;
                    relocation.offset = base + fixup.code_offset;
                    relocation.symbol = relocation_symbol_id("ecode");
                    relocation.type = kRelDir32;
                    relocations.push_back(std::move(relocation));
                    continue;
                }
                if (fixup.type == kRelRel32 &&
                    fixup.symbol.rfind(kMethodSymbolPrefix, 0) == 0) {
                    const auto target =
                        fragment_method_offsets.find(fixup.symbol);
                    if (target == fragment_method_offsets.end()) {
                        return common::Status::failure(
                            std::string("codegen: ") + label +
                            " call to method symbol " +
                            std::string(fixup.symbol) + " is not emitted");
                    }
                    const std::int64_t next =
                        static_cast<std::int64_t>(base) +
                        static_cast<std::int64_t>(fixup.code_offset) + 4;
                    const std::int64_t displacement =
                        static_cast<std::int64_t>(target->second) - next;
                    if (displacement < INT32_MIN ||
                        displacement > INT32_MAX) {
                        return common::Status::failure(
                            std::string("codegen: ") + label +
                            " call displacement out of range");
                    }
                    write_u32(fragment.code, fixup.code_offset,
                              static_cast<std::uint32_t>(
                                  static_cast<std::int32_t>(displacement)));
                    continue;
                }
                PendingRelocation relocation;
                relocation.offset = base + fixup.code_offset;
                relocation.symbol = fixup_relocation_id(
                    fragment.fixup_symbols.get(), fixup);
                relocation.type = fixup.type;
                relocations.push_back(std::move(relocation));
            }
            std::vector<GlobalFixup>().swap(fragment.fixups);
            user_code.insert(user_code.end(), fragment.code.begin(),
                             fragment.code.end());
            return {};
        };
        const auto emit_and_append =
            [&](bool cleanup) -> common::Status {
            MethodCodegenOptions options_for_fragment = fragment_options;
            options_for_fragment.symbol_scope = static_cast<std::uint32_t>(
                method_total + (cleanup ? 2u : 1u));
            auto fragment = cleanup
                                ? generate_global_cleanup_fragment(
                                      program, fragment_template,
                                      data_layout.value(),
                                      options_for_fragment, &warnings)
                                : generate_global_init_fragment(
                                      program, fragment_template,
                                      data_layout.value(),
                                      options_for_fragment, &warnings);
            if (!fragment.ok()) return fragment.status();
            GeneratedMethod& target =
                cleanup ? synthetic_cleanup_method : synthetic_init_method;
            std::uint32_t& target_offset =
                cleanup ? synthetic_cleanup_offset : synthetic_init_offset;
            target = fragment.take();
            return append_synthetic_fragment(
                target, cleanup ? "global cleanup fragment"
                                : "global init fragment",
                target_offset);
        };
        // 只有动态数组需要清理时 init 片段是空体（prologue+ret），仍保留
        // 以便包装层两个调用点对称。
        if (auto status = emit_and_append(false); !status.ok()) {
            return status;
        }
        if (auto status = emit_and_append(true); !status.ok()) {
            return status;
        }
        has_synthetic_lifecycle = true;
        const auto patch_wrapper_call =
            [&](std::uint32_t at, std::uint32_t target) -> common::Status {
            if (at == 0xFFFFFFFFu) return {};
            if (at + 4 > user_code.size()) {
                return common::Status::failure(
                    "codegen: synthetic startup call patch out of range");
            }
            write_u32(user_code, at, target - (at + 4));
            return {};
        };
        if (auto status =
                patch_wrapper_call(synthetic_init_call_at,
                                   synthetic_init_offset);
            !status.ok()) {
            return status;
        }
        if (auto status =
                patch_wrapper_call(synthetic_cleanup_call_at,
                                   synthetic_cleanup_offset);
            !status.ok()) {
            return status;
        }
    }

    // CLASS-MODEL 2b：每类生成只读 vtable 数据节。
    //   slot0 = 销毁 wrapper（调用方 `push obj`，wrapper 不弹对象）
    //   slot1 = 克隆 helper（EAX 入 / EAX 出）
    //   slot2.. = 用户方法（ECL 槽序）；值为按签名生成的 stdcall thunk
    //             偏移（外部 `取类方法地址`/COM 回调按 `ret N` 调用）。
    // 数据节中每个非 0 槽登记 `ecode` DIR32 重定位，addend 即 thunk 偏移
    // （语义与 `&方法` 的 ecode+addend 完全一致）。
    MinimalDataSection vtable_section;
    bool has_vtable_section = false;
    // C24-7：类方法裁剪后走共享槽桩的 vtable 槽数（LinkImage 诊断用）。
    std::size_t class_stub_slot_count = 0;
    // R25-C2：slot0/slot1 wrapper 生成失败诊断延迟到“最终保留哪些 vtable
    // 块”确定之后（R18-R4 裁剪）。被裁掉的块不发射，其占位 0 不是缺口，
    // 不能报 warning；只有最终进入 const/数据节的块才告警。
    struct VtableWrapperDiagnostic {
        std::size_t class_index = 0;
        std::string symbol;         // `__ecxx_vt_<type_code>`，用于匹配保留集合
        std::string slot0_message;  // 非空 = slot0 wrapper 生成失败
        std::string slot1_message;  // 非空 = slot1 clone helper 生成失败
    };
    std::vector<VtableWrapperDiagnostic> vtable_wrapper_diags;
    // 2b-3：slot0/slot1 wrapper 也在 ecode 内；其文本常量/静态块/命令符号
    // 必须与普通方法一样并入工程池（否则链接期命令表/常量池缺项）。
    std::vector<GeneratedMethod> vtable_wrapper_methods;
    // R15-11：合成启动允许窗口工程没有用户方法；vtable wrapper 需要一份
    // 方法 Context 作为 ABI 模板，方法数为 0 时跳过（无代码可实例化类）。
    if (codegen_options.class_model_vtable && method_total != 0) {
        static constexpr std::uint8_t kRepMovsd[] = {0xF3, 0xA5};
        // 最终（prefix 之后）方法偏移：symbol → ecode 内偏移。
        std::unordered_map<std::string_view, std::uint32_t, CoffStringHash,
                           CoffStringEqual>
            final_method_offsets;
        final_method_offsets.reserve(order.size() * 2 + 1);
        for (std::size_t i = 0; i < order.size(); ++i) {
            final_method_offsets.emplace(methods.methods[order[i]].symbol,
                                         method_base[i]);
        }

        // ---- CLASS-MODEL 2b-3：slot0 销毁 wrapper / slot1 克隆 helper ----
        // 形状来源：ECL cls1b 0x2D7/0x2F6、cls2a 0x6FA/0x6FB（只读 +
        // 公开方法名不占槽）；见 docs/reference/class-model-2b-vtable-plan.md §5.3。
        //
        // slot0：外部调用 `push obj; call [vtable]` 进入时
        //   [esp]=retaddr、[esp+4]=obj；`push ebx` 后 obj 在 [esp+8]。
        //   push ebx; mov ebx,[esp+8]           ; ebx = obj，保存调用方 ebx
        //   派生→基逐个 call <_销毁>             ; helper 自行清栈
        //   [释放拥有型字段：复用 emit_owned_fields_destroy_ptr]
        //   pop ebx; ret                         ; 不弹对象
        // 无 `_销毁` 且无拥有字段时共享裸 `C3`。
        //
        // slot1：EAX 入 / EAX 出。
        //   push esi/edi/ebx（保持 callee-saved，ECL 本身不保证）
        //   esi=src; MMalloc(size); edi=new; 保存 new
        //   rep movsd 复制 size/4 个 dword（含 +0 vtable 指针）
        //   深拷贝拥有型字段（复用 emit_owned_fields_clone_fields）
        //   pop eax(new); pop ebx/edi/esi; ret
        std::uint32_t shared_bare_ret = 0xFFFFFFFFu;
        const auto ensure_shared_bare_ret = [&]() -> std::uint32_t {
            if (shared_bare_ret == 0xFFFFFFFFu) {
                shared_bare_ret =
                    static_cast<std::uint32_t>(user_code.size());
                user_code.push_back(0xC3);  // 裸 ret
            }
            return shared_bare_ret;
        };
        // 把 scratch Context 的机器码接到 ecode 末尾并解析 fixup：
        //   * 方法调用（REL32）直接回填（方法偏移已最终）；
        //   * `ecode` DIR32 交给 COFF 重定位；
        //   * 其余外部符号（_krnl_* / 库命令 / 数据符号）进工程重定位表。
        const auto finish_vtable_wrapper =
            [&](detail::Context& ctx) -> common::Result<std::uint32_t> {
            if (ctx.text_helper_needed) detail::emit_text_concat_helper(ctx);
            if (ctx.text_cmp_needed) detail::emit_text_cmp_helper(ctx);
            if (ctx.text_prefix_needed) detail::emit_text_prefix_helper(ctx);
            if (ctx.bin_copy_needed) detail::emit_bin_copy_helper(ctx);
            if (ctx.bin_concat_needed) detail::emit_bin_concat_helper(ctx);
            if (ctx.bin_cmp_needed) detail::emit_bin_cmp_helper(ctx);
            if (ctx.text_copy_needed) detail::emit_text_copy_helper(ctx);
            if (ctx.safe_text_free_needed) {
                detail::emit_safe_text_free_helper_body(ctx);
            }
            if (ctx.emitter.unbound_label_count() != 0) {
                return common::Status::failure(
                    "codegen: unbound label in vtable wrapper");
            }
            const std::uint32_t base =
                static_cast<std::uint32_t>(user_code.size());
            std::vector<std::uint8_t> bytes = ctx.emitter.take();
            for (const GlobalFixup& fixup : ctx.fixups) {
                if (fixup.code_offset + 4 > bytes.size()) {
                    return common::Status::failure(
                        "codegen: vtable wrapper fixup offset out of range");
                }
                if (fixup.type == kRelMethodDelta) {
                    const auto target =
                        final_method_offsets.find(fixup.symbol);
                    if (target == final_method_offsets.end()) {
                        return common::Status::failure(
                            "codegen: vtable wrapper SubPtr target method "
                            "symbol " + std::string(fixup.symbol) +
                            " is not emitted");
                    }
                    write_u32(bytes, fixup.code_offset, target->second);
                    PendingRelocation relocation;
                    relocation.offset = base + fixup.code_offset;
                    relocation.symbol = relocation_symbol_id("ecode");
                    relocation.type = kRelDir32;
                    relocations.push_back(relocation);
                    continue;
                }
                if (fixup.type == kRelRel32 &&
                    fixup.symbol.rfind(kMethodSymbolPrefix, 0) == 0) {
                    const auto target =
                        final_method_offsets.find(fixup.symbol);
                    if (target == final_method_offsets.end()) {
                        return common::Status::failure(
                            "codegen: vtable wrapper call to method symbol " +
                            std::string(fixup.symbol) +
                            " is not emitted");
                    }
                    const std::int64_t next =
                        static_cast<std::int64_t>(base) +
                        static_cast<std::int64_t>(fixup.code_offset) + 4;
                    const std::int64_t displacement =
                        static_cast<std::int64_t>(target->second) - next;
                    if (displacement < INT32_MIN ||
                        displacement > INT32_MAX) {
                        return common::Status::failure(
                            "codegen: vtable wrapper call displacement out "
                            "of range");
                    }
                    write_u32(bytes, fixup.code_offset,
                              static_cast<std::uint32_t>(
                                  static_cast<std::int32_t>(displacement)));
                    continue;
                }
                PendingRelocation relocation;
                relocation.offset = base + fixup.code_offset;
                relocation.symbol = fixup_relocation_id(
                    ctx.shared != nullptr
                        ? ctx.shared->fixup_symbol_pool.get()
                        : nullptr,
                    fixup);
                relocation.type = fixup.type;
                relocations.push_back(relocation);
            }
            user_code.insert(user_code.end(), bytes.begin(), bytes.end());
            GeneratedMethod aux;
            aux.layout = std::move(ctx.layout);
            aux.text_constants = std::move(ctx.text_constants);
            aux.static_blocks = std::move(ctx.static_blocks);
            aux.command_symbols = std::move(ctx.command_symbols);
            aux.library_calls = ctx.library_calls;
            aux.dynamic_calls = ctx.dynamic_calls;
            aux.dynamic_text_calls = ctx.dynamic_text_calls;
            aux.dll_calls = ctx.dll_calls;
            aux.array_heap_allocs = ctx.array_heap_allocs;
            aux.array_heap_frees = ctx.array_heap_frees;
            aux.struct_copies = ctx.struct_copies;
            aux.struct_transfers = ctx.struct_transfers;
            aux.member_accesses = ctx.member_accesses;
            aux.user_calls = ctx.user_calls;
            aux.recursive_calls = ctx.recursive_calls;
            aux.class_ctors = ctx.class_ctors;
            aux.class_dtors = ctx.class_dtors;
            aux.self_member_accesses = ctx.self_member_accesses;
            aux.property_reads = ctx.property_reads;
            aux.property_writes = ctx.property_writes;
            vtable_wrapper_methods.push_back(std::move(aux));
            return base;
        };
        // wrapper 的常量/静态块符号作用域与方法数+1（init 片段）错开。
        std::uint32_t wrapper_scope_next =
            static_cast<std::uint32_t>(method_total + 2);
        const auto emit_destroy_wrapper =
            [&](const ClassLayout& cls) -> common::Result<std::uint32_t> {
            detail::Context ctx(program, program.methods[method_index],
                                data_layout.value(), codegen_options,
                                &warnings);
            ctx.symbol_scope = wrapper_scope_next++;
            bool has_dtor = false;
            for (const ClassLayout* item :
                 detail::class_dtor_lineage(ctx, cls)) {
                if (item->dtor_tag != 0) {
                    has_dtor = true;
                    break;
                }
            }
            const bool has_owned =
                detail::struct_fields_have_owned_fields(ctx, cls.fields);
            if (!has_dtor && !has_owned) return ensure_shared_bare_ret();
            X86Emitter& e = ctx.emitter;
            e.push_r32(Reg::ebx);
            e.mov_r32_mem(Reg::ebx, mem(Reg::esp, 8));  // ebx = obj
            e.mov_r32_r32(Reg::eax, Reg::ebx);
            for (const ClassLayout* item :
                 detail::class_dtor_lineage(ctx, cls)) {
                if (item->dtor_tag == 0) continue;
                // 被调 `_销毁` 不保存 EBX/EAX：每轮从栈重载对象。
                e.mov_r32_mem(Reg::eax, mem(Reg::esp, 8));
                if (auto status = detail::emit_class_lifecycle_call_ptr(
                        ctx, item->dtor_tag, Reg::eax, false);
                    !status.ok()) {
                    return status;
                }
            }
            if (has_owned) {
                e.mov_r32_mem(Reg::ebx, mem(Reg::esp, 8));
                if (auto status = detail::emit_owned_fields_destroy_ptr(
                        ctx, cls.fields, Reg::ebx);
                    !status.ok()) {
                    return status;
                }
            }
            e.pop_r32(Reg::ebx);
            e.ret();  // 不弹对象；调用方随后 push obj; call MFree
            return finish_vtable_wrapper(ctx);
        };
        const auto emit_clone_helper =
            [&](const ClassLayout& cls) -> common::Result<std::uint32_t> {
            if (cls.size == 0 || cls.size % 4 != 0) {
                return common::Status::failure(
                    "codegen: class size is not 4B aligned for clone helper");
            }
            detail::Context ctx(program, program.methods[method_index],
                                data_layout.value(), codegen_options,
                                &warnings);
            ctx.symbol_scope = wrapper_scope_next++;
            X86Emitter& e = ctx.emitter;
            e.push_r32(Reg::esi);
            e.push_r32(Reg::edi);
            e.push_r32(Reg::ebx);
            e.mov_r32_r32(Reg::esi, Reg::eax);  // 源对象
            e.push_imm32(cls.size);
            detail::emit_heap_call(ctx, "_krnl_MMalloc");
            e.add_r32_imm32(Reg::esp, 4);
            e.mov_r32_r32(Reg::edi, Reg::eax);  // 新块
            e.push_r32(Reg::eax);               // 返回值保护
            e.mov_r32_imm32(Reg::ecx, cls.size / 4u);
            e.emit_raw_bytes(kRepMovsd);        // 含 +0 vtable 指针
            e.mov_r32_r32(Reg::ebx, Reg::edi);
            e.sub_r32_imm32(Reg::ebx, cls.size);
            e.sub_r32_imm32(Reg::esi, cls.size);
            std::vector<std::uint32_t> class_path;
            if (auto status = detail::emit_owned_fields_clone_fields(
                    ctx, cls.fields, 0, class_path);
                !status.ok()) {
                return status;
            }
            e.pop_r32(Reg::eax);
            e.pop_r32(Reg::ebx);
            e.pop_r32(Reg::edi);
            e.pop_r32(Reg::esi);
            e.ret();
            return finish_vtable_wrapper(ctx);
        };
        const auto& classes = data_layout.value().classes;
        // D2（2026-12-01）：LinkPlan 判定整类不可达的类不发射 vtable 及
        // slot0/slot1 wrapper（ECL f_dead_class 与无该类基线逐字节相同）。
        // 类类型只有在被可达代码/类型引用时才会进 keep_types；动态取址与
        // EPK 导出类由 LinkPlan 整类保留，仍在集合内。无 LinkPlan
        // （--no-prune / 全量发射）时保持全量。
        //
        // `keep_types` 之外还接受“已被代码引用的 vtable 符号”：运行期克隆
        // 分派/类身份比较会在方法体内按 `__ecxx_vt_*` 直接引用类 vtable
        // （手工构造的 LinkPlan 可能不含 keep_types）。此时按 COFF 全量
        // 语义保留该块；否则链接出的 `__ecxx_vt_*` 重定位会悬空。
        std::unordered_set<std::string> referenced_vtable_symbols;
        for (const PendingRelocation& relocation : relocations) {
            if (relocation.symbol >= relocation_symbol_names.size()) continue;
            const std::string& name =
                relocation_symbol_names[relocation.symbol];
            if (name.rfind("__ecxx_vt_", 0) == 0) {
                referenced_vtable_symbols.insert(name);
            }
        }
        const auto class_kept_for_vtable = [&](const ClassLayout& cls) {
            if (options.link_plan == nullptr) return true;
            if (options.link_plan->keep_types.find(cls.type_code) !=
                options.link_plan->keep_types.end()) {
                return true;
            }
            return referenced_vtable_symbols.find(
                       class_vtable_symbol(cls.type_code)) !=
                   referenced_vtable_symbols.end();
        };
        std::vector<std::uint32_t> slot0_offsets(classes.size(), 0);
        std::vector<std::uint32_t> slot1_offsets(classes.size(), 0);
        vtable_wrapper_diags.reserve(classes.size());
        for (std::size_t ci = 0; ci < classes.size(); ++ci) {
            const ClassLayout& cls = classes[ci];
            if (!class_kept_for_vtable(cls)) continue;
            VtableWrapperDiagnostic diag;
            diag.class_index = ci;
            diag.symbol = class_vtable_symbol(cls.type_code);
            if (auto slot0 = emit_destroy_wrapper(cls); slot0.ok()) {
                slot0_offsets[ci] = slot0.value();
            } else {
                diag.slot0_message =
                    "vtable: 类 \"" +
                    std::string(ast::string_at(program, cls.name)) +
                    "\" 销毁 wrapper 生成失败，slot0 占位 0：" +
                    slot0.status().message();
            }
            if (auto slot1 = emit_clone_helper(cls); slot1.ok()) {
                slot1_offsets[ci] = slot1.value();
            } else {
                diag.slot1_message =
                    "vtable: 类 \"" +
                    std::string(ast::string_at(program, cls.name)) +
                    "\" 克隆 helper 生成失败，slot1 占位 0：" +
                    slot1.status().message();
            }
            if (!diag.slot0_message.empty() || !diag.slot1_message.empty()) {
                vtable_wrapper_diags.push_back(std::move(diag));
            }
        }

        const auto emit_stdcall_thunk =
            [&](const UserMethodTarget& target,
                std::uint32_t target_offset) -> common::Result<std::uint32_t> {
            const SubPtrThunkInfo signature = subptr_thunk_info(
                program, data_layout.value(),
                program.methods[target.index]);
            if (!signature.supported) {
                return common::Status::failure(
                    "vtable thunk unsupported");
            }
            // C93-1：LinkImage/EPK 的方法自身已是 callee-clean `ret N`
            // （N == external_bytes == internal_bytes），转发帧/文本槽逻辑
            // 与 COFF 相同；差别只在 callee-saved：
            //   * LinkImage 方法内 `mov ebx,<help/cmd>; call` 不恢复 ebx，
            //     而 COM/vtable 外部调用者要求 ebx/esi/edi 保持，因此额外
            //     保存 ebx（与 `&方法` SubPtr thunk 一致，b91 §7.1）；
            //   * 已压寄存器 8B（esi/edi）或 12B（+ebx），槽基址与尾声随
            //     之调整；COFF 字节保持原样。
            const bool thunk_link_image_abi =
                codegen_options.call_abi != CallAbi::kCoff;
            const std::uint32_t saved_bytes =
                thunk_link_image_abi ? 12u : 8u;
            // C92-0：与 C91-1 的 `&方法` SubPtr thunk 同一所有权缺陷。COM/
            // vtable 外部调用者传文本 4B 指针值；若原样入槽，方法体按
            // “槽内值归自己所有”的规则释放旧值时就会释放外部内存
            // （UAF/0xC0000374）。因此本 thunk 也把外部 char* 复制成自有
            // 堆块（NULL → econst 空串），调用后按槽当前值 MFree；外部指针
            // 永不释放。复制 helper 与 SubPtr 共用（已发射则直接复用）。
            bool has_text_params = false;
            bool has_bin_copy_params = false;  // 值字节集：深拷贝 + 释放
            for (std::size_t k = 0;
                 k < signature.text_param_is_text.size(); ++k) {
                const bool is_text =
                    signature.text_param_is_text[k] != 0;
                const bool is_value =
                    k < signature.text_param_is_value.size() &&
                    signature.text_param_is_value[k] != 0;
                if (is_text) {
                    has_text_params = true;
                } else if (is_value) {
                    has_bin_copy_params = true;
                }
                // 否则为 `参考`/`可空` 字节集：b99 黄金证据（样本1.e
                // 参考读/参考写/可空读）证明 ECL 外部 ABI 就是“调用方
                // 4B 槽地址”（可空再 +4B flag），与方法内部 `[ebp+disp]`
                // 同一层间接，thunk 原样直通即可（下方形参循环跳过桥接）。
            }
            const bool has_bridge_params =
                has_text_params || has_bin_copy_params;
            // C98-1：值字节集形参与文本同构——外部块基址深拷贝成自有副本
            // 后入槽，调用后按槽当前值 MFree 副本；外部块不落槽、永不释放。
            // helper 必须先于 thunk 落位，thunk_offset 才是最终起始偏移。
            if (has_text_params) (void)ensure_subptr_text_copy();
            if (has_bin_copy_params) (void)ensure_subptr_bin_copy();
            const std::uint32_t thunk_offset =
                static_cast<std::uint32_t>(user_code.size());
            X86Emitter thunk;
            thunk.set_record_text(false);
            thunk.push_r32(Reg::ebp);
            thunk.mov_r32_r32(Reg::ebp, Reg::esp);
            thunk.push_r32(Reg::esi);
            thunk.push_r32(Reg::edi);
            if (thunk_link_image_abi) thunk.push_r32(Reg::ebx);
            thunk.lea_r32_mem(Reg::esi, mem(Reg::ebp, 8));
            const std::uint32_t frame_bytes = signature.external_bytes;
            // C39-2：COM vtable 等外部调用者的文本实参是 4B 指针值；cdecl
            // 类方法内部接收“文本槽地址”。同 SubPtr thunk，追加 4B 本地槽
            // 并改传槽地址（含隐藏 self 的偏移由 subptr_thunk_info 给出）。
            // 批 66：按值标量字节集形参同样按块指针值 → 槽地址桥接。
            // b99 黄金：`参考`/`可空` 字节集的外部实参**已经**是调用方
            // 4B 槽地址，不需要桥接（本地槽保留但不用，偏移计算不变）。
            const std::uint32_t text_slot_bytes =
                static_cast<std::uint32_t>(
                    signature.text_param_offsets.size()) *
                4u;
            const std::uint32_t forward_bytes =
                frame_bytes + text_slot_bytes;
            if (forward_bytes != 0) {
                thunk.sub_r32_imm32(Reg::esp, forward_bytes);
                thunk.mov_r32_r32(Reg::edi, Reg::esp);
                if (frame_bytes != 0) {
                    thunk.mov_r32_imm32(Reg::ecx, frame_bytes / 4u);
                    thunk.emit_raw_bytes(kRepMovsd);
                }
            }
            for (std::size_t k = 0;
                 k < signature.text_param_offsets.size(); ++k) {
                const auto offset = static_cast<std::int32_t>(
                    signature.text_param_offsets[k]);
                const auto slot_offset = static_cast<std::int32_t>(
                    frame_bytes + k * 4u);
                const bool is_text =
                    k < signature.text_param_is_text.size() &&
                    signature.text_param_is_text[k] != 0;
                const bool is_value =
                    k < signature.text_param_is_value.size() &&
                    signature.text_param_is_value[k] != 0;
                // `参考`/`可空` 字节集按 ECL 槽地址直通（b99 黄金）：外部
                // 实参本身就是调用方 4B 槽地址，方法内部 `[ebp+disp]` 期望
                // 的正是它；这里再包一层 `&本地槽` 会多一次间接（方法把
                // 外部槽地址当块指针，读写/UAF）。因此跳过“入槽/取槽地址/
                // 改写真参”三步，保持 [esp+offset] 为外部原值。
                if (is_text || is_value) {
                    thunk.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                    // EAX = 外部值 → 自有副本：文本 char* → NUL 结尾堆串
                    // （NULL → econst 空串）；字节集块基址 → len+8 深拷贝
                    // （NULL → econst 空字节集块）。helper 为 EAX 入 / EAX
                    // 出，cdecl 栈自平衡，且保存 ESI/EDI/EBX（thunk 的 esi
                    // 已推进到帧尾，不受影响）。
                    const std::uint32_t copy_helper = is_text
                        ? subptr_text_copy_offset
                        : subptr_bin_copy_offset;
                    const std::size_t copy_at = thunk.size();
                    const std::int64_t copy_next =
                        static_cast<std::int64_t>(thunk_offset) +
                        static_cast<std::int64_t>(copy_at) + 5;
                    const std::int64_t copy_disp =
                        static_cast<std::int64_t>(copy_helper) - copy_next;
                    if (copy_disp < INT32_MIN || copy_disp > INT32_MAX) {
                        return common::Status::failure(
                            "codegen: vtable thunk param copy displacement "
                            "out of range");
                    }
                    thunk.call_rel32(static_cast<std::int32_t>(copy_disp));
                    thunk.mov_mem_r32(mem(Reg::esp, slot_offset), Reg::eax);
                    thunk.lea_r32_mem(Reg::eax,
                                      mem(Reg::esp, slot_offset));
                    thunk.mov_mem_r32(mem(Reg::esp, offset), Reg::eax);
                }
            }
            const std::size_t call_at = thunk.size();
            const std::int64_t next =
                static_cast<std::int64_t>(thunk_offset) +
                static_cast<std::int64_t>(call_at) + 5;
            const std::int64_t displacement =
                static_cast<std::int64_t>(target_offset) - next;
            if (displacement < INT32_MIN || displacement > INT32_MAX) {
                return common::Status::failure(
                    "vtable thunk call displacement out of range");
            }
            thunk.call_rel32(static_cast<std::int32_t>(displacement));
            // C92-0/C98-1：方法返回后按槽**当前值**逐项释放桥接形参副本
            // （文本 char* 与字节集块基址同一 ECL 规则，b91 §2.1/b95 §2.3）。
            // 槽基址用 ebp 相对（ebp-(已压寄存器+桥接槽字节)），不依赖
            // 被调方 cdecl/raw-ret 的净效果；保护 EAX/EDX（返回值）。
            //
            // 防 double-free：槽里始终是 thunk 自建副本（外部指针从不入槽），
            // 方法赋值点的“新块 ≠ 旧块才 MFree”比较（batch64 §2.5）保证
            // 自赋值不会先释放再写回；因此这里按槽当前值释放恰好一次。
            // 外部原始块没有任何指针残留在槽/栈上，故不可能被释放。
            if (has_bridge_params) {
                const std::int32_t slot_base = -static_cast<std::int32_t>(
                    saved_bytes + text_slot_bytes);
                thunk.push_r32(Reg::eax);
                thunk.push_r32(Reg::edx);
                for (std::size_t k = 0;
                     k < signature.text_param_offsets.size(); ++k) {
                    const bool is_text =
                        k < signature.text_param_is_text.size() &&
                        signature.text_param_is_text[k] != 0;
                    const bool is_value =
                        k < signature.text_param_is_value.size() &&
                        signature.text_param_is_value[k] != 0;
                    // `参考`/`可空` 字节集直通外部槽地址，thunk 从未建立
                    // 自有副本、也不拥有块，绝不能在调用后释放（否则就是
                    // 释放调用方内存，b99 黄金）。
                    if (!is_text && !is_value) continue;
                    thunk.mov_r32_mem(
                        Reg::eax,
                        mem(Reg::ebp,
                            slot_base +
                                static_cast<std::int32_t>(k * 4u)));
                    thunk.push_r32(Reg::eax);
                    const std::size_t free_at = thunk.size();
                    thunk.call_rel32(0);  // 重定位 → _krnl_MFree
                    subptr_text_relocations.push_back(
                        {thunk_offset +
                             static_cast<std::uint32_t>(free_at + 1),
                         "_krnl_MFree", kRelRel32});
                    thunk.add_r32_imm32(Reg::esp, 4);
                }
                thunk.pop_r32(Reg::edx);
                thunk.pop_r32(Reg::eax);
            }
            // C96-1：vtable/COM 外部调用同样每方法一个“上次返回”槽
            // （文本返回只泄漏、字节集返回缺 +8）。与 SubPtr 共用槽表：
            // 同一方法既有 `&` 又有 vtable 槽时只分配一次。
            const std::string_view return_slot =
                ensure_subptr_return_slot(target, signature);
            emit_return_slot_sequence(thunk, thunk_offset, return_slot,
                                      signature.return_kind);
            thunk.lea_r32_mem(
                Reg::esp,
                mem(Reg::ebp, -static_cast<std::int32_t>(saved_bytes)));
            if (thunk_link_image_abi) thunk.pop_r32(Reg::ebx);
            thunk.pop_r32(Reg::edi);
            thunk.pop_r32(Reg::esi);
            thunk.pop_r32(Reg::ebp);
            thunk.ret_imm16(static_cast<std::uint16_t>(frame_bytes));
            std::vector<std::uint8_t> bytes = thunk.take();
            user_code.insert(user_code.end(), bytes.begin(), bytes.end());
            subptr_thunk_offsets.emplace(target.symbol, thunk_offset);
            ProgramMethodInfo entry;
            entry.tag = target.tag;
            entry.index = target.index;
            entry.offset = thunk_offset;
            entry.size = static_cast<std::uint32_t>(bytes.size());
            entry.name = target.name;
            subptr_thunks.push_back(std::move(entry));
            return thunk_offset;
        };

        const auto append_u32 = [](std::vector<std::uint8_t>& out,
                                   std::uint32_t value) {
            out.push_back(static_cast<std::uint8_t>(value & 0xFFu));
            out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFFu));
            out.push_back(static_cast<std::uint8_t>((value >> 16) & 0xFFu));
            out.push_back(static_cast<std::uint8_t>((value >> 24) & 0xFFu));
        };
        const bool vtable_diag =
            std::getenv("ECXX_VTABLE_DIAG") != nullptr;
        std::size_t placeholder_slots = 0;
        std::size_t raw_fallback_slots = 0;
        std::size_t vtable_classes = 0;
        // R15-8：类方法按可达性裁剪后，被裁方法的 vtable 槽不能留 0
        // （槽序/ABI 必须保持；万一有未知调用路径也会安全返回默认值）。
        // 每个不同的外部清理字节数 N 共享一个 `xor eax,eax; xor edx,edx;
        // ret N` 轻量桩。C24-7：LinkImage/EPK（kLinkImage）同样需要槽桩，
        // 否则 loader 把 0 当未重定位值，`call [vtable+slot]` 直接崩溃。
        const bool prune_class_method_stubs =
            options.link_plan != nullptr &&
            options.link_plan->prune_class_methods &&
            (codegen_options.call_abi == CallAbi::kCoff ||
             codegen_options.call_abi == CallAbi::kLinkImage);
        std::unordered_map<std::uint32_t, std::uint32_t> class_stub_offsets;
        std::size_t class_stub_slots = 0;
        const auto ensure_class_stub = [&](std::uint32_t ret_bytes)
            -> std::uint32_t {
            const auto existing = class_stub_offsets.find(ret_bytes);
            if (existing != class_stub_offsets.end()) {
                return existing->second;
            }
            const std::uint32_t offset =
                static_cast<std::uint32_t>(user_code.size());
            user_code.push_back(0x31);  // xor eax,eax
            user_code.push_back(0xC0);
            user_code.push_back(0x31);  // xor edx,edx
            user_code.push_back(0xD2);
            if (ret_bytes == 0) {
                user_code.push_back(0xC3);  // ret
            } else {
                user_code.push_back(0xC2);  // ret imm16
                user_code.push_back(
                    static_cast<std::uint8_t>(ret_bytes & 0xFFu));
                user_code.push_back(
                    static_cast<std::uint8_t>((ret_bytes >> 8) & 0xFFu));
            }
            class_stub_offsets.emplace(ret_bytes, offset);
            return offset;
        };
        for (std::size_t class_index = 0; class_index < classes.size();
             ++class_index) {
            const ClassLayout& cls = classes[class_index];
            // D2：整类不可达 ⇒ 不发射 vtable 块（含 slot0/slot1 wrapper）。
            if (!class_kept_for_vtable(cls)) continue;
            std::vector<std::uint32_t> slots;
            slots.reserve(cls.vtable_methods.size() + 2);
            // slot0 = 销毁 wrapper；slot1 = 克隆 helper（2b-3）。
            // 生成失败时保持 0（占位），不改变方法槽序（slot2 起）。
            slots.push_back(slot0_offsets[class_index]);
            slots.push_back(slot1_offsets[class_index]);
            for (std::size_t k = 0; k < cls.vtable_methods.size(); ++k) {
                const VTableSlot& slot = cls.vtable_methods[k];
                std::uint32_t value = 0;
                if (slot.method_tag != 0 &&
                    methods.duplicate_tags.find(slot.method_tag) ==
                        methods.duplicate_tags.end()) {
                    const auto by_tag = methods.by_tag.find(slot.method_tag);
                    if (by_tag != methods.by_tag.end()) {
                        const UserMethodTarget& target =
                            methods.methods[by_tag->second];
                        const std::uint32_t attr =
                            program.methods[target.index].attr;
                        if (target.emitted && (attr & 0x80u) == 0) {
                            const bool link_image_abi =
                                codegen_options.call_abi != CallAbi::kCoff;
                            if (link_image_abi) {
                                // CLASS-MODEL 2b-4：LinkImage/EPK 方法自身
                                // 已是 ECL callee-clean `ret N`（N = self +
                                // 形参槽）；无桥接形参且无 owned 返回时槽
                                // 直接指向最终方法 code 偏移（字节不变）。
                                // C93-1：含文本/字节集形参时外部调用者传
                                // 4B 指针值，而方法内部接收“槽地址”（文本
                                // 还要复制成自有堆块、调用后 MFree），裸
                                // 方法会把外部指针当槽/释放调用方内存。
                                // 因此生成与 COFF 同构的适配 thunk，槽值
                                // 指向 thunk（与 `&方法` SubPtr 语义一致，
                                // b91 §2.1/§7.1）。
                                const auto target_offset =
                                    final_method_offsets.find(target.symbol);
                                if (target_offset !=
                                    final_method_offsets.end()) {
                                    const SubPtrThunkInfo signature =
                                        subptr_thunk_info(
                                            program, data_layout.value(),
                                            program.methods[target.index]);
                                    const bool needs_bridge =
                                        !signature.text_param_offsets.empty();
                                    // C97-2：返回文本/字节集的裸方法槽也
                                    // 必须走“上次返回”槽序列（释放旧值、
                                    // 保存新值、字节集对外 block+8），与
                                    // COFF 路径及 `&方法` thunk 一致。无桥接
                                    // 形参且无 owned 返回的槽保持裸方法偏移
                                    // （字节不变）。
                                    const bool needs_return_slot =
                                        signature.return_kind !=
                                        SubPtrReturnKind::kNone;
                                    const auto existing =
                                        subptr_thunk_offsets.find(
                                            target.symbol);
                                    if (!needs_bridge && !needs_return_slot) {
                                        value = target_offset->second;
                                    } else if (existing !=
                                               subptr_thunk_offsets.end()) {
                                        // 同一方法已因 `&方法` 生成 LinkImage
                                        // 适配 thunk（形状相同），直接复用，
                                        // 避免重复发射。
                                        value = existing->second;
                                    } else if (signature.supported) {
                                        auto thunk = emit_stdcall_thunk(
                                            target, target_offset->second);
                                        if (thunk.ok()) {
                                            value = thunk.value();
                                        } else {
                                            value = target_offset->second;
                                            ++raw_fallback_slots;
                                        }
                                    } else {
                                        value = target_offset->second;
                                        ++raw_fallback_slots;
                                    }
                                }
                            } else {
                                const auto existing =
                                    subptr_thunk_offsets.find(target.symbol);
                                if (existing != subptr_thunk_offsets.end()) {
                                    value = existing->second;
                                } else {
                                    const auto target_offset =
                                        final_method_offsets.find(
                                            target.symbol);
                                    if (target_offset !=
                                        final_method_offsets.end()) {
                                        // subptr_thunk_info 对数组/通用型形参
                                        // 返回 unsupported：退化裸方法地址并
                                        // 记 warning（edge 不使用这些槽）。
                                        auto thunk = emit_stdcall_thunk(
                                            target, target_offset->second);
                                        if (thunk.ok()) {
                                            value = thunk.value();
                                        } else {
                                            value = target_offset->second;
                                            ++raw_fallback_slots;
                                        }
                                    }
                                }
                            }
                        } else if (prune_class_method_stubs &&
                                   (attr & 0x80u) == 0) {
                            // R15-8：方法被 LinkPlan 判为不可达（类无动态
                            // 取址时按调用图裁剪）。保留槽序/ABI：生成
                            // 与签名匹配的 stdcall 清零桩，不发射方法体。
                            const SubPtrThunkInfo signature =
                                subptr_thunk_info(program, data_layout.value(),
                                                  program.methods[target.index]);
                            value = ensure_class_stub(signature.external_bytes);
                            ++class_stub_slots;
                        }
                    }
                }
                if (value == 0) ++placeholder_slots;
                slots.push_back(value);
            }
            while (vtable_section.data.size() % 4 != 0) {
                vtable_section.data.push_back(0);
            }
            const std::uint32_t block_offset =
                static_cast<std::uint32_t>(vtable_section.data.size());
            const std::string symbol = class_vtable_symbol(cls.type_code);
            vtable_section.symbols.push_back({symbol, block_offset});
            for (std::size_t k = 0; k < slots.size(); ++k) {
                append_u32(vtable_section.data, slots[k]);
                if (slots[k] != 0) {
                    MinimalDataRelocation relocation;
                    relocation.offset = block_offset +
                                        static_cast<std::uint32_t>(4 * k);
                    relocation.symbol = "ecode";
                    relocation.type = kRelDir32;
                    vtable_section.relocations.push_back(std::move(relocation));
                }
            }
            ++vtable_classes;
            if (vtable_diag) {
                std::string line =
                    "vtable: " + symbol + " class=" +
                    std::string(ast::string_at(program, cls.name)) +
                    " slots=" + std::to_string(cls.vtable_methods.size()) +
                    " (total=" + std::to_string(slots.size()) + ")";
                for (std::size_t k = 0; k < cls.vtable_methods.size(); ++k) {
                    line += "\n  [" + std::to_string(k + 2) + "] ";
                    line += std::string(ast::string_at(
                        program, cls.vtable_methods[k].name));
                    line += " tag=" + hex_tag(cls.vtable_methods[k].method_tag);
                    line += " value=" + hex_tag(slots[k + 2]);
                }
                std::fprintf(stderr, "%s\n", line.c_str());
            }
        }
        class_stub_slot_count = class_stub_slots;
        if (!vtable_section.data.empty()) {
            vtable_section.name = ".rdata";
            vtable_section.characteristics = 0x40300000u;  // read/4B
            has_vtable_section = true;
        }
        if (vtable_diag) {
            std::fprintf(stderr,
                         "vtable-summary: classes=%zu slots=%zu "
                         "placeholders=%zu raw_fallback=%zu stubs=%zu "
                         "bytes=%zu\n",
                         vtable_classes,
                         vtable_section.data.size() / 4,
                         placeholder_slots, raw_fallback_slots,
                         class_stub_slots, vtable_section.data.size());
        }
        if (placeholder_slots != 0) {
            warnings.push_back(
                "vtable: " + std::to_string(placeholder_slots) +
                " 个槽没有可发射实现（占位 0；模块未导入/不可达方法）");
        }
        if (raw_fallback_slots != 0) {
            warnings.push_back(
                "vtable: " + std::to_string(raw_fallback_slots) +
                " 个槽因形参帧不同构（数组/通用型）退化为裸 cdecl 方法"
                "地址，外部 stdcall 调用存在栈不平衡风险");
        }
    }
    // C92-0：vtable/COM stdcall thunk 的文本复制 helper 与槽释放重定位。
    // 该段代码在 prefix 插入之后发射，偏移已是最终 ecode 偏移，无需再
    // 随 prefix 平移（SubPtr 段的重定位已在 prefix 之前并入并通过上面的
    // 循环平移过，此时 vector 已清空）。
    for (const SubPtrTextRelocation& item : subptr_text_relocations) {
        PendingRelocation relocation;
        relocation.offset = item.offset;
        relocation.symbol = relocation_symbol_id(item.symbol);
        relocation.type = item.type;
        relocations.push_back(relocation);
    }
    std::vector<SubPtrTextRelocation>().swap(subptr_text_relocations);

    trace_peak_memory("codegen.relocations");
    cg_phase("relocations");
    // W23b：ecode 方法偏移表已确定，回填 eform 事件对的 methodOffset。
    std::vector<std::uint8_t> eform =
        window_launch ? options.window_image->eform
                      : std::vector<std::uint8_t>{};
    if (window_launch && !options.window_image->event_patches.empty()) {
        std::unordered_map<std::uint32_t, std::uint32_t> tag_offsets;
        tag_offsets.reserve(order.size());
        for (std::size_t i = 0; i < order.size(); ++i) {
            tag_offsets.emplace(program.methods[order[i]].tag, method_base[i]);
        }
        for (const WindowEventPatch& patch :
             options.window_image->event_patches) {
            const auto found = tag_offsets.find(patch.method_tag);
            if (found == tag_offsets.end()) {
                return common::Status::failure(
                    "codegen: window event method not emitted: tag " +
                    std::to_string(patch.method_tag));
            }
            if (patch.offset + 4 > eform.size()) {
                return common::Status::failure(
                    "codegen: window event patch out of eform bounds");
            }
            write_u32(eform, patch.offset, found->second);
        }
    }

    std::vector<std::uint8_t> typeinfos;
    std::vector<std::uint8_t> typeinfos_extra;
    std::vector<WindowTypeInfoRelocation> type_relocations;
    {
        // C28-2：窗口条目（若有）+ 用到的数据型库类型（Variant/Object 等）。
        // G 批次 10：窗口后端只交出窗口/控件/菜单条目；数据型条目统一在
        // 这里（codegen）追加，让 krnln Notify(1002)（取对象类型）查表命中。
        // 非窗口工程 image==nullptr，表从空开始；used 为空且表为空时
        // build_used_type_table 原样返回，不改变原有产物字节。
        EmitContext context;
        context.image = window_launch ? options.window_image : nullptr;
        context.typeinfos = &typeinfos;
        context.typeinfos_extra = &typeinfos_extra;
        context.typeinfo_relocations = &type_relocations;
        if (options.window_backend != nullptr) {
            if (auto status = options.window_backend->emit_type_tables(context);
                !status.ok()) {
                return status;
            }
        }
        TypeInfoTable table;
        table.typeinfos = std::move(typeinfos);
        table.typeinfos_extra = std::move(typeinfos_extra);
        std::vector<TypeInfoRelocation> data_relocations;
        auto built = build_used_type_table(
            options.libraries, codegen_shared_cache.used_type_codes,
            std::move(table), &data_relocations, &warnings);
        if (!built.ok()) return built.status();
        typeinfos = std::move(built.value().typeinfos);
        typeinfos_extra = std::move(built.value().typeinfos_extra);
        for (const TypeInfoRelocation& relocation : data_relocations) {
            WindowTypeInfoRelocation item;
            item.index = relocation.index;
            item.interface_symbol = relocation.interface_symbol;
            item.relocate_property = relocation.relocate_property;
            item.relocate_interface = relocation.relocate_interface;
            type_relocations.push_back(std::move(item));
        }
    }
    // C39-3（S–M）：`--epk-dispatch` 下把每个已声明库的全部类型做“仅名字”
    // 注册。EPK 模块的 `取对象类型` 对高字 ≤1（krnln）回退静态实现，需要
    // 消费者 typeinfos 里有 `变体型`/`对象` 等名字；普通 exe 不启用，产物
    // 字节不变。
    if ((options.epk_dispatch != nullptr || options.epk_runtime_enabled) &&
        !options.libraries.empty()) {
        TypeInfoTable table;
        table.typeinfos = std::move(typeinfos);
        table.typeinfos_extra = std::move(typeinfos_extra);
        std::vector<TypeInfoRelocation> data_relocations;
        auto built = build_names_only_type_table(
            options.libraries, std::move(table), &data_relocations,
            &warnings);
        if (!built.ok()) return built.status();
        typeinfos = std::move(built.value().typeinfos);
        typeinfos_extra = std::move(built.value().typeinfos_extra);
        for (const TypeInfoRelocation& relocation : data_relocations) {
            WindowTypeInfoRelocation item;
            item.index = relocation.index;
            item.relocate_property = relocation.relocate_property;
            item.relocate_interface = relocation.relocate_interface;
            item.interface_symbol = relocation.interface_symbol;
            type_relocations.push_back(std::move(item));
        }
    }
    // C18-7：直接引入模块的启动方法 TAG → ecode 方法偏移（_EStartup 在
    // 调用消费者启动方法前按此顺序 call）。未发射（被裁剪/无实现）的
    // TAG 跳过；ECXX_STAGE_TRACE 下给出证据。
    std::vector<std::uint32_t> module_startup_offsets;
    if (!options.module_startup_tags.empty()) {
        std::unordered_map<std::uint32_t, std::uint32_t> tag_offsets;
        tag_offsets.reserve(order.size() * 2 + 1);
        for (std::size_t i = 0; i < order.size(); ++i) {
            tag_offsets.emplace(program.methods[order[i]].tag, method_base[i]);
        }
        module_startup_offsets.reserve(options.module_startup_tags.size());
        for (const std::uint32_t tag : options.module_startup_tags) {
            const auto found = tag_offsets.find(tag);
            if (found != tag_offsets.end()) {
                module_startup_offsets.push_back(found->second);
                continue;
            }
            if (std::getenv("ECXX_STAGE_TRACE") != nullptr) {
                std::fprintf(stderr,
                             "stage-trace: module startup method pruned "
                             "(tag=0x%08X)，跳过调用\n",
                             tag);
            }
        }
    }

    // 批 74/75/78：DLL 导出 stdcall 适配 thunk。用户方法体是 cdecl（调用方
    // 清栈），导出 ABI 是 stdcall（被调 `ret N`）。每个 thunk：
    //   [文本/字节集返回] 释放本导出的“上次返回值”槽（NULL/econst 由
    //                     _krnl_MFree 内部跳过；每导出一个独立 4B 槽）
    //   push ebx/esi/edi
    //   [有文本形参] sub esp,4*NT；把入参字符指针写入 4B 槽
    //   逆序压入全部实参 dword（文本形参压槽地址；参考/子程序指针 1 dword；
    //   长整数/双精度/日期时间 2 dword）
    //   call <method>                （同节 rel32）
    //   add esp,4N
    //   [小数返回] mov [esp-4],eax; fld DWORD [esp-4]（EAX 位模式 → ST0）
    //   [日期返回] fstp qword [esp-8]; mov eax/edx ← ST0（ECL EDX:EAX）
    //   [文本返回] 保存 EAX 到本导出的槽（下次同一导出返回时释放）
    //   [字节集返回] 保存块基址到本导出的槽；EAX = block+8（长度 [EAX-4]）
    //   pop edi/esi/ebx
    //   ret 4N
    // 双精度/长整数返回已在 ST0 / EDX:EAX（ecxx 方法 ABI），原样透传；
    // 子程序指针/整数族 4B EAX 原样透传。
    std::vector<ProgramObject::ProgramExport> program_exports;
    // 批 98（B98-3）：每个返回文本/字节集的导出一个独立 4B 槽（ECL 实测：
    // 静态 DLL 每个导出各自一个 evar 槽，thunk 只释放自己的旧值）。符号名
    // 按导出下标稳定生成；无 owned 返回的导出不占槽。
    std::vector<std::string> dll_export_ret_slots;
    // 批 79：任一导出含文本形参时，thunk 需要把调用方 C 串复制到自有堆块
    // （ECL 语义），并发射一次 `ecxx_dll_text_copy` helper 与 econst 空串。
    bool dll_text_param_used = false;
    if (options.dll_output && !options.dll_exports.empty()) {
        std::unordered_map<std::uint32_t, std::size_t> order_by_tag;
        order_by_tag.reserve(order.size() * 2 + 1);
        for (std::size_t i = 0; i < order.size(); ++i) {
            order_by_tag.emplace(program.methods[order[i]].tag, i);
        }
        // ecode 内 DIR32 操作数（绝对地址槽位）：先写 4B 占位，再由链接器
        // 按符号补齐。
        const auto emit_dir32 = [&](std::string_view symbol) {
            const std::uint32_t field =
                static_cast<std::uint32_t>(user_code.size());
            user_code.push_back(0x00);
            user_code.push_back(0x00);
            user_code.push_back(0x00);
            user_code.push_back(0x00);
            PendingRelocation relocation;
            relocation.offset = field;
            relocation.symbol = relocation_symbol_id(symbol);
            relocation.type = kRelDir32;
            relocations.push_back(relocation);
        };
        // ecode 内 E8 rel32 外部调用。
        const auto emit_call_symbol = [&](std::string_view symbol) {
            const std::uint32_t opcode =
                static_cast<std::uint32_t>(user_code.size());
            user_code.push_back(0xE8);
            user_code.push_back(0x00);
            user_code.push_back(0x00);
            user_code.push_back(0x00);
            user_code.push_back(0x00);
            PendingRelocation relocation;
            relocation.offset = opcode + 1;
            relocation.symbol = relocation_symbol_id(symbol);
            relocation.type = kRelRel32;
            relocations.push_back(relocation);
        };
        // disp8/disp32 二选一，用于 [esp+disp] 形式的操作数。
        const auto emit_modrm_esp_disp = [&](std::uint8_t modrm,
                                             std::uint32_t disp) {
            if (disp <= 0x7Fu) {
                user_code.push_back(modrm);
                user_code.push_back(0x24);
                user_code.push_back(static_cast<std::uint8_t>(disp));
            } else {
                user_code.push_back(static_cast<std::uint8_t>(modrm | 0x80u));
                user_code.push_back(0x24);
                user_code.push_back(
                    static_cast<std::uint8_t>(disp & 0xFF));
                user_code.push_back(
                    static_cast<std::uint8_t>((disp >> 8) & 0xFF));
                user_code.push_back(
                    static_cast<std::uint8_t>((disp >> 16) & 0xFF));
                user_code.push_back(
                    static_cast<std::uint8_t>((disp >> 24) & 0xFF));
            }
        };
        const auto patch_rel8 = [&](std::size_t jump_opcode,
                                    std::size_t target) {
            const std::int64_t delta =
                static_cast<std::int64_t>(target) -
                static_cast<std::int64_t>(jump_opcode + 2);
            user_code[jump_opcode + 1] =
                static_cast<std::uint8_t>(static_cast<std::int8_t>(delta));
        };
        for (const DllExportSpec& spec : options.dll_exports) {
            for (const DllExportKind kind : spec.arg_kinds) {
                if (kind == DllExportKind::kText) {
                    dll_text_param_used = true;
                    break;
                }
            }
            if (dll_text_param_used) break;
        }
        // 批 79：文本形参复制 helper（cdecl，[esp+4]=src，返回新指针）。
        // NULL → econst 静态空串（与 ECL 一致：方法看到空文本而非 NULL）；
        // 非 NULL → strlen+1 / _krnl_MMalloc / rep movsb（含 NUL）。
        // 放在 DLL thunk 区第一个 thunk 之前，thunk 用 rel32 call。
        const auto emit_call_local = [&](std::uint32_t target) {
            // 目标（复制 helper）在同一 user_code 内且位于调用点之前；
            // ecode 规模远小于 2GB，rel32 必然可表示。
            const std::uint32_t opcode =
                static_cast<std::uint32_t>(user_code.size());
            const std::int64_t delta =
                static_cast<std::int64_t>(target) -
                static_cast<std::int64_t>(opcode + 5);
            user_code.push_back(0xE8);
            const std::uint32_t rel =
                static_cast<std::uint32_t>(static_cast<std::int32_t>(delta));
            user_code.push_back(static_cast<std::uint8_t>(rel & 0xFF));
            user_code.push_back(
                static_cast<std::uint8_t>((rel >> 8) & 0xFF));
            user_code.push_back(
                static_cast<std::uint8_t>((rel >> 16) & 0xFF));
            user_code.push_back(
                static_cast<std::uint8_t>((rel >> 24) & 0xFF));
        };
        std::uint32_t dll_text_copy_offset = 0;
        if (dll_text_param_used) {
            dll_text_copy_offset =
                static_cast<std::uint32_t>(user_code.size());
            user_code.push_back(0x53);  // push ebx
            user_code.push_back(0x56);  // push esi
            user_code.push_back(0x57);  // push edi
            user_code.push_back(0x8B);  // mov esi,[esp+16]
            user_code.push_back(0x74);
            user_code.push_back(0x24);
            user_code.push_back(0x10);
            user_code.push_back(0x85);  // test esi,esi
            user_code.push_back(0xF6);
            const std::size_t null_jump = user_code.size();
            user_code.push_back(0x74);  // je .null
            user_code.push_back(0x00);
            user_code.push_back(0x31);  // xor ebx,ebx
            user_code.push_back(0xDB);
            const std::size_t len_start = user_code.size();
            user_code.push_back(0x80);  // cmp byte [esi+ebx],0
            user_code.push_back(0x3C);
            user_code.push_back(0x1E);
            user_code.push_back(0x00);
            const std::size_t len_done_jump = user_code.size();
            user_code.push_back(0x74);  // je .len_done
            user_code.push_back(0x00);
            user_code.push_back(0x43);  // inc ebx
            const std::size_t len_jump = user_code.size();
            user_code.push_back(0xEB);  // jmp .len
            user_code.push_back(0x00);
            patch_rel8(len_done_jump, user_code.size());
            user_code.push_back(0x8D);  // lea eax,[ebx+1]
            user_code.push_back(0x43);
            user_code.push_back(0x01);
            user_code.push_back(0x50);  // push eax
            emit_call_symbol("_krnl_MMalloc");
            user_code.push_back(0x83);  // add esp,4
            user_code.push_back(0xC4);
            user_code.push_back(0x04);
            user_code.push_back(0x89);  // mov edi,eax
            user_code.push_back(0xC7);
            user_code.push_back(0x89);  // mov ecx,ebx
            user_code.push_back(0xD9);
            user_code.push_back(0xF3);  // rep movsb
            user_code.push_back(0xA4);
            user_code.push_back(0xC6);  // mov byte [edi],0
            user_code.push_back(0x07);
            user_code.push_back(0x00);
            const std::size_t done_jump = user_code.size();
            user_code.push_back(0xEB);  // jmp .done
            user_code.push_back(0x00);
            patch_rel8(null_jump, user_code.size());
            user_code.push_back(0xB8);  // mov eax, __ecxx_dll_empty_text
            emit_dir32("__ecxx_dll_empty_text");
            patch_rel8(done_jump, user_code.size());
            user_code.push_back(0x5F);  // pop edi
            user_code.push_back(0x5E);  // pop esi
            user_code.push_back(0x5B);  // pop ebx
            user_code.push_back(0xC3);  // ret
            patch_rel8(len_jump, len_start);
        }
        // 文本/字节集返回所有权（ECL 语义）：DLL 持有每个导出自己的上次
        // 返回值，下一次同一导出返回时释放旧值。B98-3：槽按导出独立
        // （ECL 实测每导出一个 4B 槽，thunk 只碰自己的槽）；释放按 ECL
        // 无条件 `_krnl_MFree`（NULL/econst 由 krnln 内部跳过）。旧实现
        // 的 HeapValidate 门参数顺序写反（实际 `HeapValidate(prev,0,heap)`）
        // 导致恒假、上次返回永不释放，这里删除门判。
        const auto emit_release_prev_return = [&](std::string_view slot,
                                                  bool protect_eax) {
            if (protect_eax) user_code.push_back(0x50);  // push eax
            user_code.push_back(0xFF);  // push dword [slot]
            user_code.push_back(0x35);
            emit_dir32(slot);
            emit_call_symbol("_krnl_MFree");
            user_code.push_back(0x83);  // add esp,4（cdecl 实参）
            user_code.push_back(0xC4);
            user_code.push_back(0x04);
            if (protect_eax) user_code.push_back(0x58);  // pop eax
        };
        program_exports.reserve(options.dll_exports.size());
        for (std::size_t i = 0; i < options.dll_exports.size(); ++i) {
            const DllExportSpec& spec = options.dll_exports[i];
            const auto found = order_by_tag.find(spec.tag);
            if (found == order_by_tag.end()) {
                return common::Status::failure(
                    "codegen: DLL 导出方法未发射: " + spec.name);
            }
            // 展开每个形参占用的 dword 与文本槽下标。
            std::vector<std::uint8_t> dword_is_text(spec.arg_dwords, 0);
            std::vector<std::uint32_t> dword_slot(spec.arg_dwords, 0);
            std::uint32_t text_slots = 0;
            std::uint32_t dword_total = 0;
            for (const DllExportKind kind : spec.arg_kinds) {
                // 批 78：日期时间 8B（内部 Double）；参考/子程序指针 4B。
                // C90-1b：语句型值参 8B（EDX:EAX 成对），参考仍是 4B。
                const std::uint32_t width =
                    (kind == DllExportKind::kInt64 ||
                     kind == DllExportKind::kDouble ||
                     kind == DllExportKind::kDate ||
                     kind == DllExportKind::kStatement)
                        ? 2u
                        : 1u;
                if (kind == DllExportKind::kText) {
                    if (dword_total < dword_is_text.size()) {
                        dword_is_text[dword_total] = 1;
                        dword_slot[dword_total] = text_slots;
                    }
                    ++text_slots;
                }
                dword_total += width;
            }
            if (!spec.arg_kinds.empty() && dword_total != spec.arg_dwords) {
                return common::Status::failure(
                    "codegen: DLL 导出 thunk 形参宽度不一致: " + spec.name);
            }
            const std::uint32_t method_offset = method_base[found->second];
            const std::uint32_t arg_bytes = spec.arg_dwords * 4u;
            const std::uint32_t slot_bytes = text_slots * 4u;
            const std::uint32_t thunk_offset =
                static_cast<std::uint32_t>(user_code.size());
            // 文本/字节集返回所有权（ECL 语义）：每个导出持有自己上次返回
            // 值，本次返回调用开始时释放自己槽里的旧值。B98-3：按导出
            // 独立 4B 槽（ECL 静态 DLL 实测 `evar+4*i`；不同导出互不干扰）。
            // 文本槽存 char*，字节集槽存块基址（返回给外部的是 block+8）。
            // 批 79：含文本形参的导出按 ECL 顺序把释放挪到槽释放之后、保存
            // 新返回值之前（见下方 owned_return 分支）。
            const bool owned_return =
                spec.return_kind == DllExportKind::kText ||
                spec.return_kind == DllExportKind::kBinary;
            std::string ret_slot;
            if (owned_return) {
                ret_slot = "ecxx_dll_text_ret_" + std::to_string(i);
                dll_export_ret_slots.push_back(ret_slot);
                if (text_slots == 0) {
                    emit_release_prev_return(ret_slot, false);
                }
            }
            // push ebx; push esi; push edi
            user_code.push_back(0x53);
            user_code.push_back(0x56);
            user_code.push_back(0x57);
            if (slot_bytes != 0) {
                if (slot_bytes <= 0x7Fu) {
                    user_code.push_back(0x83);  // sub esp, imm8
                    user_code.push_back(0xEC);
                    user_code.push_back(static_cast<std::uint8_t>(slot_bytes));
                } else {
                    user_code.push_back(0x81);  // sub esp, imm32
                    user_code.push_back(0xEC);
                    user_code.push_back(
                        static_cast<std::uint8_t>(slot_bytes & 0xFF));
                    user_code.push_back(
                        static_cast<std::uint8_t>((slot_bytes >> 8) & 0xFF));
                    user_code.push_back(
                        static_cast<std::uint8_t>((slot_bytes >> 16) & 0xFF));
                    user_code.push_back(
                        static_cast<std::uint8_t>((slot_bytes >> 24) & 0xFF));
                }
                // 批 79：把调用方传入的 GBK C 串复制到 runtime 堆（ECL
                // 语义），槽里放副本指针；方法体按槽地址二次解引用。NULL
                // 实参由 helper 映射为 econst 空串，调用方指针不再被 DLL
                // 释放（方法体赋新值时释放的是自有副本）。
                std::uint32_t dword_index = 0;
                std::uint32_t slot_index = 0;
                for (const DllExportKind kind : spec.arg_kinds) {
                    const std::uint32_t width =
                        (kind == DllExportKind::kInt64 ||
                         kind == DllExportKind::kDouble ||
                         kind == DllExportKind::kDate ||
                         kind == DllExportKind::kStatement)
                            ? 2u
                            : 1u;
                    if (kind == DllExportKind::kText) {
                        const std::uint32_t src =
                            slot_bytes + 16u + 4u * dword_index;
                        user_code.push_back(0x8B);  // mov eax,[esp+src]
                        emit_modrm_esp_disp(0x44, src);
                        user_code.push_back(0x50);  // push eax (src)
                        emit_call_local(dll_text_copy_offset);
                        user_code.push_back(0x83);  // add esp,4
                        user_code.push_back(0xC4);
                        user_code.push_back(0x04);
                        const std::uint32_t dst = 4u * slot_index;
                        user_code.push_back(0x89);  // mov [esp+dst],eax
                        emit_modrm_esp_disp(0x44, dst);
                        ++slot_index;
                    }
                    dword_index += width;
                }
            }
            const std::uint32_t arg_disp =
                slot_bytes + arg_bytes + 12u;
            for (std::uint32_t k = 0; k < spec.arg_dwords; ++k) {
                const std::uint32_t dword_index =
                    spec.arg_dwords - 1u - k;
                if (dword_index < dword_is_text.size() &&
                    dword_is_text[dword_index] != 0) {
                    // 文本形参：压 4B 槽地址（槽位于本次实参帧之上）。
                    // 已压 k 个实参 dword 后 esp = 槽基址 - 4k，故
                    // 槽 t 的地址 = esp + 4k + 4t。
                    const std::uint32_t disp =
                        4u * k + 4u * dword_slot[dword_index];
                    user_code.push_back(0x8D);  // lea eax,[esp+disp]
                    emit_modrm_esp_disp(0x44, disp);
                    user_code.push_back(0x50);  // push eax
                } else {
                    user_code.push_back(0xFF);  // push dword [esp+disp]
                    emit_modrm_esp_disp(0x74, arg_disp);
                }
            }
            const std::size_t call_at = user_code.size() - thunk_offset;
            const std::int64_t next = static_cast<std::int64_t>(thunk_offset) +
                                      static_cast<std::int64_t>(call_at) + 5;
            const std::int64_t displacement =
                static_cast<std::int64_t>(method_offset) - next;
            if (displacement < INT32_MIN || displacement > INT32_MAX) {
                return common::Status::failure(
                    "codegen: DLL 导出 thunk call displacement out of range");
            }
            user_code.push_back(0xE8);
            const std::uint32_t call_rel =
                static_cast<std::uint32_t>(static_cast<std::int32_t>(
                    displacement));
            user_code.push_back(static_cast<std::uint8_t>(call_rel & 0xFF));
            user_code.push_back(
                static_cast<std::uint8_t>((call_rel >> 8) & 0xFF));
            user_code.push_back(
                static_cast<std::uint8_t>((call_rel >> 16) & 0xFF));
            user_code.push_back(
                static_cast<std::uint8_t>((call_rel >> 24) & 0xFF));
            // 清理实参 dword 与文本形参的本地 4B 槽区（槽区是我们自己
            // sub esp 出来的，`ret 4N` 只清调用方实参）。
            std::uint32_t cleanup_bytes = arg_bytes + slot_bytes;
            // 批 77：目标方法体末尾 `置入代码` 自带 `ret N`（raw-ret）时，
            // 被调方已弹出 N 字节调用方实参帧，导出 thunk 不得再清理这段
            // （否则 `add esp` 越过保存的 edi/esi/ebx，pop/ret 取到垃圾）。
            // 与批 61 普通 COFF 调用点 `remaining = cleanup_bytes - N` 同构。
            const UserMethodTarget& export_target =
                methods.methods[order[found->second]];
            std::uint32_t raw_ret_cleanup = 0;
            if (export_target.raw_ret_cleanup != 0xFFFFFFFFu) {
                raw_ret_cleanup = export_target.raw_ret_cleanup;
                // 批 79：槽区不属于被调方 `ret` 能弹出的实参帧，raw-ret
                // 不得越过调用方实参字节（原上限误含槽区）。
                if (raw_ret_cleanup > arg_bytes) {
                    return common::Status::failure(
                        "codegen: DLL 导出 raw ret 清理字节 " +
                        std::to_string(raw_ret_cleanup) +
                        " 大于调用方实参帧 " +
                        std::to_string(arg_bytes) + "（导出 " +
                        spec.name + "）");
                }
                cleanup_bytes -= raw_ret_cleanup;
            }
            // 批 79：调用后按槽的“当前值”逐个 _krnl_MFree（ECL 语义）。
            // 方法体赋新值时已释放旧槽副本，这里释放的是调用返回时的槽值
            // （方法写入的新块 / econst 指针 / NULL；MFree 自动跳过
            // NULL 与 econst 区间）。槽基址 = esp + (arg_bytes - raw_ret)：
            // 被调方 raw-ret 已弹掉的实参不再位于栈顶。
            if (text_slots != 0) {
                user_code.push_back(0x8B);  // mov esi,esp
                user_code.push_back(0xF4);
                const std::uint32_t slot_base_disp =
                    arg_bytes - raw_ret_cleanup;
                if (slot_base_disp != 0) {
                    if (slot_base_disp <= 0x7Fu) {
                        user_code.push_back(0x83);  // add esi, imm8
                        user_code.push_back(0xC6);
                        user_code.push_back(
                            static_cast<std::uint8_t>(slot_base_disp));
                    } else {
                        user_code.push_back(0x81);  // add esi, imm32
                        user_code.push_back(0xC6);
                        user_code.push_back(static_cast<std::uint8_t>(
                            slot_base_disp & 0xFF));
                        user_code.push_back(static_cast<std::uint8_t>(
                            (slot_base_disp >> 8) & 0xFF));
                        user_code.push_back(static_cast<std::uint8_t>(
                            (slot_base_disp >> 16) & 0xFF));
                        user_code.push_back(static_cast<std::uint8_t>(
                            (slot_base_disp >> 24) & 0xFF));
                    }
                }
                // C90-1b：语句型返回是 EDX:EAX 成对值，MFree 会改写 EDX，
                // 槽释放区必须同时保护高 dword。
                const bool protect_hi =
                    spec.return_kind == DllExportKind::kStatement;
                if (protect_hi) user_code.push_back(0x52);  // push edx
                user_code.push_back(0x50);  // push eax（保护返回值）
                for (std::uint32_t t = 0; t < text_slots; ++t) {
                    const std::uint32_t disp = 4u * t;
                    user_code.push_back(0x8B);  // mov eax,[esi+disp]
                    if (disp == 0) {
                        user_code.push_back(0x06);
                    } else if (disp <= 0x7Fu) {
                        user_code.push_back(0x46);
                        user_code.push_back(
                            static_cast<std::uint8_t>(disp));
                    } else {
                        user_code.push_back(0x86);
                        user_code.push_back(static_cast<std::uint8_t>(
                            disp & 0xFF));
                        user_code.push_back(static_cast<std::uint8_t>(
                            (disp >> 8) & 0xFF));
                        user_code.push_back(static_cast<std::uint8_t>(
                            (disp >> 16) & 0xFF));
                        user_code.push_back(static_cast<std::uint8_t>(
                            (disp >> 24) & 0xFF));
                    }
                    user_code.push_back(0x50);  // push eax
                    emit_call_symbol("_krnl_MFree");
                    user_code.push_back(0x83);  // add esp,4（cdecl 实参）
                    user_code.push_back(0xC4);
                    user_code.push_back(0x04);
                }
                user_code.push_back(0x58);  // pop eax
                if (protect_hi) user_code.push_back(0x5A);  // pop edx
            }
            if (cleanup_bytes != 0) {
                if (cleanup_bytes <= 0x7Fu) {
                    user_code.push_back(0x83);  // add esp, imm8
                    user_code.push_back(0xC4);
                    user_code.push_back(
                        static_cast<std::uint8_t>(cleanup_bytes));
                } else {
                    user_code.push_back(0x81);  // add esp, imm32
                    user_code.push_back(0xC4);
                    user_code.push_back(
                        static_cast<std::uint8_t>(cleanup_bytes & 0xFF));
                    user_code.push_back(
                        static_cast<std::uint8_t>(
                            (cleanup_bytes >> 8) & 0xFF));
                    user_code.push_back(
                        static_cast<std::uint8_t>(
                            (cleanup_bytes >> 16) & 0xFF));
                    user_code.push_back(
                        static_cast<std::uint8_t>(
                            (cleanup_bytes >> 24) & 0xFF));
                }
            }
            if (spec.return_kind == DllExportKind::kFloat) {
                // 小数返回：方法体 EAX 为 float 原始位，导出侧要求 ST0。
                user_code.push_back(0x89);  // mov [esp-4],eax
                user_code.push_back(0x44);
                user_code.push_back(0x24);
                user_code.push_back(0xFC);
                user_code.push_back(0xD9);  // fld DWORD [esp-4]
                user_code.push_back(0x44);
                user_code.push_back(0x24);
                user_code.push_back(0xFC);
            } else if (spec.return_kind == DllExportKind::kDate) {
                // 批 78：日期时间返回。ecxx 内部是 Double（ST0），ECL 导出
                // 边界是 EDX:EAX 的 8B 原始 double 位（不是 ST0）。
                //   fstp qword [esp-8] ; mov eax,[esp-8] ; mov edx,[esp-4]
                user_code.push_back(0xDD);
                user_code.push_back(0x5C);
                user_code.push_back(0x24);
                user_code.push_back(0xF8);
                user_code.push_back(0x8B);
                user_code.push_back(0x44);
                user_code.push_back(0x24);
                user_code.push_back(0xF8);
                user_code.push_back(0x8B);
                user_code.push_back(0x54);
                user_code.push_back(0x24);
                user_code.push_back(0xFC);
            } else if (owned_return) {
                // 批 79：含文本形参的导出按 ECL 顺序在槽释放之后才释放
                // 本导出“上次文本返回”槽，再保存本次返回值（EAX 用 push/pop
                // 保护）；这样调用方把上次返回指针当实参时不会先释放再
                // 复制（UAF）。字节集返回的 add eax,8 仍在保存之后。
                if (text_slots != 0) {
                    emit_release_prev_return(ret_slot, true);
                }
                // mov [本导出槽],eax（文本=char*；字节集=块基址）
                user_code.push_back(0xA3);
                emit_dir32(ret_slot);
                if (spec.return_kind == DllExportKind::kBinary) {
                    // 字节集外部 ABI：EAX = block+8（长度 [EAX-4]）。
                    // test eax,eax ; je skip ; add eax,8 ; skip:
                    user_code.push_back(0x85);
                    user_code.push_back(0xC0);
                    const std::size_t skip_add = user_code.size();
                    user_code.push_back(0x74);
                    user_code.push_back(0x00);
                    user_code.push_back(0x83);  // add eax,8
                    user_code.push_back(0xC0);
                    user_code.push_back(0x08);
                    patch_rel8(skip_add, user_code.size());
                }
            }
            user_code.push_back(0x5F);  // pop edi
            user_code.push_back(0x5E);  // pop esi
            user_code.push_back(0x5B);  // pop ebx
            if (arg_bytes == 0) {
                user_code.push_back(0xC3);  // ret
            } else {
                user_code.push_back(0xC2);  // ret imm16
                user_code.push_back(
                    static_cast<std::uint8_t>(arg_bytes & 0xFF));
                user_code.push_back(
                    static_cast<std::uint8_t>((arg_bytes >> 8) & 0xFF));
            }
            ProgramObject::ProgramExport entry;
            entry.name = spec.name;
            entry.symbol = "ecxx_exp_" + std::to_string(i);
            entry.offset = thunk_offset;
            entry.arg_dwords = spec.arg_dwords;
            program_exports.push_back(std::move(entry));
        }
    }

    // C96-1：COFF 静态（含静态 DLL）的返回槽退出清理。COFF 没有 LinkImage
    // 的 var fixup，但槽同样在 `.data`；`_EStartup` 原本注册 E-1 空 `C3`
    // 给 MOtherHelp(3)，这里改为注册 ecode 尾部的清理桩（与 ECL 静态 OBJ
    // 逐槽 `mov eax,[slot]; test; je; push; MFree` 同构）。B98-3：DLL 每个
    // 文本/字节集导出独立槽也在这里逐槽释放（ECL 静态 DLL 清理片段同构）。
    // 只在 COFF 输出（非 LinkImage 视图）且存在槽时发射；无槽产物字节不变。
    // LinkImage 路径由 link_image.cpp 自行发射/注册。
    std::uint32_t coff_cleanup_callback = 0xFFFFFFFFu;
    if (!options.export_link_image_data &&
        (!subptr_ret_slots.empty() || !dll_export_ret_slots.empty())) {
        coff_cleanup_callback =
            static_cast<std::uint32_t>(user_code.size());
        const auto emit_slot_cleanup = [&](std::string_view slot) {
            const std::size_t load_at = user_code.size();
            user_code.push_back(0xA1);  // mov eax,[slot]（DIR32 符号）
            user_code.insert(user_code.end(), 4, 0);
            PendingRelocation load_relocation;
            load_relocation.offset =
                static_cast<std::uint32_t>(load_at + 1);
            load_relocation.symbol = relocation_symbol_id(slot);
            load_relocation.type = kRelDir32;
            relocations.push_back(load_relocation);
            user_code.push_back(0x85);  // test eax,eax
            user_code.push_back(0xC0);
            const std::size_t je_at = user_code.size();
            user_code.push_back(0x74);  // je .next
            user_code.push_back(0x00);
            user_code.push_back(0x50);  // push eax
            const std::size_t call_at = user_code.size();
            user_code.push_back(0xE8);  // call _krnl_MFree（REL32）
            user_code.insert(user_code.end(), 4, 0);
            PendingRelocation call_relocation;
            call_relocation.offset =
                static_cast<std::uint32_t>(call_at + 1);
            call_relocation.symbol = relocation_symbol_id("_krnl_MFree");
            call_relocation.type = kRelRel32;
            relocations.push_back(call_relocation);
            user_code.push_back(0x83);  // add esp,4
            user_code.push_back(0xC4);
            user_code.push_back(0x04);
            // 释放后清零：清理片段可能被 DllMain detach 与 krnln 退出链
            // 各调用一次（进程退出路径），清零保证幂等、避免 double free。
            user_code.push_back(0xC7);  // mov dword [slot],0
            user_code.push_back(0x05);
            const std::size_t store_at = user_code.size();
            user_code.insert(user_code.end(), 4, 0);
            PendingRelocation store_relocation;
            store_relocation.offset =
                static_cast<std::uint32_t>(store_at);
            store_relocation.symbol = relocation_symbol_id(slot);
            store_relocation.type = kRelDir32;
            relocations.push_back(store_relocation);
            user_code.insert(user_code.end(), 4, 0);  // imm32 = 0
            user_code[je_at + 1] = static_cast<std::uint8_t>(
                static_cast<std::int8_t>(static_cast<std::int64_t>(
                    user_code.size()) -
                    static_cast<std::int64_t>(je_at + 2)));
        };
        for (const std::string_view slot : subptr_ret_slots) {
            emit_slot_cleanup(slot);
        }
        for (const std::string& slot : dll_export_ret_slots) {
            emit_slot_cleanup(slot);
        }
        user_code.push_back(0xC3);  // ret
    }

    // B98-R6：全局容器构造/析构从启动方法移到独立 init/cleanup 片段。
    // 片段字节紧跟在 code 记录内的 `C3 C3` 之后
    // （用户方法 | C3 C3 | init | cleanup | 启动桩），启动桩 `call init`
    // 并在 `push <cleanup>` 后由 MOtherHelp(3) 注册清理回调。片段内的用户
    // 方法调用在此按 ecode 布局回填 REL32，其余重定位（const/var/help）
    // 带绝对 code 偏移交给 LinkImage 的 kind1/2/3 + help thunk 解析。
    //
    // 适用模式：EPK/易模块（link_image_module）以及 exe 的默认/独立/
    // `--static`（eager_global_init，ECL 启动桩实测在模块 `_启动子程序`
    // 之前调用生成的全局初始化方法）。`--static` DLL 保持原行为（未发现
    // ECL 静态 DLL 的 eager 证据）。B104/T5：默认动态/独立 DLL 只生成
    // cleanup 片段（LinkImage 启动桩返回其偏移，loader 在 detach 时调用），
    // 启动方法内的内联初始化仍保留（槽 `!=0` 跳过）作为惰性兜底。
    GeneratedMethod init_fragment_method;
    GeneratedMethod cleanup_fragment_method;
    bool has_init_fragment = false;
    bool has_cleanup_fragment = false;
    std::uint32_t init_fragment_offset = 0;
    std::uint32_t cleanup_fragment_offset = 0;
    std::vector<ProgramRelocation> init_fragment_relocations;
    std::vector<ProgramRelocation> cleanup_fragment_relocations;
    // COFF（`--static` exe）片段：模板在 C3 C3 之后、启动桩之前插入。
    std::vector<std::uint8_t> coff_init_fragment;
    std::vector<std::uint8_t> coff_cleanup_fragment;
    std::vector<std::uint8_t> coff_ecode_tail;
    std::uint32_t coff_cleanup_target = 0xFFFFFFFFu;
    // 合成启动的窗口工程已在包装层发射 init/cleanup 片段并在模态 LoadWin
    // 前后调用；再生成一份会重复析构（数组清理不清槽，标记会多出 D）。
    const bool synthetic_owns_lifecycle =
        synthetic_startup && synthetic_lifecycle_needed;
    // LinkImage DLL 只需要 detach cleanup；init 仍由启动方法内联完成。
    const bool link_image_dll_cleanup =
        options.link_image_dll &&
        data_layout_has_global_cleanup(data_layout.value());
    if (!synthetic_owns_lifecycle &&
        (((options.link_image_module || options.eager_global_init) &&
          data_layout_has_global_initializers(data_layout.value())) ||
         link_image_dll_cleanup)) {
        std::unordered_map<std::string_view, std::uint32_t, CoffStringHash,
                           CoffStringEqual>
            current_offsets;
        current_offsets.reserve(order.size() * 2 + 1);
        for (std::size_t i = 0; i < order.size(); ++i) {
            current_offsets.emplace(methods.methods[order[i]].symbol,
                                    method_base[i]);
        }
        // 把片段内的 ecode 相对 fixup 回填/换算成 code 记录绝对偏移。
        const auto rewrite_fragment_fixups =
            [&](GeneratedMethod& fragment, std::uint32_t base,
                std::vector<ProgramRelocation>& out,
                const char* label) -> common::Status {
            for (const GlobalFixup& fixup : fragment.fixups) {
                if (fixup.code_offset + 4 > fragment.code.size()) {
                    return common::Status::failure(
                        std::string("codegen: ") + label +
                        " fixup offset out of range");
                }
                if (fixup.type == kRelMethodDelta) {
                    const auto target = current_offsets.find(fixup.symbol);
                    if (target == current_offsets.end()) {
                        return common::Status::failure(
                            std::string("codegen: ") + label +
                            " SubPtr target method symbol " +
                            std::string(fixup.symbol) + " is not emitted");
                    }
                    write_u32(fragment.code, fixup.code_offset,
                              target->second);
                    ProgramRelocation relocation;
                    relocation.offset = base + fixup.code_offset;
                    relocation.symbol = "ecode";
                    relocation.type = kRelDir32;
                    out.push_back(std::move(relocation));
                    continue;
                }
                if (fixup.type == kRelRel32 &&
                    fixup.symbol.rfind(kMethodSymbolPrefix, 0) == 0) {
                    const auto target = current_offsets.find(fixup.symbol);
                    if (target == current_offsets.end()) {
                        return common::Status::failure(
                            std::string("codegen: ") + label +
                            " call to method symbol " +
                            std::string(fixup.symbol) + " is not emitted");
                    }
                    const std::int64_t next =
                        static_cast<std::int64_t>(base) +
                        static_cast<std::int64_t>(fixup.code_offset) + 4;
                    const std::int64_t displacement =
                        static_cast<std::int64_t>(target->second) - next;
                    if (displacement < INT32_MIN ||
                        displacement > INT32_MAX) {
                        return common::Status::failure(
                            std::string("codegen: ") + label +
                            " call displacement out of range");
                    }
                    write_u32(fragment.code, fixup.code_offset,
                              static_cast<std::uint32_t>(
                                  static_cast<std::int32_t>(displacement)));
                    continue;
                }
                ProgramRelocation relocation;
                relocation.offset = base + fixup.code_offset;
                relocation.symbol = std::string(fixup.symbol);
                relocation.type = fixup.type;
                out.push_back(std::move(relocation));
            }
            std::vector<GlobalFixup>().swap(fragment.fixups);
            return {};
        };
        // 片段与方法码共用目标 ABI / 方法表 / 库表；符号作用域取方法数+1，
        // 避免与方法内的常量/静态块符号重名。
        codegen_options.init_global_arrays = false;
        codegen_options.global_cleanup = false;
        // 动态数组空块头只在模块模式下急切分配（既有行为）；exe 保持
        // 惰性语义，避免改变“空数组”槽的合法 0 表示。
        codegen_options.allocate_dynamic_array_heads =
            options.link_image_module;
        // B104/T5：LinkImage DLL 不发射 eager init 片段（启动方法保留
        // 内联惰性构造；片段区只有 cleanup）。
        const bool wants_init_fragment =
            options.link_image_module || options.eager_global_init;
        if (wants_init_fragment) {
            codegen_options.symbol_scope =
                static_cast<std::uint32_t>(method_total + 1);
            auto fragment = generate_global_init_fragment(
                program, program.methods[method_index], data_layout.value(),
                codegen_options, &warnings);
            if (!fragment.ok()) return fragment.status();
            init_fragment_method = fragment.take();
            has_init_fragment = true;
            init_fragment_offset =
                static_cast<std::uint32_t>(user_code.size()) + 2;
            if (auto status = rewrite_fragment_fixups(
                    init_fragment_method, init_fragment_offset,
                    init_fragment_relocations, "global init fragment");
                !status.ok()) {
                return status;
            }
        }
        // C90-2：清理片段紧随 init，符号作用域 +2 与方法数+1 区分。
        // exe 的启动方法已在尾声内联析构全局容器（console 恒有；窗口工程
        // 仅在消息循环已结束时置 global_cleanup）。此时不再注册片段清理，
        // 否则数组元素析构会执行两次（w20c2_global_exit_dtor 多出 da/da）。
        // 模块模式与“启动方法不接管析构”（非模态窗口）仍用片段清理。
        const bool wants_cleanup_fragment =
            options.link_image_module ||
            options.link_image_dll ||
            (options.eager_global_init && !startup_global_cleanup);
        if (wants_cleanup_fragment) {
            codegen_options.symbol_scope =
                static_cast<std::uint32_t>(method_total + 2);
            auto cleanup = generate_global_cleanup_fragment(
                program, program.methods[method_index], data_layout.value(),
                codegen_options, &warnings);
            if (!cleanup.ok()) return cleanup.status();
            cleanup_fragment_method = cleanup.take();
            has_cleanup_fragment = true;
            cleanup_fragment_offset =
                has_init_fragment
                    ? init_fragment_offset +
                          static_cast<std::uint32_t>(
                              init_fragment_method.code.size())
                    : static_cast<std::uint32_t>(user_code.size()) + 2;
            if (auto status = rewrite_fragment_fixups(
                    cleanup_fragment_method, cleanup_fragment_offset,
                    cleanup_fragment_relocations,
                    "global cleanup fragment");
                !status.ok()) {
                return status;
            }
        }
        if (!options.export_link_image_data) {
            // COFF：片段字节由 emit_minimal_object 放在 C3 C3 之后，
            // 片段内的 const/var/help/ecode 重定位并入 COFF 重定位表。
            const auto append_relocations =
                [&](const std::vector<ProgramRelocation>& source) {
                    for (const ProgramRelocation& item : source) {
                        PendingRelocation relocation;
                        relocation.offset = item.offset;
                        relocation.symbol = relocation_symbol_id(item.symbol);
                        relocation.type = item.type;
                        relocations.push_back(relocation);
                    }
                };
            append_relocations(init_fragment_relocations);
            append_relocations(cleanup_fragment_relocations);
            coff_init_fragment = init_fragment_method.code;
            // 退出清理回调：全局 cleanup 片段 + 既有返回槽释放链
            // （若两者都存在，用 10B trampoline 顺序调用）。没有全局
            // cleanup 片段时保持既有返回槽链偏移。
            if (!has_cleanup_fragment) {
                coff_cleanup_target = coff_cleanup_callback;
            } else if (coff_cleanup_callback == 0xFFFFFFFFu) {
                coff_cleanup_fragment = cleanup_fragment_method.code;
                coff_cleanup_target = cleanup_fragment_offset;
            } else {
                coff_cleanup_fragment = cleanup_fragment_method.code;
                const std::uint32_t tail_offset =
                    cleanup_fragment_offset +
                    static_cast<std::uint32_t>(
                        coff_cleanup_fragment.size());
                const auto emit_rel32 = [&](std::uint8_t opcode,
                                            std::uint32_t instruction,
                                            std::uint32_t target) {
                    coff_ecode_tail.push_back(opcode);
                    const std::size_t operand = coff_ecode_tail.size();
                    coff_ecode_tail.insert(coff_ecode_tail.end(), 4, 0);
                    const std::int64_t displacement =
                        static_cast<std::int64_t>(target) -
                        static_cast<std::int64_t>(instruction + 5);
                    write_u32(coff_ecode_tail, operand,
                              static_cast<std::uint32_t>(
                                  static_cast<std::int32_t>(displacement)));
                };
                emit_rel32(0xE8, tail_offset, cleanup_fragment_offset);
                emit_rel32(0xE9, tail_offset + 5, coff_cleanup_callback);
                coff_cleanup_target = tail_offset;
            }
        }
    }

    MinimalTemplateOptions template_options;
    // 保留一份给 LinkImage（C19-3）：模板会随 emit_minimal_object 被移走，
    // 而 LinkImage 启动桩需要同一组 code 内偏移。数量很小（直接 0x0C
    // 模块数），复制代价可忽略。
    template_options.module_startup_offsets = module_startup_offsets;
    template_options.cleanup_callback_offset = coff_cleanup_callback;
    if (!coff_init_fragment.empty()) {
        // B98-R6：COFF `--static` exe 启动桩在模块启动方法之前调用 eager
        // 全局初始化片段；退出清理回调优先注册全局 cleanup 片段（与
        // 返回槽释放链合并时用 ecode_tail trampoline）。
        template_options.init_fragment = std::move(coff_init_fragment);
        template_options.cleanup_fragment =
            std::move(coff_cleanup_fragment);
        template_options.ecode_tail = std::move(coff_ecode_tail);
        template_options.cleanup_callback_offset = coff_cleanup_target;
    }
    template_options.user_code = std::move(user_code);
    template_options.use_ecl_empty_code = false;
    template_options.eform = std::move(eform);
    template_options.head0 = options.head0;
    template_options.typeinfos = std::move(typeinfos);
    template_options.typeinfos_extra = std::move(typeinfos_extra);
    template_options.libraries = options.libraries;
    template_options.dynamic_loader_entry = options.dynamic_loader_entry;
    template_options.debug_loader_entry = options.debug_build;
    // R15-13：与 ECL 一致，窗口工程必须在消息循环正常返回后才退出。
    // 合成启动的包装已按 ECL `_EStartup` 顺序内联
    // `_krnl_MLoadBeginWin(tag)` + `_krnl_MMessageLoop()`（见
    // make_window_wrapper），因此不再进入模板的第二次消息循环；显式启动
    // 方法（含模态/非模态 `载入`）仍由模板在 ecode 返回后调用
    // MMessageLoop。R15-11 曾把这条唯一调用也 NOP 掉，跨进程
    // SendMessage(WM_CLOSE) 时应用级循环从未处理关闭，krnln WinMain 最终
    // 返回 1 → CRT exit(1)；ECL 同一操作 exit 0。console 工程恒不设置。
    template_options.skip_message_loop =
        (window_launch && !options.link_image_module && synthetic_startup) ||
        options.dll_output;
    // 批 74 / W36b：DLL 工程写 ___eapp_info+4=1；自定义 `_DllMain@12`
    // 仅 legacy VC2010（默认 VC6 由 MFC dllmodul.obj 提供）。
    template_options.dll = options.dll_output;
    template_options.emit_custom_dllmain = options.emit_custom_dllmain;
    template_options.dll_exports.reserve(program_exports.size());
    for (const ProgramObject::ProgramExport& entry : program_exports) {
        MinimalExportSymbol symbol;
        symbol.symbol = entry.symbol;
        symbol.offset = entry.offset;
        template_options.dll_exports.push_back(std::move(symbol));
    }
    // C28-2：只有真正的窗口工程才把 typeinfos 第 0 条当窗口类型；非窗口
    // 工程现在也有数据型条目，不能用 !typeinfos.empty() 判定（否则第 0 条
    // 会被错误链到 _krnln_GetInterface_window@4）。
    template_options.window_typeinfo = window_launch;
    for (const WindowTypeInfoRelocation& relocation : type_relocations) {
        MinimalTypeInfoEntry entry;
        entry.index = relocation.index;
        entry.interface_symbol = relocation.interface_symbol;
        entry.relocate_property = relocation.relocate_property;
        entry.relocate_interface = relocation.relocate_interface;
        template_options.control_typeinfos.push_back(std::move(entry));
    }

    std::vector<TextConstant> text_constants;
    std::vector<StaticBlock> econst_blocks;
    std::vector<StaticBlock> rdata_blocks;
    // 同一声明常量（同 TAG）的块在所有方法间复用同一符号；收集时只保留
    // 首个定义，避免同一只读块重复进入节数据（客户端 2.5MB 资源常量被
    // 两处引用时曾使 exe +5.1MB）。
    std::unordered_set<std::string> static_block_symbols;
    const auto collect_static_block = [&](StaticBlock& block) {
        if (static_block_symbols.find(block.symbol) !=
            static_block_symbols.end()) {
            return;
        }
        static_block_symbols.insert(block.symbol);
        if (static_block_in_econst(block)) {
            econst_blocks.push_back(std::move(block));
        } else {
            rdata_blocks.push_back(std::move(block));
        }
    };
    std::vector<std::string> command_symbols;
    std::unordered_set<std::string> command_symbol_set;
    std::vector<DebugStatementInfo> debug_statements;
    std::size_t library_calls = 0;
    std::size_t dynamic_calls = 0;
    std::size_t dynamic_text_calls = 0;
    std::size_t user_calls = 0;
    std::size_t recursive_calls = 0;
    std::size_t dll_calls = 0;
    for (GeneratedMethod& method : generated) {
        library_calls += method.library_calls;
        dynamic_calls += method.dynamic_calls;
        dynamic_text_calls += method.dynamic_text_calls;
        user_calls += method.user_calls;
        recursive_calls += method.recursive_calls;
        dll_calls += method.dll_calls;
        for (const std::string& symbol : method.command_symbols) {
            if (command_symbol_set.find(symbol) !=
                command_symbol_set.end()) {
                continue;
            }
            command_symbol_set.insert(symbol);
            command_symbols.push_back(symbol);
        }
        for (TextConstant& constant : method.text_constants) {
            text_constants.push_back(std::move(constant));
        }
        for (StaticBlock& block : method.static_blocks) {
            collect_static_block(block);
        }
        for (DebugStatementInfo& info : method.debug_statements) {
            debug_statements.push_back(std::move(info));
        }
    }
    // 调试只读表（COFF）：供 debug_runtime_stub 在错误回调里按
    // `tag, offset` 查位置。布局：
    //   u32 count; record* {u32 tag,start,end,loc_offset;}; GBK 串。
    // loc_offset 相对 record 起点。按 (tag, start asc, end desc) 排序，
    // 运行期取“最后一个匹配”即为最内层语句。
    if (options.debug_map) {
        std::vector<const DebugStatementInfo*> located;
        located.reserve(debug_statements.size());
        for (const DebugStatementInfo& info : debug_statements) {
            if (!info.location_text.empty()) located.push_back(&info);
        }
        std::stable_sort(located.begin(), located.end(),
                         [](const DebugStatementInfo* left,
                            const DebugStatementInfo* right) {
                             if (left->method_tag != right->method_tag) {
                                 return left->method_tag < right->method_tag;
                             }
                             if (left->start != right->start) {
                                 return left->start < right->start;
                             }
                             return left->end > right->end;
                         });
        StaticBlock table;
        table.symbol = "_ecxx_debug_table";
        const auto append_u32 = [&table](std::uint32_t value) {
            table.bytes.push_back(static_cast<std::uint8_t>(value));
            table.bytes.push_back(static_cast<std::uint8_t>(value >> 8));
            table.bytes.push_back(static_cast<std::uint8_t>(value >> 16));
            table.bytes.push_back(static_cast<std::uint8_t>(value >> 24));
        };
        append_u32(static_cast<std::uint32_t>(located.size()));
        const std::size_t records_start = table.bytes.size();
        for (std::size_t i = 0; i < located.size(); ++i) {
            append_u32(located[i]->method_tag);
            append_u32(located[i]->start);
            append_u32(located[i]->end);
            append_u32(0);  // loc_offset 回填
        }
        for (std::size_t i = 0; i < located.size(); ++i) {
            const std::size_t record_offset = records_start + 16 * i;
            const std::uint32_t loc_offset = static_cast<std::uint32_t>(
                table.bytes.size() - record_offset);
            const std::size_t field = record_offset + 12;
            table.bytes[field] = static_cast<std::uint8_t>(loc_offset);
            table.bytes[field + 1] =
                static_cast<std::uint8_t>(loc_offset >> 8);
            table.bytes[field + 2] =
                static_cast<std::uint8_t>(loc_offset >> 16);
            table.bytes[field + 3] =
                static_cast<std::uint8_t>(loc_offset >> 24);
            const std::string& text = located[i]->location_text;
            table.bytes.insert(table.bytes.end(), text.begin(), text.end());
            table.bytes.push_back(0);
        }
        econst_blocks.push_back(std::move(table));
    }
    // 2b-3：vtable slot0/slot1 wrapper 的常量/静态块/命令符号并入工程池
    // （wrapper 不在 generated 里，但同样占用 ecode）。
    for (GeneratedMethod& method : vtable_wrapper_methods) {
        library_calls += method.library_calls;
        dynamic_calls += method.dynamic_calls;
        dynamic_text_calls += method.dynamic_text_calls;
        user_calls += method.user_calls;
        recursive_calls += method.recursive_calls;
        dll_calls += method.dll_calls;
        for (const std::string& symbol : method.command_symbols) {
            if (command_symbol_set.find(symbol) !=
                command_symbol_set.end()) {
                continue;
            }
            command_symbol_set.insert(symbol);
            command_symbols.push_back(symbol);
        }
        for (TextConstant& constant : method.text_constants) {
            text_constants.push_back(std::move(constant));
        }
        for (StaticBlock& block : method.static_blocks) {
            collect_static_block(block);
        }
    }
    // init 片段的常量/静态块/命令符号同样进入 const 池与命令表
    // （片段只用于 LinkImage，但共用同一份只读池最省内存）。
    if (has_init_fragment) {
        library_calls += init_fragment_method.library_calls;
        dynamic_calls += init_fragment_method.dynamic_calls;
        dynamic_text_calls += init_fragment_method.dynamic_text_calls;
        user_calls += init_fragment_method.user_calls;
        recursive_calls += init_fragment_method.recursive_calls;
        dll_calls += init_fragment_method.dll_calls;
        for (const std::string& symbol :
             init_fragment_method.command_symbols) {
            if (command_symbol_set.find(symbol) ==
                command_symbol_set.end()) {
                command_symbol_set.insert(symbol);
                command_symbols.push_back(symbol);
            }
        }
        for (TextConstant& constant : init_fragment_method.text_constants) {
            text_constants.push_back(std::move(constant));
        }
        for (StaticBlock& block : init_fragment_method.static_blocks) {
            collect_static_block(block);
        }
    }
    // C90-2：清理片段的常量/静态块/命令符号同样进入共享池。
    if (has_cleanup_fragment) {
        library_calls += cleanup_fragment_method.library_calls;
        dynamic_calls += cleanup_fragment_method.dynamic_calls;
        dynamic_text_calls += cleanup_fragment_method.dynamic_text_calls;
        user_calls += cleanup_fragment_method.user_calls;
        recursive_calls += cleanup_fragment_method.recursive_calls;
        dll_calls += cleanup_fragment_method.dll_calls;
        for (const std::string& symbol :
             cleanup_fragment_method.command_symbols) {
            if (command_symbol_set.find(symbol) ==
                command_symbol_set.end()) {
                command_symbol_set.insert(symbol);
                command_symbols.push_back(symbol);
            }
        }
        for (TextConstant& constant :
             cleanup_fragment_method.text_constants) {
            text_constants.push_back(std::move(constant));
        }
        for (StaticBlock& block : cleanup_fragment_method.static_blocks) {
            collect_static_block(block);
        }
    }
    // R15-12：合成启动 init/cleanup 片段同样占用 ecode，常量/静态块/命令
    // 符号必须并入工程池（否则链接期命令表/常量池缺项）。
    const auto merge_fragment =
        [&](GeneratedMethod& fragment) {
            library_calls += fragment.library_calls;
            dynamic_calls += fragment.dynamic_calls;
            dynamic_text_calls += fragment.dynamic_text_calls;
            user_calls += fragment.user_calls;
            recursive_calls += fragment.recursive_calls;
            dll_calls += fragment.dll_calls;
            for (const std::string& symbol : fragment.command_symbols) {
                if (command_symbol_set.find(symbol) !=
                    command_symbol_set.end()) {
                    continue;
                }
                command_symbol_set.insert(symbol);
                command_symbols.push_back(symbol);
            }
            for (TextConstant& constant : fragment.text_constants) {
                text_constants.push_back(std::move(constant));
            }
            for (StaticBlock& block : fragment.static_blocks) {
                collect_static_block(block);
            }
        };
    if (has_synthetic_lifecycle) {
        merge_fragment(synthetic_init_method);
        merge_fragment(synthetic_cleanup_method);
    }
    // D3-A：共享全局结构初始化 helper 占用 ecode，其文本常量/静态块/命令
    // 符号同样并入工程池（此前这些由每条方法内联各自登记）。
    if (has_global_struct_init) {
        merge_fragment(global_struct_init_method);
    }
    // 批 79：DLL 文本形参复制 helper 的 NULL 分支指向 1 字节 NUL 常量。
    // 只在该 helper 实际发射时进入常量池，并落在 econst 区间
    // `___eapp_info+0x10/+0x14` 内，使 _krnl_MFree 的常量保护自动跳过。
    if (dll_text_param_used) {
        TextConstant empty_text;
        empty_text.symbol = "__ecxx_dll_empty_text";
        empty_text.bytes.push_back(0);
        text_constants.push_back(std::move(empty_text));
    }
    // C91-1：`&方法` thunk 文本复制 helper 的 NULL 分支同样需要 1B NUL
    // econst（方法看到空文本而非 NULL；MFree 常量保护区跳过释放）。
    if (subptr_text_param_used) {
        TextConstant empty_text;
        empty_text.symbol = "__ecxx_subptr_empty_text";
        empty_text.bytes.push_back(0);
        text_constants.push_back(std::move(empty_text));
    }
    // C98-1：vtable/COM 槽字节集形参复制 helper 的 NULL 分支使用 econst
    // 空字节集块（12B：{ref=1, size=0} + 空数组元素槽，与
    // emit_empty_bin_pointer 同形）。前缀 `__ecxx_bin` 使其落入 econst，
    // `_krnl_MFree` 常量保护区据此跳过释放。
    if (subptr_bin_param_used) {
        StaticBlock empty_bin;
        empty_bin.symbol = "__ecxx_bin_subptr_empty";
        empty_bin.bytes.assign(12, 0);
        empty_bin.bytes[0] = 1;  // ref = 1（常量空块）
        econst_blocks.push_back(std::move(empty_bin));
    }
    template_options.command_symbols = std::move(command_symbols);
    // W22：DLL 命令表（已按首次调用顺序去重）。
    template_options.dll_calls = std::move(dll_call_table.entries);

    // 批 75 / B98-3：DLL 文本/字节集返回的“上次返回值”槽（每导出 4B，
    // 零初始化，符号偏移 = 4*i）。ECL 静态 DLL 实测每导出独立槽；thunk 只
    // 释放/保存自己的槽，进程退出清理片段逐槽释放。
    if (!dll_export_ret_slots.empty()) {
        MinimalDataSection text_return;
        text_return.name = ".data";
        text_return.characteristics = 0xC0300040u;  // data/read/write/4B
        text_return.data.assign(dll_export_ret_slots.size() * 4u, 0);
        text_return.symbols.reserve(dll_export_ret_slots.size());
        for (std::size_t i = 0; i < dll_export_ret_slots.size(); ++i) {
            text_return.symbols.push_back(
                {dll_export_ret_slots[i],
                 static_cast<std::uint32_t>(i * 4u)});
        }
        template_options.extra_data_sections.push_back(std::move(text_return));
    }
    // C96-1：`&方法`/vtable thunk 的每方法“上次返回”槽（4B，零初始化）。
    // 专用 `.data` 节，符号偏移 = 4*i；LinkImage 视图另以 data_size+4*i
    // 追加到 var 尾部（见下方 export_link_image_data 分支）。
    if (!subptr_ret_slots.empty()) {
        MinimalDataSection ret_slots;
        ret_slots.name = ".data";
        ret_slots.characteristics = 0xC0300040u;  // data/read/write/4B
        ret_slots.data.assign(subptr_ret_slots.size() * 4u, 0);
        ret_slots.symbols.reserve(subptr_ret_slots.size());
        for (std::size_t i = 0; i < subptr_ret_slots.size(); ++i) {
            ret_slots.symbols.push_back(
                {std::string(subptr_ret_slots[i]),
                 static_cast<std::uint32_t>(i * 4u)});
        }
        template_options.extra_data_sections.push_back(std::move(ret_slots));
    }

    if (!data_layout.value().data.empty()) {
        MinimalDataSection data_section;
        data_section.name = ".data";
        // CNT_INITIALIZED_DATA | MEM_READ | MEM_WRITE | 4B 对齐。
        data_section.characteristics = 0xC0300040u;
        data_section.data = data_layout.value().data;
        data_section.symbols.reserve(data_layout.value().variables.size());
        for (const DataVariable& variable : data_layout.value().variables) {
            data_section.symbols.push_back(
                {variable.symbol, variable.offset});
        }
        template_options.extra_data_sections.push_back(
            std::move(data_section));
    }
    // CLASS-MODEL 2b-1：vtable 数据节（独立 .rdata，避免挤占文本常量池）。
    // 2b-4：LinkImage/EPK 没有链接器与数据节，vtable 块改追加到 const 池
    // （kind3 表项），因此只在 COFF 导出视图关闭时进数据节。
    if (has_vtable_section && !options.export_link_image_data) {
        template_options.extra_data_sections.push_back(
            std::move(vtable_section));
    }
    // W18/W35a：文本字面量（GBK + NUL）打包进 econst 节，并把节首/长度
    // 写进 ___eapp_info +0x10/+0x14。krnln 的 _krnl_MFree 依赖该区间
    // 跳过常量指针；否则释放文本常量会破坏堆。
    // W9c：字节集字面量/常量块也放入 econst（4B 对齐、保持首次引用顺序），
    // 与 ECL 布局一致，并让 _krnl_MFree 对误传入的字节集常量同样跳过。
    //
    // W35：同一份只读池同时导出给 LinkImage const 记录。原 .rdata 定长
    // 数组块在 LinkImage 中没有独立节，追加到池尾并以 const 基址修正。
    std::vector<std::uint8_t> link_const_data;
    {
        std::size_t const_bytes = 0;
        for (const TextConstant& constant : text_constants) {
            const_bytes += constant.bytes.size() + 4;
        }
        for (const StaticBlock& block : econst_blocks) {
            const_bytes += block.bytes.size() + 4;
        }
        for (const StaticBlock& block : rdata_blocks) {
            const_bytes += block.bytes.size() + 4;
        }
        link_const_data.reserve(const_bytes);
    }
    std::vector<ProgramConstantEntry> link_const_entries;
    // 2b-4：vtable 槽的 const 记录表项（kind3）在追加 vtable 块时收集。
    std::vector<ProgramConstantFixup> link_const_fixups;
    const auto append_const_block = [&link_const_data, &link_const_entries](
                                        std::string_view symbol,
                                        const std::vector<std::uint8_t>& bytes) {
        while (link_const_data.size() % 4 != 0) link_const_data.push_back(0);
        ProgramConstantEntry entry;
        entry.symbol = std::string(symbol);
        entry.offset = static_cast<std::uint32_t>(link_const_data.size());
        entry.size = static_cast<std::uint32_t>(bytes.size());
        link_const_entries.push_back(std::move(entry));
        link_const_data.insert(link_const_data.end(), bytes.begin(),
                               bytes.end());
    };
    for (const TextConstant& constant : text_constants) {
        // 文本常量不强制 4B 对齐（与 ECL 的 NUL 池一致）。
        ProgramConstantEntry entry;
        entry.symbol = constant.symbol;
        entry.offset = static_cast<std::uint32_t>(link_const_data.size());
        entry.size = static_cast<std::uint32_t>(constant.bytes.size());
        link_const_entries.push_back(std::move(entry));
        link_const_data.insert(link_const_data.end(), constant.bytes.begin(),
                               constant.bytes.end());
    }
    for (const StaticBlock& block : econst_blocks) {
        append_const_block(block.symbol, block.bytes);
    }
    if (!text_constants.empty() || !econst_blocks.empty()) {
        MinimalDataSection strings;
        strings.name = "econst";
        strings.characteristics = 0x40300000u;  // data/read/4B
        strings.symbols.reserve(link_const_entries.size());
        for (const ProgramConstantEntry& entry : link_const_entries) {
            strings.symbols.push_back({entry.symbol, entry.offset});
        }
        // 不需要 LinkImage 视图时直接移入节数据，避免额外拷贝。
        if (options.export_link_image_data) {
            strings.data = link_const_data;
        } else {
            strings.data = std::move(link_const_data);
        }
        template_options.extra_data_sections.push_back(std::move(strings));
    }
    // W20a：数组字面量的定长块（[nDims][dims][elements]）同样只读。
    if (!rdata_blocks.empty()) {
        MinimalDataSection blocks;
        blocks.name = ".rdata";
        blocks.characteristics = 0x40300000u;  // data/read/4B
        blocks.symbols.reserve(rdata_blocks.size());
        for (const StaticBlock& block : rdata_blocks) {
            blocks.symbols.push_back(
                {block.symbol,
                 static_cast<std::uint32_t>(blocks.data.size())});
            blocks.data.insert(blocks.data.end(), block.bytes.begin(),
                               block.bytes.end());
            if (options.export_link_image_data) {
                append_const_block(block.symbol, block.bytes);
            }
        }
        template_options.extra_data_sections.push_back(std::move(blocks));
    }
    // CLASS-MODEL 2b-4：LinkImage/EPK 的 vtable 块追加到 const 池尾
    // （既有文本常量/econst/rdata 偏移保持不变）。每个非 0 槽登记
    // `(const_off<<3)|3`：loader 把方法 code 偏移叠加上 code 数据基址。
    // 类符号 `__ecxx_vt_*` 登记为 const 常量，供对象头/类身份比较的
    // DIR32 解析成 kind1。0 值槽不登记（否则加载后变成 code_base 野地址）。
    //
    // R25-C2：wrapper 诊断默认全量（COFF/exe 数据节确实发射全部 vtable；
    // `trim_vtables == false` 的保守回退也全量发射）。只有 LinkImage/EPK
    // 真正裁剪时，才把诊断过滤到最终保留的块。
    bool filter_vtable_wrapper_diags =
        options.export_link_image_data && has_vtable_section;
    std::unordered_set<std::string> retained_vtable_symbols;
    if (has_vtable_section && options.export_link_image_data) {
        // R18-R4：只追加被引用的类 vtable（COFF 数据节保持全量）。
        // 此阶段方法/init 片段/wrapper 的代码重定位已全部生成，
        // `__ecxx_vt_*` 引用集合是实际使用类的超集（对象头初始化、类身份
        // 比较、类数组元素都会产生符号）。若引用了不在 symbols 中的 vtable
        // 符号，无法保证安全，退回全量发射。
        std::unordered_set<std::string> used_vtable_symbols;
        for (const PendingRelocation& relocation : relocations) {
            if (relocation.symbol >= relocation_symbol_names.size()) {
                continue;
            }
            const std::string& name =
                relocation_symbol_names[relocation.symbol];
            if (name.rfind("__ecxx_vt_", 0) == 0) {
                used_vtable_symbols.insert(name);
            }
        }
        // 全局 init 片段的重定位单独收集（尚未并入 relocations）：
        // 类全局变量的 `_初始化` 会写对象头 vtable 指针。
        for (const ProgramRelocation& relocation :
             init_fragment_relocations) {
            if (relocation.symbol.rfind("__ecxx_vt_", 0) == 0) {
                used_vtable_symbols.insert(relocation.symbol);
            }
        }
        // C90-2：模块 cleanup 片段同样引用类 vtable（_销毁 分派/字段析构）。
        for (const ProgramRelocation& relocation :
             cleanup_fragment_relocations) {
            if (relocation.symbol.rfind("__ecxx_vt_", 0) == 0) {
                used_vtable_symbols.insert(relocation.symbol);
            }
        }
        const auto symbol_known = [&](const std::string& symbol) {
            for (const MinimalDataSymbol& item : vtable_section.symbols) {
                if (item.name == symbol) return true;
            }
            return false;
        };
        bool trim_vtables = true;
        for (const std::string& symbol : used_vtable_symbols) {
            if (symbol_known(symbol)) continue;
            trim_vtables = false;
            warnings.push_back(
                "vtable: 引用的符号 " + symbol +
                " 不在类表中，跳过 vtable 裁剪（全量发射）");
            break;
        }
        if (!trim_vtables) filter_vtable_wrapper_diags = false;
        while (link_const_data.size() % 4 != 0) link_const_data.push_back(0);
        // 旧块起始偏移 → 新 const 偏移（仅保留块）。
        std::unordered_map<std::uint32_t, std::uint32_t> vtable_offsets;
        for (std::size_t i = 0; i < vtable_section.symbols.size(); ++i) {
            const std::uint32_t start = vtable_section.symbols[i].offset;
            const std::uint32_t end =
                i + 1 < vtable_section.symbols.size()
                    ? vtable_section.symbols[i + 1].offset
                    : static_cast<std::uint32_t>(
                          vtable_section.data.size());
            if (trim_vtables &&
                used_vtable_symbols.find(vtable_section.symbols[i].name) ==
                    used_vtable_symbols.end()) {
                continue;  // 未被任何代码引用的基类/未实例化类
            }
            while (link_const_data.size() % 4 != 0) {
                link_const_data.push_back(0);
            }
            const std::uint32_t new_start =
                static_cast<std::uint32_t>(link_const_data.size());
            vtable_offsets.emplace(start, new_start);
            retained_vtable_symbols.insert(vtable_section.symbols[i].name);
            ProgramConstantEntry entry;
            entry.symbol = vtable_section.symbols[i].name;
            entry.offset = new_start;
            entry.size = end - start;
            link_const_entries.push_back(std::move(entry));
            link_const_data.insert(
                link_const_data.end(),
                vtable_section.data.begin() + start,
                vtable_section.data.begin() + end);
        }
        for (const MinimalDataRelocation& relocation :
             vtable_section.relocations) {
            // 定位该重定位所属的旧块；被裁掉的块（未引用类）不登记。
            std::uint32_t owner_start = 0;
            bool owner_found = false;
            for (std::size_t i = 0; i < vtable_section.symbols.size(); ++i) {
                const std::uint32_t start =
                    vtable_section.symbols[i].offset;
                const std::uint32_t end =
                    i + 1 < vtable_section.symbols.size()
                        ? vtable_section.symbols[i + 1].offset
                        : static_cast<std::uint32_t>(
                              vtable_section.data.size());
                if (relocation.offset >= start && relocation.offset < end) {
                    owner_start = start;
                    owner_found = true;
                    break;
                }
            }
            if (!owner_found) continue;
            const auto mapped = vtable_offsets.find(owner_start);
            if (mapped == vtable_offsets.end()) continue;
            // 数据节重定位的符号固定是 COFF 的 `ecode`；LinkImage 用
            // kind3 表达同一语义，符号本身不参与。
            ProgramConstantFixup fixup;
            fixup.offset =
                mapped->second + (relocation.offset - owner_start);
            fixup.kind = 3;
            link_const_fixups.push_back(fixup);
        }
    }
    // R25-C2：wrapper 诊断后移——只报最终会发射的 vtable 块。被 R18-R4
    // 裁掉的块占位 0 不会被下游看到，静默丢弃；保留块的 slot0/slot1=0
    // 仍然逐类告警（级别不变，另在汇总行给出保留块数量）。
    {
        std::size_t wrapper_failures = 0;
        std::size_t failed_retained_classes = 0;
        for (const VtableWrapperDiagnostic& diag : vtable_wrapper_diags) {
            if (filter_vtable_wrapper_diags &&
                retained_vtable_symbols.find(diag.symbol) ==
                    retained_vtable_symbols.end()) {
                continue;  // 被裁掉的类：vtable 不发射，占位 0 无暴露面
            }
            const bool slot0_failed = !diag.slot0_message.empty();
            const bool slot1_failed = !diag.slot1_message.empty();
            if (!slot0_failed && !slot1_failed) continue;
            if (slot0_failed) {
                warnings.push_back(diag.slot0_message);
                ++wrapper_failures;
            }
            if (slot1_failed) {
                warnings.push_back(diag.slot1_message);
                ++wrapper_failures;
            }
            ++failed_retained_classes;
        }
        if (wrapper_failures != 0) {
            std::string summary =
                "vtable: " + std::to_string(wrapper_failures) +
                " 个 slot0/slot1 wrapper 未生成（占位 0；跨 ECL 直接调用"
                "该槽会在运行期崩溃";
            if (filter_vtable_wrapper_diags) {
                summary += "；保留 vtable 块 " +
                           std::to_string(retained_vtable_symbols.size()) +
                           " 个，其中 " +
                           std::to_string(failed_retained_classes) +
                           " 个类的 wrapper 失败";
            }
            summary += "）";
            warnings.push_back(std::move(summary));
        }
    }
    template_options.extra_code_relocations.reserve(relocations.size());
    template_options.relocation_symbol_count = relocation_symbol_names.size();
    for (const PendingRelocation& relocation : relocations) {
        MinimalCodeRelocation entry;
        entry.offset = relocation.offset;
        entry.symbol = relocation_symbol_names[relocation.symbol];
        entry.type = relocation.type;
        entry.symbol_id = relocation.symbol;
        template_options.extra_code_relocations.push_back(entry);
    }
    // 模板已持有紧凑重定位表；exe 路径可释中间的驻留下标表（符号名向量
    // 仍被 string_view 借用，不能释放）。LinkImage 还要从它构建视图。
    if (!options.export_link_image_data) {
        std::vector<PendingRelocation>().swap(relocations);
    }
    trace_peak_memory("codegen.templates");
    cg_phase("templates");
    // emit_minimal_object 右值入口会移动 user_code；LinkImage 视图仍需要
    // 纯用户方法码，导出路径先保留一份（调试通路，工程规模小）。
    std::vector<std::uint8_t> link_user_code;
    if (options.export_link_image_data) {
        link_user_code = template_options.user_code;
    }
    auto emitted = emit_minimal_object(std::move(template_options));
    if (!emitted.ok()) return emitted.status();
    trace_peak_memory("codegen.object");
    cg_phase("object/coff");

    ProgramObject result;
    result.object = emitted.value().object;
    if (synthetic_startup) {
        // R15-11：无显式启动方法的窗口工程使用合成空启动；日志/报告统一
        // 记为 `_启动子程序`，不指向任意用户方法。
        result.startup_method = "_启动子程序";
        result.startup_tag = 0;
    } else {
        result.startup_method = std::string(
            ast::string_at(program, program.methods[method_index].name));
        result.startup_tag = program.methods[method_index].tag;
    }
    result.method_code_size = emitted.value().info.ecode_user_size;
    result.ecode_region_size = emitted.value().info.ecode_region_size;
    result.startup_offset = emitted.value().info.startup_offset;
    result.data_size = data_layout.value().data.size();
    result.data_variable_count = data_layout.value().variables.size();
    result.library_calls = library_calls;
    result.dynamic_calls = dynamic_calls;
    result.dynamic_text_calls = dynamic_text_calls;
    result.text_constant_count = text_constants.size();
    result.method_count = order.size();
    result.user_calls = user_calls;
    result.recursive_calls = recursive_calls;
    result.dll_calls = dll_calls;
    result.dll_commands = template_options.dll_calls.size();
    result.methods.reserve(order.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        ProgramMethodInfo info;
        info.tag = program.methods[order[i]].tag;
        info.index = order[i];
        info.offset = method_base[i];
        info.size = method_code_sizes[i];
        info.name =
            ast::string_at(program, program.methods[order[i]].name);
        info.startup = !synthetic_startup && i == 0;
        info.raw_ret_cleanup = methods.methods[order[i]].raw_ret_cleanup;
        result.methods.push_back(std::move(info));
    }
    result.debug_statements = std::move(debug_statements);
    result.subptr_thunks = std::move(subptr_thunks);
    result.subptr_return_slot_symbols.reserve(subptr_ret_slots.size());
    for (const std::string_view symbol : subptr_ret_slots) {
        result.subptr_return_slot_symbols.emplace_back(symbol);
    }
    result.exports = std::move(program_exports);
    result.class_stub_slots = class_stub_slot_count;
    // 模块 init 片段（方案 A）：偏移相对 code 记录数据（用户方法 + C3 C3
    // 之后）。空 = 没有需要运行期构造的全局容器。
    result.init_fragment = std::move(init_fragment_method.code);
    result.init_fragment_offset = init_fragment_offset;
    result.cleanup_fragment = std::move(cleanup_fragment_method.code);
    result.cleanup_fragment_offset = cleanup_fragment_offset;
    result.module_startup_offsets = std::move(module_startup_offsets);

    // W35：导出 LinkImage 所需的 code/const/var/重定位视图。默认关闭，
    // 保证 exe 编译路径不保留额外大缓冲。
    result.head0 = options.head0;
    result.window_project = window_launch;
    result.synthetic_startup = synthetic_startup;
    if (options.export_link_image_data) {
        result.code = std::move(link_user_code);
        result.const_data = std::move(link_const_data);
        result.constants = std::move(link_const_entries);
        result.const_fixups = std::move(link_const_fixups);
        result.data_symbols.reserve(data_layout.value().variables.size());
        for (const DataVariable& variable : data_layout.value().variables) {
            ProgramDataSymbol symbol;
            symbol.symbol = variable.symbol;
            symbol.offset = variable.offset;
            symbol.size = variable.size;
            result.data_symbols.push_back(std::move(symbol));
        }
        // C96-1：每方法“上次返回”槽追加在全部全局之后（不用 ECL 的
        // var+4 起排，避免覆盖第 2 个及以后全局的缺陷）。
        const std::uint32_t slot_base =
            static_cast<std::uint32_t>(result.data_size);
        for (std::size_t i = 0;
             i < result.subptr_return_slot_symbols.size(); ++i) {
            ProgramDataSymbol symbol;
            symbol.symbol = result.subptr_return_slot_symbols[i];
            symbol.offset =
                slot_base + static_cast<std::uint32_t>(i * 4u);
            symbol.size = 4;
            result.data_symbols.push_back(std::move(symbol));
        }
        result.data_has_initial_values =
            std::any_of(data_layout.value().data.begin(),
                        data_layout.value().data.end(),
                        [](std::uint8_t byte) { return byte != 0; });
        result.relocations.reserve(relocations.size() +
                                   init_fragment_relocations.size() +
                                   cleanup_fragment_relocations.size());
        for (const PendingRelocation& relocation : relocations) {
            ProgramRelocation entry;
            entry.offset = relocation.offset;
            entry.symbol = relocation_symbol_names[relocation.symbol];
            entry.type = relocation.type;
            result.relocations.push_back(std::move(entry));
        }
        // 片段的 const/var/help 重定位偏移已换算到 code 记录绝对偏移。
        for (ProgramRelocation& relocation : init_fragment_relocations) {
            result.relocations.push_back(std::move(relocation));
        }
        for (ProgramRelocation& relocation : cleanup_fragment_relocations) {
            result.relocations.push_back(std::move(relocation));
        }
        result.dll_imports = template_options.dll_calls;
        result.eform = template_options.eform;
        // 批 82（C82-1）：LinkImage EPK import 键（index 顺序）。COFF 路径
        // 不分配 index，恒为空。
        result.epk_import_keys =
            std::move(codegen_shared_cache.epk_import_keys);
    }

    result.warnings = std::move(warnings);
    return result;
}

}  // namespace ecxx::codegen
