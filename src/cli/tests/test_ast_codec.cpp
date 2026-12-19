// ecxx — test_ast_codec.cpp 自测用例
#include "cli/tests/self_test_common.h"

#include "ast/visit.h"

namespace ecxx::cli {
namespace detail {

W9Stats g_w9_stats;

std::uint64_t w9_double_bits(double value) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

model::Variable w9_make_variable(std::uint32_t tag, std::string name,
                                 std::uint32_t type = 0x80000301u) {
    model::Variable variable;
    variable.tag = tag;
    variable.type_code = type;
    variable.name = std::move(name);
    return variable;
}

void w9_accumulate(ast::Stats& total, const ast::Program& program) {
    const ast::Stats stats = ast::compute_stats(program);
    total.assemblies += stats.assemblies;
    total.methods += stats.methods;
    total.semantic_methods += stats.semantic_methods;
    total.nodes += stats.nodes;
    total.root_blocks += stats.root_blocks;
    total.member_nodes += stats.member_nodes;
    total.r6_nodes += stats.r6_nodes;
    total.stmts += stats.stmts;
    total.exprs += stats.exprs;
    total.refs += stats.refs;
    total.unbound_refs += stats.unbound_refs;
    total.blocks += stats.blocks;
    total.raw_stmts += stats.raw_stmts;
    total.raw_exprs += stats.raw_exprs;
    total.unknown += stats.unknown;
    total.diagnostics += stats.diagnostics;
    total.code_bytes += stats.code_bytes;
    total.arena_bytes += stats.arena_bytes;
    for (std::size_t i = 0; i < 5; ++i) {
        total.seg_entries[i] += stats.seg_entries[i];
        total.seg_consumed[i] += stats.seg_consumed[i];
    }
}

Status w9_expect_invalid(ast::Program program, ast::ValidateOptions options,
                         std::string_view what) {
    const Status status = ast::validate(program, options);
    if (status.ok()) {
        return fail("w9 validate unexpectedly accepted " + std::string(what));
    }
    ++g_w9_stats.invalid_checked;
    return {};
}

struct W9SynthAst {
    ast::Program program;
    ast::StmtId body = 0;
    ast::StmtId assign = 0;
    ast::ExprId rhs = 0;
    ast::RefId variable = 0;
};

Status build_w9_synth_ast(W9SynthAst& out) {
    ast::AstBuilder builder(out.program.arena);
    ast::Ref variable;
    variable.tag = 0x25010001u;
    variable.kind = ast::RefKind::Variable;
    variable.bound = 1;
    variable.name = builder.intern("x");
    out.variable = builder.add_ref(variable);

    ast::Expr lhs;
    lhs.kind = ast::ExprKind::RefExpr;
    lhs.offset = 0;
    lhs.source = 0x1D;
    lhs.ref = out.variable;
    const ast::ExprId lhs_id = builder.add_expr(lhs);

    ast::Expr rhs;
    rhs.kind = ast::ExprKind::Literal;
    rhs.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Double);
    rhs.offset = 6;
    rhs.value = w9_double_bits(1.5);
    out.rhs = builder.add_expr(rhs);

    ast::Stmt assign;
    assign.kind = ast::StmtKind::Assign;
    assign.offset = 0;
    assign.expr_a = lhs_id;
    assign.expr_b = out.rhs;
    out.assign = builder.add_stmt(assign);

    const std::array<ast::StmtId, 1> children = {out.assign};
    ast::NodeExtra root_extra;
    root_extra.end_offset = 8;
    ast::Stmt root;
    root.kind = ast::StmtKind::Block;
    root.offset = 0;
    root.kids = builder.add_stmt_children(children);
    root.extra = builder.add_extra(root_extra);
    out.body = builder.add_stmt(root);

    ast::Method method;
    method.name = builder.intern("测试方法");
    method.tag = 0x04010001u;
    method.owner = 0x09010001u;
    method.ret_type = 0x80000301u;
    method.body = out.body;
    method.extra.code_len = 8;
    out.program.methods.push_back(method);

    ast::Assembly assembly;
    assembly.name = builder.intern("程序集1");
    assembly.tag = 0x09010001u;
    assembly.methods = {0, 1};
    out.program.assemblies.push_back(assembly);
    return {};
}

// 回归（G1a2）：Loop.kids3 是表达式区间（尾参数），必须读
// arena.expr_children，不能读 arena.stmt_children。这里把 kids3.begin
// 同时指向 stmt_children 里一个带哨兵的 If 节点；错误解释会访问到它。
class W9VisitProbe : public ast::RecursiveVisitor {
public:
    struct Counts {
        int stmts = 0;
        int exprs = 0;
        int loops = 0;
        int ifs = 0;
        int literals = 0;
        int stray_sentinel = 0;
    };

    W9VisitProbe(const ast::Program& program, Counts& counts)
        : ast::RecursiveVisitor(program), counts_(counts) {}

protected:
    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        ++counts_.stmts;
        if (stmt.kind == ast::StmtKind::Loop) ++counts_.loops;
        if (stmt.kind == ast::StmtKind::If) {
            ++counts_.ifs;
            if (stmt.u16a == 0xBEEFu) ++counts_.stray_sentinel;
        }
    }

    void enter_expr(ast::ExprId, const ast::Expr& expr) override {
        ++counts_.exprs;
        if (expr.kind == ast::ExprKind::Literal) ++counts_.literals;
    }

private:
    Counts& counts_;
};

Status w9_visit_loop_tail_is_expr() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);

    const auto add_literal = [&builder](std::uint64_t value) {
        ast::Expr expr;
        expr.kind = ast::ExprKind::Literal;
        expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
        expr.value = value;
        return builder.add_expr(expr);
    };
    const std::array<ast::ExprId, 3> expr_children = {
        add_literal(10), add_literal(20), add_literal(30)};
    builder.add_expr_children(expr_children);  // 下标 0..2

    ast::Stmt sentinel_a;
    sentinel_a.kind = ast::StmtKind::If;
    sentinel_a.u16a = 0xBEEFu;
    ast::Stmt sentinel_b;
    sentinel_b.kind = ast::StmtKind::If;
    sentinel_b.u16a = 0xBEEFu;
    const std::array<ast::StmtId, 2> sentinels = {
        builder.add_stmt(sentinel_a), builder.add_stmt(sentinel_b)};
    builder.add_stmt_children(sentinels);  // 下标 0..1

    ast::Stmt body;
    body.kind = ast::StmtKind::Block;
    const std::array<ast::StmtId, 1> body_kids = {builder.add_stmt(body)};

    ast::Stmt loop;
    loop.kind = ast::StmtKind::Loop;
    loop.u16a = 3;
    loop.u16b = 4;
    loop.kids = ast::Range{0, 1};   // 头参数：expr_children[0]
    loop.kids2 = builder.add_stmt_children(body_kids);
    loop.kids3 = ast::Range{1, 1};  // 尾参数：expr_children[1]
    const ast::StmtId loop_id = builder.add_stmt(loop);

    W9VisitProbe::Counts counts;
    W9VisitProbe visitor(program, counts);
    visitor.visit_stmt(loop_id);

    if (counts.loops != 1 || counts.stmts != 2) {
        return fail("w9 visit loop: 语句计数不符 stmts=" +
                    std::to_string(counts.stmts) +
                    " loops=" + std::to_string(counts.loops));
    }
    if (counts.ifs != 0 || counts.stray_sentinel != 0) {
        return fail("w9 visit loop: kids3 被误当成语句区间");
    }
    if (counts.exprs != 2 || counts.literals != 2) {
        return fail("w9 visit loop: 表达式计数不符 exprs=" +
                    std::to_string(counts.exprs) +
                    " literals=" + std::to_string(counts.literals));
    }
    return {};
}

Status test_w9_synthetic_ast() {
    W9SynthAst synth;
    if (auto status = build_w9_synth_ast(synth); !status.ok()) return status;
    if (auto status = w9_visit_loop_tail_is_expr(); !status.ok()) {
        return status;
    }

    ast::ValidateOptions options;
    options.require_bound = true;
    if (auto status = ast::validate(synth.program, options); !status.ok()) {
        return fail("w9 synthetic validate: " + status.to_string());
    }
    if (synth.program.arena.stmts.empty() || synth.program.arena.exprs.size() != 2) {
        return fail("w9 synthetic arena sizes mismatch");
    }
    if (ast::value_cat(synth.program, synth.rhs) != ast::ValueCat::RValue) {
        return fail("w9 literal reported as LValue");
    }

    std::ostringstream tree;
    ast::print_tree(synth.program, tree);
    if (tree.str().find("Assign") == std::string::npos ||
        tree.str().find("Double(1.5)") == std::string::npos) {
        return fail("w9 tree output mismatch: " + tree.str());
    }
    std::ostringstream dot;
    ast::print_dot(synth.program, dot);
    if (dot.str().find("digraph ecxx_ast") == std::string::npos) {
        return fail("w9 dot output missing digraph");
    }
    std::ostringstream json;
    ast::print_json(synth.program, json);
    if (json.str().find("\"kind\": \"Assign\"") == std::string::npos) {
        return fail("w9 json output missing Assign");
    }
    return {};
}

Status test_w9_invalid_ast() {
    W9SynthAst synth;
    if (auto status = build_w9_synth_ast(synth); !status.ok()) return status;
    ast::ValidateOptions bound;
    bound.require_bound = true;

    {
        ast::Program bad = synth.program;
        bad.methods[0].body = 0;
        if (auto status = w9_expect_invalid(std::move(bad), bound, "empty body");
            !status.ok()) {
            return status;
        }
    }
    {
        ast::Program bad = synth.program;
        bad.arena.stmts[synth.body - 1].kids.count = 99;
        if (auto status =
                w9_expect_invalid(std::move(bad), bound, "out-of-range child");
            !status.ok()) {
            return status;
        }
    }
    {
        ast::Program bad = synth.program;
        bad.arena.refs[synth.variable - 1].bound = 0;
        if (auto status =
                w9_expect_invalid(std::move(bad), bound, "unbound ref");
            !status.ok()) {
            return status;
        }
        ast::Program text_line = synth.program;
        text_line.arena.refs[synth.variable - 1].bound = 0;
        ast::ValidateOptions allow_unbound;
        if (auto status = ast::validate(text_line, allow_unbound); !status.ok()) {
            return fail("w9 unbound ref rejected in text mode: " +
                        status.to_string());
        }
    }
    {
        ast::Program bad = synth.program;
        ast::AstBuilder builder(bad.arena);
        ast::Stmt nested;
        nested.kind = ast::StmtKind::Block;
        nested.offset = 0;
        const ast::StmtId nested_id = builder.add_stmt(nested);
        bad.arena.stmt_children.push_back(nested_id);
        bad.arena.stmts[synth.body - 1].kids.count += 1;
        if (auto status =
                w9_expect_invalid(std::move(bad), bound, "illegal block nesting");
            !status.ok()) {
            return status;
        }
    }
    {
        ast::Program bad = synth.program;
        bad.arena.stmts[synth.assign - 1].expr_a = synth.rhs;
        if (auto status =
                w9_expect_invalid(std::move(bad), bound, "assign lhs rvalue");
            !status.ok()) {
            return status;
        }
    }
    {
        ast::Program bad = synth.program;
        ast::AstBuilder builder(bad.arena);
        ast::Stmt raw;
        raw.kind = ast::StmtKind::RawStmt;
        raw.offset = 0;
        const ast::StmtId raw_id = builder.add_stmt(raw);
        bad.arena.stmt_children.push_back(raw_id);
        bad.arena.stmts[synth.body - 1].kids.count += 1;
        if (auto status = w9_expect_invalid(std::move(bad), bound, "raw empty");
            !status.ok()) {
            return status;
        }
    }
    {
        ast::Program bad = synth.program;
        bad.arena.seg1_records.push_back({1, 0, 5});
        bad.methods[0].extra.seg1 = {0, 1};
        if (auto status =
                w9_expect_invalid(std::move(bad), bound, "seg1 mismatch");
            !status.ok()) {
            return status;
        }
    }
    return {};
}

// 合成段 5 构造器：同时维护段 0/1/2/3/4 登记。
struct W9Code {
    std::vector<std::uint8_t> code;
    std::vector<std::uint8_t> s0;
    std::vector<std::uint8_t> s1;
    std::vector<std::uint8_t> s2;
    std::vector<std::uint8_t> s3;
    std::vector<std::uint8_t> s4;

    std::uint32_t pos() const { return static_cast<std::uint32_t>(code.size()); }
    void b(std::uint8_t value) { code.push_back(value); }
    void w16(std::uint16_t value) {
        code.push_back(static_cast<std::uint8_t>(value & 0xFF));
        code.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
    }
    void w32(std::uint32_t value) {
        for (int i = 0; i < 4; ++i) {
            code.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF));
        }
    }
    void f64(double value) {
        const std::uint64_t bits = w9_double_bits(value);
        for (int i = 0; i < 8; ++i) {
            code.push_back(static_cast<std::uint8_t>((bits >> (8 * i)) & 0xFF));
        }
    }
    void note(std::string_view text) {
        w32(static_cast<std::uint32_t>(text.size() + 1));
        for (const char ch : text) code.push_back(static_cast<std::uint8_t>(ch));
        b(0);
    }
    static void put32(std::vector<std::uint8_t>& target, std::uint32_t value) {
        for (int i = 0; i < 4; ++i) {
            target.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF));
        }
    }
    void mark0(std::uint32_t offset, std::uint32_t plus = 0) {
        put32(s0, offset + plus);
    }
    void mark2(std::uint32_t offset) { put32(s2, offset); }
    void mark3(std::uint32_t offset) { put32(s3, offset); }
    void mark4(std::uint32_t offset) { put32(s4, offset); }
    void seg1(std::uint8_t type, std::uint32_t start, std::uint32_t end_plus1) {
        s1.push_back(type);
        put32(s1, start);
        put32(s1, end_plus1);
    }

    void stmt6a(std::uint32_t idx, std::uint16_t lib, std::uint16_t flags = 0,
                std::string_view note_text = {}) {
        b(0x6A);
        w32(idx);
        w16(lib);
        w16(flags);
        w32(0);
        note(note_text);
    }
    void value_text(std::string_view text) {
        b(0x1A);
        note(text);
    }
    void value_double(double value) {
        b(0x17);
        f64(value);
    }
    void value_bool(std::uint16_t value) {
        b(0x18);
        w16(value);
    }
    void value_variable(std::uint32_t tag) {
        const std::uint32_t at = pos();
        b(0x1D);
        b(0x38);
        w32(tag);
        mark3(at);
        b(0x37);
    }
    void value_call21(std::uint32_t tag, std::uint16_t lib) {
        b(0x21);
        w32(tag);
        w16(lib);
        for (int i = 0; i < 10; ++i) b(0);
    }
};

struct W9Seg5Expected {
    std::vector<std::uint32_t> top_offsets;
    std::uint32_t if_offset = 0;
    std::uint32_t iftrue_offset = 0;
    std::uint32_t judge_offset = 0;
    std::uint32_t loop_offset = 0;
};

Status build_w9_synthetic_seg5(model::ProgramSegment& program,
                               W9Seg5Expected& expected,
                               std::uint32_t typeenum_raw = 6) {
    W9Code c;

    // 1. 空语句
    expected.top_offsets.push_back(c.pos());
    c.mark0(c.pos());
    c.stmt6a(0, 0xFFFF);
    c.b(0x36);
    c.b(0x01);

    // 2. 赋值：变量 = 1.5
    expected.top_offsets.push_back(c.pos());
    c.mark0(c.pos());
    c.stmt6a(52, 0);
    c.b(0x36);
    c.value_variable(0x25010001u);
    c.value_double(1.5);
    c.b(0x01);

    // 3. 注释
    expected.top_offsets.push_back(c.pos());
    c.mark0(c.pos());
    c.stmt6a(0, 0xFFFF, 0, "note");
    c.b(0x36);
    c.b(0x01);

    // 4. 多值调用：文本/逻辑/常量/库常量/类型枚举/子程序指针/数组/成员下标
    expected.top_offsets.push_back(c.pos());
    c.mark0(c.pos());
    c.stmt6a(100, 0);
    c.b(0x36);
    c.value_text("hi");
    c.value_bool(0xFFFF);
    {
        const std::uint32_t at = c.pos();
        c.b(0x1B);
        c.w32(0x18010001u);
        c.mark4(at);
    }
    {
        c.b(0x1C);
        c.w32(0x00010002u);  // lib=1, index=0
    }
    {
        c.b(0x23);
        c.w32(0x00030002u);  // lib=2, type_index=1
        // 原始元素字段；默认 6（R23-4 起 AST u32c 直接保存该原值）。
        c.w16(static_cast<std::uint16_t>(typeenum_raw));
        c.w16(0);
    }
    {
        const std::uint32_t at = c.pos();
        c.b(0x1E);
        c.w32(0x04010001u);
        c.mark2(at);
    }
    {
        c.b(0x1F);
        c.value_double(1.0);
        c.value_double(2.0);
        c.b(0x20);
    }
    {
        const std::uint32_t at = c.pos();
        c.b(0x1D);
        c.b(0x38);
        c.w32(0x25010002u);
        c.mark3(at);
        c.b(0x39);
        c.w32(0x35010003u);
        c.w32(0x80000301u);
        c.b(0x3A);
        c.b(0x3B);
        c.w32(7);
        c.b(0x37);  // 3A 3B 的 trailing37，同时结束变量链
    }
    c.b(0x01);

    // 5. 赋值：变量 = 1.0 加 2.0
    expected.top_offsets.push_back(c.pos());
    c.mark0(c.pos());
    c.stmt6a(52, 0);
    c.b(0x36);
    c.value_variable(0x25010001u);
    c.value_call21(19, 0);
    c.b(0x36);
    c.value_double(1.0);
    c.value_double(2.0);
    c.b(0x01);
    c.b(0x01);

    // 6. 赋值：变量 = 变量[加(1.0,2.0)]（3A 21 非成员 -> 下标调用）
    expected.top_offsets.push_back(c.pos());
    c.mark0(c.pos());
    c.stmt6a(52, 0);
    c.b(0x36);
    c.value_variable(0x25010001u);
    {
        const std::uint32_t at = c.pos();
        c.b(0x1D);
        c.b(0x38);
        c.w32(0x25010001u);
        c.mark3(at);
        c.b(0x3A);
        c.value_call21(19, 0);
        c.b(0x36);
        c.value_double(1.0);
        c.value_double(2.0);
        c.b(0x01);
        c.b(0x37);
    }
    c.b(0x01);

    // 7. 赋值：变量 = 变量.成员(3A 21 用户方法链)
    expected.top_offsets.push_back(c.pos());
    c.mark0(c.pos());
    c.stmt6a(52, 0);
    c.b(0x36);
    c.value_variable(0x25010001u);
    {
        const std::uint32_t at = c.pos();
        c.b(0x1D);
        c.b(0x38);
        c.w32(0x25010002u);
        c.mark3(at);
        c.b(0x39);
        c.w32(0x35010003u);
        c.w32(0x80000301u);
        c.b(0x3A);
        const std::uint32_t call = c.pos();
        c.value_call21(0x04010002u, 0xFFFE);
        c.b(0x36);
        c.value_text("x");
        c.b(0x01);
        c.mark2(call);
        c.b(0x37);
    }
    c.b(0x01);

    // 8. 用户方法调用语句
    expected.top_offsets.push_back(c.pos());
    c.mark0(c.pos());
    c.stmt6a(0x04010002u, 0xFFFE);
    c.b(0x36);
    c.b(0x01);
    c.mark2(expected.top_offsets.back());

    // 9. 到循环尾（6A lib=0 idx=11）
    expected.top_offsets.push_back(c.pos());
    c.mark0(c.pos());
    c.stmt6a(11, 0);
    c.b(0x36);
    c.b(0x01);

    // 10. 如果
    {
        const std::uint32_t off = c.pos();
        expected.if_offset = off;
        expected.top_offsets.push_back(off);
        c.mark0(off);
        c.b(0x6B);
        for (int i = 0; i < 12; ++i) c.b(0);
        c.note("");
        c.b(0x36);
        c.value_text("cond");
        c.b(0x01);
        c.mark0(c.pos());
        c.stmt6a(0, 0xFFFF);
        c.b(0x36);
        c.b(0x01);
        c.b(0x50);
        c.mark0(c.pos());
        c.stmt6a(0, 0xFFFF);
        c.b(0x36);
        c.b(0x01);
        const std::uint32_t closer = c.pos();
        c.b(0x51);
        c.b(0x72);
        c.seg1(1, off, closer + 1);
    }

    // 11. 如果真
    {
        const std::uint32_t off = c.pos();
        expected.iftrue_offset = off;
        expected.top_offsets.push_back(off);
        c.mark0(off);
        c.b(0x6C);
        c.w32(1);
        for (int i = 0; i < 8; ++i) c.b(0);
        c.note("");
        c.b(0x36);
        c.value_double(1.0);
        c.b(0x01);
        c.mark0(c.pos());
        c.stmt6a(0, 0xFFFF);
        c.b(0x36);
        c.b(0x01);
        const std::uint32_t closer = c.pos();
        c.b(0x52);
        c.b(0x73);
        c.seg1(2, off, closer + 1);
    }

    // 12. 判断（6D 6E + 一个分支 + 默认）
    {
        const std::uint32_t off = c.pos();
        expected.judge_offset = off;
        expected.top_offsets.push_back(off);
        c.mark0(off, 1);
        c.b(0x6D);
        c.b(0x6E);
        c.w32(2);
        for (int i = 0; i < 8; ++i) c.b(0);
        c.note("");
        c.b(0x36);
        c.value_double(1.0);
        c.b(0x01);
        c.mark0(c.pos());
        c.stmt6a(0, 0xFFFF);
        c.b(0x36);
        c.b(0x01);

        const std::uint32_t case_off = c.pos();
        c.mark0(case_off, 1);
        c.b(0x53);
        c.b(0x6E);
        c.w32(2);
        for (int i = 0; i < 8; ++i) c.b(0);
        c.note("");
        c.b(0x36);
        c.value_text("case");
        c.b(0x01);
        c.mark0(c.pos());
        c.stmt6a(0, 0xFFFF);
        c.b(0x36);
        c.b(0x01);

        c.b(0x53);
        c.b(0x6F);
        c.mark0(c.pos());
        c.stmt6a(0, 0xFFFF);
        c.b(0x36);
        c.b(0x01);

        const std::uint32_t closer = c.pos();
        c.b(0x54);
        c.b(0x74);
        c.seg1(4, off, closer + 1);
    }

    // 13. 循环判断（70 kind=5，尾 kind=6 带条件）
    {
        const std::uint32_t off = c.pos();
        expected.loop_offset = off;
        expected.top_offsets.push_back(off);
        c.mark0(off);
        c.b(0x70);
        c.w32(5);
        for (int i = 0; i < 8; ++i) c.b(0);
        c.note("");
        c.b(0x36);
        c.value_double(5.0);
        c.b(0x01);
        c.mark0(c.pos());
        c.stmt6a(0, 0xFFFF);
        c.b(0x36);
        c.b(0x01);

        const std::uint32_t tail = c.pos();
        c.b(0x55);
        c.b(0x71);
        c.w32(6);
        for (int i = 0; i < 12; ++i) c.b(0);
        c.b(0x36);
        c.value_bool(0xFFFF);
        c.b(0x01);
        c.mark0(tail, 1);
        c.seg1(3, off, tail + 1);
    }

    // 14. 跳出循环（6A lib=0 idx=12）
    expected.top_offsets.push_back(c.pos());
    c.mark0(c.pos());
    c.stmt6a(12, 0);
    c.b(0x36);
    c.b(0x01);

    model::SupportLib library;
    library.short_name = "krnln";
    program.support_libs.push_back(library);

    model::Assembly assembly;
    assembly.tag = 0x09010001u;
    assembly.name = "程序集1";
    assembly.method_tags = {0x04010001u, 0x04010002u};
    program.assemblies.push_back(assembly);

    model::Method method;
    method.tag = 0x04010001u;
    method.owner = assembly.tag;
    method.name = "测试方法";
    method.return_type = 0x80000301u;
    method.params.vars.push_back(w9_make_variable(0x25010001u, "x"));
    method.locals.vars.push_back(w9_make_variable(0x25010002u, "y"));
    method.locals.vars.push_back(w9_make_variable(0x35010003u, "成员"));
    method.sections.data[0] = std::move(c.s0);
    method.sections.data[1] = std::move(c.s1);
    method.sections.data[2] = std::move(c.s2);
    method.sections.data[3] = std::move(c.s3);
    method.sections.data[4] = std::move(c.s4);
    method.sections.data[5] = std::move(c.code);
    program.methods.push_back(method);

    model::Method callee;
    callee.tag = 0x04010002u;
    callee.owner = assembly.tag;
    callee.name = "被调";
    program.methods.push_back(callee);
    return {};
}

