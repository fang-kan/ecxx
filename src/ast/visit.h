// ecxx — AST 递归访问器
//
// 唯一职责：按节点 kind 解释 Stmt 的 kids/kids2/kids3 与 Expr 的 kids，
// 把“区间指向哪种平铺数组”的知识集中在这里。bind 与自测共用同一份
// 解释，禁止再写第二份 kind 分派。
//
// 关键约定（见 ast.h 字段复用约定）：
//   - Block.kids / If.kids2、kids3 / Judge.kids3 / Loop.kids2 → stmt_children
//   - Empty/Comment/CallStmt/AssignChain/Return/Break/Continue.kids
//     If.kids / Judge.kids / Loop.kids、kids3 / 表达式 kids → expr_children
//   - Judge.kids2 → cases（Case.cond 是表达式区间，Case.body 是语句区间）
//   - RawStmt/TextCode/RawExpr/Literal 的 kids 指向 arena.blobs，必须跳过
//
// 访问顺序：enter_stmt → 子语句/子表达式（按 ast.h 语义顺序）→ leave_stmt；
// 表达式同理。该顺序与迁移前的 bind/test 手写 walker 一致。
#pragma once

#include "ast/ast.h"

#include <cstdint>
#include <vector>

namespace ecxx::ast {

// Range 字段指向的 arena 平铺数组。
enum class ChildList : std::uint8_t {
    Stmt,  // arena.stmt_children
    Expr,  // arena.expr_children
    Case,  // arena.cases
    Blob,  // arena.blobs（原始字节，不按节点解释）
};

// 按 kind 遍历 Stmt/Expr 的 Range 子区间。顺序即递归访问顺序。
// 只处理 Range 字段；expr_a/expr_b/stmt_a/stmt_b 等标量 id 见下面的
// for_each_*_expr_child / for_each_expr_operand。
// 传入非 const 节点时回调收到 Range&（可搬迁/重写）；const 节点收到
// const Range&。
template <typename StmtT, typename Fn>
void for_each_stmt_child_list(StmtT& stmt, Fn&& fn) {
    switch (stmt.kind) {
        case StmtKind::Block:
            fn(stmt.kids, ChildList::Stmt);
            break;
        case StmtKind::RawStmt:
        case StmtKind::TextCode:
            fn(stmt.kids, ChildList::Blob);
            break;
        case StmtKind::Empty:
        case StmtKind::Comment:
        case StmtKind::CallStmt:
        case StmtKind::AssignChain:
        case StmtKind::Return:
        case StmtKind::Break:
        case StmtKind::Continue:
            fn(stmt.kids, ChildList::Expr);
            break;
        case StmtKind::Assign:
            break;
        case StmtKind::If:
        case StmtKind::IfTrue:
            fn(stmt.kids, ChildList::Expr);   // 条件参数
            fn(stmt.kids2, ChildList::Stmt);  // then
            fn(stmt.kids3, ChildList::Stmt);  // else
            break;
        case StmtKind::Judge:
            fn(stmt.kids, ChildList::Expr);   // 首分支条件
            fn(stmt.kids3, ChildList::Stmt);  // 首分支语句
            fn(stmt.kids2, ChildList::Case);  // 后续 Case 列表
            break;
        case StmtKind::Loop:
            fn(stmt.kids, ChildList::Expr);   // 头参数
            fn(stmt.kids2, ChildList::Stmt);  // 循环体
            fn(stmt.kids3, ChildList::Expr);  // 尾参数
            break;
    }
}

template <typename ExprT, typename Fn>
void for_each_expr_child_list(ExprT& expr, Fn&& fn) {
    switch (expr.kind) {
        case ExprKind::Literal:
        case ExprKind::RawExpr:
            fn(expr.kids, ChildList::Blob);  // 原始字节
            break;
        case ExprKind::RefExpr:
        case ExprKind::Member:
        case ExprKind::Index:
            break;  // 无 Range 子区间
        case ExprKind::CallExpr:
        case ExprKind::Binary:
        case ExprKind::Unary:
        case ExprKind::Array:
            fn(expr.kids, ChildList::Expr);
            break;
    }
}

// Range 子区间展开后的节点类别。回调收到 (ChildNodeKind, id)。
enum class ChildNodeKind : std::uint8_t {
    Stmt,  // arena.stmt_children
    Expr,  // arena.expr_children
};

// 按 for_each_stmt_child_list 的顺序展开 Stmt 的 Range 子节点：
//   Stmt → arena.stmt_children 区间逐项；
//   Expr → arena.expr_children 区间逐项；
//   Case → 每个 Case 先全部 cond 表达式、再全部 body 语句；
//   Blob → 跳过（原始字节不按节点解释）。
// 下标越界的项跳过。不做深度限制、不处理 expr_a/expr_b/stmt_a/stmt_b 等
// 标量 id——这两件事由调用方保留自己的 depth 上限与标量递归完成。
template <typename Fn>
void for_each_stmt_child_node(const Program& program, const Stmt& stmt,
                              Fn&& fn) {
    for_each_stmt_child_list(
        stmt, [&](const Range& range, ChildList list) {
            switch (list) {
                case ChildList::Stmt:
                    for (std::uint32_t i = 0; i < range.count; ++i) {
                        const std::size_t index = range.begin + i;
                        if (index < program.arena.stmt_children.size()) {
                            fn(ChildNodeKind::Stmt,
                               program.arena.stmt_children[index]);
                        }
                    }
                    break;
                case ChildList::Expr:
                    for (std::uint32_t i = 0; i < range.count; ++i) {
                        const std::size_t index = range.begin + i;
                        if (index < program.arena.expr_children.size()) {
                            fn(ChildNodeKind::Expr,
                               program.arena.expr_children[index]);
                        }
                    }
                    break;
                case ChildList::Case:
                    for (std::uint32_t i = 0; i < range.count; ++i) {
                        const std::size_t index = range.begin + i;
                        if (index >= program.arena.cases.size()) continue;
                        const Case& item = program.arena.cases[index];
                        for (std::uint32_t j = 0; j < item.cond.count; ++j) {
                            const std::size_t cond = item.cond.begin + j;
                            if (cond < program.arena.expr_children.size()) {
                                fn(ChildNodeKind::Expr,
                                   program.arena.expr_children[cond]);
                            }
                        }
                        for (std::uint32_t j = 0; j < item.body.count; ++j) {
                            const std::size_t body = item.body.begin + j;
                            if (body < program.arena.stmt_children.size()) {
                                fn(ChildNodeKind::Stmt,
                                   program.arena.stmt_children[body]);
                            }
                        }
                    }
                    break;
                case ChildList::Blob:
                    break;
            }
        });
}

// Expr 的 Range 子表达式（只处理 ChildList::Expr；Blob/无区间跳过），
// 越界项跳过。回调收到 (ChildNodeKind::Expr, id)。
template <typename Fn>
void for_each_expr_child_node(const Program& program, const Expr& expr,
                              Fn&& fn) {
    for_each_expr_child_list(
        expr, [&](const Range& range, ChildList list) {
            if (list != ChildList::Expr) return;
            for (std::uint32_t i = 0; i < range.count; ++i) {
                const std::size_t index = range.begin + i;
                if (index < program.arena.expr_children.size()) {
                    fn(ChildNodeKind::Expr,
                       program.arena.expr_children[index]);
                }
            }
        });
}

// C19-6（B 复合 IsDebugVersion）：常量布尔表达式求值，返回 -1=无法证明、
// 0=假、1=真。调用方只对可证明的常量条件做死分支裁剪，-1 必须保守遍历
// 全部分支。debug_status 回调沿用既有 `是否为调试版` 判定：-1=不是该命令，
// 0=发布版常量假，1=调试版常量真。
//
// 只识别以下可证明形式（其余一律 -1）：
//   1. LitKind::Bool 字面量（真=0xFFFF，假=0；非 0 即真）；
//   2. 无接收者、无实参的直接调用（交给 debug_status 判定）；
//   3. 且/或：txt 的 Binary(u16a 45/46)；`.e/.ec` 也可能保留为
//      CallExpr(Core 45/46, 2 或 3+ kids)。短路/逻辑求值：已知假（且）或
//      已知真（或）立即返回，未知操作数继续看其余项；
//   4. 取反（Unary/Binary op 47，1 个 kid）：0↔1；
//   5. 选择（CallExpr, Core tag 201, 3 kids）：条件已知时只求被选中分支；
//      选中分支未知返回 -1（未选中分支不参与）。
template <typename DebugStatusFn>
int constant_bool_expr(const Program& program, ExprId id,
                       const DebugStatusFn& debug_status,
                       int depth = 0) {
    constexpr int kMaxConstantBoolDepth = 64;
    if (id == 0 || depth > kMaxConstantBoolDepth) return -1;
    const Expr* expr = expr_at(program, id);
    if (expr == nullptr) return -1;
    const auto kid = [&](std::uint32_t offset) -> ExprId {
        const std::size_t index = expr->kids.begin + offset;
        return index < program.arena.expr_children.size()
                   ? program.arena.expr_children[index]
                   : 0;
    };
    const auto core_tag = [&](const Expr& node) -> std::uint32_t {
        const Ref* ref = ref_at(program, node.ref);
        if (ref == nullptr || ref->kind != RefKind::Core) return 0;
        return ref->tag;
    };
    const auto eval_kids = [&](std::uint32_t count,
                               bool is_and) -> int {
        bool unknown = false;
        for (std::uint32_t i = 0; i < count; ++i) {
            const int value = constant_bool_expr(program, kid(i),
                                                 debug_status, depth + 1);
            if (value < 0) {
                unknown = true;
                continue;
            }
            if (is_and && value == 0) return 0;
            if (!is_and && value != 0) return 1;
        }
        if (unknown) return -1;
        return is_and ? 1 : 0;
    };

    switch (expr->kind) {
        case ExprKind::Literal:
            if (expr->lit_kind != static_cast<std::uint8_t>(LitKind::Bool)) {
                return -1;
            }
            return expr->value != 0 ? 1 : 0;
        case ExprKind::CallExpr: {
            if (expr->expr_a == 0 && expr->kids.empty()) {
                const int status = debug_status(expr->ref);
                return status < 0 ? -1 : (status != 0 ? 1 : 0);
            }
            if (expr->expr_a != 0) return -1;
            const std::uint32_t tag = core_tag(*expr);
            if (tag == 201) {  // 选择(cond, 真分支, 假分支)
                if (expr->kids.count != 3) return -1;
                const int cond = constant_bool_expr(program, kid(0),
                                                    debug_status, depth + 1);
                if (cond < 0) return -1;
                return constant_bool_expr(program, kid(cond != 0 ? 1 : 2),
                                          debug_status, depth + 1);
            }
            if (tag != 45 && tag != 46) return -1;
            if (expr->kids.count < 2) return -1;
            return eval_kids(expr->kids.count, tag == 45);
        }
        case ExprKind::Binary:
        case ExprKind::Unary: {
            const std::uint16_t op =
                expr->u16a != 0
                    ? expr->u16a
                    : static_cast<std::uint16_t>(core_tag(*expr));
            if (op == 47) {  // 取反
                if (expr->kids.count != 1) return -1;
                const int value = constant_bool_expr(program, kid(0),
                                                     debug_status, depth + 1);
                return value < 0 ? -1 : (value == 0 ? 1 : 0);
            }
            if (op != 45 && op != 46) return -1;
            if (expr->kids.count != 2) return -1;
            return eval_kids(2, op == 45);
        }
        default:
            return -1;
    }
}

// If/IfTrue 的 cond 参数恰好是一个表达式时，求它的常量布尔值；
// 多参数/空条件无法证明，返回 -1（保守遍历全部分支）。
template <typename DebugStatusFn>
int constant_bool_condition(const Program& program, Range cond,
                            const DebugStatusFn& debug_status) {
    if (cond.count != 1) return -1;
    if (cond.begin >= program.arena.expr_children.size()) return -1;
    return constant_bool_expr(program, program.arena.expr_children[cond.begin],
                              debug_status, 0);
}

// Stmt 的标量表达式子节点（receiver/lhs/rhs/返回值）。
template <typename StmtT, typename Fn>
void for_each_stmt_expr_child(const StmtT& stmt, Fn&& fn) {
    switch (stmt.kind) {
        case StmtKind::CallStmt:
            fn(stmt.expr_a);  // receiver（0 可空）
            break;
        case StmtKind::Assign:
            fn(stmt.expr_a);
            fn(stmt.expr_b);
            break;
        case StmtKind::AssignChain:
        case StmtKind::Return:
            fn(stmt.expr_a);
            break;
        default:
            break;
    }
}

// Expr 的标量表达式子节点（base/index/receiver）。
template <typename ExprT, typename Fn>
void for_each_expr_operand(const ExprT& expr, Fn&& fn) {
    switch (expr.kind) {
        case ExprKind::Member:
            fn(expr.expr_a);  // base
            break;
        case ExprKind::Index:
            fn(expr.expr_a);  // base
            fn(expr.expr_b);  // index / 调用
            break;
        case ExprKind::CallExpr:
            fn(expr.expr_a);  // receiver（0 可空）
            break;
        default:
            break;
    }
}

class RecursiveVisitor {
public:
    explicit RecursiveVisitor(const Program& program);
    virtual ~RecursiveVisitor();

