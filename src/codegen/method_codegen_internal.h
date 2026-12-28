// ecxx — method_codegen 拆分内部头（纯移动，G1a）
//
// 本头集中 method_codegen_* TU 共享的常量、类型、Context 与跨 TU helper 声明。
// 只在 src/codegen/method_codegen*.cpp 内使用，不是公开接口。
// 小于 ~10 行、被表达式热路径频繁调用的小 helper 以 inline 定义在本头，
// 避免拆 TU 后 O2 跨 TU 不内联造成 codegen 性能回退。
#pragma once

#include "codegen/method_codegen.h"
#include "common/string_hash.h"
#include "model/module_public.h"

#include "ast/fold.h"
#include "ast/visit.h"
#include "codegen/dynamic_libs.h"
#include "codegen/release_trim.h"
#include "link/target_profile.h"
#include "codegen/x86_emitter.h"
#include "common/encoding.h"
#include "libmeta/reader.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#if defined(_WIN32) && !defined(_WIN64)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#define ECXX_CODEGEN_PROPERTY_METADATA 1
#endif

namespace ecxx::codegen {
namespace detail {


inline constexpr std::uint32_t kMaxDepth = 512;

// 支持库数据类型分类（LIB_DATA_TYPE_INFO）：元素型对象（element_count>0）
// 使用 4B 块指针槽、成员直接内存访问；组件型对象（LDT_WIN_UNIT bit6）使用
// 8B {obj,unit} 槽、属性走 MRead/MWriteProperty。
enum class SupportObjectKind : std::uint8_t {
    None = 0,
    Element = 1,
    Component = 2,
    Enum = 3,
};


// COFF 重定位类型（与 coff.h 一致；避免头文件互相包含）。
inline constexpr std::uint16_t kRelDir32 = 0x0006;
inline constexpr std::uint16_t kRelRel32 = 0x0014;

// W35：静态 ehelpfn / LinkImage help 向量的 13 个 helper 槽位
// （obj-templates.md §7、epk-generation-plan.md §2.8）。
struct HelpSlotEntry {
    const char* symbol;
    std::uint32_t help_offset;
};
inline constexpr HelpSlotEntry kHelpSlots[] = {
    {"_krnl_MReportError", 0x00},
    {"_krnl_MCallDllCmd", 0x04},
    {"_krnl_MCallLibCmd", 0x08},
    {"_krnl_MCallKrnlLibCmd", 0x0C},
    {"_krnl_MReadProperty", 0x10},
    {"_krnl_MWriteProperty", 0x14},
    {"_krnl_MMalloc", 0x18},
    {"_krnl_MRealloc", 0x1C},
    {"_krnl_MFree", 0x20},
    {"_krnl_MExitProcess", 0x24},
    {"_krnl_MMessageLoop", 0x28},
    {"_krnl_MLoadBeginWin", 0x2C},
    {"_krnl_MOtherHelp", 0x30},
};

inline constexpr std::uint32_t kDtInt = 0x80000301u;
inline constexpr std::uint32_t kDtBool = 0x80000002u;
inline constexpr std::uint32_t kDtText = 0x80000004u;
inline constexpr std::uint32_t kDtBin = 0x80000005u;
// 日期时间型（kTypeDate）。库命令 `取现行时间`/`到时间` 的返回类型；
// 内部就是 8B OLE 双精度，按 Double 参与表达式/赋值。
inline constexpr std::uint32_t kDtDate = 0x80000003u;
inline constexpr std::uint32_t kDtDouble = 0x80000601u;
// 小数型 = float32；库实参的 dt 与 union 低 4B 必须保持该类型（ECL 实测
// `到文本(小数变量)` 输出 `1.1`，拓宽成 double 会变成 `1.100000023842`）。
inline constexpr std::uint32_t kDtFloat = 0x80000501u;
inline constexpr std::uint32_t kDtAll = 0x80000000u;
// 对象型支持库对象（ComObject，类型表 47，1 基编码 0x10030）。
// `读对象型属性`/`对象型方法` 的 pRet 由库自己置为该 dt；ecxx 按 4B 对象
// 句柄（lo dword）读取，与元素型对象命令的既有约定一致。
// 证据：krnln_static.lib Libfn.obj `_krnln_fnObjGetObjectProperty`/
// `_krnln_fnObjRunObjectMethod` 反汇编（docs/reference/degrade-remaining-plan.md
// §2.1，tmp/degrade-research-objprobe/sect4c8.bin、sect4d8.bin）。
inline constexpr std::uint32_t kDtComObject = 0x00010030u;
inline constexpr std::uint32_t kDtVoid = 0;
// 子程序指针（kTypeSubPtr）。库命令声明为该类型时 MDATA.dt 必须原样传，
// 不能退化成整数的 0x80000301。
inline constexpr std::uint32_t kDtSubPtr = 0x80000006u;
// C90-1a：语句型 / 条件语句型。ECL 内部不透明 8B（EDX:EAX），库命令
// 实参在 ECL 走 12B MDATA + 求值回调，ecxx 阶段 1 显式拒绝。
inline constexpr std::uint32_t kDtStatement = 0x80000008u;

// 整数消费点：库命令声明为整型族（字节/短整数/整数）时，实参必须按
// 32 位整数传入。`.e` 字节码里的数值字面量一律是 double，需在传参前
// 向零截断，与 txt 路径（parse_txt 直接给出 Int 字面量）保持一致。
inline constexpr std::uint32_t kDtByte = 0x80000101u;
inline constexpr std::uint32_t kDtShort = 0x80000201u;
// 批 3d：长整数（INT64）与变体型（LIBTYPE:Variant，类型表下标 48 → 1 基
// 0x10031）。ECL OBJ 实测：库命令的 12B MDATA 对长整数是 {lo,hi,dt}；
// 变体型返回值是 16B VARIANT 块指针。
inline constexpr std::uint32_t kDtInt64 = 0x80000401u;
inline constexpr std::uint32_t kDtVariant = 0x00010031u;
// 模块导入对消费者库表外的库用 `0x4000 + Program::module_libraries 下标`
// 编码进类型码高 16 位；运行期 dt 需要映射回库序号（见 runtime_type_code）。
inline constexpr std::uint32_t kModuleLibTypeBase = 0x4000u;
// krnln 变体型对象命令（category=-1）：608 复制（VariantCopy）、
// 609 清除（VariantClear）。ECL 通过 MCallKrnlLibCmd(ebx=idx*4) 调用
// （int64-variant-libconst-plan.md §2.1/§2.2）。
inline constexpr std::uint32_t kKrnlnVariantCopy = 608u;
inline constexpr std::uint32_t kKrnlnVariantClear = 609u;
// krnln `对象` 命令（category=-1）：582 复制（ObjCopy）、585 清除（ObjClear）。
// LinkImage/EPK 产物没有 `_krnln_fnObjCopy/ObjClear` 符号，镜像 Variant 走
// MCallKrnlnLibCmd（docs/reference/r32-clone-module.md §3.2）。
inline constexpr std::uint32_t kKrnlnObjCopy = 582u;
inline constexpr std::uint32_t kKrnlnObjClear = 585u;

inline constexpr std::uint32_t kMdataSize = 12;

// ---------- W24/P5：支持库窗口单元属性元数据 ----------
//
// 属性（LIB_PROPERTY_INFO）只在 `<短名>.fne/.fnr` 的 LIB_DATA_TYPE_INFO
// 属性表里，libmeta::LibraryInfo 当前只保留 property_count（不含名字/类型）。
// 这里按需调用 GetNewInf 读取该表，进程内缓存；不使用 tools/libmeta/*.json。
// 64 位构建无法加载 32 位支持库：访问属性时给出明确错误。
struct ControlPropertyMeta {
    std::string name;     // UTF-8
    std::string eg_name;  // ASCII/UTF-8
    std::uint32_t ud_type = 0;  // UNIT_PROPERTY::m_shtType（1001/1003/1005…）
    std::uint16_t state = 0;    // UNIT_PROPERTY::m_wState（bit2 = 只读）
};

struct ControlTypeMeta {
    std::string name;
    std::string eg_name;
    std::uint32_t state = 0;
    std::vector<ControlPropertyMeta> properties;  // 与 .fne 顺序一致
};


// push ebp; mov ebp,esp; mov esp,ebp; pop ebp; ret（ECL 实测 ecode 偏移
// 0x37c 的 7 字节空桩；cdecl，由调用方清栈）。
inline constexpr std::uint8_t kTemporarySubprogramStub[] = {
    0x55, 0x8B, 0xEC, 0x8B, 0xE5, 0x5D, 0xC3,
};

// 核心库流程命令：结束（命令下标 14 / reserved=15，VOID、0 参数）。
// ECL 1.2.5.7 实测生成 `push 0; call _krnl_MExitProcess`（ehelpfn+0x24）。
inline constexpr std::uint32_t kCommandEnd = 14;

// krnln reserved 1..56 的内联命令（docs/reference/krnln-abi.md §6：
// `m_wReserved != 0 && m_pCmdsFunc == NULL`，必须由编译器内联）。
//   reserved 40 = 选择(命令号 201)、42 = 是否为空(203)、
//   45 = 置入代码(656)、47 = 十六进制(666)、48 = 二进制(667)、
//   49 = 取程序名称(668)。
inline constexpr std::uint32_t kCommandSelect = 201;      // 选择
inline constexpr std::uint32_t kCommandChoose = 202;      // 多项选择
inline constexpr std::uint32_t kCommandIsMissing = 203;   // 是否为空
inline constexpr std::uint32_t kCommandFindFile = 148;    // 寻找文件（内联伪命令）
// 调试开关：ECXX_FIND_FILE_INLINE=0 回退为旧的“未实现”诊断；
// ECXX_FIND_FILE_TAG=0x... 只在指定方法内启用（用于定位运行期回归）。
// 默认均不设置 → 全量启用。
inline constexpr std::uint32_t kCommandMachineCode = 656; // 置入代码
// N5-2：复制易包常量（krnln 662，egName=CloneConstData，reserved=46，
// state=0xC000，ret=arg=ALL，has_impl=false）。静态库没有命令入口符号，
// 必须专用内联：普通 exe 直通；模块模式对文本/字节集深拷贝并释放原
// owned 临时块（docs/reference/n5-all-residual-plan.md §2.2）。
inline constexpr std::uint32_t kCommandCloneConstData = 662;
inline constexpr std::uint32_t kCommandHex = 666;         // 十六进制
inline constexpr std::uint32_t kCommandBinary = 667;      // 二进制
inline constexpr std::uint32_t kCommandAppName = 668;     // 取程序名称
inline constexpr std::uint32_t kCommandXchgVar = 669;     // 交换变量
inline constexpr std::uint32_t kCommandForceXchgVar = 670; // 强制交换变量
// krnln `类自身`（命令 673，egName=this，reserved=53，state=0xC000，
// 无库实现）：编译器内联为类方法的隐藏 self 参数 `[ebp+self_disp]`，
// 返回值声明为整数型 0x80000301。非类方法使用必须报错（ECL 语义）。
inline constexpr std::uint32_t kCommandSelf = 673;

// 窗口单元返回值命令（Ecl 1.2.5.7 krnln 命令表下标）：
//   428 = 取标记组件（成员命令，1 个整数实参，隐式窗口接收者）
//   209 = 取事件组件（0 实参）
// 静态库 ABI 与普通命令一致：fn(pRet, argc, args)；pRet 12B =
// {obj, unit, typeCode}（Libfn.obj 反汇编，见
// docs/reference/window-property-plan.md §3.4）。ECL 在调用点按目标声明
// 类型做运行期检查：`cmp ecx,<type>; je ok; MReportError(5,method,offset)`。
inline constexpr std::uint32_t kCommandGetSpecTagUnit = 428;  // 取标记组件
inline constexpr std::uint32_t kCommandGetEventUnit = 209;    // 取事件组件
// 取所找到组件（寻找组件 句柄 + 下标 → 窗口单元）；Libfn.obj 实测同为
// `fn(pRet, argc, args)`，pRet={obj,unit,typeCode}（失败时 type=0x00010001）。
inline constexpr std::uint32_t kCommandGetFoundUnit = 654;
inline constexpr std::uint32_t kErrorUnitTypeMismatch = 5;    // MReportError 错误码

// 核心库数组命令（reserved!=0、fn==NULL，后端内联）。
inline constexpr std::uint32_t kCommandRedefineArray = 55;  // 重定义数组
inline constexpr std::uint32_t kCommandArrayCount = 56;     // 取数组成员数
inline constexpr std::uint32_t kCommandArrayUBound = 57;    // 取数组下标
inline constexpr std::uint32_t kCommandCopyArray = 58;      // 复制数组
inline constexpr std::uint32_t kCommandAppendElement = 59;  // 加入成员
inline constexpr std::uint32_t kCommandClearArray = 62;     // 清除数组
// W20c2：其余通过 krnln 原生函数实现的数组命令（插入/删除成员、排序、
// 清零、以及作为表达式出现的重定义/复制/加入/清除）由库内部接管目标
// 数组块（MRealloc/MFree）。调用方不能在调用后再次释放旧块，否则会
// double free；这些命令保持原行为（数组槽最终归变量所有）。
inline constexpr std::uint32_t kCommandInsertElement = 60;   // 插入成员
inline constexpr std::uint32_t kCommandRemoveElement = 61;   // 删除成员
inline constexpr std::uint32_t kCommandSortArray = 63;       // 数组排序
inline constexpr std::uint32_t kCommandZeroArray = 561;      // 数组清零

inline constexpr std::uint32_t kCommandBytesetLength = 101;  // 取字节集长度
inline constexpr std::uint32_t kBinHeaderSize = 8;

// 核心库内联运算符序号（docs/reference/krnln-abi.md §6 + 位运算命令 49..51）。
inline constexpr std::uint16_t kOpMul = 15;
inline constexpr std::uint16_t kOpDiv = 16;
inline constexpr std::uint16_t kOpIntDiv = 17;
inline constexpr std::uint16_t kOpMod = 18;
inline constexpr std::uint16_t kOpAdd = 19;
inline constexpr std::uint16_t kOpSub = 20;
inline constexpr std::uint16_t kOpNeg = 21;
inline constexpr std::uint16_t kOpEq = 38;
inline constexpr std::uint16_t kOpNe = 39;
inline constexpr std::uint16_t kOpLt = 40;
inline constexpr std::uint16_t kOpGt = 41;
inline constexpr std::uint16_t kOpLe = 42;
inline constexpr std::uint16_t kOpGe = 43;
inline constexpr std::uint16_t kOpApprox = 44;
inline constexpr std::uint16_t kOpAnd = 45;
inline constexpr std::uint16_t kOpOr = 46;
inline constexpr std::uint16_t kOpNot = 47;
inline constexpr std::uint16_t kOpBitAnd = 49;
inline constexpr std::uint16_t kOpBitOr = 50;
inline constexpr std::uint16_t kOpBitXor = 51;

struct LValue {
    bool is_global = false;
    VariableSlot slot;
    const DataVariable* data = nullptr;
    ValueType type = ValueType::Int;
    // W20c1：成员目标。member_offset 是旧内联布局的累计偏移，阶段 1 起
    // 不再用于寻址；成员左值统一经 member_expr + emit_storage_address 求址。
    bool is_member = false;
    std::uint32_t member_offset = 0;
    // 阶段 1：成员目标的原始表达式 id（RefExpr 未限定 self 成员 / Member）。
    // 非 0 时存储地址必须按 MemberPath（含嵌套解引用）计算。
    ast::ExprId member_expr = 0;
    bool is_struct = false;
    std::uint32_t type_code = 0;
    std::uint32_t size = 4;
    // W20c2a：类成员目标。slot 是保存对象块指针的 4B 槽（局部类变量或
    // 隐式 self 参数）。
    bool is_class_member = false;
    // W20b2：目标是成员数组（4B 块指针槽）。阶段 1 禁止整体赋值，
    // resolve_lvalue 直接报错，避免按 4B 标量静默浅拷贝。
    bool is_array = false;
};

// W20c1 阶段 1：成员链路径。相对根存储地址逐步寻址：
//   每一步先 +offset；若 deref 则 reg = [reg]（穿过嵌套结构指针槽）。
// 根存储地址由 PathRoot 决定；root_block_deref 表示进入成员前先把根槽
// 解引用到对象块/结构块（类变量、self、结构参数）。
enum class PathRoot : std::uint8_t {
    LocalSlot = 0,   // storage = lea [ebp+disp]
    GlobalSlot,      // storage = 绝对符号地址
    StructParam,     // storage = [ebp+disp]（调用方 4B 槽地址）
    ClassSlot,       // storage = lea [ebp+disp]（4B 对象块指针槽）
    SelfSlot,        // storage = lea [ebp+disp]（隐式 self 对象块指针槽）
    ReferenceSlot,   // storage = [ebp+disp]（调用方数据地址）
};

// 相对当前块/槽的一步：先 +offset；若 deref 则 reg = [reg]。
struct PathStep {
    std::uint32_t offset = 0;
    bool deref = false;
};

struct MemberPath {
    PathRoot root = PathRoot::LocalSlot;
    VariableSlot slot;                   // Local/StructParam/Class/Self/Reference
    const DataVariable* data = nullptr;  // GlobalSlot
    // 继续访问成员前先解引用根槽：类对象块、结构参数；阶段 3 的顶层
    // 结构指针槽也在这里打开。
    bool root_block_deref = false;
    // 目标值本身是“指向结构块的 4B 指针槽”（嵌套结构成员）。
    bool value_indirect = false;
    // D25 扩展：成员链的根是数组元素（`arr[i].member` / `arr[i].成员数组`）。
    // 运行期下标无法用静态槽偏移表达，根地址由 emit_array_element_address
    // 计算；index_root_deref 表示元素槽内是结构/类块指针，需要再解引用。
    ast::ExprId index_root = 0;
    bool index_root_deref = false;
    std::vector<PathStep> steps;
};

// W20c3b：统一数组目标（局部/全局/数组参数）。
//   局部/普通数组      : 槽 = [ebp+disp]，槽内存块指针
//   全局/程序集成员数组 : 槽 = 绝对符号地址，槽内存块指针
//   数组参数           : 槽 = [ebp+disp]，槽内存“调用方槽地址”
struct ArrayRef {
    bool is_global = false;
    bool is_param = false;
    bool is_dynamic = false;
    VariableSlot slot;
    const DataVariable* data = nullptr;
    ValueType element_type = ValueType::Int;
    std::uint32_t element_type_code = 0;
    std::uint32_t element_size = 4;
    // 阶段 2（D25）：元素是结构。element_size 仍是元素**槽**宽（4B 指针），
    // 元素块大小来自 element_struct->size；空指针元素按空值防御。
    bool element_is_struct = false;
    const StructLayout* element_struct = nullptr;
    // W20c2c：元素是类对象（4B 指针槽 + 独立对象块）。
    bool element_is_class = false;
    const ClassLayout* element_class = nullptr;
    // 组件型对象元素（LDT_WIN_UNIT）：元素槽 8B {obj,unit}，只能做属性
    // 访问/整体拷贝，不能作为标量值读写。
    bool element_is_component = false;

