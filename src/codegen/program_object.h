// ecxx — 真实 AST → W16a T1–T10 模板 OBJ（W16）
//
// 模板本身（.drectve/___eapp_info/libinfos/typeinfos/ehelpfn/loader 桩/
// _EStartup/eform）来自 W16a；本任务把 ecode 槽位替换为 W15 发射器
// 生成的真实方法机器码，并按 E = ecode_size + 2 调整 _EStartup 与 thunk。
// W20d：从启动方法按调用图收集可达方法，启动方法恒在 ecode 偏移 0，
// 其余按 TAG 稳定排序；同节内用户方法调用以 REL32 直接回填。
#pragma once

#include "ast/ast.h"
#include "codegen/method_codegen.h"
#include "common/result.h"
#include "window/backend.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace ecxx::codegen {

struct LinkPlan;  // W34：定义见 codegen/link_plan.h

using window::EmitContext;
using window::WindowBackend;
using window::WindowEventPatch;
using window::WindowImage;
using window::WindowStartupHooks;
using window::WindowTypeInfoRelocation;

// 批 75/78：DLL 导出形参/返回的 ABI 类别。
//   * kInt32/kInt64/kFloat/kDouble/kText：批 75 的整数族/长整数/小数/
//     双精度/文本；
//   * kDate：日期时间型，内部 8B Double（ST0），外部形参 8B、返回
//     EDX:EAX 原始 double 位（ECL 实测，docs/reference/dll-export-types.md §4）；
//   * kRef：`参考` 非文本基本类型，外部与内部都是 4B 槽地址（8B 类型
//     同样只占 1 dword）；`参考 通用型` 同属此类：4B 指针指向调用方
//     12B MDATA `{lo,hi,dt}`（ECL 实测，批 84）；
//   * kSubPtr：子程序指针，4B 值（与 kInt32 同 ABI，单列以便诊断）；
//   * kBinary：字节集返回，EAX = block+8、长度 [EAX-4]，块由 DLL 全局持有；
//   * kStatement：语句型（条件语句型），值参/返回各 2 dword（8B）；
//     返回 EDX:EAX 原样、thunk 不做转换；`参考 语句型` 仍走 kRef
//     （4B 槽地址指向调用方 8B 值）。C90-1b 起放行，ECL 实测见
//     docs/reference/b83-statement-type.md §4。
// 值参通用型仍不在本枚举内：CLI 预检直接 rc=3（ECL 导出 ABI 缺陷）。
enum class DllExportKind : std::uint8_t {
    kInt32 = 0,
    kInt64,
    kFloat,
    kDouble,
    kText,
    kDate,
    kRef,
    kSubPtr,
    kBinary,
    kStatement,
    kVoid,
};

// 批 74/75：DLL 工程导出方法（调用方已按 GBK 名字升序排好，顺序即导出序号）。
// `arg_dwords` 是 stdcall 实参占用的 dword 数（长整数/双精度/日期/语句型
// 8B 计 2；参考/子程序指针 1）；`arg_kinds` 与声明形参一一对应（文本形参
// 需要 thunk 物化 4B 槽地址）。
struct DllExportSpec {
    std::uint32_t tag = 0;
    std::uint32_t arg_dwords = 0;
    std::string name;  // UTF-8 导出名
    DllExportKind return_kind = DllExportKind::kInt32;
    std::vector<DllExportKind> arg_kinds;
};

struct ProgramObjectOptions {
    // 指定启动方法 tag；0 = 自动选择（_启动子程序 → 启动子程序 → 第一个）。
    std::uint32_t startup_tag = 0;
    MethodLayout layout;
    // 首版：CLI 打开，跳过方法体内的库调用语句（W18 实现真实调用）。
    // 默认 false，保持 generate_method 的严格语义。
    bool skip_call_statements = false;

