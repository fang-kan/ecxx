// ecxx — 绑定（整理）内部共享声明（批 56 纯移动拆分）
//
// 本文件由原 src/bind/bind.cpp 的匿名 namespace 拆分而来：
// 常量、符号表类型与跨 TU helper 声明集中于此；定义见同目录 bind_*.cpp。
// 所有名称位于 ecxx::bind::bind_detail，避免与其它 TU 的匿名 namespace
// helper 冲突。
#pragma once

#include "bind/bind.h"

#include "bind/module_import.h"
#include "bind/return_check.h"
#include "bind/stage_trace.h"

#include "ast/visit.h"
#include "common/encoding.h"
#include "common/file_io.h"
#include "common/hex.h"
#include "common/text_util.h"
#include "libmeta/reader.h"
#include "model/module_public.h"
#include "model/module_segment.h"

#include <algorithm>
#include <array>
#include <chrono>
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

namespace ecxx::bind {
namespace bind_detail {

constexpr std::uint16_t kLibUser = 0xFFFEu;
constexpr std::uint16_t kLibDll = 0xFFFDu;

const char* const kNotFound = "BIND_NOT_FOUND";
const char* const kAmbiguous = "BIND_AMBIGUOUS";
const char* const kReceiverUnknown = "BIND_RECEIVER_UNKNOWN";
const char* const kDeclDuplicate = "DECL_DUPLICATE";
// C40-1：ECL 1.2.5.7 名称连接阶段对已实测的重复声明使用专用码
// （tests/fixtures/r33-diagnostics/README.md）：
//   - 重复子程序/方法 → 错误(10128) 发现重复的子程序或方法名称“X”
//     （tmp/r33-r1/ecl_dup.log）
//   - 重复全局变量   → 错误(10134) 发现重复的全局变量名称“X”
//     （tmp/r33-r1/ecl_dupg.log）
//   - 重复 DLL 命令  → 错误(10131) 发现重复的DLL命令名称“X”
//     （docs/reference/b18-t2e-toolchain.md §缺陷 4，ECL 实测）
//   - 重复数据类型   → 错误(10129) 发现重复的自定义数据类型名称“X”
//     （B104：模块公开导出/跨模块同名的声明表重复也致命，
//      docs/reference/b104-consumer-fatal-probes.md §0/§3.1/§5）
// 其余重复声明（常量/程序集、参数/局部与成员冲突等）没有 ECL 码证据，
// 继续使用 DECL_DUPLICATE。
const char* const kEclDuplicateDll = "ECL_10131";
// 用户决策（2026-12-03）：DLL 命令等价于全局静态方法，与任一子程序共享
// 同一命名空间。DLL 命令与子程序（含事件子程序、导入模块公开方法）同名
// 一律报错。ECL 无对应码，使用独立声明码，check/exe 同码。
const char* const kDeclDllMethodDuplicate = "DECL_DLL_METHOD_DUPLICATE";
const char* const kEclDuplicateMethod = "ECL_10128";
const char* const kEclDuplicateGlobal = "ECL_10134";
const char* const kEclDuplicateType = "ECL_10129";
const char* const kEclDuplicateAssembly = "ECL_10130";
// 批73：同一方法内参数/局部变量重名 → ECL 10138。
// 实测（2026-11-19，D:\e\ecl 1.2.5.7）：
//   局部+局部同名：`错误(10138): 发现子程序参数或局部变量名称“x”与子程序
//                   另一局部变量重名。`（编译失败）
//   参数+局部同名：ECL 仅警告同文案并继续编译；按 CLAUDE.md 验收口径第 0 条
//                   ecxx 仍拒绝，但码值与文案沿用同一 10138 类别。
const char* const kEclDuplicateLocal = "ECL_10138";
// 2026-12-19（错误代码对拍）：参数与参数重名 ECL 报 10137：
//   `错误(10137): 发现子程序参数或局部变量名称“a”与子程序另一参数重名。`
// 参数与局部/局部与局部仍走 10138（ECL 对参数+局部只警告，ecxx 更严格）。
const char* const kEclDuplicateParam = "ECL_10137";
// 同一程序集内程序集变量重名 → ECL 10135：
//   `错误(10135): 发现程序集变量名称“g”与程序集另一变量重名。`
const char* const kEclDuplicateAssemblyVar = "ECL_10135";
// 常量（或资源）重名 → ECL 10133：
//   `错误(10133): 发现重复的常量或资源名称“c”。`
const char* const kEclDuplicateConst = "ECL_10133";
// 2026-11-27：类程序集中未标 `公开` 的方法不允许被其它程序集调用 →
//   错误(10123): 指定方法“取值”未被公开，不能在外部被调用。
// ECL 1.2.5.7 实测（最小工程 tmp/clsvis，类方法 取值 无 公开，另一程序集
// `c.取值()` 调用，ECL 进程 rc=127），全量 selfhost/ecxx.e 同样命中。
const char* const kEclPrivateMethod = "ECL_10123";
// B99 Q3：语句型（条件语句型 0x80000008）形参传入整个数组或结构/类
// （非系统基本类型）→ 错误(10024)。ECL 1.2.5.7 实测文案固定：
//   错误(10024): 子语句参数未返回数据或返回了非系统基本类型或数组型数据。
// 证据：docs/reference/b99-diag-probes.md §4。
const char* const kStatementArgNotBasic = "ECL_10024";
const char* const kTagDuplicate = "BIND_TAG_DUPLICATE";
// C23-2：ECL 模块导入生成的内部平坦程序集名（0x09 模块空间，每个依赖模块
// 一份）。它不是用户命名空间的一部分，判重时必须豁免；用户声明使用正常
// 程序集名时仍按 CLAUDE.md 验收口径第 0 条报 DECL_DUPLICATE。
constexpr std::string_view kHiddenTempModuleName = "__HIDDEN_TEMP_MOD__";
const char* const kTagKind = "BIND_TAG_KIND";
const char* const kTagInvalid = "BIND_TAG_INVALID";
const char* const kTagRange = "BIND_TAG_RANGE";
// 0x500 有名字、声明表没有对应 TAG：模块符号，代码生成留待 W22。
const char* const kModuleSymbol = "BIND_MODULE_SYMBOL";
// W13c 伪装代码：无 TAG 文本行（flags=0x40）或 RawStmt 进入严格编译。
// t2e 容错时仍降级为 warning（由 options.tolerant 统一处理），
// parse_txt 自己也会给出 PARSE_DISGUISED_CODE 警告。
const char* const kDisguisedCode = "PARSE_DISGUISED_CODE";
// R24-C4：ECL 的真实规则不是“基类含程序集变量 + 派生源协变”，而是
// “通过派生类静态类型访问祖先类声明的程序集变量”（docs/reference/
// b24-language-10008.md §1.2 实测，黄金标准 1.2.5.7）：
//   显式成员 `c.n` / `p.n` / `arr[i].n` → 错误(10008) 空成员名；
//   派生类方法内裸名 `n`                → 错误(10006) 空变量名。
// 继承协变赋值本身 ECL 全部接受，不得据此收紧（return_check 不动）。
const char* const kInheritedMemberNotFound = "ECL_10008";
const char* const kInheritedVariableNotFound = "ECL_10006";
// B101：有名 `.数据类型` 无成员变量。ECL 消费者在名称连接阶段报
//   错误(10013): 自定义数据类型“X”无成员变量。
// （docs/reference/b101-consumer-diag-probes.md §5.3）。
const char* const kEmptyDataType = "ECL_10013";
// C40-3：字节集成员数组“元素再取字节”的静态拒绝。ECL 1.2.5.7 与 ecxx
// 都会在运行期挂起（r33-diagnostics-arrays §2.3），不复刻挂起；只在声明
// 维数静态可知且下标层数超过维数时拒绝。专用稳定码，不借用 10044。
const char* const kBinaryMemberDoubleIndex = "ECL_BIN_ARRAY_DOUBLE_INDEX";
constexpr std::uint32_t kNoAssemblyIndex = UINT32_MAX;
// W11：参数诊断统一为 ECL 100xx 错误码（规则/文案见
// docs/reference/return-check-plan.md 与 W11 探针，2026-11-09 实测）：
//   10042 调用子程序参数太少；10041 调用子程序参数过多；
//   10054 调用 DLL 命令参数过多；
//   10045 调用库命令参数过多；10043 子程序参数不能接受空数据；
//   10056 DLL 命令参数不能接受空数据；10048 库命令参数不能接受空数据；
//   10044 类型不匹配（含“标量 → 数组”）。
// 接受/拒绝判定不变；只有 code/message 对齐 ECL。
// 批73：DLL 命令省略尾部实参时 ECL 不报“参数太少”，而是按最后一个声明
// 参数报 10056（实例：3 参只传 1 参 → “参数 3 不能接受空数据”）；ecxx
// 同步改为 10056，从未观测到 ECL 10055。
const char* const kArgTooFew = "ECL_10042";
const char* const kArgTooMany = "ECL_10041";
// W30 实测标量/数组参考参数都接受非左值，ARG_REF_REQUIRED 当前不再产生。
const char* const kArgRefRequired = "ARG_REF_REQUIRED";
const char* const kArgArrayRequired = "ECL_10044";
const char* const kArgTypeMismatch = "ECL_10044";
// ECL 10052：`取命令行` 的 bit3 形参（krnln 唯一 bit3 + 具体文本型元素）
// 收到“直接变量但基类型非文本型”（标量/数组/元素/形参均同）时报告；
// 通用型/非直接变量仍走 10050（B100-R4 Q2，tmp/b100r4/q2_table.txt）。
const char* const kLibArgVarTypeMismatch = "ECL_10052";
// ECL 10157：`交换变量` 两个变量参数的数据类型必须完全一致。数组只比较
// 元素类型（定长/动态/维数不同的同元素数组可交换，ECL 实测）。
const char* const kSwapTypeMismatch = "ECL_10157";
// ECL 10159：`强制交换变量` 两个变量参数的数据尺寸不一致（B100-R4 Q1：
// 算术表达式临时值按 8B 双精度参与尺寸判定，tmp/b100r4/q1_swap.tsv）。
const char* const kSwapSizeMismatch = "ECL_10159";
// ECL 10073/10074：`是否为空` 只接受“子程序参数变量”，且参数须设置
// “可空”标志（B100-R4 Q1，tmp/b100r4/q1_203.tsv）。
const char* const kIsMissingParamOnly = "ECL_10073";
const char* const kIsMissingNotNullable = "ECL_10074";
// 必填参数显式省略（空实参）。
const char* const kArgEmptyRequired = "ECL_10048";
const char* const kDllTooMany = "ECL_10054";
const char* const kUserEmptyRequired = "ECL_10043";
const char* const kDllEmptyRequired = "ECL_10056";
const char* const kLibTooMany = "ECL_10045";
// CMD_INFO.state 的隐藏成员命令位：bit2 HIDED(0x04)。这些命令不是可按名
// 调用的成员命令（ECL 1.2.5.7 实测：eCalc `复矩阵相乘` state 0xc004 /
// eGrid `客户区背景颜色` 0x4 / RegEx `构造函数` 0xe204 / 变体型 `复制`
// state 0x8084 均报 36）。注意 bit8/bit9 单用（e2ee `析构对象` 0x100、
// krnln `清除` 0x8100、EXML `释放` 0xc100）或 bit7 单用（e2ee `克隆对象`
// 0x80）ECL 仍按名解析（分别报 10101 / 可调用），不得隐藏。
inline constexpr std::uint32_t kHiddenMemberCommandStateMask = 0x04u;
// B101 S5 旧注释保留历史名称（成员命令参数过多已按 ECL 1.2.5.7 实测
// 统一为 10045；此常量不再用于诊断）。
const char* const kLibMemberTooMany = "ECL_39";
// ECL 10002：平坦子程序/无关程序集用隐式 self 调类方法。ECL 实测
// `错误(10002): 指定子程序或类方法名称“取数”未找到。`——类方法只有
// 在当前类（或派生类）方法体内省略接收者时才等价于 self.方法()。
const char* const kMethodWithoutReceiver = "ECL_10002";
// ECL 10029：裸名命中支持库**成员命令**但没有接收者。成员命令优先于
// 同名 0x0C 模块方法（§4 实测：模块导出“取窗口句柄”时消费者裸调用会被
// ECL 解析为 krnln #215 并报 10029，而不是调用模块方法）。
const char* const kMemberCommandNoReceiver = "ECL_10029";
// 组件返回值的链式接收者 `f().命令()`：ECL 1.2.5.7 编译挂起（-9）且不
// 产出 OBJ，没有可用 ABI 证据（docs/reference/component-return-remaining.md
// §5）。`.e` 解析层不把 CallExpr 认作 bare receiver，绑定阶段必须给出
// 专用诊断，不能误报成 10029“必须通过对象调用”，也不能推进 codegen。
const char* const kChainReceiverNoAbi = "ECL_CHAIN_RECEIVER";
std::string text_of(const ast::Program& program, ast::StringId id);
std::string hex_tag(std::uint32_t tag);
// ---------- 声明符号 ----------

struct VarSymbol {
    std::uint32_t index = 0;  // Program.vars 下标
    std::uint32_t tag = 0;
    std::uint32_t type = 0;
    std::uint32_t flags = 0;
    std::uint8_t dims = 0;
};

struct MethodSymbol {
    std::uint32_t index = 0;
    std::uint32_t tag = 0;
    std::uint32_t owner = 0;
};

struct ConstSymbol {
    std::uint32_t index = 0;
    std::uint32_t tag = 0;
};

struct TypeSymbol {
    std::uint32_t index = 0;
    std::uint32_t tag = 0;
};

struct DllSymbol {
    std::uint32_t index = 0;
    std::uint32_t tag = 0;
};

struct AssemblySymbol {
    std::uint32_t index = 0;
    std::uint32_t tag = 0;
    std::uint32_t base = 0;
};

struct WindowSymbol {
    std::uint32_t index = 0;
    std::uint32_t tag = 0;
};

struct LibArg {
    std::string name;
    std::uint32_t type = 0;
    std::uint32_t state = 0;

