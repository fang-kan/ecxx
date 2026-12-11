#include "ast/ast.h"

#include "common/hex.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iomanip>
#include <iterator>
#include <optional>
#include <ostream>
#include <sstream>
#include <string>
#include <vector>

namespace ecxx::ast {
namespace {

constexpr const char* kStmtKindNames[] = {
    "Block", "Empty", "Comment", "CallStmt", "Assign", "AssignChain",
    "Return", "Break", "Continue", "If", "IfTrue", "Judge", "Loop", "RawStmt",
    "TextCode",
};

constexpr const char* kExprKindNames[] = {
    "Literal", "RefExpr", "Member", "Index", "CallExpr",
    "Binary", "Unary", "Array", "RawExpr",
};

constexpr const char* kLitKindNames[] = {
    "Empty", "Bool", "Int", "Double", "Date", "Text",
    "Const", "LibConst", "TypeEnum", "SubPtr", "ByteSet",
};

constexpr const char* kCallKindNames[] = {
    "none", "stmt", "expr", "receiver_stmt", "receiver_expr",
    "chain_member", "chain_index",
};

constexpr const char* kMemberStyleNames[] = {"normal", "flat", "dot"};

constexpr const char* kRefKindNames[] = {
    "Variable", "Method", "Type", "Constant", "Window", "Member",
    "Module", "Lib", "Dll", "Core", "LibConst", "TypeEnum", "SubPtr",
};

constexpr const char* kSegNames[5] = {"seg0", "seg1", "seg2", "seg3", "seg4"};

bool kind_in_range(std::uint8_t value, std::size_t count) {
    return value < count;
}

double bits_double(std::uint64_t bits) {
    double value = 0.0;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

std::string number_text(double value) {
    std::ostringstream stream;
    stream << std::setprecision(17) << value;
    return stream.str();
}

std::string hex_u32(std::uint32_t value) {
    return common::format_hex_u32(value, 8, "0x");
}

std::string hex_bytes(std::span<const std::uint8_t> bytes, std::size_t limit) {
    return common::format_hex_bytes(bytes, limit);
}

std::string quoted(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (const char ch : text) {
        const auto byte = static_cast<unsigned char>(ch);
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (byte < 0x20) {
                    static constexpr char kHex[] = "0123456789ABCDEF";
                    out += "\\u00";
                    out.push_back(kHex[byte >> 4]);
                    out.push_back(kHex[byte & 0x0F]);
                } else {
                    out.push_back(ch);
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

std::string range_bytes(const Program& program, Range range) {
    if (range.count == 0 || range.begin > program.arena.blobs.size() ||
        range.count > program.arena.blobs.size() - range.begin) {
        return "{}";
    }
    const auto begin = program.arena.blobs.begin() + range.begin;
    return "{" + hex_bytes(std::span<const std::uint8_t>(
                              &*begin, static_cast<std::size_t>(range.count)),
                          range.count) +
           "}";
}

std::string ref_text(const Program& program, RefId id) {
    const Ref* ref = ref_at(program, id);
    if (ref == nullptr) return "<null-ref>";
    const std::string name(string_at(program, ref->name));
    std::string text;
    text += ref_kind_name(ref->kind);
    text += '(';
    text += name.empty() ? "?" : name;
    if (ref->kind == RefKind::Core || ref->kind == RefKind::Lib ||
        ref->kind == RefKind::Dll || ref->kind == RefKind::Method ||
        ref->kind == RefKind::Module || ref->kind == RefKind::SubPtr) {
        text += '#';
        text += std::to_string(ref->tag);
        text += ",lib=";
        text += std::to_string(ref->lib);
    }
    text += ",tag=";
    text += hex_u32(ref->tag);
    if (ref->bound == 0) text += ",unbound";
    text += ')';
    return text;
}

std::string literal_text(const Program& program, const Expr& expr) {
    const auto kind = static_cast<LitKind>(expr.lit_kind);
    switch (kind) {
        case LitKind::Empty: return "Empty";
        case LitKind::Bool:
            return expr.value == 0xFFFFu ? "Bool(true)" : "Bool(false)";
        case LitKind::Int: return "Int(" + std::to_string(expr.value) + ")";
        case LitKind::Double: return "Double(" + number_text(bits_double(expr.value)) + ")";
        case LitKind::Date: return "Date(" + number_text(bits_double(expr.value)) + ")";
        case LitKind::Text: return "Text(" + quoted(string_at(program, expr.text)) + ")";
        case LitKind::Const:
        case LitKind::LibConst:
        case LitKind::TypeEnum:
        case LitKind::SubPtr:
            return std::string(lit_kind_name(kind)) + "(" + ref_text(program, expr.ref) + ")";
        case LitKind::ByteSet:
            return "ByteSet(" + range_bytes(program, expr.kids) + ")";
    }
    return "Literal";
}

}  // namespace

const char* ref_kind_name(RefKind kind) noexcept {
    const auto index = static_cast<std::size_t>(kind);
    return index < std::size(kRefKindNames) ? kRefKindNames[index] : "Unknown";
}

const char* stmt_kind_name(StmtKind kind) noexcept {
    const auto index = static_cast<std::size_t>(kind);
    return index < std::size(kStmtKindNames) ? kStmtKindNames[index] : "Unknown";
}

const char* expr_kind_name(ExprKind kind) noexcept {
    const auto index = static_cast<std::size_t>(kind);
    return index < std::size(kExprKindNames) ? kExprKindNames[index] : "Unknown";
}

const char* lit_kind_name(LitKind kind) noexcept {
    const auto index = static_cast<std::size_t>(kind);
    return index < std::size(kLitKindNames) ? kLitKindNames[index] : "Unknown";
}

const char* call_kind_name(CallKind kind) noexcept {
    const auto index = static_cast<std::size_t>(kind);
    return index < std::size(kCallKindNames) ? kCallKindNames[index] : "Unknown";
}

const char* member_style_name(MemberStyle style) noexcept {
    const auto index = static_cast<std::size_t>(style);
    return index < std::size(kMemberStyleNames) ? kMemberStyleNames[index]
                                                : "Unknown";
}

// ---------- StringInterner ----------

StringId StringInterner::intern(std::string_view text) {
    if (text.empty()) return 0;
    const auto found = map_.find(text);
    if (found != map_.end()) return found->second;
    strings_.emplace_back(text);
    const StringId id = static_cast<StringId>(strings_.size());
    map_.emplace(strings_.back(), id);
    return id;
}

std::string_view StringInterner::view(StringId id) const noexcept {
    if (id == 0 || id > strings_.size()) return {};
    return strings_[id - 1];
}

// ---------- AstArena ----------

void AstArena::reserve(std::size_t estimated_nodes,
                       std::size_t estimated_children,
                       std::size_t estimated_refs) {
    // 估算比例来自 ast-design §8：节点数 ≈ seg5/8、children ≈ seg5/6。
    // 批 49（P7）：旧比例 stmts:exprs = 3:2 与实测严重不符——S2.e 实际
    // 43794:219766≈1:5，模块 `.ec` 37460:141747≈1:3.8；旧公式把远超
    // 实际需要的 stmts 预留（S2 243203 槽=19.5MB、模块 170417 槽=13.6MB）
    // 同时 exprs 预留不足。实测密度（stmts ≈ code/56..73、exprs ≈
    // code/13..15，estimated_nodes ≈ code/8）→ stmts≈est/4、exprs≈est*3/4
    // 留 10–40% 余量；children 同理取 est/5 与 est/2。估算只是容量提示；
    // 超出时 vector 正常扩容，不改变解析结果。
    stmts.reserve(estimated_nodes / 4 + 8);
    exprs.reserve(estimated_nodes * 3 / 4 + 8);
    refs.reserve(estimated_refs + 8);
    ref_locs.reserve(estimated_refs + 8);
    stmt_children.reserve(estimated_children / 5 + 8);
    expr_children.reserve(estimated_children / 2 + 8);
    extras.reserve(estimated_refs / 2 + 8);
    cases.reserve(estimated_children / 32 + 8);
    blobs.reserve(estimated_nodes * 4 + 8);
}

std::size_t AstArena::memory_bytes() const noexcept {
    std::size_t bytes = 0;
    bytes += stmts.capacity() * sizeof(Stmt);
    bytes += exprs.capacity() * sizeof(Expr);
    bytes += refs.capacity() * sizeof(Ref);
    bytes += ref_locs.capacity() * sizeof(SourceLoc);
    bytes += stmt_children.capacity() * sizeof(StmtId);
    bytes += expr_children.capacity() * sizeof(ExprId);
    bytes += extras.capacity() * sizeof(NodeExtra);
    bytes += cases.capacity() * sizeof(Case);
    bytes += dim_lens.capacity() * sizeof(std::uint32_t);
    bytes += seg_offsets.capacity() * sizeof(std::uint32_t);
    bytes += seg1_records.capacity() * sizeof(Seg1Rec);
    bytes += seg0_extra_offsets.capacity() * sizeof(std::uint32_t);
    bytes += blobs.capacity() * sizeof(std::uint8_t);
    for (const std::string& text : strings.strings()) {
        bytes += text.capacity() + sizeof(std::string) + 32;
    }
    return bytes;
}

// ---------- AstBuilder ----------

StmtId AstBuilder::add_stmt(Stmt stmt) {
    arena_.stmts.push_back(stmt);
    return static_cast<StmtId>(arena_.stmts.size());
}

ExprId AstBuilder::add_expr(Expr expr) {
    arena_.exprs.push_back(expr);
    return static_cast<ExprId>(arena_.exprs.size());
}

RefId AstBuilder::add_ref(Ref ref, SourceLoc loc) {
    arena_.refs.push_back(ref);
    arena_.ref_locs.push_back(loc);
    return static_cast<RefId>(arena_.refs.size());
}

std::uint32_t AstBuilder::add_extra(NodeExtra extra) {
    arena_.extras.push_back(extra);
    return static_cast<std::uint32_t>(arena_.extras.size());
}

Range AstBuilder::add_stmt_children(std::span<const StmtId> ids) {
    if (ids.empty()) return {};
    Range range;
    range.begin = static_cast<std::uint32_t>(arena_.stmt_children.size());
    range.count = static_cast<std::uint32_t>(ids.size());
    arena_.stmt_children.insert(arena_.stmt_children.end(), ids.begin(), ids.end());
    return range;
}

Range AstBuilder::add_expr_children(std::span<const ExprId> ids) {
    if (ids.empty()) return {};
    Range range;
    range.begin = static_cast<std::uint32_t>(arena_.expr_children.size());
    range.count = static_cast<std::uint32_t>(ids.size());
    arena_.expr_children.insert(arena_.expr_children.end(), ids.begin(), ids.end());
    return range;
}

Range AstBuilder::add_cases(std::span<const Case> items) {
    if (items.empty()) return {};
    Range range;
    range.begin = static_cast<std::uint32_t>(arena_.cases.size());
    range.count = static_cast<std::uint32_t>(items.size());
    arena_.cases.insert(arena_.cases.end(), items.begin(), items.end());
    return range;
}

Range AstBuilder::add_blob(std::span<const std::uint8_t> bytes) {
    if (bytes.empty()) return {};
    Range range;
    range.begin = static_cast<std::uint32_t>(arena_.blobs.size());
    range.count = static_cast<std::uint32_t>(bytes.size());
    arena_.blobs.insert(arena_.blobs.end(), bytes.begin(), bytes.end());
    return range;
}

Range AstBuilder::add_dim_lens(std::span<const std::uint32_t> lengths) {
    if (lengths.empty()) return {};
    Range range;
    range.begin = static_cast<std::uint32_t>(arena_.dim_lens.size());
    range.count = static_cast<std::uint32_t>(lengths.size());
    arena_.dim_lens.insert(arena_.dim_lens.end(), lengths.begin(), lengths.end());
    return range;
}

// ---------- ValueCat ----------

ValueCat value_cat(const Program& program, ExprId id) noexcept {
    const Expr* expr = expr_at(program, id);
    if (expr == nullptr) return ValueCat::RValue;
    switch (expr->kind) {
        case ExprKind::RefExpr:
        case ExprKind::Member:
        case ExprKind::Index:
            return ValueCat::LValue;
        default:
            return ValueCat::RValue;
    }
}

// ---------- validate ----------

namespace {

class Validator {
public:
    Validator(const Program& program, const ValidateOptions& options)
        : program_(program), options_(options), error_() {}

    bool run() {
        if (!validate_arena_limits()) return false;
        if (!validate_refs()) return false;
        if (!validate_strings_in_decls()) return false;
        if (!validate_decls()) return false;
        if (!validate_exprs()) return false;
        if (!validate_stmts()) return false;
        if (!validate_methods()) return false;
        if (!validate_reachability()) return false;
        return true;
    }

    common::Status status() const {
        return common::Status::failure(error_.empty() ? "AST 校验失败" : error_);
    }

private:
    bool fail(std::string message) {
        if (error_.empty()) error_ = std::move(message);
        return false;
    }

    bool range_ok(Range range, std::size_t size, const char* what) {
        if (range.begin > size || range.count > size - range.begin) {
            return fail(std::string(what) + " 越界: begin=" +
                        std::to_string(range.begin) + " count=" +
                        std::to_string(range.count) + " size=" +
                        std::to_string(size));
        }
        return true;
    }

    bool string_ok(StringId id, const char* what) {
        if (id > program_.arena.strings.size()) {
            return fail(std::string(what) + " StringId 越界: " + std::to_string(id));
        }
        return true;
    }

    bool ref_ok(RefId id, const char* what) {
        if (id > program_.arena.refs.size()) {
            return fail(std::string(what) + " RefId 越界: " + std::to_string(id));
        }
        return true;
    }

    bool expr_ok(ExprId id, const char* what) {
        if (id > program_.arena.exprs.size()) {
            return fail(std::string(what) + " ExprId 越界: " + std::to_string(id));
        }
        return true;
    }

    bool stmt_ok(StmtId id, const char* what) {
        if (id > program_.arena.stmts.size()) {
            return fail(std::string(what) + " StmtId 越界: " + std::to_string(id));
        }
        return true;
    }

    bool extra_ok(std::uint32_t id, const char* what) {
        if (id > program_.arena.extras.size()) {
            return fail(std::string(what) + " extra 越界: " + std::to_string(id));
        }
        return true;
    }

    bool validate_arena_limits() {
        const auto& arena = program_.arena;
        if (arena.stmts.size() > 0xFFFFFFFEu || arena.exprs.size() > 0xFFFFFFFEu) {
            return fail("节点数量超出 32 位索引上限");
        }
        return true;
    }

    bool validate_refs() {
        for (std::size_t i = 0; i < program_.arena.refs.size(); ++i) {
            const Ref& ref = program_.arena.refs[i];
            if (!kind_in_range(static_cast<std::uint8_t>(ref.kind),
                               std::size(kRefKindNames))) {
                return fail("Ref[" + std::to_string(i) + "] kind 非法");
            }
            if (!string_ok(ref.name, "Ref.name")) return false;
            if (options_.require_bound && ref.bound == 0) {
                return fail("未绑定 Ref 进入发射路径: Ref[" + std::to_string(i) +
                            "] tag=" + hex_u32(ref.tag) + " name=\"" +
                            std::string(string_at(program_, ref.name)) + "\"");
            }
        }
        return true;
    }

    bool validate_strings_in_decls() {
        for (const VarDecl& var : program_.vars) {
            if (!string_ok(var.name, "VarDecl.name") ||
                !string_ok(var.remark, "VarDecl.remark")) {
                return false;
            }
            if (!range_ok(var.dim_lens, program_.arena.dim_lens.size(),
                          "VarDecl.dim_lens") ||
                !range_ok(var.extra_bytes, program_.arena.blobs.size(),
                          "VarDecl.extra_bytes")) {
                return false;
            }
        }
        for (const Method& method : program_.methods) {
            if (!string_ok(method.name, "Method.name") ||
                !string_ok(method.remark, "Method.remark")) {
                return false;
            }
        }
        for (const Assembly& assembly : program_.assemblies) {
            if (!string_ok(assembly.name, "Assembly.name") ||
                !string_ok(assembly.remark, "Assembly.remark")) {
                return false;
            }
        }
        for (const TypeDecl& type : program_.types) {
            if (!string_ok(type.name, "TypeDecl.name") ||
                !string_ok(type.remark, "TypeDecl.remark")) {
                return false;
            }
        }
        for (const DllDecl& dll : program_.dlls) {
            if (!string_ok(dll.name, "DllDecl.name") ||
                !string_ok(dll.remark, "DllDecl.remark") ||
                !string_ok(dll.dll_name, "DllDecl.dll_name") ||
                !string_ok(dll.func_name, "DllDecl.func_name")) {
                return false;
            }
        }
        for (const ConstDecl& constant : program_.consts) {
            if (!string_ok(constant.name, "ConstDecl.name") ||
                !string_ok(constant.remark, "ConstDecl.remark") ||
                !string_ok(constant.text, "ConstDecl.text") ||
                !range_ok(constant.bytes, program_.arena.blobs.size(),
                          "ConstDecl.bytes") ||
                !range_ok(constant.raw, program_.arena.blobs.size(),
                          "ConstDecl.raw")) {
                return false;
            }
        }
        for (const StringId id : program_.libraries) {
            if (!string_ok(id, "libraries")) return false;
        }
        return true;
    }

    bool validate_extra(std::uint32_t id, const std::string& where) {
        const NodeExtra* extra = extra_at(program_, id);
        if (extra == nullptr) return true;
        if (!range_ok(extra->seg0_extra,
                      program_.arena.seg0_extra_offsets.size(),
                      (where + " extra.seg0_extra").c_str()) ||
            !range_ok(extra->header_raw, program_.arena.blobs.size(),
                      (where + " extra.header_raw").c_str()) ||
            !range_ok(extra->note_raw, program_.arena.blobs.size(),
                      (where + " extra.note_raw").c_str())) {
            return false;
        }
        if (extra->member_style >
            static_cast<std::uint8_t>(MemberStyle::Dot)) {
            return fail(where + " extra.member_style 非法");
        }
        if (extra->call_kind >
            static_cast<std::uint8_t>(CallKind::ChainIndex)) {
            return fail(where + " extra.call_kind 非法");
        }
        return true;
    }

    bool validate_decls() {
        if (!range_ok(program_.globals, program_.vars.size(), "Program.globals") ||
            !range_ok(program_.unowned_methods, program_.methods.size(),
                      "Program.unowned_methods")) {
            return false;
        }
        for (const Assembly& assembly : program_.assemblies) {
            if (!range_ok(assembly.members, program_.vars.size(),
                          "Assembly.members") ||
                !range_ok(assembly.methods, program_.methods.size(),
                          "Assembly.methods")) {
                return false;
            }
        }
        for (const TypeDecl& type : program_.types) {
            if (!range_ok(type.members, program_.vars.size(), "TypeDecl.members")) {
                return false;
            }
        }
        for (const DllDecl& dll : program_.dlls) {
            if (!range_ok(dll.params, program_.vars.size(), "DllDecl.params")) {
                return false;
            }
        }
        return true;
    }

    bool validate_exprs() {
        const auto& arena = program_.arena;
        for (std::size_t i = 0; i < arena.exprs.size(); ++i) {
            const Expr& expr = arena.exprs[i];
            const std::string where = "Expr[" + std::to_string(i + 1) + "]";
            if (!kind_in_range(static_cast<std::uint8_t>(expr.kind),
                               std::size(kExprKindNames))) {
                return fail(where + " kind 非法");
            }
            if (!extra_ok(expr.extra, where.c_str())) return false;
            if (!validate_extra(expr.extra, where)) return false;
            if (!ref_ok(expr.ref, where.c_str())) return false;
            if (!string_ok(expr.text, where.c_str())) return false;
            switch (expr.kind) {
                case ExprKind::Literal:
                    if (!kind_in_range(expr.lit_kind, std::size(kLitKindNames))) {
                        return fail(where + " lit_kind 非法");
                    }
                    if (!range_ok(expr.kids, arena.blobs.size(),
                                  (where + " raw").c_str())) {
                        return false;
                    }
                    break;
                case ExprKind::RefExpr:
                    if (expr.ref == 0) return fail(where + " 缺少变量 Ref");
                    break;
                case ExprKind::Member:
                    if (!expr_ok(expr.expr_a, where.c_str())) return false;
                    if (expr.ref == 0) return fail(where + " 缺少成员 Ref");
                    break;
                case ExprKind::Index:
                    if (!expr_ok(expr.expr_a, where.c_str())) return false;
                    if (expr.u8a > static_cast<std::uint8_t>(IndexKind::Call)) {
                        return fail(where + " index_kind 非法");
                    }
                    if (static_cast<IndexKind>(expr.u8a) == IndexKind::Const) {
                        if (expr.expr_b != 0) {
                            return fail(where + " 常量下标不应有下标表达式");
                        }
                    } else if (expr.expr_b == 0) {
                        return fail(where + " 下标表达式为空");
                    } else if (!expr_ok(expr.expr_b, where.c_str())) {
                        return false;
                    }
                    break;
                case ExprKind::CallExpr:
                    if (expr.ref == 0) return fail(where + " 缺少被调 Ref");
                    if (!expr_ok(expr.expr_a, where.c_str())) return false;
                    if (!range_ok(expr.kids, arena.expr_children.size(),
                                  (where + " args").c_str())) {
                        return false;
                    }
                    break;
                case ExprKind::Binary:
                case ExprKind::Unary:
                    if (expr.ref == 0) return fail(where + " 缺少运算符 Ref");
                    if (!range_ok(expr.kids, arena.expr_children.size(),
                                  (where + " args").c_str())) {
                        return false;
                    }
                    if (expr.kind == ExprKind::Binary && expr.kids.count != 2) {
                        return fail(where + " Binary 实参数不是 2 @" +
                                    std::to_string(expr.offset) + " tag=" +
                                    std::to_string(expr.u16a) + " count=" +
                                    std::to_string(expr.kids.count));
                    }
                    if (expr.kind == ExprKind::Unary && expr.kids.count != 1) {
                        return fail(where + " Unary 实参数不是 1 @" +
                                    std::to_string(expr.offset) + " tag=" +
                                    std::to_string(expr.u16a) + " count=" +
                                    std::to_string(expr.kids.count));
                    }
                    break;
                case ExprKind::Array:
                    if (!range_ok(expr.kids, arena.expr_children.size(),
                                  (where + " elements").c_str())) {
                        return false;
                    }
                    if (expr.u8a != 0x20 && expr.u8a != 0x01) {
                        return fail(where + " 数组 close_byte 非法");
                    }
                    if (expr.u8b > static_cast<std::uint8_t>(ArrayHint::ByteSet)) {
                        return fail(where + " Array.hint 非法");
                    }
                    break;
                case ExprKind::RawExpr:
                    if (!range_ok(expr.kids, arena.blobs.size(),
                                  (where + " raw").c_str())) {
                        return false;
                    }
                    if (expr.kids.count == 0) {
                        return fail(where + " RawExpr 空区间");
                    }
                    break;
            }
        }
        return true;
    }

    bool validate_stmts() {
        const auto& arena = program_.arena;
        for (std::size_t i = 0; i < arena.stmts.size(); ++i) {
            const Stmt& stmt = arena.stmts[i];
            const std::string where = "Stmt[" + std::to_string(i + 1) + "]";
            if (!kind_in_range(static_cast<std::uint8_t>(stmt.kind),
                               std::size(kStmtKindNames))) {
                return fail(where + " kind 非法");
            }
            if (!extra_ok(stmt.extra, where.c_str())) return false;
            if (!validate_extra(stmt.extra, where)) return false;
            if (!ref_ok(stmt.ref, where.c_str())) return false;
            if (!string_ok(stmt.text, where.c_str())) return false;
            if (!expr_ok(stmt.expr_a, where.c_str()) ||
                !expr_ok(stmt.expr_b, where.c_str())) {
                return false;
            }
            if (!stmt_ok(stmt.stmt_a, where.c_str()) ||
                !stmt_ok(stmt.stmt_b, where.c_str())) {
                return false;
            }
            if (!range_ok(stmt.blob, arena.blobs.size(),
                          (where + " blob").c_str())) {
                return false;
            }
            switch (stmt.kind) {
                case StmtKind::Block:
                    if (!range_ok(stmt.kids, arena.stmt_children.size(),
                                  (where + " stmts").c_str())) {
                        return false;
                    }
                    break;
                case StmtKind::Empty:
                case StmtKind::CallStmt:
                    if (!range_ok(stmt.kids, arena.expr_children.size(),
                                  (where + " args").c_str())) {
                        return false;
                    }
                    break;
                case StmtKind::Comment:
                    if (!range_ok(stmt.kids, arena.expr_children.size(),
                                  (where + " args").c_str())) {
                        return false;
                    }
                    break;
                case StmtKind::Assign: {
                    if (stmt.expr_a == 0 || stmt.expr_b == 0) {
                        return fail(where + " Assign 缺少 lhs/rhs");
                    }
                    // 真实 .e 存在“赋值 lhs 是链成员调用”的字节码形态
                    // （如 `Asm_加 (n, d) ＝ v`：`1D 38 <var> 3A 21 <method> 37`）。
                    // parse_e 把它解码成 CallExpr(ChainMember/Expr)，emit_e 原样
                    // 写回；校验必须接受同一形态，否则真实工程无法回读。
                    const Expr* assign_lhs = expr_at(program_, stmt.expr_a);
                    bool assign_call_lhs = false;
                    if (assign_lhs != nullptr &&
                        assign_lhs->kind == ExprKind::CallExpr) {
                        const NodeExtra* lhs_extra =
                            extra_at(program_, assign_lhs->extra);
                        if (lhs_extra != nullptr) {
                            const auto kind = static_cast<CallKind>(
                                lhs_extra->call_kind);
                            assign_call_lhs =
                                kind == CallKind::Expr ||
                                kind == CallKind::ChainMember ||
                                kind == CallKind::ReceiverExpr ||
                                kind == CallKind::ReceiverStmt;
                        }
                    }
                    if (!assign_call_lhs &&
                        value_cat(program_, stmt.expr_a) != ValueCat::LValue) {
                        const Expr* lhs = expr_at(program_, stmt.expr_a);
                        const std::string file =
                            stmt.loc.file_id != 0
                                ? std::string(string_at(program_,
                                                        stmt.loc.file_id))
                                : std::string();
                        char method_tag[16];
                        std::snprintf(method_tag, sizeof(method_tag), "%08X",
                                      current_method_tag_);
                        return fail(where + " Assign lhs 不是 LValue @stmt=" +
                                    std::to_string(stmt.offset) + " lhs_kind=" +
                                    (lhs != nullptr ? expr_kind_name(lhs->kind)
                                                    : "null") +
                                    " lhs_offset=" +
                                    (lhs != nullptr ? std::to_string(lhs->offset)
                                                    : "0") +
                                    " method=0x" + method_tag +
                                    " method_index=" +
                                    std::to_string(current_method_index_) +
                                    " method_name=" + current_method_name_ +
                                    " loc=" + file +
                                    ":" + std::to_string(stmt.loc.line) + ":" +
                                    std::to_string(stmt.loc.column));
                    }
                    break;
                }
                case StmtKind::AssignChain:
                    if (stmt.expr_a == 0) {
                        return fail(where + " AssignChain 缺少 value");
                    }
                    if (!range_ok(stmt.kids, arena.expr_children.size(),
                                  (where + " targets").c_str())) {
                        return false;
                    }
                    for (std::uint32_t j = 0; j < stmt.kids.count; ++j) {
                        const ExprId target = arena.expr_children[stmt.kids.begin + j];
                        if (value_cat(program_, target) != ValueCat::LValue) {
                            return fail(where + " AssignChain target 不是 LValue");
                        }
                    }
                    break;
                case StmtKind::Return:
                    break;
                case StmtKind::Break:
                case StmtKind::Continue:
                    if (stmt.ref == 0) {
                        return fail(where + " 缺少核心命令 Ref");
                    }
                    break;
                case StmtKind::If:
                case StmtKind::IfTrue:
                    if (!range_ok(stmt.kids, arena.expr_children.size(),
                                  (where + " cond").c_str()) ||
                        !range_ok(stmt.kids2, arena.stmt_children.size(),
                                  (where + " then").c_str()) ||
                        !range_ok(stmt.kids3, arena.stmt_children.size(),
                                  (where + " else").c_str())) {
                        return false;
                    }
                    break;
                case StmtKind::Judge:
                    if (!range_ok(stmt.kids, arena.expr_children.size(),
                                  (where + " head_cond").c_str()) ||
                        !range_ok(stmt.kids3, arena.stmt_children.size(),
                                  (where + " head_body").c_str()) ||
                        !range_ok(stmt.kids2, arena.cases.size(),
                                  (where + " cases").c_str())) {
                        return false;
                    }
                    for (std::uint32_t j = 0; j < stmt.kids2.count; ++j) {
                        const Case& item = arena.cases[stmt.kids2.begin + j];
                        if (!range_ok(item.cond, arena.expr_children.size(),
                                      "Case.cond") ||
                            !range_ok(item.body, arena.stmt_children.size(),
                                      "Case.body") ||
                            !range_ok(item.note_raw, arena.blobs.size(),
                                      "Case.note_raw") ||
                            !range_ok(item.zeros_raw, arena.blobs.size(),
                                      "Case.zeros_raw") ||
                            !string_ok(item.text, "Case.text")) {
                            return false;
                        }
                        if (item.is_default == 0 && item.cond.count == 0) {
                            return fail("Judge case 缺少条件");
                        }
                    }
                    break;
                case StmtKind::Loop:
                    if (!range_ok(stmt.kids, arena.expr_children.size(),
                                  (where + " head_args").c_str()) ||
                        !range_ok(stmt.kids2, arena.stmt_children.size(),
                                  (where + " body").c_str()) ||
                        !range_ok(stmt.kids3, arena.expr_children.size(),
                                  (where + " tail_args").c_str())) {
                        return false;
                    }
                    break;
                case StmtKind::RawStmt:
                    if (!range_ok(stmt.kids, arena.blobs.size(),
                                  (where + " raw").c_str())) {
                        return false;
                    }
                    if (stmt.kids.count == 0) {
                        return fail(where + " RawStmt 空区间");
                    }
                    break;
                case StmtKind::TextCode:
                    // 文本代码行只要求非空原始 blob；不要求是合法语句。
                    if (!range_ok(stmt.kids, arena.blobs.size(),
                                  (where + " text blob").c_str())) {
                        return false;
                    }
                    if (stmt.kids.count == 0) {
                        return fail(where + " TextCode 空区间");
                    }
                    break;
            }
        }
        return true;
    }

    bool method_extra_ok(const Method& method, const std::string& where) {
        if (!range_ok(method.extra.seg0, program_.arena.seg_offsets.size(),
                      (where + " method.seg0").c_str()) ||
            !range_ok(method.extra.seg2, program_.arena.seg_offsets.size(),
                      (where + " method.seg2").c_str()) ||
            !range_ok(method.extra.seg3, program_.arena.seg_offsets.size(),
                      (where + " method.seg3").c_str()) ||
            !range_ok(method.extra.seg4, program_.arena.seg_offsets.size(),
                      (where + " method.seg4").c_str()) ||
            !range_ok(method.extra.seg1, program_.arena.seg1_records.size(),
                      (where + " method.seg1").c_str()) ||
            !range_ok(method.extra.seg0_extra,
                      program_.arena.seg0_extra_offsets.size(),
                      (where + " method.seg0_extra").c_str())) {
            return false;
        }
        for (std::uint32_t i = 0; i < method.extra.seg1.count; ++i) {
            const Seg1Rec& record = program_.arena.seg1_records[
                method.extra.seg1.begin + i];
            if (record.type < 1 || record.type > 4 ||
                record.end_plus1 <= record.start ||
                record.end_plus1 > method.extra.code_len) {
                return fail(where + " 段 1 记录非法");
            }
        }
        return true;
    }

    bool validate_methods() {
        root_body_.assign(program_.arena.stmts.size(), 0);
        for (std::size_t i = 0; i < program_.methods.size(); ++i) {
            const Method& method = program_.methods[i];
            const std::string where = "Method[" + std::to_string(i) + "]";
            if (method.body == 0) {
                return fail(where + " 空 body（body=0）");
            }
            const Stmt* body = stmt_at(program_, method.body);
            if (body == nullptr || body->kind != StmtKind::Block) {
                return fail(where + " body 不是 Block");
            }
            if (method.extra.code_len > 0 && body->kids.count == 0) {
                return fail(where + " 空 body（Block 无语句）");
            }
            root_body_[method.body - 1] = 1;
            if (!range_ok(method.params, program_.vars.size(),
                          (where + " params").c_str()) ||
                !range_ok(method.locals, program_.vars.size(),
                          (where + " locals").c_str())) {
                return false;
            }
            if (!method_extra_ok(method, where)) return false;
        }
        // 非方法根的 Block 视为非法块嵌套（W9 用 Range 表示块体）。
        for (std::size_t i = 0; i < program_.arena.stmts.size(); ++i) {
            if (program_.arena.stmts[i].kind == StmtKind::Block &&
                root_body_[i] == 0) {
                return fail("非法块嵌套: 非方法根 Block Stmt[" +
                            std::to_string(i + 1) + "]");
            }
        }
        return true;
    }

    bool validate_reachability() {
        std::vector<std::uint8_t> stmt_state(program_.arena.stmts.size(), 0);
        std::vector<std::uint8_t> expr_state(program_.arena.exprs.size(), 0);
        for (std::size_t i = 0; i < program_.methods.size(); ++i) {
            const Method& method = program_.methods[i];
            current_method_tag_ = method.tag;
            current_method_index_ = i;
            current_method_name_ =
                std::string(string_at(program_, method.name));
            if (!visit_stmt(method.body, 0, stmt_state, expr_state)) return false;
            // 段 1 与块一一配对。
            if (options_.require_seg1) {
                if (!check_seg1_pairing(method, i)) return false;
            }
        }
        return true;
    }

    bool visit_stmt(StmtId id, std::uint32_t depth,
                    std::vector<std::uint8_t>& stmt_state,
                    std::vector<std::uint8_t>& expr_state) {
        if (id == 0) return true;
        if (depth > 512) return fail("AST 递归深度超过 512");
        if (id > program_.arena.stmts.size()) {
            return fail("可达 StmtId 越界: " + std::to_string(id));
        }
        if (stmt_state[id - 1] == 1) return fail("AST 语句环");
        if (stmt_state[id - 1] == 2) return true;
        stmt_state[id - 1] = 1;
        const Stmt& stmt = program_.arena.stmts[id - 1];
        auto visit_children = [&](Range range) {
            for (std::uint32_t i = 0; i < range.count; ++i) {
                if (!visit_stmt(program_.arena.stmt_children[range.begin + i],
                                depth + 1, stmt_state, expr_state)) {
                    return false;
                }
            }
            return true;
        };
        auto visit_exprs = [&](Range range) {
            for (std::uint32_t i = 0; i < range.count; ++i) {
                if (!visit_expr(program_.arena.expr_children[range.begin + i],
                                depth + 1, stmt_state, expr_state)) {
                    return false;
                }
            }
            return true;
        };
        switch (stmt.kind) {
            case StmtKind::Block:
                if (!visit_children(stmt.kids)) return false;
                break;
            case StmtKind::Empty:
            case StmtKind::Comment:
            case StmtKind::CallStmt:
                if (!visit_exprs(stmt.kids)) return false;
                if (stmt.expr_a != 0 &&
                    !visit_expr(stmt.expr_a, depth + 1, stmt_state, expr_state)) {
                    return false;
                }
                break;
            case StmtKind::Assign:
                if (!visit_expr(stmt.expr_a, depth + 1, stmt_state, expr_state) ||
                    !visit_expr(stmt.expr_b, depth + 1, stmt_state, expr_state)) {
                    return false;
                }
                break;
            case StmtKind::AssignChain:
                if (!visit_expr(stmt.expr_a, depth + 1, stmt_state, expr_state) ||
                    !visit_exprs(stmt.kids)) {
                    return false;
                }
                break;
            case StmtKind::Return:
                if (stmt.expr_a != 0 &&
                    !visit_expr(stmt.expr_a, depth + 1, stmt_state, expr_state)) {
                    return false;
                }
                break;
            case StmtKind::Break:
            case StmtKind::Continue:
                break;
            case StmtKind::If:
            case StmtKind::IfTrue:
                if (!visit_exprs(stmt.kids) || !visit_children(stmt.kids2) ||
                    !visit_children(stmt.kids3)) {
                    return false;
                }
                break;
            case StmtKind::Judge:
                if (!visit_exprs(stmt.kids) || !visit_children(stmt.kids3)) {
                    return false;
                }
                for (std::uint32_t i = 0; i < stmt.kids2.count; ++i) {
                    const Case& item = program_.arena.cases[stmt.kids2.begin + i];
                    for (std::uint32_t j = 0; j < item.cond.count; ++j) {
                        if (!visit_expr(program_.arena.expr_children[
                                            item.cond.begin + j],
                                        depth + 1, stmt_state, expr_state)) {
                            return false;
                        }
                    }
                    for (std::uint32_t j = 0; j < item.body.count; ++j) {
                        if (!visit_stmt(program_.arena.stmt_children[
                                            item.body.begin + j],
                                        depth + 1, stmt_state, expr_state)) {
                            return false;
                        }
                    }
                }
                break;
            case StmtKind::Loop:
                if (!visit_exprs(stmt.kids) || !visit_children(stmt.kids2) ||
                    !visit_exprs(stmt.kids3)) {
                    return false;
                }
                break;
            case StmtKind::RawStmt:
            case StmtKind::TextCode:
                break;
        }
        stmt_state[id - 1] = 2;
        return true;
    }

    bool visit_expr(ExprId id, std::uint32_t depth,
                    std::vector<std::uint8_t>& stmt_state,
                    std::vector<std::uint8_t>& expr_state) {
        if (id == 0) return true;
        if (depth > 512) return fail("AST 递归深度超过 512");
        if (id > program_.arena.exprs.size()) {
            return fail("可达 ExprId 越界: " + std::to_string(id));
        }
        if (expr_state[id - 1] == 1) return fail("AST 表达式环");
        if (expr_state[id - 1] == 2) return true;
        expr_state[id - 1] = 1;
        const Expr& expr = program_.arena.exprs[id - 1];
        auto visit_children = [&](Range range) {
            for (std::uint32_t i = 0; i < range.count; ++i) {
                if (!visit_expr(program_.arena.expr_children[range.begin + i],
                                depth + 1, stmt_state, expr_state)) {
                    return false;
                }
            }
            return true;
        };
        switch (expr.kind) {
            case ExprKind::Literal:
                break;
            case ExprKind::RefExpr:
                break;
            case ExprKind::Member:
                if (!visit_expr(expr.expr_a, depth + 1, stmt_state, expr_state)) {
                    return false;
                }
                break;
            case ExprKind::Index:
                if (!visit_expr(expr.expr_a, depth + 1, stmt_state, expr_state) ||
                    !visit_expr(expr.expr_b, depth + 1, stmt_state, expr_state)) {
                    return false;
                }
                break;
            case ExprKind::CallExpr:
                if (!visit_expr(expr.expr_a, depth + 1, stmt_state, expr_state) ||
                    !visit_children(expr.kids)) {
                    return false;
                }
                break;
            case ExprKind::Binary:
            case ExprKind::Unary:
            case ExprKind::Array:
                if (!visit_children(expr.kids)) return false;
                break;
            case ExprKind::RawExpr:
                break;
        }
        expr_state[id - 1] = 2;
        return true;
    }

    bool check_seg1_pairing(const Method& method, std::size_t method_index) {
        std::vector<std::uint8_t> used(method.extra.seg1.count, 0);
        std::uint32_t block_count = 0;
        if (!collect_blocks(method.body, method, used, block_count)) return false;
        if (block_count != method.extra.seg1.count) {
            return fail("Method[" + std::to_string(method_index) +
                        "] 段 1 记录与块不配对: blocks=" +
                        std::to_string(block_count) + " seg1=" +
                        std::to_string(method.extra.seg1.count));
        }
        for (std::size_t i = 0; i < used.size(); ++i) {
            if (used[i] == 0) {
                return fail("Method[" + std::to_string(method_index) +
                            "] 段 1 记录未被块引用: index=" +
                            std::to_string(i + 1));
            }
        }
        return true;
    }

    bool collect_blocks(StmtId id, const Method& method,
                        std::vector<std::uint8_t>& used,
                        std::uint32_t& block_count) {
        if (id == 0) return true;
        const Stmt* stmt = stmt_at(program_, id);
        if (stmt == nullptr) return fail("段 1 配对时 StmtId 越界");
        auto check_extra = [&](std::uint8_t expected_type) -> bool {
            const NodeExtra* extra = extra_at(program_, stmt->extra);
            if (extra == nullptr) return fail("块节点缺少 NodeExtra");
            if (extra->block_seg1 == 0) {
                return fail("块节点缺少段 1 记录");
            }
            if (extra->block_seg1 > method.extra.seg1.count) {
                return fail("块节点 block_seg1 越界");
            }
            const std::uint32_t index = extra->block_seg1 - 1;
            if (used[index] != 0) return fail("段 1 记录被多个块引用");
            used[index] = 1;
            const Seg1Rec& record =
                program_.arena.seg1_records[method.extra.seg1.begin + index];
            if (record.type != expected_type) {
                return fail("段 1 类型与块种类不符");
            }
            ++block_count;
            return true;
        };
        switch (stmt->kind) {
            case StmtKind::Block:
                for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                    if (!collect_blocks(program_.arena.stmt_children[
                                            stmt->kids.begin + i],
                                        method, used, block_count)) {
                        return false;
                    }
                }
                break;
            case StmtKind::If:
                if (!check_extra(1)) return false;
                return collect_children(stmt->kids2, method, used, block_count) &&
                       collect_children(stmt->kids3, method, used, block_count);
            case StmtKind::IfTrue:
                if (!check_extra(2)) return false;
                return collect_children(stmt->kids2, method, used, block_count) &&
                       collect_children(stmt->kids3, method, used, block_count);
            case StmtKind::Judge:
                if (!check_extra(4)) return false;
                if (!collect_children(stmt->kids3, method, used, block_count)) {
                    return false;
                }
                for (std::uint32_t i = 0; i < stmt->kids2.count; ++i) {
                    const Case& item = program_.arena.cases[stmt->kids2.begin + i];
                    if (!collect_children(item.body, method, used, block_count)) {
                        return false;
                    }
                }
                break;
            case StmtKind::Loop:
                if (!check_extra(3)) return false;
                return collect_children(stmt->kids2, method, used, block_count);
            default:
                break;
        }
        return true;
    }

    bool collect_children(Range range, const Method& method,
                          std::vector<std::uint8_t>& used,
                          std::uint32_t& block_count) {
        for (std::uint32_t i = 0; i < range.count; ++i) {
            if (!collect_blocks(program_.arena.stmt_children[range.begin + i],
                                method, used, block_count)) {
                return false;
            }
        }
        return true;
    }

    const Program& program_;
    const ValidateOptions& options_;
    std::string error_;
    std::vector<std::uint8_t> root_body_;
    // 可达性遍历当前方法 TAG：错误消息里带上方法上下文，便于定位
    // t2e/codec 产物中的单个坏语句。
    std::uint32_t current_method_tag_ = 0;
    std::size_t current_method_index_ = 0;
    std::string current_method_name_;
};

}  // namespace

common::Status validate(const Program& program, const ValidateOptions& options) {
    Validator validator(program, options);
    if (validator.run()) return {};
    return validator.status();
}

// ---------- stats ----------

Stats compute_stats(const Program& program) {
    Stats stats;
    const auto& arena = program.arena;
    stats.assemblies = static_cast<std::uint32_t>(program.assemblies.size());
    stats.methods = static_cast<std::uint32_t>(program.methods.size());
    for (const Method& method : program.methods) {
        if (method.extra.code_len > 0) ++stats.semantic_methods;
        stats.code_bytes += method.extra.code_len;
        stats.seg_entries[0] += method.extra.seg0.count;
        stats.seg_entries[1] += method.extra.seg1.count;
        stats.seg_entries[2] += method.extra.seg2.count;
        stats.seg_entries[3] += method.extra.seg3.count;
        stats.seg_entries[4] += method.extra.seg4.count;
    }
    stats.stmts = static_cast<std::uint32_t>(arena.stmts.size());
    stats.exprs = static_cast<std::uint32_t>(arena.exprs.size());
    stats.nodes = stats.stmts + stats.exprs;
    stats.root_blocks = stats.methods;
    for (const Expr& expr : arena.exprs) {
        if (expr.kind == ExprKind::Member && expr.expr_a != 0) {
            ++stats.member_nodes;
        }
    }
    const std::uint64_t accounted =
        static_cast<std::uint64_t>(stats.root_blocks) + stats.member_nodes;
    stats.r6_nodes = accounted <= stats.nodes
                         ? static_cast<std::uint32_t>(stats.nodes - accounted)
                         : 0;
    stats.refs = static_cast<std::uint32_t>(arena.refs.size());
    for (const Ref& ref : arena.refs) {
        if (ref.bound == 0) ++stats.unbound_refs;
    }
    for (const Stmt& stmt : arena.stmts) {
        switch (stmt.kind) {
            case StmtKind::If:
            case StmtKind::IfTrue:
            case StmtKind::Judge:
            case StmtKind::Loop:
                ++stats.blocks;
                break;
            case StmtKind::RawStmt:
                ++stats.raw_stmts;
                break;
            default:
                break;
        }
    }
    for (const Expr& expr : arena.exprs) {
        if (expr.kind == ExprKind::RawExpr) ++stats.raw_exprs;
    }
    stats.unknown = stats.raw_stmts + stats.raw_exprs;
    stats.diagnostics = static_cast<std::uint32_t>(program.diagnostics.size());
    for (std::size_t i = 0; i < 5; ++i) {
        stats.seg_consumed[i] = program.registry.consumed[i];
    }
    stats.arena_bytes = arena.memory_bytes();
    return stats;
}

// ---------- tree 打印 ----------

namespace {

class TreePrinter {
public:
    TreePrinter(const Program& program, std::ostream& out)
        : program_(program), out_(out) {}

    void print_all() {
        for (const Assembly& assembly : program_.assemblies) {
            out_ << "Assembly " << string_at(program_, assembly.name)
                 << " tag=" << hex_u32(assembly.tag)
                 << " methods=" << assembly.methods.count << "\n";
            for (std::uint32_t i = 0; i < assembly.methods.count; ++i) {
                print_method(assembly.methods.begin + i, 1);
            }
        }
        for (std::uint32_t i = 0; i < program_.unowned_methods.count; ++i) {
            print_method(program_.unowned_methods.begin + i, 1);
        }
    }

    void print_method(std::uint32_t index, int indent) {
        if (index >= program_.methods.size()) return;
        const Method& method = program_.methods[index];
        line(indent, "Method " + std::string(string_at(program_, method.name)) +
                         " tag=" + hex_u32(method.tag) +
                         " owner=" + hex_u32(method.owner) +
                         " ret=" + hex_u32(method.ret_type) +
                         " code=" + std::to_string(method.extra.code_len) + "B");
        std::string decl = "decl: params=[";
        for (std::uint32_t i = 0; i < method.params.count; ++i) {
            if (i != 0) decl += ", ";
            decl += string_at(program_, program_.vars[method.params.begin + i].name);
        }
        decl += "] locals=[";
        for (std::uint32_t i = 0; i < method.locals.count; ++i) {
            if (i != 0) decl += ", ";
            decl += string_at(program_, program_.vars[method.locals.begin + i].name);
        }
        decl += "]";
        line(indent + 1, decl);
        line(indent + 1, "sixseg: [" + std::to_string(method.extra.seg0.count * 4) +
                             ", " + std::to_string(method.extra.seg1.count * 9) +
                             ", " + std::to_string(method.extra.seg2.count * 4) +
                             ", " + std::to_string(method.extra.seg3.count * 4) +
                             ", " + std::to_string(method.extra.seg4.count * 4) +
                             ", " + std::to_string(method.extra.code_len) + "]");
        print_offsets(indent + 1, "seg0", method.extra.seg0);
        std::string seg1;
        for (std::uint32_t i = 0; i < method.extra.seg1.count; ++i) {
            if (i != 0) seg1 += ", ";
            const Seg1Rec& record =
                program_.arena.seg1_records[method.extra.seg1.begin + i];
            seg1 += std::to_string(record.type) + ":" +
                    std::to_string(record.start) + "-" +
                    std::to_string(record.end_plus1);
        }
        line(indent + 1, "seg1=[" + seg1 + "]");
        print_offsets(indent + 1, "seg2", method.extra.seg2);
        print_offsets(indent + 1, "seg3", method.extra.seg3);
        print_offsets(indent + 1, "seg4", method.extra.seg4);
        line(indent + 1, "body:");
        print_stmt_children(method.body, indent + 2, /*root=*/true);
    }

private:
    void line(int indent, std::string_view text) {
        out_ << std::string(static_cast<std::size_t>(indent) * 2, ' ') << text
             << '\n';
    }

    void print_offsets(int indent, const char* name, Range range) {
        std::string text = std::string(name) + "=[";
        for (std::uint32_t i = 0; i < range.count; ++i) {
            if (i != 0) text += ", ";
            text += hex_u32(program_.arena.seg_offsets[range.begin + i]);
        }
        text += "]";
        line(indent, text);
    }

    void print_stmt_children(StmtId id, int indent, bool root) {
        const Stmt* stmt = stmt_at(program_, id);
        if (stmt == nullptr) return;
        if (root) {
            for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                print_stmt(program_.arena.stmt_children[stmt->kids.begin + i],
                           indent);
            }
        } else {
            print_stmt(id, indent);
        }
    }

    void print_expr_list(Range range, int indent) {
        for (std::uint32_t i = 0; i < range.count; ++i) {
            print_expr(program_.arena.expr_children[range.begin + i], indent);
        }
    }

    void print_stmt_list(Range range, int indent) {
        for (std::uint32_t i = 0; i < range.count; ++i) {
            print_stmt(program_.arena.stmt_children[range.begin + i], indent);
        }
    }

    void print_stmt(StmtId id, int indent) {
        if (depth_ > 512) {
            line(indent, "<depth-limit>");
            return;
        }
        ++depth_;
        const Stmt* stmt = stmt_at(program_, id);
        if (stmt == nullptr) {
            line(indent, "<null-stmt>");
            --depth_;
            return;
        }
        const NodeExtra* extra = extra_at(program_, stmt->extra);
        const std::string at = " @" + std::to_string(stmt->offset);
        switch (stmt->kind) {
            case StmtKind::Block:
                print_stmt_list(stmt->kids, indent);
                break;
            case StmtKind::Empty:
                line(indent, "Empty" + at + (extra != nullptr && !extra->note_raw.empty()
                                                 ? " note_raw"
                                                 : ""));
                break;
            case StmtKind::Comment:
                line(indent, "Comment" + at + " note=" +
                                 quoted(string_at(program_, stmt->text)));
                break;
            case StmtKind::CallStmt: {
                const auto call_kind =
                    extra != nullptr ? static_cast<CallKind>(extra->call_kind)
                                     : CallKind::None;
                std::string text = "CallStmt" + at + " " +
                                   ref_text(program_, stmt->ref);
                if (extra != nullptr) {
                    text += " flags=" + std::to_string(extra->flags);
                    text += " style=";
                    text += member_style_name(
                        static_cast<MemberStyle>(extra->member_style));
                    text += " call=";
                    text += call_kind_name(call_kind);
                }
                if (call_kind == CallKind::ReceiverStmt) text += " [recv]";
                line(indent, text);
                if (stmt->expr_a != 0 && call_kind != CallKind::ReceiverStmt &&
                    call_kind != CallKind::ReceiverExpr) {
                    line(indent + 1, "receiver:");
                    print_expr(stmt->expr_a, indent + 2);
                }
                print_expr_list(stmt->kids, indent + 1);
                break;
            }
            case StmtKind::Assign:
                line(indent, "Assign" + at);
                line(indent + 1, "lhs:");
                print_expr(stmt->expr_a, indent + 2);
                line(indent + 1, "rhs:");
                print_expr(stmt->expr_b, indent + 2);
                break;
            case StmtKind::AssignChain:
                line(indent, "AssignChain" + at);
                line(indent + 1, "value:");
                print_expr(stmt->expr_a, indent + 2);
                for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                    line(indent + 1, "target:");
                    print_expr(program_.arena.expr_children[stmt->kids.begin + i],
                               indent + 2);
                }
                break;
            case StmtKind::Return:
                line(indent, "Return" + at);
                if (stmt->expr_a != 0) print_expr(stmt->expr_a, indent + 1);
                break;
            case StmtKind::Break:
                line(indent, "Break" + at + " " + ref_text(program_, stmt->ref));
                break;
            case StmtKind::Continue:
                line(indent, "Continue" + at + " " + ref_text(program_, stmt->ref));
                break;
            case StmtKind::If:
            case StmtKind::IfTrue:
                line(indent, std::string(stmt_kind_name(stmt->kind)) + at +
                                 " kind=" + std::to_string(stmt->u16a) +
                                 (extra != nullptr
                                      ? " seg1=" + std::to_string(extra->block_seg1)
                                      : ""));
                line(indent + 1, "cond:");
                print_expr_list(stmt->kids, indent + 2);
                line(indent + 1, "then:");
                print_stmt_list(stmt->kids2, indent + 2);
                if (stmt->kids3.count != 0 || stmt->aux != kNoOffset) {
                    line(indent + 1, "else @" + std::to_string(stmt->aux) + ":");
                    print_stmt_list(stmt->kids3, indent + 2);
                }
                break;
            case StmtKind::Judge:
                line(indent, "Judge" + at + " kind=" + std::to_string(stmt->u16a));
                line(indent + 1, "head_cond:");
                print_expr_list(stmt->kids, indent + 2);
                line(indent + 1, "head_body:");
                print_stmt_list(stmt->kids3, indent + 2);
                for (std::uint32_t i = 0; i < stmt->kids2.count; ++i) {
                    const Case& item =
                        program_.arena.cases[stmt->kids2.begin + i];
                    line(indent + 1,
                         std::string(item.is_default != 0 ? "default @" : "case @") +
                             std::to_string(item.offset));
                    if (item.is_default == 0) {
                        line(indent + 2, "cond:");
                        print_expr_list(item.cond, indent + 3);
                    }
                    print_stmt_list(item.body, indent + 2);
                }
                break;
            case StmtKind::Loop:
                line(indent, "Loop" + at + " kind=" + std::to_string(stmt->u16a) +
                                 " tail=" + std::to_string(stmt->u16b));
                line(indent + 1, "head_args:");
                print_expr_list(stmt->kids, indent + 2);
                line(indent + 1, "body:");
                print_stmt_list(stmt->kids2, indent + 2);
                if (stmt->kids3.count != 0) {
                    line(indent + 1, "tail_args:");
                    print_expr_list(stmt->kids3, indent + 2);
                }
                break;
            case StmtKind::RawStmt:
                line(indent, "RAW" + at + " bytes=" + range_bytes(program_, stmt->kids));
                break;
            case StmtKind::TextCode:
                line(indent, "TEXT" + at + " text=" +
                                 quoted(string_at(program_, stmt->text)));
                break;
        }
        --depth_;
    }

    void print_expr(ExprId id, int indent) {
        if (depth_ > 512) {
            line(indent, "<depth-limit>");
            return;
        }
        ++depth_;
        const Expr* expr = expr_at(program_, id);
        if (expr == nullptr) {
            line(indent, "<null-expr>");
            --depth_;
            return;
        }
        const NodeExtra* extra = extra_at(program_, expr->extra);
        const std::string at = " @" + std::to_string(expr->offset);
        switch (expr->kind) {
            case ExprKind::Literal:
                line(indent, literal_text(program_, *expr) + at);
                break;
            case ExprKind::RefExpr:
                line(indent, "RefExpr" + at + " " + ref_text(program_, expr->ref) +
                                 "/" + hex_u32(expr->source).substr(8));
                break;
            case ExprKind::Member:
                line(indent, "Member" + at + " " + ref_text(program_, expr->ref) +
                                 " type=" + hex_u32(expr->u32a));
                print_expr(expr->expr_a, indent + 1);
                break;
            case ExprKind::Index: {
                const auto index_kind = static_cast<IndexKind>(expr->u8a);
                std::string text = "Index" + at + " kind=";
                text += index_kind == IndexKind::Const
                            ? "const"
                            : (index_kind == IndexKind::Call ? "call" : "expr");
                text += expr->u8b != 0 ? " trailing37=true" : " trailing37=false";
                if (index_kind == IndexKind::Const) {
                    text += " const=#" + std::to_string(expr->u32a);
                }
                line(indent, text);
                print_expr(expr->expr_a, indent + 1);
                if (index_kind != IndexKind::Const) {
                    print_expr(expr->expr_b, indent + 1);
                }
                break;
            }
            case ExprKind::CallExpr: {
                const auto call_kind =
                    extra != nullptr ? static_cast<CallKind>(extra->call_kind)
                                     : CallKind::None;
                std::string text = "CallExpr" + at + " " +
                                   ref_text(program_, expr->ref);
                if (extra != nullptr) {
                    text += " style=";
                    text += member_style_name(
                        static_cast<MemberStyle>(extra->member_style));
                    text += " call=";
                    text += call_kind_name(call_kind);
                }
                if (call_kind == CallKind::ReceiverExpr) text += " [recv]";
                line(indent, text);
                if (expr->expr_a != 0 &&
                    call_kind != CallKind::ReceiverExpr) {
                    line(indent + 1,
                         call_kind == CallKind::ChainMember ? "base:" : "receiver:");
                    print_expr(expr->expr_a, indent + 2);
                }
                print_expr_list(expr->kids, indent + 1);
                break;
            }
            case ExprKind::Binary:
            case ExprKind::Unary:
                line(indent, std::string(expr_kind_name(expr->kind)) + at + " " +
                                 ref_text(program_, expr->ref) + " op=" +
                                 std::to_string(expr->u16a));
                print_expr_list(expr->kids, indent + 1);
                break;
            case ExprKind::Array:
                line(indent, "Array" + at + " close=" + hex_u32(expr->u8a).substr(8) +
                                 " hint=" + std::to_string(expr->u8b));
                print_expr_list(expr->kids, indent + 1);
                break;
            case ExprKind::RawExpr:
                line(indent, "RawExpr" + at + " bytes=" + range_bytes(program_, expr->kids));
                break;
        }
        --depth_;
    }

    const Program& program_;
    std::ostream& out_;
    int depth_ = 0;
};

}  // namespace

void print_tree(const Program& program, std::ostream& out) {
    TreePrinter printer(program, out);
    printer.print_all();
}

void print_method_tree(const Program& program, std::uint32_t method_index,
                       std::ostream& out) {
    TreePrinter printer(program, out);
    printer.print_method(method_index, 0);
}

// ---------- dot 打印 ----------

namespace {

class DotPrinter {
public:
    DotPrinter(const Program& program, std::ostream& out)
        : program_(program), out_(out) {}

