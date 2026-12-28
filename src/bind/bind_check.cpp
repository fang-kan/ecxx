// ecxx — 绑定（整理）：调用/实参/类型检查与严格诊断
#include "bind/bind_internal.h"

#include "ast/fold.h"
#include "codegen/link_plan.h"
#include "model/module_public.h"

#include <cmath>
#include <unordered_map>

namespace ecxx::bind {
namespace bind_detail {

// ---------- W10d：调用参数检查 ----------

// 窗口程序集识别（定义见文件后部）。绑定/调用检查需要它判断成员命令的
// 隐式接收者是否可用（窗口程序集内 `取窗口句柄 ()` 合法）。
// 库命令的静态返回类型。元数据 CMD_INFO.state bit6
// （CT_RETRUN_ARY_TYPE_DATA）表示返回数组；ECL 的数组返回类型码为
// `元素类型 | 0x20000000`，而 .fne 的 ret_type 只存元素类型。
// 不一致会导致“数组返回值”被当作标量推断（例如把 `分割文本` 赋给文本数组
// 时误报 10044），这里统一补齐。
std::uint32_t lib_command_static_ret(const LibCommand* command) {
    if (command == nullptr) return kReturnCheckUnknownType;
    std::uint32_t ret = command->ret_type;
    // 命令 610 `取类型` 的元数据返回类型是 0x32（VariantType 枚举，不是
    // 标准类型码；docs/reference/krnln-abi.md §3）。运行期只写回 4B 整数
    // （codegen/method_codegen_library.cpp 同口径），名称连接/运算符检查
    // 必须按整数型参与，否则 `取类型(...) ≠ 整数` 会误报 10044。
    // 仅 krnln（lib 0）有此特殊枚举码；第三方库 0x32 是库内类型下标。
    if (command->lib == 0 && ret == 0x32u) ret = kTypeInt;
    // 第三方库裸 ret_type 是库类型表 1 基下标（如 RegEx `搜索`=2 →
    // 搜索结果、e2ee `创建键值表`=4 → 存取键值表）。打包为全局类型码
    // `(lib_index+1)<<16 | low`，与变量声明/expression_type_code 同规则；
    // 否则返回类型无法参与兼容检查（赋整数/文本漏报 10044）且库类型名
    // 诊断退化为裸下标。
    else if (command->lib != 0 && ret != 0 && (ret & 0xFFFF0000u) == 0) {
        ret = ((static_cast<std::uint32_t>(command->lib) + 1u) << 16) | ret;
    }
    if (ret != 0 && (command->state & 0x40u) != 0) ret |= 0x20000000u;
    return ret;
}

// B101f：DLL 工程（程序类型 2）的公开导出方法是 ECL 编译根，即使消费者
// 没有任何调用点，导出方法体内的赋值/返回/实参检查也必须执行。导出集合
// 复用 codegen::module_export_method_tags（与 DLL 导出表/EPK 同口径：attr&8
// 的公开普通子程序，排除 0x0C 导入与类方法）；ReturnCheckOptions 的
// extra_roots 要的是 Program.methods 下标，这里一次遍历完成 tag→下标映射。
void append_dll_export_roots(const ast::Program& program,
                             const BindOptions& options,
                             ReturnCheckOptions& return_options) {
    if (!options.dll_project) return;
    const std::vector<std::uint32_t> tags = codegen::module_export_method_tags(
        program, options.imported_method_tags.empty()
                     ? nullptr
                     : &options.imported_method_tags);
    if (tags.empty()) return;
    std::unordered_set<std::uint32_t> export_tags;
    export_tags.reserve(tags.size() * 2 + 1);
    export_tags.insert(tags.begin(), tags.end());
    for (std::uint32_t i = 0; i < program.methods.size(); ++i) {
        if (export_tags.count(program.methods[i].tag) != 0) {
            return_options.extra_roots.push_back(i);
        }
    }
}

enum class ArrayState { Unknown, Yes, No };

// C88/C94：语句型（条件语句型）= 0x80000008。krnln 的 16 个数据库命令
// （查找/求和/排序/定位…）声明该形参。ECL 按实参表达式类型编组 12B
// MDATA：简单值直接按实际 dt；语句型值（8B {code, env}）以
// dt=0x80000008 透传（b93-statement-lib-arg.md §4）。C90 起 ecxx 内部
// 语句型按 8B 建模，C94 起 codegen 支持 8B 透传；bind 仍对“实参确为
// 语句型”或“类型无法静态确定”的可达调用报错。
inline constexpr std::uint32_t kStatementTypeCode = 0x80000008u;
const char* const kStatementLibArg = "BIND_STATEMENT_LIB_ARG";

// C22-1：定义在下方（已加载的 Symbols 库元数据 → 组件类型名探测）。
std::function<std::string(std::uint32_t)> make_component_type_probe(
    const Symbols& symbols);

// 2026-11-28 用户规则：类成员变量只能在类自身/派生类内读写；其它程序集
// （含同工程兄弟程序集）访问一律 ECL_10008。类内/派生判定沿程序集基链；
// 导入模块方法体（ECL 已编译）与隐藏内部程序集跳过。`skip_refs` 是已被
// 祖先/模块扫描诊断的 RefId（1 基），避免同一引用重复报 10008。
// 该函数同时供 Binder（txt/t2e 通路）通过 extern 声明调用。
void report_external_class_member_access(
    const ast::Program& program, const Symbols& symbols,
    const BindOptions& options,
    const std::unordered_set<std::uint32_t>& skip_refs,
    BindResult& result);

// 调用参数检查：复用 bind 已解析的 Ref/符号表，不重新绑定。
// 只做“能确定”的检查；不确定的实参（0 子节点、RawExpr、复杂表达式）跳过。
class CallChecker : public ast::RecursiveVisitor {
public:
    CallChecker(const ast::Program& program, const Symbols& symbols,
                const BindOptions& options, BindResult& result,
                const std::vector<std::uint8_t>* reachable = nullptr)
        : ast::RecursiveVisitor(program), program_(program), symbols_(symbols),
          options_(options), result_(result),
          type_index_(program, &result.assembly_tag_aliases),
          reachable_(reachable) {
        type_options_.source_name = options.source_name;
        type_options_.type_aliases = &result.assembly_tag_aliases;
        type_options_.lib_command_ret_type =
            [this](std::uint16_t lib, std::uint32_t tag) {
                return lib_command_static_ret(symbols_.command(lib, tag));
            };
        // C22-1：组件型实参/返回的精确类型比较需要 libmeta 类型名解析。
        type_options_.component_type_name = make_component_type_probe(symbols_);
        type_options_.library_type_probe = make_library_type_probe(symbols_);
        // 类程序集 TAG：assign_tags 可能把 txt 工程的 0x49 占位 TAG 重排到
        // 0x09 空间，必须借助 old→new 别名识别，否则 check/t2e 会把类方法
        // 当成普通子程序。
        imported_method_tags_.insert(options.imported_method_tags.begin(),
                                     options.imported_method_tags.end());
        imported_class_tags_.insert(options.imported_class_tags.begin(),
                                    options.imported_class_tags.end());
        for (const ast::Assembly& assembly : program_.assemblies) {
            if ((assembly.tag >> 24) == 0x49u) {
                class_assembly_tags_.insert(assembly.tag);
            }
        }
        for (const auto& [old_tag, new_tag] : result.assembly_tag_aliases) {
            if ((old_tag >> 24) == 0x49u) {
                class_assembly_tags_.insert(new_tag);
            }
        }
        // 窗口程序集 TAG：成员命令的隐式接收者只在这些程序集里成立
        //（ECL 实测：普通程序集裸 `取窗口句柄 ()` 报 10029）。
        for (std::uint32_t i = 0; i < program_.windows.size(); ++i) {
            const std::uint32_t asm_tag = program_.windows[i].asm_tag;
            if (asm_tag != 0) window_assembly_tags_.insert(asm_tag);
            const std::uint32_t index =
                assembly_index_for_window(program_, symbols_, i);
            if (index != UINT32_MAX && index < program_.assemblies.size()) {
                window_assembly_tags_.insert(program_.assemblies[index].tag);
            }
        }
    }

    void run() {
        for (std::uint32_t i = 0; i < program_.methods.size(); ++i) {
            // ECL 只编译从启动方法可达的子程序；不可达方法里的调用参数
            // 类型/个数错误 ECL 不报（与返回值检查同一可达性门控）。
            // `exe` 通路的接单系统样本：89 条 10044 + 1 条 10042 全部位于
            // 不可达方法，ECL 1.2.5.7 正常编译出包（exit=1）且无诊断。
            if (reachable_ != nullptr &&
                (i >= reachable_->size() || (*reachable_)[i] == 0)) {
                continue;
            }
            current_method_index_ = i;
            loop_depth_ = 0;
            // C40-2：调用实参的表达式类型推断按当前方法变量作用域解析。
            type_options_.method_var_by_tag = symbols_.var_scope(i);
            visit_stmt(program_.methods[i].body);
        }
        type_options_.method_var_by_tag = nullptr;
    }

private:
    struct Target {
        enum class Kind { None, User, Dll, Lib };
        Kind kind = Kind::None;
        const ast::Method* method = nullptr;
        const ast::DllDecl* dll = nullptr;
        const LibCommand* command = nullptr;
        bool member = false;
        bool varargs = false;
        std::string name;
    };

    // 调用实参的静态类型（与返回检查共用 TypeIndex/兼容矩阵）。
    struct ParamSpec {
        std::uint32_t type = 0;
        bool array = false;
        bool ref = false;
        bool optional = false;
        bool check_type = false;  // 参数类型可静态确定时按矩阵检查
        // ARG_INFO.state bit16 RECEIVE_VAR_OR_ARRAY：变量/数组皆可
        //（如 取数组成员数、赋值）；不检查元素/标量形态。
        bool var_or_array = false;
        // ARG_INFO.state bit3 RECEIVE_VAR_ARRAY / bit6 RECEIVE_ALL_TYPE_DATA：
        // `加入成员`/`插入成员` 的数组变量 + 元素数据形态。
        bool receive_var_array = false;
        bool receive_all_data = false;
        std::string name;
    };

    const ast::Program& program_;
    const Symbols& symbols_;
    const BindOptions& options_;
    BindResult& result_;
    std::uint32_t current_method_index_ = 0;
    TypeIndex type_index_;
    ReturnCheckOptions type_options_;
    // 可达方法集合（ECL 只检查参与编译的方法）；为空表示不做可达性门控，
    // 相关的新增检查保守跳过，避免误拒 ECL 能编译的工程。
    const std::vector<std::uint8_t>* reachable_ = nullptr;
    // 类程序集 TAG 集合（含 assign_tags 重排后的新 TAG）。
    std::unordered_set<std::uint32_t> class_assembly_tags_;
    // B104+（2026-11-27）：导入模块方法/类 TAG。模块方法不属于本工程作用域，
    // 不参与 10123（外部程序集调用类私有方法）判定，避免消费者误报。
    std::unordered_set<std::uint32_t> imported_method_tags_;
    std::unordered_set<std::uint32_t> imported_class_tags_;
    // 窗口程序集 TAG 集合（显式 asm_tag + 按窗口名/事件方法回退解析）。
    std::unordered_set<std::uint32_t> window_assembly_tags_;
    // 当前遍历位置的外围循环层数（Loop 节点 enter/leave 维护）。
    std::uint32_t loop_depth_ = 0;

    void add_error(BindDiagnostic diagnostic) {
        ++result_.stats.errors;
        result_.diagnostics.push_back(std::move(diagnostic));
    }

    void add_call_error(std::string_view code, const ast::Ref& ref,
                        const std::string& name, std::string message,
                        const ast::SourceLoc& loc, std::uint32_t method_index) {
        BindDiagnostic diagnostic;
        diagnostic.code = std::string(code);
        diagnostic.name = name;
        diagnostic.message = std::move(message);
        diagnostic.ref_kind = ref.kind;
        diagnostic.file = loc.file_id != 0 ? text_of(program_, loc.file_id)
                                           : options_.source_name;
        diagnostic.line = loc.line;
        diagnostic.column = loc.column;
        diagnostic.method_index = method_index;
        diagnostic.method_tag = method_index < program_.methods.size()
                                    ? program_.methods[method_index].tag
                                    : 0;
        diagnostic.code_offset = loc.byte_offset;
        add_error(std::move(diagnostic));
    }

    // C22-1：两侧类型码都可解析为支持库组件型（LDT_WIN_UNIT）时才允许
    // 走精确相等比较；一侧不可解析（父类型“窗口组件”、缺库、模块类型）
    // 继续保守放行，避免 client 类工程误报。
    bool component_types_checkable(std::uint32_t expected,
                                   std::uint32_t actual) const {
        return is_component_type_code(type_options_, expected) &&
               is_component_type_code(type_options_, actual);
    }

    void add_type_mismatch(const ast::Ref& ref, const std::string& target_name,
                           const ParamSpec& spec, const ValueType& actual,
                           const ast::SourceLoc& loc,
                           std::uint32_t method_index) {
        const ValueType expected{spec.type, spec.array, false, false};
        // 文案与 ECL 10044 一致（不带“参数「…」”前缀）；组件型用 libmeta
        // 类型中文名（“组合框”/“编辑框”）。
        add_call_error(
            kArgTypeMismatch, ref, target_name,
            "错误(10044): 不能将“" +
                type_index_.display_name(actual, type_options_) +
                "”数据转换到“" +
                type_index_.display_name(expected, type_options_) +
                "”数据。",
            loc, method_index);
    }

    Target resolve_target(const ast::Ref& ref) const {
        Target target;
        if (ref.bound == 0 || ref.kind == ast::RefKind::Module) return target;
        const auto use_command = [&](std::uint16_t lib, std::uint32_t tag) {
            // 核心库运算符/流程控制不按普通调用检查；但 22..37 是普通
            // 核心命令（取绝对值/取整/取随机数…），ECL 会检查实参类型。
            if (lib == 0) {
                if (tag < 22) return;
                if (tag >= 38 && tag <= 51) return;
            }
            const LibCommand* command = symbols_.command(lib, tag);
            if (command == nullptr) return;
            // 参数元数据缺失时不猜。
            if (command->args.empty() && command->arg_count > 0) return;
            target.kind = Target::Kind::Lib;
            target.command = command;
            target.member = command->member;
            target.varargs = command->varargs();
            target.name = command->name;
        };
        switch (ref.kind) {
            case ast::RefKind::Method: {
                if (ref.lib == kLibUser) {
                    const auto found = symbols_.method_by_tag.find(ref.tag);
                    if (found == symbols_.method_by_tag.end()) return target;
                    target.kind = Target::Kind::User;
                    target.method = &program_.methods[found->second];
                    target.name = text_of(program_, target.method->name);
                } else if (ref.lib == kLibDll) {
                    const auto found = symbols_.dll_by_tag.find(ref.tag);
                    if (found == symbols_.dll_by_tag.end()) return target;
                    target.kind = Target::Kind::Dll;
                    target.dll = &program_.dlls[found->second];
                    target.name = text_of(program_, target.dll->name);
                } else {
                    use_command(ref.lib, ref.tag);
                }
                break;
            }
            case ast::RefKind::Dll: {
                const auto found = symbols_.dll_by_tag.find(ref.tag);
                if (found == symbols_.dll_by_tag.end()) return target;
                target.kind = Target::Kind::Dll;
                target.dll = &program_.dlls[found->second];
                target.name = text_of(program_, target.dll->name);
                break;
            }
            case ast::RefKind::Lib:
            case ast::RefKind::Core:
                use_command(ref.lib, ref.tag);
                break;
            default:
                break;
        }
        return target;
    }

    std::uint32_t param_count(const Target& target) const {
        switch (target.kind) {
            case Target::Kind::User:
                return target.method->params.count;
            case Target::Kind::Dll:
                return target.dll->params.count;
            case Target::Kind::Lib:
                return target.command->args.empty()
                           ? static_cast<std::uint32_t>(
                                 target.command->arg_count)
                           : static_cast<std::uint32_t>(
                                 target.command->args.size());
            default:
                return 0;
        }
    }

    const ast::VarDecl* declared_param(const Target& target,
                                       std::uint32_t index) const {
        if (target.kind == Target::Kind::User) {
            if (index >= target.method->params.count) return nullptr;
            return &program_.vars[target.method->params.begin + index];
        }
        if (target.kind == Target::Kind::Dll) {
            if (index >= target.dll->params.count) return nullptr;
            return &program_.vars[target.dll->params.begin + index];
        }
        return nullptr;
    }

    bool param_optional(const Target& target, std::uint32_t index) const {
        if (target.kind == Target::Kind::Lib) {
            if (index >= target.command->args.size()) return false;
            return target.command->args[index].optional();
        }
        // DLL 命令：ECL 要求每个声明参数都占一个实参槽位，`.DLL命令` 参数
        // 即使标 `可空`，调用省略/显式空仍报 10056（docs/reference/
        // strict-param-checks.md §7/§0 第 9b 条，2026-11-27 实测
        // `dll_optional_omitted`）。
        if (target.kind == Target::Kind::Dll) return false;
        const ast::VarDecl* var = declared_param(target, index);
        if (var == nullptr) return false;
        // flags 4=可空；用户参数表当前没有“默认值”独立标志。
        return (var->flags & 4u) != 0;
    }

    // 形参完整信息（类型/数组/参考/可空）。用户方法/DLL/支持库命令均按
    // 同一兼容矩阵检查；库命令 state bit16（变量或数组）不做形态判定。
    ParamSpec param_spec(const Target& target, std::uint32_t index) const {
        ParamSpec spec;
        if (target.kind == Target::Kind::Lib) {
            if (index >= target.command->args.size()) return spec;
            const LibArg& arg = target.command->args[index];
            spec.type = arg.type;
            spec.array = arg.receive_array();
            spec.ref = arg.receive_var();
            spec.optional = arg.optional();
            spec.check_type = arg.type != 0;
            spec.var_or_array = (arg.state & 0x10u) != 0;
            spec.receive_var_array = (arg.state & 0x08u) != 0;
            spec.receive_all_data = (arg.state & 0x40u) != 0;
            spec.name = arg.name;
            return spec;
        }
        const ast::VarDecl* var = declared_param(target, index);
        if (var == nullptr) return spec;
        spec.type = var->type;
        spec.array = (var->flags & 8u) != 0 || var->dims > 0;
        spec.ref = (var->flags & 2u) != 0;
        // DLL 参数恒为“必填”（`可空` 不放松；见 param_optional 注释）；
        // 用户参数仍按 flags bit2（可空）判定。
        spec.optional = target.kind != Target::Kind::Dll &&
                        (var->flags & 4u) != 0;
        // ECL 把用户/DLL 参数未写类型（声明类型码 0）视为**整数型**（与
        // 变量同一 C27-2/R26-R2 规则）。校准：tmp/calib/probes
        // arg_bool_to_untyped / arg_int_to_untyped（ECL 1.2.5.7）——
        // `测 (真)` → 10044 逻辑型→整数型，`测 (1)` 编译成功。过去
        // check_type=false 直接放行，漏检 ECL 会报的实参类型不匹配
        // （selfhost `六段E_如果 (工程, id, 假)` 即此形态）。数组形态的
        // 元素类型未单独取证，仍保守放行。
        if (spec.type == 0 && !spec.array && type_options_.type_zero_as_int) {
            spec.type = kTypeInt;
        }
        // 用户方法与 DLL 参数都按声明类型检查（ECL 实测 DLL 参数报 10044）。
        spec.check_type = spec.type != 0;
        spec.name = text_of(program_, var->name);
        return spec;
    }

    std::uint32_t required_count(const Target& target) const {
        std::uint32_t required = param_count(target);
        while (required > 0 && param_optional(target, required - 1)) {
            --required;
        }
        return required;
    }

    // 第三方库形参类型可用“本库类型表 1 基下标”（高 16 位为 0）编码
    // （如 eCalc `复数相加` 的 `复数运算`=1、EDataStructure `加入节点` 的
    // `节点`=1）。解析到该库的类型元数据；缺库/越界返回 nullptr（保守）。
    const libmeta::DataTypeInfo* raw_library_arg_type(
        const LibCommand& command, std::uint32_t raw) const {
        if (raw == 0 || (raw >> 16) != 0) return nullptr;
        const std::uint32_t lib = command.lib;
        if (lib >= symbols_.lib_infos.size() ||
            symbols_.lib_infos[lib] == nullptr) {
            return nullptr;
        }
        const libmeta::LibraryInfo& info = *symbols_.lib_infos[lib];
        if (raw > info.types.size()) return nullptr;
        return &info.types[raw - 1u];
    }

    bool matches_raw_library_arg_type(const LibCommand& command,
                                      std::uint32_t raw,
                                      const ValueType& actual) const {
        if (actual.array || actual.code == kReturnCheckUnknownType ||
            actual.code == 0 || actual.code == kTypeGeneric) {
            return false;
        }
        const std::uint32_t code = actual.code & ~0x20000000u;
        const std::uint32_t high = (code >> 16) & 0xFFFFu;
        const std::uint32_t low = code & 0xFFFFu;
        return low == raw &&
               high == static_cast<std::uint32_t>(command.lib) + 1u;
    }

    // C40-2：按当前方法作用域解析变量 TAG；不同方法的同 TAG 局部不得
    // 落到另一方法的声明类型上。
    const ast::VarDecl* variable_of(std::uint32_t tag) const {
        const std::uint32_t index =
            symbols_.var_index_for_tag(tag, current_method_index_);
        if (index == UINT32_MAX || index >= program_.vars.size()) {
            return nullptr;
        }
        return &program_.vars[index];
    }

    bool method_reachable(std::uint32_t method_index) const {
        if (reachable_ == nullptr) return false;  // 无门控信息：保守跳过
        if (method_index >= reachable_->size()) return false;
        return (*reachable_)[method_index] != 0;
    }

    // 类方法无接收者调用：只有当前方法属于目标类（或其派生类）时，
    // ECL 才把它当作 self.方法()。平坦子程序/无关程序集调用报 10002。
    bool class_method_without_receiver(const ast::Method& target,
                                       std::uint32_t caller_index) const {
        const auto target_assembly =
            symbols_.assembly_by_tag.find(target.owner);
        if (target_assembly == symbols_.assembly_by_tag.end()) return false;
        if (class_assembly_tags_.find(target.owner) ==
            class_assembly_tags_.end()) {
            return false;  // 非类方法
        }
        if (caller_index >= program_.methods.size()) return false;
        const ast::Method& caller = program_.methods[caller_index];
        if (caller.owner == target.owner) return false;  // 同类 self
        const auto caller_assembly =
            symbols_.assembly_by_tag.find(caller.owner);
        if (caller_assembly == symbols_.assembly_by_tag.end()) return true;
        bool cycle = false;
        for (const std::uint32_t index :
             symbols_.assembly_chain(caller_assembly->second, cycle)) {
            if (program_.assemblies[index].tag == target.owner) return false;
        }
        return true;
    }

    // 实参是数组变量（局部/参数/成员）时返回其元素类型；否则 false。
    bool array_variable_element(ast::ExprId id, std::uint32_t& element) const {
        const ast::Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr) return false;
        if (expr->kind != ast::ExprKind::RefExpr &&
            expr->kind != ast::ExprKind::Member) {
            return false;
        }
        const ast::Ref* ref = ast::ref_at(program_, expr->ref);
        if (ref == nullptr || ref->bound == 0) return false;
        const ast::VarDecl* var = variable_of(ref->tag);
        if (var == nullptr) return false;
        if (!(var->dims > 0 || (var->flags & 8u) != 0)) return false;
        std::uint32_t code = var->type;
        if ((code & 0x20000000u) != 0) code &= ~0x20000000u;
        if (code == 0 || code == kReturnCheckUnknownType) return false;
        element = code;
        return true;
    }

    // B100-R3 Q3：形参是否要求“直接提供变量”，按 .fne ARG_INFO.state
    // 分类（ParamSpec 已解析），不按命令号/命令名硬编码：
    //   bit3 RECEIVE_VAR_ARRAY(8)      → receive_var_array
    //       必须是“直接的具体类型数组变量”，否则 ECL 10050；
    //       krnln 的 #55/#58/#59/#60/#61/#62/#63/#561/#64 等。
    //   bit16 RECEIVE_VAR_OR_ARRAY(16) → var_or_array
    //       必须是“直接变量”（数组或非数组均可），否则 ECL 10051；
    //       krnln 的 #56 取数组成员数、#57 取数组下标、#54 参考、
    //       #171 读入数据、#669/#670 交换变量、#203 是否为空等。
    // bit5 RECEIVE_ARRAY_DATA(0x20，如 #58 arg1“待复制的数组数据”) 只表示
    // 可接收数组数据，不要求实参是变量，故不在此列。
    bool wants_direct_variable(const ParamSpec& spec) const {
        return spec.receive_var_array || spec.var_or_array;
    }

    // “直接变量”形态判定（B100-R3 Q3）：
    //   Yes     = RefExpr/Member/Index 且解析到变量声明（`a`、`obj.m`、
    //             `a[1]` 均算直接变量）；
    //   No      = 字面量、数组字面量、调用/算术等临时表达式；
    //   Unknown = 未绑定或解析不到变量（控件属性、模块符号等），保守放行。
    enum class DirectVar { Unknown, Yes, No };

    DirectVar direct_variable_form(ast::ExprId id,
                                   const ast::VarDecl** out) const {
        if (out != nullptr) *out = nullptr;
        if (id == 0) return DirectVar::Unknown;
        const ast::Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr) return DirectVar::Unknown;
        switch (expr->kind) {
            case ast::ExprKind::RefExpr:
            case ast::ExprKind::Member: {
                const ast::Ref* ref = ast::ref_at(program_, expr->ref);
                if (ref == nullptr || ref->bound == 0) {
                    return DirectVar::Unknown;
                }
                switch (ref->kind) {
                    case ast::RefKind::Constant:
                    case ast::RefKind::LibConst:
                    case ast::RefKind::TypeEnum:
                    case ast::RefKind::Type:
                    case ast::RefKind::Method:
                    case ast::RefKind::SubPtr:
                    case ast::RefKind::Dll:
                    case ast::RefKind::Lib:
                    case ast::RefKind::Core:
                        return DirectVar::No;
                    default:
                        break;
                }
                const ast::VarDecl* var = variable_of(ref->tag);
                if (var == nullptr) return DirectVar::Unknown;
                if (out != nullptr) *out = var;
                return DirectVar::Yes;
            }
            case ast::ExprKind::Index:
                // 数组成员算直接变量（ECL 对 取数组成员数 接受 `a[1]`）；
                // “数组变量”判据由调用方按 VarDecl 检查，数组成员不会命中。
                return direct_variable_form(expr->expr_a, nullptr);
            case ast::ExprKind::Literal:
                return static_cast<ast::LitKind>(expr->lit_kind) ==
                               ast::LitKind::Empty
                           ? DirectVar::Unknown  // 公共空数据由调用点先处理
                           : DirectVar::No;
            case ast::ExprKind::Array:
            case ast::ExprKind::CallExpr:
            case ast::ExprKind::Binary:
            case ast::ExprKind::Unary:
                return DirectVar::No;
            default:
                return DirectVar::Unknown;
        }
    }

    // ---------- B100-R4 Q1：bit16 数值算术临时表达式 ----------
    // ECL 1.2.5.7 实测（tmp/b100r4/q1_family.tsv）：`i＋1`、`i×2＋1`、
    // `取整(i)＋1`、`－i` 等“根节点为数值算术 `＋(19)/－(20)/×(15)/÷(16)`
    // 或一元 `－(21)`”的非纯常量表达式被当作临时变量接受（类型按 8B
    // 双精度）；根 `＼(17)/％(18)`、纯常量、文本/逻辑结果、字面量、数组
    // 字面量、调用结果仍报 10051。bit3 RECEIVE_VAR_ARRAY 继续走严格的
    // direct_variable_form，不在此放宽。
    static bool numeric_arith_root_op(std::uint32_t op) {
        return op == 15 || op == 16 || op == 19 || op == 20;
    }

    std::uint32_t expr_op_of(const ast::Expr& expr) const {
        if (expr.u16a != 0) return expr.u16a;
        const ast::Ref* ref = ast::ref_at(program_, expr.ref);
        return ref == nullptr ? 0u : ref->tag;
    }

    ast::ExprId expr_child_id(const ast::Expr& expr,
                              std::size_t index) const {
        if (index >= expr.kids.count) return 0;
        const std::uint64_t at =
            static_cast<std::uint64_t>(expr.kids.begin) + index;
        if (at >= program_.arena.expr_children.size()) return 0;
        return program_.arena.expr_children[static_cast<std::size_t>(at)];
    }

