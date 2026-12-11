// ecxx — W11 字面量数组 ArrayHint 判定（批 53 从 parse_txt.cpp 拆出）。
#include "text/array_hint_apply.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace ecxx::text {

using ast::ExprId;
using ast::ExprKind;
using ast::RefKind;
using ast::StmtId;
using ast::StmtKind;

ArrayHintApplier::ArrayHintApplier(
    ast::Program& program, const std::vector<std::string>& library_names,
    const libmeta::LibMetadataSet& libmeta)
    : program_(program), library_names_(library_names), libmeta_set_(libmeta) {}

bool ArrayHintApplier::is_array_var(const ast::VarDecl& var) {
    return var.dims != 0 || (var.flags & 8u) != 0;
}

const ast::VarDecl* ArrayHintApplier::var_of_tag(std::uint32_t tag) const {
    const auto found = vars_.find(tag);
    return found == vars_.end() ? nullptr : found->second;
}

void ArrayHintApplier::run() {
    ast::Program& program = program_;
    methods_.reserve(program.methods.size() * 2 + 1);
    for (const ast::Method& method : program.methods) {
        methods_.emplace(method.tag, &method);
    }
    dlls_.reserve(program.dlls.size() * 2 + 1);
    for (const ast::DllDecl& dll : program.dlls) dlls_.emplace(dll.tag, &dll);
    vars_.reserve(program.vars.size() * 2 + 1);
    for (const ast::VarDecl& var : program.vars) vars_.emplace(var.tag, &var);
    consts_.reserve(program.consts.size() * 2 + 1);
    for (const ast::ConstDecl& constant : program.consts) {
        consts_.emplace(constant.tag, &constant);
    }
    lib_metadata_.assign(library_names_.size(), nullptr);
    for (std::size_t i = 0; i < library_names_.size(); ++i) {
        lib_metadata_[i] = libmeta_set_.find(library_names_[i]);
    }

    for (std::uint32_t i = 0; i < program.methods.size(); ++i) {
        hint_stmt(program.methods[i].body, program.methods[i].ret_type, 0);
    }
}

// 只有数值字面量（整数/小数/数值常量，空白元素忽略）才构成字节集
// 字面量；文本/逻辑/日期元素仍是普通数组（ECL 对字节集目标报 10044，
// 如 `b ＝ {"a", "b"}` / `b ＝ {真, 假}`）。不能因目标类型把它们
// 标成 ByteSet，否则会把 ECL 拒绝的类型不匹配静默放行。
bool ArrayHintApplier::is_byteset_literal(const ast::Expr& array) const {
    for (std::uint32_t i = 0; i < array.kids.count; ++i) {
        const std::size_t position = array.kids.begin + i;
        if (position >= program_.arena.expr_children.size()) return false;
        const ast::ExprId element_id = program_.arena.expr_children[position];
        if (element_id == 0) continue;  // 省略元素
        const ast::Expr* element = ast::expr_at(program_, element_id);
        if (element == nullptr || element->kind != ExprKind::Literal) {
            return false;
        }
        const auto kind = static_cast<ast::LitKind>(element->lit_kind);
        if (kind == ast::LitKind::Empty || kind == ast::LitKind::Int ||
            kind == ast::LitKind::Double) {
            continue;
        }
        if (kind == ast::LitKind::Const) {
            const ast::Ref* ref = ast::ref_at(program_, element->ref);
            const auto found =
                ref != nullptr ? consts_.find(ref->tag) : consts_.end();
            if (found != consts_.end() &&
                (found->second->kind == ast::LitKind::Int ||
                 found->second->kind == ast::LitKind::Double)) {
                continue;
            }
        }
        return false;
    }
    return true;
}