    void print(std::optional<std::uint32_t> method_index) {
        out_ << "digraph ecxx_ast {\n  rankdir=LR;\n  node [shape=box,fontname=\"Consolas\"];\n";
        if (method_index.has_value()) {
            print_method(*method_index);
        } else {
            for (std::size_t i = 0; i < program_.methods.size(); ++i) {
                print_method(static_cast<std::uint32_t>(i));
            }
        }
        out_ << "}\n";
    }

private:
    void node(const std::string& id, const std::string& label) {
        out_ << "  " << id << " [label=\"" << escape(label) << "\"];\n";
    }

    static std::string escape(std::string_view text) {
        std::string out;
        for (const char ch : text) {
            if (ch == '"' || ch == '\\') out.push_back('\\');
            if (ch == '\n') {
                out += "\\n";
            } else {
                out.push_back(ch);
            }
        }
        return out;
    }

    void edge(const std::string& from, const std::string& to,
              const char* label = "") {
        out_ << "  " << from << " -> " << to;
        if (label[0] != '\0') out_ << " [label=\"" << label << "\"]";
        out_ << ";\n";
    }

    void print_method(std::uint32_t index) {
        if (index >= program_.methods.size()) return;
        const Method& method = program_.methods[index];
        const std::string mid = "m" + std::to_string(index);
        node(mid, "Method " + std::string(string_at(program_, method.name)) +
                      " @" + hex_u32(method.tag));
        std::vector<std::uint8_t> stmt_seen(program_.arena.stmts.size(), 0);
        std::vector<std::uint8_t> expr_seen(program_.arena.exprs.size(), 0);
        const Stmt* body = stmt_at(program_, method.body);
        if (body == nullptr) return;
        for (std::uint32_t i = 0; i < body->kids.count; ++i) {
            const StmtId child = program_.arena.stmt_children[body->kids.begin + i];
            edge(mid, "s" + std::to_string(child), "body");
            print_stmt(child, stmt_seen, expr_seen);
        }
    }

