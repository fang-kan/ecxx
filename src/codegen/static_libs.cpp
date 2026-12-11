// ecxx — 工程支持库静态表描述实现（W24a1）
#include "codegen/static_libs.h"

#include "codegen/coff.h"
#include "codegen/dynamic_libs.h"
#include "common/encoding.h"
#include "common/file_io.h"
#include "common/text_util.h"
#include "libmeta/reader.h"
#include "model/support_limits.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecxx::codegen {
namespace {

// notify 15 应答的名称是权威符号名；x86 WINAPI（12 字节参数）按 COFF
// stdcall 装饰为 `_<名称>@12`。少数库的应答已带装饰或原样大小写
// （实测 CometHttp/DeelxRegEx/YunImage），必须原样保留。
std::string decorate_notify_symbol(std::string_view function_name) {
    if (function_name.empty()) return {};
    std::string result = "_";
    result.append(function_name);
    if (function_name.size() < 3 ||
        function_name.substr(function_name.size() - 3) != "@12") {
        result += "@12";
    }
    return result;
}

std::string default_notify_symbol(std::string_view short_name,
                                  std::string_view prefix) {
    if (short_name == "krnln") return "_krnl_ProcessNotifyLib@12";
    // TaskDialog_Ex 的 notify 保留原大小写（et ecl-static-libs §3.3）。
    if (short_name == "TaskDialog_Ex") {
        return "_TaskDialog_Ex_ProcessNotifyLib@12";
    }
    const std::string_view base =
        prefix.empty() ? std::string_view(lowercase_short_name(short_name))
                       : prefix;
    return "_" + std::string(base) + "_ProcessNotifyLib@12";
}

std::string trim_ascii(std::string_view text) {
    return common::trim_ascii_copy(text, common::TrimAscii::kSpaceTabCrLf);
}

void append_unique_dir(std::vector<std::string>& dirs, std::string_view dir) {
    const std::string trimmed = trim_ascii(dir);
    if (trimmed.empty()) return;
    const std::string lowered = common::ascii_lower_copy(trimmed);
    for (const std::string& existing : dirs) {
        if (common::ascii_lower_copy(existing) == lowered) return;
    }
    dirs.push_back(trimmed);
}

// 现有环境变量覆盖：ET_LIB_DIR（';' 分隔）仍是最高优先级的支持库目录。
void append_env_search_dirs(std::vector<std::string>& dirs) {
    std::wstring buffer(32768, L'\0');
    const DWORD length = GetEnvironmentVariableW(
        L"ET_LIB_DIR", buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) return;
    auto utf8 =
        common::wide_to_utf8(std::wstring_view(buffer.data(), length));
    if (!utf8.ok()) return;
    const std::string& value = utf8.value();
    std::size_t position = 0;
    while (position <= value.size()) {
        std::size_t end = value.find(';', position);
        if (end == std::string::npos) end = value.size();
        append_unique_dir(dirs, value.substr(position, end - position));
        if (end == value.size()) break;
        position = end + 1;
    }
}

bool ends_with_ci(std::string_view text, std::string_view suffix) {
    if (text.size() < suffix.size()) return false;
    return common::ascii_lower_copy(text.substr(text.size() - suffix.size())) ==
           common::ascii_lower_copy(suffix);
}

bool has_library_path_form(std::string_view text) {
    return text.find_first_of("\\/") != std::string_view::npos ||
           (text.size() >= 2 && text[1] == ':');
}

std::string strip_library_extension(std::string_view name) {
    if (ends_with_ci(name, ".fne") || ends_with_ci(name, ".fnr")) {
        return std::string(name.substr(0, name.size() - 4));
    }
    return std::string(name);
}

// 按 ET_LIB_DIR → 工程目录 → profile.support_lib_search_dirs 的顺序查找
// `<短名>.fne/.fnr`。只处理短名；路径形式交给 libmeta::locate_library。
std::string locate_support_library(std::string_view name_or_path,
                                   std::string_view project_dir,
                                   const link::TargetProfile& profile) {
    const std::string text = trim_ascii(name_or_path);
    if (text.empty() || has_library_path_form(text)) return {};
    const std::string short_name = strip_library_extension(text);
    if (short_name.empty()) return {};

    std::vector<std::string> dirs;
    append_env_search_dirs(dirs);
    append_unique_dir(dirs, project_dir);
    for (const std::string& dir : profile.support_lib_search_dirs) {
        append_unique_dir(dirs, dir);
    }
    for (const std::string& dir : dirs) {
        for (const char* extension : {".fne", ".fnr"}) {
            const std::string candidate =
                common::path_join(dir, short_name + extension);
            if (common::path_exists(candidate)) return candidate;
        }
    }
    return {};
}

std::string join_dirs(const std::vector<std::string>& dirs) {
    std::string text;
    for (const std::string& dir : dirs) {
        if (!text.empty()) text += "、";
        text += dir;
    }
    return text;
}

// 在多个静态库目录中顺序查找 `<短名>_static.lib`（Windows 大小写不敏感）。
std::string find_static_library(const std::vector<std::string>& dirs,
                                const std::string& file_name) {
    for (const std::string& dir : dirs) {
        const std::string candidate = common::path_join(dir, file_name);
        if (common::path_exists(candidate)) return candidate;
    }
    return {};
}

// 依赖名（notify 16 返回值）可能是 Bare 文件名、带子目录（
// `EVectorAFrame\ECoolGui.lib`）或系统库名。按 static_lib_dirs 优先
// 解析为完整路径；否则在 VC/MFC 库目录中找到即保留 Bare 名称。
struct DependencyResolution {
    bool found = false;
    bool use_full_path = false;
    std::string argument;  // 链接参数（完整路径或 Bare 名称）
};

DependencyResolution resolve_dependency(
    const std::string& name, const link::TargetProfile& profile) {
    DependencyResolution result;
    const std::string trimmed = trim_ascii(name);
    if (trimmed.empty()) return result;
    if (has_library_path_form(trimmed)) {
        if (common::path_exists(trimmed)) {
            result.found = true;
            result.use_full_path = true;
            result.argument = trimmed;
            return result;
        }
        // C18-2：notify 16 的子目录依赖（btdownload\gzip.lib、
        // EVectorAFrame\ECoolGui.lib 等）相对静态库目录给出。完整路径
        // 未命中时按 static_lib_dirs 顺序拼接；has_library_path_form()
        // 本身同时服务 .fne 定位，不能改。
        for (const std::string& dir : profile.static_lib_dirs) {
            const std::string candidate = common::path_join(dir, trimmed);
            if (common::path_exists(candidate)) {
                result.found = true;
                result.use_full_path = true;
                result.argument = candidate;
                return result;
            }
        }
        return result;
    }
    for (const std::string& dir : profile.static_lib_dirs) {
        const std::string candidate = common::path_join(dir, trimmed);
        if (common::path_exists(candidate)) {
            result.found = true;
            result.use_full_path = true;
            result.argument = candidate;
            return result;
        }
    }
    std::vector<std::string> linker_dirs;
    append_unique_dir(linker_dirs, profile.vc_lib_dir);
    append_unique_dir(linker_dirs, profile.mfc_lib_dir);
    append_unique_dir(linker_dirs, profile.vc6_compat.lib_dir);
    append_unique_dir(linker_dirs, profile.vc6_compat.mfc_lib_dir);
    for (const std::string& dir : linker_dirs) {
        if (common::path_exists(common::path_join(dir, trimmed))) {
            result.found = true;
            result.argument = trimmed;  // -LIBPATH 已包含这些目录
            return result;
        }
    }
    return result;
}

std::string base_name_lower(std::string_view path) {
    return common::ascii_lower_copy(common::file_name(path));
}

bool is_system_library(const std::vector<std::string>& system_libs,
                       std::string_view name) {
    const std::string base = base_name_lower(name);
    for (const std::string& system : system_libs) {
        if (base_name_lower(system) == base) return true;
    }
    return false;
}

// codegen 通用命名规则（codegen/method_codegen.cpp: static_symbol_for）：
// egName 首字母大写后拼到 `_<前缀>_fn` 后；console 原语保持全小写。这里
// 只用于识别“默认符号不存在、notify 14 名称存在”的历史改名命令，多生成
// 的候选不会被链接（只在未解析符号命中时才建 thunk）。
std::string default_command_tail(std::string_view eg_name, bool camel) {
    std::string tail(eg_name);
    if (!camel && !tail.empty() && tail.front() >= 'a' && tail.front() <= 'z') {
        tail[0] = static_cast<char>(tail[0] - 'a' + 'A');
    }
    return tail;
}

// 从 notify 14 应答（如 "krnln_fnHex"）找到静态库真实导出符号
// （如 "_krnln_fnHex"）。找不到返回空。
std::string resolve_notify_symbol(
    std::string_view notify_name,
    const std::unordered_set<std::string>& archive_lower) {
    if (notify_name.empty()) return {};
    const std::string lowered = common::ascii_lower_copy(notify_name);
    const std::string with_prefix = "_" + lowered;
    if (archive_lower.count(with_prefix) != 0) return "_" + std::string(notify_name);
    if (archive_lower.count(lowered) != 0) return std::string(notify_name);
    return {};
}

void collect_symbol_aliases(const libmeta::LibraryInfo& info,
                            const std::string& static_prefix,
                            const std::vector<std::string>& archive_symbols,
                            std::vector<StaticSymbolAlias>& out) {
    if (!info.static_notify_ok || static_prefix.empty()) return;
    std::unordered_set<std::string> archive_lower;
    archive_lower.reserve(archive_symbols.size() * 2 + 1);
    for (const std::string& symbol : archive_symbols) {
        archive_lower.insert(common::ascii_lower_copy(symbol));
    }
    std::unordered_set<std::string> seen;
    const std::size_t count =
        std::min(info.commands.size(),
                 info.static_command_function_names.size());
    for (std::size_t i = 0; i < count; ++i) {
        const libmeta::CommandInfo& command = info.commands[i];
        const std::string& notify = info.static_command_function_names[i];
        if (notify.empty() || command.eg_name.empty()) continue;
        const std::string target =
            resolve_notify_symbol(notify, archive_lower);
        if (target.empty()) continue;
        // codegen 只对非成员命令走 `_<前缀>_fn<egName>` 通用规则；成员命令
        // 自带类型前缀候选，失败会在 codegen 阶段报错而不是生成悬空符号。
        if (command.is_member()) continue;
        const std::string base = "_" + static_prefix + "_fn";
        const std::string candidates[] = {
            base + default_command_tail(command.eg_name, true),
            base + default_command_tail(command.eg_name, false),
        };
        for (const std::string& symbol : candidates) {
            if (common::ascii_lower_copy(symbol) == common::ascii_lower_copy(target)) continue;
            // 静态库已导出该符号时无需 thunk（重复定义会 LNK2005）。
            if (archive_lower.count(common::ascii_lower_copy(symbol)) != 0) continue;
            if (!seen.insert(common::ascii_lower_copy(symbol)).second) continue;
            out.push_back({symbol, target});
        }
    }
}

}  // namespace

