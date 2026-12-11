// ecxx — 单行文本代码（TextCode）解析（B101）。
//
// ECL 编译 `.e` 时把 flags=0x40 文本行当源码语句解析；ecxx 复用
// parse_txt 的语句解析器：在一个私有临时 Program 上解析一行，再把新增
// 节点整块移植到目标 Program arena（ID 偏移 + Range 平移），语义与
// module_import 的 clone_arena 同构。
#include "text/parse_txt_internal.h"
#include "text/parse_txt_line.h"

#include "ast/visit.h"

namespace ecxx::text {
namespace {

// 移植时各平铺数组在目标 arena 中已有的元素个数（0 基）。arena ID 是
// 下标 + 1，所以目标 ID = 源 ID + base。
struct TransplantBases {
    std::size_t stmts = 0;
    std::size_t exprs = 0;
    std::size_t refs = 0;
    std::size_t stmt_children = 0;
    std::size_t expr_children = 0;
    std::size_t extras = 0;
    std::size_t cases = 0;
    std::size_t blobs = 0;
    std::size_t dim_lens = 0;
    std::size_t seg0_extra = 0;
};

void shift_range(ast::Range& range, std::size_t base) {
    if (range.count != 0) {
        range.begin += static_cast<std::uint32_t>(base);
    }
}

std::uint32_t shift_id(std::uint32_t id, std::size_t base) {
    return id == 0 ? 0 : id + static_cast<std::uint32_t>(base);
}

ast::StringId map_string(const std::vector<ast::StringId>& map,
                         ast::StringId id) {
    if (id == 0) return 0;
    return id < map.size() ? map[id] : 0;
}

// 把临时 Program 的全部节点复制到 target，返回新根语句 ID（0=失败）。
ast::StmtId transplant_program(const ast::Program& source,
                               ast::Program& target,
                               ast::StmtId source_root,
                               const ast::SourceLoc& loc) {
    if (source_root == 0 || source_root > source.arena.stmts.size()) return 0;
    ast::AstArena& dst = target.arena;
    const ast::AstArena& src = source.arena;
    TransplantBases bases;
    bases.stmts = dst.stmts.size();
    bases.exprs = dst.exprs.size();
    bases.refs = dst.refs.size();
    bases.stmt_children = dst.stmt_children.size();
    bases.expr_children = dst.expr_children.size();
    bases.extras = dst.extras.size();
    bases.cases = dst.cases.size();
    bases.blobs = dst.blobs.size();
    bases.dim_lens = dst.dim_lens.size();
    bases.seg0_extra = dst.seg0_extra_offsets.size();

    // 字符串池：源 ID → 目标 ID。
    std::vector<ast::StringId> string_map(src.strings.size() + 1, 0);
    for (std::size_t i = 1; i <= src.strings.size(); ++i) {
        string_map[i] = dst.strings.intern(
            src.strings.view(static_cast<ast::StringId>(i)));
    }
    const auto fix_loc = [&](ast::SourceLoc& item) {
        if (item.file_id != 0) {
            // 临时解析器没有工程文件路径，正常为 0；保守映射。
            item.file_id = map_string(string_map, item.file_id);
        }
        if (loc.file_id != 0) item.file_id = loc.file_id;
        if (loc.line != 0) item.line = loc.line;
    };

    dst.stmt_children.reserve(dst.stmt_children.size() +
                              src.stmt_children.size());
    for (const ast::StmtId id : src.stmt_children) {
        dst.stmt_children.push_back(shift_id(id, bases.stmts));
    }
    dst.expr_children.reserve(dst.expr_children.size() +
                              src.expr_children.size());
    for (const ast::ExprId id : src.expr_children) {
        dst.expr_children.push_back(shift_id(id, bases.exprs));
    }
    dst.dim_lens.insert(dst.dim_lens.end(), src.dim_lens.begin(),
                        src.dim_lens.end());
    dst.seg0_extra_offsets.insert(dst.seg0_extra_offsets.end(),
                                  src.seg0_extra_offsets.begin(),
                                  src.seg0_extra_offsets.end());
    dst.blobs.insert(dst.blobs.end(), src.blobs.begin(), src.blobs.end());

    for (ast::Ref ref : src.refs) {
        ref.name = map_string(string_map, ref.name);
        dst.refs.push_back(ref);
    }
    for (const ast::SourceLoc& ref_loc : src.ref_locs) {
        ast::SourceLoc copy = ref_loc;
        fix_loc(copy);
        dst.ref_locs.push_back(copy);
    }
    // refs 可能比 ref_locs 长（手工 AST）；补齐源位置保持两表平行。
    while (dst.ref_locs.size() < dst.refs.size()) {
        ast::SourceLoc copy;
        fix_loc(copy);
        dst.ref_locs.push_back(copy);
    }

    for (ast::Expr expr : src.exprs) {
        expr.text = map_string(string_map, expr.text);
        expr.ref = shift_id(expr.ref, bases.refs);
        expr.expr_a = shift_id(expr.expr_a, bases.exprs);
        expr.expr_b = shift_id(expr.expr_b, bases.exprs);
        expr.extra = shift_id(expr.extra, bases.extras);
        ast::for_each_expr_child_list(
            expr, [&bases](ast::Range& range, ast::ChildList list) {
                switch (list) {
                    case ast::ChildList::Blob:
                        shift_range(range, bases.blobs);
                        break;
                    case ast::ChildList::Expr:
                        shift_range(range, bases.expr_children);
                        break;
                    case ast::ChildList::Stmt:
                    case ast::ChildList::Case:
                        break;
                }
            });
        fix_loc(expr.loc);
        dst.exprs.push_back(expr);
    }

    for (ast::Stmt stmt : src.stmts) {
        stmt.text = map_string(string_map, stmt.text);
        stmt.ref = shift_id(stmt.ref, bases.refs);
        stmt.expr_a = shift_id(stmt.expr_a, bases.exprs);
        stmt.expr_b = shift_id(stmt.expr_b, bases.exprs);
        stmt.stmt_a = shift_id(stmt.stmt_a, bases.stmts);
        stmt.stmt_b = shift_id(stmt.stmt_b, bases.stmts);
        stmt.extra = shift_id(stmt.extra, bases.extras);
        ast::for_each_stmt_child_list(
            stmt, [&bases](ast::Range& range, ast::ChildList list) {
                switch (list) {
                    case ast::ChildList::Stmt:
                        shift_range(range, bases.stmt_children);
                        break;
                    case ast::ChildList::Expr:
                        shift_range(range, bases.expr_children);
                        break;
                    case ast::ChildList::Case:
                        shift_range(range, bases.cases);
                        break;
                    case ast::ChildList::Blob:
                        shift_range(range, bases.blobs);
                        break;
                }
            });
        shift_range(stmt.blob, bases.blobs);
        fix_loc(stmt.loc);
        dst.stmts.push_back(stmt);
    }

    for (ast::NodeExtra extra : src.extras) {
        shift_range(extra.seg0_extra, bases.seg0_extra);
        shift_range(extra.header_raw, bases.blobs);
        shift_range(extra.note_raw, bases.blobs);
        dst.extras.push_back(extra);
    }
    for (ast::Case item : src.cases) {
        shift_range(item.cond, bases.expr_children);
        shift_range(item.body, bases.stmt_children);
        shift_range(item.note_raw, bases.blobs);
        shift_range(item.zeros_raw, bases.blobs);
        item.text = map_string(string_map, item.text);
        dst.cases.push_back(item);
    }
    return shift_id(source_root, bases.stmts);
}

}  // namespace

bool ProjectParser::parse_text_line(std::string_view line, ast::StmtId& out) {
    out = 0;
    SourceFile file;
    file.relative = std::string();
    file.lines.push_back(std::string(line));
    file.line_offsets.push_back(0);
    file.file_id = 0;
    current_module_ = 0;
    active_method_ = 0;
    current_assembly_ = kNone;
    begin_line(file, 0);
    const ast::StmtId parsed = parse_statement(file, 0);
    const ast::Stmt* stmt = ast::stmt_at(result_.program, parsed);
    if (stmt == nullptr) return false;
    if (stmt->kind == StmtKind::RawStmt || stmt->kind == StmtKind::TextCode) {
        return false;
    }
    out = parsed;
    return true;
}

TextCodeLineResult parse_text_code_line(ast::Program& target,
                                        std::string_view line,
                                        const ast::SourceLoc& loc) {
    ProjectParser parser(std::string(), ParseTxtOptions{});
    ast::StmtId scratch = 0;
    if (!parser.parse_text_line(line, scratch)) return {};
    TextCodeLineResult result;
    result.stmt = transplant_program(parser.result_program(), target, scratch,
                                     loc);
    result.parsed = result.stmt != 0;
    return result;
}

}  // namespace ecxx::text