    void print_stmt(StmtId id, std::vector<std::uint8_t>& stmt_seen,
                    std::vector<std::uint8_t>& expr_seen) {
        if (id == 0 || id > program_.arena.stmts.size()) return;
        if (stmt_seen[id - 1] != 0) return;
        stmt_seen[id - 1] = 1;
        const Stmt& stmt = program_.arena.stmts[id - 1];
        const std::string sid = "s" + std::to_string(id);
        node(sid, std::string(stmt_kind_name(stmt.kind)) + " @" +
                      std::to_string(stmt.offset));
        auto child_stmts = [&](Range range, const char* label) {
            for (std::uint32_t i = 0; i < range.count; ++i) {
                const StmtId child = program_.arena.stmt_children[range.begin + i];
                edge(sid, "s" + std::to_string(child), label);
                print_stmt(child, stmt_seen, expr_seen);
            }
        };
        auto child_exprs = [&](Range range, const char* label) {
            for (std::uint32_t i = 0; i < range.count; ++i) {
                const ExprId child = program_.arena.expr_children[range.begin + i];
                edge(sid, "e" + std::to_string(child), label);
                print_expr(child, stmt_seen, expr_seen);
            }
        };
        auto one_expr = [&](ExprId child, const char* label) {
            if (child == 0) return;
            edge(sid, "e" + std::to_string(child), label);
            print_expr(child, stmt_seen, expr_seen);
        };
        switch (stmt.kind) {
            case StmtKind::Block: child_stmts(stmt.kids, "stmt"); break;
            case StmtKind::Empty:
            case StmtKind::Comment: child_exprs(stmt.kids, "arg"); break;
            case StmtKind::CallStmt:
                one_expr(stmt.expr_a, "receiver");
                child_exprs(stmt.kids, "arg");
                break;
            case StmtKind::Assign:
                one_expr(stmt.expr_a, "lhs");
                one_expr(stmt.expr_b, "rhs");
                break;
            case StmtKind::AssignChain:
                one_expr(stmt.expr_a, "value");
                child_exprs(stmt.kids, "target");
                break;
            case StmtKind::Return: one_expr(stmt.expr_a, "ret"); break;
            case StmtKind::Break:
            case StmtKind::Continue: break;
            case StmtKind::If:
            case StmtKind::IfTrue:
                child_exprs(stmt.kids, "cond");
                child_stmts(stmt.kids2, "then");
                child_stmts(stmt.kids3, "else");
                break;
            case StmtKind::Judge:
                child_exprs(stmt.kids, "cond");
                child_stmts(stmt.kids3, "head");
                for (std::uint32_t i = 0; i < stmt.kids2.count; ++i) {
                    const Case& item = program_.arena.cases[stmt.kids2.begin + i];
                    const std::string cid = sid + "_c" + std::to_string(i);
                    node(cid, item.is_default != 0
                                  ? "default @" + std::to_string(item.offset)
                                  : "case @" + std::to_string(item.offset));
                    edge(sid, cid, "case");
                    for (std::uint32_t j = 0; j < item.cond.count; ++j) {
                        const ExprId child =
                            program_.arena.expr_children[item.cond.begin + j];
                        edge(cid, "e" + std::to_string(child), "cond");
                        print_expr(child, stmt_seen, expr_seen);
                    }
                    for (std::uint32_t j = 0; j < item.body.count; ++j) {
                        const StmtId child =
                            program_.arena.stmt_children[item.body.begin + j];
                        edge(cid, "s" + std::to_string(child), "body");
                        print_stmt(child, stmt_seen, expr_seen);
                    }
                }
                break;
            case StmtKind::Loop:
                child_exprs(stmt.kids, "head");
                child_stmts(stmt.kids2, "body");
                child_exprs(stmt.kids3, "tail");
                break;
            case StmtKind::RawStmt:
            case StmtKind::TextCode: break;
        }
    }