std::string lowercase_short_name(std::string_view name) {
    std::string result(name);
    for (char& ch : result) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return result;
}

std::string static_resource_path(std::string_view static_lib_path) {
    if (static_lib_path.empty() || !common::path_exists(static_lib_path)) {
        return {};
    }
    // 去掉最后一个扩展名，但 `\Release\foo.lib` 里的点不算。
    const std::size_t dot = static_lib_path.find_last_of('.');
    const std::size_t separator = static_lib_path.find_last_of("\\/");
    if (dot == std::string_view::npos ||
        (separator != std::string_view::npos && dot < separator)) {
        return {};
    }
    std::string candidate(static_lib_path.substr(0, dot));
    candidate += ".res";
    // Windows 文件系统大小写不敏感；path_exists 直接按磁盘实际存在性判断。
    return common::path_exists(candidate) ? candidate : std::string();
}

common::Result<std::string> static_library_prefix(std::string_view short_name) {
    if (short_name.empty()) {
        return common::Status::failure("支持库文件名为空，无法确定静态库前缀");
    }
    std::string prefix;
    prefix.reserve(short_name.size() + 1);
    for (const char ch : short_name) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte >= 0x80) {
            // 手册 §3：汉字文件名不在当前静态编译版本的支持范围内。
            return common::Status::failure(
                "支持库文件名 \"" + std::string(short_name) +
                "\" 含非 ASCII 字符（手册 §3：当前静态编译版本不支持"
                "汉字文件名），无法确定静态库符号前缀");
        }
        if (ch >= 'A' && ch <= 'Z') {
            prefix.push_back(static_cast<char>(ch - 'A' + 'a'));
        } else {
            prefix.push_back(ch);
        }
    }
    // 手册 §3：数字开头的文件名前加 `_`。
    if (prefix.front() >= '0' && prefix.front() <= '9') {
        prefix.insert(prefix.begin(), '_');
    }
    return prefix;
}

