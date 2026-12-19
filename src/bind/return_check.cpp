// ecxx — 返回值编译期检查实现
//
// 规则见 docs/reference/return-check-plan.md：
//   - 类型兼容矩阵（10044）与赋值一致；
//   - 完备性（10022）只看 If/IfTrue/Judge/Loop/Block/Return；
//   - 可达性门控：只有从启动方法可达的方法参与检查。
#include "bind/return_check.h"

#include "ast/fold.h"
#include "ast/visit.h"
#include "bind/stage_trace.h"
#include "common/hex.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ecxx::bind {

// 六种数值型：字节/短整数/整数/长整数/小数/双精度（不含逻辑/日期）。
// 同时兼容 0x80000001（旧“整数型”编码）与 0x8000WW01。
bool is_numeric_type_code(std::uint32_t code) noexcept {
    return (code & 0xFFFF00FFu) == 0x80000001u;
}

bool is_builtin_type_code(std::uint32_t code) noexcept {
    switch (code) {
        case kTypeGeneric:
        case kTypeByte:
        case kTypeShort:
        case kTypeInt:
        case kTypeLong:
        case kTypeFloat:
        case kTypeDouble:
        case kTypeBool:
        case kTypeDate:
        case kTypeText:
        case kTypeBinary:
        case kTypeSubPtr:
            return true;
        default:
            return false;
    }
}

bool is_checkable_type_code(std::uint32_t code) noexcept {
    if (code == 0 || is_builtin_type_code(code) ||
        is_numeric_type_code(code) || code == kTypeVariant) {
        return true;
    }
    // 自定义数据类型（0x41）与类程序集（0x49）按类型码精确相等判定。
    // 其它内部/库类型（语句型 0x80000008、变体型 65585、0x0001xxxx 等）
    // 兼容规则未实测，保守放行。
    const std::uint32_t space = code & 0xFF000000u;
    return space == 0x41000000u || space == 0x49000000u;
}

bool is_component_type_code(const ReturnCheckOptions& options,
                            std::uint32_t code) {
    return options.component_type_name &&
           !options.component_type_name(code).empty();
}

bool type_zero_as_int_enabled() {
    const char* raw = std::getenv("ECXX_TYPE_ZERO_AS_INT");
    if (raw == nullptr) return true;
    std::string value(raw);
    for (char& ch : value) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return value.empty() || (value != "0" && value != "no" &&
                             value != "false" && value != "off");
}

namespace {

// 类型码常量在 return_check.h 中定义（调用检查共用）。

// 核心库内联运算符序号（与 codegen/method_codegen.cpp 一致）。
constexpr std::uint16_t kOpMul = 15;
constexpr std::uint16_t kOpDiv = 16;
constexpr std::uint16_t kOpIntDiv = 17;
constexpr std::uint16_t kOpMod = 18;
constexpr std::uint16_t kOpAdd = 19;
constexpr std::uint16_t kOpSub = 20;
constexpr std::uint16_t kOpNeg = 21;
constexpr std::uint16_t kOpEq = 38;
constexpr std::uint16_t kOpNe = 39;
constexpr std::uint16_t kOpLt = 40;
constexpr std::uint16_t kOpGt = 41;
constexpr std::uint16_t kOpLe = 42;
constexpr std::uint16_t kOpGe = 43;
constexpr std::uint16_t kOpApprox = 44;
constexpr std::uint16_t kOpAnd = 45;
constexpr std::uint16_t kOpOr = 46;
constexpr std::uint16_t kOpNot = 47;
constexpr std::uint16_t kOpBitNot = 48;
constexpr std::uint16_t kOpBitAnd = 49;
constexpr std::uint16_t kOpBitOr = 50;
constexpr std::uint16_t kOpBitXor = 51;

constexpr std::uint32_t kMaxInferDepth = 512;

bool is_unknown(std::uint32_t code) noexcept {
    return code == kReturnCheckUnknownType;
}

bool is_operator_op(std::uint32_t op) noexcept {
    switch (op) {
        case kOpMul:
        case kOpDiv:
        case kOpIntDiv:
        case kOpMod:
        case kOpAdd:
        case kOpSub:
        case kOpNeg:
        case kOpEq:
        case 39:
        case 40:
        case 41:
        case 42:
        case 43:
        case kOpApprox:
        case kOpAnd:
        case kOpOr:
        case kOpNot:
        case kOpBitAnd:
        case kOpBitOr:
        case kOpBitXor:
            return true;
        default:
            return false;
    }
}

std::uint32_t op_of(const ast::Program& program, const ast::Expr& expr) {
    if (expr.u16a != 0) return expr.u16a;
    const ast::Ref* ref = ast::ref_at(program, expr.ref);
    return ref == nullptr ? 0u : ref->tag;
}

// 核心库内联命令 `选择`(201) / `多项选择`(202)。codegen 以 reserved 40/41
// 识别；bind 只看 Core Ref 的 tag。
constexpr std::uint16_t kCoreSelect = 201;
constexpr std::uint16_t kCoreChoose = 202;

// B99 Q2：`×/÷/＼/％/－` 是数值专用运算符：ECL 先把两侧操作数转换成
// 双精度小数型，非数值操作数直接报 10044（实测 D:\e\ecl 1.2.5.7，
// tmp/b99q2/logs：文本型/逻辑型/日期时间型/字节集 → 双精度小数型，
// 对 × ÷ ＼ ％ － 同一码与同向文案）。`＋` 不走这条规则（文本连接合法）。
bool is_numeric_only_op(std::uint32_t op) noexcept {
    return op == kOpMul || op == kOpDiv || op == kOpIntDiv ||
           op == kOpMod || op == kOpSub;
}

// 已取证的“非数值操作数”类型：文本/逻辑/日期/字节集（内置）+ 语句型 +
// 支持库非枚举类型。不支持库类型的精确集合由 libmeta `state` 决定，见
// MethodBodyChecker::is_non_numeric_operand（B100 R3 Q1）。

// 自定义数据类型（0x41）/类程序集（0x49）：`＋` 的操作数是结构/类对象时
// ECL 报 10072（实测 tmp/b99plus：结构/类 ＋ 整数、结构/类 ＋ 文本）。
bool is_aggregate_type_code(std::uint32_t code) noexcept {
    const std::uint32_t space = code & 0xFF000000u;
    return space == 0x41000000u || space == 0x49000000u;
}

// 语句型/条件语句型（与 bind_check.cpp 的 kStatementTypeCode 同值）。
constexpr std::uint32_t kTypeStatement = 0x80000008u;

// B100 R3 Q2：`＋` 的库类型拒绝判据不是代码段（旧实现误用 0x0001xxxx）：
// ECL 的规则是“支持库类型且非枚举/值类型”即 10072。枚举位由 libmeta
// DataTypeInfo.state & 0x00400000 给出（变体类型 0x00010032/CnCalendar
// 天干等为枚举，按整数型参与运算；字体/对象/链表/栈/表/农历日期框等拒绝）。
// 判定移到 MethodBodyChecker::is_add_rejected_object_type（需要 options 的
// library_type_probe；元数据缺失/未知类型保守放行）。

std::string hex_code(std::uint32_t type) {
    return common::format_hex_u32(type, 8, "0x");
}

// ---------- 符号索引 ----------

struct Tables {
    std::unordered_map<std::uint32_t, std::uint32_t> var_by_tag;
    // C40-2b：方法级变量 TAG → 声明下标（该方法自己的参数/局部）。`.e`
    // 允许不同方法复用同一 TAG；返回/赋值类型检查按当前方法查询。
    std::vector<std::unordered_map<std::uint32_t, std::uint32_t>>
        method_var_by_tag;
    std::unordered_map<std::uint32_t, std::uint32_t> method_by_tag;
    std::unordered_map<std::uint32_t, std::uint32_t> dll_by_tag;
    std::unordered_map<std::uint32_t, std::uint32_t> const_by_tag;
    std::unordered_map<std::uint32_t, std::uint32_t> type_by_tag;
    std::unordered_map<std::uint32_t, std::uint32_t> assembly_by_tag;
};

// P5：include_method_scopes=false 时跳过方法级变量索引（可达性 BFS 与
// 表达式类型推断都不用它；调用方另有 bind 已建好的同一张表时也不必重建）。
Tables build_tables(const ast::Program& program,
                    bool include_method_scopes = true) {
    Tables tables;
    tables.var_by_tag.reserve(program.vars.size() * 2 + 1);
    for (std::uint32_t i = 0; i < program.vars.size(); ++i) {
        tables.var_by_tag.emplace(program.vars[i].tag, i);
    }
    if (include_method_scopes) {
        tables.method_var_by_tag.resize(program.methods.size());
        for (std::uint32_t m = 0; m < program.methods.size(); ++m) {
            const auto register_range = [&](const ast::Range& range) {
                for (std::uint32_t j = 0; j < range.count; ++j) {
                    const std::uint32_t index = range.begin + j;
                    if (index >= program.vars.size()) continue;
                    if (program.vars[index].tag != 0) {
                        tables.method_var_by_tag[m].emplace(
                            program.vars[index].tag, index);
                    }
                }
            };
            register_range(program.methods[m].params);
            register_range(program.methods[m].locals);
        }
    }
    tables.method_by_tag.reserve(program.methods.size() * 2 + 1);
    for (std::uint32_t i = 0; i < program.methods.size(); ++i) {
        tables.method_by_tag.emplace(program.methods[i].tag, i);
    }
    tables.dll_by_tag.reserve(program.dlls.size() * 2 + 1);
    for (std::uint32_t i = 0; i < program.dlls.size(); ++i) {
        tables.dll_by_tag.emplace(program.dlls[i].tag, i);
    }
    tables.const_by_tag.reserve(program.consts.size() * 2 + 1);
    for (std::uint32_t i = 0; i < program.consts.size(); ++i) {
        tables.const_by_tag.emplace(program.consts[i].tag, i);
    }
    tables.type_by_tag.reserve(program.types.size() * 2 + 1);
    for (std::uint32_t i = 0; i < program.types.size(); ++i) {
        tables.type_by_tag.emplace(program.types[i].tag, i);
    }
    tables.assembly_by_tag.reserve(program.assemblies.size() * 2 + 1);
    for (std::uint32_t i = 0; i < program.assemblies.size(); ++i) {
        tables.assembly_by_tag.emplace(program.assemblies[i].tag, i);
    }
    return tables;
}

std::string type_code_name(
    const ast::Program& program, const Tables& tables, std::uint32_t code,
    const std::unordered_map<std::uint32_t, std::uint32_t>* aliases =
        nullptr) {
    switch (code) {
        case 0: return "空白型";
        case kTypeByte: return "字节型";
        case 0x80000201u: return "短整数型";
        case kTypeInt:
        case 0x80000001u: return "整数型";
        case 0x80000401u: return "长整数型";
        case kTypeFloat: return "小数型";
        case kTypeDouble: return "双精度小数型";
        case kTypeBool: return "逻辑型";
        case kTypeDate: return "日期时间型";
        case kTypeText: return "文本型";
        case kTypeBinary: return "字节集";
        case kTypeSubPtr: return "子程序指针";
        case kTypeGeneric: return "通用型";
        // B100 R3 Q1：ECL 对语句型操作数的诊断显示名为“条件语句型”。
        case kTypeStatement: return "条件语句型";
        default: break;
    }
    if (const auto found = tables.type_by_tag.find(code);
        found != tables.type_by_tag.end()) {
        const std::string_view name =
            ast::string_at(program, program.types[found->second].name);
        if (!name.empty()) return std::string(name);
    }
    std::uint32_t resolved = code;
    if (aliases != nullptr) {
        const auto alias = aliases->find(code);
        if (alias != aliases->end()) resolved = alias->second;
    }
    if (const auto found = tables.assembly_by_tag.find(resolved);
        found != tables.assembly_by_tag.end()) {
        const std::string_view name =
            ast::string_at(program, program.assemblies[found->second].name);
        if (!name.empty()) return std::string(name);
    }
    // 注：txt 绑定时 parse_txt 的类程序集占位码 `0x49xxxxxx` 与 assign_tags
    // 后的程序集 TAG 不在同一空间，这里不做猜测（避免把类名显示成 `main`）；
    // 诊断退化为“类型码[0x49...]”，接受/拒绝与 10044 码不受影响。
    if (code == kTypeVariant) return "变体型";
    if ((code & 0xFFFF0000u) == 0x00010000u) return "库类型";
    return "类型码[" + hex_code(code) + "]";
}

// ---------- 表达式类型推断 ----------

std::uint32_t lit_kind_type(ast::LitKind kind) {
    switch (kind) {
        case ast::LitKind::Empty: return 0;
        case ast::LitKind::Bool: return kTypeBool;
        case ast::LitKind::Int: return kTypeInt;
        case ast::LitKind::Double: return kTypeDouble;
        case ast::LitKind::Date: return kTypeDate;
        case ast::LitKind::Text: return kTypeText;
        case ast::LitKind::ByteSet: return kTypeBinary;
        case ast::LitKind::SubPtr: return kTypeSubPtr;
        default: return kReturnCheckUnknownType;  // Const/LibConst/TypeEnum
    }
}

// ECL 数值字面量只有 0x17（8 字节 double）一种编码，整数/双精度由**值**决定：
// 值可精确表示为 int32 时是“整数型”，否则是“双精度小数型”。
// 实测（2026-11-10）：1 / 0.0 / -1 / 2147483647 -> 整数型；
// 1.5 / 0.5 / 2147483648 / 10000000000 -> 双精度小数型（10044 文案）。
std::uint32_t numeric_literal_type(std::uint64_t bits) {
    double value = 0.0;
    std::memcpy(&value, &bits, sizeof(value));
    if (value >= -2147483648.0 && value <= 2147483647.0) {
        const double truncated =
            static_cast<double>(static_cast<std::int32_t>(value));
        if (truncated == value) return kTypeInt;
    }
    return kTypeDouble;
}

ValueType infer_expr(const ast::Program& program, const Tables& tables,
                     const ReturnCheckOptions& options, ast::ExprId id,
                     std::uint32_t depth);

// 定义在下方（字面量数组 10039/10040 检查共用）。
bool is_constant_literal(ast::LitKind kind) noexcept;
// 字面量数组元素是否为常量：直接 Literal（含 LitKind::Const）或 txt 的
// `#名称`（RefExpr/RefKind::Constant）。ECL 两者都接受。
bool is_constant_array_element(const ast::Program& program,
                               const ast::Expr* expr);
// 定义在下方（合并后的 MethodBodyChecker 与 ReturnChecker 共用）。
bool is_synthetic_empty_return(const ast::Program& program,
                               const ast::Method& method,
                               const ast::Stmt& stmt);

// ---------- B100 R3 Q4：`选择`/`多项选择` 静态推断 ----------

// 常量数值折叠：规则统一在 `ast/fold.h`（与 codegen 共用）；这里只提供
// bind 的常量声明解析（Tables 的 TAG → consts 下标索引）。
std::optional<double> fold_const_number(const ast::Program& program,
                                        const Tables& tables, ast::ExprId id,
                                        std::uint32_t depth = 0) {
    const auto resolve_const =
        [&program, &tables](std::uint32_t tag) -> const ast::ConstDecl* {
        const auto found = tables.const_by_tag.find(tag);
        if (found == tables.const_by_tag.end()) return nullptr;
        if (found->second >= program.consts.size()) return nullptr;
        return &program.consts[found->second];
    };
    return ast::fold_const_number(program, id, resolve_const, depth);
}

// B101：数值字面量数组按**值**分档元素类型（ECL 1.2.5.7 实测
// docs/reference/b101-literal-array-probes.md §2）：
//   全部为 0..255 的整数 → 字节型；
//   int32 内其余整数（含负数）→ 整数型；
//   任一非整数或超出 int32 → 双精度小数型。
// 各元素都可用 fold_const_number 折叠时返回结果；否则返回 nullopt
// （调用方按非数值/未知元素保守处理）。空数组不属于“数值字面量数组”。
std::optional<std::uint32_t> classify_numeric_literal_array(
    const ast::Program& program, const Tables& tables,
    const ast::Expr& array) {
    if (array.kids.count == 0) return std::nullopt;
    bool any_non_integer_or_overflow = false;
    bool all_in_byte_range = true;
    for (std::uint32_t i = 0; i < array.kids.count; ++i) {
        const ast::ExprId element_id =
            program.arena.expr_children[array.kids.begin + i];
        const std::optional<double> folded =
            fold_const_number(program, tables, element_id);
        if (!folded.has_value() || !std::isfinite(*folded) ||
            std::trunc(*folded) != *folded || *folded < -2147483648.0 ||
            *folded > 2147483647.0) {
            any_non_integer_or_overflow = true;
        } else if (*folded < 0.0 || *folded > 255.0) {
            all_in_byte_range = false;
        }
    }
    if (any_non_integer_or_overflow) return kTypeDouble;
    return all_in_byte_range ? kTypeByte : kTypeInt;
}

// 非常量选择器的分支类型合并（对齐 codegen infer_select_choose 的共同
// 类型规则）：数值（含逻辑）混合升 Double；Date 只与 Date；同类型保留。
struct BranchMerge {
    ValueType type{};
    bool incompatible = false;
};

BranchMerge merge_select_branch(ValueType current, const ValueType& next) {
    if (current.code == next.code) return {current, false};
    const auto numeric = [](std::uint32_t code) {
        return is_numeric_type_code(code) || code == kTypeBool;
    };
    if (numeric(current.code) && numeric(next.code)) {
        if (current.code == kTypeDouble || next.code == kTypeDouble ||
            current.code == kTypeFloat || next.code == kTypeFloat) {
            return {{kTypeDouble, false, false, false}, false};
        }
        if (current.code == kTypeLong && next.code == kTypeLong) {
            return {current, false};
        }
        return {{kTypeInt, false, false, false}, false};
    }
    if (current.code == kTypeDate && next.code == kTypeDate) {
        return {current, false};
    }
    // 未建模类型（库/组件/结构等）之间无法可靠判定：保守放行（返回未知），
    // 不误报 10084。
    if (!is_checkable_type_code(current.code) ||
        !is_checkable_type_code(next.code)) {
        return {{}, false};
    }
    return {{}, true};
}

struct SelectChooseAnalysis {
    ValueType result{};              // 推断结果；未知 = 保守放行
    bool constant_selector = false;  // 选择器/条件为可折叠常量
    bool out_of_range = false;       // 常量索引越界（ECL 10085）
    bool incompatible = false;       // 非常量分支类型不统一（ECL 10084）
    std::uint32_t selected_branch = 0;  // 0 基分支下标
};

// ECL 1.2.5.7 实测（docs/reference/b100r3-diag-probes.md §4）：
//   - 常量选择器静态折叠，只推断/检查选中分支（未选中分支可异构）；
//   - 非常量选择器要求各分支类型相同或可互相转换，否则 10084。
SelectChooseAnalysis analyze_select_choose(
    const ast::Program& program, const Tables& tables,
    const ReturnCheckOptions& options, const ast::Expr& expr, bool choose,
    std::uint32_t depth) {
    SelectChooseAnalysis analysis;
    if (depth > kMaxInferDepth) return analysis;
    const std::uint32_t minimum = choose ? 2u : 3u;
    if (expr.kids.count < minimum ||
        expr.kids.begin + expr.kids.count >
            program.arena.expr_children.size() ||
        (!choose && expr.kids.count != 3)) {
        return analysis;
    }
    const auto child = [&program, &expr](std::uint32_t index) {
        return program.arena.expr_children[expr.kids.begin + index];
    };
    const std::uint32_t branch_count = choose ? expr.kids.count - 1 : 2u;
    if (choose) {
        if (const auto folded = fold_const_number(program, tables, child(0))) {
            const double value = *folded;
            if (!std::isfinite(value) || value < 1.0 ||
                value > static_cast<double>(branch_count) ||
                std::trunc(value) != value) {
                analysis.out_of_range = true;
                return analysis;
            }
            analysis.constant_selector = true;
            analysis.selected_branch =
                static_cast<std::uint32_t>(value) - 1;
        }
    } else {
        if (const auto folded = fold_const_number(program, tables, child(0))) {
            analysis.constant_selector = true;
            analysis.selected_branch = *folded != 0.0 ? 0u : 1u;
        }
    }
    if (analysis.constant_selector) {
        analysis.result = infer_expr(
            program, tables, options, child(1 + analysis.selected_branch),
            depth + 1);
        return analysis;
    }
    // 非常量：合并全部分支。空值向其它分支靠拢；通用型分支不参与冲突
    // （有具体分支时结果取具体分支类型）。
    bool have_concrete = false;
    bool saw_all = false;
    ValueType merged{};
    for (std::uint32_t i = 0; i < branch_count; ++i) {
        const ValueType branch = infer_expr(
            program, tables, options, child(1 + i), depth + 1);
        if (branch.void_call || branch.array) return analysis;
        if (is_unknown(branch.code)) return analysis;
        if (branch.code == 0) continue;  // 空字面量
        if (branch.code == kTypeGeneric) {
            saw_all = true;
            continue;
        }
        if (!have_concrete) {
            merged = branch;
            have_concrete = true;
            continue;
        }
        if (merged.code == branch.code) continue;
        const BranchMerge next = merge_select_branch(merged, branch);
        if (next.incompatible) {
            analysis.incompatible = true;
            return analysis;
        }
        if (is_unknown(next.type.code)) return analysis;  // 保守放行
        merged = next.type;
    }
    if (!have_concrete) {
        if (saw_all) {
            analysis.result = {kTypeGeneric, false, false, false};
        }
        return analysis;
    }
    analysis.result = merged;
    return analysis;
}

// 二元运算类型（ECL 实测，W11 探针）：
//   比较/并且/或者 -> 逻辑型；
//   通用型变形：＋数值 -> 双精度小数型，＋文本 -> 文本型，＋字节集 -> 字节集；
//   文本＋文本 -> 文本型；文本＋数值 -> 未知（ECL 是运算符级 10044，
//   由 MethodBodyChecker::check_add_operands 按操作数方向报，见 B99 Q2b）；
//   字节集＋字节集 -> 字节集；数值 `＋/－/×/÷` 一律双精度（B101f）；
//   其余无法确定则放行。
ValueType infer_binary(std::uint32_t left, std::uint32_t right,
                       std::uint32_t op) {
    if (is_unknown(left) || is_unknown(right)) return {};
    if (left == 0 || right == 0) return {};  // 空白型参与运算：保守放行
    if (op >= kOpEq && op <= kOpApprox) return {kTypeBool, false, false, false};
    if (op == kOpAnd || op == kOpOr) return {kTypeBool, false, false, false};
    if (left == kTypeGeneric || right == kTypeGeneric) {
        if (left == kTypeGeneric && right == kTypeGeneric) return {};
        const std::uint32_t other = left == kTypeGeneric ? right : left;
        if (op == kOpAdd) {
            if (other == kTypeText) return {kTypeText, false, false, false};
            if (other == kTypeBinary) {
                return {kTypeBinary, false, false, false};
            }
        }
        if (is_numeric_type_code(other)) {
            if (op == kOpBitAnd || op == kOpBitOr || op == kOpBitXor ||
                op == kOpIntDiv || op == kOpMod) {
                return {kTypeInt, false, false, false};
            }
            return {kTypeDouble, false, false, false};
        }
        return {};
    }
    if (left == kTypeBinary && right == kTypeBinary && op == kOpAdd) {
        return {kTypeBinary, false, false, false};
    }
    const bool any_text = left == kTypeText || right == kTypeText;
    if (any_text) {
        if (op == kOpAdd && left == kTypeText && right == kTypeText) {
            return {kTypeText, false, false, false};
        }
        // 文本＋数值：ECL 在运算符处报 10044（源类型为“双精度小数型”），
        // 与赋值目标无关（实测 `x ＝ t ＋ 1` / `d ＝ t ＋ 1` 同码同文案）。
        // 这里返回未知，避免赋值/返回检查再补一条方向不同的软 10044；
        // 运算符级诊断由 check_add_operands 统一给出。
        return {};  // 文本与其它类型混合：推断不确定，避免误报
    }
    if (left == kTypeBinary || right == kTypeBinary) return {};
    if (left == kTypeBool || right == kTypeBool || left == kTypeDate ||
        right == kTypeDate) {
        return {};  // 逻辑/日期不参与数值运算；保守放行
    }
    if (!is_numeric_type_code(left) || !is_numeric_type_code(right)) return {};
    if (op == kOpBitAnd || op == kOpBitOr || op == kOpBitXor) {
        return {kTypeInt, false, false, false};
    }
    // 批 3i：`＼` 的结果是截断后的 double（ECL 命令 17）；Long 的
    // ×/÷/％ 也返回 Double。与 codegen infer_binary_type 保持一致。
    if (op == kOpIntDiv) return {kTypeDouble, false, false, false};
    if (op == kOpMod) {
        // 批 3i：`％` 统一命令 18，结果恒为 Double（含 Int％Int）。
        return {kTypeDouble, false, false, false};
    }
    if (op == kOpMul || op == kOpDiv || op == kOpAdd || op == kOpSub) {
        // B101f：ECL 1.2.5.7 的数值 `＋ － × ÷` 一律提升为双精度
        // （批 67 codegen infer_binary_type 已按此实现；实测 `b ＝ 1 － 1`
        // 报“双精度小数型”→逻辑型，tmp/b99plus）。此前 `－` 返回
        // Int/Long、`×/÷` 返回 Int/Double 混合，诊断源类型文案与 ECL
        // 不一致。数值目标之间 Double→Int/Long/Float 均允许，成功路径
        // 不受影响。位运算仍 Int（上方），`＼/％` 仍 Double。
        return {kTypeDouble, false, false, false};
    }
    return {};  // 未知运算符：放行
}

// ---------- 字面量数组分类（B100-R8 Q2/Q5） ----------
// ECL 1.2.5.7 实测（docs/reference/b100r8-closing-probes.md §2/§5）：
//  `{...}` 字面量数组不是一个统一类型：
//   - 文本元素 → 真实“文本型 数组”，`＋` 恒报 10044 →通用型；
//   - 非空整数元素（`{1}`/`{1,2}`）→ 字节集常量锚点
//     （`{1}＋b`、`{1}＋{}`、`{1}＋{1.5}`、`{1}＋{2}` 成功）；
//   - 空 `{}` / 双精度元素 → 不是字节集常量：`＋` 无整数锚点时
//     报 `<X 数组>→双精度小数型`；比较时仍按字面量值参与（＝/≠）。
// `＋` 与比较共用本分类，避免两份规则漂移。
struct LiteralArrayInfo {
    bool literal = false;         // 整个表达式是字面量数组
    bool text = false;            // 文本字面量数组（真实数组）
    bool numeric = false;         // 数值字面量数组（含空 `{}`）
    bool empty = false;           // 空 `{}`（ECL 显示“整数型 数组”）
    bool integer_anchor = false;  // 非空整数元素（字节集常量锚点）
};

LiteralArrayInfo classify_literal_array(const ValueType& type) {
    LiteralArrayInfo info;
    if (!type.array || !type.array_literal) return info;
    info.literal = true;
    if (type.code == kTypeText) {
        info.text = true;
        return info;
    }
    if (!is_numeric_type_code(type.code) && type.code != kTypeByte) {
        return info;  // 逻辑/日期/库类型等字面量数组：未建模，保守处理
    }
    info.numeric = true;
    info.empty = type.empty_literal;
    // B101：字节集锚点 = 非空且**所有元素都在 0..255**（infer_expr 已按值
    // 定型：Byte 恰为 0..255）。`{256}`/`{300}`/`{1,300}`/`{1.5}`/`{}` 都
    // 不是锚点（ECL 1.2.5.7 实测 b101-literal-array-probes §4.2）。
    info.integer_anchor = !info.empty && type.code == kTypeByte;
    return info;
}

// `＋` 的成功折叠：只有“整数字面量锚点”与另一侧字节集/字面量数组配对
// 才产生字节集结果（Q5.2）。文本/无锚点/标量配对由 check_add_pair 报错，
// 这里返回 false（未知 → 不让赋值检查再补一条重复的 10044）。
bool literal_array_add_yields_byteset(const ValueType& left,
                                      const ValueType& right) {
    const LiteralArrayInfo left_info = classify_literal_array(left);
    const LiteralArrayInfo right_info = classify_literal_array(right);
    if (left_info.text || right_info.text) return false;
    const auto peer_ok = [](const LiteralArrayInfo& info,
                            const ValueType& type) {
        if (info.literal) return info.numeric;
        return type.code == kTypeBinary && !type.array;
    };
    if (left_info.numeric && left_info.integer_anchor) {
        return peer_ok(right_info, right);
    }
    if (right_info.numeric && right_info.integer_anchor) {
        return peer_ok(left_info, left);
    }
    return false;
}

ValueType infer_unary(const ast::Program& program, const Tables& tables,
                      const ReturnCheckOptions& options, const ast::Expr& expr,
                      std::uint32_t op, std::uint32_t depth) {
    if (expr.kids.count != 1) return {};
    const ValueType operand = infer_expr(
        program, tables, options, program.arena.expr_children[expr.kids.begin],
        depth + 1);
    if (op == kOpNot) return {kTypeBool, false, false, false};
    if (op == kOpNeg) {
        if (operand.array || is_unknown(operand.code) || operand.code == 0 ||
            operand.code == kTypeGeneric) {
            return {};
        }
        // 批 67 已确认 ECL 的一元负恒按双精度计算（codegen 走 fchs 路径）；
        // B100 T1：诊断源类型也必须是“双精度小数型”（`b ＝ －1` 报
        // 双精度小数型→逻辑型），不再返回操作数原类型。
        if (is_numeric_type_code(operand.code)) {
            return {kTypeDouble, false, false, false};
        }
        // B120：非数值操作数（文本/逻辑/日期/字节集/子程序指针/语句型/
        // 变体型/结构/类/非枚举库类型/数组）在 ECL 是运算符级 10044
        // “<源> → 双精度小数型”。这里返回未知，避免赋值/返回检查再补
        // 一条方向不同（→目标类型）的假诊断；运算符级诊断由
        // check_operator_call_operands 统一给出。
        return {};
    }
    return {};
}

ValueType infer_op_call(const ast::Program& program, const Tables& tables,
                        const ReturnCheckOptions& options,
                        const ast::Expr& expr, std::uint32_t op,
                        std::uint32_t depth) {
    if (op == kOpNeg || op == kOpNot) {
        return infer_unary(program, tables, options, expr, op, depth);
    }
    if (expr.kids.count != 2) return {};
    const ValueType left = infer_expr(
        program, tables, options, program.arena.expr_children[expr.kids.begin],
        depth + 1);
    const ValueType right = infer_expr(
        program, tables, options,
        program.arena.expr_children[expr.kids.begin + 1], depth + 1);
    if (left.array || right.array) {
        // B100-R8 Q5：整数字面量数组锚点 + 字节集/字面量数组 → 字节集结果，
        // 供赋值/返回检查使用（`r ＝ {1}＋{2}` 报 字节集→逻辑型）。
        if (op == kOpAdd && literal_array_add_yields_byteset(left, right)) {
            return {kTypeBinary, false, false, false};
        }
        return {};
    }
    return infer_binary(left.code, right.code, op);
}

// 声明返回类型 -> 静态类型；0 = 无返回值（10066）。
ValueType return_type_value(std::uint32_t ret) {
    if (ret == 0) return {0, false, false, true};
    if ((ret & 0x20000000u) != 0) {  // 数组返回标志（库命令元数据）
        return {ret & ~0x20000000u, true, false, false, 1};
    }
    return {ret, false, false, false};
}

ValueType infer_call(const ast::Program& program, const Tables& tables,
                     const ReturnCheckOptions& options, const ast::Expr& expr,
                     std::uint32_t depth) {
    const ast::Ref* ref = ast::ref_at(program, expr.ref);
    if (ref == nullptr || ref->bound == 0) return {};
    switch (ref->kind) {
        case ast::RefKind::Method: {
            const auto found = tables.method_by_tag.find(ref->tag);
            if (found == tables.method_by_tag.end()) return {};
            return return_type_value(program.methods[found->second].ret_type);
        }
        case ast::RefKind::Dll: {
            const auto found = tables.dll_by_tag.find(ref->tag);
            if (found == tables.dll_by_tag.end()) return {};
            return return_type_value(program.dlls[found->second].ret_type);
        }
        case ast::RefKind::Core:
            // B107：662 `复制易包常量`（CloneConstData，Core 命令）在 ECL
            // 中被静态内联成实参类型（R12-N5 §4.3；codegen 的
            // transparent_clone_const_arg 已按同规则解包）。库元数据把返回
            // 类型声明为通用型，若照搬会把 `w(变体型) ＝ 复制易包常量(v)`
            // 误判为 通用型→变体型（fixture r32-clone-module/p5 的 ECL
            // 黄金接受该写法）。这里按实参推断，与 ECL 一致。
            if (ref->tag == 662 && expr.kids.count == 1 &&
                expr.kids.begin < program.arena.expr_children.size()) {
                return infer_expr(
                    program, tables, options,
                    program.arena.expr_children[expr.kids.begin], depth + 1);
            }
            // B100 R3 Q4：`选择`(201)/`多项选择`(202) 静态返回类型。
            // 常量选择器只推断选中分支；非常量分支按共同类型合并
            //（10085/10084 由 MethodBodyChecker 在遍历时报告）。
            if (ref->tag == kCoreSelect || ref->tag == kCoreChoose) {
                return analyze_select_choose(program, tables, options, expr,
                                             ref->tag == kCoreChoose, depth)
                    .result;
            }
            if (is_operator_op(ref->tag)) {
                return infer_op_call(program, tables, options, expr,
                                     static_cast<std::uint32_t>(ref->tag),
                                     depth);
            }
            break;
        case ast::RefKind::Lib:
            break;
        default:
            return {};
    }
    // 支持库命令：返回类型来自库元数据；未知时保守放行。
    if (!options.lib_command_ret_type) return {};
    const std::uint32_t ret = options.lib_command_ret_type(
        ref->lib, static_cast<std::uint32_t>(ref->tag));
    if (is_unknown(ret)) return {};
    return return_type_value(ret);
}

// C40-2：变量 TAG → 声明下标。调用检查逐方法提供 method_var_by_tag，
// 不同方法的同 TAG 局部按当前方法解析；否则沿用全表首个映射。
std::uint32_t variable_decl_index(const Tables& tables,
                                  const ReturnCheckOptions& options,
                                  std::uint32_t tag) {
    if (options.method_var_by_tag != nullptr) {
        const auto scoped = options.method_var_by_tag->find(tag);
        if (scoped != options.method_var_by_tag->end()) {
            return scoped->second;
        }
    }
    const auto found = tables.var_by_tag.find(tag);
    return found == tables.var_by_tag.end() ? UINT32_MAX : found->second;
}

ValueType infer_expr(const ast::Program& program, const Tables& tables,
                     const ReturnCheckOptions& options, ast::ExprId id,
                     std::uint32_t depth) {
    if (id == 0 || depth > kMaxInferDepth) return {};
    const ast::Expr* expr = ast::expr_at(program, id);
    if (expr == nullptr) return {};
    switch (expr->kind) {
        case ast::ExprKind::Literal: {
            const auto kind = static_cast<ast::LitKind>(expr->lit_kind);
            if (kind == ast::LitKind::Const) {
                const ast::Ref* ref = ast::ref_at(program, expr->ref);
                if (ref == nullptr) return {};
                const auto found = tables.const_by_tag.find(ref->tag);
                if (found == tables.const_by_tag.end()) return {};
                const ast::ConstDecl& decl = program.consts[found->second];
                std::uint32_t code = lit_kind_type(decl.kind);
                if (is_unknown(code)) return {};
                if (decl.kind == ast::LitKind::Double) {
                    code = numeric_literal_type(decl.value);
                }
                return {code, false, false, false};
            }
            if (kind == ast::LitKind::LibConst ||
                kind == ast::LitKind::TypeEnum) {
                return {};  // 库常量/类型枚举类型未知：保守放行
            }
            std::uint32_t code = lit_kind_type(kind);
            if (is_unknown(code)) return {};
            if (kind == ast::LitKind::Double) {
                code = numeric_literal_type(expr->value);
            }
            return {code, false, false, false};
        }
        case ast::ExprKind::RefExpr: {
            const ast::Ref* ref = ast::ref_at(program, expr->ref);
            if (ref == nullptr || ref->bound == 0) return {};
            switch (ref->kind) {
                case ast::RefKind::Variable:
                case ast::RefKind::Member:
                case ast::RefKind::Window: {
                    const std::uint32_t index =
                        variable_decl_index(tables, options, ref->tag);
                    if (index == UINT32_MAX || index >= program.vars.size()) {
                        // B101 S5：文本行预绑定的窗口控件/菜单（不含在
                        // Symbols 变量表中）按 control_types 得到单元类型。
                        if (options.control_types != nullptr) {
                            const auto control =
                                options.control_types->find(ref->tag);
                            if (control != options.control_types->end() &&
                                control->second != 0) {
                                return {control->second, false, false, false};
                            }
                        }
                        return {};
                    }
                    const ast::VarDecl& var = program.vars[index];
                    std::uint32_t code = var.type;
                    const bool type_array = (code & 0x20000000u) != 0;
                    if (type_array) code &= ~0x20000000u;
                    const bool array = type_array || var.dims > 0 ||
                                       (var.flags & 8u) != 0;
                    // ECL：声明类型码 0 = 整数型（默认类型），不是“未知”。
                    // 保留数组标记/维数，避免无类型数组被当成标量。
                    if (code == 0) {
                        if (!options.type_zero_as_int) return {};
                        code = kTypeInt;
                    }
                    // 动态数组位/数组标志没有维数信息：按 1 维处理。
                    const std::uint8_t dims =
                        var.dims > 0 ? var.dims
                                     : (array ? std::uint8_t{1}
                                              : std::uint8_t{0});
                    return {code, array, false, false, dims};
                }
                case ast::RefKind::Constant: {
                    const auto found = tables.const_by_tag.find(ref->tag);
                    if (found == tables.const_by_tag.end()) return {};
                    const ast::ConstDecl& decl =
                        program.consts[found->second];
                    std::uint32_t code = lit_kind_type(decl.kind);
                    if (is_unknown(code)) return {};
                    if (decl.kind == ast::LitKind::Double) {
                        code = numeric_literal_type(decl.value);
                    }
                    return {code, false, false, false};
                }
                case ast::RefKind::Method:
                case ast::RefKind::SubPtr:
                    return {kTypeSubPtr, false, false, false};
                default:
                    return {};
            }
        }
        case ast::ExprKind::Member: {
            const ast::Ref* ref = ast::ref_at(program, expr->ref);
            if (ref == nullptr) return {};
            const std::uint32_t member_index =
                variable_decl_index(tables, options, ref->tag);
            if (member_index == UINT32_MAX ||
                member_index >= program.vars.size()) {
                // 控件/窗口属性（如 `日期框.今天`）：由 bind 层按本机库
                // 元数据探测。当前只识别日期时间型，用于 ECL 10044。
                if (options.property_probe) {
                    const ValueType base = infer_expr(
                        program, tables, options, expr->expr_a, depth + 1);
                    if (!is_unknown(base.code) && !base.array) {
                        const PropertyProbeResult probe =
                            options.property_probe(
                                base.code,
                                ast::string_at(program, ref->name));
                        if (probe.type_code != kReturnCheckUnknownType) {
                            return {probe.type_code, false, false, false, 0};
                        }
                    }
                }
                return {};
            }
            const ast::VarDecl& var = program.vars[member_index];
            std::uint32_t code = var.type;
            const bool type_array = (code & 0x20000000u) != 0;
            if (type_array) code &= ~0x20000000u;
            // C28-1：`obj.成员` 声明类型码 0 与变量/全局一致，ECL 视为
            // 整数型（不是未知）。保留数组标记/维数，无类型数组成员不当
            // 标量。回退开关同 C27-2（ECXX_TYPE_ZERO_AS_INT=0）。
            if (code == 0) {
                if (!options.type_zero_as_int) return {};
                code = kTypeInt;
            }
            const bool array = type_array || var.dims > 0 ||
                               (var.flags & 8u) != 0;
            const std::uint8_t dims =
                var.dims > 0 ? var.dims
                             : (array ? std::uint8_t{1} : std::uint8_t{0});
            return {code, array, false, false, dims};
        }
        case ast::ExprKind::Index: {
            const ValueType base =
                infer_expr(program, tables, options, expr->expr_a, depth + 1);
            if (base.array) {
                // ECL 实测（w39_insert_member 的 ECL 向量）：多维数组的
                // 单级下标作右值时仍按**元素标量**处理
                //（`到文本 (m [1])` 对 "2,3" 数组输出首元素）。
                return {base.code, false, false, false, 0};
            }
            if (base.code == kTypeBinary) {
                return {kTypeByte, false, false, false};
            }
            // 多维坐标 `a[1][2]`：外层下标的 base 是上一级 Index 的元素
            // 类型。ECL 仍按同一数组的元素类型检查（a[1][2]＝“文本”报
            // 10044），所以连续下标保持元素类型，而不是丢弃为未知。
            const ast::Expr* inner =
                ast::expr_at(program, expr->expr_a);
            if (inner != nullptr && inner->kind == ast::ExprKind::Index &&
                !is_unknown(base.code) && base.code != 0) {
                return base;
            }
            return {};  // 文本/标量下标：不确定
        }
        case ast::ExprKind::CallExpr:
            return infer_call(program, tables, options, *expr, depth);
        case ast::ExprKind::Binary: {
            if (expr->kids.count != 2) return {};
            const ValueType left = infer_expr(
                program, tables, options,
                program.arena.expr_children[expr->kids.begin], depth + 1);
            const ValueType right = infer_expr(
                program, tables, options,
                program.arena.expr_children[expr->kids.begin + 1],
                depth + 1);
            if (left.array || right.array) {
                if (op_of(program, *expr) == kOpAdd &&
                    literal_array_add_yields_byteset(left, right)) {
                    return {kTypeBinary, false, false, false};
                }
                return {};
            }
            return infer_binary(left.code, right.code, op_of(program, *expr));
        }
        case ast::ExprKind::Unary:
            return infer_unary(program, tables, options, *expr,
                               op_of(program, *expr), depth);
        case ast::ExprKind::Array: {
            const auto hint = static_cast<ast::ArrayHint>(expr->u8b);
            if (hint == ast::ArrayHint::ByteSet) {
                return {kTypeBinary, false, false, false};
            }
            if (expr->kids.count == 0) {
                // B100-R8 Q2：`{}` 不是空字节集，ECL 静态定型为
                // “整数型 数组”（同时保留字面量值语义：可赋给字节集、
                // 可与字节集/数值字面量数组 ＝/≠）。
                return {kTypeInt, true, true, false, 1, true};
            }
            // ECL 把 `{...}` 当字面量数组；元素混合时 ECL 报 10039，
            // 本模块保守放行（未知类型不误伤）。
            std::uint32_t element_code = kReturnCheckUnknownType;
            bool all_numeric = true;
            for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
                const ast::ExprId element_id =
                    program.arena.expr_children[expr->kids.begin + i];
                const ast::Expr* element_expr =
                    ast::expr_at(program, element_id);
                // 非常量成员（变量/表达式/嵌套数组）ECL 报 10040；
                // 不推断为数组类型，避免先报出错误的 10044（C2）。
                // `#常量`（RefExpr/Constant）与 Literal/Const 一样是常量
                // 元素（ECL 实测 `加入成员(a, {#K})` → 1:7）。
                if (!is_constant_array_element(program, element_expr)) {
                    return {};
                }
                const ValueType element =
                    infer_expr(program, tables, options, element_id, depth + 1);
                if (element.array || element.void_call ||
                    is_unknown(element.code) || element.code == 0) {
                    return {};
                }
                if (!is_numeric_type_code(element.code) &&
                    element.code != kTypeByte) {
                    all_numeric = false;
                }
                if (element_code == kReturnCheckUnknownType) {
                    element_code = element.code;
                } else if (element_code != element.code) {
                    if (is_numeric_type_code(element_code) &&
                        is_numeric_type_code(element.code)) {
                        element_code = kTypeDouble;
                    } else {
                        return {};
                    }
                }
            }
            if (element_code == kReturnCheckUnknownType) return {};
            // B101：数值元素按**值**分档（见 classify_numeric_literal_array）：
            // `{1}`→字节型、`{256}`/`{300}`/`{1,300}`/`{256.0}`→整数型、
            // `{1.5}`/`{2147483648}`→双精度小数型。非数值元素（文本/逻辑/
            // 日期）保留上面的逐元素合并结果。
            if (all_numeric) {
                if (const auto by_value = classify_numeric_literal_array(
                        program, tables, *expr)) {
                    element_code = *by_value;
                }
            }
            return {element_code, true, true, false};
        }
        case ast::ExprKind::RawExpr:
            return {};
    }
    return {};
}

