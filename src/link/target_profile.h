// ecxx — 目标平台配置（W31b，G6 从 codegen 下移到 link）
//
// 把链接器路径、静态库搜索目录、系统库、运行期桩、支持库搜索路径与
// 架构等目标相关常量从 codegen/link/cli 的硬编码迁移到 TargetProfile。
// 默认构造 = Windows x86 / VC6 / krnln_static.lib 配置（W36b，2026-11-21
// 用户决策）：与 ECL `D:\e\linker\VC6linker\Bin\link.exe` +
// `VC6linker\MFC\Lib\NAFXCW.LIB` 同口径。默认/独立编译走内部 LinkImage，
// 不经过本 profile 的外部链接器。
//
// G6：TargetProfile 是构建/链接配置而非 codegen 领域，头文件下移到
// link/，消除 `link → codegen/target_profile` 反向依赖。codegen 需要
// 目标参数时 include link/target_profile.h（两者为同级 peer 层）。
//
// 环境变量覆盖（沿用旧行为，可在任意 profile 上生效）：
//   ECXX_LINK            链接器路径（覆盖 linker_path）
//   ECXX_STATIC_LIB_DIR  `;` 分隔的静态库目录（前插到 static_lib_dirs）
//   ET_STATIC_LIB        同上（兼容旧文档写法）
// 支持库元数据搜索仍由 libmeta 使用 ET_LIB_DIR；静态库目录由本 profile
// 驱动（见 codegen/static_libs.cpp）。
#pragma once

#include "common/result.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::link {

enum class TargetArch : std::uint8_t { kX86 = 0, kX64 = 1 };

// W36b：外部链接器家族。ECL 静态编译使用 VC6（link 6.00）；VC2010
// 保留为显式 `--target-profile` 的可选回退/对照。
enum class LinkerFamily : std::uint8_t { kVc6 = 0, kVc2010 = 1 };

// 运行期桩描述：默认使用仓库内置的预编译 i386 COFF；object_path 非空时
// 从外部 COFF 读取（仍必须含 section 指定的节，供描述表补丁使用）。
struct RuntimeStubProfile {
    std::string object_name = "dyn_runtime.obj";
    std::string section = ".edesc";
    std::string object_path;  // 空 = 使用内置预编译桩
};

// 旧 VC6 静态库兼容链接参数（仅显式 VC2010 profile 的回退路径使用；
// W36b 起默认 family 为 kVc6，该结构被忽略）。
struct Vc6CompatProfile {
    bool enabled = true;
    std::string linker_path = "D:\\e\\linker\\VC6linker\\Bin\\link.exe";
    std::string lib_dir = "D:\\e\\linker\\VC6linker\\Lib";
    std::string mfc_lib_dir = "D:\\e\\linker\\VC6linker\\MFC\\Lib";
    std::vector<std::string> arguments = {
        "-NODEFAULTLIB:libc.lib", "iphlpapi.lib", "shlwapi.lib",
        "version.lib",            "netapi32.lib", "mpr.lib",
    };
};

struct TargetProfile {
    std::string name = "windows-x86";
    TargetArch arch = TargetArch::kX86;
    // W36b：默认 VC6（ECL 官方静态链接器）。
    LinkerFamily linker_family = LinkerFamily::kVc6;

    // 链接器与 CRT/MFC 库目录（VC6，ECL `默认Link.ini` / `tools/link.ini`）。
    std::string linker_path = "D:\\e\\linker\\VC6linker\\Bin\\link.exe";
    std::string vc_lib_dir = "D:\\e\\linker\\VC6linker\\Lib";
    std::string mfc_lib_dir = "D:\\e\\linker\\VC6linker\\MFC\\Lib";

    // `/MACHINE:` 值。VC6 用 I386（ECL 口径）；显式 VC2010 profile 缺省 X86。
    std::string machine = "I386";

    // `<短名>_static.lib` 搜索目录（顺序即优先级）。
    std::vector<std::string> static_lib_dirs = {"D:\\e\\static_lib"};
    std::string krnln_static_name = "krnln_static.lib";

    // ECL 的 14 个系统库（顺序与 docs/reference/static-link.md §4 一致）。
    std::vector<std::string> system_libs = {
        "kernel32.lib", "user32.lib",   "gdi32.lib",    "winmm.lib",
        "msimg32.lib",  "winspool.lib", "comdlg32.lib", "advapi32.lib",
        "shell32.lib",  "ole32.lib",    "oleaut32.lib", "uuid.lib",
        "odbc32.lib",   "odbccp32.lib",
    };

    // 无条件追加到 link 命令的默认参数。VC6（ECL `tools/link.ini`
    // extra_args）为 `/LARGEADDRESSAWARE`；VC2010 显式 profile 可改为空。
    std::vector<std::string> default_link_arguments = {
        "-LARGEADDRESSAWARE",
    };

    // W36b：静态 DLL 入口/导出策略（ECL `tools/link.dll` 同口径）。
    // force MFC DllMain → `/INCLUDE:__afxForceUSRDLL`（由 nafxcw:dllmodul.obj
    // 提供 `_DllMain@12`，attach `AfxWinInit→CKrnlApp::InitInstance→_EStartup`）。
    bool dll_force_mfc_dllmain = true;
    // 导出统一走 `.def`（GBK 外名=`ecxx_exp_N`），不再发
    // `/EXPORT:名=符号`。
    bool dll_use_def_file = true;
    // VC6 不支持 `/MANIFEST`；保留字段仅为显式 VC2010 profile 的语义占位。
    bool dll_manifest = false;

    RuntimeStubProfile runtime_stub;

    // `.fne/.fnr` 支持库搜索目录（不含工程目录与 ET_LIB_DIR，后者仍是
    // 更高优先级的环境覆盖）。
    std::vector<std::string> support_lib_search_dirs = {"D:\\e\\lib",
                                                        "C:\\e\\lib"};

    Vc6CompatProfile vc6_compat;

    // 链接子系统/入口（PE32 与 ECL 默认一致）。
    std::string subsystem = "CONSOLE";
    std::string entry_point = "WinMainCRTStartup";
};

// 进程内默认 profile（Windows x86，值等价于 W31b 之前的硬编码常量）。
const TargetProfile& default_target_profile();

const char* target_arch_name(TargetArch arch) noexcept;
const char* target_machine_name(TargetArch arch) noexcept;  // "X86"/"X64"
const char* linker_family_name(LinkerFamily family) noexcept;  // "vc6"/"vc2010"
// VC6 族 = "I386"（ECL）；VC2010 族沿用 target_machine_name。
const char* target_machine_name(TargetArch arch, LinkerFamily family) noexcept;

// 解析 JSON profile（字段可省略，省略项取默认值）。未知字段忽略。
common::Result<TargetProfile> parse_target_profile(std::string_view json_text);
common::Result<TargetProfile> load_target_profile(std::string_view path);

// 在 base 上应用环境变量覆盖并返回新 profile。
TargetProfile resolved_target_profile(TargetProfile base);
TargetProfile resolved_target_profile();

// ECXX_LINK 优先；否则 profile.linker_path。
std::string effective_linker_path(const TargetProfile& profile);

}  // namespace ecxx::link
