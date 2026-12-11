// ecxx — test_e2e_w18_w20b.cpp W18-W20B 基础运行
// 批 51：自 src/cli/tests/test_e2e.cpp 纯移动拆分；测试名/注册顺序/full_only 不变。
#include "cli/tests/test_internal.h"

namespace ecxx::cli {
namespace detail {

W18Stats g_w18_stats;

Status w18_compile_run(std::string_view label, std::string_view input,
                       std::string_view expected, std::string& actual_out) {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w18: cannot create temp directory");
    const std::string exe_path =
        common::path_join(directory, std::string(label) + ".exe");
    auto result = run_cli({"exe", std::string(input), exe_path});
    if (result.code != 0 ||
        !exe_build_ok(result.out)) {
        remove_directory_tree(directory);
        return fail("w18 " + std::string(label) + ": exe failed code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    g_w18_stats.calls += w18_field(result.out, " calls=");
    g_w18_stats.texts += w18_field(result.out, " texts=");
    const double total_ms = w18_total_ms(result.out);
    if (total_ms > g_w18_stats.max_total_ms) {
        g_w18_stats.max_total_ms = total_ms;
    }

    int exit_code = -1;
    std::string stdout_bytes;
    const Status run_status =
        run_executable_capture(exe_path, exit_code, stdout_bytes);
    remove_directory_tree(directory);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail("w18 " + std::string(label) + ": exe exit code " +
                    std::to_string(exit_code));
    }
    actual_out = stdout_bytes;
    if (stdout_bytes != expected) {
        return fail("w18 " + std::string(label) + ": stdout " +
                    w18_escape(stdout_bytes) + " != " +
                    w18_escape(expected));
    }
    ++g_w18_stats.links;
    ++g_w18_stats.outputs;
    return {};
}

Status test_w18_console() {
    const std::string path = w16_console_path();
    if (path.empty()) return {};  // 样本不在本机：跳过。
    std::string output;
    if (auto status = w18_compile_run("console", path, "a", output);
        !status.ok()) {
        // ECL console.exe 只输出 `a`；若带行尾转换则接受 `a\r\n`。
        if (output != "a\r\n") return status;
        ++g_w18_stats.links;
        ++g_w18_stats.outputs;
    }
    g_w18_stats.console_stdout = w18_escape(output);
    return {};
}

Status test_w18_text() {
    const std::string root = w16_repo_root();
    if (root.empty()) return {};
    const std::string probe = common::path_join(
        root, common::path_join("tools", common::path_join(
                                             "harvest", common::path_join(
                                                            "probes",
                                                            "03_text_a"))));
    if (!common::path_exists(probe)) return {};
    std::string output;
    if (auto status =
            w18_compile_run("text", probe, "HARVEST-A\r\n", output);
        !status.ok()) {
        return status;
    }
    g_w18_stats.text_stdout = w18_escape(output);
    return {};
}

Status test_w18_arith() {
    const std::string root = w16_repo_root();
    if (root.empty()) return {};
    const std::string probe = common::path_join(
        root, common::path_join("tools", common::path_join(
                                             "harvest", common::path_join(
                                                            "probes",
                                                            "05_arith_a"))));
    if (!common::path_exists(probe)) return {};
    std::string output;
    if (auto status =
            w18_compile_run("arith", probe, "9|3|1|11|\r\n", output);
        !status.ok()) {
        return status;
    }
    g_w18_stats.arith_stdout = w18_escape(output);
    return {};
}

W19Stats g_w19_stats;


Status w19_compile_run(std::string_view label, std::string_view input,
                       std::string_view expected, std::string& actual_out) {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w19: cannot create temp directory");
    const std::string exe_path =
        common::path_join(directory, std::string(label) + ".exe");
    auto result = run_cli({"exe", std::string(input), exe_path});
    if (result.code != 0 ||
        !exe_build_ok(result.out)) {
        remove_directory_tree(directory);
        return fail("w19 " + std::string(label) + ": exe failed code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    int exit_code = -1;
    std::string stdout_bytes;
    const Status run_status =
        run_executable_capture(exe_path, exit_code, stdout_bytes);
    remove_directory_tree(directory);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail("w19 " + std::string(label) + ": exe exit code " +
                    std::to_string(exit_code));
    }
    actual_out = stdout_bytes;
    if (stdout_bytes != expected) {
        return fail("w19 " + std::string(label) + ": stdout " +
                    w18_escape(stdout_bytes) + " != " +
                    w18_escape(expected));
    }
    ++g_w19_stats.outputs;
    return {};
}

// W18：`结束 ()`（krnln 命令下标 14 / reserved=15）。
// ECL 1.2.5.7 实测（txt 探针、OBJ 反汇编）：
//   无参数、无返回值；生成 `push 0; call _krnl_MExitProcess`（ehelpfn+0x24），
//   进程立即退出（退出码 0）；后续语句仍写入 OBJ 但运行期不可达。
// `结束 (0)` 被 ECL 以错误(10045)（参数过多）拒绝，ecxx 同样报错。
Status test_w18_end_command() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w18_end: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "end_cmd");
    const std::string exe_path = common::path_join(directory, "end_cmd.exe");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w18_end_command\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W18 结束命令\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main, , W18 结束命令\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    标准输出 (, “A”)\n"
        "    结束 ()\n"
        "    标准输出 (, “B”)\n"
        "    返回 (7)\n";
    const std::string code_path = common::path_join(
        common::path_join(project, "代码"), "main.static.e.txt");
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) status = w19_write_file(code_path, code);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    auto build = run_cli({"exe", project, exe_path});
    const std::string combined = build.out + "\n" + build.err;
    if (build.code != 0 ||
        !exe_build_ok(build.out)) {
        remove_directory_tree(directory);
        return fail("w18_end: exe code=" + std::to_string(build.code) +
                    " out=" + build.out + " err=" + build.err);
    }
    if (combined.find("结束 (reserved=15)") != std::string::npos) {
        remove_directory_tree(directory);
        return fail("w18_end: startup method still degraded: " + combined);
    }
    // 两个 标准输出 调用都必须发射（ECL 保留 结束 之后的语句代码）。
    if (w18_field(build.out, " calls=") != 2) {
        remove_directory_tree(directory);
        return fail("w18_end: expected calls=2 out=" + build.out);
    }
    int exit_code = -1;
    std::string stdout_bytes;
    status = run_executable_capture(exe_path, exit_code, stdout_bytes);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    if (exit_code != 0) {
        remove_directory_tree(directory);
        return fail("w18_end: exit code " + std::to_string(exit_code) +
                    " (ECL=0)");
    }
    // 结束 之后的 `标准输出 B` 不得执行（ECL OBJ 保留其代码，运行期不可达）。
    if (stdout_bytes.find('B') != std::string::npos) {
        remove_directory_tree(directory);
        return fail("w18_end: statement after 结束 executed: " +
                    w18_escape(stdout_bytes));
    }
    // ECL 拒绝 `结束 (0)`（参数过多，错误 10045）；ecxx 不得静默接受。
    const std::string bad_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main, , W18 结束命令\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    结束 (0)\n"
        "    返回 (0)\n";
    status = w19_write_file(code_path, bad_code);
    auto bad = status.ok()
                   ? run_cli({"exe", project,
                              common::path_join(directory, "end_arg.exe")})
                   : CliResult{};
    remove_directory_tree(directory);
    if (!status.ok()) return status;
    if (bad.code == 0) {
        return fail("w18_end: 结束 (0) was accepted (ECL error 10045)");
    }
    return {};
}

std::string w19_probe_path(std::string_view root, std::string_view name) {
    return common::path_join(
        std::string(root),
        common::path_join(
            "tools", common::path_join(
                         "harvest", common::path_join(
                                        "probes", std::string(name)))));
}

// 代码生成性能（不含链接）：同一方法重复生成，取平均毫秒。
Status w19_bench_generate(const ast::Program& program) {
    auto selected = codegen::find_startup_method(program);
    if (!selected.ok()) return selected.status();
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    constexpr int kIterations = 100;
    codegen::MethodCodegenOptions options;
    std::vector<std::string> warnings;
    for (int i = 0; i < 5; ++i) {
        auto generated = codegen::generate_method_ex(
            program, program.methods[selected.value()], layout.value(),
            options, &warnings);
        if (!generated.ok()) return generated.status();
    }
    const auto start = BenchClock::now();
    for (int i = 0; i < kIterations; ++i) {
        auto generated = codegen::generate_method_ex(
            program, program.methods[selected.value()], layout.value(),
            options, &warnings);
        if (!generated.ok()) return generated.status();
    }
    const double elapsed = elapsed_ms(start, BenchClock::now());
    g_w19_stats.gen_ms = elapsed / kIterations;
    g_w19_stats.gen_methods += kIterations;
    return {};
}

Status w19_run_probe(std::string_view name, std::string_view expected,
                     std::string& captured) {
    const std::string root = w16_repo_root();
    if (root.empty()) return {};
    const std::string probe = w19_probe_path(root, name);
    if (!common::path_exists(probe)) return {};
    if (auto status = w19_compile_run(name, probe, expected, captured);
        !status.ok()) {
        return status;
    }
    ast::Program program;
    if (auto status = w16_load_txt_probe(probe, program); !status.ok()) {
        return status;
    }
    return w19_bench_generate(program);
}

Status test_w19_ctrl_a() {
    if (auto status =
            w19_run_probe("07_ctrl_a", "9|\r\n", g_w19_stats.ctrl_a);
        !status.ok()) {
        return status;
    }
    return {};
}

Status test_w19_ctrl_b() {
    if (auto status =
            w19_run_probe("08_ctrl_b", "6|\r\n", g_w19_stats.ctrl_b);
        !status.ok()) {
        return status;
    }
    return {};
}

Status w19_build_project(const std::string& project) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w19_judge_loops\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W19 判断/默认/嵌套循环\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main, , W19 判断与嵌套循环\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    .局部变量 i, 整数型\n"
        "    .局部变量 j, 整数型\n"
        "    .局部变量 n, 整数型\n"
        "    .局部变量 s, 整数型\n"
        "    .局部变量 k, 整数型\n"
        "    .变量循环首 (1, 3, 1, i)\n"
        "        .计次循环首 (i, j)\n"
        "            s ＝ s ＋ j\n"
        "        .计次循环尾 ()\n"
        "    .变量循环尾 ()\n"
        "    .判断开始 (s ＝ 6)\n"
        "        n ＝ 1\n"
        "    .判断 (s ＝ 7)\n"
        "        n ＝ 2\n"
        "    .默认\n"
        "        n ＝ 3\n"
        "    .判断结束\n"
        "    .判断循环首 (n ＜ 5)\n"
        "        n ＝ n ＋ 1\n"
        "        .如果真 (n ＝ 4)\n"
        "            .到循环尾 ()\n"
        "        .如果真结束\n"
        "        s ＝ s ＋ 10\n"
        "    .判断循环尾 ()\n"
        "    .循环判断首 ()\n"
        "        k ＝ k ＋ 1\n"
        "        .如果真 (k ＝ 2)\n"
        "            .跳出循环 ()\n"
        "        .如果真结束\n"
        "    .循环判断尾 (k ＜ 10)\n"
        "    标准输出 (, 到文本 (s) ＋ “|” ＋ 到文本 (n) ＋ “|” ＋ "
        "到文本 (k) ＋ “|” ＋ 字符 (10))\n"
        "    返回 (0)\n";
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

Status test_w19_judge_loops() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w19: cannot create temp directory");
    const std::string project = common::path_join(directory, "judge_loops");
    Status status = w19_build_project(project);
    if (status.ok()) {
        status = w19_compile_run("judge_loops", project, "20|5|2|\r\n",
                                 g_w19_stats.judge_loops);
    }
    if (status.ok()) {
        ast::Program program;
        status = w16_load_txt_probe(project, program);
        if (status.ok()) status = w19_bench_generate(program);
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- W19：变量循环步长 0（ECL 接受，运行期死循环） ----------
//
// ECL 1.2.5.7 实测（docs/reference/backlog-ecl-repro.md §7）：常量步长 0
// 编译期接受；运行期循环变量不前进，直到源码 `跳出循环`。因此下面各形态
// 都必须编译成功（不再报 10064），并由 `跳出循环` 用例验证运行输出 6。

Status w19_step_zero_project(std::string_view label, std::string_view body) {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w19_step_zero: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "step_zero");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w19_step_zero\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W19 变量循环零步长\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main, , W19 零步长\n"
        "\n"
        ".常量 ZERO, \"0\"\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    .局部变量 i, 整数型\n"
        "    .局部变量 n, 整数型\n"
        "    .局部变量 e, 整数型\n"
        "    .局部变量 st, 整数型\n" +
        std::string(body) +
        "    返回 (0)\n";
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "main.static.e.txt"),
            code);
    }
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string exe_path =
        common::path_join(directory, "step_zero.exe");
    auto result = run_cli({"exe", project, exe_path});
    remove_directory_tree(directory);
    const std::string prefix = "w19_step_zero " + std::string(label) + ": ";
    if (result.code != 0 ||
        !exe_build_ok(result.out)) {
        return fail(prefix + "expected success, code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    return {};
}

// 源码与 tmp/r-backlog/var_loop_step0 同源：步长 0 + 条件 跳出循环，
// ECL 与 ecxx 都应输出 6。txt 直编与 t2e → .e 两条通路都要覆盖。
// 默认自测（2 次链接），其余 12 种步长形态的编译用例留在 --full。
Status test_w19_step_zero_run() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w19_step_zero_run: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "step_zero_run");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w19_step_zero_run\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W19 变量循环零步长运行\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main, , W19 零步长运行\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    .局部变量 i, 整数型\n"
        "    .局部变量 n, 整数型\n"
        "    .变量循环首 (1, 3, 0, i)\n"
        "        n ＝ n ＋ 1\n"
        "        .如果真 (n ＞ 5)\n"
        "            跳出循环 ()\n"
        "        .如果真结束\n"
        "    .变量循环尾 ()\n"
        "    标准输出 (, 到文本 (n))\n"
        "    返回 (0)\n";
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "main.static.e.txt"),
            code);
    }
    const auto compile_run = [&](std::string_view label,
                                 const std::string& input) -> Status {
        const std::string exe_path =
            common::path_join(directory, std::string(label) + ".exe");
        auto result = run_cli({"exe", input, exe_path});
        if (result.code != 0 ||
            !exe_build_ok(result.out)) {
            return fail("w19_step_zero_run " + std::string(label) +
                        ": exe failed code=" + std::to_string(result.code) +
                        " out=" + result.out + " err=" + result.err);
        }
        int exit_code = -1;
        std::string stdout_bytes;
        const Status run_status =
            run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (!run_status.ok()) return run_status;
        if (exit_code != 0) {
            return fail("w19_step_zero_run " + std::string(label) +
                        ": exe exit code " + std::to_string(exit_code));
        }
        if (stdout_bytes != "6") {
            return fail("w19_step_zero_run " + std::string(label) +
                        ": stdout " + w18_escape(stdout_bytes) + " != 6");
        }
        return {};
    };
    if (status.ok()) status = compile_run("txt", project);
    if (status.ok()) {
        const std::string e_path =
            common::path_join(directory, "step_zero_run.e");
        auto t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w19_step_zero_run: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        } else {
            status = compile_run("dot_e", e_path);
        }
    }
    remove_directory_tree(directory);
    return status;
}

