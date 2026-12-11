// ecxx — 自测公共 helper 实现
#include "cli/tests/self_test_common.h"

namespace ecxx::cli {
namespace detail {

double elapsed_ms(BenchClock::time_point from, BenchClock::time_point to) {
    return std::chrono::duration<double, std::milli>(to - from).count();
}

// ---------- 断言辅助 ----------

Status fail(std::string message) {
    return Status::failure(std::move(message));
}

Status expect_u64(std::uint64_t actual, std::uint64_t expected,
                  std::string_view what) {
    if (actual == expected) return {};
    std::ostringstream message;
    message << what << ": expected 0x" << std::hex << expected << ", got 0x" << actual;
    return fail(message.str());
}

Status expect_str(std::string_view actual, std::string_view expected,
                  std::string_view what) {
    if (actual == expected) return {};
    std::ostringstream message;
    message << what << ": expected \"" << expected << "\", got \"" << actual << "\"";
    return fail(message.str());
}

Status expect_offset(const Status& status, std::uint64_t expected,
                     std::string_view what) {
    if (!status.offset().has_value()) {
        return fail(std::string(what) + ": error has no offset: " + status.to_string());
    }
    if (*status.offset() != expected) {
        std::ostringstream message;
        message << what << ": expected offset " << expected << ", got "
                << *status.offset();
        return fail(message.str());
    }
    return {};
}

// ---------- bytes ----------

// C30-1c：本机 Defender 会持续查杀 %TEMP% 下生成的自测 exe，随后
// CreateProcessW 返回 225 (ERROR_VIRUS_INFECTED)。自测临时文件因此默认
// 落到仓库 tmp/selftest/；ECXX_SELFTEST_TMP 可显式覆盖；两者都创建失败时
// 才退回 GetTempPathW()。返回不带尾部分隔符的 UTF-8 路径（失败返回空）。
namespace {

bool ensure_directory_utf8(const std::string& utf8_path) {
    auto wide = common::utf8_to_wide(utf8_path);
    if (!wide.ok()) return false;
    std::error_code error;
    const std::filesystem::path native(wide.value());
    std::filesystem::create_directories(native, error);
    if (!error) return true;
    // 已存在（或竞态创建）时 create_directories 也可能报错，确认目录可用。
    error.clear();
    return std::filesystem::is_directory(native, error) && !error;
}

std::string absolute_utf8(const std::string& utf8_path) {
    auto native_wide = common::utf8_to_wide(utf8_path);
    if (!native_wide.ok()) return utf8_path;
    std::error_code error;
    const std::filesystem::path absolute = std::filesystem::absolute(
        std::filesystem::path(native_wide.value()), error);
    if (error) return utf8_path;
    auto utf8 = common::wide_to_utf8(absolute.native());
    return utf8.ok() ? utf8.take() : utf8_path;
}

std::string self_test_tmp_root_uncached() {
    if (const char* env = std::getenv("ECXX_SELFTEST_TMP");
        env != nullptr && *env != '\0') {
        const std::string candidate = absolute_utf8(env);
        if (ensure_directory_utf8(candidate)) return candidate;
    }
    const std::string repo = w13b_repo_root();
    if (!repo.empty()) {
        const std::string candidate = absolute_utf8(common::path_join(
            common::path_join(repo, "tmp"), "selftest"));
        if (ensure_directory_utf8(candidate)) return candidate;
    }
    // 仅在仓库目录也无法创建时退回系统临时目录（不再作为默认路径）。
    std::wstring buffer(MAX_PATH + 1, L'\0');
    const DWORD length =
        GetTempPathW(static_cast<DWORD>(buffer.size()), buffer.data());
    if (length == 0 || length >= buffer.size()) return {};
    auto utf8 = common::wide_to_utf8(std::wstring_view(buffer.data(), length));
    if (!utf8.ok()) return {};
    std::string result = utf8.take();
    while (!result.empty() &&
           (result.back() == '\\' || result.back() == '/')) {
        result.pop_back();
    }
    return result;
}

}  // namespace

std::string self_test_tmp_root() {
    static const std::string root = self_test_tmp_root_uncached();
    return root;
}

std::string temp_directory() {
    const std::string root = self_test_tmp_root();
    return root.empty() ? "." : root;
}

std::string unique_temp_file(std::string_view prefix) {
    std::string name(prefix);
    name += std::to_string(static_cast<unsigned long>(GetCurrentProcessId()));
    name += ".bin";
    return common::path_join(temp_directory(), name);
}

CliResult run_cli(const std::vector<std::string>& args) {
    std::ostringstream out;
    std::ostringstream err;
    const int code = run(args, out, err);
    return {code, out.str(), err.str()};
}

Status expect_bytes_equal(std::span<const std::uint8_t> actual,
                          std::span<const std::uint8_t> expected,
                          std::string_view what) {
    if (actual.size() != expected.size()) {
        std::ostringstream message;
        message << what << ": size " << actual.size() << ", expected "
                << expected.size();
        return fail(message.str());
    }
    if (!actual.empty() &&
        std::memcmp(actual.data(), expected.data(), actual.size()) != 0) {
        return fail(std::string(what) + ": bytes differ");
    }
    return {};
}

std::string w9_desktop_root() {
    wchar_t buffer[32768] = {};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, 32768);
    if (length == 0 || length >= 32768) return {};
    auto utf8 = common::wide_to_utf8(std::wstring_view(buffer, length));
    if (!utf8.ok()) return {};
    const std::string exe_path = utf8.take();
    const std::string repo = common::parent_path(common::parent_path(exe_path));
    return common::parent_path(repo);
}

std::string unique_w16a_directory() {
    const std::string base = self_test_tmp_root();
    if (base.empty()) return {};
    for (unsigned attempt = 0; attempt < 100; ++attempt) {
        std::string component = "ecxx_w16a_";
        component += std::to_string(
            static_cast<unsigned long>(GetCurrentProcessId()));
        component += "_";
        component += std::to_string(static_cast<unsigned long>(GetTickCount()));
        component += "_";
        component += std::to_string(attempt);
        const std::string name = common::path_join(base, component);
        auto wide = common::utf8_to_wide(name);
        if (!wide.ok()) return {};
        if (CreateDirectoryW(wide.value().c_str(), nullptr) != 0) return name;
        if (GetLastError() != ERROR_ALREADY_EXISTS) return {};
    }
    return {};
}

// 50ms 轮询等待子进程退出；超时即失败，避免 INFINITE 卡死自测。
Status wait_child_exit(HANDLE process, DWORD timeout_ms,
                       std::string_view label, DWORD& exit_code) {
    constexpr DWORD kPollMs = 50;
    DWORD waited_ms = 0;
    while (waited_ms < timeout_ms) {
        const DWORD slice = std::min(kPollMs, timeout_ms - waited_ms);
        const DWORD result = WaitForSingleObject(process, slice);
        if (result == WAIT_OBJECT_0) {
            DWORD code = 1;
            if (GetExitCodeProcess(process, &code) == 0) {
                return fail(std::string(label) +
                            ": GetExitCodeProcess failed: " +
                            std::to_string(static_cast<unsigned long>(
                                GetLastError())));
            }
            exit_code = code;
            return {};
        }
        if (result != WAIT_TIMEOUT) {
            return fail(std::string(label) + ": WaitForSingleObject failed: " +
                        std::to_string(static_cast<unsigned long>(
                            GetLastError())));
        }
        waited_ms += slice;
    }
    return fail(std::string(label) + ": 子进程超时 (" +
                std::to_string(timeout_ms) + "ms)");
}

namespace {

// 225 = ERROR_VIRUS_INFECTED：Defender 隔离刚生成的自测 exe 时，
// CreateProcessW 会短暂返回该错误。做有界重试（2 次 × 200ms），
// 仍失败则照常返回错误，不当作成功。
constexpr DWORD kErrorVirusInfected = 225;
constexpr unsigned kCreateRetryCount = 2;
constexpr DWORD kCreateRetryDelayMs = 200;

BOOL create_process_with_retry(std::wstring& command,
                               LPSECURITY_ATTRIBUTES process_attributes,
                               LPSECURITY_ATTRIBUTES thread_attributes,
                               BOOL inherit_handles, DWORD flags,
                               LPSTARTUPINFOW startup,
                               LPPROCESS_INFORMATION process) {
    for (unsigned attempt = 0;; ++attempt) {
        ZeroMemory(process, sizeof(*process));
        if (CreateProcessW(nullptr, command.data(), process_attributes,
                           thread_attributes, inherit_handles, flags, nullptr,
                           nullptr, startup, process) != 0) {
            return TRUE;
        }
        const DWORD error = GetLastError();
        if (error != kErrorVirusInfected || attempt >= kCreateRetryCount) {
            SetLastError(error);
            return FALSE;
        }
        Sleep(kCreateRetryDelayMs);
    }
}

}  // namespace

Status run_executable_checked(std::string_view path, int& exit_code) {
    auto wide = common::utf8_to_wide(path);
    if (!wide.ok()) return wide.status();
    std::wstring command = L"\"";
    command += wide.value();
    command.push_back(L'"');
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (create_process_with_retry(command, nullptr, nullptr, FALSE,
                                  CREATE_NO_WINDOW, &startup,
                                  &process) == 0) {
        return fail("w16a run: CreateProcessW failed: " + std::to_string(
                        static_cast<unsigned long>(GetLastError())));
    }
    DWORD code = 1;
    const Status waited =
        wait_child_exit(process.hProcess, 30000, "w16a run", code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    if (!waited.ok()) return waited;
    exit_code = static_cast<int>(code);
    return {};
}

// 运行 exe 并把 stdout 重定向到临时文件后读回（W18 输出对比）。
Status run_executable_capture(std::string_view path, int& exit_code,
                              std::string& stdout_bytes) {
    auto wide = common::utf8_to_wide(path);
    if (!wide.ok()) return wide.status();
    const std::string out_path = std::string(path) + ".stdout";
    auto wide_out = common::utf8_to_wide(out_path);
    if (!wide_out.ok()) return wide_out.status();

    SECURITY_ATTRIBUTES attributes{};
    attributes.nLength = sizeof(attributes);
    attributes.bInheritHandle = TRUE;
    HANDLE file = CreateFileW(wide_out.value().c_str(), GENERIC_WRITE,
                              FILE_SHARE_READ, &attributes, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return fail("w18 run: CreateFileW failed: " + std::to_string(
                        static_cast<unsigned long>(GetLastError())));
    }

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = file;
    startup.hStdError = file;
    std::wstring command = L"\"";
    command += wide.value();
    command.push_back(L'"');
    PROCESS_INFORMATION process{};
    const BOOL created = create_process_with_retry(
        command, nullptr, nullptr, TRUE, CREATE_NO_WINDOW, &startup, &process);
    if (created == 0) {
        CloseHandle(file);
        (void)common::remove_file(out_path);
        return fail("w18 run: CreateProcessW failed: " + std::to_string(
                        static_cast<unsigned long>(GetLastError())));
    }
    DWORD code = 1;
    const Status waited =
        wait_child_exit(process.hProcess, 30000, "w18 run", code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    CloseHandle(file);
    if (!waited.ok()) {
        (void)common::remove_file(out_path);
        return waited;
    }

    auto data = common::read_all(out_path);
    (void)common::remove_file(out_path);
    if (!data.ok()) return data.status();
    stdout_bytes.assign(data.value().begin(), data.value().end());
    exit_code = static_cast<int>(code);
    return {};
}

void remove_directory_tree(std::string_view directory) {
    auto wide = common::utf8_to_wide(directory);
    if (!wide.ok()) return;
    std::error_code error;
    std::filesystem::remove_all(std::filesystem::path(wide.value()), error);
}

// ---------- W12：emit_e（AST → 六段逐字节回环） ----------

std::string w12_hex(std::uint32_t value) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string text = "0x";
    for (int shift = 28; shift >= 0; shift -= 4) {
        text.push_back(kHex[(value >> shift) & 0x0F]);
    }
    return text;
}

std::string w16_repo_root() {
    std::vector<std::string> roots;
    roots.emplace_back(".");
    roots.emplace_back("..");
    wchar_t buffer[32768] = {};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, 32768);
    if (length != 0 && length < 32768) {
        auto utf8 = common::wide_to_utf8(std::wstring_view(buffer, length));
        if (utf8.ok()) {
            roots.push_back(common::parent_path(
                common::parent_path(utf8.value())));
        }
    }
    for (const std::string& root : roots) {
        if (common::path_exists(
                common::path_join(root, common::path_join(
                                            "tools", "harvest")))) {
            return root;
        }
    }
    return {};
}

std::string w16_console_path() {
    std::vector<std::string> roots;
    const std::string desktop = w9_desktop_root();
    if (!desktop.empty()) roots.push_back(desktop);
    roots.emplace_back("..");
    roots.emplace_back(".");
    for (const std::string& root : roots) {
        const std::string candidate = common::path_join(
            root, common::path_join("test2", "console.e"));
        if (common::path_exists(candidate)) return candidate;
    }
    return {};
}

Status w16_load_txt_probe(const std::string& probe, ast::Program& program) {
    auto parsed = text::parse_txt(probe);
    if (!parsed.ok()) return parsed.status();
    program = std::move(parsed.value().program);

    bind::BindOptions options;
    options.project_dir = probe;
    auto bound = bind::bind_program(program, options);
    if (!bound.ok()) return bound.status();
    if (!bound.value().ok()) {
        return fail("w16 probe bind errors=" +
                    std::to_string(bound.value().stats.errors));
    }
    return {};
}

std::size_t w18_field(std::string_view text, std::string_view key) {
    const std::size_t position = text.find(key);
    if (position == std::string_view::npos) return 0;
    std::size_t value = 0;
    std::size_t index = position + key.size();
    while (index < text.size() && text[index] >= '0' && text[index] <= '9') {
        value = value * 10 + static_cast<std::size_t>(text[index] - '0');
        ++index;
    }
    return value;
}

double w18_total_ms(std::string_view text) {
    const std::size_t position = text.find("exe: total=");
    if (position == std::string_view::npos) return 0.0;
    const std::size_t begin = position + std::string_view("exe: total=").size();
    const std::size_t end = text.find("ms", begin);
    if (end == std::string_view::npos) return 0.0;
    return std::strtod(std::string(text.substr(begin, end - begin)).c_str(),
                       nullptr);
}

std::string w18_escape(std::string_view bytes) {
    std::string text;
    text.reserve(bytes.size());
    for (const char value : bytes) {
        const unsigned char byte = static_cast<unsigned char>(value);
        if (byte == '\r') {
            text += "\\r";
        } else if (byte == '\n') {
            text += "\\n";
        } else if (byte >= 0x20 && byte < 0x7F) {
            text.push_back(static_cast<char>(byte));
        } else {
            static constexpr char kHex[] = "0123456789ABCDEF";
            text += "\\x";
            text.push_back(kHex[(byte >> 4) & 0x0F]);
            text.push_back(kHex[byte & 0x0F]);
        }
    }
    return text;
}

std::string w13b_repo_root() {
    for (const char* candidate : {".", ".."}) {
        if (common::path_exists(common::path_join(
                candidate, common::path_join("tools", "harvest")))) {
            return candidate;
        }
    }
    return ".";
}

std::string w13b_probe_path(const std::string& root, const char* name) {
    return common::path_join(
        root, common::path_join(
                  "tools", common::path_join(
                               "harvest", common::path_join("probes", name))));
}

std::string w13b_make_directory() {
    const std::string base = self_test_tmp_root();
    if (base.empty()) return {};
    for (int attempt = 0; attempt < 16; ++attempt) {
        std::string component = "ecxx_w13b_";
        component += std::to_string(
            static_cast<unsigned long>(GetCurrentProcessId()));
        component += "_";
        component += std::to_string(static_cast<unsigned long>(GetTickCount()));
        component += "_";
        component += std::to_string(attempt);
        const std::string name = common::path_join(base, component);
        auto wide = common::utf8_to_wide(name);
        if (!wide.ok()) return {};
        if (CreateDirectoryW(wide.value().c_str(), nullptr) != 0) return name;
        if (GetLastError() != ERROR_ALREADY_EXISTS) return {};
    }
    return {};
}

Status w13b_write_text(const std::string& path, std::string_view text) {
    auto wide = common::utf8_to_wide(path);
    if (!wide.ok()) return wide.status();
    std::error_code error;
    const std::filesystem::path parent =
        std::filesystem::path(wide.value()).parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, error);
    }
    const std::vector<std::uint8_t> bytes(text.begin(), text.end());
    return common::write_all(path, bytes);
}