Status test_w9_synthetic_seg5() {
    model::ProgramSegment model_program;
    W9Seg5Expected expected;
    if (auto status = build_w9_synthetic_seg5(model_program, expected);
        !status.ok()) {
        return status;
    }
    auto parsed = codec::parse_e(model_program, nullptr);
    if (!parsed.ok()) return parsed.status();
    const ast::Program& program = parsed.value();
    ++g_w9_stats.synthetic_methods;

    if (program.methods.size() != 2) {
        return fail("w9 synthetic seg5 method count mismatch");
    }
    const ast::Method& method = program.methods[0];
    const ast::Stmt* body = ast::stmt_at(program, method.body);
    if (body == nullptr || body->kind != ast::StmtKind::Block) {
        return fail("w9 synthetic seg5 body is not Block");
    }
    if (body->kids.count != expected.top_offsets.size()) {
        return fail("w9 synthetic seg5 top statement count mismatch: " +
                    std::to_string(body->kids.count));
    }
    const ast::StmtKind kinds[] = {
        ast::StmtKind::Empty,    ast::StmtKind::Assign,
        ast::StmtKind::Comment,  ast::StmtKind::CallStmt,
        ast::StmtKind::Assign,   ast::StmtKind::Assign,
        ast::StmtKind::Assign,    ast::StmtKind::CallStmt,
        ast::StmtKind::Continue,  ast::StmtKind::If,
        ast::StmtKind::IfTrue,    ast::StmtKind::Judge,
        ast::StmtKind::Loop,      ast::StmtKind::Break,
    };
    for (std::uint32_t i = 0; i < body->kids.count; ++i) {
        const ast::Stmt* stmt = ast::stmt_at(
            program, program.arena.stmt_children[body->kids.begin + i]);
        if (stmt == nullptr || stmt->kind != kinds[i]) {
            std::string detail = "w9 synthetic seg5 statement " +
                                 std::to_string(i) + " kind mismatch: actual=" +
                                 (stmt != nullptr
                                      ? ast::stmt_kind_name(stmt->kind)
                                      : "null") +
                                 " @" +
                                 (stmt != nullptr ? std::to_string(stmt->offset)
                                                  : "?");
            if (!program.diagnostics.empty()) {
                detail += " diag seg" +
                          std::to_string(program.diagnostics[0].segment) + " @" +
                          std::to_string(program.diagnostics[0].offset) + " " +
                          program.diagnostics[0].message;
            }
            return fail(detail);
        }
        if (stmt->offset != expected.top_offsets[i]) {
            return fail("w9 synthetic seg5 statement " + std::to_string(i) +
                        " offset mismatch: " + std::to_string(stmt->offset) +
                        " expected " + std::to_string(expected.top_offsets[i]));
        }
    }

    // 多值调用实参与值形态。
    const ast::Stmt* call = ast::stmt_at(
        program, program.arena.stmt_children[body->kids.begin + 3]);
    if (call == nullptr || call->kids.count != 8) {
        return fail("w9 synthetic seg5 call arg count mismatch");
    }
    const ast::Expr* text = ast::expr_at(
        program, program.arena.expr_children[call->kids.begin + 0]);
    if (text == nullptr || ast::string_at(program, text->text) != "hi") {
        return fail("w9 synthetic seg5 text literal mismatch");
    }
    const ast::Expr* boolean = ast::expr_at(
        program, program.arena.expr_children[call->kids.begin + 1]);
    if (boolean == nullptr || boolean->value != 0xFFFFu) {
        return fail("w9 synthetic seg5 bool literal mismatch");
    }
    const ast::Expr* constant = ast::expr_at(
        program, program.arena.expr_children[call->kids.begin + 2]);
    const ast::Ref* constant_ref =
        constant != nullptr ? ast::ref_at(program, constant->ref) : nullptr;
    if (constant_ref == nullptr || constant_ref->tag != 0x18010001u) {
        return fail("w9 synthetic seg5 constant ref mismatch");
    }
    const ast::Expr* libconst = ast::expr_at(
        program, program.arena.expr_children[call->kids.begin + 3]);
    if (libconst == nullptr || libconst->u32b != 0 ||
        libconst->ref == 0 || ast::ref_at(program, libconst->ref) == nullptr ||
        ast::ref_at(program, libconst->ref)->lib != 1) {
        return fail("w9 synthetic seg5 libconst mismatch");
    }
    const ast::Expr* typeenum = ast::expr_at(
        program, program.arena.expr_children[call->kids.begin + 4]);
    if (typeenum == nullptr || typeenum->u32b != 1 || typeenum->u32c != 6) {
        return fail("w9 synthetic seg5 typeenum mismatch");
    }
    const ast::Expr* subptr = ast::expr_at(
        program, program.arena.expr_children[call->kids.begin + 5]);
    const ast::Ref* subptr_ref =
        subptr != nullptr ? ast::ref_at(program, subptr->ref) : nullptr;
    if (subptr_ref == nullptr || subptr_ref->kind != ast::RefKind::SubPtr ||
        subptr_ref->tag != 0x04010001u) {
        return fail("w9 synthetic seg5 subptr mismatch");
    }
    const ast::Expr* array = ast::expr_at(
        program, program.arena.expr_children[call->kids.begin + 6]);
    if (array == nullptr || array->kind != ast::ExprKind::Array ||
        array->u8a != 0x20 || array->kids.count != 2) {
        return fail("w9 synthetic seg5 array mismatch");
    }
    const ast::Expr* member_index = ast::expr_at(
        program, program.arena.expr_children[call->kids.begin + 7]);
    if (member_index == nullptr ||
        member_index->kind != ast::ExprKind::Index ||
        member_index->u8a != static_cast<std::uint8_t>(ast::IndexKind::Const) ||
        member_index->u8b == 0 || member_index->u32a != 7) {
        return fail("w9 synthetic seg5 member/index mismatch");
    }

    // 二元、3A21 下标调用、3A21 成员调用。
    const ast::Stmt* binary_assign = ast::stmt_at(
        program, program.arena.stmt_children[body->kids.begin + 4]);
    const ast::Expr* binary =
        binary_assign != nullptr ? ast::expr_at(program, binary_assign->expr_b)
                                 : nullptr;
    if (binary == nullptr || binary->kind != ast::ExprKind::Binary ||
        binary->u16a != 19 || binary->kids.count != 2) {
        return fail("w9 synthetic seg5 binary mismatch");
    }
    const ast::Stmt* index_assign = ast::stmt_at(
        program, program.arena.stmt_children[body->kids.begin + 5]);
    const ast::Expr* index =
        index_assign != nullptr ? ast::expr_at(program, index_assign->expr_b)
                                : nullptr;
    if (index == nullptr || index->kind != ast::ExprKind::Index ||
        index->u8a != static_cast<std::uint8_t>(ast::IndexKind::Call) ||
        index->expr_b == 0) {
        return fail("w9 synthetic seg5 index-call mismatch");
    }
    const ast::Expr* inner_call = ast::expr_at(program, index->expr_b);
    if (inner_call == nullptr || inner_call->kind != ast::ExprKind::Binary) {
        return fail("w9 synthetic seg5 index-call inner operator mismatch");
    }
    const ast::Stmt* chain_assign = ast::stmt_at(
        program, program.arena.stmt_children[body->kids.begin + 6]);
    const ast::Expr* chain =
        chain_assign != nullptr ? ast::expr_at(program, chain_assign->expr_b)
                                : nullptr;
    const ast::NodeExtra* chain_extra =
        chain != nullptr ? ast::extra_at(program, chain->extra) : nullptr;
    const ast::Expr* chain_base =
        chain != nullptr ? ast::expr_at(program, chain->expr_a) : nullptr;
    if (chain == nullptr || chain->kind != ast::ExprKind::CallExpr ||
        chain_extra == nullptr ||
        chain_extra->call_kind !=
            static_cast<std::uint8_t>(ast::CallKind::ChainMember) ||
        chain_base == nullptr || chain_base->kind != ast::ExprKind::Member ||
        chain->kids.count != 1) {
        return fail("w9 synthetic seg5 chain-member mismatch");
    }

    // 块结构。
    const ast::Stmt* if_stmt = ast::stmt_at(
        program, program.arena.stmt_children[body->kids.begin + 9]);
    if (if_stmt == nullptr || if_stmt->kind != ast::StmtKind::If ||
        if_stmt->kids.count != 1 || if_stmt->kids2.count != 1 ||
        if_stmt->kids3.count != 1 || if_stmt->aux == ast::kNoOffset) {
        return fail("w9 synthetic seg5 if mismatch");
    }
    const ast::Stmt* iftrue = ast::stmt_at(
        program, program.arena.stmt_children[body->kids.begin + 10]);
    if (iftrue == nullptr || iftrue->kind != ast::StmtKind::IfTrue ||
        iftrue->kids2.count != 1 || iftrue->kids3.count != 0 ||
        iftrue->aux != ast::kNoOffset) {
        return fail("w9 synthetic seg5 iftrue mismatch");
    }
    const ast::Stmt* judge = ast::stmt_at(
        program, program.arena.stmt_children[body->kids.begin + 11]);
    if (judge == nullptr || judge->kind != ast::StmtKind::Judge ||
        judge->kids.count != 1 || judge->kids3.count != 1 ||
        judge->kids2.count != 2) {
        return fail("w9 synthetic seg5 judge mismatch");
    }
    const ast::Case& case0 = program.arena.cases[judge->kids2.begin];
    const ast::Case& case1 = program.arena.cases[judge->kids2.begin + 1];
    if (case0.is_default != 0 || case0.cond.count != 1 ||
        case0.body.count != 1 || case1.is_default == 0 ||
        case1.body.count != 1) {
        return fail("w9 synthetic seg5 judge cases mismatch");
    }
    const ast::Stmt* loop = ast::stmt_at(
        program, program.arena.stmt_children[body->kids.begin + 12]);
    if (loop == nullptr || loop->kind != ast::StmtKind::Loop ||
        loop->u16a != 5 || loop->u16b != 6 || loop->kids2.count != 1 ||
        loop->kids3.count != 1) {
        return fail("w9 synthetic seg5 loop mismatch");
    }
    const ast::Expr* tail_cond = ast::expr_at(
        program, program.arena.expr_children[loop->kids3.begin]);
    if (tail_cond == nullptr || tail_cond->value != 0xFFFFu) {
        return fail("w9 synthetic seg5 loop tail condition mismatch");
    }

    // W9c：11 = 到循环尾（Continue），12 = 跳出循环（Break）；Ref.tag 保留原值。
    const ast::Stmt* continue_stmt = ast::stmt_at(
        program, program.arena.stmt_children[body->kids.begin + 8]);
    const ast::Stmt* break_stmt = ast::stmt_at(
        program, program.arena.stmt_children[body->kids.begin + 13]);
    const ast::Ref* continue_ref =
        continue_stmt != nullptr ? ast::ref_at(program, continue_stmt->ref)
                                 : nullptr;
    const ast::Ref* break_ref =
        break_stmt != nullptr ? ast::ref_at(program, break_stmt->ref) : nullptr;
    if (continue_stmt == nullptr ||
        continue_stmt->kind != ast::StmtKind::Continue ||
        continue_ref == nullptr || continue_ref->tag != 11) {
        return fail("w9c synthetic idx=11 不是 Continue");
    }
    if (break_stmt == nullptr || break_stmt->kind != ast::StmtKind::Break ||
        break_ref == nullptr || break_ref->tag != 12) {
        return fail("w9c synthetic idx=12 不是 Break");
    }

    // 六段 100% 消费，且 MethodExtra 长度与原始段一致。
    for (std::size_t i = 0; i < 5; ++i) {
        if (program.registry.entries[i] != program.registry.consumed[i] ||
            program.registry.entries[i] == 0) {
            return fail("w9 synthetic seg5 registry mismatch at seg" +
                        std::to_string(i));
        }
    }
    if (method.extra.seg0.count * 4 !=
            model_program.methods[0].sections.data[0].size() ||
        method.extra.seg1.count * 9 !=
            model_program.methods[0].sections.data[1].size() ||
        method.extra.seg2.count * 4 !=
            model_program.methods[0].sections.data[2].size() ||
        method.extra.seg3.count * 4 !=
            model_program.methods[0].sections.data[3].size() ||
        method.extra.seg4.count * 4 !=
            model_program.methods[0].sections.data[4].size()) {
        return fail("w9 synthetic seg5 MethodExtra ranges mismatch");
    }

    ast::ValidateOptions options;
    options.require_bound = true;
    if (auto status = ast::validate(program, options); !status.ok()) {
        return fail("w9 synthetic seg5 validate: " + status.to_string());
    }
    return {};
}

// R23-4：0x23 类型枚举的原始元素字段必须原样保留。ECL 对“元素 0”写
// raw=1；旧实现把 raw 0/1 都归一成 u32c=0，emit_e 又按“非 0 才 +1”写
// 回 0，导致 `其他杂项模块.e` 的 emit-e 在方法 seg5 差 1 字节（数据校验
// 与段头校验级联差 3 字节）。这里用合成记录 raw=1 验证 AST 原值与回环。
Status test_r23_typeenum_raw_element() {
    model::ProgramSegment model_program;
    W9Seg5Expected expected;
    if (auto status = build_w9_synthetic_seg5(model_program, expected, 1);
        !status.ok()) {
        return status;
    }
    auto parsed = codec::parse_e(model_program, nullptr);
    if (!parsed.ok()) return parsed.status();
    const ast::Program& program = parsed.value();
    bool found = false;
    for (const ast::Expr& expr : program.arena.exprs) {
        if (expr.kind != ast::ExprKind::Literal ||
            static_cast<ast::LitKind>(expr.lit_kind) !=
                ast::LitKind::TypeEnum) {
            continue;
        }
        found = true;
        if (expr.u32c != 1) {
            return fail("r23 typeenum: u32c=" +
                        std::to_string(expr.u32c) + "（raw=1 应保留为 1）");
        }
    }
    if (!found) return fail("r23 typeenum: 未解析出 TypeEnum 节点");
    if (program.methods.empty()) return fail("r23 typeenum: 无方法");
    auto emitted = codec::emit_method_code(program, program.methods[0]);
    if (!emitted.ok()) return emitted.status();
    if (emitted.value().seg5 != model_program.methods[0].sections.data[5]) {
        return fail("r23 typeenum: raw=1 的 seg5 未逐字节回环");
    }
    return {};
}

Status test_w9_error_recovery() {
    model::ProgramSegment program;
    model::SupportLib library;
    library.short_name = "krnln";
    program.support_libs.push_back(library);
    model::Assembly assembly;
    assembly.tag = 0x09010001u;
    assembly.name = "程序集1";
    program.assemblies.push_back(assembly);

    auto add_method = [&](std::uint32_t tag, std::string_view name,
                          W9Code& code) {
        model::Method method;
        method.tag = tag;
        method.owner = assembly.tag;
        method.name = std::string(name);
        method.sections.data[0] = std::move(code.s0);
        method.sections.data[5] = std::move(code.code);
        program.methods.push_back(method);
    };

    W9Code bad_byte;
    bad_byte.b(0xFF);
    bad_byte.mark0(1);
    bad_byte.stmt6a(0, 0xFFFF);
    bad_byte.b(0x36);
    bad_byte.b(0x01);
    add_method(0x04010010u, "坏字节", bad_byte);

    W9Code truncated;
    truncated.mark0(0);
    truncated.stmt6a(52, 0);
    truncated.b(0x36);
    truncated.b(0x1D);
    truncated.b(0x38);
    truncated.w32(0x25010001u);
    add_method(0x04010011u, "截断", truncated);

    W9Code bad_value;
    bad_value.mark0(0);
    bad_value.stmt6a(100, 0);
    bad_value.b(0x36);
    bad_value.b(0xFF);
    bad_value.b(0x01);
    add_method(0x04010012u, "坏值", bad_value);

    auto parsed = codec::parse_e(program, nullptr);
    if (!parsed.ok()) return parsed.status();
    const ast::Program& ast_program = parsed.value();
    if (ast_program.methods.size() != 3) {
        return fail("w9 recovery method count mismatch");
    }
    const ast::Stats stats = ast::compute_stats(ast_program);
    if (stats.unknown == 0 || stats.diagnostics == 0) {
        return fail("w9 recovery did not produce Raw nodes/diagnostics");
    }
    if (stats.raw_stmts < 2 || stats.raw_exprs < 1) {
        return fail("w9 recovery raw node kinds mismatch");
    }
    const ast::Stmt* body = ast::stmt_at(ast_program, ast_program.methods[0].body);
    if (body == nullptr || body->kids.count != 2) {
        return fail("w9 recovery bad-byte body mismatch");
    }
    const ast::Stmt* raw = ast::stmt_at(
        ast_program, ast_program.arena.stmt_children[body->kids.begin]);
    const ast::Stmt* empty = ast::stmt_at(
        ast_program, ast_program.arena.stmt_children[body->kids.begin + 1]);
    if (raw == nullptr || raw->kind != ast::StmtKind::RawStmt ||
        raw->kids.count != 1 || empty == nullptr ||
        empty->kind != ast::StmtKind::Empty) {
        return fail("w9 recovery did not resync to next seg0");
    }
    const ast::Stmt* call_body =
        ast::stmt_at(ast_program, ast_program.methods[2].body);
    if (call_body == nullptr || call_body->kids.count != 1) {
        return fail("w9 recovery bad-value body mismatch");
    }
    const ast::Stmt* call = ast::stmt_at(
        ast_program, ast_program.arena.stmt_children[call_body->kids.begin]);
    if (call == nullptr || call->kind != ast::StmtKind::CallStmt ||
        call->kids.count != 1) {
        return fail("w9 recovery bad-value call mismatch");
    }
    const ast::Expr* raw_expr = ast::expr_at(
        ast_program, ast_program.arena.expr_children[call->kids.begin]);
    if (raw_expr == nullptr || raw_expr->kind != ast::ExprKind::RawExpr) {
        return fail("w9 recovery bad value is not RawExpr");
    }
    g_w9_stats.recovery_diagnostics += stats.diagnostics;
    ast::ValidateOptions options;
    options.require_bound = true;
    if (auto status = ast::validate(ast_program, options); !status.ok()) {
        return fail("w9 recovery AST validate: " + status.to_string());
    }
    return {};
}