// ---------- 可达性 ----------

// 可达方法里静态 `载入 (窗口X)` 的窗口引用（第一实参）。动态窗口名/变量
// 形式的载入不产生条目（保守：不加入事件根）。
struct LoadWindowRef {
    std::uint32_t tag = 0;
    ast::StringId name = 0;
};

class MethodRefCollector : public ast::RecursiveVisitor {
public:
    // krnln 核心库 `载入` 命令 TAG（src/cli/exe_commands.cpp 同值）。
    static constexpr std::uint32_t kLoadWindowCoreTag = 200;

    explicit MethodRefCollector(const ast::Program& program)
        : ast::RecursiveVisitor(program) {}

    void collect(ast::StmtId body, std::vector<std::uint32_t>& tags,
                 std::vector<LoadWindowRef>& load_windows) {
        tags_.clear();
        load_windows_.clear();
        reset();
        visit_stmt(body);
        tags.swap(tags_);
        load_windows.swap(load_windows_);
    }

protected:
    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        if (stmt.kind != ast::StmtKind::CallStmt) return;
        note(ast::ref_at(program(), stmt.ref), stmt.kids);
    }

    void enter_expr(ast::ExprId, const ast::Expr& expr) override {
        if (expr.kind != ast::ExprKind::CallExpr) return;
        note(ast::ref_at(program(), expr.ref), expr.kids);
    }

private:
    // ref 是调用目标；args 是该调用的实参区间（CallStmt.kids 与
    // CallExpr.kids 都指向 arena.expr_children）。
    void note(const ast::Ref* ref, const ast::Range& args) {
        if (ref == nullptr) return;
        if (ref->kind == ast::RefKind::Core &&
            ref->tag == kLoadWindowCoreTag) {
            note_load_window(args);
            return;
        }
        if (ref->bound == 0) return;
        if (ref->kind != ast::RefKind::Method) return;
        tags_.push_back(ref->tag);
    }

    // `载入 (窗口, 父窗口, 是否模态)`：只认第一实参为引用的静态形态。
    // 不按 RefKind 过滤：`.e` 的窗口对象引用（0x52xxxxxx TAG）在解析期可
    // 能仍是 Variable，由调用方的窗口表按 TAG/名字裁决（未知引用返回空）。
    void note_load_window(const ast::Range& args) {
        if (args.count == 0 ||
            args.begin >= program().arena.expr_children.size()) {
            return;
        }
        const ast::Expr* arg =
            ast::expr_at(program(), program().arena.expr_children[args.begin]);
        if (arg == nullptr || arg->kind != ast::ExprKind::RefExpr) return;
        const ast::Ref* window = ast::ref_at(program(), arg->ref);
        if (window == nullptr) return;
        if (window->tag == 0 && window->name == 0) return;
        load_windows_.push_back({window->tag, window->name});
    }

    std::vector<std::uint32_t> tags_;
    std::vector<LoadWindowRef> load_windows_;
};

// ECL 10039：字面量数组 `{...}` 的元素来自“常数集”，成员类型必须一致；
// 六种数值型之间可以混合（`{1, 2.5}`），逻辑/日期/文本/字节集/子程序指针
// 各自只与同类型混合。空白元素（省略项）是通配，不参与判定。
// 规则来源（W11 探针，2026-11-09，ECL 1.2.5.7）：
//   {1,"a"} / {真,1} / {"a",[日期]} / {#文本常量,1} -> 10039；
//   {1,2.5} / { , 1} / { , "a"} -> 不报 10039（后者在字节集目标下 10044）；
//   {1,2} / {"a","b"} / {真,假} -> 不报 10039。
// 只有直接字面量/常量元素参与判定：变量或表达式元素会让 ECL 报 10040
// （常数集中存在未定义/无法求值的成员），不属于本规则。
bool is_constant_literal(ast::LitKind kind) noexcept {
    switch (kind) {
        case ast::LitKind::Int:
        case ast::LitKind::Double:
        case ast::LitKind::Bool:
        case ast::LitKind::Date:
        case ast::LitKind::Text:
        case ast::LitKind::Const:
        // B138：支持库常量（`.e`/`.ec` 的 `#引号`/`#换行符` 等为
        // Literal(LitKind::LibConst)，txt 绑定后同样归一化为该形态）也是
        // 编译期常数。ECL 1.2.5.7 接受
        // `{ "\\", "/", #引号, #换行符 }` 作为文本型数组常数；此前漏认导致
        // 导入模块方法（接单系统 0x0478E789@155）误报 10040。
        case ast::LitKind::LibConst:
            return true;
        default:
            return false;
    }
}

bool is_constant_array_element(const ast::Program& program,
                               const ast::Expr* expr) {
    if (expr == nullptr) return false;
    if (expr->kind == ast::ExprKind::Literal) {
        return is_constant_literal(
            static_cast<ast::LitKind>(expr->lit_kind));
    }
    if (expr->kind == ast::ExprKind::RefExpr) {
        const ast::Ref* ref = ast::ref_at(program, expr->ref);
        // B138：txt 路径的 `#常量`/`#换行符` 在归一化前是 RefExpr；
        // LibConst（支持库常量）同样是常数，与 Constant 一视同仁。
        return ref != nullptr &&
               (ref->kind == ast::RefKind::Constant ||
                ref->kind == ast::RefKind::LibConst);
    }
    return false;
}

// 批 48（P4）：字面量数组成员检查（10039/10040）与赋值/返回类型检查
// （10044/10066/10080/ECL_10051 等）合并为一次方法体遍历。原实现先单独
// 遍历全部方法（LiteralArrayMemberChecker），再遍历可达方法
// （MethodTypeChecker），两遍都是 O(节点数) 的 RecursiveVisitor。
// 合并后：
//   - 每个方法体只递归一次，查重表也只保留一份；
//   - 10039 不受可达性门控、10040 受门控，语义与原来逐条一致；
//   - 10039/10040 诊断先缓存，遍历结束后整体插到本阶段诊断起点，保持
//     原实现“数组诊断全部在类型诊断之前”的顺序；
//   - 类型检查仍只对“可达且非 19B 声明桩”的方法生效。
class MethodBodyChecker : public ast::RecursiveVisitor {
public:
    MethodBodyChecker(const ast::Program& program, const TypeIndex& index,
                      const Tables& tables,
                      const ReturnCheckOptions& type_options,
                      const ReturnCheckOptions& array_options,
                      BindResult& result,
                      const std::vector<std::uint8_t>* reachable,
                      std::vector<BindDiagnostic>& array_diags,
                      std::size_t& array_errors)
        : ast::RecursiveVisitor(program), program_(program), index_(index),
          tables_(tables), options_(type_options),
          array_options_(array_options), result_(result),
          reachable_(reachable), array_diags_(array_diags),
          array_errors_(array_errors) {
        // B100 Q2：常量 TAG → 声明一次建表（禁止每条 `＋` RHS 线性扫
        // program.consts）。TAG 重复时保留首个，与 Symbols::const_by_tag 一致。
        const_decl_by_tag_.reserve(program.consts.size() * 2 + 1);
        for (const ast::ConstDecl& decl : program.consts) {
            if (decl.tag != 0) const_decl_by_tag_.emplace(decl.tag, &decl);
        }
    }