    // ARG_INFO.state：**可省略 = bit1 `AS_DEFAULT_VALUE_IS_EMPTY`**，不是
    // bit0 `AS_HAS_DEFAULT_VALUE`（位定义见 docs/e-language/07-支持库开发与
    // SDK.md §2.4）。ECL 1.2.5.7 实测（docs/reference/strict-param-checks.md
    // §12，2026-11-27）：只有 bit1 才构成省略许可——
    //   寻找文本 4 参 state=0/0/2/1 → 第3可省、第4必填；
    //   信息框   4 参 state=0/1/2/2 → 第2必填、第3/4可省；
    //   数值到格式文本 3 参 state=0/2/1 → 第2可省、第3必填；
    //   取文本中间 3 参 state=0/0/0 → 全必填。
    // 若把 bit0 也算可省略，会误放行 ECL 必报 10048 的 `寻找文本("abc","b")`
    // /`信息框("hi")`/`数值到格式文本(1.5,2)`（§11）。
    bool optional() const noexcept { return (state & 2u) != 0; }
    bool receive_var() const noexcept { return (state & 4u) != 0; }
    // 严格数组位：RECEIVE_VAR_ARRAY / RECEIVE_ARRAY_DATA。
    bool receive_array() const noexcept { return (state & 0x28u) != 0; }
};

struct LibCommand {
    std::uint16_t lib = 0;
    std::uint32_t index = 0;
    std::string name;
    std::string eg_name;
    std::string short_name;
    std::int16_t category = 0;
    std::int32_t arg_count = 0;
    std::uint16_t reserved = 0;
    std::uint16_t state = 0;
    std::uint32_t ret_type = 0;
    bool member = false;
    bool has_impl = false;
    std::vector<LibArg> args;

    bool varargs() const noexcept { return (state & 0x20u) != 0; }
};

struct LibConstant {
    std::uint16_t lib = 0;
    std::uint32_t index = 0;
    std::string name;
    std::string eg_name;
    std::string short_name;
};

struct LibType {
    std::uint16_t lib = 0;
    std::uint32_t index = 0;
    std::string name;
    std::string eg_name;
    std::int32_t element_count = 0;
    std::vector<std::uint32_t> cmd_indices;
    // 元素型对象的数据成员表（LIB_DATA_TYPE_ELEMENT）。指向 lib_infos 中
    // 稳定存活的具体类型；绑定只按元数据登记成员名，不按库名/类型名特判。
    const libmeta::DataTypeInfo* meta = nullptr;
};

// C25-3：DLL TAG 是否落在 `.e` 自身 0x0C 模块记录的 0x0A 空间区间内
// （定义见 bind_check.cpp）。B100-R8 Q4：模块导入自带的声明不进入消费者
// 重复检查，判重时用同一口径排除。
bool dll_tag_in_module_records(std::uint32_t tag);

// B101：tag 是否落在 `.e` 自身 0x0C 模块记录的任一空间区间内（不限
// 空间）。非 IDE t2e 消费者的模块声明桩会按记录区间复用消费者 TAG
// （不经 preserve_tag），判重/选择时同样视为“模块导入符号”。
bool tag_in_module_record_space(std::uint32_t tag);

// 模块导入合成的隐藏内部名 `__ecmod<序号>_<kind>_<HEX8>`（定义见
// bind_symbols.cpp）。B100-R8 Q4：这些程序集属于模块内部容器，其同名
// 方法（模块自身重复子程序）不进入消费者命名空间判重（ECL 对含重复
// 子程序的 `.ec` rc=1 接受）。只接受严格格式，不误伤用户同名符号。
bool is_hidden_internal_name(std::string_view name);

// 声明/库符号表。TAG 索引在 build 后不可变。
class Symbols {
public:
    const ast::Program* program = nullptr;

    std::vector<VarSymbol> vars;
    std::unordered_map<std::uint32_t, std::uint32_t> var_by_tag;
    std::unordered_map<std::uint32_t, std::uint32_t> method_by_tag;
    std::unordered_map<std::uint32_t, std::uint32_t> const_by_tag;
    std::unordered_map<std::uint32_t, std::uint32_t> type_by_tag;
    std::unordered_map<std::uint32_t, std::uint32_t> dll_by_tag;
    std::unordered_map<std::uint32_t, std::uint32_t> assembly_by_tag;
    std::unordered_map<std::uint32_t, std::uint32_t> window_by_tag;
    // 窗口自身/对象 TAG → 窗口程序集 TAG（6.1）。窗口接收者的成员命令
    // 要解析到窗口程序集方法；expr_type 对窗口仍返回自身 TAG（控件/属性
    // 路径不变），只在 collect_type_members 未命中时回退到该映射。
    std::unordered_map<std::uint32_t, std::uint32_t> window_asm_by_self_tag;
    std::unordered_set<std::uint32_t> member_tags;
    // 严格 t2e 原 TAG 绑定（R14-6）：同一 TAG 被多个同类声明占用时，
    // 不能用 TAG 唯一命中直接绑定；按名逻辑继续给出歧义诊断。
    // key = (TagSpace << 32) | tag，空间见 tag_space()。
    std::unordered_set<std::uint64_t> duplicate_tag_keys;

    static std::uint64_t tag_key(std::uint8_t space, std::uint32_t tag) {
        return (static_cast<std::uint64_t>(space) << 32) | tag;
    }
    bool tag_is_duplicate(std::uint8_t space, std::uint32_t tag) const {
        return duplicate_tag_keys.find(tag_key(space, tag)) !=
               duplicate_tag_keys.end();
    }

    // 严格 t2e 原 TAG 绑定的声明空间。
    enum TagSpace : std::uint8_t {
        kTagVar = 1,
        kTagMethod = 2,
        kTagConst = 3,
        kTagType = 4,
        kTagDll = 5,
        kTagAssembly = 6,
        kTagWindow = 7,
    };

    std::vector<MethodSymbol> methods;

    // 模块导入分配的 TAG（BindOptions.preserved_tags）。导入符号在 t2e 输出
    // 前会被降级为内部，再次作为模块被消费时不得重新进入名字空间。
    std::unordered_set<std::uint32_t> imported_tags;

    // B101：模块导入的 TAG 空间区间，按模块导入顺序排列
    // （BindOptions::imported_module_spaces）。跨模块同名同签名方法/常量
    // 的 ECL 选择规则需要“候选属于哪个模块”。
    std::vector<std::vector<ModuleTagSpace>> imported_module_spaces;

    // tag 所属模块在 imported_module_spaces 中的下标；未命中返回 UINT32_MAX。
    // B101：`.e` 消费者把模块导出写成 19B 声明桩时 TAG 复用 0x0C 记录的
    // 声明空间（不在 importer 新分配的空间里）；按记录顺序回退，让跨模块
    // 同名方法/常量仍能按“最后一个模块”裁决。
    std::uint32_t module_index_for_tag(std::uint32_t tag) const {
        if (tag == 0) return UINT32_MAX;
        for (std::size_t module = 0; module < imported_module_spaces.size();
             ++module) {
            for (const ModuleTagSpace& space : imported_module_spaces[module]) {
                if (module_range_contains(space.tag, space.count, tag)) {
                    return static_cast<std::uint32_t>(module);
                }
            }
        }
        const model::ModuleInfo* info = model::active_module_info();
        if (info != nullptr) {
            for (std::size_t module = 0;
                 module < info->modules.modules.size(); ++module) {
                for (const model::ModuleSpace& space :
                     info->modules.modules[module].spaces) {
                    if (space.count == 0 || (space.tag & 0x00FFFF00u) == 0) {
                        continue;
                    }
                    if (module_range_contains(space.tag, space.count, tag)) {
                        return static_cast<std::uint32_t>(module);
                    }
                }
            }
        }
        return UINT32_MAX;
    }

    std::unordered_map<std::string, std::vector<std::uint32_t>> method_names;
    std::unordered_map<std::string, std::vector<std::uint32_t>> const_names;
    std::unordered_map<std::string, std::vector<std::uint32_t>> type_names;
    std::unordered_map<std::string, std::vector<std::uint32_t>> dll_names;
    std::unordered_map<std::string, std::vector<std::uint32_t>> window_names;

    // method index → 名字 → tags
    std::vector<std::unordered_map<std::string, std::vector<std::uint32_t>>>
        locals_by_method;
    std::vector<std::unordered_map<std::string, std::vector<std::uint32_t>>>
        params_by_method;
    // C40-2：方法级变量 TAG → Program.vars 下标（该方法自己的参数/局部）。
    // `.e` 允许不同方法复用同一 TAG（见 build 的 var_method_scope），而
    // var_by_tag 只保留首个映射；带类型的调用检查必须按当前方法查询，
    // 否则第二个方法的同 TAG 局部会看到另一声明类型。
    std::vector<std::unordered_map<std::uint32_t, std::uint32_t>>
        method_var_by_tag;

    const std::unordered_map<std::uint32_t, std::uint32_t>* var_scope(
        std::uint32_t method_index) const {
        if (method_index >= method_var_by_tag.size()) return nullptr;
        return &method_var_by_tag[method_index];
    }

    // 变量 TAG → 声明下标：当前方法作用域优先，其次全局变量/成员表。
    std::uint32_t var_index_for_tag(std::uint32_t tag,
                                    std::uint32_t method_index) const {
        if (const auto* scope = var_scope(method_index); scope != nullptr) {
            const auto found = scope->find(tag);
            if (found != scope->end()) return found->second;
        }
        const auto found = var_by_tag.find(tag);
        return found == var_by_tag.end() ? UINT32_MAX : found->second;
    }
    // assembly index → 名字 → tags
    std::vector<std::unordered_map<std::string, std::vector<std::uint32_t>>>
        assembly_members;
    std::unordered_map<std::string, std::vector<std::uint32_t>> global_names;

    std::vector<std::shared_ptr<const libmeta::LibraryInfo>> lib_infos;
    std::vector<LibCommand> lib_commands;
    std::unordered_multimap<std::string, std::uint32_t> lib_command_names;
    std::unordered_multimap<std::string, std::uint32_t> lib_command_eg_names;
    std::unordered_map<std::uint64_t, std::uint32_t> lib_command_by_key;
    std::vector<LibConstant> lib_constants;
    std::unordered_multimap<std::string, std::uint32_t> lib_const_names;
    std::unordered_multimap<std::string, std::uint32_t> lib_const_eg_names;
    std::vector<LibType> lib_types;
    std::unordered_map<std::uint64_t, std::uint32_t> lib_type_by_key;

    std::unordered_map<std::uint32_t, std::uint32_t> assembly_by_new_tag()
        const {
        return assembly_by_tag;
    }

    std::uint32_t library_command_count(std::uint16_t lib) const {
        if (lib >= lib_infos.size() || lib_infos[lib] == nullptr) return 0;
        return static_cast<std::uint32_t>(lib_infos[lib]->commands.size());
    }

    std::uint32_t library_constant_count(std::uint16_t lib) const {
        if (lib >= lib_infos.size() || lib_infos[lib] == nullptr) return 0;
        return static_cast<std::uint32_t>(lib_infos[lib]->constants.size());
    }