void ArrayHintApplier::mark_direct(ast::ExprId id, bool target_array,
                                   bool target_binary) {
    ast::Expr* expr = ast::expr_at(program_, id);
    if (expr == nullptr) return;
    // R23-R2 规则 A：`选择`(201)/`多项选择`(202) 在字节集目标上下文里
    // 把 hint 穿透到分支字面量数组。只穿透字节集目标（target_binary
    // 且非数组目标）；分支仍要求 is_byteset_literal。整数/数组/结构
    // 成员目标不传播，负例见 test_c23_select_array_hint。
    if (expr->kind == ExprKind::CallExpr && target_binary && !target_array) {
        const ast::Ref* ref = ast::ref_at(program_, expr->ref);
        if (ref != nullptr && ref->kind == RefKind::Core &&
            (ref->tag == 201 || ref->tag == 202)) {
            // kids[0] 是条件/索引，kids[1..] 是各分支。
            for (std::uint32_t i = 1; i < expr->kids.count; ++i) {
                const std::size_t position = expr->kids.begin + i;
                if (position >= program_.arena.expr_children.size()) break;
                mark_direct(program_.arena.expr_children[position], false, true);
            }
            return;
        }
    }
    if (expr->kind != ExprKind::Array) return;
    if (target_array) {
        expr->u8b = static_cast<std::uint8_t>(ast::ArrayHint::Array);
    } else if (target_binary && is_byteset_literal(*expr)) {
        expr->u8b = static_cast<std::uint8_t>(ast::ArrayHint::ByteSet);
    }
}

// 左值目标：整体数组 → Array；标量/元素类型为字节集 → ByteSet。
void ArrayHintApplier::lvalue_hint(ast::ExprId id, bool& target_array,
                                   bool& target_binary) const {
    target_array = false;
    target_binary = false;
    const ast::Expr* expr = ast::expr_at(program_, id);
    if (expr == nullptr) return;
    const ast::Expr* base = expr;
    if (expr->kind == ExprKind::Index) {
        // 多维下标回溯到根变量；元素类型与根数组声明类型一致。
        base = ast::expr_at(program_, expr->expr_a);
        int depth = 0;
        while (base != nullptr && base->kind == ExprKind::Index &&
               depth++ < 64) {
            base = ast::expr_at(program_, base->expr_a);
        }
    }
    if (base == nullptr ||
        (base->kind != ExprKind::RefExpr && base->kind != ExprKind::Member)) {
        return;
    }
    const ast::Ref* ref = ast::ref_at(program_, base->ref);
    const ast::VarDecl* var = ref != nullptr ? var_of_tag(ref->tag) : nullptr;
    if (var == nullptr) return;
    const bool array_var = is_array_var(*var);
    if (expr->kind == ExprKind::Index) {
        // 单字节下标（字节集 b[i]）的右值是标量，不是字面量数组；
        // 只有数组元素才可能以 `{...}` 作为字节集元素值。
        if (!array_var) return;
        target_binary = (var->type & ~kArrayFlag) == kBinaryType;
        return;
    }
    if (array_var) {
        target_array = true;
        return;
    }
    target_binary = (var->type & ~kArrayFlag) == kBinaryType;
}

void ArrayHintApplier::hint_param(std::uint32_t type, bool array_param,
                                  ast::ExprId arg_id) {
    const bool array_target = array_param;
    const bool binary_target = !array_param && (type & ~kArrayFlag) == kBinaryType;
    if (array_target || binary_target) {
        mark_direct(arg_id, array_target, binary_target);
    }
}

