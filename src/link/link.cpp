// ecxx — VC2010 link.exe 调用实现
#include "link/link.h"

#include "common/encoding.h"
#include "common/file_io.h"
#include "common/text_util.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecxx::link {
namespace {

std::string join_path(std::string_view base, std::string_view child) {
    if (base.empty()) return std::string(child);
    std::string result(base);
    if (result.back() != '\\' && result.back() != '/') result.push_back('\\');
    result.append(child);
    return result;
}

std::string quote(std::string_view text) {
    std::string result;
    result.reserve(text.size() + 2);
    result.push_back('"');
    result.append(text);
    result.push_back('"');
    return result;
}

std::string temporary_log_path() {
    std::wstring buffer(MAX_PATH + 1, L'\0');
    const DWORD length =
        GetTempPathW(static_cast<DWORD>(buffer.size()), buffer.data());
    std::string directory = ".";
    if (length != 0 && length < buffer.size()) {
        auto utf8 =
            common::wide_to_utf8(std::wstring_view(buffer.data(), length));
        if (utf8.ok()) directory = utf8.take();
    }
    std::string name = "ecxx_link_";
    name += std::to_string(static_cast<unsigned long>(GetCurrentProcessId()));
    name += "_";
    name += std::to_string(static_cast<unsigned long>(GetTickCount()));
    name += ".log";
    return join_path(directory, name);
}

// 链接库参数（完整路径或 Bare 名称）的文件名（小写），用于识别
// 重复的系统库/核心库。
std::string library_base_name(std::string_view path) {
    const std::size_t separator = path.find_last_of("\\/");
    const std::string_view base =
        separator == std::string_view::npos ? path
                                            : path.substr(separator + 1);
    return common::ascii_lower_copy(base);
}

std::string system_error_text(DWORD code) {
    wchar_t* message = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
            FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<wchar_t*>(&message), 0, nullptr);
    std::string result = "Win32 error " + std::to_string(code);
    if (length != 0 && message != nullptr) {
        auto utf8 = common::wide_to_utf8(
            std::wstring_view(message, static_cast<std::size_t>(length)));
        if (utf8.ok()) {
            result += ": ";
            result += utf8.value();
            while (!result.empty() &&
                   (result.back() == '\n' || result.back() == '\r')) {
                result.pop_back();
            }
        }
        LocalFree(message);
    }
    return result;
}

}  // namespace

LinkPaths make_link_paths(const TargetProfile& profile) {
    LinkPaths paths;
    paths.linker = effective_linker_path(profile);
    paths.linker_family = profile.linker_family;
    paths.default_arguments = profile.default_link_arguments;
    paths.vc_lib_dir = profile.vc_lib_dir;
    paths.mfc_lib_dir = profile.mfc_lib_dir;
    paths.static_lib_dirs = profile.static_lib_dirs;
    paths.krnln_static_name = profile.krnln_static_name;
    paths.vc6_lib_dir = profile.vc6_compat.lib_dir;
    paths.vc6_mfc_lib_dir = profile.vc6_compat.mfc_lib_dir;
    paths.vc6_compat_arguments = profile.vc6_compat.arguments;
    paths.machine = profile.machine.empty()
                        ? target_machine_name(profile.arch,
                                              profile.linker_family)
                        : profile.machine;
    paths.subsystem = profile.subsystem;
    paths.entry_point = profile.entry_point;
    paths.system_libraries = profile.system_libs;
    return paths;
}

std::string default_linker_path() {
    return effective_linker_path(default_target_profile());
}

common::Status validate_linker_toolchain(const TargetProfile& profile) {
    if (profile.linker_family != LinkerFamily::kVc6) return {};
    // VC6 对 /MANIFEST、/NXCOMPAT、/DYNAMICBASE 只给 LNK4044 警告并继续
    // （rc 可能仍为 0），必须主动拒绝，不能依赖链接器报错。
    if (profile.dll_manifest) {
        return common::Status::failure(
            "VC6 不支持 /MANIFEST（dll_manifest 必须为 false）");
    }
    for (const std::string& argument : profile.default_link_arguments) {
        std::string lowered;
        lowered.reserve(argument.size());
        for (const char ch : argument) {
            lowered.push_back(static_cast<char>(
                ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : ch));
        }
        for (const char* forbidden :
             {"manifest", "nxcompat", "dynamicbase"}) {
            if (lowered.find(forbidden) != std::string::npos) {
                return common::Status::failure(
                    "VC6 不支持链接参数 \"" + argument +
                    "\"（/MANIFEST、/NXCOMPAT、/DYNAMICBASE 被 VC6 忽略，"
                    "ecxx 主动拒绝）");
            }
        }
    }
    const std::string linker = effective_linker_path(profile);
    if (linker.empty() || !common::path_exists(linker)) {
        return common::Status::failure(
            "VC6 工具链不完整: 缺少链接器 \"" + linker +
            "\"（可用 ECXX_LINK 覆盖或使用 --target-profile 显式 VC2010）");
    }
    const std::string linker_dir = common::parent_path(linker);
    // VC6 LINK.EXE 启动时依赖同目录 MSPDB60.DLL（缺失 → 0xC0000135），
    // 有 .res 输入时依赖同目录 CVTRES.EXE（缺失 → LNK1158）。只检查
    // link.exe 存在不够；这里前置报错，避免 CreateProcess 只看到退出码。
    for (const char* required : {"MSPDB60.DLL", "CVTRES.EXE"}) {
        const std::string path = common::path_join(linker_dir, required);
        if (!common::path_exists(path)) {
            return common::Status::failure(
                "VC6 工具链不完整: link.exe 同目录缺少 \"" + path +
                "\"（MSPDB60.DLL/CVTRES.EXE 必须与 link.exe 同目录）");
        }
    }
    const std::pair<const char*, std::string> libraries[] = {
        {"libcmt.lib", common::path_join(profile.vc_lib_dir, "libcmt.lib")},
        {"NAFXCW.LIB",
         common::path_join(profile.mfc_lib_dir, "NAFXCW.LIB")},
    };
    for (const auto& [name, path] : libraries) {
        if (!common::path_exists(path)) {
            return common::Status::failure(
                "VC6 工具链不完整: 缺少 \"" + path + "\"（" +
                std::string(name) +
                "；检查 vc_lib_dir/mfc_lib_dir 或 ECXX_STATIC_LIB_DIR）");
        }
    }
    return {};
}