    // 纯常量表达式（字面量/常量引用及其上的数值运算与一元负）。ECL 先做
    // 常量折叠，`1＋2`/`－1` 会变成字面量，不能当“表达式临时变量”。
    bool is_constant_expr_tree(ast::ExprId id, std::uint32_t depth) const {
        if (id == 0 || depth > 64) return false;
        const ast::Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr) return false;
        switch (expr->kind) {
            case ast::ExprKind::Literal: {
                const auto kind = static_cast<ast::LitKind>(expr->lit_kind);
                return kind == ast::LitKind::Int ||
                       kind == ast::LitKind::Double ||
                       kind == ast::LitKind::Bool ||
                       kind == ast::LitKind::Const;
            }
            case ast::ExprKind::RefExpr: {
                const ast::Ref* ref = ast::ref_at(program_, expr->ref);
                if (ref == nullptr || ref->bound == 0) return false;
                return ref->kind == ast::RefKind::Constant ||
                       ref->kind == ast::RefKind::LibConst;
            }
            case ast::ExprKind::Unary: {
                if (expr_op_of(*expr) != 21 || expr->kids.count != 1) {
                    return false;
                }
                return is_constant_expr_tree(expr_child_id(*expr, 0),
                                             depth + 1);
            }
            case ast::ExprKind::Binary: {
                const std::uint32_t op = expr_op_of(*expr);
                if (!numeric_arith_root_op(op) && op != 17 && op != 18) {
                    return false;
                }
                if (expr->kids.count != 2) return false;
                return is_constant_expr_tree(expr_child_id(*expr, 0),
                                             depth + 1) &&
                       is_constant_expr_tree(expr_child_id(*expr, 1),
                                             depth + 1);
            }
            default:
                return false;
        }
    }

    // 数值算术临时表达式（bit16 可接受）。结果类型已知且非数值（文本/
    // 逻辑/日期等）时拒绝；未知结果保守接受（ECL 的实际拒绝由运算符级
    // 10044 诊断给出）。
    bool numeric_temp_expression(ast::ExprId id, ValueType* out) const {
        const ast::Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr) return false;
        if (expr->kind == ast::ExprKind::Unary) {
            if (expr_op_of(*expr) != 21) return false;
        } else if (expr->kind == ast::ExprKind::Binary) {
            if (!numeric_arith_root_op(expr_op_of(*expr))) return false;
        } else {
            return false;
        }
        if (is_constant_expr_tree(id, 0)) return false;  // ECL 先折叠常量
        ValueType type = type_index_.infer(type_options_, id);
        if (type.void_call || type.array) return false;
        if (type.code != kReturnCheckUnknownType && type.code != 0 &&
            !is_numeric_type_code(type.code)) {
            return false;
        }
        if (out != nullptr) *out = type;
        return true;
    }

    // bit16 RECEIVE_VAR_OR_ARRAY 专用形态判定（在 direct_variable_form 的
    // 基础上仅追加“数值算术临时表达式”，不改共享判据）。
    DirectVar var_or_array_form(ast::ExprId id) const {
        const DirectVar form = direct_variable_form(id, nullptr);
        if (form != DirectVar::No) return form;
        return numeric_temp_expression(id, nullptr) ? DirectVar::Yes
                                                    : DirectVar::No;
    }

    // `交换变量`/`强制交换变量` 的单侧实参信息。表达式临时值固定按 8B
    // 双精度参与类型/尺寸比较（ECL 实测）。
    struct SwapArgInfo {
        bool acceptable = false;  // 变量或数值算术临时表达式
        bool known = false;       // 静态类型/尺寸可确定
        bool is_array = false;
        std::uint32_t code = 0;
        std::uint32_t width = 4;
    };

    SwapArgInfo swap_arg_info(ast::ExprId id) const {
        SwapArgInfo info;
        const DirectVar form = direct_variable_form(id, nullptr);
        bool expr_temp = false;
        if (form == DirectVar::No) {
            expr_temp = numeric_temp_expression(id, nullptr);
            if (!expr_temp) return info;  // 不可接受：交给通用 10051 分支
        }
        info.acceptable = true;
        const ValueType type = type_index_.infer(type_options_, id);
        if (expr_temp) {
            info.known = true;
            info.code = kTypeDouble;
            info.is_array = false;
            info.width = 8;
            return info;
        }
        // 通用型 ECL 一律 10051（交给通用分支），不参与类型/尺寸比较。
        if (!type.void_call && type.code != kReturnCheckUnknownType &&
            type.code != 0 && type.code != kTypeGeneric) {
            info.known = true;
            info.code = type.code;
            info.is_array = type.array;
            // 日期时间型内部是 8B OLE 双精度（与长整数/双精度同宽；
            // codegen 的 ValueType::Double 同样按 8B 槽），ECL 1.2.5.7 实测
            // `强制交换变量(日期,整数)` → 10159、`(日期,长整数)` 成功。
            // 语句型（条件语句型 0x80000008）同样是 8B {code, env} 存储槽
            // （b93-statement-lib-arg.md §4；B104-R3 实测：语句型↔4B 类型
            // → 10159，语句型↔长整数/双精度/日期 → 接受）。
            // B104-T12：组件型（LDT_WIN_UNIT，如 窗口/编辑框）的标量存储槽
            // 是 8B `{obj, unit}`，ECL 的尺寸判据同样按 8B
            // （B104-R6 实测：`强制交换变量(窗口,整数)` → 10159、
            // `(窗口,长整数)` 接受）。组件数组不在此列（数组形态不参与
            // 上述逐尺寸比较），保持 4B 占位。
            const bool component_scalar =
                !type.array && is_component_type_code(
                                   type_options_, type.code & ~0x20000000u);
            info.width = (type.code == kTypeDouble || type.code == kTypeLong ||
                          type.code == kTypeDate ||
                          type.code == kStatementTypeCode || component_scalar)
                             ? 8u
                             : 4u;
        }
        return info;
    }

    // RECEIVE_VAR_ARRAY 的“具体类型数组变量”判据。元素类型未知（type 码 0
    // 且未开 type_zero_as_int、或 kReturnCheckUnknownType）→ Unknown 放行。
    enum class ArrayVarForm { Unknown, Concrete, Reject };

    ArrayVarForm concrete_array_variable(const ast::VarDecl& var) const {
        const bool array = (var.type & 0x20000000u) != 0 || var.dims > 0 ||
                           (var.flags & 8u) != 0;
        if (!array) return ArrayVarForm::Reject;
        std::uint32_t code = var.type & ~0x20000000u;
        if (code == 0) {
            if (!type_options_.type_zero_as_int) return ArrayVarForm::Unknown;
            code = kTypeInt;
        }
        if (code == kReturnCheckUnknownType) return ArrayVarForm::Unknown;
        if (code == kTypeGeneric) return ArrayVarForm::Reject;  // T4b 10050
        return ArrayVarForm::Concrete;
    }

    // B100-R4 Q2：bit3 RECEIVE_VAR_ARRAY 且形参声明了具体元素类型（krnln
    // 仅 #64 取命令行：state=8、type=0x80000004 文本型）时，ECL 对“直接
    // 变量且基类型 != 期望元素类型”（标量/数组/元素/形参均算）报 10052，
    // 而不是 10050。通用型（10050）与非直接变量（10050）在调用点先行
    // 处理；文本型非数组仍由 concrete_array_variable 报 10050。
    // 数组/数组元素的 actual.code 已是元素类型。未知类型保守放行。
    bool receive_var_array_wrong_type(const Target& target,
                                      const ParamSpec& spec,
                                      const ValueType& actual) const {
        std::uint32_t expected = spec.type & ~0x20000000u;
        if (expected == 0 || expected == kTypeGeneric) return false;
        // 第三方库形参 raw 下标（如 HPSocket_E `请求头` type=1=TNVPair_E）：
        // 与实参数组元素全局类型码同口径打包后再比较（ECL 接受，旧实现
        // 把 raw 1 与 0x000X0001 比较误报 10052）。
        if (target.kind == Target::Kind::Lib && target.command != nullptr &&
            (expected >> 16) == 0) {
            if (raw_library_arg_type(*target.command, expected) == nullptr) {
                return false;  // 元数据缺失：保守放行
            }
            expected =
                ((static_cast<std::uint32_t>(target.command->lib) + 1u)
                 << 16) |
                expected;
        }
        if (actual.code == 0 || actual.code == kReturnCheckUnknownType ||
            actual.code == kTypeGeneric) {
            return false;
        }
        return (actual.code & ~0x20000000u) != expected;
    }

    // 通用型（数组或非数组）作为数组目标实参时的 ECL 诊断。ECL 1.2.5.7
    // 实测（tmp/b100r2、tmp/b102）：#56 → 10051，其余数组命令 → 10050；
    // 参数名取 .fne 元数据（与 ECL 文案逐字一致）。码与文案逐字对齐。
    // 返回 false 表示形参不支持该命令（不应发生），调用方保守放行。
    bool generic_array_command_diag(const Target& target,
                                    const ParamSpec& spec, std::string& code,
                                    std::string& message) const {
        if (spec.var_or_array) {
            code = std::string(kGenericValueRequiredCode);
            message = "错误(10051): “" + target.name + "”库命令的参数“" +
                      spec.name + "”需要直接提供数组或非数组变量。";
            return true;
        }
        if (spec.receive_var_array) {
            code = "ECL_10050";
            message = "错误(10050): “" + target.name + "”库命令的参数“" +
                      spec.name + "”需要直接提供数组变量。";
            return true;
        }
        return false;
    }

    ArrayState array_state(ast::ExprId expr_id) const {
        if (expr_id == 0) return ArrayState::Unknown;
        const ast::Expr* expr = ast::expr_at(program_, expr_id);
        if (expr == nullptr) return ArrayState::Unknown;
        switch (expr->kind) {
            case ast::ExprKind::Array:
                return ArrayState::Yes;
            case ast::ExprKind::Literal: {
                const auto kind = static_cast<ast::LitKind>(expr->lit_kind);
                return kind == ast::LitKind::Empty ? ArrayState::Unknown
                                                   : ArrayState::No;
            }
            case ast::ExprKind::RefExpr:
            case ast::ExprKind::Member: {
                const ast::Ref* ref = ast::ref_at(program_, expr->ref);
                if (ref == nullptr || ref->bound == 0) return ArrayState::Unknown;
                const ast::VarDecl* var = variable_of(ref->tag);
                if (var == nullptr) return ArrayState::Unknown;
                return (var->dims > 0 || (var->flags & 8u) != 0 ||
                        (var->type & 0x20000000u) != 0)
                           ? ArrayState::Yes
                           : ArrayState::No;
            }
            case ast::ExprKind::CallExpr: {
                const ast::Ref* ref = ast::ref_at(program_, expr->ref);
                if (ref == nullptr || ref->bound == 0) return ArrayState::Unknown;
                if ((ref->kind == ast::RefKind::Core ||
                     ref->kind == ast::RefKind::Lib) &&
                    (ref->lib != 0 || ref->tag >= 48)) {
                    const std::uint32_t ret = lib_command_static_ret(
                        symbols_.command(ref->lib, ref->tag));
                    if (ret != kReturnCheckUnknownType &&
                        (ret & 0x20000000u) != 0) {
                        return ArrayState::Yes;
                    }
                }
                return ArrayState::Unknown;
            }
            default:
                return ArrayState::Unknown;
        }
    }

    void check_call(const ast::Ref& ref, ast::ExprId receiver,
                    ast::Range args, const ast::SourceLoc& loc,
                    std::uint32_t method_index, bool receiver_in_args,
                    std::uint8_t member_style) {
        const Target target = resolve_target(ref);
        if (target.kind == Target::Kind::None) return;

        // ECL 10002：类方法省略接收者时只能是当前类/派生类的 self 调用。
        // 可达性门控与其它调用检查一致（ECL 只编译可达方法）。
        if (target.kind == Target::Kind::User && receiver == 0 &&
            target.method != nullptr && method_reachable(method_index)) {
            if (class_method_without_receiver(*target.method, method_index)) {
                add_call_error(
                    kMethodWithoutReceiver, ref, target.name,
                    "指定子程序或类方法名称“" + target.name + "”未找到。", loc,
                    method_index);
                return;
            }
        }

        // ECL 10123（2026-11-27）：类程序集里未标 `公开` 的方法只在本程序集
        // 内可用；其它程序集经**显式接收者**（c.方法()）调用必须报错。
        // 无接收者的类方法调用 ECL 另走 10002（上方分支），测试
        // tmp/clsvis-norecv 实测：ECL `错误(10002)`，不是 10123；edge.e
        // （模块工程，类方法以无接收者方式跨程序集调用）ECL 编译成功、
        // 无 10123，故这里要求调用带接收者。
        // 类程序集判定同时接受原始 0x49 空间与 assign_tags 重排后的别名；
        // 导入模块方法/类（0x0C 声明）不属于本工程作用域，放行。可达性
        // 门控与其它调用检查一致（ECL 只编译可达方法）。
        if (target.kind == Target::Kind::User && target.method != nullptr &&
            (receiver != 0 || receiver_in_args) &&
            method_index < program_.methods.size() &&
            method_reachable(method_index)) {
            const ast::Method& method = *target.method;
            const bool class_assembly =
                (method.owner >> 24) == model::kClassAssemblySpace ||
                class_assembly_tags_.count(method.owner) != 0;
            const bool imported =
                imported_method_tags_.count(method.tag) != 0 ||
                imported_class_tags_.count(method.owner) != 0;
            const std::uint32_t caller_owner =
                program_.methods[method_index].owner;
            if (class_assembly && !imported &&
                !model::method_is_public(method.attr) &&
                caller_owner != method.owner) {
                add_call_error(
                    kEclPrivateMethod, ref, target.name,
                    "错误(10123): 指定方法“" + target.name +
                        "”未被公开，不能在外部被调用。",
                    loc, method_index);
                return;
            }
        }

        const std::uint32_t declared = param_count(target);
        const std::uint32_t required = required_count(target);
        // 成员命令的接收者可以省略：窗口程序集内 `取窗口句柄 ()`、
        // `取标记组件 (标记号)` 等按隐式窗口/组件接收者调用（ECL 实测
        // 接受，edge.e / client.e）。`.e` 原始形态里，成员命令的上报
        // member_style 区分两种写法：Dot（点调用）的接收者在实参表首位，
        // Flat（平铺/隐式）的实参表只含真实参数。因此 Flat 成员调用要把
        // 隐式接收者计入 actual，否则会被误判成“参数太少”
        // （10048/10045）。Dot 形态保持原计数，避免误报参数过多。
        const bool caller_in_window_assembly =
            method_index < program_.methods.size() &&
            window_assembly_tags_.count(
                program_.methods[method_index].owner) != 0;
        // 组件返回值的链式接收者 `f().命令()`（`.e` 形态：member_style=Dot、
        // receiver==0，实参表首位是 CallExpr）。ECL 1.2.5.7 对该形态编译
        // 挂起/-9、不产出 OBJ（component-return-remaining.md §5），禁止按
        // 猜测实现；这里报专用诊断，避免误导性的 10029，也阻止接收者被
        // 当作普通实参推进 codegen。仅当被调返回值是组件型（high>=2 库类型）
        // 时命中，避免把“平铺成员命令 + 调用表达式实参”误分类。
        if (target.kind == Target::Kind::Lib && target.member &&
            receiver == 0 && !receiver_in_args &&
            member_style ==
                static_cast<std::uint8_t>(ast::MemberStyle::Dot) &&
            args.count >= 1 &&
            args.begin < program_.arena.expr_children.size()) {
            const ast::Expr* first = ast::expr_at(
                program_, program_.arena.expr_children[args.begin]);
            if (first != nullptr && first->kind == ast::ExprKind::CallExpr) {
                const ast::Ref* chain_ref =
                    ast::ref_at(program_, first->ref);
                std::uint32_t ret = 0;
                bool known = false;
                if (chain_ref != nullptr &&
                    chain_ref->kind == ast::RefKind::Method) {
                    const auto found =
                        symbols_.method_by_tag.find(chain_ref->tag);
                    if (found != symbols_.method_by_tag.end() &&
                        found->second < program_.methods.size()) {
                        ret = program_.methods[found->second].ret_type;
                        known = true;
                    }
                } else if (chain_ref != nullptr &&
                           (chain_ref->kind == ast::RefKind::Lib ||
                            chain_ref->kind == ast::RefKind::Core)) {
                    const Target inner = resolve_target(*chain_ref);
                    if (inner.kind == Target::Kind::Lib &&
                        inner.command != nullptr) {
                        ret = inner.command->ret_type;
                        known = true;
                        // 裸库内类型下标：按该库类型表判断是否组件型；
                        // 查不到元数据时不猜（保持 0 → 不命中）。
                        if (ret != 0 && (ret & 0xFFFF0000u) == 0) {
                            const std::uint32_t low = ret & 0xFFFFu;
                            const LibType* type =
                                low != 0
                                    ? symbols_.library_type(
                                          inner.command->lib, low - 1u)
                                    : nullptr;
                            ret = (type != nullptr && type->meta != nullptr &&
                                   (type->meta->state & 0x40u) != 0)
                                      ? (0x00020000u | low)
                                      : 0u;
                        }
                    }
                }
                const std::uint32_t code = ret & ~0x20000000u;
                const std::uint32_t high = (code >> 16) & 0xFFFFu;
                const std::uint32_t low = code & 0xFFFFu;
                bool component =
                    known && high >= 2u && high < 0x8000u && low != 0;
                if (component && high - 1u < symbols_.lib_infos.size()) {
                    if (const LibType* type = symbols_.library_type(
                            static_cast<std::uint16_t>(high - 1u), low - 1u);
                        type != nullptr && type->meta != nullptr) {
                        component = (type->meta->state & 0x40u) != 0;
                    }
                }
                if (component) {
                    add_call_error(
                        kChainReceiverNoAbi, ref, target.name,
                        "链式接收者 f().命令()：组件返回值的成员命令调用"
                        "缺少 ECL ABI 证据（ECL 1.2.5.7 编译挂起/-9、无 "
                        "OBJ）；请先把返回值赋给组件变量再调用成员命令。",
                        loc, method_index);
                    return;
                }
            }
        }
        // ECL 10029：成员命令必须通过对象调用。隐式接收者只在窗口程序集
        // 里成立（`取窗口句柄 ()` / `取标记组件 (1)`）；普通程序集里裸调用
        // 同名成员命令不再静默当作隐式 self 调用。
        if (target.kind == Target::Kind::Lib && target.member &&
            receiver == 0 && !receiver_in_args &&
            !(caller_in_window_assembly &&
              member_style != static_cast<std::uint8_t>(
                                  ast::MemberStyle::Dot))) {
            add_call_error(
                kMemberCommandNoReceiver, ref, target.name,
                "指定库命令“" + target.name +
                    "”为对象成员命令，必须通过对象调用。",
                loc, method_index);
            return;
        }
        // T22p：CT_IS_HIDED（CMD_INFO.state bit2）隐藏成员命令不可按名
        // 调用。ECL 实测 `v.复制 (v2)`（krnln #608，state=0x8084 含 bit2）报
        // `错误(36): 找不到指定的对象成员命令名称“复制”。`；同一变体型
        // 的 `v.清除 ()`（bit8 不含 bit2）/`v.取类型 ()` 正常。此处对所有
        // 已绑定的 `.e`/txt 成员调用生效（含 parse_e 预绑定 ref），显式
        // 接收者时报 36；平坦 `复制 (v, v2)`（无 dot 接收者）保持上面的
        // 10029。
        if (target.kind == Target::Kind::Lib && target.member &&
            receiver != 0 && target.command != nullptr &&
            (target.command->state & kHiddenMemberCommandStateMask) != 0) {
            add_call_error("ECL_36", ref, target.name,
                           "错误(36): 找不到指定的对象成员命令名称“" +
                               target.name + "”。",
                           loc, method_index);
            return;
        }
        // ECL 10101：成员命令带非 0 状态但未声明任何 OS 兼容位（bit15
        // OS_WIN / bit14 OS_LINUX / bit13 OS_UNIX；如 e2ee `创建对象`
        // 0x200、`析构对象` 0x100、`克隆对象` 0x80）时，ECL 1.2.5.7
        // 报“不支持在现行目的操作系统平台下使用”。state==0 的旧式库
        // （eCompress/eGrid/iext/eDB）按 Windows 兼容放行；非成员库命令
        // （EAPI `取驱动器列表` state=0x40）ECL 也放行。
        if (target.kind == Target::Kind::Lib && target.member &&
            target.command != nullptr &&
            target.command->state != 0 &&
            (target.command->state & 0x380u) != 0 &&
            (target.command->state & 0xE000u) == 0) {
            std::string library_name = "支持库";
            const std::uint32_t lib = target.command->lib;
            if (lib < symbols_.lib_infos.size() &&
                symbols_.lib_infos[lib] != nullptr) {
                const libmeta::LibraryInfo& info =
                    *symbols_.lib_infos[lib];
                if (!info.name.empty()) library_name = info.name;
                else if (!info.short_name.empty()) {
                    library_name = info.short_name;
                }
            }
            add_call_error(
                "ECL_10101", ref, target.name,
                "错误(10101): “" + library_name + "”支持库中“" +
                    target.name +
                    "”命令或方法不支持在现行目的操作系统平台下使用。",
                loc, method_index);
            return;
        }
        const bool implicit_receiver =
            target.member && receiver == 0 && !receiver_in_args &&
            caller_in_window_assembly &&
            member_style != static_cast<std::uint8_t>(ast::MemberStyle::Dot);
        const bool receiver_present =
            receiver != 0 || receiver_in_args || implicit_receiver;
        const bool member = target.member || receiver_present;
        const std::uint32_t explicit_count =
            (receiver_in_args && args.count > 0) ? args.count - 1 : args.count;
        const std::uint32_t actual =
            explicit_count + (receiver_present ? 1u : 0u);
        const std::uint32_t declared_total = declared + (member ? 1u : 0u);
        const std::uint32_t required_total = required + (member ? 1u : 0u);

        if (actual < required_total) {
            if (target.kind == Target::Kind::Lib) {
                // ECL 标定（docs/reference/strict-param-checks.md，
                // 2026-11-27）：多个空必填只报一条，取**最后一个为空**的
                // 必填参数（`列表框1.加入项目 ()` 只有一个必填 → “欲加入
                // 项目的文本”）；全部参数可省略时回退最后一个声明参数
                //（如“寻找文本 ()”→“是否不区分大小写”）。
                std::uint32_t param_index = declared != 0 ? declared - 1 : 0;
                for (std::uint32_t i = explicit_count; i < declared; ++i) {
                    if (!param_optional(target, i)) {
                        param_index = i;  // 保留最后一个空必填
                    }
                }
                const std::string param =
                    declared != 0 ? param_spec(target, param_index).name
                                  : std::string();
                add_call_error(
                    kArgEmptyRequired, ref, target.name,
                    "“" + target.name + "”库命令的参数“" + param +
                        "”不能接受空数据。",
                    loc, method_index);
            } else if (target.kind == Target::Kind::Dll) {
                // 批73：ECL 把省略的尾部实参补成空数据，按**最后一个声明
                // 参数**报 10056（实测 3 参只传 1/2 参均报“参数 3”）；
                // 不再报 ecxx 自造的 10055。接受/拒绝判定不变。
                add_call_error(
                    kDllEmptyRequired, ref, target.name,
                    "“" + target.name + "”DLL命令的参数 " +
                        std::to_string(declared) + " 不能接受空数据。",
                    loc, method_index);
            } else {
                add_call_error(
                    kArgTooFew, ref, target.name,
                    "调用子程序“" + target.name +
                        "”时所传递的参数太少。",
                    loc, method_index);
            }
            return;
        }
        if (!target.varargs && actual > declared_total) {
            if (target.kind == Target::Kind::Lib) {
                // ECL 1.2.5.7 实测（2026-12-20）：普通命令与成员命令
                // （含窗口控件/第三方库成员）参数过多统一报
                // `错误(10045): 调用库命令“X”时传递了过多的参数。`
                // 不存在旧的错误(39) 形态。
                add_call_error(
                    kLibTooMany, ref, target.name,
                    "错误(10045): 调用库命令“" + target.name +
                        "”时传递了过多的参数。",
                    loc, method_index);
            } else if (target.kind == Target::Kind::Dll) {
                add_call_error(
                    kDllTooMany, ref, target.name,
                    "调用DLL命令“" + target.name +
                        "”时传递了过多的参数。",
                    loc, method_index);
            } else {
                add_call_error(
                    kArgTooMany, ref, target.name,
                    "调用子程序“" + target.name +
                        "”时传递了过多的参数。",
                    loc, method_index);
            }
            return;
        }

        const std::uint32_t start = receiver_in_args ? 1u : 0u;
        // B107：`插入成员`/`删除成员` 的常量位置 <1 是 ECL 名称连接后的
        // 编译期错误（10088/10089），与元素类型无关；此前只有 codegen 拒绝，
        // `check` 放行（rc=0）。在 bind 提前判定，`check`/`exe` 同口径；
        // codegen 侧保留兜底（正常不会到达）。
        // 复用 ast::fold_const_number：覆盖字面量、`-1`、`#常量` 与算术常量
        // 表达式（ECL 实测 0.5 / 0.9 / 1-2 均拒绝；1.5 放行）。
        if (target.kind == Target::Kind::Lib && !target.member &&
            ref.lib == 0 && (ref.tag == 60 || ref.tag == 61) &&
            explicit_count >= 2 && method_reachable(method_index)) {
            const std::uint32_t position_index = start + 1;
            if (args.begin + position_index <
                program_.arena.expr_children.size()) {
                const ast::ExprId position_id =
                    program_.arena.expr_children[args.begin + position_index];
                const auto resolve_const =
                    [this](std::uint32_t tag) -> const ast::ConstDecl* {
                    const auto found = symbols_.const_by_tag.find(tag);
                    if (found == symbols_.const_by_tag.end() ||
                        found->second >= program_.consts.size()) {
                        return nullptr;
                    }
                    return &program_.consts[found->second];
                };
                const auto position =
                    ast::fold_const_number(program_, position_id, resolve_const);
                if (position.has_value() && *position < 1.0) {
                    const bool insert = ref.tag == 60;  // 60=插入成员, 61=删除成员
                    add_call_error(
                        insert ? "ECL_10088" : "ECL_10089", ref, target.name,
                        insert ? "错误(10088): “插入成员”命令的欲插入位置参数"
                                 "值必须大于或等于一。"
                               : "错误(10089): “删除成员”命令的欲删除位置参数"
                                 "值必须大于或等于一。",
                        loc, method_index);
                    return;
                }
            }
        }
        // ECL 10157/10159：`交换变量`(669)/`强制交换变量`(670) 先把算术
        // 表达式临时值按 8B 双精度参与类型/尺寸检查，再做 bit16“直接
        // 变量”判定（tmp/b100r4/q1_swap.tsv，ECL 1.2.5.7 实测）：
        //   `交换变量(double, i＋1)` 接受；`交换变量(int, i＋1)` → 10157；
        //   `强制交换变量(int, i＋1)` → 10159；纯常量（先折叠成字面量）/
        //   文本/逻辑表达式/调用 → 10051。
        // 因此只对“可作为 bit16 实参”的两侧做类型/尺寸比较；不可接受的
        // 实参交给下方通用 bit16 分支报 10051，且类型/尺寸错误优先。
        if (target.kind == Target::Kind::Lib && !target.member &&
            target.command != nullptr && target.command->lib == 0 &&
            ref.lib == 0 && (ref.tag == 669 || ref.tag == 670) &&
            explicit_count == 2 && method_reachable(method_index)) {
            const std::uint32_t first_pos = args.begin + start;
            const std::uint32_t second_pos = first_pos + 1;
            if (second_pos < program_.arena.expr_children.size()) {
                const ast::ExprId first_id =
                    program_.arena.expr_children[first_pos];
                const ast::ExprId second_id =
                    program_.arena.expr_children[second_pos];
                const SwapArgInfo first = swap_arg_info(first_id);
                const SwapArgInfo second = swap_arg_info(second_id);
                // B104-T10：交换级判据按真实 ECL 重校准（tmp/t9/logs/
                // ecl_*.log；T9 的 R3 C4 记录把赋值 `v ＝ 1` 的 10044 误
                // 当成交换级结论）：
                //   `强制交换变量(变体型, 整数)`       → 接受（均 4B 槽）；
                //   `强制交换变量(变体型, 长整数/双精度)` → 10159（变体型
                //   是 4B 块指针槽，见 swap_arg_info 的 width 判据）。
                // 两类都无需专用分支：变体型 width=4，整数 width=4 放行，
                // 长整数/双精度 width=8 由下方尺寸比较报 10159。变体型↔
                // 变体型/文本/字节集/日期/类指针/数组等未取证形态保持原
                // 判据不变。
                bool mismatch = false;
                if (first.acceptable && second.acceptable && first.known &&
                    second.known) {
                    if (ref.tag == 669) {
                        // 数组只比较元素类型（定长/动态/维数不同的同元素
                        // 数组可交换），与 codegen 的 swap_types_compatible
                        // 保持同一判定。
                        mismatch = first.is_array != second.is_array ||
                                   first.code != second.code;
                    } else if (!first.is_array && !second.is_array) {
                        // 强制交换只比较数据尺寸（同一尺寸的异类型 ECL 能
                        // 编译但运行期崩溃，由 codegen 另行拒绝）。
                        mismatch = first.width != second.width;
                    }
                }
                if (mismatch) {
                    if (ref.tag == 669) {
                        add_call_error(
                            kSwapTypeMismatch, ref, target.name,
                            "错误(10157): \"交换变量\"命令的两个变量参数的"
                            "数据类型必须完全一致。",
                            loc, method_index);
                    } else {
                        add_call_error(
                            kSwapSizeMismatch, ref, target.name,
                            "错误(10159): \"交换变量\"命令的两个变量参数的"
                            "数据尺寸不一致。",
                            loc, method_index);
                    }
                    return;
                }
            }
        }

        // 2026-12-19（错误代码对拍）：`复制数组`（58）目标/源数组元素类型
        // 必须兼容；ECL 报 10044 源数组→目标数组（`复制数组(整数数组,
        // 文本数组)` 实测“不能将“文本型 数组”数据转换到“整数型 数组”
        // 数据。”）。
        if (target.kind == Target::Kind::Lib && !target.member &&
            ref.lib == 0 && ref.tag == 58 && explicit_count == 2 &&
            method_reachable(method_index)) {
            const std::uint32_t dst_pos = args.begin + start;
            const std::uint32_t src_pos = dst_pos + 1;
            if (src_pos < program_.arena.expr_children.size()) {
                const ast::ExprId dst_id =
                    program_.arena.expr_children[dst_pos];
                const ast::ExprId src_id =
                    program_.arena.expr_children[src_pos];
                ValueType dst = type_index_.infer(type_options_, dst_id);
                ValueType src = type_index_.infer(type_options_, src_id);
                if (dst.array && src.array && dst.code != 0 &&
                    src.code != 0 &&
                    dst.code != kReturnCheckUnknownType &&
                    src.code != kReturnCheckUnknownType &&
                    dst.code != kTypeGeneric && src.code != kTypeGeneric &&
                    dst.code != src.code) {
                    dst.array = true;
                    src.array = true;
                    dst.dims = 1;
                    src.dims = 1;
                    add_call_error(
                        kArgTypeMismatch, ref, target.name,
                        "错误(10044): 不能将“" +
                            type_index_.display_name(src, type_options_) +
                            "”数据转换到“" +
                            type_index_.display_name(dst, type_options_) +
                            "”数据。",
                        loc, method_index);
                    return;
                }
            }
        }

        // 成员命令未识别出接收者时，实参到参数表的下标偏移不可靠，
        // 只做数量检查，不做逐参形态/类型检查。
        if (target.member && !receiver_present) return;

        // B101e / B100-R4 Q1：krnln `是否为空`（命令号 203）判据与 bit16
        // 通用规则完全不同（tmp/b100r4/q1_203.tsv，ECL 1.2.5.7 实测）：
        //   * 通用型（ALL）实参                    → 10051（T1，保持）；
        //   * 可空的子程序参数变量                  → 接受；
        //   * 参数未设置“可空”                      → 10074（1 基参数序号）；
        //   * 字面量/数组字面量/调用/纯常量/文本/
        //     逻辑表达式                            → 10051；
        //   * 局部变量/数组成员/成员/数值表达式     → 10073。
        // 口径与 codegen `emit_inline_is_missing` 一致（可空标志位）。
        // 放在实参个数检查之后：个数错误仍优先按 ECL 10048/10045 报。
        if (target.kind == Target::Kind::Lib && ref.lib == 0 &&
            ref.tag == 203 && args.count >= 1) {
            const std::size_t arg_pos =
                static_cast<std::size_t>(args.begin) + start;
            if (arg_pos < program_.arena.expr_children.size()) {
                const ast::ExprId arg_id =
                    program_.arena.expr_children[arg_pos];
                if (arg_id != 0) {
                    const ValueType argument =
                        type_index_.infer(type_options_, arg_id);
                    if (argument.code == kTypeGeneric) {
                        add_call_error(
                            kGenericValueRequiredCode, ref, target.name,
                            "错误(10051): “是否为空”库命令的参数“欲测试的参数"
                            "变量”需要直接提供数组或非数组变量。",
                            loc, method_index);
                        return;
                    }
                    // 实参是否为当前方法的参数变量（按 TAG 在参数表内解析）。
                    const ast::VarDecl* param = nullptr;
                    std::uint32_t param_index = 0;
                    const ast::Expr* arg = ast::expr_at(program_, arg_id);
                    if (arg != nullptr &&
                        arg->kind == ast::ExprKind::RefExpr) {
                        const ast::Ref* arg_ref =
                            ast::ref_at(program_, arg->ref);
                        if (arg_ref != nullptr && arg_ref->bound != 0 &&
                            arg_ref->kind == ast::RefKind::Variable &&
                            current_method_index_ < program_.methods.size()) {
                            const ast::Method& method =
                                program_.methods[current_method_index_];
                            for (std::uint32_t k = 0; k < method.params.count;
                                 ++k) {
                                const std::uint32_t index =
                                    method.params.begin + k;
                                if (index >= program_.vars.size()) break;
                                if (program_.vars[index].tag != arg_ref->tag) {
                                    continue;
                                }
                                param = &program_.vars[index];
                                param_index = k;
                                break;
                            }
                        }
                    }
                    if (param != nullptr) {
                        if ((param->flags & 4u) == 0) {
                            add_call_error(
                                kIsMissingNotNullable, ref, target.name,
                                "错误(10074): “是否为空”命令测试的参数 " +
                                    std::to_string(param_index + 1) +
                                    " 没有设置“可空”标志。",
                                loc, method_index);
                            return;
                        }
                        // 可空参数：合法。继续让通用 bit16 分支按变量放行，
                        // 后续类型检查保持原口径。
                    } else {
                        // 非参数变量：区分“需要直接变量”的表达式形态
                        // （10051）与“不是子程序参数变量”（10073）。
                        bool needs_variable_form = false;
                        if (arg != nullptr) {
                            switch (arg->kind) {
                                case ast::ExprKind::Literal:
                                case ast::ExprKind::Array:
                                case ast::ExprKind::CallExpr:
                                    needs_variable_form = true;
                                    break;
                                case ast::ExprKind::Binary:
                                case ast::ExprKind::Unary:
                                    // 纯常量先折叠成字面量（10051）；文本/
                                    // 逻辑/日期/字节集结果同样 10051；
                                    // 数值表达式按“临时变量”归 10073。
                                    needs_variable_form =
                                        is_constant_expr_tree(arg_id, 0) ||
                                        argument.code == kTypeText ||
                                        argument.code == kTypeBool ||
                                        argument.code == kTypeDate ||
                                        argument.code == kTypeBinary;
                                    break;
                                default:
                                    break;
                            }
                        }
                        if (needs_variable_form) {
                            add_call_error(
                                kGenericValueRequiredCode, ref, target.name,
                                "错误(10051): “是否为空”库命令的参数“欲测试的"
                                "参数变量”需要直接提供数组或非数组变量。",
                                loc, method_index);
                        } else {
                            add_call_error(
                                kIsMissingParamOnly, ref, target.name,
                                "错误(10073): “是否为空”命令只能接收子程序"
                                "参数变量。",
                                loc, method_index);
                        }
                        return;
                    }
                }
            }
        }

        if (start > args.count) return;
        // C：多个“显式空且必填”的实参 ECL 只报一条，取**最后一个**空必填
        //（docs/reference/strict-param-checks.md §2/§11，`u_empty_both`
        //  `目标 (, )` → 只报 10043 参数 2）。这里记录最后一个下标，循环
        // 结束后按种类报一次；非空实参的 10044 类型检查仍逐条进行。
        std::int32_t last_empty_required = -1;
        for (std::uint32_t j = 0; j < explicit_count; ++j) {
            const ast::ExprId arg_id =
                program_.arena.expr_children[args.begin + start + j];
            if (arg_id == 0) continue;  // 省略的实参
            const ast::Expr* arg = ast::expr_at(program_, arg_id);
            if (arg == nullptr) continue;
            if (j >= declared) {
                // 变参多出来的实参：默认放行（如 `标准输出 (,"x")` 的
                // 省略实参）。唯一例外是 `多项选择`(202)：ECL 1.2.5.7 对
                // 变参位置的显式空实参报 10048，参数名取最后一个声明形参
                // （“待选择项数据”，R23-R2 实测 tmp/r23-r2/probes/
                // blank_choose）。仅按核心库命令 TAG 特判，不扩大到其它
                // varargs 命令。
                if (ref.kind == ast::RefKind::Core && ref.tag == 202 &&
                    arg->kind == ast::ExprKind::Literal &&
                    static_cast<ast::LitKind>(arg->lit_kind) ==
                        ast::LitKind::Empty) {
                    const std::string param =
                        declared != 0
                            ? param_spec(target, declared - 1).name
                            : std::string();
                    add_call_error(
                        kArgEmptyRequired, ref, target.name,
                        "“" + target.name + "”库命令的参数“" + param +
                            "”不能接受空数据。",
                        loc, method_index);
                }
                continue;
            }
            const ParamSpec spec = param_spec(target, j);

            // C88/C94/B98：语句型库命令实参（16 个 krnln 数据库命令的
            // 条件参数）。ECL 对声明为 0x80000008 的实参按**实际表达式
            // 类型**编组 12B MDATA（b98 §3/§4）：
            //   * 语句型值（8B {code, env}）以 dt=0x80000008 原样透传
            //     （形参/局部/成员/数组元素/参考/方法返回，b98 §4.1）；
            //   * 逻辑/整数/文本/字节集等简单值按实际 dt 急切传入
            //     （b98 §4.2）。
            // 方案 A（b98 §9.1）起两者都放行，由 codegen 按静态类型编组
            // 12B；只有“类型无法静态确定”仍拒绝——不静默猜测实参形态。
            if (target.kind == Target::Kind::Lib && spec.check_type &&
                (spec.type & ~0x20000000u) == kStatementTypeCode) {
                ValueType statement_arg =
                    type_index_.infer(type_options_, arg_id);
                // 空字面量数组 `{}`：ECL 在语句型实参位置同样按空字节集
                // 常量编组（OBJ 实测 push dt=0x80000005, lo=econst），
                // 而 infer 对空数组返回未知。按字节集标量补齐。
                if (statement_arg.code == kReturnCheckUnknownType &&
                    arg->kind == ast::ExprKind::Array &&
                    arg->kids.count == 0) {
                    statement_arg.code = kTypeBinary;
                    statement_arg.array = false;
                    statement_arg.array_literal = false;
                }
                const bool arg_known =
                    statement_arg.code != kReturnCheckUnknownType &&
                    statement_arg.code != 0;
                if (!arg_known) {
                    add_call_error(
                        kStatementLibArg, ref, target.name,
                        "“" + target.name + "”库命令的参数“" + spec.name +
                            "”为条件语句型：实参类型无法静态确定，不能编组 "
                            "12B MDATA。请显式声明实参类型。",
                        loc, method_index);
                    continue;
                }
                // B99 Q3：ECL 对语句型形参只接受系统基本类型标量；整个
                // 数组（ValueType::array）与结构/类（0x41/0x49）一律报
                // 10024。数组元素 `a[1]`、结构成员 `p.x`、字节集局部
                // 推断为标量/内置类型，不受影响。变体型（0x00010031）
                // ECL 是否 10024 尚未取证，这里不加码（保守放行）。
                //
                // B99 补充：数值元素字面量数组 `{1, 2}` 在语句型实参位置
                // ECL 按**字节集常量**编组（OBJ 实测 push dt=0x80000005，
                // 见 b99-diag-probes.md §4.4），不是“整个数组变量”，必须
                // 放行；文本/逻辑元素数组 `{"a"}`/`{真}` ECL 仍报 10024。
                // 两者都以 array_literal 标记，故再按元素类型区分。
                const bool numeric_array_literal =
                    statement_arg.array && statement_arg.array_literal &&
                    is_numeric_type_code(statement_arg.code);
                const std::uint32_t arg_space =
                    statement_arg.code & 0xFF000000u;
                if ((statement_arg.array && !numeric_array_literal) ||
                    arg_space == 0x41000000u || arg_space == 0x49000000u) {
                    add_call_error(
                        kStatementArgNotBasic, ref, target.name,
                        "子语句参数未返回数据或返回了非系统基本类型或数组型"
                        "数据。",
                        loc, method_index);
                    continue;
                }
            }

            if (arg->kind == ast::ExprKind::Literal &&
                static_cast<ast::LitKind>(arg->lit_kind) ==
                    ast::LitKind::Empty) {
                // 空实参 16：可空/带默认值参数允许；必填参数记录为“最后
                // 一个空必填”，循环结束后只报一条（用户 10043 参数序号 1
                // 基 / DLL 10056 参数序号 1 基 / 库命令 10048 参数名）。
                if (!spec.optional) {
                    last_empty_required = static_cast<std::int32_t>(j);
                }
                continue;
            }

            const ValueType actual = type_index_.infer(type_options_, arg_id);
            if (actual.void_call) {
                add_call_error(kReturnVoidValueCode, ref, target.name,
                               "用作提供参数数据的子语句未返回数据。", loc,
                               method_index);
                continue;
            }

            // 库命令形参 state bit2 RECEIVE_VAR（标量接收变量；不含
            // bit3/bit4 的数组/变量或数组形态）与循环变量同口径：
            //   * 实参须为直接非数组变量（数组元素/结构成员可），否则
            //     ECL 10049 `需要直接提供非数组变量。`；
            //   * 变量类型必须与形参声明完全一致，否则 ECL 10052
            //     `为“命令”库命令参数“参数”所提供变量的数据类型错误。`；
            //   * 非本库类型下标（高 16 位为 0）的形参按声明类型名/库类型
            //     校验（如 EDataStructure `取当前节点(节点)`）。
            // 空/省略实参已在上方按 10048/可空规则处理；krnln 循环头
            // 命令 7/9 由 ReturnChecker 的循环变量专用检查负责，不重复。
            if (target.kind == Target::Kind::Lib && target.command != nullptr &&
                j < target.command->args.size()) {
                const LibArg& lib_arg = target.command->args[j];
                const bool loop_header =
                    target.command->lib == 0 &&
                    (target.command->index == 7 ||
                     target.command->index == 9);
                const bool receive_var_only =
                    (lib_arg.state & 0x04u) != 0 &&
                    (lib_arg.state & 0x38u) == 0 && !spec.receive_all_data;
                if (receive_var_only && !loop_header) {
                    const auto report_not_var = [&]() {
                        add_call_error(
                            "ECL_10049", ref, target.name,
                            "错误(10049): “" + target.name +
                                "”库命令的参数“" + spec.name +
                                "”需要直接提供非数组变量。",
                            loc, method_index);
                    };
                    const auto report_wrong_var_type = [&]() {
                        add_call_error(
                            kLibArgVarTypeMismatch, ref, target.name,
                            "错误(10052): 为“" + target.name +
                                "”库命令参数“" + spec.name +
                                "”所提供变量的数据类型错误。",
                            loc, method_index);
                    };
                    const ast::VarDecl* recv_var = nullptr;
                    const DirectVar form =
                        direct_variable_form(arg_id, &recv_var);
                    bool handled = false;
                    if (form == DirectVar::No) {
                        if (!numeric_temp_expression(arg_id, nullptr)) {
                            report_not_var();
                            handled = true;
                        }
                        // 非常量数值算术表达式（`n＋1`/`－n`）被 ECL 当
                        // 临时数值，继续按类型比较报 10052（若不等）。
                    } else if (form == DirectVar::Yes) {
                        if (actual.array || actual.code == kTypeGeneric ||
                            (recv_var != nullptr &&
                             (recv_var->dims > 0 ||
                              (recv_var->flags & 8u) != 0 ||
                              (recv_var->type & 0x20000000u) != 0))) {
                            report_not_var();
                            handled = true;
                        }
                    }
                    if (!handled &&
                        actual.code != kReturnCheckUnknownType &&
                        actual.code != 0) {
                        const std::uint32_t declared = spec.type;
                        bool type_ok = true;
                        if (declared != 0 &&
                            declared != kTypeGeneric &&
                            (declared >> 16) == 0) {
                            const libmeta::DataTypeInfo* ti =
                                raw_library_arg_type(*target.command,
                                                     declared);
                            if (ti != nullptr) {
                                type_ok = matches_raw_library_arg_type(
                                    *target.command, declared, actual);
                            }
                        } else if (declared != 0 &&
                                   declared != kTypeGeneric) {
                            type_ok =
                                (actual.code & ~0x20000000u) ==
                                (declared & ~0x20000000u);
                        }
                        if (!type_ok) {
                            report_wrong_var_type();
                            handled = true;
                        }
                    }
                    if (handled) continue;
                }

                // 第三方库标量形参声明为本库类型表 1 基下标（高 16 位为 0；
                // 如 eCalc `复数相加(复数运算)`、EDataStructure
                // `加入节点(节点)`）：ECL 要求实参就是该库的该类型，否则
                // 10044（`不能将“整数型”数据转换到“复数运算”数据。`）。
                // 数组形态（state bit3/0x20）由后续数组分支处理。
                const std::uint32_t raw_decl = lib_arg.type;
                const bool raw_scalar_arg =
                    raw_decl != 0 && (raw_decl >> 16) == 0 &&
                    (lib_arg.state & 0x04u) == 0 && !spec.array &&
                    !spec.var_or_array && !spec.receive_all_data;
                if (raw_scalar_arg) {
                    const libmeta::DataTypeInfo* ti =
                        raw_library_arg_type(*target.command, raw_decl);
                    if (ti != nullptr &&
                        actual.code != kReturnCheckUnknownType &&
                        actual.code != 0 && !actual.void_call) {
                        const bool ok =
                            !actual.array &&
                            matches_raw_library_arg_type(
                                *target.command, raw_decl, actual);
                        if (!ok) {
                            const std::string src =
                                type_index_.display_name(actual,
                                                         type_options_);
                            const std::string dst =
                                ti->name.empty() ? std::string("库类型")
                                                 : ti->name;
                            add_call_error(
                                kArgTypeMismatch, ref, target.name,
                                "错误(10044): 不能将“" + src +
                                    "”数据转换到“" + dst + "”数据。",
                                loc, method_index);
                            continue;
                        }
                    }
                }
            }

            // B100/B102/T4b + B100-R3 Q3：数组目标/变量形参（.fne state
            // bit3/bit16）要求实参是直接变量：
            //   * RECEIVE_VAR_ARRAY：直接的具体类型数组变量，否则 10050；
            //   * RECEIVE_VAR_OR_ARRAY：直接变量（数组/非数组均可），否则
            //     10051。
            // 通用型实参（数组或非数组）沿用 T4b 的 10050/10051。字面量、
            // 数组字面量、数组元素 `a[1]`（对 bit3）与调用/算术等临时
            // 表达式都按 10050/10051 拒绝；未绑定/类型未知保守放行。
            // 各命令共用 generic_array_command_diag 的文案出口。
            if (target.kind == Target::Kind::Lib &&
                wants_direct_variable(spec)) {
                std::string code;
                std::string message;
                bool reject = false;
                if (actual.code == kTypeGeneric) {
                    reject = true;
                } else if (spec.receive_var_array) {
                    const ast::VarDecl* var = nullptr;
                    const DirectVar form = direct_variable_form(arg_id, &var);
                    if (form == DirectVar::No) {
                        reject = true;
                    } else if (form == DirectVar::Yes &&
                               receive_var_array_wrong_type(target, spec,
                                                            actual)) {
                        // B100-R4 Q2：直接变量但基类型不是形参的具体元素
                        // 类型（#64 取命令行：整数标量/数组/元素/形参）→
                        // 10052，码与文案逐字对齐 ECL。必须先于
                        // concrete_array_variable 的 10050 拒绝。
                        add_call_error(
                            kLibArgVarTypeMismatch, ref, target.name,
                            "错误(10052): 为“" + target.name +
                                "”库命令参数“" + spec.name +
                                "”所提供变量的数据类型错误。",
                            loc, method_index);
                        continue;
                    } else if (form == DirectVar::Yes &&
                               (var == nullptr ||
                                concrete_array_variable(*var) ==
                                    ArrayVarForm::Reject)) {
                        reject = true;
                    }
                } else {  // var_or_array（B100-R4 Q1：含数值算术临时值）
                    reject = var_or_array_form(arg_id) == DirectVar::No;
                }
                if (reject &&
                    generic_array_command_diag(target, spec, code, message)) {
                    add_call_error(code, ref, target.name, std::move(message),
                                   loc, method_index);
                    continue;
                }
            }

            // `加入成员`/`插入成员`（arg0 RECEIVE_VAR_ARRAY + 元素参数
            // RECEIVE_ALL_TYPE_DATA）：ECL 按 arg0 数组变量的元素类型检查
            // 元素实参：数组实参按“数组→元素数组”比较，标量按“→元素”比较。
            // 实测（2026-11-10）：
            //   加入成员(字节集数组, {3,4}) -> 10044
            //     “字节型 数组 → 字节集 数组”；
            //   加入成员(整数数组, {1,2}) / (整数数组, 1.5) / (文本数组, “a”)
            //     / (整数数组, {1.5,2}) / (文本数组, {"a","b"}) -> 接受；
            //   加入成员(整数数组, “a”) -> “文本型 → 整数型”；
            //   加入成员(结构数组, 1) -> “整数型 → 点”；
            //   不可达方法内不报（ECL 可达性门控）。
            if (target.kind == Target::Kind::Lib && j != 0 &&
                spec.receive_all_data && method_reachable(method_index)) {
                const ParamSpec first = param_spec(target, 0);
                const std::size_t first_pos =
                    static_cast<std::size_t>(args.begin) + start;
                const ast::ExprId first_id =
                    (start < args.count &&
                     first_pos < program_.arena.expr_children.size())
                        ? program_.arena.expr_children[first_pos]
                        : 0;
                std::uint32_t element = 0;
                if (first.receive_var_array && first_id != 0 &&
                    array_variable_element(first_id, element)) {
                    // ECL 把空字面量数组 `{}` 静态定型为“整数型 数组”：
                    // 加入成员(字节集数组, {}) -> 10044
                    // “整数型 数组 → 字节集 数组”（C1/C8 探针）。
                    // 显示名不能走 array_literal 的“字节型”规则，故
                    // array_literal=false。
                    ValueType actual_element = actual;
                    const ast::Expr* arg_expr = ast::expr_at(program_, arg_id);
                    if (arg_expr != nullptr &&
                        arg_expr->kind == ast::ExprKind::Array &&
                        arg_expr->kids.count == 0) {
                        actual_element.code = kTypeInt;
                        actual_element.array = true;
                        actual_element.array_literal = false;
                        actual_element.void_call = false;
                        actual_element.dims = 1;
                    }
                    ParamSpec element_spec;
                    element_spec.type = element;
                    // 实参是数组时 ECL 的目标名带“数组”后缀
                    //（“字节集 数组”）；标量时为元素类型名（“字节集”）。
                    element_spec.array = actual_element.array;
                    // B107：变体型元素数组的插入/加入值只接受变体型标量。
                    // ECL 1.2.5.7 实测（tmp/b107-variant ins_*/add_*）：
                    //   通用型/对象/字体/数据源/枚举库类型（显示“整数型”）
                    //   → 变体型 均报 10044。内置标量已由下方
                    //   value_type_assignable 拒绝；这里补通用型与库类型
                    //  （is_checkable_type_code 对库类型返回 false，旧逻辑会
                    //   保守放行）。未知/空白源仍保守放行。
                    if (element == kTypeVariant && !actual_element.array &&
                        actual_element.code != kTypeVariant &&
                        actual_element.code != kReturnCheckUnknownType &&
                        actual_element.code != 0) {
                        bool library_type = false;
                        bool enum_type = false;
                        if (type_options_.library_type_probe) {
                            const bind::LibraryTypeProbeResult info =
                                type_options_.library_type_probe(
                                    actual_element.code);
                            library_type = info.is_library_type;
                            enum_type = library_type && info.is_enum;
                        }
                        if (actual_element.code == kTypeGeneric ||
                            library_type ||
                            is_checkable_type_code(actual_element.code)) {
                            ValueType display = actual_element;
                            if (enum_type) display.code = kTypeInt;
                            add_type_mismatch(ref, target.name, element_spec,
                                              display, loc, method_index);
                            continue;
                        }
                    }
                    // B117：语句型（0x80000008）作为元素实参与普通标量实参
                    // 同口径——ECL 只接受同类/→通用型，到其它元素类型报
                    // 10044（`加入成员(整数数组, 语句型)` 实测）。
                    if (!is_checkable_type_code(element) ||
                        actual_element.code == kReturnCheckUnknownType ||
                        (!is_checkable_type_code(actual_element.code) &&
                         actual_element.code != kStatementTypeCode)) {
                        continue;  // 未建模类型（变体型/库类型）：放行
                    }
                    if (!value_type_assignable(actual_element, element,
                                               actual_element.array,
                                               &type_index_)) {
                        add_type_mismatch(ref, target.name, element_spec,
                                          actual_element, loc, method_index);
                    }
                    continue;  // 已按更精确的元素类型检查
                }
            }

            // RECEIVE_ALL_TYPE_DATA（state bit6）：接受任意基本类型及数组
            //（spec `调试输出`/`验证` 等明确允许数组；ECL 实测 client.e
            // 把文本数组传给该参数）。`加入成员` 的元素分支已在上方处理。
            if (spec.receive_all_data) continue;

            // 变量/数组皆可的参数（state bit16）：不按标量/数组判定。
            if (spec.var_or_array) continue;

            if (spec.array) {
                const ArrayState state = array_state(arg_id);
                if (state == ArrayState::No) {
                    // ECL 把“标量实参 → 数组形参”按普通类型不匹配报
                    // 10044：不能将“整数型”数据转换到“整数型 数组”数据。
                    add_type_mismatch(ref, target.name, spec, actual, loc,
                                      method_index);
                    continue;
                }
                // 元素类型码去掉数组标志位后再与实参元素类型比较。
                const std::uint32_t expected_element =
                    spec.type & ~0x20000000u;
                if (state == ArrayState::Yes && spec.check_type &&
                    actual.code != kReturnCheckUnknownType &&
                    ((is_checkable_type_code(spec.type) &&
                      is_checkable_type_code(actual.code)) ||
                     component_types_checkable(expected_element,
                                               actual.code)) &&
                    !value_type_assignable(actual, expected_element, true,
                                           &type_index_)) {
                    add_type_mismatch(ref, target.name, spec, actual, loc,
                                      method_index);
                    continue;
                }
                // W30：ECL 实测数组参考参数同样接受非左值（`{1, 2, 3}`
                // 等），由调用方在栈帧内构造临时数组块传地址、调用后随
                // 帧释放（codegen 的 emit_array_static_block +
                // emit_push_array_temp_slot 已实现该路径）。因此这里不再
                // 要求数组参考实参是左值。
                continue;
            }

            // B118：用户子程序的语句型（条件语句型 0x80000008）标量形参只
            // 接受系统基本类型标量；变体型/非枚举库类型/结构/类/数组变量
            // → 10024（tmp/b118 矩阵 g_stmt_from_variant/font 实测）。
            // 库命令的语句型形参语义不同（B98/B117 12B MDATA 编组），
            // 由上方分支处理，不在此列。
            if (target.kind == Target::Kind::User && spec.check_type &&
                !spec.array &&
                (spec.type & ~0x20000000u) == kStatementTypeCode &&
                actual.code != kReturnCheckUnknownType && actual.code != 0 &&
                !actual.void_call) {
                const bool basic =
                    !actual.array && !actual.array_literal &&
                    (is_builtin_type_code(actual.code) ||
                     is_numeric_type_code(actual.code) ||
                     actual.code == kStatementTypeCode);
                if (!basic) {
                    add_call_error(
                        kStatementArgNotBasic, ref, target.name,
                        "错误(10024): 子语句参数未返回数据或返回了非系统基本"
                        "类型或数组型数据。",
                        loc, method_index);
                }
                continue;
            }

            // W30：ECL 实测允许标量参考参数传非左值（字面量/表达式），
            // 由 codegen 分配临时槽传地址、调用后丢弃。数组参考仍要求
            // 左值（见上方数组分支），结构参考走结构参数 ABI。
            const std::uint32_t expected_code = spec.type & ~0x20000000u;
            // B117：语句型（0x80000008）作为标量实参也参与兼容矩阵——
            // ECL 只接受同类/→通用型，到其它内置标量报 10044
            // （`普通(语句型实参)`、`取文本长度(语句型)` 实测）。
            if (spec.check_type && actual.code != kReturnCheckUnknownType &&
                ((is_checkable_type_code(spec.type) &&
                  (is_checkable_type_code(actual.code) ||
                   actual.code == kStatementTypeCode)) ||
                 component_types_checkable(expected_code, actual.code)) &&
                !value_type_assignable(actual, expected_code, false,
                                       &type_index_)) {
                add_type_mismatch(ref, target.name, spec, actual, loc,
                                  method_index);
            }
        }
        // 报告“最后一个空必填”的那一条（循环内只记录、不逐条报）。
        if (last_empty_required >= 0) {
            const std::uint32_t index =
                static_cast<std::uint32_t>(last_empty_required);
            if (target.kind == Target::Kind::Lib) {
                add_call_error(
                    kArgEmptyRequired, ref, target.name,
                    "“" + target.name + "”库命令的参数“" +
                        param_spec(target, index).name + "”不能接受空数据。",
                    loc, method_index);
            } else if (target.kind == Target::Kind::Dll) {
                add_call_error(
                    kDllEmptyRequired, ref, target.name,
                    "“" + target.name + "”DLL命令的参数 " +
                        std::to_string(index + 1) + " 不能接受空数据。",
                    loc, method_index);
            } else {
                add_call_error(
                    kUserEmptyRequired, ref, target.name,
                    "“" + target.name + "”子程序的参数 " +
                        std::to_string(index + 1) + " 不能接受空数据。",
                    loc, method_index);
            }
        }
    }

    bool current_call_kind(const ast::NodeExtra* extra, std::uint8_t& kind) const {
        kind = extra != nullptr ? extra->call_kind : 0;
        return kind == static_cast<std::uint8_t>(ast::CallKind::ReceiverExpr) ||
               kind == static_cast<std::uint8_t>(ast::CallKind::ReceiverStmt);
    }

    // T4/T4b：`调用作 Member 基/接收者` 被提升为 CallKind::ChainMember，
    // 其 expr_a 是占位链基（RefExpr，绑定 TAG 0x0500FFFE），真实接收者/
    // 链基在 kids[0]。占位不是真实接收者，不能参与 10002/10123 或实参计数。
    bool is_self_placeholder(ast::ExprId expr_id) const {
        if (expr_id == 0) return false;
        const ast::Expr* expr = ast::expr_at(program_, expr_id);
        if (expr == nullptr || expr->kind != ast::ExprKind::RefExpr) {
            return false;
        }
        const ast::Ref* ref = ast::ref_at(program_, expr->ref);
        return ref != nullptr && ref->tag == 0x0500FFFEu;
    }

    // 链根是否为“裸接收者”（source 0x38 的 RefExpr；Member/Index 沿 expr_a
    // 透传，链式子调用沿 expr_a）。与 parse_e 的 is_bare_receiver 同口径。
    // binder 把“带显式接收者的调用”提升为占位链基时会给接收者链根写 0x38；
    // 而把“本来无接收者的自由子程序”提升为隐式 self 链（`f().m()`）时不会
    // 标记实参，实参链根仍是值上下文 0x1D。据此区分 kids[0] 是接收者还是
    // 真实实参。
    bool chain_root_is_bare_receiver(ast::ExprId id) const {
        for (int depth = 0; depth < 128 && id != 0; ++depth) {
            const ast::Expr* expr = ast::expr_at(program_, id);
            if (expr == nullptr) return false;
            if (expr->kind == ast::ExprKind::RefExpr) {
                return expr->source == 0x38;
            }
            if (expr->kind == ast::ExprKind::CallExpr) {
                const ast::NodeExtra* extra =
                    ast::extra_at(program_, expr->extra);
                if (extra == nullptr ||
                    static_cast<ast::CallKind>(extra->call_kind) !=
                        ast::CallKind::ChainMember) {
                    return false;
                }
                id = expr->expr_a;
                continue;
            }
            if (expr->kind != ast::ExprKind::Member &&
                expr->kind != ast::ExprKind::Index) {
                return false;
            }
            id = expr->expr_a;
        }
        return false;
    }

    // 解析调用“有效接收者”。ChainMember 的占位链基若其 kids[0] 是裸接收者
    // （显式接收者被提升进实参表首位），换成 kids[0] 并把 receiver_in_args
    // 置 true。`f()` 自由子程序被提升成隐式 self 链时 kids 全是真实实参，
    // 不能把首项当接收者（保持既有行为）。expr_a==0 的 ChainMember（模块
    // 克隆把占位清 0）是隐式 self，同样保持 receiver=expr_a=0。
    struct EffectiveReceiver {
        ast::ExprId receiver;
        bool in_args;
    };
    EffectiveReceiver resolve_receiver(std::uint8_t kind, ast::ExprId expr_a,
                                       ast::Range kids) const {
        if (kind == static_cast<std::uint8_t>(ast::CallKind::ChainMember) &&
            is_self_placeholder(expr_a)) {
            if (kids.count > 0 &&
                kids.begin < program_.arena.expr_children.size()) {
                const ast::ExprId first =
                    program_.arena.expr_children[kids.begin];
                if (chain_root_is_bare_receiver(first)) {
                    return {first, true};
                }
            }
            // 隐式 self 链：占位不是真实接收者，但不扣实参。
            return {expr_a, false};
        }
        const bool receiver_form =
            kind == static_cast<std::uint8_t>(ast::CallKind::ReceiverExpr) ||
            kind == static_cast<std::uint8_t>(ast::CallKind::ReceiverStmt);
        return {expr_a, receiver_form && receiver_in_args(expr_a, kids)};
    }

    // 接收者形态下，接收者可能仍占实参表首位（parse_e/parse_txt 的原始
    // 形态），也可能已被移除（官方 t2e 形态；模块导入克隆按此规范化）。
    // 后者不能再用 call_kind 推断“实参含接收者”，否则会少算一个实参。
    bool receiver_in_args(ast::ExprId receiver, ast::Range args) const {
        if (receiver == 0 || args.count == 0) return false;
        if (args.begin >= program_.arena.expr_children.size()) return false;
        if (args.count > program_.arena.expr_children.size() - args.begin) {
            return false;
        }
        return program_.arena.expr_children[args.begin] == receiver;
    }

    // 2026-12-19（错误代码对拍）：语句/表达式静态检查。
    // 均只在可达方法内报告（CallChecker::run 已按可达集过滤）。
    void add_stmt_error(const char* code, std::string message,
                        const ast::SourceLoc& loc,
                        std::uint32_t method_index) {
        BindDiagnostic diagnostic;
        diagnostic.code = code;
        diagnostic.message = std::move(message);
        diagnostic.file = loc.file_id != 0 ? text_of(program_, loc.file_id)
                                           : options_.source_name;
        diagnostic.line = loc.line;
        diagnostic.column = loc.column;
        diagnostic.method_index = method_index;
        diagnostic.method_tag = method_index < program_.methods.size()
                                    ? program_.methods[method_index].tag
                                    : 0;
        diagnostic.code_offset = loc.byte_offset;
        add_error(std::move(diagnostic));
    }

    // 数组变量判据（与 array_variable_element/形参标志一致）：声明维数 >0、
    // flags bit3（数组形参/数组标志）或类型码数组返回位。
    static bool var_is_array(const ast::VarDecl& var) {
        return var.dims > 0 || (var.flags & 8u) != 0 ||
               (var.type & 0x20000000u) != 0;
    }

    // `var[i]` 的基必须是数组/字节集（ECL 10031 变量指定格式错误）。
    void check_index_base(const ast::Expr& expr) {
        if (expr.expr_a == 0) return;
        const ast::Expr* base = ast::expr_at(program_, expr.expr_a);
        if (base == nullptr) return;
        // 嵌套下标只检查最内层基（a[i][j] 由内层 Index 负责）；ECL 对
        // 已声明数组的多层下标不报 10031。
        if (base->kind == ast::ExprKind::Index) return;
        if (base->kind != ast::ExprKind::RefExpr &&
            base->kind != ast::ExprKind::Member) {
            return;  // 调用结果/字面量等无法静态证明的基保守跳过
        }
        const ast::Ref* ref = ast::ref_at(program_, base->ref);
        if (ref == nullptr || ref->bound == 0 || ref->tag == 0) return;
        const std::uint32_t index =
            symbols_.var_index_for_tag(ref->tag, current_method_index_);
        if (index == UINT32_MAX || index >= program_.vars.size()) return;
        const ast::VarDecl& var = program_.vars[index];
        if (var_is_array(var)) return;
        if ((var.type & ~0x20000000u) == kTypeBinary) return;  // 字节集下标合法
        if (var.type == 0) return;  // 未声明类型：保守跳过
        BindDiagnostic diagnostic;
        diagnostic.code = "ECL_10031";
        diagnostic.name = text_of(program_, var.name);
        diagnostic.message = "错误(10031): 变量指定格式错误。";
        diagnostic.ref_kind = ast::RefKind::Variable;
        diagnostic.file = expr.loc.file_id != 0
                              ? text_of(program_, expr.loc.file_id)
                              : options_.source_name;
        diagnostic.line = expr.loc.line;
        diagnostic.column = expr.loc.column;
        diagnostic.method_index = current_method_index_;
        diagnostic.method_tag =
            current_method_index_ < program_.methods.size()
                ? program_.methods[current_method_index_].tag
                : 0;
        diagnostic.code_offset = expr.loc.byte_offset;
        add_error(std::move(diagnostic));
    }

    // 赋值目标必须是变量/成员/数组成员或下标；ECL 10051（调用结果为
    // 无返回值时为 10066）。
    void check_assign_target(const ast::Stmt& stmt) {
        if (stmt.expr_a == 0) return;
        const ast::Expr* lhs = ast::expr_at(program_, stmt.expr_a);
        if (lhs == nullptr) return;
        switch (lhs->kind) {
            case ast::ExprKind::RefExpr:
            case ast::ExprKind::Member:
            case ast::ExprKind::Index:
                return;
            case ast::ExprKind::CallExpr: {
                const ValueType value =
                    type_index_.infer(type_options_, stmt.expr_a);
                if (value.void_call) {
                    add_stmt_error(
                        "ECL_10066",
                        "错误(10066): 用作提供参数数据的子语句未返回数据。",
                        stmt.loc, current_method_index_);
                } else {
                    add_stmt_error(
                        "ECL_10051",
                        "错误(10051): “赋值”库命令的参数“被赋值的变量或变量数组”"
                        "需要直接提供数组或非数组变量。",
                        stmt.loc, current_method_index_);
                }
                return;
            }
            case ast::ExprKind::Literal:
            case ast::ExprKind::Binary:
            case ast::ExprKind::Unary:
            case ast::ExprKind::Array:
                add_stmt_error(
                    "ECL_10051",
                    "错误(10051): “赋值”库命令的参数“被赋值的变量或变量数组”"
                    "需要直接提供数组或非数组变量。",
                    stmt.loc, current_method_index_);
                return;
            case ast::ExprKind::RawExpr:
                return;
        }
    }

    // 连续赋值目标必须是左值（非左值 ECL/emit 均拒绝）。
    void check_chain_targets(const ast::Stmt& stmt) {
        for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
            const std::uint64_t pos =
                static_cast<std::uint64_t>(stmt.kids.begin) + i;
            if (pos >= program_.arena.expr_children.size()) break;
            const ast::ExprId id = program_.arena.expr_children[pos];
            const ast::Expr* lhs = ast::expr_at(program_, id);
            if (lhs == nullptr) continue;
            switch (lhs->kind) {
                case ast::ExprKind::RefExpr:
                case ast::ExprKind::Member:
                case ast::ExprKind::Index:
                case ast::ExprKind::RawExpr:
                    continue;
                case ast::ExprKind::CallExpr: {
                    const ValueType value =
                        type_index_.infer(type_options_, id);
                    if (value.void_call) {
                        add_stmt_error(
                            "ECL_10066",
                            "错误(10066): 用作提供参数数据的子语句未返回数据。",
                            stmt.loc, current_method_index_);
                    } else {
                        add_stmt_error(
                            "ECL_10051",
                            "错误(10051): “连续赋值”库命令的参数“被赋值的变量"
                            "或变量数组”需要直接提供数组或非数组变量。",
                            stmt.loc, current_method_index_);
                    }
                    continue;
                }
                case ast::ExprKind::Literal:
                case ast::ExprKind::Binary:
                case ast::ExprKind::Unary:
                case ast::ExprKind::Array:
                    add_stmt_error(
                        "ECL_10051",
                        "错误(10051): “连续赋值”库命令的参数“被赋值的变量或"
                        "变量数组”需要直接提供数组或非数组变量。",
                        stmt.loc, current_method_index_);
                    continue;
            }
        }
    }

    void enter_expr(ast::ExprId, const ast::Expr& expr) override {
        if (expr.kind == ast::ExprKind::Index) check_index_base(expr);
    }

    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        switch (stmt.kind) {
            case ast::StmtKind::Loop:
                ++loop_depth_;
                return;
            case ast::StmtKind::Break:
                if (loop_depth_ == 0) {
                    add_stmt_error(
                        "ECL_10068",
                        "错误(10068): “跳出循环”语句只能在循环中使用。",
                        stmt.loc, current_method_index_);
                }
                return;
            case ast::StmtKind::Continue:
                if (loop_depth_ == 0) {
                    add_stmt_error(
                        "ECL_10067",
                        "错误(10067): “到循环尾”语句只能在循环中使用。",
                        stmt.loc, current_method_index_);
                }
                return;
            case ast::StmtKind::Return:
                if (stmt.kids.count > 1) {
                    add_stmt_error(
                        "ECL_10045",
                        "错误(10045): 调用库命令“返回”时传递了过多的参数。",
                        stmt.loc, current_method_index_);
                }
                return;
            case ast::StmtKind::Assign:
                check_assign_target(stmt);
                return;
            case ast::StmtKind::AssignChain:
                check_chain_targets(stmt);
                return;
            default:
                return;
        }
    }

    void leave_expr(ast::ExprId expr_id, const ast::Expr& expr) override {
        if (expr.kind != ast::ExprKind::CallExpr) return;
        const auto* extra = ast::extra_at(program_, expr.extra);
        if (const ast::Ref* ref = ast::ref_at(program_, expr.ref)) {
            std::uint8_t kind = 0;
            current_call_kind(extra, kind);
            const EffectiveReceiver recv =
                resolve_receiver(kind, expr.expr_a, expr.kids);
            check_call(
                *ref, recv.receiver, expr.kids, expr.loc, current_method_index_,
                recv.in_args, extra != nullptr ? extra->member_style : 0);
        }
        (void)expr_id;
    }

    void leave_stmt(ast::StmtId stmt_id, const ast::Stmt& stmt) override {
        if (stmt.kind == ast::StmtKind::Loop && loop_depth_ > 0) {
            --loop_depth_;
        }
        if (stmt.kind != ast::StmtKind::CallStmt) return;
        if (const ast::Ref* ref = ast::ref_at(program_, stmt.ref)) {
            const auto* extra = ast::extra_at(program_, stmt.extra);
            std::uint8_t kind = 0;
            current_call_kind(extra, kind);
            const EffectiveReceiver recv =
                resolve_receiver(kind, stmt.expr_a, stmt.kids);
            check_call(
                *ref, recv.receiver, stmt.kids, stmt.loc, current_method_index_,
                recv.in_args, extra != nullptr ? extra->member_style : 0);
        }
        (void)stmt_id;
    }
};
// ---------- W13c / 自赋值：check 与 .e → exe 共用的严格诊断 ----------

