// ecxx — `run` / `debug`：一键调试编译 + 子进程运行（超时/捕获/编码）。
//
// 语义：总是按 `--debug-build` 统一生成 CUI exe（复用 exe_command_impl），
// 然后用 Win32 CreateProcess 启动，重定向 stdout/stderr 到临时文件；
// 默认 8s 超时，超时用 Job Object 杀进程树并 rc=124。子进程输出按
// 系统 ANSI（默认 GBK）转 UTF-8 后写到 ecxx 的 stdout/stderr。
#include "cli/cli_internal.h"

#include "common/encoding.h"
#include "common/file_io.h"
#include "common/json.h"

#include <windows.h>

#include <chrono>
#include <cstdint>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::cli {
namespace {

enum class RunEncoding { kAuto, kUtf8, kGbk };

int run_usage_error(std::ostream& err, std::string_view message) {
    err << kProgramName << ": run: " << message << "\n"
        << "用法: " << kProgramName
        << " run <file.e|project_dir> [--out <exe>] [--timeout <秒>] "
           "[--json] [--quiet] [--encoding utf8|gbk|auto] [-- 程序参数...]\n";
    return 2;
}

bool parse_uint(std::string_view text, unsigned& value) {
    if (text.empty()) return false;
    unsigned parsed = 0;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') return false;
        parsed = parsed * 10u + static_cast<unsigned>(ch - '0');
        if (parsed > 86400u) return false;
    }
    value = parsed;
    return true;
}

