// ecxx — 返回值/实参编译期类型检查（ECL 10044 / 10022 / 10066）
//
// 规则来源：docs/reference/return-check-plan.md（ECL 1.2.5.7 实测）与
// W11 实参类型探针（%TEMP%\w11_type_audit）：
//   - 10044：表达式类型与目标类型不兼容（返回/实参共用同一兼容矩阵）；
//   - 10022：声明了返回类型，但存在不返回的分支；
//   - 10066：把无返回值的子语句当作数据使用（返回或实参）。
// 兼容矩阵：
//   - 六种数值型（字节/短整数/整数/长整数/小数/双精度）任意互转；
//   - 逻辑/日期/文本/字节集/子程序指针各自只能同类型；
//   - 通用型是标量双向通配（数组不得进入通用型）；
//   - 数组要求元素类型完全一致（数值数组之间也不隐式转换）；
//   - 自定义数据类型/类按类型码精确相等。
// 无法静态确定的类型码 kReturnCheckUnknownType：保守放行（漏报可接受）。
//
// 本模块只读取 AST，不修改它；诊断写入 BindResult。
#pragma once

#include "ast/ast.h"
#include "bind/bind.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ecxx::bind {

// 无法静态确定的类型：保守放行，避免误报（漏报可接受）。
inline constexpr std::uint32_t kReturnCheckUnknownType = 0xFFFFFFFEu;

// 内置类型码（与 ECL 段 5 值类型一致）。
inline constexpr std::uint32_t kTypeGeneric = 0x80000000u;  // 通用型
inline constexpr std::uint32_t kTypeByte = 0x80000101u;     // 字节型
inline constexpr std::uint32_t kTypeShort = 0x80000201u;    // 短整数型
inline constexpr std::uint32_t kTypeInt = 0x80000301u;      // 整数型
inline constexpr std::uint32_t kTypeLong = 0x80000401u;     // 长整数型
inline constexpr std::uint32_t kTypeFloat = 0x80000501u;    // 小数型
inline constexpr std::uint32_t kTypeDouble = 0x80000601u;   // 双精度小数型
inline constexpr std::uint32_t kTypeBool = 0x80000002u;     // 逻辑型
inline constexpr std::uint32_t kTypeDate = 0x80000003u;     // 日期时间型
inline constexpr std::uint32_t kTypeText = 0x80000004u;     // 文本型
inline constexpr std::uint32_t kTypeBinary = 0x80000005u;   // 字节集
inline constexpr std::uint32_t kTypeSubPtr = 0x80000006u;   // 子程序指针
// 变体型（支持库 0x00010031，LIBTYPE:Variant）。ECL 实测只允许
// 变体型↔变体型赋值，且两侧都不能参与比较（10044/10080）。
inline constexpr std::uint32_t kTypeVariant = 0x00010031u;

// 六种数值型（不含逻辑/日期）；兼容 0x80000001 旧编码。
bool is_numeric_type_code(std::uint32_t code) noexcept;
// 是否内置标量类型（通用/数值/逻辑/日期/文本/字节集/子程序指针）。
bool is_builtin_type_code(std::uint32_t code) noexcept;
// 兼容矩阵能可靠判定的类型码：内置/数值/自定义数据类型（0x41）/类程序集
// （0x49）。语句型 0x80000008、变体型 65585、库类型 0x0001xxxx 等未建模
// 类型返回 false，调用方应保守放行（ECL 对它们的赋值/返回规则未实测）。
// B117：语句型作为赋值/返回/实参的**源**已单独取证，源侧判据在 false 时
// 仍路由到 value_type_assignable（只接受 语句型→语句型/通用型）；本谓词
// 的返回值不变，目标侧与其它位置仍沿用保守放行。
bool is_checkable_type_code(std::uint32_t code) noexcept;