Status test_w19_step_zero() {
    struct Case {
        const char* label;
        const char* body;
    };
    static const Case cases[] = {
        {"literal_zero",
         "    .变量循环首 (1, 3, 0, i)\n    .变量循环尾 ()\n"},
        {"const_zero",
         "    .变量循环首 (1, 3, #ZERO, i)\n    .变量循环尾 ()\n"},
        {"expr_zero",
         "    .变量循环首 (1, 3, 1 － 1, i)\n    .变量循环尾 ()\n"},
        {"double_zero",
         "    .变量循环首 (1, 3, 0.0, i)\n    .变量循环尾 ()\n"},
        {"equal_bounds",
         "    .变量循环首 (2, 2, 0, i)\n    .变量循环尾 ()\n"},
        {"runtime_bounds",
         "    .变量循环首 (n, e, 0, i)\n    .变量循环尾 ()\n"},
        {"conditional_break",
         "    .变量循环首 (1, 3, 0, i)\n"
         "        .如果真 (n ＝ 0)\n"
         "            .跳出循环 ()\n"
         "        .如果真结束\n"
         "    .变量循环尾 ()\n"},
        {"step_one",
         "    .变量循环首 (1, 3, 1, i)\n    .变量循环尾 ()\n"},
        {"zero_iteration",
         "    .变量循环首 (3, 1, 0, i)\n    .变量循环尾 ()\n"},
        {"variable_step",
         "    .变量循环首 (1, 3, st, i)\n    .变量循环尾 ()\n"},
        {"top_break",
         "    .变量循环首 (1, 3, 0, i)\n"
         "        .跳出循环 ()\n"
         "    .变量循环尾 ()\n"},
        {"top_return",
         "    .变量循环首 (1, 3, 0, i)\n"
         "        返回 (0)\n"
         "    .变量循环尾 ()\n"},
    };
    for (const Case& item : cases) {
        if (auto status = w19_step_zero_project(item.label, item.body);
            !status.ok()) {
            return status;
        }
    }
    return {};
}

// ---------- W20a：定长数组（局部块/1 基下标/取数组成员数） ----------

W20AStats g_w20a_stats;

Status w20a_compile_run(std::string_view label, std::string_view input,
                        std::string_view expected, std::string& actual_out) {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20a: cannot create temp directory");
    const std::string exe_path =
        common::path_join(directory, std::string(label) + ".exe");
    // full-only 用例直接运行生成 exe；用 --debug-build 保证运行期错误
    // 非模态（否则越界弹出的“错误”框会顶住到 30s 超时）。
    auto result = run_cli({"exe", "--debug-build", std::string(input),
                           exe_path});
    if (result.code != 0 ||
        !exe_build_ok(result.out)) {
        remove_directory_tree(directory);
        return fail("w20a " + std::string(label) + ": exe failed code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    int exit_code = -1;
    std::string stdout_bytes;
    const Status run_status =
        run_executable_capture(exe_path, exit_code, stdout_bytes);
    remove_directory_tree(directory);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail("w20a " + std::string(label) + ": exe exit code " +
                    std::to_string(exit_code));
    }
    actual_out = stdout_bytes;
    if (stdout_bytes != expected) {
        return fail("w20a " + std::string(label) + ": stdout " +
                    w18_escape(stdout_bytes) + " != " +
                    w18_escape(expected));
    }
    ++g_w20a_stats.outputs;
    return {};
}

Status w20a_bench_generate(const ast::Program& program) {
    auto selected = codegen::find_startup_method(program);
    if (!selected.ok()) return selected.status();
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    constexpr int kIterations = 100;
    codegen::MethodCodegenOptions options;
    std::vector<std::string> warnings;
    for (int i = 0; i < 5; ++i) {
        auto generated = codegen::generate_method_ex(
            program, program.methods[selected.value()], layout.value(),
            options, &warnings);
        if (!generated.ok()) return generated.status();
    }
    const auto start = BenchClock::now();
    for (int i = 0; i < kIterations; ++i) {
        auto generated = codegen::generate_method_ex(
            program, program.methods[selected.value()], layout.value(),
            options, &warnings);
        if (!generated.ok()) return generated.status();
    }
    const double elapsed = elapsed_ms(start, BenchClock::now());
    const double per_method = elapsed / kIterations;
    if (per_method > g_w20a_stats.gen_ms) {
        g_w20a_stats.gen_ms = per_method;
    }
    g_w20a_stats.gen_methods += kIterations;
    return {};
}

Status test_w20a_arrtext_a() {
    const std::string root = w16_repo_root();
    if (root.empty()) return {};
    const std::string probe = common::path_join(
        root, common::path_join(
                  "tools", common::path_join(
                               "harvest", common::path_join(
                                              "probes",
                                              "09_arrtext_a"))));
    if (!common::path_exists(probe)) return {};
    if (auto status = w20a_compile_run(
            "arrtext_a", probe, "sum=30,4\r\n", g_w20a_stats.arrtext_a);
        !status.ok()) {
        return status;
    }
    ++g_w20a_stats.arrays;
    ++g_w20a_stats.counts;
    ast::Program program;
    if (auto status = w16_load_txt_probe(probe, program); !status.ok()) {
        return status;
    }
    return w20a_bench_generate(program);
}

Status test_w20a_arrtext_b() {
    const std::string root = w16_repo_root();
    if (root.empty()) return {};
    const std::string probe = common::path_join(
        root, common::path_join(
                  "tools", common::path_join(
                               "harvest", common::path_join(
                                              "probes",
                                              "10_arrtext_b"))));
    if (!common::path_exists(probe)) return {};
    if (auto status = w20a_compile_run(
            "arrtext_b", probe, "S=12,3\r\n", g_w20a_stats.arrtext_b);
        !status.ok()) {
        return status;
    }
    ++g_w20a_stats.arrays;
    ++g_w20a_stats.counts;
    ast::Program program;
    if (auto status = w16_load_txt_probe(probe, program); !status.ok()) {
        return status;
    }
    return w20a_bench_generate(program);
}

Status w20a_build_project(const std::string& project) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w20a_synth\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W20a 合成数组用例\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main, , W20a 合成数组用例\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    .局部变量 a, 整数型, , \"5\"\n"
        "    .局部变量 b, 整数型, , \"4\"\n"
        "    .局部变量 i, 整数型\n"
        "    .局部变量 n, 整数型\n"
        "    i ＝ 2\n"
        "    a [i] ＝ 7\n"
        "    a [3] ＝ a [i] ＋ 1\n"
        // B100-R3 Q3：ECL 1.2.5.7 对 `取数组成员数(数组字面量)` 报 10051
        // （tmp/q3work/extra/count_arraylit），改用具体类型数组变量保持
        // 原语义（n=4）与 ECL 可编译性。
        "    n ＝ 取数组成员数 (b)\n"
        "    标准输出 (, 到文本 (a [3]) ＋ “,” ＋ 到文本 "
        "(取数组成员数 (a)) ＋ “,” ＋ 到文本 (n) ＋ 字符 (10))\n"
        "    返回 (0)\n";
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

Status test_w20a_synth() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20a: cannot create temp directory");
    const std::string project = common::path_join(directory, "synth");
    Status status = w20a_build_project(project);
    if (status.ok()) {
        status = w20a_compile_run("synth", project, "8,5,4\r\n",
                                  g_w20a_stats.synth);
    }
    if (status.ok()) {
        ++g_w20a_stats.arrays;
        g_w20a_stats.counts += 2;
        ast::Program program;
        status = w16_load_txt_probe(project, program);
        if (status.ok()) status = w20a_bench_generate(program);
    }
    remove_directory_tree(directory);
    return status;
}

// W20a 多维数组缺陷修复：链式下标 a[i][j]（定长/动态/成员）按行主序寻址，
// 加入成员后块头变为 1D，单下标平铺合法（a[7]=7）；地址不再依赖编译期
// 固定元素偏移。
Status test_w20a_multi_dim() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20a_multi_dim: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "multi_dim");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w20a_multi_dim\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W20a 多维数组\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".数据类型 点\n"
        ".成员 m, 整数型, , \"2,3\"\n"
        "\n"
        ".程序集 main, , W20a 多维数组\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    .局部变量 a, 整数型, , \"2,3\"\n"
        "    .局部变量 b, 整数型, , \"2,2,3\"\n"
        "    .局部变量 d, 整数型, , \"0\"\n"
        "    .局部变量 s, 点\n"
        "    .局部变量 i, 整数型\n"
        "    .局部变量 j, 整数型\n"
        "    标准输出 (, \"cnt=\" ＋ 到文本 (取数组成员数 (a)) ＋ “,” "
        "＋ 到文本 (取数组下标 (a, 1)) ＋ “,” ＋ 到文本 "
        "(取数组下标 (a, 2)) ＋ 字符 (10))\n"
        "    .计次循环首 (2, i)\n"
        "        .计次循环首 (3, j)\n"
        "            a [i] [j] ＝ i × 10 ＋ j\n"
        "        .计次循环尾 ()\n"
        "    .计次循环尾 ()\n"
        "    标准输出 (, \"mat=\" ＋ 到文本 (a [1] [1]) ＋ “,” ＋ "
        "到文本 (a [1] [2]) ＋ “,” ＋ 到文本 (a [1] [3]) ＋ “,” ＋ "
        "到文本 (a [2] [1]) ＋ “,” ＋ 到文本 (a [2] [2]) ＋ “,” ＋ "
        "到文本 (a [2] [3]) ＋ 字符 (10))\n"
        "    .变量循环首 (1, 12, 1, i)\n"
        "        b [i] ＝ i\n"
        "    .变量循环尾 ()\n"
        "    b [2] [1] [3] ＝ 9\n"
        "    标准输出 (, \"b=\" ＋ 到文本 (b [2] [1] [3]) ＋ “,” ＋ "
        "到文本 (b [1] [1] [3]) ＋ 字符 (10))\n"
        "    重定义数组 (d, 假, 2, 3)\n"
        "    d [1] [2] ＝ 12\n"
        "    d [2] [1] ＝ 21\n"
        "    标准输出 (, \"dyn=\" ＋ 到文本 (d [1] [2]) ＋ “,” ＋ "
        "到文本 (d [2] [1]) ＋ 字符 (10))\n"
        "    s.m [1] [2] ＝ 12\n"
        "    s.m [2] [1] ＝ 21\n"
        "    标准输出 (, \"mem=\" ＋ 到文本 (s.m [1] [2]) ＋ “,” ＋ "
        "到文本 (s.m [2] [1]) ＋ 字符 (10))\n"
        "    加入成员 (a, 7)\n"
        "    加入成员 (d, 7)\n"
        "    加入成员 (s.m, 7)\n"
        "    标准输出 (, \"app=\" ＋ 到文本 (取数组成员数 (a)) ＋ “,” "
        "＋ 到文本 (取数组下标 (a, 1)) ＋ “,” ＋ 到文本 "
        "(取数组下标 (a, 2)) ＋ “,” ＋ 到文本 (a [7]) ＋ 字符 (10))\n"
        "    标准输出 (, \"dapp=\" ＋ 到文本 (取数组成员数 (d)) ＋ “,” "
        "＋ 到文本 (d [7]) ＋ “,” ＋ 到文本 (取数组成员数 (s.m)) ＋ "
        "“,” ＋ 到文本 (s.m [7]) ＋ 字符 (10))\n"
        "    返回 (0)\n";
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "main.static.e.txt"),
            code);
    }
    if (status.ok()) {
        std::string output;
        status = w20a_compile_run(
            "multi_dim", project,
            "cnt=6,2,3\r\n"
            "mat=11,12,13,21,22,23\r\n"
            "b=9,3\r\n"
            "dyn=12,21\r\n"
            "mem=12,21\r\n"
            "app=7,7,0,7\r\n"
            "dapp=7,7,7,7\r\n",
            output);
    }
    if (status.ok()) {
        ++g_w20a_stats.arrays;
        ++g_w20a_stats.counts;
        ast::Program program;
        status = w16_load_txt_probe(project, program);
        if (status.ok()) status = w20a_bench_generate(program);
    }
    remove_directory_tree(directory);
    return status;
}