std::vector<StaticSymbolAlias> match_static_symbol_aliases(
    const StaticLibrarySet& libraries,
    const std::vector<std::string>& unresolved_symbols) {
    std::vector<StaticSymbolAlias> result;
    if (unresolved_symbols.empty()) return result;
    std::unordered_set<std::string> wanted;
    wanted.reserve(unresolved_symbols.size() * 2 + 1);
    for (const std::string& symbol : unresolved_symbols) {
        if (!symbol.empty()) wanted.insert(common::ascii_lower_copy(symbol));
    }
    std::unordered_set<std::string> seen;
    for (const StaticLibraryInfo& library : libraries.libraries) {
        for (const StaticSymbolAlias& alias : library.symbol_aliases) {
            const std::string key = common::ascii_lower_copy(alias.symbol);
            if (wanted.count(key) == 0) continue;
            if (!seen.insert(key).second) continue;
            result.push_back(alias);
        }
    }
    return result;
}

common::Result<std::vector<std::uint8_t>> build_static_symbol_alias_object(
    const std::vector<StaticSymbolAlias>& aliases) {
    if (aliases.empty()) return std::vector<std::uint8_t>{};
    CoffWriter writer;
    const std::uint32_t section =
        writer.add_section(".text", kCoffSectionText);
    static constexpr std::uint8_t kThunk[] = {
        0xFFu, 0x25u, 0x00u, 0x00u, 0x00u, 0x00u,  // jmp dword ptr [abs32]
    };
    for (const StaticSymbolAlias& alias : aliases) {
        if (alias.symbol.empty() || alias.target.empty()) continue;
        const std::uint32_t offset = static_cast<std::uint32_t>(
            writer.section(section).data.size());
        auto appended = writer.append_data(section, kThunk);
        if (!appended.ok()) return appended;
        std::uint32_t target =
            writer.find_symbol(alias.target);
        if (target == kCoffInvalidIndex) {
            target = writer.add_symbol(alias.target, 0, 0, kCoffTypeNone,
                                       kCoffStorageExternal);
        }
        (void)writer.add_symbol(alias.symbol,
                                static_cast<std::int32_t>(section), offset,
                                kCoffTypeFunction, kCoffStorageExternal);
        auto relocation = writer.add_relocation(
            section, offset + 2, target, kCoffRelDir32);
        if (!relocation.ok()) return relocation;
    }
    return writer.serialize();
}

