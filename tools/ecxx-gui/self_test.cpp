#include "self_test.h"

#include "command.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ecxxgui {
namespace {

std::string wide_to_utf8(const std::wstring& text) {
    if (text.empty()) return std::string();
    const int needed = WideCharToMultiByte(
        CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0,
        nullptr, nullptr);
    if (needed <= 0) return std::string();
    std::string result(static_cast<std::size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(),
                        static_cast<int>(text.size()), result.data(), needed,
                        nullptr, nullptr);
    return result;
}

bool write_all(HANDLE handle, const std::string& text) {
    std::size_t offset = 0;
    while (offset < text.size()) {
        DWORD written = 0;
        const DWORD chunk = static_cast<DWORD>(text.size() - offset);
        if (WriteFile(handle, text.data() + offset, chunk, &written,
                      nullptr) == 0 ||
            written == 0) {
            return false;
        }
        offset += written;
    }
    return true;
}

// 自测用临时工程目录：%TEMP%\ecxx_gui_t2e_<pid>_<n>，调用方负责清理。
std::wstring create_temp_project_dir() {
    wchar_t temp_path[MAX_PATH] = {};
    const DWORD length = GetTempPathW(MAX_PATH, temp_path);
    if (length == 0 || length >= MAX_PATH) return std::wstring();
    for (unsigned attempt = 0; attempt < 64; ++attempt) {
        const std::wstring dir =
            std::wstring(temp_path) + L"ecxx_gui_t2e_" +
            std::to_wstring(GetCurrentProcessId()) + L"_" +
            std::to_wstring(attempt);
        if (CreateDirectoryW(dir.c_str(), nullptr) != 0) return dir;
    }
    return std::wstring();
}

bool write_utf8_file(const std::wstring& path, const std::string& bytes) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool ok =
        WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()),
                  &written, nullptr) != 0 &&
        written == bytes.size();
    CloseHandle(file);
    return ok;
}

// GUI 子系统没有控制台；优先用继承的 stdout（自动化管道），其次附加
// 父控制台，最后退回 OutputDebugString。
void emit_output(const std::wstring& text) {
    const std::string utf8 = wide_to_utf8(text);
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out != nullptr && out != INVALID_HANDLE_VALUE &&
        write_all(out, utf8)) {
        return;
    }
    if (AttachConsole(ATTACH_PARENT_PROCESS) != 0) {
        HANDLE console = CreateFileW(L"CONOUT$", GENERIC_WRITE,
                                     FILE_SHARE_WRITE, nullptr,
                                     OPEN_EXISTING, 0, nullptr);
        if (console != INVALID_HANDLE_VALUE) {
            write_all(console, utf8);
            CloseHandle(console);
            return;
        }
    }
    OutputDebugStringW(text.c_str());
}

std::wstring quote_for_detail(const std::wstring& value) {
    return L"\"" + value + L"\"";
}

struct TestRunner {
    int passed = 0;
    int failed = 0;
    std::wstring log;

    void pass(const std::wstring& name) {
        ++passed;
        log += L"[PASS] ";
        log += name;
        log += L"\r\n";
    }

    void fail(const std::wstring& name, const std::wstring& detail) {
        ++failed;
        log += L"[FAIL] ";
        log += name;
        if (!detail.empty()) {
            log += L" — ";
            log += detail;
        }
        log += L"\r\n";
    }

    void expect_true(bool condition, const std::wstring& name,
                     const std::wstring& detail = std::wstring()) {
        if (condition) {
            pass(name);
        } else {
            fail(name, detail);
        }
    }

    void expect_eq(const std::wstring& actual, const std::wstring& expected,
                   const std::wstring& name) {
        if (actual == expected) {
            pass(name);
        } else {
            fail(name, L"期望 " + quote_for_detail(expected) + L"，实际 " +
                           quote_for_detail(actual));
        }
    }

    void expect_kind(TargetKind actual, TargetKind expected,
                     const std::wstring& name) {
        if (actual == expected) {
            pass(name);
        } else {
            fail(name, L"目标类型不符（期望枚举值 " +
                           std::to_wstring(static_cast<int>(expected)) +
                           L"，实际 " +
                           std::to_wstring(static_cast<int>(actual)) + L"）");
        }
    }
};

