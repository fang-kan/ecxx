// ecxx — 绑定（整理）：名字绑定、模块引用回绑
#include "bind/bind_internal.h"

namespace ecxx::bind {
namespace bind_detail {

// 定义在 bind_check.cpp（2026-11-28 用户规则）：类成员变量外部访问。
// Binder 通路（txt/t2e/check）在全部绑定完成后调用一次。
void report_external_class_member_access(
    const ast::Program& program, const Symbols& symbols,
    const BindOptions& options,
    const std::unordered_set<std::uint32_t>& skip_refs,
    BindResult& result);

// e2t 在库命令名不可用时输出 `短名:<十进制序号>`（C41-1b）。只在调用名
// 精确匹配该形态时启用；短名必须能在 program.libraries 中找到。
struct NumericLibraryName {
    std::string short_name;
    std::uint32_t index = 0;
};

// B101 S6：krnln 窗口单元类型（0x00010001）承载所有控件共有的成员命令
// （`取窗口句柄`/`取标记组件`…）；具体控件类型（按钮等）的 cmd_indices 只
// 列类型特有命令，甚至为空。菜单类型（0x00010003）没有命令表。成员命令
// 未命中具体类型时，非菜单窗口单元再查窗口类型命令表，仍无 → 错误(36)。
constexpr std::uint32_t kWindowUnitTypeCode = 0x00010001u;
constexpr std::uint32_t kMenuUnitTypeCode = 0x00010003u;

bool parse_numeric_library_name(std::string_view name,
                                NumericLibraryName& out) {
    const std::size_t colon = name.rfind(':');
    if (colon == std::string_view::npos || colon == 0 ||
        colon + 1 >= name.size()) {
        return false;
    }
    const std::string_view digits = name.substr(colon + 1);
    if (digits.size() > 10) return false;
    std::uint64_t value = 0;
    for (const char ch : digits) {
        if (ch < '0' || ch > '9') return false;
        value = value * 10 + static_cast<std::uint64_t>(ch - '0');
        if (value > 0xFFFFFFFFull) return false;
    }
    out.short_name.assign(name.substr(0, colon));
    out.index = static_cast<std::uint32_t>(value);
    return true;
}

// e2t 对无名支持库常量的回退文本 `#常量<十进制packed>`：packed 的低 16 位
// = 库序号+1，高 16 位 = 常量序号+1（与 seg5 `1C <u32>` 相同）。
bool parse_packed_library_constant_name(std::string_view name,
                                        std::uint32_t& packed) {
    constexpr std::string_view kPrefix = "常量";
    if (name.size() <= kPrefix.size() ||
        name.substr(0, kPrefix.size()) != kPrefix) {
        return false;
    }
    const std::string_view digits = name.substr(kPrefix.size());
    if (digits.size() > 10) return false;
    std::uint64_t value = 0;
    for (const char ch : digits) {
        if (ch < '0' || ch > '9') return false;
        value = value * 10 + static_cast<std::uint64_t>(ch - '0');
        if (value > 0xFFFFFFFFull) return false;
    }
    packed = static_cast<std::uint32_t>(value);
    return true;
}
// ---------- 绑定器 ----------

struct TypeInfo {
    bool known = false;
    std::uint32_t code = 0;
    std::string description;
};

// 窗口 → 窗口程序集下标（定义见本文件后部；Binder 的
// `窗口.程序集成员` 解析需要提前声明）。
class Binder : public ast::RecursiveVisitor {
public:
    Binder(ast::Program& program, Symbols& symbols, const BindOptions& options,
           BindResult& result)
        : ast::RecursiveVisitor(program),
          program_(program),
          symbols_(symbols),
          options_(options),
          result_(result) {
        processed_refs_.assign(program_.arena.refs.size() + 1, 0);
        imported_method_tags_.insert(options_.imported_method_tags.begin(),
                                     options_.imported_method_tags.end());
        // 窗口程序集 TAG（裸成员命令的隐式接收者只在窗口程序集成立，
        // N4-2a 规则 B；与 CallChecker 的构造方式一致）。
        for (std::uint32_t i = 0; i < program_.windows.size(); ++i) {
            const std::uint32_t asm_tag = program_.windows[i].asm_tag;
            if (asm_tag != 0) window_assembly_tags_.insert(asm_tag);
            const std::uint32_t index =
                assembly_index_for_window(program_, symbols_, i);
            if (index != UINT32_MAX && index < program_.assemblies.size()) {
                window_assembly_tags_.insert(program_.assemblies[index].tag);
            }
        }
        // R14-6：严格 t2e 源引用 TAG 侧表（按最终方法 TAG，条目顺序 =
        // e2t 记录顺序）。
        if (options_.trust_tag_refs) {
            strict_tags_.reserve(options_.strict_ref_tags.size() * 2 + 1);
            for (const auto& [tag, entries] : options_.strict_ref_tags) {
                auto& target = strict_tags_[tag];
                target.reserve(entries.size());
                for (const bind::BindOptions::StrictRefTag& entry : entries) {
                    target.push_back(StrictTagEntry{entry, false});
                }
            }
        }
        // `&x.成员` / `&x.方法()`：ECL 在预处理阶段只报 19（点号处于错误
        // 位置），不再做名称连接。收集作为成员/调用链基的 SubPtr 引用，
        // 让它们跳过绑定诊断，只留给 report_subptr_dot_forms 报 19。
        collect_subptr_dot_bases();
    }

    void run() {
        for (std::uint32_t i = 0; i < program_.methods.size(); ++i) {
            current_method_index_ = i;
            visit_stmt(program_.methods[i].body);
        }
        apply_chain_promotions();
        trim_excess_empty_args();
        // Core 运算符/跳出/到循环尾引用是固定核心 TAG，视为已绑定。
        // 已显式诊断（ECL_36/10091）的预绑定命令引用保持未绑定，避免
        // CallChecker 再按错误目标（跨类型同名 Core 命令）追加参数诊断。
        for (ast::Ref& ref : program_.arena.refs) {
            if (suppressed_refs_.count(&ref) != 0) continue;
            if (ref.bound == 0 && ref.kind == ast::RefKind::Core) {
                ref.bound = 1;
            }
        }
        // 2026-11-28 用户规则：类成员变量外部访问（类内/派生类放行）。
        // 绑定已完成，按最终 TAG/owner 判定；祖先规则已诊断的引用在
        // resolve_member_access 中报过，这里用空跳过集（binder 的祖先
        // 规则只在 receiver 为源码类且未直接声明成员时触发，本规则对
        // 同一引用不再重复：见下方 receiver 判定）。
        static const std::unordered_set<std::uint32_t> kNoSkipRefs;
        report_external_class_member_access(program_, symbols_, options_,
                                            kNoSkipRefs, result_);
    }

    // B101：只绑定指定语句子树中新产生的引用（TextCode 展开）。
    // 已绑定的 `.e` 引用与模块导入克隆体（ref_id < min_ref_id）
    // 一律不碰；trim/链提升也只作用于这些新引用。
    void set_ref_restriction(std::uint32_t min_ref_id,
                             std::uint32_t max_ref_id) {
        restrict_refs_ = true;
        min_ref_id_ = min_ref_id;
        max_ref_id_ = max_ref_id;
    }

    void run_restricted(
        const std::vector<std::pair<ast::StmtId, std::uint32_t>>& statements) {
        for (const auto& [stmt, method_index] : statements) {
            current_method_index_ = method_index;
            visit_stmt(stmt);
        }
        apply_chain_promotions();
        trim_excess_empty_args();
        for (std::size_t i = 0; i < program_.arena.refs.size(); ++i) {
            ast::Ref& ref = program_.arena.refs[i];
            if (suppressed_refs_.count(&ref) != 0) continue;
            if (ref.bound != 0 || ref.kind != ast::RefKind::Core) continue;
            if (restrict_refs_ &&
                (i + 1 < static_cast<std::size_t>(min_ref_id_) ||
                 i + 1 > static_cast<std::size_t>(max_ref_id_))) {
                continue;
            }
            ref.bound = 1;
        }
    }

private:
    ast::Program& program_;
    Symbols& symbols_;
    const BindOptions& options_;
    BindResult& result_;
    std::uint32_t current_method_index_ = 0;
    std::vector<std::uint8_t> processed_refs_;
    // 已由成员查找显式报错（ECL_36/10091）且不绑定的引用：跳过 Core
    // 自动绑定的兜底，避免下游按错误目标追加诊断。
    std::unordered_set<const ast::Ref*> suppressed_refs_;
    // B101：TextCode 展开的窄口径绑定。只处理 ref_id >= min_ref_id_。
    bool restrict_refs_ = false;
    std::uint32_t min_ref_id_ = 0;
    std::uint32_t max_ref_id_ = UINT32_MAX;
    // R14-6：严格 t2e 源引用条目（方法 TAG → 条目 + 是否已被歧义裁决
    // 消费）。只在 options_.trust_tag_refs 打开时填充。
    struct StrictTagEntry {
        bind::BindOptions::StrictRefTag entry;
        bool used = false;
    };
    std::unordered_map<std::uint32_t, std::vector<StrictTagEntry>>
        strict_tags_;
    // 当前引用消费到的源 TAG 条目（advance_strict_tag 设置）。
    StrictTagEntry* current_strict_entry_ = nullptr;
    // 本项目窗口程序集 TAG（裸成员命令隐式接收者过滤，N4-2a 规则 B）。
    std::unordered_set<std::uint32_t> window_assembly_tags_;
    // `&x.成员` 直接链基的 SubPtr 引用 ID（点号形态只报 ECL 19）。
    std::unordered_set<std::uint32_t> subptr_dot_bases_;
    // 本次完整导入的模块方法 TAG（BindOptions::imported_method_tags）。
    std::unordered_set<std::uint32_t> imported_method_tags_;
    // 属性/元素成员的静态结果类型：`(接收者类型码, 成员TAG) → value_type`。
    // 文本通路的内层控件属性（`按钮1.字体`）已由 CLI prebind 绑定，
    // resolve_member_access 不再执行，因此 leave_expr 也对已绑定成员按
    // libmeta 属性表登记一次。只在元数据给出值类型（UD_FONT）时写入；
    // Expr.u32a 仍承载接收者类型码，不在这里覆盖。
    std::unordered_map<std::uint64_t, std::uint32_t> member_value_types_;
    // B128/E：库类型元素常量 `#<类型名>.<元素名>`（eGrid `表格常量.文本型`
    // 等）。解析口径与 text parse_txt 的 library_element_lookup_ 完全一致：
    // 元素序号 1 基（Ref.tag = (库序号+1)<<16 | (类型序号+1)，
    // Expr.u32c = 元素下标 + 1）。表在所有已声明库上懒构建，只有出现含
    // `.` 的常量名时才生成，普通工程零开销。
    struct LibElementConstant {
        std::uint16_t lib = 0;
        std::uint32_t type_index = 0;
        std::uint32_t raw_element = 0;
    };
    mutable std::unordered_map<std::string, LibElementConstant>
        library_element_constants_;
    mutable bool library_element_constants_built_ = false;
    // 待提升的内层调用 + 隐式占位链基的 source 字节。接收者提升写
    // 0x38（`38 0500FFFE 3A 21 … 37`）；用户子程序结果直接取数据成员
    // （`f().字段`）写 0x1D（值上下文，发射端登记段 3）。
    struct PendingChainPromotion {
        ast::ExprId id = 0;
        std::uint8_t source = 0x38;
        // 成员基（`a.b.方法().字段`）与接收者位置（`a.b().m()`）都允许内层
        // 调用已有显式接收者：edge.e `MenuItems.GetValueAtIndex (i).get_Name ()`
        // 官方字节实测（docs/reference/t2e-free-sub-chain.md 追加 2–5）。
        bool allow_explicit_receiver = false;
    };
    std::vector<PendingChainPromotion> pending_chain_promotions_;
    ast::SourceLoc current_loc_;  // 当前节点位置（W9d）

    // `&x.成员` / `&x.方法()`：接收者链基是否最终落到一个 SubPtr RefExpr。
    // ECL 在预处理阶段对点号只报 19，调用/成员的名字连接不再执行；绑定
    // 阶段据此跳过整条链的诊断（含 `&x.m.n` 的外层成员）。
    bool subptr_dot_chain(ast::ExprId id, int depth = 0) const {
        if (id == 0 || depth > 64) return false;
        const ast::Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr) return false;
        switch (expr->kind) {
            case ast::ExprKind::RefExpr: {
                const ast::Ref* ref = ast::ref_at(program_, expr->ref);
                return ref != nullptr &&
                       ref->kind == ast::RefKind::SubPtr;
            }
            case ast::ExprKind::Literal:
                // `.e` 的 `1E <tag>` 直接解析为 Literal(SubPtr)。
                return static_cast<ast::LitKind>(expr->lit_kind) ==
                       ast::LitKind::SubPtr;
            case ast::ExprKind::Member:
                return subptr_dot_chain(expr->expr_a, depth + 1);
            case ast::ExprKind::CallExpr: {
                const ast::NodeExtra* extra =
                    ast::extra_at(program_, expr->extra);
                return subptr_dot_chain(call_receiver(*expr, extra),
                                        depth + 1);
            }
            case ast::ExprKind::Index:
                return subptr_dot_chain(expr->expr_a, depth + 1) ||
                       subptr_dot_chain(expr->expr_b, depth + 1);
            default:
                return false;
        }
    }

    // 收集直接成员/调用链基为 SubPtr RefExpr 的引用：`enter_expr` 看不到
    // 父节点，需要预先标记才能在访问 RefExpr 时跳过 not-found。
    void collect_subptr_dot_bases() {
        subptr_dot_bases_.clear();
        for (const ast::Expr& expr : program_.arena.exprs) {
            ast::ExprId receiver = 0;
            if (expr.kind == ast::ExprKind::Member) {
                receiver = expr.expr_a;
            } else if (expr.kind == ast::ExprKind::CallExpr) {
                const ast::NodeExtra* extra =
                    ast::extra_at(program_, expr.extra);
                receiver = call_receiver(expr, extra);
            } else {
                continue;
            }
            if (receiver == 0) continue;
            const ast::Expr* base = ast::expr_at(program_, receiver);
            if (base == nullptr) continue;
            const bool ref_base = base->kind == ast::ExprKind::RefExpr;
            const bool literal_base =
                base->kind == ast::ExprKind::Literal &&
                static_cast<ast::LitKind>(base->lit_kind) ==
                    ast::LitKind::SubPtr;
            if (!ref_base && !literal_base) continue;
            const ast::Ref* ref = ast::ref_at(program_, base->ref);
            if (ref != nullptr && ref->kind == ast::RefKind::SubPtr) {
                subptr_dot_bases_.insert(base->ref);
            }
        }
    }

    static std::uint64_t member_value_key(std::uint32_t receiver_code,
                                          std::uint32_t tag) {
        return (static_cast<std::uint64_t>(receiver_code & ~0x20000000u)
                << 32) |
               tag;
    }

    // 元素值类型：元素表 m_dtType 只有在 is_array=false 且有 ABI 证据时
    // 才可用于外层链式访问。内建码只接受 type_name 已支持的集合，未知
    // 0x8000xxxx 不外推；库类型码必须能按工程支持库表解析到真实类型
    // （0x0000xxxx 伪码因高 16 位为 0 被拒绝）。
    std::uint32_t element_value_type_from_meta(
        const libmeta::DataTypeElementInfo& element) const {
        if (element.is_array || element.type == 0) return 0;
        const std::uint32_t type = element.type;
        if ((type & 0x80000000u) != 0) {
            switch (type & 0x7FFFFFFFu) {
                case 0: case 2: case 3: case 4: case 5: case 6: case 8:
                case 257: case 513: case 769: case 1025: case 1281:
                case 1537:
                    return type;
                default:
                    return 0;
            }
        }
        const std::uint32_t high = (type >> 16) & 0xFFFFu;
        const std::uint32_t low = type & 0xFFFFu;
        if (high == 0 || low == 0 || high > 0x100u) return 0;
        const std::uint32_t lib = high - 1u;
        if (lib >= symbols_.lib_infos.size() ||
            symbols_.lib_infos[lib] == nullptr) {
            return 0;
        }
        if (static_cast<std::size_t>(low - 1u) >=
            symbols_.lib_infos[lib]->types.size()) {
            return 0;
        }
        return type;
    }

    // 属性/元素成员值类型：按 (接收者类型, 成员号) 查 libmeta 表。属性表
    // 只在窗口单元类型（state bit6）下存在（与 collect_library_properties
    // 同口径）；否则查元素表（与 collect_library_element_members 同口径）。
    // 两表按 bit6 互斥，不做同下标跨表回退。
    std::uint32_t member_value_type_from_meta(std::uint32_t receiver_code,
                                              std::uint32_t tag) const {
        const std::uint32_t code = receiver_code & ~0x20000000u;
        const std::uint32_t high = (code >> 16) & 0xFFFFu;
        const std::uint32_t low = code & 0xFFFFu;
        if (high == 0 || low == 0 || high > 0x100u || tag == 0) return 0;
        const std::uint32_t lib = high - 1u;
        if (lib >= symbols_.lib_infos.size() ||
            symbols_.lib_infos[lib] == nullptr) {
            return 0;
        }
        const libmeta::LibraryInfo& info = *symbols_.lib_infos[lib];
        if (static_cast<std::size_t>(low - 1u) >= info.types.size()) return 0;
        const libmeta::DataTypeInfo& type = info.types[low - 1u];
        if ((type.state & 0x40u) != 0) {
            if (static_cast<std::size_t>(tag - 1u) >= type.properties.size()) {
                return 0;
            }
            return libmeta::unit_property_value_type_code(
                type.properties[tag - 1u].ud_type);
        }
        if (static_cast<std::size_t>(tag - 1u) >= type.elements.size()) {
            return 0;
        }
        return element_value_type_from_meta(type.elements[tag - 1u]);
    }

    // `.e` 成员链 0x39 指令携带的接收者类型码：库类型码（高/低 16 位均
    // 非 0，高 16 位为库序号+1）或窗口对象空间（0x52 窗口对象 / 0x06
    // 窗口自身）。只做位测试，避免为每个已绑定成员表达式重算类型。
    static bool is_member_receiver_type_code(std::uint32_t code) {
        const std::uint32_t normalized = code & ~0x20000000u;
        const std::uint32_t high = (normalized >> 16) & 0xFFFFu;
        const std::uint32_t low = normalized & 0xFFFFu;
        if (high >= 1u && high <= 0x100u && low != 0) return true;
        const std::uint32_t space = (normalized >> 24) & 0xFFu;
        return space == 0x52u || space == 0x06u;
    }

    std::uint32_t member_value_type(std::uint32_t receiver_code,
                                    std::uint32_t tag) const {
        const auto found =
            member_value_types_.find(member_value_key(receiver_code, tag));
        return found == member_value_types_.end() ? 0 : found->second;
    }

    void remember_member_value_type(std::uint32_t receiver_code,
                                    std::uint32_t tag,
                                    std::uint32_t value_type) {
        if (receiver_code == 0 || tag == 0 || value_type == 0) return;
        member_value_types_.emplace(member_value_key(receiver_code, tag),
                                    value_type);
    }

    std::string method_name(std::uint32_t method_index) const {
        return symbols_.method_name(method_index);
    }

    std::uint32_t method_tag(std::uint32_t method_index) const {
        if (method_index >= program_.methods.size()) return 0;
        return program_.methods[method_index].tag;
    }

    std::string ref_name(const ast::Ref& ref) const {
        return text_of(program_, ref.name);
    }

    bool is_hidden_module_symbol(const std::string& name) const {
        return std::find(options_.hidden_module_symbols.begin(),
                         options_.hidden_module_symbols.end(),
                         name) != options_.hidden_module_symbols.end();
    }

    // 2026-12-04：模块导入方法判定，与 `dll_is_module_imported` 同口径。
    // 用作裸名方法解析的“本地优先”依据：owner 是导入合成的隐藏内部
    // 程序集（`__ecmod*` / `__HIDDEN_TEMP_MOD__`），或 TAG 属于模块导入
    // 保留集/0x0C 记录区间。模块工程自身编译时其源码方法全部视为本地。
    bool method_is_module_imported(std::uint32_t method_index) const {
        if (options_.module_project) return false;
        if (method_index >= program_.methods.size()) return false;
        const ast::Method& method = program_.methods[method_index];
        if (method.tag != 0 &&
            (symbols_.imported_tags.count(method.tag) != 0 ||
             imported_method_tags_.count(method.tag) != 0 ||
             tag_in_module_record_space(method.tag))) {
            return true;
        }
        if (method.owner != 0) {
            const auto found = symbols_.assembly_by_tag.find(method.owner);
            if (found != symbols_.assembly_by_tag.end() &&
                found->second < program_.assemblies.size()) {
                const std::string owner_name = text_of(
                    program_, program_.assemblies[found->second].name);
                if (is_hidden_internal_name(owner_name) ||
                    owner_name == kHiddenTempModuleName) {
                    return true;
                }
            }
        }
        return false;
    }

    BindDiagnostic make_diagnostic(const char* code, const ast::Ref& ref,
                                   std::uint32_t method_index,
                                   std::uint32_t offset) const {
        BindDiagnostic diagnostic;
        diagnostic.code = code;
        diagnostic.name = ref_name(ref);
        diagnostic.ref_kind = ref.kind;
        const ast::SourceLoc& loc = current_loc_;
        diagnostic.file = loc.file_id != 0 ? text_of(program_, loc.file_id)
                                           : options_.source_name;
        diagnostic.line = loc.line;
        diagnostic.column = loc.column;
        diagnostic.method_index = method_index;
        diagnostic.method_tag = method_tag(method_index);
        // txt：offset 为 0，改用文件字节偏移；.e：offset 即方法内偏移。
        diagnostic.code_offset =
            offset != 0 ? offset : loc.byte_offset;
        return diagnostic;
    }

    void add_error(BindDiagnostic diagnostic) {
        if (diagnostic.severity == Severity::Error) ++result_.stats.errors;
        else ++result_.stats.warnings;
        result_.diagnostics.push_back(std::move(diagnostic));
    }

    static std::string owner_of_assembly(const Symbols& symbols,
                                         std::uint32_t assembly_index) {
        const std::string name = symbols.assembly_name(assembly_index);
        return name.empty() ? std::string("程序集") : name;
    }

    Candidate var_candidate(std::uint32_t var_index, const char* kind,
                            const std::string& owner) const {
        const ast::VarDecl& decl = program_.vars[var_index];
        Candidate candidate;
        candidate.kind = kind;
        candidate.name = text_of(program_, decl.name);
        candidate.tag = decl.tag;
        candidate.owner = owner;
        candidate.detail = "类型码=" + hex_tag(decl.type);
        return candidate;
    }

    Candidate method_candidate(std::uint32_t method_index) const {
        const ast::Method& method = program_.methods[method_index];
        Candidate candidate;
        candidate.kind = "子程序";
        candidate.name = text_of(program_, method.name);
        candidate.tag = method.tag;
        candidate.lib = kLibUser;
        const auto found = symbols_.assembly_by_tag.find(method.owner);
        candidate.owner = found == symbols_.assembly_by_tag.end()
                              ? std::string("全局")
                              : owner_of_assembly(symbols_, found->second);
        candidate.detail = "参数数=" + std::to_string(method.params.count);
        return candidate;
    }

    // 调用语法（`接收者.名字 (实参)`）只能命中可调用目标。数据成员
    // （程序集成员/类型成员/元素成员）、常量等没有参数表，不参与调用
    // 候选；声明判重与属性访问不受影响。用户规则（2026-12-04）：
    // “成员 vs 方法”同名时调用命中方法，非调用成员访问命中成员，同一
    // 类内两者可共存（ECL 实测 client `.e` 可编译）。
    static bool candidate_is_callable(const Candidate& candidate) {
        return candidate.kind == "子程序" || candidate.kind == "DLL命令" ||
               candidate.kind == "核心库命令" ||
               candidate.kind == "支持库命令";
    }

    static void retain_callable_candidates(std::vector<Candidate>& candidates) {
        candidates.erase(
            std::remove_if(candidates.begin(), candidates.end(),
                           [](const Candidate& candidate) {
                               return !candidate_is_callable(candidate);
                           }),
            candidates.end());
    }

    Candidate dll_candidate(std::uint32_t dll_index) const {
        const ast::DllDecl& dll = program_.dlls[dll_index];
        Candidate candidate;
        candidate.kind = "DLL命令";
        candidate.name = text_of(program_, dll.name);
        candidate.tag = dll.tag;
        candidate.lib = kLibDll;
        candidate.owner = text_of(program_, dll.dll_name) + "!" +
                          text_of(program_, dll.func_name);
        candidate.detail = "参数数=" + std::to_string(dll.params.count) +
                           " 返回类型=" + hex_tag(dll.ret_type);
        return candidate;
    }

    // 用户决策（2026-12-03）：DLL 命令判重只看声明名，不再按目标/签名
    // 做“等价重复”去重（同名已在声明阶段报错）。
    // 2026-12-04：模块导入/导出的 DLL 视为“已有绑定”，调用/取址解析时
    // 消费者本地同名 DLL 优先；只有本地无同名声明时才使用模块候选。
    // 可见性判据与 `Symbols::check_declaration_duplicates` 的
    // `dll_in_global_namespace` 同口径：0x0C 记录区间 / kDllImportFlag /
    // preserved_tags（imported_tags）/ 隐藏内部名 = 模块导入，其余为本地。
    // 模块工程自身编译时其源码声明都是本地声明。
    bool dll_is_module_imported(const ast::DllDecl& dll) const {
        if (options_.module_project) return false;
        const std::string name = text_of(program_, dll.name);
        if (is_hidden_internal_name(name)) return true;
        if (dll.tag != 0 && tag_in_module_record_space(dll.tag)) return true;
        if ((dll.flag & model::kDllImportFlag) != 0) return true;
        if (dll.tag != 0 && symbols_.imported_tags.count(dll.tag) != 0) {
            return true;
        }
        return false;
    }

    // 同名 DLL 的本地优先候选集：有本地声明时模块导入/导出不参与解析。
    // 本地存在但签名不匹配时由调用方按严格参数错误终止，不回退模块候选。
    std::vector<std::uint32_t> dll_candidate_indices(
        const std::string& name) const {
        std::vector<std::uint32_t> all;
        const auto dlls = symbols_.dll_names.find(name);
        if (dlls == symbols_.dll_names.end()) return all;
        all = dlls->second;
        if (options_.module_project) return all;
        std::vector<std::uint32_t> local;
        local.reserve(all.size());
        for (const std::uint32_t index : all) {
            if (index >= program_.dlls.size()) continue;
            if (!dll_is_module_imported(program_.dlls[index])) {
                local.push_back(index);
            }
        }
        return local.empty() ? std::move(all) : std::move(local);
    }

    void append_dll_candidates(const std::string& name,
                               std::vector<Candidate>& out) const {
        for (const std::uint32_t index : dll_candidate_indices(name)) {
            if (index >= program_.dlls.size()) continue;
            out.push_back(dll_candidate(index));
        }
    }

