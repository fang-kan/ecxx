// ecxx — 全局变量 / 程序集成员变量的数据布局（W17）
//
// W17 首版：全局变量与程序集成员变量都放在同一块零初始化数据区
// （.data，按 4 字节对齐）；每个变量一个 COFF 符号，方法码中的
// 绝对地址通过 DIR32 重定位引用该符号。
// 程序集成员暂时不建对象/成员偏移，只按“每程序集一块”顺序排布，
// 为 W20 类/成员布局打基础。
#pragma once

#include "ast/ast.h"
#include "common/result.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ecxx::codegen {

// W17 首版支持的值类型；W18 增加 Text（4 字节指针）；W20c1 增加
// Struct（自定义类型/结构体块地址）。其余 ECL 类型按 Int（4 字节）兜底，
// 以便不使用的数组声明不阻塞方法生成。
enum class ValueType : std::uint8_t {
    Int = 0,
    Bool = 1,
    Double = 2,
    Text = 3,
    Struct = 4,
    // W20c4：字节集。槽内是 4B 块指针，块布局
    // [u32 ref=1][u32 size][u8 data[size]]。
    Binary = 5,
    // W20c1 小数型：IEEE-754 float32，4B 存储。表达式约定见
    // method_codegen.cpp（结果在 eax 的 4B 原始位，不在 x87 st0）。
    Float = 6,
    // 批 3d 长整数型：8B，表达式结果在 EDX:EAX（lo=EAX、hi=EDX）。
    // ECL OBJ 实测：`到长整数` 返回 EDX:EAX，局部槽 8B；DLL 返回值同为
    // EDX:EAX，DLL 按值形参压 8B（先压 hi 再压 lo）。
    Long = 7,
    // 批 3d 变体型（LIBTYPE:Variant，0x00010031）：ECL 运行期是 16B
    // COM VARIANT，krnln_static.lib com.obj 用 VariantInit/Clear/CopyInd。
    // 库命令返回值把 MMalloc(16) 的块指针放在 pRet.lo；表达式按 4B 不透明
    // 指针建模，16B 块布局由支持库维护。
    Variant = 8,
    // 内建 `对象`（ComObject 0x00010030）：4B 槽存独立 8B 块指针，
    // 块内是两个 dword 的 COM 对象引用状态（块本身由 MMalloc 分配，非
    // NULL；空对象是清零的 8B 块）。方法入口 MMalloc(8)+清零，退出
    // ObjClear(块)+MFree(块)；赋值 clone-new（ObjCopy = AddRef）。
    // ECL OBJ 证据：tmp/r-unblocked/varrret/ecl.dis、tmp/objprobe/assign。
    // 注意与支持库元素型对象（4B 盒指针、成员直接内存访问）区分。
    Object = 9,
    // 批 90（C90-1a）：语句型 / 条件语句型（0x80000008）。ECL 1.2.5.7
    // 内部是不透明 8B 值（EDX:EAX 成对）；局部/全局/形参/返回/结构成员/
    // 数组元素统一 8B，`参考 语句型` 是 4B 槽地址指向 8B 值。证据：
    // docs/reference/b83-statement-type.md §2。该类型不参与数值运算/
    // 转换（ECL 算术报 10072，转换恒 0 不复刻），只做赋值/复制/完整
    // 64 位比较与按值传递。
    Statement = 10,
};

ValueType value_type_from_code(std::uint32_t type_code) noexcept;
std::uint32_t value_type_size(ValueType type) noexcept;
// ECL 数组元素的紧凑宽度（W96 实测）：字节 1、短整数 2、其余 4/8；
// 自定义类型由递归布局决定。返回 0 表示未知/需要自定义布局。
std::uint32_t scalar_type_size(std::uint32_t type_code) noexcept;
// ECL 结构/类成员槽宽（W20c1 实测）：长整数/双精度/日期 8B，其余 4B
// （字节/短整数即便值宽度更窄也占满 4B 槽）。只用于结构/类成员布局；
// 数组元素仍用 scalar_type_size 的紧凑宽度。
std::uint32_t member_slot_size(std::uint32_t type_code) noexcept;
bool is_builtin_type_code(std::uint32_t type_code) noexcept;

