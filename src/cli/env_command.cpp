// ecxx — `ecxx env`：易语言安装根/支持库/模块环境探测（B104）
//
// 目标：让 AI/脚本无需猜路径就能找到 E 根、`.fne/.fnr` 支持库、`ecom`
// 模块与静态库/链接器。所有 E 根/目录解析复用 common::library_env（不复制
// 探测逻辑）；本文件只做目录枚举、关键文件版本读取与稳定输出。
//
// 默认摘要：E 根（含来源）、lib/ecom/static_lib/linker 目录存在性、
// 关键文件存在性与版本。--libs/--modules 按需展开目录（默认各 50 条，
// 固定排序，截断给出提示）。未找到 IDE/布局时仍 rc=0，输出 status 与
// --e-home/ECXX_E_HOME 提示，不做非零退出。
#include "cli/cli_internal.h"

#include "cli/env_report.h"
#include "common/library_env.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <unordered_map>

namespace ecxx::cli {
namespace {

using common::json::Value;

constexpr std::size_t kDefaultLimit = 50;

// ---------- 文件版本（version.dll，按需动态加载，不新增链接依赖） ----------

using GetVersionSizeFn = DWORD(WINAPI*)(LPCWSTR, LPDWORD);
using GetVersionInfoFn = BOOL(WINAPI*)(LPCWSTR, DWORD, DWORD, LPVOID);
using VerQueryValueFn = BOOL(WINAPI*)(LPCVOID, LPCWSTR, LPVOID*, PUINT);

struct VersionApi {
    HMODULE module = nullptr;
    GetVersionSizeFn size = nullptr;
    GetVersionInfoFn info = nullptr;
    VerQueryValueFn query = nullptr;
};

const VersionApi& version_api() {
    static const VersionApi api = [] {
        VersionApi loaded;
        loaded.module = LoadLibraryW(L"version.dll");
        if (loaded.module == nullptr) return loaded;
        // FARPROC → 具体签名函数指针：用 memcpy 规避 -Wcast-function-type
        // （两者在 Win32 上都是同宽函数指针）。
        const auto resolve = [&loaded](const char* name, auto& target) {
            FARPROC proc = GetProcAddress(loaded.module, name);
            static_assert(sizeof(proc) == sizeof(target));
            std::memcpy(&target, &proc, sizeof(proc));
        };
        resolve("GetFileVersionInfoSizeW", loaded.size);
        resolve("GetFileVersionInfoW", loaded.info);
        resolve("VerQueryValueW", loaded.query);
        return loaded;
    }();
    return api;
}

// VS_FIXEDFILEINFO.dwFileVersionMS/LS → "a.b.c.d"；无版本资源返回空。
std::string read_file_version(std::string_view utf8_path) {
    const VersionApi& api = version_api();
    if (api.module == nullptr || api.size == nullptr || api.info == nullptr ||
        api.query == nullptr) {
        return {};
    }
    auto wide = common::utf8_to_wide(std::string(utf8_path));
    if (!wide.ok()) return {};
    DWORD handle = 0;
    const DWORD size = api.size(wide.value().c_str(), &handle);
    if (size == 0) return {};
    std::vector<std::uint8_t> buffer(size);
    if (!api.info(wide.value().c_str(), handle, size, buffer.data())) {
        return {};
    }
    void* fixed = nullptr;
    UINT length = 0;
    if (!api.query(buffer.data(), L"\\", &fixed, &length) ||
        fixed == nullptr || length < 4 * sizeof(DWORD)) {
        return {};
    }
    const DWORD* words = static_cast<const DWORD*>(fixed);
    if (words[0] != 0xFEEF04BDu) return {};
    const DWORD ms = words[2];
    const DWORD ls = words[3];
    std::ostringstream out;
    out << HIWORD(ms) << '.' << LOWORD(ms) << '.' << HIWORD(ls) << '.'
        << LOWORD(ls);
    return out.str();
}

// 支持库语义版本（LIB_INFO 的 major.minor.build）。仅关键 `.fne/.fnr`
// 调用；失败/64 位构建返回空，不影响文件版本报告。
std::string read_library_version(const std::string& path) {
    auto loaded = libmeta::load_library(path);
    if (!loaded.ok()) return {};
    const libmeta::LibraryInfo& info = *loaded.value();
    std::ostringstream out;
    out << info.major_version << '.' << info.minor_version << '.'
        << info.build_number;
    return out.str();
}

// ---------- 目录枚举 ----------

struct RawFile {
    std::string name;
    std::uint64_t size = 0;
    FILETIME modified{};
};

std::vector<RawFile> list_files(std::string_view utf8_dir) {
    std::vector<RawFile> files;
    if (utf8_dir.empty()) return files;
    auto pattern = common::utf8_to_wide(
        common::path_join(utf8_dir, "*"));
    if (!pattern.ok()) return files;
    WIN32_FIND_DATAW data{};
    HANDLE handle = FindFirstFileW(pattern.value().c_str(), &data);
    if (handle == INVALID_HANDLE_VALUE) return files;
    do {
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
        auto name = common::wide_to_utf8(data.cFileName);
        if (!name.ok()) continue;
        RawFile file;
        file.name = name.take();
        file.size = (static_cast<std::uint64_t>(data.nFileSizeHigh) << 32) |
                    static_cast<std::uint64_t>(data.nFileSizeLow);
        file.modified = data.ftLastWriteTime;
        files.push_back(std::move(file));
    } while (FindNextFileW(handle, &data) != 0);
    FindClose(handle);
    return files;
}

std::string filetime_utc(const FILETIME& value) {
    SYSTEMTIME time{};
    if (!FileTimeToSystemTime(&value, &time)) return {};
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer),
                  "%04u-%02u-%02uT%02u:%02u:%02uZ",
                  static_cast<unsigned>(time.wYear),
                  static_cast<unsigned>(time.wMonth),
                  static_cast<unsigned>(time.wDay),
                  static_cast<unsigned>(time.wHour),
                  static_cast<unsigned>(time.wMinute),
                  static_cast<unsigned>(time.wSecond));
    return buffer;
}