    // W20b2 阶段 1：结构/类成员数组。槽地址由 member_path 给出（阶段 1
    // 起可含嵌套结构指针解引用）；阶段 2b：成员数组的块恒由本程序分配
    // （构造期 MMalloc / 重定义 / 整赋值克隆），“槽非 0”即归容器所有。
    bool is_member = false;
    bool has_member_path = false;
    MemberPath member_path;
    // R15-1：成员数组的 StructField.tag。清理路径据此判定“曾传给 DLL 的
    // 文本成员数组”，从而使用安全释放（HeapValidate 门控）。
    std::uint32_t member_tag = 0;
};

// W35a：文本表达式结果的所有权来源。
//   Const    文本常量/空值（econst 节或 NULL；MFree 可安全跳过）
//   Borrowed 变量槽/参数/成员/数组元素（借用，绝不能释放）
//   Owned     本表达式新分配的堆串（连接结果、库/方法返回）
// emit_expr 在每次发射后更新 ctx.expr_owner；父节点读取后据此决定
// “转移 / 深拷贝 / 直接存指针”。非文本表达式为 None。
enum class TextOwner : std::uint8_t { None, Const, Borrowed, Owned };

// W20c4：字节集表达式结果的所有权来源（与文本所有权独立，不复用字段）。
//   Const    字节集字面量/字节集常量（静态 econst 块；绝不能 _krnl_MFree）
//   Borrowed 变量槽/参数/成员（借用，绝不能释放）
//   Owned    本表达式新分配的堆块（bin_copy 结果、静态库 kDtBin 返回、
//            动态库返回的 `ecxx_take_bin_result` 副本）
// 不变量：字节集左值（局部/全局变量）永远只持有堆块或 NULL —— 赋值一律
// 深拷贝（常量源也拷贝），因此覆盖时释放旧值安全。
enum class BinOwner : std::uint8_t { None, Const, Borrowed, Owned };

// W20c1b：结构表达式结果的所有权来源（EAX = 结构块指针）。
//   Borrowed 结构变量/参数/成员/全局（块归左值所有，绝不能释放）
//   Owned    用户方法返回的结构块（被调方 MMalloc + 深拷贝后转移给
//            调用方；调用方负责“释放拥有型字段 + MFree 块”）
// ECL 实测：方法返回结构时，被调方先克隆到新堆块再释放自己的局部，
// 返回新块指针；调用方赋值时销毁目标旧字段后安装该块。
enum class StructOwner : std::uint8_t { None, Borrowed, Owned };

// 本批（backlog-ecl-repro4 §1）：内建 `对象` 表达式结果的所有权来源
// （EAX = 8B 对象块指针）。
//   None     无明确来源（按借用处理）
//   Borrowed 对象变量/参数/成员/数组元素（块归左值所有，绝不能释放）
//   Owned    库命令返回的对象临时块（pRet.lo 指向新 8B 块，接口已 AddRef；
//            调用方负责在转移/克隆后 ObjClear+MFree）
// ECL 协议：临时 → 对象左值**转移**；对象变量 → 左值 clone（ObjCopy）；
// 语句丢弃 ObjClear+MFree；连续赋值首目标转移、其余 clone。
enum class ObjectOwner : std::uint8_t { None, Borrowed, Owned };

// W20c2（本批）：类表达式结果的所有权来源（EAX = 对象块指针）。
//   None     类变量/参数/成员/数组元素（对象块归左值所有，绝不能释放）
//   Owned    用户方法返回的类对象块（被调方克隆后转移给调用方；调用方
//            负责“按运行期类 `_销毁` + 释放拥有型字段 + MFree 块”）
// ECL 实测：类方法返回时被调方克隆新块并析构自己的局部，调用方拥有新块；
// 作为语句/临时实参丢弃时调用方触发 `_销毁` 并释放。
enum class ClassOwner : std::uint8_t { None, Owned };

// W19：循环控制栈。break_label 指向循环出口，continue_label 指向
// “继续下一次迭代”的入口（计次/变量循环先更新控制变量再跳回条件）。
struct LoopScope {
    LabelId break_label = 0;
    LabelId continue_label = 0;
};

// B98 方案 B：语句型库命令实参的内联惰性闭包。
// 闭包体统一发射在方法主 `ret` 之后（普通控制流不可达），实参编组处只
// 写 12B {lo=code, hi=env, dt=0x80000008}。code 地址用
// `call $+5; pop eax; add eax,<body-pop>` 运行期计算，不需要重定位；
// body/pop 都在同一方法缓冲内，相对差在 COFF/LinkImage/EPK 下都成立。
// add 的 imm32 在闭包体发射后由 patch_u32 回填。
struct PendingStatementClosure {
    ast::ExprId expr = 0;
    LabelId body_label = 0;
    // `add eax,imm32` 立即数字段相对方法缓冲的偏移。
    std::size_t add_imm_offset = 0;
    // `pop eax` 指令相对方法缓冲的偏移（运行期 EAX = 该指令地址）。
    std::size_t pop_offset = 0;
    // 诊断上下文（闭包体求值失败时使用）。
    std::string command_label;
    std::uint32_t arg_index = 0;
};

struct Context {
    Context(const ast::Program& program_in, const ast::Method& method_in,
            const ProgramDataLayout& data_layout_in,
            const MethodCodegenOptions& options_in,
            std::vector<std::string>* warnings_in)
        : program(program_in),
          method(method_in),
          data_layout(data_layout_in),
          options(options_in),
          warnings(warnings_in),
          shared(options_in.shared_cache),
          workspace(options_in.workspace) {}

    const ast::Program& program;
    const ast::Method& method;
    const ProgramDataLayout& data_layout;
    const MethodCodegenOptions& options;
    std::vector<std::string>* warnings = nullptr;
    // 未回绑 0x500 旧 TAG（非公开方法）降级 warning 的 TAG 去重，避免同一
    // 引用在多处出现时刷屏。T9：zyJson2.6 `_Array_ShellSort` 等。
    std::unordered_set<std::uint32_t> old_module_tag_warned;
    // B143：0x500 符号名占位接收者的模块调用降级 warning 去重（按调用 TAG）。
    std::unordered_set<std::uint32_t> symbol_placeholder_call_warned;
    // P1.2/P1.3：会话级共享缓存与表达式类型工作区；generate_method_ex_impl
    // 保证二者非空（options 未提供时用方法内临时对象兜底）。
    CodegenSharedCache* shared = nullptr;
    CodegenWorkspace* workspace = nullptr;

    MethodLayout layout;
    std::unordered_map<std::uint32_t, std::size_t> slot_by_tag;
    // C24-6：仅被发布期常量死分支引用的局部。不占栈帧、不参与零初始化/
    // 构造/析构（ECL 完全不分配），只为 codegen 发射不可达分支时提供
    // find_slot 解析所需的类型/形状。
    std::unordered_map<std::uint32_t, VariableSlot> dead_slots;
    // 静态块/文本常量符号的唯一定位串。全量发射时多个方法可能共用 TAG
    // （重复声明的模块方法），仅用 method.tag 会产生重复 COFF 符号。
    std::uint32_t symbol_scope =
        0;  // 0 = 使用 method.tag（兼容单方法入口）

    X86Emitter emitter;
    std::vector<GlobalFixup> fixups;
    // D3-A：序言发出的共享全局结构初始化 helper `call rel32` 偏移
    // （`E8` 操作码位置）。program_object 在 helper 落位后回填。
    std::vector<std::uint32_t> global_struct_init_calls;
    // 把符号名驻留到会话共享池，返回可直接 push 的 fixup；全局同一符号
    // 只复制/哈希一次（client 265 万条 fixup / 3.6 万唯一名）。
    GlobalFixup fixup(std::uint32_t code_offset, std::string_view symbol,
                      std::uint16_t type = 0x0006) {
        if (!shared->fixup_symbol_pool) {
            shared->fixup_symbol_pool = std::make_shared<FixupSymbolPool>();
        }
        const std::uint32_t id = shared->fixup_symbol_pool->intern(symbol);
        return GlobalFixup{
            code_offset,
            std::string_view(
                shared->fixup_symbol_pool->names
                    [static_cast<std::size_t>(id)]),
            type, id};
    }
    LabelId epilogue = 0;
    bool terminated = false;
    // 批 100：混合出口方法（分支/循环 raw ret + 普通尾声）的 callee-clean
    // 尾声。由 UserMethodTarget 填入；仅 kCoff 发射路径消费。
    bool raw_ret_callee_clean = false;
    std::uint32_t raw_ret_cleanup = 0xFFFFFFFFu;

    // W19：控制流。
    std::vector<LoopScope> loops;
    // 循环节点 → 预分配的隐藏栈槽（[ebp+disp]）。计次循环用
    // count_disp（次数）+ iter_disp（隐藏迭代计数，不能用用户循环变量，
    // 否则循环体复用它时外层次数循环永远不会结束）；变量循环用
    // current/end/step（无循环变量时 current 作为隐式变量）。
    struct LoopTemps {
        std::int32_t count_disp = 0;
        std::int32_t iter_disp = 0;
        std::int32_t current_disp = 0;
        std::int32_t end_disp = 0;
        std::int32_t step_disp = 0;
    };
    std::unordered_map<ast::StmtId, LoopTemps> loop_temps;
    std::uint32_t loop_temp_bytes = 0;
    // 批 3j：`寻找文件` 内联状态机。ECL 对**整个方法**复用一个隐藏 4B
    // 搜索句柄槽（同一方法内多个调用点共享状态，空文件名表示继续）。
    // ECL OBJ 实测：首次 MOtherHelp(0, pattern, attr, 1, &handle)，方法
    // 退出 MOtherHelp(1, handle)（tmp/b3j/probe-find）。
    std::int32_t find_file_disp = 0;
    bool find_file_used = false;
    std::uint32_t find_file_slot_bytes = 0;
    // class-model 2a：非左值显式接收者（`f().m()`）的方法帧隐藏 4B 槽。
    // 规划期按 CallExpr 的 ExprId 保守分配；槽内保存临时对象指针，
    // 调用点压 `&槽`，调用后销毁临时对象并 MFree。
    std::unordered_map<ast::ExprId, std::int32_t> class_receiver_slots;
    std::uint32_t class_receiver_slot_bytes = 0;

    // 表达式类型缓存见 workspace（P1.3，跨方法复用，generation 区分代次）。
    // 成员命令接收者类型推断：从 AST 中已绑定类型的 Member 访问反查
    // 控件/菜单 TAG → 库类型码。首次需要时扫描一次，避免逐调用 O(n)。
    std::unordered_map<std::uint32_t, std::uint32_t> receiver_type_by_tag;
    bool receiver_type_cache_ready = false;

