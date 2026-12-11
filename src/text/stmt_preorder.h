// ecxx — 语句先序（不含 Block 节点自身）
//
// e2t 严格 tagmap 的 `块头` 与 t2e 回填必须使用同一顺序：
//   - Block 节点不计数，只递归其 kids（方法根 Block 与嵌套 Block 都如此）；
//   - 其余语句先计数自身，再按字段递归：
//       If/IfTrue → kids2 → kids3；
//       Judge     → kids3 → 各 Case.body（kids2，含默认分支）；
//       Loop      → kids2。
// 依据 docs/reference/n4-t2e-remaining-evidence.md §2.4。
#pragma once

#include "ast/ast.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ecxx::text::detail {

inline std::uint32_t load_u32_le(std::span<const std::uint8_t> bytes,
                                 std::size_t at = 0) noexcept {
    if (at + 4 > bytes.size()) return 0;
    return static_cast<std::uint32_t>(bytes[at]) |
           (static_cast<std::uint32_t>(bytes[at + 1]) << 8) |
           (static_cast<std::uint32_t>(bytes[at + 2]) << 16) |
           (static_cast<std::uint32_t>(bytes[at + 3]) << 24);
}

inline void put_u32_le(std::uint8_t* out, std::uint32_t value) noexcept {
    out[0] = static_cast<std::uint8_t>(value & 0xFF);
    out[1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    out[2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    out[3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
}

// 逆序压栈，保证出栈顺序 = 语句顺序（栈顶先访问）。
inline void push_stmt_range_reverse(std::vector<ast::StmtId>& stack,
                                    const ast::Program& program,
                                    ast::Range range) {
    if (range.count == 0) return;
    for (std::uint32_t i = range.count; i > 0; --i) {
        const std::size_t index = range.begin + i - 1;
        if (index >= program.arena.stmt_children.size()) continue;
        stack.push_back(program.arena.stmt_children[index]);
    }
}

inline void collect_stmt_preorder(const ast::Program& program,
                                  ast::StmtId root,
                                  std::vector<ast::StmtId>& out) {
    std::vector<ast::StmtId> stack;
    if (root != 0) stack.push_back(root);
    while (!stack.empty()) {
        const ast::StmtId id = stack.back();
        stack.pop_back();
        const ast::Stmt* stmt = ast::stmt_at(program, id);
        if (stmt == nullptr) continue;
        if (stmt->kind == ast::StmtKind::Block) {
            push_stmt_range_reverse(stack, program, stmt->kids);
            continue;
        }
        out.push_back(id);
        switch (stmt->kind) {
            case ast::StmtKind::If:
            case ast::StmtKind::IfTrue:
                push_stmt_range_reverse(stack, program, stmt->kids3);
                push_stmt_range_reverse(stack, program, stmt->kids2);
                break;
            case ast::StmtKind::Judge:
                for (std::uint32_t i = stmt->kids2.count; i > 0; --i) {
                    const std::size_t index = stmt->kids2.begin + i - 1;
                    if (index >= program.arena.cases.size()) continue;
                    push_stmt_range_reverse(stack, program,
                                            program.arena.cases[index].body);
                }
                push_stmt_range_reverse(stack, program, stmt->kids3);
                break;
            case ast::StmtKind::Loop:
                push_stmt_range_reverse(stack, program, stmt->kids2);
                break;
            default:
                break;
        }
    }
}

}  // namespace ecxx::text::detail