std::string lower_extension(std::string_view name) {
    return common::ascii_lower_copy(common::extension(name));
}

bool is_regular_path(std::string_view path) {
    return !path.empty() && common::path_exists(path) &&
           !common::directory_exists(path);
}

// 在目录列表中查找同名普通文件（按目录优先级）。
std::string find_file(const std::vector<std::string>& dirs,
                      std::string_view name) {
    for (const std::string& dir : dirs) {
        const std::string candidate = common::path_join(dir, name);
        if (is_regular_path(candidate)) return candidate;
    }
    return {};
}

void append_unique_dir(std::vector<EnvDirInfo>& dirs, EnvDirInfo item) {
    for (const EnvDirInfo& existing : dirs) {
        if (existing.kind == item.kind &&
            common::ascii_lower_copy(existing.path) ==
                common::ascii_lower_copy(item.path)) {
            return;
        }
    }
    dirs.push_back(std::move(item));
}

void append_unique_path(std::vector<std::string>& paths, std::string path) {
    if (path.empty()) return;
    const std::string lowered = common::ascii_lower_copy(path);
    for (const std::string& existing : paths) {
        if (common::ascii_lower_copy(existing) == lowered) return;
    }
    paths.push_back(std::move(path));
}

// ---------- 来源标注 ----------

std::string root_source(const common::EnvironmentHomes& homes,
                        std::size_t index) {
    return index < homes.root_sources.size() ? homes.root_sources[index]
                                             : std::string("unknown");
}

bool path_is_legacy(std::string_view path, std::string_view legacy) {
    return common::ascii_lower_copy(path) ==
           common::ascii_lower_copy(legacy);
}