    // W18：文本字面量/库调用/连接 helper。
    std::vector<TextConstant> text_constants;
    // 空文本 econst 符号（每方法复用；NULL 文本归一化时使用）。
    std::string empty_text_symbol;
    std::vector<StaticBlock> static_blocks;  // W20a：数组字面量块
    // 资源/字节集常量块：同一声明常量（TAG）在本方法内只发射一个静态块，
    // 多处引用共享同一符号/地址（不同 TAG 即使值相同也不合并）。
    std::unordered_map<std::uint32_t, std::string> const_block_symbols;
    // W20b1：econst 中的默认空数组头 {nDims=1, dim[0]=0}（清除数组后变量槽
    // 指向它，与 ECL §3.3 一致）；方法内首次用到时创建、符号复用。
    std::string empty_array_symbol;
    std::size_t library_calls = 0;
    // W22a2：动态命令调用计数（文本返回单列）。
    std::size_t dynamic_calls = 0;
    std::size_t dynamic_text_calls = 0;
    // W22：工程 DLL 命令调用点数。
    std::size_t dll_calls = 0;
    // 动态/静态库元数据缓存见 shared（P1.2，方法间共享）。
    // W20b1：数组命令发出的堆分配/释放点计数。
    std::size_t array_heap_allocs = 0;
    std::size_t array_heap_frees = 0;
    // W20c1：结构赋值/成员访问计数。
    std::size_t struct_copies = 0;
    // 结构整值赋值走 owned 源块直接转移的次数（clone-new 不计）。
    std::size_t struct_transfers = 0;
    std::size_t member_accesses = 0;
    // W20d：用户方法调用点计数（含直接递归）。
    std::size_t user_calls = 0;
    std::size_t recursive_calls = 0;
    // W20c2a：类实例生命周期与隐式 self。
    const ClassLayout* current_class = nullptr;
    std::int32_t self_disp = 0;  // 类方法的隐藏 self 参数 [ebp+8]
    std::size_t class_ctors = 0;
    std::size_t class_dtors = 0;
    std::size_t self_member_accesses = 0;
    // W20c2d：类字段构造的编译期递归栈（类 A 的字段可以是类 A，静态展开
    // 会无限递归；环上的字段槽保持 0，与析构/克隆的循环处理一致）。
    std::vector<std::uint32_t> class_construct_path;
    std::size_t property_reads = 0;
    std::size_t property_writes = 0;
    // 静态命令符号名缓存见 shared（P1.2，方法间共享）。
    // W23a：首次调用顺序、按符号去重的 lib0_cmdfuncs 列表。
    std::vector<std::string> command_symbols;
    std::unordered_set<std::string, common::TransparentStringHash,
                       common::TransparentStringEqual>
        command_symbol_set;
    const libmeta::LibraryInfo* krnln = nullptr;
    bool krnln_loaded = false;
    // 支持库对象类型分类缓存（type_code → 元素型/组件型/枚举/普通）。
    std::unordered_map<std::uint32_t, SupportObjectKind> support_kind_cache;
    LabelId text_helper = 0;
    bool text_helper_needed = false;
    // W30：文本比较/前缀比较 helper（ECL 实测按无符号 GBK 字节序）。
    LabelId text_cmp_helper = 0;
    bool text_cmp_needed = false;
    LabelId text_prefix_helper = 0;
    bool text_prefix_needed = false;
    // W35a：文本深拷贝 helper（借用源 → 新堆串）与当前表达式结果所有权。
    LabelId text_copy_helper = 0;
    bool text_copy_needed = false;
    // R15-1：安全文本释放 helper（`HeapValidate(GetProcessHeap(),0,p)` 通过
    // 后 `_krnl_MFree`），用于曾传给 DLL 的文本数组元素。仅 COFF/exe 生成
    // 该 helper；LinkImage/EPK 由宿主 `ecxx_epk_free`/`help+0x20` 做同一门控。
    LabelId safe_text_free_helper = 0;
    bool safe_text_free_needed = false;
    // B100-R8 Q1：方法体内出现 `强制交换变量` 时，文本/字节集局部槽可能被
    // 运行期改写成非堆值（42/其它类型指针）；方法退出清理改用 HeapValidate
    // 门控的安全释放，避免 ECL 成功的工程在 ecxx 产物里 0xC0000374。
    bool force_xchg_var_used = false;
    TextOwner expr_owner = TextOwner::None;
    // W20c4：字节集深拷贝 helper（按需附在方法码之后）。
    LabelId bin_copy_helper = 0;
    bool bin_copy_needed = false;
    // W20c4：当前字节集表达式结果的所有权来源（与 expr_owner 独立）。
    BinOwner expr_bin_owner = BinOwner::None;
    // 批 3i：当前 Variant 表达式结果是否是本表达式新分配的 16B 块
    // （库命令返回/用户方法返回）。ECL 协议：VariantClear(命令 609) 后
    // _krnl_MFree（int64-variant-libconst-plan.md §2）。局部变量/成员槽
    // 里的 Variant 指针是借用，绝不能释放。
    bool expr_variant_owned = false;
    // 内联 `字节集 +` / `字节集 =` 使用的 helper（按需附在方法码之后）。
    LabelId bin_concat_helper = 0;
    bool bin_concat_needed = false;
    LabelId bin_cmp_helper = 0;
    bool bin_cmp_needed = false;
    // 可空（flags bit2）标量/文本参数的存在标志槽：[ebp + disp] 为 0 表示
    // 调用方未提供该实参（ECL ABI 实测：值之后紧跟 4B 存在标志）。
    // `是否为空(参数)` 内联读取此槽。键为参数 TAG。
    std::unordered_map<std::uint32_t, std::int32_t> optional_flag_disp;
    // W20c1b：当前结构表达式结果的所有权来源（EAX = 结构块指针）。
    StructOwner expr_struct_owner = StructOwner::None;
    // W20c2（本批）：当前类表达式结果的所有权来源（EAX = 对象块指针）。
    ClassOwner expr_class_owner = ClassOwner::None;
    // 本批（§1）：当前内建 `对象` 表达式结果的所有权来源（EAX = 8B 块指针）。
    ObjectOwner expr_object_owner = ObjectOwner::None;
    // C9-5：通用型（ALL, 0x80000000）表达式结果的运行期类型元组。
    // 生产者（库命令 ALL 返回、用户方法 ALL 返回/转发）按 ECL ABI 留下
    //   EAX = lo、EDX = hi、ECX = dt（0x80000004 文本 / 0x80000301 整数…）
    // 并置 expr_all_valid=true；expr_all_owned 表示该值拥有文本/字节集块
    // （赋值接管，拼接/消费/语句丢弃释放）。
    // 证据：docs/reference/generic-runtime-type-plan.md §2/§3/§4。
    bool expr_all_valid = false;
    bool expr_all_owned = false;
    // 批 3c：`f().成员` 的临时结构接收者。结构返回值块在成员读取期
    // 压栈保活，表达式/整值赋值结束后析构释放（ECL 的临时值生命周期）。
    struct TempStructRoot {
        const StructLayout* layout = nullptr;
    };
    std::vector<TempStructRoot> temp_struct_roots;
    // 只有 emit_expr / emit_struct_assign 会保证释放临时结构根；其它
    // 直接求址路径（struct 形参等）不压栈，避免栈随循环增长（块泄漏）。
    std::uint32_t temp_root_cleanup_depth = 0;
    // R14-3：本方法里作为“文本元素数组”实参传给 DLL 的局部变量 TAG。
    // DLL 可直接改写内部 char* 元素槽（ECL 直传内部数据区），之后元素可能
    // 指向 DLL 静态区等非本进程堆指针；清理这些数组时不得逐元素 MFree，
    // 否则触发堆损坏（探针 refprobe ecxx rc=127 vs ECL rc=0）。块本身仍按
    // owned 正常释放。
    std::unordered_set<std::uint32_t> dll_text_array_tags;
    // B98 方案 B：待发射的语句型实参闭包体（按登记顺序追加，包含嵌套）。
    // 由 generate_method_ex_impl 在主 `ret` 之后逐个发射并回填 code 地址。
    std::vector<PendingStatementClosure> pending_statement_closures;
    // 调试映射（仅 options.debug_map）：每条语句的 [start,end) 与源位置。
    std::vector<DebugStatementInfo> debug_statements;
};

// T9：0x500 旧方法 TAG 残差（不可回绑、且位于非公开方法）。
// 判据同 `ec` 通路 collect_residual_old_method_tags：
//   lib==0xFFFE && tag!=0 && name!=0 && kind==Module &&
//   tag 不在现行方法表 && 所在方法非公开。
// （parse_e 只在 0x500 有名时给 Module 引用填 name；tag 不在方法表即该名
// 来自 0x500。symbol_named 在部分通路被清 0，故这里不依赖它。）
// ECL 取证：模块工程编译（make … out.ec）原样保留旧 TAG、rc=0；消费者 exe
// 不内联该私有方法（改旧 TAG 为合法 TAG 后 OBJ .text 逐字节不变），ECL 的
// exe 通路没有这条调用的机器码。stage0/stage1 据此显式按“空实现返回 0”
// 降级：类型推断返回整数、发射 EAX=0（不静默吞 Status）。
inline bool is_unresolved_private_old_module_tag(const Context& ctx,
                                                 const ast::Ref& ref) {
    if (ref.lib != 0xFFFEu || ref.tag == 0) return false;
    if (ref.kind != ast::RefKind::Module) return false;
    if (ref.name == 0) return false;
    if (model::method_is_public(ctx.method.attr)) return false;
    // 有同名候选（典型是 19B 声明桩/版本漂移）时仍交由 module_call_error
    // 硬错误；只有“名字完全无候选”的旧 TAG 才按 ECL 私有方法残差降级
    // （batch71 §2.3 实验 A/C 判据，且保持既有 w50k 自测语义）。
    for (const ast::Method& method : ctx.program.methods) {
        if (method.tag == ref.tag) return false;
        if (method.name == ref.name) return false;
    }
    return true;
}

// P1.3：表达式类型 memo 的命中判定。workspace 跨方法复用，stamp 记录写入
// 时的方法代号；只有当前代次写过的槽才算命中，避免跨方法残留。
struct IndexTerm {
    bool is_const = false;
    std::uint32_t constant = 0;
    ast::ExprId expr = 0;
};

struct IndexChain {
    ast::ExprId base = 0;             // 最内层基址（RefExpr/Member）
    std::vector<IndexTerm> terms;     // 源码顺序
};

// 从最外层 Index 向下走到 RefExpr/Member 基址；下标反转为源码顺序。
struct CommandReturn {
    ValueType type = ValueType::Int;
    bool has_value = false;
    bool supported = false;
    std::uint32_t dt = kDtVoid;
    // ValueType::Struct 时的运行期库类型码 `(lib_high<<16)|ret`（与
    // expression_type_code 的打包规则一致），用于查 StructLayout。
    std::uint32_t type_code = 0;
    // 组件型支持库对象返回（LDT_WIN_UNIT，state bit6）：值是 8B
    // `{obj=EAX, unit=EDX}`，ECL 的 pRet.dt 保持 0；库不分配块，调用方
    // 赋值/丢弃都不释放（docs/reference/component-return-remaining.md §4）。
    bool returns_component = false;
    // C9-5：通用型（ALL, 0x80000000）返回。布局仍按 4B Int（不新增
    // ValueType::All），调用点读 pRet/寄存器三值 {lo=EAX, hi=EDX, dt=ECX}
    // 并置 Context::expr_all_valid。证据 generic-runtime-type-plan.md §2。
    bool is_all = false;
};

struct ResolvedCommand {
    const libmeta::CommandInfo* info = nullptr;
    // 命令所属库元数据（成员命令需要 receiver_types 解析接收者类型）。
    const libmeta::LibraryInfo* library = nullptr;
    // 命令所属库在 program.libraries 内的下标（krnln=0）；类型码高 16 位
    // 为 lib_index+1。
    std::uint32_t lib_index = 0;
    // 借用：指向 CodegenSharedCache::command_symbol_cache 的字符串节点
    // （unordered_map 重哈希不影响元素地址）或静态字面量；避免每次库调用
    // 都复制一份符号名。
    std::string_view symbol;
    CommandReturn returns;
    // W22a2：动态库命令；symbol 为空，调用走 ecxx_dyn_call。
    bool dynamic = false;
    std::uint32_t dynamic_lib_id = 0;
};

// ReleaseTrim / kReservedIsDebugVersion / kTemporarySubprogramName 见
// codegen/release_trim.h（C25-1 共享给 LinkPlan 与 CLI）。

// 取引用所属库的元数据；只用于裁剪判定，任何失败都返回 nullptr，让原有
// resolve_library_command 产出未改动的诊断信息。
enum class VariableAddressKind : std::uint8_t { None = 0, Variable, Data };

struct ControlPropertyAccess {
    std::uint32_t window_tag = 0;   // MRead/MWriteProperty 第 1 参数
    std::uint32_t unit_tag = 0;     // 第 2 参数（控件/菜单 TAG，窗口用自身 TAG）
    std::uint32_t type_code = 0;
    std::uint32_t type_index = 0;   // 库内 0 基类型下标
    std::uint32_t property_index = 0;  // MRead/MWriteProperty 的 0 基属性号
    const ControlPropertyMeta* property = nullptr;
    std::string control_name;  // 诊断用
    std::string type_name;     // 诊断用