std::wstring quote_windows_arg(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\"") == std::wstring::npos) {
        return arg;
    }
    std::wstring out = L"\"";
    std::size_t backslashes = 0;
    for (const wchar_t ch : arg) {
        if (ch == L'\\') {
            ++backslashes;
            out.push_back(ch);
        } else if (ch == L'"') {
            out.append(backslashes + 1, L'\\');
            out.push_back(L'"');
            backslashes = 0;
        } else {
            out.append(backslashes, L'\\');
            backslashes = 0;
            out.push_back(ch);
        }
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

std::string project_config_name(const std::string& project_dir) {
    const std::string config_path =
        common::path_join(project_dir, "配置.config.json");
    auto bytes = common::read_all(config_path);
    if (bytes.ok()) {
        const std::string_view text(
            reinterpret_cast<const char*>(bytes.value().data()),
            bytes.value().size());
        auto parsed = common::json::parse(text);
        if (parsed.ok()) {
            if (const common::json::Value* name = parsed.value().find("名称");
                name != nullptr && name->is_string()) {
                const std::string value = name->as_string();
                if (!value.empty()) return value;
            }
        }
    }
    const std::string fallback = common::file_name(project_dir);
    return fallback.empty() ? std::string("project") : fallback;
}

std::string default_run_output(const std::string& input) {
    if (path_is_directory(input)) {
        return common::path_join(
            common::path_join(input, "out"),
            project_config_name(input) + "_debug.exe");
    }
    const std::string parent = common::parent_path(input);
    const std::string stem = common::stem(common::file_name(input));
    const std::string name = (stem.empty() ? std::string("program") : stem) +
                             "_debug.exe";
    return parent.empty() ? name : common::path_join(parent, name);
}

bool read_file_bytes(const std::wstring& path, std::string& out) {
    auto utf8 = common::wide_to_utf8(path);
    if (!utf8.ok()) return false;
    auto bytes = common::read_all(utf8.value());
    if (!bytes.ok()) return false;
    out.assign(reinterpret_cast<const char*>(bytes.value().data()),
               bytes.value().size());
    return true;
}

RunEncoding resolve_encoding(RunEncoding encoding) {
    if (encoding == RunEncoding::kAuto) {
        return GetACP() == 65001u ? RunEncoding::kUtf8 : RunEncoding::kGbk;
    }
    return encoding;
}

std::string convert_output(const std::string& bytes, RunEncoding encoding) {
    if (resolve_encoding(encoding) == RunEncoding::kUtf8) return bytes;
    return common::gbk_to_utf8_lossy(bytes);
}

struct ChildRunResult {
    bool started = false;
    bool timed_out = false;
    int exit_code = 0;
    std::string stdout_utf8;
    std::string stderr_utf8;
    std::string error;
    std::uint64_t elapsed_ms = 0;
};

std::wstring make_temp_path() {
    wchar_t temp_dir[1024] = {};
    const DWORD length = GetTempPathW(1024, temp_dir);
    if (length == 0 || length >= 1024) return {};
    wchar_t path[1024] = {};
    if (GetTempFileNameW(temp_dir, L"ecx", 0, path) == 0) return {};
    return std::wstring(path);
}

HANDLE open_inheritable_temp(const std::wstring& path) {
    if (path.empty()) return INVALID_HANDLE_VALUE;
    SECURITY_ATTRIBUTES attributes{};
    attributes.nLength = sizeof(attributes);
    attributes.bInheritHandle = TRUE;
    return CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE, &attributes,
                       OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

// 实时输出：子进程仍写入临时文件（保持原有重定向与继承方式），父进程
// 另开只读句柄按 20ms 轮询增量读取。这样既避免管道缓冲/死锁风险，
// 又能在进程退出前把 stdout/stderr 持续转出。
struct LiveStream {
    std::wstring path;
    HANDLE handle = INVALID_HANDLE_VALUE;
    std::ostream* sink = nullptr;
    std::string pending;      // 尚未到完整字符边界的尾部字节
    std::uint64_t read_pos = 0;
};

HANDLE open_live_read(const std::wstring& path) {
    if (path.empty()) return INVALID_HANDLE_VALUE;
    return CreateFileW(path.c_str(), GENERIC_READ,
                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                       nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
}

// 读取新增字节并按完整字符边界转换写出。final=true 时把残余尾部按
// lossy 转换一并输出（GBK 悬挂 lead 会变成 U+FFFD）。
void drain_live_stream(LiveStream& stream, RunEncoding effective, bool final) {
    if (stream.sink == nullptr) return;
    if (stream.handle == INVALID_HANDLE_VALUE) {
        if (!final) return;  // 打不开只读句柄时退化为退出后整块读
        std::string bytes;
        if (!read_file_bytes(stream.path, bytes)) return;
        stream.pending += bytes;
    } else {
        LARGE_INTEGER file_size{};
        if (GetFileSizeEx(stream.handle, &file_size)) {
            const std::uint64_t available =
                file_size.QuadPart > 0
                    ? static_cast<std::uint64_t>(file_size.QuadPart)
                    : 0;
            char buffer[64 * 1024];
            while (stream.read_pos < available) {
                const std::uint64_t remaining = available - stream.read_pos;
                const DWORD want = static_cast<DWORD>(
                    remaining < sizeof(buffer) ? remaining : sizeof(buffer));
                LARGE_INTEGER offset{};
                offset.QuadPart = static_cast<LONGLONG>(stream.read_pos);
                if (!SetFilePointerEx(stream.handle, offset, nullptr,
                                      FILE_BEGIN)) {
                    break;
                }
                DWORD got = 0;
                if (!ReadFile(stream.handle, buffer, want, &got, nullptr) ||
                    got == 0) {
                    break;
                }
                stream.pending.append(buffer, got);
                stream.read_pos += got;
            }
        }
    }
    if (effective == RunEncoding::kUtf8) {
        // 原始 UTF-8 字节直接透传；分块边界不影响最终字节序列。
        if (!stream.pending.empty()) {
            *stream.sink << stream.pending;
            stream.pending.clear();
        }
    } else {
        const std::size_t complete =
            final ? stream.pending.size()
                  : common::gbk_complete_prefix(stream.pending);
        if (complete > 0) {
            *stream.sink << common::gbk_to_utf8_lossy(
                std::string_view(stream.pending.data(), complete));
            stream.pending.erase(0, complete);
        }
    }
    stream.sink->flush();
}

// main() 在启动时会把控制台输出代码页切到 UTF-8（ecxx 自身输出是
// UTF-8）。必须在静态初始化阶段（早于 main）捕获终端原本的代码页，否则
// 这里永远读到 65001，无法判定终端能否直接显示 krnln 的 GBK 字节。
UINT capture_initial_console_output_cp() {
    DWORD mode = 0;
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    const bool out_console =
        out != nullptr && out != INVALID_HANDLE_VALUE &&
        GetConsoleMode(out, &mode) != 0;
    const HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
    const bool err_console =
        err != nullptr && err != INVALID_HANDLE_VALUE &&
        GetConsoleMode(err, &mode) != 0;
    if (!out_console && !err_console) return 0;
    return GetConsoleOutputCP();
}
const UINT g_initial_console_output_cp = capture_initial_console_output_cp();

// 控制台直通判定：句柄确实是控制台（GetConsoleMode 成功），且终端原本的
// 输出代码页不是 UTF-8（否则 krnln 的 GBK 字节会显示成乱码）。
bool is_non_utf8_console(DWORD std_handle_id) {
    HANDLE handle = GetStdHandle(std_handle_id);
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE) return false;
    DWORD mode = 0;
    if (!GetConsoleMode(handle, &mode)) return false;
    return g_initial_console_output_cp != 0 &&
           g_initial_console_output_cp != 65001u;
}

ChildRunResult run_child(const std::string& exe_path,
                         const std::vector<std::string>& program_args,
                         unsigned timeout_seconds, RunEncoding encoding,
                         std::ostream* live_stdout, std::ostream* live_stderr,
                         bool inherit_stdout, bool inherit_stderr) {
    ChildRunResult result;
    const auto started_at = std::chrono::steady_clock::now();
    const auto finish = [&]() {
        result.elapsed_ms = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - started_at)
                .count());
    };

    auto exe_wide = common::utf8_to_wide(exe_path);
    if (!exe_wide.ok()) {
        result.error = "exe 路径转宽字符失败";
        finish();
        return result;
    }
    std::wstring command_line = quote_windows_arg(exe_wide.value());
    for (const std::string& argument : program_args) {
        auto wide = common::utf8_to_wide(argument);
        if (!wide.ok()) {
            result.error = "程序参数转宽字符失败";
            finish();
            return result;
        }
        command_line.push_back(L' ');
        command_line += quote_windows_arg(wide.value());
    }

    // 直通流的句柄必须真的可用，否则退化为临时文件捕获。
    if (inherit_stdout) {
        const HANDLE handle = GetStdHandle(STD_OUTPUT_HANDLE);
        if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
            inherit_stdout = false;
        }
    }
    if (inherit_stderr) {
        const HANDLE handle = GetStdHandle(STD_ERROR_HANDLE);
        if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
            inherit_stderr = false;
        }
    }
    const bool capture_stdout = !inherit_stdout;
    const bool capture_stderr = !inherit_stderr;

    std::wstring stdout_path;
    std::wstring stderr_path;
    HANDLE stdout_file = INVALID_HANDLE_VALUE;
    HANDLE stderr_file = INVALID_HANDLE_VALUE;
    if (capture_stdout) {
        stdout_path = make_temp_path();
        stdout_file = open_inheritable_temp(stdout_path);
    }
    if (capture_stderr) {
        stderr_path = make_temp_path();
        stderr_file = open_inheritable_temp(stderr_path);
    }
    if (stdout_file == INVALID_HANDLE_VALUE &&
        capture_stdout) {
        if (stderr_file != INVALID_HANDLE_VALUE) CloseHandle(stderr_file);
        if (!stdout_path.empty()) DeleteFileW(stdout_path.c_str());
        if (!stderr_path.empty()) DeleteFileW(stderr_path.c_str());
        result.error = "创建输出临时文件失败";
        finish();
        return result;
    }
    if (stderr_file == INVALID_HANDLE_VALUE &&
        capture_stderr) {
        if (stdout_file != INVALID_HANDLE_VALUE) CloseHandle(stdout_file);
        if (!stdout_path.empty()) DeleteFileW(stdout_path.c_str());
        if (!stderr_path.empty()) DeleteFileW(stderr_path.c_str());
        result.error = "创建输出临时文件失败";
        finish();
        return result;
    }

    SECURITY_ATTRIBUTES inheritable{};
    inheritable.nLength = sizeof(inheritable);
    inheritable.bInheritHandle = TRUE;
    HANDLE nul_input = CreateFileW(L"NUL", GENERIC_READ,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE,
                                   &inheritable, OPEN_EXISTING,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput =
        nul_input == INVALID_HANDLE_VALUE ? GetStdHandle(STD_INPUT_HANDLE)
                                          : nul_input;
    startup.hStdOutput = capture_stdout ? stdout_file
                                        : GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = capture_stderr ? stderr_file
                                       : GetStdHandle(STD_ERROR_HANDLE);

    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job != nullptr) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags =
            JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        (void)SetInformationJobObject(job, JobObjectExtendedLimitInformation,
                                      &limits, sizeof(limits));
    }

    PROCESS_INFORMATION process{};
    std::vector<wchar_t> command_buffer(command_line.begin(),
                                        command_line.end());
    command_buffer.push_back(0);
    // 继承控制台句柄时不能加 CREATE_NO_WINDOW，否则子进程会被当成
    // 无窗口进程，控制台直通可能失效。
    DWORD creation_flags = CREATE_SUSPENDED;
    if (!inherit_stdout && !inherit_stderr) {
        creation_flags |= CREATE_NO_WINDOW;
    }
    const BOOL created = CreateProcessW(
        exe_wide.value().c_str(), command_buffer.data(), nullptr, nullptr,
        TRUE, creation_flags, nullptr, nullptr, &startup, &process);
    if (capture_stdout) CloseHandle(stdout_file);
    if (capture_stderr) CloseHandle(stderr_file);
    if (nul_input != INVALID_HANDLE_VALUE) CloseHandle(nul_input);
    if (!created) {
        if (job != nullptr) CloseHandle(job);
        if (!stdout_path.empty()) DeleteFileW(stdout_path.c_str());
        if (!stderr_path.empty()) DeleteFileW(stderr_path.c_str());
        result.error = "CreateProcess 失败（error=" +
                       std::to_string(GetLastError()) + "）";
        finish();
        return result;
    }
    result.started = true;
    bool in_job = false;
    if (job != nullptr) {
        in_job = AssignProcessToJobObject(job, process.hProcess) != 0;
    }
    ResumeThread(process.hThread);
    CloseHandle(process.hThread);

    LiveStream stdout_stream;
    LiveStream stderr_stream;
    // 只有被捕获（写临时文件）的流才需要 drain/转发；直通控制台的流
    // 由子进程直接写出，父进程无需介入。
    stdout_stream.sink = capture_stdout ? live_stdout : nullptr;
    stderr_stream.sink = capture_stderr ? live_stderr : nullptr;
    const bool live_streaming =
        stdout_stream.sink != nullptr || stderr_stream.sink != nullptr;
    DWORD wait = WAIT_FAILED;
    if (!live_streaming) {
        const DWORD timeout_ms = timeout_seconds * 1000u;
        wait = WaitForSingleObject(process.hProcess, timeout_ms);
    } else {
        const RunEncoding effective = resolve_encoding(encoding);
        if (capture_stdout) {
            stdout_stream.path = stdout_path;
            stdout_stream.handle = open_live_read(stdout_path);
        }
        if (capture_stderr) {
            stderr_stream.path = stderr_path;
            stderr_stream.handle = open_live_read(stderr_path);
        }
        const auto deadline =
            started_at + std::chrono::seconds(timeout_seconds);
        for (;;) {
            drain_live_stream(stdout_stream, effective, false);
            drain_live_stream(stderr_stream, effective, false);
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) {
                // 到期时先确认进程是否恰好已退出，避免把正常结束误判为超时。
                wait = WaitForSingleObject(process.hProcess, 0) ==
                               WAIT_OBJECT_0
                           ? WAIT_OBJECT_0
                           : WAIT_TIMEOUT;
                break;
            }
            const auto remaining =
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    deadline - now)
                    .count();
            const DWORD slice =
                remaining <= 0 ? 0
                               : (remaining < 20
                                      ? static_cast<DWORD>(remaining)
                                      : 20);
            const DWORD step = WaitForSingleObject(process.hProcess, slice);
            if (step != WAIT_TIMEOUT) {
                wait = step;
                break;
            }
        }
    }
    if (wait == WAIT_TIMEOUT) {
        result.timed_out = true;
        result.exit_code = 124;
        if (in_job) {
            (void)TerminateJobObject(job, 124);
        } else {
            (void)TerminateProcess(process.hProcess, 124);
        }
        (void)WaitForSingleObject(process.hProcess, 5000);
    } else {
        DWORD exit_code = 0;
        if (GetExitCodeProcess(process.hProcess, &exit_code)) {
            result.exit_code = static_cast<int>(exit_code);
        } else {
            result.exit_code = 125;
        }
    }
    CloseHandle(process.hProcess);
    if (job != nullptr) CloseHandle(job);

    if (live_streaming) {
        // 进程已退出/被杀，最后读尽临时文件；GBK 残余尾部按 lossy 写出。
        const RunEncoding effective = resolve_encoding(encoding);
        drain_live_stream(stdout_stream, effective, true);
        drain_live_stream(stderr_stream, effective, true);
        if (stdout_stream.handle != INVALID_HANDLE_VALUE) {
            CloseHandle(stdout_stream.handle);
        }
        if (stderr_stream.handle != INVALID_HANDLE_VALUE) {
            CloseHandle(stderr_stream.handle);
        }
    } else {
        // 仅读取被捕获的流；直通控制台的流没有可捕获内容。
        std::string stdout_bytes;
        std::string stderr_bytes;
        if (capture_stdout) {
            (void)read_file_bytes(stdout_path, stdout_bytes);
        }
        if (capture_stderr) {
            (void)read_file_bytes(stderr_path, stderr_bytes);
        }
        result.stdout_utf8 = convert_output(stdout_bytes, encoding);
        result.stderr_utf8 = convert_output(stderr_bytes, encoding);
    }
    if (!stdout_path.empty()) DeleteFileW(stdout_path.c_str());
    if (!stderr_path.empty()) DeleteFileW(stderr_path.c_str());
    finish();
    return result;
}

}  // namespace