std::string lib_dir_source(const common::EnvironmentHomes& homes,
                           std::string_view path) {
    if (!homes.registry_lib_dir.empty() &&
        common::ascii_lower_copy(path) ==
            common::ascii_lower_copy(homes.registry_lib_dir)) {
        return "registry";
    }
    for (std::size_t i = 0; i < homes.roots.size(); ++i) {
        const std::string& root = homes.roots[i];
        const bool root_is_lib =
            common::ascii_lower_copy(common::file_name(root)) == "lib";
        if ((root_is_lib && common::ascii_lower_copy(path) ==
                                common::ascii_lower_copy(root)) ||
            common::ascii_lower_copy(path) ==
                common::ascii_lower_copy(common::path_join(root, "lib"))) {
            return root_source(homes, i);
        }
    }
    if (path_is_legacy(path, "D:\\e\\lib") ||
        path_is_legacy(path, "C:\\e\\lib")) {
        return "legacy";
    }
    return "et_lib_dir";
}

std::string module_dir_source(const common::EnvironmentHomes& homes,
                              std::string_view path) {
    for (std::size_t i = 0; i < homes.roots.size(); ++i) {
        if (common::ascii_lower_copy(path) ==
            common::ascii_lower_copy(
                common::path_join(homes.roots[i], "ecom"))) {
            return root_source(homes, i);
        }
    }
    return "legacy";
}

std::string static_dir_source(const common::EnvironmentHomes& homes,
                              std::string_view path) {
    for (std::size_t i = 0; i < homes.roots.size(); ++i) {
        if (common::ascii_lower_copy(path) ==
            common::ascii_lower_copy(
                common::path_join(homes.roots[i], "static_lib"))) {
            return root_source(homes, i);
        }
    }
    if (path_is_legacy(path, "D:\\e\\static_lib") ||
        path_is_legacy(path, "C:\\e\\static_lib")) {
        return "legacy";
    }
    return "profile";
}

// `ecom` 旧安装层（与 docs/cli.md §6.2 / bind 模块解析旧回退一致）。
const char* const kLegacyModuleDirs[] = {
    "D:\\e\\ecom", "C:\\e\\ecom", "D:\\e\\ec", "C:\\e\\ec",
};

// ---------- 分页 ----------

EnvPage make_page(std::size_t total, const EnvOptions& options) {
    EnvPage page;
    page.limit = options.unlimited ? 0 : options.limit;
    page.total = total;
    page.returned =
        options.unlimited ? total : std::min(options.limit, total);
    page.truncated = page.returned < total;
    if (page.truncated) {
        page.next_limit_hint = "还有 " +
                               std::to_string(total - page.returned) +
                               " 项；用 --limit 或 --search 收窄";
    }
    return page;
}

bool contains_ci(std::string_view text, std::string_view lower_needle) {
    if (lower_needle.empty()) return true;
    return common::ascii_lower_copy(text).find(lower_needle) !=
           std::string::npos;
}

// ---------- 收集 ----------

