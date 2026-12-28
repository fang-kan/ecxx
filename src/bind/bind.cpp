// ecxx — 严格绑定（整理）实现（W10b）
//
// 规则见 docs/architecture.md「绑定（整理）阶段：严格报错」：
//   - 变量：局部 → 参数 → 程序集成员 → 全局；某一级有候选就不再向外找；
//     同级 ≥2 候选 → BIND_AMBIGUOUS。
//   - 调用：当前程序集 → 全局/其他程序集方法；用户方法、DLL 命令、支持库命令
//     同时命中 → BIND_AMBIGUOUS（禁止用户方法优先）。
//   - 成员：接收者类型静态可定时只在对应类型表内解析；否则
//     BIND_RECEIVER_UNKNOWN，不跨类型猜。
//   - 已绑定 AST：检查 TAG 缺失/重复/种类错误/越界与占位 TAG。
//
// 批 56：符号表/绑定器/检查器/改写步骤已移入 bind_symbols.cpp /
// bind_binder.cpp / bind_check.cpp / bind_rewrite.cpp，本 TU 只保留
// bind_program / check_bound_program 等编排入口。
#include "bind/bind_internal.h"

#include "text/parse_txt_line.h"

#include <algorithm>
#include <string_view>

namespace ecxx::bind {
namespace bind_detail {

// .e 直接 exe 通路：本仓库的 Symbols 在 bind.cpp 内部，这里提供轻量
// 包装，只建立符号表（解析库命令返回类型），不做完整引用校验。
// W13c：伪装代码/非法块/缺循环尾的可达性过滤在 cli.cpp 的 exe 阶段完成
// （只检查 LinkPlan 保留的方法，避免把解析器缺口误报为伪装代码）；这里
// 补上 ECL 10092 自赋值——它不依赖完整引用绑定。
// 显式模块填充实验开关（ECXX_MODULE_FILL=1）。默认填充由调用方通过
// BindOptions::module_declarations_filled 告知（只对真正发生填充的工程
// 跳过 CallChecker）；此处的 env 判定保留给显式实验/复现路径。
// 填充路径合成的方法/类签名与继承映射不完整，此时调用实参检查会产生
// ECL 不存在的 10041/10044 误报（client.e 实测 326 条）。
bool module_fill_mode_enabled() {
    const char* raw = std::getenv("ECXX_MODULE_FILL");
    if (raw == nullptr) return false;
    std::string value(raw);
    for (char& ch : value) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return !value.empty() && value != "0" && value != "no" &&
           value != "false" && value != "off";
}

// R15-5/S1：import 后扫描门控。模块克隆体在导入时已把 refs 的
// symbol_named 清 0，按名回绑对这些方法必然是空转；门控只把“含按名引用
// 的方法”送入模块方法回绑的 3 轮遍历。`ECXX_SCAN_GATE=0` 或总开关
// `ECXX_LAZY_MERGE=0` 回到全量扫描。
bool scan_gate_enabled() {
    const auto flag = [](const char* raw) {
        std::string value(raw == nullptr ? "" : raw);
        for (char& ch : value) {
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        }
        return value.empty() || (value != "0" && value != "no" &&
                                 value != "false" && value != "off");
    };
    if (!flag(std::getenv("ECXX_LAZY_MERGE"))) return false;
    return flag(std::getenv("ECXX_SCAN_GATE"));
}
}  // namespace bind_detail

using namespace bind_detail;

std::uint32_t BindResult::count(std::string_view code) const noexcept {
    std::uint32_t total = 0;
    for (const BindDiagnostic& diagnostic : diagnostics) {
        if (diagnostic.code == code) ++total;
    }
    return total;
}
common::Result<BindResult> bind_program(ast::Program& program,
                                        const BindOptions& options) {
    const auto start = std::chrono::steady_clock::now();
    BindResult result;
    const bool trace = std::getenv("ECXX_BIND_TRACE") != nullptr;
    auto trace_mark = [&](const char* name, const auto& since) {
        if (!trace) return;
        const auto now = std::chrono::steady_clock::now();
        std::fprintf(stderr, "bind-trace: %s=%.3fms\n", name,
                     std::chrono::duration<double, std::milli>(now - since)
                         .count());
    };

    // W30：先校验显式常量 TAG（assign_tags 会覆盖文本 AST 的占位 TAG）。
    report_invalid_constant_tags(program, options, result, true);
    assign_tags(program, result.stats, options.preserved_tags,
                &result.assembly_tag_aliases, options.global_tag_low,
                options.fixed_tags);
    trace_mark("assign_tags", start);
    // B124：assign_tags 只登记程序集 TAG 重排；类型码的 0x500 符号名别名
    // 与模块导入旧 TAG 别名也要进入检查期类型别名表，否则同名数据类型
    // 的旧 TAG / 声明 TAG 会在 10044 比较中被当成不同类型。
    merge_type_code_aliases(program, result.assembly_tag_aliases);

    Symbols symbols;
    const auto symbols_start = std::chrono::steady_clock::now();
    if (!symbols.build(program, options, result.stats, result.diagnostics)) {
        return common::Status::failure("绑定：无法建立符号表");
    }
    trace_mark("symbols", symbols_start);
    // C24-5：ECL 在名称连接/编译期即拒绝 DLL 组件类型参数（10057/10053），
    // 这里在符号表/库元数据就绪后、引用绑定前给出同一诊断。
    check_dll_component_params(program, symbols, options,
                               result.assembly_tag_aliases, result);
    // T22d2：ECL 名称连接期拒绝非法 `.DLL命令` 返回类型（10016）。
    check_dll_return_types(program, options, result);
    check_startup_signature(program, options, result);
    check_class_overrides(program, symbols, options, result);
    check_type_recursion(program, options, result);
    result.stats.errors = 0;
    for (const BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.severity == Severity::Error) ++result.stats.errors;
        else ++result.stats.warnings;
    }

    // 窗口程序集隐式接收者：裸属性名 → Member(窗口对象, 属性)。必须在
    // Binder 之前改写，Binder 才能按 Member 路径校验/绑定。
    const auto implicit_start = std::chrono::steady_clock::now();
    rewrite_implicit_receivers(program, symbols);
    trace_mark("implicit_receiver", implicit_start);