// ECL 10092：不能将变量自身赋值给自身（x ＝ x / p ＝ p）。
const char* const kSelfAssign = "ECL_10092";

void push_diagnostic(BindResult& result, BindDiagnostic diagnostic) {
    if (diagnostic.severity == Severity::Error) {
        ++result.stats.errors;
    } else {
        ++result.stats.warnings;
    }
    result.diagnostics.push_back(std::move(diagnostic));
}

// W30：显式常量 TAG（文本工程 `.常量 ... ' @TAG:XXXXXXXX`）。
// ECL 对 bits28..31 或 bits0..23 为 0 的常量 TAG 不做正常诊断：引用该常量
// 的 .e 在编译期打印 `错误(10040): 未定义错误。` 并异常退出（实测退出码
// -5）。ecxx 在绑定期给出明确诊断，避免产出 ECL 无法编译的 .e；e2t/t2e
// 使用的高字节非 0、低 24 位非 0 的合法 TAG（如 0x18000001）不受影响。
// 结论来源：W30 探针（0x18000000 / 0x18000001 / 0x1800000A / 0x17000000 /
// 0x80000001 / 0x90000001 / 0x81000000 / 0xFEFFFFFF 等，2026-11-09 实测）。
const char* const kExplicitTag = "BIND_EXPLICIT_TAG";

