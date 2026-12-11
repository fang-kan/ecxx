// ecxx — AST 方法 → x86-32 机器码（W16/W17）
//
// W16 范围：Empty / Return（整型、逻辑、空）/ Block 顺序执行。
// W17 扩展：局部变量、参数、全局/程序集成员变量、赋值/连续赋值、
// 算术、比较、逻辑与位运算；值类型 Int/Bool/Double（Double 走 x87）。
// W18 扩展：krnln 静态库命令调用（ref.lib=0/1 + reserved==0）、
// MDATA_INF 参数数组/返回槽；Text 指针与文本连接 helper。
//
// 帧布局：
//   push ebp; mov ebp,esp; sub esp,stack_size
//   局部变量 [ebp - disp]（按类型大小顺序分配，4 字节对齐）
//   参数     [ebp + 8 + disp]（调用方从右向左压栈）
//   全局变量/程序集成员通过数据区绝对地址 + 重定位访问。
//
// 空方法（无局部变量、无表达式）仍生成与 ECL
// 01_empty_a._启动子程序 相同的 17B。
//
// W19 扩展：如果/如果真/判断（含默认分支）、四种循环、跳出循环/
// 到循环尾、块内返回；循环控制变量与次数/起止步按整数消费点处理。
// CallStmt 默认走 W18 库调用；CLI 兼容选项 skip_call_statements 仍可
// 显式跳过（W16 行为保留）。数组/类成员/异常仍不实现。
//
// W20d 扩展：工程内用户方法调用（CallStmt/CallExpr，Ref.kind=Method）。
// 调用约定为 cdecl：实参从右向左压栈，调用方清栈；int/bool/text 指针 4B，
// double 8B；返回值 int/bool/text 在 eax、double 在 st0。参考/数组/结构
// 参数暂不支持；支持直接递归。
#pragma once

#include "ast/ast.h"
#include "codegen/data_layout.h"
#include "codegen/templates.h"
#include "common/result.h"
#include "window/backend.h"

#include <cstdint>
#include <array>
#include <deque>
#include <memory>
#include <string_view>
#include <unordered_map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ecxx::libmeta {
struct LibraryInfo;
}

namespace ecxx::codegen {

// 核心 codegen 只依赖平台无关的窗口描述类型；具体后端在 window/krnln。
using window::WindowVariableRef;

// W35：方法码的外部调用 ABI。
//   kCoff     —— 现有静态链接/独立 exe：`call _krnln_fn*` / `call _krnl_*`
//                / `call _ecxx_dyn_call`（COFF 重定位）。
//   kLinkImage —— ECL 普通/独立 exe 内嵌映像与 EPK：核心命令
//                `mov ebx,<命令表字节偏移>; call [help+0x0c]`，DLL 命令
//                `mov eax,<导入 index>; call [help+0x04]`，helper 一律走
//                `FF 25 <help_off>` thunk（由 link_image 追加）。
enum class CallAbi : std::uint8_t {
    kCoff = 0,
    kLinkImage = 1,
};

// LinkImage 方法码里的伪符号（由 link_image 解析成 help thunk / reloc1）。
//   __ecxx_help_0xNN      ：REL32 调用点，目标 = 追加的 `FF 25 <NN>` thunk；
//                            thunk 操作数进 code fixup 表 kind0。
//   __ecxx_reloc1_index   ：DIR32 操作数，即 `mov eax,<导入 index>` 的立即数；
//                            地址进 @reloc1 表 2，值保持导入 index 不变。
//   __ecxx_reloc1_libindex：DIR32 操作数，即 `MCallLibCmd` 的
//                            `mov eax,<库下标>` 立即数；地址进 @reloc1 表 3，
//                            EPK 载入时由 loader 按运行期库下标改写。
inline constexpr const char kLinkImageHelpSymbolPrefix[] = "__ecxx_help_0x";
inline constexpr const char kLinkImageReloc1IndexSymbol[] =
    "__ecxx_reloc1_index";
inline constexpr const char kLinkImageReloc1LibIndexSymbol[] =
    "__ecxx_reloc1_libindex";
// 批 82（C82-1）：LinkImage 消费者调用外部 EPK 方法时，`mov eax,<index>`
// 的立即数是 `import` 记录里的唯一键下标（DIR32 符号）。该操作数既不进
// code fixup，也不进 @reloc1；link_image 收集其映像内偏移写入 import 记录。
inline constexpr const char kLinkImageEpkImportIndexSymbol[] =
    "__ecxx_epk_import_index";

// G2：声明式模块（0x0D 外部易包）公开方法的运行期派发目标。
// 编译期按消费者声明桩的签名重算 `name@GUID`，运行期在已加载 EPK 的
// export 表中查找。epk_name/key_utf8 都以 GBK 写入 const 池。
struct ExternalEpkDispatch {
    std::string epk_name;              // 易包名（UTF-8）
    // 消费者 import 键 "<UPPER(EPK名)>.<方法名>@<GUID>"（UTF-8）；
    // 桩查找 export 时去掉 EPK 前缀，export 键仍是 "<方法名>@<GUID>"。
    std::string key_utf8;
    std::uint32_t consumer_tag = 0;    // 合并后的声明桩/克隆方法 TAG
    std::uint32_t consumer_index = 0xFFFFFFFFu;  // Program.methods 下标
};

// 方法栈帧中的一个局部/参数槽。
struct VariableSlot {
    std::uint32_t tag = 0;
    ValueType type = ValueType::Int;
    std::uint32_t type_code = 0;  // 原始声明类型码（W20c1 结构判定）
    std::uint32_t size = 4;
    std::int32_t disp = 0;  // [ebp + disp]