    const auto binder_start = std::chrono::steady_clock::now();
    run_binder(program, symbols, options, result);
    trace_mark("binder", binder_start);

    // 返回值/赋值/实参类型检查共用的选项与可达方法集合（一次 BFS）。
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
    // B101 S5：文本行预绑定的控件/菜单接收者通过 TAG → 单元类型码定型。
    return_options.control_types = &options.control_types;
    // P5：check_returns 复用本处已建好的方法级变量索引。
    return_options.method_var_by_tag_table = &symbols.method_var_by_tag;
    // B101f：DLL 工程（程序类型 2）的公开导出方法是可达根。
    append_dll_export_roots(program, options, return_options);
    // B100 R6 Q1：被可达 `载入 (窗口X)` 引用的窗口的事件方法是可达根。
    return_options.window_event_methods = options.window_event_methods;
    // B123：事件方法的空白 `返回 ()` 放行（返回类型来自事件签名）。
    return_options.event_method_tags = options.event_method_tags;
    const std::unordered_set<std::uint32_t> imported_method_tags(
        options.imported_method_tags.begin(),
        options.imported_method_tags.end());
    // B100 Q3：`&方法` 目标也是编译根（ECL 检查其方法体），把它并入共享
    // 可达集合：run_call_checker 与 check_returns 都以 `&` 目标为根。
    std::vector<std::uint8_t> reachable =
        compute_reachable_methods(program, return_options);
    clear_imported_reachable(program, options, reachable);
    reachable = method_reachability_with_subptr(program, reachable,
                                                &imported_method_tags);
    return_options.reachable = &reachable;

    // C97-1 / B98：文本/exe/check 通路同口径拒绝 `&方法` 目标形参
    // （ECL 10060/10061/10063），只报可达方法体中的 `&` 引用。必须放在
    // binder 之后：`&方法` 的 TAG 绑定后才可查表。t2e 的 tolerant 分支随后
    // 会把该诊断降级为 warning，不阻断产物。
    report_subptr_param_kinds(program, symbols, options, result, &reachable);

    // C40-3：文本绑定通了也要拒绝字节集成员数组“元素再取字节”；与 `.e`
    // check/exe 共用同一扫描。t2e 的 tolerant 分支随后会降级为 warning。
    {
        static const std::unordered_set<std::uint32_t> kNoImportedRefs;
        report_byte_set_member_multi_index(program, symbols, options,
                                           kNoImportedRefs, result);
    }
    const auto checker_start = std::chrono::steady_clock::now();
    run_call_checker(program, symbols, options, result, &reachable);
    // B101 D5：程序类型 1000 的公开方法体数组命令错误（ECL 模块编译根）。
    run_module_array_root_check(program, symbols, options, reachable, result);
    // ECL 10092：变量自身赋值 / `v ＝ v × 1`（文本/字节集/参数/全局/程序集
    // 变量/结构整体），只检查可达方法。t2e 容错时随后统一降级为 warning。
    check_self_assignment(program, options, result, &imported_method_tags,
                          &reachable, &symbols);
    trace_mark("call_checker", checker_start);

    // 返回值检查（ECL 10044/10022/10066）。tolerant 路径随后会把诊断
    // 降级为 warning，不阻断 t2e 产物。
    const auto return_check_start = std::chrono::steady_clock::now();
    check_returns(program, return_options, result);
    // B101 S1：模块公开方法（常规可达集之外）的 10044 是 ECL 模块编译根
    // 错误；`ec` 写侧据此拒绝产出 `.ec`。
    run_module_type_root_check(program, symbols, options, reachable, result);
    trace_mark("return_check", return_check_start);

    if (options.tolerant) {
        // t2e 语义：找不到目标/歧义等不阻止产物流出，只保留警告。
        result.stats.warnings = 0;
        for (BindDiagnostic& diagnostic : result.diagnostics) {
            diagnostic.severity = Severity::Warning;
            ++result.stats.warnings;
        }
        result.stats.errors = 0;
    }
    // 名字解析已全部完成：把本次导入的公开符号降级为内部。t2e 写出的
    // .e/.ec 不会重复导出依赖模块的 API；exe 的 LinkPlan 也不会再把模块
    // 的全部公开方法当作导出根（ECL 对消费方 exe 同样按调用图 DCE，
    // 不展开未使用的模块方法体）。
    demote_imported_symbols(program, options.preserved_tags);
    // parse_txt 把 `#常量`/`&方法` 解析成 RefExpr；emit_e 的 FromTxt 编码
    // 与 codegen 都要求 Literal(Const/LibConst/SubPtr)。绑定完成后统一
    // 归一化，否则常量会被写成 1D 变量引用（W27d2 对拍发现）。
    for (ast::Expr& expr : program.arena.exprs) {
        if (expr.kind != ast::ExprKind::RefExpr) continue;
        const ast::Ref* ref = ast::ref_at(program, expr.ref);
        if (ref == nullptr || ref->bound == 0) continue;
        switch (ref->kind) {
            case ast::RefKind::Constant:
                expr.kind = ast::ExprKind::Literal;
                expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Const);
                expr.source = 0;
                break;
            case ast::RefKind::LibConst:
                expr.kind = ast::ExprKind::Literal;
                expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::LibConst);
                // 批 3i：把常量序号写回 expr.u32b（0 基），供
                // resolve_lib_constants 按 libmeta 常量表解析。`.e` 路径由
                // parse_e 写入；txt 路径此前缺失，导致序号恒为 0。
                expr.u32b = ref->tag;
                expr.source = 0;
                break;
            case ast::RefKind::SubPtr:
                expr.kind = ast::ExprKind::Literal;
                expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::SubPtr);
                expr.source = 0;
                break;
            default:
                break;
        }
    }
    result.stats.refs =
        static_cast<std::uint32_t>(program.arena.refs.size());
    result.stats.bound = 0;
    for (const ast::Ref& ref : program.arena.refs) {
        if (ref.bound != 0) ++result.stats.bound;
    }
    result.stats.elapsed_ms =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start)
            .count();
    if (trace) {
        std::fprintf(stderr,
                     "bind-trace: total=%.3fms tolerant=%d refs=%u "
                     "diagnostics=%zu methods=%u\n",
                     result.stats.elapsed_ms, options.tolerant ? 1 : 0,
                     result.stats.refs, result.diagnostics.size(),
                     static_cast<unsigned>(program.methods.size()));
    }
    return result;
}