// W20c1：自定义类型/结构的布局。成员按声明顺序紧凑排列，无填充。
struct StructField {
    std::uint32_t tag = 0;        // 成员 VarDecl.tag
    ast::StringId name = 0;
    std::uint32_t type_code = 0;
    ValueType type = ValueType::Int;
    // 成员槽宽：ECL 内部布局中字节/短整数也占 4B 槽，长整数/双精度/
    // 日期占 8B（member_slot_size）。值宽度另按 type_code 判定。
    std::uint32_t size = 4;
    std::uint32_t offset = 0;     // 相对结构块首
    // W20c1 阶段 1：嵌套结构成员是 4B 指针槽（size=4），槽内指向独立的
    // 嵌套块；struct_size 是嵌套块字节数。
    bool is_struct = false;
    std::uint32_t struct_size = 0;
    // W20b2 阶段 1：成员数组。槽恒为 4B 块指针（size 保持 4），块布局
    // [u32 nDims][u32 dims…][元素]，元素区相对块首 array_data_offset。
    // type 是元素类型（value_type_from_code），不是槽类型。
    bool is_array = false;
    bool is_dynamic = false;      // 声明维长含 0（"0"）：不预分配块
    // 元素类型不在阶段 1/2c 白名单（长整数/日期/字节集/结构/类）：
    // 布局保留旧表示（4B 槽、type=Int 占位）并打此标记，**布局阶段不报错**；
    // 只有真正访问/整体赋值/构造该成员数组时才报明确错误。
    bool array_unsupported = false;
    std::string array_unsupported_type;  // 供诊断的类型名
    std::uint32_t array_element_size = 4;
    std::uint32_t array_element_count = 0;  // 定长数组元素总数
    std::uint32_t array_data_offset = 0;    // 块首到首元素
    std::vector<std::uint32_t> array_dim_lens;
    // 阶段 2（D25）：结构元素成员数组。元素槽恒为 4B 指针
    // （array_element_size=4），槽内指向独立的结构元素块；元素块大小
    // array_element_struct_size 来自嵌套 StructLayout::size。块布局：
    //   [u32 nDims][u32 dims…][u32 elemPtr × count]
    // 定长数组在容器构造期分配元素块，析构期递归释放；动态（声明维长含
    // 0）被 ECL 10019 拒绝，布局阶段直接报错。
    bool array_element_is_struct = false;
    std::uint32_t array_element_struct_size = 0;
    // W20c2c：类元素成员数组。元素槽恒为 4B 指针，指向独立的类对象块
    // （+0 运行期类编号）；元素对象块大小取 ClassLayout::size。构造时
    // 元素对象先于外层 `_初始化` 构造，析构时外层 `_销毁` 之后按声明
    // 顺序析构元素（ECL 1.2.5.7 实测 p6b）。动态（声明维长含 0）由 ECL
    // 实测允许，初值为空数组，由 重定义数组 分配元素。
    bool array_element_is_class = false;
    // 组件型支持库对象（LDT_WIN_UNIT）：8B {obj,unit} 槽，零初始化、
    // 进程不自动创建/析构；属性走 MRead/MWriteProperty。组件成员不拥有
    // 对象，结构/类整体赋值按 8B 值浅拷贝，析构无动作。
    bool is_component = false;
    // 组件型元素成员数组：数组槽仍是 4B 块指针，元素步长 8B；
    // 构造期整块清零，析构只释放数组块本身。
    bool array_element_is_component = false;
    bool is_class = false;        // W20c2a：类成员（4B 对象块指针）
};

// W20c2a/W20c2b：类程序集布局。类实例是一个对象块：
//   +0  u32 运行期类编号（W20c2b 私有约定，用于动态派发/析构）
//   +4  基类成员（逐层基类在前，紧凑排列）
//      派生类新增成员
// 类变量槽只存 4B 对象块指针。字段 offset 已包含 +4 头；继承时直接用
// 基类布局的字段偏移，派生类新增字段接在基类对象块之后。
// CLASS-MODEL 2b-1：一个 vtable 方法槽（slot k 对应数据块 +8+4*k）。
// name 是覆盖匹配键（模块类用模块源码声明名；用户类是方法名）；
// method_tag = 0 表示模块方法未导入，保留占位槽（后续槽号不前移）。
struct VTableSlot {
    ast::StringId name = 0;
    std::uint32_t method_tag = 0;
};

// vtable 数据符号名：`__ecxx_vt_<8 位大写十六进制 type_code>`。
// 方法码对象头与运行期类身份比较都通过该符号 + DIR32 重定位引用。
inline std::string class_vtable_symbol(std::uint32_t type_code) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string symbol = "__ecxx_vt_";
    for (int shift = 28; shift >= 0; shift -= 4) {
        symbol.push_back(kHex[(type_code >> shift) & 0xFu]);
    }
    return symbol;
}