    // W20c1 阶段 3：自定义类型/结构局部变量是 4B 指针槽（ECL 实测）：
    // 方法序言 _krnl_MMalloc(struct_size) → 槽写指针 → 清零 → 递归构造；
    // 方法尾声先析构拥有型字段，再 _krnl_MFree 父块并把槽清 0。
    bool is_struct = false;
    std::uint32_t struct_size = 0;

    // W20a：定长数组。槽内仍只存 4B 块指针；块本身紧邻槽分配在
    // 同一栈帧内，布局 [u32 nDims][u32 dims...][elements]。
    //
    // W20b1：动态数组（声明维长为 0）不预分配块；槽内指针初始为 0，
    // 由重定义数组/加入成员/复制数组经 _krnl_MMalloc 在堆上分配，
    // 由清除数组/重定义数组/复制数组经 _krnl_MFree 释放。
    // array_owned_disp 是隐藏的 4B 栈槽：非 0 表示槽当前指向堆块
    // （定长数组栈内块的 owned 恒为 0，绝不被 MFree）。
    bool is_array = false;
    bool is_dynamic = false;  // W20b1：堆块，初始为空指针
    std::uint32_t array_element_count = 0;
    std::uint32_t array_data_offset = 0;  // 块首到首元素的字节偏移
    std::uint32_t array_block_size = 0;   // 含头、维长与元素
    std::int32_t array_block_disp = 0;    // 块首 [ebp + disp]
    std::int32_t array_owned_disp = 0;    // W20b1：堆块所有权标志 [ebp+disp]
    std::vector<std::uint32_t> array_dim_lens;

    // W20c2a：局部类变量。class-model 2a：槽内是 4B 堆对象块指针
    // （_krnl_MMalloc 分配，构造时清零）；对象块不再内联在栈帧内。
    // 构造/析构由方法序言/尾声自动调用 _初始化 / _销毁，退出时 MFree。
    bool is_class = false;
    std::uint32_t class_type = 0;       // 类程序集 TAG
    std::uint32_t class_block_size = 0;  // 对象块字节数（4B 对齐）

    // W20c2（本批）：类参数。ECL ABI（实测）：实参是“调用方 4B 对象指针槽
    // 地址”，槽内是对象块指针；参数槽存该地址，每次访问再解引用一次。
    // 因此参数按**引用**语义工作：被调方改成员/整值赋值都会写回调用方槽。
    // 此时 is_class 仍为 true，但 size 恒为 4（槽内不是对象块本身）。
    bool is_class_param = false;

    // W24：窗口/控件/菜单对象形参。ECL OBJ 实测 ABI：压栈 8B
    // {lo=窗口对象 TAG, hi=窗口自身/控件/菜单 TAG}；参数槽占 8B。
    bool is_object_param = false;

    // W20c3a：参考参数（flags bit1）。参数槽存 4B 指针（double 也存 4B
    // 指针，指向调用方的 8 字节数据）；读=解引用，写=写指针目标。
    bool is_reference = false;
    // 批 68：普通 `通用型`（ALL, 0x80000000）参数/局部/全局。ECL ABI 是
    // 12B MDATA {lo@+0, hi@+4, dt@+8}；`参考 通用型` 仍只占 4B 指针
    // （指向调用方 12B MDATA），由 is_reference 同时置位。读取三分量并
    // 置 ctx.expr_all_valid；写入仍被 10051 禁止。
    bool is_all = false;
    // 批 101b：ALL 形参在声明参数表中的下标（0 起；非形参 0xFFFFFFFF）。
    // 用于在读取普通 ALL 形参时查“信任掩码”位：自然宽度 present 实参
    // 送来的 hi/dt 是调用方栈残留，必须按未知处理（dt=0/hi=0）。
    std::uint32_t param_index = 0xFFFFFFFFu;
    // EPK/模块导出方法的文本形参（ECL 外部 ABI：槽内是调用方 4B 文本
    // 槽地址）。读取二次解引用；写入写回调用方槽，但不释放槽内旧值
    //（旧值归调用方所有）。
    bool text_external_slot = false;

    // W20c3b：数组参数（flags bit3）。参数槽存“调用方数组槽地址”
    // （即 4B 指针的指针），按 ECL ABI 重定义/追加可写回调用方槽。
    // array_owned_disp 是本次调用私有的“堆块由被调方分配”标志。
    bool is_array_param = false;
    // W20c3b（结构/类元素数组参数）：数组参数占 8B —— 槽地址之后紧跟
    // 隐藏的“调用方所有权标志地址”（可能为 0：数组字面量/省略实参）。
    // 被调方经该地址读取/更新调用方的 owned 标志，保证重定义/清除后
    // 调用方仍能按正确所有权析构元素并释放堆块（ECL 实测语义）。
    std::int32_t array_owner_disp = 0;