inline constexpr std::string_view kReturnTypeMismatchCode = "ECL_10044";
inline constexpr std::string_view kReturnIncompleteCode = "ECL_10022";
inline constexpr std::string_view kReturnVoidValueCode = "ECL_10066";
// ECL 10051：“赋值”/“是否为空”库命令的参数需要直接提供数组或非数组变量。
// 赋值目标是通用型（return_check.cpp）与 `是否为空(通用型)`（bind_check）
// 共用该码；文案与 codegen 的 `emit_inline_is_missing` 逐字一致。
inline constexpr std::string_view kGenericValueRequiredCode = "ECL_10051";
// 复合类型（含变体型）之间不能比较：`错误(10080): 复合类型数据之间不能进行比较。`
inline constexpr std::string_view kReturnCompareComplexCode = "ECL_10080";
// 数组常数（`{}` / `{1.5}` 等非字节集锚点字面量数组）之间只能 `＝/≠`：
// `错误(10082): 数组常数之间只能使用“等于”或“不等于”命令进行比较。`
// （ECL 1.2.5.7 实测，tmp/b100r8 §2.1 `{}＜{}`。）
inline constexpr std::string_view kReturnCompareArrayConstantCode = "ECL_10082";
// `{1, "a"}` 等字面量数组元素类型混合（数值型之间除外）：
// `错误(10039): 常数集中存在不同数据类型的成员。`
inline constexpr std::string_view kArrayMemberMixedCode = "ECL_10039";
// 字面量数组含非常量成员（变量/表达式/嵌套数组）：
// `错误(10040): 未定义错误。`（ECL 1.2.5.7 实测，C2/C4 探针）。
inline constexpr std::string_view kArrayMemberUndefinedCode = "ECL_10040";
// `多项选择` 常量索引越界（<1 或 > 分支数）：
// `错误(10085): “多项选择”命令的索引值参数小于一或超出了所提供参数表范围。`
inline constexpr std::string_view kChooseIndexRangeCode = "ECL_10085";
// 非常量选择器（`选择` 条件/`多项选择` 索引）的各分支类型无法统一：
// `错误(10084): “选择”和“多项选择”命令的各备选参数数据类型必须相同或可以互相转换。`
inline constexpr std::string_view kSelectBranchTypeCode = "ECL_10084";

// ECL 把 `.e`/txt 中“声明类型码 0”的变量视为整数型（默认规则，
// R26-R2 / C27-2 实测）。`ECXX_TYPE_ZERO_AS_INT=0`（或 0/no/false/off）
// 恢复 C27-2 之前的旧行为：类型码 0 当未知/空白表达式保守放行。
bool type_zero_as_int_enabled();

// 静态表达式类型。array=true 表示整个数组（不是元素）。
struct ValueType {
    std::uint32_t code = kReturnCheckUnknownType;
    bool array = false;
    bool array_literal = false;  // `{...}` / `{1, 2}` 字面量数组
    bool void_call = false;      // 无返回值调用（10066）
    // 剩余维数（0=标量；array=true 时 >=1）。动态数组位（类型码
    // 0x20000000 / flags bit3）没有维数信息，按 1 维处理。`Index` 逐层
    // 递减，最后一维下标才返回标量（ECL 多维数组元素赋值检查）。
    std::uint8_t dims = 0;
    // 空字面量数组 `{}`（B100-R8 Q2）。ECL 静态定型为“整数型 数组”：
    // 可赋给字节集/作为字节集字面量参与 `＝/≠`，但不是字节集常量锚点。
    // 追加在末尾，避免既有聚合初始化的字段位置变化。
    bool empty_literal = false;
};

class TypeIndex;

// 赋值/返回/实参共用的兼容矩阵。
// dst_array=true 表示目标为数组（code 为元素类型）。
// index 非空时按类继承链判断类类型（子类 → 父类允许，反向/兄弟拒绝）；
// 为空时类类型只按精确相等（旧行为）。
bool value_type_assignable(const ValueType& src, std::uint32_t dst_code,
                           bool dst_array,
                           const TypeIndex* index = nullptr);