// W9b：flags=0x40 文本代码行（短行/中文行/长行）+ 后续正常语句。
Status test_w9b_text_code_lines() {
    model::ProgramSegment program;
    model::SupportLib library;
    library.short_name = "krnln";
    program.support_libs.push_back(library);
    model::Assembly assembly;
    assembly.tag = 0x09010001u;
    assembly.name = "程序集1";
    program.assemblies.push_back(assembly);

    W9Code c;
    const auto add_text_line = [&c](std::string_view utf8) {
        auto gbk = common::utf8_to_gbk(utf8);
        const std::string payload = gbk.ok() ? gbk.take() : std::string(utf8);
        c.mark0(c.pos());
        c.b(0x6A);
        c.w32(0);
        c.w16(0xFFFF);
        c.w16(0x0040);
        c.w32(static_cast<std::uint32_t>(payload.size() + 1));
        for (const char ch : payload) {
            c.b(static_cast<std::uint8_t>(ch));
        }
        c.b(0);
        c.w32(0);
        c.b(0x36);
        c.b(0x01);
    };
    const std::string long_line = std::string(300, 'a') + "长行";
    add_text_line("x");
    add_text_line("中文行");
    add_text_line(long_line);
    // 后续两条正常语句：短文本行不得吞掉它们。
    c.mark0(c.pos());
    c.stmt6a(0, 0xFFFF);
    c.b(0x36);
    c.b(0x01);
    c.mark0(c.pos());
    c.stmt6a(13, 0);
    c.b(0x36);
    c.b(0x01);

    model::Method method;
    method.tag = 0x04010001u;
    method.owner = assembly.tag;
    method.name = "文本行";
    method.return_type = 0x80000301u;
    method.sections.data[0] = std::move(c.s0);
    method.sections.data[5] = std::move(c.code);
    const std::vector<std::uint8_t> expected_seg5 = method.sections.data[5];
    const std::vector<std::uint8_t> expected_seg0 = method.sections.data[0];
    program.methods.push_back(method);

    auto parsed = codec::parse_e(program, nullptr);
    if (!parsed.ok()) return parsed.status();
    const ast::Program& ast_program = parsed.value();
    if (!ast_program.diagnostics.empty()) {
        return fail("w9b 文本代码行产生了诊断 @" +
                    std::to_string(ast_program.diagnostics[0].offset) + ": " +
                    ast_program.diagnostics[0].message);
    }
    const ast::Stmt* body =
        ast::stmt_at(ast_program, ast_program.methods[0].body);
    if (body == nullptr || body->kids.count != 5) {
        return fail("w9b 语句数不符（短行吞掉后续语句）: " +
                    std::to_string(body != nullptr ? body->kids.count : 0));
    }
    const std::string_view expected_text[3] = {"x", "中文行", long_line};
    for (std::uint32_t i = 0; i < 3; ++i) {
        const ast::Stmt* stmt = ast::stmt_at(
            ast_program, ast_program.arena.stmt_children[body->kids.begin + i]);
        if (stmt == nullptr || stmt->kind != ast::StmtKind::TextCode) {
            return fail("w9b 第 " + std::to_string(i) + " 条不是 TextCode");
        }
        if (ast::string_at(ast_program, stmt->text) != expected_text[i]) {
            return fail("w9b 第 " + std::to_string(i) + " 条文本不符");
        }
        if (stmt->kids.count == 0) {
            return fail("w9b TextCode 缺少原始字节 blob");
        }
    }
    const ast::Stmt* empty = ast::stmt_at(
        ast_program, ast_program.arena.stmt_children[body->kids.begin + 3]);
    const ast::Stmt* ret = ast::stmt_at(
        ast_program, ast_program.arena.stmt_children[body->kids.begin + 4]);
    if (empty == nullptr || empty->kind != ast::StmtKind::Empty ||
        ret == nullptr || ret->kind != ast::StmtKind::Return) {
        return fail("w9b 文本行后的正常语句种类不符");
    }
    if (ast_program.registry.entries[0] != 5 ||
        ast_program.registry.consumed[0] != 5) {
        return fail("w9b 段 0 未全部消费: " +
                    std::to_string(ast_program.registry.consumed[0]) + "/" +
                    std::to_string(ast_program.registry.entries[0]));
    }

    codec::EmitMethodReport report;
    auto emitted = codec::emit_method_code(ast_program, ast_program.methods[0],
                                           &report);
    if (!emitted.ok()) return emitted.status();
    if (emitted.value().seg5 != expected_seg5) {
        return fail("w9b parse_e → emit_e seg5 未逐字节回环");
    }
    if (emitted.value().seg0 != expected_seg0) {
        return fail("w9b parse_e → emit_e seg0 未逐字节回环");
    }
    if (!report.registry_identical || !report.code_len_matches) {
        return fail("w9b emit 报告不一致: " + report.detail);
    }
    ++g_w9_stats.synthetic_methods;
    return {};
}

// W9b：旧 t2e 文本行布局（reserved u32@+9、len@+13、text@+17）。
// parse_e 必须把两种布局都识别为 TextCode，且逐字节回环。
Status test_w9b_legacy_text_code() {
    model::ProgramSegment program;
    model::SupportLib library;
    library.short_name = "krnln";
    program.support_libs.push_back(library);
    model::Assembly assembly;
    assembly.tag = 0x09010001u;
    assembly.name = "程序集1";
    program.assemblies.push_back(assembly);

    W9Code c;
    const auto add_legacy_text_line = [&c](std::string_view utf8) {
        auto gbk = common::utf8_to_gbk(utf8);
        const std::string payload = gbk.ok() ? gbk.take() : std::string(utf8);
        c.mark0(c.pos());
        c.b(0x6A);
        c.w32(0);
        c.w16(0xFFFF);
        c.w16(0x0040);
        c.w32(0);  // 旧布局：保留 u32
        c.w32(static_cast<std::uint32_t>(payload.size() + 1));
        for (const char ch : payload) {
            c.b(static_cast<std::uint8_t>(ch));
        }
        c.b(0);
        c.w32(0);
        c.b(0x36);
        c.b(0x01);
    };
    const std::string long_line = std::string(300, 'a') + "长行";
    add_legacy_text_line("x");
    add_legacy_text_line("中文行");
    add_legacy_text_line(long_line);
    // 后续正常语句：旧布局行不得吞掉它们。
    c.mark0(c.pos());
    c.stmt6a(13, 0);
    c.b(0x36);
    c.b(0x01);

    model::Method method;
    method.tag = 0x04010001u;
    method.owner = assembly.tag;
    method.name = "旧文本行";
    method.return_type = 0x80000301u;
    method.sections.data[0] = std::move(c.s0);
    method.sections.data[5] = std::move(c.code);
    const std::vector<std::uint8_t> expected_seg5 = method.sections.data[5];
    const std::vector<std::uint8_t> expected_seg0 = method.sections.data[0];
    program.methods.push_back(method);

    auto parsed = codec::parse_e(program, nullptr);
    if (!parsed.ok()) return parsed.status();
    const ast::Program& ast_program = parsed.value();
    if (!ast_program.diagnostics.empty()) {
        return fail("w9b legacy 文本代码行产生了诊断 @" +
                    std::to_string(ast_program.diagnostics[0].offset) + ": " +
                    ast_program.diagnostics[0].message);
    }
    const ast::Stmt* body =
        ast::stmt_at(ast_program, ast_program.methods[0].body);
    if (body == nullptr || body->kids.count != 4) {
        return fail("w9b legacy 语句数不符: " +
                    std::to_string(body != nullptr ? body->kids.count : 0));
    }
    const std::string_view expected_text[3] = {"x", "中文行", long_line};
    for (std::uint32_t i = 0; i < 3; ++i) {
        const ast::Stmt* stmt = ast::stmt_at(
            ast_program, ast_program.arena.stmt_children[body->kids.begin + i]);
        if (stmt == nullptr || stmt->kind != ast::StmtKind::TextCode) {
            return fail("w9b legacy 第 " + std::to_string(i) +
                        " 条不是 TextCode");
        }
        if (ast::string_at(ast_program, stmt->text) != expected_text[i]) {
            return fail("w9b legacy 第 " + std::to_string(i) + " 条文本不符");
        }
    }
    const ast::Stmt* ret = ast::stmt_at(
        ast_program, ast_program.arena.stmt_children[body->kids.begin + 3]);
    if (ret == nullptr || ret->kind != ast::StmtKind::Return) {
        return fail("w9b legacy 旧布局行后的正常语句种类不符");
    }
    if (ast_program.registry.entries[0] != 4 ||
        ast_program.registry.consumed[0] != 4) {
        return fail("w9b legacy 段 0 未全部消费: " +
                    std::to_string(ast_program.registry.consumed[0]) + "/" +
                    std::to_string(ast_program.registry.entries[0]));
    }

    codec::EmitMethodReport report;
    auto emitted = codec::emit_method_code(ast_program, ast_program.methods[0],
                                           &report);
    if (!emitted.ok()) return emitted.status();
    if (emitted.value().seg5 != expected_seg5) {
        return fail("w9b legacy parse_e → emit_e seg5 未逐字节回环");
    }
    if (emitted.value().seg0 != expected_seg0) {
        return fail("w9b legacy parse_e → emit_e seg0 未逐字节回环");
    }
    if (!report.registry_identical || !report.code_len_matches) {
        return fail("w9b legacy emit 报告不一致: " + report.detail);
    }
    return {};
}

Status build_w9_cli_program(std::vector<std::uint8_t>& out) {
    common::ByteWriter writer;
    writer.write_u32(0x0001002Bu);
    writer.write_u32(model::kProgramSegmentMagic);
    writer.write_u32(4);
    writer.write_u32(201);
    writer.write_u32(2);
    writer.write_u16(1);
    writer.write_u32(2);
    writer.write_u16(1);
    writer.write_u16(1);
    if (auto status = write_gbk_lenstr(
            writer, "krnln\rd09f2340818511d396f6aaf844c7e325\r5\r7\r系统核心支持库");
        !status.ok()) {
        return status;
    }
    writer.write_u32(0);
    writer.write_u32(0);
    writer.write_u32(0);
    writer.write_u32(0);

    writer.write_u32(8);
    writer.write_u32(0x09010001u);
    writer.write_u32(0);
    writer.write_u32(0);  // attr
    writer.write_u32(0);  // base
    if (auto status = write_gbk_lenstr(writer, "程序集1"); !status.ok()) {
        return status;
    }
    if (auto status = write_gbk_lenstr(writer, ""); !status.ok()) return status;
    writer.write_u32(4);
    writer.write_u32(0x04010001u);
    writer.write_u32(0);  // 成员表 n
    writer.write_u32(0);  // 成员表 size

    writer.write_u32(8);
    writer.write_u32(0x04010001u);
    writer.write_u32(0);
    writer.write_u32(0x09010001u);  // owner
    writer.write_u32(0);            // attr
    writer.write_u32(0x80000301u);  // ret
    if (auto status = write_gbk_lenstr(writer, "测试方法"); !status.ok()) {
        return status;
    }
    if (auto status = write_gbk_lenstr(writer, ""); !status.ok()) return status;
    writer.write_u32(0);  // locals n
    writer.write_u32(0);  // locals size
    writer.write_u32(0);  // params n
    writer.write_u32(0);  // params size
    for (int i = 0; i < 6; ++i) writer.write_u32(0);  // 六段全空
    writer.write_u32(0);  // globals n
    writer.write_u32(0);  // globals size
    writer.write_u32(0);  // types
    writer.write_u32(0);  // dlls
    for (std::size_t i = 0; i < model::kProgramTrailingSize; ++i) {
        writer.write_u8(0);
    }
    out = writer.take();
    return {};
}

Status test_w9_cli_ast() {
    std::vector<std::uint8_t> program_payload;
    if (auto status = build_w9_cli_program(program_payload); !status.ok()) {
        return status;
    }
    std::vector<SynthSegment> segments;
    segments.push_back({model::kProgramSegmentTypeTag, "程序", 1, 0,
                        std::move(program_payload)});
    std::vector<std::uint8_t> file_bytes;
    if (auto status = build_synthetic_container(segments, file_bytes);
        !status.ok()) {
        return status;
    }
    TempFileGuard input(unique_temp_file("ecxx_w9_cli_"));
    if (auto status = common::write_all(input.path(), file_bytes); !status.ok()) {
        return status;
    }

    auto stats = run_cli({"ast", "--stats", input.path()});
    if (stats.code != 0) {
        return fail("w9 ast --stats exit " + std::to_string(stats.code) + ": " +
                    stats.err);
    }
    if (stats.out.find("methods=1") == std::string::npos ||
        stats.out.find("unknown=0") == std::string::npos ||
        stats.out.find("seg0=0/0") == std::string::npos) {
        return fail("w9 ast --stats summary mismatch: " + stats.out);
    }
    auto tree = run_cli({"ast", "--tag", "0x04010001", "--format=tree",
                         input.path()});
    if (tree.code != 0 ||
        tree.out.find("Method 测试方法") == std::string::npos) {
        return fail("w9 ast --tag tree mismatch: " + tree.err);
    }
    auto dot = run_cli({"ast", "--tag", "0x04010001", "--format=dot",
                        input.path()});
    if (dot.code != 0 ||
        dot.out.find("digraph ecxx_ast") == std::string::npos) {
        return fail("w9 ast --format=dot mismatch");
    }
    auto json = run_cli(
        {"ast", "--assembly", "程序集1", "--method", "测试方法",
         "--format=json", input.path()});
    if (json.code != 0 ||
        json.out.find("\"name\": \"测试方法\"") == std::string::npos ||
        json.out.find("\"body\":") == std::string::npos) {
        return fail("w9 ast --format=json mismatch: " + json.err + json.out);
    }
    auto usage = run_cli({"ast"});
    if (usage.code != 2) return fail("w9 ast missing path exit is not 2");
    auto bad_format = run_cli({"ast", "--format=bad", input.path()});
    if (bad_format.code != 2) {
        return fail("w9 ast bad format exit is not 2");
    }
    auto bad_tag = run_cli({"ast", "--tag", "zzz", input.path()});
    if (bad_tag.code != 2) return fail("w9 ast bad tag exit is not 2");
    auto missing = run_cli({"ast", input.path() + ".missing"});
    if (missing.code != 3) return fail("w9 ast missing file exit is not 3");
    auto unknown_tag = run_cli({"ast", "--tag", "0x12345678", input.path()});
    if (unknown_tag.code != 3) {
        return fail("w9 ast unknown tag exit is not 3");
    }
    auto method_without_assembly =
        run_cli({"ast", "--method", "测试方法", input.path()});
    if (method_without_assembly.code != 2) {
        return fail("w9 ast --method without --assembly exit is not 2");
    }
    return {};
}

Status w9_parse_path(const std::string& path, ast::Program& program,
                     double& parse_ms, std::size_t& file_size,
                     std::vector<std::size_t>* assembly_members = nullptr) {
    auto bytes = common::read_all(path);
    if (!bytes.ok()) return bytes.status();
    file_size = bytes.value().size();
    container::Container container;
    if (auto status = container.parse_buffer(bytes.take()); !status.ok()) {
        return status;
    }
    std::size_t program_index = container.segment_count();
    std::size_t resource_index = container.segment_count();
    for (std::size_t i = 0; i < container.segment_count(); ++i) {
        if (container.segments()[i].type_tag == model::kProgramSegmentTypeTag) {
            program_index = i;
        } else if (container.segments()[i].type_tag ==
                   model::kResourceSegmentTypeTag) {
            resource_index = i;
        }
    }
    if (program_index == container.segment_count()) {
        return fail("w9 probe: no program segment: " + path);
    }
    auto program_model = model::ProgramSegment::parse(
        container.data(program_index));
    if (!program_model.ok()) return program_model.status();
    if (assembly_members != nullptr) {
        assembly_members->clear();
        assembly_members->reserve(program_model.value().assemblies.size());
        for (const model::Assembly& assembly : program_model.value().assemblies) {
            assembly_members->push_back(assembly.members.vars.size());
        }
    }
    model::ResourceSegment resource_model;
    const model::ResourceSegment* resource = nullptr;
    if (resource_index != container.segment_count()) {
        auto parsed_resource =
            model::ResourceSegment::parse(container.data(resource_index));
        if (!parsed_resource.ok()) return parsed_resource.status();
        resource_model = parsed_resource.take();
        resource = &resource_model;
    }
    const auto start = BenchClock::now();
    auto parsed = codec::parse_e(program_model.value(), resource);
    parse_ms = elapsed_ms(start, BenchClock::now());
    if (!parsed.ok()) return parsed.status();
    program = parsed.take();
    return {};
}

Status test_w9_probe_set() {
    struct Probe {
        const char* relative;
        const char* name;
    };
    const Probe probes[] = {
        {"test2/console.e", "console.e"},
        {"test2/dll.e", "dll.e"},
        {"test2/ec.e", "ec.e"},
        {"test2/epk.e", "epk.e"},
        {"test2/test1.e", "test1.e"},
        {"test2/test2.e", "test2.e"},
        {"test2/test3.e", "test3.e"},
        {"test2/test4.e", "test4.e"},
        {"test2/test5.e", "test5.e"},
        {"test/edge.e", "edge.e"},
        {"test/edge配置.e", "edge配置.e"},
        {"test/zyHashTable.e", "zyHashTable.e"},
        {"test3/客户端自用版本 - 关检融合版_.e", "客户端自用版本 - 关检融合版_.e"},
        {"test3/接单系统 - 报文版 - 模块化.e", "接单系统 - 报文版 - 模块化.e"},
    };
    std::vector<std::string> roots;
    const std::string desktop = w9_desktop_root();
    if (!desktop.empty()) roots.push_back(desktop);
    roots.push_back("..");
    std::string root;
    for (const std::string& candidate : roots) {
        const std::string first =
            common::path_join(common::path_join(candidate, "test2"), "console.e");
        if (common::path_exists(first)) {
            root = candidate;
            break;
        }
    }
    if (root.empty()) {
        return {};  // 外部样本不可用：跳过探针集。
    }

    ast::Stats total;
    std::size_t found = 0;
    double largest_ms = 0.0;
    std::size_t largest_bytes = 0;
    std::size_t largest_arena = 0;
    for (const Probe& probe : probes) {
        const std::string path = common::path_join(root, probe.relative);
        if (!common::path_exists(path)) continue;
        ast::Program program;
        double parse_ms = 0.0;
        std::size_t file_size = 0;
        std::vector<std::size_t> model_members;
        if (auto status = w9_parse_path(path, program, parse_ms, file_size,
                                        &model_members);
            !status.ok()) {
            return fail(std::string("w9 probe ") + probe.name + ": " +
                        status.to_string());
        }
        ++found;
        w9_accumulate(total, program);
        const ast::Stats stats = ast::compute_stats(program);
        if (stats.unknown != 0) {
            return fail(std::string("w9 probe ") + probe.name +
                        ": unknown nodes " + std::to_string(stats.unknown));
        }

        // W9c：程序集成员必须进入 AST 且与 model 计数一致。
        if (program.assemblies.size() != model_members.size()) {
            return fail(std::string("w9c probe ") + probe.name +
                        ": assembly count mismatch");
        }
        std::size_t file_members = 0;
        for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
            const ast::Assembly& assembly = program.assemblies[i];
            if (assembly.members.count != model_members[i] ||
                assembly.members.end() > program.vars.size()) {
                return fail(std::string("w9c probe ") + probe.name +
                            ": assembly members mismatch at " +
                            std::to_string(i) + " ast=" +
                            std::to_string(assembly.members.count) +
                            " model=" + std::to_string(model_members[i]));
            }
            file_members += assembly.members.count;
        }

        // W9c：idx 11=Continue、idx 12=Break，Ref.tag 保留原值。
        std::size_t continue_count = 0;
        std::size_t break_count = 0;
        for (const ast::Stmt& stmt : program.arena.stmts) {
            if (stmt.kind == ast::StmtKind::Continue) {
                const ast::Ref* ref = ast::ref_at(program, stmt.ref);
                if (ref == nullptr || ref->tag != 11) {
                    return fail(std::string("w9c probe ") + probe.name +
                                ": Continue 的 Ref.tag 不是 11");
                }
                ++continue_count;
            } else if (stmt.kind == ast::StmtKind::Break) {
                const ast::Ref* ref = ast::ref_at(program, stmt.ref);
                if (ref == nullptr || ref->tag != 12) {
                    return fail(std::string("w9c probe ") + probe.name +
                                ": Break 的 Ref.tag 不是 12");
                }
                ++break_count;
            }
        }
        std::size_t flag_blocks = 0;
        for (const ast::NodeExtra& extra : program.arena.extras) {
            if (extra.block_flags == 0x200000u) ++flag_blocks;
        }
        if (std::string_view(probe.name) == "edge.e") {
            if (file_members == 0) {
                return fail("w9c probe edge.e: 程序集成员数为 0");
            }
            if (continue_count == 0 || break_count == 0) {
                return fail("w9c probe edge.e: 缺少 idx 11/12 节点");
            }
            if (flag_blocks == 0) {
                return fail("w9c probe edge.e: 未保留 0x200000 块 flags");
            }
        }
        for (std::size_t i = 0; i < 5; ++i) {
            if (stats.seg_consumed[i] != stats.seg_entries[i]) {
                return fail(std::string("w9 probe ") + probe.name +
                            ": registry not fully consumed at seg" +
                            std::to_string(i));
            }
        }
        if (file_size > largest_bytes) {
            largest_bytes = file_size;
            largest_ms = parse_ms;
            largest_arena = stats.arena_bytes;
        }
    }
    g_w9_stats.probe_files = found;
    g_w9_stats.probe_methods = total.methods;
    g_w9_stats.probe_nodes = total.nodes;
    g_w9_stats.probe_r6_nodes = total.r6_nodes;
    g_w9_stats.probe_refs = total.refs;
    g_w9_stats.probe_unknown = total.unknown;
    g_w9_stats.probe_entries = 0;
    g_w9_stats.probe_consumed = 0;
    for (std::size_t i = 0; i < 5; ++i) {
        g_w9_stats.probe_entries += total.seg_entries[i];
        g_w9_stats.probe_consumed += total.seg_consumed[i];
    }
    g_w9_stats.probe_arena = largest_arena;
    g_w9_stats.probe_bytes = largest_bytes;
    g_w9_stats.probe_parse_ms = largest_ms;

    if (found == std::size(probes)) {
        if (total.methods != 12280) {
            return fail("w9 probe method total mismatch: " +
                        std::to_string(total.methods));
        }
        if (total.r6_nodes != 219439) {
            return fail("w9 probe R6 node total mismatch: " +
                        std::to_string(total.r6_nodes));
        }
        if (total.unknown != 0) {
            return fail("w9 probe unknown nodes: " +
                        std::to_string(total.unknown));
        }
        for (std::size_t i = 0; i < 5; ++i) {
            if (total.seg_consumed[i] != total.seg_entries[i]) {
                return fail("w9 probe registry mismatch at seg" +
                            std::to_string(i));
            }
        }
    }
    if (largest_bytes > 0 && largest_ms > 500.0) {
        return fail("w9 probe parse_e exceeds 500ms: " +
                    std::to_string(largest_ms));
    }
    if (largest_bytes > 0 && largest_arena > largest_bytes * 20) {
        return fail("w9 probe arena estimate exceeds input*20");
    }
    return {};
}