StaticLibraryInfo default_krnln_library() {
    // G6：身份常量集中在 model/support_limits.h，与 EPK 声明 `.ec` 共用。
    const model::KrnlnLibraryIdentity& identity =
        model::kDefaultKrnlnIdentity;
    StaticLibraryInfo lib;
    lib.short_name = std::string(identity.short_name);
    lib.guid = std::string(identity.guid);
    lib.display_name = std::string(identity.display_name);
    lib.notify_symbol = "_krnl_ProcessNotifyLib@12";
    lib.interface_prefix = "krnln";
    lib.static_prefix = "krnln";
    lib.is_krnln = true;
    lib.metadata_loaded = false;
    lib.format_version = 20000101u;
    lib.major = identity.major;
    lib.minor = identity.minor;
    lib.build = 0x40;
    lib.req_sys_major = 3;
    lib.req_sys_minor = 7;
    lib.req_krnl_major = 3;
    lib.req_krnl_minor = 7;
    lib.language = 1;
    lib.state = 0xC0000001u;
    lib.type_count = 51;
    return lib;
}

namespace {

common::Result<StaticLibrarySet> load_static_libraries_impl(
    const std::vector<std::string>& short_names, std::string_view project_dir,
    const link::TargetProfile& profile, const link::TargetProfile* support_profile,
    bool allow_dynamic,
    std::span<const SupportLibDeclaration> declarations) {
    StaticLibrarySet set;
    // R15-10：静态库装载分项（元数据 GetNewInf vs 静态 .lib 归档符号表），
    // 仅 ECXX_STAGE_TRACE 输出。
    const bool stage_trace = std::getenv("ECXX_STAGE_TRACE") != nullptr;
    double metadata_ms = 0;
    double archive_ms = 0;
    // `.e` 库表声明按短名匹配（krnln 可能被重排到首位，不能按下标）。
    std::unordered_map<std::string, const SupportLibDeclaration*>
        declarations_by_name;
    declarations_by_name.reserve(declarations.size() * 2 + 1);
    for (const SupportLibDeclaration& declaration : declarations) {
        if (!declaration.short_name.empty()) {
            declarations_by_name.emplace(declaration.short_name,
                                         &declaration);
        }
    }
    std::vector<std::string> names = short_names;
    if (names.empty() || names.front() != "krnln") {
        // krnln 必须是库 0：eform 控件类型码高字 = 库序号+1，typeinfos
        // 的窗口类型固定在第 0 条。
        names.erase(std::remove(names.begin(), names.end(), "krnln"),
                    names.end());
        names.insert(names.begin(), "krnln");
    }
    const std::vector<std::string>& static_dirs = profile.static_lib_dirs;
    const std::string static_dirs_text = join_dirs(static_dirs);
    set.libraries.reserve(names.size());
    // notify 16 依赖去重：static_lib_dirs 内命中的按完整路径，系统库按名。
    std::unordered_set<std::string> seen_dependencies;
    const std::string krnln_static_base =
        base_name_lower(profile.krnln_static_name);
    std::uint32_t base = 0;
    for (const std::string& name : names) {
        StaticLibraryInfo lib;
        lib.short_name = name;
        lib.is_krnln = name == "krnln";
        auto prefix = static_library_prefix(name);
        if (!prefix.ok()) {
            if (!allow_dynamic) {
                return common::Status::failure(
                    "STATIC_LIB_PREFIX 支持库 \"" + name + "\": " +
                    prefix.status().to_string());
            }
            set.warnings.push_back("支持库 \"" + name + "\": " +
                                   prefix.status().to_string() +
                                   "；按动态库处理");
            lib.interface_prefix = lowercase_short_name(name);
        } else {
            lib.static_prefix = prefix.value();
            lib.interface_prefix = lib.static_prefix;
        }
        lib.notify_symbol =
            default_notify_symbol(name, lib.static_prefix);
        if (lib.is_krnln) {
            // 核心库由链接模板固定使用 krnln_static.lib（链接器 -LIBPATH
            // 覆盖全部 static_lib_dirs，因此这里取第一个目录构造路径）。
            const std::string first_dir =
                static_dirs.empty() ? std::string() : static_dirs.front();
            lib.static_lib_path =
                common::path_join(first_dir, profile.krnln_static_name);
        } else if (!lib.static_prefix.empty()) {
            // 手册 §3：静态库文件名使用 `<前缀>_static.lib`。Windows 文件
            // 系统大小写不敏感，优先用原短名以保留磁盘上的实际大小写；
            // 数字开头的库才需要前缀（多一个 `_`）。
            lib.static_lib_path =
                find_static_library(static_dirs, name + "_static.lib");
            if (lib.static_lib_path.empty()) {
                lib.static_lib_path = find_static_library(
                    static_dirs, lib.static_prefix + "_static.lib");
            }
        }
        // Phase 1：同名 `<stem>.res`（静态库资源）。存在才记录，缺失是常态；
        // 静态编译时由 CLI 决定是否作为 link 输入并给出诊断。
        lib.static_res_path = static_resource_path(lib.static_lib_path);

        // W31b：profile 的 support_lib_search_dirs 参与定位；找不到时退回
        // libmeta 的默认规则（旧签名保持完全不变）。
        std::string located_support;
        if (support_profile != nullptr) {
            located_support =
                locate_support_library(name, project_dir, *support_profile);
        }
        libmeta::LoadOptions options;
        options.project_dir = std::string(project_dir);
        // `.e` 库表声明的 GUID/版本/命令数上限参与 libmeta 校验；txt 工程
        // 或模块私有库没有声明，保持只读取本机元数据。
        const auto declaration_at = declarations_by_name.find(name);
        if (declaration_at != declarations_by_name.end()) {
            const SupportLibDeclaration& declaration =
                *declaration_at->second;
            options.expected_guid = declaration.guid;
            options.expected_major = declaration.major;
            options.expected_minor = declaration.minor;
            options.expected_command_count_limit =
                declaration.command_count_limit;
        }
        const auto metadata_start = std::chrono::steady_clock::now();
        auto loaded = libmeta::load_library(
            located_support.empty() ? std::string(name) : located_support,
            options);
        if (stage_trace) {
            metadata_ms += std::chrono::duration<double, std::milli>(
                               std::chrono::steady_clock::now() -
                               metadata_start)
                               .count();
        }
        std::string metadata_error;
        if (!loaded.ok()) {
            metadata_error = loaded.status().to_string();
        } else {
            const libmeta::LibraryInfo& info = *loaded.value();
            lib.metadata_loaded = true;
            lib.guid = info.guid;
            lib.display_name = info.name;
            lib.format_version = info.format_version;
            lib.major = info.major_version;
            lib.minor = info.minor_version;
            lib.build = info.build_number;
            lib.req_sys_major = info.req_sys_major;
            lib.req_sys_minor = info.req_sys_minor;
            lib.req_krnl_major = info.req_krnl_major;
            lib.req_krnl_minor = info.req_krnl_minor;
            lib.language = info.language;
            lib.state = info.state;
            lib.dynamic_command_count =
                static_cast<std::uint32_t>(info.commands.size());
            // 手册 §2：notify 14/15/16 的应答。notify 15 是 notify 符号名
            // 的权威来源（原样保留大小写，如 CometHttp/YunImage）。
            lib.static_notify_ok = info.static_notify_ok;
            lib.static_notify_error = info.static_notify_error;
            lib.notify_function_name = info.static_notify_function_name;
            lib.dependent_static_libs = info.static_dependent_libs;
            if (!lib.notify_function_name.empty()) {
                lib.notify_symbol =
                    decorate_notify_symbol(lib.notify_function_name);
            }
            // notify 14 的真实命令函数名优先于 codegen 的 egName 推导；
            // 两者不一致的历史改名命令（GetHexText→Hex 等）在链接期用
            // thunk 兜底，避免把命名规则散落到 codegen。
            if (!lib.static_lib_path.empty()) {
                const auto archive_start = std::chrono::steady_clock::now();
                auto archive =
                    read_static_library_symbols(lib.static_lib_path);
                if (archive.ok()) {
                    collect_symbol_aliases(info, lib.static_prefix,
                                           archive.value(),
                                           lib.symbol_aliases);
                }
                if (stage_trace) {
                    archive_ms += std::chrono::duration<double, std::milli>(
                                      std::chrono::steady_clock::now() -
                                      archive_start)
                                      .count();
                }
            }
            lib.type_count = static_cast<std::uint32_t>(info.types.size());
            lib.types.reserve(info.types.size());
            for (const libmeta::DataTypeInfo& type : info.types) {
                StaticTypeInfo item;
                item.name = type.name;
                item.eg_name = type.eg_name;
                item.state = type.state;
                item.property_count = static_cast<std::uint32_t>(
                    std::max<std::int32_t>(type.property_count, 0));
                // 数据型属性项标志与窗口路径同式：
                // 低 16 位 UD_*，高 16 位 m_wState（bit2 = 只读）。
                // 元数据项少于 property_count 时缺失项补 0（保持旧行为）。
                item.property_flags.assign(item.property_count, 0);
                const std::size_t flag_count =
                    std::min<std::size_t>(type.properties.size(),
                                          item.property_flags.size());
                for (std::size_t p = 0; p < flag_count; ++p) {
                    item.property_flags[p] =
                        static_cast<std::uint32_t>(type.properties[p].ud_type) |
                        (static_cast<std::uint32_t>(type.properties[p].state)
                         << 16);
                }
                item.has_interface = type.has_interface;
                lib.types.push_back(std::move(item));
            }
            if (lib.is_krnln && lib.type_count == 0) {
                // 元数据异常时保持 krnln 51 槽兼容，避免运行期越界。
                lib.type_count = 51;
            }
        }
        // 硬性基线：缺库/GUID/版本/声明命令数不符在所有模式（普通/
        // --dynamic/--independent/--static/--epk-dispatch）都必须直接
        // 失败，禁止 warning 后降级或自动动态回退。唯一的例外是
        // --static 下静态库本身缺失：此时 STATIC_LIB_MISSING 是更直接的
        // 原因，交给下面既有分支报出。
        if (!metadata_error.empty()) {
            const bool static_missing_primary =
                !allow_dynamic && !lib.is_krnln &&
                lib.static_lib_path.empty();
            if (!static_missing_primary) {
                return common::Status::failure("支持库 \"" + name + "\" " +
                                               metadata_error);
            }
        }
        // 手册 §2/§3：静态库可用性 = `<前缀>_static.lib` 存在 + notify
        // 14/15/16 应答 + 静态符号可解析。严格校验只在 --static 执行
        // （普通模式保持既有的“有静态库即静态链接”行为）。
        if (!lib.is_krnln && !lib.static_lib_path.empty()) {
            if (!allow_dynamic) {
                if (!lib.metadata_loaded) {
                    return common::Status::failure(
                        "STATIC_LIB_NOTIFY_MISSING 支持库 \"" + name +
                        "\" 找到静态库 " + lib.static_lib_path +
                        "，但无法读取动态库 .fne 元数据（notify 14/15/16 "
                        "是静态编译的必需依据）");
                }
                auto symbols =
                    read_static_library_symbols(lib.static_lib_path);
                if (!symbols.ok()) {
                    return common::Status::failure(
                        "STATIC_LIB_INVALID 支持库 \"" + name +
                        "\" 的静态库无效: " + symbols.status().to_string());
                }
                if (!lib.static_notify_ok) {
                    set.warnings.push_back(
                        "支持库 \"" + name + "\" 未应答 notify 14" +
                        (lib.static_notify_error.empty()
                             ? std::string()
                             : "（" + lib.static_notify_error + "）") +
                        "；命令符号退回 egName 通用命名匹配");
                }
                if (!lib.notify_symbol.empty()) {
                    const std::vector<std::string>& declared =
                        symbols.value();
                    if (std::find(declared.begin(), declared.end(),
                                  lib.notify_symbol) == declared.end()) {
                        return common::Status::failure(
                            "STATIC_LIB_SYMBOL_MISSING 支持库 \"" + name +
                            "\" 的静态库 " + lib.static_lib_path +
                            " 未导出 notify 符号 " + lib.notify_symbol +
                            "（notify 15 应答 \"" +
                            lib.notify_function_name + "\"）");
                    }
                }
                lib.static_symbols_checked = true;
            }
        }

        // 手册 §2 notify 16：静态库依赖的其它静态库必须加入链接命令。
        // 依赖先按 static_lib_dirs 解析为完整路径；剩下的是 VC/MFC 目录
        // 中的系统库，保留 Bare 名称由 -LIBPATH 解析。已列在
        // profile.system_libs 中的系统库直接跳过（避免重复）。
        if (!lib.static_lib_path.empty()) {
            const std::string self_base =
                base_name_lower(lib.static_lib_path);
            for (const std::string& raw : lib.dependent_static_libs) {
                const std::string dependency = trim_ascii(raw);
                if (dependency.empty()) continue;
                if (is_system_library(profile.system_libs, dependency)) {
                    continue;
                }
                const std::string dependency_base =
                    base_name_lower(dependency);
                if (dependency_base == self_base ||
                    dependency_base == krnln_static_base) {
                    continue;
                }
                DependencyResolution resolved =
                    resolve_dependency(dependency, profile);
                if (!resolved.found) {
                    return common::Status::failure(
                        "STATIC_LIB_DEPENDENCY_MISSING 支持库 \"" + name +
                        "\" 的静态库依赖 \"" + dependency +
                        "\" 未找到（notify 16；已搜索静态库目录 " +
                        static_dirs_text + " 与 VC/MFC 库目录）");
                }
                lib.dependent_libraries.push_back(resolved.argument);
                const std::string key =
                    resolved.use_full_path
                        ? "path:" + common::ascii_lower_copy(resolved.argument)
                        : "name:" + dependency_base;
                if (seen_dependencies.insert(key).second) {
                    set.dependent_libraries.push_back(resolved.argument);
                }
            }
        }

        // W22a1：默认静态模式缺 `<短名>_static.lib` 必须在 codegen/link
        // 之前直接失败；普通/--dynamic/--independent 才允许 .fne 动态后端。
        if (!lib.is_krnln && lib.static_lib_path.empty()) {
            std::string version;
            if (lib.metadata_loaded) {
                version = "，.fne 版本 " + std::to_string(lib.major) + "." +
                          std::to_string(lib.minor) + "." +
                          std::to_string(lib.build);
            }
            if (!allow_dynamic) {
                return common::Status::failure(
                    "STATIC_LIB_MISSING 支持库 \"" + name + "\" 缺少 " +
                    name + "_static.lib（搜索路径 " + static_dirs_text +
                    version +
                    "）；--static 模式禁止回退到 .fne，请去掉 --static（普通"
                    "编译）或改用 --independent");
            }
            std::string path;
            if (!located_support.empty()) {
                path = located_support;
            } else {
                auto located = libmeta::locate_library(name, project_dir);
                if (!located.ok()) {
                    std::string support_dirs_text;
                    if (support_profile != nullptr) {
                        support_dirs_text =
                            join_dirs(support_profile->support_lib_search_dirs);
                    }
                    std::string searched = static_dirs_text + "、" +
                                           std::string(project_dir);
                    if (!support_dirs_text.empty()) {
                        searched += "、" + support_dirs_text;
                    }
                    return common::Status::failure(
                        "支持库 \"" + name + "\" 既没有 " + name +
                        "_static.lib，也无法定位 .fne（搜索目录 " + searched +
                        "）: " + located.status().to_string());
                }
                path = located.value();
            }
            std::string ext = common::extension(path);
            for (char& ch : ext) {
                if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
            }
            if (ext == ".fnr") {
                // .fnr 没有命令名表；同目录必须存在同版本 .fne 供构建期取元数据。
                const std::string fne_path =
                    path.substr(0, path.size() - ext.size()) + ".fne";
                if (!common::path_exists(fne_path)) {
                    return common::Status::failure(
                        "支持库 \"" + name +
                        "\" 只有 .fnr 且找不到同名 .fne，无法构建动态描述表: " +
                        path);
                }
                path = fne_path;
                ext = ".fne";
            }
            if (ext != ".fne") {
                return common::Status::failure(
                    "支持库 \"" + name + "\" 的动态文件不是 .fne: " + path);
            }
            auto digest = sha256_file_hex(path);
            if (!digest.ok()) {
                return common::Status::failure(
                    "支持库 \"" + name + "\" 计算 SHA-256 失败: " +
                    digest.status().to_string());
            }
            lib.dynamic = true;
            lib.dynamic_path = path;
            lib.dynamic_file_name = common::file_name(path);
            lib.dynamic_sha256 = digest.value();
            lib.dynamic_sha8 = digest.value().substr(0, 8);
            lib.dynamic_resource = std::string(kDynamicResourcePrefix) + name +
                                   "_" + lib.dynamic_sha8;
            if (!lib.metadata_loaded) {
                return common::Status::failure(
                    "支持库 \"" + name + "\" 的 .fne 元数据读取失败，无法动态链接");
            }
        }
        lib.typeinfo_base = base;
        base += lib.type_count;
        set.libraries.push_back(std::move(lib));
    }
    set.total_types = base;
    if (stage_trace) {
        std::fprintf(stderr,
                     "stage-trace: static-libs meta=%.1fms archive=%.1fms "
                     "libs=%zu\n",
                     metadata_ms, archive_ms, set.libraries.size());
    }
    return set;
}

}  // namespace

common::Result<StaticLibrarySet> load_static_libraries(
    const std::vector<std::string>& short_names, std::string_view project_dir,
    const link::TargetProfile& profile, bool allow_dynamic,
    std::span<const SupportLibDeclaration> declarations) {
    return load_static_libraries_impl(short_names, project_dir, profile,
                                      &profile, allow_dynamic, declarations);
}

common::Result<StaticLibrarySet> load_static_libraries(
    const std::vector<std::string>& short_names, std::string_view project_dir,
    std::string_view static_lib_dir, bool allow_dynamic,
    std::span<const SupportLibDeclaration> declarations) {
    link::TargetProfile profile = link::default_target_profile();
    profile.static_lib_dirs.clear();
    if (!static_lib_dir.empty()) {
        profile.static_lib_dirs.emplace_back(static_lib_dir);
    }
    // 旧入口只用单一静态库目录；支持库搜索保持 libmeta 默认规则。
    return load_static_libraries_impl(short_names, project_dir, profile,
                                      nullptr, allow_dynamic, declarations);
}

}  // namespace ecxx::codegen