void check_type_member_arrays(const ast::Program& program,
                              BindResult& result) {
    for (const ast::TypeDecl& type : program.types) {
        if (type.members.begin + type.members.count > program.vars.size()) {
            continue;
        }
        for (std::uint32_t i = 0; i < type.members.count; ++i) {
            const ast::VarDecl& member =
                program.vars[type.members.begin + i];
            const bool is_array =
                member.dims != 0 || (member.flags & 8u) != 0;
            if (!is_array) continue;
            bool dynamic = member.dims == 0;
            if (!dynamic) {
                if (member.dim_lens.begin + member.dims <=
                    program.arena.dim_lens.size()) {
                    for (std::uint32_t d = 0; d < member.dims; ++d) {
                        if (program.arena.dim_lens[
                                member.dim_lens.begin + d] == 0) {
                            dynamic = true;
                            break;
                        }
                    }
                }
            }
            if (!dynamic) continue;
            const std::string type_name = text_of(program, type.name);
            const std::string member_name = text_of(program, member.name);
            std::string full_name = type_name;
            if (!full_name.empty() && !member_name.empty()) full_name += '.';
            full_name += member_name;
            if (full_name.empty()) full_name = "<匿名类型成员>";
            BindDiagnostic diagnostic;
            diagnostic.code = "ECL_10019";
            diagnostic.name = member_name;
            diagnostic.reason = type_name;
            diagnostic.message =
                "错误(10019): " + full_name +
                " 维长 0：自定义数据类型成员数组必须指定 ≥1 的维长。";
            diagnostic.file = member.loc.file_id != 0
                                  ? text_of(program, member.loc.file_id)
                                  : std::string();
            diagnostic.line = member.loc.line;
            diagnostic.column = member.loc.column;
            diagnostic.code_offset = member.loc.byte_offset;
            ++result.stats.errors;
            result.diagnostics.push_back(std::move(diagnostic));
        }
    }
}

void check_empty_data_types(const ast::Program& program,
                            BindResult& result) {
    for (const ast::TypeDecl& type : program.types) {
        if (type.members.count != 0) continue;
        const std::string type_name = text_of(program, type.name);
        // 匿名占位与模块导入的内部隐藏名（`__ecmod*`）不进入消费者名称
        // 连接，不报；有名类型（本地或模块公开）ECL 报 10013。
        if (type_name.empty() || is_hidden_internal_name(type_name)) continue;
        BindDiagnostic diagnostic;
        diagnostic.code = kEmptyDataType;
        diagnostic.name = type_name;
        diagnostic.message = "错误(10013): 自定义数据类型“" + type_name +
                             "”无成员变量。";
        diagnostic.file = type.loc.file_id != 0
                              ? text_of(program, type.loc.file_id)
                              : std::string();
        diagnostic.line = type.loc.line;
        diagnostic.column = type.loc.column;
        diagnostic.code_offset = type.loc.byte_offset;
        ++result.stats.errors;
        result.diagnostics.push_back(std::move(diagnostic));
    }
}

void check_imported_name_link(const ast::Program& program,
                              const BindOptions& options,
                              BindResult& result) {
    if (options.imported_method_tags.empty()) return;
    // 祖先扫描只依赖声明表/TAG，不需要支持库元数据（与 `.e` ec 的
    // R7 校验同口径），避免为窄口径复核重复加载 .fne/.fnr。
    BindOptions scan_options = options;
    scan_options.load_library_metadata = false;
    Symbols symbols;
    BindStats ignored_stats;
    std::vector<BindDiagnostic> declaration_diagnostics;
    if (!symbols.build(program, scan_options, ignored_stats,
                       declaration_diagnostics)) {
        return;
    }
    static const std::unordered_set<std::uint32_t> kNoImportedRefs;
    scan_inherited_members(program, symbols, scan_options, kNoImportedRefs,
                           result, nullptr, /*imported_only=*/true);
}

common::Result<BindResult> check_bound_program(
    const ast::Program& program, const BindOptions& options) {
    const auto start = std::chrono::steady_clock::now();
    BindResult result;
    run_checker(program, options, result);
    result.stats.elapsed_ms =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start)
            .count();
    return result;
}
namespace {

// 一个待展开的 TextCode：child_index 是 program.arena.stmt_children 中
// 指向该语句的绝对下标（替换时直接改写）。
struct TextCodeSite {
    std::uint32_t method_index = 0;
    std::uint32_t child_index = 0;
    ast::StmtId stmt = 0;
};

void collect_text_code_sites(const ast::Program& program, ast::StmtId id,
                             std::uint32_t method_index,
                             std::vector<TextCodeSite>& out, int depth = 0) {
    if (depth > 512) return;
    const ast::Stmt* stmt = ast::stmt_at(program, id);
    if (stmt == nullptr) return;
    const auto scan_stmt_range = [&](ast::Range range) -> void {
        for (std::uint32_t i = 0; i < range.count; ++i) {
            const std::uint32_t position = range.begin + i;
            if (position >= program.arena.stmt_children.size()) break;
            const ast::StmtId child = program.arena.stmt_children[position];
            const ast::Stmt* node = ast::stmt_at(program, child);
            if (node == nullptr) continue;
            if (node->kind == ast::StmtKind::TextCode) {
                // 0x20 注释/调试文本行：ECL 不编译、不产生指令，也不参与
                // 源码展开/绑定（展开会把 `输出调试文本 (x)` 当代码报
                // ECL_30，把注释文本当表达式报 ECL_14）。
                if (ast::text_code_flags(program, *node) != 0x0020u) {
                    out.push_back({method_index, position, child});
                }
            } else {
                collect_text_code_sites(program, child, method_index, out,
                                        depth + 1);
            }
        }
    };
    ast::for_each_stmt_child_list(
        *stmt, [&](ast::Range range, ast::ChildList list) {
            switch (list) {
                case ast::ChildList::Stmt:
                    scan_stmt_range(range);
                    break;
                case ast::ChildList::Case:
                    for (std::uint32_t i = 0; i < range.count; ++i) {
                        if (range.begin + i >= program.arena.cases.size()) break;
                        scan_stmt_range(program.arena.cases[range.begin + i].body);
                    }
                    break;
                default:
                    break;
            }
        });
}

std::string_view trim_ascii(std::string_view text) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && common::is_ascii_space(text[begin])) ++begin;
    while (end > begin && common::is_ascii_space(text[end - 1])) --end;
    return text.substr(begin, end - begin);
}