    // 组件型支持库对象（0x0002xxxx 记录集等）变量属性：obj/unit 不是编译期
    // TAG，而是变量 8B 槽的运行期两半（ECL ABI 实测）。
    bool is_component = false;
    bool component_is_local = false;    // [ebp+component_disp]
    std::int32_t component_disp = 0;
    const DataVariable* component_data = nullptr;  // 全局/程序集成员槽
    // 组件型字段/成员数组元素的 8B 槽：由成员路径/数组寻址在发射期求址。
    ast::ExprId component_addr_expr = 0;
};

struct ObjectRefInfo {
    std::uint32_t window_tag = 0;  // formID（0x52 空间）
    std::uint32_t unit_tag = 0;    // 窗口自身 0x06 / 控件 0x16 / 菜单 0x26
    std::uint32_t type_code = 0;
    bool is_window = false;
};

// 延迟定义（receiver 类型码缓存 / 支持库类型码判定）。
enum class DllReturnKind : std::uint8_t {
    None,
    Int,
    Byte,
    Short,
    Double,
    Date,
    Text,
    // 批 3d：64 位整数返回（MSVC __int64 cdecl/stdcall 约定 EDX:EAX）。
    Long,
    // 小数型（float32）：返回在 x87 ST0（32 位），调用方 fstp dword
    // （ECL OBJ tmp/r-codegen/dllf.dis）。
    Float,
};

struct MemberInfo {
    const StructLayout* layout = nullptr;       // 结构基
    const ClassLayout* class_layout = nullptr;  // 类基
    const StructField* field = nullptr;
};

// 调试：ECXX_DEBUG_CODEGEN=1 时输出结构成员查询失败时的可用字段 TAG，
// 用于定位模块类型克隆后的成员 TAG 映射缺口；默认无输出。
struct NestedPropertyField {
    ControlPropertyAccess property;
    const StructField* field = nullptr;
};

struct TypeEnumValue {
    ValueType type = ValueType::Int;
    std::uint32_t int_value = 0;
    double double_value = 0.0;
    std::string text;
};

inline constexpr std::uint32_t kFloatCompareEpsLow = 0x9ABCAF48u;
inline constexpr std::uint32_t kFloatCompareEpsHigh = 0x3E7AD7F2u;

// 浮点比较（=、<>、<、>、<=、>=）：左操作数在 [esp+8]、右操作数在
// [esp]（均为 8B double）。计算 d=a-b 后与 ±1e-7 比较；结果 eax=0/1，
// 并清理 16B 参数槽。`近似等于`（kOpApprox）不走这里，语义保持不变。
inline constexpr std::uint32_t kWindowTypeCode = 0x00010001u;

// 支持库类型码：高 16 位 = 库下标+1（krnln=1），低 16 位 = 类型下标+1。
// 模块导入把消费者库表外的库编码为 0x4000+内部下标（见
// bind/module_import.cpp remap_type_library）；0x8000 是 ECL 系统类型。
struct MemberReceiver {
    bool implicit_self = false;
    // 支持库对象（eDB 记录集/字体/键值表等）：接收者是运行期盒指针，
    // MDATA 为 {lo=box, hi=0, dt=库类型码}（et 参考实现同类 ABI）。
    bool value_receiver = false;
    ast::ExprId value_expr = 0;
    // 组件型对象（LDT_WIN_UNIT）：MDATA {lo=obj, hi=unit, dt}，obj/unit
    // 来自变量 8B 槽的两半。
    bool component_receiver = false;
    // 0x500 符号名变量引用但声明表无 TAG（容器源码/字节码不一致，ECL 按
    // 外部占位符号放行）：接收者没有可寻址槽，按零初始化的占位对象编组
    // {lo=0, hi=0, dt=命令所属库类型码}。类型码由成员命令的类型表唯一
    // 反查（command_receiver_type_code）。
    bool zero_receiver = false;
    bool component_is_local = false;
    std::int32_t component_disp = 0;
    const DataVariable* component_data = nullptr;
    // 组件型字段/数组元素接收者的 8B 槽地址表达式（发射期求址）。
    ast::ExprId component_addr_expr = 0;
    ast::ExprId expr = 0;
    std::uint32_t form_tag = 0;  // formID（窗口对象 TAG）
    std::uint32_t unit_tag = 0;  // unitID（窗口自身/控件/菜单 TAG）
    std::uint32_t type_code = kWindowTypeCode;
};

// 类型码是否属于命令所属库（高 16 位 = 库下标+1，低 16 位有效）。
inline constexpr std::uint32_t kMaxDllStructWireBytes = 64u * 1024u;

enum class DllWireKind : std::uint8_t {
    Byte,
    Short,
    Dword,
    Qword,
    Text,
    Binary,
    ByteArray,
    ShortArray,
    DwordArray,
    QwordArray,
    // R15-1：成员数组 / 结构·类成员递归展平（dll-nested-array-evidence §6）。
    TextArray,     // count×4B 内部 char* 指针（写回跳过）
    BinaryArray,   // count×(块?块+8:0)（写回跳过）
    StructArray,   // count×嵌套 wire；元素源=数组数据区 4B 元素块指针
    ClassArray,    // 同上，元素含 +0 合成头
};

// 结构线格式的一项（已按 pack(1) 展平；数组只占一项，按元素循环复制）。
struct DllWireField {
    DllWireKind kind = DllWireKind::Dword;
    std::uint32_t src_offset = 0;   // 相对最后一层内部结构块首
    std::uint32_t wire_offset = 0;  // 相对临时区首
    std::uint32_t array_data_offset = 0;
    std::uint32_t element_count = 0;
    // 批 3e：嵌套结构成员在内部布局里是 4B 指针槽，线格式必须按 pack(1)
    // 递归展平（ECL s6 实测：内层结构展平，不是指针）。src_chain 依次给出
    // 从顶层内部结构块首到叶子块的指针槽偏移：读 [base+chain[0]] 得到
    // 内层块，再读 [inner+chain[1]]……src_offset 相对最后一层块首。
    std::vector<std::uint32_t> src_chain;
    // R15-1：StructArray/ClassArray 元素字段（wire_offset 相对元素线格式
    // 起点）与每元素线宽。ClassArray 的 element_fields[0] 是合成的
    // {Dword, src_offset=0, wire_offset=0} 对象头（+0 vtable）。
    std::vector<DllWireField> element_fields;
    std::uint32_t element_wire_size = 0;
};

// R14-3：DLL 数组实参的调用期变换（取代 flat_array/binary_array 两个布尔）。
// 证据：docs/reference/dll-array-writeback-evidence.md §6.1。
enum class DllArrayTransform : std::uint8_t {
    None,           // 标量元素：直接传内部数据区指针（现状）
    TextDirect,     // 文本元素：直接传内部 char* 数据区（ECL §2，零分配）
    BinaryPtrTemp,  // 字节集元素：临时 4B 指针数组（元素=块+8，调用后 MFree）
    StructFlat,     // 结构元素：pack(1) 展平 + 调用后逐元素字段级写回
    ClassFlat,      // 类元素：整对象块展平 + 调用后逐元素字段级写回
};

struct DllArgPlan {
    enum class Kind : std::uint8_t {
        Int,
        Byte,
        Short,
        Double,
        Date,
        Long,
        Text,
        Binary,
        Struct,
        Array,
        ScalarRef,
        // 小数型实参：4B IEEE-754 float（不提升为 double）。
        Float,
        // 变体型实参：4B「16B COM VARIANT 块指针」。值参与 `参考` 线格式
        // 完全相同（T22m：ECL OBJ 逐指令相同，均 push 块指针；`参考` 不走
        // 标量取槽地址路径）。块归调用方，DLL 改块内容对调用方可见。
        Variant,
        // 内建 `对象`/类实例实参：4B 对象块指针（ECL OBJ 实测，见
        // tmp/b144/probe/dis 与 probe2/dis）：
        //   - `对象` 变量槽内是 MMalloc(8) 块指针，DLL 收到块指针；
        //   - 类实例槽内是 MMalloc 对象块指针（+0 vtable），DLL 收到块
        //     指针，不做值/深拷贝；
        //   - `参考 对象` 与按值逐指令相同（不走标量取槽地址路径）。
        Object,
    };
    Kind kind = Kind::Int;
    ast::ExprId id = 0;
    std::uint32_t type_code = 0;
    std::uint32_t push_bytes = 4;
    const StructLayout* layout = nullptr;
    ArrayRef array;
    std::vector<DllWireField> wire_fields;
    std::uint32_t temp_offset = 0;
    std::uint32_t wire_size = 0;
    std::int32_t owned_slot = -1;  // 文本/字节集实参的 owned 指针暂存槽
    // 批 3e：非左值标量参考实参按 ECL 在帧内建 4B 临时槽，存右值后压
    // 槽地址（ECL OBJ：tmp/b3e/eclprobe.dis 4010de/4010e6、4011cd/4011d5）。
    bool temp_ref = false;
    // 批 3e / R14-3：数组元素变换。StructFlat/ClassFlat 在调用前把内部
    // 4B 元素指针数组展平为连续 pack(1) 元素块（ECL OBJ：
    // tmp/b3e/probe-dllarr.dis 4012db imul count,8 + 4012fc 逐元素复制），
    // 压展平块指针，调用后逐元素字段级写回并 MFree（R14-3 证据 §2/§3）。
    DllArrayTransform array_transform = DllArrayTransform::None;
    bool array_writeback = false;  // StructFlat / ClassFlat
    const StructLayout* array_element_layout = nullptr;
    const ClassLayout* array_element_class = nullptr;
    std::uint32_t array_element_wire_size = 0;
    std::vector<DllWireField> array_element_fields;
    // 展平/临时数组的 8B 运行时暂存：数据区指针 / count（相对 temp 区）。
    // 写回需要数据区指针，因此 scratch(0) 存“块+4+4*nDims”，不是块首。
    std::uint32_t array_scratch_offset = 0;
};

std::string library_short_name(const Context& ctx, std::uint16_t lib);
std::string library_short_name(const Context& ctx, const ast::Ref& ref);
common::Status ensure_krnln(Context& ctx, std::uint16_t lib);
std::string command_label(const libmeta::CommandInfo& command);
common::Result<std::string> krnln_static_command_symbol_impl(
    const libmeta::LibraryInfo& info, std::uint32_t command_index);
common::Result<const libmeta::LibraryInfo*> static_library_metadata(
    Context& ctx, const std::string& short_name);
bool is_unit_result_command(const Context& ctx, const ast::Ref& ref);
const libmeta::LibraryInfo* library_metadata_for_ref(Context& ctx,
                                                     const ast::Ref& ref);
ReleaseTrim classify_release_trim(Context& ctx, const ast::Ref& ref);
VariableAddressKind variable_address_command(Context& ctx,
                                             const ast::Ref& ref);
// 第三方/模块库「盒式对象」返回（元素/组件/枚举之外）：裸 ret_type 是
// 类型表下标+1，ECL 只在 eax 取 4B 不透明对象块指针，按 Int 建模。
// 仅 high >= 2 且尚未 supported 时生效；供 resolve_library_command 与
// 自测直接调用。
void apply_boxed_object_return(CommandReturn& returns,
                               const libmeta::LibraryInfo& library,
                               std::uint32_t high);
// 动态库命令实参白名单（12B MDATA 共用编组）：标量/文本/字节集/通用型/
// 语句型/日期型/本库类型。
bool dynamic_argument_type_supported(std::uint32_t declared_type);
common::Result<ResolvedCommand> resolve_library_command(
    Context& ctx, const ast::Ref& ref);
ValueType method_return_type(const ast::Method& method);
const UserMethodTarget* find_user_target(const Context& ctx,
                                         std::uint32_t tag);
std::string method_display_name(const UserMethodTarget& target);
// C24-6（R24-R1 A2）：方法体“局部引用面”预扫描结果。发布期未引用局部
// 不分配（无栈槽/零初始化/构造/析构）；`first_use` 同时作为序言构造与
// 尾声析构的排序键（C23-1）。
struct LocalUseScan {
    // tag → 首次引用序。发布期裁剪感知：`调试输出` 等 state bit4 命令的
    // 实参不求值，`是否为调试版` 常量死分支只算活跃分支。
    std::unordered_map<std::uint32_t, std::uint32_t> first_use;
    // 只出现在“可证明常量死分支”内的变量 tag。ECL 不构造/不析构，但
    // ecxx codegen 仍发射死分支（常量条件运行期不执行），因此需要保留
    // 一个不占栈帧、不参与初始化/构造/析构的“死引用槽”供 find_slot 解析。
    std::unordered_set<std::uint32_t> dead_refs;
};
// `scan` 为空时保持旧行为（全部局部建槽），供直接调用 build_layout 的
// 单元测试/诊断入口使用；正式发射路径必须传入预扫描结果。
// `inline_machine_code_hint` 非空时复用调用方已算好的 `置入代码` 判定，
// 避免同一方法重复遍历。
common::Status build_layout(
    Context& ctx, const LocalUseScan* scan = nullptr,
    const bool* inline_machine_code_hint = nullptr);
std::uint32_t link_image_cleanup_bytes(Context& ctx,
                                       const ast::Method& method,
                                       bool class_method);
void plan_loop_temps(Context& ctx, ast::StmtId id, std::uint32_t depth);
void plan_find_file_slots(Context& ctx, ast::StmtId id, std::uint32_t depth);
std::vector<const ClassLayout*> class_ctor_lineage(const Context& ctx,
                                                   const ClassLayout& cls);
std::vector<const ClassLayout*> class_dtor_lineage(const Context& ctx,
                                                   const ClassLayout& cls);
common::Status emit_class_constructor_chain(Context& ctx,
                                           const ClassLayout& cls,
                                           const VariableSlot& slot);
common::Status emit_class_runtime_destructor(Context& ctx,
                                            const ClassLayout& static_cls,
                                            const VariableSlot& slot);
const WindowVariableRef* find_window_ref(const Context& ctx,
                                         const ast::Ref& ref);
bool ascii_iequal(std::string_view left, std::string_view right);
std::uint32_t window_object_tag_for_method(Context& ctx);
std::uint32_t window_object_tag_for_unit_tag(Context& ctx,
                                             std::uint32_t unit_tag);
std::uint32_t window_self_tag_for_object(Context& ctx,
                                         std::uint32_t object_tag);
std::uint32_t window_object_tag_for_self(Context& ctx,
                                         std::uint32_t self_tag);
common::Result<ValueType> property_value_type(
    const ControlPropertyMeta& property);
// 属性 UD 类型 → 表达式类型码（MDATA/DATA_TYPE）。
std::uint32_t property_data_type_code(const ControlPropertyMeta& property);
common::Result<ObjectRefInfo> resolve_object_ref_expr(
    Context& ctx, const ast::Expr& expr, std::uint32_t type_hint);
// 静态窗口/控件对象引用的控件库类型码（`窗口.控件` / 裸控件 RefExpr）。
// 查找顺序：接收者成员命令缓存 → 窗口变量表登记的控件类型码。
common::Result<std::uint32_t> object_ref_type_code(Context& ctx,
                                                   const ast::Expr& expr);
bool is_window_unit_param_type(Context& ctx, std::uint32_t type_code);
common::Status resolve_control_property(Context& ctx,
                                        const ast::Expr& expr,
                                        ControlPropertyAccess& out,
                                        bool& is_property);
const ast::DllDecl* find_dll_decl(const Context& ctx, std::uint32_t tag);
common::Result<DllReturnKind> classify_dll_return(
    Context& ctx, const ast::DllDecl& dll);
const char* value_type_label(ValueType type) noexcept;
std::string tag_hex(std::uint32_t tag);
common::Result<ValueType> variable_type(const Context& ctx,
                                        const ast::Ref& ref);
bool chain_index_is_call(const Context& ctx, const ast::Expr& expr);
bool is_placeholder_receiver_expr(const Context& ctx, ast::ExprId id);
common::Result<std::uint32_t> expression_type_code(Context& ctx,
                                                   ast::ExprId id,
                                                   std::uint32_t depth);
bool expr_is_all_type(Context& ctx, ast::ExprId id);
bool value_type_accepts(ValueType expected, ValueType actual,
                        bool actual_is_all);
bool resolve_nested_property_field(Context& ctx, const ast::Expr& expr,
                                   NestedPropertyField& out);
common::Result<MemberInfo> resolve_member_info(Context& ctx,
                                               const ast::Expr& expr,
                                               std::uint32_t depth);
common::Result<std::uint32_t> component_ref_type_code(Context& ctx,
                                                      ast::ExprId id);
common::Result<ValueType> infer_binary_type(ValueType left, ValueType right,
                                            std::uint16_t op);
common::Result<ValueType> infer_choose_type(Context& ctx,
                                            const ast::Expr& expr,
                                            std::uint32_t depth);
// `选择`/`多项选择` 的静态结果推断（N5-1）。ECL 实测（tmp/n5-all）：
//   - 一侧通用型、一侧具体类型：结果取**具体分支类型**，ALL 分支在选中点
//     做运行期 dt 检查/数值分派后深拷贝并释放临时块；
//   - 全部非空分支都是通用型：结果才是通用型，按 12B {lo,hi,dt} 传递，
//     `type` 用 Int 占位（与旧行为一致），`all_layout=true` 供发射侧分支。
// `空` 字面量与 ALL 分支一起时向 ALL 靠拢。
struct SelectChooseInference {
    ValueType type = ValueType::Int;
    bool all_layout = false;
    // 至少有一个非空分支是通用型。纯具体分支保持旧行为
    // （expression_type_code 仍返回 kDtAll），只有混合分支才改回具体类型码。
    bool has_all_branch = false;
    // R14-1：混合分支（真 ALL + 具体）的静态结果类型码。ValueType 把
    // 日期时间型与双精度都映射为 Double，只有此字段能区分：
    //   - 真 ALL + 全部具体分支都是 Date → kDtDate（0x80000003）；
    //   - 其余混合分支 → actual_dt(type)（Double 为 0x80000601）。
    // 纯具体/全 ALL 分支不填（0），沿用旧行为。
    std::uint32_t result_type_code = 0;
    // B100 R3 Q4：常量选择器静态折叠。ECL 只检查/发射选中分支，未选中
    // 分支可以异构（`多项选择(1, 10, "a")` 合法）。selected_branch 是
    // 0 基分支下标；发射器据此只求值选中分支。
    bool constant_selector = false;
    std::uint32_t selected_branch = 0;
    // 窗口/控件/菜单对象分支：非 0 时结果为 8B `{lo=obj, hi=unit}` 组件值
    // （EDX:EAX），静态结果类型码即此值（如窗口 0x00010001）。ECL 实测
    // `选择(cond, 窗口A, 窗口B)` 把对象分支物化到调用方 8B 临时槽
    // （docs/reference/select-window-object-abi.md）。0 表示普通标量分支。
    std::uint32_t object_type_code = 0;
};
common::Result<SelectChooseInference> infer_select_choose(
    Context& ctx, const ast::Expr& expr, std::uint32_t depth, bool choose);
// 供 expression_type_code 使用：全 ALL → kDtAll；混合 → 具体分支的静态
// 类型码（避免 `通用型` 方法返回混合选择时走“原样转发”丢 dt）。
common::Result<std::uint32_t> select_choose_type_code(
    Context& ctx, const ast::Expr& expr, std::uint32_t depth);
bool is_plain_numeric_array_literal(const Context& ctx, ast::ExprId id);
common::Result<ValueType> infer_expr(Context& ctx, ast::ExprId id,
                                     std::uint32_t depth);
// B27-R3 / R32-1：662 `复制易包常量` 透明解包。若 id 是
// `复制易包常量(实参)` 返回实参 ExprId，使赋值/实参/返回按实参本身的
// kind/所有权决策（ECL 静态 exe 中 662 零指令、零分配、引用直通）。
// 普通 exe（!module_mode）对所有实参解包；模块模式（LinkImage/EPK）只对
// 结构/类/变体型/对象解包——文本/字节集/数组/标量仍保留 662，由模块
// 深拷贝路径处理（N5-2 `n5b_clone_const_module_copy`）。
// 嵌套 662 循环解包（深度上限 kMaxDepth）。非 662 表达式原样返回。
ast::ExprId transparent_clone_const_arg(Context& ctx, ast::ExprId id);
void emit_load_variable(Context& ctx, const VariableSlot& slot);
void emit_load_data_variable(Context& ctx, const DataVariable& data,
                             std::uint32_t offset = 0);
void emit_store_data_int(Context& ctx, const DataVariable& data,
                         std::uint32_t offset = 0);
void emit_store_data_double(Context& ctx, const DataVariable& data,
                            std::uint32_t offset = 0);
void emit_data_address(Context& ctx, const DataVariable& data,
                       std::uint32_t offset, Reg target);
void emit_store_member_slot(Context& ctx, Reg base, std::int32_t offset,
                            const LValue& target);
common::Status emit_lvalue_storage(Context& ctx, const LValue& target,
                                   Reg reg);
// C90-1a：语句型目标可能拒绝非 8B 源，因此返回 Status（其它类型恒 ok）。
common::Status emit_store_lvalue(Context& ctx, const LValue& target,
                                 ValueType value_type);
bool member_chain_has_index(const ast::Program& program, ast::ExprId id);
common::Result<LValue> resolve_lvalue(Context& ctx, ast::ExprId id);
std::string member_array_unsupported_message(const ast::Program& program,
                                             const StructField& field);
common::Result<ArrayRef> resolve_array_ref(Context& ctx,
                                           const ast::Expr& expr);
// 数组返回调用判定（库命令 state bit6=0x40 或 ret_type 带 DT_IS_ARY
// 0x20000000；用户方法返回类型同理）。非数组返回调用返回 false。
bool call_returns_array_value(Context& ctx, const ast::Expr& expr,
                              ValueType& element_type,
                              std::uint32_t& element_type_code);
// R22-R4：RefExpr 指向 0x25 局部 TAG 且槽/全局/self 均无声明时，返回带
// 方法名/TAG/变量名/局部 TAG 的精确诊断；否则返回空串（调用方保留原诊断）。
std::string undeclared_local_variable_message(const Context& ctx,
                                              const ast::Ref& ref);
common::Result<ArrayRef> array_ref_for_index(Context& ctx,
                                             const ast::Expr& expr);
common::Result<ArrayRef> array_command_ref(Context& ctx, ast::ExprId id);
void emit_load_data_dword(Context& ctx, const DataVariable& data,
                          std::uint32_t offset, Reg target);
void emit_store_data_imm32(Context& ctx, const DataVariable& data,
                           std::uint32_t offset, std::uint32_t value);
void emit_store_data_reg(Context& ctx, const DataVariable& data,
                         std::uint32_t offset, Reg source);
void emit_member_array_slot_address(Context& ctx, const ArrayRef& array,
                                    Reg target);
void emit_array_block(Context& ctx, const ArrayRef& array, Reg target);
void emit_array_slot_address(Context& ctx, const ArrayRef& array,
                             Reg target);
void emit_array_store_block(Context& ctx, const ArrayRef& array, Reg source);
void emit_array_owned_load(Context& ctx, const ArrayRef& array, Reg target);
void emit_array_owned_set(Context& ctx, const ArrayRef& array,
                          std::uint32_t value);
void emit_array_reset_empty(Context& ctx, const ArrayRef& array);
// 把 econst 中的默认空数组头 {nDims=1, dim[0]=0} 地址写入 target
// （方法内复用同一符号）。用于清除数组、以及省略/显式空的可空数组实参：
// ECL/EPK 被调方按非空空数组块编译，传 NULL 会被解引用。
void emit_empty_array_constant(Context& ctx, Reg target);
common::Status emit_destroy_indirect_array_elements_from(
    Context& ctx, const StructLayout* element_struct,
    const ClassLayout* element_class, Reg block_reg, Reg from_reg);
common::Status emit_clone_struct_element_eax(Context& ctx,
                                             const StructLayout& element);
common::Status emit_clone_class_element_eax(Context& ctx,
                                            const ClassLayout& element);
common::Status emit_destroy_struct_element_block(Context& ctx,
                                                 const StructLayout& element,
                                                 Reg block_reg);
common::Status emit_destroy_class_element_block(Context& ctx,
                                                const ClassLayout& element,
                                                Reg block_reg);
common::Status emit_release_temp_struct_roots(Context& ctx, std::size_t keep,
                                              std::uint32_t extra_slots = 0);
common::Status emit_clone_array_block_eax(
    Context& ctx, std::uint32_t element_size, ValueType element_type,
    const StructLayout* element_struct = nullptr,
    const ClassLayout* element_class = nullptr);
common::Status emit_free_array_block(Context& ctx, Reg block_reg,
                                     ValueType element_type,
                                     std::uint32_t element_size,
                                     const StructLayout* element_struct = nullptr,
                                     const ClassLayout* element_class = nullptr,
                                     bool safe_elements = false);
void emit_free_array_elements_from(Context& ctx, Reg block_reg, Reg from_reg,
                                   bool safe_text = false);
common::Status emit_release_owned_with_elements(Context& ctx,
                                                const ArrayRef& array);
common::Status emit_member_array_free_block(Context& ctx,
                                            const ArrayRef& array,
                                            bool free_elements);
// R15-1/R17-6：该文本数组是否“曾作为实参传给 DLL”（DLL 可改写元素槽）。
// 命中时元素释放走 safe-free：COFF 为 `_ecxx_safe_text_free`，LinkImage/EPK
// 退回宿主 `ecxx_epk_free`（`help+0x20`），两者都做进程堆门控。
bool dll_text_array_needs_safe_free(const Context& ctx, const ArrayRef& array);
bool struct_fields_have_owned_fields(const Context& ctx,
                                     const std::vector<StructField>& fields);
bool class_hierarchy_has_owned_fields(const Context& ctx,
                                      const ClassLayout& cls);
common::Status emit_owned_fields_destroy_fields(
    Context& ctx, const std::vector<StructField>& fields,
    std::int32_t offset, std::vector<std::uint32_t>& class_path,
    bool skip_support_lifecycle = false);
common::Status emit_owned_fields_clone_fields(
    Context& ctx, const std::vector<StructField>& fields,
    std::int32_t offset, std::vector<std::uint32_t>& class_path);
common::Status emit_owned_fields_destroy(
    Context& ctx, const StructLayout& layout, std::int32_t slot_disp);
common::Status emit_owned_fields_destroy_ptr(
    Context& ctx, const std::vector<StructField>& fields, Reg base_reg,
    bool skip_support_lifecycle = false);
common::Status emit_class_owned_fields_destroy(
    Context& ctx, const ClassLayout& static_cls, const VariableSlot& slot);
common::Status validate_member_arrays_copy(
    Context& ctx, const std::vector<StructField>& fields);
common::Status emit_container_construct_fields(
    Context& ctx, const std::vector<StructField>& fields);
common::Status emit_construct_indirect_array_elements(
    Context& ctx, const StructLayout* element_struct,
    const ClassLayout* element_class, std::uint32_t count,
    std::uint32_t data_offset);
common::Status emit_construct_indirect_array_elements_from(
    Context& ctx, const StructLayout* element_struct,
    const ClassLayout* element_class, Reg block_reg, Reg from_reg);
void emit_clear_block(Context& ctx, Reg base, std::uint32_t size);
common::Status emit_struct_defaults(Context& ctx, const StructLayout& layout,
                          Reg base);
common::Status emit_member_arrays_construct(
    Context& ctx, const std::vector<StructField>& fields,
    std::int32_t base_disp);
common::Status emit_global_struct_initializers(
    Context& ctx, const DataVariable* only = nullptr);
common::Status emit_global_initializers_in_order(Context& ctx);
common::Status emit_global_cleanup_in_order(Context& ctx);
common::Status emit_array_element_address(Context& ctx,
                                          const ast::Expr& expr,
                                          Reg target);
// 调用方已解析数组根时复用，避免再次 array_ref_for_index（含下标链解析）。
common::Status emit_array_element_address(Context& ctx,
                                          const ast::Expr& expr,
                                          Reg target, const ArrayRef& array);
void emit_array_element_load(Context& ctx, const ArrayRef& array,
                             Reg address);
void emit_array_element_store_int(Context& ctx, const ArrayRef& array,
                                  Reg address);
common::Status emit_byteset_element_address(Context& ctx,
                                            const ast::Expr& expr,
                                            Reg target);
common::Status emit_byteset_length(Context& ctx, const ast::Range& args);
common::Status emit_lvalue_address(Context& ctx, ast::ExprId id, Reg target);
common::Result<MemberPath> resolve_member_path(Context& ctx, ast::ExprId id,
                                               std::uint32_t depth);
common::Status emit_storage_address(Context& ctx, ast::ExprId id,
                                    Reg target, std::uint32_t depth);
void emit_array_data_address(Context& ctx, const ArrayRef& array,
                             Reg target);
common::Result<bool> expression_is_array_variable(Context& ctx,
                                                  const ast::Expr& expr);
// B100-T9：ECL 的 bit16 “接收变量/数组地址”形参接受根节点为数值算术
// `＋/－/×/÷` 或一元 `－` 的非左值表达式（bind 已按 numeric_temp_expression
// 放行）。codegen 侧把结果物化到 8B 双精度临时栈槽。仅对 Binary/Unary
// 且静态结果类型为数值的表达式返回 true。
bool is_temp_lvalue_numeric_expr(Context& ctx, ast::ExprId id,
                                 ValueType* out_type);
void emit_binary_data_pointer(Context& ctx, Reg reg);
common::Status emit_variable_address_call(Context& ctx,
                                          const ast::Range& args,
                                          bool data_address);
common::Status emit_byteset_literal(Context& ctx, const ast::Expr& expr);
bool is_byteset_context_value(Context& ctx, ast::ExprId id);
// B101 项 5：通用型/省略形参里的数值字面量数组（Int/Double 元素，含 `{}`）
// 按 ECL 编组为字节集常量（dt=0x80000005），数据 = 元素按自然宽度
// （0..255→1B、int32 内其余→4B、其它→8B）拼接，无数组计数头。
bool is_generic_numeric_array_literal(const Context& ctx, ast::ExprId id);
common::Status emit_generic_numeric_array_block(Context& ctx,
                                                const ast::Expr& expr);
// B100-R8 Q5/项2：非空整数字面量数组（`{1}`/`{1,2}`）是 ECL 的字节集常量
// 锚点。`＋` 两侧都是字面量数组且至少一侧是整数锚点时按字节集拼接发射
// （ECL 实测 `b＝{1}＋{2}` → 长度 2、字节 1,2；`{1}＋{}` → 长度 1）。
bool is_integer_literal_array_anchor(const Context& ctx, ast::ExprId id);
bool literal_array_add_is_byteset(Context& ctx, ast::ExprId left,
                                  ast::ExprId right);
common::Status emit_byteset_context_value(Context& ctx, ast::ExprId id,
                                          std::uint32_t depth = 0);
common::Status emit_array_static_block(Context& ctx, const ast::Expr& expr,
                                       ValueType element_type,
                                       std::uint32_t element_size);
common::Status emit_member_array_assign(Context& ctx, ast::ExprId target_id,
                                        ast::ExprId value_id);
common::Status emit_array_variable_assign(Context& ctx, ast::ExprId target_id,
                                          ast::ExprId value_id,
                                          const ArrayRef& array);
common::Status emit_array_count(Context& ctx, const ast::Range& args);
void emit_extern_call(Context& ctx, const char* symbol);
std::uint32_t runtime_type_code(Context& ctx, std::uint32_t type_code);
bool support_element_lifecycle(Context& ctx, const StructLayout& layout,
                               bool construct, ast::Ref& ref);
common::Status emit_support_lifecycle_call(Context& ctx,
                                           const StructLayout& layout,
                                           Reg block, bool construct);
// N7（docs/reference/n6-n7-ownership-plan.md §1.4 方案 A）：元素型支持库
// 对象且带析构命令时，块内拥有型字段（text/数组等）的所有权归库析构
// 命令；ECL 静态 OBJ 只发 `dtor → MFree(块)`，不逐字段释放。
bool support_element_owns_fields(const StructLayout& layout);
// 方案 A 守卫：命中 support_element_owns_fields 且布局含 ecxx 自己分配的
// Variant/对象元素字段（0x00010030/0x00010031）时返回失败——这些块库
// 析构命令未必认识，跳过释放会泄漏或由库误释放。非命中布局返回 ok。
common::Status validate_support_element_owned_fields(
    const StructLayout& layout);
// 按布局析构拥有型字段（ebx 保存/恢复，base_reg 为块指针）。
// 命中 support_element_owns_fields 且 !skip_support_lifecycle 时直接返回：
// 字段交给库析构命令；EPK 丢弃路径（skip=true）仍逐字段释放宿主副本。
common::Status emit_struct_destroy_for_layout(Context& ctx,
                                              const StructLayout& layout,
                                              Reg base_reg,
                                              bool skip_support_lifecycle);
// 元素型支持库对象的按值克隆计划（ECL 语义，
// docs/reference/clone-ownership-probe.md §0 A1/A4/A7、§4.1）：
//   value=true  → 必须用 bit7 复制命令（MMalloc 新块 + 清零 + 复制命令），
//                 禁止复制原始元素块（否则内部句柄被两个块共享、析构两次）；
//   value=false → 该布局没有构造/析构命令，保持既有整块拷贝 + 逐字段深拷贝；
//   返回失败    → 类型带 ctor/dtor 但缺 bit7 复制命令：明确拒绝，不做原始块
//                 拷贝，也不静默共享句柄。
common::Result<bool> support_element_clone_plan(const StructLayout& layout);
// 发射 bit7 复制命令：argc=2，args[0]={lo=dst_block,hi=0,dt=类型码}、
// args[1]={lo=src_block,hi=0,dt=类型码}（ECL P1/P6 OBJ 实测）。
common::Status emit_support_copy_call(Context& ctx, const StructLayout& layout,
                                      Reg dst_block, Reg src_block);
void emit_variant_init_eax(Context& ctx);
void emit_variant_copy_new_from(Context& ctx, Reg src);
void emit_variant_clear_free(Context& ctx, Reg block);
// 内建 `对象`（0x00010030）：4B 槽 → 独立 8B 块。
//   init：MMalloc(8) + 清零，eax = 块指针（空对象是清零块，非 NULL）。
//   copy_new_from(src)：eax = 新 8B 块，ObjCopy(新, src)（AddRef；src=0
//       时返回清零空块）。
//   clear_free(block)：ObjClear(block) + MFree(block)（block=0 安全跳过）。
void emit_object_init_eax(Context& ctx);
void emit_object_copy_new_from(Context& ctx, Reg src);
void emit_object_clear_free(Context& ctx, Reg block);
common::Status emit_object_assign(Context& ctx, ast::ExprId target_id,
                                  ast::ExprId value_id);
// 从 from_reg 起的对象数组元素：逐元素 ObjClear + MFree。
void emit_object_array_elements_from(Context& ctx, Reg block_reg,
                                     Reg from_reg);
// 为本批（§2）重定义数组新增的对象元素槽 [from_reg, 元素总数) 各分配一个
// 独立 8B 清零块并写入槽（ECL objarr_redim OBJ）。
void emit_object_init_array_elements_from(Context& ctx, Reg block_reg,
                                          Reg from_reg);
common::Status emit_variant_assign(Context& ctx, ast::ExprId target_id,
                                   ast::ExprId value_id);
void emit_variant_array_elements_from(Context& ctx, Reg block_reg,
                                      Reg from_reg);
// 为 `重定义数组` 新增的变体型元素槽 [from_reg, 元素总数) 各分配一个独立
// 16B VARIANT 块（清零 + vt=VT_I4），写入槽内（ECL pA2 OBJ 实测：新增元素
// 默认是有效空变体而不是 NULL）。
void emit_variant_init_array_elements_from(Context& ctx, Reg block_reg,
                                           Reg from_reg);
// sub_index = MReadProperty 的第 4 个参数：-1 = 整体属性；>=0 = 元素型
// 支持库对象的子元素（0 基下标，ECL OBJ：字体字号=5、字体名称=6）。
common::Status emit_control_property_read(
    Context& ctx, const ControlPropertyAccess& access,
    std::int32_t sub_index = -1);
common::Status emit_control_property_write_prepared(
    Context& ctx, const ControlPropertyAccess& access, ValueType source,
    TextOwner source_owner, bool source_is_all = false,
    std::uint32_t source_type_code = 0);
common::Status emit_control_property_write(
    Context& ctx, const ControlPropertyAccess& access,
    ast::ExprId value_id);
common::Status emit_nested_property_field_read(
    Context& ctx, const NestedPropertyField& nested);
common::Status emit_nested_property_field_write(
    Context& ctx, const NestedPropertyField& nested, ast::ExprId value_id);
void emit_empty_array_access_error(Context& ctx);
common::Status emit_end_statement(Context& ctx, const ast::Range& args);
void emit_heap_call(Context& ctx, const char* symbol);
void emit_text_free_eax(Context& ctx);
// R15-1/R17-6：安全文本释放 `_ecxx_safe_text_free(eax)`（NULL/外部/静态/
// 已释放跳过；本进程堆块交给 _krnl_MFree）。COFF/exe 生成 HeapValidate
// helper；LinkImage/EPK 回退为 epk-aware free（宿主侧有同样的进程堆门控）。
void emit_safe_text_free_eax(Context& ctx);
// B100-R8 Q1：字节集槽的同口径安全释放（`强制交换变量` 后槽可能是非堆值）。
// 与文本共用 `_ecxx_safe_text_free` helper（同样只对进程堆块 MFree）。
void emit_safe_bin_free_eax(Context& ctx);
void ensure_safe_text_free_helper(Context& ctx);
void emit_safe_text_free_helper_body(Context& ctx);
void emit_bin_free_eax(Context& ctx);
// B101：元素槽被 `强制交换变量` 原样写成整数/异型指针后，析构结构/类元素
// 前先用 HeapValidate 门控（eax = 非空元素指针）。有效时 eax 恢复为原指针
// 并继续；无效（非本进程堆块）时跳到 invalid_label。保留 ecx/edx，栈平衡。
// LinkImage 的 help 向量没有 HeapValidate，退回“不门控”（保持旧行为）。
void emit_heap_valid_gate_eax(Context& ctx, LabelId invalid_label);

// ---------- C9-5：通用型（ALL）运行期类型码 ----------
//
// ECL 1.2.5.7 实测（docs/reference/generic-runtime-type-plan.md §4）：
//   ALL 值 = {lo=EAX, hi=EDX, dt=ECX}；
//   文本消费点：`cmp ecx,0x80000004; je ok; MReportError(5, methodTag,
//     offset)`，随后按 EAX 文本指针使用/接管；
//   数值消费点：按 0x80000101/201/301/401/501/601 分派，未知 dt →
//     `MReportError(2, methodTag, offset)`；
//   语句丢弃：dt ∈ {文本, 字节集} 且 EAX≠0 → MFree(EAX)。
// 静态类型码 → 运行期 dt（0 表示“表达式本身是 ALL，原样转发”）。
std::uint32_t all_dt_for_type_code(std::uint32_t type_code);
// 发射 `MReportError(error_code, method.tag, ecode_offset)`（cdecl 3 参；
// 参数顺序按 R9-2 ECL OBJ：push offset; push tag; push code）。
void emit_all_report_error(Context& ctx, std::uint32_t error_code);
// T41：普通 `通用型` 按 ECL 简单模型——定义方 0B 占位 + 12B 读、调用方
// 按实参自然宽度压栈、无信任掩码/无 sanitize。被调方读取的 hi/dt 就是
// 相邻实参/调用方栈残留（ECL 自身行为），不再做归一。
// 文本消费：校验 ECX==0x80000004；失败报错误码 5 并把 EAX 替换为空文本
// 指针，避免把非文本值当指针解引用（ECL 弹框后 ecxx 安全继续）。
// 另：非 0 但 <0x10000 的 lo 同样按非法指针走空文本（Win32 低 64KB 恒未映射）。
void emit_all_check_text(Context& ctx);
// 字节集消费：校验 ECX==0x80000005；失败报错误码 5（ECL p29 OBJ：
// `cmp ecx,0x80000005; je ok; push off; push tag; push 5; MReportError`）
// 并把 EAX 替换为空字节集 econst 块，避免把非法 lo 当块指针解引用/释放。
void emit_all_check_bin(Context& ctx);
// 逻辑型消费（`选择`/`多项选择` 的 Bool 结果 + ALL 分支，ECL p12 OBJ）：
// 校验 ECX==0x80000002，失败报错误码 5；EAX 已是 0/1，不做数值转换。
void emit_all_check_bool(Context& ctx);
// 日期时间型消费（`选择`/`多项选择` 的 Date 结果 + ALL 分支，ECL p13 OBJ）：
// 校验 ECX==0x80000003，失败报错误码 5；值保持 EDX:EAX 8B 位模式，不做
// x87 转换（Date 与 Double 共用 8B OLE 双精度，但静态类型身份不同）。
void emit_all_check_date(Context& ctx);
// 字节集消费点统一入口：入参 {lo=EAX,hi=EDX,dt=ECX}，先 emit_all_check_bin，
// 再把 ctx.expr_bin_owner 置为 Owned（ALL 值拥有临时块）/ Borrowed（借用），
// 并清除 expr_all_valid/expr_all_owned。错误路径指向 econst 空块，MFree
// 常量守卫会跳过，因此 owner=Owned 也不会双重释放。
void emit_all_as_byteset(Context& ctx);
// 数值/逻辑消费：按 dt 分派并把值规范化为 target 表示
//   Int/Bool/Byte/Short → EAX；Long → EDX:EAX；Float → EAX 原始位；
//   Double → ST0。未知 dt 报错误码 2 并置零值。
void emit_all_to_scalar(Context& ctx, ValueType target);
// 语句丢弃：dt ∈ {文本, 字节集} 且 EAX≠0 → _krnl_MFree(EAX)。
void emit_all_release_if_owned(Context& ctx);
// 批 68：方法体（任意嵌套）是否含 krnln `置入代码`（命令 656）。
bool method_has_inline_machine_code(const ast::Program& program,
                                    const ast::Method& method);
// 方法是否声明了任意 `通用型` 形参（普通或参考）。
bool method_has_all_param(const ast::Program& program,
                          const ast::Method& method);

// 批 68：把实参表达式装箱成 12B MDATA {lo=EAX, hi=EDX, dt=ECX}。
//   * 表达式本身是 ALL（expr_all_valid）→ 原样返回三寄存器；
//   * 具体标量/文本/字节集/双精度/日期/长整数 → 按解引用值成型，dt 取
//     expression_type_code（all_dt_for_type_code）；
//   * Variant/Object/结构/类/组件型 → 保持既有兼容：lo=EAX、hi=0、dt=0
//     （ECL MDATA 语义未取证；不猜 dt，也不报错打断既有模块代码）。
// 不修改 ctx 的 expr_owner/expr_bin_owner（调用点据此登记调用后释放）。
common::Status emit_box_all_argument(Context& ctx, ast::ExprId id);
common::Status emit_release_owned(Context& ctx, const ArrayRef& array);
common::Status emit_redefine_array(Context& ctx, const ast::Range& args);
common::Status emit_component_source_pair(Context& ctx, ast::ExprId id,
                                          std::uint32_t expected_code);
common::Status emit_append_element(Context& ctx, const ast::Range& args);
common::Status emit_clear_array(Context& ctx, const ast::Range& args);
common::Status emit_copy_array(Context& ctx, const ast::Range& args);
common::Status emit_array_ubound(Context& ctx, const ast::Range& args);
void emit_operand_as_double(Context& ctx, ast::ExprId id,
                            ValueType type);
void emit_int_binary_top(Context& ctx, std::uint16_t op);
void emit_double_binary_top(Context& ctx, std::uint16_t op);
common::Status emit_binary_op(Context& ctx, std::uint16_t op,
                              ast::ExprId left, ast::ExprId right);
common::Status emit_unary_op(Context& ctx, std::uint16_t op,
                             ast::ExprId operand);
common::Status emit_gbk_text_constant(Context& ctx, std::string_view utf8);
common::Status emit_empty_text_pointer(Context& ctx);
// 空字节集 econst 指针（{ref=1, size=0} 8B 块）。库实参对 NULL 返回的
// 字节集做空块归一化（ECL 实测）。
common::Status emit_empty_bin_pointer(Context& ctx);
common::Status emit_text_literal(Context& ctx, const ast::Expr& expr);
common::Status emit_text_element_pointer(Context& ctx,
                                         const ast::Expr& expr);
void emit_text_concat_helper(Context& ctx);
void emit_text_copy_helper(Context& ctx);
void emit_bin_copy_helper(Context& ctx);
void ensure_text_helper(Context& ctx);
void emit_text_deep_copy_eax(Context& ctx);
void ensure_bin_copy_helper(Context& ctx);
void emit_bin_deep_copy_eax(Context& ctx);
void ensure_bin_concat_helper(Context& ctx);
void emit_bin_concat_helper(Context& ctx);
void emit_bin_cmp_helper(Context& ctx);
common::Status emit_binary_operand(Context& ctx, ast::ExprId id);
void emit_text_cmp_helper(Context& ctx);
void emit_text_prefix_helper(Context& ctx);
SupportObjectKind support_object_kind(Context& ctx, std::uint32_t type_code);
// 用户方法返回组件型支持库对象（ECL OBJ 实测 ABI：EDX:EAX = {obj,unit}，
// 无隐藏返回槽、普通 ret N、不 clone/不转移）。不含结构/类，也不含
// krnln 窗口单元（high=1：窗口/控件，本批无 ECL OBJ）。
bool type_is_support_component(Context& ctx, std::uint32_t type_code);
bool method_returns_support_component(Context& ctx);
const libmeta::DataTypeElementInfo* support_enum_element(
    Context& ctx, std::uint32_t type_code, std::uint32_t tag);
void ensure_receiver_type_cache(Context& ctx);
common::Status emit_library_call(Context& ctx, const ast::Ref& ref,
                                 const ast::Range& raw_args, bool need_value,
                                 ValueType* result_type,
                                 ast::ExprId receiver = 0,
                                 std::uint32_t extra_index = 0,
                                 bool capture_unit_result = false);
// B98 方案 B：发射一个待处理的语句型实参闭包体（主 `ret` 之后调用），
// 绑定 body 标签并按表达式实际类型写回 EAX/EDX/ECX，最后回填 code 地址。
common::Status emit_statement_closure_body(Context& ctx,
                                           PendingStatementClosure& pending);
// 求值窗口单元返回值命令（取标记组件/取事件组件/取所找到组件），后置
// eax=obj / edx=unit。expected != 0 时运行期检查 ecx==expected，否则
// MReportError(5, methodTag, offset)（ECL OBJ：组件型方法直接转发 EDX:EAX，
// 类型检查在被调方内完成；tmp/r22-r2/win-ret_ecl.dis 0x19c-0x20b）。
common::Status emit_unit_result_value(Context& ctx, const ast::Expr& call,
                                      std::uint32_t expected);
common::Status emit_dll_call(Context& ctx, const ast::Ref& ref,
                             const ast::Range& args, bool need_value,
                             ValueType* result_type);
ast::Range call_argument_range(const Context& ctx, const ast::Range& args,
                               ast::ExprId receiver, std::uint32_t extra_index);
bool is_empty_literal(const Context& ctx, ast::ExprId id);
common::Status emit_user_call_impl(
    Context& ctx, const ast::Ref& ref, bool as_statement, ast::Range args,
    ast::ExprId receiver, ValueType* result_type,
    const UserMethodTarget* explicit_target,
    const ExternalEpkDispatch* epk_dispatch);
common::Status emit_user_call(Context& ctx, const ast::Ref& ref,
                              bool as_statement, ast::Range args,
                              ast::ExprId receiver,
                              ValueType* result_type = nullptr);
common::Status emit_epk_dispatch_call(
    Context& ctx, const ast::Ref& ref, const ExternalEpkDispatch& dispatch,
    bool as_statement, ast::Range args, ast::ExprId receiver,
    ValueType* result_type);
common::Status emit_variadic_inline(Context& ctx, std::uint16_t op,
                                    const ast::Range& kids);
common::Status emit_inline_numeric_text(Context& ctx, const ast::Range& args,
                                        std::uint32_t base,
                                        std::size_t max_digits,
                                        const char* command);
common::Status emit_inline_app_name(Context& ctx, const ast::Range& args);
common::Status emit_inline_is_missing(Context& ctx, const ast::Range& args);
common::Status emit_remove_element(Context& ctx, const ast::Range& args);
common::Status emit_insert_element(Context& ctx, const ast::Range& args);
common::Status emit_inline_machine_code(Context& ctx,
                                        const ast::Range& args);
common::Status emit_select_expr(Context& ctx, const ast::Expr& expr);
common::Status emit_choose_expr(Context& ctx, const ast::Expr& expr);
common::Status emit_call_expr(Context& ctx, const ast::Expr& expr);
common::Status emit_member_address(Context& ctx, const ast::Expr& expr,
                                   Reg target, std::uint32_t depth);
common::Status emit_struct_address(Context& ctx, ast::ExprId id, Reg target,
                                   std::uint32_t depth);
void emit_struct_copy(Context& ctx, std::uint32_t size);
common::Status emit_expr(Context& ctx, ast::ExprId id, std::uint32_t depth);
common::Status emit_block(Context& ctx, const ast::Stmt& block,
                          std::uint32_t depth);
common::Status emit_class_free_owned_block(Context& ctx,
                                           const ClassLayout& static_cls);
// class-model 2a：以 ebx = 已清零对象块，写 +0 运行期类编号、构造成员
// （含嵌套结构/成员数组），再按 root → self 调用 `_初始化` 链。
common::Status emit_class_object_construct_fields(Context& ctx,
                                                  const ClassLayout& element);
common::Status emit_class_lifecycle_call(Context& ctx, std::uint32_t method_tag,
                                         const VariableSlot& slot,
                                         bool constructor);
common::Status emit_class_lifecycle_call_ptr(Context& ctx,
                                             std::uint32_t method_tag,
                                             Reg ptr_reg, bool constructor);
// CLASS-MODEL 2b-1：运行期类身份判定。reg 内是对象块 `+0` 的值：
//   class_model_vtable=false → 与 runtime_id 立即数比较；
//   true → 与 vtable 数据符号地址比较（DIR32 重定位）。
void emit_class_identity_cmp(Context& ctx, Reg reg, const ClassLayout& cls);
common::Status emit_default_return(Context& ctx);
inline std::optional<std::uint32_t> help_offset_for_symbol(std::string_view symbol) {
    for (const HelpSlotEntry& entry : kHelpSlots) {
        if (symbol == entry.symbol) return entry.help_offset;
    }
    return std::nullopt;
}

// `__ecxx_help_0xNN`（NN 为两位十六进制数字，小写）。
inline std::string help_symbol_for_offset(std::uint32_t help_offset) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string symbol = kLinkImageHelpSymbolPrefix;
    symbol.push_back(kHex[(help_offset >> 4) & 0xFu]);
    symbol.push_back(kHex[help_offset & 0xFu]);
    return symbol;
}

// MDATA_INF / 参数数据类型码（krnln-abi §3）。
inline bool is_integer_parameter(std::uint32_t type) noexcept {
    return type == kDtByte || type == kDtShort || type == kDtInt ||
           type == kDtBool;
}

inline bool find_file_inline_enabled(std::uint32_t method_tag) {
    const char* raw = std::getenv("ECXX_FIND_FILE_INLINE");
    if (raw != nullptr && std::string_view(raw) == "0") return false;
    const char* only = std::getenv("ECXX_FIND_FILE_TAG");
    if (only != nullptr && *only != '\0') {
        char* end = nullptr;
        const unsigned long parsed = std::strtoul(only, &end, 0);
        if (end != only) {
            return method_tag == static_cast<std::uint32_t>(parsed);
        }
    }
    return true;
}
inline bool core_array_command_manages_block(std::uint32_t tag) noexcept {
    switch (tag) {
        case kCommandRedefineArray:
        case kCommandCopyArray:
        case kCommandAppendElement:
        case kCommandInsertElement:
        case kCommandRemoveElement:
        case kCommandClearArray:
        case kCommandSortArray:
        case kCommandZeroArray:
            return true;
        default:
            return false;
    }
}

// W20c4：字节集。取字节集长度内联读 +4。`字节集到文本` 在 ECL 5.7 的
// krnln 中没有同名命令，parse_txt/t2e 都把它落成“UTF8到文本(681)”，
// txt/.e 两条通路统一走该库命令（B1：不再内联 GBK 原样拷贝）。
inline std::uint32_t align4(std::uint32_t value) noexcept {
    return (value + 3u) & ~3u;
}

// W20c3：声明是否为动态数组（任一维长为 0；dims==0 表示“数组”标志但
// 未给出维长，同样按动态处理）。静态局部数组据此决定是否放 .data。
inline bool array_decl_is_dynamic(const ast::Program& program,
                           const ast::VarDecl& decl) {
    if (decl.dims == 0) return true;
    if (decl.dim_lens.begin + decl.dim_lens.count >
        program.arena.dim_lens.size()) {
        return false;
    }
    for (std::uint32_t d = 0; d < decl.dims; ++d) {
        if (program.arena.dim_lens[decl.dim_lens.begin + d] == 0) {
            return true;
        }
    }
    return false;
}

inline std::string statement_error(const ast::Stmt& stmt) {
    return std::string("codegen not implemented for statement ") +
           ast::stmt_kind_name(stmt.kind);
}

inline std::string expression_error(const ast::Expr& expr) {
    return std::string("codegen not implemented for expression ") +
           ast::expr_kind_name(expr.kind);
}

inline const ast::ConstDecl* find_const_decl(const ast::Program& program,
                                      std::uint32_t tag) {
    for (const ast::ConstDecl& decl : program.consts) {
        if (decl.tag == tag) return &decl;
    }
    return nullptr;
}

// 常量数值折叠：规则在 `ast/fold.h`（bind 共用）；这里只提供 codegen 的
// 常量声明解析（按 TAG 线性查找）。
inline std::optional<double> fold_const_number(const ast::Program& program,
                                               ast::ExprId id,
                                               std::uint32_t depth = 0) {
    const auto resolve_const =
        [&program](std::uint32_t tag) -> const ast::ConstDecl* {
        return find_const_decl(program, tag);
    };
    return ast::fold_const_number(program, id, resolve_const, depth);
}

inline bool expr_type_ready(const Context& ctx, ast::ExprId id) {
    return id < ctx.workspace->expr_stamp.size() &&
           ctx.workspace->expr_stamp[id] == ctx.workspace->generation;
}

// W20c1b：结构参数根寻址。参数槽内存“调用方 4B 槽地址”，槽内是结构块
// 指针；取块首需二次解引用。返回 true 表示已把块首写入 reg（调用方按
// reg+offset 寻址）；false 表示根是 4B 指针槽（局部结构），
// 块首 = [ebp+slot.disp]。
inline bool emit_struct_param_base(Context& ctx, const VariableSlot& slot, Reg reg) {
    if (!slot.is_struct_param) return false;
    ctx.emitter.mov_r32_mem(reg, mem(Reg::ebp, slot.disp));
    ctx.emitter.mov_r32_mem(reg, mem(reg));
    return true;
}

inline std::uint16_t op_of(const ast::Program& program, const ast::Expr& expr) {
    if (expr.u16a != 0) return expr.u16a;
    const ast::Ref* ref = ast::ref_at(program, expr.ref);
    return ref == nullptr ? 0 : static_cast<std::uint16_t>(ref->tag);
}

inline const DataVariable* find_data(const Context& ctx, std::uint32_t tag) {
    return ctx.data_layout.find(tag);
}

// 静态块/文本常量符号的唯一定位串：全量发射按发射序号，单方法入口按 TAG。
inline std::string symbol_scope_id(const Context& ctx) {
    return std::to_string(ctx.symbol_scope != 0 ? ctx.symbol_scope
                                                : ctx.method.tag);
}

// ---------- W18：krnln 静态命令解析 ----------

// W17 已内联的算术/比较/逻辑/位运算命令序号（reserved 1..56）。
inline bool is_inline_operator(std::uint32_t tag) noexcept {
    switch (tag) {
        case 15: case 16: case 17: case 18: case 19: case 20: case 21:
        case 38: case 39: case 40: case 41: case 42: case 43:
        case 45: case 46: case 47:
        case 49: case 50: case 51:
            return true;
        default:
            return false;
    }
}

// 可多实参（n 元）折叠的内联运算符。`.e` 字节码在实参数不等于 2 时
// 会把 `相加/相减/...` 保留为 CallExpr（parse_e 只在 1/2 元时折成
// Unary/Binary），codegen 需按 txt 路径的左结合语义逐项折叠。
inline bool is_foldable_inline_operator(std::uint32_t tag) noexcept {
    switch (tag) {
        case 15: case 16: case 18: case 19: case 20:
        case 45: case 46:  // 且/或：.ec 常保留 3+ 实参链
        case 49: case 50: case 51:
            return true;
        default:
            return false;
    }
}

inline bool is_binary_type_code(std::uint32_t type_code) noexcept {
    return type_code == kDtBin;
}

// krnln-abi §5.1 的静态符号规则在实践中还有大小写差异：
// 小写 egName 大多把首字母大写（chr→Chr、str→Str），console 原语
// （fputs/fgets/pstr/pbin/p2int/p2float/p2double）保持全小写；
// 另有少量缩写/历史拼写。这里只固化这些命名规律，不复制命令表；
// 历史别名（§5.3）属于 spec，W18 首版不做。
inline const VariableSlot* find_slot(const Context& ctx, std::uint32_t tag) {
    const auto found = ctx.slot_by_tag.find(tag);
    if (found != ctx.slot_by_tag.end()) {
        return &ctx.layout.variables[found->second];
    }
    // C24-6：发布期常量死分支内的引用（运行期不可达）不构造/不占栈帧；
    // 仍提供槽形状让 codegen 完成死分支发射。
    const auto dead = ctx.dead_slots.find(tag);
    return dead == ctx.dead_slots.end() ? nullptr : &dead->second;
}

// W20c2a：当前类方法里按成员 TAG 找隐式 self 字段；非类方法返回 nullptr。
inline const StructField* find_self_field(const Context& ctx, std::uint32_t tag) {
    if (ctx.current_class == nullptr) return nullptr;
    return ctx.current_class->field_by_tag(tag);
}

// B143：0x500 符号名变量占位接收者（RefKind::Variable、名字来自 0x500
// 符号段、声明表/数据区/self 字段里都查不到 TAG）。上海/舟山大样本的
// `全局_Dic_自动确认.Exists(...)` / `委托单协议.取委托协议内容(...)` 是
// 容器字节码里已删除全局变量的陈旧引用；ECL 动态编译产物对这类调用不
// 发射机器码（ECL exe 实测该窗口方法体内无对应 call，见任务报告），这里
// 按占位值发射，绝不伪造对某个类实现的调用。
inline bool symbol_placeholder_receiver_expr(const Context& ctx,
                                             ast::ExprId id) {
    if (id == 0) return false;
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr || expr->kind != ast::ExprKind::RefExpr) return false;
    const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
    if (ref == nullptr || ref->kind != ast::RefKind::Variable) return false;
    if (ref->symbol_named == 0 || ref->name == 0 || ref->tag == 0) return false;
    if (find_slot(ctx, ref->tag) != nullptr) return false;
    if (find_data(ctx, ref->tag) != nullptr) return false;
    if (find_self_field(ctx, ref->tag) != nullptr) return false;
    return true;
}