void ArrayHintApplier::hint_call(const ast::Ref& ref, ast::ExprId receiver,
                                 ast::Range args, int depth) {
    if (depth > 256) return;
    bool receiver_in_args = false;
    if (receiver != 0 && args.count != 0 &&
        args.begin < program_.arena.expr_children.size()) {
        receiver_in_args = program_.arena.expr_children[args.begin] == receiver;
    }
    const std::uint32_t start = receiver_in_args ? 1u : 0u;
    if (start > args.count) return;
    const std::uint32_t explicit_count = args.count - start;
    const auto arg_id = [&](std::uint32_t index) -> ast::ExprId {
        const std::size_t position = args.begin + start + index;
        return position < program_.arena.expr_children.size()
                   ? program_.arena.expr_children[position]
                   : 0;
    };
    switch (ref.kind) {
        case RefKind::Method: {
            if (ref.lib != kUserLib) break;
            const auto found = methods_.find(ref.tag);
            if (found == methods_.end()) break;
            const ast::Method* method = found->second;
            const std::uint32_t count =
                std::min(explicit_count, method->params.count);
            for (std::uint32_t i = 0; i < count; ++i) {
                const ast::VarDecl& param =
                    program_.vars[method->params.begin + i];
                hint_param(param.type, is_array_var(param), arg_id(i));
            }
            break;
        }
        case RefKind::Dll: {
            const auto found = dlls_.find(ref.tag);
            if (found == dlls_.end()) break;
            const ast::DllDecl* dll = found->second;
            const std::uint32_t count =
                std::min(explicit_count, dll->params.count);
            for (std::uint32_t i = 0; i < count; ++i) {
                const ast::VarDecl& param =
                    program_.vars[dll->params.begin + i];
                hint_param(param.type, is_array_var(param), arg_id(i));
            }
            break;
        }
        case RefKind::Lib:
        case RefKind::Core: {
            if (ref.lib >= lib_metadata_.size()) break;
            const libmeta::LibMetadata* meta = lib_metadata_[ref.lib];
            if (meta == nullptr) break;
            const libmeta::CommandInfo* command = meta->command(ref.tag);
            if (command == nullptr) break;
            // 成员命令的平坦写法无法可靠对齐实参与形参，跳过。
            if (command->is_member() && receiver == 0) break;
            const std::uint32_t count = static_cast<std::uint32_t>(
                std::min<std::size_t>(explicit_count, command->args.size()));
            for (std::uint32_t i = 0; i < count; ++i) {
                const libmeta::ArgInfo& arg = command->args[i];
                const bool array_param = (arg.state & 0x28u) != 0;
                hint_param(arg.type, array_param, arg_id(i));
            }
            break;
        }
        default:
            break;
    }
}

void ArrayHintApplier::hint_expr(ast::ExprId id, int depth) {
    if (id == 0 || depth > 256) return;
    ast::Expr* expr = ast::expr_at(program_, id);
    if (expr == nullptr) return;
    if (expr->kind == ExprKind::CallExpr) {
        const ast::Ref* ref = ast::ref_at(program_, expr->ref);
        if (ref != nullptr) {
            hint_call(*ref, expr->expr_a, expr->kids, depth + 1);
        }
    }
    switch (expr->kind) {
        case ExprKind::CallExpr:
            hint_expr(expr->expr_a, depth + 1);  // receiver
            [[fallthrough]];
        case ExprKind::Array:
        case ExprKind::Binary:
        case ExprKind::Unary:
            for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
                if (expr->kids.begin + i >=
                    program_.arena.expr_children.size()) {
                    break;
                }
                hint_expr(program_.arena.expr_children[expr->kids.begin + i],
                          depth + 1);
            }
            break;
        case ExprKind::Member:
            hint_expr(expr->expr_a, depth + 1);
            break;
        case ExprKind::Index:
            hint_expr(expr->expr_a, depth + 1);
            hint_expr(expr->expr_b, depth + 1);
            break;
        default:
            break;
    }
}