std::vector<std::string> build_link_arguments(const LinkRequest& request) {
    const std::string static_dir =
        request.paths.static_lib_dirs.empty() ? std::string()
                                              : request.paths.static_lib_dirs.front();
    const std::string krnln =
        request.paths.krnln_lib.empty()
            ? join_path(static_dir, request.paths.krnln_static_name)
            : request.paths.krnln_lib;

    std::vector<std::string> args;
    args.reserve(4 + 3 + request.paths.static_lib_dirs.size() + 2 +
                 request.paths.system_libraries.size() +
                 request.extra_arguments.size() + request.extra_libraries.size() +
                 request.extra_objects.size() + request.resource_files.size());
    args.emplace_back("-nologo");
    args.emplace_back("-MACHINE:" + request.paths.machine);
    // W36b：ECL `tools/link.dll` 的参数顺序：/def → /include → /out。
    // `.def` 与 `/EXPORT` 互斥（同时给出会重复导出）。
    if (!request.def_path.empty()) {
        args.emplace_back("-DEF:" + quote(request.def_path));
    }
    if (request.dll && request.force_mfc_dllmain) {
        args.emplace_back("-INCLUDE:__afxForceUSRDLL");
    }
    args.emplace_back("-OUT:" + quote(request.output_path));
    if (request.dll) {
        // 批 74：PE32 DLL。ECL 产物为 Subsystem 2 / ImageBase 0x10000000；
        // 入口由链接器默认 CRT `_DllMainCRTStartup`。W36b（默认 VC6）：
        // `_DllMain@12` 由 nafxcw:dllmodul.obj 提供（attach
        // `AfxWinInit→CKrnlApp::InitInstance→_EStartup`），本工程 OBJ 不再
        // 定义该符号；legacy VC2010 profile 仍保留自定义入口。
        args.emplace_back("-DLL");
        args.emplace_back("-SUBSYSTEM:WINDOWS");
        args.emplace_back("-BASE:0x10000000");
    } else {
        args.emplace_back("-SUBSYSTEM:" + request.paths.subsystem);
        args.emplace_back("-ENTRY:" + request.paths.entry_point);
    }
    // ECL `tools/link.ini` extra_args（VC6 默认 -LARGEADDRESSAWARE）。
    for (const std::string& argument : request.paths.default_arguments) {
        if (!argument.empty()) args.push_back(argument);
    }
    args.emplace_back("-LIBPATH:" + quote(request.paths.vc_lib_dir));
    args.emplace_back("-LIBPATH:" + quote(request.paths.mfc_lib_dir));
    for (const std::string& directory : request.paths.static_lib_dirs) {
        args.emplace_back("-LIBPATH:" + quote(directory));
    }
    if (request.def_path.empty()) {
        for (const LinkExport& item : request.exports) {
            args.emplace_back("-EXPORT:" + item.name + "=" + item.symbol);
        }
    }
    args.push_back(quote(request.object_path));
    for (const std::string& object : request.extra_objects) {
        args.push_back(quote(object));
    }
    args.push_back(quote(krnln));
    // notify 16 依赖（extra_libraries）去重，并跳过核心库与已列出的系统库：
    // 同一库既可能以完整路径、也可能以 Bare 名称出现。
    std::string krnln_base = library_base_name(krnln);
    std::vector<std::string> system_bases;
    system_bases.reserve(request.paths.system_libraries.size());
    for (const std::string& library : request.paths.system_libraries) {
        system_bases.push_back(library_base_name(library));
    }
    std::unordered_set<std::string> seen_extra;
    for (const std::string& extra : request.extra_libraries) {
        if (extra.empty()) continue;
        const std::string base = library_base_name(extra);
        if (!base.empty() && base == krnln_base) continue;
        bool system_duplicate = false;
        for (const std::string& system : system_bases) {
            if (system == base) {
                system_duplicate = true;
                break;
            }
        }
        if (system_duplicate) continue;
        if (!seen_extra.insert(common::ascii_lower_copy(extra)).second) continue;
        args.push_back(quote(extra));
    }
    // 静态库配套的裸 `.res`（Phase 1：krnln）。重复的同一资源会让 cvtres
    // 报 CVT1100/LNK1123 致命错误，这里按大小写不敏感的完整路径去重。
    std::unordered_set<std::string> seen_resources;
    for (const std::string& resource : request.resource_files) {
        if (resource.empty()) continue;
        if (!seen_resources.insert(common::ascii_lower_copy(resource)).second) continue;
        args.push_back(quote(resource));
    }
    for (const std::string& library : request.paths.system_libraries) {
        args.push_back(library);
    }
    for (const std::string& argument : request.extra_arguments) {
        args.push_back(argument);
    }
    return args;
}

std::string build_link_command_line(const LinkRequest& request) {
    const std::string linker = request.paths.linker.empty()
                                   ? default_linker_path()
                                   : request.paths.linker;
    std::string command = quote(linker);
    for (const std::string& argument : build_link_arguments(request)) {
        command.push_back(' ');
        command.append(argument);
    }
    return command;
}

// W9：link.exe 调用超时（默认 300s）。ECXX_LINK_TIMEOUT_SEC 为整秒；
// 空/非法/0 一律回退默认值，避免误配置把超时关掉或变成 0ms 立即杀。
std::uint32_t parse_link_timeout_ms(std::string_view env_value) {
    constexpr std::uint64_t kDefaultSeconds = 300u;
    constexpr std::uint64_t kMaxSeconds =
        (std::numeric_limits<std::uint32_t>::max() - 1u) / 1000u;
    if (env_value.empty()) {
        return static_cast<std::uint32_t>(kDefaultSeconds * 1000u);
    }
    // 允许首尾空白（环境变量常见 `ECXX_LINK_TIMEOUT_SEC= 600`）。
    std::size_t begin = 0;
    std::size_t end = env_value.size();
    while (begin < end &&
           (env_value[begin] == ' ' || env_value[begin] == '\t')) {
        ++begin;
    }
    while (end > begin &&
           (env_value[end - 1] == ' ' || env_value[end - 1] == '\t')) {
        --end;
    }
    if (begin == end) {
        return static_cast<std::uint32_t>(kDefaultSeconds * 1000u);
    }
    std::uint64_t seconds = 0;
    bool overflow = false;
    for (std::size_t i = begin; i < end; ++i) {
        const char ch = env_value[i];
        if (ch < '0' || ch > '9') {
            return static_cast<std::uint32_t>(kDefaultSeconds * 1000u);
        }
        seconds = seconds * 10u + static_cast<std::uint64_t>(ch - '0');
        if (seconds > kMaxSeconds) {
            overflow = true;
            break;
        }
    }
    if (seconds == 0) {
        return static_cast<std::uint32_t>(kDefaultSeconds * 1000u);
    }
    if (overflow || seconds > kMaxSeconds) seconds = kMaxSeconds;
    return static_cast<std::uint32_t>(seconds * 1000u);
}