// 未回绑的 0x500 模块调用且接收者是符号名占位变量：只有接收者静态类型
// 无法确定时才按占位处理；真实未知接收者（symbol_named=0）仍走硬错误。
inline bool symbol_placeholder_module_call(const Context& ctx,
                                           const ast::Ref& ref,
                                           ast::ExprId receiver) {
    return ref.kind == ast::RefKind::Module && ref.symbol_named != 0 &&
           ref.name != 0 && receiver != 0 &&
           symbol_placeholder_receiver_expr(ctx, receiver);
}

// 占位模块调用的表达式静态类型：同名候选返回类型一致时采用它，否则沿用
// 整数（与 T9 私有旧 TAG 降级一致）。返回值只用于类型推断/临时代码形态。
inline ValueType symbol_placeholder_module_return_type(const Context& ctx,
                                                       const ast::Ref& ref) {
    std::uint32_t ret = 0;
    bool any = false;
    for (const ast::Method& method : ctx.program.methods) {
        if (method.name != ref.name) continue;
        const std::uint32_t code = method.ret_type & ~0x20000000u;
        if (code == 0) continue;
        if (!any) {
            ret = code;
            any = true;
        } else if (code != ret) {
            return ValueType::Int;
        }
    }
    return any ? value_type_from_code(ret) : ValueType::Int;
}