bool constant_tag_supported(std::uint32_t tag) noexcept {
    return (tag & 0x0F000000u) != 0 && (tag & 0x00FFFFFFu) != 0;
}

// text_ast=true：文本 AST。未显式声明 TAG 的常量使用 1..N 占位 TAG
//（parse_txt 分配，bind 会重新编号），高字节 0 的占位值不参与校验；显式
// TAG 由 parse_txt 原样保存，高字节必非 0。false：已绑定 .e 的最终 TAG
// 全部参与校验。
// ECL 只在常量被**引用**时才因非法 TAG 异常退出（未引用的非法 TAG 常量
// 可以编译通过，2026-11-09 实测），因此这里也只对存在引用的常量报错。
void report_invalid_constant_tags(const ast::Program& program,
                                  const BindOptions& options,
                                  BindResult& result, bool text_ast) {
    std::unordered_map<std::string, std::vector<std::size_t>> by_name;
    std::unordered_map<std::uint32_t, std::vector<std::size_t>> by_tag;
    std::vector<const ast::ConstDecl*> bad;
    for (const ast::ConstDecl& constant : program.consts) {
        if (constant.tag == 0) continue;
        if (text_ast && constant.tag < 0x01000000u) continue;
        if (constant_tag_supported(constant.tag)) continue;
        const std::size_t index = bad.size();
        bad.push_back(&constant);
        by_name[text_of(program, constant.name)].push_back(index);
        by_tag[constant.tag].push_back(index);
    }
    if (bad.empty()) return;
    std::vector<bool> referenced(bad.size(), false);
    for (const ast::Ref& ref : program.arena.refs) {
        const auto by_ref_name =
            ref.name != 0 ? by_name.find(text_of(program, ref.name))
                          : by_name.end();
        if (by_ref_name != by_name.end()) {
            for (const std::size_t index : by_ref_name->second) {
                referenced[index] = true;
            }
        }
        if (ref.tag == 0) continue;
        const auto by_ref_tag = by_tag.find(ref.tag);
        if (by_ref_tag == by_tag.end()) continue;
        for (const std::size_t index : by_ref_tag->second) {
            referenced[index] = true;
        }
    }
    for (std::size_t i = 0; i < bad.size(); ++i) {
        if (!referenced[i]) continue;
        const ast::ConstDecl& constant = *bad[i];
        BindDiagnostic diagnostic;
        diagnostic.code = kExplicitTag;
        diagnostic.name = text_of(program, constant.name);
        diagnostic.message =
            "常量「" + diagnostic.name + "」的显式 TAG " +
            hex_tag(constant.tag) +
            " 无效：ECL 编译引用该常量的 .e 时异常退出（错误(10040): "
            "未定义错误，退出码 -5）；有效 TAG 的 bits28-31 与 bits0-23 "
            "都必须非 0";
        diagnostic.file = constant.loc.file_id != 0
                              ? text_of(program, constant.loc.file_id)
                              : options.source_name;
        diagnostic.line = constant.loc.line;
        diagnostic.column = constant.loc.column;
        diagnostic.code_offset = constant.loc.byte_offset;
        push_diagnostic(result, std::move(diagnostic));
    }
}

// W13c：伪装代码（无 TAG 文本行 / RawStmt）在严格编译中是硬错误。
// t2e 容错时降级为 warning（parse_txt 已给出 warning）。
// imported_stmt_begin：导入区语句的起始下标（0 基，SIZE_MAX = 无导入）。
// 模块来自第三方预编译 `.ec`，解析缺口不是消费者源码错误（与 exe 的
// 导入方法排除口径一致）。
void report_disguised_code(
    const ast::Program& program, const BindOptions& options,
    BindResult& result,
    std::size_t imported_stmt_begin = static_cast<std::size_t>(-1),
    const std::vector<std::uint8_t>* reachable = nullptr) {
    // C19-6（D-a）：先标记“属于任一方法体”的语句（不区分可达）。eager
    // 模块导入的 clone_arena 会把未被任何导入方法引用的模块语句复制进
    // 消费者 arena；这些孤儿节点不参与发射，不是消费者源码，也不应产生
    // 伪装代码诊断（模块解析缺口另有汇总 warning）。
    // G-C：导入模块方法体来自第三方预编译 `.ec`，其语句不再遍历/归属
    // （绝对位于导入区，主循环按 imported_stmt_begin 跳过）。
    std::unordered_set<std::uint32_t> imported_methods(
        options.imported_method_tags.begin(), options.imported_method_tags.end());
    std::vector<std::uint8_t> stmt_owned;
    {
        class StmtOwnScan final : public ast::RecursiveVisitor {
        public:
            StmtOwnScan(const ast::Program& program,
                        std::vector<std::uint8_t>& marks)
                : ast::RecursiveVisitor(program), marks_(marks) {}

            void enter_stmt(ast::StmtId id, const ast::Stmt&) override {
                if (id >= 1 && id <= marks_.size()) {
                    marks_[id - 1] = 1;
                }
            }

        private:
            std::vector<std::uint8_t>& marks_;
        };
        stmt_owned.assign(program.arena.stmts.size(), 0);
        StmtOwnScan scan(program, stmt_owned);
        for (const ast::Method& method : program.methods) {
            if (!imported_methods.empty() &&
                imported_methods.count(method.tag) != 0) {
                continue;
            }
            scan.reset();
            scan.visit_stmt(method.body);
        }
    }

    // G-C 快速返回：消费区没有可诊断语句（非 0x20 注释的 TextCode /
    // RawStmt）时不必再建可达性表——主循环不可能产出任何诊断。
    {
        const std::size_t candidate_limit =
            std::min(imported_stmt_begin, stmt_owned.size());
        bool has_candidate = false;
        for (std::size_t i = 0; i < candidate_limit; ++i) {
            if (stmt_owned[i] == 0) continue;
            const ast::Stmt& stmt = program.arena.stmts[i];
            if (stmt.kind != ast::StmtKind::TextCode &&
                stmt.kind != ast::StmtKind::RawStmt) {
                continue;
            }
            if (stmt.kind == ast::StmtKind::TextCode &&
                ast::text_code_flags(program, stmt) == 0x0020u) {
                continue;
            }
            has_candidate = true;
            break;
        }
        if (!has_candidate) return;
    }

    // B16-7：check 的可达性门控。语句句柄 → 所属方法是否可达；不属于
    // 任何方法体的孤儿语句（模块克隆后遗留、不参与发射）按不可达处理。
    std::vector<std::uint8_t> stmt_reachable;
    if (options.disguised_reachable_only && reachable != nullptr &&
        reachable->size() == program.methods.size()) {
        class StmtReachScan final : public ast::RecursiveVisitor {
        public:
            StmtReachScan(const ast::Program& program,
                          std::vector<std::uint8_t>& marks)
                : ast::RecursiveVisitor(program), marks_(marks) {}

            void set_method_reachable(bool value) { value_ = value; }

            void enter_stmt(ast::StmtId id, const ast::Stmt&) override {
                if (id >= 1 && id <= marks_.size()) {
                    marks_[id - 1] = value_ ? 1 : 0;
                }
            }

        private:
            std::vector<std::uint8_t>& marks_;
            bool value_ = true;
        };
        stmt_reachable.assign(program.arena.stmts.size(), 0);
        StmtReachScan scan(program, stmt_reachable);
        for (std::size_t i = 0; i < program.methods.size(); ++i) {
            // 导入方法与 stmt_owned 同口径跳过；其语句本就不在诊断范围。
            if (!imported_methods.empty() &&
                imported_methods.count(program.methods[i].tag) != 0) {
                continue;
            }
            scan.reset();
            scan.set_method_reachable((*reachable)[i] != 0);
            scan.visit_stmt(program.methods[i].body);
        }
    }
    for (std::size_t index = 0; index < program.arena.stmts.size();
         ++index) {
        // G-C：导入区从 imported_stmt_begin 起连续追加（1 基句柄语义：
        // index + 1 > begin 即 index >= begin）。
        if (index + 1 > imported_stmt_begin) continue;
        // C19-6（D-a）：不属于任何方法体的孤儿节点不报（含 --strict-all）。
        if (index >= stmt_owned.size() || stmt_owned[index] == 0) continue;
        const ast::Stmt& stmt = program.arena.stmts[index];
        if (stmt.kind != ast::StmtKind::TextCode &&
            stmt.kind != ast::StmtKind::RawStmt) {
            continue;
        }
        // 0x20 注释/调试文本行：ECL 不编译、不产生指令，不是伪装代码。
        if (stmt.kind == ast::StmtKind::TextCode &&
            ast::text_code_flags(program, stmt) == 0x0020u) {
            continue;
        }
        const bool text_code = stmt.kind == ast::StmtKind::TextCode;
        BindDiagnostic diagnostic;
        diagnostic.code = kDisguisedCode;
        diagnostic.name = text_code ? text_of(program, stmt.text)
                                    : std::string("<RawStmt>");
        diagnostic.message =
            std::string("伪装代码：") +
            (text_code ? "无 TAG 文本行" : "无法解析的语句（RawStmt）") +
            "，严格编译拒绝";
        diagnostic.file = stmt.loc.file_id != 0
                              ? text_of(program, stmt.loc.file_id)
                              : options.source_name;
        diagnostic.line = stmt.loc.line;
        diagnostic.column = stmt.loc.column;
        diagnostic.code_offset = stmt.offset;
        const bool reachable_stmt =
            stmt_reachable.empty() ||
            (index < stmt_reachable.size() && stmt_reachable[index] != 0);
        if (options.tolerant) {
            diagnostic.severity = Severity::Warning;
        } else if (reachable_stmt) {
            diagnostic.severity = Severity::Error;
        } else {
            diagnostic.severity = Severity::Warning;
            diagnostic.message =
                std::string("伪装代码：") +
                (text_code ? "无 TAG 文本行"
                           : "无法解析的语句（RawStmt）") +
                "，不可达代码未参与编译（--strict-all 可升级为错误）";
        }
        push_diagnostic(result, std::move(diagnostic));
    }
}

// ---------- B98：可达性（含 `&方法` 目标作为编译根） ----------
//
// ECL 1.2.5.7 只对实际参与编译（可达）的方法报 10092 / `&方法` 形参错误；
// 被 `&` 取址的方法本身算编译根（docs/reference/b98-misc-probes.md §2.6）。
// compute_reachable_methods 只沿调用图传播，不含 `&方法` 目标；这里在同一
// 集合上补一次“调用 + 取地址”闭包，供 10092 / SubPtr / CallChecker /
// check_returns 共用（B100 Q3：ECL 把 `&f` 目标当作编译根）。调用方在构造
// ReturnCheckOptions.reachable 前先并入该闭包，因此本函数内的重复计算是
// 幂等的。
class MethodRefUsageScan final : public ast::RecursiveVisitor {
public:
    explicit MethodRefUsageScan(const ast::Program& program)
        : RecursiveVisitor(program) {}

    void collect(ast::StmtId body, std::vector<std::uint32_t>& tags) {
        tags_.clear();
        reset();
        visit_stmt(body);
        tags.swap(tags_);
    }

    // 非空时把方法体里每个引用句柄标成当前方法的可达标志（1 基下标）。
    void set_ref_marks(std::vector<std::uint8_t>* marks, std::uint8_t value) {
        ref_marks_ = marks;
        ref_value_ = value;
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
        if (id == 0) return;
        if (ref_marks_ != nullptr && id < ref_marks_->size()) {
            (*ref_marks_)[id] = ref_value_;
        }
        if (ref_marks_ != nullptr) return;  // 只打标模式不收集 TAG
        const ast::Ref* ref = ast::ref_at(program(), id);
        if (ref == nullptr || ref->bound == 0 || ref->tag == 0) return;
        if (ref->kind != ast::RefKind::Method &&
            ref->kind != ast::RefKind::SubPtr) {
            return;
        }
        tags_.push_back(ref->tag);
    }

    std::vector<std::uint32_t> tags_;
    std::vector<std::uint8_t>* ref_marks_ = nullptr;
    std::uint8_t ref_value_ = 0;
};

void clear_imported_reachable(const ast::Program& program,
                              const BindOptions& options,
                              std::vector<std::uint8_t>& reachable) {
    if (options.imported_method_tags.empty()) return;
    const std::unordered_set<std::uint32_t> imported(
        options.imported_method_tags.begin(),
        options.imported_method_tags.end());
    for (std::size_t i = 0; i < program.methods.size() &&
                            i < reachable.size();
         ++i) {
        if (imported.find(program.methods[i].tag) != imported.end()) {
            reachable[i] = 0;
        }
    }
}

// base 为调用图可达集合；返回 base ∪ 可达方法里 `&方法` 目标的调用闭包。
// skip_method_tags（导入模块方法）不再作为根，也不会被扫描。
std::vector<std::uint8_t> method_reachability_with_subptr(
    const ast::Program& program, const std::vector<std::uint8_t>& base,
    const std::unordered_set<std::uint32_t>* skip_method_tags) {
    std::vector<std::uint8_t> reachable = base;
    if (reachable.size() != program.methods.size()) return reachable;
    std::unordered_map<std::uint32_t, std::uint32_t> method_by_tag;
    method_by_tag.reserve(program.methods.size());
    for (std::uint32_t i = 0; i < program.methods.size(); ++i) {
        const std::uint32_t tag = program.methods[i].tag;
        if (tag == 0) continue;
        if (skip_method_tags != nullptr &&
            skip_method_tags->find(tag) != skip_method_tags->end()) {
            continue;
        }
        method_by_tag.emplace(tag, i);
    }
    std::vector<std::uint32_t> queue;
    queue.reserve(program.methods.size());
    for (std::uint32_t i = 0; i < reachable.size(); ++i) {
        if (reachable[i] != 0) queue.push_back(i);
    }
    MethodRefUsageScan scan(program);
    std::vector<std::uint32_t> tags;
    while (!queue.empty()) {
        const std::uint32_t index = queue.back();
        queue.pop_back();
        scan.collect(program.methods[index].body, tags);
        for (const std::uint32_t tag : tags) {
            const auto found = method_by_tag.find(tag);
            if (found == method_by_tag.end()) continue;
            if (reachable[found->second] != 0) continue;
            reachable[found->second] = 1;
            queue.push_back(found->second);
        }
    }
    return reachable;
}

// 引用句柄（1 基）→ 出现该引用的方法是否可达。只在可达方法体内打 1。
std::vector<std::uint8_t> reachable_ref_marks(
    const ast::Program& program, const std::vector<std::uint8_t>& reachable) {
    std::vector<std::uint8_t> marks(program.arena.refs.size() + 1, 0);
    if (reachable.size() != program.methods.size()) return marks;
    MethodRefUsageScan scan(program);
    for (std::uint32_t i = 0; i < program.methods.size(); ++i) {
        if (reachable[i] == 0) continue;
        scan.reset();
        scan.set_ref_marks(&marks, 1);
        scan.visit_stmt(program.methods[i].body);
    }
    scan.set_ref_marks(nullptr, 0);
    return marks;
}

// ECL 10092 实测规则（D:\e\ecl 1.2.5.7，docs/reference/b98-misc-probes.md）：
//   - 局部变量/参数/全局变量/程序集变量 `v ＝ v`、结构整体 `p ＝ p` 报 10092；
//   - `v ＝ v × 1`、`v ＝ 1 × v`、`v ＝ v ÷ 1` 及常量折叠后等价的嵌套形态
//     同样报（ECL 的 ×1/÷1 恒等消除把 RHS 化简成目标自身，再撞自赋值检查）；
//   - `v ＝ v × 2`、`v ＝ v × 0`、`v ＝ v ＋ 0`、`v ＝ v － 0`、
//     `v ＝ v － (2 － 2)`、`v ＝ 1 ÷ v` 不报；
//   - `v ＝ v ＋ (2 － 2)`、`v ＝ v ＋ 0 × 1` 报（+ 折叠零，但 `v ＋ 字面量`
//     的 C88 自加减优化例外：`v ＋ 0`、`v ＋ 0 ＋ 0` 不报）；
//   - 结构/类成员 `p.a`、数组元素 `a [1]` 不参与（LHS 必须是整变量）。
constexpr std::uint16_t kSelfMulOp = 15;
constexpr std::uint16_t kSelfDivOp = 16;
constexpr std::uint16_t kSelfIntDivOp = 17;
constexpr std::uint16_t kSelfModOp = 18;
constexpr std::uint16_t kSelfAddOp = 19;
constexpr std::uint16_t kSelfSubOp = 20;
constexpr std::uint16_t kSelfNegOp = 21;

std::uint32_t self_op_of(const ast::Program& program, const ast::Expr& expr) {
    if (expr.u16a != 0) return expr.u16a;
    const ast::Ref* ref = ast::ref_at(program, expr.ref);
    return ref == nullptr ? 0u : ref->tag;
}

ast::ExprId self_child(const ast::Program& program, const ast::Expr& expr,
                       std::size_t index) {
    if (index >= expr.kids.count) return 0;
    const std::uint64_t at =
        static_cast<std::uint64_t>(expr.kids.begin) + index;
    if (at >= program.arena.expr_children.size()) return 0;
    return program.arena.expr_children[static_cast<std::size_t>(at)];
}

// 常量 TAG → 数值（仅 Int/Double）。ECL 对 `v ＝ v × #常量` 的 ×1/÷1 恒等
// 消除同样先折常量（b99-diag-probes.md Q1）：`“1”`/`“1.0”` 报 10092，
// `真`（Bool）/文本常量不参与折叠（ECL 报 10044；ecxx 的数值运算 10044
// 规则由 Q2 单独补齐，本处只保证不误报 10092）。
// 逻辑/文本/日期/资源常量一律返回 nullopt。
std::optional<double> self_const_number(
    const ast::Program& program,
    const std::unordered_map<std::uint32_t, std::uint32_t>& const_by_tag,
    std::uint32_t tag) {
    if (tag == 0) return std::nullopt;
    const auto found = const_by_tag.find(tag);
    if (found == const_by_tag.end() || found->second >= program.consts.size()) {
        return std::nullopt;
    }
    const ast::ConstDecl& decl = program.consts[found->second];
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

// 直接数值常量：字面量 Int/Double，或值为数值的 `#常量` 引用。ECL 的
// C88 自加/自减优化按“立即数”判定：`v ＋ 0`、`v ＋ #零(0)` 不报 10092；
// 由子表达式折叠出的 0（`v ＋ (2 － 2)`）不是立即数，仍报
// （b99-diag-probes.md Q1 补充实测）。字面量与常量共用本判定。
bool is_numeric_immediate(
    const ast::Program& program, ast::ExprId id,
    const std::unordered_map<std::uint32_t, std::uint32_t>* const_by_tag) {
    const ast::Expr* expr = ast::expr_at(program, id);
    if (expr == nullptr) return false;
    if (expr->kind == ast::ExprKind::RefExpr) {
        const ast::Ref* ref = ast::ref_at(program, expr->ref);
        if (ref == nullptr || ref->bound == 0 ||
            ref->kind != ast::RefKind::Constant || const_by_tag == nullptr) {
            return false;
        }
        return self_const_number(program, *const_by_tag, ref->tag).has_value();
    }
    if (expr->kind != ast::ExprKind::Literal) return false;
    const auto kind = static_cast<ast::LitKind>(expr->lit_kind);
    if (kind == ast::LitKind::Int || kind == ast::LitKind::Double) return true;
    if (kind == ast::LitKind::Const && const_by_tag != nullptr) {
        const ast::Ref* ref = ast::ref_at(program, expr->ref);
        if (ref == nullptr || ref->bound == 0) return false;
        return self_const_number(program, *const_by_tag, ref->tag).has_value();
    }
    return false;
}

// 纯常量子树的数值折叠（不含变量/调用）。文本 AST 的 `1` 是 Double，
// `.e` 可能是 Int，两者都接受；常量引用（Literal/Const 与未归一化的
// RefExpr/Constant）按 TAG 折成数值。
std::optional<double> self_fold_number(
    const ast::Program& program, ast::ExprId id, std::uint32_t depth,
    const std::unordered_map<std::uint32_t, std::uint32_t>& const_by_tag) {
    if (id == 0 || depth > 64) return std::nullopt;
    const ast::Expr* expr = ast::expr_at(program, id);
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
            const ast::Ref* ref = ast::ref_at(program, expr->ref);
            if (ref == nullptr || ref->bound == 0) return std::nullopt;
            return self_const_number(program, const_by_tag, ref->tag);
        }
        return std::nullopt;
    }
    if (expr->kind == ast::ExprKind::RefExpr) {
        // txt 工程在 check_self_assignment 时尚未把 `#常量` 归一化为
        // Literal/Const（bind.cpp 随后统一改写），这里按常量引用处理。
        const ast::Ref* ref = ast::ref_at(program, expr->ref);
        if (ref == nullptr || ref->bound == 0 ||
            ref->kind != ast::RefKind::Constant) {
            return std::nullopt;
        }
        return self_const_number(program, const_by_tag, ref->tag);
    }
    if (expr->kind == ast::ExprKind::Unary) {
        if (self_op_of(program, *expr) != kSelfNegOp) return std::nullopt;
        auto operand =
            self_fold_number(program, self_child(program, *expr, 0), depth + 1,
                             const_by_tag);
        if (!operand.has_value()) return std::nullopt;
        return -*operand;
    }
    if (expr->kind != ast::ExprKind::Binary) return std::nullopt;
    auto left = self_fold_number(program, self_child(program, *expr, 0),
                                 depth + 1, const_by_tag);
    auto right = self_fold_number(program, self_child(program, *expr, 1),
                                  depth + 1, const_by_tag);
    if (!left.has_value() || !right.has_value()) return std::nullopt;
    switch (self_op_of(program, *expr)) {
        case kSelfAddOp:
            return *left + *right;
        case kSelfSubOp:
            return *left - *right;
        case kSelfMulOp:
            return *left * *right;
        case kSelfDivOp:
            if (*right == 0.0) return std::nullopt;
            return *left / *right;
        case kSelfIntDivOp:
            if (*right == 0.0) return std::nullopt;
            return std::trunc(*left / *right);
        case kSelfModOp: {
            if (*right == 0.0) return std::nullopt;
            return std::fmod(*left, *right);
        }
        default:
            return std::nullopt;
    }
}