void ArrayHintApplier::hint_stmt(ast::StmtId id, std::uint32_t method_ret_type,
                                 int depth) {
    if (id == 0 || depth > 256) return;
    const ast::Stmt* stmt = ast::stmt_at(program_, id);
    if (stmt == nullptr) return;
    const auto child_expr = [&](std::uint32_t index) -> ast::ExprId {
        if (stmt->kids.begin + index >=
            program_.arena.expr_children.size()) {
            return 0;
        }
        return program_.arena.expr_children[stmt->kids.begin + index];
    };
    switch (stmt->kind) {
        case StmtKind::Block:
            for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                hint_stmt(program_.arena.stmt_children[stmt->kids.begin + i],
                          method_ret_type, depth + 1);
            }
            break;
        case StmtKind::Assign: {
            bool target_array = false;
            bool target_binary = false;
            lvalue_hint(stmt->expr_a, target_array, target_binary);
            mark_direct(stmt->expr_b, target_array, target_binary);
            hint_expr(stmt->expr_a, depth + 1);
            hint_expr(stmt->expr_b, depth + 1);
            break;
        }
        case StmtKind::AssignChain: {
            bool target_array = false;
            bool target_binary = false;
            if (stmt->kids.count != 0) {
                lvalue_hint(child_expr(0), target_array, target_binary);
            }
            mark_direct(stmt->expr_a, target_array, target_binary);
            hint_expr(stmt->expr_a, depth + 1);
            for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                hint_expr(child_expr(i), depth + 1);
            }
            break;
        }
        case StmtKind::Return: {
            const bool binary_return =
                (method_ret_type & ~kArrayFlag) == kBinaryType;
            // 批 101c：`通用型` 方法返回数值字面量 `{1,2}` 时，ECL 1.2.5.7
            // 生成字节集字面量（OBJ 仅 `mov eax,econst`），不是整数数组；
            // 返回类型未知，按 ECL 默认取字节集。
            const bool all_return =
                (method_ret_type & ~kArrayFlag) == kAllType;
            mark_direct(stmt->expr_a, false, binary_return || all_return);
            hint_expr(stmt->expr_a, depth + 1);
            break;
        }
        case StmtKind::CallStmt: {
            const ast::Ref* ref = ast::ref_at(program_, stmt->ref);
            if (ref != nullptr) {
                hint_call(*ref, stmt->expr_a, stmt->kids, depth + 1);
            }
            hint_expr(stmt->expr_a, depth + 1);
            for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                hint_expr(child_expr(i), depth + 1);
            }
            break;
        }
        case StmtKind::If:
        case StmtKind::IfTrue:
            for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                hint_expr(child_expr(i), depth + 1);
            }
            for (std::uint32_t i = 0; i < stmt->kids2.count; ++i) {
                hint_stmt(program_.arena.stmt_children[stmt->kids2.begin + i],
                          method_ret_type, depth + 1);
            }
            for (std::uint32_t i = 0; i < stmt->kids3.count; ++i) {
                hint_stmt(program_.arena.stmt_children[stmt->kids3.begin + i],
                          method_ret_type, depth + 1);
            }
            break;
        case StmtKind::Judge: {
            for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                hint_expr(child_expr(i), depth + 1);
            }
            for (std::uint32_t i = 0; i < stmt->kids3.count; ++i) {
                hint_stmt(program_.arena.stmt_children[stmt->kids3.begin + i],
                          method_ret_type, depth + 1);
            }
            for (std::uint32_t i = 0; i < stmt->kids2.count; ++i) {
                const std::uint32_t case_index = stmt->kids2.begin + i;
                if (case_index >= program_.arena.cases.size()) break;
                const ast::Case& item = program_.arena.cases[case_index];
                for (std::uint32_t k = 0; k < item.cond.count; ++k) {
                    hint_expr(program_.arena.expr_children[item.cond.begin + k],
                              depth + 1);
                }
                for (std::uint32_t k = 0; k < item.body.count; ++k) {
                    hint_stmt(program_.arena.stmt_children[item.body.begin + k],
                              method_ret_type, depth + 1);
                }
            }
            break;
        }
        case StmtKind::Loop:
            for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                hint_expr(child_expr(i), depth + 1);
            }
            for (std::uint32_t i = 0; i < stmt->kids2.count; ++i) {
                hint_stmt(program_.arena.stmt_children[stmt->kids2.begin + i],
                          method_ret_type, depth + 1);
            }
            for (std::uint32_t i = 0; i < stmt->kids3.count; ++i) {
                hint_expr(program_.arena.expr_children[stmt->kids3.begin + i],
                          depth + 1);
            }
            break;
        default:
            break;
    }
}

}  // namespace ecxx::text