    // 平坦成员命令改绑：prebind 按“非成员优先”把同名成员命令压掉时，
    // 用首实参的静态类型（库类型码 `(库序号+1)<<16 | (类型序号+1)`）确认
    // 它确实是该类型成员命令的接收者。
    // 2026-12-04：文本平坦调用 `取标题 (List, 行, 列)` 没有显式接收者，
    // prebind 按名 first-wins 可能先绑到同库同名但属于其它类型的成员命令
    // （iext#40 按钮取标题 1 参数）；原始 `.e` 对超级列表框绑 iext#48
    // （2 参数）。因此即使当前已是成员命令，只要它不属于首实参类型的
    // 命令表，也按“接收者类型 + 实参数”重新选择。当前绑定已在候选内
    // 时保持不动；多命中且无法按参数数唯一确定时不猜。
    void try_rebind_flat_member_command(ast::Ref& ref, ast::Range args,
                                        std::uint32_t method_index) {
        if (args.count == 0 ||
            args.begin >= program_.arena.expr_children.size()) {
            return;
        }
        const LibCommand* current = symbols_.command(ref.lib, ref.tag);
        if (current == nullptr) return;
        const std::string name = ref_name(ref);
        if (name.empty()) return;
        const ast::ExprId first =
            program_.arena.expr_children[args.begin];
        const TypeInfo actual = expr_type(first, 0, method_index);
        if (!actual.known || actual.code == 0) return;
        // 首实参是数组时，平坦调用是全局命令（如 `取数组成员数 (变体型数组)`），
        // 不是 `数组.成员命令()`。成员命令的接收者是对象，不能是数组；否则
        // `取数组成员数(参数)` 会被错绑到 变体型 的成员命令 krnln#611
        // （ECL 错误(10047)：使用错误的对象调用对象成员库命令）。原始 `.e`
        // 对同一调用绑定全局命令 krnln#56。数组标志在 VarDecl.dims 而非类型码。
        if (const ast::Expr* first_expr = ast::expr_at(program_, first);
            first_expr != nullptr &&
            first_expr->kind == ast::ExprKind::RefExpr) {
            const ast::Ref* first_ref =
                ast::ref_at(program_, first_expr->ref);
            if (first_ref != nullptr) {
                const std::uint32_t var_index = symbols_.var_index_for_tag(
                    first_ref->tag, method_index);
                if (var_index != UINT32_MAX &&
                    program_.vars[var_index].dims > 0) {
                    return;
                }
            }
        }
        const std::uint32_t code = actual.code & ~0x20000000u;
        const std::uint32_t high = (code >> 16) & 0xFFFFu;
        const std::uint32_t low = code & 0xFFFFu;
        if (high == 0 || low == 0) return;
        std::vector<const LibCommand*> matches;
        for (const std::uint32_t index : lib_command_matches(name)) {
            const LibCommand& command = symbols_.lib_commands[index];
            if (!command.member) continue;
            if (high != static_cast<std::uint32_t>(command.lib) + 1u) {
                continue;
            }
            const LibType* type =
                symbols_.library_type(command.lib, low - 1);
            if (type == nullptr) continue;
            if (std::find(type->cmd_indices.begin(), type->cmd_indices.end(),
                          command.index) == type->cmd_indices.end()) {
                continue;
            }
            matches.push_back(&command);
        }
        if (matches.empty()) return;
        for (const LibCommand* command : matches) {
            if (command->lib == current->lib &&
                command->index == current->index) {
                return;  // 已是该接收者类型的正确成员命令
            }
        }
        // 平坦调用首实参是接收者，数据实参数 = args.count - 1。
        const std::int32_t provided = static_cast<std::int32_t>(args.count) - 1;
        const LibCommand* chosen = nullptr;
        for (const LibCommand* command : matches) {
            if (command->arg_count != provided && !command->varargs()) {
                continue;
            }
            if (chosen != nullptr) return;  // 参数数仍多命中：不猜
            chosen = command;
        }
        if (chosen == nullptr) {
            if (matches.size() != 1) return;  // 多命中不猜
            chosen = matches.front();
        }
        ref.kind = chosen->lib == 0 ? ast::RefKind::Core : ast::RefKind::Lib;
        ref.lib = chosen->lib;
        ref.tag = chosen->index;
    }

    // 重复常量声明：kind/value/text/bytes 全同才视为行为等价
    // （规则 F）。等价项取 program.consts 声明顺序第一个。
    bool const_value_equal(const ast::ConstDecl& a,
                           const ast::ConstDecl& b) const {
        if (a.kind != b.kind) return false;
        if (a.value != b.value) return false;
        if (text_of(program_, a.text) != text_of(program_, b.text)) {
            return false;
        }
        const auto bytes_of = [this](const ast::ConstDecl& c) {
            if (c.bytes.count == 0 ||
                c.bytes.begin + c.bytes.count > program_.arena.blobs.size()) {
                return std::string();
            }
            return std::string(
                reinterpret_cast<const char*>(program_.arena.blobs.data() +
                                              c.bytes.begin),
                c.bytes.count);
        };
        return bytes_of(a) == bytes_of(b);
    }

    Candidate lib_command_candidate(const LibCommand& command) const {
        Candidate candidate;
        candidate.kind = command.lib == 0 ? "核心库命令" : "支持库命令";
        candidate.name = command.name;
        candidate.tag = command.index;
        candidate.lib = command.lib;
        candidate.owner = command.short_name;
        std::string detail = "命令序号=" + std::to_string(command.index);
        detail += " 类别=" + std::to_string(command.category);
        detail += " 参数数=" + std::to_string(command.arg_count);
        detail += " reserved=" + std::to_string(command.reserved);
        detail += " 返回类型=" + hex_tag(command.ret_type);
        if (!command.eg_name.empty()) detail += " egName=" + command.eg_name;
        if (command.member) detail += " 成员命令";
        candidate.detail = std::move(detail);
        return candidate;
    }

    Candidate lib_const_candidate(const LibConstant& constant) const {
        Candidate candidate;
        candidate.kind = "支持库常量";
        candidate.name = constant.name;
        candidate.tag = constant.index;
        candidate.lib = constant.lib;
        candidate.owner = constant.short_name;
        candidate.detail = "常量序号=" + std::to_string(constant.index);
        if (!constant.eg_name.empty()) {
            candidate.detail += " egName=" + constant.eg_name;
        }
        return candidate;
    }

    void add_ambiguous(const ast::Ref& ref, std::uint32_t method_index,
                       std::uint32_t offset,
                       std::vector<Candidate> candidates) {
        BindDiagnostic diagnostic =
            make_diagnostic(kAmbiguous, ref, method_index, offset);
        diagnostic.message = "多个目标（歧义）: " + diagnostic.name + "，候选 " +
                             std::to_string(candidates.size()) + " 个";
        diagnostic.candidates = std::move(candidates);
        add_error(std::move(diagnostic));
    }

    void add_not_found(const ast::Ref& ref, std::uint32_t method_index,
                       std::uint32_t offset, std::string reason,
                       std::vector<Candidate> candidates = {}) {
        BindDiagnostic diagnostic =
            make_diagnostic(kNotFound, ref, method_index, offset);
        diagnostic.reason = std::move(reason);
        diagnostic.message = "找不到目标: " + diagnostic.name;
        if (!diagnostic.reason.empty()) {
            diagnostic.message += "（" + diagnostic.reason + "）";
        }
        diagnostic.candidates = std::move(candidates);
        add_error(std::move(diagnostic));
    }

    // 2026-12-19（错误代码对拍）：ECL 名称连接错误码/文案对齐（普通 binder
    // 路径，与 TextCode 展开路径同口径）：
    //   30 变量 / 34 对象成员 / 36 对象成员命令 /
    //   37 命令、子程序、DLL 命令调用 / 55 常量。
    // 未找到原因保留在 diagnostic.reason，供 JSON/调试查看，不进主文案。
    void add_not_found_object(const ast::Ref& ref, std::uint32_t method_index,
                              std::uint32_t offset, int number,
                              const char* object_label, std::string reason) {
        const std::string code = "ECL_" + std::to_string(number);
        const std::string number_text = std::to_string(number);
        BindDiagnostic diagnostic =
            make_diagnostic(code.c_str(), ref, method_index, offset);
        diagnostic.reason = std::move(reason);
        diagnostic.message = "错误(" + number_text + "): 找不到指定的" +
                             object_label + "名称“" + diagnostic.name + "”。";
        add_error(std::move(diagnostic));
    }

    void bind_ref(ast::Ref& ref, std::uint32_t method_index,
                  std::uint32_t offset, ast::RefKind kind,
                  std::uint16_t lib, std::uint32_t tag) {
        ref.kind = kind;
        ref.lib = lib;
        ref.tag = tag;
        ref.bound = 1;
        ++result_.stats.bound;
        (void)method_index;
        (void)offset;
    }

    bool mark_ref(std::uint32_t ref_id) {
        if (ref_id == 0 || ref_id > program_.arena.refs.size()) return false;
        if (restrict_refs_ && (ref_id < min_ref_id_ || ref_id > max_ref_id_)) {
            return false;
        }
        if (processed_refs_[ref_id] != 0) return false;
        processed_refs_[ref_id] = 1;
        return true;
    }

    // ---------- 接收者/隐式 self ----------

    // 类程序集（0x49/0x41 之外，txt 类文件固定 0x49 空间；模块导入的类
    // 同样在 0x49 空间）。类成员命令只在“显式接收者”或“本类继承链内的
    // 隐式 self”可见；裸名调用不得跨类命中（ECL 实测：裸 `到文本 ()`
    // 命中 krnln #90，而不是 zyJsonValue.到文本）。
    static bool is_class_assembly_tag(std::uint32_t tag) {
        return (tag >> 24) == 0x49u;
    }

    std::uint32_t current_owner() const {
        if (current_method_index_ >= program_.methods.size()) return 0;
        return program_.methods[current_method_index_].owner;
    }

    bool owner_in_current_chain(std::uint32_t owner) const {
        if (owner == 0) return false;
        const std::uint32_t self = current_owner();
        if (self == 0) return false;
        if (self == owner) return true;
        const auto found = symbols_.assembly_by_tag.find(self);
        if (found == symbols_.assembly_by_tag.end()) return false;
        bool cycle = false;
        const std::vector<std::uint32_t> chain =
            symbols_.assembly_chain(found->second, cycle);
        for (const std::uint32_t index : chain) {
            if (index < program_.assemblies.size() &&
                program_.assemblies[index].tag == owner) {
                return true;
            }
        }
        return false;
    }

    bool is_self_placeholder(ast::ExprId id) const {
        const ast::Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr || expr->kind != ast::ExprKind::RefExpr) {
            return false;
        }
        const ast::Ref* ref = ast::ref_at(program_, expr->ref);
        return ref != nullptr && ref->tag == 0x0500FFFEu;
    }

    static ast::CallKind call_kind_of(const ast::NodeExtra* extra) {
        if (extra == nullptr) return ast::CallKind::Expr;
        const std::uint8_t kind = extra->call_kind;
        if (kind > static_cast<std::uint8_t>(ast::CallKind::ChainIndex)) {
            return ast::CallKind::Expr;
        }
        return static_cast<ast::CallKind>(kind);
    }

    // 调用接收者：FromTxt 的接收者在 expr_a；`3A 21` 链（ChainMember）在
    // expr_a 为隐式 self 占位或 0 时，接收者是实参表首项（parse_e 的
    // receiver_form / 模块导入克隆都保持该形态）。不能把占位 base 当类型。
    template <typename Node>
    ast::ExprId call_receiver(const Node& expr,
                              const ast::NodeExtra* extra) const {
        const ast::CallKind kind = call_kind_of(extra);
        const bool chain = kind == ast::CallKind::ChainMember;
        if (is_self_placeholder(expr.expr_a) ||
            (expr.expr_a == 0 && chain)) {
            if (expr.kids.count != 0 &&
                expr.kids.begin < program_.arena.expr_children.size()) {
                const ast::ExprId first =
                    program_.arena.expr_children[expr.kids.begin];
                const ast::Expr* first_expr = ast::expr_at(program_, first);
                if (first_expr != nullptr &&
                    (first_expr->kind == ast::ExprKind::RefExpr ||
                     first_expr->kind == ast::ExprKind::Member ||
                     first_expr->kind == ast::ExprKind::Index)) {
                    return first;
                }
            }
            return 0;
        }
        return expr.expr_a;
    }

    // `f()`（无接收者）被用作接收者时，ECL 对**任意已绑定用户方法**返回的
    // 调用都写隐式 self 链 `38 0500FFFE 3A 21 … 37`——成员方法、模块方法与
    // 自由子程序皆然。官方 1.e 的 `测链` seg5 实测（2026-11-27）推翻了旧的
    // “自由子程序除外”结论：`名 ＝ 造节点 (节点).取文本 ()` 中的自由子程序
    // `造节点` 同样被提升为 `38 FEFF0005 3A 21 … 01 37`。
    bool should_promote_self_chain(ast::ExprId id,
                                   bool allow_explicit_receiver = false) const {
        const ast::Expr* inner = ast::expr_at(program_, id);
        if (inner == nullptr || inner->kind != ast::ExprKind::CallExpr) {
            return false;
        }
        const ast::NodeExtra* extra = ast::extra_at(program_, inner->extra);
        if (call_kind_of(extra) == ast::CallKind::ChainMember ||
            call_kind_of(extra) == ast::CallKind::ChainIndex) {
            return false;
        }
        // 成员基（`a.b.方法().字段`，占位基 0x1D）与接收者位置
        // （`a.b().m()`，占位基裸 0x38）的调用都可带显式接收者：edge.e
        // 官方字节实测（docs/reference/t2e-free-sub-chain.md 追加 5）。
        if (inner->expr_a != 0 && !allow_explicit_receiver) return false;
        const ast::Ref* ref = ast::ref_at(program_, inner->ref);
        if (ref == nullptr || ref->bound == 0 ||
            ref->kind != ast::RefKind::Method) {
            return false;
        }
        return symbols_.method_by_tag.find(ref->tag) !=
               symbols_.method_by_tag.end();
    }

    // 绑定阶段延后应用（visitor 持有 arena 指针，不能在遍历中扩容）。
    // source 决定占位 RefExpr 的链基字节：接收者为 0x38，值上下文
    // （`f().字段` 的成员基）为 0x1D。同一内层调用只会出现在一个位置，
    // 按 id 去重即可。
    void queue_chain_promotion(ast::ExprId id, std::uint8_t source = 0x38,
                               bool allow_explicit_receiver = false) {
        if (id == 0) return;
        for (PendingChainPromotion& pending : pending_chain_promotions_) {
            if (pending.id != id) continue;
            if (allow_explicit_receiver) {
                pending.allow_explicit_receiver = true;
                pending.source = source;
            }
            return;
        }
        pending_chain_promotions_.push_back(
            PendingChainPromotion{id, source, allow_explicit_receiver});
    }

    // 链基（接收者）最内层 RefExpr 的 source 必须写裸 38：`a.b`/`a.b[3]`
    // 的成员/下标只是后缀，官方字节为 `38 <a> 39 <b> … 37 01`。
    void mark_chain_root_source(ast::ExprId id, std::uint8_t source) {
        for (int depth = 0; depth < 128 && id != 0; ++depth) {
            ast::Expr* expr = ast::expr_at(program_, id);
            if (expr == nullptr) return;
            if (expr->kind == ast::ExprKind::RefExpr) {
                expr->source = source;
                return;
            }
            if (expr->kind != ast::ExprKind::Member &&
                expr->kind != ast::ExprKind::Index) {
                return;
            }
            id = expr->expr_a;
        }
    }

    void apply_chain_promotions() {
        for (const PendingChainPromotion& pending : pending_chain_promotions_) {
            ast::ExprId id = pending.id;
            ast::Expr* inner = ast::expr_at(program_, id);
            if (inner == nullptr || inner->kind != ast::ExprKind::CallExpr) {
                continue;
            }
            if (inner->expr_a != 0 && !pending.allow_explicit_receiver) continue;
            // 带显式接收者的调用作成员基（`a.b.方法().字段`）：接收者保留为
            // 实参表首项（裸 38 链），调用改为 `3A 21` 链项。
            if (inner->expr_a != 0) {
                const ast::ExprId receiver = inner->expr_a;
                ast::Range& kids = inner->kids;
                bool in_args = kids.count != 0 &&
                               kids.begin < program_.arena.expr_children.size() &&
                               program_.arena.expr_children[kids.begin] ==
                                   receiver;
                if (!in_args) {
                    const std::uint32_t old_begin = kids.begin;
                    const std::uint32_t old_count = kids.count;
                    std::vector<ast::ExprId> moved;
                    moved.reserve(old_count);
                    for (std::uint32_t i = 0; i < old_count; ++i) {
                        const std::uint32_t at = old_begin + i;
                        if (at >= program_.arena.expr_children.size()) break;
                        moved.push_back(program_.arena.expr_children[at]);
                    }
                    const std::uint32_t begin =
                        static_cast<std::uint32_t>(
                            program_.arena.expr_children.size());
                    program_.arena.expr_children.push_back(receiver);
                    for (const ast::ExprId kid : moved) {
                        program_.arena.expr_children.push_back(kid);
                    }
                    inner = ast::expr_at(program_, id);
                    if (inner == nullptr) continue;
                    inner->kids.begin = begin;
                    inner->kids.count =
                        static_cast<std::uint32_t>(moved.size() + 1);
                }
                mark_chain_root_source(receiver, 0x38);
            }
            ast::Ref placeholder;
            placeholder.kind = ast::RefKind::Variable;
            placeholder.tag = 0x0500FFFEu;
            placeholder.bound = 1;
            const ast::RefId placeholder_ref =
                static_cast<ast::RefId>(program_.arena.refs.size() + 1);
            program_.arena.refs.push_back(placeholder);
            ast::Expr base;
            base.kind = ast::ExprKind::RefExpr;
            base.ref = placeholder_ref;
            base.source = pending.source;
            const ast::ExprId base_id =
                static_cast<ast::ExprId>(program_.arena.exprs.size() + 1);
            program_.arena.exprs.push_back(base);
            // push_back 可能扩容并失效上面的 inner 指针：重新取一次再改
            // AST（大工程里链提升数量多，必须在任意规模下可靠）。
            inner = ast::expr_at(program_, id);
            if (inner == nullptr) continue;
            inner->expr_a = base_id;
            ast::NodeExtra extra;
            if (const ast::NodeExtra* old =
                    ast::extra_at(program_, inner->extra)) {
                extra = *old;
            }
            extra.call_kind =
                static_cast<std::uint8_t>(ast::CallKind::ChainMember);
            inner->extra =
                static_cast<std::uint32_t>(program_.arena.extras.size() + 1);
            program_.arena.extras.push_back(extra);
        }
        pending_chain_promotions_.clear();
    }

    // parse_txt 的 T12 按**解析期预绑定**的被调声明补空实参；绑定按接收者
    // 类型改绑到参数更少的用户方法时（`json.取文本 ("msg")` 预绑定到库
    // 成员命令、最终是本类方法），多出的尾部 16 会造成假的 10041。
    // 只裁剪“超出声明参数个数”的尾部 Empty，保留真实补位。
    void trim_excess_empty_args() {
        const auto trim = [this](std::uint32_t ref_id, ast::ExprId receiver,
                                 ast::Range& kids) {
            if (restrict_refs_ &&
                (ref_id < min_ref_id_ || ref_id > max_ref_id_)) {
                return;
            }
            const ast::Ref* ref = ast::ref_at(program_, ref_id);
            if (ref == nullptr || ref->bound == 0) return;
            std::uint32_t declared = 0;
            if (ref->kind == ast::RefKind::Method) {
                const auto found = symbols_.method_by_tag.find(ref->tag);
                if (found == symbols_.method_by_tag.end()) return;
                declared = program_.methods[found->second].params.count;
            } else if (ref->kind == ast::RefKind::Core ||
                       ref->kind == ast::RefKind::Lib) {
                // parse_txt 的 T12 按解析期**预绑定**命令补空实参；bind 按
                // 接收者类型改绑后声明参数可能更少（f1/edge 的
                // `参数[i].取类型()` 预绑定到二参同名命令、最终是 0 参
                // 610）。多出的尾部 16 与 IDE 字节不符，必须裁掉。
                const LibCommand* command =
                    symbols_.command(ref->lib, ref->tag);
                if (command == nullptr || command->varargs()) return;
                declared =
                    static_cast<std::uint32_t>(command->args.size());
            } else {
                return;
            }
            std::uint32_t start = 0;
            if (receiver != 0 && kids.count != 0 &&
                kids.begin < program_.arena.expr_children.size() &&
                program_.arena.expr_children[kids.begin] == receiver) {
                start = 1;
            }
            // 用户方法：IDE 不补声明参数（C10-2 edge 实测）。parse 期按
            // 预绑定命令补出的 16（`u8c=1` 标记）必须移除；显式空实参
            // （`f(a, , c)`，u8c=0）保持原样。
            if (ref->kind == ast::RefKind::Method) {
                while (kids.count > start) {
                    const std::uint32_t index = kids.begin + kids.count - 1;
                    if (index >= program_.arena.expr_children.size()) break;
                    const ast::Expr* last = ast::expr_at(
                        program_, program_.arena.expr_children[index]);
                    if (last == nullptr ||
                        last->kind != ast::ExprKind::Literal ||
                        last->lit_kind !=
                            static_cast<std::uint8_t>(ast::LitKind::Empty) ||
                        last->u8c == 0) {
                        break;
                    }
                    --kids.count;
                }
                return;
            }
            while (kids.count > start + declared) {
                const std::uint32_t index =
                    kids.begin + kids.count - 1;
                if (index >= program_.arena.expr_children.size()) break;
                const ast::Expr* last = ast::expr_at(
                    program_, program_.arena.expr_children[index]);
                if (last == nullptr || last->kind != ast::ExprKind::Literal ||
                    last->lit_kind !=
                        static_cast<std::uint8_t>(ast::LitKind::Empty)) {
                    break;
                }
                --kids.count;
            }
        };
        for (ast::Expr& expr : program_.arena.exprs) {
            if (expr.kind != ast::ExprKind::CallExpr) continue;
            trim(expr.ref, expr.expr_a, expr.kids);
        }
        for (ast::Stmt& stmt : program_.arena.stmts) {
            if (stmt.kind != ast::StmtKind::CallStmt) continue;
            trim(stmt.ref, stmt.expr_a, stmt.kids);
        }
    }

    // ---------- 变量 ----------

    const std::unordered_map<std::string, std::vector<std::uint32_t>>*
    method_scope(std::uint32_t method_index, bool locals) const {
        if (method_index >= symbols_.locals_by_method.size()) return nullptr;
        return locals ? &symbols_.locals_by_method[method_index]
                      : &symbols_.params_by_method[method_index];
    }

    std::uint32_t method_assembly_index(std::uint32_t method_index) const {
        if (method_index >= program_.methods.size()) return UINT32_MAX;
        const std::uint32_t owner = program_.methods[method_index].owner;
        if (owner == 0) return UINT32_MAX;
        const auto found = symbols_.assembly_by_tag.find(owner);
        return found == symbols_.assembly_by_tag.end() ? UINT32_MAX
                                                       : found->second;
    }

    // 本方法体是否来自模块导入（合并 .ec / 克隆体）。模块方法由 ECL 预编译
    // 过，其变量/成员访问不是消费者源码，不能套用 R24-C4 的 10008/10006。
    bool method_is_imported(std::uint32_t method_index) const {
        return imported_method_tags_.find(method_tag(method_index)) !=
               imported_method_tags_.end();
    }

    // R24-C4：只对工程源码类生效。模块导入克隆体/隐藏内部程序集不套用
    // 祖先成员规则（模块类成员可见性是另一条规则，见 b24 §1.4 后置项），
    // 避免覆盖链克隆 owner 误报。实现与 Checker 共用同一自由函数。
    bool is_project_source_class(std::uint32_t assembly_index) const {
        return bind_detail::is_project_source_class(program_, options_, symbols_,
                                             assembly_index);
    }

    // 接收者静态类型码 → 类程序集下标（类 TAG 优先，其次窗口对象 TAG）。
    std::uint32_t receiver_assembly_index(std::uint32_t type_code) const {
        return bind_detail::receiver_assembly_index(symbols_, type_code);
    }

    // 程序集直接成员表（不含继承链）是否声明该变量 TAG。
    bool assembly_declares_member(std::uint32_t assembly_index,
                                  std::uint32_t tag) const {
        return bind_detail::assembly_declares_member(program_, assembly_index, tag);
    }

    // 继承链上声明该成员的程序集下标；不在链内返回 UINT32_MAX。
    std::uint32_t declaring_assembly_of_member(std::uint32_t assembly_index,
                                               std::uint32_t tag) const {
        return bind_detail::declaring_assembly_of_member(program_, symbols_,
                                                  assembly_index, tag);
    }

    void collect_assembly_members(std::uint32_t assembly_index,
                                  const std::string& name,
                                  std::vector<Candidate>& out) const {
        if (assembly_index == UINT32_MAX ||
            assembly_index >= symbols_.assembly_members.size()) {
            return;
        }
        std::vector<std::uint32_t> visited;
        std::uint32_t current = assembly_index;
        while (current != UINT32_MAX && current < program_.assemblies.size() &&
               visited.size() <= program_.assemblies.size()) {
            if (std::find(visited.begin(), visited.end(), current) !=
                visited.end()) {
                break;
            }
            visited.push_back(current);
            const auto found = symbols_.assembly_members[current].find(name);
            if (found != symbols_.assembly_members[current].end()) {
                for (const std::uint32_t tag : found->second) {
                    const auto var = symbols_.var_by_tag.find(tag);
                    if (var != symbols_.var_by_tag.end()) {
                        out.push_back(var_candidate(
                            var->second, "程序集成员",
                            owner_of_assembly(symbols_, current)));
                    }
                }
            }
            const std::uint32_t base = program_.assemblies[current].base;
            if (base == 0) break;
            const auto base_found = symbols_.assembly_by_tag.find(base);
            current = base_found == symbols_.assembly_by_tag.end()
                          ? UINT32_MAX
                          : base_found->second;
        }
    }