    // W20c1b：结构参数。ECL ABI（实测）：实参是“调用方 4B 槽地址”，该槽
    // 内是结构块指针；参数槽存该地址，每次访问再解引用一次得到块首。
    // 因此参数按**引用**语义工作：被调方修改结构成员/整值赋值都会写回
    // 调用方槽。此时 is_struct 仍为 true，但槽内不是块本身，size 恒为 4。
    bool is_struct_param = false;

    // 组件型支持库对象（LDT_WIN_UNIT）：8B 槽 {obj, unit}。局部/全局槽
    // 零初始化，进程不自动创建/析构对象；属性走 MRead/MWriteProperty，
    // 成员命令接收者 MDATA = {lo=obj, hi=unit, dt=类型码}。
    bool is_component = false;

    // 第三方/模块库「盒式对象」局部变量（非元素/非组件，如 e2ee
    // `存取列表`）：4B 栈槽存放对象块指针。ECL 对这类局部变量在序言自动
    // 构造（MMalloc(4)→*块=0→写槽→CFM 构造命令）、尾声析构+MFree；
    // 与 DataVariable::is_library_box（全局）同规则。
    bool is_library_box = false;
    std::uint32_t box_type_code = 0;
    std::uint32_t box_ctor = kNoLifecycleCommand;
    std::uint32_t box_dtor = kNoLifecycleCommand;

    // ECL 1.2.5.7 实测（comp_ref）：窗口单元/组件型 `参考` 形参占 4B，
    // 槽内是调用方 8B 组件槽地址；读取先解引用一次再取 {obj,unit}。
    // 与 is_reference 同时置位（寻址复用参考参数的“调用方数据地址”规则）。
    bool is_component_ref_param = false;
};

struct MethodLayout {
    // 序言中 sub esp, stack_size 的字节数（仅局部变量，4B 对齐）。
    std::uint32_t stack_size = 0;
    std::vector<VariableSlot> variables;  // 局部 + 参数
    std::uint32_t local_count = 0;
    std::uint32_t param_count = 0;

    const VariableSlot* find(std::uint32_t tag) const noexcept {
        for (const VariableSlot& slot : variables) {
            if (slot.tag == tag) return &slot;
        }
        return nullptr;
    }
};

// 方法码中对数据区/外部符号的一次修正：code_offset 是 disp32 字段起点。
// type 为 COFF 重定位类型（DIR32 数据地址 / REL32 call 位移）。
// 方法内 fixup 符号名的进程内驻留表。所有方法共用一份（由
// CodegenSharedCache 持有），同一符号（如 `_krnln_fn*` 命令）只分配一次；
// deque 保证元素地址稳定，GlobalFixup::symbol 可直接借用其 string_view。
struct FixupSymbolPool {
    std::deque<std::string> names;
    // 开放寻址表（槽内是 id+1，0=空）：比 unordered_map 少一次指针跳转和
    // 节点分配；client 265 万次 fixup 查表是 codegen 热路径。
    std::vector<std::uint32_t> slots;
    std::size_t used = 0;
    // 指针直连缓存：同一稳定字符串（数据符号/方法符号/库命令符号）在多条
    // fixup 中重复出现，命中时跳过整串哈希。缓存只存 id，命中后用池内
    // 稳定文本比对（不能存调用方指针：短生命周期临时串的地址会被复用，
    // 同长度不同内容会误命中）。
    struct PtrEntry {
        std::uint32_t id = 0xFFFFFFFFu;
    };
    std::array<PtrEntry, 1024> ptr_cache{};