    void print_expr(ExprId id, std::vector<std::uint8_t>& stmt_seen,
                    std::vector<std::uint8_t>& expr_seen) {
        if (id == 0 || id > program_.arena.exprs.size()) return;
        if (expr_seen[id - 1] != 0) return;
        expr_seen[id - 1] = 1;
        const Expr& expr = program_.arena.exprs[id - 1];
        const std::string eid = "e" + std::to_string(id);
        node(eid, std::string(expr_kind_name(expr.kind)) + " @" +
                      std::to_string(expr.offset));
        auto child_exprs = [&](Range range, const char* label) {
            for (std::uint32_t i = 0; i < range.count; ++i) {
                const ExprId child = program_.arena.expr_children[range.begin + i];
                edge(eid, "e" + std::to_string(child), label);
                print_expr(child, stmt_seen, expr_seen);
            }
        };
        switch (expr.kind) {
            case ExprKind::Literal:
            case ExprKind::RefExpr:
            case ExprKind::RawExpr:
                break;
            case ExprKind::Member:
                edge(eid, "e" + std::to_string(expr.expr_a), "base");
                print_expr(expr.expr_a, stmt_seen, expr_seen);
                break;
            case ExprKind::Index:
                edge(eid, "e" + std::to_string(expr.expr_a), "base");
                print_expr(expr.expr_a, stmt_seen, expr_seen);
                if (expr.expr_b != 0) {
                    edge(eid, "e" + std::to_string(expr.expr_b), "index");
                    print_expr(expr.expr_b, stmt_seen, expr_seen);
                }
                break;
            case ExprKind::CallExpr:
                if (expr.expr_a != 0) {
                    edge(eid, "e" + std::to_string(expr.expr_a), "receiver");
                    print_expr(expr.expr_a, stmt_seen, expr_seen);
                }
                child_exprs(expr.kids, "arg");
                break;
            case ExprKind::Binary:
            case ExprKind::Unary:
            case ExprKind::Array:
                child_exprs(expr.kids, "item");
                break;
        }
    }

