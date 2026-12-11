// ecxx — ECL 空工程模板（T1–T10）→ COFF32
//
// 目标：不接 AST，先用地道的最小模板生成可静态链接 krnln_static.lib 的 OBJ。
// 固定字节来源：
//   tmp/r5/run-20261107-194057-j4/01_empty_a/build/01_empty_a.obj
//   docs/reference/obj-templates.md / obj-template-diff.md
// 槽位一律通过 CoffWriter 符号 + 重定位发出，不手写最终地址。
#pragma once

#include "codegen/static_libs.h"
#include "common/result.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ecxx::codegen {

struct MinimalTemplateInfo {
    // 用户方法机器码字节数（不含 2B C3 填充）。
    std::size_t ecode_user_size = 0;
    // ecode 节内区域：用户方法 + 2B C3，也是 _EStartup 的节内偏移 E。
    std::size_t ecode_region_size = 0;
    std::size_t startup_offset = 0;
    // true = 使用从 ECL OBJ 提取的空 _启动子程序 机器码。
    bool ecode_from_ecl = false;
};

struct MinimalObject {
    std::vector<std::uint8_t> object;
    MinimalTemplateInfo info;
};

// W17：附加零初始化数据节（.data）及其符号。
struct MinimalDataSymbol {
    std::string name;
    std::uint32_t offset = 0;
};

// CLASS-MODEL 2b-1：数据节内的 DIR32 重定位（vtable 槽 → `ecode` 方法
// thunk 偏移）。“加数”已写在 data 里；符号在模板写节完成后解析（`ecode`
// 节符号在数据节之后才注册，因此不能立即 add_relocation）。
struct MinimalDataRelocation {
    std::uint32_t offset = 0;   // 节内偏移
    std::string symbol;         // "ecode" 或本 OBJ 数据符号
    std::uint16_t type = 0x0006;  // IMAGE_REL_I386_DIR32
};

struct MinimalDataSection {
    std::string name = ".data";
    std::uint32_t characteristics = 0;
    std::vector<std::uint8_t> data;
    std::vector<MinimalDataSymbol> symbols;
    std::vector<MinimalDataRelocation> relocations;
};

// W22：工程 DLL 命令表项。dll_name 为空表示默认库搜索；func_name 原样
// 保留 '@'（cdecl 标记），发射 eapp 表时去掉。
struct DllCallEntry {
    std::uint32_t tag = 0;
    std::string dll_name;   // UTF-8
    std::string func_name;  // UTF-8
};

// typeinfos 控件类型条目的重定位（index = typeinfos 条目下标）。
struct MinimalTypeInfoEntry {
    std::uint32_t index = 0;
    std::string interface_symbol;
    // C28-2：+0x28（属性表→typeinfos_extra）与 +0x2c（GetInterface）
    // 是否发 DIR32 重定位。窗口/控件条目沿用旧行为（默认 true）；
    // 数据型条目只有 property_count>0 / has_interface 时才置位。
    bool relocate_property = true;
    bool relocate_interface = true;
};

// ecode 节内的重定位（offset 为用户方法码内偏移）。
struct MinimalCodeRelocation {
    std::uint32_t offset = 0;
    // 借用：符号名由调用方持有，必须在 emit_minimal_object 调用期间有效。
    // 用 string_view 避免全量发射时数百万条重定位各持一份字符串。
    std::string_view symbol;
    std::uint16_t type = 0x0006;  // IMAGE_REL_I386_DIR32
    // 符号名在调用方驻留表中的稠密下标；模板侧用它缓存
    // （名字 → COFF 符号下标），把逐条重定位的字符串哈希降为首次一次。
    // kCoffInvalidIndex 表示未提供（小样本/其它调用方），退回按名查找。
    std::uint32_t symbol_id = 0xFFFFFFFFu;
};

// 批 74：DLL 工程的 PE 导出符号。thunk 已写在 ecode 用户代码区内，
// 这里只登记 OBJ 符号名与节内偏移，供 link.exe `/EXPORT:名=符号` 使用。
struct MinimalExportSymbol {
    std::string symbol;
    std::uint32_t offset = 0;
};

struct MinimalTemplateOptions {
    // 非空时覆盖默认空方法机器码。空向量 + use_ecl_empty_code=false
    // 表示使用单字节 C3（ret）兜底。
    std::vector<std::uint8_t> user_code;
    // C18-7：直接引入模块的 `_启动子程序` 在 ecode 节内的偏移（0x0C
    // 顺序）。_EStartup 在调用消费者启动方法之前逐个 `call`（REL32，
    // 同节内直接计算）；为空时启动桩字节与旧产物完全一致。
    std::vector<std::uint32_t> module_startup_offsets;
    // B98-R6：COFF eager 全局初始化/清理片段（`--static` exe）。片段字节
    // 插在 ecode 的 `C3 C3` 之后、启动桩之前（ecode 节内偏移）；有 init
    // 片段时 `_EStartup` 以 `call <init>` 取代无片段时的 `call E-2`，
    // 启动桩长度不变（thunk/模块 call 偏移不移动）。空 = 既有字节不变。
    std::vector<std::uint8_t> init_fragment;
    std::vector<std::uint8_t> cleanup_fragment;
    // 清理 trampoline（通常 10B：`call cleanup; jmp slot_cleanup`），
    // 仅在全局 cleanup 与返回槽释放链同时存在时使用。
    std::vector<std::uint8_t> ecode_tail;
    bool use_ecl_empty_code = true;
    // W17：全局/程序集成员变量数据与代码重定位。
    std::vector<MinimalDataSection> extra_data_sections;
    std::vector<MinimalCodeRelocation> extra_code_relocations;
    // extra_code_relocations[].symbol_id 的取值区间上界（0 = 未使用）。
    std::size_t relocation_symbol_count = 0;