EnvReport collect_env_report(const EnvOptions& options) {
    const common::EnvironmentHomes& homes = common::environment_homes();
    const link::TargetProfile profile = link::resolved_target_profile();

    EnvReport report;
    report.search = options.search;
    report.warnings = homes.warnings;

    for (std::size_t i = 0; i < homes.roots.size(); ++i) {
        EnvRootInfo root;
        root.path = homes.roots[i];
        root.source = root_source(homes, i);
        root.exists = common::directory_exists(root.path);
        report.roots.push_back(std::move(root));
    }

    // lib：ET_LIB_DIR → 各 E 根派生 → 旧硬编码（与支持库元数据搜索同源）。
    const std::vector<std::string> lib_dirs = common::support_library_dirs("");
    for (const std::string& dir : lib_dirs) {
        EnvDirInfo item;
        item.kind = "lib";
        item.path = dir;
        item.source = lib_dir_source(homes, dir);
        item.exists = common::directory_exists(dir);
        append_unique_dir(report.dirs, std::move(item));
    }
    // ecom：E 根派生 + 旧安装层（仅探测展示；不改模块解析顺序）。
    std::vector<std::string> module_dirs = common::module_install_dirs();
    for (const char* legacy : kLegacyModuleDirs) {
        append_unique_path(module_dirs, legacy);
    }
    for (const std::string& dir : module_dirs) {
        EnvDirInfo item;
        item.kind = "ecom";
        item.path = dir;
        item.source = module_dir_source(homes, dir);
        item.exists = common::directory_exists(dir);
        append_unique_dir(report.dirs, std::move(item));
    }
    // static_lib：E 根派生 + 旧硬编码 + target profile（含环境变量覆盖）。
    std::vector<std::string> static_dirs = common::static_lib_install_dirs();
    for (const std::string& dir : profile.static_lib_dirs) {
        append_unique_path(static_dirs, dir);
    }
    for (const std::string& dir : static_dirs) {
        EnvDirInfo item;
        item.kind = "static_lib";
        item.path = dir;
        item.source = static_dir_source(homes, dir);
        item.exists = common::directory_exists(dir);
        append_unique_dir(report.dirs, std::move(item));
    }
    // linker：当前 target profile 的 link.exe 与库目录。
    struct LinkerDir {
        const char* kind;
        std::string path;
    };
    const std::string linker_path = link::effective_linker_path(profile);
    const LinkerDir linker_dirs[] = {
        {"linker", common::parent_path(linker_path)},
        {"linker_lib", profile.vc_lib_dir},
        {"linker_mfc_lib", profile.mfc_lib_dir},
    };
    for (const LinkerDir& linker : linker_dirs) {
        if (linker.path.empty()) continue;
        EnvDirInfo item;
        item.kind = linker.kind;
        item.path = linker.path;
        item.source = "profile";
        item.exists = common::directory_exists(linker.path);
        append_unique_dir(report.dirs, std::move(item));
    }

    // 关键文件（存在性与版本，能取则取）。
    const auto make_file = [](std::string name, std::string kind,
                              std::string path) {
        EnvFileInfo file;
        file.name = std::move(name);
        file.kind = std::move(kind);
        file.path = std::move(path);
        file.exists = is_regular_path(file.path);
        if (file.exists) {
            file.version = read_file_version(file.path);
            if (file.kind == "support_lib") {
                file.lib_version = read_library_version(file.path);
            }
        }
        return file;
    };
    report.files.push_back(make_file(
        "krnln.fne", "support_lib", find_file(lib_dirs, "krnln.fne")));
    report.files.push_back(make_file(
        "krnln.fnr", "support_lib", find_file(lib_dirs, "krnln.fnr")));
    report.files.push_back(make_file(
        "krnln_static.lib", "static_lib",
        find_file(static_dirs, profile.krnln_static_name)));
    report.files.push_back(make_file(
        "link.exe", "linker",
        is_regular_path(linker_path) ? linker_path : std::string()));

    // 可用布局判定：任一关键目录或关键文件存在。
    for (const EnvDirInfo& dir : report.dirs) {
        if (dir.exists && (dir.kind == "lib" || dir.kind == "ecom" ||
                           dir.kind == "static_lib")) {
            report.found = true;
            break;
        }
    }
    if (!report.found) {
        for (const EnvFileInfo& file : report.files) {
            if (file.exists) {
                report.found = true;
                break;
            }
        }
    }

    const std::string lower_search = common::ascii_lower_copy(options.search);

    if (options.libs) {
        report.libs_requested = true;
        struct Candidate {
            std::string short_name;
            std::string file;
            std::string path;
            std::string kind;
            std::size_t dir_index = 0;
            int rank = 2;
        };
        std::vector<Candidate> candidates;
        std::unordered_map<std::string, std::size_t> by_name;
        for (std::size_t d = 0; d < lib_dirs.size(); ++d) {
            for (const RawFile& raw : list_files(lib_dirs[d])) {
                const std::string extension = lower_extension(raw.name);
                int rank = 2;
                if (extension == ".fne") {
                    rank = 0;
                } else if (extension == ".fnr") {
                    rank = 1;
                } else {
                    continue;
                }
                const std::string short_name = common::stem(raw.name);
                if (short_name.empty()) continue;
                const std::string key = common::ascii_lower_copy(short_name);
                Candidate candidate;
                candidate.short_name = short_name;
                candidate.file = raw.name;
                candidate.path = common::path_join(lib_dirs[d], raw.name);
                candidate.kind = rank == 0 ? "fne" : "fnr";
                candidate.dir_index = d;
                candidate.rank = rank;
                const auto found = by_name.find(key);
                if (found == by_name.end()) {
                    by_name.emplace(key, candidates.size());
                    candidates.push_back(std::move(candidate));
                    continue;
                }
                Candidate& existing = candidates[found->second];
                // 目录优先级更高者恒胜；同目录 .fne 优先于 .fnr。
                if (existing.dir_index < d) continue;
                if (existing.dir_index == d && existing.rank <= rank) continue;
                existing = std::move(candidate);
            }
        }
        std::vector<Candidate> filtered;
        filtered.reserve(candidates.size());
        for (Candidate& candidate : candidates) {
            if (!contains_ci(candidate.short_name, lower_search)) continue;
            filtered.push_back(std::move(candidate));
        }
        std::sort(filtered.begin(), filtered.end(),
                  [](const Candidate& left, const Candidate& right) {
                      const std::string a =
                          common::ascii_lower_copy(left.short_name);
                      const std::string b =
                          common::ascii_lower_copy(right.short_name);
                      if (a != b) return a < b;
                      return left.short_name < right.short_name;
                  });
        report.libs_page = make_page(filtered.size(), options);
        report.libs.reserve(report.libs_page.returned);
        for (std::size_t i = 0; i < report.libs_page.returned; ++i) {
            const Candidate& candidate = filtered[i];
            EnvLibInfo item;
            item.short_name = candidate.short_name;
            item.file = candidate.file;
            item.path = candidate.path;
            item.kind = candidate.kind;
            item.version = read_file_version(candidate.path);
            item.static_lib_path = find_file(
                static_dirs, candidate.short_name + "_static.lib");
            item.static_lib = !item.static_lib_path.empty();
            report.libs.push_back(std::move(item));
        }
    }

    if (options.modules) {
        report.modules_requested = true;
        struct Candidate {
            EnvModuleInfo info;
            std::size_t dir_index = 0;
        };
        std::vector<Candidate> candidates;
        std::unordered_map<std::string, std::size_t> by_file;
        for (std::size_t d = 0; d < module_dirs.size(); ++d) {
            for (const RawFile& raw : list_files(module_dirs[d])) {
                if (lower_extension(raw.name) != ".ec") continue;
                const std::string key = common::ascii_lower_copy(raw.name);
                if (by_file.find(key) != by_file.end()) continue;  // 前序目录优先
                EnvModuleInfo info;
                info.name = common::stem(raw.name);
                info.file = raw.name;
                info.path = common::path_join(module_dirs[d], raw.name);
                info.dir = module_dirs[d];
                info.dir_source = module_dir_source(homes, module_dirs[d]);
                info.size = raw.size;
                info.modified_utc = filetime_utc(raw.modified);
                by_file.emplace(key, candidates.size());
                candidates.push_back(Candidate{std::move(info), d});
            }
        }
        std::vector<Candidate> filtered;
        filtered.reserve(candidates.size());
        for (Candidate& candidate : candidates) {
            if (!contains_ci(candidate.info.name, lower_search) &&
                !contains_ci(candidate.info.file, lower_search)) {
                continue;
            }
            filtered.push_back(std::move(candidate));
        }
        std::sort(filtered.begin(), filtered.end(),
                  [](const Candidate& left, const Candidate& right) {
                      const std::string a =
                          common::ascii_lower_copy(left.info.name);
                      const std::string b =
                          common::ascii_lower_copy(right.info.name);
                      if (a != b) return a < b;
                      return left.info.file < right.info.file;
                  });
        report.modules_page = make_page(filtered.size(), options);
        report.modules.reserve(report.modules_page.returned);
        for (std::size_t i = 0; i < report.modules_page.returned; ++i) {
            report.modules.push_back(filtered[i].info);
        }
    }

    return report;
}