    // W23a：窗口工程。windows 供方法码解析窗口对象引用。
    // window_image 非空时，若启动方法没有直接调用“载入窗口”命令，
    // 在 ecode 偏移 0 前置“载入窗口 + 原启动方法”包装。
    // 具体后端只经 WindowBackend 接口调用（当前固定为 krnln）；
    // 无窗口工程 window_image/window_backend 均为 nullptr，不进入窗口路径。
    std::vector<WindowVariableRef> windows;
    const WindowImage* window_image = nullptr;
    const WindowBackend* window_backend = nullptr;
    // W24a1：工程支持库静态描述（libinfos/typeinfos 尺寸/cmdfuncs）。
    // W22a1：动态库不在此列表；dynamic_loader_entry=true 时 _EStartup
    // 先调用 ecxx_dyn_startup。
    std::vector<StaticLibraryInfo> libraries;
    bool dynamic_loader_entry = false;
    // W22a2：动态库命令目标（lib_id 与运行期描述表一致）。
    std::vector<DynamicCallLibrary> dynamic_libraries;
    std::uint32_t head0 = 0;
    // W34：内部链接器可达性裁剪结果。非空时只发射 keep 方法，数据区只放
    // keep_data_vars；nullptr 时沿用 W20d 的方法可达性（prune_methods=true）
    // 或全量发射（prune_methods=false，对应 --no-prune）。
    const LinkPlan* link_plan = nullptr;
    bool prune_methods = true;
    // C18-7：直接引入模块的初始化方法 TAG（按 0x0C 顺序）。COFF/exe 启动
    // 桩在调用消费者启动方法之前，按该顺序插入 `call 方法`（ECL 实测；
    // 不递归依赖模块）。TAG 未发射（被裁剪/无实现）时跳过并记录诊断。
    std::vector<std::uint32_t> module_startup_tags;
    // W35：为 LinkImage 发射器额外导出 code/const/var/重定位视图。
    // 默认关闭：exe 编译路径不保留这些副本，行为/内存与原来一致。
    bool export_link_image_data = false;
    // EPK/易模块（LinkImage module）模式：启动方法只保留用户方法体
    // （不注入全局容器构造/进程级析构），全局构造改由独立 init 片段完成，
    // 启动桩在 MOtherHelp(3) 前调用该片段。COFF/exe 路径恒为 false。
    bool link_image_module = false;
    // B98-R6：exe 全局/程序集 eager 初始化（LinkImage 默认/独立与 COFF
    // `--static` 都适用）。ECL 启动桩在模块 `_启动子程序` 之前调用生成的
    // 全局初始化片段（真实工程 60 个 init call；c_order3 实测 `I/M/S7`）。
    // 与 link_image_module 一样生成 init/cleanup 片段，但启动方法本身仍
    // 保留内联初始化（槽 `!=0` 时跳过），作为惰性兜底。DLL 保持原行为。
    bool eager_global_init = false;
    // B104/T5：默认动态 / `--independent` DLL（LinkImage + loader DLL）。
    // ECL 在 detach（FreeLibrary）时执行 cleanup 桩，而不是在首次导出
    // 调用返回时析构全局。此模式下启动方法不内联全局析构；ProgramObject
    // 只生成 global cleanup 片段（不生成 eager init 片段，init 仍由启动
    // 方法内联惰性完成），LinkImage 启动桩把片段偏移作为返回值交给
    // loader 保存为 detach 清理回调。`--static` DLL 走 COFF，恒为 false。
    bool link_image_dll = false;
    // G2：`--epk-dispatch`。模块侧 TAG → EPK 派发目标；nullptr = 关闭，
    // 产物与方法码保持 ECL CLI 默认（不派发）。
    const std::unordered_map<std::uint32_t, ExternalEpkDispatch>*
        epk_dispatch = nullptr;
    // C39-3：仅链接 EPK 运行期桩/挂接 658/659（不启用方法派发）。用于
    // 显式 `--epk-dispatch` 但工程没有可达外部方法调用的载入名探针。
    bool epk_runtime_enabled = false;
    // G3：LinkImage/EPK 库描述表顺序（0 基下标，krnln=0）。用于非 krnln
    // 库命令的 MCallLibCmd `eax`；exe/COFF 路径不使用。
    const std::vector<std::string>* link_image_libraries = nullptr;
    // EPK/易模块导出方法 TAG 集合；非空时这些方法在 LinkImage 模式下
    // 使用 ECL 外部文本形参 ABI。nullptr = 既有行为。
    const std::unordered_set<std::uint32_t>* link_image_export_tags = nullptr;
    // W37-P0：调试版语义（传递给 MethodCodegenOptions）。
    bool debug_build = false;
    // 调试映射：收集语句范围供 `exe --debug-build` 写 `.ecxxmap.json`。
    // 默认 false；发布编译不收集、产物字节不变。
    bool debug_map = false;
    // 仅文本工程：发射 `_ecxx_dbg_location` 语句位置写入（直接打印）。
    bool debug_locations = false;
    // C10-3 / 批 101c：`--strict-all-return`（传递给 MethodCodegenOptions）。
    // 默认 false = 复刻 ECL 1.2.5.7 具体类型作通用型返回的行为；true =
    // 写正确 ABI（EDX/ECX）。
    bool strict_all_return = false;
    // 窗口工程的启动/事件/普通方法 codegen 失败默认硬错误（ECL 编译失败
    // 不产出空桩）。唯一例外是“外部数据陈旧”（旧 TAG/缺失常量/过期成员，
    // 消费者侧无源码可恢复）：保留 warning + 空实现、不阻断编译，见
    // program_object.cpp 的 is_stale_external_data。LinkImage/EPK/loader/
    // linux 通路（export_link_image_data）同样只有模块预编译体，语义一致，
    // 一并降级；普通 exe/COFF（window_launch=false 且 export 为 false）仍
    // 硬错误。没有默认宽松路径，也没有升级/降级开关。
    // 0x0C 模块导入方法 TAG 集合（消费者声明桩/克隆/别名）。ECL 对未被
    // 可达代码引用的导入类方法不做急切校验；普通裁剪编译遇到其
    // ECL_10051 时保持 3B 空桩但不计降级。nullptr = 不启用该判定。
    // 见 docs/reference/reachability-parity-plan.md §3。
    const std::unordered_set<std::uint32_t>* imported_method_tags = nullptr;
    // C9-3：消费者静态链接的支持库短名集合（EPK 返回跨库实例安全闸）。
    // nullptr = 不启用该检查。
    const std::unordered_set<std::string>* static_library_short_names = nullptr;
    // 批 74：DLL 工程（程序类型 2）。true = 模板写 ___eapp_info+4=1；
    // SkipMessageLoop 也按 DLL 打开。
    bool dll_output = false;
    // W36b：静态 DLL 是否在 OBJ 内生成自定义 `_DllMain@12`。默认 VC6
    // 静态 DLL 为 false（MFC dllmodul.obj 提供入口）；legacy VC2010 为 true。
    bool emit_custom_dllmain = true;
    // 导出方法（按 GBK 名字升序）；每个方法在 ecode 末尾生成 stdcall
    // 适配 thunk。空 = 不导出。
    std::vector<DllExportSpec> dll_exports;
};