    void resolve_variable(ast::Ref& ref, std::uint32_t method_index,
                          std::uint32_t offset) {
        const std::string name = ref_name(ref);
        if (name.empty()) {
            add_not_found_object(ref, method_index, offset, 30, "变量",
                                 "变量名为空");
            return;
        }
        const auto collect = [&](const auto* scope, const char* kind,
                                 const std::string& owner,
                                 bool method_scoped) {
            std::vector<Candidate> candidates;
            if (scope == nullptr) return candidates;
            const auto found = scope->find(name);
            if (found == scope->end()) return candidates;
            for (const std::uint32_t tag : found->second) {
                // C40-2：局部/参数按当前方法作用域取声明下标；全局/成员
                // 命名空间沿用全表映射，避免同 TAG 跨作用域时取错类型。
                std::uint32_t index = symbols_.var_index_for_tag(
                    tag, method_scoped ? method_index : UINT32_MAX);
                if (index == UINT32_MAX) continue;
                candidates.push_back(var_candidate(index, kind, owner));
            }
            return candidates;
        };

        // 声明阶段已对跨作用域同名做 DECL_DUPLICATE（不允许隐式遮蔽）；
        // 引用解析仍按 局部 → 参数 → 程序集成员 → 全局 查找。
        const auto apply = [&](std::vector<Candidate> candidates) {
            if (candidates.empty()) return false;
            if (candidates.size() == 1) {
                bind_ref(ref, method_index, offset, ast::RefKind::Variable, 0,
                         candidates.front().tag);
                return true;
            }
            if (bind_ambiguity_by_tag(ref, method_index, offset, candidates,
                                      ast::RefKind::Variable)) {
                return true;
            }
            add_ambiguous(ref, method_index, offset, std::move(candidates));
            return true;
        };

        if (apply(collect(method_scope(method_index, true), "局部变量",
                          method_name(method_index), true))) {
            return;
        }
        if (apply(collect(method_scope(method_index, false), "参数",
                          method_name(method_index), true))) {
            return;
        }
        {
            const std::uint32_t assembly = method_assembly_index(method_index);
            std::vector<Candidate> candidates;
            collect_assembly_members(assembly, name, candidates);
            // R24-C4：派生类方法体内的裸名命中祖先类程序集变量 → ECL
            // 10006（空变量名）。基类方法访问自己的变量（声明层 == owner）
            // 不触发；模块导入方法体不套用（见 method_is_imported）。
            if (candidates.size() == 1 && is_project_source_class(assembly) &&
                !method_is_imported(method_index) &&
                !assembly_declares_member(assembly, candidates.front().tag) &&
                declaring_assembly_of_member(assembly,
                                             candidates.front().tag) !=
                    UINT32_MAX) {
                BindDiagnostic diagnostic = make_diagnostic(
                    kInheritedVariableNotFound, ref, method_index, offset);
                diagnostic.reason = "祖先程序集变量";
                diagnostic.message = "指定变量名称“”未找到。";
                add_error(std::move(diagnostic));
            }
            if (apply(std::move(candidates))) return;
        }
        if (apply(collect(&symbols_.global_names, "全局变量", "全局", false))) {
            return;
        }
        add_not_found_object(ref, method_index, offset, 30, "变量",
                             "局部/参数/程序集成员/全局均无同名变量");
    }

    // ---------- 调用 ----------

    static std::vector<std::uint32_t> command_range_matches(
        const auto& range) {
        std::vector<std::uint32_t> result;
        for (auto it = range.first; it != range.second; ++it) {
            if (std::find(result.begin(), result.end(), it->second) ==
                result.end()) {
                result.push_back(it->second);
            }
        }
        return result;
    }

    std::vector<std::uint32_t> lib_command_matches(
        const std::string& name) const {
        std::vector<std::uint32_t> result =
            command_range_matches(symbols_.lib_command_names.equal_range(name));
        for (const std::uint32_t index :
             command_range_matches(
                 symbols_.lib_command_eg_names.equal_range(name))) {
            if (std::find(result.begin(), result.end(), index) ==
                result.end()) {
                result.push_back(index);
            }
        }
        return result;
    }

    // 短名 → program.libraries 下标。只用最终库表，不猜库身份。
    bool library_index_for_short_name(std::string_view short_name,
                                      std::uint16_t& lib) const {
        for (std::size_t i = 0; i < program_.libraries.size(); ++i) {
            if (text_of(program_, program_.libraries[i]) == short_name) {
                if (i > 0xFFFFu) return false;
                lib = static_cast<std::uint16_t>(i);
                return true;
            }
        }
        return false;
    }

    // 支持库候选分层：canonical name 优先，eg_name 仅作回退。同一层内
    // 只保留非成员命令（成员命令由 `对象.方法()` 或 W39 裸名特例解析）；
    // 该层没有非成员命令时保留全部候选。
    std::vector<std::uint32_t> command_matches_prefer_non_member(
        const auto& range) const {
        std::vector<std::uint32_t> all = command_range_matches(range);
        std::vector<std::uint32_t> non_member;
        for (const std::uint32_t index : all) {
            if (!symbols_.lib_commands[index].member) {
                non_member.push_back(index);
            }
        }
        return non_member.empty() ? std::move(all) : std::move(non_member);
    }

    // 用户决策（2026-12-03 追加）：调用名命中 DLL 命令后，参数必须严格
    // 匹配；对不上就报参数错误，不得回退到同名库命令/子程序/其它候选。
    // 多个同名 DLL 候选（模块导出豁免判重后的多个公开导出）按签名选唯一
    // 匹配：0 个 → 参数错误；多个 → 歧义；不静默取第一个。
    // 数组形态/未知表达式类型无法从 expr_type 精确判定，保守放行交给
    // CallChecker（ECL 10044 等）做最终参数检查。
    bool dll_signature_matches(const ast::DllDecl& dll, ast::Range args,
                               std::uint32_t method_index) const {
        if (dll.params.count != args.count) return false;
        if (args.begin > program_.arena.expr_children.size() ||
            args.count > program_.arena.expr_children.size() - args.begin) {
            return false;
        }
        if (dll.params.begin > program_.vars.size() ||
            dll.params.count > program_.vars.size() - dll.params.begin) {
            return false;
        }
        for (std::uint32_t i = 0; i < dll.params.count; ++i) {
            const ast::VarDecl& param = program_.vars[dll.params.begin + i];
            // 数组参数/数组实参的形态无法只靠 expr_type 判定，交给
            // CallChecker；此处不因此排除候选。
            if ((param.flags & 8u) != 0 || param.dims > 0) continue;
            const ast::ExprId arg_id =
                program_.arena.expr_children[args.begin + i];
            const TypeInfo actual = expr_type(arg_id, 0, method_index);
            if (!actual.known || actual.code == 0) continue;  // 未知保守放行
            std::uint32_t code = actual.code;
            const bool actual_array = (code & 0x20000000u) != 0;
            code &= ~0x20000000u;
            ValueType source;
            source.code = code;
            source.array = actual_array;
            source.dims = actual_array ? 1 : 0;
            std::uint32_t expected = param.type;
            if (expected == 0) expected = kTypeInt;  // 与 CallChecker 同口径
            if (!value_type_assignable(source, expected, false, nullptr)) {
                return false;
            }
        }
        return true;
    }

    void resolve_call(ast::Ref& ref, std::uint32_t method_index,
                      std::uint32_t offset, ast::ExprId receiver,
                      ast::Range call_args = {}) {
        if (receiver != 0) {
            resolve_member_call(ref, method_index, offset, receiver);
            return;
        }
        const std::string name = ref_name(ref);
        if (name.empty()) {
            add_not_found_object(ref, method_index, offset, 37,
                                 "命令／子程序／Dll命令调用", "调用名为空");
            return;
        }
        // C41-1b：e2t 的 `短名:<十进制命令序号>` 回退（如 `krnln:90`）。
        // 只在短名能在最终库表中找到且命令表确认存在时绑定；缺表/越界/
        // 成员命令形态保持明确诊断，不按名字猜别的目标。
        {
            NumericLibraryName numeric;
            if (parse_numeric_library_name(name, numeric)) {
                std::uint16_t lib = 0;
                if (library_index_for_short_name(numeric.short_name, lib)) {
                    const LibCommand* command =
                        symbols_.command(lib, numeric.index);
                    if (command == nullptr) {
                        add_not_found_object(
                            ref, method_index, offset, 37,
                            "命令／子程序／Dll命令调用",
                            "支持库命令表缺失或序号越界: " + name);
                        return;
                    }
                    if (command->member) {
                        add_not_found_object(
                            ref, method_index, offset, 37,
                            "命令／子程序／Dll命令调用",
                            "成员命令需要显式接收者: " + name);
                        return;
                    }
                    bind_ref(ref, method_index, offset,
                             lib == 0 ? ast::RefKind::Core
                                      : ast::RefKind::Lib,
                             lib, numeric.index);
                    return;
                }
            }
        }
        // 用户决策（2026-12-03 追加）：调用名命中 DLL 命令后，严格按参数
        // 签名匹配；DLL 候选取代同名子程序/库命令，绝不回退或静默改选。
        // 模块导出/导入的同名 DLL 同样参与调用匹配（声明判重豁免不影响
        // 调用参数严格性）。
        // 2026-12-04：本地 DLL 优先。`dll_candidate_indices` 在存在消费者
        // 本地同名声明时只返回本地候选（模块导入/导出视为已有绑定），
        // 本地签名不匹配时下方按严格参数错误绑定本地“最接近”声明，
        // 不回退模块导出。
        const std::vector<std::uint32_t> dll_indices =
            dll_candidate_indices(name);
        if (!dll_indices.empty()) {
            std::vector<std::uint32_t> matched;
            matched.reserve(dll_indices.size());
            for (const std::uint32_t index : dll_indices) {
                if (index >= program_.dlls.size()) continue;
                if (dll_signature_matches(program_.dlls[index], call_args,
                                          method_index)) {
                    matched.push_back(index);
                }
            }
            if (matched.size() == 1) {
                bind_ref(ref, method_index, offset, ast::RefKind::Dll, kLibDll,
                         program_.dlls[matched.front()].tag);
                return;
            }
            if (matched.size() > 1) {
                std::vector<Candidate> dll_candidates;
                dll_candidates.reserve(matched.size());
                for (const std::uint32_t index : matched) {
                    dll_candidates.push_back(dll_candidate(index));
                }
                add_ambiguous(ref, method_index, offset,
                              std::move(dll_candidates));
                return;
            }
            // 无签名匹配：绑定“最接近”的同名 DLL，让 CallChecker 报出
            // 准确的 ECL 10056/10054/10044 参数错误；绝不回退其它符号。
            std::uint32_t best = dll_indices.front();
            bool same_count = false;
            for (const std::uint32_t index : dll_indices) {
                if (index >= program_.dlls.size()) continue;
                if (program_.dlls[index].params.count == call_args.count) {
                    best = index;
                    same_count = true;
                    break;
                }
            }
            if (!same_count) {
                std::uint32_t best_distance = UINT32_MAX;
                for (const std::uint32_t index : dll_indices) {
                    if (index >= program_.dlls.size()) continue;
                    const std::uint32_t declared =
                        program_.dlls[index].params.count;
                    const std::uint32_t distance =
                        declared > call_args.count
                            ? declared - call_args.count
                            : call_args.count - declared;
                    if (distance < best_distance) {
                        best_distance = distance;
                        best = index;
                    }
                }
            }
            bind_ref(ref, method_index, offset, ast::RefKind::Dll, kLibDll,
                     program_.dlls[best].tag);
            return;
        }

        std::vector<Candidate> candidates;

        // 类方法体内的裸调用先按隐式 self 解析：ECL 实测 `取指针 ()` /
        // `get_Settings ()` 命中本类（含继承链最派生覆盖）方法，而不是把
        // 其他类的同名方法算成歧义。
        const std::uint32_t self_owner = current_owner();
        if (is_class_assembly_tag(self_owner)) {
            std::vector<Candidate> self_candidates;
            collect_type_members(self_owner, name, self_candidates);
            self_candidates.erase(
                std::remove_if(self_candidates.begin(), self_candidates.end(),
                               [](const Candidate& candidate) {
                                   return candidate.kind != "子程序";
                               }),
                self_candidates.end());
            if (self_candidates.size() == 1) {
                bind_ref(ref, method_index, offset, ast::RefKind::Method,
                         kLibUser, self_candidates.front().tag);
                return;
            }
            if (self_candidates.size() > 1) {
                if (bind_ambiguity_by_tag(ref, method_index, offset,
                                          self_candidates,
                                          ast::RefKind::Method)) {
                    return;
                }
                add_ambiguous(ref, method_index, offset,
                              std::move(self_candidates));
                return;
            }
        }

        const auto apply_candidates = [&](std::vector<Candidate> found) {
            if (found.empty()) return false;
            if (found.size() > 1) {
                const ast::RefKind expected =
                    ref.kind == ast::RefKind::Dll ? ast::RefKind::Dll
                                                  : ast::RefKind::Method;
                if (bind_ambiguity_by_tag(ref, method_index, offset, found,
                                          expected)) {
                    return true;
                }
                add_ambiguous(ref, method_index, offset, std::move(found));
                return true;
            }
            const Candidate& candidate = found.front();
            if (candidate.kind == "子程序") {
                bind_ref(ref, method_index, offset, ast::RefKind::Method,
                         kLibUser, candidate.tag);
            } else if (candidate.kind == "DLL命令") {
                bind_ref(ref, method_index, offset, ast::RefKind::Dll, kLibDll,
                         candidate.tag);
            } else {
                bind_ref(ref, method_index, offset,
                         candidate.lib == 0 ? ast::RefKind::Core
                                            : ast::RefKind::Lib,
                         candidate.lib, candidate.tag);
            }
            return true;
        };

        // ECL 裸名解析优先命中支持库**成员命令**（§4 W39 实测）：当没有
        // 同名非成员库命令、但存在成员命令时，同名工程/模块声明不参与
        // 候选，裸调用按成员命令报 10029（窗口程序集内仍走隐式接收者）。
        const std::vector<std::uint32_t> commands =
            lib_command_matches(name);
        bool member_command = false;
        bool non_member_command = false;
        for (const std::uint32_t index : commands) {
            if (symbols_.lib_commands[index].member) {
                member_command = true;
            } else {
                non_member_command = true;
            }
        }
        if (member_command && !non_member_command) {
            for (const std::uint32_t index : commands) {
                candidates.push_back(
                    lib_command_candidate(symbols_.lib_commands[index]));
            }
            // 规则 B：窗口程序集内的裸调用按隐式接收者类型 0（krnln
            // 窗口）过滤成员命令。只保留 lib==0 且在该类型 cmd_indices
            // 中的命令；唯一则绑定，多于 1 个仍报歧义，0 个回落到旧逻辑。
            if (window_assembly_tags_.count(self_owner) != 0) {
                const LibType* window_type = symbols_.library_type(0, 0);
                if (window_type != nullptr) {
                    std::vector<Candidate> filtered;
                    for (Candidate& candidate : candidates) {
                        if (candidate.lib != 0) continue;
                        if (std::find(window_type->cmd_indices.begin(),
                                      window_type->cmd_indices.end(),
                                      candidate.tag) ==
                            window_type->cmd_indices.end()) {
                            continue;
                        }
                        filtered.push_back(std::move(candidate));
                    }
                    if (!filtered.empty()) candidates = std::move(filtered);
                }
            }
            if (apply_candidates(std::move(candidates))) return;
            candidates.clear();
        }

        // 用户口径（R12 §4.6）：工程自身/配置模块的声明优先于支持库命令。
        // 多个同名声明仍报歧义，不做模块特殊优先级。
        // 规则 D1：类方法只在当前类继承链内可见；同名方法若存在当前
        // owner（窗口/普通程序集）的声明，只保留这些候选。都基于原始
        // TAG/owner 的元数据，不做顺序猜测。
        // 过滤条件：
        //   - 存在同名非成员库命令（`到文本()` 等）时按旧口径过滤无关类，
        //     保证后续 canonical 命令层可达；
        //   - 或存在非类/链内候选时过滤无关类，避免 `_执行SQL` 这类
        //     唯一用户方法被无关类方法拖成歧义。
        // 若候选全部是无关类方法，必须保留，让 CallChecker 报 ECL 10002
        // （W10B class_method_without_receiver 回归口径）。
        std::vector<std::uint32_t> method_candidates;
        const auto methods = symbols_.method_names.find(name);
        if (methods != symbols_.method_names.end()) {
            bool has_non_foreign_class = false;
            for (const std::uint32_t index : methods->second) {
                const std::uint32_t owner = program_.methods[index].owner;
                if (!is_class_assembly_tag(owner) ||
                    owner_in_current_chain(owner)) {
                    has_non_foreign_class = true;
                    break;
                }
            }
            const bool drop_foreign_classes =
                non_member_command || has_non_foreign_class;
            for (const std::uint32_t index : methods->second) {
                const std::uint32_t owner = program_.methods[index].owner;
                if (drop_foreign_classes && is_class_assembly_tag(owner) &&
                    !owner_in_current_chain(owner)) {
                    continue;
                }
                method_candidates.push_back(index);
            }
            if (self_owner != 0) {
                std::vector<std::uint32_t> same_owner;
                for (const std::uint32_t index : method_candidates) {
                    if (program_.methods[index].owner == self_owner) {
                        same_owner.push_back(index);
                    }
                }
                if (!same_owner.empty()) {
                    method_candidates = std::move(same_owner);
                }
            }
            // 2026-12-04：裸名方法的本地优先（用户规则，对齐 DLL 判据）。
            // 同名候选里既有消费者本地方法、又有模块导入方法时只保留本地；
            // 本地签名不匹配由后续 CallChecker 报参数错误，不回退模块方法。
            // 只在没有任何类方法候选时生效：类继承链/接收者调用规则不变。
            if (method_candidates.size() > 1) {
                bool has_class_candidate = false;
                for (const std::uint32_t index : method_candidates) {
                    if (is_class_assembly_tag(program_.methods[index].owner)) {
                        has_class_candidate = true;
                        break;
                    }
                }
                if (!has_class_candidate) {
                    std::vector<std::uint32_t> local;
                    local.reserve(method_candidates.size());
                    for (const std::uint32_t index : method_candidates) {
                        if (!method_is_module_imported(index)) {
                            local.push_back(index);
                        }
                    }
                    if (!local.empty()) {
                        method_candidates = std::move(local);
                    }
                }
            }
            // B100-R8 Q4：模块导入的同名同签名多候选按模块/方法表顺序取
            // 第一个。ECL 消费者导入含重复子程序（同一模块内同名同签名）
            // 的 `.ec` 时 rc=1 接受，调用命中第一个实现（探针
            // q4_call_dup_method：两个 `同名()` 分别返回 1/2，ECL 输出 1）。
            // 仅在全部候选都是同一 owner 的模块导入符号（TAG ∈
            // preserved_tags）且签名完全一致时生效；消费者本地重复声明、
            // 跨 owner 或签名不同仍按原规则报歧义（CLAUDE.md 验收口径 0）。
            if (method_candidates.size() > 1) {
                const ast::Method& first_method =
                    program_.methods[method_candidates.front()];
                const bool same_signature = [&] {
                    for (std::size_t c = 1; c < method_candidates.size();
                         ++c) {
                        const ast::Method& other =
                            program_.methods[method_candidates[c]];
                        if (other.params.count != first_method.params.count) {
                            return false;
                        }
                        for (std::uint32_t p = 0; p < other.params.count;
                             ++p) {
                            const ast::VarDecl& a =
                                program_.vars[first_method.params.begin + p];
                            const ast::VarDecl& b =
                                program_.vars[other.params.begin + p];
                            if (a.type != b.type || a.dims != b.dims ||
                                (a.flags & 0x2u) != (b.flags & 0x2u)) {
                                return false;
                            }
                        }
                    }
                    return true;
                }();
                const bool all_imported = [&] {
                    for (const std::uint32_t index : method_candidates) {
                        const std::uint32_t tag =
                            program_.methods[index].tag;
                        if (symbols_.imported_tags.find(tag) ==
                                symbols_.imported_tags.end() &&
                            !tag_in_module_record_space(tag)) {
                            return false;
                        }
                    }
                    return true;
                }();
                if (same_signature && all_imported) {
                    // B101：模块导入的重复方法按 ECL 规则选择——
                    //   - 同一模块内重复同名同签名：取第一个实现
                    //     （B100-R8 Q4 已证）；
                    //   - 跨模块重复：取**最后一个导入模块**的实现
                    //     （b101-consumer-diag-probes §3：模块顺序
                    //     [a,b]→2、[b,a]→1）。
                    // 模块归属来自 options.imported_module_spaces。信息缺失
                    // （如 IDE 声明桩复用消费者 TAG）时回退到 B100-R8 Q4
                    // 的“全部候选同一 owner 才取第一个”；签名不同或本工程
                    // 重复声明仍按原规则报歧义（CLAUDE.md 验收口径 0）。
                    std::uint32_t target_module = UINT32_MAX;
                    bool all_module_known = true;
                    for (const std::uint32_t index : method_candidates) {
                        const std::uint32_t module =
                            symbols_.module_index_for_tag(
                                program_.methods[index].tag);
                        if (module == UINT32_MAX) {
                            all_module_known = false;
                            break;
                        }
                        if (target_module == UINT32_MAX ||
                            module > target_module) {
                            target_module = module;
                        }
                    }
                    bool collapse = false;
                    if (all_module_known) {
                        std::vector<std::uint32_t> last_module;
                        last_module.reserve(method_candidates.size());
                        for (const std::uint32_t index : method_candidates) {
                            if (symbols_.module_index_for_tag(
                                    program_.methods[index].tag) ==
                                target_module) {
                                last_module.push_back(index);
                            }
                        }
                        if (!last_module.empty()) {
                            method_candidates = std::move(last_module);
                            collapse = true;
                        }
                    } else {
                        bool same_owner = true;
                        for (std::size_t c = 1; c < method_candidates.size();
                             ++c) {
                            if (program_.methods[method_candidates[c]].owner !=
                                first_method.owner) {
                                same_owner = false;
                                break;
                            }
                        }
                        collapse = same_owner;
                    }
                    if (collapse) {
                        method_candidates.erase(
                            method_candidates.begin() + 1,
                            method_candidates.end());
                    }
                }
            }
            for (const std::uint32_t index : method_candidates) {
                candidates.push_back(method_candidate(index));
            }
        }
        // DLL 候选已在上方按签名优先处理；此处不再混入同名 DLL。
        if (apply_candidates(std::move(candidates))) return;
        candidates.clear();

        // 平坦成员命令（2026-12-04）：e2t 对未在段 3 登记的成员命令输出
        // `命令 (接收者, 实参...)` 形态。首实参静态类型属于同名成员命令
        // 的所属类型时，成员命令优先于同名非成员命令；codegen 的
        // `prepare_member_call` 会把首实参提升为接收者。ECL 原始 `.e`
        // 证据：`打开 (参_记录集, SQLStr, #SQL语句, )` 绑定 eDB#14
        // （记录集成员命令），而不是 krnln 同名非成员 `打开`。
        if (call_args.count > 0 &&
            call_args.begin < program_.arena.expr_children.size()) {
            const ast::ExprId first =
                program_.arena.expr_children[call_args.begin];
            const TypeInfo actual = expr_type(first, 0, method_index);
            if (actual.known && actual.code != 0) {
                const std::uint32_t code = actual.code & ~0x20000000u;
                const std::uint32_t high = (code >> 16) & 0xFFFFu;
                const std::uint32_t low = code & 0xFFFFu;
                if (high != 0 && low != 0) {
                    for (const std::uint32_t index : commands) {
                        const LibCommand& command =
                            symbols_.lib_commands[index];
                        if (!command.member) continue;
                        if (high !=
                            static_cast<std::uint32_t>(command.lib) + 1u) {
                            continue;
                        }
                        const LibType* type =
                            symbols_.library_type(command.lib, low - 1);
                        if (type == nullptr) continue;
                        if (std::find(type->cmd_indices.begin(),
                                      type->cmd_indices.end(),
                                      command.index) ==
                            type->cmd_indices.end()) {
                            continue;
                        }
                        candidates.push_back(
                            lib_command_candidate(command));
                    }
                }
            }
        }
        if (apply_candidates(std::move(candidates))) return;
        candidates.clear();

        // 支持库命令 canonical name（第 4 层）。
        for (const std::uint32_t index : command_matches_prefer_non_member(
                 symbols_.lib_command_names.equal_range(name))) {
            candidates.push_back(
                lib_command_candidate(symbols_.lib_commands[index]));
        }
        if (apply_candidates(std::move(candidates))) return;
        candidates.clear();

        // 支持库命令 eg_name 回退（第 5 层）：没有同名声明/canonical 名时，
        // 英文别名仍可用（`add` → krnln #19 相加）。
        for (const std::uint32_t index : command_matches_prefer_non_member(
                 symbols_.lib_command_eg_names.equal_range(name))) {
            candidates.push_back(
                lib_command_candidate(symbols_.lib_commands[index]));
        }
        if (apply_candidates(std::move(candidates))) return;

        if (is_hidden_module_symbol(name)) {
            add_not_found_object(ref, method_index, offset, 37,
                                 "命令／子程序／Dll命令调用",
                                 "模块私有方法「" + name + "」不可见");
        } else {
            add_not_found_object(ref, method_index, offset, 37,
                                 "命令／子程序／Dll命令调用",
                                 "子程序/支持库命令/DLL 命令均无同名目标");
        }
    }

    // ---------- 接收者类型与成员 ----------

