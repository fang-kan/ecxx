// ecxx — VC2010 link.exe 调用（COFF32 + krnln_static.lib → PE32）
//
// 命令行为 docs/reference/static-link.md §4 实测形态：
//   -nologo -MACHINE:X86 -SUBSYSTEM:CONSOLE -ENTRY:WinMainCRTStartup
//   3 个 -LIBPATH + -OUT + obj + krnln_static.lib + 14 个系统库
// 不传 /MT、msvcrt.lib、/NODEFAULTLIB、显式 nafxcw/libcmt。
#pragma once

#include "link/target_profile.h"
#include "common/result.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::link {

// W31b：链接目标参数默认值来自 TargetProfile（Windows x86 / VC2010）。
// 这里保留链接器参数结构，但不再硬编码路径；CLI 用
// make_link_paths(profile) 按实际 profile 填充。
struct LinkPaths {
    // 为空时由 link_object/default_linker_path 解析（ECXX_LINK 优先）。
    std::string linker;
    // W36b：外部链接器家族与默认参数（VC6 = -LARGEADDRESSAWARE）。
    LinkerFamily linker_family = default_target_profile().linker_family;
    std::vector<std::string> default_arguments =
        default_target_profile().default_link_arguments;
    std::string vc_lib_dir = default_target_profile().vc_lib_dir;
    std::string mfc_lib_dir = default_target_profile().mfc_lib_dir;
    // `<短名>_static.lib` 与 krnln_static.lib 的搜索目录（顺序即优先级）。
    std::vector<std::string> static_lib_dirs =
        default_target_profile().static_lib_dirs;
    std::string krnln_static_name =
        default_target_profile().krnln_static_name;
    // 为空时用 <static_lib_dirs[0]>\<krnln_static_name>。
    std::string krnln_lib;
    // G2c：VC6 CRT 兼容重试使用的库目录与追加参数。
    std::string vc6_lib_dir =
        default_target_profile().vc6_compat.lib_dir;
    std::string vc6_mfc_lib_dir =
        default_target_profile().vc6_compat.mfc_lib_dir;
    std::vector<std::string> vc6_compat_arguments =
        default_target_profile().vc6_compat.arguments;
    // 目标三元组（-MACHINE/-SUBSYSTEM/-ENTRY）。VC6 默认 I386。
    std::string machine = default_target_profile().machine;
    std::string subsystem =
        default_target_profile().subsystem;
    std::string entry_point =
        default_target_profile().entry_point;
    // ECL 的 14 个系统库，顺序与 static-link.md §4 一致。
    std::vector<std::string> system_libraries =
        default_target_profile().system_libs;
};

// 由 TargetProfile 生成链接参数（含 ECXX_LINK/ECXX_STATIC_LIB_DIR 覆盖）。
LinkPaths make_link_paths(const TargetProfile& profile);

// 批 74：DLL 工程（程序类型 2）的 PE 导出项。`name` 是 UTF-8 导出名
// （link.exe 写入 PE 时是 UTF-8，链接后由 rewrite_pe_export_names_to_gbk
// 原地改为 GBK）；`symbol` 是本工程 OBJ 内的 thunk 符号。
struct LinkExport {
    std::string name;
    std::string symbol;
};

struct LinkRequest {
    std::string object_path;   // 建议绝对路径
    std::string output_path;   // 建议绝对路径
    std::string log_path;      // 为空则创建临时日志
    LinkPaths paths;
    // 批 74：true = PE32 DLL（-DLL/-SUBSYSTEM:WINDOWS，不传 -ENTRY）。
    bool dll = false;
    // 导出名 → OBJ 符号（顺序即 link.exe 分配序号的顺序）。
    std::vector<LinkExport> exports;
    // W36b：静态 DLL + VC6 → `/INCLUDE:__afxForceUSRDLL`，由 MFC
    // nafxcw:dllmodul.obj 提供 `_DllMain@12`。
    bool force_mfc_dllmain = false;
    // 非空 → 用 `-DEF:<path>` 导出（GBK 外名=`ecxx_exp_N` 内部符号），
    // 忽略 exports 的 `-EXPORT`，避免同一导出重复。
    std::string def_path;
    // W24a1：工程支持库 `<短名>_static.lib`（不含核心 krnln）。
    std::vector<std::string> extra_libraries;
    // W22a1：额外的 COFF OBJ（动态支持库运行期桩）。
    std::vector<std::string> extra_objects;
    // 追加的链接器参数/系统库（用于多支持库工程的兼容回退）。
    std::vector<std::string> extra_arguments;
    // 裸 VC `.res` 输入（静态编译的库资源）。link.exe 原生支持；
    // 同一 `(TYPE,NAME,LANG)` 只能出现一次，调用方负责去重。
    std::vector<std::string> resource_files;
    // G2c：首次 VC2010 链接因旧静态库失败时，是否允许用 VC6 CRT 库
    // 在同一 VC2010 link.exe 上重试（不切换链接器）。仅当
    // extra_libraries 非空时生效。
    bool allow_vc6_compat = true;
};