    const Program& program_;
    std::ostream& out_;
};

}  // namespace

void print_dot(const Program& program, std::ostream& out) {
    DotPrinter(program, out).print(std::nullopt);
}

void print_method_dot(const Program& program, std::uint32_t method_index,
                      std::ostream& out) {
    DotPrinter(program, out).print(method_index);
}

// ---------- json 打印 ----------

namespace {

class JsonPrinter {
public:
    JsonPrinter(const Program& program, std::ostream& out)
        : program_(program), out_(out) {}

    void print_method(std::uint32_t index) {
        if (index >= program_.methods.size()) {
            out_ << "null\n";
            return;
        }
        print_method_object(program_.methods[index], 0);
        out_ << '\n';
    }

    void print_program() {
        out_ << "{\n  \"assemblies\": [";
        for (std::size_t i = 0; i < program_.assemblies.size(); ++i) {
            const Assembly& assembly = program_.assemblies[i];
            if (i != 0) out_ << ',';
            out_ << "\n    {\"name\": " << quoted(string_at(program_, assembly.name))
                 << ", \"tag\": " << assembly.tag << ", \"methods\": [";
            for (std::uint32_t j = 0; j < assembly.methods.count; ++j) {
                if (j != 0) out_ << ',';
                out_ << "\n      ";
                print_method_object(program_.methods[assembly.methods.begin + j], 3);
            }
            out_ << "]}";
        }
        out_ << "\n  ],\n  \"diagnostics\": " << program_.diagnostics.size()
             << "\n}\n";
    }

private:
    void indent(int level) { out_ << std::string(static_cast<std::size_t>(level) * 2, ' '); }

