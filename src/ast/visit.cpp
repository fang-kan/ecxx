#include "ast/visit.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace ecxx::ast {

RecursiveVisitor::RecursiveVisitor(const Program& program)
    : program_(program),
      stmt_seen_(program.arena.stmts.size() + 1, 0),
      expr_seen_(program.arena.exprs.size() + 1, 0) {}

RecursiveVisitor::~RecursiveVisitor() = default;

void RecursiveVisitor::reset() {
    ++generation_;
    if (generation_ == 0) {
        // 代际回绕：清空后重新从 1 开始。
        std::fill(stmt_seen_.begin(), stmt_seen_.end(), std::uint32_t{0});
        std::fill(expr_seen_.begin(), expr_seen_.end(), std::uint32_t{0});
        generation_ = 1;
    }
}

void RecursiveVisitor::enter_stmt(StmtId id, const Stmt& stmt) {
    (void)id;
    (void)stmt;
}

void RecursiveVisitor::leave_stmt(StmtId id, const Stmt& stmt) {
    (void)id;
    (void)stmt;
}

void RecursiveVisitor::enter_expr(ExprId id, const Expr& expr) {
    (void)id;
    (void)expr;
}

void RecursiveVisitor::leave_expr(ExprId id, const Expr& expr) {
    (void)id;
    (void)expr;
}

void RecursiveVisitor::visit_stmt(StmtId id) {
    if (id == 0 || id > program_.arena.stmts.size()) return;
    if (stmt_seen_[id] == generation_) return;
    stmt_seen_[id] = generation_;
    const Stmt& stmt = program_.arena.stmts[id - 1];
    enter_stmt(id, stmt);
    if (skip_children_) {
        skip_children_ = false;
        leave_stmt(id, stmt);
        return;
    }
    for_each_stmt_expr_child(stmt, [this](ExprId child) {
        visit_expr(child);
    });
    for_each_stmt_child_list(stmt, [this](Range range, ChildList list) {
        switch (list) {
            case ChildList::Stmt: walk_stmt_range(range); break;
            case ChildList::Expr: walk_expr_range(range); break;
            case ChildList::Case: walk_cases(range); break;
            case ChildList::Blob: break;  // 原始字节，不按节点解释
        }
    });
    leave_stmt(id, stmt);
}

void RecursiveVisitor::visit_expr(ExprId id) {
    if (id == 0 || id > program_.arena.exprs.size()) return;
    if (expr_seen_[id] == generation_) return;
    expr_seen_[id] = generation_;
    const Expr& expr = program_.arena.exprs[id - 1];
    enter_expr(id, expr);
    // R17-5b：与 visit_stmt 同语义——enter_expr 里 skip_children() 跳过本
    // 节点的全部子表达式（发布版删除命令的实参副作用也必须整棵丢弃）。
    if (skip_children_) {
        skip_children_ = false;
        leave_expr(id, expr);
        return;
    }
    for_each_expr_operand(expr, [this](ExprId child) {
        visit_expr(child);
    });
    for_each_expr_child_list(expr, [this](Range range, ChildList list) {
        if (list == ChildList::Expr) walk_expr_range(range);
    });
    leave_expr(id, expr);
}

void RecursiveVisitor::walk_stmt_range(Range range) {
    const auto& children = program_.arena.stmt_children;
    if (range.begin >= children.size()) return;
    const std::uint64_t end =
        static_cast<std::uint64_t>(range.begin) + range.count;
    const std::size_t stop = static_cast<std::size_t>(
        std::min<std::uint64_t>(end, children.size()));
    for (std::size_t i = range.begin; i < stop; ++i) {
        visit_stmt(children[i]);
    }
}

void RecursiveVisitor::walk_expr_range(Range range) {
    const auto& children = program_.arena.expr_children;
    if (range.begin >= children.size()) return;
    const std::uint64_t end =
        static_cast<std::uint64_t>(range.begin) + range.count;
    const std::size_t stop = static_cast<std::size_t>(
        std::min<std::uint64_t>(end, children.size()));
    for (std::size_t i = range.begin; i < stop; ++i) {
        visit_expr(children[i]);
    }
}

void RecursiveVisitor::walk_cases(Range range) {
    const auto& items = program_.arena.cases;
    if (range.begin >= items.size()) return;
    const std::uint64_t end =
        static_cast<std::uint64_t>(range.begin) + range.count;
    const std::size_t stop = static_cast<std::size_t>(
        std::min<std::uint64_t>(end, items.size()));
    for (std::size_t i = range.begin; i < stop; ++i) {
        const Case& item = items[i];
        walk_expr_range(item.cond);
        walk_stmt_range(item.body);
    }
}

}  // namespace ecxx::ast