// 2026-12-05：多维数组的平坦下标（depth==1）按总元素数检查。
// `b` 为 2×2×3：b[12] 合法；b[13] 越界；真正一维 a[9]（维长 3）越界。
// 运行期错误用例统一 `--debug-build`（非模态，rc=-1），避免 release 弹框。
Status test_array_flat_multidim_run() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("flat_bounds: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };
    const auto write_project = [&](std::string_view name,
                                   std::string_view code) -> Status {
        const std::string project =
            common::path_join(directory, std::string(name));
        const std::string config =
            "{\n"
            "    \"程序类型\": 1,\n"
            "    \"名称\": \"" + std::string(name) + "\",\n"
            "    \"支持库\": [\"krnln\"]\n"
            "}\n";
        Status status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        if (status.ok()) {
            status = w19_write_file(
                common::path_join(common::path_join(project, "代码"),
                                  "main.static.e.txt"),
                std::string(code));
        }
        return status;
    };
    const auto run_case = [&](std::string_view name, std::string_view code,
                              int expected_rc,
                              std::string_view expected_out) -> Status {
        const std::string project =
            common::path_join(directory, std::string(name));
        if (auto status = write_project(name, code); !status.ok()) {
            return status;
        }
        const std::string exe_path =
            common::path_join(directory, std::string(name) + ".exe");
        const CliResult built = run_cli(
            {"exe", "--debug-build", project, exe_path});
        if (built.code != 0 || !common::path_exists(exe_path)) {
            return fail(std::string(name) + ": exe rc=" +
                        std::to_string(built.code) + " err=" + built.err);
        }
        int exit_code = -1;
        std::string output;
        if (auto status =
                run_executable_capture(exe_path, exit_code, output);
            !status.ok()) {
            return status;
        }
        if (exit_code != expected_rc) {
            return fail(std::string(name) + ": exit=" +
                        std::to_string(exit_code) + " out=" +
                        w18_escape(output));
        }
        if (!expected_out.empty() &&
            output.find(expected_out) == std::string::npos) {
            return fail(std::string(name) + ": out=" +
                        w18_escape(output));
        }
        return {};
    };

    // 平坦 b[12]（总元素数 2*2*3=12）合法。
    {
        const std::string code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 b, 整数型, , \"2,2,3\"\n"
            "    b [12] ＝ 12\n"
            "    标准输出 (, 到文本 (b [12]) ＋ 字符 (10))\n"
            "    返回 (0)\n";
        if (auto status = run_case("flat12", code, 0, "12"); !status.ok()) {
            cleanup();
            return status;
        }
    }
    // b[13] 越界：debug 非模态（krnln 642 → 197），退出 -1。
    {
        const std::string code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 b, 整数型, , \"2,2,3\"\n"
            "    b [13] ＝ 13\n"
            "    返回 (0)\n";
        if (auto status = run_case("flat13", code, -1, ""); !status.ok()) {
            cleanup();
            return status;
        }
    }
    // 真正一维 a[9]（维长 3）仍必须报错。
    {
        const std::string code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 a, 整数型, , \"3\"\n"
            "    a [9] ＝ 9\n"
            "    返回 (0)\n";
        if (auto status = run_case("flat1d", code, -1, ""); !status.ok()) {
            cleanup();
            return status;
        }
    }
    cleanup();
    return {};
}

// ---------- W20b1：动态数组（堆块/重定义/加入/清除/下标/复制） ----------

W20B1Stats g_w20b1_stats;

Status w20b1_compile_run(std::string_view label, std::string_view input,
                         std::string_view expected, std::string& actual_out) {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20b1: cannot create temp directory");
    const std::string exe_path =
        common::path_join(directory, std::string(label) + ".exe");
    auto result = run_cli({"exe", std::string(input), exe_path});
    if (result.code != 0 ||
        !exe_build_ok(result.out)) {
        remove_directory_tree(directory);
        return fail("w20b1 " + std::string(label) + ": exe failed code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    int exit_code = -1;
    std::string stdout_bytes;
    const Status run_status =
        run_executable_capture(exe_path, exit_code, stdout_bytes);
    remove_directory_tree(directory);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail("w20b1 " + std::string(label) + ": exe exit code " +
                    std::to_string(exit_code));
    }
    actual_out = stdout_bytes;
    if (stdout_bytes != expected) {
        return fail("w20b1 " + std::string(label) + ": stdout " +
                    w18_escape(stdout_bytes) + " != " +
                    w18_escape(expected));
    }
    ++g_w20b1_stats.outputs;
    return {};
}

Status w20b1_bench_generate(const ast::Program& program) {
    auto selected = codegen::find_startup_method(program);
    if (!selected.ok()) return selected.status();
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::MethodCodegenOptions options;
    std::vector<std::string> warnings;
    auto probe = codegen::generate_method_ex(
        program, program.methods[selected.value()], layout.value(), options,
        &warnings);
    if (!probe.ok()) return probe.status();
    g_w20b1_stats.heap_allocs += probe.value().array_heap_allocs;
    g_w20b1_stats.heap_frees += probe.value().array_heap_frees;

    constexpr int kIterations = 100;
    for (int i = 0; i < 5; ++i) {
        auto generated = codegen::generate_method_ex(
            program, program.methods[selected.value()], layout.value(),
            options, &warnings);
        if (!generated.ok()) return generated.status();
    }
    const auto start = BenchClock::now();
    for (int i = 0; i < kIterations; ++i) {
        auto generated = codegen::generate_method_ex(
            program, program.methods[selected.value()], layout.value(),
            options, &warnings);
        if (!generated.ok()) return generated.status();
    }
    const double elapsed = elapsed_ms(start, BenchClock::now());
    const double per_method = elapsed / kIterations;
    if (per_method > g_w20b1_stats.gen_ms) {
        g_w20b1_stats.gen_ms = per_method;
    }
    g_w20b1_stats.gen_methods += kIterations;
    return {};
}

Status w20b1_build_project(const std::string& project,
                           const std::string& title,
                           const std::string& code) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w20b1_synth\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W20b1 动态数组用例\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    if (auto status =
            w19_write_file(common::path_join(project, "配置.config.json"),
                           config);
        !status.ok()) {
        return status;
    }
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main, , " + title + "\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n" +
        code + "    返回 (0)\n";
    return w19_write_file(
        common::path_join(common::path_join(project, "代码"),
                          "main.static.e.txt"),
        body);
}

Status test_w20b1_redef_append() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20b1: cannot create temp directory");
    const std::string project = common::path_join(directory, "a");
    Status status = w20b1_build_project(
        project, "W20b1 重定义+加入成员",
        "    .局部变量 a, 整数型, , \"0\"\n"
        "    重定义数组 (a, 假, 3)\n"
        "    a [1] ＝ 1\n"
        "    a [2] ＝ 2\n"
        "    a [3] ＝ 3\n"
        "    加入成员 (a, 4)\n"
        "    标准输出 (, 到文本 (取数组成员数 (a)) ＋ “,” ＋ "
        "到文本 (a [1] ＋ a [2] ＋ a [3] ＋ a [4]) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20b1_compile_run("redef_append", project, "4,10\r\n",
                                   g_w20b1_stats.redef);
    }
    if (status.ok()) {
        ast::Program program;
        status = w16_load_txt_probe(project, program);
        if (status.ok()) status = w20b1_bench_generate(program);
    }
    remove_directory_tree(directory);
    return status;
}

Status test_w20b1_clear_empty() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20b1: cannot create temp directory");
    const std::string project = common::path_join(directory, "b");
    Status status = w20b1_build_project(
        project, "W20b1 清除数组与空数组语义",
        "    .局部变量 a, 整数型, , \"0\"\n"
        "    标准输出 (, “empty=” ＋ 到文本 (取数组成员数 (a)) ＋ "
        "字符 (10))\n"
        "    重定义数组 (a, 假, 2)\n"
        "    a [1] ＝ 5\n"
        "    清除数组 (a)\n"
        "    标准输出 (, “cleared=” ＋ 到文本 (取数组成员数 (a)) ＋ "
        "“,ub=” ＋ 到文本 (取数组下标 (a, 1)) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20b1_compile_run("clear_empty", project,
                                   "empty=0\r\ncleared=0,ub=0\r\n",
                                   g_w20b1_stats.clear);
    }
    if (status.ok()) {
        ast::Program program;
        status = w16_load_txt_probe(project, program);
        if (status.ok()) status = w20b1_bench_generate(program);
    }
    remove_directory_tree(directory);
    return status;
}

Status test_w20b1_ubound_copy() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20b1: cannot create temp directory");
    const std::string project = common::path_join(directory, "c");
    // 用累加校验值覆盖三类语义，避免基准方法被大量文本连接淹没：
    //   UBound(a,1)*100 + UBound(a) = 303
    //   + count(b)*10 + b1+b2+b3   = 339
    //   + a1 + a2*2 + a3*3 + a4*4  = 369
    Status status = w20b1_build_project(
        project, "W20b1 取数组下标+复制数组+保留扩容",
        "    .局部变量 a, 整数型, , \"0\"\n"
        "    .局部变量 b, 整数型, , \"0\"\n"
        "    .局部变量 s, 整数型\n"
        "    重定义数组 (a, 假, 3)\n"
        "    a [1] ＝ 1\n"
        "    a [2] ＝ 2\n"
        "    a [3] ＝ 3\n"
        "    s ＝ 取数组下标 (a, 1) × 100 ＋ 取数组下标 (a)\n"
        "    复制数组 (b, a)\n"
        "    s ＝ s ＋ 取数组成员数 (b) × 10 ＋ b [1] ＋ b [2] ＋ b [3]\n"
        "    重定义数组 (a, 真, 4)\n"
        "    a [4] ＝ 4\n"
        "    s ＝ s ＋ a [1] ＋ a [2] × 2 ＋ a [3] × 3 ＋ a [4] × 4\n"
        "    标准输出 (, 到文本 (s) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20b1_compile_run("ubound_copy", project, "369\r\n",
                                   g_w20b1_stats.copy);
    }
    if (status.ok()) {
        ast::Program program;
        status = w16_load_txt_probe(project, program);
        if (status.ok()) status = w20b1_bench_generate(program);
    }
    remove_directory_tree(directory);
    return status;
}

// W20b1 性能修复回归：owned 堆块 append 走 _krnl_MRealloc。
// 2000 次追加后校验成员数与元素和（1+...+2000 = 2001000）。
Status test_w20b1_append_realloc() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20b1: cannot create temp directory");
    const std::string project = common::path_join(directory, "r");
    Status status = w20b1_build_project(
        project, "W20b1 加入成员 MRealloc 扩容",
        "    .局部变量 a, 整数型, , \"0\"\n"
        "    .局部变量 i, 整数型\n"
        "    .局部变量 s, 整数型\n"
        "    .计次循环首 (2000, i)\n"
        "        加入成员 (a, i)\n"
        "    .计次循环尾 ()\n"
        "    s ＝ 0\n"
        "    .计次循环首 (取数组成员数 (a), i)\n"
        "        s ＝ s ＋ a [i]\n"
        "    .计次循环尾 ()\n"
        "    标准输出 (, 到文本 (取数组成员数 (a)) ＋ “,” ＋ "
        "到文本 (s) ＋ 字符 (10))\n");
    if (status.ok()) {
        std::string actual;
        status = w20b1_compile_run("append_realloc", project,
                                   "2000,2001000\r\n", actual);
    }
    if (status.ok()) {
        ast::Program program;
        status = w16_load_txt_probe(project, program);
        if (status.ok()) status = w20b1_bench_generate(program);
    }
    remove_directory_tree(directory);
    return status;
}

// W20b1 P0：文本数组元素所有权（对齐 ECL §3.2–§3.6）。
//   - 加入成员 新元素永远深拷贝：借用源 s 改值后元素仍是旧值；
//   - 3000 次追加（Owned 临时）+ 元素覆盖 + 清除数组：覆盖/清除按元素
//     MFree，清除后槽重置为 econst 空数组头（取数组成员数 = 0、exit 0）。
Status test_w20b1_array_element_owner() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20b1: cannot create temp directory");
    const std::string project = common::path_join(directory, "own");
    Status status = w20b1_build_project(
        project, "W20b1 文本数组元素所有权",
        "    .局部变量 a, 文本型, , \"0\"\n"
        "    .局部变量 s, 文本型\n"
        "    .局部变量 i, 整数型\n"
        "    s ＝ “AAA”\n"
        "    加入成员 (a, s)\n"
        "    s ＝ “BBB”\n"
        "    标准输出 (, a [1] ＋ “,” ＋ s ＋ 字符 (10))\n"
        "    .计次循环首 (3000, i)\n"
        "        加入成员 (a, 到文本 (i))\n"
        "    .计次循环尾 ()\n"
        "    a [1] ＝ “CCC”\n"
        "    标准输出 (, 到文本 (取数组成员数 (a)) ＋ “,” ＋ a [1] ＋ "
        "“,” ＋ a [3001] ＋ 字符 (10))\n"
        "    清除数组 (a)\n"
        "    标准输出 (, 到文本 (取数组成员数 (a)) ＋ 字符 (10))\n");
    if (status.ok()) {
        std::string actual;
        status = w20b1_compile_run("element_owner", project,
                                   "AAA,BBB\r\n3001,CCC,3000\r\n0\r\n",
                                   actual);
    }
    remove_directory_tree(directory);
    return status;
}

// B104：`清除数组` 作用于结构成员数组后必须留下有效空块（[1][0]），不能是
// NULL。ECL `清除数组` 定义为“重新定义该变量为单维 0 成员数组”；结构深拷贝
// （加入成员）按源头克隆，槽 0 会把 NULL 带进每个元素，ECL 编译的 EPK 的
// 数组 helper 直接解引用 → 真实样本 system_event.epk code+0x2ff488 AV。
// 修复前 ub2 走空数组运行期错误；修复后两者均为 0。
Status test_w20b1_member_clear_empty_block() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20b1: cannot create temp directory");
    const std::string project = common::path_join(directory, "mclear");
    Status status = w20d_build_project(
        project, "W20b1 成员数组清除后空块",
        ".数据类型 包, , 测试\n"
        ".成员 b, 整数型, , \"1\"\n",
        "    .局部变量 p, 包\n"
        "    .局部变量 x, 包\n"
        "    .局部变量 g, 包, , \"0\"\n"
        "    清除数组 (p.b)\n"
        "    清除数组 (x.b)\n"
        "    加入成员 (g, x)\n"
        "    标准输出 (, “ub1=” ＋ 到文本 (取数组下标 (p.b, 1)) ＋ "
        "“,ub2=” ＋ 到文本 (取数组下标 (g [1].b, 1)) ＋ 字符 (10))\n");
    if (status.ok()) {
        std::string actual;
        status = w20b1_compile_run("member_clear_empty", project,
                                   "ub1=0,ub2=0\r\n", actual);
    }
    remove_directory_tree(directory);
    return status;
}

// W20b1 P0 堆损坏最小复现（ownership-remaining-plan p4d1）：成员文本数组
// 加入成员(借用局部文本) + 清除数组。修复前 append 存借用指针、成员数组
// 清除逐元素 MFree，与局部 s 的尾声释放 double-free → exit 0xC0000374。
Status test_w20b1_array_element_owner_member() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20b1: cannot create temp directory");
    const std::string project = common::path_join(directory, "ownm");
    Status status = w20d_build_project(
        project, "W20b1 成员文本数组元素所有权",
        ".数据类型 包, , 测试\n"
        ".成员 t, 文本型, , \"1\"\n",
        "    .局部变量 p, 包\n"
        "    .局部变量 s, 文本型\n"
        "    s ＝ 取重复文本 (3000, “A”)\n"
        "    加入成员 (p.t, s)\n"
        "    清除数组 (p.t)\n"
        "    标准输出 (, 到文本 (取文本长度 (s)) ＋ 字符 (10))\n");
    if (status.ok()) {
        std::string actual;
        status = w20b1_compile_run("element_owner_member", project,
                                   "3000\r\n", actual);
    }
    remove_directory_tree(directory);
    return status;
}