struct ClassLayout {
    std::uint32_t type_code = 0;  // 类程序集 TAG（0x49xxxxxx）
    std::uint32_t assembly_index = 0;
    ast::StringId name = 0;
    std::uint32_t size = 0;       // 对象块大小（含 4B 头；ECL 成员槽宽，无填充）
    // W20c2b：基类 TAG（0 或 0xFFFFFFFF = 无基类）。
    std::uint32_t base_type_code = 0;
    // 1 基运行期类编号；类信息的私有约定，不外泄。
    std::uint32_t runtime_id = 0;
    // 该静态类的对象块栈上预留量 = 自身及所有派生类中最大的 size。
    std::uint32_t storage_size = 0;
    // 继承链（自身 → 基 → … → 根）。
    std::vector<std::uint32_t> chain;
    // 有效方法表：方法名 → most-derived 方法 TAG（含继承覆盖）。
    std::unordered_map<ast::StringId, std::uint32_t> virtual_methods;
    // CLASS-MODEL 2b-1：ECL 槽序（slot k → 数据块 +8+4*k）。基类声明序在前、
    // 覆盖在位、派生追加；排除 `_初始化/_销毁`；私有/模块未声明方法也入槽。
    std::vector<VTableSlot> vtable_methods;
    std::vector<StructField> fields;
    std::uint32_t ctor_tag = 0;   // 本类 _初始化 方法 TAG（无则 0）
    std::uint32_t dtor_tag = 0;   // 本类 _销毁 方法 TAG（无则 0）

    bool derived_from(std::uint32_t tag) const noexcept {
        for (const std::uint32_t item : chain) {
            if (item == tag) return true;
        }
        return false;
    }

    const StructField* field_by_tag(std::uint32_t tag) const noexcept {
        for (const StructField& field : fields) {
            if (field.tag == tag) return &field;
        }
        return nullptr;
    }
};

// 支持库元素型对象合成块的非零默认值（ECL 序言：清零后写 m_nDefault）。
struct StructDefault {
    std::uint32_t offset = 0;  // 相对块首
    std::uint32_t value = 0;   // 4B 默认值
    // 8B 元素（长整数/日期/双精度）的默认值按字段宽度写入：低 4B = value，
    // 高 4B 按 m_nDefault 符号扩展（ECL 块内槽宽 8B）。
    std::uint32_t size = 4;
};

// 元素型支持库对象合成块的文本默认值（ECL OBJ：krnln `字体` 的
// FontName 在变量初始化时 `MMalloc(len+1)` 并复制 "宋体"，不是引用库内
// 常量指针）。text 是 **UTF-8**（libmeta 已把原生 GBK 元数据转成 UTF-8），
// 发射时再编码回 GBK 常量。
struct StructTextDefault {
    std::uint32_t offset = 0;  // 相对块首（4B 文本指针槽）
    std::string text;          // UTF-8，无 NUL
};

// 元素型支持库对象在类型命令表里的构造/析构命令下标（CMD_INFO.state
// bit9/bit8）。ECL 在对象块分配后调用构造命令、释放前调用析构命令
// （docs/reference/support-object-lifecycle-plan.md §2）。
inline constexpr std::uint32_t kNoLifecycleCommand = 0xFFFFFFFFu;

struct StructLayout {
    std::uint32_t type_code = 0;  // TypeDecl.tag
    ast::StringId name = 0;
    std::uint32_t size = 0;       // 块总大小（ECL 成员槽宽之和，无填充）
    std::vector<StructField> fields;
    // 合成自支持库元素型对象且该类型带生命周期命令时，记录命令下标；
    // kNoLifecycleCommand 表示无。正常自定义类型/无生命周期命令的类型为
    // kNoLifecycleCommand。
    std::uint32_t lifecycle_ctor = kNoLifecycleCommand;
    std::uint32_t lifecycle_dtor = kNoLifecycleCommand;
    // CMD_INFO.state bit7（CT_IS_OBJ_COPY_CMD）：对象复制命令下标。克隆/
    // 整体赋值必须调用它（argc=2，args[0]=新块，args[1]=源块），不得复制
    // 原始块（docs/reference/clone-ownership-probe.md §0 A1/A7、§4.1）。
    std::uint32_t lifecycle_copy = kNoLifecycleCommand;
    // 仅元素型支持库对象的合成布局使用；普通自定义类型为空。
    std::vector<StructDefault> defaults;
    // 文本元素的非空默认值（ECL OBJ：字体 FontName 的 "宋体"，在块清零后
    // 立即 MMalloc+复制；析构时随文本字段一起 MFree）。普通类型为空。
    std::vector<StructTextDefault> text_defaults;
    // 合成自支持库元素型对象（0x0002xxxx 等）时为 true，诊断可区分。
    bool from_support_element = false;
    // 非空表示该元素型对象首版不支持（混合 8B/数组/非空文本默认值/库
    // 构造析构命令等）。布局仍合成以保持类型表完整，但只有真正声明/
    // 构造该类型的变量时才报错，避免未使用类型阻断整个工程。
    std::string support_unsupported_reason;

