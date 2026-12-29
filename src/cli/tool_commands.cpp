#include "cli/cli_internal.h"

#include "cli/cli_json.h"
#include "text/gbk_text_check.h"

#include <optional>

namespace ecxx::cli {


common::json::Value bind_diagnostic_json(
    const bind::BindDiagnostic& diagnostic) {
    using common::json::Value;
    Value item = Value::object();
    item.set("code", Value::string(diagnostic.code));
    item.set("severity", Value::string(diagnostic.severity ==
                                                bind::Severity::Error
                                            ? "error"
                                            : "warning"));
    item.set("name", Value::string(diagnostic.name));
    item.set("message", Value::string(diagnostic.message));
    item.set("reason", diagnostic.reason.empty()
                           ? Value::null()
                           : Value::string(diagnostic.reason));
    item.set("file", diagnostic.file.empty()
                         ? Value::null()
                         : Value::string(diagnostic.file));
    item.set("path", diagnostic.path.empty()
                         ? Value::null()
                         : Value::string(diagnostic.path));
    item.set("line", json_uint(diagnostic.line));
    item.set("column", json_uint(diagnostic.column));
    // txt 的 code_offset 即文件字节偏移；.e 为方法内偏移。
    item.set("byte_offset", json_uint(diagnostic.code_offset));
    item.set("method_tag", json_uint(diagnostic.method_tag));
    item.set("code_offset", json_uint(diagnostic.code_offset));
    item.set("ref_kind", Value::string(ast::ref_kind_name(diagnostic.ref_kind)));
    Value candidates = Value::array();
    candidates.items().reserve(diagnostic.candidates.size());
    for (const bind::Candidate& candidate : diagnostic.candidates) {
        Value entry = Value::object();
        entry.set("kind", Value::string(candidate.kind));
        entry.set("name", Value::string(candidate.name));
        entry.set("tag", json_uint(candidate.tag));
        entry.set("lib", json_uint(candidate.lib));
        entry.set("owner", Value::string(candidate.owner));
        entry.set("detail", Value::string(candidate.detail));
        candidates.push(std::move(entry));
    }
    item.set("candidates", std::move(candidates));
    return item;
}


// C88/C94/B98：BIND_STATEMENT_LIB_ARG 仅用于“实参类型无法静态确定”的
// 语句型库命令实参。B98 方案 A 起，实参确为语句型（8B {code, env}）与
// 逻辑/整数/文本/字节集等简单实际类型都放行（check 返回 rc=0）。剩余
// 该诊断仍按任务书让 check 返回 rc=3；其它绑定诊断沿用既有 rc 0/1。
int check_diagnostic_exit_code(const bind::BindResult& result, int code) {
    // C97-1 / B98：`&方法` 目标形参（ECL 10060/10061/10063）与
    // `v ＝ v × 1` 的自赋值（ECL 10092）都是取地址/编译期硬错误，check
    // 也返回 rc=3，与 exe 一致。
    if (result.count("BIND_STATEMENT_LIB_ARG") != 0) return 3;
    if (result.count("ECL_10060") != 0) return 3;
    if (result.count("ECL_10061") != 0) return 3;
    // B116：`&方法` 目标返回非基本数据类型（ECL 10062）同属取地址硬错误。
    if (result.count("ECL_10062") != 0) return 3;
    if (result.count("ECL_10063") != 0) return 3;
    if (result.count("ECL_10092") != 0) return 3;
    // B99 Q3：语句型形参传整个数组/结构（ECL 10024）是编译期硬错误，
    // check 与 exe 同码 rc=3。
    if (result.count("ECL_10024") != 0) return 3;
    // B99 Q2：`×/÷/＼/％/－` 的非数值操作数（ECL 10044）是编译期硬错误，
    // 与 exe 同码 rc=3；该诊断单独标记 hard_error，避免把普通
    // 10044（赋值/返回类型不匹配）的既有 check rc=1 语义一并改掉。
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.hard_error) return 3;
    }
    return code;
}


void append_module_type_member_array_errors(
    const bind::ModuleImportResult& imported, bind::BindResult& result) {
    for (const bind::ModuleNameLinkDiagnostic& link :
         imported.type_member_array_errors) {
        bind::BindDiagnostic diagnostic;
        diagnostic.code = link.code;
        diagnostic.name = link.name;
        diagnostic.message = link.message;
        diagnostic.reason = link.reason;
        diagnostic.file = link.file;
        diagnostic.line = link.line;
        diagnostic.column = link.column;
        diagnostic.code_offset = link.code_offset;
        diagnostic.severity = bind::Severity::Error;
        ++result.stats.errors;
        result.diagnostics.push_back(std::move(diagnostic));
    }
}


void append_module_name_link_diagnostics(
    const bind::ModuleImportResult& imported, bind::BindResult& result) {
    for (const bind::ModuleNameLinkDiagnostic& link :
         imported.name_link_diagnostics) {
        bind::BindDiagnostic diagnostic;
        diagnostic.code = link.code;
        diagnostic.name = link.name;
        diagnostic.message = link.message;
        diagnostic.reason = link.reason;
        diagnostic.ref_kind = link.ref_kind;
        diagnostic.file = link.file;
        diagnostic.line = link.line;
        diagnostic.column = link.column;
        diagnostic.method_tag = link.method_tag;
        diagnostic.code_offset = link.code_offset;
        diagnostic.severity = bind::Severity::Error;
        ++result.stats.errors;
        result.diagnostics.push_back(std::move(diagnostic));
    }
}


int print_check_result(const bind::BindResult& result, std::string_view input,
                       std::string_view kind, std::string_view elapsed_label,
                       double elapsed, bool json_output,
                       const model::WindowObjectSet* windows,
                       std::ostream& out) {
    if (json_output) {
        using common::json::Value;
        Value root = Value::object();
        root.set("schema", Value::string("ecxx-check/1"));
        root.set("input", Value::string(std::string(input)));
        root.set("kind", Value::string(std::string(kind)));
        root.set("ok", Value::boolean(result.ok()));
        root.set("errors", json_uint(result.stats.errors));
        root.set("warnings", json_uint(result.stats.warnings));
        root.set("module_symbols",
                 json_uint(result.count("BIND_MODULE_SYMBOL")));
        root.set("not_found",
                 json_uint(result.count(bind::diagnostic_code_not_found())));
        Value stats = Value::object();
        stats.set("assemblies", json_uint(result.stats.assemblies));
        stats.set("methods", json_uint(result.stats.methods));
        stats.set("variables", json_uint(result.stats.variables));
        stats.set("constants", json_uint(result.stats.constants));
        stats.set("types", json_uint(result.stats.types));
        stats.set("dlls", json_uint(result.stats.dlls));
        stats.set("libraries", json_uint(result.stats.libraries));
        stats.set("library_commands", json_uint(result.stats.library_commands));
        stats.set("library_constants", json_uint(result.stats.library_constants));
        stats.set("refs", json_uint(result.stats.refs));
        stats.set("bound", json_uint(result.stats.bound));
        stats.set("tags", json_uint(result.stats.tags_assigned));
        root.set("stats", std::move(stats));
        Value diagnostics = Value::array();
        diagnostics.items().reserve(result.diagnostics.size());
        for (const bind::BindDiagnostic* diagnostic : sorted_diagnostics(result)) {
            diagnostics.push(bind_diagnostic_json(*diagnostic));
        }
        root.set("diagnostics", std::move(diagnostics));
        if (windows != nullptr) {
            root.set("window_objects", json_uint(windows->objects.size()));
            root.set("window_bound", json_uint(windows->bound_objects));
            root.set("window_events", json_uint(windows->events.size()));
            root.set("window_missing", json_uint(windows->missing_events));
            Value window_diagnostics = Value::array();
            window_diagnostics.items().reserve(windows->diagnostics.size());
            for (const model::WindowDiagnostic& diagnostic :
                 windows->diagnostics) {
                Value item = Value::object();
                item.set("code", Value::string(diagnostic.code));
                item.set("window",
                         json_uint(diagnostic.window_object_index));
                item.set("event", json_uint(diagnostic.event_index));
                item.set("tag", json_uint(diagnostic.tag));
                item.set("message", Value::string(diagnostic.message));
                window_diagnostics.push(std::move(item));
            }
            root.set("window_diagnostics", std::move(window_diagnostics));
        }
        out << common::json::serialize(root, 2) << "\n";
        return check_diagnostic_exit_code(
            result,
            result.ok() && (windows == nullptr || windows->ok()) ? 0 : 1);
    }

    out << "check: input=" << input << " kind=" << kind
        << " errors=" << result.stats.errors
        << " warnings=" << result.stats.warnings
        << " module_symbols=" << result.count("BIND_MODULE_SYMBOL")
        << " not_found=" << result.count(bind::diagnostic_code_not_found())
        << " refs=" << result.stats.refs << " bound=" << result.stats.bound
        << " tags=" << result.stats.tags_assigned << "\n";
    print_bind_diagnostics(result, out);
    if (windows != nullptr) {
        out << "check: window_objects=" << windows->objects.size()
            << " window_bound=" << windows->bound_objects
            << " window_events=" << windows->events.size()
            << " window_missing=" << windows->missing_events
            << " window_unknown_targets=" << windows->unknown_targets
            << " window_name_conflicts=" << windows->name_conflicts
            << " window_assembly_missing=" << windows->assembly_missing
            << " window_ok=" << (windows->ok() ? "yes" : "no") << "\n";
        for (const model::WindowDiagnostic& diagnostic :
             windows->diagnostics) {
            out << "window_diag\t" << diagnostic.code
                << "\twindow=" << diagnostic.window_object_index
                << "\tevent=" << diagnostic.event_index << "\ttag="
                << hex_u32(diagnostic.tag) << '\t'
                << diagnostic.message << "\n";
        }
    }
    out << "check: " << elapsed_label << "=" << std::fixed
        << std::setprecision(3) << elapsed << "ms\n";
    return check_diagnostic_exit_code(
        result, result.ok() && (windows == nullptr || windows->ok()) ? 0 : 1);
}


// check 早期失败（输入不存在/解析/资源/图片/绑定前置）在 --json 下也必须
// 输出一个合法 `ecxx-check/1` 对象：stdout 只有该 JSON，人类日志进 stderr。
// 非 JSON 模式保持原有 stderr 文案与 rc=3。
std::string_view classify_check_failure_code(std::string_view message) {
    if (message.find("工程目录不存在") != std::string_view::npos ||
        message.find("不是目录") != std::string_view::npos ||
        message.find("open failed") != std::string_view::npos) {
        return "INPUT_NOT_FOUND";
    }
    if (message.find("窗口图片引用失败") != std::string_view::npos) {
        return "RESOURCE_IMAGE_MISSING";
    }
    if (message.find("资源校验失败") != std::string_view::npos) {
        return "RESOURCE_MISSING";
    }
    if (message.find("显式 TAG 引用不允许") != std::string_view::npos) {
        return "EXPLICIT_TAG_REF";
    }
    return "CHECK_INPUT_ERROR";
}

int report_check_early_failure(std::string_view input, std::string_view kind,
                               std::string_view code,
                               const std::string& message, bool json_output,
                               std::ostream& out, std::ostream& err) {
    err << kProgramName << ": check: " << message << "\n";
    if (!json_output) return 3;
    using common::json::Value;
    Value root = Value::object();
    root.set("schema", Value::string("ecxx-check/1"));
    root.set("input", Value::string(std::string(input)));
    root.set("kind", Value::string(std::string(kind)));
    root.set("ok", Value::boolean(false));
    root.set("errors", json_uint(1));
    root.set("warnings", json_uint(0));
    root.set("module_symbols", json_uint(0));
    root.set("not_found", json_uint(0));
    Value stats = Value::object();
    for (const char* key :
         {"assemblies", "methods", "variables", "constants", "types", "dlls",
          "libraries", "library_commands", "library_constants", "refs",
          "bound", "tags"}) {
        stats.set(key, json_uint(0));
    }
    root.set("stats", std::move(stats));
    Value diagnostics = Value::array();
    Value item = Value::object();
    item.set("code", Value::string(std::string(code)));
    item.set("severity", Value::string("error"));
    item.set("name", Value::string(""));
    item.set("message", Value::string(message));
    item.set("reason", Value::null());
    item.set("file", Value::null());
    item.set("path", Value::null());
    item.set("line", json_uint(0));
    item.set("column", json_uint(0));
    item.set("byte_offset", json_uint(0));
    item.set("method_tag", json_uint(0));
    item.set("code_offset", json_uint(0));
    item.set("ref_kind", Value::string(ast::ref_kind_name(ast::RefKind::Variable)));
    item.set("candidates", Value::array());
    diagnostics.push(std::move(item));
    root.set("diagnostics", std::move(diagnostics));
    out << common::json::serialize(root, 2) << "\n";
    return 3;
}