double bench_w9_parse_3_8m(std::size_t& methods, std::size_t& nodes,
                          std::size_t& r6_nodes, std::size_t& refs,
                          std::size_t& entries, std::size_t& consumed,
                          std::size_t& input_bytes, std::size_t& arena_bytes) {
    if (g_w9_stats.probe_files != 0) {
        methods = 1;
        nodes = g_w9_stats.probe_nodes;
        r6_nodes = g_w9_stats.probe_r6_nodes;
        refs = g_w9_stats.probe_refs;
        entries = g_w9_stats.probe_entries;
        consumed = g_w9_stats.probe_consumed;
        input_bytes = g_w9_stats.probe_bytes;
        arena_bytes = g_w9_stats.probe_arena;
        return g_w9_stats.probe_parse_ms;
    }
    // 无外部样本：合成 3.8MB 段 5（19B 空语句），验证线性解析。
    constexpr std::size_t kTarget = 3800000;
    W9Code code;
    code.code.reserve(kTarget + 32);
    code.s0.reserve(kTarget / 19 * 4 + 16);
    const std::uint8_t pattern[19] = {0x6A, 0, 0, 0,    0,    0xFF, 0xFF, 0,
                                      0,    0, 0, 0,    0,    0,    0,    0,
                                      0x36, 1, 0};
    while (code.code.size() + sizeof(pattern) <= kTarget) {
        code.mark0(code.pos());
        code.code.insert(code.code.end(), std::begin(pattern),
                         std::end(pattern));
    }
    model::ProgramSegment program;
    model::SupportLib library;
    library.short_name = "krnln";
    program.support_libs.push_back(library);
    model::Assembly assembly;
    assembly.tag = 0x09010001u;
    assembly.name = "程序集1";
    program.assemblies.push_back(assembly);
    model::Method method;
    method.tag = 0x04010001u;
    method.owner = assembly.tag;
    method.name = "基准";
    method.sections.data[0] = std::move(code.s0);
    method.sections.data[5] = std::move(code.code);
    input_bytes = method.sections.data[5].size();
    program.methods.push_back(std::move(method));

    const auto start = BenchClock::now();
    auto parsed = codec::parse_e(program, nullptr);
    const double milliseconds = elapsed_ms(start, BenchClock::now());
    if (!parsed.ok()) return -1.0;
    const ast::Stats stats = ast::compute_stats(parsed.value());
    methods = stats.methods;
    nodes = stats.nodes;
    r6_nodes = stats.r6_nodes;
    refs = stats.refs;
    entries = 0;
    consumed = 0;
    for (std::size_t i = 0; i < 5; ++i) {
        entries += stats.seg_entries[i];
        consumed += stats.seg_consumed[i];
    }
    arena_bytes = stats.arena_bytes;
    if (stats.unknown != 0 || entries != consumed) return -1.0;
    return milliseconds;
}

Status test_w9_bench() {
    const double milliseconds = bench_w9_parse_3_8m(
        g_w9_stats.bench_methods, g_w9_stats.bench_nodes,
        g_w9_stats.bench_r6_nodes, g_w9_stats.bench_refs,
        g_w9_stats.bench_entries, g_w9_stats.bench_consumed,
        g_w9_stats.bench_bytes, g_w9_stats.bench_arena);
    if (milliseconds < 0.0) return fail("w9 bench parse_e failed");
    g_w9_stats.bench_ms = milliseconds;
    if (milliseconds > 500.0) {
        return fail("w9 bench parse_e exceeds 500ms: " +
                    std::to_string(milliseconds));
    }
    if (g_w9_stats.bench_bytes != 0 &&
        g_w9_stats.bench_arena > g_w9_stats.bench_bytes * 20) {
        return fail("w9 bench arena estimate exceeds input*20");
    }
    return {};
}

// 回归（W9c）：空文本字面量（LitKind::Text 且 text==0）在段 5 必须写
// 「长度含末尾 NUL」，即 1A 01 00 00 00 00；非空文本 "a" 仍为
// 1A 02 00 00 00 61 00。
Status test_w9c_empty_text_literal() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);

    ast::Ref callee;
    callee.tag = 0x04010001u;
    callee.kind = ast::RefKind::Method;
    callee.bound = 1;
    callee.name = builder.intern("测试命令");
    const ast::RefId callee_id = builder.add_ref(callee);

    ast::Expr empty;
    empty.kind = ast::ExprKind::Literal;
    empty.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Text);
    empty.offset = 0;  // text=0 且 kids 空：源码里的空文本字面量
    const ast::ExprId empty_id = builder.add_expr(empty);

    ast::Expr one;
    one.kind = ast::ExprKind::Literal;
    one.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Text);
    one.offset = 6;
    one.text = builder.intern("a");
    const ast::ExprId one_id = builder.add_expr(one);

    const std::array<ast::ExprId, 2> args = {empty_id, one_id};
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.offset = 0;
    call.ref = callee_id;
    call.kids = builder.add_expr_children(args);
    const ast::StmtId call_id = builder.add_stmt(call);

    const std::array<ast::StmtId, 1> body_stmts = {call_id};
    ast::NodeExtra body_extra;
    body_extra.end_offset = 20;
    ast::Stmt body;
    body.kind = ast::StmtKind::Block;
    body.offset = 0;
    body.kids = builder.add_stmt_children(body_stmts);
    body.extra = builder.add_extra(body_extra);
    const ast::StmtId body_id = builder.add_stmt(body);

    ast::Method method;
    method.name = builder.intern("空文本回归");
    method.tag = 0x04010001u;
    method.owner = 0x09010001u;
    method.ret_type = 0x80000301u;
    method.body = body_id;
    method.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(method);

    ast::Assembly assembly;
    assembly.name = builder.intern("程序集1");
    assembly.tag = 0x09010001u;
    assembly.methods = {0, 1};
    program.assemblies.push_back(assembly);

    auto emitted = codec::emit_method_code(program, program.methods[0]);
    if (!emitted.ok()) return emitted.status();
    const std::vector<std::uint8_t>& seg5 = emitted.value().seg5;

    const auto contains = [&seg5](const std::vector<std::uint8_t>& sequence) {
        if (sequence.empty() || sequence.size() > seg5.size()) return false;
        for (std::size_t i = 0; i + sequence.size() <= seg5.size(); ++i) {
            bool match = true;
            for (std::size_t j = 0; j < sequence.size(); ++j) {
                if (seg5[i + j] != sequence[j]) {
                    match = false;
                    break;
                }
            }
            if (match) return true;
        }
        return false;
    };

    if (!contains({0x1A, 0x01, 0x00, 0x00, 0x00, 0x00})) {
        return fail("w9c empty text literal 未写成 1A 01 00 00 00 00");
    }
    if (!contains({0x1A, 0x02, 0x00, 0x00, 0x00, 0x61, 0x00})) {
        return fail("w9c 非空文本字面量 'a' 未写成 1A 02 00 00 00 61 00");
    }
    return {};
}

// ---------- W16a：COFF 写出器 / 模板 / link.exe 端到端 ----------

W12Stats g_w12_stats;

std::span<const std::uint8_t> w12_segment_span(
    const codec::MethodCodeBytes& bytes, std::size_t index) {
    switch (index) {
        case 0: return bytes.seg0;
        case 1: return bytes.seg1;
        case 2: return bytes.seg2;
        case 3: return bytes.seg3;
        case 4: return bytes.seg4;
        default: return bytes.seg5;
    }
}

Status w12_compare_segments(const ast::Program& program,
                            const ast::Method& method,
                            const model::Method& model_method,
                            std::string_view what) {
    codec::EmitMethodReport report;
    auto emitted = codec::emit_method_code(program, method, &report);
    if (!emitted.ok()) {
        return fail(std::string(what) + ": emit 失败: " +
                    emitted.status().to_string());
    }
    const codec::MethodCodeBytes& bytes = emitted.value();
    for (std::size_t segment = 0; segment < 6; ++segment) {
        const std::vector<std::uint8_t>& expected =
            model_method.sections.data[segment];
        const std::span<const std::uint8_t> actual =
            w12_segment_span(bytes, segment);
        if (actual.size() != expected.size()) {
            return fail(std::string(what) + ": seg" +
                        std::to_string(segment) + " 长度 " +
                        std::to_string(actual.size()) + " != " +
                        std::to_string(expected.size()));
        }
        if (!actual.empty() &&
            std::memcmp(actual.data(), expected.data(), actual.size()) != 0) {
            std::size_t first = 0;
            while (first < actual.size() &&
                   actual[first] == expected[first]) {
                ++first;
            }
            return fail(std::string(what) + ": seg" +
                        std::to_string(segment) + " 首先差异 @" +
                        std::to_string(first) + " got=" +
                        std::to_string(actual[first]) + " expected=" +
                        std::to_string(expected[first]));
        }
    }
    if (method.extra.code_len != bytes.seg5.size()) {
        return fail(std::string(what) + ": MethodExtra.code_len " +
                    std::to_string(method.extra.code_len) + " != seg5 " +
                    std::to_string(bytes.seg5.size()));
    }
    if (method.extra.origin ==
        static_cast<std::uint8_t>(ast::Origin::FromE)) {
        if (!report.registry_identical) {
            return fail(std::string(what) + ": 六段登记与 MethodExtra 不一致" +
                        (report.detail.empty() ? "" : "（" + report.detail + "）"));
        }
        if (!report.code_len_matches) {
            return fail(std::string(what) + ": code_len 报告不一致");
        }
    }
    return {};
}

struct W12CoverageExpected {
    std::vector<std::uint32_t> seg0_values;
    std::vector<std::uint32_t> seg0_absent;
};

// 合成方法覆盖：连续赋值/返回/空/注释/四种循环/成员与链调用/值形态。
Status build_w12_synthetic_model(model::ProgramSegment& program,
                                 W12CoverageExpected& expected) {
    model::SupportLib library;
    library.short_name = "krnln";
    program.support_libs.push_back(library);

    model::Assembly assembly;
    assembly.tag = 0x09010001u;
    assembly.name = "W12程序集";

    // ---- 方法 1：基础语句与值 ----
    {
        W9Code c;
        const std::uint32_t x = 0x25010001u;
        const std::uint32_t y = 0x25010002u;
        const std::uint32_t member = 0x35010003u;

        c.mark0(c.pos());
        c.stmt6a(0, 0xFFFF);
        c.b(0x36);
        c.b(0x01);

        c.mark0(c.pos());
        c.stmt6a(0, 0xFFFF, 0, "注释");
        c.b(0x36);
        c.b(0x01);

        c.mark0(c.pos());
        c.stmt6a(52, 0);
        c.b(0x36);
        c.value_variable(x);
        c.value_double(1.5);
        c.b(0x01);

        c.mark0(c.pos());
        c.stmt6a(53, 0);
        c.b(0x36);
        c.value_double(2.0);
        c.value_variable(x);
        c.value_variable(y);
        c.b(0x01);

        c.mark0(c.pos());
        c.stmt6a(13, 0);
        c.b(0x36);
        c.value_text("ret");
        c.b(0x01);

        c.mark0(c.pos());
        c.stmt6a(13, 0);
        c.b(0x36);
        c.b(0x01);

        c.mark0(c.pos());
        c.stmt6a(11, 0);
        c.b(0x36);
        c.b(0x01);

        c.mark0(c.pos());
        c.stmt6a(12, 0);
        c.b(0x36);
        c.b(0x01);

        c.mark0(c.pos());
        c.stmt6a(100, 0);
        c.b(0x36);
        c.value_text("hi");
        c.value_bool(0xFFFF);
        c.value_double(3.0);
        {
            const std::uint32_t at = c.pos();
            c.b(0x1B);
            c.w32(0x18010001u);
            c.mark4(at);
        }
        c.b(0x1C);
        c.w32(0x00010002u);
        c.b(0x23);
        c.w32(0x00030002u);
        c.w16(6);
        c.w16(0);
        {
            const std::uint32_t at = c.pos();
            c.b(0x1E);
            c.w32(0x04010002u);
            c.mark2(at);
        }
        c.b(0x1F);
        c.value_double(1.0);
        c.value_double(2.0);
        c.b(0x20);
        c.b(0x1F);
        c.b(0x01);
        c.b(0x01);

        c.mark0(c.pos());
        c.stmt6a(52, 0);
        c.b(0x36);
        c.value_variable(x);
        c.b(0x19);
        c.f64(45000.5);
        c.b(0x01);

        c.mark0(c.pos());
        c.stmt6a(52, 0);
        c.b(0x36);
        c.value_variable(x);
        {
            const std::uint32_t at = c.pos();
            c.b(0x1D);
            c.b(0x38);
            c.w32(y);
            c.mark3(at);
            c.b(0x39);
            c.w32(member);
            c.w32(0x80000301u);
            c.b(0x37);
        }
        c.b(0x01);

        {
            const std::uint32_t off = c.pos();
            c.mark0(off);
            c.stmt6a(0x04010002u, 0xFFFE);
            c.b(0x36);
            c.b(0x01);
            c.mark2(off);
        }
        {
            const std::uint32_t off = c.pos();
            c.mark0(off);
            c.stmt6a(0x04010002u, 0xFFFE);
            c.b(0x38);
            c.w32(x);
            c.b(0x37);
            c.value_text("r");
            c.b(0x01);
            c.mark3(off);
            c.mark2(off);
        }

        c.mark0(c.pos());
        c.stmt6a(0, 0xFFFF);
        c.b(0x01);

        c.mark0(c.pos());
        c.stmt6a(52, 0);
        c.b(0x36);
        c.value_variable(x);
        c.value_call21(100, 0);
        c.b(0x01);
        c.b(0x01);

        c.mark0(c.pos());
        c.stmt6a(52, 0);
        c.b(0x36);
        c.value_variable(x);
        {
            const std::uint32_t at = c.pos();
            c.b(0x1D);
            c.b(0x38);
            c.w32(y);
            c.mark3(at);
            c.b(0x39);
            c.w32(member);
            c.w32(0x80000301u);
            c.b(0x3A);
            const std::uint32_t call = c.pos();
            c.value_call21(0x04010002u, 0xFFFE);
            c.b(0x36);
            c.value_text("z");
            c.b(0x01);
            c.mark2(call);
            c.b(0x37);
        }
        c.b(0x01);

        c.mark0(c.pos());
        c.stmt6a(52, 0);
        c.b(0x36);
        c.value_variable(x);
        {
            const std::uint32_t at = c.pos();
            c.b(0x1D);
            c.b(0x38);
            c.w32(y);
            c.mark3(at);
            c.b(0x3A);
            c.value_call21(100, 0);
            c.b(0x01);
            c.b(0x37);
        }
        c.b(0x01);

        c.mark0(c.pos());
        c.stmt6a(52, 0);
        c.b(0x36);
        c.value_variable(x);
        {
            const std::uint32_t at = c.pos();
            c.b(0x1D);
            c.b(0x38);
            c.w32(y);
            c.mark3(at);
            c.b(0x3A);
            c.b(0x3B);
            c.w32(7);
            c.b(0x37);
        }
        c.b(0x01);

        c.mark0(c.pos());
        c.stmt6a(52, 0);
        c.b(0x36);
        c.value_variable(x);
        {
            const std::uint32_t at = c.pos();
            c.b(0x1D);
            c.b(0x38);
            c.w32(y);
            c.mark3(at);
            c.b(0x3A);
            c.value_text("k");
            c.b(0x37);
        }
        c.b(0x01);

        {
            const std::uint32_t off = c.pos();
            c.mark0(off);
            c.stmt6a(0x04010002u, 0xFFFE, 1);
            c.b(0x36);
            const std::uint32_t arg1 = c.pos();
            c.mark0(arg1);
            c.value_variable(x);
            const std::uint32_t arg2 = c.pos();
            c.mark0(arg2);
            c.value_variable(y);
            c.b(0x01);
            c.mark2(off);
        }

        model::Method method;
        method.tag = 0x04010001u;
        method.owner = assembly.tag;
        method.name = "W12基础";
        method.return_type = 0x80000301u;
        method.params.vars.push_back(w9_make_variable(x, "x"));
        method.locals.vars.push_back(w9_make_variable(y, "y"));
        method.locals.vars.push_back(w9_make_variable(member, "成员"));
        method.sections.data[0] = std::move(c.s0);
        method.sections.data[1] = std::move(c.s1);
        method.sections.data[2] = std::move(c.s2);
        method.sections.data[3] = std::move(c.s3);
        method.sections.data[4] = std::move(c.s4);
        method.sections.data[5] = std::move(c.code);
        assembly.method_tags.push_back(method.tag);
        program.methods.push_back(std::move(method));
    }

    // ---- 方法 2：块 ----
    {
        W9Code c;
        const std::uint32_t v = 0x25010011u;

        {
            const std::uint32_t off = c.pos();
            c.mark0(off);
            c.b(0x6B);
            for (int i = 0; i < 12; ++i) c.b(0);
            c.note("if");
            c.b(0x36);
            c.value_text("cond");
            c.b(0x01);
            c.mark0(c.pos());
            c.stmt6a(0, 0xFFFF);
            c.b(0x36);
            c.b(0x01);
            c.b(0x50);
            c.mark0(c.pos());
            c.stmt6a(0, 0xFFFF);
            c.b(0x36);
            c.b(0x01);
            const std::uint32_t closer = c.pos();
            c.b(0x51);
            c.b(0x72);
            c.seg1(1, off, closer + 1);
            expected.seg0_values.push_back(off);
        }

        {
            const std::uint32_t off = c.pos();
            c.mark0(off);
            c.b(0x6C);
            c.w32(1);
            for (int i = 0; i < 8; ++i) c.b(0);
            c.note("");
            c.b(0x36);
            c.value_bool(0xFFFF);
            c.b(0x01);

            const std::uint32_t loop = c.pos();
            c.mark0(loop);
            c.b(0x70);
            c.w32(3);
            for (int i = 0; i < 8; ++i) c.b(0);
            c.note("");
            c.b(0x36);
            c.value_double(3.0);
            c.b(0x01);
            c.mark0(c.pos());
            c.stmt6a(0, 0xFFFF);
            c.b(0x36);
            c.b(0x01);
            const std::uint32_t tail = c.pos();
            c.b(0x55);
            c.b(0x71);
            c.w32(4);
            for (int i = 0; i < 12; ++i) c.b(0);
            c.b(0x36);
            c.b(0x01);
            c.mark0(tail, 1);
            expected.seg0_values.push_back(loop);
            expected.seg0_values.push_back(tail + 1);

            c.b(0x50);
            c.mark0(c.pos());
            c.stmt6a(0, 0xFFFF);
            c.b(0x36);
            c.b(0x01);
            const std::uint32_t closer = c.pos();
            c.b(0x52);
            c.b(0x73);
            c.seg1(2, off, closer + 1);
            c.seg1(3, loop, tail + 1);
            expected.seg0_values.push_back(off);
        }

        {
            const std::uint32_t off = c.pos();
            c.mark0(off, 1);
            c.b(0x6D);
            c.b(0x6E);
            c.w32(2);
            for (int i = 0; i < 8; ++i) c.b(0);
            c.note("");
            c.b(0x36);
            c.value_double(1.0);
            c.b(0x01);
            c.mark0(c.pos());
            c.stmt6a(0, 0xFFFF);
            c.b(0x36);
            c.b(0x01);
            expected.seg0_values.push_back(off + 1);

            for (int branch = 0; branch < 2; ++branch) {
                const std::uint32_t case_off = c.pos();
                c.mark0(case_off, 1);
                c.b(0x53);
                c.b(0x6E);
                c.w32(2);
                for (int i = 0; i < 8; ++i) c.b(0);
                c.note("");
                c.b(0x36);
                if (branch == 0) {
                    c.value_text("case0");
                } else {
                    c.value_double(2.0);
                }
                c.b(0x01);
                c.mark0(c.pos());
                c.stmt6a(0, 0xFFFF);
                c.b(0x36);
                c.b(0x01);
                expected.seg0_values.push_back(case_off + 1);
            }

            const std::uint32_t default_off = c.pos();
            c.b(0x53);
            c.b(0x6F);
            c.mark0(c.pos());
            c.stmt6a(0, 0xFFFF);
            c.b(0x36);
            c.b(0x01);
            expected.seg0_absent.push_back(default_off);

            const std::uint32_t closer = c.pos();
            c.b(0x54);
            c.b(0x74);
            c.seg1(4, off, closer + 1);
        }

        // 计次循环 kind=7 / 变量循环 kind=9 / 循环判断 kind=5。
        {
            const std::uint32_t off = c.pos();
            c.mark0(off);
            c.b(0x70);
            c.w32(7);
            for (int i = 0; i < 8; ++i) c.b(0);
            c.note("");
            c.b(0x36);
            c.value_double(10.0);
            c.value_double(1.0);
            c.b(0x01);
            c.mark0(c.pos());
            c.stmt6a(0, 0xFFFF);
            c.b(0x36);
            c.b(0x01);
            const std::uint32_t tail = c.pos();
            c.b(0x55);
            c.b(0x71);
            c.w32(8);
            for (int i = 0; i < 12; ++i) c.b(0);
            c.b(0x36);
            c.b(0x01);
            c.mark0(tail, 1);
            c.seg1(3, off, tail + 1);
            expected.seg0_values.push_back(off);
            expected.seg0_values.push_back(tail + 1);
        }
        {
            const std::uint32_t off = c.pos();
            c.mark0(off);
            c.b(0x70);
            c.w32(9);
            for (int i = 0; i < 8; ++i) c.b(0);
            c.note("");
            c.b(0x36);
            c.value_variable(v);
            c.value_double(1.0);
            c.value_double(10.0);
            c.b(0x01);
            c.mark0(c.pos());
            c.stmt6a(0, 0xFFFF);
            c.b(0x36);
            c.b(0x01);
            const std::uint32_t tail = c.pos();
            c.b(0x55);
            c.b(0x71);
            c.w32(10);
            for (int i = 0; i < 12; ++i) c.b(0);
            c.b(0x36);
            c.b(0x01);
            c.mark0(tail, 1);
            c.seg1(3, off, tail + 1);
            expected.seg0_values.push_back(off);
            expected.seg0_values.push_back(tail + 1);
        }
        {
            const std::uint32_t off = c.pos();
            c.mark0(off);
            c.b(0x70);
            c.w32(5);
            for (int i = 0; i < 8; ++i) c.b(0);
            c.note("");
            c.b(0x36);
            c.value_double(1.0);
            c.b(0x01);
            c.mark0(c.pos());
            c.stmt6a(0, 0xFFFF);
            c.b(0x36);
            c.b(0x01);
            const std::uint32_t tail = c.pos();
            c.b(0x55);
            c.b(0x71);
            c.w32(6);
            for (int i = 0; i < 12; ++i) c.b(0);
            c.b(0x36);
            c.value_bool(0xFFFF);
            c.b(0x01);
            c.mark0(tail, 1);
            c.seg1(3, off, tail + 1);
            expected.seg0_values.push_back(off);
            expected.seg0_values.push_back(tail + 1);
        }

        model::Method method;
        method.tag = 0x04010002u;
        method.owner = assembly.tag;
        method.name = "W12块";
        method.return_type = 0x80000301u;
        method.params.vars.push_back(w9_make_variable(v, "v"));
        method.sections.data[0] = std::move(c.s0);
        method.sections.data[1] = std::move(c.s1);
        method.sections.data[2] = std::move(c.s2);
        method.sections.data[3] = std::move(c.s3);
        method.sections.data[4] = std::move(c.s4);
        method.sections.data[5] = std::move(c.code);
        assembly.method_tags.push_back(method.tag);
        program.methods.push_back(std::move(method));
    }

    // ---- 方法 3：0 字节方法 ----
    {
        model::Method method;
        method.tag = 0x04010003u;
        method.owner = assembly.tag;
        method.name = "W12空";
        assembly.method_tags.push_back(method.tag);
        program.methods.push_back(std::move(method));
    }

    program.assemblies.push_back(std::move(assembly));
    return {};
}