    const StructField* field_by_tag(std::uint32_t tag) const noexcept {
        for (const StructField& field : fields) {
            if (field.tag == tag) return &field;
        }
        return nullptr;
    }
};

struct DataVariable {
    std::uint32_t tag = 0;
    ValueType type = ValueType::Int;
    std::uint32_t type_code = 0;
    std::uint32_t size = 4;
    std::uint32_t offset = 0;  // 数据区内的字节偏移
    std::string symbol;        // COFF 符号名
    std::uint32_t assembly_tag = 0;  // 0 = 全局变量
    // W20c1 阶段 3：顶层结构变量同样是 4B 指针槽（ECL 实测），槽在 .data，
    // size 恒为 4；struct_size 是启动序言 _krnl_MMalloc 出来的块字节数。
    bool is_struct = false;
    std::uint32_t struct_size = 0;
    // 批 68：全局/程序集成员 `通用型` 变量 = 12B MDATA {lo,hi,dt}（零初始化）。
    bool is_all = false;
    // W20c2d：全局/程序集成员类变量。槽在 .data，槽内是 4B 对象块指针；
    // 启动序言幂等分配对象块、写运行期类编号并调用 `_初始化`（递归构造
    // 类字段），启动方法退出前按运行期类编号 `_销毁` 并释放对象块。
    bool is_class = false;
    std::uint32_t class_type = 0;        // 类程序集 TAG
    std::uint32_t class_block_size = 0;  // 对象块预留字节数（整条派生树）

    // 组件型支持库对象（LDT_WIN_UNIT）变量：8B 槽 {obj, unit}，零初始化；
    // 不随进程自动创建/析构对象。属性走 MRead/MWriteProperty。
    bool is_component = false;

    // 支持库「盒式对象」全局/程序集成员变量（元素型/组件型之外的第三方
    // 库对象，如 e2ee `原子操作对象`）：4B 槽存放对象块指针。ECL 启动序言
    // 会 `_krnl_MMalloc(4)`、*块=0、写槽，再调用类型的构造命令
    // （CMD_INFO.state bit9，如创建对象）；退出前调用析构命令（bit8）后
    // MFree（jd-ecl.exe 实测 0x8944e1 创建 / 0x8966e7 释放）。不构造时
    // 槽为 0，成员命令接收者拿到空块会 AV（接单系统主窗口创建事件）。
    bool is_library_box = false;
    std::uint32_t box_type_code = 0;
    std::uint32_t box_ctor = kNoLifecycleCommand;
    std::uint32_t box_dtor = kNoLifecycleCommand;

    // W20c3b：全局/程序集成员数组。槽仍为 4B 块指针（offset 指向槽），
    // 紧随其后的 4B 为“堆块所有权”标志（运行期清零/置 1）。
    //   symbol+0  槽：块指针
    //   symbol+4  所有权标志（1 = 槽指向 _krnl_MMalloc 分配的堆块）
    //   symbol+array_block_offset..：定长数组块 [nDims][dims...][elements]
    // array_owned_offset / array_block_offset 都是**符号相对**偏移
    // （COFF 符号本身已指向 variable.offset）。
    bool is_array = false;
    bool is_dynamic = false;  // 声明维长含 0：运行期由数组命令分配
    ValueType element_type = ValueType::Int;
    std::uint32_t array_element_count = 0;
    std::uint32_t array_data_offset = 0;  // 块首到首元素
    std::uint32_t array_block_offset = 0;  // 符号到块首（固定数组）
    std::uint32_t array_block_size = 0;
    std::uint32_t array_owned_offset = 4;  // 符号+4
    std::vector<std::uint32_t> array_dim_lens;
    // 组件型支持库对象（LDT_WIN_UNIT）元素数组：元素步长 8B
    // {obj@+0, unit@+4}，整块零初始化，元素非拥有、无逐元素构造/析构。
    bool array_element_is_component = false;