void test_target_classification(TestRunner& runner) {
    runner.expect_kind(
        classify_kind(L"C:\\work\\hello.e", true, false),
        TargetKind::EFile, L"目标判定：.e 文件");
    runner.expect_kind(
        classify_kind(L"C:\\work\\HELLO.E", true, false),
        TargetKind::EFile, L"目标判定：.E 大小写不敏感");
    runner.expect_kind(
        classify_kind(L"C:\\work\\工程", true, true),
        TargetKind::Directory, L"目标判定：目录");
    runner.expect_kind(
        classify_kind(L"C:\\work\\mod.ec", true, false),
        TargetKind::EcFile, L"目标判定：.ec 文件");
    runner.expect_kind(
        classify_kind(L"C:\\work\\note.txt", true, false),
        TargetKind::OtherFile, L"目标判定：错误扩展名");
    runner.expect_kind(
        classify_kind(L"C:\\work\\missing.e", false, false),
        TargetKind::Missing, L"目标判定：路径不存在");

    const TargetInfo file = make_target_info(
        L"C:\\work\\我的 工程\\hello.e", TargetKind::EFile);
    runner.expect_eq(file.name, L"hello.e", L"目标信息：文件名");
    runner.expect_eq(file.stem, L"hello", L"目标信息：文件词干");
    runner.expect_eq(file.parent, L"C:\\work\\我的 工程",
                     L"目标信息：父目录（中文/空格）");
    runner.expect_eq(file.path, L"C:\\work\\我的 工程\\hello.e",
                     L"目标信息：绝对路径");

    const TargetInfo dir = make_target_info(
        L"D:\\代码\\演示 工程\\", TargetKind::Directory);
    runner.expect_eq(dir.name, L"演示 工程",
                     L"目标信息：目录名（容忍尾部斜杠）");
    runner.expect_eq(dir.stem, L"演示 工程", L"目标信息：目录词干=目录名");
    runner.expect_eq(dir.parent, L"D:\\代码",
                     L"目标信息：目录父路径");

    runner.expect_true(is_e_file_name(L"C:\\a\\b.E"),
                       L"扩展名：.E 判定为 .e");
    runner.expect_true(!is_e_file_name(L"C:\\a\\b.ec"),
                       L"扩展名：.ec 不是 .e");
    runner.expect_true(is_ec_file_name(L"C:\\a\\b.EC"),
                       L"扩展名：.EC 判定为 .ec");
}

void test_default_outputs(TestRunner& runner) {
    runner.expect_eq(default_e2t_output(L"C:\\work\\我的 工程\\hello.e"),
                     L"C:\\work\\我的 工程\\hello.txt",
                     L"e2t 默认输出（中文/空格）");
    runner.expect_eq(default_t2e_output(L"D:\\代码\\演示 工程"),
                     L"D:\\代码\\演示 工程.e",
                     L"t2e 默认输出到父目录（中文/空格）");
    runner.expect_eq(default_t2e_output(L"D:\\代码\\演示 工程\\"),
                     L"D:\\代码\\演示 工程.e",
                     L"t2e 默认输出到父目录（尾斜杠）");
    runner.expect_eq(default_t2e_output(L"C:\\a\\b\\项目"),
                     L"C:\\a\\b\\项目.e",
                     L"t2e 默认输出：多级父目录");
    runner.expect_eq(default_t2e_output(L"D:\\工程"),
                     L"D:\\工程.e",
                     L"t2e 默认输出：驱动根下一级");
    runner.expect_eq(default_t2e_output(L"D:\\"),
                     L"D:\\project.e",
                     L"t2e 默认输出：工程目录是驱动器根的兜底");

    runner.expect_eq(
        compile_output_path(L"C:\\work\\hello.e", false,
                            CompileKind::Exe),
        L"C:\\work\\hello.exe", L"编译默认输出：EXE");
    runner.expect_eq(
        compile_output_path(L"C:\\work\\hello.e", false,
                            CompileKind::Dll),
        L"C:\\work\\hello.dll", L"编译默认输出：DLL");
    runner.expect_eq(
        compile_output_path(L"C:\\work\\hello.e", false,
                            CompileKind::Ec),
        L"C:\\work\\hello.ec", L"编译默认输出：EC");
    runner.expect_eq(
        compile_output_path(L"C:\\work\\模块.ec", false,
                            CompileKind::Epk),
        L"C:\\work\\模块.epk", L"编译默认输出：EPK（.ec 输入）");
    runner.expect_eq(
        compile_output_path(L"D:\\代码\\演示 工程", true,
                            CompileKind::Exe),
        L"D:\\代码\\演示 工程.exe",
        L"编译默认输出：目录输入 EXE 写到上层目录");
    runner.expect_eq(
        compile_output_path(L"D:\\代码\\演示 工程\\", true,
                            CompileKind::Epk),
        L"D:\\代码\\演示 工程.epk",
        L"编译默认输出：目录输入 EPK 写到上层目录");
    runner.expect_eq(
        compile_output_path(L"D:\\", true, CompileKind::Exe),
        L"D:\\output.exe",
        L"编译默认输出：驱动器根内兜底");

    // 文本工程：目录名/词干以 .txt 结尾时去掉后缀再拼扩展，
    // 避免产出 `<名>.txt.exe`（应用会按 exe 名拒绝启动）。
    runner.expect_eq(
        compile_output_path(L"D:\\代码\\接单系统 - 报文版 - 模块化.txt", true,
                            CompileKind::Exe),
        L"D:\\代码\\接单系统 - 报文版 - 模块化.exe",
        L"编译默认输出：文本工程目录去掉 .txt 后缀");
    runner.expect_eq(
        compile_output_path(L"D:\\代码\\接单系统 - 报文版 - 模块化.TXT\\", true,
                            CompileKind::Dll),
        L"D:\\代码\\接单系统 - 报文版 - 模块化.dll",
        L"编译默认输出：目录 .txt 后缀大小写不敏感且容忍尾斜杠");
    runner.expect_eq(
        compile_output_path(
            L"D:\\代码\\接单系统 - 报文版 - 模块化.txt.e", false,
            CompileKind::Exe),
        L"D:\\代码\\接单系统 - 报文版 - 模块化.exe",
        L"编译默认输出：.txt.e 输入去掉词干末尾 .txt");
    runner.expect_eq(
        compile_output_path(L"C:\\work\\demo.TXT.E", false, CompileKind::Exe),
        L"C:\\work\\demo.exe",
        L"编译默认输出：.TXT.E 输入大小写不敏感");

    runner.expect_eq(parent_directory(L"C:\\a\\b.e"), L"C:\\a",
                     L"路径工具：父目录");
    runner.expect_eq(parent_directory(L"C:\\a"), L"C:\\",
                     L"路径工具：根下父目录");
    runner.expect_eq(file_name(L"C:\\a\\b.e"), L"b.e",
                     L"路径工具：文件名");
    runner.expect_eq(file_stem(L"C:\\a\\b.c.e"), L"b.c",
                     L"路径工具：词干取最后一个扩展名");
    runner.expect_eq(path_join(L"C:\\a\\", L"b"), L"C:\\a\\b",
                     L"路径工具：拼接不重复斜杠");
}

