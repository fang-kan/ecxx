// ecxx — test_e2e_w37_w22.cpp W11/W40/W37/W22
// 批 51：自 src/cli/tests/test_e2e.cpp 纯移动拆分；测试名/注册顺序/full_only 不变。
#include "cli/tests/test_internal.h"

#include <cstdlib>

namespace ecxx::cli {
namespace detail {

// ---------- W11：返回值检查的 .e 直接 exe 通路 ----------

Status w11_write_bad_return_e(const std::string& path) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    ast::Expr text;
    text.kind = ast::ExprKind::Literal;
    text.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Text);
    text.text = builder.intern("文本");
    const ast::ExprId text_id = builder.add_expr(text);

    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    ret.expr_a = text_id;
    const ast::StmtId ret_id = builder.add_stmt(ret);

    const ast::StmtId statements[] = {ret_id};
    ast::Stmt root;
    root.kind = ast::StmtKind::Block;
    root.kids = builder.add_stmt_children(statements);
    const ast::StmtId body_id = builder.add_stmt(root);

    ast::Method method;
    method.name = builder.intern("_启动子程序");
    method.tag = 0x04010001u;
    method.owner = 0x09010001u;
    method.ret_type = 0x80000301u;  // 整数型
    method.body = body_id;
    method.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(method);

    ast::Assembly assembly;
    assembly.name = builder.intern("main");
    assembly.tag = 0x09010001u;
    assembly.methods = ast::Range{0, 1};
    program.assemblies.push_back(assembly);

    writer::ContainerWriteRequest request;
    request.program = &program;
    auto written = writer::write_container(request);
    if (!written.ok()) return written.status();
    return common::write_all(
        path, std::span<const std::uint8_t>(written.value()));
}

Status test_w11_return_type_dot_e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w11: cannot create temp directory");
    const std::string e_path = common::path_join(directory, "w11_bad.e");
    const std::string exe_path = common::path_join(directory, "w11_bad.exe");
    Status status = w11_write_bad_return_e(e_path);
    if (status.ok()) {
        // .e 直接 exe 通路必须报 ECL_10044 并返回 3，且不得产出 exe。
        auto result = run_cli({"exe", e_path, exe_path});
        if (result.code != 3) {
            status = fail("w11 dot_e: exe code=" +
                          std::to_string(result.code) + " out=" + result.out +
                          " err=" + result.err);
        } else if (result.err.find("ECL_10044") == std::string::npos ||
                   result.err.find("不能将“文本型”数据转换到“整数型”数据。") ==
                       std::string::npos) {
            status = fail("w11 dot_e: missing ECL_10044 diagnostic, err=" +
                          result.err);
        } else if (common::path_exists(exe_path)) {
            status = fail("w11 dot_e: produced exe despite return error");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- W40：类型检查缺口（docs/reference/type-check-gaps.md） ----------
//
// ECL 1.2.5.7 实测向量（探针 tmp/typecheck-gaps-075236）：
//   P0  `.e` 直接 exe 必须与 txt/check 一致跑 CallChecker（含可达性门控）；
//   P2  多维数组连续下标（a[1][2]）按同一数组元素类型做赋值检查；
//   P3  空字面量数组 `{}` 定型为“整数型 数组”；非常量成员报 10040。

// t2e 生成 `.e` 后直接 exe，要求编译期失败并给出指定 ECL 码。
Status w40_expect_dot_e_reject(const std::string& project,
                               const std::string& directory,
                               const char* label, const char* code,
                               const char* message_part,
                               std::string& detail) {
    const std::string e_path =
        common::path_join(directory, std::string(label) + ".e");
    auto t2e = run_cli({"t2e", project, e_path});
    if (t2e.code != 0) {
        detail = "t2e code=" + std::to_string(t2e.code) + " err=" + t2e.err;
        return fail(std::string("w40 ") + label + ": " + detail);
    }
    const std::string exe_path =
        common::path_join(directory, std::string(label) + ".exe");
    const CliResult exe = run_cli({"exe", e_path, exe_path});
    detail = exe.err;
    if (exe.code != 3) {
        return fail(std::string("w40 ") + label + ": exe code=" +
                    std::to_string(exe.code) + " err=" + exe.err);
    }
    if (exe.err.find(code) == std::string::npos ||
        exe.err.find(message_part) == std::string::npos) {
        return fail(std::string("w40 ") + label + ": missing " + code + "/" +
                    message_part + " err=" + exe.err);
    }
    if (common::path_exists(exe_path)) {
        return fail(std::string("w40 ") + label +
                    ": produced exe despite type error");
    }
    return {};
}

// 编译期拒绝用例（不链接，默认自测快速跑）。
Status test_w40_typecheck_reject() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w40: cannot create temp directory");
    Status status;

    // 1) P0：可达方法内 加入成员(整数数组, "a")：txt check 与 .e exe 都报
    //    10044（修复前 .e exe 接受）。
    {
        const std::string project = common::path_join(directory, "call");
        status = w20d_build_project(
            project, "W40 .e 实参检查", "",
            "    .局部变量 a, 整数型, , \"1\"\n"
            "    加入成员 (a, “a”)\n");
        if (status.ok()) {
            const CliResult check = run_cli({"check", project});
            if (check.code != 1 ||
                check.out.find("ECL_10044") == std::string::npos) {
                status = fail("w40 call: txt check code=" +
                              std::to_string(check.code) + " out=" +
                              check.out);
            }
        }
        if (status.ok()) {
            std::string detail;
            status = w40_expect_dot_e_reject(
                project, directory, "call_reject", "ECL_10044",
                "不能将“文本型”数据转换到“整数型”数据。", detail);
        }
    }

    // 2) P2：二维/三维数组元素赋文本 -> 10044（修复前只保留一维漏报）。
    if (status.ok()) {
        const std::string project = common::path_join(directory, "multidim");
        status = w20d_build_project(
            project, "W40 多维数组元素检查", "",
            "    .局部变量 a, 整数型, , \"2,3\"\n"
            "    .局部变量 b, 整数型, , \"2,3,4\"\n"
            "    a [1] [2] ＝ “文本”\n"
            "    b [1] [2] [3] ＝ “文本”\n");
        if (status.ok()) {
            const CliResult check = run_cli({"check", project});
            if (check.code != 1 ||
                check.out.find("ECL_10044") == std::string::npos) {
                status = fail("w40 multidim: txt check code=" +
                              std::to_string(check.code) + " out=" +
                              check.out);
            }
        }
        if (status.ok()) {
            std::string detail;
            status = w40_expect_dot_e_reject(
                project, directory, "multidim_reject", "ECL_10044",
                "不能将“文本型”数据转换到“整数型”数据。", detail);
        }
    }

    // 3) P3：字节集数组元素。`{}`/`{3,4}` -> 10044；`{x}` -> 10040。
    if (status.ok()) {
        const std::string project = common::path_join(directory, "byteset");
        status = w20d_build_project(
            project, "W40 字节集数组元素", "",
            "    .局部变量 b, 字节集, , \"0\"\n"
            "    .局部变量 x, 字节型\n"
            "    加入成员 (b, {})\n"
            "    加入成员 (b, {x})\n"
            "    加入成员 (b, {3, 4})\n");
        if (status.ok()) {
            const CliResult check = run_cli({"check", project});
            const std::string all = check.out + check.err;
            if (check.code != 1 ||
                all.find("ECL_10044") == std::string::npos ||
                all.find("整数型 数组") == std::string::npos ||
                all.find("字节型 数组") == std::string::npos ||
                all.find("ECL_10040") == std::string::npos ||
                all.find("未定义错误。") == std::string::npos) {
                status = fail("w40 byteset: txt check code=" +
                              std::to_string(check.code) + " out=" + all);
            }
        }
        if (status.ok()) {
            std::string detail;
            status = w40_expect_dot_e_reject(
                project, directory, "byteset_reject", "ECL_10044",
                "整数型 数组", detail);
        }
    }

    remove_directory_tree(directory);
    return status;
}

// 编译成功/运行对拍用例（需要链接，--full 跑）。
Status test_w40_typecheck_accept_run() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w40 run: cannot create temp directory");
    Status status;

    const auto run_dot_e = [&directory](const std::string& project,
                                        const char* label,
                                        const std::string& expected) -> Status {
        const std::string e_path =
            common::path_join(directory, std::string(label) + ".e");
        auto t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            return fail(std::string("w40 run ") + label + ": t2e code=" +
                        std::to_string(t2e.code) + " err=" + t2e.err);
        }
        const std::string exe_path =
            common::path_join(directory, std::string(label) + ".exe");
        const CliResult exe = run_cli({"exe", e_path, exe_path});
        if (exe.code != 0 ||
            !exe_build_ok(exe.out)) {
            return fail(std::string("w40 run ") + label +
                        ": .e exe code=" + std::to_string(exe.code) +
                        " out=" + exe.out + " err=" + exe.err);
        }
        if (expected.empty()) return {};  // 只验证编译成功
        int exit_code = -1;
        std::string output;
        if (auto run_status =
                run_executable_capture(exe_path, exit_code, output);
            !run_status.ok()) {
            return run_status;
        }
        if (exit_code != 0 || output != expected) {
            return fail(std::string("w40 run ") + label + ": stdout=" +
                        w18_escape(output) + " exit=" +
                        std::to_string(exit_code));
        }
        return {};
    };

    // 1) 可达性门控：不可达方法内 加入成员(整数数组, "a")、加入成员(字节集,
    //    {x}) 都不报（ECL 实测：后者的 10040 同样受门控）。
    if (status.ok()) {
        const std::string project = common::path_join(directory, "unreach");
        status = w20d_build_project(
            project, "W40 不可达门控",
            ".子程序 坏, , , 不可达\n"
            "    .局部变量 a, 整数型, , \"1\"\n"
            "    .局部变量 b, 字节集, , \"0\"\n"
            "    .局部变量 x, 字节型\n"
            "    加入成员 (a, “a”)\n"
            "    加入成员 (b, {x})\n",
            "    .局部变量 t, 整数型\n"
            "    t ＝ 1\n"
            "    标准输出 (, 到文本 (t) ＋ 字符 (10))\n");
        if (status.ok()) {
            const CliResult check = run_cli({"check", project});
            if (check.code != 0) {
                status = fail("w40 unreach: txt check code=" +
                              std::to_string(check.code) + " out=" +
                              check.out + check.err);
            }
        }
        if (status.ok()) {
            std::string output;
            status = w20d_compile_run("w40_unreach_txt", project, "1\r\n",
                                      output);
        }
        if (status.ok()) status = run_dot_e(project, "unreach", "1\r\n");
    }

    // 2) 合法 加入成员(整数数组, 1)：txt 与 .e 都成功且运行输出 2。
    if (status.ok()) {
        const std::string project = common::path_join(directory, "ok");
        status = w20d_build_project(
            project, "W40 合法元素检查", "",
            "    .局部变量 a, 整数型, , \"1\"\n"
            "    加入成员 (a, 1)\n"
            "    标准输出 (, 到文本 (取数组成员数 (a)) ＋ 字符 (10))\n");
        if (status.ok()) {
            std::string output;
            status = w20d_compile_run("w40_ok_txt", project, "2\r\n", output);
        }
        if (status.ok()) status = run_dot_e(project, "ok", "2\r\n");
    }

    // 3) P2：二维数组数值赋值成功，运行输出与 ECL 一致（7）。
    if (status.ok()) {
        const std::string project = common::path_join(directory, "multidim");
        status = w20d_build_project(
            project, "W40 多维数组数值赋值", "",
            "    .局部变量 a, 整数型, , \"2,3\"\n"
            "    a [1] [2] ＝ 7\n"
            "    标准输出 (, 到文本 (a [1] [2]) ＋ 字符 (10))\n");
        if (status.ok()) {
            std::string output;
            status = w20d_compile_run("w40_multidim_txt", project, "7\r\n",
                                      output);
        }
        if (status.ok()) status = run_dot_e(project, "multidim", "7\r\n");
    }

    // 4) P3：字节集变量作元素实参成功（C6/C9）——只需编译成功。
    if (status.ok()) {
        const std::string project = common::path_join(directory, "bytesetv");
        status = w20d_build_project(
            project, "W40 字节集变量元素", "",
            "    .局部变量 b, 字节集, , \"0\"\n"
            "    .局部变量 v, 字节集, , \"0\"\n"
            "    加入成员 (b, v)\n");
        if (status.ok()) {
            const CliResult check = run_cli({"check", project});
            if (check.code != 0) {
                status = fail("w40 bytesetv: txt check code=" +
                              std::to_string(check.code) + " out=" +
                              check.out + check.err);
            }
        }
        if (status.ok()) {
            const std::string txt_exe =
                common::path_join(directory, "bytesetv_txt.exe");
            const CliResult exe = run_cli({"exe", project, txt_exe});
            if (exe.code != 0 ||
                !exe_build_ok(exe.out)) {
                status = fail("w40 bytesetv: txt exe code=" +
                              std::to_string(exe.code) + " out=" + exe.out +
                              " err=" + exe.err);
            }
        }
        if (status.ok()) status = run_dot_e(project, "bytesetv", "");
    }

    remove_directory_tree(directory);
    return status;
}

// ---------- W37：发布期调试裁剪（docs/reference/debug-commands.md） ----------
//
// 正常打包规则：`输出调试文本`/`调试输出`/`暂停`（命令 state bit4）整条
// 删除且实参不求值；`_临时子程序` 方法体不编译，被调用时只剩 7 字节空桩；
// `是否为调试版`（reserved 44）内联返回假。

constexpr std::uint8_t kW37Stub[] = {0x55, 0x8B, 0xEC, 0x8B,
                                     0xE5, 0x5D, 0xC3};

Status w37_write_project(const std::string& project) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w37_release_debug_trim\",\n"
        "    \"支持库\": [\"krnln\", \"spec\"]\n"
        "}\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 spec\n"
        "\n"
        ".程序集 main, , w37 release debug trim\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    标准输出 (, “S1” ＋ 字符 (10))\n"
        "    输出调试文本 (“A”)\n"
        "    调试输出 (“B”)\n"
        "    暂停 ()\n"
        "    _临时子程序 ()\n"
        "    .如果真 (是否为调试版 ())\n"
        "        标准输出 (, “DEBUG” ＋ 字符 (10))\n"
        "    .如果真结束\n"
        "    标准输出 (, “S5” ＋ 字符 (10))\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 _临时子程序, , , 临时子程序\n"
        "    标准输出 (, “TEMP” ＋ 字符 (10))\n";
    if (auto status =
            w19_write_file(common::path_join(project, "配置.config.json"),
                           config);
        !status.ok()) {
        return status;
    }
    return w19_write_file(
        common::path_join(common::path_join(project, "代码"),
                          "main.static.e.txt"),
        code);
}