    RecursiveVisitor(const RecursiveVisitor&) = delete;
    RecursiveVisitor& operator=(const RecursiveVisitor&) = delete;

    // 遍历入口。同一节点在一次遍历中最多访问一次（防止畸形 AST 的共享/
    // 环导致重复处理或死循环）；null/越界 id 直接忽略。
    void visit_stmt(StmtId id);
    void visit_expr(ExprId id);

    // 清空去重状态；同一 visitor 需要重新遍历（例如换了方法）时调用。
    // 实现为 O(1) 的代际递增，便于逐语句扫描时反复 reset。
    void reset();

protected:
    const Program& program() const noexcept { return program_; }

    // 回调：enter 在本节点子节点之前，leave 在之后。默认空实现。
    // 派生类可据此统计或重写；不要在这些回调里增删 arena 数组。
    virtual void enter_stmt(StmtId id, const Stmt& stmt);
    virtual void leave_stmt(StmtId id, const Stmt& stmt);
    virtual void enter_expr(ExprId id, const Expr& expr);
    virtual void leave_expr(ExprId id, const Expr& expr);

    // 在 enter_stmt/enter_expr 中调用可跳过本节点的子节点（用于“整棵子树
    // 命中即替换”之类的裁剪式重写）。只对当前这一次 enter 生效。
    void skip_children() noexcept { skip_children_ = true; }

private:
    void walk_stmt_range(Range range);
    void walk_expr_range(Range range);
    void walk_cases(Range range);

    const Program& program_;
    std::vector<std::uint32_t> stmt_seen_;
    std::vector<std::uint32_t> expr_seen_;
    std::uint32_t generation_ = 1;
    bool skip_children_ = false;
};

}  // namespace ecxx::ast