// B2：`清除数组`/重定义/方法尾声对 owned=0 的定长文本数组逐元素释放。
// ECL OBJ 证据（docs/reference/ownership-byteset-remaining.md §1）：
// `清除数组` 先逐元素 _krnl_MFree，再释放块；定长局部数组在方法尾声同样
// 逐元素释放。ecxx 的定长块在栈帧内，只释放元素、块保持栈块不 MFree。
// 期望输出与 ECL 1.2.5.7 同源静态编译逐字节一致：
//   cnt=0 / ref=2,x,y / pcnt=0 / rcnt=3,r1=<空> /
//   dcnt=3,d1=<空> / dclear=0 / loop=2
// （h 是定长局部调用方、d 是动态堆块调用方；重定义后旧元素均释放。）
// 2000 次清除+重定义循环同时验证无重复释放/堆损坏。
Status test_w20b1_fixed_text_array_release() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20b1: cannot create temp directory");
    const std::string project = common::path_join(directory, "fixedrel");
    Status status = w20d_build_project(
        project, "B2 定长文本数组元素释放",
        ".子程序 清定长, , , 清除定长文本数组\n"
        "    .局部变量 f, 文本型, , \"3\"\n"
        "    f [1] ＝ “a”\n"
        "    f [2] ＝ “b”\n"
        "    f [3] ＝ “c”\n"
        "    清除数组 (f)\n"
        "    标准输出 (, “cnt=” ＋ 到文本 (取数组成员数 (f)) ＋ 字符 (10))\n"
        "    重定义数组 (f, 假, 2)\n"
        "    f [1] ＝ “x”\n"
        "    f [2] ＝ “y”\n"
        "    标准输出 (, “ref=” ＋ 到文本 (取数组成员数 (f)) ＋ “,” ＋ "
        "f [1] ＋ “,” ＋ f [2] ＋ 字符 (10))\n"
        "\n"
        ".子程序 清参数, , , 清除数组参数\n"
        ".参数 a, 文本型, 数组\n"
        "    清除数组 (a)\n"
        "\n"
        ".子程序 重定义参数, , , 重定义数组参数\n"
        ".参数 a, 文本型, 数组\n"
        "    重定义数组 (a, 假, 3)\n",
        "    .局部变量 g, 文本型, , \"2\"\n"
        "    .局部变量 h, 文本型, , \"2\"\n"
        "    .局部变量 d, 文本型, , \"0\"\n"
        "    .局部变量 k, 文本型, , \"2\"\n"
        "    .局部变量 i, 整数型\n"
        "    清定长 ()\n"
        "    g [1] ＝ “g1”\n"
        "    g [2] ＝ “g2”\n"
        "    清参数 (g)\n"
        "    标准输出 (, “pcnt=” ＋ 到文本 (取数组成员数 (g)) ＋ 字符 (10))\n"
        "    h [1] ＝ “h1”\n"
        "    h [2] ＝ “h2”\n"
        "    重定义参数 (h)\n"
        "    标准输出 (, “rcnt=” ＋ 到文本 (取数组成员数 (h)) ＋ "
        "“,r1=” ＋ h [1] ＋ 字符 (10))\n"
        "    重定义数组 (d, 假, 2)\n"
        "    d [1] ＝ “d1”\n"
        "    d [2] ＝ “d2”\n"
        "    重定义参数 (d)\n"
        "    标准输出 (, “dcnt=” ＋ 到文本 (取数组成员数 (d)) ＋ "
        "“,d1=” ＋ d [1] ＋ 字符 (10))\n"
        "    清除数组 (d)\n"
        "    标准输出 (, “dclear=” ＋ 到文本 (取数组成员数 (d)) ＋ 字符 (10))\n"
        "    .计次循环首 (2000, i)\n"
        "        k [1] ＝ “a” ＋ 到文本 (i)\n"
        "        k [2] ＝ “b”\n"
        "        清除数组 (k)\n"
        "        重定义数组 (k, 假, 2)\n"
        "    .计次循环尾 ()\n"
        "    标准输出 (, “loop=” ＋ 到文本 (取数组成员数 (k)) ＋ 字符 (10))\n");
    if (status.ok()) {
        std::string actual;
        status = w20d_compile_run("fixed_text_release", project,
                                   "cnt=0\r\nref=2,x,y\r\npcnt=0\r\n"
                                   "rcnt=3,r1=\r\ndcnt=3,d1=\r\n"
                                   "dclear=0\r\nloop=2\r\n",
                                   actual);
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- W20c1：自定义类型/结构（紧凑布局、成员、值语义、嵌套） ----------

W20C1Stats g_w20c1_stats;

Status w20c1_compile_run(std::string_view label, std::string_view input,
                         std::string_view expected, std::string& actual_out) {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c1: cannot create temp directory");
    const std::string exe_path =
        common::path_join(directory, std::string(label) + ".exe");
    auto result = run_cli({"exe", std::string(input), exe_path});
    if (result.code != 0 ||
        !exe_build_ok(result.out)) {
        remove_directory_tree(directory);
        return fail("w20c1 " + std::string(label) + ": exe failed code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    int exit_code = -1;
    std::string stdout_bytes;
    const Status run_status =
        run_executable_capture(exe_path, exit_code, stdout_bytes);
    remove_directory_tree(directory);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail("w20c1 " + std::string(label) + ": exe exit code " +
                    std::to_string(exit_code));
    }
    actual_out = stdout_bytes;
    if (stdout_bytes != expected) {
        return fail("w20c1 " + std::string(label) + ": stdout " +
                    w18_escape(stdout_bytes) + " != " +
                    w18_escape(expected));
    }
    ++g_w20c1_stats.outputs;
    return {};
}

Status w20c1_build_project(const std::string& project,
                           const std::string& title,
                           const std::string& declarations,
                           const std::string& code) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w20c1_synth\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W20c1 结构体用例\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    if (auto status =
            w19_write_file(common::path_join(project, "配置.config.json"),
                           config);
        !status.ok()) {
        return status;
    }
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main, , " + title + "\n"
        "\n" + declarations +
        "\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n" +
        code + "    返回 (0)\n";
    return w19_write_file(
        common::path_join(common::path_join(project, "代码"),
                          "main.static.e.txt"),
        body);
}

Status w20c1_bench_generate(const ast::Program& program) {
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    g_w20c1_stats.layouts += layout.value().structs.size();

    std::size_t members = 0;
    for (const ast::Expr& expr : program.arena.exprs) {
        if (expr.kind == ast::ExprKind::Member) ++members;
    }
    g_w20c1_stats.members += members;

    auto selected = codegen::find_startup_method(program);
    if (!selected.ok()) return selected.status();
    codegen::MethodCodegenOptions options;
    std::vector<std::string> warnings;
    auto probe = codegen::generate_method_ex(
        program, program.methods[selected.value()], layout.value(), options,
        &warnings);
    if (!probe.ok()) return probe.status();
    g_w20c1_stats.copies += probe.value().struct_copies;

    constexpr int kIterations = 100;
    for (int i = 0; i < 5; ++i) {
        auto generated = codegen::generate_method_ex(
            program, program.methods[selected.value()], layout.value(),
            options, &warnings);
        if (!generated.ok()) return generated.status();
    }
    const auto start = BenchClock::now();
    for (int i = 0; i < kIterations; ++i) {
        auto generated = codegen::generate_method_ex(
            program, program.methods[selected.value()], layout.value(),
            options, &warnings);
        if (!generated.ok()) return generated.status();
    }
    const double elapsed = elapsed_ms(start, BenchClock::now());
    const double per_method = elapsed / kIterations;
    if (per_method > g_w20c1_stats.gen_ms) g_w20c1_stats.gen_ms = per_method;
    g_w20c1_stats.gen_methods += kIterations;
    return {};
}

Status test_w20c1_point() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c1: cannot create temp directory");
    const std::string project = common::path_join(directory, "a");
    Status status = w20c1_build_project(
        project, "W20c1 点布局",
        ".数据类型 点, , 测试结构\n"
        ".成员 x, 整数型\n"
        ".成员 y, 整数型\n",
        "    .局部变量 p, 点\n"
        "    p.x ＝ 3\n"
        "    p.y ＝ 4\n"
        "    标准输出 (, 到文本 (p.x) ＋ “,” ＋ 到文本 (p.y) ＋ "
        "字符 (10))\n");
    if (status.ok()) {
        status = w20c1_compile_run("point", project, "3,4\r\n",
                                   g_w20c1_stats.point);
    }
    if (status.ok()) {
        ast::Program program;
        status = w16_load_txt_probe(project, program);
        if (status.ok()) status = w20c1_bench_generate(program);
    }
    remove_directory_tree(directory);
    return status;
}

Status test_w20c1_value_copy() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c1: cannot create temp directory");
    const std::string project = common::path_join(directory, "b");
    Status status = w20c1_build_project(
        project, "W20c1 结构赋值值语义",
        ".数据类型 点, , 测试结构\n"
        ".成员 x, 整数型\n"
        ".成员 y, 整数型\n",
        "    .局部变量 p, 点\n"
        "    .局部变量 q, 点\n"
        "    p.x ＝ 3\n"
        "    p.y ＝ 4\n"
        "    q ＝ p\n"
        "    q.x ＝ 9\n"
        "    标准输出 (, 到文本 (p.x) ＋ “,” ＋ 到文本 (q.x) ＋ "
        "字符 (10))\n");
    if (status.ok()) {
        status = w20c1_compile_run("value", project, "3,9\r\n",
                                   g_w20c1_stats.value);
    }
    if (status.ok()) {
        ast::Program program;
        status = w16_load_txt_probe(project, program);
        if (status.ok()) status = w20c1_bench_generate(program);
    }
    remove_directory_tree(directory);
    return status;
}

Status test_w20c1_nested() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c1: cannot create temp directory");
    const std::string project = common::path_join(directory, "c");
    Status status = w20c1_build_project(
        project, "W20c1 嵌套结构",
        ".数据类型 点, , 测试结构\n"
        ".成员 x, 整数型\n"
        ".成员 y, 整数型\n"
        ".数据类型 矩形, , 嵌套结构\n"
        ".成员 左上, 点\n"
        ".成员 宽, 整数型\n"
        ".成员 高, 整数型\n",
        "    .局部变量 r, 矩形\n"
        "    r.左上.x ＝ 7\n"
        "    r.左上.y ＝ 8\n"
        "    r.宽 ＝ 5\n"
        "    r.高 ＝ 6\n"
        "    标准输出 (, 到文本 (r.左上.x) ＋ “,” ＋ 到文本 (r.左上.y) ＋ "
        "“,” ＋ 到文本 (r.宽) ＋ “,” ＋ 到文本 (r.高) ＋ “,” ＋ "
        "到文本 (r.左上.x ＋ r.宽) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c1_compile_run("nested", project, "7,8,5,6,12\r\n",
                                   g_w20c1_stats.nested);
    }
    if (status.ok()) {
        ast::Program program;
        status = w16_load_txt_probe(project, program);
        if (status.ok()) status = w20c1_bench_generate(program);
    }
    remove_directory_tree(directory);
    return status;
}

// W20c1b：结构（自定义类型）返回值 ABI。ECL 实测：被调方 MMalloc 新块、
// 深拷贝返回值后释放自己的局部，块指针在 EAX 返回，所有权转移给调用方；
// 调用方销毁目标旧字段后安装。`p = f()` 与 `f()` 作为结构实参均覆盖。
Status test_w20c1_struct_return() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c1: cannot create temp directory");
    const std::string project = common::path_join(directory, "sret");
    Status status = w20c1_build_project(
        project, "W20c1 结构返回值",
        ".数据类型 点, , 结构\n"
        ".成员 x, 整数型\n"
        ".成员 s, 文本型\n"
        ".成员 y, 整数型\n"
        "\n"
        ".子程序 造点, 点\n"
        ".局部变量 p, 点\n"
        "    p.x ＝ 11\n"
        "    p.s ＝ “abc”\n"
        "    p.y ＝ 33\n"
        "    返回 (p)\n"
        "\n"
        ".子程序 转发点, 点\n"
        "    返回 (造点 ())\n",
        "    .局部变量 p, 点\n"
        "    p ＝ 造点 ()\n"
        "    标准输出 (, 到文本 (p.x) ＋ “,” ＋ p.s ＋ “,” ＋ "
        "到文本 (p.y) ＋ 字符 (10))\n"
        "    p ＝ 转发点 ()\n"
        "    标准输出 (, 到文本 (p.x) ＋ “,” ＋ p.s ＋ “,” ＋ "
        "到文本 (p.y) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c1_compile_run("struct_return", project,
                                   "11,abc,33\r\n11,abc,33\r\n",
                                   g_w20c1_stats.nested);
    }
    remove_directory_tree(directory);
    return status;
}

// W20c1b：结构参数（ECL ABI：实参 = 调用方 4B 槽地址，槽内是块指针；
// 按引用语义，被调方修改会写回调用方）与结构返回作为结构实参
//（call-result 临时块在调用后由调用方销毁并释放）。
Status test_w20c1_struct_return_param() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c1: cannot create temp directory");
    const std::string project = common::path_join(directory, "sret_param");
    Status status = w20c1_build_project(
        project, "W20c1 结构参数与返回值",
        ".数据类型 点, , 结构\n"
        ".成员 x, 整数型\n"
        ".成员 s, 文本型\n"
        ".成员 y, 整数型\n"
        "\n"
        ".子程序 改点\n"
        ".参数 a, 点\n"
        "    a.x ＝ a.x ＋ 1000\n"
        "\n"
        ".子程序 取回点, 点\n"
        ".参数 a, 点\n"
        "    返回 (a)\n"
        "\n"
        ".子程序 合计点, 整数型\n"
        ".参数 a, 点\n"
        "    返回 (a.x ＋ a.y)\n",
        "    .局部变量 p, 点\n"
        "    .局部变量 q, 点\n"
        "    q.x ＝ 7\n"
        "    q.s ＝ “qq”\n"
        "    q.y ＝ 8\n"
        "    改点 (q)\n"
        "    标准输出 (, 到文本 (q.x) ＋ 字符 (10))\n"
        "    p ＝ 取回点 (q)\n"
        "    标准输出 (, 到文本 (p.x) ＋ “,” ＋ p.s ＋ “,” ＋ "
        "到文本 (p.y) ＋ 字符 (10))\n"
        "    标准输出 (, 到文本 (合计点 (取回点 (q))) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c1_compile_run("struct_return_param", project,
                                   "1007\r\n1007,qq,8\r\n1015\r\n",
                                   g_w20c1_stats.nested);
    }
    remove_directory_tree(directory);
    return status;
}