// ---------- 文本渲染 ----------

}  // namespace

static const char* yes_no(bool value) { return value ? "yes" : "no"; }

void render_env_text(const EnvReport& report, std::ostream& out) {
    out << "env: schema=ecxx-env/1 status="
        << (report.found ? "found" : "not_found")
        << " roots=" << report.roots.size();
    if (!report.search.empty()) out << " search=" << report.search;
    out << "\n";
    if (report.roots.empty()) {
        out << "env: root <none>\n";
    }
    for (const EnvRootInfo& root : report.roots) {
        out << "env: root path=" << root.path << " source=" << root.source
            << " exists=" << yes_no(root.exists) << "\n";
    }
    if (!report.found) {
        out << "env: hint: 未找到易语言安装布局；可传 --e-home <目录> 或设置 "
               "ECXX_E_HOME=<目录>（; 分隔多个）\n";
    }
    const bool sections = report.libs_requested || report.modules_requested;
    if (!sections) {
        for (const EnvDirInfo& dir : report.dirs) {
            out << "env: dir kind=" << dir.kind << " path=" << dir.path
                << " source=" << dir.source
                << " exists=" << yes_no(dir.exists) << "\n";
        }
        for (const EnvFileInfo& file : report.files) {
            out << "env: file name=" << file.name << " kind=" << file.kind
                << " path=";
            if (file.path.empty()) {
                out << "<none>";
            } else {
                out << file.path;
            }
            out << " exists=" << yes_no(file.exists);
            if (!file.version.empty()) out << " version=" << file.version;
            if (!file.lib_version.empty()) {
                out << " lib_version=" << file.lib_version;
            }
            out << "\n";
        }
    }
    if (report.libs_requested) {
        out << "env: libs total=" << report.libs_page.total
            << " returned=" << report.libs_page.returned
            << " truncated=" << yes_no(report.libs_page.truncated) << "\n";
        for (const EnvLibInfo& lib : report.libs) {
            out << "lib " << lib.short_name << " file=" << lib.file
                << " kind=" << lib.kind << " version=";
            out << (lib.version.empty() ? "-" : lib.version);
            out << " static=" << yes_no(lib.static_lib)
                << " path=" << lib.path << "\n";
        }
        if (report.libs_page.truncated) {
            out << "env: libs hint: " << report.libs_page.next_limit_hint
                << "\n";
        }
    }
    if (report.modules_requested) {
        out << "env: modules total=" << report.modules_page.total
            << " returned=" << report.modules_page.returned
            << " truncated=" << yes_no(report.modules_page.truncated) << "\n";
        for (const EnvModuleInfo& module : report.modules) {
            out << "module " << module.name << " file=" << module.file
                << " size=" << module.size << " modified="
                << (module.modified_utc.empty() ? "-" : module.modified_utc)
                << " dir_source=" << module.dir_source
                << " path=" << module.path << "\n";
        }
        if (report.modules_page.truncated) {
            out << "env: modules hint: " << report.modules_page.next_limit_hint
                << "\n";
        }
    }
}

