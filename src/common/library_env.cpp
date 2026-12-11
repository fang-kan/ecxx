// ecxx — 支持库/模块/静态库统一降级搜索环境实现（W36）
//
// 只读注册表、只做词法路径规范化（GetFullPathNameW）；不做 realpath，
// 避免 UNC/网络盘阻塞。所有结果进程内缓存一次。
#include "common/library_env.h"

#include "common/encoding.h"
#include "common/file_io.h"
#include "common/text_util.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <mutex>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ecxx::common {
namespace {

constexpr std::size_t kMaxEnvChars = 32768;

struct EnvironmentState {
    std::vector<std::string> cli_homes;
    EnvironmentHomes homes;
    bool homes_ready = false;
    std::ostream* warning_stream = nullptr;
};

std::mutex& state_lock() {
    static std::mutex instance;
    return instance;
}

EnvironmentState& state() {
    static EnvironmentState instance;
    return instance;
}

std::string trim_path(std::string_view text) {
    return trim_ascii_copy(text, TrimAscii::kSpaceTabCrLf);
}

std::string strip_trailing_separators(std::string text) {
    while (text.size() > 1 && (text.back() == '\\' || text.back() == '/')) {
        // 保留盘符根 `D:\` 与 UNC 根 `\\`（后者极少）。
        if (text.size() == 3 && text[1] == ':') break;
        if (text.size() == 2 && text[0] == '\\' && text[1] == '\\') break;
        text.pop_back();
    }
    return text;
}

std::string read_environment_utf8(const wchar_t* name) {
    std::wstring buffer(kMaxEnvChars, L'\0');
    const DWORD length = GetEnvironmentVariableW(
        name, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) return {};
    auto utf8 = wide_to_utf8(std::wstring_view(buffer.data(), length));
    return utf8.ok() ? utf8.take() : std::string();
}

std::string executable_directory_utf8() {
    std::wstring buffer(MAX_PATH + 1, L'\0');
    for (;;) {
        const DWORD written = GetModuleFileNameW(
            nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (written == 0) return {};
        if (written < buffer.size()) {
            buffer.resize(written);
            break;
        }
        if (buffer.size() > 32768) return {};
        buffer.resize(buffer.size() * 2);
    }
    const std::size_t slash = buffer.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return {};
    auto utf8 = wide_to_utf8(std::wstring_view(buffer.data(), slash));
    return utf8.ok() ? utf8.take() : std::string();
}

// 读取注册表 `Path`（REG_SZ / REG_EXPAND_SZ）。三层顺序探测；首个可读者生效。
std::string read_registry_install_path(bool& found) {
    found = false;
    struct Candidate {
        HKEY root;
        const wchar_t* sub_key;
    };
    const Candidate candidates[] = {
        {HKEY_CURRENT_USER, L"Software\\FlySky\\E\\Install"},
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\FlySky\\E\\Install"},
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\FlySky\\E\\Install"},
    };
    for (const Candidate& candidate : candidates) {
        HKEY key = nullptr;
        if (RegOpenKeyExW(candidate.root, candidate.sub_key, 0, KEY_READ,
                          &key) != ERROR_SUCCESS) {
            continue;
        }
        DWORD type = 0;
        DWORD bytes = 0;
        LSTATUS status =
            RegQueryValueExW(key, L"Path", nullptr, &type, nullptr, &bytes);
        if (status != ERROR_SUCCESS || bytes == 0 ||
            (type != REG_SZ && type != REG_EXPAND_SZ)) {
            RegCloseKey(key);
            continue;
        }
        // bytes 含终止 NUL；多留一个 wchar_t 余量。
        std::vector<wchar_t> buffer(bytes / sizeof(wchar_t) + 1, L'\0');
        DWORD read_bytes = bytes;
        status = RegQueryValueExW(key, L"Path", nullptr, &type,
                                  reinterpret_cast<LPBYTE>(buffer.data()),
                                  &read_bytes);
        RegCloseKey(key);
        if (status != ERROR_SUCCESS) continue;
        std::wstring value(buffer.data());
        if (type == REG_EXPAND_SZ && !value.empty()) {
            const DWORD required =
                ExpandEnvironmentStringsW(value.c_str(), nullptr, 0);
            if (required != 0) {
                std::wstring expanded(required, L'\0');
                const DWORD written = ExpandEnvironmentStringsW(
                    value.c_str(), expanded.data(), required);
                if (written != 0 && written <= required) {
                    expanded.resize(written > 0 ? written - 1 : 0);
                    value = std::move(expanded);
                }
            }
        }
        auto utf8 = wide_to_utf8(value);
        if (!utf8.ok()) continue;
        std::string text = trim_path(utf8.value());
        if (text.empty()) continue;
        found = true;
        return text;
    }
    return {};
}

std::vector<std::string> split_semicolon(std::string_view text) {
    std::vector<std::string> parts;
    std::size_t position = 0;
    while (position <= text.size()) {
        std::size_t end = text.find(';', position);
        if (end == std::string_view::npos) end = text.size();
        std::string part = trim_path(text.substr(position, end - position));
        if (!part.empty()) parts.push_back(std::move(part));
        if (end == text.size()) break;
        position = end + 1;
    }
    return parts;
}

void append_unique_ci(std::vector<std::string>& dirs, std::string dir) {
    if (dir.empty()) return;
    const std::string lowered = ascii_lower_copy(dir);
    for (const std::string& existing : dirs) {
        if (ascii_lower_copy(existing) == lowered) return;
    }
    dirs.push_back(std::move(dir));
}

bool directory_contains_fne(std::string_view utf8_dir) {
    if (utf8_dir.empty()) return false;
    auto wide = utf8_to_wide(path_join(utf8_dir, "*.fne"));
    if (!wide.ok()) return false;
    WIN32_FIND_DATAW data{};
    HANDLE handle = FindFirstFileW(wide.value().c_str(), &data);
    if (handle == INVALID_HANDLE_VALUE) return false;
    bool found = false;
    do {
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            found = true;
            break;
        }
    } while (FindNextFileW(handle, &data) != 0);
    FindClose(handle);
    return found;
}

EnvironmentHomes build_environment_homes(
    const std::vector<std::string>& cli_homes) {
    EnvironmentHomes homes;
    // 根去重时保留首次来源（层级优先级 CLI > env > 注册表 > exe）。
    const auto add_root = [&homes](const std::string& dir,
                                   std::string_view source) {
        if (dir.empty()) return;
        const std::string lowered = ascii_lower_copy(dir);
        for (const std::string& existing : homes.roots) {
            if (ascii_lower_copy(existing) == lowered) return;
        }
        homes.roots.push_back(dir);
        homes.root_sources.emplace_back(source);
    };

    // 1. --e-home（显式，按命令行顺序）。
    for (const std::string& dir : cli_homes) add_root(dir, "cli");

    // 2. ECXX_E_HOME（`;` 分隔；非法条目 warning 后忽略）。
    for (const std::string& entry :
         split_semicolon(read_environment_utf8(L"ECXX_E_HOME"))) {
        const std::string normalized = normalize_directory(entry);
        if (normalized.empty() || !directory_exists(normalized)) {
            homes.warnings.push_back(
                "ECXX_E_HOME 目录不存在，已忽略: " + entry);
            continue;
        }
        add_root(normalized, "env");
    }

    // 3. 注册表：Path 是 lib 目录，IDE 根 = parent(Path)。
    bool registry_found = false;
    std::string registry_root;
    const std::string registry_raw = read_registry_install_path(registry_found);
    if (registry_found) {
        const std::string lib_dir = normalize_directory(registry_raw);
        if (!lib_dir.empty()) {
            const std::string root = parent_path(lib_dir);
            if (directory_exists(lib_dir) ||
                (!root.empty() && directory_exists(root))) {
                homes.registry_lib_dir = lib_dir;
                homes.registry_found = true;
                registry_root = root;
                if (!root.empty()) add_root(root, "registry");
            }
        }
    }

    // 4. ecxx.exe 所在目录。
    homes.executable_dir = normalize_directory(executable_directory_utf8());
    if (!homes.executable_dir.empty()) add_root(homes.executable_dir, "exe");

    // 派生：支持库（逐 root：root\lib → 注册表 Path 本身 → root 自身含
    // .fne 时的容错）。逐 root 交错保证 --e-home 指向 lib 目录时仍排在其
    // 后续 root（注册表/exe）之前。
    bool registry_lib_added = false;
    for (const std::string& root : homes.roots) {
        // root 本身就叫 lib（用户把 --e-home 指到 lib 目录）时不再拼
        // `lib\lib`；否则派生 `<root>\lib`。
        const bool root_is_lib =
            ascii_lower_copy(file_name(root)) == "lib";
        if (!root_is_lib) {
            append_unique_ci(homes.auto_lib_dirs, path_join(root, "lib"));
        }
        if (!homes.registry_lib_dir.empty() && !registry_lib_added &&
            ascii_lower_copy(root) == ascii_lower_copy(registry_root)) {
            append_unique_ci(homes.auto_lib_dirs, homes.registry_lib_dir);
            registry_lib_added = true;
        }
        if (root_is_lib || directory_contains_fne(root)) {
            append_unique_ci(homes.auto_lib_dirs, root);
        }
    }
    if (!homes.registry_lib_dir.empty() && !registry_lib_added) {
        append_unique_ci(homes.auto_lib_dirs, homes.registry_lib_dir);
    }
    // 派生：模块。
    for (const std::string& root : homes.roots) {
        append_unique_ci(homes.auto_module_dirs, path_join(root, "ecom"));
    }
    // 派生：静态库。
    for (const std::string& root : homes.roots) {
        append_unique_ci(homes.auto_static_lib_dirs,
                         path_join(root, "static_lib"));
    }
    append_unique_ci(homes.auto_static_lib_dirs, "D:\\e\\static_lib");
    append_unique_ci(homes.auto_static_lib_dirs, "C:\\e\\static_lib");
    return homes;
}

}  // namespace