// W20c：结构文本/字节集字段的值语义（含嵌套内联结构）。
// 整体赋值按 ECL clone-new → free-old → install 深拷贝；改源不影响目标；
// 局部结构退出时释放全部拥有型字段。ECL 实测输出：旧|3\r\n新|1\r\n。
Status test_w20c1_struct_field_owner() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c1: cannot create temp directory");
    const std::string project = common::path_join(directory, "owner");
    Status status = w20c1_build_project(
        project, "W20c1 结构字段所有权",
        ".数据类型 内, , 嵌套\n"
        ".成员 名, 文本型\n"
        ".数据类型 包, , 测试\n"
        ".成员 子, 内\n"
        ".成员 数据, 字节集\n",
        "    .局部变量 a, 包\n"
        "    .局部变量 b, 包\n"
        "    a.子.名 ＝ “旧”\n"
        "    a.数据 ＝ {1, 2, 3}\n"
        "    b ＝ a\n"
        "    a.子.名 ＝ “新”\n"
        "    a.数据 ＝ {9}\n"
        "    标准输出 (, b.子.名 ＋ “|” ＋ 到文本 (取字节集长度 (b.数据)) ＋ 字符 (10))\n"
        "    标准输出 (, a.子.名 ＋ “|” ＋ 到文本 (取字节集长度 (a.数据)) ＋ 字符 (10))\n");
    if (status.ok()) {
        std::string output;
        status = w20c1_compile_run("field_owner", project,
                                   "\xBE\xC9|3\r\n\xD0\xC2|1\r\n", output);
    }
    remove_directory_tree(directory);
    return status;
}

// W20c1 小数型（float32）：4B 存储、算术提升 double、参数/返回 ABI、
// 局部/全局/成员数组、库调用 ALL dt 与 FLOAT 返回、float↔int/double。
// 同一工程交 ECL 静态编译后 stdout 与 ecxx 逐字节相同（2026-11-08 实测）。
Status test_w20c1_float32_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20c1 float: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "float32");
    Status status = w20c1_build_project(
        project, "W20c1 小数型",
        ".程序集变量 g, 小数型\n"
        ".程序集变量 ga, 小数型, , \"3\"\n"
        "\n"
        ".数据类型 点, , 测试结构\n"
        ".成员 x, 小数型\n"
        ".成员 y, 整数型\n"
        ".成员 arr, 小数型, , \"3\"\n"
        "\n"
        ".子程序 三倍, 小数型, , 小数参数/返回\n"
        ".参数 a, 小数型\n"
        ".局部变量 t, 小数型\n"
        "t ＝ a × 3\n"
        "返回 (t)\n"
        "\n"
        ".子程序 数组首, 小数型, , 小数数组参数\n"
        ".参数 数组参数, 小数型, 数组\n"
        "返回 (数组参数 [1])\n",
        "    .局部变量 f, 小数型\n"
        "    .局部变量 d, 双精度小数型\n"
        "    .局部变量 i, 整数型\n"
        "    .局部变量 p, 点\n"
        "    .局部变量 fa, 小数型, , \"0\"\n"
        "    .局部变量 fb, 小数型, , \"3\"\n"
        "    f ＝ 1.5\n"
        "    g ＝ 1.1\n"
        "    p.x ＝ 3.25\n"
        "    p.arr [1] ＝ 1.1\n"
        "    fb [1] ＝ 4.5\n"
        "    ga [2] ＝ 1.1\n"
        "    标准输出 (, 到文本 (f) ＋ “|” ＋ 到文本 (g) ＋ “|” ＋ "
        "到文本 (p.x) ＋ “|” ＋ 到文本 (p.arr [1]) ＋ “|” ＋ "
        "到文本 (fb [1]) ＋ “|” ＋ 到文本 (ga [2]) ＋ 字符 (10))\n"
        "    标准输出 (, 到文本 (三倍 (3.75)) ＋ “|” ＋ "
        "到文本 (数组首 (fb)) ＋ “|” ＋ "
        "到文本 (数组首 ({1.1, 2.2})) ＋ 字符 (10))\n"
        "    标准输出 (, 到文本 (f ＋ 1) ＋ “|” ＋ 到文本 (f × 2) ＋ "
        "“|” ＋ 到文本 (f － 0.75) ＋ “|” ＋ 到文本 (f ÷ 2) ＋ “|” ＋ "
        "到文本 (－f) ＋ 字符 (10))\n"
        "    .如果真 (f ＝ 1.5)\n"
        "        标准输出 (, “eqT”)\n"
        "    .如果真结束\n"
        "    .如果真 (f ＞ 1.1)\n"
        "        标准输出 (, “|gtT”)\n"
        "    .如果真结束\n"
        "    .如果真 (f ＜ 1.6)\n"
        "        标准输出 (, “|ltT”)\n"
        "    .如果真结束\n"
        "    标准输出 (, 字符 (10))\n"
        "    d ＝ f\n"
        "    i ＝ 2.9\n"
        "    标准输出 (, 到文本 (d) ＋ “|” ＋ 到文本 (i) ＋ “|” ＋ "
        "到文本 (四舍五入 (2.5, 0)) ＋ 字符 (10))\n"
        "    i ＝ －2.9\n"
        "    标准输出 (, 到文本 (i) ＋ “|” ＋ 到文本 (到小数 (1.1)) ＋ "
        "“|” ＋ 到文本 (d) ＋ 字符 (10))\n"
        "    d ＝ 到小数 (1.1)\n"
        "    标准输出 (, 到文本 (d) ＋ 字符 (10))\n"
        "    重定义数组 (fa, 假, 2)\n"
        "    fa [1] ＝ 4.4\n"
        "    加入成员 (fa, 5.5)\n"
        "    标准输出 (, 到文本 (取数组成员数 (fa)) ＋ “|” ＋ "
        "到文本 (fa [1]) ＋ “|” ＋ 到文本 (fa [3]) ＋ 字符 (10))\n"
        "    p.arr ＝ {1.1, 2.2, 3.3}\n"
        "    加入成员 (p.arr, 4.4)\n"
        "    标准输出 (, 到文本 (p.arr [1]) ＋ “|” ＋ "
        "到文本 (p.arr [3]) ＋ “|” ＋ 到文本 (p.arr [4]) ＋ "
        "字符 (10))\n");
    if (status.ok()) {
        std::string output;
        status = w20c1_compile_run(
            "float32", project,
            "1.5|1.1|3.25|1.1|4.5|1.1\r\n"
            "11.25|4.5|1.1\r\n"
            "2.5|3|0.75|0.75|-1.5\r\n"
            "eqT|gtT|ltT\r\n"
            "1.5|2|3\r\n"
            "-2|1.1|1.5\r\n"
            "1.100000023842\r\n"
            "3|4.4|5.5\r\n"
            "1.1|3.3|4.4\r\n",
            output);
    }
    remove_directory_tree(directory);
    return status;
}

// W20c1 阶段 0：spec `取变量地址` / `取变量数据地址` 内联寻址。
// 覆盖局部/全局/程序集成员结构、结构成员/嵌套成员、成员数组、局部数组
// 及元素、文本数据指针、参考参数、结构参数、数组参数；同时验证 txt 与 .e 两条
// 引用来源（.e 的 Ref.name 是库短名，命令名必须经 spec 元数据解析）。
//
// 地址关系按 ECL 实测的**嵌套结构 4B 指针槽**布局断言（阶段 1）：
//   外{p; q{内 a,b}; r} 中 q 是 4B 指针槽 → r-p=8、q-p=4、
//   data(q.a)-data(q.b)=-4（内层块内 a@0/b@4），且 data(q)≠data(q.a)
//   （q 槽地址 vs 独立内层块字段地址）。见 nested-struct-plan §1.3。
Status w20c1_data_address_build_project(const std::string& project) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w20c1_data_address\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W20c1 阶段 0 取变量数据地址\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\", \"spec\"],\n"
        "    \"模块\": []\n"
        "}";
    if (auto status =
            w19_write_file(common::path_join(project, "配置.config.json"),
                           config);
        !status.ok()) {
        return status;
    }
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 spec\n"
        "\n"
        ".程序集 main, , w20c1 data address\n"
        ".程序集变量 m, 点\n"
        "\n"
        ".数据类型 内, , 内层\n"
        ".成员 a, 整数型\n"
        ".成员 b, 整数型\n"
        ".数据类型 外, , 外层\n"
        ".成员 p, 整数型\n"
        ".成员 q, 内\n"
        ".成员 r, 整数型\n"
        ".数据类型 容器, , 成员数组容器\n"
        ".成员 头, 整数型\n"
        ".成员 arr, 整数型, , \"2\"\n"
        ".成员 尾, 整数型\n"
        ".数据类型 点, , 点结构\n"
        ".成员 x, 整数型\n"
        ".成员 y, 整数型\n"
        "\n"
        ".子程序 取参考地址, 整数型, , 参考参数地址\n"
        ".参数 r, 整数型, 参考\n"
        "    返回 (取变量数据地址 (r))\n"
        "\n"
        ".子程序 结构参数值, 整数型, , 结构参数成员值\n"
        ".参数 s, 点\n"
        "    返回 (指针到整数 (取变量数据地址 (s.y)))\n"
        "\n"
        ".子程序 数组参数首, 整数型, , 数组参数元素区\n"
        ".参数 a, 整数型, 数组\n"
        "    返回 (取变量数据地址 (a))\n"
        "\n"
        ".子程序 数组参数元, 整数型, , 数组参数元素\n"
        ".参数 a, 整数型, 数组\n"
        "    返回 (指针到整数 (取变量数据地址 (a [2])))\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    .局部变量 o, 外\n"
        "    .局部变量 arr, 整数型, , \"3\"\n"
        "    .局部变量 s, 文本型\n"
        "    .局部变量 c, 容器\n"
        "    .局部变量 x, 整数型\n"
        "    .局部变量 p, 点\n"
        "    o.p ＝ 11\n"
        "    o.q.a ＝ 22\n"
        "    o.q.b ＝ 33\n"
        "    o.r ＝ 44\n"
        "    arr [1] ＝ 7\n"
        "    arr [2] ＝ 8\n"
        "    arr [3] ＝ 9\n"
        "    s ＝ “abc”\n"
        "    c.arr [1] ＝ 3\n"
        "    c.arr [2] ＝ 4\n"
        "    x ＝ 55\n"
        "    p.x ＝ 66\n"
        "    p.y ＝ 77\n"
        "    g.x ＝ 11\n"
        "    g.y ＝ 22\n"
        "    m.x ＝ 88\n"
        "    m.y ＝ 99\n"
        "    标准输出 (, 到文本 (指针到整数 (取变量数据地址 (o.p))) ＋ "
        "“,” ＋ 到文本 (指针到整数 (取变量数据地址 (o.q.a))) ＋ “,” ＋ "
        "到文本 (指针到整数 (取变量数据地址 (o.q.b))) ＋ “,” ＋ "
        "到文本 (指针到整数 (取变量数据地址 (o.r))) ＋ 字符 (10))\n"
        "    标准输出 (, 到文本 (取变量数据地址 (o.r) － "
        "取变量数据地址 (o.p)) ＋ “,” ＋ 到文本 (取变量数据地址 (o.q) － "
        "取变量数据地址 (o.p)) ＋ “,” ＋ 到文本 (取变量数据地址 (o.q.a) － "
        "取变量数据地址 (o.q.b)) ＋ 字符 (10))\n"
        "    标准输出 (, 到文本 (取变量数据地址 (o.q) ＝ "
        "取变量数据地址 (o.q.a)) ＋ “,” ＋ 到文本 (取变量数据地址 (o) ＝ "
        "取变量地址 (o)) ＋ 字符 (10))\n"
        "    标准输出 (, 到文本 (取变量数据地址 (arr) ＝ "
        "取变量数据地址 (arr [1])) ＋ “,” ＋ 到文本 (取变量数据地址 "
        "(arr [2]) － 取变量数据地址 (arr [1])) ＋ “,” ＋ 到文本 "
        "(取变量数据地址 (arr [3]) － 取变量数据地址 (arr [1])) ＋ 字符 (10))\n"
        "    标准输出 (, 指针到文本 (取变量数据地址 (s)) ＋ “,” ＋ "
        "到文本 (取变量数据地址 (s) ≠ 取变量地址 (s)) ＋ 字符 (10))\n"
        "    标准输出 (, 到文本 (取变量数据地址 (c.arr) ＝ "
        "取变量数据地址 (c.arr [1])) ＋ “,” ＋ 到文本 (取变量数据地址 "
        "(c.arr [2]) － 取变量数据地址 (c.arr [1])) ＋ “,” ＋ 到文本 "
        "(指针到整数 (取变量数据地址 (c.arr))) ＋ 字符 (10))\n"
        "    标准输出 (, 到文本 (指针到整数 (取变量数据地址 (g.x))) ＋ "
        "“,” ＋ 到文本 (指针到整数 (取变量数据地址 (g.y))) ＋ “,” ＋ "
        "到文本 (取变量数据地址 (g.y) － 取变量数据地址 (g.x)) ＋ "
        "字符 (10))\n"
        "    标准输出 (, 到文本 (指针到整数 (取变量数据地址 (m.x))) ＋ "
        "“,” ＋ 到文本 (指针到整数 (取变量数据地址 (m.y))) ＋ “,” ＋ "
        "到文本 (取变量数据地址 (m.y) － 取变量数据地址 (m.x)) ＋ "
        "字符 (10))\n"
        "    标准输出 (, 到文本 (取参考地址 (x) ＝ "
        "取变量数据地址 (x)) ＋ “,” ＋ 到文本 (结构参数值 (p)) ＋ "
        "字符 (10))\n"
        "    标准输出 (, 到文本 (指针到整数 (取变量数据地址 (p.y))) ＋ "
        "字符 (10))\n"
        "    标准输出 (, 到文本 (数组参数首 (arr) ＝ "
        "取变量数据地址 (arr)) ＋ “,” ＋ 到文本 (数组参数元 (arr)) ＋ "
        "字符 (10))\n"
        "    返回 (0)\n";
    if (auto status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "main.static.e.txt"),
            code);
        !status.ok()) {
        return status;
    }
    return w19_write_file(common::path_join(project, "全局变量.e.txt"),
                          ".版本 2\n"
                          ".支持库 krnln\n"
                          "\n"
                          ".全局变量 g, 点\n");
}