    // type_enabled 由调用方按与旧循环完全相同的可达性/声明桩口径给出。
    void check_method(std::uint32_t method_index, bool type_enabled) {
        method_index_ = method_index;
        type_enabled_ = type_enabled;
        reset();
        suppress_stack_.clear();
        clear_assign_context();
        method_reachable_ =
            reachable_ == nullptr ||
            (method_index < reachable_->size() &&
             (*reachable_)[method_index] != 0);
        if (method_index >= program_.methods.size()) return;
        visit_stmt(program_.methods[method_index].body);
    }

protected:
    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        if (!type_enabled_) return;
        switch (stmt.kind) {
            case ast::StmtKind::Assign:
                // `＋` 的布尔自增形态（`b ＝ b ＋ 1`）需要知道赋值目标；
                // 子表达式遍历发生在本语句内，leave_stmt 复位。
                begin_assign_context(stmt);
                check_assign(stmt);
                break;
            case ast::StmtKind::AssignChain:
                // B111：字面量数组源 → 各目标的 10044 提前到 bind。
                check_assign_chain(stmt);
                break;
            case ast::StmtKind::Return:
                check_return(stmt);
                break;
            case ast::StmtKind::If:
                // ECL 1.2.5.7：`.如果` 的条件必须是逻辑型（已知整数/文本
                // 等 → 10044）；空条件 → 10048 块名“如果”。
                check_condition_args(stmt.kids, stmt.loc, "如果");
                break;
            case ast::StmtKind::IfTrue:
                check_condition_args(stmt.kids, stmt.loc, "如果真");
                break;
            case ast::StmtKind::Judge: {
                // `.判断开始 (X)` 的条件：空 → 10048 块名“判断”；非逻辑
                // → 10044。随后逐分支检查 `.判断` 的后续分支条件（默认分支
                // 除外）：空 → 10048、非逻辑 → 10044。**整个判断块的分支诊断
                // 只报第一条**（ECL 实测多空分支仅 1 条），按分支源码顺序，
                // 命中后不再报后续分支条件；语句体与表达式遍历照常。
                const bool head_reported =
                    check_condition_args(stmt.kids, stmt.loc, "判断");
                bool branch_reported = head_reported;
                const auto& cases = program_.arena.cases;
                if (stmt.kids2.count != 0 &&
                    stmt.kids2.begin < cases.size()) {
                    const std::uint64_t end =
                        static_cast<std::uint64_t>(stmt.kids2.begin) +
                        stmt.kids2.count;
                    const std::size_t stop = static_cast<std::size_t>(
                        std::min<std::uint64_t>(end, cases.size()));
                    for (std::size_t i = stmt.kids2.begin; i < stop; ++i) {
                        if (branch_reported) break;
                        if (cases[i].is_default != 0) continue;  // 默认分支无条件
                        if (check_judge_branch_condition(cases[i].cond,
                                                         stmt.loc)) {
                            branch_reported = true;
                        }
                    }
                }
                break;
            }
            case ast::StmtKind::Loop:
                check_loop(stmt);
                break;
            default:
                break;
        }
    }

    void leave_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        if (stmt.kind == ast::StmtKind::Assign) clear_assign_context();
    }

    void enter_expr(ast::ExprId, const ast::Expr& expr) override {
        // 字面量数组成员检查（10039/10040）不受可达性门控（10040 在内部
        // 按 method_reachable_ 判定），因此先于 type_enabled_ 判定。
        if (expr.kind == ast::ExprKind::Array) {
            check_array(expr);
            return;
        }
        if (!type_enabled_) return;
        // 数组下标操作数必须是数值型（ECL 对逻辑/文本下标报 10044
        // 逻辑型/文本型→整数型）。数值族（含长整数/双精度）ECL 接受。
        if (expr.kind == ast::ExprKind::Index) {
            check_index_operand(expr);
        }
        if (expr.kind == ast::ExprKind::CallExpr) {
            const ast::Ref* ref = ast::ref_at(program_, expr.ref);
            if (ref != nullptr && ref->bound != 0 &&
                ref->kind == ast::RefKind::Core) {
                // B100 R3 Q4：常量索引越界（10085）与非常量分支不统一
                //（10084）在 check 阶段就报告，不再拖到 codegen。
                if (ref->tag == kCoreSelect || ref->tag == kCoreChoose) {
                    check_select_choose(expr);
                }
                // 链式运算符 `a ＋ b ＋ c` 在 txt/.e AST 里是 Core 调用（n
                // 实参），逐对折叠按同一 `＋` 规则检查。
                if (ref->tag == kOpAdd) check_add_chain(expr);
                // B119：位运算符（位取反/位与/位或/位异或）只在调用形态
                // 出现（operator_name 表不含 48–51），按整型操作数检查。
                if (ref->lib == 0 && ref->tag >= kOpBitNot &&
                    ref->tag <= kOpBitXor) {
                    check_bit_call_operands(expr);
                }
                // B120：算术（15–18/20/21）、比较（38–44）、逻辑（45–47）
                // 运算符的**调用形态**操作数检查（`.e` 的运算符调用会被
                // parse_e 折成 Binary/Unary，故这条主要覆盖文本路径与
                // 非折叠形态）。算术→双精度、逻辑→逻辑型，比较复用 Binary
                // 规则。
                if (ref->lib == 0) {
                    const std::uint16_t tag = ref->tag;
                    if ((tag >= kOpMul && tag <= kOpMod) ||
                        tag == kOpSub || tag == kOpNeg) {
                        check_operator_call_operands(
                            expr, OperatorOperandFamily::Arithmetic, tag);
                    } else if (tag >= kOpEq && tag <= kOpApprox) {
                        check_compare_operands(expr, tag);
                    } else if (tag == kOpAnd || tag == kOpOr ||
                               tag == kOpNot) {
                        check_operator_call_operands(
                            expr, OperatorOperandFamily::Logic, tag);
                    }
                }
            }
            return;
        }
        // B120：一元运算符 `负`(21) / `取反`(47)。文本路径里 `取反 x`
        // 直接被解析为 Unary，`.e` 路径 parse_e 也会把一元 Core 调用折成
        // Unary；操作数分别须可转双精度/逻辑型。
        if (expr.kind == ast::ExprKind::Unary) {
            const std::uint32_t uop = op_of(program_, expr);
            if (uop == kOpNeg) {
                check_operator_call_operands(
                    expr, OperatorOperandFamily::Arithmetic,
                    static_cast<std::uint16_t>(uop));
            } else if (uop == kOpNot) {
                check_operator_call_operands(
                    expr, OperatorOperandFamily::Logic,
                    static_cast<std::uint16_t>(uop));
            }
            return;
        }
        if (expr.kind != ast::ExprKind::Binary) return;
        const std::uint32_t binop = op_of(program_, expr);
        // B99 Q2：`×/÷/＼/％/－` 数值专用运算符的非数值操作数报 10044
        // （ECL 实测文案：不能将“<源类型>”数据转换到“双精度小数型”数据）。
        if (is_numeric_only_op(binop)) {
            check_numeric_operands(expr);
            return;
        }
        // B99 Q2b：`＋` 的操作数方向规则（文本连接合法，其余按 ECL 实测
        // 报 10044 或 10072；见 check_add_operands）。
        if (binop == kOpAdd) {
            check_add_operands(expr);
            return;
        }
        // B120：逻辑与/或（`且`/`或`，tag 45/46）。文本路径里它们可能是
        // CallExpr，但 `.e` 路径 parse_e 会把二元运算符展开折成 Binary，
        // 因此 Binary 分支也必须检查（否则 .e 直接编译会漏报）。
        if (binop == kOpAnd || binop == kOpOr) {
            check_operator_call_operands(
                expr, OperatorOperandFamily::Logic,
                static_cast<std::uint16_t>(binop));
            return;
        }
        // B100-R5 Q3/Q5：比较运算符（＝ ≠ ＜ ＞ ≤ ≥ ≈）操作数检查。
        // 规则见 check_compare_operands；Binary 与调用形态共用。
        const std::uint16_t op = static_cast<std::uint16_t>(binop);
        if (op >= kOpEq && op <= kOpApprox) {
            check_compare_operands(expr, op);
        }
    }

    void leave_expr(ast::ExprId, const ast::Expr& expr) override {
        if (expr.kind == ast::ExprKind::Array && !suppress_stack_.empty()) {
            suppress_stack_.pop_back();
        }
    }