    std::uint32_t library_type_count(std::uint16_t lib) const {
        if (lib >= lib_infos.size() || lib_infos[lib] == nullptr) return 0;
        return static_cast<std::uint32_t>(lib_infos[lib]->types.size());
    }

    const LibCommand* command(std::uint16_t lib, std::uint32_t index) const {
        const auto found =
            lib_command_by_key.find((static_cast<std::uint64_t>(lib) << 32) |
                                    index);
        if (found == lib_command_by_key.end()) return nullptr;
        return &lib_commands[found->second];
    }

    const LibType* library_type(std::uint16_t lib,
                                std::uint32_t index) const {
        const auto found =
            lib_type_by_key.find((static_cast<std::uint64_t>(lib) << 32) |
                                 index);
        if (found == lib_type_by_key.end()) return nullptr;
        return &lib_types[found->second];
    }

    std::string assembly_name(std::uint32_t assembly_index) const {
        if (assembly_index >= program->assemblies.size()) return {};
        return text_of(*program, program->assemblies[assembly_index].name);
    }

    std::string method_name(std::uint32_t method_index) const {
        if (method_index >= program->methods.size()) return {};
        return text_of(*program, program->methods[method_index].name);
    }

    // 程序集继承链（含自身），从派生到祖先；cycle=true 表示存在继承环。
    std::vector<std::uint32_t> assembly_chain(std::uint32_t index,
                                              bool& cycle) const {
        std::vector<std::uint32_t> chain;
        cycle = false;
        std::unordered_set<std::uint32_t> seen;
        std::uint32_t current = index;
        while (current != UINT32_MAX && current < program->assemblies.size()) {
            if (!seen.insert(current).second) {
                cycle = true;
                break;
            }
            chain.push_back(current);
            const std::uint32_t base = program->assemblies[current].base;
            if (base == 0) break;
            const auto found = assembly_by_tag.find(base);
            current = found == assembly_by_tag.end() ? UINT32_MAX
                                                      : found->second;
        }
        return chain;
    }

    std::string lib_short_name(std::uint16_t lib) const {
        if (lib >= lib_infos.size() || lib_infos[lib] == nullptr) {
            return lib == 0 ? "krnln" : ("lib" + std::to_string(lib));
        }
        return lib_infos[lib]->short_name;
    }

    bool load_libraries(const ast::Program& p, const BindOptions& options,
                        BindStats& stats) {
        lib_infos.assign(p.libraries.size(), nullptr);
        stats.libraries = static_cast<std::uint32_t>(p.libraries.size());
        if (!options.load_library_metadata) {
            build_library_tables();
            return true;
        }
        libmeta::LoadOptions load_options;
        load_options.project_dir = options.project_dir;
        for (std::size_t i = 0; i < p.libraries.size(); ++i) {
            const std::string short_name = text_of(p, p.libraries[i]);
            if (short_name.empty()) continue;
            auto loaded = libmeta::load_library(short_name, load_options);
            if (!loaded.ok()) continue;  // 缺库：相关名字解析会变成找不到目标。
            lib_infos[i] = loaded.value();
        }
        build_library_tables();
        stats.library_commands =
            static_cast<std::uint32_t>(lib_commands.size());
        stats.library_constants =
            static_cast<std::uint32_t>(lib_constants.size());
        return true;
    }

    // 已导入且已降级为内部的符号：只在名字解析/重复声明检查中隐藏，
    // 不影响 TAG/类型码等以 TAG 为键的检查。
    bool is_imported_internal(std::uint32_t tag, bool public_flag) const {
        return !public_flag && imported_tags.find(tag) != imported_tags.end();
    }

    bool build(const ast::Program& p, const BindOptions& options,
               BindStats& stats, std::vector<BindDiagnostic>& diagnostics) {
        program = &p;
        imported_tags.insert(options.preserved_tags.begin(),
                             options.preserved_tags.end());
        imported_module_spaces = options.imported_module_spaces;
        stats.assemblies = static_cast<std::uint32_t>(p.assemblies.size());
        stats.methods = static_cast<std::uint32_t>(p.methods.size());
        stats.variables = static_cast<std::uint32_t>(p.vars.size());
        stats.constants = static_cast<std::uint32_t>(p.consts.size());
        stats.types = static_cast<std::uint32_t>(p.types.size());
        stats.dlls = static_cast<std::uint32_t>(p.dlls.size());

        // `.e` 的参数/局部变量 TAG 是**方法级作用域**：ECL 允许不同方法
        // 复用同一 TAG（如 IDE 产出的两个方法各有一个 `局部变量1` 都用
        // 0x25010017），不能按全工程变量表判重。方法下标 +1 作作用域键，
        // 非方法级声明（全局/程序集成员/类型成员）为 UINT32_MAX。
        std::vector<std::uint32_t> var_method_scope(p.vars.size(), UINT32_MAX);
        for (std::uint32_t m = 0; m < p.methods.size(); ++m) {
            const ast::Method& method = p.methods[m];
            const auto mark = [&](const ast::Range& range) {
                for (std::uint32_t j = 0; j < range.count; ++j) {
                    const std::uint32_t index = range.begin + j;
                    if (index < var_method_scope.size()) {
                        var_method_scope[index] = m + 1;
                    }
                }
            };
            mark(method.params);
            mark(method.locals);
        }
        // C40-2：每个方法自己的变量 TAG → 声明下标。
        method_var_by_tag.resize(p.methods.size());
        vars.reserve(p.vars.size());
        for (std::uint32_t i = 0; i < p.vars.size(); ++i) {
            VarSymbol symbol;
            symbol.index = i;
            symbol.tag = p.vars[i].tag;
            symbol.type = p.vars[i].type;
            symbol.flags = p.vars[i].flags;
            symbol.dims = p.vars[i].dims;
            vars.push_back(symbol);
            if (symbol.tag != 0) {
                const std::uint32_t own_scope =
                    i < var_method_scope.size() ? var_method_scope[i]
                                                : UINT32_MAX;
                if (own_scope != UINT32_MAX &&
                    own_scope - 1 < method_var_by_tag.size()) {
                    method_var_by_tag[own_scope - 1].emplace(symbol.tag, i);
                }
                const auto inserted = var_by_tag.emplace(symbol.tag, i);
                if (!inserted.second) {
                    const std::uint32_t prior = inserted.first->second;
                    const std::uint32_t new_scope = own_scope;
                    const std::uint32_t prior_scope =
                        prior < var_method_scope.size()
                            ? var_method_scope[prior]
                            : UINT32_MAX;
                    // 不同方法的参数/局部：保留先插入的映射，不报重复。
                    if (new_scope != UINT32_MAX && prior_scope != UINT32_MAX &&
                        new_scope != prior_scope) {
                        continue;
                    }
                    duplicate_tag_keys.insert(tag_key(kTagVar, symbol.tag));
                    add_duplicate(diagnostics, options,
                                  p.vars[i].tag,
                                  text_of(p, p.vars[i].name), "变量");
                }
            }
        }

        methods.reserve(p.methods.size());
        for (std::uint32_t i = 0; i < p.methods.size(); ++i) {
            MethodSymbol symbol;
            symbol.index = i;
            symbol.tag = p.methods[i].tag;
            symbol.owner = p.methods[i].owner;
            methods.push_back(symbol);
            if (symbol.tag != 0) {
                const auto inserted = method_by_tag.emplace(symbol.tag, i);
                if (!inserted.second) {
                    duplicate_tag_keys.insert(
                        tag_key(kTagMethod, symbol.tag));
                    add_duplicate(diagnostics, options, symbol.tag,
                                  text_of(p, p.methods[i].name), "方法");
                }
            }
        }

        for (std::uint32_t i = 0; i < p.consts.size(); ++i) {
            if (p.consts[i].tag == 0) continue;
            const auto inserted = const_by_tag.emplace(p.consts[i].tag, i);
            if (!inserted.second) {
                duplicate_tag_keys.insert(
                    tag_key(kTagConst, p.consts[i].tag));
                add_duplicate(diagnostics, options, p.consts[i].tag,
                              text_of(p, p.consts[i].name), "常量");
            }
        }
        for (std::uint32_t i = 0; i < p.types.size(); ++i) {
            if (p.types[i].tag == 0) continue;
            const auto inserted = type_by_tag.emplace(p.types[i].tag, i);
            if (!inserted.second) {
                duplicate_tag_keys.insert(
                    tag_key(kTagType, p.types[i].tag));
                add_duplicate(diagnostics, options, p.types[i].tag,
                              text_of(p, p.types[i].name), "类型");
            }
        }
        for (std::uint32_t i = 0; i < p.dlls.size(); ++i) {
            if (p.dlls[i].tag == 0) continue;
            const auto inserted = dll_by_tag.emplace(p.dlls[i].tag, i);
            if (!inserted.second) {
                duplicate_tag_keys.insert(
                    tag_key(kTagDll, p.dlls[i].tag));
                add_duplicate(diagnostics, options, p.dlls[i].tag,
                              text_of(p, p.dlls[i].name), "DLL命令");
            }
        }
        for (std::uint32_t i = 0; i < p.assemblies.size(); ++i) {
            if (p.assemblies[i].tag == 0) continue;
            const auto inserted =
                assembly_by_tag.emplace(p.assemblies[i].tag, i);
            if (!inserted.second) {
                duplicate_tag_keys.insert(
                    tag_key(kTagAssembly, p.assemblies[i].tag));
                add_duplicate(diagnostics, options, p.assemblies[i].tag,
                              text_of(p, p.assemblies[i].name), "程序集");
            }
        }
        for (std::uint32_t i = 0; i < p.windows.size(); ++i) {
            const std::uint32_t tag = p.windows[i].self_tag;
            if (tag == 0) continue;
            const auto inserted = window_by_tag.emplace(tag, i);
            if (!inserted.second) {
                duplicate_tag_keys.insert(tag_key(kTagWindow, tag));
                add_duplicate(diagnostics, options, tag,
                              text_of(p, p.windows[i].name), "窗口");
            }
        }
        // 6.1：窗口自身 TAG → 窗口程序集 TAG。prebind 已把严格 form JSON
        // 的 `程序集TAG` 写入 ast::Window::asm_tag；非严格产物（无该字段）
        // 的 TAG 可能被 assign_tags 重排，按名回退（类名/前缀规则同
        // text::assign_window_tags）。
        for (std::uint32_t i = 0; i < p.windows.size(); ++i) {
            const std::uint32_t self_tag = p.windows[i].self_tag;
            if (self_tag == 0) continue;
            std::uint32_t asm_tag = p.windows[i].asm_tag;
            if (asm_tag == 0 ||
                assembly_by_tag.find(asm_tag) == assembly_by_tag.end()) {
                const std::string wname = text_of(p, p.windows[i].name);
                asm_tag = 0;
                for (const ast::Assembly& assembly : p.assemblies) {
                    const std::string aname = text_of(p, assembly.name);
                    if (aname == wname ||
                        (aname.size() > wname.size() + 1 &&
                         aname[aname.size() - wname.size() - 1] == '_' &&
                         aname.compare(aname.size() - wname.size(),
                                       wname.size(), wname) == 0)) {
                        asm_tag = assembly.tag;
                        break;
                    }
                }
                if (asm_tag == 0) {
                    const std::string prefix = "_" + wname + "_";
                    for (const ast::Assembly& assembly : p.assemblies) {
                        bool matched = false;
                        for (uint32_t mi = 0; mi < assembly.methods.count;
                             ++mi) {
                            const ast::Method& method =
                                p.methods[assembly.methods.begin + mi];
                            const std::string_view name =
                                text_of(p, method.name);
                            if (name.size() > prefix.size() &&
                                name.compare(0, prefix.size(), prefix) == 0) {
                                matched = true;
                                break;
                            }
                        }
                        if (matched) {
                            asm_tag = assembly.tag;
                            break;
                        }
                    }
                }
                if (asm_tag != 0 &&
                    assembly_by_tag.find(asm_tag) == assembly_by_tag.end()) {
                    asm_tag = 0;
                }
            }
            if (asm_tag != 0) {
                window_asm_by_self_tag.emplace(self_tag, asm_tag);
            }
        }

        // 成员 TAG：类型成员 + 程序集成员。
        for (const ast::TypeDecl& type : p.types) {
            for (std::uint32_t j = 0; j < type.members.count; ++j) {
                const ast::VarDecl& decl = p.vars[type.members.begin + j];
                if (decl.tag != 0) member_tags.insert(decl.tag);
            }
        }
        for (const ast::Assembly& assembly : p.assemblies) {
            for (std::uint32_t j = 0; j < assembly.members.count; ++j) {
                const ast::VarDecl& decl = p.vars[assembly.members.begin + j];
                if (decl.tag != 0) member_tags.insert(decl.tag);
            }
        }

        const bool trace = std::getenv("ECXX_BIND_TRACE") != nullptr;
        auto mark = [&](const char* name, const auto& since) {
            if (!trace) return;
            const auto now = std::chrono::steady_clock::now();
            std::fprintf(stderr, "bind-trace: symbols.%s=%.3fms\n", name,
                         std::chrono::duration<double, std::milli>(now - since)
                             .count());
        };
        auto names_start = std::chrono::steady_clock::now();
        build_names(p);
        mark("build_names", names_start);
        // 用户决策（2026-11-21）：窗口属性名与程序集成员同名也需要判重，
        // 属性表来自 krnln 窗口类型元数据。库元数据必须先于重复声明检查
        // 加载；load_libraries 不产生诊断，提前不影响既有错误/文案。
        names_start = std::chrono::steady_clock::now();
        load_libraries(p, options, stats);
        mark("load_libraries", names_start);
        names_start = std::chrono::steady_clock::now();
        check_declaration_duplicates(p, options, diagnostics);
        mark("check_duplicates", names_start);
        return true;
    }

private:
    struct DeclLocIndex {
        bool built = false;
        std::unordered_map<std::string, ast::SourceLoc> global;
        std::unordered_map<std::uint32_t,
                           std::unordered_map<std::string, ast::SourceLoc>>
            methods;
    };
    mutable DeclLocIndex decl_loc_index_;