void test_t2e_unique_outputs(TestRunner& runner) {
    std::set<std::wstring> existing;
    const auto exists = [&existing](const std::wstring& path) {
        return existing.count(path) != 0;
    };
    const std::wstring base = L"D:\\代码\\演示 工程.e";

    const T2eOutputChoice free_name = choose_t2e_output(base, exists);
    runner.expect_eq(free_name.path, base,
                     L"t2e 副本：目标不存在时用原名");
    runner.expect_true(free_name.suffix == 0 && !free_name.limit_hit,
                       L"t2e 副本：原名序号为 0");

    existing.insert(base);
    const T2eOutputChoice first = choose_t2e_output(base, exists);
    runner.expect_eq(first.path, L"D:\\代码\\演示 工程(1).e",
                     L"t2e 副本：目标存在时改用 (1)（中文/空格）");
    runner.expect_true(first.suffix == 1, L"t2e 副本：序号为 1");

    existing.insert(first.path);
    const T2eOutputChoice second = choose_t2e_output(base, exists);
    runner.expect_eq(second.path, L"D:\\代码\\演示 工程(2).e",
                     L"t2e 副本：再存在时改用 (2)");
    runner.expect_true(second.suffix == 2, L"t2e 副本：序号为 2");

    // 父目录规则 + 尾斜杠叠加：工程目录输出到上一层，副本仍在同一父目录。
    const std::wstring trailing_base =
        default_t2e_output(L"C:\\工作 目录\\项目 名\\");
    runner.expect_eq(trailing_base, L"C:\\工作 目录\\项目 名.e",
                     L"t2e 副本：父目录 + 尾斜杠基础名");
    existing.insert(trailing_base);
    const T2eOutputChoice trailing =
        choose_t2e_output(trailing_base, exists);
    runner.expect_eq(trailing.path, L"C:\\工作 目录\\项目 名(1).e",
                     L"t2e 副本：父目录下的中文/空格副本名");

    // 上限保护：max_suffix 内全部存在时返回空并标记 limit_hit。
    std::set<std::wstring> full;
    const std::wstring limit_base = L"C:\\limit\\app.e";
    full.insert(limit_base);
    full.insert(L"C:\\limit\\app(1).e");
    full.insert(L"C:\\limit\\app(2).e");
    full.insert(L"C:\\limit\\app(3).e");
    const auto full_exists = [&full](const std::wstring& path) {
        return full.count(path) != 0;
    };
    const T2eOutputChoice limited =
        choose_t2e_output(limit_base, full_exists, 3);
    runner.expect_true(limited.path.empty() && limited.limit_hit,
                       L"t2e 副本：达到上限时返回空并标记 limit_hit");
}

void test_quoting(TestRunner& runner) {
    runner.expect_eq(quote_argument(L"plain"), L"plain",
                     L"引号：无需引用的参数");
    runner.expect_eq(quote_argument(L""), L"\"\"", L"引号：空参数");
    runner.expect_eq(quote_argument(L"C:\\a b\\c.e"),
                     L"\"C:\\a b\\c.e\"", L"引号：含空格路径");
    runner.expect_eq(quote_argument(L"a\"b"), L"\"a\\\"b\"",
                     L"引号：内部引号转义");
    runner.expect_eq(quote_argument(L"C:\\my dir\\"),
                     L"\"C:\\my dir\\\\\"",
                     L"引号：尾部反斜杠加倍");

    const std::vector<std::wstring> args = {
        L"e2t", L"C:\\work\\我的 工程\\hello.e",
        L"C:\\work\\我的 工程\\hello.txt"};
    runner.expect_eq(
        build_command_line(L"C:\\tools\\ecxx.exe", args),
        L"C:\\tools\\ecxx.exe e2t \"C:\\work\\我的 工程\\hello.e\" "
        L"\"C:\\work\\我的 工程\\hello.txt\"",
        L"命令行：e2t 完整拼装");
}