std::string normalize_directory(std::string_view path) {
    std::string text = trim_path(path);
    if (text.empty()) return {};
    for (char& ch : text) {
        if (ch == '/') ch = '\\';
    }
    auto wide = utf8_to_wide(text);
    if (wide.ok()) {
        const DWORD required =
            GetFullPathNameW(wide.value().c_str(), 0, nullptr, nullptr);
        if (required != 0) {
            std::wstring buffer(required, L'\0');
            const DWORD written = GetFullPathNameW(
                wide.value().c_str(), required, buffer.data(), nullptr);
            if (written != 0 && written < required) {
                buffer.resize(written);
                auto utf8 = wide_to_utf8(buffer);
                if (utf8.ok()) text = utf8.take();
            }
        }
    }
    return strip_trailing_separators(std::move(text));
}

bool directory_exists(std::string_view utf8_path) {
    if (utf8_path.empty()) return false;
    auto wide = utf8_to_wide(utf8_path);
    if (!wide.ok()) return false;
    const DWORD attributes = GetFileAttributesW(wide.value().c_str());
    return attributes != INVALID_FILE_ATTRIBUTES &&
           (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

void set_cli_e_homes(std::vector<std::string> dirs) {
    std::vector<std::string> normalized;
    normalized.reserve(dirs.size());
    for (const std::string& dir : dirs) {
        const std::string value = normalize_directory(dir);
        if (value.empty()) continue;
        append_unique_ci(normalized, value);
    }
    std::lock_guard<std::mutex> lock{state_lock()};
    EnvironmentState& current = state();
    current.cli_homes = std::move(normalized);
    current.homes_ready = false;
    current.homes = EnvironmentHomes{};
}

void set_library_env_warning_stream(std::ostream* stream) {
    std::lock_guard<std::mutex> lock{state_lock()};
    state().warning_stream = stream;
}

const EnvironmentHomes& environment_homes() {
    std::lock_guard<std::mutex> lock{state_lock()};
    EnvironmentState& current = state();
    if (!current.homes_ready) {
        current.homes = build_environment_homes(current.cli_homes);
        current.homes_ready = true;
        if (current.warning_stream != nullptr) {
            for (const std::string& warning : current.homes.warnings) {
                *current.warning_stream << "ecxx: warning: " << warning
                                        << "\n";
            }
        }
    }
    return current.homes;
}

const std::vector<std::string>& environment_home_warnings() {
    return environment_homes().warnings;
}

const std::vector<std::string>& e_home_roots() {
    return environment_homes().roots;
}

std::vector<std::string> support_library_dirs(
    std::string_view project_dir,
    const std::vector<std::string>& extra_dirs) {
    std::vector<std::string> dirs;
    // ET_LIB_DIR：保持旧语义（最高优先目录，不校验存在性）。
    for (const std::string& entry :
         split_semicolon(read_environment_utf8(L"ET_LIB_DIR"))) {
        append_unique_ci(dirs, entry);
    }
    const std::string project = trim_path(project_dir);
    if (!project.empty()) append_unique_ci(dirs, project);
    for (const std::string& dir : environment_homes().auto_lib_dirs) {
        append_unique_ci(dirs, dir);
    }
    append_unique_ci(dirs, "D:\\e\\lib");
    append_unique_ci(dirs, "C:\\e\\lib");
    // profile/调用方显式目录只追加兜底，确保 --e-home 等统一 E 根优先。
    for (const std::string& dir : extra_dirs) {
        append_unique_ci(dirs, dir);
    }
    return dirs;
}

std::vector<std::string> module_install_dirs() {
    return environment_homes().auto_module_dirs;
}

std::vector<std::string> static_lib_install_dirs() {
    return environment_homes().auto_static_lib_dirs;
}

}  // namespace ecxx::common