// W20d：ecode 内的方法偏移表项（按发射顺序，启动方法恒在偏移 0）。
struct ProgramMethodInfo {
    std::uint32_t tag = 0;
    std::uint32_t index = 0;   // Program.methods 下标
    std::uint32_t offset = 0;  // ecode 节内偏移
    std::uint32_t size = 0;    // 机器码字节数
    // 借用 Program.arena.strings（调用期间 Program 必须存活；与原 std::string
    // 字段相比省掉 7476 次逐方法名字分配）。
    std::string_view name;     // UTF-8
    bool startup = false;
    // 批 80：方法体末尾 `置入代码` 自带 `ret N`（raw-ret）时被调方已弹出的
    // 实参字节；0xFFFFFFFF = 无（与 UserMethodTarget 同口径）。LinkImage DLL
    // 导出 thunk 用它扣减调用后清理量。
    std::uint32_t raw_ret_cleanup = 0xFFFFFFFFu;
};

// W35：LinkImage 发射所需的符号/数据视图。这些字段只导出 COFF 发射过程中
// 已有的数据，不改变原 COFF 产物；exe 路径不使用它们。
struct ProgramConstantEntry {
    std::string symbol;         // 与 GlobalFixup.symbol / COFF 符号一致
    std::uint32_t offset = 0;   // 在 const_data 内的偏移
    std::uint32_t size = 0;
};