// RHS 是否是“赋值目标 + 字面量常量”的加减链：ECL 的 C88 自加减优化只吃
// 这种形态（`v ＋ 0`、`v ＋ 0 ＋ 0`、`(v ＋ 0) ＋ 0`），不进 10092 判定。
bool is_target_addsub_literal_chain(
    const ast::Program& program, ast::ExprId id, const ast::Ref* lhs_ref,
    std::uint32_t depth,
    const std::unordered_map<std::uint32_t, std::uint32_t>* const_by_tag);

bool same_whole_variable(const ast::Program& program, ast::ExprId id,
                         const ast::Ref* lhs_ref) {
    if (lhs_ref == nullptr || lhs_ref->bound == 0 || lhs_ref->tag == 0) {
        return false;
    }
    const ast::Expr* expr = ast::expr_at(program, id);
    if (expr == nullptr || expr->kind != ast::ExprKind::RefExpr) return false;
    const ast::Ref* ref = ast::ref_at(program, expr->ref);
    if (ref == nullptr || ref->bound == 0) return false;
    if (ref->kind != ast::RefKind::Variable) return false;
    return ref->tag != 0 && ref->tag == lhs_ref->tag &&
           ref->lib == lhs_ref->lib;
}

bool is_target_addsub_literal_chain(
    const ast::Program& program, ast::ExprId id, const ast::Ref* lhs_ref,
    std::uint32_t depth,
    const std::unordered_map<std::uint32_t, std::uint32_t>* const_by_tag) {
    if (id == 0 || depth > 64) return false;
    if (same_whole_variable(program, id, lhs_ref)) return true;
    const ast::Expr* expr = ast::expr_at(program, id);
    if (expr == nullptr || expr->kind != ast::ExprKind::Binary) return false;
    const std::uint32_t op = self_op_of(program, *expr);
    if (op != kSelfAddOp && op != kSelfSubOp) return false;
    if (expr->kids.count != 2) return false;
    if (!is_numeric_immediate(program, self_child(program, *expr, 1),
                              const_by_tag)) {
        return false;
    }
    return is_target_addsub_literal_chain(
        program, self_child(program, *expr, 0), lhs_ref, depth + 1,
        const_by_tag);
}

// RHS 经 ECL 的常量折叠/恒等消除后是否化简成 LHS 自身。
bool reduces_to_self(
    const ast::Program& program, ast::ExprId id, const ast::Ref* lhs_ref,
    std::uint32_t depth,
    const std::unordered_map<std::uint32_t, std::uint32_t>& const_by_tag) {
    if (id == 0 || depth > 64) return false;
    if (same_whole_variable(program, id, lhs_ref)) return true;
    const ast::Expr* expr = ast::expr_at(program, id);
    if (expr == nullptr || expr->kind != ast::ExprKind::Binary) return false;
    if (expr->kids.count != 2) return false;
    const ast::ExprId left = self_child(program, *expr, 0);
    const ast::ExprId right = self_child(program, *expr, 1);
    switch (self_op_of(program, *expr)) {
        case kSelfMulOp: {
            const auto left_const =
                self_fold_number(program, left, 0, const_by_tag);
            if (left_const.has_value() && *left_const == 1.0 &&
                reduces_to_self(program, right, lhs_ref, depth + 1,
                                const_by_tag)) {
                return true;
            }
            const auto right_const =
                self_fold_number(program, right, 0, const_by_tag);
            return right_const.has_value() && *right_const == 1.0 &&
                   reduces_to_self(program, left, lhs_ref, depth + 1,
                                   const_by_tag);
        }
        case kSelfDivOp: {
            const auto divisor =
                self_fold_number(program, right, 0, const_by_tag);
            return divisor.has_value() && *divisor == 1.0 &&
                   reduces_to_self(program, left, lhs_ref, depth + 1,
                                   const_by_tag);
        }
        case kSelfAddOp: {
            if (!reduces_to_self(program, left, lhs_ref, depth + 1,
                                 const_by_tag)) {
                return false;
            }
            const auto addend =
                self_fold_number(program, right, 0, const_by_tag);
            if (!addend.has_value() || *addend != 0.0) return false;
            // `v ＋ 0` / `v ＋ 0.0` / `v ＋ #零`：立即数零走 C88 自加，
            // 不报。常量引用与字面量共用同一判定（ECL 实测，见上）。
            return !(is_numeric_immediate(program, right, &const_by_tag) &&
                     is_target_addsub_literal_chain(program, left, lhs_ref, 0,
                                                    &const_by_tag));
        }
        default:
            // `－` 的折叠零是 C88 特例（`v － (2 － 2)` 不报），`×`/`÷`
            // 的非 1 常量、`＼`/`％` 都不触发。
            return false;
    }
}

class SelfAssignScanner final : public ast::RecursiveVisitor {
public:
    SelfAssignScanner(const ast::Program& program, const BindOptions& options,
                      BindResult& result)
        : RecursiveVisitor(program), program_(program), options_(options),
          result_(result) {}

    void set_method_tag(std::uint32_t tag) { method_tag_ = tag; }
    void set_method_index(std::uint32_t index) { method_index_ = index; }
    void set_symbols(const Symbols* symbols) { symbols_ = symbols; }

    void set_const_by_tag(
        const std::unordered_map<std::uint32_t, std::uint32_t>* map) {
        const_by_tag_ = map;
    }

    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        if (stmt.kind != ast::StmtKind::Assign) return;
        const ast::Expr* lhs = ast::expr_at(program_, stmt.expr_a);
        if (lhs == nullptr || lhs->kind != ast::ExprKind::RefExpr) return;
        const ast::Ref* left = ast::ref_at(program_, lhs->ref);
        if (left == nullptr || left->kind != ast::RefKind::Variable) return;
        if (left->bound == 0 || left->tag == 0) return;
        static const std::unordered_map<std::uint32_t, std::uint32_t>
            kNoConstants;
        if (!reduces_to_self(program_, stmt.expr_b, left, 0,
                             const_by_tag_ != nullptr ? *const_by_tag_
                                                      : kNoConstants)) {
            return;
        }
        // B99 Q2：`t ＝ t` 这种 RHS 直接就是 LHS 自身的形态，ECL 对所有
        // 类型都报 10092（实测文本型亦然）；但经 ×1/÷1/+0 恒等消除后才
        // 化简成自身的形态，只有数值型 LHS 才报 10092——文本/逻辑/日期/
        // 字节集等非数值操作数由数值专用运算符的 10044 操作数检查负责
        // （return_check.cpp；ECL 实测 `t ＝ t × 1` 报文本型→双精度）。
        if (!same_whole_variable(program_, stmt.expr_b, left) &&
            !lhs_declared_numeric(left->tag)) {
            return;
        }
        BindDiagnostic diagnostic;
        diagnostic.code = kSelfAssign;
        diagnostic.name =
            left->name != 0 ? text_of(program_, left->name) : std::string();
        diagnostic.message =
            "错误(10092): 不能将变量自身赋值给自身。";
        diagnostic.ref_kind = ast::RefKind::Variable;
        diagnostic.file = stmt.loc.file_id != 0
                              ? text_of(program_, stmt.loc.file_id)
                              : options_.source_name;
        diagnostic.line = stmt.loc.line;
        diagnostic.column = stmt.loc.column;
        diagnostic.method_tag = method_tag_;
        diagnostic.code_offset = stmt.offset;
        push_diagnostic(result_, std::move(diagnostic));
    }

private:
    // LHS 声明类型是否数值型（整数族/长整数/小数/双精度）。ECL 的
    // ×1/÷1 恒等消除只对数值目标撞自赋值；按当前方法作用域解析 TAG，
    // 避免不同方法复用同一 TAG 的局部落到别的声明类型上。
    // 类型码 0 = 未声明类型，ECL 默认按整数型处理（与 infer_expr 的
    // type_zero_as_int 口径一致）；数组标记位先剥掉。
    static bool declared_type_is_numeric(std::uint32_t type) {
        const std::uint32_t code = type & ~0x20000000u;
        if (code == 0) return type_zero_as_int_enabled();
        return is_numeric_type_code(code);
    }

    bool lhs_declared_numeric(std::uint32_t tag) const {
        if (symbols_ != nullptr) {
            const std::uint32_t index =
                symbols_->var_index_for_tag(tag, method_index_);
            if (index != UINT32_MAX && index < program_.vars.size()) {
                return declared_type_is_numeric(
                    program_.vars[index].type);
            }
            return false;  // 符号表已建：查不到即无法证明数值型
        }
        for (const ast::VarDecl& var : program_.vars) {
            if (var.tag == tag) return declared_type_is_numeric(var.type);
        }
        return false;
    }

    const ast::Program& program_;
    const BindOptions& options_;
    BindResult& result_;
    const Symbols* symbols_ = nullptr;
    std::uint32_t method_tag_ = 0;
    std::uint32_t method_index_ = UINT32_MAX;
    const std::unordered_map<std::uint32_t, std::uint32_t>* const_by_tag_ =
        nullptr;
};

void check_self_assignment(
    const ast::Program& program, const BindOptions& options,
    BindResult& result,
    const std::unordered_set<std::uint32_t>* skip_method_tags,
    const std::vector<std::uint8_t>* reachable,
    const Symbols* symbols) {
    SelfAssignScanner scanner(program, options, result);
    scanner.set_symbols(symbols);
    // 常量 TAG → consts 下标：一次构建，避免每条 RHS 线性扫描常量表。
    // TAG 重复时保留首个（与 Symbols::const_by_tag 一致）；重复 TAG 本身
    // 已由符号表检查报 BIND_TAG_DUPLICATE。
    std::unordered_map<std::uint32_t, std::uint32_t> const_by_tag;
    const_by_tag.reserve(program.consts.size());
    for (std::size_t i = 0; i < program.consts.size(); ++i) {
        if (program.consts[i].tag != 0) {
            const_by_tag.emplace(program.consts[i].tag,
                                 static_cast<std::uint32_t>(i));
        }
    }
    scanner.set_const_by_tag(&const_by_tag);
    std::vector<std::uint8_t> gated;
    const std::vector<std::uint8_t>* gate = nullptr;
    if (reachable != nullptr) {
        gated = method_reachability_with_subptr(program, *reachable,
                                                skip_method_tags);
        if (gated.size() == program.methods.size()) gate = &gated;
    }
    for (std::uint32_t i = 0; i < program.methods.size(); ++i) {
        const ast::Method& method = program.methods[i];
        if (skip_method_tags != nullptr &&
            skip_method_tags->find(method.tag) != skip_method_tags->end()) {
            continue;
        }
        if (gate != nullptr && (*gate)[i] == 0) continue;
        scanner.set_method_tag(method.tag);
        scanner.set_method_index(i);
        scanner.reset();
        scanner.visit_stmt(method.body);
    }
}

// ---------- 已绑定 AST 的 TAG/引用校验 ----------

// 控件/窗口属性探测：用 bind 已加载的本机库元数据（LIB_DATA_TYPE_INFO
// 属性表）回答“接收者类型 + 属性名”的类型/只读位。识别 ECL 10044 需要的
// 日期时间型（UD_DATE_TIME=1004）与文本型（UD_TEXT=1005，B101 S5：
// `编辑框1.内容 ＝ 1` / `按钮1.标题 ＝ 1`）；其他 UD 类型返回未知保守放行。
std::function<PropertyProbeResult(std::uint32_t, std::string_view)>
make_property_probe(const Symbols& symbols) {
    return [&symbols](std::uint32_t receiver_type_code,
                      std::string_view member_name) {
        PropertyProbeResult result;
        const std::uint32_t high = (receiver_type_code >> 16) & 0xFFFFu;
        const std::uint32_t low = receiver_type_code & 0xFFFFu;
        if (low == 0 || high == 0 || high > 0x100u) return result;
        const std::uint32_t lib_index = high <= 1u ? 0u : high - 1u;
        if (lib_index >= symbols.lib_infos.size() ||
            symbols.lib_infos[lib_index] == nullptr) {
            return result;
        }
        const libmeta::LibraryInfo& info = *symbols.lib_infos[lib_index];
        const std::uint32_t type_index = low - 1u;
        if (type_index >= info.types.size()) return result;
        const libmeta::DataTypeInfo& type = info.types[type_index];
        for (const libmeta::DataTypePropertyInfo& property :
             type.properties) {
            if (property.name != member_name &&
                (property.eg_name.empty() ||
                 property.eg_name != member_name)) {
                continue;
            }
            result.readonly = (property.state & 4u) != 0;
            result.type_name = type.name;
            if (property.ud_type == 1004) {  // UD_DATE_TIME
                result.type_code = kTypeDate;
            } else if (property.ud_type == 1005) {  // UD_TEXT
                result.type_code = kTypeText;
            }
            break;
        }
        return result;
    };
}

// C22-1：GUID 规范化（去 {} / - / 空白，ASCII 小写）与声明版本串 trim，
// 用于把工程 0x300 库表声明与本机已加载元数据交叉校验。
std::string normalize_guid(std::string_view text) {
    return common::normalize_guid(text, /*strip_tab=*/true);
}

std::string trim_ascii(std::string_view text) {
    return common::trim_ascii_copy(text, common::TrimAscii::kSpaceTab);
}

// C22-1：按类型码解析支持库组件型（LDT_WIN_UNIT，state bit6）。库元数据
// 由 Symbols 在 bind 开始时按工程声明的库短名从本机 .fne/.fnr 按需加载，
// 并在这里与工程 0x300 库表声明的 GUID/版本交叉校验（声明缺失时跳过，
// 例如 txt 工程；不符则保守返回空串）。不依赖 tools/libmeta/*.json。
// 返回类型中文名（诊断/精确比较用）；非组件型、缺库、库下标或类型下标
// 越界（含模块内部 0x4000 区间未并入消费者库表）一律返回空串——调用方
// 据此保守放行，不对一侧可解析的场景误报。
struct DeclaredLibVersion {
    std::string guid;
    std::string major;
    std::string minor;
};

// B100 R3 Q1/Q2：类型码 → 已加载库类型（按工程 0x300 声明校验 GUID/版本）。
// 供组件型探测与库类型判定/显示名共用，避免两套解析语义漂移。
// 返回 nullptr 表示缺库/下标越界/声明不符/库名不可解析 → 调用方保守放行。
const libmeta::DataTypeInfo* resolve_library_type(
    const Symbols& symbols,
    const std::unordered_map<std::uint32_t, DeclaredLibVersion>& declared,
    const std::vector<std::string>& installed_guids,
    std::uint32_t type_code) {
    const std::uint32_t code = type_code & ~0x20000000u;
    const std::uint32_t high = (code >> 16) & 0xFFFFu;
    const std::uint32_t low = code & 0xFFFFu;
    if (high == 0 || low == 0 || high > 0x100u) return nullptr;
    const std::uint32_t lib_index = high - 1u;
    if (lib_index >= symbols.lib_infos.size() ||
        symbols.lib_infos[lib_index] == nullptr) {
        return nullptr;
    }
    const libmeta::LibraryInfo& info = *symbols.lib_infos[lib_index];
    // 工程声明了 GUID/版本时按声明校验；不符/空库名一律保守放行。
    if (const auto found = declared.find(lib_index);
        found != declared.end()) {
        if ((!found->second.guid.empty() &&
             found->second.guid != installed_guids[lib_index]) ||
            (!found->second.major.empty() &&
             found->second.major !=
                 std::to_string(info.major_version)) ||
            (!found->second.minor.empty() &&
             found->second.minor !=
                 std::to_string(info.minor_version))) {
            return nullptr;
        }
    }
    const std::uint32_t type_index = low - 1u;
    if (type_index >= info.types.size()) return nullptr;
    return &info.types[type_index];
}

std::function<std::string(std::uint32_t)> make_component_type_probe(
    const Symbols& symbols) {
    // 已加载库的规范化 GUID 预计算一次（probe 在赋值/返回/实参处频繁调用）。
    std::vector<std::string> installed_guids(symbols.lib_infos.size());
    for (std::size_t i = 0; i < symbols.lib_infos.size(); ++i) {
        if (symbols.lib_infos[i] != nullptr) {
            installed_guids[i] = normalize_guid(symbols.lib_infos[i]->guid);
        }
    }
    std::unordered_map<std::uint32_t, DeclaredLibVersion> declared;
    if (symbols.program != nullptr) {
        declared.reserve(symbols.program->library_declarations.size());
        for (const ast::SupportLibDeclaration& declaration :
             symbols.program->library_declarations) {
            DeclaredLibVersion item;
            item.guid = normalize_guid(
                ast::string_at(*symbols.program, declaration.guid));
            item.major =
                trim_ascii(ast::string_at(*symbols.program, declaration.major));
            item.minor =
                trim_ascii(ast::string_at(*symbols.program, declaration.minor));
            declared.emplace(declaration.index, std::move(item));
        }
    }
    return [&symbols, declared = std::move(declared),
            installed_guids = std::move(installed_guids)](
               std::uint32_t type_code) {
        std::string name;
        const libmeta::DataTypeInfo* type =
            resolve_library_type(symbols, declared, installed_guids,
                                 type_code);
        if (type == nullptr) return name;
        if ((type->state & 0x40u) != 0) name = type->name;  // LDT_WIN_UNIT
        return name;
    };
}

// B100 R3 Q2：任意支持库类型的元数据探测（不再限于组件型）。用于
// `＋` 的“库类型且非枚举”判据与 `－ × ÷ ＼ ％` 的 10044 源类型显示名。
// 枚举位 = DataTypeInfo.state & 0x00400000（变体类型/天干/地支/属相/节气）。
std::function<LibraryTypeProbeResult(std::uint32_t)>
make_library_type_probe(const Symbols& symbols) {
    std::vector<std::string> installed_guids(symbols.lib_infos.size());
    for (std::size_t i = 0; i < symbols.lib_infos.size(); ++i) {
        if (symbols.lib_infos[i] != nullptr) {
            installed_guids[i] = normalize_guid(symbols.lib_infos[i]->guid);
        }
    }
    std::unordered_map<std::uint32_t, DeclaredLibVersion> declared;
    if (symbols.program != nullptr) {
        declared.reserve(symbols.program->library_declarations.size());
        for (const ast::SupportLibDeclaration& declaration :
             symbols.program->library_declarations) {
            DeclaredLibVersion item;
            item.guid = normalize_guid(
                ast::string_at(*symbols.program, declaration.guid));
            item.major =
                trim_ascii(ast::string_at(*symbols.program, declaration.major));
            item.minor =
                trim_ascii(ast::string_at(*symbols.program, declaration.minor));
            declared.emplace(declaration.index, std::move(item));
        }
    }
    return [&symbols, declared = std::move(declared),
            installed_guids = std::move(installed_guids)](
               std::uint32_t type_code) {
        LibraryTypeProbeResult result;
        const libmeta::DataTypeInfo* type =
            resolve_library_type(symbols, declared, installed_guids,
                                 type_code);
        if (type == nullptr) return result;
        result.is_library_type = true;
        result.is_enum = (type->state & 0x00400000u) != 0;
        result.name = type->name;
        return result;
    };
}

// C25-3：DLL TAG 是否落在 `.e` 自身 0x0C 模块记录的 0x0A 空间区间内。
// 模块复用（reuse_consumer）路径把消费者已有的声明桩 TAG 原样保留，
// 不会经过 `preserve_tag`，因此 `options.preserved_tags` 覆盖不到；模块
// 签名在模块编译期已由 ECL 校验，消费者不应重复报 10057/10053。
// 判据与 `collect_e_module_method_tags`/`build_module_decl_ranges` 一致：
// 空间高字节 0x0A；手工构造样本只写空间字节（低 8..23 位为 0），不是真实
// 首 TAG，跳过以免把整段 0x0A 空间都当模块符号区间。
bool dll_tag_in_module_records(std::uint32_t tag) {
    const model::ModuleInfo* info = model::active_module_info();
    if (info == nullptr || tag == 0) return false;
    for (const model::ModuleRecord& record : info->modules.modules) {
        for (const model::ModuleSpace& space : record.spaces) {
            if (space.count == 0 || (space.tag >> 24) != 0x0Au) continue;
            if ((space.tag & 0x00FFFF00u) == 0) continue;
            const std::uint64_t limit =
                static_cast<std::uint64_t>(space.tag) + space.count;
            if (tag >= space.tag &&
                static_cast<std::uint64_t>(tag) < limit) {
                return true;
            }
        }
    }
    return false;
}

// B101：同 `dll_tag_in_module_records`，但不限空间（常量/类型/全局/方法
// 的模块声明桩都可能按记录区间复用消费者 TAG）。
bool tag_in_module_record_space(std::uint32_t tag) {
    const model::ModuleInfo* info = model::active_module_info();
    if (info == nullptr || tag == 0) return false;
    for (const model::ModuleRecord& record : info->modules.modules) {
        for (const model::ModuleSpace& space : record.spaces) {
            if (space.count == 0) continue;
            if ((space.tag & 0x00FFFF00u) == 0) continue;
            const std::uint64_t limit =
                static_cast<std::uint64_t>(space.tag) + space.count;
            if (tag >= space.tag &&
                static_cast<std::uint64_t>(tag) < limit) {
                return true;
            }
        }
    }
    return false;
}

// C24-5：ECL 的 DLL 组件类型拒绝提前到 bind/check（对齐黄金标准 1.2.5.7）：
//   - 直接组件参数（含组件数组）→ 错误(10057)
//     `DLL命令参数的数据类型不能为窗口、窗口组件、菜单。`
//   - 结构/类类型参数递归（含成员数组、基类成员）出现组件型 → 错误(10053)
//     `“<DLL命令名>”DLL命令的参数 <n> 数据中存在窗口/窗口组件/菜单数据类型成员。`
// ECL 没有组件类型的 DLL 线格式（不做展平）。探测复用库元数据
// `make_component_type_probe`：库未声明/元数据不可解析时返回空串，按“无法
// 判定”保守跳过，不对一侧可解析的场景误报。
// 只处理本工程源码 DLL 声明：模块导入克隆的 DLL TAG 在
// `options.preserved_tags` 中、复用的消费者声明桩在 0x0C 模块记录的
// 0x0A 空间区间内，其签名已由 ECL 预编译校验，不动。
void check_dll_component_params(
    const ast::Program& program, const Symbols& symbols,
    const BindOptions& options,
    const std::unordered_map<std::uint32_t, std::uint32_t>& aliases,
    BindResult& result) {
    if (program.dlls.empty()) return;
    const auto component_name = make_component_type_probe(symbols);
    if (!component_name) return;

    constexpr std::uint32_t kTypeArrayBit = 0x20000000u;
    constexpr std::uint32_t kMaxTypeDepth = 64;

    // 0x500 符号名别名（`.e` 解析辅助）+ 绑定期程序集 TAG 重排别名。
    std::unordered_map<std::uint32_t, std::uint32_t> type_aliases;
    type_aliases.reserve(program.type_code_aliases.size() * 2 + 1);
    for (const auto& [alias_code, target_code] : program.type_code_aliases) {
        type_aliases.emplace(alias_code, target_code);
    }
    const auto next_alias = [&](std::uint32_t code) -> std::uint32_t {
        if (!aliases.empty()) {
            const auto found = aliases.find(code);
            if (found != aliases.end()) return found->second & ~kTypeArrayBit;
        }
        const auto found = type_aliases.find(code);
        if (found != type_aliases.end()) return found->second & ~kTypeArrayBit;
        return 0;
    };

    // 类型码 → 已声明类型 TAG（沿别名链，最多 16 跳，环即停）。
    const auto resolve_type = [&](std::uint32_t code) {
        std::uint32_t current = code & ~kTypeArrayBit;
        for (int depth = 0; depth < 16 && current != 0; ++depth) {
            const std::uint32_t next = next_alias(current);
            if (next == 0 || next == current) break;
            current = next;
        }
        return current;
    };

    std::unordered_set<std::uint32_t> imported_dlls;
    if (!options.preserved_tags.empty()) {
        imported_dlls.insert(options.preserved_tags.begin(),
                             options.preserved_tags.end());
    }

    // 结构/类类型成员递归探测（成员数组按元素类型递归；类沿基类链）。
    std::function<bool(std::uint32_t, std::uint32_t,
                       std::unordered_set<std::uint32_t>&)>
        contains_component;
    contains_component = [&](std::uint32_t code, std::uint32_t depth,
                             std::unordered_set<std::uint32_t>& path) -> bool {
        if (depth > kMaxTypeDepth) return false;
        const std::uint32_t bare = code & ~kTypeArrayBit;
        if (bare == 0) return false;
        if (!component_name(bare).empty()) return true;
        const std::uint32_t resolved = resolve_type(bare);
        if (resolved == 0) return false;
        if (!component_name(resolved).empty()) return true;
        if (!path.insert(resolved).second) return false;  // 递归类型：保守放行
        bool found = false;
        // 1) 用户 `.数据类型`：成员平铺在 Program.vars。
        if (const auto type = symbols.type_by_tag.find(resolved);
            type != symbols.type_by_tag.end() &&
            type->second < program.types.size()) {
            const ast::TypeDecl& decl = program.types[type->second];
            if (decl.members.begin + decl.members.count <=
                program.vars.size()) {
                for (std::uint32_t i = 0; i < decl.members.count; ++i) {
                    const ast::VarDecl& member =
                        program.vars[decl.members.begin + i];
                    if (contains_component(member.type, depth + 1, path)) {
                        found = true;
                        break;
                    }
                }
            }
        }
        // 2) 类程序集：成员表 + 基类成员。
        if (!found) {
            if (const auto assembly = symbols.assembly_by_tag.find(resolved);
                assembly != symbols.assembly_by_tag.end() &&
                assembly->second < program.assemblies.size()) {
                const ast::Assembly& decl = program.assemblies[assembly->second];
                if (decl.members.begin + decl.members.count <=
                    program.vars.size()) {
                    for (std::uint32_t i = 0; i < decl.members.count; ++i) {
                        const ast::VarDecl& member =
                            program.vars[decl.members.begin + i];
                        if (contains_component(member.type, depth + 1, path)) {
                            found = true;
                            break;
                        }
                    }
                }
                if (!found && decl.base != 0 && decl.base != 0xFFFFFFFFu &&
                    decl.base != resolved) {
                    found = contains_component(decl.base, depth + 1, path);
                }
            }
        }
        path.erase(resolved);
        return found;
    };

    for (const ast::DllDecl& dll : program.dlls) {
        if (dll.tag != 0 &&
            (imported_dlls.find(dll.tag) != imported_dlls.end() ||
             dll_tag_in_module_records(dll.tag))) {
            continue;  // 模块导入/复用声明：不重复校验
        }
        if (dll.params.begin + dll.params.count > program.vars.size()) {
            continue;
        }
        const std::string dll_name = text_of(program, dll.name);
        for (std::uint32_t p = 0; p < dll.params.count; ++p) {
            const ast::VarDecl& param = program.vars[dll.params.begin + p];
            if ((param.type & ~kTypeArrayBit) == 0) continue;
            const bool direct = !component_name(param.type).empty();
            bool nested = false;
            if (!direct) {
                std::unordered_set<std::uint32_t> path;
                nested = contains_component(param.type, 0, path);
            }
            if (!direct && !nested) continue;
            BindDiagnostic diagnostic;
            diagnostic.code = direct ? "ECL_10057" : "ECL_10053";
            diagnostic.name = dll_name;
            diagnostic.message =
                direct
                    ? "错误(10057): DLL命令参数的数据类型不能为窗口、窗口组件、"
                      "菜单。"
                    : "错误(10053): “" + dll_name +
                          "”DLL命令的参数 " + std::to_string(p + 1) +
                          " 数据中存在窗口/窗口组件/菜单数据类型成员。";
            const ast::SourceLoc& loc = dll.loc;
            diagnostic.file = loc.file_id != 0
                                  ? text_of(program, loc.file_id)
                                  : options.source_name;
            diagnostic.line = loc.line;
            diagnostic.column = loc.column;
            diagnostic.code_offset = loc.byte_offset;
            result.diagnostics.push_back(std::move(diagnostic));
        }
    }
}

