// ecxx — test_text.cpp 自测用例
#include "cli/cli_internal.h"
#include "cli/tests/dump_display_names.h"
#include "cli/tests/self_test_common.h"

#include "ast/visit.h"
#include "model/module_public.h"
#include "bind/bind.h"
#include "bind/module_import.h"
#include "codegen/data_layout.h"
#include "common/hash.h"
#include "libmeta/reader.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>

namespace ecxx::cli {
namespace detail {

W13Stats g_w13_stats;

// W26a：窗口工程 e2t（test2.e 单窗口冒烟；form 渲染在 emit_txt 内部）。

W26AStats g_w26a_stats;

ast::RefId w13_add_ref(ast::AstBuilder& builder, ast::RefKind kind,
                       std::uint32_t tag, std::string_view name,
                       std::uint16_t lib = 0, bool bound = true) {
    ast::Ref ref;
    ref.kind = kind;
    ref.tag = tag;
    ref.lib = lib;
    ref.bound = bound ? 1 : 0;
    ref.name = name.empty() ? 0 : builder.intern(name);
    return builder.add_ref(ref);
}

ast::ExprId w13_ref_expr(ast::AstBuilder& builder, ast::RefId ref) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::RefExpr;
    expr.source = 0x1D;
    expr.ref = ref;
    return builder.add_expr(expr);
}

ast::ExprId w13_double(ast::AstBuilder& builder, double value) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Double);
    expr.value = w9_double_bits(value);
    return builder.add_expr(expr);
}

ast::ExprId w13_text(ast::AstBuilder& builder, std::string_view text) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Text);
    expr.text = builder.intern(text);
    return builder.add_expr(expr);
}

ast::ExprId w13_empty(ast::AstBuilder& builder) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Empty);
    return builder.add_expr(expr);
}

ast::ExprId w13_binary(ast::AstBuilder& builder, std::uint16_t op,
                       std::string_view name, ast::ExprId lhs,
                       ast::ExprId rhs) {
    const ast::RefId ref = w13_add_ref(builder, ast::RefKind::Core, op, name);
    ast::Expr expr;
    expr.kind = ast::ExprKind::Binary;
    expr.ref = ref;
    expr.u16a = op;
    const ast::ExprId kids[2] = {lhs, rhs};
    expr.kids = builder.add_expr_children(kids);
    return builder.add_expr(expr);
}

ast::StmtId w13_assign(ast::AstBuilder& builder, ast::ExprId lhs,
                       ast::ExprId rhs) {
    ast::Stmt stmt;
    stmt.kind = ast::StmtKind::Assign;
    stmt.expr_a = lhs;
    stmt.expr_b = rhs;
    return builder.add_stmt(stmt);
}

ast::StmtId w13_call(ast::AstBuilder& builder, ast::RefId callee,
                     std::span<const ast::ExprId> args,
                     ast::MemberStyle style = ast::MemberStyle::Flat,
                     ast::ExprId receiver = 0) {
    ast::Stmt stmt;
    stmt.kind = ast::StmtKind::CallStmt;
    stmt.ref = callee;
    stmt.expr_a = receiver;
    stmt.kids = builder.add_expr_children(args);
    ast::NodeExtra extra;
    extra.member_style = static_cast<std::uint8_t>(style);
    extra.call_kind = static_cast<std::uint8_t>(ast::CallKind::Stmt);
    stmt.extra = builder.add_extra(extra);
    return builder.add_stmt(stmt);
}

ast::StmtId w13_return(ast::AstBuilder& builder, ast::ExprId value) {
    ast::Stmt stmt;
    stmt.kind = ast::StmtKind::Return;
    stmt.expr_a = value;
    return builder.add_stmt(stmt);
}

std::uint32_t w13_add_var(ast::Program& program, ast::AstBuilder& builder,
                          std::uint32_t tag, std::string_view name,
                          std::uint32_t type) {
    ast::VarDecl decl;
    decl.tag = tag;
    decl.type = type;
    decl.name = builder.intern(name);
    program.vars.push_back(decl);
    return static_cast<std::uint32_t>(program.vars.size() - 1);
}

ast::StmtId w13_root_block(ast::AstBuilder& builder,
                           std::span<const ast::StmtId> stmts) {
    ast::Stmt root;
    root.kind = ast::StmtKind::Block;
    root.kids = builder.add_stmt_children(stmts);
    return builder.add_stmt(root);
}

const text::TextFile* w13_find_file(const text::TextProject& project,
                                    std::string_view path) {
    for (const text::TextFile& file : project.files) {
        if (file.path == path) return &file;
    }
    return nullptr;
}

bool w13_has_bom(const std::vector<std::uint8_t>& bytes) {
    return bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB &&
           bytes[2] == 0xBF;
}

std::string_view w13_file_text(const text::TextFile& file) {
    if (!w13_has_bom(file.bytes)) return {};
    return std::string_view(
        reinterpret_cast<const char*>(file.bytes.data() + 3),
        file.bytes.size() - 3);
}

Status w13_expect_contains(std::string_view text, std::string_view needle,
                           std::string_view what) {
    if (text.find(needle) != std::string_view::npos) {
        ++g_w13_stats.render;
        return {};
    }
    return fail(std::string(what) + ": 缺少片段 " + std::string(needle) +
                "\n--- 实际文本 ---\n" + std::string(text));
}

Status test_w13_json() {
    const std::string_view bom = "\xEF\xBB\xBF";
    const std::string source = std::string(bom) +
        "{\"a\":1,\"b\":[\"x\",\"\\u4e2d\"],\"c\":{\"d\":true},"
        "\"e\":\"a\\\"b\\\\c\\n\"}";
    auto parsed = common::json::parse(source);
    if (!parsed.ok()) return fail("w13 json parse: " + parsed.status().to_string());
    const common::json::Value& root = parsed.value();
    if (!root.is_object()) return fail("w13 json root is not object");
    const auto* a = root.find("a");
    if (a == nullptr || a->as_int64() != 1) return fail("w13 json a mismatch");
    const auto* b = root.find("b");
    if (b == nullptr || b->items().size() != 2 ||
        b->items()[1].as_string() != "中") {
        return fail("w13 json unicode escape mismatch");
    }
    const auto* c = root.find("c");
    if (c == nullptr || c->find("d") == nullptr ||
        !c->find("d")->as_bool()) {
        return fail("w13 json nested bool mismatch");
    }
    const auto* e = root.find("e");
    if (e == nullptr || e->as_string() != "a\"b\\c\n") {
        return fail("w13 json string escape mismatch");
    }
    ++g_w13_stats.json;

    const std::string serialized = common::json::serialize(root, 4);
    if (serialized.find("\n    \"a\": 1,") == std::string::npos) {
        return fail("w13 json serialize indentation mismatch");
    }
    auto roundtrip = common::json::parse(serialized);
    if (!roundtrip.ok()) return fail("w13 json roundtrip parse failed");
    ++g_w13_stats.json;

    auto bad = common::json::parse("{\"a\":}");
    if (bad.ok()) return fail("w13 json invalid value accepted");
    if (!bad.status().offset().has_value() || *bad.status().offset() != 5) {
        return fail("w13 json error offset mismatch: " +
                    bad.status().to_string());
    }
    ++g_w13_stats.json;

    auto bad_escape = common::json::parse("\"\\q\"");
    if (bad_escape.ok()) return fail("w13 json invalid escape accepted");
    if (*bad_escape.status().offset() != 1) {
        return fail("w13 json escape offset mismatch");
    }
    ++g_w13_stats.json;
    return {};
}

// 合成一个覆盖声明、控制流、调用、常量与资源的工程。
struct W13Synth {
    ast::Program program;
    model::ProgramSegment model;
    model::ResourceSegment resource;
    text::EmitTxtOptions options;
};

Status build_w13_synth(W13Synth& out) {
    ast::AstBuilder builder(out.program.arena);
    model::SupportLib library;
    library.short_name = "krnln";
    out.model.support_libs.push_back(library);

    // 全局变量：g
    const std::uint32_t global_index =
        w13_add_var(out.program, builder, 0x05000001u, "g", 0x80000004u);
    out.program.globals = {global_index, 1};

    // 参数 a,b；局部 x,i,s,obj。
    const std::uint32_t param_a =
        w13_add_var(out.program, builder, 0x25000001u, "a", 0x80000301u);
    const std::uint32_t param_b =
        w13_add_var(out.program, builder, 0x25000002u, "b", 0x80000301u);
    const std::uint32_t local_x =
        w13_add_var(out.program, builder, 0x25000003u, "x", 0x80000301u);
    const std::uint32_t local_i =
        w13_add_var(out.program, builder, 0x25000004u, "i", 0x80000301u);
    const std::uint32_t local_s =
        w13_add_var(out.program, builder, 0x25000005u, "s", 0x80000004u);
    const std::uint32_t local_obj =
        w13_add_var(out.program, builder, 0x25000006u, "obj", 0x80000000u);
    (void)param_b;
    (void)local_i;
    (void)local_s;
    (void)local_obj;

    const ast::RefId ref_a =
        w13_add_ref(builder, ast::RefKind::Variable, 0x25000001u, "a");
    const ast::RefId ref_b =
        w13_add_ref(builder, ast::RefKind::Variable, 0x25000002u, "b");
    const ast::RefId ref_x =
        w13_add_ref(builder, ast::RefKind::Variable, 0x25000003u, "x");
    const ast::RefId ref_i =
        w13_add_ref(builder, ast::RefKind::Variable, 0x25000004u, "i");
    const ast::RefId ref_s =
        w13_add_ref(builder, ast::RefKind::Variable, 0x25000005u, "s");
    const ast::RefId ref_obj =
        w13_add_ref(builder, ast::RefKind::Variable, 0x25000006u, "obj");
    const ast::RefId ref_print = w13_add_ref(
        builder, ast::RefKind::Core, 577, "标准输出");
    const ast::RefId ref_method = w13_add_ref(
        builder, ast::RefKind::Method, 0x04000002u, "方法", 0xFFFEu);
    const ast::RefId ref_const = w13_add_ref(
        builder, ast::RefKind::Constant, 0x18000001u, "问候");

    std::vector<ast::StmtId> body;
    body.push_back(w13_assign(
        builder, w13_ref_expr(builder, ref_x),
        w13_binary(builder, 19, "加", w13_ref_expr(builder, ref_a),
                   w13_ref_expr(builder, ref_b))));

    ast::Stmt comment;
    comment.kind = ast::StmtKind::Comment;
    comment.text = builder.intern("注释");
    body.push_back(builder.add_stmt(comment));
    body.push_back(builder.add_stmt(ast::Stmt{}));  // Empty

    // 如果 (a ＞ 0) 标准输出(, "hi") 否则 x ＝ 1
    {
        ast::Stmt stmt;
        stmt.kind = ast::StmtKind::If;
        stmt.aux = 0;  // 有 .否则
        const ast::ExprId cond = w13_binary(
            builder, 41, "大于", w13_ref_expr(builder, ref_a),
            w13_double(builder, 0));
        stmt.kids = builder.add_expr_children(
            std::span<const ast::ExprId>(&cond, 1));
        const ast::ExprId args[2] = {w13_empty(builder),
                                     w13_text(builder, "hi")};
        const ast::StmtId then_stmt =
            w13_call(builder, ref_print, args);
        stmt.kids2 = builder.add_stmt_children(
            std::span<const ast::StmtId>(&then_stmt, 1));
        const ast::StmtId else_stmt = w13_assign(
            builder, w13_ref_expr(builder, ref_x), w13_double(builder, 1));
        stmt.kids3 = builder.add_stmt_children(
            std::span<const ast::StmtId>(&else_stmt, 1));
        body.push_back(builder.add_stmt(stmt));
    }

    // 判断开始 (a ＝ 1) … .判断 (a ＝ 2) … .默认
    {
        ast::Stmt stmt;
        stmt.kind = ast::StmtKind::Judge;
        const ast::ExprId first_cond = w13_binary(
            builder, 38, "等于", w13_ref_expr(builder, ref_a),
            w13_double(builder, 1));
        stmt.kids = builder.add_expr_children(
            std::span<const ast::ExprId>(&first_cond, 1));
        const ast::ExprId first_args[1] = {w13_ref_expr(builder, ref_const)};
        const ast::StmtId first_stmt =
            w13_call(builder, ref_print, first_args);
        stmt.kids3 = builder.add_stmt_children(
            std::span<const ast::StmtId>(&first_stmt, 1));

        ast::Case normal;
        const ast::ExprId normal_cond = w13_binary(
            builder, 38, "等于", w13_ref_expr(builder, ref_a),
            w13_double(builder, 2));
        normal.cond = builder.add_expr_children(
            std::span<const ast::ExprId>(&normal_cond, 1));
        const ast::StmtId normal_stmt = w13_return(builder, w13_double(builder, 0));
        normal.body = builder.add_stmt_children(
            std::span<const ast::StmtId>(&normal_stmt, 1));

        ast::Case default_case;
        default_case.is_default = 1;
        const ast::StmtId default_stmt = w13_assign(
            builder, w13_ref_expr(builder, ref_x), w13_double(builder, 3));
        default_case.body = builder.add_stmt_children(
            std::span<const ast::StmtId>(&default_stmt, 1));

        const ast::Case cases[2] = {normal, default_case};
        stmt.kids2 = builder.add_cases(cases);
        body.push_back(builder.add_stmt(stmt));
    }

    // 计次循环首 (3, i) 跳出循环 () 计次循环尾 ()
    {
        ast::Stmt stmt;
        stmt.kind = ast::StmtKind::Loop;
        stmt.u16a = 7;
        stmt.u16b = 8;
        const ast::ExprId head_args[2] = {w13_double(builder, 3),
                                          w13_ref_expr(builder, ref_i)};
        stmt.kids = builder.add_expr_children(head_args);
        const ast::RefId ref_break = w13_add_ref(
            builder, ast::RefKind::Core, 12, "跳出循环");
        ast::Stmt break_stmt;
        break_stmt.kind = ast::StmtKind::Break;
        break_stmt.ref = ref_break;
        const ast::StmtId break_id = builder.add_stmt(break_stmt);
        stmt.kids2 = builder.add_stmt_children(
            std::span<const ast::StmtId>(&break_id, 1));
        body.push_back(builder.add_stmt(stmt));
    }

    // s ＝ obj.方法 (1)
    {
        ast::Expr call;
        call.kind = ast::ExprKind::CallExpr;
        call.ref = ref_method;
        const ast::ExprId args[2] = {w13_ref_expr(builder, ref_obj),
                                     w13_double(builder, 1)};
        call.kids = builder.add_expr_children(args);
        ast::NodeExtra extra;
        extra.member_style =
            static_cast<std::uint8_t>(ast::MemberStyle::Dot);
        extra.call_kind = static_cast<std::uint8_t>(ast::CallKind::Expr);
        call.extra = builder.add_extra(extra);
        const ast::ExprId call_id = builder.add_expr(call);
        body.push_back(w13_assign(
            builder, w13_ref_expr(builder, ref_s), call_id));
    }

    body.push_back(w13_return(builder, w13_double(builder, 0)));
    const ast::StmtId root = w13_root_block(builder, body);

    ast::Method method;
    method.name = builder.intern("测试");
    method.remark = builder.intern("方法备注");
    method.tag = 0x04000001u;
    method.owner = 0x09010000u;
    method.attr = 8;  // 公开
    method.ret_type = 0x80000301u;
    method.params = {param_a, 2};
    method.locals = {local_x, 4};
    method.body = root;
    out.program.methods.push_back(method);

    ast::Assembly assembly;
    assembly.name = builder.intern("main");
    assembly.tag = 0x09010000u;
    assembly.methods = {0, 1};
    out.program.assemblies.push_back(assembly);

    ast::TypeDecl type;
    type.name = builder.intern("点");
    type.remark = builder.intern("坐标");
    type.tag = 0x41000001u;
    type.flag = 1;  // 公开
    out.program.types.push_back(type);

    ast::DllDecl dll;
    dll.name = builder.intern("Beep");
    dll.tag = 0x0A000001u;
    dll.ret_type = 0x80000301u;
    dll.dll_name = builder.intern("kernel32.dll");
    dll.func_name = builder.intern("Beep");
    const std::uint32_t dll_param = w13_add_var(
        out.program, builder, 0x45000001u, "freq", 0x80000301u);
    dll.params = {dll_param, 1};
    out.program.dlls.push_back(dll);

    ast::ConstDecl text_const;
    text_const.tag = 0x18000001u;
    text_const.kind = ast::LitKind::Text;
    text_const.name = builder.intern("问候");
    text_const.text = builder.intern("hi");
    out.program.consts.push_back(text_const);
    ast::ConstDecl number_const;
    number_const.tag = 0x18000002u;
    number_const.kind = ast::LitKind::Double;
    number_const.name = builder.intern("数量");
    number_const.value = w9_double_bits(42.5);
    out.program.consts.push_back(number_const);
    ast::ConstDecl sentinel;
    sentinel.tag = 0x18000003u;
    sentinel.kind = ast::LitKind::Empty;
    out.program.consts.push_back(sentinel);
    ast::ConstDecl resource_const;
    resource_const.tag = 0x18000004u;
    resource_const.kind = ast::LitKind::Text;
    resource_const.flags = 16;  // 文本资源
    resource_const.name = builder.intern("提示");
    resource_const.text = builder.intern("abc");
    out.program.consts.push_back(resource_const);

    model::Assembly model_assembly;
    model_assembly.tag = 0x09010000u;
    model_assembly.name = "main";
    model::Variable member;
    member.tag = 0x15000001u;
    member.type_code = 0x80000301u;
    member.name = "member";
    model_assembly.members.vars.push_back(member);
    out.model.assemblies.push_back(model_assembly);

    model::TypeDecl model_type;
    model_type.tag = 0x41000001u;
    model_type.flag = 1;
    model_type.name = "点";
    model_type.remark = "坐标";
    model::Variable type_member;
    type_member.tag = 0x35000001u;
    type_member.type_code = 0x80000301u;
    type_member.name = "x";
    model_type.members.vars.push_back(type_member);
    out.model.types.push_back(model_type);

    out.options.meta.program_type = 1;
    out.options.meta.version_major = 1;
    out.options.meta.version_minor = 7;
    out.options.meta.name = "proj";
    return {};
}

Status test_w13_synthetic_render() {
    W13Synth synth;
    if (auto status = build_w13_synth(synth); !status.ok()) return status;
    auto generated = text::emit_txt(synth.program, synth.model, synth.resource,
                                    synth.options);
    if (!generated.ok()) {
        return fail("w13 emit_txt: " + generated.status().to_string());
    }
    const text::TextProject& project = generated.value();
    g_w13_stats.files += project.file_count();
    g_w13_stats.bytes += project.total_bytes();

    const text::TextFile* code =
        w13_find_file(project, "代码/main.static.e.txt");
    if (code == nullptr) return fail("w13 code file missing");
    if (!w13_has_bom(code->bytes)) return fail("w13 code file missing BOM");
    const std::string_view text = w13_file_text(*code);
    const std::pair<std::string_view, std::string_view> expected[] = {
        {".版本 2\r\n.支持库 krnln\r\n\r\n.程序集 main\r\n",
         "代码文件头（支持库与程序集间空行）"},
        {".子程序 测试, 整数型, 公开, 方法备注\r\n", "方法头"},
        {".参数 a, 整数型\r\n.参数 b, 整数型\r\n", "参数"},
        {".局部变量 x, 整数型\r\n", "局部变量"},
        {"    x ＝ a ＋ b\r\n", "赋值/全角加"},
        {"    ' 注释\r\n", "注释"},
        {"    .如果 (a ＞ 0)\r\n", "如果"},
        {"        标准输出 (, “hi”)\r\n", "平坦调用/空参"},
        {"    .否则\r\n", "否则"},
        {"    .如果结束\r\n", "如果结束"},
        {"    .判断开始 (a ＝ 1)\r\n", "判断开始"},
        {"        标准输出 (#问候)\r\n", "常量引用"},
        {"    .判断 (a ＝ 2)\r\n", "判断分支"},
        {"    .默认\r\n", "默认"},
        {"    .判断结束\r\n", "判断结束"},
        {"    .计次循环首 (3, i)\r\n", "计次循环首"},
        {"        跳出循环 ()\r\n", "跳出循环"},
        {"    .计次循环尾 ()\r\n", "计次循环尾"},
        {"    s ＝ obj.方法 (1)\r\n", "点号成员调用"},
        {"    返回 (0)\r\n", "返回"},
    };
    for (const auto& item : expected) {
        if (auto status = w13_expect_contains(text, item.first, item.second);
            !status.ok()) {
            return status;
        }
    }

    const text::TextFile* globals = w13_find_file(project, "全局变量.e.txt");
    if (globals == nullptr) return fail("w13 globals file missing");
    if (auto status = w13_expect_contains(w13_file_text(*globals),
                                          ".全局变量 g, 文本型\r\n", "全局变量");
        !status.ok()) {
        return status;
    }
    const text::TextFile* types = w13_find_file(project, "自定义类型.e.txt");
    if (types == nullptr) return fail("w13 types file missing");
    if (auto status = w13_expect_contains(w13_file_text(*types),
                                          ".数据类型 点, 公开, 坐标\r\n", "数据类型");
        !status.ok()) {
        return status;
    }
    if (auto status = w13_expect_contains(w13_file_text(*types),
                                          ".成员 x, 整数型\r\n", "类型成员");
        !status.ok()) {
        return status;
    }
    const text::TextFile* dlls = w13_find_file(project, "DLL.e.txt");
    if (dlls == nullptr) return fail("w13 dll file missing");
    if (auto status = w13_expect_contains(
            w13_file_text(*dlls),
            ".DLL命令 Beep, 整数型, \"kernel32.dll\", \"Beep\"\r\n", "DLL 命令");
        !status.ok()) {
        return status;
    }
    if (auto status = w13_expect_contains(w13_file_text(*dlls),
                                          ".参数 freq, 整数型\r\n\r\n", "DLL 参数");
        !status.ok()) {
        return status;
    }
    const text::TextFile* constants = w13_find_file(project, "常量.e.txt");
    if (constants == nullptr) return fail("w13 constants file missing");
    const std::string_view constants_text = w13_file_text(*constants);
    if (auto status = w13_expect_contains(
            constants_text, ".常量 问候, \"hi\" ' @TAG:18000001\r\n", "文本常量");
        !status.ok()) {
        return status;
    }
    if (auto status = w13_expect_contains(
            constants_text, ".常量 数量, \"42.5\" ' @TAG:18000002\r\n", "数值常量");
        !status.ok()) {
        return status;
    }
    // 非严格 e2t：匿名常量按序号名补全（严格模式仍 @SENTINEL）。
    if (auto status = w13_expect_contains(
            constants_text, ".常量 常量1, \"\" ' @TAG:18000003\r\n",
            "匿名常量");
        !status.ok()) {
        return status;
    }
    if (auto status = w13_expect_contains(
            constants_text, ".常量 提示, \"<文本长度: 3>\" ' @TAG:18000004\r\n",
            "文本资源常量");
        !status.ok()) {
        return status;
    }
    const text::TextFile* resource = w13_find_file(project, "资源/提示.txt");
    if (resource == nullptr) return fail("w13 text resource file missing");
    if (std::string_view(reinterpret_cast<const char*>(resource->bytes.data()),
                         resource->bytes.size()) != "abc") {
        return fail("w13 text resource content mismatch");
    }
    const text::TextFile* description =
        w13_find_file(project, "资源/资源.desc.json");
    if (description == nullptr) return fail("w13 resource desc missing");
    if (auto status = w13_expect_contains(
            w13_file_text(*description),
            "\"schema\": \"ecxx-resources/1\"", "资源清单 schema");
        !status.ok()) {
        return status;
    }
    if (auto status = w13_expect_contains(
            w13_file_text(*description),
            "        \"提示\": {\r\n"
            "            \"file\": \"资源/提示.txt\",\r\n"
            "            \"kind\": \"text\",\r\n"
            "            \"type\": \"text/plain\",\r\n"
            "            \"size\": 3,\r\n"
            "            \"sha256\": "
            "\"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\",\r\n"
            "            \"encoding\": \"gbk\",\r\n"
            "            \"public\": false,\r\n"
            "            \"remark\": \"\"\r\n"
            "        }",
            "资源清单条目");
        !status.ok()) {
        return status;
    }

    // 配置：BOM + CRLF + 4 空格 + 固定键序 + 末尾无换行。
    const text::TextFile* config =
        w13_find_file(project, "配置.config.json");
    if (config == nullptr) return fail("w13 config missing");
    if (!w13_has_bom(config->bytes)) return fail("w13 config missing BOM");
    const std::string_view config_text = w13_file_text(*config);
    const std::string expected_config =
        "{\r\n"
        "    \"程序类型\": 1,\r\n"
        "    \"名称\": \"proj\",\r\n"
        "    \"作者\": \"\",\r\n"
        "    \"描述\": \"\",\r\n"
        "    \"版本\": {\r\n"
        "        \"主版本\": 1,\r\n"
        "        \"次版本\": 7\r\n"
        "    },\r\n"
        "    \"支持库\": [\r\n"
        "        \"krnln\"\r\n"
        "    ],\r\n"
        "    \"模块\": []\r\n"
        "}";
    if (config_text != expected_config) {
        return fail("w13 config 内容/键序不匹配: " + std::string(config_text));
    }
    ++g_w13_stats.json;
    ++g_w13_stats.render;

    return {};
}

Status test_w13_text_code_line() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    model::ProgramSegment model;
    model::SupportLib library;
    library.short_name = "krnln";
    model.support_libs.push_back(library);

    // 旧形态：0x500 符号名回填（方法表缺失 TAG）。
    const ast::RefId ref_missing = w13_add_ref(
        builder, ast::RefKind::Method, 0x04010014u, "", 0xFFFEu);
    const ast::ExprId args[1] = {w13_double(builder, 5)};
    const ast::StmtId call = w13_call(builder, ref_missing, args);

    // 新形态：flags=0x40 的文本代码行。
    const std::string source =
        "字节集 ＝ edgeA2W (Path)\r\n"
        "调用com (5, 取字节集地址 (字节集))";
    auto gbk = common::utf8_to_gbk(source);
    if (!gbk.ok()) return gbk.status();
    std::vector<std::uint8_t> blob;
    auto put_u16 = [&blob](std::uint16_t value) {
        blob.push_back(static_cast<std::uint8_t>(value & 0xFF));
        blob.push_back(static_cast<std::uint8_t>(value >> 8));
    };
    auto put_u32 = [&blob](std::uint32_t value) {
        for (int i = 0; i < 4; ++i) {
            blob.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF));
        }
    };
    // 新版 test.e 实测布局：无保留 u32，text_len 紧跟在 flags 之后（+9）。
    blob.push_back(0x6A);
    put_u32(0);
    put_u16(0xFFFF);
    put_u16(0x0040);
    put_u32(static_cast<std::uint32_t>(gbk.value().size() + 1));
    blob.insert(blob.end(), gbk.value().begin(), gbk.value().end());
    blob.push_back(0);
    put_u32(0);
    blob.push_back(0x36);
    blob.push_back(0x01);

    ast::Stmt raw;
    raw.kind = ast::StmtKind::RawStmt;
    raw.kids = builder.add_blob(blob);
    const ast::StmtId raw_id = builder.add_stmt(raw);
    const ast::StmtId root = w13_root_block(builder,
                                            std::span<const ast::StmtId>(
                                                &raw_id, 1));

    ast::Method method;
    method.name = builder.intern("子程序1");
    method.tag = 0x04000001u;
    method.owner = 0x09010000u;
    method.body = root;
    program.methods.push_back(method);
    ast::Assembly assembly;
    assembly.name = builder.intern("main");
    assembly.tag = 0x09010000u;
    assembly.methods = {0, 1};
    program.assemblies.push_back(assembly);
    model::Assembly model_assembly;
    model_assembly.tag = 0x09010000u;
    model_assembly.name = "main";
    model.assemblies.push_back(model_assembly);

    // 把旧形态调用也放进方法体：重新构建根 Block。
    const ast::StmtId stmts[2] = {call, raw_id};
    ast::Stmt root2;
    root2.kind = ast::StmtKind::Block;
    root2.kids = builder.add_stmt_children(stmts);
    const ast::StmtId root_id = builder.add_stmt(root2);
    program.methods[0].body = root_id;

    std::unordered_map<std::uint32_t, std::string> symbols;
    symbols.emplace(0x04010014u, "调用com");
    text::EmitTxtOptions options;
    options.symbol_names = &symbols;

    model::ResourceSegment resource;
    auto generated = text::emit_txt(program, model, resource, options);
    if (!generated.ok()) {
        return fail("w13 text code emit: " + generated.status().to_string());
    }
    const text::TextFile* code =
        w13_find_file(generated.value(), "代码/main.static.e.txt");
    if (code == nullptr) return fail("w13 text code file missing");
    const std::string_view text = w13_file_text(*code);
    if (auto status = w13_expect_contains(text, "    调用com (5)\r\n",
                                          "0x500 符号名回填");
        !status.ok()) {
        return status;
    }
    if (auto status = w13_expect_contains(
            text, "    字节集 ＝ edgeA2W (Path)\r\n", "文本代码行 1");
        !status.ok()) {
        return status;
    }
    if (auto status = w13_expect_contains(
            text, "    调用com (5, 取字节集地址 (字节集))\r\n", "文本代码行 2");
        !status.ok()) {
        return status;
    }
    if (text.find("TODO C3b") != std::string_view::npos) {
        return fail("w13 text code line 不应输出 TODO");
    }
    // 空声明文件：BOM + `.版本 2\r\n\r\n`（该工程没有声明）。
    for (const std::string_view name :
         {"DLL.e.txt", "常量.e.txt", "全局变量.e.txt", "自定义类型.e.txt"}) {
        const text::TextFile* empty = w13_find_file(generated.value(), name);
        if (empty == nullptr) return fail("w13 empty decl missing");
        if (w13_file_text(*empty) != ".版本 2\r\n\r\n") {
            return fail("w13 empty decl mismatch: " + std::string(name));
        }
        ++g_w13_stats.render;
    }
    const text::TextFile* empty_desc =
        w13_find_file(generated.value(), "资源/资源.desc.json");
    if (empty_desc == nullptr ||
        w13_file_text(*empty_desc) !=
            "{\r\n    \"schema\": \"ecxx-resources/1\",\r\n"
            "    \"resources\": {}\r\n}") {
        return fail("w13 empty resource desc mismatch");
    }
    g_w13_stats.files += generated.value().file_count();
    g_w13_stats.bytes += generated.value().total_bytes();
    return {};
}

Status test_w13_cli_e2t() {
    auto usage = run_cli({"e2t"});
    if (usage.code != 2) return fail("w13 e2t usage exit is not 2");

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
    if (directory.empty()) return fail("w13 e2t: 无法创建临时目录");
    const std::string output = common::path_join(directory, "out");
    auto result = run_cli({"e2t", input, output});
    if (result.code != 0 ||
        result.out.find("e2t: files=") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("w13 e2t: code=" + std::to_string(result.code) +
                    " out=" + result.out + " err=" + result.err);
    }
    auto config_bytes =
        common::read_all(common::path_join(output, "配置.config.json"));
    auto code_bytes = common::read_all(
        common::path_join(output, common::path_join(
                                      "代码", "程序集1.static.e.txt")));
    remove_directory_tree(directory);
    if (!config_bytes.ok() || !code_bytes.ok()) {
        return fail("w13 e2t: 输出文件缺失");
    }
    if (!w13_has_bom(config_bytes.value()) ||
        !w13_has_bom(code_bytes.value())) {
        return fail("w13 e2t: 输出缺少 BOM");
    }
    const std::string_view code_text(
        reinterpret_cast<const char*>(code_bytes.value().data() + 3),
        code_bytes.value().size() - 3);
    if (code_text.find(".程序集 程序集1\r\n") == std::string_view::npos ||
        code_text.find("    标准输出 (, “a”)\r\n") ==
            std::string_view::npos) {
        return fail("w13 e2t: console 代码内容不匹配");
    }
    // 非严格 e2t：空语句写空行，方法体尾部/连续空行现在 1:1 保留（不再
    // 折叠或删除文件尾空行）。console/test1 这两个样本的方法体恰好没有
    // 连续空行或尾部 Empty，因此产物仍无 `\r\n\r\n\r\n`、文件尾仍是单个
    // CRLF；下方的布局断言仍作为这两个样本的回归。严格模式的 `.空语句`
    // 标记不应出现在非严格产物里。
    const auto e2t_code_layout_ok = [](std::string_view text) {
        if (text.find(".空语句") != std::string_view::npos) return false;
        if (text.find("\r\n\r\n\r\n") != std::string_view::npos) return false;
        if (text.size() < 2 || text.substr(text.size() - 2) != "\r\n") {
            return false;
        }
        if (text.size() >= 4 && text.substr(text.size() - 4) == "\r\n\r\n") {
            return false;
        }
        return true;
    };
    if (!e2t_code_layout_ok(code_text)) {
        return fail("w13 e2t: console 代码出现连续空行/.空语句/尾部空行");
    }
    // test1 含 19B 空语句：非严格产物必须把它们写成空行；该样本的 Empty
    // 位于方法体中部且不连续，分隔空行之外不出现连续空行；严格产物仍保留
    // `.空语句`。
    const std::string test1_input =
        common::path_join(common::path_join(root, "test2"), "test1.e");
    if (common::path_exists(test1_input)) {
        const std::string empty_directory = unique_w16a_directory();
        if (!empty_directory.empty()) {
            const std::string empty_output =
                common::path_join(empty_directory, "out");
            const CliResult empty_result =
                run_cli({"e2t", test1_input, empty_output});
            auto empty_code = common::read_all(common::path_join(
                empty_output, common::path_join(
                                   "代码", "程序集1.static.e.txt")));
            remove_directory_tree(empty_directory);
            if (empty_result.code != 0 || !empty_code.ok()) {
                return fail("w13 e2t: test1 空语句样例生成失败");
            }
            const std::string_view empty_text(
                reinterpret_cast<const char*>(empty_code.value().data() + 3),
                empty_code.value().size() - 3);
            if (!e2t_code_layout_ok(empty_text)) {
                return fail(
                    "w13 e2t: test1 代码出现连续空行/尾部空行");
            }
            if (empty_text.find("\r\n\r\n") == std::string_view::npos) {
                return fail("w13 e2t: test1 空语句未写成空行");
            }
        }
    }
    ++g_w13_stats.files;
    ++g_w13_stats.bytes;
    ++g_w13_stats.render;

    if (common::path_exists(common::path_join(
            common::path_join(root, "test2"), "test2.e"))) {
        const std::string window_directory = unique_w16a_directory();
        if (!window_directory.empty()) {
            const std::string window_output =
                common::path_join(window_directory, "out");
            auto window_result = run_cli(
                {"e2t",
                 common::path_join(common::path_join(root, "test2"), "test2.e"),
                 window_output});
            auto form_bytes = common::read_all(common::path_join(
                common::path_join(window_output, "窗口"),
                "_启动窗口.form.json"));
            remove_directory_tree(window_directory);
            if (window_result.code != 0) {
                return fail("w13 e2t: 窗口工程退出码不是 0: code=" +
                            std::to_string(window_result.code) + " err=" +
                            window_result.err);
            }
            if (!form_bytes.ok()) {
                return fail("w13 e2t: 窗口工程缺少 窗口/*.form.json");
            }
            if (!w13_has_bom(form_bytes.value())) {
                return fail("w13 e2t: form.json 缺少 BOM");
            }
            const std::string_view form_text(
                reinterpret_cast<const char*>(form_bytes.value().data() + 3),
                form_bytes.value().size() - 3);
            if (form_text.find("\"组件类型\": \"窗口\"") ==
                    std::string_view::npos ||
                form_text.find("\"子控件\"") == std::string_view::npos) {
                return fail("w13 e2t: form.json 内容不匹配");
            }
            ++g_w26a_stats.windows;
            ++g_w26a_stats.forms;
        }
    }
    return {};
}

// ---------- W26b1：窗口 form.json → W5b 模型 + 往返 ----------

W13BStats g_w13b_stats;

bool w13b_ends_with(std::string_view text, std::string_view suffix) {
    return text.size() >= suffix.size() &&
           text.substr(text.size() - suffix.size()) == suffix;
}

extern const char* const kW13BProbes[10];
const char* const kW13BProbes[] = {
    "01_empty_a", "02_empty_b",  "03_text_a",    "04_text_b",   "05_arith_a",
    "06_arith_b", "07_ctrl_a",   "08_ctrl_b",    "09_arrtext_a", "10_arrtext_b",
};

struct W13BCounts {
    int if_count = 0;
    int if_true_count = 0;
    int judge_count = 0;
    int loop_count = 0;
    int assign_count = 0;
    int chain_count = 0;
    int comment_count = 0;
    int member_exprs = 0;
    int array_exprs = 0;
    int binary_exprs = 0;
    int call_exprs = 0;
    int date_literals = 0;
    bool has_trailing_comment = false;
    bool has_default_case = false;
    int default_cases = 0;
    std::vector<std::uint16_t> loop_heads;
};

// 统计回调只关心节点自身；kids/kids2/kids3 的区间语义由共享 visitor 解释。
class W13BCountsVisitor : public ast::RecursiveVisitor {
public:
    W13BCountsVisitor(const ast::Program& program, W13BCounts& counts)
        : ast::RecursiveVisitor(program), counts_(counts) {}

protected:
    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        switch (stmt.kind) {
            case ast::StmtKind::If: ++counts_.if_count; break;
            case ast::StmtKind::IfTrue: ++counts_.if_true_count; break;
            case ast::StmtKind::Judge:
                ++counts_.judge_count;
                for (std::uint32_t i = 0; i < stmt.kids2.count; ++i) {
                    if (program().arena.cases[stmt.kids2.begin + i].is_default !=
                        0) {
                        counts_.has_default_case = true;
                        ++counts_.default_cases;
                    }
                }
                break;
            case ast::StmtKind::Loop:
                ++counts_.loop_count;
                counts_.loop_heads.push_back(stmt.u16a);
                break;
            case ast::StmtKind::Assign:
                ++counts_.assign_count;
                if (stmt.text != 0 &&
                    !ast::string_at(program(), stmt.text).empty()) {
                    counts_.has_trailing_comment = true;
                }
                break;
            case ast::StmtKind::AssignChain: ++counts_.chain_count; break;
            case ast::StmtKind::Comment: ++counts_.comment_count; break;
            default: break;
        }
    }

    void enter_expr(ast::ExprId, const ast::Expr& expr) override {
        switch (expr.kind) {
            case ast::ExprKind::Member: ++counts_.member_exprs; break;
            case ast::ExprKind::Array: ++counts_.array_exprs; break;
            case ast::ExprKind::Binary:
            case ast::ExprKind::Unary: ++counts_.binary_exprs; break;
            case ast::ExprKind::CallExpr: ++counts_.call_exprs; break;
            case ast::ExprKind::Literal:
                if (static_cast<ast::LitKind>(expr.lit_kind) ==
                    ast::LitKind::Date) {
                    ++counts_.date_literals;
                }
                break;
            default: break;
        }
    }

private:
    W13BCounts& counts_;
};

Status test_w13b_probes() {
    const std::string root = w13b_repo_root();
    text::ParseTxtOptions options;
    const std::size_t expected_vars[] = {0, 0, 1, 1, 2, 2, 2, 2, 2, 2};
    for (std::size_t i = 0; i < std::size(kW13BProbes); ++i) {
        auto parsed = text::parse_txt(w13b_probe_path(root, kW13BProbes[i]),
                                      options);
        if (!parsed.ok()) {
            return fail(std::string("w13b probe ") + kW13BProbes[i] + ": " +
                        parsed.status().to_string());
        }
        const text::ParseTxtProject& project = parsed.value();
        if (project.program.assemblies.size() != 1) {
            return fail(std::string("w13b probe ") + kW13BProbes[i] +
                        ": assemblies != 1");
        }
        if (project.program.methods.size() != 1) {
            return fail(std::string("w13b probe ") + kW13BProbes[i] +
                        ": methods != 1");
        }
        if (project.unresolved != 0 || project.warnings.size() != 0) {
            return fail(std::string("w13b probe ") + kW13BProbes[i] +
                        ": unresolved=" + std::to_string(project.unresolved) +
                        " warnings=" + std::to_string(project.warnings.size()));
        }
        if (project.raw_lines != 0) {
            return fail(std::string("w13b probe ") + kW13BProbes[i] +
                        ": raw_lines != 0");
        }
        if (project.declared_vars != expected_vars[i]) {
            return fail(std::string("w13b probe ") + kW13BProbes[i] +
                        ": vars=" + std::to_string(project.declared_vars) +
                        " expected=" + std::to_string(expected_vars[i]));
        }
        ast::ValidateOptions validate_options;
        validate_options.require_bound = false;
        validate_options.require_seg1 = false;
        const Status validate_status =
            ast::validate(project.program, validate_options);
        if (!validate_status.ok()) {
            return fail(std::string("w13b probe ") + kW13BProbes[i] +
                        " validate: " + validate_status.to_string());
        }
        ++g_w13b_stats.projects;
        g_w13b_stats.methods += project.program.methods.size();
        g_w13b_stats.vars += project.declared_vars;
    }
    return {};
}

Status test_w13b_examples() {
    const std::string root = w13b_repo_root();
    text::ParseTxtOptions options;
    const std::string examples = common::path_join(
        root, common::path_join(
                  "docs", common::path_join("reference",
                                            "text-project-examples")));
    const auto minimal =
        text::parse_txt(common::path_join(examples, "minimal"), options);
    if (!minimal.ok()) {
        return fail("w13b minimal: " + minimal.status().to_string());
    }
    const text::ParseTxtProject& mini = minimal.value();
    if (mini.program.assemblies.size() != 1 || mini.program.methods.size() != 1 ||
        mini.program.types.size() != 1 || mini.program.consts.size() != 1 ||
        mini.declared_vars != 4) {
        return fail("w13b minimal counts mismatch");
    }
    const text::ParseTxtProject* window = nullptr;
    auto window_result =
        text::parse_txt(common::path_join(examples, "window"), options);
    if (!window_result.ok()) {
        return fail("w13b window: " + window_result.status().to_string());
    }
    window = &window_result.value();
    if (window->program.assemblies.size() != 2 ||
        window->program.methods.size() != 3 ||
        window->program.types.size() != 1 ||
        window->program.consts.size() != 2 ||
        window->windows.size() != 1 || window->raw_lines != 0) {
        return fail("w13b window counts mismatch");
    }
    if (window->windows[0].name != "窗口_主" ||
        window->windows[0].class_name != "窗口程序集_窗口_主") {
        return fail("w13b window name/class mismatch");
    }
    if (window->resources.size() != 2 || window->resource_desc_json.empty()) {
        return fail("w13b window resources mismatch");
    }
    ++g_w13b_stats.projects;
    g_w13b_stats.methods += mini.program.methods.size();
    g_w13b_stats.vars += mini.declared_vars;
    return {};
}

Status test_w13b_coverage() {
    const std::string root = w13b_repo_root();
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("w13b coverage: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"覆盖\",\"支持库\":[\"krnln\"]}\n"},
        {"全局变量.e.txt", ".版本 2\n\n.全局变量 g, 整数型, 公开\n"},
        {"常量.e.txt",
         ".版本 2\n\n.常量 问候, \"hi\" ' @TAG:18010001\n.常量 数, \"42\"\n"
         ".常量 带备注, \"v\", , 说明\n"},
        {"自定义类型.e.txt",
         ".版本 2\n\n.数据类型 点, 公开, 坐标\n.成员 x, 整数型\n"
         ".成员 y, 整数型, 公开\n"},
        {"DLL.e.txt",
         ".版本 2\n\n.DLL命令 退出, , 公开, \"kernel32.dll\", \"ExitProcess\"\n"
         ".参数 代码, 整数型\n.参数 buf, 文本型, 参考 可空\n"
         ".参数 arr, 整数型, 数组\n"
         ".DLL命令 取数, 整数型, \"kernel32.dll\", \"GetTickCount\"\n"},
        {"代码/cov.static.e.txt",
         ".版本 2\n.支持库 krnln\n"
         ".程序集 base, , 基类\n.子程序 基方法\n"
         ".程序集 cov, 公开, 覆盖\n.继承 base\n"
         ".程序集变量 m, 整数型, 公开\n"
         ".子程序 测试, 整数型, 公开, 备注\n"
         ".参数 p, 整数型, 参考 可空\n"
         ".参数 a, 整数型, , \"3\"\n"
         ".局部变量 arr, 整数型, , \"4,5\"\n"
         ".局部变量 s, 文本型, 静态\n"
         ".局部变量 i, 整数型\n.局部变量 j, 整数型\n"
         "    s ＝ “x” ' 行尾注释\n"
         "    ' 整行注释\n"
         "    arr [1] ＝ #数\n"
         "    p ＝ 取数组成员数 (arr)\n"
         "    p ＝ 取反 (p)\n"
         "    p.x ＝ 1\n"
         "    arr ＝ { 1, 2, 3 }\n"
         "    s ＝ [2024年1月2日12时30分5秒]\n"
         "    .如果 (p ＞ 0)\n"
         "        p ＝ p － 1\n"
         "    .否则\n"
         "        p ＝ p ＋ 1\n"
         "    .如果结束\n"
         "    .如果真 (p ＝ 0)\n"
         "        p ＝ 0\n"
         "    .如果真结束\n"
         "    .判断开始 (p ＝ 1)\n"
         "        p ＝ 2\n"
         "    .判断 (p ＝ 2)\n"
         "        p ＝ 3\n"
         "    .默认\n"
         "        p ＝ 4\n"
         "    .判断结束\n"
         "    .判断开始 (p ＝ 9)\n"
         "        p ＝ 9\n"
         "    .判断结束\n"
         "    .判断循环首 (p ＜ 3)\n"
         "        p ＝ p ＋ 1\n"
         "    .判断循环尾 ()\n"
         "    .循环判断首 ()\n"
         "        p ＝ p － 1\n"
         "    .循环判断尾 (p ＞ 0)\n"
         "    .计次循环首 (3, i)\n"
         "        s ＝ s ＋ “a”\n"
         "    .计次循环尾 ()\n"
         "    .变量循环首 (0, 3, 1, j)\n"
         "        s ＝ s ＋ “b”\n"
         "    .变量循环尾 ()\n"
         "    连续赋值 (1, s, p)\n"
         "    返回 (p)\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    remove_directory_tree(directory);
    if (!parsed.ok()) return fail("w13b coverage: " + parsed.status().to_string());
    const text::ParseTxtProject& project = parsed.value();
    if (project.raw_lines != 0) {
        return fail("w13b coverage: raw_lines=" +
                    std::to_string(project.raw_lines));
    }
    {
        ast::ValidateOptions validate_options;
        validate_options.require_bound = false;
        validate_options.require_seg1 = false;
        const Status validate_status =
            ast::validate(project.program, validate_options);
        if (!validate_status.ok()) {
            return fail("w13b coverage validate: " +
                        validate_status.to_string());
        }
    }
    {
        model::ProgramSegment segment = text::make_program_segment(project);
        model::ResourceSegment resources;
        text::EmitTxtOptions emit_options;
        emit_options.meta = project.meta;
        emit_options.project_dir = root;
        auto emitted =
            text::emit_txt(project.program, segment, resources, emit_options);
        if (!emitted.ok()) {
            return fail("w13b coverage emit: " +
                        emitted.status().to_string());
        }
        bool inheritance_found = false;
        for (const text::TextFile& file : emitted.value().files) {
            if (!w13b_ends_with(file.path, ".e.txt")) continue;
            const std::string content(
                reinterpret_cast<const char*>(file.bytes.data()),
                file.bytes.size());
            if (content.find(".继承 base") != std::string::npos) {
                inheritance_found = true;
            }
        }
        if (!inheritance_found) {
            return fail("w13b coverage: emit_txt 丢失 .继承");
        }
    }
    if (project.program.assemblies.size() != 2 ||
        project.program.methods.size() != 2 ||
        project.program.types.size() != 1 ||
        project.program.consts.size() != 3 ||
        project.program.dlls.size() != 2) {
        return fail("w13b coverage: 声明计数不符");
    }
    const ast::TypeDecl& type = project.program.types[0];
    if ((type.flag & 1u) == 0 || type.members.count != 2) {
        return fail("w13b coverage: 类型公开/成员不符");
    }
    std::size_t cov_index = project.program.assemblies.size();
    std::size_t base_index = project.program.assemblies.size();
    for (std::size_t i = 0; i < project.program.assemblies.size(); ++i) {
        const std::string_view name = ast::string_at(
            project.program, project.program.assemblies[i].name);
        if (name == "cov") cov_index = i;
        if (name == "base") base_index = i;
    }
    if (cov_index == project.program.assemblies.size() ||
        base_index == project.program.assemblies.size()) {
        return fail("w13b coverage: 程序集名缺失");
    }
    const ast::Assembly& assembly = project.program.assemblies[cov_index];
    const ast::Assembly& base_assembly =
        project.program.assemblies[base_index];
    if ((assembly.attr & 1u) == 0) {
        return fail("w13b coverage: 程序集公开标志丢失");
    }
    if (assembly.base != base_assembly.tag || assembly.base == 0) {
        return fail("w13b coverage: 继承基类未解析");
    }
    if (assembly.methods.count != 1) {
        return fail("w13b coverage: 程序集方法区间不符");
    }
    const ast::Method& method =
        project.program.methods[assembly.methods.begin];
    if ((method.attr & 8u) == 0) {
        return fail("w13b coverage: 方法公开标志丢失");
    }
    if (method.params.count != 2 || method.locals.count != 4) {
        return fail("w13b coverage: 参数/局部数量不符");
    }
    const ast::VarDecl& param_ref = project.program.vars[method.params.begin];
    if ((param_ref.flags & (2u | 4u)) != (2u | 4u)) {
        return fail("w13b coverage: 参考/可空标志丢失");
    }
    const ast::VarDecl& param_array =
        project.program.vars[method.params.begin + 1];
    if ((param_array.flags & 8u) == 0 || param_array.dims != 0) {
        return fail("w13b coverage: 数组参数标志丢失");
    }
    const ast::VarDecl& local_array =
        project.program.vars[method.locals.begin];
    if (local_array.dims != 2 || local_array.dim_lens.count != 2 ||
        project.program.arena.dim_lens[local_array.dim_lens.begin] != 4 ||
        project.program.arena.dim_lens[local_array.dim_lens.begin + 1] != 5) {
        return fail("w13b coverage: 多维局部数组不符");
    }
    const ast::VarDecl& local_static =
        project.program.vars[method.locals.begin + 1];
    if ((local_static.flags & 1u) == 0) {
        return fail("w13b coverage: 静态局部变量标志丢失");
    }
    const ast::DllDecl& dll = project.program.dlls[0];
    if (dll.params.count != 3 ||
        (dll.flag & 2u) == 0 ||
        project.program.vars[dll.params.begin + 2].flags != 8u) {
        return fail("w13b coverage: DLL 命令/数组参数不符");
    }
    const ast::DllDecl& dll_no_modifier = project.program.dlls[1];
    if (ast::string_at(project.program, dll_no_modifier.dll_name) !=
            "kernel32.dll" ||
        ast::string_at(project.program, dll_no_modifier.func_name) !=
            "GetTickCount" ||
        dll_no_modifier.flag != 0) {
        return fail("w13b coverage: 非公开 DLL 命令字段错位");
    }
    if (ast::string_at(project.program, project.program.consts[2].remark) !=
        "说明") {
        return fail("w13b coverage: 非公开常量备注错位");
    }
    const ast::VarDecl& global = project.program.vars[project.program.globals.begin];
    if ((global.flags & 0x100u) == 0) {
        return fail("w13b coverage: 全局变量公开标志丢失");
    }
    W13BCounts counts;
    const ast::Stmt* body = ast::stmt_at(project.program, method.body);
    if (body == nullptr) return fail("w13b coverage: 方法体为空");
    W13BCountsVisitor counts_visitor(project.program, counts);
    for (std::uint32_t i = 0; i < body->kids.count; ++i) {
        counts_visitor.visit_stmt(
            project.program.arena.stmt_children[body->kids.begin + i]);
    }
    if (counts.if_count != 1 || counts.if_true_count != 1 ||
        counts.judge_count != 2 || counts.loop_count != 4 ||
        counts.chain_count != 1 || counts.comment_count != 1) {
        return fail("w13b coverage: 控制流节点计数不符 (if=" +
                    std::to_string(counts.if_count) + " if_true=" +
                    std::to_string(counts.if_true_count) + " judge=" +
                    std::to_string(counts.judge_count) + " loop=" +
                    std::to_string(counts.loop_count) + " chain=" +
                    std::to_string(counts.chain_count) + " comment=" +
                    std::to_string(counts.comment_count) + ")");
    }
    if (!counts.has_default_case || counts.default_cases != 2) {
        return fail("w13b coverage: 判断缺省分支丢失（含自动补 .默认）");
    }
    if (!counts.has_trailing_comment) {
        return fail("w13b coverage: 行尾注释丢失");
    }
    std::vector<std::uint16_t> heads = counts.loop_heads;
    std::sort(heads.begin(), heads.end());
    if (heads != std::vector<std::uint16_t>{3, 5, 7, 9}) {
        return fail("w13b coverage: 四种循环种类不符");
    }
    if (counts.member_exprs == 0 || counts.array_exprs == 0 ||
        counts.binary_exprs == 0 || counts.call_exprs == 0 ||
        counts.date_literals == 0) {
        return fail("w13b coverage: 成员/数组/运算/调用/日期表达式缺失");
    }
    if (!project.program.consts.empty() &&
        !ast::string_at(project.program, project.program.consts[0].remark)
             .empty()) {
        return fail("w13b coverage: 声明行尾注释污染了备注");
    }
    return {};
}

// 资源清单：可逆文件名编码 + 新/旧格式读取。
Status test_resource_manifest_codec() {
    using text::decode_resource_file_component;
    using text::encode_resource_file_component;
    using text::parse_resource_manifest;
    for (const std::string& name :
         {std::string("a/b"), std::string("a_b"), std::string("我的 图片"),
          std::string("a:b?c"), std::string(" x ")}) {
        if (decode_resource_file_component(
                encode_resource_file_component(name)) != name) {
            return fail("资源文件名编码不可逆: " + name);
        }
    }
    if (encode_resource_file_component("a/b") != "a%2Fb") {
        return fail("资源文件名编码 a/b 错误");
    }
    if (text::resource_file_name("a_b", ".bin") != "a_b.bin") {
        return fail("简单资源文件名不应变化");
    }

    const std::string json =
        "{\n"
        "  \"schema\": \"ecxx-resources/1\",\n"
        "  \"resources\": {\n"
        "    \"图片\": {\n"
        "      \"file\": \"资源/图片.png\",\n"
        "      \"kind\": \"binary\",\n"
        "      \"type\": \"image/png\",\n"
        "      \"size\": 3,\n"
        "      \"sha256\": \"abc\",\n"
        "      \"public\": true,\n"
        "      \"remark\": \"备注\",\n"
        "      \"future\": { \"keep\": 1 }\n"
        "    }\n"
        "  }\n"
        "}\n";
    auto manifest = parse_resource_manifest(json, "资源/资源.desc.json");
    if (!manifest.ok()) {
        return fail("资源清单解析失败: " + manifest.status().to_string());
    }
    if (!manifest.value().structured) return fail("资源清单未识别新格式");
    const text::ResourceManifestEntry* entry =
        manifest.value().find("图片");
    if (entry == nullptr || entry->file != "资源/图片.png" ||
        !entry->has_file || entry->kind != "binary" || !entry->has_kind ||
        entry->type != "image/png" || !entry->has_size || entry->size != 3 ||
        entry->sha256 != "abc" || !entry->is_public ||
        entry->remark != "备注") {
        return fail("资源清单条目字段不符");
    }

    auto legacy = parse_resource_manifest(
        "{\"提示\": {\"备注\": \"旧\", \"公开\": \"是\"}}",
        "资源/资源.desc.json");
    if (!legacy.ok()) return fail("旧资源清单解析失败");
    const text::ResourceManifestEntry* old = legacy.value().find("提示");
    if (legacy.value().structured || old == nullptr || old->has_file ||
        old->has_kind || old->remark != "旧" || !old->is_public) {
        return fail("旧资源清单兼容不符");
    }
    auto comment = parse_resource_manifest(
        "{\"提示\": {\"Comment\": \"注\", \"IsPublic\": true,"
        " \"Tag\": \"0x28010001\"}}",
        "资源/资源.desc.json");
    if (!comment.ok()) return fail("Comment/IsPublic 清单解析失败");
    const text::ResourceManifestEntry* tagged = comment.value().find("提示");
    if (tagged == nullptr || tagged->remark != "注" || !tagged->is_public) {
        return fail("Comment/IsPublic 清单兼容不符");
    }
    auto bad = parse_resource_manifest(
        "{\"schema\": \"other/1\", \"resources\": {}}",
        "资源/资源.desc.json");
    if (bad.ok()) return fail("未知资源清单 schema 应报错");
    return {};
}

// 资源缺文件：默认硬错误（rc=3 路径），--tolerate-missing-resource 回落
// 旧告警；孤立文件只汇总 warning。
Status test_resource_manifest_missing() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("资源缺文件: 无法创建临时目录");
    const auto write = [&directory](std::string_view relative,
                                    std::string_view text) -> Status {
        const std::string path = common::path_join(directory,
                                                   std::string(relative));
        auto wide = common::utf8_to_wide(path);
        if (!wide.ok()) return wide.status();
        std::error_code error;
        std::filesystem::create_directories(
            std::filesystem::path(wide.value()).parent_path(), error);
        const auto bytes = std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
        return common::write_all(path, bytes);
    };
    Status status = write(
        "配置.config.json",
        "{\"程序类型\":1,\"名称\":\"res\",\"支持库\":[\"krnln\"]}");
    if (!status.ok()) {
        remove_directory_tree(directory);
        return fail("资源缺文件: 写配置失败");
    }
    status = write("常量.e.txt", ".版本 2\n\n.常量 logo, \"<资源>\"\n");
    if (!status.ok()) {
        remove_directory_tree(directory);
        return fail("资源缺文件: 写常量失败");
    }
    status = write(
        "资源/资源.desc.json",
        "{\"schema\":\"ecxx-resources/1\",\"resources\":{"
        "\"logo\":{\"file\":\"资源/logo.bin\",\"kind\":\"binary\"}}}");
    if (!status.ok()) {
        remove_directory_tree(directory);
        return fail("资源缺文件: 写清单失败");
    }
    status = write("资源/orphan.bin", "\x09");
    if (!status.ok()) {
        remove_directory_tree(directory);
        return fail("资源缺文件: 写孤立文件失败");
    }

    text::ParseTxtOptions strict_options;
    auto strict = text::parse_txt(directory, strict_options);
    if (strict.ok()) {
        remove_directory_tree(directory);
        return fail("资源缺文件默认应硬错误");
    }
    const std::string message = strict.status().to_string();
    if (message.find("logo") == std::string::npos ||
        message.find("logo.bin") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("资源缺文件诊断缺少资源名/文件: " + message);
    }

    text::ParseTxtOptions tolerant_options;
    tolerant_options.tolerate_missing_resource = true;
    auto tolerant = text::parse_txt(directory, tolerant_options);
    if (!tolerant.ok()) {
        remove_directory_tree(directory);
        return fail("资源缺文件 tolerant 应成功: " +
                    tolerant.status().to_string());
    }
    if (tolerant.value().program.consts.size() != 1 ||
        tolerant.value().program.consts[0].kind != ast::LitKind::Text) {
        remove_directory_tree(directory);
        return fail("资源缺文件 tolerant 应保留文本字面量");
    }
    bool missing_warn = false;
    bool orphan_warn = false;
    for (const text::ParseTxtWarning& warning :
         tolerant.value().warnings) {
        if (warning.message.find("未找到资源文件") != std::string::npos) {
            missing_warn = true;
        }
        if (warning.message.find("未在清单中登记（已忽略）") !=
            std::string::npos) {
            orphan_warn = true;
        }
    }
    remove_directory_tree(directory);
    if (!missing_warn) return fail("资源缺文件 tolerant 缺少告警");
    if (!orphan_warn) return fail("清单未登记资源文件缺少汇总告警");
    return {};
}

// 2026-12-10 资源进入规则：无清单时 `资源/` 下所有非保留文件（递归）
// 自动合成为二进制资源常量，即使扩展名是 `.txt`。
Status test_resource_autosynth_no_manifest() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("资源自动合成: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"res\",\"支持库\":[\"krnln\"]}"},
        {"常量.e.txt", ".版本 2\n\n"},
        {"资源/logo.bin", std::string("\x01\x02", 2)},
        {"资源/说明.txt", "hello"},
        {"资源/sub/深层.dat", "deep"},
        {"资源/窗口资源/img_x.png", std::string("\x89PNG", 4)},
        // 旧 `资源/图片/` 不再是保留目录：按普通子目录参与自动合成。
        {"资源/图片/旧图.png", std::string("\x89PNG", 4)},
        {"资源/default.ico", std::string("\x00\x00\x01\x00", 4)},
    };
    if (auto status = w13b_write_project(directory, files); !status.ok()) {
        remove_directory_tree(directory);
        return fail("资源自动合成: 写工程失败");
    }
    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    if (!parsed.ok()) {
        remove_directory_tree(directory);
        return fail("资源自动合成: parse_txt 失败: " +
                    parsed.status().to_string());
    }
    const ast::Program& program = parsed.value().program;
    std::unordered_set<std::string> names;
    for (const ast::ConstDecl& constant : program.consts) {
        names.insert(std::string(ast::string_at(program, constant.name)));
        if (constant.kind != ast::LitKind::Const) {
            remove_directory_tree(directory);
            return fail("资源自动合成: 自动常量应为二进制 Const");
        }
    }
    if (program.consts.size() != 4 || names.count("logo") == 0 ||
        names.count("说明") == 0 || names.count("深层") == 0 ||
        names.count("旧图") == 0 || names.count("img_x") != 0 ||
        names.count("default") != 0) {
        remove_directory_tree(directory);
        return fail("资源自动合成: 常量名单不符");
    }
    for (const ast::ConstDecl& constant : program.consts) {
        if (ast::string_at(program, constant.name) != "说明") continue;
        const std::string bytes(
            reinterpret_cast<const char*>(
                program.arena.blobs.data() + constant.bytes.begin),
            constant.bytes.count);
        if (bytes != "hello") {
            remove_directory_tree(directory);
            return fail("资源自动合成: .txt 载荷未按二进制逐字节保留");
        }
    }
    for (const text::ParseTxtWarning& warning : parsed.value().warnings) {
        if (warning.message.find("未在清单中登记") != std::string::npos ||
            warning.message.find("未被任何 .常量 引用") !=
                std::string::npos ||
            warning.message.find("已跳过") != std::string::npos) {
            remove_directory_tree(directory);
            return fail("资源自动合成: 不应产生孤立告警: " +
                        warning.message);
        }
    }
    remove_directory_tree(directory);
    return {};
}

// 无清单但显式 `.常量` 文本资源：保留文本 kind，不重复合成二进制。
Status test_resource_autosynth_explicit_text() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("资源显式文本: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"res\",\"支持库\":[\"krnln\"]}"},
        {"常量.e.txt",
         ".版本 2\n\n.常量 提示, \"<文本长度: 6>\"\n"},
        {"资源/提示.txt", "你好"},
    };
    if (auto status = w13b_write_project(directory, files); !status.ok()) {
        remove_directory_tree(directory);
        return fail("资源显式文本: 写工程失败");
    }
    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    if (!parsed.ok()) {
        remove_directory_tree(directory);
        return fail("资源显式文本: parse_txt 失败: " +
                    parsed.status().to_string());
    }
    const ast::Program& program = parsed.value().program;
    if (program.consts.size() != 1) {
        remove_directory_tree(directory);
        return fail("资源显式文本: 不应重复合成，consts=" +
                    std::to_string(program.consts.size()));
    }
    const ast::ConstDecl& decl = program.consts.front();
    if (decl.kind != ast::LitKind::Text || (decl.flags & 0x10u) == 0 ||
        ast::string_at(program, decl.text) != "你好" ||
        ast::string_at(program, decl.name) != "提示") {
        remove_directory_tree(directory);
        return fail("资源显式文本: kind/flags/文本不符");
    }
    remove_directory_tree(directory);
    return {};
}

// 清单存在时是白名单：只合成登记条目；未登记 `.常量` 直接报错。
Status test_resource_manifest_whitelist() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("资源白名单: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"res\",\"支持库\":[\"krnln\"]}"},
        {"常量.e.txt", ".版本 2\n\n"},
        {"资源/logo.bin", std::string("\x01\x02", 2)},
        {"资源/extra.bin", std::string("\x03", 1)},
        {"资源/资源.desc.json",
         "{\"schema\":\"ecxx-resources/1\",\"resources\":{"
         "\"logo\":{\"file\":\"资源/logo.bin\",\"kind\":\"binary\"}}}"},
    };
    if (auto status = w13b_write_project(directory, files); !status.ok()) {
        remove_directory_tree(directory);
        return fail("资源白名单: 写工程失败");
    }
    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    if (!parsed.ok()) {
        remove_directory_tree(directory);
        return fail("资源白名单: parse_txt 失败: " +
                    parsed.status().to_string());
    }
    const ast::Program& program = parsed.value().program;
    if (program.consts.size() != 1 ||
        ast::string_at(program, program.consts[0].name) != "logo") {
        remove_directory_tree(directory);
        return fail("资源白名单: 应只合成清单登记的 logo");
    }
    bool orphan_warning = false;
    for (const text::ParseTxtWarning& warning : parsed.value().warnings) {
        if (warning.message.find("未在清单中登记（已忽略）") ==
            std::string::npos) {
            continue;
        }
        orphan_warning = true;
        if (warning.message.find("extra.bin") == std::string::npos) {
            remove_directory_tree(directory);
            return fail("资源白名单: 未登记告警缺少 extra.bin: " +
                        warning.message);
        }
    }
    remove_directory_tree(directory);
    if (!orphan_warning) {
        return fail("资源白名单: 未登记文件应汇总 warning");
    }

    const std::string blocked_directory = w13b_make_directory();
    if (blocked_directory.empty()) {
        return fail("资源白名单: 无法创建第二个临时目录");
    }
    const std::vector<std::pair<std::string, std::string>> blocked_files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"res\",\"支持库\":[\"krnln\"]}"},
        {"常量.e.txt", ".版本 2\n\n.常量 说明, \"<资源>\"\n"},
        {"资源/说明.bin", std::string("\x04", 1)},
        {"资源/资源.desc.json",
         "{\"schema\":\"ecxx-resources/1\",\"resources\":{}}"},
    };
    if (auto status = w13b_write_project(blocked_directory, blocked_files);
        !status.ok()) {
        remove_directory_tree(blocked_directory);
        return fail("资源白名单: 写第二工程失败");
    }
    auto blocked = text::parse_txt(blocked_directory, options);
    remove_directory_tree(blocked_directory);
    if (blocked.ok() ||
        blocked.status().to_string().find("未在清单") ==
            std::string::npos) {
        return fail("资源白名单: 清单存在时未登记 .常量 应报错");
    }
    return {};
}

// 清单条目 kind=text 且无 `.常量`：自动合成文本资源常量。
Status test_resource_manifest_autotext() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("资源清单文本: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"res\",\"支持库\":[\"krnln\"]}"},
        {"常量.e.txt", ".版本 2\n\n"},
        {"资源/提示.txt", "你好"},
        {"资源/资源.desc.json",
         "{\"schema\":\"ecxx-resources/1\",\"resources\":{"
         "\"提示\":{\"file\":\"资源/提示.txt\",\"kind\":\"text\","
         "\"encoding\":\"utf-8\"}}}"},
    };
    if (auto status = w13b_write_project(directory, files); !status.ok()) {
        remove_directory_tree(directory);
        return fail("资源清单文本: 写工程失败");
    }
    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    if (!parsed.ok()) {
        remove_directory_tree(directory);
        return fail("资源清单文本: parse_txt 失败: " +
                    parsed.status().to_string());
    }
    const ast::Program& program = parsed.value().program;
    if (program.consts.size() != 1) {
        remove_directory_tree(directory);
        return fail("资源清单文本: 应只合成一个常量");
    }
    const ast::ConstDecl& decl = program.consts.front();
    if (decl.kind != ast::LitKind::Text || (decl.flags & 0x10u) == 0 ||
        ast::string_at(program, decl.text) != "你好" ||
        ast::string_at(program, decl.name) != "提示") {
        remove_directory_tree(directory);
        return fail("资源清单文本: kind/flags/文本不符");
    }
    remove_directory_tree(directory);
    return {};
}

// 清单 file 为较长、中英混合的路径（单个路径段 >SSO）：路径解析必须正确，
// 不得因 `std::string::substr` 临时对象悬空而读到垃圾字节并静默 rc=3。
Status test_resource_manifest_long_cjk_path() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("资源长路径: 无法创建临时目录");
    // 资源名 + 英文混排，UTF-8 长度远超 SSO（15B），触发堆分配临时串。
    const std::string relative_file =
        "资源/资源说明文档_混合English_文件名很长.txt";
    const std::string manifest =
        "{\"schema\":\"ecxx-resources/1\",\"resources\":{"
        "\"说明\":{\"file\":\"" + relative_file +
        "\",\"kind\":\"text\",\"encoding\":\"utf-8\"}}}";
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"res\",\"支持库\":[\"krnln\"]}"},
        {"常量.e.txt", ".版本 2\n\n"},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main, , 资源长路径\n"
         ".子程序 _启动子程序, 整数型\n"
         "    返回 (0)\n"},
        {relative_file, "长路径资源内容"},
        {"资源/资源.desc.json", manifest},
    };
    if (auto status = w13b_write_project(directory, files); !status.ok()) {
        remove_directory_tree(directory);
        return fail("资源长路径: 写工程失败");
    }
    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    if (!parsed.ok()) {
        remove_directory_tree(directory);
        return fail("资源长路径: parse_txt 失败: " +
                    parsed.status().to_string());
    }
    const ast::Program& program = parsed.value().program;
    if (program.consts.size() != 1) {
        remove_directory_tree(directory);
        return fail("资源长路径: 应只合成一个常量");
    }
    const ast::ConstDecl& decl = program.consts.front();
    const bool fields_ok =
        decl.kind == ast::LitKind::Text &&
        (decl.flags & 0x10u) != 0 &&
        ast::string_at(program, decl.name) == "说明" &&
        ast::string_at(program, decl.text) == "长路径资源内容";
    const CliResult checked = run_cli({"check", directory});
    remove_directory_tree(directory);
    if (!fields_ok) return fail("资源长路径: 常量名/kind/值不符");
    if (checked.code != 0) {
        return fail("资源长路径: check 期望 rc=0，实际 " +
                    std::to_string(checked.code) + " err=" + checked.err);
    }
    return {};
}

// 无清单：不同目录的 `x.bin` 推导出同名常量必须报错。
Status test_resource_autosynth_collision() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("资源同名冲突: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"res\",\"支持库\":[\"krnln\"]}"},
        {"常量.e.txt", ".版本 2\n\n"},
        {"资源/a/x.bin", std::string("\x01", 1)},
        {"资源/b/x.bin", std::string("\x02", 1)},
    };
    if (auto status = w13b_write_project(directory, files); !status.ok()) {
        remove_directory_tree(directory);
        return fail("资源同名冲突: 写工程失败");
    }
    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    remove_directory_tree(directory);
    if (parsed.ok()) return fail("资源同名冲突: 应报错");
    if (parsed.status().to_string().find("同名") == std::string::npos) {
        return fail("资源同名冲突: 诊断缺少“同名”: " +
                    parsed.status().to_string());
    }
    return {};
}

Status test_w13b_unresolved() {
    const std::string root = w13b_repo_root();
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("w13b unresolved: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", "{\"程序类型\":1,\"名称\":\"未解析\"}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.程序集 main\n.子程序 _启动子程序, 整数型\n"
         "    不存在的子程序 (1)\n    未定义变量 ＝ 2\n    返回 (0)\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    remove_directory_tree(directory);
    if (!parsed.ok()) {
        return fail("w13b unresolved: parse failed: " +
                    parsed.status().to_string());
    }
    const text::ParseTxtProject& project = parsed.value();
    if (project.raw_lines != 0) {
        return fail("w13b unresolved: raw_lines != 0");
    }
    if (project.unresolved < 2) {
        return fail("w13b unresolved: unresolved=" +
                    std::to_string(project.unresolved));
    }
    bool call_found = false;
    bool variable_found = false;
    for (const text::ParseTxtWarning& warning : project.warnings) {
        if (!warning.unresolved) continue;
        if (warning.name == "不存在的子程序" && warning.line == 4) {
            call_found = true;
        }
        if (warning.name == "未定义变量" && warning.line == 5) {
            variable_found = true;
        }
    }
    if (!call_found || !variable_found) {
        return fail("w13b unresolved: 警告缺少名字或行号");
    }
    g_w13b_stats.unresolved += project.unresolved;

    // 语法无法解析的行必须保留为 RawStmt，不得静默丢弃。
    const std::string raw_directory = w13b_make_directory();
    if (raw_directory.empty()) return fail("w13b raw: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> raw_files = {
        {"配置.config.json", "{}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.程序集 main\n.子程序 _启动子程序, 整数型\n"
         "    @@@ 坏行\n    返回 (0)\n"},
    };
    status = w13b_write_project(raw_directory, raw_files);
    if (!status.ok()) {
        remove_directory_tree(raw_directory);
        return status;
    }
    auto raw = text::parse_txt(raw_directory, options);
    remove_directory_tree(raw_directory);
    if (!raw.ok()) {
        return fail("w13b raw: 语法错误不应导致解析失败");
    }
    if (raw.value().raw_lines == 0) {
        return fail("w13b raw: 无法解析的行没有生成 RawStmt");
    }
    return {};
}

Status test_w13b_cli() {
    const std::string root = w13b_repo_root();
    auto usage = run_cli({"parse-txt"});
    if (usage.code != 2) return fail("w13b cli: usage exit != 2");
    auto probe = run_cli({"parse-txt", w13b_probe_path(root, "01_empty_a")});
    if (probe.code != 0 ||
        probe.out.find("assemblies=1 methods=1") == std::string::npos) {
        return fail("w13b cli: probe 输出不符: " + probe.out + probe.err);
    }
    const std::string examples = common::path_join(
        root, common::path_join(
                  "docs", common::path_join("reference",
                                            "text-project-examples")));
    auto json = run_cli({"parse-txt", common::path_join(examples, "minimal"),
                         "--format=json"});
    if (json.code != 0 || json.out.find("\"assemblies\"") == std::string::npos ||
        json.out.find("\"bound\": false") == std::string::npos) {
        return fail("w13b cli: json 输出不符");
    }
    if (json.out.find("\"bound\": true") != std::string::npos) {
        return fail("w13b cli: json 不应出现已绑定 Ref");
    }
    auto missing = run_cli({"parse-txt", common::path_join(root, "no_such_dir")});
    if (missing.code != 3) return fail("w13b cli: 缺失目录退出码 != 3");

    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("w13b cli: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", "{}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.程序集 main\n.子程序 _启动子程序, 整数型\n"
         "    不存在的子程序 (1)\n    返回 (0)\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    auto unresolved = run_cli({"parse-txt", directory});
    remove_directory_tree(directory);
    if (unresolved.code != 0) {
        return fail("w13b cli: 未解析名字不应失败 rc=" +
                    std::to_string(unresolved.code));
    }
    if (unresolved.err.find("不存在的子程序") == std::string::npos ||
        unresolved.err.find(":4)") == std::string::npos) {
        return fail("w13b cli: stderr 缺少名字/行号");
    }
    return {};
}

// ---------- 混写 txt：单文件同时含声明与代码 ----------
Status test_mixed_txt_files() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("mixed txt: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", "{}\n"},
        // 根目录额外 *.e.txt：版本/支持库/常量/全局变量/DLL+参数/类型+成员/
        // 程序集/两个子程序（参数、局部变量、正文）。
        {"混写.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".常量 混写常量, \"值\", 公开\n"
         ".全局变量 混写全局, 整数型\n"
         ".DLL命令 混写DLL, 整数型, \"user32.dll\", \"MessageBoxA\", 公开\n"
         "    .参数 句柄, 整数型\n"
         "    .参数 文本, 文本型\n"
         ".数据类型 混写类型, 公开\n"
         "    .成员 字段1, 整数型\n"
         "    .成员 字段2, 文本型\n"
         ".程序集 混写程序集\n"
         ".子程序 _启动子程序, 整数型\n"
         "    返回 (0)\n"
         ".子程序 方法一, 整数型, 公开\n"
         "    .参数 参数一, 整数型\n"
         "    .局部变量 局部一, 整数型\n"
         "    局部一 ＝ 参数一\n"
         "    返回 (局部一)\n"
         ".子程序 方法二\n"
         "    .参数 参数二, 文本型\n"
         "    输出调试文本 (参数二)\n"},
        // 代码/ 下也允许混写；没有 .程序集 → 自动归默认程序集（程序集1）。
        {"代码/混写代码.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".常量 代码常量, \"1\"\n"
         ".全局变量 代码全局, 整数型\n"
         ".数据类型 代码类型\n"
         "    .成员 字段A, 整数型\n"
         ".子程序 代码方法, 整数型\n"
         "    .参数 值, 整数型\n"
         "    .局部变量 结果, 整数型\n"
         "    结果 ＝ 值 ＋ 1\n"
         "    返回 (结果)\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }

    const CliResult stats = run_cli({"parse-txt", directory, "--stats"});
    if (stats.code != 0) {
        remove_directory_tree(directory);
        return fail("mixed txt: parse-txt rc=" + std::to_string(stats.code) +
                    " err=" + stats.err);
    }
    for (const char* expected :
         {"assemblies=2", "methods=4", "vars=12", "types=2", "consts=2",
          "dlls=1", "unresolved=0", "warnings=0", "raw=0"}) {
        if (stats.out.find(expected) == std::string::npos) {
            remove_directory_tree(directory);
            return fail(std::string("mixed txt: stats 缺少 ") + expected +
                        ": " + stats.out);
        }
    }
    // 代码/ 下只有 .子程序 没有 .程序集 → 默认程序集名必须为 程序集1。
    const CliResult default_assembly =
        run_cli({"parse-txt", directory, "--assembly", "程序集1"});
    if (default_assembly.code != 0) {
        remove_directory_tree(directory);
        return fail("mixed txt: 默认程序集 程序集1 未生成: " +
                    default_assembly.err);
    }

    const std::string out_e = w13b_absolute(
        common::path_join(directory, "mixed_out.e"));
    const CliResult t2e = run_cli({"t2e", directory, out_e});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("mixed txt: t2e rc=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    if (!common::path_exists(out_e)) {
        remove_directory_tree(directory);
        return fail("mixed txt: t2e 未写出 .e");
    }
    const CliResult check = run_cli({"check", directory});
    if (check.code != 0 || check.out.find("errors=0") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("mixed txt: check rc=" + std::to_string(check.code) +
                    " out=" + check.out + " err=" + check.err);
    }
    remove_directory_tree(directory);

    // 诊断：错位/未知指令必须带文件名+行号，不得静默丢弃。
    const std::string bad_directory = w13b_make_directory();
    if (bad_directory.empty()) return fail("mixed txt: 无法创建诊断临时目录");
    const std::vector<std::pair<std::string, std::string>> bad_files = {
        {"配置.config.json", "{}\n"},
        {"诊断.e.txt",
         ".版本 2\n"
         ".成员 孤立, 整数型\n"
         ".参数 无归属, 整数型\n"
         ".未知指令 1\n"},
    };
    status = w13b_write_project(bad_directory, bad_files);
    if (!status.ok()) {
        remove_directory_tree(bad_directory);
        return status;
    }
    const CliResult diagnostics = run_cli({"parse-txt", bad_directory});
    remove_directory_tree(bad_directory);
    if (diagnostics.code != 0) {
        return fail("mixed txt: 错位诊断不应失败 rc=" +
                    std::to_string(diagnostics.code) + " err=" +
                    diagnostics.err);
    }
    for (const char* expected :
         {"诊断.e.txt:2", "诊断.e.txt:3", "诊断.e.txt:4", "错位指令",
          "未知指令"}) {
        if (diagnostics.err.find(expected) == std::string::npos) {
            return fail(std::string("mixed txt: 诊断缺少 ") + expected +
                        ": " + diagnostics.err);
        }
    }
    return {};
}

Status w13b_compare_directory(const text::TextProject& ours,
                              const std::string& directory,
                              std::size_t& files_checked) {
    std::unordered_map<std::string, const text::TextFile*> by_path;
    for (const text::TextFile& file : ours.files) {
        std::string path = file.path;
        std::replace(path.begin(), path.end(), '\\', '/');
        by_path.emplace(path, &file);
    }
    std::error_code error;
    std::vector<std::filesystem::path> disk_files;
    for (std::filesystem::recursive_directory_iterator iterator(
             std::filesystem::path(common::utf8_to_wide(directory).value()),
             error);
         !error && iterator != std::filesystem::recursive_directory_iterator();
         iterator.increment(error)) {
        if (iterator->is_regular_file(error)) {
            disk_files.push_back(iterator->path());
        }
    }
    for (const std::filesystem::path& path : disk_files) {
        const std::string relative = w13b_relative_to(directory, path);
        if (by_path.find(relative) == by_path.end()) {
            g_w13b_stats.diff_report +=
                "extra: " + relative + "\n";
            ++g_w13b_stats.roundtrip_diffs;
        }
    }
    for (const auto& [relative, file] : by_path) {
        ++files_checked;
        auto disk = common::read_all(common::path_join(directory, relative));
        if (!disk.ok()) {
            g_w13b_stats.diff_report += "missing: " + relative + "\n";
            ++g_w13b_stats.roundtrip_diffs;
            continue;
        }
        bool text_file = w13b_ends_with(relative, ".txt") ||
                         w13b_ends_with(relative, ".json");
        if (!text_file) {
            if (disk.value() != file->bytes) {
                g_w13b_stats.diff_report += "binary-diff: " + relative + "\n";
                ++g_w13b_stats.roundtrip_diffs;
            }
            continue;
        }
        const std::string expected(
            reinterpret_cast<const char*>(disk.value().data()),
            disk.value().size());
        const std::string actual(reinterpret_cast<const char*>(file->bytes.data()),
                                 file->bytes.size());
        if (w13b_normalize(expected) != w13b_normalize(actual)) {
            g_w13b_stats.diff_report += "text-diff: " + relative + "\n";
            ++g_w13b_stats.roundtrip_diffs;
        }
    }
    return {};
}

Status test_w13b_roundtrip() {
    const std::string root = w13b_repo_root();
    text::ParseTxtOptions options;
    const std::string run_directory = w13b_make_directory();
    if (run_directory.empty()) return fail("w13b roundtrip: 无法创建临时目录");

    const std::string etecmd = w13b_etecmd_path();

    // 性能：minimal（缓存热）与 10 探针合计。
    {
        const auto begin = BenchClock::now();
        auto warm = text::parse_txt(
            common::path_join(root, common::path_join(
                                       "docs", common::path_join(
                                                    "reference",
                                                    "text-project-examples/minimal"))),
            options);
        g_w13b_stats.minimal_ms = elapsed_ms(begin, BenchClock::now());
        if (!warm.ok()) {
            remove_directory_tree(run_directory);
            return fail("w13b roundtrip: minimal 解析失败");
        }
        const auto probes_begin = BenchClock::now();
        for (const char* probe : kW13BProbes) {
            auto parsed =
                text::parse_txt(w13b_probe_path(root, probe), options);
            if (!parsed.ok()) {
                remove_directory_tree(run_directory);
                return fail(std::string("w13b roundtrip: ") + probe + ": " +
                            parsed.status().to_string());
            }
        }
        g_w13b_stats.probes_ms = elapsed_ms(probes_begin, BenchClock::now());
    }

    // 参考实现 et（旧路径 Desktop\et，已不在本机）与 test3 可能缺失。
    // 此时旧的“emit_txt 与探针源码直接比对”fallback 不是有效 oracle：
    // 探针是人工维护的文本，emit_txt 与其存在既有格式差异（probe 本身未变），
    // 会造成环境相关的误报。与其它依赖 et 的用例同口径：直接跳过。
    if (etecmd.empty()) {
        g_w13b_stats.roundtrip_skipped = true;
        remove_directory_tree(run_directory);
        return {};
    }

    {
        for (const char* probe : kW13BProbes) {
            const std::string probe_path = w13b_probe_path(root, probe);
            auto parsed = text::parse_txt(probe_path, options);
            if (!parsed.ok()) {
                remove_directory_tree(run_directory);
                return fail(std::string("w13b roundtrip parse ") + probe + ": " +
                            parsed.status().to_string());
            }
            const text::ParseTxtProject& project = parsed.value();
            model::ProgramSegment segment = text::make_program_segment(project);
            model::ResourceSegment resources;
            text::EmitTxtOptions emit_options;
            emit_options.meta = project.meta;
            emit_options.project_dir = root;
            auto emitted = text::emit_txt(project.program, segment, resources,
                                          emit_options);
            if (!emitted.ok()) {
                remove_directory_tree(run_directory);
                return fail(std::string("w13b roundtrip emit ") + probe + ": " +
                            emitted.status().to_string());
            }
            const std::string work =
                common::path_join(run_directory, probe);
            const std::string e_path = common::path_join(work, "probe.e");
            const std::string out_dir = common::path_join(work, "out");
            std::error_code error;
            std::filesystem::create_directories(
                std::filesystem::path(common::utf8_to_wide(work).value()),
                error);
            int exit_code = 0;
            if (auto status = w13b_run_process(
                    etecmd,
                    {"t2e", w13b_absolute(probe_path), w13b_absolute(e_path)},
                    exit_code);
                !status.ok()) {
                remove_directory_tree(run_directory);
                return status;
            }
            if (exit_code != 0) {
                remove_directory_tree(run_directory);
                return fail(std::string("w13b roundtrip t2e ") + probe +
                            ": rc=" + std::to_string(exit_code));
            }
            auto e2t = run_cli({"e2t", e_path, out_dir});
            if (e2t.code != 0) {
                remove_directory_tree(run_directory);
                return fail(std::string("w13b roundtrip e2t ") + probe +
                            ": rc=" + std::to_string(e2t.code) + " " + e2t.err);
            }
            if (auto status = w13b_compare_directory(
                    emitted.value(), out_dir, g_w13b_stats.roundtrip_files);
                !status.ok()) {
                remove_directory_tree(run_directory);
                return status;
            }
        }
    }
    remove_directory_tree(run_directory);
    if (g_w13b_stats.roundtrip_diffs != 0) {
        return fail("w13b roundtrip diff:\n" + g_w13b_stats.diff_report);
    }
    if (g_w13b_stats.minimal_ms >= 20.0) {
        return fail("w13b perf: minimal=" +
                    std::to_string(g_w13b_stats.minimal_ms) + "ms");
    }
    if (g_w13b_stats.probes_ms >= 200.0) {
        return fail("w13b perf: probes10=" +
                    std::to_string(g_w13b_stats.probes_ms) + "ms");
    }
    return {};
}

// ---------- W36：e2t 空 窗口/ 目录不得破坏 t2e 往返 ----------
Status test_w36_e2t_t2e_empty_window() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("w36: 无法创建临时目录");

    const std::string source_project = common::path_join(directory, "source");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\n"
         "    \"程序类型\": 1,\n"
         "    \"名称\": \"w36\",\n"
         "    \"支持库\": [\"krnln\"]\n"
         "}\n"},
        {"常量.e.txt", ".版本 2\n"},
        {"全局变量.e.txt", ".版本 2\n"},
        {"自定义类型.e.txt", ".版本 2\n"},
        {"DLL.e.txt", ""},
        {"代码/main.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 main\n"
         ".子程序 _启动子程序, 整数型\n    返回 (0)\n"},
    };
    if (auto status = w13b_write_project(source_project, files);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }

    // 先由文本工程生成基准 .e，再 e2t 回去（e2t 总是创建空 窗口/）。
    const std::string first_e = common::path_join(directory, "first.e");
    auto first_t2e = run_cli({"t2e", source_project, w13b_absolute(first_e)});
    if (first_t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("w36: 初始 t2e 失败 code=" +
                    std::to_string(first_t2e.code) + " err=" + first_t2e.err);
    }
    const std::string text_dir = common::path_join(directory, "text");
    auto e2t =
        run_cli({"e2t", w13b_absolute(first_e), w13b_absolute(text_dir)});
    if (e2t.code != 0) {
        remove_directory_tree(directory);
        return fail("w36: e2t 失败 code=" + std::to_string(e2t.code) +
                    " err=" + e2t.err);
    }
    const std::string window_dir = common::path_join(text_dir, "窗口");
    if (!common::path_exists(window_dir)) {
        remove_directory_tree(directory);
        return fail("w36: e2t 未创建 窗口/ 目录");
    }

    // 无窗口工程：空 窗口/ 目录必须视为无窗口，t2e 应成功。
    const std::string roundtrip_e =
        common::path_join(directory, "roundtrip.e");
    auto roundtrip = run_cli(
        {"t2e", w13b_absolute(text_dir), w13b_absolute(roundtrip_e)});
    if (roundtrip.code != 0) {
        remove_directory_tree(directory);
        return fail("w36: 空 窗口/ 目录导致 t2e 失败 code=" +
                    std::to_string(roundtrip.code) + " err=" + roundtrip.err);
    }
    auto roundtrip_bytes = common::read_all(roundtrip_e);
    if (!roundtrip_bytes.ok() || roundtrip_bytes.value().empty()) {
        remove_directory_tree(directory);
        return fail("w36: t2e 未写出 .e");
    }

    // 生成的 .e 必须能被 parse_e 读取。
    container::Container parsed;
    if (auto status = parsed.parse_file(roundtrip_e); !status.ok()) {
        remove_directory_tree(directory);
        return fail("w36: 回环 .e 容器解析失败: " + status.to_string());
    }
    std::size_t program_index = parsed.segment_count();
    std::size_t resource_index = parsed.segment_count();
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag ==
            model::kProgramSegmentTypeTag) {
            program_index = i;
        } else if (parsed.segments()[i].type_tag ==
                   model::kResourceSegmentTypeTag) {
            resource_index = i;
        }
    }
    if (program_index == parsed.segment_count()) {
        remove_directory_tree(directory);
        return fail("w36: 回环 .e 缺少程序段");
    }
    auto program_model =
        model::ProgramSegment::parse(parsed.data(program_index));
    if (!program_model.ok()) {
        remove_directory_tree(directory);
        return fail("w36: 回环 .e 程序段解析失败: " +
                    program_model.status().to_string());
    }
    model::ResourceSegment resource_model;
    const model::ResourceSegment* resource = nullptr;
    if (resource_index != parsed.segment_count()) {
        auto parsed_resource =
            model::ResourceSegment::parse(parsed.data(resource_index));
        if (!parsed_resource.ok()) {
            remove_directory_tree(directory);
            return fail("w36: 回环 .e 资源段解析失败: " +
                        parsed_resource.status().to_string());
        }
        resource_model = parsed_resource.take();
        resource = &resource_model;
    }
    auto program = codec::parse_e(program_model.value(), resource);
    if (!program.ok()) {
        remove_directory_tree(directory);
        return fail("w36: 回环 .e parse_e 失败: " +
                    program.status().to_string());
    }

    // 窗口/ 下存在 form 产物却无法匹配窗口模型时仍须报错（严格性不回退）。
    if (auto status =
            w13b_write_project(text_dir,
                               {{"窗口/坏窗口.form.e.txt", ".版本 2\n"}});
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string bad_e = common::path_join(directory, "bad.e");
    auto bad = run_cli({"t2e", w13b_absolute(text_dir), w13b_absolute(bad_e)});
    remove_directory_tree(directory);
    if (bad.code != 3) {
        return fail("w36: 存在 form 产物但无窗口模型时退出码应为 3，实际=" +
                    std::to_string(bad.code));
    }
    if (bad.err.find("窗口工程缺少有效的") == std::string::npos) {
        return fail("w36: 缺少窗口工程诊断: " + bad.err);
    }
    return {};
}

// ---------- C23-2：`.参数 x, 窗口组件` 类型保真 ----------
// `窗口组件` 是支持库组件型的父类型占位（0x00010000，state 无 bit6），
// 不是具体组件类型；parse_txt/t2e 不得把它落成 0（ECL 按整数型读取）。
Status test_c23_window_component_param_type() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) {
        return fail("c23 window_component: 无法创建临时目录");
    }
    const std::string source = common::path_join(directory, "source");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\n"
         "    \"程序类型\": 1,\n"
         "    \"名称\": \"c23_window_component\",\n"
         "    \"支持库\": [\"krnln\"]\n"
         "}\n"},
        {"常量.e.txt", ".版本 2\n"},
        {"全局变量.e.txt", ".版本 2\n"},
        {"自定义类型.e.txt", ".版本 2\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 接收组件\n"
         ".参数 目标, 窗口组件\n"
         ".子程序 _启动子程序, 整数型\n"
         "    返回 (0)\n"},
    };
    if (auto status = w13b_write_project(source, files); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    // 读 .e 里名为 name 的变量类型码；用于断言类型保真（整文件不可回环
    // 时的第二出口）。
    const auto find_var_type = [](const std::string& path,
                                  const std::string& name,
                                  std::uint32_t& type,
                                  std::string& error) -> bool {
        container::Container parsed;
        if (auto status = parsed.parse_file(path); !status.ok()) {
            error = status.to_string();
            return false;
        }
        std::size_t program_index = parsed.segment_count();
        std::size_t resource_index = parsed.segment_count();
        for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
            if (parsed.segments()[i].type_tag ==
                model::kProgramSegmentTypeTag) {
                program_index = i;
            } else if (parsed.segments()[i].type_tag ==
                       model::kResourceSegmentTypeTag) {
                resource_index = i;
            }
        }
        if (program_index == parsed.segment_count()) {
            error = "缺少程序段";
            return false;
        }
        auto program_model =
            model::ProgramSegment::parse(parsed.data(program_index));
        if (!program_model.ok()) {
            error = program_model.status().to_string();
            return false;
        }
        model::ResourceSegment resource_model;
        const model::ResourceSegment* resource = nullptr;
        if (resource_index != parsed.segment_count()) {
            auto parsed_resource =
                model::ResourceSegment::parse(parsed.data(resource_index));
            if (!parsed_resource.ok()) {
                error = parsed_resource.status().to_string();
                return false;
            }
            resource_model = parsed_resource.take();
            resource = &resource_model;
        }
        auto program = codec::parse_e(program_model.value(), resource);
        if (!program.ok()) {
            error = program.status().to_string();
            return false;
        }
        for (const ast::VarDecl& var : program.value().vars) {
            if (ast::string_at(program.value(), var.name) == name) {
                type = var.type;
                return true;
            }
        }
        error = "找不到变量 " + name;
        return false;
    };

    const std::string first_e = common::path_join(directory, "first.e");
    const auto first_t2e =
        run_cli({"t2e", w13b_absolute(source), w13b_absolute(first_e)});
    if (first_t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("c23 window_component: 初始 t2e 失败 code=" +
                    std::to_string(first_t2e.code) + " err=" + first_t2e.err);
    }
    std::uint32_t type_code = 0;
    std::string type_error;
    if (!find_var_type(first_e, "目标", type_code, type_error)) {
        remove_directory_tree(directory);
        return fail("c23 window_component: t2e 产物解析失败: " + type_error);
    }
    const auto hex_code = [](std::uint32_t value) {
        char buffer[11];
        std::snprintf(buffer, sizeof(buffer), "0x%08X", value);
        return std::string(buffer);
    };
    if (type_code != 0x00010000u) {
        remove_directory_tree(directory);
        return fail("c23 window_component: 初始类型码=" + hex_code(type_code) +
                    "（应为 0x00010000）");
    }

    const std::string text_dir = common::path_join(directory, "text");
    const auto e2t = run_cli({"e2t", w13b_absolute(first_e),
                              w13b_absolute(text_dir), "--strict"});
    if (e2t.code != 0) {
        remove_directory_tree(directory);
        return fail("c23 window_component: e2t 失败 code=" +
                    std::to_string(e2t.code) + " err=" + e2t.err);
    }
    // e2t 会在程序集名前加序号（00000_main.static.e.txt），扫描代码目录，
    // 避免把文件命名细节固化进测试。
    std::string emitted_code;
    const std::string code_dir = common::path_join(text_dir, "代码");
    const std::string code_suffix = "main.static.e.txt";
    std::error_code dir_error;
    for (std::filesystem::directory_iterator iterator(
             std::filesystem::path(common::utf8_to_wide(code_dir).value()),
             dir_error);
         !dir_error && iterator != std::filesystem::directory_iterator();
         iterator.increment(dir_error)) {
        if (!iterator->is_regular_file(dir_error)) continue;
        const std::string relative = w13b_relative_to(text_dir, iterator->path());
        if (relative.size() >= code_suffix.size() &&
            relative.compare(relative.size() - code_suffix.size(),
                             code_suffix.size(), code_suffix) == 0) {
            emitted_code = common::path_join(text_dir, relative);
            break;
        }
    }
    if (emitted_code.empty()) {
        remove_directory_tree(directory);
        return fail("c23 window_component: e2t 未写出代码文件");
    }
    auto emitted_bytes = common::read_all(emitted_code);
    if (!emitted_bytes.ok() || emitted_bytes.value().empty()) {
        remove_directory_tree(directory);
        return fail("c23 window_component: e2t 代码文件不可读");
    }
    const std::string emitted_text(
        reinterpret_cast<const char*>(emitted_bytes.value().data()),
        emitted_bytes.value().size());
    if (emitted_text.find(".参数 目标, 窗口组件") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("c23 window_component: e2t 未保留窗口组件类型: " +
                    emitted_text);
    }

    const std::string roundtrip_e =
        common::path_join(directory, "roundtrip.e");
    const auto roundtrip = run_cli({"t2e", w13b_absolute(text_dir),
                                    w13b_absolute(roundtrip_e)});
    if (roundtrip.code != 0) {
        remove_directory_tree(directory);
        return fail("c23 window_component: 回环 t2e 失败 code=" +
                    std::to_string(roundtrip.code) + " err=" + roundtrip.err);
    }
    auto first_bytes = common::read_all(first_e);
    auto roundtrip_bytes = common::read_all(roundtrip_e);
    if (!first_bytes.ok() || !roundtrip_bytes.ok() ||
        first_bytes.value() != roundtrip_bytes.value()) {
        // 整文件不可回环时退一步断言 AST 类型码，仍保证类型未丢失。
        std::uint32_t roundtrip_type = 0;
        std::string roundtrip_error;
        if (!find_var_type(roundtrip_e, "目标", roundtrip_type,
                           roundtrip_error)) {
            remove_directory_tree(directory);
            return fail("c23 window_component: 回环产物解析失败: " +
                        roundtrip_error);
        }
        remove_directory_tree(directory);
        if (roundtrip_type != 0x00010000u) {
            return fail("c23 window_component: 回环类型码=" +
                        hex_code(roundtrip_type) + "（应为 0x00010000）");
        }
        return fail("c23 window_component: e2t→t2e 整文件非字节回环");
    }
    remove_directory_tree(directory);
    return {};
}

// ---------- W13C：非法块 / 缺循环尾诊断（t2e 容错仍为 warning） ----------
Status test_w13c_blocks() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("w13c blocks: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", "{}\n"},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 i, 整数型\n"
         "    .计次循环首 (3, i)\n"
         "        .如果结束\n"
         "    返回 (0)\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }

    const auto collect = [](const text::ParseTxtProject& project) {
        std::vector<std::string> rows;
        for (const text::ParseTxtWarning& warning : project.warnings) {
            if (warning.message.rfind("PARSE_BLOCK_INVALID", 0) == 0 ||
                warning.message.rfind("PARSE_LOOP_TAIL_MISSING", 0) == 0) {
                rows.push_back(warning.file + ":" +
                               std::to_string(warning.line) + ":" +
                               warning.message);
            }
        }
        return rows;
    };

    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    if (!parsed.ok()) {
        remove_directory_tree(directory);
        return fail("w13c blocks: parse: " + parsed.status().to_string());
    }
    auto second = text::parse_txt(directory, options);
    if (!second.ok()) {
        remove_directory_tree(directory);
        return fail("w13c blocks: parse2: " + second.status().to_string());
    }

    // 连跑两次诊断必须完全一致（错误码/文案/位置稳定）。
    if (collect(parsed.value()) != collect(second.value())) {
        remove_directory_tree(directory);
        return fail("w13c blocks: 两次解析诊断不一致");
    }

    bool block_invalid = false;
    bool loop_tail = false;
    bool disguised = false;
    for (const text::ParseTxtWarning& warning : parsed.value().warnings) {
        if (warning.message.rfind("PARSE_BLOCK_INVALID", 0) == 0) {
            block_invalid = true;
            if (warning.file != "代码/main.e.txt" || warning.line != 6 ||
                warning.message.find("块头/块尾错位") == std::string::npos ||
                warning.message.find("6:9") == std::string::npos) {
                remove_directory_tree(directory);
                return fail("w13c blocks: 块错位诊断不符: " + warning.file +
                            ":" + std::to_string(warning.line) + " " +
                            warning.message);
            }
        }
        if (warning.message.rfind("PARSE_LOOP_TAIL_MISSING", 0) == 0) {
            loop_tail = true;
            if (warning.file != "代码/main.e.txt" || warning.line != 5 ||
                warning.message.find("未闭合的循环") == std::string::npos ||
                warning.message.find("5:5") == std::string::npos) {
                remove_directory_tree(directory);
                return fail("w13c blocks: 缺循环尾诊断不符: " + warning.file +
                            ":" + std::to_string(warning.line) + " " +
                            warning.message);
            }
        }
        if (warning.message.rfind("PARSE_DISGUISED_CODE", 0) == 0) {
            disguised = true;
        }
    }
    if (!block_invalid || !loop_tail || !disguised) {
        remove_directory_tree(directory);
        return fail("w13c blocks: 缺少诊断 block=" +
                    std::to_string(block_invalid ? 1 : 0) + " loop=" +
                    std::to_string(loop_tail ? 1 : 0) + " disguised=" +
                    std::to_string(disguised ? 1 : 0));
    }

    // t2e 容错：同一工程 parse-txt（t2e 通路）仍退出 0，且降级为 warning。
    auto tolerant = run_cli({"parse-txt", directory});
    if (tolerant.code != 0) {
        remove_directory_tree(directory);
        return fail("w13c blocks: parse-txt 容错应退出 0，实际 " +
                    std::to_string(tolerant.code));
    }
    if (tolerant.err.find("PARSE_BLOCK_INVALID") == std::string::npos ||
        tolerant.err.find("PARSE_LOOP_TAIL_MISSING") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("w13c blocks: parse-txt stderr 缺少稳定错误码: " +
                    tolerant.err);
    }

    // 编译严格性：B104 T11 起 txt 通路与 `.e` 同口径——raw 行交给
    // expand_text_code_syntax 按 ECL 源码语义解析，非法行报 `错误(14)`
    // （不再报 PARSE_DISGUISED_CODE），check 退出 1。
    auto strict = run_cli({"check", directory});
    remove_directory_tree(directory);
    if (strict.code != 1) {
        return fail("w13c blocks: check 应退出 1，实际 " +
                    std::to_string(strict.code));
    }
    if (strict.out.find("error ECL_14") == std::string::npos ||
        strict.out.find("错误(14):") == std::string::npos) {
        return fail("w13c blocks: check stdout 缺少 ECL_14 诊断: " +
                    strict.out + " | err: " + strict.err);
    }
    return {};
}

// ---------- W30：多分支 .判断 的 t2e 编码 ----------
// 回归：ECL 对缺少 `36` 参数分隔的第二个 `.判断` 分支会编译挂起。
// t2e 产物里每个 `53 6E` 头的参数表都必须以 `36` 开头，且 parse_e 回读
// 的 Case.had_sep 为 1；同时验证 parse_e → emit_e 段 5 逐字节回环。
Status test_w30_judge_chain() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) {
        return fail("w30_judge_chain: 无法创建临时目录");
    }
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"w30\",\"支持库\":[\"krnln\"]}\n"},
        {"DLL.e.txt", ".版本 2\n"},
        {"全局变量.e.txt", ".版本 2\n"},
        {"常量.e.txt", ".版本 2\n"},
        {"自定义类型.e.txt", ".版本 2\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 x, 整数型\n"
         "    x ＝ 2\n"
         "    .判断开始 (x ＝ 1)\n"
         "        x ＝ 10\n"
         "    .判断 (x ＝ 2)\n"
         "        x ＝ 20\n"
         "    .判断 (x ＝ 3)\n"
         "        x ＝ 30\n"
         "    .默认\n"
         "        x ＝ 40\n"
         "    .判断结束\n"
         "    返回 (x)\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return fail("w30_judge_chain: 写工程失败: " + status.to_string());
    }
    const std::string out_e =
        common::path_join(directory, "w30_judge_chain.e");
    const CliResult t2e = run_cli({"t2e", directory, out_e});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("w30_judge_chain: t2e 失败 code=" +
                    std::to_string(t2e.code) + ": " + t2e.err);
    }
    container::Container container_file;
    status = container_file.parse_file(out_e);
    remove_directory_tree(directory);  // 段数据已装载进 Container 缓冲。
    if (!status.ok()) {
        return fail("w30_judge_chain: 容器解析失败: " + status.to_string());
    }
    std::optional<model::ProgramSegment> model_program;
    for (std::size_t i = 0; i < container_file.segment_count(); ++i) {
        if (container_file.segments()[i].type_tag !=
            model::kProgramSegmentTypeTag) {
            continue;
        }
        auto parsed = model::ProgramSegment::parse(container_file.data(i));
        if (!parsed.ok()) {
            return fail("w30_judge_chain: 程序段解析失败: " +
                        parsed.status().to_string());
        }
        model_program = parsed.value();
        break;
    }
    if (!model_program.has_value()) {
        return fail("w30_judge_chain: t2e 产物缺少 0x300 程序段");
    }
    auto ast_program = codec::parse_e(*model_program, nullptr);
    if (!ast_program.ok()) {
        return fail("w30_judge_chain: parse_e 失败: " +
                    ast_program.status().to_string());
    }
    const ast::Program& program = ast_program.value();
    int normal_cases = 0;
    int default_cases = 0;
    bool judge_found = false;
    for (std::size_t mi = 0; mi < program.methods.size(); ++mi) {
        const ast::Method& method = program.methods[mi];
        const ast::Stmt* body = ast::stmt_at(program, method.body);
        if (body == nullptr) continue;
        for (std::uint32_t si = 0; si < body->kids.count; ++si) {
            const ast::Stmt* stmt = ast::stmt_at(
                program, program.arena.stmt_children[body->kids.begin + si]);
            if (stmt == nullptr || stmt->kind != ast::StmtKind::Judge) continue;
            judge_found = true;
            const auto& seg5 = model_program->methods[mi].sections.data[5];
            // `.判断开始 (…)` 块首同样必须以 36 开头。
            if (stmt->offset + 18 > seg5.size()) {
                return fail("w30_judge_chain: 判断块首越界");
            }
            const std::uint32_t head_note_len =
                static_cast<std::uint32_t>(seg5[stmt->offset + 14]) |
                (static_cast<std::uint32_t>(seg5[stmt->offset + 15]) << 8) |
                (static_cast<std::uint32_t>(seg5[stmt->offset + 16]) << 16) |
                (static_cast<std::uint32_t>(seg5[stmt->offset + 17]) << 24);
            const std::size_t head_args = stmt->offset + 18 + head_note_len;
            if (head_args >= seg5.size() || seg5[head_args] != 0x36) {
                return fail("w30_judge_chain: 6D 6E 后参数表未以 36 开头");
            }
            for (std::uint32_t ci = 0; ci < stmt->kids2.count; ++ci) {
                const ast::Case& item =
                    program.arena.cases[stmt->kids2.begin + ci];
                if (item.is_default != 0) {
                    ++default_cases;
                    continue;
                }
                ++normal_cases;
                if (item.had_sep == 0) {
                    return fail("w30_judge_chain: 判断分支缺少 36 参数分隔"
                                "（had_sep=0）");
                }
                const std::size_t base = item.offset;
                if (base + 18 > seg5.size()) {
                    return fail("w30_judge_chain: 分支头越界");
                }
                const std::uint32_t note_len =
                    static_cast<std::uint32_t>(seg5[base + 14]) |
                    (static_cast<std::uint32_t>(seg5[base + 15]) << 8) |
                    (static_cast<std::uint32_t>(seg5[base + 16]) << 16) |
                    (static_cast<std::uint32_t>(seg5[base + 17]) << 24);
                const std::size_t args = base + 18 + note_len;
                if (args >= seg5.size() || seg5[args] != 0x36) {
                    return fail("w30_judge_chain: 53 6E 后参数表未以 36 开头"
                                "（分支 0x" +
                                w12_hex(item.offset) + "）");
                }
            }
        }
    }
    if (!judge_found || normal_cases != 2 || default_cases != 1) {
        return fail("w30_judge_chain: 判断分支计数不符 judge=" +
                    std::to_string(judge_found ? 1 : 0) + " cases=" +
                    std::to_string(normal_cases) + " default=" +
                    std::to_string(default_cases));
    }
    // parse_e → emit_e 段 5 必须逐字节相同（FromE 回环）。
    for (std::size_t mi = 0; mi < program.methods.size(); ++mi) {
        const ast::Method& method = program.methods[mi];
        if (model_program->methods[mi].sections.data[5].empty()) continue;
        auto emitted = codec::emit_method_code(program, method);
        if (!emitted.ok()) {
            return fail("w30_judge_chain: emit_method_code 失败: " +
                        emitted.status().to_string());
        }
        if (emitted.value().seg5 !=
            model_program->methods[mi].sections.data[5]) {
            return fail("w30_judge_chain: parse_e→emit_e 段 5 回环不一致");
        }
    }
    return {};
}

// ---------- T50：t2e --text-code 混合输出（问题叶子语句→0x40 文本行） ----------
// 默认 t2e 输出必须零变化；--text-code 只改写“回编会丢上下文”的叶子语句：
//  - 下标表达式为调用（`arr[取下标(i)]`，字节 `3A 21`）；
//  - 同运算符折叠链 >=3 操作数（`total ＋ a ＋ b`，长整数变参 codegen 缺口）。
// 块结构与已分配 TAG 的声明保持字节码。
Status test_t50_text_code_mixed() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("t50 text-code: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"t50\",\"支持库\":[\"krnln\"]}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 i, 整数型\n"
         ".局部变量 arr, 整数型, , \"0\"\n"
         ".局部变量 total, 长整数型\n"
         "    重定义数组 (arr, 假, 3)\n"
         "    i ＝ 1\n"
         "    arr [取下标 (i)] ＝ 10\n"
         "    total ＝ 1\n"
         "    total ＝ total ＋ 到长整数 (arr [1]) ＋ 到长整数 (arr [2])\n"
         "    返回 (0)\n"
         ".子程序 取下标, 整数型\n"
         ".参数 n, 整数型\n"
         "    返回 (n)\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return fail("t50 text-code: 写工程失败: " + status.to_string());
    }
    const std::string default_e =
        common::path_join(directory, "t50_default.e");
    const std::string text_code_e =
        common::path_join(directory, "t50_textcode.e");
    const CliResult plain_run = run_cli({"t2e", directory, default_e});
    const CliResult code_run =
        run_cli({"t2e", "--text-code", directory, text_code_e});
    if (plain_run.code != 0 || code_run.code != 0) {
        remove_directory_tree(directory);
        return fail("t50 text-code: t2e 失败 plain=" +
                    std::to_string(plain_run.code) + " code=" +
                    std::to_string(code_run.code) + ": " + code_run.err);
    }
    // 统计 `.e` 里 parse_e 读出的 TextCode 语句数；失败返回 -1。
    const auto count_text_code = [](const std::string& path) -> int {
        container::Container container_file;
        if (!container_file.parse_file(path).ok()) return -1;
        for (std::size_t i = 0; i < container_file.segment_count(); ++i) {
            if (container_file.segments()[i].type_tag !=
                model::kProgramSegmentTypeTag) {
                continue;
            }
            auto program_model =
                model::ProgramSegment::parse(container_file.data(i));
            if (!program_model.ok()) return -1;
            auto program = codec::parse_e(program_model.value(), nullptr);
            if (!program.ok()) return -1;
            int text_code = 0;
            for (const ast::Stmt& stmt : program.value().arena.stmts) {
                if (stmt.kind == ast::StmtKind::TextCode) ++text_code;
            }
            return text_code;
        }
        return -1;
    };
    const int plain_text_code = count_text_code(default_e);
    const int code_text_code = count_text_code(text_code_e);
    remove_directory_tree(directory);
    if (plain_text_code != 0) {
        return fail("t50 text-code: 默认 t2e 不应产生 TextCode，实际 " +
                    std::to_string(plain_text_code));
    }
    if (code_text_code < 2) {
        return fail("t50 text-code: --text-code 改写语句过少，实际 " +
                    std::to_string(code_text_code));
    }
    return {};
}

// ---------- T50：t2e 按 `代码/<目录>/` 生成 0x0E 分组段 ----------
// 完整相对目录作为组名（`\` 连接，保留父子层级）；根目录程序集不分组。
Status test_t50_group_segment() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("t50 groups: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"t50g\",\"支持库\":[\"krnln\"]}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         "    标准输出 (, 到文本 (子一_fn ()) ＋ 到文本 (子二_fn ()))\n"
         "    返回 (0)\n"},
        {"代码/子/一.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 子一\n"
         ".子程序 子一_fn, 整数型, 公开\n    返回 (1)\n"},
        {"代码/子/深/二.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 子二\n"
         ".子程序 子二_fn, 整数型, 公开\n    返回 (2)\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return fail("t50 groups: 写工程失败: " + status.to_string());
    }
    const std::string out_e = common::path_join(directory, "t50_groups.e");
    const CliResult t2e = run_cli({"t2e", directory, out_e});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("t50 groups: t2e 失败 code=" +
                    std::to_string(t2e.code) + ": " + t2e.err);
    }
    container::Container container_file;
    status = container_file.parse_file(out_e);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return fail("t50 groups: 容器解析失败: " + status.to_string());
    }
    const model::ModuleInfo info = model::parse_module_info(container_file);
    remove_directory_tree(directory);
    if (!info.issues.empty()) {
        return fail("t50 groups: 0x0E 解析问题 " +
                    std::to_string(info.issues.size()));
    }
    if (info.groups.groups.size() != 2) {
        return fail("t50 groups: 组数 " +
                    std::to_string(info.groups.groups.size()) + "（期望 2）");
    }
    const model::GroupRecord& parent_group = info.groups.groups[0];
    const model::GroupRecord& child_group = info.groups.groups[1];
    if (parent_group.name != "子" || child_group.name != "深") {
        return fail("t50 groups: 组名不符: [" + parent_group.name + "] [" +
                    child_group.name + "]（期望 单级 子/深）");
    }
    if (parent_group.parent != 0 || child_group.parent != parent_group.id) {
        return fail("t50 groups: parent 链不符: 子.parent=" +
                    std::to_string(parent_group.parent) + " 深.parent=" +
                    std::to_string(child_group.parent) + " 子.id=" +
                    std::to_string(parent_group.id));
    }
    if (parent_group.tags.size() != 1 || child_group.tags.size() != 1) {
        return fail("t50 groups: 组内 TAG 数不符");
    }
    return {};
}

// ---------- T50b：官方 样本4.e（`a/b` 两级目录）e2t → t2e 回环 ----------
// fixture = 只读样本 样本4.e 的副本（1.8KB，见 fixtures README）。
// e2t 必须按 parent 链输出 `代码/a` 与 `代码/a/b`；t2e 必须写回
// 单级组名 a/b 与正确的 parent 链，根程序集不分组。
Status test_t50_group_tree_roundtrip() {
    const std::string fixture =
        "tests/fixtures/t2e-group-tree/golden/sample4.e";
    if (!common::path_exists(fixture)) {
        return fail("t50b groups: 缺少 fixture " + fixture);
    }
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("t50b groups: 无法创建临时目录");
    const std::string out_dir = common::path_join(directory, "s4");
    const CliResult e2t = run_cli({"e2t", fixture, out_dir});
    if (e2t.code != 0) {
        remove_directory_tree(directory);
        return fail("t50b groups: e2t 失败 code=" +
                    std::to_string(e2t.code) + ": " + e2t.err);
    }
    const std::string code_dir = common::path_join(out_dir, "代码");
    const std::string a_dir = common::path_join(code_dir, "a");
    const std::string b_dir = common::path_join(a_dir, "b");
    const std::string expected_a =
        common::path_join(a_dir, "程序集1.static.e.txt");
    const std::string expected_b =
        common::path_join(b_dir, "程序集2.static.e.txt");
    if (!common::path_exists(expected_a) ||
        !common::path_exists(expected_b)) {
        remove_directory_tree(directory);
        return fail("t50b groups: e2t 未按 parent 链输出目录: " + expected_a +
                    " / " + expected_b);
    }
    if (common::path_exists(common::path_join(code_dir, "b"))) {
        remove_directory_tree(directory);
        return fail("t50b groups: e2t 把 b 平铺到了 代码/b");
    }
    const std::string out_e = common::path_join(directory, "s4b.e");
    const CliResult t2e = run_cli({"t2e", out_dir, out_e});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("t50b groups: t2e 失败 code=" +
                    std::to_string(t2e.code) + ": " + t2e.err);
    }
    container::Container parsed;
    if (auto status = parsed.parse_file(out_e); !status.ok()) {
        remove_directory_tree(directory);
        return fail("t50b groups: 容器解析失败: " + status.to_string());
    }
    const model::ModuleInfo info = model::parse_module_info(parsed);
    std::size_t program_index = parsed.segment_count();
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag ==
            model::kProgramSegmentTypeTag) {
            program_index = i;
        }
    }
    if (program_index == parsed.segment_count()) {
        remove_directory_tree(directory);
        return fail("t50b groups: 回环 .e 缺少程序段");
    }
    auto program_model =
        model::ProgramSegment::parse(parsed.data(program_index));
    remove_directory_tree(directory);
    if (!info.issues.empty()) {
        return fail("t50b groups: 0x0E 解析问题 " +
                    std::to_string(info.issues.size()));
    }
    if (info.groups.groups.size() != 2) {
        return fail("t50b groups: 组数 " +
                    std::to_string(info.groups.groups.size()) + "（期望 2）");
    }
    const model::GroupRecord& root = info.groups.groups[0];
    const model::GroupRecord& child = info.groups.groups[1];
    if (root.name != "a" || child.name != "b") {
        return fail("t50b groups: 组名不符: [" + root.name + "] [" +
                    child.name + "]");
    }
    if (root.parent != 0 || child.parent != root.id) {
        return fail("t50b groups: parent 链不符: a.parent=" +
                    std::to_string(root.parent) + " b.parent=" +
                    std::to_string(child.parent) + " a.id=" +
                    std::to_string(root.id));
    }
    if (root.tags.size() != 1 || child.tags.size() != 1 ||
        root.tags[0] == child.tags[0] ||
        (root.tags[0] >> 24) != 0x09u || (child.tags[0] >> 24) != 0x09u) {
        return fail("t50b groups: 组内 TAG 归属不符");
    }
    if (!program_model.ok()) {
        return fail("t50b groups: 程序段解析失败: " +
                    program_model.status().to_string());
    }
    std::uint32_t tag_a = 0;
    std::uint32_t tag_b = 0;
    std::uint32_t tag_root = 0;
    for (const model::Assembly& assembly : program_model.value().assemblies) {
        if (assembly.name == "程序集1") tag_a = assembly.tag;
        if (assembly.name == "程序集2") tag_b = assembly.tag;
        if (assembly.name == "程序集3") tag_root = assembly.tag;
    }
    if (tag_a == 0 || tag_b == 0 || tag_root == 0) {
        return fail("t50b groups: 程序集名缺失（程序集1/2/3）");
    }
    if (root.tags[0] != tag_a || child.tags[0] != tag_b) {
        return fail("t50b groups: TAG 未按目录归属: a=" +
                    std::to_string(root.tags[0]) + " b=" +
                    std::to_string(child.tags[0]));
    }
    if (tag_root == root.tags[0] || tag_root == child.tags[0]) {
        return fail("t50b groups: 根程序集不应分组");
    }
    return {};
}

// ---------- B103：t2e 的 `.如果` 块必须带 `50`（否则）标记 ----------
// ECL 真实样本 350 个如果块对应 350 个 `50`（bytecode.md §7）。无 `.否则`
// 时 ECL 用 “50 + 空 else 体” 编码；t2e 省略 `50` 会让 ECL 静态编译以
// `(错误:-9) 易语言进程意外结束！` 崩溃。`.如果真`（6C）不带 `50`。
Status test_b103_if_else_marker() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("b103 if else: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"b103\",\"支持库\":[\"krnln\"]}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 i, 整数型\n"
         "    i ＝ 1\n"
         "    .如果 (i ＝ 2)\n"
         "        i ＝ 3\n"
         "    .如果结束\n"
         "    .如果真 (i ＝ 4)\n"
         "        i ＝ 5\n"
         "    .如果真结束\n"
         "    返回 (i)\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return fail("b103 if else: 写工程失败: " + status.to_string());
    }
    const std::string out_e = common::path_join(directory, "b103.e");
    const CliResult t2e = run_cli({"t2e", directory, out_e});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("b103 if else: t2e 失败 code=" +
                    std::to_string(t2e.code) + ": " + t2e.err);
    }
    container::Container container_file;
    status = container_file.parse_file(out_e);
    remove_directory_tree(directory);  // 段数据已装载进 Container 缓冲。
    if (!status.ok()) {
        return fail("b103 if else: 容器解析失败: " + status.to_string());
    }
    std::optional<model::ProgramSegment> model_program;
    for (std::size_t i = 0; i < container_file.segment_count(); ++i) {
        if (container_file.segments()[i].type_tag !=
            model::kProgramSegmentTypeTag) {
            continue;
        }
        auto parsed = model::ProgramSegment::parse(container_file.data(i));
        if (!parsed.ok()) {
            return fail("b103 if else: 程序段解析失败: " +
                        parsed.status().to_string());
        }
        model_program = parsed.value();
        break;
    }
    if (!model_program.has_value()) {
        return fail("b103 if else: t2e 产物缺少 0x300 程序段");
    }
    auto ast_program = codec::parse_e(*model_program, nullptr);
    if (!ast_program.ok()) {
        return fail("b103 if else: parse_e 失败: " +
                    ast_program.status().to_string());
    }
    const ast::Program& program = ast_program.value();
    bool saw_if = false;
    bool saw_if_true = false;
    for (std::size_t mi = 0; mi < program.methods.size(); ++mi) {
        const ast::Method& method = program.methods[mi];
        const ast::Stmt* body = ast::stmt_at(program, method.body);
        if (body == nullptr) continue;
        const auto& seg5 = model_program->methods[mi].sections.data[5];
        for (std::uint32_t si = 0; si < body->kids.count; ++si) {
            const ast::Stmt* stmt = ast::stmt_at(
                program, program.arena.stmt_children[body->kids.begin + si]);
            if (stmt == nullptr) continue;
            const bool is_if = stmt->kind == ast::StmtKind::If;
            const bool is_if_true = stmt->kind == ast::StmtKind::IfTrue;
            if (!is_if && !is_if_true) continue;
            const std::uint8_t first_closer = is_if ? 0x51 : 0x52;
            const std::uint8_t second_closer = is_if ? 0x72 : 0x73;
            std::size_t closer = seg5.size();
            for (std::size_t p = stmt->offset + 1; p + 1 < seg5.size(); ++p) {
                if (seg5[p] == first_closer && seg5[p + 1] == second_closer) {
                    closer = p;
                    break;
                }
            }
            if (closer == seg5.size() || closer == 0) {
                return fail("b103 if else: 未找到块尾（0x" +
                            w12_hex(static_cast<std::uint32_t>(stmt->offset)) +
                            "）");
            }
            if (is_if) {
                saw_if = true;
                // 无 `.否则` 的如果块：ECL 编码为 50 + 空 else 体。
                if (seg5[closer - 1] != 0x50) {
                    return fail("b103 if else: 如果块缺少 50 否则标记"
                                "（块尾前是 0x" +
                                w12_hex(seg5[closer - 1]) + "）");
                }
            } else {
                saw_if_true = true;
                // 如果真不带 50；防止修复被错误地推广到 6C。
                if (seg5[closer - 1] == 0x50) {
                    return fail("b103 if else: 如果真块不应带 50");
                }
            }
        }
        // parse_e → emit_e 段 5 逐字节回环。
        if (seg5.empty()) continue;
        auto emitted = codec::emit_method_code(program, method);
        if (!emitted.ok()) {
            return fail("b103 if else: emit_method_code 失败: " +
                        emitted.status().to_string());
        }
        if (emitted.value().seg5 != seg5) {
            return fail("b103 if else: parse_e→emit_e 段 5 回环不一致");
        }
    }
    if (!saw_if || !saw_if_true) {
        return fail("b103 if else: 未同时找到如果/如果真块 if=" +
                    std::to_string(saw_if ? 1 : 0) + " iftrue=" +
                    std::to_string(saw_if_true ? 1 : 0));
    }
    return {};
}

// ---------- W25/P1 控件预绑定下沉到 check/exe 文本通路 ----------
//
// backlog-ecl-repro3 §2.3：控件预绑定原只在 t2e_command 内联执行，
// check <txt dir> / exe <txt dir> 直接 bind_txt_program，`按钮1` 等控件名
// 被误判为未定义。这里验证共享函数 prebind_txt_window_controls 已接入
// check 通路（0 error），且 t2e 不再输出已解决的“未找到目标”警告。
namespace {

constexpr const char* kW53WindowConfig =
    "{\n"
    "  \"程序类型\": 0,\n"
    "  \"名称\": \"w53prebind\",\n"
    "  \"支持库\": [\"krnln\"],\n"
    "  \"模块\": []\n"
    "}\n";

constexpr const char* kW53WindowForm =
    "{\n"
    "  \"备注\": \"\", \"鼠标指针\": \"00000000\", \"组件类型\": \"窗口\",\n"
    "  \"禁止\": false, \"属性\": {}, \"高度\": 300, \"宽度\": 400,\n"
    "  \"左边\": 100, \"名称\": \"_启动窗口\", \"标记\": \"\", \"顶边\": 100,\n"
    "  \"可视\": true, \"可获焦点\": false, \"类名\": \"窗口程序集_启动窗口\",\n"
    "  \"菜单\": [], \"子控件\": [\n"
    "    {\n"
    "      \"备注\": \"\", \"鼠标指针\": \"00000000\", \"组件类型\": \"按钮\",\n"
    "      \"禁止\": false, \"属性\": {}, \"高度\": 30, \"宽度\": 80,\n"
    "      \"左边\": 20, \"名称\": \"按钮1\", \"标记\": \"\", \"顶边\": 20,\n"
    "      \"可视\": true, \"可获焦点\": true, \"子控件\": []\n"
    "    }\n"
    "  ]\n"
    "}\n";

constexpr const char* kW53WindowCode =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 窗口程序集_启动窗口\n"
    ".子程序 _启动窗口_创建完毕\n"
    ".局部变量 arr, 按钮, , \"0\"\n"
    ".局部变量 i, 整数型\n"
    "    i ＝ 1\n"
    "    重定义数组 (arr, 假, 2)\n"
    "    按钮1.标题 ＝ “B”\n"
    "    _启动窗口.按钮1.标题 ＝ “BB”\n"
    "    arr [i].标题 ＝ “X”\n"
    "    arr [i].可视 ＝ 假\n"
    "    i ＝ 按钮1.取窗口句柄 ()\n"
    "    返回 ()\n";

Status w53_make_window_project(std::string& directory) {
    directory = w13b_make_directory();
    if (directory.empty()) {
        return fail("w53_prebind: 无法创建临时目录");
    }
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", kW53WindowConfig},
        {"常量.e.txt", ".版本 2\n"},
        {"全局变量.e.txt", ".版本 2\n"},
        {"自定义类型.e.txt", ".版本 2\n"},
        {"DLL.e.txt", ""},
        {"窗口/窗口1.form.json", kW53WindowForm},
        {"代码/窗口程序集_窗口1.form.e.txt", kW53WindowCode},
    };
    if (auto status = w13b_write_project(directory, files); !status.ok()) {
        remove_directory_tree(directory);
        directory.clear();
        return status;
    }
    return {};
}

}  // namespace

Status test_w53d_txt_control_prebind_check() {
    std::string directory;
    if (auto status = w53_make_window_project(directory); !status.ok()) {
        return status;
    }
    const CliResult check = run_cli({"check", directory});
    remove_directory_tree(directory);
    if (check.code != 0) {
        return fail("w53d: check <txt dir> 应为 0 error，code=" +
                    std::to_string(check.code) + " out=" + check.out +
                    " err=" + check.err);
    }
    if (check.out.find("errors=0") == std::string::npos) {
        return fail("w53d: check 汇总不是 errors=0: " + check.out);
    }
    if (check.out.find("BIND_NOT_FOUND") != std::string::npos ||
        check.out.find("BIND_RECEIVER_UNKNOWN") != std::string::npos) {
        return fail("w53d: check 仍有控件未绑定诊断: " + check.out);
    }
    return {};
}

Status test_w53e_txt_control_prebind_t2e() {
    std::string directory;
    if (auto status = w53_make_window_project(directory); !status.ok()) {
        return status;
    }
    const std::string out_e = common::path_join(directory, "probe.e");
    const CliResult t2e =
        run_cli({"t2e", directory, w13b_absolute(out_e)});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("w53e: t2e 失败 code=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    if (t2e.err.find("未找到目标") != std::string::npos) {
        remove_directory_tree(directory);
        return fail("w53e: 预绑定已解决的警告仍输出: " + t2e.err);
    }
    const CliResult check_e =
        run_cli({"check", w13b_absolute(out_e)});
    remove_directory_tree(directory);
    if (check_e.code != 0) {
        return fail("w53e: t2e 产物 check 失败 code=" +
                    std::to_string(check_e.code) + " out=" + check_e.out +
                    " err=" + check_e.err);
    }
    return {};
}

// ---------- 文本 exe 窗口错绑修复（2026-12-04） ----------
//
// A. 裸控件名按方法 owner 的窗口程序集解析：双窗口同名控件（不同类型）
//    时，各窗口程序集方法里的裸名必须绑定到本窗口的控件 TAG/类型，不能
//    命中全局 first-wins 的另一个窗口。
// B. form.json 隐式合成的控件/菜单 TAG 工程级唯一：共享分配器跨 form
//    递增；手写 `原始标识.TAG` 首次保留、重复诊断并重分配。

namespace {

constexpr const char* kScopeWindowConfig =
    "{\n"
    "  \"程序类型\": 0,\n"
    "  \"名称\": \"scope\",\n"
    "  \"支持库\": [\"krnln\"],\n"
    "  \"模块\": []\n"
    "}\n";

std::string scope_form(const char* name, const char* control_type) {
    std::string json = "{\n";
    json += "  \"组件类型\": \"窗口\", \"名称\": \"";
    json += name;
    json += "\", \"绑定程序集\": \"窗口程序集_";
    json += name;
    json += "\",\n";
    json += "  \"子控件\": [\n";
    json += "    { \"组件类型\": \"";
    json += control_type;
    json += "\", \"名称\": \"标签1\", \"高度\": 20, \"宽度\": 80,\n";
    json += "      \"左边\": 10, \"顶边\": 10 }\n";
    json += "  ]\n}\n";
    return json;
}

std::string scope_code(const char* window_name) {
    std::string text = ".版本 2\n.支持库 krnln\n\n.程序集 窗口程序集_";
    text += window_name;
    text += "\n\n.子程序 _";
    text += window_name;
    text += "_创建完毕\n    标签1.标题 ＝ “”\n";
    return text;
}

const model::WindowModel* scope_window(const text::ParseTxtProject& project,
                                       std::string_view name) {
    for (const model::WindowModel& window : project.window_set.windows) {
        if (window.name == name) return &window;
    }
    return nullptr;
}

ast::Method* scope_method(ast::Program& program, std::string_view name) {
    for (ast::Method& method : program.methods) {
        if (ast::string_at(program, method.name) == name) return &method;
    }
    return nullptr;
}

// 返回方法体内 `Member.RefExpr` 基址 Ref（`标签1.标题` 的 `标签1`）。
const ast::Ref* scope_member_base_ref(const ast::Program& program,
                                      const ast::Method& method) {
    std::vector<ast::ExprId> ids;
    class Collector final : public ast::RecursiveVisitor {
    public:
        Collector(const ast::Program& program, std::vector<ast::ExprId>& out)
            : ast::RecursiveVisitor(program), out_(out) {}

    protected:
        void enter_expr(ast::ExprId id, const ast::Expr&) override {
            out_.push_back(id);
        }

    private:
        std::vector<ast::ExprId>& out_;
    };
    Collector collector(program, ids);
    collector.visit_stmt(method.body);
    for (const ast::ExprId id : ids) {
        const ast::Expr* expr = ast::expr_at(program, id);
        if (expr == nullptr || expr->kind != ast::ExprKind::Member ||
            expr->expr_a == 0) {
            continue;
        }
        const ast::Expr* base = ast::expr_at(program, expr->expr_a);
        if (base != nullptr && base->kind == ast::ExprKind::RefExpr) {
            return ast::ref_at(program, base->ref);
        }
    }
    return nullptr;
}

}  // namespace

Status test_txt_window_scope_bare_control() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) {
        return fail("txt_window_scope: 无法创建临时目录");
    }
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", kScopeWindowConfig},
        {"窗口/窗口A.form.json", scope_form("窗口A", "标签")},
        {"窗口/窗口B.form.json", scope_form("窗口B", "按钮")},
        {"代码/窗口程序集_窗口A.form.e.txt", scope_code("窗口A")},
        {"代码/窗口程序集_窗口B.form.e.txt", scope_code("窗口B")},
        {"代码/main.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 main\n"
         ".子程序 _启动子程序, 整数型\n    返回 (0)\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    if (!parsed.ok()) {
        remove_directory_tree(directory);
        return fail("txt_window_scope: parse_txt: " +
                    parsed.status().to_string());
    }
    text::ParseTxtProject& project = parsed.value();
    std::ostringstream err;
    prebind_txt_window_controls(project, directory, "scope", err);
    const std::string warnings = err.str();

    const model::WindowModel* window_a = scope_window(project, "窗口A");
    const model::WindowModel* window_b = scope_window(project, "窗口B");
    if (window_a == nullptr || window_b == nullptr ||
        window_a->controls.empty() || window_b->controls.empty()) {
        remove_directory_tree(directory);
        return fail("txt_window_scope: 窗口模型缺失");
    }
    const std::uint32_t tag_a = window_a->controls.front().tag;
    const std::uint32_t type_a = window_a->controls.front().type_code;
    const std::uint32_t tag_b = window_b->controls.front().tag;
    const std::uint32_t type_b = window_b->controls.front().type_code;
    if (tag_a == 0 || tag_b == 0 || tag_a == tag_b || type_a == type_b) {
        remove_directory_tree(directory);
        return fail("txt_window_scope: 双窗口同名控件 TAG/类型未区分 tagA=" +
                    w12_hex(tag_a) + " tagB=" + w12_hex(tag_b));
    }
    ast::Method* method_a = scope_method(project.program, "_窗口A_创建完毕");
    ast::Method* method_b = scope_method(project.program, "_窗口B_创建完毕");
    if (method_a == nullptr || method_b == nullptr) {
        remove_directory_tree(directory);
        return fail("txt_window_scope: 找不到创建完毕方法");
    }
    const ast::Ref* ref_a = scope_member_base_ref(project.program, *method_a);
    const ast::Ref* ref_b = scope_member_base_ref(project.program, *method_b);
    // 同一工程走 CLI：check/exe 都必须正常（TAG 唯一 + 作用域解析后不
    // 引入编译期错误）。
    const CliResult check = run_cli({"check", w13b_absolute(directory)});
    const std::string exe_path = common::path_join(directory, "scope.exe");
    const CliResult build = run_cli({"exe", "--dynamic",
                                     w13b_absolute(directory),
                                     w13b_absolute(exe_path)});
    remove_directory_tree(directory);
    if (check.code != 0 ||
        check.out.find("errors=0") == std::string::npos) {
        return fail("txt_window_scope: check 失败 code=" +
                    std::to_string(check.code) + " out=" + check.out +
                    " err=" + check.err);
    }
    if (build.code != 0) {
        return fail("txt_window_scope: exe 失败 code=" +
                    std::to_string(build.code) + " out=" + build.out +
                    " err=" + build.err);
    }
    if (ref_a == nullptr || ref_b == nullptr) {
        return fail("txt_window_scope: 方法体缺少控件接收者");
    }
    if (ref_a->tag != tag_a || ref_a->bound == 0) {
        return fail("txt_window_scope: 窗口A 裸名未绑定本窗口 tag=" +
                    w12_hex(ref_a->tag) + " 期望 " + w12_hex(tag_a));
    }
    if (ref_b->tag != tag_b || ref_b->bound == 0) {
        return fail("txt_window_scope: 窗口B 裸名未绑定本窗口 tag=" +
                    w12_hex(ref_b->tag) + " 期望 " + w12_hex(tag_b));
    }
    if (!warnings.empty()) {
        // 两个窗口都有明确程序集映射，不应出现作用域相关告警。
        return fail("txt_window_scope: 出现告警: " + warnings);
    }
    return {};
}

Status test_txt_form_tag_project_unique() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) {
        return fail("txt_form_tag_unique: 无法创建临时目录");
    }
    const auto form_with_tag = [](const char* name,
                                  const char* explicit_tag) {
        std::string json = "{\n";
        json += "  \"组件类型\": \"窗口\", \"名称\": \"";
        json += name;
        json += "\", \"绑定程序集\": \"窗口程序集_";
        json += name;
        json += "\",\n";
        json += "  \"子控件\": [\n";
        json += "    { \"组件类型\": \"标签\", \"名称\": \"标签1\",\n";
        if (explicit_tag != nullptr) {
            json += "      \"原始标识\": { \"TAG\": \"";
            json += explicit_tag;
            json += "\" },\n";
        }
        json += "      \"高度\": 20, \"宽度\": 80, \"左边\": 10, \"顶边\": 10 },\n";
        json += "    { \"组件类型\": \"按钮\", \"名称\": \"按钮1\",\n";
        json += "      \"高度\": 20, \"宽度\": 80, \"左边\": 10, \"顶边\": 40 }\n";
        json += "  ]\n}\n";
        return json;
    };
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", kScopeWindowConfig},
        {"窗口/窗口A.form.json", form_with_tag("窗口A", nullptr)},
        // 显式 TAG 0x16000002 与 A 的隐式第二个控件本应冲突：预扫描必须
        // 先占位，让 A 的隐式分配跳过它；B/C 重复手写时重分配并诊断。
        {"窗口/窗口B.form.json", form_with_tag("窗口B", "0x16000002")},
        {"窗口/窗口C.form.json", form_with_tag("窗口C", "0x16000002")},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    if (!parsed.ok()) {
        remove_directory_tree(directory);
        return fail("txt_form_tag_unique: parse_txt: " +
                    parsed.status().to_string());
    }
    const text::ParseTxtProject& project = parsed.value();
    std::unordered_set<std::uint32_t> tags;
    std::size_t count = 0;
    for (const model::WindowModel& window : project.window_set.windows) {
        for (const model::Control& control : window.controls) {
            ++count;
            if (control.tag == 0 || (control.tag >> 24) != 0x16u) {
                remove_directory_tree(directory);
                return fail("txt_form_tag_unique: 控件 TAG 非法 " +
                            w12_hex(control.tag));
            }
            tags.insert(control.tag);
        }
        for (const model::Menu& menu : window.menus) {
            ++count;
            tags.insert(menu.tag);
        }
    }
    bool duplicate_diagnostic = false;
    for (const text::FormJsonDiagnostic& diagnostic :
         project.form_diagnostics) {
        if (diagnostic.message.find("重复") != std::string::npos) {
            duplicate_diagnostic = true;
        }
    }
    remove_directory_tree(directory);
    if (count < 6 || tags.size() != count) {
        return fail("txt_form_tag_unique: TAG 不唯一 count=" +
                    std::to_string(count) + " unique=" +
                    std::to_string(tags.size()));
    }
    if (tags.find(0x16000002u) == tags.end()) {
        return fail("txt_form_tag_unique: 手写显式 TAG 0x16000002 未保留");
    }
    if (!duplicate_diagnostic) {
        return fail("txt_form_tag_unique: 重复显式 TAG 未产生诊断");
    }
    return {};
}

// ---------- W39：t2e 成员命令接收者（裸 38、不登记段 3） ----------

namespace {

constexpr const char* kW39ConsoleConfig =
    "{\n"
    "  \"程序类型\": 1,\n"
    "  \"名称\": \"w39\",\n"
    "  \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
    "  \"支持库\": [\"krnln\"],\n"
    "  \"模块\": []\n"
    "}\n";

constexpr const char* kW39WindowConfig =
    "{\n"
    "  \"程序类型\": 0,\n"
    "  \"名称\": \"w39\",\n"
    "  \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
    "  \"支持库\": [\"krnln\"],\n"
    "  \"模块\": []\n"
    "}\n";

constexpr const char* kW39FormJson =
    "{\n"
    "  \"备注\": \"\", \"鼠标指针\": \"00000000\", \"组件类型\": \"窗口\",\n"
    "  \"禁止\": false, \"属性\": {}, \"高度\": 300, \"宽度\": 400,\n"
    "  \"左边\": 100, \"名称\": \"窗口1\", \"标记\": \"\", \"顶边\": 100,\n"
    "  \"可视\": true, \"可获焦点\": false, \"类名\": \"窗口程序集_窗口1\",\n"
    "  \"菜单\": [], \"子控件\": [\n"
    "    {\n"
    "      \"备注\": \"\", \"鼠标指针\": \"00000000\", \"组件类型\": \"按钮\",\n"
    "      \"禁止\": false, \"属性\": {}, \"高度\": 30, \"宽度\": 80,\n"
    "      \"左边\": 20, \"名称\": \"按钮1\", \"标记\": \"\", \"顶边\": 20,\n"
    "      \"可视\": true, \"可获焦点\": true, \"子控件\": []\n"
    "    }\n"
    "  ]\n"
    "}\n";

// 读取 t2e 产物并查找字节序列。
Status w39_read_e(const std::string& path, std::vector<std::uint8_t>& bytes) {
    auto loaded = common::read_all(path);
    if (!loaded.ok()) {
        return fail("w39: 读取 .e 失败: " + loaded.status().to_string());
    }
    bytes = loaded.take();
    return {};
}

// 从 `ecxx ast` 的 `registry ... seg3=A/B ...` 行取 A。
Status w39_seg3_count(const std::string& e_path, std::uint32_t& count) {
    const CliResult ast = run_cli({"ast", e_path});
    if (ast.code != 0) {
        return fail("w39: ast 失败 code=" + std::to_string(ast.code) +
                    " err=" + ast.err);
    }
    const std::size_t pos = ast.out.find("seg3=");
    if (pos == std::string::npos) {
        return fail("w39: ast 输出缺少 seg3 登记计数");
    }
    std::size_t cursor = pos + 5;
    std::uint32_t value = 0;
    bool digit = false;
    while (cursor < ast.out.size() && ast.out[cursor] >= '0' &&
           ast.out[cursor] <= '9') {
        value = value * 10 + static_cast<std::uint32_t>(ast.out[cursor] - '0');
        digit = true;
        ++cursor;
    }
    if (!digit) return fail("w39: seg3 计数不是数字");
    count = value;
    return {};
}

// 在调用头 `header`（17B）之后断言接收者是裸 `38 <tag> 37`。
Status w39_expect_bare_receiver(std::span<const std::uint8_t> bytes,
                                std::span<const std::uint8_t> header,
                                std::uint32_t expect_tag) {
    const auto found = std::search(bytes.begin(), bytes.end(), header.begin(),
                                   header.end());
    if (found == bytes.end()) {
        return fail("w39: 未找到调用头");
    }
    const std::size_t start =
        static_cast<std::size_t>(found - bytes.begin()) + header.size();
    const std::size_t require = start + 6;
    if (require > bytes.size()) return fail("w39: 调用头后字节不足");
    if (bytes[start] == 0x1D) {
        return fail("w39: 接收者仍以 1D 开头（应为裸 38）");
    }
    if (bytes[start] != 0x38 || bytes[start + 5] != 0x37) {
        return fail("w39: 接收者不是 38 <tag> 37 形态");
    }
    const std::uint32_t tag =
        static_cast<std::uint32_t>(bytes[start + 1]) |
        (static_cast<std::uint32_t>(bytes[start + 2]) << 8) |
        (static_cast<std::uint32_t>(bytes[start + 3]) << 16) |
        (static_cast<std::uint32_t>(bytes[start + 4]) << 24);
    if (tag != expect_tag) {
        return fail("w39: 接收者 TAG 期望 " + w12_hex(expect_tag) + " 实际 " +
                    w12_hex(tag));
    }
    return {};
}

}  // namespace

// 表达式形态成员命令：`v = f.读属性(...)` 的接收者必须是裸 38。
Status test_w39_member_receiver_bytes() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w39 bytes: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json", kW39ConsoleConfig},
         {"代码/main.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main\n"
          "\n"
          ".子程序 _启动子程序, 整数型\n"
          ".局部变量 f, 对象\n"
          ".局部变量 v, 变体型\n"
          "    v ＝ f.读属性 (“X”, )\n"
          "    返回 (0)\n"}});
    const std::string e_path = common::path_join(directory, "out.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w39 bytes: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    std::vector<std::uint8_t> bytes;
    if (status.ok()) status = w39_read_e(e_path, bytes);
    if (status.ok()) {
        // 读属性 = krnln #593 (0x00000251)；接收者 tag 由 bind 分配。
        const std::uint8_t header[] = {0x21, 0x51, 0x02, 0x00, 0x00,
                                       0x00, 0x00, 0x00, 0x00, 0x00,
                                       0x00, 0x00, 0x00, 0x00, 0x00,
                                       0x00, 0x00};
        const auto found = std::search(bytes.begin(), bytes.end(), header,
                                       header + sizeof header);
        if (found == bytes.end()) {
            status = fail("w39 bytes: 缺少 21 读属性 调用头");
        } else {
            const std::size_t start =
                static_cast<std::size_t>(found - bytes.begin()) +
                sizeof header;
            if (start + 6 <= bytes.size()) {
                const std::uint32_t tag =
                    static_cast<std::uint32_t>(bytes[start + 1]) |
                    (static_cast<std::uint32_t>(bytes[start + 2]) << 8) |
                    (static_cast<std::uint32_t>(bytes[start + 3]) << 16) |
                    (static_cast<std::uint32_t>(bytes[start + 4]) << 24);
                status = w39_expect_bare_receiver(
                    bytes, std::span<const std::uint8_t>(header), tag);
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 语句形态成员命令：接收者不登记段 3（seg3 只应含调用起点）。
Status test_w39_member_receiver_seg3() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w39 seg3: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json", kW39ConsoleConfig},
         {"代码/main.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main\n"
          "\n"
          ".子程序 _启动子程序, 整数型\n"
          ".局部变量 f, 对象\n"
          "    f.读属性 (“X”, )\n"
          "    返回 (0)\n"}});
    const std::string e_path = common::path_join(directory, "out.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w39 seg3: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    std::uint32_t seg3 = 0;
    if (status.ok()) status = w39_seg3_count(e_path, seg3);
    if (status.ok() && seg3 != 1) {
        // 修复前接收者以 1D 写并登记 → 2；修复后只剩 Dot 调用起点。
        status = fail("w39 seg3: 期望 1 条登记，实际 " +
                      std::to_string(seg3));
    }
    remove_directory_tree(directory);
    return status;
}

// `arr[i].成员命令()`：链根裸 38，且 parse_e 不再误判 10045。
Status test_w39_bare_receiver_chain() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w39 chain: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json", kW39ConsoleConfig},
         {"代码/main.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main\n"
          "\n"
          ".子程序 _启动子程序, 整数型\n"
          ".局部变量 arr, 按钮, , \"0\"\n"
          ".局部变量 h, 整数型\n"
          "    重定义数组 (arr, 假, 2)\n"
          "    h ＝ arr [1].取窗口句柄 ()\n"
          "    返回 (0)\n"}});
    const std::string e_path = common::path_join(directory, "out.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w39 chain: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    std::vector<std::uint8_t> bytes;
    if (status.ok()) status = w39_read_e(e_path, bytes);
    if (status.ok()) {
        const std::uint8_t header[] = {0x21, 0xD7, 0x00, 0x00, 0x00,
                                       0x00, 0x00, 0x00, 0x00, 0x00,
                                       0x00, 0x00, 0x00, 0x00, 0x00,
                                       0x00, 0x00};
        const auto found = std::search(bytes.begin(), bytes.end(), header,
                                       header + sizeof header);
        if (found == bytes.end()) {
            status = fail("w39 chain: 缺少 21 取窗口句柄 调用头");
        } else {
            const std::size_t start =
                static_cast<std::size_t>(found - bytes.begin()) +
                sizeof header;
            if (start + 12 > bytes.size() || bytes[start] == 0x1D ||
                bytes[start] != 0x38) {
                status = fail("w39 chain: 链根不是裸 38");
            } else {
                // `38 <tag> 3A 3B <u32> 37`
                bool tail = false;
                for (std::size_t i = start + 5; i + 1 < start + 12; ++i) {
                    if (bytes[i] == 0x3A && bytes[i + 1] == 0x3B) {
                        tail = bytes[start + 11] == 0x37;
                        break;
                    }
                }
                if (!tail) status = fail("w39 chain: 3A 3B/37 链形态不符");
            }
        }
    }
    if (status.ok()) {
        const CliResult check = run_cli({"check", e_path});
        if (check.code != 0 || check.out.find("errors=0") == std::string::npos) {
            status = fail("w39 chain: check 失败 code=" +
                          std::to_string(check.code) + " out=" + check.out +
                          " err=" + check.err);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 控件成员命令与 `窗口1.按钮1` 扁平化：不再退化为 TEXT，接收者为控件 TAG。
Status test_w39_control_member_binding() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w39 ctrl: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json", kW39WindowConfig},
         {"窗口/窗口1.form.json", kW39FormJson},
         {"代码/main.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main\n"
          "\n"
          ".子程序 _启动子程序, 整数型\n"
          "    载入 (窗口1, , 真)\n"
          "    返回 (0)\n"},
         {"代码/窗口程序集_窗口1.form.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 窗口程序集_窗口1\n"
          "\n"
          ".子程序 _窗口1_创建完毕\n"
          ".局部变量 h, 整数型\n"
          "    h ＝ 按钮1.取窗口句柄 ()\n"
          "    窗口1.按钮1.标题 ＝ “BB”\n"
          "    按钮1.标题 ＝ “B”\n"
          "    窗口1.销毁 ()\n"
          "    返回 ()\n"}});
    const std::string e_path = common::path_join(directory, "out.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w39 ctrl: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        } else if (t2e.err.find("文本代码行保留") != std::string::npos) {
            status = fail("w39 ctrl: 控件成员命令/属性仍退化为 TEXT: " +
                          t2e.err);
        }
    }
    std::vector<std::uint8_t> bytes;
    if (status.ok()) status = w39_read_e(e_path, bytes);
    std::uint32_t control_tag = 0;
    const std::uint8_t header[] = {0x21, 0xD7, 0x00, 0x00, 0x00,
                                   0x00, 0x00, 0x00, 0x00, 0x00,
                                   0x00, 0x00, 0x00, 0x00, 0x00,
                                   0x00, 0x00};
    if (status.ok()) {
        const auto found = std::search(
            bytes.begin(), bytes.end(), header, header + sizeof header);
        if (found == bytes.end()) {
            status = fail("w39 ctrl: 未找到成员命令调用头");
        } else {
            const std::size_t start =
                static_cast<std::size_t>(found - bytes.begin()) +
                sizeof header;
            if (start + 5 > bytes.size() || bytes[start] != 0x38) {
                status = fail("w39 ctrl: 接收者不是裸 38");
            } else {
                control_tag =
                    static_cast<std::uint32_t>(bytes[start + 1]) |
                    (static_cast<std::uint32_t>(bytes[start + 2]) << 8) |
                    (static_cast<std::uint32_t>(bytes[start + 3]) << 16) |
                    (static_cast<std::uint32_t>(bytes[start + 4]) << 24);
            }
        }
    }
    if (status.ok()) status = w39_expect_bare_receiver(
        bytes, std::span<const std::uint8_t>(header), control_tag);
    if (status.ok()) {
        // 两条控件属性写（窗口限定与直接控件）必须生成相同序列。
        const std::uint8_t property[] = {
            0x1D, 0x38, static_cast<std::uint8_t>(control_tag & 0xFF),
            static_cast<std::uint8_t>((control_tag >> 8) & 0xFF),
            static_cast<std::uint8_t>((control_tag >> 16) & 0xFF),
            static_cast<std::uint8_t>((control_tag >> 24) & 0xFF), 0x39};
        std::size_t count = 0;
        for (auto it = bytes.begin();
             (it = std::search(it, bytes.end(), property,
                               property + sizeof property)) != bytes.end();
             ++it) {
            ++count;
        }
        if (count < 2) {
            status = fail("w39 ctrl: 控件属性写序列不足 2 条");
        }
    }
    if (status.ok()) {
        const CliResult check = run_cli({"check", e_path});
        if (check.code != 0 || check.out.find("errors=0") == std::string::npos) {
            status = fail("w39 ctrl: check 失败 code=" +
                          std::to_string(check.code) + " out=" + check.out);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// C10-2：`窗口1.[成员:<0x16 控件TAG>]` 必须还原 IDE 的
// `Member(窗口对象TAG, 控件TAG, 窗口对象类型码)` 编码（e2t 对无名控件只写
// TAG），而不是退化为文本行或按属性号解释。
Status test_c10_2_window_control_by_tag() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("c10_2 ctl: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    // 窗口对象 0x52000010 / 自身 0x06000011 / 程序集 0x19000012 /
    // 按钮1 控件 0x16000123。
    const char* form =
        "{\n"
        "  \"备注\": \"\", \"鼠标指针\": \"00000000\", \"组件类型\": \"窗口\",\n"
        "  \"禁止\": false, \"属性\": {}, \"高度\": 300, \"宽度\": 400,\n"
        "  \"左边\": 100, \"名称\": \"窗口1\", \"标记\": \"\", \"顶边\": 100,\n"
        "  \"可视\": true, \"可获焦点\": false, \"类名\": \"窗口程序集_窗口1\",\n"
        "  \"原始标识\": {\"对象TAG\": \"0x52000010\", \"自身TAG\": \"0x06000011\","
        " \"程序集TAG\": \"0x19000012\"},\n"
        "  \"菜单\": [], \"子控件\": [\n"
        "    {\n"
        "      \"备注\": \"\", \"鼠标指针\": \"00000000\", \"组件类型\": \"按钮\",\n"
        "      \"禁止\": false, \"属性\": {}, \"高度\": 30, \"宽度\": 80,\n"
        "      \"左边\": 20, \"名称\": \"按钮1\", \"标记\": \"\", \"顶边\": 20,\n"
        "      \"可视\": true, \"可获焦点\": true, \"子控件\": [],\n"
        "      \"原始标识\": {\"TAG\": \"0x16000123\", \"父TAG\": \"0x06000011\"}\n"
        "    }\n"
        "  ]\n"
        "}\n";
    Status status = w13b_write_project(
        project,
        {{"配置.config.json", kW39WindowConfig},
         {"窗口/窗口1.form.json", form},
         {"代码/main.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main\n"
          "\n"
          ".子程序 _启动子程序, 整数型\n"
          "    载入 (窗口1, , 真)\n"
          "    返回 (0)\n"},
         {"代码/窗口程序集_窗口1.form.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 窗口程序集_窗口1\n"
          "\n"
          ".子程序 _窗口1_创建完毕\n"
          "    窗口1.[成员:16000123].标题 ＝ “B”\n"
          "    返回 ()\n"}});
    const std::string e_path = common::path_join(directory, "out.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("c10_2 ctl: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        } else if (t2e.err.find("未解析语句") != std::string::npos ||
                   t2e.err.find("没有属性") != std::string::npos) {
            status = fail("c10_2 ctl: 显式控件 TAG 未绑定: " + t2e.err);
        }
    }
    std::vector<std::uint8_t> bytes;
    if (status.ok()) status = w39_read_e(e_path, bytes);
    if (status.ok()) {
        // `1D 38 <0x52000010> 39 <0x16000123> <0x52000010> 39 …`
        const std::uint8_t expected[] = {
            0x1D, 0x38, 0x10, 0x00, 0x00, 0x52, 0x39,
            0x23, 0x01, 0x00, 0x16, 0x10, 0x00, 0x00, 0x52, 0x39};
        if (std::search(bytes.begin(), bytes.end(), expected,
                        expected + sizeof expected) == bytes.end()) {
            status = fail("c10_2 ctl: 缺少窗口对象/控件 TAG 成员编码");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// C10-2：`#类型<code>:<raw_element>`（e2t 新格式）必须还原 0x23 字面量
// （库 5/类型 1/元素 5 → `23 02 00 06 00 06 00 00 00`）。旧格式
// `#类型1:0` 仍接受（缺库号/元素低位，按近似还原）。
Status test_c10_2_type_enum_roundtrip() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("c10_2 typeenum: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json",
          "{\"程序类型\":1,\"名称\":\"te\",\"支持库\":[\"krnln\"]}\n"},
         {"代码/main.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main\n"
          "\n"
          ".子程序 _启动子程序, 整数型\n"
          ".局部变量 x, 整数型\n"
          "    x ＝ #类型00060002:6\n"
          "    返回 (0)\n"}});
    const std::string e_path = common::path_join(directory, "out.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("c10_2 typeenum: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        } else if (t2e.err.find("未解析语句") != std::string::npos) {
            status = fail("c10_2 typeenum: 类型枚举退化为文本: " + t2e.err);
        }
    }
    std::vector<std::uint8_t> bytes;
    if (status.ok()) status = w39_read_e(e_path, bytes);
    if (status.ok()) {
        const std::uint8_t expected[] = {0x23, 0x02, 0x00, 0x06,
                                         0x00, 0x06, 0x00, 0x00, 0x00};
        if (std::search(bytes.begin(), bytes.end(), expected,
                        expected + sizeof expected) == bytes.end()) {
            status = fail("c10_2 typeenum: 0x23 字面量字节不符");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// e2t 0x23 可读名闭环：t2e 接受 `#表格常量.文本型` → 0x23 字节；再
// e2t 必须渲染回可读名（库元数据可用时），与 `#类型00060002:6` 等价。
Status test_emit_typeenum_t2e_e2t_roundtrip() {
    if (!libmeta::load_library("eGrid").ok()) return {};  // 本机缺库跳过
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("typeenum roundtrip: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json",
          "{\"程序类型\":1,\"名称\":\"ten\",\"支持库\":[\"krnln\",\"eDB\","
          "\"iext\",\"eAPI\",\"spec\",\"eGrid\"]}\n"},
         {"代码/main.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".支持库 eGrid\n"
          ".程序集 main\n"
          "\n"
          ".子程序 _启动子程序, 整数型\n"
          ".局部变量 x, 整数型\n"
          "    x ＝ #表格常量.文本型\n"
          "    返回 (0)\n"}});
    const std::string e_path = common::path_join(directory, "out.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("typeenum roundtrip: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    std::vector<std::uint8_t> bytes;
    if (status.ok()) status = w39_read_e(e_path, bytes);
    if (status.ok()) {
        const std::uint8_t expected[] = {0x23, 0x02, 0x00, 0x06, 0x00,
                                         0x06, 0x00, 0x00, 0x00};
        if (std::search(bytes.begin(), bytes.end(), expected,
                        expected + sizeof expected) == bytes.end()) {
            status = fail("typeenum roundtrip: 0x23 字面量字节不符");
        }
    }
    if (status.ok()) {
        const std::string text_dir = common::path_join(directory, "back");
        const CliResult e2t = run_cli({"e2t", e_path, text_dir});
        if (e2t.code != 0) {
            status = fail("typeenum roundtrip: e2t code=" +
                          std::to_string(e2t.code) + " err=" + e2t.err);
        } else {
            auto code_bytes = common::read_all(
                common::path_join(text_dir, common::path_join(
                                                "代码", "main.static.e.txt")));
            if (!code_bytes.ok()) {
                status = fail("typeenum roundtrip: 读取 e2t 代码失败");
            } else {
                const std::vector<std::uint8_t>& raw = code_bytes.value();
                const std::size_t offset =
                    raw.size() >= 3 && raw[0] == 0xEF && raw[1] == 0xBB &&
                            raw[2] == 0xBF
                        ? 3
                        : 0;
                const std::string code(
                    reinterpret_cast<const char*>(raw.data() + offset),
                    raw.size() - offset);
                if (code.find("#表格常量.文本型") == std::string::npos) {
                    status = fail(
                        "typeenum roundtrip: e2t 未输出可读名\n"
                        "--- 实际文本 ---\n" + code);
                }
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// C10-2：`[空块:TAG:FLAGS]` 还原 IDE “缩略程序块”
// （6A lib=0xFFFF flags=8 + 备注）。
Status test_c10_2_collapsed_block_marker() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("c10_2 空块: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json",
          "{\"程序类型\":1,\"名称\":\"blk\",\"支持库\":[\"krnln\"]}\n"},
         {"代码/main.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main\n"
          "\n"
          ".子程序 _启动子程序, 整数型\n"
          "    [空块:0000088F:08] ' *** 缩略程序块 ***\n"
          "    返回 (0)\n"}});
    const std::string e_path = common::path_join(directory, "out.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("c10_2 空块: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        } else if (t2e.err.find("无法识别") != std::string::npos ||
                   t2e.err.find("未解析语句") != std::string::npos) {
            status = fail("c10_2 空块: 标记未解析: " + t2e.err);
        }
    }
    std::vector<std::uint8_t> bytes;
    if (status.ok()) status = w39_read_e(e_path, bytes);
    if (status.ok()) {
        // 6A + tag 0x88F + lib FFFF + flags 0008 + 4B 零域
        const std::uint8_t expected[] = {0x6A, 0x8F, 0x08, 0x00, 0x00,
                                         0xFF, 0xFF, 0x08, 0x00};
        if (std::search(bytes.begin(), bytes.end(), expected,
                        expected + sizeof expected) == bytes.end()) {
            status = fail("c10_2 空块: 6A 头字节不符");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 控件引用 TAG 必须随 assign_window_tags 重编号：方法体里的接收者 TAG
// 与资源段控件 TAG 一致（否则 ECL 名称连接静默失败、不写 .ec）。
Status test_w39_ctrl_ref_tag_remap() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w39 remap: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json", kW39WindowConfig},
         {"窗口/窗口1.form.json", kW39FormJson},
         {"代码/main.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main\n"
          "\n"
          ".子程序 _启动子程序, 整数型\n"
          "    返回 (0)\n"},
         {"代码/窗口程序集_窗口1.form.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 窗口程序集_窗口1\n"
          "\n"
          ".子程序 _窗口1_创建完毕\n"
          "    按钮1.标题 ＝ “B”\n"}});
    const std::string e_path = common::path_join(directory, "out.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w39 remap: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    // 从 windows --verbose 取控件 TAG。
    std::uint32_t control_tag = 0;
    if (status.ok()) {
        const CliResult windows = run_cli({"windows", "--verbose", e_path});
        const std::size_t at = windows.out.find("control\t");
        if (windows.code != 0 || at == std::string::npos) {
            status = fail("w39 remap: windows --verbose 失败: " + windows.out);
        } else {
            const std::string line = windows.out.substr(at,
                windows.out.find('\n', at) - at);
            std::size_t field = 0;
            std::size_t begin = 0;
            while (field < 3) {
                begin = line.find('\t', begin);
                if (begin == std::string::npos) break;
                ++begin;
                ++field;
            }
            if (begin != std::string::npos) {
                control_tag = static_cast<std::uint32_t>(
                    std::stoul(line.substr(begin, line.find('\t', begin) -
                                                      begin), nullptr, 16));
            }
        }
        if (status.ok() && (control_tag >> 24) != 0x16u) {
            status = fail("w39 remap: 控件 TAG 空间不是 0x16");
        }
    }
    if (status.ok()) {
        const CliResult ast = run_cli({"ast", e_path, "--format=tree"});
        std::ostringstream tag;
        tag << std::hex << std::uppercase << (control_tag & 0xFFFFFFu);
        if (ast.code != 0 ||
            ast.out.find("Variable(按钮1,tag=0x16" +
                         std::string(6 - tag.str().size(), '0') + tag.str() +
                         ")") == std::string::npos) {
            status = fail("w39 remap: 方法接收者 TAG 与控件 TAG 不一致");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// `a.b(…).c(…)`：内层接收者调用按 ECL 形态编码为
// `38 FE FF 00 05 3A 21`（隐式 self 链基），不是裸嵌套 21。
Status test_w39_nested_call_receiver_chain() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w39 chain: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json", kW39WindowConfig},
         {"窗口/窗口1.form.json", kW39FormJson},
         {"代码/main.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main\n"
          "\n"
          ".子程序 _启动子程序, 整数型\n"
          "    返回 (0)\n"},
         {"代码/窗口程序集_窗口1.form.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 窗口程序集_窗口1\n"
          "\n"
          ".子程序 _窗口1_创建完毕\n"
          ".局部变量 rang, 对象\n"
          ".局部变量 dom, 对象\n"
          "    rang ＝ dom.读对象型属性 (“body”, ).对象型方法 "
          "(“createControlRange”, )\n"}});
    const std::string e_path = common::path_join(directory, "out.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w39 chain: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    std::vector<std::uint8_t> bytes;
    if (status.ok()) status = w39_read_e(e_path, bytes);
    if (status.ok()) {
        const std::uint8_t chain[] = {0x38, 0xFE, 0xFF, 0x00, 0x05,
                                      0x3A, 0x21};
        if (std::search(bytes.begin(), bytes.end(), chain,
                        chain + sizeof chain) == bytes.end()) {
            status = fail("w39 chain: 缺少隐式 self 链基 38 FEFF0005 3A 21");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 显式 TAG 接收者与“调用作赋值左值”：
//   `[TAG:16010001].标题 = “X”` 与 `Asm_加 (1, 2) = 3`
// t2e 必须写数值 TAG（不能把 ASCII “TAG:…” 写进 seg5），且 parse_e
// 回读通过 AST 校验（无 RawStmt/非法块）。
Status test_t2e_explicit_tag_and_call_lhs() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("t2e tag: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json", kW39WindowConfig},
         {"窗口/窗口1.form.json", kW39FormJson},
         {"代码/main.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main\n"
          "\n"
          ".子程序 _启动子程序, 整数型\n"
          "    返回 (0)\n"
          "\n"
          ".子程序 Asm_加, 整数型\n"
          ".参数 a, 整数型\n"
          ".参数 b, 整数型\n"
          "    返回 (a ＋ b)\n"},
         {"代码/窗口程序集_窗口1.form.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 窗口程序集_窗口1\n"
          "\n"
          ".子程序 _窗口1_创建完毕\n"
          "    [TAG:16010001].取窗口句柄 ()\n"
          "    Asm_加 (1, 2) ＝ 3\n"}});
    const std::string e_path = common::path_join(directory, "out.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("t2e tag: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    std::vector<std::uint8_t> bytes;
    if (status.ok()) status = w39_read_e(e_path, bytes);
    if (status.ok()) {
        const std::uint8_t ascii[] = {'T', 'A', 'G', ':'};
        if (std::search(bytes.begin(), bytes.end(), ascii,
                        ascii + sizeof ascii) != bytes.end()) {
            status = fail("t2e tag: seg5 出现 ASCII “TAG:”，显式 TAG 未数值化");
        }
    }
    if (status.ok()) {
        const CliResult ast = run_cli({"ast", e_path});
        if (ast.code != 0) {
            status = fail("t2e tag: parse_e 回读校验失败: " + ast.err);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// t2e → ECL 编译 → 运行：窗口成员命令必须可执行、写 marker、exit 0。
Status test_w39_t2e_ecl_run() {
    const std::string ecl = w27d2_ecl_path();
    const std::string epath = w27d2_epath();
    if (ecl.empty() || !common::path_exists(ecl) ||
        epath.empty() || !common::path_exists(epath)) {
        return {};  // 缺 ECL 时跳过。
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w39 ecl: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    const std::string marker = common::path_join(directory, "marker.txt");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json", kW39WindowConfig},
         {"窗口/窗口1.form.json", kW39FormJson},
         {"代码/main.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main\n"
          "\n"
          ".子程序 _启动子程序, 整数型\n"
          "    载入 (窗口1, , 真)\n"
          "    返回 (0)\n"},
         {"代码/窗口程序集_窗口1.form.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 窗口程序集_窗口1\n"
          "\n"
          ".子程序 _窗口1_创建完毕\n"
          ".局部变量 h, 整数型\n"
          "    h ＝ 窗口1.取窗口句柄 ()\n"
          "    写到文件 (\"" +
              marker +
              "\", 到字节集 (到文本 (h)))\n"
              "    窗口1.销毁 ()\n"
              "    返回 ()\n"}});
    const std::string e_path = common::path_join(directory, "out.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w39 ecl: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    const std::string exe_path = common::path_join(directory, "out.exe");
    if (status.ok()) {
        int compile_code = 0;
        status = w13b_run_process(
            ecl, {"make", w13b_absolute(e_path), w13b_absolute(exe_path),
                  "-epath", epath, "-nologo", "-utf8", "-s"},
            compile_code);
        if (status.ok() && !common::path_exists(exe_path)) {
            status = fail("w39 ecl: ECL 未生成 exe，退出码 " +
                          std::to_string(compile_code));
        }
    }
    if (status.ok()) {
        int run_code = 1;
        status = run_executable_checked(exe_path, run_code);
        if (status.ok() && run_code != 0) {
            status = fail("w39 ecl: 运行退出码 " + std::to_string(run_code));
        }
    }
    if (status.ok()) {
        auto written = common::read_all(marker);
        if (!written.ok()) {
            status = fail("w39 ecl: marker 未写入");
        } else {
            const std::string_view text(
                reinterpret_cast<const char*>(written.value().data()),
                written.value().size());
            // 窗口句柄是 32 位有符号整数；ECL 的 `取窗口句柄` 按有符号
            // 32 位输出，落在高半区时带负号（如 -1497628566）。允许可选的
            // 前导 '-'，其余必须全为数字，且去掉符号后至少 4 位。
            std::string_view digits = text;
            if (!digits.empty() && digits.front() == '-') {
                digits.remove_prefix(1);
            }
            if (digits.size() < 4 ||
                digits.find_first_not_of("0123456789") != std::string_view::npos) {
                status = fail("w39 ecl: marker 内容非数字: " +
                              std::string(text));
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- 配置 `模块` 规格：字符串/对象与“继续公开”往返 ----------
Status test_w13b_module_specs() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) {
        return fail("w13b module_specs: 无法创建临时目录");
    }
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"模块\":["
         "\"plain.ec\","
         "{\"路径\":\"obj.ec\",\"继续公开\":true},"
         "{\"名称\":\"byname.ec\",\"继续公开\":\"1\"},"
         "{\"路径\":\"num.ec\",\"继续公开\":1},"
         "{\"路径\":\"named.ec\",\"名称\":\"display\",\"继续公开\":false},"
         "{\"路径\":\"unknown.ec\",\"未知\":123}"
         "]}\n"},
    };
    if (auto status = w13b_write_project(directory, files); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    remove_directory_tree(directory);
    if (!parsed.ok()) {
        return fail("w13b module_specs: " + parsed.status().to_string());
    }
    const std::vector<text::ModuleSpec>& modules = parsed.value().meta.modules;
    if (modules.size() != 6) {
        return fail("w13b module_specs: modules=" +
                    std::to_string(modules.size()));
    }
    if (modules[0].path != "plain.ec" || modules[0].continue_public ||
        !modules[0].name.empty()) {
        return fail("w13b module_specs: 字符串项不符");
    }
    if (modules[1].path != "obj.ec" || !modules[1].continue_public) {
        return fail("w13b module_specs: 对象 true 未记录");
    }
    if (modules[2].name != "byname.ec" || modules[2].import_path() !=
            "byname.ec" || !modules[2].continue_public) {
        return fail("w13b module_specs: 名称/字符串 true 未记录");
    }
    if (modules[3].path != "num.ec" || !modules[3].continue_public) {
        return fail("w13b module_specs: 数字 1 未记录");
    }
    if (modules[4].path != "named.ec" || modules[4].name != "display" ||
        modules[4].continue_public) {
        return fail("w13b module_specs: 路径+名称不符");
    }
    if (modules[5].path != "unknown.ec" || modules[5].continue_public) {
        return fail("w13b module_specs: 未知键处理不符");
    }
    return {};
}

Status test_w13b_module_emit() {
    ast::Program program;
    model::ProgramSegment program_model;
    model::ResourceSegment resource_model;
    text::EmitTxtOptions options;
    text::ModuleSpec plain;
    plain.path = "plain.ec";
    text::ModuleSpec vip;
    vip.path = "vip.ec";
    vip.continue_public = true;
    text::ModuleSpec named;
    named.name = "byname.ec";
    options.meta.modules = {plain, vip, named};

    auto generated =
        text::emit_txt(program, program_model, resource_model, options);
    if (!generated.ok()) {
        return fail("w13b module_emit: " + generated.status().to_string());
    }
    const text::TextFile* config = w13_find_file(
        generated.value(), "配置.config.json");
    if (config == nullptr) return fail("w13b module_emit: 缺少配置");
    const std::string config_text(w13_file_text(*config));
    auto parsed = common::json::parse(config_text);
    if (!parsed.ok()) {
        return fail("w13b module_emit: 输出配置不可解析: " +
                    parsed.status().to_string());
    }
    const common::json::Value* modules = parsed.value().find("模块");
    if (modules == nullptr || !modules->is_array() ||
        modules->items().size() != 3) {
        return fail("w13b module_emit: 模块数组不符");
    }
    // 默认模块仍是字符串，既有输出/golden 不变。
    if (!modules->items()[0].is_string() ||
        modules->items()[0].as_string() != "plain.ec") {
        return fail("w13b module_emit: 默认模块不是字符串");
    }
    const common::json::Value& vip_value = modules->items()[1];
    if (!vip_value.is_object()) {
        return fail("w13b module_emit: 继续公开模块不是对象");
    }
    const common::json::Value* vip_path = vip_value.find("路径");
    const common::json::Value* vip_flag = vip_value.find("继续公开");
    if (vip_path == nullptr || !vip_path->is_string() ||
        vip_path->as_string() != "vip.ec" || vip_flag == nullptr ||
        !vip_flag->is_bool() || !vip_flag->as_bool()) {
        return fail("w13b module_emit: 继续公开对象不符");
    }
    // 只有名称的模块：写对象但无 继续公开（false 不输出）。
    const common::json::Value& named_value = modules->items()[2];
    if (!named_value.is_object() || named_value.find("路径") != nullptr ||
        named_value.find("继续公开") != nullptr) {
        return fail("w13b module_emit: 名称对象不符");
    }
    const common::json::Value* named_name = named_value.find("名称");
    if (named_name == nullptr || !named_name->is_string() ||
        named_name->as_string() != "byname.ec") {
        return fail("w13b module_emit: 名称未保留");
    }

    // 往返：e2t 输出配置 → parse_txt 必须保留 继续公开/名称。
    const std::string directory = w13b_make_directory();
    if (directory.empty()) {
        return fail("w13b module_emit: 无法创建临时目录");
    }
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", config_text},
    };
    if (auto status = w13b_write_project(directory, files); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    text::ParseTxtOptions parse_options;
    auto roundtrip = text::parse_txt(directory, parse_options);
    remove_directory_tree(directory);
    if (!roundtrip.ok()) {
        return fail("w13b module_emit roundtrip: " +
                    roundtrip.status().to_string());
    }
    const std::vector<text::ModuleSpec>& specs =
        roundtrip.value().meta.modules;
    if (specs.size() != 3 || specs[0].path != "plain.ec" ||
        specs[0].continue_public || specs[1].path != "vip.ec" ||
        !specs[1].continue_public || specs[2].name != "byname.ec" ||
        specs[2].continue_public) {
        return fail("w13b module_emit roundtrip: 规格不匹配");
    }
    return {};
}

// ---------- 0x0C 模块记录：多记录 / flags（`继续公开`）----------

struct W13bModuleBytes {
    std::string name;
    std::string path;
    std::uint32_t flags = 0;
};

void w13b_append_u32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        out.push_back(static_cast<std::uint8_t>((value >> shift) & 0xFFu));
    }
}

// 合成 0x0C 段：[u32 count] + 每模块 20B 头（marker/ec_size/FILETIME/flags）
// + 名/路径长度串 + 空 TAG/计数表。
std::vector<std::uint8_t> w13b_module_segment(
    const std::vector<W13bModuleBytes>& modules) {
    std::vector<std::uint8_t> out;
    w13b_append_u32(out, static_cast<std::uint32_t>(modules.size()));
    const auto append_str = [&out](const std::string& text) {
        w13b_append_u32(out, static_cast<std::uint32_t>(text.size()));
        out.insert(out.end(), text.begin(), text.end());
    };
    for (const W13bModuleBytes& module : modules) {
        w13b_append_u32(out, 2);     // marker
        w13b_append_u32(out, 1024);  // ec_size
        w13b_append_u32(out, 0);     // FILETIME low
        w13b_append_u32(out, 0);     // FILETIME high
        w13b_append_u32(out, module.flags);
        append_str(module.name);
        append_str(module.path);
        w13b_append_u32(out, 0);  // TAG 表字节数
        w13b_append_u32(out, 0);  // 计数表字节数
    }
    return out;
}

// P0 回归：每条记录都有 20B 头，必须解析出全部 17 条而不是 1 条。
Status test_w13b_module_records_17() {
    std::vector<W13bModuleBytes> modules;
    modules.reserve(17);
    for (int i = 0; i < 17; ++i) {
        W13bModuleBytes module;
        module.name = "mod" + std::to_string(i);
        module.path = "$mod" + std::to_string(i) + ".ec";
        modules.push_back(std::move(module));
    }
    modules[1].flags = 1;  // 接单系统-常量-枚举 形态：只有 #1 继续公开
    const text::ModuleTable table =
        text::parse_module_records(w13b_module_segment(modules));
    if (table.modules.size() != 17) {
        return fail("module_records_17: modules=" +
                    std::to_string(table.modules.size()));
    }
    if (!table.has_records) return fail("module_records_17: 缺少 has_records");
    if (table.modules[0].name != "mod0" ||
        table.modules[0].path != "$mod0.ec" || table.modules[0].flags != 0) {
        return fail("module_records_17: 第 0 条不符");
    }
    if (table.modules[1].name != "mod1" ||
        table.modules[1].path != "$mod1.ec" || table.modules[1].flags != 1) {
        return fail("module_records_17: 第 1 条 flags 不符");
    }
    if (table.modules[16].name != "mod16" ||
        table.modules[16].path != "$mod16.ec") {
        return fail("module_records_17: 第 16 条不符");
    }
    // 非 bit0 的保留位必须原样保留（不解释、不丢）。
    modules[0].flags = 0x10;
    const text::ModuleTable raw =
        text::parse_module_records(w13b_module_segment(modules));
    if (raw.modules.empty() || raw.modules[0].flags != 0x10) {
        return fail("module_records_17: flags 其他位未保留");
    }
    return {};
}

// P1 回归：t2e 写出的 0x0C 记录 flags 来自导入顺序，模型/元数据读取一致。
Status test_w13b_module_flags_write() {
    ast::Program program;
    writer::ContainerWriteRequest request;
    request.program = &program;
    writer::FromTxtModule keep;
    keep.name = "keep";
    keep.path = "$keep.ec";
    keep.flags = 1;
    keep.spaces = {{0x18300001u, 3}};
    writer::FromTxtModule plain;
    plain.name = "plain";
    plain.path = "$plain.ec";
    plain.flags = 0;
    request.modules = {keep, plain};
    auto written = writer::write_container(request);
    if (!written.ok()) {
        return fail("module_flags_write: " + written.status().to_string());
    }
    container::Container container;
    if (auto status = container.parse_buffer(written.value()); !status.ok()) {
        return fail("module_flags_write: " + status.to_string());
    }
    const auto data = text::find_segment_data(container, 0x0C007319u);
    if (data.empty()) return fail("module_flags_write: 缺少 0x0C 段");
    const text::ModuleTable table = text::parse_module_records(data);
    if (table.modules.size() != 2) {
        return fail("module_flags_write: modules=" +
                    std::to_string(table.modules.size()));
    }
    if (table.modules[0].flags != 1 || table.modules[0].path != "$keep.ec") {
        return fail("module_flags_write: flags=1 未写出");
    }
    if (table.modules[1].flags != 0) {
        return fail("module_flags_write: flags=0 未保持");
    }
    const model::ModuleInfo info = model::parse_module_info(container);
    if (info.modules.modules.size() != 2 ||
        info.modules.modules[0].flags != 1 ||
        info.modules.modules[1].flags != 0) {
        return fail("module_flags_write: 模型层 flags 不符");
    }
    const text::ProjectMeta meta = text::read_project_meta(container);
    if (meta.modules.size() != 2 || !meta.modules[0].continue_public ||
        meta.modules[1].continue_public ||
        meta.modules[0].path != "$keep.ec") {
        return fail("module_flags_write: 工程元数据 continue_public 不符");
    }
    return {};
}

// e2t → txt → t2e 的配置往返：0x0C flags bit0 保持为 `继续公开`。
Status test_w13b_module_flags_roundtrip() {
    ast::Program program;
    writer::ContainerWriteRequest request;
    request.program = &program;
    writer::FromTxtModule keep;
    keep.name = "keep";
    keep.path = "$keep.ec";
    keep.flags = 1;
    writer::FromTxtModule plain;
    plain.name = "plain";
    plain.path = "$plain.ec";
    request.modules = {keep, plain};
    auto written = writer::write_container(request);
    if (!written.ok()) {
        return fail("module_flags_roundtrip: " + written.status().to_string());
    }
    container::Container container;
    if (auto status = container.parse_buffer(written.value()); !status.ok()) {
        return fail("module_flags_roundtrip: " + status.to_string());
    }
    model::ProgramSegment program_model;
    model::ResourceSegment resource_model;
    text::EmitTxtOptions options;
    options.meta = text::read_project_meta(container);
    auto generated =
        text::emit_txt(program, program_model, resource_model, options);
    if (!generated.ok()) {
        return fail("module_flags_roundtrip: " +
                    generated.status().to_string());
    }
    const text::TextFile* config =
        w13_find_file(generated.value(), "配置.config.json");
    if (config == nullptr) {
        return fail("module_flags_roundtrip: 缺少配置");
    }
    const std::string config_text(w13_file_text(*config));
    auto parsed = common::json::parse(config_text);
    if (!parsed.ok()) {
        return fail("module_flags_roundtrip: 配置不可解析");
    }
    const common::json::Value* modules = parsed.value().find("模块");
    if (modules == nullptr || !modules->is_array() ||
        modules->items().size() != 2) {
        return fail("module_flags_roundtrip: 模块数组不符");
    }
    const common::json::Value& keep_value = modules->items()[0];
    const common::json::Value* keep_flag = keep_value.find("继续公开");
    if (!keep_value.is_object() || keep_flag == nullptr ||
        !keep_flag->is_bool() || !keep_flag->as_bool()) {
        return fail("module_flags_roundtrip: 继续公开未输出");
    }
    // 默认模块仍输出字符串形态，既有 golden 不变。
    if (!modules->items()[1].is_string() ||
        modules->items()[1].as_string() != "$plain.ec") {
        return fail("module_flags_roundtrip: 默认模块不是字符串");
    }

    const std::string directory = w13b_make_directory();
    if (directory.empty()) {
        return fail("module_flags_roundtrip: 无法创建临时目录");
    }
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", config_text},
    };
    if (auto status = w13b_write_project(directory, files); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    text::ParseTxtOptions parse_options;
    auto roundtrip = text::parse_txt(directory, parse_options);
    remove_directory_tree(directory);
    if (!roundtrip.ok()) {
        return fail("module_flags_roundtrip: " + roundtrip.status().to_string());
    }
    const std::vector<text::ModuleSpec>& specs =
        roundtrip.value().meta.modules;
    if (specs.size() != 2 || specs[0].path != "$keep.ec" ||
        !specs[0].continue_public || specs[1].path != "$plain.ec" ||
        specs[1].continue_public) {
        return fail("module_flags_roundtrip: 规格不匹配");
    }
    return {};
}

// 无 `继续公开` 的模块输出必须保持字符串，且 flags 缺省为 0。
Status test_w13b_module_default_string() {
    ast::Program program;
    model::ProgramSegment program_model;
    model::ResourceSegment resource_model;
    text::EmitTxtOptions options;
    text::ModuleSpec first;
    first.path = "first.ec";
    text::ModuleSpec second;
    second.path = "second.ec";
    options.meta.modules = {first, second};
    auto generated =
        text::emit_txt(program, program_model, resource_model, options);
    if (!generated.ok()) {
        return fail("module_default_string: " + generated.status().to_string());
    }
    const text::TextFile* config =
        w13_find_file(generated.value(), "配置.config.json");
    if (config == nullptr) {
        return fail("module_default_string: 缺少配置");
    }
    auto parsed = common::json::parse(std::string(w13_file_text(*config)));
    if (!parsed.ok()) return fail("module_default_string: 配置不可解析");
    const common::json::Value* modules = parsed.value().find("模块");
    if (modules == nullptr || !modules->is_array() ||
        modules->items().size() != 2) {
        return fail("module_default_string: 模块数组不符");
    }
    if (!modules->items()[0].is_string() ||
        modules->items()[0].as_string() != "first.ec" ||
        !modules->items()[1].is_string() ||
        modules->items()[1].as_string() != "second.ec") {
        return fail("module_default_string: 默认输出不是字符串");
    }
    return {};
}

// ---------- C9-6f / C10-2：补声明参数规则与跨 arena 追加安全 ----------
// 回归：pad_declared_arguments 曾在 make_literal_empty()（追加 arena.exprs）
// 之后继续写旧的 ast::Expr*，大工程触发 use-after-free / 堆损坏。
// 该 fixture 故意让补空实参数量超过 arena.reserve，确保 expr 向量重分配。
// C10-2 规则修正（IDE 实测）：只有库命令按声明参数补 16；用户方法不补。
class C96fPadCheckVisitor : public ast::RecursiveVisitor {
public:
    explicit C96fPadCheckVisitor(const ast::Program& program)
        : ast::RecursiveVisitor(program) {}

    std::size_t lib_calls = 0;
    std::size_t user_calls = 0;
    std::string error;

protected:
    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        if (stmt.kind == ast::StmtKind::CallStmt) check(stmt.ref, stmt.kids);
    }
    void enter_expr(ast::ExprId, const ast::Expr& expr) override {
        if (expr.kind == ast::ExprKind::CallExpr) check(expr.ref, expr.kids);
    }

private:
    void check(ast::RefId ref_id, ast::Range kids) {
        if (!error.empty()) return;
        const ast::Ref* ref = ast::ref_at(program(), ref_id);
        if (ref == nullptr) return;
        if (ref->kind == ast::RefKind::Core) {
            // 信息框（krnln #192）声明 4 参：零实参必须补 4 个 16。
            if (ref->tag != 192) return;
            ++lib_calls;
            if (kids.count != 4) {
                error = "lib 信息框 kids=" + std::to_string(kids.count) +
                        "（期望 4）";
            }
        } else if (ref->kind == ast::RefKind::Method &&
                   ref->lib == 0xFFFEu) {
            // 用户方法：IDE 不补声明参数（测试 声明 20 参、零实参保持 0）。
            // 只检查目标方法本身：`嵌套 (测试 (), 1)` 的 2 个实参正常。
            if (ast::string_at(program(), ref->name) != "测试") return;
            ++user_calls;
            if (kids.count != 0) {
                error = "user 方法 kids=" + std::to_string(kids.count) +
                        "（不应补空实参）";
            }
        }
    }
};

Status test_c96f_pad_realloc_no_uaf() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("c96f pad: 无法创建临时目录");
    std::string code =
        ".版本 2\n.程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 x, 整数型\n";
    // 40 次四参库命令零实参调用：补空实参数量（160）远超
    // arena.reserve（estimated_lines*2+64），必然在 pad 内触发重分配。
    for (int i = 0; i < 40; ++i) {
        code += "    信息框 ()\n";
    }
    code += "    测试 ()\n";  // 用户方法：不得补 16
    code += "    x ＝ 嵌套 (测试 (), 1)\n";  // 嵌套 CallExpr 路径
    code += "    返回 (0)\n.子程序 测试, 整数型\n";
    for (int i = 0; i < 20; ++i) {
        code += ".参数 p" + std::to_string(i) + ", 整数型\n";
    }
    code += "    返回 (0)\n"
            ".子程序 嵌套, 整数型\n"
            ".参数 a, 整数型\n.参数 b, 整数型\n"
            "    返回 (0)\n";
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"pad\",\"支持库\":[\"krnln\"]}\n"},
        {"代码/main.static.e.txt", code},
    };
    if (auto status = w13b_write_project(directory, files); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    text::ParseTxtOptions options;
    options.fill_declared_args = true;
    auto parsed = text::parse_txt(directory, options);
    remove_directory_tree(directory);
    if (!parsed.ok()) {
        return fail("c96f pad: " + parsed.status().to_string());
    }
    const ast::Program& program = parsed.value().program;
    if (parsed.value().raw_lines != 0) {
        return fail("c96f pad: fixture 出现未解析行");
    }
    for (const ast::Method& method : program.methods) {
        if (ast::string_at(program, method.name) == "测试" &&
            method.params.count != 20) {
            return fail("c96f pad: 测试 参数数=" +
                        std::to_string(method.params.count));
        }
    }
    C96fPadCheckVisitor visitor(program);
    for (const ast::Method& method : program.methods) {
        visitor.visit_stmt(method.body);
        visitor.reset();
    }
    if (!visitor.error.empty()) {
        return fail("c96f pad: 补空实参规则错误 " + visitor.error);
    }
    if (visitor.lib_calls == 0 || visitor.user_calls == 0) {
        return fail("c96f pad: 未覆盖库/用户方法调用 lib=" +
                    std::to_string(visitor.lib_calls) +
                    " user=" + std::to_string(visitor.user_calls));
    }
    if (visitor.lib_calls < 40) {
        return fail("c96f pad: 覆盖库调用数=" +
                    std::to_string(visitor.lib_calls) + " < 40");
    }
    return {};
}

// 复现样本：Desktop/code/test2/edge.e 非严格 e2t→t2e 曾在 C9-6a 后 rc=139
// （Free Heap block ... modified after it was freed）；严格回环必须保持
// 0x0B 18 条公开动作。外部样本缺失时按既有口径跳过。
Status test_c96f_edge_e2t_t2e() {
    std::vector<std::string> roots;
    const std::string desktop = w9_desktop_root();
    if (!desktop.empty()) roots.push_back(desktop);
    roots.push_back("..");
    std::string root;
    for (const std::string& candidate : roots) {
        const std::string edge =
            common::path_join(common::path_join(candidate, "test"), "edge.e");
        if (common::path_exists(edge)) {
            root = candidate;
            break;
        }
    }
    if (root.empty()) return {};  // 外部样本不可用：跳过。
    const std::string edge =
        common::path_join(common::path_join(root, "test"), "edge.e");
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("c96f edge: 无法创建临时目录");
    const std::string nonstrict = common::path_join(directory, "txt_nonstrict");
    const std::string strict = common::path_join(directory, "txt_strict");
    const std::string back_nonstrict =
        common::path_join(directory, "back_nonstrict.e");
    const std::string back_strict = common::path_join(directory, "back_strict.e");
    const auto fail_cleanup = [&](const std::string& message) {
        remove_directory_tree(directory);
        return fail(message);
    };

    auto e2t = run_cli(
        {"e2t", w13b_absolute(edge), w13b_absolute(nonstrict)});
    if (e2t.code != 0) {
        return fail_cleanup("c96f edge: 非严格 e2t rc=" +
                            std::to_string(e2t.code) + " err=" + e2t.err);
    }
    auto t2e = run_cli(
        {"t2e", w13b_absolute(nonstrict), w13b_absolute(back_nonstrict)});
    if (t2e.code != 0) {
        return fail_cleanup("c96f edge: 非严格 t2e rc=" +
                            std::to_string(t2e.code) + " err=" + t2e.err);
    }
    if (t2e.err.find("Free Heap block") != std::string::npos) {
        return fail_cleanup("c96f edge: 堆损坏 " + t2e.err);
    }
    auto parse_txt_cli = run_cli({"parse-txt", w13b_absolute(nonstrict)});
    if (parse_txt_cli.code != 0) {
        return fail_cleanup("c96f edge: parse-txt rc=" +
                            std::to_string(parse_txt_cli.code));
    }
    auto check = run_cli({"check", w13b_absolute(nonstrict)});
    if (check.code != 0) {
        return fail_cleanup("c96f edge: check rc=" +
                            std::to_string(check.code) + " err=" + check.err);
    }

    auto e2t_strict =
        run_cli({"e2t", w13b_absolute(edge), w13b_absolute(strict), "--strict"});
    if (e2t_strict.code != 0) {
        return fail_cleanup("c96f edge: 严格 e2t rc=" +
                            std::to_string(e2t_strict.code) + " err=" +
                            e2t_strict.err);
    }
    auto t2e_strict =
        run_cli({"t2e", w13b_absolute(strict), w13b_absolute(back_strict)});
    if (t2e_strict.code != 0) {
        return fail_cleanup("c96f edge: 严格 t2e rc=" +
                            std::to_string(t2e_strict.code) + " err=" +
                            t2e_strict.err);
    }
    auto info = run_cli({"info", w13b_absolute(back_strict)});
    if (info.code != 0 ||
        info.out.find("public_actions=18") == std::string::npos) {
        return fail_cleanup("c96f edge: 严格回环公开动作丢失: " + info.out);
    }
    remove_directory_tree(directory);
    return {};
}

// ---------- B104：文本工程以方法出现顺序承载类方法声明序 ----------
//
// 类 vtable 槽序依赖 `Assembly.method_decl_tags`。e2t→txt→t2e 不新增
// 元数据：e2t 按声明序输出方法，t2e / txt 直编按文本出现顺序恢复。
// 本组用例分别覆盖“写入（e2t 顺序）”和“读取（parse_txt 顺序 → vtable）”。
Status test_b104_e2t_text_method_order() {
    constexpr std::uint32_t kClassTag = 0x49D40001u;
    constexpr std::uint32_t kTags[4] = {0x04D40001u, 0x04D40002u, 0x04D40003u,
                                        0x04D40004u};
    const char* const kPhysicalNames[4] = {"m1", "m2", "m3", "m4"};
    const char* const kDeclaredNames[4] = {"m4", "m2", "m1", "m3"};
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    for (int i = 0; i < 4; ++i) {
        ast::Method method;
        method.name = builder.intern(kPhysicalNames[i]);
        method.tag = kTags[i];
        method.owner = kClassTag;
        program.methods.push_back(method);
    }
    ast::Assembly klass;
    klass.name = builder.intern("OrderClass");
    klass.tag = kClassTag;
    klass.base = 0xFFFFFFFFu;
    klass.methods = ast::Range{0, 4};
    klass.method_decl_tags = {kTags[3], kTags[1], kTags[0], kTags[2]};
    program.assemblies.push_back(klass);

    model::ProgramSegment program_model;
    model::ResourceSegment resource_model;
    text::EmitTxtOptions options;
    auto generated =
        text::emit_txt(program, program_model, resource_model, options);
    if (!generated.ok()) {
        return fail("b104_e2t_text_method_order: emit_txt: " +
                    generated.status().to_string());
    }
    const text::TextFile* code_file = nullptr;
    for (const text::TextFile& file : generated.value().files) {
        if (file.path.size() >= 12 &&
            file.path.compare(file.path.size() - 12, 12, ".class.e.txt") == 0) {
            code_file = &file;
            break;
        }
    }
    if (code_file == nullptr) {
        return fail("b104_e2t_text_method_order: 缺少类代码文件");
    }
    constexpr std::string_view kMethodPrefix = ".子程序 ";
    std::vector<std::string> order;
    const std::string_view text = w13_file_text(*code_file);
    for (std::size_t pos = 0; pos < text.size();) {
        const std::size_t end = text.find("\r\n", pos);
        const std::string_view line =
            text.substr(pos, (end == std::string_view::npos ? text.size() : end)
                                 - pos);
        if (line.rfind(kMethodPrefix, 0) == 0) {
            const std::size_t comma = line.find(',');
            const std::size_t stop =
                comma == std::string_view::npos ? line.size() : comma;
            order.emplace_back(line.substr(kMethodPrefix.size(),
                                           stop - kMethodPrefix.size()));
        }
        if (end == std::string_view::npos) break;
        pos = end + 2;
    }
    if (order.size() != 4) {
        return fail("b104_e2t_text_method_order: 方法数 " +
                    std::to_string(order.size()));
    }
    for (std::size_t i = 0; i < 4; ++i) {
        if (order[i] != kDeclaredNames[i]) {
            return fail("b104_e2t_text_method_order: 第 " +
                        std::to_string(i) + " 个方法应为 " +
                        kDeclaredNames[i] + "，实际 " + order[i]);
        }
    }
    return {};
}

Status test_b104_text_method_decl_order() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) {
        return fail("b104_text_method_decl_order: 临时目录失败");
    }
    const std::string project = common::path_join(directory, "project");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json",
          "{\"程序类型\":1,\"名称\":\"b104decl\",\"支持库\":[\"krnln\"]}\n"},
         {"代码/OrderClass.class.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 OrderClass\n"
          ".子程序 m4, 整数型, 公开\n"
          "    返回 (4)\n"
          ".子程序 m2, 整数型, 公开\n"
          "    返回 (2)\n"
          ".子程序 m1, 整数型, 公开\n"
          "    返回 (1)\n"
          ".子程序 m3, 整数型, 公开\n"
          "    返回 (3)\n"}});
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    text::ParseTxtOptions parse_options;
    auto parsed = text::parse_txt(project, parse_options);
    remove_directory_tree(directory);
    if (!parsed.ok()) {
        return fail("b104_text_method_decl_order: parse_txt: " +
                    parsed.status().to_string());
    }
    ast::Program& program = parsed.value().program;
    const char* const kDeclaredNames[4] = {"m4", "m2", "m1", "m3"};
    const ast::Assembly* klass = nullptr;
    for (const ast::Assembly& assembly : program.assemblies) {
        if (ast::string_at(program, assembly.name) == "OrderClass") {
            klass = &assembly;
            break;
        }
    }
    if (klass == nullptr) {
        return fail("b104_text_method_decl_order: 缺少类程序集");
    }
    if (klass->method_decl_tags.size() != 4) {
        return fail("b104_text_method_decl_order: 声明序数 " +
                    std::to_string(klass->method_decl_tags.size()));
    }
    std::unordered_map<std::uint32_t, std::string> name_by_tag;
    for (const ast::Method& method : program.methods) {
        name_by_tag.emplace(method.tag,
                            std::string(ast::string_at(program, method.name)));
    }
    for (std::size_t i = 0; i < 4; ++i) {
        const auto found =
            name_by_tag.find(klass->method_decl_tags[i]);
        const std::string actual =
            found == name_by_tag.end() ? std::string() : found->second;
        if (actual != kDeclaredNames[i]) {
            return fail("b104_text_method_decl_order: 声明序第 " +
                        std::to_string(i) + " 应为 " + kDeclaredNames[i] +
                        "，实际 " + actual);
        }
    }
    // txt 直编与 t2e 共用同一 AST：布局阶段必须按文本顺序建 vtable。
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) {
        return fail("b104_text_method_decl_order: layout: " +
                    layout.status().to_string());
    }
    const codegen::ClassLayout* cls = layout.value().find_class(klass->tag);
    if (cls == nullptr || cls->vtable_methods.size() != 4) {
        return fail("b104_text_method_decl_order: vtable 槽数不是 4");
    }
    for (std::size_t i = 0; i < 4; ++i) {
        const std::string actual(ast::string_at(
            program, cls->vtable_methods[i].name));
        if (actual != kDeclaredNames[i]) {
            return fail("b104_text_method_decl_order: slot" +
                        std::to_string(i + 2) + " 应为 " +
                        kDeclaredNames[i] + "，实际 " + actual);
        }
    }
    return {};
}

// ---------- C10-4a：`.参数` 第 4 字段的备注 / 维数两方言 ----------
//
// e2txt 1.2：`.参数 名, 类型, 修饰, 备注`（数组由第 3 字段的“数组”表达）。
// ecxx emit：`.参数 名, 类型, 修饰, "维数", 备注`。只有带引号的数字/逗号
// 列表才是维数；否则备注会被误标成数组（source-rebuild-followup.md §3.2）。

constexpr const char* kC104ParamConfig =
    "{\n  \"程序类型\": 0, \"名称\": \"c104param\",\n"
    "  \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
    "  \"支持库\": [\"krnln\"], \"模块\": []\n}\n";

Status c104_write_param_project(std::string& directory,
                                std::string_view assembly_code) {
    directory = w13b_make_directory();
    if (directory.empty()) return fail("c104_param: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", kC104ParamConfig},
        {"常量.e.txt", ".版本 2\n"},
        {"全局变量.e.txt", ".版本 2\n"},
        {"自定义类型.e.txt", ".版本 2\n"},
        {"DLL.e.txt", ""},
        {"代码/程序集1.static.e.txt", std::string(assembly_code)},
    };
    if (auto status = w13b_write_project(directory, files); !status.ok()) {
        remove_directory_tree(directory);
        directory.clear();
        return status;
    }
    return {};
}

Status c104_check_param_project(const std::string& directory,
                                std::string_view label) {
    const CliResult check = run_cli({"check", directory});
    if (check.code != 0 ||
        check.out.find("errors=0") == std::string::npos) {
        return fail(std::string(label) + ": check 未通过: " + check.out +
                    check.err);
    }
    if (check.out.find("ECL_10044") != std::string::npos) {
        return fail(std::string(label) + ": 参数被误标数组: " + check.out);
    }
    return {};
}

// t2e → e2t 回读参数声明行，返回包含 needle 的行。
Status c104_param_roundtrip_line(const std::string& directory,
                                 std::string_view needle,
                                 std::string& line) {
    const std::string e = common::path_join(directory, "probe.e");
    const CliResult t2e = run_cli({"t2e", directory, e});
    if (t2e.code != 0) {
        return fail("c104_param: t2e rc=" + std::to_string(t2e.code) + " " +
                    t2e.err);
    }
    const std::string txt = common::path_join(directory, "txt");
    const CliResult e2t = run_cli({"e2t", e, txt});
    if (e2t.code != 0) {
        return fail("c104_param: e2t rc=" + std::to_string(e2t.code) + " " +
                    e2t.err);
    }
    auto bytes = common::read_all(
        common::path_join(txt, "代码/程序集1.static.e.txt"));
    if (!bytes.ok()) {
        return fail("c104_param: 读取回读文本失败: " +
                    bytes.status().to_string());
    }
    const std::string text(bytes.value().begin(), bytes.value().end());
    std::size_t start = 0;
    while (start < text.size()) {
        const std::size_t end = text.find('\n', start);
        const std::string_view current(
            text.data() + start,
            (end == std::string::npos ? text.size() : end) - start);
        if (current.find(needle) != std::string_view::npos) {
            line.assign(current);
            return {};
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return fail("c104_param: 回读文本缺少参数: " + std::string(needle));
}

Status test_c10_4a_param_remark() {
    std::string directory;
    if (auto status = c104_write_param_project(
            directory,
            ".版本 2\n.支持库 krnln\n\n.程序集 程序集1\n\n"
            ".子程序 _启动子程序, 整数型\n"
            "    测试_带备注参数 (“a”)\n"
            "    返回 (0)\n\n"
            ".子程序 测试_带备注参数\n"
            "    .参数 客户端名, 文本型, , 录入端.管理端等.\n"
            "    返回 ()\n");
        !status.ok()) {
        return status;
    }
    Status result = c104_check_param_project(directory, "c10_4a_param_remark");
    if (result.ok()) {
        std::string line;
        result = c104_param_roundtrip_line(directory, ".参数 客户端名", line);
        if (result.ok() &&
            (line.find("数组") != std::string::npos ||
             line.find("录入端.管理端等.") == std::string::npos)) {
            result = fail("c10_4a_param_remark: 备注/数组回读错误: " + line);
        }
    }
    remove_directory_tree(directory);
    return result;
}

Status test_c10_4a_param_dims() {
    std::string directory;
    // ecxx 自身格式用 ASCII 引号写维数；全角引号不在支持范围。
    if (auto status = c104_write_param_project(
            directory,
            ".版本 2\n.支持库 krnln\n\n.程序集 程序集1\n\n"
            ".子程序 _启动子程序, 整数型\n"
            "    返回 (0)\n\n"
            ".子程序 测试_带维数参数\n"
            "    .参数 项, 文本型, , \"2,3\", 维数备注\n"
            "    返回 ()\n");
        !status.ok()) {
        return status;
    }
    Status result = c104_check_param_project(directory, "c10_4a_param_dims");
    if (result.ok()) {
        std::string line;
        result = c104_param_roundtrip_line(directory, ".参数 项", line);
        if (result.ok() && line.find("数组") == std::string::npos) {
            result = fail("c10_4a_param_dims: 带引号维数未按数组回读: " +
                          line);
        }
        if (result.ok() && line.find("维数备注") == std::string::npos) {
            result = fail("c10_4a_param_dims: 备注丢失: " + line);
        }
    }
    remove_directory_tree(directory);
    return result;
}

// R12：非严格 e2t 不导出模块声明桩（用户决策：只提取工程自身源码），
// 严格回环（tagmap 依赖）仍完整导出所有声明。
Status test_r12_e2t_skip_module_decls() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    model::ProgramSegment program_model;
    model::ResourceSegment resource_model;

    // 全局变量：自身 1 个 + 模块 2 个。
    const std::uint32_t own_global =
        w13_add_var(program, builder, 0x05000001u, "g_keep", 0x80000301u);
    (void)w13_add_var(program, builder, 0x05000010u, "g_mod", 0x80000301u);
    (void)w13_add_var(program, builder, 0x05000011u, "g_mod2", 0x80000301u);
    program.globals = {own_global, 3};

    const auto add_const = [&](std::uint32_t tag, std::string_view name,
                               std::int64_t value) {
        ast::ConstDecl decl;
        decl.tag = tag;
        decl.kind = ast::LitKind::Int;
        decl.name = builder.intern(name);
        decl.value = static_cast<std::uint64_t>(value);
        program.consts.push_back(decl);
    };
    add_const(0x18000001u, "自身常量", 1);
    add_const(0x18000010u, "模块常量", 2);
    // 跨常量空间：0x28 与 0x18 共享 low24，模块空间 0x18000010:2 也覆盖它。
    add_const(0x28000011u, "模块跨空间常量", 3);
    // test3 真实向量：模块空间 0x18017B43:1369 必须跨空间命中 0x28018071。
    add_const(0x28018071u, "GUID模块常量", 4);

    const auto add_type = [&](std::uint32_t tag, std::string_view name) {
        ast::TypeDecl type;
        type.tag = tag;
        type.name = builder.intern(name);
        program.types.push_back(type);
    };
    add_type(0x41000001u, "自身类型");
    add_type(0x41000010u, "模块类型");

    const auto add_dll = [&](std::uint32_t tag, std::string_view name) {
        ast::DllDecl dll;
        dll.tag = tag;
        dll.name = builder.intern(name);
        dll.ret_type = 0x80000301u;
        dll.dll_name = builder.intern("kernel32.dll");
        dll.func_name = builder.intern("Beep");
        program.dlls.push_back(dll);
    };
    add_dll(0x0A000001u, "自身DLL");
    add_dll(0x0A000010u, "模块DLL");

    const auto add_method = [&](std::uint32_t tag, std::string_view name,
                                std::uint32_t owner) {
        ast::Method method;
        method.tag = tag;
        method.name = builder.intern(name);
        method.owner = owner;
        method.ret_type = 0x80000301u;
        program.methods.push_back(method);
    };
    add_method(0x04000001u, "自身方法", 0x09000001u);
    add_method(0x04000010u, "模块方法", 0x09000001u);
    add_method(0x04000011u, "模块类方法", 0x49000010u);

    ast::Assembly main_assembly;
    main_assembly.tag = 0x09000001u;
    main_assembly.name = builder.intern("main");
    main_assembly.methods = {0, 2};  // 自身方法 + 模块方法（后者按 TAG 跳过）
    program.assemblies.push_back(main_assembly);

    ast::Assembly module_assembly;
    module_assembly.tag = 0x49000010u;
    module_assembly.name = builder.intern("模块类");
    module_assembly.methods = {2, 1};
    program.assemblies.push_back(module_assembly);

    text::EmitTxtOptions options;
    options.module_spaces = {
        {0x04000010u, 2u},  // 方法
        {0x49000010u, 1u},  // 类程序集
        {0x18000010u, 2u},  // 常量（0x18/0x28 跨空间）
        {0x18017B43u, 1369u},  // test3 真实模块常量空间
        {0x05000010u, 2u},  // 全局变量
        {0x41000010u, 1u},  // 自定义类型
        {0x0A000010u, 1u},  // DLL 命令
    };

    const auto contains = [](std::string_view text, std::string_view needle) {
        return text.find(needle) != std::string_view::npos;
    };

    // ---- 非严格：模块声明桩全部跳过，工程自身声明保留 ----
    auto generated =
        text::emit_txt(program, program_model, resource_model, options);
    if (!generated.ok()) {
        return fail("r12: 非严格 emit_txt: " + generated.status().to_string());
    }
    const text::TextProject& project = generated.value();
    const text::TextFile* main_code =
        w13_find_file(project, "代码/main.static.e.txt");
    if (main_code == nullptr) {
        return fail("r12: 非严格缺少工程自身程序集代码文件");
    }
    const std::string_view main_text = w13_file_text(*main_code);
    if (!contains(main_text, "自身方法")) {
        return fail("r12: 非严格缺少工程自身方法");
    }
    if (contains(main_text, "模块方法")) {
        return fail("r12: 非严格在保留程序集里导出了模块方法");
    }
    if (w13_find_file(project, "代码/模块类.class.e.txt") != nullptr) {
        return fail("r12: 非严格导出了模块类程序集文件");
    }
    const text::TextFile* consts = w13_find_file(project, "常量.e.txt");
    if (consts == nullptr) return fail("r12: 非严格缺少常量文件");
    const std::string_view const_text = w13_file_text(*consts);
    if (!contains(const_text, "自身常量")) {
        return fail("r12: 非严格缺少工程自身常量");
    }
    if (contains(const_text, "模块常量") ||
        contains(const_text, "模块跨空间常量") ||
        contains(const_text, "GUID模块常量")) {
        return fail("r12: 非严格导出了模块常量（含 0x28 跨空间）");
    }
    const text::TextFile* globals = w13_find_file(project, "全局变量.e.txt");
    if (globals == nullptr) return fail("r12: 非严格缺少全局变量文件");
    const std::string_view globals_text = w13_file_text(*globals);
    if (!contains(globals_text, "g_keep") ||
        contains(globals_text, "g_mod")) {
        return fail("r12: 非严格全局变量过滤不符");
    }
    const text::TextFile* types = w13_find_file(project, "自定义类型.e.txt");
    if (types == nullptr) return fail("r12: 非严格缺少自定义类型文件");
    const std::string_view types_text = w13_file_text(*types);
    if (!contains(types_text, "自身类型") ||
        contains(types_text, "模块类型")) {
        return fail("r12: 非严格自定义类型过滤不符");
    }
    const text::TextFile* dlls = w13_find_file(project, "DLL.e.txt");
    if (dlls == nullptr) return fail("r12: 非严格缺少 DLL 文件");
    const std::string_view dll_text = w13_file_text(*dlls);
    if (!contains(dll_text, "自身DLL") || contains(dll_text, "模块DLL")) {
        return fail("r12: 非严格 DLL 命令过滤不符");
    }

    // ---- 严格：全部导出（tagmap 回环依赖） ----
    text::EmitTxtOptions strict_options = options;
    strict_options.strict = true;
    auto strict_generated =
        text::emit_txt(program, program_model, resource_model, strict_options);
    if (!strict_generated.ok()) {
        return fail("r12: 严格 emit_txt: " +
                    strict_generated.status().to_string());
    }
    const text::TextProject& strict_project = strict_generated.value();
    const text::TextFile* strict_main =
        w13_find_file(strict_project, "代码/00000_main.static.e.txt");
    if (strict_main == nullptr) {
        return fail("r12: 严格缺少工程自身程序集代码文件");
    }
    const std::string_view strict_main_text = w13_file_text(*strict_main);
    if (!contains(strict_main_text, "自身方法") ||
        !contains(strict_main_text, "模块方法")) {
        return fail("r12: 严格模式方法导出不完整");
    }
    if (w13_find_file(strict_project, "代码/00001_模块类.class.e.txt") ==
        nullptr) {
        return fail("r12: 严格模式缺少模块类程序集文件");
    }
    const text::TextFile* strict_consts =
        w13_find_file(strict_project, "常量.e.txt");
    if (strict_consts == nullptr ||
        !contains(w13_file_text(*strict_consts), "模块常量") ||
        !contains(w13_file_text(*strict_consts), "GUID模块常量")) {
        return fail("r12: 严格模式缺少模块常量");
    }
    return {};
}

// ---------- C19-5：e2t 元素成员名 / 控件属性链 ----------

std::string r19_fixture_path(const char* name) {
    return common::path_join(
        w13b_repo_root(), std::string("tests/fixtures/") + name);
}

// 字体（0x00010004）元素成员 6/7 必须还原成 `字体大小`/`字体名称`；
// `.e` 字节回环不变（e2t → t2e 与首份 `.e` 逐字节相同）。
Status test_r19_e2t_font_element_name() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过。
    }
    const std::string fixture = r19_fixture_path("r19-e2t-font");
    if (!common::path_exists(fixture)) {
        return fail("r19_e2t_font: 缺少 fixture tests/fixtures/r19-e2t-font");
    }
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("r19_e2t_font: 临时目录失败");

    const std::string first_e = common::path_join(directory, "first.e");
    auto t2e = run_cli(
        {"t2e", w13b_absolute(fixture), w13b_absolute(first_e)});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("r19_e2t_font: t2e code=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    const std::string text_dir = common::path_join(directory, "text");
    auto e2t = run_cli(
        {"e2t", w13b_absolute(first_e), w13b_absolute(text_dir)});
    if (e2t.code != 0) {
        remove_directory_tree(directory);
        return fail("r19_e2t_font: e2t code=" + std::to_string(e2t.code) +
                    " err=" + e2t.err);
    }
    auto code_bytes = common::read_all(
        common::path_join(text_dir, "代码/程序集1.static.e.txt"));
    if (!code_bytes.ok()) {
        remove_directory_tree(directory);
        return fail("r19_e2t_font: 缺少 e2t 代码文件");
    }
    const std::string code_text(code_bytes.value().begin(),
                                code_bytes.value().end());
    if (code_text.find("f.字体大小") == std::string::npos ||
        code_text.find("f.字体名称") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("r19_e2t_font: e2t 未输出元素成员名 [" + code_text + "]");
    }
    if (code_text.find("[成员:00000006]") != std::string::npos ||
        code_text.find("[成员:00000007]") != std::string::npos) {
        remove_directory_tree(directory);
        return fail("r19_e2t_font: e2t 仍输出 [成员:TAG] [" + code_text + "]");
    }

    const std::string again_e = common::path_join(directory, "again.e");
    auto again = run_cli(
        {"t2e", w13b_absolute(text_dir), w13b_absolute(again_e)});
    if (again.code != 0) {
        remove_directory_tree(directory);
        return fail("r19_e2t_font: 回环 t2e code=" +
                    std::to_string(again.code) + " err=" + again.err);
    }
    auto first_bytes = common::read_all(first_e);
    auto again_bytes = common::read_all(again_e);
    if (!first_bytes.ok() || !again_bytes.ok() ||
        first_bytes.value() != again_bytes.value()) {
        remove_directory_tree(directory);
        return fail("r19_e2t_font: e2t→t2e 字节回环不为 cmp 0");
    }
    remove_directory_tree(directory);
    return {};
}

// 负例：不存在的元素成员仍必须 BIND_NOT_FOUND（不能无条件放行）。
Status test_r19_font_member_not_found() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过。
    }
    const std::string fixture = r19_fixture_path("r19-font-bad");
    if (!common::path_exists(fixture)) {
        return fail("r19_font_bad: 缺少 fixture tests/fixtures/r19-font-bad");
    }
    auto result = run_cli({"check", w13b_absolute(fixture), "--json"});
    if (result.code != 1 ||
        result.out.find("\"not_found\": 1") == std::string::npos ||
        result.out.find("BIND_NOT_FOUND") == std::string::npos ||
        result.out.find("字体尺寸") == std::string::npos) {
        return fail("r19_font_bad: 期望 BIND_NOT_FOUND 字体尺寸，code=" +
                    std::to_string(result.code) + " out=" + result.out);
    }
    return {};
}

// `按钮1.字体.字体大小`：控件属性值类型（UD_FONT → 0x00010004）必须让
// 嵌套成员可绑定；修复前 errors=4（BIND_RECEIVER_UNKNOWN）。
Status test_r19_wfont_property_chain_check() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过。
    }
    const std::string fixture = r19_fixture_path("r19-wfont");
    if (!common::path_exists(fixture)) {
        return fail("r19_wfont: 缺少 fixture tests/fixtures/r19-wfont");
    }
    auto result = run_cli({"check", w13b_absolute(fixture), "--json"});
    if (result.code != 0 ||
        result.out.find("\"errors\": 0") == std::string::npos ||
        result.out.find("\"ok\": true") == std::string::npos) {
        return fail("r19_wfont: check 未归零 code=" +
                    std::to_string(result.code) + " out=" + result.out);
    }
    if (result.out.find("BIND_RECEIVER_UNKNOWN") != std::string::npos) {
        return fail("r19_wfont: 仍有 BIND_RECEIVER_UNKNOWN: " + result.out);
    }
    return {};
}

// 运行期：在已载入窗口上写/读嵌套字体属性，输出 GBK `12|宋体`。
Status test_r19_wfont_property_chain_run() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过。
    }
    const std::string fixture = r19_fixture_path("r19-wfont");
    if (!common::path_exists(fixture)) {
        return fail("r19_wfont run: 缺少 fixture tests/fixtures/r19-wfont");
    }
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("r19_wfont run: 临时目录失败");
    const std::string exe_path = common::path_join(directory, "wfont.exe");
    auto build = run_cli(
        {"exe", w13b_absolute(fixture), w13b_absolute(exe_path)});
    if (build.code != 0 ||
        !exe_build_ok(build.out)) {
        remove_directory_tree(directory);
        return fail("r19_wfont run: exe code=" + std::to_string(build.code) +
                    " out=" + build.out + " err=" + build.err);
    }
    int exit_code = -1;
    std::string output;
    auto run = run_executable_capture(exe_path, exit_code, output);
    remove_directory_tree(directory);
    if (!run.ok()) return run;
    const std::string expected = std::string("12|") + "\xCB\xCE\xCC\xE5";
    if (exit_code != 0) {
        return fail("r19_wfont run: exit=" + std::to_string(exit_code) +
                    " stdout=" + w18_escape(output));
    }
    if (output != expected && output != expected + "\r\n") {
        return fail("r19_wfont run: stdout=" + w18_escape(output) +
                    "（期望 " + w18_escape(expected) + "）");
    }
    return {};
}

// ---------- C21-2：e2t 菜单成员属性名（R21-R1） ----------

// krnln 菜单类型（`types[2]`，state=0x80000004，properties=4，elements=0）
// 的 TAG = 属性表下标 + 1：1=标题 2=选中 3=禁止 4=可视。接收者可还原为
// 菜单对象时输出属性名，严格回环 cmp 0，AST 保持 type=0x00010003。
Status test_r21_e2t_menu_property_name() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过。
    }
    const std::string fixture = r19_fixture_path("r21-menu");
    if (!common::path_exists(fixture)) {
        return fail("r21_menu: 缺少 fixture tests/fixtures/r21-menu");
    }
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("r21_menu: 临时目录失败");

    const std::string first_e = common::path_join(directory, "first.e");
    auto t2e = run_cli(
        {"t2e", w13b_absolute(fixture), w13b_absolute(first_e)});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("r21_menu: t2e code=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    const std::string text_dir = common::path_join(directory, "text");
    auto e2t = run_cli(
        {"e2t", "--strict", w13b_absolute(first_e), w13b_absolute(text_dir)});
    if (e2t.code != 0) {
        remove_directory_tree(directory);
        return fail("r21_menu: e2t code=" + std::to_string(e2t.code) +
                    " err=" + e2t.err);
    }
    auto code_bytes = common::read_all(
        common::path_join(text_dir, "代码/00000_程序集1.static.e.txt"));
    if (!code_bytes.ok()) {
        remove_directory_tree(directory);
        return fail("r21_menu: 缺少 e2t 代码文件");
    }
    const std::string code_text(code_bytes.value().begin(),
                                code_bytes.value().end());
    for (const char* property :
         {"菜单1.标题", "菜单1.选中", "菜单1.禁止", "菜单1.可视"}) {
        if (code_text.find(property) == std::string::npos) {
            remove_directory_tree(directory);
            return fail(std::string("r21_menu: e2t 未输出属性名 ") + property +
                        " [" + code_text + "]");
        }
    }
    for (const char* tag :
         {"[成员:00000001]", "[成员:00000002]", "[成员:00000003]",
          "[成员:00000004]"}) {
        if (code_text.find(tag) != std::string::npos) {
            remove_directory_tree(directory);
            return fail(std::string("r21_menu: e2t 仍输出 ") + tag + " [" +
                        code_text + "]");
        }
    }

    // AST：t2e 必须把属性名还原为 Menu TAG 1..4 / type=0x00010003。
    const CliResult ast = run_cli({"ast", w13b_absolute(first_e),
                                   "--format=tree"});
    if (ast.code != 0) {
        remove_directory_tree(directory);
        return fail("r21_menu: ast code=" + std::to_string(ast.code));
    }
    for (const char* tag :
         {"0x00000001", "0x00000002", "0x00000003", "0x00000004"}) {
        const std::string needle =
            std::string("Member(?,tag=") + tag + ") type=0x00010003";
        if (ast.out.find(needle) == std::string::npos) {
            remove_directory_tree(directory);
            return fail(std::string("r21_menu: AST 缺少 ") + needle);
        }
    }

    // 严格回环：e2t --strict → t2e 与首份 `.e` 逐字节相同。
    const std::string again_e = common::path_join(directory, "again.e");
    auto again = run_cli(
        {"t2e", w13b_absolute(text_dir), w13b_absolute(again_e)});
    if (again.code != 0) {
        remove_directory_tree(directory);
        return fail("r21_menu: 回环 t2e code=" +
                    std::to_string(again.code) + " err=" + again.err);
    }
    auto first_bytes = common::read_all(first_e);
    auto again_bytes = common::read_all(again_e);
    if (!first_bytes.ok() || !again_bytes.ok() ||
        first_bytes.value() != again_bytes.value()) {
        remove_directory_tree(directory);
        return fail("r21_menu: e2t→t2e 字节回环不为 cmp 0");
    }

    // 属性名文本工程可被 check 静态绑定（errors/warnings 均为 0）。
    auto check = run_cli({"check", w13b_absolute(text_dir), "--json"});
    if (check.code != 0 ||
        check.out.find("\"errors\": 0") == std::string::npos ||
        check.out.find("\"warnings\": 0") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("r21_menu: check code=" + std::to_string(check.code) +
                    " out=" + check.out);
    }
    remove_directory_tree(directory);
    return {};
}

// A5（文本编译阻塞 A）：结构体成员链里的菜单**值**（如 `项.菜单.可视`）
// 没有可命名的菜单对象，但成员 TAG 仍是 krnln「菜单」类型属性表下标+1。
// e2t 必须按类型码输出属性名，文本工程可静态绑定，严格回环 cmp 0。
Status test_a5_e2t_menu_struct_member_name() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过。
    }
    const std::string fixture = r19_fixture_path("r21-menu-struct");
    if (!common::path_exists(fixture)) {
        return fail("a5_menu_struct: 缺少 fixture tests/fixtures/r21-menu-struct");
    }
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("a5_menu_struct: 临时目录失败");

    const std::string first_e = common::path_join(directory, "first.e");
    auto t2e = run_cli(
        {"t2e", w13b_absolute(fixture), w13b_absolute(first_e)});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("a5_menu_struct: t2e code=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    const std::string text_dir = common::path_join(directory, "text");
    auto e2t = run_cli(
        {"e2t", "--strict", w13b_absolute(first_e), w13b_absolute(text_dir)});
    if (e2t.code != 0) {
        remove_directory_tree(directory);
        return fail("a5_menu_struct: e2t code=" + std::to_string(e2t.code) +
                    " err=" + e2t.err);
    }
    auto code_bytes = common::read_all(
        common::path_join(text_dir, "代码/00000_程序集1.static.e.txt"));
    if (!code_bytes.ok()) {
        remove_directory_tree(directory);
        return fail("a5_menu_struct: 缺少 e2t 代码文件");
    }
    const std::string code_text(code_bytes.value().begin(),
                                code_bytes.value().end());
    if (code_text.find("项.菜单.可视") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("a5_menu_struct: e2t 未按菜单类型输出 可视 [" + code_text +
                    "]");
    }
    if (code_text.find("[成员:") != std::string::npos) {
        remove_directory_tree(directory);
        return fail("a5_menu_struct: e2t 仍输出显式 [成员] [" + code_text + "]");
    }

    // 严格回环：属性名经接收者类型绑回同一 TAG。
    const std::string again_e = common::path_join(directory, "again.e");
    auto again = run_cli(
        {"t2e", w13b_absolute(text_dir), w13b_absolute(again_e)});
    if (again.code != 0) {
        remove_directory_tree(directory);
        return fail("a5_menu_struct: 回环 t2e code=" +
                    std::to_string(again.code) + " err=" + again.err);
    }
    auto first_bytes = common::read_all(first_e);
    auto again_bytes = common::read_all(again_e);
    if (!first_bytes.ok() || !again_bytes.ok() ||
        first_bytes.value() != again_bytes.value()) {
        remove_directory_tree(directory);
        return fail("a5_menu_struct: e2t→t2e 字节回环不为 cmp 0");
    }

    auto check = run_cli({"check", w13b_absolute(text_dir), "--json"});
    if (check.code != 0 ||
        check.out.find("\"errors\": 0") == std::string::npos ||
        check.out.find("\"warnings\": 0") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("a5_menu_struct: check code=" +
                    std::to_string(check.code) + " out=" + check.out);
    }
    remove_directory_tree(directory);
    return {};
}

// A5（文本编译阻塞 B）：文本工程消费者已有**唯一**同名本地类型时，模块
// 公开类型复用该声明（不克隆第二条），模块形参类型码别名归一，调用无
// 10129/10044。两条同名本地声明的负例仍报 10129。
Status test_a5_text_module_public_type_reuse() {
    const std::string root = w13b_make_directory();
    if (root.empty()) return fail("a5_type_reuse: 临时目录失败");
    const std::string b_dir = common::path_join(root, "B");
    const std::string b_ec = common::path_join(b_dir, "B.ec");
    Status status = w13b_write_project(
        b_dir,
        {{"配置.config.json",
          "{\"程序类型\":1000,\"名称\":\"B\",\"支持库\":[\"krnln\"]}\n"},
         {"自定义类型.e.txt",
          ".版本 2\n\n.数据类型 类型T, 公开\n    .成员 值, 整数型\n"},
         {"代码/main.static.e.txt",
          ".版本 2\n.支持库 krnln\n.程序集 main\n"
          ".子程序 取整, 整数型, 公开\n"
          "    .参数 输入, 类型T\n"
          "    返回 (输入.值)\n"
          ".子程序 _启动子程序, 整数型\n    返回 (0)\n"}});
    if (!status.ok()) {
        remove_directory_tree(root);
        return fail("a5_type_reuse: 写 B 工程失败: " + status.to_string());
    }
    const CliResult built = run_cli({"ec", w13b_absolute(b_dir),
                                     w13b_absolute(b_ec)});
    if (built.code != 0) {
        remove_directory_tree(root);
        return fail("a5_type_reuse: ec code=" + std::to_string(built.code) +
                    " err=" + built.err);
    }

    const std::string a_dir = common::path_join(root, "A");
    const std::string config =
        "{\"程序类型\":1,\"名称\":\"A\",\"支持库\":[\"krnln\"],"
        "\"模块\":[{\"路径\":\"../B/B.ec\"}]}\n";
    const std::string main_code =
        ".版本 2\n.支持库 krnln\n.程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        "    .局部变量 v, 类型T\n"
        "    v.值 ＝ 1\n"
        "    取整 (v)\n"
        "    返回 (0)\n";
    status = w13b_write_project(
        a_dir,
        {{"配置.config.json", config},
         {"自定义类型.e.txt",
          ".版本 2\n\n.数据类型 类型T\n    .成员 值, 整数型\n"},
         {"代码/main.static.e.txt", main_code}});
    if (!status.ok()) {
        remove_directory_tree(root);
        return fail("a5_type_reuse: 写 A 工程失败: " + status.to_string());
    }
    auto check = run_cli({"check", w13b_absolute(a_dir), "--json"});
    if (check.code != 0 ||
        check.out.find("\"errors\": 0") == std::string::npos ||
        check.out.find("\"warnings\": 0") == std::string::npos) {
        remove_directory_tree(root);
        return fail("a5_type_reuse: check code=" +
                    std::to_string(check.code) + " out=" + check.out +
                    " err=" + check.err);
    }

    // 负例：消费者自己写两条同名类型，不得被导入复用合并掉 10129。
    status = w13b_write_project(
        a_dir,
        {{"自定义类型.e.txt",
          ".版本 2\n\n.数据类型 类型T\n    .成员 值, 整数型\n"
          ".数据类型 类型T\n    .成员 值, 整数型\n"}});
    if (!status.ok()) {
        remove_directory_tree(root);
        return fail("a5_type_reuse: 写负例失败: " + status.to_string());
    }
    auto duplicate = run_cli({"check", w13b_absolute(a_dir), "--json"});
    if (duplicate.code != 1 ||
        duplicate.out.find("ECL_10129") == std::string::npos) {
        remove_directory_tree(root);
        return fail("a5_type_reuse: 两条同名本地类型未报 10129 code=" +
                    std::to_string(duplicate.code) + " out=" + duplicate.out);
    }
    remove_directory_tree(root);
    return {};
}

// 负例：无名菜单与重名菜单的接收者名字不可还原，成员必须保持
// `[成员:TAG]`（不能输出 `可视` 之类属性名，否则 t2e 按名字 first-wins
// 误绑）。
Status test_r21_e2t_menu_property_negative() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过。
    }
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("r21_menu_neg: 临时目录失败");
    struct Case {
        const char* fixture;
        const char* label;
    };
    const Case cases[] = {{"r21-menu-nameless", "无名"},
                          {"r21-menu-dup", "重名"}};
    for (const Case& item : cases) {
        const std::string fixture = r19_fixture_path(item.fixture);
        if (!common::path_exists(fixture)) {
            remove_directory_tree(directory);
            return fail(std::string("r21_menu_neg: 缺少 fixture ") +
                        item.fixture);
        }
        const std::string prefix(item.label);
        const std::string e_path = common::path_join(directory, prefix + ".e");
        auto t2e = run_cli(
            {"t2e", w13b_absolute(fixture), w13b_absolute(e_path)});
        if (t2e.code != 0) {
            remove_directory_tree(directory);
            return fail("r21_menu_neg(" + prefix + "): t2e code=" +
                        std::to_string(t2e.code) + " err=" + t2e.err);
        }
        const std::string text_dir = common::path_join(directory, prefix);
        auto e2t = run_cli({"e2t", "--strict", w13b_absolute(e_path),
                            w13b_absolute(text_dir)});
        if (e2t.code != 0) {
            remove_directory_tree(directory);
            return fail("r21_menu_neg(" + prefix + "): e2t code=" +
                        std::to_string(e2t.code) + " err=" + e2t.err);
        }
        auto code_bytes = common::read_all(common::path_join(
            text_dir, "代码/00000_程序集1.static.e.txt"));
        if (!code_bytes.ok()) {
            code_bytes = common::read_all(common::path_join(
                text_dir, "代码/程序集1.static.e.txt"));
        }
        if (!code_bytes.ok()) {
            remove_directory_tree(directory);
            return fail("r21_menu_neg(" + prefix + "): 缺少 e2t 代码文件");
        }
        const std::string code_text(code_bytes.value().begin(),
                                    code_bytes.value().end());
        if (code_text.find("[成员:00000004]") == std::string::npos) {
            remove_directory_tree(directory);
            return fail("r21_menu_neg(" + prefix +
                        "): 未保持显式 [成员:00000004] [" + code_text + "]");
        }
        if (code_text.find(".可视") != std::string::npos) {
            remove_directory_tree(directory);
            return fail("r21_menu_neg(" + prefix +
                        "): 仍输出了菜单属性名 可视 [" + code_text + "]");
        }
    }
    remove_directory_tree(directory);
    return {};
}

// C22-2（A2/A3）：同名菜单在本工程内不唯一时，e2t 对对象引用必须输出
// 显式 `[TAG:26010001]`（不能写 `菜单1`，t2e 的 control_refs 名字
// first-wins 会绑到第一个同名菜单）；t2e 对显式 `[TAG:menu].[成员:TAG]`
// 必须按 window.menus 类型表回填 `Member.u32a=0x00010003`，严格回环 cmp 0。
Status test_r21_e2t_menu_dup_roundtrip() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过。
    }
    const std::string fixture = r19_fixture_path("r21-menu-dup");
    if (!common::path_exists(fixture)) {
        return fail("r21_dup: 缺少 fixture tests/fixtures/r21-menu-dup");
    }
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("r21_dup: 临时目录失败");

    const std::string first_e = common::path_join(directory, "first.e");
    auto t2e = run_cli({"t2e", w13b_absolute(fixture), w13b_absolute(first_e)});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("r21_dup: t2e code=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    const std::string text_dir = common::path_join(directory, "text");
    auto e2t = run_cli(
        {"e2t", "--strict", w13b_absolute(first_e), w13b_absolute(text_dir)});
    if (e2t.code != 0) {
        remove_directory_tree(directory);
        return fail("r21_dup: e2t code=" + std::to_string(e2t.code) +
                    " err=" + e2t.err);
    }
    auto code_bytes = common::read_all(
        common::path_join(text_dir, "代码/00000_程序集1.static.e.txt"));
    if (!code_bytes.ok()) {
        remove_directory_tree(directory);
        return fail("r21_dup: 缺少 e2t 代码文件");
    }
    const std::string code_text(code_bytes.value().begin(),
                                code_bytes.value().end());
    // A2：同名菜单的接收者必须是显式 TAG，不能是名字。
    if (code_text.find("[TAG:26010001].[成员:00000004]") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("r21_dup: 未输出显式接收者 [TAG:26010001].[成员:...] [" +
                    code_text + "]");
    }
    if (code_text.find("菜单1.[成员:") != std::string::npos) {
        remove_directory_tree(directory);
        return fail("r21_dup: 仍用重名对象名作接收者 [" + code_text + "]");
    }

    // A3：显式菜单 TAG 的成员类型码必须回填，严格回环逐字节相同。
    const std::string again_e = common::path_join(directory, "again.e");
    auto again = run_cli({"t2e", w13b_absolute(text_dir), w13b_absolute(again_e)});
    if (again.code != 0) {
        remove_directory_tree(directory);
        return fail("r21_dup: 回环 t2e code=" + std::to_string(again.code) +
                    " err=" + again.err);
    }
    auto first_bytes = common::read_all(first_e);
    auto again_bytes = common::read_all(again_e);
    if (!first_bytes.ok() || !again_bytes.ok() ||
        first_bytes.value() != again_bytes.value()) {
        remove_directory_tree(directory);
        return fail("r21_dup: e2t→t2e 字节回环不为 cmp 0");
    }
    const CliResult ast =
        run_cli({"ast", w13b_absolute(again_e), "--format=tree"});
    if (ast.code != 0) {
        remove_directory_tree(directory);
        return fail("r21_dup: ast code=" + std::to_string(ast.code));
    }
    for (const char* tag :
         {"0x00000001", "0x00000002", "0x00000003", "0x00000004"}) {
        const std::string needle =
            std::string("Member(?,tag=") + tag + ") type=0x00010003";
        if (ast.out.find(needle) == std::string::npos) {
            remove_directory_tree(directory);
            return fail("r21_dup: 显式菜单 TAG 未回填类型码 " + needle);
        }
    }

    // C89-0：反扁平化必须按显式 TAG 唯一绑定，而不是同名 first-wins。
    // 把接收者换成第二个同名菜单 TAG（0x26010002），t2e 必须保留该 TAG、
    // 回填 type=0x00010003，并且 e2t --strict → t2e 仍逐字节相同。
    {
        std::string switched(code_text);
        const std::string first_tag("[TAG:26010001]");
        const std::string second_tag("[TAG:26010002]");
        std::size_t replaced = 0;
        for (std::size_t pos = switched.find(first_tag);
             pos != std::string::npos;
             pos = switched.find(first_tag, pos + second_tag.size())) {
            switched.replace(pos, first_tag.size(), second_tag);
            ++replaced;
        }
        if (replaced != 4) {
            remove_directory_tree(directory);
            return fail("r21_dup: 预期 4 处显式接收者，实际 " +
                        std::to_string(replaced));
        }
        const auto write = common::write_all(
            common::path_join(text_dir,
                              "代码/00000_程序集1.static.e.txt"),
            std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(switched.data()),
                switched.size()));
        if (!write.ok()) {
            remove_directory_tree(directory);
            return fail("r21_dup: 改写第二个菜单 TAG 失败");
        }

        const std::string second_e =
            common::path_join(directory, "second.e");
        auto second = run_cli({"t2e", w13b_absolute(text_dir),
                               w13b_absolute(second_e)});
        if (second.code != 0) {
            remove_directory_tree(directory);
            return fail("r21_dup: 第二个菜单 t2e code=" +
                        std::to_string(second.code) + " err=" + second.err);
        }
        const CliResult second_ast =
            run_cli({"ast", w13b_absolute(second_e), "--format=tree"});
        if (second_ast.code != 0) {
            remove_directory_tree(directory);
            return fail("r21_dup: 第二个菜单 ast code=" +
                        std::to_string(second_ast.code));
        }
        if (second_ast.out.find("Variable(?,tag=0x26010002)") ==
            std::string::npos) {
            remove_directory_tree(directory);
            return fail("r21_dup: 第二个同名菜单未按显式 TAG 绑定");
        }
        for (const char* tag :
             {"0x00000001", "0x00000002", "0x00000003", "0x00000004"}) {
            const std::string needle =
                std::string("Member(?,tag=") + tag + ") type=0x00010003";
            if (second_ast.out.find(needle) == std::string::npos) {
                remove_directory_tree(directory);
                return fail("r21_dup: 第二个菜单未回填类型码 " + needle);
            }
        }

        const std::string second_text =
            common::path_join(directory, "text2");
        auto second_e2t = run_cli({"e2t", "--strict",
                                   w13b_absolute(second_e),
                                   w13b_absolute(second_text)});
        if (second_e2t.code != 0) {
            remove_directory_tree(directory);
            return fail("r21_dup: 第二个菜单 e2t code=" +
                        std::to_string(second_e2t.code) +
                        " err=" + second_e2t.err);
        }
        auto second_code_bytes = common::read_all(common::path_join(
            second_text, "代码/00000_程序集1.static.e.txt"));
        if (!second_code_bytes.ok()) {
            remove_directory_tree(directory);
            return fail("r21_dup: 缺少第二个菜单 e2t 代码文件");
        }
        const std::string second_code_text(
            second_code_bytes.value().begin(),
            second_code_bytes.value().end());
        if (second_code_text.find("[TAG:26010002].[成员:00000004]") ==
                std::string::npos ||
            second_code_text.find("[TAG:26010001]") != std::string::npos) {
            remove_directory_tree(directory);
            return fail("r21_dup: 第二个菜单 e2t 未保持 TAG [" +
                        second_code_text + "]");
        }

        const std::string second_again_e =
            common::path_join(directory, "second_again.e");
        auto second_again = run_cli({"t2e", w13b_absolute(second_text),
                                     w13b_absolute(second_again_e)});
        if (second_again.code != 0) {
            remove_directory_tree(directory);
            return fail("r21_dup: 第二个菜单回环 t2e code=" +
                        std::to_string(second_again.code) +
                        " err=" + second_again.err);
        }
        auto second_bytes = common::read_all(second_e);
        auto second_again_bytes = common::read_all(second_again_e);
        if (!second_bytes.ok() || !second_again_bytes.ok() ||
            second_bytes.value() != second_again_bytes.value()) {
            remove_directory_tree(directory);
            return fail("r21_dup: 第二个菜单 e2t→t2e 字节回环不为 cmp 0");
        }
    }
    remove_directory_tree(directory);
    return {};
}

// C41-1：e2t 对 DLL 表外的引用输出 `[DLL:<十进制 TAG>]`。t2e 必须按
// RefKind::Dll / 0x0A 空间解析，并接受其后紧随的调用括号；`[TAG:0A......]`
// 是等价的十六进制写法。两者都不能退回 TEXT/未解析。
Status test_c41_dll_tag_literal() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("c41_dll_tag: 临时目录失败");
    constexpr std::uint32_t kTag = 0x0A010002u;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"c41dll\"}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".DLL命令 取PID, 整数型, \"kernel32.dll\", \"GetCurrentProcessId\"\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 p, 整数型\n"
         "    p ＝ [DLL:167837698] ()\n"
         "    p ＝ [TAG:0A010002] ()\n"
         "    返回 (0)\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    if (!parsed.ok()) {
        remove_directory_tree(directory);
        return fail("c41_dll_tag: parse_txt: " +
                    parsed.status().to_string());
    }
    const text::ParseTxtProject& project = parsed.value();
    if (project.raw_lines != 0) {
        remove_directory_tree(directory);
        return fail("c41_dll_tag: raw_lines=" +
                    std::to_string(project.raw_lines));
    }
    for (const text::ParseTxtWarning& warning : project.warnings) {
        if (warning.message.find("无法识别的方括号字面量") !=
            std::string::npos) {
            remove_directory_tree(directory);
            return fail("c41_dll_tag: 仍报方括号无法识别: " +
                        warning.message);
        }
    }
    std::size_t calls = 0;
    for (const ast::Expr& expr : project.program.arena.exprs) {
        if (expr.kind != ast::ExprKind::CallExpr) continue;
        const ast::Ref* ref = ast::ref_at(project.program, expr.ref);
        if (ref != nullptr && ref->kind == ast::RefKind::Dll &&
            ref->lib == 0xFFFDu && ref->tag == kTag && ref->bound != 0) {
            ++calls;
        }
    }
    if (calls != 2) {
        remove_directory_tree(directory);
        return fail("c41_dll_tag: Dll 调用数=" + std::to_string(calls) +
                    "（期望 2：DLL 十进制 + TAG 十六进制）");
    }

    // 非严格 t2e：两条调用都应保留为 Dll 调用，不得退化为未解析文本。
    const std::string out_e = common::path_join(directory, "out.e");
    const CliResult t2e = run_cli(
        {"t2e", directory, out_e, "--verbose-warnings"});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("c41_dll_tag: t2e code=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    if (t2e.err.find("无法识别的方括号字面量") != std::string::npos ||
        t2e.err.find("未解析语句") != std::string::npos) {
        remove_directory_tree(directory);
        return fail("c41_dll_tag: t2e 仍退化为文本: " + t2e.err);
    }
    const CliResult ast =
        run_cli({"ast", out_e, "--format=tree"});
    if (ast.code != 0 ||
        ast.out.find("Dll(") == std::string::npos ||
        ast.out.find("tag=0x0A010002") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("c41_dll_tag: t2e 产物缺少 Dll 调用: " + ast.out);
    }

    // e2t 必须把 DLL 表外 TAG 还原成 `[DLL:<十进制>]`（不能输出 parse_e
    // 合成的 `dll#<tag>`），再 t2e 应逐字节回环。
    const std::string text_dir = common::path_join(directory, "text");
    const CliResult e2t =
        run_cli({"e2t", "--strict", out_e, text_dir});
    if (e2t.code != 0) {
        remove_directory_tree(directory);
        return fail("c41_dll_tag: e2t code=" + std::to_string(e2t.code) +
                    " err=" + e2t.err);
    }
    auto code_bytes = common::read_all(common::path_join(
        text_dir, "代码/00000_main.static.e.txt"));
    if (!code_bytes.ok()) {
        code_bytes = common::read_all(
            common::path_join(text_dir, "代码/main.static.e.txt"));
    }
    if (!code_bytes.ok()) {
        remove_directory_tree(directory);
        return fail("c41_dll_tag: 缺少 e2t 代码文件");
    }
    const std::string code_text(code_bytes.value().begin(),
                                code_bytes.value().end());
    if (code_text.find("[DLL:167837698]") == std::string::npos ||
        code_text.find("dll#") != std::string::npos) {
        remove_directory_tree(directory);
        return fail("c41_dll_tag: e2t 未输出 [DLL:] 文本: " + code_text);
    }
    const std::string round_e = common::path_join(directory, "round.e");
    const CliResult again = run_cli({"t2e", text_dir, round_e});
    if (again.code != 0) {
        remove_directory_tree(directory);
        return fail("c41_dll_tag: 回环 t2e code=" +
                    std::to_string(again.code) + " err=" + again.err);
    }
    auto first_bytes = common::read_all(out_e);
    auto round_bytes = common::read_all(round_e);
    if (!first_bytes.ok() || !round_bytes.ok() ||
        first_bytes.value() != round_bytes.value()) {
        remove_directory_tree(directory);
        return fail("c41_dll_tag: e2t→t2e 未逐字节回环");
    }
    remove_directory_tree(directory);
    return {};
}

// C41-1 负例：`[DLL:...]` 只接受十进制且空间必须是 0x0A；其它写法保持
// 原有“无法识别的方括号字面量”告警，不能猜成 DLL。
Status test_c41_dll_tag_literal_rejects_unknown() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("c41_dll_bad: 临时目录失败");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"c41dllbad\"}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 main\n"
         ".子程序 _启动子程序, 整数型\n.局部变量 p, 整数型\n"
         "    p ＝ [DLL:0x0A010001] ()\n"
         "    p ＝ [DLL:167837697]\n"
         "    返回 (0)\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    remove_directory_tree(directory);
    if (!parsed.ok()) {
        return fail("c41_dll_bad: parse_txt: " +
                    parsed.status().to_string());
    }
    // `[DLL:0x...]` 不是 e2t 形态，必须保持原告警；`[DLL:167837697]`
    // 作为值（非调用）是合法 Dll Ref，不应告警。
    bool bad_literal = false;
    bool value_ok = false;
    for (const ast::Expr& expr : parsed.value().program.arena.exprs) {
        if (expr.kind == ast::ExprKind::RefExpr) {
            const ast::Ref* ref = ast::ref_at(parsed.value().program, expr.ref);
            if (ref != nullptr && ref->kind == ast::RefKind::Dll &&
                ref->tag == 167837697u) {
                value_ok = true;
            }
        }
    }
    for (const text::ParseTxtWarning& warning : parsed.value().warnings) {
        if (warning.message.find("无法识别的方括号字面量") !=
            std::string::npos) {
            bad_literal = true;
        }
    }
    if (!bad_literal || !value_ok) {
        return fail("c41_dll_bad: bad_literal=" +
                    std::to_string(bad_literal ? 1 : 0) + " value_ok=" +
                    std::to_string(value_ok ? 1 : 0));
    }
    return {};
}

// C41-1b：e2t 的 `krnln:<序号>`、`#常量<packed>`、`&[TAG:04......]`
// 三种回退文本必须可被 t2e 解析，并在 e2t→t2e 后逐字节回环。
Status test_c41_numeric_text_roundtrip() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过。
    }
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("c41_num_txt: 临时目录失败");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"c41num\"}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 s, 文本型\n"
         ".局部变量 p, 子程序指针\n"
         "    s ＝ krnln:90 (1) ＋ #常量262145\n"
         "    p ＝ &[TAG:04010001]\n"
         "    标准输出 (, s)\n"
         "    返回 (0)\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string out_e = common::path_join(directory, "out.e");
    const CliResult t2e =
        run_cli({"t2e", directory, out_e, "--verbose-warnings"});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("c41_num_txt: t2e code=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    if (t2e.err.find("未找到目标") != std::string::npos ||
        t2e.err.find("未解析语句") != std::string::npos) {
        remove_directory_tree(directory);
        return fail("c41_num_txt: t2e 仍有未解析: " + t2e.err);
    }
    const CliResult ast =
        run_cli({"ast", out_e, "--format=tree"});
    if (ast.code != 0 ||
        ast.out.find("tag=0x0000005A") == std::string::npos ||
        ast.out.find("LibConst") == std::string::npos ||
        ast.out.find("SubPtr") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("c41_num_txt: AST 缺少库命令/常量/子程序指针: " +
                    ast.out);
    }
    const std::string text_dir = common::path_join(directory, "text");
    const CliResult e2t =
        run_cli({"e2t", "--strict", out_e, text_dir});
    if (e2t.code != 0) {
        remove_directory_tree(directory);
        return fail("c41_num_txt: e2t code=" + std::to_string(e2t.code) +
                    " err=" + e2t.err);
    }
    auto code_bytes = common::read_all(common::path_join(
        text_dir, "代码/00000_main.static.e.txt"));
    if (!code_bytes.ok()) {
        code_bytes = common::read_all(
            common::path_join(text_dir, "代码/main.static.e.txt"));
    }
    if (!code_bytes.ok()) {
        remove_directory_tree(directory);
        return fail("c41_num_txt: 缺少 e2t 代码文件");
    }
    const std::string code_text(code_bytes.value().begin(),
                                code_bytes.value().end());
    if (code_text.find("到文本") == std::string::npos ||
        code_text.find("#换行符") == std::string::npos ||
        code_text.find("&_启动子程序") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("c41_num_txt: e2t 未还原规范名: " + code_text);
    }
    const std::string round_e = common::path_join(directory, "round.e");
    const CliResult again = run_cli({"t2e", text_dir, round_e});
    if (again.code != 0) {
        remove_directory_tree(directory);
        return fail("c41_num_txt: 回环 t2e code=" +
                    std::to_string(again.code) + " err=" + again.err);
    }
    auto first_bytes = common::read_all(out_e);
    auto round_bytes = common::read_all(round_e);
    if (!first_bytes.ok() || !round_bytes.ok() ||
        first_bytes.value() != round_bytes.value()) {
        remove_directory_tree(directory);
        return fail("c41_num_txt: e2t→t2e 未逐字节回环");
    }
    remove_directory_tree(directory);
    return {};
}

// C41-1c：严格 `保真.程序集文件` 逐文件/逐 `.程序集` 建立独立程序集；
// 同名程序集（跨文件或同文件多段）不得按名合并，e2t→t2e 必须 cmp 0。
Status test_c41_assembly_same_name_files() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("c41_asm_same: 临时目录失败");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"c41asm\",\"支持库\":[\"krnln\"]}\n"},
        {"代码/00000_程序集.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 程序集\n"
         ".子程序 甲, 整数型\n    返回 (1)\n"},
        {"代码/00001_程序集.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 程序集\n"
         ".子程序 乙, 整数型\n    返回 (2)\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string first_e = common::path_join(directory, "first.e");
    const CliResult t2e = run_cli({"t2e", directory, first_e});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("c41_asm_same: t2e code=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    const CliResult info = run_cli({"ec-info", "--verbose", first_e});
    std::size_t assembly_count = 0;
    for (std::size_t pos = 0; pos <= info.out.size();) {
        const std::size_t end = info.out.find('\n', pos);
        const std::string_view line(info.out.data() + pos,
                                    (end == std::string::npos
                                         ? info.out.size()
                                         : end) - pos);
        if (line.rfind("assembly\t", 0) == 0) ++assembly_count;
        if (end == std::string::npos) break;
        pos = end + 1;
    }
    if (assembly_count != 2) {
        remove_directory_tree(directory);
        return fail("c41_asm_same: 同名程序集被合并，count=" +
                    std::to_string(assembly_count));
    }
    const std::string text_dir = common::path_join(directory, "text");
    const CliResult e2t = run_cli({"e2t", "--strict", first_e, text_dir});
    if (e2t.code != 0) {
        remove_directory_tree(directory);
        return fail("c41_asm_same: e2t code=" + std::to_string(e2t.code) +
                    " err=" + e2t.err);
    }
    const std::string again_e = common::path_join(directory, "again.e");
    const CliResult again = run_cli({"t2e", text_dir, again_e});
    if (again.code != 0) {
        remove_directory_tree(directory);
        return fail("c41_asm_same: 回环 t2e code=" +
                    std::to_string(again.code) + " err=" + again.err);
    }
    auto first_bytes = common::read_all(first_e);
    auto again_bytes = common::read_all(again_e);
    if (!first_bytes.ok() || !again_bytes.ok() ||
        first_bytes.value() != again_bytes.value()) {
        remove_directory_tree(directory);
        return fail("c41_asm_same: e2t→t2e 未逐字节回环");
    }

    // 同一文件内的多个 `.程序集` 段也必须各自独立。
    const std::string multi_dir = w13b_make_directory();
    if (multi_dir.empty()) {
        remove_directory_tree(directory);
        return fail("c41_asm_same: 第二临时目录失败");
    }
    const std::vector<std::pair<std::string, std::string>> multi_files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"c41asmm\",\"支持库\":[\"krnln\"]}\n"},
        {"代码/00000_multi.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 程序集A\n"
         ".子程序 甲, 整数型\n    返回 (1)\n"
         ".程序集 程序集B\n"
         ".子程序 乙, 整数型\n    返回 (2)\n"},
    };
    status = w13b_write_project(multi_dir, multi_files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        remove_directory_tree(multi_dir);
        return status;
    }
    const std::string multi_e = common::path_join(multi_dir, "first.e");
    const CliResult multi_t2e = run_cli({"t2e", multi_dir, multi_e});
    if (multi_t2e.code != 0) {
        remove_directory_tree(directory);
        remove_directory_tree(multi_dir);
        return fail("c41_asm_same: 同文件 t2e code=" +
                    std::to_string(multi_t2e.code) + " err=" + multi_t2e.err);
    }
    const CliResult multi_info = run_cli({"ec-info", "--verbose", multi_e});
    assembly_count = 0;
    for (std::size_t pos = 0; pos <= multi_info.out.size();) {
        const std::size_t end = multi_info.out.find('\n', pos);
        const std::string_view line(
            multi_info.out.data() + pos,
            (end == std::string::npos ? multi_info.out.size() : end) - pos);
        if (line.rfind("assembly\t", 0) == 0) ++assembly_count;
        if (end == std::string::npos) break;
        pos = end + 1;
    }
    if (assembly_count != 2) {
        remove_directory_tree(directory);
        remove_directory_tree(multi_dir);
        return fail("c41_asm_same: 同文件多程序集 count=" +
                    std::to_string(assembly_count));
    }
    remove_directory_tree(directory);
    remove_directory_tree(multi_dir);
    return {};
}

// C41-1c：e2t 把空名程序集渲染成占位 `程序集`，严格 t2e 必须依据
// `保真.程序集顺序`（空名不出现）恢复为空名，否则记录长度不一致。
Status test_c41_assembly_empty_name_roundtrip() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("c41_asm_empty: 临时目录失败");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"c41asme\",\"支持库\":[\"krnln\"]}\n"},
        {"代码/00000_程序集.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集\n"
         ".子程序 甲, 整数型\n    返回 (1)\n"},
        {"代码/00001_程序集.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集\n"
         ".子程序 乙, 整数型\n    返回 (2)\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string first_e = common::path_join(directory, "first.e");
    const CliResult t2e = run_cli({"t2e", directory, first_e});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("c41_asm_empty: t2e code=" +
                    std::to_string(t2e.code) + " err=" + t2e.err);
    }
    const std::string text_dir = common::path_join(directory, "text");
    const CliResult e2t = run_cli({"e2t", "--strict", first_e, text_dir});
    if (e2t.code != 0) {
        remove_directory_tree(directory);
        return fail("c41_asm_empty: e2t code=" +
                    std::to_string(e2t.code) + " err=" + e2t.err);
    }
    auto config_bytes =
        common::read_all(common::path_join(text_dir, "配置.config.json"));
    if (!config_bytes.ok()) {
        remove_directory_tree(directory);
        return fail("c41_asm_empty: 缺少 e2t 配置");
    }
    const std::string config_text(config_bytes.value().begin(),
                                  config_bytes.value().end());
    // 空名程序集不进入 `程序集顺序`；只检查该数组内部，避免匹配
    // `"程序集"` 程序表键。
    const std::size_t order_key = config_text.find("\"程序集顺序\"");
    if (order_key == std::string::npos) {
        remove_directory_tree(directory);
        return fail("c41_asm_empty: 缺少 程序集顺序");
    }
    const std::size_t order_end = config_text.find(']', order_key);
    if (order_end == std::string::npos ||
        config_text.find("\"程序集\"", order_key) < order_end) {
        remove_directory_tree(directory);
        return fail("c41_asm_empty: 程序集顺序含占位名");
    }
    const std::string again_e = common::path_join(directory, "again.e");
    const CliResult again = run_cli({"t2e", text_dir, again_e});
    if (again.code != 0) {
        remove_directory_tree(directory);
        return fail("c41_asm_empty: 回环 t2e code=" +
                    std::to_string(again.code) + " err=" + again.err);
    }
    auto first_bytes = common::read_all(first_e);
    auto again_bytes = common::read_all(again_e);
    if (!first_bytes.ok() || !again_bytes.ok() ||
        first_bytes.value() != again_bytes.value()) {
        remove_directory_tree(directory);
        return fail("c41_asm_empty: e2t→t2e 未逐字节回环");
    }
    remove_directory_tree(directory);
    return {};
}

// C41-1c：单程序集工程的严格回环保持不变（程序集顺序含真实名）。
Status test_c41_assembly_single_unchanged() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("c41_asm_single: 临时目录失败");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"c41asms\",\"支持库\":[\"krnln\"]}\n"},
        {"代码/00000_程序集1.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 程序集1\n"
         ".子程序 甲, 整数型\n    返回 (1)\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string first_e = common::path_join(directory, "first.e");
    const CliResult t2e = run_cli({"t2e", directory, first_e});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("c41_asm_single: t2e code=" +
                    std::to_string(t2e.code) + " err=" + t2e.err);
    }
    const std::string text_dir = common::path_join(directory, "text");
    const CliResult e2t = run_cli({"e2t", "--strict", first_e, text_dir});
    if (e2t.code != 0) {
        remove_directory_tree(directory);
        return fail("c41_asm_single: e2t code=" +
                    std::to_string(e2t.code) + " err=" + e2t.err);
    }
    auto config_bytes =
        common::read_all(common::path_join(text_dir, "配置.config.json"));
    if (!config_bytes.ok()) {
        remove_directory_tree(directory);
        return fail("c41_asm_single: 缺少 e2t 配置");
    }
    const std::string config_text(config_bytes.value().begin(),
                                  config_bytes.value().end());
    if (config_text.find("\"程序集1\"") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("c41_asm_single: 程序集顺序丢失真实名");
    }
    const std::string again_e = common::path_join(directory, "again.e");
    const CliResult again = run_cli({"t2e", text_dir, again_e});
    if (again.code != 0) {
        remove_directory_tree(directory);
        return fail("c41_asm_single: 回环 t2e code=" +
                    std::to_string(again.code) + " err=" + again.err);
    }
    auto first_bytes = common::read_all(first_e);
    auto again_bytes = common::read_all(again_e);
    if (!first_bytes.ok() || !again_bytes.ok() ||
        first_bytes.value() != again_bytes.value()) {
        remove_directory_tree(directory);
        return fail("c41_asm_single: e2t→t2e 未逐字节回环");
    }
    remove_directory_tree(directory);
    return {};
}

// C41-2：构造“模块私有/公开常量 + 消费者”最小工程。返回模块 .ec 路径与
// 消费者文本工程目录；消费者同时按名引用两个常量。
Status c41_module_const_fixture(std::string& root, std::string& cons_dir) {
    root = w13b_make_directory();
    if (root.empty()) return fail("c41_modconst: 临时目录失败");
    const std::string module_dir = common::path_join(root, "mod");
    cons_dir = common::path_join(root, "cons");
    const std::vector<std::pair<std::string, std::string>> module_files = {
        {"配置.config.json",
         "{\"程序类型\":1000,\"名称\":\"privmod\",\"支持库\":[\"krnln\"]}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 程序集1\n"
         ".常量 私有常量, \"9\"\n"
         ".常量 公开常量, \"5\", 公开\n"
         ".子程序 _启动子程序, 整数型\n"
         "    返回 (0)\n"
         ".子程序 取数, 整数型, 公开\n"
         "    返回 (#私有常量 ＋ #公开常量)\n"},
    };
    Status status = w13b_write_project(module_dir, module_files);
    if (!status.ok()) return status;
    const std::string ec_path = common::path_join(cons_dir, "privmod.ec");
    const CliResult ec = run_cli({"ec", module_dir, ec_path});
    if (ec.code != 0) {
        return fail("c41_modconst: ec code=" + std::to_string(ec.code) +
                    " err=" + ec.err);
    }
    const std::vector<std::pair<std::string, std::string>> consumer_files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"cons\",\"支持库\":[\"krnln\"],"
         "\"模块\":[\"privmod.ec\"]}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 main\n"
         ".子程序 _启动子程序, 整数型\n.局部变量 n, 整数型\n"
         "    n ＝ #公开常量\n"
         "    n ＝ #私有常量\n"
         "    返回 (0)\n"},
    };
    return w13b_write_project(cons_dir, consumer_files);
}

// C41-2：模块私有具名常量不得进入公开面（按名不可见、不写消费者 .e、
// 不写 0x0C）；公开常量行为不变。
Status test_c41_module_private_const_invisible() {
    std::string root;
    std::string cons_dir;
    Status status = c41_module_const_fixture(root, cons_dir);
    if (!status.ok()) {
        remove_directory_tree(root);
        return status;
    }
    const CliResult check = run_cli({"check", cons_dir, "--json"});
    if (check.code != 1 ||
        check.out.find("BIND_NOT_FOUND") == std::string::npos ||
        check.out.find("模块私有常量「私有常量」不可见") ==
            std::string::npos ||
        check.out.find("\"name\": \"公开常量\"") != std::string::npos) {
        remove_directory_tree(root);
        return fail("c41_modconst: check rc=" + std::to_string(check.code) +
                    " out=" + check.out);
    }
    const std::string e_path = common::path_join(root, "cons.e");
    const CliResult t2e = run_cli({"t2e", cons_dir, e_path});
    if (t2e.code != 0) {
        remove_directory_tree(root);
        return fail("c41_modconst: t2e code=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    const CliResult constants = run_cli({"constants", "--verbose", e_path});
    if (constants.code != 0 ||
        constants.out.find("公开常量") == std::string::npos ||
        constants.out.find("私有常量") != std::string::npos) {
        remove_directory_tree(root);
        return fail("c41_modconst: 消费者常量表不符: " + constants.out);
    }
    const CliResult info = run_cli({"ec-info", "--verbose", e_path});
    bool range_ok = false;
    for (std::size_t pos = 0; pos < info.out.size();) {
        const std::size_t end = info.out.find('\n', pos);
        const std::string_view line(
            info.out.data() + pos,
            (end == std::string::npos ? info.out.size() : end) - pos);
        if (line.rfind("module\t", 0) == 0) {
            range_ok = line.find("0x18E") != std::string_view::npos &&
                       line.find(":2") == std::string_view::npos;
            break;
        }
        if (end == std::string::npos) break;
        pos = end + 1;
    }
    if (info.code != 0 || !range_ok) {
        remove_directory_tree(root);
        return fail("c41_modconst: 0x0C 区间仍含私有常量: " + info.out);
    }
    remove_directory_tree(root);
    return {};
}

// C41-2（full）：模块内部引用私有常量仍可编译运行（公开方法返回 9+5）。
Status test_c41_module_private_const_internal_ref() {
    std::string root;
    std::string cons_dir;
    Status status = c41_module_const_fixture(root, cons_dir);
    if (!status.ok()) {
        remove_directory_tree(root);
        return status;
    }
    // 内部引用测试的消费者只调用公开方法 `取数`；显式 `#私有常量`
    // 在消费者侧应报不可见（由 invisible 测试覆盖）。
    const std::vector<std::pair<std::string, std::string>> run_files = {
        {"代码/main.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         "    标准输出 (, 到文本 (取数 ()))\n"
         "    返回 (0)\n"},
    };
    status = w13b_write_project(cons_dir, run_files);
    if (!status.ok()) {
        remove_directory_tree(root);
        return status;
    }
    const std::string exe_path = common::path_join(root, "cons.exe");
    const CliResult built = run_cli({"exe", cons_dir, exe_path});
    if (built.code != 0) {
        remove_directory_tree(root);
        return fail("c41_modconst: exe code=" + std::to_string(built.code) +
                    " err=" + built.err);
    }
    int exit_code = 1;
    std::string output;
    if (auto run = run_process_capture(exe_path, {"probe"}, exit_code,
                                       output);
        !run.ok()) {
        remove_directory_tree(root);
        return run;
    }
    if (exit_code != 0 || output.find("14") == std::string::npos) {
        remove_directory_tree(root);
        return fail("c41_modconst: 运行 exit=" + std::to_string(exit_code) +
                    " out=" + output);
    }
    remove_directory_tree(root);
    return {};
}

// C41-3b：生成“B 模块 + A 消费者模块”最小工程并通过 `ecxx ec` 提升。
// continue_public=false 时 A 只保留自身公开面；true 时提升 B 的全部公开类别。
Status c41_promote_fixture(std::string& root, bool continue_public,
                           std::string& a_ec, std::string& a_dir) {
    root = w13b_make_directory();
    if (root.empty()) return fail("c41_promote: 临时目录失败");
    const std::string b_dir = common::path_join(root, "B");
    const std::string b_ec = common::path_join(b_dir, "B.ec");
    const std::vector<std::pair<std::string, std::string>> b_files = {
        {"配置.config.json",
         "{\"程序类型\":1000,\"名称\":\"B\",\"支持库\":[\"krnln\"]}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 main\n"
         ".常量 公开常量, \"5\", 公开\n"
         ".常量 私常量, \"9\"\n"
         ".全局变量 公开全局, 整数型, 公开\n"
         ".全局变量 私全局, 整数型\n"
         ".DLL命令 公开DLL, 整数型, \"kernel32.dll\", \"GetTickCount\", 公开\n"
         ".DLL命令 私DLL, 整数型, \"kernel32.dll\", \"GetCurrentProcessId\"\n"
         ".子程序 公开方法, 整数型, 公开\n"
         "    返回 (#公开常量)\n"
         ".子程序 私方法, 整数型\n"
         "    返回 (#私常量)\n"
         ".子程序 _启动子程序, 整数型\n"
         "    返回 (0)\n"},
        {"代码/00001_公开类.class.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 公开类, 公开\n"
         ".程序集变量 类成员, 整数型\n"
         ".子程序 类方法, 整数型, 公开\n    返回 (11)\n"},
        {"代码/00002_私类.class.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 私类\n"
         ".子程序 私类方法, 整数型, 公开\n    返回 (12)\n"},
        {"自定义类型.e.txt",
         ".版本 2\n\n.数据类型 公开类型, 公开\n.成员 公开成员, 整数型\n"
         ".数据类型 私类型\n.成员 私成员, 整数型\n"},
    };
    Status status = w13b_write_project(b_dir, b_files);
    if (!status.ok()) return status;
    const CliResult b_ec_build = run_cli({"ec", b_dir, b_ec});
    if (b_ec_build.code != 0) {
        return fail("c41_promote: B ec code=" +
                    std::to_string(b_ec_build.code) + " err=" +
                    b_ec_build.err);
    }
    a_dir = common::path_join(root, "A");
    std::string config =
        "{\"程序类型\":1000,\"名称\":\"A\",\"支持库\":[\"krnln\"],"
        "\"模块\":[{\"路径\":\"../B/B.ec\",\"继续公开\":";
    config += continue_public ? "true" : "false";
    config += "}]}\n";
    const std::vector<std::pair<std::string, std::string>> a_files = {
        {"配置.config.json", config},
        {"代码/main.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 main\n"
         ".常量 甲常量, \"6\", 公开\n"
         ".全局变量 甲全局, 整数型, 公开\n"
         ".DLL命令 甲DLL, 整数型, \"kernel32.dll\", \"GetTickCount\", 公开\n"
         ".子程序 甲, 整数型, 公开\n"
         "    返回 (公开方法 () ＋ #甲常量)\n"
         ".子程序 _启动子程序, 整数型\n    返回 (0)\n"},
        {"代码/00001_甲类.class.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 甲类, 公开\n"
         ".程序集变量 甲类成员, 整数型\n"
         ".子程序 甲类方法, 整数型, 公开\n    返回 (13)\n"},
        {"自定义类型.e.txt",
         ".版本 2\n\n.数据类型 甲类型, 公开\n.成员 甲成员, 整数型\n"},
    };
    status = w13b_write_project(a_dir, a_files);
    if (!status.ok()) return status;
    const std::string a_e = common::path_join(a_dir, "A.e");
    const CliResult t2e = run_cli({"t2e", a_dir, a_e});
    if (t2e.code != 0) {
        return fail("c41_promote: A t2e code=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    a_ec = common::path_join(root, "A.ec");
    const CliResult ec = run_cli({"ec", a_e, a_ec});
    if (ec.code != 0) {
        return fail("c41_promote: A ec code=" + std::to_string(ec.code) +
                    " err=" + ec.err);
    }
    return {};
}

Status test_c41_promote_no_marker() {
    std::string root;
    std::string a_ec;
    std::string a_dir;
    if (auto status = c41_promote_fixture(root, false, a_ec, a_dir);
        !status.ok()) {
        remove_directory_tree(root);
        return status;
    }
    const CliResult info = run_cli({"ec-info", "--verbose", a_ec});
    remove_directory_tree(root);
    if (info.code != 0) return fail("c41_promote_no: ec-info failed");
    // 无 0x0C bit0：公开面只有 A 自身符号。
    if (info.out.find("classes=1") == std::string::npos ||
        info.out.find("methods=1") == std::string::npos ||
        info.out.find("constants=1") == std::string::npos ||
        info.out.find("globals=1") == std::string::npos ||
        info.out.find("dlls=1") == std::string::npos ||
        info.out.find("types=1") == std::string::npos) {
        return fail("c41_promote_no: 公开面数量不符: " + info.out);
    }
    for (const char* name : {"公开方法", "公开常量", "公开全局", "公开DLL",
                             "公开类型", "公开类"}) {
        if (info.out.find(name) != std::string::npos) {
            return fail(std::string("c41_promote_no: 无标记却出现 ") + name);
        }
    }
    return {};
}

Status test_c41_promote_all_and_tags() {
    std::string root;
    std::string a_ec;
    std::string a_dir;
    if (auto status = c41_promote_fixture(root, true, a_ec, a_dir);
        !status.ok()) {
        remove_directory_tree(root);
        return status;
    }
    const CliResult info = run_cli({"ec-info", "--verbose", a_ec});
    if (info.code != 0) {
        remove_directory_tree(root);
        return fail("c41_promote_all: ec-info failed");
    }
    if (info.out.find("classes=2") == std::string::npos ||
        info.out.find("methods=2") == std::string::npos ||
        info.out.find("constants=2") == std::string::npos ||
        info.out.find("globals=2") == std::string::npos ||
        info.out.find("dlls=2") == std::string::npos ||
        info.out.find("types=2") == std::string::npos) {
        remove_directory_tree(root);
        return fail("c41_promote_all: 公开面数量不符: " + info.out);
    }
    for (const char* name : {"公开方法", "公开常量", "公开全局", "公开DLL",
                             "公开类型", "公开类", "类方法"}) {
        if (info.out.find(name) == std::string::npos) {
            remove_directory_tree(root);
            return fail(std::string("c41_promote_all: 缺少 ") + name);
        }
    }
    for (const char* name : {"私方法", "私常量", "私全局", "私DLL", "私类型",
                             "私类", "私类方法", "私成员"}) {
        if (info.out.find(name) != std::string::npos) {
            remove_directory_tree(root);
            return fail(std::string("c41_promote_all: 私有符号泄漏 ") + name);
        }
    }
    const CliResult internal =
        run_cli({"ec-info", "--internal", "--verbose", a_ec});
    if (internal.code != 0 ||
        internal.out.find("public_actions=2") == std::string::npos) {
        remove_directory_tree(root);
        return fail("c41_promote_all: 0x0B 公开类动作数不符");
    }
    // §10.2 TAG 规则：类型→方法→程序集→DLL→常量→全局→类型成员→
    // 参数/局部→类成员；B 的公开符号应在下列 TAG 上。
    for (const char* tag : {"0x41000001", "0x04000003", "0x49000009",
                            "0x04000006", "0x0A00000B", "0x1800000D",
                            "0x0500000F"}) {
        if (internal.out.find(tag) == std::string::npos) {
            remove_directory_tree(root);
            return fail(std::string("c41_promote_all: 缺少 TAG ") + tag);
        }
    }
    remove_directory_tree(root);
    return {};
}

Status test_c41_promote_recursive() {
    const std::string root = w13b_make_directory();
    if (root.empty()) return fail("c41_promote_rec: 临时目录失败");
    const std::string c_dir = common::path_join(root, "C");
    const std::string c_ec = common::path_join(c_dir, "C.ec");
    Status status = w13b_write_project(
        c_dir,
        {{"配置.config.json",
          "{\"程序类型\":1000,\"名称\":\"C\",\"支持库\":[\"krnln\"]}\n"},
         {"代码/main.static.e.txt",
          ".版本 2\n.支持库 krnln\n.程序集 main\n"
          ".常量 C常量, \"8\", 公开\n"
          ".子程序 _启动子程序, 整数型\n    返回 (0)\n"
          ".子程序 C方法, 整数型, 公开\n    返回 (#C常量)\n"}});
    if (!status.ok()) {
        remove_directory_tree(root);
        return status;
    }
    if (auto ec = run_cli({"ec", c_dir, c_ec}); ec.code != 0) {
        remove_directory_tree(root);
        return fail("c41_promote_rec: C ec failed: " + ec.err);
    }
    const std::string b_dir = common::path_join(root, "B");
    status = w13b_write_project(
        b_dir,
        {{"配置.config.json",
          "{\"程序类型\":1000,\"名称\":\"B\",\"支持库\":[\"krnln\"],"
          "\"模块\":[{\"路径\":\"../C/C.ec\",\"继续公开\":true}]}\n"},
         {"代码/main.static.e.txt",
          ".版本 2\n.支持库 krnln\n.程序集 main\n"
          ".常量 B常量, \"9\", 公开\n"
          ".子程序 B方法, 整数型, 公开\n    返回 (#B常量)\n"
          ".子程序 _启动子程序, 整数型\n    返回 (0)\n"}});
    if (!status.ok()) {
        remove_directory_tree(root);
        return status;
    }
    const std::string b_e = common::path_join(b_dir, "B.e");
    const std::string b_ec = common::path_join(root, "B.ec");
    if (auto t2e = run_cli({"t2e", b_dir, b_e}); t2e.code != 0) {
        remove_directory_tree(root);
        return fail("c41_promote_rec: B t2e failed: " + t2e.err);
    }
    if (auto ec = run_cli({"ec", b_e, b_ec}); ec.code != 0) {
        remove_directory_tree(root);
        return fail("c41_promote_rec: B ec failed: " + ec.err);
    }
    const std::string a_dir = common::path_join(root, "A");
    status = w13b_write_project(
        a_dir,
        {{"配置.config.json",
          "{\"程序类型\":1000,\"名称\":\"A\",\"支持库\":[\"krnln\"],"
          "\"模块\":[{\"路径\":\"../B.ec\",\"继续公开\":true}]}\n"},
         {"代码/main.static.e.txt",
          ".版本 2\n.支持库 krnln\n.程序集 main\n"
          ".子程序 A方法, 整数型, 公开\n    返回 (B方法 ())\n"
          ".子程序 _启动子程序, 整数型\n    返回 (0)\n"}});
    if (!status.ok()) {
        remove_directory_tree(root);
        return status;
    }
    const std::string a_e = common::path_join(a_dir, "A.e");
    const std::string a_ec = common::path_join(root, "A.ec");
    if (auto t2e = run_cli({"t2e", a_dir, a_e}); t2e.code != 0) {
        remove_directory_tree(root);
        return fail("c41_promote_rec: A t2e failed: " + t2e.err);
    }
    if (auto ec = run_cli({"ec", a_e, a_ec}); ec.code != 0) {
        remove_directory_tree(root);
        return fail("c41_promote_rec: A ec failed: " + ec.err);
    }
    const CliResult info = run_cli({"ec-info", "--verbose", a_ec});
    remove_directory_tree(root);
    if (info.code != 0 || info.out.find("C常量") == std::string::npos ||
        info.out.find("B常量") == std::string::npos) {
        return fail("c41_promote_rec: 递归公开面缺失: " + info.out);
    }
    return {};
}

Status test_c41_promote_consumer_run() {
    std::string root;
    std::string a_ec;
    std::string a_dir;
    if (auto status = c41_promote_fixture(root, true, a_ec, a_dir);
        !status.ok()) {
        remove_directory_tree(root);
        return status;
    }
    const std::string cons = common::path_join(root, "cons");
    Status status = w13b_write_project(
        cons,
        {{"配置.config.json",
          "{\"程序类型\":1,\"名称\":\"cons\",\"支持库\":[\"krnln\"],"
          "\"模块\":[\"A.ec\"]}\n"},
         {"代码/main.static.e.txt",
          ".版本 2\n.支持库 krnln\n.程序集 main\n"
          ".子程序 _启动子程序, 整数型\n.局部变量 t, 公开类型\n"
          "    标准输出 (, 到文本 (甲 ()) ＋ “|” ＋ 到文本 (公开方法 ())"
          " ＋ “|” ＋ 到文本 (公开全局) ＋ 字符 (10))\n"
          "    返回 (0)\n"}});
    if (!status.ok()) {
        remove_directory_tree(root);
        return status;
    }
    if (auto copy = common::read_all(a_ec); copy.ok()) {
        if (auto write = common::write_all(
                common::path_join(cons, "A.ec"),
                std::span<const std::uint8_t>(copy.value()));
            !write.ok()) {
            remove_directory_tree(root);
            return write;
        }
    } else {
        remove_directory_tree(root);
        return copy.status();
    }
    const std::string exe_path = common::path_join(root, "cons.exe");
    const CliResult built = run_cli({"exe", cons, exe_path});
    if (built.code != 0) {
        remove_directory_tree(root);
        return fail("c41_promote_run: exe code=" +
                    std::to_string(built.code) + " err=" + built.err);
    }
    int exit_code = 1;
    std::string output;
    if (auto run = run_process_capture(exe_path, {"probe"}, exit_code, output);
        !run.ok()) {
        remove_directory_tree(root);
        return run;
    }
    remove_directory_tree(root);
    if (exit_code != 0 || output.find("11|5|0") == std::string::npos) {
        return fail("c41_promote_run: exit=" + std::to_string(exit_code) +
                    " out=" + output);
    }
    return {};
}

// C41-3b（批 43）：A 自身方法体覆盖公开全局、类成员、类方法接收者调用、
// 普通语句调用、公开 DLL 五条提升引用路径。消费者由 ecxx 编译运行，期望
// 甲() = 类成员(4) + 3 + 公开全局(2) + 公开常量(5) = 14，乙() 返回
// GetCurrentProcessId()（非 0）。
Status c41_promote_refs_fixture(std::string& root, std::string& a_ec,
                                std::string& a_dir) {
    root = w13b_make_directory();
    if (root.empty()) return fail("c41_promote_refs: 临时目录失败");
    const std::string b_dir = common::path_join(root, "B2");
    const std::string b_ec = common::path_join(b_dir, "B2.ec");
    const std::vector<std::pair<std::string, std::string>> b_files = {
        {"配置.config.json",
         "{\"程序类型\":1000,\"名称\":\"B2\",\"支持库\":[\"krnln\"]}\n"},
        {"常量.e.txt", ".版本 2\n\n.常量 公开常量, \"5\", 公开\n"},
        {"全局变量.e.txt",
         ".版本 2\n\n.全局变量 公开全局, 整数型, 公开\n"},
        {"代码/00000_main.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 main\n"
         ".DLL命令 公开DLL, 整数型, \"kernel32.dll\", "
         "\"GetCurrentProcessId\", 公开\n"
         ".子程序 公开方法, 整数型, 公开\n    返回 (7)\n"
         ".子程序 _启动子程序, 整数型\n    返回 (0)\n"},
        {"代码/00001_公开类.class.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 公开类, 公开\n"
         ".程序集变量 类成员, 整数型\n"
         ".子程序 置类成员, , 公开\n.参数 值, 整数型\n"
         "    类成员 ＝ 值\n"
         ".子程序 类方法, 整数型, 公开\n    返回 (类成员 ＋ 3)\n"},
    };
    Status status = w13b_write_project(b_dir, b_files);
    if (!status.ok()) return status;
    const CliResult b_ec_build = run_cli({"ec", b_dir, b_ec});
    if (b_ec_build.code != 0) {
        return fail("c41_promote_refs: B2 ec code=" +
                    std::to_string(b_ec_build.code) + " err=" +
                    b_ec_build.err);
    }
    a_dir = common::path_join(root, "A2");
    const std::vector<std::pair<std::string, std::string>> a_files = {
        {"配置.config.json",
         "{\"程序类型\":1000,\"名称\":\"A2\",\"支持库\":[\"krnln\"],"
         "\"模块\":[{\"路径\":\"../B2/B2.ec\",\"继续公开\":true}]}\n"},
        {"代码/00000_main.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 main\n"
         ".子程序 甲, 整数型, 公开\n.局部变量 c, 公开类\n"
         "    c.置类成员 (4)\n"
         "    公开全局 ＝ 2\n"
         "    公开方法 ()\n"
         "    公开DLL ()\n"
         "    返回 (c.类方法 () ＋ 公开全局 ＋ #公开常量)\n"
         ".子程序 乙, 整数型, 公开\n    返回 (公开DLL ())\n"
         ".子程序 _启动子程序, 整数型\n    返回 (0)\n"},
    };
    status = w13b_write_project(a_dir, a_files);
    if (!status.ok()) return status;
    const std::string a_e = common::path_join(a_dir, "A2.e");
    const CliResult t2e = run_cli({"t2e", a_dir, a_e});
    if (t2e.code != 0) {
        return fail("c41_promote_refs: A2 t2e code=" +
                    std::to_string(t2e.code) + " err=" + t2e.err);
    }
    a_ec = common::path_join(root, "A2.ec");
    const CliResult ec = run_cli({"ec", a_e, a_ec});
    if (ec.code != 0) {
        return fail("c41_promote_refs: A2 ec code=" +
                    std::to_string(ec.code) + " err=" + ec.err);
    }
    return {};
}

Status test_c41_promote_member_global_run() {
    std::string root;
    std::string a_ec;
    std::string a_dir;
    if (auto status = c41_promote_refs_fixture(root, a_ec, a_dir);
        !status.ok()) {
        remove_directory_tree(root);
        return status;
    }
    (void)a_dir;
    const std::string cons = common::path_join(root, "cons");
    Status status = w13b_write_project(
        cons,
        {{"配置.config.json",
          "{\"程序类型\":1,\"名称\":\"cons\",\"支持库\":[\"krnln\"],"
          "\"模块\":[\"A2.ec\"]}\n"},
         {"代码/main.static.e.txt",
          ".版本 2\n.支持库 krnln\n.程序集 main\n"
          ".子程序 _启动子程序, 整数型\n"
          "    标准输出 (, 到文本 (甲 ()) ＋ “|” ＋ 到文本 (乙 ())"
          " ＋ “|” ＋ 字符 (10))\n"
          "    返回 (0)\n"}});
    if (!status.ok()) {
        remove_directory_tree(root);
        return status;
    }
    if (auto copy = common::read_all(a_ec); copy.ok()) {
        if (auto write = common::write_all(
                common::path_join(cons, "A2.ec"),
                std::span<const std::uint8_t>(copy.value()));
            !write.ok()) {
            remove_directory_tree(root);
            return write;
        }
    } else {
        remove_directory_tree(root);
        return copy.status();
    }
    const std::string exe_path = common::path_join(root, "cons.exe");
    const CliResult built = run_cli({"exe", cons, exe_path});
    if (built.code != 0) {
        remove_directory_tree(root);
        return fail("c41_promote_refs: exe code=" +
                    std::to_string(built.code) + " err=" + built.err);
    }
    int exit_code = 1;
    std::string output;
    if (auto run = run_process_capture(exe_path, {"probe"}, exit_code, output);
        !run.ok()) {
        remove_directory_tree(root);
        return run;
    }
    remove_directory_tree(root);
    const std::size_t first = output.find('|');
    const std::size_t second =
        first == std::string::npos ? std::string::npos
                                   : output.find('|', first + 1);
    const bool ok = exit_code == 0 && output.rfind("14|", 0) == 0 &&
                    first != std::string::npos &&
                    second != std::string::npos &&
                    output.substr(first + 1, second - first - 1) != "0";
    if (!ok) {
        return fail("c41_promote_refs: exit=" + std::to_string(exit_code) +
                    " out=" + output);
    }
    return {};
}

// C41-3b（批 44）：0x08 初始模块段尾部启动 TAG 必须按依赖 `.ec` 的
// 0x300 library_tail[1] 映射到本次 TAG 空间。批 43 fixture 中 B2 的启动
// 方法 0x04010002 在 A2 里分配到 0x04000002；修复前硬编码写 0x04000005，
// 本用例在修复前会失败。
Status test_c41_promote_initial_tag() {
    std::string root;
    std::string a_ec;
    std::string a_dir;
    if (auto status = c41_promote_refs_fixture(root, a_ec, a_dir);
        !status.ok()) {
        remove_directory_tree(root);
        return status;
    }
    (void)a_dir;
    container::Container parsed;
    if (auto status = parsed.parse_file(a_ec); !status.ok()) {
        remove_directory_tree(root);
        return fail("c41_promote_init: " + status.to_string());
    }
    std::span<const std::uint8_t> init;
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag == 0x08007319u) {
            init = parsed.data(i);
            break;
        }
    }
    remove_directory_tree(root);
    // u16 count=1 + [u32 len=2]"B2" + u32 4 + TAG 0x04000002。
    static constexpr std::uint8_t kExpected[] = {
        0x01, 0x00, 0x02, 0x00, 0x00, 0x00, 0x42, 0x32,
        0x04, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x04};
    if (init.size() != sizeof(kExpected)) {
        return fail("c41_promote_init: 0x08 长度 " +
                    std::to_string(init.size()) + " != " +
                    std::to_string(sizeof(kExpected)));
    }
    for (std::size_t i = 0; i < init.size(); ++i) {
        if (init[i] != kExpected[i]) {
            return fail("c41_promote_init: 0x08 第 " + std::to_string(i) +
                        " 字节 " + std::to_string(init[i]) + " != " +
                        std::to_string(kExpected[i]));
        }
    }
    return {};
}

// C19-4b：文本工程全局变量 `公开` 必须编码为 ECL 实测的 0x100（不是
// 0x200），且 `ecxx ec` 按 0x100 保留公开全局的 name/remark、清空私有。
Status test_r19_text_public_global_flag() {
    constexpr const char* kLabel = "r19_text_public_global_flag";
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail(std::string(kLabel) + ": 临时目录失败");
    Status status = w13b_write_project(
        directory,
        {{"配置.config.json",
          "{\"程序类型\":1000,\"名称\":\"r19pg\",\"支持库\":[\"krnln\"]}\n"},
         {"全局变量.e.txt",
          ".版本 2\r\n\r\n.全局变量 g_pub, 整数型, 公开, , 公开备注\r\n"
          ".全局变量 g_priv, 整数型, , 私有备注\r\n"},
         {"代码/程序集1.static.e.txt",
          ".版本 2\r\n.支持库 krnln\r\n.程序集 程序集1\r\n"
          ".子程序 _启动子程序, 整数型\r\n    返回 (0)\r\n"
          ".子程序 取值, 整数型, 公开\r\n    返回 (g_pub)\r\n"}});
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    do {
        text::ParseTxtOptions options;
        auto parsed = text::parse_txt(directory, options);
        if (!parsed.ok()) {
            status = fail(std::string(kLabel) + ": parse_txt: " +
                          parsed.status().to_string());
            break;
        }
        const ast::Program& program = parsed.value().program;
        const ast::VarDecl* pub = nullptr;
        const ast::VarDecl* priv = nullptr;
        for (std::uint32_t i = 0; i < program.globals.count; ++i) {
            const ast::VarDecl& var = program.vars[program.globals.begin + i];
            const std::string_view name = ast::string_at(program, var.name);
            if (name == "g_pub") pub = &var;
            if (name == "g_priv") priv = &var;
        }
        if (pub == nullptr || priv == nullptr) {
            status = fail(std::string(kLabel) + ": 未找到全局变量");
            break;
        }
        if (pub->flags != 0x100u || priv->flags != 0u) {
            status = fail(std::string(kLabel) + ": parse_txt flags 公开=" +
                          std::to_string(pub->flags) + " 私有=" +
                          std::to_string(priv->flags) + "（期望 256/0）");
            break;
        }

        const std::string output =
            common::path_join(directory, "r19pg.ec");
        auto result = run_cli({"ec", directory, output});
        if (result.code != 0) {
            status = fail(std::string(kLabel) + ": ec code=" +
                          std::to_string(result.code) + " out=" + result.out +
                          " err=" + result.err);
            break;
        }
        container::Container container;
        if (auto read = container.parse_file(output); !read.ok()) {
            status = fail(std::string(kLabel) + ": " + read.to_string());
            break;
        }
        std::size_t program_index = container.segment_count();
        for (std::size_t i = 0; i < container.segment_count(); ++i) {
            if (container.segments()[i].type_tag ==
                model::kProgramSegmentTypeTag) {
                program_index = i;
                break;
            }
        }
        if (program_index == container.segment_count()) {
            status = fail(std::string(kLabel) + ": .ec 缺少 0x300");
            break;
        }
        auto model = model::ProgramSegment::parse(
            container.data(program_index));
        if (!model.ok()) {
            status = fail(std::string(kLabel) + ": .ec 0x300: " +
                          model.status().to_string());
            break;
        }
        const model::GlobalVar* pub_out = nullptr;
        const model::GlobalVar* priv_out = nullptr;
        if (model.value().globals.size() != 2) {
            status = fail(std::string(kLabel) + ": .ec 全局数量 " +
                          std::to_string(model.value().globals.size()));
            break;
        }
        for (const model::GlobalVar& global : model.value().globals) {
            if (global.name == "g_pub") pub_out = &global;
            if (global.name.empty()) priv_out = &global;
        }
        if (pub_out == nullptr || priv_out == nullptr) {
            status = fail(std::string(kLabel) + ": .ec 全局变量缺失");
            break;
        }
        if (pub_out->name != "g_pub" || pub_out->remark != "公开备注") {
            status = fail(std::string(kLabel) + ": 公开全局被清空 name=" +
                          pub_out->name + " remark=" + pub_out->remark);
            break;
        }
        if (!priv_out->name.empty() || !priv_out->remark.empty()) {
            status = fail(std::string(kLabel) + ": 私有全局未清空 name=" +
                          priv_out->name + " remark=" + priv_out->remark);
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// ---------- ECL 10123：外部调用类私有方法（2026-11-27） ----------
// 类程序集中未标 `公开` 的方法只允许本程序集内调用；其它程序集（含经
// 接收者的 c.方法()）必须报 ECL_10123。文本 check、`.e` check 与 exe 三
// 条通路都要命中；同类内部调用与 公开 方法放行。
Status test_class_visibility_10123() {
    const std::string root = w13b_repo_root();
    const std::string priv =
        common::path_join(root, "tests/fixtures/class-visibility/priv");
    const std::string ok =
        common::path_join(root, "tests/fixtures/class-visibility/ok");
    const std::string norecv =
        common::path_join(root, "tests/fixtures/class-visibility/norecv");
    if (!common::path_exists(priv) || !common::path_exists(ok) ||
        !common::path_exists(norecv)) {
        return fail("class_visibility: 缺少 fixture "
                    "tests/fixtures/class-visibility");
    }
    const char* const kMessage =
        "错误(10123): 指定方法“取值”未被公开，不能在外部被调用。";

    // 1) 文本工程：外部调用类私有方法必须报 10123 且文案完整。
    const CliResult priv_check = run_cli({"check", w13b_absolute(priv)});
    if (priv_check.code != 1 ||
        priv_check.out.find("ECL_10123") == std::string::npos ||
        priv_check.out.find(kMessage) == std::string::npos) {
        return fail("class_visibility: priv check rc=" +
                    std::to_string(priv_check.code) + " out=" + priv_check.out);
    }

    // 2) 同类内部调用私有方法 + 外部调用 公开 方法：不得误报。
    const CliResult ok_check = run_cli({"check", w13b_absolute(ok)});
    if (ok_check.code != 0 ||
        ok_check.out.find("ECL_10123") != std::string::npos ||
        ok_check.out.find("errors=0") == std::string::npos) {
        return fail("class_visibility: ok check rc=" +
                    std::to_string(ok_check.code) + " out=" + ok_check.out);
    }

    // 3) 无接收者的跨程序集类方法调用：ECL 报 10002（tmp/clsvis-norecv
    // 实测），不是 10123；10123 只在显式接收者 c.M() 上成立。
    const CliResult norecv_check = run_cli({"check", w13b_absolute(norecv)});
    if (norecv_check.code != 1 ||
        norecv_check.out.find("ECL_10002") == std::string::npos ||
        norecv_check.out.find("ECL_10123") != std::string::npos) {
        return fail("class_visibility: norecv check rc=" +
                    std::to_string(norecv_check.code) + " out=" +
                    norecv_check.out);
    }

    // 4) `.e` 形态：t2e 生成后 check 仍报 10123，exe 失败且无产物。
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("class_visibility: 临时目录失败");
    const std::string e_path = common::path_join(directory, "classvis.e");
    const CliResult t2e =
        run_cli({"t2e", w13b_absolute(priv), w13b_absolute(e_path)});
    if (t2e.code != 0 || !common::path_exists(e_path)) {
        remove_directory_tree(directory);
        return fail("class_visibility: t2e rc=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    const CliResult e_check =
        run_cli({"check", w13b_absolute(e_path)});
    const std::string exe_path = common::path_join(directory, "classvis.exe");
    const CliResult e_exe = run_cli(
        {"exe", "--static", w13b_absolute(e_path), w13b_absolute(exe_path)});
    const bool exe_artifact = common::path_exists(exe_path);
    remove_directory_tree(directory);
    if (e_check.code != 1 ||
        e_check.out.find("ECL_10123") == std::string::npos ||
        e_check.out.find(kMessage) == std::string::npos) {
        return fail("class_visibility: .e check rc=" +
                    std::to_string(e_check.code) + " out=" + e_check.out);
    }
    if (e_exe.code == 0 || exe_artifact ||
        (e_exe.out + e_exe.err).find("ECL_10123") == std::string::npos) {
        return fail("class_visibility: .e exe rc=" +
                    std::to_string(e_exe.code) + " artifact=" +
                    (exe_artifact ? "yes" : "no") + " err=" + e_exe.err);
    }
    return {};
}

// 非严格 e2t 序号名：无名声明按（类别, 作用域）补名，声明与引用同名；
// 严格 e2t 必须保持 `__E2TMP_<TAG>` / `@SENTINEL` 不变。
Status test_w13_synthetic_names() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const auto add_var = [&program](std::uint32_t tag, ast::StringId name,
                                    std::uint32_t type) {
        ast::VarDecl decl;
        decl.tag = tag;
        decl.name = name;
        decl.type = type;
        program.vars.push_back(decl);
        return static_cast<std::uint32_t>(program.vars.size() - 1);
    };
    const ast::StringId empty = 0;
    const ast::StringId local_name = builder.intern("局部变量1");
    const std::uint32_t param = add_var(0x25000001u, empty, 0x80000301u);
    const std::uint32_t local = add_var(0x25000002u, empty, 0x80000301u);
    const std::uint32_t local_existing =
        add_var(0x25000003u, local_name, 0x80000301u);
    const std::uint32_t member = add_var(0x15000001u, empty, 0x80000301u);
    const std::uint32_t type_member = add_var(0x35000001u, empty, 0x80000301u);
    const std::uint32_t global = add_var(0x05000001u, empty, 0x80000301u);
    const std::uint32_t dll_param = add_var(0x0F000002u, empty, 0x80000301u);
    program.globals = {global, 1};

    const ast::RefId ref_param =
        w13_add_ref(builder, ast::RefKind::Variable, 0x25000001u, "");
    const ast::RefId ref_local =
        w13_add_ref(builder, ast::RefKind::Variable, 0x25000002u, "");
    const ast::StmtId stmts[] = {
        w13_assign(builder, w13_ref_expr(builder, ref_param),
                   w13_ref_expr(builder, ref_local)),
        w13_assign(builder, w13_ref_expr(builder, ref_local),
                   w13_ref_expr(builder, ref_param)),
    };
    ast::Method method;
    method.tag = 0x04000001u;
    method.owner = 0x09010001u;
    method.ret_type = 0x80000301u;
    method.params = {param, 1};
    method.locals = {local, local_existing - local + 1};
    method.body = w13_root_block(builder, stmts);
    program.methods.push_back(method);

    ast::Assembly assembly;
    assembly.tag = 0x09010001u;
    assembly.members = {member, 1};
    assembly.methods = {0, 1};
    program.assemblies.push_back(assembly);

    ast::TypeDecl type;
    type.tag = 0x41000001u;
    type.members = {type_member, 1};
    program.types.push_back(type);

    ast::DllDecl dll;
    dll.tag = 0x0F000001u;
    dll.ret_type = 0x80000301u;
    dll.params = {dll_param, 1};
    program.dlls.push_back(dll);

    ast::ConstDecl constant;
    constant.tag = 0x18000001u;
    constant.kind = ast::LitKind::Int;
    constant.value = 7;
    program.consts.push_back(constant);

    model::ProgramSegment model;
    model::Assembly model_assembly;
    model_assembly.tag = 0x09010001u;
    model_assembly.method_tags = {0x04000001u};
    model_assembly.members.vars.push_back(model::Variable{
        0x15000001u, 0x80000301u, 0, 0, {}, "", "", {}, 0, 0, 0});
    model.assemblies.push_back(model_assembly);
    model::Method model_method;
    model_method.tag = 0x04000001u;
    model_method.owner = 0x09010001u;
    model_method.return_type = 0x80000301u;
    model_method.params.vars.push_back(model::Variable{
        0x25000001u, 0x80000301u, 0, 0, {}, "", "", {}, 0, 0, 0});
    model_method.locals.vars.push_back(model::Variable{
        0x25000002u, 0x80000301u, 0, 0, {}, "", "", {}, 0, 0, 0});
    model_method.locals.vars.push_back(model::Variable{
        0x25000003u, 0x80000301u, 0, 0, {}, "局部变量1", "", {}, 0, 0, 0});
    model.methods.push_back(model_method);
    model::TypeDecl model_type;
    model_type.tag = 0x41000001u;
    model_type.members.vars.push_back(model::Variable{
        0x35000001u, 0x80000301u, 0, 0, {}, "", "", {}, 0, 0, 0});
    model.types.push_back(model_type);
    model::DllCommand model_dll;
    model_dll.tag = 0x0F000001u;
    model_dll.return_type = 0x80000301u;
    model_dll.params.vars.push_back(model::Variable{
        0x0F000002u, 0x80000301u, 0, 0, {}, "", "", {}, 0, 0, 0});
    model.dlls.push_back(model_dll);
    model::GlobalVar model_global;
    model_global.tag = 0x05000001u;
    model_global.type_code = 0x80000301u;
    model.globals.push_back(model_global);

    model::ResourceSegment resource;
    text::EmitTxtOptions options;
    auto generated =
        text::emit_txt(program, model, resource, options);
    if (!generated.ok()) {
        return fail("synthetic_names: emit_txt: " +
                    generated.status().to_string());
    }
    const text::TextProject& project = generated.value();
    const text::TextFile* code =
        w13_find_file(project, "代码/程序集1.static.e.txt");
    if (code == nullptr) return fail("synthetic_names: 代码文件缺失");
    const std::string_view code_text = w13_file_text(*code);
    const std::pair<std::string_view, std::string_view> expected[] = {
        {".程序集 程序集1\r\n", "程序集名"},
        {".程序集变量 程序集变量1", "程序集变量"},
        {".子程序 子程序1", "方法"},
        {".参数 参数1", "参数"},
        {".局部变量 局部变量1", "已有局部名保留"},
        {".局部变量 局部变量2", "无名局部去重补名"},
        {"    参数1 ＝ 局部变量2\r\n", "引用同名"},
    };
    for (const auto& [needle, what] : expected) {
        if (auto status = w13_expect_contains(code_text, needle, what);
            !status.ok()) {
            return status;
        }
    }
    const text::TextFile* globals = w13_find_file(project, "全局变量.e.txt");
    if (globals == nullptr) return fail("synthetic_names: 全局变量文件缺失");
    if (auto status = w13_expect_contains(w13_file_text(*globals),
                                          ".全局变量 全局变量1", "全局变量");
        !status.ok()) {
        return status;
    }
    const text::TextFile* types = w13_find_file(project, "自定义类型.e.txt");
    if (types == nullptr) return fail("synthetic_names: 自定义类型文件缺失");
    const std::string_view types_text = w13_file_text(*types);
    if (auto status = w13_expect_contains(types_text, ".数据类型 数据结构1",
                                          "数据类型");
        !status.ok()) {
        return status;
    }
    if (auto status =
            w13_expect_contains(types_text, ".成员 成员1", "类型成员");
        !status.ok()) {
        return status;
    }
    const text::TextFile* dlls = w13_find_file(project, "DLL.e.txt");
    if (dlls == nullptr) return fail("synthetic_names: DLL 文件缺失");
    const std::string_view dll_text = w13_file_text(*dlls);
    if (auto status =
            w13_expect_contains(dll_text, ".DLL命令 DLL命令1", "DLL 命令");
        !status.ok()) {
        return status;
    }
    if (auto status = w13_expect_contains(dll_text, ".参数 参数1", "DLL 参数");
        !status.ok()) {
        return status;
    }
    const text::TextFile* constants = w13_find_file(project, "常量.e.txt");
    if (constants == nullptr) return fail("synthetic_names: 常量文件缺失");
    if (auto status = w13_expect_contains(w13_file_text(*constants),
                                          ".常量 常量1, \"7\"", "常量");
        !status.ok()) {
        return status;
    }

    // 严格 e2t 不变：TAG 占位名 + @SENTINEL，程序集名回退 “程序集”。
    text::EmitTxtOptions strict_options = options;
    strict_options.strict = true;
    auto strict = text::emit_txt(program, model, resource, strict_options);
    if (!strict.ok()) {
        return fail("synthetic_names: strict emit_txt: " +
                    strict.status().to_string());
    }
    const text::TextFile* strict_code =
        w13_find_file(strict.value(), "代码/00000_程序集.static.e.txt");
    if (strict_code == nullptr) {
        return fail("synthetic_names: strict 代码文件缺失");
    }
    const std::string_view strict_text = w13_file_text(*strict_code);
    if (auto status = w13_expect_contains(strict_text,
                                          ".子程序 __E2TMP_04000001",
                                          "严格方法占位名");
        !status.ok()) {
        return status;
    }
    if (auto status = w13_expect_contains(strict_text,
                                          ".局部变量 __E2TMP_25000002",
                                          "严格局部占位名");
        !status.ok()) {
        return status;
    }
    const text::TextFile* strict_constants =
        w13_find_file(strict.value(), "常量.e.txt");
    if (strict_constants == nullptr) {
        return fail("synthetic_names: strict 常量文件缺失");
    }
    if (auto status = w13_expect_contains(w13_file_text(*strict_constants),
                                          "@SENTINEL:18000001",
                                          "严格匿名常量");
        !status.ok()) {
        return status;
    }
    return {};
}

// ---------- B104：方法体内空行 ↔ IDE 19B 空语句（Empty） ----------
//
// 官方 IDE 保存的 `.e` 把方法体内的每个空行编码成一条 19B 空语句
// （`6A 00000000 FFFF … 3601`）；方法之间/文件头尾的空行只是排版，不产生
// 语句。`ecxx e2t` 非严格模式把 Empty 渲染成空行，因此 t2e 必须把方法体内
// 的空行还原成 Empty，才能与 IDE 的 seg0/seg5 对齐（证据见
// docs/reference/ide-source-form.md）。

namespace {

Status blank_collect_kinds(const ast::Program& program, ast::StmtId body,
                           std::vector<ast::StmtKind>& out) {
    const ast::Stmt* block = ast::stmt_at(program, body);
    if (block == nullptr || block->kind != ast::StmtKind::Block) {
        return fail("blank_line: 方法体不是 Block");
    }
    out.clear();
    for (std::uint32_t i = 0; i < block->kids.count; ++i) {
        const ast::Stmt* stmt = ast::stmt_at(
            program, program.arena.stmt_children[block->kids.begin + i]);
        if (stmt == nullptr) return fail("blank_line: 语句缺失");
        out.push_back(stmt->kind);
    }
    return {};
}

// 读取 .e 的六个方法段长度（按方法顺序）。
Status blank_load_sixseg(
    const std::string& e_path,
    std::vector<std::array<std::uint32_t, 6>>& sizes) {
    container::Container parsed;
    if (auto status = parsed.parse_file(e_path); !status.ok()) {
        return fail("blank_line: 容器解析失败: " + status.to_string());
    }
    std::size_t program_index = parsed.segment_count();
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag ==
            model::kProgramSegmentTypeTag) {
            program_index = i;
        }
    }
    if (program_index == parsed.segment_count()) {
        return fail("blank_line: .e 缺少程序段");
    }
    auto model = model::ProgramSegment::parse(parsed.data(program_index));
    if (!model.ok()) {
        return fail("blank_line: 程序段解析失败: " + model.status().to_string());
    }
    sizes.clear();
    for (const model::Method& method : model.value().methods) {
        std::array<std::uint32_t, 6> item{};
        for (std::size_t i = 0; i < 6; ++i) {
            item[i] = static_cast<std::uint32_t>(
                method.sections.data[i].size());
        }
        sizes.push_back(item);
    }
    return {};
}

// 读取 .e 每个方法的六段原始字节（用于断言 seg0 锚点与 seg5 尾部）。
Status blank_load_method_segments(
    const std::string& e_path,
    std::vector<std::array<std::vector<std::uint8_t>, 6>>& out) {
    container::Container parsed;
    if (auto status = parsed.parse_file(e_path); !status.ok()) {
        return fail("blank_line: 容器解析失败: " + status.to_string());
    }
    std::size_t program_index = parsed.segment_count();
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag ==
            model::kProgramSegmentTypeTag) {
            program_index = i;
        }
    }
    if (program_index == parsed.segment_count()) {
        return fail("blank_line: .e 缺少程序段");
    }
    auto parsed_model = model::ProgramSegment::parse(
        parsed.data(program_index));
    if (!parsed_model.ok()) {
        return fail("blank_line: 程序段解析失败: " +
                    parsed_model.status().to_string());
    }
    out.clear();
    for (const model::Method& method : parsed_model.value().methods) {
        out.push_back(method.sections.data);
    }
    return {};
}

std::uint32_t blank_u32_at(const std::vector<std::uint8_t>& bytes,
                           std::size_t at) {
    return static_cast<std::uint32_t>(bytes[at]) |
           (static_cast<std::uint32_t>(bytes[at + 1]) << 8) |
           (static_cast<std::uint32_t>(bytes[at + 2]) << 16) |
           (static_cast<std::uint32_t>(bytes[at + 3]) << 24);
}

const std::array<std::uint8_t, 19> kBlankEmpty19 = {
    0x6A, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x01};

bool blank_ends_with_empty19(const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() < kBlankEmpty19.size()) return false;
    const std::size_t at = bytes.size() - kBlankEmpty19.size();
    return std::equal(kBlankEmpty19.begin(), kBlankEmpty19.end(),
                      bytes.begin() + static_cast<std::ptrdiff_t>(at));
}

Status blank_read_utf8_text(const std::string& path, std::string& out) {
    auto bytes = common::read_all(path);
    if (!bytes.ok()) {
        return fail("blank_line: 读取输出失败 " + path);
    }
    const auto& data = bytes.value();
    std::size_t offset = 0;
    if (data.size() >= 3 && data[0] == 0xEF && data[1] == 0xBB &&
        data[2] == 0xBF) {
        offset = 3;
    }
    out.assign(reinterpret_cast<const char*>(data.data() + offset),
               data.size() - offset);
    return {};
}

Status blank_method_kinds(const std::string& directory,
                          std::vector<std::vector<ast::StmtKind>>& out) {
    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    if (!parsed.ok()) {
        return fail("blank_line: parse_txt(" + directory + ") 失败: " +
                    parsed.status().to_string());
    }
    out.clear();
    for (const ast::Method& method : parsed.value().program.methods) {
        std::vector<ast::StmtKind> kinds;
        if (auto status = blank_collect_kinds(parsed.value().program,
                                              method.body, kinds);
            !status.ok()) {
            return status;
        }
        out.push_back(std::move(kinds));
    }
    return {};
}

}  // namespace

Status test_blank_line_empty_ast() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("blank_line: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", "{\"程序类型\":1,\"名称\":\"blank\"}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.程序集 main\n"
         "\n"  // 文件头空行：不属于任何方法，不产生 Empty
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 x, 整数型\n"
         "\n"
         "    x ＝ 1\n"
         "\n"
         "    ' c\n"
         "\n"
         "    .如果真 (x ＞ 0)\n"
         "        x ＝ 2\n"
         "\n"
         "    .如果真结束\n"
         "\n"
         "    返回 (0)\n"
         "\n"
         ".子程序 after, 整数型\n"
         "\n"
         "    返回 (0)\n"
         "\n"
         "\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    remove_directory_tree(directory);
    if (!parsed.ok()) {
        return fail("blank_line: parse_txt 失败: " +
                    parsed.status().to_string());
    }
    const ast::Program& program = parsed.value().program;
    if (program.methods.size() != 2) {
        return fail("blank_line: 方法数=" +
                    std::to_string(program.methods.size()));
    }
    std::vector<ast::StmtKind> kinds;
    if (auto s = blank_collect_kinds(program, program.methods[0].body, kinds);
        !s.ok()) {
        return s;
    }
    const std::vector<ast::StmtKind> expected = {
        ast::StmtKind::Empty,    ast::StmtKind::Assign,
        ast::StmtKind::Empty,    ast::StmtKind::Comment,
        ast::StmtKind::Empty,    ast::StmtKind::IfTrue,
        ast::StmtKind::Empty,    ast::StmtKind::Return,
    };
    if (kinds != expected) {
        return fail("blank_line: 主方法语句序列不符（期望 8 项，含注释前/"
                    "块前后各 1 个 Empty）");
    }
    // `.如果真` 体内尾部空行也是 Empty：按语句范围的语义递归统计
    // （kids 对 If/IfTrue 是条件表达式，不能当语句 id 走）。
    const ast::Stmt* root = ast::stmt_at(program, program.methods[0].body);
    std::size_t empties = 0;
    std::vector<ast::Range> stack{root->kids};
    while (!stack.empty()) {
        const ast::Range range = stack.back();
        stack.pop_back();
        for (std::uint32_t i = 0; i < range.count; ++i) {
            const ast::Stmt* stmt = ast::stmt_at(
                program, program.arena.stmt_children[range.begin + i]);
            if (stmt == nullptr) continue;
            if (stmt->kind == ast::StmtKind::Empty) ++empties;
            switch (stmt->kind) {
                case ast::StmtKind::Block:
                    stack.push_back(stmt->kids);
                    break;
                case ast::StmtKind::If:
                case ast::StmtKind::IfTrue:
                case ast::StmtKind::Judge:
                    if (stmt->kids2.count != 0) stack.push_back(stmt->kids2);
                    if (stmt->kids3.count != 0) stack.push_back(stmt->kids3);
                    break;
                case ast::StmtKind::Loop:
                    if (stmt->kids2.count != 0) stack.push_back(stmt->kids2);
                    break;
                default:
                    break;
            }
        }
    }
    if (empties != 5) {
        return fail("blank_line: 主方法 Empty=" + std::to_string(empties) +
                    "，期望 5（顶层 4 + 块内 1）");
    }
    std::vector<ast::StmtKind> after_kinds;
    if (auto s = blank_collect_kinds(program, program.methods[1].body,
                                     after_kinds);
        !s.ok()) {
        return s;
    }
    // after 方法：声明后空行 1 个 Empty；文件尾（end == lines.size()）不再
    // 裁掉尾部空行，返回后的 2 个空行也各是 1 个 Empty。
    const std::vector<ast::StmtKind> expected_after = {
        ast::StmtKind::Empty,  ast::StmtKind::Return,
        ast::StmtKind::Empty,  ast::StmtKind::Empty,
    };
    if (after_kinds != expected_after) {
        return fail("blank_line: after 方法应为 [Empty, Return, Empty, Empty]");
    }
    return {};
}

Status test_blank_line_empty_sixseg() {
    const auto build = [](const std::string& directory, bool with_blanks)
        -> Status {
        std::string body;
        body += ".版本 2\n.程序集 main\n.子程序 _启动子程序, 整数型\n"
                ".局部变量 x, 整数型\n";
        if (with_blanks) body += "\n";
        body += "    x ＝ 1\n";
        if (with_blanks) body += "\n";
        body += "    x ＝ 2\n    ' c\n";
        if (with_blanks) body += "\n";
        body += "    返回 (0)\n\n.子程序 after, 整数型\n";
        if (with_blanks) body += "\n";
        body += "    返回 (0)\n";
        if (with_blanks) body += "\n\n";
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", "{\"程序类型\":1,\"名称\":\"blank\"}\n"},
            {"代码/main.static.e.txt", body},
        };
        return w13b_write_project(directory, files);
    };
    const auto compile = [](const std::string& directory,
                            const std::string& e_path) -> Status {
        const CliResult result = run_cli({"t2e", directory, e_path});
        if (result.code != 0) {
            return fail("blank_line: t2e rc=" + std::to_string(result.code) +
                        " err=" + result.err);
        }
        return {};
    };
    const std::string base_dir = w13b_make_directory();
    const std::string blank_dir = w13b_make_directory();
    if (base_dir.empty() || blank_dir.empty()) {
        return fail("blank_line: 无法创建临时目录");
    }
    const std::string base_e =
        w13b_absolute(common::path_join(base_dir, "out.e"));
    const std::string blank_e =
        w13b_absolute(common::path_join(blank_dir, "out.e"));
    Status status = build(base_dir, false);
    if (status.ok()) status = build(blank_dir, true);
    if (status.ok()) status = compile(base_dir, base_e);
    if (status.ok()) status = compile(blank_dir, blank_e);
    std::vector<std::array<std::uint32_t, 6>> base_seg;
    std::vector<std::array<std::uint32_t, 6>> blank_seg;
    if (status.ok()) status = blank_load_sixseg(base_e, base_seg);
    if (status.ok()) status = blank_load_sixseg(blank_e, blank_seg);
    remove_directory_tree(base_dir);
    remove_directory_tree(blank_dir);
    if (!status.ok()) return status;
    if (base_seg.size() != 2 || blank_seg.size() != 2) {
        return fail("blank_line: 方法数不符");
    }
    // _启动子程序：3 个空行 → seg0 +12、seg5 +57；after：声明后 1 个 +
    // 文件尾 2 个空行 → +12/+57（文件尾空行不再被裁掉）。
    const std::array<std::uint32_t, 6>& a = base_seg[0];
    const std::array<std::uint32_t, 6>& b = blank_seg[0];
    if (b[0] != a[0] + 12 || b[5] != a[5] + 57) {
        return fail("blank_line: 主方法六段增量不符 seg0 " +
                    std::to_string(a[0]) + "→" + std::to_string(b[0]) +
                    " seg5 " + std::to_string(a[5]) + "→" +
                    std::to_string(b[5]) + "（期望 +12/+57）");
    }
    const std::array<std::uint32_t, 6>& c = base_seg[1];
    const std::array<std::uint32_t, 6>& d = blank_seg[1];
    if (d[0] != c[0] + 12 || d[5] != c[5] + 57) {
        return fail("blank_line: after 方法六段增量不符（期望 +12/+57）");
    }
    return {};
}

// a) 单方法只有 1 条 Empty（模拟用户报告 1.e）：e2t 文本以方法标题后一个
// 空行（`\r\n\r\n`）结束；t2e 还原 seg0=4/seg5=19 的 19B Empty。
Status test_tail_empty_single_method() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("tail_empty_single: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", "{\"程序类型\":1,\"名称\":\"tail1\"}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.程序集 main\n.子程序 only, 整数型\n\n"},
    };
    Status status = w13b_write_project(directory, files);
    const std::string input_e =
        w13b_absolute(common::path_join(directory, "in.e"));
    if (status.ok()) {
        auto t2e = run_cli({"t2e", directory, input_e});
        if (t2e.code != 0) {
            status = fail("tail_empty_single: t2e rc=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    std::vector<std::array<std::uint32_t, 6>> seg_in;
    if (status.ok()) status = blank_load_sixseg(input_e, seg_in);
    const std::array<std::uint32_t, 6> expect{4, 0, 0, 0, 0, 19};
    if (status.ok() && (seg_in.size() != 1 || seg_in[0] != expect)) {
        status = fail("tail_empty_single: 输入 .e 六段不是 [4,0,0,0,0,19]");
    }
    const std::string text_dir = common::path_join(directory, "txt1");
    std::string code_text;
    if (status.ok()) {
        auto e2t = run_cli({"e2t", input_e, text_dir});
        if (e2t.code != 0) {
            status = fail("tail_empty_single: e2t rc=" +
                          std::to_string(e2t.code) + " err=" + e2t.err);
        } else {
            status = blank_read_utf8_text(
                common::path_join(text_dir, "代码/main.static.e.txt"),
                code_text);
        }
    }
    if (status.ok()) {
        const std::string tail = ".子程序 only, 整数型\r\n\r\n";
        if (code_text.size() < tail.size() ||
            code_text.compare(code_text.size() - tail.size(), tail.size(),
                              tail) != 0) {
            status = fail("tail_empty_single: e2t 代码未以 `\\r\\n\\r\\n` 结尾");
        } else if (code_text.find(".空语句") != std::string::npos) {
            status = fail("tail_empty_single: 非严格 e2t 不应输出 .空语句");
        }
    }
    std::vector<std::vector<ast::StmtKind>> kinds;
    if (status.ok()) status = blank_method_kinds(text_dir, kinds);
    if (status.ok() &&
        (kinds.size() != 1 || kinds[0] !=
             std::vector<ast::StmtKind>{ast::StmtKind::Empty})) {
        status = fail("tail_empty_single: parse_txt 方法体应为 [Empty]");
    }
    const std::string back_e =
        w13b_absolute(common::path_join(directory, "back.e"));
    if (status.ok()) {
        auto t2e = run_cli({"t2e", text_dir, back_e});
        if (t2e.code != 0) {
            status = fail("tail_empty_single: 回环 t2e rc=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    std::vector<std::array<std::uint32_t, 6>> seg_back;
    if (status.ok()) status = blank_load_sixseg(back_e, seg_back);
    if (status.ok() && seg_back != seg_in) {
        status = fail("tail_empty_single: 回环六段不一致");
    }
    const std::string text_dir2 = common::path_join(directory, "txt2");
    std::string code_text2;
    if (status.ok()) {
        auto e2t = run_cli({"e2t", back_e, text_dir2});
        if (e2t.code != 0) {
            status = fail("tail_empty_single: 二次 e2t rc=" +
                          std::to_string(e2t.code) + " err=" + e2t.err);
        } else {
            status = blank_read_utf8_text(
                common::path_join(text_dir2, "代码/main.static.e.txt"),
                code_text2);
        }
    }
    if (status.ok() && code_text2 != code_text) {
        status = fail("tail_empty_single: 两次 e2t 文本不一致");
    }
    remove_directory_tree(directory);
    return status;
}

// b) 多方法：前一方法尾部 1/2 条 Empty + 后方法。t2e 只跳过 1 个方法间
// 分隔空行，其余尾部空行还原为 Empty；e2t→t2e 数量/位置/六段一致。
Status test_tail_empty_multi_method() {
    for (int trailing = 1; trailing <= 2; ++trailing) {
        const std::string directory = w13b_make_directory();
        if (directory.empty()) {
            return fail("tail_empty_multi: 无法创建临时目录");
        }
        std::string body =
            ".版本 2\n.程序集 main\n"
            ".子程序 first, 整数型\n    返回 (0)\n";
        body.append(static_cast<std::size_t>(trailing + 1), '\n');
        body += ".子程序 second, 整数型\n    返回 (0)\n";
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", "{\"程序类型\":1,\"名称\":\"tailm\"}\n"},
            {"代码/main.static.e.txt", body},
        };
        Status status = w13b_write_project(directory, files);
        std::vector<std::vector<ast::StmtKind>> kinds;
        if (status.ok()) status = blank_method_kinds(directory, kinds);
        std::vector<ast::StmtKind> expect_first{ast::StmtKind::Return};
        for (int i = 0; i < trailing; ++i) {
            expect_first.push_back(ast::StmtKind::Empty);
        }
        if (status.ok() &&
            (kinds.size() != 2 || kinds[0] != expect_first ||
             kinds[1] != std::vector<ast::StmtKind>{ast::StmtKind::Return})) {
            status = fail("tail_empty_multi: 输入 AST 尾部 Empty 数不符 n=" +
                          std::to_string(trailing));
        }
        const std::string first_e =
            w13b_absolute(common::path_join(directory, "first.e"));
        if (status.ok()) {
            auto t2e = run_cli({"t2e", directory, first_e});
            if (t2e.code != 0) {
                status = fail("tail_empty_multi: t2e rc=" +
                              std::to_string(t2e.code) + " err=" + t2e.err);
            }
        }
        std::vector<std::array<std::uint32_t, 6>> seg1;
        if (status.ok()) status = blank_load_sixseg(first_e, seg1);
        const std::string text_dir = common::path_join(directory, "txt1");
        std::string code;
        if (status.ok()) {
            auto e2t = run_cli({"e2t", first_e, text_dir});
            if (e2t.code != 0) {
                status = fail("tail_empty_multi: e2t rc=" +
                              std::to_string(e2t.code) + " err=" + e2t.err);
            } else {
                status = blank_read_utf8_text(
                    common::path_join(text_dir, "代码/main.static.e.txt"),
                    code);
            }
        }
        if (status.ok()) {
            std::string pattern = "    返回 (0)\r\n";
            for (int i = 0; i < trailing + 1; ++i) pattern += "\r\n";
            pattern += ".子程序 second, 整数型";
            if (code.find(pattern) == std::string::npos) {
                status = fail("tail_empty_multi: e2t 方法间空行数不符 n=" +
                              std::to_string(trailing));
            }
        }
        std::vector<std::vector<ast::StmtKind>> kinds2;
        if (status.ok()) status = blank_method_kinds(text_dir, kinds2);
        if (status.ok() && kinds2 != kinds) {
            status = fail("tail_empty_multi: 回读 AST 不一致 n=" +
                          std::to_string(trailing));
        }
        const std::string back_e =
            w13b_absolute(common::path_join(directory, "back.e"));
        if (status.ok()) {
            auto t2e = run_cli({"t2e", text_dir, back_e});
            if (t2e.code != 0) {
                status = fail("tail_empty_multi: 回环 t2e rc=" +
                              std::to_string(t2e.code) + " err=" + t2e.err);
            }
        }
        std::vector<std::array<std::uint32_t, 6>> seg2;
        if (status.ok()) status = blank_load_sixseg(back_e, seg2);
        if (status.ok() && seg2 != seg1) {
            status = fail("tail_empty_multi: 回环六段不一致 n=" +
                          std::to_string(trailing));
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    return {};
}

// c) 方法体中间连续 2 个空行 = 连续 2 条 Empty，非严格 e2t/t2e 不再折叠。
Status test_middle_consecutive_empty_roundtrip() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) {
        return fail("middle_consecutive: 无法创建临时目录");
    }
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", "{\"程序类型\":1,\"名称\":\"mid\"}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.程序集 main\n.子程序 mid, 整数型\n"
         ".局部变量 x, 整数型\n"
         "    x ＝ 1\n\n\n    x ＝ 2\n    返回 (0)\n"},
    };
    Status status = w13b_write_project(directory, files);
    const std::vector<ast::StmtKind> expected = {
        ast::StmtKind::Assign, ast::StmtKind::Empty, ast::StmtKind::Empty,
        ast::StmtKind::Assign, ast::StmtKind::Return,
    };
    std::vector<std::vector<ast::StmtKind>> kinds;
    if (status.ok()) status = blank_method_kinds(directory, kinds);
    if (status.ok() && (kinds.size() != 1 || kinds[0] != expected)) {
        status = fail("middle_consecutive: 输入 AST 应为 [Assign,Empty,Empty,"
                      "Assign,Return]");
    }
    const std::string first_e =
        w13b_absolute(common::path_join(directory, "first.e"));
    if (status.ok()) {
        auto t2e = run_cli({"t2e", directory, first_e});
        if (t2e.code != 0) {
            status = fail("middle_consecutive: t2e rc=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    std::vector<std::array<std::uint32_t, 6>> seg1;
    if (status.ok()) status = blank_load_sixseg(first_e, seg1);
    const std::string text_dir = common::path_join(directory, "txt1");
    std::string code;
    if (status.ok()) {
        auto e2t = run_cli({"e2t", first_e, text_dir});
        if (e2t.code != 0) {
            status = fail("middle_consecutive: e2t rc=" +
                          std::to_string(e2t.code) + " err=" + e2t.err);
        } else {
            status = blank_read_utf8_text(
                common::path_join(text_dir, "代码/main.static.e.txt"), code);
        }
    }
    if (status.ok() &&
        code.find("    x ＝ 1\r\n\r\n\r\n    x ＝ 2") == std::string::npos) {
        status = fail("middle_consecutive: e2t 未保留连续 2 个空行");
    }
    const std::string back_e =
        w13b_absolute(common::path_join(directory, "back.e"));
    if (status.ok()) {
        auto t2e = run_cli({"t2e", text_dir, back_e});
        if (t2e.code != 0) {
            status = fail("middle_consecutive: 回环 t2e rc=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    std::vector<std::array<std::uint32_t, 6>> seg2;
    if (status.ok()) status = blank_load_sixseg(back_e, seg2);
    if (status.ok() && seg2 != seg1) {
        status = fail("middle_consecutive: 回环六段不一致");
    }
    remove_directory_tree(directory);
    return status;
}

// e) 方法根尾部条件块补 Empty（2026-12-18）：旧版 e2t 产物形态——方法体以
// `.如果真 … .如果真结束` 结尾且方法根后无空行（条件块作为方法根最后一条
// 语句）。FromTxt 必须补一条方法根 19B Empty 并把锚点登记到 seg0；与显式
// 带方法根空行的等价文本六段完全一致。
Status test_t2e_method_tail_condition_empty() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) {
        return fail("method_tail_cond: 无法创建临时目录");
    }
    const std::string body =
        ".版本 2\n.程序集 main\n"
        ".子程序 条件尾, 整数型\n"
        ".局部变量 x, 整数型\n"
        "    .如果真 (x ＞ 0)\n"
        "        x ＝ 1\n"
        "    .如果真结束\n";
    std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", "{\"程序类型\":1,\"名称\":\"mtail\"}\n"},
        {"代码/main.static.e.txt", body},
    };
    Status status = w13b_write_project(directory, files);
    const std::string tail_e =
        w13b_absolute(common::path_join(directory, "tail.e"));
    if (status.ok()) {
        auto t2e = run_cli({"t2e", directory, tail_e});
        if (t2e.code != 0) {
            status = fail("method_tail_cond: t2e rc=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    std::vector<std::array<std::vector<std::uint8_t>, 6>> tail_segs;
    if (status.ok()) status = blank_load_method_segments(tail_e, tail_segs);
    if (status.ok()) {
        if (tail_segs.size() != 1) {
            status = fail("method_tail_cond: 方法数=" +
                          std::to_string(tail_segs.size()));
        } else {
            const auto& seg0 = tail_segs[0][0];
            const auto& seg5 = tail_segs[0][5];
            if (seg0.size() != 12) {
                status = fail("method_tail_cond: seg0 长度=" +
                              std::to_string(seg0.size()) +
                              "（期望 12：块头 + 块内赋值 + 方法根 Empty）");
            } else if (blank_u32_at(seg0, 0) != 0 ||
                       blank_u32_at(seg0, 8) !=
                           static_cast<std::uint32_t>(seg5.size() - 19)) {
                status = fail("method_tail_cond: seg0 末尾锚点未指向方法根 "
                              "Empty");
            } else if (!blank_ends_with_empty19(seg5)) {
                status = fail("method_tail_cond: 方法根结尾缺少 19B Empty");
            } else if (seg5.size() < 21 || seg5[seg5.size() - 21] != 0x52 ||
                       seg5[seg5.size() - 20] != 0x73) {
                status = fail("method_tail_cond: 19B Empty 未紧接 .如果真结束 "
                              "(52 73)");
            }
        }
    }
    // 等价文本：方法尾显式空行 → parse_block 生成 Empty 语句；六段应一致。
    std::vector<std::array<std::vector<std::uint8_t>, 6>> root_segs;
    if (status.ok()) {
        files[1].second = body + "\n";
        status = w13b_write_project(directory, files);
    }
    const std::string root_e =
        w13b_absolute(common::path_join(directory, "root.e"));
    if (status.ok()) {
        auto t2e = run_cli({"t2e", directory, root_e});
        if (t2e.code != 0) {
            status = fail("method_tail_cond: 显式空行 t2e rc=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    if (status.ok()) status = blank_load_method_segments(root_e, root_segs);
    if (status.ok() && tail_segs != root_segs) {
        status = fail("method_tail_cond: 无条件尾空行与显式空行六段不一致");
    }
    remove_directory_tree(directory);
    return status;
}

// f) FromTxt 空方法体：IDE 要求每个子程序至少一条 19B Empty（原 1.e 的
// `子程序1` 六段 [4,0,0,0,0,19]，seg0=[0]）；FromE (`emit-e`) 字节不变。
Status test_t2e_empty_method_empty() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("empty_method: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", "{\"程序类型\":1,\"名称\":\"empty\"}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.程序集 main\n.子程序 空, 整数型\n"},
    };
    Status status = w13b_write_project(directory, files);
    const std::string empty_e =
        w13b_absolute(common::path_join(directory, "empty.e"));
    if (status.ok()) {
        auto t2e = run_cli({"t2e", directory, empty_e});
        if (t2e.code != 0) {
            status = fail("empty_method: t2e rc=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    std::vector<std::array<std::vector<std::uint8_t>, 6>> segs;
    if (status.ok()) status = blank_load_method_segments(empty_e, segs);
    if (status.ok()) {
        if (segs.size() != 1) {
            status = fail("empty_method: 方法数=" +
                          std::to_string(segs.size()));
        } else {
            const auto& seg0 = segs[0][0];
            const auto& seg5 = segs[0][5];
            const std::array<std::size_t, 6> sizes = {
                seg0.size(), segs[0][1].size(), segs[0][2].size(),
                segs[0][3].size(), segs[0][4].size(), seg5.size()};
            const std::array<std::size_t, 6> expected = {4, 0, 0, 0, 0, 19};
            if (sizes != expected) {
                status = fail("empty_method: 六段长度不符（期望 [4,0,0,0,0,19]）");
            } else if (blank_u32_at(seg0, 0) != 0) {
                status = fail("empty_method: seg0 应为 [0]");
            } else if (seg5 != std::vector<std::uint8_t>(
                                   kBlankEmpty19.begin(), kBlankEmpty19.end())) {
                status = fail("empty_method: seg5 不是 19B Empty");
            }
        }
    }
    // FromE 回环：emit-e 不得再补/改写字节。
    const std::string emitted =
        w13b_absolute(common::path_join(directory, "emitted.e"));
    if (status.ok()) {
        auto emit = run_cli({"emit-e", empty_e, emitted});
        if (emit.code != 0) {
            status = fail("empty_method: emit-e rc=" +
                          std::to_string(emit.code) + " err=" + emit.err);
        }
    }
    if (status.ok()) {
        auto before = common::read_all(empty_e);
        auto after = common::read_all(emitted);
        if (!before.ok() || !after.ok()) {
            status = fail("empty_method: 读取 emit-e 产物失败");
        } else if (before.value() != after.value()) {
            status = fail("empty_method: FromE 回环被改写");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// g) 用户 1.e 旧版 e2t 输出形态端到端（2026-12-18）：方法1 条件块内调用 +
// 块内空行 + `.如果真结束`，其后仅方法间分隔空行；空方法体 `.子程序 子程序1`
// 在文件尾无空行。t2e 后六段对齐原 1.e：
//   __启动窗口_创建完毕 [16,9,0,4,0,121]（seg0=[0,54,81,102]）
//   子程序1             [4,0,0,0,0,19]
Status test_t2e_user_shape_old_e2t() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("user_shape: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", "{\"程序类型\":1,\"名称\":\"user1\"}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         "\n"
         ".程序集 窗口程序集_启动窗口\n"
         "\n"
         ".子程序 __启动窗口_创建完毕\n"
         ".局部变量 a, 整数型\n"
         "    .如果真 (a ＝ 0)\n"
         "        输出调试文本 (“aa”)\n"
         "\n"
         "    .如果真结束\n"
         "\n"
         ".子程序 子程序1\n"},
    };
    Status status = w13b_write_project(directory, files);
    const std::string out_e =
        w13b_absolute(common::path_join(directory, "user1.e"));
    if (status.ok()) {
        auto t2e = run_cli({"t2e", directory, out_e});
        if (t2e.code != 0) {
            status = fail("user_shape: t2e rc=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    std::vector<std::array<std::vector<std::uint8_t>, 6>> segs;
    if (status.ok()) status = blank_load_method_segments(out_e, segs);
    if (status.ok()) {
        if (segs.size() != 2) {
            status = fail("user_shape: 方法数=" + std::to_string(segs.size()));
        } else {
            const std::array<std::size_t, 6> a = {
                segs[0][0].size(), segs[0][1].size(), segs[0][2].size(),
                segs[0][3].size(), segs[0][4].size(), segs[0][5].size()};
            const std::array<std::size_t, 6> b = {
                segs[1][0].size(), segs[1][1].size(), segs[1][2].size(),
                segs[1][3].size(), segs[1][4].size(), segs[1][5].size()};
            const std::array<std::size_t, 6> want_a = {16, 9, 0, 4, 0, 121};
            const std::array<std::size_t, 6> want_b = {4, 0, 0, 0, 0, 19};
            const std::vector<std::uint8_t> want_seg0 = {
                0x00, 0x00, 0x00, 0x00, 0x36, 0x00, 0x00, 0x00,
                0x51, 0x00, 0x00, 0x00, 0x66, 0x00, 0x00, 0x00};
            if (a != want_a) {
                status = fail("user_shape: 方法1 六段长度不符（期望 "
                              "[16,9,0,4,0,121]）");
            } else if (b != want_b) {
                status = fail("user_shape: 方法2 六段长度不符（期望 "
                              "[4,0,0,0,0,19]）");
            } else if (segs[0][0] != want_seg0) {
                status = fail("user_shape: 方法1 seg0 锚点不符（期望 "
                              "[0,54,81,102]）");
            } else if (!blank_ends_with_empty19(segs[0][5]) ||
                       segs[0][5].size() < 21 ||
                       segs[0][5][segs[0][5].size() - 21] != 0x52 ||
                       segs[0][5][segs[0][5].size() - 20] != 0x73) {
                status = fail("user_shape: 方法1 方法根结尾缺少 "
                              "`52 73` + 19B Empty");
            } else if (segs[1][5] !=
                       std::vector<std::uint8_t>(kBlankEmpty19.begin(),
                                                 kBlankEmpty19.end())) {
                status = fail("user_shape: 方法2 seg5 不是 19B Empty");
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// d) 严格模式（`.空语句` 标记）回环：方法间分隔空行不会被当作 `.空语句`，
// 方法体 Empty 数量/位置与六段不变。
Status test_strict_empty_roundtrip() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("strict_empty: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", "{\"程序类型\":1,\"名称\":\"strict\"}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.程序集 main\n"
         ".子程序 first, 整数型\n"
         "    返回 (0)\n"
         "    .空语句\n"
         "    .空语句\n"
         "\n"
         ".子程序 second, 整数型\n"
         "    .空语句\n"
         "    返回 (0)\n"},
    };
    Status status = w13b_write_project(directory, files);
    const std::string base_e =
        w13b_absolute(common::path_join(directory, "base.e"));
    if (status.ok()) {
        auto t2e = run_cli({"t2e", directory, base_e});
        if (t2e.code != 0) {
            status = fail("strict_empty: t2e rc=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    std::vector<std::array<std::uint32_t, 6>> seg1;
    if (status.ok()) status = blank_load_sixseg(base_e, seg1);
    const std::string text_dir = common::path_join(directory, "txt");
    std::string code;
    if (status.ok()) {
        auto e2t = run_cli({"e2t", "--strict", base_e, text_dir});
        if (e2t.code != 0) {
            status = fail("strict_empty: e2t --strict rc=" +
                          std::to_string(e2t.code) + " err=" + e2t.err);
        } else {
            status = blank_read_utf8_text(
                common::path_join(text_dir, "代码/00000_main.static.e.txt"),
                code);
        }
    }
    if (status.ok()) {
        std::size_t count = 0;
        for (std::size_t pos = 0;
             (pos = code.find(".空语句", pos)) != std::string::npos;
             pos += 4) {
            ++count;
        }
        if (count != 3) {
            status = fail("strict_empty: 严格 e2t 应恰好 3 条 .空语句，实际 " +
                          std::to_string(count));
        }
    }
    const std::string back_e =
        w13b_absolute(common::path_join(directory, "back.e"));
    if (status.ok()) {
        auto t2e = run_cli({"t2e", text_dir, back_e});
        if (t2e.code != 0) {
            status = fail("strict_empty: 回环 t2e rc=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    std::vector<std::array<std::uint32_t, 6>> seg2;
    if (status.ok()) status = blank_load_sixseg(back_e, seg2);
    if (status.ok() && seg2 != seg1) {
        status = fail("strict_empty: 严格回环六段不一致");
    }
    remove_directory_tree(directory);
    return status;
}

// 3.e 内嵌向量：IDE 保存的 `_启动子程序`/`子程序1` 六段。文本来自
// `ecxx e2t 3.e`，方法体内 8+2 个空行对应 8+2 条 19B 空语句。
Status test_ide3_blank_sixseg() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("ide3: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", "{\"程序类型\":1,\"名称\":\"ide3\"}\n"},
        {"自定义类型.e.txt",
         ".版本 2\n"
         "\n.数据类型 点\n.成员 x, 整数型\n.成员 y, 整数型\n"
         ".成员 数组, 整数型, , \"1\"\n"
         "\n.数据类型 容器\n.成员 点数组, 点, , \"1\"\n"},
        {"代码/程序集1.static.e.txt", R"E3(.版本 2
.支持库 krnln

.程序集 程序集1

.子程序 _启动子程序, 整数型
.局部变量 a, 整数型
.局部变量 b, 整数型
.局部变量 i, 整数型
.局部变量 s, 文本型
    a ＝ 10
    b ＝ 3
    ' 普通如果
    .如果 (a ＞ b)
        s ＝ “a大”
    .否则
        s ＝ “b大”
    .如果结束

    ' 嵌套如果
    .如果 (a ＞ 5 且 b ＞ 1)
        .如果 (a ＞ 100)
            s ＝ “嵌套1”
        .否则
            s ＝ “嵌套2”
        .如果结束

    .否则
        s ＝ “外层否”
    .如果结束

    ' 判断
    .判断开始 (a ＞ 20)
        s ＝ “大”
    .判断 (a ＞ 10)
        s ＝ “中”
    .判断 (a ＞ 0)
        s ＝ “小”
    .默认
        s ＝ “负”
    .判断结束

    ' 循环判断首/尾
    i ＝ 0
    .循环判断首 ()
        i ＝ i ＋ 1
        .如果真 (i ＞ 3)
            跳出循环 ()
        .如果真结束

    .循环判断尾 (i ＜ 5)

    ' 判断循环首/尾
    .判断循环首 (i ＜ 8)
        i ＝ i ＋ 1
    .判断循环尾 ()

    ' 计次循环
    .计次循环首 (3, i)
        s ＝ s ＋ 到文本 (i)
    .计次循环尾 ()

    ' 变量循环 + 到循环尾
    .变量循环首 (1, 5, 2, i)
        .如果真 (i ＝ 3)
            到循环尾 ()
        .如果真结束
        s ＝ s ＋ “x”
    .变量循环尾 ()
    子程序1 ()
    返回 (0)

.子程序 子程序1, 整数型
.局部变量 arr, 整数型, , "0"
.局部变量 pts, 点, , "0"
.局部变量 c, 容器
.局部变量 i, 整数型
    重定义数组 (arr, 假, 5)
    加入成员 (arr, 1)
    加入成员 (arr, 2)
    重定义数组 (pts, 假, 2)

    .计次循环首 (取数组成员数 (arr), i)
        arr [i] ＝ i × 2
    .计次循环尾 ()

    c.点数组 ＝ pts
    返回 (0)
)E3"},
    };
    Status status = w13b_write_project(directory, files);
    const std::string e_path =
        w13b_absolute(common::path_join(directory, "out.e"));
    if (status.ok()) {
        const CliResult result = run_cli({"t2e", directory, e_path});
        if (result.code != 0) {
            status = fail("ide3: t2e rc=" + std::to_string(result.code) +
                          " err=" + result.err);
        }
    }
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    std::vector<std::array<std::uint32_t, 6>> seg;
    if (auto s = blank_load_sixseg(e_path, seg); !s.ok()) {
        remove_directory_tree(directory);
        return s;
    }
    remove_directory_tree(directory);
    const std::array<std::uint32_t, 6> expect_main{204, 90, 4, 140, 0, 1912};
    const std::array<std::uint32_t, 6> expect_sub{44, 9, 0, 40, 0, 394};
    if (seg.size() != 2 || seg[0] != expect_main || seg[1] != expect_sub) {
        std::string got;
        for (const auto& item : seg) {
            got += "[";
            for (std::size_t i = 0; i < 6; ++i) {
                if (i != 0) got += ",";
                got += std::to_string(item[i]);
            }
            got += "] ";
        }
        return fail("ide3: 六段与 IDE 3.e 不符: " + got);
    }
    return {};
}

// B104（代码段）：默认 t2e 也必须把 `－<数值字面量>` 折成单个负字面量。
// IDE `.e` 里 `返回 (-1)` 是 `17 + f64`（seg5=28B）；不折叠会多出
// `21 15` 一元节点（seg5=47B），并使后续 seg0/seg1 偏移后移。
Status test_b104_negative_literal_fold() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("b104_neg: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", "{\"程序类型\":1,\"名称\":\"neg\"}\n"},
        {"代码/程序集1.static.e.txt",
         ".版本 2\n.支持库 krnln\n\n.程序集 程序集1\n\n"
         ".子程序 _启动子程序, 整数型\n    返回 (－1)\n"},
    };
    Status status = w13b_write_project(directory, files);
    const std::string e_path =
        w13b_absolute(common::path_join(directory, "out.e"));
    if (status.ok()) {
        const CliResult result = run_cli({"t2e", directory, e_path});
        if (result.code != 0) {
            status = fail("b104_neg: t2e rc=" +
                          std::to_string(result.code) + " err=" + result.err);
        }
    }
    std::vector<std::array<std::uint32_t, 6>> seg;
    if (status.ok()) status = blank_load_sixseg(e_path, seg);
    remove_directory_tree(directory);
    if (!status.ok()) return status;
    const std::array<std::uint32_t, 6> expect{4, 0, 0, 0, 0, 28};
    if (seg.size() != 1 || seg[0] != expect) {
        std::string got;
        for (const auto& item : seg) {
            got += "[";
            for (std::size_t i = 0; i < 6; ++i) {
                if (i != 0) got += ",";
                got += std::to_string(item[i]);
            }
            got += "] ";
        }
        return fail("b104_neg: `返回 (－1)` 六段不符（期望 [4,0,0,0,0,28]，"
                    "实际 " + got + "）");
    }
    return {};
}

// ---------- W10B：严格绑定 / TAG 校验 / ecxx check ----------
// B104：dump-methods 显示名 helper 的用例定义在文件后部，先声明。
Status test_dump_display_names_helper();
Status test_dump_methods_edge_display_name();

constexpr TestCase kW13Tests[] = {
    {"json", TestGroup::kEmit, &test_w13_json},
    {"synthetic_render", TestGroup::kEmit, &test_w13_synthetic_render},
    {"synthetic_names", TestGroup::kEmit, &test_w13_synthetic_names},
    {"text_code_line", TestGroup::kEmit, &test_w13_text_code_line},
    {"cli_e2t", TestGroup::kEmit, &test_w13_cli_e2t},
    {"w36_e2t_t2e_empty_window", TestGroup::kCli,
     &test_w36_e2t_t2e_empty_window},
    {"c23_window_component_param_type", TestGroup::kCli,
     &test_c23_window_component_param_type},
    {"w39_member_receiver_bytes", TestGroup::kCli,
     &test_w39_member_receiver_bytes},
    {"w39_member_receiver_seg3", TestGroup::kCli,
     &test_w39_member_receiver_seg3},
    {"w39_bare_receiver_chain", TestGroup::kCli,
     &test_w39_bare_receiver_chain},
    {"w39_control_member_binding", TestGroup::kCli,
     &test_w39_control_member_binding},
    {"w39_ctrl_ref_tag_remap", TestGroup::kCli,
     &test_w39_ctrl_ref_tag_remap},
    {"w39_nested_call_receiver_chain", TestGroup::kCli,
     &test_w39_nested_call_receiver_chain},
    {"t2e_explicit_tag_and_call_lhs", TestGroup::kCli,
     &test_t2e_explicit_tag_and_call_lhs},
    {"w39_t2e_ecl_run", TestGroup::kCli, &test_w39_t2e_ecl_run},
    {"w53d_txt_control_prebind_check", TestGroup::kCli,
     &test_w53d_txt_control_prebind_check},
    {"w53e_txt_control_prebind_t2e", TestGroup::kCli,
     &test_w53e_txt_control_prebind_t2e},
    {"txt_window_scope_bare_control", TestGroup::kCli,
     &test_txt_window_scope_bare_control},
    {"txt_form_tag_project_unique", TestGroup::kCli,
     &test_txt_form_tag_project_unique},
    {"c96f_pad_realloc_no_uaf", TestGroup::kEmit,
     &test_c96f_pad_realloc_no_uaf},
    // ECL 10123：外部程序集调用类程序集未公开方法。
    {"class_visibility_10123", TestGroup::kCli, &test_class_visibility_10123},
    {"c96f_edge_e2t_t2e", TestGroup::kCli, &test_c96f_edge_e2t_t2e},
    {"c10_2_window_control_by_tag", TestGroup::kCli,
     &test_c10_2_window_control_by_tag},
    {"c10_2_type_enum_roundtrip", TestGroup::kCli,
     &test_c10_2_type_enum_roundtrip},
    // e2t 0x23：可读名 `#类型名.元素名` ↔ t2e 字节回环。
    {"typeenum_t2e_e2t_roundtrip", TestGroup::kEmit,
     &test_emit_typeenum_t2e_e2t_roundtrip},
    {"c10_2_collapsed_block_marker", TestGroup::kCli,
     &test_c10_2_collapsed_block_marker},
    // C10-4a：`.参数` 备注/维数两方言。
    {"c10_4a_param_remark", TestGroup::kCli, &test_c10_4a_param_remark},
    {"c10_4a_param_dims", TestGroup::kCli, &test_c10_4a_param_dims},
    // R12：非严格 e2t 跳过模块声明桩；严格回环不变。
    {"r12_e2t_skip_module_decls", TestGroup::kEmit,
     &test_r12_e2t_skip_module_decls},
    // C19-5：e2t 元素成员名与控件属性链（字体）。
    {"r19_e2t_font_element_name", TestGroup::kEmit,
     &test_r19_e2t_font_element_name},
    {"r19_font_member_not_found", TestGroup::kCli,
     &test_r19_font_member_not_found},
    {"r19_wfont_property_chain_check", TestGroup::kCli,
     &test_r19_wfont_property_chain_check},
    {"r19_wfont_property_chain_run", TestGroup::kCli,
     &test_r19_wfont_property_chain_run, true},
    // C19-4b：文本公开全局 flags=0x100；ec 保留公开名/清空私有。
    {"r19_text_public_global_flag", TestGroup::kEmit,
     &test_r19_text_public_global_flag},
    // C21-2：e2t 菜单成员属性名（R21-R1）与无名/重名负例。
    {"r21_e2t_menu_property_name", TestGroup::kEmit,
     &test_r21_e2t_menu_property_name},
    // A5：结构体成员链中的菜单值按类型码输出属性名；文本模块公开类型
    // 与消费者唯一同名本地类型复用（不克隆第二份）。
    {"a5_e2t_menu_struct_member_name", TestGroup::kEmit,
     &test_a5_e2t_menu_struct_member_name},
    {"a5_text_module_public_type_reuse", TestGroup::kCli,
     &test_a5_text_module_public_type_reuse},
    {"r21_e2t_menu_property_negative", TestGroup::kEmit,
     &test_r21_e2t_menu_property_negative},
    // C22-2：同名菜单显式 TAG 反扁平化 + 显式菜单 type_code 回填。
    {"r21_e2t_menu_dup_roundtrip", TestGroup::kEmit,
     &test_r21_e2t_menu_dup_roundtrip},
    // C41-1：e2t `[DLL:<十进制>]` 与 `[TAG:0A......]` 的 Dll 解析/调用。
    {"c41_dll_tag_literal", TestGroup::kEmit, &test_c41_dll_tag_literal},
    {"c41_dll_tag_literal_rejects_unknown", TestGroup::kEmit,
     &test_c41_dll_tag_literal_rejects_unknown},
    // C41-1b：krnln:<序号> / #常量<packed> / &[TAG:04...] 严格回环。
    {"c41_numeric_text_roundtrip", TestGroup::kEmit,
     &test_c41_numeric_text_roundtrip},
    // C41-1c：同名/多段/空名程序集的逐文件保真。
    {"c41_assembly_same_name_files", TestGroup::kEmit,
     &test_c41_assembly_same_name_files},
    {"c41_assembly_empty_name_roundtrip", TestGroup::kEmit,
     &test_c41_assembly_empty_name_roundtrip},
    {"c41_assembly_single_unchanged", TestGroup::kEmit,
     &test_c41_assembly_single_unchanged},
    // C41-2：模块私有具名常量的公开面/0x0C/可见性。
    {"c41_module_private_const_invisible", TestGroup::kEmit,
     &test_c41_module_private_const_invisible},
    {"c41_module_private_const_internal_ref", TestGroup::kEmit,
     &test_c41_module_private_const_internal_ref, true},
    // C41-3b：真实模块公开面提升（无标记/全类别+TAG/递归/消费者运行）。
    {"c41_promote_no_marker", TestGroup::kEmit,
     &test_c41_promote_no_marker},
    {"c41_promote_all_and_tags", TestGroup::kEmit,
     &test_c41_promote_all_and_tags},
    {"c41_promote_recursive", TestGroup::kEmit,
     &test_c41_promote_recursive},
    {"c41_promote_consumer_run", TestGroup::kEmit,
     &test_c41_promote_consumer_run, true},
    // 批 43：公开全局/类成员/接收者调用/语句调用/公开 DLL 的运行覆盖。
    {"c41_promote_member_global_run", TestGroup::kEmit,
     &test_c41_promote_member_global_run, true},
    // 批 44：0x08 初始模块尾部启动 TAG 动态映射（修复前硬编码会失败）。
    {"c41_promote_initial_tag", TestGroup::kEmit,
     &test_c41_promote_initial_tag, true},
    // B104：dump-methods 未公开缺名条目按序号补显示名（helper + edge 样本）。
    {"dump_display_names_helper", TestGroup::kCli,
     &test_dump_display_names_helper},
    {"dump_methods_edge_display_name", TestGroup::kCli,
     &test_dump_methods_edge_display_name},
};

// S3（T9）：严格回环的模块身份校验——SHA256 缺失/不符/文件缺失都必须
// 显式失败，匹配才允许按携带的 0x0C 记录写回。
Status test_strict_module_sha_verify() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("strict_module_sha: 临时目录失败");
    if (auto status =
            w13b_write_project(directory, {{"mod.ec", std::string("abc")}});
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string expected =
        common::sha256_upper_hex(std::string_view("abc"));
    if (expected !=
        "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD") {
        remove_directory_tree(directory);
        return fail("strict_module_sha: SHA256 向量不符: " + expected);
    }
    bind::ModuleSpec spec;
    spec.path = "mod.ec";
    // 缺 SHA256：严格模式必须失败。
    if (bind::verify_module_identities({spec}, directory).ok()) {
        remove_directory_tree(directory);
        return fail("strict_module_sha: 缺少 SHA256 未失败");
    }
    spec.sha256 = expected;
    if (!bind::verify_module_identities({spec}, directory).ok()) {
        remove_directory_tree(directory);
        return fail("strict_module_sha: 正确 SHA256 被拒");
    }
    spec.sha256 = std::string(64, '0');
    if (bind::verify_module_identities({spec}, directory).ok()) {
        remove_directory_tree(directory);
        return fail("strict_module_sha: SHA256 不符未失败");
    }
    spec.sha256 = expected;
    spec.path = "missing.ec";
    if (bind::verify_module_identities({spec}, directory).ok()) {
        remove_directory_tree(directory);
        return fail("strict_module_sha: 缺模块文件未失败");
    }
    remove_directory_tree(directory);
    return {};
}

// ---------- R10-5：模块文本声明（A1-A3） ----------

Status test_module_decl_discovery() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("module_decl_discovery: 无法创建临时目录");
    const auto status = w13b_write_project(
        directory,
        {{"配置.config.json",
          "{\"程序类型\":1000,\"名称\":\"m\",\"模块\":[\"$子.ec\"],"
          "\"_e2t模式\":\"0xC\"}\n"},
         {"模块/组/子.desc.json", "{\"Source\":\"$子.ec\"}\n"},
         {"模块/组/子/常量.e.txt", ".版本 2\n\n.常量 A, \"1\"\n"},
         {"模块/组/子/代码/p.static.e.txt",
          ".版本 2\n.程序集 __HIDDEN_TEMP_MOD__, , 公开\n"
          ".子程序 f, , 公开\n"}});
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    text::ParseTxtOptions options;
    options.module_declarations = true;
    auto parsed = text::parse_txt(directory, options);
    if (!parsed.ok()) {
        remove_directory_tree(directory);
        return fail("module_decl_discovery: " + parsed.status().to_string());
    }
    const text::ParseTxtProject& project = parsed.value();
    if (project.module_decls.size() != 1) {
        remove_directory_tree(directory);
        return fail("module_decl_discovery: module_decls != 1");
    }
    const text::ParseTxtModuleDecl& decl = project.module_decls[0];
    if (decl.relative_root != "组/子" || !decl.has_desc || !decl.text_declared ||
        decl.ec_fallback || decl.files.size() < 2) {
        remove_directory_tree(directory);
        return fail("module_decl_discovery: 模块根/desc/文件发现不符");
    }
    if (project.program.consts.size() != 1 ||
        project.const_module.size() != 1 || project.const_module[0] != 1) {
        remove_directory_tree(directory);
        return fail("module_decl_discovery: 常量未归属模块");
    }
    if (project.program.methods.size() != 1 ||
        project.method_module.size() != 1 || project.method_module[0] != 1 ||
        project.program.assemblies.size() != 1 ||
        project.assembly_module.size() != 1 ||
        project.assembly_module[0] != 1) {
        remove_directory_tree(directory);
        return fail("module_decl_discovery: 方法/程序集未归属模块");
    }
    // 默认（未开 module_declarations）不得读 `模块/`。
    auto plain = text::parse_txt(directory);
    if (!plain.ok() || plain.value().program.consts.size() != 0 ||
        plain.value().program.methods.size() != 0) {
        remove_directory_tree(directory);
        return fail("module_decl_discovery: 默认模式误读模块文本");
    }
    remove_directory_tree(directory);
    return {};
}

Status test_module_decl_flags() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("module_decl_flags: 无法创建临时目录");
    const auto status = w13b_write_project(
        directory,
        {{"配置.config.json",
          "{\"程序类型\":1000,\"名称\":\"m\",\"模块\":[\"$m.ec\"],"
          "\"_e2t模式\":\"0xC\"}\n"},
         {"模块/m.desc.json", "{\"Source\":\"$m.ec\"}\n"},
         {"模块/m/常量.e.txt", ".版本 2\n\n.常量 C, \"7\"\n"},
         {"模块/m/自定义类型.e.txt",
          ".版本 2\n\n.数据类型 T, 公开\n    .成员 x, 整数型\n"},
         {"模块/m/DLL.e.txt",
          ".版本 2\n\n.DLL命令 d, , \"k\", \"f\", 公开, r\n"},
         {"模块/m/全局变量.e.txt",
          ".版本 2\n\n.全局变量 g, 整数型\n"},
         {"模块/m/代码/c.class.e.txt",
          ".版本 2\n.程序集 Cls, , 公开\n.子程序 cm, , 公开\n"},
         {"模块/m/代码/h.static.e.txt",
          ".版本 2\n.程序集 __HIDDEN_TEMP_MOD__, , 公开\n"
          ".子程序 flat, , 公开\n"}});
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    text::ParseTxtOptions options;
    options.module_declarations = true;
    auto parsed = text::parse_txt(directory, options);
    if (!parsed.ok()) {
        remove_directory_tree(directory);
        return fail("module_decl_flags: " + parsed.status().to_string());
    }
    const text::ParseTxtProject& project = parsed.value();
    const ast::Program& program = project.program;
    if (program.consts.size() != 1 || program.consts[0].flags != 4) {
        remove_directory_tree(directory);
        return fail("module_decl_flags: 常量 flags != 4");
    }
    if (program.types.size() != 1 || program.types[0].flag != 2) {
        remove_directory_tree(directory);
        return fail("module_decl_flags: 类型 flag != 2");
    }
    if (program.dlls.size() != 1 || program.dlls[0].flag != 4) {
        remove_directory_tree(directory);
        return fail("module_decl_flags: DLL flag != 4");
    }
    if (program.globals.count != 1 ||
        (program.vars[program.globals.begin].flags & 0x100u) == 0) {
        remove_directory_tree(directory);
        return fail("module_decl_flags: 全局变量 flags != 0x100");
    }
    if (program.assemblies.size() != 2) {
        remove_directory_tree(directory);
        return fail("module_decl_flags: 程序集数 != 2");
    }
    std::uint32_t class_tag = 0;
    for (const ast::Assembly& assembly : program.assemblies) {
        if (assembly.attr != 0) {
            remove_directory_tree(directory);
            return fail("module_decl_flags: 模块程序集 attr != 0");
        }
        if ((assembly.tag >> 24) == 0x49u) {
            if (assembly.base != 0xFFFFFFFFu) {
                remove_directory_tree(directory);
                return fail("module_decl_flags: 类程序集 base != 0xFFFFFFFF");
            }
            class_tag = assembly.tag;
        }
    }
    if (class_tag == 0) {
        remove_directory_tree(directory);
        return fail("module_decl_flags: 未找到 0x49 类程序集");
    }
    bool flat_ok = false;
    bool class_ok = false;
    for (const ast::Method& method : program.methods) {
        const std::string name(ast::string_at(program, method.name));
        if (name == "flat" && method.attr == 0x80) flat_ok = true;
        if (name == "cm" && method.attr == 0x88 &&
            method.owner == class_tag) {
            class_ok = true;
        }
        const ast::Stmt* body = ast::stmt_at(program, method.body);
        if (body == nullptr || body->kind != ast::StmtKind::Block ||
            body->kids.count != 1) {
            remove_directory_tree(directory);
            return fail("module_decl_flags: 声明桩方法体不是 Block{Empty}");
        }
        const ast::Stmt* only =
            ast::stmt_at(program, program.arena.stmt_children[body->kids.begin]);
        if (only == nullptr || only->kind != ast::StmtKind::Empty) {
            remove_directory_tree(directory);
            return fail("module_decl_flags: 声明桩方法体不是 Empty");
        }
    }
    if (!flat_ok || !class_ok) {
        remove_directory_tree(directory);
        return fail("module_decl_flags: 方法 attr 0x80/0x88 不符");
    }
    remove_directory_tree(directory);
    return {};
}

Status test_module_decl_const_priority() {
    const std::string directory = w13b_make_directory();
    if (directory.empty())
        return fail("module_decl_const_priority: 无法创建临时目录");
    const auto status = w13b_write_project(
        directory,
        {{"配置.config.json",
          "{\"程序类型\":1000,\"名称\":\"m\",\"模块\":[\"$m.ec\"]}\n"},
         {"模块/m.desc.json", "{\"Source\":\"$m.ec\"}\n"},
         {"常量.e.txt", ".版本 2\n\n.常量 SHARED, \"1\"\n"},
         {"模块/m/常量.e.txt", ".版本 2\n\n.常量 SHARED, \"2\"\n"}});
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    text::ParseTxtOptions options;
    options.module_declarations = true;
    auto parsed = text::parse_txt(directory, options);
    if (!parsed.ok()) {
        remove_directory_tree(directory);
        return fail("module_decl_const_priority: " +
                    parsed.status().to_string());
    }
    const text::ParseTxtProject& project = parsed.value();
    const ast::Program& program = project.program;
    if (program.consts.size() != 2 || project.const_module.size() != 2) {
        remove_directory_tree(directory);
        return fail("module_decl_const_priority: 常量数/平行表不符");
    }
    bool project_value = false;
    bool module_value = false;
    for (std::size_t i = 0; i < program.consts.size(); ++i) {
        const ast::ConstDecl& decl = program.consts[i];
        if (project.const_module[i] == 0) {
            project_value = decl.kind == ast::LitKind::Int && decl.value == 1;
        } else {
            module_value = decl.flags == 4 && decl.kind == ast::LitKind::Int &&
                           decl.value == 2;
        }
    }
    if (!project_value || !module_value) {
        remove_directory_tree(directory);
        return fail("module_decl_const_priority: 模块文本未优先/被覆盖");
    }
    remove_directory_tree(directory);
    return {};
}

Status test_module_decls_retention() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("module_decls_retention: 无法创建临时目录");
    const std::string out_e = common::path_join(directory, "out.e");
    const auto status = w13b_write_project(
        directory,
        {{"配置.config.json",
          "{\"程序类型\":1000,\"名称\":\"m\",\"模块\":[\"$m.ec\"],"
          "\"_e2t模式\":\"0xC\"}\n"},
         {"模块/m.desc.json", "{\"Source\":\"$m.ec\"}\n"},
         {"模块/m/常量.e.txt", ".版本 2\n\n.常量 A, \"1\"\n.常量 B, \"2\"\n"},
         {"模块/m/代码/c.class.e.txt",
          ".版本 2\n.程序集 Cls, , 公开\n.子程序 cm, , 公开\n"},
         {"模块/m/代码/h.static.e.txt",
          ".版本 2\n.程序集 __HIDDEN_TEMP_MOD__, , 公开\n"
          ".子程序 flat, , 公开\n"},
         {"代码/p.class.e.txt",
          ".版本 2\n.程序集 ProjCls\n.子程序 _启动子程序, 整数型\n"
          "    返回 (0)\n"}});
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const CliResult t2e =
        run_cli({"t2e", directory, out_e, "--module-decls"});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("module_decls_retention: t2e rc=" +
                    std::to_string(t2e.code) + " " + t2e.err);
    }
    const CliResult info = run_cli({"info", "--verbose", out_e});
    if (info.code != 0) {
        remove_directory_tree(directory);
        return fail("module_decls_retention: info 失败");
    }
    const auto has = [&info](std::string_view needle) {
        return info.out.find(needle) != std::string::npos;
    };
    // 2 个模块常量 + 1 个工程方法 + 2 个模块声明方法 = 3 methods；
    // 工程 class + 模块 class/hidden → 0x0B 3 条。
    if (!has("methods=3") || !has("constants=2") ||
        !has("public_actions=3")) {
        remove_directory_tree(directory);
        return fail("module_decls_retention: 声明节点未保留: " + info.out);
    }
    if (!has("modules=1") || !has("0x18010003:2")) {
        remove_directory_tree(directory);
        return fail("module_decls_retention: 0x0C 区间/节点不一致: " +
                    info.out);
    }
    const CliResult check = run_cli({"check", out_e});
    if (check.code != 0 || check.out.find("errors=0") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("module_decls_retention: check 非 0: " + check.out);
    }
    remove_directory_tree(directory);
    return {};
}

// N4-1：严格 tagmap `块头`。非默认 12B 头（IfTrue flags=0x200000）、
// Judge 分支零域、Loop 尾必须 e2t→t2e 按语句先序原样回环；序号失配
// 走 strict_error（project.errors，cli t2e 转退出码 3）。
Status test_n4_block_headers() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const auto empty_stmt = [&builder]() {
        ast::Stmt stmt;
        stmt.kind = ast::StmtKind::Empty;
        return builder.add_stmt(stmt);
    };

    std::vector<ast::StmtId> body;
    body.push_back(empty_stmt());  // 先序 0

    // 先序 1：IfTrue，头 flags=0x00200000（IDE 注释块）；体内先序 2。
    {
        ast::Stmt stmt;
        stmt.kind = ast::StmtKind::IfTrue;
        stmt.u16a = 1;
        ast::NodeExtra extra;
        const std::uint8_t raw[12] = {1, 0, 0, 0, 0, 0, 0x20, 0,
                                      0, 0, 0, 0};
        extra.header_raw = builder.add_blob(raw);
        extra.block_flags = 0x00200000;
        stmt.extra = builder.add_extra(extra);
        const ast::StmtId inner = empty_stmt();
        stmt.kids2 = builder.add_stmt_children(
            std::span<const ast::StmtId>(&inner, 1));
        body.push_back(builder.add_stmt(stmt));
    }

    // 先序 3：Judge；首分支体内 4，非默认分支零域（flags=3）体内 5。
    {
        ast::Stmt stmt;
        stmt.kind = ast::StmtKind::Judge;
        stmt.u16a = 2;
        const ast::StmtId head_inner = empty_stmt();
        stmt.kids3 = builder.add_stmt_children(
            std::span<const ast::StmtId>(&head_inner, 1));
        ast::Case normal;
        normal.header_kind = 2;
        const std::uint8_t zeros[8] = {3, 0, 0, 0, 0, 0, 0, 0};
        normal.zeros_raw = builder.add_blob(zeros);
        normal.block_flags = 3;
        const ast::StmtId case_inner = empty_stmt();
        normal.body = builder.add_stmt_children(
            std::span<const ast::StmtId>(&case_inner, 1));
        ast::Case default_case;
        default_case.is_default = 1;
        const ast::Case cases[2] = {normal, default_case};
        stmt.kids2 = builder.add_cases(cases);
        body.push_back(builder.add_stmt(stmt));
    }

    // 先序 6：计次循环，尾 kind=8 但尾零域首 u32=0x00400000；体内 7。
    {
        ast::Stmt stmt;
        stmt.kind = ast::StmtKind::Loop;
        stmt.u16a = 7;
        stmt.u16b = 8;
        ast::NodeExtra extra;
        extra.tail_kind = 8;
        extra.tail_flags = 0x00400000;
        stmt.extra = builder.add_extra(extra);
        const ast::StmtId inner = empty_stmt();
        stmt.kids2 = builder.add_stmt_children(
            std::span<const ast::StmtId>(&inner, 1));
        body.push_back(builder.add_stmt(stmt));
    }

    const ast::StmtId root = w13_root_block(builder, body);
    ast::Method method;
    method.name = builder.intern("块头方法");
    method.tag = 0x04000001u;
    method.owner = 0x09010000u;
    method.body = root;
    program.methods.push_back(method);
    ast::Assembly assembly;
    assembly.name = builder.intern("块头程序集");
    assembly.tag = 0x09010000u;
    assembly.methods = {0, 1};
    program.assemblies.push_back(assembly);

    model::ProgramSegment segment;
    model::SupportLib library;
    library.short_name = "krnln";
    segment.support_libs.push_back(library);
    model::ResourceSegment resources;
    text::EmitTxtOptions options;
    options.strict = true;
    options.meta.program_type = 0;
    options.meta.version_major = 5;
    options.meta.version_minor = 6;
    options.meta.name = "n4blocks";

    auto generated = text::emit_txt(program, segment, resources, options);
    if (!generated.ok()) {
        return fail("n4_block_headers emit: " +
                    generated.status().to_string());
    }
    const text::TextFile* tagmap =
        w13_find_file(generated.value(), "工程.tagmap.json");
    if (tagmap == nullptr) {
        return fail("n4_block_headers: 缺少 tagmap");
    }
    const std::string_view tagmap_text = w13_file_text(*tagmap);
    const std::pair<std::string_view, std::string_view> expect_tagmap[] = {
        {"\"块头\"", "块头 数组"},
        {"\"分支序号\"", "Judge 分支零域"},
        {"\"尾标志\"", "Loop 尾"},
    };
    for (const auto& item : expect_tagmap) {
        if (tagmap_text.find(item.first) == std::string_view::npos) {
            return fail(std::string("n4_block_headers tagmap 缺少 ") +
                        std::string(item.second));
        }
    }
    if (tagmap_text.find("\"序号\": 1") == std::string_view::npos ||
        tagmap_text.find("\"序号\": 3") == std::string_view::npos ||
        tagmap_text.find("\"序号\": 6") == std::string_view::npos) {
        return fail("n4_block_headers tagmap 语句先序序号不符");
    }

    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("n4_block_headers: 临时目录失败");
    std::vector<std::pair<std::string, std::string>> files;
    files.reserve(generated.value().files.size());
    for (const text::TextFile& file : generated.value().files) {
        files.emplace_back(
            file.path,
            std::string(reinterpret_cast<const char*>(file.bytes.data()),
                        file.bytes.size()));
    }
    if (auto status = w13b_write_project(directory, files); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    auto parsed = text::parse_txt(directory);
    if (!parsed.ok()) {
        remove_directory_tree(directory);
        return fail("n4_block_headers parse: " +
                    parsed.status().to_string());
    }
    text::ParseTxtProject& project = parsed.value();
    if (!project.errors.empty()) {
        const std::string message = project.errors.front();
        remove_directory_tree(directory);
        return fail("n4_block_headers 严格回填报错: " + message);
    }
    ast::Method* restored = nullptr;
    for (ast::Method& candidate : project.program.methods) {
        if (candidate.name != 0 &&
            ast::string_at(project.program, candidate.name) == "块头方法") {
            restored = &candidate;
            break;
        }
    }
    if (restored == nullptr) {
        remove_directory_tree(directory);
        return fail("n4_block_headers: 方法缺失");
    }
    const ast::Stmt* root_stmt =
        ast::stmt_at(project.program, restored->body);
    if (root_stmt == nullptr || root_stmt->kind != ast::StmtKind::Block ||
        root_stmt->kids.count != 4) {
        remove_directory_tree(directory);
        return fail("n4_block_headers: 方法体语句数不符");
    }
    const auto body_at = [&](std::uint32_t index) {
        return ast::stmt_at(
            project.program,
            project.program.arena.stmt_children[root_stmt->kids.begin + index]);
    };
    const auto blob = [&project](ast::Range range) {
        if (range.count == 0 ||
            range.begin + range.count > project.program.arena.blobs.size()) {
            return std::span<const std::uint8_t>();
        }
        return std::span<const std::uint8_t>(
            project.program.arena.blobs.data() + range.begin, range.count);
    };

    const ast::Stmt* if_true = body_at(1);
    if (if_true == nullptr || if_true->kind != ast::StmtKind::IfTrue) {
        remove_directory_tree(directory);
        return fail("n4_block_headers: 前序 1 不是 IfTrue");
    }
    const ast::NodeExtra* if_extra =
        ast::extra_at(project.program, if_true->extra);
    const std::span<const std::uint8_t> if_raw =
        if_extra != nullptr ? blob(if_extra->header_raw)
                            : std::span<const std::uint8_t>();
    const std::uint8_t expected_if[12] = {1, 0, 0, 0, 0, 0, 0x20, 0,
                                          0, 0, 0, 0};
    if (if_raw.size() != 12 ||
        std::memcmp(if_raw.data(), expected_if, 12) != 0) {
        remove_directory_tree(directory);
        return fail("n4_block_headers: IfTrue 12B 头未回环");
    }

    const ast::Stmt* judge = body_at(2);
    if (judge == nullptr || judge->kind != ast::StmtKind::Judge ||
        judge->kids2.count != 2) {
        remove_directory_tree(directory);
        return fail("n4_block_headers: 前序 3 不是 Judge");
    }
    const ast::Case& judge_case =
        project.program.arena.cases[judge->kids2.begin];
    const std::span<const std::uint8_t> zeros = blob(judge_case.zeros_raw);
    const std::uint8_t expected_zeros[8] = {3, 0, 0, 0, 0, 0, 0, 0};
    if (zeros.size() != 8 ||
        std::memcmp(zeros.data(), expected_zeros, 8) != 0 ||
        judge_case.block_flags != 3) {
        remove_directory_tree(directory);
        return fail("n4_block_headers: Judge 分支零域未回环");
    }

    const ast::Stmt* loop = body_at(3);
    if (loop == nullptr || loop->kind != ast::StmtKind::Loop) {
        remove_directory_tree(directory);
        return fail("n4_block_headers: 前序 6 不是 Loop");
    }
    const ast::NodeExtra* loop_extra =
        ast::extra_at(project.program, loop->extra);
    const std::span<const std::uint8_t> tail = blob(loop->blob);
    std::uint32_t tail_flags = 0;
    if (tail.size() == 12) {
        for (int i = 0; i < 4; ++i) {
            tail_flags |= static_cast<std::uint32_t>(tail[i]) << (8 * i);
        }
    }
    if (loop_extra == nullptr || loop_extra->tail_kind != 8 ||
        tail.size() != 12 || tail_flags != 0x00400000u) {
        remove_directory_tree(directory);
        return fail("n4_block_headers: Loop 尾未回环");
    }

    // 失配路径：把首个 `块头` 条目的序号改成越界值 → strict_error。
    const std::string tagmap_path =
        common::path_join(directory, "工程.tagmap.json");
    auto tagmap_bytes = common::read_all(tagmap_path);
    if (!tagmap_bytes.ok()) {
        remove_directory_tree(directory);
        return fail("n4_block_headers: 读取 tagmap 失败");
    }
    std::string tagmap_json(
        reinterpret_cast<const char*>(tagmap_bytes.value().data()),
        tagmap_bytes.value().size());
    if (tagmap_json.size() >= 3 &&
        static_cast<unsigned char>(tagmap_json[0]) == 0xEF &&
        static_cast<unsigned char>(tagmap_json[1]) == 0xBB &&
        static_cast<unsigned char>(tagmap_json[2]) == 0xBF) {
        tagmap_json.erase(0, 3);
    }
    auto tagmap_parsed = common::json::parse(tagmap_json);
    if (!tagmap_parsed.ok()) {
        remove_directory_tree(directory);
        return fail("n4_block_headers: tagmap JSON 解析失败");
    }
    common::json::Value& tagmap_root = tagmap_parsed.value();
    bool tampered = false;
    if (common::json::Value* assemblies = tagmap_root.find("程序集");
        assemblies != nullptr) {
        for (common::json::Value& item : assemblies->items()) {
            common::json::Value* methods = item.find("方法");
            if (methods == nullptr) continue;
            for (common::json::Value& method_entry : methods->items()) {
                common::json::Value* blocks = method_entry.find("块头");
                if (blocks == nullptr || blocks->items().empty()) continue;
                blocks->items().front().set("序号", common::json::Value::integer(999));
                tampered = true;
                break;
            }
            if (tampered) break;
        }
    }
    if (!tampered) {
        remove_directory_tree(directory);
        return fail("n4_block_headers: tagmap 缺少可篡改的 块头");
    }
    std::vector<std::pair<std::string, std::string>> tampered_files;
    tampered_files.emplace_back("工程.tagmap.json",
                                common::json::serialize(tagmap_root, 4));
    if (auto status = w13b_write_project(directory, tampered_files);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    auto bad = text::parse_txt(directory);
    if (!bad.ok()) {
        remove_directory_tree(directory);
        return fail("n4_block_headers 失配: parse_txt 意外失败");
    }
    bool reported = false;
    for (const std::string& error : bad.value().errors) {
        if (error.find("块头序号") != std::string::npos) {
            reported = true;
            break;
        }
    }
    remove_directory_tree(directory);
    if (!reported) {
        return fail("n4_block_headers 失配: 未报 块头序号 错误");
    }
    return {};
}

// R13-2 / N4-1b：0x0E 段头的历史名称（“编辑过滤器信息段”）与
// header_check 必须由 e2t 严格配置携带、t2e 原样写回。
Status test_r13_n4_group_header_roundtrip() {
    ast::Program program;
    std::array<std::uint8_t, 32> name{};
    for (std::size_t i = 0; i < name.size(); ++i) {
        name[i] = static_cast<std::uint8_t>(0x40 + i);
    }

    const std::vector<std::uint8_t> groups = {0x11, 0x22, 0x33, 0x44};
    writer::FromTxtMeta meta;
    meta.program_type = 1000;
    meta.name = "grp";
    meta.faithful.groups = groups;

    // 第一遍：规范段名写出，取得实际段头（序号/长度/flags），再把 32B
    // 名称替换为历史名并重算 header_check，作为第二遍的携带值。
    writer::ContainerWriteRequest request;
    request.program = &program;
    request.from_txt = &meta;
    auto canonical = writer::write_container(request);
    if (!canonical.ok()) {
        return fail("r13_n4_group_header: canonical write: " +
                    canonical.status().to_string());
    }
    container::Container canonical_container;
    if (auto status = canonical_container.parse_buffer(canonical.value());
        !status.ok()) {
        return fail("r13_n4_group_header: canonical parse: " +
                    status.to_string());
    }
    std::array<std::uint8_t, 100> expected_header{};
    bool found = false;
    for (std::size_t i = 0; i < canonical_container.segment_count(); ++i) {
        const container::SegmentHeader& header =
            canonical_container.segments()[i];
        if (header.type_tag != 0x0E007319u) continue;
        std::memcpy(expected_header.data(), header.raw_header.data(),
                    expected_header.size());
        std::memcpy(expected_header.data() + 12, name.data(), name.size());
        found = true;
        break;
    }
    if (!found) return fail("r13_n4_group_header: 缺少 0x0E 段");
    const std::uint32_t expected_check = container::segment_checksum(
        std::span<const std::uint8_t>(expected_header.data() + 8, 92));

    meta.faithful.group_name = name;
    meta.faithful.group_header_check = expected_check;
    meta.faithful.has_group_header = true;
    auto written = writer::write_container(request);
    if (!written.ok()) {
        return fail("r13_n4_group_header: write_container: " +
                    written.status().to_string());
    }
    container::Container container;
    if (auto status = container.parse_buffer(written.value()); !status.ok()) {
        return fail("r13_n4_group_header: parse: " + status.to_string());
    }
    found = false;
    for (std::size_t i = 0; i < container.segment_count(); ++i) {
        const container::SegmentHeader& header = container.segments()[i];
        if (header.type_tag != 0x0E007319u) continue;
        found = true;
        const std::uint32_t check =
            static_cast<std::uint32_t>(header.raw_header[4]) |
            (static_cast<std::uint32_t>(header.raw_header[5]) << 8) |
            (static_cast<std::uint32_t>(header.raw_header[6]) << 16) |
            (static_cast<std::uint32_t>(header.raw_header[7]) << 24);
        if (check != expected_check) {
            return fail("r13_n4_group_header: header_check 未原样写回");
        }
        if (std::memcmp(header.raw_header.data() + 12, name.data(),
                        name.size()) != 0) {
            return fail("r13_n4_group_header: 32B 段名未原样写回");
        }
    }
    if (!found) return fail("r13_n4_group_header: 缺少 0x0E 段");

    model::ProgramSegment segment;
    model::ResourceSegment resources;
    text::EmitTxtOptions options;
    options.strict = true;
    options.meta.program_type = 1000;
    options.meta.name = "grp";
    options.group_segment = meta.faithful.groups;
    options.group_name = name;
    options.group_header_check = expected_check;
    options.has_group_header = true;
    auto generated = text::emit_txt(program, segment, resources, options);
    if (!generated.ok()) {
        return fail("r13_n4_group_header: emit_txt: " +
                    generated.status().to_string());
    }
    const text::TextFile* config =
        w13_find_file(generated.value(), "配置.config.json");
    if (config == nullptr) return fail("r13_n4_group_header: 缺少配置");
    auto parsed = common::json::parse(std::string(w13_file_text(*config)));
    if (!parsed.ok()) return fail("r13_n4_group_header: 配置 JSON 失败");
    const common::json::Value* faithful = parsed.value().find("保真");
    if (faithful == nullptr) return fail("r13_n4_group_header: 缺少 保真");
    const common::json::Value* config_name = faithful->find("分组段名");
    const common::json::Value* config_check =
        faithful->find("分组段头校验");
    if (config_name == nullptr || !config_name->is_string() ||
        config_name->as_string() !=
            "404142434445464748494A4B4C4D4E4F505152535455565758595A5B5C5D5E5F") {
        return fail("r13_n4_group_header: 配置 分组段名 不符");
    }
    char expected_check_hex[9] = {};
    std::snprintf(expected_check_hex, sizeof(expected_check_hex),
                  "%02X%02X%02X%02X",
                  static_cast<unsigned>(expected_check & 0xFFu),
                  static_cast<unsigned>((expected_check >> 8) & 0xFFu),
                  static_cast<unsigned>((expected_check >> 16) & 0xFFu),
                  static_cast<unsigned>((expected_check >> 24) & 0xFFu));
    if (config_check == nullptr || !config_check->is_string() ||
        config_check->as_string() != expected_check_hex) {
        return fail("r13_n4_group_header: 配置 分组段头校验 不符");
    }
    return {};
}

// 用户决策（2026-12-03）：DLL 命令只看声明名判重，等价重复不再合并取
// 第一个。同名声明在符号表阶段报 ECL_10131；Binder 保留全部候选（仅用于
// 诊断），引用因此不绑定并报歧义。旧 R13-2/N4-2a 规则 E 作废。
Status test_r13_n4_dup_dll_equiv() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const auto add_dll = [&](std::uint32_t tag, std::uint32_t decl_flag,
                             std::string_view dll_name,
                             std::string_view param_type_name) {
        ast::DllDecl dll;
        dll.tag = tag;
        dll.flag = decl_flag;
        dll.ret_type = 1;
        dll.name = builder.intern("GetExitCodeProcess");
        dll.dll_name = builder.intern(dll_name);
        dll.func_name = builder.intern("GetExitCodeProcess");
        const std::size_t begin = program.vars.size();
        for (std::uint32_t i = 0; i < 2; ++i) {
            ast::VarDecl param;
            param.tag = tag + 0x100u + i;
            param.type = i == 0 ? 1u : 2u;
            param.name = builder.intern(i == 0 ? "hProcess" : param_type_name);
            program.vars.push_back(param);
        }
        dll.params = {static_cast<std::uint32_t>(begin), 2};
        program.dlls.push_back(dll);
    };
    // 两条都是消费者本地声明（flag 不含模块导入位 0x4）。
    add_dll(0x0A000001u, 2, "kernel32.dll", "ExitCode");
    add_dll(0x0A000002u, 0, "kernel32.dll", "ExitCode");

    ast::Ref ref;
    ref.kind = ast::RefKind::Dll;
    ref.name = builder.intern("GetExitCodeProcess");
    ref.bound = 0;
    const ast::RefId ref_id = builder.add_ref(ref);
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = ref_id;
    const ast::StmtId call_id = builder.add_stmt(call);
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    block.kids = builder.add_stmt_children(
        std::span<const ast::StmtId>(&call_id, 1));
    ast::Method method;
    method.name = builder.intern("测试");
    method.tag = 0x04000001u;
    method.body = builder.add_stmt(block);
    program.methods.push_back(method);

    bind::BindOptions options;
    options.load_library_metadata = false;
    auto bound = bind::bind_program(program, options);
    if (!bound.ok()) {
        return fail("r13_n4_dup_dll: bind: " + bound.status().to_string());
    }
    if (bound.value().count("ECL_10131") != 1) {
        return fail("r13_n4_dup_dll: 应报 1×ECL_10131 detail=" +
                    std::to_string(bound.value().stats.errors));
    }
    const ast::Ref* result_ref = ast::ref_at(program, ref_id);
    if (result_ref == nullptr || result_ref->bound != 0) {
        return fail("r13_n4_dup_dll: 同名 DLL 不应绑定");
    }
    if (bound.value().count(bind::diagnostic_code_ambiguous()) == 0) {
        return fail("r13_n4_dup_dll: 同名候选应报歧义");
    }
    if (program.dlls.size() != 2 ||
        program.dlls[0].tag == program.dlls[1].tag) {
        return fail("r13_n4_dup_dll: 声明表被打乱");
    }
    return {};
}

// R13-2 / N4-2a 规则 F：kind/value/text/bytes 全同的重复常量合并取
// 声明顺序第一个；值不同则保持歧义。
Status test_r13_n4_dup_const_equiv() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const auto add_const = [&](std::uint32_t tag, std::uint64_t value) {
        ast::ConstDecl constant;
        constant.tag = tag;
        constant.kind = ast::LitKind::Int;
        constant.name = builder.intern("常量2");
        constant.value = value;
        program.consts.push_back(constant);
    };
    add_const(0x18010015u, 42);
    add_const(0x18010019u, 42);

    ast::Ref ref;
    ref.kind = ast::RefKind::Constant;
    ref.name = builder.intern("常量2");
    ref.bound = 0;
    const ast::RefId ref_id = builder.add_ref(ref);
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = ref_id;
    const ast::StmtId call_id = builder.add_stmt(call);
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    block.kids = builder.add_stmt_children(
        std::span<const ast::StmtId>(&call_id, 1));
    ast::Method method;
    method.name = builder.intern("测试");
    method.tag = 0x04000001u;
    method.body = builder.add_stmt(block);
    program.methods.push_back(method);

    bind::BindOptions options;
    options.load_library_metadata = false;
    auto bound = bind::bind_program(program, options);
    if (!bound.ok()) {
        return fail("r13_n4_dup_const: bind: " + bound.status().to_string());
    }
    const ast::Ref* result_ref = ast::ref_at(program, ref_id);
    if (result_ref == nullptr || result_ref->bound == 0) {
        return fail("r13_n4_dup_const: 等价常量未绑定");
    }
    // bind 的 TAG 分配可能重排常量 TAG，比较绑定后声明表的第一个。
    if (program.consts.size() != 2 ||
        program.consts[0].tag == program.consts[1].tag) {
        return fail("r13_n4_dup_const: 声明表被打乱");
    }
    if (result_ref->tag != program.consts[0].tag) {
        return fail("r13_n4_dup_const: 未取声明顺序第一个 tag=" +
                    std::to_string(result_ref->tag));
    }
    return {};
}

// R13-6 P2：按变量声明类型绑定窗口单元属性（krnln LDT_WIN_UNIT）。
// `.局部变量 ed, 编辑框` 后 `ed.内容 ＝ "X"` 必须绑定为 Member.tag（属性
// 表 1 基 tag 9），不能被 rewrite_unbound_as_text 降级成伪造文本代码。
Status test_r13_p2_txt_win_unit_property() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r13_p2_winunit: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json",
          "{\n"
          "  \"程序类型\": 1,\n"
          "  \"名称\": \"r13_p2_winunit\",\n"
          "  \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
          "  \"支持库\": [\"krnln\"],\n"
          "  \"模块\": []\n"
          "}\n"},
         {"代码/main.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main\n"
          ".子程序 _启动子程序, 整数型\n"
          ".局部变量 ed, 编辑框\n"
          ".局部变量 s, 文本型\n"
          "    ed.内容 ＝ “X”\n"
          "    s ＝ ed.内容\n"
          "    ed.获取焦点 ()\n"
          "    输出调试文本 (s)\n"
          "    返回 (0)\n"}});
    const std::string e_path = common::path_join(directory, "out.e");
    if (status.ok()) {
        const CliResult check = run_cli({"check", w13b_absolute(project)});
        if (check.code != 0 || check.out.find("errors=0") == std::string::npos ||
            check.out.find("BIND_NOT_FOUND") != std::string::npos) {
            status = fail("r13_p2_winunit: txt check code=" +
                          std::to_string(check.code) + " out=" + check.out);
        }
    }
    if (status.ok()) {
        const CliResult t2e =
            run_cli({"t2e", w13b_absolute(project), w13b_absolute(e_path)});
        if (t2e.code != 0 ||
            t2e.err.find("未找到目标") != std::string::npos) {
            status = fail("r13_p2_winunit: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    if (status.ok()) {
        const CliResult ast =
            run_cli({"ast", w13b_absolute(e_path), "--format=tree"});
        if (ast.code != 0 ||
            ast.out.find("Member(?,tag=0x00000009)") == std::string::npos ||
            ast.out.find("type=0x00010005") == std::string::npos ||
            ast.out.find("TextCode") != std::string::npos) {
            status = fail("r13_p2_winunit: 属性未按 Member.tag 写出: " +
                          ast.out + ast.err);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// R13-6 P2：混合类型字面量数组 `{1,"a"}` → ECL 10039（LiteralArrayMemberChecker）。
Status test_r13_p2_mixed_literal_array_10039() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r13_p2_mixed: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json",
          "{\n"
          "  \"程序类型\": 1,\n"
          "  \"名称\": \"r13_p2_mixed\",\n"
          "  \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
          "  \"支持库\": [\"krnln\"],\n"
          "  \"模块\": []\n"
          "}\n"},
         {"代码/main.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main\n"
          ".子程序 _启动子程序, 整数型\n"
          ".局部变量 a, 整数型, , \"0\"\n"
          "    加入成员 (a, {1, “a”})\n"
          "    加入成员 (a, {1, 2.5})\n"
          "    返回 (0)\n"}});
    if (status.ok()) {
        const CliResult check = run_cli({"check", w13b_absolute(project)});
        if (check.code != 1 ||
            check.out.find("ECL_10039") == std::string::npos) {
            status = fail("r13_p2_mixed: 未报 10039 code=" +
                          std::to_string(check.code) + " out=" + check.out);
        }
        // 数值型混合（`{1,2.5}`）不报 10039。
        std::size_t count = 0;
        for (std::size_t pos = 0;
             (pos = check.out.find("ECL_10039", pos)) != std::string::npos;
             ++pos) {
            ++count;
        }
        if (status.ok() && count != 1) {
            status = fail("r13_p2_mixed: ECL_10039 次数=" +
                          std::to_string(count) + " out=" + check.out);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// R13-6 P2：check <txt dir> 复用 bind_txt_program，保留 parse_txt 预分配的
// 0x49 类程序集 TAG；类成员命令可解析，check 无 ECL_10002/BIND_NOT_FOUND。
Status test_r13_p2_check_class_tag_preserved() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r13_p2_class: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json",
          "{\n"
          "  \"程序类型\": 1,\n"
          "  \"名称\": \"r13_p2_class\",\n"
          "  \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
          "  \"支持库\": [\"krnln\"],\n"
          "  \"模块\": []\n"
          "}\n"},
         {"代码/计数器.class.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 计数器\n"
          ".程序集变量 值, 整数型\n"
          ".子程序 取数, 整数型, 公开\n"
          "    返回 (值)\n"
          ".子程序 加一, 整数型, 公开\n"
          "    返回 (取数 () ＋ 1)\n"},
         {"代码/main.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main\n"
          ".子程序 _启动子程序, 整数型\n"
          ".局部变量 c, 计数器\n"
          "    c.加一 ()\n"
          "    返回 (0)\n"}});
    if (status.ok()) {
        const CliResult check = run_cli({"check", w13b_absolute(project)});
        if (check.code != 0 || check.out.find("errors=0") == std::string::npos ||
            check.out.find("ECL_10002") != std::string::npos ||
            check.out.find("BIND_NOT_FOUND") != std::string::npos) {
            status = fail("r13_p2_class: check code=" +
                          std::to_string(check.code) + " out=" + check.out);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- B16-1：`ecxx ec` 模块工程 → .ec 易模块容器 ----------

B16EcStats g_b16_ec_stats;

std::uint32_t b16_u32(std::span<const std::uint8_t> data, std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

std::size_t b16_find(const container::Container& parsed,
                     std::uint32_t type_tag) {
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag == type_tag) return i;
    }
    return parsed.segment_count();
}

// 断言 `.ec` 规范段序/字段：0x200/0x100/0x400/0x300/[0x0D]/0x08/[0x0B]/0x07，
// +16=3、+24=1000、0x0D=4×方法数、0x08=6。
Status b16_check_ec_layout(const std::string& path, std::string_view label) {
    container::Container parsed;
    if (auto status = parsed.parse_file(path); !status.ok()) {
        return fail(std::string(label) + ": " + status.to_string());
    }
    static constexpr std::uint32_t kBase[] = {
        0x02007319u, 0x01007319u, 0x04007319u, 0x03007319u};
    static constexpr std::uint32_t kTail[] = {0x0D007319u, 0x08007319u,
                                              0x07007319u};
    const bool has_actions = b16_find(parsed, 0x0B007319u) != parsed.segment_count();
    const std::size_t expected = 4 + 3 + (has_actions ? 1 : 0);
    if (parsed.segment_count() != expected) {
        return fail(std::string(label) + ": 段数 " +
                    std::to_string(parsed.segment_count()) + " != " +
                    std::to_string(expected));
    }
    for (std::size_t i = 0; i < 4; ++i) {
        if (parsed.segments()[i].type_tag != kBase[i]) {
            return fail(std::string(label) + ": 段序不符（前 4 段）");
        }
    }
    if (parsed.segments()[4].type_tag != kTail[0]) {
        return fail(std::string(label) + ": 第 5 段不是 0x0D");
    }
    if (parsed.segments()[5].type_tag != kTail[1]) {
        return fail(std::string(label) + ": 第 6 段不是 0x08");
    }
    if (has_actions) {
        if (parsed.segments()[6].type_tag != 0x0B007319u ||
            parsed.segments()[6].data_length % 8 != 0) {
            return fail(std::string(label) + ": 0x0B 位置/长度不符");
        }
        for (std::size_t offset = 0;
             offset + 8 <= parsed.data(6).size(); offset += 8) {
            if (b16_u32(parsed.data(6), offset + 4) != 1) {
                return fail(std::string(label) + ": 0x0B 含 action!=1");
            }
        }
    }
    if (parsed.segments()[expected - 1].type_tag != 0x07007319u) {
        return fail(std::string(label) + ": 末段不是 0x07");
    }
    const auto system = parsed.data(0);
    if (system.size() < 28 || b16_u32(system, 16) != 3 ||
        b16_u32(system, 24) != 1000) {
        return fail(std::string(label) + ": 0x200 +16/+24 不是 3/1000");
    }
    const std::size_t program_index = b16_find(parsed, 0x03007319u);
    auto program = model::ProgramSegment::parse(parsed.data(program_index));
    if (!program.ok()) {
        return fail(std::string(label) + ": " + program.status().to_string());
    }
    const std::size_t methods = program.value().methods.size();
    const std::size_t epkg_index = b16_find(parsed, 0x0D007319u);
    if (parsed.data(epkg_index).size() != 4 * methods) {
        return fail(std::string(label) + ": 0x0D 长度 " +
                    std::to_string(parsed.data(epkg_index).size()) +
                    " != 4×" + std::to_string(methods));
    }
    const std::size_t init_index = b16_find(parsed, 0x08007319u);
    if (parsed.data(init_index).size() != 6) {
        return fail(std::string(label) + ": 0x08 长度 != 6");
    }
    return {};
}

Status b16_make_minmod_e(const std::string& root,
                         const std::string& directory,
                         std::string& e_path) {
    const std::string fixture =
        w13b_absolute(common::path_join(
            root, "tests/fixtures/r17/minmod"));
    if (!common::path_exists(fixture)) {
        return fail("b16: 缺少 fixture tests/fixtures/r17/minmod");
    }
    e_path = common::path_join(directory, "minmod.e");
    const CliResult t2e = run_cli({"t2e", fixture, e_path});
    if (t2e.code != 0 || !common::path_exists(e_path)) {
        return fail("b16: t2e minmod 失败 code=" + std::to_string(t2e.code) +
                    " " + t2e.err);
    }
    return {};
}

Status b16_write_consumer(const std::string& project,
                          const std::string& module_name) {
    return w13b_write_project(
        project,
        {{"配置.config.json",
          "{\n"
          "    \"程序类型\": 1,\n"
          "    \"名称\": \"cons\",\n"
          "    \"作者\": \"\",\n"
          "    \"描述\": \"\",\n"
          "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
          "    \"支持库\": [\"krnln\"],\n"
          "    \"模块\": [\"" + module_name + "\"]\n"
          "}\n"},
         {"代码/main.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main\n"
          ".子程序 _启动子程序, 整数型\n"
          "    标准输出 (, 到文本 (加法 (2, 3)) ＋ 字符 (10))\n"
          "    返回 (0)\n"}});
}

// 默认档：`.e → .ec` 段表/字段断言。
Status test_b16_ec_from_e() {
    const std::string root = w13b_repo_root();
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("b16: 无法创建临时目录");
    std::string e_path;
    Status status = b16_make_minmod_e(root, directory, e_path);
    if (status.ok()) {
        const std::string out = common::path_join(directory, "minmod.ec");
        const auto start = BenchClock::now();
        const CliResult ec = run_cli({"ec", e_path, out});
        g_b16_ec_stats.e_path_ms = elapsed_ms(start, BenchClock::now());
        g_b16_ec_stats.e_path_seen = true;
        if (ec.code != 0) {
            status = fail("b16 ec: code=" + std::to_string(ec.code) + " " +
                          ec.err);
        } else if (ec.out.find("methods=2") == std::string::npos ||
                   ec.out.find("public_actions=0") == std::string::npos) {
            status = fail("b16 ec 摘要不符: " + ec.out);
        } else {
            status = b16_check_ec_layout(out, "b16 e_to_ec");
            if (status.ok()) ++g_b16_ec_stats.generated;
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 默认档：非模块工程（程序类型 1）→ 退出 3 明确报错。
Status test_b16_ec_rejects_non_module() {
    const std::string root = w13b_repo_root();
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("b16: 无法创建临时目录");
    const std::string fixture =
        w13b_absolute(common::path_join(root, "tests/fixtures/r17/console"));
    if (!common::path_exists(fixture)) {
        remove_directory_tree(directory);
        return fail("b16: 缺少 fixture tests/fixtures/r17/console");
    }
    const std::string e_path = common::path_join(directory, "console.e");
    Status status;
    const CliResult t2e = run_cli({"t2e", fixture, e_path});
    if (t2e.code != 0 || !common::path_exists(e_path)) {
        status = fail("b16: t2e console 失败 code=" +
                      std::to_string(t2e.code) + " " + t2e.err);
    } else {
        const std::string out = common::path_join(directory, "console.ec");
        const CliResult ec = run_cli({"ec", e_path, out});
        if (ec.code != 3 ||
            ec.err.find("需要易模块工程") == std::string::npos) {
            status = fail("b16 non-module: code=" +
                          std::to_string(ec.code) + " err=" + ec.err);
        } else if (common::path_exists(out)) {
            status = fail("b16 non-module: 不应生成 .ec");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// B100 R7：模块源含派生类祖先程序集变量裸名引用时，ECL 消费者在
// “名称连接”阶段报 10006；`ec` 必须在写出前拒绝，不能产出不可消费的
// `.ec`。
Status test_b16_ec_rejects_ancestor_bare_10006() {
    constexpr const char* kLabel = "r7 bare";
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail(std::string(kLabel) + ": 临时目录失败");
    Status status = w13b_write_project(
        directory,
        {{"配置.config.json",
          "{\"程序类型\":1000,\"名称\":\"r7bare\",\"支持库\":[\"krnln\"],"
          "\"模块\":[]}\n"},
         {"代码/基.class.e.txt",
          ".版本 2\n.支持库 krnln\n.程序集 基, 公开\n"
          ".程序集变量 n, 整数型\n"
          ".子程序 读n, 整数型, 公开\n    返回 (n)\n"},
         {"代码/派生.class.e.txt",
          ".版本 2\n.支持库 krnln\n.程序集 派生, 公开, 派生\n"
          ".继承 基\n.子程序 读祖, 整数型, 公开\n    返回 (n)\n"},
         {"代码/main.static.e.txt",
          ".版本 2\n.支持库 krnln\n.程序集 main\n"
          ".子程序 _启动子程序, 整数型\n    返回 (0)\n"}});
    if (status.ok()) {
        const std::string out = common::path_join(directory, "r7bare.ec");
        const CliResult ec = run_cli({"ec", directory, out});
        if (ec.code != 3) {
            status = fail(std::string(kLabel) + ": ec rc=" +
                          std::to_string(ec.code) + " err=" + ec.err);
        } else if (ec.err.find("error[ECL_10006]") == std::string::npos) {
            status = fail(std::string(kLabel) + ": 缺少 error[ECL_10006]: " +
                          ec.err);
        } else if (common::path_exists(out)) {
            status = fail(std::string(kLabel) + ": 失败仍写出 .ec");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// B100 R7：显式祖先成员访问（派生类局部变量 `d.n`）→ 消费者 10008。
Status test_b16_ec_rejects_ancestor_member_10008() {
    constexpr const char* kLabel = "r7 member";
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail(std::string(kLabel) + ": 临时目录失败");
    Status status = w13b_write_project(
        directory,
        {{"配置.config.json",
          "{\"程序类型\":1000,\"名称\":\"r7member\",\"支持库\":[\"krnln\"],"
          "\"模块\":[]}\n"},
         {"代码/基.class.e.txt",
          ".版本 2\n.支持库 krnln\n.程序集 基, 公开\n"
          ".程序集变量 n, 整数型\n"
          ".子程序 读n, 整数型, 公开\n    返回 (n)\n"},
         {"代码/派生.class.e.txt",
          ".版本 2\n.支持库 krnln\n.程序集 派生, 公开, 派生\n"
          ".继承 基\n.子程序 读祖, 整数型, 公开\n"
          "    .局部变量 d, 派生\n    返回 (d.n)\n"},
         {"代码/main.static.e.txt",
          ".版本 2\n.支持库 krnln\n.程序集 main\n"
          ".子程序 _启动子程序, 整数型\n    返回 (0)\n"}});
    if (status.ok()) {
        const std::string out = common::path_join(directory, "r7member.ec");
        const CliResult ec = run_cli({"ec", directory, out});
        if (ec.code != 3) {
            status = fail(std::string(kLabel) + ": ec rc=" +
                          std::to_string(ec.code) + " err=" + ec.err);
        } else if (ec.err.find("error[ECL_10008]") == std::string::npos) {
            status = fail(std::string(kLabel) + ": 缺少 error[ECL_10008]: " +
                          ec.err);
        } else if (common::path_exists(out)) {
            status = fail(std::string(kLabel) + ": 失败仍写出 .ec");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// B100 R7：`.e` 直读通路同样在写出前做消费者名称连接校验。
Status test_b16_ec_e_rejects_ancestor_bare_10006() {
    constexpr const char* kLabel = "r7 e bare";
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail(std::string(kLabel) + ": 临时目录失败");
    Status status = w13b_write_project(
        directory,
        {{"配置.config.json",
          "{\"程序类型\":1000,\"名称\":\"r7ebare\",\"支持库\":[\"krnln\"],"
          "\"模块\":[]}\n"},
         {"代码/基.class.e.txt",
          ".版本 2\n.支持库 krnln\n.程序集 基, 公开\n"
          ".程序集变量 n, 整数型\n"
          ".子程序 读n, 整数型, 公开\n    返回 (n)\n"},
         {"代码/派生.class.e.txt",
          ".版本 2\n.支持库 krnln\n.程序集 派生, 公开, 派生\n"
          ".继承 基\n.子程序 读祖, 整数型, 公开\n    返回 (n)\n"},
         {"代码/main.static.e.txt",
          ".版本 2\n.支持库 krnln\n.程序集 main\n"
          ".子程序 _启动子程序, 整数型\n    返回 (0)\n"}});
    if (status.ok()) {
        const std::string e_path = common::path_join(directory, "r7ebare.e");
        const CliResult t2e = run_cli({"t2e", directory, e_path});
        if (t2e.code != 0 || !common::path_exists(e_path)) {
            status = fail(std::string(kLabel) + ": t2e rc=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        } else {
            const std::string out = common::path_join(directory, "r7ebare.ec");
            const CliResult ec = run_cli({"ec", e_path, out});
            if (ec.code != 3) {
                status = fail(std::string(kLabel) + ": ec rc=" +
                              std::to_string(ec.code) + " err=" + ec.err);
            } else if (ec.err.find("error[ECL_10006]") ==
                       std::string::npos) {
                status = fail(std::string(kLabel) +
                              ": 缺少 error[ECL_10006]: " + ec.err);
            } else if (common::path_exists(out)) {
                status = fail(std::string(kLabel) + ": 失败仍写出 .ec");
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 全量档：ECL 消费者编译运行（加载生成的 .ec），stdout=5。
// ECL 环境不可用或再次 “启动易语言超时(-17)” 时记录跳过，不判 FAIL。
Status test_b16_ecl_consumer() {
    const std::string ecl = w27d2_ecl_path();
    const std::string epath = w27d2_epath();
    if (ecl.empty() || !common::path_exists(epath)) {
        ++g_b16_ec_stats.ecl_skipped;
        return {};
    }
    const std::string root = w13b_repo_root();
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("b16: 无法创建临时目录");
    Status status;
    std::string e_path;
    status = b16_make_minmod_e(root, directory, e_path);
    const std::string ec_path = common::path_join(directory, "minmod.ec");
    if (status.ok()) {
        const CliResult ec = run_cli({"ec", e_path, ec_path});
        if (ec.code != 0 || !common::path_exists(ec_path)) {
            status = fail("b16 ecl: ec 生成失败 code=" +
                          std::to_string(ec.code) + " " + ec.err);
        }
    }
    const std::string project = common::path_join(directory, "cons");
    if (status.ok()) status = b16_write_consumer(project, "minmod.ec");
    if (status.ok()) {
        auto bytes = common::read_all(ec_path);
        if (!bytes.ok()) {
            status = bytes.status();
        } else if (auto written = common::write_all(
                       common::path_join(project, "minmod.ec"),
                       bytes.value());
                   !written.ok()) {
            status = written;
        }
    }
    const std::string cons_e = common::path_join(project, "cons.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, cons_e});
        if (t2e.code != 0) {
            status = fail("b16 ecl: t2e 消费者失败 code=" +
                          std::to_string(t2e.code) + " " + t2e.err);
        }
    }
    if (status.ok()) {
        const std::string exe_path = common::path_join(directory, "cons_ecl.exe");
        int code = 0;
        std::string output;
        if (auto run = run_process_capture(
                ecl,
                {"make", w13b_absolute(cons_e), w13b_absolute(exe_path),
                 "-epath", epath, "-s", "-nologo", "-utf8"},
                code, output);
            !run.ok()) {
            status = run;
        } else if (code == -17 ||
                   output.find("启动易语言超时") != std::string::npos ||
                   output.find("超时") != std::string::npos) {
            // ECL 环境瞬时不可用（-17 启动易语言超时）：明确跳过，不判 FAIL。
            ++g_b16_ec_stats.ecl_skipped;
            remove_directory_tree(directory);
            return {};
        } else if (output.find("编译成功") == std::string::npos ||
                   !common::path_exists(exe_path)) {
            status = fail("b16 ecl: 未编译成功 code=" + std::to_string(code) +
                          " out=" + w18_escape(output));
        } else {
            int run_code = 0;
            std::string stdout_bytes;
            if (auto run = run_executable_capture(exe_path, run_code,
                                                  stdout_bytes);
                !run.ok()) {
                status = run;
            } else if (run_code != 0 ||
                       (stdout_bytes != "5\n" && stdout_bytes != "5\r\n")) {
                status = fail("b16 ecl: 运行输出不符 rc=" +
                              std::to_string(run_code) + " out=" +
                              w18_escape(stdout_bytes));
            } else {
                ++g_b16_ec_stats.ecl_ok;
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 全量档：ecxx 自读回（生成的 .ec 被 ecxx 消费者编译运行输出 5）。
Status test_b16_ecxx_selfread() {
    const std::string root = w13b_repo_root();
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("b16: 无法创建临时目录");
    Status status;
    std::string e_path;
    status = b16_make_minmod_e(root, directory, e_path);
    const std::string ec_path = common::path_join(directory, "minmod.ec");
    if (status.ok()) {
        const CliResult ec = run_cli({"ec", e_path, ec_path});
        if (ec.code != 0 || !common::path_exists(ec_path)) {
            status = fail("b16 selfread: ec 生成失败 code=" +
                          std::to_string(ec.code) + " " + ec.err);
        }
    }
    const std::string project = common::path_join(directory, "cons");
    if (status.ok()) status = b16_write_consumer(project, "minmod.ec");
    if (status.ok()) {
        auto bytes = common::read_all(ec_path);
        if (!bytes.ok()) {
            status = bytes.status();
        } else if (auto written = common::write_all(
                       common::path_join(project, "minmod.ec"),
                       bytes.value());
                   !written.ok()) {
            status = written;
        }
    }
    if (status.ok()) {
        const std::string exe_path = common::path_join(directory, "cons_ecxx.exe");
        const CliResult exe = run_cli({"exe", project, exe_path});
        if (exe.code != 0 || !common::path_exists(exe_path)) {
            status = fail("b16 selfread: exe 编译失败 code=" +
                          std::to_string(exe.code) + " " + exe.err);
        } else {
            int run_code = 0;
            std::string stdout_bytes;
            if (auto run = run_executable_capture(exe_path, run_code,
                                                  stdout_bytes);
                !run.ok()) {
                status = run;
            } else if (run_code != 0 ||
                       (stdout_bytes != "5\n" && stdout_bytes != "5\r\n")) {
                status = fail("b16 selfread: 运行输出不符 rc=" +
                              std::to_string(run_code) + " out=" +
                              w18_escape(stdout_bytes));
            } else {
                ++g_b16_ec_stats.selfread;
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 黄金样本 Desktop/code/test2/ec.e（ECL IDE 编译的模块工程，只读输入）与
// Desktop/code/test2/ec.ec（ECL 产物）的路径。缺失时返回 false（跳过）。
bool b16_golden_paths(std::string& e_path, std::string& ide_ec) {
    const std::string desktop = w9_desktop_root();
    if (desktop.empty()) return false;
    const std::string test2 = common::path_join(desktop, "test2");
    e_path = common::path_join(test2, "ec.e");
    ide_ec = common::path_join(test2, "ec.ec");
    return common::path_exists(e_path) && common::path_exists(ide_ec);
}

// 默认档：黄金样本结构对拍（段集合/顺序/flags、+16=3、+24=1000、
// 0x0D=4×方法数、0x08=6B），允许 0x300 表/时间戳等字段差异。
Status test_b16_ec_golden_structure() {
    std::string e_path;
    std::string ide_ec;
    if (!b16_golden_paths(e_path, ide_ec)) return {};  // 外部样本缺失：跳过
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("b16 golden: 无法创建临时目录");
    const std::string gen = common::path_join(directory, "ec_gen.ec");
    Status status;
    const CliResult ec = run_cli({"ec", e_path, gen});
    if (ec.code != 0) {
        status = fail("b16 golden: ec code=" + std::to_string(ec.code) + " " +
                      ec.err);
    } else {
        status = b16_check_ec_layout(gen, "b16 golden");
    }
    container::Container gen_parsed;
    container::Container ide_parsed;
    if (status.ok()) status = gen_parsed.parse_file(gen);
    if (status.ok()) status = ide_parsed.parse_file(ide_ec);
    if (status.ok()) {
        if (gen_parsed.segment_count() != ide_parsed.segment_count()) {
            status = fail("b16 golden: 段数 " +
                          std::to_string(gen_parsed.segment_count()) +
                          " != ECL " +
                          std::to_string(ide_parsed.segment_count()));
        }
    }
    if (status.ok()) {
        for (std::size_t i = 0; i < gen_parsed.segment_count(); ++i) {
            const container::SegmentHeader& left = gen_parsed.segments()[i];
            const container::SegmentHeader& right = ide_parsed.segments()[i];
            if (left.type_tag != right.type_tag ||
                left.flags != right.flags) {
                status = fail("b16 golden: 第 " + std::to_string(i) +
                              " 段类型/flags 与 ECL 产物不一致");
                break;
            }
        }
    }
    if (status.ok()) {
        const auto ide_system = ide_parsed.data(0);
        if (ide_system.size() < 28 || b16_u32(ide_system, 16) != 3 ||
            b16_u32(ide_system, 24) != 1000) {
            status = fail("b16 golden: ECL ec.ec +16/+24 不是 3/1000");
        }
    }
    if (status.ok()) {
        const bool has_actions =
            b16_find(gen_parsed, 0x0B007319u) != gen_parsed.segment_count();
        if (has_actions) {
            status = fail("b16 golden: ec.e 无公开类，不应写 0x0B");
        } else {
            ++g_b16_ec_stats.golden;
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 全量档：黄金样本可载入/可调用（ECL 消费者调用公开 add；ECL 不可用时
// 用 ecxx 消费者验证）。stdout=5。
Status test_b16_ec_golden_consumer() {
    std::string e_path;
    std::string ide_ec;
    if (!b16_golden_paths(e_path, ide_ec)) return {};  // 外部样本缺失：跳过
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("b16 golden: 无法创建临时目录");
    const std::string ec_path = common::path_join(directory, "ec_gen.ec");
    Status status;
    const CliResult ec = run_cli({"ec", e_path, ec_path});
    if (ec.code != 0 || !common::path_exists(ec_path)) {
        status = fail("b16 golden: ec 生成失败 code=" +
                      std::to_string(ec.code) + " " + ec.err);
    }
    const std::string project = common::path_join(directory, "cons");
    if (status.ok()) {
        status = w13b_write_project(
            project,
            {{"配置.config.json",
              "{\n"
              "    \"程序类型\": 1,\n"
              "    \"名称\": \"consgold\",\n"
              "    \"作者\": \"\",\n"
              "    \"描述\": \"\",\n"
              "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
              "    \"支持库\": [\"krnln\"],\n"
              "    \"模块\": [\"ec_gen.ec\"]\n"
              "}\n"},
             {"代码/main.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 main\n"
              ".子程序 _启动子程序, 整数型\n"
              "    标准输出 (, 到文本 (add (2, 3)) ＋ 字符 (10))\n"
              "    返回 (0)\n"}});
    }
    if (status.ok()) {
        auto bytes = common::read_all(ec_path);
        if (!bytes.ok()) {
            status = bytes.status();
        } else if (auto written = common::write_all(
                       common::path_join(project, "ec_gen.ec"),
                       bytes.value());
                   !written.ok()) {
            status = written;
        }
    }
    // ecxx 消费者（自读回/可调用）。
    if (status.ok()) {
        const std::string exe_path = common::path_join(directory, "cons_ecxx.exe");
        const CliResult exe = run_cli({"exe", project, exe_path});
        if (exe.code != 0 || !common::path_exists(exe_path)) {
            status = fail("b16 golden: ecxx exe 失败 code=" +
                          std::to_string(exe.code) + " " + exe.err);
        } else {
            int run_code = 0;
            std::string stdout_bytes;
            if (auto run = run_executable_capture(exe_path, run_code,
                                                  stdout_bytes);
                !run.ok()) {
                status = run;
            } else if (run_code != 0 ||
                       (stdout_bytes != "5\n" && stdout_bytes != "5\r\n")) {
                status = fail("b16 golden: ecxx 运行不符 rc=" +
                              std::to_string(run_code) + " out=" +
                              w18_escape(stdout_bytes));
            } else {
                ++g_b16_ec_stats.selfread;
            }
        }
    }
    // ECL 消费者：环境不可用/超时跳过（不 FAIL）。
    const std::string ecl = w27d2_ecl_path();
    const std::string epath = w27d2_epath();
    if (status.ok() && !ecl.empty() && common::path_exists(epath)) {
        const std::string cons_e = common::path_join(project, "cons.e");
        const CliResult t2e = run_cli({"t2e", project, cons_e});
        if (t2e.code != 0) {
            status = fail("b16 golden: t2e 消费者失败 code=" +
                          std::to_string(t2e.code) + " " + t2e.err);
        } else {
            const std::string exe_path =
                common::path_join(directory, "cons_ecl.exe");
            int code = 0;
            std::string output;
            if (auto run = run_process_capture(
                    ecl,
                    {"make", w13b_absolute(cons_e), w13b_absolute(exe_path),
                     "-epath", epath, "-s", "-nologo", "-utf8"},
                    code, output);
                !run.ok()) {
                status = run;
            } else if (code == -17 ||
                       output.find("启动易语言超时") != std::string::npos ||
                       output.find("超时") != std::string::npos) {
                ++g_b16_ec_stats.ecl_skipped;
            } else if (output.find("编译成功") == std::string::npos ||
                       !common::path_exists(exe_path)) {
                status = fail("b16 golden: ECL 未编译成功 code=" +
                              std::to_string(code) + " out=" +
                              w18_escape(output));
            } else {
                int run_code = 0;
                std::string stdout_bytes;
                if (auto run = run_executable_capture(exe_path, run_code,
                                                      stdout_bytes);
                    !run.ok()) {
                    status = run;
                } else if (run_code != 0 ||
                           (stdout_bytes != "5\n" &&
                            stdout_bytes != "5\r\n")) {
                    status = fail("b16 golden: ECL 运行不符 rc=" +
                                  std::to_string(run_code) + " out=" +
                                  w18_escape(stdout_bytes));
                } else {
                    ++g_b16_ec_stats.ecl_ok;
                }
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// C23-5（R23-R2 规则 A）：`选择`/`多项选择` 的字节集目标把 ArrayHint
// 穿透到分支字面量数组；整数目标不穿透（负例），结构成员左值仍不标记
// （规则 B 本批不做）。证据 tmp/r23-r2/arrhint2.tree。
Status test_c23_select_array_hint() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("c23 select hint: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json",
          "{\n"
          "  \"程序类型\": 1,\n"
          "  \"名称\": \"c23_select_hint\",\n"
          "  \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
          "  \"支持库\": [\"krnln\"],\n"
          "  \"模块\": []\n"
          "}\n"},
         {"代码/main.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main\n"
          ".子程序 _启动子程序, 整数型\n"
          ".局部变量 s, 字节集\n"
          ".局部变量 n, 整数型\n"
          ".局部变量 m, 字节集\n"
          ".局部变量 x, 盒子\n"
          "    s ＝ 选择 (真, { 4, 5 }, { 6 })\n"
          "    n ＝ 选择 (真, { 1, 2 }, { 3 })\n"
          "    m ＝ 多项选择 (1, { 7 }, { 8 })\n"
          "    x.b ＝ { 1, 2, 3 }\n"
          "    x.n ＝ { 1, 2, 3 }\n"
          "    返回 (0)\n"
          ".子程序 取选择字节集, 字节集\n"
          "    返回 (选择 (真, { 9, 10 }, { 11 }))\n"
          ".数据类型 盒子\n"
          ".成员 b, 字节集\n"
          ".成员 n, 整数型\n"}});
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const CliResult tree =
        run_cli({"parse-txt", w13b_absolute(project), "--format=tree"});
    remove_directory_tree(directory);
    if (tree.code != 0) {
        return fail("c23 select hint: parse-txt code=" +
                    std::to_string(tree.code) + " err=" + tree.err);
    }
    const auto count = [&tree](std::string_view needle) {
        std::size_t total = 0;
        for (std::size_t pos = 0;
             (pos = tree.out.find(needle, pos)) != std::string::npos;
             pos += needle.size()) {
            ++total;
        }
        return total;
    };
    // 字节集目标：s 两分支 + m 两分支 + 返回两分支 = 6。
    const std::size_t hinted = count("hint=2");
    if (hinted != 6) {
        return fail("c23 select hint: hint=2 次数=" +
                    std::to_string(hinted) + " out=" + tree.out);
    }
    // 负例：整数目标 n 两分支 + 结构成员 x.b/x.n 字面量保持 Unknown。
    const std::size_t unknown = count("hint=0");
    if (unknown != 4) {
        return fail("c23 select hint: hint=0 次数=" +
                    std::to_string(unknown) + " out=" + tree.out);
    }
    return {};
}

// W8：深层括号表达式 / 深层块嵌套是合法的“坏样本”——递归下降必须
// 有深度闸门，返回带文件行号的伪装代码诊断，而不是栈溢出崩溃。
Status test_w8_depth_guards() {
    const auto run_case = [](const std::string& label,
                             const std::string& method_body) -> Status {
        const std::string directory = w13b_make_directory();
        if (directory.empty()) return fail(label + ": 无法创建临时目录");
        const std::vector<std::pair<std::string, std::string>> files = {
            {"代码/deep.static.e.txt",
             ".版本 2\n.支持库 krnln\n\n.程序集 deep\n\n"
             ".子程序 f, 整数型\n" + method_body + "    返回 (0)\n"},
        };
        const Status wrote = w13b_write_project(directory, files);
        if (!wrote.ok()) {
            remove_directory_tree(directory);
            return wrote;
        }
        text::ParseTxtOptions options;
        auto parsed = text::parse_txt(directory, options);
        remove_directory_tree(directory);
        if (!parsed.ok()) {
            return fail(label + ": parse_txt 失败: " +
                        parsed.status().to_string());
        }
        const text::ParseTxtProject& project = parsed.value();
        if (project.raw_lines == 0) {
            return fail(label + ": 未生成伪装代码行（深度闸门未触发）");
        }
        bool has_code = false;
        for (const ast::Diagnostic& diagnostic : project.program.diagnostics) {
            if (diagnostic.message.find("PARSE_DISGUISED_CODE") !=
                std::string::npos) {
                has_code = true;
                break;
            }
        }
        if (!has_code) return fail(label + ": 缺少 PARSE_DISGUISED_CODE 诊断");
        return {};
    };

    std::string deep_expr = "    返回 ";
    deep_expr.append(20000, '(');
    deep_expr += "1";
    deep_expr.append(20000, ')');
    deep_expr += "\n";
    if (auto status = run_case("深层括号", deep_expr); !status.ok()) {
        return status;
    }

    std::string deep_block;
    for (int i = 0; i < 20000; ++i) deep_block += "    .如果真 (真)\n";
    for (int i = 0; i < 20000; ++i) deep_block += "    .如果真结束\n";
    return run_case("深层块", deep_block);
}

// T4d：`.语句标志` 保真与注释前导空格回环。
// 解析 → emit_txt → 再解析：Comment 文本（含前导空格）与 6A flags 不变。
Status test_t4d_stmt_flags_comment() {
    const std::string root = w13b_repo_root();
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("t4d flags: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", "{\"程序类型\":1,\"名称\":\"flags\"}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.程序集 main\n.子程序 _启动子程序, 整数型\n"
         ".局部变量 x, 整数型\n"
         "    ' x\n"
         "    '  x\n"
         "    '   x\n"
         "    .语句标志 1\n"
         "    x ＝ 1\n"
         "    .语句标志 3\n"
         "    返回 (0)\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    if (!parsed.ok()) {
        remove_directory_tree(directory);
        return fail("t4d flags: parse_txt 失败: " +
                    parsed.status().to_string());
    }
    const text::ParseTxtProject& project = parsed.value();
    if (project.raw_lines != 0) {
        remove_directory_tree(directory);
        return fail("t4d flags: raw_lines != 0");
    }
    const auto inspect = [](const ast::Program& program,
                            std::vector<std::string>& comments,
                            std::uint32_t& assign_flags,
                            std::uint32_t& return_flags) -> bool {
        if (program.methods.empty()) return false;
        const ast::Stmt* body =
            ast::stmt_at(program, program.methods[0].body);
        if (body == nullptr || body->kind != ast::StmtKind::Block) return false;
        bool have_assign = false;
        bool have_return = false;
        for (std::uint32_t i = 0; i < body->kids.count; ++i) {
            const ast::Stmt* stmt = ast::stmt_at(
                program, program.arena.stmt_children[body->kids.begin + i]);
            if (stmt == nullptr) return false;
            if (stmt->kind == ast::StmtKind::Comment) {
                comments.emplace_back(ast::string_at(program, stmt->text));
            } else if (stmt->kind == ast::StmtKind::Assign) {
                const ast::NodeExtra* extra =
                    ast::extra_at(program, stmt->extra);
                assign_flags = extra != nullptr ? extra->flags : 0;
                have_assign = true;
            } else if (stmt->kind == ast::StmtKind::Return) {
                const ast::NodeExtra* extra =
                    ast::extra_at(program, stmt->extra);
                return_flags = extra != nullptr ? extra->flags : 0;
                have_return = true;
            }
        }
        return have_assign && have_return;
    };
    std::vector<std::string> comments;
    std::uint32_t assign_flags = 0;
    std::uint32_t return_flags = 0;
    if (!inspect(project.program, comments, assign_flags, return_flags) ||
        comments.size() != 3 || comments[0] != "x" || comments[1] != " x" ||
        comments[2] != "  x" || assign_flags != 1 || return_flags != 3) {
        remove_directory_tree(directory);
        return fail("t4d flags: 解析结果不符（comments=" +
                    std::to_string(comments.size()) + " assign=" +
                    std::to_string(assign_flags) + " return=" +
                    std::to_string(return_flags) + "）");
    }
    model::ProgramSegment segment = text::make_program_segment(project);
    model::ResourceSegment resources;
    text::EmitTxtOptions emit_options;
    emit_options.meta = project.meta;
    emit_options.project_dir = root;
    auto emitted =
        text::emit_txt(project.program, segment, resources, emit_options);
    remove_directory_tree(directory);
    if (!emitted.ok()) {
        return fail("t4d flags: emit_txt 失败: " +
                    emitted.status().to_string());
    }
    std::vector<std::pair<std::string, std::string>> emitted_files;
    bool flags_seen = false;
    bool comment_seen = false;
    for (const text::TextFile& file : emitted.value().files) {
        const std::string content(
            reinterpret_cast<const char*>(file.bytes.data()), file.bytes.size());
        if (w13b_ends_with(file.path, ".e.txt")) {
            if (content.find(".语句标志 1") != std::string::npos &&
                content.find(".语句标志 3") != std::string::npos) {
                flags_seen = true;
            }
            if (content.find("'   x") != std::string::npos &&
                content.find("'  x") != std::string::npos) {
                comment_seen = true;
            }
        }
        emitted_files.emplace_back(file.path, content);
    }
    if (!flags_seen || !comment_seen) {
        return fail("t4d flags: emit_txt 未输出 .语句标志 或注释前导空格");
    }
    const std::string roundtrip_dir = w13b_make_directory();
    if (roundtrip_dir.empty()) return fail("t4d flags: 无法创建回环目录");
    status = w13b_write_project(roundtrip_dir, emitted_files);
    if (!status.ok()) {
        remove_directory_tree(roundtrip_dir);
        return status;
    }
    auto reparsed = text::parse_txt(roundtrip_dir, options);
    remove_directory_tree(roundtrip_dir);
    if (!reparsed.ok()) {
        return fail("t4d flags: 回环 parse_txt 失败: " +
                    reparsed.status().to_string());
    }
    std::vector<std::string> rt_comments;
    std::uint32_t rt_assign = 0;
    std::uint32_t rt_return = 0;
    if (!inspect(reparsed.value().program, rt_comments, rt_assign, rt_return) ||
        rt_comments != comments || rt_assign != assign_flags ||
        rt_return != return_flags) {
        return fail("t4d flags: emit→parse 回环不一致");
    }
    return {};
}

// ---------- 调试模式：`ec --debug-build` / `epk --debug-build` ----------

bool dbg_contains_bytes(std::span<const std::uint8_t> bytes,
                        std::span<const std::uint8_t> needle) {
    if (needle.empty()) return true;
    if (needle.size() > bytes.size()) return false;
    for (std::size_t i = 0; i + needle.size() <= bytes.size(); ++i) {
        if (std::equal(needle.begin(), needle.end(), bytes.begin() + i)) {
            return true;
        }
    }
    return false;
}

bool dbg_contains_text(std::span<const std::uint8_t> bytes,
                       std::string_view needle) {
    const std::span<const std::uint8_t> pattern(
        reinterpret_cast<const std::uint8_t*>(needle.data()), needle.size());
    return dbg_contains_bytes(bytes, pattern);
}

// 在 `.ec` 程序段中按名/迁移备注定位 `_临时子程序`（私有方法的 name 被
// 清空，原名进入 `_-@S<...>` 备注）。
const model::Method* dbg_find_temporary_method(
    const model::ProgramSegment& segment) {
    for (const model::Method& method : segment.methods) {
        if (method.name == "_临时子程序" ||
            method.remark.find("_临时子程序") != std::string::npos) {
            return &method;
        }
    }
    return nullptr;
}

Status dbg_parse_ec_temp_sections(const std::string& path,
                                  std::span<const std::uint8_t> marker,
                                  std::span<const std::uint8_t> stub,
                                  bool expect_stub, std::string_view label) {
    container::Container parsed;
    if (auto status = parsed.parse_file(path); !status.ok()) {
        return fail(std::string(label) + ": " + status.to_string());
    }
    const std::size_t index = b16_find(parsed, 0x03007319u);
    if (index == parsed.segment_count()) {
        return fail(std::string(label) + ": 缺 0x300");
    }
    auto program = model::ProgramSegment::parse(parsed.data(index));
    if (!program.ok()) {
        return fail(std::string(label) + ": " + program.status().to_string());
    }
    const model::Method* temp = dbg_find_temporary_method(program.value());
    if (temp == nullptr) {
        return fail(std::string(label) + ": 未找到 _临时子程序");
    }
    const std::vector<std::uint8_t>& seg5 = temp->sections.data[5];
    const bool is_stub = seg5.size() == stub.size() &&
                         std::equal(stub.begin(), stub.end(), seg5.begin());
    if (expect_stub) {
        if (!is_stub) {
            return fail(std::string(label) + ": 发布版 _临时子程序 不是 19B 空桩"
                        " size=" + std::to_string(seg5.size()));
        }
        if (dbg_contains_bytes(seg5, marker)) {
            return fail(std::string(label) + ": 发布版空桩含调试标记");
        }
    } else {
        if (is_stub) {
            return fail(std::string(label) + ": 调试版 _临时子程序 仍是 19B 空桩");
        }
        if (!dbg_contains_bytes(seg5, marker)) {
            return fail(std::string(label) + ": 调试版方法体缺标记 size=" +
                        std::to_string(seg5.size()));
        }
    }
    return {};
}

Status dbg_write_module_project(const std::string& project,
                                std::string_view name,
                                std::string_view code) {
    return w13b_write_project(
        project,
        {{"配置.config.json",
          std::string("{\"程序类型\":1000,\"名称\":\"") + std::string(name) +
              "\",\"作者\":\"\",\"描述\":\"\",\"版本\":{\"主版本\":1,"
              "\"次版本\":0},\"支持库\":[\"krnln\"],\"模块\":[]}\n"},
         {"代码/main.e.txt", std::string(code)}});
}

Status dbg_write_consumer(const std::string& project,
                          std::string_view module_file) {
    return w13b_write_project(
        project,
        {{"配置.config.json",
          std::string("{\"程序类型\":1,\"名称\":\"cons\",\"作者\":\"\","
                      "\"描述\":\"\",\"版本\":{\"主版本\":1,\"次版本\":0},"
                      "\"支持库\":[\"krnln\"],\"模块\":[\"") +
              std::string(module_file) + "\"]}\n"},
         {"代码/main.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main\n"
          ".子程序 _启动子程序, 整数型\n"
          "    标准输出 (, “MAIN” ＋ 字符 (10))\n"
          "    返回 (0)\n"}});
}

Status dbg_copy_file(const std::string& from, const std::string& to) {
    auto bytes = common::read_all(from);
    if (!bytes.ok()) return bytes.status();
    return common::write_all(to, bytes.value());
}

// 全量档：2026-12-05 起 `ec --debug-build` 统一生成可运行 exe，不写 `.ec`。
// 发布 `ec` 行为不变（仍写 `.ec`、清空 `_临时子程序`）；debug 输出路径把
// `.ec` 替换为 `.exe`，`_临时子程序` 方法体保留但只在显式调用时执行。
Status test_debug_build_ec_temp() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("debug ec: 无法创建临时目录");
    const std::string project = common::path_join(directory, "mod");
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    _临时子程序 ()\n"
        "    标准输出 (, “MAIN” ＋ 字符 (10))\n"
        "    返回 (0)\n"
        ".子程序 _临时子程序, , , 临时子程序\n"
        "    输出调试文本 (“MODTEMP”)\n";
    Status status = dbg_write_module_project(project, "dbgmod", code);
    const std::string e_path = common::path_join(directory, "mod.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("debug ec: t2e 失败 code=" +
                          std::to_string(t2e.code) + " " + t2e.err);
        }
    }
    const std::string rel_ec = common::path_join(directory, "mod_rel.ec");
    const std::string dbg_ec = common::path_join(directory, "mod_dbg.ec");
    const std::string dbg_exe = common::path_join(directory, "mod_dbg.exe");
    if (status.ok()) {
        // 发布：写 .ec；debug：写 .exe，不写 .ec。
        const CliResult rel = run_cli({"ec", e_path, rel_ec});
        const CliResult dbg = run_cli({"ec", "--debug-build", e_path, dbg_ec});
        if (rel.code != 0 || dbg.code != 0) {
            status = fail("debug ec: .e 通路 code=" +
                          std::to_string(rel.code) + "/" +
                          std::to_string(dbg.code) + " " + rel.err + dbg.err);
        } else if (!common::path_exists(rel_ec) ||
                   common::path_exists(dbg_ec) ||
                   !common::path_exists(dbg_exe)) {
            status = fail("debug ec: 输出路径未替换为 .exe（或写了 .ec）");
        } else if (dbg.out.find("mod_dbg.exe") == std::string::npos ||
                   dbg.out.find("debug_build=on") == std::string::npos) {
            status = fail("debug ec: 未打印实际 exe 路径: " + dbg.out);
        }
    }
    // 环境变量与 txt 目录通路同样输出 exe。
    const std::string env_exe = common::path_join(directory, "mod_env.exe");
    const std::string txt_exe = common::path_join(directory, "mod_txt.exe");
    if (status.ok()) {
        const char* saved = std::getenv("ECXX_DEBUG_BUILD");
        const std::string saved_value = saved == nullptr ? "" : saved;
        _putenv("ECXX_DEBUG_BUILD=1");
        const CliResult env = run_cli(
            {"ec", e_path, common::path_join(directory, "mod_env.ec")});
        const std::string restore =
            saved == nullptr ? "ECXX_DEBUG_BUILD="
                             : "ECXX_DEBUG_BUILD=" + saved_value;
        _putenv(restore.c_str());
        if (env.code != 0 || !common::path_exists(env_exe)) {
            status = fail("debug ec: env 通路未产出 exe, code=" +
                          std::to_string(env.code) + " " + env.err);
        }
    }
    if (status.ok()) {
        const CliResult txt =
            run_cli({"ec", "--debug-build", project,
                     common::path_join(directory, "mod_txt.ec")});
        if (txt.code != 0 || !common::path_exists(txt_exe)) {
            status = fail("debug ec: txt 通路未产出 exe, code=" +
                          std::to_string(txt.code) + " " + txt.err);
        }
    }
    // 发布 `.ec` 的 `_临时子程序` 仍是空桩（行为不变）。
    static constexpr std::uint8_t kStub[19] = {
        0x6A, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x01};
    static constexpr std::uint8_t kMarker[] = {'M', 'O', 'D', 'T', 'E', 'M',
                                               'P'};
    if (status.ok()) {
        status = dbg_parse_ec_temp_sections(rel_ec, kMarker, kStub, true,
                                            "debug ec rel");
    }
    // debug exe 运行：`_临时子程序` 被显式调用 → MODTEMP + MAIN。
    if (status.ok()) {
        int exit_code = -1;
        std::string output;
        if (auto run =
                run_executable_capture(dbg_exe, exit_code, output);
            !run.ok()) {
            status = run;
        } else if (exit_code != 0 ||
                   output.find("MODTEMP") == std::string::npos ||
                   output.find("MAIN") == std::string::npos) {
            status = fail("debug ec: debug exe 运行 exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 默认档：2026-12-05 起 `--debug-build` 统一生成可运行 exe。
// 非 debug `epk` 行为不变（写 `.epk` + 声明 `.ec`，发布裁剪）；
// debug `epk` 把输出扩展名替换为 `.exe`，不写 EPK/声明 `.ec`，运行可见
// `输出调试文本`。
Status test_debug_build_epk_temp() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("debug epk: 无法创建临时目录");
    const std::string project = common::path_join(directory, "mod");
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    输出调试文本 (“EPKDBG”)\n"
        "    返回 (0)\n"
        ".子程序 _临时子程序, , , 临时子程序\n"
        "    输出调试文本 (“EPKTEMP”)\n";
    Status status = dbg_write_module_project(project, "dbgepk", code);
    const std::string rel = common::path_join(directory, "rel.epk");
    const std::string dbg = common::path_join(directory, "dbg.epk");
    const std::string dbg_exe = common::path_join(directory, "dbg.exe");
    const std::string rel_decl = common::path_join(directory, "rel.ec");
    const std::string dbg_decl = common::path_join(directory, "dbg.ec");
    if (status.ok()) {
        const CliResult r = run_cli({"epk", project, rel});
        const CliResult d = run_cli({"epk", "--debug-build", project, dbg});
        if (r.code != 0 || d.code != 0) {
            status = fail("debug epk: code=" + std::to_string(r.code) + "/" +
                          std::to_string(d.code) + " " + r.err + d.err);
        } else if (d.out.find("debug_build=on") == std::string::npos ||
                   d.out.find("dbg.exe") == std::string::npos) {
            status = fail("debug epk: 未打印实际 exe 路径: " + d.out);
        }
    }
    if (status.ok()) {
        if (common::path_exists(dbg) || common::path_exists(dbg_decl)) {
            status = fail("debug epk: 不应写 .epk/.ec");
        } else if (!common::path_exists(dbg_exe) ||
                   !common::path_exists(rel) ||
                   !common::path_exists(rel_decl)) {
            status = fail("debug epk: 产物缺失（期望 dbg.exe + rel.epk/.ec）");
        }
    }
    if (status.ok()) {
        auto rel_bytes = common::read_all(rel);
        if (!rel_bytes.ok()) {
            status = rel_bytes.status();
        } else {
            const std::span<const std::uint8_t> rel_span = rel_bytes.value();
            static constexpr std::uint8_t kCall197[] = {0xBB, 0x14, 0x03, 0x00,
                                                        0x00};
            if (dbg_contains_text(rel_span, "EPKDBG") ||
                dbg_contains_text(rel_span, "EPKTEMP") ||
                dbg_contains_bytes(rel_span, kCall197)) {
                status = fail("debug epk: 发布版含调试命令/临时子程序");
            }
        }
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string output;
        if (auto run =
                run_executable_capture(dbg_exe, exit_code, output);
            !run.ok()) {
            status = run;
        } else if (exit_code != 0 ||
                   output.find("EPKDBG") == std::string::npos) {
            status = fail("debug epk: debug exe 运行 exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 默认档：不支持的调试通路明确拒绝（rc=2，诊断点名选项）；ec/epk 用法行
// 公开 `--debug-build`。
Status test_debug_build_rejects_unsupported() {
    for (const char* command : {"linux", "link-image", "loader-exe"}) {
        const CliResult result = run_cli({command, "--debug-build"});
        if (result.code != 2 ||
            result.err.find("不支持 --debug-build") == std::string::npos) {
            return fail(std::string("debug reject ") + command + ": code=" +
                        std::to_string(result.code) + " err=" + result.err);
        }
    }
    const CliResult ec_usage = run_cli({"ec"});
    if (ec_usage.code != 2 ||
        ec_usage.err.find("--debug-build") == std::string::npos) {
        return fail("debug usage ec: code=" +
                    std::to_string(ec_usage.code) + " err=" + ec_usage.err);
    }
    const CliResult epk_usage = run_cli({"epk"});
    if (epk_usage.code != 2 ||
        epk_usage.err.find("--debug-build") == std::string::npos) {
        return fail("debug usage epk: code=" +
                    std::to_string(epk_usage.code) + " err=" + epk_usage.err);
    }
    return {};
}

constexpr TestCase kDebugBuildTests[] = {
    {"ec_temp", TestGroup::kEmit, &test_debug_build_ec_temp, true},
    {"epk_temp", TestGroup::kEmit, &test_debug_build_epk_temp},
    {"reject_unsupported", TestGroup::kEmit,
     &test_debug_build_rejects_unsupported},
};

constexpr TestCase kB16EcTests[] = {
    {"e_to_ec", TestGroup::kEmit, &test_b16_ec_from_e},
    {"reject_non_module", TestGroup::kEmit, &test_b16_ec_rejects_non_module},
    {"reject_ancestor_bare", TestGroup::kEmit,
     &test_b16_ec_rejects_ancestor_bare_10006},
    {"reject_ancestor_member", TestGroup::kEmit,
     &test_b16_ec_rejects_ancestor_member_10008},
    {"e_reject_ancestor_bare", TestGroup::kEmit,
     &test_b16_ec_e_rejects_ancestor_bare_10006},
    {"golden_structure", TestGroup::kEmit, &test_b16_ec_golden_structure},
    {"ecl_consumer", TestGroup::kEmit, &test_b16_ecl_consumer, true},
    {"ecxx_selfread", TestGroup::kEmit, &test_b16_ecxx_selfread, true},
    {"golden_consumer", TestGroup::kEmit, &test_b16_ec_golden_consumer, true},
};

// dump-methods：未公开缺名条目按序号补显示名（仅显示/文件名，不写回）。
Status test_dump_display_names_helper() {
    const auto reject = [](std::string_view what) {
        return fail(std::string("dump_display_names: ") + std::string(what));
    };
    if (!is_missing_name("")) return reject("空名应视为缺名");
    if (!is_missing_name(" \t\r\n")) return reject("全空白应视为缺名");
    if (!is_missing_name("\xEF\xBF\xBD")) return reject("U+FFFD 应视为缺名");
    if (is_missing_name("子程序")) return reject("合法中文名不应缺名");
    if (is_missing_name("foo_1")) return reject("合法 ASCII 名不应缺名");

    const auto make_method = [](std::uint32_t owner, std::uint32_t attr,
                                std::string name) {
        model::Method method;
        method.owner = owner;
        method.attr = attr;
        method.name = std::move(name);
        return method;
    };
    const auto add_var = [](model::VariableTable& table, std::string name) {
        model::Variable var;
        var.name = std::move(name);
        table.vars.push_back(std::move(var));
    };

    std::vector<model::Method> methods;
    methods.push_back(make_method(1, 0, ""));       // 子程序1
    methods.push_back(make_method(1, 0, "   "));    // 子程序2
    model::Method with_vars = make_method(1, 0, "");  // 子程序3
    add_var(with_vars.params, "");
    add_var(with_vars.params, "x");
    add_var(with_vars.params, "  ");
    add_var(with_vars.locals, "");
    add_var(with_vars.locals, "");
    add_var(with_vars.locals, "局部");
    methods.push_back(std::move(with_vars));
    methods.push_back(make_method(1, model::kMethodPublicAttr, ""));
    methods.push_back(make_method(1, 0, "合法子程序"));
    methods.push_back(make_method(2, 0, ""));  // 另一程序集重新从 1 计

    const auto names = compute_dump_display_names(methods);
    if (names.size() != methods.size()) return reject("数量不符");
    if (names[0].method != "子程序1") return reject("owner1 首个回退名");
    if (names[1].method != "子程序2") return reject("owner1 第二个回退名");
    if (names[2].method != "子程序3") return reject("owner1 第三个回退名");
    if (!names[3].method.empty()) return reject("公开缺名不应改名也不计数");
    if (names[4].method != "合法子程序") return reject("合法方法名被改写");
    if (names[5].method != "子程序1") return reject("不同程序集应从 1 重计");

    const std::vector<std::string> expected_params = {"参数1", "x", "参数3"};
    const std::vector<std::string> expected_locals = {
        "局部变量1", "局部变量2", "局部"};
    if (names[2].params != expected_params) return reject("参数回退名不符");
    if (names[2].locals != expected_locals) return reject("局部变量回退名不符");
    if (!names[0].params.empty() || !names[0].locals.empty()) {
        return reject("无参数/局部时不应产生条目");
    }
    return {};
}

// edge.e 的 ICoreWebView2DevToolsProtocolEventReceiver 有 1 个非公开空名
// 方法（tag 67178389，segments [4,0,0,0,0,19]）：dump 应显示 子程序1。
Status test_dump_methods_edge_display_name() {
    const std::string code_root = w9_desktop_root();
    if (code_root.empty()) return {};
    const std::string edge =
        common::path_join(common::path_join(code_root, "test2"), "edge.e");
    if (!common::path_exists(edge)) return {};  // 外部样本缺失：跳过
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("dump-methods edge: 临时目录失败");
    const std::string out_dir = common::path_join(directory, "dump");
    const auto result =
        run_cli({"dump-methods", w13b_absolute(edge), w13b_absolute(out_dir)});
    const auto cleanup_fail = [&](std::string message) {
        remove_directory_tree(directory);
        return fail(std::move(message));
    };
    if (result.code != 0) {
        return cleanup_fail("dump-methods edge: rc=" +
                            std::to_string(result.code) + " err=" + result.err);
    }
    auto bytes = common::read_all(common::path_join(out_dir, "manifest.json"));
    if (!bytes.ok()) {
        return cleanup_fail("dump-methods edge: 读 manifest 失败: " +
                            bytes.status().to_string());
    }
    const std::string text(bytes.value().begin(), bytes.value().end());
    auto root = common::json::parse(text);
    if (!root.ok()) {
        return cleanup_fail("dump-methods edge: manifest JSON 解析失败");
    }
    const common::json::Value* methods = root.value().find("methods");
    if (methods == nullptr || !methods->is_array()) {
        return cleanup_fail("dump-methods edge: manifest 缺 methods 数组");
    }
    constexpr std::int64_t kEmptyNameTag = 67178389;
    const common::json::Value* target = nullptr;
    for (const common::json::Value& item : methods->items()) {
        const common::json::Value* tag = item.find("tag");
        if (tag != nullptr && tag->is_number() &&
            tag->as_int64(-1) == kEmptyNameTag) {
            target = &item;
            break;
        }
    }
    if (target == nullptr) {
        return cleanup_fail("dump-methods edge: 未找到 tag 67178389");
    }
    const common::json::Value* name = target->find("method");
    if (name == nullptr || !name->is_string() ||
        name->as_string() != "子程序1") {
        return cleanup_fail("dump-methods edge: 空名方法未显示为 子程序1");
    }
    const common::json::Value* assembly = target->find("assembly");
    if (assembly == nullptr || !assembly->is_string() ||
        assembly->as_string() !=
            "ICoreWebView2DevToolsProtocolEventReceiver") {
        return cleanup_fail("dump-methods edge: 程序集名不符");
    }
    const std::string segment_path = common::path_join(
        out_dir, assembly->as_string() + "__子程序1__seg0.bin");
    if (!common::path_exists(segment_path)) {
        return cleanup_fail("dump-methods edge: 文件名未含 子程序1");
    }
    remove_directory_tree(directory);
    return {};
}

// B 批：文本裸名调用优先非成员全局库命令。
// 样本证据：接单 `.e` 的 `取文本(“...”, ...)` REF = spec#12（GetText，
// category=4 全局命令）；krnln 同名 #489 是文本类型成员命令（category=-1）。
// 文本只有名字，parse_txt 的命令目录不得让先加载的 krnln 成员命令遮蔽
// 后加载库的全局命令，否则非窗口程序集绑定成员命令后 codegen 报
// “requires a receiver”。
Status test_txt_command_prefers_non_member() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) {
        return fail("txt_command_pref: 无法创建临时目录");
    }
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"cmdpref\","
         "\"支持库\":[\"krnln\",\"spec\"]}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.支持库 krnln\n.支持库 spec\n.程序集 main\n"
         ".子程序 f, 文本型\n"
         "    返回 (取文本 (“%s”, “x”))\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return fail("txt_command_pref: 写工程失败: " + status.to_string());
    }
    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    remove_directory_tree(directory);
    if (!parsed.ok()) {
        return fail("txt_command_pref: parse 失败: " +
                    parsed.status().to_string());
    }
    const ast::Program& program = parsed.value().program;
    // parse 期会先建占位 Variable 引用再解析为库命令，目录里可能同时
    // 保留占位条目；只取真正解析成命令的引用。
    const ast::Ref* found = nullptr;
    for (const ast::Ref& ref : program.arena.refs) {
        if (ast::string_at(program, ref.name) != "取文本") continue;
        if (ref.kind == ast::RefKind::Lib ||
            ref.kind == ast::RefKind::Core) {
            found = &ref;
            break;
        }
    }
    if (found == nullptr) {
        return fail("txt_command_pref: 未找到 取文本 库命令引用");
    }
    if (found->kind != ast::RefKind::Lib || found->tag != 12) {
        return fail("txt_command_pref: 期望 spec#12 全局命令，实际 kind=" +
                    std::string(ast::ref_kind_name(found->kind)) +
                    " tag=" + std::to_string(found->tag));
    }
    return {};
}

// 易语言**不允许链式赋值**：`a ＝ b ＝ 选择(...)` 中第一个 `＝` 是赋值，
// 后续 `＝` 是表达式内的“等于”比较（op 38）。AST 必须是
//   Assign(a, Binary(＝, b, Select(...)))
// 而不是 AssignChain。只有显式 `连续赋值 (...)` 才生成 AssignChain。
Status test_txt_double_equal_assign_is_compare() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("双等号: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"双等号\",\"支持库\":[\"krnln\"]}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.支持库 krnln\n\n.程序集 main\n"
         ".子程序 测试, 逻辑型\n"
         ".局部变量 a, 逻辑型\n"
         ".局部变量 b, 逻辑型\n"
         "    a ＝ b ＝ 选择 (真, 1, 2)\n"
         "    返回 (a)\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    remove_directory_tree(directory);
    if (!parsed.ok()) {
        return fail("双等号 parse_txt: " + parsed.status().to_string());
    }
    const ast::Program& program = parsed.value().program;
    if (program.methods.empty()) return fail("双等号: 缺少方法");
    const ast::Stmt* body = ast::stmt_at(program, program.methods[0].body);
    if (body == nullptr || body->kind != ast::StmtKind::Block) {
        return fail("双等号: 方法体不是 Block");
    }
    if (body->kids.count == 0) return fail("双等号: 方法体为空");
    const ast::Stmt* stmt = ast::stmt_at(
        program, program.arena.stmt_children[body->kids.begin]);
    if (stmt == nullptr) return fail("双等号: 首语句缺失");
    if (stmt->kind != ast::StmtKind::Assign) {
        return fail("双等号: 首个 = 应为 Assign，实际 " +
                    std::string(ast::stmt_kind_name(stmt->kind)));
    }
    const ast::Expr* rhs = ast::expr_at(program, stmt->expr_b);
    if (rhs == nullptr || rhs->kind != ast::ExprKind::Binary) {
        return fail("双等号: 后续 = 应为比较 Binary 表达式");
    }
    const ast::Ref* op = ast::ref_at(program, rhs->ref);
    if (op == nullptr || op->tag != 38) {
        return fail("双等号: 比较运算符应为 ＝（tag 38）");
    }
    if (rhs->kids.count != 2) {
        return fail("双等号: 比较表达式实参数不为 2");
    }
    const ast::Expr* right = ast::expr_at(
        program, program.arena.expr_children[rhs->kids.begin + 1]);
    if (right == nullptr || right->kind != ast::ExprKind::CallExpr) {
        return fail("双等号: `b ＝ 选择(...)` 右侧应为 选择 调用");
    }
    return {};
}

// ============================================================
// GBK 可表示性：t2e / check / exe 统一默认严格，--lossy-gbk 有损替换。
// 临时工程：方法内注释含 U+1D40（ᵀ），字符串常量含 emoji。
// ============================================================
Status write_gbk_unencodable_project(const std::string& directory) {
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"gbk\",\"支持库\":[\"krnln\"]}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.支持库 krnln\n\n.程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 t, 文本型\n"
         "    ' 梯度 dW2ᵀ · dlogits\n"
         "    t ＝ \"A😀B\"\n"
         "    返回 (0)\n"},
    };
    return w13b_write_project(directory, files);
}

Status test_gbk_unencodable_t2e() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("gbk t2e: 无法创建临时目录");
    Status status = write_gbk_unencodable_project(directory);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return fail("gbk t2e: 写工程失败: " + status.to_string());
    }
    const std::string out_e = common::path_join(directory, "out.e");
    const CliResult strict = run_cli({"t2e", directory, out_e});
    if (strict.code != 3) {
        remove_directory_tree(directory);
        return fail("gbk t2e: 严格模式期望 rc=3，实际 " +
                    std::to_string(strict.code) + " err=" + strict.err);
    }
    if (strict.err.find("U+1D40") == std::string::npos ||
        strict.err.find("_启动子程序") == std::string::npos ||
        strict.err.find("备注") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("gbk t2e: 严格诊断缺少定位: " + strict.err);
    }
    // 诊断 message 必须是 UTF-8：片段中的中文/· 按原 UTF-8 输出，
    // 不得混入 GBK 字节或 U+FFFD 替换字符。
    if (!common::is_valid_utf8(strict.err)) {
        remove_directory_tree(directory);
        return fail("gbk t2e: 诊断不是合法 UTF-8: " + strict.err);
    }
    if (strict.err.find("梯度") == std::string::npos ||
        strict.err.find("·") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("gbk t2e: 片段中文/· 不可读: " + strict.err);
    }
    if (strict.err.find("\xEF\xBF\xBD") != std::string::npos) {
        remove_directory_tree(directory);
        return fail("gbk t2e: 片段含 U+FFFD 替换字符: " + strict.err);
    }
    const CliResult lossy =
        run_cli({"t2e", "--lossy-gbk", directory, out_e});
    if (lossy.code != 0) {
        remove_directory_tree(directory);
        return fail("gbk t2e: --lossy-gbk 期望 rc=0，实际 " +
                    std::to_string(lossy.code) + " err=" + lossy.err);
    }
    if (lossy.err.find("lossy-gbk") == std::string::npos ||
        lossy.err.find("共替换") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("gbk t2e: 缺少有损替换汇总: " + lossy.err);
    }
    const std::string text_dir = common::path_join(directory, "txt");
    const CliResult e2t = run_cli({"e2t", out_e, text_dir});
    if (e2t.code != 0) {
        remove_directory_tree(directory);
        return fail("gbk t2e: e2t 回读失败 rc=" +
                    std::to_string(e2t.code) + " err=" + e2t.err);
    }
    auto bytes = common::read_all(
        common::path_join(text_dir, "代码/main.static.e.txt"));
    if (!bytes.ok()) {
        remove_directory_tree(directory);
        return fail("gbk t2e: 读取回读文本失败");
    }
    const std::string text(
        reinterpret_cast<const char*>(bytes.value().data()),
        bytes.value().size());
    if (text.find("dW2?") == std::string::npos ||
        text.find("A?B") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("gbk t2e: 回读文本未出现 '?' 替换");
    }
    if (text.find("ᵀ") != std::string::npos ||
        text.find("😀") != std::string::npos) {
        remove_directory_tree(directory);
        return fail("gbk t2e: 回读文本仍含不可表示字符");
    }
    remove_directory_tree(directory);
    return {};
}

Status test_gbk_unencodable_check_exe() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("gbk check: 无法创建临时目录");
    Status status = write_gbk_unencodable_project(directory);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return fail("gbk check: 写工程失败: " + status.to_string());
    }
    const CliResult check = run_cli({"check", directory});
    if (check.code != 3) {
        remove_directory_tree(directory);
        return fail("gbk check: 期望 rc=3，实际 " +
                    std::to_string(check.code) + " err=" + check.err);
    }
    if (check.err.find("U+1D40") == std::string::npos ||
        check.err.find("_启动子程序") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("gbk check: 诊断缺少定位: " + check.err);
    }
    const std::string out_exe = common::path_join(directory, "out.exe");
    const CliResult exe = run_cli({"exe", directory, out_exe});
    if (exe.code != 3) {
        remove_directory_tree(directory);
        return fail("gbk exe: 期望 rc=3，实际 " +
                    std::to_string(exe.code) + " err=" + exe.err);
    }
    if (exe.err.find("U+1D40") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("gbk exe: 诊断缺少 U+1D40: " + exe.err);
    }
    // --lossy-gbk：2 个不可表示字段（注释 U+1D40、字符串常量 U+1F600）
    // 打印 2 条警告，summary 的 warnings 必须计入这 2 条。
    const CliResult lossy = run_cli({"check", "--lossy-gbk", directory});
    if (lossy.code != 0) {
        remove_directory_tree(directory);
        return fail("gbk check lossy: 期望 rc=0，实际 " +
                    std::to_string(lossy.code) + " err=" + lossy.err);
    }
    const std::size_t warnings_at = lossy.out.find("warnings=");
    if (warnings_at == std::string::npos) {
        remove_directory_tree(directory);
        return fail("gbk check lossy: summary 缺少 warnings: " + lossy.out);
    }
    const std::size_t warnings_end = lossy.out.find(' ', warnings_at);
    const std::string warnings_text =
        lossy.out.substr(warnings_at + 9,
                         warnings_end == std::string::npos
                             ? std::string::npos
                             : warnings_end - warnings_at - 9);
    if (warnings_text != "2") {
        remove_directory_tree(directory);
        return fail("gbk check lossy: warnings 未计入 lossy（期望 2，实际 " +
                    warnings_text + "）: " + lossy.out);
    }
    const CliResult lossy_json =
        run_cli({"check", "--json", "--lossy-gbk", directory});
    if (lossy_json.code != 0 ||
        lossy_json.out.find("\"warnings\": 2") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("gbk check lossy --json: warnings 计数不一致: " +
                    lossy_json.out);
    }
    remove_directory_tree(directory);
    return {};
}

Status test_gbk_lossy_noop_bytes() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("gbk noop: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":1,\"名称\":\"gbk_noop\",\"支持库\":[\"krnln\"]}\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n.支持库 krnln\n\n.程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 t, 文本型\n"
         "    ' 中文注释\n"
         "    t ＝ \"你好\"\n"
         "    返回 (0)\n"},
    };
    Status status = w13b_write_project(directory, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return fail("gbk noop: 写工程失败: " + status.to_string());
    }
    const std::string plain_e = common::path_join(directory, "plain.e");
    const std::string lossy_e = common::path_join(directory, "lossy.e");
    const CliResult plain = run_cli({"t2e", directory, plain_e});
    const CliResult lossy =
        run_cli({"t2e", "--lossy-gbk", directory, lossy_e});
    if (plain.code != 0 || lossy.code != 0) {
        remove_directory_tree(directory);
        return fail("gbk noop: t2e 失败 plain=" + std::to_string(plain.code) +
                    " lossy=" + std::to_string(lossy.code) + " err=" +
                    lossy.err);
    }
    auto plain_bytes = common::read_all(plain_e);
    auto lossy_bytes = common::read_all(lossy_e);
    remove_directory_tree(directory);
    if (!plain_bytes.ok() || !lossy_bytes.ok()) {
        return fail("gbk noop: 读取产物失败");
    }
    if (plain_bytes.value() != lossy_bytes.value()) {
        return fail("gbk noop: --lossy-gbk 无替换时产物字节变化");
    }
    if (lossy.err.find("lossy-gbk") != std::string::npos) {
        return fail("gbk noop: 无替换时不应输出 lossy 警告: " + lossy.err);
    }
    return {};
}

Status test_gbk_unencodable_exe_lossy() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("gbk exe lossy: 无法创建临时目录");
    Status status = write_gbk_unencodable_project(directory);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return fail("gbk exe lossy: 写工程失败: " + status.to_string());
    }
    const std::string out_exe = common::path_join(directory, "lossy.exe");
    const CliResult exe =
        run_cli({"exe", "--lossy-gbk", directory, out_exe});
    remove_directory_tree(directory);
    if (exe.code != 0) {
        return fail("gbk exe lossy: 期望 rc=0，实际 " +
                    std::to_string(exe.code) + " err=" + exe.err);
    }
    if (exe.err.find("lossy-gbk") == std::string::npos) {
        return fail("gbk exe lossy: 缺少 lossy 警告: " + exe.err);
    }
    return {};
}

constexpr TestCase kW13BTests[] = {
    {"probes", TestGroup::kEmit, &test_w13b_probes},
    {"resource_manifest_codec", TestGroup::kEmit,
     &test_resource_manifest_codec},
    {"resource_manifest_missing", TestGroup::kEmit,
     &test_resource_manifest_missing},
    {"resource_autosynth_no_manifest", TestGroup::kEmit,
     &test_resource_autosynth_no_manifest},
    {"resource_autosynth_explicit_text", TestGroup::kEmit,
     &test_resource_autosynth_explicit_text},
    {"resource_manifest_whitelist", TestGroup::kEmit,
     &test_resource_manifest_whitelist},
    {"resource_manifest_autotext", TestGroup::kEmit,
     &test_resource_manifest_autotext},
    {"resource_manifest_long_cjk_path", TestGroup::kEmit,
     &test_resource_manifest_long_cjk_path},
    {"resource_autosynth_collision", TestGroup::kEmit,
     &test_resource_autosynth_collision},
    {"strict_module_sha", TestGroup::kEmit, &test_strict_module_sha_verify},
    {"examples", TestGroup::kEmit, &test_w13b_examples},
    {"coverage", TestGroup::kEmit, &test_w13b_coverage},
    {"unresolved", TestGroup::kEmit, &test_w13b_unresolved},
    {"module_specs", TestGroup::kEmit, &test_w13b_module_specs},
    {"module_emit", TestGroup::kEmit, &test_w13b_module_emit},
    {"module_records_17", TestGroup::kEmit, &test_w13b_module_records_17},
    {"module_flags_write", TestGroup::kEmit, &test_w13b_module_flags_write},
    {"module_flags_roundtrip", TestGroup::kEmit,
     &test_w13b_module_flags_roundtrip},
    {"module_default_string", TestGroup::kEmit,
     &test_w13b_module_default_string},
    {"cli", TestGroup::kCli, &test_w13b_cli},
    {"mixed_files", TestGroup::kCli, &test_mixed_txt_files},
    {"roundtrip", TestGroup::kEmit, &test_w13b_roundtrip, true},
    {"w13c_blocks", TestGroup::kEmit, &test_w13c_blocks},
    {"w30_judge_chain", TestGroup::kEmit, &test_w30_judge_chain},
    {"t50_text_code_mixed", TestGroup::kEmit, &test_t50_text_code_mixed},
    {"t50_group_segment", TestGroup::kEmit, &test_t50_group_segment},
    {"t50_group_tree_roundtrip", TestGroup::kEmit,
     &test_t50_group_tree_roundtrip},
    {"b103_if_else_marker", TestGroup::kEmit, &test_b103_if_else_marker},
    {"module_decl_discovery", TestGroup::kEmit, &test_module_decl_discovery},
    {"module_decl_flags", TestGroup::kEmit, &test_module_decl_flags},
    {"module_decl_const_priority", TestGroup::kEmit,
     &test_module_decl_const_priority},
    {"module_decls_retention", TestGroup::kEmit, &test_module_decls_retention},
    {"n4_block_headers", TestGroup::kEmit, &test_n4_block_headers},
    {"r13_n4_group_header", TestGroup::kEmit,
     &test_r13_n4_group_header_roundtrip},
    {"r13_n4_dup_dll", TestGroup::kEmit, &test_r13_n4_dup_dll_equiv},
    {"r13_n4_dup_const", TestGroup::kEmit, &test_r13_n4_dup_const_equiv},
    {"r13_p2_win_unit_property", TestGroup::kEmit,
     &test_r13_p2_txt_win_unit_property},
    {"r13_p2_mixed_literal_array", TestGroup::kEmit,
     &test_r13_p2_mixed_literal_array_10039},
    {"r13_p2_check_class_tag", TestGroup::kEmit,
     &test_r13_p2_check_class_tag_preserved},
    // C23-5：选择/多项选择 分支字面量数组 ArrayHint 穿透（规则 A）。
    {"c23_select_array_hint", TestGroup::kEmit, &test_c23_select_array_hint},
    // W8：深层括号/深层块递归深度闸门（不得栈溢出）。
    {"w8_depth_guards", TestGroup::kEmit, &test_w8_depth_guards},
    // T4d：`.语句标志` flags 保真 + 注释前导空格回环。
    {"t4d_flags_comment", TestGroup::kEmit, &test_t4d_stmt_flags_comment},
    // B104：方法体内空行 ↔ IDE 19B 空语句（Empty）。
    {"blank_line_empty_ast", TestGroup::kEmit, &test_blank_line_empty_ast},
    {"blank_line_empty_sixseg", TestGroup::kCli,
     &test_blank_line_empty_sixseg},
    {"tail_empty_single_method", TestGroup::kCli,
     &test_tail_empty_single_method},
    {"tail_empty_multi_method", TestGroup::kCli,
     &test_tail_empty_multi_method},
    {"middle_consecutive_empty_roundtrip", TestGroup::kCli,
     &test_middle_consecutive_empty_roundtrip},
    // 2026-12-18：FromTxt 方法根条件块尾 Empty / 空方法 19B Empty / 用户形态。
    {"t2e_method_tail_condition_empty", TestGroup::kCli,
     &test_t2e_method_tail_condition_empty},
    {"t2e_empty_method_empty", TestGroup::kCli,
     &test_t2e_empty_method_empty},
    {"t2e_user_shape_old_e2t", TestGroup::kCli,
     &test_t2e_user_shape_old_e2t},
    {"strict_empty_roundtrip", TestGroup::kCli,
     &test_strict_empty_roundtrip},
    {"ide3_blank_sixseg", TestGroup::kCli, &test_ide3_blank_sixseg, true},
    {"b104_negative_literal_fold", TestGroup::kCli,
     &test_b104_negative_literal_fold},
    // B104：文本工程方法出现顺序 = 类方法声明序（e2t 写入/txt 读取）。
    {"b104_e2t_text_method_order", TestGroup::kEmit,
     &test_b104_e2t_text_method_order},
    {"b104_text_method_decl_order", TestGroup::kCli,
     &test_b104_text_method_decl_order},
    // B 批：裸 `取文本` 绑定 spec 全局命令（非 krnln 成员命令）。
    {"txt_command_prefers_non_member", TestGroup::kEmit,
     &test_txt_command_prefers_non_member},
    // 双等号：首个 = 赋值、后续 = 比较（不是 AssignChain）。
    {"txt_double_equal_assign_compare", TestGroup::kEmit,
     &test_txt_double_equal_assign_is_compare},
    // GBK 可表示性：严格定位 / --lossy-gbk 有损替换 / 无替换不改字节。
    {"gbk_unencodable_t2e", TestGroup::kCli, &test_gbk_unencodable_t2e},
    {"gbk_unencodable_check_exe", TestGroup::kCli,
     &test_gbk_unencodable_check_exe},
    {"gbk_lossy_noop_bytes", TestGroup::kCli, &test_gbk_lossy_noop_bytes},
    {"gbk_unencodable_exe_lossy", TestGroup::kCli,
     &test_gbk_unencodable_exe_lossy, true},
};
void RegisterTextTests(TestRegistry& registry) {
    registry.add("W13", kW13Tests);
    registry.add("W13B", kW13BTests);
    registry.add("B16", kB16EcTests);
    registry.add("DEBUG", kDebugBuildTests);
}

}  // namespace detail
}  // namespace ecxx::cli