Status w12_check_method_cover(const ast::Program& program,
                              const W12CoverageExpected& expected) {
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        if (program.methods[i].tag != 0x04010002u) continue;
        const ast::Method& method = program.methods[i];
        const ast::Range range = method.extra.seg0;
        if (range.begin > program.arena.seg_offsets.size() ||
            range.count > program.arena.seg_offsets.size() - range.begin) {
            return fail("w12 coverage: seg0 range 越界");
        }
        const auto contains = [&](std::uint32_t value) {
            for (std::uint32_t j = 0; j < range.count; ++j) {
                if (program.arena.seg_offsets[range.begin + j] == value) {
                    return true;
                }
            }
            return false;
        };
        for (const std::uint32_t value : expected.seg0_values) {
            if (!contains(value)) {
                return fail("w12 coverage: seg0 缺少登记 " + w12_hex(value));
            }
        }
        for (const std::uint32_t value : expected.seg0_absent) {
            if (contains(value)) {
                return fail("w12 coverage: .默认/不登记位置被登记 " +
                            w12_hex(value));
            }
        }
        return {};
    }
    return fail("w12 coverage: 找不到方法 0x0401XXXX");
}

Status test_w12_synthetic_roundtrip() {
    // W9 合成模型（覆盖赋值/返回/判断/链调用等）。
    {
        model::ProgramSegment model;
        W9Seg5Expected expected;
        if (auto status = build_w9_synthetic_seg5(model, expected);
            !status.ok()) {
            return status;
        }
        auto parsed = codec::parse_e(model, nullptr);
        if (!parsed.ok()) return parsed.status();
        std::unordered_map<std::uint32_t, std::size_t> model_by_tag;
        for (std::size_t i = 0; i < model.methods.size(); ++i) {
            model_by_tag.emplace(model.methods[i].tag, i);
        }
        for (const ast::Method& method : parsed.value().methods) {
            const auto found = model_by_tag.find(method.tag);
            if (found == model_by_tag.end()) {
                return fail("w12 w9 synthetic: 模型缺少方法 " +
                            w12_hex(method.tag));
            }
            if (auto status = w12_compare_segments(
                    parsed.value(), method, model.methods[found->second],
                    "w12 w9 synthetic");
                !status.ok()) {
                return status;
            }
            ++g_w12_stats.synthetic_methods;
            ++g_w12_stats.synthetic_identical;
        }
    }

    // W12 覆盖模型。
    {
        model::ProgramSegment model;
        W12CoverageExpected expected;
        if (auto status = build_w12_synthetic_model(model, expected);
            !status.ok()) {
            return status;
        }
        auto parsed = codec::parse_e(model, nullptr);
        if (!parsed.ok()) return parsed.status();
        std::unordered_map<std::uint32_t, std::size_t> model_by_tag;
        for (std::size_t i = 0; i < model.methods.size(); ++i) {
            model_by_tag.emplace(model.methods[i].tag, i);
        }
        for (const ast::Method& method : parsed.value().methods) {
            const auto found = model_by_tag.find(method.tag);
            if (found == model_by_tag.end()) {
                return fail("w12 synthetic: 模型缺少方法 " +
                            w12_hex(method.tag));
            }
            if (auto status = w12_compare_segments(
                    parsed.value(), method, model.methods[found->second],
                    "w12 synthetic");
                !status.ok()) {
                return status;
            }
            ++g_w12_stats.synthetic_methods;
            ++g_w12_stats.synthetic_identical;
        }
        if (auto status = w12_check_method_cover(parsed.value(), expected);
            !status.ok()) {
            return status;
        }
    }
    return {};
}

// 变异测试用的极小 FromTxt AST：调用(文本/常量, 空)。
struct W12TinyAst {
    ast::Program program;
    ast::StmtId call = 0;
    ast::ExprId arg1 = 0;
    ast::ExprId arg2 = 0;
    ast::RefId callee = 0;
    ast::RefId constant = 0;
};

Status build_w12_tiny_ast(W12TinyAst& out, bool with_constant,
                          std::uint32_t constant_tag) {
    ast::AstBuilder builder(out.program.arena);
    ast::Ref callee;
    callee.tag = 100;
    callee.lib = 0;
    callee.kind = ast::RefKind::Core;
    callee.bound = 1;
    callee.name = builder.intern("测试命令");
    out.callee = builder.add_ref(callee);

    ast::Expr argument1;
    argument1.kind = ast::ExprKind::Literal;
    argument1.offset = 0;
    if (with_constant) {
        ast::Ref constant;
        constant.tag = constant_tag;
        constant.kind = ast::RefKind::Constant;
        constant.bound = 1;
        constant.name = builder.intern("常量");
        out.constant = builder.add_ref(constant);
        argument1.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Const);
        argument1.ref = out.constant;
    } else {
        argument1.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Text);
        argument1.text = builder.intern("ab");
    }
    out.arg1 = builder.add_expr(argument1);

    ast::Expr argument2;
    argument2.kind = ast::ExprKind::Literal;
    argument2.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Empty);
    out.arg2 = builder.add_expr(argument2);

    const ast::ExprId args[2] = {out.arg1, out.arg2};
    ast::NodeExtra extra;
    extra.call_kind = static_cast<std::uint8_t>(ast::CallKind::Stmt);
    extra.reserved = 1;  // had_sep：写 36
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.offset = 0;
    call.ref = out.callee;
    call.kids = builder.add_expr_children(std::span<const ast::ExprId>(args, 2));
    call.extra = builder.add_extra(extra);
    out.call = builder.add_stmt(call);

    const ast::StmtId stmts[1] = {out.call};
    ast::NodeExtra root_extra;
    ast::Stmt root;
    root.kind = ast::StmtKind::Block;
    root.offset = 0;
    root.kids = builder.add_stmt_children(std::span<const ast::StmtId>(stmts, 1));
    root.extra = builder.add_extra(root_extra);
    const ast::StmtId body = builder.add_stmt(root);

    ast::Method method;
    method.name = builder.intern("W12变异");
    method.tag = 0x04010099u;
    method.owner = 0x09010001u;
    method.body = body;
    method.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    out.program.methods.push_back(method);
    return {};
}

Status test_w12_mutations() {
    // 1) 文本字面量：等长替换，仅 1 字节变化。
    {
        W12TinyAst tiny;
        if (auto status = build_w12_tiny_ast(tiny, false, 0); !status.ok()) {
            return status;
        }
        auto baseline = codec::emit_method_code(tiny.program,
                                                tiny.program.methods[0]);
        if (!baseline.ok()) return baseline.status();
        tiny.program.arena.exprs[tiny.arg1 - 1].text =
            tiny.program.arena.strings.intern("ax");
        auto mutated = codec::emit_method_code(tiny.program,
                                               tiny.program.methods[0]);
        if (!mutated.ok()) return mutated.status();
        const std::vector<std::uint8_t>& before = baseline.value().seg5;
        const std::vector<std::uint8_t>& after = mutated.value().seg5;
        if (before.size() != after.size()) {
            return fail("w12 mutation text: 长度变化");
        }
        std::size_t diffs = 0;
        std::size_t first = 0;
        for (std::size_t i = 0; i < before.size(); ++i) {
            if (before[i] != after[i]) {
                if (diffs == 0) first = i;
                ++diffs;
            }
        }
        if (diffs != 1 || first != 24) {
            return fail("w12 mutation text: diffs=" + std::to_string(diffs) +
                        " first=" + std::to_string(first) +
                        "（期望仅 @24）");
        }
        ++g_w12_stats.mutated;
    }

    // 2) 常量 TAG：仅 TAG 的 4 字节区域变化。
    {
        W12TinyAst tiny;
        if (auto status =
                build_w12_tiny_ast(tiny, true, 0x18010001u);
            !status.ok()) {
            return status;
        }
        auto baseline = codec::emit_method_code(tiny.program,
                                                tiny.program.methods[0]);
        if (!baseline.ok()) return baseline.status();
        tiny.program.arena.refs[tiny.constant - 1].tag = 0x28010002u;
        auto mutated = codec::emit_method_code(tiny.program,
                                               tiny.program.methods[0]);
        if (!mutated.ok()) return mutated.status();
        const std::vector<std::uint8_t>& before = baseline.value().seg5;
        const std::vector<std::uint8_t>& after = mutated.value().seg5;
        if (before.size() != after.size()) {
            return fail("w12 mutation const: 长度变化");
        }
        std::size_t diffs = 0;
        for (std::size_t i = 0; i < before.size(); ++i) {
            if (before[i] == after[i]) continue;
            ++diffs;
            if (i < 19 || i > 22) {
                return fail("w12 mutation const: 差异越界 @" +
                            std::to_string(i));
            }
        }
        if (diffs == 0) {
            return fail("w12 mutation const: TAG 变化未反映到字节");
        }
        ++g_w12_stats.mutated;
    }

    // 3) 实参数量：删除一个空实参，其余字节逐字节不变。
    {
        W12TinyAst tiny;
        if (auto status = build_w12_tiny_ast(tiny, false, 0); !status.ok()) {
            return status;
        }
        auto baseline = codec::emit_method_code(tiny.program,
                                                tiny.program.methods[0]);
        if (!baseline.ok()) return baseline.status();
        tiny.program.arena.stmts[tiny.call - 1].kids.count = 1;
        auto mutated = codec::emit_method_code(tiny.program,
                                               tiny.program.methods[0]);
        if (!mutated.ok()) return mutated.status();
        const std::vector<std::uint8_t>& before = baseline.value().seg5;
        const std::vector<std::uint8_t>& after = mutated.value().seg5;
        if (after.size() + 1 != before.size()) {
            return fail("w12 mutation argc: 长度 " +
                        std::to_string(after.size()) + " != before-1 " +
                        std::to_string(before.size() - 1));
        }
        // 布局：17B 头 + 36 + 1A "ab\0"(8B) + 第二个空实参 @26 + 01 @27。
        constexpr std::size_t kRemoved = 26;
        for (std::size_t i = 0; i < after.size(); ++i) {
            const std::size_t source = i < kRemoved ? i : i + 1;
            if (after[i] != before[source]) {
                return fail("w12 mutation argc: 差异 @" + std::to_string(i));
            }
        }
        if (after[kRemoved] != 0x01 || before[kRemoved] != 0x16) {
            return fail("w12 mutation argc: 删除位置不是第二个空实参");
        }
        ++g_w12_stats.mutated;
    }
    return {};
}

// W12：模块导入把 3A 21 的隐式 self 占位 base（0x0500FFFE）清成 expr_a=0；
// emit_e 必须按官方模块字节写回 `38 FE FF 00 05 3A 21 ...`（38 后无 37，
// 链由调用参数后的 37 收尾）。证据：HPSocket .ec 的 GetErrorClear 等。
Status test_w12_chain_self_placeholder() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    ast::Ref callee;
    callee.tag = 0x040470C4u;
    callee.lib = 0xFFFEu;
    callee.kind = ast::RefKind::Method;
    callee.bound = 1;
    callee.name = builder.intern("取错误");
    const ast::RefId callee_id = builder.add_ref(callee);

    ast::NodeExtra call_extra;
    call_extra.call_kind =
        static_cast<std::uint8_t>(ast::CallKind::ChainMember);
    ast::Expr call;
    call.kind = ast::ExprKind::CallExpr;
    call.offset = 0;
    call.ref = callee_id;
    call.expr_a = 0;  // 模块导入清掉的隐式 self 占位
    call.extra = builder.add_extra(call_extra);
    const ast::ExprId call_id = builder.add_expr(call);

    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    ret.offset = 0;
    ret.expr_a = call_id;
    const ast::StmtId ret_id = builder.add_stmt(ret);
    const ast::StmtId stmts[] = {ret_id};
    ast::Stmt root;
    root.kind = ast::StmtKind::Block;
    root.offset = 0;
    root.kids = builder.add_stmt_children(stmts);
    const ast::StmtId body = builder.add_stmt(root);

    ast::Method method;
    method.name = builder.intern("链占位");
    method.tag = 0x04010099u;
    method.owner = 0x09010001u;
    method.body = body;
    method.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(method);

    auto emitted = codec::emit_method_code(program, program.methods[0]);
    if (!emitted.ok()) return emitted.status();
    const std::vector<std::uint8_t> expected = {
        0x6A, 0x0D, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  // 6A 返回
        0x36,
        0x38, 0xFE, 0xFF, 0x00, 0x05,                    // 隐式 self 占位
        0x3A,
        0x21, 0xC4, 0x70, 0x04, 0x04, 0xFE, 0xFF,        // 21 用户方法
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00,
        0x36,                                            // 参数表起点
        0x01,                                            // 参数表结束
        0x37,                                            // 链结束
        0x01};                                           // 返回语句结束
    if (emitted.value().seg5 != expected) {
        std::string actual;
        for (const std::uint8_t byte : emitted.value().seg5) {
            actual += std::to_string(byte) + " ";
        }
        return fail("w12 chain: 空链基字节不符: " + actual);
    }
    const std::vector<std::uint8_t> seg2_expected = {0x18, 0x00, 0x00, 0x00};
    if (emitted.value().seg2 != seg2_expected) {
        return fail("w12 chain: 段 2 未登记 21 用户链");
    }
    return {};
}

// W12：module_import 给“声明字节集返回值但无实现体”的方法补的
// Literal(ByteSet)（value=0、无数据）必须发射为空字节集字面量 `1F 20`，
// 并能经 parse_e 再发射逐字节回环。
Status test_w12_byteset_literal() {
    const std::vector<std::uint8_t> empty_byteset = {
        0x6A, 0x0D, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x36, 0x1F, 0x20, 0x01};

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    ast::Expr literal;
    literal.kind = ast::ExprKind::Literal;
    literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::ByteSet);
    const ast::ExprId literal_id = builder.add_expr(literal);
    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    ret.expr_a = literal_id;
    const ast::StmtId ret_id = builder.add_stmt(ret);
    const ast::StmtId stmts[] = {ret_id};
    ast::Stmt root;
    root.kind = ast::StmtKind::Block;
    root.kids = builder.add_stmt_children(stmts);
    const ast::StmtId body = builder.add_stmt(root);
    ast::Method method;
    method.name = builder.intern("空字节集");
    method.tag = 0x0401009Au;
    method.body = body;
    method.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(method);

    auto emitted = codec::emit_method_code(program, program.methods[0]);
    if (!emitted.ok()) return emitted.status();
    if (emitted.value().seg5 != empty_byteset) {
        return fail("w12 byteset: 空字节集字面量字节不符");
    }

    // 回环：同一字节流经 parse_e 得到 Array(1F 20)，再发射必须相同。
    model::ProgramSegment model;
    model::SupportLib library;
    library.short_name = "krnln";
    model.support_libs.push_back(library);
    model::Assembly assembly;
    assembly.tag = 0x09010001u;
    assembly.name = "程序集1";
    model.assemblies.push_back(assembly);
    model::Method source;
    source.tag = 0x0401009Au;
    source.owner = assembly.tag;
    source.name = "空字节集";
    source.sections.data[0] = {0x00, 0x00, 0x00, 0x00};
    source.sections.data[5] = empty_byteset;
    model.methods.push_back(source);
    auto parsed = codec::parse_e(model, nullptr);
    if (!parsed.ok()) return parsed.status();
    if (parsed.value().methods.empty()) {
        return fail("w12 byteset: parse_e 未产出方法");
    }
    auto roundtrip = codec::emit_method_code(parsed.value(),
                                             parsed.value().methods[0]);
    if (!roundtrip.ok()) return roundtrip.status();
    if (roundtrip.value().seg5 != empty_byteset) {
        return fail("w12 byteset: parse_e → emit_e 未逐字节回环");
    }
    return {};
}

// W12：空链基 3A 21 的 parse_e → emit_e 逐字节回环（六段全等）。
Status test_w12_chain_self_placeholder_roundtrip() {
    const std::vector<std::uint8_t> bytes = {
        0x6A, 0x0D, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x36,
        0x38, 0xFE, 0xFF, 0x00, 0x05,
        0x3A,
        0x21, 0xC4, 0x70, 0x04, 0x04, 0xFE, 0xFF,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00,
        0x36, 0x01, 0x37, 0x01};
    const std::vector<std::uint8_t> seg0 = {0x00, 0x00, 0x00, 0x00};
    const std::vector<std::uint8_t> seg2 = {0x18, 0x00, 0x00, 0x00};
    const std::vector<std::uint8_t> seg3 = {0x18, 0x00, 0x00, 0x00};

    model::ProgramSegment model;
    model::SupportLib library;
    library.short_name = "krnln";
    model.support_libs.push_back(library);
    model::Assembly assembly;
    assembly.tag = 0x09010001u;
    assembly.name = "程序集1";
    model.assemblies.push_back(assembly);
    model::Method source;
    source.tag = 0x04010099u;
    source.owner = assembly.tag;
    source.name = "链占位";
    source.sections.data[0] = seg0;
    source.sections.data[2] = seg2;
    source.sections.data[3] = seg3;
    source.sections.data[5] = bytes;
    model.methods.push_back(source);

    auto parsed = codec::parse_e(model, nullptr);
    if (!parsed.ok()) return parsed.status();
    if (parsed.value().methods.empty()) {
        return fail("w12 chain rt: parse_e 未产出方法");
    }
    auto emitted = codec::emit_method_code(parsed.value(),
                                           parsed.value().methods[0]);
    if (!emitted.ok()) return emitted.status();
    if (emitted.value().seg5 != bytes ||
        emitted.value().seg0 != seg0 ||
        emitted.value().seg2 != seg2 ||
        emitted.value().seg3 != seg3) {
        return fail("w12 chain rt: parse_e → emit_e 未逐字节回环");
    }
    return {};
}

// B98-R7 A：窗口滚动条.ec 方法 0x040100FB 段 5@1548..1596 的 48B
// “紧凑赋值尾部”。ECL 对该形态不生成任何代码；parse_e 识别为一整条
// TextCode（空代码 + warning），并逐字节回环。
Status test_b98_compact_inert_tail() {
    const std::vector<std::uint8_t> bytes = {
        0x01, 0x01, 0x01, 0x25, 0x39, 0x58, 0x01, 0x01, 0x35, 0x57, 0x01,
        0x01, 0x41, 0x37, 0x17, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x01, 0x01, 0x01, 0x01, 0x25, 0x39, 0x5D, 0x01, 0x01, 0x35,
        0x5C, 0x01, 0x01, 0x41, 0x37, 0x17, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x01};

    model::ProgramSegment model;
    model::SupportLib library;
    library.short_name = "krnln";
    model.support_libs.push_back(library);
    model::Assembly assembly;
    assembly.tag = 0x09010003u;
    assembly.name = "程序集_滚动";
    model.assemblies.push_back(assembly);
    model::Method source;
    source.tag = 0x040100FBu;
    source.owner = assembly.tag;
    source.name = "WndScroll_UpdateScroll";
    model::Variable local;
    local.tag = 0x25010101u;
    local.type_code = 0x80000002u;
    local.dims = 0;
    source.locals.vars.push_back(local);
    source.sections.data[5] = bytes;
    model.methods.push_back(source);

    auto parsed = codec::parse_e(model, nullptr);
    if (!parsed.ok()) return parsed.status();
    if (parsed.value().methods.empty()) {
        return fail("b98 compact: parse_e 未产出方法");
    }
    const ast::Program& program = parsed.value();
    const ast::Stmt* body = ast::stmt_at(program, program.methods[0].body);
    if (body == nullptr || body->kids.count != 1) {
        return fail("b98 compact: 方法体不是单条语句");
    }
    const ast::Stmt* stmt = ast::stmt_at(
        program, program.arena.stmt_children[body->kids.begin]);
    if (stmt == nullptr || stmt->kind != ast::StmtKind::TextCode) {
        return fail("b98 compact: 未识别为 TextCode");
    }
    if (stmt->offset != 0 || stmt->kids.count != bytes.size()) {
        return fail("b98 compact: blob 区间不符");
    }
    const std::string text(ast::string_at(program, stmt->text));
    if (text.find("0x35010158") == std::string::npos ||
        text.find("0x3501015D") == std::string::npos) {
        return fail("b98 compact: warning 未列出被丢弃成员");
    }
    auto emitted = codec::emit_method_code(program, program.methods[0]);
    if (!emitted.ok()) return emitted.status();
    if (emitted.value().seg5 != bytes) {
        return fail("b98 compact: parse_e → emit_e 未逐字节回环");
    }
    return {};
}

