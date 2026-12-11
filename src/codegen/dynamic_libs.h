// ecxx — fne-only 动态支持库：分类后的打包/加载链路（W22a1）
//
// 本模块只负责“构建期打包 + 运行期 loader 桩生成”，不实现命令 thunk
// （W22a2）。链路：
//   1. 构建期把动态 .fne 读入，生成自包含 RT_RCDATA 资源；
//   2. 运行期 C 桩已预编译为 32 位 COFF（scripts/stub/），编译用户工程时
//      只把本工程描述表写入其 .edesc 节，不再调用外部 gcc；
//   3. 链接后把资源写入 exe（BeginUpdateResourceW/UpdateResourceW）；
//   4. 运行期按 外部定位 → 校验 SHA/GUID/版本 → 内嵌解包 → 再校验 →
//      LoadLibraryExW + GetNewInf 的顺序加载。
#pragma once

#include "link/target_profile.h"
#include "common/result.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::codegen {

// 资源内容头（小端、紧凑布局）：
//   magic[8]="ECXXFNE1"; format(u32)=1; orig_size(u32);
//   sha256[32]; file_name_utf8_len(u16); file_name_utf8[...]; payload[...].
inline constexpr std::string_view kDynamicAssetMagic = "ECXXFNE1";
inline constexpr std::uint32_t kDynamicAssetFormat = 1u;
inline constexpr std::string_view kDynamicResourcePrefix = "ecxx_fne_";

// 单个动态支持库的构建期描述。
struct DynamicLibrarySpec {
    std::string short_name;
    std::string guid;          // LIB_INFO GUID（小写十六进制，32 字符）
    std::string file_name;     // 如 "eTools.fne"
    std::string path;          // 构建期 .fne 绝对/规范路径
    std::string sha256;        // 源文件 SHA-256（小写十六进制）
    std::string sha8;          // sha256 前 8 字符
    std::string resource_name; // ecxx_fne_<短名>_<sha8>
    std::uint32_t format_version = 0;
    std::int32_t major = 0;
    std::int32_t minor = 0;
    std::int32_t build = 0;
    std::uint32_t command_count = 0;
    // false = --dynamic：只从外部目录加载，禁止内嵌/解包；
    // true  = --independent：找不到外部文件时从 RT_RCDATA 原子解包。
    bool allow_embedded = false;
    // 批 81（C81-1a）：独立编译资产表中只解包、不由运行期桩加载的条目
    // （krnln：C81-1a 仍静态链接 krnln，只要求 %TEMP% 文件集合与 ECL 一致）。
    bool extract_only = false;
};

// 批 81（C81-1a）：独立编译运行期桩选项。independent=false 时完全沿用
// 既有 --dynamic 桩（预编译字节不变，外部模式产物 sha 不变）。
struct DynamicStubOptions {
    bool independent = false;
    // %TEMP%\ 下的解包目录名（UTF-16；通常 E_N60005 或 --outlibdir）。
    std::wstring outlib_dir;
    // --debug-build：失败走 stderr + 非 0；发布版 MessageBoxA("Error", …)。
    bool debug_build = false;
};

// SHA-256（小写十六进制，64 字符）；输入为空也返回合法摘要。
std::string sha256_hex(std::span<const std::uint8_t> data);

// 以文件内容计算 SHA-256。
common::Result<std::string> sha256_file_hex(std::string_view path);

// 生成内嵌资源载荷（含头部）。
common::Result<std::vector<std::uint8_t>> make_dynamic_asset(
    const DynamicLibrarySpec& spec, std::span<const std::uint8_t> fne_data);

// 生成运行期桩 OBJ（预编译 COFF + 本工程描述表）；成功时 obj_path 存在。
// 不调用任何外部编译器；预编译桩由 scripts/gen_dynamic_stub.ps1 维护。
// W31b：桩的写入目标名与描述节名来自 TargetProfile.runtime_stub；
// object_path 非空时从外部 COFF 读取（默认使用内置预编译桩）。
// 批 81：options.independent 时使用独立编译桩（%TEMP%\<outlibdir> 解包、
// 每次重写、ECL 失败文案）；默认沿用 --dynamic 桩，字节/行为不变。
common::Result<std::string> compile_dynamic_runtime(
    const std::vector<DynamicLibrarySpec>& libraries,
    std::string_view obj_path,
    const link::RuntimeStubProfile& stub = link::RuntimeStubProfile{},
    const DynamicStubOptions& options = DynamicStubOptions{});

// 链接后把每个动态库的 .fne 作为 RT_RCDATA 资源写入 exe（ECXXFNE1 资产头）。
common::Status embed_dynamic_resources(
    std::string_view exe_path,
    const std::vector<DynamicLibrarySpec>& libraries);

// 批 81（C81-2）：独立编译 DLL loader 的原始资产写入（无 ECXXFNE1 头，
// 资源内容就是 .fnr/.fne 文件字节；loader 内嵌的 C 桩直接写出）。
common::Status embed_loader_dll_resources(
    std::string_view exe_path,
    const std::vector<DynamicLibrarySpec>& libraries);

// 检查 exe 内是否存在指定命名的 RT_RCDATA 资源（自测用）。
bool has_dynamic_resource(std::string_view exe_path,
                          std::string_view resource_name);

// 解包资源载荷（校验 magic/format/orig_size/SHA-256/文件名）；自测用。
common::Result<std::vector<std::uint8_t>> parse_dynamic_asset(
    std::span<const std::uint8_t> asset, const DynamicLibrarySpec& spec);

// ---- 通用静态支持库命令符号解析（W22b） ----
//
// 第三方支持库的 `<短名>_static.lib` 由厂商生成，导出符号命名并不统一：
// 常见 `_<短名>_fn<egName>`、`_<短名>_fn_<egName>`，也有包装器形式
// （如 `_ietb_<egName>_ietb`）。这里不针对任何具体库写特判，而是：
//   1. 按 TargetProfile.static_lib_dirs（含 ECXX_STATIC_LIB_DIR 覆盖）定位
//      `<短名>_static.lib`；
//   2. 解析 COFF ar 归档的符号表；
//   3. 按“由元数据 egName 推导的通用命名层级”匹配，唯一命中才返回。
// 找不到或不唯一时返回带库路径/命令名的明确诊断，由调用方决定是否报错。
//
// 进程内按（规范化库路径 + mtime + size）缓存符号表。
struct StaticCommandSymbol {
    std::string symbol;
    std::string library_path;
};

// preferred_function_name 来自动态库 NL_GET_CMD_FUNC_NAMES(14) 的应答；
// 非空时它是官方手册规定的唯一权威名称（COFF 符号 = `_` + 名称），
// 未在静态库中导出即明确报错，不再猜测其它命名。为空时才退回由
// egName 推导的通用命名层级（兼容未实现通知 14 的旧库）。
common::Result<StaticCommandSymbol> resolve_static_command_symbol(
    std::string_view short_name, std::string_view eg_name,
    std::string_view command_label = {},
    std::string_view preferred_function_name = {});

// 读取 COFF ar 归档（.lib）符号表；自测/诊断用。
common::Result<std::vector<std::string>> read_static_library_symbols(
    std::string_view path);

// 在给定符号表中按通用命名变体解析命令符号（供自测直接验证）。
common::Result<std::string> match_static_command_symbol(
    const std::vector<std::string>& symbols, std::string_view short_name,
    std::string_view eg_name);

}  // namespace ecxx::codegen
