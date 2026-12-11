// ecxx — 支持库/模块/静态库统一降级搜索环境（W36，2026-11-21）
//
// 取证与设计见 docs/reference/library-search-paths.md。本模块位于 common
// 层，只负责“易语言 IDE 根”的统一解析与派生目录，不依赖 libmeta/link/cli。
//
// 优先级（越显式越靠前）：
//   1. --e-home <dir>（CLI，可重复，按命令行顺序）
//   2. ECXX_E_HOME（环境变量，`;` 分隔，多值）
//   3. 注册表 HKCU/HKLM/WOW6432Node\Software\FlySky\E\Install 的 `Path`
//      （值是 lib 目录，IDE 根 = parent(Path)；绝不能得到 lib\lib）
//   4. ecxx.exe 所在目录
//   5. 旧硬编码（D:\e、C:\e）——仅在各派生函数尾部追加
//
// 派生目录按需懒构建并在进程内缓存；--help/--version 不调用本模块。
#pragma once

#include <iosfwd>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::common {

// 一次环境解析的快照（roots 已规范化、小写去重）。
struct EnvironmentHomes {
    // E 根候选（CLI → ECXX_E_HOME → 注册表父目录 → ecxx.exe 目录）。
    std::vector<std::string> roots;
    // 与 roots 一一对应的来源标签：
    //   "cli" / "env" / "registry" / "exe"。
    // 同一目录被多层命中时保留优先级最高（最先）的来源。
    std::vector<std::string> root_sources;
    // 各 root\lib（容错：root 自身含 .fne 时也加入）+ 注册表 Path 本身。
    std::vector<std::string> auto_lib_dirs;
    // 各 root\ecom。
    std::vector<std::string> auto_module_dirs;
    // 各 root\static_lib + D:\e\static_lib、C:\e\static_lib。
    std::vector<std::string> auto_static_lib_dirs;
    // 注册表 Install\Path（已规范化；未找到为空）。
    std::string registry_lib_dir;
    bool registry_found = false;
    // ecxx.exe 所在目录（规范化；获取失败为空）。
    std::string executable_dir;
    // ECXX_E_HOME 非法条目等初始化警告（不含 "ecxx: warning: " 前缀）。
    std::vector<std::string> warnings;
};

// 注入 CLI `--e-home` 值（可重复，按顺序）。每次调用替换旧值并重置缓存，
// 便于同一进程内多次 dispatch（自测）。
void set_cli_e_homes(std::vector<std::string> dirs);

// 首次调用时解析并缓存；之后只读返回。不得在 --help/--version 路径调用。
const EnvironmentHomes& environment_homes();

// E 根候选（已规范化、去重；顺序 CLI → ECXX_E_HOME → 注册表父目录 →
// ecxx.exe 目录）。
const std::vector<std::string>& e_home_roots();

// 返回初始化警告（会先保证初始化）。每条不含前缀。
const std::vector<std::string>& environment_home_warnings();

// dispatch 在命令执行期间注入 err 流；初始化警告（仅首次构建时）写出为
// `ecxx: warning: <text>`。nullptr = 不输出（例如非 CLI 调用）。
void set_library_env_warning_stream(std::ostream* stream);

// 支持库 `.fne/.fnr` 目录：ET_LIB_DIR → project_dir → auto_lib_dirs →
// D:\e\lib、C:\e\lib，最后追加 extra_dirs（例如 target profile 的
// support_lib_search_dirs 兜底）。已按 Windows 规则（小写）稳定去重，
// extra_dirs 不会前插、不会覆盖统一 E 根。
std::vector<std::string> support_library_dirs(
    std::string_view project_dir,
    const std::vector<std::string>& extra_dirs = {});

// 模块 `.ec` 安装层目录（各 root\ecom）。调用方插在 ET_ECOM_DIR 之后、
// 旧硬编码 D:\e\ecom 等之前。
std::vector<std::string> module_install_dirs();

// 静态库安装层目录（各 root\static_lib + D:\e\static_lib、C:\e\static_lib）。
// 调用方追加在 profile/环境变量给出的目录之后。
std::vector<std::string> static_lib_install_dirs();

// 仅词法规范化（GetFullPathNameW，/→\，去尾分隔符；不做 realpath/软链）。
// 失败返回原输入（去尾分隔符）或空。
std::string normalize_directory(std::string_view path);

// 目录存在性（不跟随软链解析；UNICODE）。
bool directory_exists(std::string_view utf8_path);

}  // namespace ecxx::common
