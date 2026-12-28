// ecxx — e2t 父进程侧支持库窗口单元属性探测 IPC 实现。
#include "text/window_property_probe_client.h"

#include "common/encoding.h"
#include "common/file_io.h"
#include "common/json.h"
#include "common/stage_trace.h"
#include "text/egrid_gridhead.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <map>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecxx::text {
namespace {

// 默认跳过的危险库：wke（精易Web浏览器）CreateUnit 实测约 89s，期间可能弹
// 错误框；ExuiKrnln 已知 type0 CreateUnit 阻塞。默认跳过避免 e2t 超时/弹框。
constexpr std::string_view kDefaultProbeSkipLibs[] = {"wke", "ExuiKrnln"};

std::string ascii_lower(std::string_view text) {
    std::string out(text);
    for (char& ch : out) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return out;
}

std::string trim_ascii(std::string_view text) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    const auto is_space = [](char ch) {
        return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
    };
    while (begin < end && is_space(text[begin])) ++begin;
    while (end > begin && is_space(text[end - 1])) --end;
    return std::string(text.substr(begin, end - begin));
}

// 读取进程环境变量（区分“未设置”和“设置为空串”）：
// GetEnvironmentVariableA(NULL,0) 对存在但为空的变量返回 1（容纳 NUL），
// 未设置返回 0。用 SetEnvironmentVariableA 设置的变量也能立刻读到
// （CRT 的 getenv 视图不保证同步，测试里用 Windows API 更可靠）。
bool read_env_value(const char* name, std::string& out) {
    out.clear();
    const DWORD needed = GetEnvironmentVariableA(name, nullptr, 0);
    if (needed == 0) return false;
    std::vector<char> buffer(static_cast<std::size_t>(needed), '\0');
    const DWORD written =
        GetEnvironmentVariableA(name, buffer.data(), needed);
    if (written == 0 && needed > 1) return false;
    out.assign(buffer.data(), static_cast<std::size_t>(written));
    return true;
}