// W22：ECL 比较/逻辑表达式的类型是逻辑型，`到文本` 输出 GBK “真”
// （D5 E6），不再输出整数 1；本期望随 ECL 语义更新。
constexpr const char* kW20c1DataAddressExpected =
    "11,22,33,44\r\n"
    "8,4,-4\r\n"
    "\xBC\xD9,\xD5\xE6\r\n"
    "\xD5\xE6,4,8\r\n"
    "abc,\xD5\xE6\r\n"
    "\xD5\xE6,4,3\r\n"
    "11,22,4\r\n"
    "88,99,4\r\n"
    "\xD5\xE6,77\r\n"
    "77\r\n"
    "\xD5\xE6,8\r\n";

Status w20c1_data_address_compile_run(std::string_view label,
                                      const std::string& input,
                                      const std::string& directory) {
    const std::string exe_path =
        common::path_join(directory, std::string(label) + ".exe");
    auto result = run_cli({"exe", input, exe_path});
    if (result.code != 0 ||
        !exe_build_ok(result.out)) {
        return fail("w20c1 data_address " + std::string(label) +
                    ": exe failed code=" + std::to_string(result.code) +
                    " out=" + result.out + " err=" + result.err);
    }
    int exit_code = -1;
    std::string stdout_bytes;
    if (auto status =
            run_executable_capture(exe_path, exit_code, stdout_bytes);
        !status.ok()) {
        return status;
    }
    if (exit_code != 0) {
        return fail("w20c1 data_address " + std::string(label) +
                    ": exit code " + std::to_string(exit_code));
    }
    if (stdout_bytes != kW20c1DataAddressExpected) {
        return fail("w20c1 data_address " + std::string(label) + ": stdout " +
                    w18_escape(stdout_bytes) + " != " +
                    w18_escape(kW20c1DataAddressExpected));
    }
    return {};
}

Status test_w20c1_data_address() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20c1 data_address: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "proj");
    Status status = w20c1_data_address_build_project(project);
    // 1) txt 工程路径：Ref.name 为命令名。
    if (status.ok()) {
        status = w20c1_data_address_compile_run("txt", project, directory);
    }
    // 2) .e 路径：Ref.name 是库短名，命令名走 spec 元数据。
    if (status.ok()) {
        const std::string e_path = common::path_join(directory, "probe.e");
        auto t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w20c1 data_address: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        } else {
            status =
                w20c1_data_address_compile_run("dot_e", e_path, directory);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 阶段 2（D25）：结构元素成员数组。ECL 1.2.5.7 基线
// （%TEMP%\w20c1_struct_arr_final，同源工程 ECL/ecxx stdout 逐字节相同）：
//   R: 元素槽间距 4B、arr 元素区 == arr[1] 槽、槽地址 != 元素块字段地址、
//      两个元素槽指向不同元素块、元素块内 b-a=4B；
//   A/B/C: 读写、清除、重定义（假/真）与元素块独立；
//   D: 复制数组深拷贝；E: 加入成员结构值深拷贝；
//   F: 元素整值赋值深拷贝；G: 容器整体赋值深拷贝；
//   H: 全局结构成员数组；I: 类内结构成员数组（_初始化 前已构造）；
//   M: 10 万次局部结构数组构造/析构退出 0（无泄漏/崩溃）。
Status w20c1_struct_array_build_project(const std::string& project) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w20c1_struct_array\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W20c1 D25 struct array e2e\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\", \"spec\"],\n"
        "    \"模块\": []\n"
        "}";
    if (auto status =
            w19_write_file(common::path_join(project, "配置.config.json"),
                           config);
        !status.ok()) {
        return status;
    }
    if (auto status =
            w19_write_file(common::path_join(project, "全局变量.e.txt"),
                           ".版本 2\n");
        !status.ok()) {
        return status;
    }
    if (auto status =
            w19_write_file(common::path_join(project, "常量.e.txt"),
                           ".版本 2\n");
        !status.ok()) {
        return status;
    }
    const std::string class_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 类1\n"
        ".程序集变量 c, 容器\n"
        "\n"
        ".子程序 _初始化, , , 构造\n"
        "    c.arr [1].a ＝ 31\n"
        "    c.arr [2].b ＝ 32\n"
        "\n"
        ".子程序 初始化值, , 公开, 改值\n"
        "    c.arr [1].a ＝ 41\n"
        "    c.arr [2].b ＝ 42\n"
        "\n"
        ".子程序 读一, 整数型, 公开, 读\n"
        "    返回 (c.arr [1].a)\n"
        "\n"
        ".子程序 读二, 整数型, 公开, 读\n"
        "    返回 (c.arr [2].b)\n";
    if (auto status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "类1.class.e.txt"),
            class_code);
        !status.ok()) {
        return status;
    }
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 spec\n"
        ".程序集 main, , W20c1 D25 struct array e2e\n"
        ".程序集变量 gc, 容器\n"
        "\n"
        ".数据类型 点, 公开\n"
        ".成员 a, 整数型\n"
        ".成员 b, 整数型\n"
        "\n"
        ".数据类型 容器, 公开\n"
        ".成员 头, 整数型\n"
        ".成员 arr, 点, , \"2\"\n"
        ".成员 尾, 整数型\n"
        "\n"
        ".子程序 输出点\n"
        ".参数 p, 点\n"
        "    标准输出 (, 到文本 (p.a) ＋ “,” ＋ 到文本 (p.b) ＋ “;”)\n"
        "\n"
        ".子程序 构造一次, 整数型, , 局部结构数组构造\n"
        "    .局部变量 c, 容器\n"
        "    c.arr [1].a ＝ 7\n"
        "    c.arr [2].b ＝ 8\n"
        "    返回 (c.arr [1].a ＋ c.arr [2].b)\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 启动\n"
        ".局部变量 c1, 容器\n"
        ".局部变量 c2, 容器\n"
        ".局部变量 x, 类1\n"
        ".局部变量 e1, 整数型\n"
        ".局部变量 e2, 整数型\n"
        ".局部变量 i, 整数型\n"
        ".局部变量 sum, 整数型\n"
        "    c1.arr [1].a ＝ 11\n"
        "    c1.arr [1].b ＝ 12\n"
        "    c1.arr [2].a ＝ 21\n"
        "    c1.arr [2].b ＝ 22\n"
        "    e1 ＝ 取变量数据地址 (c1.arr [1])\n"
        "    e2 ＝ 取变量数据地址 (c1.arr [2])\n"
        "    标准输出 (, “R:” ＋ 到文本 (取变量数据地址 (c1.arr) ＝ e1) "
        "＋ “,” ＋ 到文本 (e2 － e1) ＋ “,” ＋ 到文本 (e1 ＝ "
        "取变量数据地址 (c1.arr [1].a)) ＋ “,” ＋ 到文本 (指针到整数 "
        "(e1) ＝ 指针到整数 (e2)) ＋ “,” ＋ 到文本 (取变量数据地址 "
        "(c1.arr [1].b) － 取变量数据地址 (c1.arr [1].a)) ＋ 字符 (10))\n"
        "    标准输出 (, “A:” ＋ 到文本 (取数组成员数 (c1.arr)) ＋ “|”)\n"
        "    输出点 (c1.arr [1])\n"
        "    输出点 (c1.arr [2])\n"
        "    标准输出 (, 字符 (10))\n"
        "    清除数组 (c1.arr)\n"
        "    标准输出 (, “B:” ＋ 到文本 (取数组成员数 (c1.arr)) ＋ “|”)\n"
        "    重定义数组 (c1.arr, 假, 3)\n"
        "    标准输出 (, 到文本 (取数组成员数 (c1.arr)) ＋ “|”)\n"
        "    输出点 (c1.arr [1])\n"
        "    输出点 (c1.arr [2])\n"
        "    输出点 (c1.arr [3])\n"
        "    标准输出 (, 字符 (10))\n"
        "    c1.arr [1].a ＝ 31\n"
        "    c1.arr [1].b ＝ 32\n"
        "    c1.arr [2].a ＝ 41\n"
        "    c1.arr [2].b ＝ 42\n"
        "    c1.arr [3].a ＝ 51\n"
        "    c1.arr [3].b ＝ 52\n"
        "    重定义数组 (c1.arr, 真, 4)\n"
        "    标准输出 (, “C:” ＋ 到文本 (取数组成员数 (c1.arr)) ＋ “|”)\n"
        "    输出点 (c1.arr [1])\n"
        "    输出点 (c1.arr [2])\n"
        "    输出点 (c1.arr [3])\n"
        "    输出点 (c1.arr [4])\n"
        "    标准输出 (, 字符 (10))\n"
        "    复制数组 (c2.arr, c1.arr)\n"
        "    标准输出 (, “D:” ＋ 到文本 (取数组成员数 (c2.arr)) ＋ “|”)\n"
        "    输出点 (c2.arr [1])\n"
        "    输出点 (c2.arr [4])\n"
        "    c1.arr [1].a ＝ 99\n"
        "    输出点 (c2.arr [1])\n"
        "    标准输出 (, 字符 (10))\n"
        "    加入成员 (c1.arr, c1.arr [2])\n"
        "    标准输出 (, “E:” ＋ 到文本 (取数组成员数 (c1.arr)) ＋ “|”)\n"
        "    输出点 (c1.arr [5])\n"
        "    c1.arr [2].a ＝ 77\n"
        "    输出点 (c1.arr [5])\n"
        "    标准输出 (, 字符 (10))\n"
        "    c2.arr [1] ＝ c1.arr [2]\n"
        "    标准输出 (, “F:”)\n"
        "    输出点 (c2.arr [1])\n"
        "    c1.arr [2].b ＝ 88\n"
        "    输出点 (c2.arr [1])\n"
        "    标准输出 (, 字符 (10))\n"
        "    c1.头 ＝ 5\n"
        "    c2 ＝ c1\n"
        "    标准输出 (, “G:” ＋ 到文本 (c2.头) ＋ “|” ＋ 到文本 "
        "(取数组成员数 (c2.arr)) ＋ “|”)\n"
        "    输出点 (c2.arr [5])\n"
        "    c1.arr [5].b ＝ 66\n"
        "    输出点 (c2.arr [5])\n"
        "    标准输出 (, 字符 (10))\n"
        "    gc.arr [1].a ＝ 5\n"
        "    gc.arr [2].b ＝ 6\n"
        "    gc.头 ＝ 7\n"
        "    标准输出 (, “H:” ＋ 到文本 (gc.头) ＋ “,” ＋ 到文本 "
        "(gc.arr [1].a) ＋ “,” ＋ 到文本 (gc.arr [2].b) ＋ “,” ＋ "
        "到文本 (取数组成员数 (gc.arr)) ＋ 字符 (10))\n"
        "    x.初始化值 ()\n"
        "    标准输出 (, “I:” ＋ 到文本 (x.读一 ()) ＋ “,” ＋ 到文本 "
        "(x.读二 ()) ＋ 字符 (10))\n"
        "    sum ＝ 0\n"
        "    .计次循环首 (100000, i)\n"
        "        sum ＝ sum ＋ 构造一次 ()\n"
        "    .计次循环尾 ()\n"
        "    标准输出 (, “M:” ＋ 到文本 (sum) ＋ 字符 (10))\n"
        "    返回 (0)\n";
    return w19_write_file(
        common::path_join(common::path_join(project, "代码"),
                          "main.static.e.txt"),
        code);
}

Status test_w20c1_struct_array() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20c1 struct_array: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "sa");
    Status status = w20c1_struct_array_build_project(project);
    if (status.ok()) {
        const std::string expected =
            "R:\xD5\xE6,4,\xBC\xD9,\xBC\xD9,4\r\n"
            "A:2|11,12;21,22;\r\n"
            "B:0|3|0,0;0,0;0,0;\r\n"
            "C:4|31,32;41,42;51,52;0,0;\r\n"
            "D:4|31,32;0,0;31,32;\r\n"
            "E:5|41,42;41,42;\r\n"
            "F:77,42;77,42;\r\n"
            "G:5|5|41,42;41,42;\r\n"
            "H:7,5,6,2\r\n"
            "I:41,42\r\n"
            "M:1500000\r\n";
        std::string output;
        status = w20c1_compile_run("struct_array", project, expected, output);
    }
    remove_directory_tree(directory);
    return status;
}