    void check_declaration_duplicates(
        const ast::Program& p, const BindOptions& options,
        std::vector<BindDiagnostic>& diagnostics) const {
        const auto report_scope = [&](const auto& scope, const std::string& what,
                                      const char* code = kDeclDuplicate,
                                      std::uint32_t method_index = 0,
                                      std::uint32_t method_tag = 0) {
            for (const auto& [name, tags] : scope) {
                if (name.empty()) continue;  // 匿名占位条目
                if (tags.size() > 1) {
                    add_decl_duplicate(diagnostics, options, name, what,
                                       method_index, method_tag, code);
                }
            }
        };
        // B101：纯模块导入的常量/类型不进入消费者重复检查（ECL 只对
        // 消费者源码判重，模块内已预编译的重复声明 rc=1 接受）。本地声明
        // 与导入同名时 ECL 本地优先、不报重复；只有**非导入条目** ≥2
        // 时才报（本地重复仍严格）。常量判重见下方 5)，口径相同。

        // C23-2：模块导入合成的平坦程序集及其内部成员/方法不参与用户
        // 命名空间判重（多个模块各有一份同名 `__HIDDEN_TEMP_MOD__`）。
        // B100-R8 Q4：`__ecmod<序号>_<kind>_<HEX8>` 也是模块导入合成的
        // 内部容器；模块自身重复子程序（ECL rc=1 接受）同样不得在消费者
        // 侧升级为 ECL_10128。
        std::unordered_set<std::uint32_t> hidden_temp_assemblies;
        for (const ast::Assembly& assembly : p.assemblies) {
            const std::string name = text_of(p, assembly.name);
            if (name == kHiddenTempModuleName ||
                is_hidden_internal_name(name)) {
                hidden_temp_assemblies.insert(assembly.tag);
            }
        }
        const auto is_hidden_method = [&](const ast::Method& method) {
            return method.owner != 0 &&
                   hidden_temp_assemblies.count(method.owner) != 0;
        };
        // B123：导入模块方法体（IDE 消费者内联实现 / t2e 声明桩）不属于
        // 消费者源码，其参数/局部变量不参与消费者命名空间判重。ECL 对
        // “导入模块方法的局部变量与模块全局变量同名”不报（上海/厦门/舟山
        // 完整工程 ECL rc=1 实测）；旧实现遍历全部方法误报 DECL_DUPLICATE。
        // 易模块工程（程序类型 1000）的 0x0C 记录描述**自身导出**，其方法
        // 是模块源码而非导入克隆（collect_e_module_method_tags 会把它们登记
        // 进 imported_method_tags），不能跳过——否则模块自身的重复声明被
        // 漏报（电子口岸卡模块 3→1 回归）。
        const std::unordered_set<std::uint32_t> imported_methods(
            options.imported_method_tags.begin(),
            options.imported_method_tags.end());
        const auto is_imported_method = [&](const ast::Method& method) {
            if (options.module_project) return false;
            return method.tag != 0 &&
                   imported_methods.count(method.tag) != 0;
        };

        // 1) 同一方法：参数 ∪ 局部变量 名字必须唯一。
        for (std::uint32_t i = 0; i < p.methods.size(); ++i) {
            // first=参数个数，second=局部变量个数：参数与参数重名 ECL 报
            // 10137；其余（局部/参数+局部）沿用 10138。
            std::unordered_map<std::string, std::pair<std::uint32_t, std::uint32_t>>
                combined;
            const ast::Method& method = p.methods[i];
            if (is_hidden_method(method) || is_imported_method(method)) continue;
            for (std::uint32_t j = 0; j < method.params.count; ++j) {
                const ast::VarDecl& var = p.vars[method.params.begin + j];
                const std::string name = text_of(p, var.name);
                if (!name.empty()) ++combined[name].first;
            }
            for (std::uint32_t j = 0; j < method.locals.count; ++j) {
                const ast::VarDecl& var = p.vars[method.locals.begin + j];
                const std::string name = text_of(p, var.name);
                if (!name.empty()) ++combined[name].second;
            }
            for (const auto& [name, counts] : combined) {
                if (counts.first > 1) {
                    add_decl_duplicate(
                        diagnostics, options, name, "同一方法的参数/局部变量",
                        i, method.tag, kEclDuplicateParam,
                        "错误(10137): 发现子程序参数或局部变量名称“" + name +
                            "”与子程序另一参数重名。");
                } else if (counts.first + counts.second > 1) {
                    add_decl_duplicate(
                        diagnostics, options, name, "同一方法的参数/局部变量",
                        i, method.tag, kEclDuplicateLocal,
                        "发现子程序参数或局部变量名称“" + name +
                            "”与子程序另一局部变量重名。");
                }
            }
        }

        // 2) 方法参数/局部不得与本程序集成员、全局变量同名。
        for (std::uint32_t i = 0; i < p.methods.size(); ++i) {
            const ast::Method& method = p.methods[i];
            if (is_hidden_method(method) || is_imported_method(method)) continue;
            std::uint32_t assembly_index = UINT32_MAX;
            if (method.owner != 0) {
                const auto found = assembly_by_tag.find(method.owner);
                if (found != assembly_by_tag.end()) assembly_index = found->second;
            }
            const auto check_name = [&](std::string_view name) {
                if (name.empty()) return;
                if (assembly_index != UINT32_MAX &&
                    assembly_index < assembly_members.size()) {
                    const auto member =
                        assembly_members[assembly_index].find(std::string(name));
                    if (member != assembly_members[assembly_index].end()) {
                        add_decl_duplicate(
                            diagnostics, options, std::string(name),
                            "参数/局部变量 与 程序集「" +
                                assembly_name(assembly_index) + "」成员变量",
                            i, method.tag);
                    }
                }
                const auto global = global_names.find(std::string(name));
                if (global != global_names.end()) {
                    add_decl_duplicate(diagnostics, options, std::string(name),
                                       "参数/局部变量 与 全局变量", i,
                                       method.tag);
                }
            };
            for (std::uint32_t j = 0; j < method.params.count; ++j) {
                check_name(text_of(p, p.vars[method.params.begin + j].name));
            }
            for (std::uint32_t j = 0; j < method.locals.count; ++j) {
                check_name(text_of(p, p.vars[method.locals.begin + j].name));
            }
        }

        // 2b) 继承链：环 → DECL_CYCLE；成员变量沿整条链仍须唯一。
        for (std::uint32_t i = 0; i < p.assemblies.size(); ++i) {
            if (hidden_temp_assemblies.count(p.assemblies[i].tag) != 0) {
                continue;
            }
            bool cycle = false;
            const std::vector<std::uint32_t> chain = assembly_chain(i, cycle);
            if (cycle) {
                // 2026-12-19 对拍实测：继承环 ECL 报
                // `错误(10113): 自定义类“甲”的私有成员形成数据类型定义递归嵌套。`
                BindDiagnostic diagnostic;
                diagnostic.code = "ECL_10113";
                diagnostic.message =
                    "错误(10113): 自定义类“" + assembly_name(i) +
                    "”的私有成员形成数据类型定义递归嵌套。";
                diagnostic.name = assembly_name(i);
                diagnostic.file = options.source_name;
                if (i < p.assemblies.size() &&
                    p.assemblies[i].loc.file_id != 0) {
                    const ast::SourceLoc& loc = p.assemblies[i].loc;
                    diagnostic.file = text_of(p, loc.file_id);
                    diagnostic.line = loc.line;
                    diagnostic.column = loc.column;
                    diagnostic.code_offset = loc.byte_offset;
                }
                diagnostics.push_back(std::move(diagnostic));
            }
            std::unordered_map<std::string, std::uint32_t> names;
            for (const std::uint32_t ancestor : chain) {
                for (const auto& [name, tags] : assembly_members[ancestor]) {
                    (void)tags;
                    ++names[name];
                }
            }
            for (const auto& [name, count] : names) {
                if (count > 1) {
                    add_decl_duplicate(diagnostics, options, name,
                                       "程序集「" + assembly_name(i) +
                                           "」继承链的成员变量");
                }
            }
        }

        // 3) 程序集成员内部重复；4) 全局变量内部重复。
        for (std::uint32_t i = 0; i < assembly_members.size(); ++i) {
            if (i < p.assemblies.size() &&
                hidden_temp_assemblies.count(p.assemblies[i].tag) != 0) {
                continue;
            }
            for (const auto& [name, tags] : assembly_members[i]) {
                if (name.empty() || tags.size() <= 1) continue;
                add_decl_duplicate(
                    diagnostics, options, name,
                    "程序集「" + assembly_name(i) + "」的成员变量", 0, 0,
                    kEclDuplicateAssemblyVar,
                    "错误(10135): 发现程序集变量名称“" + name +
                        "”与程序集另一变量重名。");
            }
        }

        // 5) 全局变量与任一程序集成员同名 → 错。
        for (const auto& [name, tags] : global_names) {
            for (std::uint32_t i = 0; i < assembly_members.size(); ++i) {
                if (i < p.assemblies.size() &&
                    hidden_temp_assemblies.count(p.assemblies[i].tag) != 0) {
                    continue;
                }
                if (assembly_members[i].count(name) != 0) {
                    add_decl_duplicate(diagnostics, options, name,
                                       "全局变量 与 程序集「" +
                                           assembly_name(i) + "」成员变量");
                    break;
                }
            }
        }

        // 6) 类型成员、常量、方法、DLL、类型、程序集各自命名空间内部重复。
        for (const ast::TypeDecl& type : p.types) {
            std::unordered_map<std::string, std::vector<std::uint32_t>> scope;
            for (std::uint32_t i = 0; i < type.members.count; ++i) {
                const ast::VarDecl& member = p.vars[type.members.begin + i];
                scope[text_of(p, member.name)].push_back(member.tag);
            }
            report_scope(scope, "类型「" + text_of(p, type.name) + "」的成员");
        }
        // 5) 常量/资源名重复：ECL 10133。
        //    口径与 report_scope_local_only 相同：非导入条目 ≥2 才报。
        for (const auto& [name, entries] : const_names) {
            if (name.empty() || entries.size() < 2) continue;
            std::size_t local_count = 0;
            for (const std::uint32_t index : entries) {
                const std::uint32_t tag =
                    index < p.consts.size() ? p.consts[index].tag : 0u;
                if (tag != 0 &&
                    (imported_tags.find(tag) != imported_tags.end() ||
                     tag_in_module_record_space(tag))) {
                    continue;
                }
                ++local_count;
            }
            if (local_count > 1) {
                add_decl_duplicate(
                    diagnostics, options, name, "常量", 0, 0,
                    kEclDuplicateConst,
                    "错误(10133): 发现重复的常量或资源名称“" + name +
                        "”。");
            }
        }
        // B104：模块**公开导出**的同名数据类型只有在进入消费者
        // **声明表**时才触发 ECL“正在检查重复名称”阶段失败（10129）；
        // 模块导入/跨模块同名同样致命。私有导入用合成名（`__ecmod...`），
        // 不会同名，因此不会新增拒绝。声明表条目有两类：
        //   - 消费者 `.e` 已写出的 0x0C 模块记录区间声明桩；
        //   - 文本工程（`options.source_name` 为空，见 BindOptions 约定
        //     “源文件名只对 `.e` 填写”）中由导入器克隆的公开声明——默认
        //     t2e 会把它写成声明桩，因此与 `.e` 同口径。
        // **不含** `.e` 裸模块记录（`t2e --module-decls`）在内存中临时克隆
        // 的公开声明：ECL 对该形态 rc=1 接受（b106 实测）。裸记录的克隆
        // TAG 数值可能落在 0x0C 记录区间（分配器按记录空间预留），因此
        // 不能只凭 TAG 区间判“声明桩”：`preserved_tags` 中的 TAG 一律是
        // 导入器本次克隆，真正的消费者声明桩是导入前就存在、不在
        // `preserved_tags` 的记录区间 TAG。
        //
        // 本地声明优先：ECL 实测“消费者本地声明 + 模块公开同名”rc=1 接受
        // （b104 §4）。因此按名合并：
        //   - 本地条目 ≥2                          → 重复；
        //   - 无本地条目且声明表导入条目 ≥2        → 重复（模块公开/跨模块同名）；
        //   - 本地 1 + 导入 ≥1（同名）            → 合并为 1，不报。
        const bool text_ast = options.source_name.empty();
        // B137：`skip_flags` 中任一位置位的条目视为“模块导入符号”，完全
        // 不计入消费者声明表判重（判据只按 flag）。DLL 判重自 2026-12-03
        // 起改为纯名字全量判重、不再走本 lambda（见下方 DLL 循环），因此
        // 现仅类型/全局传入 `skip_flags=0`；参数保留以维持判重口径表述。
        const auto report_import_aware = [&](const auto& scope,
                                             const auto& tag_of,
                                             const auto& flag_of,
                                             const char* code,
                                             const std::string& ecl_prefix,
                                             bool strict_local_plus_import,
                                             std::uint32_t skip_flags) {
            for (const auto& [name, entries] : scope) {
                if (name.empty() || entries.size() < 2) continue;
                std::size_t local_count = 0;
                std::size_t genuine_local_count = 0;
                std::size_t declaration_import_count = 0;
                std::size_t plain_import_count = 0;
                for (const auto entry : entries) {
                    const std::uint32_t tag = tag_of(entry);
                    const std::uint32_t flag = flag_of(entry);
                    if (skip_flags != 0 && (flag & skip_flags) != 0) {
                        continue;  // 模块导入声明（DLL 0x4）：不参与判重
                    }
                    const bool clone =
                        tag != 0 &&
                        imported_tags.find(tag) != imported_tags.end();
                    const bool record_stub =
                        tag != 0 && !clone &&
                        tag_in_module_record_space(tag);
                    if (!clone && !record_stub) {
                        ++local_count;
                        // flags bit1（0x2）= 模块声明桩标记（真实 IDE 模块
                        // 公开类型为 3，普通本地声明为 0/1）。带标记的本地
                        // 类型本身就是模块声明的表示，与记录桩是同一符号。
                        if ((flag & 0x2u) == 0) ++genuine_local_count;
                        continue;
                    }
                    // 文本工程的克隆等价于声明桩；`.e` 裸记录克隆不是
                    // 消费者声明表条目，ECL 接受。
                    if (record_stub || (clone && text_ast)) {
                        ++declaration_import_count;
                        // 不带 bit1 的导入条目才是“真正的第二条本地声明”；
                        // 带 bit1 的记录桩是模块自身的声明记录。
                        // 防御性收口：导入器克隆（文本工程）不是消费者源码
                        // 声明，即使 flag 无 bit1 也不能计入 plain_import——
                        // 否则“本地 1 条 + 导入克隆”会被误判成两条本地
                        // 声明（10129）。克隆只算导入条目，真正的重复本地
                        // 声明仍由 local_count/genuine_local_count 判定。
                        if (record_stub && (flag & 0x2u) == 0) {
                            ++plain_import_count;
                        }
                    }
                }
                // B126/B：真实 IDE `.e` 里“普通本地同名类型 + 无模块标记
                // 的第二条声明”同现时，ECL 报 10129（reproB：本地 flag0
                // 0x41010001 + 记录桩 flag0 0x41E00003）。若导入条目带模块
                // 声明标记（银火箭 L_模块信息：本地 flag1 + 记录桩 flag2），
                // ECL 按同名合并接受，不得新增拒绝。只有本地一条或仅导入
                // 克隆（`.e` 裸记录）时仍按原口径合并。此处仅类型/全局
                // 使用；DLL 自 2026-12-03 起改为纯名字判重（下方循环）。
                const bool local_plus_import =
                    strict_local_plus_import && genuine_local_count >= 1 &&
                    plain_import_count >= 1;
                if (!local_plus_import && local_count < 2 &&
                    (local_count != 0 || declaration_import_count < 2)) {
                    continue;
                }
                add_decl_duplicate(diagnostics, options, name, ecl_prefix, 0, 0,
                                   code, ecl_prefix + "“" + name + "”。");
            }
        };
        // 用户决策（2026-12-03）：DLL 命令等价于全局静态方法，判重只看
        // **声明名**——完全不看目标 DLL/函数/返回类型/参数/签名。
        // 最终口径（覆盖上一版可见性过滤）：**只有消费者本地 DLL** 参与
        // 全局判重。模块导入/导出的 DLL 声明（公开和私有）一律视为“已有
        // 绑定”，不参与消费者全局同名检查：
        //   - 隐藏名 `__ecmod*_d_*`（模块私有内部克隆）；
        //   - 0x0C 模块记录区间声明桩（模块导出，公开/私有都不算本地）；
        //   - 模块导入标记 `model::kDllImportFlag`（0x4）；
        //   - `preserved_tags` / 导入来源 TAG（导入器分配的克隆）。
        // 模块工程自身编译（`module_project`）时，其**源码**声明的 DLL
        // 天然是本地声明（无 0x4、TAG 在依赖记录区间外），本地同名两条
        // 照报 10131；模块导入声明在**任何**工程类型下都按上述判据豁免，
        // 不得因 `module_project` 把依赖模块各自公开的同名 DLL 误判为
        // 本工程重复（用户 2026-12-16 决策，ECL 实测 `main_fix.e` 接受）。
        const bool module_project = options.module_project;
        const auto dll_in_global_namespace = [&](const ast::DllDecl& dll) {
            const std::string name = text_of(p, dll.name);
            if (name.empty()) return false;
            if (is_hidden_internal_name(name)) return false;
            if (dll.tag != 0 && tag_in_module_record_space(dll.tag)) {
                return false;
            }
            if ((dll.flag & model::kDllImportFlag) != 0) return false;
            if (dll.tag != 0 && imported_tags.count(dll.tag) != 0) return false;
            return true;
        };
        std::unordered_map<std::string, std::size_t> visible_dll_counts;
        for (const auto& [name, entries] : dll_names) {
            if (name.empty()) continue;
            for (const std::uint32_t index : entries) {
                if (index >= p.dlls.size()) continue;
                if (dll_in_global_namespace(p.dlls[index])) {
                    ++visible_dll_counts[name];
                }
            }
        }
        // 同名条目 ≥2 报一条 10131（每名字最多一条，避免刷屏）。
        for (const auto& [name, count] : visible_dll_counts) {
            if (count < 2) continue;
            add_decl_duplicate(diagnostics, options, name, "DLL命令", 0, 0,
                               kEclDuplicateDll,
                               "错误(10131): 发现重复的DLL命令名称“" + name +
                                   "”。");
        }
        report_import_aware(
            type_names,
            [&p](std::uint32_t index) {
                return index < p.types.size() ? p.types[index].tag : 0u;
            },
            [&p](std::uint32_t index) {
                return index < p.types.size() ? p.types[index].flag : 0u;
            },
            kEclDuplicateType, "错误(10129): 发现重复的自定义数据类型名称",
            true, 0u);
        // B106：全局变量与 DLL/类型同源——模块公开重复全局进入消费者
        // 声明表才会触发 ECL 10134（默认 `t2e` / IDE 消费者 -5）；
        // `t2e --module-decls` 裸模块记录不带全局声明，ECL rc=1 接受。
        // 修复前 ecxx 对裸记录也报 10134（假阳性）。
        report_import_aware(
            global_names, [](std::uint32_t tag) { return tag; },
            [](std::uint32_t) { return 0u; }, kEclDuplicateGlobal,
            "错误(10134): 发现重复的全局变量名称", false, 0u);
        // B123：程序集重复名称对齐 ECL 10130
        // `错误(10130): 发现重复的程序集名称“X”。`。
        // 用户口径（2026-12-19）：判定必须区分来源形态——
        //   - `.e` 输入（`!text_ast`）：声明有明确 TAG/记录空间时可确定
        //     目标，同名放行（如本地类 + 模块导入同名公开类、两模块公开
        //     同名类；真实 EPK 工程本地 `类_SQL条件生成` + 模块同名公开
        //     类 ECL 接受）；但 TAG 缺失（0）、非法空间、越界/空间基址、
        //     同组 TAG 冲突（重复），或模块 0x0B 公开动作 TAG 无法定位到
        //     声明时仍报 ECL 10130（ECL 实测：模块导入声明桩 TAG 改 0/
        //     改 0x04 空间/改成本地类 TAG/0xFF → -5/10130）。
        //   - 文本工程（txt / t2e 文本声明，`text_ast`）：没有 TAG 无法
        //     消歧，同名必须报错（ECL 10130）：两模块公开同名类、本地类 +
        //     模块公开同名类、本地重复类程序集；按“声明条目数（本地 +
        //     声明桩/克隆）≥2”计数。
        const auto valid_assembly_tag = [](std::uint32_t tag) {
            if (tag == 0 || (tag & 0x00FFFFFFu) == 0) return false;
            const std::uint32_t space = tag >> 24;
            return space == 0x09u || space == 0x19u || space == 0x49u;
        };
        std::unordered_map<std::string, std::vector<std::uint32_t>> assemblies;
        std::unordered_set<std::uint32_t> all_assembly_tags;
        all_assembly_tags.reserve(p.assemblies.size() * 2 + 1);
        for (std::uint32_t i = 0; i < p.assemblies.size(); ++i) {
            const std::string name = text_of(p, p.assemblies[i].name);
            // C23-2：`__HIDDEN_TEMP_MOD__` 是模块导入合成的内部容器，
            // 多个模块会各有一份同名平坦程序集；不计入用户程序集命名空间，
            // 但 public_actions 可引用其 TAG（0x09 平坦公开程序集）。
            all_assembly_tags.insert(p.assemblies[i].tag);
            if (name == kHiddenTempModuleName) continue;
            assemblies[name].push_back(p.assemblies[i].tag);
        }
        if (text_ast) {
            for (const auto& [name, entries] : assemblies) {
                if (name.empty() || entries.size() < 2) continue;
                std::size_t local_count = 0;
                std::size_t declaration_import_count = 0;
                for (const std::uint32_t tag : entries) {
                    const bool clone =
                        tag != 0 &&
                        imported_tags.find(tag) != imported_tags.end();
                    const bool record_stub =
                        tag != 0 && !clone && tag_in_module_record_space(tag);
                    if (!clone && !record_stub) {
                        ++local_count;
                        continue;
                    }
                    if (record_stub || clone) {
                        ++declaration_import_count;
                    }
                }
                if (local_count + declaration_import_count < 2) continue;
                add_decl_duplicate(diagnostics, options, name, "程序集", 0, 0,
                                   kEclDuplicateAssembly,
                                   "错误(10130): 发现重复的程序集名称“" + name +
                                       "”。");
            }
        } else {
            // `.e`：模块 0x0B 公开动作 TAG 必须合法且能在程序集表定位；
            // 全部真实样本满足（target 133/133、三大项目 176/169/96）。
            bool malformed_module_actions = false;
            const model::ModuleInfo* module_info =
                model::active_module_info();
            if (module_info != nullptr && module_info->has_public_actions) {
                for (const model::PublicAction& action :
                     module_info->public_actions) {
                    if (!valid_assembly_tag(action.tag) ||
                        (action.action == 0) ||
                        all_assembly_tags.find(action.tag) ==
                            all_assembly_tags.end()) {
                        malformed_module_actions = true;
                        break;
                    }
                }
            }
            for (const auto& [name, entries] : assemblies) {
                if (name.empty() || entries.size() < 2) continue;
                bool bad_tags = false;
                std::unordered_set<std::uint32_t> unique_tags;
                unique_tags.reserve(entries.size() * 2 + 1);
                for (const std::uint32_t tag : entries) {
                    if (!valid_assembly_tag(tag)) {
                        bad_tags = true;
                        continue;
                    }
                    // 同名条目 TAG 重复/跨表冲突：无法唯一确定目标。
                    if (!unique_tags.insert(tag).second) bad_tags = true;
                }
                if (!bad_tags && malformed_module_actions) bad_tags = true;
                if (!bad_tags) continue;
                add_decl_duplicate(diagnostics, options, name, "程序集", 0, 0,
                                   kEclDuplicateAssembly,
                                   "错误(10130): 发现重复的程序集名称“" + name +
                                       "”。");
            }
        }
        std::unordered_map<std::string, std::vector<std::uint32_t>> global_methods;
        for (const ast::Method& method : p.methods) {
            if (method.owner == 0) {
                global_methods[text_of(p, method.name)].push_back(method.tag);
            }
        }
        report_scope(global_methods, "全局方法", kEclDuplicateMethod);
        for (std::uint32_t i = 0; i < p.assemblies.size(); ++i) {
            if (hidden_temp_assemblies.count(p.assemblies[i].tag) != 0) {
                continue;
            }
            std::unordered_map<std::string, std::vector<std::uint32_t>> scope;
            const ast::Assembly& assembly = p.assemblies[i];
            for (std::uint32_t j = 0; j < assembly.methods.count; ++j) {
                const ast::Method& method =
                    p.methods[assembly.methods.begin + j];
                scope[text_of(p, method.name)].push_back(method.tag);
            }
            report_scope(scope, "程序集「" + assembly_name(i) + "」的方法",
                         kEclDuplicateMethod);
        }

        // 用户决策（2026-12-03）：DLL 命令与**子程序**共享命名空间。
        // 子程序范围 = 全局方法（owner==0）+ 普通/窗口程序集的方法与
        // 事件方法；**类成员方法不属于子程序**（只能经接收者调用，不占
        // 全局命名空间），必须排除。类程序集判据：owner 在 0x49 空间
        // （`model::is_class_assembly`），或属于导入模块类 TAG
        // （`options.imported_class_tags`）。
        std::unordered_set<std::uint32_t> class_owners;
        class_owners.reserve(p.assemblies.size() +
                             options.imported_class_tags.size());
        for (const ast::Assembly& assembly : p.assemblies) {
            if (model::is_class_assembly(assembly.tag)) {
                class_owners.insert(assembly.tag);
            }
        }
        class_owners.insert(options.imported_class_tags.begin(),
                            options.imported_class_tags.end());
        const auto is_class_method = [&](const ast::Method& method) {
            if (method.owner == 0) return false;
            if (model::is_class_assembly(method.owner)) return true;
            return class_owners.count(method.owner) != 0;
        };
        // 模块导入/导出的方法同样视为“已有绑定”（用户 2026-12-03 最终
        // 口径），不参与消费者本地 DLL 的交叉判重。
        const auto is_module_method = [&](const ast::Method& method) {
            if (is_hidden_internal_name(text_of(p, method.name))) return true;
            if (method.owner != 0 &&
                hidden_temp_assemblies.count(method.owner) != 0) {
                return true;
            }
            if (!module_project && method.tag != 0 &&
                imported_methods.count(method.tag) != 0) {
                return true;
            }
            return false;
        };
        std::unordered_set<std::string> method_names;
        method_names.reserve(p.methods.size());
        for (const ast::Method& method : p.methods) {
            if (is_class_method(method) || is_module_method(method)) continue;
            const std::string name = text_of(p, method.name);
            if (!name.empty()) method_names.insert(name);
        }
        // 方法名字集合与**进入全局命名空间的** DLL 名求交（模块私有内部
        // DLL 已有自己的绑定关系，跳过）；只按名字，不看目标 DLL/函数/
        // 参数/返回类型。同名 DLL 已报 10131 时不再重复交叉报（每名字最多
        // 一条）。
        for (const auto& [name, count] : visible_dll_counts) {
            if (count == 0 || count >= 2) continue;
            if (method_names.count(name) == 0) continue;
            add_decl_duplicate(
                diagnostics, options, name, "DLL命令", 0, 0,
                kDeclDllMethodDuplicate,
                "DLL命令「" + name + "」与子程序「" + name +
                    "」同名（DLL命令等价于全局静态方法）");
        }

        check_window_name_conflicts(p, options, hidden_temp_assemblies,
                                    diagnostics);
    }