std::uint32_t link_timeout_ms() {
    const char* value = std::getenv("ECXX_LINK_TIMEOUT_SEC");
    return parse_link_timeout_ms(
        value != nullptr ? std::string_view(value) : std::string_view());
}

std::size_t count_unresolved_symbols(std::string_view linker_output) {
    std::size_t count = 0;
    std::size_t position = 0;
    while (position < linker_output.size()) {
        std::size_t end = linker_output.find('\n', position);
        if (end == std::string_view::npos) end = linker_output.size();
        const std::string_view line =
            linker_output.substr(position, end - position);
        if (line.find("LNK2019") != std::string_view::npos ||
            line.find("LNK2001") != std::string_view::npos) {
            ++count;
        }
        position = end + 1;
    }
    return count;
}

bool needs_vc6_cpp_runtime(const std::vector<std::string>& unresolved) {
    for (const std::string& symbol : unresolved) {
        if (symbol.size() < 2 || symbol.front() != '?') continue;
        // VC6 libcpmt 的 std:: 内部符号（_Xran/_Xlen/_Addstd/ios Init 等）
        // 均为 C++ 装饰名。只在重试仍缺这些符号时才显式补 libcpmt，
        // 避免与 nafxcw(afxmem.obj) 的 operator new/delete 产生 LNK2005。
        if (symbol.find("@std@@") != std::string::npos ||
            symbol.find("@ios_base@std@@") != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::vector<std::string> unresolved_symbol_names(
    std::string_view linker_output) {
    std::vector<std::string> names;
    std::unordered_set<std::string> seen;
    static constexpr std::string_view kMarker =
        "无法解析的外部符号 ";  // link 输出已尽力转 UTF-8
    std::size_t position = 0;
    while (position < linker_output.size()) {
        std::size_t end = linker_output.find('\n', position);
        if (end == std::string_view::npos) end = linker_output.size();
        std::string_view line =
            linker_output.substr(position, end - position);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        position = end + 1;
        if (line.find("LNK2019") == std::string_view::npos &&
            line.find("LNK2001") == std::string_view::npos) {
            continue;
        }
        std::string_view symbol;
        // C++ 装饰名在最后一个括号内（"void ..." (?_Xran@...)）。
        const std::size_t close_paren = line.rfind(')');
        if (close_paren != std::string_view::npos) {
            const std::size_t open_paren = line.rfind('(', close_paren);
            if (open_paren != std::string_view::npos &&
                open_paren + 1 < close_paren) {
                const std::string_view inner =
                    line.substr(open_paren + 1, close_paren - open_paren - 1);
                if (!inner.empty() && (inner.front() == '?' ||
                                       inner.front() == '_')) {
                    symbol = inner;
                }
            }
        }
        if (symbol.empty()) {
            const std::size_t marker = line.find(kMarker);
            if (marker != std::string_view::npos) {
                std::size_t begin = marker + kMarker.size();
                while (begin < line.size() &&
                       (line[begin] == ' ' || line[begin] == '\t')) {
                    ++begin;
                }
                std::size_t stop = begin;
                while (stop < line.size() &&
                       !std::isspace(static_cast<unsigned char>(line[stop])) &&
                       line[stop] != ',' && line[stop] != ')' &&
                       line[stop] != '\r') {
                    ++stop;
                }
                symbol = line.substr(begin, stop - begin);
            }
        }
        if (symbol.size() >= 2 && symbol.front() == '"' &&
            symbol.back() == '"') {
            symbol.remove_prefix(1);
            symbol.remove_suffix(1);
        }
        if (symbol.empty()) continue;
        if (seen.insert(std::string(symbol)).second) {
            names.emplace_back(symbol);
        }
    }
    return names;
}

namespace {

// G2c：单次链接（不做兼容重试）。
LinkResult run_link_once(const LinkRequest& request) {
    const auto start = std::chrono::steady_clock::now();
    LinkResult result;

    LinkRequest effective = request;
    if (effective.paths.linker.empty()) {
        effective.paths.linker = default_linker_path();
    }
    bool temporary_log = false;
    if (effective.log_path.empty()) {
        effective.log_path = temporary_log_path();
        temporary_log = true;
    }
    result.command_line = build_link_command_line(effective);

    auto command_wide = common::utf8_to_wide(result.command_line);
    auto linker_wide = common::utf8_to_wide(effective.paths.linker);
    auto log_wide = common::utf8_to_wide(effective.log_path);
    if (!command_wide.ok() || !linker_wide.ok() || !log_wide.ok()) {
        result.output = "link: 路径无法转换为 UTF-16";
        return result;
    }

    SECURITY_ATTRIBUTES attributes{};
    attributes.nLength = sizeof(attributes);
    attributes.bInheritHandle = TRUE;

    HANDLE log_handle = CreateFileW(
        log_wide.value().c_str(), GENERIC_WRITE, FILE_SHARE_READ,
        &attributes, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (log_handle == INVALID_HANDLE_VALUE) {
        result.output = "link: 无法创建日志: " +
                        system_error_text(GetLastError());
        return result;
    }

    HANDLE null_input = CreateFileW(
        L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &attributes,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = log_handle;
    startup.hStdError = log_handle;
    startup.hStdInput = null_input;
    PROCESS_INFORMATION process{};

    std::vector<wchar_t> command_line(command_wide.value().begin(),
                                      command_wide.value().end());
    command_line.push_back(L'\0');

    // W9：超时保护。link.exe 异常（缺 DLL/AV/模态错误框）时旧实现
    // `WaitForSingleObject(INFINITE)` 会永久挂起。默认 300s，可由
    // ECXX_LINK_TIMEOUT_SEC（整秒）覆盖；超时后终止整棵进程树并返回
    // 明确诊断（exit_code=124，与 scripts/run-exe-timeout.ps1 一致）。
    const std::uint32_t timeout_ms = link_timeout_ms();
    // 以 Job 对象收拢 link.exe 及其子进程（KILL_ON_JOB_CLOSE：
    // 句柄关闭/超时 TerminateJobObject 都会带走整棵树）。创建失败时
    // 退化为只 TerminateProcess 主进程。
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job != nullptr) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags =
            JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation,
                                     &limits, sizeof(limits))) {
            CloseHandle(job);
            job = nullptr;
        }
    }
    // CREATE_SUSPENDED：先入 Job 再恢复，避免子进程在分配前逃出。
    const bool suspended = job != nullptr;
    const DWORD creation_flags =
        CREATE_NO_WINDOW | (suspended ? CREATE_SUSPENDED : 0u);
    const BOOL created = CreateProcessW(
        linker_wide.value().c_str(), command_line.data(), nullptr, nullptr,
        TRUE, creation_flags, nullptr, nullptr, &startup, &process);
    if (!created) {
        result.output =
            "link: CreateProcessW 失败: " + system_error_text(GetLastError());
        if (job != nullptr) CloseHandle(job);
        CloseHandle(log_handle);
        if (null_input != INVALID_HANDLE_VALUE) CloseHandle(null_input);
        if (temporary_log) (void)common::remove_file(effective.log_path);
        return result;
    }
    if (job != nullptr) {
        if (!AssignProcessToJobObject(job, process.hProcess)) {
            // 进程已在不允许 breakaway 的 Job 中（旧系统）：放弃 Job，
            // 超时只用 TerminateProcess 结束主进程。
            CloseHandle(job);
            job = nullptr;
        }
    }
    // 无论 Job 是否成功分配，只要进程以 suspended 创建就必须恢复；
    // Assign 失败回退时尤其不能留下永久挂起的 link.exe。
    if (suspended &&
        ResumeThread(process.hThread) == static_cast<DWORD>(-1)) {
        const DWORD resume_error = GetLastError();
        (void)TerminateProcess(process.hProcess, 126);
        (void)WaitForSingleObject(process.hProcess, 5000);
        CloseHandle(job);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        CloseHandle(log_handle);
        if (null_input != INVALID_HANDLE_VALUE) CloseHandle(null_input);
        result.output = "link: 无法恢复 link.exe 主线程: " +
                        system_error_text(resume_error);
        if (temporary_log) (void)common::remove_file(effective.log_path);
        return result;
    }

    result.started = true;
    const DWORD wait = WaitForSingleObject(process.hProcess, timeout_ms);
    DWORD exit_code = 1;
    if (wait == WAIT_TIMEOUT) {
        result.timed_out = true;
        // 先杀整棵树（Job），再兜底主进程；始终等进程真正退出再收句柄。
        if (job != nullptr) {
            (void)TerminateJobObject(job, 124);
        }
        (void)TerminateProcess(process.hProcess, 124);
        (void)WaitForSingleObject(process.hProcess, 5000);
        exit_code = 124;
    } else {
        (void)GetExitCodeProcess(process.hProcess, &exit_code);
    }
    result.exit_code = static_cast<int>(exit_code);

    if (job != nullptr) CloseHandle(job);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    CloseHandle(log_handle);
    if (null_input != INVALID_HANDLE_VALUE) CloseHandle(null_input);

    auto log = common::read_all(effective.log_path);
    std::string log_text;
    if (log.ok()) {
        const std::string raw(reinterpret_cast<const char*>(log.value().data()),
                              log.value().size());
        auto utf8 = common::acp_to_utf8(raw);
        log_text = utf8.ok() ? utf8.take() : raw;
    } else {
        log_text = "link: 无法读取日志: " + log.status().to_string();
    }
    if (result.timed_out) {
        result.output = "link: 超时（" + std::to_string(timeout_ms / 1000u) +
                        "s，ECXX_LINK_TIMEOUT_SEC 可覆盖）：已终止 link.exe "
                        "进程树（pid=" +
                        std::to_string(static_cast<unsigned long>(
                            process.dwProcessId)) +
                        "），exit=124\n" + log_text;
    } else {
        result.output = std::move(log_text);
    }
    if (temporary_log) (void)common::remove_file(effective.log_path);

    result.unresolved_symbols = count_unresolved_symbols(result.output);
    result.unresolved_names = unresolved_symbol_names(result.output);
    result.elapsed_ms =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start)
            .count();
    return result;
}

bool has_symbol_failure(const LinkResult& result) {
    if (!result.started || result.exit_code == 0) return false;
    if (result.unresolved_symbols != 0) return true;
    // LNK2005：VC6 LIBC 与 VC2010 LIBCMT 同名 CRT 符号重复（旧库
    // 的 /DEFAULTLIB:libc.lib 指令）；LNK1120 是无未解析符号时的汇总。
    return result.output.find("LNK2005") != std::string::npos ||
           result.output.find("LNK1120") != std::string::npos;
}

bool contains_argument(const std::vector<std::string>& arguments,
                       std::string_view wanted) {
    for (const std::string& argument : arguments) {
        if (argument == wanted) return true;
    }
    return false;
}

// R15-7：VC6 专属 C++ 运行库符号。它们只由
// D:\e\linker\VC6linker\Lib\libcpmt.lib 定义，VC2010 的
// libcpmt/libcmt/nafxcw 均不提供（已用字节扫描核实）。旧 VC6 静态支持库
// （e2ee/eAPI/iext5/edroptarget/pop3 等）会引用它们，因此当 VC2010 库目录
// 排在前面时首次链接必然 LNK2001/2019 + LNK1120；把 VC6 库目录放前面即可
// 由 VC6 libcpmt 解析。这里只做内容判定，不按工程名/库名特判。
constexpr std::string_view kVc6OnlyCppSymbols[] = {
    "?_Xlen@std@@YAXXZ",                // std::_Xlen
    "?_Xran@std@@YAXXZ",                // std::_Xran
    "?_Addstd@ios_base@std@@IAEXXZ",    // std::ios_base::_Addstd
    "??0Init@ios_base@std@@QAE@XZ",     // std::ios_base::Init::Init
    "??1Init@ios_base@std@@QAE@XZ",     // std::ios_base::Init::~Init
};

bool is_vc6_only_cpp_symbol(std::string_view name) {
    for (const std::string_view symbol : kVc6OnlyCppSymbols) {
        if (name == symbol) return true;
    }
    return false;
}

std::uint16_t load_le16(const std::uint8_t* data) {
    return static_cast<std::uint16_t>(data[0]) |
           static_cast<std::uint16_t>(
               static_cast<std::uint16_t>(data[1]) << 8);
}

std::uint32_t load_le32(const std::uint8_t* data) {
    return static_cast<std::uint32_t>(data[0]) |
           (static_cast<std::uint32_t>(data[1]) << 8) |
           (static_cast<std::uint32_t>(data[2]) << 16) |
           (static_cast<std::uint32_t>(data[3]) << 24);
}

// 扫描一个 COFF 目标的符号表：区分“引用（undefined）”
// 与“定义（defined）”的 VC6 专属 C++ 符号。
void scan_coff_object_symbols(const std::uint8_t* data, std::size_t size,
                              bool& referenced, bool& defined) {
    if (size < 20) return;
    // IMAGE_FILE_MACHINE_I386：静态支持库为 32 位。
    if (load_le16(data) != 0x014C) return;
    const std::uint32_t symbol_table = load_le32(data + 8);
    const std::uint32_t symbol_count = load_le32(data + 12);
    if (symbol_table == 0 || symbol_count == 0) return;
    const std::uint64_t symbol_bytes =
        static_cast<std::uint64_t>(symbol_count) * 18ull;
    if (symbol_table > size || symbol_bytes > size - symbol_table) return;
    const std::size_t string_table =
        static_cast<std::size_t>(symbol_table) +
        static_cast<std::size_t>(symbol_bytes);
    std::uint32_t string_size = 0;
    if (string_table + 4 <= size) {
        string_size = load_le32(data + string_table);
        if (string_size > size - string_table) string_size = 0;
    }
    for (std::size_t index = 0; index < symbol_count;) {
        const std::uint8_t* symbol =
            data + symbol_table + index * 18;
        std::string_view name;
        if (load_le32(symbol) == 0) {
            // 长名：前 4 字节为 0，后 4 字节是字符串表偏移。
            const std::uint32_t offset = load_le32(symbol + 4);
            if (string_size != 0 && offset >= 4 && offset < string_size) {
                const char* text =
                    reinterpret_cast<const char*>(data + string_table + offset);
                std::size_t length = 0;
                const std::size_t limit = string_size - offset;
                while (length < limit && text[length] != '\0') ++length;
                name = std::string_view(text, length);
            }
        } else {
            std::size_t length = 0;
            while (length < 8 && symbol[length] != '\0') ++length;
            name = std::string_view(
                reinterpret_cast<const char*>(symbol), length);
        }
        if (!name.empty() && is_vc6_only_cpp_symbol(name)) {
            if (load_le16(symbol + 12) == 0) {
                referenced = true;
            } else {
                defined = true;
            }
        }
        index += 1 + static_cast<std::size_t>(symbol[17]);  // 跳过 aux 记录
    }
}

// 遍历 COFF ar 归档（MSVC `.lib`）成员，忽略符号表与长名表成员。
void scan_coff_archive(const std::vector<std::uint8_t>& data,
                       bool& referenced, bool& defined) {
    static constexpr char kMagic[] = "!<arch>\n";
    if (data.size() < 8 || std::memcmp(data.data(), kMagic, 8) != 0) return;
    std::size_t position = 8;
    while (position + 60 <= data.size()) {
        const std::uint8_t* header = data.data() + position;
        if (header[58] != 0x60 || header[59] != 0x0A) return;
        std::size_t name_length = 16;
        while (name_length != 0 && header[name_length - 1] == ' ') {
            --name_length;
        }
        const std::string_view member_name(
            reinterpret_cast<const char*>(header), name_length);
        std::uint64_t member_size = 0;
        std::size_t size_field = 48;
        while (size_field < 58 && header[size_field] == ' ') ++size_field;
        for (std::size_t i = size_field; i < 58; ++i) {
            const char ch = static_cast<char>(header[i]);
            if (ch == ' ') break;
            if (ch < '0' || ch > '9') return;
            member_size = member_size * 10 +
                          static_cast<std::uint64_t>(ch - '0');
        }
        const std::size_t payload = position + 60;
        if (member_size > data.size() - payload) return;
        // "/" 是归档符号表，"//" 是长名表；其余成员都是 COFF 目标。
        if (member_name != "/" && member_name != "//") {
            scan_coff_object_symbols(data.data() + payload,
                                     static_cast<std::size_t>(member_size),
                                     referenced, defined);
        }
        position = payload + static_cast<std::size_t>(member_size);
        if ((member_size & 1ull) != 0) ++position;  // 成员按偶数字节对齐
    }
}

// 生成 VC6 CRT 兼容请求：VC6 库目录优先，VC2010 库目录保留在末尾作为后备。
LinkRequest make_vc6_compat_request(const LinkRequest& request) {
    LinkRequest compat = request;
    compat.allow_vc6_compat = false;
    compat.paths.vc_lib_dir = request.paths.vc6_lib_dir;
    if (common::path_exists(request.paths.vc6_mfc_lib_dir)) {
        compat.paths.mfc_lib_dir = request.paths.vc6_mfc_lib_dir;
    }
    if (!request.paths.vc_lib_dir.empty() &&
        request.paths.vc_lib_dir != compat.paths.vc_lib_dir) {
        // 作为后备搜索路径保留 VC2010 库目录（放在末尾）。
        compat.extra_arguments.push_back(
            "-LIBPATH:\"" + request.paths.vc_lib_dir + "\"");
    }
    for (const std::string& argument : request.paths.vc6_compat_arguments) {
        if (!contains_argument(compat.extra_arguments, argument)) {
            compat.extra_arguments.push_back(argument);
        }
    }
    return compat;
}

std::uint16_t read_le_u16(const std::vector<std::uint8_t>& data,
                          std::size_t offset) {
    return static_cast<std::uint16_t>(data[offset]) |
           static_cast<std::uint16_t>(
               static_cast<std::uint16_t>(data[offset + 1]) << 8);
}

std::uint32_t read_le_u32(const std::vector<std::uint8_t>& data,
                          std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

void write_le_u32(std::vector<std::uint8_t>& data, std::size_t offset,
                  std::uint32_t value) {
    data[offset] = static_cast<std::uint8_t>(value & 0xFF);
    data[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    data[offset + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    data[offset + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
}

// 标准 PE 映像校验和（Microsoft PE/COFF 规范）：16 位累加并折叠进位，
// CheckSum 字段自身按 0 处理，最后加上文件长度。用于时间戳改动后保持
// 非 0 校验和有效（链接器默认写 0，此时不重算）。
std::uint32_t compute_pe_checksum(const std::vector<std::uint8_t>& data,
                                  std::size_t checksum_offset) {
    std::uint64_t sum = 0;
    const std::size_t even_size = data.size() & ~std::size_t{1};
    for (std::size_t i = 0; i < even_size; i += 2) {
        if (i == checksum_offset || i == checksum_offset + 2) continue;
        sum += read_le_u16(data, i);
        sum = (sum & 0xFFFFu) + (sum >> 16);
    }
    if ((data.size() & 1u) != 0) {
        sum += data.back();
        sum = (sum & 0xFFFFu) + (sum >> 16);
    }
    sum = (sum & 0xFFFFu) + (sum >> 16);
    sum += data.size();
    return static_cast<std::uint32_t>(sum);
}

// 兼容重试也失败：以首次尝试诊断为主，附加兼容尝试的命令行/输出，并
// 在确有 VC6 C++ 符号缺失时再补一次 libcpmt。返回合并后的失败结果，
// 供 cli 的 VC6 链接器最后回退使用。
LinkResult merge_vc6_retry_failure(LinkResult primary,
                                   const LinkRequest& compat,
                                   LinkResult retry) {
    // G2c：部分 VC6 C++ 静态库成员（e2ee/eAPI/iext5）引用 VC6 C++ 标准库
    // 符号（std::_Xran/_Xlen/_Addstd/ios_base::Init），但自身没有
    // `-defaultlib:libcpmt` 指令，链接器不会自动拉入。ECL 用 VC6 链接器 +
    // VC6 CRT，等价做法是在兼容重试仍缺 std:: 符号时显式补 `libcpmt.lib`
    // （按 -LIBPATH 解析到 VC6 目录；不按支持库名特判）。只在确有需要时
    // 追加，避免无谓拉入 delop.obj 与 nafxcw(afxmem.obj) 冲突（LNK2005）。
    bool cpp_retry_done = false;
    if (needs_vc6_cpp_runtime(retry.unresolved_names) &&
        common::path_exists(
            join_path(compat.paths.vc_lib_dir, "libcpmt.lib")) &&
        !contains_argument(compat.extra_arguments, "libcpmt.lib")) {
        LinkRequest cpp_compat = compat;
        cpp_compat.extra_arguments.push_back("libcpmt.lib");
        LinkResult cpp_retry = run_link_once(cpp_compat);
        cpp_retry.vc6_compat_attempted = true;
        cpp_retry_done = true;
        if (cpp_retry.started && cpp_retry.exit_code == 0) {
            cpp_retry.vc6_compat = true;
            return cpp_retry;
        }
        retry = std::move(cpp_retry);
    }
    LinkResult result = primary;
    result.vc6_compat_attempted = true;
    // 兼容重试也失败：把重试命令行与输出附在首次诊断后，避免只剩
    // “重试失败”而没有可供定位的链接器原文。
    result.output += "\n[ecxx] VC6 CRT 兼容重试失败（link_exit=";
    result.output += std::to_string(retry.exit_code);
    result.output += cpp_retry_done ? "，已补 libcpmt" : "";
    result.output += "）\n[ecxx] retry command=";
    result.output += retry.command_line;
    result.output += "\n";
    if (!retry.output.empty()) result.output += retry.output;
    // 合并两次尝试的未解析符号（C++ CRT 只可能出现在首次尝试，静态别名
    // 可能两次都出现）。
    result.unresolved_names = unresolved_symbol_names(result.output);
    return result;
}

}  // namespace

bool libraries_reference_vc6_cpp_runtime(
    const std::vector<std::string>& library_paths) {
    bool referenced = false;
    bool defined = false;
    for (const std::string& path : library_paths) {
        // 依赖库可能以 Bare 名称出现（由 -LIBPATH 解析），这里只扫描能
        // 直接读取的完整路径。
        if (path.empty() || !common::path_exists(path)) continue;
        auto file = common::read_all(path);
        if (!file.ok()) continue;
        scan_coff_archive(file.value(), referenced, defined);
        // 不能提前返回：若另一个输入库自身定义该符号，VC2010 库序仍可能
        // 成功，此时不应切换到 VC6 库序。
    }
    return referenced && !defined;
}

LinkResult link_object(const LinkRequest& request) {
    // W36b：默认 VC6 已经以 VC6 库序链接，旧“VC2010 首次失败后换 VC6”
    // 兼容重试不再适用（否则只是重复同一命令）。显式 VC2010 profile 保留。
    if (request.paths.linker_family == LinkerFamily::kVc6) {
        return run_link_once(request);
    }
    // G2c：仅多支持库工程（旧 VC6 静态库）才做兼容重试；已切到 VC6 库
    // 目录、调用方禁用或本机无 VC6 库目录时不再重试，避免递归/重复工作。
    const bool compat_possible =
        request.allow_vc6_compat && !request.extra_libraries.empty() &&
        request.paths.vc_lib_dir != request.paths.vc6_lib_dir &&
        common::path_exists(request.paths.vc6_lib_dir);

    // R15-7：输入静态库引用 VC6 专属 C++ 运行库符号时，VC2010 库序的首次
    // 链接必然以 LNK2019/LNK2001 + LNK1120 失败。此时直接以 VC6 库序链接，
    // 省掉一次注定失败的 link.exe（client/接单实测约 0.38–0.44s）。
    // 判定只看库内容，不按工程名/库名特判。
    if (compat_possible &&
        libraries_reference_vc6_cpp_runtime(request.extra_libraries)) {
        LinkRequest compat = make_vc6_compat_request(request);
        LinkResult compat_result = run_link_once(compat);
        compat_result.vc6_compat_attempted = true;
        if (compat_result.started && compat_result.exit_code == 0) {
            compat_result.vc6_compat = true;
            return compat_result;
        }
        // W9：link.exe 超时不是符号失败，禁止再跑一次注定再超时的链接。
        if (compat_result.timed_out) return compat_result;
        // 预判路径失败（例如 VC6 库序引入其它冲突）：回到原有“先 VC2010”
        // 顺序，保留历史诊断与 cli 的 VC6 链接器最后回退。
        LinkResult primary = run_link_once(request);
        if (primary.started && primary.exit_code == 0) return primary;
        if (primary.timed_out) return primary;
        if (!has_symbol_failure(primary)) return primary;
        return merge_vc6_retry_failure(primary, compat,
                                       std::move(compat_result));
    }

    LinkResult result = run_link_once(request);
    if (result.started && result.exit_code == 0) return result;
    // W9：超时不重试（不是符号错误），直接带 124/诊断返回。
    if (result.timed_out) return result;
    if (!compat_possible) return result;
    if (!has_symbol_failure(result)) return result;

    result.vc6_compat_attempted = true;
    LinkRequest compat = make_vc6_compat_request(request);
    LinkResult retry = run_link_once(compat);
    retry.vc6_compat_attempted = true;
    if (retry.started && retry.exit_code == 0) {
        retry.vc6_compat = true;
        return retry;
    }
    return merge_vc6_retry_failure(result, compat, std::move(retry));
}

bool make_pe_timestamp_deterministic(const std::string& path,
                                     std::string* error) {
    const auto fail_with = [error](std::string message) {
        if (error != nullptr) *error = std::move(message);
        return false;
    };
    auto file = common::read_all(path);
    if (!file.ok()) {
        return fail_with("读取产物失败: " + file.status().to_string());
    }
    std::vector<std::uint8_t>& data = file.value();
    if (data.size() < 0x40 || data[0] != 'M' || data[1] != 'Z') {
        return fail_with("不是 MZ 可执行文件");
    }
    const std::uint32_t pe = read_le_u32(data, 0x3C);
    // PE 签名 4B + COFF 文件头 20B + PE32 可选头前 70B（含 CheckSum）。
    if (pe > data.size() || data.size() - pe < 4 + 20 + 70) {
        return fail_with("PE 头偏移越界");
    }
    if (data[pe] != 'P' || data[pe + 1] != 'E' || data[pe + 2] != 0 ||
        data[pe + 3] != 0) {
        return fail_with("缺少 PE 签名");
    }
    const std::size_t optional = pe + 24;
    if (data[optional] != 0x0B || data[optional + 1] != 0x01) {
        return fail_with("不是 PE32 可选头");
    }
    const std::size_t timestamp = pe + 8;  // COFF FileHeader.TimeDateStamp
    const std::size_t checksum_offset = optional + 64;
    write_le_u32(data, timestamp, 0);

    // VC2010 link.exe 还会把 PE 导出目录（DataDirectory[0]）的
    // TimeDateStamp 写成当前时间，导致同源两次编译仍差 1–4 字节。
    // 按 PE32 可选头/节表把导出 RVA 映射到文件偏移后清零 +4 的 DWORD。
    // 所有边界都严格校验：畸形 PE 不写、不越界。
    const std::size_t section_count = read_le_u16(data, pe + 6);
    const std::size_t optional_size = read_le_u16(data, pe + 20);
    // NumberOfRvaAndSizes 在 optional+92，DataDirectory 从 optional+96 起。
    if (optional_size >= 96 && optional + 96 <= data.size()) {
        const std::uint32_t directory_count =
            read_le_u32(data, optional + 92);
        if (directory_count > 0 && optional + 96 + 8 <= data.size()) {
            const std::uint32_t export_rva =
                read_le_u32(data, optional + 96);
            const std::uint32_t export_size =
                read_le_u32(data, optional + 100);
            if (export_rva != 0 && export_size != 0) {
                const std::size_t section_table =
                    optional + optional_size;
                if (section_table <= data.size() &&
                    section_count <=
                        (data.size() - section_table) / 40) {
                    bool mapped = false;
                    for (std::size_t i = 0; i < section_count; ++i) {
                        const std::size_t entry = section_table + i * 40;
                        const std::uint32_t virtual_size =
                            read_le_u32(data, entry + 8);
                        const std::uint32_t virtual_address =
                            read_le_u32(data, entry + 12);
                        const std::uint32_t raw_size =
                            read_le_u32(data, entry + 16);
                        const std::uint32_t raw_pointer =
                            read_le_u32(data, entry + 20);
                        if (export_rva < virtual_address) continue;
                        const std::uint64_t delta =
                            static_cast<std::uint64_t>(export_rva) -
                            virtual_address;
                        const std::uint32_t span =
                            virtual_size > raw_size ? virtual_size : raw_size;
                        if (delta >= span) continue;
                        const std::uint64_t offset =
                            static_cast<std::uint64_t>(raw_pointer) + delta;
                        // 导出目录 TimeDateStamp 在 +4，需要覆盖 +4..+8。
                        if (offset > data.size() ||
                            data.size() - offset < 8) {
                            continue;
                        }
                        write_le_u32(data, static_cast<std::size_t>(offset) + 4,
                                     0);
                        mapped = true;
                        break;
                    }
                    if (!mapped) {
                        return fail_with(
                            "PE 导出目录 RVA 无法映射到文件偏移");
                    }
                } else {
                    return fail_with("PE 节表越界");
                }
            }
        }
    }

    // 两个时间戳都清零后再重算校验和（顺序与 PE 规范一致）。
    const std::uint32_t checksum = read_le_u32(data, checksum_offset);
    if (checksum != 0) {
        write_le_u32(data, checksum_offset,
                     compute_pe_checksum(data, checksum_offset));
    }
    if (auto status = common::write_all(path, data); !status.ok()) {
        return fail_with("写回产物失败: " + status.to_string());
    }
    return true;
}

bool rewrite_pe_export_names_to_gbk(const std::string& path,
                                    std::string* error) {
    const auto fail_with = [error](std::string message) {
        if (error != nullptr) *error = std::move(message);
        return false;
    };
    auto file = common::read_all(path);
    if (!file.ok()) {
        return fail_with("读取产物失败: " + file.status().to_string());
    }
    std::vector<std::uint8_t>& data = file.value();
    if (data.size() < 0x40 || data[0] != 'M' || data[1] != 'Z') {
        return fail_with("不是 MZ 可执行文件");
    }
    const std::uint32_t pe = read_le_u32(data, 0x3C);
    if (pe > data.size() || data.size() - pe < 24 + 70) {
        return fail_with("PE 头偏移越界");
    }
    if (data[pe] != 'P' || data[pe + 1] != 'E' || data[pe + 2] != 0 ||
        data[pe + 3] != 0) {
        return fail_with("缺少 PE 签名");
    }
    const std::size_t optional = pe + 24;
    if (data[optional] != 0x0B || data[optional + 1] != 0x01) {
        return fail_with("不是 PE32 可选头");
    }
    const std::size_t section_count = read_le_u16(data, pe + 6);
    const std::size_t optional_size = read_le_u16(data, pe + 20);
    if (optional_size < 96 || optional + 96 > data.size()) {
        return fail_with("PE32 可选头过小");
    }
    const std::uint32_t directory_count = read_le_u32(data, optional + 92);
    if (directory_count == 0 || optional + 96 + 8 > data.size()) return true;
    const std::uint32_t export_rva = read_le_u32(data, optional + 96);
    const std::uint32_t export_size = read_le_u32(data, optional + 100);
    if (export_rva == 0 || export_size == 0) return true;  // 无导出表
    const std::size_t section_table = optional + optional_size;
    if (section_table > data.size() ||
        section_count > (data.size() - section_table) / 40) {
        return fail_with("PE 节表越界");
    }
    // RVA → 文件偏移；`need` 是本次访问的最小字节数（严格边界）。
    const auto map_rva = [&](std::uint32_t rva, std::size_t need,
                             std::size_t& out) -> bool {
        for (std::size_t i = 0; i < section_count; ++i) {
            const std::size_t entry = section_table + i * 40;
            const std::uint32_t virtual_size =
                read_le_u32(data, entry + 8);
            const std::uint32_t virtual_address =
                read_le_u32(data, entry + 12);
            const std::uint32_t raw_size = read_le_u32(data, entry + 16);
            const std::uint32_t raw_pointer = read_le_u32(data, entry + 20);
            if (rva < virtual_address) continue;
            const std::uint64_t delta =
                static_cast<std::uint64_t>(rva) - virtual_address;
            const std::uint32_t span =
                virtual_size > raw_size ? virtual_size : raw_size;
            if (delta >= span) continue;
            const std::uint64_t offset =
                static_cast<std::uint64_t>(raw_pointer) + delta;
            if (offset > data.size() || data.size() - offset < need) {
                return false;
            }
            out = static_cast<std::size_t>(offset);
            return true;
        }
        return false;
    };
    std::size_t export_offset = 0;
    if (!map_rva(export_rva, 40, export_offset)) {
        return fail_with("PE 导出目录 RVA 无法映射到文件偏移");
    }
    // 把一个 UTF-8 名称原地改写为 GBK（剩余字节补 NUL）。
    const auto rewrite_name_rva = [&](std::uint32_t name_rva) {
        std::size_t offset = 0;
        if (!map_rva(name_rva, 1, offset)) return;
        std::size_t end = offset;
        while (end < data.size() && data[end] != 0) ++end;
        if (end == data.size()) return;
        const std::string_view name(
            reinterpret_cast<const char*>(data.data() + offset),
            end - offset);
        auto gbk = common::utf8_to_gbk(name);
        if (!gbk.ok()) return;  // 非法 UTF-8（可能已是 ANSI）：保持原样
        if (gbk.value().size() > name.size()) return;  // 不应发生
        std::copy(gbk.value().begin(), gbk.value().end(),
                  data.begin() + static_cast<std::ptrdiff_t>(offset));
        std::fill(data.begin() + static_cast<std::ptrdiff_t>(
                      offset + gbk.value().size()),
                  data.begin() + static_cast<std::ptrdiff_t>(end), 0);
    };
    // 导出目录 Name（DLL 文件名）。
    rewrite_name_rva(read_le_u32(data, export_offset + 12));
    const std::uint32_t name_count = read_le_u32(data, export_offset + 24);
    const std::uint32_t names_rva = read_le_u32(data, export_offset + 32);
    if (name_count != 0 && names_rva != 0) {
        // 名称指针数组本身必须完整落在映射内。
        std::size_t names_offset = 0;
        if (!map_rva(names_rva,
                     static_cast<std::size_t>(name_count) * 4,
                     names_offset)) {
            return fail_with("PE 导出名指针表越界");
        }
        for (std::uint32_t i = 0; i < name_count; ++i) {
            rewrite_name_rva(
                read_le_u32(data, names_offset + static_cast<std::size_t>(i) * 4));
        }
        // 批 78：link.exe 按命令行的 UTF-8 字节序排好名称指针表；原地改写
        // 为 GBK 后顺序被破坏，而 GetProcAddress 对名称做二分查找，会导致
        // 部分中文导出名查不到。名称指针表与并行序号表按 GBK 字节无符号
        // 升序重排（ECL 的导出序号口径，dll-export-types.md §5.9）。
        if (name_count > 1) {
            const std::uint32_t ordinals_rva =
                read_le_u32(data, export_offset + 36);
            std::size_t ordinals_offset = 0;
            if (ordinals_rva == 0 ||
                !map_rva(ordinals_rva,
                         static_cast<std::size_t>(name_count) * 2,
                         ordinals_offset)) {
                return fail_with("PE 导出序号表越界");
            }
            struct ExportNameEntry {
                std::uint32_t name_rva = 0;
                std::uint16_t ordinal = 0;
                std::string bytes;
            };
            std::vector<ExportNameEntry> entries;
            entries.reserve(name_count);
            for (std::uint32_t i = 0; i < name_count; ++i) {
                ExportNameEntry entry;
                entry.name_rva = read_le_u32(
                    data, names_offset + static_cast<std::size_t>(i) * 4);
                entry.ordinal = read_le_u16(
                    data, ordinals_offset + static_cast<std::size_t>(i) * 2);
                std::size_t offset = 0;
                if (!map_rva(entry.name_rva, 1, offset)) {
                    return fail_with("PE 导出名 RVA 越界");
                }
                std::size_t end = offset;
                while (end < data.size() && data[end] != 0) ++end;
                if (end == data.size()) {
                    return fail_with("PE 导出名缺少 NUL");
                }
                entry.bytes.assign(
                    reinterpret_cast<const char*>(data.data() + offset),
                    end - offset);
                entries.push_back(std::move(entry));
            }
            std::sort(entries.begin(), entries.end(),
                      [](const ExportNameEntry& left,
                         const ExportNameEntry& right) {
                          return std::lexicographical_compare(
                              left.bytes.begin(), left.bytes.end(),
                              right.bytes.begin(), right.bytes.end(),
                              [](char a, char b) {
                                  return static_cast<unsigned char>(a) <
                                         static_cast<unsigned char>(b);
                              });
                      });
            for (std::uint32_t i = 0; i < name_count; ++i) {
                write_le_u32(
                    data,
                    names_offset + static_cast<std::size_t>(i) * 4,
                    entries[i].name_rva);
                const std::size_t entry =
                    ordinals_offset + static_cast<std::size_t>(i) * 2;
                data[entry] =
                    static_cast<std::uint8_t>(entries[i].ordinal & 0xFF);
                data[entry + 1] = static_cast<std::uint8_t>(
                    (entries[i].ordinal >> 8) & 0xFF);
            }
        }
    }
    if (auto status = common::write_all(path, data); !status.ok()) {
        return fail_with("写回产物失败: " + status.to_string());
    }
    return true;
}

}  // namespace ecxx::link