private:
    // ---- 字面量数组成员（原 LiteralArrayMemberChecker） ----
    void check_array(const ast::Expr& expr) {
        const bool parent_suppressed =
            !suppress_stack_.empty() && suppress_stack_.back() != 0;
        bool suppress_children = parent_suppressed;
        bool reported = false;
        // ECL 实测（2026-11-10，tmp/w40_unreach_arr）：10040 受可达性门控，
        // 不可达方法内的 `{x}` 不报；10039 仍然不门控。
        if (!parent_suppressed && method_reachable_) {
            // ECL 10040：字面量数组的成员必须是常量。变量/表达式/嵌套
            // 数组/未知成员在 ECL 报 `未定义错误。`（C2 `{x}`、C4 `{{1}}`）。
            // 整个外层数组只报一次，内层数组不再重复报告。
            for (std::uint32_t i = 0; i < expr.kids.count; ++i) {
                if (expr.kids.begin + i >=
                    program_.arena.expr_children.size()) {
                    // 下标越界（损坏 AST）：不再做 10039 判定。
                    suppress_children = true;
                    reported = true;
                    break;
                }
                const ast::ExprId element_id =
                    program_.arena.expr_children[expr.kids.begin + i];
                if (element_id == 0) continue;  // 省略元素（空白）
                const ast::Expr* element =
                    ast::expr_at(program_, element_id);
                if (is_constant_array_element(program_, element)) {
                    continue;  // 常量/空白字面量 或 `#常量`
                }
                if (element != nullptr &&
                    element->kind == ast::ExprKind::Array) {
                    suppress_children = true;  // 嵌套数组整体只报一次
                }
                report_array_undefined(expr.loc);
                reported = true;
                break;
            }
        }
        suppress_stack_.push_back(suppress_children ? 1 : 0);
        if (parent_suppressed || reported) return;
        std::uint32_t unified = kReturnCheckUnknownType;
        for (std::uint32_t i = 0; i < expr.kids.count; ++i) {
            const ast::ExprId element_id =
                program_.arena.expr_children[expr.kids.begin + i];
            if (element_id == 0) continue;  // 省略元素不参与判定
            const ast::Expr* element = ast::expr_at(program_, element_id);
            if (!is_constant_array_element(program_, element)) {
                continue;
            }
            const ValueType type = index_.infer(array_options_, element_id);
            if (type.void_call || type.array || is_unknown(type.code) ||
                type.code == 0) {
                continue;  // 空白/未知元素不参与判定
            }
            if (unified == kReturnCheckUnknownType) {
                unified = type.code;
                continue;
            }
            if (unified == type.code) continue;
            if (is_numeric_type_code(unified) &&
                is_numeric_type_code(type.code)) {
                continue;  // 六种数值型可混合
            }
            report_array_mixed(expr.loc);
            return;
        }
    }

    void report_array_mixed(const ast::SourceLoc& loc) {
        report_array_diagnostic(loc, kArrayMemberMixedCode,
                                "常数集中存在不同数据类型的成员。");
    }

    void report_array_undefined(const ast::SourceLoc& loc) {
        report_array_diagnostic(loc, kArrayMemberUndefinedCode,
                                "错误(10040): 未定义错误。");
    }

    void report_array_diagnostic(const ast::SourceLoc& loc,
                                 std::string_view code, std::string message) {
        const ast::Method& method = program_.methods[method_index_];
        BindDiagnostic diagnostic;
        diagnostic.code = std::string(code);
        diagnostic.name = std::string(ast::string_at(program_, method.name));
        diagnostic.message = std::move(message);
        diagnostic.file =
            loc.file_id != 0
                ? std::string(ast::string_at(program_, loc.file_id))
                : array_options_.source_name;
        diagnostic.line = loc.line;
        diagnostic.column = loc.column;
        diagnostic.method_index = method_index_;
        diagnostic.method_tag = method.tag;
        diagnostic.code_offset = loc.byte_offset;
        diagnostic.severity = Severity::Error;
        ++array_errors_;
        array_diags_.push_back(std::move(diagnostic));
    }

    // ---- 赋值/返回类型检查（原 MethodTypeChecker） ----
    const ast::Method& method() const {
        return program_.methods[method_index_];
    }

    std::string method_name() const {
        return std::string(ast::string_at(program_, method().name));
    }

    void add_diagnostic(std::string_view code, std::string message,
                        const ast::SourceLoc& loc) {
        BindDiagnostic diagnostic;
        diagnostic.code = std::string(code);
        diagnostic.name = method_name();
        diagnostic.message = std::move(message);
        diagnostic.file =
            loc.file_id != 0 ? std::string(ast::string_at(program_, loc.file_id))
                             : options_.source_name;
        diagnostic.line = loc.line;
        diagnostic.column = loc.column;
        diagnostic.method_index = method_index_;
        diagnostic.method_tag = method().tag;
        diagnostic.code_offset = loc.byte_offset;
        diagnostic.severity = Severity::Error;
        ++result_.stats.errors;
        result_.diagnostics.push_back(std::move(diagnostic));
    }

    // B100 R3 Q4：`选择`/`多项选择` 编译期诊断（ECL 10085/10084）。
    // 静态推断本身由 analyze_select_choose 完成（与 infer_call 共用），
    // 这里只把结果翻译成诊断；选中分支与赋值/返回目标不符的 10044 仍走
    // 既有 check_assign/check_return 路径。
    void check_select_choose(const ast::Expr& expr) {
        const ast::Ref* ref = ast::ref_at(program_, expr.ref);
        if (ref == nullptr) return;
        const bool choose = ref->tag == kCoreChoose;
        const SelectChooseAnalysis analysis = analyze_select_choose(
            program_, tables_, options_, expr, choose, 0);
        if (analysis.out_of_range) {
            add_diagnostic(
                kChooseIndexRangeCode,
                "“多项选择”命令的索引值参数小于一或超出了所提供参数表范围。",
                expr.loc);
            return;
        }
        if (analysis.incompatible) {
            add_diagnostic(
                kSelectBranchTypeCode,
                "“选择”和“多项选择”命令的各备选参数数据类型必须相同或可以"
                "互相转换。",
                expr.loc);
        }
    }

    // B100 R3 Q1：库类型元数据探测。回调缺省/类型无法解析时一律 false，
    // 保持“未知类型保守放行”。枚举位 = libmeta state & 0x00400000。
    bool is_enum_library_type(std::uint32_t code) const {
        if (!options_.library_type_probe) return false;
        const LibraryTypeProbeResult info = options_.library_type_probe(code);
        return info.is_library_type && info.is_enum;
    }
    bool is_non_enum_library_type(std::uint32_t code) const {
        if (!options_.library_type_probe) return false;
        const LibraryTypeProbeResult info = options_.library_type_probe(code);
        return info.is_library_type && !info.is_enum;
    }
    // B104-R2：枚举库类型（libmeta state & 0x00400000，如 krnln `变体类型`
    // 0x00010032）在赋值/比较/返回里与 `＋` 一样按整数型规约。ECL 1.2.5.7
    // 实测（tmp/r2 g3_*）：`e ＝ "x"` 报 文本型→整数型，`e ＝ 1` 合法，
    // 比较文案也显示“整数型”。非枚举库类型不在此规约。
    std::uint32_t normalized_check_code(std::uint32_t code) const {
        return is_enum_library_type(code) ? kTypeInt : code;
    }
    // B104-R2：非枚举库类型（字体/对象/数据源…）此前完全不参与赋值/返回
    // 检查（is_checkable_type_code 只放行内置/数值/变体型/0x41/0x49）。
    // ECL 已取证“库类型 ↔ 文本型”恒为 10044（tmp/r2 g6*/g6b*）；其余组合
    // （库↔库、库↔数值/逻辑/日期/字节集、库类型数组）未取证，保持旧保守
    // 放行，不新增拒绝。`handled=true` 表示该对已由本判据定案，调用方不再
    // 落到 value_type_assignable；返回 true 表示放行。
    bool library_pair_assignable(const ValueType& src,
                                 std::uint32_t dst_code, bool dst_array,
                                 bool* handled) const {
        // 组件型（LDT_WIN_UNIT）走 check_assign/check_return 的独立分支，
        // 不混入本判据（C22-1 的精确相等比较仍由 value_type_assignable 定案）。
        // T22h：变体型（0x00010031）在 libmeta 里也是“非枚举库类型”，但
        // 它已由 value_type_assignable 完整建模（只允许变体型↔变体型）。
        // 若不排除，变体型会被当作“未取证库类型”保守放行，导致
        // `整数/双精度/逻辑 = 变体型`、`变体型 = 双精度/日期/逻辑/字节集`
        // 在 check 漏报（ECL 1.2.5.7 均 10044，见 tmp/t22e-probes）。
        const bool src_library =
            src.code != kTypeVariant &&
            is_non_enum_library_type(src.code) &&
            !is_component_type_code(options_, src.code);
        const bool dst_library =
            dst_code != kTypeVariant &&
            is_non_enum_library_type(dst_code) &&
            !is_component_type_code(options_, dst_code);
        *handled = src_library || dst_library;
        if (!*handled) return false;
        // B116：库类型**数组**已取证（tmp/b116 larr_*、chain_larr_*）：
        //   - 同类库数组 ↔ 同类库数组 接受（`字体数组＝字体数组`）；
        //   - 其余凡一侧为库数组者恒 10044：库数组↔内置数组、库数组↔
        //     其它库数组、库数组↔标量、库标量↔库数组（ECL 1.2.5.7 实测
        //     `字体数组＝整数数组` / `整数＝字体数组` / `字体数组＝整数` /
        //     `字体数组＝字体` 等）。此前数组形态一律保守放行。
        if (src.array || dst_array) {
            return src.array && dst_array && src.code == dst_code;
        }
        // B114/B115：非枚举、非组件型库类型（对象/字体/链表/栈/表…）与
        // 内置标量（数值/逻辑/日期/文本/字节集/子程序指针）双向均为 ECL
        // 10044（B114 tmp/b114 pair_* 对象；B115 tmp/b115 font_/ds_/eds_
        // 逐类型矩阵实测，同类↔同类仍接受）。此前保守放行，导致普通赋值
        // 把整数写进库对象槽后在运行期崩溃，以及 `连续赋值(造整数(),
        // oa[1], oa[2])` 在 codegen 报“暂只支持…”而非 ECL 10044。
        // 通用型是通配：`通用型 ＝ 库变量` 已由 10051 拦截；`通用型方法
        // 返回(库变量)` ECL **接受**（tmp/b114 ret_generic_retobjvar、
        // tmp/b115 seq_generic_from_font/list），因此库→通用型不在此拒绝。
        // 反向 `库类型 ＝ 通用型` ECL 10044（font/ds/eds_generic_to 实测）。
        // 不同库类型之间（如 数据源 ↔ 字体/链表）同样 10044
        // （tmp/b115 ds_font_*/ds_list_* 实测）。
        if (src_library && dst_library && src.code != dst_code) return false;
        if (src_library) {
            if (is_builtin_type_code(dst_code) && dst_code != kTypeGeneric) {
                return false;
            }
        } else if (dst_library) {
            if (is_builtin_type_code(src.code)) return false;
        }
        if (src.code == kTypeText || dst_code == kTypeText) return false;
        // B107：变体型标量 ↔ 非枚举库类型标量（对象/字体/数据源…）也是
        // ECL 10044（tmp/b107-variant obj/font/datasource，双向实测）：
        // “变体型”→“对象”/“对象”→“变体型”等。数组形态未取证，仍保守放行。
        if (src.code == kTypeVariant || dst_code == kTypeVariant) return false;
        return true;
    }
    // B115：一侧为组件型（LDT_WIN_UNIT，如 编辑框/数据源）时的标量/库类型
    // 判据。ECL 1.2.5.7 实测（tmp/b115 cm_*、ds2_*、enum_*、rfont_* 等）：
    //   - 组件 ↔ 内置标量（枚举按整数型规约；含文本/数值/逻辑/日期/字节集/
    //     子程序指针）恒 10044；
    //   - 组件 ↔ 其它非枚举库类型（字体/链表…）恒 10044；
    //   - 组件 ↔ 变体型 10044（B107 赋值 + B115 返回补证）；
    //   - 组件 ← 通用型接受（`数据源＝通用型`、成员/元素同理）；`通用型＝
    //     组件` 属赋值目标 10051，已在调用方先行拦截；
    //   - 数组形态未取证，保持旧保守放行。
    // 返回 true 表示已报告。dst_component 指明组件型在哪一侧（仅一侧时）。
    bool report_component_scalar_mismatch(const ast::SourceLoc& loc,
                                          const ValueType& src,
                                          const ValueType& dst,
                                          bool dst_component) {
        // B116：组件型**数组**已取证（tmp/b116 carr_*、comp_*）：
        //   - 组件数组 ↔ 内置标量/数组、组件数组 ↔ 库类型（任意数组性）、
        //     组件标量 ↔ 库数组 恒 10044；
        //   - 同一组件类型数组互相赋值由 value_type_assignable 精确相等
        //     放行（`编辑框数组＝编辑框数组` ECL 接受），不会走本函数。
        // 组件 ← 通用型：仅当组件侧是**标量**时接受（ECL 实测
        // `编辑框＝通用型数组`/`数据源＝通用型` 接受；但 `编辑框数组`
        // ←通用型（标量/数组）均 10044）。
        const std::uint32_t other = dst_component ? src.code : dst.code;
        const bool component_is_array = dst_component ? dst.array : src.array;
        if (other == kTypeGeneric && !component_is_array) return false;
        const std::uint32_t other_norm = normalized_check_code(other);
        if (other != kTypeVariant && !is_builtin_type_code(other_norm) &&
            !is_non_enum_library_type(other_norm)) {
            return false;  // 其它未建模类型：保守放行
        }
        // 枚举规约类型在文案里显示为“整数型”（ECL 实测 enum_edit_*）。
        ValueType src_disp = src;
        ValueType dst_disp = dst;
        src_disp.code = normalized_check_code(src.code);
        dst_disp.code = normalized_check_code(dst.code);
        report_type_mismatch(loc, index_.display_name(src_disp, options_),
                             index_.display_name(dst_disp, options_));
        return true;
    }
    // B104-R2：标量字面量（整数/双精度/文本/逻辑/日期）判据，用于比较诊断的
    // “字面量归一化到右”方向规则。字面量数组（ExprKind::Array）与 `#常量`
    // （LitKind::Const）不在 ECL 已证范围内，不参与归一化。
    bool is_scalar_literal_expr(ast::ExprId id) const {
        const ast::Expr* expr = id != 0 ? ast::expr_at(program_, id) : nullptr;
        if (expr == nullptr || expr->kind != ast::ExprKind::Literal) {
            return false;
        }
        switch (static_cast<ast::LitKind>(expr->lit_kind)) {
            case ast::LitKind::Int:
            case ast::LitKind::Double:
            case ast::LitKind::Text:
            case ast::LitKind::Bool:
            case ast::LitKind::Date:
                return true;
            default:
                return false;
        }
    }
    // Q1：`－ × ÷ ＼ ％` 的非数值操作数 = 内置文本/逻辑/日期/字节集 +
    // 语句型 + 支持库非枚举类型。通用型/枚举库类型/未知类型放行。
    bool is_non_numeric_operand(std::uint32_t code) const {
        // B100-R4 Q3：用户自定义结构（0x41xxxxxx）与**已声明的**类实例
        // （0x49xxxxxx）整体是非数值操作数，`－ × ÷ ＼ ％` 报 10044，
        // 源类型名取声明名（结构“点”/类“类_T”）。
        //
        // 证据更正：b100r4 原 q3 探针的类用例未提供类声明文件，ECL 对
        // 未解析类型名放行；补上 `.程序集 类_T, , 类` 后 ECL 1.2.5.7 对
        // 六运算符全部报错（＋ 10072，其余 10044 “不能将‘类_T’数据转换
        // 到‘双精度小数型’数据。”），tmp/b100r4/runs/realclass_*。
        // 未声明/未解析类型仍按未知保守放行；结构/类数值成员照常参与。
        const std::uint32_t space = code & 0xFF000000u;
        const bool user_aggregate = space == 0x41000000u ||
                                    space == 0x49000000u;
        return code == kTypeText || code == kTypeBool || code == kTypeDate ||
               code == kTypeBinary || code == kTypeStatement ||
               user_aggregate || is_non_enum_library_type(code);
    }
    // Q2：`＋` 的库对象拒绝判据 = “支持库类型且非枚举”（libmeta
    // state & 0x00400000 == 0）。不再按 0x0001xxxx 代码段硬编码：该判据
    // 既误拒变体类型（0x00010032 枚举，ECL 成功），又漏掉 0x0002xxxx+
    // 库对象（链表/栈/表/农历日期框，ECL 10072/10044）。元数据缺失/未知
    // 类型 → false（保守放行）。
    bool is_add_rejected_object_type(std::uint32_t code) const {
        if (code == kTypeStatement) return true;
        return is_non_enum_library_type(code);
    }
    // B100-R5 Q3：比较运算符的“复合类型”集合（同种 → 10080）。结构与
    // 类（0x41/0x49）、变体型、支持库非枚举类型（字体/对象…）。
    // 枚举库类型按整数型参与，不算复合（未取证，保守放行）。
    // 语句型（0x80000008）不算复合：B90 实测 `a ＝ b`/`a ＞ b` 对两个
    // 语句型形参是合法的 8B 比较（test_e2e_statement 的 ECL 黄金输出），
    // §3.4 把它归入复合集只是 [推断]，已被 B90 证伪。
    bool is_composite_operand(std::uint32_t code) const {
        if (code == kTypeVariant || is_aggregate_type_code(code)) return true;
        // 组件型是 LDT_WIN_UNIT（非枚举库类型）的子集；先判库类型再判组件，
        // 让结构/变体型/内置标量的比较不额外触发组件探测（热路径）。
        if (!is_non_enum_library_type(code)) return false;
        // B123：组件句柄（窗口组件/菜单/数据源等 LDT_WIN_UNIT）不属于复合
        // 类型。ECL 接受两个组件句柄比较（`参_Grid ＝ 控件`，舟山/上海完整
        // 工程 rc=1 实测）；旧实现把它们并入非枚举库类型误报 10080。
        return !is_component_type_code(options_, code);
    }

    // B99 Q2 / B100 R3 Q1：数值专用二元运算符的操作数检查。非数值操作数
    // （见 is_non_numeric_operand）报 10044，源类型用 libmeta 原名（变体型/
    // 字体/对象/条件语句型/链表…），目标恒为“双精度小数型”。数组/未知/
    // 空白/通用型/枚举库类型放行。同一结点只报一次。
    // B100-R5 Q4b：两侧都不是数值时 ECL 优先点名**右操作数**
    // （tmp/b100r5 §4.3，q4b_*：`s － t` 报文本型而不是点、`t － s` 报点
    // 而不是文本型）；只有一侧非法时仍报该侧。
    void check_numeric_operands(const ast::Expr& expr) {
        if (expr.kids.count != 2) return;
        if (expr.kids.begin + 2 > program_.arena.expr_children.size()) return;
        const ast::ExprId left_id =
            program_.arena.expr_children[expr.kids.begin];
        const ast::ExprId right_id =
            program_.arena.expr_children[expr.kids.begin + 1];
        const ValueType left = index_.infer(options_, left_id);
        const ValueType right = index_.infer(options_, right_id);
        // T22h：源操作数优先级（ECL 1.2.5.7 实测，tmp/t22e-probes n*）：
        //   右非数组非数值标量 > 右字面量数组 > 左非数组非数值标量 >
        //   左字面量数组。字面量数组永远不能隐式转双精度，ECL 点名该数组：
        //   `v － {1,2}` / `i － {1,2}` → “字节型 数组→双精度”，
        //   `{1,2} － v` → “变体型→双精度”（右标量优先于左数组）。
        ValueType source_type;
        bool found = false;
        if (!right.array && is_non_numeric_operand(right.code)) {
            source_type = ValueType{right.code, false, false, false};
            found = true;
        } else if (right.array && right.array_literal) {
            source_type = right;
            found = true;
        } else if (!left.array && is_non_numeric_operand(left.code)) {
            source_type = ValueType{left.code, false, false, false};
            found = true;
        } else if (left.array && left.array_literal) {
            source_type = left;
            found = true;
        }
        if (!found) return;
        report_type_mismatch(expr.loc,
                             index_.display_name(source_type, options_),
                             "双精度小数型");
        // ECL 把该错误当编译期硬错误：`check` 与 `exe` 同码 rc=3
        // （普通 10044 赋值/返回诊断仍沿用 check rc=1）。
        if (!result_.diagnostics.empty()) {
            result_.diagnostics.back().hard_error = true;
        }
    }

    // B119：核心位运算符（位取反 48 / 位与 49 / 位或 50 / 位异或 51）的
    // **调用形态**（`位取反(x)` / `位与(a, b)` / …）操作数检查。ECL
    // 1.2.5.7 实测（tmp/b119，txt → t2e → ECL make）：
    //   - 接受：字节/短整数/整数/长整数/小数/双精度（数值族）、通用型
    //     （标量或数组）、枚举库类型；未解析类型名（code 未知）保守放行；
    //   - 10044 源→“整数型”：逻辑/日期/文本/字节集/子程序指针/语句型/
    //     变体型、结构（0x41）、**已声明的类实例**（0x49，显示类名）、
    //     非枚举库类型（字体…）、具体类型数组（整数/文本/字节/双精度数组，
    //     含字面量数组 `{1,2}` 显示“字节型 数组”）；
    //   - B120 更正：B119 曾用未加 `.class` 后缀的 `类.e.txt`（ecxx/ECL 都按
    //     **未解析类型**宽松放行）得出“类实例接受”，已证伪。真实类
    //     （`.class.e.txt`）ECL 对位运算/算术均报 10044（tmp/b120 rc_band_call /
    //     rc_mul_call）。未解析类型仍走上方 unknown 放行，故原 B119 用例不变。
    //   - 多个非法操作数时 ECL 只报**一条**且点名**最右**的非法操作数
    //     （tmp/b119 m_text_bool/m_bool_text/m_1_text_bool）。
    // 之前 resolve_target 跳过核心 tag 38–51，而 Binary 形态检查不覆盖
    // 48–51（这四者仅在调用形态出现），故 ecxx 漏报。
    bool bit_operand_rejected(const ValueType& type) const {
        if (type.void_call) return false;  // 无返回值调用另报 10066
        if (is_unknown(type.code) || type.code == 0) return false;
        if (type.code == kTypeGeneric) return false;  // 通用型通配（含数组）
        if (type.array) return true;  // 具体类型数组（通用型已在上方放行）
        if (is_numeric_type_code(type.code)) return false;  // 六种数值型
        if (is_enum_library_type(type.code)) return false;   // 枚举按整数参与
        return true;
    }

    void check_bit_call_operands(const ast::Expr& expr) {
        if (expr.kids.count == 0) return;
        if (expr.kids.begin + expr.kids.count >
            program_.arena.expr_children.size()) {
            return;
        }
        ast::ExprId report_id = 0;
        ValueType report_type;
        for (std::uint32_t i = 0; i < expr.kids.count; ++i) {
            const ast::ExprId arg_id =
                program_.arena.expr_children[expr.kids.begin + i];
            const ValueType type = index_.infer(options_, arg_id);
            if (!bit_operand_rejected(type)) continue;
            report_id = arg_id;
            report_type = type;
        }
        if (report_id == 0) return;
        report_type_mismatch(loc_of(report_id, expr.loc),
                             index_.display_name(report_type, options_),
                             "整数型");
        // 与数值专用运算符/语句型实参一致：ECL 把该错误当编译期硬错误，
        // `check` 与 `exe` 同码 rc=3。
        if (!result_.diagnostics.empty()) {
            result_.diagnostics.back().hard_error = true;
        }
    }

    // B120：算术（相乘/相除/整除/求余数/相减/负）与逻辑（并且/或者/取反）
    // 核心运算符的**调用形态**操作数检查。算术操作数须可转“双精度小数型”，
    // 逻辑操作数须可转“逻辑型”；多个非法操作数 ECL 只报**最右**一条。
    // 算术接受集与 B119 位运算一致（数值族 / 通用型含数组 / 枚举库类型；
    // 已声明类实例与结构/字体/变体型等一样 10044）。ECL 1.2.5.7 实测见
    // tmp/b120 矩阵。
    enum class OperatorOperandFamily { Arithmetic, Logic };

    bool arithmetic_call_operand_rejected(const ValueType& type) const {
        return bit_operand_rejected(type);
    }

    bool logic_call_operand_rejected(const ValueType& type) const {
        if (type.void_call) return false;  // 无返回值调用另报 10066
        if (is_unknown(type.code) || type.code == 0) return false;
        if (type.code == kTypeGeneric) return false;  // 通用型通配（含数组）
        if (type.array) return true;
        if (type.code == kTypeBool) return false;
        return true;
    }

    // 逻辑运算符的常量折叠：ECL 1.2.5.7 实测（tmp/b120 b_and_*/b_or_*）
    //   `并且(X, 假)` / `并且(假, X)` → 常量假，**不检查** X；
    //   `或者(X, 真)` / `或者(真, X)` → 常量真，**不检查** X；
    // 反向（`并且(_,真)`、`或者(_,假)`）仍检查操作数。只认布尔字面量。
    bool logical_operand_short_circuits(const ast::Expr& expr,
                                        std::uint16_t op) const {
        if (op != kOpAnd && op != kOpOr) return false;
        if (expr.kids.begin + expr.kids.count >
            program_.arena.expr_children.size()) {
            return false;
        }
        for (std::uint32_t i = 0; i < expr.kids.count; ++i) {
            const ast::ExprId id =
                program_.arena.expr_children[expr.kids.begin + i];
            const ast::Expr* kid =
                id != 0 ? ast::expr_at(program_, id) : nullptr;
            if (kid == nullptr || kid->kind != ast::ExprKind::Literal ||
                kid->lit_kind != static_cast<std::uint8_t>(ast::LitKind::Bool)) {
                continue;
            }
            const bool truthy = kid->value != 0;
            if (op == kOpOr && truthy) return true;
            if (op == kOpAnd && !truthy) return true;
        }
        return false;
    }

    void check_operator_call_operands(const ast::Expr& expr,
                                      OperatorOperandFamily family,
                                      std::uint16_t op) {
        if (family == OperatorOperandFamily::Logic &&
            logical_operand_short_circuits(expr, op)) {
            return;
        }
        if (expr.kids.count == 0) return;
        if (expr.kids.begin + expr.kids.count >
            program_.arena.expr_children.size()) {
            return;
        }
        ast::ExprId report_id = 0;
        ValueType report_type;
        for (std::uint32_t i = 0; i < expr.kids.count; ++i) {
            const ast::ExprId arg_id =
                program_.arena.expr_children[expr.kids.begin + i];
            const ValueType type = index_.infer(options_, arg_id);
            const bool rejected =
                family == OperatorOperandFamily::Arithmetic
                    ? arithmetic_call_operand_rejected(type)
                    : logic_call_operand_rejected(type);
            if (!rejected) continue;
            report_id = arg_id;
            report_type = type;
            // ECL 多非法操作数优先级（tmp/b120 m_*）：
            //   算术 → 点名**最右**一个；逻辑 → 点名**最左**一个。
            if (family == OperatorOperandFamily::Logic) break;
        }
        if (report_id == 0) return;
        const char* target = family == OperatorOperandFamily::Arithmetic
                                 ? "双精度小数型"
                                 : "逻辑型";
        // 枚举库类型按整数型参与，文案显示“整数型”（ECL 实测
        // c_and45_enum_* / c_not47_enum：整数型→逻辑型）。
        const std::string display =
            is_enum_library_type(report_type.code)
                ? "整数型"
                : index_.display_name(report_type, options_);
        report_type_mismatch(loc_of(report_id, expr.loc), display, target);
        // 与数值专用运算符/位运算调用形态一致：ECL 把该错误当编译期硬错误，
        // `check` 与 `exe` 同码 rc=3。
        if (!result_.diagnostics.empty()) {
            result_.diagnostics.back().hard_error = true;
        }
    }

    // B100-R5 Q3/Q5：比较运算符（＝ ≠ ＜ ＞ ≤ ≥ ≈）操作数检查。ECL
    // 1.2.5.7 实测（tmp/b100r5 §3.2，q3*/q3b..q3g）：
    //   1. 任一整个数组 → 10044 `“<右数组优先> 数组” → “通用型”`；
    //   2. `≈` 只接受文本，**右操作数优先**报错（源→“文本型”）；
    //   3. 同一复合类型（结构/类/非枚举库类型/变体型）→ 10080；
    //   4. 不同复合类型或复合 vs 其它 → 10044，方向恒为**左→右**；
    //   5. 其余不同普通类型 → 10044 左→右；两侧同类或数值互转放行。
    // 未知/空白/通用型/无返回值调用保守放行（未取证）。
    // B120：Binary 形态与调用形态（`等于(a,b)` 等 Core 调用）共用本检查。
    void check_compare_operands(const ast::Expr& expr, std::uint16_t op) {
        if (expr.kids.count != 2 ||
            expr.kids.begin + 2 > program_.arena.expr_children.size()) {
            return;
        }
        const ast::ExprId left_id =
            program_.arena.expr_children[expr.kids.begin];
        const ast::ExprId right_id =
            program_.arena.expr_children[expr.kids.begin + 1];
        ValueType left = index_.infer(options_, left_id);
        ValueType right = index_.infer(options_, right_id);
        if (left.void_call || right.void_call) return;
        if (is_unknown(left.code) || is_unknown(right.code) ||
            left.code == 0 || right.code == 0) {
            return;
        }
        // 通用型**标量**通配；通用型**数组**不是标量通配，须落到数组分支
        // 报 10044（ECL 调用形态实测 `等于(通用型数组, 通用型数组)` →
        // “通用型 数组”→通用型）。
        if ((left.code == kTypeGeneric && !left.array) ||
            (right.code == kTypeGeneric && !right.array)) {
            return;
        }
        const auto display = [&](const ValueType& type) {
            return index_.display_name(type, options_);
        };
        // B104-R2：枚举库类型在比较中按整数型参与（ECL 1.2.5.7 实测
        // tmp/r2 g3_enum_cmp_text/g3_text_cmp_enum：文案显示“整数型”；
        // g3_enum_eq_int/g3_int_eq_enum 合法）。数组形态未取证，保持原样。
        if (!left.array && is_enum_library_type(left.code)) {
            left.code = kTypeInt;
        }
        if (!right.array && is_enum_library_type(right.code)) {
            right.code = kTypeInt;
        }
        // B104-R2：ECL 比较诊断在**恰好一侧是标量字面量**时，恒报
        // “非字面量侧 → 字面量类型”，与源码左右顺序无关（tmp/r2 §2：
        // `"x" ＝ i` 报 整数型→文本型，`0 ＝ t` 报 文本型→整数型）。
        // 两侧都是变量（或都是字面量）时仍按左→右。
        const bool left_scalar_literal = is_scalar_literal_expr(left_id);
        const bool right_scalar_literal = is_scalar_literal_expr(right_id);
        // `#常量` 展开为 LitKind::Const/LibConst，ECL 同样视为字面量参与
        // 10075（`#c ＝ “x”` 实测 10075）；用于判断两侧是否均为字面量。
        const auto literal_like = [&](ast::ExprId id, bool scalar) {
            if (scalar) return true;
            const ast::Expr* e = id != 0 ? ast::expr_at(program_, id)
                                         : nullptr;
            if (e == nullptr) return false;
            if (e->kind == ast::ExprKind::Literal) {
                const auto kind = static_cast<ast::LitKind>(e->lit_kind);
                return kind == ast::LitKind::Const ||
                       kind == ast::LitKind::LibConst;
            }
            if (e->kind == ast::ExprKind::RefExpr) {
                const ast::Ref* ref = ast::ref_at(program_, e->ref);
                return ref != nullptr &&
                       (ref->kind == ast::RefKind::Constant ||
                        ref->kind == ast::RefKind::LibConst);
            }
            return false;
        };
        const auto report_compare_mismatch = [&](const ast::SourceLoc& loc) {
            // 2026-12-19 对拍实测：两侧都是标量字面量（含 #常量）且类型
            // 不匹配时 ECL 报 `错误(10075): 被比较数据的数据类型不匹配。`
            // （`1 ＝ “x”`、`真 ＝ 1`、`#c ＝ “x”`）；一侧字面量/两侧变量
            // 仍报 10044 左→右。
            if (literal_like(left_id, left_scalar_literal) &&
                literal_like(right_id, right_scalar_literal)) {
                add_diagnostic("ECL_10075",
                               "错误(10075): 被比较数据的数据类型不匹配。",
                               loc);
                return;
            }
            if (left_scalar_literal && !right_scalar_literal) {
                report_type_mismatch(loc, display(right), display(left));
            } else {
                report_type_mismatch(loc, display(left), display(right));
            }
        };
        // B101：`≈` 是文本转换运算符，**必须在数组分支之前**（ECL 1.2.5.7
        // 实测 b101-literal-array-probes §5）：先检查右操作数是否**标量**
        // 文本，右不是就报 `“<右显示名>”→“文本型”`；右是文本再检查左。
        // 文本/逻辑/日期数组也按此报 `“<X 数组>”→“文本型”`（旧实现先被
        // 数组比较分支截走，错成“通用型”），字节集恒报“字节集”→“文本型”
        // （不是 10077）。
        if (op == kOpApprox) {
            // B120：通用型（标量/数组）是通配，`近似等于(通用型, …)` ECL 接受
            // （tmp/b120 c_approx44_generic*/genericarr*）；其余非标量文本
            // （含具体类型数组）报 `“<X>”→“文本型”`。
            if (left.code == kTypeGeneric || right.code == kTypeGeneric) return;
            const auto scalar_text = [](const ValueType& type) {
                return type.code == kTypeText && !type.array;
            };
            if (!scalar_text(right)) {
                report_type_mismatch(expr.loc, display(right), "文本型");
                return;
            }
            if (!scalar_text(left)) {
                report_type_mismatch(expr.loc, display(left), "文本型");
            }
            return;
        }
        // B100-R7 Q1：**数值字面量数组**（`{ 1 }` / `{ 1, 2 }`）在比较中
        // 按字节集**值**参与（ECL 实测 tmp/b100r7 q1/q2/q5）：
        //   `{ 1 } ＝ { 2 }`、`字节集 ＝ { 1 }`、`{ 1 } ＜ 字节集` 均合法；
        //   与非字节集标量比较 → 10044 `<另一侧类型>→字节集`；
        //   与数值立即量比较 → 10044 左→右（`{1}＝2`、`2＝{1}`）。
        // 文本字面量数组（`{ “a” }`）仍是“文本型 数组”，走整数组分支。
        // B100-R8 Q2：与 `＋` 共用 classify_literal_array；`{}` 也按数值
        // 字面量数组（字节集值）参与比较。
        const LiteralArrayInfo left_info = classify_literal_array(left);
        const LiteralArrayInfo right_info = classify_literal_array(right);
        const bool left_byte_lit = left_info.numeric;
        const bool right_byte_lit = right_info.numeric;
        const bool left_is_array = left.array && !left_byte_lit;
        const bool right_is_array = right.array && !right_byte_lit;
        if (left_is_array || right_is_array) {
            // 整个数组参与比较：右数组优先（文本型数组＝整数型数组 →
            // 报右侧“整数型 数组”）；目标恒为“通用型”。
            report_type_mismatch(expr.loc,
                                 display(right_is_array ? right : left),
                                 "通用型");
            return;
        }
        const bool relational = op == kOpLt || op == kOpGt ||
                                op == kOpLe || op == kOpGe;
        // B100-R8 Q2 / T17b：两个数值字面量数组（“数组常数”）之间只能
        // `＝/≠`，关系比较报 10082。ECL 实测（tmp/b100r8 q2 `{}＜{}`；
        // tmp/b100t17 `{1}＜{2}`、`{1}＜{}`、`{1.5}＜{1}`）不区分是否有
        // 整数锚点。文本/逻辑字面量数组是真实数组，已在上方按 10044 返回。
        if (relational && left_info.literal && right_info.literal) {
            add_diagnostic(kReturnCompareArrayConstantCode,
                           "错误(10082): 数组常数之间只能使用“等于”或“不等于”"
                           "命令进行比较。",
                           expr.loc);
            return;
        }
        // T17b：字节集（含按字节集值参与的数值字面量数组）只能 `＝/≠`，
        // 关系比较报 10077。ECL 1.2.5.7 实测（tmp/b100t17）：`{1}＜b`、
        // `b＜{1}`、`{1}＞b`、`{}＜b`、`{1.5}＜b`、`b＜b` 均报
        // `错误(10077): 字节集只能使用“等于”或“不等于”命令进行比较。`；
        // `b＜文本/整数/双精度/逻辑/日期` 仍按普通类型转换报 10044。
        const auto byteset_like = [](const ValueType& type,
                                     const LiteralArrayInfo& info) {
            return info.numeric || (type.code == kTypeBinary && !type.array);
        };
        if (relational && byteset_like(left, left_info) &&
            byteset_like(right, right_info)) {
            add_diagnostic("ECL_10077",
                           "错误(10077): 字节集只能使用“等于”或“不等于”命令"
                           "进行比较。",
                           expr.loc);
            return;
        }
        // 数值字面量数组与另一侧“字节集值”比较合法；另一侧是非字节集
        // 标量时 ECL 恒报 `<另一侧类型>→字节集`（文本/日期/逻辑/整数
        // **变量**在两侧均如此，q5）；数值立即量则按左→右原文案报告。
        if (left_byte_lit != right_byte_lit) {
            const ValueType& other = left_byte_lit ? right : left;
            const ast::ExprId other_id = left_byte_lit ? right_id : left_id;
            if (numeric_immediate_value(other_id).has_value()) {
                report_type_mismatch(expr.loc, display(left), display(right));
            } else if (other.code != kTypeBinary) {
                report_type_mismatch(expr.loc, display(other), "字节集");
            }
            return;
        }
        // B120：逻辑型之间的关系比较（`＜ ＞ ≤ ≥`）→ 10078；`＝/≠` 合法。
        // ECL 1.2.5.7 实测（tmp/b120 c_lt40/gt41/le42/ge43_bool_ss）。逻辑型
        // 与其它类型的关系比较仍先做类型转换 → 10044（c_*_bool_a/b）。
        if (relational && left.code == kTypeBool && right.code == kTypeBool) {
            add_diagnostic(
                "ECL_10078",
                "错误(10078): 逻辑值只能使用“等于”或“不等于”命令进行比较。",
                expr.loc);
            return;
        }
        // B100-R6 Q4e：子程序指针的 `＜ ＞ ≤ ≥` 关系比较恒报 10076
        // （ECL 1.2.5.7 实测 tmp/b100r6 q4d/q4e/q4g：`sp ＜ sp2`、
        // `sp ＞ sp2`、`sp ≤ sp2`、`sp ≥ sp2` → 10076；`＝/≠` 合法）。
        // 必须在同类型放行之前判断。与数值/其它类型的比较不在此列：ECL
        // 先做类型转换，`sp ＜ 0` / `sp ＝ 0` → 10044 子程序指针→整数型
        // （q4g 全六运算符实测），故 10076 只覆盖“两侧都是子程序指针”。
        if (left.code == kTypeSubPtr && right.code == kTypeSubPtr &&
            (op == kOpLt || op == kOpGt || op == kOpLe || op == kOpGe)) {
            add_diagnostic("ECL_10076",
                           "子程序指针只能使用“等于”或“不等于”命令进行比较。",
                           expr.loc);
            return;
        }
        const bool left_composite = is_composite_operand(left.code);
        const bool right_composite = is_composite_operand(right.code);
        if (left.code == right.code) {
            if (left_composite) {
                add_diagnostic(kReturnCompareComplexCode,
                               "复合类型数据之间不能进行比较。", expr.loc);
            }
            return;  // 同类型标量（数值/文本/字节集/逻辑/日期/子程序指针）
        }
        if (left_composite || right_composite) {
            report_compare_mismatch(expr.loc);
            return;
        }
        if (is_numeric_type_code(left.code) &&
            is_numeric_type_code(right.code)) {
            return;  // 六种数值型可互相比较
        }
        // B100-R6 Q4e：子程序指针/语句型只与**同类型**比较合法（同类型已在
        // 上方 `left.code == right.code` 放行）。与数值/其它类型一律 10044
        // 左→右：ECL 1.2.5.7 实测（tmp/b100r6 q4b/q4c/q4d/q4g）
        // `sp ＝ 0` / `sp ＝ i` / `sp ＜ 0` → 子程序指针→整数型，
        // `i ＝ sp` → 整数型→子程序指针，`st ＝ i` → 条件语句型→整数型。
        // 旧实现按 B90 注释放行“子程序指针/语句型 vs 数值”，与 ECL 冲突。
        report_compare_mismatch(expr.loc);
    }

    // B99 Q2b：`＋`（kOpAdd）操作数规则。ECL 1.2.5.7 实测
    // （tmp/b99plus/summary.json，txt → ecxx t2e → ECL make）：
    //   - 文本＋文本、字节集＋字节集、数值＋数值：合法；
    //   - 左文本：右数值 → 双精度→文本；右字节集 → 字节集→文本；
    //     右日期 → 日期→文本；右逻辑 → 逻辑→文本（均 10044）；
    //   - 左字节集：右文本 → 文本→字节集；右数值 → 双精度→字节集；
    //     右日期 → 日期→字节集；右逻辑 → 逻辑→字节集（均 10044）；
    //   - 左数值：右文本 → 双精度→文本；右字节集 → 双精度→字节集；
    //     右日期 / 右逻辑 → 10072；
    //   - 左逻辑：右文本/字节集/日期/逻辑 → 10072；右数值 → 10072，
    //     仅 `b ＝ b ＋ 1` / `b ＝ 1 ＋ b`（目标是该逻辑变量且数值为字面量）
    //     报 10044 双精度→逻辑型（`b2 ＝ b ＋ 1`、`b ＝ b ＋ i` 均为 10072）；
    //   - 任一操作数是布尔/日期**字面量**（真/假/[日期]）→ 10044：源为字面
    //     量类型，目标在对侧是文本**字面量**时为“文本型”、否则“双精度小数
    //     型”（T22h 实测：`真＋t`→逻辑→双精度、`真＋"x"`→逻辑→文本、
    //     `v＋真`/`v＋[日期]` 同码）；
    //   - 布尔/日期**变量**在左、结构/类对象任一操作数 → 10072；日期变量
    //     ＋数值 / 布尔变量＋数值（非自增）亦 10072；
    //   - 变体型/库对象：＋ 数值/文本 → 10072（布尔/日期字面量已由上面的
    //     字面量判据报 10044）；数组由上方数组分支处理。
    // 链式 `a ＋ b ＋ c` 的 AST 是 CallExpr(Core 加, n 个实参)，按左结合逐对
    // 折叠（结果类型 Text/Binary/Double）；实测 `t ＋ 1 ＋ 1` / `t ＋ t ＋ 1`
    // / `1 ＋ 1 ＋ t` 均 10044 双精度→文本，`t ＋ t ＋ t` 通过。
    void check_add_operands(const ast::Expr& expr) {
        if (expr.kids.count != 2) return;
        if (expr.kids.begin + 2 > program_.arena.expr_children.size()) return;
        const ast::ExprId left_id =
            program_.arena.expr_children[expr.kids.begin];
        const ast::ExprId right_id =
            program_.arena.expr_children[expr.kids.begin + 1];
        ValueType folded;
        check_add_pair(expr.loc, index_.infer(options_, left_id), left_id,
                       index_.infer(options_, right_id), right_id, folded,
                       /*whole_expr=*/true);
    }

    void check_add_chain(const ast::Expr& expr) {
        if (expr.kids.count < 2) return;
        if (expr.kids.begin + expr.kids.count >
            program_.arena.expr_children.size()) {
            return;
        }
        // B101 S3/D7：n 元文本链的自赋值规则（ECL 1.2.5.7 实测
        // tmp/b101-static-probe §4）：赋值目标是逻辑变量，且该变量本身
        // 出现在 RHS 链中、链含文本操作数时，ECL 先按整条 RHS 的文本类型
        // 向目标转换，报 `10044 文本型→逻辑型`（`lb ＝ (lb ＋ "x" ＋ "y")`、
        // `lb ＝ ("x" ＋ lb ＋ "y")`），不再按链中第一对操作数报
        // 10072/反向 10044。目标换成另一逻辑变量 `lb2` 时不触发（负例）。
        if (has_assign_target_ && assign_target_code_ == kTypeBool &&
            assign_target_tag_ != 0) {
            bool target_in_chain = false;
            bool text_in_chain = false;
            for (std::uint32_t i = 0; i < expr.kids.count; ++i) {
                const ast::ExprId id =
                    program_.arena.expr_children[expr.kids.begin + i];
                if (index_.infer(options_, id).code == kTypeText) {
                    text_in_chain = true;
                }
                const ast::Expr* operand = ast::expr_at(program_, id);
                if (operand == nullptr ||
                    operand->kind != ast::ExprKind::RefExpr) {
                    continue;
                }
                const ast::Ref* ref = ast::ref_at(program_, operand->ref);
                if (ref != nullptr && ref->bound != 0 &&
                    ref->tag == assign_target_tag_) {
                    target_in_chain = true;
                }
            }
            if (target_in_chain && text_in_chain) {
                report_hard_type_mismatch(expr.loc, kTypeText, "逻辑型");
                return;
            }
        }
        ValueType acc;
        ast::ExprId acc_id = 0;
        bool have_acc = false;
        for (std::uint32_t i = 0; i < expr.kids.count; ++i) {
            const ast::ExprId id =
                program_.arena.expr_children[expr.kids.begin + i];
            const ValueType type = index_.infer(options_, id);
            if (!have_acc) {
                acc = type;
                acc_id = id;
                have_acc = true;
                continue;
            }
            ValueType folded;
            if (!check_add_pair(expr.loc, acc, acc_id, type, id, folded,
                                /*whole_expr=*/false)) {
                return;  // 已报第一条诊断（ECL 同样只报一条）
            }
            acc = folded;
            acc_id = 0;  // 折叠后的中间结果没有 AST 结点
            if (is_unknown(acc.code) || acc.code == 0) return;
        }
    }

    // 一对操作数的 `＋` 规则。返回 false 表示已报错；true 时 folded 为
    // 左结合折叠结果（Text/Binary/Double；未知时为空）。
    // B100-R5 Q1/Q4：ECL 的 `＋` 是**左操作数派发**（tmp/b100r5 §1.4）：
    //   - 10072 只由“左操作数拒绝集”（逻辑/日期/结构/类/语句型/非枚举库
    //     对象/变体型；布尔自增形态除外）产生；
    //   - 左数值/文本/字节集时，右侧非同类 → 10044 右→左（源=右声明类型）；
    //   - 右源类型：数值字面量/常量折“双精度小数型”，枚举库类型显示
    //     “整数型”，其余按声明类型（结构/类/库对象取声明名）。
    // 特例：左为**数值立即量/常量**且右为文本/字节集时，ECL 按右侧类型
    // 转换立即量（`1 ＋ t` 报 双精度→文本，`i ＋ t` 报 文本→双精度）。
    // whole_expr：本对即整个 `＋` 表达式（2 操作数，而非 n 元链的一步）。
    // 链式形态 ECL 另有整体类型判定（`lb ＋ "x" ＋ 到文本(i)` 实测 10072），
    // 本轮的窄口径自赋值文本规则只在 2 操作数形态生效。
    bool check_add_pair(const ast::SourceLoc& loc, const ValueType& left,
                        ast::ExprId left_id, const ValueType& right,
                        ast::ExprId right_id, ValueType& folded,
                        bool whole_expr) {
        folded = {};
        // B100-R8 Q2/Q5：字面量数组按“元素类型 + 整数字面量锚点”分派，
        // 不再“任何 Array 即字节集”。
        const LiteralArrayInfo left_info = classify_literal_array(left);
        const LiteralArrayInfo right_info = classify_literal_array(right);
        const bool left_lit_arr = is_literal_array_expr(left_id);
        const bool right_lit_arr = is_literal_array_expr(right_id);
        const bool left_array_var = left.array && !left_info.literal;
        const bool right_array_var = right.array && !right_info.literal;
        // B100-R6 Q4b：任一侧是**数组变量** → 10044 `“<类型> 数组”→“通用型”`
        // （ECL 1.2.5.7 实测 tmp/b100r6 q4/q4b：`a ＋ 1`、`a ＋ a2`、
        // `1 ＋ a`、文本数组＋整数数组均报错；两侧都是数组时**右数组优先**）。
        // 字面量数组不算数组变量（下面按元素类型分派）。
        // 诊断不标 hard_error，与比较运算符的数组 10044 口径一致
        // （check rc=1 / exe rc=3）。
        if (left_array_var || right_array_var) {
            report_type_mismatch(
                loc,
                index_.display_name(right_array_var ? right : left, options_),
                "通用型");
            return false;
        }
        // Q5.2-1 / T17：文本/逻辑字面量数组是**真实数组**，任一侧出现即
        // 10044 `“<元素类型> 数组”→“通用型”`（tmp/b100r8 q5*：
        // `{"a"}＋1`/`＋{"b"}`/`＋b`/`＋{}`/`＋{1}`；tmp/b100t17：
        // `{真}＋{1}`/`{真}＋{假}`/`{真}＋b`/`{真}＋真` 均报
        // “逻辑型 数组”→通用型）。两侧同时是真实数组时 ECL 点名**右侧**：
        // `{真}＋{"a"}` 报文本数组、`{"a"}＋{真}` 报逻辑数组。
        // B101：日期字面量数组同样是真实数组（ECL 1.2.5.7 实测
        // b101-literal-array-probes §4.3：`{[日期]}＋任何` 恒报
        // `“日期时间型 数组”→“通用型”`）。因此真实数组判据统一为
        // “字面量数组且非数值”，覆盖文本/逻辑/日期及其它非数值元素。
        const bool left_real_arr = left_info.literal && !left_info.numeric;
        const bool right_real_arr = right_info.literal && !right_info.numeric;
        if (left_real_arr || right_real_arr) {
            const ValueType& side = right_real_arr ? right : left;
            report_hard_type_mismatch_text(
                loc, index_.display_name(side, options_), "通用型");
            return false;
        }
        // Q5.2-3：`{}` / `{1.5}` 不是字节集常量。没有整数字面量锚点时
        // ECL 没有可用的 `＋` 变体，按**数组侧**报 `<X 数组>→双精度小数型`
        // （`{}＋1`、`1＋{}`、`{}＋{}`、`{}＋b`、`{1.5}＋1`、`{1.5}＋{2.5}`…）。
        const bool left_anchor =
            left_info.numeric && left_info.integer_anchor;
        const bool right_anchor =
            right_info.numeric && right_info.integer_anchor;
        if (!left_anchor && !right_anchor &&
            (left_info.numeric || right_info.numeric)) {
            const ValueType& array_side = left_info.numeric ? left : right;
            report_hard_type_mismatch_text(
                loc, index_.display_name(array_side, options_),
                "双精度小数型");
            return false;
        }
        // T22h：`＋` 的布尔/日期**字面量**（`真`/`假`/`[日期]`）。ECL 1.2.5.7
        // 实测（tmp/t22e-probes z*/s*/u*/w*/g1）：任一侧出现即 10044，源类型
        // 为该字面量，目标在对侧是文本**字面量**时为“文本型”，否则
        // “双精度小数型”；两侧都是此类字面量时取**左**侧。变体型/结构/
        // 通用型等非文本对侧一律按“双精度小数型”（`v＋真` 逻辑→双精度）。
        // 布尔/日期**变量**不走本判据（`r＋1`/`d＋1`/`v＋r` 仍 10072，见
        // check_add_operands 尾部与 b99/b100 既有取证）。字面量数组已由
        // 上方数组分支处理，这里用 `!left_info.literal` 排除。
        const ast::Expr* left_expr =
            left_id != 0 ? ast::expr_at(program_, left_id) : nullptr;
        const ast::Expr* right_expr =
            right_id != 0 ? ast::expr_at(program_, right_id) : nullptr;
        const bool left_bool_lit = is_literal_of(left_expr, ast::LitKind::Bool);
        const bool right_bool_lit =
            is_literal_of(right_expr, ast::LitKind::Bool);
        const bool left_date_lit = is_literal_of(left_expr, ast::LitKind::Date);
        const bool right_date_lit =
            is_literal_of(right_expr, ast::LitKind::Date);
        const bool left_special_lit = left_bool_lit || left_date_lit;
        const bool right_special_lit = right_bool_lit || right_date_lit;
        if ((left_special_lit || right_special_lit) && !left_info.literal &&
            !right_info.literal) {
            const bool source_is_bool =
                left_special_lit ? left_bool_lit : right_bool_lit;
            const ast::Expr* peer = left_special_lit ? right_expr : left_expr;
            const bool peer_text_lit =
                is_literal_of(peer, ast::LitKind::Text);
            report_hard_type_mismatch(
                loc, source_is_bool ? kTypeBool : kTypeDate,
                peer_text_lit ? "文本型" : "双精度小数型");
            return false;
        }
        ValueType left_value = left;
        ValueType right_value = right;
        if (left_info.literal) left_value = {kTypeBinary, false, false, false};
        if (right_info.literal) right_value = {kTypeBinary, false, false, false};
        if (is_unknown(left_value.code) || is_unknown(right_value.code) ||
            left_value.code == 0 || right_value.code == 0) {
            return true;
        }
        if (left_value.code == kTypeGeneric ||
            right_value.code == kTypeGeneric) {
            return true;
        }
        // B100 R3 Q2：枚举库类型（libmeta state & 0x00400000）按整数型参与
        // `＋`（`变体类型 ＋ 1`/`天干 ＋ 1` ECL 成功；`变体类型 ＋ "x"` 走
        // 数值+文本的 10044，与其他数值变量同路）。
        const std::uint32_t lc = is_enum_library_type(left_value.code)
                                     ? kTypeInt
                                     : left_value.code;
        const std::uint32_t rc = is_enum_library_type(right_value.code)
                                     ? kTypeInt
                                     : right_value.code;
        // 字面量数组的 `＋` 报错文案：ECL 对整数立即量显示“整数型”而不是
        // 折叠加法默认的“双精度小数型”（q4i/q4k：`1 ＋ { 1 }` 报
        // 整数型→字节集，`1.5 ＋ { 1 }` 报 双精度→字节集）。
        const bool literal_array_peer = left_lit_arr || right_lit_arr;
        // 左操作数拒绝集 → 10072。右侧对象类型不再在此拒绝：ECL 对
        // `i ＋ 结构/类/字体/变体型` 报 10044（右源→左目标）。
        if (is_add_rejected_object_type(lc) || is_aggregate_type_code(lc) ||
            lc == kTypeDate) {
            report_add_unsupported(loc);
            return false;
        }
        // 逻辑在左：数值右侧仅自增形态 10044（双精度→逻辑），其余 10072。
        if (lc == kTypeBool) {
            if (whole_expr && rc == kTypeText &&
                bool_self_text_add(left_id, right_id)) {
                // `lb ＝ (lb ＋ "x")`：ECL 10044 文本型→逻辑型（硬错误）。
                report_hard_type_mismatch(loc, kTypeText, "逻辑型");
            } else if (is_numeric_type_code(rc) &&
                       bool_self_increment(left_id, right_id)) {
                report_hard_type_mismatch(loc, kTypeDouble, "逻辑型");
            } else {
                report_add_unsupported(loc);
            }
            return false;
        }
        if (is_numeric_type_code(lc)) {
            // ECL 的数值 `＋` 结果按双精度折叠（`b ＝ 1 ＋ 1` 报
            // 双精度→逻辑型）；链式后续若遇文本/字节集也按双精度转换。
            if (is_numeric_type_code(rc)) {
                folded = {kTypeDouble, false, false, false};
                return true;
            }
            // 立即量在左、文本/字节集在右：ECL 把立即量转换为右侧类型
            // （tmp/b100r5 q1e：`1 ＋ t`/`1.5 ＋ t` 报 双精度→文本）。
            if ((rc == kTypeText || rc == kTypeBinary) &&
                numeric_immediate_value(left_id).has_value()) {
                report_hard_type_mismatch_text(
                    loc,
                    add_operand_display(left_value, left_id,
                                        literal_array_peer),
                    rc == kTypeText ? "文本型" : "字节集");
                return false;
            }
            // B100-R6 Q4c：左操作数是数值**立即量/常量**、右侧既非数值/
            // 文本/字节集、也不是布尔字面量（结构/类/日期/语句型/逻辑变量/
            // 库对象…）时，ECL 没有可用的 `＋` 变体，报 10072
            // （tmp/b100r6 q4b/q4d：`1 ＋ s`、`1 ＋ dt`、`1 ＋ lb`、
            // `1 ＋ 语句型`、`1 ＋ 类_C` 均 10072）。左数值**变量**仍走下方
            // 的 10044 `<右类型>→双精度小数型`。布尔字面量已在上方按
            // 10044 处理（`1 ＋ 真` ECL 实测 10044，非 10072）。
            if (numeric_immediate_value(left_id).has_value()) {
                report_add_unsupported(loc);
                return false;
            }
            report_hard_type_mismatch_text(
                loc,
                add_operand_display(right_value, right_id,
                                    literal_array_peer),
                "双精度小数型");
            return false;
        }
        if (lc == kTypeText) {
            if (rc == kTypeText) {
                folded = {kTypeText, false, false, false};
                return true;
            }
            if (whole_expr && rc == kTypeBool &&
                bool_self_text_add(right_id, left_id)) {
                // `lb ＝ ("x" ＋ lb)`：ECL 10044 文本型→逻辑型（硬错误）。
                report_hard_type_mismatch(loc, kTypeText, "逻辑型");
                return false;
            }
            report_hard_type_mismatch_text(
                loc,
                add_operand_display(right_value, right_id,
                                    literal_array_peer),
                "文本型");
            return false;
        }
        if (lc == kTypeBinary) {
            if (rc == kTypeBinary) {
                folded = {kTypeBinary, false, false, false};
                return true;
            }
            report_hard_type_mismatch_text(
                loc,
                add_operand_display(right_value, right_id,
                                    literal_array_peer),
                "字节集");
            return false;
        }
        // 其余（未取证类型）保守放行。
        return true;
    }

    // B100-R5 Q1/Q4：`＋` 右侧操作数的 ECL 文案类型：
    //   - 数值 Literal（Int/Double）与数值常量折叠为“双精度小数型”；
    //   - 枚举库类型按整数型参与运算，显示“整数型”（变体类型/天干…）；
    //   - 其余按声明类型（数值变量按声明类型；结构/类/库对象取原名）。
    std::string add_operand_display(const ValueType& type, ast::ExprId id,
                                    bool literal_array_peer = false) const {
        if (is_enum_library_type(type.code)) return "整数型";
        // 字面量数组（`{ 1 }`）与数值立即量相加时，ECL 按**值**定型：
        // int32 范围内的整数值显示“整数型”（`1`/`1.0`/`2`），否则
        // “双精度小数型”（`1.5`/`4294967296`）——q4i/q4k/q4n 实测。
        if (literal_array_peer) {
            const std::optional<double> value = numeric_immediate_value(id);
            if (value.has_value() && *value >= -2147483648.0 &&
                *value <= 2147483647.0 &&
                std::trunc(*value) == *value) {
                return "整数型";
            }
        }
        if (numeric_immediate_value(id).has_value()) return "双精度小数型";
        return index_.display_name(type, options_);
    }

    // `{ ... }` 字面量数组表达式（AST 形状，仅供 `＋` 文案的立即量显示）。
    // 类型分派统一走 classify_literal_array（B100-R8 Q2/Q5）。
    bool is_literal_array_expr(ast::ExprId id) const {
        const ast::Expr* expr = id != 0 ? ast::expr_at(program_, id) : nullptr;
        return expr != nullptr && expr->kind == ast::ExprKind::Array;
    }

    static bool is_literal_of(const ast::Expr* expr, ast::LitKind kind) {
        return expr != nullptr && expr->kind == ast::ExprKind::Literal &&
               static_cast<ast::LitKind>(expr->lit_kind) == kind;
    }

    // B100 Q2：数值立即量折叠。ECL 的布尔自增特例只认“非零数值立即量”：
    // 字面量 Int/Double，或 `#常量`（Literal/Const 与 txt 归一化前的
    // RefExpr/Constant）解析出的数值常量；0/0.0/`#零` 走 10072。
    // 负号字面量 `-1` 是 unary neg 表达式，不是立即量（ECL 报 10072）。
    std::optional<double> constant_number(std::uint32_t tag) const {
        if (tag == 0) return std::nullopt;
        const auto found = const_decl_by_tag_.find(tag);
        if (found == const_decl_by_tag_.end() || found->second == nullptr) {
            return std::nullopt;
        }
        const ast::ConstDecl& decl = *found->second;
        if (decl.kind == ast::LitKind::Int) {
            return static_cast<double>(static_cast<std::int64_t>(decl.value));
        }
        if (decl.kind == ast::LitKind::Double) {
            double value = 0.0;
            std::memcpy(&value, &decl.value, sizeof(value));
            return value;
        }
        return std::nullopt;
    }

    std::optional<double> numeric_immediate_value(ast::ExprId id) const {
        const ast::Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr) return std::nullopt;
        if (expr->kind == ast::ExprKind::Literal) {
            const auto kind = static_cast<ast::LitKind>(expr->lit_kind);
            if (kind == ast::LitKind::Int) {
                return static_cast<double>(
                    static_cast<std::int64_t>(expr->value));
            }
            if (kind == ast::LitKind::Double) {
                double value = 0.0;
                std::memcpy(&value, &expr->value, sizeof(value));
                return value;
            }
            if (kind == ast::LitKind::Const) {
                const ast::Ref* ref = ast::ref_at(program_, expr->ref);
                if (ref == nullptr || ref->bound == 0) return std::nullopt;
                return constant_number(ref->tag);
            }
            return std::nullopt;
        }
        if (expr->kind == ast::ExprKind::RefExpr) {
            const ast::Ref* ref = ast::ref_at(program_, expr->ref);
            if (ref == nullptr || ref->bound == 0 ||
                ref->kind != ast::RefKind::Constant) {
                return std::nullopt;
            }
            return constant_number(ref->tag);
        }
        return std::nullopt;
    }

    static bool is_add_convertible_operand(std::uint32_t code) noexcept {
        return code == kTypeBool || code == kTypeText ||
               code == kTypeBinary || is_numeric_type_code(code);
    }

    // `b ＝ b ＋ 1` / `b ＝ 1 ＋ b`：赋值目标是同一个逻辑变量、另一操作数
    // 是数值字面量。ECL 只有该自增形态报 双精度→逻辑型（`b2 ＝ b ＋ 1`
    // 与 `b ＝ b ＋ i` 均为 10072，实测 tmp/b99plus）。
    bool bool_self_increment(ast::ExprId bool_id,
                             ast::ExprId numeric_id) const {
        if (!has_assign_target_ || assign_target_code_ != kTypeBool ||
            assign_target_tag_ == 0) {
            return false;
        }
        const ast::Expr* bool_operand = ast::expr_at(program_, bool_id);
        if (bool_operand == nullptr ||
            bool_operand->kind != ast::ExprKind::RefExpr) {
            return false;
        }
        const ast::Ref* ref = ast::ref_at(program_, bool_operand->ref);
        if (ref == nullptr || ref->bound == 0 ||
            ref->tag != assign_target_tag_) {
            return false;
        }
        // B100 Q2：只有**非零**立即量触发 10044；0/0.0/#零 与变量同走
        // 10072（ECL 实测 tmp/b100r1 §2.2：b＋0、b＋0.0、0＋b 均 10072）。
        const std::optional<double> value = numeric_immediate_value(numeric_id);
        return value.has_value() && *value != 0.0;
    }

    // `lb ＝ (lb ＋ "x")` / `lb ＝ ("x" ＋ lb)`：赋值目标就是该逻辑变量，
    // 另一操作数是**文本字面量**时 ECL 先按赋值转换报 10044 文本型→逻辑型
    // （b101-parity10 lb1/lb5/lb14 实测）。文本**变量**不触发（lb10/lb15
    // 仍按操作数方向 10072 / 逻辑型→文本型），不同的逻辑变量也不触发
    // （lb11/lb16 → 10072）。
    bool bool_self_text_add(ast::ExprId bool_id, ast::ExprId text_id) const {
        if (!has_assign_target_ || assign_target_code_ != kTypeBool ||
            assign_target_tag_ == 0) {
            return false;
        }
        const ast::Expr* bool_operand =
            bool_id != 0 ? ast::expr_at(program_, bool_id) : nullptr;
        if (bool_operand == nullptr ||
            bool_operand->kind != ast::ExprKind::RefExpr) {
            return false;
        }
        const ast::Ref* ref = ast::ref_at(program_, bool_operand->ref);
        if (ref == nullptr || ref->bound == 0 ||
            ref->tag != assign_target_tag_) {
            return false;
        }
        const ast::Expr* text_operand =
            text_id != 0 ? ast::expr_at(program_, text_id) : nullptr;
        return text_operand != nullptr &&
               text_operand->kind == ast::ExprKind::Literal &&
               text_operand->lit_kind ==
                   static_cast<std::uint8_t>(ast::LitKind::Text);
    }

    void begin_assign_context(const ast::Stmt& stmt) {
        clear_assign_context();
        if (stmt.expr_a == 0) return;
        const ValueType dst = index_.infer(options_, stmt.expr_a);
        assign_target_code_ = dst.code;
        has_assign_target_ = true;
        const ast::Expr* target = ast::expr_at(program_, stmt.expr_a);
        if (target != nullptr && target->kind == ast::ExprKind::RefExpr) {
            const ast::Ref* ref = ast::ref_at(program_, target->ref);
            if (ref != nullptr && ref->bound != 0) {
                assign_target_tag_ = ref->tag;
            }
        }
    }

    void clear_assign_context() {
        has_assign_target_ = false;
        assign_target_code_ = 0;
        assign_target_tag_ = 0;
    }

    void report_hard_type_mismatch(const ast::SourceLoc& loc,
                                   std::uint32_t source,
                                   const std::string& target) {
        report_hard_type_mismatch_text(loc, index_.type_name(source), target);
    }

    // 同 report_hard_type_mismatch，但源类型已是 ECL 文案（声明类型/
    // 立即量折算/枚举整数型），供 `＋` 的右操作数派发使用。
    void report_hard_type_mismatch_text(const ast::SourceLoc& loc,
                                        const std::string& source,
                                        const std::string& target) {
        report_type_mismatch(loc, source, target);
        if (!result_.diagnostics.empty()) {
            result_.diagnostics.back().hard_error = true;
        }
    }

    // ECL 10072：`＋` 的操作数不是数值/文本/字节集。编译期硬错误，
    // check 与 exe 同码 rc=3（与 codegen 的 10072 文案一致）。
    void report_add_unsupported(const ast::SourceLoc& loc) {
        add_diagnostic("ECL_10072",
                       "错误(10072): 只能将数值、文本、字节集相加。", loc);
        if (!result_.diagnostics.empty()) {
            result_.diagnostics.back().hard_error = true;
        }
    }

    void report_type_mismatch(const ast::SourceLoc& loc,
                              const std::string& source,
                              const std::string& target) {
        if (std::getenv("ECXX_DEBUG_10044") != nullptr) {
            std::fprintf(stderr,
                         "debug-10044: method=0x%08X name=\"%s\" offset=%zu "
                         "src=\"%s\" dst=\"%s\"\n",
                         method().tag, method_name().c_str(),
                         static_cast<std::size_t>(loc.byte_offset),
                         source.c_str(), target.c_str());
        }
        add_diagnostic(kReturnTypeMismatchCode,
                       "错误(10044): 不能将“" + source + "”数据转换到“" +
                           target + "”数据。",
                       loc);
    }

    // ---- ECL 控制上下文类型检查（条件 / 数组下标 / 循环头） ----
    // 校准来源（ECL 1.2.5.7，tmp/calib/probes，2026-11-27）：
    //   条件（`.如果`/`.如果真`/`.判断开始`/`.判断循环首`/`.循环判断尾`）：
    //     空条件 → 10048（块名对应）；非空但非逻辑型 → 10044 源类型→逻辑型。
    //   `.判断` 的后续分支条件同样检查：空 → 10048、非逻辑 → 10044；整个
    //     判断块（首表达式 + 分支）只报第一条（ECL 实测多空分支仅 1 条，
    //     docs/reference/strict-checks.md §2.1）。
    //   数组下标：逻辑/文本 → 10044 源→整数型（ECL 另报 10032，本处只对齐
    //     10044）；字节/短整数/整数/长整数/小数/双精度下标 ECL 均接受
    //     （长整数/双精度变量下标探针编译成功）。
    //   `.计次循环首 (次数, 已循环次数记录变量)`：次数须为数值型（双精度/
    //     长整数接受；文本/逻辑 → 10044 源→整数型）；变量须为**直接非数组
    //     整数变量**（非直接变量/字面量 → 10049；变量但非整数型，含字节/
    //     短整数/长整数/双精度 → 10052）。
    //   `.变量循环首 (首, 尾, 步, 循环变量)`：首/尾/步须为数值型（双精度/
    //     长整数接受；文本/逻辑 → 10044 源→整数型）；循环变量规则同计次
    //     循环（10049/10052）。
    // 未知/通用型/变体型/参考/可空/非枚举库类型保守放行。

    ast::ExprId expr_child_id(const ast::Range& range,
                              std::uint32_t offset) const {
        if (offset >= range.count) return 0;
        const std::size_t index = range.begin + offset;
        if (index >= program_.arena.expr_children.size()) return 0;
        return program_.arena.expr_children[index];
    }

    // 诊断优先定位到具体表达式；表达式无源位置时退回语句位置。
    ast::SourceLoc loc_of(ast::ExprId id,
                          const ast::SourceLoc& fallback) const {
        const ast::Expr* expr = id != 0 ? ast::expr_at(program_, id) : nullptr;
        if (expr != nullptr &&
            (expr->loc.file_id != 0 || expr->loc.line != 0)) {
            return expr->loc;
        }
        return fallback;
    }

    // 布尔上下文（条件）可静态判定的“非逻辑型”：数值/文本/日期/字节集/
    // 子程序指针/结构/类/枚举库类型。未知/通用型/变体型/非枚举库类型放行。
    bool is_boolean_context_rejectable(std::uint32_t code) const {
        if (code == 0 || is_unknown(code)) return false;
        if (code == kTypeBool) return false;
        if (code == kTypeGeneric || code == kTypeVariant) return false;
        if (is_non_enum_library_type(code)) return false;
        if (is_numeric_type_code(code)) return true;
        if (is_builtin_type_code(code)) return true;  // 文本/日期/字节集/子程序指针
        const std::uint32_t space = code & 0xFF000000u;
        return space == 0x41000000u || space == 0x49000000u;  // 结构/类
    }

    // 条件（布尔上下文）检查。`block` 是块名，用于空条件 10048 文案：
    //   “<block>”库命令的参数“条件”不能接受空数据。
    // ECL 1.2.5.7 实测（本轮补测，docs/reference/strict-checks.md）：块头
    // 条件省略（count=0 / id=0 / 空字面量）报 10048 普通错误；非空但非逻辑型
    // 报 10044。10048 message 不带 `错误(NNNNN): ` 前缀（与库命令 10048 同口径）。
    // 返回值：是否命中了“空条件”10048（供 `.判断` 整块只报一条的取舍）。
    bool check_condition_args(const ast::Range& range,
                              const ast::SourceLoc& fallback,
                              const char* block) {
        // 文本路径空条件解析为 count=0（如 `.如果 ()`）；`.e` 路径可能是
        // id=0 或空字面量槽（下方循环处理）。三者都报 10048。
        if (range.count == 0) {
            add_diagnostic(
                "ECL_10048",
                std::string("“") + block +
                    "”库命令的参数“条件”不能接受空数据。",
                fallback);
            return true;
        }
        if (range.count > 1) {
            // 2026-12-19 对拍实测：`.如果 (真, 假)` / `.如果真 (…)` /
            // `.判断开始 (1, 2)` ECL 报 10045 参数过多（不再逐参报 10044）。
            add_diagnostic(
                "ECL_10045",
                std::string("错误(10045): 调用库命令“") + block +
                    "”时传递了过多的参数。",
                fallback);
            return true;
        }
        for (std::uint32_t i = 0; i < range.count; ++i) {
            const ast::ExprId id = expr_child_id(range, i);
            if (is_omitted_arg(id)) {
                add_diagnostic(
                    "ECL_10048",
                    std::string("“") + block +
                        "”库命令的参数“条件”不能接受空数据。",
                    loc_of(id, fallback));
                return true;
            }
            const ValueType type = index_.infer(options_, id);
            if (type.void_call || type.array) continue;
            const std::uint32_t code = normalized_check_code(type.code);
            if (!is_boolean_context_rejectable(code)) continue;
            report_type_mismatch(loc_of(id, fallback),
                                 index_.type_name(code), "逻辑型");
        }
        return false;
    }

    // `.判断` 后续分支条件：空→10048 块名“判断”；非空非逻辑→10044。
    // 返回本分支是否命中诊断（供整块只报第一条）。
    bool check_judge_branch_condition(const ast::Range& cond,
                                      const ast::SourceLoc& fallback) {
        if (cond.count == 0) {
            add_diagnostic(
                "ECL_10048",
                "“判断”库命令的参数“条件”不能接受空数据。", fallback);
            return true;
        }
        if (cond.count > 1) {
            add_diagnostic(
                "ECL_10045",
                "错误(10045): 调用库命令“判断”时传递了过多的参数。", fallback);
            return true;
        }
        for (std::uint32_t i = 0; i < cond.count; ++i) {
            const ast::ExprId id = expr_child_id(cond, i);
            if (is_omitted_arg(id)) {
                add_diagnostic(
                    "ECL_10048",
                    "“判断”库命令的参数“条件”不能接受空数据。",
                    loc_of(id, fallback));
                return true;
            }
            const ValueType type = index_.infer(options_, id);
            if (type.void_call || type.array) continue;
            const std::uint32_t code = normalized_check_code(type.code);
            if (!is_boolean_context_rejectable(code)) continue;
            report_type_mismatch(loc_of(id, fallback),
                                 index_.type_name(code), "逻辑型");
            return true;
        }
        return false;
    }

    // 数值上下文（计次次数 / 变量循环首尾步）：已知非数值标量 → 10044
    // 源→整数型。双精度/长整数等数值族接受。
    void check_numeric_context(ast::ExprId id,
                               const ast::SourceLoc& fallback) {
        if (id == 0) return;
        const ValueType type = index_.infer(options_, id);
        if (type.void_call || type.array) return;
        const std::uint32_t code = normalized_check_code(type.code);
        if (code == 0 || is_unknown(code)) return;
        if (code == kTypeGeneric || code == kTypeVariant) return;
        if (is_numeric_type_code(code)) return;
        if (is_non_enum_library_type(code)) return;
        if (!is_builtin_type_code(code)) return;  // 结构/类未取证，保守放行
        report_type_mismatch(loc_of(id, fallback), index_.type_name(code),
                             "整数型");
    }

    // 循环变量：ECL 要求“直接提供非数组变量”，且数据类型必须是整数型。
    // 结构/类成员（`s.n`，ExprKind::Member）ECL 接受，按直接变量处理。
    bool is_direct_variable(ast::ExprId id) const {
        if (id == 0) return false;
        const ast::Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr) return false;
        if (expr->kind == ast::ExprKind::Member) return true;
        if (expr->kind != ast::ExprKind::RefExpr) return false;
        const ast::Ref* ref = ast::ref_at(program_, expr->ref);
        if (ref == nullptr || ref->bound == 0) return false;
        return ref->kind == ast::RefKind::Variable ||
               ref->kind == ast::RefKind::Member ||
               ref->kind == ast::RefKind::Window;
    }

    void check_loop_variable(ast::ExprId id, const char* block,
                             const char* param,
                             const ast::SourceLoc& fallback) {
        if (id == 0) return;
        // ECL 1.2.5.7 允许省略循环变量：`.计次循环首 (500, )` /
        // `.变量循环首 (1, 3, 1, )` 均编译成功（探针 tmp/typeprobe9/
        // count_empty、var_empty；真实样本 edge.e 方法 0x04010EE7）。
        // 文本路径省略时该实参为 id=0；`.e` 路径保留空槽字面量
        // （ExprKind::Literal + LitKind::Empty），两者都必须放行。
        const ast::Expr* arg = ast::expr_at(program_, id);
        if (arg != nullptr && arg->kind == ast::ExprKind::Literal &&
            static_cast<ast::LitKind>(arg->lit_kind) == ast::LitKind::Empty) {
            return;
        }
        const auto report_not_variable = [&]() {
            add_diagnostic(
                "ECL_10049",
                std::string("错误(10049): “") + block + "”库命令的参数“" +
                    param + "”需要直接提供非数组变量。",
                loc_of(id, fallback));
        };
        if (!is_direct_variable(id)) {
            report_not_variable();
            return;
        }
        const ValueType type = index_.infer(options_, id);
        if (type.array) {
            report_not_variable();
            return;
        }
        const std::uint32_t code = normalized_check_code(type.code);
        if (code == 0 || is_unknown(code)) return;
        if (code == kTypeInt) return;
        if (code == kTypeGeneric || code == kTypeVariant) return;
        if (!is_builtin_type_code(code) && !is_numeric_type_code(code)) return;
        add_diagnostic(
            "ECL_10052",
            std::string("错误(10052): 为“") + block + "”库命令参数“" + param +
                "”所提供变量的数据类型错误。",
            loc_of(id, fallback));
    }

    void check_index_operand(const ast::Expr& expr) {
        // 常量下标（u32 立即量）已按整数处理，不检查。
        if (expr.u8a == static_cast<std::uint8_t>(ast::IndexKind::Const)) {
            return;
        }
        if (expr.expr_b == 0) return;
        const ValueType type = index_.infer(options_, expr.expr_b);
        if (type.void_call || type.array) return;
        const std::uint32_t code = normalized_check_code(type.code);
        if (code == 0 || is_unknown(code)) return;
        if (code != kTypeBool && code != kTypeText) return;
        report_type_mismatch(loc_of(expr.expr_b, expr.loc),
                             index_.type_name(code), "整数型");
    }

    // ECL 10048：循环块头的必填参数（计次循环首的“循环次数”、变量循环首
    // 的首/尾/步）不能省略。省略在文本路径表现为 id=0，在 `.e` 路径表现为
    // 空槽字面量（Literal/Empty）——两者都报 10048（与库命令 10048 同口径，
    // 普通错误 rc=1，不标 hard_error）。校准：tmp/calibprobe/*.exe.ecl.log
    // （ECL 1.2.5.7，2026-11-27）。
    bool is_omitted_arg(ast::ExprId id) const {
        if (id == 0) return true;
        const ast::Expr* expr = ast::expr_at(program_, id);
        return expr != nullptr && expr->kind == ast::ExprKind::Literal &&
               static_cast<ast::LitKind>(expr->lit_kind) == ast::LitKind::Empty;
    }

    void check_loop_head_arg(ast::ExprId id, const char* block,
                             const char* param,
                             const ast::SourceLoc& fallback) {
        if (is_omitted_arg(id)) {
            add_diagnostic(
                "ECL_10048",
                std::string("错误(10048): “") + block + "”库命令的参数“" +
                    param + "”不能接受空数据。",
                loc_of(id, fallback));
            return;
        }
        check_numeric_context(id, fallback);
    }

    // ---- 2026-12-19（错误代码对拍）：ECL 10064 死循环代码 ----
    // ECL 对“条件可静态证明恒真且循环体不存在可达出口”的循环报
    // `错误(10064): 发现死循环代码。`：
    //   - `判断循环首 (真)` / `判断循环首 (1 ＝ 1)` / `循环判断尾 (真)`；
    //   - 循环体含 `跳出循环`/`返回` 则放行；但常量假分支内的 `跳出循环`
    //     （`.如果 (假) 跳出循环`）被折叠掉、仍报 10064；
    //   - 变量条件的条件分支视为可能出口（ECL 实测）。不可达方法不报。
    int eval_bool_const(ast::ExprId id, int depth) const {
        if (id == 0 || depth > 32) return -1;
        const int folded = ast::constant_bool_expr(
            program_, id, [](ast::RefId) { return -1; }, 0);
        if (folded >= 0) return folded;
        const ast::Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr) return -1;
        if (expr->kind == ast::ExprKind::Literal) {
            const ast::LitKind kind =
                static_cast<ast::LitKind>(expr->lit_kind);
            if (kind == ast::LitKind::Const) {
                const ast::Ref* ref = ast::ref_at(program_, expr->ref);
                if (ref != nullptr) {
                    const auto found = const_decl_by_tag_.find(ref->tag);
                    if (found != const_decl_by_tag_.end() &&
                        found->second != nullptr &&
                        found->second->kind == ast::LitKind::Bool) {
                        return found->second->value != 0 ? 1 : 0;
                    }
                }
            }
            return -1;
        }
        if ((expr->kind != ast::ExprKind::Binary &&
             expr->kind != ast::ExprKind::CallExpr) ||
            expr->kids.count != 2 ||
            expr->kids.begin + 2 > program_.arena.expr_children.size()) {
            return -1;
        }
        const std::uint16_t op = op_of(program_, *expr);
        if (op < kOpEq || op > kOpGe) return -1;
        const auto resolve = [this](std::uint32_t tag) -> const ast::ConstDecl* {
            const auto found = const_decl_by_tag_.find(tag);
            return found == const_decl_by_tag_.end() ? nullptr
                                                     : found->second;
        };
        const ast::ExprId left_id =
            program_.arena.expr_children[expr->kids.begin];
        const ast::ExprId right_id =
            program_.arena.expr_children[expr->kids.begin + 1];
        const auto left = ast::fold_const_number(program_, left_id, resolve);
        const auto right = ast::fold_const_number(program_, right_id, resolve);
        if (!left.has_value() || !right.has_value()) return -1;
        bool result = false;
        switch (op) {
            case kOpEq: result = *left == *right; break;
            case kOpNe: result = *left != *right; break;
            case kOpLt: result = *left < *right; break;
            case kOpGt: result = *left > *right; break;
            case kOpLe: result = *left <= *right; break;
            case kOpGe: result = *left >= *right; break;
            default: return -1;
        }
        return result ? 1 : 0;
    }

    int eval_bool_range(const ast::Range& range) const {
        if (range.count != 1) return -1;
        return eval_bool_const(expr_child_id(range, 0), 0);
    }

    bool check_and_report_dead_loop(const ast::Stmt& stmt,
                                    const ast::Range& condition) {
        if (eval_bool_range(condition) != 1) return false;
        if (stmt_range_may_exit_loop(stmt.kids2, 0)) return false;
        add_diagnostic("ECL_10064", "错误(10064): 发现死循环代码。",
                       stmt.loc);
        return true;
    }

    void check_loop(const ast::Stmt& stmt) {
        const std::uint16_t head = stmt.u16a;
        if (head == 3) {  // 判断循环首：条件在头参数
            check_condition_args(stmt.kids, stmt.loc, "判断循环首");
            check_and_report_dead_loop(stmt, stmt.kids);
            return;
        } else if (head == 5) {  // 循环判断首：条件在 `.循环判断尾` 尾参数
            // kind5 头不是条件（空头 ECL 放行）；只有尾参数须逻辑型。
            check_condition_args(stmt.kids3, stmt.loc, "循环判断尾");
            check_and_report_dead_loop(stmt, stmt.kids3);
            return;
        } else if (head == 7) {  // 计次循环首 (次数, 已循环次数记录变量)
            if (stmt.kids.count > 2) {
                add_diagnostic(
                    "ECL_10045",
                    "错误(10045): 调用库命令“计次循环首”时传递了过多的参数。",
                    stmt.loc);
                return;
            }
            // 先按参数顺序：循环次数（10048/10044）→ 循环变量（10049/10052）。
            check_loop_head_arg(expr_child_id(stmt.kids, 0), "计次循环首",
                                "循环次数", stmt.loc);
            check_loop_variable(expr_child_id(stmt.kids, 1), "计次循环首",
                                "已循环次数记录变量", stmt.loc);
        } else if (head == 9) {  // 变量循环首 (首, 尾, 步, 循环变量)
            if (stmt.kids.count > 4) {
                add_diagnostic(
                    "ECL_10045",
                    "错误(10045): 调用库命令“变量循环首”时传递了过多的参数。",
                    stmt.loc);
                return;
            }
            static const char* const kHeadParams[3] = {"变量起始值",
                                                       "变量目标值",
                                                       "变量递增值"};
            // ECL 标定（docs/reference/strict-param-checks.md，2026-11-27）：
            // 多个空必填只报一条，取**最后一个为空**的参数——
            // `(, , 1, i)` → “变量目标值”，三空 → “变量递增值”。
            std::int32_t last_empty = -1;
            for (std::uint32_t i = 0; i < 3; ++i) {
                if (is_omitted_arg(expr_child_id(stmt.kids, i))) {
                    last_empty = static_cast<std::int32_t>(i);
                }
            }
            if (last_empty >= 0) {
                add_diagnostic(
                    "ECL_10048",
                    std::string("错误(10048): “变量循环首”库命令的参数“") +
                        kHeadParams[last_empty] + "”不能接受空数据。",
                    stmt.loc);
            }
            // 非空的首/尾/步仍走数值上下文（10044）。
            for (std::uint32_t i = 0; i < 3; ++i) {
                const ast::ExprId id = expr_child_id(stmt.kids, i);
                if (!is_omitted_arg(id)) check_numeric_context(id, stmt.loc);
            }
            check_loop_variable(expr_child_id(stmt.kids, 3), "变量循环首",
                                "循环变量", stmt.loc);
        }
    }

    bool stmt_range_may_exit_loop(const ast::Range& range,
                                  std::uint32_t depth) const {
        if (depth > 64) return true;
        if (static_cast<std::uint64_t>(range.begin) + range.count >
            program_.arena.stmt_children.size()) {
            return true;
        }
        for (std::uint32_t i = 0; i < range.count; ++i) {
            const ast::StmtId id =
                program_.arena.stmt_children[range.begin + i];
            if (stmt_may_exit_loop(id, depth + 1)) return true;
        }
        return false;
    }

    bool stmt_contains_return_deep(ast::StmtId id,
                                   std::uint32_t depth) const {
        if (depth > 64) return true;
        const ast::Stmt* stmt = ast::stmt_at(program_, id);
        if (stmt == nullptr) return false;
        if (stmt->kind == ast::StmtKind::Return) return true;
        bool found = false;
        ast::for_each_stmt_child_node(
            program_, *stmt,
            [&](ast::ChildNodeKind kind, std::uint32_t child) {
                if (found || kind != ast::ChildNodeKind::Stmt) return;
                if (stmt_contains_return_deep(child, depth + 1)) found = true;
            });
        return found;
    }

    bool stmt_may_exit_loop(ast::StmtId id, std::uint32_t depth) const {
        if (depth > 64) return true;
        const ast::Stmt* stmt = ast::stmt_at(program_, id);
        if (stmt == nullptr) return false;
        switch (stmt->kind) {
            case ast::StmtKind::Break:
            case ast::StmtKind::Return:
                return true;
            case ast::StmtKind::Block:
                return stmt_range_may_exit_loop(stmt->kids, depth + 1);
            case ast::StmtKind::If: {
                const int cond = eval_bool_range(stmt->kids);
                if (cond == 1) {
                    return stmt_range_may_exit_loop(stmt->kids2, depth + 1);
                }
                if (cond == 0) {
                    return stmt_range_may_exit_loop(stmt->kids3, depth + 1);
                }
                return stmt_range_may_exit_loop(stmt->kids2, depth + 1) ||
                       stmt_range_may_exit_loop(stmt->kids3, depth + 1);
            }
            case ast::StmtKind::IfTrue: {
                const int cond = eval_bool_range(stmt->kids);
                if (cond == 0) {
                    return stmt_range_may_exit_loop(stmt->kids3, depth + 1);
                }
                if (cond == 1) {
                    return stmt_range_may_exit_loop(stmt->kids2, depth + 1);
                }
                return stmt_range_may_exit_loop(stmt->kids2, depth + 1) ||
                       stmt_range_may_exit_loop(stmt->kids3, depth + 1);
            }
            case ast::StmtKind::Judge: {
                const int head = eval_bool_range(stmt->kids);
                if (head != 0 &&
                    stmt_range_may_exit_loop(stmt->kids3, depth + 1)) {
                    return true;
                }
                if (head == 1) return false;
                const auto& cases = program_.arena.cases;
                if (stmt->kids2.count == 0 ||
                    stmt->kids2.begin >= cases.size()) {
                    return false;
                }
                const std::size_t end = static_cast<std::size_t>(
                    std::min<std::uint64_t>(
                        static_cast<std::uint64_t>(stmt->kids2.begin) +
                            stmt->kids2.count,
                        cases.size()));
                for (std::size_t i = stmt->kids2.begin; i < end; ++i) {
                    const ast::Case& item = cases[i];
                    if (item.is_default != 0) {
                        return stmt_range_may_exit_loop(item.body, depth + 1);
                    }
                    const int branch = eval_bool_range(item.cond);
                    if (branch == 1) {
                        return stmt_range_may_exit_loop(item.body, depth + 1);
                    }
                    if (branch != 0 &&
                        stmt_range_may_exit_loop(item.body, depth + 1)) {
                        return true;
                    }
                }
                return false;
            }
            case ast::StmtKind::Loop:
                // 内层循环的 Break 只退出内层；Return 仍退出方法。
                return stmt_contains_return_deep(id, depth + 1);
            default:
                return false;
        }
    }

    void report_void_value(const ast::SourceLoc& loc) {
        add_diagnostic(kReturnVoidValueCode,
                       "用作提供参数数据的子语句未返回数据。", loc);
    }

    // B116b：`语句型`（0x80000008）方法的返回值被 ECL 视为“子语句”载荷，
    // 必须是系统基本类型标量。ECL 1.2.5.7 逐项实测（tmp/b116b 矩阵）：
    //   接受：字节/短整数/整数/长整数/小数/双精度/逻辑/日期/文本/字节集/
    //         子程序指针/通用型/语句型（基本类型标量）；
    //   10024：空（`返回` 省略 / `返回 ()`）/结构/类/变体型/对象/其它库类型；
    //   10044：数组（`<元素类型> 数组` → `通用型`）；
    //   10066：返回 void 调用（“用作提供参数数据的子语句未返回数据。”）。
    // ECL 不编译不可达方法体，本检查随 check_return 的可达性门控生效。
    void report_statement_not_basic(const ast::SourceLoc& loc) {
        add_diagnostic("ECL_10024",
                       "错误(10024): 子语句参数未返回数据或返回了非系统基本类型"
                       "或数组型数据。",
                       loc);
    }

    void check_statement_method_return(const ast::Stmt& stmt) {
        if (stmt.expr_a == 0) {  // `返回` 省略实参：无数据。
            report_statement_not_basic(stmt.loc);
            return;
        }
        // 声明桩（模块导入/无实现体）的合成 `Return Empty` 是保留派发签名的
        // 占位返回值，不是用户书写的空白数据，放行（与下方通用返回路径同口径）。
        if (is_synthetic_empty_return(program_, method(), stmt)) return;
        const ast::Expr* expr = ast::expr_at(program_, stmt.expr_a);
        if (expr != nullptr && expr->kind == ast::ExprKind::Literal &&
            static_cast<ast::LitKind>(expr->lit_kind) ==
                ast::LitKind::Empty) {  // 显式 `返回 ()`。
            report_statement_not_basic(stmt.loc);
            return;
        }
        ValueType src = index_.infer(options_, stmt.expr_a);
        if (is_unknown(src.code)) return;  // 类型未知：保守放行
        if (src.void_call) {
            report_void_value(stmt.loc);
            return;
        }
        // 数值元素字面量数组 `{1, 2}` 在 ECL 中按字节集常量编组（与语句型
        // 实参同口径，见 bind_check 的 numeric_array_literal），接受。
        if (src.array && src.array_literal &&
            is_numeric_type_code(src.code)) {
            return;
        }
        if (src.array) {  // 数组 → 10044（<元素>数组 → 通用型）
            report_type_mismatch(stmt.loc,
                                 index_.display_name(src, options_),
                                 "通用型");
            return;
        }
        if (is_builtin_type_code(src.code) ||
            is_numeric_type_code(src.code) || src.code == kTypeStatement) {
            return;  // 系统基本类型标量：接受
        }
        report_statement_not_basic(stmt.loc);
    }

    void check_return(const ast::Stmt& stmt) {
        std::uint32_t dst = method().ret_type;
        const bool dst_array = (dst & 0x20000000u) != 0;
        if (dst_array) dst &= ~0x20000000u;
        // B116b：语句型返回单独建模（标量形态已完整取证；数组返回未取证，
        // 保持旧保守放行）。
        if (!dst_array && dst == kTypeStatement) {
            check_statement_method_return(stmt);
            return;
        }
        // B104-R2：枚举库类型在标量返回里按整数型规约（与赋值/比较一致）；
        // 枚举数组返回未取证，保持旧保守放行。
        const bool dst_enum = is_enum_library_type(dst);
        if (dst_enum && dst_array) return;
        dst = normalized_check_code(dst);
        // C22-1：组件型声明返回默认不在旧兼容矩阵内；只有源表达式也可解析
        // 为组件型时才做精确相等比较（见下方 src_component）。
        const bool dst_component = is_component_type_code(options_, dst);
        if (!dst_component && !is_checkable_type_code(dst) &&
            !is_non_enum_library_type(dst)) {
            return;  // 未建模返回类型：放行
        }
        if (stmt.expr_a == 0) {
            // 组件型返回空白：无 ECL 证据，保持旧保守放行。
            if (dst_component) return;
            // B123：窗口/控件/菜单事件方法的返回类型来自事件签名（如逻辑
            // 型），不是源码显式声明的返回类型；ECL 接受事件方法的 `返回 ()`
            // 空白返回（舟山/上海完整工程 ECL rc=1 实测）。仅事件方法放行，
            // 普通逻辑型子程序的 `返回 ()` 仍报 10044。
            if (options_.event_method_tags &&
                options_.event_method_tags(method().tag)) {
                return;
            }
            // 显式 `返回 ()`：空白型只允许 void / 通用型。
            if ((dst == 0 && !dst_array) || dst == kTypeGeneric) return;
            report_type_mismatch(
                stmt.loc, "空白型",
                dst_array ? index_.display_name(
                                ValueType{dst, true, false, false},
                                options_)
                          : index_.type_name(dst));
            return;
        }
        // B123：字节码形态的 `返回 ()` 常带一个空字面量实参（expr_a != 0），
        // 不是上面的 expr_a==0 分支。事件方法的空白返回同样放行（返回类型
        // 来自事件签名）；普通方法继续走下面的 10044。
        if (options_.event_method_tags &&
            options_.event_method_tags(method().tag)) {
            const ast::Expr* empty_expr =
                ast::expr_at(program_, stmt.expr_a);
            if (empty_expr != nullptr &&
                empty_expr->kind == ast::ExprKind::Literal &&
                static_cast<ast::LitKind>(empty_expr->lit_kind) ==
                    ast::LitKind::Empty) {
                return;
            }
        }
        // 声明桩的合成 `Return Empty` 是保留派发签名的占位返回值，不是
        // 用户书写的空白型数据：结构/类/库类型等非数组返回类型一律放行。
        // 用户显式 `返回 ()` 既无内存标记、也不属于声明桩，仍走上面的
        // 10044 报错路径（见 is_synthetic_empty_return）。
        if (!dst_array &&
            is_synthetic_empty_return(program_, method(), stmt)) {
            return;
        }
        ValueType src = index_.infer(options_, stmt.expr_a);
        if (is_unknown(src.code)) return;  // 类型未知：保守放行
        if (src.void_call) {
            report_void_value(stmt.loc);
            return;
        }
        // B104-R2：枚举库类型按整数型规约（标量形态才有 ECL 证据）。
        const bool src_enum = is_enum_library_type(src.code);
        if (src_enum && src.array) return;  // 数组形态未取证：保守放行
        src.code = normalized_check_code(src.code);
        // B116：任一**非字面量数组**源返回到**标量**目标，ECL 一律报
        // “<元素类型> 数组”→“通用型”，与声明返回类型无关（tmp/b116
        // rlarr_*、carr_ret_*、garr_ret_*、ret_comp_from_garr 实测：
        // 字体数组/编辑框数组/通用型数组 → 字体/整数/编辑框 均为该文案）。
        // 必须先于组件/库类型判据，否则库数组/组件数组会被通配放行。
        if (src.array && !src.array_literal && !dst_array) {
            report_type_mismatch(
                stmt.loc, index_.display_name(src, options_), "通用型");
            return;
        }
        const bool src_component = is_component_type_code(options_, src.code);
        if (dst_component || src_component) {
            // 仅当两侧都可解析为支持库组件型时精确比较；一侧为组件型时按
            // B115 标量/库类型判据（组件↔内置标量/其它库=10044，←通用型
            // 接受），其余未取证组合保守放行。
            if (!(dst_component && src_component)) {
                const ValueType dst_type{dst, dst_array, false, false};
                report_component_scalar_mismatch(stmt.loc, src, dst_type,
                                                 dst_component);
                return;
            }
        } else if (!is_checkable_type_code(src.code) &&
                   src.code != kTypeStatement &&
                   !is_non_enum_library_type(src.code)) {
            return;
        }
        // B104-R2：非枚举库类型只对“↔ 文本型”（ECL 已证 10044）定案，
        // 其余组合保持旧保守放行。
        bool library_handled = false;
        if (library_pair_assignable(src, dst, dst_array, &library_handled)) {
            return;
        }
        if (!library_handled &&
            value_type_assignable(src, dst, dst_array, &index_)) {
            return;
        }
        const std::string target_name =
            dst_array ? index_.display_name(
                            ValueType{dst, true, false, false}, options_)
                      : (dst == 0
                             ? std::string("空白型")
                             : index_.display_name(
                                   ValueType{dst, false, false, false},
                                   options_));
        report_type_mismatch(stmt.loc,
                             index_.display_name(src, options_), target_name);
    }

    // 赋值类型检查（ECL 10044 / 10066）。
    // ECL 实测（2026-11-10）：
    //   i ＝ “a” / i ＝ 真 / s ＝ 1 / b(字节集) ＝ “a” / b ＝ 1 /
    //   p(结构) ＝ 1 / p ＝ 其它结构 / a(i 数组) ＝ 1 / i ＝ a /
    //   a(整数数组) ＝ b(双精度数组) -> 10044；
    //   i ＝ {1,2} / s ＝ {1,2} / 文本数组元素 ＝ {1,2} -> 10044（数组→标量）；
    //   b(字节集) ＝ {1,2}、a(整数数组) ＝ {1,2}、p ＝ {}、i ＝ 1.5、
    //   b(字节型) ＝ 300、通用型目标/源 -> 接受；
    //   i ＝ void 调用 -> 10066；
    //   不可达方法内不报；可达方法中返回之后的死代码仍检查。
    // 字面量数组 `{...}` 走下面的统一元素推断（10039 已单独检查）；非字面量
    // 表达式用 TypeIndex 推断后按同一矩阵比较。
    // ECL 1.2.5.7 实测（tmp/r-rest/proptest）：写只读属性（m_wState bit2）
    // 报 `错误(10090): “<类型>”的“<属性>”属性为只读属性，不能写入数据。`
    // 返回 true 表示已报告，后续类型检查跳过（ECL 只报第一条）。
    bool report_readonly_property(const ast::Stmt& stmt) {
        if (!options_.property_probe || stmt.expr_a == 0) return false;
        const ast::Expr* target = ast::expr_at(program_, stmt.expr_a);
        if (target == nullptr || target->kind != ast::ExprKind::Member) {
            return false;
        }
        const ast::Ref* ref = ast::ref_at(program_, target->ref);
        if (ref == nullptr) return false;
        const ValueType base = index_.infer(options_, target->expr_a);
        if (is_unknown(base.code) || base.array) return false;
        const std::string property_name =
            std::string(ast::string_at(program_, ref->name));
        if (property_name.empty()) return false;
        const PropertyProbeResult probe =
            options_.property_probe(base.code, property_name);
        if (!probe.readonly) return false;
        add_diagnostic("ECL_10090",
                       "错误(10090): “" + probe.type_name + "”的“" +
                           property_name +
                           "”属性为只读属性，不能写入数据。",
                       stmt.loc);
        return true;
    }

    // B111：字面量数组源 → 目标的类型判定（普通赋值与 `连续赋值` 共用）。
    // `value` 必须是 ExprKind::Array。ECL 1.2.5.7 对 `连续赋值 ({1,2}, v)`
    // 与 `v ＝ {1,2}` 报同一条 10044（tmp/b111 实测），因此两者共用本
    // 判定，保证 `check` 阶段与 codegen 的码/文案一致；codegen 对应分支
    // 保留为不可达路径的兜底。
    void check_literal_array_assignment(const ast::SourceLoc& loc,
                                        const ast::Expr* value,
                                        const ValueType& dst) {
        const bool dst_enum = is_enum_library_type(dst.code);
        const bool dst_component = is_component_type_code(options_, dst.code);
        // B104-R2：枚举库类型目标 ← 字面量数组未取证，保持旧保守放行。
        // B116：非枚举库类型/组件型目标（标量或数组）← 字面量数组已取证
        // 恒为 10044（tmp/b116 font_scalar_lit/larr_lit/larr_empty_lit/
        // comp_scalar_lit/carr_lit/carr_empty_lit：`字体＝{1,2}`、
        // `字体数组＝{}` 等）。变体型仍走下方 T21/T22h 专项判定。
        if (dst_enum) return;
        if (value->kids.begin + value->kids.count >
            program_.arena.expr_children.size()) {
            return;
        }
        if (value->kids.count == 0) {
            // Q2：空字面量数组 `{}` 静态定型为“整数型 数组”。可赋给
            // 字节集（数值字面量数组→字节集），不能赋给整数/文本等
            // 内置标量（ECL：`i＝{}`/`t＝{}` → 10044 整数型 数组→…；
            // `b＝{}` 成功）。结构/类/库类型等未实测目标保守放行。
            const ValueType src{kTypeInt, true, true, false, 1, true};
            if (value_type_assignable(src, dst.code, dst.array, &index_)) {
                return;
            }
            // 变体型（标量或数组）← `{}`：ECL 定型为“整数型 数组”，
            // 恒报 10044（`v ＝ {}`、`连续赋值 ({}, v)`、`va ＝ {}` 均实测
            // tmp/b111；此前标量变体型被漏报）。
            if (dst.code == kTypeVariant) {
                report_type_mismatch(
                    loc, index_.display_name(src, options_),
                    index_.display_name(dst, options_));
                return;
            }
            // B116：空 `{}` → 库类型/组件型目标（标量或数组）同样 10044
            // （larr_empty_lit/carr_empty_lit：`字体数组＝{}` 报“整数型
            // 数组→字体 数组”）。结构/类等未实测目标仍保守放行。
            if ((!dst.array && is_builtin_type_code(dst.code) &&
                 dst.code != kTypeGeneric) ||
                is_non_enum_library_type(dst.code) || dst_component) {
                report_type_mismatch(
                    loc, index_.display_name(src, options_),
                    index_.display_name(dst, options_));
            }
            return;
        }
        std::uint32_t unified = kReturnCheckUnknownType;
        for (std::uint32_t i = 0; i < value->kids.count; ++i) {
            const ast::ExprId element_id =
                program_.arena.expr_children[value->kids.begin + i];
            if (element_id == 0) continue;  // 省略元素（空白）不参与判定
            const ast::Expr* element = ast::expr_at(program_, element_id);
            if (element == nullptr) return;
            // B112：字面量常量（Literal/Const）与 txt 的 `#常量`
            // （RefExpr/RefKind::Constant）一样参与矩阵。此前只认 Literal，
            // `{#K}` 被当成“非常量元素”提前返回，漏报 ECL 10044（如
            // `连续赋值 ({#K}, v)`）。类型/数值折叠由下方 infer/fold 处理，
            // 两者都已支持常量引用。
            const bool literal_const =
                element->kind == ast::ExprKind::Literal &&
                is_constant_literal(
                    static_cast<ast::LitKind>(element->lit_kind));
            const bool constant_ref =
                element->kind == ast::ExprKind::RefExpr &&
                is_constant_array_element(program_, element);
            if (!literal_const && !constant_ref) {
                return;  // 非字面量/非 `#常量` 元素：ECL 报 10040，不在此判定
            }
            const ValueType type = index_.infer(options_, element_id);
            if (type.void_call || type.array || type.code == 0 ||
                is_unknown(type.code)) {
                return;  // 未知元素：保守放行
            }
            if (unified == kReturnCheckUnknownType) {
                unified = type.code;
                continue;
            }
            if (unified == type.code) continue;
            if (is_numeric_type_code(unified) &&
                is_numeric_type_code(type.code)) {
                unified = kTypeDouble;  // 数值型可混合，整体按数值数组
                continue;
            }
            return;  // 混合类型：10039 已由字面量数组检查报告
        }
        if (unified == kReturnCheckUnknownType) return;  // `b ＝ {}`：接受
        // B101：数值字面量数组按**值**分档（与 infer_expr 共用同一
        // 函数），使赋值诊断的显示名与锚点判据一致：`i＝{256}` 报
        // “整数型 数组”而不是“字节型 数组”。
        if (is_numeric_type_code(unified)) {
            if (const auto by_value = classify_numeric_literal_array(
                    program_, tables_, *value)) {
                unified = *by_value;
            }
        }
        const bool element_component =
            is_component_type_code(options_, unified);
        // B116：组件型目标（标量/数组）← 字面量数组恒 10044（comp_scalar_lit/
        // carr_lit：`编辑框＝{1,2}` → “字节型 数组→编辑框”）；库类型目标
        // 由下方 value_type_assignable 自然拒绝后报 10044。
        if (dst_component) {
            // fall through to value_type_assignable（数值/文本数组非组件）。
        } else if (element_component) {
            return;
        } else if (!is_checkable_type_code(unified)) {
            return;  // 未建模元素类型
        }
        const ValueType src{unified, true, true, false, 1};
        if (value_type_assignable(src, dst.code, dst.array, &index_)) return;
        report_type_mismatch(loc, index_.display_name(src, options_),
                             index_.display_name(dst, options_));
    }

    void check_assign(const ast::Stmt& stmt) {
        if (report_readonly_property(stmt)) return;
        if (stmt.expr_a == 0 || stmt.expr_b == 0) return;
        ValueType dst = index_.infer(options_, stmt.expr_a);
        if (is_unknown(dst.code) || dst.void_call) return;
        // B104-R2：枚举库类型在赋值中按整数型规约（标量形态才取证）；
        // 非枚举库类型只对“↔ 文本型”定案，其余组合保持旧保守放行。
        const bool dst_enum = is_enum_library_type(dst.code);
        // C22-1：组件型目标默认不在旧兼容矩阵内；只有源也可解析为组件型
        // 时才精确比较（见下方的 dst_component/src_component 门控）。
        const bool dst_component = is_component_type_code(options_, dst.code);
        // B118：语句型（条件语句型 0x80000008）标量目标单独建模（见下方
        // 10024 分支），不是“未建模目标类型”。
        const bool dst_statement = !dst.array && dst.code == kTypeStatement;
        if (!dst_component && !is_checkable_type_code(dst.code) &&
            !dst_enum && !is_non_enum_library_type(dst.code) &&
            !dst_statement) {
            return;  // 未建模目标类型
        }
        const ast::Expr* value = ast::expr_at(program_, stmt.expr_b);
        // B101 S2：`a(通用型) ＝ {1＋2}` / `{t}` 的 RHS 是含非常量成员的
        // 字面量数组——ECL 只报 `10040 未定义错误。`，不再叠加通用型目标
        // 的 10051（tmp/b101-static-probe §3.1）。10040 由 check_array
        // 负责（可达性同口径）。`{abc}` 一类未定义裸标识符已在文本行展开
        // 阶段按 ECL 报 42，不会走到这里。
        bool invalid_literal_array = false;
        if (value != nullptr && value->kind == ast::ExprKind::Array &&
            value->kids.begin + value->kids.count <=
                program_.arena.expr_children.size()) {
            for (std::uint32_t i = 0; i < value->kids.count; ++i) {
                const ast::ExprId element_id =
                    program_.arena.expr_children[value->kids.begin + i];
                if (element_id == 0) continue;
                if (!is_constant_array_element(
                        program_, ast::expr_at(program_, element_id))) {
                    invalid_literal_array = true;
                    break;
                }
            }
        }
        // ECL 1.2.5.7 实测（tmp/r9-generic/p8-generic-local）：通用型
        // 变量不能作为“赋值”目标，报 10051。通用型作为源/实参仍是通配。
        // B116：通用型**数组**目标同样 10051（tmp/b116 ga_same/ga_lit/
        // garr_to_*/garr_target_from_generic_scalar：`ga＝gb`、`ga＝{1,2}`、
        // `ga＝整数数组`、`ga＝通用型` 均 ECL 10051）。含非常量元素的
        // 字面量数组仍只报 10040（garr_lit_invalid 实测）。
        if (dst.code == kTypeGeneric && !invalid_literal_array) {
            add_diagnostic(
                kGenericValueRequiredCode,
                "错误(10051): “赋值”库命令的参数“被赋值的变量或变量数组”"
                "需要直接提供数组或非数组变量。",
                stmt.loc);
            return;
        }
        if (value == nullptr) return;

        if (value->kind == ast::ExprKind::Array) {
            check_literal_array_assignment(stmt.loc, value, dst);
            return;
        }

        ValueType src = index_.infer(options_, stmt.expr_b);
        if (is_unknown(src.code)) return;  // 类型未知：保守放行
        if (src.void_call) {
            report_void_value(stmt.loc);
            return;
        }
        // B104-R2：枚举库类型按整数型规约后参与赋值矩阵（文本→整数型）。
        dst.code = normalized_check_code(dst.code);
        src.code = normalized_check_code(src.code);
        // B118：语句型（条件语句型 0x80000008）标量目标只接受系统基本类型
        // 标量。ECL 1.2.5.7 逐形态实测（tmp/b118 矩阵 a_stmt_from_*）：
        //   接受：字节/短整数/整数/长整数/小数/双精度/逻辑/日期/文本/字节集/
        //         子程序指针/通用型/语句型（系统基本类型标量）；
        //   10024：变体型/非枚举库类型（字体等）/结构/类/数组变量。
        // 该规则必须先于组件/库类型判据，否则字体会落到 10044 而非 10024。
        if (dst_statement) {
            const bool basic =
                !src.array && !src.array_literal &&
                (is_builtin_type_code(src.code) ||
                 is_numeric_type_code(src.code) ||
                 src.code == kTypeStatement);
            if (!basic) {
                add_diagnostic(
                    "ECL_10024",
                    "错误(10024): 子语句参数未返回数据或返回了非系统基本"
                    "类型或数组型数据。",
                    stmt.loc);
            }
            return;
        }
        // 类型码 0 不再作为“空白表达式”放行：声明类型码 0 已在 infer 中按
        // ECL 规则折算为整数型；省略实参由 CallChecker 的 arg_id==0 路径
        // 处理，不会进入赋值源。
        const bool src_component = is_component_type_code(options_, src.code);
        if (dst_component || src_component) {
            // 仅当两侧都可解析为支持库组件型时精确比较；一侧为组件型时按
            // B115 标量/库类型判据（覆盖 B104-R2 文本、B107 变体型，
            // 以及内置数值/逻辑/日期/字节集/子程序指针与其它库类型）。
            if (!(dst_component && src_component)) {
                report_component_scalar_mismatch(stmt.loc, src, dst,
                                                 dst_component);
                return;
            }
        } else if (!is_checkable_type_code(src.code) &&
                   src.code != kTypeStatement &&
                   !is_non_enum_library_type(src.code) &&
                   !(dst.code == kTypeVariant && !dst.array && !src.array &&
                     src.code == kTypeGeneric)) {
            return;  // 未建模源类型
        }
        // B116：通用型**数组**源 → 内置标量（非变体型/非数组）ECL 接受
        // （tmp/b116 garr_scalar_from/garr_to_bool/date/double/subptr/text：
        // `i＝ga`/`t＝ga`/`b＝ga` 等均编译成功）。反向（内置/库/组件数组
        // ←通用型数组）与库类型/变体型目标仍拒绝（见下）。
        if (src.code == kTypeGeneric && src.array && !dst.array &&
            dst.code != kTypeVariant && dst.code != kTypeGeneric &&
            is_builtin_type_code(dst.code)) {
            return;
        }
        // B104-T10：变体型目标的赋值类型检查。ECL 1.2.5.7 补探针实测
        // （tmp/t9/logs/assign_int.log / assign_text.log，变量源）：
        //   `v(变体型) ＝ 整数` → 10044 不能将“整数型”数据转换到“变体型”。
        //   `v(变体型) ＝ 文本` → 10044 不能将“文本型”数据转换到“变体型”。
        // 注意这不是交换级结论：`强制交换变量(变体型, 整数)` ECL 接受
        // （见 bind_check.cpp 的 669/670 判据）。通用型源由 B107 探针补证：
        //   `v ＝ a`（a 为通用型）→ 10044 不能将“通用型”数据转换到“变体型”
        //   （tmp/b107-variant/all_src，ECL 与 ecxx 现均拒绝）；变体型↔
        //   非枚举库类型（对象/字体/数据源）由 library_pair_assignable 定案。
        if (dst.code == kTypeVariant && !dst.array && !src.array &&
            (src.code == kTypeInt || src.code == kTypeText ||
             src.code == kTypeGeneric)) {
            report_type_mismatch(stmt.loc, index_.display_name(src, options_),
                                 index_.display_name(dst, options_));
            return;
        }
        // T21：变体型数组整体赋值只能与“变体型 数组”互换（ECL pF/pG/
        // pL/pM/pN 实测均报 10044）：变体型数组 ←/→ 其它元素类型数组、
        // 变体型标量、以及数组/标量不匹配一律拒绝。通用型仍按通配放行。
        {
            const bool dst_variant = dst.code == kTypeVariant;
            const bool src_variant = src.code == kTypeVariant;
            const bool same_variant_array =
                dst_variant && src_variant && dst.array == src.array;
            if ((dst.array || src.array) && (dst_variant || src_variant) &&
                !same_variant_array && dst.code != kTypeGeneric &&
                src.code != kTypeGeneric) {
                report_type_mismatch(
                    stmt.loc, index_.display_name(src, options_),
                    index_.display_name(
                        ValueType{dst.code, dst.array, false, false},
                        options_));
                return;
            }
        }
        // B104-R2：非枚举库类型只对“↔ 文本型”（ECL 已证 10044）定案，
        // 其余组合保持旧保守放行。
        bool library_handled = false;
        if (library_pair_assignable(src, dst.code, dst.array,
                                    &library_handled)) {
            return;
        }
        if (!library_handled &&
            value_type_assignable(src, dst.code, dst.array, &index_)) {
            return;
        }
        if (std::getenv("ECXX_DEBUG_10044") != nullptr) {
            const auto dump_side = [&](ast::ExprId id, const char* who) {
                const ast::Expr* e = ast::expr_at(program_, id);
                std::fprintf(stderr, "    %s kind=%d", who,
                             e == nullptr ? -1 : static_cast<int>(e->kind));
                if (e == nullptr || e->kind != ast::ExprKind::RefExpr) {
                    std::fprintf(stderr, "\n");
                    return;
                }
                const ast::Ref* r = ast::ref_at(program_, e->ref);
                if (r == nullptr) {
                    std::fprintf(stderr, " ref=null\n");
                    return;
                }
                std::string name;
                if (r->name != 0) {
                    name = std::string(ast::string_at(program_, r->name));
                }
                std::fprintf(stderr, " ref.kind=%d tag=0x%08X name=\"%s\"",
                             static_cast<int>(r->kind), r->tag, name.c_str());
                const auto found = tables_.var_by_tag.find(r->tag);
                if (found != tables_.var_by_tag.end()) {
                    const ast::VarDecl& var = program_.vars[found->second];
                    std::fprintf(stderr,
                                 " var.type=0x%08X dims=%u flags=0x%X",
                                 var.type, var.dims, var.flags);
                }
                std::fprintf(stderr, "\n");
            };
            dump_side(stmt.expr_a, "lhs");
            dump_side(stmt.expr_b, "rhs");
        }
        report_type_mismatch(stmt.loc, index_.display_name(src, options_),
                             index_.display_name(dst, options_));
    }

    // B111b：源与目标是否为同一**整变量**（局部/参数/程序集/全局，含数组
    // 变量）。ECL 1.2.5.7 实测（tmp/b111/probes）：`连续赋值(i,i)` / `(t,t)` /
    // `(bin,bin)` / `(ia,ia)` / `(va,va)` 均报 10092；但成员 `(s.x,s.x)` 与
    // 数组元素 `(a[1],a[1])` 接受——只比较 RefExpr/Variable 整链。
    bool is_same_whole_variable(ast::ExprId source, ast::ExprId target) const {
        if (source == 0 || target == 0) return false;
        const ast::Expr* source_expr = ast::expr_at(program_, source);
        const ast::Expr* target_expr = ast::expr_at(program_, target);
        if (source_expr == nullptr || target_expr == nullptr) return false;
        if (source_expr->kind != ast::ExprKind::RefExpr ||
            target_expr->kind != ast::ExprKind::RefExpr) {
            return false;
        }
        const ast::Ref* source_ref =
            ast::ref_at(program_, source_expr->ref);
        const ast::Ref* target_ref =
            ast::ref_at(program_, target_expr->ref);
        if (source_ref == nullptr || target_ref == nullptr) return false;
        if (source_ref->kind != ast::RefKind::Variable ||
            target_ref->kind != ast::RefKind::Variable) {
            return false;
        }
        return source_ref->tag != 0 && source_ref->tag == target_ref->tag &&
               source_ref->lib == target_ref->lib;
    }

    // B111b：`连续赋值` 非字面量源（标量/数组变量/调用返回值）→ 单个目标的
    // 赋值类型矩阵，与 check_assign 共用同一兼容规则。ECL 1.2.5.7 实测
    // （tmp/b111/probes）：数值族互转、同类标量、同类数组接受；变体型只与变体型
    // 同数组性互换；通用型源→标量通配、→数组 10044、→变体型 10044；其余
    // 跨类型一律 10044。报告后调用方停止（ECL 只报第一条）。
    void check_chain_type_pair(const ast::SourceLoc& loc,
                               const ValueType& src_in,
                               const ValueType& dst_in) {
        if (is_unknown(src_in.code) || is_unknown(dst_in.code) ||
            src_in.void_call || dst_in.void_call) {
            return;
        }
        ValueType src = src_in;
        ValueType dst = dst_in;
        // 枚举库类型按整数型规约（与 check_assign/check_return 一致）；
        // 提前到组件/库类型判据之前，使组件↔枚举按“整数型”诊断。
        src.code = normalized_check_code(src.code);
        dst.code = normalized_check_code(dst.code);
        // B118：语句型（条件语句型）标量目标同赋值矩阵——只接受系统基本
        // 类型标量；变体型/库类型/结构/类/数组变量 → 10024
        // （tmp/b118 matrix c_stmt_from_variant 实测）。先于组件/库判据。
        if (!dst.array && dst.code == kTypeStatement) {
            const bool basic =
                !src.array && !src.array_literal &&
                (is_builtin_type_code(src.code) ||
                 is_numeric_type_code(src.code) ||
                 src.code == kTypeStatement);
            if (!basic) {
                add_diagnostic(
                    "ECL_10024",
                    "错误(10024): 子语句参数未返回数据或返回了非系统基本"
                    "类型或数组型数据。",
                    loc);
            }
            return;
        }
        const bool dst_component = is_component_type_code(options_, dst.code);
        const bool src_component = is_component_type_code(options_, src.code);
        if (dst_component || src_component) {
            if (!(dst_component && src_component)) {
                // 一侧组件型：按 B115 标量/库类型判据（组件↔内置标量/
                // 其它库=10044，←通用型接受）。
                report_component_scalar_mismatch(loc, src, dst, dst_component);
                return;
            }
        } else if (!is_checkable_type_code(src.code) &&
                   src.code != kTypeStatement &&
                   !is_non_enum_library_type(src.code)) {
            return;  // 未建模源类型：保守放行
        }
        // B116：通用型**数组**源 → 内置标量（非变体型/非数组）ECL 接受
        // （tmp/b116 chain_src_garr_to_scalar：`连续赋值(ga, i)` 成功）。
        if (src.code == kTypeGeneric && src.array && !dst.array &&
            dst.code != kTypeVariant && dst.code != kTypeGeneric &&
            is_builtin_type_code(dst.code)) {
            return;
        }
        // 通用型源 → 变体型目标（标量/数组）ECL 恒 10044（B107/B111b）。
        // value_type_assignable 的“通用型通配”会把该对放行，必须先拦截。
        if (src.code == kTypeGeneric && dst.code == kTypeVariant) {
            report_type_mismatch(loc, index_.display_name(src, options_),
                                 index_.display_name(dst, options_));
            return;
        }
        bool library_handled = false;
        if (library_pair_assignable(src, dst.code, dst.array,
                                    &library_handled)) {
            return;
        }
        if (!library_handled &&
            value_type_assignable(src, dst.code, dst.array, &index_)) {
            return;
        }
        report_type_mismatch(loc, index_.display_name(src, options_),
                             index_.display_name(dst, options_));
    }

    // B111/B111b：`连续赋值`（StmtKind::AssignChain）逐目标检查。
    //   - 源是**字面量数组**：按普通赋值的字面量数组矩阵（10044），并先拒
    //     通用型目标（10051）；含非常量元素时只报 10040（check_array）。
    //   - 源是**非字面量**（标量/数组变量/调用返回值）：按赋值兼容矩阵，
    //     通用型目标 10051、源==目标整变量 10092、其余 10044。
    // ECL 1.2.5.7 实测（tmp/b111、tmp/b111/probes）：一次只报第一条错误，按目标
    // 顺序在类型检查前先做通用型/自赋值判定。此前 bind 只看字面量数组，
    // 标量源、10092、10051 只在 codegen 报或漏报；codegen 分支保留兜底。
    void check_assign_chain(const ast::Stmt& stmt) {
        if (stmt.expr_a == 0 || stmt.kids.count == 0) return;
        const ast::Expr* value = ast::expr_at(program_, stmt.expr_a);
        if (value == nullptr) return;
        if (stmt.kids.begin + stmt.kids.count >
            program_.arena.expr_children.size()) {
            return;
        }
        const bool source_is_array_literal =
            value->kind == ast::ExprKind::Array;
        // 字面量数组含非常量元素：ECL 只报 10040（check_array 负责），
        // 不叠加通用型目标的 10051（B110/B111b `{i,j}, g` 实测）。
        bool invalid_literal_array = false;
        if (source_is_array_literal &&
            value->kids.begin + value->kids.count <=
                program_.arena.expr_children.size()) {
            for (std::uint32_t i = 0; i < value->kids.count; ++i) {
                const ast::ExprId element_id =
                    program_.arena.expr_children[value->kids.begin + i];
                if (element_id == 0) continue;  // 省略元素（空白）
                if (!is_constant_array_element(
                        program_, ast::expr_at(program_, element_id))) {
                    invalid_literal_array = true;
                    break;
                }
            }
        }
        // 非字面量源类型循环外只推断一次；无返回值源未取证，保守放行。
        ValueType src{};
        bool src_known = false;
        if (!source_is_array_literal) {
            src = index_.infer(options_, stmt.expr_a);
            if (src.void_call) return;
            src_known = !is_unknown(src.code);
        }
        for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
            const ast::ExprId target_id =
                program_.arena.expr_children[stmt.kids.begin + i];
            if (target_id == 0) continue;
            const ValueType dst = index_.infer(options_, target_id);
            if (is_unknown(dst.code) || dst.void_call) continue;
            const bool dst_component =
                is_component_type_code(options_, dst.code);
            if (!dst_component && !is_checkable_type_code(dst.code) &&
                !is_enum_library_type(dst.code) &&
                !is_non_enum_library_type(dst.code) &&
                !(!dst.array && dst.code == kTypeStatement)) {
                continue;  // 未建模目标类型：保守放行
            }
            // 通用型目标（标量/数组、含通用型数组元素）→ 10051。
            if (dst.code == kTypeGeneric && !invalid_literal_array) {
                add_diagnostic(
                    kGenericValueRequiredCode,
                    "错误(10051): “连续赋值”库命令的参数“被赋值的变量或"
                    "变量数组”需要直接提供数组或非数组变量。",
                    stmt.loc);
                return;
            }
            // 源==同一整变量 → 10092（成员/数组元素不判定）。
            if (is_same_whole_variable(stmt.expr_a, target_id)) {
                add_diagnostic("ECL_10092",
                               "错误(10092): 不能将变量自身赋值给自身。",
                               stmt.loc);
                return;
            }
            if (source_is_array_literal) {
                const std::size_t errors_before = result_.stats.errors;
                check_literal_array_assignment(stmt.loc, value, dst);
                if (result_.stats.errors != errors_before) return;
                continue;
            }
            if (!src_known) continue;
            const std::size_t errors_before = result_.stats.errors;
            check_chain_type_pair(stmt.loc, src, dst);
            if (result_.stats.errors != errors_before) return;
        }
    }

    const ast::Program& program_;
    const TypeIndex& index_;
    const Tables& tables_;                     // 常量折叠（选择器）
    const ReturnCheckOptions& options_;        // 类型检查（按方法作用域）
    const ReturnCheckOptions& array_options_;  // 字面量数组（全局作用域）
    BindResult& result_;
    const std::vector<std::uint8_t>* reachable_ = nullptr;
    std::vector<BindDiagnostic>& array_diags_;
    std::size_t& array_errors_;
    // B100 Q2：常量 TAG → 声明（构造时一次建立）。
    std::unordered_map<std::uint32_t, const ast::ConstDecl*> const_decl_by_tag_;
    std::uint32_t method_index_ = 0;
    bool type_enabled_ = false;
    bool method_reachable_ = true;
    // `＋` 布尔自增形态（`b ＝ b ＋ 1`）判定用的当前赋值目标。
    // Assign 语句 enter 时设置、leave 时复位；嵌套语句只可能出现在
    // 其自己的 enter/leave 区间内，单层状态足够。
    bool has_assign_target_ = false;
    std::uint32_t assign_target_code_ = 0;
    std::uint32_t assign_target_tag_ = 0;
    // 每个 Array 表达式一层：1 = 其外层已报 10040，不再遍历报告。
    std::vector<std::uint8_t> suppress_stack_;
};

