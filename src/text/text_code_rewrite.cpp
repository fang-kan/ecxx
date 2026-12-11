// ecxx — t2e `--text-code` 实现（见 text_code_rewrite.h）。
#include "text/text_code_rewrite.h"

#include "ast/ast.h"
#include "common/encoding.h"
#include "common/file_io.h"
#include "common/text_util.h"

#include <cstring>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ecxx::text {
namespace {

static bool g_text_code_all = false;

using ast::CallKind;
using ast::ExprId;
using ast::ExprKind;
using ast::IndexKind;
using ast::StmtId;
using ast::StmtKind;

// 源码行缓存：stmt.loc.file_id → 工程相对路径，按行读取 UTF-8。
// 与 bind_rewrite.cpp 的 SourceLineCache 同型（仅取叶子语句单行）。
class SourceLineCache {
public:
    SourceLineCache(const ast::Program& program, std::string_view project_dir)
        : program_(program), project_dir_(project_dir) {}

    std::string line(const ast::SourceLoc& loc) {
        if (loc.file_id == 0 || loc.line == 0) return {};
        auto found = cache_.find(loc.file_id);
        if (found == cache_.end()) {
            found = cache_.emplace(loc.file_id, load(loc.file_id)).first;
        }
        const std::vector<std::string>& lines = found->second;
        if (loc.line > lines.size()) return {};
        return common::trim_ascii_copy(lines[loc.line - 1],
                                       common::TrimAscii::kSpaceTabCr);
    }

private:
    std::vector<std::string> load(std::uint32_t file_id) {
        std::vector<std::string> lines;
        const std::string relative =
            std::string(ast::string_at(program_, file_id));
        if (relative.empty()) return lines;
        auto bytes = common::read_all(common::path_join(project_dir_, relative));
        if (!bytes.ok()) return lines;
        const std::vector<std::uint8_t>& data = bytes.value();
        std::size_t position = 0;
        if (data.size() >= 3 && data[0] == 0xEF && data[1] == 0xBB &&
            data[2] == 0xBF) {
            position = 3;
        }
        std::string current;
        for (; position < data.size(); ++position) {
            const std::uint8_t byte = data[position];
            if (byte == '\n') {
                lines.push_back(std::move(current));
                current.clear();
            } else if (byte == '\r') {
                if (position + 1 < data.size() && data[position + 1] == '\n') {
                    ++position;
                }
                lines.push_back(std::move(current));
                current.clear();
            } else {
                current.push_back(static_cast<char>(byte));
            }
        }
        if (!current.empty()) lines.push_back(std::move(current));
        return lines;
    }