Status w13b_write_project(
    const std::string& directory,
    const std::vector<std::pair<std::string, std::string>>& files) {
    for (const auto& [relative, content] : files) {
        if (auto status = w13b_write_text(
                common::path_join(directory, relative), content);
            !status.ok()) {
            return status;
        }
    }
    return {};
}

std::string w13b_absolute(std::string_view path) {
    auto wide = common::utf8_to_wide(path);
    if (!wide.ok()) return std::string(path);
    std::error_code error;
    const std::filesystem::path absolute =
        std::filesystem::absolute(std::filesystem::path(wide.value()), error);
    if (error) return std::string(path);
    auto utf8 = common::wide_to_utf8(absolute.native());
    return utf8.ok() ? utf8.take() : std::string(path);
}

Status w13b_run_process(const std::string& executable,
                        const std::vector<std::string>& arguments,
                        int& exit_code) {
    auto wide_exe = common::utf8_to_wide(executable);
    if (!wide_exe.ok()) return wide_exe.status();
    std::wstring command = L"\"";
    command += wide_exe.value();
    command += L"\"";
    for (const std::string& argument : arguments) {
        auto wide_argument = common::utf8_to_wide(argument);
        if (!wide_argument.ok()) return wide_argument.status();
        command += L" \"";
        command += wide_argument.value();
        command += L"\"";
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW, nullptr, nullptr, &startup,
                       &process) == 0) {
        return fail("w13b create process failed: " +
                    std::to_string(static_cast<unsigned long>(GetLastError())));
    }
    DWORD code = 1;
    const Status waited =
        wait_child_exit(process.hProcess, 120000, "w13b process", code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    if (!waited.ok()) return waited;
    exit_code = static_cast<int>(code);
    return {};
}