    // method_index：当前方法（C40-2b）。同 TAG 局部在不同方法可有不同
    // 声明类型；文本绑定期按方法作用域取声明，UINT32_MAX 表示无方法上下文。
    TypeInfo expr_type(ast::ExprId expr_id, int depth,
                       std::uint32_t method_index = UINT32_MAX) const {
        TypeInfo info;
        if (expr_id == 0 || depth > 64) return info;
        const ast::Expr* expr = ast::expr_at(program_, expr_id);
        if (expr == nullptr) return info;
        switch (expr->kind) {
            case ast::ExprKind::RefExpr: {
                const ast::Ref* ref = ast::ref_at(program_, expr->ref);
                if (ref != nullptr && ref->bound != 0) {
                    if (ref->kind == ast::RefKind::Window) {
                        // 窗口对象接收者的“声明类型”就是窗口自身 TAG：
                        // IDE `.e` 的 `39 <成员TAG> <窗口对象TAG>` 用它作
                        // 成员类型码（edge `_样例_尺寸被改变` 实测）。
                        info.known = true;
                        info.code = ref->tag;
                        info.description = "窗口对象";
                        return info;
                    }
                    // 控件 TAG（`[成员:<0x16 TAG>]`）：类型码来自窗口模型，
                    // 文本 AST 没有字节布局，由 prebind 经 BindOptions 传入。
                    if (const auto control =
                            options_.control_types.find(ref->tag);
                        control != options_.control_types.end()) {
                        info.known = true;
                        info.code = control->second;
                        info.description = "控件";
                        return info;
                    }
                    const std::uint32_t var_index =
                        symbols_.var_index_for_tag(ref->tag, method_index);
                    if (var_index != UINT32_MAX) {
                        const ast::VarDecl& decl = program_.vars[var_index];
                        if (decl.type != 0) {
                            info.known = true;
                            info.code = decl.type;
                            info.description = "变量 " +
                                               text_of(program_, decl.name) +
                                               " 的类型";
                        } else {
                            info.description = "变量未声明类型";
                        }
                    }
                }
                return info;
            }
            case ast::ExprKind::Member: {
                const ast::Ref* ref = ast::ref_at(program_, expr->ref);
                if (ref != nullptr && ref->bound != 0) {
                    // `窗口.[成员:<控件TAG>]` 的结果类型是控件类型。
                    if (const auto control =
                            options_.control_types.find(ref->tag);
                        control != options_.control_types.end()) {
                        info.known = true;
                        info.code = control->second;
                        info.description = "控件";
                        return info;
                    }
                    const std::uint32_t member_index =
                        symbols_.var_index_for_tag(ref->tag, method_index);
                    if (member_index != UINT32_MAX) {
                        const ast::VarDecl& decl = program_.vars[member_index];
                        if (decl.type != 0) {
                            info.known = true;
                            info.code = decl.type;
                            info.description = "成员 " +
                                               text_of(program_, decl.name) +
                                               " 的类型";
                            return info;
                        }
                    }
                    // 控件属性/元素成员的值类型（`按钮1.字体` → 0x00010004）：
                    // 由 resolve_member_access / leave_expr 按 libmeta 属性表
                    // 登记；嵌套属性链（`.字体.字体大小`）靠它确定接收者类型。
                    const TypeInfo base =
                        expr_type(expr->expr_a, depth + 1, method_index);
                    if (base.known) {
                        const std::uint32_t value =
                            member_value_type(base.code, ref->tag);
                        if (value != 0) {
                            info.known = true;
                            info.code = value;
                            info.description = "成员 " +
                                               text_of(program_, ref->name) +
                                               " 的值类型";
                        }
                    }
                }
                return info;
            }
            case ast::ExprKind::CallExpr: {
                const ast::Ref* ref = ast::ref_at(program_, expr->ref);
                if (ref == nullptr) return info;
                // 模块导入的调用在 t2e 文本通路可能仍是 RefKind::Module
                // （或标记 bound 但未进本次 bind 的名字空间）；按模块方法
                // 符号（TAG/名字）解析返回类型，使 `m().n()` 可解。
                const auto method_type = [this, &info, ref](std::uint32_t index) {
                    if (index >= program_.methods.size()) return true;
                    info.known = true;
                    info.code = program_.methods[index].ret_type;
                    info.description = "子程序返回值";
                    return true;
                };
                if (ref->kind == ast::RefKind::Module && ref->tag != 0) {
                    const auto found = symbols_.method_by_tag.find(ref->tag);
                    if (found != symbols_.method_by_tag.end()) {
                        method_type(found->second);
                    }
                    return info;
                }
                if (ref->bound == 0) {
                    // 未绑定内层调用：TAG 仍是声明表 TAG 时按 TAG 查，否则
                    // 按唯一同名模块/工程方法推断（仍歧义则保持未知）。
                    if (ref->tag != 0) {
                        const auto found =
                            symbols_.method_by_tag.find(ref->tag);
                        if (found != symbols_.method_by_tag.end()) {
                            method_type(found->second);
                            return info;
                        }
                    }
                    if (ref->name != 0) {
                        const std::string name = ref_name(*ref);
                        const auto methods =
                            symbols_.method_names.find(name);
                        if (methods != symbols_.method_names.end() &&
                            methods->second.size() == 1) {
                            method_type(methods->second.front());
                        }
                    }
                    return info;
                }
                if (ref->kind == ast::RefKind::Method) {
                    const auto found = symbols_.method_by_tag.find(ref->tag);
                    if (found != symbols_.method_by_tag.end()) {
                        info.known = true;
                        info.code = program_.methods[found->second].ret_type;
                        info.description = "子程序返回值";
                    }
                    return info;
                }
                if (ref->kind == ast::RefKind::Dll) {
                    const auto found = symbols_.dll_by_tag.find(ref->tag);
                    if (found != symbols_.dll_by_tag.end()) {
                        info.known = true;
                        info.code = program_.dlls[found->second].ret_type;
                        info.description = "DLL 返回值";
                    }
                    return info;
                }
                if (ref->kind == ast::RefKind::Core ||
                    ref->kind == ast::RefKind::Lib) {
                    const LibCommand* command =
                        symbols_.command(ref->lib, ref->tag);
                    if (command != nullptr && command->ret_type != 0) {
                        // 命令 610 `取类型`：元数据返回类型 0x32 是 VariantType
                        // 枚举而非标准类型码，运行期写回 4B 整数（见
                        // krnln-abi.md §3 / codegen 同口径）。按整数型推断，
                        // 否则 `取类型(...) ≠ 2` 会被当作未知类型误报 10044。
                        info.known = true;
                        info.code = command->ret_type == 0x32u
                                        ? kTypeInt
                                        : command->ret_type;
                        info.description = "支持库命令返回值";
                    }
                    return info;
                }
                return info;
            }
            case ast::ExprKind::Index:
                return expr_type(expr->expr_a, depth + 1, method_index);
            case ast::ExprKind::Literal: {
                const auto kind = static_cast<ast::LitKind>(expr->lit_kind);
                switch (kind) {
                    case ast::LitKind::Bool:
                        info.known = true;
                        info.code = 0x80000002u;
                        info.description = "逻辑型";
                        break;
                    case ast::LitKind::Int:
                        info.known = true;
                        info.code = 0x80000301u;
                        info.description = "整数型";
                        break;
                    case ast::LitKind::Double:
                        info.known = true;
                        info.code = 0x80000601u;
                        info.description = "双精度小数型";
                        break;
                    case ast::LitKind::Date:
                        info.known = true;
                        info.code = 0x80000003u;
                        info.description = "日期时间型";
                        break;
                    case ast::LitKind::Text:
                        info.known = true;
                        info.code = 0x80000004u;
                        info.description = "文本型";
                        break;
                    case ast::LitKind::ByteSet:
                        info.known = true;
                        info.code = 0x80000005u;
                        info.description = "字节集";
                        break;
                    default:
                        break;
                }
                return info;
            }
            default:
                return info;
        }
    }

    std::string type_description(std::uint32_t code) const {
        const std::string hex = hex_tag(code);
        const auto type = symbols_.type_by_tag.find(code);
        if (type != symbols_.type_by_tag.end()) {
            return "类型 " + text_of(program_, program_.types[type->second].name) +
                   "[" + hex + "]";
        }
        const auto assembly = symbols_.assembly_by_tag.find(code);
        if (assembly != symbols_.assembly_by_tag.end()) {
            return "类程序集 " +
                   text_of(program_, program_.assemblies[assembly->second].name) +
                   "[" + hex + "]";
        }
        if ((code & 0xFFFF0000u) == 0x00010000u) {
            return "支持库类型码[" + hex + "]";
        }
        return "类型码[" + hex + "]";
    }

    void collect_type_members(std::uint32_t type_code, const std::string& name,
                              std::vector<Candidate>& candidates) const {
        const auto type = symbols_.type_by_tag.find(type_code);
        if (type != symbols_.type_by_tag.end()) {
            const ast::TypeDecl& decl = program_.types[type->second];
            for (std::uint32_t i = 0; i < decl.members.count; ++i) {
                const ast::VarDecl& member = program_.vars[decl.members.begin + i];
                if (text_of(program_, member.name) != name) continue;
                Candidate candidate;
                candidate.kind = "类型成员";
                candidate.name = name;
                candidate.tag = member.tag;
                candidate.owner = text_of(program_, decl.name);
                candidate.detail = "类型码=" + hex_tag(member.type);
                candidates.push_back(std::move(candidate));
            }
            return;
        }
        // 6.1：窗口对象接收者（0x52 自身 TAG）先映射到窗口程序集 TAG，
        // 再按程序集方法/成员查找。只在类型/程序集都未命中时回退。
        std::uint32_t asm_type_code = type_code;
        if (symbols_.assembly_by_tag.find(asm_type_code) ==
            symbols_.assembly_by_tag.end()) {
            const auto window =
                symbols_.window_asm_by_self_tag.find(asm_type_code);
            if (window != symbols_.window_asm_by_self_tag.end()) {
                asm_type_code = window->second;
            }
        }
        const auto assembly = symbols_.assembly_by_tag.find(asm_type_code);
        if (assembly != symbols_.assembly_by_tag.end()) {
            bool cycle = false;
            const std::vector<std::uint32_t> chain =
                symbols_.assembly_chain(assembly->second, cycle);
            // 成员变量沿整条链都必须唯一（不适用覆盖）。
            for (const std::uint32_t ancestor : chain) {
                const ast::Assembly& cls = program_.assemblies[ancestor];
                for (std::uint32_t i = 0; i < cls.members.count; ++i) {
                    const ast::VarDecl& member =
                        program_.vars[cls.members.begin + i];
                    if (text_of(program_, member.name) != name) continue;
                    candidates.push_back(var_candidate(
                        cls.members.begin + i, "程序集成员",
                        owner_of_assembly(symbols_, ancestor)));
                }
            }
            // 方法按 most-derived override：找到第一个声明该名字的祖先层即停。
            for (const std::uint32_t ancestor : chain) {
                std::vector<Candidate> level;
                const ast::Assembly& cls = program_.assemblies[ancestor];
                for (std::uint32_t i = 0; i < cls.methods.count; ++i) {
                    const std::uint32_t method_index = cls.methods.begin + i;
                    if (symbols_.method_name(method_index) != name) continue;
                    level.push_back(method_candidate(method_index));
                }
                if (!level.empty()) {
                    for (Candidate& candidate : level) {
                        candidates.push_back(std::move(candidate));
                    }
                    break;
                }
            }
        }
    }

    // B128/D：库类型成员命令按接收者类型码 `(库序号+1)<<16 | (类型序号+1)`
    // 定位所属库与类型。旧实现只接受 krnln（高 16 位 `0x0001`），导致
    // eGrid/eDB/e2ee/iext5 等库的类型成员命令（`高级表格.置数据`、
    // `数据库.置连接`、`悬浮提示框.弹出提示框`…）全部漏查并误报 ECL_36/37。
    // 与 collect_library_properties / member_value_type_from_meta 同口径：
    // 高 16 位为库序号+1，非 0 且不超过库表（高 16 位 `0x8000` 以上是
    // 元素值类型标志，不当作库序）。krnln（高 16 位 `0x0001` → 库 0）走
    // 同一路径，行为不变。
    static bool library_type_locate(const Symbols& symbols,
                                    std::uint32_t type_code,
                                    std::uint16_t& lib_out,
                                    const LibType*& type_out) {
        lib_out = 0;
        type_out = nullptr;
        const std::uint32_t high = (type_code >> 16) & 0xFFFFu;
        const std::uint32_t low = type_code & 0xFFFFu;
        if (high == 0 || low == 0 || high > 0x100u || high >= 0x8000u) {
            return false;
        }
        const std::uint32_t lib = high - 1u;
        if (lib >= symbols.lib_infos.size()) return false;
        const LibType* type =
            symbols.library_type(static_cast<std::uint16_t>(lib), low - 1u);
        if (type == nullptr) return false;
        lib_out = static_cast<std::uint16_t>(lib);
        type_out = type;
        return true;
    }

    void collect_library_type_members(std::uint32_t type_code,
                                      const std::string& name,
                                      std::vector<Candidate>& candidates) const {
        std::uint16_t lib = 0;
        const LibType* type = nullptr;
        if (!library_type_locate(symbols_, type_code, lib, type)) return;
        for (const std::uint32_t command_index : type->cmd_indices) {
            const LibCommand* command = symbols_.command(lib, command_index);
            if (command == nullptr) continue;
            // T22p：CT_IS_HIDED（CMD_INFO.state bit2）命令不可按名调用。
            // ECL 实测 `v.复制 (v2)`（krnln #608，state=0x8084 含 bit2）、
            // eCalc `复矩阵相乘` 0xc004、RegEx `构造函数` 0xe204 均报
            // `错误(36): 找不到指定的对象成员命令名称“X”。`；bit7/bit8/
            // bit9 单用（e2ee `克隆对象` 0x80 等）不隐藏（ECL 10101/可调用）。
            if ((command->state & kHiddenMemberCommandStateMask) != 0) {
                continue;
            }
            if (command->name != name && command->eg_name != name) continue;
            candidates.push_back(lib_command_candidate(*command));
        }
    }

    // T22p：接收者类型上是否存在与 `name` 同名、但被 CT_IS_HIDED
    // （state bit2）隐藏的成员命令。命中时回填其支持库/命令序号，供调用方
    // 显式绑定；真正的 ECL 36 诊断由 CallChecker（bind_check）统一发出
    // （check/exe 阶段），避免 t2e/e2t 容错路径误报。
    bool library_hidden_copy_command(std::uint32_t type_code,
                                     const std::string& name,
                                     std::uint16_t& lib_out,
                                     std::uint32_t& tag_out) const {
        lib_out = 0;
        tag_out = 0;
        std::uint16_t lib = 0;
        const LibType* type = nullptr;
        if (!library_type_locate(symbols_, type_code, lib, type)) return false;
        for (const std::uint32_t command_index : type->cmd_indices) {
            const LibCommand* command = symbols_.command(lib, command_index);
            if (command == nullptr) continue;
            if ((command->state & kHiddenMemberCommandStateMask) == 0) {
                continue;
            }
            if (command->name != name && command->eg_name != name) continue;
            lib_out = command->lib;
            tag_out = command->index;
            return true;
        }
        return false;
    }

    // B101 S6：非菜单窗口单元（按钮/列表框/编辑框…）的成员命令在具体类型
    // 命令表未命中时，回退到窗口单元类型（0x00010001）的共有命令表
    // （`取窗口句柄`/`取标记组件`…）。菜单类型没有共有命令，不参与回退。
    // B126/F：窗口自身（`0x06xxxxxx`，`expr_type` 描述为“窗口对象”）同样
    // 使用 krnln 窗口类型 0x00010001 的成员命令表——`窗口.销毁()` 的
    // `销毁`（krnln #216）就在这里，ECL 接受；只放行元数据中真实存在的
    // 命令，找不到时仍按原诊断报告。
    bool collect_common_window_command(const TypeInfo& type,
                                       const std::string& name,
                                       std::vector<Candidate>& candidates) const {
        bool window_unit = type.description == "控件";
        if (!window_unit) {
            // 类型化的支持库组件变量（`局部变量 ed, 编辑框` / eDB
            // `数据库连接` / eGrid `高级表格`）也是 LDT_WIN_UNIT；ECL
            // 让它们回退 krnln 窗口单元公共命令（ed.获取焦点()/
            // c.取窗口句柄() ECL 1.2.5.7 实测接受）。
            std::uint16_t lib = 0;
            const LibType* located = nullptr;
            if (library_type_locate(symbols_, type.code, lib, located) &&
                located != nullptr && located->meta != nullptr &&
                (located->meta->state & 0x40u) != 0) {
                window_unit = true;
            }
        }
        const bool window_self =
            type.description == "窗口对象" &&
            ((type.code >> 24) == 0x06u ||
             (type.code >> 24) == 0x52u);
        if (!window_unit && !window_self) return false;
        if ((type.code & ~0x20000000u) == kMenuUnitTypeCode) return false;
        collect_library_type_members(kWindowUnitTypeCode, name, candidates);
        return !candidates.empty();
    }

    // 支持库元素型对象的数据成员（LIB_DATA_TYPE_INFO.elements）。
    // 成员 TAG = 元素下标 + 1，与 codegen 的元素型合成布局
    // （synthesize_element_struct，全 4B 槽、顺序排列）一致；这里只按
    // 元数据名字表登记，不按库名/类型名特判。
    void collect_library_element_members(std::uint32_t type_code,
                                         const std::string& name,
                                         std::vector<Candidate>& candidates) const {
        const std::uint32_t code = type_code & ~0x20000000u;
        const std::uint32_t high = (code >> 16) & 0xFFFFu;
        const std::uint32_t low = code & 0xFFFFu;
        if (high == 0 || low == 0) return;
        const std::uint32_t lib = high - 1u;
        if (lib >= symbols_.lib_infos.size()) return;
        const LibType* type =
            symbols_.library_type(static_cast<std::uint16_t>(lib), low - 1u);
        if (type == nullptr || type->meta == nullptr) return;
        // 属性表与元素表按 state bit6 互斥（与 collect_library_properties
        // 同口径）：窗口单元类型不按元素名解析，避免同下标跨表歧义。
        if ((type->meta->state & 0x40u) != 0) return;
        const auto& elements = type->meta->elements;
        for (std::size_t i = 0; i < elements.size(); ++i) {
            const libmeta::DataTypeElementInfo& element = elements[i];
            if (element.name != name && element.eg_name != name) continue;
            Candidate candidate;
            candidate.kind = "类型成员";
            candidate.name = name;
            candidate.tag = static_cast<std::uint32_t>(i + 1u);
            // 元素成员的静态值类型：让外层链式访问（`.字体.字体大小`）
            // 的接收者类型可见；无证据（数组/未知码）保持 0。
            candidate.value_type = element_value_type_from_meta(element);
            candidate.owner = type->name;
            candidate.detail = "元素 " + std::to_string(i) + " 类型=" +
                               hex_tag(element.type);
            candidates.push_back(std::move(candidate));
        }
    }

    // B128/E：懒构建“类型名.元素名 → 库/类型/元素”索引（含中文名/egName
    // 四种组合）。只扫描已声明库的 libmeta 元素表，与 text 通路的
    // library_element_lookup_ 同口径；用于把 TextCode 里残留的
    // `#表格常量.文本型` 还原成 0x23 库类型枚举常量。
    void build_library_element_constants() const {
        library_element_constants_built_ = true;
        for (std::size_t lib = 0; lib < symbols_.lib_infos.size(); ++lib) {
            const std::shared_ptr<const libmeta::LibraryInfo>& info =
                symbols_.lib_infos[lib];
            if (info == nullptr) continue;
            for (const libmeta::DataTypeInfo& type : info->types) {
                for (const libmeta::DataTypeElementInfo& element :
                     type.elements) {
                    LibElementConstant entry;
                    entry.lib = static_cast<std::uint16_t>(lib);
                    entry.type_index = type.index;
                    entry.raw_element = element.index + 1u;
                    if (entry.raw_element == 0) continue;
                    const auto add_key = [&](std::string_view type_name,
                                             std::string_view element_name) {
                        if (type_name.empty() || element_name.empty()) return;
                        std::string key(type_name);
                        key.push_back('.');
                        key.append(element_name);
                        library_element_constants_.emplace(std::move(key),
                                                           entry);
                    };
                    add_key(type.name, element.name);
                    add_key(type.name, element.eg_name);
                    add_key(type.eg_name, element.name);
                    add_key(type.eg_name, element.eg_name);
                }
            }
        }
    }

    const LibElementConstant* find_library_element_constant(
        const std::string& name) const {
        if (name.find('.') == std::string::npos) return nullptr;
        if (!library_element_constants_built_) build_library_element_constants();
        const auto found = library_element_constants_.find(name);
        return found == library_element_constants_.end() ? nullptr
                                                         : &found->second;
    }