    // 用户决策（2026-11-21）：不实现 ECL 的隐式优先级/遮蔽，窗口名/控件名/
    // 窗口属性名与声明同名一律在编译期报错。只消费调用方填好的逐窗口分组
    // （BindOptions::window_component_groups）；t2e/e2t 不填 → 零开销、零
    // 诊断，容错通路不受影响。
    //
    //   - 同窗口控件/菜单重名；
    //   - 窗口名互相重名（W5c 的模型检查只覆盖 check `.e` 展示，exe 也须拒绝）；
    //   - 窗口属性名（krnln 类型 0/0 元数据）与所属程序集成员变量同名；
    //   - 参数/局部变量与所属窗口程序集的控件/菜单同名。
    //
    // 全部复用 DECL_DUPLICATE：check/exe 的 promote_declaration_diagnostics
    // 已统一提升（check rc=1、exe rc=3），无需新增码。
    void check_window_name_conflicts(
        const ast::Program& p, const BindOptions& options,
        const std::unordered_set<std::uint32_t>& hidden_temp_assemblies,
        std::vector<BindDiagnostic>& diagnostics) const {
        if (options.window_component_groups.empty()) return;

        // 1) 窗口名互相重名。
        struct WindowNameCount {
            std::uint32_t count = 0;
            std::string file;
        };
        std::unordered_map<std::string, WindowNameCount> window_name_counts;
        for (const auto& group : options.window_component_groups) {
            if (group.window_name.empty()) continue;
            WindowNameCount& entry = window_name_counts[group.window_name];
            ++entry.count;
            if (entry.file.empty()) entry.file = group.source_file;
        }
        for (const auto& [name, entry] : window_name_counts) {
            if (entry.count < 2) continue;
            BindDiagnostic diagnostic;
            diagnostic.code = kDeclDuplicate;
            diagnostic.name = name;
            diagnostic.message = "窗口名“" + name + "”重复声明（共 " +
                                 std::to_string(entry.count) + " 个窗口）";
            diagnostic.file =
                entry.file.empty() ? options.source_name : entry.file;
            diagnostics.push_back(std::move(diagnostic));
        }

        // 窗口名 → 程序集 TAG。txt 通路的 form 模型 `asm_tag` 可能为 0 或
        // 仍是 bind 前的旧 TAG（assign_tags 会重排程序集 TAG），必须按窗口名
        // 在**当前** AST 上重新解析；规则与 Symbols::build 的窗口程序集回退
        // 一致（同名 → `_<窗口名>` 后缀 → `_<窗口名>_` 方法前缀）。
        std::unordered_map<std::string, std::uint32_t> asm_by_window_name;
        for (const ast::Window& window : p.windows) {
            const std::string name = text_of(p, window.name);
            if (name.empty()) continue;
            std::uint32_t tag = 0;
            if (window.asm_tag != 0 &&
                assembly_by_tag.find(window.asm_tag) !=
                    assembly_by_tag.end()) {
                tag = window.asm_tag;
            }
            if (tag == 0) {
                for (const ast::Assembly& assembly : p.assemblies) {
                    const std::string asm_name = text_of(p, assembly.name);
                    if (asm_name == name ||
                        (asm_name.size() > name.size() + 1 &&
                         asm_name[asm_name.size() - name.size() - 1] == '_' &&
                         asm_name.compare(asm_name.size() - name.size(),
                                          name.size(), name) == 0)) {
                        tag = assembly.tag;
                        break;
                    }
                }
            }
            if (tag == 0) {
                const std::string prefix = "_" + name + "_";
                for (const ast::Assembly& assembly : p.assemblies) {
                    bool matched = false;
                    for (std::uint32_t offset = 0;
                         offset < assembly.methods.count; ++offset) {
                        const ast::Method& method =
                            p.methods[assembly.methods.begin + offset];
                        const std::string_view method_name =
                            text_of(p, method.name);
                        if (method_name.size() > prefix.size() &&
                            method_name.compare(0, prefix.size(), prefix) ==
                                0) {
                            matched = true;
                            break;
                        }
                    }
                    if (matched) {
                        tag = assembly.tag;
                        break;
                    }
                }
            }
            if (tag != 0 &&
                assembly_by_tag.find(tag) != assembly_by_tag.end()) {
                asm_by_window_name.emplace(name, tag);
            }
        }

        // 2) 同一窗口内控件/菜单名重复。
        struct AsmWindowScope {
            std::uint32_t asm_tag = 0;
            std::string window_name;
            std::unordered_set<std::string> component_names;
        };
        std::unordered_map<std::uint32_t, AsmWindowScope> by_asm;
        for (const auto& group : options.window_component_groups) {
            std::unordered_map<std::string, std::uint32_t> counts;
            for (const auto& component : group.components) {
                if (!component.name.empty()) ++counts[component.name];
            }
            for (const auto& [name, count] : counts) {
                if (count < 2) continue;
                BindDiagnostic diagnostic;
                diagnostic.code = kDeclDuplicate;
                diagnostic.name = name;
                diagnostic.message = "窗口「" + group.window_name +
                                     "」的控件/菜单名“" + name +
                                     "”重复声明（共 " +
                                     std::to_string(count) + " 个）";
                diagnostic.file = group.source_file.empty()
                                      ? options.source_name
                                      : group.source_file;
                diagnostics.push_back(std::move(diagnostic));
            }
            std::uint32_t asm_tag = group.asm_tag;
            if (asm_tag == 0 ||
                assembly_by_tag.find(asm_tag) == assembly_by_tag.end()) {
                const auto resolved =
                    asm_by_window_name.find(group.window_name);
                asm_tag = resolved == asm_by_window_name.end()
                              ? 0
                              : resolved->second;
            }
            if (asm_tag == 0 ||
                hidden_temp_assemblies.count(asm_tag) != 0) {
                continue;
            }
            AsmWindowScope& scope = by_asm[asm_tag];
            scope.asm_tag = asm_tag;
            if (scope.window_name.empty()) scope.window_name = group.window_name;
            for (const auto& component : group.components) {
                if (!component.name.empty()) {
                    scope.component_names.insert(component.name);
                }
            }
        }
        if (by_asm.empty()) return;

        // 3) 窗口属性名与程序集成员变量同名。属性表来自 krnln 窗口类型
        //    元数据（lib=0/type=0）；取不到时只对已解析属性生效并警告。
        std::unordered_set<std::string> property_names;
        const LibType* window_type = library_type(0, 0);
        if (window_type != nullptr && window_type->meta != nullptr) {
            for (const libmeta::DataTypePropertyInfo& property :
                 window_type->meta->properties) {
                if (!property.name.empty()) property_names.insert(property.name);
                if (!property.eg_name.empty()) {
                    property_names.insert(property.eg_name);
                }
            }
        }
        if (property_names.empty()) {
            bool any_members = false;
            for (const auto& [asm_tag, scope] : by_asm) {
                (void)scope;
                const auto assembly = assembly_by_tag.find(asm_tag);
                if (assembly == assembly_by_tag.end() ||
                    assembly->second >= assembly_members.size()) {
                    continue;
                }
                if (!assembly_members[assembly->second].empty()) {
                    any_members = true;
                    break;
                }
            }
            if (any_members) {
                BindDiagnostic warning;
                warning.code = "WINDOW_PROPERTY_METADATA_UNAVAILABLE";
                warning.severity = Severity::Warning;
                warning.message =
                    "未能读取 krnln 窗口属性表：窗口属性名与程序集成员同名的"
                    "检查仅覆盖已解析属性（当前 0 个）。";
                warning.file = options.source_name;
                diagnostics.push_back(std::move(warning));
            }
        } else {
            for (const auto& [asm_tag, scope] : by_asm) {
                const auto assembly = assembly_by_tag.find(asm_tag);
                if (assembly == assembly_by_tag.end() ||
                    assembly->second >= assembly_members.size()) {
                    continue;
                }
                const std::uint32_t assembly_index = assembly->second;
                const std::string asm_name = assembly_name(assembly_index);
                for (const auto& [name, tags] : assembly_members[assembly_index]) {
                    if (name.empty() ||
                        property_names.find(name) == property_names.end()) {
                        continue;
                    }
                    ast::SourceLoc loc{};
                    if (!tags.empty()) {
                        for (const ast::VarDecl& var : p.vars) {
                            if (var.tag == tags.front()) {
                                loc = var.loc;
                                break;
                            }
                        }
                    }
                    add_decl_duplicate_loc(
                        diagnostics, options, name,
                        "窗口属性名“" + name + "”与程序集「" + asm_name +
                            "」的成员变量同名",
                        loc);
                }
            }
        }

        // 4) 参数/局部变量与所属窗口程序集的控件/菜单同名。
        std::unordered_set<std::uint32_t> imported_methods(
            options.imported_method_tags.begin(),
            options.imported_method_tags.end());
        for (std::uint32_t i = 0; i < p.methods.size(); ++i) {
            const ast::Method& method = p.methods[i];
            if (method.owner == 0 ||
                hidden_temp_assemblies.count(method.owner) != 0) {
                continue;
            }
            if (imported_methods.count(method.tag) != 0) continue;
            const auto scope = by_asm.find(method.owner);
            if (scope == by_asm.end()) continue;
            // 同一方法内同名参数+局部已由 1) 的 ECL_10138 报出；这里对每个
            // 名字只附加一条控件同名诊断，避免同一行重复刷屏。
            std::unordered_set<std::string> reported;
            const auto check_var = [&](const ast::VarDecl& var) {
                const std::string name = text_of(p, var.name);
                if (name.empty() ||
                    scope->second.component_names.find(name) ==
                        scope->second.component_names.end()) {
                    return;
                }
                if (!reported.insert(name).second) return;
                add_decl_duplicate_loc(
                    diagnostics, options, name,
                    "参数/局部变量名“" + name + "”与窗口「" +
                        scope->second.window_name + "」的控件/菜单同名",
                    var.loc, method.tag);
            };
            for (std::uint32_t j = 0; j < method.params.count; ++j) {
                check_var(p.vars[method.params.begin + j]);
            }
            for (std::uint32_t j = 0; j < method.locals.count; ++j) {
                check_var(p.vars[method.locals.begin + j]);
            }
        }
    }