    static std::uint64_t hash_name(std::string_view name) noexcept {
        std::uint64_t hash = 1469598103934665603ull;
        for (const char ch : name) {
            hash ^= static_cast<unsigned char>(ch);
            hash *= 1099511628211ull;
        }
        return hash;
    }
    void rehash(std::size_t capacity) {
        slots.assign(capacity, 0);
        for (std::size_t i = 0; i < names.size(); ++i) {
            std::size_t slot = static_cast<std::size_t>(hash_name(names[i])) &
                               (slots.size() - 1);
            while (slots[slot] != 0) slot = (slot + 1) & (slots.size() - 1);
            slots[slot] = static_cast<std::uint32_t>(i + 1);
        }
    }
    std::uint32_t intern(std::string_view name) {
        std::size_t ptr_slot =
            ((reinterpret_cast<std::uintptr_t>(name.data()) >> 4) ^
             (name.size() * 2654435761u)) &
            (ptr_cache.size() - 1);
        const std::uint32_t cached_id = ptr_cache[ptr_slot].id;
        if (cached_id < names.size() && names[cached_id] == name) {
            return cached_id;
        }
        if (slots.empty()) rehash(1024);
        std::size_t slot =
            static_cast<std::size_t>(hash_name(name)) & (slots.size() - 1);
        while (slots[slot] != 0) {
            const std::uint32_t id = slots[slot] - 1;
            if (names[id] == name) {
                ptr_cache[ptr_slot] = PtrEntry{id};
                return id;
            }
            slot = (slot + 1) & (slots.size() - 1);
        }
        const std::uint32_t id = static_cast<std::uint32_t>(names.size());
        names.emplace_back(name);
        slots[slot] = id + 1;
        ++used;
        ptr_cache[ptr_slot] = PtrEntry{id};
        if (used * 10 > slots.size() * 7) {
            rehash(slots.size() * 2);
        }
        return id;
    }
};

struct GlobalFixup {
    std::uint32_t code_offset = 0;
    // 借用 FixupSymbolPool::names（由 GeneratedMethod::fixup_symbols 保活）。
    std::string_view symbol;
    std::uint16_t type = 0x0006;  // IMAGE_REL_I386_DIR32
    // 符号在 FixupSymbolPool 中的稠密下标，用于重定位表按 id 缓存。
    std::uint32_t symbol_id = 0;
};

// 内部修正类型（不是 COFF 重定位类型）：子程序指针地址。
// 发射 `mov eax,imm32`，code_offset 指向 imm32；program_object 在链接前
// 把目标方法在 ecode 内的偏移写入 imm32（作为 addend），并登记一条对
// `ecode` 节符号的 DIR32 重定位：S=节基址，A=方法偏移 ⇒ 方法绝对地址。
inline constexpr std::uint16_t kRelMethodDelta = 0xEC06;

// W18：文本字面量，落到独立 .rdata 节，方法码通过 DIR32 引用其符号。
struct TextConstant {
    std::string symbol;
    std::vector<std::uint8_t> bytes;  // GBK，含结尾 NUL
};

// W20a：数组字面量构造出的定长数组块，落到独立 .rdata 节。
struct StaticBlock {
    std::string symbol;
    std::vector<std::uint8_t> bytes;  // [nDims][dims][elements]
};

// 调试映射（`exe --debug-build` 的 `<out>.ecxxmap.json`）：一条语句在
// 方法码内的 [start, end) 范围。偏移与 `_krnl_MReportError` 的 p3 同口径
// （方法内 emitter 偏移）。只有 debug_map 打开时收集，发布编译不产生。
struct DebugStatementInfo {
    std::uint32_t method_tag = 0;
    std::uint32_t start = 0;
    std::uint32_t end = 0;
    std::string file;  // 工程相对路径（UTF-8）；取不到为空
    std::uint32_t line = 0;
    std::uint32_t column = 0;
    std::string kind;  // ast::stmt_kind_name
    std::uint32_t ref_tag = 0;
    std::string ref_name;
    // 预格式化位置串（GBK，无 NUL），仅 debug_locations 且 SourceLoc 已知
    // 时填写。LinkImage/COFF 调试表由此生成，运行期只在错误时查表。
    std::string location_text;
};

struct GeneratedMethod {
    std::vector<std::uint8_t> code;
    MethodLayout layout;
    std::vector<GlobalFixup> fixups;
    // D3-A：窗口工程序言“共享全局结构/类初始化 helper”的 `call rel32`
    // 指令偏移（`E8` 操作码位置，相对本方法码起点）。program_object 在
    // helper 落位后回填 rel32；选项未开启时该向量为空（序言仍内联）。
    std::vector<std::uint32_t> global_struct_init_calls;
    // fixups[].symbol 的存储所有者（与其它方法共享同一份驻留表）。
    std::shared_ptr<FixupSymbolPool> fixup_symbols;
    std::vector<TextConstant> text_constants;
    std::vector<StaticBlock> static_blocks;  // W20a：数组字面量块
    // W23a：本方法首次调用顺序去重后的 krnln 命令符号（lib0_cmdfuncs）。
    std::vector<std::string> command_symbols;
    std::size_t library_calls = 0;  // W18：本方法发出的 krnln 静态调用数
    // W22a2：动态命令调用点数、其中返回文本的点数（所有权复制/释放）。
    std::size_t dynamic_calls = 0;
    std::size_t dynamic_text_calls = 0;
    // W20b1：动态数组堆分配/释放点（_krnl_MMalloc/_krnl_MFree 调用数）。
    std::size_t array_heap_allocs = 0;
    std::size_t array_heap_frees = 0;
    // W20c1：结构整值赋值次数、成员访问（读/写/作为链基）次数。
    std::size_t struct_copies = 0;
    // 结构整值赋值走 owned 源块直接转移的次数（clone-new 不计）。
    std::size_t struct_transfers = 0;
    std::size_t member_accesses = 0;
    // W20d：用户方法调用点 / 其中调用自身（直接递归）的点数。
    std::size_t user_calls = 0;
    std::size_t recursive_calls = 0;
    // W20c2a：类实例构造/析构自动调用点、隐式 self 成员访问次数。
    std::size_t class_ctors = 0;
    std::size_t class_dtors = 0;
    std::size_t self_member_accesses = 0;
    // W24/P5：控件/窗口/菜单属性运行期读写点（_krnl_MReadProperty /
    // _krnl_MWriteProperty）。
    std::size_t property_reads = 0;
    std::size_t property_writes = 0;
    // W22：本方法发出的工程 DLL 命令调用点数（语句 + 表达式）。
    std::size_t dll_calls = 0;
    // 调试映射语句条目（仅 options.debug_map；顺序 = 发射/嵌套顺序）。
    std::vector<DebugStatementInfo> debug_statements;
};

// W20d：工程内用户方法表。方法地址在链接前未知，发射期只记录符号名
// `__ecxx_m_<方法下标>`；程序对象组装阶段把同节内的 REL32 直接回填。
struct UserMethodTarget {
    std::uint32_t tag = 0;
    std::uint32_t index = 0;       // Program.methods 下标
    ast::Range params;             // Program.vars 区间
    std::uint32_t ret_type = 0;    // 0 = 无返回值
    std::string name;
    std::string symbol;
    bool emitted = false;          // 本次 exe 是否发射（可达）
    // 批 61：方法体顶层末尾的 `置入代码` 以 `C3`（ret）或 `C2 iw`
    // （ret imm16）结束时，被调方返回前已弹出的字节数。COFF 调用方不得
    // 再 `add esp,N` 重复清理这段实参帧（ECL callee-clean 语义）。
    // 0xFFFFFFFF = 非 raw-ret 方法，保持现有 cdecl 调用方清理。
    std::uint32_t raw_ret_cleanup = 0xFFFFFFFFu;
    // 批 100：raw ret 出现在分支/循环等任意位置、方法仍有普通尾声（混合
    // 出口）。按 ECL 把整个方法切成 callee-clean：尾声发射 `ret N`
    // （N = raw_ret_cleanup），COFF 调用点不再按 cdecl `add esp,N`。
    // 仅 kCoff 尾声使用；LinkImage 尾声本就 callee-clean。纯尾部 raw-ret
    // 方法为 false（raw 出口之后尾声不可达，保留原 `ret` 字节）。
    bool raw_ret_callee_clean = false;
    // 批 68：方法体含 `置入代码` 且声明了普通 `通用型` 形参。此类方法
    // （如 edge 模块的 COM 派发器 `调用com`）用手写机器码直接扫描 ECL
    // 形参帧，不能套用 12B MDATA 布局；该方法和它的调用点保持旧 4B 传参。
    bool legacy_all_params = false;
};

struct UserMethodTable {
    std::vector<UserMethodTarget> methods;  // 下标 = 方法下标
    std::unordered_map<std::uint32_t, std::size_t> by_tag;
    // TAG 重复时记录在案；对这类 TAG 的调用直接报歧义而不是猜第一个。
    std::unordered_map<std::uint32_t, std::uint32_t> duplicate_tags;
};

// W22a2：工程里的一个动态支持库（无 <短名>_static.lib，运行期走
// ecxx_dyn_call）。lib_id 是运行期描述表下标（= CLI dynamic_libraries 顺序）。
struct DynamicCallLibrary {
    std::string short_name;
    std::string path;  // 构建期 .fne（用于读取命令/参数/返回类型）
    std::uint32_t lib_id = 0;
};

// W22：工程 DLL 命令调用表。按 ecode 首次调用顺序去重；运行期表发射到
// ___eapp_info +0x28/+0x2c/+0x30。tag 是 AST DllDecl.tag（引用 tag）。
struct DllCallTable {
    std::vector<DllCallEntry> entries;
    std::unordered_map<std::uint32_t, std::uint32_t> by_tag;