// ---------- JSON 渲染 ----------

static Value page_json(const EnvPage& page) {
    Value value = Value::object();
    value.set("limit",
              Value::integer(static_cast<std::int64_t>(page.limit)));
    value.set("total",
              Value::integer(static_cast<std::int64_t>(page.total)));
    value.set("returned",
              Value::integer(static_cast<std::int64_t>(page.returned)));
    value.set("truncated", Value::boolean(page.truncated));
    value.set("next_limit_hint",
              page.next_limit_hint.empty()
                  ? Value::null()
                  : Value::string(page.next_limit_hint));
    return value;
}

static Value scanned_dirs_json(const EnvReport& report,
                               std::string_view kind) {
    Value dirs = Value::array();
    for (const EnvDirInfo& dir : report.dirs) {
        if (dir.kind != kind) continue;
        Value item = Value::object();
        item.set("path", Value::string(dir.path));
        item.set("source", Value::string(dir.source));
        item.set("exists", Value::boolean(dir.exists));
        dirs.push(std::move(item));
    }
    return dirs;
}

Value render_env_json(const EnvReport& report) {
    Value root = Value::object();
    root.set("schema", Value::string("ecxx-env/1"));
    root.set("ok", Value::boolean(true));
    root.set("command", Value::string("env"));
    root.set("status", Value::string(report.found ? "found" : "not_found"));

    Value roots = Value::array();
    roots.items().reserve(report.roots.size());
    for (const EnvRootInfo& item : report.roots) {
        Value entry = Value::object();
        entry.set("path", Value::string(item.path));
        entry.set("source", Value::string(item.source));
        entry.set("exists", Value::boolean(item.exists));
        roots.push(std::move(entry));
    }
    root.set("roots", std::move(roots));

    Value dirs = Value::array();
    dirs.items().reserve(report.dirs.size());
    for (const EnvDirInfo& item : report.dirs) {
        Value entry = Value::object();
        entry.set("kind", Value::string(item.kind));
        entry.set("path", Value::string(item.path));
        entry.set("source", Value::string(item.source));
        entry.set("exists", Value::boolean(item.exists));
        dirs.push(std::move(entry));
    }
    root.set("dirs", std::move(dirs));

    Value files = Value::array();
    files.items().reserve(report.files.size());
    for (const EnvFileInfo& item : report.files) {
        Value entry = Value::object();
        entry.set("name", Value::string(item.name));
        entry.set("kind", Value::string(item.kind));
        entry.set("path", item.path.empty() ? Value::null()
                                            : Value::string(item.path));
        entry.set("exists", Value::boolean(item.exists));
        entry.set("version", item.version.empty()
                                 ? Value::null()
                                 : Value::string(item.version));
        entry.set("lib_version", item.lib_version.empty()
                                     ? Value::null()
                                     : Value::string(item.lib_version));
        files.push(std::move(entry));
    }
    root.set("files", std::move(files));

    if (report.libs_requested) {
        Value section = Value::object();
        section.set("dirs", scanned_dirs_json(report, "lib"));
        section.set("page", page_json(report.libs_page));
        Value items = Value::array();
        items.items().reserve(report.libs.size());
        for (const EnvLibInfo& lib : report.libs) {
            Value item = Value::object();
            item.set("short_name", Value::string(lib.short_name));
            item.set("file", Value::string(lib.file));
            item.set("path", Value::string(lib.path));
            item.set("kind", Value::string(lib.kind));
            item.set("version", lib.version.empty()
                                    ? Value::null()
                                    : Value::string(lib.version));
            item.set("static_lib", Value::boolean(lib.static_lib));
            item.set("static_lib_path",
                     lib.static_lib_path.empty()
                         ? Value::null()
                         : Value::string(lib.static_lib_path));
            items.push(std::move(item));
        }
        section.set("items", std::move(items));
        root.set("libs", std::move(section));
    }

    if (report.modules_requested) {
        Value section = Value::object();
        section.set("dirs", scanned_dirs_json(report, "ecom"));
        section.set("page", page_json(report.modules_page));
        Value items = Value::array();
        items.items().reserve(report.modules.size());
        for (const EnvModuleInfo& module : report.modules) {
            Value item = Value::object();
            item.set("name", Value::string(module.name));
            item.set("file", Value::string(module.file));
            item.set("path", Value::string(module.path));
            item.set("dir", Value::string(module.dir));
            item.set("dir_source", Value::string(module.dir_source));
            item.set("size",
                     Value::integer(static_cast<std::int64_t>(module.size)));
            item.set("modified", module.modified_utc.empty()
                                     ? Value::null()
                                     : Value::string(module.modified_utc));
            items.push(std::move(item));
        }
        section.set("items", std::move(items));
        root.set("modules", std::move(section));
    }

    if (!report.search.empty()) {
        Value filter = Value::object();
        filter.set("search", Value::string(report.search));
        root.set("filter", std::move(filter));
    }

    Value diagnostics = Value::array();
    diagnostics.items().reserve(report.warnings.size());
    for (const std::string& warning : report.warnings) {
        Value item = Value::object();
        item.set("severity", Value::string("warning"));
        item.set("code", Value::string("ENV_WARNING"));
        item.set("message", Value::string(warning));
        diagnostics.push(std::move(item));
    }
    root.set("diagnostics", std::move(diagnostics));
    return root;
}