// form.json 诊断并入 check 结果：属性/字体/版本等可回退问题按
// FormJsonDiagnostic::fatal 归为 warning/error；事件方法无法解析属本次
// 新增的结构性 error（t2e 同口径拒绝写出）。
void append_form_json_diagnostics(const text::ParseTxtProject& project,
                                  bind::BindResult& result) {
    const auto append = [&](bool fatal, std::string code, std::string file,
                            std::string path, std::string message) {
        bind::BindDiagnostic diagnostic;
        diagnostic.code = std::move(code);
        diagnostic.file = std::move(file);
        diagnostic.path = std::move(path);
        diagnostic.line = 1;
        diagnostic.message = std::move(message);
        diagnostic.severity =
            fatal ? bind::Severity::Error : bind::Severity::Warning;
        if (fatal) {
            ++result.stats.errors;
        } else {
            ++result.stats.warnings;
        }
        result.diagnostics.push_back(std::move(diagnostic));
    };
    for (const text::FormJsonDiagnostic& item : project.form_diagnostics) {
        append(item.fatal, item.fatal ? "FORM_JSON" : "FORM_PROPERTY",
               item.file, item.path, item.message);
    }
    std::vector<std::string> class_names;
    std::vector<std::string> files;
    class_names.reserve(project.windows.size());
    files.reserve(project.windows.size());
    for (const text::ParseTxtWindow& window : project.windows) {
        class_names.push_back(window.class_name);
        files.push_back(window.relative_path);
    }
    for (const FormEventMethodIssue& issue : unresolved_form_event_methods(
             project.program, project.window_set, class_names, files)) {
        append(true, "FORM_EVENT_METHOD", issue.file, issue.path,
               issue.message);
    }
}


int check_directory_command(std::string_view directory, bool json_output,
                            std::ostream& out, std::ostream& err,
                            bool module_decls = false,
                            const std::vector<std::string>& module_dirs = {},
                            bool tolerate_missing_resource = false,
                            bool lossy_gbk = false) {
    const auto start = std::chrono::steady_clock::now();
    // `--lossy-gbk`：解析/绑定期所有 UTF-8 → GBK 字段有损替换为 '?'；
    // 默认严格（扫描后 rc=3）。
    std::optional<common::GbkLossyScope> lossy_scope;
    if (lossy_gbk) lossy_scope.emplace(true);
    text::ParseTxtOptions parse_options;
    parse_options.module_declarations = module_decls;
    parse_options.tolerate_missing_resource = tolerate_missing_resource;
    // 用户决策：文本代码不得依赖显式 TAG，必须使用窗口/控件/声明名称。
    parse_options.reject_explicit_tags = true;
    // R30-R4 T2：--module-dir 透传给 parse_txt（零常量模块解析）与导入。
    parse_options.module_search_dirs = module_dirs;
    // R12：check 与 t2e/exe 共用同一条模块预载通路，成员名/类型码在
    // resolve_pending 前可见（此前 check 完全不导入配置模块）。
    bind::BindOptions options;
    options.project_dir = std::string(directory);
    bind::ModuleImportOptions module_options;
    module_options.search_dirs = module_dirs;
    bind::ModuleImportResult imported;
    bool preloaded = false;
    parse_options.preload_modules =
        [&](ast::Program& program,
            const std::vector<text::ModuleSpec>& specs,
            std::string_view module_project_dir) {
            preloaded = true;
            return import_configured_modules(program, specs,
                                             module_project_dir, options,
                                             &imported, err, false,
                                             &module_options);
        };
    auto parsed = text::parse_txt(directory, parse_options);
    if (!parsed.ok()) {
        const std::string message = parsed.status().to_string();
        return report_check_early_failure(
            directory, "txt", classify_check_failure_code(message), message,
            json_output, out, err);
    }
    text::ParseTxtProject& project = parsed.value();
    // GBK 可表示性（与 t2e 共用扫描/文案）：严格失败 rc=3；--lossy-gbk
    // 时告警并继续（parse/bind 期转换已按有损作用域处理）。lossy 警告
    // 计入 check 的 warnings 统计（人类 summary 与 --json 一致）。
    std::size_t gbk_lossy_warnings = 0;
    {
        const text::GbkTextScan gbk_scan = text::scan_gbk_text(
            project.program, &project.window_set, &project.meta,
            &project.windows);
        if (!gbk_scan.empty() && !lossy_gbk) {
            std::string message =
                text::format_gbk_issue_line(gbk_scan.issues.front());
            if (gbk_scan.issues.size() > 1) {
                message += "；另有 " +
                           std::to_string(gbk_scan.issues.size() - 1) +
                           " 个文本字段含 GBK 无法表示的字符";
            }
            message += "。目标 .e/PE 文本必须为 GBK；请改用 ASCII/GBK "
                       "字符，或加 --lossy-gbk 有损替换为 '?'";
            return report_check_early_failure(directory, "txt",
                                              "GBK_UNENCODABLE", message,
                                              json_output, out, err);
        }
        if (!gbk_scan.empty()) {
            text::print_gbk_lossy_warnings(err, "check", gbk_scan);
            gbk_lossy_warnings = gbk_scan.issues.size();
        }
    }
    // B101f：DLL 工程（程序类型 2）的公开导出方法必须作为检查根。
    options.dll_project = project.meta.program_type == 2;
    // B101 D5：易模块工程（程序类型 1000）的公开方法也是 ECL 编译根；
    // 只做数组命令实参错误的窄口径检查（依赖签名恢复不完整，不能把
    // 公开方法并入常规检查根，见 BindOptions::module_project）。
    options.module_project = project.meta.program_type == 1000;
    // 防御性回退（strict / 预载未执行）；默认路径已在 parse 内导入。
    if (!preloaded && !project.strict && !module_decls) {
        if (auto status = import_configured_modules(
                project.program, project.meta.modules, directory, options,
                &imported, err, false, &module_options);
            !status.ok()) {
            const std::string message = status.to_string();
            return report_check_early_failure(
                directory, "txt", "MODULE_IMPORT_FAILED", message, json_output,
                out, err);
        }
    }

    // 与 t2e 同一套窗口/控件预绑定（W25/P1）：控件名不是变量/参数，
    // 必须在 bind 前绑定，否则 `按钮1.标题` 等会报 BIND_NOT_FOUND。
    prebind_txt_window_controls(project, directory, "check", err);
    // 用户决策（2026-11-21）：窗口/控件/属性同名一律编译报错。把 form
    // 窗口分组填进 BindOptions，由 Symbols::build 统一判重（check/exe 同码）。
    fill_window_text_code_bindings(project.window_set, options);
    for (std::size_t i = 0;
         i < options.window_component_groups.size() &&
         i < project.windows.size();
         ++i) {
        options.window_component_groups[i].source_file =
            common::path_join(directory, project.windows[i].relative_path);
    }
    // B100 R6 Q1：被可达 `载入 (窗口X)` 引用的窗口的事件方法是检查根。
    // 事件表延迟构建（方法 TAG 由 bind 分配后才能解析方法名）。
    std::vector<std::string> window_class_names;
    window_class_names.reserve(project.windows.size());
    for (const text::ParseTxtWindow& window : project.windows) {
        window_class_names.push_back(window.class_name);
    }
    options.window_event_methods = make_txt_window_event_method_lookup(
        project.program, project.window_set, window_class_names, directory);
    // B123：事件方法的空白 `返回 ()` ECL 接受（返回类型来自事件签名）。
    options.event_method_tags = make_event_method_predicate(
        options.window_event_methods, project.window_set);
    // 文本工程统一走 bind_txt_program：它保留 parse_txt 预分配的类程序集
    // TAG（0x49）并恢复公开位；直接 bind_program 会把类 TAG 重排后丢失
    // 成员命令解析（check <dir> 与 check <file.e> 诊断不一致）。
    auto bound = bind_txt_program(project, options);
    if (!bound.ok()) {
        const std::string message = bound.status().to_string();
        return report_check_early_failure(
            directory, "txt", "BIND_FAILED", message, json_output, out, err);
    }
    bind::BindResult& result = bound.value();
    // `--lossy-gbk` 的有损替换告警已逐条打印，计入 warnings 统计，保证
    // `check: … warnings=N` 与 `check --json` 的 warnings 和告警条数一致。
    result.stats.warnings += gbk_lossy_warnings;
    // 用户源码与导入模块类型的成员数组维长 0（ECL_10019）。
    bind::check_type_member_arrays(project.program, result);
    append_module_type_member_array_errors(imported, result);
    // B101：空数据类型 10013 覆盖本地与模块导入的公开类型（导入已完成）。
    bind::check_empty_data_types(project.program, result);
    // B101：导入模块方法体的祖先成员名称连接（binder 对导入方法早退，
    // 只有窄口径复核能产生该诊断）。只扫 imported_method_tags/classes，
    // 不改动 t2e 容错路径。
    bind::check_imported_name_link(project.program, options, result);
    // B101：模块 `.ec` 自身（含未并入消费者的非公开类）的 10006/10008：
    // ECL 在导入期即拒绝，消费者 check 必须同码报错。
    append_module_name_link_diagnostics(imported, result);
    // form.json 属性/事件诊断：check 必须提前拦截 t2e 会回退/拒绝的问题。
    append_form_json_diagnostics(project, result);
    // 入口规则（与 exe/ec/epk 同口径）：窗口 exe 二选一；其余唯一
    // `_启动子程序`。check 报 error（rc=1），让 AI 在 exe 之前看到。
    {
        const EntryValidation entry = validate_entry(
            project.program, project.meta.program_type == 0, true,
            &project.window_set, false);
        if (!entry.ok) {
            ++result.stats.errors;
            result.diagnostics.push_back(
                entry_validation_diagnostic(entry));
        }
    }

    // 位置预留：parse_txt 现在只有警告里的 文件:行；能精确对上未解析名字时补上。
    for (bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (!diagnostic.file.empty() || diagnostic.line != 0 ||
            diagnostic.name.empty()) {
            continue;
        }
        for (const text::ParseTxtWarning& warning : project.warnings) {
            if (warning.unresolved && warning.name == diagnostic.name) {
                diagnostic.file = warning.file;
                diagnostic.line = warning.line;
                break;
            }
        }
    }

    const double elapsed =
        elapsed_ms(start, std::chrono::steady_clock::now());
    return print_check_result(result, directory, "txt", "total", elapsed,
                              json_output, nullptr, out);
}