// parse_e 对模块紧凑赋值尾部的合成文本（非源码），不是伪装代码。
bool is_synthetic_compact_assign_text(std::string_view text) {
    return text.rfind("无法还原的紧凑赋值", 0) == 0;
}

// B101 D4：`{1.5f}` 这类“数字 + 非法 ASCII 后缀”的数组元素。ECL 在
// 预处理阶段报 `错误(42): 常数集定义串格式错误。`；ecxx 此前落到 14。
// 只看元素词法，不接受裸标识符（`{abc}` 仍是 ECL 42，但需符号表感知，
// 保持 10040/30 现状，见 backlog）。
bool array_element_has_numeric_suffix_letter(std::string_view element) {
    element = trim_ascii(element);
    if (element.empty()) return false;
    const unsigned char first = static_cast<unsigned char>(element[0]);
    if (element[0] != '.' && (first < '0' || first > '9')) return false;
    const auto is_digit = [](char c) { return c >= '0' && c <= '9'; };
    std::size_t i = 0;
    while (i < element.size() && is_digit(element[i])) ++i;
    if (i < element.size() && element[i] == '.') {
        ++i;
        while (i < element.size() && is_digit(element[i])) ++i;
    }
    // 指数部分整体消费（e/E [+-]? digits）；`1.5e3f` 的 `f` 才会剩下。
    if (i < element.size() && (element[i] == 'e' || element[i] == 'E')) {
        std::size_t j = i + 1;
        if (j < element.size() && (element[j] == '+' || element[j] == '-')) {
            ++j;
        }
        const std::size_t digits_begin = j;
        while (j < element.size() && is_digit(element[j])) ++j;
        if (j > digits_begin) i = j;
    }
    if (i >= element.size()) return false;
    const unsigned char next = static_cast<unsigned char>(element[i]);
    return (next >= 'a' && next <= 'z') || (next >= 'A' && next <= 'Z');
}

// 扫描文本行里的 `{ ... }` 常数集；任一元“数字前缀 + ASCII 字母后缀”
// 命中 42。`{abc}`（首字符非数字）、`{1.5.5}`（后缀以 '.' 开头）、
// `{1,}`（空元素）、`{t}`（已声明变量 → 10040）不命中，保持原行为。
bool text_code_array_constant_error(std::string_view text) {
    std::size_t i = 0;
    while (i < text.size()) {
        if (text[i] != '{') {
            ++i;
            continue;
        }
        ++i;
        std::size_t element_begin = i;
        bool in_string = false;
        bool hit = false;
        bool closed = false;
        for (; i < text.size(); ++i) {
            const char c = text[i];
            if (in_string) {
                if (c == '"') in_string = false;
                continue;
            }
            if (c == '"') {
                in_string = true;
                continue;
            }
            if (c == ',') {
                if (array_element_has_numeric_suffix_letter(
                        text.substr(element_begin, i - element_begin))) {
                    hit = true;
                    break;
                }
                element_begin = i + 1;
                continue;
            }
            if (c == '}') {
                closed = true;
                break;
            }
        }
        if (hit) return true;
        if (!closed) return false;  // 未闭合：交给 14 的原有判定
        if (array_element_has_numeric_suffix_letter(
                text.substr(element_begin, i - element_begin))) {
            return true;
        }
        ++i;  // 跳过 '}'
    }
    return false;
}

// ---------- B101 S2：0x40 文本行常数集上下文分类 ----------
// ECL 1.2.5.7 实测（tmp/b101-static-probe §3）：
//   - `{abc}` / `{"a",abc}` / `{1}＋{abc}` → 错误(42)（裸标识符不解析为
//     变量时是常数集格式错误）；
//   - 已声明变量 `{t}` / 表达式 `{1＋2}` → 10040（由 AST 字面量数组检查
//     报，不叠加通用型目标的 10051）；
//   - `{1.5.5}` → **通用型目标** 10051；“整数型数组”目标 ECL 接受（上下文
//     依赖，本轮只做能安全区分的通用型目标，其余保持 14 并记 backlog）。
// 整数数组目标的 `{1,}`/`{1.5e3}` 由 t2e 解析为 AST Array，本轮不改变。

enum class TextCodeArrayIssue { kNone, kFormat42, kGenericTarget10051 };

bool is_cjk_code_point(std::uint32_t cp) noexcept {
    // 常用 CJK 统一表意文字（含扩展 A 起点）；拒绝中文标点/全角运算符。
    return (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0x3400 && cp <= 0x4DBF);
}

bool decode_utf8_at(std::string_view text, std::size_t& index,
                    std::uint32_t& cp) noexcept {
    const unsigned char c = static_cast<unsigned char>(text[index]);
    if (c < 0x80) {
        cp = c;
        ++index;
        return true;
    }
    std::size_t length = 0;
    std::uint32_t value = 0;
    if ((c & 0xE0) == 0xC0) {
        length = 2;
        value = c & 0x1Fu;
    } else if ((c & 0xF0) == 0xE0) {
        length = 3;
        value = c & 0x0Fu;
    } else if ((c & 0xF8) == 0xF0) {
        length = 4;
        value = c & 0x07u;
    } else {
        return false;
    }
    if (index + length > text.size()) return false;
    for (std::size_t i = 1; i < length; ++i) {
        const unsigned char cc = static_cast<unsigned char>(text[index + i]);
        if ((cc & 0xC0) != 0x80) return false;
        value = (value << 6) | (cc & 0x3Fu);
    }
    cp = value;
    index += length;
    return true;
}

// 自由文本里的裸标识符元素：ASCII 字母/下划线或 CJK 汉字开头，后续可含
// ASCII 数字。含运算符/标点/引号/`#`/`&`/括号的元素不是标识符。
bool is_bare_identifier_element(std::string_view element) {
    if (element.empty()) return false;
    std::size_t i = 0;
    bool first = true;
    while (i < element.size()) {
        std::uint32_t cp = 0;
        if (!decode_utf8_at(element, i, cp)) return false;
        if (cp < 0x80) {
            const bool alpha = (cp >= 'a' && cp <= 'z') ||
                               (cp >= 'A' && cp <= 'Z') || cp == '_';
            const bool digit = cp >= '0' && cp <= '9';
            if (first ? !alpha : !(alpha || digit)) return false;
        } else if (!is_cjk_code_point(cp)) {
            return false;
        }
        first = false;
    }
    return true;
}