// 2026-12-12：`调用 () ' 源码注释` 的注释在 .ec/.e 中可能序列化为紧跟在
// 调用语句后的「无 6A 调用头拷贝」：
//   <idx u32> <lib u16=FFFE> <flags u16=0> <u32 0> <note_len u32>
//   <GBK note[NUL]> 36 01
// 它没有 6A 语句操作码，属源码注释（ECL 不生成代码）；parse_e 必须识别为
// TextCode（flags=0x0020），codegen 跳过、emit_e 逐字节回写。实例：
// HPSocket For E `_启动子程序` 段 5@19（“在初始化代码执行完毕后调用测试代码”）。
Status test_trailing_call_note() {
    const std::vector<std::uint8_t> bytes = {
        // 调用 0x04010002（lib=0xFFFE），无 note。
        0x6A, 0x02, 0x00, 0x01, 0x04, 0xFE, 0xFF, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x01,
        // 尾随注释记录：同一 idx/lib，无 6A；note="test note"。
        0x02, 0x00, 0x01, 0x04, 0xFE, 0xFF, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x0A, 0x00, 0x00, 0x00,
        0x74, 0x65, 0x73, 0x74, 0x20, 0x6E, 0x6F, 0x74, 0x65, 0x00,
        0x36, 0x01,
        // 返回 ()。
        0x6A, 0x0D, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x01};

    model::ProgramSegment model;
    model::SupportLib library;
    library.short_name = "krnln";
    model.support_libs.push_back(library);
    model::Assembly assembly;
    assembly.tag = 0x09010000u;
    assembly.name = "程序集1";
    model.assemblies.push_back(assembly);
    model::Method source;
    source.tag = 0x04010001u;
    source.owner = assembly.tag;
    source.name = "_启动子程序";
    source.sections.data[5] = bytes;
    model.methods.push_back(source);

    auto parsed = codec::parse_e(model, nullptr);
    if (!parsed.ok()) return parsed.status();
    if (parsed.value().methods.empty()) {
        return fail("trailing_call_note: parse_e 未产出方法");
    }
    const ast::Program& program = parsed.value();
    const ast::Stmt* body = ast::stmt_at(program, program.methods[0].body);
    if (body == nullptr || body->kids.count != 3) {
        return fail("trailing_call_note: 方法体语句数不是 3");
    }
    const auto child = [&](std::uint32_t i) {
        return ast::stmt_at(program,
                            program.arena.stmt_children[body->kids.begin + i]);
    };
    const ast::Stmt* call = child(0);
    const ast::Stmt* note = child(1);
    const ast::Stmt* ret = child(2);
    if (call == nullptr || call->kind != ast::StmtKind::CallStmt ||
        call->offset != 0) {
        return fail("trailing_call_note: 首条不是调用语句");
    }
    if (note == nullptr || note->kind != ast::StmtKind::TextCode ||
        note->offset != 19 || note->kids.count != 28) {
        return fail("trailing_call_note: 尾随注释未识别为 TextCode");
    }
    if (ast::text_code_flags(program, *note) != 0x0020u) {
        return fail("trailing_call_note: 注释行 flags 不是 0x0020");
    }
    if (ast::string_at(program, note->text) != "test note") {
        return fail("trailing_call_note: 注释文本不符");
    }
    if (ret == nullptr || ret->kind != ast::StmtKind::Return ||
        ret->offset != 47) {
        return fail("trailing_call_note: 返回语句偏移不符");
    }
    auto emitted = codec::emit_method_code(program, program.methods[0]);
    if (!emitted.ok()) return emitted.status();
    if (emitted.value().seg5 != bytes) {
        return fail("trailing_call_note: parse_e → emit_e 未逐字节回环");
    }
    return {};
}

// 2026-12-17：真实样本 `邮件认领(数据库版-)同步服务端(E2EE).e` 方法
// 0x04972A56 段 5@0 的文本代码行，idx 非 0（IDE 写入的行标识
// 0x00972AF4），lib=0xFFFF、flags=0x0020、新布局 len=0x46（含 NUL）。
// parse_e 必须靠纯布局预检识别为 TextCode（而非 RawStmt 伪装代码），
// 保留原始字节（含 idx）并逐字节回环；codegen 不生成代码。
Status test_text_code_nonzero_idx() {
    const std::vector<std::uint8_t> bytes = {
        0x6A,
        // idx = 0x00972AF4（非 0 行标识）。
        0xF4, 0x2A, 0x97, 0x00,
        0xFF, 0xFF,  // lib = kLibEmpty
        0x20, 0x00,  // flags = 0x0020
        0x46, 0x00, 0x00, 0x00,  // len = 0x46（含尾部 NUL）
        // GBK：作用：注册舱单账号查询/切换接口；必须在
        //      全局_服务器.启动() 之前调用。
        0xD7, 0xF7, 0xD3, 0xC3, 0xA3, 0xBA, 0xD7, 0xA2, 0xB2, 0xE1, 0xB2,
        0xD5, 0xB5, 0xA5, 0xD5, 0xCB, 0xBA, 0xC5, 0xB2, 0xE9, 0xD1, 0xAF,
        0x2F, 0xC7, 0xD0, 0xBB, 0xBB, 0xBD, 0xD3, 0xBF, 0xDA, 0xA3, 0xBB,
        0xB1, 0xD8, 0xD0, 0xEB, 0xD4, 0xDA, 0x20, 0xC8, 0xAB, 0xBE, 0xD6,
        0x5F, 0xB7, 0xFE, 0xCE, 0xF1, 0xC6, 0xF7, 0x2E, 0xC6, 0xF4, 0xB6,
        0xAF, 0x28, 0x29, 0x20, 0xD6, 0xAE, 0xC7, 0xB0, 0xB5, 0xF7, 0xD3,
        0xC3, 0xA1, 0xA3, 0x00,
        // 尾部：u32 0 + 36 01。
        0x00, 0x00, 0x00, 0x00, 0x36, 0x01,
        // 后续正常语句：返回 ()。
        0x6A, 0x0D, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x01};

    model::ProgramSegment model;
    model::SupportLib library;
    library.short_name = "krnln";
    model.support_libs.push_back(library);
    model::Assembly assembly;
    assembly.tag = 0x09972A55u;
    assembly.name = "程序集_舱单回填与账号";
    model.assemblies.push_back(assembly);
    model::Method source;
    source.tag = 0x04972A56u;
    source.owner = assembly.tag;
    source.name = "子程序_内部_舱单回填与账号_初始化";
    source.sections.data[5] = bytes;
    model.methods.push_back(source);

    auto parsed = codec::parse_e(model, nullptr);
    if (!parsed.ok()) return parsed.status();
    if (parsed.value().methods.empty()) {
        return fail("text_code_nonzero_idx: parse_e 未产出方法");
    }
    const ast::Program& program = parsed.value();
    const ast::Stmt* body = ast::stmt_at(program, program.methods[0].body);
    if (body == nullptr || body->kids.count != 2) {
        return fail("text_code_nonzero_idx: 方法体语句数不是 2");
    }
    const auto child = [&](std::uint32_t i) {
        return ast::stmt_at(program,
                            program.arena.stmt_children[body->kids.begin + i]);
    };
    const ast::Stmt* text = child(0);
    const ast::Stmt* ret = child(1);
    if (text == nullptr || text->kind != ast::StmtKind::TextCode) {
        return fail("text_code_nonzero_idx: 首条未识别为 TextCode");
    }
    if (text->offset != 0 || text->kids.count != 89) {
        return fail("text_code_nonzero_idx: blob 区间不符");
    }
    if (ast::text_code_flags(program, *text) != 0x0020u) {
        return fail("text_code_nonzero_idx: flags 不是 0x0020");
    }
    if (ast::string_at(program, text->text) !=
        "作用：注册舱单账号查询/切换接口；必须在 全局_服务器.启动() 之前调用。") {
        return fail("text_code_nonzero_idx: 文本不符");
    }
    if (ret == nullptr || ret->kind != ast::StmtKind::Return ||
        ret->offset != 89) {
        return fail("text_code_nonzero_idx: 返回语句偏移不符");
    }
    auto emitted = codec::emit_method_code(program, program.methods[0]);
    if (!emitted.ok()) return emitted.status();
    if (emitted.value().seg5 != bytes) {
        return fail("text_code_nonzero_idx: parse_e → emit_e 未逐字节回环");
    }
    return {};
}

// 2026-12-17：真实样本 `客户端自用版本 - 关检融合版.e` 方法 0x04C6D524
// 段 5@2936 的空文本代码行：lib=0xFFFF、flags=0x0040、idx=0、新布局
// len=0（空行，无文本字节），紧接固定零域 u32 0 与 `36 01`，共 19B。
// probe/parse 必须识别为 TextCode（len==0 不得判布局非法），文本为空，
// 原始字节逐字节回环；codegen 不生成代码。
Status test_text_code_empty() {
    const std::vector<std::uint8_t> bytes = {
        0x6A,
        0x00, 0x00, 0x00, 0x00,  // idx = 0
        0xFF, 0xFF,              // lib = kLibEmpty
        0x40, 0x00,              // flags = 0x0040（普通文本行）
        0x00, 0x00, 0x00, 0x00,  // len = 0（空行）
        0x00, 0x00, 0x00, 0x00,  // 固定零域
        0x36, 0x01,              // 终止符
        // 后续正常语句：返回 ()。
        0x6A, 0x0D, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x01};

    model::ProgramSegment model;
    model::SupportLib library;
    library.short_name = "krnln";
    model.support_libs.push_back(library);
    model::Assembly assembly;
    assembly.tag = 0x04C6D523u;
    assembly.name = "窗口程序集_窗口_模板导入";
    model.assemblies.push_back(assembly);
    model::Method source;
    source.tag = 0x04C6D524u;
    source.owner = assembly.tag;
    source.name = "子程序_内部_刷新批量修改按钮状态";
    source.sections.data[5] = bytes;
    model.methods.push_back(source);

    auto parsed = codec::parse_e(model, nullptr);
    if (!parsed.ok()) return parsed.status();
    if (parsed.value().methods.empty()) {
        return fail("text_code_empty: parse_e 未产出方法");
    }
    const ast::Program& program = parsed.value();
    const ast::Stmt* body = ast::stmt_at(program, program.methods[0].body);
    if (body == nullptr || body->kids.count != 2) {
        return fail("text_code_empty: 方法体语句数不是 2");
    }
    const auto child = [&](std::uint32_t i) {
        return ast::stmt_at(program,
                            program.arena.stmt_children[body->kids.begin + i]);
    };
    const ast::Stmt* text = child(0);
    const ast::Stmt* ret = child(1);
    if (text == nullptr || text->kind != ast::StmtKind::TextCode) {
        return fail("text_code_empty: 首条未识别为 TextCode");
    }
    if (text->offset != 0 || text->kids.count != 19) {
        return fail("text_code_empty: blob 区间不符");
    }
    if (ast::text_code_flags(program, *text) != 0x0040u) {
        return fail("text_code_empty: flags 不是 0x0040");
    }
    if (!ast::string_at(program, text->text).empty()) {
        return fail("text_code_empty: 文本非空");
    }
    if (ret == nullptr || ret->kind != ast::StmtKind::Return ||
        ret->offset != 19) {
        return fail("text_code_empty: 返回语句偏移不符");
    }
    auto emitted = codec::emit_method_code(program, program.methods[0]);
    if (!emitted.ok()) return emitted.status();
    if (emitted.value().seg5 != bytes) {
        return fail("text_code_empty: parse_e → emit_e 未逐字节回环");
    }
    return {};
}

// 2026-12-19：flags=0 的新布局源码注释行（真实样本
// `窗口_单一窗口输单界面_自研webview2.e` 方法 0x041057BA 段 5@345）：
// `6A idx lib=FFFF flags=0 len@+9 text@+13 u32 0 36 01`。flags=0 但布局
// 与 flags=0x40 新布局一致，必须自洽探测为注释语义 TextCode（e2t 输出
// `' ...`、codegen/check 跳过、原始字节 emit-e 回环）。
Status test_text_code_comment_flags0_new() {
    const std::string source_text = "调试输出 (data, encodeStr)";
    auto gbk = common::utf8_to_gbk(source_text);
    if (!gbk.ok()) return fail("text_code_comment_flags0_new: utf8_to_gbk 失败");
    const std::string payload = gbk.take();
    std::vector<std::uint8_t> bytes;
    const auto put32 = [&bytes](std::uint32_t value) {
        for (int i = 0; i < 4; ++i) {
            bytes.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF));
        }
    };
    const auto put16 = [&bytes](std::uint16_t value) {
        for (int i = 0; i < 2; ++i) {
            bytes.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF));
        }
    };
    bytes.push_back(0x6A);
    put32(0);
    put16(0xFFFF);
    put16(0x0000);
    put32(static_cast<std::uint32_t>(payload.size() + 1));
    for (const char ch : payload) bytes.push_back(static_cast<std::uint8_t>(ch));
    bytes.push_back(0);
    put32(0);
    bytes.push_back(0x36);
    bytes.push_back(0x01);
    const std::size_t line_size = bytes.size();
    const std::vector<std::uint8_t> tail = {
        0x6A, 0x0D, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x01};
    bytes.insert(bytes.end(), tail.begin(), tail.end());

    model::ProgramSegment model;
    model::SupportLib library;
    library.short_name = "krnln";
    model.support_libs.push_back(library);
    model::Assembly assembly;
    assembly.tag = 0x091057B8u;
    assembly.name = "程序集_内部加密";
    model.assemblies.push_back(assembly);
    model::Method source;
    source.tag = 0x041057BAu;
    source.owner = assembly.tag;
    source.name = "核注清单_内部_加密数据";
    source.sections.data[5] = bytes;
    model.methods.push_back(source);

    auto parsed = codec::parse_e(model, nullptr);
    if (!parsed.ok()) return parsed.status();
    const ast::Program& program = parsed.value();
    if (!program.diagnostics.empty()) {
        return fail("text_code_comment_flags0_new: 产生了诊断 @" +
                    std::to_string(program.diagnostics[0].offset) + ": " +
                    program.diagnostics[0].message);
    }
    const ast::Stmt* body =
        ast::stmt_at(program, program.methods[0].body);
    if (body == nullptr || body->kids.count != 2) {
        return fail("text_code_comment_flags0_new: 方法体语句数不是 2");
    }
    const auto child = [&](std::uint32_t i) {
        return ast::stmt_at(program,
                            program.arena.stmt_children[body->kids.begin + i]);
    };
    const ast::Stmt* text = child(0);
    const ast::Stmt* ret = child(1);
    if (text == nullptr || text->kind != ast::StmtKind::TextCode) {
        return fail("text_code_comment_flags0_new: 首条未识别为 TextCode");
    }
    if (text->offset != 0 || text->kids.count != line_size) {
        return fail("text_code_comment_flags0_new: blob 区间不符");
    }
    if (ast::text_code_flags(program, *text) != 0x0020u) {
        return fail("text_code_comment_flags0_new: 未按注释语义（0x20）");
    }
    if (ast::string_at(program, text->text) != source_text) {
        return fail("text_code_comment_flags0_new: 文本不符");
    }
    if (ret == nullptr || ret->kind != ast::StmtKind::Return ||
        ret->offset != static_cast<std::uint32_t>(line_size)) {
        return fail("text_code_comment_flags0_new: 返回语句偏移不符");
    }
    auto emitted = codec::emit_method_code(program, program.methods[0]);
    if (!emitted.ok()) return emitted.status();
    if (emitted.value().seg5 != bytes) {
        return fail("text_code_comment_flags0_new: parse_e → emit_e 未逐字节回环");
    }
    return {};
}

// 2026-12-19：旧 flags=0 注释布局（reserved@+9=0, note_len@+13, text@+17，
// 尾部直接 36 01；edge.e 的 C++ 头文件注释）保持原 parse_note 路径
// （Comment），不得被新布局探测误判，并逐字节回环。
Status test_text_code_comment_flags0_legacy_kept() {
    const std::string note_text = "legacy comment";
    auto gbk = common::utf8_to_gbk(note_text);
    if (!gbk.ok()) {
        return fail("text_code_comment_flags0_legacy: utf8_to_gbk 失败");
    }
    const std::string payload = gbk.take();
    std::vector<std::uint8_t> bytes;
    const auto put32 = [&bytes](std::uint32_t value) {
        for (int i = 0; i < 4; ++i) {
            bytes.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF));
        }
    };
    const auto put16 = [&bytes](std::uint16_t value) {
        for (int i = 0; i < 2; ++i) {
            bytes.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF));
        }
    };
    bytes.push_back(0x6A);
    put32(0);
    put16(0xFFFF);
    put16(0x0000);
    put32(0);  // reserved
    put32(static_cast<std::uint32_t>(payload.size() + 1));
    for (const char ch : payload) bytes.push_back(static_cast<std::uint8_t>(ch));
    bytes.push_back(0);
    bytes.push_back(0x36);
    bytes.push_back(0x01);
    const std::vector<std::uint8_t> tail = {
        0x6A, 0x0D, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x01};
    bytes.insert(bytes.end(), tail.begin(), tail.end());

    model::ProgramSegment model;
    model::SupportLib library;
    library.short_name = "krnln";
    model.support_libs.push_back(library);
    model::Assembly assembly;
    assembly.tag = 0x09010001u;
    assembly.name = "程序集1";
    model.assemblies.push_back(assembly);
    model::Method source;
    source.tag = 0x04010001u;
    source.owner = assembly.tag;
    source.name = "旧注释";
    source.sections.data[5] = bytes;
    model.methods.push_back(source);

    auto parsed = codec::parse_e(model, nullptr);
    if (!parsed.ok()) return parsed.status();
    const ast::Program& program = parsed.value();
    if (!program.diagnostics.empty()) {
        return fail("text_code_comment_flags0_legacy: 产生了诊断 @" +
                    std::to_string(program.diagnostics[0].offset) + ": " +
                    program.diagnostics[0].message);
    }
    const ast::Stmt* body =
        ast::stmt_at(program, program.methods[0].body);
    if (body == nullptr || body->kids.count != 2) {
        return fail("text_code_comment_flags0_legacy: 方法体语句数不是 2");
    }
    const ast::Stmt* note = ast::stmt_at(
        program, program.arena.stmt_children[body->kids.begin]);
    if (note == nullptr || note->kind != ast::StmtKind::Comment) {
        return fail("text_code_comment_flags0_legacy: 首条不再是旧注释 Comment");
    }
    if (ast::string_at(program, note->text) != note_text) {
        return fail("text_code_comment_flags0_legacy: 注释文本不符");
    }
    auto emitted = codec::emit_method_code(program, program.methods[0]);
    if (!emitted.ok()) return emitted.status();
    if (emitted.value().seg5 != bytes) {
        return fail("text_code_comment_flags0_legacy: parse_e → emit_e 未逐字节回环");
    }
    return {};
}

// B98-R7 B：模块方法 0x042271BB 段 5@3037 的赋值，左值
// `局部数组X[自由函数(a,b)]`。段 2 只登记 21 位置、段 3 未登记成员写法，
// 且基为数组变量 → 必须解析为 Index(IndexKind::Call)，而非 ChainMember 调用。
Status test_b98_index_call_lvalue() {
    const std::vector<std::uint8_t> bytes = {
        0x6A, 0x34, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x1D, 0x38, 0x03, 0x72,
        0x22, 0x25, 0x3A, 0x21, 0xBC, 0x69, 0x22, 0x04, 0xFE, 0xFF, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x1D,
        0x38, 0x05, 0x72, 0x22, 0x25, 0x37, 0x1D, 0x38, 0x06, 0x72, 0x22,
        0x25, 0x37, 0x01, 0x37, 0x1D, 0x38, 0x08, 0x72, 0x22, 0x25, 0x37,
        0x01};
    const std::vector<std::uint8_t> seg0 = {0x00, 0x00, 0x00, 0x00};
    const std::vector<std::uint8_t> seg2 = {0x19, 0x00, 0x00, 0x00};
    const std::vector<std::uint8_t> seg3 = {0x12, 0x00, 0x00, 0x00,
                                            0x2B, 0x00, 0x00, 0x00,
                                            0x32, 0x00, 0x00, 0x00,
                                            0x3B, 0x00, 0x00, 0x00};

    model::ProgramSegment model;
    model::SupportLib library;
    library.short_name = "krnln";
    model.support_libs.push_back(library);
    model::Assembly assembly;
    assembly.tag = 0x0904D514u;
    assembly.name = "模块程序集";
    model.assemblies.push_back(assembly);
    model::Method source;
    source.tag = 0x042271BBu;
    source.owner = assembly.tag;
    source.name = "功能_文件枚举";
    const auto add_local = [&](std::uint32_t tag, std::uint32_t type,
                               std::uint8_t dims) {
        model::Variable local;
        local.tag = tag;
        local.type_code = type;
        local.dims = dims;
        source.locals.vars.push_back(local);
    };
    add_local(0x25227203u, 0x41031946u, 1);
    add_local(0x25227205u, 0x80000301u, 0);
    add_local(0x25227206u, 0x80000301u, 0);
    add_local(0x25227208u, 0x41031946u, 0);
    source.sections.data[0] = seg0;
    source.sections.data[2] = seg2;
    source.sections.data[3] = seg3;
    source.sections.data[5] = bytes;
    model.methods.push_back(source);

    auto parsed = codec::parse_e(model, nullptr);
    if (!parsed.ok()) return parsed.status();
    if (parsed.value().methods.empty()) {
        return fail("b98 index: parse_e 未产出方法");
    }
    const ast::Program& program = parsed.value();
    const ast::Stmt* body = ast::stmt_at(program, program.methods[0].body);
    if (body == nullptr || body->kids.count != 1) {
        return fail("b98 index: 方法体不是单条语句");
    }
    const ast::Stmt* stmt = ast::stmt_at(
        program, program.arena.stmt_children[body->kids.begin]);
    if (stmt == nullptr || stmt->kind != ast::StmtKind::Assign) {
        return fail("b98 index: 未解析为 Assign");
    }
    const ast::Expr* lhs = ast::expr_at(program, stmt->expr_a);
    if (lhs == nullptr || lhs->kind != ast::ExprKind::Index ||
        lhs->u8a != static_cast<std::uint8_t>(ast::IndexKind::Call)) {
        return fail("b98 index: 左值不是 Index(Call)");
    }
    const ast::Expr* call = ast::expr_at(program, lhs->expr_b);
    if (call == nullptr || call->kind != ast::ExprKind::CallExpr) {
        return fail("b98 index: 下标不是调用表达式");
    }
    const ast::NodeExtra* call_extra = ast::extra_at(program, call->extra);
    if (call_extra == nullptr ||
        static_cast<ast::CallKind>(call_extra->call_kind) !=
            ast::CallKind::ChainIndex) {
        return fail("b98 index: 调用未标记 ChainIndex");
    }
    auto emitted = codec::emit_method_code(program, program.methods[0]);
    if (!emitted.ok()) return emitted.status();
    if (emitted.value().seg5 != bytes || emitted.value().seg0 != seg0 ||
        emitted.value().seg2 != seg2 || emitted.value().seg3 != seg3) {
        return fail("b98 index: parse_e → emit_e 未逐字节回环");
    }
    return {};
}