void test_plans(TestRunner& runner) {
    const std::wstring ecxx = L"C:\\tools\\ecxx.exe";
    const TargetInfo e_file = make_target_info(
        L"C:\\work\\我的 工程\\hello.e", TargetKind::EFile);
    const TargetInfo project = make_target_info(
        L"C:\\work\\我的 工程", TargetKind::Directory);
    const TargetInfo ec_file = make_target_info(
        L"C:\\work\\mod.ec", TargetKind::EcFile);
    const TargetInfo other = make_target_info(
        L"C:\\work\\note.txt", TargetKind::OtherFile);

    const CommandPlan e2t = make_e2t_plan(ecxx, e_file);
    runner.expect_true(e2t.ok, L"计划：e2t 接受 .e 文件", e2t.error);
    if (e2t.ok) {
        runner.expect_eq(e2t.args[0], L"e2t", L"计划：e2t 子命令");
        runner.expect_eq(e2t.args[1], L"--clean",
                         L"计划：e2t 默认清空输出目录");
        runner.expect_eq(e2t.args[2], e_file.path,
                         L"计划：e2t 输入路径");
        runner.expect_eq(e2t.output_path,
                         L"C:\\work\\我的 工程\\hello.txt",
                         L"计划：e2t 输出目录");
        runner.expect_true(
            e2t.command_line.find(L"\"C:\\work\\我的 工程\\hello.e\"") !=
                std::wstring::npos,
            L"计划：e2t 命令行含加引号路径");
    }
    const CommandPlan e2t_bad = make_e2t_plan(ecxx, project);
    runner.expect_true(!e2t_bad.ok, L"计划：e2t 拒绝目录");

    const CommandPlan t2e = make_t2e_plan(ecxx, project);
    runner.expect_true(t2e.ok, L"计划：t2e 接受目录", t2e.error);
    if (t2e.ok) {
        runner.expect_eq(t2e.args[0], L"t2e", L"计划：t2e 子命令");
        runner.expect_eq(t2e.output_path, L"C:\\work\\我的 工程.e",
                         L"计划：t2e 输出到父目录");
        runner.expect_eq(t2e.args[2], L"C:\\work\\我的 工程.e",
                         L"计划：t2e 命令行输出参数");
    }
    const CommandPlan t2e_bad = make_t2e_plan(ecxx, e_file);
    runner.expect_true(!t2e_bad.ok, L"计划：t2e 拒绝 .e 文件");

    // GUI 同等计划：文本工程输入（目录 / .txt.e）的输出名不得保留 .txt。
    const TargetInfo text_dir = make_target_info(
        L"C:\\work\\接单系统 - 报文版 - 模块化.txt",
        TargetKind::Directory);
    const CommandPlan text_dir_exe =
        make_compile_plan(ecxx, text_dir, CompileKind::Exe);
    runner.expect_true(text_dir_exe.ok, L"计划：文本工程目录 EXE 可构建",
                       text_dir_exe.error);
    if (text_dir_exe.ok) {
        runner.expect_eq(text_dir_exe.output_path,
                         L"C:\\work\\接单系统 - 报文版 - 模块化.exe",
                         L"计划：文本工程目录输出名去掉 .txt");
        runner.expect_eq(text_dir_exe.args[2],
                         L"C:\\work\\接单系统 - 报文版 - 模块化.exe",
                         L"计划：文本工程目录命令行输出参数去掉 .txt");
    }
    const TargetInfo text_e_file = make_target_info(
        L"C:\\work\\接单系统 - 报文版 - 模块化.txt.e",
        TargetKind::EFile);
    const CommandPlan text_e_exe =
        make_compile_plan(ecxx, text_e_file, CompileKind::Exe);
    runner.expect_true(text_e_exe.ok, L"计划：.txt.e 文件 EXE 可构建",
                       text_e_exe.error);
    if (text_e_exe.ok) {
        runner.expect_eq(text_e_exe.output_path,
                         L"C:\\work\\接单系统 - 报文版 - 模块化.exe",
                         L"计划：.txt.e 输出名去掉 .txt");
    }

    const CommandPlan exe = make_compile_plan(ecxx, e_file,
                                              CompileKind::Exe);
    runner.expect_true(exe.ok, L"计划：EXE 接受 .e 文件", exe.error);
    if (exe.ok) {
        runner.expect_eq(exe.args[0], L"exe", L"计划：EXE 子命令");
        runner.expect_eq(exe.output_path, L"C:\\work\\我的 工程\\hello.exe",
                         L"计划：EXE 输出路径");
        runner.expect_true(
            std::find(exe.args.begin(), exe.args.end(),
                      L"--debug-build") == exe.args.end(),
            L"计划：EXE 默认不含 --debug-build");
    }

    const CommandPlan exe_debug =
        make_compile_plan(ecxx, e_file, CompileKind::Exe, true);
    runner.expect_true(exe_debug.ok, L"计划：EXE 调试模式可构建",
                       exe_debug.error);
    if (exe_debug.ok) {
        runner.expect_eq(exe_debug.args[0], L"exe",
                         L"计划：EXE 调试子命令");
        runner.expect_eq(exe_debug.args[1], L"--debug-build",
                         L"计划：EXE 调试标志位于子命令后");
    }

    const CommandPlan dll_debug =
        make_compile_plan(ecxx, e_file, CompileKind::Dll, true);
    runner.expect_true(dll_debug.ok, L"计划：DLL 接受 .e 文件",
                       dll_debug.error);
    if (dll_debug.ok) {
        runner.expect_eq(dll_debug.args[0], L"exe",
                         L"计划：DLL 仍用 exe 子命令");
        runner.expect_eq(dll_debug.args[1], L"--debug-build",
                         L"计划：DLL 调试标志位于子命令后");
        runner.expect_eq(dll_debug.output_path,
                         L"C:\\work\\我的 工程\\hello.dll",
                         L"计划：DLL 输出路径");
    }

    // 编译方式：EXE/DLL × 普通/独立/静态。
    const CommandPlan exe_independent = make_compile_plan(
        ecxx, e_file, CompileKind::Exe, false, CompileMode::Independent);
    runner.expect_true(exe_independent.ok, L"计划：EXE 独立编译可构建",
                       exe_independent.error);
    if (exe_independent.ok) {
        runner.expect_eq(exe_independent.args[0], L"exe",
                         L"计划：EXE 独立编译子命令");
        runner.expect_eq(exe_independent.args[1], L"--independent",
                         L"计划：EXE 独立编译标志位置");
        runner.expect_eq(exe_independent.args[2], e_file.path,
                         L"计划：EXE 独立编译输入位置");
    }

    const CommandPlan exe_static = make_compile_plan(
        ecxx, e_file, CompileKind::Exe, false, CompileMode::Static);
    runner.expect_true(exe_static.ok, L"计划：EXE 静态编译可构建",
                       exe_static.error);
    if (exe_static.ok) {
        runner.expect_eq(exe_static.args[1], L"--static",
                         L"计划：EXE 静态编译标志位置");
        runner.expect_eq(exe_static.output_path,
                         L"C:\\work\\我的 工程\\hello.exe",
                         L"计划：EXE 静态编译输出扩展名");
    }

    const CommandPlan dll_normal = make_compile_plan(
        ecxx, e_file, CompileKind::Dll, false, CompileMode::Normal);
    runner.expect_true(dll_normal.ok, L"计划：DLL 普通编译可构建",
                       dll_normal.error);
    if (dll_normal.ok) {
        runner.expect_eq(dll_normal.args[1], e_file.path,
                         L"计划：DLL 普通编译无额外参数");
        runner.expect_eq(dll_normal.output_path,
                         L"C:\\work\\我的 工程\\hello.dll",
                         L"计划：DLL 普通编译输出扩展名");
    }

    const CommandPlan dll_independent = make_compile_plan(
        ecxx, e_file, CompileKind::Dll, false, CompileMode::Independent);
    runner.expect_true(dll_independent.ok, L"计划：DLL 独立编译可构建",
                       dll_independent.error);
    if (dll_independent.ok) {
        runner.expect_eq(dll_independent.args[0], L"exe",
                         L"计划：DLL 独立编译仍用 exe 子命令");
        runner.expect_eq(dll_independent.args[1], L"--independent",
                         L"计划：DLL 独立编译标志位置");
    }

    const CommandPlan dll_static = make_compile_plan(
        ecxx, e_file, CompileKind::Dll, false, CompileMode::Static);
    runner.expect_true(dll_static.ok, L"计划：DLL 静态编译可构建",
                       dll_static.error);
    if (dll_static.ok) {
        runner.expect_eq(dll_static.args[1], L"--static",
                         L"计划：DLL 静态编译标志位置");
        runner.expect_eq(dll_static.output_path,
                         L"C:\\work\\我的 工程\\hello.dll",
                         L"计划：DLL 静态编译输出扩展名");
    }

    // 编译方式与调试模式叠加：方式在前、调试在后。
    const CommandPlan exe_independent_debug = make_compile_plan(
        ecxx, e_file, CompileKind::Exe, true, CompileMode::Independent);
    runner.expect_true(exe_independent_debug.ok,
                       L"计划：独立编译 + 调试可构建",
                       exe_independent_debug.error);
    if (exe_independent_debug.ok) {
        runner.expect_eq(exe_independent_debug.args[1], L"--independent",
                         L"计划：叠加时 --independent 在前");
        runner.expect_eq(exe_independent_debug.args[2], L"--debug-build",
                         L"计划：叠加时 --debug-build 在后");
    }
    // 2026-12-04：静态调试已移除（CLI rc=2），GUI 计划阶段直接拒绝。
    const CommandPlan dll_static_debug = make_compile_plan(
        ecxx, e_file, CompileKind::Dll, true, CompileMode::Static);
    runner.expect_true(!dll_static_debug.ok,
                       L"计划：静态编译 + 调试应拒绝");

    // EC/EPK 忽略编译方式（不得出现 --independent/--static）。
    const CommandPlan ec_static = make_compile_plan(
        ecxx, e_file, CompileKind::Ec, false, CompileMode::Static);
    runner.expect_true(ec_static.ok, L"计划：EC 忽略编译方式仍可构建",
                       ec_static.error);
    if (ec_static.ok) {
        runner.expect_eq(ec_static.args[1], e_file.path,
                         L"计划：EC 忽略 --static");
        runner.expect_true(
            std::find(ec_static.args.begin(), ec_static.args.end(),
                      L"--static") == ec_static.args.end(),
            L"计划：EC 命令行不含 --static");
    }
    const CommandPlan epk_independent_debug = make_compile_plan(
        ecxx, ec_file, CompileKind::Epk, true,
        CompileMode::Independent);
    runner.expect_true(epk_independent_debug.ok,
                       L"计划：EPK 忽略编译方式仍可构建",
                       epk_independent_debug.error);
    if (epk_independent_debug.ok) {
        runner.expect_eq(epk_independent_debug.args[0], L"epk",
                         L"计划：EPK 忽略编译方式子命令");
        runner.expect_eq(epk_independent_debug.args[1], L"--debug-build",
                         L"计划：EPK 忽略 --independent 但保留调试");
        runner.expect_true(
            std::find(epk_independent_debug.args.begin(),
                      epk_independent_debug.args.end(),
                      L"--independent") ==
                epk_independent_debug.args.end(),
            L"计划：EPK 命令行不含 --independent");
    }

    const CommandPlan ec_debug =
        make_compile_plan(ecxx, e_file, CompileKind::Ec, true);
    runner.expect_true(ec_debug.ok, L"计划：EC 接受 .e 文件", ec_debug.error);
    if (ec_debug.ok) {
        runner.expect_eq(ec_debug.args[0], L"ec", L"计划：EC 子命令");
        runner.expect_eq(ec_debug.args[1], L"--debug-build",
                         L"计划：EC 调试模式追加 --debug-build");
    }

    const CommandPlan epk_debug =
        make_compile_plan(ecxx, ec_file, CompileKind::Epk, true);
    runner.expect_true(epk_debug.ok, L"计划：EPK 接受 .ec 文件",
                       epk_debug.error);
    if (epk_debug.ok) {
        runner.expect_eq(epk_debug.args[0], L"epk", L"计划：EPK 子命令");
        runner.expect_eq(epk_debug.args[1], L"--debug-build",
                         L"计划：EPK 调试模式追加 --debug-build");
        runner.expect_eq(epk_debug.output_path, L"C:\\work\\mod.epk",
                         L"计划：EPK 输出路径");
    }
    const CommandPlan epk_dir =
        make_compile_plan(ecxx, project, CompileKind::Epk);
    runner.expect_true(epk_dir.ok, L"计划：EPK 接受工程目录",
                       epk_dir.error);
    if (epk_dir.ok) {
        runner.expect_eq(epk_dir.args[2],
                         L"C:\\work\\我的 工程.epk",
                         L"计划：EPK 目录输出到上层");
    }
    // EPK 接受易模块 .e 文件：程序类型（1000）校验交给 CLI，GUI 只做规划。
    const CommandPlan epk_e =
        make_compile_plan(ecxx, e_file, CompileKind::Epk);
    runner.expect_true(epk_e.ok, L"计划：EPK 接受 .e 文件", epk_e.error);
    if (epk_e.ok) {
        runner.expect_eq(epk_e.args[0], L"epk", L"计划：EPK .e 子命令");
        runner.expect_eq(epk_e.args[1], e_file.path,
                         L"计划：EPK .e 输入路径");
        runner.expect_eq(epk_e.args[2], L"C:\\work\\我的 工程\\hello.epk",
                         L"计划：EPK .e 输出同目录");
        runner.expect_eq(epk_e.output_path,
                         L"C:\\work\\我的 工程\\hello.epk",
                         L"计划：EPK .e 预设输出路径");
        runner.expect_eq(epk_e.working_dir, L"C:\\work\\我的 工程",
                         L"计划：EPK .e 工作目录为父目录");
        runner.expect_true(
            epk_e.command_line.find(
                L"epk \"C:\\work\\我的 工程\\hello.e\" "
                L"\"C:\\work\\我的 工程\\hello.epk\"") !=
                std::wstring::npos,
            L"计划：EPK .e 命令行含 epk 输入/输出");
    }

    const CommandPlan exe_bad =
        make_compile_plan(ecxx, ec_file, CompileKind::Exe);
    runner.expect_true(!exe_bad.ok, L"计划：EXE 拒绝 .ec 文件");
    const CommandPlan compile_bad =
        make_compile_plan(ecxx, other, CompileKind::Exe);
    runner.expect_true(!compile_bad.ok, L"计划：编译拒绝错误扩展名");

    const CommandPlan no_ecxx = make_e2t_plan(L"", e_file);
    runner.expect_true(!no_ecxx.ok && !no_ecxx.error.empty(),
                       L"计划：ecxx 缺失时给出错误说明");
}