// W6b/W20c2a：`f().m(args)` 这类接收者是复合表达式（链式调用/下标结果）
// 的调用，.e 字节码把接收者放在实参表首位而不是 36 接收者位置；
// parse_e 得到 expr_a=0、kids[0]=接收者；链式成员调用（3A 21）则把
// expr_a 写成 0x0500FFFE 占位变量、接收者同样在 kids[0]。codegen 要求
// 接收者只在 expr_a、实参表不含它，否则报 too many arguments。
//
// 提升条件（保守，避免把真正“多传了一个实参”的错误写法放行）：
//   - 目标是同工程/模块导入的用户方法，且 owner 是类程序集（0x49 空间）；
//   - 实参数 = 形参数 + 1；
//   - 实参首位的静态类型就是该方法所属类（或派生类）。
// 已带真实 expr_a 的正式接收者形态不处理（模块导入克隆已自行规范化）。
void normalize_chain_receiver_calls(ast::Program& program) {
    std::unordered_map<std::uint32_t, const ast::Method*> method_by_tag;
    method_by_tag.reserve(program.methods.size());
    for (const ast::Method& method : program.methods) {
        if (method.tag != 0) method_by_tag.emplace(method.tag, &method);
    }
    std::unordered_map<std::uint32_t, std::uint32_t> var_type;
    var_type.reserve(program.vars.size());
    for (const ast::VarDecl& var : program.vars) {
        if (var.tag != 0) var_type.emplace(var.tag, var.type);
    }
    std::unordered_map<std::uint32_t, std::uint32_t> class_base;
    for (const ast::Assembly& assembly : program.assemblies) {
        if ((assembly.tag >> 24) == 0x49u) {
            class_base.emplace(assembly.tag, assembly.base);
        }
    }
    const auto is_class = [](std::uint32_t tag) {
        return tag != 0 && (tag >> 24) == 0x49u;
    };
    // 0x500 旧类/类型 TAG 的别名表（parse_e 登记，旧 0x49 类接收者 →
    // 当前类程序集 TAG）。链式调用提升时类型比较必须沿别名解析，否则
    // 旧 TAG 与当前 owner 永远不相等。
    std::unordered_map<std::uint32_t, std::uint32_t> alias_target;
    alias_target.reserve(program.type_code_aliases.size() * 2 + 1);
    for (const auto& [alias_code, target_code] : program.type_code_aliases) {
        alias_target.emplace(alias_code, target_code);
    }
    const auto resolve_alias = [&alias_target](std::uint32_t code) {
        std::uint32_t current = code & ~0x20000000u;
        for (int depth = 0; depth < 16 && current != 0; ++depth) {
            const auto found = alias_target.find(current);
            if (found == alias_target.end()) return current;
            const std::uint32_t next = found->second & ~0x20000000u;
            if (next == 0 || next == current) return current;
            current = next;
        }
        return current;
    };
    // 表达式的静态类型码（只覆盖接收者常见形态：变量引用 / 方法调用），
    // 返回前沿别名链解析到当前声明类型。
    const auto expr_type = [&](ast::ExprId id, auto&& self,
                               int depth) -> std::uint32_t {
        if (id == 0 || depth > 32) return 0;
        const ast::Expr* expr = ast::expr_at(program, id);
        if (expr == nullptr) return 0;
        if (expr->kind == ast::ExprKind::RefExpr) {
            const ast::Ref* ref = ast::ref_at(program, expr->ref);
            if (ref == nullptr || ref->kind != ast::RefKind::Variable) return 0;
            const auto found = var_type.find(ref->tag);
            return found == var_type.end() ? 0
                                           : resolve_alias(found->second);
        }
        if (expr->kind == ast::ExprKind::CallExpr) {
            const ast::Ref* ref = ast::ref_at(program, expr->ref);
            if (ref == nullptr || ref->kind != ast::RefKind::Method) return 0;
            const auto found = method_by_tag.find(ref->tag);
            return found == method_by_tag.end()
                       ? 0
                       : resolve_alias(found->second->ret_type);
        }
        return 0;
    };
    const auto type_matches_owner = [&](std::uint32_t type,
                                        std::uint32_t owner) {
        type = resolve_alias(type);
        for (int step = 0; step < 64 && is_class(type); ++step) {
            if (type == owner) return true;
            const auto found = class_base.find(type);
            if (found == class_base.end() || found->second == type ||
                !is_class(found->second)) {
                break;
            }
            type = found->second;
        }
        return false;
    };

    // parse_e 的链式成员调用（3A 21）把接收者写成实参首位，base 是
    // 0x0500FFFE 占位变量（e2t 渲染时省略）。占位 base 不能参与 codegen。
    const auto is_placeholder_receiver = [&](ast::ExprId id) {
        const ast::Expr* expr = ast::expr_at(program, id);
        if (expr == nullptr || expr->kind != ast::ExprKind::RefExpr) {
            return false;
        }
        const ast::Ref* ref = ast::ref_at(program, expr->ref);
        return ref != nullptr && ref->tag == 0x0500FFFEu;
    };

    const auto promote = [&](std::uint32_t ref_id, ast::ExprId& receiver,
                             ast::Range& kids,
                             const std::vector<ast::ExprId>& children) {
        const ast::Ref* ref = ast::ref_at(program, ref_id);
        if (ref == nullptr || ref->kind != ast::RefKind::Method) return;
        const auto found = method_by_tag.find(ref->tag);
        if (found == method_by_tag.end()) return;
        const ast::Method& method = *found->second;
        if (!is_class(method.owner)) return;
        if (receiver != 0 && !is_placeholder_receiver(receiver)) return;
        if (kids.count == 0) return;
        if (kids.count != method.params.count + 1) return;
        if (kids.begin + kids.count > children.size()) return;
        const ast::ExprId first = children[kids.begin];
        if (!type_matches_owner(expr_type(first, expr_type, 0),
                                method.owner)) {
            return;
        }
        receiver = first;
        ++kids.begin;
        --kids.count;
    };

    for (ast::Stmt& stmt : program.arena.stmts) {
        if (stmt.kind != ast::StmtKind::CallStmt) continue;
        // CallStmt.kids 指向 expr_children（见 ast/visit.h 的区间约定）。
        promote(stmt.ref, stmt.expr_a, stmt.kids,
                program.arena.expr_children);
    }
    for (ast::Expr& expr : program.arena.exprs) {
        if (expr.kind != ast::ExprKind::CallExpr) continue;
        promote(expr.ref, expr.expr_a, expr.kids, program.arena.expr_children);
    }
}


// 0x0C 模块记录 → 导入规格。IDE 每条记录前有 20B 头，必须按
// model::parse_module_info 的记录迭代结果取，不能用 text 层单记录布局。
std::vector<bind::ModuleSpec> e_module_specs(
    const model::ModuleInfo& module_info) {
    std::vector<bind::ModuleSpec> module_specs;
    module_specs.reserve(module_info.modules.modules.size());
    for (const model::ModuleRecord& record : module_info.modules.modules) {
        if (record.path.empty()) continue;
        bind::ModuleSpec spec(record.path);
        // `继续公开`（0x0C flags bit0）与完整 flags：EPK/声明 `.ec`
        // 需要据此把被引入模块的公开常量再导出（§5.2/§5.5）。
        spec.name = record.name;
        spec.flags = record.flags;
        spec.continue_public = (record.flags & 1u) != 0;
        spec.file_size = record.file_size;
        spec.file_time = record.file_time;
        module_specs.push_back(std::move(spec));
    }
    return module_specs;
}


// R12-11：check <file.e> 与 exe 共用 0x0C 模块导入/引用重映射路径。
// 诊断走命令的 err 流（自测的 run_cli 在进程内捕获该流；写 std::cerr
// 会绕过捕获，导致编译路径缺失模块声明桩等诊断）。
common::Status import_e_program_modules(
    ast::Program& program, const model::ModuleInfo& module_info,
    std::string_view path, std::ostream& err, const char* label,
    bind::ModuleImportResult* imported_out, bool lazy_allowed,
    const bind::ModuleImportOptions* module_options) {
    const std::vector<bind::ModuleSpec> module_specs =
        e_module_specs(module_info);
    if (module_specs.empty()) return {};
    auto imported = bind::import_modules(program, module_specs,
                                         project_directory(path),
                                         lazy_allowed, module_options);
    if (!imported.ok()) return imported.status();
    bind::ModuleImportResult result = imported.take();
    for (const std::string& warning : result.warnings) {
        err << "module: warning: " << warning << "\n";
    }
    // 被跳过合并的模块整体不可达；其中的 TextCode/RawStmt 缺口仍按既有
    // 口径汇总，避免静默丢弃解析器覆盖缺口。
    if (result.skipped_parse_gaps != 0) {
        err << label << ": warning: 不可达方法解析缺口报告 "
            << result.skipped_parse_gaps
            << " 条（已跳过静态合并的模块方法；默认不阻断编译；"
               "--strict-all 可升级为错误）\n";
    }
    if (auto status = bind::remap_module_refs(program, result);
        !status.ok()) {
        return status;
    }
    if (imported_out != nullptr) *imported_out = std::move(result);
    return {};
}


// 0x0C 记录声明的模块方法 TAG：IDE 消费者里是 19B 声明桩，t2e 产物里
// 是已内联的模块实现体。check 必须把它们当模块实现，不能按消费者源码
// 报错（否则 RawStmt/模块库索引/模块变量全被误报）。
std::vector<std::uint32_t> collect_e_module_method_tags(
    const ast::Program& program, const model::ModuleInfo& module_info,
    const bind::ModuleImportResult& imported) {
    std::vector<std::uint32_t> tags = imported.merged_method_tags;
    tags.reserve(tags.size() + program.methods.size() / 4 + 16);
    // TAG → 方法下标索引：每个 0x04 空间只查自己的小区间，避免逐空间
    // 扫描全部方法。
    std::unordered_map<std::uint32_t, std::uint32_t> tag_to_index;
    tag_to_index.reserve(program.methods.size() * 2 + 1);
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        const ast::Method& method = program.methods[i];
        if (method.tag != 0) {
            tag_to_index.emplace(method.tag, static_cast<std::uint32_t>(i));
        }
    }
    // 0x49 私有类/窗口程序集里的隐藏方法（`__ecmodN_*`）也属于模块实现；
    // 记录区间缺失时用隐藏程序集名兜底。
    std::unordered_set<std::uint32_t> hidden_owning_tags;
    for (const ast::Assembly& assembly : program.assemblies) {
        if (ast::string_at(program, assembly.name).rfind("__ecmod", 0) == 0) {
            hidden_owning_tags.insert(assembly.tag);
        }
    }
    for (const model::ModuleRecord& record : module_info.modules.modules) {
        for (const model::ModuleSpace& space : record.spaces) {
            if (space.count == 0) continue;
            // 方法空间 = 0x04。手工构造样本只写空间字节时低 16 位为 0，
            // 不是真实首 TAG，不能作为区间使用。
            if ((space.tag >> 24) != 0x04u) continue;
            if ((space.tag & 0x00FFFF00u) == 0) continue;
            // TAG 是 32 位；区间上界超出 32 位时没有方法能命中。
            const std::uint64_t limit = std::min<std::uint64_t>(
                static_cast<std::uint64_t>(space.tag) + space.count,
                static_cast<std::uint64_t>(0x100000000ull));
            for (std::uint64_t tag = space.tag; tag < limit; ++tag) {
                const auto found =
                    tag_to_index.find(static_cast<std::uint32_t>(tag));
                if (found != tag_to_index.end()) {
                    tags.push_back(program.methods[found->second].tag);
                }
            }
        }
    }
    for (const ast::Method& method : program.methods) {
        if (hidden_owning_tags.count(method.owner) != 0) {
            tags.push_back(method.tag);
        }
        if (ast::string_at(program, method.name).rfind("__ecmod", 0) == 0) {
            tags.push_back(method.tag);
        }
    }
    std::sort(tags.begin(), tags.end());
    tags.erase(std::unique(tags.begin(), tags.end()), tags.end());
    return tags;
}