// 代码级：`_临时子程序` 只有 7 字节空桩；调试命令不进入符号/常量池。
Status test_w37_release_debug_trim() {
    // spec 元数据不可用时无法验证 state bit4（本机基线均安装；缺库跳过）。
    auto spec = libmeta::load_library("spec");
    if (!spec.ok()) return {};

    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w37: 无法创建临时目录");
    const std::string project = common::path_join(directory, "project");
    Status status = w37_write_project(project);
    ast::Program program;
    if (status.ok()) status = w16_load_txt_probe(project, program);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) {
        remove_directory_tree(directory);
        return layout.status();
    }

    const ast::Method* startup = nullptr;
    const ast::Method* temporary = nullptr;
    for (const ast::Method& method : program.methods) {
        const std::string_view name = ast::string_at(program, method.name);
        if (name == "_启动子程序") startup = &method;
        if (name == "_临时子程序") temporary = &method;
    }
    if (startup == nullptr || temporary == nullptr) {
        remove_directory_tree(directory);
        return fail("w37: 样本缺少 _启动子程序/_临时子程序");
    }

    // 用户方法表：调用点需要解析 `_临时子程序`。
    codegen::UserMethodTable methods;
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        codegen::UserMethodTarget target;
        target.tag = program.methods[i].tag;
        target.index = static_cast<std::uint32_t>(i);
        target.ret_type = program.methods[i].ret_type;
        target.name =
            std::string(ast::string_at(program, program.methods[i].name));
        target.symbol = "__ecxx_m_" + std::to_string(i);
        target.emitted = true;
        methods.by_tag.emplace(target.tag, i);
        methods.methods.push_back(std::move(target));
    }
    codegen::MethodCodegenOptions options;
    options.user_methods = &methods;

    // `_临时子程序`：方法体不编译，只有 7 字节空桩，无常量/重定位。
    auto stub = codegen::generate_method_ex(program, *temporary,
                                            layout.value(), options);
    if (!stub.ok()) {
        remove_directory_tree(directory);
        return fail("w37: _临时子程序 codegen 失败: " +
                    stub.status().to_string());
    }
    const std::vector<std::uint8_t>& stub_code = stub.value().code;
    if (stub_code.size() != sizeof(kW37Stub) ||
        !std::equal(stub_code.begin(), stub_code.end(), kW37Stub)) {
        remove_directory_tree(directory);
        return fail("w37: _临时子程序 不是 7 字节空桩，size=" +
                    std::to_string(stub_code.size()));
    }
    if (!stub.value().text_constants.empty() ||
        !stub.value().fixups.empty() ||
        !stub.value().command_symbols.empty()) {
        remove_directory_tree(directory);
        return fail("w37: _临时子程序 空桩仍登记了常量/重定位/库符号");
    }

    // `_启动子程序`：调试命令整条丢弃（无符号、无实参常量）。
    auto generated = codegen::generate_method_ex(program, *startup,
                                                 layout.value(), options);
    if (!generated.ok()) {
        remove_directory_tree(directory);
        return fail("w37: _启动子程序 codegen 失败: " +
                    generated.status().to_string());
    }
    const codegen::GeneratedMethod& method = generated.value();
    for (const std::string& symbol : method.command_symbols) {
        if (symbol == "_krnln_fnOutputDebugText" ||
            symbol == "_krnln_fnStop") {
            remove_directory_tree(directory);
            return fail("w37: 发布版仍发射调试命令符号: " + symbol);
        }
    }
    // 6 次库调用 = S1/DEBUG/S5 三条 `标准输出` + 三条 `字符`；
    // `输出调试文本`/`调试输出`/`暂停` 不得贡献任何调用或符号。
    if (method.library_calls != 6 || method.command_symbols.size() != 2) {
        remove_directory_tree(directory);
        return fail("w37: 库调用/符号计数应为 6/2，实际=" +
                    std::to_string(method.library_calls) + "/" +
                    std::to_string(method.command_symbols.size()));
    }
    // 常量池只有 S1/DEBUG/S5：调试命令实参 A/B 与 `_临时子程序` 的 TEMP
    // 都不进入产物（DEBUG 属未取分支的正常常量）。
    const auto has_constant = [&method](std::string_view text) {
        for (const codegen::TextConstant& constant : method.text_constants) {
            if (constant.bytes.size() != text.size() + 1) continue;
            if (std::equal(text.begin(), text.end(), constant.bytes.begin())) {
                return true;
            }
        }
        return false;
    };
    if (method.text_constants.size() != 3 || !has_constant("S1") ||
        !has_constant("DEBUG") || !has_constant("S5") ||
        has_constant("A") || has_constant("B") || has_constant("TEMP")) {
        remove_directory_tree(directory);
        return fail("w37: 文本常量应为 S1/DEBUG/S5，实际=" +
                    std::to_string(method.text_constants.size()));
    }
    remove_directory_tree(directory);
    return {};
}