void test_test_plans(TestRunner& runner) {
    const std::wstring ecxx = L"C:\\tools\\ecxx.exe";
    const TargetInfo e_file = make_target_info(
        L"C:\\work\\我的 工程\\hello.e", TargetKind::EFile);
    const TargetInfo project = make_target_info(
        L"C:\\work\\我的 工程", TargetKind::Directory);
    const TargetInfo ec_file = make_target_info(
        L"C:\\work\\mod.ec", TargetKind::EcFile);
    const TargetInfo other = make_target_info(
        L"C:\\work\\note.txt", TargetKind::OtherFile);

    const CommandPlan file_plan = make_test_plan(ecxx, e_file);
    runner.expect_true(file_plan.ok, L"测试计划：接受 .e 文件",
                       file_plan.error);
    if (file_plan.ok) {
        runner.expect_true(file_plan.args.size() == 6,
                           L"测试计划：.e 参数个数为 6");
        runner.expect_eq(file_plan.args[0], L"test",
                         L"测试计划：子命令 test");
        runner.expect_eq(file_plan.args[1], L"--timeout",
                         L"测试计划：超时选项 --timeout");
        runner.expect_eq(file_plan.args[2], L"86400",
                         L"测试计划：默认运行到程序退出");
        runner.expect_eq(file_plan.args[3], L"--out",
                         L"测试计划：调试产物 --out");
        runner.expect_eq(file_plan.args[4],
                         L"C:\\work\\我的 工程\\hello_debug.exe",
                         L"测试计划：.e 调试 exe 放 .e 同目录");
        runner.expect_eq(file_plan.args[5], e_file.path,
                         L"测试计划：输入为绝对路径");
        runner.expect_eq(file_plan.working_dir, L"C:\\work\\我的 工程",
                         L"测试计划：工作目录为目标父目录");
        runner.expect_eq(file_plan.output_path,
                         L"C:\\work\\我的 工程\\hello_debug.exe",
                         L"测试计划：.e 预设调试输出路径");
        runner.expect_true(
            file_plan.command_line.find(
                L"test --timeout 86400 --out "
                L"\"C:\\work\\我的 工程\\hello_debug.exe\" "
                L"\"C:\\work\\我的 工程\\hello.e\"") !=
                std::wstring::npos,
            L"测试计划：命令行含子命令/超时/输出/加引号路径");
    }

    const CommandPlan dir_plan = make_test_plan(ecxx, project);
    runner.expect_true(dir_plan.ok, L"测试计划：接受文本工程目录",
                       dir_plan.error);
    if (dir_plan.ok) {
        runner.expect_eq(dir_plan.args[4], L"C:\\work\\我的 工程_debug.exe",
                         L"测试计划：目录调试 exe 放工程目录上一层");
        runner.expect_eq(dir_plan.args[5], project.path,
                         L"测试计划：目录输入为绝对路径");
        runner.expect_eq(dir_plan.working_dir, L"C:\\work",
                         L"测试计划：目录工作目录为其父目录");
        runner.expect_eq(dir_plan.output_path,
                         L"C:\\work\\我的 工程_debug.exe",
                         L"测试计划：目录预设调试输出路径");
    }

    // e2t 产物目录名以 .txt 结尾：产物名去掉 .txt。
    const TargetInfo txt_project = make_target_info(
        L"C:\\work\\hello.txt", TargetKind::Directory);
    const CommandPlan txt_plan = make_test_plan(ecxx, txt_project);
    runner.expect_true(txt_plan.ok, L"测试计划：接受 .txt 文本工程目录",
                       txt_plan.error);
    if (txt_plan.ok) {
        runner.expect_eq(txt_plan.args[4], L"C:\\work\\hello_debug.exe",
                         L"测试计划：调试产物名去掉 .txt");
    }

    const CommandPlan custom =
        make_test_plan(ecxx, e_file, 30);
    runner.expect_true(custom.ok, L"测试计划：自定义超时可构建",
                       custom.error);
    if (custom.ok) {
        runner.expect_eq(custom.args[2], L"30",
                         L"测试计划：自定义超时进入参数");
    }

    const CommandPlan ec_bad = make_test_plan(ecxx, ec_file);
    runner.expect_true(!ec_bad.ok && !ec_bad.error.empty(),
                       L"测试计划：拒绝 .ec 文件");
    const CommandPlan other_bad = make_test_plan(ecxx, other);
    runner.expect_true(!other_bad.ok && !other_bad.error.empty(),
                       L"测试计划：拒绝普通文件");
    const CommandPlan no_ecxx = make_test_plan(L"", e_file);
    runner.expect_true(!no_ecxx.ok && !no_ecxx.error.empty(),
                       L"测试计划：ecxx 缺失时给出错误说明");
}