// 可达方法集合（B100 R6 Q1）。根与 ECL“需要编译的子程序”一致：
//   1. 精确名 `_启动子程序`（不存在时没有启动根：不回退方法 0，也不把
//      `启动子程序` 当根——ECL 对这类工程不检查任何方法体）；
//   2. extra_roots（DLL 公开导出方法等显式根）；
//   3. 可达方法中静态 `载入 (窗口X)` 引用的窗口 X 的 0x0A/form 事件方法
//      （options.window_event_methods）。事件方法按普通可达方法继续传播，
//      事件里再 `载入` 另一窗口会迭代到不动点。
// 普通公开/私有/类方法（无调用点）与未载入窗口的事件方法都不是根。
std::vector<std::uint8_t> reachable_methods(const ast::Program& program,
                                            const Tables& tables,
                                            const ReturnCheckOptions& options) {
    std::vector<std::uint8_t> reachable(program.methods.size(), 0);
    if (program.methods.empty()) return reachable;

    std::vector<std::uint32_t> queue;
    queue.reserve(program.methods.size());
    const auto push = [&](std::uint32_t index) {
        if (index >= reachable.size()) return;
        if (reachable[index] != 0) return;
        reachable[index] = 1;
        queue.push_back(index);
    };

    // 精确名匹配：`启动子程序`（无下划线）不是 ECL 的编译根。
    bool has_entry_sub = false;
    for (std::uint32_t i = 0; i < program.methods.size(); ++i) {
        if (ast::string_at(program, program.methods[i].name) ==
            "_启动子程序") {
            push(i);
            has_entry_sub = true;
            break;
        }
    }
    for (const std::uint32_t index : options.extra_roots) push(index);

    MethodRefCollector collector(program);
    std::vector<std::uint32_t> called;
    std::vector<LoadWindowRef> load_windows;
    const auto push_method_tag = [&](std::uint32_t tag) {
        const auto found_method = tables.method_by_tag.find(tag);
        if (found_method == tables.method_by_tag.end()) return;
        push(found_method->second);
    };
    // 窗口程序入口：没有 `_启动子程序` 时，唯一的 `_启动窗口` 由系统
    // 自动载入（与 CLI 入口规则二选一一致），其绑定的事件方法（窗口/控件
    // 事件）是编译根，再沿调用图传播。ECL 对这类事件方法体同样做赋值/
    // 返回/实参类型检查（1.e 实测：事件调用子程序内 `子程序指针 ＝ 0`
    // 报 10044）。有 `_启动子程序` 时窗口不自动载入，仍只认可达 `载入`。
    if (!has_entry_sub && options.window_event_methods) {
        for (const std::uint32_t tag :
             options.window_event_methods(0, "_启动窗口")) {
            push_method_tag(tag);
        }
    }
    while (!queue.empty()) {
        const std::uint32_t index = queue.back();
        queue.pop_back();
        collector.collect(program.methods[index].body, called, load_windows);
        for (const std::uint32_t tag : called) push_method_tag(tag);
        if (!options.window_event_methods) continue;
        for (const LoadWindowRef& window : load_windows) {
            const std::string_view name =
                window.name != 0 ? ast::string_at(program, window.name)
                                 : std::string_view{};
            for (const std::uint32_t tag :
                 options.window_event_methods(window.tag, name)) {
                push_method_tag(tag);
            }
        }
    }
    return reachable;
}