int check_e_command(std::string_view path, bool json_output,
                    bool strict_all, std::ostream& out, std::ostream& err,
                    const std::vector<std::string>& module_dirs = {}) {
    const auto start = std::chrono::steady_clock::now();

    container::Container parsed;
    const common::Status container_status = parsed.parse_file(path);
    if (!container_status.ok()) {
        const std::string message = container_status.to_string();
        return report_check_early_failure(
            path, "e",
            common::path_exists(path) ? "CONTAINER_PARSE_FAILED"
                                      : "INPUT_NOT_FOUND",
            message, json_output, out, err);
    }
    const std::size_t program_index =
        find_segment(parsed, model::kProgramSegmentTypeTag);
    if (program_index == parsed.segment_count()) {
        return report_check_early_failure(path, "e", "PROGRAM_SEGMENT_MISSING",
                                          "找不到程序段 0x300", json_output,
                                          out, err);
    }
    auto program_result = model::ProgramSegment::parse(parsed.data(program_index));
    if (!program_result.ok()) {
        return report_check_early_failure(
            path, "e", "PROGRAM_SEGMENT_PARSE_FAILED",
            "程序段解析失败: " + program_result.status().to_string(),
            json_output, out, err);
    }
    const model::ProgramSegment& program_model = program_result.value();
    // B101f：容器 0x6C 程序类型（2 = DLL）供绑定决定导出方法是否为检查根。
    const text::ProjectMeta project_meta = text::read_project_meta(parsed);

    model::ResourceSegment resource_model;
    const model::ResourceSegment* resource_ptr = nullptr;
    const std::size_t resource_index =
        find_segment(parsed, model::kResourceSegmentTypeTag);
    if (resource_index != parsed.segment_count()) {
        auto resource_result =
            model::ResourceSegment::parse(parsed.data(resource_index));
        if (!resource_result.ok()) {
            return report_check_early_failure(
                path, "e", "RESOURCE_SEGMENT_PARSE_FAILED",
                "资源段解析失败: " + resource_result.status().to_string(),
                json_output, out, err);
        }
        resource_model = resource_result.take();
        resource_ptr = &resource_model;
    }

    codec::set_default_source_path(path);
    const model::ModuleInfo module_info = model::parse_module_info(parsed);
    const model::ModuleInfoScope module_scope(&module_info);
    auto ast_result = codec::parse_e(program_model, resource_ptr);
    if (!ast_result.ok()) {
        return report_check_early_failure(path, "e", "AST_PARSE_FAILED",
                                          ast_result.status().to_string(),
                                          json_output, out, err);
    }
    ast::Program& program = ast_result.value();

    // 入口规则（check `.e`）：在模块导入前按消费者自身方法/窗口判定，
    // 避免把模块的 `_启动子程序` 误当消费者入口。
    bind::BindResult entry_check;
    {
        model::WindowSet check_windows;
        if (project_meta.program_type == 0 && resource_ptr != nullptr) {
            auto parsed_windows = model::WindowSet::from_resource(
                *resource_ptr, parsed.data(resource_index));
            if (parsed_windows.ok()) {
                check_windows = parsed_windows.take();
            }
        }
        const EntryValidation entry = validate_entry(
            program, project_meta.program_type == 0, false, &check_windows,
            false);
        if (!entry.ok) {
            ++entry_check.stats.errors;
            entry_check.diagnostics.push_back(
                entry_validation_diagnostic(entry));
        }
    }

    // B101：`.e` 无 TAG 文本行按 ECL 编译语义当源码解析（合法源码正常
    // 参与检查/发射；非法行报 ECL_14/30/37）。必须在模块导入**之前**：
    // 展开新增的引用要落在 imported_ref_begin 之前，才不会被当作模块
    // 符号跳过（LinkPlan 可达性/检查口径）。模块记录空间内的实现体不展开。
    bind::BindOptions text_code_syntax_options;
    text_code_syntax_options.source_name = std::string(path);
    bind::BindResult text_code_result;
    bind::TextCodeExpansion text_code_expansion;
    bind::expand_text_code_syntax(program, text_code_syntax_options,
                                  text_code_result, text_code_expansion);

    // 用户源码 `.数据类型` 与导入模块类型的成员数组维长 0 校验放在模块
    // 导入后统一执行：模块类型追加进 program.types 后一次扫描，避免同一
    // 类型重复报 ECL_10019。
    bind::BindResult type_check;

    // R12-11：check `.e` 与 exe 同口径导入 0x0C 配置模块，并把模块方法
    // 与模块库表交给绑定/检查阶段；t2e 产物里的模块实现体不再被当成
    // 消费者源码报 PARSE_DISGUISED_CODE/BIND_NOT_FOUND/BIND_TAG_RANGE。
    bind::ModuleImportResult module_import;
    // R30-R4 T2：check 只把 --module-dir 传给解析；缺失/多候选保持
    // warning + 优先级选择（诊断工具容错），不升级为错误。
    bind::ModuleImportOptions module_options;
    module_options.search_dirs = module_dirs;
    // check 峰值预算宽松：跳过 clone 前模块 arena 的整块紧凑拷贝。
    module_options.skip_shrink = true;
    if (auto status = import_e_program_modules(program, module_info, path, err,
                                               "check", &module_import, false,
                                               &module_options);
        !status.ok()) {
        return report_check_early_failure(path, "e", "MODULE_IMPORT_FAILED",
                                          status.to_string(), json_output, out,
                                          err);
    }
    // 模块导入后统一校验本地与导入类型的成员数组维长 0（ECL_10019）。
    bind::check_type_member_arrays(program, type_check);
    append_module_type_member_array_errors(module_import, type_check);
    // B101：空数据类型 10013 必须覆盖消费者本地与模块导入的公开类型
    // （ECL 在模块导入后的名称连接阶段报该码），因此放在导入之后。
    bind::check_empty_data_types(program, type_check);
    // 导入模块方法 TAG 需在按名回绑前算出：阶段 1 对克隆体（symbol_named
    // 已清零）是空转，check 直接跳过以省掉整轮作用域构建与遍历。
    const std::vector<std::uint32_t> imported_tags =
        collect_e_module_method_tags(program, module_info, module_import);
    // W50k：0x500 符号名回绑（与 exe 一致，只在内存 AST 上生效）。
    {
        const std::unordered_set<std::uint32_t> imported_tag_set(
            imported_tags.begin(), imported_tags.end());
        const bind::SymbolNameRebindStats rebound =
            bind::resolve_symbol_name_refs(program, &imported_tag_set, false,
                                           &imported_tag_set);
        for (const std::string& warning : rebound.warnings) {
            err << "check: warning: " << warning << "\n";
        }
    }
    normalize_chain_receiver_calls(program);

    // B16-7：窗口资源模型前置。check 的成员 TAG 校验（0x16/0x26 控件/
    // 菜单）需要资源段 TAG 表才能区分“窗口资源成员”和真正的坏成员 TAG。
    // 这里只解析 0x400 的 WindowSet；build_window_objects 仍留在 bind 后
    // （它依赖 bind 分配的 TAG）。
    model::WindowSet window_set;
    bool has_window_set = false;
    if (resource_ptr != nullptr) {
        auto parsed_window = model::WindowSet::from_resource(
            *resource_ptr, parsed.data(resource_index));
        if (!parsed_window.ok()) {
            return report_check_early_failure(
                path, "e", "WINDOW_PARSE_FAILED",
                "窗口解析失败: " + parsed_window.status().to_string(),
                json_output, out, err);
        }
        window_set = parsed_window.take();
        has_window_set = true;
    }

    bind::BindOptions options;
    options.project_dir = project_directory(path);
    options.source_name = std::string(path);
    // B101f：DLL 工程（程序类型 2）的公开导出方法作为检查根。
    options.dll_project = project_meta.program_type == 2;
    // B101 D5：易模块工程（程序类型 1000）的公开方法也是编译根（窄口径）。
    options.module_project = project_meta.program_type == 1000;
    options.preserved_tags = module_import.preserved_tags;
    // B101：跨模块同名方法/常量按模块导入顺序选择（最后模块优先）。
    options.imported_module_spaces = module_import.module_spaces;
    options.hidden_module_symbols = module_import.hidden_symbols;
    // 模块类程序集变量对消费者按名不可见（ECL 10008，b26 §4 P1）。
    options.module_member_tags = module_import.cloned_member_tags;
    std::sort(options.module_member_tags.begin(),
              options.module_member_tags.end());
    // 控件/菜单 TAG → 类型码：控件/菜单不是程序集成员表条目，
    // Checker 的成员校验必须放行资源段声明的 TAG（只按资源段实有 TAG，
    // 不按 0x16/0x26 前缀）。B101：同时填入窗口对象/控件/菜单名与单元
    // TAG，供展开文本行的窗口接收者预绑定（ECL 30/34）。
    fill_window_text_code_bindings(window_set, options);
    // B100 R6 Q1：被可达 `载入 (窗口X)` 引用的窗口的事件方法是检查根。
    // `.e` 的 0x0A 事件表 TAG 已绑定，直接按 (窗口 TAG → 方法 TAG) 归组。
    if (has_window_set && !module_info.events.empty()) {
        options.window_event_methods = make_window_event_method_lookup(
            window_set, module_info.events);
    }
    // B123：事件方法的空白 `返回 ()` ECL 接受。直接按 0x0A 事件记录的
    // 方法 TAG 判定（`.e` 的 TAG 已绑定，无需延迟解析）。
    if (!module_info.events.empty()) {
        options.event_method_tags =
            make_event_method_predicate(module_info.events);
    }
    // PARSE_DISGUISED_CODE 可达性门控：默认只对编译期可达方法报 error，
    // 不可达方法降 warning；check --strict-all 恢复“全部 error”。
    options.disguised_reachable_only = !strict_all;
    // 导入模块方法（克隆/内联实现/声明桩）不是消费者源码：其 TextCode/
    // RawStmt、模块库索引与模块变量由 check 跳过（与 exe 的导入方法口径
    // 一致）。成员名/类型仍由导入补齐，消费者引用照常校验。
    options.imported_method_tags = imported_tags;
    // T16：导入模块类程序集 TAG。
    options.imported_class_tags =
        bind::imported_module_class_tags(module_import);
    // B125：继承链填充的实现体按实际声明类做名称连接（见 BindOptions）。
    options.imported_method_resolution_owners =
        module_import.imported_method_resolution_owners;
    // B101：IDE 消费者把模块符号内联在 `.e` 中（0x0C 记录 + 同名实现）时
    // 导入器没有 old→new 映射；0x0C 0x49 区间内的内联类同样必须参与
    // 10006/10008 扫描（depbad/depbadx）。
    bind::append_module_class_range_tags(program, options.imported_class_tags);
    options.imported_ref_begin = module_import.imported_ref_begin;
    options.imported_stmt_begin = module_import.imported_stmt_begin;
    options.imported_expr_begin = module_import.imported_expr_begin;
    options.module_declarations_filled =
        module_import.stats.filled_declaration_methods != 0;
    if (std::getenv("ECXX_DEBUG_CHECK_IMPORT") != nullptr) {
        err << "debug-check: methods=" << program.methods.size()
            << " vars=" << program.vars.size()
            << " imported_tags=" << options.imported_method_tags.size()
            << " imported_classes=" << options.imported_class_tags.size()
            << " merged=" << module_import.merged_method_tags.size()
            << " preserved=" << module_import.preserved_tags.size()
            << " filled=" << module_import.stats.filled_declaration_methods
            << "\n";
    }
    // B101：导入完成后对文本行展开的新引用做窄口径绑定（名称解析需要
    // 合并后的模块方法/常量表）。
    bind::bind_expanded_text_code(program, options, text_code_result,
                                  text_code_expansion);
    auto checked = bind::check_bound_program(program, options);
    if (!checked.ok()) {
        return report_check_early_failure(path, "e", "BIND_FAILED",
                                          checked.status().to_string(),
                                          json_output, out, err);
    }
    // TextCode 展开诊断（ECL_14/30/37）优先于普通检查诊断输出。
    for (bind::BindDiagnostic& diagnostic : text_code_result.diagnostics) {
        checked.value().stats.errors +=
            diagnostic.severity == bind::Severity::Error ? 1 : 0;
        checked.value().stats.warnings +=
            diagnostic.severity == bind::Severity::Warning ? 1 : 0;
        checked.value().diagnostics.insert(checked.value().diagnostics.begin(),
                                           std::move(diagnostic));
    }
    // B101：模块 `.ec` 自身（含未并入消费者的非公开类）的 10006/10008。
    // ECL 在导入的名称连接阶段即拒绝；与其它导入诊断同口径（rc=1）。
    append_module_name_link_diagnostics(module_import, checked.value());
    // 合并导入前的用户类型声明诊断（位置/计数与原先一致）。
    for (bind::BindDiagnostic& diagnostic : type_check.diagnostics) {
        ++checked.value().stats.errors;
        checked.value().diagnostics.push_back(std::move(diagnostic));
    }
    // 入口规则诊断（check `.e`，rc=1）。
    for (bind::BindDiagnostic& diagnostic : entry_check.diagnostics) {
        ++checked.value().stats.errors;
        checked.value().diagnostics.push_back(std::move(diagnostic));
    }

    // 窗口对象表 + 0x0A 事件绑定校验（W5c）。
    model::WindowObjectSet window_objects;
    bool has_window_objects = false;
    if (has_window_set) {
        auto built = model::build_window_objects(
            window_set, program, module_info);
        if (!built.ok()) {
            return report_check_early_failure(
                path, "e", "WINDOW_OBJECTS_FAILED",
                "窗口对象构建失败: " + built.status().to_string(), json_output,
                out, err);
        }
        window_objects = built.take();
        has_window_objects = true;
    }

    const double elapsed =
        elapsed_ms(start, std::chrono::steady_clock::now());
    return print_check_result(checked.value(), path, "e", "total", elapsed,
                              json_output,
                              has_window_objects ? &window_objects : nullptr,
                              out);
}