    // C25-1：该数据槽只在发布期死分支/被删除命令里被引用。槽仍要放置
    // （死分支代码会发射并引用符号），但启动构造与退出清理必须跳过，
    // 对齐 ECL（死分支运行期不执行，未引用静态局部不构造/不析构）。
    bool suppress_lifecycle = false;
};

struct ProgramDataLayout {
    std::vector<std::uint8_t> data;  // 零初始化数据区
    std::vector<DataVariable> variables;
    std::unordered_map<std::uint32_t, std::size_t> by_tag;
    // W20c1：全程序结构布局（按 TypeDecl 声明顺序）。
    std::vector<StructLayout> structs;
    std::unordered_map<std::uint32_t, std::size_t> struct_by_code;
    // W20c2a：全程序类布局（按程序集声明顺序；仅 0x49 类程序集）。
    std::vector<ClassLayout> classes;
    std::unordered_map<std::uint32_t, std::size_t> class_by_code;
    // 布局期警告（供 method_codegen 通过 warning 通道输出；组件型字段
    // 已按 ECL 实测 8B 槽布局，不再产生警告）。warnings_sink 记录已经
    // 收到这些警告的 vector 地址：窗口工程会先用一个探测用 vector 调
    // generate_method（其内容随后丢弃），正式发射使用另一个 vector，
    // 因此按 sink 地址去重而不是只报一次。
    std::vector<std::string> warnings;
    mutable const void* warnings_sink = nullptr;

    const DataVariable* find(std::uint32_t tag) const noexcept {
        const auto found = by_tag.find(tag);
        return found == by_tag.end() ? nullptr : &variables[found->second];
    }
    const StructLayout* find_struct(std::uint32_t type_code) const noexcept {
        const auto found = struct_by_code.find(type_code);
        return found == struct_by_code.end() ? nullptr
                                            : &structs[found->second];
    }
    const ClassLayout* find_class(std::uint32_t type_code) const noexcept {
        const auto found = class_by_code.find(type_code);
        return found == class_by_code.end() ? nullptr
                                           : &classes[found->second];
    }
};

// 第三方/模块库「盒式对象」类型判定（非元素/非组件、high>=2 且类型
// 命令表含 CMD_INFO.state bit9 构造命令）。与 DataVariable::is_library_box
// 同一规则；方法局部变量复用该判定（ECL 对局部库对象同样自动构造/析构）。
struct SupportBoxInfo {
    std::uint32_t type_code = 0;
    std::uint32_t ctor = kNoLifecycleCommand;
    std::uint32_t dtor = kNoLifecycleCommand;
    // CMD_INFO.state bit7（对象复制/克隆命令，如 e2ee `克隆对象`）：
    // ECL 盒式对象变量整体赋值 `a ＝ b` 走 MMalloc(4) + 复制命令克隆
    // 源对象，不是 4B 浅拷贝。
    std::uint32_t copy = kNoLifecycleCommand;
};

// 命中时填充 out 并返回 true；否则返回 false（类型不是盒式对象/元数据
// 不可用，调用方按普通标量兜底）。
bool find_support_box_info(const ast::Program& program,
                           std::uint32_t type_code, SupportBoxInfo* out);

// 构建全程序数据布局：先全局变量，再按程序集顺序排列成员变量。
// 变量 TAG 重复视为内部错误（绑定阶段应已保证唯一）。
// keep_tags 非空时只放置集合中的变量（W34 LinkPlan 裁剪）；结构/类布局
// 仍按完整声明计算，因为可达方法可能引用任意已保留的成员偏移。
// suppress_lifecycle_tags 中的静态局部照常放置数据槽，但标记
// DataVariable::suppress_lifecycle：启动构造/退出清理跳过（C25-1）。
common::Result<ProgramDataLayout> build_program_data_layout(
    const ast::Program& program,
    const std::unordered_set<std::uint32_t>* keep_tags = nullptr,
    const std::unordered_set<std::uint32_t>* suppress_lifecycle_tags =
        nullptr);

}  // namespace ecxx::codegen