int run_command(CommandContext& context) {
    const auto command_start = std::chrono::steady_clock::now();
    bool json_output = false;
    bool quiet = false;
    bool after_separator = false;
    unsigned timeout_seconds = 8;
    RunEncoding encoding = RunEncoding::kAuto;
    std::string input;
    std::string output_override;
    std::string label = "run";
    std::vector<std::string> program_args;

    for (std::size_t i = 0; i < context.args.size(); ++i) {
        const std::string_view argument = context.args[i];
        if (after_separator) {
            program_args.emplace_back(argument);
            continue;
        }
        if (argument == "--") {
            after_separator = true;
        } else if (argument == "--json") {
            json_output = true;
        } else if (argument == "--quiet") {
            quiet = true;
        } else if (argument == "--label") {
            // 内部选项（不写进 help）：诊断前缀名，test 用 "test"。
            if (i + 1 >= context.args.size()) {
                return run_usage_error(context.err, "--label 需要名称");
            }
            label = std::string(context.args[++i]);
        } else if (argument.rfind("--label=", 0) == 0) {
            label = std::string(argument.substr(8));
        } else if (argument == "--debug-build") {
            // 兼容显式写法；run 固定 debug。
        } else if (argument == "--static") {
            return run_usage_error(
                context.err,
                "--static 不适用于 run（run 固定 --debug-build）");
        } else if (argument == "--out") {
            if (i + 1 >= context.args.size()) {
                return run_usage_error(context.err, "--out 需要路径");
            }
            output_override = std::string(context.args[++i]);
        } else if (argument.rfind("--out=", 0) == 0) {
            output_override = std::string(argument.substr(6));
        } else if (argument == "--timeout") {
            if (i + 1 >= context.args.size() ||
                !parse_uint(context.args[++i], timeout_seconds)) {
                return run_usage_error(context.err,
                                       "--timeout 需要非负整数秒");
            }
        } else if (argument.rfind("--timeout=", 0) == 0) {
            if (!parse_uint(argument.substr(10), timeout_seconds)) {
                return run_usage_error(context.err,
                                       "--timeout 需要非负整数秒");
            }
        } else if (argument == "--encoding") {
            if (i + 1 >= context.args.size()) {
                return run_usage_error(
                    context.err, "--encoding 需要 utf8|gbk|auto");
            }
            const std::string_view value = context.args[++i];
            if (value == "utf8") {
                encoding = RunEncoding::kUtf8;
            } else if (value == "gbk") {
                encoding = RunEncoding::kGbk;
            } else if (value == "auto") {
                encoding = RunEncoding::kAuto;
            } else {
                return run_usage_error(
                    context.err, "--encoding 需要 utf8|gbk|auto");
            }
        } else if (argument.rfind("--encoding=", 0) == 0) {
            const std::string_view value = argument.substr(11);
            if (value == "utf8") {
                encoding = RunEncoding::kUtf8;
            } else if (value == "gbk") {
                encoding = RunEncoding::kGbk;
            } else if (value == "auto") {
                encoding = RunEncoding::kAuto;
            } else {
                return run_usage_error(
                    context.err, "--encoding 需要 utf8|gbk|auto");
            }
        } else if (!argument.empty() && argument.front() == '-') {
            std::ostringstream message;
            message << "未知选项 \"" << argument << "\"";
            return run_usage_error(context.err, message.str());
        } else if (input.empty()) {
            input = std::string(argument);
        } else {
            return run_usage_error(
                context.err,
                "多余的位置参数；程序参数请放在 `--` 之后");
        }
    }
    if (input.empty()) return run_usage_error(context.err, "缺少输入");
    if (!common::path_exists(input)) {
        return run_usage_error(context.err, "输入不存在: " + input);
    }
    const std::string exe_path =
        output_override.empty() ? default_run_output(input) : output_override;

    // 编译：复用 exe --debug-build（统一 CUI exe）。捕获编译输出，成功时
    // 只保留 stderr（warning）；失败时全部转出。
    std::ostringstream compile_out;
    std::ostringstream compile_err;
    std::vector<std::string> compile_args{"--debug-build", input, exe_path};
    std::vector<std::string_view> compile_views;
    compile_views.reserve(compile_args.size());
    for (const std::string& argument : compile_args) {
        compile_views.emplace_back(argument);
    }
    CommandContext compile_context{"exe", compile_views, compile_out,
                                   compile_err};
    const int compile_code = exe_command_impl(compile_context);
    const std::string compile_stdout = compile_out.str();
    const std::string compile_stderr = compile_err.str();
    const bool compiled = compile_code == 0 && common::path_exists(exe_path);

    if (!compiled) {
        if (!json_output) {
            context.out << compile_stdout;
            context.err << compile_stderr;
        }
        const std::uint64_t elapsed_ms = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - command_start)
                .count());
        if (json_output) {
            using common::json::Value;
            Value root = Value::object();
            root.set("schema", Value::string("ecxx-run/1"));
            root.set("ok", Value::boolean(false));
            Value compile = Value::object();
            compile.set("exe", Value::string(absolute_path(exe_path)));
            compile.set("debugmap", Value::string(""));
            root.set("compile", std::move(compile));
            root.set("exit_code", Value::integer(compile_code));
            root.set("timed_out", Value::boolean(false));
            root.set("stdout", Value::string(compile_stdout));
            root.set("stderr", Value::string(compile_stderr));
            root.set("elapsed_ms", Value::integer(elapsed_ms));
            context.out << common::json::serialize(root, 2) << "\n";
        }
        return compile_code == 0 ? 3 : compile_code;
    }
    if (!json_output && !compile_stderr.empty()) {
        context.err << compile_stderr;
    }
    if (!json_output && !quiet) {
        context.out << label << ": exe=" << exe_path << "\n";
    }

    // 非 JSON：把子进程 stdout/stderr 实时转发到 ecxx 的输出（约 20ms
    // 延迟）；JSON 仍完整捕获后一次性输出，保证字段逐字节不变。
    //
    // 若某个流本身就是非 UTF-8 控制台且用户未显式指定 --encoding，则让
    // 子进程直接继承该句柄：krnln 静态 CRT 在控制台下是行缓冲，输出真正
    // 实时；否则仍重定向到临时文件由父进程 drain/capture。
    const bool allow_inherit =
        !json_output && encoding == RunEncoding::kAuto;
    const bool inherit_stdout =
        allow_inherit && is_non_utf8_console(STD_OUTPUT_HANDLE);
    const bool inherit_stderr =
        allow_inherit && is_non_utf8_console(STD_ERROR_HANDLE);
    std::ostream* live_stdout =
        (json_output || inherit_stdout) ? nullptr : &context.out;
    std::ostream* live_stderr =
        (json_output || inherit_stderr) ? nullptr : &context.err;
    // 先把 ecxx 自己的输出（编译诊断、label）刷出，保证它们先于子进程
    // 直接写入控制台的输出。
    context.out.flush();
    context.err.flush();
    // main() 已把控制台输出切成 UTF-8；子进程继承同一控制台时，要让
    // krnln 的 GBK 字节按终端原本的代码页解释。仅在确实继承控制台且
    // 原始代码页可用时临时恢复，子进程结束后再切回 UTF-8。
    const UINT saved_output_cp = GetConsoleOutputCP();
    bool child_console_cp = false;
    if ((inherit_stdout || inherit_stderr) &&
        g_initial_console_output_cp != 0 &&
        g_initial_console_output_cp != saved_output_cp) {
        child_console_cp =
            SetConsoleOutputCP(g_initial_console_output_cp) != 0;
    }
    ChildRunResult child =
        run_child(exe_path, program_args, timeout_seconds, encoding,
                  live_stdout, live_stderr, inherit_stdout, inherit_stderr);
    if (child_console_cp) {
        (void)SetConsoleOutputCP(saved_output_cp);
    }
    if (!child.started) {
        if (!json_output) {
            context.err << label << ": 启动失败: " << child.error << "\n";
        }
        const std::uint64_t elapsed_ms = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - command_start)
                .count());
        if (json_output) {
            using common::json::Value;
            Value root = Value::object();
            root.set("schema", Value::string("ecxx-run/1"));
            root.set("ok", Value::boolean(false));
            Value compile = Value::object();
            compile.set("exe", Value::string(absolute_path(exe_path)));
            const std::string debugmap = exe_path + ".ecxxmap.json";
            compile.set("debugmap",
                        Value::string(common::path_exists(debugmap)
                                          ? absolute_path(debugmap)
                                          : std::string()));
            root.set("compile", std::move(compile));
            root.set("exit_code", Value::integer(125));
            root.set("timed_out", Value::boolean(false));
            root.set("stdout", Value::string(""));
            root.set("stderr", Value::string(child.error));
            root.set("elapsed_ms", Value::integer(elapsed_ms));
            context.out << common::json::serialize(root, 2) << "\n";
        }
        return 125;
    }

    if (!json_output && child.timed_out) {
        // 子进程输出已在运行时实时转出，这里只补超时诊断。
        context.err << label << ": timeout after " << timeout_seconds
                    << "s\n";
    }

    const std::uint64_t elapsed_ms = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - command_start)
            .count());
    if (json_output) {
        using common::json::Value;
        Value root = Value::object();
        root.set("schema", Value::string("ecxx-run/1"));
        root.set("ok", Value::boolean(!child.timed_out &&
                                      child.exit_code == 0));
        Value compile = Value::object();
        compile.set("exe", Value::string(absolute_path(exe_path)));
        const std::string debugmap = exe_path + ".ecxxmap.json";
        compile.set("debugmap",
                    Value::string(common::path_exists(debugmap)
                                      ? absolute_path(debugmap)
                                      : std::string()));
        root.set("compile", std::move(compile));
        root.set("exit_code", Value::integer(child.exit_code));
        root.set("timed_out", Value::boolean(child.timed_out));
        root.set("stdout", Value::string(child.stdout_utf8));
        root.set("stderr", Value::string(child.stderr_utf8));
        root.set("elapsed_ms", Value::integer(elapsed_ms));
        context.out << common::json::serialize(root, 2) << "\n";
    }
    return child.exit_code;
}

}  // namespace ecxx::cli