    void key(int level, const char* name) {
        out_ << ",\n";
        indent(level);
        out_ << '"' << name << "\": ";
    }

    void print_double(double value) {
        if (std::isfinite(value)) {
            out_ << number_text(value);
        } else {
            out_ << quoted(number_text(value));
        }
    }

    void print_method_object(const Method& method, int level) {
        out_ << "{\"name\": " << quoted(string_at(program_, method.name))
             << ", \"tag\": " << method.tag << ", \"owner\": " << method.owner
             << ", \"ret\": " << method.ret_type
             << ", \"code_len\": " << method.extra.code_len;
        key(level + 1, "seg");
        out_ << "{\"seg0\": " << method.extra.seg0.count
             << ", \"seg1\": " << method.extra.seg1.count
             << ", \"seg2\": " << method.extra.seg2.count
             << ", \"seg3\": " << method.extra.seg3.count
             << ", \"seg4\": " << method.extra.seg4.count << "}";
        key(level + 1, "body");
        out_ << '[';
        const Stmt* body = stmt_at(program_, method.body);
        if (body != nullptr) {
            for (std::uint32_t i = 0; i < body->kids.count; ++i) {
                if (i != 0) out_ << ',';
                out_ << '\n';
                indent(level + 2);
                print_stmt(program_.arena.stmt_children[body->kids.begin + i],
                           level + 2);
            }
        }
        out_ << "]}";
    }