bool value_type_compatible(const ValueType& src, const ValueType& dst,
                           const TypeIndex* index = nullptr);

// 控件/窗口属性探测结果（ECL 窗口单元属性表）。
struct PropertyProbeResult {
    // 属性值类型。UD_DATE_TIME → 日期时间型；UD_TEXT → 文本型（B101 S5：
    // `编辑框1.内容 ＝ 1` / `按钮1.标题 ＝ 1` → ECL 10044 整数型→文本型）。
    // 其余类型本轮不做静态建模，保持 kReturnCheckUnknownType（保守放行）。
    std::uint32_t type_code = kReturnCheckUnknownType;
    bool readonly = false;   // UNIT_PROPERTY::m_wState bit2
    std::string type_name;   // 控件/窗口类型名（诊断用，如“画板”）
};

// 支持库类型元数据探测结果（B100 R3 Q1/Q2）。由 bind 按工程声明的库
// 短名从本机 .fne/.fnr 读取；未声明/元数据不可解析时 is_library_type=false，
// 调用方必须保守放行（未知类型不误报）。
struct LibraryTypeProbeResult {
    bool is_library_type = false;  // 类型码解析到已加载库类型
    bool is_enum = false;          // libmeta DataTypeInfo.state & 0x00400000
    std::string name;              // 库类型中文名（诊断文案用）
};