// `1.5.5` / `1..2` 一类“纯数字与点、至少两个点”的非法数值元素。
bool is_malformed_numeric_multi_dot(std::string_view element) {
    bool any_digit = false;
    int dots = 0;
    for (const char c : element) {
        if (c >= '0' && c <= '9') {
            any_digit = true;
        } else if (c == '.') {
            ++dots;
        } else {
            return false;
        }
    }
    return any_digit && dots >= 2;
}

struct TextCodeScope {
    const ast::Program& program;
    const BindOptions& options;
    std::uint32_t method_index = 0;

    static bool name_in_range(const ast::Program& program, ast::Range range,
                              std::string_view name, std::uint32_t* type) {
        for (std::uint32_t i = 0; i < range.count; ++i) {
            const std::uint32_t index = range.begin + i;
            if (index >= program.vars.size()) break;
            const ast::VarDecl& var = program.vars[index];
            if (text_of(program, var.name) != name) continue;
            if (type != nullptr) *type = var.type;
            return true;
        }
        return false;
    }

    bool lookup(std::string_view name, std::uint32_t* type) const {
        if (name.empty()) return false;
        if (method_index < program.methods.size()) {
            const ast::Method& method = program.methods[method_index];
            if (name_in_range(program, method.params, name, type) ||
                name_in_range(program, method.locals, name, type)) {
                return true;
            }
            for (const ast::Assembly& assembly : program.assemblies) {
                if (assembly.tag != method.owner) continue;
                if (name_in_range(program, assembly.members, name, type)) {
                    return true;
                }
                break;
            }
        }
        if (name_in_range(program, program.globals, name, type)) return true;
        // 窗口组件名是 ECL 名称连接的一等对象（`{按钮1}` 不是未定义名）。
        const std::uint32_t owner =
            method_index < program.methods.size()
                ? program.methods[method_index].owner
                : 0;
        if (owner != 0) {
            const auto components = options.window_components.find(owner);
            if (components != options.window_components.end() &&
                components->second.find(std::string(name)) !=
                    components->second.end()) {
                if (type != nullptr) *type = 0;
                return true;
            }
        }
        if (options.window_objects.find(std::string(name)) !=
            options.window_objects.end()) {
            if (type != nullptr) *type = 0;
            return true;
        }
        return false;
    }
};

// 赋值左值名（`a ＝ …` / `a=…`）；含下标/成员/空格时不解析（保守）。
std::string text_code_assignment_target(std::string_view text) {
    std::size_t eq = std::string_view::npos;
    bool in_string = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == '"' || (c == 0xE2 && i + 2 < text.size())) {
            // ASCII 引号或全角引号（U+201C/U+201D）切换字符串状态。
            if (c == '"') {
                in_string = !in_string;
                continue;
            }
            if (static_cast<unsigned char>(text[i + 1]) == 0x80 &&
                (static_cast<unsigned char>(text[i + 2]) == 0x9C ||
                 static_cast<unsigned char>(text[i + 2]) == 0x9D)) {
                in_string = !in_string;
                i += 2;
                continue;
            }
        }
        if (in_string) continue;
        if (c == '=') {
            eq = i;
            break;
        }
        if (c == 0xEF && i + 2 < text.size() &&
            static_cast<unsigned char>(text[i + 1]) == 0xBC &&
            static_cast<unsigned char>(text[i + 2]) == 0x9D) {  // ＝
            eq = i;
            break;
        }
    }
    if (eq == std::string_view::npos) return {};
    const std::string_view lhs = trim_ascii(text.substr(0, eq));
    if (lhs.empty()) return {};
    for (const char c : lhs) {
        if (common::is_ascii_space(c) || c == '.' || c == '[' || c == '(') {
            return {};  // 成员/元素/复杂左值：不做上下文判定
        }
    }
    return std::string(lhs);
}

TextCodeArrayIssue classify_text_code_arrays(const ast::Program& program,
                                             const BindOptions& options,
                                             std::uint32_t method_index,
                                             std::string_view text) {
    TextCodeScope scope{program, options, method_index};
    bool malformed_numeric = false;
    std::size_t i = 0;
    bool in_string = false;
    while (i < text.size()) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == '\'') break;  // 注释：其后不是代码
        if (c == '"') {
            in_string = !in_string;
            ++i;
            continue;
        }
        if (c == 0xE2 && i + 2 < text.size() &&
            static_cast<unsigned char>(text[i + 1]) == 0x80 &&
            (static_cast<unsigned char>(text[i + 2]) == 0x9C ||
             static_cast<unsigned char>(text[i + 2]) == 0x9D)) {
            in_string = !in_string;
            i += 3;
            continue;
        }
        if (in_string || c != '{') {
            ++i;
            continue;
        }
        ++i;
        std::size_t element_begin = i;
        bool element_in_string = false;
        bool closed = false;
        for (; i < text.size(); ++i) {
            const char e = text[i];
            if (element_in_string) {
                if (e == '"') element_in_string = false;
                continue;
            }
            if (e == '"') {
                element_in_string = true;
                continue;
            }
            if (e == ',') {
                const std::string_view element =
                    trim_ascii(text.substr(element_begin, i - element_begin));
                if (!element.empty()) {
                    if (array_element_has_numeric_suffix_letter(element)) {
                        return TextCodeArrayIssue::kFormat42;
                    }
                    if (is_malformed_numeric_multi_dot(element)) {
                        malformed_numeric = true;
                    } else if (is_bare_identifier_element(element)) {
                        const std::string name(element);
                        if (name != "真" && name != "假" && name != "空" &&
                            !scope.lookup(name, nullptr)) {
                            return TextCodeArrayIssue::kFormat42;
                        }
                    }
                }
                element_begin = i + 1;
                continue;
            }
            if (e == '}') {
                closed = true;
                break;
            }
        }
        if (!closed) return TextCodeArrayIssue::kNone;  // 未闭合交给 14
        const std::string_view element =
            trim_ascii(text.substr(element_begin, i - element_begin));
        if (!element.empty()) {
            if (array_element_has_numeric_suffix_letter(element)) {
                return TextCodeArrayIssue::kFormat42;
            }
            if (is_malformed_numeric_multi_dot(element)) {
                malformed_numeric = true;
            } else if (is_bare_identifier_element(element)) {
                const std::string name(element);
                if (name != "真" && name != "假" && name != "空" &&
                    !scope.lookup(name, nullptr)) {
                    return TextCodeArrayIssue::kFormat42;
                }
            }
        }
        ++i;
    }
    if (!malformed_numeric) return TextCodeArrayIssue::kNone;
    // 仅在能确定“赋值目标是通用型变量”时对齐 10051；其它上下文保守保持
    // 原 14（整数数组目标 ECL 接受，见 backlog B101-D6）。
    const std::string target = text_code_assignment_target(text);
    std::uint32_t type = 0;
    if (!target.empty() && scope.lookup(target, &type) &&
        (type & 0x20000000u) == 0 && type == kTypeGeneric) {
        return TextCodeArrayIssue::kGenericTarget10051;
    }
    return TextCodeArrayIssue::kNone;
}