    // 把常量引用 `#<类型>.<元素>` 改写为 0x23 类型枚举字面量并绑定。返回
    // true 表示已消费（不再走普通常量诊断）。`expr` 是可写的表达式节点
    // （Literal 或 RefExpr），改写后 kind=Literal / lit_kind=TypeEnum，
    // 与 parse_e / parse_txt 的 make_type_enum_literal 形态一致，codegen
    // 的 resolve_type_enum_value 与 emit_txt/emit_e 均可无损处理。
    bool try_bind_library_element_constant(ast::Ref& ref, ast::RefId ref_id,
                                           ast::Expr& expr,
                                           std::uint32_t method_index,
                                           std::uint32_t offset) {
        const std::string name = ref_name(ref);
        const LibElementConstant* element =
            find_library_element_constant(name);
        if (element == nullptr) return false;
        expr.kind = ast::ExprKind::Literal;
        expr.source = 0;
        expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::TypeEnum);
        expr.ref = ref_id;
        expr.expr_a = 0;
        expr.expr_b = 0;
        expr.kids = {};
        expr.u32a = 0;
        expr.u32b = element->type_index;
        expr.u32c = element->raw_element;
        expr.value = 0;
        expr.text = 0;
        expr.u8a = 0;
        expr.u8b = 0;
        expr.u8c = 0;
        expr.u16a = 0;
        const std::uint32_t code =
            (static_cast<std::uint32_t>(element->lib + 1u) << 16) |
            (element->type_index + 1u);
        bind_ref(ref, method_index, offset, ast::RefKind::TypeEnum,
                 element->lib, code);
        return true;
    }

    // 窗口单元类型（LDT_WIN_UNIT）的属性名表（libmeta properties）。
    // 属性 TAG = 0 基表下标 + 1，与 codegen 的 MRead/MWriteProperty 及
    // `.e` 的 Member.tag 编码一致。
    void collect_library_properties(std::uint32_t type_code,
                                    const std::string& name,
                                    std::vector<Candidate>& candidates) const {
        const std::uint32_t code = type_code & ~0x20000000u;
        const std::uint32_t high = (code >> 16) & 0xFFFFu;
        const std::uint32_t low = code & 0xFFFFu;
        if (high == 0 || low == 0 || high > 0x100u) return;
        const std::uint32_t lib = high - 1u;
        if (lib >= symbols_.lib_infos.size()) return;
        const LibType* type =
            symbols_.library_type(static_cast<std::uint16_t>(lib), low - 1u);
        if (type == nullptr || type->meta == nullptr) return;
        // 窗口单元类型（state bit6）有运行期属性表；krnln 的**菜单**类型
        // （0x00010003，state=0x80000004）属性表非空但无 bit6，ECL 实测
        // 接受 `菜单1.标题` 读写（B101 S6）。属性表本身非空即按属性名解析；
        // 元素型类型（元素表非空、属性表为空）保持原路径。
        if ((type->meta->state & 0x40u) == 0 &&
            type->meta->properties.empty()) {
            return;
        }
        const auto& properties = type->meta->properties;
        for (std::size_t i = 0; i < properties.size(); ++i) {
            const libmeta::DataTypePropertyInfo& property = properties[i];
            const bool name_match =
                !property.name.empty() && property.name == name;
            const bool eg_match =
                !name_match && !property.eg_name.empty() &&
                ascii_iequal(property.eg_name, name);
            if (!name_match && !eg_match) continue;
            Candidate candidate;
            candidate.kind = "类型属性";
            candidate.name = name;
            candidate.tag = static_cast<std::uint32_t>(i + 1u);
            // 值类型：只有元数据给出 ABI 证据的 UD 才有（UD_FONT），
            // 其它属性保持未知，不做类型外推。
            candidate.value_type =
                libmeta::unit_property_value_type_code(property.ud_type);
            candidate.owner = type->name;
            candidate.detail = "属性 " + std::to_string(i) + " UD=" +
                               std::to_string(property.ud_type);
            candidates.push_back(std::move(candidate));
        }
    }

    // B101（TextCode 窗口接收者）：接收者链中已有未解析节点（变量/成员/
    // 调用未找到）时，该节点已单独产生 30/34/37；ECL 不会在同一个未解析
    // 接收者上再报“接收者类型未知”。只在 restricted（TextCode 展开）绑定
    // 中生效，普通 `.e`/txt 绑定（如 `arr[i].n` 的点号未知类型）保持原样。
    bool receiver_chain_unresolved(ast::ExprId receiver,
                                   int depth = 0) const {
        if (!restrict_refs_ || receiver == 0 || depth > 64) return false;
        const ast::Expr* expr = ast::expr_at(program_, receiver);
        if (expr == nullptr) return false;
        switch (expr->kind) {
            case ast::ExprKind::RefExpr: {
                const ast::Ref* ref = ast::ref_at(program_, expr->ref);
                return ref != nullptr && ref->bound == 0;
            }
            case ast::ExprKind::Member: {
                const ast::Ref* ref = ast::ref_at(program_, expr->ref);
                if (ref != nullptr && ref->bound == 0) return true;
                return receiver_chain_unresolved(expr->expr_a, depth + 1);
            }
            case ast::ExprKind::Index:
                return receiver_chain_unresolved(expr->expr_a, depth + 1) ||
                       receiver_chain_unresolved(expr->expr_b, depth + 1);
            case ast::ExprKind::CallExpr: {
                const ast::Ref* ref = ast::ref_at(program_, expr->ref);
                if (ref != nullptr && ref->bound == 0) return true;
                return receiver_chain_unresolved(expr->expr_a, depth + 1);
            }
            default:
                return false;
        }
    }

    // 成员调用的接收者表达式本身是数组变量/数组返回（`arr.方法()`）：
    // ECL 1.2.5.7 统一报 `错误(10091): 调用对象为数组或者数据类型错误。`
    // （文本数组、类数组、组件数组、EDB 记录集数组均实测同一码）。
    bool receiver_is_array_value(ast::ExprId id,
                                 std::uint32_t method_index) const {
        if (id == 0) return false;
        const ast::Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr) return false;
        if (expr->kind == ast::ExprKind::Array) return true;
        if (expr->kind == ast::ExprKind::RefExpr ||
            expr->kind == ast::ExprKind::Member) {
            const ast::Ref* ref = ast::ref_at(program_, expr->ref);
            if (ref == nullptr) return false;
            const std::uint32_t var_index =
                symbols_.var_index_for_tag(ref->tag, method_index);
            if (var_index != UINT32_MAX && var_index < program_.vars.size()) {
                const ast::VarDecl& decl = program_.vars[var_index];
                if (decl.dims > 0 || (decl.flags & 8u) != 0 ||
                    (decl.type & 0x20000000u) != 0) {
                    return true;
                }
            }
            return false;
        }
        if (expr->kind == ast::ExprKind::CallExpr) {
            const ast::Ref* ref = ast::ref_at(program_, expr->ref);
            if (ref == nullptr) return false;
            if (ref->kind == ast::RefKind::Method) {
                const auto found = symbols_.method_by_tag.find(ref->tag);
                if (found != symbols_.method_by_tag.end() &&
                    found->second < program_.methods.size()) {
                    return (program_.methods[found->second].ret_type &
                            0x20000000u) != 0;
                }
            } else if (ref->kind == ast::RefKind::Lib ||
                       ref->kind == ast::RefKind::Core) {
                const LibCommand* command =
                    symbols_.command(ref->lib, ref->tag);
                if (command != nullptr &&
                    ((command->state & 0x40u) != 0 ||
                     (command->ret_type & 0x20000000u) != 0)) {
                    return true;
                }
            }
        }
        return false;
    }

    void report_array_member_call(ast::Ref& ref, std::uint32_t method_index,
                                  std::uint32_t offset) {
        suppressed_refs_.insert(&ref);
        BindDiagnostic diagnostic =
            make_diagnostic("ECL_10091", ref, method_index, offset);
        diagnostic.message = "错误(10091): 调用对象为数组或者数据类型错误。";
        add_error(std::move(diagnostic));
    }

    // 成员命令带非 0 CMD_INFO.state 但未声明任何 OS 兼容位（bit15 Win /
    // bit14 Linux / bit13 Unix；如 e2ee `创建对象` 0x200、`析构对象` 0x100、
    // `克隆对象` 0x80）：ECL 1.2.5.7 报 10101。在绑定期报告并留空引用，
    // 避免后续调用/返回检查再按错误签名追加 10066/10048。
    bool report_unsupported_member_command(ast::Ref& ref, std::uint16_t lib,
                                           std::uint32_t tag,
                                           std::uint32_t method_index,
                                           std::uint32_t offset) {
        const LibCommand* command = symbols_.command(lib, tag);
        if (command == nullptr || !command->member ||
            command->state == 0 ||
            (command->state & 0x380u) == 0 ||
            (command->state & 0xE000u) != 0) {
            return false;
        }
        std::string library_name = "支持库";
        if (lib < symbols_.lib_infos.size() &&
            symbols_.lib_infos[lib] != nullptr) {
            const libmeta::LibraryInfo& info = *symbols_.lib_infos[lib];
            if (!info.name.empty()) library_name = info.name;
            else if (!info.short_name.empty()) {
                library_name = info.short_name;
            }
        }
        suppressed_refs_.insert(&ref);
        BindDiagnostic diagnostic =
            make_diagnostic("ECL_10101", ref, method_index, offset);
        diagnostic.message =
            "错误(10101): “" + library_name + "”支持库中“" +
            command->name +
            "”命令或方法不支持在现行目的操作系统平台下使用。";
        add_error(std::move(diagnostic));
        return true;
    }

    void resolve_member_call(ast::Ref& ref, std::uint32_t method_index,
                             std::uint32_t offset, ast::ExprId receiver) {
        if (receiver_is_array_value(receiver, method_index)) {
            report_array_member_call(ref, method_index, offset);
            return;
        }
        const std::string name = ref_name(ref);
        // C41-1b：`接收者.短名:<序号>()`（e2t 对成员命令的回退文本）。
        // 序号已是最终成员命令，只校验命令存在且 is_member；接收者仍作为
        // 调用接收者保留，不按类型重猜命令。
        {
            NumericLibraryName numeric;
            if (parse_numeric_library_name(name, numeric)) {
                std::uint16_t lib = 0;
                if (library_index_for_short_name(numeric.short_name, lib)) {
                    const LibCommand* command =
                        symbols_.command(lib, numeric.index);
                    if (command == nullptr) {
                        add_not_found(ref, method_index, offset,
                                      "支持库成员命令表缺失或序号越界: " + name);
                        return;
                    }
                    if (!command->member) {
                        add_not_found(ref, method_index, offset,
                                      "该支持库命令不是成员命令: " + name);
                        return;
                    }
                    bind_ref(ref, method_index, offset,
                             lib == 0 ? ast::RefKind::Core
                                      : ast::RefKind::Lib,
                             lib, numeric.index);
                    return;
                }
            }
        }
        const TypeInfo type = expr_type(receiver, 0, method_index);
        if (!type.known) {
            // B101：接收者链已有未解析节点（已报 30/34/37），不再重复报
            // 接收者类型未知（ECL 对 `按钮2.标题` 只报一条 30）。
            if (receiver_chain_unresolved(receiver)) return;
            BindDiagnostic diagnostic =
                make_diagnostic(kReceiverUnknown, ref, method_index, offset);
            diagnostic.reason =
                type.description.empty() ? "接收者表达式没有静态类型"
                                         : type.description;
            diagnostic.message =
                "接收者类型无法静态确定，拒绝按名字跨类型猜测: " + name +
                "（" + diagnostic.reason + "）";
            add_error(std::move(diagnostic));
            return;
        }
        const auto apply_member = [&](std::vector<Candidate> found) {
            if (found.empty()) return false;
            if (found.size() > 1) {
                if (bind_ambiguity_by_tag(ref, method_index, offset, found,
                                          ast::RefKind::Method)) {
                    return true;
                }
                add_ambiguous(ref, method_index, offset, std::move(found));
                return true;
            }
            const Candidate& candidate = found.front();
            if (candidate.kind == "子程序") {
                bind_ref(ref, method_index, offset, ast::RefKind::Method,
                         kLibUser, candidate.tag);
            } else if (candidate.kind == "类型成员" ||
                       candidate.kind == "类型属性" ||
                       candidate.kind == "程序集成员") {
                bind_ref(ref, method_index, offset, ast::RefKind::Member, 0,
                         candidate.tag);
            } else {
                if ((candidate.kind == "支持库命令" ||
                     candidate.kind == "核心库命令") &&
                    report_unsupported_member_command(
                        ref, candidate.lib, candidate.tag, method_index,
                        offset)) {
                    return true;
                }
                bind_ref(ref, method_index, offset,
                         candidate.lib == 0 ? ast::RefKind::Core
                                            : ast::RefKind::Lib,
                         candidate.lib, candidate.tag);
            }
            return true;
        };
        // 用户口径：接收者静态类型确定的声明成员优先；声明为空时才查
        // 支持库成员命令，不能把两者混在一起报歧义。
        std::vector<Candidate> candidates;
        collect_type_members(type.code, name, candidates);
        // 调用语境：排除同名数据成员（程序集成员/类型成员等）——它们没有
        // 参数表、不可调用；只有方法/命令/DLL 参与调用解析与歧义判定。
        // 若只命中不可调用成员，候选为空，继续按成员命令查找；最终仍无
        // 可调用目标时报 BIND_NOT_FOUND（不回退到成员变量）。
        retain_callable_candidates(candidates);
        if (apply_member(std::move(candidates))) return;
        candidates.clear();
        collect_library_type_members(type.code, name, candidates);
        if (apply_member(std::move(candidates))) return;
        // T22p：过滤掉的 CT_IS_OBJ_COPY_CMD（如变体型 #608 复制）由
        // CallChecker 统一报 ECL 36；此处仍显式绑定到该命令，便于统一诊断。
        std::uint16_t copy_lib = 0;
        std::uint32_t copy_tag = 0;
        if (library_hidden_copy_command(type.code, name, copy_lib, copy_tag)) {
            bind_ref(ref, method_index, offset,
                     copy_lib == 0 ? ast::RefKind::Core : ast::RefKind::Lib,
                     copy_lib, copy_tag);
            return;
        }
        candidates.clear();
        if (collect_common_window_command(type, name, candidates) &&
            apply_member(std::move(candidates))) {
            return;
        }
        // B101 S6：接收者是已知窗口单元（控件/菜单，`expr_type` 标记为
        // “控件”）时，找不到对象成员命令 ECL 报 `错误(36): 找不到指定的
        // 对象成员命令名称“X”。`（`菜单1.加入项目 ("A")` 实测），不是
        // 普通命令名的 37。其它已知类型（类/结构等）保持原诊断。
        if (type.description == "控件") {
            BindDiagnostic diagnostic =
                make_diagnostic("ECL_36", ref, method_index, offset);
            diagnostic.message =
                "错误(36): 找不到指定的对象成员命令名称“" + name + "”。";
            add_error(std::move(diagnostic));
            return;
        }
        add_not_found_object(ref, method_index, offset, 36, "对象成员命令",
                             type_description(type.code) + " 中没有成员命令 " +
                                 name);
    }

    // 文本解析按名字预绑定的库命令（`x.到文本()`）：若接收者声明类型
    // 可确定且该类型有同名成员，按接收者类型消歧（ECL 实测 zyJsonValue
    // 的 `到文本` 是用户类方法，不是 e2ee #130）。类型未知或类型上没有
    // 同名成员时保留原绑定，避免回归。
    bool resolve_prebound_member(ast::Ref& ref, std::uint32_t method_index,
                                 std::uint32_t offset,
                                 ast::ExprId receiver) {
        // 数组接收者（`arr.方法()`）不是成员查找：ECL 统一报 10091。
        if (receiver_is_array_value(receiver, method_index)) {
            report_array_member_call(ref, method_index, offset);
            return true;
        }
        const bool prebound_dll = ref.kind == ast::RefKind::Dll;
        const TypeInfo type = expr_type(receiver, 0, method_index);
        if (!type.known) return false;
        std::vector<Candidate> candidates;
        const std::string name = ref_name(ref);
        // 声明成员优先；声明为空时按接收者类型查支持库成员命令，避免
        // t2e 的按名预绑定（member_command_lookup_ 取首个同名命令）在
        // 跨类型同名时选错（如 krnln #469 表格.取类型 vs 变体型 #610）。
        // 类型上没有同名成员时保留 parse 预绑定。
        collect_type_members(type.code, name, candidates);
        // 该入口同样是调用语境（接收者成员命令调用）：同名数据成员不可
        // 调用，不参与候选；无同名可调用成员时保留 parse 预绑定命令。
        retain_callable_candidates(candidates);
        if (candidates.empty()) {
            collect_library_type_members(type.code, name, candidates);
            if (candidates.empty()) {
                collect_common_window_command(type, name, candidates);
            }
            if (candidates.empty()) {
                // T22p：按名预绑定的目标是隐藏成员命令（state bit2
                // HIDED；如变体型 #608 复制、eCalc 复矩阵命令、RegEx
                // 构造函数）时，显式绑定到该命令，由 CallChecker 报 ECL 36。
                std::uint16_t copy_lib = 0;
                std::uint32_t copy_tag = 0;
                if (library_hidden_copy_command(type.code, name, copy_lib,
                                                copy_tag)) {
                    bind_ref(ref, method_index, offset,
                             copy_lib == 0 ? ast::RefKind::Core
                                           : ast::RefKind::Lib,
                             copy_lib, copy_tag);
                    return true;
                }
                // 已知接收者类型上没有该成员命令：ECL 对库/成员命令调用
                // 统一报 36（类/结构/通用型/字节集/控件均实测），不再保留
                // parse 预绑定按名选中的跨类型同名命令或全局命令。
                // 点号 DLL 预绑定路径保持既有回退（resolve_dll）。
                if (!prebound_dll) {
                    suppressed_refs_.insert(&ref);
                    BindDiagnostic diagnostic = make_diagnostic(
                        "ECL_36", ref, method_index, offset);
                    diagnostic.message =
                        "错误(36): 找不到指定的对象成员命令名称“" + name +
                        "”。";
                    add_error(std::move(diagnostic));
                    return true;
                }
                if (type.description == "控件") {
                    BindDiagnostic diagnostic = make_diagnostic(
                        "ECL_36", ref, method_index, offset);
                    diagnostic.message =
                        "错误(36): 找不到指定的对象成员命令名称“" + name +
                        "”。";
                    add_error(std::move(diagnostic));
                }
                return false;
            }
        }
        if (candidates.size() > 1) {
            if (bind_ambiguity_by_tag(ref, method_index, offset, candidates,
                                      ast::RefKind::Method)) {
                return true;
            }
            add_ambiguous(ref, method_index, offset, std::move(candidates));
            return true;
        }
        const Candidate& candidate = candidates.front();
        if (candidate.kind == "子程序") {
            bind_ref(ref, method_index, offset, ast::RefKind::Method, kLibUser,
                     candidate.tag);
        } else if (candidate.kind == "类型成员" ||
                   candidate.kind == "类型属性" ||
                   candidate.kind == "程序集成员") {
            bind_ref(ref, method_index, offset, ast::RefKind::Member, 0,
                     candidate.tag);
        } else {
            if ((candidate.kind == "支持库命令" ||
                 candidate.kind == "核心库命令") &&
                report_unsupported_member_command(
                    ref, candidate.lib, candidate.tag, method_index, offset)) {
                return true;
            }
            bind_ref(ref, method_index, offset,
                     candidate.lib == 0 ? ast::RefKind::Core : ast::RefKind::Lib,
                     candidate.lib, candidate.tag);
        }
        return true;
    }

    void resolve_member_access(ast::Ref& ref, std::uint32_t method_index,
                               std::uint32_t offset, ast::ExprId receiver) {
        const std::string name = ref_name(ref);
        // `窗口X.程序集成员名`：IDE `.e` 编码为
        // `Member(窗口对象TAG, 成员变量TAG)`（如 f1
        // `窗口_主界面.m_流转区_选择的操作员`）。控件/属性不在程序集成员表，
        // 找不到时继续走通用成员/属性路径。
        if (!name.empty()) {
            const ast::Expr* base = ast::expr_at(program_, receiver);
            if (base != nullptr && base->kind == ast::ExprKind::RefExpr) {
                const ast::Ref* base_ref = ast::ref_at(program_, base->ref);
                if (base_ref != nullptr &&
                    base_ref->kind == ast::RefKind::Window) {
                    const std::string window_name =
                        text_of(program_, base_ref->name);
                    std::uint32_t window_index = UINT32_MAX;
                    for (std::uint32_t i = 0;
                         i < program_.windows.size(); ++i) {
                        if (!window_name.empty() &&
                            text_of(program_, program_.windows[i].name) ==
                                window_name) {
                            window_index = i;
                            break;
                        }
                        if (base_ref->tag != 0 &&
                            program_.windows[i].self_tag == base_ref->tag) {
                            window_index = i;
                            break;
                        }
                    }
                    if (window_index != UINT32_MAX) {
                        const std::uint32_t assembly =
                            assembly_index_for_window(program_, symbols_,
                                                      window_index);
                        if (assembly != UINT32_MAX) {
                            std::vector<Candidate> members;
                            collect_assembly_members(assembly, name, members);
                            if (members.size() == 1) {
                                bind_ref(ref, method_index, offset,
                                         ast::RefKind::Member, 0,
                                         members.front().tag);
                                return;
                            }
                            if (members.size() > 1) {
                                add_ambiguous(ref, method_index, offset,
                                              std::move(members));
                                return;
                            }
                        }
                    }
                }
            }
        }
        const TypeInfo type = expr_type(receiver, 0, method_index);
        if (!type.known) {
            // B101：接收者链已有未解析节点（已报 30/34/37），不再重复报
            // 接收者类型未知（ECL 对 `窗口1.按钮2.标题` 只报一条 34）。
            if (receiver_chain_unresolved(receiver)) return;
            BindDiagnostic diagnostic =
                make_diagnostic(kReceiverUnknown, ref, method_index, offset);
            diagnostic.reason =
                type.description.empty() ? "接收者表达式没有静态类型"
                                         : type.description;
            diagnostic.message =
                "成员访问的接收者类型无法静态确定: " + name + "（" +
                diagnostic.reason + "）";
            add_error(std::move(diagnostic));
            return;
        }
        std::vector<Candidate> candidates;
        // 声明成员优先；声明为空时才查支持库元素/属性表。
        collect_type_members(type.code, name, candidates);
        // 非调用成员访问：类内同名“数据成员 + 方法”共存时取数据成员；
        // 调用语法在 resolve_member_call 中已排除数据成员并命中方法。
        // 只有方法时保持既有行为。
        const bool has_data_member = std::any_of(
            candidates.begin(), candidates.end(), [](const Candidate& c) {
                return c.kind == "程序集成员" || c.kind == "类型成员";
            });
        if (has_data_member) {
            candidates.erase(
                std::remove_if(candidates.begin(), candidates.end(),
                               [](const Candidate& c) {
                                   return c.kind == "子程序";
                               }),
                candidates.end());
        }
        if (candidates.empty()) {
            // 元素型支持库对象的数据成员名在 libmeta elements 表里；
            // 窗口单元类型（LDT_WIN_UNIT）的属性名在 properties 表里。
            collect_library_element_members(type.code, name, candidates);
            collect_library_properties(type.code, name, candidates);
        }
        if (candidates.empty()) {
            add_not_found_object(ref, method_index, offset, 34, "对象成员",
                                 type_description(type.code) + " 中找不到成员 " +
                                     name);
            return;
        }
        if (candidates.size() > 1) {
            add_ambiguous(ref, method_index, offset, std::move(candidates));
            return;
        }
        const Candidate& candidate = candidates.front();
        // R24-C4：派生类静态类型访问祖先类声明的程序集变量 → ECL 10008
        // （空成员名）。判据只看“接收者程序集直接成员表是否声明该 TAG”，
        // 不能用 class_compatible/owner_in_current_chain（协变与方法也成立，
        // 会误伤合法的继承协变）。接收者类型无法解析时保守放行。
        if (candidate.kind == "程序集成员" &&
            !method_is_imported(method_index)) {
            const std::uint32_t receiver_assembly =
                receiver_assembly_index(type.code);
            if (is_project_source_class(receiver_assembly) &&
                !assembly_declares_member(receiver_assembly, candidate.tag)) {
                BindDiagnostic diagnostic =
                    make_diagnostic(kInheritedMemberNotFound, ref,
                                    method_index, offset);
                diagnostic.reason = "祖先程序集成员";
                diagnostic.message = "指定的成员名称“”未找到。";
                add_error(std::move(diagnostic));
            }
        }
        bind_ref(ref, method_index, offset, ast::RefKind::Member, 0,
                 candidate.tag);
        // 属性值类型侧表：`按钮1.字体.字体大小` 的外层接收者类型。
        remember_member_value_type(type.code, candidate.tag,
                                   candidate.value_type);
    }

    // ---------- 常量/类型/DLL/子程序指针 ----------

    void resolve_constant(ast::Ref& ref, std::uint32_t method_index,
                          std::uint32_t offset) {
        const std::string name = ref_name(ref);
        if (name.empty()) {
            add_not_found_object(ref, method_index, offset, 55, "常量",
                                 "常量名为空");
            return;
        }
        // C41-1b：e2t 对无名支持库常量的回退文本 `#常量<packed>`。
        // packed 解码为 (库序号, 常量序号)；只在库常量表确认存在时绑定。
        // 若工程自身声明了同名常量，按原有“工程常量优先”路径处理。
        {
            std::uint32_t packed = 0;
            if (parse_packed_library_constant_name(name, packed) &&
                symbols_.const_names.find(name) == symbols_.const_names.end()) {
                const std::uint32_t lib_bits = packed & 0xFFFFu;
                const std::uint32_t index_bits = (packed >> 16) & 0xFFFFu;
                if (lib_bits == 0 || index_bits == 0) {
                    add_not_found_object(ref, method_index, offset, 55, "常量",
                                         "支持库常量序号无效: " + name);
                    return;
                }
                const std::uint32_t lib = lib_bits - 1;
                const std::uint32_t index = index_bits - 1;
                if (lib < program_.libraries.size() &&
                    symbols_.library_constant_count(
                        static_cast<std::uint16_t>(lib)) > index) {
                    bind_ref(ref, method_index, offset,
                             ast::RefKind::LibConst,
                             static_cast<std::uint16_t>(lib), index);
                    return;
                }
                add_not_found_object(
                    ref, method_index, offset, 55, "常量",
                    "支持库常量表缺失或序号越界: " + name);
                return;
            }
        }
        const auto apply_candidates = [&](std::vector<Candidate> found) {
            if (found.empty()) return false;
            if (found.size() > 1) {
                if (bind_ambiguity_by_tag(ref, method_index, offset, found,
                                          ast::RefKind::Constant)) {
                    return true;
                }
                add_ambiguous(ref, method_index, offset, std::move(found));
                return true;
            }
            const Candidate& candidate = found.front();
            if (candidate.kind == "常量") {
                bind_ref(ref, method_index, offset, ast::RefKind::Constant, 0,
                         candidate.tag);
            } else {
                bind_ref(ref, method_index, offset, ast::RefKind::LibConst,
                         candidate.lib, candidate.tag);
            }
            return true;
        };
        std::vector<Candidate> candidates;

        // 1) 工程/模块有名常量优先。重复同名声明若 kind/value/text/bytes
        //    完全等价（规则 F），合并取声明顺序第一个。
        // B101：ECL 选择规则——
        //   - 本地声明优先于模块导入（同名时取本地，不报歧义）；
        //   - 全为导入时同模块取第一个、跨模块取最后一个模块的第一个；
        //   - 本工程本地重复（不等价）仍保持歧义（CLAUDE.md 验收口径 0）。
        const auto constants = symbols_.const_names.find(name);
        if (constants != symbols_.const_names.end()) {
            std::vector<std::uint32_t> kept;
            for (const std::uint32_t index : constants->second) {
                bool duplicate = false;
                for (const std::uint32_t previous : kept) {
                    if (const_value_equal(program_.consts[previous],
                                          program_.consts[index])) {
                        duplicate = true;
                        break;
                    }
                }
                if (duplicate) continue;
                kept.push_back(index);
            }
            const auto is_imported = [&](std::uint32_t index) {
                const std::uint32_t tag = program_.consts[index].tag;
                return tag != 0 &&
                       (symbols_.imported_tags.find(tag) !=
                            symbols_.imported_tags.end() ||
                        tag_in_module_record_space(tag));
            };
            if (kept.size() > 1) {
                std::vector<std::uint32_t> local;
                for (const std::uint32_t index : kept) {
                    if (!is_imported(index)) local.push_back(index);
                }
                if (!local.empty()) {
                    kept = std::move(local);
                } else {
                    std::uint32_t target_module = UINT32_MAX;
                    bool all_module_known = true;
                    for (const std::uint32_t index : kept) {
                        const std::uint32_t module =
                            symbols_.module_index_for_tag(
                                program_.consts[index].tag);
                        if (module == UINT32_MAX) {
                            all_module_known = false;
                            break;
                        }
                        if (target_module == UINT32_MAX ||
                            module > target_module) {
                            target_module = module;
                        }
                    }
                    if (all_module_known) {
                        std::uint32_t chosen = UINT32_MAX;
                        for (const std::uint32_t index : kept) {
                            if (symbols_.module_index_for_tag(
                                    program_.consts[index].tag) ==
                                target_module) {
                                chosen = index;
                                break;
                            }
                        }
                        if (chosen != UINT32_MAX) kept.assign(1, chosen);
                    }
                }
            }
            for (const std::uint32_t index : kept) {
                Candidate candidate;
                candidate.kind = "常量";
                candidate.name = name;
                candidate.tag = program_.consts[index].tag;
                candidate.owner = "本工程";
                candidates.push_back(std::move(candidate));
            }
        }
        if (apply_candidates(std::move(candidates))) return;
        candidates.clear();

        // 2) 支持库常量 canonical name。规则 A：同一 (lib,index) 可能因
        //    name == eg_name 同时登记到多个名字表，候选按 (lib,index) 去重。
        const auto append_lib_constants = [&](const auto& range) {
            std::unordered_set<std::uint64_t> seen;
            for (auto it = range.first; it != range.second; ++it) {
                const LibConstant& constant =
                    symbols_.lib_constants[it->second];
                const std::uint64_t key =
                    (static_cast<std::uint64_t>(constant.lib) << 32) |
                    constant.index;
                if (!seen.insert(key).second) continue;
                candidates.push_back(lib_const_candidate(constant));
            }
        };
        append_lib_constants(symbols_.lib_const_names.equal_range(name));
        if (apply_candidates(std::move(candidates))) return;
        candidates.clear();

        // 3) 支持库常量 eg_name 回退。
        append_lib_constants(symbols_.lib_const_eg_names.equal_range(name));
        if (apply_candidates(std::move(candidates))) return;

        // B128/H：`#表格常量.不存在的元素`（库类型元素名，含点号）在 ECL
        // 名称连接阶段按命令/子程序调用名未找到报 37，普通 `#不存在` 常量
        // 报 55（2026-12-19 对拍实测）。
        const bool element_form = name.find('.') != std::string::npos;
        if (is_hidden_module_symbol(name)) {
            add_not_found_object(ref, method_index, offset, 55, "常量",
                                 "模块私有常量「" + name + "」不可见");
        } else if (element_form) {
            add_not_found_object(ref, method_index, offset, 37,
                                 "命令／子程序／Dll命令调用",
                                 "本工程常量与支持库常量均无同名目标");
        } else {
            add_not_found_object(ref, method_index, offset, 55, "常量",
                                 "本工程常量与支持库常量均无同名目标");
        }
    }

    void resolve_type(ast::Ref& ref, std::uint32_t method_index,
                      std::uint32_t offset) {
        const std::string name = ref_name(ref);
        std::vector<Candidate> candidates;
        const auto types = symbols_.type_names.find(name);
        if (types != symbols_.type_names.end()) {
            for (const std::uint32_t index : types->second) {
                Candidate candidate;
                candidate.kind = "类型";
                candidate.name = name;
                candidate.tag = program_.types[index].tag;
                candidate.owner = "本工程";
                candidates.push_back(std::move(candidate));
            }
        }
        if (candidates.empty()) {
            add_not_found(ref, method_index, offset, "类型表中无同名类型");
            return;
        }
        if (candidates.size() > 1) {
            if (bind_ambiguity_by_tag(ref, method_index, offset, candidates,
                                      ast::RefKind::Type)) {
                return;
            }
            add_ambiguous(ref, method_index, offset, std::move(candidates));
            return;
        }
        bind_ref(ref, method_index, offset, ast::RefKind::Type, 0,
                 candidates.front().tag);
    }

    void resolve_dll(ast::Ref& ref, std::uint32_t method_index,
                     std::uint32_t offset) {
        const std::string name = ref_name(ref);
        std::vector<Candidate> candidates;
        append_dll_candidates(name, candidates);
        if (candidates.empty()) {
            add_not_found_object(ref, method_index, offset, 37,
                                 "命令／子程序／Dll命令调用",
                                 "DLL 命令表中无同名目标");
            return;
        }
        if (candidates.size() > 1) {
            if (bind_ambiguity_by_tag(ref, method_index, offset, candidates,
                                      ast::RefKind::Dll)) {
                return;
            }
            add_ambiguous(ref, method_index, offset, std::move(candidates));
            return;
        }
        bind_ref(ref, method_index, offset, ast::RefKind::Dll, kLibDll,
                 candidates.front().tag);
    }

    void resolve_subptr(ast::Ref& ref, std::uint32_t method_index,
                        std::uint32_t offset) {
        const std::string name = ref_name(ref);
        std::vector<Candidate> candidates;
        const auto methods = symbols_.method_names.find(name);
        if (methods != symbols_.method_names.end()) {
            for (const std::uint32_t index : methods->second) {
                candidates.push_back(method_candidate(index));
            }
        }
        if (candidates.empty()) {
            add_not_found(ref, method_index, offset, "子程序指针无同名目标");
            return;
        }
        if (candidates.size() > 1) {
            if (bind_ambiguity_by_tag(ref, method_index, offset, candidates,
                                      ast::RefKind::SubPtr)) {
                return;
            }
            add_ambiguous(ref, method_index, offset, std::move(candidates));
            return;
        }
        bind_ref(ref, method_index, offset, ast::RefKind::SubPtr, kLibUser,
                 candidates.front().tag);
    }

    void resolve_window(ast::Ref& ref, std::uint32_t method_index,
                        std::uint32_t offset) {
        const std::string name = ref_name(ref);
        std::vector<Candidate> candidates;
        const auto windows = symbols_.window_names.find(name);
        if (windows != symbols_.window_names.end()) {
            for (const std::uint32_t index : windows->second) {
                Candidate candidate;
                candidate.kind = "窗口";
                candidate.name = name;
                candidate.tag = program_.windows[index].self_tag;
                candidate.owner = "窗口";
                candidates.push_back(std::move(candidate));
            }
        }
        if (candidates.empty()) {
            add_not_found(ref, method_index, offset, "窗口表中无同名窗口");
            return;
        }
        if (candidates.size() > 1) {
            if (bind_ambiguity_by_tag(ref, method_index, offset, candidates,
                                      ast::RefKind::Window)) {
                return;
            }
            add_ambiguous(ref, method_index, offset, std::move(candidates));
            return;
        }
        bind_ref(ref, method_index, offset, ast::RefKind::Window, 0,
                 candidates.front().tag);
    }

    // R14-6：严格 t2e 原 TAG 裁决。每次解析引用前先按“同名 + 种类兼容”
    // 消费该方法的下一源引用条目（见 advance_strict_tag）；只有该引用
    // 按名解析**已经产生歧义**时才真正用它，且要求：
    //   1) 条目种类与本次解析种类兼容（方法/DLL/常量/变量/类型/窗口）；
    //   2) 条目 TAG 是当前歧义候选之一（绝不跨名/跨种类误绑）；
    //   3) 该 TAG 在同类声明中唯一（同 TAG 多声明保持歧义）。
    // 命中则按该候选绑定；否则返回 false，保留原有歧义诊断。
    bool bind_ambiguity_by_tag(ast::Ref& ref, std::uint32_t method_index,
                               std::uint32_t offset,
                               const std::vector<Candidate>& candidates,
                               ast::RefKind expected) {
        if (!options_.trust_tag_refs || candidates.size() < 2) return false;
        StrictTagEntry* entry = current_strict_entry_;
        if (entry == nullptr) return false;
        if (entry->entry.name != ref_name(ref)) return false;
        if (!strict_tag_kind_compatible(entry->entry.kind, expected)) {
            return false;
        }
        const Candidate* match = nullptr;
        for (const Candidate& candidate : candidates) {
            if (candidate.tag != entry->entry.tag) continue;
            if (!strict_tag_candidate_compatible(entry->entry.kind,
                                                 candidate)) {
                continue;
            }
            match = &candidate;
            break;
        }
        if (match == nullptr) return false;
        if (strict_tag_duplicate(entry->entry.kind, entry->entry.tag)) {
            return false;
        }
        switch (entry->entry.kind) {
            case ast::RefKind::Method:
                if (expected == ast::RefKind::SubPtr) {
                    bind_ref(ref, method_index, offset,
                             ast::RefKind::SubPtr, kLibUser, entry->entry.tag);
                } else {
                    bind_ref(ref, method_index, offset, ast::RefKind::Method,
                             kLibUser, entry->entry.tag);
                }
                return true;
            case ast::RefKind::SubPtr:
                bind_ref(ref, method_index, offset, ast::RefKind::SubPtr,
                         kLibUser, entry->entry.tag);
                return true;
            case ast::RefKind::Dll:
                bind_ref(ref, method_index, offset, ast::RefKind::Dll,
                         kLibDll, entry->entry.tag);
                return true;
            case ast::RefKind::Variable:
                bind_ref(ref, method_index, offset, ast::RefKind::Variable, 0,
                         entry->entry.tag);
                return true;
            case ast::RefKind::Type:
                bind_ref(ref, method_index, offset, ast::RefKind::Type, 0,
                         entry->entry.tag);
                return true;
            case ast::RefKind::Window:
                bind_ref(ref, method_index, offset, ast::RefKind::Window, 0,
                         entry->entry.tag);
                return true;
            case ast::RefKind::Constant:
                bind_ref(ref, method_index, offset, ast::RefKind::Constant, 0,
                         entry->entry.tag);
                return true;
            default:
                return false;
        }
    }

    // 消费当前方法体内“下一个同名 + 种类兼容”的源引用条目。调用顺序
    // 与 e2t 的 ast::RecursiveVisitor 先序一致，因此同方法内同名多次
    // 引用按出现顺序拿到各自的源 TAG；非歧义引用也会消费自己的条目，
    // 防止后续同名歧义引用拿到前一次的位置。
    StrictTagEntry* advance_strict_tag(ast::Ref& ref,
                                       std::uint32_t method_index) {
        if (!options_.trust_tag_refs) return nullptr;
        const auto found = strict_tags_.find(method_tag(method_index));
        if (found == strict_tags_.end()) return nullptr;
        ast::RefKind expected = ast::RefKind::Variable;
        switch (ref.kind) {
            case ast::RefKind::Method:
            case ast::RefKind::Module:
                expected = ast::RefKind::Method;
                break;
            case ast::RefKind::SubPtr:
                expected = ast::RefKind::SubPtr;
                break;
            case ast::RefKind::Dll:
                expected = ast::RefKind::Dll;
                break;
            case ast::RefKind::Constant:
                expected = ast::RefKind::Constant;
                break;
            case ast::RefKind::Type:
                expected = ast::RefKind::Type;
                break;
            case ast::RefKind::Window:
                expected = ast::RefKind::Window;
                break;
            case ast::RefKind::Variable:
                expected = ast::RefKind::Variable;
                break;
            default:
                return nullptr;
        }
        const std::string name = ref_name(ref);
        for (StrictTagEntry& entry : found->second) {
            if (entry.used || entry.entry.name != name) continue;
            if (!strict_tag_kind_compatible(entry.entry.kind, expected)) {
                continue;
            }
            entry.used = true;
            return &entry;
        }
        return nullptr;
    }

    static bool strict_tag_kind_compatible(ast::RefKind tag_kind,
                                           ast::RefKind expected) {
        if (tag_kind == expected) return true;
        // `&方法` 与普通方法调用共用“方法”TAG。
        return (expected == ast::RefKind::Method &&
                tag_kind == ast::RefKind::SubPtr) ||
               (expected == ast::RefKind::SubPtr &&
                tag_kind == ast::RefKind::Method);
    }

    static bool strict_tag_candidate_compatible(ast::RefKind tag_kind,
                                                const Candidate& candidate) {
        switch (tag_kind) {
            case ast::RefKind::Method:
            case ast::RefKind::SubPtr:
                return candidate.kind == "子程序";
            case ast::RefKind::Dll:
                return candidate.kind == "DLL命令";
            case ast::RefKind::Variable:
                return candidate.kind == "局部变量" ||
                       candidate.kind == "参数" ||
                       candidate.kind == "程序集成员" ||
                       candidate.kind == "全局变量";
            case ast::RefKind::Type:
                return candidate.kind == "类型";
            case ast::RefKind::Window:
                return candidate.kind == "窗口";
            case ast::RefKind::Constant:
                return candidate.kind == "常量";
            default:
                return false;
        }
    }

    bool strict_tag_duplicate(ast::RefKind kind, std::uint32_t tag) const {
        switch (kind) {
            case ast::RefKind::Method:
            case ast::RefKind::SubPtr:
                return symbols_.tag_is_duplicate(Symbols::kTagMethod, tag);
            case ast::RefKind::Dll:
                return symbols_.tag_is_duplicate(Symbols::kTagDll, tag);
            case ast::RefKind::Variable:
                return symbols_.tag_is_duplicate(Symbols::kTagVar, tag);
            case ast::RefKind::Type:
                return symbols_.tag_is_duplicate(Symbols::kTagType, tag);
            case ast::RefKind::Window:
                return symbols_.tag_is_duplicate(Symbols::kTagWindow, tag);
            case ast::RefKind::Constant:
                return symbols_.tag_is_duplicate(Symbols::kTagConst, tag);
            default:
                return false;
        }
    }

    void resolve_ref(ast::Ref& ref, std::uint32_t method_index,
                     std::uint32_t offset, ast::ExprId receiver,
                     ast::Range call_args = {}) {
        current_strict_entry_ = advance_strict_tag(ref, method_index);
        switch (ref.kind) {
            case ast::RefKind::Variable:
                resolve_variable(ref, method_index, offset);
                break;
            case ast::RefKind::Method:
                resolve_call(ref, method_index, offset, receiver, call_args);
                break;
            case ast::RefKind::Constant:
                resolve_constant(ref, method_index, offset);
                break;
            case ast::RefKind::SubPtr:
                resolve_subptr(ref, method_index, offset);
                break;
            case ast::RefKind::Type:
                resolve_type(ref, method_index, offset);
                break;
            case ast::RefKind::Dll:
                // 文本 parse 期按名把 `对象.GetLastError()` 预绑成模块导入
                // 的同名 DLL 命令时，接收者类型（模块公开类）此时还不可见。
                // 绑定期类型已知：点号调用先按接收者类型重解析为类方法/
                // 成员命令；没有同名成员才保留 DLL（DLL 命令本身是裸调用，
                // 不参与点号语义）。
                if (receiver != 0 &&
                    resolve_prebound_member(ref, method_index, offset,
                                            receiver)) {
                    break;
                }
                resolve_dll(ref, method_index, offset);
                break;
            case ast::RefKind::Member:
                if (receiver != 0) {
                    resolve_member_access(ref, method_index, offset, receiver);
                } else {
                    BindDiagnostic diagnostic = make_diagnostic(
                        kReceiverUnknown, ref, method_index, offset);
                    diagnostic.reason = "成员引用缺少接收者";
                    diagnostic.message =
                        "成员引用缺少接收者，无法静态解析: " + ref_name(ref);
                    add_error(std::move(diagnostic));
                }
                break;
            case ast::RefKind::Window:
                resolve_window(ref, method_index, offset);
                break;
            case ast::RefKind::Module: {
                // 模块方法 Ref 统一映射到本地 Method 符号：先按 TAG（消费者
                // 桩/0x500 回填），再按唯一同名方法；否则保持原诊断。
                if (ref.tag != 0) {
                    const auto found = symbols_.method_by_tag.find(ref.tag);
                    if (found != symbols_.method_by_tag.end()) {
                        bind_ref(ref, method_index, offset,
                                 ast::RefKind::Method, kLibUser, ref.tag);
                        break;
                    }
                }
                const std::string name = ref_name(ref);
                const auto methods = symbols_.method_names.find(name);
                if (!name.empty() && methods != symbols_.method_names.end() &&
                    methods->second.size() == 1) {
                    bind_ref(ref, method_index, offset, ast::RefKind::Method,
                             kLibUser, method_tag(methods->second.front()));
                    break;
                }
                add_not_found(ref, method_index, offset,
                              "模块方法无法解析（TAG/名称均未命中）");
                break;
            }
            case ast::RefKind::Core:
            case ast::RefKind::Lib:
                // 点号调用的按名预绑定：接收者类型可确定时优先按该类型的
                // 成员（跨类型同名命令消歧）。
                if (receiver != 0 &&
                    resolve_prebound_member(ref, method_index, offset,
                                            receiver)) {
                    break;
                }
                bind_ref(ref, method_index, offset,
                         ref.kind == ast::RefKind::Core ? ast::RefKind::Core
                                                        : ast::RefKind::Lib,
                         ref.lib, ref.tag);
                break;
            case ast::RefKind::LibConst:
            case ast::RefKind::TypeEnum:
                bind_ref(ref, method_index, offset, ref.kind, ref.lib, ref.tag);
                break;
        }
    }

    // ---------- 共享 AST 访问器回调 ----------
    // kids/kids2/kids3 的 kind 解释集中在 ast::RecursiveVisitor；这里只做
    // 绑定所需的节点副作用。enter 在子节点前、leave 在子节点后，顺序与
    // 迁移前的手写 walker 相同。

    void enter_expr(ast::ExprId expr_id, const ast::Expr& expr) override {
        switch (expr.kind) {
            case ast::ExprKind::Literal: {
                const auto kind = static_cast<ast::LitKind>(expr.lit_kind);
                if (kind == ast::LitKind::Const ||
                    kind == ast::LitKind::SubPtr ||
                    kind == ast::LitKind::LibConst ||
                    kind == ast::LitKind::TypeEnum) {
                    ast::Ref* ref = nullptr;
                    if (expr.ref != 0 && expr.ref <= program_.arena.refs.size()) {
                        ref = &program_.arena.refs[expr.ref - 1];
                    }
                    if (ref != nullptr && ref->bound == 0 &&
                        mark_ref(expr.ref)) {
                        // `&x.成员` 的 `1E <tag>` 字面量链基：只报 ECL 19。
                        if (kind == ast::LitKind::SubPtr &&
                            subptr_dot_bases_.count(expr.ref) != 0) {
                            break;
                        }
                        current_loc_ = expr.loc;
                        if (kind == ast::LitKind::Const) {
                            // B128/E：`#类型.元素` 库类型元素常量（TextCode
                            // 展开残留）改写为 0x23 TypeEnum 字面量。
                            ast::Expr* writable =
                                ast::expr_at(program_, expr_id);
                            if (writable != nullptr &&
                                try_bind_library_element_constant(
                                    *ref, expr.ref, *writable,
                                    current_method_index_, expr.offset)) {
                                break;
                            }
                            resolve_ref(*ref, current_method_index_, expr.offset,
                                        0);
                        } else if (kind == ast::LitKind::LibConst ||
                                   kind == ast::LitKind::TypeEnum) {
                            bind_ref(*ref, current_method_index_, expr.offset,
                                     ref->kind, ref->lib, ref->tag);
                        } else {
                            resolve_ref(*ref, current_method_index_, expr.offset,
                                        0);
                        }
                    }
                }
                break;
            }
            case ast::ExprKind::RefExpr: {
                ast::Ref* ref = nullptr;
                if (expr.ref != 0 && expr.ref <= program_.arena.refs.size()) {
                    ref = &program_.arena.refs[expr.ref - 1];
                }
                if (ref != nullptr && ref->bound == 0 && mark_ref(expr.ref)) {
                    // `&x.成员`：只报 ECL 19（report_subptr_dot_forms），
                    // 不再把 `x` 当作（找不到的）子程序名报 30/34/37。
                    if (subptr_dot_bases_.count(expr.ref) != 0) break;
                    current_loc_ = expr.loc;
                    // B128/E：`#类型.元素`（TextCode 展开的 RefExpr 形态）
                    // 改写为 0x23 TypeEnum 字面量，避免误报 ECL_37。
                    if (ref->kind == ast::RefKind::Constant) {
                        ast::Expr* writable = ast::expr_at(program_, expr_id);
                        if (writable != nullptr &&
                            try_bind_library_element_constant(
                                *ref, expr.ref, *writable,
                                current_method_index_, expr.offset)) {
                            break;
                        }
                    }
                    resolve_ref(*ref, current_method_index_, expr.offset, 0);
                }
                break;
            }
            case ast::ExprKind::Binary:
            case ast::ExprKind::Unary: {
                if (expr.ref != 0 && expr.ref <= program_.arena.refs.size()) {
                    ast::Ref& ref = program_.arena.refs[expr.ref - 1];
                    if (ref.bound == 0 && mark_ref(expr.ref)) {
                        bind_ref(ref, current_method_index_, expr.offset,
                                 ast::RefKind::Core, 0, ref.tag);
                    }
                }
                break;
            }
            default:
                break;
        }
    }

    void leave_expr(ast::ExprId expr_id, const ast::Expr& expr) override {
        switch (expr.kind) {
            case ast::ExprKind::Member: {
                // `&x.成员`（含 `&x.m.n` 链）：点号处于错误位置，ECL 只报
                // 19；整条链跳过绑定，避免接收者未知/找不到成员。
                if (expr.expr_a != 0 && subptr_dot_chain(expr.expr_a)) break;
                ast::Ref* ref = nullptr;
                if (expr.ref != 0 && expr.ref <= program_.arena.refs.size()) {
                    ref = &program_.arena.refs[expr.ref - 1];
                }
                if (ref != nullptr && ref->bound == 0 && mark_ref(expr.ref)) {
                    current_loc_ = expr.loc;
                    resolve_ref(*ref, current_method_index_, expr.offset,
                                expr.expr_a);
                }
                // 文本通路 prebind 已绑定的控件属性（`按钮1.字体`）不会走
                // resolve_member_access；这里按 libmeta 属性表补登记值类型，
                // 供外层 `.字体.字体大小` 的接收者类型查询。只在接收者是
                // 控件 TAG（0x16/0x26）时做，避免为每个成员表达式多算一次
                // 类型（`.e` 的 39 已携带接收者类型码）。
                bool control_base = false;
                if (expr.expr_a != 0) {
                    const ast::Expr* base = ast::expr_at(program_, expr.expr_a);
                    if (base != nullptr &&
                        (base->kind == ast::ExprKind::RefExpr ||
                         base->kind == ast::ExprKind::Member)) {
                        const ast::Ref* base_ref =
                            ast::ref_at(program_, base->ref);
                        if (base_ref != nullptr) {
                            const std::uint8_t space =
                                static_cast<std::uint8_t>(base_ref->tag >> 24);
                            control_base = space == 0x16u || space == 0x26u;
                        }
                    }
                }
                // 39 的 u32 接收者类型码：txt AST 没有字节布局，绑定时补。
                if (expr.u32a == 0 || (ref != nullptr && ref->bound != 0 &&
                                       control_base)) {
                    const TypeInfo type =
                        expr_type(expr.expr_a, 0, current_method_index_);
                    if (type.known) {
                        if (expr.u32a == 0) {
                            program_.arena.exprs[expr_id - 1].u32a = type.code;
                        }
                        if (ref != nullptr && ref->bound != 0) {
                            remember_member_value_type(
                                type.code, ref->tag,
                                member_value_type_from_meta(type.code,
                                                            ref->tag));
                        }
                    }
                }
                // `.e`/prebind 已绑定成员（base 为变量/参数等，非控件）：
                // 39 已带接收者类型码，直接按 libmeta 属性/元素表补登记
                // 值类型，供外层链式成员（`.字体.字体大小`）查询。
                if (ref != nullptr && ref->bound != 0 && expr.u32a != 0 &&
                    is_member_receiver_type_code(expr.u32a)) {
                    remember_member_value_type(
                        expr.u32a, ref->tag,
                        member_value_type_from_meta(expr.u32a, ref->tag));
                }
                // `f().字段` / `a.b.方法().字段`：用户方法调用结果直接取
                // 数据成员。ECL 把内层调用提升为**值上下文**隐式链，占位
                // 链基 source=0x1D（`1D 38 0500FFFE 3A 21 … 39 … 37`）；
                // 带显式接收者时接收者留在实参表首位（裸 38 链，无 36）。
                // 官方 1.e 的 `测试` seg5 实测（2026-11-27）。库命令/核心
                // 命令结果作基仍不提升（未取证）。
                if (expr.expr_a != 0 &&
                    should_promote_self_chain(expr.expr_a, true)) {
                    queue_chain_promotion(expr.expr_a, 0x1D, true);
                }
                break;
            }
            case ast::ExprKind::CallExpr: {
                const ast::NodeExtra* extra =
                    ast::extra_at(program_, expr.extra);
                // `&x.方法()`：接收者链基是 `&` 的 SubPtr 引用，ECL 只报
                // 19；跳过被调/接收者的名称连接诊断。
                if (subptr_dot_chain(call_receiver(expr, extra))) break;
                ast::Ref* ref = nullptr;
                if (expr.ref != 0 && expr.ref <= program_.arena.refs.size()) {
                    ref = &program_.arena.refs[expr.ref - 1];
                }
                // 平坦成员命令改绑（CallExpr 形态，如 `.判断开始
                // (打开 (参_记录集, ...))`）。prebind 的 Core/Lib 引用
                // bound=0，且 resolve_ref 对无接收者的 Core/Lib 只做
                // bind_ref，不再走选命令逻辑，所以必须在这里先改绑。
                if (ref != nullptr && ref->bound == 0 &&
                    expr.kids.count > 0 &&
                    call_receiver(expr, extra) == 0 &&
                    (ref->kind == ast::RefKind::Core ||
                     ref->kind == ast::RefKind::Lib)) {
                    try_rebind_flat_member_command(*ref, expr.kids,
                                                   current_method_index_);
                }
                if (ref != nullptr && ref->bound == 0 && mark_ref(expr.ref)) {
                    current_loc_ = expr.loc;
                    resolve_ref(*ref, current_method_index_, expr.offset,
                                call_receiver(expr, extra), expr.kids);
                }
                // `f()`/`a.b()` 作接收者：用户方法结果按 ECL 隐式 self 链
                // 形态提升（延后到遍历结束再改 AST）。edge.e 官方字节实测
                // （docs/reference/t2e-free-sub-chain.md 追加 5）：带显式接收
                // 者的调用再作接收者同样提升，占位链基为**裸 38**。
                const ast::CallKind kind = call_kind_of(extra);
                if ((kind == ast::CallKind::ReceiverExpr ||
                     kind == ast::CallKind::ReceiverStmt) &&
                    expr.expr_a != 0 &&
                    should_promote_self_chain(expr.expr_a, true)) {
                    queue_chain_promotion(expr.expr_a, 0x38, true);
                }
                break;
            }
            default:
                break;
        }
    }

    // W13c：伪装代码（无 TAG 文本行 / RawStmt）在严格编译中是硬错误。
    // t2e 容错（options.tolerant）不在这里报，parse_txt 已给出 warning。
    void report_disguised_code(const ast::Stmt& stmt) {
        const bool text_code = stmt.kind == ast::StmtKind::TextCode;
        BindDiagnostic diagnostic;
        diagnostic.code = kDisguisedCode;
        diagnostic.name = text_code ? text_of(program_, stmt.text)
                                    : std::string("<RawStmt>");
        diagnostic.message =
            std::string("伪装代码：") +
            (text_code ? "无 TAG 文本行" : "无法解析的语句（RawStmt）") +
            "，严格编译拒绝";
        diagnostic.file = stmt.loc.file_id != 0
                              ? text_of(program_, stmt.loc.file_id)
                              : options_.source_name;
        diagnostic.line = stmt.loc.line;
        diagnostic.column = stmt.loc.column;
        diagnostic.code_offset = stmt.offset;
        add_error(std::move(diagnostic));
    }

    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        // 0x20 注释/调试文本行：ECL 不编译、不产生指令，不是伪装代码。
        if (stmt.kind == ast::StmtKind::TextCode &&
            ast::text_code_flags(program_, stmt) == 0x0020u) {
            return;
        }
        if (stmt.kind == ast::StmtKind::TextCode ||
            stmt.kind == ast::StmtKind::RawStmt) {
            // 导入模块方法体来自第三方预编译 `.ec`：解析器未覆盖的字节码
            // 会留下 TextCode/RawStmt，这不是消费者源码错误。只统计，交给
            // 导入阶段汇总 warning；`.e` 路径的导入方法排除口径与此一致。
            if (imported_method_tags_.find(method_tag(current_method_index_)) !=
                imported_method_tags_.end()) {
                ++result_.stats.imported_parse_gaps;
            } else if (!options_.tolerant) {
                report_disguised_code(stmt);
            }
            return;
        }
        if (stmt.kind != ast::StmtKind::Break &&
            stmt.kind != ast::StmtKind::Continue) {
            return;
        }
        if (stmt.ref != 0 && stmt.ref <= program_.arena.refs.size()) {
            ast::Ref& ref = program_.arena.refs[stmt.ref - 1];
            if (ref.bound == 0 && mark_ref(stmt.ref)) {
                bind_ref(ref, current_method_index_, stmt.offset,
                         ast::RefKind::Core, 0, ref.tag);
            }
        }
    }

    void leave_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        if (stmt.kind != ast::StmtKind::CallStmt) return;
        const ast::NodeExtra* extra = ast::extra_at(program_, stmt.extra);
        // `&x.方法()` 作为语句：同样只报 ECL 19。
        if (subptr_dot_chain(call_receiver(stmt, extra))) return;
        ast::Ref* ref = nullptr;
        if (stmt.ref != 0 && stmt.ref <= program_.arena.refs.size()) {
            ref = &program_.arena.refs[stmt.ref - 1];
        }
        // 文本通路 prebind 已把平坦调用 `命令 (接收者, ...)` 按名绑到同名
        // 非成员库命令（`打开` → krnln#340）。首实参静态类型明确属于同名
        // 成员命令的所属类型时，改绑成员命令；codegen 会提升首实参为
        // 接收者。ECL 原始 `.e` 证据：`打开 (参_记录集, SQL, #SQL语句)`
        // 绑定 eDB#14（记录集成员命令）。
        if (ref != nullptr && ref->bound == 0 && stmt.kids.count > 0 &&
            call_receiver(stmt, extra) == 0 &&
            (ref->kind == ast::RefKind::Core ||
             ref->kind == ast::RefKind::Lib)) {
            try_rebind_flat_member_command(*ref, stmt.kids,
                                           current_method_index_);
        }
        if (ref != nullptr && ref->bound == 0 && mark_ref(stmt.ref)) {
            current_loc_ = stmt.loc;
            resolve_ref(*ref, current_method_index_, stmt.offset,
                        call_receiver(stmt, extra), stmt.kids);
        }
        const ast::CallKind kind = call_kind_of(extra);
        if ((kind == ast::CallKind::ReceiverExpr ||
             kind == ast::CallKind::ReceiverStmt) &&
            stmt.expr_a != 0 &&
            should_promote_self_chain(stmt.expr_a, true)) {
            queue_chain_promotion(stmt.expr_a, 0x38, true);
        }
    }
};
// ---------- 0x500 符号名回绑（W50k） ----------