// 运行级：t2e → exe --static → 运行，stdout 与 ECL 静态产物逐字节一致
// （S1/S5，无 A/B/TEMP、无阻塞；`是否为调试版` 走假分支）。
Status test_w37_release_debug_trim_run() {
    auto spec = libmeta::load_library("spec");
    if (!spec.ok()) return {};

    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w37 run: 无法创建临时目录");
    const std::string project = common::path_join(directory, "project");
    const std::string e_path = common::path_join(directory, "dbg.e");
    const std::string exe_path = common::path_join(directory, "dbg.exe");
    Status status = w37_write_project(project);
    if (status.ok()) {
        auto t2e = run_cli({"t2e", w13b_absolute(project),
                            w13b_absolute(e_path)});
        if (t2e.code != 0) {
            status = fail("w37 run: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    std::string stdout_bytes;
    int exit_code = -1;
    if (status.ok()) {
        auto build = run_cli({"exe", "--static", e_path, exe_path});
        if (build.code != 0 ||
            !exe_build_ok(build.out)) {
            status = fail("w37 run: exe code=" +
                          std::to_string(build.code) + " out=" + build.out +
                          " err=" + build.err);
        } else if (w18_field(build.out, " calls=") != 6 ||
                   w18_field(build.out, " texts=") != 3) {
            status = fail("w37 run: 调试命令未被裁剪 out=" + build.out);
        }
    }
    if (status.ok()) {
        status = run_executable_capture(exe_path, exit_code, stdout_bytes);
    }
    remove_directory_tree(directory);
    if (!status.ok()) return status;
    // 暂停已删除（不阻塞）；_临时子程序 是空桩；是否为调试版 为假。
    if (exit_code != 0) {
        return fail("w37 run: 退出码=" + std::to_string(exit_code));
    }
    if (stdout_bytes != "S1\r\nS5\r\n") {
        return fail("w37 run: stdout=" + w18_escape(stdout_bytes) +
                    "（期望 S1\\r\\nS5\\r\\n）");
    }
    return {};
}

// W37-P0：调试版编译期语义分叉（发布版行为由 test_w37_release_debug_trim
// 保证）：
//   1. `_临时子程序` 不再替换为 7B 空桩，正常编译并保留其文本常量；
//   2. `是否为调试版` 在表达式中内联为真（mov eax,1 = B8 01 00 00 00）；
//   3. 调试命令（输出调试文本/调试输出/暂停）不裁剪，进入正常库调用。
Status test_w37_debug_build_codegen() {
    // spec 元数据不可用时无法覆盖 `调试输出`（本机基线均安装；缺库跳过）。
    auto spec = libmeta::load_library("spec");
    if (!spec.ok()) return {};

    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w37 debug: 无法创建临时目录");
    const std::string project = common::path_join(directory, "project");
    Status status = w37_write_project(project);
    ast::Program program;
    if (status.ok()) status = w16_load_txt_probe(project, program);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) {
        remove_directory_tree(directory);
        return layout.status();
    }

    const ast::Method* startup = nullptr;
    const ast::Method* temporary = nullptr;
    for (const ast::Method& method : program.methods) {
        const std::string_view name = ast::string_at(program, method.name);
        if (name == "_启动子程序") startup = &method;
        if (name == "_临时子程序") temporary = &method;
    }
    if (startup == nullptr || temporary == nullptr) {
        remove_directory_tree(directory);
        return fail("w37 debug: 样本缺少 _启动子程序/_临时子程序");
    }

    codegen::UserMethodTable methods;
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        codegen::UserMethodTarget target;
        target.tag = program.methods[i].tag;
        target.index = static_cast<std::uint32_t>(i);
        target.ret_type = program.methods[i].ret_type;
        target.name =
            std::string(ast::string_at(program, program.methods[i].name));
        target.symbol = "__ecxx_m_" + std::to_string(i);
        target.emitted = true;
        methods.by_tag.emplace(target.tag, i);
        methods.methods.push_back(std::move(target));
    }
    codegen::MethodCodegenOptions options;
    options.user_methods = &methods;
    options.debug_build = true;

    // 1) `_临时子程序`：正常编译，不再是 7B 空桩，且含 TEMP 文本常量。
    auto temporary_code =
        codegen::generate_method_ex(program, *temporary, layout.value(),
                                    options);
    if (!temporary_code.ok()) {
        remove_directory_tree(directory);
        return fail("w37 debug: _临时子程序 codegen 失败: " +
                    temporary_code.status().to_string());
    }
    const codegen::GeneratedMethod& temp = temporary_code.value();
    if (temp.code.size() == sizeof(kW37Stub) &&
        std::equal(temp.code.begin(), temp.code.end(), kW37Stub)) {
        remove_directory_tree(directory);
        return fail("w37 debug: _临时子程序 仍是 7 字节空桩");
    }
    const auto has_text_constant = [](const codegen::GeneratedMethod& method,
                                      std::string_view text) {
        for (const codegen::TextConstant& constant : method.text_constants) {
            if (constant.bytes.size() != text.size() + 1) continue;
            if (std::equal(text.begin(), text.end(), constant.bytes.begin())) {
                return true;
            }
        }
        return false;
    };
    if (!has_text_constant(temp, "TEMP")) {
        remove_directory_tree(directory);
        return fail("w37 debug: _临时子程序 未编译其 TEMP 文本常量");
    }

    // 2) `_启动子程序`：krnln 调试命令改道到 ecxx 运行期桩（不再是 krnln
    //    库符号，也不登记进 lib0_cmdfuncs）；spec `调试输出` 不自建格式化，
    //    W37-P3 起按普通支持库命令发射（静态 `_spec_fn_Global_Trace`）。
    auto generated =
        codegen::generate_method_ex(program, *startup, layout.value(), options);
    if (!generated.ok()) {
        remove_directory_tree(directory);
        return fail("w37 debug: _启动子程序 codegen 失败: " +
                    generated.status().to_string());
    }
    const codegen::GeneratedMethod& method = generated.value();
    const auto has_fixup = [&method](std::string_view symbol) {
        return std::any_of(method.fixups.begin(), method.fixups.end(),
                           [symbol](const codegen::GlobalFixup& fixup) {
                               return fixup.symbol == symbol;
                           });
    };
    if (!has_fixup("_ecxx_debug_output_text") ||
        !has_fixup("_ecxx_debug_pause")) {
        remove_directory_tree(directory);
        return fail("w37 debug: 调试命令未改道到 _ecxx_debug_* 运行期桩");
    }
    const auto trace_fixup = std::find_if(
        method.fixups.begin(), method.fixups.end(),
        [](const codegen::GlobalFixup& fixup) {
            return fixup.symbol.find("Trace") != std::string::npos;
        });
    if (trace_fixup == method.fixups.end() ||
        trace_fixup->symbol != "_spec_fn_Global_Trace") {
        remove_directory_tree(directory);
        return fail("w37 debug: 调试输出未按普通 spec 命令发射"
                    "（期望 _spec_fn_Global_Trace）");
    }
    if (has_fixup("_ecxx_debug_trace")) {
        remove_directory_tree(directory);
        return fail("w37 debug: 调试输出仍改道到 _ecxx_debug_trace");
    }
    for (const std::string& symbol : method.command_symbols) {
        if (symbol.find("_krnln_fnOutputDebugText") != std::string::npos ||
            symbol.find("_krnln_fnStop") != std::string::npos ||
            symbol.find("Trace") != std::string::npos) {
            remove_directory_tree(directory);
            return fail("w37 debug: 改道命令仍登记库符号: " + symbol);
        }
    }
    if (!has_text_constant(method, "A") || !has_text_constant(method, "B")) {
        remove_directory_tree(directory);
        return fail("w37 debug: 调试命令实参常量未进入产物");
    }

    // 3) `是否为调试版` 内联为真：表达式中出现 mov eax,1。
    constexpr std::uint8_t kMovEax1[] = {0xB8, 0x01, 0x00, 0x00, 0x00};
    if (std::search(method.code.begin(), method.code.end(),
                    std::begin(kMovEax1), std::end(kMovEax1)) ==
        method.code.end()) {
        remove_directory_tree(directory);
        return fail("w37 debug: 是否为调试版 未内联为真（缺 B8 01 00 00 00）");
    }

    remove_directory_tree(directory);
    return {};
}

// W37-P1/P2：调试版运行期（输出、错误接管、暂停/检查）。
// 公共构建入口：写 txt 工程 → t2e → exe --debug-build（默认 LinkImage）。
// 2026-12-04：静态调试已移除（`--static` 与 `--debug-build` 互斥），
// 本组用例改走默认 LinkImage 调试路径。
Status w37p1_run_debug_project(std::string_view name, std::string_view body,
                               int& exit_code, std::string& output) {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w37p1: 无法创建临时目录");
    const std::string project = common::path_join(directory, "project");
    const std::string e_path = common::path_join(directory, "dbg.e");
    const std::string exe_path = common::path_join(directory, "dbg.exe");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"" + std::string(name) + "\",\n"
        "    \"支持库\": [\"krnln\", \"spec\"]\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        std::string code = ".版本 2\n.支持库 krnln\n.支持库 spec\n\n";
        code += std::string(body);
        status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "main.static.e.txt"),
            code);
    }
    if (status.ok()) {
        auto t2e = run_cli({"t2e", w13b_absolute(project),
                            w13b_absolute(e_path)});
        if (t2e.code != 0) {
            status = fail("w37p1: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    if (status.ok()) {
        auto build = run_cli({"exe", "--debug-build", e_path, exe_path});
        if (build.code != 0 || !exe_build_ok(build.out) ||
            build.out.find("exe: debug_build=on") == std::string::npos) {
            status = fail("w37p1: exe code=" + std::to_string(build.code) +
                          " out=" + build.out + " err=" + build.err);
        }
    }
    if (status.ok()) status = run_executable_capture(exe_path, exit_code, output);
    remove_directory_tree(directory);
    return status;
}

// 1) 默认 LinkImage 调试：`输出调试文本`（krnln 197，经 DBWIN 转发到
//    stdout）与 spec `调试输出`（spec 原生格式）都可见。
//    `查看` 现在只在已移除的静态调试 COFF 路径改道，LinkImage 调试仍会
//    弹真实对话框，故本用例不再调用。
Status test_w37_debug_output_run() {
    auto spec = libmeta::load_library("spec");
    if (!spec.ok()) return {};
    const std::string body =
        ".程序集 main, , w37 debug output\n\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    输出调试文本 (“A”)\n"
        "    调试输出 (“TXT”, 123, 真, {1, 2, 3}, 1.5)\n"
        "    返回 (0)\n";
    int exit_code = -1;
    std::string output;
    Status status =
        w37p1_run_debug_project("w37p1_output", body, exit_code, output);
    if (!status.ok()) return status;
    if (exit_code != 0) {
        return fail("w37p1 output: 退出码=" + std::to_string(exit_code) +
                    " out=" + w18_escape(output));
    }
    if (output.find("* A") == std::string::npos) {
        return fail("w37p1 output: 缺少输出调试文本行, 输出=" +
                    w18_escape(output));
    }
    // spec Trace 原生格式：文本加 GBK 全角引号、` | ` 分隔。
    const std::string trace_prefix =
        "* \xA1\xB0TXT\xA1\xB1 | 123 | ";
    if (output.find(trace_prefix) == std::string::npos) {
        return fail("w37p1 output: 缺少调试输出原生格式行, 输出=" +
                    w18_escape(output));
    }
    return {};
}

// 2) 调试版 `是否为调试版()` 为真；`_临时子程序` 打进产物但不自动执行。
Status test_w37_debug_temp_version_run() {
    auto spec = libmeta::load_library("spec");
    if (!spec.ok()) return {};
    const std::string body =
        ".程序集 main, , w37 debug temp\n\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    .如果真 (是否为调试版 ())\n"
        "        标准输出 (, “DEBUG” ＋ 字符 (10))\n"
        "    .如果真结束\n"
        "    标准输出 (, “END” ＋ 字符 (10))\n"
        "    返回 (0)\n\n"
        ".子程序 _临时子程序, , , 临时子程序\n"
        "    标准输出 (, “TEMP” ＋ 字符 (10))\n";
    int exit_code = -1;
    std::string output;
    Status status =
        w37p1_run_debug_project("w37p1_temp", body, exit_code, output);
    if (!status.ok()) return status;
    if (exit_code != 0) {
        return fail("w37p1 temp: 退出码=" + std::to_string(exit_code) +
                    " out=" + w18_escape(output));
    }
    if (output != "DEBUG\r\nEND\r\n") {
        return fail("w37p1 temp: stdout=" + w18_escape(output) +
                    "（期望 DEBUG\\r\\nEND\\r\\n，且不自动执行 _临时子程序）");
    }
    return {};
}

// 3) 运行错误接管（默认 LinkImage 调试）：空数组 `a[1]` → 不挂起、
//    错误经 642 回调走 197 输出，krnln 以 -1 退出。
Status test_w37_debug_runtime_error_run() {
    auto spec = libmeta::load_library("spec");
    if (!spec.ok()) return {};
    const std::string body =
        ".程序集 main, , w37 debug error\n\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    .局部变量 a, 整数型, , “0”\n"
        "    标准输出 (, “BEFORE” ＋ 字符 (10))\n"
        "    a [1] ＝ 1\n"
        "    标准输出 (, “AFTER” ＋ 字符 (10))\n"
        "    返回 (0)\n";
    int exit_code = -1;
    std::string output;
    Status status =
        w37p1_run_debug_project("w37p1_error", body, exit_code, output);
    if (!status.ok()) return status;
    if (exit_code != -1) {
        return fail("w37p1 error: 退出码=" + std::to_string(exit_code) +
                    " out=" + w18_escape(output));
    }
    if (output.find("BEFORE") == std::string::npos ||
        output.find("AFTER") != std::string::npos) {
        return fail("w37p1 error: 输出=" + w18_escape(output));
    }
    return {};
}

// 3b) W37-P3：硬件异常（UEF）接管。krnln `写到内存` 向地址 0 写 1 字节
//     触发访问违例：30s 内结束、退出码 4、诊断含 unhandled exception、
//     异常后语句（AFTER）不执行。
Status test_w37_debug_unhandled_exception_run() {
    auto spec = libmeta::load_library("spec");
    if (!spec.ok()) return {};
    const std::string body =
        ".程序集 main, , w37 debug uef\n\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    标准输出 (, “BEFORE” ＋ 字符 (10))\n"
        "    写到内存 (1, 0, 1)\n"
        "    标准输出 (, “AFTER” ＋ 字符 (10))\n"
        "    返回 (0)\n";
    int exit_code = -1;
    std::string output;
    Status status =
        w37p1_run_debug_project("w37p1_uef", body, exit_code, output);
    if (!status.ok()) return status;
    if (exit_code != 4) {
        return fail("w37p1 uef: 退出码=" + std::to_string(exit_code) +
                    " out=" + w18_escape(output));
    }
    if (output.find("ecxx-debug: unhandled exception") ==
            std::string::npos ||
        output.find("0xC0000005") == std::string::npos ||
        output.find("AFTER") != std::string::npos) {
        return fail("w37p1 uef: 输出=" + w18_escape(output));
    }
    return {};
}

// 3c) T4b：LinkImage `--debug-build`（默认/独立 exe）的 UEF。与 COFF
//     调试桩同文案/退出码：访问违例 → 快速结束（非模态）、退出码 4、
//     stderr 含 `ecxx-debug: unhandled exception`。
Status test_t4b_link_image_debug_uef_run() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("t4b uef: 无法创建临时目录");
    const std::string project = common::path_join(directory, "project");
    const std::string e_path = common::path_join(directory, "av.e");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"t4b_uef\",\n"
        "    \"支持库\": [\"krnln\"]\n"
        "}\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        "    写到内存 (1, 0, 1)\n"
        "    返回 (0)\n";
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "main.e.txt"),
            code);
    }
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", w13b_absolute(project),
                                       w13b_absolute(e_path)});
        if (t2e.code != 0) {
            status = fail("t4b uef: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    struct Mode {
        const char* name;
        std::vector<std::string> build_args;
    };
    const Mode modes[] = {
        {"dynamic", {"exe", "--debug-build"}},
        {"independent", {"exe", "--independent", "--debug-build"}},
    };
    for (const Mode& mode : modes) {
        if (!status.ok()) break;
        const std::string exe_path =
            common::path_join(directory, std::string(mode.name) + ".exe");
        std::vector<std::string> args = mode.build_args;
        args.push_back(w13b_absolute(e_path));
        args.push_back(w13b_absolute(exe_path));
        const CliResult build = run_cli(args);
        if (build.code != 0) {
            status = fail(std::string("t4b uef: ") + mode.name +
                          " build code=" + std::to_string(build.code) +
                          " out=" + build.out + " err=" + build.err);
            break;
        }
        int exit_code = -1;
        std::string output;
        status = run_executable_capture(exe_path, exit_code, output);
        if (!status.ok()) break;
        if (exit_code != 4) {
            status = fail(std::string("t4b uef: ") + mode.name +
                          " 退出码=" + std::to_string(exit_code) +
                          " out=" + w18_escape(output));
            break;
        }
        if (output.find("ecxx-debug: unhandled exception") ==
                std::string::npos ||
            output.find("0xC0000005") == std::string::npos) {
            status = fail(std::string("t4b uef: ") + mode.name +
                          " 输出=" + w18_escape(output));
            break;
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 4) `暂停()` / `检查(假)` 无调试器时不阻塞，后续标准输出仍出现。
Status test_w37_debug_pause_assert_run() {
    auto spec = libmeta::load_library("spec");
    if (!spec.ok()) return {};
    const std::string body =
        ".程序集 main, , w37 debug pause\n\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    暂停 ()\n"
        "    检查 (假)\n"
        "    标准输出 (, “DONE” ＋ 字符 (10))\n"
        "    返回 (0)\n";
    int exit_code = -1;
    std::string output;
    Status status =
        w37p1_run_debug_project("w37p1_pause", body, exit_code, output);
    if (!status.ok()) return status;
    if (exit_code != 0) {
        return fail("w37p1 pause: 退出码=" + std::to_string(exit_code) +
                    " out=" + w18_escape(output));
    }
    if (output.find("DONE") == std::string::npos) {
        return fail("w37p1 pause: 输出=" + w18_escape(output));
    }
    return {};
}

// W22a1：运行期桩已预编译为 COFF，编译用户工程时不得调用外部 gcc。
// 用受限 PATH + 指向不存在文件的 ECXX_CC 模拟无 i686 gcc 的机器，验证
// 默认（--dynamic）/--independent/--static 三条路径。
Status test_w22a1_precompiled_stub() {
    if (!common::path_exists("D:\\e\\lib\\rocket_support.fne")) {
        return {};  // 本机无该库：跳过。
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w22a1: 无法创建临时目录");
    const std::string project = common::path_join(directory, "project");
    const std::string e_path = common::path_join(directory, "stub.e");
    const std::string exe_path = common::path_join(directory, "stub.exe");
    const std::string indep_path = common::path_join(directory, "stub_i.exe");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json",
          "{\n"
          "    \"程序类型\": 1,\n"
          "    \"名称\": \"w22a1_stub\",\n"
          "    \"作者\": \"\",\n"
          "    \"描述\": \"W22a1 预编译运行期桩\",\n"
          "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
          "    \"支持库\": [\"krnln\", \"rocket_support\"],\n"
          "    \"模块\": []\n"
          "}"},
         {"代码/main.static.e.txt",
          "\xEF\xBB\xBF.版本 2\n"
          ".支持库 krnln\n"
          ".支持库 rocket_support\n\n"
          ".程序集 main, , w22a1_stub\n\n"
          ".子程序 _启动子程序, 整数型, , 本程序在启动后最先执行\n"
          "    .局部变量 n, 整数型\n"
          "    n ＝ 火箭_缓冲_取条数 ()\n"
          "    标准输出 (, 到文本 (n))\n"
          "    返回 (0)\n"}});
    if (status.ok()) {
        auto t2e = run_cli({"t2e", w13b_absolute(project),
                            w13b_absolute(e_path)});
        if (t2e.code != 0) {
            status = fail("w22a1: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }

    // 模拟无 i686 gcc：PATH 只留系统目录，ECXX_CC 指向不存在的文件。
    char saved_path[32768] = {};
    DWORD saved_len = GetEnvironmentVariableA("PATH", saved_path, 32768);
    char saved_cc[1024] = {};
    DWORD saved_cc_len = GetEnvironmentVariableA("ECXX_CC", saved_cc, 1024);
    SetEnvironmentVariableA("PATH", "C:\\Windows\\System32");
    SetEnvironmentVariableA("ECXX_CC", "Z:\\no-such-gcc.exe");
    CliResult compiled;
    CliResult independent;
    CliResult static_build;
    if (status.ok()) {
        compiled = run_cli({"exe", e_path, exe_path});
    }
    if (status.ok()) {
        independent = run_cli({"exe", "--independent", e_path, indep_path});
    }
    if (status.ok()) {
        static_build = run_cli({"exe", "--static", e_path,
                                common::path_join(directory, "stub_s.exe")});
    }
    if (saved_len > 0) {
        SetEnvironmentVariableA("PATH", saved_path);
    } else {
        SetEnvironmentVariableA("PATH", nullptr);
    }
    if (saved_cc_len > 0) {
        SetEnvironmentVariableA("ECXX_CC", saved_cc);
    } else {
        SetEnvironmentVariableA("ECXX_CC", nullptr);
    }

    if (status.ok()) {
        // 批 86（C86-1）：默认走 LinkImage，库表行含 krnln 与引用库
        // （krnln,rocket_support），运行期由 krnln 从安装目录加载。
        if (compiled.code != 0 ||
            !exe_build_ok(compiled.out) ||
            compiled.out.find("dynamic_libs=") == std::string::npos ||
            compiled.out.find("rocket_support") == std::string::npos) {
            status = fail("w22a1: 无 gcc 默认编译失败 code=" +
                          std::to_string(compiled.code) + " out=" +
                          compiled.out + " err=" + compiled.err);
        }
    }
    if (status.ok()) {
        if (independent.code != 0 ||
            independent.out.find("exe: embedded=") == std::string::npos) {
            status = fail("w22a1: 无 gcc --independent 失败 code=" +
                          std::to_string(independent.code) + " out=" +
                          independent.out + " err=" + independent.err);
        }
    }
    if (status.ok()) {
        if (static_build.code == 0 ||
            static_build.err.find("_static.lib") == std::string::npos) {
            status = fail("w22a1: --static 缺库未报错 code=" +
                          std::to_string(static_build.code) + " err=" +
                          static_build.err);
        }
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string stdout_bytes;
        status = run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (status.ok() && exit_code != 0) {
            status = fail("w22a1: 默认产物 exit=" +
                          std::to_string(exit_code));
        }
        if (status.ok() && stdout_bytes != "0") {
            status = fail("w22a1: 默认产物 stdout=" +
                          w18_escape(stdout_bytes));
        }
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string stdout_bytes;
        status = run_executable_capture(indep_path, exit_code, stdout_bytes);
        if (status.ok() && exit_code != 0) {
            status = fail("w22a1: --independent 产物 exit=" +
                          std::to_string(exit_code));
        }
    }
    remove_directory_tree(directory);
    return status;
}

// W22b：第三方静态支持库命令走“元数据 + notify 14 函数名”的通用路径
// （不针对库名特判）。wke 是实际样本：命令函数名由 .fne 通知 14 给出，
// 静态库导出同名 COFF 符号；编译/链接/运行均须成功。
Status test_w22_wke_static_command() {
    const std::string fne = "D:\\e\\lib\\wke.fne";
    const std::string static_lib = "D:\\e\\static_lib\\wke_static.lib";
    if (!common::path_exists(fne) || !common::path_exists(static_lib)) {
        return {};  // 本机无 wke 静态库：跳过。
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w22_wke: 无法创建临时目录");
    const std::string project = common::path_join(directory, "project");
    const std::string e_path = common::path_join(directory, "w22_wke.e");
    const std::string exe_path = common::path_join(directory, "w22_wke.exe");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json",
          "{\n"
          "    \"程序类型\": 1,\n"
          "    \"名称\": \"w22_wke\",\n"
          "    \"支持库\": [\"krnln\", \"wke\"]\n"
          "}"},
         {"代码/main.static.e.txt",
          "\xEF\xBB\xBF.版本 2\n"
          ".支持库 krnln\n"
          ".支持库 wke\n\n"
          ".程序集 main, , w22_wke\n\n"
          ".子程序 _启动子程序, 整数型, , 本程序在启动后最先执行\n"
          "    .局部变量 s, 文本型\n"
          "    s ＝ wke_AnsiToUtf8 (\"11\")\n"
          "    标准输出 (, s)\n"
          "    返回 (0)\n"}});
    if (status.ok()) {
        auto t2e = run_cli({"t2e", w13b_absolute(project),
                            w13b_absolute(e_path)});
        if (t2e.code != 0) {
            status = fail("w22_wke: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    if (status.ok()) {
        auto exe = run_cli({"exe", e_path, exe_path});
        if (exe.code != 0) {
            status = fail("w22_wke: exe code=" + std::to_string(exe.code) +
                          " err=" + exe.err);
        } else if (!exe_build_ok(exe.out) ||
                   exe.out.find("dynamic_libs=") == std::string::npos ||
                   exe.out.find("wke") == std::string::npos) {
            // 批 86（C86-1）：默认走 LinkImage，wke 命令运行期由 krnln
            // 从安装目录加载 wke.fne（不再静态链接 wke_static.lib）。
            status = fail("w22_wke: 默认 LinkImage 构建失败 out=" + exe.out);
        } else if (exe.err.find("from wke") != std::string::npos ||
                   exe.err.find("静态命令符号") != std::string::npos) {
            status = fail("w22_wke: 静态命令解析诊断 err=" + exe.err);
        }
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string stdout_bytes;
        status = run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (status.ok() && exit_code != 0) {
            status = fail("w22_wke: 产物 exit=" + std::to_string(exit_code));
        }
        if (status.ok() && stdout_bytes != "11") {
            status = fail("w22_wke: stdout=" + w18_escape(stdout_bytes) +
                          "（期望 11）");
        }
    }
    // 真实工程回归：client 启动方法不得再因 wke 降级为空桩。
    const std::string client =
        common::path_join(common::path_join(w9_desktop_root(), "test3"),
                          "客户端自用版本 - 关检融合版_.e");
    if (status.ok() && !w9_desktop_root().empty() &&
        common::path_exists(client)) {
        const std::string client_exe =
            common::path_join(directory, "client_wke.exe");
        auto compiled = run_cli({"exe", client, client_exe});
        if (compiled.code != 0) {
            status = fail("w22_wke: client exit=" +
                          std::to_string(compiled.code) + " err=" +
                          compiled.err);
        } else if (compiled.err.find("from wke") != std::string::npos) {
            status = fail("w22_wke: client 启动方法仍因 wke 降级: " +
                          compiled.err);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// W22c：手册 §2 notify 16 依赖静态库加入链接命令；§3 前缀规则；
// notify 15 覆盖默认 notify 符号（保留原始大小写）。
Status test_w22_static_deps_link() {
    if (!common::path_exists("D:\\e\\lib\\eAPI.fne") ||
        !common::path_exists("D:\\e\\static_lib\\eAPI_static.lib")) {
        return {};  // 本机无 eAPI 样本：跳过。
    }
    // §3 前缀：全小写 / 数字开头前加 `_` / 汉字文件名报错。
    auto normal = codegen::static_library_prefix("CometHttp");
    if (!normal.ok() || normal.value() != "comethttp") {
        return fail("w22_static_deps: 普通前缀规则不符: " +
                    (normal.ok() ? normal.value()
                                 : normal.status().to_string()));
    }
    auto digit = codegen::static_library_prefix("7zip");
    if (!digit.ok() || digit.value() != "_7zip") {
        return fail("w22_static_deps: 数字开头前缀规则不符: " +
                    (digit.ok() ? digit.value()
                                : digit.status().to_string()));
    }
    auto chinese = codegen::static_library_prefix("jmail汉化");
    if (chinese.ok()) {
        return fail("w22_static_deps: 汉字文件名未报错");
    }
    // notify 15 应答原样覆盖 notify 符号（手册 §2/§3）。
    if (common::path_exists("D:\\e\\lib\\CometHttp.fne")) {
        auto libraries = codegen::load_static_libraries(
            {"krnln", "CometHttp"}, "C:\\",
            link::default_target_profile(), true);
        if (!libraries.ok()) {
            return fail("w22_static_deps: 加载 CometHttp 失败: " +
                        libraries.status().to_string());
        }
        bool found = false;
        for (const codegen::StaticLibraryInfo& library :
             libraries.value().libraries) {
            if (library.short_name != "CometHttp") continue;
            found = true;
            if (library.notify_symbol !=
                "_CometHttp_ProcessNotifyLib@12") {
                return fail("w22_static_deps: notify 15 未覆盖符号: " +
                            library.notify_symbol);
            }
        }
        if (!found) {
            return fail("w22_static_deps: 库表缺少 CometHttp");
        }
    }

    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w22_static_deps: 无法创建临时目录");
    const std::string project = common::path_join(directory, "project");
    const std::string e_path = common::path_join(directory, "deps.e");
    const std::string exe_path = common::path_join(directory, "deps.exe");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json",
          "{\n"
          "    \"程序类型\": 1,\n"
          "    \"名称\": \"w22_static_deps\",\n"
          "    \"支持库\": [\"krnln\", \"eAPI\"]\n"
          "}"},
         {"代码/main.static.e.txt",
          "\xEF\xBB\xBF.版本 2\n"
          ".支持库 krnln\n"
          ".支持库 eAPI\n\n"
          ".程序集 main, , w22_static_deps\n\n"
          ".子程序 _启动子程序, 整数型, , 本程序在启动后最先执行\n"
          "    标准输出 (, \"deps\")\n"
          "    返回 (0)\n"}});
    if (status.ok()) {
        auto t2e = run_cli({"t2e", w13b_absolute(project),
                            w13b_absolute(e_path)});
        if (t2e.code != 0) {
            status = fail("w22_static_deps: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    if (status.ok()) {
        auto exe = run_cli({"exe", "--static", e_path, exe_path});
        if (exe.code != 0) {
            status = fail("w22_static_deps: exe code=" +
                          std::to_string(exe.code) + " err=" + exe.err);
        } else if (exe.out.find("static_libs=eAPI_static.lib") ==
                   std::string::npos) {
            status = fail("w22_static_deps: 缺少 eAPI 静态库 out=" + exe.out);
        } else if (!exe_build_ok(exe.out)) {
            status = fail("w22_static_deps: 链接失败 out=" + exe.out +
                          " err=" + exe.err);
        } else {
            // notify 16 返回的 IPHlpApi.lib 应进入链接命令行。
            const std::size_t deps = exe.out.find("exe: static_deps=");
            if (deps == std::string::npos) {
                status = fail("w22_static_deps: 未输出依赖库: " + exe.out);
            } else {
                const std::size_t end = exe.out.find('\n', deps);
                const std::string line =
                    exe.out.substr(deps, end == std::string::npos
                                             ? std::string::npos
                                             : end - deps);
                if (line.find("IPHlpApi.lib") == std::string::npos) {
                    status = fail("w22_static_deps: 依赖未列出: " + line);
                } else if (line.find("winmm.lib") != std::string::npos ||
                           line.find("Winmm.lib") != std::string::npos) {
                    // 系统库已由 profile.system_libs 提供，不得重复。
                    status = fail("w22_static_deps: 重复系统库: " + line);
                }
                if (status.ok() &&
                    exe.out.find("IPHlpApi.lib\"") == std::string::npos &&
                    exe.out.find("IPHlpApi.lib ") == std::string::npos) {
                    status = fail("w22_static_deps: 命令行缺少依赖库: " +
                                  exe.out);
                }
            }
        }
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string stdout_bytes;
        status = run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (status.ok() && exit_code != 0) {
            status = fail("w22_static_deps: 产物 exit=" +
                          std::to_string(exit_code));
        }
        if (status.ok() && stdout_bytes != "deps") {
            status = fail("w22_static_deps: stdout=" +
                          w18_escape(stdout_bytes));
        }
    }
    remove_directory_tree(directory);
    return status;
}

// W22c：notify 16 依赖缺失时必须明确报错（不得静默回退到动态库）。
// 用只复制了 iconv_static.lib / krnln_static.lib 的静态库目录构造场景：
// iconv 的 notify 16 依赖 iconv.lib 不在任何搜索目录中。
Status test_w22_static_deps_missing() {
    const std::string krnln = "D:\\e\\static_lib\\krnln_static.lib";
    // W36：静态库搜索新增 E 根派生/旧硬编码降级层，D:\e\static_lib 的
    // iconv.lib 会被正常找到，不能再作为“缺依赖”样本。改用 internet：
    // notify 16 依赖 rasapi32.lib；把 .fne 复制到临时目录并把该依赖名
    // 等长改写为 xasapi32.lib（本机/VC 目录均不存在），保持“缺依赖”语义。
    const std::string dep_static = "D:\\e\\static_lib\\internet_static.lib";
    const std::string dep_fne = "D:\\e\\lib\\internet.fne";
    if (!common::path_exists(krnln) || !common::path_exists(dep_static) ||
        !common::path_exists(dep_fne)) {
        return {};  // 本机无样本：跳过。
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w22_static_deps_missing: 无法创建临时目录");
    }
    Status status;
    const auto copy_file = [&status](const std::string& source,
                                     const std::string& destination) {
        auto bytes = common::read_all(source);
        if (!bytes.ok()) {
            status = fail("w22_static_deps_missing: 读取 " + source +
                          " 失败: " + bytes.status().to_string());
            return;
        }
        auto written = common::write_all(destination, bytes.value());
        if (!written.ok()) {
            status = fail("w22_static_deps_missing: 写入 " + destination +
                          " 失败: " + written.to_string());
        }
    };
    copy_file(krnln, common::path_join(directory, "krnln_static.lib"));
    copy_file(dep_static, common::path_join(directory, "internet_static.lib"));
    if (status.ok()) {
        auto fne_bytes = common::read_all(dep_fne);
        if (!fne_bytes.ok()) {
            status = fail("w22_static_deps_missing: 读取 " + dep_fne +
                          " 失败: " + fne_bytes.status().to_string());
        } else {
            std::vector<std::uint8_t>& bytes = fne_bytes.value();
            const std::string from = "rasapi32.lib";
            const std::string to = "xasapi32.lib";
            auto found = std::search(bytes.begin(), bytes.end(),
                                     from.begin(), from.end());
            if (found == bytes.end()) {
                status = fail("w22_static_deps_missing: .fne 未找到依赖名 " +
                              from);
            } else {
                std::copy(to.begin(), to.end(), found);
                auto written = common::write_all(
                    common::path_join(directory, "internet.fne"), bytes);
                if (!written.ok()) {
                    status = fail(
                        "w22_static_deps_missing: 写入 internet.fne 失败: " +
                        written.to_string());
                }
            }
        }
    }
    std::string profile_dir = directory;
    for (char& ch : profile_dir) {
        if (ch == '\\') ch = '/';
    }
    const std::string profile_path =
        common::path_join(directory, "target.json");
    if (status.ok()) {
        const std::string profile_json =
            "{\n    \"static_lib_dirs\": [\"" + profile_dir + "\"]\n}\n";
        auto written = common::write_all(
            profile_path,
            std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(profile_json.data()),
                profile_json.size()));
        if (!written.ok()) {
            status = fail("w22_static_deps_missing: 写入 target profile 失败: " +
                          written.to_string());
        }
    }
    const std::string project = common::path_join(directory, "project");
    const std::string e_path = common::path_join(directory, "deps_missing.e");
    const std::string exe_path =
        common::path_join(directory, "deps_missing.exe");
    if (status.ok()) {
        status = w13b_write_project(
            project,
            {{"配置.config.json",
              "{\n"
              "    \"程序类型\": 1,\n"
              "    \"名称\": \"w22_static_deps_missing\",\n"
              "    \"支持库\": [\"krnln\", \"internet\"]\n"
              "}"},
             {"代码/main.static.e.txt",
              "\xEF\xBB\xBF.版本 2\n"
              ".支持库 krnln\n"
              ".支持库 internet\n\n"
              ".程序集 main, , w22_static_deps_missing\n\n"
              ".子程序 _启动子程序, 整数型, , 本程序在启动后最先执行\n"
              "    返回 (0)\n"}});
    }
    if (status.ok()) {
        auto t2e = run_cli({"t2e", w13b_absolute(project),
                            w13b_absolute(e_path)});
        if (t2e.code != 0) {
            status = fail("w22_static_deps_missing: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    if (status.ok()) {
        auto exe = run_cli({"exe", "--static",
                            "--target-profile=" + profile_path, e_path,
                            exe_path});
        if (exe.code == 0) {
            status = fail("w22_static_deps_missing: 缺依赖库未报错 out=" +
                          exe.out + " err=" + exe.err);
        } else if (exe.err.find("STATIC_LIB_DEPENDENCY_MISSING") ==
                       std::string::npos ||
                   exe.err.find("xasapi32.lib") == std::string::npos) {
            status = fail("w22_static_deps_missing: 诊断不符 err=" + exe.err);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// C18-2：t2e 非严格容错——尾部 `参考 可空` 参数省略实参不应再报
// “所传递的参数太少”（历史 backlog N6/N7）。必填缺失仍报 10042 的
// 反向用例由 difftest w30_e05_arg_too_few 覆盖，这里不铺矩阵。
Status test_t2e_optional_component_ref_omitted() {
    if (!common::path_exists("D:\\e\\lib\\iext.fne")) {
        return {};  // 本机无 iext 元数据：跳过组件类型样本。
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("t2e_optional_ref: 无法创建临时目录");
    }
    const std::string project = common::path_join(directory, "project");
    const std::string e_path = common::path_join(directory, "optcomp.e");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json",
          "{\n"
          "    \"程序类型\": 1,\n"
          "    \"名称\": \"t2e_optional_ref\",\n"
          "    \"支持库\": [\"krnln\", \"iext\"]\n"
          "}"},
         {"代码/main.static.e.txt",
          "\xEF\xBB\xBF.版本 2\n"
          ".支持库 krnln\n"
          ".支持库 iext\n\n"
          ".程序集 main, , t2e_optional_ref\n\n"
          ".子程序 取组件信息, , , 测试\n"
          ".参数 p, 超级列表框, 参考 可空\n"
          "    返回 ()\n\n"
          ".子程序 _启动子程序, 整数型, , 本程序在启动后最先执行\n"
          "    取组件信息 ()\n"
          "    返回 (0)\n"}});
    if (status.ok()) {
        auto t2e = run_cli(
            {"t2e", w13b_absolute(project), w13b_absolute(e_path)});
        if (t2e.code != 0) {
            status = fail("t2e_optional_ref: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        } else if (t2e.err.find("参数太少") != std::string::npos) {
            status = fail("t2e_optional_ref: 可空省略仍报参数太少 err=" +
                          t2e.err);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// C18-2：notify 16 子目录依赖（`btdownload\gzip.lib`）应相对
// static_lib_dirs 解析，而不是只按 cwd/绝对路径。条件用例：本机样本
// 齐全才跑（参照 w22_wke 的 skip 写法）。
Status test_static_lib_subdir_dependency() {
    const std::string btdownload_static =
        "D:\\e\\static_lib\\btdownload_static.lib";
    const std::string gzip = "D:\\e\\static_lib\\btdownload\\gzip.lib";
    if (!common::path_exists(btdownload_static) ||
        !common::path_exists(gzip) ||
        !common::path_exists("D:\\e\\lib\\btdownload.fne")) {
        return {};  // 本机无 btdownload 静态库/依赖样本：跳过。
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("static_lib_subdir_dependency: 无法创建临时目录");
    }
    Status status;
    const auto read_text = [&status](const std::string& path,
                                     std::string& out) {
        auto bytes = common::read_all(path);
        if (!bytes.ok()) {
            status = fail("static_lib_subdir_dependency: 读取 " + path +
                          " 失败: " + bytes.status().to_string());
            return;
        }
        out.assign(reinterpret_cast<const char*>(bytes.value().data()),
                   bytes.value().size());
    };
    std::string static_bytes;
    std::string gzip_bytes;
    read_text(btdownload_static, static_bytes);
    if (status.ok()) read_text(gzip, gzip_bytes);
    if (status.ok()) {
        status = w13b_write_project(
            directory, {{"btdownload_static.lib", static_bytes},
                        {"btdownload/gzip.lib", gzip_bytes}});
    }
    if (status.ok()) {
        link::TargetProfile profile = link::default_target_profile();
        profile.static_lib_dirs = {directory};
        auto libraries = codegen::load_static_libraries(
            {"krnln", "btdownload"}, "C:\\", profile, true);
        if (!libraries.ok()) {
            status = fail(
                "static_lib_subdir_dependency: 加载失败: " +
                libraries.status().to_string());
        } else {
            bool found = false;
            for (const codegen::StaticLibraryInfo& library :
                 libraries.value().libraries) {
                if (library.short_name != "btdownload") continue;
                found = true;
                bool gzip_found = false;
                for (const std::string& dependency :
                     library.dependent_libraries) {
                    if (common::file_name(dependency) == "gzip.lib") {
                        gzip_found = true;
                    }
                }
                if (!gzip_found) {
                    status = fail(
                        "static_lib_subdir_dependency: 依赖列表缺少 gzip.lib");
                }
                break;
            }
            if (status.ok() && !found) {
                status = fail(
                    "static_lib_subdir_dependency: 库表缺少 btdownload");
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- W22：工程 DLL 命令调用 ----------

Status w22_write_dll_project(const std::string& project,
                             std::string_view name,
                             std::string_view dll_text,
                             std::string_view code_text,
                             bool with_spec) {
    const std::string libraries =
        with_spec ? "[\"krnln\", \"spec\"]" : "[\"krnln\"]";
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"" + std::string(name) + "\",\n"
        "    \"支持库\": " + libraries + "\n"
        "}\n";
    if (auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        !status.ok()) {
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(project, "DLL.e.txt"), dll_text);
        !status.ok()) {
        return status;
    }
    return w19_write_file(
        common::path_join(common::path_join(project, "代码"),
                          "main.static.e.txt"),
        code_text);
}

// 快速诊断：首版明确拒绝的长整数参数/字节集返回必须在 codegen 失败。
Status test_w22_dll_call_diag() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w22 dll diag: 无法创建临时目录");

    auto expect_failure = [&](std::string_view label, std::string_view dll_text,
                              std::string_view code_text,
                              std::string_view diagnostic) -> Status {
        const std::string project =
            common::path_join(directory, std::string(label));
        if (auto status = w22_write_dll_project(project, label, dll_text,
                                                code_text, false);
            !status.ok()) {
            return status;
        }
        const std::string e_path =
            common::path_join(directory, std::string(label) + ".e");
        const std::string exe_path =
            common::path_join(directory, std::string(label) + ".exe");
        auto t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            return fail("w22 dll diag " + std::string(label) +
                        ": t2e code=" + std::to_string(t2e.code) +
                        " err=" + t2e.err);
        }
        auto build = run_cli({"exe", e_path, exe_path});
        if (build.code == 0) {
            return fail("w22 dll diag " + std::string(label) +
                        ": exe 未拒绝，out=" + build.out);
        }
        if (build.err.find(diagnostic) == std::string::npos) {
            return fail("w22 dll diag " + std::string(label) +
                        ": 缺少诊断 \"" + std::string(diagnostic) +
                        "\"，err=" + build.err);
        }
        if (common::path_exists(exe_path)) {
            return fail("w22 dll diag " + std::string(label) +
                        ": 失败仍产出 exe");
        }
        return {};
    };

    // 批 A 后 小数型参数已支持；改用仍明确拒绝的对象型参数。
    Status status = expect_failure(
        "w22_dll_call_bad_arg",
        ".版本 2\n"
        "\n"
        ".DLL命令 坏参数, , \"kernel32\", \"GetTickCount\"\n"
        ".参数 值, 对象\n",
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main, , w22\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    .局部变量 n, 整数型\n"
        "    n ＝ 0\n"
        "    坏参数 (n)\n"
        "    返回 (0)\n",
        // B144：对象形参已按 ECL 支持（压 4B 块指针）；整数实参仍是类型
        // 不符的硬错误，不是静默放行。
        "codegen: DLL object/class argument 0 type mismatch");
    if (status.ok()) {
        status = expect_failure(
            "w22_dll_call_bad_ret",
            ".版本 2\n"
            "\n"
            ".DLL命令 坏返回, 字节集, \"kernel32\", \"GetTickCount\"\n",
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".程序集 main, , w22\n"
            ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
            "    坏返回 ()\n"
            "    返回 (0)\n",
            "错误(10016): Dll命令的返回值不能设定为非系统基本数据类型或"
            "字节集型。");
    }
    remove_directory_tree(directory);
    return status;
}

// 运行级：int/text/cdecl/double/结构拷回/标量参考/3 参 stdcall 与 ECL 一致。
Status test_w22_dll_call_run() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w22 dll run: 无法创建临时目录");
    const std::string project = common::path_join(directory, "project");
    const std::string dll_text =
        ".版本 2\n"
        "\n"
        ".DLL命令 API_GetTickCount, 整数型, \"kernel32\", \"GetTickCount\"\n"
        ".DLL命令 API_GetSystemTime, , \"kernel32\", \"GetSystemTime\"\n"
        ".参数 系统时间, SYSTEMTIME, 参考\n"
        ".DLL命令 API_lstrlenA, 整数型, \"kernel32\", \"lstrlenA\"\n"
        ".参数 文本, 文本型\n"
        ".DLL命令 API_abs, 整数型, \"msvcrt\", \"@abs\"\n"
        ".参数 值, 整数型\n"
        ".DLL命令 API_RtlMoveMemory, , \"kernel32\", \"RtlMoveMemory\"\n"
        ".参数 目标, 整数型\n"
        ".参数 源, 整数型\n"
        ".参数 长度, 整数型\n"
        ".DLL命令 API_InterlockedIncrement, 整数型, \"kernel32\", "
        "\"InterlockedIncrement\"\n"
        ".参数 值, 整数型, 参考\n"
        ".DLL命令 API_sqrt, 双精度小数型, \"msvcrt\", \"@sqrt\"\n"
        ".参数 x, 双精度小数型\n"
        ".DLL命令 API_GetCommandLineA, 文本型, \"kernel32\", "
        "\"GetCommandLineA\"\n";
    const std::string code_text =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 spec\n"
        "\n"
        ".数据类型 SYSTEMTIME\n"
        ".成员 年, 短整数型\n"
        ".成员 月, 短整数型\n"
        ".成员 星期, 短整数型\n"
        ".成员 日, 短整数型\n"
        ".成员 时, 短整数型\n"
        ".成员 分, 短整数型\n"
        ".成员 秒, 短整数型\n"
        ".成员 毫秒, 短整数型\n"
        "\n"
        ".程序集 main, , w22 dll call\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    .局部变量 st, SYSTEMTIME\n"
        "    .局部变量 tick, 整数型\n"
        "    .局部变量 len, 整数型\n"
        "    .局部变量 ab, 整数型\n"
        "    .局部变量 ysave, 整数型\n"
        "    .局部变量 x, 整数型\n"
        "    .局部变量 r, 整数型\n"
        "    .局部变量 d, 双精度小数型\n"
        "    .局部变量 cmd, 文本型\n"
        "    .局部变量 cat, 整数型\n"
        "    .局部变量 nest, 整数型\n"
        "    tick ＝ API_GetTickCount ()\n"
        "    API_GetSystemTime (st)\n"
        "    len ＝ API_lstrlenA (“ABCDE”)\n"
        "    ab ＝ API_abs (-7)\n"
        "    ysave ＝ st.年\n"
        "    API_RtlMoveMemory (取变量地址 (st.毫秒), 取变量地址 (st.年), 2)\n"
        "    x ＝ 41\n"
        "    r ＝ API_InterlockedIncrement (x)\n"
        "    d ＝ API_sqrt (2.0)\n"
        "    cmd ＝ API_GetCommandLineA ()\n"
        "    cat ＝ API_lstrlenA (“A” ＋ “B”)\n"
        "    nest ＝ API_lstrlenA (API_GetCommandLineA ())\n"
        "    标准输出 (, “tick_pos=” ＋ 到文本 (tick ＞ 0) ＋ 字符 (10))\n"
        "    标准输出 (, “len=” ＋ 到文本 (len) ＋ “,abs=” ＋ 到文本 (ab) ＋ 字符 (10))\n"
        "    标准输出 (, “ms_eq=” ＋ 到文本 (st.毫秒 ＝ ysave) ＋ 字符 (10))\n"
        "    标准输出 (, “r=” ＋ 到文本 (r) ＋ “,x=” ＋ 到文本 (x) ＋ 字符 (10))\n"
        "    标准输出 (, “sqrt2=” ＋ 到文本 (d) ＋ 字符 (10))\n"
        "    标准输出 (, “cmdlen_pos=” ＋ 到文本 (取文本长度 (cmd) ＞ 0) ＋ 字符 (10))\n"
        "    标准输出 (, “owned=” ＋ 到文本 (cat) ＋ “,nested=” ＋ 到文本 (nest ＞ 0) ＋ 字符 (10))\n"
        "    返回 (0)\n";

    Status status = w22_write_dll_project(project, "w22_dll_call_run",
                                          dll_text, code_text, true);
    const std::string e_path = common::path_join(directory, "w22_dll_call.e");
    const std::string exe_path =
        common::path_join(directory, "w22_dll_call.exe");
    if (status.ok()) {
        auto t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w22 dll run: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    if (status.ok()) {
        auto build = run_cli({"exe", "--static", e_path, exe_path});
        if (build.code != 0 ||
            !exe_build_ok(build.out)) {
            status = fail("w22 dll run: exe code=" +
                          std::to_string(build.code) + " out=" + build.out +
                          " err=" + build.err);
        }
    }
    int exit_code = -1;
    std::string stdout_bytes;
    if (status.ok()) {
        status = run_executable_capture(exe_path, exit_code, stdout_bytes);
    }
    remove_directory_tree(directory);
    if (!status.ok()) return status;
    if (exit_code != 0) {
        return fail("w22 dll run: 退出码=" + std::to_string(exit_code));
    }
    auto expected = common::utf8_to_gbk(
        "tick_pos=真\r\n"
        "len=5,abs=7\r\n"
        "ms_eq=真\r\n"
        "r=42,x=42\r\n"
        "sqrt2=1.414213562373\r\n"
        "cmdlen_pos=真\r\n"
        "owned=2,nested=真\r\n");
    if (!expected.ok()) return expected.status();
    if (stdout_bytes != expected.value()) {
        return fail("w22 dll run: stdout=" + w18_escape(stdout_bytes) +
                    " != " + w18_escape(expected.value()));
    }
    return {};
}

// W13c：`.e → exe` 严格诊断——伪装代码与变量自赋值（ECL 10092）必须在
// codegen/链接前报错，不能静默或退化为 “codegen not implemented”。
Status test_w13c_exe_strict() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w13c_exe_strict: 临时目录失败");
    Status status;
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w13c_exe_strict\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W13c .e 直接 exe 严格诊断\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";

    // 1) 变量自身赋值 x ＝ x：ECL 1.2.5.7 报 10092。
    {
        const std::string project = common::path_join(directory, "self_assign");
        status = w13b_write_project(
            project,
            {{"配置.config.json", config},
             {"代码/main.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              "\n"
              ".程序集 main\n"
              "\n"
              ".子程序 _启动子程序, 整数型\n"
              "    .局部变量 x, 整数型\n"
              "    x ＝ x\n"
              "    返回 (0)\n"}});
        const std::string e_path =
            common::path_join(directory, "self_assign.e");
        if (status.ok()) {
            const CliResult t2e = run_cli({"t2e", project, e_path});
            if (t2e.code != 0) {
                status = fail("w13c_exe_strict: t2e 失败: " + t2e.err);
            }
        }
        if (status.ok()) {
            const CliResult exe = run_cli(
                {"exe", e_path, common::path_join(directory, "self.exe")});
            if (exe.code == 0 ||
                exe.err.find("ECL_10092") == std::string::npos ||
                exe.err.find("不能将变量自身赋值给自身") ==
                    std::string::npos) {
                status = fail("w13c_exe_strict: 自赋值未报 10092: code=" +
                              std::to_string(exe.code) + " err=" + exe.err);
            }
        }
    }

    // 2) 无 TAG 文本代码行（t2e 容错产出 TextCode）：B101 起按 ECL 语义当
    // 源码解析——未知命令报 错误(37)（ECL 实测 rc=-5），exe rc=3 无产物。
    if (status.ok()) {
        const std::string project = common::path_join(directory, "disguised");
        status = w13b_write_project(
            project,
            {{"配置.config.json", config},
             {"代码/main.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              "\n"
              ".程序集 main\n"
              "\n"
              ".子程序 _启动子程序, 整数型\n"
              "    这个命令不存在 (1)\n"
              "    返回 (0)\n"}});
        const std::string e_path = common::path_join(directory, "disguised.e");
        if (status.ok()) {
            const CliResult t2e = run_cli({"t2e", project, e_path});
            if (t2e.code != 0) {
                status = fail("w13c_exe_strict: 伪装工程 t2e 失败: " +
                              t2e.err);
            }
        }
        if (status.ok()) {
            const std::string exe_path =
                common::path_join(directory, "disguised.exe");
            const CliResult exe = run_cli({"exe", e_path, exe_path});
            if (exe.code != 3 ||
                exe.err.find("ECL_37") == std::string::npos ||
                exe.err.find("找不到指定的命令／子程序／Dll命令调用名称"
                             "“这个命令不存在”。") == std::string::npos ||
                common::path_exists(exe_path)) {
                status = fail("w13c_exe_strict: 文本行未知命令未按 ECL 报 "
                              "错误(37): code=" +
                              std::to_string(exe.code) + " err=" + exe.err);
            }
        }
    }

    remove_directory_tree(directory);
    return status;
}

// R12-10b：导入模块方法体里的 TextCode/RawStmt 是预编译模块的解析缺口，
// 不能当作消费者源码错误。t2e 把模块里未覆盖的语句保留为文本行后，消费者
// 的 check/exe 应 exit 0；导入阶段给出一条含模块名/数量的汇总 warning。
Status test_r12_imported_parse_gaps() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r12_imported_parse_gaps: 临时目录失败");
    }
    const std::string module_dir = common::path_join(directory, "modsrc");
    const std::string module_ec = common::path_join(directory, "gapmod.ec");
    const std::string module_config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"gapmod\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"R12-10b gap module\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 gapmod\n"
        ".子程序 有缺口, 整数型, 公开\n"
        "    这个命令不存在 (1)\n"
        "    返回 (0)\n";
    Status status = w13b_write_project(
        module_dir, {{"配置.config.json", module_config},
                     {"代码/gapmod.static.e.txt", module_code}});
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", module_dir, module_ec});
        if (t2e.code != 0) {
            status = fail("r12_imported_parse_gaps: 模块 t2e 失败: " +
                          t2e.err);
        }
    }
    const std::string consumer = common::path_join(directory, "cons");
    const std::string consumer_config =
        "{\n"
        "    \"程序类型\": 0,\n"
        "    \"名称\": \"gapcons\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"R12-10b gap consumer\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": [\"gapmod.ec\"]\n"
        "}";
    const std::string consumer_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        "    标准输出 (, 到文本 (有缺口 ()))\n"
        "    返回 (0)\n";
    if (status.ok()) {
        status = w13b_write_project(
            consumer, {{"配置.config.json", consumer_config},
                       {"代码/main.static.e.txt", consumer_code}});
    }
    if (status.ok()) {
        status = w6b_copy_ec(module_ec,
                             common::path_join(consumer, "gapmod.ec"));
    }
    if (status.ok()) {
        const CliResult check = run_cli({"check", consumer});
        if (check.code != 0) {
            status = fail("r12_imported_parse_gaps: check code=" +
                          std::to_string(check.code) + " err=" + check.err);
        } else if (check.err.find("error PARSE_DISGUISED_CODE") !=
                   std::string::npos) {
            status = fail(
                "r12_imported_parse_gaps: 导入模块缺口仍被当消费者错误: " +
                check.err);
        } else if (check.err.find("预编译模块解析缺口") ==
                   std::string::npos) {
            status = fail(
                "r12_imported_parse_gaps: 缺少模块解析缺口汇总 warning: " +
                check.err);
        } else if (check.err.find("gapmod") == std::string::npos) {
            status = fail(
                "r12_imported_parse_gaps: 汇总 warning 缺模块名: " +
                check.err);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// W13c 扩展：不可达方法解析缺口报告（默认非阻断）+ --strict-all 全程序严格。
// B101 起 `.e` 文本行按 ECL 语义当源码解析：不可达方法里的 `这个命令不存在`
// 文本行在 ECL 也是 错误(37)（探针 tmp/b101-textcode/probe_unreach.py），
// 因此默认与 --strict-all 都必须 rc=3 且报 ECL_37；RawStmt / 导入模块
// 方法体的缺口仍走原“不可达只 warning”口径。
Status test_w13c_unreachable_report() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w13c_unreachable_report: 临时目录失败");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w13c_unreachable\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W13c unreachable parse gap report\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string project = common::path_join(directory, "proj");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json", config},
         {"代码/main.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main\n"
          ".子程序 _启动子程序, 整数型\n"
          "    返回 (0)\n"
          ".子程序 孤立子程序, 整数型\n"
          "    这个命令不存在 (1)\n"
          "    返回 (0)\n"}});
    const std::string e_path = common::path_join(directory, "unreach.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w13c_unreachable_report: t2e 失败: " + t2e.err);
        }
    }
    // 1) 默认：不可达方法里的文本行也按 ECL 报 错误(37)，rc=3 无产物。
    const std::string exe_path = common::path_join(directory, "unreach.exe");
    if (status.ok()) {
        const CliResult exe = run_cli({"exe", e_path, exe_path});
        if (exe.code != 3 ||
            exe.err.find("ECL_37") == std::string::npos ||
            common::path_exists(exe_path)) {
            status = fail("w13c_unreachable_report: 默认 exit=" +
                          std::to_string(exe.code) + " err=" + exe.err);
        }
    }
    // 2) --strict-all：同一文本行错误口径不变。
    if (status.ok()) {
        const std::string strict_exe =
            common::path_join(directory, "unreach_strict.exe");
        const CliResult exe =
            run_cli({"exe", "--strict-all", e_path, strict_exe});
        if (exe.code != 3 || exe.err.find("ECL_37") == std::string::npos) {
            status = fail("w13c_unreachable_report: --strict-all exit=" +
                          std::to_string(exe.code) + " err=" + exe.err);
        }
    }
    // 3) 真实工程回归（可选）：test3/client 默认仍 exit 0，且报告不可达缺口。
    const std::string desktop = w9_desktop_root();
    const std::string client = common::path_join(
        common::path_join(desktop, "test3"),
        "客户端自用版本 - 关检融合版_.e");
    if (status.ok() && !desktop.empty() && common::path_exists(client)) {
        const std::string client_exe =
            common::path_join(directory, "client.exe");
        const CliResult exe = run_cli({"exe", client, client_exe});
        if (exe.code != 0) {
            status = fail("w13c_unreachable_report: client exit=" +
                          std::to_string(exe.code) + " err=" + exe.err);
        } else if (exe.err.find("不可达方法解析缺口报告") ==
                   std::string::npos) {
            status = fail("w13c_unreachable_report: client 缺不可达缺口报告: " +
                          exe.err);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// W6b：真实工程 edge.e 的链式接收者调用（`Event.get_Response().get_Content
// (回调)`）曾因接收者留在实参表首位被 codegen 判为多传实参；归一化后
// 静态编译必须 exit 0。外部样本缺失时跳过。
Status test_w6b_edge_args() {
    const std::string desktop = w9_desktop_root();
    if (desktop.empty()) return {};
    const std::string edge =
        common::path_join(desktop, common::path_join("test", "edge.e"));
    if (!common::path_exists(edge)) return {};
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w6b_edge_args: 临时目录失败");
    const CliResult exe = run_cli(
        {"exe", edge, common::path_join(directory, "edge.exe"), "--static"});
    remove_directory_tree(directory);
    if (exe.code != 0) {
        return fail("w6b_edge_args: edge.e --static exit=" +
                    std::to_string(exe.code) +
                    " err=" + exe.err.substr(0, 2000));
    }
    if (exe.err.find("too many arguments") != std::string::npos) {
        return fail("w6b_edge_args: 仍报 too many arguments");
    }
    return {};
}

// W34：最小 loader exe——LinkImage 内嵌为 PE32，启动时定位 krnln、
// GetNewSock(1000) 取入口，再以 LinkImage 基址调用（ECL 默认编译同构）。
// 检查 PE 结构/导入表/help 记录，并实际运行 console 工程对拍 stdout。
Status test_w34_loader() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w34_loader: 无法创建临时目录");
    }
    const std::string project = common::path_join(directory, "w34_loader");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w34_loader\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W34 loader\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        "    标准输出 (, “a”)\n"
        "    返回 (0)\n";
    Status status = w13b_write_project(
        project, {{"配置.config.json", config},
                  {"代码/main.static.e.txt", code}});
    const std::string e_path = common::path_join(directory, "w34_loader.e");
    const std::string exe_path =
        common::path_join(directory, "w34_loader.exe");
    if (status.ok()) {
        auto t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w34_loader: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    if (status.ok()) {
        auto build = run_cli({"loader-exe", "--dump", project, exe_path});
        if (build.code != 0) {
            status = fail("w34_loader: loader-exe code=" +
                          std::to_string(build.code) + " err=" + build.err);
        } else if (build.out.find("loader-exe:") == std::string::npos ||
                   build.out.find("entry=0x1000") == std::string::npos ||
                   build.out.find("image_rva=0x3000") == std::string::npos ||
                   build.out.find("imports=3") == std::string::npos) {
            status = fail("w34_loader: 输出缺少 loader 字段: " + build.out);
        }
    }
    if (status.ok()) {
        auto bytes = common::read_all(exe_path);
        if (!bytes.ok()) {
            status = fail("w34_loader: 读取 exe 失败: " +
                          bytes.status().to_string());
        } else {
            const std::vector<std::uint8_t>& file = bytes.value();
            auto inspected = codegen::inspect_loader_exe(file);
            if (!inspected.ok()) {
                status = fail("w34_loader: inspect 失败: " +
                              inspected.status().to_string());
            } else {
                const codegen::LoaderExeInfo& info = inspected.value();
                if (info.machine != 0x014C || info.subsystem != 3 ||
                    info.image_base != 0x400000 ||
                    info.entry_rva != 0x1000 || info.image_rva != 0x3000 ||
                    info.image_offset != 0xA00) {
                    status = fail(
                        "w34_loader: PE 结构与 ECL loader 不符: entry=" +
                        std::to_string(info.entry_rva) + " image_rva=" +
                        std::to_string(info.image_rva) + " image_off=" +
                        std::to_string(info.image_offset));
                }
                const std::vector<std::string> expected_dlls = {
                    "kernel32.dll", "user32.dll", "advapi32.dll"};
                if (status.ok() && info.import_dlls != expected_dlls) {
                    std::string actual;
                    for (const std::string& dll : info.import_dlls) {
                        actual += dll + ",";
                    }
                    status = fail("w34_loader: 导入 DLL 不符: " + actual);
                }
                if (status.ok() && info.import_functions.size() != 11) {
                    status = fail("w34_loader: 导入函数数 " +
                                  std::to_string(info.import_functions.size()) +
                                  " != 11");
                }
                if (status.ok() &&
                    std::find(info.import_functions.begin(),
                              info.import_functions.end(),
                              "GetNewSock") !=
                        info.import_functions.end()) {
                    status = fail(
                        "w34_loader: GetNewSock 应是 GetProcAddress 参数，"
                        "不是导入函数");
                }
                // help 段 = 56B 全 0，运行期由 krnln 覆盖为 14 项向量。
                if (status.ok()) {
                    const std::span<const std::uint8_t> image =
                        std::span<const std::uint8_t>(file).subspan(
                            info.image_offset, info.image_size);
                    auto parsed = codegen::parse_link_image(image);
                    if (!parsed.ok()) {
                        status = fail("w34_loader: 内嵌 LinkImage 解析失败: " +
                                      parsed.status().to_string());
                    } else {
                        bool help_ok = false;
                        for (const codegen::LinkImageRecordInfo& record :
                             parsed.value().records) {
                            if (record.name != "help") continue;
                            if (record.data_size != 0x38) continue;
                            bool zero = true;
                            for (std::size_t i = 0; i < record.data_size; ++i) {
                                if (file[info.image_offset +
                                         record.data_offset + i] != 0) {
                                    zero = false;
                                    break;
                                }
                            }
                            help_ok = zero;
                        }
                        if (!help_ok) {
                            status = fail(
                                "w34_loader: help 记录不是 56B 全 0");
                        }
                    }
                }
            }
        }
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string stdout_bytes;
        const Status run =
            run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (!run.ok()) {
            status = run;
        } else if (exit_code != 0) {
            status = fail("w34_loader: 运行退出码 " +
                          std::to_string(exit_code));
        } else if (stdout_bytes != "a") {
            status = fail("w34_loader: stdout \"" + stdout_bytes +
                          "\" != \"a\"");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// W34：可达方法的**返回类型/参数类型**也必须参与类/结构生命周期依赖。
// 工程构造：
//   * 结构 `容器` 含类元素数组 `pts`（元素类 `元素`）；
//   * `取容器` 只通过**返回类型** `容器` 引用该结构（无容器局部/参数）；
//   * `显示容器` 只通过**结构参数** `容器` 引用；
//   * `衍生` 继承 `元素` 但没有任何代码引用它。
// 默认 prune 下，`衍生` 的 `_初始化`/`_销毁` 也必须被保留（旧实现只扫
// 局部变量，会裁掉它们）；编译 exit 0，运行 stdout 与 ECL 一致。
Status test_w34_ret_type_deps() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w34_ret_type_deps: 无法创建临时目录");
    }
    const std::string project = common::path_join(directory, "project");
    const std::string exe_path =
        common::path_join(directory, "w34_ret_type_deps.exe");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w34_ret_type_deps\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W34 返回/参数类型生命周期依赖\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string element_class =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 元素\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        "    n ＝ 0\n"
        ".子程序 _销毁, , , 析构\n"
        "    n ＝ 0\n";
    const std::string derived_class =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 衍生\n"
        ".继承 元素\n"
        ".程序集变量 m, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        "    m ＝ 0\n"
        ".子程序 _销毁, , , 析构\n"
        "    m ＝ 0\n"
        ".子程序 衍生方法, 整数型\n"
        "    返回 (m ＋ 100)\n";
    const std::string main_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main, , W34 返回类型依赖\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 启动\n"
        "    显示容器 (取容器 ())\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 取容器, 容器\n"
        "    返回 (g)\n"
        "\n"
        ".子程序 显示容器\n"
        "    .参数 c, 容器\n"
        "    标准输出 (, 到文本 (c.x) ＋ 字符 (10))\n";
    const std::string globals =
        ".版本 2\n"
        "\n"
        ".全局变量 g, 容器\n";
    const std::string types =
        ".版本 2\n"
        ".数据类型 容器\n"
        ".成员 pts, 元素, , “2”\n"
        ".成员 x, 整数型\n";
    Status status = w13b_write_project(
        project, {{"配置.config.json", config},
                  {"代码/main.static.e.txt", main_code},
                  {"代码/元素.class.e.txt", element_class},
                  {"代码/衍生.class.e.txt", derived_class},
                  {"全局变量.e.txt", globals},
                  {"自定义类型.e.txt", types}});
    // 本用例校验裁剪明细（衍生方法/ctor/dtor 名单）：默认静默，显式打开 dump。
    const char* saved_dump = std::getenv("ECXX_PRUNE_DUMP");
    const std::string saved_dump_value =
        saved_dump != nullptr ? saved_dump : std::string();
    _putenv("ECXX_PRUNE_DUMP=1");
    const auto result = run_cli({"exe", project, exe_path});
    _putenv(saved_dump != nullptr
                ? ("ECXX_PRUNE_DUMP=" + saved_dump_value).c_str()
                : "ECXX_PRUNE_DUMP=");
    if (status.ok() && result.code != 0) {
        status = fail("w34_ret_type_deps: exe exit=" +
                      std::to_string(result.code) + " err=" + result.err);
    }
    if (status.ok()) {
        // 返回/参数类型把 `容器` 与元素类 `元素` 带入依赖图；`元素` 的派生
        // 类 `衍生` 经 collect_lifecycle_type 的派生树展开被保留 ctor/dtor。
        // R15-8 后不再整类保留：未被调用的 `衍生方法` 按期裁剪，保留 7/8。
        if (result.out.find("methods=7/8") == std::string::npos) {
            status = fail("w34_ret_type_deps: 缺少 methods=7/8: " +
                          result.out);
        }
        // `_初始化`/`_销毁` 不得出现在删除报告里；`衍生方法` 现在应被裁。
        for (const std::string_view needle :
             {"方法 \"_初始化\"", "方法 \"_销毁\""}) {
            if (!status.ok()) break;
            if (result.out.find(needle) != std::string::npos) {
                status = fail("w34_ret_type_deps: 不应删除 " +
                              std::string(needle) + ": " + result.out);
            }
        }
        if (status.ok() &&
            result.out.find("方法 \"衍生方法\"") == std::string::npos) {
            status = fail("w34_ret_type_deps: 衍生方法 应被裁剪: " +
                          result.out);
        }
    }
    std::string ecxx_stdout;
    if (status.ok()) {
        int exit_code = -1;
        status =
            run_executable_capture(exe_path, exit_code, ecxx_stdout);
        if (status.ok() && (exit_code != 0 || ecxx_stdout != "0\r\n")) {
            status = fail("w34_ret_type_deps: run exit=" +
                          std::to_string(exit_code) + " stdout=" +
                          w18_escape(ecxx_stdout));
        }
    }
    // ECL 对拍（无 ECL 时跳过）：t2e → ECL make → 比较 stdout。
    if (status.ok()) {
        const std::string ecl = w27d2_ecl_path();
        const std::string epath = w27d2_epath();
        if (ecl.empty() || !common::path_exists(epath)) {
            // 本机无 ECL：只保留 ecxx 侧断言。
        } else {
            const std::string e_path =
                common::path_join(directory, "w34_ret_type_deps.e");
            const std::string ecl_exe =
                common::path_join(directory, "w34_ret_type_deps.ecl.exe");
            const auto t2e = run_cli({"t2e", project, e_path});
            if (t2e.code != 0) {
                status = fail("w34_ret_type_deps: t2e exit=" +
                              std::to_string(t2e.code) + " err=" + t2e.err);
            } else {
                int compile_code = 0;
                status = w13b_run_process(
                    ecl,
                    {"make", w13b_absolute(e_path), w13b_absolute(ecl_exe),
                     "-epath", epath, "-s", "-nologo", "-utf8"},
                    compile_code);
                if (status.ok() && !common::path_exists(ecl_exe)) {
                    status = fail(
                        "w34_ret_type_deps: ECL 未生成 exe (exit=" +
                        std::to_string(compile_code) + ")");
                }
            }
            if (status.ok()) {
                int exit_code = -1;
                std::string ecl_stdout;
                status = run_executable_capture(ecl_exe, exit_code,
                                                ecl_stdout);
                if (status.ok() && exit_code != 0) {
                    status = fail("w34_ret_type_deps: ECL run exit=" +
                                  std::to_string(exit_code));
                } else if (status.ok() && ecl_stdout != ecxx_stdout) {
                    status = fail(
                        "w34_ret_type_deps: stdout ecxx=" +
                        w18_escape(ecxx_stdout) + " ECL=" +
                        w18_escape(ecl_stdout));
                }
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// W35：link-image 调试命令——最小 console 工程（核心命令 + DLL + 用户方法）
// 生成结构可解析的 LinkImage，并验证方法码走 LinkImage 调用 ABI：
//   * 核心命令 `mov ebx,<cmd>; call [help+0x0c]`；
//   * DLL 命令 `mov eax,<index>; call [help+0x04]`；
//   * 不再出现“方法码为 COFF ABI”告警。
Status test_w35_link_image() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w35_link_image: 无法创建临时目录");
    }
    const std::string project = common::path_join(directory, "link_image");
    const std::string dll_text =
        ".版本 2\n"
        "\n"
        ".DLL命令 API_GetTickCount, 整数型, \"kernel32\", \"GetTickCount\"\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    标准输出 (, “Z”)\n"
        "    _辅助 ()\n"
        "    API_GetTickCount ()\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 _辅助, , , 辅助\n"
        "    标准输出 (, “Y”)\n";
    const std::string output = common::path_join(directory, "w35_link_image.bin");

    Status status;
    do {
        status = w22_write_dll_project(project, "w35_link_image", dll_text,
                                       code, false);
        if (!status.ok()) break;
        const CliResult result =
            run_cli({"link-image", project, output, "--dump"});
        if (result.code != 0) {
            status = fail("w35_link_image: link-image exit=" +
                          std::to_string(result.code) + " out=" + result.out +
                          " err=" + result.err);
            break;
        }
        // CallAbi 接线后方法码不应再产生 COFF ABI 告警。
        if (result.err.find("COFF ABI") != std::string::npos) {
            status = fail("w35_link_image: 仍有 COFF ABI 告警: " + result.err);
            break;
        }
        if (result.out.find("link-image:") == std::string::npos ||
            result.out.find("header: first=") == std::string::npos ||
            result.out.find("code: fixups=") == std::string::npos) {
            status = fail("w35_link_image: --dump 输出缺少字段摘要");
            break;
        }
        auto read = common::read_all(output);
        if (!read.ok()) {
            status = read.status();
            break;
        }
        const std::vector<std::uint8_t>& data = read.value();
        if (data.size() < 0x58) {
            status = fail("w35_link_image: 映像小于 0x58");
            break;
        }
        const auto u32 = [&data](std::size_t offset) {
            std::uint32_t value = 0;
            for (int i = 3; i >= 0; --i) {
                value = (value << 8) | data[offset + static_cast<std::size_t>(i)];
            }
            return value;
        };
        const std::uint32_t first = u32(0x24);
        const std::uint32_t entry = u32(0x3C);
        const std::uint32_t code_record = u32(0x4C);
        const std::uint32_t var_record = u32(0x50);
        if (u32(0x28) != 1 || u32(0x2C) != 3 || u32(0x30) != 0) {
            status = fail("w35_link_image: 头部固定字段不符");
            break;
        }
        if (u32(0x54) != first || first < 0x58 || first >= data.size()) {
            status = fail("w35_link_image: 首记录偏移非法");
            break;
        }
        if (entry < 0x58 || entry >= data.size()) {
            status = fail("w35_link_image: 入口偏移非法");
            break;
        }
        if (code_record == 0xFFFFFFFFu || var_record == 0xFFFFFFFFu ||
            code_record >= data.size() || var_record >= data.size()) {
            status = fail("w35_link_image: code/var 记录缺失");
            break;
        }
        // parse_link_image 必须能读回自己写出的结构。
        auto parsed = codegen::parse_link_image(data);
        if (!parsed.ok()) {
            status = fail("w35_link_image: parse 失败: " +
                          parsed.status().to_string());
            break;
        }
        if (parsed.value().first_record != first ||
            parsed.value().entry != entry ||
            parsed.value().code_record != code_record ||
            // G1.5：显式启动桩删除了 `push 0; call help+0x24`，fixup 少 1
            //（启动桩由 4 条降为 3 条）。C81-1b 只在 --independent exe
            // 打开 exit_process 收尾，link-image CLI 产物不变。
            parsed.value().fixups.size() != 8) {
            status = fail("w35_link_image: parse 字段与写入不一致");
            break;
        }
        // 记录链：首条起走 next，名称只能是已知节，code=flag5/var=0x13。
        std::uint32_t offset = first;
        std::size_t guard = 0;
        bool saw_code = false;
        bool saw_var = false;
        while (offset != 0xFFFFFFFFu) {
            if (++guard > 8 || offset + 0x38 > data.size()) {
                status = fail("w35_link_image: 记录链越界");
                break;
            }
            std::string name;
            for (std::size_t i = 0; i < 8; ++i) {
                const std::uint8_t byte = data[offset + 0x0C + i];
                if (byte == 0) break;
                name.push_back(static_cast<char>(byte));
            }
            const std::uint32_t flag = u32(offset + 0x08);
            const std::uint32_t count = u32(offset + 0x30);
            if (name == "code") {
                if (flag != 5 || count == 0) {
                    status = fail("w35_link_image: code 记录 flag/表为空");
                    break;
                }
                for (std::uint32_t i = 0; i < count; ++i) {
                    const std::uint32_t fixup =
                        u32(offset + 0x38 + i * 4);
                    if ((fixup & 7u) > 3u) {
                        status = fail("w35_link_image: fixup kind 非法");
                        break;
                    }
                }
                if (!status.ok()) break;
                saw_code = true;
            } else if (name == "var") {
                if (flag != 0x13) {
                    status = fail("w35_link_image: var 记录 flag 非 0x13");
                    break;
                }
                saw_var = true;
            } else if (name != "const" && name != "form" && name != "help" &&
                       name != "export" && name != "@reloc1") {
                status = fail("w35_link_image: 未知记录名 " + name);
                break;
            }
            offset = u32(offset + 0x04);
        }
        if (!status.ok()) break;
        if (!saw_code || !saw_var) {
            status = fail("w35_link_image: 记录链缺少 code/var");
            break;
        }

        // CallAbi::kLinkImage 接线验证：核心命令
        //   `mov ebx,<cmd*4>; call <help+0x0c thunk>`，
        // DLL 命令 `mov eax,<index>; call <help+0x04 thunk>`。
        // parse_link_image 摘要不填 records，直接按 code 记录头取数据视图。
        const std::uint32_t code_data = u32(code_record + 0x2C);
        const std::uint32_t code_size = u32(code_record + 0x24);
        if (code_data == 0xFFFFFFFFu || code_size == 0 ||
            static_cast<std::uint64_t>(code_data) + code_size > data.size()) {
            status = fail("w35_link_image: 缺少 code 数据");
            break;
        }
        const auto code_u32 = [&](std::size_t at) {
            return u32(static_cast<std::size_t>(code_data) + at);
        };
        const auto is_thunk = [&](std::size_t at, std::uint32_t help_offset) {
            return at + 6 <= code_size && data[code_data + at] == 0xFF &&
                   data[code_data + at + 1] == 0x25 &&
                   code_u32(at + 2) == help_offset;
        };
        bool saw_core = false;
        bool saw_dll = false;
        for (std::size_t at = 0; at + 10 <= code_size; ++at) {
            const std::uint8_t* bytes = data.data() + code_data + at;
            const std::int32_t displacement =
                static_cast<std::int32_t>(code_u32(at + 6));
            const std::int64_t target =
                static_cast<std::int64_t>(at) + 10 + displacement;
            if (target < 0) continue;
            if (bytes[0] == 0xBB && bytes[5] == 0xE8) {
                const std::uint32_t immediate = code_u32(at + 1);
                if (immediate != 0 && immediate % 4 == 0 &&
                    is_thunk(static_cast<std::size_t>(target), 0x0C)) {
                    saw_core = true;
                }
            }
            if (bytes[0] == 0xB8 && bytes[5] == 0xE8) {
                const std::uint32_t immediate = code_u32(at + 1);
                if (immediate == 0 &&
                    is_thunk(static_cast<std::size_t>(target), 0x04)) {
                    saw_dll = true;
                }
            }
        }
        if (!saw_core || !saw_dll) {
            status = fail("w35_link_image: 方法码未走 LinkImage ABI core=" +
                          std::to_string(saw_core) + " dll=" +
                          std::to_string(saw_dll));
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// W35：LinkImage 调用 ABI（MethodCodegenOptions::CallAbi::kLinkImage）。
//
// 代码级验证（不依赖 exe 编译路径，直接 generate_method_ex + LinkImage）：
//   * 核心命令 = `mov ebx,<命令 index*4>; call <help+0x0c thunk>`；
//   * link_image 追加 `FF 25 0C 00 00 00` thunk，操作数进 fixup kind0；
//   * DLL 命令 = `mov eax,<import index>; call <help+0x04 thunk>`，立即数
//     位置进 @reloc1 表 2；
//   * 用户方法同节 rel32 直接调用，不产生外部重定位。
Status test_w35_call_abi() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w35_call_abi: 无法创建临时目录");
    const std::string project = common::path_join(directory, "project");
    const std::string dll_text =
        ".版本 2\n"
        "\n"
        ".DLL命令 API_GetTickCount, 整数型, \"kernel32\", \"GetTickCount\"\n";
    const std::string code_text =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main, , w35 call abi\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    标准输出 (, “Z”)\n"
        "    _辅助 ()\n"
        "    API_GetTickCount ()\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 _辅助, , , 辅助\n"
        "    标准输出 (, “Y”)\n";

    Status status = w22_write_dll_project(project, "w35_call_abi", dll_text,
                                          code_text, false);
    ast::Program program;
    if (status.ok()) status = w16_load_txt_probe(project, program);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) {
        remove_directory_tree(directory);
        return layout.status();
    }
    auto startup = codegen::find_startup_method(program);
    if (!startup.ok()) {
        remove_directory_tree(directory);
        return startup.status();
    }

    // 启动方法恒在 code 偏移 0，其余按声明顺序。
    std::vector<std::uint32_t> order;
    order.push_back(startup.value());
    for (std::uint32_t i = 0; i < program.methods.size(); ++i) {
        if (i != startup.value()) order.push_back(i);
    }

    codegen::UserMethodTable methods;
    methods.methods.resize(program.methods.size());
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        codegen::UserMethodTarget& target = methods.methods[i];
        target.tag = program.methods[i].tag;
        target.index = static_cast<std::uint32_t>(i);
        target.params = program.methods[i].params;
        target.ret_type = program.methods[i].ret_type;
        target.name =
            std::string(ast::string_at(program, program.methods[i].name));
        target.symbol = "__ecxx_m_" + std::to_string(i);
        target.emitted = true;
        methods.by_tag.emplace(target.tag, i);
    }
    codegen::DllCallTable dll_calls;
    codegen::MethodCodegenOptions options;
    options.user_methods = &methods;
    options.dll_calls = &dll_calls;
    options.call_abi = codegen::CallAbi::kLinkImage;

    std::vector<codegen::GeneratedMethod> generated(program.methods.size());
    codegen::ProgramObject object;
    object.startup_method = "_启动子程序";
    std::vector<std::uint8_t> code;
    std::unordered_map<std::string, std::uint32_t> method_offsets;
    std::vector<std::uint8_t> const_data;
    std::unordered_map<std::string, std::uint32_t> const_offsets;
    std::uint32_t auxiliary_offset = 0xFFFFFFFFu;

    for (const std::uint32_t index : order) {
        auto result = codegen::generate_method_ex(
            program, program.methods[index], layout.value(), options);
        if (!result.ok()) {
            remove_directory_tree(directory);
            return fail("w35_call_abi: 方法 codegen 失败: " +
                        result.status().to_string());
        }
        generated[index] = result.take();
        codegen::ProgramMethodInfo info;
        info.tag = program.methods[index].tag;
        info.index = index;
        info.offset = static_cast<std::uint32_t>(code.size());
        info.size = static_cast<std::uint32_t>(generated[index].code.size());
        info.name = ast::string_at(program, program.methods[index].name);
        info.startup = index == startup.value();
        if (info.name == "_辅助") auxiliary_offset = info.offset;
        method_offsets.emplace(methods.methods[index].symbol, info.offset);
        object.methods.push_back(std::move(info));
        code.insert(code.end(), generated[index].code.begin(),
                    generated[index].code.end());
        for (const codegen::TextConstant& constant :
             generated[index].text_constants) {
            if (const_offsets.find(constant.symbol) != const_offsets.end()) {
                continue;
            }
            const std::uint32_t offset =
                static_cast<std::uint32_t>(const_data.size());
            const_data.insert(const_data.end(), constant.bytes.begin(),
                              constant.bytes.end());
            const_offsets.emplace(constant.symbol, offset);
            codegen::ProgramConstantEntry entry;
            entry.symbol = constant.symbol;
            entry.offset = offset;
            entry.size = static_cast<std::uint32_t>(constant.bytes.size());
            object.constants.push_back(std::move(entry));
        }
    }

    const auto write_u32 = [](std::vector<std::uint8_t>& bytes,
                              std::size_t offset, std::uint32_t value) {
        for (int i = 0; i < 4; ++i) {
            bytes[offset + static_cast<std::size_t>(i)] =
                static_cast<std::uint8_t>((value >> (8 * i)) & 0xFFu);
        }
    };
    const auto read_u32 = [](const std::vector<std::uint8_t>& bytes,
                             std::size_t offset) {
        std::uint32_t value = 0;
        for (int i = 3; i >= 0; --i) {
            value = (value << 8) |
                    bytes[offset + static_cast<std::size_t>(i)];
        }
        return value;
    };

    // 同节用户方法 REL32 就地回填；其余修正交给 LinkImage。
    for (const codegen::ProgramMethodInfo& info : object.methods) {
        for (const codegen::GlobalFixup& fixup :
             generated[info.index].fixups) {
            const std::uint32_t offset = info.offset + fixup.code_offset;
            if (fixup.type == 0x0014 &&
                fixup.symbol.rfind("__ecxx_m_", 0) == 0) {
                const auto target =
                    method_offsets.find(std::string(fixup.symbol));
                if (target == method_offsets.end()) {
                    remove_directory_tree(directory);
                    return fail("w35_call_abi: 用户方法符号未发射: " +
                                std::string(fixup.symbol));
                }
                const std::int32_t displacement = static_cast<std::int32_t>(
                    target->second - (offset + 4));
                write_u32(code, offset,
                          static_cast<std::uint32_t>(displacement));
                continue;
            }
            codegen::ProgramRelocation relocation;
            relocation.offset = offset;
            relocation.symbol = std::string(fixup.symbol);
            relocation.type = fixup.type;
            object.relocations.push_back(std::move(relocation));
        }
    }
    object.code = std::move(code);
    object.const_data = std::move(const_data);
    object.data_size = 0;
    object.dll_imports = dll_calls.entries;

    auto image = codegen::emit_link_image(program, object);
    if (!image.ok()) {
        remove_directory_tree(directory);
        return fail("w35_call_abi: emit_link_image 失败: " +
                    image.status().to_string());
    }
    const codegen::LinkImageSummary& summary = image.value().summary;
    const std::vector<std::uint8_t>& bytes = image.value().bytes;
    if (!summary.unresolved_symbols.empty()) {
        remove_directory_tree(directory);
        return fail("w35_call_abi: 存在未解析符号 " +
                    summary.unresolved_symbols.front());
    }
    std::uint32_t code_data = 0xFFFFFFFFu;
    std::uint32_t code_size = 0;
    for (const codegen::LinkImageRecordInfo& record : summary.records) {
        if (record.name == "code") {
            code_data = record.data_offset;
            code_size = record.data_size;
        }
    }
    if (code_data == 0xFFFFFFFFu) {
        remove_directory_tree(directory);
        return fail("w35_call_abi: LinkImage 缺少 code 记录");
    }
    const auto code_u32 = [&](std::size_t offset) {
        return read_u32(bytes, code_data + offset);
    };
    const auto is_help_thunk = [&](std::uint32_t offset,
                                   std::uint32_t help) {
        return static_cast<std::uint64_t>(offset) + 6 <= code_size &&
               bytes[code_data + offset] == 0xFF &&
               bytes[code_data + offset + 1] == 0x25 &&
               code_u32(offset + 2) == help;
    };

    // 1) 核心命令：mov ebx,<cmd*4>; call <help+0x0c thunk>。
    const codegen::ProgramMethodInfo& startup_info = object.methods.front();
    const std::size_t startup_end =
        static_cast<std::size_t>(startup_info.offset) + startup_info.size;
    bool saw_core_call = false;
    std::uint32_t core_command = 0;
    bool saw_dll_call = false;
    bool saw_user_call = false;
    for (std::size_t at = startup_info.offset; at + 10 <= startup_end; ++at) {
        if (bytes[code_data + at] == 0xBB &&
            bytes[code_data + at + 5] == 0xE8) {
            const std::uint32_t immediate = code_u32(at + 1);
            if (immediate != 0 && immediate % 4 == 0) {
                const std::int32_t displacement =
                    static_cast<std::int32_t>(code_u32(at + 6));
                const std::uint32_t target = static_cast<std::uint32_t>(
                    static_cast<std::int64_t>(at) + 10 + displacement);
                if (is_help_thunk(target, 0x0C)) {
                    saw_core_call = true;
                    core_command = immediate / 4;
                }
            }
        }
        if (bytes[code_data + at] == 0xB8 &&
            bytes[code_data + at + 5] == 0xE8) {
            const std::uint32_t immediate = code_u32(at + 1);
            const std::int32_t displacement =
                static_cast<std::int32_t>(code_u32(at + 6));
            const std::uint32_t target = static_cast<std::uint32_t>(
                static_cast<std::int64_t>(at) + 10 + displacement);
            if (immediate == 0 && is_help_thunk(target, 0x04)) {
                saw_dll_call = true;
            }
        }
        if (bytes[code_data + at] == 0xE8) {
            const std::int32_t displacement =
                static_cast<std::int32_t>(code_u32(at + 1));
            const std::uint32_t target = static_cast<std::uint32_t>(
                static_cast<std::int64_t>(at) + 5 + displacement);
            if (target == auxiliary_offset) saw_user_call = true;
        }
    }
    if (!saw_core_call || !saw_dll_call || !saw_user_call) {
        remove_directory_tree(directory);
        return fail("w35_call_abi: 调用形态缺失 core=" +
                    std::to_string(saw_core_call) + " dll=" +
                    std::to_string(saw_dll_call) + " user=" +
                    std::to_string(saw_user_call));
    }
    // `标准输出` = krnln 的 fputs；命令表字节偏移 = index*4。
    auto krnln = libmeta::load_library("krnln");
    if (krnln.ok()) {
        for (const libmeta::CommandInfo& command : krnln.value()->commands) {
            if (command.eg_name == "fputs") {
                if (core_command != command.index) {
                    remove_directory_tree(directory);
                    return fail("w35_call_abi: 核心命令 index=" +
                                std::to_string(core_command) + " != fputs " +
                                std::to_string(command.index));
                }
                break;
            }
        }
    }

    // 2) help thunk 已进 fixup 表（kind0），0x0c 与 0x04 各至少一条。
    bool fixup_0c = false;
    bool fixup_04 = false;
    for (const codegen::LinkImageFixup& fixup : summary.fixups) {
        if (fixup.kind != 0) continue;
        if (fixup.code_offset < 2) continue;
        const std::uint32_t thunk = fixup.code_offset - 2;
        if (is_help_thunk(thunk, 0x0C)) fixup_0c = true;
        if (is_help_thunk(thunk, 0x04)) fixup_04 = true;
    }
    if (!fixup_0c || !fixup_04) {
        remove_directory_tree(directory);
        return fail("w35_call_abi: fixup 缺 help thunk kind0: 0x0c=" +
                    std::to_string(fixup_0c) + " 0x04=" +
                    std::to_string(fixup_04));
    }

    // 3) @reloc1 表 2 = DLL import index 立即数位置。
    bool reloc1_ok = false;
    for (const codegen::LinkImageRecordInfo& record : summary.records) {
        if (record.name != "@reloc1") continue;
        const std::size_t base = record.data_offset;
        if (record.data_size < 8) break;
        const std::uint32_t n1 = read_u32(bytes, base);
        std::size_t cursor = base + 4 + static_cast<std::size_t>(n1) * 4;
        if (cursor + 4 > base + record.data_size) break;
        const std::uint32_t n2 = read_u32(bytes, cursor);
        cursor += 4;
        if (n2 != 1 || cursor + 4 > base + record.data_size) break;
        const std::uint32_t operand = read_u32(bytes, cursor);
        // 操作数是 `mov eax,0` 的立即数位置（唯一 DLL 命令 import index 0）。
        if (operand >= 1 &&
            static_cast<std::uint64_t>(operand) + 4 <= code_size &&
            bytes[code_data + operand - 1] == 0xB8 &&
            code_u32(operand) == 0) {
            reloc1_ok = true;
        }
    }
    if (!reloc1_ok) {
        remove_directory_tree(directory);
        return fail("w35_call_abi: @reloc1 表 2 未记录 DLL import 立即数");
    }
    remove_directory_tree(directory);
    return {};
}

// W35：EPK + 声明 `.ec`。
//   * EPK 是裸 LinkImage：记录链 form/help/code/var/export、head 0x28/0x2c/
// B101：`.e` 内可达的无 TAG 文本行，内容是合法源码语句——ECL 编译并执行
// （探针 p2_cons_call：标准输出(同名())，输出 2）。fixture 的 0x0C 模块
// 声明桩由同目录 mod_a.ec/mod_b.ec 填充；跨模块同名取最后一个模块。
Status test_b101_text_code_legal_e() {
    const std::string fixture = common::path_join(
        w13b_repo_root(), "tests/fixtures/b101-textcode/p2_cons_call.e");
    if (!common::path_exists(fixture)) {
        return fail("b101_text_code_legal_e: 缺少 fixture p2_cons_call.e");
    }
    const CliResult check = run_cli({"check", fixture});
    const std::string check_text = check.out + check.err;
    if (check.code != 0 || check_text.find("ECL_") != std::string::npos) {
        return fail("b101_text_code_legal_e: check rc=" +
                    std::to_string(check.code) + " err=" + check_text);
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b101_text_code_legal_e: 临时目录失败");
    const std::string exe_path = common::path_join(directory, "legal.exe");
    const CliResult exe = run_cli({"exe", fixture, exe_path});
    if (exe.code != 0 || !common::path_exists(exe_path)) {
        remove_directory_tree(directory);
        return fail("b101_text_code_legal_e: exe rc=" +
                    std::to_string(exe.code) + " err=" + exe.err);
    }
    int exit_code = -1;
    std::string output;
    if (auto status = run_executable_capture(exe_path, exit_code, output);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    remove_directory_tree(directory);
    std::string trimmed = output;
    while (!trimmed.empty() &&
           (trimmed.back() == '\r' || trimmed.back() == '\n')) {
        trimmed.pop_back();
    }
    if (exit_code != 0 || trimmed != "2") {
        return fail("b101_text_code_legal_e: 运行输出=" + trimmed +
                    " exit=" + std::to_string(exit_code));
    }
    return {};
}

// B101：非法文本行按 ECL 报 错误(14)（ECL 1.2.5.7 rc=-5）。
Status test_b101_text_code_invalid_expr_e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b101_text_code_invalid_expr_e: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b101_text_code_invalid\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B101 invalid text code line\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string project = common::path_join(directory, "proj");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json", config},
         {"代码/main.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main\n"
          ".子程序 _启动子程序, 整数型\n"
          "    标准输出 (, 1) 多余后缀\n"
          "    返回 (0)\n"}});
    const std::string e_path = common::path_join(directory, "invalid.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("b101_text_code_invalid_expr_e: t2e rc=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    if (status.ok()) {
        const CliResult check = run_cli({"check", e_path});
        const std::string check_text = check.out + check.err;
        if (check.code != 1 ||
            check_text.find("ECL_14") == std::string::npos ||
            check_text.find("存在无效的字符、名称、运算符或表达式。") ==
                std::string::npos) {
            status = fail("b101_text_code_invalid_expr_e: check rc=" +
                          std::to_string(check.code) + " err=" + check_text);
        }
    }
    if (status.ok()) {
        const std::string exe_path = common::path_join(directory, "invalid.exe");
        const CliResult exe = run_cli({"exe", e_path, exe_path});
        if (exe.code != 3 || exe.err.find("ECL_14") == std::string::npos ||
            common::path_exists(exe_path)) {
            status = fail("b101_text_code_invalid_expr_e: exe rc=" +
                          std::to_string(exe.code) + " err=" + exe.err);
        }
    }
    remove_directory_tree(directory);
    return status;
}

}  // namespace detail
}  // namespace ecxx::cli
