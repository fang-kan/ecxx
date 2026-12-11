// ecxx — 支持库/模块/静态库统一降级搜索自测（W36）
#include "cli/tests/self_test_common.h"

#include "bind/module_import.h"
#include "cli/env_report.h"
#include "common/library_env.h"
#include "common/text_util.h"
#include "libmeta/reader.h"
#include "link/target_profile.h"
#include "writer/container_writer.h"

#include <cstdint>
#include <cstdlib>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::cli {
namespace detail {
namespace {

// 保存/恢复一个环境变量（UTF-16 接口，与 library_env 读取口径一致）。
class WideEnvGuard {
public:
    explicit WideEnvGuard(const wchar_t* name) : name_(name) {
        const DWORD required = GetEnvironmentVariableW(name_.c_str(), nullptr, 0);
        if (required != 0) {
            std::wstring buffer(required, L'\0');
            const DWORD written = GetEnvironmentVariableW(
                name_.c_str(), buffer.data(), required);
            if (written != 0 && written < required) {
                buffer.resize(written);
                had_ = true;
                value_ = std::move(buffer);
            }
        }
    }
    ~WideEnvGuard() {
        SetEnvironmentVariableW(name_.c_str(),
                                had_ ? value_.c_str() : nullptr);
    }
    WideEnvGuard(const WideEnvGuard&) = delete;
    WideEnvGuard& operator=(const WideEnvGuard&) = delete;