    const ast::Program& program_;
    std::string project_dir_;
    std::unordered_map<std::uint32_t, std::vector<std::string>> cache_;
};

void write_u32(std::vector<std::uint8_t>& bytes, std::size_t offset,
               std::uint32_t value) {
    bytes[offset] = static_cast<std::uint8_t>(value & 0xFFu);
    bytes[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
    bytes[offset + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFFu);
    bytes[offset + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFFu);
}

// 构造 flags=0x40 文本代码行原字节（GBK + NUL + 零域 + 36 01）。布局与
// parse_txt_stmt.cpp::add_raw_stmt、bind_rewrite.cpp::replace_with_text 一致。
std::vector<std::uint8_t> build_text_code_bytes(std::string_view text) {
    std::string payload;
    auto gbk = common::utf8_to_gbk(text);
    if (gbk.ok()) {
        payload = gbk.take();
    } else {
        payload.assign(text);
    }
    std::vector<std::uint8_t> bytes(20 + payload.size());
    std::size_t at = 0;
    bytes[at++] = 0x6A;
    write_u32(bytes, at, 0);
    at += 4;
    bytes[at++] = 0xFF;
    bytes[at++] = 0xFF;
    bytes[at++] = 0x40;
    bytes[at++] = 0x00;
    write_u32(bytes, at, static_cast<std::uint32_t>(payload.size() + 1));
    at += 4;
    std::memcpy(bytes.data() + at, payload.data(), payload.size());
    at += payload.size();
    bytes[at++] = 0;
    write_u32(bytes, at, 0);
    at += 4;
    bytes[at++] = 0x36;
    bytes[at++] = 0x01;
    return bytes;
}

void apply_text_code(ast::Program& program, ast::Stmt& stmt,
                     std::string_view line) {
    ast::AstBuilder builder(program.arena);
    const std::vector<std::uint8_t> bytes = build_text_code_bytes(line);
    stmt.kind = StmtKind::TextCode;
    stmt.u8a = 0;
    stmt.u16a = 0;
    stmt.u16b = 0;
    stmt.kids = builder.add_blob(
        std::span<const std::uint8_t>(bytes.data(), bytes.size()));
    stmt.kids2 = {};
    stmt.kids3 = {};
    stmt.blob = {};
    stmt.ref = 0;
    stmt.expr_a = 0;
    stmt.expr_b = 0;
    stmt.stmt_a = 0;
    stmt.stmt_b = 0;
    stmt.extra = 0;
    stmt.text = builder.intern(line);
}

// 简单接收者：裸变量，或由简单接收者逐层 `.成员` 得到的成员链。
// 下标元素（`arr[i]`）与调用结果（`f()`）都算复杂接收者。
bool is_simple_receiver(const ast::Program& program, ExprId id) {
    const ast::Expr* expr = ast::expr_at(program, id);
    for (int depth = 0; expr != nullptr && depth < 64; ++depth) {
        if (expr->kind == ExprKind::RefExpr) return true;
        if (expr->kind == ExprKind::Member) {
            expr = ast::expr_at(program, expr->expr_a);
            continue;
        }
        return false;
    }
    return false;
}

std::uint8_t expr_call_kind(const ast::Program& program,
                            std::uint32_t extra) {
    const ast::NodeExtra* node = ast::extra_at(program, extra);
    return node != nullptr ? node->call_kind : 0;
}

struct Reason {
    std::size_t chain_index = 0;
    std::size_t complex_receiver = 0;
    std::size_t operator_chain = 0;
    bool any() const {
        return chain_index != 0 || complex_receiver != 0 ||
               operator_chain != 0;
    }
};

// 同一运算符的折叠链：Binary 的子节点里还有同 op 的 Binary。
bool has_flattenable_operator_chain(const ast::Program& program, ExprId id,
                                    int depth) {
    if (id == 0 || depth > 256) return false;
    const ast::Expr* expr = ast::expr_at(program, id);
    if (expr == nullptr) return false;
    switch (expr->kind) {
        case ExprKind::Binary:
        case ExprKind::Unary:
            for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
                const std::size_t position = expr->kids.begin + i;
                if (position >= program.arena.expr_children.size()) break;
                const ast::Expr* child =
                    ast::expr_at(program, program.arena.expr_children[position]);
                if (child != nullptr && child->kind == expr->kind &&
                    child->u16a == expr->u16a) {
                    return true;
                }
                if (has_flattenable_operator_chain(
                        program, program.arena.expr_children[position],
                        depth + 1)) {
                    return true;
                }
            }
            return false;
        case ExprKind::Array:
        case ExprKind::CallExpr:
        case ExprKind::Member:
        case ExprKind::Index:
            for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
                const std::size_t position = expr->kids.begin + i;
                if (position >= program.arena.expr_children.size()) break;
                if (has_flattenable_operator_chain(
                        program, program.arena.expr_children[position],
                        depth + 1)) {
                    return true;
                }
            }
            if (expr->expr_a != 0 &&
                has_flattenable_operator_chain(program, expr->expr_a,
                                               depth + 1)) {
                return true;
            }
            if (expr->expr_b != 0 &&
                has_flattenable_operator_chain(program, expr->expr_b,
                                               depth + 1)) {
                return true;
            }
            return false;
        default:
            return false;
    }
}