Status run_process_capture(const std::string& executable,
                           const std::vector<std::string>& arguments,
                           int& exit_code, std::string& output_bytes) {
    auto wide_exe = common::utf8_to_wide(executable);
    if (!wide_exe.ok()) return wide_exe.status();
    std::wstring command = L"\"";
    command += wide_exe.value();
    command += L"\"";
    for (const std::string& argument : arguments) {
        auto wide_argument = common::utf8_to_wide(argument);
        if (!wide_argument.ok()) return wide_argument.status();
        command += L" \"";
        command += wide_argument.value();
        command += L"\"";
    }
    const std::string out_path = unique_temp_file("ecxx_b16_cap_") + ".out";
    auto wide_out = common::utf8_to_wide(out_path);
    if (!wide_out.ok()) return wide_out.status();
    SECURITY_ATTRIBUTES attributes{};
    attributes.nLength = sizeof(attributes);
    attributes.bInheritHandle = TRUE;
    HANDLE file = CreateFileW(wide_out.value().c_str(), GENERIC_WRITE,
                              FILE_SHARE_READ, &attributes, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return fail("b16 capture: CreateFileW failed: " +
                    std::to_string(static_cast<unsigned long>(GetLastError())));
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = file;
    startup.hStdError = file;
    PROCESS_INFORMATION process{};
    const BOOL created =
        CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE,
                       CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
    if (created == 0) {
        CloseHandle(file);
        (void)common::remove_file(out_path);
        return fail("b16 capture: CreateProcessW failed: " +
                    std::to_string(static_cast<unsigned long>(GetLastError())));
    }
    DWORD code = 1;
    const Status waited =
        wait_child_exit(process.hProcess, 180000, "b16 capture", code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    CloseHandle(file);
    if (!waited.ok()) {
        (void)common::remove_file(out_path);
        return waited;
    }
    auto data = common::read_all(out_path);
    (void)common::remove_file(out_path);
    if (!data.ok()) return data.status();
    output_bytes.assign(data.value().begin(), data.value().end());
    exit_code = static_cast<int>(code);
    return {};
}

std::string w13b_etecmd_path() {
    for (const char* name : {"ECXX_ETECMD", "ETECMD"}) {
        if (const char* env = std::getenv(name);
            env != nullptr && *env != '\0') {
            if (common::path_exists(env)) return env;
        }
    }
    // 参考实现 et 已不在本机（旧路径 C:\Users\danlu\Desktop\et）。
    // 找不到时相关用例自动跳过；e2t/t2e 主链路不依赖 etecmd。
    return {};
}

std::string test3_client_sample_path() {
    if (const char* env = std::getenv("ECXX_TEST3_CLIENT_E");
        env != nullptr && *env != '\0') {
        if (common::path_exists(env)) return env;
    }
    // 可选外部大样本默认不启用（避免迁移后自测耗时/结果变化）。本机候选：
    // D:\2026\新建文件夹 (4)\客户端自用版本 - 关检融合版_20261025_154432.e
    return {};
}

std::string test2_external_sample_path(const char* name) {
    if (const char* dir = std::getenv("ECXX_TEST2_DIR");
        dir != nullptr && *dir != '\0') {
        const std::string path = common::path_join(dir, name);
        if (common::path_exists(path)) return path;
    }
    // 旧硬编码 C:\Users\89027\Desktop\code\test2 已失效；需要运行外部样本
    // 用例时设置 ECXX_TEST2_DIR=C:\Users\fang\Desktop\code\test2。
    return {};
}

std::string w13b_normalize(std::string_view text) {
    std::size_t begin = 0;
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
        begin = 3;
    }
    std::string normalized;
    normalized.reserve(text.size());
    std::size_t line_begin = begin;
    for (std::size_t i = begin; i <= text.size(); ++i) {
        const bool at_end = i == text.size();
        if (!at_end && text[i] != '\n' && text[i] != '\r') continue;
        std::size_t line_end = i;
        while (line_end > line_begin &&
               (text[line_end - 1] == ' ' || text[line_end - 1] == '\t')) {
            --line_end;
        }
        if (line_end > line_begin) {
            normalized.append(text.substr(line_begin, line_end - line_begin));
            normalized.push_back('\n');
        }
        if (!at_end && text[i] == '\r' && i + 1 < text.size() &&
            text[i + 1] == '\n') {
            ++i;
        }
        line_begin = i + 1;
    }
    return normalized;
}

std::string w13b_relative_to(const std::string& directory,
                             const std::filesystem::path& path) {
    const std::string full = path.generic_string();
    std::string prefix = directory;
    std::replace(prefix.begin(), prefix.end(), '\\', '/');
    if (!prefix.empty() && prefix.back() != '/') prefix.push_back('/');
    if (full.rfind(prefix, 0) == 0) return full.substr(prefix.size());
    return full;
}


bool g_selftest_full = false;

void TestRegistry::add(std::string_view tag, std::span<const TestCase> tests) {
    // 同名 tag 追加到已有条目：W5b 同时由 model（1 项）与 window（31 项）
    // 注册，必须全部执行，不能返回第一个匹配而遮蔽后者。
    for (Entry& entry : entries_) {
        if (entry.tag == tag) {
            entry.tests.insert(entry.tests.end(), tests.begin(), tests.end());
            return;
        }
    }
    Entry entry;
    entry.tag.assign(tag);
    entry.tests.assign(tests.begin(), tests.end());
    entries_.push_back(std::move(entry));
}

std::span<const TestCase> TestRegistry::section(std::string_view tag) const {
    for (const Entry& entry : entries_) {
        if (entry.tag == tag) return entry.tests;
    }
    return {};
}

std::string_view group_name(TestGroup group) {
    switch (group) {
        case TestGroup::kBytes: return "bytes";
        case TestGroup::kEncoding: return "enc";
        case TestGroup::kHash: return "hash";
        case TestGroup::kFile: return "file";
        case TestGroup::kCli: return "cli";
        case TestGroup::kContainer: return "container";
        case TestGroup::kModel: return "model";
        case TestGroup::kCodegen: return "codegen";
        case TestGroup::kAst: return "ast";
        case TestGroup::kEmit: return "emit";
        case TestGroup::kLibmeta: return "libmeta";
    }
    return "unknown";
}

// 测试过滤（仅自测用）：ECXX_SELFTEST_FILTER="emit.coverage" 精确/前缀匹配
// group.name；逗号分隔多项；以 '!' 开头的项表示排除。未设置时运行全部。
bool selftest_label_matches(std::string_view token, std::string_view label) {
    if (token.empty()) return false;
    if (token == label) return true;
    return label.size() > token.size() &&
           label.compare(0, token.size(), token) == 0 &&
           label[token.size()] == '.';
}

bool selftest_selected(const TestCase& test) {
    std::string label(group_name(test.group));
    label += '.';
    label += test.name;
    const char* filter = std::getenv("ECXX_SELFTEST_FILTER");
    bool has_include = false;
    bool included = false;
    bool excluded = false;
    if (filter != nullptr && *filter != '\0') {
        std::string_view text(filter);
        while (!text.empty() && !excluded) {
            const std::size_t comma = text.find(',');
            std::string_view token =
                text.substr(0, comma == std::string_view::npos ? text.size()
                                                               : comma);
            text = comma == std::string_view::npos
                       ? std::string_view{}
                       : text.substr(comma + 1);
            while (!token.empty() &&
                   (token.front() == ' ' || token.front() == '\t')) {
                token.remove_prefix(1);
            }
            while (!token.empty() &&
                   (token.back() == ' ' || token.back() == '\t')) {
                token.remove_suffix(1);
            }
            if (token.empty()) continue;
            const bool exclude = token.front() == '!';
            if (exclude) token.remove_prefix(1);
            const bool match = selftest_label_matches(token, label);
            if (exclude) {
                if (match) excluded = true;
            } else {
                has_include = true;
                if (match) included = true;
            }
        }
    }
    return !excluded && (has_include ? included : true);
}

// full=false 时跳过仅完整自测运行的用例；显式过滤不会绕过该分级。
bool selftest_runs(const TestCase& test) {
    if (!selftest_selected(test)) return false;
    return g_selftest_full || !test.full_only;
}


}  // namespace detail
}  // namespace ecxx::cli