    // 返回本命令在运行期表中的下标；未出现过则追加。
    std::uint32_t intern(const ast::Program& program,
                         const ast::DllDecl& dll);
};

// P1.2：codegen 会话级共享缓存。方法间可安全复用、初始化后只读：
//   dynamic_meta/static_meta   libmeta::LibraryInfo 指针（libmeta 全局缓存
//                              持有 shared_ptr，进程内地址稳定）；
//   command_symbol_cache       静态命令符号解析结果，键 = (AST lib,tag)。
// 由 program_object 在一次编译内创建并传给所有方法（含窗口探测）；不能做
// 进程级静态缓存，避免同进程多次编译（自测）互相污染。
struct CodegenSharedCache {
    std::unordered_map<std::string, const libmeta::LibraryInfo*> dynamic_meta;
    std::unordered_map<std::string, const libmeta::LibraryInfo*> static_meta;
    std::unordered_map<std::uint64_t, std::string> command_symbol_cache;
    // 全局 fixup 符号驻留表：client 约 265 万条 fixup 只有 3.6 万个不同
    // 符号名；与方法共享可把字符串分配/哈希从逐条降为逐符号。
    std::shared_ptr<FixupSymbolPool> fixup_symbol_pool;
    // C28-2：本次编译实际用到的支持库类型码（去数组标志、去重、保持首次
    // 出现序）。program_object 据此填 typeinfos，让 krnln Notify(1002)
    // （取对象类型）查表命中。收集只发生在布局/库调用/数据布局等低频点。
    std::vector<std::uint32_t> used_type_codes;
    std::unordered_set<std::uint32_t> used_type_code_set;
    // 批 82（C82-1）：LinkImage 消费者 import 键表。epk_import_keys 按键
    // 首次被调用点发射的顺序编号（index = 下标）；epk_import_index 负责
    // 同键去重，保证跨方法 / 同键多调用点共用同一 index。只在
    // call_abi == kLinkImage 且 epk_dispatch 非空时写入，COFF 路径为空。
    std::unordered_map<std::string, std::uint32_t> epk_import_index;
    std::vector<std::string> epk_import_keys;
    void note_used_type(std::uint32_t type_code) {
        // 0x20000000 = 数组标志；用户类型（结构 0x41/类 0x49）不在支持库
        // 类型表里，builder 也无法解析，直接跳过。
        type_code &= ~0x20000000u;
        if (type_code == 0 || type_code == 0xFFFFFFFFu) return;
        const std::uint32_t high = (type_code >> 16) & 0xFFFFu;
        // 用户结构/类 TAG 形如 0x41xxxxxx / 0x49xxxxxx（高字节）。
        if ((high >> 8) == 0x41u || (high >> 8) == 0x49u) return;
        if (used_type_code_set.insert(type_code).second) {
            used_type_codes.push_back(type_code);
        }
    }
};

// P1.3：表达式类型推断工作区。按程序表达式总数分配一次，跨方法复用；
// generation/stamp 代替每方法清零（stamp[id] == generation 才算命中）。
// 顺序路径共用一个 workspace；后续并行时每线程各持一个。
struct CodegenWorkspace {
    std::vector<ValueType> expr_types;
    std::vector<std::uint32_t> expr_stamp;
    std::uint32_t generation = 0;
};

struct MethodCodegenOptions {
    // W16 兼容：CLI 的 exe 通路跳过库调用语句（W18 接入真实调用）。
    // 默认 false：CallStmt 直接报错。
    bool skip_call_statements = false;
    // W20d：用户方法调用表；为空时调用用户方法报未实现。
    const UserMethodTable* user_methods = nullptr;
    // W20c3b：仅启动方法置位。进程级定长数组在 .data 中零初始化，
    // 其块头（维数/维长）在启动方法序言写入一次。
    bool init_global_arrays = false;
    // D3-A：窗口工程非类生命周期方法的全局结构/类初始化改为共享幂等
    // helper（每方法只发 `call rel32`，由 program_object 统一发射一次并
    // 回填）。只在 program_object 组装程序对象时置位；单方法入口保持
    // 内联，既有单测断言不受影响。
    bool global_struct_init_helper = false;
    // W20c2：启动方法尾声是否析构全局/程序集类变量与类/结构元素数组。
    // 控制台工程恒为 true（进程退出即析构）；窗口工程由 program_object
    // 判断消息循环是否已在启动方法返回前结束（模态载入窗口）后置位，
    // 无法判定时保持 false 以保守泄漏，避免消息循环期间提前析构。
    bool global_cleanup = true;
    // C90-2：模块 init 片段为动态数组分配空块头（[nDims][dims=0…]），
    // 对齐 ECL 启动桩的 `MAlloc(4+4*nDims)` + 空头写入。默认 false，
    // 保持 EXE/窗口路径产物不变。
    bool allocate_dynamic_array_heads = false;
    // W23a：窗口对象引用表（TAG/名称 → 资源段对象 TAG/自身 TAG）。
    const std::vector<WindowVariableRef>* windows = nullptr;
    // W22a2：动态库命令；按其 short_name 匹配 AST 的 ref.lib。
    const std::vector<DynamicCallLibrary>* dynamic_libraries = nullptr;
    // W22：工程 DLL 调用表；为空时 DLL 调用报未提供调用表。
    DllCallTable* dll_calls = nullptr;
    // W35：外部调用 ABI。默认 kCoff，保持 exe/静态编译路径逐字节不变。
    CallAbi call_abi = CallAbi::kCoff;
    // P1.2：跨方法共享的库元数据/命令符号缓存；为空时本方法内建临时缓存。
    CodegenSharedCache* shared_cache = nullptr;
    // P1.3：跨方法复用的表达式类型工作区；为空时本方法内建临时工作区。
    CodegenWorkspace* workspace = nullptr;
    // 静态块/文本常量符号的唯一定位串；0 = 使用 method.tag（单方法入口）。
    // 全量发射时重复 TAG 的方法会共享 TAG，必须由调用方给唯一序号。
    std::uint32_t symbol_scope = 0;
    // G2（--epk-dispatch）：模块侧 TAG（RefKind::Module 的 ref.tag）→
    // 派发目标。为空 = 关闭，与 ECL CLI 默认行为一致（不派发）。
    const std::unordered_map<std::uint32_t, ExternalEpkDispatch>*
        epk_dispatch = nullptr;
    // C39-3：链接了 EPK 运行期桩（658/659 走桩），但不启用方法派发。
    bool epk_runtime_enabled = false;
    // C9-3：消费者静态链接的支持库短名集合（不含动态 .fne 库）。EPK 派发
    // 返回库元素/组件型对象时，若该库在集合内，消费者会用静态库实例的
    // 析构命令释放 EPK 动态库实例创建的对象 → 堆损坏；编译期直接拒绝。
    // nullptr = 不启用该检查。
    const std::unordered_set<std::string>* static_library_short_names = nullptr;
    // G3（EPK 生成端）：LinkImage 模式下非 krnln 库命令 `MCallLibCmd`
    // 的 `eax = 库描述表 0 基下标`。元素顺序必须与 LinkImageOptions::
    // libraries（以及生成的 EPK 库描述串）完全一致；nullptr 或短名缺失
    // 时明确报错，绝不回退 0（0 = krnln）。
    const std::vector<std::string>* link_image_libraries = nullptr;
    // EPK/易模块导出方法 TAG 集合（LinkPlan 模块根同口径）。仅当
    // call_abi == kLinkImage 且方法在此集合内时，文本形参使用 ECL 外部
    // ABI（形参槽 = 调用方 4B 文本槽地址），通用型形参明确拒绝。
    // nullptr = 关闭（COFF/静态/exe 与既有 LinkImage 单测不变）。
    const std::unordered_set<std::uint32_t>* link_image_export_tags =
        nullptr;
    // W37-P0：调试版语义。true 时发布期裁剪关闭（调试命令正常发射）、
    // `是否为调试版` 内联为真、`_临时子程序` 正常编译。
    bool debug_build = false;
    // C10-3 / 批 101c：用户方法声明 `通用型` 但返回**具体类型**表达式时，
    // ECL 1.2.5.7 只写自然宽度寄存器（4B 值仅 EAX；double/日期/长整数写
    // EDX:EAX），不写 ECX(dt)。默认 false = 复刻 ECL（消费点因此按残留
    // dt 报错/得空值）；`--strict-all-return` 置 true = 正确 ABI（同时写
    // EDX/ECX）。见 b101c-all-return-registers.md。
    bool strict_all_return = false;
    // EPK/易模块（LinkImage module）模式：方法的序言不注入全局容器构造，
    // 全局构造统一由独立 init 片段完成。COFF/exe 路径恒为 false。
    bool module_mode = false;
    // CLASS-MODEL 2b-1：对象块 `+0` 写 vtable 数据符号（DIR32）而不是
    // runtime_id，且运行期类身份判定改为 vtable 指针比较。只在
    // `call_abi == kCoff` 的 COFF/exe 路径由 program_object 开启；JIT/
    // LinkImage/EPK 保持 false（仍用 runtime_id，无链接器可解析符号）。
    bool class_model_vtable = false;
    // 调试映射：收集每条语句的 [start,end) / SourceLoc / 主 ref。
    // 默认 false，不改变发布编译产物与内存。
    bool debug_map = false;
    // 仅文本工程：在语句入口写 `_ecxx_dbg_location`，让运行期错误管理器
    // 直接打印源码位置。`.e` 输入保持 false（与 ECL 一样只有 tag+offset）。
    bool debug_locations = false;
};

// G3（EPK 消费端）：krnln 命令下标 → 静态入口符号（含前导 `_`）。
// 与 emit_library_call 的 krnln 分支同口径：成员命令按接收者类型前缀
// 解析并校验，普通命令按 egName 规则推导后再用静态库符号表确认。
// 不可调用（reserved 内联 / 无实现 / 空 egName）或符号不存在时返回错误；
// 调用方（EPK 运行期命令表）应将该下标填 0。
common::Result<std::string> krnln_static_command_symbol(
    const libmeta::LibraryInfo& info, std::uint32_t command_index);

// ECL `&方法`/`RefKind::SubPtr` 外部 ABI 支撑。
//
// ECL 实测（docs/reference/edge-callback-crash.md §3.1/§3.4）：`&子程序` 的
// 运行期值不是裸方法地址，而是按签名生成的 stdcall 适配 thunk（`ret N`）。
// ecxx 内部方法调用是 cdecl（调用方清栈），因此把 `&方法` 直接交给 COM
// vtable/DLL 回调/`调用子程序` 时栈少弹 N 字节，最终破坏外部调用者栈。
// 本结构给出 thunk 所需的外部清理字节 N，并判定 ecxx 内部 cdecl 形参帧
// 是否与外部 stdcall 帧逐 4B 等宽（等宽才可用“4B 搬运 + 转发”thunk）。
// C96-1：`&方法`/vtable thunk 的“上次返回”槽类型。ECL 只为返回文本/
// 字节集的目标分配 4B 槽（整数/无返回不分配）；thunk 在释放形参槽之后
// `MFree([slot])` 再保存本次返回，字节集对外返回 block+8
// （docs/reference/b95-thunk-byteset-return.md §2.3/§2.4）。
enum class SubPtrReturnKind : std::uint8_t {
    kNone = 0,
    kText = 1,
    kBinary = 2,
};

struct SubPtrThunkInfo {
    bool supported = false;
    SubPtrReturnKind return_kind = SubPtrReturnKind::kNone;
    std::uint32_t external_bytes = 0;  // ECL 外部清理字节（thunk `ret N`）
    std::uint32_t internal_bytes = 0;  // ecxx 内部 cdecl 形参帧字节
    // C39-2：文本形参在外部实参帧内的偏移（4B 指针值）。内部 C39-2 ABI 接
    // 收“调用方 4B 文本槽地址”，thunk 必须把每个文本值转存到本地槽并改
    // 传槽地址（COM/DLL/调用子程序/模块代码以指针值调用 `&方法`）。
    // 批 66：标量 `字节集` 形参同构（外部块指针值 → 内部 4B 槽地址），
    // 一并登记于此（两者桥接方式相同，仅载荷类型不同）。
    std::vector<std::uint32_t> text_param_offsets;
    // C91-1：与 text_param_offsets 平行的类型标记（1 = 文本型，0 = 字节集
    // 等非文本桥接形参）。C98-1：vtable/COM 适配 thunk 对两者都做 ECL
    // 语义的深拷贝（文本外部 char* → 自有 NUL 结尾堆串，NULL → econst
    // 空串；字节集外部块基址 → 自有 len+8 块，NULL → econst 空字节集块）
    // 并按槽当前值 MFree；外部原始指针永不释放。`&方法` SubPtr thunk 恒按
    // 文本复制：ECL 对 `&` 的字节集形参在绑定层按 10063 拒绝，字节集形参
    // 不会进入 SubPtr thunk。
    std::vector<std::uint8_t> text_param_is_text;
    // C98-1：与 text_param_offsets 平行；1 = 按值标量形参（无 `参考`、非
    // `可空`）。vtable/COM 槽只有**值**字节集形参做“外部块基址 → len+8
    // 深拷贝”桥接。`参考`/`可空` 字节集的对外 ABI 已由 b99 黄金证据确认
    // （Desktop\code\test2\样本1.e + ECL 1.2.5.7 静态 OBJ）：外部调用方传
    // 的就是**调用方 4B 槽地址**（`可空` 再追加 4B flag），与方法内部
    // `[ebp+disp]` 同一层间接，thunk 原样直通、不复制不释放
    // （docs/reference/b99-ref-binary-slot-abi.md）。文本形参一直按值深拷贝。
    std::vector<std::uint8_t> text_param_is_value;
};

SubPtrThunkInfo subptr_thunk_info(const ast::Program& program,
                                  const ProgramDataLayout& data_layout,
                                  const ast::Method& method);

// 扩展形式：提供程序数据布局（全局/程序集成员）并返回重定位信息。
common::Result<GeneratedMethod> generate_method_ex(
    const ast::Program& program, const ast::Method& method,
    const ProgramDataLayout& data_layout,
    const MethodCodegenOptions& options = {},
    std::vector<std::string>* warnings = nullptr);

// EPK/易模块（方案 A）：独立全局初始化片段。按声明顺序复用
// emit_global_initializers_in_order 的字节；无方法 prologue/epilogue，
// 保存/恢复 ebx/esi/edi，末尾 `ret`。调用方（LinkImage）把片段放在
// `C3 C3` 之后、启动桩之前，并在 MOtherHelp(3) 前调用。
common::Result<GeneratedMethod> generate_global_init_fragment(
    const ast::Program& program, const ast::Method& method,
    const ProgramDataLayout& data_layout,
    const MethodCodegenOptions& options = {},
    std::vector<std::string>* warnings = nullptr);

// R15-12：窗口工程“合成启动”的全局析构/释放片段。与 init 片段同形
// （保存/恢复 ebx/esi/edi、末尾 `ret`），按声明顺序复用
// emit_global_cleanup_in_order 的字节；调用方在模态 LoadWin 返回后调用。
common::Result<GeneratedMethod> generate_global_cleanup_fragment(
    const ast::Program& program, const ast::Method& method,
    const ProgramDataLayout& data_layout,
    const MethodCodegenOptions& options = {},
    std::vector<std::string>* warnings = nullptr);

// D3-A：窗口工程每方法序言共享的“全局/程序集结构、类实例”幂等初始化
// helper。与 init 片段同形（保存/恢复 ebx/esi/edi 后 `ret`），但只复用
// emit_global_struct_initializers（不含数组/对象/变体型），与窗口工程的
// 既有每方法兜底语义逐字节同构；调用方（program_object）插在全部方法码
// 之后并回填每个序言的 `call rel32`。
common::Result<GeneratedMethod> generate_global_struct_init_fragment(
    const ast::Program& program, const ast::Method& method,
    const ProgramDataLayout& data_layout,
    const MethodCodegenOptions& options = {},
    std::vector<std::string>* warnings = nullptr);

// 兼容 W16 的简化入口：无全局数据布局（方法引用全局变量时报错）。
common::Result<std::vector<std::uint8_t>> generate_method(
    const ast::Program& program, const ast::Method& method,
    const MethodLayout& layout = {});

// 兼容形式：可带选项并收集跳过的语句警告。
common::Result<std::vector<std::uint8_t>> generate_method(
    const ast::Program& program, const ast::Method& method,
    const MethodLayout& layout, const MethodCodegenOptions& options,
    std::vector<std::string>* warnings);

// 常量引用找不到声明时的诊断文案。`Ref.symbol_named` 表示名字来自
// `.e` 0x500 符号名段：模块预编译体引用了模块常量表之外的 TAG（例如
// 0x28225C3C / EXE_EntryView，源工程已删除该二进制资源常量）。该路径
// 只输出可定位信息，绝不伪造常量值。无 0x500 名字时保留通用文案并附 TAG。
std::string missing_const_reference_error(const ast::Program& program,
                                          const ast::Ref* ref);

}  // namespace ecxx::codegen
