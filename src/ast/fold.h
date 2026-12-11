// ecxx — 常量数值折叠（bind 与 codegen 共用）
//
// 口径：数值字面量、`#常量`、一元负号、`＋ － × ÷ ＼` 常量表达式。
// 常量声明解析由调用方提供（bind 走 Tables 索引，codegen 走线性查找），
// 折叠规则只此一份，避免后续扩展（如 `＾`、比较）时两边漂移。
#pragma once

#include "ast/ast.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>

namespace ecxx::ast {

// 数值常量声明（Int/Double/Bool）；文本/日期/资源等不折叠。
inline std::optional<double> fold_const_decl_number(const ConstDecl& decl) {
    switch (decl.kind) {
        case LitKind::Bool:
            return decl.value != 0 ? 1.0 : 0.0;
        case LitKind::Int:
            return static_cast<double>(static_cast<std::int64_t>(decl.value));
        case LitKind::Double: {
            double value = 0.0;
            std::memcpy(&value, &decl.value, sizeof(value));
            return value;
        }
        default:
            return std::nullopt;
    }
}

// 运算符 TAG：`expr.u16a` 优先，否则取 Ref.tag（与 codegen op_of 同口径）。
inline std::uint16_t expr_operator_tag(const Program& program,
                                       const Expr& expr) {
    if (expr.u16a != 0) return expr.u16a;
    const Ref* ref = ref_at(program, expr.ref);
    return ref == nullptr ? 0 : static_cast<std::uint16_t>(ref->tag);
}

inline constexpr std::uint16_t kFoldOpMul = 15;
inline constexpr std::uint16_t kFoldOpDiv = 16;
inline constexpr std::uint16_t kFoldOpIntDiv = 17;  // `＼`：向零截断
inline constexpr std::uint16_t kFoldOpAdd = 19;
inline constexpr std::uint16_t kFoldOpSub = 20;
inline constexpr std::uint16_t kFoldOpNeg = 21;

// resolve_const(tag) 返回 TAG 对应的常量声明，缺失返回 nullptr。
// 折叠失败返回 nullopt；深度上限 64 与迁移前的两份实现一致。
template <typename ResolveConst>
std::optional<double> fold_const_number(const Program& program, ExprId id,
                                        const ResolveConst& resolve_const,
                                        std::uint32_t depth = 0) {
    if (id == 0 || depth > 64) return std::nullopt;
    const Expr* expr = expr_at(program, id);
    if (expr == nullptr) return std::nullopt;

    switch (expr->kind) {
        case ExprKind::Literal: {
            switch (static_cast<LitKind>(expr->lit_kind)) {
                case LitKind::Bool:
                    return expr->value != 0 ? 1.0 : 0.0;
                case LitKind::Int:
                    return static_cast<double>(
                        static_cast<std::int64_t>(expr->value));
                case LitKind::Double: {
                    double value = 0.0;
                    std::memcpy(&value, &expr->value, sizeof(value));
                    return value;
                }
                case LitKind::Const: {
                    const Ref* ref = ref_at(program, expr->ref);
                    if (ref == nullptr) return std::nullopt;
                    const ConstDecl* decl = resolve_const(ref->tag);
                    return decl == nullptr ? std::nullopt
                                           : fold_const_decl_number(*decl);
                }
                default:
                    return std::nullopt;
            }
        }
        case ExprKind::RefExpr: {
            const Ref* ref = ref_at(program, expr->ref);
            if (ref == nullptr || ref->kind != RefKind::Constant) {
                return std::nullopt;
            }
            const ConstDecl* decl = resolve_const(ref->tag);
            return decl == nullptr ? std::nullopt
                                   : fold_const_decl_number(*decl);
        }
        case ExprKind::Unary: {
            if (expr_operator_tag(program, *expr) != kFoldOpNeg) {
                return std::nullopt;
            }
            if (expr->kids.count != 1 ||
                expr->kids.begin + expr->kids.count >
                    program.arena.expr_children.size()) {
                return std::nullopt;
            }
            const auto operand = fold_const_number(
                program, program.arena.expr_children[expr->kids.begin],
                resolve_const, depth + 1);
            if (!operand.has_value()) return std::nullopt;
            return -*operand;
        }
        case ExprKind::Binary: {
            if (expr->kids.count != 2 ||
                expr->kids.begin + expr->kids.count >
                    program.arena.expr_children.size()) {
                return std::nullopt;
            }
            const auto left = fold_const_number(
                program, program.arena.expr_children[expr->kids.begin],
                resolve_const, depth + 1);
            const auto right = fold_const_number(
                program,
                program.arena.expr_children[expr->kids.begin + 1],
                resolve_const, depth + 1);
            if (!left.has_value() || !right.has_value()) return std::nullopt;
            switch (expr_operator_tag(program, *expr)) {
                case kFoldOpAdd:
                    return *left + *right;
                case kFoldOpSub:
                    return *left - *right;
                case kFoldOpMul:
                    return *left * *right;
                case kFoldOpDiv:
                    if (*right == 0.0) return std::nullopt;
                    return *left / *right;
                case kFoldOpIntDiv:
                    if (*right == 0.0) return std::nullopt;
                    return std::trunc(*left / *right);
                default:
                    return std::nullopt;
            }
        }
        default:
            return std::nullopt;
    }
}

}  // namespace ecxx::ast