int check_command(CommandContext& context) {
    constexpr std::string_view kUsage =
        "check <输入目录|文件.e> [--json] [--module-decls] [--strict-all]"
        " [--tolerate-missing-resource] [--lossy-gbk]"
        " [--module-dir <dir>]...";
    bool json_output = false;
    bool module_decls = false;
    bool strict_all = false;
    bool tolerate_missing_resource = false;
    bool lossy_gbk = false;
    bool want_module_dir = false;
    std::vector<std::string> module_dirs;
    std::vector<std::string> positional;
    positional.reserve(context.args.size());
    for (const std::string_view argument : context.args) {
        const ModuleDirParse module_dir = parse_module_dir_argument(
            argument, want_module_dir, module_dirs, context.err, "check",
            kUsage);
        if (module_dir == ModuleDirParse::kError) return 2;
        if (module_dir == ModuleDirParse::kConsumed) continue;
        if (argument == "--json") {
            json_output = true;
        } else if (argument == "--module-decls") {
            module_decls = true;
        } else if (argument == "--strict-all") {
            // 与 exe 同名选项语义一致：PARSE_DISGUISED_CODE 不再按可达性
            // 门控，全部方法内的伪装代码都报 error。
            strict_all = true;
        } else if (argument == "--tolerate-missing-resource") {
            tolerate_missing_resource = true;
        } else if (argument == "--lossy-gbk") {
            lossy_gbk = true;
        } else if (!argument.empty() && argument.front() == '-') {
            return report_unknown_option(context.err, "check", argument,
                                         kUsage);
        } else {
            positional.emplace_back(argument);
        }
    }
    if (want_module_dir) {
        return report_missing_module_dir_value(context.err, "check", kUsage);
    }
    if (positional.size() != 1) {
        const std::string_view names[] = {"<输入目录|文件.e>"};
        return report_positional_count(context.err, "check", kUsage,
                                       positional, names);
    }
    const std::string path = positional[0];

    if (path_is_directory(path)) {
        return check_directory_command(path, json_output, context.out,
                                       context.err, module_decls, module_dirs,
                                       tolerate_missing_resource, lossy_gbk);
    }
    return check_e_command(path, json_output, strict_all, context.out,
                           context.err, module_dirs);
}


// EPK 导出名与工程支持库命令同名诊断（docs/reference/epk-window-remaining.md
// §4 实测）：ECL 消费者裸调用时优先命中支持库命令——成员命令无对象调用报
// 10029，非成员命令按命令签名校验（如 10048）；同名模块方法因此不可达。
// 先只告警，不阻断打包。
void warn_epk_export_name_conflicts(
    const ast::Program& program,
    const std::vector<std::uint32_t>& export_tags, std::ostream& err) {
    if (export_tags.empty()) return;
    std::unordered_set<std::uint32_t> exports(export_tags.begin(),
                                              export_tags.end());
    std::vector<std::string> export_names;
    export_names.reserve(exports.size());
    for (const ast::Method& method : program.methods) {
        if (exports.find(method.tag) == exports.end()) continue;
        std::string name(ast::string_at(program, method.name));
        if (!name.empty()) export_names.push_back(std::move(name));
    }
    if (export_names.empty()) return;
    for (const std::string& library : program_library_names(program)) {
        if (library.empty()) continue;
        auto loaded = libmeta::load_library(library, {});
        if (!loaded.ok()) continue;  // 元数据不可用：由静态库加载路径报错
        const libmeta::LibraryInfo& info = *loaded.value();
        const std::string& short_name =
            info.short_name.empty() ? library : info.short_name;
        for (const std::string& name : export_names) {
            for (const libmeta::CommandInfo& command : info.commands) {
                if (command.name != name) continue;
                err << "epk: warning: EPK 导出名“" << name << "”与支持库 "
                    << short_name << " 命令 #" << command.index
                    << " 同名，ECL 消费者裸调用会解析为该命令（";
                if (command.is_member()) {
                    err << "成员命令报 10029";
                } else {
                    err << "非成员命令按签名校验";
                }
                err << "）\n";
                break;  // 每个库对每个导出名只报一次
            }
        }
    }
}


// W35/W34：把 AST + ProgramObject 转成 LinkImage 裸映像。
// link-image（裸映像）与 loader-exe（内嵌 PE）共用；不参与默认 exe 路径。
struct LinkImageBuild {
    std::vector<std::uint8_t> bytes;
    std::vector<std::uint8_t> declaration_ec;
    codegen::LinkImageSummary summary;
    // LINUX-MIN：Linux 目标的最小范围校验（只用普通 LinkImage 通路）。
    // 绑定后程序的库表（krnln 恒第一）与是否含窗口。
    std::vector<std::string> library_names;
    bool has_windows = false;
    // C24-7：`link-image --dump` / `epk --dump` 的 LinkPlan 诊断。
    std::string link_plan_summary;
    bool link_plan_class_pruning = false;
    bool link_plan_module_pruning = false;
    std::size_t class_methods_kept = 0;
    std::size_t class_methods_total = 0;
    std::size_t class_stub_slots = 0;
};