// CLASS-MODEL 2b-4：LinkImage const 记录表项。const_data 内的 4B 操作数
// 由 loader 叠加载入基址：kind 3 = code 数据基址（vtable 槽 = 方法 code
// 偏移），kind 1 = const 数据基址。COFF/exe 路径不使用。
struct ProgramConstantFixup {
    std::uint32_t offset = 0;  // const_data 内偏移
    std::uint8_t kind = 0;     // 0/1/2/3（与 code 记录的 kind 同义）
};

struct ProgramDataSymbol {
    std::string symbol;
    std::uint32_t offset = 0;   // 在 var 数据区内的偏移
    std::uint32_t size = 0;
};

struct ProgramRelocation {
    std::uint32_t offset = 0;   // code 内操作数偏移
    std::string symbol;
    std::uint16_t type = 0x0006;
};

struct ProgramObject {
    std::vector<std::uint8_t> object;
    std::string startup_method;   // UTF-8 方法名
    std::uint32_t startup_tag = 0;
    std::size_t method_code_size = 0;   // ecode 用户方法字节数
    std::size_t ecode_region_size = 0;  // 用户方法 + 2B C3（= E）
    std::size_t startup_offset = 0;     // _EStartup 在 .text 节内偏移
    std::size_t data_size = 0;          // W17：.data 数据区字节数
    std::size_t data_variable_count = 0;  // W17：全局/程序集成员变量数
    std::size_t library_calls = 0;      // W18：krnln 静态调用数
    // W22a2：动态命令调用数、文本返回调用数。
    std::size_t dynamic_calls = 0;
    std::size_t dynamic_text_calls = 0;
    std::size_t text_constant_count = 0;  // W18：文本字面量数
    // W20d：本次发射的方法数、用户方法调用点、直接递归调用点。
    std::size_t method_count = 0;
    std::size_t user_calls = 0;
    std::size_t recursive_calls = 0;
    // W22：工程 DLL 命令调用点数 / 运行期表中的命令数。
    std::size_t dll_calls = 0;
    std::size_t dll_commands = 0;
    std::vector<ProgramMethodInfo> methods;
    // 调试映射语句条目（仅 options.debug_map；偏移为方法内相对偏移，
    // 与 `_krnl_MReportError` 的 p3 同口径）。
    std::vector<DebugStatementInfo> debug_statements;
    // `&方法`/SubPtr 的 stdcall 适配 thunk（ECL `&子程序` 语义）。tag/index
    // 指向被取址的方法，offset/size 是 thunk 在 ecode 用户代码区内的位置。
    // COFF/exe 与 LinkImage/EPK 消费者都生成（批 87）；LinkImage 的 thunk
    // 额外保存 ebx，`&方法` 的 DIR32 方法符号在 link_image 解析时改取
    // thunk 偏移。
    std::vector<ProgramMethodInfo> subptr_thunks;
    // C96-1：每个被 `&方法` 取址/vtable 适配 thunk 使用且返回文本/字节集
    // 的方法一个 4B“上次返回”槽（ECL 每方法槽语义，b95 §2.3）。槽按分配
    // 顺序追加在全部全局之后：
    //   * COFF：专用零初始化 `.data` 节，符号偏移 = 4*i；
    //   * LinkImage：var 区偏移 = data_size + 4*i（loader 零初始化，kind2）。
    // 元素 = 槽的 COFF 符号名。无返回/整数目标不进入本表。
    std::vector<std::string> subptr_return_slot_symbols;
    // 批 74：DLL 导出（ecode 内 stdcall thunk）。顺序 = 导出序号 1..N。
    struct ProgramExport {
        std::string name;    // UTF-8
        std::string symbol;  // `ecxx_exp_<i>`
        std::uint32_t offset = 0;
        std::uint32_t arg_dwords = 0;
    };
    std::vector<ProgramExport> exports;
    // C24-7：被 LinkPlan 裁剪的类方法所占 vtable 槽数（这些槽指向共享
    // `xor eax,eax; xor edx,edx; ret N` 槽桩）。COFF/exe 与 LinkImage 均计数。
    std::size_t class_stub_slots = 0;
    std::vector<std::string> warnings;