    void set(std::string_view utf8_value) {
        auto wide = common::utf8_to_wide(utf8_value);
        SetEnvironmentVariableW(name_.c_str(),
                                wide.ok() ? wide.value().c_str() : L"");
    }
    void clear() { SetEnvironmentVariableW(name_.c_str(), nullptr); }

private:
    std::wstring name_;
    std::wstring value_;
    bool had_ = false;
};

Status write_test_file(const std::string& directory,
                       std::string_view relative) {
    return w13b_write_project(directory,
                              {{std::string(relative), "ecxx-env-test"}});
}

bool path_equal_ci(std::string_view left, std::string_view right) {
    return common::ascii_lower_copy(common::normalize_directory(left)) ==
           common::ascii_lower_copy(common::normalize_directory(right));
}

bool contains_path_ci(const std::vector<std::string>& dirs,
                      std::string_view path) {
    for (const std::string& dir : dirs) {
        if (path_equal_ci(dir, path)) return true;
    }
    return false;
}

bool contains_text_ci(std::string_view text, std::string_view needle) {
    return common::ascii_lower_copy(text).find(
               common::ascii_lower_copy(needle)) != std::string::npos;
}

// 在 JSON 数组里按字段查找对象；path=true 时按目录规则（大小写不敏感）比较。
const common::json::Value* json_find(const common::json::Value& array,
                                     std::string_view field,
                                     std::string_view value, bool path) {
    for (const common::json::Value& item : array.items()) {
        const common::json::Value* found = item.find(field);
        if (found == nullptr || !found->is_string()) continue;
        if (path ? path_equal_ci(found->as_string(), value)
                 : found->as_string() == value) {
            return &item;
        }
    }
    return nullptr;
}

bool json_bool(const common::json::Value& object, std::string_view field,
               bool expected) {
    const common::json::Value* found = object.find(field);
    return found != nullptr && found->is_bool() &&
           found->as_bool() == expected;
}

std::string json_string(const common::json::Value& object,
                        std::string_view field) {
    const common::json::Value* found = object.find(field);
    return found != nullptr && found->is_string() ? found->as_string()
                                                   : std::string();
}

// 最小 `.e`：空程序 + 一条 0x0C 模块记录（缺失模块诊断）。
Status write_module_e(const std::string& path,
                      const std::string& module_path) {
    ast::Program program;
    writer::ContainerWriteRequest request;
    request.program = &program;
    writer::FromTxtModule module;
    module.name = "ecxxenvmod";
    module.path = module_path;
    request.modules = {module};
    auto bytes = writer::write_container(request);
    if (!bytes.ok()) return bytes.status();
    return common::write_all(path, bytes.value());
}

}  // namespace

// 1. 工程/源码目录优先于 IDE 层（--e-home 也有同名库时仍走工程目录）。
Status test_w36_project_priority() {
    const std::string base = unique_w16a_directory();
    if (base.empty()) return fail("w36_project_priority: 临时目录失败");
    const std::string project = common::path_join(base, "proj");
    const std::string home = common::path_join(base, "home");
    Status status =
        write_test_file(project, "ecxxenvlib.fne");
    if (status.ok()) status = write_test_file(home, "lib/ecxxenvlib.fne");
    if (!status.ok()) {
        remove_directory_tree(base);
        return status;
    }
    common::set_cli_e_homes({home});
    auto located = libmeta::locate_library("ecxxenvlib", project);
    common::set_cli_e_homes({});
    Status result;
    if (!located.ok()) {
        result = fail("w36_project_priority: 定位失败: " +
                      located.status().to_string());
    } else if (!path_equal_ci(located.value(),
                              common::path_join(project, "ecxxenvlib.fne"))) {
        result = fail("w36_project_priority: 未优先工程目录: " +
                      located.value());
    }
    remove_directory_tree(base);
    return result;
}

// 2. --e-home 的 lib/ecom 命中，且 CLI 值优先于旧硬编码目录。
Status test_w36_e_home_lib_ecom_hit() {
    const std::string base = unique_w16a_directory();
    if (base.empty()) return fail("w36_e_home_hit: 临时目录失败");
    const std::string home = common::path_join(base, "home");
    Status status = write_test_file(home, "lib/ecxxenvlib2.fne");
    if (status.ok()) status = write_test_file(home, "ecom/ecxxenvmod.ec");
    if (!status.ok()) {
        remove_directory_tree(base);
        return status;
    }
    const std::string home_lib = common::path_join(home, "lib");
    const std::string home_ecom = common::path_join(home, "ecom");

    // 模块：绝对路径缺失 → basename 回退命中 home\ecom（来源=E 安装目录）。
    common::set_cli_e_homes({home});
    const bind::ModuleFileResolution resolution =
        bind::resolve_module_candidates(
            "C:\\no\\such\\w36\\ecxxenvmod.ec",
            common::path_join(base, "proj"));
    Status result;
    if (resolution.missing || resolution.candidates.empty()) {
        result = fail("w36_e_home_hit: 模块未命中 e-home ecom: " +
                      resolution.error);
    } else if (!path_equal_ci(resolution.candidates.front().path,
                              common::path_join(home_ecom,
                                                "ecxxenvmod.ec"))) {
        result = fail("w36_e_home_hit: 模块命中错误路径: " +
                      resolution.candidates.front().path);
    } else if (resolution.candidates.front().source !=
               bind::ModuleSource::kAbsoluteFallbackAutoInstall) {
        result = fail("w36_e_home_hit: 模块来源标签不是 E 安装目录");
    }

    // 静态库：E 根派生 home\static_lib 已进入安装层。
    if (result.ok() &&
        !contains_path_ci(common::static_lib_install_dirs(),
                          common::path_join(home, "static_lib"))) {
        result = fail("w36_e_home_hit: 静态库目录缺少 e-home static_lib");
    }

    // 支持库：home\lib 位于旧硬编码 D:\e\lib 之前。
    const std::vector<std::string> dirs = common::support_library_dirs("");
    if (result.ok()) {
        std::size_t home_index = dirs.size();
        std::size_t legacy_index = dirs.size();
        for (std::size_t i = 0; i < dirs.size(); ++i) {
            if (path_equal_ci(dirs[i], home_lib)) home_index = i;
            if (path_equal_ci(dirs[i], "D:\\e\\lib")) legacy_index = i;
        }
        if (home_index == dirs.size()) {
            result = fail("w36_e_home_hit: 支持库目录缺少 e-home lib");
        } else if (legacy_index == dirs.size() || home_index > legacy_index) {
            result = fail("w36_e_home_hit: e-home lib 未优先于旧硬编码");
        }
    }

    // CLI 端到端：--e-home 注入后，缺失库诊断列出 home\lib。
    if (result.ok()) {
        common::set_cli_e_homes({});
        const CliResult missing =
            run_cli({"--e-home", home, "lib-info",
                     "ecxxenv_missing_lib_w36"});
        common::set_cli_e_homes({});
        if (missing.code != 3) {
            result = fail("w36_e_home_hit: --e-home 缺失库 rc=" +
                          std::to_string(missing.code));
        } else if (!contains_text_ci(missing.err, home_lib)) {
            result = fail("w36_e_home_hit: 诊断未列出 --e-home lib: " +
                          missing.err.substr(0, 600));
        }
    }
    remove_directory_tree(base);
    return result;
}

// 3. ECXX_E_HOME：非法条目 warning 后忽略，合法条目生效。
Status test_w36_env_home_warning() {
    const std::string base = unique_w16a_directory();
    if (base.empty()) return fail("w36_env_home: 临时目录失败");
    const std::string home = common::path_join(base, "home");
    const std::string bad = common::path_join(base, "no_such_home");
    Status status = write_test_file(home, "lib/ecxxenvlib3.fne");
    if (!status.ok()) {
        remove_directory_tree(base);
        return status;
    }
    WideEnvGuard env(L"ECXX_E_HOME");
    env.set(bad + ";" + home);
    common::set_cli_e_homes({});
    const std::vector<std::string> dirs = common::support_library_dirs("");
    const std::vector<std::string> warnings =
        common::environment_home_warnings();
    // CLI --e-home（base）优先于 ECXX_E_HOME（home），两者都保留。
    common::set_cli_e_homes({base});
    const std::vector<std::string> cli_roots = common::e_home_roots();
    common::set_cli_e_homes({});
    env.clear();
    common::set_cli_e_homes({});
    Status result;
    bool warned = false;
    for (const std::string& warning : warnings) {
        if (warning.find("ECXX_E_HOME") != std::string::npos &&
            contains_text_ci(warning, bad)) {
            warned = true;
        }
    }
    if (!warned) {
        result = fail("w36_env_home: 非法 ECXX_E_HOME 未产生 warning");
    } else if (!contains_path_ci(dirs, common::path_join(home, "lib"))) {
        result = fail("w36_env_home: 合法 ECXX_E_HOME 未进入搜索目录");
    } else if (cli_roots.empty() || !path_equal_ci(cli_roots.front(), base) ||
               !contains_path_ci(cli_roots, home)) {
        result = fail("w36_env_home: --e-home 未优先于 ECXX_E_HOME");
    }
    remove_directory_tree(base);
    return result;
}

// 4. 注册表缺失/不可用时继续降级：ecxx.exe 目录层与旧硬编码仍可用。
Status test_w36_fallback_order() {
    WideEnvGuard env(L"ECXX_E_HOME");
    env.clear();
    WideEnvGuard static_env1(L"ECXX_STATIC_LIB_DIR");
    static_env1.clear();
    WideEnvGuard static_env2(L"ET_STATIC_LIB");
    static_env2.clear();
    common::set_cli_e_homes({});
    const common::EnvironmentHomes homes = common::environment_homes();
    const std::vector<std::string> dirs = common::support_library_dirs("");
    // --target-profile 显式 static_lib_dirs 只能被追加，不得被覆盖/前插。
    link::TargetProfile explicit_profile;
    explicit_profile.static_lib_dirs = {"Z:\\explicit_static"};
    const std::vector<std::string> merged_static =
        link::resolved_target_profile(std::move(explicit_profile))
            .static_lib_dirs;
    common::set_cli_e_homes({});
    Status result;
    if (merged_static.empty() ||
        merged_static.front() != "Z:\\explicit_static") {
        result = fail("w36_fallback: 显式 static_lib_dirs 被覆盖/前插");
    } else if (!contains_path_ci(merged_static, "D:\\e\\static_lib")) {
        result = fail("w36_fallback: 静态库追加层缺少旧硬编码");
    } else if (homes.executable_dir.empty()) {
        result = fail("w36_fallback: 未解析 ecxx.exe 目录");
    } else if (!contains_path_ci(dirs,
                                 common::path_join(homes.executable_dir,
                                                   "lib"))) {
        result = fail("w36_fallback: 搜索目录缺少 ecxx.exe 目录层");
    } else if (!contains_path_ci(dirs, "D:\\e\\lib") ||
               !contains_path_ci(dirs, "C:\\e\\lib")) {
        result = fail("w36_fallback: 搜索目录缺少旧硬编码回退");
    } else {
        // 注册表 Path 是 lib 目录，绝不能派生出 lib\lib。
        for (const std::string& dir : dirs) {
            if (contains_text_ci(dir, "\\lib\\lib")) {
                result = fail("w36_fallback: 出现 lib\\lib: " + dir);
                break;
            }
        }
        if (result.ok() && homes.registry_found) {
            const std::string expected_root =
                common::parent_path(homes.registry_lib_dir);
            if (!homes.registry_lib_dir.empty() &&
                !contains_path_ci(dirs, homes.registry_lib_dir) &&
                !contains_path_ci(dirs,
                                  common::path_join(expected_root, "lib"))) {
                result = fail("w36_fallback: 注册表 lib 未进入搜索目录");
            }
        }
    }
    return result;
}

// 5. 全部缺失：库与模块均硬报错，文案含所有搜索目录与 --e-home 提示。
Status test_w36_all_missing_hard_error() {
    const std::string base = unique_w16a_directory();
    if (base.empty()) return fail("w36_all_missing: 临时目录失败");
    const std::string e_path = common::path_join(base, "w36miss.e");
    Status status = write_module_e(
        e_path, "C:\\no\\such\\w36\\ecxxenv_missing_mod_w36.ec");
    if (!status.ok()) {
        remove_directory_tree(base);
        return status;
    }
    // 库：lib-info 缺失 → rc=3。
    common::set_cli_e_homes({});
    const CliResult lib_result =
        run_cli({"lib-info", "ecxxenv_missing_lib_w36b"});
    // 模块：exe 导入期缺失 → rc=3。
    const CliResult mod_result =
        run_cli({"exe", e_path, common::path_join(base, "w36miss.exe")});
    common::set_cli_e_homes({});
    Status result;
    if (lib_result.code != 3) {
        result = fail("w36_all_missing: 缺失库 rc=" +
                      std::to_string(lib_result.code));
    } else if (lib_result.err.find("已搜索") == std::string::npos ||
               lib_result.err.find("D:\\e\\lib") == std::string::npos ||
               lib_result.err.find("--e-home") == std::string::npos ||
               lib_result.err.find("ECXX_E_HOME") == std::string::npos) {
        result = fail("w36_all_missing: 库诊断不完整: " +
                      lib_result.err.substr(0, 600));
    } else if (mod_result.code != 3) {
        result = fail("w36_all_missing: 缺失模块 rc=" +
                      std::to_string(mod_result.code) + " err=" +
                      mod_result.err.substr(0, 400));
    } else if (mod_result.err.find("已尝试") == std::string::npos ||
               mod_result.err.find("D:\\e\\ecom") == std::string::npos ||
               mod_result.err.find("--e-home") == std::string::npos ||
               mod_result.err.find("ECXX_E_HOME") == std::string::npos) {
        result = fail("w36_all_missing: 模块诊断不完整: " +
                      mod_result.err.substr(0, 700));
    }
    remove_directory_tree(base);
    return result;
}

// 6. --e-home 指向 lib 目录本身仍可用（容错），不出现 lib\lib。
Status test_w36_e_home_points_to_lib() {
    const std::string base = unique_w16a_directory();
    if (base.empty()) return fail("w36_e_home_lib: 临时目录失败");
    // 目录名就叫 lib，最容易触发 `lib\lib` 的错误派生。
    const std::string home_lib =
        common::path_join(common::path_join(base, "home"), "lib");
    Status status = write_test_file(home_lib, "ecxxenvlib4.fne");
    if (!status.ok()) {
        remove_directory_tree(base);
        return status;
    }
    common::set_cli_e_homes({home_lib});
    const std::vector<std::string> dirs = common::support_library_dirs("");
    auto located = libmeta::locate_library("ecxxenvlib4", "");
    common::set_cli_e_homes({});
    Status result;
    if (!located.ok()) {
        result = fail("w36_e_home_lib: 指向 lib 目录时定位失败: " +
                      located.status().to_string());
    } else if (!path_equal_ci(located.value(),
                              common::path_join(home_lib,
                                                "ecxxenvlib4.fne"))) {
        result = fail("w36_e_home_lib: 命中路径错误: " + located.value());
    } else if (!contains_path_ci(dirs, home_lib)) {
        result = fail("w36_e_home_lib: 搜索目录未接受 lib 目录自身");
    } else {
        for (const std::string& dir : dirs) {
            if (contains_text_ci(dir, "\\lib\\lib")) {
                result = fail("w36_e_home_lib: 出现 lib\\lib: " + dir);
                break;
            }
        }
    }
    remove_directory_tree(base);
    return result;
}

// 7. --independent 运行期文件搜索目录：统一 E 根（--e-home 派生 lib）必须
//    排在旧硬编码与 target profile 显式兜底之前；兜底只追加且去重。
Status test_w36_independent_runtime_dirs() {
    const std::string base = unique_w16a_directory();
    if (base.empty()) return fail("w36_independent_dirs: 临时目录失败");
    const std::string home = common::path_join(base, "home");
    Status status = write_test_file(home, "lib/ecxxenvlib5.fne");
    if (!status.ok()) {
        remove_directory_tree(base);
        return status;
    }
    const std::string project = common::path_join(base, "proj");
    const std::string home_lib = common::path_join(home, "lib");
    const std::string profile_dir = "Z:\\ecxx_profile_fallback";
    common::set_cli_e_homes({home});
    const std::vector<std::string> dirs = common::support_library_dirs(
        project, {profile_dir, "D:\\e\\lib"});
    common::set_cli_e_homes({});
    const auto index_of = [&dirs](std::string_view path) {
        for (std::size_t i = 0; i < dirs.size(); ++i) {
            if (path_equal_ci(dirs[i], path)) return i;
        }
        return dirs.size();
    };
    const std::size_t project_index = index_of(project);
    const std::size_t home_index = index_of(home_lib);
    const std::size_t legacy_index = index_of("D:\\e\\lib");
    const std::size_t legacy_c_index = index_of("C:\\e\\lib");
    const std::size_t profile_index = index_of(profile_dir);
    std::size_t legacy_count = 0;
    for (const std::string& dir : dirs) {
        if (path_equal_ci(dir, "D:\\e\\lib")) ++legacy_count;
    }
    Status result;
    if (project_index == dirs.size() || home_index == dirs.size()) {
        result = fail("w36_independent_dirs: 缺少工程目录或 --e-home lib");
    } else if (legacy_index == dirs.size() || legacy_c_index == dirs.size()) {
        result = fail("w36_independent_dirs: 缺少旧硬编码兜底");
    } else if (profile_index == dirs.size()) {
        result = fail("w36_independent_dirs: 缺少 profile 兜底目录");
    } else if (!(project_index < home_index && home_index < legacy_index &&
                 legacy_index < legacy_c_index &&
                 legacy_c_index < profile_index)) {
        result = fail("w36_independent_dirs: 搜索顺序不合理");
    } else if (legacy_count != 1) {
        result = fail("w36_independent_dirs: 兜底未去重");
    }
    remove_directory_tree(base);
    return result;
}

// ---------- B104：`ecxx env` 环境探测 ----------

// 8. 默认摘要：--e-home 下 lib/ecom/static_lib 存在，roots 带 source=cli。
Status test_env_summary() {
    const std::string base = unique_w16a_directory();
    if (base.empty()) return fail("env_summary: 临时目录失败");
    const std::string home = common::path_join(base, "home");
    Status status = write_test_file(home, "lib/ecxxenvlibA.fne");
    if (status.ok()) status = write_test_file(home, "ecom/ecxxenvmodA.ec");
    if (status.ok()) {
        status = write_test_file(home, "static_lib/ecxxenvlibA_static.lib");
    }
    if (!status.ok()) {
        remove_directory_tree(base);
        return status;
    }
    const std::string home_lib = common::path_join(home, "lib");
    const std::string home_ecom = common::path_join(home, "ecom");
    const std::string home_static = common::path_join(home, "static_lib");

    common::set_cli_e_homes({});
    const CliResult text = run_cli({"--e-home", home, "env"});
    const CliResult json = run_cli({"--e-home", home, "env", "--json"});
    common::set_cli_e_homes({});

    Status result;
    if (text.code != 0) {
        result = fail("env_summary: 文本 rc=" + std::to_string(text.code));
    } else if (!contains_text_ci(text.out, "status=found") ||
               !contains_text_ci(text.out, "source=cli") ||
               !contains_text_ci(text.out, home)) {
        result = fail("env_summary: 文本缺少 root/source: " +
                      text.out.substr(0, 400));
    } else if (json.code != 0) {
        result = fail("env_summary: JSON rc=" + std::to_string(json.code));
    } else {
        auto parsed = common::json::parse(json.out);
        if (!parsed.ok()) {
            result = fail("env_summary: JSON 解析失败: " +
                          parsed.status().to_string());
        } else {
            const common::json::Value& root = parsed.value();
            const common::json::Value* roots = root.find("roots");
            const common::json::Value* dirs = root.find("dirs");
            const common::json::Value* files = root.find("files");
            if (json_string(root, "schema") != "ecxx-env/1" ||
                json_string(root, "command") != "env" ||
                json_string(root, "status") != "found" ||
                !json_bool(root, "ok", true)) {
                result = fail("env_summary: 根字段不符");
            } else if (roots == nullptr || !roots->is_array() ||
                       dirs == nullptr || !dirs->is_array() ||
                       files == nullptr || !files->is_array()) {
                result = fail("env_summary: roots/dirs/files 缺失");
            } else {
                const common::json::Value* root_item =
                    json_find(*roots, "path", home, true);
                const common::json::Value* lib_dir =
                    json_find(*dirs, "path", home_lib, true);
                const common::json::Value* ecom_dir =
                    json_find(*dirs, "path", home_ecom, true);
                const common::json::Value* static_dir =
                    json_find(*dirs, "path", home_static, true);
                if (root_item == nullptr ||
                    json_string(*root_item, "source") != "cli" ||
                    !json_bool(*root_item, "exists", true)) {
                    result = fail("env_summary: roots 未标 cli/存在: " +
                                  home);
                } else if (lib_dir == nullptr ||
                           json_string(*lib_dir, "kind") != "lib" ||
                           !json_bool(*lib_dir, "exists", true)) {
                    result = fail("env_summary: lib 目录未标记存在: " +
                                  home_lib);
                } else if (ecom_dir == nullptr ||
                           !json_bool(*ecom_dir, "exists", true)) {
                    result = fail("env_summary: ecom 目录未标记存在: " +
                                  home_ecom);
                } else if (static_dir == nullptr ||
                           !json_bool(*static_dir, "exists", true)) {
                    result = fail("env_summary: static_lib 目录未标记存在: " +
                                  home_static);
                }
            }
        }
    }
    remove_directory_tree(base);
    return result;
}

// 9. --libs：短名/版本/静态库命中；--search 只保留命中的短名。
Status test_env_libs() {
    const std::string base = unique_w16a_directory();
    if (base.empty()) return fail("env_libs: 临时目录失败");
    const std::string home = common::path_join(base, "home");
    Status status = write_test_file(home, "lib/ecxxenvlibA.fne");
    if (status.ok()) status = write_test_file(home, "lib/ecxxenvlibB.fnr");
    if (status.ok()) status = write_test_file(home, "lib/ecxxenvlibC.fne");
    if (status.ok()) {
        status = write_test_file(home, "static_lib/ecxxenvlibA_static.lib");
    }
    if (!status.ok()) {
        remove_directory_tree(base);
        return status;
    }

    common::set_cli_e_homes({});
    const CliResult json =
        run_cli({"--e-home", home, "env", "--libs", "--search", "ecxxenv",
                 "--json"});
    const CliResult text =
        run_cli({"--e-home", home, "env", "--libs", "--search", "ecxxenv"});
    common::set_cli_e_homes({});

    Status result;
    if (json.code != 0 || text.code != 0) {
        result = fail("env_libs: rc json=" + std::to_string(json.code) +
                      " text=" + std::to_string(text.code));
    } else if (!contains_text_ci(text.out, "lib ecxxenvlibA") ||
               !contains_text_ci(text.out, "static=yes") ||
               !contains_text_ci(text.out, "kind=fnr")) {
        result = fail("env_libs: 文本缺少短名/静态库命中: " +
                      text.out.substr(0, 500));
    } else {
        auto parsed = common::json::parse(json.out);
        if (!parsed.ok()) {
            result = fail("env_libs: JSON 解析失败: " +
                          parsed.status().to_string());
        } else {
            const common::json::Value* libs = parsed.value().find("libs");
            const common::json::Value* page =
                libs != nullptr ? libs->find("page") : nullptr;
            const common::json::Value* items =
                libs != nullptr ? libs->find("items") : nullptr;
            if (page == nullptr || items == nullptr) {
                result = fail("env_libs: libs.page/items 缺失");
            } else if (page->find("total") == nullptr ||
                       page->find("total")->as_int64() != 3 ||
                       page->find("returned") == nullptr ||
                       page->find("returned")->as_int64() != 3 ||
                       !json_bool(*page, "truncated", false)) {
                result = fail("env_libs: page 计数不符");
            } else {
                const common::json::Value* lib_a =
                    json_find(*items, "short_name", "ecxxenvlibA", false);
                const common::json::Value* lib_b =
                    json_find(*items, "short_name", "ecxxenvlibB", false);
                if (lib_a == nullptr || lib_b == nullptr) {
                    result = fail("env_libs: 缺少伪造支持库条目");
                } else if (!json_bool(*lib_a, "static_lib", true)) {
                    result = fail("env_libs: A 未命中 <短名>_static.lib");
                } else if (json_bool(*lib_b, "static_lib", true)) {
                    result = fail("env_libs: B 误报 static.lib");
                } else if (json_string(*lib_b, "kind") != "fnr") {
                    result = fail("env_libs: B kind 不是 fnr");
                }
            }
        }
    }
    remove_directory_tree(base);
    return result;
}

// 10. --modules：名称/大小/修改时间；--search 过滤。
Status test_env_modules() {
    const std::string base = unique_w16a_directory();
    if (base.empty()) return fail("env_modules: 临时目录失败");
    const std::string home = common::path_join(base, "home");
    Status status = write_test_file(home, "ecom/ecxxenvmodA.ec");
    if (status.ok()) status = write_test_file(home, "ecom/ecxxenvmodB.ec");
    if (!status.ok()) {
        remove_directory_tree(base);
        return status;
    }

    common::set_cli_e_homes({});
    const CliResult json =
        run_cli({"--e-home", home, "env", "--modules", "--search",
                 "ecxxenvmod", "--json"});
    const CliResult text =
        run_cli({"--e-home", home, "env", "--modules", "--search",
                 "ecxxenvmod"});
    common::set_cli_e_homes({});

    Status result;
    if (json.code != 0 || text.code != 0) {
        result = fail("env_modules: rc json=" + std::to_string(json.code) +
                      " text=" + std::to_string(text.code));
    } else if (!contains_text_ci(text.out, "module ecxxenvmodA") ||
               !contains_text_ci(text.out, "size=13")) {
        result = fail("env_modules: 文本缺少名称/大小: " + text.out);
    } else {
        auto parsed = common::json::parse(json.out);
        if (!parsed.ok()) {
            result = fail("env_modules: JSON 解析失败: " +
                          parsed.status().to_string());
        } else {
            const common::json::Value* modules =
                parsed.value().find("modules");
            const common::json::Value* page =
                modules != nullptr ? modules->find("page") : nullptr;
            const common::json::Value* items =
                modules != nullptr ? modules->find("items") : nullptr;
            if (page == nullptr || items == nullptr) {
                result = fail("env_modules: modules.page/items 缺失");
            } else if (page->find("total") == nullptr ||
                       page->find("total")->as_int64() != 2) {
                result = fail("env_modules: total 不是 2");
            } else {
                const common::json::Value* module =
                    json_find(*items, "name", "ecxxenvmodA", false);
                if (module == nullptr) {
                    result = fail("env_modules: 缺少 ecxxenvmodA");
                } else if (module->find("size") == nullptr ||
                           module->find("size")->as_int64() != 13) {
                    result = fail("env_modules: size 不是 13");
                } else if (json_string(*module, "modified").empty()) {
                    result = fail("env_modules: modified 为空");
                }
            }
        }
    }
    remove_directory_tree(base);
    return result;
}

// 11. --limit 截断提示与 --search 组合；all 不限。
Status test_env_search_limit() {
    const std::string base = unique_w16a_directory();
    if (base.empty()) return fail("env_search_limit: 临时目录失败");
    const std::string home = common::path_join(base, "home");
    Status status;
    for (int i = 1; i <= 5; ++i) {
        status = write_test_file(
            home, "lib/ecxxenvlim" + std::to_string(i) + ".fne");
        if (!status.ok()) break;
    }
    if (!status.ok()) {
        remove_directory_tree(base);
        return status;
    }

    common::set_cli_e_homes({});
    const CliResult json = run_cli(
        {"--e-home", home, "env", "--libs", "--search", "ecxxenvlim",
         "--limit", "2", "--json"});
    const CliResult text = run_cli(
        {"--e-home", home, "env", "--libs", "--search", "ecxxenvlim",
         "--limit", "2"});
    const CliResult all = run_cli(
        {"--e-home", home, "env", "--libs", "--search", "ecxxenvlim",
         "--limit", "all", "--json"});
    const CliResult invalid =
        run_cli({"--e-home", home, "env", "--limit", "abc"});
    common::set_cli_e_homes({});

    Status result;
    if (json.code != 0 || text.code != 0 || all.code != 0) {
        result = fail("env_search_limit: rc json=" +
                      std::to_string(json.code) + " text=" +
                      std::to_string(text.code) + " all=" +
                      std::to_string(all.code));
    } else if (invalid.code != 2) {
        result = fail("env_search_limit: 非法 --limit rc=" +
                      std::to_string(invalid.code));
    } else if (!contains_text_ci(text.out, "还有 3 项") ||
               !contains_text_ci(text.out, "--limit")) {
        result = fail("env_search_limit: 文本截断提示缺失: " +
                      text.out.substr(0, 400));
    } else {
        auto parsed = common::json::parse(json.out);
        auto parsed_all = common::json::parse(all.out);
        if (!parsed.ok() || !parsed_all.ok()) {
            result = fail("env_search_limit: JSON 解析失败");
        } else {
            const common::json::Value* libs = parsed.value().find("libs");
            const common::json::Value* page =
                libs != nullptr ? libs->find("page") : nullptr;
            const common::json::Value* items =
                libs != nullptr ? libs->find("items") : nullptr;
            const common::json::Value* libs_all =
                parsed_all.value().find("libs");
            const common::json::Value* page_all =
                libs_all != nullptr ? libs_all->find("page") : nullptr;
            if (page == nullptr || items == nullptr || page_all == nullptr) {
                result = fail("env_search_limit: libs.page/items 缺失");
            } else if (page->find("total") == nullptr ||
                       page->find("total")->as_int64() != 5 ||
                       page->find("returned") == nullptr ||
                       page->find("returned")->as_int64() != 2 ||
                       !json_bool(*page, "truncated", true)) {
                result = fail("env_search_limit: 截断 page 不符");
            } else if (json_string(*page, "next_limit_hint").find("3") ==
                       std::string::npos) {
                result = fail("env_search_limit: next_limit_hint 未含 3");
            } else if (items->items().size() != 2 ||
                       json_string(items->items().front(), "short_name") !=
                           "ecxxenvlim1") {
                result = fail("env_search_limit: 返回条目/排序不符");
            } else if (page_all->find("returned") == nullptr ||
                       page_all->find("returned")->as_int64() != 5 ||
                       !json_bool(*page_all, "truncated", false)) {
                result = fail("env_search_limit: --limit all 未返回全部");
            }
        }
    }
    remove_directory_tree(base);
    return result;
}

// 12. 未找到布局：文本提示 --e-home/ECXX_E_HOME，JSON status=not_found，
//     rc 仍为 0（直接渲染空报告，避免依赖本机注册表是否安装 IDE）。
Status test_env_not_found_hint() {
    const EnvReport report;
    std::ostringstream text;
    render_env_text(report, text);
    Status result;
    if (text.str().find("未找到") == std::string::npos ||
        text.str().find("--e-home") == std::string::npos ||
        text.str().find("ECXX_E_HOME") == std::string::npos) {
        result = fail("env_not_found: 文本缺少未找到提示: " + text.str());
    } else {
        const common::json::Value json = render_env_json(report);
        const common::json::Value* roots = json.find("roots");
        if (json_string(json, "schema") != "ecxx-env/1" ||
            json_string(json, "status") != "not_found" ||
            !json_bool(json, "ok", true)) {
            result = fail("env_not_found: JSON 根字段不符");
        } else if (roots == nullptr || !roots->is_array() ||
                   !roots->items().empty()) {
            result = fail("env_not_found: roots 应为空数组");
        }
    }
    return result;
}

// ---------- 测试注册表 ----------
constexpr TestCase kW36Tests[] = {
    {"project_priority", TestGroup::kLibmeta, &test_w36_project_priority},
    {"e_home_lib_ecom_hit", TestGroup::kModel, &test_w36_e_home_lib_ecom_hit},
    {"env_home_warning", TestGroup::kLibmeta, &test_w36_env_home_warning},
    {"fallback_order", TestGroup::kLibmeta, &test_w36_fallback_order},
    {"all_missing_hard_error", TestGroup::kEmit,
     &test_w36_all_missing_hard_error},
    {"e_home_points_to_lib", TestGroup::kLibmeta,
     &test_w36_e_home_points_to_lib},
    {"independent_runtime_dirs", TestGroup::kLibmeta,
     &test_w36_independent_runtime_dirs},
    {"env_summary", TestGroup::kCli, &test_env_summary},
    {"env_libs", TestGroup::kLibmeta, &test_env_libs},
    {"env_modules", TestGroup::kModel, &test_env_modules},
    {"env_search_limit", TestGroup::kCli, &test_env_search_limit},
    {"env_not_found_hint", TestGroup::kCli, &test_env_not_found_hint},
};

void RegisterLibraryEnvTests(TestRegistry& registry) {
    registry.add("W36", kW36Tests);
}

}  // namespace detail
}  // namespace ecxx::cli