void push_diagnostic(BindResult& result, BindDiagnostic diagnostic) {
    if (diagnostic.severity == Severity::Error) ++result.stats.errors;
    else ++result.stats.warnings;
    result.diagnostics.push_back(std::move(diagnostic));
}

BindDiagnostic make_text_code_diagnostic(const ast::Program& program,
                                         const BindOptions& options,
                                         const ast::Stmt& stmt,
                                         std::string code, std::string name,
                                         std::string message) {
    BindDiagnostic diagnostic;
    diagnostic.code = std::move(code);
    diagnostic.name = std::move(name);
    diagnostic.message = std::move(message);
    diagnostic.file = stmt.loc.file_id != 0
                          ? text_of(program, stmt.loc.file_id)
                          : options.source_name;
    diagnostic.line = stmt.loc.line;
    diagnostic.column = stmt.loc.column;
    diagnostic.code_offset = stmt.offset;
    diagnostic.severity = Severity::Error;
    return diagnostic;
}

}  // namespace

void expand_text_code_syntax(ast::Program& program,
                             const BindOptions& options, BindResult& result,
                             TextCodeExpansion& expansion) {
    if (options.tolerant) return;  // t2e/e2t 容错不展开（输出不变）。
    std::unordered_set<std::uint32_t> imported(
        options.imported_method_tags.begin(), options.imported_method_tags.end());
    std::vector<TextCodeSite> sites;
    for (std::uint32_t i = 0; i < program.methods.size(); ++i) {
        const std::uint32_t tag = program.methods[i].tag;
        if (!imported.empty() && imported.find(tag) != imported.end()) {
            continue;
        }
        // 0x0C 模块记录空间内的实现体/声明桩不是消费者源码：`.e` 的模块
        // 实现可能带解析器缺口文本行，保持原样（导入阶段另有汇总口径）。
        // 导入器内部化的隐藏方法（`__ecmod*_m_*`）同理。
        if (tag != 0 && tag_in_module_record_space(tag)) continue;
        if (ast::string_at(program, program.methods[i].name).rfind(
                "__ecmod", 0) == 0) {
            continue;
        }
        collect_text_code_sites(program, program.methods[i].body, i, sites);
    }
    if (sites.empty()) return;
    expansion.ref_begin =
        static_cast<std::uint32_t>(program.arena.refs.size() + 1);
    ast::AstBuilder builder(program.arena);
    const auto add_empty = [&](const ast::Stmt& original) {
        ast::Stmt empty;
        empty.kind = ast::StmtKind::Empty;
        empty.loc = original.loc;
        return builder.add_stmt(empty);
    };
    for (const TextCodeSite& site : sites) {
        const ast::Stmt* original = ast::stmt_at(program, site.stmt);
        if (original == nullptr) continue;
        const std::string text(ast::string_at(program, original->text));
        if (is_synthetic_compact_assign_text(text)) {
            ++expansion.skipped;
            continue;
        }
        const ast::SourceLoc loc = original->loc;
        const std::string_view trimmed = trim_ascii(text);
        ast::StmtId replacement = 0;
        if (trimmed.empty() || trimmed.front() == '\'') {
            // ECL 把空行/注释行当无代码；不产生诊断。
            replacement = add_empty(*original);
            ++expansion.skipped;
        } else {
            // B101 S2：常数集上下文分类必须先于语法解析——`{abc}` 能被
            // 解析成变量引用，但 ECL 在预处理阶段就报 42；`{1.5.5}` 在
            // 通用型目标下报 10051。
            const TextCodeArrayIssue array_issue = classify_text_code_arrays(
                program, options, site.method_index, text);
            if (array_issue != TextCodeArrayIssue::kNone) {
                replacement = add_empty(*original);
                const bool format_error =
                    array_issue == TextCodeArrayIssue::kFormat42;
                push_diagnostic(
                    result,
                    make_text_code_diagnostic(
                        program, options, *original,
                        format_error ? "ECL_42" : "ECL_10051", text,
                        format_error
                            ? "错误(42): 常数集定义串格式错误。"
                            : "错误(10051): “赋值”库命令的参数“被赋值"
                              "的变量或变量数组”需要直接提供数组或非数组"
                              "变量。"));
                ++expansion.syntax_errors;
            } else {
                const text::TextCodeLineResult parsed =
                    text::parse_text_code_line(program, text, loc);
                if (parsed.parsed) {
                    replacement = parsed.stmt;
                    expansion.statements.push_back(
                        {replacement, site.method_index});
                    ++expansion.expanded;
                } else {
                    replacement = add_empty(*original);
                    // B101 D4：`{1.5f}` 一类常数集词法错误 ECL 报 42（含
                    // `{"a",1.5f}`、`{1}＋{1.5f}`）；其余非法行仍是 14。
                    const bool array_constant_error =
                        text_code_array_constant_error(text);
                    push_diagnostic(
                        result,
                        make_text_code_diagnostic(
                            program, options, *original,
                            array_constant_error ? "ECL_42" : "ECL_14", text,
                            array_constant_error
                                ? "错误(42): 常数集定义串格式错误。"
                                : "错误(14): 存在无效的字符、名称、运算符或"
                                  "表达式。"));
                    ++expansion.syntax_errors;
                }
            }
        }
        if (replacement != 0 &&
            site.child_index < program.arena.stmt_children.size()) {
            program.arena.stmt_children[site.child_index] = replacement;
        }
    }
    expansion.ref_end =
        static_cast<std::uint32_t>(program.arena.refs.size());
}