    // 找到与 name 匹配的第一处声明位置（W9d：DECL_DUPLICATE 指向声明行）。
    // 重复诊断可能成千上万条；预先按原搜索优先级建立 名字→首个声明位置 索引，
    // 避免每条诊断都线性扫描全部声明。
    void build_decl_loc_index() const {
        DeclLocIndex& index = decl_loc_index_;
        const auto insert = [](auto& map, std::string&& name,
                               const ast::SourceLoc& loc) {
            if (name.empty() || loc.line == 0) return;
            map.emplace(std::move(name), loc);  // 先出现者优先
        };
        for (const ast::VarDecl& var : program->vars) {
            insert(index.global, text_of(*program, var.name), var.loc);
        }
        for (const ast::ConstDecl& constant : program->consts) {
            insert(index.global, text_of(*program, constant.name), constant.loc);
        }
        for (const ast::TypeDecl& type : program->types) {
            insert(index.global, text_of(*program, type.name), type.loc);
        }
        for (const ast::DllDecl& dll : program->dlls) {
            insert(index.global, text_of(*program, dll.name), dll.loc);
        }
        for (const ast::Method& method : program->methods) {
            insert(index.global, text_of(*program, method.name), method.loc);
        }
        for (const ast::Assembly& assembly : program->assemblies) {
            insert(index.global, text_of(*program, assembly.name),
                   assembly.loc);
        }
        index.built = true;
    }