struct ReturnCheckOptions {
    // 库命令返回类型查询：返回 0 = 无返回值，kReturnCheckUnknownType =
    // 未知（保守放行）。缺省时所有库命令按未知处理。
    std::function<std::uint32_t(std::uint16_t lib, std::uint32_t index)>
        lib_command_ret_type;
    // 支持库类型元数据查询（B100 R3 Q1/Q2）：
    //   - `－ × ÷ ＼ ％` 与 `＋` 的非数值操作数判定需要“库类型且非枚举”；
    //   - 诊断源类型需要 libmeta 中文原名（“变体型”/“字体”/“链表”等）。
    // 缺省时库类型按未知处理，两个运算符检查都保守放行。
    std::function<LibraryTypeProbeResult(std::uint32_t)> library_type_probe;
    // 控件/窗口属性查询：receiver_type_code + 属性名 → 类型/只读位。
    // 由 bind 层按本机库元数据提供；缺省时属性类型/只读检查保守跳过。
    std::function<PropertyProbeResult(std::uint32_t receiver_type_code,
                                      std::string_view member_name)>
        property_probe;
    // 支持库组件型（LDT_WIN_UNIT，LIB_DATA_TYPE_INFO.state bit6）探测：
    // 类型码 → libmeta 类型中文名；非组件型/不可解析返回空串。由 bind 按
    // 需读取本机 .fne 元数据提供（不依赖 tools/libmeta/*.json）。只有**两侧
    // 都可解析为组件型**时才做精确相等比较；缺省/一侧失败保持保守放行。
    std::function<std::string(std::uint32_t)> component_type_name;
    // 文本 AST 没有文件路径时用于诊断定位。
    std::string source_name;
    // true：跳过可达性门控，检查全部方法（仅供显式严格模式）。
    bool check_unreachable = false;
    // 额外的可达根（Program.methods 下标）；DLL 公开导出等显式根。
    std::vector<std::uint32_t> extra_roots;
    // B100 R6 Q1：窗口事件方法根。参数是可达方法中静态 `载入 (窗口X)`
    // 第 1 实参的窗口引用（TAG 优先、名字回退；两者都可能为 0/空），返回
    // 窗口 X 在 0x0A/form 事件表中绑定的方法 TAG。ECL 只把**被可达载入
    // 引用的窗口**的事件方法当作编译根；未载入窗口、普通公开/私有/类
    // 方法都不是根。缺省（空回调）= 不加入窗口事件根。
    std::function<std::vector<std::uint32_t>(std::uint32_t tag,
                                             std::string_view name)>
        window_event_methods;
    // B123：事件方法 TAG 判定（窗口/控件/菜单 0x0A / form 事件表绑定）。
    // 事件方法的返回类型来自事件签名（如逻辑型），不是源码显式声明的返回
    // 类型；ECL 接受事件方法的空白 `返回 ()`（舟山/上海实测）。缺省（空）
    // = 不认为任何方法是事件方法，普通方法仍按 10044 拒绝空白返回。
    std::function<bool(std::uint32_t)> event_method_tags;
    // 预计算的可达方法集合（0/1，下标同 program.methods）。非空且尺寸
    // 匹配时直接复用，避免调用检查与返回检查各做一次可达性 BFS。
    const std::vector<std::uint8_t>* reachable = nullptr;
    // 程序集旧 TAG → 新 TAG（BindResult::assembly_tag_aliases）。txt 路径
    // 类程序集从 0x49 占位空间改分配时，类型码仍是旧值，需要该映射解析
    // 类名与继承链。
    const std::unordered_map<std::uint32_t, std::uint32_t>* type_aliases =
        nullptr;
    // 声明类型码 0 的变量按 ECL 视为整数型（默认开启，C27-2）。
    // 回退：环境变量 ECXX_TYPE_ZERO_AS_INT=0 或显式置 false。
    bool type_zero_as_int = type_zero_as_int_enabled();
    // C40-2/C40-2b：当前方法的变量 TAG → Program.vars 下标（参数/局部）。
    // `.e` 允许不同方法复用同一 TAG，而全局 var_by_tag 只保留首个映射；
    // 调用检查与 check_returns 逐方法设置该指针，表达式类型推断优先按
    // 方法作用域取声明。nullptr = 不做方法级解析（保持全表映射）。
    const std::unordered_map<std::uint32_t, std::uint32_t>*
        method_var_by_tag = nullptr;
    // P5：调用方（bind::Symbols）已构建的整张方法级变量索引，内容与
    // build_tables 构建的完全相同（仅登记 tag != 0 的参数/局部，按声明
    // 顺序首个同名 TAG 胜出）。尺寸与 program.methods 一致时直接复用，
    // check_returns 不再重建该索引；nullptr = 自建。
    const std::vector<std::unordered_map<std::uint32_t, std::uint32_t>>*
        method_var_by_tag_table = nullptr;
    // B101 S5：窗口控件/菜单单元 TAG → 支持库单元类型码（BindOptions::
    // control_types）。文本行预绑定后的接收者是 `RefKind::Variable + 控件
    // TAG`，Symbols 变量表里没有它；类型推断必须经此表拿到单元类型，
    // 才能让属性赋值（`编辑框1.内容 ＝ 1`）按 ECL 报 10044。nullptr/未命中
    // 保持未知（保守放行）。
    const std::unordered_map<std::uint32_t, std::uint32_t>* control_types =
        nullptr;
};

// 类型码是否可解析为支持库组件型（LDT_WIN_UNIT）。未提供探测回调或库/类型
// 下标不可解析时返回 false（调用方保守放行）。
bool is_component_type_code(const ReturnCheckOptions& options,
                            std::uint32_t code);

// 可达性门控：根 = 精确名 `_启动子程序` + extra_roots + 被可达 `载入`
// 引用的窗口的事件方法（ReturnCheckOptions::window_event_methods），沿
// 用户方法调用闭包传播。没有 `_启动子程序` 时不存在启动根（ECL 行为：
// 不检查任何方法体，也不回退第一个方法或 `启动子程序`）。ECL 只检查实际
// 参与编译（可达）的方法；赋值/实参/返回类型检查共用该集合。
// check_unreachable=true 时返回全 1。
std::vector<std::uint8_t> compute_reachable_methods(
    const ast::Program& program, const ReturnCheckOptions& options);