void bind_expanded_text_code(ast::Program& program,
                             const BindOptions& options, BindResult& result,
                             TextCodeExpansion& expansion) {
    if (expansion.statements.empty()) return;
    std::vector<std::pair<ast::StmtId, std::uint32_t>> statements;
    statements.reserve(expansion.statements.size());
    for (const TextCodeExpansion::Statement& item : expansion.statements) {
        statements.emplace_back(item.stmt, item.method_index);
    }
    Symbols symbols;
    BindStats stats;
    std::vector<BindDiagnostic> declaration_diagnostics;
    if (!symbols.build(program, options, stats, declaration_diagnostics)) {
        return;
    }
    // `.e` 消费者把模块公开方法写成 19B 声明桩（TAG 在 preserved_tags，
    // owner/attr 仍为消费者侧）。Symbols::build 会把这些“已导入但非公开位”
    // 的方法从按名表中排除，但 ECL 的名称连接仍按模块导出名解析 TextCode
    // 里的调用（b101 p2 实测：两个模块同名桩 → 取最后一个模块）。仅在
    // 本窄口径绑定里补回这些声明的按名候选；不改变 check/exe 的常规口径。
    std::unordered_set<std::uint32_t> preserved(options.preserved_tags.begin(),
                                                options.preserved_tags.end());
    for (std::uint32_t i = 0; i < program.methods.size(); ++i) {
        const ast::Method& method = program.methods[i];
        if (method.tag == 0 || preserved.find(method.tag) == preserved.end()) {
            continue;
        }
        const std::string name = text_of(program, method.name);
        if (name.empty() || is_hidden_internal_name(name)) continue;
        std::vector<std::uint32_t>& candidates = symbols.method_names[name];
        if (std::find(candidates.begin(), candidates.end(), i) ==
            candidates.end()) {
            candidates.push_back(i);
        }
    }
    const std::size_t before = result.diagnostics.size();
    // P6：`窗口程序集` 内裸窗口属性名（`标题 = "W"`）在 TextCode 展开后
    // 需要与主 bind 相同的隐式接收者改写。主 bind 已处理过原 AST（已绑定
    // ref 被扫描器跳过），这里只命中本次展开新增的未绑定引用。
    rewrite_implicit_receivers(program, symbols);
    // B101：先把展开语句里的窗口对象/控件/菜单接收者写进 AST（ECL 名称
    // 连接是一等接收者；ecxx 的 Symbols 不含窗口组件）。控件属性/成员命令
    // 由 binder 按 control_types 解析；只遍历展开子树，正常 `.e` 零开销。
    prebind_text_code_window_refs(program, symbols, options, statements);
    run_binder_for_statements(program, symbols, options, result, statements,
                              expansion.ref_begin, expansion.ref_end);
    // 展开语句的 `#常量`/`&方法` 在 parse_text_code_line 里是 RefExpr；
    // 主 bind 的 RefExpr→Literal 归一化只覆盖展开前已存在的表达式，
    // 展开新增的 ref 需在这里补做，否则 FromE/codegen 会把常量当变量
    // （`codegen not implemented for reference Constant`）。只处理本次
    // 展开新增的 ref 区间，正常 `.e` 路径零影响。
    for (ast::Expr& expr : program.arena.exprs) {
        if (expr.kind != ast::ExprKind::RefExpr) continue;
        if (expr.ref < expansion.ref_begin || expr.ref >= expansion.ref_end) {
            continue;
        }
        const ast::Ref* ref = ast::ref_at(program, expr.ref);
        if (ref == nullptr || ref->bound == 0) continue;
        switch (ref->kind) {
            case ast::RefKind::Constant:
                expr.kind = ast::ExprKind::Literal;
                expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Const);
                expr.source = 0;
                break;
            case ast::RefKind::LibConst:
                expr.kind = ast::ExprKind::Literal;
                expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::LibConst);
                expr.u32b = ref->tag;
                expr.source = 0;
                break;
            case ast::RefKind::SubPtr:
                expr.kind = ast::ExprKind::Literal;
                expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::SubPtr);
                expr.source = 0;
                break;
            default:
                break;
        }
    }
    // ECL 名称连接错误码：命令/DLL 名 → 37，变量名 → 30，对象成员 → 34
    // （docs/reference/b101-consumer-diag-probes.md §4.2、
    // b101-textcode-window.md §2.2 实测）。
    for (std::size_t i = before; i < result.diagnostics.size(); ++i) {
        BindDiagnostic& diagnostic = result.diagnostics[i];
        if (diagnostic.code != kNotFound) continue;
        if (diagnostic.ref_kind == ast::RefKind::Variable) {
            diagnostic.code = "ECL_30";
            diagnostic.message = "错误(30): 找不到指定的变量名称“" +
                                 diagnostic.name + "”。";
        } else if (diagnostic.ref_kind == ast::RefKind::Member) {
            diagnostic.code = "ECL_34";
            diagnostic.message = "错误(34): 找不到指定的对象成员名称“" +
                                 diagnostic.name + "”。";
        } else {
            diagnostic.code = "ECL_37";
            diagnostic.message =
                "错误(37): 找不到指定的命令／子程序／Dll命令调用名称“" +
                diagnostic.name + "”。";
        }
    }
    // B101：窗口组件名是 ECL 名称连接的一等接收者。ecxx 的 Symbols 不含
    // 窗口控件，`按钮1.不存在的属性` 会先报变量未找到(30)，再报接收者类型
    // 未知；ECL 对同一 `.e` 实测报 `错误(34): 找不到指定的对象成员名称
    // “不存在的属性”。`（docs/reference/b101-gate-failures.md §1）。仅当
    // 方法 owner 是该窗口程序集且变量名确为控件/菜单/窗口名时合并这两条，
    // 其余未知变量仍保持 ECL_30。
    if (!options.window_component_names.empty() &&
        before < result.diagnostics.size()) {
        const std::size_t count = result.diagnostics.size();
        std::vector<std::uint8_t> drop(count, 0);
        bool any_drop = false;
        for (std::size_t i = before; i < count; ++i) {
            BindDiagnostic& variable = result.diagnostics[i];
            if (drop[i] || variable.code != "ECL_30" ||
                variable.ref_kind != ast::RefKind::Variable) {
                continue;
            }
            if (variable.method_index >= program.methods.size()) continue;
            const auto found = options.window_component_names.find(
                program.methods[variable.method_index].owner);
            if (found == options.window_component_names.end()) continue;
            if (std::find(found->second.begin(), found->second.end(),
                          variable.name) == found->second.end()) {
                continue;
            }
            std::size_t match = count;
            for (std::size_t j = before; j < count; ++j) {
                if (j == i || drop[j]) continue;
                const BindDiagnostic& member = result.diagnostics[j];
                if (member.code != kReceiverUnknown ||
                    member.ref_kind != ast::RefKind::Member) {
                    continue;
                }
                if (member.method_tag != variable.method_tag ||
                    member.code_offset < variable.code_offset) {
                    continue;
                }
                if (match == count ||
                    member.code_offset <
                        result.diagnostics[match].code_offset) {
                    match = j;
                }
            }
            if (match == count) continue;
            drop[i] = 1;
            any_drop = true;
            BindDiagnostic& member = result.diagnostics[match];
            member.code = "ECL_34";
            member.message = "错误(34): 找不到指定的对象成员名称“" +
                             member.name + "”。";
            member.reason.clear();
            if (result.stats.errors != 0) --result.stats.errors;
        }
        if (any_drop) {
            std::vector<BindDiagnostic> kept;
            kept.reserve(count);
            for (std::size_t i = 0; i < count; ++i) {
                if (!drop[i]) kept.push_back(std::move(result.diagnostics[i]));
            }
            result.diagnostics = std::move(kept);
        }
    }
}