    const ast::SourceLoc* find_decl_loc_entry(
        const std::string& name, std::uint32_t method_index) const {
        if (!decl_loc_index_.built) build_decl_loc_index();
        if (method_index != 0 && method_index <= program->methods.size()) {
            auto found_method = decl_loc_index_.methods.find(method_index);
            if (found_method == decl_loc_index_.methods.end()) {
                std::unordered_map<std::string, ast::SourceLoc> scoped;
                const ast::Method& method =
                    program->methods[method_index - 1];
                for (std::uint32_t i = 0; i < method.params.count; ++i) {
                    const ast::VarDecl& var =
                        program->vars[method.params.begin + i];
                    const std::string var_name =
                        text_of(*program, var.name);
                    if (!var_name.empty() && var.loc.line != 0) {
                        scoped.emplace(var_name, var.loc);
                    }
                }
                for (std::uint32_t i = 0; i < method.locals.count; ++i) {
                    const ast::VarDecl& var =
                        program->vars[method.locals.begin + i];
                    const std::string var_name =
                        text_of(*program, var.name);
                    if (!var_name.empty() && var.loc.line != 0) {
                        scoped.emplace(var_name, var.loc);
                    }
                }
                found_method =
                    decl_loc_index_.methods.emplace(method_index,
                                                    std::move(scoped))
                        .first;
            }
            const auto in_method = found_method->second.find(name);
            if (in_method != found_method->second.end()) {
                return &in_method->second;
            }
        }
        const auto found = decl_loc_index_.global.find(name);
        return found == decl_loc_index_.global.end() ? nullptr : &found->second;
    }

    ast::SourceLoc find_decl_loc(const std::string& name,
                                 std::uint32_t method_index) const {
        const ast::SourceLoc* loc =
            find_decl_loc_entry(name, method_index);
        return loc == nullptr ? ast::SourceLoc{} : *loc;
    }

    void add_decl_duplicate(std::vector<BindDiagnostic>& diagnostics,
                            const BindOptions& options, const std::string& name,
                            const std::string& scope,
                            std::uint32_t method_index = 0,
                            std::uint32_t method_tag = 0,
                            const char* code = kDeclDuplicate,
                            std::string message = {}) const {
        BindDiagnostic diagnostic;
        diagnostic.code = code;
        diagnostic.name = name;
        diagnostic.message = message.empty()
                                 ? scope + "中重复声明: " + name
                                 : std::move(message);
        diagnostic.method_index = method_index;
        diagnostic.method_tag = method_tag;
        const ast::SourceLoc loc = find_decl_loc(name, method_index);
        if (loc.file_id != 0) {
            diagnostic.file = text_of(*program, loc.file_id);
        } else {
            diagnostic.file = options.source_name;
        }
        diagnostic.line = loc.line;
        diagnostic.column = loc.column;
        diagnostic.code_offset = loc.byte_offset;
        diagnostics.push_back(std::move(diagnostic));
    }

    // 窗口同名检查使用显式声明位置（控件/窗口无 AST 行号时 loc 为空，
    // 诊断退化为源文件名；有声明行的成员/局部变量仍给出 文件:行:列）。
    void add_decl_duplicate_loc(std::vector<BindDiagnostic>& diagnostics,
                                const BindOptions& options,
                                const std::string& name, std::string message,
                                const ast::SourceLoc& loc,
                                std::uint32_t method_tag = 0) const {
        BindDiagnostic diagnostic;
        diagnostic.code = kDeclDuplicate;
        diagnostic.name = name;
        diagnostic.message = std::move(message);
        diagnostic.method_tag = method_tag;
        if (loc.file_id != 0) {
            diagnostic.file = text_of(*program, loc.file_id);
        } else {
            diagnostic.file = options.source_name;
        }
        diagnostic.line = loc.line;
        diagnostic.column = loc.column;
        diagnostic.code_offset = loc.byte_offset;
        diagnostics.push_back(std::move(diagnostic));
    }

    void add_duplicate(std::vector<BindDiagnostic>& diagnostics,
                       const BindOptions& options, std::uint32_t tag,
                       std::string name, const char* kind) {
        BindDiagnostic diagnostic;
        diagnostic.code = kTagDuplicate;
        diagnostic.name = std::move(name);
        diagnostic.message = std::string(kind) + " TAG 重复: " + hex_tag(tag);
        diagnostic.file = options.source_name;
        diagnostic.ref_kind = ast::RefKind::Variable;
        diagnostics.push_back(std::move(diagnostic));
    }

    void build_names(const ast::Program& p) {
        locals_by_method.resize(p.methods.size());
        params_by_method.resize(p.methods.size());
        assembly_members.resize(p.assemblies.size());
        for (std::uint32_t i = 0; i < p.methods.size(); ++i) {
            const std::string name = text_of(p, p.methods[i].name);
            const ast::Method& method = p.methods[i];
            if (!name.empty() &&
                !is_imported_internal(method.tag, (method.attr & 0x8u) != 0)) {
                method_names[name].push_back(i);
            }
            for (std::uint32_t j = 0; j < method.locals.count; ++j) {
                const ast::VarDecl& decl = p.vars[method.locals.begin + j];
                const std::string var_name = text_of(p, decl.name);
                if (!var_name.empty()) {
                    locals_by_method[i][var_name].push_back(decl.tag);
                }
            }
            for (std::uint32_t j = 0; j < method.params.count; ++j) {
                const ast::VarDecl& decl = p.vars[method.params.begin + j];
                const std::string var_name = text_of(p, decl.name);
                if (!var_name.empty()) {
                    params_by_method[i][var_name].push_back(decl.tag);
                }
            }
        }
        for (std::uint32_t i = 0; i < p.assemblies.size(); ++i) {
            const ast::Assembly& assembly = p.assemblies[i];
            for (std::uint32_t j = 0; j < assembly.members.count; ++j) {
                const ast::VarDecl& decl = p.vars[assembly.members.begin + j];
                const std::string name = text_of(p, decl.name);
                if (!name.empty()) {
                    assembly_members[i][name].push_back(decl.tag);
                }
            }
        }
        // 常量/全局/类型/DLL 的“公开”并不总是由标志位表达（模块导入把
        // 有名常量/全局一律视为公开），因此只有方法用 attr&0x8 判定内外，
        // 其余符号继续按名字参与解析。
        for (std::uint32_t j = 0; j < p.globals.count; ++j) {
            const ast::VarDecl& decl = p.vars[p.globals.begin + j];
            const std::string name = text_of(p, decl.name);
            if (!name.empty()) global_names[name].push_back(decl.tag);
        }
        for (std::uint32_t i = 0; i < p.consts.size(); ++i) {
            const std::string name = text_of(p, p.consts[i].name);
            if (!name.empty()) const_names[name].push_back(i);
        }
        for (std::uint32_t i = 0; i < p.types.size(); ++i) {
            const std::string name = text_of(p, p.types[i].name);
            if (!name.empty()) type_names[name].push_back(i);
        }
        for (std::uint32_t i = 0; i < p.dlls.size(); ++i) {
            const std::string name = text_of(p, p.dlls[i].name);
            if (!name.empty()) dll_names[name].push_back(i);
        }
        for (std::uint32_t i = 0; i < p.windows.size(); ++i) {
            const std::string name = text_of(p, p.windows[i].name);
            if (!name.empty()) window_names[name].push_back(i);
        }
    }