    void print_expr_list(Range range, int level) {
        out_ << '[';
        for (std::uint32_t i = 0; i < range.count; ++i) {
            if (i != 0) out_ << ',';
            out_ << '\n';
            indent(level + 1);
            print_expr(program_.arena.expr_children[range.begin + i], level + 1);
        }
        out_ << ']';
    }

    void print_stmt_list(Range range, int level) {
        out_ << '[';
        for (std::uint32_t i = 0; i < range.count; ++i) {
            if (i != 0) out_ << ',';
            out_ << '\n';
            indent(level + 1);
            print_stmt(program_.arena.stmt_children[range.begin + i], level + 1);
        }
        out_ << ']';
    }

    void print_stmt(StmtId id, int level) {
        if (depth_ > 512 || id == 0 || id > program_.arena.stmts.size()) {
            out_ << "null";
            return;
        }
        ++depth_;
        const Stmt& stmt = program_.arena.stmts[id - 1];
        out_ << "{\"kind\": \"" << stmt_kind_name(stmt.kind)
             << "\", \"offset\": " << stmt.offset;
        switch (stmt.kind) {
            case StmtKind::Block:
                key(level + 1, "stmts");
                print_stmt_list(stmt.kids, level + 1);
                break;
            case StmtKind::Comment:
                out_ << ", \"text\": " << quoted(string_at(program_, stmt.text));
                key(level + 1, "args");
                print_expr_list(stmt.kids, level + 1);
                break;
            case StmtKind::Empty:
                key(level + 1, "args");
                print_expr_list(stmt.kids, level + 1);
                break;
            case StmtKind::CallStmt:
                out_ << ", \"callee\": " << json_ref(stmt.ref);
                key(level + 1, "receiver");
                if (stmt.expr_a != 0) {
                    print_expr(stmt.expr_a, level + 1);
                } else {
                    out_ << "null";
                }
                key(level + 1, "args");
                print_expr_list(stmt.kids, level + 1);
                break;
            case StmtKind::Assign:
                key(level + 1, "lhs");
                print_expr(stmt.expr_a, level + 1);
                key(level + 1, "rhs");
                print_expr(stmt.expr_b, level + 1);
                break;
            case StmtKind::AssignChain:
                key(level + 1, "value");
                print_expr(stmt.expr_a, level + 1);
                key(level + 1, "targets");
                print_expr_list(stmt.kids, level + 1);
                break;
            case StmtKind::Return:
                key(level + 1, "expr");
                if (stmt.expr_a != 0) {
                    print_expr(stmt.expr_a, level + 1);
                } else {
                    out_ << "null";
                }
                break;
            case StmtKind::Break:
            case StmtKind::Continue:
                out_ << ", \"callee\": " << json_ref(stmt.ref);
                break;
            case StmtKind::If:
            case StmtKind::IfTrue:
                out_ << ", \"block_kind\": " << stmt.u16a;
                key(level + 1, "cond");
                print_expr_list(stmt.kids, level + 1);
                key(level + 1, "then");
                print_stmt_list(stmt.kids2, level + 1);
                key(level + 1, "else_offset");
                if (stmt.aux != kNoOffset) {
                    out_ << stmt.aux;
                } else {
                    out_ << "null";
                }
                key(level + 1, "else");
                print_stmt_list(stmt.kids3, level + 1);
                break;
            case StmtKind::Judge:
                out_ << ", \"block_kind\": " << stmt.u16a;
                key(level + 1, "head_cond");
                print_expr_list(stmt.kids, level + 1);
                key(level + 1, "head_body");
                print_stmt_list(stmt.kids3, level + 1);
                key(level + 1, "cases");
                out_ << '[';
                for (std::uint32_t i = 0; i < stmt.kids2.count; ++i) {
                    if (i != 0) out_ << ',';
                    out_ << '\n';
                    indent(level + 2);
                    const Case& item = program_.arena.cases[stmt.kids2.begin + i];
                    out_ << "{\"offset\": " << item.offset
                         << ", \"default\": " << (item.is_default != 0 ? "true" : "false");
                    key(level + 3, "cond");
                    print_expr_list(item.cond, level + 3);
                    key(level + 3, "body");
                    print_stmt_list(item.body, level + 3);
                    out_ << '}';
                }
                out_ << ']';
                break;
            case StmtKind::Loop:
                out_ << ", \"block_kind\": " << stmt.u16a
                     << ", \"tail_kind\": " << stmt.u16b;
                key(level + 1, "head_args");
                print_expr_list(stmt.kids, level + 1);
                key(level + 1, "body");
                print_stmt_list(stmt.kids2, level + 1);
                key(level + 1, "tail_args");
                print_expr_list(stmt.kids3, level + 1);
                break;
            case StmtKind::RawStmt:
                out_ << ", \"raw\": " << quoted(range_bytes(program_, stmt.kids));
                break;
            case StmtKind::TextCode:
                out_ << ", \"text\": " << quoted(string_at(program_, stmt.text));
                break;
        }
        out_ << '}';
        --depth_;
    }