// ---------- 选项 ----------

constexpr std::string_view kUsage =
    "用法: ecxx env [--json] [--libs] [--modules] [--search <子串>] "
    "[--limit <n|all>]\n"
    "  默认输出摘要（E 根/来源、目录、关键文件与版本）；--libs/--modules\n"
    "  按需展开目录（默认各 50 条）。--search 大小写不敏感；同时给\n"
    "  --search 而不指定 --libs/--modules 时两者都展开。--limit all|0 不限。\n"
    "  未找到安装根时仍 rc=0，输出 status=not_found 与 --e-home/\n"
    "  ECXX_E_HOME 提示。JSON schema=ecxx-env/1。\n";

static bool parse_limit(std::string_view value, EnvOptions& options) {
    if (value == "all" || value == "0") {
        options.unlimited = true;
        options.limit = 0;
        return true;
    }
    if (value.empty()) return false;
    std::size_t number = 0;
    for (const char ch : value) {
        if (ch < '0' || ch > '9') return false;
        const std::size_t digit = static_cast<std::size_t>(ch - '0');
        if (number > (static_cast<std::size_t>(-1) - digit) / 10) return false;
        number = number * 10 + digit;
    }
    if (number == 0) {
        options.unlimited = true;
        options.limit = 0;
        return true;
    }
    options.unlimited = false;
    options.limit = number;
    return true;
}