// W22c：组件型支持库对象作为结构/类字段/成员数组元素（ECL 1.2.5.7
// 静态编译对拍，docs/reference/support-object-field-layout.md）。
// 工程同时覆盖：结构字段 8B、类成员 8B（实例 +4 头）、程序集变量、
// 组件元素成员数组步长 8B、结构/类整体赋值与成员数组整体赋值、组件字段
// 直接 8B 赋值、退出析构不触组件成员。相同 .e（ecxx t2e 产物）交 ECL
// 静态编译后 stdout 逐字节相同（2026-11-10 实测）。
Status w22c_component_field_e2e() {
    if (!common::path_exists("D:\\e\\static_lib\\eDB_static.lib") ||
        !common::path_exists("D:\\e\\static_lib\\spec_static.lib") ||
        !common::path_exists("D:\\e\\lib\\eDB.fne")) {
        return {};  // 本机缺少 eDB 元数据/静态库：跳过。
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w22c component_field: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "cf");
    const auto write = [&](std::string_view relative,
                           std::string_view content) -> Status {
        return w19_write_file(common::path_join(project, std::string(relative)),
                              content);
    };
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w22c_component_field\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"component field layout e2e\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\", \"spec\", \"eDB\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string class_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 eDB\n"
        ".程序集 探针类\n"
        ".程序集变量 甲, 整数型\n"
        ".程序集变量 记录成员, 记录集\n"
        ".程序集变量 乙, 整数型\n"
        ".程序集变量 记录数组, 记录集, , \"2\"\n"
        "\n"
        ".子程序 设值, , 公开, 设值\n"
        "    甲 ＝ 11\n"
        "    乙 ＝ 22\n"
        "\n"
        ".子程序 读值, 整数型, 公开, 读值\n"
        "    返回 (甲 ＋ 乙)\n"
        ".子程序 取_甲, 整数型, 公开\n"
        "    返回 (甲)\n"
        ".子程序 置_甲, , 公开\n"
        ".参数 v, 整数型\n"
        "    甲 ＝ v\n"
        ".子程序 取_乙, 整数型, 公开\n"
        "    返回 (乙)\n"
        ".子程序 置_乙, , 公开\n"
        ".参数 v, 整数型\n"
        "    乙 ＝ v\n"
        ".子程序 取_甲_地址, 整数型, 公开\n"
        "    返回 (取变量数据地址 (甲))\n"
        ".子程序 取_乙_地址, 整数型, 公开\n"
        "    返回 (取变量数据地址 (乙))\n"
        ".子程序 取_记录数组_数, 整数型, 公开\n"
        "    返回 (取数组成员数 (记录数组))\n"
        ".子程序 取_记录数组_项_地址, 整数型, 公开\n"
        ".参数 i, 整数型\n"
        "    返回 (取变量数据地址 (记录数组 [i]))\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 spec\n"
        ".支持库 eDB\n"
        ".程序集 main, , component field probe\n"
        ".程序集变量 gc, 探针\n"
        "\n"
        ".数据类型 探针, 公开\n"
        ".成员 甲, 整数型\n"
        ".成员 记录成员, 记录集\n"
        ".成员 乙, 整数型\n"
        ".成员 记录数组, 记录集, , \"3\"\n"
        ".成员 丙, 整数型\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 启动\n"
        ".局部变量 p, 探针\n"
        ".局部变量 q, 探针\n"
        ".局部变量 c1, 探针类\n"
        ".局部变量 c2, 探针类\n"
        "    p.甲 ＝ 1\n"
        "    p.乙 ＝ 2\n"
        "    p.丙 ＝ 3\n"
        "    标准输出 (, “P:” ＋ 到文本 (取变量数据地址 (p.乙) － 取变量数据地址 (p.甲)) ＋ “,” ＋ 到文本 (取变量数据地址 (p.丙) － 取变量数据地址 (p.乙)) ＋ “,” ＋ 到文本 (取数组成员数 (p.记录数组)) ＋ “,” ＋ 到文本 (取变量数据地址 (p.记录数组 [2]) － 取变量数据地址 (p.记录数组 [1])) ＋ 字符 (10))\n"
        "    q ＝ p\n"
        "    标准输出 (, “Q:” ＋ 到文本 (q.甲) ＋ “,” ＋ 到文本 (q.乙) ＋ “,” ＋ 到文本 (q.丙) ＋ “,” ＋ 到文本 (取变量数据地址 (q.乙) － 取变量数据地址 (q.甲)) ＋ 字符 (10))\n"
        "    q.记录数组 ＝ p.记录数组\n"
        "    标准输出 (, “S:” ＋ 到文本 (取数组成员数 (q.记录数组)) ＋ “,” ＋ 到文本 (q.丙) ＋ 字符 (10))\n"
        "    q.记录成员 ＝ p.记录成员\n"
        "    标准输出 (, “V:” ＋ 到文本 (q.乙) ＋ 字符 (10))\n"
        "    gc.甲 ＝ 5\n"
        "    gc.乙 ＝ 6\n"
        "    标准输出 (, “G:” ＋ 到文本 (取变量数据地址 (gc.乙) － 取变量数据地址 (gc.甲)) ＋ “,” ＋ 到文本 (gc.甲 ＋ gc.乙) ＋ 字符 (10))\n"
        "    c1.设值 ()\n"
        "    标准输出 (, “C:” ＋ 到文本 (c1.取_乙_地址 () － c1.取_甲_地址 ()) ＋ “,” ＋ 到文本 (c1.取_记录数组_数 ()) ＋ “,” ＋ 到文本 (c1.取_记录数组_项_地址 (2) － c1.取_记录数组_项_地址 (1)) ＋ 字符 (10))\n"
        "    c2 ＝ c1\n"
        "    标准输出 (, “D:” ＋ 到文本 (c2.读值 ()) ＋ “,” ＋ 到文本 (c2.取_乙_地址 () － c2.取_甲_地址 ()) ＋ “,” ＋ 到文本 (c2.取_记录数组_数 ()) ＋ 字符 (10))\n"
        "    返回 (0)\n";

    Status status = write("配置.config.json", config);
    if (status.ok()) status = write("全局变量.e.txt", ".版本 2\n");
    if (status.ok()) status = write("常量.e.txt", ".版本 2\n");
    if (status.ok()) {
        status = write("代码/探针类.class.e.txt", class_code);
    }
    if (status.ok()) status = write("代码/main.static.e.txt", code);
    if (status.ok()) {
        // ECL 1.2.5.7 静态编译对拍 stdout（GBK 无关，全部 ASCII）。
        const std::string expected =
            "P:12,8,3,8\r\n"
            "Q:1,2,3,12\r\n"
            "S:3,3\r\n"
            "V:2\r\n"
            "G:12,11\r\n"
            "C:12,2,8\r\n"
            "D:33,12,2\r\n";
        std::string output;
        status = w20c1_compile_run("component_field", project, expected,
                                   output);
    }
    remove_directory_tree(directory);
    return status;
}

// R21-R3 Fix A/B 端到端：krnln high=1 组件字段（组合框）在结构/类中
// 占 8B、类成员数组元素步长 8B、全局组件数组步长 8B。期望常量来自 ECL
// 1.2.5.7 静态编译运行（tmp/r21-r3/probe5/probe6）：
//   S:12,33 / C:12,77 / A:2,8 / G:2,8。
Status w22_component_field_layout_krnln_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w22_component_field_krnln_e2e: cannot create temp dir");
    }
    const std::string project = common::path_join(directory, "cf_krnln");
    const auto write = [&](std::string_view relative,
                           std::string_view content) -> Status {
        return w19_write_file(common::path_join(project, std::string(relative)),
                              content);
    };
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w22_component_field_krnln\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"krnln component field layout e2e\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\", \"spec\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string class_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 spec\n"
        ".程序集 探针类\n"
        ".程序集变量 甲, 整数型\n"
        ".程序集变量 框成员, 组合框\n"
        ".程序集变量 乙, 整数型\n"
        ".程序集变量 框数组, 组合框, , \"2\"\n"
        ".子程序 取_甲, 整数型, 公开\n"
        "    返回 (甲)\n"
        ".子程序 置_甲, , 公开\n"
        ".参数 v, 整数型\n"
        "    甲 ＝ v\n"
        ".子程序 取_乙, 整数型, 公开\n"
        "    返回 (乙)\n"
        ".子程序 置_乙, , 公开\n"
        ".参数 v, 整数型\n"
        "    乙 ＝ v\n"
        ".子程序 取_甲_地址, 整数型, 公开\n"
        "    返回 (取变量数据地址 (甲))\n"
        ".子程序 取_乙_地址, 整数型, 公开\n"
        "    返回 (取变量数据地址 (乙))\n"
        ".子程序 取_框数组_数, 整数型, 公开\n"
        "    返回 (取数组成员数 (框数组))\n"
        ".子程序 取_框数组_项_地址, 整数型, 公开\n"
        ".参数 i, 整数型\n"
        "    返回 (取变量数据地址 (框数组 [i]))\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 spec\n"
        ".程序集 main\n"
        "\n"
        ".数据类型 探针\n"
        ".成员 甲, 整数型\n"
        ".成员 框成员, 组合框\n"
        ".成员 乙, 整数型\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 p, 探针\n"
        ".局部变量 c, 探针类\n"
        "    p.甲 ＝ 11\n"
        "    p.乙 ＝ 22\n"
        "    c.置_甲 (33)\n"
        "    c.置_乙 (44)\n"
        "    标准输出 (, “S:” ＋ 到文本 (取变量数据地址 (p.乙) － 取变量数据地址 (p.甲)) ＋ “,” ＋ 到文本 (p.甲 ＋ p.乙) ＋ 字符 (10))\n"
        "    标准输出 (, “C:” ＋ 到文本 (c.取_乙_地址 () － c.取_甲_地址 ()) ＋ “,” ＋ 到文本 (c.取_甲 () ＋ c.取_乙 ()) ＋ 字符 (10))\n"
        "    标准输出 (, “A:” ＋ 到文本 (c.取_框数组_数 ()) ＋ “,” ＋ 到文本 (c.取_框数组_项_地址 (2) － c.取_框数组_项_地址 (1)) ＋ 字符 (10))\n"
        "    标准输出 (, “G:” ＋ 到文本 (取数组成员数 (全局_组合框数组)) ＋ “,” ＋ 到文本 (取变量数据地址 (全局_组合框数组 [2]) － 取变量数据地址 (全局_组合框数组 [1])) ＋ 字符 (10))\n"
        "    返回 (0)\n";
    Status status = write("配置.config.json", config);
    if (status.ok()) {
        status = write(
            "全局变量.e.txt",
            ".版本 2\n"
            ".支持库 krnln\n"
            ".支持库 spec\n"
            "\n"
            ".全局变量 全局_组合框数组, 组合框, , \"2\"\n");
    }
    if (status.ok()) status = write("常量.e.txt", ".版本 2\n");
    if (status.ok()) status = write("自定义类型.e.txt", ".版本 2\n");
    if (status.ok()) status = write("代码/探针类.class.e.txt", class_code);
    if (status.ok()) status = write("代码/main.static.e.txt", code);
    if (status.ok()) {
        const std::string expected =
            "S:12,33\r\n"
            "C:12,77\r\n"
            "A:2,8\r\n"
            "G:2,8\r\n";
        std::string output;
        status = w20c1_compile_run("component_field_krnln", project, expected,
                                   output);
    }
    remove_directory_tree(directory);
    return status;
}

// 前向声明：这些 helper 定义在文件后部（W20c2a/W20d 小节）。

// W20c1 阶段 1：嵌套结构成员是 4B 指针槽（ECL 1.2.5.7 探针 p1）。
// 外{p; q{内 a,b}; r}：r-p=8、q-p=4、data(q)≠data(q.a)、data(q.a)-data(q.b)=-4；
// 局部与程序集成员结构均按启动期构造出的独立内层块寻址。
Status w20c1_nested_slot_build_project(const std::string& project) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w20c1_nested_slot\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W20c1 阶段 1 嵌套结构 4B 指针槽\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\", \"spec\"],\n"
        "    \"模块\": []\n"
        "}";
    if (auto status =
            w19_write_file(common::path_join(project, "配置.config.json"),
                           config);
        !status.ok()) {
        return status;
    }
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 spec\n"
        "\n"
        ".程序集 main, , w20c1 nested slot\n"
        ".程序集变量 gm, 外\n"
        "\n"
        ".数据类型 内, , 内层\n"
        ".成员 a, 整数型\n"
        ".成员 b, 整数型\n"
        ".数据类型 外, , 外层\n"
        ".成员 p, 整数型\n"
        ".成员 q, 内\n"
        ".成员 r, 整数型\n"
        "\n"
        ".子程序 嵌套参数, 整数型, , 读结构参数的嵌套成员\n"
        ".参数 s, 外\n"
        "    返回 (s.q.a ＋ s.q.b)\n"
        "\n"
        ".子程序 返回外, 外, , 返回含嵌套结构的值\n"
        "    .局部变量 t, 外\n"
        "    t.q.a ＝ 7\n"
        "    t.q.b ＝ 8\n"
        "    返回 (t)\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    .局部变量 o, 外\n"
        "    .局部变量 o2, 外\n"
        "    o.p ＝ 11\n"
        "    o.q.a ＝ 22\n"
        "    o.q.b ＝ 33\n"
        "    o.r ＝ 44\n"
        "    gm.p ＝ 1\n"
        "    gm.q.a ＝ 2\n"
        "    gm.q.b ＝ 3\n"
        "    gm.r ＝ 4\n"
        "    标准输出 (, 到文本 (o.p) ＋ “,” ＋ 到文本 (o.q.a) ＋ “,” ＋ "
        "到文本 (o.q.b) ＋ “,” ＋ 到文本 (o.r) ＋ 字符 (10))\n"
        "    标准输出 (, 到文本 (取变量数据地址 (o.r) － "
        "取变量数据地址 (o.p)) ＋ “,” ＋ 到文本 (取变量数据地址 (o.q) － "
        "取变量数据地址 (o.p)) ＋ “,” ＋ 到文本 (取变量数据地址 (o.q.a) － "
        "取变量数据地址 (o.q.b)) ＋ 字符 (10))\n"
        "    标准输出 (, 到文本 (取变量数据地址 (o.q) ＝ "
        "取变量数据地址 (o.q.a)) ＋ “,” ＋ 到文本 (取变量数据地址 (o) ＝ "
        "取变量地址 (o)) ＋ 字符 (10))\n"
        "    标准输出 (, 到文本 (gm.p) ＋ “,” ＋ 到文本 (gm.q.a) ＋ “,” ＋ "
        "到文本 (gm.q.b) ＋ “,” ＋ 到文本 (gm.r) ＋ 字符 (10))\n"
        "    标准输出 (, 到文本 (取变量数据地址 (gm.r) － "
        "取变量数据地址 (gm.p)) ＋ “,” ＋ 到文本 (取变量数据地址 (gm.q) － "
        "取变量数据地址 (gm.p)) ＋ 字符 (10))\n"
        "    标准输出 (, 到文本 (嵌套参数 (o)) ＋ 字符 (10))\n"
        "    o2 ＝ 返回外 ()\n"
        "    标准输出 (, 到文本 (o2.q.a) ＋ “,” ＋ 到文本 (o2.q.b) ＋ "
        "字符 (10))\n"
        "    返回 (0)\n";
    return w19_write_file(
        common::path_join(common::path_join(project, "代码"),
                          "main.static.e.txt"),
        code);
}

constexpr const char* kW20c1NestedSlotExpected =
    "11,22,33,44\r\n"
    "8,4,-4\r\n"
    "\xBC\xD9,\xD5\xE6\r\n"
    "1,2,3,4\r\n"
    "8,4\r\n"
    "55\r\n"
    "7,8\r\n";