// T22d2：ECL 1.2.5.7 名称连接期拒绝 `.DLL命令` 的非法返回类型：
//   `错误(10016): Dll命令的返回值不能设定为非系统基本数据类型或字节集型。`
// ECL 实测返回类型矩阵（tmp/t22d2，txt→t2e→ECL make）：
//   接受：字节/短整数/整数/长整数/小数/双精度/逻辑/日期时间/文本/
//         子程序指针/通用型，以及空白返回（默认整数型）；
//   10016：字节集、对象、变体型、语句型、类程序集、自定义数据类型（数组
//         无法在文本声明中表达，凡带数组位一律拒绝）。
// 注意“或字节集型”：字节集**也**被拒绝（实测 ret_binary 报 10016），
// 不能把字节集当合法返回。
//
// B106：模块导入/复用的 `.DLL命令` 也必须校验，不能跳过保留 TAG / 模块
// 记录空间。ECL 消费者编译时会一并编译导入模块并对其 DLL 声明做同样的
// 10016 检查：fixture `b106-module-dup`（模块公开/私有 `字节集` 返回，
// 消费者默认 `t2e` 声明桩与 `t2e --module-decls` 裸记录两种形态）ECL 均
// `-5/错误(10016)`；ecxx 原先跳过，放行了 ECL 明确拒绝的程序。
bool is_allowed_dll_return_type(std::uint32_t code) noexcept {
    switch (code) {
        case 0:                        // 空白返回 → 默认整数型
        case kTypeGeneric:             // 0x80000000
        case 0x80000001u:              // 旧“整数型”编码
        case kTypeBool:                // 0x80000002
        case kTypeDate:                // 0x80000003
        case kTypeText:                // 0x80000004
        case kTypeSubPtr:              // 0x80000006
        case kTypeByte:                // 0x80000101
        case kTypeShort:               // 0x80000201
        case kTypeInt:                 // 0x80000301
        case kTypeLong:                // 0x80000401
        case kTypeFloat:               // 0x80000501
        case kTypeDouble:              // 0x80000601
            return true;
        default:
            return false;
    }
}

void check_dll_return_types(const ast::Program& program,
                            const BindOptions& options, BindResult& result) {
    if (program.dlls.empty()) return;
    for (const ast::DllDecl& dll : program.dlls) {
        if (is_allowed_dll_return_type(dll.ret_type)) continue;
        BindDiagnostic diagnostic;
        diagnostic.code = "ECL_10016";
        diagnostic.name = text_of(program, dll.name);
        diagnostic.message =
            "错误(10016): Dll命令的返回值不能设定为非系统基本数据类型或"
            "字节集型。";
        const ast::SourceLoc& loc = dll.loc;
        diagnostic.file = loc.file_id != 0 ? text_of(program, loc.file_id)
                                           : options.source_name;
        diagnostic.line = loc.line;
        diagnostic.column = loc.column;
        diagnostic.code_offset = loc.byte_offset;
        result.diagnostics.push_back(std::move(diagnostic));
    }
}

// 2026-12-19（错误代码对拍）：入口 `_启动子程序` 格式必须无参数并返回整数。
void check_startup_signature(const ast::Program& program,
                             const BindOptions& options, BindResult& result) {
    std::unordered_set<std::uint32_t> imported(
        options.imported_method_tags.begin(),
        options.imported_method_tags.end());
    for (const ast::Method& method : program.methods) {
        if (text_of(program, method.name) != "_启动子程序") continue;
        if (!options.module_project && method.tag != 0 &&
            imported.find(method.tag) != imported.end()) {
            continue;
        }
        const std::uint32_t ret = method.ret_type;
        // 2u：部分合成 AST 自测用历史简化整数码；真实 AST 为 0x80000301。
        const bool ret_ok = ret == kTypeInt || ret == 0 ||
                            ret == 0x80000001u || ret == 2u;
        if (method.params.count == 0 && ret_ok) continue;
        BindDiagnostic diagnostic;
        diagnostic.code = "ECL_10020";
        diagnostic.name = "_启动子程序";
        diagnostic.message =
            "错误(10020): 启动子程序格式错误，应该是无任何参数并返回一个整数。";
        const ast::SourceLoc& loc = method.loc;
        diagnostic.file = loc.file_id != 0 ? text_of(program, loc.file_id)
                                           : options.source_name;
        diagnostic.line = loc.line;
        diagnostic.column = loc.column;
        diagnostic.code_offset = loc.byte_offset;
        diagnostic.method_tag = method.tag;
        result.diagnostics.push_back(std::move(diagnostic));
    }
}

namespace {

// 继承覆盖的“调用定义格式”比较：返回类型、公开属性、参数个数、各参数类型
// 以及 参考/可空/数组 标志（参数名不参与；ECL 10117 实测）。
bool method_call_format_equal(const ast::Program& program,
                              const ast::Method& derived,
                              const ast::Method& base) {
    if (derived.ret_type != base.ret_type) return false;
    if ((derived.attr & 0x8u) != (base.attr & 0x8u)) return false;
    if (derived.params.count != base.params.count) return false;
    for (std::uint32_t i = 0; i < derived.params.count; ++i) {
        const std::uint64_t di =
            static_cast<std::uint64_t>(derived.params.begin) + i;
        const std::uint64_t bi =
            static_cast<std::uint64_t>(base.params.begin) + i;
        if (di >= program.vars.size() || bi >= program.vars.size()) {
            return false;
        }
        const ast::VarDecl& pa = program.vars[static_cast<std::size_t>(di)];
        const ast::VarDecl& pb = program.vars[static_cast<std::size_t>(bi)];
        if (pa.type != pb.type) return false;
        if ((pa.flags & 0x0Eu) != (pb.flags & 0x0Eu)) return false;
    }
    return true;
}

}  // namespace

// 2026-12-19（错误代码对拍）：继承类中同名方法必须与基类方法“调用定义
// 格式”相同，否则 ECL 报 10117。
void check_class_overrides(const ast::Program& program,
                           const Symbols& symbols, const BindOptions& options,
                           BindResult& result) {
    if (program.assemblies.empty()) return;
    std::unordered_map<std::uint32_t, std::vector<const ast::Method*>>
        methods_by_owner;
    methods_by_owner.reserve(program.assemblies.size() * 2 + 1);
    for (const ast::Method& method : program.methods) {
        if (method.owner == 0) continue;
        methods_by_owner[method.owner].push_back(&method);
    }
    std::unordered_set<std::uint32_t> imported_methods(
        options.imported_method_tags.begin(),
        options.imported_method_tags.end());
    std::unordered_set<std::uint32_t> imported_classes(
        options.imported_class_tags.begin(),
        options.imported_class_tags.end());
    for (std::uint32_t i = 0; i < program.assemblies.size(); ++i) {
        const ast::Assembly& assembly = program.assemblies[i];
        if (assembly.base == 0) continue;
        const std::string name = text_of(program, assembly.name);
        if (name == kHiddenTempModuleName || is_hidden_internal_name(name)) {
            continue;
        }
        // 导入模块类（含 program_type=1000 的 EPK/模块工程）：其方法签名
        // 已由模块编译期校验；模块导入为隐式 self 调用合成的基类链
        // （如 EDGE → 隐藏私有基类克隆）会把模块私有祖先签名重映射后
        // 与消费者声明桩比较，ECL 不检查导入类覆盖（真实样本
        // `窗口_单一窗口输单界面_自研webview2.e` 的 edge 模块 EDGE
        // get_Environment）。仅检查消费者/模块自身源码类。
        if (imported_classes.find(assembly.tag) != imported_classes.end()) {
            continue;
        }
        bool cycle = false;
        const std::vector<std::uint32_t> chain =
            symbols.assembly_chain(i, cycle);
        if (cycle || chain.size() <= 1) continue;
        const auto owned = methods_by_owner.find(assembly.tag);
        if (owned == methods_by_owner.end()) continue;
        for (const ast::Method* derived : owned->second) {
            if (derived->tag != 0 &&
                imported_methods.find(derived->tag) !=
                    imported_methods.end()) {
                continue;
            }
            const std::string method_name = text_of(program, derived->name);
            if (method_name.empty()) continue;
            const ast::Method* base_match = nullptr;
            for (const std::uint32_t ancestor : chain) {
                if (ancestor == i || ancestor >= program.assemblies.size()) {
                    continue;
                }
                const auto found = methods_by_owner.find(
                    program.assemblies[ancestor].tag);
                if (found == methods_by_owner.end()) continue;
                for (const ast::Method* candidate : found->second) {
                    if (text_of(program, candidate->name) == method_name) {
                        base_match = candidate;
                        break;
                    }
                }
                if (base_match != nullptr) break;
            }
            if (base_match == nullptr) continue;
            if (method_call_format_equal(program, *derived, *base_match)) {
                continue;
            }
            BindDiagnostic diagnostic;
            diagnostic.code = "ECL_10117";
            diagnostic.name = method_name;
            diagnostic.message =
                "错误(10117): 在继承类中定义的方法“" + method_name +
                "”与其基类的方法名称相同但调用定义格式却不相同。";
            const ast::SourceLoc& loc = derived->loc;
            diagnostic.file = loc.file_id != 0
                                  ? text_of(program, loc.file_id)
                                  : options.source_name;
            diagnostic.line = loc.line;
            diagnostic.column = loc.column;
            diagnostic.code_offset = loc.byte_offset;
            diagnostic.method_tag = derived->tag;
            result.diagnostics.push_back(std::move(diagnostic));
        }
    }
}

// 2026-12-19（错误代码对拍）：自定义数据类型 / 类成员递归嵌套。
//   - 结构递归 → 错误(10017): 自定义数据类型“X”被递归嵌套定义。
//   - 类递归/继承环 → 错误(10113): 自定义类“X”的私有成员形成数据类型
//     定义递归嵌套。
void check_type_recursion(const ast::Program& program,
                          const BindOptions& options, BindResult& result) {
    struct Node {
        ast::Range members;  // program.vars 区间
        bool is_class = false;
        std::string name;
        ast::SourceLoc loc;
    };
    std::vector<Node> nodes;
    std::unordered_map<std::uint32_t, std::uint32_t> by_tag;
    const auto add_node = [&](std::uint32_t tag, ast::Range members,
                              bool is_class, std::string name,
                              ast::SourceLoc loc) {
        if (tag == 0) return;
        if (by_tag.find(tag) != by_tag.end()) return;
        Node node;
        node.members = members;
        node.is_class = is_class;
        node.name = std::move(name);
        node.loc = loc;
        by_tag.emplace(tag, static_cast<std::uint32_t>(nodes.size()));
        nodes.push_back(std::move(node));
    };
    for (const ast::TypeDecl& type : program.types) {
        add_node(type.tag, type.members, false, text_of(program, type.name),
                 type.loc);
    }
    std::unordered_set<std::uint32_t> imported_classes(
        options.imported_class_tags.begin(),
        options.imported_class_tags.end());
    for (const ast::Assembly& assembly : program.assemblies) {
        const std::string name = text_of(program, assembly.name);
        if (name == kHiddenTempModuleName || is_hidden_internal_name(name)) {
            continue;
        }
        if (!options.module_project &&
            imported_classes.find(assembly.tag) != imported_classes.end()) {
            continue;
        }
        if (assembly.members.count == 0) continue;
        add_node(assembly.tag, assembly.members, true, name, assembly.loc);
    }
    if (nodes.empty()) return;

    const std::uint32_t count = static_cast<std::uint32_t>(nodes.size());
    std::vector<std::uint32_t> color(count, 0);  // 1=展开中 2=完成
    std::unordered_set<std::uint32_t> reported;
    const auto report = [&](std::uint32_t index) {
        if (!reported.insert(index).second) return;
        const Node& node = nodes[index];
        BindDiagnostic diagnostic;
        if (node.is_class) {
            diagnostic.code = "ECL_10113";
            diagnostic.message =
                "错误(10113): 自定义类“" + node.name +
                "”的私有成员形成数据类型定义递归嵌套。";
        } else {
            diagnostic.code = "ECL_10017";
            diagnostic.message = "错误(10017): 自定义数据类型“" + node.name +
                                 "”被递归嵌套定义。";
        }
        diagnostic.name = node.name;
        const ast::SourceLoc& loc = node.loc;
        diagnostic.file = loc.file_id != 0 ? text_of(program, loc.file_id)
                                           : options.source_name;
        diagnostic.line = loc.line;
        diagnostic.column = loc.column;
        diagnostic.code_offset = loc.byte_offset;
        result.diagnostics.push_back(std::move(diagnostic));
    };
    std::function<void(std::uint32_t, std::uint32_t)> visit =
        [&](std::uint32_t index, std::uint32_t depth) {
            if (depth > 1024) return;
            color[index] = 1;
            const Node& node = nodes[index];
            const std::uint64_t end =
                static_cast<std::uint64_t>(node.members.begin) +
                node.members.count;
            for (std::uint32_t i = 0; i < node.members.count; ++i) {
                const std::uint64_t at =
                    static_cast<std::uint64_t>(node.members.begin) + i;
                if (at >= program.vars.size()) break;
                const ast::VarDecl& var =
                    program.vars[static_cast<std::size_t>(at)];
                const std::uint32_t code = var.type & ~0x20000000u;
                const auto found = by_tag.find(code);
                if (found == by_tag.end()) continue;
                const std::uint32_t neighbor = found->second;
                if (color[neighbor] == 1) {
                    report(neighbor);
                } else if (color[neighbor] == 0) {
                    visit(neighbor, depth + 1);
                }
            }
            (void)end;
            color[index] = 2;
        };
    for (std::uint32_t i = 0; i < count; ++i) {
        if (color[i] == 0) visit(i, 0);
    }
}

// 追加一条诊断并按 severity 计入统计（check/exe 的声明判重共用）。
void append_error(BindResult& result, BindDiagnostic diagnostic) {
    if (diagnostic.severity == Severity::Error) {
        ++result.stats.errors;
    } else {
        ++result.stats.warnings;
    }
    result.diagnostics.push_back(std::move(diagnostic));
}

// Symbols::build 的 diagnostics 里只有消费者相关错误（DECL_DUPLICATE /
// DECL_CYCLE / 已取证的 ECL 10128/10129/10131/10134 / 同表
// BIND_TAG_DUPLICATE）需要提升到结果；库加载等非消费者诊断保持丢弃。
// check 与 exe 必须同码（C33-2/C40-1/B104）。
void promote_declaration_diagnostics(
    std::vector<BindDiagnostic>& diagnostics, BindResult& result) {
    for (BindDiagnostic& diagnostic : diagnostics) {
        if (diagnostic.code != kTagDuplicate &&
            diagnostic.code != kDeclDuplicate &&
            diagnostic.code != kEclDuplicateMethod &&
            diagnostic.code != kEclDuplicateParam &&
            diagnostic.code != kEclDuplicateAssemblyVar &&
            diagnostic.code != kEclDuplicateConst &&
            diagnostic.code != kDeclDllMethodDuplicate &&
            diagnostic.code != kEclDuplicateDll &&
            diagnostic.code != kEclDuplicateGlobal &&
            diagnostic.code != kEclDuplicateType &&
            diagnostic.code != kEclDuplicateAssembly &&
            diagnostic.code != "DECL_CYCLE" &&
            diagnostic.code != "ECL_10113" &&
            // 窗口属性表不可读时的覆盖范围提示（warning，不阻断编译）。
            diagnostic.code != "WINDOW_PROPERTY_METADATA_UNAVAILABLE") {
            continue;
        }
        append_error(result, std::move(diagnostic));
    }
}

// 跨声明表的同 TAG 重复（同表重复已由 Symbols::build 报）。check/exe
// 共用同一遍，避免 exe 忽略 `BIND_TAG_DUPLICATE`。
void report_cross_table_duplicates(const ast::Program& program,
                                   const BindOptions& options,
                                   BindResult& result) {
    struct Seen {
        const char* kind = nullptr;
        std::string name;
    };
    std::unordered_map<std::uint32_t, Seen> seen;
    std::unordered_set<std::uint32_t> reported;
    const auto add = [&](std::uint32_t tag, const char* kind,
                         std::string name) {
        if (tag == 0) return;
        const auto found = seen.find(tag);
        if (found == seen.end()) {
            seen.emplace(tag, Seen{kind, std::move(name)});
            return;
        }
        // 同一声明表的重复已由 Symbols::build 报（变量表的参数/局部还按
        // 方法级作用域判定）；这里只报**跨表**同 TAG，避免同一重复双报。
        if (std::strcmp(found->second.kind, kind) == 0) return;
        if (!reported.insert(tag).second) return;
        BindDiagnostic diagnostic;
        diagnostic.code = kTagDuplicate;
        diagnostic.name = name;
        diagnostic.message =
            std::string("TAG ") + hex_tag(tag) + " 重复：" + found->second.kind +
            "「" + found->second.name + "」与 " + kind + "「" + name + "」";
        diagnostic.file = options.source_name;
        append_error(result, std::move(diagnostic));
    };
    for (const ast::Assembly& assembly : program.assemblies) {
        add(assembly.tag, "程序集", text_of(program, assembly.name));
    }
    for (const ast::Method& method : program.methods) {
        add(method.tag, "方法", text_of(program, method.name));
    }
    for (const ast::VarDecl& var : program.vars) {
        add(var.tag, "变量", text_of(program, var.name));
    }
    for (const ast::ConstDecl& constant : program.consts) {
        add(constant.tag, "常量", text_of(program, constant.name));
    }
    for (const ast::TypeDecl& type : program.types) {
        add(type.tag, "类型", text_of(program, type.name));
    }
    for (const ast::DllDecl& dll : program.dlls) {
        add(dll.tag, "DLL命令", text_of(program, dll.name));
    }
    for (const ast::Window& window : program.windows) {
        add(window.self_tag, "窗口", text_of(program, window.name));
    }
}

// C40-3：字节集**成员数组**的“元素再取字节”形态在 ECL/ecxx 都是运行期
// 挂起（r33-diagnostics-arrays §2.3：`c.b[i][j]`，b 声明为 1 维字节集数组）。
// 判定必须按“下标层数 vs 声明维数”，不能按 Index 节点数：
//   - dims=2 的整数/文本/字节集数组 `arr[i][j]`：depth==dims，合法；
//   - dims=1 的字节集数组 `c.b[i][j]`：depth=dims+1，内层取出字节集元素后
//     再按字节下标，ECL 挂起 → 编译期明确拒绝；
//   - dims 含 0（动态）或维长不可解析：静态维数未知，保持现状不报。
// 只处理基址为 Member 的数组字段；局部/全局变量数组不在本规则内。
void report_byte_set_member_multi_index(
    const ast::Program& program, const Symbols& symbols,
    const BindOptions& options,
    const std::unordered_set<std::uint32_t>& imported_refs,
    BindResult& result) {
    bool has_binary_array = false;
    for (const ast::VarDecl& var : program.vars) {
        if ((var.type & ~0x20000000u) != kTypeBinary) continue;
        if (var.dims != 0 || (var.flags & 8u) != 0) {
            has_binary_array = true;
            break;
        }
    }
    if (!has_binary_array) return;

    // 只对最外层 Index 报一次（`c.b[i][j][k]` 的内层 Index 不重复报）。
    std::unordered_set<ast::ExprId> nested_bases;
    nested_bases.reserve(program.arena.exprs.size() / 8 + 1);
    for (const ast::Expr& expr : program.arena.exprs) {
        if (expr.kind == ast::ExprKind::Index && expr.expr_a != 0) {
            nested_bases.insert(expr.expr_a);
        }
    }

    class ByteSetMemberScan final : public ast::RecursiveVisitor {
    public:
        ByteSetMemberScan(const ast::Program& program, const Symbols& symbols,
                          const BindOptions& options,
                          const std::unordered_set<std::uint32_t>& imported_refs,
                          const std::unordered_set<ast::ExprId>& nested_bases,
                          BindResult& result)
            : ast::RecursiveVisitor(program), program_(program),
              symbols_(symbols), options_(options),
              imported_refs_(imported_refs), nested_bases_(nested_bases),
              result_(result) {}

        void set_method(std::uint32_t method_index) {
            method_index_ = method_index;
        }

        void enter_expr(ast::ExprId id, const ast::Expr& expr) override {
            if (expr.kind != ast::ExprKind::Index) return;
            if (nested_bases_.find(id) != nested_bases_.end()) return;
            const ast::Expr* current = &expr;
            std::uint32_t depth = 0;
            ast::ExprId base_id = expr.expr_a;
            while (current != nullptr &&
                   current->kind == ast::ExprKind::Index) {
                if (depth > program_.arena.exprs.size()) return;  // 环形防御
                ++depth;
                base_id = current->expr_a;
                current = ast::expr_at(program_, base_id);
            }
            if (depth < 2 || current == nullptr ||
                current->kind != ast::ExprKind::Member) {
                return;
            }
            const ast::Ref* ref = ast::ref_at(program_, current->ref);
            if (ref == nullptr || ref->tag == 0 || ref->bound == 0) return;
            if (imported_refs_.find(current->ref) != imported_refs_.end()) {
                return;
            }
            if (options_.imported_ref_begin !=
                    static_cast<std::size_t>(-1) &&
                current->ref - 1 >= options_.imported_ref_begin) {
                return;
            }
            const std::uint32_t var_index =
                symbols_.var_index_for_tag(ref->tag, UINT32_MAX);
            if (var_index == UINT32_MAX ||
                var_index >= program_.vars.size()) {
                return;
            }
            const ast::VarDecl& var = program_.vars[var_index];
            if ((var.type & ~0x20000000u) != kTypeBinary) return;
            if (var.dims == 0) return;  // 动态/维数未知
            if (var.dim_lens.begin + var.dims >
                program_.arena.dim_lens.size()) {
                return;  // 维长缺失：静态不可知
            }
            for (std::uint32_t d = 0; d < var.dims; ++d) {
                if (program_.arena.dim_lens[var.dim_lens.begin + d] == 0) {
                    return;  // 动态维：保持现状
                }
            }
            // 下标层数 > 声明维数：内层已取出字节集元素，再取字节会挂起。
            if (depth <= var.dims) return;

            BindDiagnostic diagnostic;
            diagnostic.code = kBinaryMemberDoubleIndex;
            diagnostic.name = text_of(program_, var.name);
            diagnostic.message =
                "字节集成员数组不支持多级下标: " + diagnostic.name + " 声明为 " +
                std::to_string(var.dims) + " 维，表达式使用了 " +
                std::to_string(depth) +
                " 层下标（内层已取出字节集元素后再取字节；ECL 1.2.5.7 "
                "运行期挂起）。请先把元素赋给字节集变量再取下标。";
            const ast::SourceLoc& loc = expr.loc;
            diagnostic.file = loc.file_id != 0
                                  ? text_of(program_, loc.file_id)
                                  : options_.source_name;
            diagnostic.line = loc.line;
            diagnostic.column = loc.column;
            diagnostic.code_offset = loc.byte_offset;
            if (method_index_ < program_.methods.size()) {
                diagnostic.method_index = method_index_;
                diagnostic.method_tag = program_.methods[method_index_].tag;
            }
            append_error(result_, std::move(diagnostic));
        }

    private:
        const ast::Program& program_;
        const Symbols& symbols_;
        const BindOptions& options_;
        const std::unordered_set<std::uint32_t>& imported_refs_;
        const std::unordered_set<ast::ExprId>& nested_bases_;
        BindResult& result_;
        std::uint32_t method_index_ = 0;
    };

    std::unordered_set<std::uint32_t> imported_methods(
        options.imported_method_tags.begin(), options.imported_method_tags.end());
    ByteSetMemberScan scan(program, symbols, options, imported_refs,
                           nested_bases, result);
    for (std::uint32_t i = 0; i < program.methods.size(); ++i) {
        const ast::Method& method = program.methods[i];
        if (imported_methods.find(method.tag) != imported_methods.end()) {
            continue;
        }
        scan.set_method(i);
        scan.reset();
        scan.visit_stmt(method.body);
    }
}

// C97-1 / B98：`&方法`（RefKind::SubPtr）目标的形参取地址阶段拒绝。
//
// ECL 1.2.5.7 实测（docs/reference/b95-thunk-byteset-return.md §2.1、
// docs/reference/b98-misc-probes.md §3.5）：取地址阶段逐形参按
//   数组 10060 → 可空 10061 → 字节集 10063
// 的顺序拒绝，不生成任何 thunk：
//   错误(10060): 被取地址的子程序“X”的参数 N 不能为数组。
//   错误(10061): 被取地址的子程序“X”的参数 N 不能具有“可空”标志。
//   错误(10063): 被取地址的子程序“X”的参数 N 必须是基本数据类型，
//                 且不能为字节集。
// 因此 `可空 字节集` 报 10061（不是 10063）、`字节集,数组` 报 10060。
// ECL 没有可空 SubPtr thunk（§3.1）；ecxx 此前放行可空文本/字节集并生成
// 外部帧 8B / `ret 8` 的 thunk，而 spec `调用子程序` 只压 4B，运行期
// 0xC0000005（§3.3/§3.4）。只检查 SubPtr 引用，类 vtable/普通方法调用
// 保持现状（vtable 适配是 ecxx 的外部 COM 扩展）。
// B（2026-11-28）：`&x.成员` 点号处于错误位置（ECL 19）。
//
// ECL 1.2.5.7 实测（tmp/subptrprobe/subptr_dot → .ecl.log）：
//   p ＝ &c.方法1
//   → 错误(19): 句点（对象成员引用符）处于错误位置。
// ECL 的 `&` 只接受子程序名；点号在预处理阶段即被当作对象成员引用符报错，
// 不受可达性门控（发生在编译方法体之前）。这里扫描消费者自身表达式：
// 成员表达式的链基是 RefKind::SubPtr 的 RefExpr 就是该形态。位置取点号
// （成员表达式 loc 指向成员名，点号在其前一列/字节）。ECL 在此后不再报
// 其它名称连接错误；ecxx 仍保留 binder 对裸名/接收者的诊断（stage0/stage1
// 同口径），仅在文档中记录。
void report_subptr_dot_forms(const ast::Program& program,
                             const BindOptions& options,
                             BindResult& result) {
    const std::size_t ref_count = program.arena.refs.size();
    const std::size_t ref_limit =
        options.imported_ref_begin == static_cast<std::size_t>(-1)
            ? ref_count
            : std::min(ref_count, options.imported_ref_begin);
    // 接收者是否为 `&`（SubPtr）表达式：文本/`.e` 展开为 RefExpr(SubPtr)，
    // 字节码 `1E <tag>` 直接解析为 Literal(SubPtr)。
    const auto is_subptr_expr = [&program](ast::ExprId id) {
        const ast::Expr* base = ast::expr_at(program, id);
        if (base == nullptr) return false;
        if (base->kind == ast::ExprKind::RefExpr) {
            const ast::Ref* ref = ast::ref_at(program, base->ref);
            return ref != nullptr && ref->kind == ast::RefKind::SubPtr;
        }
        return base->kind == ast::ExprKind::Literal &&
               static_cast<ast::LitKind>(base->lit_kind) ==
                   ast::LitKind::SubPtr;
    };
    for (const ast::Expr& expr : program.arena.exprs) {
        // `&x.成员`（Member）与 `&x.方法()`（CallExpr，接收者在 expr_a）
        // 都是点号处于错误位置（ECL 19）。
        const bool dot_member = expr.kind == ast::ExprKind::Member;
        const bool dot_call = expr.kind == ast::ExprKind::CallExpr;
        if (!dot_member && !dot_call) continue;
        // 模块导入克隆的成员表达式不在消费者源码范围。
        if (expr.ref != 0 && expr.ref > ref_limit) continue;
        ast::ExprId receiver = expr.expr_a;
        if (receiver == 0 && dot_call) {
            // 隐式链调用（ChainMember）的接收者是实参表首项。
            const ast::NodeExtra* extra =
                ast::extra_at(program, expr.extra);
            if (extra != nullptr &&
                static_cast<ast::CallKind>(extra->call_kind) ==
                    ast::CallKind::ChainMember &&
                expr.kids.count != 0 &&
                expr.kids.begin < program.arena.expr_children.size()) {
                receiver = program.arena.expr_children[expr.kids.begin];
            }
        }
        if (receiver == 0 || !is_subptr_expr(receiver)) continue;
        const ast::SourceLoc loc = expr.loc;
        BindDiagnostic diagnostic;
        diagnostic.code = "ECL_19";
        const ast::Ref* member = ast::ref_at(program, expr.ref);
        if (member != nullptr) {
            diagnostic.name = text_of(program, member->name);
        }
        diagnostic.message =
            "错误(19): 句点（对象成员引用符）处于错误位置。";
        diagnostic.ref_kind = ast::RefKind::Member;
        diagnostic.file = loc.file_id != 0
                              ? text_of(program, loc.file_id)
                              : options.source_name;
        diagnostic.line = loc.line;
        diagnostic.column = loc.column > 0 ? loc.column - 1 : loc.column;
        diagnostic.code_offset =
            loc.byte_offset > 0 ? loc.byte_offset - 1 : loc.byte_offset;
        append_error(result, std::move(diagnostic));
    }
}

// B116：`&方法` 可接受的返回类型（ECL 视为“基本数据类型”）：void /
// 通用 / 六种数值 / 逻辑 / 日期 / 文本 / 字节集 / 子程序指针 / 语句型。
// 其它（非枚举库类型、对象、变体型、枚举库类型、结构、类、数组返回）
// ECL 报 10062（tmp/b116 subptr_* 逐个实测）。
bool is_subptr_basic_return_type(std::uint32_t code) noexcept {
    switch (code) {
        case 0:
        case 0x80000000u:  // 通用型
        case 0x80000002u:  // 逻辑型
        case 0x80000003u:  // 日期时间型
        case 0x80000004u:  // 文本型
        case 0x80000005u:  // 字节集
        case 0x80000006u:  // 子程序指针
        case 0x80000008u:  // 语句型
        case 0x80000101u:  // 字节型
        case 0x80000201u:  // 短整数型
        case 0x80000301u:  // 整数型
        case 0x80000401u:  // 长整数型
        case 0x80000501u:  // 小数型
        case 0x80000601u:  // 双精度小数型
            return true;
        default:
            return is_numeric_type_code(code);  // 旧整数编码等数值族
    }
}