void test_t2e_program_type(TestRunner& runner) {
    const std::wstring ecxx = L"C:\\tools\\ecxx.exe";
    const TargetInfo project = make_target_info(
        L"C:\\work\\我的 工程", TargetKind::Directory);
    const std::wstring expected_output = L"C:\\work\\我的 工程.e";

    // 纯文本扫描：顶层 "程序类型" 数值，各种取值。
    runner.expect_true(parse_program_type(L"{\"程序类型\":1000}").value_or(-1) ==
                           1000,
                       L"程序类型：1000 易模块");
    runner.expect_true(parse_program_type(L"{\"程序类型\": 0}").value_or(-1) ==
                           0,
                       L"程序类型：0");
    runner.expect_true(parse_program_type(L"{\"程序类型\": 1}").value_or(-1) ==
                           1,
                       L"程序类型：1");
    runner.expect_true(parse_program_type(L"{\"程序类型\": 2}").value_or(-1) ==
                           2,
                       L"程序类型：2");
    runner.expect_true(!parse_program_type(L"{\"名称\":\"x\"}").has_value(),
                       L"程序类型：字段缺失");
    runner.expect_true(
        !parse_program_type(L"{\"程序类型\":\"1000\"}").has_value(),
        L"程序类型：字符串值不识别");
    runner.expect_true(
        !parse_program_type(L"{\"描述\":\"程序类型 1000\"}").has_value(),
        L"程序类型：字符串值中的同名文本不误判");

    // 1000：追加 --module-decls；输入/输出参数位置不变。
    const CommandPlan module_plan = make_t2e_plan(ecxx, project, L"", 1000);
    runner.expect_true(module_plan.ok, L"易模块 t2e 计划可构建",
                       module_plan.error);
    if (module_plan.ok) {
        runner.expect_true(module_plan.args.size() == 4,
                           L"易模块 t2e 参数个数为 4");
        runner.expect_eq(module_plan.args[1], project.path,
                         L"易模块 t2e 输入参数不变");
        runner.expect_eq(module_plan.args[2], expected_output,
                         L"易模块 t2e 输出路径不变");
        runner.expect_eq(module_plan.args[3], L"--module-decls",
                         L"易模块 t2e 追加 --module-decls");
        runner.expect_true(
            module_plan.command_line.find(L" --module-decls") !=
                std::wstring::npos,
            L"易模块 t2e 命令行含 --module-decls");
    }

    // 其它类型/缺失：命令行与输出路径保持原样（不含 --module-decls）。
    const std::wstring original_line =
        build_command_line(ecxx, {L"t2e", project.path, expected_output});
    for (const std::optional<int> type :
         {std::optional<int>(0), std::optional<int>(1),
          std::optional<int>(2), std::optional<int>(999),
          std::optional<int>()}) {
        const CommandPlan plan = make_t2e_plan(ecxx, project, L"", type);
        runner.expect_true(plan.ok, L"非模块 t2e 计划可构建", plan.error);
        if (!plan.ok) continue;
        runner.expect_true(
            std::find(plan.args.begin(), plan.args.end(), L"--module-decls") ==
                plan.args.end(),
            L"非模块 t2e 不含 --module-decls");
        runner.expect_eq(plan.output_path, expected_output,
                         L"非模块 t2e 输出路径不变");
        runner.expect_eq(plan.command_line, original_line,
                         L"非模块 t2e 命令行字节级不变");
    }

    // 文件读取：真实 UTF-8（带 BOM）配置；配置/目录缺失回退。
    const std::wstring temp_dir = create_temp_project_dir();
    runner.expect_true(!temp_dir.empty(), L"程序类型：创建临时工程目录");
    if (!temp_dir.empty()) {
        const std::wstring config_path =
            path_join(temp_dir, kProjectConfigFileName);
        const std::string bom_and_json =
            std::string("\xEF\xBB\xBF") +
            wide_to_utf8(L"{\n    \"程序类型\": 1000,\n"
                         L"    \"名称\": \"演示\"\n}\n");
        runner.expect_true(write_utf8_file(config_path, bom_and_json),
                           L"程序类型：写入临时 配置.config.json");
        runner.expect_true(read_project_program_type(temp_dir).value_or(-1) ==
                               1000,
                           L"程序类型：读取 UTF-8 BOM 配置得到 1000");
        DeleteFileW(config_path.c_str());

        runner.expect_true(!read_project_program_type(temp_dir).has_value(),
                           L"程序类型：配置缺失返回空");
        const TargetInfo temp_target =
            make_target_info(temp_dir, TargetKind::Directory);
        const CommandPlan fallback =
            make_t2e_plan(ecxx, temp_target, L"",
                          read_project_program_type(temp_dir));
        runner.expect_true(
            fallback.ok &&
                std::find(fallback.args.begin(), fallback.args.end(),
                          L"--module-decls") == fallback.args.end(),
            L"程序类型：配置缺失时 t2e 不含 --module-decls");
        RemoveDirectoryW(temp_dir.c_str());
    }

    runner.expect_true(!read_project_program_type(L"").has_value(),
                       L"程序类型：空目录路径返回空");
    runner.expect_true(
        !read_project_program_type(L"C:\\不存在的工程目录").has_value(),
        L"程序类型：目录不存在返回空");
}