    // ---- W35：LinkImage 输入（COFF 发射完成后导出） ----
    // 用户方法机器码（ecode 区，不含 C3 桩/启动桩/help thunk）。
    std::vector<std::uint8_t> code;
    // 模块模式的独立全局初始化片段（方案 A）。偏移相对 code 记录数据：
    // 用户方法之后紧跟 `C3 C3`，片段从 code.size()+2 开始。
    // 非模块/无全局容器时为空，LinkImage 启动桩不生成片段调用。
    std::vector<std::uint8_t> init_fragment;
    std::uint32_t init_fragment_offset = 0;
    // C90-2：模块全局清理片段（类 `_销毁`、数组/结构块释放）。与 init
    // 片段一样紧跟其后，LinkImage 启动桩用 `push <cleanup 偏移>; call
    // help+0x30 (MOtherHelp(3))` 注册，模块卸载/进程退出时执行。空 =
    // 没有需要清理的全局容器。
    std::vector<std::uint8_t> cleanup_fragment;
    std::uint32_t cleanup_fragment_offset = 0;
    // C19-3：直接引入模块的启动方法在 code（ecode 用户方法区）内的偏移，
    // 顺序同 options.module_startup_tags（按 0x0C 记录顺序）。LinkImage/
    // EPK 启动桩据此在消费者启动方法前发 `E8 rel32`；被裁剪的 TAG 跳过。
    std::vector<std::uint32_t> module_startup_offsets;
    // 只读数据池：文本字面量 + econst 块 + 原 .rdata 定长数组块。
    std::vector<std::uint8_t> const_data;
    std::vector<ProgramConstantEntry> constants;
    // 2b-4：const 记录表项（vtable 槽 kind3）。仅 LinkImage 导出路径填充。
    std::vector<ProgramConstantFixup> const_fixups;
    // 全局/程序集成员变量符号 → var 区偏移。
    std::vector<ProgramDataSymbol> data_symbols;
    // 用户方法内尚未在 codegen 阶段回填的重定位。
    std::vector<ProgramRelocation> relocations;
    // 批 82（C82-1）：LinkImage 独立 exe 消费者调用外部 EPK 方法的
    // import 键（UTF-8），下标 = `mov eax,<index>` 的 index；顺序为各键
    // 首次调用点发射顺序。COFF/默认/--static 路径为空。
    std::vector<std::string> epk_import_keys;
    // 运行期 DLL 命令表（含 DLL/函数名，供 LinkImage 导入表使用）。
    std::vector<DllCallEntry> dll_imports;
    // 窗口运行期表（form 记录）；无窗口为空。
    std::vector<std::uint8_t> eform;
    std::uint32_t head0 = 0;
    bool window_project = false;
    // 批 81（C81-1b）：无显式 `_启动子程序` 的窗口工程使用合成包装
    // （首个用户方法位置 = `MLoadBeginWin(tag)` + `MMessageLoop`）。
    // LinkImage 启动桩据此避免第二次消息循环。
    bool synthetic_startup = false;
    // var 段运行期由 loader 清零；非零初值会丢失（发射器需告警）。
    bool data_has_initial_values = false;
};

// 选择 _启动子程序；找不到则取第一个方法。空工程返回失败。
common::Result<std::uint32_t> find_startup_method(
    const ast::Program& program);

// 生成完整 COFF OBJ（尚未链接）。
common::Result<ProgramObject> generate_program_object(
    const ast::Program& program,
    const ProgramObjectOptions& options = {});

}  // namespace ecxx::codegen