bool expr_needs_text_code(const ast::Program& program, ExprId id,
                          Reason& reason, int depth) {
    if (id == 0 || depth > 256) return false;
    const ast::Expr* expr = ast::expr_at(program, id);
    if (expr == nullptr) return false;
    bool hit = false;
    switch (expr->kind) {
        case ExprKind::Index: {
            // 下标表达式是调用：emit 产生 `3A 21 ...`，回编可能误判成
            // `X.M(...)` 成员调用（数组基解析依赖声明维数）。
            if (expr->u8a == static_cast<std::uint8_t>(IndexKind::Call)) {
                reason.chain_index = 1;
                hit = true;
            } else if (expr->expr_b != 0) {
                const ast::Expr* index = ast::expr_at(program, expr->expr_b);
                if (index != nullptr && index->kind == ExprKind::CallExpr) {
                    reason.chain_index = 1;
                    hit = true;
                }
            }
            if (expr_needs_text_code(program, expr->expr_a, reason,
                                     depth + 1)) {
                hit = true;
            }
            if (expr_needs_text_code(program, expr->expr_b, reason,
                                     depth + 1)) {
                hit = true;
            }
            break;
        }
        case ExprKind::CallExpr: {
            const CallKind kind = static_cast<CallKind>(
                expr_call_kind(program, expr->extra));
            if (kind == CallKind::ReceiverExpr ||
                kind == CallKind::ChainMember ||
                kind == CallKind::ChainIndex) {
                if (expr->expr_a != 0 &&
                    !is_simple_receiver(program, expr->expr_a)) {
                    reason.complex_receiver = 1;
                    hit = true;
                }
            }
            if (expr->expr_a != 0 &&
                expr_needs_text_code(program, expr->expr_a, reason,
                                     depth + 1)) {
                hit = true;
            }
            for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
                const std::size_t position = expr->kids.begin + i;
                if (position >= program.arena.expr_children.size()) break;
                if (expr_needs_text_code(program,
                                         program.arena.expr_children[position],
                                         reason, depth + 1)) {
                    hit = true;
                }
            }
            break;
        }
        case ExprKind::Binary:
        case ExprKind::Unary:
        case ExprKind::Array: {
            for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
                const std::size_t position = expr->kids.begin + i;
                if (position >= program.arena.expr_children.size()) break;
                if (expr_needs_text_code(program,
                                         program.arena.expr_children[position],
                                         reason, depth + 1)) {
                    hit = true;
                }
            }
            break;
        }
        case ExprKind::Member:
            if (expr_needs_text_code(program, expr->expr_a, reason,
                                     depth + 1)) {
                hit = true;
            }
            break;
        default:
            break;
    }
    if (!hit && has_flattenable_operator_chain(program, id, depth)) {
        reason.operator_chain = 1;
        hit = true;
    }
    return hit;
}

bool stmt_needs_text_code(const ast::Program& program, const ast::Stmt& stmt,
                          Reason& reason) {
    switch (stmt.kind) {
        case StmtKind::Assign:
            return expr_needs_text_code(program, stmt.expr_a, reason, 0) ||
                   expr_needs_text_code(program, stmt.expr_b, reason, 0);
        case StmtKind::AssignChain:
            if (expr_needs_text_code(program, stmt.expr_a, reason, 0)) {
                return true;
            }
            break;
        case StmtKind::Return:
            if (expr_needs_text_code(program, stmt.expr_a, reason, 0)) {
                return true;
            }
            break;
        case StmtKind::CallStmt: {
            const CallKind kind = static_cast<CallKind>(
                expr_call_kind(program, stmt.extra));
            if ((kind == CallKind::ReceiverStmt ||
                 kind == CallKind::ReceiverExpr) &&
                stmt.expr_a != 0 &&
                !is_simple_receiver(program, stmt.expr_a)) {
                reason.complex_receiver = 1;
                return true;
            }
            if (expr_needs_text_code(program, stmt.expr_a, reason, 0)) {
                return true;
            }
            break;
        }
        case StmtKind::Break:
        case StmtKind::Continue:
            break;
        default:
            return false;
    }
    for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
        const std::size_t position = stmt.kids.begin + i;
        if (position >= program.arena.expr_children.size()) break;
        if (expr_needs_text_code(program, program.arena.expr_children[position],
                                 reason, 0)) {
            return true;
        }
    }
    return false;
}