// ---------- 声明桩合成返回值识别（C10-1） ----------
//
// bind 给 0x0D 外部易包声明桩补的默认返回是 `Return Empty`
// （module_import.cpp append_default_return）。它不是用户书写的空白型数据，
// 返回值类型检查必须对结构/类/库类型放行；用户显式 `返回 ()` 仍报 10044。
// 两种形态：
//   1. 进程内合成：append_default_return 给 Stmt::u8a 置
//      ast::kStmtSyntheticReturn（不序列化）；
//   2. `.e` 已序列化：t2e/rebuild-e 把导入结果写回后，标记丢失，只剩
//      “方法体只有一条 Return Empty”。仅当方法本身是声明桩时认账：
//      声明位 0x80，或所属程序集是模块隐藏程序集 `__ecmod*`（用户不可
//      命名、link_plan 同样按内部程序集处理）。用户方法两者都不是。
bool is_declaration_stub_method(const ast::Program& program,
                                const ast::Method& method) {
    if ((method.attr & 0x80u) != 0) return true;
    for (const ast::Assembly& assembly : program.assemblies) {
        if (assembly.tag != method.owner) continue;
        const std::string_view name =
            ast::string_at(program, assembly.name);
        return name.rfind("__ecmod", 0) == 0;
    }
    return false;
}