Status w20c1_nested_slot_compile_run(std::string_view label,
                                     const std::string& input,
                                     const std::string& directory) {
    const std::string exe_path =
        common::path_join(directory, std::string(label) + ".exe");
    auto result = run_cli({"exe", input, exe_path});
    if (result.code != 0 ||
        !exe_build_ok(result.out)) {
        return fail("w20c1 nested_slot " + std::string(label) +
                    ": exe failed code=" + std::to_string(result.code) +
                    " out=" + result.out + " err=" + result.err);
    }
    int exit_code = -1;
    std::string stdout_bytes;
    if (auto status =
            run_executable_capture(exe_path, exit_code, stdout_bytes);
        !status.ok()) {
        return status;
    }
    if (exit_code != 0) {
        return fail("w20c1 nested_slot " + std::string(label) +
                    ": exit code " + std::to_string(exit_code));
    }
    if (stdout_bytes != kW20c1NestedSlotExpected) {
        return fail("w20c1 nested_slot " + std::string(label) + ": stdout " +
                    w18_escape(stdout_bytes) + " != " +
                    w18_escape(kW20c1NestedSlotExpected));
    }
    return {};
}

Status test_w20c1_nested_slot() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20c1 nested_slot: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "proj");
    Status status = w20c1_nested_slot_build_project(project);
    if (status.ok()) {
        status = w20c1_nested_slot_compile_run("txt", project, directory);
    }
    // .e 路径：Ref.name 是库短名，spec 命令名必须经元数据解析。
    if (status.ok()) {
        const std::string e_path = common::path_join(directory, "probe.e");
        auto t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w20c1 nested_slot: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        } else {
            status =
                w20c1_nested_slot_compile_run("dot_e", e_path, directory);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// W20c1 阶段 3：顶层结构变量也是 4B 指针槽（ECL 探针 p1/p2/p9）。
//   布局：局部/全局/程序集成员结构槽只占 4B，槽内是堆块指针；
//   data(结构变量)=槽地址（=取变量地址），data(成员)=块内槽地址；
//   整体赋值重新分配目标块、深拷贝、源/目标隔离；
//   结构参数是调用方槽地址，被调方整值赋值写回调用方槽；
//   10 万次局部结构（含嵌套块）构造/析构稳定。
Status test_w20c1_top_struct_slot() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20c1 top_struct_slot: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "proj");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w20c1_top_struct_slot\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W20c1 阶段 3 顶层结构 4B 指针槽\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\", \"spec\"],\n"
        "    \"模块\": []\n"
        "}";
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 spec\n"
        "\n"
        ".程序集 main, , w20c1 top struct slot\n"
        ".程序集变量 gm, 外\n"
        "\n"
        ".数据类型 内, , 内层\n"
        ".成员 a, 整数型\n"
        ".成员 b, 整数型\n"
        ".数据类型 外, , 外层\n"
        ".成员 p, 整数型\n"
        ".成员 q, 内\n"
        ".成员 r, 整数型\n"
        "\n"
        ".子程序 取样, 整数型, , 构造一次局部结构\n"
        "    .局部变量 t, 外\n"
        "    t.p ＝ 1\n"
        "    t.q.a ＝ 2\n"
        "    t.q.b ＝ 3\n"
        "    t.r ＝ 4\n"
        "    返回 (t.p ＋ t.q.a ＋ t.q.b ＋ t.r)\n"
        "\n"
        ".子程序 重置, , , 结构参数整值赋值写回调用方槽\n"
        "    .参数 a, 外\n"
        "    .局部变量 t, 外\n"
        "    t.p ＝ 500\n"
        "    t.q.a ＝ 501\n"
        "    t.q.b ＝ 502\n"
        "    t.r ＝ 503\n"
        "    a ＝ t\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    .局部变量 o, 外\n"
        "    .局部变量 o2, 外\n"
        "    .局部变量 before, 整数型\n"
        "    .局部变量 i, 整数型\n"
        "    .局部变量 sum, 整数型\n"
        "    o.p ＝ 11\n"
        "    o.q.a ＝ 22\n"
        "    o.q.b ＝ 33\n"
        "    o.r ＝ 44\n"
        "    o2.p ＝ 1\n"
        "    o2.q.a ＝ 2\n"
        "    o2.q.b ＝ 3\n"
        "    o2.r ＝ 4\n"
        "    标准输出 (, “S:” ＋ 到文本 (取变量数据地址 (o) ＝ "
        "取变量地址 (o)) ＋ “,” ＋ 到文本 (取变量数据地址 (o.q) － "
        "取变量数据地址 (o.p)) ＋ “,” ＋ 到文本 (取变量数据地址 (o.r) － "
        "取变量数据地址 (o.p)) ＋ 字符 (10))\n"
        "    标准输出 (, “Q:” ＋ 到文本 (取变量数据地址 (o.q) ≠ "
        "取变量数据地址 (o.q.a)) ＋ “,” ＋ 到文本 (取变量数据地址 (o.q.a) "
        "－ 取变量数据地址 (o.q.b)) ＋ 字符 (10))\n"
        "    before ＝ 取变量数据地址 (o2.q)\n"
        "    o2 ＝ o\n"
        "    标准输出 (, “R:” ＋ 到文本 (取变量数据地址 (o2.q) ≠ before) "
        "＋ “,” ＋ 到文本 (取变量数据地址 (o2.q) ≠ "
        "取变量数据地址 (o.q)) ＋ 字符 (10))\n"
        "    o.q.a ＝ 99\n"
        "    标准输出 (, “V:” ＋ 到文本 (o2.q.a) ＋ “,” ＋ "
        "到文本 (o2.q.b) ＋ “,” ＋ 到文本 (o2.r) ＋ 字符 (10))\n"
        "    重置 (o2)\n"
        "    标准输出 (, “P:” ＋ 到文本 (o2.p) ＋ “,” ＋ "
        "到文本 (o2.q.a) ＋ “,” ＋ 到文本 (o2.q.b) ＋ 字符 (10))\n"
        "    gm.p ＝ 1\n"
        "    gm.q.a ＝ 2\n"
        "    gm.q.b ＝ 3\n"
        "    gm.r ＝ 4\n"
        "    标准输出 (, “G:” ＋ 到文本 (gm.p) ＋ “,” ＋ "
        "到文本 (gm.q.a) ＋ “,” ＋ 到文本 (gm.q.b) ＋ “,” ＋ "
        "到文本 (gm.r) ＋ 字符 (10))\n"
        "    标准输出 (, “GO:” ＋ 到文本 (取变量数据地址 (gm.q) － "
        "取变量数据地址 (gm.p)) ＋ “,” ＋ 到文本 (取变量数据地址 (gm.r) "
        "－ 取变量数据地址 (gm.p)) ＋ 字符 (10))\n"
        "    .计次循环首 (100000, i)\n"
        "        sum ＝ sum ＋ 取样 ()\n"
        "    .计次循环尾 ()\n"
        "    标准输出 (, “L:” ＋ 到文本 (sum) ＋ 字符 (10))\n"
        "    返回 (0)\n";
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "main.static.e.txt"),
            code);
    }
    if (status.ok()) {
        std::string output;
        status = w20c1_compile_run(
            "w20c1_top_struct_slot", project,
            "S:\xD5\xE6,4,8\r\n"
            "Q:\xD5\xE6,-4\r\n"
            "R:\xD5\xE6,\xD5\xE6\r\n"
            "V:22,33,44\r\n"
            "P:500,501,502\r\n"
            "G:1,2,3,4\r\n"
            "GO:4,8\r\n"
            "L:1000000\r\n",
            output);
    }
    remove_directory_tree(directory);
    return status;
}

// W20c1 阶段 1：嵌套结构整体赋值深拷贝（ECL 探针 p2/p4/p12）。
// 覆盖父块/内层块/嵌套文本/字节集独立副本、自赋值、嵌套成员整体赋值、
// 类内嵌结构整体赋值，以及 10 万次局部嵌套结构构造/析构。
Status test_w20c1_nested_assign() {
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("w20c1 nested_assign: cannot create temp directory");
        }
        const std::string project = common::path_join(directory, "a");
        Status status = w20d_build_project(project, "W20c1 嵌套结构深拷贝",
                                          "", "");
        if (status.ok()) {
            // 结构声明放在 main 之前；完整工程文件包含自定义数据类型。
            const std::string code =
                ".版本 2\n"
                ".支持库 krnln\n"
                "\n"
                ".程序集 main, , W20c1 嵌套结构深拷贝\n"
                ".数据类型 内, , 内层\n"
                ".成员 a, 整数型\n"
                ".成员 b, 整数型\n"
                ".成员 t, 文本型\n"
                ".成员 bin, 字节集\n"
                ".数据类型 外, , 外层\n"
                ".成员 p, 整数型\n"
                ".成员 q, 内\n"
                ".成员 r, 整数型\n"
                ".子程序 循环体, , , 嵌套结构构造析构\n"
                "    .局部变量 s, 外\n"
                "    .局部变量 d, 外\n"
                "    s.q.t ＝ “aa”\n"
                "    s.q.bin ＝ {1, 2, 3}\n"
                "    d ＝ s\n"
                "    d.q.t ＝ “bb”\n"
                "\n"
                ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
                "    .局部变量 o1, 外\n"
                "    .局部变量 o2, 外\n"
                "    .局部变量 i, 整数型\n"
                "    o1.p ＝ 1\n"
                "    o1.q.a ＝ 11\n"
                "    o1.q.b ＝ 22\n"
                "    o1.q.t ＝ “src”\n"
                "    o1.q.bin ＝ {7, 8, 9}\n"
                "    o2 ＝ o1\n"
                "    o1.q.a ＝ 99\n"
                "    o1.q.t ＝ “changed”\n"
                "    o1.q.bin ＝ {1}\n"
                "    标准输出 (, “copy=” ＋ 到文本 (o2.q.a) ＋ “,” ＋ "
                "o2.q.t ＋ “,” ＋ 到文本 (取字节集长度 (o2.q.bin)) ＋ “,” ＋ "
                "到文本 (o2.q.bin [1]) ＋ 字符 (10))\n"
                "    o2.q.t ＝ “own”\n"
                "    o2.q.b ＝ 77\n"
                "    标准输出 (, “isolate=” ＋ o1.q.t ＋ “,” ＋ "
                "到文本 (o1.q.b) ＋ 字符 (10))\n"
                // ECL 10092：整变量自赋值（o1 ＝ o1）编译期拒绝；成员
                // 自赋值合法（实测 p.a ＝ p.a 放行），这里保留成员路径。
                "    o1.q.a ＝ o1.q.a\n"
                "    标准输出 (, “self=” ＋ 到文本 (o1.q.a) ＋ “,” ＋ "
                "o1.q.t ＋ 字符 (10))\n"
                "    o2.q ＝ o1.q\n"
                "    o1.q.b ＝ 123\n"
                "    标准输出 (, “member=” ＋ 到文本 (o2.q.b) ＋ 字符 (10))\n"
                "    .计次循环首 (100000, i)\n"
                "        循环体 ()\n"
                "    .计次循环尾 ()\n"
                "    标准输出 (, “loop=ok” ＋ 字符 (10))\n"
                "    返回 (0)\n";
            status = w19_write_file(
                common::path_join(common::path_join(project, "代码"),
                                  "main.static.e.txt"),
                code);
        }
        if (status.ok()) {
            std::string output;
            status = w20d_compile_run(
                "w20c1_nested_assign", project,
                "copy=11,src,3,7\r\n"
                "isolate=changed,22\r\n"
                "self=99,changed\r\n"
                "member=22\r\n"
                "loop=ok\r\n",
                output);
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    // 类整体赋值深拷贝类内嵌结构（ECL 探针 p12）。
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("w20c1 nested_assign: cannot create temp directory");
        }
        const std::string project = common::path_join(directory, "b");
        Status status = w20d_build_project(
            project, "W20c1 类内嵌结构",
            "",
            "    .局部变量 x, 计数器\n"
            "    .局部变量 y, 计数器\n"
            "    x.置_qa (7)\n"
            "    标准输出 (, “ctor=” ＋ 到文本 (x.取_qa ()) ＋ “,” ＋ "
            "到文本 (x.取_qb ()) ＋ 字符 (10))\n"
            "    y ＝ x\n"
            "    x.置_qa (99)\n"
            "    标准输出 (, “classcopy=” ＋ 到文本 (y.取_qa ()) ＋ 字符 (10))\n");
        if (status.ok()) {
            // w20d_build_project 不含自定义类型；把声明补进 main 文件。
            status = w19_write_file(
                common::path_join(common::path_join(project, "代码"),
                                  "main.static.e.txt"),
                ".版本 2\n"
                ".支持库 krnln\n"
                "\n"
                ".程序集 main, , W20c1 类内嵌结构\n"
                ".数据类型 内, , 内层\n"
                ".成员 a, 整数型\n"
                ".成员 b, 整数型\n"
                ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
                "    .局部变量 x, 计数器\n"
                "    .局部变量 y, 计数器\n"
                "    x.置_qa (7)\n"
                "    标准输出 (, “ctor=” ＋ 到文本 (x.取_qa ()) ＋ “,” ＋ "
                "到文本 (x.取_qb ()) ＋ 字符 (10))\n"
                "    y ＝ x\n"
                "    x.置_qa (99)\n"
                "    标准输出 (, “classcopy=” ＋ 到文本 (y.取_qa ()) ＋ "
                "字符 (10))\n"
                "    返回 (0)\n");
        }
        if (status.ok()) {
            status = w20c2a_write_project_file(
                project, common::path_join("代码", "计数器.class.e.txt"),
                ".版本 2\n"
                ".支持库 krnln\n"
                ".程序集 计数器\n"
                ".程序集变量 q, 内\n"
                ".程序集变量 n, 整数型\n"
                ".子程序 _初始化, , , 构造\n"
                "    q.a ＝ 5\n"
                "    q.b ＝ 6\n"
                ".子程序 _销毁, , , 析构\n"
                "    标准输出 (, “[D]”)\n"
                ".子程序 取_qa, 整数型, 公开\n"
                "    返回 (q.a)\n"
                ".子程序 置_qa, , 公开\n"
                ".参数 v, 整数型\n"
                "    q.a ＝ v\n"
                ".子程序 取_qb, 整数型, 公开\n"
                "    返回 (q.b)\n");
        }
        if (status.ok()) {
            std::string output;
            // 类整体赋值会先按运行期类型析构目标旧对象（ECL p12 语义），
            // 因此第一次 [D] 出现在 y ＝ x 处；尾声再析构 x、y。
            status = w20d_compile_run(
                "w20c1_nested_class_assign", project,
                "ctor=7,6\r\n[D]classcopy=7\r\n[D][D]", output);
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    return {};
}

}  // namespace detail
}  // namespace ecxx::cli