int build_link_image_for_cli(CommandContext& context, const std::string& input,
                             bool module, LinkImageBuild& build,
                             std::string_view declaration_name = {},
                             bool want_declaration = false,
                             bool strict_all_return = false,
                             bool debug_build = false,
                             bool require_startup_entry = false) {
    const bool input_is_e = !path_is_directory(input);

    // W31b：LinkImage 调试通路使用默认 profile（含 ECXX_* 环境覆盖）。
    const link::TargetProfile target = link::resolved_target_profile();
    std::uint32_t head0 = 0;
    codegen::StaticLibrarySet static_libraries;
    // G3：0x0C 模块导入方法的合并后 TAG（只影响模块导出/声明范围）。
    std::vector<std::uint32_t> imported_method_tags;
    // C19-3：直接引入模块的启动方法 TAG（0x0C 顺序）。EPK/LinkImage 启动桩
    // 在消费者启动方法前调用；不由模块导入再跑一遍。
    std::vector<std::uint32_t> module_startup_tags;
    // `继续公开` 模块的公开常量（消费者 TAG + 源 `.ec` flags），供
    // 声明 `.ec` 按 2/18 再导出（t2e-strict-roundtrip-plan §5.5）。
    std::vector<std::uint32_t> reexport_const_tags;
    std::vector<std::uint32_t> reexport_const_flags;
    // EPK 模块窗口：先带出窗口模型/事件；form 必须等可达性分析后再构建。
    // txt 通路与 exe 一致：先把 form.json 渲染成 0x400 字节再解析回带
    // 原始条目字节的 WindowSet（build_window_launch 需要 raw_span）。
    model::WindowSet module_windows;
    std::vector<model::EventRecord> module_window_events;
    std::vector<std::uint8_t> module_resource_bytes;
    common::Result<ast::Program> loaded =
        input_is_e
            ? load_exe_program_e(
                  input, nullptr, nullptr, &head0, &static_libraries, target,
                  true, nullptr, context.err, nullptr, nullptr, nullptr,
                  nullptr, nullptr, &imported_method_tags,
                  module ? &module_windows : nullptr,
                  module ? &module_window_events : nullptr, {},
                  &reexport_const_tags, &reexport_const_flags, nullptr,
                  false, nullptr, false, debug_build, &module_startup_tags)
            : (module
                   ? load_exe_program_txt(input, context.err, nullptr,
                                          &module_windows,
                                          &module_window_events,
                                          &reexport_const_tags,
                                          &reexport_const_flags, nullptr,
                                          nullptr, nullptr, false, debug_build,
                                          &module_startup_tags)
                   : load_exe_program_txt(input, context.err, nullptr,
                                          nullptr, nullptr,
                                          &reexport_const_tags,
                                          &reexport_const_flags, nullptr,
                                          nullptr, nullptr, false, debug_build,
                                          &module_startup_tags));
    if (!loaded.ok()) {
        context.err << kProgramName << ": link-image: "
                    << loaded.status().to_string() << "\n";
        return status_is_codegen_not_implemented(loaded.status()) ? 6 : 3;
    }
    ast::Program& program = loaded.value();
    // 入口规则（epk）：任何程序类型都必须有唯一的 `_启动子程序`；
    // 声明桩没有入口同样拒绝。link-image/loader/linux 不要求。
    if (require_startup_entry) {
        const EntryValidation entry = validate_entry(
            program, false, !input_is_e,
            module ? &module_windows : nullptr, true);
        if (!entry.ok) {
            print_entry_validation(context.err, "epk", entry);
            return 3;
        }
    }
    // LINUX-MIN：Linux 目标在绑定后复核库表/窗口（预检之外的兜底）。
    build.library_names = program_library_names(program);
    build.has_windows = !program.windows.empty();
    // 批 3i：LinkImage/loader 通路同样解析支持库常量（EPK 模块直接走
    // LinkImage，模块 .ec 里的 #常量 不能留给 codegen 报未实现）。
    (void)resolve_lib_constants(program, context.err);
    if (!input_is_e) {
        auto libraries = codegen::load_static_libraries(
            program_library_names(program), input, target, true);
        if (!libraries.ok()) {
            context.err << kProgramName << ": link-image: "
                        << libraries.status().to_string() << "\n";
            return 3;
        }
        static_libraries = libraries.take();
    }
    for (const std::string& warning : static_libraries.warnings) {
        context.err << "link-image: warning: " << warning << "\n";
    }

    // EPK 模块窗口 form（epk-generation-remaining §2.5）：以 LinkPlan 同口径
    // 的模块根（公开非类方法 + 启动方法）为起点，只嵌入可达方法里的
    // `载入 (窗口X)` 目标；事件方法继续迭代（不动点）。模块没有可达
    // `载入` 时不写 form（LinkImage 落 4B 0），窗口引用仍提供给 codegen。
    window::KrnlnBackend module_window_backend;
    window::WindowImage module_window_image;
    std::vector<window::WindowVariableRef> module_window_refs;
    if (module && !module_windows.windows.empty()) {
        if (!input_is_e) {
            auto rendered = writer::render_txt_resource_windows(module_windows);
            if (!rendered.ok()) {
                context.err << kProgramName << ": epk: "
                            << rendered.status().to_string() << "\n";
                return 3;
            }
            module_resource_bytes = rendered.take();
            auto resource =
                model::ResourceSegment::parse(module_resource_bytes);
            if (!resource.ok()) {
                context.err << kProgramName
                            << ": epk: 窗口资源段解析失败: "
                            << resource.status().to_string() << "\n";
                return 3;
            }
            auto parsed_windows = model::WindowSet::from_resource(
                resource.value(), module_resource_bytes);
            if (!parsed_windows.ok()) {
                context.err << kProgramName << ": epk: 窗口解析失败: "
                            << parsed_windows.status().to_string() << "\n";
                return 3;
            }
            model::WindowSet reparsed_windows = parsed_windows.take();
            model::restore_extension_source_flags(module_windows,
                                                  reparsed_windows);
            module_windows = std::move(reparsed_windows);
        }
        std::vector<std::uint32_t> module_window_roots =
            codegen::module_export_method_tags(
                program, imported_method_tags.empty()
                             ? nullptr
                             : &imported_method_tags);
        const auto startup = codegen::find_startup_method(program);
        if (startup.ok() && startup.value() < program.methods.size()) {
            module_window_roots.push_back(
                program.methods[startup.value()].tag);
        }
        const ModuleWindowReach reach = analyze_module_window_reach(
            program, module_windows, module_window_events,
            module_window_roots);
        if (reach.dynamic_loads != 0) {
            context.err << "epk: warning: " << reach.dynamic_loads
                        << " 处 `载入` 目标不是静态窗口引用，无法嵌入 form";
            if (!reach.dynamic_methods.empty()) {
                constexpr std::size_t kMaxNames = 5;
                context.err << "：";
                const std::size_t shown =
                    std::min(kMaxNames, reach.dynamic_methods.size());
                for (std::size_t i = 0; i < shown; ++i) {
                    if (i != 0) context.err << ", ";
                    context.err << reach.dynamic_methods[i];
                }
                if (reach.dynamic_methods.size() > shown) {
                    context.err << " 等 " << reach.dynamic_methods.size()
                                << " 个方法";
                }
            }
            context.err << "\n";
        }
        for (const std::uint32_t tag : reach.unknown_targets) {
            context.err << "epk: warning: `载入` 目标窗口 TAG 0x" << std::hex
                        << std::uppercase << tag << std::dec
                        << " 不在窗口资源中，无法嵌入 form\n";
        }
        if (auto status = build_exe_window_image(
                program, module_windows, module_window_events,
                &static_libraries, &module_window_backend, context.err,
                &module_window_image, &module_window_refs,
                &reach.indices);
            !status.ok()) {
            context.err << kProgramName << ": epk: " << status.to_string()
                        << "\n";
            return 3;
        }
        for (const std::string& warning : module_window_image.warnings) {
            context.err << "epk: warning: " << warning << "\n";
        }
    }

    // typeinfos 只食用静态库描述（与 exe 通路的 static_only_libraries 同
    // 口径）：动态库类型由运行期 .fne 提供。LinkImage 库描述串必须包含
    // 动态库（EPK 的 MCallLibCmd 按描述表下标寻址，运行期加载 .fne），
    // 因此 `image_options.libraries` 使用完整 static_libraries.libraries。
    std::vector<codegen::StaticLibraryInfo> static_typeinfo_libraries;
    static_typeinfo_libraries.reserve(static_libraries.libraries.size());
    for (const codegen::StaticLibraryInfo& library :
         static_libraries.libraries) {
        if (!library.dynamic) static_typeinfo_libraries.push_back(library);
    }

    // 与 exe 通路一致：先求可达性，作为 codegen 的 keep 集合。模块模式
    // 以公开非类方法为根（EPK export），普通映像以启动方法为根。
    codegen::LinkPlanOptions plan_options;
    plan_options.mode = module ? codegen::LinkPlanMode::Module
                               : codegen::LinkPlanMode::Normal;
    // `epk --debug-build`：调试命令/`_临时子程序` 保留语义贯穿 LinkPlan
    // （发布版仍按 release trim 计算可达性）。
    plan_options.debug_build = debug_build;
    // R15-8 只作用于 exe 通路（普通/独立/静态编译）。非 module 的
    // LinkImage/loader/linux 保持整类保留，字节不变。
    plan_options.prune_class_methods = false;
    // C24-7（b24-epk-prune §3.1）：Module/EPK 启用类方法可达性裁剪。
    // `ECXX_PRUNE_CLASS_METHODS=0` 回退到既有整类保留产物。
    plan_options.prune_module_class_methods = module;
    if (const char* raw = std::getenv("ECXX_PRUNE_CLASS_METHODS");
        raw != nullptr && std::strcmp(raw, "0") == 0) {
        plan_options.prune_module_class_methods = false;
    }
    // C24-7：声明 `.ec` 公开类必须整类保活（消费者按完整 vtable 调用）。
    // 与 emit_declaration_ec 同口径：源容器 0x0B action=1；无源/无动作
    // 回退 attr&1 的 0x49 类程序集。只读一次源容器，供声明 `.ec` 复用。
    std::vector<std::uint8_t> prefetched_container;
    bool prefetched_container_valid = false;
    std::unordered_set<std::uint32_t> exported_class_tag_set;
    if (plan_options.prune_module_class_methods) {
        if (input_is_e) {
            auto read = common::read_all(input);
            if (read.ok()) {
                prefetched_container = read.take();
                prefetched_container_valid = true;
            }
        }
        exported_class_tag_set = writer::exported_class_tags(
            program, std::span<const std::uint8_t>(prefetched_container));
        plan_options.exported_class_tags = &exported_class_tag_set;
    }
    // G3：模块模式下，0x0C 模块导入的方法不是本工程公开接口，不能作为
    // EPK 导出根（否则会编译不可达的模块方法并产生错误）。
    plan_options.excluded_method_tags =
        imported_method_tags.empty() ? nullptr : &imported_method_tags;
    // 模块窗口事件方法必须与 form 嵌入集合一致地进入可达根，避免被
    // LinkPlan 先裁掉（普通通路由 exe 规则决定该指针）。
    plan_options.window_image =
        module_window_image.has_window ? &module_window_image : nullptr;
    // C19-3：模块启动方法由 LinkImage 启动桩直接调用，必须与 exe 通路
    // 一样作为显式根，避免在 Normal/Module 两种模式下被裁掉。
    plan_options.explicit_exports = module_startup_tags;
    // 调试版把 `_临时子程序` 作为显式根（与 exe --debug-build 同口径），
    // 否则即使 ProgramObject 保留方法体，LinkPlan 仍会裁掉未被调用者。
    // EPK 只保留方法体/调试命令，不安装宿主 642 管理器。
    if (debug_build) {
        for (const ast::Method& method : program.methods) {
            if (ast::string_at(program, method.name) == "_临时子程序") {
                plan_options.explicit_exports.push_back(method.tag);
            }
        }
    }
    auto planned = codegen::build_link_plan(program, plan_options);
    if (!planned.ok()) {
        context.err << kProgramName << ": link-image: "
                    << planned.status().to_string() << "\n";
        return 3;
    }
    codegen::LinkPlan link_plan = planned.take();
    // C24-7：`--dump` 的 LinkPlan 诊断（类方法 kept/total、是否裁剪）。
    build.link_plan_summary = link_plan.summary();
    build.link_plan_class_pruning = link_plan.prune_class_methods;
    build.link_plan_module_pruning = plan_options.prune_module_class_methods;
    build.class_methods_kept = link_plan.counts.class_methods_kept;
    build.class_methods_total = link_plan.counts.class_methods;

    // EPK 声明 `.ec` 必须看到裁剪前的公开常量/类型/DLL（LinkPlan 的模块
    // 根只含公开方法），因此在 prune 之前保留一份快照。仅 epk 通路付此开销。
    std::optional<ast::Program> declaration_source;
    if (want_declaration) declaration_source = program;

    codegen::prune_program_declarations(program, link_plan);

    // G3：EPK 库描述表顺序 = static_libraries.libraries（krnln 恒第一，
    // 其后工程库 + 模块库首次登记顺序，与 add_library_descriptions 的
    // 输出顺序一致）。方法码的 MCallLibCmd `eax` 用同一份 0 基下标。
    std::vector<std::string> link_image_library_names;
    link_image_library_names.reserve(static_libraries.libraries.size());
    for (const codegen::StaticLibraryInfo& library :
         static_libraries.libraries) {
        link_image_library_names.push_back(library.short_name);
    }

    codegen::ProgramObjectOptions options;
    options.skip_call_statements = false;
    options.libraries = std::move(static_typeinfo_libraries);
    options.head0 = head0;
    options.link_plan = &link_plan;
    // C19-3：LinkImage 启动桩按 module_startup_offsets 调用直接引入模块的
    // 启动方法（与 exe 的 _EStartup 同口径）。
    options.module_startup_tags = module_startup_tags;
    options.prune_methods = true;
    options.link_image_libraries = &link_image_library_names;
    // R13-1 / 批 101c：`--strict-all-return` 对 LinkImage/EPK/loader/linux
    // 同样生效；缺省为 ECL 1.2.5.7 行为。
    options.strict_all_return = strict_all_return;
    options.debug_build = debug_build;
    // EPK/模块导出方法：文本形参使用 ECL 外部 ABI、通用型形参明确拒绝。
    // 非模块（普通 LinkImage 调试通路）不启用，保持字节不变。
    std::unordered_set<std::uint32_t> link_image_export_tags;
    if (module) {
        const std::vector<std::uint32_t> export_tags =
            codegen::module_export_method_tags(
                program, imported_method_tags.empty()
                             ? nullptr
                             : &imported_method_tags);
        link_image_export_tags.insert(export_tags.begin(),
                                      export_tags.end());
        options.link_image_export_tags = &link_image_export_tags;
        if (want_declaration) {
            warn_epk_export_name_conflicts(program, export_tags,
                                           context.err);
        }
    }
    // 只有本调试通路保留 LinkImage 视图；exe 路径不付出额外内存。
    options.export_link_image_data = true;
    // EPK/易模块：启动方法只保留用户方法体，全局构造走独立 init 片段，
    // 由启动桩在 MOtherHelp(3) 前调用（方案 A）。
    options.link_image_module = module;
    // 模块窗口：窗口变量引用让 `载入 (窗口1)` / `窗口1.宽度` 可解析；
    // 只有可达 `载入` 时才提供 WindowImage（form + 事件偏移回填）。
    // link_image_module 同时关闭启动包装（模块启动桩不自动载入窗口）。
    if (!module_window_refs.empty()) {
        options.windows = std::move(module_window_refs);
    }
    if (module_window_image.has_window) {
        options.window_image = &module_window_image;
        options.window_backend = &module_window_backend;
    }
    auto generated = codegen::generate_program_object(program, options);
    if (!generated.ok()) {
        context.err << kProgramName << ": link-image: "
                    << generated.status().to_string() << "\n";
        return status_is_codegen_not_implemented(generated.status()) ? 6 : 3;
    }
    codegen::ProgramObject& object = generated.value();
    build.class_stub_slots = object.class_stub_slots;
    for (const std::string& warning : object.warnings) {
        context.err << "link-image: warning: " << warning << "\n";
    }

    codegen::LinkImageOptions image_options;
    image_options.module = module;
    image_options.debug_build = debug_build;
    // EPK 库描述表：包含工程声明与模块库表里的全部库（含 .fne 动态库），
    // 顺序与 `link_image_library_names`（MCallLibCmd `eax` 下标）一致。
    image_options.libraries = static_libraries.libraries;
    image_options.imported_method_tags =
        imported_method_tags.empty() ? nullptr : &imported_method_tags;
    auto image = codegen::emit_link_image(program, object, image_options);
    if (!image.ok()) {
        context.err << kProgramName << ": link-image: "
                    << image.status().to_string() << "\n";
        return 3;
    }
    for (const std::string& warning : image.value().summary.warnings) {
        context.err << "link-image: warning: " << warning << "\n";
    }

    if (want_declaration) {
        if (!declaration_source.has_value()) {
            context.err << kProgramName
                        << ": epk: 缺少声明 AST 快照\n";
            return 3;
        }
        std::vector<std::uint8_t> container_bytes;
        if (input_is_e) {
            if (prefetched_container_valid) {
                // C24-7：裁剪判定已读过源容器，声明 `.ec` 复用同一份字节。
                container_bytes = std::move(prefetched_container);
            } else {
                auto read = common::read_all(input);
                if (read.ok()) {
                    container_bytes = read.take();
                } else {
                    context.err << kProgramName
                                << ": epk: warning: 无法读取源容器 " << input
                                << ": " << read.status().to_string()
                                << "（按无源工程生成声明）\n";
                }
            }
        }
        auto declaration = writer::emit_declaration_ec(
            declaration_source.value(), declaration_name,
            std::span<const std::uint8_t>(container_bytes),
            imported_method_tags.empty() ? nullptr : &imported_method_tags,
            reexport_const_tags, reexport_const_flags);
        if (!declaration.ok()) {
            context.err << kProgramName << ": epk: "
                        << declaration.status().to_string() << "\n";
            return 3;
        }
        build.declaration_ec = declaration.take();
    }

    build.bytes = image.value().bytes;
    build.summary = image.value().summary;
    return 0;
}