// reachable 非空时只报出现该 `&` 引用的方法可达的情况（ECL 不编译不可达
// 方法体），并把 `&` 目标当作编译根沿调用闭包传播。
void report_subptr_param_kinds(const ast::Program& program,
                               const Symbols& symbols,
                               const BindOptions& options,
                               BindResult& result,
                               const std::vector<std::uint8_t>* reachable) {
    static constexpr std::uint32_t kTypeBinary = 0x80000005u;
    // B：`&x.成员` 点号（ECL 19）。与取地址形参检查同入口调用（两者都在
    // bind/check 完成一次）。
    report_subptr_dot_forms(program, options, result);
    // 类程序集集合（与 CallChecker 同口径）：0x49 原始空间 + assign_tags
    // 别名 + 导入模块类 TAG。目标方法属于类程序集时 self 是参数 1，
    // ECL 一律报 10063（优先于显式形参检查，类内外一致，不生成产物）。
    std::unordered_set<std::uint32_t> class_assemblies;
    class_assemblies.reserve(program.assemblies.size() + 8);
    for (const ast::Assembly& assembly : program.assemblies) {
        if ((assembly.tag >> 24) == model::kClassAssemblySpace) {
            class_assemblies.insert(assembly.tag);
        }
    }
    for (const auto& [old_tag, new_tag] : result.assembly_tag_aliases) {
        if ((old_tag >> 24) == model::kClassAssemblySpace) {
            class_assemblies.insert(new_tag);
        }
    }
    class_assemblies.insert(options.imported_class_tags.begin(),
                            options.imported_class_tags.end());
    // 模块导入克隆 AST 的引用不是消费者源码；其目标在模块编译期已由 ECL
    // 校验，这里只扫描消费者自身引用（与 Checker 的 imported_ref_begin 同口径）。
    const std::size_t ref_count = program.arena.refs.size();
    const std::size_t ref_limit =
        options.imported_ref_begin == static_cast<std::size_t>(-1)
            ? ref_count
            : std::min(ref_count, options.imported_ref_begin);
    // `&方法` 在 AST 里既可能是 RefKind::SubPtr（`.e`/绑定后），也可能是
    // Literal(LitKind::SubPtr) 引用的 Method 引用（模块/导入克隆）。与
    // codegen 的 SubPtrTargetCollector 同口径取并集，避免漏检。
    std::unordered_set<std::uint32_t> subptr_refs;
    subptr_refs.reserve(program.arena.exprs.size() / 16 + 1);
    for (const ast::Expr& expr : program.arena.exprs) {
        if (expr.kind != ast::ExprKind::Literal || expr.ref == 0) continue;
        if (static_cast<ast::LitKind>(expr.lit_kind) !=
            ast::LitKind::SubPtr) {
            continue;
        }
        subptr_refs.insert(expr.ref);
    }
    std::vector<std::uint8_t> ref_reachable;
    const bool gate = reachable != nullptr;
    if (gate) {
        const std::unordered_set<std::uint32_t> imported_tags(
            options.imported_method_tags.begin(),
            options.imported_method_tags.end());
        const std::vector<std::uint8_t> methods =
            method_reachability_with_subptr(program, *reachable,
                                            &imported_tags);
        ref_reachable = reachable_ref_marks(program, methods);
    }
    std::unordered_set<std::uint32_t> reported;
    for (std::size_t i = 0; i < ref_limit; ++i) {
        const ast::Ref& ref = program.arena.refs[i];
        const bool is_subptr =
            ref.kind == ast::RefKind::SubPtr ||
            subptr_refs.find(static_cast<std::uint32_t>(i + 1)) !=
                subptr_refs.end();
        if (!is_subptr) continue;
        if (ref.bound == 0 || ref.tag == 0) continue;
        // ECL 不编译不可达方法体：其中出现的 `&方法` 不触发取地址检查。
        if (gate && (i + 1 >= ref_reachable.size() ||
                     ref_reachable[i + 1] == 0)) {
            continue;
        }
        const auto found = symbols.method_by_tag.find(ref.tag);
        if (found == symbols.method_by_tag.end()) continue;
        const std::uint32_t method_index = found->second;
        if (method_index >= program.methods.size()) continue;
        // 每个被取地址的方法只报第一处：ECL 在首个错误处终止编译，重复
        // 引用同一目标不应刷屏。
        if (!reported.insert(ref.tag).second) continue;
        const ast::Method& method = program.methods[method_index];
        const ast::SourceLoc loc = ast::ref_loc_at(
            program, static_cast<ast::RefId>(i + 1));
        const bool class_method =
            (method.owner >> 24) == model::kClassAssemblySpace ||
            class_assemblies.count(method.owner) != 0;
        if (class_method) {
            // ECL 10063：类方法的 self 是参数 1，取地址一律拒绝；优先于
            // 显式形参检查（即使方法有文本形参也只报“参数 1”）。
            BindDiagnostic diagnostic;
            diagnostic.code = "ECL_10063";
            diagnostic.name = text_of(program, method.name);
            diagnostic.message =
                "错误(10063): 被取地址的子程序“" + diagnostic.name +
                "”的参数 1 必须是基本数据类型，且不能为字节集。";
            diagnostic.ref_kind = ast::RefKind::SubPtr;
            diagnostic.file = loc.file_id != 0
                                  ? text_of(program, loc.file_id)
                                  : options.source_name;
            diagnostic.line = loc.line;
            diagnostic.column = loc.column;
            diagnostic.code_offset = loc.byte_offset;
            diagnostic.method_tag = method.tag;
            append_error(result, std::move(diagnostic));
            continue;
        }
        // B116：`&方法` 目标返回非基本数据类型 → ECL 10062（tmp/b116
        // subptr_*：返回字体/数据源/编辑框/对象/变体型/枚举库类型/结构
        // 均报；返回通用型/逻辑/日期/文本/字节集/数值/子程序指针/语句型
        // 接受）。ECL 检查顺序为**返回先于形参**（subptr_ret_vs_arrayparam/
        // nullableparam 实测：返回字体 + 数组/可空形参仍先报 10062；
        // 与 DLL 导出 10062 先于 10060 一致）。类方法 10063 优先于返回。
        if (!is_subptr_basic_return_type(method.ret_type)) {
            BindDiagnostic diagnostic;
            diagnostic.code = "ECL_10062";
            diagnostic.name = text_of(program, method.name);
            diagnostic.message =
                "错误(10062): 被取地址的子程序“" + diagnostic.name +
                "”不能返回非基本数据类型数据。";
            diagnostic.ref_kind = ast::RefKind::SubPtr;
            diagnostic.file = loc.file_id != 0
                                  ? text_of(program, loc.file_id)
                                  : options.source_name;
            diagnostic.line = loc.line;
            diagnostic.column = loc.column;
            diagnostic.code_offset = loc.byte_offset;
            diagnostic.method_tag = method.tag;
            append_error(result, std::move(diagnostic));
            continue;
        }
        if (method.params.begin + method.params.count > program.vars.size()) {
            continue;
        }
        for (std::uint32_t k = 0; k < method.params.count; ++k) {
            const ast::VarDecl& decl =
                program.vars[method.params.begin + k];
            const bool is_array = decl.dims != 0 || (decl.flags & 8u) != 0 ||
                                  (decl.type & 0x20000000u) != 0;
            const bool is_nullable = (decl.flags & 4u) != 0;
            const bool is_binary =
                (decl.type & ~0x20000000u) == kTypeBinary;
            if (!is_array && !is_nullable && !is_binary) continue;
            BindDiagnostic diagnostic;
            diagnostic.name = text_of(program, method.name);
            diagnostic.ref_kind = ast::RefKind::SubPtr;
            diagnostic.file = loc.file_id != 0
                                  ? text_of(program, loc.file_id)
                                  : options.source_name;
            diagnostic.line = loc.line;
            diagnostic.column = loc.column;
            diagnostic.code_offset = loc.byte_offset;
            diagnostic.method_tag = method.tag;
            const std::string param = std::to_string(k + 1);
            if (is_array) {
                diagnostic.code = "ECL_10060";
                diagnostic.message =
                    "错误(10060): 被取地址的子程序“" + diagnostic.name +
                    "”的参数 " + param + " 不能为数组。";
            } else if (is_nullable) {
                diagnostic.code = "ECL_10061";
                diagnostic.message =
                    "错误(10061): 被取地址的子程序“" + diagnostic.name +
                    "”的参数 " + param + " 不能具有“可空”标志。";
            } else {
                diagnostic.code = "ECL_10063";
                diagnostic.message =
                    "错误(10063): 被取地址的子程序“" + diagnostic.name +
                    "”的参数 " + param +
                    " 必须是基本数据类型，且不能为字节集。";
            }
            append_error(result, std::move(diagnostic));
            break;
        }
    }
}

class Checker {
public:
    Checker(const ast::Program& program, const BindOptions& options,
            BindResult& result)
        : program_(program), options_(options), result_(result) {
        imported_method_tags_.insert(options_.imported_method_tags.begin(),
                                     options_.imported_method_tags.end());
    }

    void run() {
        Symbols symbols;
        std::vector<BindDiagnostic> duplicate_diagnostics;
        BindStats ignored;
        symbols.build(program_, options_, ignored, duplicate_diagnostics);
        // R30-C30-3a：check 的 `.e` 路径此前只复制库统计，导致
        // assemblies/methods/variables/constants/types/dlls 全为 0，而 refs
        // 正常。这里把 Symbols::build 已算出的结构计数全部带出；它不写
        // errors/warnings/refs/bound，故不影响既有诊断/退出码。
        result_.stats.assemblies = ignored.assemblies;
        result_.stats.methods = ignored.methods;
        result_.stats.variables = ignored.variables;
        result_.stats.constants = ignored.constants;
        result_.stats.types = ignored.types;
        result_.stats.dlls = ignored.dlls;
        result_.stats.libraries = ignored.libraries;
        result_.stats.library_commands = ignored.library_commands;
        result_.stats.library_constants = ignored.library_constants;
        // `.e` 的 TAG 由官方编译器/parse_e 预先写入，check 不重新分配；
        // 这里统计实际存在的非零 TAG 数，避免 `tags` 恒为 0 误导调用方。
        result_.stats.tags_assigned = 0;
        for (const ast::Assembly& assembly : program_.assemblies) {
            if (assembly.tag != 0) ++result_.stats.tags_assigned;
        }
        for (const ast::Method& method : program_.methods) {
            if (method.tag != 0) ++result_.stats.tags_assigned;
        }
        for (const ast::VarDecl& var : program_.vars) {
            if (var.tag != 0) ++result_.stats.tags_assigned;
        }
        for (const ast::ConstDecl& constant : program_.consts) {
            if (constant.tag != 0) ++result_.stats.tags_assigned;
        }
        for (const ast::TypeDecl& type : program_.types) {
            if (type.tag != 0) ++result_.stats.tags_assigned;
        }
        for (const ast::DllDecl& dll : program_.dlls) {
            if (dll.tag != 0) ++result_.stats.tags_assigned;
        }
        // 与 exe 通路共用同一提升规则（DECL_DUPLICATE / DECL_CYCLE /
        // ECL_10128/10129/10131/10134 / BIND_TAG_DUPLICATE），保证 check/exe
        // 同码。
        promote_declaration_diagnostics(duplicate_diagnostics, result_);
        // C24-5：`.e` check 也在 bind 阶段拒绝 DLL 组件类型（10057/10053），
        // 与 txt/t2e 路径共用同一份库元数据探测。
        {
            const std::size_t before = result_.diagnostics.size();
            check_dll_component_params(program_, symbols, options_,
                                       result_.assembly_tag_aliases, result_);
            check_dll_return_types(program_, options_, result_);
            check_startup_signature(program_, options_, result_);
            check_class_overrides(program_, symbols, options_, result_);
            check_type_recursion(program_, options_, result_);
            for (std::size_t i = before; i < result_.diagnostics.size(); ++i) {
                BindDiagnostic& diagnostic = result_.diagnostics[i];
                if (diagnostic.severity == Severity::Error) {
                    ++result_.stats.errors;
                } else {
                    ++result_.stats.warnings;
                }
            }
        }
        report_cross_table_duplicates(program_, options_, result_);
        // C40-3：字节集成员数组“元素再取字节”（1 维数组 `c.b[i][j]`）
        // 在 ECL/ecxx 都运行期挂起；静态维数可知时在绑定阶段明确拒绝。
        // 导入方法已按 imported_method_tags 跳过；导入引用区间另有
        // imported_ref_begin 回退，句柄集合传空即可（G-C）。
        {
            static const std::unordered_set<std::uint32_t> kNoImportedRefs;
            report_byte_set_member_multi_index(program_, symbols, options_,
                                               kNoImportedRefs, result_);
        }
        // B16-7：可达方法集合先算（一次 BFS），PARSE 门控与后面的调用/返回
        // 检查共用；绑定校验只读 AST，不影响可达性结果。
        ReturnCheckOptions return_options;
        return_options.source_name = options_.source_name;
        return_options.lib_command_ret_type =
            [&symbols](std::uint16_t lib, std::uint32_t tag) {
                return lib_command_static_ret(symbols.command(lib, tag));
            };
        return_options.property_probe = make_property_probe(symbols);
        return_options.component_type_name = make_component_type_probe(symbols);
        return_options.library_type_probe = make_library_type_probe(symbols);
        return_options.type_aliases = &result_.assembly_tag_aliases;
        // B101 S5：文本行预绑定的控件/菜单接收者通过 TAG → 单元类型码定型
        // （`编辑框1.内容 ＝ 1` → 10044）。
        return_options.control_types = &options_.control_types;
        // P5：check_returns 复用本处已建好的方法级变量索引。
        return_options.method_var_by_tag_table = &symbols.method_var_by_tag;
        // B101f：DLL 公开导出方法作为可达根（未被调用也检查方法体）。
        append_dll_export_roots(program_, options_, return_options);
        // B100 R6 Q1：被可达 `载入 (窗口X)` 引用的窗口的事件方法是可达根。
        return_options.window_event_methods = options_.window_event_methods;
        // B123：事件方法的空白 `返回 ()` 放行。
        return_options.event_method_tags = options_.event_method_tags;
        std::vector<std::uint8_t> reachable =
            compute_reachable_methods(program_, return_options);
        clear_imported_reachable(program_, options_, reachable);
        // B100 Q3：`&方法` 目标并入共享可达集合，CallChecker/check_returns
        // 与 10092/SubPtr 同口径（ECL 把 `&f` 当编译根）。
        reachable = method_reachability_with_subptr(program_, reachable,
                                                    &imported_method_tags_);
        return_options.reachable = &reachable;
        // C97-1 / B98：`&方法`（SubPtr）目标形参取地址拒绝
        // （10060 数组 / 10061 可空 / 10063 字节集），只报可达方法体中的
        // `&` 引用（ECL 不编译不可达方法）。
        report_subptr_param_kinds(program_, symbols, options_, result_,
                                  &reachable);
        // 伪装代码：check 默认按可达性定级（不可达方法 warning），
        // check --strict-all 关闭门控恢复全部 error。
        check_disguised_code(&reachable);
        // W30：.e 的最终常量 TAG 校验（显式 @TAG 写法的非法值）。
        report_invalid_constant_tags(program_, options_, result_, false);
        // B98：10092 只对可达（会被编译）的方法报；`&方法` 目标为编译根。
        check_self_assignment(program_, options_, result_,
                              &imported_method_tags_, &reachable, &symbols);
        build_member_context();
        // C25-4：祖先程序集成员访问（ECL 10008 显式成员 / 10006 裸名）。
        // 已被该扫描诊断的引用不再走通用引用校验：10006 的裸名 TAG 本来
        // 就不在变量表，再报一条 BIND_NOT_FOUND 会与 ECL 的量级不符。
        std::unordered_set<std::uint32_t> inherited_diagnosed_refs;
        check_inherited_members(symbols, &inherited_diagnosed_refs);
        // 2026-11-28 用户规则：类成员变量外部访问（类内/派生类放行），
        // 跳过祖先/模块扫描已诊断的同一引用。
        report_external_class_member_access(program_, symbols, options_,
                                            inherited_diagnosed_refs, result_);
        for (std::size_t i = 0; i < program_.arena.refs.size(); ++i) {
            if (inherited_diagnosed_refs.count(
                    static_cast<std::uint32_t>(i + 1)) != 0) {
                continue;
            }
            // 模块导入追加的引用全部属于模块克隆 AST（含孤儿节点），不是
            // 消费者源码；不得计入 BIND_NOT_FOUND/TAG 越界诊断。
            if (i >= options_.imported_ref_begin) continue;
            const ast::Ref& ref = program_.arena.refs[i];
            if (ref.bound == 0) continue;  // 文本代码行：编译期跳过
            ++result_.stats.refs;
            // `.e` 的引用在 parse_e 中已带 TAG；这里如实统计已绑定引用，
            // 避免 check --json 的 bound 恒为 0（R30-C30-3a）。
            ++result_.stats.bound;
            current_loc_ = ast::ref_loc_at(program_, static_cast<ast::RefId>(i + 1));
            check_ref(ref, symbols);
        }
        // 调用/返回检查复用上面的可达方法集合（同一次 BFS 结果）。
        CallChecker call_checker(program_, symbols, options_, result_,
                                 &reachable);
        call_checker.run();
        // B101 D5：模块工程公开方法体的数组命令错误（窄口径）。
        run_module_array_root_check(program_, symbols, options_, reachable,
                                    result_);
        // 返回值检查（ECL 10044/10022/10066）：可达性门控，只读 AST。
        check_returns(program_, return_options, result_);
        // B101 S1：模块公开方法（常规可达集之外）的 10044 是 ECL 模块
        // 编译根错误。只报告 10044，见 run_module_type_root_check。
        run_module_type_root_check(program_, symbols, options_, reachable,
                                   result_);
    }

private:
    const ast::Program& program_;
    const BindOptions& options_;
    BindResult& result_;
    std::unordered_map<std::uint32_t, std::uint32_t> member_type_codes_;
    std::unordered_map<std::uint32_t, std::uint32_t> literal_indices_;
    ast::SourceLoc current_loc_;  // 当前引用位置（W9d）
    std::unordered_set<std::uint32_t> imported_method_tags_;

    void add_error(BindDiagnostic diagnostic) {
        if (diagnostic.severity == Severity::Error) {
            ++result_.stats.errors;
        } else {
            ++result_.stats.warnings;
        }
        result_.diagnostics.push_back(std::move(diagnostic));
    }

    // W13c：.e 里的 flags=0x40 文本行 / 错误恢复 RawStmt 是伪装代码，
    // 严格编译拒绝（tolerant 时降级为 warning，供诊断观察）。
    // B16-7：options_.disguised_reachable_only 时按可达性定级
    // （不可达方法 warning），供 check 与 exe 的可达口径对齐。
    void check_disguised_code(const std::vector<std::uint8_t>* reachable) {
        report_disguised_code(program_, options_, result_,
                              options_.imported_stmt_begin, reachable);
    }

    void check_inherited_members(
        const Symbols& symbols,
        std::unordered_set<std::uint32_t>* diagnosed_refs) {
        // 导入方法体经 imported_body_ 口径扫描；非导入方法体内的引用
        // 全部位于 imported_ref_begin 之前，句柄集合传空即可（G-C）。
        static const std::unordered_set<std::uint32_t> kNoImportedRefs;
        scan_inherited_members(program_, symbols, options_, kNoImportedRefs,
                               result_, diagnosed_refs);
    }

    void build_member_context() {
        // 这些 map 只服务消费者引用；导入表达式从 imported_expr_begin 起
        // 连续追加，无需扫描（未记录时维持全量）。
        const std::size_t expr_limit =
            options_.imported_expr_begin == static_cast<std::size_t>(-1)
                ? program_.arena.exprs.size()
                : std::min(options_.imported_expr_begin,
                           program_.arena.exprs.size());
        for (std::size_t i = 0; i < expr_limit; ++i) {
            const ast::Expr& expr = program_.arena.exprs[i];
            if (expr.kind == ast::ExprKind::Member && expr.ref != 0) {
                member_type_codes_.emplace(expr.ref, expr.u32a);
            }
            if (expr.kind == ast::ExprKind::Literal && expr.ref != 0) {
                literal_indices_.emplace(expr.ref, expr.u32b);
            }
        }
    }

    std::string name_of(const ast::Ref& ref) const {
        return text_of(program_, ref.name);
    }

    static std::string message_code(const char* /*code*/,
                                    const std::string& name,
                                    const std::string& detail) {
        return name + (detail.empty() ? std::string() : "（" + detail + "）");
    }

    void tag_error(const char* code, const ast::Ref& ref, std::string detail) {
        BindDiagnostic diagnostic;
        diagnostic.code = code;
        diagnostic.name = name_of(ref);
        diagnostic.ref_kind = ref.kind;
        diagnostic.file = current_loc_.file_id != 0
                              ? text_of(program_, current_loc_.file_id)
                              : options_.source_name;
        diagnostic.line = current_loc_.line;
        diagnostic.column = current_loc_.column;
        diagnostic.message =
            message_code(code, diagnostic.name.empty() ? "(无名引用)"
                                                       : diagnostic.name,
                         detail);
        add_error(std::move(diagnostic));
    }

    // 模块类程序集变量对消费者按名不可见（b26 §3/§4 P2）：接收者能解析到
    // 0x49 类程序集、成员 TAG 属 0x15/0x35 空间时，ECL 给出 10008（引号内
    // 空名），而不是通用的 BIND_NOT_FOUND“不在成员表”。位置按当前引用。
    void module_member_not_found(const ast::Ref& ref) {
        BindDiagnostic diagnostic;
        diagnostic.code = kInheritedMemberNotFound;
        diagnostic.name = name_of(ref);
        diagnostic.ref_kind = ref.kind;
        diagnostic.file = current_loc_.file_id != 0
                              ? text_of(program_, current_loc_.file_id)
                              : options_.source_name;
        diagnostic.line = current_loc_.line;
        diagnostic.column = current_loc_.column;
        diagnostic.code_offset = current_loc_.byte_offset;
        diagnostic.reason = "模块类程序集变量";
        diagnostic.message = "指定的成员名称“”未找到。";
        add_error(std::move(diagnostic));
    }

    // 0x500 名字存在但声明表无 TAG：不是坏引用，而是模块代码生成未实现。
    // 单独归类并用警告级，避免真实大工程被误报成 BIND_NOT_FOUND。
    void module_symbol(const ast::Ref& ref, const std::string& detail) {
        BindDiagnostic diagnostic;
        diagnostic.code = kModuleSymbol;
        diagnostic.name = name_of(ref);
        diagnostic.ref_kind = ref.kind;
        diagnostic.file = current_loc_.file_id != 0
                              ? text_of(program_, current_loc_.file_id)
                              : options_.source_name;
        diagnostic.line = current_loc_.line;
        diagnostic.column = current_loc_.column;
        diagnostic.severity = Severity::Warning;
        diagnostic.message =
            (diagnostic.name.empty() ? std::string("模块符号")
                                     : "模块符号「" + diagnostic.name + "」") +
            "（代码生成未实现" +
            (diagnostic.name.empty() || detail.empty() ? "" : "，" + detail) +
            "）";
        add_error(std::move(diagnostic));
    }

    const char* kind_of_tag(std::uint32_t tag, const Symbols& symbols,
                            std::string& owner) const {
        const auto method = symbols.method_by_tag.find(tag);
        if (method != symbols.method_by_tag.end()) {
            owner = symbols.method_name(method->second);
            return "方法";
        }
        const auto var = symbols.var_by_tag.find(tag);
        if (var != symbols.var_by_tag.end()) {
            owner = text_of(program_, program_.vars[var->second].name);
            return symbols.member_tags.count(tag) != 0 ? "成员" : "变量";
        }
        const auto constant = symbols.const_by_tag.find(tag);
        if (constant != symbols.const_by_tag.end()) {
            owner = text_of(program_, program_.consts[constant->second].name);
            return "常量";
        }
        const auto type = symbols.type_by_tag.find(tag);
        if (type != symbols.type_by_tag.end()) {
            owner = text_of(program_, program_.types[type->second].name);
            return "类型";
        }
        const auto dll = symbols.dll_by_tag.find(tag);
        if (dll != symbols.dll_by_tag.end()) {
            owner = text_of(program_, program_.dlls[dll->second].name);
            return "DLL";
        }
        const auto assembly = symbols.assembly_by_tag.find(tag);
        if (assembly != symbols.assembly_by_tag.end()) {
            owner = text_of(program_, program_.assemblies[assembly->second].name);
            return "程序集";
        }
        const auto window = symbols.window_by_tag.find(tag);
        if (window != symbols.window_by_tag.end()) {
            owner = text_of(program_, program_.windows[window->second].name);
            return "窗口";
        }
        return nullptr;
    }

    void expect_tag(const ast::Ref& ref, const Symbols& symbols,
                    const std::unordered_map<std::uint32_t, std::uint32_t>& table,
                    const char* expected) {
        if (ref.tag == 0) {
            tag_error(kTagInvalid, ref, "缺少 TAG");
            return;
        }
        if (table.find(ref.tag) != table.end()) return;
        std::string owner;
        const char* actual = kind_of_tag(ref.tag, symbols, owner);
        if (actual != nullptr) {
            tag_error(kTagKind, ref,
                      std::string("TAG ") + hex_tag(ref.tag) + " 属于" + actual +
                          "「" + owner + "」，期望" + expected);
            return;
        }
        tag_error(kNotFound, ref,
                  std::string("TAG ") + hex_tag(ref.tag) + " 不在" + expected +
                      "表中");
    }

    void check_ref(const ast::Ref& ref, const Symbols& symbols) {
        switch (ref.kind) {
            case ast::RefKind::Variable: {
                if (ref.tag == 0) {
                    tag_error(kTagInvalid, ref, "变量引用缺少 TAG");
                    return;
                }
                // ECL 链式调用接收者占位变量（0x0500FFFE）：模块实现体
                // 中的真实 ECL 编码，不是变量表符号，codegen 自行处理。
                if (ref.tag == 0x0500FFFEu) return;
                if (symbols.var_by_tag.find(ref.tag) !=
                        symbols.var_by_tag.end() ||
                    symbols.window_by_tag.find(ref.tag) !=
                        symbols.window_by_tag.end()) {
                    return;
                }
                // 窗口/控件/菜单对象标识：parse_e 的窗口声明只保留自身 TAG，
                // 资源段的窗口对象/控件/菜单 TAG 表尚未进入 AST。0x06/0x16/
                // 0x26/0x52 空间是合法的对象变量引用（test1/test2/test4/test5
                // 与大样本实测）。
                {
                    const std::uint32_t space = (ref.tag >> 24) & 0xFFu;
                    if (space == 0x06u || space == 0x16u || space == 0x26u ||
                        space == 0x52u) {
                        return;
                    }
                }
                std::string owner;
                const char* actual = kind_of_tag(ref.tag, symbols, owner);
                if (actual != nullptr) {
                    tag_error(kTagKind, ref,
                              std::string("TAG ") + hex_tag(ref.tag) + " 属于" +
                                  actual + "「" + owner + "」，期望变量");
                } else if (is_module_symbol(ref.tag)) {
                    module_symbol(ref, "变量 TAG " + hex_tag(ref.tag));
                } else {
                    tag_error(kNotFound, ref,
                              std::string("变量 TAG ") + hex_tag(ref.tag) +
                                  " 不在变量表");
                }
                return;
            }
            case ast::RefKind::Method:
                if (ref.lib == kLibDll) {
                    expect_tag(ref, symbols, symbols.dll_by_tag, "DLL命令");
                    return;
                }
                if (ref.lib == kLibUser) {
                    if (symbols.method_by_tag.find(ref.tag) !=
                        symbols.method_by_tag.end()) {
                        return;
                    }
                    if (is_module_symbol(ref.tag)) {
                        module_symbol(ref, "方法 TAG " + hex_tag(ref.tag));
                        return;
                    }
                    tag_error(kNotFound, ref,
                              std::string("方法 TAG ") + hex_tag(ref.tag) +
                                  " 不在方法表（占位/模块符号未解析）");
                    return;
                }
                expect_tag(ref, symbols, symbols.method_by_tag, "方法");
                return;
            case ast::RefKind::SubPtr:
                expect_tag(ref, symbols, symbols.method_by_tag, "方法");
                return;
            case ast::RefKind::Constant:
                if (ref.tag != 0 &&
                    symbols.const_by_tag.find(ref.tag) !=
                        symbols.const_by_tag.end()) {
                    return;
                }
                if (ref.tag != 0 && is_module_symbol(ref.tag)) {
                    module_symbol(ref, "常量 TAG " + hex_tag(ref.tag));
                    return;
                }
                // B126/H：`.e` 段 5 字节码 `1B <TAG>` 引用、但常量表与全部
                // 模块 `.ec` 都没有的无名常量，是 IDE 遗留的陈旧引用。ECL
                // 动态编译接受（样本 0x280201D2 仅 2 处，常量表与 30 个模块
                // 均无；ECL `-d` rc=1）。ref.name==0 表示该引用没有源码
                // `#常量` 名也没有 0x500 符号名，纯字节码 TAG；有名未知常量
                // （源码 `#X`/0x500 名）仍按 BIND_NOT_FOUND 报告，不放宽。
                if (ref.tag != 0 && ref.name == 0) return;
                expect_tag(ref, symbols, symbols.const_by_tag, "常量");
                return;
            case ast::RefKind::Type:
                expect_tag(ref, symbols, symbols.type_by_tag, "类型");
                return;
            case ast::RefKind::Dll:
                expect_tag(ref, symbols, symbols.dll_by_tag, "DLL命令");
                return;
            case ast::RefKind::Member: {
                if (ref.tag == 0) {
                    tag_error(kTagInvalid, ref, "成员引用缺少 TAG");
                    return;
                }
                if (symbols.member_tags.count(ref.tag) != 0) return;
                // 窗口资源成员（0x16 控件/0x26 菜单 TAG）：来自资源段，
                // 不是程序集成员表条目。只放行调用方（check `.e`）从
                // WindowSet 实际登记的 TAG，不能按 TAG 前缀放行。
                if (options_.control_types.find(ref.tag) !=
                    options_.control_types.end()) {
                    return;
                }
                // 库类型成员/属性序号是小的库内索引，不是 0xNNxxxxxx TAG；
                // 其名字/属性表尚未进入 AST（W7 元数据只有数量），不能按表校验。
                if (ref.tag < 0x00010000u) return;
                const auto context = member_type_codes_.find(
                    static_cast<std::uint32_t>(&ref - program_.arena.refs.data()) +
                    1);
                std::uint32_t type_code = 0;
                if (context != member_type_codes_.end()) type_code = context->second;
                if ((type_code & 0xFFFF0000u) == 0x00010000u ||
                    (type_code & 0xFFFF0000u) == 0x00030000u ||
                    (type_code & 0xFFFF0000u) == 0x00040000u) {
                    // 库类型成员：属性名/索引不在 AST 声明表内，按元数据类型有效即可。
                    const std::uint32_t raw = type_code & 0xFFFFu;
                    if (raw != 0 &&
                        raw - 1 < symbols.library_type_count(0)) {
                        return;
                    }
                }
                // 悬空成员 TAG（t2e 产物的 0x15E0xxxx 等）且接收者解析到
                // 0x49 类程序集：ECL 名称连接只认消费者 `.e` 的类直接成员
                // 表 → 10008（空名），不是 BIND_NOT_FOUND“不在成员表”。
                // 与 check/exe 共用的 scan_inherited_members 使用同一判定。
                if (is_dangling_class_member(program_, symbols, ref.tag,
                                             type_code)) {
                    module_member_not_found(ref);
                    return;
                }
                std::string owner;
                const char* actual = kind_of_tag(ref.tag, symbols, owner);
                if (actual != nullptr) {
                    tag_error(kTagKind, ref,
                              std::string("成员 TAG ") + hex_tag(ref.tag) +
                                  " 属于" + actual + "「" + owner + "」");
                } else if (is_module_symbol(ref.tag)) {
                    module_symbol(ref, "成员 TAG " + hex_tag(ref.tag));
                } else {
                    tag_error(kNotFound, ref,
                              std::string("成员 TAG ") + hex_tag(ref.tag) +
                                  " 不在成员表");
                }
                return;
            }
            case ast::RefKind::Window:
                expect_tag(ref, symbols, symbols.window_by_tag, "窗口");
                return;
            case ast::RefKind::Module:
                if (is_module_symbol(ref.tag)) {
                    module_symbol(ref, "TAG " + hex_tag(ref.tag));
                } else {
                    tag_error(kNotFound, ref,
                              "模块符号表未解析（0x500 无此 TAG）");
                }
                return;
            case ast::RefKind::Core: {
                // B123：`lib == 0xFFFF`（ast::kNoModuleLibrary）是 parse_e
                // 对 `6A idx lib=0xFFFF` 形态的哨兵归类。ECL 接受该构造并
                // 编译成功（probeC_fixed.e 实测 rc=1，产出 exe）；旧实现把
                // 它当“核心库 lib 必须为 0”误报 BIND_TAG_RANGE。放行哨兵，
                // 不按核心命令序号检查（其 idx 不在 krnln 命令表内）。
                if (ref.lib != 0) {
                    if (ref.lib == ast::kNoModuleLibrary) return;
                    tag_error(kTagRange, ref,
                              "核心库引用的 lib 必须为 0，实际 " +
                                  std::to_string(ref.lib));
                    return;
                }
                if (ref.tag < 48) return;  // 核心运算符/固定 TAG
                const std::uint32_t count = symbols.library_command_count(0);
                if (count != 0 && ref.tag >= count) {
                    tag_error(kTagRange, ref,
                              "核心命令序号 " + std::to_string(ref.tag) +
                                  " 越界（命令数 " + std::to_string(count) +
                                  "）");
                }
                return;
            }
            case ast::RefKind::Lib: {
                if (ref.lib >= program_.libraries.size()) {
                    tag_error(kTagRange, ref,
                              "支持库索引 " + std::to_string(ref.lib) +
                                  " 越界（支持库数 " +
                                  std::to_string(program_.libraries.size()) +
                                  "）");
                    return;
                }
                const std::uint32_t count =
                    symbols.library_command_count(ref.lib);
                if (count != 0 && ref.tag >= count) {
                    tag_error(kTagRange, ref,
                              "支持库命令序号 " + std::to_string(ref.tag) +
                                  " 越界（命令数 " + std::to_string(count) +
                                  "）");
                }
                return;
            }
            case ast::RefKind::LibConst: {
                if (ref.lib >= program_.libraries.size()) {
                    tag_error(kTagRange, ref, "库常量支持库索引越界");
                    return;
                }
                const std::uint32_t count =
                    symbols.library_constant_count(ref.lib);
                const auto index = literal_indices_.find(
                    static_cast<std::uint32_t>(&ref - program_.arena.refs.data()) +
                    1);
                if (count != 0 && index != literal_indices_.end() &&
                    index->second >= count) {
                    tag_error(kTagRange, ref,
                              "库常量序号 " + std::to_string(index->second) +
                                  " 越界（常量数 " + std::to_string(count) +
                                  "）");
                }
                return;
            }
            case ast::RefKind::TypeEnum: {
                if (ref.lib >= program_.libraries.size()) {
                    tag_error(kTagRange, ref, "类型枚举支持库索引越界");
                    return;
                }
                const std::uint32_t count =
                    symbols.library_type_count(ref.lib);
                const auto index = literal_indices_.find(
                    static_cast<std::uint32_t>(&ref - program_.arena.refs.data()) +
                    1);
                if (count != 0 && index != literal_indices_.end() &&
                    index->second >= count) {
                    tag_error(kTagRange, ref,
                              "类型枚举类型序号 " +
                                  std::to_string(index->second) + " 越界（类型数 " +
                                  std::to_string(count) + "）");
                }
                return;
            }
        }
    }
};

