// ecxx — test_dynamic.cpp 自测用例
#include "cli/tests/self_test_common.h"

namespace ecxx::cli {
namespace detail {

W22A2Stats g_w22a2_stats;

std::size_t w22a2_count(std::string_view text, std::string_view needle) {
    std::size_t count = 0;
    std::size_t position = 0;
    while ((position = text.find(needle, position)) != std::string_view::npos) {
        ++count;
        position += needle.size();
    }
    return count;
}

Status w22a2_write_text(const std::string& path, std::string_view content) {
    auto wide = common::utf8_to_wide(path);
    if (!wide.ok()) return wide.status();
    const std::filesystem::path native(wide.value());
    std::error_code error;
    if (!native.parent_path().empty()) {
        std::filesystem::create_directories(native.parent_path(), error);
        if (error) {
            return fail("w22a2: 创建目录失败: " +
                        std::to_string(error.value()));
        }
    }
    return common::write_all(
        path, std::span<const std::uint8_t>(
                  reinterpret_cast<const std::uint8_t*>(content.data()),
                  content.size()));
}

Status w22a2_make_project(const std::string& directory,
                          std::string_view name, std::string_view body) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"" + std::string(name) + "\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W22A2 动态命令\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\", \"rocket_support\"],\n"
        "    \"模块\": []\n"
        "}\n";
    if (auto status =
            w22a2_write_text(common::path_join(directory, "配置.config.json"),
                             config);
        !status.ok()) {
        return status;
    }
    std::string code = "\xEF\xBB\xBF";
    code += ".版本 2\n";
    code += ".支持库 krnln\n";
    code += ".支持库 rocket_support\n\n";
    code += ".程序集 main, , W22A2 动态命令\n\n";
    code += ".子程序 _启动子程序, 整数型, , 本程序在启动后最先执行\n";
    code += "    .局部变量 n, 整数型\n";
    code += "    .局部变量 t, 文本型\n";
    code.append(body);
    code += "    返回 (0)\n";
    return w22a2_write_text(
        common::path_join(directory, "代码/main.static.e.txt"), code);
}

// 运行 exe，stdout/stderr 分别落盘；trace=true 时子进程带 ECXX_DYN_TRACE=1。
Status w22a2_run_capture(std::string_view path, bool trace, int& exit_code,
                         std::string& stdout_bytes, std::string& stderr_bytes) {
    auto wide = common::utf8_to_wide(path);
    if (!wide.ok()) return wide.status();
    const std::string out_path = std::string(path) + ".out";
    const std::string err_path = std::string(path) + ".err";
    auto wide_out = common::utf8_to_wide(out_path);
    auto wide_err = common::utf8_to_wide(err_path);
    if (!wide_out.ok() || !wide_err.ok()) {
        return fail("w22a2: 捕获路径转换失败");
    }
    SECURITY_ATTRIBUTES attributes{};
    attributes.nLength = sizeof(attributes);
    attributes.bInheritHandle = TRUE;
    HANDLE out_file = CreateFileW(wide_out.value().c_str(), GENERIC_WRITE,
                                  FILE_SHARE_READ, &attributes, CREATE_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE err_file = CreateFileW(wide_err.value().c_str(), GENERIC_WRITE,
                                  FILE_SHARE_READ, &attributes, CREATE_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out_file == INVALID_HANDLE_VALUE ||
        err_file == INVALID_HANDLE_VALUE) {
        if (out_file != INVALID_HANDLE_VALUE) CloseHandle(out_file);
        if (err_file != INVALID_HANDLE_VALUE) CloseHandle(err_file);
        return fail("w22a2: 无法创建 stdout/stderr 捕获文件");
    }
    SetEnvironmentVariableW(L"ECXX_DYN_TRACE", trace ? L"1" : nullptr);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = out_file;
    startup.hStdError = err_file;
    std::wstring command = L"\"";
    command += wide.value();
    command.push_back(L'"');
    PROCESS_INFORMATION process{};
    const BOOL created =
        CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE,
                       CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
    SetEnvironmentVariableW(L"ECXX_DYN_TRACE", nullptr);
    if (created == 0) {
        CloseHandle(out_file);
        CloseHandle(err_file);
        (void)common::remove_file(out_path);
        (void)common::remove_file(err_path);
        return fail("w22a2: CreateProcessW failed: " +
                    std::to_string(static_cast<unsigned long>(
                        GetLastError())));
    }
    DWORD code = 1;
    const Status waited =
        wait_child_exit(process.hProcess, 30000, "w22a2 run", code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    CloseHandle(out_file);
    CloseHandle(err_file);
    if (!waited.ok()) {
        (void)common::remove_file(out_path);
        (void)common::remove_file(err_path);
        return waited;
    }
    auto out_data = common::read_all(out_path);
    auto err_data = common::read_all(err_path);
    (void)common::remove_file(out_path);
    (void)common::remove_file(err_path);
    if (!out_data.ok()) return out_data.status();
    if (!err_data.ok()) return err_data.status();
    stdout_bytes.assign(out_data.value().begin(), out_data.value().end());
    stderr_bytes.assign(err_data.value().begin(), err_data.value().end());
    exit_code = static_cast<int>(code);
    return {};
}

std::string w22a2_ecl_path() {
    if (const char* env = std::getenv("ECL"); env != nullptr && *env != '\0') {
        if (common::path_exists(env)) return env;
    }
    const char* fallback = "D:\\e\\ecl\\ecl.exe";
    return common::path_exists(fallback) ? fallback : std::string();
}

std::string w22a2_epath() {
    if (const char* env = std::getenv("ECL_EPATH");
        env != nullptr && *env != '\0') {
        return env;
    }
    return "D:\\e\\e59pj.exe";
}

Status w22a2_ecl_compile(const std::string& e_path,
                         const std::string& exe_path) {
    const std::string ecl = w22a2_ecl_path();
    if (ecl.empty()) {
        return fail("w22a2: ECL 不存在，无法做普通编译对比");
    }
    const std::string epath = w22a2_epath();
    if (!common::path_exists(epath)) {
        return fail("w22a2: ECL e-path 不存在: " + epath);
    }
    int compile_code = 0;
    std::vector<std::string> arguments = {
        "make", w13b_absolute(e_path), w13b_absolute(exe_path),
        "-epath", epath, "-nologo", "-utf8"};
    if (auto status = w13b_run_process(ecl, arguments, compile_code);
        !status.ok()) {
        return status;
    }
    if (!common::path_exists(exe_path)) {
        return fail("w22a2: ECL 普通编译未生成 exe (exit=" +
                    std::to_string(compile_code) + ")");
    }
    return {};
}

Status w22a2_run_case(std::string_view label, std::string_view body,
                      std::string_view expected, bool trace,
                      std::size_t expect_dynamic_calls,
                      std::size_t expect_dynamic_text, bool notify_case,
                      std::string& stdout_summary) {
    if (!common::path_exists("D:\\e\\lib\\rocket_support.fne")) {
        return {};  // 本机无该库：跳过。
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w22a2: 无法创建临时目录");
    const std::string project = common::path_join(directory, "project");
    if (auto status = w22a2_make_project(project, label, body);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string e_path =
        common::path_join(directory, std::string(label) + ".e");
    const std::string exe_path =
        common::path_join(directory, std::string(label) + ".exe");
    const std::string ecl_exe =
        common::path_join(directory, std::string(label) + "_ecl.exe");
    auto t2e = run_cli({"t2e", project, e_path});
    if (t2e.code != 0 || !common::path_exists(e_path)) {
        remove_directory_tree(directory);
        return fail("w22a2 " + std::string(label) + ": t2e code=" +
                    std::to_string(t2e.code) + " " + t2e.err);
    }
    auto compiled = run_cli({"exe", e_path, exe_path});
    if (compiled.code != 0 ||
        !exe_build_ok(compiled.out)) {
        remove_directory_tree(directory);
        return fail("w22a2 " + std::string(label) + ": exe code=" +
                    std::to_string(compiled.code) + " out=" + compiled.out +
                    " err=" + compiled.err);
    }
    const std::size_t dynamic_calls =
        w18_field(compiled.out, " dynamic_calls=");
    const std::size_t dynamic_text =
        w18_field(compiled.out, " dynamic_text=");
    if (dynamic_calls != expect_dynamic_calls ||
        dynamic_text != expect_dynamic_text) {
        remove_directory_tree(directory);
        return fail("w22a2 " + std::string(label) + ": dynamic_calls=" +
                    std::to_string(dynamic_calls) + "/" +
                    std::to_string(dynamic_text) + " expected " +
                    std::to_string(expect_dynamic_calls) + "/" +
                    std::to_string(expect_dynamic_text));
    }

    int exit_code = -1;
    std::string ecxx_out;
    std::string ecxx_err;
    const auto run_start = BenchClock::now();
    if (auto status = w22a2_run_capture(exe_path, trace, exit_code, ecxx_out,
                                        ecxx_err);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const double startup_ms = elapsed_ms(run_start, BenchClock::now());
    if (exit_code != 0) {
        remove_directory_tree(directory);
        return fail("w22a2 " + std::string(label) + ": ecxx exe exit=" +
                    std::to_string(exit_code) + " stderr=" + ecxx_err);
    }
    if (!expected.empty() && ecxx_out != expected) {
        remove_directory_tree(directory);
        return fail("w22a2 " + std::string(label) + ": stdout " +
                    w18_escape(ecxx_out) + " != " + w18_escape(expected));
    }
    if (ecxx_out.empty()) {
        remove_directory_tree(directory);
        return fail("w22a2 " + std::string(label) + ": stdout 为空");
    }

    // 同一份 .e 用 ECL 普通编译（不带 -s）。
    if (auto status = w22a2_ecl_compile(e_path, ecl_exe); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    int ecl_exit = -1;
    std::string ecl_out;
    std::string ecl_err;
    if (auto status =
            w22a2_run_capture(ecl_exe, false, ecl_exit, ecl_out, ecl_err);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    if (ecl_exit != 0 || ecl_out != ecxx_out) {
        remove_directory_tree(directory);
        return fail("w22a2 " + std::string(label) + ": ecxx=" +
                    w18_escape(ecxx_out) + " ECL=" + w18_escape(ecl_out) +
                    " ecl_exit=" + std::to_string(ecl_exit));
    }
    ++g_w22a2_stats.ecl_compared;

    g_w22a2_stats.dynamic_calls += dynamic_calls;
    g_w22a2_stats.text_calls += dynamic_text;
    g_w22a2_stats.cases += 1;
    if (notify_case) {
        g_w22a2_stats.notify_alloc +=
            w22a2_count(ecxx_err, "W22A2:notify msg=2024");
        g_w22a2_stats.notify_free +=
            w22a2_count(ecxx_err, "W22A2:notify msg=2025");
        if (g_w22a2_stats.notify_alloc == 0 ||
            g_w22a2_stats.notify_free == 0) {
            remove_directory_tree(directory);
            return fail("w22a2 " + std::string(label) +
                        ": notify 2024/2025 未观察到: " + ecxx_err);
        }
        const std::string marker = "W22A2:first_call_ticks=";
        const std::size_t position = ecxx_err.find(marker);
        if (position != std::string::npos) {
            const char* begin =
                ecxx_err.c_str() + position + marker.size();
            char* end = nullptr;
            const unsigned long ticks = std::strtoul(begin, &end, 10);
            unsigned long frequency = 1;
            if (end != nullptr) {
                const std::string freq_marker = " freq=";
                const std::size_t freq_position =
                    ecxx_err.find(freq_marker,
                                  static_cast<std::size_t>(end -
                                                           ecxx_err.c_str()));
                if (freq_position != std::string::npos) {
                    frequency = std::strtoul(
                        ecxx_err.c_str() + freq_position +
                            freq_marker.size(),
                        nullptr, 10);
                }
            }
            if (frequency == 0) frequency = 1;
            const std::size_t micros = static_cast<std::size_t>(
                static_cast<double>(ticks) * 1000000.0 /
                static_cast<double>(frequency));
            if (micros > g_w22a2_stats.max_first_call_us) {
                g_w22a2_stats.max_first_call_us = micros;
            }
        }
    }
    if (startup_ms > g_w22a2_stats.max_startup_ms) {
        g_w22a2_stats.max_startup_ms = startup_ms;
    }
    stdout_summary = w18_escape(ecxx_out);
    remove_directory_tree(directory);
    return {};
}

Status test_w22a2_int_return() {
    const std::string body =
        "    n ＝ 火箭_缓冲_取条数 ()\n"
        "    标准输出 (, 到文本 (n))\n";
    // 批 86（C86-1）：默认 LinkImage 下库命令走 MCallLibCmd，不再计入
    // COFF dynamic_calls/dynamic_text。
    if (auto status = w22a2_run_case("w22a2_int", body, "0", false, 1, 0,
                                     false, g_w22a2_stats.int_stdout);
        !status.ok()) {
        return status;
    }
    return {};
}

Status test_w22a2_text_return() {
    const std::string body =
        "    t ＝ 火箭_文本_去重复文本 (“a,b,a,b”, “,”)\n"
        "    标准输出 (, t)\n";
    if (auto status = w22a2_run_case("w22a2_text", body, "a,b", false, 1, 1,
                                     false, g_w22a2_stats.text_stdout);
        !status.ok()) {
        return status;
    }
    return {};
}

Status test_w22a2_notify_alloc() {
    const std::string body =
        "    t ＝ 火箭_系统_取版本 ()\n"
        "    标准输出 (, t)\n";
    // LinkImage 默认路径不再有 ecxx_dyn_* 桩，ECXX_DYN_TRACE 的
    // notify 2024/2025 采样只属于 COFF；这里只对拍 stdout/启动预算。
    if (auto status = w22a2_run_case("w22a2_notify", body, "", true, 1, 1,
                                     false, g_w22a2_stats.notify_stdout);
        !status.ok()) {
        return status;
    }
    if (g_w22a2_stats.max_first_call_us >= 5000) {
        return fail("w22a2: 首次动态命令解析 " +
                    std::to_string(g_w22a2_stats.max_first_call_us) +
                    "us >= 5ms");
    }
    // 预算 200ms；CPU 争用下放宽到 2 倍，实际值见 W22A2:OK startup_max。
    if (g_w22a2_stats.max_startup_ms >= 400.0) {
        return fail("w22a2: 动态 exe 启动 " +
                    std::to_string(g_w22a2_stats.max_startup_ms) +
                    "ms >= 400ms (budget 400ms)");
    }
    return {};
}

// ---------- W19：控制流（如果/如果真/判断/四种循环/跳出/到循环尾） ----------
constexpr TestCase kW22A2Tests[] = {
    {"int_return", TestGroup::kCodegen, &test_w22a2_int_return, true},
    {"text_return", TestGroup::kCodegen, &test_w22a2_text_return, true},
    {"notify_alloc", TestGroup::kCodegen, &test_w22a2_notify_alloc, true},
};
void RegisterDynamicTests(TestRegistry& registry) {
    registry.add("W22A2", kW22A2Tests);
}

}  // namespace detail
}  // namespace ecxx::cli