bool is_ec_consumer_name_link_error(std::string_view code) noexcept {
    return code == kInheritedVariableNotFound ||
           code == kInheritedMemberNotFound || code == kEmptyDataType;
}

bool is_module_source_fatal(std::string_view code) noexcept {
    // B101 D5：程序类型 1000 的模块源在 ECL 模块编译期（`make -p`）即
    // 致命，`ec` 写侧必须拒绝产出 `.ec`：
    //   - 消费者名称连接错误（10006/10008/10013，原有口径）；
    //   - 数组命令实参错误 10050/10051/10052：ECL 实测 k1（公开方法未
    //     被调用）rc=-5 10050，ecxx 此前 rc=0 仍写 `.ec`（b101-diag-text-
    //     parity §2.2/§7.5）。检查根由 `BindOptions::dll_project` 扩展到
    //     程序类型 1000，公开方法体因此可达。
    //   - 10044：B101 S1 实测（tmp/b101-static-probe §2）公开方法体内
    //     `i ＝ "x"`（无调用者）ECL `make -p` 即 rc=-5；私有未调用方法
    //     不检查。检查根同样是“程序类型 1000 的公开导出方法”，因此该码
    //     只可能来自模块公开根（`run_module_array_root_check` 的扩展集）。
    //   - B104：模块源内部重复 DLL 命令/数据类型（10131/10129）会让 ECL
    //     模块 `make` 静默不写 `.ec`（rc=0 无产物，§3.3）；公开重复还会让
    //     真实消费者在“检查重复名称”阶段 10131/10129 失败。ec 写侧比
    //     ECL 的静默失败更明确：直接 rc=3、不写产物。私有重复同样拒绝，
    //     与 ECL `make` 不产出坏模块一致（§8.3）。
    //   - T15：重复子程序/方法（10128）与重复全局变量（10134）在 ECL 模块
    //     `make` 下同样不产出 `.ec`（b104 §3.3 模块表），尽管消费者导入
    //     可接受（§6）。因此写侧一并对齐拒绝。注意：常量重复当前复用通用
    //     `DECL_DUPLICATE`（无独立 ECL 码），不在本集合内——若纳入会波及
    //     程序集/成员/窗口名等其它 DECL_DUPLICATE 场景，超出 b104 口径。
    return code == "ECL_10019" || is_ec_consumer_name_link_error(code) ||
           code == "ECL_10050" ||
           code == "ECL_10051" || code == "ECL_10052" ||
           code == "ECL_10044" || code == "ECL_10131" ||
           code == "ECL_10129" || code == "ECL_10128" ||
           code == "ECL_10134" || code == "ECL_10133" ||
           code == "ECL_10135" || code == "ECL_10137" ||
           // 2026-12-03：DLL 命令与子程序同名（DLL 命令等价于全局静态
           // 方法）是声明期致命错误，模块写侧同样拒绝产出 `.ec`。
           code == "DECL_DLL_METHOD_DUPLICATE";
}
const char* diagnostic_code_not_found() noexcept { return kNotFound; }
const char* diagnostic_code_ambiguous() noexcept { return kAmbiguous; }
const char* diagnostic_code_receiver_unknown() noexcept {
    return kReceiverUnknown;
}
const char* diagnostic_code_decl_duplicate() noexcept { return kDeclDuplicate; }
const char* diagnostic_code_decl_cycle() noexcept { return "DECL_CYCLE"; }
const char* diagnostic_code_decl_base_not_found() noexcept {
    return "DECL_BASE_NOT_FOUND";
}
const char* diagnostic_code_tag_duplicate() noexcept { return kTagDuplicate; }
const char* diagnostic_code_tag_kind() noexcept { return kTagKind; }
const char* diagnostic_code_tag_invalid() noexcept { return kTagInvalid; }
const char* diagnostic_code_tag_range() noexcept { return kTagRange; }
const char* diagnostic_code_arg_count_too_few() noexcept { return kArgTooFew; }
const char* diagnostic_code_arg_count_too_many() noexcept { return kArgTooMany; }
const char* diagnostic_code_arg_ref_required() noexcept {
    return kArgRefRequired;
}
const char* diagnostic_code_arg_array_required() noexcept {
    return kArgArrayRequired;
}
const char* diagnostic_code_arg_type_mismatch() noexcept {
    return kArgTypeMismatch;
}
}  // namespace ecxx::bind