// ---------- LINUX-MIN：最小 Linux ELF32 产物 ----------
//
// 只支持普通编译 + 程序类型 10000 + 仅 krnln（无窗口/模块/其它库）。
// LinkImage 复用 build_link_image_for_cli，ELF 组装见 codegen/elf_loader。
struct LinuxInputScope {
    int program_type = 0;
    std::vector<std::string> library_names;
    bool has_windows = false;
    bool has_modules = false;
};


common::Result<LinuxInputScope> inspect_linux_input(std::string_view input) {
    LinuxInputScope scope;
    if (path_is_directory(input)) {
        const std::string project_dir(input);
        const std::string config_path =
            common::path_join(project_dir, "配置.config.json");
        if (common::path_exists(config_path)) {
            auto bytes = common::read_all(config_path);
            if (!bytes.ok()) return bytes.status();
            std::string text(bytes.value().begin(), bytes.value().end());
            // 去 UTF-8 BOM（与 parse_txt 的配置文件读取一致）。
            if (text.size() >= 3 &&
                static_cast<unsigned char>(text[0]) == 0xEF &&
                static_cast<unsigned char>(text[1]) == 0xBB &&
                static_cast<unsigned char>(text[2]) == 0xBF) {
                text.erase(0, 3);
            }
            auto parsed = common::json::parse(text);
            if (!parsed.ok()) {
                return common::Status::failure(
                    "配置.config.json 解析失败: " +
                    parsed.status().to_string());
            }
            const common::json::Value& config = parsed.value();
            if (!config.is_object()) {
                return common::Status::failure(
                    "配置.config.json 根节点不是对象");
            }
            if (const common::json::Value* value = config.find("程序类型");
                value != nullptr && value->is_number()) {
                scope.program_type = static_cast<int>(value->as_int64());
            }
            if (const common::json::Value* value = config.find("支持库");
                value != nullptr && value->is_array()) {
                for (const common::json::Value& item : value->items()) {
                    std::string name;
                    if (item.is_string()) {
                        name = item.as_string();
                    } else if (item.is_object()) {
                        if (const common::json::Value* short_name =
                                item.find("短名");
                            short_name != nullptr &&
                            short_name->is_string()) {
                            name = short_name->as_string();
                        }
                    }
                    if (!name.empty()) {
                        scope.library_names.push_back(std::move(name));
                    }
                }
            }
            if (const common::json::Value* value = config.find("模块");
                value != nullptr && value->is_array() &&
                !value->items().empty()) {
                scope.has_modules = true;
            }
        }
        // `窗口/*.form.json` 是 parse_txt 识别窗口工程的入口。
        const std::string window_dir = common::path_join(project_dir, "窗口");
        const std::filesystem::path native_window_dir =
            utf8_native_path(window_dir);
        std::error_code error;
        if (!native_window_dir.empty() &&
            std::filesystem::is_directory(native_window_dir, error) &&
            !error) {
            std::filesystem::directory_iterator iterator(native_window_dir,
                                                          error);
            const std::filesystem::directory_iterator end;
            while (!error && iterator != end) {
                std::error_code stat_error;
                if (iterator->is_regular_file(stat_error) && !stat_error &&
                    iterator->path().extension() == ".json") {
                    scope.has_windows = true;
                    break;
                }
                iterator.increment(error);
            }
        }
        return scope;
    }

    container::Container parsed;
    if (auto status = parsed.parse_file(input); !status.ok()) {
        return status;
    }
    scope.program_type = text::read_project_meta(parsed).program_type;
    const std::size_t program_index =
        find_segment(parsed, model::kProgramSegmentTypeTag);
    if (program_index == parsed.segment_count()) {
        return common::Status::failure("找不到程序段 0x300");
    }
    auto program_model =
        model::ProgramSegment::parse(parsed.data(program_index));
    if (!program_model.ok()) return program_model.status();
    for (const model::SupportLib& library :
         program_model.value().support_libs) {
        if (!library.short_name.empty()) {
            scope.library_names.push_back(library.short_name);
        }
    }
    const model::ModuleInfo module_info = model::parse_module_info(parsed);
    scope.has_modules =
        (module_info.modules.present && !module_info.modules.modules.empty()) ||
        (module_info.modules2.present &&
         !module_info.modules2.modules.empty());
    const std::size_t resource_index =
        find_segment(parsed, model::kResourceSegmentTypeTag);
    if (resource_index != parsed.segment_count()) {
        auto resource =
            model::ResourceSegment::parse(parsed.data(resource_index));
        if (resource.ok()) scope.has_windows = !resource.value().windows.empty();
    }
    return scope;
}


// LINUX-MIN：最小 Linux ELF32（模板 + LinkImage）。
int linux_command(CommandContext& context) {
    bool strict_all_return = false;
    std::vector<std::string> positional;
    positional.reserve(context.args.size());
    for (const std::string_view argument : context.args) {
        if (argument == "--static" || argument == "--independent") {
            context.err << kProgramName << ": linux: Linux 目标只支持普通编译，"
                        << "不支持 " << argument << "\n";
            return 2;
        }
        if (argument == "--debug-build") {
            context.err << kProgramName
                        << ": linux: 该命令不支持 --debug-build"
                           "（Linux ELF 无 Windows 调试运行期）\n";
            return 2;
        }
        if (argument == "--dynamic") continue;  // 普通编译，等价默认
        if (argument == "--strict-all-return") {
            strict_all_return = true;
            continue;
        }
        if (!argument.empty() && argument.front() == '-') {
            context.err << kProgramName << ": linux: 未知选项 \"" << argument
                        << "\"\n";
            return 2;
        }
        positional.emplace_back(argument);
    }
    if (positional.size() != 2) {
        context.err << "用法: " << kProgramName
                    << " linux [--dynamic] [--strict-all-return] "
                       "<file.e|project_dir> <out>\n";
        return 2;
    }
    const std::string input(positional[0]);
    const std::string output_path = absolute_path(positional[1]);

    auto inspected = inspect_linux_input(input);
    if (!inspected.ok()) {
        context.err << kProgramName << ": linux: "
                    << inspected.status().to_string() << "\n";
        return 3;
    }
    const LinuxInputScope& scope = inspected.value();
    if (scope.program_type != 10000) {
        context.err << kProgramName
                    << ": linux: 仅支持程序类型 10000（Linux 控制台），实际为 "
                    << scope.program_type << "\n";
        return 3;
    }
    if (scope.has_modules) {
        context.err << kProgramName
                    << ": linux: Linux 最小支持不支持模块（0x0C/0x0F 记录）\n";
        return 3;
    }
    for (const std::string& name : scope.library_names) {
        if (name == "krnln") continue;
        context.err << kProgramName
                    << ": linux: Linux 最小支持仅允许 krnln，发现额外支持库 \""
                    << name << "\"\n";
        return 3;
    }
    if (scope.has_windows) {
        context.err << kProgramName
                    << ": linux: Linux 目标不支持窗口/控件\n";
        return 3;
    }

    LinkImageBuild build;
    if (const int code = build_link_image_for_cli(
            context, input, false, build, {}, false, strict_all_return);
        code != 0) {
        return code;
    }
    // 预检之外的兜底：以绑定后的程序库表/窗口为准。
    if (build.has_windows) {
        context.err << kProgramName
                    << ": linux: Linux 目标不支持窗口/控件\n";
        return 3;
    }
    for (const std::string& name : build.library_names) {
        if (name == "krnln") continue;
        context.err << kProgramName
                    << ": linux: Linux 最小支持仅允许 krnln，发现额外支持库 \""
                    << name << "\"\n";
        return 3;
    }

    std::vector<std::uint8_t> elf;
    auto assembled = codegen::assemble_linux_elf(build.bytes, elf);
    if (!assembled.ok()) {
        context.err << kProgramName << ": linux: "
                    << assembled.status().to_string() << "\n";
        return 3;
    }
    std::string output_directory;
    if (auto status = ensure_parent_directory(output_path, output_directory);
        !status.ok()) {
        context.err << kProgramName << ": linux: " << status.to_string()
                    << "\n";
        return 5;
    }
    if (auto status = common::write_all(output_path, elf); !status.ok()) {
        context.err << kProgramName << ": linux: 写入失败: "
                    << status.to_string() << "\n";
        return 5;
    }

    const codegen::LinuxElfInfo& info = assembled.value();
    context.out << "linux: file=" << output_path
                << " bytes=" << elf.size()
                << " image=" << info.image_size
                << " ph3_filesz=0x" << std::hex << info.ph3_filesz
                << " bss_size=0x" << info.bss_size << std::dec
                << " image_offset=0x" << std::hex
                << codegen::kLinuxElfImageOffset << std::dec
                << " image_vaddr=0x" << std::hex
                << codegen::kLinuxElfImageVaddr << std::dec << "\n";
    return 0;
}


// C24-7：`--dump` 的 LinkPlan 诊断行（类方法裁剪 kept/total、槽桩数）。
std::string format_link_plan_dump(const LinkImageBuild& build) {
    std::ostringstream out;
    out << "link-plan: prune="
        << (build.link_plan_module_pruning
                ? "module"
                : (build.link_plan_class_pruning ? "normal" : "off"))
        << " " << build.link_plan_summary
        << " class_methods=" << build.class_methods_kept << "/"
        << build.class_methods_total << " stubs=" << build.class_stub_slots
        << "\n";
    return out.str();
}