// 名字 → (唯一 TAG, 候选数)。候选数 >1 视为歧义，不参与回绑。
using SymbolNameMap =
    std::unordered_map<ast::StringId, std::pair<std::uint32_t, std::uint32_t>>;

void add_symbol_name(SymbolNameMap& map, ast::StringId name,
                     std::uint32_t tag) {
    if (name == 0 || tag == 0) return;
    const auto inserted = map.emplace(name, std::make_pair(tag, 1u));
    if (!inserted.second) inserted.first->second.second = 2u;
}

bool symbol_rebind_debug_enabled() {
    static const bool enabled =
        std::getenv("ECXX_DEBUG_MODULE_TYPES") != nullptr;
    return enabled;
}

// 旧符号确定性迁移（成员/常量按名重绑定）开关。默认开启；
// ECXX_SYMBOL_REBIND=0 回退到“旧 TAG 原样进入 codegen 并保留诊断”。
bool symbol_migration_enabled() {
    static const bool enabled = [] {
        const char* raw = std::getenv("ECXX_SYMBOL_REBIND");
        return raw == nullptr || raw[0] == '\0' ||
               std::strcmp(raw, "0") != 0;
    }();
    return enabled;
}

// 0x500 别名链解析：起点必须是别名（不是已声明类型），链上第一个已声明
// 类型即目标。环/超深/缺失一律返回 0（不猜）。
std::uint32_t resolve_declared_alias(
    const std::unordered_map<std::uint32_t, std::uint32_t>& alias_target,
    const std::unordered_map<std::uint32_t, std::size_t>& declared_types,
    std::uint32_t code) {
    std::uint32_t current = code & ~0x20000000u;
    for (int depth = 0; depth < 16 && current != 0; ++depth) {
        const auto alias = alias_target.find(current);
        if (alias == alias_target.end()) return 0;
        current = alias->second & ~0x20000000u;
        if (current == 0 || current == code) return 0;
        if (declared_types.find(current) != declared_types.end()) {
            return current;
        }
    }
    return 0;
}

const std::pair<std::uint32_t, std::uint32_t>* find_symbol_name(
    const SymbolNameMap& map, ast::StringId name) {
    if (name == 0) return nullptr;
    const auto found = map.find(name);
    return found == map.end() ? nullptr : &found->second;
}

SymbolNameMap build_var_name_map(const ast::Program& program,
                                 ast::Range range) {
    SymbolNameMap map;
    if (range.count == 0) return map;
    if (range.begin > program.vars.size() ||
        range.count > program.vars.size() - range.begin) {
        return map;
    }
    map.reserve(range.count * 2 + 1);
    for (std::uint32_t i = 0; i < range.count; ++i) {
        const ast::VarDecl& var = program.vars[range.begin + i];
        add_symbol_name(map, var.name, var.tag);
    }
    return map;
}