// W20c2b：类生命周期/动态派发辅助。定义见文件后部（emit_user_call 之前
// 已有声明）。
inline const ClassLayout* class_base_layout(const Context& ctx,
                                     const ClassLayout& cls) {
    if (cls.base_type_code == 0 || cls.base_type_code == 0xFFFFFFFFu) {
        return nullptr;
    }
    return ctx.data_layout.find_class(cls.base_type_code);
}

// 继承链 root → self（构造顺序）。
inline bool class_hierarchy_has_dtor(const Context& ctx, const ClassLayout& cls) {
    for (const ClassLayout* item : class_dtor_lineage(ctx, cls)) {
        if (item->dtor_tag != 0) return true;
    }
    return false;
}

inline ValueType type_of(Context& ctx, ast::ExprId id) {
    if (id != 0 && id < ctx.workspace->expr_types.size() &&
        expr_type_ready(ctx, id)) {
        return ctx.workspace->expr_types[id];
    }
    return ValueType::Int;
}

// ---------- 条件/布尔 ----------

inline void emit_bool_from_condition(Context& ctx, Condition condition) {
    const LabelId true_label = ctx.emitter.create_label();
    const LabelId done = ctx.emitter.create_label();
    ctx.emitter.mov_r32_imm32(Reg::eax, 0);
    ctx.emitter.jcc_label(condition, true_label);
    ctx.emitter.jmp_label(done);
    ctx.emitter.bind_label(true_label);
    ctx.emitter.mov_r32_imm32(Reg::eax, 1);
    ctx.emitter.bind_label(done);
}