    void build_library_tables() {
        for (std::uint32_t lib = 0; lib < lib_infos.size(); ++lib) {
            const std::shared_ptr<const libmeta::LibraryInfo>& info =
                lib_infos[lib];
            if (info == nullptr) continue;
            const std::string short_name =
                info->short_name.empty() ? std::string("lib") + std::to_string(lib)
                                         : info->short_name;
            for (std::uint32_t i = 0; i < info->commands.size(); ++i) {
                const libmeta::CommandInfo& command = info->commands[i];
                LibCommand symbol;
                symbol.lib = static_cast<std::uint16_t>(lib);
                symbol.index = i;
                symbol.name = command.name;
                symbol.eg_name = command.eg_name;
                symbol.short_name = short_name;
                symbol.category = command.category;
                symbol.arg_count = command.arg_count;
                symbol.reserved = command.reserved;
                symbol.state = command.state;
                symbol.ret_type = command.ret_type;
                symbol.member = command.is_member();
                symbol.has_impl = command.has_impl;
                symbol.args.reserve(command.args.size());
                for (const libmeta::ArgInfo& arg : command.args) {
                    LibArg copied;
                    copied.name = arg.name;
                    copied.type = arg.type;
                    copied.state = arg.state;
                    symbol.args.push_back(std::move(copied));
                }
                const std::uint32_t index =
                    static_cast<std::uint32_t>(lib_commands.size());
                lib_commands.push_back(std::move(symbol));
                lib_command_by_key.emplace(
                    (static_cast<std::uint64_t>(lib) << 32) | i, index);
                if (!lib_commands.back().name.empty()) {
                    lib_command_names.emplace(lib_commands.back().name, index);
                }
                if (!lib_commands.back().eg_name.empty()) {
                    lib_command_eg_names.emplace(lib_commands.back().eg_name,
                                                 index);
                }
            }
            for (std::uint32_t i = 0; i < info->constants.size(); ++i) {
                const libmeta::ConstInfo& constant = info->constants[i];
                LibConstant symbol;
                symbol.lib = static_cast<std::uint16_t>(lib);
                symbol.index = i;
                symbol.name = constant.name;
                symbol.eg_name = constant.eg_name;
                symbol.short_name = short_name;
                const std::uint32_t index =
                    static_cast<std::uint32_t>(lib_constants.size());
                lib_constants.push_back(std::move(symbol));
                if (!lib_constants.back().name.empty()) {
                    lib_const_names.emplace(lib_constants.back().name, index);
                }
                if (!lib_constants.back().eg_name.empty()) {
                    lib_const_eg_names.emplace(lib_constants.back().eg_name,
                                               index);
                }
            }
            for (std::uint32_t i = 0; i < info->types.size(); ++i) {
                const libmeta::DataTypeInfo& type = info->types[i];
                LibType symbol;
                symbol.lib = static_cast<std::uint16_t>(lib);
                symbol.index = i;
                symbol.name = type.name;
                symbol.eg_name = type.eg_name;
                symbol.element_count = type.element_count;
                symbol.cmd_indices.assign(type.cmd_indices.begin(),
                                          type.cmd_indices.end());
                symbol.meta = &type;
                const std::uint32_t index =
                    static_cast<std::uint32_t>(lib_types.size());
                lib_types.push_back(std::move(symbol));
                lib_type_by_key.emplace(
                    (static_cast<std::uint64_t>(lib) << 32) | i, index);
            }
        }
    }
};

// ---- 共享 helper 声明（定义见同目录 bind_*.cpp） ----

void assign_tags(ast::Program& program, BindStats& stats,
                 const std::vector<std::uint32_t>& preserved_tags,
                 std::unordered_map<std::uint32_t, std::uint32_t>* aliases,
                 bool global_tag_low = false,
                 const std::vector<std::uint32_t>& fixed_tags = {});

// B124：把 Program::type_code_aliases（0x500 符号名类型别名 + 模块导入生成
// 的旧/克隆 TAG → 消费者声明 TAG）并入检查期类型别名表。assign_tags 只登记
// 程序集 TAG 别名；`.e check` 路径不调用 assign_tags，若不并入，类型比较
// 会把同名的“旧 TAG”与“声明 TAG”当成两种类型误报 10044。
// 已存在的键不覆盖（assign_tags 的重排结果优先）。
void merge_type_code_aliases(
    const ast::Program& program,
    std::unordered_map<std::uint32_t, std::uint32_t>& aliases);

void demote_imported_symbols(
    ast::Program& program, const std::vector<std::uint32_t>& preserved_tags);

bool is_module_symbol(std::uint32_t tag);

bool ascii_iequal(std::string_view left, std::string_view right);

bool is_hidden_module_symbol_name(const BindOptions& options,
                                  const std::string& name);

bool is_project_source_class(const ast::Program& program,
                             const BindOptions& options,
                             const Symbols& symbols,
                             std::uint32_t assembly_index);

std::uint32_t receiver_assembly_index(const Symbols& symbols,
                                      std::uint32_t type_code);

bool assembly_declares_member(const ast::Program& program,
                              std::uint32_t assembly_index,
                              std::uint32_t tag);

std::uint32_t declaring_assembly_of_member(const ast::Program& program,
                                           const Symbols& symbols,
                                           std::uint32_t assembly_index,
                                           std::uint32_t tag);

bool is_class_member_tag_space(std::uint32_t tag);

bool is_dangling_class_member(const ast::Program& program,
                              const Symbols& symbols, std::uint32_t tag,
                              std::uint32_t receiver_type_code);

void scan_inherited_members(
    const ast::Program& program, const Symbols& symbols,
    const BindOptions& options,
    const std::unordered_set<std::uint32_t>& imported_refs, BindResult& result,
    std::unordered_set<std::uint32_t>* diagnosed_refs = nullptr,
    // B101：txt 通路的窄口径复核只扫描 imported_method_tags 覆盖的导入
    // 模块方法体（binder 已对消费者源码方法报过 10006，避免重复诊断）。
    bool imported_only = false);

std::uint32_t assembly_index_for_window(const ast::Program& program,
                                        const Symbols& symbols,
                                        std::uint32_t window_index);

std::uint32_t lib_command_static_ret(const LibCommand* command);

std::function<std::string(std::uint32_t)> make_component_type_probe(
    const Symbols& symbols);

// B100 R3 Q1/Q2：类型码 → 支持库类型元数据（是否库类型/是否枚举/中文名）。
// 复用与组件型探测相同的 .fne 按需加载与工程 0x300 GUID/版本校验；缺库/
// 下标越界/声明不符返回 is_library_type=false（调用方保守放行）。
std::function<LibraryTypeProbeResult(std::uint32_t)> make_library_type_probe(
    const Symbols& symbols);

std::function<PropertyProbeResult(std::uint32_t, std::string_view)>
make_property_probe(const Symbols& symbols);

void report_invalid_constant_tags(const ast::Program& program,
                                  const BindOptions& options,
                                  BindResult& result, bool text_ast);

// ECL 10092：变量自身赋值 / `v ＝ v × 1`（×1/÷1 恒等消除后化简为自身）。
// reachable 非空时只检查可达方法（`&方法` 目标按编译根传播）。
// symbols 非空时按当前方法作用域解析 LHS 声明类型：直接 `v ＝ v` 对所有
// 类型报 10092；恒等消除命中只对数值型 LHS 报（B99 Q2）。
void check_self_assignment(
    const ast::Program& program, const BindOptions& options,
    BindResult& result,
    const std::unordered_set<std::uint32_t>* skip_method_tags = nullptr,
    const std::vector<std::uint8_t>* reachable = nullptr,
    const Symbols* symbols = nullptr);

// B100 Q3：在调用图可达集合 base 上补一次“调用 + `&方法` 取地址”闭包。
// ECL 把 `&f` 的目标当作编译根：其方法体内的返回类型/调用实参错误照常报
// 10044（docs/reference/b100-subptr-reachability.md §0）。skip_method_tags
// （导入模块方法）不作为根、也不被扫描。结果尺寸与 program.methods 一致。
std::vector<std::uint8_t> method_reachability_with_subptr(
    const ast::Program& program, const std::vector<std::uint8_t>& base,
    const std::unordered_set<std::uint32_t>* skip_method_tags);

// 导入模块方法体由模块 `.ec` 预编译，不属于消费者源码，不参与消费者
// 类型检查（check/exe/txt 同口径）：从可达集合中清除 imported_method_tags
// 对应的方法，避免模块体里的悬空 TAG/局部引用在消费者变量空间误解析后
// 报出 ECL 不存在的 10044 等诊断。
void clear_imported_reachable(const ast::Program& program,
                              const BindOptions& options,
                              std::vector<std::uint8_t>& reachable);

void check_dll_component_params(
    const ast::Program& program, const Symbols& symbols,
    const BindOptions& options,
    const std::unordered_map<std::uint32_t, std::uint32_t>& aliases,
    BindResult& result);

// T22d2/B106：ECL 名称连接期拒绝非法 `.DLL命令` 返回类型（10016）。导入
// 模块的 DLL 声明同样在 ECL 消费者编译导入模块时被校验（B106 实测默认
// 声明桩与裸模块记录两种形态均 -5/10016），因此本工程源码与导入声明
// 一律校验，不按 TAG 跳过。
void check_dll_return_types(const ast::Program& program,
                            const BindOptions& options, BindResult& result);

// 2026-12-19（错误代码对拍）：
//   - 启动子程序格式（ECL 10020）；
//   - 继承类覆盖方法调用定义格式（ECL 10117）；
//   - 自定义数据类型/类成员递归嵌套（ECL 10017 / 10113）。
void check_startup_signature(const ast::Program& program,
                             const BindOptions& options, BindResult& result);
void check_class_overrides(const ast::Program& program,
                           const Symbols& symbols, const BindOptions& options,
                           BindResult& result);
void check_type_recursion(const ast::Program& program,
                          const BindOptions& options, BindResult& result);

void promote_declaration_diagnostics(
    std::vector<BindDiagnostic>& diagnostics, BindResult& result);

void report_cross_table_duplicates(const ast::Program& program,
                                   const BindOptions& options,
                                   BindResult& result);

void report_byte_set_member_multi_index(
    const ast::Program& program, const Symbols& symbols,
    const BindOptions& options,
    const std::unordered_set<std::uint32_t>& imported_refs,
    BindResult& result);

// C97-1 / B98：ECL 对 `&方法`（RefKind::SubPtr）目标的形参在取地址阶段
// 按 数组 10060 → 可空 10061 → 字节集 10063 的顺序拒绝，不生成 thunk：
//   错误(10060): 被取地址的子程序“X”的参数 N 不能为数组。
//   错误(10061): 被取地址的子程序“X”的参数 N 不能具有“可空”标志。
//   错误(10063): 被取地址的子程序“X”的参数 N 必须是基本数据类型，且不能为字节集。
// ECL 1.2.5.7 实测（docs/reference/b95-thunk-byteset-return.md §2.1、
// docs/reference/b98-misc-probes.md §3.5）；`可空 字节集` 报 10061。
// 只检查 SubPtr 目标，类 vtable/普通方法调用保持现状（vtable 适配是 ecxx
// 外部 COM 扩展）。reachable 非空时只报可达方法体中的 `&` 引用。
void report_subptr_param_kinds(const ast::Program& program,
                               const Symbols& symbols,
                               const BindOptions& options,
                               BindResult& result,
                               const std::vector<std::uint8_t>* reachable =
                                   nullptr);

void rewrite_implicit_receivers(ast::Program& program, const Symbols& symbols);

void normalize_window_assembly_member_access(ast::Program& program,
                                             SymbolNameRebindStats& stats);

void run_binder(ast::Program& program, Symbols& symbols,
                const BindOptions& options, BindResult& result);

// B101：TextCode 展开语句的窗口接收者预绑定（在 run_binder_for_statements
// 之前调用）。只遍历展开语句子树，按“未绑定 + 名字精确命中 + 未被局部/
// 参数/程序集成员/全局遮蔽”把
//   1. 窗口对象名 → RefKind::Window（TAG 交给 resolve_window 绑 self_tag）；
//   2. 裸控件/菜单名（仅所属窗口程序集）→ Variable/TAG/bound；
//   3. `窗口X.控件` 内层 Member 扁平化为控件 RefExpr；
//   4. 窗口属性 Member 按 krnln 窗口类型属性表绑 1 基属性号。
// 控件成员（属性/成员命令）不在此绑定，交给 binder 按 control_types 类型解析。
// 定义见 bind_textcode_window.cpp。
void prebind_text_code_window_refs(
    ast::Program& program, const Symbols& symbols, const BindOptions& options,
    const std::vector<std::pair<ast::StmtId, std::uint32_t>>& statements);

// B101：只绑定指定语句子树与 ref_id >= min_ref_id 的新引用（TextCode 展开）。
void run_binder_for_statements(
    ast::Program& program, Symbols& symbols, const BindOptions& options,
    BindResult& result,
    const std::vector<std::pair<ast::StmtId, std::uint32_t>>& statements,
    std::uint32_t min_ref_id, std::uint32_t max_ref_id);

void run_call_checker(const ast::Program& program, const Symbols& symbols,
                      const BindOptions& options, BindResult& result,
                      const std::vector<std::uint8_t>* reachable);

void run_checker(const ast::Program& program, const BindOptions& options,
                 BindResult& result);

// B101f：DLL 工程（程序类型 2）把公开导出方法追加为返回值检查的可达根。
// 定义见 bind_check.cpp；bind.cpp（txt 绑定）与 bind_check.cpp 的两处
// check 编排共用。
void append_dll_export_roots(const ast::Program& program,
                             const BindOptions& options,
                             ReturnCheckOptions& return_options);

// B101 D5/S1：程序类型 1000 的公开方法是 ECL 模块编译根。只在常规可达
// 集合之外对公开方法再跑一遍 CallChecker，保留数组命令实参错误
// （10050/10051/10052）与 10044；实参被推断为“空白型”的 10044 属于
// 依赖签名恢复缺口，过滤掉。
// 定义见 bind_check.cpp；bind.cpp / Checker::run / `.e` exe 通路共用。
void run_module_array_root_check(
    const ast::Program& program, const Symbols& symbols,
    const BindOptions& options,
    const std::vector<std::uint8_t>& base_reachable, BindResult& result);

// B101 S1：程序类型 1000 的公开方法体在 ECL `make -p` 下 10044 致命
// （私有未调用方法不检查）。“常规可达集之外”的公开方法需要单独跑一遍
// 返回值检查，并且只保留 ECL_10044（其它码的依赖签名误报历史见 D5）。
// 定义见 bind_check.cpp；三个 check 编排入口共用。
void run_module_type_root_check(
    const ast::Program& program, const Symbols& symbols,
    const BindOptions& options,
    const std::vector<std::uint8_t>& base_reachable, BindResult& result);

bool symbol_rebind_debug_enabled();

bool module_fill_mode_enabled();

bool scan_gate_enabled();


}  // namespace bind_detail
}  // namespace ecxx::bind