// 表达式类型索引：一次建立 TAG→声明/类型映射，供返回检查与调用检查共用。
// 不可拷贝；可在栈上持有。
class TypeIndex {
public:
    explicit TypeIndex(
        const ast::Program& program,
        const std::unordered_map<std::uint32_t, std::uint32_t>* type_aliases =
            nullptr);
    ~TypeIndex();
    TypeIndex(TypeIndex&&) noexcept;
    TypeIndex& operator=(TypeIndex&&) noexcept;
    TypeIndex(const TypeIndex&) = delete;
    TypeIndex& operator=(const TypeIndex&) = delete;

    ValueType infer(const ReturnCheckOptions& options, ast::ExprId id) const;

    // 变量/成员 TAG → 声明类型码（未知返回 kReturnCheckUnknownType）。
    // method_scope（C40-2b）：当前方法的 TAG → 声明下标；提供时优先于
    // 全表首映射，供不同方法复用同一 TAG 的场景使用。
    std::uint32_t variable_type(
        std::uint32_t tag,
        const std::unordered_map<std::uint32_t, std::uint32_t>* method_scope =
            nullptr) const;
    bool variable_is_array(
        std::uint32_t tag,
        const std::unordered_map<std::uint32_t, std::uint32_t>* method_scope =
            nullptr) const;

    // 类继承兼容：src 与 dst 同类或 src 沿程序集 base 链派生自 dst。
    // 仅对类类型码生效；结构/类之外返回 false（调用方仍先做精确相等）。
    // 类类型码无法解析到程序集时（txt check 路径 0x49/0x09 TAG 空间不一致）
    // 保守返回 true，避免误拒 ECL 能编译的工程。
    bool class_compatible(std::uint32_t src, std::uint32_t dst) const;

    // 类型码 → ECL 文案（整数型/文本型/自定义类型名/类型码[...]）。
    std::string type_name(std::uint32_t code) const;
    // 含数组后缀的显示名：`整数型 数组`。数值字面量数组按元素类型显示
    //（ECL 实测：`{}`→整数型 数组，`{1, 2}`→字节型 数组，
    // `{1.5}`→双精度小数型 数组，B100-R8 Q2）。
    std::string display_name(const ValueType& type) const;
    // 带 libmeta 组件类型名解析的显示名：组件型优先返回库类型中文名
    //（“组合框”/“编辑框”），其余退回 display_name。options 缺省探测时
    // 与 display_name 完全一致。
    std::string display_name(const ValueType& type,
                             const ReturnCheckOptions& options) const;

    // P5：内部复用接口（return_check.cpp 内使用）。check_returns 已为
    // 同一个 program 构建符号表时，通过 SharedTables::make 让 TypeIndex
    // 共享该表，避免一次重复建表。
    struct SharedTables;

private:
    struct Impl;
    explicit TypeIndex(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

// 批 49：check_returns 内部拆分计时（仅 ECXX_STAGE_TRACE 时由调用方输出）。
//   build_tables_ms  = 符号/变量作用域表 + TypeIndex + 可达性预计算
//   check_methods_ms = 逐方法体检查（数组/类型/返回完备性）
struct ReturnCheckTimings {
    double build_tables_ms = 0;
    double check_methods_ms = 0;
};

// 对 program 做返回值检查；诊断追加到 result 并计入 stats.errors。
void check_returns(const ast::Program& program,
                   const ReturnCheckOptions& options, BindResult& result,
                   ReturnCheckTimings* timings = nullptr);

// 由 bind.cpp 实现：内部建立符号表以解析库命令返回类型（.e 直接 exe
// 通路使用）。不修改 program，不做完整引用校验。
void check_returns_with_libraries(const ast::Program& program,
                                  const BindOptions& options,
                                  BindResult& result);

}  // namespace ecxx::bind