// B136：无维数的“数组”参数（dims==0、flags bit3=数组，如真实样本
// `希尔排序_希尔排序数据_单一窗口搜索返回数据` 的 `希尔排序数据数组`）。
// ECL 把它编码成 `38 <数组> 3A 21 <自由函数>`，语义是数组下标
// `数组[call(...)]`，与 `数组.成员命令(...)` 字节形态相同。判定若只看
// dims 会漏掉这种参数，误解析为 ChainMember 成员调用，进而 codegen 在
// 存储地址路径报“不能在结构返回值上直接取地址”。必须解析为
// Index(IndexKind::Call)。
// 负例保护：同一字节形态下，非数组（flags 无 bit3、dims==0）的结构参数
// 仍必须解析为 ChainMember，确保结构返回值取址/取成员的诊断不被放宽。
Status test_b136_array_flag_param_index_call() {
    const std::vector<std::uint8_t> bytes = {
        0x6A, 0x34, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x1D, 0x38, 0x03, 0x72,
        0x22, 0x25, 0x3A, 0x21, 0xBC, 0x69, 0x22, 0x04, 0xFE, 0xFF, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x1D,
        0x38, 0x05, 0x72, 0x22, 0x25, 0x37, 0x1D, 0x38, 0x06, 0x72, 0x22,
        0x25, 0x37, 0x01, 0x37, 0x1D, 0x38, 0x08, 0x72, 0x22, 0x25, 0x37,
        0x01};
    const std::vector<std::uint8_t> seg0 = {0x00, 0x00, 0x00, 0x00};
    const std::vector<std::uint8_t> seg2 = {0x19, 0x00, 0x00, 0x00};
    const std::vector<std::uint8_t> seg3 = {0x12, 0x00, 0x00, 0x00,
                                            0x2B, 0x00, 0x00, 0x00,
                                            0x32, 0x00, 0x00, 0x00,
                                            0x3B, 0x00, 0x00, 0x00};

    // 链基 0x25227203 作为方法参数声明；flags/dims 由调用方决定。
    const auto fill_model = [&](model::ProgramSegment& model,
                                std::uint16_t base_flags,
                                std::uint8_t base_dims) {
        model::SupportLib library;
        library.short_name = "krnln";
        model.support_libs.push_back(library);
        model::Assembly assembly;
        assembly.tag = 0x0904D514u;
        assembly.name = "模块程序集";
        model.assemblies.push_back(assembly);
        model::Method method;
        method.tag = 0x042271BBu;
        method.owner = assembly.tag;
        method.name = "功能_文件枚举";
        model::Variable base;
        base.tag = 0x25227203u;
        base.type_code = 0x41031946u;
        base.flags = base_flags;
        base.dims = base_dims;
        method.params.vars.push_back(base);
        const auto add_local = [&](std::uint32_t tag, std::uint32_t type) {
            model::Variable local;
            local.tag = tag;
            local.type_code = type;
            method.locals.vars.push_back(local);
        };
        add_local(0x25227205u, 0x80000301u);
        add_local(0x25227206u, 0x80000301u);
        add_local(0x25227208u, 0x41031946u);
        method.sections.data[0] = seg0;
        method.sections.data[2] = seg2;
        method.sections.data[3] = seg3;
        method.sections.data[5] = bytes;
        model.methods.push_back(method);
    };

    const auto find_assign_lhs = [](const ast::Program& program,
                                    std::string_view tag)
        -> common::Result<ast::ExprId> {
        const ast::Stmt* body =
            ast::stmt_at(program, program.methods[0].body);
        if (body == nullptr || body->kids.count != 1) {
            return common::Status::failure(std::string(tag) +
                                           ": 方法体不是单条语句");
        }
        const ast::Stmt* stmt =
            ast::stmt_at(program,
                         program.arena.stmt_children[body->kids.begin]);
        if (stmt == nullptr || stmt->kind != ast::StmtKind::Assign) {
            return common::Status::failure(std::string(tag) +
                                           ": 未解析为 Assign");
        }
        return stmt->expr_a;
    };

    // 正例：数组参数（flags bit3=8，dims==0）→ Index(Call)。
    {
        model::ProgramSegment model;
        fill_model(model, 8, 0);
        auto parsed = codec::parse_e(model, nullptr);
        if (!parsed.ok()) return parsed.status();
        const ast::Program& program = parsed.value();
        if (program.methods.empty()) {
            return fail("b136 array-param: parse_e 未产出方法");
        }
        auto lhs_id = find_assign_lhs(program, "b136 array-param");
        if (!lhs_id.ok()) return lhs_id.status();
        const ast::Expr* lhs = ast::expr_at(program, lhs_id.value());
        if (lhs == nullptr || lhs->kind != ast::ExprKind::Index ||
            lhs->u8a != static_cast<std::uint8_t>(ast::IndexKind::Call)) {
            return fail("b136 array-param: 数组标志参数未解析为 Index(Call)");
        }
        const ast::Expr* call = ast::expr_at(program, lhs->expr_b);
        if (call == nullptr || call->kind != ast::ExprKind::CallExpr) {
            return fail("b136 array-param: 下标不是调用表达式");
        }
        const ast::NodeExtra* extra = ast::extra_at(program, call->extra);
        if (extra == nullptr ||
            static_cast<ast::CallKind>(extra->call_kind) !=
                ast::CallKind::ChainIndex) {
            return fail(
                "b136 array-param: 调用未标记 ChainIndex (kind=" +
                std::to_string(extra != nullptr ? extra->call_kind : 255) + ")");
        }
        auto emitted = codec::emit_method_code(program, program.methods[0]);
        if (!emitted.ok()) return emitted.status();
        if (emitted.value().seg5 != bytes ||
            emitted.value().seg0 != seg0 ||
            emitted.value().seg2 != seg2 ||
            emitted.value().seg3 != seg3) {
            return fail("b136 array-param: parse_e → emit_e 未逐字节回环");
        }
    }

    // 负例：非数组结构参数（flags 无 bit3、dims==0）→ 仍为 ChainMember。
    {
        model::ProgramSegment model;
        fill_model(model, 0, 0);
        auto parsed = codec::parse_e(model, nullptr);
        if (!parsed.ok()) return parsed.status();
        const ast::Program& program = parsed.value();
        if (program.methods.empty()) {
            return fail("b136 non-array: parse_e 未产出方法");
        }
        auto lhs_id = find_assign_lhs(program, "b136 non-array");
        if (!lhs_id.ok()) return lhs_id.status();
        const ast::Expr* lhs = ast::expr_at(program, lhs_id.value());
        if (lhs == nullptr || lhs->kind != ast::ExprKind::CallExpr) {
            return fail("b136 non-array: 非数组基被误解析为数组下标");
        }
        const ast::NodeExtra* extra = ast::extra_at(program, lhs->extra);
        if (extra == nullptr ||
            static_cast<ast::CallKind>(extra->call_kind) !=
                ast::CallKind::ChainMember) {
            return fail("b136 non-array: 非数组基未保持 ChainMember");
        }
    }
    return {};
}

Status test_w12_rejections() {
    // 未绑定 Ref。
    {
        W12TinyAst tiny;
        if (auto status = build_w12_tiny_ast(tiny, false, 0); !status.ok()) {
            return status;
        }
        tiny.program.arena.refs[tiny.callee - 1].bound = 0;
        auto emitted = codec::emit_method_code(tiny.program,
                                               tiny.program.methods[0]);
        if (emitted.ok()) {
            return fail("w12 reject: 未绑定 Ref 未被拒绝");
        }
        if (emitted.status().message().find("method=0x") ==
            std::string::npos) {
            return fail("w12 reject: 错误缺少方法 TAG: " +
                        emitted.status().to_string());
        }
        ++g_w12_stats.rejected;
    }

    // RawStmt 空区间。
    {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        ast::Stmt raw;
        raw.kind = ast::StmtKind::RawStmt;
        raw.offset = 0;
        const ast::StmtId raw_id = builder.add_stmt(raw);
        const ast::StmtId stmts[1] = {raw_id};
        ast::Stmt root;
        root.kind = ast::StmtKind::Block;
        root.offset = 0;
        root.kids = builder.add_stmt_children(
            std::span<const ast::StmtId>(stmts, 1));
        const ast::StmtId body = builder.add_stmt(root);
        ast::Method method;
        method.name = builder.intern("W12空Raw");
        method.tag = 0x04010098u;
        method.body = body;
        method.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
        program.methods.push_back(method);
        auto emitted =
            codec::emit_method_code(program, program.methods[0]);
        if (emitted.ok()) {
            return fail("w12 reject: RawStmt 空区间未被拒绝");
        }
        ++g_w12_stats.rejected;
    }

    // 结构非法：Binary 实参数不是 2。
    {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        ast::Ref variable;
        variable.tag = 0x25010001u;
        variable.kind = ast::RefKind::Variable;
        variable.bound = 1;
        variable.name = builder.intern("x");
        const ast::RefId variable_ref = builder.add_ref(variable);
        ast::Expr lhs;
        lhs.kind = ast::ExprKind::RefExpr;
        lhs.source = 0x1D;
        lhs.ref = variable_ref;
        const ast::ExprId lhs_id = builder.add_expr(lhs);
        ast::Expr empty;
        empty.kind = ast::ExprKind::Literal;
        empty.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Empty);
        const ast::ExprId empty_id = builder.add_expr(empty);
        ast::Ref op;
        op.tag = 19;
        op.kind = ast::RefKind::Core;
        op.bound = 1;
        op.name = builder.intern("加");
        const ast::RefId op_ref = builder.add_ref(op);
        ast::Expr binary;
        binary.kind = ast::ExprKind::Binary;
        binary.ref = op_ref;
        binary.u16a = 19;
        const ast::ExprId one_arg[1] = {empty_id};
        binary.kids = builder.add_expr_children(
            std::span<const ast::ExprId>(one_arg, 1));
        const ast::ExprId binary_id = builder.add_expr(binary);
        ast::Stmt assign;
        assign.kind = ast::StmtKind::Assign;
        assign.expr_a = lhs_id;
        assign.expr_b = binary_id;
        const ast::StmtId assign_id = builder.add_stmt(assign);
        const ast::StmtId stmts[1] = {assign_id};
        ast::Stmt root;
        root.kind = ast::StmtKind::Block;
        root.kids = builder.add_stmt_children(
            std::span<const ast::StmtId>(stmts, 1));
        const ast::StmtId body = builder.add_stmt(root);
        ast::Method method;
        method.name = builder.intern("W12坏Binary");
        method.tag = 0x04010097u;
        method.body = body;
        method.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
        program.methods.push_back(method);
        auto emitted =
            codec::emit_method_code(program, program.methods[0]);
        if (emitted.ok()) {
            return fail("w12 reject: 非法 Binary 未被拒绝");
        }
        ++g_w12_stats.rejected;
    }
    return {};
}

// ---------- W27c1：FromTxt 六段现算（3 个典型用例） ----------

Status test_w12_probe_set() {
    struct Probe {
        const char* relative;
        const char* name;
    };
    const Probe probes[] = {
        {"test2/console.e", "console.e"},
        {"test2/dll.e", "dll.e"},
        {"test2/ec.e", "ec.e"},
        {"test2/epk.e", "epk.e"},
        {"test2/test1.e", "test1.e"},
        {"test2/test2.e", "test2.e"},
        {"test2/test3.e", "test3.e"},
        {"test2/test4.e", "test4.e"},
        {"test2/test5.e", "test5.e"},
        {"test/edge.e", "edge.e"},
        {"test/edge配置.e", "edge配置.e"},
        {"test/zyHashTable.e", "zyHashTable.e"},
        {"test3/客户端自用版本 - 关检融合版_.e", "客户端自用版本 - 关检融合版_.e"},
        {"test3/接单系统 - 报文版 - 模块化.e", "接单系统 - 报文版 - 模块化.e"},
    };
    std::vector<std::string> roots;
    const std::string desktop = w9_desktop_root();
    if (!desktop.empty()) roots.push_back(desktop);
    roots.push_back("..");
    std::string root;
    for (const std::string& candidate : roots) {
        const std::string first =
            common::path_join(common::path_join(candidate, "test2"), "console.e");
        if (common::path_exists(first)) {
            root = candidate;
            break;
        }
    }
    if (root.empty()) return {};

    std::size_t found = 0;
    double largest_ms = 0.0;
    std::size_t largest_bytes = 0;
    for (const Probe& probe : probes) {
        const std::string path = common::path_join(root, probe.relative);
        if (!common::path_exists(path)) continue;
        ++found;
        const auto start = BenchClock::now();
        auto bytes = common::read_all(path);
        if (!bytes.ok()) return bytes.status();
        const std::size_t file_size = bytes.value().size();
        container::Container container;
        if (auto status = container.parse_buffer(bytes.take()); !status.ok()) {
            return status;
        }
        std::size_t program_index = container.segment_count();
        std::size_t resource_index = container.segment_count();
        for (std::size_t i = 0; i < container.segment_count(); ++i) {
            if (container.segments()[i].type_tag ==
                model::kProgramSegmentTypeTag) {
                program_index = i;
            } else if (container.segments()[i].type_tag ==
                       model::kResourceSegmentTypeTag) {
                resource_index = i;
            }
        }
        if (program_index == container.segment_count()) {
            return fail(std::string("w12 probe ") + probe.name +
                        ": 找不到程序段");
        }
        auto program_model = model::ProgramSegment::parse(
            container.data(program_index));
        if (!program_model.ok()) return program_model.status();
        model::ResourceSegment resource_model;
        const model::ResourceSegment* resource = nullptr;
        if (resource_index != container.segment_count()) {
            auto parsed_resource =
                model::ResourceSegment::parse(container.data(resource_index));
            if (!parsed_resource.ok()) return parsed_resource.status();
            resource_model = parsed_resource.take();
            resource = &resource_model;
        }
        auto parsed = codec::parse_e(program_model.value(), resource);
        if (!parsed.ok()) return parsed.status();
        std::unordered_map<std::uint32_t, std::size_t> model_by_tag;
        model_by_tag.reserve(program_model.value().methods.size() * 2 + 1);
        for (std::size_t i = 0; i < program_model.value().methods.size(); ++i) {
            model_by_tag.emplace(program_model.value().methods[i].tag, i);
        }
        for (const ast::Method& method : parsed.value().methods) {
            const auto found_tag = model_by_tag.find(method.tag);
            if (found_tag == model_by_tag.end()) {
                return fail(std::string("w12 probe ") + probe.name +
                            ": 模型缺少方法 " + w12_hex(method.tag));
            }
            codec::EmitMethodReport report;
            auto emitted =
                codec::emit_method_code(parsed.value(), method, &report);
            if (!emitted.ok()) {
                return fail(std::string("w12 probe ") + probe.name + ": " +
                            emitted.status().to_string());
            }
            const model::Method& source =
                program_model.value().methods[found_tag->second];
            const codec::MethodCodeBytes& output = emitted.value();
            bool identical = true;
            for (std::size_t segment = 0; segment < 6; ++segment) {
                const std::span<const std::uint8_t> actual =
                    w12_segment_span(output, segment);
                const std::vector<std::uint8_t>& expected =
                    source.sections.data[segment];
                if (actual.size() != expected.size() ||
                    (!actual.empty() &&
                     std::memcmp(actual.data(), expected.data(),
                                 actual.size()) != 0)) {
                    identical = false;
                    break;
                }
            }
            if (method.extra.code_len != output.seg5.size()) {
                identical = false;
            }
            if (!report.registry_identical || !report.code_len_matches) {
                identical = false;
            }
            ++g_w12_stats.probe_methods;
            if (identical) {
                ++g_w12_stats.probe_identical;
            } else {
                return fail(std::string("w12 probe ") + probe.name +
                            ": 方法 " + w12_hex(method.tag) +
                            " 六段不一致" +
                            (report.detail.empty() ? "" : "（" + report.detail + "）"));
            }
        }
        const double milliseconds = elapsed_ms(start, BenchClock::now());
        if (file_size > largest_bytes) {
            largest_bytes = file_size;
            largest_ms = milliseconds;
        }
    }
    g_w12_stats.probe_files = found;
    g_w12_stats.probe_ms = largest_ms;
    g_w12_stats.probe_bytes = largest_bytes;
    if (found == std::size(probes)) {
        if (g_w12_stats.probe_methods != 12280 ||
            g_w12_stats.probe_identical != 12280) {
            return fail("w12 probe: methods=" +
                        std::to_string(g_w12_stats.probe_methods) +
                        " identical=" +
                        std::to_string(g_w12_stats.probe_identical) +
                        "（期望 12280/12280）");
        }
    }
    if (largest_bytes > 0 && largest_ms > 1000.0) {
        return fail("w12 probe: parse+emit 超过 1000ms: " +
                    std::to_string(largest_ms));
    }
    return {};
}

Status test_w12_cli_emit() {
    auto usage = run_cli({"emit-e"});
    if (usage.code != 2) {
        return fail("w12 emit-e usage exit is not 2");
    }
    std::vector<std::string> roots;
    const std::string desktop = w9_desktop_root();
    if (!desktop.empty()) roots.push_back(desktop);
    roots.push_back("..");
    std::string root;
    for (const std::string& candidate : roots) {
        if (common::path_exists(common::path_join(
                common::path_join(candidate, "test2"), "console.e"))) {
            root = candidate;
            break;
        }
    }
    if (root.empty()) return {};
    const std::string input =
        common::path_join(common::path_join(root, "test2"), "console.e");

    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w12 emit-e: 无法创建临时目录");
    const std::string output = common::path_join(directory, "console.e");
    auto result = run_cli({"emit-e", input, output});
    if (result.code != 0 ||
        result.out.find("identical=yes") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("w12 emit-e: code=" + std::to_string(result.code) +
                    " out=" + result.out + " err=" + result.err);
    }
    auto original = common::read_all(input);
    auto rebuilt = common::read_all(output);
    remove_directory_tree(directory);
    if (!original.ok()) return original.status();
    if (!rebuilt.ok()) return rebuilt.status();
    if (auto status = expect_bytes_equal(rebuilt.value(), original.value(),
                                         "w12 emit-e sha");
        !status.ok()) {
        return status;
    }
    auto missing = run_cli(
        {"emit-e", input + ".missing", output});
    if (missing.code != 3) {
        return fail("w12 emit-e missing input exit is not 3");
    }
    return {};
}
// ---------- W13C：段 5 非法块 / 缺循环尾 / 伪装代码诊断 ----------
Status test_w13c_seg5_diagnostics() {
    model::ProgramSegment program;
    model::SupportLib library;
    library.short_name = "krnln";
    program.support_libs.push_back(library);
    model::Assembly assembly;
    assembly.tag = 0x09010001u;
    assembly.name = "程序集1";
    program.assemblies.push_back(assembly);

    auto add_method = [&](std::uint32_t tag, std::string_view name,
                          W9Code& code) {
        model::Method method;
        method.tag = tag;
        method.owner = assembly.tag;
        method.name = std::string(name);
        method.sections.data[0] = std::move(code.s0);
        method.sections.data[5] = std::move(code.code);
        program.methods.push_back(method);
    };

    // 1) 缺循环尾：70 头 + 空参 + 直接 EOF。
    W9Code loop;
    loop.b(0x70);
    loop.w32(7);
    for (int i = 0; i < 8; ++i) loop.b(0);
    loop.w32(1);
    loop.b(0);
    loop.b(0x01);
    add_method(0x04010021u, "缺循环尾", loop);

    // 2) 块头错位：块尾字节 51 出现在语句位置。
    W9Code mismatch;
    mismatch.b(0x51);
    add_method(0x04010022u, "块尾错位", mismatch);

    // 3) 伪装代码：flags=0x40 文本行但新/旧布局都非法（长度 0）。
    W9Code disguised;
    disguised.b(0x6A);
    disguised.w32(0);
    disguised.w16(0xFFFF);
    disguised.w16(0x0040);
    disguised.w32(0);
    disguised.w32(0);
    add_method(0x04010023u, "伪装代码", disguised);

    auto parsed = codec::parse_e(program, nullptr);
    if (!parsed.ok()) {
        return fail("w13c seg5: parse: " + parsed.status().to_string());
    }
    auto parsed_again = codec::parse_e(program, nullptr);
    if (!parsed_again.ok()) {
        return fail("w13c seg5: parse2: " +
                    parsed_again.status().to_string());
    }
    const std::vector<ast::Diagnostic>& first =
        parsed.value().diagnostics;
    const std::vector<ast::Diagnostic>& second =
        parsed_again.value().diagnostics;

    // 连跑两次：错误码/文案/位置必须逐条相同。
    if (first.size() != second.size()) {
        return fail("w13c seg5: 两次诊断条数不一致 " +
                    std::to_string(first.size()) + " vs " +
                    std::to_string(second.size()));
    }
    for (std::size_t i = 0; i < first.size(); ++i) {
        if (first[i].segment != second[i].segment ||
            first[i].offset != second[i].offset ||
            first[i].method != second[i].method ||
            first[i].message != second[i].message) {
            return fail("w13c seg5: 第 " + std::to_string(i) +
                        " 条诊断不稳定: " + first[i].message + " / " +
                        second[i].message);
        }
    }

    bool loop_tail = false;
    bool block_invalid = false;
    bool disguised_code = false;
    bool layout_invalid = false;
    for (const ast::Diagnostic& diagnostic : first) {
        if (diagnostic.message.rfind("PARSE_LOOP_TAIL_MISSING", 0) == 0) {
            loop_tail = true;
            if (diagnostic.method != 1 || diagnostic.segment != 5 ||
                diagnostic.message.find("缺循环尾") == std::string::npos ||
                diagnostic.message.find(":seg5@") == std::string::npos) {
                return fail("w13c seg5: 缺循环尾诊断不符 @" +
                            std::to_string(diagnostic.offset) + " " +
                            diagnostic.message);
            }
        }
        if (diagnostic.message.rfind("PARSE_BLOCK_INVALID", 0) == 0) {
            block_invalid = true;
        }
        if (diagnostic.message.find("PARSE_DISGUISED_CODE") !=
            std::string::npos) {
            disguised_code = true;
            if (diagnostic.message.find("文本代码行布局非法") !=
                std::string::npos) {
                layout_invalid = true;
                if (diagnostic.method != 3 || diagnostic.segment != 5 ||
                    diagnostic.offset != 0) {
                    return fail("w13c seg5: 伪装代码诊断位置不符 @" +
                                std::to_string(diagnostic.offset) + " " +
                                diagnostic.message);
                }
            }
        }
    }
    if (!loop_tail || !block_invalid || !disguised_code ||
        !layout_invalid) {
        std::string dump;
        for (const ast::Diagnostic& diagnostic : first) {
            dump += " | @" + std::to_string(diagnostic.offset) + " m" +
                    std::to_string(diagnostic.method) + " " +
                    diagnostic.message;
        }
        return fail("w13c seg5: 缺少诊断 loop=" +
                    std::to_string(loop_tail ? 1 : 0) + " block=" +
                    std::to_string(block_invalid ? 1 : 0) + " disguised=" +
                    std::to_string(disguised_code ? 1 : 0) + " layout=" +
                    std::to_string(layout_invalid ? 1 : 0) + dump);
    }
    return {};
}