inline void emit_int_to_double(Context& ctx) {
    ctx.emitter.push_r32(Reg::eax);
    ctx.emitter.fild_mem32(mem(Reg::esp));
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
}

inline void emit_double_to_int(Context& ctx) {
    // 批 67：ECL 1.2.5.7 的隐式 double→整数转换不是 `fistp DWORD`，而是
    // ecode+0 的 helper：RC=向零截断 `fistp QWORD` 得到 int64，再取 EAX
    // 低 32 位（docs/reference/batch62-numeric-semantics.md §2.6）。
    // 因此 `2^32 → 0`、`2^32+1 → 1`，越界不再产生 x87 dword 的
    // `0x80000000`。与 emit_value_to_long 的 double 分支同形。
    ctx.emitter.sub_r32_imm32(Reg::esp, 16);
    ctx.emitter.fnstcw_mem16(mem(Reg::esp));  // [esp] 原控制字
    ctx.emitter.movzx_r32_m16(Reg::eax, mem(Reg::esp));
    ctx.emitter.and_r32_imm32(Reg::eax, 0xFFFFF3FFu);  // 清 RC（bit 10-11）
    ctx.emitter.or_r32_imm32(Reg::eax, 0x0C00u);       // RC=11：向零截断
    ctx.emitter.mov_m16_r16(mem(Reg::esp, 4), Reg16::ax);
    ctx.emitter.fldcw_mem16(mem(Reg::esp, 4));
    ctx.emitter.fistp_mem64(mem(Reg::esp, 8));
    ctx.emitter.fldcw_mem16(mem(Reg::esp));     // 恢复原控制字
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 8));  // 低 32 位
    ctx.emitter.add_r32_imm32(Reg::esp, 16);
}