    // W23a：窗口工程运行期表。
    // eform 非空时写入该 blob（否则保持 console 的 4B 零）。
    std::vector<std::uint8_t> eform;
    // ___eapp_info+0x08 的程序段头字（console 为 0）。
    std::uint32_t head0 = 0;
    // 非空时覆盖 typeinfos（必须 Σ 各库类型数×56B）与 typeinfos_extra。
    std::vector<std::uint8_t> typeinfos;
    std::vector<std::uint8_t> typeinfos_extra;
    // true：typeinfos 第 0 条按 krnln 窗口类型生成 4 个重定位
    // （name/egName/属性表/GetInterface）。
    bool window_typeinfo = false;
    // 控件类型条目：每个条目生成 name/egName/属性表 + GetInterface 重定位。
    std::vector<MinimalTypeInfoEntry> control_typeinfos;
    // 静态 libinfo 的“已用命令”表：按 ecode 首次调用顺序去重；
    // libraries 为空时作为 krnln 的 cmdfuncs；否则并入 krnln 描述。
    std::vector<std::string> command_symbols;
    // W24a1：工程支持库静态描述（顺序 = AST program.libraries）。
    // 为空时退化为单个 krnln（保持 W16a 空工程模板逐字节一致）。
    std::vector<StaticLibraryInfo> libraries;
    // W22a1：存在动态支持库时，在 _EStartup 中先调用 ecxx_dyn_startup。
    bool dynamic_loader_entry = false;
    // W37-P1：调试版在动态桩之后插入 `call _ecxx_debug_startup`
    // （错误管理器 + UEF + 调试输出运行期初始化）。
    bool debug_loader_entry = false;
    // R15-11：启动路径已用模态 LoadWin 泵完消息（窗口关闭后才返回），
    // _EStartup 不再进入 MMessageLoop。用 5B NOP 占位保持启动桩 49B
    // 布局与 thunk 偏移不变；console 工程恒为 false（字节不变）。
    bool skip_message_loop = false;
    // 批 74：DLL 工程（程序类型 2）。true = ___eapp_info+4 写 1。
    bool dll = false;
    // W36b：是否在 ecode 末尾生成自定义 `_DllMain@12`（attach 调
    // `_EStartup`，detach 调逐槽清理回调）。
    //   * 默认 VC6 静态 DLL = false：`/INCLUDE:__afxForceUSRDLL` 选中
    //     nafxcw:dllmodul.obj，`_DllMain@12` 由 MFC 提供（attach
    //     `AfxWinInit→CKrnlApp::InitInstance→_EStartup`，detach MFC 链）；
    //     本 OBJ 再定义会 LNK2005。
    //   * legacy VC2010 profile = true：保留 B98-2 行为（libcmt 默认
    //     强符号 `_DllMain@12`，MFC 无法拉入）。
    // 非 DLL 工程忽略。
    bool emit_custom_dllmain = true;
    // DLL 导出 thunk 符号（ecode 内偏移）。
    std::vector<MinimalExportSymbol> dll_exports;
    // W22：工程 DLL 命令表（按首次调用顺序去重）。非空时在
    // ___eapp_info 之后追加 +0x28/+0x2c/+0x30 描述与 dllfiles/dllcmds
    // 指针数组、GBK 字符串区；空时保持 52B 模板逐字节不变。
    std::vector<DllCallEntry> dll_calls;
    // C96-1：`_EStartup` 注册给 MOtherHelp(3) 的 ecode 内清理回调偏移
    // （返回槽 MFree 链）。0xFFFFFFFF = 保持 E-1 空 `C3` 桩（无返回槽时
    // 产物逐字节不变）。ECL 静态 OBJ 同样注册 ecode 清理桩。
    std::uint32_t cleanup_callback_offset = 0xFFFFFFFFu;
};

// ECL 01_empty_a.obj 中空 _启动子程序 的 17B 用户方法机器码：
//   push ebp; mov ebp,esp; mov eax,0; jmp $+5; mov esp,ebp; pop ebp; ret
// 其后跟 2 个 C3（E-2 的 ret 桩与 NotifyFreeFunc 回调桩）。
std::span<const std::uint8_t> ecl_empty_ecode();

// 按 T1–T10 生成最小空工程 OBJ。空工程不输出 econst 节。
common::Result<MinimalObject> emit_minimal_object(
    const MinimalTemplateOptions& options = {});
// 右值入口：移动 user_code，避免全量发射时复制数百 MB 方法码。
common::Result<MinimalObject> emit_minimal_object(
    MinimalTemplateOptions&& options);

}  // namespace ecxx::codegen