// ---------- C10-4b-1：成员命令结果作接收者（链式接收者） ----------
//
// ECL 1.2.5.7 实测（tmp/c104b1_ecl，static make exit=1）：
//   `b ＝ o.读属性 ("responseBody").取字节集 ()`
// 合法字节形态（外层调用无 36，首实参就是链调用）：
//   21 取字节集(628) 38 0500FFFE 3A 21 读属性(593) 38 <o> 37 "x" 01 37
//   16 01
// OBJ 中 __krnln_fnObjGetProperty → __krnln_fnVariantGetBin，接收者链
// 语义成立。见 docs/reference/c104b1-chain-receiver.md。
//
// 另有模块克隆旧形态（t2e 曾把克隆体按 FromTxt 发射）：
//   21 取字节集 36 38 <o> 3A 21 读属性 36 "x" 16 01 37 01
// 链基是具体对象、实参表不含接收者；链基即接收者。
namespace {

struct C104b1ChainBytes {
    std::vector<std::uint8_t> code;
    std::uint32_t outer_offset = 0;
};

Status build_c104b1_chain_code(C104b1ChainBytes& out, bool legacy) {
    constexpr std::uint32_t kLocalB = 0x25010001u;
    constexpr std::uint32_t kLocalO = 0x25010002u;
    constexpr std::uint32_t kPlaceholder = 0x0500FFFEu;
    constexpr std::uint32_t kCmdGetBin = 628u;   // 取字节集（成员命令）
    constexpr std::uint32_t kCmdGetProp = 593u;  // 读属性（成员命令）
    W9Code c;
    c.stmt6a(52, 0);  // 6A 赋值
    c.b(0x36);
    c.value_variable(kLocalB);
    out.outer_offset = c.pos();
    c.value_call21(kCmdGetBin, 0);
    if (legacy) {
        // 旧 ecxx 形态：36 + 具体链基（实参表无接收者）。
        c.b(0x36);
        c.b(0x38);
        c.w32(kLocalO);
    } else {
        // ECL 形态：无 36，隐式 self 占位链基，接收者在实参表首位。
        c.b(0x38);
        c.w32(kPlaceholder);
    }
    c.b(0x3A);
    c.value_call21(kCmdGetProp, 0);
    if (legacy) {
        c.b(0x36);
        c.value_text("responseBody");
        c.b(0x16);
        c.b(0x01);
        c.b(0x37);
        c.b(0x01);
    } else {
        c.b(0x38);
        c.w32(kLocalO);
        c.b(0x37);
        c.value_text("responseBody");
        c.b(0x01);
        c.b(0x37);
        c.b(0x16);
        c.b(0x01);
    }
    c.b(0x01);  // 赋值语句参数表终止符
    out.code = std::move(c.code);
    return {};
}

Status build_c104b1_chain_model(model::ProgramSegment& program,
                                const std::vector<std::uint8_t>& code) {
    model::Assembly assembly;
    assembly.tag = 0x09010001u;
    assembly.name = "程序集1";
    assembly.method_tags = {0x04010001u};
    program.assemblies.push_back(assembly);
    model::Method method;
    method.tag = 0x04010001u;
    method.owner = assembly.tag;
    method.name = "链式接收者";
    method.return_type = 0x80000301u;
    method.locals.vars.push_back(w9_make_variable(0x25010001u, "b",
                                                  0x80000005u));
    method.locals.vars.push_back(w9_make_variable(0x25010002u, "o",
                                                  0x00010030u));
    method.sections.data[5] = code;
    program.methods.push_back(std::move(method));
    return {};
}

}  // namespace

// 两种字节形态都必须把首实参链调用识别为接收者：
//   - 外层 CallExpr 是 ReceiverExpr，expr_a == 实参表首项；
//   - 链调用是 ChainMember，链基是占位（ECL 形态）或具体对象（旧形态）。
Status test_c104b1_chain_receiver_parse() {
    for (const bool legacy : {false, true}) {
        const char* form = legacy ? "legacy" : "ecl";
        C104b1ChainBytes bytes;
        if (auto status = build_c104b1_chain_code(bytes, legacy);
            !status.ok()) {
            return status;
        }
        model::ProgramSegment model;
        if (auto status = build_c104b1_chain_model(model, bytes.code);
            !status.ok()) {
            return status;
        }
        auto parsed = codec::parse_e(model, nullptr);
        if (!parsed.ok()) return parsed.status();
        const ast::Program& program = parsed.value();
        if (program.methods.size() != 1) {
            return fail(std::string("c104b1 ") + form + ": 方法数不符");
        }
        const ast::Method& method = program.methods[0];
        const ast::Stmt* body = ast::stmt_at(program, method.body);
        if (body == nullptr || body->kind != ast::StmtKind::Block ||
            body->kids.count != 1) {
            return fail(std::string("c104b1 ") + form + ": 方法体不符");
        }
        const ast::Stmt* assign = ast::stmt_at(
            program,
            program.arena.stmt_children[body->kids.begin]);
        if (assign == nullptr || assign->kind != ast::StmtKind::Assign) {
            std::string dump;
            for (const ast::Diagnostic& diagnostic : program.diagnostics) {
                dump += " | @" + std::to_string(diagnostic.offset) + " " +
                        diagnostic.message;
            }
            return fail(std::string("c104b1 ") + form + ": 首语句不是赋值（kind=" +
                        std::to_string(assign != nullptr
                                           ? static_cast<int>(assign->kind)
                                           : -1) +
                        " stmts=" + std::to_string(body->kids.count) + dump +
                        "）");
        }
        const ast::Expr* outer = ast::expr_at(program, assign->expr_b);
        if (outer == nullptr || outer->kind != ast::ExprKind::CallExpr) {
            return fail(std::string("c104b1 ") + form + ": 右值不是调用");
        }
        const ast::NodeExtra* outer_extra =
            ast::extra_at(program, outer->extra);
        if (outer_extra == nullptr ||
            static_cast<ast::CallKind>(outer_extra->call_kind) !=
                ast::CallKind::ReceiverExpr) {
            return fail(std::string("c104b1 ") + form +
                        ": 外层调用未识别为接收者形态（call_kind=" +
                        std::to_string(outer_extra != nullptr
                                           ? outer_extra->call_kind
                                           : 0xFF) +
                        "）");
        }
        const ast::Expr* inner = ast::expr_at(program, outer->expr_a);
        if (inner == nullptr || inner->kind != ast::ExprKind::CallExpr) {
            return fail(std::string("c104b1 ") + form + ": 接收者不是调用");
        }
        const ast::NodeExtra* inner_extra =
            ast::extra_at(program, inner->extra);
        if (inner_extra == nullptr ||
            static_cast<ast::CallKind>(inner_extra->call_kind) !=
                ast::CallKind::ChainMember) {
            return fail(std::string("c104b1 ") + form +
                        ": 内层调用不是 ChainMember");
        }
        const ast::Expr* base = ast::expr_at(program, inner->expr_a);
        if (base == nullptr || base->kind != ast::ExprKind::RefExpr) {
            return fail(std::string("c104b1 ") + form + ": 链基不是变量");
        }
        const ast::Ref* base_ref = ast::ref_at(program, base->ref);
        const std::uint32_t expect_base =
            legacy ? 0x25010002u : 0x0500FFFEu;
        if (base_ref == nullptr || base_ref->tag != expect_base) {
            return fail(std::string("c104b1 ") + form + ": 链基 TAG 不符 0x" +
                        std::to_string(base_ref != nullptr ? base_ref->tag : 0));
        }
        // FromE 回环：parse_e → emit_method_code 逐字节相同。
        auto emitted = codec::emit_method_code(program, method);
        if (!emitted.ok()) return emitted.status();
        if (emitted.value().seg5 != bytes.code) {
            const std::vector<std::uint8_t>& got = emitted.value().seg5;
            std::size_t first = 0;
            while (first < got.size() && first < bytes.code.size() &&
                   got[first] == bytes.code[first]) {
                ++first;
            }
            std::string hex;
            for (std::size_t i = first; i < got.size() && i < first + 12;
                 ++i) {
                static constexpr char kDigits[] = "0123456789ABCDEF";
                hex += kDigits[got[i] >> 4];
                hex += kDigits[got[i] & 0xF];
                hex += ' ';
            }
            hex += "| want ";
            for (std::size_t i = first; i < bytes.code.size() &&
                                     i < first + 12;
                 ++i) {
                static constexpr char kDigits[] = "0123456789ABCDEF";
                hex += kDigits[bytes.code[i] >> 4];
                hex += kDigits[bytes.code[i] & 0xF];
                hex += ' ';
            }
            return fail(std::string("c104b1 ") + form +
                        ": seg5 回环不一致（got " +
                        std::to_string(got.size()) + " vs " +
                        std::to_string(bytes.code.size()) +
                        " first_diff=@" + std::to_string(first) + " " + hex +
                        "）");
        }
    }
    return {};
}

// ---------- R20/A4：旧 0x200 自身公开迁移与模块全局保留 ----------

struct R20Global {
    std::uint32_t tag = 0;
    std::uint16_t flags = 0;
    std::string_view name;
};

Status r20_build_global_program(const std::vector<R20Global>& globals,
                                bool module_ec,
                                std::vector<std::uint8_t>& out) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    for (const R20Global& global : globals) {
        ast::VarDecl decl;
        decl.tag = global.tag;
        decl.type = 0x80000301u;
        decl.flags = global.flags;
        decl.name = builder.intern(global.name);
        program.vars.push_back(decl);
    }
    program.globals.begin = 0;
    program.globals.count = static_cast<std::uint32_t>(globals.size());
    writer::ProgramWriteRequest request;
    request.program = &program;
    request.module_ec = module_ec;
    auto written = writer::write_program_segment(request);
    if (!written.ok()) return written.status();
    out = written.take();
    return {};
}

struct R20ParsedGlobal {
    std::uint32_t tag = 0;
    std::uint32_t flags = 0;
    bool has_name = false;
};

Status r20_parse_global_program(std::vector<std::uint8_t> bytes,
                                std::vector<R20ParsedGlobal>& globals) {
    auto parsed_model = model::ProgramSegment::parse(bytes);
    if (!parsed_model.ok()) return parsed_model.status();
    auto parsed = codec::parse_e(parsed_model.value(), nullptr);
    if (!parsed.ok()) return parsed.status();
    globals.clear();
    for (std::uint32_t i = 0; i < parsed.value().globals.count; ++i) {
        const ast::VarDecl& var =
            parsed.value().vars[parsed.value().globals.begin + i];
        globals.push_back({var.tag, var.flags, var.name != 0});
    }
    return {};
}

// 旧 t2e（<=253b1ff）产物：无 0x0C 归属，0x200 是旧编码的“自身公开”，
// 读取时必须归一为 0x100（否则 e2t/ec 把它当私有清名）。
Status test_r20_legacy_global_flag_migrate() {
    constexpr const char* kLabel = "r20_legacy_global_flag_migrate";
    std::vector<std::uint8_t> bytes;
    if (auto status = r20_build_global_program(
            {{0x05010001u, 0x200u, "g_pub"}}, false, bytes);
        !status.ok()) {
        return fail(std::string(kLabel) + ": " + status.to_string());
    }
    const model::ModuleInfo no_modules;
    const model::ModuleInfoScope scope(&no_modules);
    std::vector<R20ParsedGlobal> globals;
    if (auto status = r20_parse_global_program(std::move(bytes), globals);
        !status.ok()) {
        return fail(std::string(kLabel) + ": " + status.to_string());
    }
    if (globals.size() != 1) {
        return fail(std::string(kLabel) + ": 全局数量 " +
                    std::to_string(globals.size()));
    }
    if (globals[0].flags != 0x100u) {
        return fail(std::string(kLabel) + ": flags=" +
                    std::to_string(globals[0].flags) + "（应为 0x100）");
    }
    if (!globals[0].has_name) {
        return fail(std::string(kLabel) + ": 公开名丢失");
    }
    return {};
}

// 负例：TAG 落在 0x0C 记录 0x05 区间内的 0x200 是真模块全局，必须保留；
// 区间外的 0x200 才迁移。
Status test_r20_module_global_flag_kept() {
    constexpr const char* kLabel = "r20_module_global_flag_kept";
    std::vector<std::uint8_t> bytes;
    if (auto status = r20_build_global_program(
            {{0x05010001u, 0x200u, ""}, {0x05010003u, 0x200u, ""}}, false,
            bytes);
        !status.ok()) {
        return fail(std::string(kLabel) + ": " + status.to_string());
    }
    model::ModuleInfo info;
    model::ModuleRecord record;
    record.spaces.push_back({0x05010001u, 2u});  // 覆盖 tag 0x05010001/2
    info.modules.modules.push_back(std::move(record));
    const model::ModuleInfoScope scope(&info);
    std::vector<R20ParsedGlobal> globals;
    if (auto status = r20_parse_global_program(std::move(bytes), globals);
        !status.ok()) {
        return fail(std::string(kLabel) + ": " + status.to_string());
    }
    if (globals.size() != 2) {
        return fail(std::string(kLabel) + ": 全局数量 " +
                    std::to_string(globals.size()));
    }
    if (globals[0].flags != 0x200u) {
        return fail(std::string(kLabel) + ": 区间内模块全局 flags=" +
                    std::to_string(globals[0].flags) + "（应保留 0x200）");
    }
    if (globals[1].flags != 0x100u) {
        return fail(std::string(kLabel) + ": 区间外 flags=" +
                    std::to_string(globals[1].flags) + "（应为 0x100）");
    }
    return {};
}

// `.ec` 永不携带 `.e` 专用位 0x200；且 0x200 不是公开位（清 name/remark）。
Status test_r20_ec_global_flag_clear() {
    constexpr const char* kLabel = "r20_ec_global_flag_clear";
    std::vector<std::uint8_t> bytes;
    if (auto status = r20_build_global_program(
            {{0x05010001u, 0x200u, "g_pub"}}, true, bytes);
        !status.ok()) {
        return fail(std::string(kLabel) + ": " + status.to_string());
    }
    auto parsed = model::ProgramSegment::parse(bytes);
    if (!parsed.ok()) {
        return fail(std::string(kLabel) + ": " + parsed.status().to_string());
    }
    const std::vector<model::GlobalVar>& globals = parsed.value().globals;
    if (globals.size() != 1) {
        return fail(std::string(kLabel) + ": 全局数量 " +
                    std::to_string(globals.size()));
    }
    if ((globals[0].flags & 0x200u) != 0) {
        return fail(std::string(kLabel) + ": 0x200 泄露 flags=" +
                    std::to_string(globals[0].flags));
    }
    if (!globals[0].name.empty()) {
        return fail(std::string(kLabel) + ": 0x200 被当作公开位 name=" +
                    globals[0].name);
    }
    return {};
}

constexpr TestCase kW9Tests[] = {
    {"synthetic_ast", TestGroup::kAst, &test_w9_synthetic_ast},
    // R20/A4：旧自身公开 0x200 → 0x100；真模块全局保留 0x200；`.ec` 清 0x200。
    {"r20_legacy_global_flag_migrate", TestGroup::kAst,
     &test_r20_legacy_global_flag_migrate},
    {"r20_module_global_flag_kept", TestGroup::kAst,
     &test_r20_module_global_flag_kept},
    {"r20_ec_global_flag_clear", TestGroup::kAst,
     &test_r20_ec_global_flag_clear},
    {"invalid_ast", TestGroup::kAst, &test_w9_invalid_ast},
    {"synthetic_seg5", TestGroup::kAst, &test_w9_synthetic_seg5},
    // R23-4：0x23 原始元素字段 raw=1（元素 0）的 AST 保真与逐字节回环。
    {"r23_typeenum_raw_element", TestGroup::kAst,
     &test_r23_typeenum_raw_element},
    // C10-4b-1：`o.读属性(...).取字节集()` 的两种合法字节形态。
    {"chain_receiver", TestGroup::kAst, &test_c104b1_chain_receiver_parse},
    {"error_recovery", TestGroup::kAst, &test_w9_error_recovery},
    {"w9b_text_code", TestGroup::kAst, &test_w9b_text_code_lines},
    {"w9b_legacy_text_code", TestGroup::kAst, &test_w9b_legacy_text_code},
    {"cli_ast", TestGroup::kAst, &test_w9_cli_ast},
    {"probe_set", TestGroup::kAst, &test_w9_probe_set},
    {"bench", TestGroup::kAst, &test_w9_bench},
    {"w9c_empty_text", TestGroup::kAst, &test_w9c_empty_text_literal},
    {"w13c_seg5_diagnostics", TestGroup::kEmit,
     &test_w13c_seg5_diagnostics},
};

constexpr TestCase kW12Tests[] = {
    {"synthetic_roundtrip", TestGroup::kEmit, &test_w12_synthetic_roundtrip},
    {"mutations", TestGroup::kEmit, &test_w12_mutations},
    // t2e 模块发射：隐式 self 空链基 / 空字节集字面量 / 回环。
    {"chain_self_placeholder", TestGroup::kEmit,
     &test_w12_chain_self_placeholder},
    {"byteset_literal", TestGroup::kEmit, &test_w12_byteset_literal},
    {"chain_self_placeholder_rt", TestGroup::kEmit,
     &test_w12_chain_self_placeholder_roundtrip},
    // B98-R7：真实模块工程的两处段 5 解码缺口（紧凑赋值尾部 / 数组下标调用左值）。
    {"b98_compact_inert_tail", TestGroup::kEmit,
     &test_b98_compact_inert_tail},
    // 2026-12-12：无 6A 的尾随调用注释记录 → TextCode(0x20)，不生成代码。
    {"trailing_call_note", TestGroup::kEmit, &test_trailing_call_note},
    // 2026-12-17：idx 非 0 的文本代码行（真实样本 0x04972A56）→ TextCode。
    {"text_code_nonzero_idx", TestGroup::kEmit, &test_text_code_nonzero_idx},
    // 2026-12-17：len==0 的空文本代码行（真实样本 0x04C6D524）→ TextCode。
    {"text_code_empty", TestGroup::kEmit, &test_text_code_empty},
    // 2026-12-19：flags=0 的新布局注释行 → 注释语义 TextCode；旧布局保持
    // Comment。真实样本 0x041057BA 段 5@345。
    {"text_code_comment_flags0_new", TestGroup::kEmit,
     &test_text_code_comment_flags0_new},
    {"text_code_comment_flags0_legacy_kept", TestGroup::kEmit,
     &test_text_code_comment_flags0_legacy_kept},
    {"b98_index_call_lvalue", TestGroup::kEmit,
     &test_b98_index_call_lvalue},
    // B136：无维数“数组”参数 + `3A 21` 链基必须解析为 Index(Call)；
    // 非数组基保持 ChainMember（结构返回值取址诊断不被放宽）。
    {"b136_array_flag_param_index_call", TestGroup::kEmit,
     &test_b136_array_flag_param_index_call},
    {"rejections", TestGroup::kEmit, &test_w12_rejections},
    {"probe_set", TestGroup::kEmit, &test_w12_probe_set},
    {"cli_emit", TestGroup::kEmit, &test_w12_cli_emit},
};
void RegisterAstCodecTests(TestRegistry& registry) {
    registry.add("W9", kW9Tests);
    registry.add("W12", kW12Tests);
}

}  // namespace detail
}  // namespace ecxx::cli