// ---------- 小数型（float32）转换 helper ----------
// 表达式约定：Float 结果在 eax 的 4B IEEE-754 原始位；Double 结果在 st0。
// 两者不可混用，凡走 x87 的路径必须先经这些 helper 转换。

// eax 的 4B float 位 → st0（拓宽为 double）。
inline void emit_float_to_double(Context& ctx) {
    ctx.emitter.push_r32(Reg::eax);
    ctx.emitter.fld_mem32(mem(Reg::esp));
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
}

// 任意数值表达式 → st0 的 double。
inline void emit_value_to_double(Context& ctx, ValueType type) {
    if (type == ValueType::Double) return;
    if (type == ValueType::Float) {
        emit_float_to_double(ctx);
        return;
    }
    if (type == ValueType::Long) {
        // EDX:EAX 的 64 位整数 → x87 double（ECL OBJ 用 fild QWORD）。
        ctx.emitter.push_r32(Reg::edx);
        ctx.emitter.push_r32(Reg::eax);
        ctx.emitter.fild_mem64(mem(Reg::esp));
        ctx.emitter.add_r32_imm32(Reg::esp, 8);
        return;
    }
    emit_int_to_double(ctx);
}

// 任意数值表达式 → EDX:EAX 的 64 位整数（ECL 的长整数表达式约定）。
// 整数按符号扩展；double/float 用 x87 fistp QWORD 向零截断（ECL OBJ
// `id64` 实测 `a＋1` 即 double 中间值 + fistp QWORD）。
inline void emit_value_to_long(Context& ctx, ValueType type) {
    if (type == ValueType::Long) return;
    // C90-1a：语句型也是不透明 8B 值（EDX:EAX），比较/转发时原样保留，
    // 绝不能按 4B 符号扩展覆盖 EDX。
    if (type == ValueType::Statement) return;
    if (type == ValueType::Double || type == ValueType::Float) {
        emit_value_to_double(ctx, type);
        // 与 ECL OBJ 的 double→int64 helper 一致：临时把 x87 RC 置为
        // 向零截断（默认 round-to-nearest 会把 123.9 变成 124）。
        ctx.emitter.sub_r32_imm32(Reg::esp, 16);
        ctx.emitter.fnstcw_mem16(mem(Reg::esp));
        ctx.emitter.movzx_r32_m16(Reg::eax, mem(Reg::esp));
        ctx.emitter.and_r32_imm32(Reg::eax, 0xFFFFF3FFu);
        ctx.emitter.or_r32_imm32(Reg::eax, 0x0C00u);
        ctx.emitter.mov_m16_r16(mem(Reg::esp, 4), Reg16::ax);
        ctx.emitter.fldcw_mem16(mem(Reg::esp, 4));
        ctx.emitter.fistp_mem64(mem(Reg::esp, 8));
        ctx.emitter.fldcw_mem16(mem(Reg::esp));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 8));
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 12));
        ctx.emitter.add_r32_imm32(Reg::esp, 16);
        return;
    }
    // Int/Bool（以及 4B 兜底）：高 dword = eax 符号扩展。
    ctx.emitter.mov_r32_r32(Reg::edx, Reg::eax);
    ctx.emitter.sar_r32_imm8(Reg::edx, 31);
}

// C90-1a：表达式值 → 语句型（不透明 8B，EDX:EAX）。
// ECL 1.2.5.7 对标量字面量赋值只写低 dword（b83 §2.7），ecxx **不复刻**
// 该缺陷：整数/逻辑源按符号扩展写满 8B（`t = 0` 即清零两个 dword）。
// 其它类型（文本/字节集/浮点/变体/结构等）是隐式转换，明确拒绝。
inline common::Status emit_value_to_statement(Context& ctx, ValueType type) {
    if (type == ValueType::Statement) return {};
    if (type == ValueType::Int || type == ValueType::Bool) {
        ctx.emitter.mov_r32_r32(Reg::edx, Reg::eax);
        ctx.emitter.sar_r32_imm8(Reg::edx, 31);
        return {};
    }
    return common::Status::failure(
        "codegen: 语句型（条件语句型）不能从 " +
        std::string(value_type_label(type)) +
        " 隐式转换/赋值（ECL 1.2.5.7 对语句型的算术/转换语义不可依赖，"
        "不复刻）");
}

// ---------- 批 67：ECL 1.2.5.7 数值字面量按值定型 ----------
// `.e` 段 5 的数值字面量只有 `0x17 f64`，ECL 在编译期按值重新定型：
// 有限、整数值且落在 int32 范围 → Int，否则 Double。txt 路径的整数字面量
// 同样适用（>int32 → Double，按 f64 舍入，见 batch62 §2.1/§3.3）。
inline double ecl_double_from_bits(std::uint64_t bits) noexcept {
    double value = 0.0;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

inline bool ecl_int_literal_is_int(std::int64_t value) noexcept {
    return value >= -2147483648LL && value <= 2147483647LL;
}

inline bool ecl_double_literal_is_int(double value) noexcept {
    return std::isfinite(value) && std::trunc(value) == value &&
           value >= -2147483648.0 && value <= 2147483647.0;
}

// 字面量（Int/Double 位模式）归一化后的静态类型。
inline ValueType ecl_numeric_literal_type(ast::LitKind kind,
                                          std::uint64_t value) noexcept {
    if (kind == ast::LitKind::Int) {
        return ecl_int_literal_is_int(static_cast<std::int64_t>(value))
                   ? ValueType::Int
                   : ValueType::Double;
    }
    if (kind == ast::LitKind::Double) {
        return ecl_double_literal_is_int(ecl_double_from_bits(value))
                   ? ValueType::Int
                   : ValueType::Double;
    }
    if (kind == ast::LitKind::Date) return ValueType::Double;
    return ValueType::Int;
}

// eax 的 4B float 位 → eax 整数（向零截断）。
inline void emit_float_to_int(Context& ctx) {
    emit_float_to_double(ctx);
    emit_double_to_int(ctx);
}

// 任意数值表达式 → eax 的整数（向零截断）。
inline void emit_value_to_int(Context& ctx, ValueType type) {
    if (type == ValueType::Double) {
        emit_double_to_int(ctx);
        return;
    }
    if (type == ValueType::Float) {
        emit_float_to_int(ctx);
        return;
    }
    // Int/Bool 已经是整数。
}

// eax 整数 → eax 的 4B float 位（就近舍入，x87 默认控制字）。
inline void emit_int_to_float(Context& ctx) {
    ctx.emitter.push_r32(Reg::eax);
    ctx.emitter.fild_mem32(mem(Reg::esp));
    ctx.emitter.fstp_mem32(mem(Reg::esp));
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
}

// st0 的 double → eax 的 4B float 位（x87 就近舍入，ECL 1.1 实测一致）。
inline void emit_double_to_float(Context& ctx) {
    ctx.emitter.sub_r32_imm32(Reg::esp, 4);
    ctx.emitter.fstp_mem32(mem(Reg::esp));
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
}

// 任意数值表达式 → eax 的 4B float 位。
inline void emit_value_to_float(Context& ctx, ValueType type) {
    if (type == ValueType::Float) return;
    if (type == ValueType::Double) {
        emit_double_to_float(ctx);
        return;
    }
    emit_int_to_float(ctx);
}

inline void emit_normalize_bool(Context& ctx, ValueType type) {
    if (type == ValueType::Long) {
        ctx.emitter.mov_r32_r32(Reg::ecx, Reg::eax);
        ctx.emitter.or_r32_r32(Reg::ecx, Reg::edx);
        ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
        emit_bool_from_condition(ctx, Condition::ne);
        return;
    }
    if (type == ValueType::Float) emit_float_to_double(ctx);
    if (type == ValueType::Double || type == ValueType::Float) {
        ctx.emitter.sub_r32_imm32(Reg::esp, 8);
        ctx.emitter.fstp_mem64(mem(Reg::esp));
        ctx.emitter.fldz();
        ctx.emitter.fcomp_mem64(mem(Reg::esp));
        ctx.emitter.add_r32_imm32(Reg::esp, 8);
        ctx.emitter.fnstsw_ax();
        ctx.emitter.sahf();
        emit_bool_from_condition(ctx, Condition::ne);  // 0 != x
        return;
    }
    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
    emit_bool_from_condition(ctx, Condition::ne);
}

// ---------- 变量访问 ----------

// R14-2：窄整数（字节/短整数）在 ecxx 内部按 Int 建模，但槽/返回宽度
// 只有 1/2 字节。ECL 证据（docs/reference/narrow-int-expr-evidence.md
// §3.1/§3.4）：字节无符号 0..255、短整数有符号 -32768..32767；赋值、
// 传参、返回消费点均按声明类型码归一化（`and eax,0xff` / `movsx eax,ax`）。
inline bool is_byte_type_code(std::uint32_t code) noexcept {
    return (code & ~0x20000000u) == kDtByte;
}

inline bool is_short_type_code(std::uint32_t code) noexcept {
    return (code & ~0x20000000u) == kDtShort;
}

// 把 eax 中的整数按窄类型码截断/扩展；其他类型码不变。
inline void emit_normalize_narrow_int(Context& ctx, std::uint32_t type_code) {
    if (is_byte_type_code(type_code)) {
        ctx.emitter.and_r32_imm32(Reg::eax, 0xFFu);
    } else if (is_short_type_code(type_code)) {
        ctx.emitter.movsx_r32_r16(Reg::eax, Reg16::ax);
    }
}

inline bool lvalue_byte_member(const LValue& target) noexcept {
    return target.is_member && target.type_code == kDtByte;
}

inline bool lvalue_short_member(const LValue& target) noexcept {
    return target.is_member && target.type_code == kDtShort;
}

inline bool lvalue_int64_member(const LValue& target) noexcept {
    return target.is_member &&
           (target.type == ValueType::Long ||
            (target.type == ValueType::Int && target.size == 8));
}

// 把 eax 中的整数按成员槽规则写入 [base+offset]。
inline bool class_path_contains(const std::vector<std::uint32_t>& path,
                         std::uint32_t type_code) {
    for (const std::uint32_t item : path) {
        if (item == type_code) return true;
    }
    return false;
}

// 释放类字段（对象块指针）。按 +0 运行期类编号分派到实际类：先按
// 派生 → 基调用 _销毁（ECL 的 destroy 包装语义），再释放该类的文本/
// 字节集/成员数组/嵌套类字段，最后 MFree 对象块。假定 ebx = 外层容器
// 块基址，slot_offset 为类字段指针槽相对基址的偏移。
inline const char* epk_aware_free_symbol(const Context& ctx) {
    // 批 82（C82-1）：LinkImage（独立 exe）的 EPK 与消费者共用宿主
    // krnln 堆，释放直接走 help+0x20（`_krnl_MFree`）；COFF 路径才需要
    // `_ecxx_epk_free` 门控 EPK 映像内 const 指针。
    if (ctx.options.epk_dispatch == nullptr ||
        ctx.options.call_abi == CallAbi::kLinkImage) {
        return "_krnl_MFree";
    }
    return "_ecxx_epk_free";
}

// W35a：释放 eax 中的文本指针（_krnl_MFree 内部跳过 NULL/econst）。
inline TextOwner text_operand_owner(Context& ctx) { return ctx.expr_owner; }

// 内建 `对象`（ComObject）类型码；数组标志位忽略。
inline bool is_com_object_type_code(std::uint32_t code) noexcept {
    return (code & ~0x20000000u) == kDtComObject;
}

inline std::uint32_t actual_dt(ValueType type) noexcept {
    switch (type) {
        case ValueType::Bool: return kDtBool;
        case ValueType::Double: return kDtDouble;
        case ValueType::Float: return kDtFloat;
        case ValueType::Text: return kDtText;
        case ValueType::Binary: return kDtBin;
        case ValueType::Long: return kDtInt64;
        case ValueType::Statement: return kDtStatement;
        case ValueType::Variant: return kDtVariant;
        // 内建 `对象` 实参/接收者：{lo=8B 块指针, hi=0, dt=0x10030}。
        case ValueType::Object: return kDtComObject;
        default: return kDtInt;
    }
}

// ---------- 成员命令（category=-1）的接收者 MDATA ----------
//
// ECL ABI（docs/reference/krnln-abi.md §7）：成员命令的实际 argc =
// 声明参数数 + 1；args[0].m_dtDataType = 0x00010000|(类型表下标+1)，
// union 前 8B = {formID, unitID}。窗口接收者 formID=窗口对象 TAG、
// unitID=窗口自身 TAG；控件/菜单接收者 formID=所属窗口对象 TAG、
// unitID=控件/菜单 TAG。
inline bool plausible_library_type_code(std::uint32_t code) noexcept {
    const std::uint32_t high = ((code & ~0x20000000u) >> 16) & 0xFFFFu;
    const std::uint32_t low = code & 0xFFFFu;
    const bool known_library =
        (high >= 1u && high <= 0x100u) ||
        (high >= 0x4000u && high < 0x8000u);
    return known_library && low >= 1;
}

// 类型码高 16 位 → 库短名（内部模块库表优先）。调用方必须检查空串。
inline bool window_object_tag(std::uint32_t tag) noexcept {
    const std::uint32_t space = tag >> 24;
    return space == 0x52u || space == 0x06u;
}

inline bool window_unit_tag(std::uint32_t tag) noexcept {
    const std::uint32_t space = tag >> 24;
    return space == 0x16u || space == 0x26u;
}

// 控件/菜单 TAG → 类型码。窗口控件不在 AST 变量表里，但同一方法内其他
// Member 属性访问已由 CLI 写入接收者类型码；只扫描当前方法，区间语义
// 复用 ast::visit 的 kind 分派（不构造 RecursiveVisitor：它的 seen 数组
// 按整个程序大小分配，逐方法构造会退化为 O(方法数 × 节点数)）。
}  // namespace detail
}  // namespace ecxx::codegen