// 变量引用回绑：只处理 parse_e 标记为 symbol_named 的未声明 TAG。
class VariableSymbolRebinder : public ast::RecursiveVisitor {
public:
    VariableSymbolRebinder(ast::Program& program,
                           const std::unordered_set<std::uint32_t>& declared,
                           const SymbolNameMap& globals,
                           SymbolNameRebindStats& stats)
        : ast::RecursiveVisitor(program),
          program_(program),
          declared_(declared),
          globals_(globals),
          stats_(stats) {}

    // 每个方法调用一次：方法作用域（参数/局部）与所属程序集成员。
    void set_scope(SymbolNameMap locals, const SymbolNameMap& members) {
        locals_ = std::move(locals);
        members_ = &members;
    }

    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        rewrite(stmt.ref);
    }
    void enter_expr(ast::ExprId, const ast::Expr& expr) override {
        rewrite(expr.ref);
    }

    // R15-5/S1：本次遍历是否出现任何 `symbol_named` 引用。模块克隆体在
    // 导入时已清 symbol_named，不可能被按名回绑命中；调用方据此把后续
    // 模块方法回绑（3 轮全方法扫描）门控到真正含按名引用的方法。
    bool saw_symbol_named() const noexcept { return saw_symbol_named_; }
    void clear_scan() noexcept { saw_symbol_named_ = false; }

private:
    void rewrite(ast::RefId id) {
        if (id == 0 || id > program_.arena.refs.size()) return;
        ast::Ref& ref = program_.arena.refs[id - 1];
        if (ref.symbol_named) saw_symbol_named_ = true;
        if (ref.kind != ast::RefKind::Variable || !ref.symbol_named) return;
        if (ref.tag == 0 || declared_.find(ref.tag) != declared_.end()) return;
        if (ref.name == 0) return;
        const SymbolNameMap* maps[3] = {&locals_, members_, &globals_};
        const std::pair<std::uint32_t, std::uint32_t>* level = nullptr;
        for (const SymbolNameMap* map : maps) {
            if (map == nullptr) continue;
            level = find_symbol_name(*map, ref.name);
            if (level != nullptr) break;
        }
        if (level == nullptr) return;  // 名称连接失败不在本 pass 处理
        if (level->second != 1) {
            ++stats_.ambiguous_variable_refs;
            if (stats_.warnings.size() < 32) {
                stats_.warnings.push_back(
                    "0x500 符号名变量回绑歧义：\"" +
                    text_of(program_, ref.name) + "\" (" +
                    hex_tag(ref.tag) + " 有 " +
                    std::to_string(level->second) + " 个同名候选)");
            }
            return;
        }
        if (symbol_rebind_debug_enabled()) {
            std::fprintf(stderr,
                         "debug-symbol-rebind-var: old=0x%08X new=0x%08X "
                         "name=\"%s\"\n",
                         ref.tag, level->first,
                         text_of(program_, ref.name).c_str());
        }
        ref.tag = level->first;
        ++stats_.variable_refs;
    }

    ast::Program& program_;
    const std::unordered_set<std::uint32_t>& declared_;
    SymbolNameMap locals_;
    const SymbolNameMap* members_ = nullptr;
    const SymbolNameMap& globals_;
    SymbolNameRebindStats& stats_;
    bool saw_symbol_named_ = false;
};

// 19B 声明桩检测（与 bind/module_import.cpp 的 method_has_implementation
// 同口径）：parse_e 把声明桩解析成 Block 包一个 Empty，六段固定。
// 回绑阶段据此拒绝“按名命中但目标无实现体”，避免 codegen 静默发空调用。
bool method_has_implementation(const ast::Program& program,
                               const ast::Method& method) {
    const ast::Stmt* body = ast::stmt_at(program, method.body);
    if (body == nullptr || body->kind != ast::StmtKind::Block) return false;
    const bool declaration_stub =
        method.extra.code_len == 19 && method.extra.seg0.count <= 1 &&
        method.extra.seg1.count == 0 && method.extra.seg2.count == 0 &&
        method.extra.seg3.count == 0 && method.extra.seg4.count == 0;
    return !declaration_stub;
}

// 模块方法回绑：RefKind::Module + 0x500 名字 → 声明桩 Method。
class ModuleSymbolRebinder : public ast::RecursiveVisitor {
public:
    ModuleSymbolRebinder(
        ast::Program& program,
        const std::unordered_map<std::uint32_t, std::uint32_t>& var_type,
        const std::unordered_map<std::uint32_t, std::uint32_t>& alias_target,
        const std::unordered_map<ast::StringId, std::vector<std::uint32_t>>&
            methods_by_name,
        const std::unordered_map<std::uint32_t, std::uint32_t>& method_ret,
        const std::unordered_map<std::uint32_t, std::uint32_t>& class_base,
        SymbolNameRebindStats& stats, bool allow_module_stub_rebind = false,
        const std::unordered_set<std::uint32_t>* imported_method_tags = nullptr,
        bool module_project = false)
        : ast::RecursiveVisitor(program),
          program_(program),
          var_type_(var_type),
          alias_target_(alias_target),
          methods_by_name_(methods_by_name),
          method_ret_by_tag_(method_ret),
          class_base_(class_base),
          allow_module_stub_rebind_(allow_module_stub_rebind),
          imported_method_tags_(imported_method_tags),
          module_project_(module_project),
          stats_(stats) {
        for (const ast::Assembly& assembly : program.assemblies) {
            const std::string name = text_of(program, assembly.name);
            if (is_hidden_internal_name(name) ||
                name == kHiddenTempModuleName) {
                hidden_owner_tags_.insert(assembly.tag);
            }
        }
    }

    // 当前遍历的方法 owner（平坦调用的“本类继承链/同类优先”依据）。
    void set_current_owner(std::uint32_t owner) { current_owner_ = owner; }

    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        if (stmt.kind == ast::StmtKind::CallStmt) {
            rewrite(stmt.ref, stmt.kids, stmt.expr_a, stmt.extra);
            return;
        }
        // `&方法` 也可能挂在语句自身的引用上（非调用语句）。
        if (stmt.ref != 0) rewrite_subptr(stmt.ref);
    }
    void enter_expr(ast::ExprId, const ast::Expr& expr) override {
        if (expr.kind == ast::ExprKind::CallExpr) {
            rewrite(expr.ref, expr.kids, expr.expr_a, expr.extra);
            return;
        }
        // SubPtr 旧 TAG：`1E <tag>` → Literal(LitKind::SubPtr)；
        // 也可能以 RefExpr（kind=SubPtr）出现。
        if (expr.kind == ast::ExprKind::Literal &&
            expr.lit_kind ==
                static_cast<std::uint8_t>(ast::LitKind::SubPtr)) {
            rewrite_subptr(expr.ref);
            return;
        }
        if (expr.kind == ast::ExprKind::RefExpr) {
            rewrite_subptr(expr.ref);
        }
    }

private:
    struct CallShape {
        ast::ExprId receiver = 0;
        std::uint32_t args = 0;
    };

    // 沿 0x41/0x49 别名链解析到最终类型码（深度上限 16，环即停）。
    std::uint32_t resolve_alias(std::uint32_t code) const {
        std::uint32_t current = code & ~0x20000000u;
        for (int depth = 0; depth < 16 && current != 0; ++depth) {
            const auto found = alias_target_.find(current);
            if (found == alias_target_.end()) return current;
            const std::uint32_t next = found->second & ~0x20000000u;
            if (next == 0 || next == current) return current;
            current = next;
        }
        return current;
    }

    bool is_placeholder(ast::ExprId id) const {
        const ast::Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr || expr->kind != ast::ExprKind::RefExpr) {
            return false;
        }
        const ast::Ref* ref = ast::ref_at(program_, expr->ref);
        return ref != nullptr && ref->tag == 0x0500FFFEu;
    }

    // 调用的接收者与实参数：接收者形态 kids[0] 也是接收者（需剔除）；
    // 链式成员/下标调用（3A 21）在 expr_a 为占位或 0 时接收者在 kids[0]。
    CallShape call_shape(const ast::Range& kids, ast::ExprId expr_a,
                         std::uint32_t extra_index) const {
        ast::CallKind kind = ast::CallKind::None;
        if (const ast::NodeExtra* extra =
                ast::extra_at(program_, extra_index)) {
            kind = static_cast<ast::CallKind>(extra->call_kind);
        }
        const bool chain = kind == ast::CallKind::ChainMember ||
                           kind == ast::CallKind::ChainIndex;
        CallShape shape;
        shape.receiver = expr_a;
        if (is_placeholder(expr_a) || (expr_a == 0 && chain)) {
            shape.receiver = 0;
            if (kids.count != 0 &&
                kids.begin < program_.arena.expr_children.size()) {
                shape.receiver = program_.arena.expr_children[kids.begin];
            }
        }
        // 点号调用的接收者是复合表达式（`a.m().n(...)` / `arr[i].m()`）：
        // parse_e 不写 expr_a，而是把接收者留在 kids[0] 且 call_kind 为
        // Expr/Stmt（与 module_import.cpp 的 collect_external_calls 同口径）。
        // 这里必须把它算作接收者并从实参数中剔除，否则链式调用的接收者
        // 会被误当成第一个实参，导致“实参 N，形参 M”的假不匹配。
        if (shape.receiver == 0 && !chain && kind != ast::CallKind::None &&
            kids.count != 0 && kids.begin < program_.arena.expr_children.size()) {
            const ast::NodeExtra* extra = ast::extra_at(program_, extra_index);
            const bool dot =
                extra != nullptr &&
                static_cast<ast::MemberStyle>(extra->member_style) ==
                    ast::MemberStyle::Dot;
            const ast::Expr* first = ast::expr_at(
                program_, program_.arena.expr_children[kids.begin]);
            if (dot && first != nullptr &&
                (first->kind == ast::ExprKind::CallExpr ||
                 first->kind == ast::ExprKind::Member ||
                 first->kind == ast::ExprKind::Index)) {
                shape.receiver = program_.arena.expr_children[kids.begin];
            }
        }
        shape.args = kids.count;
        if (shape.receiver != 0 && shape.args != 0 &&
            kids.begin < program_.arena.expr_children.size() &&
            program_.arena.expr_children[kids.begin] == shape.receiver) {
            --shape.args;
        }
        return shape;
    }

    // 接收者表达式的静态声明类型码（沿别名链解析）：
    //   RefExpr Variable → 变量类型；Member → 声明 owner 类型 u32a；
    //   Index → 基表达式的元素类型；CallExpr Method → 目标方法 ret_type；
    //   CallExpr Module（本 pass 尚未绑定）→ 0。
    std::uint32_t expr_type_code(ast::ExprId id, int depth) const {
        if (id == 0 || depth > 16) return 0;
        const ast::Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr) return 0;
        switch (expr->kind) {
            case ast::ExprKind::RefExpr: {
                const ast::Ref* ref = ast::ref_at(program_, expr->ref);
                if (ref == nullptr ||
                    ref->kind != ast::RefKind::Variable) {
                    return 0;
                }
                const auto found = var_type_.find(ref->tag);
                if (found == var_type_.end()) return 0;
                return resolve_alias(found->second);
            }
            case ast::ExprKind::Member:
                return resolve_alias(expr->u32a);
            case ast::ExprKind::Index:
                return expr_type_code(expr->expr_a, depth + 1);
            case ast::ExprKind::CallExpr: {
                const ast::Ref* ref = ast::ref_at(program_, expr->ref);
                if (ref == nullptr || ref->kind != ast::RefKind::Method) {
                    return 0;
                }
                const auto found = method_ret_by_tag_.find(ref->tag);
                if (found == method_ret_by_tag_.end()) return 0;
                return resolve_alias(found->second);
            }
            default:
                return 0;
        }
    }

    // 实参个数与形参表相容：可空/可省略参数（flags bit2）可缺省。
    // 参数区间不可读时不做拒绝（宁可不绑也不误判）。
    bool signature_matches(const ast::Method& method,
                           std::uint32_t args) const {
        if (method.params.begin > program_.vars.size() ||
            method.params.count >
                program_.vars.size() - method.params.begin) {
            return true;
        }
        std::uint32_t required = 0;
        for (std::uint32_t i = 0; i < method.params.count; ++i) {
            const ast::VarDecl& param =
                program_.vars[method.params.begin + i];
            if ((param.flags & 4u) == 0) ++required;
        }
        return args >= required && args <= method.params.count;
    }

    static bool is_class_assembly_tag(std::uint32_t tag) {
        return (tag >> 24) == 0x49u;
    }

    bool owner_in_current_chain(std::uint32_t owner) const {
        if (owner == 0 || current_owner_ == 0) return false;
        std::uint32_t current = current_owner_;
        for (int depth = 0; depth < 64 && current != 0 &&
                            current != 0xFFFFFFFFu;
             ++depth) {
            if (current == owner) return true;
            const auto found = class_base_.find(current);
            if (found == class_base_.end()) break;
            current = found->second;
        }
        return false;
    }

    // 与 Binder::method_is_module_imported 同口径：模块导入方法 TAG 集 /
    // 0x0C 记录区间 / 隐藏内部程序集名。用于裸名（平坦）调用本地优先。
    bool method_is_module_imported(std::uint32_t index) const {
        if (module_project_) return false;
        if (index >= program_.methods.size()) return false;
        const ast::Method& method = program_.methods[index];
        if (method.tag != 0 &&
            ((imported_method_tags_ != nullptr &&
              imported_method_tags_->count(method.tag) != 0) ||
             tag_in_module_record_space(method.tag))) {
            return true;
        }
        return method.owner != 0 &&
               hidden_owner_tags_.count(method.owner) != 0;
    }

    // 平坦（无接收者）调用的候选过滤，与 Binder 裸名名称连接口径对齐：
    //   1. 存在非无关类候选时丢弃不属于当前继承链的 0x49 类方法
    //      （全部是无关类方法时保留，由后续诊断报无接收者类方法）；
    //   2. 当前 owner 有同名候选时优先同 owner；
    //   3. 剩余候选无类方法时本地方法优先于模块导入方法。
    std::vector<std::uint32_t> filter_flat_candidates(
        const std::vector<std::uint32_t>& raw) const {
        std::vector<std::uint32_t> out;
        out.reserve(raw.size());
        bool has_non_foreign_class = false;
        for (const std::uint32_t index : raw) {
            if (index >= program_.methods.size()) continue;
            const std::uint32_t owner = program_.methods[index].owner;
            if (!is_class_assembly_tag(owner) ||
                owner_in_current_chain(owner)) {
                has_non_foreign_class = true;
                break;
            }
        }
        for (const std::uint32_t index : raw) {
            if (index >= program_.methods.size()) continue;
            const std::uint32_t owner = program_.methods[index].owner;
            if (has_non_foreign_class && is_class_assembly_tag(owner) &&
                !owner_in_current_chain(owner)) {
                continue;
            }
            out.push_back(index);
        }
        if (current_owner_ != 0) {
            std::vector<std::uint32_t> same_owner;
            for (const std::uint32_t index : out) {
                if (program_.methods[index].owner == current_owner_) {
                    same_owner.push_back(index);
                }
            }
            if (!same_owner.empty()) out = std::move(same_owner);
        }
        if (out.size() > 1) {
            bool has_class_candidate = false;
            for (const std::uint32_t index : out) {
                if (is_class_assembly_tag(program_.methods[index].owner)) {
                    has_class_candidate = true;
                    break;
                }
            }
            if (!has_class_candidate) {
                std::vector<std::uint32_t> local;
                local.reserve(out.size());
                for (const std::uint32_t index : out) {
                    if (!method_is_module_imported(index)) {
                        local.push_back(index);
                    }
                }
                if (!local.empty()) out = std::move(local);
            }
        }
        return out;
    }

    // SubPtr（`&方法`）旧 TAG 按名回绑：kind 必须保持 SubPtr（codegen
    // 据此生成方法地址，不能变成普通调用），`bound` 也保持 1。只有目标
    // 唯一且有实现体时才改写；多实现/无实现保持旧 TAG + 诊断，绝不猜。
    void rewrite_subptr(ast::RefId id) {
        if (id == 0 || id > program_.arena.refs.size()) return;
        ast::Ref &ref = program_.arena.refs[id - 1];
        if (ref.kind != ast::RefKind::SubPtr || !ref.symbol_named) return;
        if (ref.name == 0) return;
        const auto found = methods_by_name_.find(ref.name);
        if (found == methods_by_name_.end()) {
            if (first_report(id)) ++stats_.unresolved_module_refs;
            return;
        }
        const ast::Method* unique = nullptr;
        std::size_t hits = 0;
        std::size_t impl_hits = 0;
        for (const std::uint32_t index : found->second) {
            if (index >= program_.methods.size()) continue;
            const ast::Method& method = program_.methods[index];
            ++hits;
            if (!method_has_implementation(program_, method)) continue;
            unique = &method;
            ++impl_hits;
            if (impl_hits > 1) break;
        }
        if (impl_hits == 1 && unique != nullptr) {
            if (ref.tag == unique->tag) return;
            if (symbol_rebind_debug_enabled()) {
                std::fprintf(stderr,
                             "debug-symbol-rebind-subptr: old=0x%08X "
                             "new=0x%08X name=\"%s\"\n",
                             ref.tag, unique->tag,
                             text_of(program_, ref.name).c_str());
            }
            ref.tag = unique->tag;  // kind 保持 SubPtr，bound 保持原值。
            ++stats_.module_method_refs;
            return;
        }
        if (impl_hits > 1) {
            if (first_report(id)) {
                ++stats_.ambiguous_module_refs;
                if (stats_.warnings.size() < 32) {
                    stats_.warnings.push_back(
                        "0x500 符号名方法地址回绑歧义：\"" +
                        text_of(program_, ref.name) + "\" (" +
                        hex_tag(ref.tag) + " 有 " + std::to_string(hits) +
                        " 个同名候选，含 " + std::to_string(impl_hits) +
                        " 个实现体)");
                }
            }
            return;
        }
        // impl_hits == 0：所有候选都是 19B 声明桩，不能绑定。
        if (first_report(id)) {
            ++stats_.unimplemented_module_refs;
            if (stats_.warnings.size() < 32) {
                stats_.warnings.push_back(
                    "0x500 符号名方法地址无实现体：\"" +
                    text_of(program_, ref.name) + "\" (" +
                    hex_tag(ref.tag) + " 有 " + std::to_string(hits) +
                    " 个同名声明桩)");
            }
        }
    }

    void rewrite(ast::RefId id, const ast::Range& kids, ast::ExprId expr_a,
                 std::uint32_t extra_index) {
        if (id == 0 || id > program_.arena.refs.size()) return;
        ast::Ref& ref = program_.arena.refs[id - 1];
        if (ref.kind != ast::RefKind::Module || !ref.symbol_named) return;
        if (ref.name == 0) return;
        const auto found = methods_by_name_.find(ref.name);
        if (found == methods_by_name_.end()) {
            if (first_report(id)) ++stats_.unresolved_module_refs;
            return;
        }
        const CallShape shape = call_shape(kids, expr_a, extra_index);
        const std::uint32_t receiver_type =
            expr_type_code(shape.receiver, 0);
        // B143：0x500 符号名变量占位接收者（声明表无 TAG）静态类型不可定。
        // ECL 对此类陈旧引用按外部占位符号放行（不发射类方法调用）；绑定
        // 阶段继续保守回退（保留 Module 形态），由 codegen 发射占位值。
        if (shape.receiver != 0 && receiver_type == 0) {
            // 接收者类型静态不可定：不猜，保留 Module 形态（codegen 诊断）。
            // 多轮回绑中该条件可能因内层链式调用先被绑定而变化，只统计一次。
            if (first_report(id)) ++stats_.unresolved_module_refs;
            return;
        }
        std::unordered_set<std::uint32_t> owners;
        if (receiver_type != 0) {
            std::uint32_t current = receiver_type;
            for (int depth = 0; depth < 64 && current != 0 &&
                                current != 0xFFFFFFFFu;
                 ++depth) {
                if (!owners.insert(current).second) break;
                const auto base = class_base_.find(current);
                if (base == class_base_.end()) break;
                current = base->second;
            }
        }
        const ast::Method* unique = nullptr;
        const ast::Method* first_any = nullptr;
        std::size_t hits = 0;
        std::size_t impl_hits = 0;
        const std::vector<std::uint32_t> candidates =
            receiver_type == 0 ? filter_flat_candidates(found->second)
                               : found->second;
        for (const std::uint32_t index : candidates) {
            if (index >= program_.methods.size()) continue;
            const ast::Method& method = program_.methods[index];
            if (receiver_type != 0 &&
                owners.find(method.owner) == owners.end()) {
                continue;
            }
            if (first_any == nullptr) first_any = &method;
            ++hits;
            // 19B 声明桩没有实现体，不能参与歧义判定：消费者 `.e` 与模块
            // `.ec` 同名同 owner 时，桩与实现体是“同一方法的两种形态”。
            if (!method_has_implementation(program_, method)) continue;
            unique = &method;
            ++impl_hits;
            if (impl_hits > 1) break;
        }
        if (impl_hits == 1 && unique != nullptr) {
            if (!signature_matches(*unique, shape.args)) {
                if (first_report(id)) {
                    ++stats_.unresolved_module_refs;
                    if (stats_.warnings.size() < 32) {
                        stats_.warnings.push_back(
                            "0x500 符号名模块方法实参不匹配：\"" +
                            text_of(program_, ref.name) + "\" (" +
                            hex_tag(ref.tag) + " 实参 " +
                            std::to_string(shape.args) + "，形参 " +
                            std::to_string(unique->params.count) + ")");
                    }
                }
                return;
            }
            if (symbol_rebind_debug_enabled()) {
                std::fprintf(stderr,
                             "debug-symbol-rebind-method: old=0x%08X "
                             "new=0x%08X name=\"%s\" receiver=0x%08X\n",
                             ref.tag, unique->tag,
                             text_of(program_, ref.name).c_str(),
                             receiver_type);
            }
            ref.kind = ast::RefKind::Method;
            ref.tag = unique->tag;
            ++stats_.module_method_refs;
            return;
        }
        if (impl_hits > 1) {
            if (first_report(id)) {
                ++stats_.ambiguous_module_refs;
                if (stats_.warnings.size() < 32) {
                    stats_.warnings.push_back(
                        "0x500 符号名模块方法回绑歧义：\"" +
                        text_of(program_, ref.name) + "\" (" +
                        hex_tag(ref.tag) + (receiver_type != 0
                                                ? " 接收者类型 " +
                                                      hex_tag(receiver_type)
                                                : std::string(" 平坦调用")) +
                        " 有 " + std::to_string(hits) + " 个同名候选)");
                }
            }
            return;
        }
        // impl_hits == 0：所有候选都是无实现体的声明桩。`ec` 模块工程
        // （allow_module_stub_rebind_）下，若目标唯一、签名匹配且 TAG 落在
        // 0x0C 模块记录空间，则目标可确定：回绑到该声明桩 TAG（`.ec` 只
        // 记录引用，由消费者经依赖模块解析）。check/exe 保持拒绝，避免
        // 非模块工程回绑到无实现体桩后发射空调用。
        if (allow_module_stub_rebind_ && hits == 1 && first_any != nullptr &&
            tag_in_module_record_space(first_any->tag) &&
            signature_matches(*first_any, shape.args)) {
            if (symbol_rebind_debug_enabled()) {
                std::fprintf(stderr,
                             "debug-symbol-rebind-stub: old=0x%08X "
                             "new=0x%08X name=\"%s\"\n",
                             ref.tag, first_any->tag,
                             text_of(program_, ref.name).c_str());
            }
            ref.kind = ast::RefKind::Method;
            ref.tag = first_any->tag;
            ref.symbol_named = 0;
            ++stats_.module_method_refs;
            return;
        }
        // 唯一候选给专用诊断；多个则按歧义报告（仍不能静默绑定）。
        if (hits == 1 && first_any != nullptr) {
            if (first_report(id)) {
                ++stats_.unimplemented_module_refs;
                if (stats_.warnings.size() < 32) {
                    stats_.warnings.push_back(
                        "0x500 符号名模块方法无实现体：\"" +
                        text_of(program_, ref.name) + "\" (" +
                        hex_tag(ref.tag) + " → " + hex_tag(first_any->tag) +
                        "，owner " + hex_tag(first_any->owner) +
                        "；已定位到同名声明桩，但该桩无实现体（形参 " +
                        std::to_string(first_any->params.count) +
                        " 个，调用实参 " + std::to_string(shape.args) +
                        " 个" +
                        (signature_matches(*first_any, shape.args)
                             ? std::string()
                             : std::string("，签名不符")) +
                        "；模块 .ec 版本/形参不符时不回绑）");
                }
            }
            return;
        }
        if (hits > 1) {
            if (first_report(id)) {
                ++stats_.ambiguous_module_refs;
                if (stats_.warnings.size() < 32) {
                    stats_.warnings.push_back(
                        "0x500 符号名模块方法回绑歧义：\"" +
                        text_of(program_, ref.name) + "\" (" +
                        hex_tag(ref.tag) + " 有 " + std::to_string(hits) +
                        " 个同名候选，均无实现体)");
                }
            }
            return;
        }
        if (first_report(id)) ++stats_.unresolved_module_refs;
    }

    // 多轮回绑：同一 Ref 的永久失败（歧义/无实现体/形参不匹配）只报告
    // 一次，避免前序多轮导致统计与警告重复。
    bool first_report(ast::RefId id) {
        return id == 0 || reported_.insert(id).second;
    }

    ast::Program& program_;
    const std::unordered_map<std::uint32_t, std::uint32_t>& var_type_;
    const std::unordered_map<std::uint32_t, std::uint32_t>& alias_target_;
    const std::unordered_map<ast::StringId, std::vector<std::uint32_t>>&
        methods_by_name_;
    const std::unordered_map<std::uint32_t, std::uint32_t>& method_ret_by_tag_;
    const std::unordered_map<std::uint32_t, std::uint32_t>& class_base_;
    // `ec` 模块工程专用：允许回绑到 0x0C 记录区间内的 19B 声明桩。
    const bool allow_module_stub_rebind_ = false;
    const std::unordered_set<std::uint32_t>* imported_method_tags_ = nullptr;
    const bool module_project_ = false;
    std::unordered_set<std::uint32_t> hidden_owner_tags_;
    std::uint32_t current_owner_ = 0;
    std::unordered_set<ast::RefId> reported_;
    SymbolNameRebindStats& stats_;
};

