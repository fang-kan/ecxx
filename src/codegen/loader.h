// ecxx — 最小 PE32 loader：把 LinkImage 嵌入可执行文件（W34）
//
// 目标：与 ECL 默认/独立编译的最小 loader 同构——PE 本体只负责定位并加载
// krnln，把内嵌 LinkImage 的基址交给 krnln 运行时的 GetNewSock 入口：
//
//   GetModuleFileNameA → 同目录 krnln.fnr → LoadLibraryA
//   失败 → 注册表 HKCU\Software\FlySky\E\Install\Path\krnln.fne
//   GetProcAddress("GetNewSock") → fn(1000) → entry(LinkImage 基址)
//
// 依据：docs/reference/loader-plan.md §2.2（ECL 8 KB loader 实测反汇编）、
// docs/reference/epk-generation-plan.md §2（LinkImage 布局与入口约定）。
//
// 布局（默认 ImageBase 0x400000，与 ECL console 样本一致）：
//   .text  RVA 0x1000 raw 0x400  loader 机器码
//   .rdata RVA 0x2000 raw 0x800  IAT + 导入描述符 + hint/name
//   .data  RVA 0x3000 raw 0xA00  LinkImage（固定 RVA 0x3000）+ 字符串
// 无 .reloc / .rsrc：绝对地址按首选基址写死，PE 特性与 ECL 一致
// （0x010F，relocations stripped）。窗口子系统/资源/overlay 后置。
#pragma once

#include "common/result.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ecxx::codegen {

// 批 81：独立编译的内嵌资产（资源名/解包文件名，UTF-8）。
// 顺序 = 解包顺序；第 0 项必须是内核库（krnln.fnr/.fne）。
struct LoaderDllAsset {
    std::string resource_name;
    std::string file_name;
};

struct LoaderExeOptions {
    // 首选映像基址；loader 代码里的绝对地址按它生成。
    std::uint32_t image_base = 0x400000;
    // LinkImage 在 .data 节内的 RVA（ECL 默认 loader 样本为 0x3000；
    // 独立编译 ECL `-d` 为 0x9000，LinkImage VA = 0x409000）。
    std::uint32_t image_rva = 0x3000;
    // 同目录未找到 krnln.fnr 时是否回退到安装注册表（ECL 行为）。
    bool registry_fallback = true;
    // PE 子系统：3 = console，2 = Windows GUI（独立编译按工程类型）。
    std::uint16_t subsystem = 3;

    // ---- 批 81（C81-1b）：--independent exe ----
    // true 时 loader 不再查宿主目录/注册表：启动即用 GetModuleHandleW(NULL)
    // 作为 hSelf 查 RT_RCDATA，解包到 %TEMP%\<outlib_dir>（每次覆盖），
    // LoadLibraryW(<temp>\内核库)，GetNewSock(1000) 后跳 LinkImage。
    // 失败文案为 ECL `-d` 的英文文本（debug 走 stderr，不弹模态）。
    bool independent = false;
    std::string outlib_dir;       // UTF-8，如 E_N60005 / --outlibdir
    std::string kernel_file_name; // 缺省取 assets[0].file_name
    bool debug_build = false;
    // `--debug-build` 且工程声明 spec：loader 在进入 krnln 前调一次
    // spec 的 GetNewInf，初始化 `调试输出` 依赖的函数表。发布版不发射。
    bool init_spec = false;
    // 调试版是否合并 DBWIN 转发桩。默认 exe 保留（转发第三方库 ODS）；
    // 独立 exe 关闭：krnln 197 已改同步 stdout，且 loader .text 只有 4KB。
    bool dbwin_forward = true;
    std::vector<LoaderDllAsset> assets;  // 顺序 = 解包顺序，第 0 项为内核
};

struct LoaderExeInfo {
    std::uint32_t image_base = 0;
    std::uint32_t entry_rva = 0;
    std::uint32_t image_rva = 0;
    std::uint32_t image_size = 0;    // 由 LinkImage 记录链求得
    std::size_t image_offset = 0;    // LinkImage 在文件内的偏移
    std::uint32_t subsystem = 0;
    std::uint16_t machine = 0;
    std::vector<std::string> import_dlls;
    std::vector<std::string> import_functions;
};