// 编排入口包装（CallChecker 类保持只在本 TU 可见；行为与原 bind.cpp 直接构造一致）。
void run_call_checker(const ast::Program& program, const Symbols& symbols,
                      const BindOptions& options, BindResult& result,
                      const std::vector<std::uint8_t>* reachable) {
    CallChecker call_checker(program, symbols, options, result, reachable);
    call_checker.run();
}

// 2026-11-28：类成员变量外部访问（用户规则，比 ECL 更严格；ECL 仅跨模块
// 拒绝）。判定只看成员声明所属程序集与当前方法 owner 的基链关系，与成员
// flags 无关（类成员没有 `公开` 语义）。窗口控件/菜单/库属性不在
// assembly.members 表内，天然不触发。
void report_external_class_member_access(
    const ast::Program& program, const Symbols& symbols,
    const BindOptions& options,
    const std::unordered_set<std::uint32_t>& skip_refs,
    BindResult& result) {
    const std::size_t assembly_count = program.assemblies.size();
    if (assembly_count == 0 || program.vars.empty()) return;
    std::vector<std::uint8_t> class_assembly(assembly_count, 0);
    for (std::size_t i = 0; i < assembly_count; ++i) {
        if ((program.assemblies[i].tag >> 24) == 0x49u) {
            class_assembly[i] = 1;
        }
    }
    // assign_tags 可能把 txt 类程序集的 0x49 占位 TAG 重排到其它空间；
    // 旧 TAG → 新 TAG 别名仍是类程序集。
    for (const auto& [old_tag, new_tag] : result.assembly_tag_aliases) {
        if ((old_tag >> 24) != 0x49u) continue;
        const auto found = symbols.assembly_by_tag.find(new_tag);
        if (found != symbols.assembly_by_tag.end() &&
            found->second < assembly_count) {
            class_assembly[found->second] = 1;
        }
    }
    for (const std::uint32_t tag : options.imported_class_tags) {
        const auto found = symbols.assembly_by_tag.find(tag);
        if (found != symbols.assembly_by_tag.end() &&
            found->second < assembly_count) {
            class_assembly[found->second] = 1;
        }
    }
    // 变量下标 → 类程序集下标（只登记类程序集的成员；先到先得）。
    std::vector<std::uint32_t> var_assembly(program.vars.size(), UINT32_MAX);
    bool any_class_member = false;
    for (std::size_t i = 0; i < assembly_count; ++i) {
        if (class_assembly[i] == 0) continue;
        const ast::Assembly& assembly = program.assemblies[i];
        if (assembly.members.begin > program.vars.size() ||
            assembly.members.count >
                program.vars.size() - assembly.members.begin) {
            continue;
        }
        for (std::uint32_t k = 0; k < assembly.members.count; ++k) {
            const std::size_t index = assembly.members.begin + k;
            if (var_assembly[index] != UINT32_MAX) continue;
            var_assembly[index] = static_cast<std::uint32_t>(i);
            any_class_member = true;
        }
    }
    if (!any_class_member) return;

    const auto is_descendant = [&](std::uint32_t derived,
                                   std::uint32_t ancestor) {
        std::uint32_t current = derived;
        std::size_t guard = 0;
        while (current != UINT32_MAX && current < assembly_count &&
               guard++ <= assembly_count) {
            if (current == ancestor) return true;
            const std::uint32_t base = program.assemblies[current].base;
            if (base == 0) break;
            const auto found = symbols.assembly_by_tag.find(base);
            if (found == symbols.assembly_by_tag.end()) break;
            current = found->second;
        }
        return false;
    };

    class AccessScan final : public ast::RecursiveVisitor {
    public:
        AccessScan(const ast::Program& program, const Symbols& symbols,
                   const BindOptions& options,
                   const std::vector<std::uint32_t>& var_assembly,
                   const std::vector<std::uint8_t>& source_class,
                   const std::vector<std::unordered_set<std::uint32_t>>&
                       own_members,
                   const std::unordered_set<std::uint32_t>& skip_refs,
                   BindResult& result,
                   const decltype(is_descendant)& is_descendant)
            : ast::RecursiveVisitor(program),
              program_(program),
              symbols_(symbols),
              options_(options),
              var_assembly_(var_assembly),
              source_class_(source_class),
              own_members_(own_members),
              skip_refs_(skip_refs),
              result_(result),
              is_descendant_(is_descendant) {}

        // 复用同一个 visitor 逐方法扫描：RecursiveVisitor 的 seen 表按
        // arena 规模分配，逐方法构造会放大到 O(方法数 × arena)（与
        // bind_rewrite/module_import 的既有做法一致）。
        void begin_method(std::uint32_t method_index, std::uint32_t method_tag,
                          std::uint32_t owner_assembly) {
            method_index_ = method_index;
            method_tag_ = method_tag;
            owner_assembly_ = owner_assembly;
            reset();
        }

        void enter_expr(ast::ExprId, const ast::Expr& expr) override {
            if (expr.kind != ast::ExprKind::Member || expr.ref == 0) return;
            if (skip_refs_.count(expr.ref) != 0) return;
            if (options_.imported_ref_begin != static_cast<std::size_t>(-1) &&
                static_cast<std::size_t>(expr.ref - 1) >=
                    options_.imported_ref_begin) {
                return;
            }
            const ast::Ref* ref = ast::ref_at(program_, expr.ref);
            if (ref == nullptr || ref->bound == 0 ||
                ref->kind != ast::RefKind::Member) {
                return;
            }
            // 祖先程序集成员规则（R24-C4）已由 binder/scan_inherited_members
            // 报同一 10008；这里跳过，避免重复诊断。判据与 binder
            // resolve_member_access 一致：接收者静态类型是源码类且其直接
            // 成员表没有该 TAG。
            if (expr.u32a != 0) {
                const std::uint32_t receiver = receiver_assembly_index(
                    symbols_, expr.u32a & ~0x20000000u);
                if (receiver < source_class_.size() &&
                    source_class_[receiver] != 0 &&
                    own_members_[receiver].count(ref->tag) == 0) {
                    return;
                }
            }
            const auto variable = symbols_.var_by_tag.find(ref->tag);
            if (variable == symbols_.var_by_tag.end() ||
                variable->second >= var_assembly_.size()) {
                return;
            }
            const std::uint32_t declaring = var_assembly_[variable->second];
            if (declaring == UINT32_MAX) return;  // 非程序集成员
            if (owner_assembly_ == declaring) return;
            if (owner_assembly_ != UINT32_MAX &&
                is_descendant_(owner_assembly_, declaring)) {
                return;  // 类自身/派生类内部访问
            }
            std::string name =
                text_of(program_, program_.vars[variable->second].name);
            if (name.empty()) name = text_of(program_, ref->name);
            BindDiagnostic diagnostic;
            diagnostic.code = kInheritedMemberNotFound;
            diagnostic.name = name;
            diagnostic.ref_kind = ast::RefKind::Member;
            diagnostic.file = expr.loc.file_id != 0
                                  ? text_of(program_, expr.loc.file_id)
                                  : options_.source_name;
            diagnostic.line = expr.loc.line;
            diagnostic.column = expr.loc.column;
            diagnostic.method_index = method_index_;
            diagnostic.method_tag = method_tag_;
            diagnostic.code_offset =
                expr.offset != 0 ? expr.offset : expr.loc.byte_offset;
            diagnostic.reason = "类成员变量外部访问";
            diagnostic.message = "错误(10008): 指定的成员名称“" + name +
                                 "”未找到。";
            if (diagnostic.severity == Severity::Error) {
                ++result_.stats.errors;
            } else {
                ++result_.stats.warnings;
            }
            result_.diagnostics.push_back(std::move(diagnostic));
        }

    private:
        const ast::Program& program_;
        const Symbols& symbols_;
        const BindOptions& options_;
        const std::vector<std::uint32_t>& var_assembly_;
        const std::vector<std::uint8_t>& source_class_;
        const std::vector<std::unordered_set<std::uint32_t>>& own_members_;
        const std::unordered_set<std::uint32_t>& skip_refs_;
        std::uint32_t method_index_ = 0;
        std::uint32_t method_tag_ = 0;
        std::uint32_t owner_assembly_ = 0;
        BindResult& result_;
        const decltype(is_descendant)& is_descendant_;
    };

    std::unordered_set<std::uint32_t> imported_methods(
        options.imported_method_tags.begin(), options.imported_method_tags.end());
    std::unordered_set<std::uint32_t> imported_classes(
        options.imported_class_tags.begin(), options.imported_class_tags.end());
    // 一次建表：祖先规则跳过判据（源码类 + 直接成员表）原本对每个成员
    // 表达式调用 is_project_source_class（构造程序集名）并线性扫描成员表；
    // 预建后逐表达式只做 O(1) 查表，判定结果逐项相同。
    std::vector<std::uint8_t> source_class(assembly_count, 0);
    std::vector<std::unordered_set<std::uint32_t>> own_members(assembly_count);
    for (std::size_t i = 0; i < assembly_count; ++i) {
        if (!is_project_source_class(program, options, symbols,
                                     static_cast<std::uint32_t>(i))) {
            continue;
        }
        source_class[i] = 1;
        const ast::Assembly& assembly = program.assemblies[i];
        if (assembly.members.begin > program.vars.size() ||
            assembly.members.count >
                program.vars.size() - assembly.members.begin) {
            continue;
        }
        for (std::uint32_t k = 0; k < assembly.members.count; ++k) {
            own_members[i].insert(
                program.vars[assembly.members.begin + k].tag);
        }
    }
    AccessScan scan(program, symbols, options, var_assembly, source_class,
                    own_members, skip_refs, result, is_descendant);
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        const ast::Method& method = program.methods[i];
        // 模块方法体由 ECL 预编译，不属于消费者源码；其类内访问不应误报。
        if (imported_methods.count(method.tag) != 0) continue;
        std::uint32_t owner = UINT32_MAX;
        const auto found = symbols.assembly_by_tag.find(method.owner);
        if (found != symbols.assembly_by_tag.end()) owner = found->second;
        if (owner != UINT32_MAX && owner < assembly_count) {
            // 导入模块类 / 隐藏内部程序集的方法体同样跳过。
            if (imported_classes.count(program.assemblies[owner].tag) != 0) {
                continue;
            }
            if (program.assemblies[owner].internal_stub) continue;
        }
        scan.begin_method(static_cast<std::uint32_t>(i), method.tag, owner);
        scan.visit_stmt(method.body);
    }
}

namespace {

bool is_module_root_fatal_code(std::string_view code) noexcept {
    // B101 S1：10044 也是 ECL 模块公开方法体（`make -p`）的致命码
    // （tmp/b101-static-probe §2：公开方法内 `i ＝ "x"` rc=-5，私有未调用
    // 方法 rc=0）。本扩展集只包含“常规可达集之外”的公开导出方法，因此
    // 不会把私有/未导出方法体内的类型不匹配升级为错误。
    return code == "ECL_10050" || code == "ECL_10051" ||
           code == "ECL_10052" || code == "ECL_10044";
}

}  // namespace

// B101 D5/S1：模块工程（程序类型 1000）的公开方法体是 ECL 模块编译根。
// 只对“常规可达集之外”的公开方法再跑一次 CallChecker，并只保留数组命令
// 实参错误与 10044；这样 k1（未被调用的公开方法内 `加入成员(通用型参数)`）
// 能报 10050，`i ＝ "x"` 能报 10044，而依赖签名/解析恢复不完整产生的其它
// 诊断不会污染 check 输出。实参被推断为“空白型”的 10044 是恢复缺口
// （zyjson.e 历史同类误报），继续过滤。
void run_module_array_root_check(
    const ast::Program& program, const Symbols& symbols,
    const BindOptions& options,
    const std::vector<std::uint8_t>& base_reachable, BindResult& result) {
    if (!options.module_project) return;
    if (options.module_declarations_filled || module_fill_mode_enabled()) {
        return;
    }
    const std::vector<std::uint32_t> tags = codegen::module_export_method_tags(
        program, options.imported_method_tags.empty()
                     ? nullptr
                     : &options.imported_method_tags);
    if (tags.empty()) return;
    std::unordered_set<std::uint32_t> export_tags(tags.begin(), tags.end());
    std::vector<std::uint8_t> extra(program.methods.size(), 0);
    bool any_extra = false;
    for (std::uint32_t i = 0; i < program.methods.size(); ++i) {
        if (export_tags.count(program.methods[i].tag) == 0) continue;
        // 常规可达方法已由主 CallChecker 完整检查（含全部诊断），这里
        // 只补齐“本来不可达”的公开方法，避免重复输出。
        if (i < base_reachable.size() && base_reachable[i] != 0) continue;
        extra[i] = 1;
        any_extra = true;
    }
    if (!any_extra) return;
    BindResult extra_result;
    CallChecker checker(program, symbols, options, extra_result, &extra);
    checker.run();
    for (BindDiagnostic& diagnostic : extra_result.diagnostics) {
        if (!is_module_root_fatal_code(diagnostic.code)) continue;
        // 依赖签名/声明桩恢复不完整时，实参表达式会被推断为“空白型”；
        // zyjson.e 的公开方法有 18 条此类 10044 误报（历史 471 条同类）。
        // ECL 不把模块公开方法体的该形态当 10044，保守跳过。
        if (diagnostic.code == "ECL_10044" &&
            diagnostic.message.find("“空白型”") != std::string::npos) {
            continue;
        }
        if (diagnostic.severity == Severity::Error) {
            ++result.stats.errors;
        } else {
            ++result.stats.warnings;
        }
        result.diagnostics.push_back(std::move(diagnostic));
    }
}

// B101 S1：模块公开方法体的 10044 致命（ECL `make -p` 实测）。只对
// “常规可达集之外”的公开导出方法再跑一遍返回值检查，并且只保留
// ECL_10044；其它码（依赖签名/模块声明恢复不完整时的 10040/10041 等）
// 仍不升级，避免把 zyjson.e 一类真实模块的错误恢复缺口误报为致命。
void run_module_type_root_check(
    const ast::Program& program, const Symbols& symbols,
    const BindOptions& options,
    const std::vector<std::uint8_t>& base_reachable, BindResult& result) {
    if (!options.module_project) return;
    if (options.module_declarations_filled || module_fill_mode_enabled()) {
        return;
    }
    const std::vector<std::uint32_t> tags = codegen::module_export_method_tags(
        program, options.imported_method_tags.empty()
                     ? nullptr
                     : &options.imported_method_tags);
    if (tags.empty()) return;
    std::unordered_set<std::uint32_t> export_tags(tags.begin(), tags.end());
    std::vector<std::uint8_t> extra(program.methods.size(), 0);
    bool any_extra = false;
    for (std::uint32_t i = 0; i < program.methods.size(); ++i) {
        if (export_tags.count(program.methods[i].tag) == 0) continue;
        if (i < base_reachable.size() && base_reachable[i] != 0) continue;
        extra[i] = 1;
        any_extra = true;
    }
    if (!any_extra) return;
    ReturnCheckOptions return_options;
    return_options.source_name = options.source_name;
    return_options.lib_command_ret_type =
        [&symbols](std::uint16_t lib, std::uint32_t tag) {
            return lib_command_static_ret(symbols.command(lib, tag));
        };
    return_options.property_probe = make_property_probe(symbols);
    return_options.component_type_name = make_component_type_probe(symbols);
    return_options.library_type_probe = make_library_type_probe(symbols);
    return_options.control_types = &options.control_types;
    return_options.method_var_by_tag_table = &symbols.method_var_by_tag;
    return_options.window_event_methods = options.window_event_methods;
    return_options.event_method_tags = options.event_method_tags;
    return_options.type_aliases = &result.assembly_tag_aliases;
    // ECL 模块编译检查公开根**及其调用树**（被调用的私有方法也会编译）。
    // 从额外公开根按调用图求传递闭包（复用符号表的 tag→方法下标），再扣掉
    // 主检查已覆盖的可达集，避免重复诊断。
    std::vector<std::uint8_t> closure(program.methods.size(), 0);
    std::vector<std::uint32_t> queue;
    queue.reserve(program.methods.size());
    for (std::uint32_t i = 0; i < extra.size(); ++i) {
        if (extra[i] == 0) continue;
        closure[i] = 1;
        queue.push_back(i);
    }
    {
        MethodRefUsageScan scan(program);
        std::vector<std::uint32_t> called;
        while (!queue.empty()) {
            const std::uint32_t index = queue.back();
            queue.pop_back();
            scan.collect(program.methods[index].body, called);
            for (const std::uint32_t tag : called) {
                const auto found = symbols.method_by_tag.find(tag);
                if (found == symbols.method_by_tag.end()) continue;
                const std::uint32_t next = found->second;
                if (next >= closure.size() || closure[next] != 0) continue;
                closure[next] = 1;
                queue.push_back(next);
            }
        }
    }
    bool any_closure = false;
    for (std::uint32_t i = 0; i < closure.size(); ++i) {
        if (i < base_reachable.size() && base_reachable[i] != 0) closure[i] = 0;
        if (closure[i] != 0) any_closure = true;
    }
    if (!any_closure) return;
    return_options.reachable = &closure;
    BindResult extra_result;
    check_returns(program, return_options, extra_result);
    for (BindDiagnostic& diagnostic : extra_result.diagnostics) {
        if (diagnostic.code != "ECL_10044") continue;
        // 依赖签名/声明桩恢复不完整时，被调方返回类型会被推断为 0
        // （“空白型”）。实测 zyjson.e 的公开方法有 18 条此类
        // `空白型→整数型` 误报；ECL 不会把模块公开方法体的该形态当
        // 10044（真正的无返回值作值另有 10066）。保守跳过，只保留有
        // 具体源类型的 10044（如 S1 的 文本型→整数型）。
        if (diagnostic.message.find("“空白型”数据转换到") !=
            std::string::npos) {
            continue;
        }
        if (diagnostic.severity == Severity::Error) {
            ++result.stats.errors;
        } else {
            ++result.stats.warnings;
        }
        result.diagnostics.push_back(std::move(diagnostic));
    }
}

// 编排入口包装（Checker 类保持只在本 TU 可见）。
void run_checker(const ast::Program& program, const BindOptions& options,
                 BindResult& result) {
    // B124：`.e check` 不重新分配 TAG，result.assembly_tag_aliases 为空；
    // 必须并入 parse_e / 模块导入生成的类型别名，否则同名的旧 TAG 与消费者
    // 声明 TAG 在 10044 比较中被当成不同数据类型。
    merge_type_code_aliases(program, result.assembly_tag_aliases);
    Checker checker(program, options, result);
    checker.run();
}

}  // namespace bind_detail

using namespace bind_detail;

void check_returns_with_libraries(const ast::Program& program,
                                  const BindOptions& options,
                                  BindResult& result) {
    // 批 49：return-check 相位拆分（ECXX_STAGE_TRACE 门控）。cli 的
    // `return-check` 相位还包含 BindOptions 构造/模块 TAG 收集，那一部分
    // 由 cli 单独打印 phase-prep；这里输出四个子项。
    const bool trace = stage_trace_enabled();
    const auto timing_start = StageClock::now();
    // B124：exe 通路的 `checked` 是独立 BindResult，assign_tags 的别名在
    // 主绑定结果里，这里同样并入 Program::type_code_aliases，保证返回值 /
    // 实参类型比较能识别同名旧 TAG。
    merge_type_code_aliases(program, result.assembly_tag_aliases);
    // W30：.e 直接 exe 通路也要拒绝 ECL 会异常退出的显式常量 TAG。
    report_invalid_constant_tags(program, options, result, false);
    Symbols symbols;
    BindStats ignored_stats;
    std::vector<BindDiagnostic> declaration_diagnostics;
    (void)symbols.build(program, options, ignored_stats,
                        declaration_diagnostics);
    const auto symbols_built = StageClock::now();
    // C33-2/C40-1/B104：exe 与 check 同码。Symbols::build 的重复声明
    // （DECL_DUPLICATE / ECL_10128/10129/10131/10134 / DECL_CYCLE / 同表
    // BIND_TAG_DUPLICATE）与跨表同 TAG 都是消费者错误，过去在 exe 通路被
    // 整体丢弃导致重复方法/全局变量静默编译通过（ECL 10128/10134）。只
    // 提升这些消费者码，库加载等非消费者诊断仍不进入结果。
    promote_declaration_diagnostics(declaration_diagnostics, result);
    report_cross_table_duplicates(program, options, result);
    // C40-3：与 `.e check` 共用同一遍字节集成员数组多级下标拒绝。
    {
        static const std::unordered_set<std::uint32_t> kNoImportedRefs;
        report_byte_set_member_multi_index(program, symbols, options,
                                           kNoImportedRefs, result);
    }
    // C25-3：`.e` 直接 exe 通路也拒绝 DLL 组件类型参数（10057/10053），
    // 与 `.e check` / txt 通路共用同一份库元数据探测。`check_dll_component_params`
    // 只追加诊断，这里显式把新增项计入 errors/warnings。
    {
        const std::size_t before = result.diagnostics.size();
        check_dll_component_params(program, symbols, options,
                                   result.assembly_tag_aliases, result);
        check_dll_return_types(program, options, result);
        check_startup_signature(program, options, result);
        check_class_overrides(program, symbols, options, result);
        check_type_recursion(program, options, result);
        for (std::size_t i = before; i < result.diagnostics.size(); ++i) {
            if (result.diagnostics[i].severity == Severity::Error) {
                ++result.stats.errors;
            } else {
                ++result.stats.warnings;
            }
        }
    }
    // C25-4：`.e` exe 通路也拒绝祖先程序集成员访问（ECL 10008/10006），
    // 与 `.e check` 共用同一份扫描（导入方法按 imported_method_tags 跳过）。
    {
        static const std::unordered_set<std::uint32_t> kNoImportedRefs;
        std::unordered_set<std::uint32_t> inherited_diagnosed_refs;
        scan_inherited_members(program, symbols, options, kNoImportedRefs,
                               result, &inherited_diagnosed_refs);
        report_external_class_member_access(program, symbols, options,
                                            inherited_diagnosed_refs, result);
    }
    ReturnCheckOptions return_options;
    return_options.source_name = options.source_name;
    return_options.lib_command_ret_type =
        [&symbols](std::uint16_t lib, std::uint32_t tag) {
            return lib_command_static_ret(symbols.command(lib, tag));
        };
    return_options.property_probe = make_property_probe(symbols);
    return_options.component_type_name = make_component_type_probe(symbols);
    return_options.library_type_probe = make_library_type_probe(symbols);
    return_options.type_aliases = &result.assembly_tag_aliases;
    // B101 S5：控件/菜单接收者的属性类型。
    return_options.control_types = &options.control_types;
    // P5：check_returns 复用本处已建好的方法级变量索引。
    return_options.method_var_by_tag_table = &symbols.method_var_by_tag;
    // B101f：DLL 公开导出方法作为可达根（未被调用也检查方法体）。
    append_dll_export_roots(program, options, return_options);
    // B100 R6 Q1：被可达 `载入 (窗口X)` 引用的窗口的事件方法是可达根。
    return_options.window_event_methods = options.window_event_methods;
    // B123：事件方法的空白 `返回 ()` 放行。
    return_options.event_method_tags = options.event_method_tags;
    // P0（2026-11-10）：`.e` 直接 exe 通路此前只跑返回值检查，漏掉
    // CallChecker 的实参/元素/数组类型检查。这里一次 BFS 求出可达方法集合，
    // 同时传给 CallChecker 与 check_returns（避免重复 BFS）。可达性门控必须
    // 保留：不可达方法里的 `加入成员` 元素检查仍跳过（ECL 实测）。
    // B98：可达集合无条件先算——10092 与 `&方法` 形参检查都按 ECL 只报
    // 可达方法；模块填充模式也按同一集合门控（此前该模式不接 CallChecker，
    // 但仍需可达性来定级 10092）。
    const std::unordered_set<std::uint32_t> imported_method_tags(
        options.imported_method_tags.begin(),
        options.imported_method_tags.end());
    // B100 Q3：`&方法` 目标并入共享可达集合（ECL 把它当编译根；
    // check_returns_with_libraries 的 CallChecker/check_returns 同口径）。
    std::vector<std::uint8_t> reachable =
        compute_reachable_methods(program, return_options);
    clear_imported_reachable(program, options, reachable);
    reachable = method_reachability_with_subptr(program, reachable,
                                                &imported_method_tags);
    return_options.reachable = &reachable;
    // C97-1 / B98：`.e` exe 通路与 check 同口径拒绝 `&方法` 目标形参
    // （10060 数组 / 10061 可空 / 10063 字节集）。
    report_subptr_param_kinds(program, symbols, options, result, &reachable);
    check_self_assignment(program, options, result, &imported_method_tags,
                          &reachable);
    // 只有“本工程确实填充了模块声明桩”（或显式实验开关 ECXX_MODULE_FILL=1）
    // 才不接入 CallChecker：模块导入的签名/类继承不完整，会把 ECL 能编译
    // 的工程误报为 10041/10044（见 docs/backlog.md）。没有填充的普通 `.e`
    // 工程必须照常执行调用检查。
    if (!options.module_declarations_filled && !module_fill_mode_enabled()) {
        CallChecker call_checker(program, symbols, options, result, &reachable);
        call_checker.run();
        // B101 D5：模块工程公开方法体的数组命令错误（窄口径）。
        run_module_array_root_check(program, symbols, options, reachable,
                                    result);
    }
    const auto bind_scans_done = StageClock::now();
    ReturnCheckTimings core_timings;
    check_returns(program, return_options, result, &core_timings);
    // B101 S1：模块公开方法（常规可达集之外）的 10044。
    run_module_type_root_check(program, symbols, options, reachable, result);
    if (trace) {
        std::fprintf(stderr,
                     "stage-trace: return-check split symbols-build=%.1fms "
                     "bind-scans=%.1fms build_tables=%.1fms "
                     "check_methods=%.1fms total=%.1fms\n",
                     stage_ms(timing_start, symbols_built),
                     stage_ms(symbols_built, bind_scans_done),
                     core_timings.build_tables_ms,
                     core_timings.check_methods_ms,
                     stage_ms(timing_start, StageClock::now()));
    }
}
}  // namespace ecxx::bind