    void print_expr(ExprId id, int level) {
        if (depth_ > 512 || id == 0 || id > program_.arena.exprs.size()) {
            out_ << "null";
            return;
        }
        ++depth_;
        const Expr& expr = program_.arena.exprs[id - 1];
        out_ << "{\"kind\": \"" << expr_kind_name(expr.kind)
             << "\", \"offset\": " << expr.offset;
        switch (expr.kind) {
            case ExprKind::Literal:
                out_ << ", \"lit\": \"" << lit_kind_name(static_cast<LitKind>(expr.lit_kind))
                     << "\"";
                if (expr.lit_kind == static_cast<std::uint8_t>(LitKind::Double) ||
                    expr.lit_kind == static_cast<std::uint8_t>(LitKind::Date)) {
                    out_ << ", \"value\": ";
                    print_double(bits_double(expr.value));
                } else if (expr.lit_kind == static_cast<std::uint8_t>(LitKind::Bool)) {
                    out_ << ", \"value\": " << (expr.value == 0xFFFFu ? "true" : "false");
                } else if (expr.lit_kind == static_cast<std::uint8_t>(LitKind::Text)) {
                    out_ << ", \"text\": " << quoted(string_at(program_, expr.text));
                } else if (expr.ref != 0) {
                    out_ << ", \"ref\": " << json_ref(expr.ref);
                }
                break;
            case ExprKind::RefExpr:
                out_ << ", \"ref\": " << json_ref(expr.ref)
                     << ", \"source\": " << static_cast<unsigned>(expr.source);
                break;
            case ExprKind::Member:
                out_ << ", \"ref\": " << json_ref(expr.ref)
                     << ", \"type_code\": " << expr.u32a;
                key(level + 1, "base");
                print_expr(expr.expr_a, level + 1);
                break;
            case ExprKind::Index: {
                const auto kind = static_cast<IndexKind>(expr.u8a);
                out_ << ", \"index_kind\": \""
                     << (kind == IndexKind::Const ? "const"
                                                 : (kind == IndexKind::Call ? "call" : "expr"))
                     << "\", \"trailing37\": " << (expr.u8b != 0 ? "true" : "false")
                     << ", \"const_index\": " << expr.u32a;
                key(level + 1, "base");
                print_expr(expr.expr_a, level + 1);
                if (kind != IndexKind::Const) {
                    key(level + 1, "index");
                    print_expr(expr.expr_b, level + 1);
                }
                break;
            }
            case ExprKind::CallExpr:
                out_ << ", \"callee\": " << json_ref(expr.ref);
                key(level + 1, "receiver");
                if (expr.expr_a != 0) {
                    print_expr(expr.expr_a, level + 1);
                } else {
                    out_ << "null";
                }
                key(level + 1, "args");
                print_expr_list(expr.kids, level + 1);
                break;
            case ExprKind::Binary:
            case ExprKind::Unary:
                out_ << ", \"core_ref\": " << json_ref(expr.ref)
                     << ", \"op\": " << expr.u16a;
                key(level + 1, "args");
                print_expr_list(expr.kids, level + 1);
                break;
            case ExprKind::Array:
                out_ << ", \"close_byte\": " << static_cast<unsigned>(expr.u8a)
                     << ", \"hint\": " << static_cast<unsigned>(expr.u8b);
                key(level + 1, "elements");
                print_expr_list(expr.kids, level + 1);
                break;
            case ExprKind::RawExpr:
                out_ << ", \"raw\": " << quoted(range_bytes(program_, expr.kids));
                break;
        }
        out_ << '}';
        --depth_;
    }

    std::string json_ref(RefId id) const {
        const Ref* ref = ref_at(program_, id);
        if (ref == nullptr) return "null";
        return "{\"kind\": \"" + std::string(ref_kind_name(ref->kind)) +
               "\", \"name\": " + quoted(string_at(program_, ref->name)) +
               ", \"tag\": " + std::to_string(ref->tag) +
               ", \"lib\": " + std::to_string(ref->lib) +
               ", \"bound\": " + (ref->bound != 0 ? "true" : "false") + "}";
    }

    const Program& program_;
    std::ostream& out_;
    int depth_ = 0;
};

}  // namespace

void print_json(const Program& program, std::ostream& out) {
    JsonPrinter(program, out).print_program();
}

void print_method_json(const Program& program, std::uint32_t method_index,
                       std::ostream& out) {
    JsonPrinter(program, out).print_method(method_index);
}

}  // namespace ecxx::ast