int env_command(CommandContext& context) {
    EnvOptions options;
    bool search_given = false;
    for (std::size_t i = 0; i < context.args.size(); ++i) {
        const std::string_view argument = context.args[i];
        if (argument == "--json") {
            options.json = true;
        } else if (argument == "--libs") {
            options.libs = true;
        } else if (argument == "--modules") {
            options.modules = true;
        } else if (argument == "--help" || argument == "-h") {
            context.out << kUsage;
            return 0;
        } else if (argument == "--search" || argument == "--limit") {
            if (i + 1 >= context.args.size()) {
                context.err << kProgramName << ": env: " << argument
                            << " 缺少取值\n" << kUsage;
                return 2;
            }
            const std::string_view value = context.args[++i];
            if (argument == "--search") {
                options.search = std::string(value);
                search_given = true;
            } else if (!parse_limit(value, options)) {
                context.err << kProgramName << ": env: --limit 需要一个非负整数"
                            << "或 all: " << value << "\n" << kUsage;
                return 2;
            }
        } else if (argument.rfind("--search=", 0) == 0) {
            options.search = std::string(argument.substr(9));
            search_given = true;
        } else if (argument.rfind("--limit=", 0) == 0) {
            const std::string_view value = argument.substr(8);
            if (!parse_limit(value, options)) {
                context.err << kProgramName << ": env: --limit 需要一个非负整数"
                            << "或 all: " << value << "\n" << kUsage;
                return 2;
            }
        } else if (!argument.empty() && argument.front() == '-') {
            context.err << kProgramName << ": env: 未知选项: " << argument
                        << "\n" << kUsage;
            return 2;
        } else {
            context.err << kProgramName << ": env 不接受位置参数: " << argument
                        << "\n" << kUsage;
            return 2;
        }
    }
    // --search 单独使用：同时展开 libs/modules（AI 常用“按名找资源”）。
    if (search_given && !options.libs && !options.modules) {
        options.libs = true;
        options.modules = true;
    }

    const EnvReport report = collect_env_report(options);
    if (options.json) {
        context.out << common::json::serialize(render_env_json(report), 2)
                    << "\n";
    } else {
        render_env_text(report, context.out);
    }
    return 0;
}

}  // namespace ecxx::cli