struct LoaderExe {
    std::vector<std::uint8_t> bytes;
    LoaderExeInfo info;
};

// 由 LinkImage 字节生成完整 PE32 loader exe。
common::Result<LoaderExe> emit_loader_exe(
    std::span<const std::uint8_t> link_image,
    const LoaderExeOptions& options = {});

// ---- 批 80（C80-1）：ECL 默认动态 DLL 的 loader 外壳 ----
//
// PE32 DLL（DLL 位、Subsystem 2、ImageBase 0x10000000、DllCharacteristics
// 0、入口为本 DLL 的 DllMain）：
//   * DllMain attach 直接返回 TRUE（惰性，不加载任何东西）；detach 按 ECL
//     顺序调 cleanup / notify / FreeLibrary(krnln)。
//   * 每个导出 shim：`mov eax,<code_offset>; jmp trampoline`；trampoline
//     首次调用执行 loader（GetModuleFileNameA → krnln.fnr → 注册表
//     krnln.fne；GetNewSock(1002/1003)；entry(LinkImageBase)）。
//   * 导出目录：GBK 名、序号按 name_gbk 升序、Name 为空（ECL 默认）。
//   * 生成有效 .reloc（HIGHLOW）保证在 0x10000000 可加载。
struct LoaderDllExport {
    std::string name_gbk;           // PE 导出名（GBK 字节）
    std::uint32_t code_offset = 0;  // LinkImage 映像内 thunk 偏移
};

struct LoaderDllOptions {
    std::uint32_t image_base = 0x10000000;
    // LinkImage 节的首选 RVA。
    std::uint32_t image_rva = 0x4000;
    bool registry_fallback = true;
    // 导出项（顺序即序号 1..N；CLI 已按 GBK 名升序）。
    std::vector<LoaderDllExport> exports;

    // ---- 批 81（C81-2）：--independent ----
    // true 时 loader 不查宿主目录/注册表：DllMain attach 保存自身
    // HMODULE，首次导出调用用该句柄查 RT_RCDATA，解包到
    // %TEMP%\<outlib_dir>（每次覆盖），再 LoadLibraryW(<temp>\内核库)；
    // 失败文案为 ECL `-d` 的英文文本（debug 走 stderr，不弹模态）。
    bool independent = false;
    std::string outlib_dir;       // UTF-8，如 E_N60005 / --outlibdir
    std::string kernel_file_name; // 缺省取 assets[0].file_name
    bool debug_build = false;
    std::vector<LoaderDllAsset> assets;
};

// 导入函数 → IAT 槽 VA（批 99-B，自测断言 `call dword ptr [IAT]` 用）。
struct LoaderDllImportSlot {
    std::string name;
    std::uint32_t va = 0;
};

struct LoaderDllInfo {
    std::uint32_t image_base = 0;
    std::uint32_t entry_rva = 0;     // DllMain
    std::uint32_t image_rva = 0;
    std::uint32_t image_size = 0;
    std::uint32_t text_rva = 0;
    std::uint32_t reloc_rva = 0;
    std::uint32_t reloc_size = 0;
    std::uint32_t export_rva = 0;
    std::uint16_t machine = 0;
    std::uint16_t subsystem = 0;
    std::vector<std::string> import_dlls;
    std::vector<std::string> import_functions;
    // loader 机器码在 .text 内的字节数（其后是独立模式合并的 C 解包桩）。
    std::uint32_t loader_code_size = 0;
    std::vector<LoaderDllImportSlot> import_slots;
};

struct LoaderDll {
    std::vector<std::uint8_t> bytes;
    LoaderDllInfo info;
};

common::Result<LoaderDll> emit_loader_dll(
    std::span<const std::uint8_t> link_image,
    const LoaderDllOptions& options = {});

// 解析 loader PE 的入口/映像位置/导入表（自测与 --dump 使用）。
common::Result<LoaderExeInfo> inspect_loader_exe(
    std::span<const std::uint8_t> bytes);

// 多行字段摘要。
std::string format_loader_exe_dump(const LoaderExeInfo& info);

}  // namespace ecxx::codegen