void test_ecxx_lookup(TestRunner& runner) {
    const std::vector<std::wstring> split =
        split_path_list(L"C:\\path1;;\"C:\\path 2\";");
    runner.expect_true(split.size() == 2, L"PATH 拆分：忽略空项");
    runner.expect_eq(split[0], L"C:\\path1", L"PATH 拆分：第一项");
    runner.expect_eq(split[1], L"C:\\path 2", L"PATH 拆分：去引号/空格");

    std::set<std::wstring> existing;
    const auto exists = [&existing](const std::wstring& path) {
        return existing.count(make_absolute(path)) != 0;
    };
    const std::wstring exe_dir = L"C:\\模拟\\工具\\深层";
    const std::wstring dev_ecxx = make_absolute(L"C:\\模拟\\build\\ecxx.exe");
    const std::wstring local_ecxx =
        make_absolute(L"C:\\模拟\\工具\\深层\\ecxx.exe");
    const std::wstring path1_ecxx = make_absolute(L"C:\\模拟\\path1\\ecxx.exe");
    const std::wstring path2_ecxx = make_absolute(L"C:\\模拟\\path2\\ecxx.exe");
    const std::wstring path_env = L"C:\\模拟\\path1;C:\\模拟\\path2";

    existing.insert(dev_ecxx);
    runner.expect_eq(locate_ecxx_with(exe_dir, L"", exists), dev_ecxx,
                     L"ecxx 定位：优先开发树 ..\\..\\build");

    existing.insert(local_ecxx);
    runner.expect_eq(locate_ecxx_with(exe_dir, path_env, exists), local_ecxx,
                     L"ecxx 定位：同目录优先于 PATH");

    existing.erase(local_ecxx);
    existing.erase(dev_ecxx);
    existing.insert(path1_ecxx);
    existing.insert(path2_ecxx);
    runner.expect_eq(locate_ecxx_with(exe_dir, path_env, exists),
                     path1_ecxx, L"ecxx 定位：PATH 顺序取第一项");

    existing.erase(path1_ecxx);
    runner.expect_eq(locate_ecxx_with(exe_dir, path_env, exists),
                     path2_ecxx, L"ecxx 定位：PATH 回退第二项");

    existing.erase(path2_ecxx);
    runner.expect_eq(locate_ecxx_with(exe_dir, path_env, exists),
                     std::wstring(), L"ecxx 定位：找不到返回空");
}

}  // namespace

int run_self_test() {
    TestRunner runner;
    test_target_classification(runner);
    test_default_outputs(runner);
    test_t2e_unique_outputs(runner);
    test_quoting(runner);
    test_plans(runner);
    test_test_plans(runner);
    test_t2e_program_type(runner);
    test_ecxx_lookup(runner);

    runner.log += L"self-test: " + std::to_wstring(runner.passed) +
                  L" passed, " + std::to_wstring(runner.failed) +
                  L" failed\r\n";
    emit_output(runner.log);
    return runner.failed == 0 ? 0 : 1;
}

}  // namespace ecxxgui