std::uint32_t read_le_u32(std::span<const std::uint8_t> bytes,
                         std::size_t offset) {
    return static_cast<std::uint32_t>(bytes[offset]) |
           (static_cast<std::uint32_t>(bytes[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(bytes[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
}

// eGrid 非默认 GridHead 块：块总长 = 136 + GH 载荷长度，载荷在偏移 136，
// 且载荷 decode→encode 逐字节无损。布局见 form-egrid-extension.md §11.3。
bool is_egrid_gridhead_extension(std::string_view lib,
                                 std::span<const std::uint8_t> block) {
    if (!is_egrid_lib_name(lib)) return false;
    if (block.size() < 136) return false;
    const std::uint32_t length = read_le_u32(block, 132);
    if (length <= 8) return false;  // 默认 GH（len=8）走严格逐字节比较
    if (static_cast<std::uint64_t>(136) + length != block.size()) return false;
    EGridGridHead head;
    std::string error;
    return is_egrid_gridhead(block.subspan(136, length), head, error);
}

const char kHexDigits[] = "0123456789ABCDEF";

std::string hex_encode(std::span<const std::uint8_t> bytes) {
    std::string text;
    text.reserve(bytes.size() * 2);
    for (const std::uint8_t byte : bytes) {
        text.push_back(kHexDigits[byte >> 4]);
        text.push_back(kHexDigits[byte & 0x0F]);
    }
    return text;
}

bool hex_decode(std::string_view text, std::vector<std::uint8_t>& out) {
    if (text.size() % 2 != 0) return false;
    const auto nibble = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };
    out.clear();
    out.reserve(text.size() / 2);
    for (std::size_t i = 0; i + 1 < text.size(); i += 2) {
        const int high = nibble(text[i]);
        const int low = nibble(text[i + 1]);
        if (high < 0 || low < 0) return false;
        out.push_back(static_cast<std::uint8_t>((high << 4) | low));
    }
    return true;
}

std::string probe_key(std::uint32_t type_code,
                      std::span<const std::uint8_t> block) {
    std::string key = std::to_string(type_code);
    key.push_back(':');
    key.append(hex_encode(block));
    return key;
}

std::string type_key(std::uint32_t type_code) {
    return std::to_string(type_code);
}

bool executable_path(std::wstring& out) {
    std::wstring buffer(MAX_PATH + 1, L'\0');
    for (;;) {
        const DWORD written = GetModuleFileNameW(
            nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (written == 0) return false;
        if (written < buffer.size()) {
            buffer.resize(written);
            out = std::move(buffer);
            return true;
        }
        buffer.resize(buffer.size() * 2);
    }
}

bool temp_directory(std::wstring& out) {
    std::vector<wchar_t> buffer(MAX_PATH + 1, L'\0');
    for (;;) {
        const DWORD length =
            GetTempPathW(static_cast<DWORD>(buffer.size()), buffer.data());
        if (length == 0) return false;
        if (length < buffer.size()) {
            out.assign(buffer.data(), length);
            return true;
        }
        buffer.resize(static_cast<std::size_t>(length) + 1);
    }
}

std::wstring quote_arg(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\"") == std::wstring::npos) {
        return arg;
    }
    std::wstring quoted;
    quoted.push_back(L'"');
    for (const wchar_t ch : arg) {
        if (ch == L'"') quoted.push_back(L'\\');
        quoted.push_back(ch);
    }
    quoted.push_back(L'"');
    return quoted;
}

std::wstring ascii_wide(std::string_view text) {
    std::wstring out;
    out.reserve(text.size());
    for (const char ch : text) {
        out.push_back(static_cast<wchar_t>(static_cast<unsigned char>(ch)));
    }
    return out;
}

// 临时文件：析构时删除，保证失败/超时路径也不留垃圾。
struct TempFile {
    std::wstring wide;
    std::string utf8;

    ~TempFile() {
        if (!wide.empty()) (void)DeleteFileW(wide.c_str());
    }
    TempFile() = default;
    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;
};

std::atomic<unsigned> g_temp_sequence{0};

bool make_temp_file(const std::wstring& base, std::wstring_view suffix,
                    TempFile& out) {
    std::wstring path = base;
    if (!path.empty() && path.back() != L'\\' && path.back() != L'/') {
        path.push_back(L'\\');
    }
    path += L"ecxx-winprop-";
    path += std::to_wstring(GetCurrentProcessId());
    path += L"-";
    path += std::to_wstring(g_temp_sequence.fetch_add(1));
    path.append(suffix.begin(), suffix.end());
    auto utf8 = common::wide_to_utf8(path);
    if (!utf8.ok()) return false;
    out.wide = std::move(path);
    out.utf8 = utf8.take();
    return true;
}

enum class ChildStatus { kOk, kSpawnFailed, kTimeout };

// 启动 `ecxx __winprop <mode> <request> <response>`，Job Object 收拢进程树，
// 硬超时后 TerminateJobObject/TerminateProcess。
ChildStatus run_winprop_child(const std::wstring& exe, std::string_view mode,
                              const std::wstring& request_path,
                              const std::wstring& response_path,
                              std::uint32_t timeout_ms, std::string& error) {
    std::wstring command = quote_arg(exe);
    command += L" __winprop ";
    command += ascii_wide(mode);
    command.push_back(L' ');
    command += quote_arg(request_path);
    command.push_back(L' ');
    command += quote_arg(response_path);

    SECURITY_ATTRIBUTES attributes{};
    attributes.nLength = sizeof(attributes);
    attributes.bInheritHandle = TRUE;
    HANDLE null_input = CreateFileW(
        L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &attributes,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE null_output = CreateFileW(
        L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &attributes,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (null_input == INVALID_HANDLE_VALUE ||
        null_output == INVALID_HANDLE_VALUE) {
        if (null_input != INVALID_HANDLE_VALUE) CloseHandle(null_input);
        if (null_output != INVALID_HANDLE_VALUE) CloseHandle(null_output);
        error = "无法打开 NUL 设备";
        return ChildStatus::kSpawnFailed;
    }

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = null_input;
    startup.hStdOutput = null_output;
    startup.hStdError = null_output;

    // KILL_ON_JOB_CLOSE：句柄关闭或 TerminateJobObject 都带走整棵树。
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

    std::vector<wchar_t> command_line(command.begin(), command.end());
    command_line.push_back(L'\0');

    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessW(
        exe.c_str(), command_line.data(), nullptr, nullptr, TRUE,
        creation_flags, nullptr, nullptr, &startup, &process);
    if (!created) {
        error = "CreateProcessW 失败（错误码 " +
                std::to_string(GetLastError()) + "）";
        if (job != nullptr) CloseHandle(job);
        CloseHandle(null_input);
        CloseHandle(null_output);
        return ChildStatus::kSpawnFailed;
    }
    if (job != nullptr &&
        !AssignProcessToJobObject(job, process.hProcess)) {
        // 旧系统已在不允许 breakaway 的 Job 中：放弃 Job，超时只杀主进程。
        CloseHandle(job);
        job = nullptr;
    }
    if (suspended &&
        ResumeThread(process.hThread) == static_cast<DWORD>(-1)) {
        const DWORD resume_error = GetLastError();
        (void)TerminateProcess(process.hProcess, 126);
        (void)WaitForSingleObject(process.hProcess, 5000);
        if (job != nullptr) CloseHandle(job);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        CloseHandle(null_input);
        CloseHandle(null_output);
        error = "无法恢复 __winprop 子进程主线程（错误码 " +
                std::to_string(resume_error) + "）";
        return ChildStatus::kSpawnFailed;
    }

    ChildStatus status = ChildStatus::kOk;
    const DWORD wait = WaitForSingleObject(process.hProcess, timeout_ms);
    if (wait == WAIT_TIMEOUT) {
        status = ChildStatus::kTimeout;
        if (job != nullptr) (void)TerminateJobObject(job, 124);
        (void)TerminateProcess(process.hProcess, 124);
        (void)WaitForSingleObject(process.hProcess, 5000);
        error = "支持库属性探测子进程超时（" +
                std::to_string(timeout_ms) + "ms）";
    } else {
        DWORD exit_code = 1;
        (void)GetExitCodeProcess(process.hProcess, &exit_code);
        if (exit_code != 0) {
            error = "__winprop 子进程退出码 " + std::to_string(exit_code);
        }
    }

    if (job != nullptr) CloseHandle(job);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    CloseHandle(null_input);
    CloseHandle(null_output);
    return status;
}

bool parse_property(const common::json::Value& item, ProbeProperty& out) {
    const common::json::Value* index = item.find("index");
    const common::json::Value* ud = item.find("ud");
    const common::json::Value* kind = item.find("kind");
    if (index == nullptr || !index->is_number() || ud == nullptr ||
        !ud->is_number() || kind == nullptr || !kind->is_string()) {
        return false;
    }
    out.index = static_cast<std::uint32_t>(index->as_int64(0));
    out.ud = static_cast<std::uint32_t>(ud->as_int64(0));
    const std::string& name = kind->as_string();
    const common::json::Value* value = item.find("value");
    const common::json::Value* text = item.find("text");
    const common::json::Value* bytes_hex = item.find("bytes_hex");
    const common::json::Value* bits = item.find("bits");
    if (name == "int32") {
        out.kind = ProbeValueKind::kInt32;
        out.i32 = static_cast<std::int32_t>(
            value != nullptr ? value->as_int64(0) : 0);
        return true;
    }
    if (name == "uint32") {
        out.kind = ProbeValueKind::kUInt32;
        out.u32 = static_cast<std::uint32_t>(
            value != nullptr ? value->as_int64(0) : 0);
        return true;
    }
    if (name == "double") {
        out.kind = ProbeValueKind::kDouble;
        out.f64 = value != nullptr ? value->as_number(0.0) : 0.0;
        if (bits != nullptr && bits->is_string()) {
            std::vector<std::uint8_t> raw;
            if (!hex_decode(bits->as_string(), raw) || raw.size() != 8) {
                return false;
            }
            std::memcpy(out.raw8.data(), raw.data(), 8);
        } else {
            std::memcpy(out.raw8.data(), &out.f64, 8);
        }
        return true;
    }
    if (name == "date") {
        out.kind = ProbeValueKind::kDate;
        if (bits == nullptr || !bits->is_string()) return false;
        std::vector<std::uint8_t> raw;
        if (!hex_decode(bits->as_string(), raw) || raw.size() != 8) {
            return false;
        }
        std::memcpy(out.raw8.data(), raw.data(), 8);
        return true;
    }
    if (name == "bool") {
        out.kind = ProbeValueKind::kBool;
        out.boolean = value != nullptr && value->as_bool(false);
        return true;
    }
    if (name == "text") {
        out.kind = ProbeValueKind::kText;
        if (text != nullptr && text->is_string()) {
            out.text = text->as_string();
        }
        return true;
    }
    if (name == "bytes") {
        out.kind = ProbeValueKind::kBytes;
        if (bytes_hex != nullptr && bytes_hex->is_string()) {
            if (!hex_decode(bytes_hex->as_string(), out.bytes)) return false;
        }
        return true;
    }
    return false;
}

// 探测值 → 写请求更新（验证重建时使用；t2e 的 JSON 映射结果等价）。
ProbeUpdate property_to_update(const ProbeProperty& property) {
    ProbeUpdate update;
    update.index = property.index;
    update.kind = property.kind;
    update.i32 = property.i32;
    update.u32 = property.u32;
    update.f64 = property.f64;
    update.boolean = property.boolean;
    update.raw8 = property.raw8;
    update.text = property.text;
    update.bytes = property.bytes;
    return update;
}

bool parse_block(const common::json::Value& entry, ProbeBlock& out) {
    out = ProbeBlock{};
    const common::json::Value* ok = entry.find("ok");
    if (ok == nullptr || !ok->is_bool() || !ok->as_bool()) return false;
    const common::json::Value* properties = entry.find("properties");
    if (properties == nullptr || !properties->is_array()) return false;
    out.properties.reserve(properties->items().size());
    for (const common::json::Value& item : properties->items()) {
        if (!item.is_object()) return false;
        ProbeProperty property;
        if (!parse_property(item, property)) return false;
        out.properties.push_back(std::move(property));
    }
    out.ok = true;
    return true;
}

// 写请求 JSON → 临时文件 → 子进程 → 读回响应数组。任何 IO/进程失败
// 返回 false 并写 error。
bool run_request(const std::wstring& exe, const std::wstring& temp_base,
                 std::string_view mode, const common::json::Value& request,
                 std::uint32_t timeout_ms, common::json::Value& response,
                 std::string& error, std::string_view label = "request") {
    const bool trace = common::stage_trace_enabled();
    auto trace_clock = common::StageClock::now();
    TempFile request_file;
    TempFile response_file;
    if (!make_temp_file(temp_base, L".req.json", request_file) ||
        !make_temp_file(temp_base, L".resp.json", response_file)) {
        error = "无法生成临时文件名";
        return false;
    }
    const std::string serialized = common::json::serialize(request, 0);
    const std::span<const std::uint8_t> request_bytes(
        reinterpret_cast<const std::uint8_t*>(serialized.data()),
        serialized.size());
    const common::Status written =
        common::write_all(request_file.utf8, request_bytes);
    if (!written.ok()) {
        error = "写请求失败: " + written.to_string();
        return false;
    }
    const auto after_write = common::StageClock::now();
    const ChildStatus status = run_winprop_child(
        exe, mode, request_file.wide, response_file.wide, timeout_ms, error);
    const auto after_spawn = common::StageClock::now();
    if (status != ChildStatus::kOk) {
        if (trace) {
            std::fprintf(stderr,
                         "probe.run_request label=%.*s req_bytes=%zu "
                         "serialize=%.3fms spawn=%.3fms ok=0\n",
                         static_cast<int>(label.size()), label.data(),
                         serialized.size(),
                         common::stage_ms(trace_clock, after_write),
                         common::stage_ms(after_write, after_spawn));
        }
        return false;
    }

    auto bytes = common::read_all(response_file.utf8);
    if (!bytes.ok()) {
        if (error.empty()) error = "响应缺失";
        return false;
    }
    const auto after_read = common::StageClock::now();
    const std::string_view text(
        reinterpret_cast<const char*>(bytes.value().data()),
        bytes.value().size());
    auto parsed = common::json::parse(text);
    if (!parsed.ok() || !parsed.value().is_array()) {
        error = "响应 JSON 非法";
        return false;
    }
    const auto after_parse = common::StageClock::now();
    response = parsed.take();
    if (trace) {
        std::fprintf(stderr,
                     "probe.run_request label=%.*s mode=%.*s req_bytes=%zu "
                     "resp_bytes=%zu serialize=%.3fms spawn=%.3fms "
                     "read=%.3fms parse=%.3fms\n",
                     static_cast<int>(label.size()), label.data(),
                     static_cast<int>(mode.size()), mode.data(),
                     serialized.size(), bytes.value().size(),
                     common::stage_ms(trace_clock, after_write),
                     common::stage_ms(after_write, after_spawn),
                     common::stage_ms(after_spawn, after_read),
                     common::stage_ms(after_read, after_parse));
        // 汇总子进程内写入 response 的 timing 字段。
        std::map<std::string, double> child_timing;
        std::size_t timed_entries = 0;
        for (const common::json::Value& entry : response.items()) {
            if (!entry.is_object()) continue;
            const common::json::Value* timing = entry.find("timing");
            if (timing == nullptr || !timing->is_object()) continue;
            ++timed_entries;
            for (const auto& [key, value] : timing->members()) {
                if (value.is_number()) child_timing[key] += value.as_number();
            }
        }
        if (timed_entries != 0) {
            std::string line = "probe.child label=" + std::string(label) +
                               " entries=" + std::to_string(timed_entries);
            for (const auto& [key, value] : child_timing) {
                char buffer[128];
                std::snprintf(buffer, sizeof(buffer), " %s=%.3f",
                              key.c_str(), value);
                line += buffer;
            }
            line += "\n";
            std::fputs(line.c_str(), stderr);
        }
    }
    return true;
}

}  // namespace

std::vector<std::string> parse_probe_skip_libraries(std::string_view spec) {
    std::vector<std::string> out;
    std::size_t start = 0;
    for (;;) {
        const std::size_t end = spec.find(';', start);
        const std::string_view part =
            spec.substr(start, end == std::string_view::npos
                                   ? std::string_view::npos
                                   : end - start);
        std::string name = trim_ascii(part);
        if (!name.empty()) out.push_back(std::move(name));
        if (end == std::string_view::npos) break;
        start = end + 1;
    }
    return out;
}

std::vector<std::string> probe_skip_libraries() {
    std::string spec;
    if (read_env_value("ECXX_PROBE_SKIP_LIBS", spec)) {
        return parse_probe_skip_libraries(spec);
    }
    std::vector<std::string> out;
    out.reserve(std::size(kDefaultProbeSkipLibs));
    for (const std::string_view name : kDefaultProbeSkipLibs) {
        out.emplace_back(name);
    }
    return out;
}

bool is_probe_skipped_library(std::string_view lib_short_name) {
    const std::string lowered = ascii_lower(lib_short_name);
    for (const std::string& skipped : probe_skip_libraries()) {
        if (ascii_lower(skipped) == lowered) return true;
    }
    return false;
}

bool probe_error_is_timeout(std::string_view error) {
    return error.find("超时") != std::string_view::npos;
}

std::uint32_t probe_retry_timeout_ms(std::uint32_t remaining_budget_ms,
                                     std::uint32_t per_item_ms) {
    if (remaining_budget_ms == 0 || per_item_ms == 0) return 0;
    return remaining_budget_ms < per_item_ms ? remaining_budget_ms : per_item_ms;
}

bool WindowPropertyProbe::probe(const std::vector<ProbeItem>& items,
                                std::string& warning) {
    const bool trace = common::stage_trace_enabled();
    auto trace_clock = common::StageClock::now();
    const auto trace_mark = [&](const char* name) {
        if (!trace) return;
        const auto now = common::StageClock::now();
        std::fprintf(stderr, "probe.%s=%.3fms\n", name,
                     common::stage_ms(trace_clock, now));
        trace_clock = now;
    };
    // 去重：同一 (type_code, block) 只探测一次。默认跳过危险库的条目：
    // 它们既不进入真实块探测，也不产生默认块/默认块 write 请求。
    std::vector<ProbeItem> unique;
    std::vector<std::string> unique_keys;
    std::vector<std::string> skipped_libs;
    {
        // 环境变量每次 probe() 入口读一次（测试会在进程内改值），
        // 避免对每个条目重复 GetEnvironmentVariableA + 构造列表。
        std::vector<std::string> skip_lower;
        for (const std::string& name : probe_skip_libraries()) {
            skip_lower.push_back(ascii_lower(name));
        }
        const auto library_skipped = [&skip_lower](std::string_view lib) {
            const std::string lowered = ascii_lower(lib);
            for (const std::string& skipped : skip_lower) {
                if (skipped == lowered) return true;
            }
            return false;
        };
        std::unordered_set<std::string> seen;
        unique.reserve(items.size());
        unique_keys.reserve(items.size());
        for (const ProbeItem& item : items) {
            if (item.lib.empty() || item.block.empty()) continue;
            if (library_skipped(item.lib)) {
                bool recorded = false;
                for (const std::string& name : skipped_libs) {
                    if (name == item.lib) {
                        recorded = true;
                        break;
                    }
                }
                if (!recorded) skipped_libs.push_back(item.lib);
                continue;
            }
            std::string key = probe_key(item.type_code, item.block);
            if (!seen.insert(key).second) continue;
            unique.push_back(item);
            unique_keys.push_back(std::move(key));
        }
    }
    trace_mark("dedup");
    if (trace) {
        std::fprintf(stderr, "probe.counts input=%zu unique=%zu skipped=%zu\n",
                     items.size(), unique.size(), skipped_libs.size());
    }
    std::string verbose_value;
    if (!skipped_libs.empty() &&
        read_env_value("ECXX_PROBE_VERBOSE", verbose_value)) {
        std::string note = "跳过探测库: ";
        for (std::size_t i = 0; i < skipped_libs.size(); ++i) {
            if (i != 0) note += ", ";
            note += skipped_libs[i];
        }
        warning = std::move(note);
    }
    if (unique.empty()) return true;

    std::wstring exe;
    std::wstring temp_base;
    if (!executable_path(exe) || exe.empty()) {
        warning = "无法定位 ecxx 可执行文件";
        return false;
    }
    if (!temp_directory(temp_base) || temp_base.empty()) {
        warning = "无法定位临时目录";
        return false;
    }

    struct PlanEntry {
        bool is_default = false;
        std::uint32_t type_code = 0;
        std::size_t unique_index = 0;
        std::string key;
        std::vector<std::uint8_t> block;
    };
    std::vector<PlanEntry> plan;
    plan.reserve(unique.size() * 2);
    std::unordered_map<std::uint32_t, std::string> type_lib;
    common::json::Value read_request = common::json::Value::array();

    for (std::size_t ui = 0; ui < unique.size(); ++ui) {
        const ProbeItem& item = unique[ui];
        type_lib.emplace(item.type_code, item.lib);
        PlanEntry entry;
        entry.type_code = item.type_code;
        entry.unique_index = ui;
        entry.key = unique_keys[ui];
        entry.block = item.block;
        common::json::Value request = common::json::Value::object();
        request.set("lib", common::json::Value::string(item.lib));
        request.set("type_code",
                    common::json::Value::integer(
                        static_cast<std::int64_t>(item.type_code)));
        // key 已在去重阶段编码过一次（type:HEX），此处复用其 hex 部分。
        const std::size_t colon = entry.key.find(':');
        request.set(
            "block_hex",
            common::json::Value::string(
                colon == std::string::npos
                    ? std::string()
                    : entry.key.substr(colon + 1)));
        read_request.push(std::move(request));
        plan.push_back(std::move(entry));
    }
    // 每个 (库, type) 追加一次空块默认值探测；同单元顺带导出当前版本默认块
    // （用于旧版本判断与全默认块识别，替代原先单独一次 write 子进程）。
    for (const auto& [type_code, lib] : type_lib) {
        PlanEntry entry;
        entry.is_default = true;
        entry.type_code = type_code;
        entry.key = type_key(type_code);
        common::json::Value request = common::json::Value::object();
        request.set("lib", common::json::Value::string(lib));
        request.set("type_code",
                    common::json::Value::integer(
                        static_cast<std::int64_t>(type_code)));
        request.set("block_hex", common::json::Value::string(""));
        request.set("with_block", common::json::Value::boolean(true));
        read_request.push(std::move(request));
        plan.push_back(std::move(entry));
    }
    trace_mark("build_read_req");
    if (trace) {
        std::fprintf(stderr, "probe.counts types=%zu plan=%zu\n",
                     type_lib.size(), plan.size());
    }

    std::vector<ProbeBlock> read_blocks(plan.size());
    std::vector<bool> read_done(plan.size(), false);
    std::vector<std::vector<std::uint8_t>> read_default_blocks(plan.size());
    std::vector<bool> read_default_block_ok(plan.size(), false);
    const auto capture_default_block =
        [&](std::size_t index, const common::json::Value& entry) {
            if (index >= plan.size() || !plan[index].is_default) return;
            const common::json::Value* hex = entry.find("block_hex");
            if (hex == nullptr || !hex->is_string()) return;
            std::vector<std::uint8_t> bytes;
            if (!hex_decode(hex->as_string(), bytes)) return;
            read_default_blocks[index] = std::move(bytes);
            read_default_block_ok[index] = true;
        };
    common::json::Value read_response;
    std::string error;
    if (run_request(exe, temp_base, "read", read_request, kProbeTimeoutMs,
                    read_response, error, "read")) {
        trace_mark("read_child");
        if (read_response.items().size() != plan.size()) {
            warning = "响应条目数与请求不一致";
            return false;
        }
        for (std::size_t i = 0; i < plan.size(); ++i) {
            (void)parse_block(read_response.items()[i], read_blocks[i]);
            capture_default_block(i, read_response.items()[i]);
            read_done[i] = true;
        }
        trace_mark("parse_read_resp");
    } else if (!probe_error_is_timeout(error)) {
        // 非超时失败（启动失败/响应缺失等）：沿用旧语义，整批回退。
        warning = error;
        return false;
    } else {
        // 批量超时：拆成单项逐一重试，只让超时/失败的条目不可用。
        // 单项超时 5s、总预算 60s，避免最坏 N×10s。
        trace_mark("read_child_timeout");
        std::uint32_t budget = kProbeRetryBudgetMs;
        std::size_t retried = 0;
        for (std::size_t i = 0; i < plan.size(); ++i) {
            const std::uint32_t timeout =
                probe_retry_timeout_ms(budget, kProbeSingleItemTimeoutMs);
            if (timeout == 0) continue;  // 预算耗尽：该条按失败处理
            common::json::Value single = common::json::Value::array();
            single.push(read_request.items()[i]);
            common::json::Value single_response;
            std::string item_error;
            const auto started = std::chrono::steady_clock::now();
            const bool ok = run_request(exe, temp_base, "read", single,
                                        timeout, single_response, item_error,
                                        "retry_read");
            const auto elapsed = std::chrono::duration_cast<
                std::chrono::milliseconds>(std::chrono::steady_clock::now() -
                                           started);
            const std::uint64_t spent =
                elapsed.count() < 0
                    ? 0
                    : static_cast<std::uint64_t>(elapsed.count());
            budget = spent >= budget
                         ? 0
                         : budget - static_cast<std::uint32_t>(spent);
            if (!ok || single_response.items().size() != 1) continue;
            ++retried;
            (void)parse_block(single_response.items()[0], read_blocks[i]);
            capture_default_block(i, single_response.items()[0]);
            read_done[i] = true;
        }
        if (trace) {
            std::fprintf(stderr, "probe.retry retried=%zu\n", retried);
        }
        std::size_t usable = 0;
        for (const ProbeBlock& block : read_blocks) {
            if (block.ok) ++usable;
        }
        if (usable == 0) {
            warning = error;
            return false;
        }
        const std::size_t failed = plan.size() - usable;
        if (failed != 0) {
            if (!warning.empty()) warning += "; ";
            warning += "属性探测部分项超时/失败（" +
                       std::to_string(failed) + " 项）";
        }
        trace_mark("retry_read");
    }
    std::unordered_set<std::uint32_t> writable_types;
    for (std::size_t i = 0; i < plan.size(); ++i) {
        if (plan[i].is_default || !read_done[i]) continue;
        if (read_blocks[i].ok) writable_types.insert(plan[i].type_code);
        blocks_[plan[i].key] = std::move(read_blocks[i]);
    }
    for (std::size_t i = 0; i < plan.size(); ++i) {
        if (!plan[i].is_default) continue;
        if (read_done[i]) defaults_[plan[i].key] = std::move(read_blocks[i]);
        // 与旧语义一致：只有存在可用真实块的类型才记录默认块。
        if (read_default_block_ok[i] &&
            writable_types.count(plan[i].type_code) != 0) {
            default_blocks_[type_key(plan[i].type_code)] =
                std::move(read_default_blocks[i]);
        }
    }
    trace_mark("store_read_resp");
    // 默认块已随 read 子进程同单元导出（不再起第二次默认块 write 子进程）。
    trace_mark("default_write");

    // 旧版本块：真实块与当前版本默认块首 4B 不同 → 整条不可用。
    for (const PlanEntry& entry : plan) {
        if (entry.is_default) continue;
        const auto found = default_blocks_.find(type_key(entry.type_code));
        if (found == default_blocks_.end()) continue;
        const std::vector<std::uint8_t>& default_block = found->second;
        bool current = entry.block.size() >= 4 && default_block.size() >= 4 &&
                       std::memcmp(entry.block.data(), default_block.data(), 4) ==
                           0;
        if (!current) {
            auto block = blocks_.find(entry.key);
            if (block != blocks_.end()) block->second.ok = false;
        }
    }
    trace_mark("version_check");

    // 重建验证：用探测出的非默认属性从空 base 写回（与 t2e 同策略：先结构型
    // 再标量），若不能逐字节还原原块，则该条目不可由 `属性` 重建（调用方回退
    // `扩展数据`）。这保证 e2t 输出的 `属性` 一定能被 t2e 动态还原。
    struct VerifyPlan {
        std::string key;
        std::size_t unique_index = 0;
        std::vector<ProbeUpdate> structural;
        std::vector<ProbeUpdate> scalar;
        std::vector<std::uint8_t> original;
        std::vector<std::uint8_t> base;
        bool have_block = false;
        bool bad = false;
        // eGrid 非默认 GridHead：库写不回 UD1024，重建块只保证标量前缀
        // （0..132）一致；GH 由 t2e 专用 codec splice，e2t 另行输出 `表头`。
        bool egrid_gridhead = false;
    };
    std::vector<VerifyPlan> verify;
    for (const PlanEntry& entry : plan) {
        if (entry.is_default) continue;
        const auto block = blocks_.find(entry.key);
        if (block == blocks_.end() || !block->second.ok) continue;
        VerifyPlan vp;
        vp.key = entry.key;
        vp.unique_index = entry.unique_index;
        vp.original = entry.block;
        {
            const auto lib = type_lib.find(entry.type_code);
            vp.egrid_gridhead =
                lib != type_lib.end() &&
                is_egrid_gridhead_extension(lib->second, entry.block);
        }
        const auto defaults = defaults_.find(type_key(entry.type_code));
        const bool has_defaults =
            defaults != defaults_.end() && defaults->second.ok;
        for (const ProbeProperty& property : block->second.properties) {
            if (has_defaults) {
                const ProbeProperty* fallback = nullptr;
                for (const ProbeProperty& candidate :
                     defaults->second.properties) {
                    if (candidate.index == property.index) {
                        fallback = &candidate;
                        break;
                    }
                }
                if (fallback != nullptr &&
                    probe_values_equal(property, *fallback)) {
                    continue;
                }
            }
            ProbeUpdate update = property_to_update(property);
            if (update.kind == ProbeValueKind::kBytes ||
                update.kind == ProbeValueKind::kText) {
                vp.structural.push_back(std::move(update));
            } else {
                vp.scalar.push_back(std::move(update));
            }
        }
        verify.push_back(std::move(vp));
    }
    trace_mark("verify_plan");
    if (trace) {
        std::size_t structural_total = 0;
        std::size_t scalar_total = 0;
        for (const VerifyPlan& vp : verify) {
            structural_total += vp.structural.size();
            scalar_total += vp.scalar.size();
        }
        std::fprintf(stderr,
                     "probe.counts verify=%zu structural=%zu scalar=%zu\n",
                     verify.size(), structural_total, scalar_total);
    }
    if (!verify.empty()) {
        auto make_item = [](const ProbeItem& source,
                            const std::vector<ProbeUpdate>& updates,
                            std::vector<std::uint8_t> base) {
            ProbeWriteItem item;
            item.lib = source.lib;
            item.type_code = source.type_code;
            item.base_block = std::move(base);
            item.updates = updates;
            return item;
        };
        // 阶段 1：结构型属性。
        std::vector<ProbeWriteItem> phase1;
        std::vector<std::size_t> phase1_plans;
        for (std::size_t i = 0; i < verify.size(); ++i) {
            if (!verify[i].structural.empty() ||
                (verify[i].structural.empty() && verify[i].scalar.empty())) {
                // 原始 ProbeItem 下标在 VerifyPlan 构造时已记录，
                // 避免 O(V×N) 重复扫描/整块 hex 编码。
                if (verify[i].unique_index >= unique.size()) {
                    verify[i].bad = true;
                    continue;
                }
                const ProbeItem& source = unique[verify[i].unique_index];
                if (source.type_code == 0) {
                    verify[i].bad = true;
                    continue;
                }
                phase1.push_back(
                    make_item(source, verify[i].structural, {}));
                phase1_plans.push_back(i);
            }
        }
        trace_mark("phase1_plan");
        if (trace) {
            std::fprintf(stderr, "probe.counts phase1=%zu\n", phase1.size());
        }
        std::string verify_warning;
        if (!phase1.empty()) {
            std::vector<ProbeWriteBlock> results;
            if (!write(phase1, results, verify_warning)) {
                for (const std::size_t i : phase1_plans) {
                    verify[i].bad = true;
                }
            } else {
                for (std::size_t i = 0; i < results.size(); ++i) {
                    VerifyPlan& plan = verify[phase1_plans[i]];
                    if (!results[i].ok) {
                        plan.bad = true;
                        continue;
                    }
                    plan.base = std::move(results[i].block);
                    plan.have_block = true;
                }
            }
        }
        trace_mark("phase1_write");
        // 阶段 2：标量属性（以阶段 1 块为 base；仅标量时 base 为空）。
        std::vector<ProbeWriteItem> phase2;
        std::vector<std::size_t> phase2_plans;
        for (std::size_t i = 0; i < verify.size(); ++i) {
            if (verify[i].bad || verify[i].scalar.empty()) continue;
            if (verify[i].unique_index >= unique.size()) {
                verify[i].bad = true;
                continue;
            }
            const ProbeItem& source = unique[verify[i].unique_index];
            if (source.type_code == 0) {
                verify[i].bad = true;
                continue;
            }
            std::vector<std::uint8_t> base;
            if (verify[i].have_block) base = verify[i].base;
            phase2.push_back(make_item(source, verify[i].scalar,
                                       std::move(base)));
            phase2_plans.push_back(i);
        }
        trace_mark("phase2_plan");
        if (trace) {
            std::fprintf(stderr, "probe.counts phase2=%zu\n", phase2.size());
        }
        if (!phase2.empty()) {
            std::vector<ProbeWriteBlock> results;
            if (!write(phase2, results, verify_warning)) {
                for (const std::size_t i : phase2_plans) {
                    verify[i].bad = true;
                }
            } else {
                for (std::size_t i = 0; i < results.size(); ++i) {
                    VerifyPlan& plan = verify[phase2_plans[i]];
                    if (!results[i].ok) {
                        plan.bad = true;
                        continue;
                    }
                    plan.base = std::move(results[i].block);
                    plan.have_block = true;
                }
            }
        }
        trace_mark("phase2_write");
        for (const VerifyPlan& plan : verify) {
            bool bad = plan.bad || !plan.have_block;
            if (!bad && plan.egrid_gridhead) {
                // 库写不回 UD1024：只要求标量前缀（0..132）一致；GH 之后由
                // t2e 专用 codec splice，e2t 会另外输出 `表头` 对象。
                bad = plan.base.size() < 132 ||
                      !std::equal(plan.original.begin(),
                                  plan.original.begin() + 132,
                                  plan.base.begin());
            } else if (!bad) {
                bad = plan.base != plan.original;
            }
            if (bad) {
                auto block = blocks_.find(plan.key);
                if (block != blocks_.end()) block->second.ok = false;
            }
        }
        trace_mark("final_compare");
    }
    return true;
}

const ProbeBlock* WindowPropertyProbe::find(
    std::uint32_t type_code, std::span<const std::uint8_t> block) const {
    const auto found = blocks_.find(probe_key(type_code, block));
    if (found == blocks_.end() || !found->second.ok) return nullptr;
    return &found->second;
}

const ProbeBlock* WindowPropertyProbe::find_default(
    std::uint32_t type_code) const {
    const auto found = defaults_.find(type_key(type_code));
    if (found == defaults_.end() || !found->second.ok) return nullptr;
    return &found->second;
}

const std::vector<std::uint8_t>* WindowPropertyProbe::default_block(
    std::uint32_t type_code) const {
    const auto found = default_blocks_.find(type_key(type_code));
    if (found == default_blocks_.end()) return nullptr;
    return &found->second;
}

namespace {

const char* probe_update_kind_name(ProbeValueKind kind) {
    switch (kind) {
        case ProbeValueKind::kInt32: return "int32";
        case ProbeValueKind::kUInt32: return "uint32";
        case ProbeValueKind::kDouble: return "double";
        case ProbeValueKind::kDate: return "date";
        case ProbeValueKind::kBool: return "bool";
        case ProbeValueKind::kText: return "text";
        case ProbeValueKind::kBytes: return "bytes";
    }
    return "int32";
}

common::json::Value probe_update_json(const ProbeUpdate& update) {
    common::json::Value object = common::json::Value::object();
    object.set("index", common::json::Value::integer(
                            static_cast<std::int64_t>(update.index)));
    object.set("kind", common::json::Value::string(
                           probe_update_kind_name(update.kind)));
    switch (update.kind) {
        case ProbeValueKind::kInt32:
            object.set("value", common::json::Value::integer(update.i32));
            break;
        case ProbeValueKind::kUInt32:
            object.set("value", common::json::Value::integer(
                                    static_cast<std::int64_t>(update.u32)));
            break;
        case ProbeValueKind::kBool:
            object.set("value", common::json::Value::boolean(update.boolean));
            break;
        case ProbeValueKind::kDouble:
        case ProbeValueKind::kDate:
            // 位模式优先：double 的 JSON number 可能丢失精确位。
            object.set("bits", common::json::Value::string(hex_encode(
                                    std::span<const std::uint8_t>(
                                        update.raw8.data(),
                                        update.raw8.size()))));
            break;
        case ProbeValueKind::kText:
            object.set("text", common::json::Value::string(update.text));
            break;
        case ProbeValueKind::kBytes:
            object.set("bytes_hex",
                       common::json::Value::string(hex_encode(update.bytes)));
            break;
    }
    return object;
}

}  // namespace

bool WindowPropertyProbe::write(const std::vector<ProbeWriteItem>& items,
                                std::vector<ProbeWriteBlock>& results,
                                std::string& warning) {
    results.assign(items.size(), ProbeWriteBlock{});
    if (items.empty()) return true;

    std::wstring exe;
    std::wstring temp_base;
    if (!executable_path(exe) || exe.empty()) {
        warning = "无法定位 ecxx 可执行文件";
        return false;
    }
    if (!temp_directory(temp_base) || temp_base.empty()) {
        warning = "无法定位临时目录";
        return false;
    }

    common::json::Value request = common::json::Value::array();
    for (const ProbeWriteItem& item : items) {
        common::json::Value entry = common::json::Value::object();
        entry.set("lib", common::json::Value::string(item.lib));
        entry.set("type_code",
                  common::json::Value::integer(
                      static_cast<std::int64_t>(item.type_code)));
        entry.set("base_hex",
                  common::json::Value::string(hex_encode(item.base_block)));
        common::json::Value updates = common::json::Value::array();
        for (const ProbeUpdate& update : item.updates) {
            updates.push(probe_update_json(update));
        }
        entry.set("updates", std::move(updates));
        request.push(std::move(entry));
    }

    common::json::Value response;
    std::string error;
    if (!run_request(exe, temp_base, "write", request, kProbeTimeoutMs,
                     response, error, "write")) {
        warning = error;
        return false;
    }
    if (response.items().size() != items.size()) {
        warning = "响应条目数与请求不一致";
        return false;
    }
    for (std::size_t i = 0; i < items.size(); ++i) {
        const common::json::Value& entry = response.items()[i];
        ProbeWriteBlock& result = results[i];
        const common::json::Value* ok = entry.find("ok");
        if (ok == nullptr || !ok->is_bool() || !ok->as_bool()) {
            const common::json::Value* message = entry.find("error");
            result.ok = false;
            result.error = message != nullptr && message->is_string()
                               ? message->as_string()
                               : "写入失败（响应缺少 ok）";
            continue;
        }
        const common::json::Value* hex = entry.find("block_hex");
        if (hex == nullptr || !hex->is_string() ||
            !hex_decode(hex->as_string(), result.block)) {
            result.ok = false;
            result.error = "响应 block_hex 缺失或非法";
            continue;
        }
        result.ok = true;
    }
    return true;
}

}  // namespace ecxx::text