// 旧成员 TAG 确定性重绑定（IDE 迁移语义）。
//
// 安全约束（任一不满足即保留原 TAG/诊断，不猜偏移、不按位置匹配）：
//   ① Member.u32a（旧 owner）必须是 Program::type_code_aliases 的键，且
//      沿别名链唯一解析到一个已声明的当前类型；
//   ② 成员引用带 0x500 符号名（Ref.symbol_named+name 非空）；
//   ③ 当前类型内该名字唯一。
// 同时满足时把 Member.u32a 改成当前类型码、Ref.tag 改成当前成员 TAG。
void rebind_stale_member_refs(
    ast::Program& program,
    const std::unordered_map<std::uint32_t, std::uint32_t>& alias_target,
    SymbolNameRebindStats& stats) {
    std::unordered_map<std::uint32_t, std::size_t> declared_types;
    declared_types.reserve(program.types.size() * 2 + 1);
    for (std::size_t i = 0; i < program.types.size(); ++i) {
        declared_types.emplace(program.types[i].tag, i);
    }
    for (std::size_t i = 0; i < program.arena.exprs.size(); ++i) {
        ast::Expr& expr = program.arena.exprs[i];
        if (expr.kind != ast::ExprKind::Member || expr.ref == 0 ||
            expr.ref > program.arena.refs.size()) {
            continue;
        }
        ast::Ref& ref = program.arena.refs[expr.ref - 1];
        if (ref.kind != ast::RefKind::Member || !ref.symbol_named ||
            ref.name == 0) {
            continue;
        }
        const std::uint32_t owner = expr.u32a & ~0x20000000u;
        if (owner == 0) continue;
        // owner 已是当前类型：不是旧别名，保持既有精确 TAG 解析。
        const auto current = declared_types.find(owner);
        if (current != declared_types.end()) continue;
        const std::uint32_t target =
            resolve_declared_alias(alias_target, declared_types, owner);
        if (target == 0) continue;
        const ast::TypeDecl& type = program.types[declared_types[target]];
        bool already_current = false;
        std::uint32_t member_tag = 0;
        std::size_t hits = 0;
        if (type.members.begin + type.members.count > program.vars.size()) {
            continue;
        }
        for (std::uint32_t m = 0; m < type.members.count; ++m) {
            const ast::VarDecl& member =
                program.vars[type.members.begin + m];
            if (member.tag == ref.tag) already_current = true;
            if (member.name != ref.name || member.name == 0) continue;
            ++hits;
            member_tag = member.tag;
            if (hits > 1) break;
        }
        if (already_current) {
            expr.u32a = target | (expr.u32a & 0x20000000u);
            ref.symbol_named = 0;
            continue;
        }
        if (hits == 1 && member_tag != 0) {
            if (symbol_rebind_debug_enabled()) {
                std::fprintf(stderr,
                             "debug-symbol-rebind-member: old_owner=0x%08X "
                             "new_owner=0x%08X old=0x%08X new=0x%08X "
                             "name=\"%s\"\n",
                             owner, target, ref.tag, member_tag,
                             std::string(ast::string_at(program, ref.name))
                                 .c_str());
            }
            expr.u32a = target | (expr.u32a & 0x20000000u);
            ref.tag = member_tag;
            ref.symbol_named = 0;
            ++stats.member_refs;
            continue;
        }
        if (hits > 1) {
            ++stats.ambiguous_member_refs;
            if (stats.warnings.size() < 32) {
                stats.warnings.push_back(
                    "0x500 符号名成员回绑歧义：类型 \"" +
                    std::string(ast::string_at(program, type.name)) +
                    "\" 内 \"" +
                    std::string(ast::string_at(program, ref.name)) + "\" 有 " +
                    std::to_string(hits) + " 个同名成员（owner " +
                    hex_tag(owner) + "）");
            }
        } else {
            ++stats.unresolved_member_refs;
        }
    }
}

// 常量空间（0x18/0x28）判定：与 bind::module_range_contains 的口径一致，
// 两个空间共享 low24 序号。
bool is_constant_space(std::uint32_t tag) {
    const std::uint32_t space = tag >> 24;
    return space == 0x18u || space == 0x28u;
}

// owner 推断至少需要的“不同旧名字同 delta 命中”数。单个巧合命中不足以
// 证明模块归属。
constexpr std::size_t kConstantOwnerMinSupport = 3;

struct ConstantInterval {
    std::uint32_t first = 0;
    std::uint32_t count = 0;
};

struct ConstantOwner {
    std::uint32_t first = 0;
    std::uint32_t count = 0;
    std::int64_t delta = 0;
    std::size_t support = 0;
};

enum class ConstantOwnerStatus {
    kInferred,
    kUnresolved,  // 没有区间达到最小支持数
    kAmbiguous,   // 有区间达到支持数，但 delta 或多个区间无唯一最大值
};

struct ConstantOwnerResult {
    ConstantOwner owner;
    ConstantOwnerStatus status = ConstantOwnerStatus::kUnresolved;
};

// 旧常量块的 owner 收窄：把 0x500 旧符号块内的符号序号与当前 0x0C
// 模块记录的常量区间序号对齐，统计“同一 delta 下命中的不同旧名字数”。
// 只有支持数严格最大的唯一区间/唯一 delta 才作为 owner；平局即判歧义。
// 其他模块可能出现同名常量的局部子序列（支持数较低），按支持数排序后
// 不会胜出；不按值比较、不跨模块按名字唯一猜。
ConstantOwnerResult infer_constant_owner(
    const model::SymbolNameTable& symbols,
    const std::vector<std::size_t>& block,
    const std::vector<ConstantInterval>& intervals,
    const std::unordered_map<std::string, std::vector<std::uint32_t>>&
        declared_by_name) {
    ConstantOwnerResult result;
    if (block.size() < kConstantOwnerMinSupport) return result;
    const std::uint32_t block_start =
        symbols.entries[block.front()].tag & 0x00FFFFFFu;
    ConstantOwner best;
    bool best_interval_tied = false;
    bool saw_supported = false;
    bool saw_delta_tie = false;
    for (const ConstantInterval& interval : intervals) {
        if (interval.count == 0) continue;
        const std::uint32_t first_seq = interval.first & 0x00FFFFFFu;
        std::unordered_map<std::int64_t, std::unordered_set<std::size_t>>
            delta_hits;
        delta_hits.reserve(block.size() * 2 + 1);
        for (std::size_t k = 0; k < block.size(); ++k) {
            const model::SymbolName& symbol = symbols.entries[block[k]];
            if (symbol.name.empty()) continue;
            const std::int64_t rel = static_cast<std::int64_t>(
                (symbol.tag & 0x00FFFFFFu) - block_start);
            const auto found = declared_by_name.find(symbol.name);
            if (found == declared_by_name.end()) continue;
            for (const std::uint32_t tag : found->second) {
                if (!is_constant_space(tag)) continue;
                const std::uint32_t seq = tag & 0x00FFFFFFu;
                if (seq < first_seq) continue;
                const std::uint64_t offset = seq - first_seq;
                if (offset >= interval.count) continue;
                delta_hits[static_cast<std::int64_t>(offset) - rel].insert(k);
            }
        }
        std::int64_t delta = 0;
        std::size_t support = 0;
        bool delta_tied = false;
        for (const auto& [candidate_delta, hits] : delta_hits) {
            if (hits.size() > support) {
                support = hits.size();
                delta = candidate_delta;
                delta_tied = false;
            } else if (hits.size() == support && support > 0) {
                delta_tied = true;
            }
        }
        if (support < kConstantOwnerMinSupport) continue;
        saw_supported = true;
        if (delta_tied) {
            saw_delta_tie = true;
            continue;
        }
        if (support > best.support) {
            best = ConstantOwner{interval.first, interval.count, delta,
                                 support};
            best_interval_tied = false;
        } else if (support == best.support) {
            best_interval_tied = true;
        }
    }
    if (best.support >= kConstantOwnerMinSupport && !best_interval_tied) {
        result.owner = best;
        result.status = ConstantOwnerStatus::kInferred;
        return result;
    }
    if (best_interval_tied || saw_delta_tie) {
        result.status = ConstantOwnerStatus::kAmbiguous;
    } else if (saw_supported) {
        // 有区间达到支持数但未形成唯一 owner：按歧义处理，不猜。
        result.status = ConstantOwnerStatus::kAmbiguous;
    } else {
        result.status = ConstantOwnerStatus::kUnresolved;
    }
    return result;
}

// 旧模块常量 TAG 确定性重绑定。
//
// 约束：Ref 必须带 0x500 符号名。第一条路径是 owner 收窄：用旧块符号
// 序号与当前 0x0C 模块常量区间的一致 delta 推断 owner 区间（≥3 个不同
// 旧名字同 delta），收窄后只在 owner 区间内按名唯一命中；无法推断
// owner 的旧块保留原来的“名字全局唯一”路径（跨模块同名仍判歧义）。
void rebind_stale_constant_refs(ast::Program& program,
                                SymbolNameRebindStats& stats) {
    std::unordered_set<std::uint32_t> declared_tags;
    std::unordered_map<ast::StringId, std::vector<std::uint32_t>> by_name;
    std::unordered_map<std::string, std::vector<std::uint32_t>>
        declared_by_name;
    declared_tags.reserve(program.consts.size() * 2 + 1);
    by_name.reserve(program.consts.size() * 2 + 1);
    declared_by_name.reserve(program.consts.size() * 2 + 1);
    for (const ast::ConstDecl& constant : program.consts) {
        if (constant.tag == 0) continue;
        declared_tags.insert(constant.tag);
        if (constant.name == 0) continue;
        by_name[constant.name].push_back(constant.tag);
        declared_by_name[std::string(ast::string_at(program, constant.name))]
            .push_back(constant.tag);
    }

    // 待回绑引用：决定哪些旧块需要做 owner 推断。
    std::unordered_set<std::uint32_t> stale_tags;
    for (const ast::Ref& ref : program.arena.refs) {
        if (ref.kind != ast::RefKind::Constant || !ref.symbol_named ||
            ref.tag == 0 || ref.name == 0) {
            continue;
        }
        if (declared_tags.find(ref.tag) == declared_tags.end()) {
            stale_tags.insert(ref.tag);
        }
    }

    // 当前 0x0C 模块记录的常量区间（0x18/0x28）。没有模块记录（合成
    // AST/文本 AST）时不做 owner 推断，保持旧的全局唯一路径。
    std::vector<ConstantInterval> intervals;
    std::unordered_map<std::uint32_t, ConstantOwner> owner_by_tag;
    if (!stale_tags.empty()) {
        if (const model::ModuleInfo* info = model::active_module_info()) {
            for (const model::ModuleRecord& record : info->modules.modules) {
                for (const model::ModuleSpace& space : record.spaces) {
                    if (space.count == 0) continue;
                    if (!is_constant_space(space.tag)) continue;
                    if ((space.tag & 0x00FFFF00u) == 0) continue;
                    const bool duplicate = std::any_of(
                        intervals.begin(), intervals.end(),
                        [&space](const ConstantInterval& existing) {
                            return existing.first == space.tag &&
                                   existing.count == space.count;
                        });
                    if (!duplicate) {
                        intervals.push_back(
                            ConstantInterval{space.tag, space.count});
                    }
                }
            }
            // 0x500 中未在当前常量表声明的常量空间符号 = 旧符号。
            std::vector<std::size_t> old_symbols;
            old_symbols.reserve(info->symbols.entries.size());
            for (std::size_t i = 0; i < info->symbols.entries.size(); ++i) {
                const model::SymbolName& symbol = info->symbols.entries[i];
                if (symbol.tag == 0 || symbol.name.empty()) continue;
                if (!is_constant_space(symbol.tag)) continue;
                if (declared_tags.find(symbol.tag) != declared_tags.end()) {
                    continue;
                }
                old_symbols.push_back(i);
            }
            std::sort(old_symbols.begin(), old_symbols.end(),
                      [&info](std::size_t left, std::size_t right) {
                          return (info->symbols.entries[left].tag &
                                  0x00FFFFFFu) <
                                 (info->symbols.entries[right].tag &
                                  0x00FFFFFFu);
                      });
            // 连续 low24 序号归为同一旧块（跨 0x18/0x28 与
            // module_range_contains 口径一致）。
            std::vector<std::vector<std::size_t>> blocks;
            std::uint32_t previous_seq = 0;
            for (const std::size_t index : old_symbols) {
                const std::uint32_t seq =
                    info->symbols.entries[index].tag & 0x00FFFFFFu;
                if (blocks.empty() || seq != previous_seq + 1) {
                    blocks.emplace_back();
                }
                blocks.back().push_back(index);
                previous_seq = seq;
            }
            for (const std::vector<std::size_t>& block : blocks) {
                bool referenced = false;
                for (const std::size_t index : block) {
                    if (stale_tags.find(info->symbols.entries[index].tag) !=
                        stale_tags.end()) {
                        referenced = true;
                        break;
                    }
                }
                if (!referenced) continue;
                const ConstantOwnerResult inferred =
                    infer_constant_owner(info->symbols, block, intervals,
                                         declared_by_name);
                switch (inferred.status) {
                    case ConstantOwnerStatus::kInferred: {
                        ++stats.constant_owner_blocks;
                        const ConstantOwner owner = inferred.owner;
                        for (const std::size_t index : block) {
                            owner_by_tag.emplace(
                                info->symbols.entries[index].tag, owner);
                        }
                        if (symbol_rebind_debug_enabled()) {
                            std::fprintf(
                                stderr,
                                "debug-symbol-rebind-const-owner: block="
                                "0x%08X symbols=%zu interval=0x%08X:%u "
                                "delta=%lld support=%zu\n",
                                info->symbols.entries[block.front()].tag,
                                block.size(), owner.first, owner.count,
                                static_cast<long long>(owner.delta),
                                owner.support);
                        }
                        break;
                    }
                    case ConstantOwnerStatus::kAmbiguous:
                        ++stats.constant_owner_ambiguous_blocks;
                        break;
                    case ConstantOwnerStatus::kUnresolved:
                        ++stats.constant_owner_unresolved_blocks;
                        break;
                }
            }
        }
    }

    for (ast::Ref& ref : program.arena.refs) {
        if (ref.kind != ast::RefKind::Constant || !ref.symbol_named ||
            ref.tag == 0 || ref.name == 0) {
            continue;
        }
        if (declared_tags.find(ref.tag) != declared_tags.end()) continue;
        const auto owner = owner_by_tag.find(ref.tag);
        if (owner != owner_by_tag.end()) {
            // owner 收窄后只在 owner 区间内按名查找；找不到或仍多候选
            // 都保留原 TAG，不退回全局唯一路径。
            std::vector<std::uint32_t> hits;
            const auto named =
                declared_by_name.find(text_of(program, ref.name));
            if (named != declared_by_name.end()) {
                for (const std::uint32_t tag : named->second) {
                    if (module_range_contains(owner->second.first,
                                              owner->second.count, tag)) {
                        hits.push_back(tag);
                    }
                }
            }
            if (hits.size() == 1) {
                if (symbol_rebind_debug_enabled()) {
                    std::fprintf(stderr,
                                 "debug-symbol-rebind-const: old=0x%08X "
                                 "new=0x%08X name=\"%s\" owner=0x%08X:%u\n",
                                 ref.tag, hits.front(),
                                 text_of(program, ref.name).c_str(),
                                 owner->second.first, owner->second.count);
                }
                ref.tag = hits.front();
                ref.symbol_named = 0;
                ++stats.constant_refs;
                ++stats.constant_owner_refs;
                continue;
            }
            if (hits.size() > 1) {
                ++stats.ambiguous_constant_refs;
                ++stats.constant_owner_ambiguous_refs;
                if (stats.warnings.size() < 32) {
                    stats.warnings.push_back(
                        "0x500 符号名常量回绑歧义：\"" +
                        text_of(program, ref.name) + "\" 在 owner 区间 " +
                        hex_tag(owner->second.first) + ":" +
                        std::to_string(owner->second.count) + " 内有 " +
                        std::to_string(hits.size()) +
                        " 个同名常量（旧 TAG " + hex_tag(ref.tag) + "）");
                }
            } else {
                ++stats.unresolved_constant_refs;
                ++stats.constant_owner_unresolved_refs;
            }
            continue;
        }
        const auto found = by_name.find(ref.name);
        if (found == by_name.end() || found->second.empty()) {
            ++stats.unresolved_constant_refs;
            continue;
        }
        if (found->second.size() != 1) {
            ++stats.ambiguous_constant_refs;
            if (stats.warnings.size() < 32) {
                stats.warnings.push_back(
                    "0x500 符号名常量回绑歧义：\"" +
                    std::string(ast::string_at(program, ref.name)) + "\" 在 " +
                    std::to_string(found->second.size()) +
                    " 个模块/声明区间同名（旧 TAG " + hex_tag(ref.tag) +
                    "）");
            }
            continue;
        }
        const std::uint32_t current = found->second.front();
        if (symbol_rebind_debug_enabled()) {
            std::fprintf(stderr,
                         "debug-symbol-rebind-const: old=0x%08X new=0x%08X "
                         "name=\"%s\"\n",
                         ref.tag, current,
                         std::string(ast::string_at(program, ref.name))
                             .c_str());
        }
        ref.tag = current;
        ref.symbol_named = 0;
        ++stats.constant_refs;
    }
}

// 旧 DLL 命令 TAG（DLL 声明表查不到、0x500 符号名回填）按名回绑到现行
// 声明：同名唯一才改 TAG；0 候选保持原样（check 继续报 BIND_NOT_FOUND），
// 多候选保持歧义告警不猜。
void rebind_symbol_named_dll_refs(ast::Program& program,
                                  SymbolNameRebindStats& stats) {
    if (program.dlls.empty()) return;
    std::unordered_set<std::uint32_t> declared_tags;
    std::unordered_map<ast::StringId, std::vector<std::uint32_t>> by_name;
    declared_tags.reserve(program.dlls.size() * 2 + 1);
    by_name.reserve(program.dlls.size() * 2 + 1);
    for (const ast::DllDecl& dll : program.dlls) {
        if (dll.tag == 0) continue;
        declared_tags.insert(dll.tag);
        if (dll.name != 0) by_name[dll.name].push_back(dll.tag);
    }
    for (ast::Ref& ref : program.arena.refs) {
        if (ref.kind != ast::RefKind::Dll || !ref.symbol_named) continue;
        if (ref.name == 0) continue;
        if (declared_tags.count(ref.tag) != 0) {
            ref.symbol_named = 0;
            continue;
        }
        const auto found = by_name.find(ref.name);
        if (found == by_name.end() || found->second.empty()) {
            ++stats.unresolved_dll_refs;
            continue;
        }
        if (found->second.size() != 1) {
            ++stats.ambiguous_dll_refs;
            if (stats.warnings.size() < 32) {
                stats.warnings.push_back(
                    "0x500 符号名 DLL 命令回绑歧义：\"" +
                    text_of(program, ref.name) + "\" 在 DLL 命令表有 " +
                    std::to_string(found->second.size()) +
                    " 个同名声明（旧 TAG " + hex_tag(ref.tag) + "）");
            }
            continue;
        }
        const std::uint32_t current = found->second.front();
        if (symbol_rebind_debug_enabled()) {
            std::fprintf(stderr,
                         "debug-symbol-rebind-dll: old=0x%08X new=0x%08X "
                         "name=\"%s\"\n",
                         ref.tag, current,
                         text_of(program, ref.name).c_str());
        }
        ref.tag = current;
        ref.symbol_named = 0;
        ++stats.dll_refs;
    }
}

// 编排入口包装（Binder 类保持只在本 TU 可见；行为与原 bind.cpp 直接构造一致）。
void run_binder(ast::Program& program, Symbols& symbols,
                const BindOptions& options, BindResult& result) {
    Binder binder(program, symbols, options, result);
    binder.run();
}

// B101：TextCode 展开后的窄口径绑定（只碰新语句子树里的引用）。
void run_binder_for_statements(
    ast::Program& program, Symbols& symbols, const BindOptions& options,
    BindResult& result,
    const std::vector<std::pair<ast::StmtId, std::uint32_t>>& statements,
    std::uint32_t min_ref_id, std::uint32_t max_ref_id) {
    Binder binder(program, symbols, options, result);
    binder.set_ref_restriction(min_ref_id, max_ref_id);
    binder.run_restricted(statements);
}

}  // namespace bind_detail

using namespace bind_detail;

SymbolNameRebindStats resolve_symbol_name_refs(
    ast::Program& program,
    const std::unordered_set<std::uint32_t>* skip_method_tags,
    bool allow_module_stub_rebind,
    const std::unordered_set<std::uint32_t>* imported_method_tags,
    bool module_project) {
    SymbolNameRebindStats stats;
    stats.type_aliases = program.type_code_aliases.size();

    // 旧 DLL 命令 TAG 按 0x500 符号名回绑到现行 DLL 声明表（先于模块方法，
    // 与模块导入后的声明表一致）。
    rebind_symbol_named_dll_refs(program, stats);

    std::unordered_set<std::uint32_t> declared_tags;
    std::unordered_map<std::uint32_t, std::uint32_t> var_type;
    var_type.reserve(program.vars.size() * 2 + 1);
    declared_tags.reserve(program.vars.size() * 2 + 1);
    for (const ast::VarDecl& var : program.vars) {
        if (var.tag == 0) continue;
        declared_tags.insert(var.tag);
        var_type.emplace(var.tag, var.type);
    }

    SymbolNameMap globals = build_var_name_map(program, program.globals);
    std::unordered_map<std::uint32_t, SymbolNameMap> assembly_members;
    assembly_members.reserve(program.assemblies.size() * 2 + 1);
    for (const ast::Assembly& assembly : program.assemblies) {
        assembly_members.emplace(assembly.tag,
                                 build_var_name_map(program, assembly.members));
    }

    // 阶段 1：变量（必须先于模块方法消歧，接收者类型来自变量声明）。
    // 访问器复用同一份 seen 数组，逐方法 reset()，避免 O(方法数×节点数) 分配。
    static const SymbolNameMap kNoMembers;
    VariableSymbolRebinder variable_rebinder(program, declared_tags, globals,
                                             stats);
    // S1：同一轮变量扫描顺便记录“含 symbol_named 引用的方法”，供后续
    // 模块方法按名回绑门控（模块克隆体全部为 0，3 轮全量遍历可省）。
    const bool gate_scan = scan_gate_enabled();
    std::vector<std::size_t> named_methods;
    if (gate_scan) named_methods.reserve(program.methods.size() / 4 + 16);
    for (std::size_t method_index = 0; method_index < program.methods.size();
         ++method_index) {
        const ast::Method& method = program.methods[method_index];
        // 模块导入克隆体的 symbol_named 在合并时已清零，阶段 1 的变量
        // 按名回绑对这些方法为空转；调用方明确标记时直接跳过。
        if (skip_method_tags != nullptr && method.tag != 0 &&
            skip_method_tags->count(method.tag) != 0) {
            continue;
        }
        SymbolNameMap locals = build_var_name_map(program, method.params);
        const SymbolNameMap local_part =
            build_var_name_map(program, method.locals);
        for (const auto& [name, value] : local_part) {
            const auto inserted = locals.emplace(name, value);
            if (!inserted.second) inserted.first->second.second = 2u;
        }
        const auto members = assembly_members.find(method.owner);
        variable_rebinder.set_scope(
            std::move(locals), members == assembly_members.end()
                                   ? kNoMembers
                                   : members->second);
        variable_rebinder.reset();
        variable_rebinder.clear_scan();
        variable_rebinder.visit_stmt(method.body);
        if (gate_scan && variable_rebinder.saw_symbol_named()) {
            named_methods.push_back(method_index);
        }
    }

    std::unordered_map<std::uint32_t, std::uint32_t> alias_target;
    alias_target.reserve(program.type_code_aliases.size() * 2 + 1);
    for (const auto& [alias_code, target_code] : program.type_code_aliases) {
        alias_target.emplace(alias_code, target_code);
    }

    // 阶段 1.5：旧成员 TAG / 旧模块常量 TAG 的确定性迁移。必须在
    // LinkPlan 裁剪之前完成：LinkPlan 只按当前 TAG 收集依赖，旧 TAG
    // 既不进入类型可达集，也无法通过成员/常量精确查找。
    if (symbol_migration_enabled()) {
        rebind_stale_member_refs(program, alias_target, stats);
        rebind_stale_constant_refs(program, stats);
    }

    // 阶段 1.6：`窗口.窗口程序集变量` → 直接变量引用。必须在 LinkPlan
    // 裁剪之前完成：裁剪只按变量 TAG 收集数据区依赖。
    normalize_window_assembly_member_access(program, stats);

    // 阶段 2：模块方法（按名字 + 接收者类，沿继承链）。
    std::unordered_map<ast::StringId, std::vector<std::uint32_t>>
        methods_by_name;
    methods_by_name.reserve(program.methods.size() * 2 + 1);
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        const ast::Method& method = program.methods[i];
        if (method.name == 0 || method.tag == 0) continue;
        methods_by_name[method.name].push_back(
            static_cast<std::uint32_t>(i));
    }
    std::unordered_map<std::uint32_t, std::uint32_t> class_base;
    class_base.reserve(program.assemblies.size() * 2 + 1);
    for (const ast::Assembly& assembly : program.assemblies) {
        if ((assembly.tag >> 24) == 0x49u) {
            class_base.emplace(assembly.tag, assembly.base);
        }
    }
    // 方法返回类型索引：链式调用 `f().m()` 的接收者静态类型来自返回类型，
    // 预建表避免逐调用线性扫描。
    std::unordered_map<std::uint32_t, std::uint32_t> method_ret_by_tag;
    method_ret_by_tag.reserve(program.methods.size() * 2 + 1);
    for (const ast::Method& method : program.methods) {
        if (method.tag != 0) method_ret_by_tag.emplace(method.tag, method.ret_type);
    }
    ModuleSymbolRebinder module_rebinder(program, var_type, alias_target,
                                         methods_by_name, method_ret_by_tag,
                                         class_base, stats,
                                         allow_module_stub_rebind,
                                         imported_method_tags, module_project);
    // RecursiveVisitor 是前序遍历：外层链式调用（`a.m().n(...)`）先于内层
    // 接收者调用 `m()` 处理，首次扫描时接收者仍是 Module，静态类型不可定。
    // 内层绑定后重跑，外层才能解析。循环到不再新增绑定为止（上限 3 轮，
    // 覆盖 `a.m().n().o()` 之类两层以上链；永久失败只统计/警告一次）。
    const auto rebind_one = [&](const ast::Method& method) {
        module_rebinder.reset();
        module_rebinder.set_current_owner(method.owner);
        module_rebinder.visit_stmt(method.body);
    };
    for (int pass = 0; pass < 3; ++pass) {
        const std::size_t before = stats.module_method_refs;
        if (gate_scan) {
            // S1：只访问含按名引用的方法；其余（含全部模块克隆体）不可能
            // 被 rewrite() 命中，跳过不改变回绑结果。
            for (const std::size_t index : named_methods) {
                if (index < program.methods.size()) {
                    rebind_one(program.methods[index]);
                }
            }
        } else {
            for (const ast::Method& method : program.methods) {
                rebind_one(method);
            }
        }
        if (stats.module_method_refs == before) break;
    }
    return stats;
}

void normalize_txt_window_assembly_members(ast::Program& program) {
    SymbolNameRebindStats stats;
    normalize_window_assembly_member_access(program, stats);
}
}  // namespace ecxx::bind