bool is_synthetic_empty_return(const ast::Program& program,
                               const ast::Method& method,
                               const ast::Stmt& stmt) {
    if (stmt.expr_a == 0) return false;
    const ast::Expr* expr = ast::expr_at(program, stmt.expr_a);
    if (expr == nullptr || expr->kind != ast::ExprKind::Literal ||
        static_cast<ast::LitKind>(expr->lit_kind) != ast::LitKind::Empty) {
        return false;
    }
    if ((stmt.u8a & ast::kStmtSyntheticReturn) != 0) return true;
    // 无内存标记：只接受“声明桩唯一语句”这一序列化形态。
    if (!is_declaration_stub_method(program, method)) return false;
    const ast::Stmt* body = ast::stmt_at(program, method.body);
    if (body == nullptr || body->kind != ast::StmtKind::Block ||
        body->kids.count != 1) {
        return false;
    }
    const std::size_t index = body->kids.begin;
    if (index >= program.arena.stmt_children.size()) return false;
    const ast::StmtId only = program.arena.stmt_children[index];
    return only != 0 && ast::stmt_at(program, only) == &stmt;
}

// ---------- 检查器 ----------

// 可达方法内的数据位置类型检查（赋值 / 返回表达式）。
// 与完备性检查分开：ECL 对“返回之后的死代码”也做类型检查（实测
// `返回 (0)` 后又写 `返回 (“a”)` 报 10044），所以这里用 RecursiveVisitor
// 遍历整个方法体，不因终止语句提前停止。
//
// 规则来源（ECL 1.2.5.7 实测，2026-11-10 探针 tmp/assigncheck-probe-*）：
//   - 赋值与返回共用同一兼容矩阵（§3.1）；
//   - 数组目标/数组源按元素类型比较；数值字面量数组可作字节集或数值数组；
//   - 返回位置：非字面量数组（数组变量）→ 标量目标时 ECL 报告目标为
//     “通用型”（与声明返回类型无关，含 void/通用型/结构/类）；
//   - 无返回值调用作数据 → 10066；
//   - 不可达方法不检查（ECL 可达性门控）。