namespace {

// W35：LinkImage 裸映像调试/对拍通路。
int link_image_command_impl(CommandContext& context) {
    bool dump = false;
    bool module = false;
    bool strict_all_return = false;
    std::vector<std::string> positional;
    positional.reserve(context.args.size());
    for (const std::string_view argument : context.args) {
        if (argument == "--dump") {
            dump = true;
        } else if (argument == "--module") {
            module = true;
        } else if (argument == "--strict-all-return") {
            strict_all_return = true;
        } else if (argument == "--debug-build") {
            context.err << kProgramName
                        << ": link-image: 该命令不支持 --debug-build"
                           "（编译器内部调试/对拍通路）\n";
            return 2;
        } else if (!argument.empty() && argument.front() == '-') {
            context.err << kProgramName << ": link-image: 未知选项 \""
                        << argument << "\"\n";
            return 2;
        } else {
            positional.emplace_back(argument);
        }
    }
    if (positional.size() != 2) {
        context.err << "用法: " << kProgramName
                    << " link-image [--dump] [--module] "
                       "[--strict-all-return] [--json] "
                       "<file.e|project_dir> <out.bin>\n";
        return 2;
    }
    const std::string input(positional[0]);
    const std::string output_path = absolute_path(positional[1]);
    LinkImageBuild build;
    if (const int code = build_link_image_for_cli(
            context, input, module, build, {}, false, strict_all_return);
        code != 0) {
        return code;
    }

    std::string output_directory;
    if (auto status = ensure_parent_directory(output_path, output_directory);
        !status.ok()) {
        context.err << kProgramName << ": link-image: "
                    << status.to_string() << "\n";
        return 5;
    }
    if (auto status = common::write_all(output_path, build.bytes);
        !status.ok()) {
        context.err << kProgramName << ": link-image: 写入失败: "
                    << status.to_string() << "\n";
        return 5;
    }

    const codegen::LinkImageSummary& summary = build.summary;
    context.out << "link-image: file=" << output_path
                << " bytes=" << build.bytes.size()
                << " records=" << summary.records.size()
                << " entry=0x" << std::hex << summary.entry << std::dec
                << " imports=" << summary.import_count
                << " fixups=" << summary.fixups.size()
                << " exports=" << summary.exports.size();
    if (!summary.unresolved_symbols.empty()) {
        context.out << " unresolved=" << summary.unresolved_symbols.size();
    }
    context.out << "\n";
    if (dump) {
        context.out << format_link_plan_dump(build);
        context.out << codegen::format_link_image_dump(summary);
    }
    return 0;
}


// W35：EPK（易包）生成——裸 LinkImage + 声明 `.ec`。
// 输出 `<out>.epk`，并在同目录写 `<out 去扩展>.ec`；默认 exe 路径不变。
int epk_command_impl(CommandContext& context) {
    constexpr std::string_view kUsage =
        "epk [--dump] [--force] [--strict-all-return] [--debug-build] "
        "[--json] <module.ec|project_dir> <out.epk> [选项]";
    bool dump = false;
    bool force = false;
    bool strict_all_return = false;
    bool debug_build = false;
    bool debug_build_explicit = false;
    std::vector<std::string> positional;
    positional.reserve(context.args.size());
    for (const std::string_view argument : context.args) {
        if (argument == "--dump") {
            dump = true;
        } else if (argument == "--force") {
            force = true;
        } else if (argument == "--strict-all-return") {
            strict_all_return = true;
        } else if (argument == "--debug-build") {
            debug_build = true;
            debug_build_explicit = true;
        } else if (!argument.empty() && argument.front() == '-') {
            return report_unknown_option(context.err, "epk", argument, kUsage);
        } else {
            positional.emplace_back(argument);
        }
    }
    // 与 exe/ec 一致：ECXX_DEBUG_BUILD=1 等价；显式参数优先。
    if (!debug_build_explicit) {
        if (const char* env = std::getenv("ECXX_DEBUG_BUILD");
            env != nullptr && std::string_view(env) == "1") {
            debug_build = true;
        }
    }
    if (positional.size() != 2) {
        const std::string_view names[] = {"<module.ec|project_dir>",
                                          "<out.epk>"};
        return report_positional_count(context.err, "epk", kUsage, positional,
                                       names);
    }
    const std::string input(positional[0]);
    // 2026-12-05：debug 统一生成 exe，不写 `.epk`/声明 `.ec`。
    if (debug_build) {
        const std::string exe_path =
            debug_exe_output_path(absolute_path(positional[1]));
        std::vector<std::string> routed_args;
        routed_args.emplace_back("--debug-build");
        if (strict_all_return) routed_args.emplace_back("--strict-all-return");
        routed_args.push_back(input);
        routed_args.push_back(exe_path);
        std::vector<std::string_view> views;
        views.reserve(routed_args.size());
        for (const std::string& argument : routed_args) {
            views.emplace_back(argument);
        }
        CommandContext routed{"exe", views, context.out, context.err};
        const int code = exe_command_impl(routed);
        if (code == 0) {
            context.out << "epk: debug_build=on exe=" << exe_path << "\n";
        }
        return code;
    }
    const std::string output_path = absolute_path(positional[1]);
    const std::filesystem::path output_native = utf8_native_path(output_path);
    if (output_native.empty()) {
        context.err << kProgramName << ": epk: 输出路径非法\n";
        return 2;
    }
    std::string module_name = utf8_native_string(output_native.stem());
    if (module_name.empty()) module_name = "module";
    // B101g：EPK 运行期按 import 键的**第一个** `.` 拆分“模块名.方法名”
    // （docs/reference/b82-epk-import.md §0/§2），模块短名含 `.` 会让运行时
    // 取到截断的 EPK 名，必然加载失败。写产物前直接拒绝（rc=3），不生成
    // EPK/声明 .ec。模块名即声明 `.ec` 0x0D 与 import 键前缀，与输出基名
    // 一致（ECL `-p` 语义）。
    if (module_name.find('.') != std::string::npos) {
        context.err << kProgramName << ": epk: 易包名“" << module_name
                    << "”包含“.”。EPK 运行期按第一个“.”拆分模块名与方法名，"
                       "该名字会导致加载失败；请改用不含“.”的输出文件名。\n";
        return 3;
    }
    std::filesystem::path declaration_native = output_native;
    declaration_native.replace_extension(".ec");
    const std::string declaration_path =
        utf8_native_string(declaration_native);

    LinkImageBuild build;
    if (const int code = build_link_image_for_cli(
            context, input, true, build, module_name, true,
            strict_all_return, debug_build, true);
        code != 0) {
        return code;
    }

    // B102：声明桩会覆盖同名带实现模块（消费者随后按空实现导入），必须在
    // 写 EPK 之前拒绝，避免留下半成品。`--dump` 追加诊断但仍写产物，因此
    // 与普通模式走同一覆盖保护（`--force` 可强制）。
    if (const int code = guard_ec_target_overwrite(
            context.err, "epk", declaration_path, true, force);
        code != 0) {
        return code;
    }

    std::string output_directory;
    if (auto status = ensure_parent_directory(output_path, output_directory);
        !status.ok()) {
        context.err << kProgramName << ": epk: " << status.to_string() << "\n";
        return 5;
    }
    if (auto status = common::write_all(output_path, build.bytes);
        !status.ok()) {
        context.err << kProgramName << ": epk: 写入 EPK 失败: "
                    << status.to_string() << "\n";
        // 写失败可能已留下半成品/截断文件；不要伪装成有效产物。
        (void)common::remove_file(output_path);
        return 5;
    }
    if (auto status = common::write_all(declaration_path,
                                        build.declaration_ec);
        !status.ok()) {
        context.err << kProgramName << ": epk: 写入声明 .ec 失败: "
                    << status.to_string() << "\n";
        // 声明 .ec 是 EPK 的配套产物；任一写失败即视为整体失败，
        // 删除已写出的 EPK，避免留下无法配套使用的半成品。
        (void)common::remove_file(declaration_path);
        (void)common::remove_file(output_path);
        return 5;
    }

    const codegen::LinkImageSummary& summary = build.summary;
    context.out << "epk: file=" << output_path
                << " declaration=" << declaration_path
                << " bytes=" << build.bytes.size()
                << " declaration_bytes=" << build.declaration_ec.size()
                << " records=" << summary.records.size()
                << " entry=0x" << std::hex << summary.entry << std::dec
                << " imports=" << summary.import_count
                << " fixups=" << summary.fixups.size()
                << " exports=" << summary.exports.size();
    if (!summary.unresolved_symbols.empty()) {
        context.out << " unresolved=" << summary.unresolved_symbols.size();
    }
    context.out << "\n";
    if (dump) {
        context.out << format_link_plan_dump(build);
        context.out << codegen::format_link_image_dump(summary);
    }
    return 0;
}

}  // namespace

int link_image_command(CommandContext& context) {
    if (!has_json_flag(context.args)) return link_image_command_impl(context);
    std::vector<std::string_view> forwarded;
    strip_json_flag(context.args, forwarded);
    const std::vector<std::string> positional =
        tool_json_positionals(forwarded, {});
    ToolJsonRequest request;
    request.command = "link-image";
    if (!positional.empty()) request.input = positional[0];
    if (positional.size() >= 2) request.output = positional[1];
    return run_tool_json(context, forwarded, &link_image_command_impl,
                         std::move(request));
}

int epk_command(CommandContext& context) {
    if (!has_json_flag(context.args)) return epk_command_impl(context);
    std::vector<std::string_view> forwarded;
    strip_json_flag(context.args, forwarded);
    const std::vector<std::string> positional =
        tool_json_positionals(forwarded, {});
    ToolJsonRequest request;
    request.command = "epk";
    if (!positional.empty()) request.input = positional[0];
    bool debug_build = false;
    for (const std::string_view argument : forwarded) {
        if (argument == "--debug-build") debug_build = true;
    }
    if (const char* env = std::getenv("ECXX_DEBUG_BUILD");
        env != nullptr && std::string_view(env) == "1") {
        debug_build = true;
    }
    if (positional.size() >= 2) {
        if (debug_build) {
            // debug 只产出 exe，不写 EPK/声明 .ec。
            request.output = debug_exe_output_path(positional[1]);
        } else {
            request.output = positional[1];
            // epk 同时写 `<out 去扩展>.ec` 声明桩。
            const std::filesystem::path native =
                utf8_native_path(positional[1]);
            if (!native.empty()) {
                std::filesystem::path declaration = native;
                declaration.replace_extension(".ec");
                request.extra_outputs.push_back(
                    utf8_native_string(declaration));
            }
        }
    }
    return run_tool_json(context, forwarded, &epk_command_impl,
                         std::move(request));
}


// W34：最小 loader exe 调试通路——LinkImage 内嵌为 PE32，运行期交给
// krnln 的 GetNewSock 入口。不影响默认 exe 路径（默认已是 LinkImage）。
int loader_exe_command(CommandContext& context) {
    bool dump = false;
    bool strict_all_return = false;
    std::vector<std::string> positional;
    positional.reserve(context.args.size());
    for (const std::string_view argument : context.args) {
        if (argument == "--dump") {
            dump = true;
        } else if (argument == "--strict-all-return") {
            strict_all_return = true;
        } else if (argument == "--debug-build") {
            context.err << kProgramName
                        << ": loader-exe: 该命令不支持 --debug-build"
                           "（编译器内部调试/对拍通路）\n";
            return 2;
        } else if (!argument.empty() && argument.front() == '-') {
            context.err << kProgramName << ": loader-exe: 未知选项 \""
                        << argument << "\"\n";
            return 2;
        } else {
            positional.emplace_back(argument);
        }
    }
    if (positional.size() != 2) {
        context.err << "用法: " << kProgramName
                    << " loader-exe [--dump] [--strict-all-return] "
                       "<file.e|project_dir> <out.exe>\n";
        return 2;
    }
    const std::string input(positional[0]);
    const std::string output_path = absolute_path(positional[1]);
    LinkImageBuild build;
    if (const int code = build_link_image_for_cli(
            context, input, false, build, {}, false, strict_all_return);
        code != 0) {
        return code;
    }

    auto loader = codegen::emit_loader_exe(build.bytes);
    if (!loader.ok()) {
        context.err << kProgramName << ": loader-exe: "
                    << loader.status().to_string() << "\n";
        return 3;
    }

    std::string output_directory;
    if (auto status = ensure_parent_directory(output_path, output_directory);
        !status.ok()) {
        context.err << kProgramName << ": loader-exe: "
                    << status.to_string() << "\n";
        return 5;
    }
    if (auto status = common::write_all(output_path, loader.value().bytes);
        !status.ok()) {
        context.err << kProgramName << ": loader-exe: 写入失败: "
                    << status.to_string() << "\n";
        return 5;
    }

    const codegen::LoaderExeInfo& info = loader.value().info;
    context.out << "loader-exe: file=" << output_path
                << " bytes=" << loader.value().bytes.size()
                << " image_size=" << build.bytes.size()
                << " image_rva=0x" << std::hex << info.image_rva
                << " entry=0x" << info.entry_rva
                << " imports=" << info.import_dlls.size() << std::dec
                << "\n";
    if (dump) {
        context.out << codegen::format_link_image_dump(build.summary);
        context.out << codegen::format_loader_exe_dump(info);
    }
    return 0;
}
}  // namespace ecxx::cli