struct LinkResult {
    bool started = false;
    int exit_code = -1;
    std::size_t unresolved_symbols = 0;
    // LNK2019/LNK2001 行里的未解析符号名（去重；C++ 取括号内装饰名，
    // C 符号取“无法解析的外部符号”后的裸名）。用于静态别名 thunk。
    std::vector<std::string> unresolved_names;
    double elapsed_ms = 0.0;
    std::string command_line;  // UTF-8，用于诊断
    std::string output;        // link stdout+stderr（已尽力转 UTF-8）
    // G2c：true = 首次失败后以 VC6 CRT 库重试并成功（链接器仍是 VC2010）。
    bool vc6_compat = false;
    bool vc6_compat_attempted = false;
    // W9：link.exe 调用超时（默认 300s，ECXX_LINK_TIMEOUT_SEC 覆盖）：
    // true = 已终止整棵进程树，exit_code 固定 124（与
    // scripts/run-exe-timeout.ps1 语义一致），output 以明确诊断开头。
    bool timed_out = false;
};

// 解析 ECXX_LINK_TIMEOUT_SEC（整秒）：空/非法/0 → 默认 300000ms；
// 过大的值截断到 DWORD 可表示范围（不减 INFINITE 语义）。
std::uint32_t parse_link_timeout_ms(std::string_view env_value);

// 当前超时（读取 ECXX_LINK_TIMEOUT_SEC）。
std::uint32_t link_timeout_ms();

// ECXX_LINK 环境变量优先；否则返回默认 TargetProfile 的 linker_path。
std::string default_linker_path();

// 生成完整命令行（UTF-8；路径加引号）。
std::vector<std::string> build_link_arguments(const LinkRequest& request);
std::string build_link_command_line(const LinkRequest& request);

// 统计 LNK2019/LNK2001 行数（未解析外部符号）。
std::size_t count_unresolved_symbols(std::string_view linker_output);

// 提取 LNK2019/LNK2001 行的未解析符号名（去重、保持出现顺序）。
std::vector<std::string> unresolved_symbol_names(std::string_view linker_output);

// 未解析符号是否来自 VC6 C++ 静态 CRT（libcpmt：std::_Xran/_Xlen/
// _Addstd/ios_base::Init 等 C++ 装饰名）。
bool needs_vc6_cpp_runtime(const std::vector<std::string>& unresolved);

// R15-7：预判输入静态库（COFF ar 归档）是否引用 VC6 专属 C++ 运行库符号
// （std::_Xlen/_Xran/ios_base::_Addstd/Init，仅 VC6 libcpmt 提供）。存在
// 未定义引用且没有任何输入库定义它时返回 true：此时 VC2010 库序的首次
// 链接必然失败，可直接以 VC6 库序（同一 link.exe，VC6 库目录优先）链接。
// 不存在的路径（例如由 -LIBPATH 解析的 Bare 依赖库名）跳过。
bool libraries_reference_vc6_cpp_runtime(
    const std::vector<std::string>& library_paths);

// W36b：VC6 工具链部署校验。检查有效链接器（ECXX_LINK 优先）及其同目录
// MSPDB60.DLL / CVTRES.EXE，以及 vc_lib_dir\libcmt.lib、
// mfc_lib_dir\NAFXCW.LIB。family != kVc6 时直接通过。失败信息带完整路径与
// “VC6 工具链不完整”类别（CLI 应 rc=3，不回退/不静默）。
common::Status validate_linker_toolchain(const TargetProfile& profile);

// 用 CreateProcessW 同步执行 link.exe。
LinkResult link_object(const LinkRequest& request);

// 链接后处理：把 PE32 的 COFF TimeDateStamp 固定为 0，保证同一输入多次
// 链接的 sha256 完全一致（VC2010 link.exe 默认写入当前时间）。仅修改
// 4B 时间戳；CheckSum 非 0 时按 PE 规范重算，节内容/导入表/行为不变。
// MZ/PE 签名、e_lfanew、PE32 可选头任一不合法时不做任何修改并返回 false，
// 错误原因写入 error（可为 nullptr）。
bool make_pe_timestamp_deterministic(const std::string& path,
                                     std::string* error = nullptr);

// 批 74：把 PE32 导出目录里的 UTF-8 名称原地改写为 GBK（ECL 产物口径）。
// VC2010 link.exe 对非 ASCII `/EXPORT:名=符号` 写 UTF-8，ECL 写 GBK。
// 处理 AddressOfNames 指向的每个导出名与导出目录自身的 Name；GBK 不会比
// UTF-8 长，写回后剩余字节补 NUL。纯 ASCII 名称保持不变；非法 UTF-8 的
// 名称（可能已是 ANSI）跳过。PE/导出目录越界或畸形时返回 false。
bool rewrite_pe_export_names_to_gbk(const std::string& path,
                                    std::string* error = nullptr);

}  // namespace ecxx::link