bool is_container(StmtKind kind) {
    return kind == StmtKind::Block || kind == StmtKind::If ||
           kind == StmtKind::IfTrue || kind == StmtKind::Judge ||
           kind == StmtKind::Loop;
}

void visit_stmt_list(ast::Program& program, SourceLineCache& sources,
                     ast::Range range, TextCodeRewriteStats& stats);

void visit_stmt(ast::Program& program, SourceLineCache& sources, StmtId id,
                TextCodeRewriteStats& stats) {
    ast::Stmt* stmt = ast::stmt_at(program, id);
    if (stmt == nullptr) return;
    if (is_container(stmt->kind)) {
        switch (stmt->kind) {
            case StmtKind::Block:
                visit_stmt_list(program, sources, stmt->kids, stats);
                break;
            case StmtKind::If:
            case StmtKind::IfTrue:
                visit_stmt_list(program, sources, stmt->kids2, stats);
                visit_stmt_list(program, sources, stmt->kids3, stats);
                break;
            case StmtKind::Loop:
                visit_stmt_list(program, sources, stmt->kids2, stats);
                break;
            case StmtKind::Judge:
                visit_stmt_list(program, sources, stmt->kids3, stats);
                for (std::uint32_t i = 0; i < stmt->kids2.count; ++i) {
                    const std::size_t position = stmt->kids2.begin + i;
                    if (position >= program.arena.cases.size()) break;
                    visit_stmt_list(program, sources,
                                    program.arena.cases[position].body, stats);
                }
                break;
            default:
                break;
        }
        return;
    }
    if (stmt->kind == StmtKind::Empty || stmt->kind == StmtKind::Comment ||
        stmt->kind == StmtKind::TextCode || stmt->kind == StmtKind::RawStmt) {
        return;
    }
    Reason reason;
    if (!g_text_code_all && !stmt_needs_text_code(program, *stmt, reason)) return;
    const std::string line = sources.line(stmt->loc);
    if (line.empty()) {
        ++stats.missing_source;
        return;
    }
    apply_text_code(program, *stmt, line);
    ++stats.statements;
    stats.chain_index += reason.chain_index;
    stats.complex_receiver += reason.complex_receiver;
    stats.operator_chain += reason.operator_chain;
}

void visit_stmt_list(ast::Program& program, SourceLineCache& sources,
                     ast::Range range, TextCodeRewriteStats& stats) {
    if (range.begin > program.arena.stmt_children.size()) return;
    if (range.count > program.arena.stmt_children.size() - range.begin) {
        return;
    }
    for (std::uint32_t i = 0; i < range.count; ++i) {
        visit_stmt(program, sources, program.arena.stmt_children[range.begin + i],
                   stats);
    }
}

}  // namespace

TextCodeRewriteStats rewrite_context_dependent_statements(
    ast::Program& program, std::string_view project_dir,
    std::span<const std::uint16_t> method_modules, bool all) {
    TextCodeRewriteStats stats;
    g_text_code_all = all;
    SourceLineCache sources(program, project_dir);
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        if (i < method_modules.size() && method_modules[i] != 0) continue;
        ast::Method& method = program.methods[i];
        if (method.body == 0) continue;
        visit_stmt(program, sources, method.body, stats);
    }
    return stats;
}

}  // namespace ecxx::text