// 完备性（10022）只看控制流；类型检查由 MethodBodyChecker 负责。
class ReturnChecker {
public:
    ReturnChecker(const ast::Program& program, std::uint32_t method_index)
        : program_(program), method_index_(method_index) {}

    bool run() { return check_stmt(program_.methods[method_index_].body); }

private:
    const ast::Program& program_;
    std::uint32_t method_index_;

    bool check_range(ast::Range range) {
        const auto& children = program_.arena.stmt_children;
        if (range.count == 0 || range.begin >= children.size()) return false;
        const std::uint64_t end =
            static_cast<std::uint64_t>(range.begin) + range.count;
        const std::size_t stop = static_cast<std::size_t>(
            std::min<std::uint64_t>(end, children.size()));
        for (std::size_t i = range.begin; i < stop; ++i) {
            if (check_stmt(children[i])) return true;  // 其后语句不可达
        }
        return false;
    }

    bool check_stmt(ast::StmtId id) {
        const ast::Stmt* stmt = ast::stmt_at(program_, id);
        if (stmt == nullptr) return false;
        switch (stmt->kind) {
            case ast::StmtKind::Block:
                return check_range(stmt->kids);
            case ast::StmtKind::Return:
                return true;  // 类型检查由 MethodBodyChecker 负责
            case ast::StmtKind::Assign:
                return false;
            case ast::StmtKind::If: {
                const bool then_returns = check_range(stmt->kids2);
                const bool else_returns = check_range(stmt->kids3);
                const bool has_else = stmt->aux != ast::kNoOffset;
                return has_else && then_returns && else_returns;
            }
            case ast::StmtKind::IfTrue:
                (void)check_range(stmt->kids2);
                return false;  // 无 else 保证
            case ast::StmtKind::Judge: {
                const bool head_returns = check_range(stmt->kids3);
                bool has_default = false;
                bool all_return = true;
                const auto& cases = program_.arena.cases;
                if (stmt->kids2.count != 0 && stmt->kids2.begin < cases.size()) {
                    const std::uint64_t end =
                        static_cast<std::uint64_t>(stmt->kids2.begin) +
                        stmt->kids2.count;
                    const std::size_t stop = static_cast<std::size_t>(
                        std::min<std::uint64_t>(end, cases.size()));
                    for (std::size_t i = stmt->kids2.begin; i < stop; ++i) {
                        if (cases[i].is_default != 0) has_default = true;
                        if (!check_range(cases[i].body)) all_return = false;
                    }
                }
                return has_default && head_returns && all_return;
            }
            case ast::StmtKind::Loop:
                (void)check_range(stmt->kids2);  // 循环体可达，但不保证返回
                return false;
            default:
                return false;
        }
    }
};

}  // namespace

// ---------- 可达性（公开：调用检查与返回检查共用） ----------

// 10022（返回值完备性）只看“被编译的调用/取址点”：可达方法体里的用户
// 方法调用与 `&方法` 目标（B100 R6 Q1 实测——ECL 对**被调用**的方法报
// 10022，对仅由 `载入` 窗口事件根进入、没有任何调用点的事件方法不报）。
class CalledMethodCollector : public ast::RecursiveVisitor {
public:
    explicit CalledMethodCollector(const ast::Program& program)
        : ast::RecursiveVisitor(program) {}

    void collect(ast::StmtId body, std::vector<std::uint32_t>& tags) {
        tags_.clear();
        reset();
        visit_stmt(body);
        tags.swap(tags_);
    }

protected:
    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        note(stmt.ref);
    }

    void enter_expr(ast::ExprId, const ast::Expr& expr) override {
        note(expr.ref);
    }

private:
    void note(ast::RefId id) {
        const ast::Ref* ref = ast::ref_at(program(), id);
        if (ref == nullptr || ref->bound == 0 || ref->tag == 0) return;
        if (ref->kind != ast::RefKind::Method &&
            ref->kind != ast::RefKind::SubPtr) {
            return;
        }
        tags_.push_back(ref->tag);
    }

    std::vector<std::uint32_t> tags_;
};

std::vector<std::uint8_t> compute_reachable_methods(
    const ast::Program& program, const ReturnCheckOptions& options) {
    if (program.methods.empty()) return {};
    if (options.check_unreachable) {
        return std::vector<std::uint8_t>(program.methods.size(), 1);
    }
    // 可达性 BFS 只用 method_by_tag：不构建方法级变量索引。
    const Tables tables = build_tables(program, false);
    return reachable_methods(program, tables, options);
}

// ---------- 类型兼容（10044 / ARG_TYPE_MISMATCH） ----------

bool value_type_assignable(const ValueType& src, std::uint32_t dst_code,
                           bool dst_array, const TypeIndex* index) {
    if (is_unknown(src.code) || is_unknown(dst_code)) return true;
    if (src.void_call) return false;  // 调用方应优先报 10066
    if (src.code == 0 && !src.array) return dst_code == 0 && !dst_array;
    if (src.array || dst_array) {
        if (src.array && !dst_array) {
            if (!src.array_literal) return false;
            // ECL 实测：数值字面量数组在字节集/通用型位置按字节集处理。
            if (is_numeric_type_code(src.code) &&
                (dst_code == kTypeBinary || dst_code == kTypeGeneric)) {
                return true;
            }
            return false;
        }
        if (!src.array && dst_array) return false;
        // 通用型数组（库元数据 ALL + RECEIVE_VAR_ARRAY）接受任意元素类型；
        // 标量通用型仍拒绝数组（见上面 src.array && !dst_array 分支）。
        if (dst_code == kTypeGeneric) return true;
        if (src.array_literal) {
            // ECL：数值字面量数组可赋给任意数值元素类型的数组。
            if (is_numeric_type_code(src.code) &&
                is_numeric_type_code(dst_code)) {
                return true;
            }
            return src.code == dst_code ||
                   (index != nullptr &&
                    index->class_compatible(src.code, dst_code));
        }
        // 命名数组按元素类型判定；ECL 实测类数组按继承协变
        //（子类数组 → 父类数组允许，反向 10044）。
        return src.code == dst_code ||
               (index != nullptr &&
                index->class_compatible(src.code, dst_code));
    }
    if (dst_code == kTypeGeneric) return true;  // 通用型双向通配
    if (src.code == kTypeGeneric) return true;
    // 批 3i：ECL 实测变体型只与变体型互赋；`文本=变体型`/`变体型=整数`
    // 报 10044（probe-varconv / probe-varsem）。通用型通配在上方已放行。
    if (src.code == kTypeVariant || dst_code == kTypeVariant) {
        return src.code == dst_code;
    }
    if (dst_code == 0) return false;
    if (is_numeric_type_code(src.code) && is_numeric_type_code(dst_code)) {
        return true;  // 六种数值型任意互转
    }
    // ECL 实测：类继承兼容（子→父允许，父→子/兄弟拒绝）。
    return src.code == dst_code ||
           (index != nullptr && index->class_compatible(src.code, dst_code));
}

bool value_type_compatible(const ValueType& src, const ValueType& dst,
                           const TypeIndex* index) {
    if (dst.void_call) return src.void_call;
    return value_type_assignable(src, dst.code, dst.array, index);
}

// ---------- TypeIndex（表达式类型索引） ----------

struct TypeIndex::Impl {
    using AliasMap = std::unordered_map<std::uint32_t, std::uint32_t>;

    // shared_tables 非空时直接复用调用方（check_returns）已构建的符号表；
    // TypeIndex 自身不使用 method_var_by_tag，自建时跳过该索引（P5）。
    explicit Impl(const ast::Program& p, const AliasMap* a,
                  const Tables* shared_tables = nullptr)
        : program(&p),
          owned_tables(shared_tables == nullptr
                           ? std::make_unique<Tables>(build_tables(p, false))
                           : nullptr),
          tables(shared_tables != nullptr ? *shared_tables : *owned_tables),
          aliases(a) {}

    const ast::Program* program = nullptr;
    std::unique_ptr<Tables> owned_tables;
    const Tables& tables;
    const AliasMap* aliases = nullptr;
};

// P5：check_returns 已为同一个 program 构建了 Tables，这里把引用交给
// TypeIndex，避免一次重复建表（var_by_tag 等为 19k 变量/3.5k 方法规模）。
struct TypeIndex::SharedTables {
    static TypeIndex make(
        const ast::Program& program,
        const std::unordered_map<std::uint32_t, std::uint32_t>* aliases,
        const Tables* tables) {
        return TypeIndex(
            std::make_unique<TypeIndex::Impl>(program, aliases, tables));
    }
};

TypeIndex::TypeIndex(const ast::Program& program,
                     const std::unordered_map<std::uint32_t,
                                              std::uint32_t>* type_aliases)
    : impl_(std::make_unique<Impl>(program, type_aliases)) {}

TypeIndex::TypeIndex(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

TypeIndex::~TypeIndex() = default;
TypeIndex::TypeIndex(TypeIndex&&) noexcept = default;
TypeIndex& TypeIndex::operator=(TypeIndex&&) noexcept = default;

ValueType TypeIndex::infer(const ReturnCheckOptions& options,
                           ast::ExprId id) const {
    return infer_expr(*impl_->program, impl_->tables, options, id, 0);
}

std::uint32_t TypeIndex::variable_type(
    std::uint32_t tag,
    const std::unordered_map<std::uint32_t, std::uint32_t>* method_scope) const {
    std::uint32_t index = UINT32_MAX;
    if (method_scope != nullptr) {
        const auto scoped = method_scope->find(tag);
        if (scoped != method_scope->end()) index = scoped->second;
    }
    if (index == UINT32_MAX) {
        const auto found = impl_->tables.var_by_tag.find(tag);
        if (found == impl_->tables.var_by_tag.end()) {
            return kReturnCheckUnknownType;
        }
        index = found->second;
    }
    if (index >= impl_->program->vars.size()) return kReturnCheckUnknownType;
    return impl_->program->vars[index].type;
}

bool TypeIndex::variable_is_array(
    std::uint32_t tag,
    const std::unordered_map<std::uint32_t, std::uint32_t>* method_scope) const {
    std::uint32_t index = UINT32_MAX;
    if (method_scope != nullptr) {
        const auto scoped = method_scope->find(tag);
        if (scoped != method_scope->end()) index = scoped->second;
    }
    if (index == UINT32_MAX) {
        const auto found = impl_->tables.var_by_tag.find(tag);
        if (found == impl_->tables.var_by_tag.end()) return false;
        index = found->second;
    }
    if (index >= impl_->program->vars.size()) return false;
    const ast::VarDecl& var = impl_->program->vars[index];
    return var.dims > 0 || (var.flags & 8u) != 0;
}

bool TypeIndex::class_compatible(std::uint32_t src,
                                 std::uint32_t dst) const {
    if (src == 0 || dst == 0) return src == dst;
    // 类型码可能是绑定前的旧程序集 TAG（txt 类 0x49 → 绑定后 0x09）。
    const auto resolve = [this](std::uint32_t code) {
        if (impl_->aliases != nullptr) {
            const auto alias = impl_->aliases->find(code);
            if (alias != impl_->aliases->end()) return alias->second;
        }
        return code;
    };
    src = resolve(src);
    dst = resolve(dst);
    if (src == dst) return true;
    const Tables& tables = impl_->tables;
    const auto& assemblies = impl_->program->assemblies;
    const auto src_found = tables.assembly_by_tag.find(src);
    const auto dst_found = tables.assembly_by_tag.find(dst);
    constexpr std::uint32_t kClassSpace = 0x49000000u;
    const bool src_class_space = (src & 0xFF000000u) == kClassSpace;
    const bool dst_class_space = (dst & 0xFF000000u) == kClassSpace;
    const bool src_known = src_found != tables.assembly_by_tag.end();
    const bool dst_known = dst_found != tables.assembly_by_tag.end();
    if (!src_known && !dst_known) return false;  // 结构/库类型等：精确相等
    if (!src_known || !dst_known) {
        // 无法解析的类码（txt check 路径 0x49 码 vs 绑定后 0x09 TAG）：
        // 仅当两侧都可能是类时保守放行；结构 ↔ 类仍拒绝。
        const bool src_classish = src_known || src_class_space;
        const bool dst_classish = dst_known || dst_class_space;
        return src_classish && dst_classish;
    }
    // ECL 实测：单继承链，沿 base 向上找 dst（孙→子→基 均可）；
    // base=0xFFFFFFFF（无基类）终止；兄弟/反向不成立。
    std::uint32_t cur = assemblies[src_found->second].base;
    for (std::size_t guard = 0; guard <= assemblies.size(); ++guard) {
        if (cur == 0 || cur == ast::kNoOffset) return false;
        if (cur == dst) return true;
        const auto next = tables.assembly_by_tag.find(cur);
        if (next == tables.assembly_by_tag.end()) {
            // base TAG 与类型码空间不一致（txt 未保留类 TAG 的绑定）：
            // 无法判定，保守放行。
            return true;
        }
        cur = assemblies[next->second].base;
    }
    return false;  // 继承环
}

std::string TypeIndex::type_name(std::uint32_t code) const {
    return type_code_name(*impl_->program, impl_->tables, code,
                          impl_->aliases);
}

std::string TypeIndex::display_name(const ValueType& type) const {
    if (type.void_call) return "空白型";
    std::string base = type_code_name(*impl_->program, impl_->tables,
                                      type.code, impl_->aliases);
    if (type.array) {
        // B100-R8 Q2：字面量数组按 ECL 实测显示元素类型，不再一律
        // “字节型”：空 `{}` → 整数型 数组；整数元素 → 字节型 数组；
        // 双精度元素 → 双精度小数型 数组。
        if (type.array_literal) {
            // B101：ECL 1.2.5.7 按**元素值**三档命名（b101 §2）：
            //   0..255 整数 → 字节型；int32 内其余整数 → 整数型；
            //   非整数/超 int32 → 双精度小数型；`{}` → 整数型；
            //   文本/逻辑/日期按各自类型名。
            switch (type.code) {
                case kTypeByte: base = "字节型"; break;
                case kTypeShort: base = "短整数型"; break;
                case kTypeInt: base = "整数型"; break;
                case kTypeLong: base = "长整数型"; break;
                case kTypeDouble: base = "双精度小数型"; break;
                default: break;
            }
            if (type.empty_literal) base = "整数型";
        }
        base += " 数组";
    }
    return base;
}

std::string TypeIndex::display_name(const ValueType& type,
                                    const ReturnCheckOptions& options) const {
    if (type.void_call) return "空白型";
    // B100 R3 Q1：任意支持库类型优先用 libmeta 中文原名（诊断文案与 ECL
    // 逐字一致，如“字体”/“对象”/“变体型”/“链表”）。回调缺省或类型
    // 无法解析时继续走下面的组件型/通用显示名。
    if (options.library_type_probe) {
        const LibraryTypeProbeResult info =
            options.library_type_probe(type.code);
        if (info.is_library_type && !info.name.empty()) {
            return type.array ? info.name + " 数组" : info.name;
        }
    }
    // 组件型优先用 libmeta 类型中文名（与 ECL 文案一致，如“组合框”）；
    // 非组件/不可解析退回通用显示名，行为不变。
    if (options.component_type_name) {
        const std::string name = options.component_type_name(type.code);
        if (!name.empty()) return type.array ? name + " 数组" : name;
    }
    return display_name(type);
}

void check_returns(const ast::Program& program,
                   const ReturnCheckOptions& options, BindResult& result,
                   ReturnCheckTimings* timings) {
    if (program.methods.empty()) return;
    const auto timing_start = StageClock::now();
    // P5：bind 已构建同一份方法级变量索引时直接复用；TypeIndex 共享本函数
    // 的 Tables（原先 TypeIndex 构造又完整建表一次）。
    const bool shared_scopes =
        options.method_var_by_tag_table != nullptr &&
        options.method_var_by_tag_table->size() == program.methods.size();
    const Tables tables = build_tables(program, !shared_scopes);
    const TypeIndex index =
        TypeIndex::SharedTables::make(program, options.type_aliases, &tables);
    const auto* method_scopes =
        shared_scopes ? options.method_var_by_tag_table
                      : &tables.method_var_by_tag;
    std::vector<std::uint8_t> owned_reachable;
    const std::vector<std::uint8_t>* reachable = options.reachable;
    if (reachable == nullptr ||
        reachable->size() != program.methods.size()) {
        if (options.check_unreachable) {
            owned_reachable.assign(program.methods.size(), 1);
        } else {
            owned_reachable = reachable_methods(program, tables, options);
        }
        reachable = &owned_reachable;
    }
    const auto tables_ready = StageClock::now();
    if (timings != nullptr) {
        timings->build_tables_ms = stage_ms(timing_start, tables_ready);
    }
    // B100 R6 Q1：ECL 的 10022（返回值完备性）只在“被编译的调用/取址点”
    // 生效：`_启动子程序`、DLL 公开导出（extra_roots）以及任一可达方法体
    // 中出现的用户方法调用 / `&方法` 目标。窗口事件根（被可达 `载入`
    // 引用的窗口的事件方法）参与方法体类型检查（10044/10066/10092/
    // 10051/10050 等，tmp/b100r6/q1c/q1n），但自身不被 10022 检查
    // （q1j/q1k：ECL 对未调用的方法/窗口事件方法不报 10022；q1l/q1m：
    // 事件方法调用的方法、`&方法` 目标仍报）。无窗口事件根时可达集合
    // 本身就是“调用/取址目标 ∪ 显式根”，无需额外遍历。
    std::vector<std::uint8_t> completeness;
    if (options.window_event_methods) {
        completeness.assign(program.methods.size(), 0);
        if (options.check_unreachable) {
            completeness.assign(program.methods.size(), 1);
        } else {
            for (std::uint32_t i = 0; i < program.methods.size(); ++i) {
                if (ast::string_at(program, program.methods[i].name) ==
                    "_启动子程序") {
                    completeness[i] = 1;
                    break;
                }
            }
            for (const std::uint32_t index : options.extra_roots) {
                if (index < completeness.size()) completeness[index] = 1;
            }
            CalledMethodCollector collector(program);
            std::vector<std::uint32_t> called;
            for (std::uint32_t i = 0; i < program.methods.size(); ++i) {
                if ((*reachable)[i] == 0) continue;
                collector.collect(program.methods[i].body, called);
                for (const std::uint32_t tag : called) {
                    const auto found = tables.method_by_tag.find(tag);
                    if (found == tables.method_by_tag.end()) continue;
                    if (found->second >= completeness.size()) continue;
                    // B125：窗口/控件事件方法的返回类型来自事件签名（如
                    // 逻辑型），不是源码声明；ECL 对事件方法不做 10022
                    // 完备性检查，即使它被显式调用（winB 探针：事件方法
                    // 不完整 + `_窗口1_可否被关闭 ()` 调用，ECL rc=1；普通
                    // 方法同形态 rc=-5/10022）。事件方法体仍参与类型检查。
                    if (options.event_method_tags &&
                        options.event_method_tags(
                            program.methods[found->second].tag)) {
                        continue;
                    }
                    completeness[found->second] = 1;
                }
            }
        }
    }
    // 批 48（P4）：ECL 10039 不受可达性门控（未被调用的方法里有混合类型
    // 字面量数组，ECL 同样在编译期报错——W11 探针 pO）；10040（非常量成员）
    // 受门控（2026-11-10 实测：不可达方法内 `{x}` ECL 编译成功）。原实现
    // 用独立一遍 LiteralArrayMemberChecker 扫全部方法，再扫可达方法做类型
    // 检查；这里合并为一遍（MethodBodyChecker）：10039/10040 诊断先缓存，
    // 遍历结束后整体插到本阶段诊断起点，保持“数组诊断全部在类型诊断之前”
    // 的原顺序。
    const std::size_t diag_start = result.diagnostics.size();
    std::vector<BindDiagnostic> array_diags;
    std::size_t array_errors = 0;
    // 一次构造（RecursiveVisitor 的查重表按全 arena 分配），逐方法 reset。
    // C40-2b：赋值/返回类型推断按当前方法变量作用域解析同 TAG 局部；
    // 逐方法切换 method_var_by_tag，避免落到另一方法的声明类型。
    ReturnCheckOptions scoped_options = options;
    MethodBodyChecker checker(program, index, tables, scoped_options, options,
                              result, reachable, array_diags, array_errors);
    for (std::uint32_t i = 0; i < program.methods.size(); ++i) {
        // 不可达方法不检查（对齐 ECL）；attr bit 0x80 = “实现不在本 .e”
        //（模块声明/外部实现），IDE 消费者 .e 用 19B 空体桩表示（ECL 实测：
        // client 工程这些方法 ECL 编译成功，实现由模块 .ec 提供）。若同一
        // 方法同时内联了真实方法（code_len 明显大于 19B），ECL 优先用内联
        // 体，仍需检查。数组字面量检查仍覆盖这些方法（10039 不门控）。
        const bool type_enabled =
            (*reachable)[i] != 0 &&
            !((program.methods[i].attr & 0x80u) != 0 &&
              program.methods[i].extra.code_len <= 19);
        // 数据位置类型检查（赋值/返回）覆盖整个方法体（含死代码）。
        scoped_options.method_var_by_tag =
            i < method_scopes->size() ? &(*method_scopes)[i] : nullptr;
        checker.check_method(i, type_enabled);
        if (!type_enabled) continue;
        if (!completeness.empty() && completeness[i] == 0) continue;
        ReturnChecker rchecker(program, i);
        const bool always_returns = rchecker.run();
        if (program.methods[i].ret_type != 0 && !always_returns) {
            BindDiagnostic diagnostic;
            const std::string name(
                ast::string_at(program, program.methods[i].name));
            diagnostic.code = std::string(kReturnIncompleteCode);
            diagnostic.name = name;
            diagnostic.message =
                "子程序“" + name +
                "”具有返回值定义，但实际上却没有返回数据或者并不是所有程序"
                "分支都返回了数据。";
            const ast::SourceLoc& loc = program.methods[i].loc;
            diagnostic.file = loc.file_id != 0
                                  ? std::string(ast::string_at(
                                        program, loc.file_id))
                                  : options.source_name;
            diagnostic.line = loc.line;
            diagnostic.column = loc.column;
            diagnostic.method_index = i;
            diagnostic.method_tag = program.methods[i].tag;
            diagnostic.code_offset = loc.byte_offset;
            diagnostic.severity = Severity::Error;
            ++result.stats.errors;
            result.diagnostics.push_back(std::move(diagnostic));
        }
    }
    // 数组诊断整体前插：等价于原“数组一遍 → 类型一遍”的诊断先后。
    if (!array_diags.empty()) {
        result.diagnostics.insert(
            result.diagnostics.begin() +
                static_cast<std::ptrdiff_t>(diag_start),
            std::make_move_iterator(array_diags.begin()),
            std::make_move_iterator(array_diags.end()));
    }
    result.stats.errors += array_errors;
    if (timings != nullptr) {
        timings->check_methods_ms = stage_ms(tables_ready, StageClock::now());
    }
}

}  // namespace ecxx::bind
