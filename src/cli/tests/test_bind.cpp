// ecxx — test_bind.cpp 自测用例
#include "cli/tests/self_test_common.h"

#include "bind/bind.h"
#include "bind/module_import_internal.h"
#include "bind/return_check.h"
#include "libmeta/reader.h"

namespace ecxx::cli {
namespace detail {

W10BStats g_w10b_stats;

std::string w10b_config(std::string_view name) {
    return std::string("{\n"
                       "  \"程序类型\": 1,\n"
                       "  \"名称\": \"") +
           std::string(name) +
           "\",\n"
           "  \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
           "  \"支持库\": [\"krnln\"],\n"
           "  \"模块\": []\n"
           "}\n";
}

std::string w10b_tag_signature(const ast::Program& program) {
    std::string signature;
    signature.reserve(program.vars.size() * 8 + program.methods.size() * 8 + 64);
    const auto add = [&signature](std::uint32_t tag) {
        signature += std::to_string(tag);
        signature.push_back(',');
    };
    for (const ast::Assembly& assembly : program.assemblies) add(assembly.tag);
    for (const ast::Method& method : program.methods) {
        add(method.tag);
        add(method.owner);
        add(method.ret_type);
    }
    for (const ast::VarDecl& var : program.vars) {
        add(var.tag);
        add(var.type);
    }
    for (const ast::ConstDecl& constant : program.consts) add(constant.tag);
    for (const ast::TypeDecl& type : program.types) add(type.tag);
    for (const ast::DllDecl& dll : program.dlls) add(dll.tag);
    for (const ast::Ref& ref : program.arena.refs) {
        add(ref.bound != 0 ? ref.tag : 0);
        add(ref.lib);
        signature += static_cast<char>('0' + static_cast<int>(ref.kind));
        signature.push_back(';');
    }
    return signature;
}

Status w10b_parse_and_bind(const std::string& directory,
                           text::ParseTxtProject& project,
                           bind::BindResult& result,
                           double& bind_ms) {
    text::ParseTxtOptions parse_options;
    auto parsed = text::parse_txt(directory, parse_options);
    if (!parsed.ok()) {
        return fail("w10b parse_txt: " + parsed.status().to_string());
    }
    project = parsed.take();
    bind::BindOptions options;
    options.project_dir = directory;
    const auto start = BenchClock::now();
    auto bound = bind::bind_program(project.program, options);
    bind_ms = elapsed_ms(start, BenchClock::now());
    if (!bound.ok()) {
        return fail("w10b bind: " + bound.status().to_string());
    }
    result = bound.take();
    return {};
}

Status w10b_make_project(
    const std::vector<std::pair<std::string, std::string>>& files,
    std::string& directory) {
    directory = w13b_make_directory();
    if (directory.empty()) return fail("w10b: 无法创建临时目录");
    if (auto status = w13b_write_project(directory, files); !status.ok()) {
        return status;
    }
    return {};
}

Status test_w10b_probes() {
    const std::string root = w13b_repo_root();
    std::vector<std::string> directories;
    directories.reserve(std::size(kW13BProbes) + 1);
    for (const char* name : kW13BProbes) {
        directories.push_back(w13b_probe_path(root, name));
    }
    directories.push_back(common::path_join(
        root,
        common::path_join(
            "docs",
            common::path_join("reference",
                              common::path_join("text-project-examples",
                                                "minimal")))));

    const auto probes_start = BenchClock::now();
    double total_bind = 0.0;
    for (const std::string& directory : directories) {
        if (!common::path_exists(directory)) {
            return fail("w10b probe missing: " + directory);
        }
        text::ParseTxtProject first;
        bind::BindResult first_result;
        double first_ms = 0.0;
        if (auto status = w10b_parse_and_bind(directory, first, first_result,
                                              first_ms);
            !status.ok()) {
            return status;
        }
        if (first_result.stats.errors != 0) {
            std::string detail;
            for (const bind::BindDiagnostic& diagnostic :
                 first_result.diagnostics) {
                if (!detail.empty()) detail += "; ";
                detail += diagnostic.code + ":" + diagnostic.name;
            }
            return fail("w10b probe errors: " + directory + " -> " + detail);
        }
        text::ParseTxtProject second;
        bind::BindResult second_result;
        double second_ms = 0.0;
        if (auto status = w10b_parse_and_bind(directory, second, second_result,
                                              second_ms);
            !status.ok()) {
            return status;
        }
        if (w10b_tag_signature(first.program) !=
            w10b_tag_signature(second.program)) {
            return fail("w10b deterministic tags: " + directory);
        }
        total_bind += first_ms;
        ++g_w10b_stats.projects;
        g_w10b_stats.bound += first_result.stats.bound;
        g_w10b_stats.tags += first_result.stats.tags_assigned;
    }
    const double probes_ms =
        elapsed_ms(probes_start, BenchClock::now());
    g_w10b_stats.probes_ms = probes_ms;
    g_w10b_stats.bind_ms = total_bind;
    // 预算 100ms；CPU 争用下放宽到 2 倍，仍拒绝明显退化。实际值见
    // W10B:BENCH probes11。
    if (probes_ms >= 200.0) {
        return fail("w10b perf: probes11 parse+bind=" +
                    std::to_string(probes_ms) + "ms (budget 200ms)");
    }
    return {};
}

Status test_w10b_unresolved() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("unresolved")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main, , 未解析\n"
         ".子程序 _启动子程序, 整数型\n"
         "    不存在的子程序 ()\n"
         "    x ＝ 1\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status =
            w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    // ECL 名称连接错误已细分（未定义子程序→ECL_37、变量→ECL_30）；
    // 其它未找到路径仍可能产生 BIND_NOT_FOUND。
    const std::uint32_t not_found =
        result.count("ECL_37") + result.count("ECL_30") +
        result.count(bind::diagnostic_code_not_found());
    g_w10b_stats.notfound += not_found;
    if (result.stats.errors != 2 || not_found != 2) {
        return fail("w10b unresolved: errors=" +
                    std::to_string(result.stats.errors) + " notfound=" +
                    std::to_string(not_found));
    }
    std::unordered_set<std::string> names;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        names.insert(diagnostic.name);
        if (diagnostic.severity != bind::Severity::Error) {
            return fail("w10b unresolved: severity");
        }
        if (diagnostic.code == bind::diagnostic_code_not_found() ||
            diagnostic.code == "ECL_37" || diagnostic.code == "ECL_30") {
            // W9d：未解析引用必须带 txt 文件:行:列。
            if (diagnostic.file != "代码/main.e.txt" || diagnostic.line == 0 ||
                diagnostic.column == 0) {
                return fail("w9d unresolved location: file=" +
                            diagnostic.file + " line=" +
                            std::to_string(diagnostic.line) + " col=" +
                            std::to_string(diagnostic.column));
            }
        }
    }
    if (names.count("不存在的子程序") == 0 || names.count("x") == 0) {
        return fail("w10b unresolved: names missing");
    }
    const auto cli = run_cli({"check", directory});
    if (cli.code != 1) {
        return fail("w10b unresolved: check exit=" +
                    std::to_string(cli.code));
    }
    if (cli.out.find("ECL_37") == std::string::npos ||
        cli.out.find("ECL_30") == std::string::npos) {
        return fail("w10b unresolved: check output missing code");
    }
    return {};
}

Status test_w10b_ambiguity() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("ambiguous")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 A, , 甲\n"
         ".子程序 共同, 整数型\n"
         "    返回 (0)\n"
         ".程序集 B, , 乙\n"
         ".子程序 共同, 整数型\n"
         "    返回 (0)\n"
         ".程序集 C, , 丙\n"
         ".子程序 _启动子程序, 整数型\n"
         "    共同 ()\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status =
            w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    const std::uint32_t ambiguous =
        result.count(bind::diagnostic_code_ambiguous());
    g_w10b_stats.ambiguous += ambiguous;
    if (ambiguous != 1 || result.stats.errors != 1) {
        return fail("w10b ambiguity: ambiguous=" +
                    std::to_string(ambiguous) + " errors=" +
                    std::to_string(result.stats.errors));
    }
    const bind::BindDiagnostic* found = nullptr;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == bind::diagnostic_code_ambiguous()) {
            found = &diagnostic;
            break;
        }
    }
    if (found == nullptr || found->candidates.size() != 2) {
        return fail("w10b ambiguity: candidates != 2");
    }
    std::unordered_set<std::string> owners;
    for (const bind::Candidate& candidate : found->candidates) {
        if (candidate.tag == 0) return fail("w10b ambiguity: candidate tag=0");
        owners.insert(candidate.owner);
        if (candidate.kind != "子程序") {
            return fail("w10b ambiguity: candidate kind");
        }
    }
    if (owners.count("A") == 0 || owners.count("B") == 0) {
        return fail("w10b ambiguity: owners missing");
    }
    const auto cli = run_cli({"check", directory});
    if (cli.code != 1) {
        return fail("w10b ambiguity: check exit=" +
                    std::to_string(cli.code));
    }
    return {};
}

Status test_w10b_user_vs_lib() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("user-lib")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main, , 冲突\n"
         ".子程序 字符, 整数型\n"
         "    返回 (0)\n"
         ".子程序 _启动子程序, 整数型\n"
         "    字符 ()\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status =
            w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    const std::uint32_t ambiguous =
        result.count(bind::diagnostic_code_ambiguous());
    g_w10b_stats.ambiguous += ambiguous;
    // R12 用户口径：工程自身声明优先于支持库命令（canonical/egName 回退）。
    // 同名用户子程序不再与 krnln `字符` 形成歧义。
    if (ambiguous != 0 || result.stats.errors != 0) {
        return fail("w10b user-vs-lib: ambiguous=" +
                    std::to_string(ambiguous) + " errors=" +
                    std::to_string(result.stats.errors));
    }
    bool bound_user = false;
    for (const ast::Ref& ref : project.program.arena.refs) {
        if (ref.bound == 0 || ref.kind != ast::RefKind::Method) continue;
        if (std::string(ast::string_at(project.program, ref.name)) ==
            "字符") {
            bound_user = true;
        }
    }
    if (!bound_user) {
        return fail("w10b user-vs-lib: 字符 未绑定到工程自身子程序");
    }
    return {};
}

Status test_w10b_dot_e() {
    // 有效 .e 样本：console/test1 等 0 错误。
    const std::string desktop = w9_desktop_root();
    std::vector<std::string> roots;
    if (!desktop.empty()) roots.push_back(desktop);
    roots.push_back("..");
    for (const char* relative : {"test2/console.e", "test2/test1.e"}) {
        std::string path;
        for (const std::string& root : roots) {
            const std::string candidate = common::path_join(root, relative);
            if (common::path_exists(candidate)) {
                path = candidate;
                break;
            }
        }
        if (path.empty()) continue;
        ast::Program program;
        double parse_ms = 0.0;
        std::size_t file_size = 0;
        if (auto status = w9_parse_path(path, program, parse_ms, file_size,
                                        nullptr);
            !status.ok()) {
            return fail("w10b .e parse: " + path + ": " + status.to_string());
        }
        bind::BindOptions options;
        options.source_name = path;
        options.project_dir = common::parent_path(path);
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("w10b .e check: " + checked.status().to_string());
        }
        g_w10b_stats.tag_errors += checked.value().stats.errors;
        if (checked.value().stats.errors != 0) {
            std::string detail;
            for (const bind::BindDiagnostic& diagnostic :
                 checked.value().diagnostics) {
                if (!detail.empty()) detail += "; ";
                detail += diagnostic.code + ":" + diagnostic.name;
            }
            return fail("w10b .e sample errors: " + path + " -> " + detail);
        }
        ++g_w10b_stats.e_samples;
    }

    // 占位 TAG（方法表外 0x04010014）→ BIND_NOT_FOUND。
    {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        ast::Ref ref;
        ref.kind = ast::RefKind::Method;
        ref.tag = 0x04010014u;
        ref.lib = 0xFFFEu;
        ref.bound = 1;
        ref.name = builder.intern("占位子程序");
        const ast::RefId ref_id = builder.add_ref(ref);
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        const ast::StmtId block_id = builder.add_stmt(block);
        ast::Method method;
        method.name = builder.intern("m");
        method.tag = 0x04010001u;
        method.body = block_id;
        program.methods.push_back(method);
        // 让引用进入方法体，模拟真实调用行。
        ast::Stmt call;
        call.kind = ast::StmtKind::CallStmt;
        call.ref = ref_id;
        const ast::StmtId call_id = builder.add_stmt(call);
        const ast::StmtId kids[1] = {call_id};
        program.arena.stmts[block_id - 1].kids =
            builder.add_stmt_children(std::span<const ast::StmtId>(kids, 1));

        bind::BindOptions options;
        options.source_name = "placeholder.e";
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("w10b placeholder: " + checked.status().to_string());
        }
        const std::uint32_t not_found =
            checked.value().count(bind::diagnostic_code_not_found());
        g_w10b_stats.notfound += not_found;
        if (not_found == 0) {
            return fail("w10b placeholder: 未报 BIND_NOT_FOUND");
        }
    }

    // 重复 TAG → BIND_TAG_DUPLICATE。
    {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        for (int i = 0; i < 2; ++i) {
            ast::Stmt block;
            block.kind = ast::StmtKind::Block;
            ast::Method method;
            method.name = builder.intern(i == 0 ? "重复A" : "重复B");
            method.tag = 0x04010002u;
            method.body = builder.add_stmt(block);
            program.methods.push_back(method);
        }
        bind::BindOptions options;
        options.source_name = "duplicate.e";
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("w10b duplicate: " + checked.status().to_string());
        }
        const std::uint32_t duplicates =
            checked.value().count(bind::diagnostic_code_tag_duplicate());
        g_w10b_stats.tag_errors += duplicates;
        if (duplicates == 0) {
            return fail("w10b duplicate: 未报 BIND_TAG_DUPLICATE");
        }
    }
    return {};
}

Status test_w10b_inheritance() {
    struct Case {
        const char* name;
        const char* code;
        const char* expect_code;  // nullptr = 0 错误
    };
    const Case cases[] = {
        {"override",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 父, , 基类\n"
         ".子程序 方法A, 整数型\n"
         "    返回 (0)\n"
         ".程序集 子, 公开, 派生\n"
         ".继承 父\n"
         ".子程序 方法A, 整数型\n"
         "    返回 (0)\n"
         ".子程序 _启动子程序, 整数型\n"
         "    返回 (0)\n",
         nullptr},
        {"same_class",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 类1, , 类\n"
         ".子程序 方法A, 整数型\n"
         "    返回 (0)\n"
         ".子程序 方法A, 整数型\n"
         "    返回 (0)\n"
         ".子程序 _启动子程序, 整数型\n"
         "    返回 (0)\n",
         "ECL_10128"},  // C40-1：同类内重复方法 = ECL 10128（不是 10128 以外的码）
        {"cycle",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 A, , 甲\n"
         ".继承 B\n"
         ".子程序 _启动子程序, 整数型\n"
         "    返回 (0)\n"
         ".程序集 B, , 乙\n"
         ".继承 A\n"
         ".子程序 方法B, 整数型\n"
         "    返回 (0)\n",
         "ECL_10113"},
        {"member_override",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 父, , 基类\n"
         ".程序集变量 a, 整数型\n"
         ".子程序 _启动子程序, 整数型\n"
         "    返回 (0)\n"
         ".程序集 子, 公开, 派生\n"
         ".继承 父\n"
         ".程序集变量 a, 整数型\n"
         ".子程序 方法A, 整数型\n"
         "    返回 (0)\n",
         "DECL_DUPLICATE"},
    };
    for (const Case& item : cases) {
        std::string directory;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config(item.name)},
            {"代码/main.e.txt", item.code}};
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        double bind_ms = 0.0;
        if (auto status =
                w10b_parse_and_bind(directory, project, result, bind_ms);
            !status.ok()) {
            return status;
        }
        if (item.expect_code == nullptr) {
            if (!result.ok()) {
                return fail(std::string("w10b inheritance ") + item.name +
                            ": expected clean, errors=" +
                            std::to_string(result.stats.errors));
            }
        } else {
            const std::uint32_t count = result.count(item.expect_code);
            if (count == 0) {
                return fail(std::string("w10b inheritance ") + item.name +
                            ": missing " + item.expect_code);
            }
        }
    }
    return {};
}

Status test_w10b_decl_duplicates() {
    struct Case {
        const char* name;
        const char* code;
        bool expect_decl;
        bool expect_clean;  // 无任何绑定错误
    };
    const Case cases[] = {
        {"param_local",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main, , 参数局部同名\n"
         ".子程序 工作, 整数型\n"
         "    .参数 a, 整数型\n"
         "    .局部变量 a, 整数型\n"
         "    返回 (0)\n",
         true, false},
        {"locals",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main, , 重复局部\n"
         ".子程序 _启动子程序, 整数型\n"
         "    .局部变量 a, 整数型\n"
         "    .局部变量 a, 整数型\n"
         "    返回 (0)\n",
         true, false},
        {"local_member",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main, , 局部成员同名\n"
         ".程序集变量 a, 整数型\n"
         ".子程序 _启动子程序, 整数型\n"
         "    .局部变量 a, 整数型\n"
         "    返回 (0)\n",
         true, false},
        {"local_global",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".全局变量 a, 整数型\n"
         ".程序集 main, , 局部全局同名\n"
         ".子程序 _启动子程序, 整数型\n"
         "    .局部变量 a, 整数型\n"
         "    返回 (0)\n",
         true, false},
        {"member_global",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".全局变量 a, 整数型\n"
         ".程序集 main, , 成员全局同名\n"
         ".程序集变量 a, 整数型\n"
         ".子程序 _启动子程序, 整数型\n"
         "    返回 (0)\n",
         true, false},
        {"methods_reuse_locals",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main, , 方法间复用局部名\n"
         ".子程序 甲, 整数型\n"
         "    .局部变量 a, 整数型\n"
         "    返回 (0)\n"
         ".子程序 乙, 整数型\n"
         "    .局部变量 a, 整数型\n"
         "    返回 (0)\n",
         false, true},
        {"constants",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".常量 c, \"1\"\n"
         ".常量 c, \"2\"\n"
         ".程序集 main, , 重复常量\n"
         ".子程序 _启动子程序, 整数型\n"
         "    .局部变量 t, 文本型\n"
         "    t ＝ #c\n"
         "    返回 (0)\n",
         true, false},
    };
    for (const Case& item : cases) {
        std::string directory;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config(item.name)},
            {"代码/main.e.txt", item.code}};
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        double bind_ms = 0.0;
        if (auto status =
                w10b_parse_and_bind(directory, project, result, bind_ms);
            !status.ok()) {
            return status;
        }
        // 批73：同一方法内参数/局部重名映射 ECL_10138；参数+参数 ECL_10137；
        // 常量重复 ECL_10133；其余类别仍是 DECL_DUPLICATE。本用例只关心
        // “有无重复诊断”。
        const std::uint32_t declarations =
            result.count(bind::diagnostic_code_decl_duplicate()) +
            result.count("ECL_10138") + result.count("ECL_10137") +
            result.count("ECL_10133");
        if ((declarations != 0) != item.expect_decl) {
            return fail(std::string("w10b decl dup ") + item.name +
                        ": decl=" + std::to_string(declarations));
        }
        if (item.expect_decl) {
            // W9d：至少一处重复诊断指向声明行。
            bool located = false;
            for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
                if (diagnostic.code != bind::diagnostic_code_decl_duplicate() &&
                    diagnostic.code != "ECL_10138" &&
                    diagnostic.code != "ECL_10137" &&
                    diagnostic.code != "ECL_10133") {
                    continue;
                }
                if (!diagnostic.file.empty() && diagnostic.line != 0 &&
                    diagnostic.column != 0) {
                    located = true;
                    break;
                }
            }
            if (!located) {
                return fail(std::string("w9d decl dup location: ") + item.name);
            }
        }
        if (item.expect_clean && !result.ok()) {
            return fail(std::string("w10b decl dup ") + item.name +
                        ": expected clean, errors=" +
                        std::to_string(result.stats.errors));
        }
    }
    return {};
}

// C23-2：模块导入合成的 `__HIDDEN_TEMP_MOD__` 平坦程序集（含内部方法）
// 不计入用户命名空间判重；用户自己的同名程序集/方法仍必须报重复诊断
// （程序集 → DECL_DUPLICATE，方法 → ECL_10128，C40-1）。
Status test_c23_hidden_temp_assembly_duplicate() {
    struct Case {
        const char* name;
        const char* assembly;
        int count;          // 同名程序集数量
        bool same_method;   // 程序集内方法同名
        bool expect_decl;
    };
    const Case cases[] = {
        {"hidden_temp", "__HIDDEN_TEMP_MOD__", 2, false, false},
        {"hidden_methods", "__HIDDEN_TEMP_MOD__", 1, true, false},
        {"user_duplicate", "同名程序集", 2, false, true},
        {"user_methods", "同名程序集", 1, true, true},
    };
    for (const Case& item : cases) {
        std::string code = ".版本 2\n.支持库 krnln\n";
        for (int i = 0; i < item.count; ++i) {
            code += ".程序集 " + std::string(item.assembly) + ", , 公开\n";
            code += ".子程序 方法A, 整数型\n    返回 (0)\n";
            if (item.same_method) {
                code += ".子程序 方法A, 整数型\n    返回 (0)\n";
            } else {
                code += ".子程序 方法B, 整数型\n    返回 (0)\n";
            }
        }
        code += ".子程序 _启动子程序, 整数型\n    返回 (0)\n";
        std::string directory;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config(item.name)},
            {"代码/main.e.txt", code}};
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        double bind_ms = 0.0;
        if (auto status =
                w10b_parse_and_bind(directory, project, result, bind_ms);
            !status.ok()) {
            return status;
        }
        // C40-1：重复方法细分为 ECL_10128，其余重复声明仍是
        // DECL_DUPLICATE；B123 起程序集重复 = ECL_10130。本用例只关心
        // “有无重复诊断”。
        const std::uint32_t declarations =
            result.count(bind::diagnostic_code_decl_duplicate()) +
            result.count("ECL_10128") + result.count("ECL_10131") +
            result.count("ECL_10134") + result.count("ECL_10130");
        if ((declarations != 0) != item.expect_decl) {
            return fail(std::string("c23 hidden temp ") + item.name +
                        ": decl=" + std::to_string(declarations));
        }
        if (!item.expect_decl && !result.ok()) {
            return fail(std::string("c23 hidden temp ") + item.name +
                        ": expected clean, errors=" +
                        std::to_string(result.stats.errors));
        }
    }
    return {};
}

// ---------- W10D：调用参数检查 ----------

W10DStats g_w10d_stats;

Status test_w10d_valid() {
    // 关键回归：有效探针（含空实参/数组命令/通用型参数）不得误报。
    const std::string root = w13b_repo_root();
    const std::string probe = w13b_probe_path(root, "09_arrtext_a");
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(probe, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    if (!result.ok()) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (!detail.empty()) detail += "; ";
            detail += diagnostic.code + ":" + diagnostic.name;
        }
        return fail("w10d valid probe errors: " + detail);
    }
    ++g_w10d_stats.valid;

    // console.e：真实 .e 样本，0 错误。
    const std::string desktop = w9_desktop_root();
    std::vector<std::string> roots;
    if (!desktop.empty()) roots.push_back(desktop);
    roots.push_back("..");
    for (const std::string& base : roots) {
        const std::string path = common::path_join(base, "test2/console.e");
        if (!common::path_exists(path)) continue;
        ast::Program program;
        double parse_ms = 0.0;
        std::size_t file_size = 0;
        if (auto status =
                w9_parse_path(path, program, parse_ms, file_size, nullptr);
            !status.ok()) {
            return fail("w10d console.e parse: " + status.to_string());
        }
        bind::BindOptions options;
        options.source_name = path;
        options.project_dir = common::parent_path(path);
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("w10d console.e check: " + checked.status().to_string());
        }
        if (checked.value().stats.errors != 0) {
            std::string detail;
            for (const bind::BindDiagnostic& diagnostic :
                 checked.value().diagnostics) {
                if (!detail.empty()) detail += "; ";
                detail += diagnostic.code + ":" + diagnostic.name;
            }
            return fail("w10d console.e errors: " + detail);
        }
        ++g_w10d_stats.valid;
        break;
    }
    return {};
}

Status test_w10d_counts() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("w10d-count")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main, , 参数个数\n"
         ".子程序 工作, 整数型\n"
         "    .参数 a, 整数型\n"
         "    .参数 b, 整数型\n"
         "    返回 (0)\n"
         ".子程序 _启动子程序, 整数型\n"
         "    工作 (1)\n"
         "    工作 (1, 2, 3)\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    const std::uint32_t too_few =
        result.count(bind::diagnostic_code_arg_count_too_few());
    const std::uint32_t too_many =
        result.count(bind::diagnostic_code_arg_count_too_many());
    g_w10d_stats.too_few += too_few;
    g_w10d_stats.too_many += too_many;
    if (result.stats.errors != 2 || too_few != 1 || too_many != 1) {
        return fail("w10d counts: errors=" +
                    std::to_string(result.stats.errors) + " too_few=" +
                    std::to_string(too_few) + " too_many=" +
                    std::to_string(too_many));
    }
    bool located_few = false;
    bool located_many = false;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.file != "代码/main.e.txt" || diagnostic.column == 0) {
            return fail("w10d counts: location missing");
        }
        if (diagnostic.code == bind::diagnostic_code_arg_count_too_few() &&
            diagnostic.line == 9) {
            located_few = true;
        }
        if (diagnostic.code == bind::diagnostic_code_arg_count_too_many() &&
            diagnostic.line == 10) {
            located_many = true;
        }
    }
    if (!located_few || !located_many) {
        return fail("w10d counts: line numbers wrong");
    }
    const auto cli = run_cli({"check", directory});
    if (cli.code != 1 ||
        cli.out.find("ECL_10042") == std::string::npos ||
        cli.out.find("ECL_10041") == std::string::npos) {
        return fail("w10d counts: check exit/output");
    }
    return {};
}

Status test_w10d_ref_array() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("w10d-ref-array")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main, , 参考数组\n"
         ".子程序 工作, 整数型\n"
         "    .参数 p, 整数型, 参考\n"
         "    .参数 arr, 整数型, 数组\n"
         "    返回 (0)\n"
         ".子程序 _启动子程序, 整数型\n"
         "    工作 (1, 2)\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    const std::uint32_t ref_required =
        result.count(bind::diagnostic_code_arg_ref_required());
    const std::uint32_t array_required =
        result.count(bind::diagnostic_code_arg_array_required());
    g_w10d_stats.ref_required += ref_required;
    g_w10d_stats.array_required += array_required;
    // W30：ECL 实测标量参考参数允许传非左值（codegen 用临时槽），
    // 因此这里只剩“数组参数传标量”一个错误。
    if (result.stats.errors != 1 || ref_required != 0 ||
        array_required != 1) {
        return fail("w10d ref/array: errors=" +
                    std::to_string(result.stats.errors) + " ref=" +
                    std::to_string(ref_required) + " array=" +
                    std::to_string(array_required));
    }
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.file != "代码/main.e.txt" || diagnostic.line != 9 ||
            diagnostic.column == 0) {
            return fail("w10d ref/array: location missing");
        }
    }
    const auto cli = run_cli({"check", directory});
    if (cli.code != 1 ||
        cli.out.find("ECL_10044") == std::string::npos ||
        cli.out.find("ARG_REF_REQUIRED") != std::string::npos) {
        return fail("w10d ref/array: check exit/output");
    }
    return {};
}

// ---------- W11：返回值检查（ECL 10044/10022/10066） ----------

Status test_w11_return_type() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("w11-return-type")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main, , 返回类型\n"
         ".子程序 f_text, 整数型\n"
         "    返回 (“文本”)\n"
         ".子程序 f_void\n"
         "    返回 (1)\n"
         ".子程序 f_num, 整数型\n"
         "    返回 (1.5)\n"
         ".子程序 g_void\n"
         "    返回 ()\n"
         ".子程序 f_voidcall, 整数型\n"
         "    返回 (g_void ())\n"
         ".子程序 f_bool, 整数型\n"
         "    返回 (真)\n"
         ".子程序 f_unreached, 整数型\n"
         "    返回 (“不可达”)\n"
         ".子程序 _启动子程序, 整数型\n"
         "    f_text ()\n"
         "    f_void ()\n"
         "    f_num ()\n"
         "    f_voidcall ()\n"
         "    f_bool ()\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    const std::uint32_t mismatch =
        result.count(bind::kReturnTypeMismatchCode);
    const std::uint32_t void_value =
        result.count(bind::kReturnVoidValueCode);
    if (result.stats.errors != 4 || mismatch != 3 || void_value != 1) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (!detail.empty()) detail += "; ";
            detail += diagnostic.code + ":" + diagnostic.name;
        }
        return fail("w11 return type: errors=" +
                    std::to_string(result.stats.errors) + " 10044=" +
                    std::to_string(mismatch) + " 10066=" +
                    std::to_string(void_value) + " detail=" + detail);
    }
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.file != "代码/main.e.txt" || diagnostic.line == 0 ||
            diagnostic.column == 0) {
            return fail("w11 return type: location missing for " +
                        diagnostic.code);
        }
        if (diagnostic.code == bind::kReturnTypeMismatchCode &&
            diagnostic.message.find("不能将“") == std::string::npos) {
            return fail("w11 return type: message text mismatch");
        }
        if (diagnostic.code == bind::kReturnVoidValueCode &&
            diagnostic.message !=
                "用作提供参数数据的子语句未返回数据。") {
            return fail("w11 return type: 10066 message mismatch");
        }
    }
    // 可达性门控：未被调用的坏方法（f_unreached）不得产生诊断。
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.name == "f_unreached") {
            return fail("w11 return type: unreachable method checked");
        }
    }
    const auto cli = run_cli({"check", directory});
    if (cli.code != 1 ||
        cli.out.find("ECL_10044") == std::string::npos ||
        cli.out.find("ECL_10066") == std::string::npos) {
        return fail("w11 return type: check exit/output code=" +
                    std::to_string(cli.code));
    }
    return {};
}

Status test_w11_return_complete() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("w11-return-complete")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main, , 返回完备性\n"
         ".子程序 c_none, 整数型\n"
         "    .局部变量 x, 整数型\n"
         "    x ＝ 1\n"
         ".子程序 c_if, 整数型\n"
         "    .如果 (1 ＝ 1)\n"
         "        返回 (1)\n"
         "    .否则\n"
         "    .如果结束\n"
         ".子程序 c_tail, 整数型\n"
         "    .如果 (1 ＝ 1)\n"
         "        返回 (1)\n"
         "    .否则\n"
         "    .如果结束\n"
         "    返回 (0)\n"
         ".子程序 c_both, 整数型\n"
         "    .如果 (1 ＝ 1)\n"
         "        返回 (1)\n"
         "    .否则\n"
         "        返回 (2)\n"
         "    .如果结束\n"
         ".子程序 c_judge, 整数型\n"
         "    .判断开始 (1 ＝ 1)\n"
         "        返回 (1)\n"
         "    .判断结束\n"
         ".子程序 c_judge_ok, 整数型\n"
         "    .判断开始 (1 ＝ 1)\n"
         "        返回 (1)\n"
         "    .默认\n"
         "        返回 (2)\n"
         "    .判断结束\n"
         ".子程序 c_loop, 整数型\n"
         "    .计次循环首 (3, )\n"
         "        返回 (1)\n"
         "    .计次循环尾 ()\n"
         ".子程序 _启动子程序, 整数型\n"
         "    c_none ()\n"
         "    c_if ()\n"
         "    c_tail ()\n"
         "    c_both ()\n"
         "    c_judge ()\n"
         "    c_judge_ok ()\n"
         "    c_loop ()\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    const std::uint32_t incomplete =
        result.count(bind::kReturnIncompleteCode);
    if (result.stats.errors != 4 || incomplete != 4) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (!detail.empty()) detail += "; ";
            detail += diagnostic.code + ":" + diagnostic.name;
        }
        return fail("w11 return complete: errors=" +
                    std::to_string(result.stats.errors) + " 10022=" +
                    std::to_string(incomplete) + " detail=" + detail);
    }
    bool c_none = false;
    bool c_if = false;
    bool c_judge = false;
    bool c_loop = false;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code != bind::kReturnIncompleteCode) continue;
        if (diagnostic.name == "c_none") c_none = true;
        if (diagnostic.name == "c_if") c_if = true;
        if (diagnostic.name == "c_judge") c_judge = true;
        if (diagnostic.name == "c_loop") c_loop = true;
        if (diagnostic.message.find("具有返回值定义") == std::string::npos) {
            return fail("w11 return complete: message text mismatch");
        }
    }
    if (!c_none || !c_if || !c_judge || !c_loop) {
        return fail("w11 return complete: wrong method set");
    }
    const auto cli = run_cli({"check", directory});
    if (cli.code != 1 ||
        cli.out.find("ECL_10022") == std::string::npos) {
        return fail("w11 return complete: check exit/output code=" +
                    std::to_string(cli.code));
    }
    return {};
}

// ---------- W13C：绑定歧义 / TAG 越界 / 伪装代码（文件:行:列稳定） ----------
Status test_w13c_bind_diagnostics() {
    // 1) 绑定歧义：同名子程序；诊断必须带 文件:行:列 且候选 >= 2。
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("w13c-ambiguity")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 A, , 甲\n"
         ".子程序 共同, 整数型\n"
         "    返回 (0)\n"
         ".程序集 B, , 乙\n"
         ".子程序 共同, 整数型\n"
         "    返回 (0)\n"
         ".程序集 C, , 丙\n"
         ".子程序 _启动子程序, 整数型\n"
         "    共同 ()\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    const auto find_ambiguous = [](const bind::BindResult& result)
        -> const bind::BindDiagnostic* {
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (diagnostic.code == bind::diagnostic_code_ambiguous()) {
                return &diagnostic;
            }
        }
        return nullptr;
    };
    for (int run = 0; run < 2; ++run) {
        text::ParseTxtProject project;
        bind::BindResult result;
        double bind_ms = 0.0;
        if (auto status =
                w10b_parse_and_bind(directory, project, result, bind_ms);
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
        const bind::BindDiagnostic* found = find_ambiguous(result);
        if (found == nullptr) {
            remove_directory_tree(directory);
            return fail("w13c bind: 未报 BIND_AMBIGUOUS");
        }
        if (found->file != "代码/main.e.txt" || found->line != 11 ||
            found->column != 5 || found->candidates.size() < 2) {
            remove_directory_tree(directory);
            return fail("w13c bind: 歧义位置/候选不符: " + found->file + ":" +
                        std::to_string(found->line) + ":" +
                        std::to_string(found->column) + " candidates=" +
                        std::to_string(found->candidates.size()));
        }
    }
    remove_directory_tree(directory);

    // 2) TAG 越界：Lib 引用支持库索引越界 → BIND_TAG_RANGE（文件:行:列）。
    {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        ast::Ref ref;
        ref.kind = ast::RefKind::Lib;
        ref.lib = 5;
        ref.tag = 100;
        ref.bound = 1;
        ref.name = builder.intern("越界库命令");
        ast::SourceLoc loc;
        loc.line = 7;
        loc.column = 3;
        builder.add_ref(ref, loc);

        bind::BindOptions options;
        options.source_name = "w13c_range.e";
        const auto find_range = [](const bind::BindResult& result)
            -> const bind::BindDiagnostic* {
            for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
                if (diagnostic.code == bind::diagnostic_code_tag_range()) {
                    return &diagnostic;
                }
            }
            return nullptr;
        };
        auto checked = bind::check_bound_program(program, options);
        auto checked_again = bind::check_bound_program(program, options);
        if (!checked.ok() || !checked_again.ok()) {
            return fail("w13c bind: check_bound_program: " +
                        checked.status().to_string());
        }
        const bind::BindDiagnostic* found = find_range(checked.value());
        const bind::BindDiagnostic* again = find_range(checked_again.value());
        if (found == nullptr) {
            return fail("w13c bind: 未报 BIND_TAG_RANGE");
        }
        if (found->file != "w13c_range.e" || found->line != 7 ||
            found->column != 3 ||
            found->message.find("越界") == std::string::npos) {
            return fail("w13c bind: TAG 越界位置/文案不符: " + found->file +
                        ":" + std::to_string(found->line) + ":" +
                        std::to_string(found->column) + " " + found->message);
        }
        if (again == nullptr || again->file != found->file ||
            again->line != found->line || again->column != found->column ||
            again->message != found->message) {
            return fail("w13c bind: TAG 越界诊断两次不一致");
        }
    }

    // 3) 伪装代码（无 TAG 文本行）：严格编译拒绝，带位置。
    {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        ast::Stmt text_code;
        text_code.kind = ast::StmtKind::TextCode;
        text_code.text = builder.intern("字节集 ＝ edgeA2W (Path)");
        text_code.loc.line = 9;
        text_code.loc.column = 5;
        const ast::StmtId text_code_id = builder.add_stmt(text_code);
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        const ast::StmtId kids[1] = {text_code_id};
        block.kids = builder.add_stmt_children(
            std::span<const ast::StmtId>(kids, 1));
        const ast::StmtId body = builder.add_stmt(block);
        ast::Method method;
        method.tag = 0x04010031u;
        method.name = builder.intern("m");
        method.body = body;
        program.methods.push_back(method);

        bind::BindOptions options;
        options.source_name = "w13c_disguised.e";
        const auto find_disguised = [](const bind::BindResult& result)
            -> const bind::BindDiagnostic* {
            for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
                if (diagnostic.code == "PARSE_DISGUISED_CODE") {
                    return &diagnostic;
                }
            }
            return nullptr;
        };
        auto checked = bind::check_bound_program(program, options);
        auto checked_again = bind::check_bound_program(program, options);
        if (!checked.ok() || !checked_again.ok()) {
            return fail("w13c bind: disguised check: " +
                        checked.status().to_string());
        }
        const bind::BindDiagnostic* found = find_disguised(checked.value());
        const bind::BindDiagnostic* again = find_disguised(checked_again.value());
        if (found == nullptr) {
            return fail("w13c bind: 未报 PARSE_DISGUISED_CODE");
        }
        if (found->severity != bind::Severity::Error ||
            found->file != "w13c_disguised.e" || found->line != 9 ||
            found->column != 5 ||
            found->message.find("伪装代码") == std::string::npos) {
            return fail("w13c bind: 伪装代码位置/严重级别不符: " +
                        found->file + ":" + std::to_string(found->line) +
                        ":" + std::to_string(found->column) + " " +
                        found->message);
        }
        if (again == nullptr || again->file != found->file ||
            again->line != found->line || again->column != found->column ||
            again->message != found->message ||
            again->severity != found->severity) {
            return fail("w13c bind: 伪装代码诊断两次不一致");
        }
    }
    return {};
}

// ---------- W11：实参类型（隐式转换 / 通用型 / 数组 / 参考 / void） ----------

Status test_w11_type_args_conversion() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("w11-type-args")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main, , 类型实参\n"
         ".子程序 f_num, 整数型\n"
         ".参数 x, 双精度小数型\n"
         "    返回 (0)\n"
         ".子程序 f_text, 整数型\n"
         ".参数 x, 文本型\n"
         "    返回 (0)\n"
         ".子程序 f_bool, 整数型\n"
         ".参数 x, 逻辑型\n"
         "    返回 (0)\n"
         ".子程序 f_any, 整数型\n"
         ".参数 x, 通用型\n"
         "    返回 (0)\n"
         ".子程序 f_bin, 整数型\n"
         ".参数 x, 字节集\n"
         "    返回 (0)\n"
         ".子程序 _启动子程序, 整数型\n"
         "    f_num (1)\n"
         "    f_num (1.5)\n"
         "    f_text (1)\n"
         "    f_text (1.5)\n"
         "    f_bool (1)\n"
         "    f_text (真)\n"
         "    f_any (1)\n"
         "    f_any (“a”)\n"
         "    f_any ({1, 2})\n"
         "    f_bin (1)\n"
         "    f_bin (“abc”)\n"
         "    f_num (1 ＝ 1)\n"
         "    f_text (“a” ＋ “b”)\n"
         "    f_num (“a” ＋ “b”)\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    const std::uint32_t mismatch =
        result.count(bind::diagnostic_code_arg_type_mismatch());
    if (result.stats.errors != 8 || mismatch != 8) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (!detail.empty()) detail += "; ";
            detail += diagnostic.code + "@" + std::to_string(diagnostic.line) +
                      ":" + diagnostic.message;
        }
        return fail("w11 type args: errors=" +
                    std::to_string(result.stats.errors) + " mismatch=" +
                    std::to_string(mismatch) + " detail=" + detail);
    }
    bool text_to_double = false;
    bool bool_to_double = false;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.file != "代码/main.e.txt" || diagnostic.line == 0 ||
            diagnostic.column == 0) {
            return fail("w11 type args: location missing");
        }
        if (diagnostic.message.find(
                "不能将“文本型”数据转换到“双精度小数型”数据。") !=
            std::string::npos) {
            text_to_double = true;
        }
        if (diagnostic.message.find(
                "不能将“逻辑型”数据转换到“双精度小数型”数据。") !=
            std::string::npos) {
            bool_to_double = true;
        }
    }
    if (!text_to_double || !bool_to_double) {
        return fail("w11 type args: ECL message text missing");
    }
    const auto cli = run_cli({"check", directory});
    if (cli.code != 1 ||
        cli.out.find("ECL_10044") == std::string::npos) {
        return fail("w11 type args: check exit/output code=" +
                    std::to_string(cli.code));
    }
    return {};
}

// C22-1：check 通路（bind CallChecker）与 exe 一致，对按值组件实参做
// ECL_10044 精确类型校验；同类型实参仍通过。ECL 实测（tmp/r21-r3/probe8）：
// `接收编辑框(组合框字段)` -> `不能将“组合框”数据转换到“编辑框”数据。`
Status test_w22_component_arg_type_check() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机无核心库：跳过（与 w22 组件用例一致）
    }
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("c22-component-arg-check")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".数据类型 探针\n"
         ".成员 框成员, 组合框\n"
         ".子程序 接收编辑框\n"
         ".参数 目标, 编辑框\n"
         ".子程序 接收组合框\n"
         ".参数 目标, 组合框\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 p, 探针\n"
         "    接收编辑框 (p.框成员)\n"
         "    接收组合框 (p.框成员)\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    const std::uint32_t mismatch =
        result.count(bind::diagnostic_code_arg_type_mismatch());
    if (result.stats.errors != 1 || mismatch != 1) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            detail += diagnostic.code + "@" + std::to_string(diagnostic.line) +
                      ":" + diagnostic.message + "; ";
        }
        return fail("w22_component_arg_type_check: errors=" +
                    std::to_string(result.stats.errors) + " mismatch=" +
                    std::to_string(mismatch) + " detail=" + detail);
    }
    const bind::BindDiagnostic* diagnostic = nullptr;
    for (const bind::BindDiagnostic& item : result.diagnostics) {
        if (item.code == bind::diagnostic_code_arg_type_mismatch()) {
            diagnostic = &item;
            break;
        }
    }
    if (diagnostic == nullptr ||
        diagnostic->message.find("组合框") == std::string::npos ||
        diagnostic->message.find("编辑框") == std::string::npos ||
        diagnostic->file != "代码/main.e.txt" || diagnostic->line == 0 ||
        diagnostic->column == 0) {
        return fail(
            "w22_component_arg_type_check: 诊断文案/位置不完整");
    }
    return {};
}

// C22-1：赋值/返回位置同样对“两侧都可解析为组件型”的类型做精确相等
// 校验（ECL 实测 10044）。组合框 -> 编辑框 两处（赋值 + 返回）各报一次；
// 同类型赋值不报。
Status test_w22_component_assign_return_check() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("c22-component-assign-return")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".数据类型 探针\n"
         ".成员 甲, 编辑框\n"
         ".成员 乙, 组合框\n"
         ".子程序 取编辑框, 编辑框\n"
         ".局部变量 y, 组合框\n"
         "    返回 (y)\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 p, 探针\n"
         ".局部变量 z, 编辑框\n"
         "    p.甲 ＝ p.乙\n"
         "    z ＝ 取编辑框 ()\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    const std::uint32_t mismatch = result.count(bind::kReturnTypeMismatchCode);
    if (result.stats.errors != 2 || mismatch != 2) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            detail += diagnostic.code + "@" + std::to_string(diagnostic.line) +
                      ":" + diagnostic.message + "; ";
        }
        return fail("w22_component_assign_return_check: errors=" +
                    std::to_string(result.stats.errors) + " 10044=" +
                    std::to_string(mismatch) + " detail=" + detail);
    }
    return {};
}

// C24-5：ECL 在名称连接/编译期拒绝 DLL 组件类型参数（10057），
// 结构/类成员递归含组件型报 10053。bind/check 必须同样提前拒绝；
// 普通整数/文本/字节集/非组件成员结构与模块导入声明不得误报。
// 探针证据：tmp/r24-r2/p16_scalar_comp、p4_dll、p15_struct_comp、
// p5_struct_dll（ECL 1.2.5.7 rc=127）。
Status test_c24_dll_component_params() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机无核心库：跳过（与 w22 组件用例一致）
    }

    const char* const kDirectDll =
        ".版本 2\n"
        "\n"
        ".DLL命令 探针组件, 整数型, \"probe.dll\", \"@probe_comp\"\n"
        ".参数 组件, 按钮\n";
    const char* const kArrayDll =
        ".版本 2\n"
        "\n"
        ".DLL命令 探针组件数组, 整数型, \"probe.dll\", \"@probe_comp_array\"\n"
        ".参数 组件, 按钮, 数组\n";
    const char* const kStructScalarDll =
        ".版本 2\n"
        "\n"
        ".DLL命令 探针结构标量, 整数型, \"probe.dll\", "
        "\"@probe_struct_scalar\"\n"
        ".参数 数据, T3, 参考\n";
    const char* const kStructArrayDll =
        ".版本 2\n"
        "\n"
        ".DLL命令 探针结构, 整数型, \"probe.dll\", \"@probe_struct\"\n"
        ".参数 数据, 组件结构, 参考\n";
    const char* const kScalarStruct =
        ".版本 2\n"
        "\n"
        ".数据类型 T3\n"
        ".成员 c, 按钮\n"
        ".成员 tail, 整数型\n";
    const char* const kArrayStruct =
        ".版本 2\n"
        "\n"
        ".数据类型 组件结构, 公开\n"
        ".成员 数组成员, 按钮, , \"2\"\n"
        ".成员 尾部, 整数型\n";

    struct Case {
        const char* name;
        const char* dll;
        const char* types;
        const char* main;
        const char* code;     // 期望诊断代码
        const char* fragment; // 期望 message 片段（nullptr = 无诊断）
    };
    const Case cases[] = {
        {"c24-dll-comp-scalar", kDirectDll, nullptr,
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 程序集1\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 c, 按钮\n"
         ".局部变量 rc, 整数型\n"
         "    rc ＝ 探针组件 (c)\n"
         "    返回 (rc)\n",
         "ECL_10057",
         "错误(10057): DLL命令参数的数据类型不能为窗口、窗口组件、菜单。"},
        {"c24-dll-comp-array", kArrayDll, nullptr,
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 程序集1\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 arr, 按钮, , \"2\"\n"
         ".局部变量 rc, 整数型\n"
         "    rc ＝ 探针组件数组 (arr)\n"
         "    返回 (rc)\n",
         "ECL_10057",
         "错误(10057): DLL命令参数的数据类型不能为窗口、窗口组件、菜单。"},
        {"c24-dll-struct-scalar", kStructScalarDll, kScalarStruct,
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 程序集1\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 s, T3\n"
         ".局部变量 rc, 整数型\n"
         "    rc ＝ 探针结构标量 (s)\n"
         "    返回 (rc)\n",
         "ECL_10053",
         "错误(10053): “探针结构标量”DLL命令的参数 1 "
         "数据中存在窗口/窗口组件/菜单数据类型成员。"},
        {"c24-dll-struct-array", kStructArrayDll, kArrayStruct,
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 程序集1\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 s, 组件结构\n"
         ".局部变量 rc, 整数型\n"
         "    rc ＝ 探针结构 (s)\n"
         "    返回 (rc)\n",
         "ECL_10053",
         "错误(10053): “探针结构”DLL命令的参数 1 "
         "数据中存在窗口/窗口组件/菜单数据类型成员。"},
        // 负例：普通标量/文本/字节集/数组参数，以及只含非组件成员的
        // 结构 → 不新增诊断。
        {"c24-dll-noncomponent",
         ".版本 2\n"
         "\n"
         ".DLL命令 普通参数, 整数型, \"probe.dll\", \"@probe_ok\"\n"
         ".参数 整数, 整数型\n"
         ".参数 文本, 文本型\n"
         ".参数 数据, 字节集\n"
         ".参数 数组, 整数型, 数组\n"
         ".DLL命令 结构参数, 整数型, \"probe.dll\", \"@probe_struct_ok\"\n"
         ".参数 数据, 普通结构, 参考\n",
         ".版本 2\n"
         "\n"
         ".数据类型 普通结构\n"
         ".成员 名, 文本型\n"
         ".成员 数据, 字节集\n"
         ".成员 数值, 整数型\n",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 程序集1\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 arr, 整数型, , \"2\"\n"
         ".局部变量 s, 普通结构\n"
         ".局部变量 rc, 整数型\n"
         "    rc ＝ 普通参数 (1, \"a\", { }, arr)\n"
         "    rc ＝ 结构参数 (s)\n"
         "    返回 (rc)\n",
         nullptr, nullptr},
    };

    for (const Case& item : cases) {
        std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config(item.name)},
            {"代码/DLL.e.txt", item.dll},
            {"代码/程序集1.e.txt", item.main}};
        if (item.types != nullptr) {
            files.emplace_back("代码/自定义类型.e.txt", item.types);
        }
        std::string directory;
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        double bind_ms = 0.0;
        if (auto status =
                w10b_parse_and_bind(directory, project, result, bind_ms);
            !status.ok()) {
            return status;
        }
        const std::uint32_t hits =
            item.code == nullptr ? 0u : result.count(item.code);
        const std::uint32_t expected = item.code == nullptr ? 0u : 1u;
        if (hits != expected || result.stats.errors != expected) {
            std::string detail;
            for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
                detail += diagnostic.code + "@" + std::to_string(diagnostic.line) +
                          ":" + diagnostic.message + "; ";
            }
            return fail(std::string("c24_dll_component_params ") + item.name +
                        ": errors=" + std::to_string(result.stats.errors) +
                        " hits=" + std::to_string(hits) + " detail=" + detail);
        }
        if (item.fragment != nullptr) {
            bool matched = false;
            for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
                if (diagnostic.code == item.code &&
                    diagnostic.message.find(item.fragment) !=
                        std::string::npos) {
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                return fail(std::string("c24_dll_component_params ") +
                            item.name + ": 文案未对齐");
            }
        }
    }

    // 类成员递归：类程序集的程序集变量含组件型 → 10053；
    // 同一工程换成整数型成员 → 0 error。
    const std::string class_header =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 类1, , 类\n";
    const std::pair<const char*, const char*> class_cases[] = {
        {".程序集变量 值, 按钮\n", "ECL_10053"},
        {".程序集变量 值, 整数型\n", nullptr},
    };
    for (const auto& [member, expect] : class_cases) {
        std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("c24-dll-class-member")},
            {"代码/DLL.e.txt",
             ".版本 2\n"
             "\n"
             ".DLL命令 类成员参数, 整数型, \"probe.dll\", \"@probe_class\"\n"
             ".参数 数据, 带对象, 参考\n"},
            {"代码/自定义类型.e.txt",
             ".版本 2\n"
             "\n"
             ".数据类型 带对象\n"
             ".成员 对象, 类1\n"
             ".成员 备注, 文本型\n"},
            {"代码/类1.class.e.txt",
             class_header + member +
                 ".子程序 方法A, 整数型\n"
                 "    返回 (0)\n"},
            {"代码/程序集1.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 程序集1\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 c, 带对象\n"
             ".局部变量 rc, 整数型\n"
             "    rc ＝ 类成员参数 (c)\n"
             "    返回 (rc)\n"}};
        std::string directory;
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        double bind_ms = 0.0;
        if (auto status =
                w10b_parse_and_bind(directory, project, result, bind_ms);
            !status.ok()) {
            return status;
        }
        const std::uint32_t expected = expect == nullptr ? 0u : 1u;
        const std::uint32_t hits =
            expect == nullptr ? 0u : result.count(expect);
        if (hits != expected || result.stats.errors != expected) {
            std::string detail;
            for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
                detail += diagnostic.code + ":" + diagnostic.message + "; ";
            }
            return fail("c24_dll_component_params class_member: errors=" +
                        std::to_string(result.stats.errors) + " detail=" +
                        detail);
        }
    }

    // `.e` check 通路 + 模块导入过滤：模块导入克隆的 DLL 声明 TAG 在
    // preserved_tags 中，其签名已由 ECL 预编译校验，不得重复报错。
    {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        ast::VarDecl param;
        param.name = builder.intern("组件");
        param.tag = 0x25010001u;
        param.type = 0x0001000Bu;  // krnln 按钮
        program.vars.push_back(param);
        ast::DllDecl dll;
        dll.name = builder.intern("导入组件");
        dll.tag = 0x0A000001u;
        dll.params = {0, 1};
        program.dlls.push_back(dll);

        bind::BindOptions options;
        options.source_name = "c24_imported_dll.e";
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("c24_dll_component_params .e: " +
                        checked.status().to_string());
        }
        if (checked.value().count("ECL_10057") != 1 ||
            checked.value().stats.errors != 1) {
            return fail("c24_dll_component_params .e: check 未报 10057 errors=" +
                        std::to_string(checked.value().stats.errors));
        }
        options.preserved_tags.push_back(0x0A000001u);
        auto skipped = bind::check_bound_program(program, options);
        if (!skipped.ok()) {
            return fail("c24_dll_component_params imported: " +
                        skipped.status().to_string());
        }
        if (skipped.value().stats.errors != 0 ||
            skipped.value().count("ECL_10057") != 0) {
            return fail(
                "c24_dll_component_params imported: 模块 DLL 声明被误报 "
                "errors=" +
                std::to_string(skipped.value().stats.errors));
        }
    }
    return {};
}

// C25-3：`.e` 直接 exe 通路（check_returns_with_libraries）接入 DLL 组件
// 类型 10057/10053；复用消费者声明桩由 0x0C 模块记录空间区间跳过，
// 模块导入克隆由 preserved_tags 跳过，普通参数不得误报。
// 证据：tmp/r24-r2/p16_scalar_comp、p4_dll、p15_struct_comp、p5_struct_dll；
// 复用声明桩 tmp/r25-r1/modprobe/compcons.e（0x0AE00003:1）。
Status test_c25_exe_dll_component_params() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机无核心库：跳过（与 c24 组件用例一致）
    }
    constexpr std::uint32_t kButtonType = 0x0001000Bu;  // krnln 窗口组件
    constexpr std::uint32_t kArrayBit = 0x20000000u;
    constexpr std::uint32_t kStructTag = 0x41C60001u;
    constexpr std::uint32_t kStructArrayTag = 0x41C60002u;

    struct Spec {
        std::uint32_t dll_tag = 0;
        std::uint32_t param_type = kButtonType;
        std::uint32_t struct_tag = 0;   // 0 = 不声明数据类型
        std::uint32_t member_type = 0;  // 数据类型成员类型
    };
    const auto make_program = [&](const Spec& spec) {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        if (spec.struct_tag != 0) {
            ast::VarDecl member;
            member.name = builder.intern("c");
            member.tag = 0x25010001u;
            member.type = spec.member_type;
            program.vars.push_back(member);
            ast::TypeDecl type;
            type.tag = spec.struct_tag;
            type.name = builder.intern("探针结构");
            type.members.begin = 0;
            type.members.count = 1;
            program.types.push_back(type);
        }
        ast::VarDecl param;
        param.name = builder.intern("组件");
        param.tag = 0x25020001u;
        param.type = spec.param_type;
        program.vars.push_back(param);
        ast::DllDecl dll;
        dll.name = builder.intern("探针组件");
        dll.tag = spec.dll_tag;
        // 本用例只验证参数侧组件诊断（10057/10053）；返回类型固定为
        // 合法的整数型，避免 T22d2 的 DLL 返回类型检查（10016）干扰计数。
        dll.ret_type = 0x80000301u;
        dll.params.begin = static_cast<std::uint32_t>(program.vars.size() - 1);
        dll.params.count = 1;
        program.dlls.push_back(dll);
        return program;
    };
    const auto run_exe = [&](const ast::Program& program,
                             std::vector<std::uint32_t> preserved = {}) {
        bind::BindOptions options;
        options.source_name = "c25_exe.e";
        options.preserved_tags = std::move(preserved);
        bind::BindResult result;
        bind::check_returns_with_libraries(program, options, result);
        return result;
    };
    const auto detail_of = [](const bind::BindResult& result) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            detail += diagnostic.code + ": " + diagnostic.message + "; ";
        }
        return detail;
    };

    // 1) `.e` 直通：直接组件参数/组件数组 → 10057；结构标量/成员数组
    //    含组件 → 10053。
    struct Case {
        const char* name;
        Spec spec;
        const char* code;
    };
    const Case cases[] = {
        {"p16_scalar_comp", {0x04000001u, kButtonType, 0, 0}, "ECL_10057"},
        {"p4_dll", {0x04000002u, kButtonType | kArrayBit, 0, 0}, "ECL_10057"},
        {"p15_struct_comp",
         {0x04000003u, kStructTag, kStructTag, kButtonType}, "ECL_10053"},
        {"p5_struct_dll",
         {0x04000004u, kStructArrayTag, kStructArrayTag,
          kButtonType | kArrayBit},
         "ECL_10053"},
        // 2) 普通整数/文本/字节集/数组、非组件成员结构 → 0。
        {"noncomponent", {0x04000005u, 0x00000002u, 0, 0}, nullptr},
        {"noncomponent_array", {0x04000006u, 0x00000006u | kArrayBit, 0, 0},
         nullptr},
        {"noncomponent_struct",
         {0x04000007u, kStructTag, kStructTag, 0x00000005u}, nullptr},
    };
    for (const Case& item : cases) {
        const ast::Program program = make_program(item.spec);
        const bind::BindResult result = run_exe(program);
        const std::uint32_t expected = item.code == nullptr ? 0u : 1u;
        const std::uint32_t hits =
            item.code == nullptr ? 0u : result.count(item.code);
        if (result.stats.errors != expected || hits != expected ||
            result.stats.warnings != 0) {
            return fail(std::string("c25_exe_dll_component ") + item.name +
                        ": errors=" + std::to_string(result.stats.errors) +
                        " warnings=" + std::to_string(result.stats.warnings) +
                        " hits=" + std::to_string(hits) +
                        " detail=" + detail_of(result));
        }
    }

    // 3) 模块导入克隆 DLL：TAG 在 preserved_tags → 0。
    {
        const ast::Program program =
            make_program({0x0A000001u, kButtonType, 0, 0});
        const bind::BindResult result = run_exe(program, {0x0A000001u});
        if (result.stats.errors != 0 ||
            result.count("ECL_10057") != 0) {
            return fail("c25_exe_dll_component preserved: errors=" +
                        std::to_string(result.stats.errors) +
                        " detail=" + detail_of(result));
        }
    }

    // 4) 复用消费者声明桩：TAG 在 0x0C 模块记录的 0x0A 区间内 → 0。
    //    手工样本只写空间字节（0x0A000000）不是真实首 TAG，区间不可用，
    //    仍按源码 DLL 报 10057。
    {
        model::ModuleInfo info;
        model::ModuleRecord record;
        record.name = "compmod";
        record.spaces.push_back(model::ModuleSpace{0x0AE00003u, 1u});
        info.modules.modules.push_back(record);
        model::ModuleInfoScope scope(&info);
        const ast::Program program =
            make_program({0x0AE00003u, kButtonType, 0, 0});
        const bind::BindResult result = run_exe(program);
        if (result.stats.errors != 0 ||
            result.count("ECL_10057") != 0) {
            return fail("c25_exe_dll_component module_record: errors=" +
                        std::to_string(result.stats.errors) +
                        " detail=" + detail_of(result));
        }
    }
    {
        model::ModuleInfo info;
        model::ModuleRecord record;
        record.spaces.push_back(model::ModuleSpace{0x0A000000u, 4u});
        info.modules.modules.push_back(record);
        model::ModuleInfoScope scope(&info);
        const ast::Program program =
            make_program({0x0A000000u, kButtonType, 0, 0});
        const bind::BindResult result = run_exe(program);
        if (result.stats.errors != 1 ||
            result.count("ECL_10057") != 1) {
            return fail("c25_exe_dll_component fake_record: errors=" +
                        std::to_string(result.stats.errors) +
                        " detail=" + detail_of(result));
        }
    }

    // 5) 既有 `.e check` 行为不回归：同一份源码 DLL 仍报 10057。
    {
        const ast::Program program =
            make_program({0x04000008u, kButtonType, 0, 0});
        bind::BindOptions options;
        options.source_name = "c25_check.e";
        const auto checked = bind::check_bound_program(program, options);
        if (!checked.ok() ||
            checked.value().stats.errors != 1 ||
            checked.value().count("ECL_10057") != 1) {
            return fail("c25_exe_dll_component check_regression");
        }
    }
    return {};
}

Status test_w11_type_args_forms() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("w11-type-forms")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main, , 类型形态\n"
         ".子程序 f_arr, 整数型\n"
         ".参数 a, 整数型, 数组\n"
         "    返回 (0)\n"
         ".子程序 f_text_arr, 整数型\n"
         ".参数 a, 文本型, 数组\n"
         "    返回 (0)\n"
         ".子程序 f_any, 整数型\n"
         ".参数 x, 通用型\n"
         "    返回 (0)\n"
         ".子程序 f_bin, 整数型\n"
         ".参数 x, 字节集\n"
         "    返回 (0)\n"
         ".子程序 f_ref, 整数型\n"
         ".参数 x, 整数型, 参考\n"
         "    返回 (0)\n"
         ".子程序 f_need, 整数型\n"
         ".参数 a, 整数型\n"
         ".参数 b, 整数型, 可空\n"
         "    返回 (0)\n"
         ".子程序 g_void\n"
         ".局部变量 i, 整数型\n"
         "    i ＝ 1\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 a, 整数型, , \"3\"\n"
         ".局部变量 t, 文本型, , \"3\"\n"
         ".局部变量 b, 字节集\n"
         "    f_arr (a)\n"
         "    f_arr ({1, 2})\n"
         "    f_text_arr (a)\n"
         "    f_arr (t)\n"
         "    f_arr (1)\n"
         "    f_any (a)\n"
         "    f_bin ({1, 2})\n"
         "    f_bin (b)\n"
         "    f_ref (1)\n"
         "    f_need (1, )\n"
         "    f_arr (g_void ())\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    // ECL 中“标量→数组形参”与普通类型不匹配同为 10044，两码合并统计
    // （原先 mismatch=3 + array_required=1）。
    const std::uint32_t type_10044 =
        result.count(bind::diagnostic_code_arg_type_mismatch());
    const std::uint32_t ref_required =
        result.count(bind::diagnostic_code_arg_ref_required());
    const std::uint32_t void_value = result.count(bind::kReturnVoidValueCode);
    // W30：ECL 实测标量参考参数接受非左值，f_ref(1) 不再报 ARG_REF_REQUIRED。
    if (result.stats.errors != 5 || type_10044 != 4 ||
        ref_required != 0 || void_value != 1) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (!detail.empty()) detail += "; ";
            detail += diagnostic.code + ":" + diagnostic.message;
        }
        return fail("w11 type forms: errors=" +
                    std::to_string(result.stats.errors) + " 10044=" +
                    std::to_string(type_10044) + " ref=" +
                    std::to_string(ref_required) + " 10066=" +
                    std::to_string(void_value) + " detail=" + detail);
    }
    bool array_named = false;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code != bind::diagnostic_code_arg_type_mismatch()) {
            continue;
        }
        if (diagnostic.message.find(" 数组”数据转换到“") !=
                std::string::npos ||
            diagnostic.message.find("数据转换到“整数型 数组”") !=
                std::string::npos ||
            diagnostic.message.find("数据转换到“通用型”") !=
                std::string::npos) {
            array_named = true;
        }
    }
    if (!array_named) {
        return fail("w11 type forms: array message text missing");
    }
    const auto cli = run_cli({"check", directory});
    if (cli.code != 1 ||
        cli.out.find("ECL_10044") == std::string::npos ||
        cli.out.find("ECL_10066") == std::string::npos) {
        return fail("w11 type forms: check exit/output code=" +
                    std::to_string(cli.code));
    }
    return {};
}

Status test_w11_type_lib_and_dll() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("w11-type-lib")},
        {"DLL.e.txt",
         ".版本 2\n"
         ".DLL命令 API_lstrlenA, 整数型, \"kernel32\", \"lstrlenA\"\n"
         "    .参数 lpString, 文本型\n"},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main, , 类型库\n"
         ".子程序 _启动子程序, 整数型\n"
         "    取文本长度 (1)\n"
         "    取绝对值 (“a”)\n"
         "    取文本长度 (真)\n"
         "    取文本长度 (“abc”)\n"
         "    标准输出 (, “x”)\n"
         "    多项选择 (1, “a”, “b”, “c”)\n"
         "    API_lstrlenA (“abc”)\n"
         "    API_lstrlenA (1)\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    const std::uint32_t mismatch =
        result.count(bind::diagnostic_code_arg_type_mismatch());
    if (result.stats.errors != 4 || mismatch != 4) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (!detail.empty()) detail += "; ";
            detail += diagnostic.code + ":" + diagnostic.name + ":" +
                      diagnostic.message;
        }
        return fail("w11 type lib/dll: errors=" +
                    std::to_string(result.stats.errors) + " mismatch=" +
                    std::to_string(mismatch) + " detail=" + detail);
    }
    // ECL 实测：支持库命令与 DLL 命令都做参数类型检查（10044 文案）。
    bool dll_checked = false;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code != bind::diagnostic_code_arg_type_mismatch()) {
            return fail("w11 type lib/dll: unexpected code " + diagnostic.code);
        }
        if (diagnostic.name == "API_lstrlenA") dll_checked = true;
    }
    if (!dll_checked) {
        return fail("w11 type lib/dll: DLL argument type not checked");
    }
    const auto cli = run_cli({"check", directory});
    if (cli.code != 1 ||
        cli.out.find("ECL_10044") == std::string::npos) {
        return fail("w11 type lib/dll: check exit/output code=" +
                    std::to_string(cli.code));
    }
    return {};
}

// W30：显式常量 TAG `@TAG:XXXXXXXX`。ECL 实测对 bits28-31 或 bits0-23 为 0
// 的 TAG（如 0x18000000）不做正常诊断：编译引用该常量的 .e 时打印
// `错误(10040): 未定义错误。` 并以 -5 异常退出。ecxx 给出 BIND_EXPLICIT_TAG；
// 合法显式 TAG（如 e2t 的 0x18000001）不受影响。
Status test_w30_fix_explicit_tag() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("w30-explicit-tag")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main, , 常量TAG\n"
         ".子程序 _启动子程序, 整数型\n"
         "    标准输出 (, 到文本 (#坏) ＋ 到文本 (#好))\n"
         "    返回 (0)\n"},
        {"代码/常量.e.txt",
         ".版本 2\n"
         ".常量 坏, \"1\" ' @TAG:18000000\n"
         ".常量 好, \"2\" ' @TAG:18000001\n"
         // ECL 实测：未被引用的非法 TAG 常量不触发 10040，ecxx 同样放行。
         ".常量 闲, \"3\" ' @TAG:19000000\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    if (result.stats.errors != 1 ||
        result.count("BIND_EXPLICIT_TAG") != 1) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (!detail.empty()) detail += "; ";
            detail += diagnostic.code + ":" + diagnostic.message;
        }
        return fail("w30 explicit tag: errors=" +
                    std::to_string(result.stats.errors) + " detail=" + detail);
    }
    const bind::BindDiagnostic& diagnostic = result.diagnostics.front();
    if (diagnostic.name != "坏" || diagnostic.line != 2 ||
        diagnostic.column == 0 ||
        diagnostic.message.find("0x18000000") == std::string::npos ||
        diagnostic.message.find("错误(10040)") == std::string::npos ||
        diagnostic.message.find("-5") == std::string::npos) {
        return fail("w30 explicit tag: diagnostic name/position/text wrong: " +
                    diagnostic.name + ":" + std::to_string(diagnostic.line) +
                    ":" + std::to_string(diagnostic.column) + " " +
                    diagnostic.message);
    }
    // 合法显式 TAG（0x18000001）与未被引用的非法 TAG（0x19000000）不得误伤。
    for (const bind::BindDiagnostic& item : result.diagnostics) {
        if (item.name == "好" || item.name == "闲") {
            return fail("w30 explicit tag: 合法/未引用常量被误报: " +
                        item.name);
        }
    }
    const auto cli = run_cli({"check", directory});
    if (cli.code != 1 ||
        cli.out.find("BIND_EXPLICIT_TAG") == std::string::npos ||
        cli.out.find("0x18000000") == std::string::npos) {
        return fail("w30 explicit tag: check exit/output code=" +
                    std::to_string(cli.code));
    }
    return {};
}

// ECL 10002：平坦子程序用隐式 self 调用类方法必须报错；同类/派生类方法
// 内省略接收者等价于 self.方法()，不得误报（ECL 实测文案见
// docs/reference/module-remaining.md §3.2）。
Status test_w10b_class_method_without_receiver() {
    // parse_txt 把类程序集 TAG 预分配为 0x49；bind_txt_program 会把这些
    // TAG 放进 preserved_tags（否则 assign_tags 会把类降级到 0x09 空间）。
    const auto parse_and_bind = [](const std::string& directory,
                                   text::ParseTxtProject& project,
                                   bind::BindResult& result) -> Status {
        text::ParseTxtOptions parse_options;
        auto parsed = text::parse_txt(directory, parse_options);
        if (!parsed.ok()) {
            return fail("w10b class: parse " + parsed.status().to_string());
        }
        project = parsed.take();
        bind::BindOptions options;
        options.project_dir = directory;
        options.preserved_tags = project.class_assembly_tags;
        auto bound = bind::bind_program(project.program, options);
        if (!bound.ok()) {
            return fail("w10b class: bind " + bound.status().to_string());
        }
        result = bound.take();
        return {};
    };
    const std::string class_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 计数器\n"
        ".程序集变量 值, 整数型\n"
        ".子程序 取数, 整数型, 公开\n"
        "    返回 (值)\n"
        ".子程序 加一, 整数型, 公开\n"
        "    返回 (取数 () ＋ 1)\n";
    {
        std::string directory;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("class-receiver")},
            {"代码/计数器.class.e.txt", class_code},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             "    返回 (取数 ())\n"}};
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        if (auto status = parse_and_bind(directory, project, result);
            !status.ok()) {
            return status;
        }
        const std::uint32_t count = result.count("ECL_10002");
        if (count != 1 || result.stats.errors != 1) {
            return fail("w10b class receiver: 10002=" +
                        std::to_string(count) + " errors=" +
                        std::to_string(result.stats.errors));
        }
        const bind::BindDiagnostic* found = nullptr;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (diagnostic.code == "ECL_10002") {
                found = &diagnostic;
                break;
            }
        }
        if (found == nullptr || found->name != "取数" ||
            found->message.find("指定子程序或类方法名称“取数”未找到。") ==
                std::string::npos) {
            return fail("w10b class receiver: diagnostic name/message wrong");
        }
        const auto cli = run_cli({"check", directory});
        if (cli.code != 1 || cli.out.find("ECL_10002") == std::string::npos) {
            return fail("w10b class receiver: check exit=" +
                        std::to_string(cli.code));
        }
    }
    // 合法回归：类方法内省略接收者调用同类方法（隐式 self）。
    {
        std::string directory;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("class-self")},
            {"代码/计数器.class.e.txt", class_code},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 c, 计数器\n"
             "    返回 (c.加一 ())\n"}};
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        if (auto status = parse_and_bind(directory, project, result);
            !status.ok()) {
            return status;
        }
        if (result.stats.errors != 0) {
            std::string detail;
            for (const bind::BindDiagnostic& diagnostic :
                 result.diagnostics) {
                if (!detail.empty()) detail += "; ";
                detail += diagnostic.code + ":" + diagnostic.name;
            }
            return fail("w10b class self: unexpected errors " + detail);
        }
    }
    return {};
}

// W40：调用参数检查的可达性门控。
// 黄金标准（ECL 1.2.5.7）：只编译从 `_启动子程序` 可达的子程序；不可达
// 方法里的实参类型/个数错误不报。接单系统 `.e`（test3）实测：89 条
// ECL_10044 + 1 条 ECL_10042 全部位于 reachable[]=0 的方法（含模块导入的
// 支持库对象方法），ECL 正常出包（exit=1）且无诊断。可达方法内的同类
// 错误仍必须报 10044，防止门控过宽。
Status test_w40_unreachable_arg_gate() {
    // 不可达方法内 f_bool(“文本”) / f_text(1)：不报。
    {
        std::string directory;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("w40-unreachable-gate")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main, , 可达性\n"
             ".子程序 f_bool, 整数型\n"
             ".参数 a, 逻辑型\n"
             "    返回 (0)\n"
             ".子程序 f_text, 整数型\n"
             ".参数 a, 文本型\n"
             "    返回 (0)\n"
             ".子程序 未调用的子程序, 整数型\n"
             "    f_bool (“文本实参”)\n"
             "    f_text (1)\n"
             "    返回 (0)\n"
             ".子程序 _启动子程序, 整数型\n"
             "    f_bool (真)\n"
             "    f_text (“ok”)\n"
             "    返回 (0)\n"}};
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        double bind_ms = 0.0;
        if (auto status =
                w10b_parse_and_bind(directory, project, result, bind_ms);
            !status.ok()) {
            return status;
        }
        if (result.stats.errors != 0) {
            std::string detail;
            for (const bind::BindDiagnostic& diagnostic :
                 result.diagnostics) {
                if (!detail.empty()) detail += "; ";
                detail += diagnostic.code + ":" + diagnostic.message;
            }
            return fail("w40 unreachable gate: errors=" +
                        std::to_string(result.stats.errors) + " detail=" +
                        detail);
        }
    }
    // 同样的错误放进可达的 `_启动子程序`：仍必须报 2 条 10044。
    {
        std::string directory;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("w40-reachable-args")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main, , 可达性\n"
             ".子程序 f_bool, 整数型\n"
             ".参数 a, 逻辑型\n"
             "    返回 (0)\n"
             ".子程序 f_text, 整数型\n"
             ".参数 a, 文本型\n"
             "    返回 (0)\n"
             ".子程序 _启动子程序, 整数型\n"
             "    f_bool (“文本实参”)\n"
             "    f_text (1)\n"
             "    返回 (0)\n"}};
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        double bind_ms = 0.0;
        if (auto status =
                w10b_parse_and_bind(directory, project, result, bind_ms);
            !status.ok()) {
            return status;
        }
        const std::uint32_t mismatch =
            result.count(bind::diagnostic_code_arg_type_mismatch());
        bool text_to_bool = false;
        bool int_to_text = false;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (diagnostic.code !=
                bind::diagnostic_code_arg_type_mismatch()) {
                continue;
            }
            if (diagnostic.message.find(
                    "不能将“文本型”数据转换到“逻辑型”数据。") !=
                std::string::npos) {
                text_to_bool = true;
            }
            if (diagnostic.message.find(
                    "不能将“整数型”数据转换到“文本型”数据。") !=
                std::string::npos) {
                int_to_text = true;
            }
        }
        if (mismatch != 2 || !text_to_bool || !int_to_text) {
            return fail("w40 reachable args: mismatch=" +
                        std::to_string(mismatch) + " text_to_bool=" +
                        std::to_string(text_to_bool) + " int_to_text=" +
                        std::to_string(int_to_text));
        }
    }
    return {};
}

// ---------- W7a1：支持库元数据按需读取 ----------
// 批 3i：`#换行符` 绑定后必须是 Literal(LibConst)，且 expr.u32b 为 libmeta
// 常量表中的 0 基序号（krnln #换行符 = 3）。以前 txt 路径漏写，恒为 0。
Status test_w50i_libconst_txt_index() {
    const std::string source =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        "    .局部变量 s, 文本型\n"
        "    s ＝ #换行符\n"
        "    返回 (0)\n";
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("libconst")},
        {"代码/main.e.txt", source}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    if (!result.ok()) {
        return fail("w50i_libconst_txt_index: bind errors=" +
                    std::to_string(result.stats.errors));
    }
    bool found = false;
    for (const ast::Expr& expr : project.program.arena.exprs) {
        if (expr.kind != ast::ExprKind::Literal ||
            static_cast<ast::LitKind>(expr.lit_kind) !=
                ast::LitKind::LibConst) {
            continue;
        }
        found = true;
        if (expr.u32b != 3) {
            return fail("w50i_libconst_txt_index: u32b=" +
                        std::to_string(expr.u32b) + " expected 3");
        }
    }
    if (!found) {
        return fail("w50i_libconst_txt_index: 未生成 Literal(LibConst)");
    }
    return {};
}

// B138：字面量数组含支持库常量（`#引号`/`#换行符`）是常数集合法成员，
// 不得误报 ECL_10040（“未定义错误”）。ECL 1.2.5.7 接受
// `{ “a”, #引号, #换行符 }` 作为文本型数组常数；修复前 txt 通路
// （RefExpr/LibConst）与 `.e` 通路（Literal/LibConst）都被当作非常量成员。
Status test_b138_array_libconst_no_10040() {
    const std::string source =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        "    .局部变量 arr, 文本型, , \"0\"\n"
        "    arr ＝ { “a”, #引号, #换行符 }\n"
        "    返回 (0)\n";
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("b138arr")},
        {"代码/main.static.e.txt", source}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    Status status =
        w10b_parse_and_bind(directory, project, result, bind_ms);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    if (!result.ok()) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (diagnostic.severity != bind::Severity::Error) continue;
            detail += diagnostic.code + ": " + diagnostic.message + "; ";
            if (detail.size() > 400) break;
        }
        remove_directory_tree(directory);
        return fail("b138 array libconst: txt bind errors=" +
                    std::to_string(result.stats.errors) + " detail=" + detail);
    }
    const CliResult txt_check = run_cli({"check", directory});
    const std::string e_path = common::path_join(directory, "b138.e");
    const CliResult t2e = run_cli({"t2e", directory, e_path});
    CliResult e_check;
    if (t2e.code == 0) e_check = run_cli({"check", e_path});
    remove_directory_tree(directory);
    if (txt_check.code != 0 ||
        txt_check.out.find("ECL_10040") != std::string::npos) {
        return fail("b138 array libconst: txt check rc=" +
                    std::to_string(txt_check.code) + " out=" + txt_check.out);
    }
    if (t2e.code != 0) {
        return fail("b138 array libconst: t2e code=" +
                    std::to_string(t2e.code) + " err=" + t2e.err);
    }
    if (e_check.code != 0 ||
        e_check.out.find("ECL_10040") != std::string::npos) {
        return fail("b138 array libconst: .e check rc=" +
                    std::to_string(e_check.code) + " out=" + e_check.out);
    }
    return {};
}

// W38：组件属性 `b.标题`（变量声明类型 → 支持库属性表）与窗口程序集
// 隐式接收者 `标题 ＝ "X"`。同时验证非窗口程序集里裸 `标题` 仍失败，
// 避免隐式接收者遮蔽/歧义。
Status test_w38_window_properties() {
    constexpr const char* kForm = R"JSON({
        "备注": "", "鼠标指针": "00000000", "组件类型": "窗口",
        "禁止": false, "属性": {}, "高度": 300, "宽度": 400,
        "左边": 100, "名称": "窗口1", "标记": "", "顶边": 100,
        "可视": true, "可获焦点": false, "类名": "窗口程序集_窗口1",
        "菜单": [], "子控件": []
    })JSON";
    const std::string window_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 窗口程序集_窗口1\n"
        ".子程序 _窗口1_创建完毕\n"
        "    .局部变量 b, 按钮\n"
        "    b ＝ 取标记组件 (1)\n"
        "    b.标题 ＝ “X”\n"
        "    标题 ＝ “Y”\n"
        "    返回 ()\n";
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("w38_window_properties")},
        {"代码/程序集1.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 程序集1\n"
         ".子程序 _启动子程序, 整数型\n    返回 (0)\n"},
        {"代码/窗口程序集_窗口1.form.e.txt", window_code},
        {"窗口/窗口1.form.json", kForm},
    };
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status =
            w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    if (!result.ok()) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            detail += diagnostic.code + ":" + diagnostic.name + "; ";
        }
        return fail("w38_window_properties: bind errors " + detail);
    }
    if (project.program.windows.size() != 1 ||
        project.program.windows[0].self_tag == 0) {
        return fail("w38_window_properties: 窗口 TAG 缺失");
    }
    // 期望属性号直接来自本机 krnln 元数据（不写死表下标）。
    auto info = libmeta::load_library("krnln");
    if (!info.ok()) {
        return fail("w38_window_properties: 无法读取 krnln 类型表");
    }
    const auto find_type = [&info](std::string_view eg_name)
        -> const libmeta::DataTypeInfo* {
        for (const libmeta::DataTypeInfo& type : info.value()->types) {
            if (type.eg_name == eg_name) return &type;
        }
        return nullptr;
    };
    const auto caption_index = [](const libmeta::DataTypeInfo* type)
        -> std::uint32_t {
        if (type == nullptr) return 0;
        for (std::size_t i = 0; i < type->properties.size(); ++i) {
            if (type->properties[i].name == "标题") {
                return static_cast<std::uint32_t>(i + 1);
            }
        }
        return 0;
    };
    const std::uint32_t button_caption = caption_index(find_type("Button"));
    const std::uint32_t window_caption = caption_index(find_type("window"));
    if (button_caption == 0 || window_caption == 0) {
        return fail("w38_window_properties: 元数据缺少 标题 属性");
    }
    bool component_property = false;
    bool implicit_receiver = false;
    for (const ast::Expr& expr : project.program.arena.exprs) {
        if (expr.kind != ast::ExprKind::Member) continue;
        const ast::Ref* member = ast::ref_at(project.program, expr.ref);
        const ast::Expr* base = ast::expr_at(project.program, expr.expr_a);
        if (member == nullptr || base == nullptr ||
            base->kind != ast::ExprKind::RefExpr) {
            continue;
        }
        const ast::Ref* base_ref = ast::ref_at(project.program, base->ref);
        if (base_ref == nullptr) continue;
        if (base_ref->kind == ast::RefKind::Variable &&
            member->kind == ast::RefKind::Member && member->bound != 0 &&
            member->tag == button_caption &&
            expr.u32a == 0x0001000B) {
            component_property = true;
        }
        if (base_ref->kind == ast::RefKind::Window &&
            base_ref->tag == project.program.windows[0].self_tag &&
            member->kind == ast::RefKind::Member && member->bound != 0 &&
            member->tag == window_caption) {
            implicit_receiver = true;
        }
    }
    if (!component_property) {
        return fail("w38_window_properties: 组件属性未绑定为 Member/1 基属性号");
    }
    if (!implicit_receiver) {
        return fail("w38_window_properties: 隐式接收者未绑定到窗口自身 TAG");
    }

    // 负例：非窗口程序集的裸 `标题` 仍按原规则 BIND_NOT_FOUND。
    std::string plain_directory;
    const std::vector<std::pair<std::string, std::string>> plain_files = {
        {"配置.config.json", w10b_config("w38_non_window")},
        {"代码/程序集1.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 程序集1\n"
         ".子程序 测试\n    标题 ＝ “X”\n    返回 ()\n"},
    };
    if (auto status = w10b_make_project(plain_files, plain_directory);
        !status.ok()) {
        return status;
    }
    text::ParseTxtProject plain_project;
    bind::BindResult plain_result;
    double plain_ms = 0.0;
    if (auto status = w10b_parse_and_bind(plain_directory, plain_project,
                                          plain_result, plain_ms);
        !status.ok()) {
        return status;
    }
    if (plain_result.ok() || plain_result.count("ECL_30") == 0) {
        return fail("w38_window_properties: 非窗口程序集裸 标题 未报 ECL_30");
    }
    return {};
}

// WINDOW-PROP-RUNTIME P6：窗口名自带前导 '_'（`_启动窗口`）时，窗口
// 程序集内裸窗口属性名（`标题 ＝ "W"` / `可视 ＝ 假`）仍绑定到窗口属性。
// 程序集名 `窗口程序集_启动窗口` 不满足 `<prefix>_<窗口名>`（窗口名已含
// '_'），由 assembly_index_for_window 的唯一后缀回退兜底。
Status test_wpr_bare_startup_window_property() {
    constexpr const char* kForm = R"JSON({
        "备注": "", "鼠标指针": "00000000", "组件类型": "窗口",
        "禁止": false, "属性": {}, "高度": 300, "宽度": 400,
        "左边": 100, "名称": "_启动窗口", "标记": "", "顶边": 100,
        "可视": true, "可获焦点": false, "类名": "窗口程序集_启动窗口",
        "菜单": [], "子控件": []
    })JSON";
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("wpr_bare_startup_window")},
        {"代码/main.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 程序集1\n"
         ".子程序 _启动子程序, 整数型\n"
         "    载入 (_启动窗口, , 真)\n"
         "    返回 (0)\n"},
        {"代码/窗口程序集_启动窗口.form.e.txt",
         ".版本 2\n.支持库 krnln\n"
         ".程序集 窗口程序集_启动窗口\n"
         ".子程序 _启动窗口_创建完毕\n"
         "    标题 ＝ “W”\n"
         "    可视 ＝ 假\n"
         "    返回 ()\n"},
        {"窗口/_启动窗口.form.json", kForm},
    };
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status =
            w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    remove_directory_tree(directory);
    if (!result.ok()) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            detail += diagnostic.code + ":" + diagnostic.name + "; ";
        }
        return fail("wpr_bare_startup_window_property: bind errors " +
                    detail);
    }
    // 裸属性应改写为 Member(Window, 属性号)；两个属性都必须命中。
    auto loaded = libmeta::load_library("krnln");
    if (!loaded.ok()) {
        return fail("wpr_bare_startup_window_property: 无法读取 krnln");
    }
    const libmeta::DataTypeInfo* window_type = nullptr;
    for (const libmeta::DataTypeInfo& type : loaded.value()->types) {
        if (type.eg_name == "window" || type.name == "窗口") {
            window_type = &type;
            break;
        }
    }
    if (window_type == nullptr) {
        return fail("wpr_bare_startup_window_property: 缺少窗口类型");
    }
    const auto property_tag = [window_type](std::string_view name) {
        for (std::size_t i = 0; i < window_type->properties.size(); ++i) {
            if (window_type->properties[i].name == name) {
                return static_cast<std::uint32_t>(i + 1);
            }
        }
        return std::uint32_t{0};
    };
    const std::uint32_t title_tag = property_tag("标题");
    const std::uint32_t visible_tag = property_tag("可视");
    bool title = false;
    bool visible = false;
    for (const ast::Expr& expr : project.program.arena.exprs) {
        if (expr.kind != ast::ExprKind::Member) continue;
        const ast::Expr* base = ast::expr_at(project.program, expr.expr_a);
        const ast::Ref* member = ast::ref_at(project.program, expr.ref);
        if (base == nullptr || member == nullptr ||
            base->kind != ast::ExprKind::RefExpr) {
            continue;
        }
        const ast::Ref* base_ref = ast::ref_at(project.program, base->ref);
        if (base_ref == nullptr ||
            base_ref->kind != ast::RefKind::Window) {
            continue;
        }
        if (member->tag == title_tag) title = true;
        if (member->tag == visible_tag) visible = true;
    }
    if (!title || !visible) {
        return fail("wpr_bare_startup_window_property: 裸窗口属性未改写成 "
                    "Member (标题=" +
                    std::to_string(title) + " 可视=" +
                    std::to_string(visible) + ")");
    }
    return {};
}

// W51：check 通路的控件/属性诊断必须与 exe/codegen 一致：
//   写只读属性 → ECL 10090（ECL 同款文案）；
//   日期时间型属性与整数互转 → ECL 10044；日期↔日期成功。
Status test_w51_bind_property_diagnostics() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("w51_bind_property_diagnostics")},
        {"代码/main.static.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 b, 画板\n"
         ".局部变量 d, 日期框\n"
         ".局部变量 t, 整数型\n"
         ".局部变量 td, 日期时间型\n"
         "    b.画板宽度 ＝ 1\n"
         "    t ＝ d.今天\n"
         "    d.今天 ＝ 1\n"
         "    td ＝ d.今天\n"
         "    d.今天 ＝ td\n"
         "    返回 (0)\n"},
    };
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status =
            w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    int readonly = 0;
    int read_mismatch = 0;
    int write_mismatch = 0;
    bool readonly_wording = false;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == "ECL_10090") {
            ++readonly;
            if (diagnostic.message ==
                "错误(10090): “画板”的“画板宽度”属性为只读属性，"
                "不能写入数据。") {
                readonly_wording = true;
            }
        } else if (diagnostic.code == "ECL_10044") {
            if (diagnostic.message ==
                "错误(10044): 不能将“日期时间型”数据转换到“整数型”数据。") {
                ++read_mismatch;
            } else if (diagnostic.message ==
                       "错误(10044): 不能将“整数型”数据转换到“日期时间型”"
                       "数据。") {
                ++write_mismatch;
            }
        }
    }
    if (readonly != 1 || !readonly_wording || read_mismatch != 1 ||
        write_mismatch != 1) {
        return fail("w51_bind_property_diagnostics: 诊断不符 readonly=" +
                    std::to_string(readonly) + " wording=" +
                    (readonly_wording ? "ok" : "bad") + " read=" +
                    std::to_string(read_mismatch) + " write=" +
                    std::to_string(write_mismatch));
    }
    return {};
}

// W39（§4）：裸名命中支持库成员命令优先于同名用户方法/0x0C 模块方法。
//   - 普通程序集裸 `取窗口句柄 ()` → ECL 10029；
//   - 非成员命令 `取文本长度 ()` 仍按签名报 10048；
//   - 窗口程序集保留隐式接收者（不报错）；
//   - `&取窗口句柄`（取子程序指针）不受成员命令优先级拦截。
Status test_w39_member_command_receiver() {
    // 1) 普通程序集：成员命令遮蔽同名用户方法，裸调用报 10029。
    std::string plain_directory;
    const std::vector<std::pair<std::string, std::string>> plain_files = {
        {"配置.config.json", w10b_config("w39-member-plain")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 程序集1\n"
         ".子程序 _启动子程序, 整数型\n"
         "    .局部变量 p, 子程序指针\n"
         "    .局部变量 h, 整数型\n"
         "    p ＝ &取窗口句柄\n"
         "    h ＝ 取窗口句柄 ()\n"
         "    返回 (0)\n"
         ".子程序 取窗口句柄, 整数型\n"
         "    返回 (12345)\n"}};
    if (auto status = w10b_make_project(plain_files, plain_directory);
        !status.ok()) {
        return status;
    }
    text::ParseTxtProject plain_project;
    bind::BindResult plain_result;
    double plain_ms = 0.0;
    if (auto status = w10b_parse_and_bind(plain_directory, plain_project,
                                          plain_result, plain_ms);
        !status.ok()) {
        remove_directory_tree(plain_directory);
        return status;
    }
    remove_directory_tree(plain_directory);
    std::size_t no_receiver = 0;
    for (const bind::BindDiagnostic& diagnostic :
         plain_result.diagnostics) {
        if (diagnostic.code == "ECL_10029" &&
            diagnostic.name == "取窗口句柄" &&
            diagnostic.message.find("对象成员命令") != std::string::npos) {
            ++no_receiver;
        }
    }
    if (no_receiver != 1 || plain_result.stats.errors != 1) {
        return fail("w39_member_command_receiver: 10029 数量不符 " +
                    std::to_string(no_receiver) + " errors=" +
                    std::to_string(plain_result.stats.errors));
    }
    bool subptr_bound = false;
    for (const ast::Ref& ref : plain_project.program.arena.refs) {
        if (ref.kind == ast::RefKind::SubPtr && ref.bound != 0) {
            subptr_bound = true;
        }
    }
    if (!subptr_bound) {
        return fail("w39_member_command_receiver: &方法 被成员命令拦截");
    }

    // 2) 非成员命令同名：仍按命令签名报 10048（与 ECL 一致）。
    std::string len_directory;
    const std::vector<std::pair<std::string, std::string>> len_files = {
        {"配置.config.json", w10b_config("w39-member-len")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 程序集1\n"
         ".子程序 _启动子程序, 整数型\n"
         "    .局部变量 h, 整数型\n"
         "    h ＝ 取文本长度 ()\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(len_files, len_directory);
        !status.ok()) {
        return status;
    }
    text::ParseTxtProject len_project;
    bind::BindResult len_result;
    double len_ms = 0.0;
    if (auto status = w10b_parse_and_bind(len_directory, len_project,
                                          len_result, len_ms);
        !status.ok()) {
        remove_directory_tree(len_directory);
        return status;
    }
    remove_directory_tree(len_directory);
    bool found_10048 = false;
    for (const bind::BindDiagnostic& diagnostic : len_result.diagnostics) {
        if (diagnostic.code == "ECL_10048" &&
            diagnostic.name == "取文本长度") {
            found_10048 = true;
        }
    }
    if (!found_10048) {
        return fail("w39_member_command_receiver: 非成员命令未报 10048");
    }

    // 3) 窗口程序集：成员命令隐式接收者保留（`取窗口句柄 ()` 合法）。
    constexpr const char* kForm = R"JSON({
        "备注": "", "鼠标指针": "00000000", "组件类型": "窗口",
        "禁止": false, "属性": {}, "高度": 300, "宽度": 400,
        "左边": 100, "名称": "窗口1", "标记": "", "顶边": 100,
        "可视": true, "可获焦点": false, "类名": "窗口程序集_窗口1",
        "菜单": [], "子控件": []
    })JSON";
    std::string window_directory;
    const std::vector<std::pair<std::string, std::string>> window_files = {
        {"配置.config.json", w10b_config("w39-member-window")},
        {"代码/程序集1.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 程序集1\n"
         ".子程序 _启动子程序, 整数型\n    返回 (0)\n"},
        {"代码/窗口程序集_窗口1.form.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 窗口程序集_窗口1\n"
         ".子程序 _窗口1_创建完毕\n"
         "    .局部变量 h, 整数型\n"
         "    h ＝ 取窗口句柄 ()\n"
         "    返回 ()\n"},
        {"窗口/窗口1.form.json", kForm},
    };
    if (auto status = w10b_make_project(window_files, window_directory);
        !status.ok()) {
        return status;
    }
    text::ParseTxtProject window_project;
    bind::BindResult window_result;
    double window_ms = 0.0;
    if (auto status = w10b_parse_and_bind(window_directory, window_project,
                                          window_result, window_ms);
        !status.ok()) {
        remove_directory_tree(window_directory);
        return status;
    }
    remove_directory_tree(window_directory);
    if (!window_result.ok()) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic :
             window_result.diagnostics) {
            detail += diagnostic.code + ":" + diagnostic.name + "; ";
        }
        return fail("w39_member_command_receiver: 窗口程序集隐式接收者失效 " +
                    detail);
    }
    return {};
}

// ---------- R14-6：严格 t2e 原 TAG 歧义裁决 ----------

std::string r14_strict_config() {
    return "{\n"
           "  \"程序类型\": 0,\n"
           "  \"名称\": \"r14-tag-bind\",\n"
           "  \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
           "  \"支持库\": [\"krnln\"],\n"
           "  \"模块\": [],\n"
           "  \"_e2t模式\": \"0xE\"\n"
           "}\n";
}

// 严格 tagmap 的最小形态：程序集 → 方法（名/TAG/参数/局部/引用）。
std::string r14_tagmap(const std::string& methods_json,
                       const std::string& constants_json = "[]") {
    return std::string("{\n"
                       "  \"schema\": \"ecxx-tagmap/1\",\n"
                       "  \"程序集\": [\n"
                       "    {\"名\": \"main\", \"TAG\": \"0x09000001\",\n"
                       "     \"属性\": 0, \"成员\": [],\n"
                       "     \"方法\": ") +
           methods_json +
           "}\n"
           "  ],\n"
           "  \"类型\": [],\n"
           "  \"DLL\": [],\n"
           "  \"全局\": [],\n"
           "  \"常量\": " +
           constants_json + "\n}\n";
}

Status r14_strict_parse_and_bind(const std::string& directory,
                                 text::ParseTxtProject& project,
                                 bind::BindResult& result) {
    text::ParseTxtOptions parse_options;
    auto parsed = text::parse_txt(directory, parse_options);
    if (!parsed.ok()) {
        return fail("r14 parse_txt: " + parsed.status().to_string());
    }
    project = parsed.take();
    if (!project.strict) {
        return fail("r14: 文本工程未进入严格模式");
    }
    if (!project.errors.empty()) {
        return fail("r14: 严格 tagmap 解析错误: " + project.errors.front());
    }
    if (project.method_ref_tags.empty()) {
        return fail("r14: 严格 tagmap 引用侧表为空");
    }
    bind::BindOptions options;
    options.project_dir = directory;
    options.tolerant = true;  // t2e 通路
    options.trust_tag_refs = true;
    // 与 cli::bind_txt_program 一致：严格 tagmap 的声明 TAG 原样保留。
    options.fixed_tags = project.fixed_tags;
    for (const auto& [method_tag, refs] : project.method_ref_tags) {
        auto& target = options.strict_ref_tags[method_tag];
        for (const text::ParseTxtRefTag& ref : refs) {
            target.push_back({ref.name, ref.kind, ref.tag});
        }
    }
    auto bound = bind::bind_program(project.program, options);
    if (!bound.ok()) {
        return fail("r14 bind: " + bound.status().to_string());
    }
    result = bound.take();
    return {};
}

Status r14_expect_ref(const ast::Program& program, std::string_view name,
                      ast::RefKind kind, std::uint32_t tag) {
    std::string detail;
    bool matched = false;
    for (const ast::Ref& ref : program.arena.refs) {
        if (ref.name == 0) continue;
        if (ast::string_at(program, ref.name) != name) continue;
        if (!detail.empty()) detail += "; ";
        detail += "kind=" + std::to_string(static_cast<int>(ref.kind)) +
                  " bound=" + std::to_string(ref.bound) + " tag=" +
                  std::to_string(ref.tag);
        if (ref.kind == kind && ref.bound != 0 && ref.tag == tag) {
            matched = true;
        }
    }
    if (!matched) {
        return fail("r14 ref " + std::string(name) + ": " + detail +
                    "，期望 kind=" + std::to_string(static_cast<int>(kind)) +
                    " tag=" + std::to_string(tag));
    }
    return {};
}

Status test_r14_tag_bind_method() {
    const std::string methods =
        "["
        "{\"名\":\"甲\",\"TAG\":\"0x04000001\",\"参数\":[],\"局部\":[]},"
        "{\"名\":\"重名\",\"TAG\":\"0x04000002\",\"参数\":[],\"局部\":[]},"
        "{\"名\":\"重名\",\"TAG\":\"0x04000003\",\"参数\":[],\"局部\":[]},"
        "{\"名\":\"调用者\",\"TAG\":\"0x04000004\",\"参数\":[],\"局部\":[],"
        "\"引用\":[{\"名\":\"重名\",\"种类\":\"方法\","
        "\"TAG\":\"0x04000003\"}]}"
        "]";
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", r14_strict_config()},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 甲, 整数型\n"
         "    返回 (1)\n"
         ".子程序 重名, 整数型\n"
         "    返回 (2)\n"
         ".子程序 重名, 整数型\n"
         "    返回 (3)\n"
         ".子程序 调用者, 整数型\n"
         "    返回 (重名 ())\n"},
        {"工程.tagmap.json", r14_tagmap(methods)}};
    std::string directory;
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    if (auto status = r14_strict_parse_and_bind(directory, project, result);
        !status.ok()) {
        return status;
    }
    if (auto status = r14_expect_ref(project.program, "重名",
                                     ast::RefKind::Method, 0x04000003u);
        !status.ok()) {
        return status;
    }
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == bind::diagnostic_code_ambiguous() &&
            diagnostic.name == "重名") {
            return fail("r14 method: 严格 TAG 唯一命中后仍报歧义");
        }
    }
    return {};
}

Status test_r14_tag_bind_constant() {
    const std::string methods =
        "["
        "{\"名\":\"_启动子程序\",\"TAG\":\"0x04000001\","
        "\"参数\":[],\"局部\":[],"
        "\"引用\":[{\"名\":\"重常量\",\"种类\":\"常量\","
        "\"TAG\":\"0x18000012\"}]}"
        "]";
    const std::string constants =
        "["
        "{\"名\":\"重常量\",\"TAG\":\"0x18000011\",\"标志\":0},"
        "{\"名\":\"重常量\",\"TAG\":\"0x18000012\",\"标志\":0}"
        "]";
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", r14_strict_config()},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         "    返回 (#重常量)\n"},
        {"常量.e.txt",
         ".版本 2\n"
         ".常量 重常量, \"1\"\n"
         ".常量 重常量, \"2\"\n"},
        {"工程.tagmap.json", r14_tagmap(methods, constants)}};
    std::string directory;
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    if (auto status = r14_strict_parse_and_bind(directory, project, result);
        !status.ok()) {
        return status;
    }
    if (auto status = r14_expect_ref(project.program, "重常量",
                                     ast::RefKind::Constant, 0x18000012u);
        !status.ok()) {
        return status;
    }
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == bind::diagnostic_code_ambiguous() &&
            diagnostic.name == "重常量") {
            return fail("r14 constant: 严格 TAG 唯一命中后仍报歧义");
        }
    }
    return {};
}

Status test_r14_tag_bind_duplicate_tag_still_ambiguous() {
    // 两条同名方法声明共用同一 TAG：TAG 不唯一，不能用原 TAG 裁决，
    // 必须保留按名歧义诊断（D2 的“最早声明”猜测不参与）。
    const std::string methods =
        "["
        "{\"名\":\"重名\",\"TAG\":\"0x0400000A\",\"参数\":[],\"局部\":[]},"
        "{\"名\":\"重名\",\"TAG\":\"0x0400000A\",\"参数\":[],\"局部\":[]},"
        "{\"名\":\"调用者\",\"TAG\":\"0x04000004\",\"参数\":[],\"局部\":[],"
        "\"引用\":[{\"名\":\"重名\",\"种类\":\"方法\","
        "\"TAG\":\"0x0400000A\"}]}"
        "]";
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", r14_strict_config()},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 重名, 整数型\n"
         "    返回 (2)\n"
         ".子程序 重名, 整数型\n"
         "    返回 (3)\n"
         ".子程序 调用者, 整数型\n"
         "    返回 (重名 ())\n"},
        {"工程.tagmap.json", r14_tagmap(methods)}};
    std::string directory;
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    if (auto status = r14_strict_parse_and_bind(directory, project, result);
        !status.ok()) {
        return status;
    }
    bool ambiguous = false;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == bind::diagnostic_code_ambiguous() &&
            diagnostic.name == "重名") {
            ambiguous = true;
        }
    }
    if (!ambiguous) {
        return fail("r14 duplicate-tag: 期望保留 BIND_AMBIGUOUS");
    }
    for (const ast::Ref& ref : project.program.arena.refs) {
        if (ref.name == 0) continue;
        if (ast::string_at(project.program, ref.name) != "重名") continue;
        if (ref.bound != 0) {
            return fail("r14 duplicate-tag: 同 TAG 多声明仍被误绑定");
        }
    }
    return {};
}

// C19-6（D-a）：模块 eager 克隆留下的孤儿语句（不属于任何方法体）不再报
// PARSE_DISGUISED_CODE；方法体内真正可达的伪装代码仍报出（负例）。
Status test_r19_disguised_orphan() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);

    ast::Stmt text_code;
    text_code.kind = ast::StmtKind::TextCode;
    text_code.text = builder.intern("可达伪装代码");
    text_code.loc.line = 9;
    text_code.loc.column = 5;
    const ast::StmtId text_code_id = builder.add_stmt(text_code);
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    const ast::StmtId kids[1] = {text_code_id};
    block.kids = builder.add_stmt_children(
        std::span<const ast::StmtId>(kids, 1));
    const ast::StmtId body = builder.add_stmt(block);
    ast::Method method;
    method.tag = 0x04010031u;
    // B100 R6 Q1：可达根只认精确名 `_启动子程序`（ECL 不把方法 0 兜底为
    // 启动根）；本用例要验证可达方法体的伪装代码按 error 报出，故直接以
    // 启动方法承载。
    method.name = builder.intern("_启动子程序");
    method.body = body;
    program.methods.push_back(method);

    // 模块克隆孤儿：不被任何方法体引用，不参与发射。
    ast::Stmt orphan_text;
    orphan_text.kind = ast::StmtKind::TextCode;
    orphan_text.text = builder.intern("孤儿文本行");
    builder.add_stmt(orphan_text);
    ast::Stmt orphan_raw;
    orphan_raw.kind = ast::StmtKind::RawStmt;
    builder.add_stmt(orphan_raw);

    bind::BindOptions options;
    options.source_name = "r19_orphan.e";
    // 与 check 默认同口径：方法可达性门控打开。`_启动子程序` 是唯一根，
    // 其伪装代码必须仍按 error 报出。
    options.disguised_reachable_only = true;
    auto checked = bind::check_bound_program(program, options);
    if (!checked.ok()) {
        return fail("r19_disguised_orphan: check_bound_program: " +
                    checked.status().to_string());
    }
    std::size_t disguised = 0;
    const bind::BindDiagnostic* reachable = nullptr;
    for (const bind::BindDiagnostic& diagnostic :
         checked.value().diagnostics) {
        if (diagnostic.code != "PARSE_DISGUISED_CODE") continue;
        ++disguised;
        if (diagnostic.line == 9) reachable = &diagnostic;
    }
    if (disguised != 1) {
        return fail("r19_disguised_orphan: PARSE_DISGUISED_CODE 计数=" +
                    std::to_string(disguised) + "（孤儿节点必须被跳过）");
    }
    if (reachable == nullptr || reachable->name != "可达伪装代码" ||
        reachable->severity != bind::Severity::Error) {
        return fail("r19_disguised_orphan: 方法体内可达伪装代码未按 error 报出");
    }
    return {};
}

// R20/D-6 回归：`o.创建 (“Scripting.FileSystemObject”, )` 必须按接收者
// 类型（对象）绑定到 krnln 成员命令 #583（CreateObject），不能退化成
// 其它同名命令（#339）。探针工程见 tmp/r20-r4/p6-create/。
Status test_r20_create_member_command() {
    constexpr const char* kLabel = "r20_create_member_command";
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("r20-create-member")},
        {"代码/main.static.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main, , COM create member command probe\n"
         ".子程序 _启动子程序, 整数型, , 启动\n"
         "    .局部变量 o, 对象\n"
         "    o.创建 (“Scripting.FileSystemObject”, )\n"
         "    标准输出 (, “ok”)\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status =
            w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    remove_directory_tree(directory);
    if (result.stats.errors != 0) {
        return fail(std::string(kLabel) + ": bind errors=" +
                    std::to_string(result.stats.errors));
    }
    const ast::Ref* created = nullptr;
    std::size_t create_refs = 0;
    for (const ast::Ref& ref : project.program.arena.refs) {
        if (ast::string_at(project.program, ref.name) != "创建") continue;
        ++create_refs;
        if (ref.bound == 0) continue;
        if (ref.tag == 339) {
            return fail(std::string(kLabel) + ": 绑定到 #339（同名错误命令）");
        }
        created = &ref;
    }
    if (create_refs == 0) {
        return fail(std::string(kLabel) + ": AST 中没有名为 创建 的 ref");
    }
    if (created == nullptr) {
        return fail(std::string(kLabel) + ": 创建 ref 未绑定");
    }
    if (created->tag != 583) {
        return fail(std::string(kLabel) + ": ref.tag=" +
                    std::to_string(created->tag) + "（应为 583）");
    }
    if (created->kind != ast::RefKind::Core || created->lib != 0) {
        return fail(std::string(kLabel) + ": 非 krnln 核心库绑定 kind=" +
                    std::to_string(static_cast<int>(created->kind)) +
                    " lib=" + std::to_string(created->lib));
    }
    if (ast::library_name_for_ref(project.program, *created) != "krnln") {
        return fail(std::string(kLabel) + ": 库名不是 krnln");
    }
    return {};
}

// C23-5：`多项选择`(202) 变参位置的显式空实参 → ECL 10048，参数名取
// 最后一个声明形参“待选择项数据”（R23-R2 实测 tmp/r23-r2/probes/
// blank_choose，ECL 静态编译 rc=127）。仅 TAG 202 生效；`标准输出` 的
// 省略实参等其它 varargs 命令保持放行。
Status test_c23_choose_empty_argument_10048() {
    struct Case {
        const char* name;
        const char* body;
        std::uint32_t errors;
        // errors>0 时：期望的诊断命令名与文案参数名。
        const char* target;
        const char* parameter;
    };
    const Case cases[] = {
        {"blank_variadic", "    标准输出 (, “ok”)\n"
                           "    x ＝ 多项选择 (k, 11, , 33)\n",
         1, "多项选择", "待选择项数据"},
        // 首个变参位置（索引之后紧邻）为空分支，同样 10048。
        {"blank_first_variadic", "    x ＝ 多项选择 (k, , 33)\n", 1,
         "多项选择", "待选择项数据"},
        // 中间空分支与末尾显式空实参各报一次 10048。
        {"blank_two_variadic", "    x ＝ 多项选择 (k, 11, , 33, )\n", 2,
         "多项选择", "待选择项数据"},
        // `选择`(201) 的两个显式空分支：ECL 只报一条，取**最后一个**空必填
        //（本轮 ECL 1.2.5.7 实测 tmp/t1b-probe/selboth：
        // `错误(10048): “选择”库命令的参数“待选择项二”不能接受空数据。`）。
        {"select_blank_both", "    x ＝ 选择 (k ＝ 1, , )\n", 1, "选择",
         "待选择项二"},
        // 其它 varargs 命令的显式空实参不得被 202 特判误伤。
        {"other_varargs_clean", "    标准输出 (, “ok”)\n"
                                "    x ＝ 相加 (1, 2, )\n",
         0, nullptr, nullptr},
        {"clean", "    标准输出 (, “ok”)\n"
                  "    x ＝ 多项选择 (k, 11, 33)\n",
         0, nullptr, nullptr},
    };
    for (const Case& item : cases) {
        const std::string code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 k, 整数型\n"
            ".局部变量 x, 整数型\n" +
            std::string(item.body) + "    返回 (0)\n";
        std::string directory;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config(item.name)},
            {"代码/main.e.txt", code}};
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        double bind_ms = 0.0;
        if (auto status =
                w10b_parse_and_bind(directory, project, result, bind_ms);
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
        remove_directory_tree(directory);
        if (result.stats.errors != item.errors) {
            std::string detail;
            for (const bind::BindDiagnostic& diagnostic :
                 result.diagnostics) {
                if (!detail.empty()) detail += "; ";
                detail += diagnostic.code + ":" + diagnostic.name + ":" +
                          diagnostic.message;
            }
            return fail(std::string("c23 choose empty ") + item.name +
                        ": errors=" + std::to_string(result.stats.errors) +
                        " detail=" + detail);
        }
        if (item.errors == 0) {
            if (result.count("ECL_10048") != 0) {
                return fail(std::string("c23 choose empty ") + item.name +
                            ": 合法分支误报 10048");
            }
            continue;
        }
        bool found = false;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (diagnostic.code != "ECL_10048") continue;
            if (diagnostic.name != item.target) {
                return fail(std::string("c23 choose empty ") + item.name +
                            ": 参数名=" + diagnostic.name);
            }
            if (diagnostic.message.find(item.parameter) ==
                std::string::npos) {
                return fail(std::string("c23 choose empty ") + item.name +
                            ": 文案=" + diagnostic.message);
            }
            found = true;
        }
        if (!found) {
            return fail(std::string("c23 choose empty ") + item.name +
                        ": 未报 ECL_10048");
        }
        if (result.count("ECL_10048") != item.errors) {
            return fail(std::string("c23 choose empty ") + item.name +
                        ": ECL_10048 次数=" +
                        std::to_string(result.count("ECL_10048")));
        }
    }
    return {};
}

// R24-C4：ECL 真实 A4 规则（docs/reference/b24-language-10008.md §1.2，
// 黄金标准 1.2.5.7 实测）：“通过派生类静态类型访问祖先类声明的程序集
// 变量” → 显式成员 10008 / 派生类方法内裸名 10006（文案引号内为空）。
// 合法的继承协变赋值 ECL 全部接受，不得收紧。
Status r24c4_parse_and_bind(const std::string& directory,
                            bind::BindResult& result) {
    text::ParseTxtOptions parse_options;
    auto parsed = text::parse_txt(directory, parse_options);
    if (!parsed.ok()) {
        return fail("r24c4 parse: " + parsed.status().to_string());
    }
    text::ParseTxtProject& project = parsed.value();
    bind::BindOptions options;
    options.project_dir = directory;
    options.preserved_tags = project.class_assembly_tags;
    auto bound = bind::bind_program(project.program, options);
    if (!bound.ok()) {
        return fail("r24c4 bind: " + bound.status().to_string());
    }
    result = bound.take();
    return {};
}

Status test_ecl_inherited_member_10008() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("r24c4-member-10008")},
        {"代码/基.class.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 基\n"
         ".程序集变量 n, 整数型\n"
         ".子程序 值, 整数型, 公开\n"
         "    返回 (1)\n"},
        {"代码/子.class.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 子, 公开, 派生\n"
         ".继承 基\n"
         ".子程序 值, 整数型, 公开\n"
         "    返回 (2)\n"},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         "    .局部变量 c, 子\n"
         "    c.n ＝ 7\n"
         "    返回 (c.值 ())\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    bind::BindResult result;
    if (auto status = r24c4_parse_and_bind(directory, result);
        !status.ok()) {
        return status;
    }
    if (result.count("ECL_10008") != 1 || result.stats.errors != 1) {
        return fail("r24c4 member 10008: count=" +
                    std::to_string(result.count("ECL_10008")) + " errors=" +
                    std::to_string(result.stats.errors));
    }
    const bind::BindDiagnostic* found = nullptr;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == "ECL_10008") {
            found = &diagnostic;
            break;
        }
    }
    if (found == nullptr || found->name != "n" ||
        found->message != "指定的成员名称“”未找到。") {
        return fail("r24c4 member 10008: diagnostic name/message wrong");
    }
    return {};
}

Status test_ecl_inherited_bare_10006() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("r24c4-bare-10006")},
        {"代码/基.class.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 基\n"
         ".程序集变量 n, 整数型\n"
         ".子程序 读n, 整数型, 公开\n"
         "    返回 (n)\n"
         ".子程序 置_n, , 公开\n"
         ".参数 v, 整数型\n"
         "    n ＝ v\n"},
        {"代码/子.class.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 子, 公开, 派生\n"
         ".继承 基\n"
         ".子程序 读祖, 整数型, 公开\n"
         "    返回 (n)\n"},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    bind::BindResult result;
    if (auto status = r24c4_parse_and_bind(directory, result);
        !status.ok()) {
        return status;
    }
    // 基类方法 `读n` 访问自己的变量不触发；只有派生类 `读祖` 报 10006。
    if (result.count("ECL_10006") != 1 || result.stats.errors != 1) {
        return fail("r24c4 bare 10006: count=" +
                    std::to_string(result.count("ECL_10006")) + " errors=" +
                    std::to_string(result.stats.errors));
    }
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == "ECL_10006" &&
            diagnostic.message != "指定变量名称“”未找到。") {
            return fail("r24c4 bare 10006: message wrong");
        }
    }
    return {};
}

Status test_ecl_inherited_grand_10008() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("r24c4-grand-10008")},
        {"代码/基.class.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 基\n"
         ".程序集变量 n, 整数型\n"},
        {"代码/中.class.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 中, 公开, 派生\n"
         ".继承 基\n"},
        {"代码/叶.class.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 叶, 公开, 派生\n"
         ".继承 中\n"},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         "    .局部变量 c, 叶\n"
         "    c.n ＝ 7\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    bind::BindResult result;
    if (auto status = r24c4_parse_and_bind(directory, result);
        !status.ok()) {
        return status;
    }
    if (result.count("ECL_10008") != 1 || result.stats.errors != 1) {
        return fail("r24c4 grand 10008: count=" +
                    std::to_string(result.count("ECL_10008")) + " errors=" +
                    std::to_string(result.stats.errors));
    }
    return {};
}

Status test_ecl_covariance_without_member_ok() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("r24c4-covariance")},
        {"代码/基.class.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 基\n"
         ".程序集变量 n, 整数型\n"
         ".子程序 读n, 整数型, 公开\n"
         "    返回 (n)\n"
         ".子程序 置_n, , 公开\n"
         ".参数 v, 整数型\n"
         "    n ＝ v\n"},
        {"代码/子.class.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 子, 公开, 派生\n"
         ".继承 基\n"
         ".程序集变量 d2, 整数型\n"
         ".子程序 取_d2, 整数型, 公开\n"
         "    返回 (d2)\n"
         ".子程序 置_d2, , 公开\n"
         ".参数 v, 整数型\n"
         "    d2 ＝ v\n"},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".数据类型 包\n"
         ".成员 x, 基\n"
         ".程序集 main\n"
         ".子程序 收参, 整数型\n"
         "    .参数 p, 基\n"
         "    返回 (0)\n"
         ".子程序 返基, 基\n"
         "    .局部变量 c2, 子\n"
         "    返回 (c2)\n"
         ".子程序 _启动子程序, 整数型\n"
         "    .局部变量 b, 基\n"
         "    .局部变量 c, 子\n"
         "    .局部变量 arr, 基, , \"2\"\n"
         "    .局部变量 s, 包\n"
         "    b ＝ c\n"
         "    arr[1] ＝ c\n"
         "    s.x ＝ c\n"
         "    c.置_d2 (1)\n"
         "    b.置_n (c.取_d2 ())\n"
         "    收参 (c)\n"
         "    返回 (b.读n () ＋ c.读n ())\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    bind::BindResult result;
    if (auto status = r24c4_parse_and_bind(directory, result);
        !status.ok()) {
        return status;
    }
    if (result.stats.errors != 0) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (!detail.empty()) detail += "; ";
            detail += diagnostic.code + ":" + diagnostic.name + ":" +
                      diagnostic.message;
        }
        return fail("r24c4 covariance: 合法协变被误报 -> " + detail);
    }
    return {};
}

// C25-4：`.e check` / `.e exe` 接入祖先程序集变量访问规则（10008/10006）。
// 复用 R24-C4 的 txt 工程样本：先用 bind_program 完成绑定（模拟 `.e` 的
// 已绑定 AST），再走 check_bound_program 与 check_returns_with_libraries
// 两条消费者通路，确认 Checker 侧同一份 AST 给出相同诊断。
struct C25CheckedProject {
    bind::BindResult bound;
    bind::BindResult checked;
    bind::BindResult exe_checked;
};

Status c25_parse_bind_and_check(const std::string& directory,
                                C25CheckedProject& out) {
    text::ParseTxtOptions parse_options;
    auto parsed = text::parse_txt(directory, parse_options);
    if (!parsed.ok()) {
        return fail("c25 parse: " + parsed.status().to_string());
    }
    text::ParseTxtProject& project = parsed.value();
    bind::BindOptions options;
    options.project_dir = directory;
    options.source_name = directory;
    options.preserved_tags = project.class_assembly_tags;
    auto bound = bind::bind_program(project.program, options);
    if (!bound.ok()) {
        return fail("c25 bind: " + bound.status().to_string());
    }
    out.bound = bound.take();
    out.checked = bind::check_bound_program(project.program, options).take();
    bind::check_returns_with_libraries(project.program, options,
                                       out.exe_checked);
    return {};
}

Status c25_check_project_files(
    std::string_view name,
    const std::vector<std::pair<std::string, std::string>>& files,
    C25CheckedProject& out) {
    std::string directory;
    std::vector<std::pair<std::string, std::string>> all = files;
    all.insert(all.begin(), {"配置.config.json", w10b_config(name)});
    if (auto status = w10b_make_project(all, directory); !status.ok()) {
        return status;
    }
    return c25_parse_bind_and_check(directory, out);
}

Status c25_expect_checked(const C25CheckedProject& project,
                          std::uint32_t check_10008,
                          std::uint32_t check_10006, const char* label) {
    const std::uint32_t got_10008 = project.checked.count("ECL_10008");
    const std::uint32_t got_10006 = project.checked.count("ECL_10006");
    if (got_10008 != check_10008 || got_10006 != check_10006) {
        return fail(std::string(label) + ": check 10008=" +
                    std::to_string(got_10008) + " 10006=" +
                    std::to_string(got_10006));
    }
    const std::uint32_t exe_10008 = project.exe_checked.count("ECL_10008");
    const std::uint32_t exe_10006 = project.exe_checked.count("ECL_10006");
    if (exe_10008 != check_10008 || exe_10006 != check_10006) {
        return fail(std::string(label) + ": exe 10008=" +
                    std::to_string(exe_10008) + " 10006=" +
                    std::to_string(exe_10006));
    }
    return {};
}

Status test_c25_e_check_inherited_10008() {
    C25CheckedProject project;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"代码/基.class.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 基\n"
         ".程序集变量 n, 整数型\n"},
        {"代码/子.class.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 子, 公开, 派生\n"
         ".继承 基\n"
         ".程序集变量 d2, 整数型\n"
         ".子程序 取_d2, 整数型, 公开\n"
         "    返回 (d2)\n"
         ".子程序 置_d2, , 公开\n"
         ".参数 v, 整数型\n"
         "    d2 ＝ v\n"},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         "    .局部变量 c, 子\n"
         "    c.n ＝ 7\n"
         "    c.置_d2 (1)\n"
         "    返回 (0)\n"}};
    if (auto status =
            c25_check_project_files("c25-check-10008", files, project);
        !status.ok()) {
        return status;
    }
    // Binder 侧先确认样本有效（1×10008），再用同一 AST 验 Checker 通路。
    if (project.bound.count("ECL_10008") != 1) {
        return fail("c25 check 10008: bind 10008=" +
                    std::to_string(project.bound.count("ECL_10008")));
    }
    if (auto status = c25_expect_checked(project, 1, 0, "c25 check 10008");
        !status.ok()) {
        return status;
    }
    bool message_ok = false;
    for (const bind::BindDiagnostic& diagnostic :
         project.checked.diagnostics) {
        if (diagnostic.code != "ECL_10008") continue;
        if (diagnostic.name != "n" ||
            diagnostic.message != "指定的成员名称“”未找到。") {
            return fail("c25 check 10008: name/message wrong");
        }
        message_ok = true;
    }
    if (!message_ok) return fail("c25 check 10008: 未报 10008");
    return {};
}

Status test_c25_e_check_inherited_10006() {
    C25CheckedProject project;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"代码/基.class.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 基\n"
         ".程序集变量 n, 整数型\n"
         ".子程序 读n, 整数型, 公开\n"
         "    返回 (n)\n"
         ".子程序 置_n, , 公开\n"
         ".参数 v, 整数型\n"
         "    n ＝ v\n"},
        {"代码/子.class.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 子, 公开, 派生\n"
         ".继承 基\n"
         ".子程序 读祖, 整数型, 公开\n"
         "    返回 (n)\n"},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         "    返回 (0)\n"}};
    if (auto status =
            c25_check_project_files("c25-check-10006", files, project);
        !status.ok()) {
        return status;
    }
    if (project.bound.count("ECL_10006") != 1) {
        return fail("c25 check 10006: bind 10006=" +
                    std::to_string(project.bound.count("ECL_10006")));
    }
    // 基类 `读n` 访问自己的变量不报；只有派生类 `读祖` 报 10006。
    if (auto status = c25_expect_checked(project, 0, 1, "c25 check 10006");
        !status.ok()) {
        return status;
    }
    bool message_ok = false;
    for (const bind::BindDiagnostic& diagnostic :
         project.checked.diagnostics) {
        if (diagnostic.code != "ECL_10006") continue;
        if (diagnostic.message != "指定变量名称“”未找到。") {
            return fail("c25 check 10006: message wrong");
        }
        message_ok = true;
    }
    if (!message_ok) return fail("c25 check 10006: 未报 10006");
    return {};
}

// 合法的继承协变（赋值/参数/返回/数组元素/结构字段）与“祖先无成员”的
// 工程：Checker 两条通路都不得产生 10008/10006（零成本门控路径）。
Status test_c25_e_check_inherited_negative() {
    {
        C25CheckedProject project;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"代码/基.class.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 基\n"
             ".程序集变量 n, 整数型\n"
             ".子程序 读n, 整数型, 公开\n"
             "    返回 (n)\n"
             ".子程序 置_n, , 公开\n"
             ".参数 v, 整数型\n"
             "    n ＝ v\n"},
            {"代码/子.class.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 子, 公开, 派生\n"
             ".继承 基\n"
             ".程序集变量 d2, 整数型\n"
             ".子程序 取_d2, 整数型, 公开\n"
             "    返回 (d2)\n"
             ".子程序 置_d2, , 公开\n"
             ".参数 v, 整数型\n"
             "    d2 ＝ v\n"},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".数据类型 包\n"
             ".成员 x, 基\n"
             ".程序集 main\n"
             ".子程序 收参, 整数型\n"
             "    .参数 p, 基\n"
             "    返回 (0)\n"
             ".子程序 返基, 基\n"
             "    .局部变量 c2, 子\n"
             "    返回 (c2)\n"
             ".子程序 _启动子程序, 整数型\n"
             "    .局部变量 b, 基\n"
             "    .局部变量 c, 子\n"
             "    .局部变量 arr, 基, , \"2\"\n"
             "    .局部变量 s, 包\n"
             "    b ＝ c\n"
             "    arr[1] ＝ c\n"
             "    s.x ＝ c\n"
             "    c.置_d2 (1)\n"
             "    b.置_n (c.取_d2 ())\n"
             "    收参 (c)\n"
             "    返回 (b.读n () ＋ c.读n ())\n"}};
        if (auto status = c25_check_project_files("c25-check-covariance",
                                                  files, project);
            !status.ok()) {
            return status;
        }
        if (project.bound.stats.errors != 0) {
            return fail("c25 covariance: bind errors=" +
                        std::to_string(project.bound.stats.errors));
        }
        if (auto status =
                c25_expect_checked(project, 0, 0, "c25 covariance");
            !status.ok()) {
            return status;
        }
        if (project.checked.stats.errors != 0) {
            return fail("c25 covariance: check errors=" +
                        std::to_string(project.checked.stats.errors));
        }
    }
    {
        // 祖先程序集没有成员：has_ancestor_members 全 0，零成本退出。
        C25CheckedProject project;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"代码/基.class.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 基\n"},
            {"代码/子.class.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 子, 公开, 派生\n"
             ".继承 基\n"
             ".程序集变量 d2, 整数型\n"
             ".子程序 置_d2, , 公开\n"
             ".参数 v, 整数型\n"
             "    d2 ＝ v\n"},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             "    .局部变量 c, 子\n"
             "    c.置_d2 (1)\n"
             "    返回 (0)\n"}};
        if (auto status = c25_check_project_files("c25-check-nomem", files,
                                                  project);
            !status.ok()) {
            return status;
        }
        if (auto status = c25_expect_checked(project, 0, 0, "c25 nomem");
            !status.ok()) {
            return status;
        }
    }
    return {};
}

// C26-1：模块类程序集变量对消费者按名不可见（ECL 10008，b26 §3/§4 P1）。
// 消费者引用被 remap_module_refs 改写到导入器**克隆**的成员 TAG 后，Checker
// 仍必须报 10008；模块方法（含继承方法）读自己成员、按名复用到消费者自有
// 成员的访问都必须保持 0（cloned_member_tags 不含 name-mapped）。
struct C26AstHelpers {
    ast::AstBuilder builder;
    explicit C26AstHelpers(ast::Program& program) : builder(program.arena) {}

    ast::StmtId member_assign(std::uint32_t receiver, std::uint32_t tag,
                              ast::StringId name, std::uint32_t line) {
        ast::SourceLoc loc;
        loc.line = line;
        loc.column = 5;
        ast::Ref ref;
        ref.kind = ast::RefKind::Member;
        ref.tag = tag;
        ref.bound = 1;
        ref.name = name;
        const ast::RefId ref_id = builder.add_ref(ref, loc);
        ast::Expr member;
        member.kind = ast::ExprKind::Member;
        member.u32a = receiver;
        member.ref = ref_id;
        member.loc = loc;
        member.offset = line;
        const ast::ExprId lhs = builder.add_expr(member);
        ast::Expr literal;
        literal.kind = ast::ExprKind::Literal;
        literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
        literal.value = 7;
        const ast::ExprId rhs = builder.add_expr(literal);
        ast::Stmt assign;
        assign.kind = ast::StmtKind::Assign;
        assign.expr_a = lhs;
        assign.expr_b = rhs;
        assign.loc = loc;
        return builder.add_stmt(assign);
    }

    ast::StmtId var_return(std::uint32_t tag, ast::StringId name) {
        ast::Ref ref;
        ref.kind = ast::RefKind::Variable;
        ref.tag = tag;
        ref.bound = 1;
        ref.name = name;
        const ast::RefId ref_id = builder.add_ref(ref);
        ast::Expr expr;
        expr.kind = ast::ExprKind::RefExpr;
        expr.ref = ref_id;
        const ast::ExprId value = builder.add_expr(expr);
        ast::Stmt ret;
        ret.kind = ast::StmtKind::Return;
        ret.expr_a = value;
        return builder.add_stmt(ret);
    }

    ast::StmtId int_return() {
        ast::Expr literal;
        literal.kind = ast::ExprKind::Literal;
        literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
        literal.value = 0;
        const ast::ExprId value = builder.add_expr(literal);
        ast::Stmt ret;
        ret.kind = ast::StmtKind::Return;
        ret.expr_a = value;
        return builder.add_stmt(ret);
    }

    ast::StmtId block(const std::vector<ast::StmtId>& stmts) {
        ast::Stmt root;
        root.kind = ast::StmtKind::Block;
        root.kids = builder.add_stmt_children(stmts);
        return builder.add_stmt(root);
    }
};

std::string c26_detail(const bind::BindResult& result) {
    std::string detail;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (!detail.empty()) detail += "; ";
        detail += diagnostic.code + ":" + diagnostic.message;
    }
    return detail;
}

Status test_c26_module_member_invisible_10008() {
    constexpr std::uint32_t kInt = 0x00000002u;
    // 1) 模块基（公开 n/私有 m）+ 模块派生 + 消费者类 k；消费者访问
    //    b.n / b.m / d.n 各 1×10008，c.k（按名复用的消费者成员）0。
    {
        ast::Program program;
        C26AstHelpers ast(program);
        program.libraries.push_back(ast.builder.intern("krnln"));
        const ast::StringId name_n = ast.builder.intern("n");
        const ast::StringId name_m = ast.builder.intern("m");
        const ast::StringId name_k = ast.builder.intern("k");
        const auto add_var = [&](ast::StringId name, std::uint32_t tag,
                                 std::uint32_t type) {
            ast::VarDecl var;
            var.name = name;
            var.tag = tag;
            var.type = type;
            program.vars.push_back(var);
        };
        add_var(name_n, 0x15010001u, kInt);              // 模块 n
        add_var(name_m, 0x15010002u, kInt);              // 模块 m（私有）
        add_var(name_k, 0x15020001u, kInt);              // 消费者类 k
        add_var(ast.builder.intern("b"), 0x25010001u, 0x49010001u);
        add_var(ast.builder.intern("d"), 0x25010002u, 0x49010002u);
        add_var(ast.builder.intern("c"), 0x25010003u, 0x49020001u);

        const auto add_assembly = [&](ast::StringId name, std::uint32_t tag,
                                      std::uint32_t base,
                                      ast::Range members) {
            ast::Assembly assembly;
            assembly.name = name;
            assembly.tag = tag;
            assembly.base = base;
            assembly.members = members;
            program.assemblies.push_back(assembly);
        };
        add_assembly(ast.builder.intern("模块基"), 0x49010001u, 0,
                     ast::Range{0, 2});
        add_assembly(ast.builder.intern("模块派生"), 0x49010002u, 0x49010001u,
                     ast::Range{0, 0});
        add_assembly(ast.builder.intern("main"), 0x09000001u, 0,
                     ast::Range{0, 0});
        add_assembly(ast.builder.intern("消费者类"), 0x49020001u, 0,
                     ast::Range{2, 1});

        const std::vector<ast::StmtId> body = {
            ast.member_assign(0x49010001u, 0x15010001u, name_n, 10),
            ast.member_assign(0x49010001u, 0x15010002u, name_m, 11),
            ast.member_assign(0x49010002u, 0x15010001u, name_n, 12),
            ast.int_return()};
        ast::Method startup;
        startup.name = ast.builder.intern("_启动子程序");
        startup.tag = 0x04000001u;
        startup.owner = 0x09000001u;
        startup.ret_type = kInt;
        startup.body = ast.block(body);
        program.methods.push_back(startup);

        // 消费者类自身方法写自己的成员 k：类内访问合法（严格规则落地后，
        // main 程序集不再直接写 c.k，否则会额外产生 1×10008，掩盖本用例
        // 只验证“模块成员对消费者不可见 3×10008”的意图）。
        ast::Method own_k;
        own_k.name = ast.builder.intern("写k");
        own_k.tag = 0x04000004u;
        own_k.owner = 0x49020001u;
        own_k.ret_type = kInt;
        const std::vector<ast::StmtId> own_k_body = {
            ast.member_assign(0x49020001u, 0x15020001u, name_k, 13),
            ast.int_return()};
        own_k.body = ast.block(own_k_body);
        program.methods.push_back(own_k);

        // 模块方法读自己的成员不报（基类方法读 0x15010001 是直接成员）。
        // T16：导入方法不再整体跳过——派生类方法读祖先成员会报 10006（见
        // t16_imported_ancestor_*）；这里派生方法体留空以保持本用例只验
        // 消费者引用的 3×10008。
        {
            ast::Method method;
            method.name = ast.builder.intern("读n");
            method.tag = 0x04000002u;
            method.owner = 0x49010001u;
            method.ret_type = kInt;
            const std::vector<ast::StmtId> method_body = {
                ast.var_return(0x15010001u, name_n)};
            method.body = ast.block(method_body);
            program.methods.push_back(method);

            ast::Method derived;
            derived.name = ast.builder.intern("读n");
            derived.tag = 0x04000003u;
            derived.owner = 0x49010002u;
            derived.ret_type = kInt;
            const std::vector<ast::StmtId> derived_body = {ast.int_return()};
            derived.body = ast.block(derived_body);
            program.methods.push_back(derived);
        }

        bind::BindOptions options;
        options.source_name = "c26_module_member.e";
        options.imported_method_tags = {0x04000002u, 0x04000003u};
        options.module_member_tags = {0x15010001u, 0x15010002u};
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("c26 member 10008: " + checked.status().to_string());
        }
        const bind::BindResult& result = checked.value();
        if (result.count("ECL_10008") != 3 || result.stats.errors != 3 ||
            result.count("ECL_10006") != 0 ||
            result.count("BIND_NOT_FOUND") != 0) {
            return fail("c26 member 10008: 10008=" +
                        std::to_string(result.count("ECL_10008")) +
                        " errors=" + std::to_string(result.stats.errors) +
                        " detail=" + c26_detail(result));
        }
        bool message_ok = false;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (diagnostic.code != "ECL_10008") continue;
            if (diagnostic.message != "指定的成员名称“”未找到。" ||
                diagnostic.file != "c26_module_member.e" ||
                diagnostic.line < 10 || diagnostic.line > 12) {
                return fail("c26 member 10008: 诊断位置/文案不符 " +
                            diagnostic.file + ":" +
                            std::to_string(diagnostic.line) + " " +
                            diagnostic.message);
            }
            message_ok = true;
        }
        if (!message_ok) return fail("c26 member 10008: 未报 10008");

        // `.e exe` 通路（check_returns_with_libraries）同一份 AST 也要拒绝。
        bind::BindResult exe_checked;
        bind::check_returns_with_libraries(program, options, exe_checked);
        if (exe_checked.count("ECL_10008") != 3 ||
            exe_checked.stats.errors != 3) {
            return fail("c26 member 10008 exe: 10008=" +
                        std::to_string(exe_checked.count("ECL_10008")) +
                        " errors=" + std::to_string(exe_checked.stats.errors) +
                        " detail=" + c26_detail(exe_checked));
        }
    }
    // 2) 无源码类继承（any_ancestor_members=0）：全工程只有模块类成员
    //    引用时也必须扫描（b26 §4 P1 要求放宽的全局早退）。
    {
        ast::Program program;
        C26AstHelpers ast(program);
        program.libraries.push_back(ast.builder.intern("krnln"));
        const ast::StringId name_n = ast.builder.intern("n");
        ast::VarDecl member;
        member.name = name_n;
        member.tag = 0x15010001u;
        member.type = kInt;
        program.vars.push_back(member);
        ast::VarDecl local;
        local.name = ast.builder.intern("b");
        local.tag = 0x25010001u;
        local.type = 0x49010001u;
        program.vars.push_back(local);
        ast::Assembly base;
        base.name = ast.builder.intern("模块基");
        base.tag = 0x49010001u;
        base.members = ast::Range{0, 1};
        program.assemblies.push_back(base);
        ast::Assembly main;
        main.name = ast.builder.intern("main");
        main.tag = 0x09000001u;
        program.assemblies.push_back(main);

        const std::vector<ast::StmtId> body = {
            ast.member_assign(0x49010001u, 0x15010001u, name_n, 20),
            ast.int_return()};
        ast::Method startup;
        startup.name = ast.builder.intern("_启动子程序");
        startup.tag = 0x04000001u;
        startup.owner = 0x09000001u;
        startup.ret_type = kInt;
        startup.body = ast.block(body);
        program.methods.push_back(startup);

        bind::BindOptions options;
        options.source_name = "c26_module_member_noinh.e";
        options.module_member_tags = {0x15010001u};
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("c26 member no-inherit: " +
                        checked.status().to_string());
        }
        if (checked.value().count("ECL_10008") != 1 ||
            checked.value().stats.errors != 1) {
            return fail("c26 member no-inherit: 10008=" +
                        std::to_string(checked.value().count("ECL_10008")) +
                        " errors=" +
                        std::to_string(checked.value().stats.errors) +
                        " detail=" + c26_detail(checked.value()));
        }
    }
    return {};
}

// C26-1/P2：悬空成员 TAG（t2e 产物 0x15E0xxxx）在接收者解析到 0x49 类
// 程序集时按 ECL 10008 诊断（空成员名、带位置），不再落 BIND_NOT_FOUND。
Status test_c26_dangling_member_10008() {
    constexpr std::uint32_t kInt = 0x00000002u;
    ast::Program program;
    C26AstHelpers ast(program);
    program.libraries.push_back(ast.builder.intern("krnln"));
    ast::VarDecl local;
    local.name = ast.builder.intern("b");
    local.tag = 0x25010001u;
    local.type = 0x49010001u;
    program.vars.push_back(local);
    ast::Assembly module_class;
    module_class.name = ast.builder.intern("模块基");
    module_class.tag = 0x49010001u;
    program.assemblies.push_back(module_class);
    ast::Assembly main;
    main.name = ast.builder.intern("main");
    main.tag = 0x09000001u;
    program.assemblies.push_back(main);

    const std::vector<ast::StmtId> body = {
        ast.member_assign(0x49010001u, 0x15E0BEEFu,
                          ast.builder.intern("m_value"), 21),
        ast.int_return()};
    ast::Method startup;
    startup.name = ast.builder.intern("_启动子程序");
    startup.tag = 0x04000001u;
    startup.owner = 0x09000001u;
    startup.ret_type = kInt;
    startup.body = ast.block(body);
    program.methods.push_back(startup);

    bind::BindOptions options;
    options.source_name = "c26_dangling_member.e";
    auto checked = bind::check_bound_program(program, options);
    if (!checked.ok()) {
        return fail("c26 dangling member: " + checked.status().to_string());
    }
    const bind::BindResult& result = checked.value();
    if (result.count("ECL_10008") != 1 ||
        result.count("BIND_NOT_FOUND") != 0 || result.stats.errors != 1) {
        return fail("c26 dangling member: 10008=" +
                    std::to_string(result.count("ECL_10008")) +
                    " not_found=" +
                    std::to_string(result.count("BIND_NOT_FOUND")) +
                    " detail=" + c26_detail(result));
    }
    const bind::BindDiagnostic& diagnostic = result.diagnostics.front();
    if (diagnostic.message != "指定的成员名称“”未找到。" ||
        diagnostic.file != "c26_dangling_member.e" || diagnostic.line != 21 ||
        diagnostic.column != 5) {
        return fail("c26 dangling member: 诊断位置/文案不符 " +
                    diagnostic.file + ":" + std::to_string(diagnostic.line) +
                    ":" + std::to_string(diagnostic.column) + " " +
                    diagnostic.message);
    }
    return {};
}

// C26-1：合法继承协变（模块类目标 ← 本地派生类源：赋值/参数/返回）不得
// 因 10008 规则收紧（不碰 class_compatible）。
Status test_c26_module_class_covariance_ok() {
    constexpr std::uint32_t kInt = 0x00000002u;
    ast::Program program;
    C26AstHelpers ast(program);
    program.libraries.push_back(ast.builder.intern("krnln"));
    const ast::StringId name_d2 = ast.builder.intern("d2");
    ast::VarDecl param;
    param.name = ast.builder.intern("p");
    param.tag = 0x25010001u;
    param.type = 0x49010001u;  // 模块类
    program.vars.push_back(param);
    ast::VarDecl local;
    local.name = ast.builder.intern("d");
    local.tag = 0x25010002u;
    local.type = 0x49020001u;  // 本地派生类
    program.vars.push_back(local);
    ast::VarDecl target;
    target.name = ast.builder.intern("b");
    target.tag = 0x25010003u;
    target.type = 0x49010001u;  // 模块类
    program.vars.push_back(target);
    ast::VarDecl member;
    member.name = name_d2;
    member.tag = 0x15020001u;
    member.type = kInt;
    program.vars.push_back(member);

    ast::Assembly module_base;
    module_base.name = ast.builder.intern("模块基");
    module_base.tag = 0x49010001u;
    program.assemblies.push_back(module_base);
    ast::Assembly derived;
    derived.name = ast.builder.intern("子");
    derived.tag = 0x49020001u;
    derived.base = 0x49010001u;
    derived.members = ast::Range{3, 1};
    program.assemblies.push_back(derived);
    ast::Assembly main;
    main.name = ast.builder.intern("main");
    main.tag = 0x09000001u;
    program.assemblies.push_back(main);

    // 赋值：b（模块基）＝ d（子）。
    const auto var_expr = [&](std::uint32_t tag, ast::StringId name) {
        ast::Ref ref;
        ref.kind = ast::RefKind::Variable;
        ref.tag = tag;
        ref.bound = 1;
        ref.name = name;
        const ast::RefId ref_id = ast.builder.add_ref(ref);
        ast::Expr expr;
        expr.kind = ast::ExprKind::RefExpr;
        expr.ref = ref_id;
        return ast.builder.add_expr(expr);
    };
    ast::Stmt assign;
    assign.kind = ast::StmtKind::Assign;
    assign.expr_a = var_expr(0x25010003u, target.name);
    assign.expr_b = var_expr(0x25010002u, local.name);
    const ast::StmtId assign_id = ast.builder.add_stmt(assign);

    // 参数：收参 (d)，形参类型为模块基。
    ast::Ref method_ref;
    method_ref.kind = ast::RefKind::Method;
    method_ref.lib = 0xFFFEu;
    method_ref.tag = 0x04000001u;
    method_ref.bound = 1;
    method_ref.name = ast.builder.intern("收参");
    const ast::RefId method_ref_id = ast.builder.add_ref(method_ref);
    const ast::ExprId arg = var_expr(0x25010002u, local.name);
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = method_ref_id;
    call.kids = ast.builder.add_expr_children(
        std::span<const ast::ExprId>(&arg, 1));
    const ast::StmtId call_id = ast.builder.add_stmt(call);

    // 返回：返基 () → 模块基。
    ast::Ref ret_ref;
    ret_ref.kind = ast::RefKind::Method;
    ret_ref.lib = 0xFFFEu;
    ret_ref.tag = 0x04000002u;
    ret_ref.bound = 1;
    ret_ref.name = ast.builder.intern("返基");
    const ast::RefId ret_ref_id = ast.builder.add_ref(ret_ref);
    ast::Expr call_expr;
    call_expr.kind = ast::ExprKind::CallExpr;
    call_expr.ref = ret_ref_id;
    const ast::ExprId ret_value = ast.builder.add_expr(call_expr);
    ast::Stmt assign_ret;
    assign_ret.kind = ast::StmtKind::Assign;
    assign_ret.expr_a = var_expr(0x25010003u, target.name);
    assign_ret.expr_b = ret_value;
    const ast::StmtId assign_ret_id = ast.builder.add_stmt(assign_ret);

    ast::Method receiver;
    receiver.name = ast.builder.intern("收参");
    receiver.tag = 0x04000001u;
    receiver.owner = 0x09000001u;
    receiver.ret_type = kInt;
    receiver.params = ast::Range{0, 1};
    const std::vector<ast::StmtId> receiver_body = {ast.int_return()};
    receiver.body = ast.block(receiver_body);
    program.methods.push_back(receiver);

    ast::Method provider;
    provider.name = ast.builder.intern("返基");
    provider.tag = 0x04000002u;
    provider.owner = 0x09000001u;
    provider.ret_type = 0x49010001u;
    const ast::ExprId local_expr = var_expr(0x25010002u, local.name);
    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    ret.expr_a = local_expr;
    const std::vector<ast::StmtId> provider_body = {
        ast.builder.add_stmt(ret)};
    provider.body = ast.block(provider_body);
    program.methods.push_back(provider);

    ast::Method startup;
    startup.name = ast.builder.intern("_启动子程序");
    startup.tag = 0x04000003u;
    startup.owner = 0x09000001u;
    startup.ret_type = kInt;
    const std::vector<ast::StmtId> body = {assign_id, call_id, assign_ret_id,
                                           ast.int_return()};
    startup.body = ast.block(body);
    program.methods.push_back(startup);

    bind::BindOptions options;
    options.source_name = "c26_covariance.e";
    bind::BindResult checked;
    bind::check_returns_with_libraries(program, options, checked);
    if (checked.count("ECL_10008") != 0 || checked.count("ECL_10044") != 0 ||
        checked.stats.errors != 0) {
        return fail("c26 covariance: errors=" +
                    std::to_string(checked.stats.errors) + " detail=" +
                    c26_detail(checked));
    }
    auto bound_checked = bind::check_bound_program(program, options);
    if (!bound_checked.ok() || bound_checked.value().stats.errors != 0) {
        return fail("c26 covariance bind: errors=" +
                    std::to_string(bound_checked.value().stats.errors) +
                    " detail=" + c26_detail(bound_checked.value()));
    }
    return {};
}

// C27-1/P4：本地类继承导入模块类时，方法体里的裸名访问按 ECL 10006
// （不是通用 BIND_NOT_FOUND）。可证子集：owner 的 base 链命中 0x0C 模块
// 记录的 0x49 类区间，裸 Variable ref 落在类成员 TAG 空间（0x15/0x35）且
// 无源码声明层。模块方法/继承方法读自己成员（导入方法整体跳过）、模块
// 公共方法调用、源码类自有成员/局部/参数/全局裸名都必须保持 0。
Status test_c27_module_bare_10006() {
    constexpr std::uint32_t kInt = 0x00000002u;
    ast::Program program;
    C26AstHelpers ast(program);
    program.libraries.push_back(ast.builder.intern("krnln"));

    const auto add_var = [&](ast::StringId name, std::uint32_t tag) {
        ast::VarDecl var;
        var.name = name;
        var.tag = tag;
        var.type = kInt;
        program.vars.push_back(var);
    };
    add_var(ast.builder.intern("n"), 0x15010001u);  // 模块类成员
    add_var(ast.builder.intern("p"), 0x15020001u);  // 源码类自有成员
    add_var(ast.builder.intern("l"), 0x25020001u);  // 局部变量
    add_var(ast.builder.intern("g"), 0x05000001u);  // 全局变量
    program.globals = ast::Range{3, 1};

    const auto add_assembly = [&](ast::StringId name, std::uint32_t tag,
                                  std::uint32_t base, ast::Range members) {
        ast::Assembly assembly;
        assembly.name = name;
        assembly.tag = tag;
        assembly.base = base;
        assembly.members = members;
        program.assemblies.push_back(assembly);
    };
    add_assembly(ast.builder.intern("main"), 0x09000001u, 0, ast::Range{0, 0});
    // 消费者 `.e` 里的模块类声明桩：0 个程序集变量（b26 §3.2）。
    add_assembly(ast.builder.intern("模块基"), 0x49E00001u, 0,
                 ast::Range{0, 0});
    add_assembly(ast.builder.intern("子"), 0x49020001u, 0x49E00001u,
                 ast::Range{1, 1});

    // 裸名 Return：ref/expr/stmt 都带 line，验证诊断位置。
    const auto bare_return = [&](std::uint32_t tag, ast::StringId name,
                                 std::uint32_t line) {
        ast::SourceLoc loc;
        loc.line = line;
        loc.column = 5;
        ast::Ref ref;
        ref.kind = ast::RefKind::Variable;
        ref.tag = tag;
        ref.bound = 1;
        ref.name = name;
        const ast::RefId ref_id = ast.builder.add_ref(ref, loc);
        ast::Expr expr;
        expr.kind = ast::ExprKind::RefExpr;
        expr.ref = ref_id;
        expr.loc = loc;
        expr.offset = line;
        const ast::ExprId value = ast.builder.add_expr(expr);
        ast::Stmt ret;
        ret.kind = ast::StmtKind::Return;
        ret.expr_a = value;
        ret.loc = loc;
        return ast.builder.add_stmt(ret);
    };
    const auto add_method = [&](ast::StringId name, std::uint32_t tag,
                                std::uint32_t owner,
                                const std::vector<ast::StmtId>& body) {
        ast::Method method;
        method.name = name;
        method.tag = tag;
        method.owner = owner;
        method.ret_type = kInt;
        method.body = ast.block(body);
        program.methods.push_back(method);
    };

    // 模块公共方法调用（方法引用 RefKind::Method）在本地派生类方法里：0。
    ast::Ref call_ref;
    call_ref.kind = ast::RefKind::Method;
    call_ref.lib = 0xFFFEu;
    call_ref.tag = 0x04000004u;
    call_ref.bound = 1;
    call_ref.name = ast.builder.intern("模块公共");
    const ast::RefId call_ref_id = ast.builder.add_ref(call_ref);
    ast::Stmt call_stmt;
    call_stmt.kind = ast::StmtKind::CallStmt;
    call_stmt.ref = call_ref_id;
    const ast::StmtId call_id = ast.builder.add_stmt(call_stmt);
    add_method(ast.builder.intern("_启动子程序"), 0x04000001u, 0x09000001u,
               {ast.int_return()});
    add_method(ast.builder.intern("调模块"), 0x04000008u, 0x49020001u,
               {call_id, ast.int_return()});
    // 1) 本地类方法体裸名 → 10006。
    add_method(ast.builder.intern("试"), 0x04000002u, 0x49020001u,
               {bare_return(0x15E00007u, 0, 30)});
    // 2) 模块方法读自己的成员：导入方法整体跳过 → 0。
    add_method(ast.builder.intern("读n"), 0x04000003u, 0x49E00001u,
               {bare_return(0x15010001u, ast.builder.intern("n"), 40)});
    add_method(ast.builder.intern("模块公共"), 0x04000004u, 0x49E00001u,
               {ast.int_return()});
    // 3) 源码类自有成员/局部/全局裸名 → 0。
    add_method(ast.builder.intern("读自有"), 0x04000005u, 0x49020001u,
               {bare_return(0x15020001u, ast.builder.intern("p"), 50)});
    add_method(ast.builder.intern("读局部"), 0x04000006u, 0x49020001u,
               {bare_return(0x25020001u, ast.builder.intern("l"), 60)});
    add_method(ast.builder.intern("读全局"), 0x04000007u, 0x49020001u,
               {bare_return(0x05000001u, ast.builder.intern("g"), 70)});
    // 4) 覆盖链克隆的模块基方法挂到源码类 owner：按导入方法跳过 → 0。
    add_method(ast.builder.intern("继承读n"), 0x04000009u, 0x49020001u,
               {bare_return(0x15010001u, ast.builder.intern("n"), 80)});

    // 0x0C 模块记录：模块类 模块基 在消费者空间的 0x49 区间。
    model::ModuleInfo info;
    model::ModuleRecord record;
    record.name = "mod2";
    record.spaces.push_back(model::ModuleSpace{0x49E00001u, 1u});
    info.modules.modules.push_back(record);
    model::ModuleInfoScope scope(&info);

    bind::BindOptions options;
    options.source_name = "c27_module_bare.e";
    options.imported_method_tags = {0x04000003u, 0x04000009u};

    const auto verify = [&](const char* path, const bind::BindResult& result) {
        if (result.count("ECL_10006") != 1 || result.stats.errors != 1 ||
            result.count("BIND_NOT_FOUND") != 0 ||
            result.count("ECL_10008") != 0) {
            return fail(std::string("c27 bare 10006 ") + path + ": 10006=" +
                        std::to_string(result.count("ECL_10006")) +
                        " errors=" + std::to_string(result.stats.errors) +
                        " detail=" + c26_detail(result));
        }
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (diagnostic.code != "ECL_10006") continue;
            if (diagnostic.message != "指定变量名称“”未找到。" ||
                diagnostic.file != "c27_module_bare.e" ||
                diagnostic.line != 30 || diagnostic.column != 5) {
                return fail(std::string("c27 bare 10006 ") + path +
                            ": 诊断位置/文案不符 " + diagnostic.file + ":" +
                            std::to_string(diagnostic.line) + ":" +
                            std::to_string(diagnostic.column) + " " +
                            diagnostic.message);
            }
        }
        return Status{};
    };

    // `.e check` 通路：已被 10006 诊断的裸名不再报 BIND_NOT_FOUND。
    auto checked = bind::check_bound_program(program, options);
    if (!checked.ok()) {
        return fail("c27 bare check: " + checked.status().to_string());
    }
    if (auto status = verify("check", checked.value()); !status.ok()) {
        return status;
    }
    // `.e exe` 通路（check_returns_with_libraries）同一份 AST 也报 10006。
    bind::BindResult exe_checked;
    bind::check_returns_with_libraries(program, options, exe_checked);
    if (auto status = verify("exe", exe_checked); !status.ok()) {
        return status;
    }
    return {};
}

// C41-1b：e2t 的 `短名:<十进制命令序号>`（平调用/成员调用）与
// `#常量<packed>`（无名库常量）都必须绑定到真实库表项。
Status test_c41_numeric_library_bind() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过。
    }
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("c41libnum")},
        {"代码/main.static.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".数据类型 对象\n"
         ".成员 值, 整数型\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 s, 文本型\n"
         ".局部变量 o, 对象\n"
         "    s ＝ krnln:90 (“x”)\n"
         "    o.krnln:585 ()\n"
         "    s ＝ #常量262145 ＋ #常量65537\n"
         "    标准输出 (, s)\n"
         "    返回 (0)\n"},
    };
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    Status status = w10b_parse_and_bind(directory, project, result, bind_ms);
    remove_directory_tree(directory);
    if (!status.ok()) return status;
    if (result.stats.errors != 0) {
        return fail("c41 lib numeric: errors=" +
                    std::to_string(result.stats.errors) + " detail=" +
                    c26_detail(result));
    }
    const auto count_ref = [&](ast::RefKind kind, std::uint16_t lib,
                               std::uint32_t tag) {
        std::size_t count = 0;
        for (const ast::Ref& ref : project.program.arena.refs) {
            if (ref.bound != 0 && ref.kind == kind && ref.lib == lib &&
                ref.tag == tag) {
                ++count;
            }
        }
        return count;
    };
    const std::size_t flat = count_ref(ast::RefKind::Core, 0, 90);
    const std::size_t member = count_ref(ast::RefKind::Core, 0, 585);
    const std::size_t newline = count_ref(ast::RefKind::LibConst, 0, 3);
    const std::size_t quote = count_ref(ast::RefKind::LibConst, 0, 0);
    if (flat != 1 || member != 1 || newline != 1 || quote != 1) {
        return fail("c41 lib numeric: flat=" + std::to_string(flat) +
                    " member=" + std::to_string(member) +
                    " newline=" + std::to_string(newline) +
                    " quote=" + std::to_string(quote));
    }
    return {};
}

// C41-1b 负例：库不存在/序号越界/平调用成员命令/常量序号无效都必须保留
// 明确诊断，不能静默绑定到别的目标。
Status test_c41_numeric_library_negative() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("c41libbad")},
        {"代码/main.static.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 s, 文本型\n"
         "    krnln:9999 ()\n"
         "    nosuchlib:1 ()\n"
         "    krnln:585 ()\n"
         "    s ＝ #常量0\n"
         "    返回 (0)\n"},
    };
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    Status status = w10b_parse_and_bind(directory, project, result, bind_ms);
    remove_directory_tree(directory);
    if (!status.ok()) return status;
    const auto reason_of = [&](std::string_view name) -> std::string {
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (diagnostic.name == name) return diagnostic.reason;
        }
        return {};
    };
    if (result.stats.errors != 4) {
        return fail("c41 lib bad: errors=" +
                    std::to_string(result.stats.errors) + " detail=" +
                    c26_detail(result));
    }
    for (const char* name : {"krnln:9999", "nosuchlib:1"}) {
        if (reason_of(name).empty()) {
            return fail(std::string("c41 lib bad: 缺少诊断 ") + name);
        }
    }
    if (reason_of("krnln:585").find("成员命令需要显式接收者") ==
        std::string::npos) {
        return fail("c41 lib bad: 平调用成员命令诊断不符: " +
                    reason_of("krnln:585"));
    }
    if (reason_of("常量0").find("支持库常量序号无效") == std::string::npos) {
        return fail("c41 lib bad: 常量序号诊断不符: " +
                    reason_of("常量0"));
    }
    for (const ast::Ref& ref : project.program.arena.refs) {
        if (ref.bound == 0) continue;
        if (ref.tag == 9999u || (ref.lib == 65535u && ref.tag == 1u)) {
            return fail("c41 lib bad: 无效库引用被静默绑定");
        }
    }
    return {};
}

// B101f：数值 `－/×/÷` 的静态结果类型与 ECL/codegen 一致为双精度小数型。
// ECL 1.2.5.7 实测 `b ＝ 1 － 1` 报
// `错误(10044): 不能将“双精度小数型”数据转换到“逻辑型”数据。`
// （tmp/b99plus；此前 ecxx 报“整数型”，码值/rc 一致但源类型文案不同）。
Status test_b101f_numeric_result_double() {
    constexpr std::uint16_t kOpMul = 15;
    constexpr std::uint16_t kOpDiv = 16;
    constexpr std::uint16_t kOpSub = 20;
    ast::Program program;
    C26AstHelpers ast(program);
    ast::AstBuilder& builder = ast.builder;
    program.libraries.push_back(builder.intern("krnln"));
    const auto add_bool = [&](ast::StringId name, std::uint32_t tag) {
        ast::VarDecl var;
        var.name = name;
        var.tag = tag;
        var.type = bind::kTypeBool;
        program.vars.push_back(var);
    };
    const ast::StringId name_b1 = builder.intern("b1");
    const ast::StringId name_b2 = builder.intern("b2");
    const ast::StringId name_b3 = builder.intern("b3");
    add_bool(name_b1, 0x25020101u);
    add_bool(name_b2, 0x25020102u);
    add_bool(name_b3, 0x25020103u);
    const auto literal_one = [&]() {
        ast::Expr expr;
        expr.kind = ast::ExprKind::Literal;
        expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
        expr.value = 1;
        return builder.add_expr(expr);
    };
    const auto binary_call = [&](std::uint16_t op) {
        ast::Ref ref;
        ref.kind = ast::RefKind::Core;
        ref.tag = op;
        ref.bound = 1;
        ref.name = builder.intern("op");
        ast::Expr call;
        call.kind = ast::ExprKind::CallExpr;
        call.ref = builder.add_ref(ref);
        const ast::ExprId kids[2] = {literal_one(), literal_one()};
        call.kids = builder.add_expr_children(kids);
        return builder.add_expr(call);
    };
    const auto assign_bool = [&](std::uint32_t tag, ast::StringId name,
                                 std::uint16_t op) {
        ast::Ref var;
        var.kind = ast::RefKind::Variable;
        var.tag = tag;
        var.bound = 1;
        var.name = name;
        ast::Expr lhs;
        lhs.kind = ast::ExprKind::RefExpr;
        lhs.ref = builder.add_ref(var);
        ast::Stmt assign;
        assign.kind = ast::StmtKind::Assign;
        assign.expr_a = builder.add_expr(lhs);
        assign.expr_b = binary_call(op);
        return builder.add_stmt(assign);
    };
    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = 0x04020101u;
    startup.ret_type = bind::kTypeInt;
    startup.locals = ast::Range{0, 3};
    const std::vector<ast::StmtId> body = {
        assign_bool(0x25020101u, name_b1, kOpSub),
        assign_bool(0x25020102u, name_b2, kOpMul),
        assign_bool(0x25020103u, name_b3, kOpDiv),
        ast.int_return()};
    startup.body = ast.block(body);
    program.methods.push_back(startup);

    bind::ReturnCheckOptions options;
    options.source_name = "b101f_numeric_result.e";
    bind::BindResult result;
    bind::check_returns(program, options, result);
    const std::size_t mismatch = result.count(bind::kReturnTypeMismatchCode);
    const std::string double_msg =
        "不能将“双精度小数型”数据转换到“逻辑型”数据。";
    if (result.stats.errors != 3 || mismatch != 3) {
        return fail("b101f_numeric_result: errors=" +
                    std::to_string(result.stats.errors) + " 10044=" +
                    std::to_string(mismatch) + " detail=" +
                    c26_detail(result));
    }
    std::size_t double_count = 0;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code != bind::kReturnTypeMismatchCode) continue;
        if (diagnostic.message.find(double_msg) == std::string::npos) {
            return fail("b101f_numeric_result: 源类型不是双精度小数型: " +
                        diagnostic.message);
        }
        ++double_count;
    }
    if (double_count != 3) {
        return fail("b101f_numeric_result: 双精度文案数=" +
                    std::to_string(double_count));
    }
    return {};
}

// B101e：`是否为空(通用型)` 在 bind/check 阶段报 ECL 10051。
// codegen（emit_inline_is_missing）此前已按 ECL 报 10051，check 仍 rc=0；
// 这里补齐 bind 侧。对照：`参考 整数型 可空` 的 是否为空 ECL 接受。
Status test_b101e_isempty_all_bind() {
    const auto run_check = [](const std::string& directory) {
        return run_cli({"check", directory});
    };
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> all_files = {
        {"配置.config.json", w10b_config("b101e-isempty-all")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         ".参数 a, 通用型\n"
         ".局部变量 ok, 逻辑型\n"
         "    ok ＝ 是否为空 (a)\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(all_files, directory); !status.ok()) {
        return status;
    }
    const CliResult all_checked = run_check(directory);
    remove_directory_tree(directory);
    if (all_checked.code != 1 ||
        all_checked.out.find("ECL_10051") == std::string::npos ||
        all_checked.out.find("“是否为空”库命令的参数“欲测试的参数变量”") ==
            std::string::npos) {
        return fail("b101e_isempty_all_bind: rc=" +
                    std::to_string(all_checked.code) + " out=" +
                    all_checked.out + " err=" + all_checked.err);
    }

    // 对照：可空整数参考参数读取存在标志是合法用法（rc=0，无 10051）。
    std::string control_directory;
    const std::vector<std::pair<std::string, std::string>> control_files = {
        {"配置.config.json", w10b_config("b101e-isempty-int")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 f\n"
         ".参数 a, 整数型, 参考 可空\n"
         ".局部变量 ok, 逻辑型\n"
         "    ok ＝ 是否为空 (a)\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 x, 整数型\n"
         "    f (x)\n"
         "    返回 (0)\n"}};
    if (auto status =
            w10b_make_project(control_files, control_directory);
        !status.ok()) {
        return status;
    }
    const CliResult control = run_check(control_directory);
    remove_directory_tree(control_directory);
    if (control.code != 0 ||
        control.out.find("ECL_10051") != std::string::npos) {
        return fail("b101e_isempty_all_bind: 可空整数对照 rc=" +
                    std::to_string(control.code) + " out=" + control.out +
                    " err=" + control.err);
    }
    return {};
}

// T4c：链式调用作接收者/成员基（CallKind::ChainMember，占位链基
// 0x0500FFFE，真实接收者/链基在 kids[0]）不得把接收者多算一个实参
// （ECL_10041）。ECL 对四个夹具均“程序代码编译成功”，check 须 errors=0。
Status test_t4c_chain_member_receiver_args() {
    const char* const fixtures[] = {
        "t4-member-call-chain", "t4-member-index-chain",
        "t4-member-indexexpr-chain", "t4-receiver-call-chain"};
    for (const char* name : fixtures) {
        const std::string path = common::path_join(
            w13b_repo_root(),
            std::string("tests/fixtures/") + name + "/project");
        if (!common::path_exists(path)) {
            return fail(std::string("t4c: 缺少 fixture ") + name);
        }
        const CliResult result = run_cli({"check", path});
        const std::string combined = result.out + result.err;
        if (result.code != 0 ||
            result.out.find("errors=0") == std::string::npos ||
            combined.find("ECL_10041") != std::string::npos) {
            return fail(std::string("t4c: ") + name + " rc=" +
                        std::to_string(result.code) + " out=" + result.out +
                        " err=" + result.err);
        }
    }
    return {};
}

// B101f：DLL 工程（程序类型 2）的公开导出方法即使未被调用也是检查根。
// 导出方法内 `参数 a, 参考 通用型` + `a ＝ 1` 在 ECL 报 10051；此前
// return_check 只从 `_启动子程序` 出发，导出方法不可达 → check rc=0。
// 对照：同一工程程序类型 1（非 DLL）导出方法不可达，不报。
Status test_b101f_dll_export_roots() {
    const auto make_files = [](int program_type) {
        const std::string config =
            "{\n"
            "    \"程序类型\": " + std::to_string(program_type) + ",\n"
            "    \"名称\": \"b101f_dll_export\",\n"
            "    \"支持库\": [\"krnln\"],\n"
            "    \"模块\": []\n"
            "}\n";
        return std::vector<std::pair<std::string, std::string>>{
            {"配置.config.json", config},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 程序集1\n"
             ".子程序 _启动子程序, 整数型\n"
             "    返回 (0)\n"
             ".子程序 导出方法, , 公开\n"
             ".参数 a, 通用型, 参考\n"
             "    a ＝ 1\n"}};
    };

    std::string dll_directory;
    if (auto status =
            w10b_make_project(make_files(2), dll_directory);
        !status.ok()) {
        return status;
    }
    // check（rc=1）与 exe（rc=3）都必须命中 10051。
    const CliResult dll_check = run_cli({"check", dll_directory});
    std::string exe_directory;
    if (auto status = w10b_make_project(make_files(2), exe_directory);
        !status.ok()) {
        remove_directory_tree(dll_directory);
        return status;
    }
    const std::string exe_path =
        common::path_join(exe_directory, "b101f_dll.exe");
    const CliResult dll_exe = run_cli({"exe", exe_directory, exe_path});
    remove_directory_tree(dll_directory);
    remove_directory_tree(exe_directory);
    if (dll_check.code != 1 ||
        dll_check.out.find("ECL_10051") == std::string::npos) {
        return fail("b101f_dll_export_roots: dll check rc=" +
                    std::to_string(dll_check.code) + " out=" +
                    dll_check.out);
    }
    if (dll_exe.code != 3 ||
        dll_exe.err.find("ECL_10051") == std::string::npos) {
        return fail("b101f_dll_export_roots: dll exe rc=" +
                    std::to_string(dll_exe.code) + " err=" + dll_exe.err);
    }

    std::string control_directory;
    if (auto status =
            w10b_make_project(make_files(1), control_directory);
        !status.ok()) {
        return status;
    }
    const CliResult control = run_cli({"check", control_directory});
    remove_directory_tree(control_directory);
    if (control.code != 0 ||
        control.out.find("ECL_10051") != std::string::npos) {
        return fail("b101f_dll_export_roots: 非 DLL 对照 rc=" +
                    std::to_string(control.code) + " out=" + control.out);
    }
    return {};
}

// ---------- B100 R6 Q1：编译根（精确 `_启动子程序` / 窗口事件） ----------
//
// ECL 1.2.5.7 实测（docs/reference/b100r6-reach-root-probes.md §Q1）：
//   根 = 精确名 `_启动子程序` + DLL 公开导出 + 被可达 `载入 (窗口X)` 引用的
//   窗口 X 的 0x0A/form 事件方法；普通公开/私有/类方法、未载入窗口的事件
//   方法、`启动子程序`（无下划线）都不是根。无 `_启动子程序` 时 ECL rc=0
//   （不检查任何方法体），旧实现错误回退方法 0。
Status test_b100r6_reachable_bfs_roots() {
    {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        ast::Method method;
        method.tag = 0x04010001u;
        method.name = builder.intern("启动子程序");  // 无下划线：不是根
        ast::Stmt empty;
        empty.kind = ast::StmtKind::Empty;
        method.body = builder.add_stmt(empty);
        program.methods.push_back(method);
        bind::ReturnCheckOptions options;
        const std::vector<std::uint8_t> reachable =
            bind::compute_reachable_methods(program, options);
        if (reachable.size() != 1 || reachable[0] != 0) {
            return fail("b100r6 reachable: 无 `_启动子程序` 仍产生根");
        }
    }

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    // `载入 (窗口X, , 真)` 的 CallStmt；返回包含该语句的 Block。
    const auto make_load_body = [&builder](std::uint32_t window_tag,
                                           ast::StringId window_name) {
        ast::Ref core;
        core.kind = ast::RefKind::Core;
        core.tag = 200;  // krnln `载入`
        const ast::RefId core_ref = builder.add_ref(core);
        ast::Ref window;
        window.kind = ast::RefKind::Window;
        window.tag = window_tag;
        window.name = window_name;
        const ast::RefId window_ref = builder.add_ref(window);
        ast::Expr window_expr;
        window_expr.kind = ast::ExprKind::RefExpr;
        window_expr.ref = window_ref;
        const ast::ExprId window_expr_id = builder.add_expr(window_expr);
        const ast::ExprId args[] = {window_expr_id};
        ast::Stmt call;
        call.kind = ast::StmtKind::CallStmt;
        call.ref = core_ref;
        call.kids = builder.add_expr_children(args);
        const ast::StmtId call_id = builder.add_stmt(call);
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        const ast::StmtId kids[] = {call_id};
        block.kids = builder.add_stmt_children(kids);
        return builder.add_stmt(block);
    };
    ast::Stmt empty;
    empty.kind = ast::StmtKind::Empty;
    // 0：启动方法（载入窗口1）；1：窗口1 事件方法；2：无调用点的公开方法
    // （它的 `载入(窗口2)` 不在可达图中，不得触发事件根查询）。
    ast::Method startup;
    startup.tag = 0x04010001u;
    startup.name = builder.intern("_启动子程序");
    startup.body =
        make_load_body(0x52010001u, builder.intern("窗口1"));
    program.methods.push_back(startup);
    ast::Method event_method;
    event_method.tag = 0x04010002u;
    event_method.name = builder.intern("_窗口1_创建完毕");
    event_method.body = builder.add_stmt(empty);
    program.methods.push_back(event_method);
    ast::Method public_method;
    public_method.tag = 0x04010003u;
    public_method.name = builder.intern("公开方法");
    public_method.body =
        make_load_body(0x52010002u, builder.intern("窗口2"));
    program.methods.push_back(public_method);

    std::vector<std::uint32_t> queried;
    bind::ReturnCheckOptions options;
    options.window_event_methods =
        [&queried](std::uint32_t tag,
                   std::string_view) -> std::vector<std::uint32_t> {
        queried.push_back(tag);
        if (tag == 0x52010001u) return {0x04010002u};
        return {};
    };
    const std::vector<std::uint8_t> reachable =
        bind::compute_reachable_methods(program, options);
    if (reachable.size() != 3 || reachable[0] == 0 || reachable[1] == 0 ||
        reachable[2] != 0) {
        return fail("b100r6 reachable: 载入窗口事件方法未成为根 / 公开方法误为根");
    }
    if (queried.size() != 1 || queried[0] != 0x52010001u) {
        return fail("b100r6 reachable: 不可达方法里的载入仍查询窗口事件");
    }
    return {};
}

// 窗口工程：`事件` 绑定 `_窗口1_创建完毕`（方法体内 `i ＝ t` 文本→整数，
// ECL 10044）。`startup_body` 决定启动方法是否 `载入 (窗口1)`。
std::vector<std::pair<std::string, std::string>> b100r6_window_files(
    const std::string& startup_body,
    const std::string& extra_methods = {}) {
    const std::string form =
        "{\n"
        "    \"组件类型\": \"窗口\",\n"
        "    \"名称\": \"窗口1\",\n"
        "    \"绑定程序集\": \"窗口程序集_窗口1\",\n"
        "    \"高度\": 200,\n"
        "    \"宽度\": 300,\n"
        "    \"左边\": 10,\n"
        "    \"顶边\": 10,\n"
        "    \"事件\": {\"创建完毕\": \"_窗口1_创建完毕\"},\n"
        "    \"子控件\": []\n"
        "}\n";
    return {
        {"配置.config.json",
         "{\n"
         "    \"程序类型\": 0,\n"
         "    \"名称\": \"b100r6_window\",\n"
         "    \"支持库\": [\"krnln\"],\n"
         "    \"模块\": []\n"
         "}\n"},
        {"代码/程序集1.static.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 程序集1\n"
         ".子程序 _启动子程序, 整数型\n" +
             startup_body + "    返回 (0)\n" + extra_methods},
        {"代码/窗口程序集_窗口1.form.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 窗口程序集_窗口1\n"
         ".子程序 _窗口1_创建完毕\n"
         "    .局部变量 i, 整数型\n"
         "    .局部变量 t, 文本型\n"
         "    i ＝ t\n"},
        {"窗口/窗口1.form.json", form},
    };
}

// 被可达 `载入` 引用的窗口事件方法必须检查：txt check、`.e check`、
// `.e exe` 三条通路都与 ECL 一致（10044 / rc 1 / rc 3）。
Status test_b100r6_window_load_event_root() {
    std::string directory;
    if (auto status = w10b_make_project(
            b100r6_window_files("    载入 (窗口1, , 真)\n"), directory);
        !status.ok()) {
        return status;
    }
    const CliResult txt_check = run_cli({"check", directory});
    const std::string e_path = common::path_join(directory, "winload.e");
    const CliResult t2e = run_cli({"t2e", directory, e_path});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("b100r6 window load: t2e code=" +
                    std::to_string(t2e.code) + " err=" + t2e.err);
    }
    const CliResult e_check = run_cli({"check", e_path});
    const std::string exe_path = common::path_join(directory, "winload.exe");
    const CliResult e_exe = run_cli({"exe", e_path, exe_path});
    remove_directory_tree(directory);
    if (txt_check.code != 1 ||
        txt_check.out.find("ECL_10044") == std::string::npos) {
        return fail("b100r6 window load: txt check rc=" +
                    std::to_string(txt_check.code) + " out=" + txt_check.out);
    }
    if (e_check.code != 1 ||
        e_check.out.find("ECL_10044") == std::string::npos) {
        return fail("b100r6 window load: .e check rc=" +
                    std::to_string(e_check.code) + " out=" + e_check.out);
    }
    if (e_exe.code != 3 ||
        e_exe.err.find("ECL_10044") == std::string::npos) {
        return fail("b100r6 window load: .e exe rc=" +
                    std::to_string(e_exe.code) + " err=" + e_exe.err);
    }
    return {};
}

// 未 `载入` 的窗口事件方法不是根（RC=0，无 10044）；不可达方法里的
// `载入` 也不触发事件根。
Status test_b100r6_unloaded_window_event_not_root() {
    for (const auto& files :
         {b100r6_window_files(""),
          b100r6_window_files(
              "",
              ".子程序 辅助\n"
              "    载入 (窗口1, , 真)\n")}) {
        std::string directory;
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        const CliResult txt_check = run_cli({"check", directory});
        const std::string e_path = common::path_join(directory, "noload.e");
        const CliResult t2e = run_cli({"t2e", directory, e_path});
        const CliResult e_check =
            t2e.code == 0 ? run_cli({"check", e_path}) : CliResult{};
        remove_directory_tree(directory);
        if (t2e.code != 0) {
            return fail("b100r6 window noload: t2e code=" +
                        std::to_string(t2e.code) + " err=" + t2e.err);
        }
        if (txt_check.code != 0 ||
            txt_check.out.find("ECL_10044") != std::string::npos) {
            return fail("b100r6 window noload: txt check rc=" +
                        std::to_string(txt_check.code) + " out=" +
                        txt_check.out);
        }
        if (e_check.code != 0 ||
            e_check.out.find("ECL_10044") != std::string::npos) {
            return fail("b100r6 window noload: .e check rc=" +
                        std::to_string(e_check.code) + " out=" + e_check.out);
        }
    }
    return {};
}

// 10022（返回值完备性）只在“被编译的调用/取址点”生效：窗口事件方法自身
// 声明了返回类型但分支不完整时 ECL 不报（未调用）；事件方法**调用**的方法
// 仍报 10022（tmp/b100r6 q1j/q1l）。
Status test_b100r6_event_completeness_scope() {
    const auto make_files = [](const std::string& close_event,
                               const std::string& extra) {
        auto files = b100r6_window_files("    载入 (窗口1, , 真)\n");
        files[1].second += extra;
        // form 绑定了 `_窗口1_创建完毕`，必须存在；关闭事件由方法名扫描
        // （`_窗口1_可否被关闭`）绑定到窗口自身事件表。
        files[2].second = ".版本 2\n"
                          ".支持库 krnln\n"
                          ".程序集 窗口程序集_窗口1\n"
                          ".子程序 _窗口1_创建完毕\n"
                          "    .局部变量 i, 整数型\n"
                          "    i ＝ 1\n" +
                          close_event;
        return files;
    };
    const std::string incomplete =
        "    .如果真 (1 ＝ 1)\n"
        "        返回 (假)\n"
        "    .如果真结束\n";
    {
        // 事件方法自身不完整：不报 10022。
        std::string directory;
        if (auto status = w10b_make_project(
                make_files(".子程序 _窗口1_可否被关闭, 逻辑型\n" + incomplete,
                           ""),
                directory);
            !status.ok()) {
            return status;
        }
        const CliResult txt_check = run_cli({"check", directory});
        const std::string e_path = common::path_join(directory, "ev.e");
        const CliResult t2e = run_cli({"t2e", directory, e_path});
        const CliResult e_check =
            t2e.code == 0 ? run_cli({"check", e_path}) : CliResult{};
        remove_directory_tree(directory);
        if (t2e.code != 0 || txt_check.code != 0 ||
            txt_check.out.find("ECL_10022") != std::string::npos ||
            e_check.code != 0 ||
            e_check.out.find("ECL_10022") != std::string::npos) {
            return fail("b100r6 completeness: 窗口事件方法自身误报 10022");
        }
    }
    {
        // 事件方法调用的不完整方法：仍报 10022（同程序集，避免 txt 路径
        // 跨程序集私有名解析差异）。
        std::string directory;
        if (auto status = w10b_make_project(
                make_files(".子程序 _窗口1_可否被关闭, 逻辑型\n"
                           "    辅助 ()\n"
                           "    返回 (真)\n"
                           ".子程序 辅助, 逻辑型\n" +
                               incomplete,
                           ""),
                directory);
            !status.ok()) {
            return status;
        }
        const CliResult txt_check = run_cli({"check", directory});
        remove_directory_tree(directory);
        if (txt_check.code != 1 ||
            txt_check.out.find("ECL_10022") == std::string::npos) {
            return fail("b100r6 completeness: 事件调用的不完整方法未报 10022 rc=" +
                        std::to_string(txt_check.code) + " out=" +
                        txt_check.out);
        }
    }
    return {};
}

// B125：IDE 消费者把继承方法也写成派生类 19B 声明桩，导入器按继承链把
// 模块祖先类的实现体填进派生桩。ECL 名称连接按实现体**实际声明类**的
// 直接成员表解析裸名（B100-R7），派生桩 owner 不能套用 10006；但缺少
// 声明类映射时仍必须按原规则报 10006（不得放宽本地派生类裸名访问）。
Status test_b125_filled_ancestor_10006() {
    constexpr std::uint32_t kBase = 0x49E00001u;
    constexpr std::uint32_t kClass = 0x49020001u;
    constexpr std::uint32_t kMethod = 0x04000003u;
    constexpr std::uint32_t kMember = 0x15010001u;
    const auto build = [&](ast::Program& program) {
        C26AstHelpers ast(program);
        program.libraries.push_back(ast.builder.intern("krnln"));
        ast::VarDecl member;
        member.name = ast.builder.intern("m");
        member.tag = kMember;
        member.type = 0x00000002u;
        program.vars.push_back(member);
        const auto add_assembly = [&](ast::StringId name, std::uint32_t tag,
                                      std::uint32_t base,
                                      ast::Range members) {
            ast::Assembly assembly;
            assembly.name = name;
            assembly.tag = tag;
            assembly.base = base;
            assembly.members = members;
            program.assemblies.push_back(assembly);
        };
        add_assembly(ast.builder.intern("main"), 0x09000001u, 0, ast::Range{0, 0});
        add_assembly(ast.builder.intern("模块基"), kBase, 0, ast::Range{0, 1});
        add_assembly(ast.builder.intern("子"), kClass, kBase, ast::Range{0, 0});
        const auto add_method = [&](ast::StringId name, std::uint32_t tag,
                                    std::uint32_t owner,
                                    const std::vector<ast::StmtId>& body) {
            ast::Method method;
            method.name = name;
            method.tag = tag;
            method.owner = owner;
            method.ret_type = 0x00000002u;
            method.body = ast.block(body);
            program.methods.push_back(method);
        };
        add_method(ast.builder.intern("_启动子程序"), 0x04000001u, 0x09000001u,
                   {ast.int_return()});
        // 导入方法的实现体按继承链填进 `子` 的声明桩；裸名 m 实际声明在
        // `模块基`。
        add_method(ast.builder.intern("读祖"), kMethod, kClass,
                   {ast.var_return(kMember, ast.builder.intern("m"))});
    };
    const auto run = [&](bool with_resolution_owner,
                         std::uint32_t expect_10006) {
        ast::Program program;
        build(program);
        bind::BindOptions options;
        options.source_name = "b125_filled_ancestor.e";
        options.imported_method_tags = {kMethod};
        // 升序；Checker 用 binary_search 判定导入类。
        options.imported_class_tags = {kClass, kBase};
        if (with_resolution_owner) {
            options.imported_method_resolution_owners[kMethod] = kBase;
        }
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("b125 filled ancestor: " + checked.status().to_string());
        }
        const bind::BindResult& result = checked.value();
        if (result.count("ECL_10006") != expect_10006) {
            return fail("b125 filled ancestor: 10006=" +
                        std::to_string(result.count("ECL_10006")) +
                        " expected=" + std::to_string(expect_10006) +
                        " detail=" + c26_detail(result));
        }
        return Status{};
    };
    // 无映射：派生桩 owner → 祖先成员裸名 → 10006（原规则）。
    if (auto status = run(false, 1); !status.ok()) return status;
    // 有映射：按实现体声明类 `模块基` 解析，m 是自身成员 → 0。
    if (auto status = run(true, 0); !status.ok()) return status;
    return {};
}

// B125：窗口事件方法（返回类型来自事件签名）即使被显式调用，ECL 也不做
// 10022 完备性检查（tmp/b125/eclprobe/winB：事件方法缺返回 + 创建完毕里
// `_窗口1_可否被关闭 ()`，ECL rc=1；普通方法同形态 rc=-5/10022）。
Status test_b125_event_called_10022() {
    auto files = b100r6_window_files("    载入 (窗口1, , 真)\n");
    // form 显式绑定“可否被关闭”事件（方法名扫描之外再保证事件表命中）。
    files[3].second =
        "{\n"
        "    \"组件类型\": \"窗口\",\n"
        "    \"名称\": \"窗口1\",\n"
        "    \"绑定程序集\": \"窗口程序集_窗口1\",\n"
        "    \"高度\": 200,\n"
        "    \"宽度\": 300,\n"
        "    \"左边\": 10,\n"
        "    \"顶边\": 10,\n"
        "    \"事件\": {\"创建完毕\": \"_窗口1_创建完毕\",\n"
        "               \"可否被关闭\": \"_窗口1_可否被关闭\"},\n"
        "    \"子控件\": []\n"
        "}\n";
    files[2].second =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 窗口程序集_窗口1\n"
        ".子程序 _窗口1_创建完毕\n"
        "    _窗口1_可否被关闭 ()\n"
        ".子程序 _窗口1_可否被关闭, 逻辑型\n"
        "    .如果真 (1 ＝ 1)\n"
        "        返回 (假)\n"
        "    .如果真结束\n";
    std::string directory;
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    const CliResult txt_check = run_cli({"check", directory});
    const std::string e_path = common::path_join(directory, "ev_called.e");
    const CliResult t2e = run_cli({"t2e", directory, e_path});
    const CliResult e_check =
        t2e.code == 0 ? run_cli({"check", e_path}) : CliResult{};
    remove_directory_tree(directory);
    if (txt_check.code != 0 ||
        txt_check.out.find("ECL_10022") != std::string::npos) {
        return fail("b125 event called: txt check rc=" +
                    std::to_string(txt_check.code) + " out=" + txt_check.out);
    }
    if (t2e.code != 0 || e_check.code != 0 ||
        e_check.out.find("ECL_10022") != std::string::npos) {
        return fail("b125 event called: t2e rc=" + std::to_string(t2e.code) +
                    " e check rc=" + std::to_string(e_check.code) +
                    " out=" + e_check.out);
    }
    return {};
}

// 无 `_启动子程序`：ECL rc=0（不检查任何方法体），不得回退方法 0。
// `启动子程序`（无下划线）同样不是根。
Status test_b100r6_no_startup_fallback() {
    for (const char* method_name : {"其它", "启动子程序"}) {
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json",
             "{\n"
             "    \"程序类型\": 1,\n"
             "    \"名称\": \"b100r6_nostart\",\n"
             "    \"支持库\": [\"krnln\"],\n"
             "    \"模块\": []\n"
             "}\n"},
            {"代码/程序集1.static.e.txt",
             std::string(".版本 2\n"
                         ".支持库 krnln\n"
                         ".程序集 程序集1\n"
                         ".子程序 ") +
                 method_name +
                 ", 整数型\n"
                 "    .局部变量 i, 整数型\n"
                 "    .局部变量 t, 文本型\n"
                 "    i ＝ t\n"
                 "    返回 (0)\n"}};
        std::string directory;
        if (auto status = w10b_make_project(files, directory);
            !status.ok()) {
            return status;
        }
        const CliResult txt_check = run_cli({"check", directory});
        const std::string e_path = common::path_join(directory, "nostart.e");
        const CliResult t2e = run_cli({"t2e", directory, e_path});
        const CliResult e_check =
            t2e.code == 0 ? run_cli({"check", e_path}) : CliResult{};
        remove_directory_tree(directory);
        if (t2e.code != 0) {
            return fail("b100r6 nostart: t2e code=" +
                        std::to_string(t2e.code) + " err=" + t2e.err);
        }
        // 入口规则（2026-12-04）：无下划线的 `启动子程序`/其它方法都不再
        // 当入口；check 报 ENTRY_NOT_FOUND（rc=1），t2e/.e 同样。
        if (txt_check.code != 1 ||
            txt_check.out.find("ENTRY_NOT_FOUND") == std::string::npos) {
            return fail(std::string("b100r6 nostart (") + method_name +
                        "): txt check rc=" +
                        std::to_string(txt_check.code) + " out=" +
                        txt_check.out);
        }
        if (std::string_view(method_name) == "启动子程序" &&
            txt_check.out.find("不是入口") == std::string::npos) {
            return fail("b100r6 nostart: 缺少无下划线提示");
        }
        if (e_check.code != 1 ||
            e_check.out.find("ENTRY_NOT_FOUND") == std::string::npos) {
            return fail(std::string("b100r6 nostart (") + method_name +
                        "): .e check rc=" + std::to_string(e_check.code) +
                        " out=" + e_check.out);
        }
    }
    return {};
}

// B108：`&x.成员` / `&x.方法()`（结构成员/类数据成员/类方法）——ECL
// 1.2.5.7 预处理阶段只报 `错误(19): 句点（对象成员引用符）处于错误位置。`，
// 不再对 `x` 报 30/34/37，也不再报接收者未知。txt 与 `.e`（t2e 产物的
// TextCode 行）两条路径都必须恰好 1 条 ECL_19。
Status test_b108_subptr_dot_only_ecl19() {
    struct Shape {
        const char* name;
        const char* files[2][2];  // {相对路径, 内容}
        std::size_t file_count;
    };
    const Shape shapes[] = {
        {"struct_member",
         {{"代码/主.static.e.txt",
           ".版本 2\n"
           ".支持库 krnln\n"
           ".程序集 主\n"
           ".数据类型 结果\n"
           ".成员 文本, 文本型\n"
           ".子程序 _启动子程序, 整数型\n"
           ".局部变量 s, 结果\n"
           ".局部变量 p, 子程序指针\n"
           "    p ＝ &s.文本\n"
           "    返回 (0)\n"},
          {"", ""}},
         1},
        {"class_member",
         {{"代码/类1.class.e.txt",
           ".版本 2\n"
           ".支持库 krnln\n"
           ".程序集 类1\n"
           ".程序集变量 m, 整数型\n"
           ".子程序 方法1, 整数型, 公开\n"
           "    返回 (m)\n"},
          {"代码/主.static.e.txt",
           ".版本 2\n"
           ".支持库 krnln\n"
           ".程序集 主\n"
           ".子程序 _启动子程序, 整数型\n"
           ".局部变量 x, 类1\n"
           ".局部变量 p, 子程序指针\n"
           "    p ＝ &x.m\n"
           "    返回 (0)\n"}},
         2},
        {"class_method",
         {{"代码/类1.class.e.txt",
           ".版本 2\n"
           ".支持库 krnln\n"
           ".程序集 类1\n"
           ".程序集变量 m, 整数型\n"
           ".子程序 方法1, 整数型, 公开\n"
           "    返回 (m)\n"},
          {"代码/主.static.e.txt",
           ".版本 2\n"
           ".支持库 krnln\n"
           ".程序集 主\n"
           ".子程序 _启动子程序, 整数型\n"
           ".局部变量 x, 类1\n"
           ".局部变量 p, 子程序指针\n"
           "    p ＝ &x.方法1 ()\n"
           "    返回 (0)\n"}},
         2},
    };
    const auto count_of = [](const std::string& haystack,
                             std::string_view needle) {
        std::size_t count = 0;
        std::size_t pos = 0;
        while ((pos = haystack.find(needle, pos)) != std::string::npos) {
            ++count;
            pos += needle.size();
        }
        return count;
    };
    const auto verify = [&](const std::string& label,
                            const CliResult& cli) -> Status {
        if (cli.code != 1) {
            return fail(label + ": check rc=" + std::to_string(cli.code) +
                        " out=" + cli.out + " err=" + cli.err);
        }
        const std::size_t errors = count_of(cli.out, "error ");
        const std::size_t ecl19 = count_of(cli.out, "error ECL_19");
        if (errors != 1 || ecl19 != 1) {
            return fail(label + ": errors=" + std::to_string(errors) +
                        " ecl19=" + std::to_string(ecl19) +
                        " out=" + cli.out);
        }
        return {};
    };
    for (const Shape& shape : shapes) {
        std::string directory;
        std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config(shape.name)}};
        for (std::size_t i = 0; i < shape.file_count; ++i) {
            if (shape.files[i][0][0] == '\0') continue;
            files.emplace_back(shape.files[i][0], shape.files[i][1]);
        }
        if (auto status = w10b_make_project(files, directory);
            !status.ok()) {
            return status;
        }
        const auto txt = run_cli({"check", directory});
        if (auto status = verify(std::string("b108 ") + shape.name +
                                     " txt",
                                 txt);
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
        const std::string e_path = common::path_join(directory, "out.e");
        const auto t2e = run_cli({"t2e", directory, e_path});
        if (t2e.code != 0) {
            remove_directory_tree(directory);
            return fail(std::string("b108 ") + shape.name +
                        " t2e rc=" + std::to_string(t2e.code) +
                        " err=" + t2e.err);
        }
        const auto e_check = run_cli({"check", e_path});
        if (auto status =
                verify(std::string("b108 ") + shape.name + " .e", e_check);
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
        remove_directory_tree(directory);
    }
    // 正例：`&自由子程序`（无点号）仍合法。
    {
        std::string directory;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("free-ok")},
            {"代码/主.static.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 主\n"
             ".子程序 自由子程序, 整数型\n"
             ".参数 a, 整数型\n"
             "    返回 (a)\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 p, 子程序指针\n"
             "    p ＝ &自由子程序\n"
             "    返回 (0)\n"}};
        if (auto status = w10b_make_project(files, directory);
            !status.ok()) {
            return status;
        }
        const auto txt = run_cli({"check", directory});
        remove_directory_tree(directory);
        if (txt.code != 0 || count_of(txt.out, "error ") != 0) {
            return fail("b108 free_subptr: check rc=" +
                        std::to_string(txt.code) + " out=" + txt.out);
        }
    }
    return {};
}

// 模块窗口条目事件区是“事件号链”，不是 (方法,事件号) 对：
//   [0][count][首对事件号] + count×{方法TAG, 下一对事件号}
// 第 i 对的事件号 = 前一对第二字段（首对取头部第三字段）。ECL eform
// 实测见 docs/reference/window-create-begin-event-chain.md。
Status test_module_entry_event_chain() {
    const auto build = [](std::uint32_t first_id,
                          const std::vector<std::pair<std::uint32_t,
                                                      std::uint32_t>>& pairs,
                          model::Control& entry) {
        const auto put = [](std::vector<std::uint8_t>& out,
                            std::uint32_t value) {
            for (int i = 0; i < 4; ++i) {
                out.push_back(static_cast<std::uint8_t>(
                    (value >> (8 * i)) & 0xFF));
            }
        };
        entry.unknown28.clear();
        put(entry.unknown28, 0);
        put(entry.unknown28, static_cast<std::uint32_t>(pairs.size()));
        put(entry.unknown28, first_id);
        entry.extension_raw.clear();
        for (const auto& [method, next] : pairs) {
            // unknown28 固定 28B；count>2 的溢出对子写到扩展区开头。
            std::vector<std::uint8_t>& dest =
                entry.unknown28.size() + 8 <= 28 ? entry.unknown28
                                                 : entry.extension_raw;
            put(dest, method);
            put(dest, next);
        }
    };

    std::unordered_set<std::uint32_t> methods = {
        0x04010001u, 0x04010002u, 0x04010003u, 0x04010004u};
    // 双区窗口实测：首对事件号 1，next = 0,4,2,0。
    model::Control entry;
    build(1,
          {{0x04010001u, 0}, {0x04010002u, 4}, {0x04010003u, 2},
           {0x04010004u, 0}},
          entry);
    bool malformed = false;
    auto pairs = bind::module_import_detail::parse_entry_event_table(entry, methods, malformed);
    if (malformed || pairs.size() != 4) {
        return fail("module_entry_event_chain: 对数/误判不符 size=" +
                    std::to_string(pairs.size()));
    }
    const std::uint32_t expected_ids[] = {1, 0, 4, 2};
    for (std::size_t i = 0; i < 4; ++i) {
        if (pairs[i].method_tag != 0x04010001u + i ||
            pairs[i].event_id != expected_ids[i]) {
            return fail("module_entry_event_chain: 第 " +
                        std::to_string(i) + " 对不符 id=" +
                        std::to_string(pairs[i].event_id));
        }
    }
    // 链头可为负数（“按下某键”实测 0xFFFFFFF7），不得丢弃。
    model::Control neg;
    build(0xFFFFFFF7u, {{0x04010001u, 0}}, neg);
    malformed = false;
    pairs = bind::module_import_detail::parse_entry_event_table(neg, methods, malformed);
    if (malformed || pairs.size() != 1 ||
        pairs[0].event_id != 0xFFFFFFF7u) {
        return fail("module_entry_event_chain: 负事件号被丢弃");
    }
    return {};
}

// 2026-12-04：调用语境只命中可调用目标。类内同名“程序集成员 + 子程序”
// 时 `o.名字 (实参)` 绑定子程序、无歧义；非调用 `self.名字` 仍命中数据
// 成员（数据成员在调用解析中被过滤，但保留给属性/赋值访问）。
Status test_bind16_member_method_call() {
    // 类必须在 `.class.e.txt` 文件里（parse_txt 按文件名登记 0x49 类类型码）。
    const char* class_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 类1\n"
        ".程序集变量 proxy_off, 整数型\n"
        "\n"
        ".子程序 proxy_off, 整数型, 公开\n"
        ".参数 v, 整数型\n"
        "    返回 (v)\n"
        "\n"
        ".子程序 读成员, 整数型\n"
        ".参数 self, 类1\n"
        "    返回 (self.proxy_off)\n";
    const char* code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main, , 测试\n"
        ".子程序 _启动子程序, 整数型\n"
        "    .局部变量 o, 类1\n"
        "    .局部变量 x, 整数型\n"
        "    x ＝ o.proxy_off (1)\n"
        "    返回 (0)\n";
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("bind16-member-method")},
        {"代码/类1.class.e.txt", class_code},
        {"代码/main.e.txt", code}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    // 类程序集 TAG（0x49）由 parse_txt 预分配，bind 前必须放进
    // preserved_tags，否则会被重排到普通 0x09 空间而丢失类类型码。
    text::ParseTxtOptions parse_options;
    auto parsed = text::parse_txt(directory, parse_options);
    if (!parsed.ok()) {
        return fail("bind16 member/method: parse " +
                    parsed.status().to_string());
    }
    text::ParseTxtProject project = parsed.take();
    bind::BindOptions options;
    options.project_dir = directory;
    options.preserved_tags = project.class_assembly_tags;
    auto bound = bind::bind_program(project.program, options);
    if (!bound.ok()) {
        return fail("bind16 member/method: bind " +
                    bound.status().to_string());
    }
    bind::BindResult result = bound.take();
    if (result.stats.errors != 0) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            detail += diagnostic.code + ":" + diagnostic.name + ":";
            detail += diagnostic.message + "; ";
        }
        return fail("bind16 member/method call: errors=" +
                    std::to_string(result.stats.errors) + " " + detail);
    }
    return {};
}

// 2026-12-04：本地 DLL 优先。构造直接 AST：同名同签名的消费者本地 DLL
// 与模块导入克隆（preserved_tags）并存时，调用绑定本地声明、无歧义。
// 无本地时多个模块导出仍按歧义；本地签名不匹配时绑定本地并交给
// CallChecker 报参数错误，不回退模块导出。
Status test_bind16_dll_local_first() {
    constexpr std::uint32_t kLocalDll = 0x0A010007u;
    constexpr std::uint32_t kModuleDll1 = 0x0AE00001u;
    constexpr std::uint32_t kModuleDll2 = 0x0AE00002u;
    constexpr std::uint32_t kCallTag = 0x04010001u;
    constexpr std::uint32_t kMethodTag = 0x04010002u;
    struct Case {
        const char* name;
        std::vector<std::uint32_t> dll_tags;
        std::uint32_t local_params;  // 0 = 无本地声明
        std::uint32_t call_args;
        bool expect_ambiguous;
        bool expect_param_error;
    };
    const Case cases[] = {
        {"local-first", {kLocalDll, kModuleDll1}, 1, 1, false, false},
        {"module-only-ambiguous", {kModuleDll1, kModuleDll2}, 0, 1, true,
         false},
        {"local-mismatch-no-fallback", {kLocalDll, kModuleDll1}, 2, 1, false,
         true},
    };
    for (const Case& item : cases) {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        // 参数声明：本地/模块 DLL 各一份，类型均为整数型。
        const auto add_param = [&](std::uint32_t tag) {
            ast::VarDecl param;
            param.name = builder.intern("arg");
            param.tag = tag;
            param.type = bind::kTypeInt;
            program.vars.push_back(param);
        };
        const auto add_dll = [&](std::uint32_t tag, std::uint32_t param_count) {
            ast::DllDecl dll;
            dll.name = builder.intern("MessageBoxTimeoutA");
            dll.dll_name = builder.intern("user32");
            dll.func_name = builder.intern("MessageBoxTimeoutA");
            dll.tag = tag;
            dll.ret_type = bind::kTypeInt;
            dll.params.begin = static_cast<std::uint32_t>(program.vars.size());
            dll.params.count = param_count;
            for (std::uint32_t i = 0; i < param_count; ++i) {
                add_param(tag + 0x100u + i);
            }
            program.dlls.push_back(dll);
        };
        std::uint32_t local_dll_index = UINT32_MAX;
        for (const std::uint32_t tag : item.dll_tags) {
            const bool local = item.local_params != 0 && tag == kLocalDll;
            if (local) {
                local_dll_index =
                    static_cast<std::uint32_t>(program.dlls.size());
            }
            add_dll(tag, local ? item.local_params : 1);
        }

        // 实参：整数型。
        ast::Expr arg;
        arg.kind = ast::ExprKind::Literal;
        arg.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
        const ast::ExprId arg_id = builder.add_expr(arg);
        ast::Ref call_ref;
        call_ref.kind = ast::RefKind::Method;
        call_ref.name = builder.intern("MessageBoxTimeoutA");
        call_ref.lib = 0xFFFEu;
        call_ref.tag = kCallTag;
        const ast::RefId ref_id = builder.add_ref(call_ref);
        ast::Stmt call;
        call.kind = ast::StmtKind::CallStmt;
        call.ref = ref_id;
        call.kids = builder.add_expr_children(
            std::span<const ast::ExprId>(&arg_id, item.call_args));
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        const ast::StmtId block_id = builder.add_stmt(block);
        const ast::StmtId call_id = builder.add_stmt(call);
        program.arena.stmts[block_id - 1].kids =
            builder.add_stmt_children(std::span<const ast::StmtId>(&call_id, 1));
        ast::Method method;
        method.name = builder.intern("_启动子程序");
        method.tag = kMethodTag;
        method.owner = 0;
        method.ret_type = 0;  // 无返回值，避免 10022 干扰 DLL 断言
        method.body = block_id;
        program.methods.push_back(method);

        bind::BindOptions options;
        options.source_name = std::string("bind16_") + item.name + ".e";
        options.project_dir = ".";
        const bool has_module =
            item.dll_tags.size() > (item.local_params != 0 ? 1u : 0u);
        if (has_module) {
            for (const std::uint32_t tag : item.dll_tags) {
                if (tag != kLocalDll || item.local_params == 0) {
                    options.preserved_tags.push_back(tag);
                }
            }
        }
        auto bound = bind::bind_program(program, options);
        if (!bound.ok()) {
            return fail(std::string("bind16 dll ") + item.name +
                        ": bind status " + bound.status().to_string());
        }
        bind::BindResult result = bound.take();
        const std::uint32_t ambiguous =
            result.count(bind::diagnostic_code_ambiguous());
        if (item.expect_ambiguous) {
            if (ambiguous == 0) {
                return fail(std::string("bind16 dll ") + item.name +
                            ": missing BIND_AMBIGUOUS");
            }
        } else {
            // 本地签名不匹配用例允许参数错误（ECL 10056 等），但不得
            // 出现歧义，也不得回退到模块导出候选。
            if (ambiguous != 0 ||
                (result.stats.errors != 0 && !item.expect_param_error)) {
                std::string detail;
                for (const bind::BindDiagnostic& d : result.diagnostics) {
                    detail += d.code + ":" + d.name + ":" + d.message + "; ";
                }
                return fail(std::string("bind16 dll ") + item.name +
                            ": errors=" +
                            std::to_string(result.stats.errors) + " " + detail);
            }
            // 本地 DLL 的 TAG 在绑定期会被重新分配；用 DLL 表位置取
            // 分配后的本地 TAG（模块克隆 TAG 在 preserved_tags 中不变）。
            const std::uint32_t expected =
                local_dll_index < program.dlls.size()
                    ? program.dlls[local_dll_index].tag
                    : 0u;
            const ast::Ref& bound_ref = program.arena.refs[ref_id - 1];
            if (expected == 0 || bound_ref.bound == 0 ||
                bound_ref.tag != expected) {
                return fail(std::string("bind16 dll ") + item.name +
                            ": bound tag=" +
                            std::to_string(bound_ref.tag) + " expected=" +
                            std::to_string(expected));
            }
        }
        if (item.expect_param_error) {
            // CallChecker 在 return-check 阶段报实参个数/类型错误；
            // 本地候选不匹配时绑定本地声明，不回退模块导出。
            bind::BindResult checked;
            bind::check_returns_with_libraries(program, options, checked);
            if (checked.stats.errors == 0 ||
                checked.count(bind::diagnostic_code_ambiguous()) != 0) {
                return fail(std::string("bind16 dll ") + item.name +
                            ": 期望参数错误且无歧义 errors=" +
                            std::to_string(checked.stats.errors));
            }
        }
    }
    return {};
}

// 2026-12-04：裸名方法候选本地优先（对齐 DLL 规则）。
//   - 本地同名方法 + 模块导入方法 → 绑定本地，无歧义；
//   - 无本地、两个模块导入同名 → 仍报歧义；
//   - 本地签名不匹配 → 绑定本地并由 CallChecker 报参数错误，不回退模块。
Status test_bind16_method_local_first() {
    constexpr std::uint32_t kLocalMethod = 0x04010002u;
    constexpr std::uint32_t kModuleMethod1 = 0x04E00001u;
    constexpr std::uint32_t kModuleMethod2 = 0x04E00002u;
    constexpr std::uint32_t kLocalOwner = 0x19000001u;
    constexpr std::uint32_t kModuleOwner1 = 0x09E00001u;
    constexpr std::uint32_t kModuleOwner2 = 0x09E00002u;
    constexpr std::uint32_t kStartupTag = 0x04010001u;
    struct Case {
        const char* name;
        std::vector<std::uint32_t> method_tags;
        std::uint32_t local_params;  // 0 = 无本地声明
        std::uint32_t call_args;
        bool expect_ambiguous;
        bool expect_param_error;
    };
    const Case cases[] = {
        {"local-first", {kLocalMethod, kModuleMethod1}, 1, 1, false, false},
        {"module-only-ambiguous", {kModuleMethod1, kModuleMethod2}, 0, 1,
         true, false},
        {"local-mismatch-no-fallback", {kLocalMethod, kModuleMethod1}, 2, 1,
         false, true},
    };
    for (const Case& item : cases) {
        ast::Program program;
        C26AstHelpers ast(program);
        ast::AstBuilder& builder = ast.builder;
        program.libraries.push_back(builder.intern("krnln"));
        const ast::StringId name = builder.intern("同名方法");
        std::vector<std::uint32_t> fixed{kStartupTag};
        std::vector<std::uint32_t> preserved;

        const auto add_method = [&](std::uint32_t tag, std::uint32_t owner,
                                    std::uint32_t params,
                                    const char* owner_name) {
            ast::Assembly assembly;
            assembly.name = builder.intern(owner_name);
            assembly.tag = owner;
            program.assemblies.push_back(assembly);
            ast::Method method;
            method.name = name;
            method.tag = tag;
            method.owner = owner;
            method.attr = 8u;
            method.ret_type = bind::kTypeInt;
            if (params != 0) {
                const std::uint32_t begin =
                    static_cast<std::uint32_t>(program.vars.size());
                for (std::uint32_t p = 0; p < params; ++p) {
                    ast::VarDecl param;
                    param.name = builder.intern("p" + std::to_string(p));
                    param.tag = 0x25E00000u + tag * 16u + p;
                    param.type = bind::kTypeInt;
                    program.vars.push_back(param);
                }
                method.params = ast::Range{begin, params};
            }
            method.body = ast.block({ast.int_return()});
            program.methods.push_back(method);
            fixed.push_back(tag);
            fixed.push_back(owner);
        };
        std::uint32_t local_index = UINT32_MAX;
        for (const std::uint32_t tag : item.method_tags) {
            const bool local =
                item.local_params != 0 && tag == kLocalMethod;
            if (local) {
                local_index =
                    static_cast<std::uint32_t>(program.methods.size());
                add_method(tag, kLocalOwner, item.local_params,
                           "窗口程序集_本地");
            } else {
                const bool first_module = tag == kModuleMethod1;
                add_method(tag,
                           first_module ? kModuleOwner1 : kModuleOwner2, 1,
                           first_module ? "__ecmod0_asm_00000001"
                                        : "__ecmod1_asm_00000002");
                preserved.push_back(tag);
            }
        }
        std::uint32_t local_count = static_cast<std::uint32_t>(
            program.methods.size());
        for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
            program.assemblies[i].methods = ast::Range{
                static_cast<std::uint32_t>(i), 1};
        }

        // 实参：整数型。
        std::vector<ast::ExprId> args;
        for (std::uint32_t i = 0; i < item.call_args; ++i) {
            ast::Expr arg;
            arg.kind = ast::ExprKind::Literal;
            arg.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
            args.push_back(builder.add_expr(arg));
        }
        ast::Ref call_ref_decl;
        call_ref_decl.kind = ast::RefKind::Method;
        call_ref_decl.lib = 0xFFFEu;
        call_ref_decl.name = name;
        const ast::RefId call_ref = builder.add_ref(call_ref_decl);
        ast::Stmt call_stmt;
        call_stmt.kind = ast::StmtKind::CallStmt;
        call_stmt.ref = call_ref;
        call_stmt.kids = builder.add_expr_children(args);
        ast::Method startup;
        startup.name = builder.intern("_启动子程序");
        startup.tag = kStartupTag;
        startup.owner = 0;
        startup.ret_type = bind::kTypeInt;
        startup.body =
            ast.block({builder.add_stmt(call_stmt), ast.int_return()});
        program.methods.push_back(startup);
        fixed.push_back(kStartupTag);

        bind::BindOptions options;
        options.source_name = std::string("bind16_method_") + item.name + ".e";
        options.fixed_tags = std::move(fixed);
        options.preserved_tags = std::move(preserved);
        auto bound = bind::bind_program(program, options);
        if (!bound.ok()) {
            return fail(std::string("bind16 method ") + item.name +
                        ": bind status " + bound.status().to_string());
        }
        bind::BindResult result = bound.take();
        const std::uint32_t ambiguous =
            result.count(bind::diagnostic_code_ambiguous());
        if (item.expect_ambiguous) {
            if (ambiguous == 0) {
                return fail(std::string("bind16 method ") + item.name +
                            ": missing BIND_AMBIGUOUS detail=" +
                            c26_detail(result));
            }
            continue;
        }
        if (ambiguous != 0 ||
            (result.stats.errors != 0 && !item.expect_param_error)) {
            return fail(std::string("bind16 method ") + item.name +
                        ": errors=" + std::to_string(result.stats.errors) +
                        " " + c26_detail(result));
        }
        if (local_index < local_count) {
            const ast::Ref& bound_ref = program.arena.refs[call_ref - 1];
            const std::uint32_t expected = program.methods[local_index].tag;
            if (bound_ref.bound == 0 || bound_ref.kind != ast::RefKind::Method ||
                bound_ref.tag != expected) {
                return fail(std::string("bind16 method ") + item.name +
                            ": bound tag=" + std::to_string(bound_ref.tag) +
                            " expected=" + std::to_string(expected));
            }
        }
        if (item.expect_param_error) {
            bind::BindResult checked;
            bind::check_returns_with_libraries(program, options, checked);
            if (checked.stats.errors == 0 ||
                checked.count(bind::diagnostic_code_ambiguous()) != 0) {
                return fail(std::string("bind16 method ") + item.name +
                            ": 期望参数错误且无歧义 errors=" +
                            std::to_string(checked.stats.errors));
            }
        }
    }
    return {};
}

// 2026-12-20：第三方支持库成员命令/参数/类型码回归（ECL 1.2.5.7 实测）。
namespace {
std::string lib_test_config(std::string_view name, std::string_view libs) {
    return std::string("{\n  \"程序类型\": 1,\n  \"名称\": \"") +
           std::string(name) +
           "\",\n  \"版本\": {\"主版本\": 0, \"次版本\": 1},\n  \"支持库\": " +
           std::string(libs) + ",\n  \"模块\": []\n}\n";
}

Status bind_lib_text(std::string_view name, std::string_view libs,
                     std::string_view code, bind::BindResult& result) {
    std::string directory;
    if (auto status = w10b_make_project(
            {{"配置.config.json", lib_test_config(name, libs)},
             {"代码/main.static.e.txt", std::string(code)}},
            directory);
        !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    double bind_ms = 0.0;
    auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
    remove_directory_tree(directory);
    return status;
}

bool lib_has_error(const bind::BindResult& result, std::string_view code,
                   std::string_view message_contains = {}) {
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.severity == bind::Severity::Error &&
            diagnostic.code == code &&
            (message_contains.empty() ||
             diagnostic.message.find(message_contains) !=
                 std::string::npos)) {
            return true;
        }
    }
    return false;
}
}  // namespace

Status test_lib_thirdparty_member_errors() {
    if (!libmeta::load_library("RegEx").ok()) return {};
    struct Case {
        const char* name;
        const char* code;
        const char* code_text;
        std::string_view diag_code;
        const char* message;
    };
    const Case cases[] = {
        {"lib_cross_member", "[\"krnln\", \"RegEx\"]",
         ".版本 2\n.支持库 krnln\n.支持库 RegEx\n.程序集 main\n"
         ".子程序 _启动子程序, 整数型\n.局部变量 re, 正则表达式\n"
         "    re.取匹配文本 (“a”, 1)\n    返回 (0)\n",
         "ECL_36", "错误(36): 找不到指定的对象成员命令名称“取匹配文本”。"},
        {"lib_hidden_ctor", "[\"krnln\", \"RegEx\"]",
         ".版本 2\n.支持库 krnln\n.支持库 RegEx\n.程序集 main\n"
         ".子程序 _启动子程序, 整数型\n.局部变量 re, 正则表达式\n"
         "    re.构造函数 ()\n    返回 (0)\n",
         "ECL_36", "错误(36): 找不到指定的对象成员命令名称“构造函数”。"},
        {"lib_array_receiver", "[\"krnln\", \"RegEx\"]",
         ".版本 2\n.支持库 krnln\n.支持库 RegEx\n.程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 arr, 文本型, , \"2\"\n"
         "    arr.取匹配文本 (“a”, 1)\n    返回 (0)\n",
         "ECL_10091", "错误(10091): 调用对象为数组或者数据类型错误。"},
    };
    for (const Case& item : cases) {
        bind::BindResult result;
        if (auto status = bind_lib_text(item.name, item.code, item.code_text,
                                        result);
            !status.ok()) {
            return status;
        }
        if (result.stats.errors != 1 ||
            !lib_has_error(result, item.diag_code, item.message)) {
            return fail(std::string(item.name) + ": errors=" +
                        std::to_string(result.stats.errors) + " detail=" +
                        c26_detail(result));
        }
    }
    return {};
}

Status test_lib_thirdparty_receive_var() {
    if (!libmeta::load_library("CnCalendar").ok()) return {};
    const char* prefix =
        ".版本 2\n.支持库 krnln\n.支持库 CnCalendar\n.程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 s, 文本型\n.局部变量 n, 整数型\n"
        ".局部变量 t, 文本型\n.局部变量 arr, 整数型, , \"2\"\n";
    // 字面量/数组变量 → 10049；文本变量 → 10052；整数变量合法。
    {
        bind::BindResult result;
        const std::string code = std::string(prefix) +
            "    s ＝ 取年属相 (2020, 0)\n    返回 (0)\n";
        if (auto status = bind_lib_text("lib_recv_lit", "[\"krnln\", \"CnCalendar\"]",
                                        code, result);
            !status.ok()) {
            return status;
        }
        if (result.stats.errors != 1 ||
            !lib_has_error(
                result, "ECL_10049",
                "错误(10049): “取年属相”库命令的参数“属相序号”需要直接提供"
                "非数组变量。")) {
            return fail("lib_recv_lit: " + c26_detail(result));
        }
    }
    {
        bind::BindResult result;
        const std::string code = std::string(prefix) +
            "    s ＝ 取年属相 (2020, arr)\n    返回 (0)\n";
        if (auto status = bind_lib_text("lib_recv_arr", "[\"krnln\", \"CnCalendar\"]",
                                        code, result);
            !status.ok()) {
            return status;
        }
        if (result.stats.errors != 1 ||
            !lib_has_error(
                result, "ECL_10049",
                "“取年属相”库命令的参数“属相序号”需要直接提供非数组变量。")) {
            return fail("lib_recv_arr: " + c26_detail(result));
        }
    }
    {
        bind::BindResult result;
        const std::string code = std::string(prefix) +
            "    s ＝ 取年属相 (2020, t)\n    返回 (0)\n";
        if (auto status = bind_lib_text("lib_recv_text", "[\"krnln\", \"CnCalendar\"]",
                                        code, result);
            !status.ok()) {
            return status;
        }
        if (result.stats.errors != 1 ||
            !lib_has_error(
                result, "ECL_10052",
                "错误(10052): 为“取年属相”库命令参数“属相序号”所提供变量"
                "的数据类型错误。")) {
            return fail("lib_recv_text: " + c26_detail(result));
        }
    }
    {
        bind::BindResult result;
        const std::string code = std::string(prefix) +
            "    s ＝ 取年属相 (2020, n)\n    返回 (0)\n";
        if (auto status = bind_lib_text("lib_recv_int", "[\"krnln\", \"CnCalendar\"]",
                                        code, result);
            !status.ok()) {
            return status;
        }
        if (result.stats.errors != 0) {
            return fail("lib_recv_int: " + c26_detail(result));
        }
    }
    return {};
}

Status test_lib_thirdparty_type_codes() {
    // 1) 库内类型表 1 基下标形参（eCalc 复数运算 / EDataStructure 节点）。
    if (libmeta::load_library("eCalc").ok()) {
        bind::BindResult result;
        const char* code =
            ".版本 2\n.支持库 krnln\n.支持库 eCalc\n.程序集 main\n"
            ".子程序 _启动子程序, 整数型\n.局部变量 z, 复数运算\n"
            "    z.复数相加 (1, 2)\n    返回 (0)\n";
        if (auto status = bind_lib_text("lib_own_eCalc", "[\"krnln\", \"eCalc\"]",
                                        code, result);
            !status.ok()) {
            return status;
        }
        if (result.count("ECL_10044") == 0 ||
            !lib_has_error(result, "ECL_10044",
                           "不能将“整数型”数据转换到“复数运算”数据。")) {
            return fail("lib_own_eCalc: " + c26_detail(result));
        }
    }
    if (libmeta::load_library("EDataStructure").ok()) {
        bind::BindResult result;
        const char* code =
            ".版本 2\n.支持库 krnln\n.支持库 EDataStructure\n.程序集 main\n"
            ".子程序 _启动子程序, 整数型\n.局部变量 l, 链表\n"
            ".局部变量 b, 逻辑型\n    b ＝ l.加入节点 (1, 1)\n    返回 (0)\n";
        if (auto status = bind_lib_text(
                "lib_own_eds", "[\"krnln\", \"EDataStructure\"]", code, result);
            !status.ok()) {
            return status;
        }
        if (result.count("ECL_10044") == 0 ||
            !lib_has_error(result, "ECL_10044",
                           "不能将“整数型”数据转换到“节点”数据。")) {
            return fail("lib_own_eds: " + c26_detail(result));
        }
    }
    // 2) 第三方库裸返回类型映射（e2ee 存取键值表 / RegEx 搜索结果数组）。
    if (libmeta::load_library("e2ee").ok()) {
        bind::BindResult result;
        const char* code =
            ".版本 2\n.支持库 krnln\n.支持库 e2ee\n.程序集 main\n"
            ".子程序 _启动子程序, 整数型\n.局部变量 i, 整数型\n"
            "    i ＝ 创建键值表 (“a”, 1)\n    返回 (0)\n";
        if (auto status = bind_lib_text("lib_ret_boxed", "[\"krnln\", \"e2ee\"]",
                                        code, result);
            !status.ok()) {
            return status;
        }
        if (result.count("ECL_10044") == 0 ||
            !lib_has_error(result, "ECL_10044",
                           "不能将“存取键值表”数据转换到“整数型”数据。")) {
            return fail("lib_ret_boxed: " + c26_detail(result));
        }
        bind::BindResult ok_result;
        const char* ok_code =
            ".版本 2\n.支持库 krnln\n.支持库 e2ee\n.程序集 main\n"
            ".子程序 _启动子程序, 整数型\n.局部变量 m, 存取键值表\n"
            "    m ＝ 创建键值表 (“a”, 1)\n    返回 (0)\n";
        if (auto status = bind_lib_text("lib_ret_boxed_ok",
                                        "[\"krnln\", \"e2ee\"]", ok_code,
                                        ok_result);
            !status.ok()) {
            return status;
        }
        if (ok_result.stats.errors != 0) {
            return fail("lib_ret_boxed_ok: " + c26_detail(ok_result));
        }
    }
    if (libmeta::load_library("RegEx").ok()) {
        bind::BindResult result;
        const char* code =
            ".版本 2\n.支持库 krnln\n.支持库 RegEx\n.程序集 main\n"
            ".子程序 _启动子程序, 整数型\n.局部变量 re, 正则表达式\n"
            ".局部变量 r, 搜索结果\n"
            "    re.创建 (“x”, 真)\n    r ＝ re.搜索全部 (“xxx”)\n    返回 (0)\n";
        if (auto status = bind_lib_text("lib_ret_arr", "[\"krnln\", \"RegEx\"]",
                                        code, result);
            !status.ok()) {
            return status;
        }
        if (result.count("ECL_10044") == 0 ||
            !lib_has_error(result, "ECL_10044",
                           "不能将“搜索结果 数组”数据转换到“搜索结果”数据。")) {
            return fail("lib_ret_arr: " + c26_detail(result));
        }
    }
    return {};
}

Status test_lib_thirdparty_os_and_hidden() {
    if (!libmeta::load_library("e2ee").ok()) return {};
    {
        bind::BindResult result;
        const char* code =
            ".版本 2\n.支持库 krnln\n.支持库 e2ee\n.程序集 main\n"
            ".子程序 _启动子程序, 整数型\n.局部变量 m, 存取键值表\n"
            "    m.创建对象 ()\n    返回 (0)\n";
        if (auto status = bind_lib_text("lib_os_ctor", "[\"krnln\", \"e2ee\"]",
                                        code, result);
            !status.ok()) {
            return status;
        }
        if (result.stats.errors != 1 ||
            !lib_has_error(
                result, "ECL_10101",
                "支持库中“创建对象”命令或方法不支持在现行目的操作系统平台"
                "下使用。")) {
            return fail("lib_os_ctor: " + c26_detail(result));
        }
    }
    if (libmeta::load_library("eCalc").ok()) {
        bind::BindResult result;
        const char* code =
            ".版本 2\n.支持库 krnln\n.支持库 eCalc\n.程序集 main\n"
            ".子程序 _启动子程序, 整数型\n.局部变量 z, 复数运算\n"
            "    z.复矩阵相乘 (z, z)\n    返回 (0)\n";
        if (auto status = bind_lib_text("lib_hidden_cmd", "[\"krnln\", \"eCalc\"]",
                                        code, result);
            !status.ok()) {
            return status;
        }
        if (result.stats.errors != 1 ||
            !lib_has_error(result, "ECL_36",
                           "错误(36): 找不到指定的对象成员命令名称“复矩阵相乘”。")) {
            return fail("lib_hidden_cmd: " + c26_detail(result));
        }
    }
    return {};
}

// 端到端：盒式对象作为通用型实参的 dt（取对象类型/取运行时数据类型）、
// 静态/动态 typeinfos、iext2 字符格式文本默认值（“宋体”/9）。
Status test_lib_thirdparty_runtime_abi() {
    if (!libmeta::load_library("eDB").ok() ||
        !libmeta::load_library("RegEx").ok() ||
        !libmeta::load_library("e2ee").ok() ||
        !libmeta::load_library("iext2").ok()) {
        return {};
    }
    const std::string project = w13b_make_directory();
    if (project.empty()) return fail("lib_runtime_abi: 临时目录失败");
    const char* code =
        ".版本 2\n.支持库 krnln\n.支持库 eDB\n.支持库 RegEx\n"
        ".支持库 e2ee\n.支持库 iext2\n.程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 c, 数据库连接\n.局部变量 re, 正则表达式\n"
        ".局部变量 m, 存取键值表\n.局部变量 f, 字符格式\n"
        "    m ＝ 创建键值表 (“a”, 1)\n"
        "    标准输出 (, “A|” ＋ 到文本 (取文本长度 (取对象类型 (c))) ＋ “|” ＋ "
        "到文本 (取文本长度 (取对象类型 (re))) ＋ “|” ＋ "
        "到文本 (取文本长度 (取对象类型 (m))) ＋ 字符 (10))\n"
        "    标准输出 (, “B|” ＋ 到文本 (取运行时数据类型 (c)) ＋ “|” ＋ "
        "到文本 (取运行时数据类型 (re)) ＋ “|” ＋ "
        "到文本 (取运行时数据类型 (m)) ＋ 字符 (10))\n"
        "    标准输出 (, “C|” ＋ 到文本 (取文本长度 (f.字体名称)) ＋ “|” ＋ "
        "到文本 (f.字体大小) ＋ 字符 (10))\n"
        "    返回 (0)\n";
    const auto files = std::vector<std::pair<std::string, std::string>>{
        {"配置.config.json",
         lib_test_config("lib_runtime_abi",
                         "[\"krnln\", \"eDB\", \"RegEx\", \"e2ee\", \"iext2\"]")},
        {"代码/main.static.e.txt", code}};
    if (auto status = w13b_write_project(project, files); !status.ok()) {
        remove_directory_tree(project);
        return status;
    }
    const std::string expected =
        "A|10|10|10\r\nB|131073|196609|262148\r\nC|4|9\r\n";
    for (const char* mode : {"--dynamic", "--static"}) {
        const std::string exe_path =
            common::path_join(project, std::string("run") + mode + ".exe");
        const CliResult built =
            run_cli({"exe", mode, project, exe_path});
        if (built.code != 0 || !exe_build_ok(built.out)) {
            remove_directory_tree(project);
            return fail(std::string("lib_runtime_abi ") + mode +
                        ": exe failed code=" + std::to_string(built.code) +
                        " out=" + built.out + " err=" + built.err);
        }
        int exit_code = -1;
        std::string stdout_bytes;
        if (auto status =
                run_executable_capture(exe_path, exit_code, stdout_bytes);
            !status.ok()) {
            remove_directory_tree(project);
            return status;
        }
        if (exit_code != 0 || stdout_bytes != expected) {
            remove_directory_tree(project);
            return fail(std::string("lib_runtime_abi ") + mode +
                        ": exit=" + std::to_string(exit_code) + " stdout=" +
                        w18_escape(stdout_bytes) + " expected=" +
                        w18_escape(expected));
        }
    }
    remove_directory_tree(project);
    return {};
}

constexpr TestCase kW10BTests[] = {
    {"probes", TestGroup::kEmit, &test_w10b_probes, true},
    {"unresolved", TestGroup::kEmit, &test_w10b_unresolved},
    {"ambiguity", TestGroup::kEmit, &test_w10b_ambiguity},
    // 2026-12-04：调用只命中可调用目标；本地 DLL 优先于模块导入。
    {"bind16_member_method_call", TestGroup::kEmit,
     &test_bind16_member_method_call},
    {"bind16_dll_local_first", TestGroup::kEmit,
     &test_bind16_dll_local_first},
    {"bind16_method_local_first", TestGroup::kEmit,
     &test_bind16_method_local_first},
    {"user_vs_lib", TestGroup::kEmit, &test_w10b_user_vs_lib},
    {"decl_duplicates", TestGroup::kEmit, &test_w10b_decl_duplicates},
    {"c23_hidden_temp_assembly_duplicate", TestGroup::kEmit,
     &test_c23_hidden_temp_assembly_duplicate},
    // C23-5：`多项选择` 变参位置显式空实参 → ECL 10048（仅 TAG 202）。
    {"c23_choose_empty_argument_10048", TestGroup::kEmit,
     &test_c23_choose_empty_argument_10048},
    // R24-C4：ECL 祖先程序集变量访问 10008/10006；合法协变不收紧。
    {"ecl_inherited_member_10008", TestGroup::kEmit,
     &test_ecl_inherited_member_10008},
    {"ecl_inherited_bare_10006", TestGroup::kEmit,
     &test_ecl_inherited_bare_10006},
    {"ecl_inherited_grand_10008", TestGroup::kEmit,
     &test_ecl_inherited_grand_10008},
    {"ecl_covariance_without_member_ok", TestGroup::kEmit,
     &test_ecl_covariance_without_member_ok},
    // C25-4：`.e check` / `.e exe` Checker 通路的祖先成员访问规则。
    {"c25_e_check_inherited_10008", TestGroup::kEmit,
     &test_c25_e_check_inherited_10008},
    {"c25_e_check_inherited_10006", TestGroup::kEmit,
     &test_c25_e_check_inherited_10006},
    {"c25_e_check_inherited_negative", TestGroup::kEmit,
     &test_c25_e_check_inherited_negative},
    // C26-1：模块类程序集变量对消费者按名不可见（10008）+ 悬空成员 TAG。
    {"c26_module_member_invisible_10008", TestGroup::kEmit,
     &test_c26_module_member_invisible_10008},
    {"c26_dangling_member_10008", TestGroup::kEmit,
     &test_c26_dangling_member_10008},
    {"c26_module_class_covariance_ok", TestGroup::kEmit,
     &test_c26_module_class_covariance_ok},
    // C27-1/P4：本地类继承导入模块类 → 方法体裸名 ECL 10006（check/exe）。
    {"c27_module_bare_10006", TestGroup::kEmit,
     &test_c27_module_bare_10006},
    {"inheritance", TestGroup::kEmit, &test_w10b_inheritance},
    {"dot_e", TestGroup::kEmit, &test_w10b_dot_e},
    {"w13c_bind_diagnostics", TestGroup::kEmit,
     &test_w13c_bind_diagnostics},
    {"r19_disguised_orphan", TestGroup::kEmit,
     &test_r19_disguised_orphan},
    {"class_method_without_receiver", TestGroup::kEmit,
     &test_w10b_class_method_without_receiver},
    // 批 3i：txt 路径的 LibConst 必须把 0 基常量序号写回 expr.u32b，
    // 否则 resolve_lib_constants 恒取第 0 个常量（#换行符 索引 3）。
    {"w50i_libconst_txt_index", TestGroup::kEmit,
     &test_w50i_libconst_txt_index},
    // B138：字面量数组含支持库常量（#引号/#换行符）不是 10040。
    {"b138_array_libconst_no_10040", TestGroup::kEmit,
     &test_b138_array_libconst_no_10040},
    // W38：组件属性（变量声明类型 → krnln 属性表）与窗口程序集隐式接收者；
    // 非窗口程序集裸属性名仍报 BIND_NOT_FOUND。
    {"w38_window_properties", TestGroup::kEmit,
     &test_w38_window_properties},
    // WINDOW-PROP-RUNTIME P6：窗口名带前导 '_' 时裸窗口属性名仍绑定。
    {"wpr_bare_startup_window_property", TestGroup::kEmit,
     &test_wpr_bare_startup_window_property},
    // W51：check 通路的 10090/10044 文案与 codegen 对齐。
    {"w51_bind_property_diagnostics", TestGroup::kEmit,
     &test_w51_bind_property_diagnostics},
    // W39：成员命令优先于同名用户方法/模块方法；10029/10048；&方法不受限。
    {"w39_member_command_receiver", TestGroup::kEmit,
     &test_w39_member_command_receiver},
    // R20/D-6：`o.创建(...)` 绑定 krnln 成员命令 #583（不是 #339）。
    {"r20_create_member_command", TestGroup::kEmit,
     &test_r20_create_member_command},
    // C41-1b：e2t `短名:<序号>` / `#常量<packed>` 的库表绑定与负例。
    {"c41_numeric_library_bind", TestGroup::kEmit,
     &test_c41_numeric_library_bind},
    {"c41_numeric_library_negative", TestGroup::kEmit,
     &test_c41_numeric_library_negative},
    // B101f：数值 `－/×/÷` 静态结果类型 = 双精度小数型（ECL 10044 文案）。
    {"b101f_numeric_result_double", TestGroup::kEmit,
     &test_b101f_numeric_result_double},
    // B101e：`是否为空(通用型)` 在 bind/check 报 ECL 10051。
    {"b101e_isempty_all_bind", TestGroup::kEmit,
     &test_b101e_isempty_all_bind},
    // T4c：链式调用作接收者时不得把接收者多算实参（ECL_10041）。
    {"t4c_chain_member_receiver_args", TestGroup::kEmit,
     &test_t4c_chain_member_receiver_args},
    // B101f：DLL 公开导出方法作为检查根（未调用也检查方法体 10051）。
    {"b101f_dll_export_roots", TestGroup::kEmit,
     &test_b101f_dll_export_roots},
    // B100 R6 Q1：编译根 = 精确 `_启动子程序` + 被可达 `载入` 引用的窗口
    // 事件方法；无下划线启动名/方法 0 不再是根。
    {"b100r6_reachable_bfs_roots", TestGroup::kEmit,
     &test_b100r6_reachable_bfs_roots},
    {"b100r6_window_load_event_root", TestGroup::kEmit,
     &test_b100r6_window_load_event_root},
    {"b100r6_unloaded_window_event_not_root", TestGroup::kEmit,
     &test_b100r6_unloaded_window_event_not_root},
    {"b100r6_event_completeness_scope", TestGroup::kEmit,
     &test_b100r6_event_completeness_scope},
    // B125：继承链填充的声明桩按实现体声明类做名称连接；事件方法被显式
    // 调用也不报 10022（银火箭/输单大样本误报收口）。
    {"b125_filled_ancestor_10006", TestGroup::kEmit,
     &test_b125_filled_ancestor_10006},
    {"b125_event_called_10022", TestGroup::kEmit,
     &test_b125_event_called_10022},
    {"b100r6_no_startup_fallback", TestGroup::kEmit,
     &test_b100r6_no_startup_fallback},
    // 模块窗口条目事件链（创建完毕在链头第三字段/next 链，而非第二字段）。
    {"module_entry_event_chain", TestGroup::kEmit,
     &test_module_entry_event_chain},
    // 2026-12-20：第三方库成员命令/接收变量/库内类型/OS 位/盒式通用型 ABI。
    {"lib_thirdparty_member_errors", TestGroup::kEmit,
     &test_lib_thirdparty_member_errors},
    {"lib_thirdparty_receive_var", TestGroup::kEmit,
     &test_lib_thirdparty_receive_var},
    {"lib_thirdparty_type_codes", TestGroup::kEmit,
     &test_lib_thirdparty_type_codes},
    {"lib_thirdparty_os_hidden", TestGroup::kEmit,
     &test_lib_thirdparty_os_and_hidden},
    {"lib_thirdparty_runtime_abi", TestGroup::kEmit,
     &test_lib_thirdparty_runtime_abi},
};

// C9-5：通用型局部赋值 → ECL 10051（tmp/r9-generic/p8-generic-local）。
Status test_c95_generic_assign_10051() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("c95-generic-assign")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 v, 通用型\n"
         "    v ＝ 1\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status =
            w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    remove_directory_tree(directory);
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code != "ECL_10051") continue;
        if (diagnostic.message.find("10051") == std::string::npos) {
            return fail("c95_generic_assign_10051: 文案缺少 10051");
        }
        if (diagnostic.line != 6 || diagnostic.column != 5) {
            return fail("c95_generic_assign_10051: 位置不符 " +
                        std::to_string(diagnostic.line) + ":" +
                        std::to_string(diagnostic.column));
        }
        return {};
    }
    return fail("c95_generic_assign_10051: 未报 ECL_10051");
}

// R17-2：模块 SubPtr（`&方法`）旧 TAG 按名唯一回绑。kind 必须保持
// SubPtr（codegen 生成方法地址），bound 保持原值；多实现/无实现不猜。
Status test_r17_subptr_rebind() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    // 目标方法 A：有实现体（Block，非 19B 声明桩）。
    ast::Stmt body_a;
    body_a.kind = ast::StmtKind::Block;
    const ast::StmtId body_a_id = builder.add_stmt(body_a);
    ast::Method method_a;
    method_a.name = builder.intern("A");
    method_a.tag = 0x04000002u;
    method_a.body = body_a_id;
    program.methods.push_back(method_a);
    // 调用方 B：`返回 &A`。ref 是模块导入后遗留的旧 TAG + 0x500 名字。
    ast::Ref sub;
    sub.kind = ast::RefKind::SubPtr;
    sub.tag = 0x04000001u;
    sub.lib = 0xFFFEu;
    sub.bound = 1;
    sub.symbol_named = 1;
    sub.name = builder.intern("A");
    const ast::RefId sub_id = builder.add_ref(sub);
    ast::Expr lit;
    lit.kind = ast::ExprKind::Literal;
    lit.lit_kind = static_cast<std::uint8_t>(ast::LitKind::SubPtr);
    lit.ref = sub_id;
    const ast::ExprId lit_id = builder.add_expr(lit);
    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    ret.expr_a = lit_id;
    const ast::StmtId ret_id = builder.add_stmt(ret);
    const ast::StmtId body_kids[1] = {ret_id};
    ast::Stmt body_b;
    body_b.kind = ast::StmtKind::Block;
    body_b.kids =
        builder.add_stmt_children(std::span<const ast::StmtId>(body_kids, 1));
    const ast::StmtId body_b_id = builder.add_stmt(body_b);
    ast::Method method_b;
    method_b.name = builder.intern("B");
    method_b.tag = 0x04000003u;
    method_b.body = body_b_id;
    program.methods.push_back(method_b);

    const bind::SymbolNameRebindStats stats =
        bind::resolve_symbol_name_refs(program);
    const ast::Ref& rebound = program.arena.refs[sub_id - 1];
    if (rebound.tag != 0x04000002u) {
        return fail("r17_subptr_rebind: TAG 未回绑 " +
                    std::to_string(rebound.tag));
    }
    if (rebound.kind != ast::RefKind::SubPtr) {
        return fail("r17_subptr_rebind: kind 被改写（必须保持 SubPtr）");
    }
    if (rebound.bound != 1) {
        return fail("r17_subptr_rebind: bound 被改写");
    }
    if (stats.module_method_refs != 1) {
        return fail("r17_subptr_rebind: 回绑计数不符 " +
                    std::to_string(stats.module_method_refs));
    }
    return {};
}

// 用户决策（2026-12-16）：`.e` 里能确定目标的旧 TAG 不报错。`ec`（易模块
// 输出，程序类型 1000）允许把 0x500 旧方法 TAG 回绑到“唯一同名 + 签名
// 匹配 + TAG 落在 0x0C 模块记录空间”的 19B 声明桩；check/exe 保持拒绝
// （非模块工程回绑到无实现体桩会发射空调用）。ECL 实测 `main_fix.e`
// 原始字节 rc=0。
Status test_module_stub_rebind_only_for_ec() {
    // 0x0C 记录空间 0x0408755E:941 覆盖声明桩 TAG 0x04087686。
    model::ModuleInfo info;
    model::ModuleRecord record;
    record.name = "电子口岸开放平台类";
    record.spaces.push_back(model::ModuleSpace{0x0408755Eu, 941u});
    info.modules.modules.push_back(record);
    model::ModuleInfoScope scope(&info);

    struct Built {
        ast::Program program;
        ast::RefId call_ref = 0;
    };
    // stub_count = 1：唯一同名声明桩；= 2：同名多桩（歧义）。
    const auto build = [](int stub_count) {
        Built out;
        ast::AstBuilder builder(out.program.arena);
        const ast::StringId name = builder.intern("初始化_数据库");
        // 形参 2（可空标志 0），调用实参 2 个 → 签名匹配。
        const std::uint32_t param_begin =
            static_cast<std::uint32_t>(out.program.vars.size());
        for (int i = 0; i < 2; ++i) {
            ast::VarDecl param;
            param.tag = 0x25001000u + static_cast<std::uint32_t>(i);
            param.type = bind::kTypeInt;
            param.name = builder.intern("p");
            param.flags = 0;
            out.program.vars.push_back(param);
        }
        for (int i = 0; i < stub_count; ++i) {
            ast::Stmt empty;
            empty.kind = ast::StmtKind::Empty;
            const ast::StmtId empty_id = builder.add_stmt(empty);
            ast::Stmt block;
            block.kind = ast::StmtKind::Block;
            block.kids = builder.add_stmt_children(
                std::span<const ast::StmtId>(&empty_id, 1));
            const ast::StmtId block_id = builder.add_stmt(block);
            ast::Method stub;
            stub.name = name;
            stub.tag = 0x04087686u + static_cast<std::uint32_t>(i);
            stub.params = {param_begin, 2};
            stub.body = block_id;
            // 19B 声明桩：code_len=19、六段空。
            stub.extra.code_len = 19;
            out.program.methods.push_back(stub);
        }
        // 调用者：旧 TAG 0x040860F5 + 0x500 名字，实参 2 个。
        ast::Ref call;
        call.kind = ast::RefKind::Module;
        call.tag = 0x040860F5u;
        call.lib = 0xFFFEu;
        call.bound = 1;
        call.symbol_named = 1;
        call.name = name;
        out.call_ref = builder.add_ref(call);
        ast::ExprId args[2] = {0, 0};
        for (int i = 0; i < 2; ++i) {
            ast::Expr literal;
            literal.kind = ast::ExprKind::Literal;
            literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
            literal.value = static_cast<std::uint64_t>(i);
            args[i] = builder.add_expr(literal);
        }
        ast::Stmt call_stmt;
        call_stmt.kind = ast::StmtKind::CallStmt;
        call_stmt.ref = out.call_ref;
        call_stmt.expr_a = 0;
        call_stmt.kids = builder.add_expr_children(
            std::span<const ast::ExprId>(args, 2));
        const ast::StmtId call_id = builder.add_stmt(call_stmt);
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        block.kids = builder.add_stmt_children(
            std::span<const ast::StmtId>(&call_id, 1));
        const ast::StmtId block_id = builder.add_stmt(block);
        ast::Method caller;
        caller.name = builder.intern("调用者");
        caller.tag = 0x04000001u;
        caller.body = block_id;
        out.program.methods.push_back(caller);
        return out;
    };
    // 1) 默认（check/exe）：不改写，保持 Module + symbol_named。
    {
        Built built = build(1);
        bind::resolve_symbol_name_refs(built.program);
        const ast::Ref& ref =
            built.program.arena.refs[built.call_ref - 1];
        if (ref.kind != ast::RefKind::Module || ref.symbol_named == 0 ||
            ref.tag != 0x040860F5u) {
            return fail(
                "module_stub_rebind: 默认不应改写（check/exe 保持旧 TAG）");
        }
    }
    // 2) ec：唯一同名 + 签名匹配 + TAG 在记录空间 → 回绑到声明桩。
    {
        Built built = build(1);
        const bind::SymbolNameRebindStats stats =
            bind::resolve_symbol_name_refs(built.program, nullptr, true);
        const ast::Ref& ref =
            built.program.arena.refs[built.call_ref - 1];
        if (ref.kind != ast::RefKind::Method || ref.tag != 0x04087686u ||
            ref.symbol_named != 0) {
            return fail("module_stub_rebind: ec 未回绑到声明桩 kind=" +
                        std::to_string(static_cast<int>(ref.kind)) +
                        " tag=" + std::to_string(ref.tag) +
                        " named=" + std::to_string(ref.symbol_named));
        }
        if (stats.module_method_refs != 1) {
            return fail("module_stub_rebind: 回绑计数不符 " +
                        std::to_string(stats.module_method_refs));
        }
    }
    // 3) ec + 两个同名声明桩：目标不唯一，仍不改写。
    {
        Built built = build(2);
        bind::resolve_symbol_name_refs(built.program, nullptr, true);
        const ast::Ref& ref =
            built.program.arena.refs[built.call_ref - 1];
        if (ref.kind != ast::RefKind::Module || ref.symbol_named == 0) {
            return fail("module_stub_rebind: 多同名桩不应改写");
        }
    }
    return {};
}

// ---------- C27-2：变量声明类型码 0 = 整数型（ECL 10044） ----------
//
// mcons2 等价夹具：t2e 把 `.程序集 子2` 写在 main（非 *.class.e.txt）时按平坦
// 程序集处理，`.局部变量 d, 子2` 的类型名无法解析 → 类型码 0。ECL 按整数型
// 处理，`b ＝ d`（b 为类 基）报 10044。类 基 用本地类文件布局，不依赖模块。
Status test_c27_type_zero_int_10044() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("c27-type-zero-int")},
        {"代码/基.class.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 基, 公开\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         "\n"
         ".程序集 main\n"
         "\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 b, 基\n"
         ".局部变量 d, 子2\n"
         "    b ＝ d\n"
         "    返回 (0)\n"
         "\n"
         ".程序集 子2, 公开\n"
         ".继承 基\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string mismatch =
        std::to_string(result.count(bind::kReturnTypeMismatchCode));
    if (result.stats.errors != 1 || mismatch != "1") {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (!detail.empty()) detail += "; ";
            detail += diagnostic.code + ":" + diagnostic.message;
        }
        remove_directory_tree(directory);
        return fail("c27_type_zero_int_10044: errors=" +
                    std::to_string(result.stats.errors) + " 10044=" + mismatch +
                    " detail=" + detail);
    }
    const bind::BindDiagnostic* mismatch_diagnostic = nullptr;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == bind::kReturnTypeMismatchCode) {
            mismatch_diagnostic = &diagnostic;
            break;
        }
    }
    if (mismatch_diagnostic == nullptr ||
        mismatch_diagnostic->message.find(
            "不能将“整数型”数据转换到“基”数据。") == std::string::npos) {
        const std::string message =
            mismatch_diagnostic == nullptr ? "(none)"
                                           : mismatch_diagnostic->message;
        remove_directory_tree(directory);
        return fail("c27_type_zero_int_10044: 文案不含 整数型->基: " +
                    message);
    }
    // 回退开关：ECXX_TYPE_ZERO_AS_INT=0 恢复“类型码 0 视为未知”的旧行为。
    _putenv("ECXX_TYPE_ZERO_AS_INT=0");
    text::ParseTxtProject fallback_project;
    bind::BindResult fallback_result;
    double fallback_ms = 0.0;
    const auto fallback = w10b_parse_and_bind(
        directory, fallback_project, fallback_result, fallback_ms);
    _putenv("ECXX_TYPE_ZERO_AS_INT=");  // 清除（默认恢复开启）
    if (!fallback.ok()) {
        remove_directory_tree(directory);
        return fallback;
    }
    if (fallback_result.stats.errors != 0) {
        remove_directory_tree(directory);
        return fail("c27_type_zero_int_10044: ECXX_TYPE_ZERO_AS_INT=0 未回退 "
                    "errors=" +
                    std::to_string(fallback_result.stats.errors));
    }
    // CLI check（txt 通路）与 t2e 产出的 `.e` 通路都必须报同一条 10044。
    const auto cli = run_cli({"check", directory});
    if (cli.code != 1 ||
        cli.out.find("ECL_10044") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("c27_type_zero_int_10044: check code=" +
                    std::to_string(cli.code) + " out=" + cli.out);
    }
    const std::string e_path =
        common::path_join(directory, "mcons2.e");
    const auto t2e = run_cli({"t2e", directory, e_path});
    if (t2e.code != 0 || !common::path_exists(e_path)) {
        remove_directory_tree(directory);
        return fail("c27_type_zero_int_10044: t2e code=" +
                    std::to_string(t2e.code) + " " + t2e.err);
    }
    const auto e_check = run_cli({"check", e_path});
    if (e_check.code != 1 ||
        e_check.out.find("ECL_10044") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("c27_type_zero_int_10044: .e check code=" +
                    std::to_string(e_check.code) + " out=" + e_check.out);
    }
    remove_directory_tree(directory);
    return {};
}

// C27-2 负例：显式类型仍按声明类型；无类型变量按整数型的合法用法不报；
// 省略实参（`标准输出 (,)` / 尾随空实参）不新增诊断。
Status test_c27_type_zero_int_negative() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("c27-type-zero-neg")},
        {"代码/main.static.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main, , 类型零负例\n"
         ".子程序 回显, 文本型\n"
         "    .参数 p, 文本型\n"
         "    返回 (p)\n"
         ".子程序 _启动子程序, 整数型\n"
         "    .局部变量 d\n"
         "    .局部变量 i, 整数型\n"
         "    .局部变量 s, 文本型\n"
         "    d ＝ 1\n"
         "    i ＝ d\n"
         "    i ＝ d ＋ 1\n"
         "    s ＝ “a”\n"
         "    s ＝ 回显 (s)\n"
         "    标准输出 (, “ok”)\n"
         "    相加 (1, 2, )\n"
         "    s ＝ d\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    // 唯一预期错误是 `s ＝ d`（无类型 d → 整数型 → 文本型）。
    const std::uint32_t mismatch =
        result.count(bind::kReturnTypeMismatchCode);
    if (result.stats.errors != 1 || mismatch != 1) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (!detail.empty()) detail += "; ";
            detail += diagnostic.code + ":" + diagnostic.message;
        }
        remove_directory_tree(directory);
        return fail("c27_type_zero_int_negative: errors=" +
                    std::to_string(result.stats.errors) + " 10044=" +
                    std::to_string(mismatch) + " detail=" + detail);
    }
    bool text_seen = false;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code != bind::kReturnTypeMismatchCode) continue;
        if (diagnostic.message.find(
                "不能将“整数型”数据转换到“文本型”数据。") !=
            std::string::npos) {
            text_seen = true;
        }
    }
    if (!text_seen) {
        remove_directory_tree(directory);
        return fail("c27_type_zero_int_negative: 显式文本型目标未按原类型报");
    }
    remove_directory_tree(directory);
    return {};
}

// C28-1：`obj.成员`（ExprKind::Member）声明类型码 0 与变量/全局一致按
// 整数型（ECXX_TYPE_ZERO_AS_INT 默认开）；显式文本成员仍报 10044；
// 回退开关关闭时恢复旧行为（类型码 0 = 未知，保守放行）。
// 类成员严格可见性：`b.成员` 放在派生类方法内（派生类访问基类成员合法），
// 仍走 Member 表达式类型码解析，不改变本用例断言。
Status test_c28_member_type_zero_int() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("c28-member-type-zero")},
        {"代码/类T.class.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 类T, 公开\n"
         ".程序集变量 无类型成员\n"
         ".程序集变量 文本成员, 文本型\n"},
        {"代码/子类.class.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 子类, 公开, 派生\n"
         ".继承 类T\n"
         ".子程序 测, , 公开\n"
         ".局部变量 b, 类T\n"
         ".局部变量 i, 整数型\n"
         "    i ＝ b.无类型成员\n"
         "    i ＝ b.无类型成员 ＋ 1\n"
         "    i ＝ b.文本成员\n"},
        {"代码/main.static.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 s, 子类\n"
         "    s.测 ()\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    // check 通路：txt 类程序集 TAG（0x49）必须保留，否则 bind 重新分配
    // 程序集 TAG 后类变量的类型码找不到成员（cli::bind_txt_program 同款）。
    const auto parse_and_bind = [&directory](text::ParseTxtProject& parsed,
                                             bind::BindResult& bound_result)
        -> common::Status {
        text::ParseTxtOptions parse_options;
        auto parsed_project = text::parse_txt(directory, parse_options);
        if (!parsed_project.ok()) return parsed_project.status();
        parsed = parsed_project.take();
        bind::BindOptions options;
        options.project_dir = directory;
        options.preserved_tags = parsed.class_assembly_tags;
        auto bound = bind::bind_program(parsed.program, options);
        if (!bound.ok()) return bound.status();
        bound_result = bound.take();
        return {};
    };
    text::ParseTxtProject project;
    bind::BindResult result;
    if (auto status = parse_and_bind(project, result); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    // 唯一预期错误：`i ＝ b.文本成员`（文本型 → 整数型）。
    const std::uint32_t mismatch =
        result.count(bind::kReturnTypeMismatchCode);
    if (result.stats.errors != 1 || mismatch != 1) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (!detail.empty()) detail += "; ";
            detail += diagnostic.code + ":" + diagnostic.message;
        }
        remove_directory_tree(directory);
        return fail("c28_member_type_zero_int: errors=" +
                    std::to_string(result.stats.errors) + " 10044=" +
                    std::to_string(mismatch) + " detail=" + detail);
    }
    bool text_seen = false;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code != bind::kReturnTypeMismatchCode) continue;
        if (diagnostic.message.find(
                "不能将“文本型”数据转换到“整数型”数据。") !=
            std::string::npos) {
            text_seen = true;
        }
    }
    if (!text_seen) {
        remove_directory_tree(directory);
        return fail("c28_member_type_zero_int: 显式文本成员未按原类型报");
    }
    // 回退开关：ECXX_TYPE_ZERO_AS_INT=0 时 `b.无类型成员` 与 `b.文本成员`
    // 同为未知/按原类型，只保留文本→整数这一条 10044。
    _putenv("ECXX_TYPE_ZERO_AS_INT=0");
    text::ParseTxtProject fallback_project;
    bind::BindResult fallback_result;
    const auto fallback = parse_and_bind(fallback_project, fallback_result);
    _putenv("ECXX_TYPE_ZERO_AS_INT=");  // 清除（默认恢复开启）
    if (!fallback.ok()) {
        remove_directory_tree(directory);
        return fallback;
    }
    if (fallback_result.stats.errors != 1 ||
        fallback_result.count(bind::kReturnTypeMismatchCode) != 1) {
        remove_directory_tree(directory);
        return fail("c28_member_type_zero_int: 回退开关 errors=" +
                    std::to_string(fallback_result.stats.errors) + " 10044=" +
                    std::to_string(
                        fallback_result.count(bind::kReturnTypeMismatchCode)));
    }
    remove_directory_tree(directory);
    return {};
}

// ---------- C33-2：check/exe 消费者诊断口径 ----------
//
// ECL 黄金摘要（D:\e\ecl 1.2.5.7，见 tests/fixtures/r33-diagnostics/README.md）：
//   悬空成员 TAG → 10008；模块类/祖先程序集变量裸名 → 10006；
//   重复子程序 → 10128；重复全局变量 → 10134；重复 DLL 命令 → 10131
//   （b18 §缺陷 4）。
// C40-1 已细分 10128/10131/10134；其余重复声明（参数/局部、类型、常量、
// 程序集、跨作用域同名）没有 ECL 码证据，保持 DECL_DUPLICATE。同一 `.e`
// 的 check 与 exe 必须逐码同量；exe 必须在 codegen 之前拒绝。
namespace {

std::string r33_fixture_path(const char* name) {
    return common::path_join(
        w13b_repo_root(),
        std::string("tests/fixtures/r33-diagnostics/") + name);
}

std::size_t r33_count_code(const CliResult& result, std::string_view code) {
    std::size_t count = 0;
    for (const std::string_view text :
         {std::string_view(result.out), std::string_view(result.err)}) {
        std::size_t pos = 0;
        while ((pos = text.find(code, pos)) != std::string_view::npos) {
            ++count;
            pos += code.size();
        }
    }
    return count;
}

Status r33_expect_check_exe(const char* fixture, std::size_t count_10008,
                            std::size_t count_10006,
                            std::size_t count_decl_duplicate,
                            std::size_t count_10128 = 0,
                            std::size_t count_10134 = 0) {
    const std::string path = r33_fixture_path(fixture);
    if (!common::path_exists(path)) {
        return fail(std::string("r33: 缺少 fixture ") + fixture);
    }
    const CliResult check = run_cli({"check", path});
    if (check.code != 1) {
        return fail(std::string("r33: ") + fixture + " check rc=" +
                    std::to_string(check.code) + " out=" + check.out +
                    " err=" + check.err);
    }
    if (r33_count_code(check, "ECL_10008") != count_10008 ||
        r33_count_code(check, "ECL_10006") != count_10006 ||
        r33_count_code(check, "DECL_DUPLICATE") != count_decl_duplicate ||
        r33_count_code(check, "ECL_10128") != count_10128 ||
        r33_count_code(check, "ECL_10134") != count_10134) {
        return fail(std::string("r33: ") + fixture + " check 诊断计数不符: " +
                    check.out + check.err);
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r33: 临时目录失败");
    const std::string exe_path = common::path_join(directory, "out.exe");
    const CliResult exe = run_cli({"exe", path, exe_path});
    const std::size_t exe_10008 = r33_count_code(exe, "ECL_10008");
    const std::size_t exe_10006 = r33_count_code(exe, "ECL_10006");
    const std::size_t exe_decl = r33_count_code(exe, "DECL_DUPLICATE");
    const std::size_t exe_10128 = r33_count_code(exe, "ECL_10128");
    const std::size_t exe_10134 = r33_count_code(exe, "ECL_10134");
    remove_directory_tree(directory);
    if (exe.code == 0) {
        return fail(std::string("r33: ") + fixture +
                    " exe 未在绑定阶段拒绝 (rc=0)");
    }
    if (exe_10008 != count_10008 || exe_10006 != count_10006 ||
        exe_decl != count_decl_duplicate || exe_10128 != count_10128 ||
        exe_10134 != count_10134) {
        return fail(std::string("r33: ") + fixture + " exe 诊断计数不符: " +
                    exe.out + exe.err);
    }
    return {};
}

}  // namespace

Status test_r33_check_exe_dangling_member_10008() {
    // consd：局部 `b, 基`（模块类）+ 悬空 0x15AAAAAA，写+读两次。
    return r33_expect_check_exe("consd.e", 2, 0, 0);
}

Status test_r33_check_exe_local_derived_dangling_member() {
    // consm：本地派生类 `子2 继承 基` + 悬空 0x15E00001（递归扫描路径）。
    return r33_expect_check_exe("consm.e", 2, 0, 0);
}

Status test_r33_check_exe_module_bare_10006() {
    // cons_bare：派生类方法内裸名 `n`（模块类程序集变量）。
    return r33_expect_check_exe("cons_bare.e", 0, 1, 0);
}

Status test_r33_check_exe_module_original_tag_10008() {
    // cons_orig：模块 `.ec` 原始成员 TAG 0x15010001（非克隆 TAG）。
    return r33_expect_check_exe("cons_orig.e", 2, 0, 0);
}

Status test_r33_check_exe_duplicate_method() {
    // dup：两个同名子程序 → ECL 10128（check/exe 逐码同量）。
    return r33_expect_check_exe("dup.e", 0, 0, 0, 1, 0);
}

Status test_r33_check_exe_duplicate_global() {
    // dupg：两个同名全局变量 → ECL 10134（check/exe 逐码同量）。
    return r33_expect_check_exe("dupg.e", 0, 0, 0, 0, 1);
}

// T16：消费者导入坏 `.ec` 时，模块方法体（导入方法）里的祖先程序集变量
// 引用必须在导入/绑定阶段报 10006/10008（ECL 1.2.5.7 实测 rc=-5，即使
// 消费者不调用该方法）。见 docs/reference/b100r7-ec-inherited-member.md。
namespace {

std::string t16_fixture_path(const char* name) {
    return common::path_join(
        w13b_repo_root(),
        std::string("tests/fixtures/t16-imported-ancestor/") + name);
}

Status t16_expect_imported_rejected(const char* consumer, const char* code,
                                    const char* label) {
    const std::string path = t16_fixture_path(consumer);
    if (!common::path_exists(path)) {
        return fail(std::string("t16: 缺少 fixture ") + consumer);
    }
    const CliResult check = run_cli({"check", path});
    if (check.code != 1 || r33_count_code(check, code) != 1) {
        return fail(std::string("t16: ") + label + " check rc=" +
                    std::to_string(check.code) + " 诊断=" + check.out +
                    check.err);
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("t16: 临时目录失败");
    const std::string out = common::path_join(directory, "out.exe");
    const CliResult exe = run_cli({"exe", path, out});
    const bool produced = common::path_exists(out);
    remove_directory_tree(directory);
    if (exe.code != 3 || produced || r33_count_code(exe, code) != 1) {
        return fail(std::string("t16: ") + label + " exe rc=" +
                    std::to_string(exe.code) +
                    " produced=" + (produced ? "yes" : "no") +
                    " 诊断=" + exe.out + exe.err);
    }
    return {};
}

// ---------- B101：导入模块名称连接（txt / 0x0C 内联 / 非公开类 / ec） ----------
std::string b101_fixture_path(std::string_view relative) {
    return common::path_join(
        w13b_repo_root(),
        std::string("tests/fixtures/") + std::string(relative));
}

std::string b101_config(std::string_view name, int program_type,
                        const std::vector<std::string>& modules) {
    std::string config = "{\"程序类型\":";
    config += std::to_string(program_type);
    config += ",\"名称\":\"";
    config += name;
    config += "\",\"版本\":{\"主版本\":0,\"次版本\":1},"
              "\"支持库\":[\"krnln\"],\"模块\":[";
    for (std::size_t i = 0; i < modules.size(); ++i) {
        if (i != 0) config += ',';
        config += '"';
        config += modules[i];
        config += '"';
    }
    config += "]}";
    return config;
}

constexpr char kB101ConsumerSource[] =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 程序集1\n"
    ".子程序 _启动子程序, 整数型\n"
    "    返回 (0)\n";

constexpr char kB101ModuleSource[] =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 主, 公开\n"
    ".子程序 _启动子程序, 整数型\n"
    "    返回 (0)\n"
    ".子程序 取祖, 整数型, 公开\n"
    "    .局部变量 d, 派生\n"
    "    返回 (d.读祖 ())\n";

Status b101_make_txt_project(std::string_view name, int program_type,
                             const std::vector<std::string>& modules,
                             std::string_view source_file,
                             std::string_view source, std::string& directory) {
    return w10b_make_project(
        {{"配置.config.json", b101_config(name, program_type, modules)},
         {std::string(source_file), std::string(source)}},
        directory);
}

// txt check/exe：导入坏 `.ec` 的消费者必须与 `.e` 通路同码（rc=1/rc=3）。
Status b101_expect_txt_consumer_rejected(
    const char* module_name, const char* code,
    const std::vector<std::string>& module_dirs, const char* label) {
    std::string directory;
    if (auto status = b101_make_txt_project(
            "b101_cons", 1, {module_name},
            "代码/000_main.static.e.txt", kB101ConsumerSource, directory);
        !status.ok()) {
        return status;
    }
    std::vector<std::string> check_args = {"check", directory};
    for (const std::string& dir : module_dirs) {
        check_args.push_back("--module-dir");
        check_args.push_back(dir);
    }
    const CliResult check = run_cli(check_args);
    if (check.code != 1 || r33_count_code(check, code) != 1) {
        return fail(std::string("b101: ") + label + " check rc=" +
                    std::to_string(check.code) + " 诊断=" + check.out +
                    check.err);
    }
    const std::string exe_directory = unique_w16a_directory();
    if (exe_directory.empty()) return fail("b101: 临时目录失败");
    const std::string out = common::path_join(exe_directory, "out.exe");
    std::vector<std::string> exe_args = {"exe", directory, out};
    for (const std::string& dir : module_dirs) {
        exe_args.push_back("--module-dir");
        exe_args.push_back(dir);
    }
    const CliResult exe = run_cli(exe_args);
    const bool produced = common::path_exists(out);
    remove_directory_tree(exe_directory);
    if (exe.code != 3 || produced || r33_count_code(exe, code) != 1) {
        return fail(std::string("b101: ") + label + " exe rc=" +
                    std::to_string(exe.code) +
                    " produced=" + (produced ? "yes" : "no") +
                    " 诊断=" + exe.out + exe.err);
    }
    return {};
}

}  // namespace

Status test_t16_imported_ancestor_bare_10006() {
    // r7_mod.ec：派生类方法裸名访问基类程序集变量。
    return t16_expect_imported_rejected("cons_bare_ancestor.e", "ECL_10006",
                                        "imported bare 10006");
}

Status test_t16_imported_ancestor_explicit_10008() {
    // m5.ec：派生类方法显式 `d.n`（接收者静态类型是派生类）。
    return t16_expect_imported_rejected("cons_explicit_ancestor.e",
                                        "ECL_10008",
                                        "imported explicit 10008");
}

Status test_t16_imported_ancestor_legal_ok() {
    // 合法模块：派生类方法只调用继承方法 `读n ()`，ECL 接受；消费者不得
    // 因为“导入了带继承的模块”而新增任何 10006/10008。
    const std::string path = t16_fixture_path("cons_legal.e");
    if (!common::path_exists(path)) {
        return fail("t16: 缺少 fixture cons_legal.e");
    }
    const CliResult check = run_cli({"check", path});
    if (check.code != 0 || r33_count_code(check, "ECL_10006") != 0 ||
        r33_count_code(check, "ECL_10008") != 0) {
        return fail("t16 legal: check rc=" + std::to_string(check.code) +
                    " 诊断=" + check.out + check.err);
    }
    return {};
}

// B101：txt 通路（check/exe）导入坏 `.ec` 的祖先成员引用必须与 `.e`
// 通路同码（ECL 消费者 -5/10006、-5/10008；b101-roundtrip-probes §6.1）。
Status test_b101_txt_imported_bare_10006() {
    return b101_expect_txt_consumer_rejected(
        "r7_mod.ec", "ECL_10006", {b101_fixture_path("t16-imported-ancestor")},
        "txt imported bare 10006");
}

Status test_b101_txt_imported_explicit_10008() {
    return b101_expect_txt_consumer_rejected(
        "m5.ec", "ECL_10008", {b101_fixture_path("t16-imported-ancestor")},
        "txt imported explicit 10008");
}

// B101：`.e` 的 0x0C 记录 + 同名内联实现（depbad/depbadx）此前被整体
// 跳过；0x0C 0x49 类区间补入 imported_class_tags 后必须同码报错。
Status test_b101_e_inline_imported_link() {
    const std::string module_dir = b101_fixture_path("t16-imported-ancestor");
    const std::pair<const char*, const char*> cases[] = {
        {"b101-module-link/depbad_inline.e", "ECL_10006"},
        {"b101-module-link/depbadx_inline.e", "ECL_10008"},
    };
    for (const auto& [relative, code] : cases) {
        const std::string path = b101_fixture_path(relative);
        if (!common::path_exists(path)) {
            return fail(std::string("b101: 缺少 fixture ") + relative);
        }
        const CliResult check =
            run_cli({"check", path, "--module-dir", module_dir});
        if (check.code != 1 || r33_count_code(check, code) != 1) {
            return fail(std::string("b101 inline ") + relative + " check rc=" +
                        std::to_string(check.code) + " 诊断=" + check.out +
                        check.err);
        }
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) return fail("b101: 临时目录失败");
        const std::string out = common::path_join(directory, "out.exe");
        const CliResult exe =
            run_cli({"exe", path, out, "--module-dir", module_dir});
        const bool produced = common::path_exists(out);
        remove_directory_tree(directory);
        if (exe.code != 3 || produced || r33_count_code(exe, code) != 1) {
            return fail(std::string("b101 inline ") + relative + " exe rc=" +
                        std::to_string(exe.code) +
                        " produced=" + (produced ? "yes" : "no") +
                        " 诊断=" + exe.out + exe.err);
        }
    }
    return {};
}

// B101：导入 `.ec` 的非公开类不并入消费者，此前完全漏扫；模块 AST 只读
// 复核必须让 check/exe（txt 与 `.e`）同码拒绝（ECL -5/10006）。
Status test_b101_imported_private_class_10006() {
    const std::string module_dir = b101_fixture_path("b101-module-link");
    std::string directory;
    if (auto status = b101_make_txt_project(
            "b101_cons", 1, {"rej_private_bad.ec"},
            "代码/000_main.static.e.txt", kB101ConsumerSource, directory);
        !status.ok()) {
        return status;
    }
    const CliResult txt_check =
        run_cli({"check", directory, "--module-dir", module_dir});
    if (txt_check.code != 1 ||
        r33_count_code(txt_check, "ECL_10006") != 1) {
        return fail("b101 private: txt check rc=" +
                    std::to_string(txt_check.code) + " 诊断=" +
                    txt_check.out + txt_check.err);
    }
    std::string exe_directory = unique_w16a_directory();
    if (exe_directory.empty()) return fail("b101 private: 临时目录失败");
    std::string out = common::path_join(exe_directory, "out.exe");
    CliResult exe = run_cli(
        {"exe", directory, out, "--module-dir", module_dir});
    bool produced = common::path_exists(out);
    remove_directory_tree(exe_directory);
    if (exe.code != 3 || produced) {
        return fail("b101 private: txt exe rc=" + std::to_string(exe.code) +
                    " produced=" + (produced ? "yes" : "no"));
    }
    // `.e` 通路：t2e 生成 0x0C 消费者后 check/exe 必须一致。
    const std::string e_directory = unique_w16a_directory();
    if (e_directory.empty()) return fail("b101 private: 临时目录失败");
    const std::string e_path = common::path_join(e_directory, "cons.e");
    const CliResult t2e =
        run_cli({"t2e", directory, e_path, "--module-dir", module_dir});
    if (t2e.code != 0) {
        return fail("b101 private: t2e rc=" + std::to_string(t2e.code) +
                    " 诊断=" + t2e.out + t2e.err);
    }
    const CliResult e_check =
        run_cli({"check", e_path, "--module-dir", module_dir});
    if (e_check.code != 1 ||
        r33_count_code(e_check, "ECL_10006") != 1) {
        return fail("b101 private: .e check rc=" +
                    std::to_string(e_check.code) + " 诊断=" + e_check.out +
                    e_check.err);
    }
    const std::string e_out = common::path_join(e_directory, "out.exe");
    const CliResult e_exe =
        run_cli({"exe", e_path, e_out, "--module-dir", module_dir});
    const bool e_produced = common::path_exists(e_out);
    remove_directory_tree(e_directory);
    if (e_exe.code != 3 || e_produced) {
        return fail("b101 private: .e exe rc=" +
                    std::to_string(e_exe.code) + " produced=" +
                    (e_produced ? "yes" : "no"));
    }
    return {};
}

// B101：`ec` 写侧必须拒绝含名称连接错误的依赖（rc=3、不写 `.ec`）；
// 合法依赖的产物照常写出（不误报）。
Status test_b101_ec_bad_module_dep_rejected() {
    const std::string module_dir = b101_fixture_path("t16-imported-ancestor");
    std::string directory;
    if (auto status = b101_make_txt_project(
            "b101_mod", 1000, {"r7_mod.ec"},
            "代码/001_main.static.e.txt", kB101ModuleSource, directory);
        !status.ok()) {
        return status;
    }
    const std::string out_directory = unique_w16a_directory();
    if (out_directory.empty()) return fail("b101 ec: 临时目录失败");
    const std::string out = common::path_join(out_directory, "bad.ec");
    CliResult ec = run_cli(
        {"ec", directory, out, "--module-dir", module_dir});
    bool produced = common::path_exists(out);
    remove_directory_tree(out_directory);
    if (ec.code != 3 || produced || r33_count_code(ec, "ECL_10006") == 0) {
        return fail("b101 ec: txt bad dep rc=" + std::to_string(ec.code) +
                    " produced=" + (produced ? "yes" : "no") +
                    " 诊断=" + ec.out + ec.err);
    }
    // `.e` 路径（0x0C 内联坏实现）。
    const std::string inline_e =
        b101_fixture_path("b101-module-link/depbad_inline.e");
    const std::string inline_dir = unique_w16a_directory();
    if (inline_dir.empty()) return fail("b101 ec: 临时目录失败");
    const std::string inline_out = common::path_join(inline_dir, "bad.ec");
    ec = run_cli({"ec", inline_e, inline_out});
    produced = common::path_exists(inline_out);
    remove_directory_tree(inline_dir);
    if (ec.code != 3 || produced) {
        return fail("b101 ec: .e inline rc=" + std::to_string(ec.code) +
                    " produced=" + (produced ? "yes" : "no") +
                    " 诊断=" + ec.out + ec.err);
    }
    // 合法依赖：ec 必须照常写出（防止把导入扫描扩成误报）。
    std::string legal_directory;
    if (auto status = b101_make_txt_project(
            "b101_legal", 1000, {"ecxx_v3_call_inherited_method.ec"},
            "代码/001_main.static.e.txt", kB101ModuleSource,
            legal_directory);
        !status.ok()) {
        return status;
    }
    const std::string legal_dir = unique_w16a_directory();
    if (legal_dir.empty()) return fail("b101 ec: 临时目录失败");
    const std::string legal_out = common::path_join(legal_dir, "legal.ec");
    ec = run_cli(
        {"ec", legal_directory, legal_out, "--module-dir", module_dir});
    const bool legal_produced = common::path_exists(legal_out);
    remove_directory_tree(legal_dir);
    if (ec.code != 0 || !legal_produced) {
        return fail("b101 ec: legal dep rc=" + std::to_string(ec.code) +
                    " produced=" + (legal_produced ? "yes" : "no") +
                    " 诊断=" + ec.out + ec.err);
    }
    return {};
}

// `.e` 的参数/局部 TAG 是方法级作用域：IDE 产物允许两个方法各有一个
// 同名同 TAG 的局部变量（ECL 接受，w24 属性写样本实测）。check/exe 都
// 不得把这种形态报成重复声明（否则 exe 收紧后会误杀合法工程）。
Status test_r33_cross_method_local_tag_scope() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const ast::StringId local_name = builder.intern("局部变量1");
    for (int i = 0; i < 2; ++i) {
        ast::VarDecl var;
        var.name = local_name;
        var.tag = 0x25010017u;
        var.type = 0x00000002u;  // 整数型
        program.vars.push_back(var);
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        ast::Method method;
        method.name = builder.intern(i == 0 ? "方法A" : "方法B");
        method.tag = 0x04010002u + static_cast<std::uint32_t>(i);
        method.locals = ast::Range{
            static_cast<std::uint32_t>(program.vars.size() - 1), 1};
        method.body = builder.add_stmt(block);
        program.methods.push_back(method);
    }
    bind::BindOptions options;
    options.source_name = "r33_scope.e";
    auto checked = bind::check_bound_program(program, options);
    if (!checked.ok()) {
        return fail("r33 scope: " + checked.status().to_string());
    }
    if (checked.value().count(bind::diagnostic_code_tag_duplicate()) != 0 ||
        checked.value().count(bind::diagnostic_code_decl_duplicate()) != 0 ||
        checked.value().count("ECL_10128") != 0 ||
        checked.value().count("ECL_10134") != 0) {
        return fail("r33 scope: 不同方法的同 TAG 局部变量被误报重复");
    }
    return {};
}

// B124：`Program::type_code_aliases`（0x500 符号名类型别名 / 模块导入旧
// TAG → 消费者声明 TAG）必须在检查期参与类型归一。厦门版大样本中方法与
// 变量声明使用同名旧 TAG（0x411DB907），数据类型声明使用实际 TAG
//（0x411DCF40）；不并入别名时赋值/返回/实参比较误报 10044。
// 本用例直接构造最小 AST：旧 TAG 局部变量 = 声明 TAG 局部变量。
//   - 有别名 → 接受（0 错误）；
//   - 无别名 → 仍报 1×10044（不得误放行）。
Status test_b124_type_code_alias_assignment() {
    constexpr std::uint32_t kDeclared = 0x411DCF40u;
    constexpr std::uint32_t kOldAlias = 0x411DB907u;
    constexpr std::uint32_t kInt = 0x00000002u;
    const auto run = [&](bool with_alias, std::uint32_t& errors,
                         std::string& detail,
                         ast::Program& program) -> Status {
        ast::AstBuilder builder(program.arena);
        ast::TypeDecl type;
        type.tag = kDeclared;
        type.name = builder.intern("搜索返回数据");
        program.types.push_back(type);
        if (with_alias) {
            program.type_code_aliases.emplace_back(kOldAlias, kDeclared);
        }
        ast::VarDecl lhs_var;
        lhs_var.name = builder.intern("旧TAG变量");
        lhs_var.tag = 0x25000001u;
        lhs_var.type = kOldAlias;
        program.vars.push_back(lhs_var);
        ast::VarDecl rhs_var;
        rhs_var.name = builder.intern("声明TAG变量");
        rhs_var.tag = 0x25000002u;
        rhs_var.type = kDeclared;
        program.vars.push_back(rhs_var);

        const auto ref_expr = [&builder](const ast::VarDecl& var) {
            ast::Ref ref;
            ref.kind = ast::RefKind::Variable;
            ref.tag = var.tag;
            ref.bound = 1;
            ref.name = var.name;
            const ast::RefId ref_id = builder.add_ref(ref);
            ast::Expr expr;
            expr.kind = ast::ExprKind::RefExpr;
            expr.ref = ref_id;
            return builder.add_expr(expr);
        };
        ast::Stmt assign;
        assign.kind = ast::StmtKind::Assign;
        assign.expr_a = ref_expr(lhs_var);
        assign.expr_b = ref_expr(rhs_var);

        ast::Expr zero;
        zero.kind = ast::ExprKind::Literal;
        zero.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
        zero.value = 0;
        ast::Stmt ret;
        ret.kind = ast::StmtKind::Return;
        ret.expr_a = builder.add_expr(zero);

        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        const ast::StmtId children[] = {builder.add_stmt(assign),
                                        builder.add_stmt(ret)};
        block.kids = builder.add_stmt_children(children);

        ast::Method method;
        method.name = builder.intern("_启动子程序");
        method.tag = 0x04010001u;
        method.ret_type = kInt;
        method.locals = ast::Range{0, 2};
        method.body = builder.add_stmt(block);
        program.methods.push_back(method);

        bind::BindOptions options;
        options.source_name = "b124_alias.e";
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("b124 alias: " + checked.status().to_string());
        }
        errors = checked.value().stats.errors;
        detail = c26_detail(checked.value());
        return {};
    };

    {
        ast::Program program;
        std::uint32_t errors = 0;
        std::string detail;
        if (auto status = run(true, errors, detail, program); !status.ok()) {
            return status;
        }
        if (errors != 0) {
            return fail("b124 alias: 别名存在仍报错 errors=" +
                        std::to_string(errors) + " detail=" + detail);
        }
    }
    {
        ast::Program program;
        std::uint32_t errors = 0;
        std::string detail;
        if (auto status = run(false, errors, detail, program); !status.ok()) {
            return status;
        }
        if (errors != 1 ||
            detail.find("ECL_10044") == std::string::npos) {
            return fail("b124 alias: 无别名应报 1×10044，实际 errors=" +
                        std::to_string(errors) + " detail=" + detail);
        }
    }
    return {};
}

// C40-1：重复声明的 ECL 码细分。ECL 1.2.5.7 实测：
//   重复子程序 → 10128（tmp/r33-r1/ecl_dup.log）
//   重复全局变量 → 10134（tmp/r33-r1/ecl_dupg.log）
//   重复 DLL 命令 → 10131（docs/reference/b18-t2e-toolchain.md §缺陷 4）
// 其余重复声明无 ECL 码证据，保持 DECL_DUPLICATE。
Status test_r33_duplicate_method_code_10128() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    const ast::StringId name = builder.intern("同名");
    for (int i = 0; i < 2; ++i) {
        ast::Method method;
        method.name = name;
        method.tag = 0x04010001u + static_cast<std::uint32_t>(i);
        method.body = builder.add_stmt(block);
        program.methods.push_back(method);
    }
    bind::BindOptions options;
    options.source_name = "r33_dup_method.e";
    auto checked = bind::check_bound_program(program, options);
    if (!checked.ok()) return fail("r33 dup method: " + checked.status().to_string());
    if (checked.value().count("ECL_10128") != 1 ||
        checked.value().count(bind::diagnostic_code_decl_duplicate()) != 0) {
        return fail("r33 dup method: 期望 1×ECL_10128，实际 detail=" +
                    c26_detail(checked.value()));
    }
    return {};
}

Status test_r33_duplicate_global_code_10134() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const ast::StringId name = builder.intern("g");
    for (int i = 0; i < 2; ++i) {
        ast::VarDecl var;
        var.name = name;
        var.tag = 0x05000001u + static_cast<std::uint32_t>(i);
        var.type = bind::kTypeInt;
        program.vars.push_back(var);
    }
    program.globals = ast::Range{0, 2};
    bind::BindOptions options;
    options.source_name = "r33_dup_global.e";
    auto checked = bind::check_bound_program(program, options);
    if (!checked.ok()) return fail("r33 dup global: " + checked.status().to_string());
    if (checked.value().count("ECL_10134") != 1 ||
        checked.value().count(bind::diagnostic_code_decl_duplicate()) != 0) {
        return fail("r33 dup global: 期望 1×ECL_10134，实际 detail=" +
                    c26_detail(checked.value()));
    }
    return {};
}

Status test_r33_duplicate_dll_code_10131() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const ast::StringId name = builder.intern("GetScrollPos");
    for (int i = 0; i < 2; ++i) {
        ast::DllDecl dll;
        dll.name = name;
        dll.tag = 0x0A010001u + static_cast<std::uint32_t>(i);
        dll.dll_name = builder.intern("user32");
        dll.func_name = name;
        program.dlls.push_back(dll);
    }
    bind::BindOptions options;
    options.source_name = "r33_dup_dll.e";
    auto checked = bind::check_bound_program(program, options);
    if (!checked.ok()) return fail("r33 dup dll: " + checked.status().to_string());
    if (checked.value().count("ECL_10131") != 1 ||
        checked.value().count(bind::diagnostic_code_decl_duplicate()) != 0) {
        return fail("r33 dup dll: 期望 1×ECL_10131，实际 detail=" +
                    c26_detail(checked.value()));
    }
    return {};
}

// B104 修正 B100-R8 Q4：模块**公开导出**的同名 DLL 命令/数据类型会让
// 真实消费者 `.e`（含 0x0C 声明表条目）在 ECL“检查重复名称”阶段失败
// （10131/10129）。因此 `options.preserved_tags` 内的克隆 TAG 与落在
// `.e` 0x0C 模块记录区间的复用声明桩，只要同名条目 ≥2 就必须报错。
// 用户决策（2026-12-03 最终口径）：模块导入/导出的 DLL 声明（公开和
// 私有）一律视为“已有绑定”，不参与消费者全局判重；`preserved_tags` /
// 0x0C 记录桩 / 导入标记都不报 10131。
Status test_b100r8_imported_dll_duplicate_scope() {
    const auto build_program = [](const std::vector<std::uint32_t>& tags,
                                  std::uint32_t flag = 0) {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        const ast::StringId name = builder.intern("GetScrollPos");
        for (const std::uint32_t tag : tags) {
            ast::DllDecl dll;
            dll.name = name;
            dll.tag = tag;
            dll.flag = flag;
            dll.dll_name = builder.intern("user32");
            dll.func_name = name;
            program.dlls.push_back(dll);
        }
        return program;
    };
    // 1) 文本工程两个公开导入克隆（preserved_tags）→ 模块导入，不报。
    {
        ast::Program program = build_program({0x0A010001u, 0x0A010002u},
                                             model::kDllPublicFlag);
        bind::BindOptions options;
        options.preserved_tags = {0x0A010001u, 0x0A010002u};
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("b104 imported dup dll: " +
                        checked.status().to_string());
        }
        if (checked.value().count("ECL_10131") != 0 ||
            checked.value().stats.errors != 0) {
            return fail("b104 imported dup dll: 模块导入不应参与判重 detail=" +
                        c26_detail(checked.value()));
        }
    }
    // 2) 两个复用消费者声明桩（0x0C 模块记录区间）→ 模块导出，不报。
    {
        model::ModuleInfo info;
        model::ModuleRecord record;
        record.name = "dupmod";
        record.spaces.push_back(model::ModuleSpace{0x0AE00003u, 2u});
        info.modules.modules.push_back(record);
        model::ModuleInfoScope scope(&info);
        ast::Program program = build_program({0x0AE00003u, 0x0AE00004u});
        bind::BindOptions options;
        options.source_name = "b104_module_record_dup_dll.e";
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("b104 module record dup dll: " +
                        checked.status().to_string());
        }
        if (checked.value().count("ECL_10131") != 0 ||
            checked.value().stats.errors != 0) {
            return fail(
                "b104 module record dup dll: 记录区间不应参与判重 detail=" +
                c26_detail(checked.value()));
        }
    }
    // 3) 消费者本地声明 + 模块公开导入同名 → 本地仅 1 条，不报。
    {
        ast::Program program = build_program({0x0A020001u, 0x0A010002u});
        program.dlls[1].flag = model::kDllPublicFlag;
        bind::BindOptions options;
        options.source_name = "b104_local_imported_dup_dll.e";
        options.preserved_tags = {0x0A010002u};
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("b104 local/imported same dll: " +
                        checked.status().to_string());
        }
        if (checked.value().count("ECL_10131") != 0 ||
            checked.value().stats.errors != 0) {
            return fail(
                "b104 local/imported same dll: 模块导入不应参与判重 detail=" +
                c26_detail(checked.value()));
        }
    }
    // 4) `.e` 裸模块记录（`--module-decls`）克隆的公开声明 → 模块导入，
    //    不报。
    {
        ast::Program program = build_program({0x0A010001u, 0x0A010002u},
                                             model::kDllPublicFlag);
        bind::BindOptions options;
        options.source_name = "b104_bare_record_dup_dll.e";
        options.preserved_tags = {0x0A010001u, 0x0A010002u};
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("b104 bare record dup dll: " +
                        checked.status().to_string());
        }
        if (checked.value().count("ECL_10131") != 0 ||
            checked.value().stats.errors != 0) {
            return fail(
                "b104 bare record dup dll: 裸记录克隆不应参与判重 detail=" +
                c26_detail(checked.value()));
        }
    }
    return {};
}

// 用户决策（2026-12-03 最终口径）：0x0C 记录空间的模块导出 DLL（无论
// flag=0x4 模块导入标记还是 flag=0）一律视为“已有绑定”，不参与消费者
// 全局判重 → 0×ECL_10131。旧 B137 import-aware 豁免规则已被此覆盖。
Status test_dll_name_uniqueness_module_imports_excluded() {
    const auto build_program = [](std::uint32_t flag) {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        const ast::StringId name = builder.intern("CloseClipboard");
        for (const std::uint32_t tag : {0x0A78A422u, 0x0A78AA35u}) {
            ast::DllDecl dll;
            dll.name = name;
            dll.tag = tag;
            dll.flag = flag;
            dll.ret_type = 0x80000002u;  // 逻辑型
            dll.dll_name = builder.intern("user32.dll");
            dll.func_name = name;
            program.dlls.push_back(dll);
        }
        return program;
    };
    const auto run_case = [&](std::uint32_t flag) {
        model::ModuleInfo info;
        model::ModuleRecord record;
        record.name = "event_mod";
        record.spaces.push_back(model::ModuleSpace{0x0A78A000u, 0x1000u});
        info.modules.modules.push_back(record);
        model::ModuleInfoScope scope(&info);
        ast::Program program = build_program(flag);
        bind::BindOptions options;
        options.source_name = "b137_dll_import_flag.e";
        return bind::check_bound_program(program, options);
    };
    // flag=0x4：模块导入声明桩 → 不参与全局判重。
    {
        auto checked = run_case(model::kDllImportFlag);
        if (!checked.ok()) {
            return fail("b137 dll import flag: " + checked.status().to_string());
        }
        if (checked.value().count("ECL_10131") != 0 ||
            checked.value().stats.errors != 0) {
            return fail("b137 dll import flag: 模块导入不应参与判重 detail=" +
                        c26_detail(checked.value()));
        }
    }
    // flag=0（t2e 声明桩，仍在记录的模块空间）：同样不报。
    {
        auto checked = run_case(0);
        if (!checked.ok()) {
            return fail("b137 dll stub flag0: " +
                        checked.status().to_string());
        }
        if (checked.value().count("ECL_10131") != 0 ||
            checked.value().stats.errors != 0) {
            return fail("b137 dll stub flag0: 模块导出不应参与判重 detail=" +
                        c26_detail(checked.value()));
        }
    }
    return {};
}

// 用户决策（2026-12-03 最终口径）：模块导入/导出的 DLL 声明（公开和
// 私有）一律视为“已有绑定”，不参与消费者全局同名检查。DLL-DLL 与
// DLL-子程序同名都不报；只有消费者本地 DLL 参与。
Status test_module_dll_excluded_from_global_names() {
    const auto build_program = [](std::uint32_t flag, int dll_count) {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        const ast::StringId name = builder.intern("模块内部命令");
        for (int i = 0; i < dll_count; ++i) {
            ast::DllDecl dll;
            dll.name = name;
            dll.tag = 0x0A010001u + static_cast<std::uint32_t>(i);
            dll.flag = flag;
            dll.dll_name = builder.intern("user32.dll");
            dll.func_name = builder.intern("MessageBoxA");
            program.dlls.push_back(dll);
        }
        ast::Method method;
        method.name = name;
        method.tag = 0x04000001u;
        method.body = builder.add_stmt(block);
        program.methods.push_back(method);
        return program;
    };
    // 1) 私有模块内部 DLL（导入记录、无公开位）+ 消费者子程序同名 → 不报。
    {
        ast::Program program = build_program(0, 1);
        bind::BindOptions options;
        options.source_name = "private_module_dll_method.e";
        options.preserved_tags = {0x0A010001u};
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("private module dll: " + checked.status().to_string());
        }
        if (checked.value().stats.errors != 0 ||
            checked.value().count("DECL_DLL_METHOD_DUPLICATE") != 0 ||
            checked.value().count("ECL_10131") != 0) {
            return fail("private module dll: 私有模块 DLL 不应参与全局判重 detail=" +
                        c26_detail(checked.value()));
        }
    }
    // 2) 私有模块内部两个同名 DLL → 不报全局 10131（各自模块内绑定）。
    {
        ast::Program program = build_program(0, 2);
        bind::BindOptions options;
        options.source_name = "private_module_dll_dup.e";
        options.preserved_tags = {0x0A010001u, 0x0A010002u};
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("private module dll dup: " +
                        checked.status().to_string());
        }
        if (checked.value().stats.errors != 0 ||
            checked.value().count("ECL_10131") != 0) {
            return fail("private module dll dup: 私有模块同名 DLL 不应报 10131 detail=" +
                        c26_detail(checked.value()));
        }
    }
    // 3) 模块公开导出的 DLL（公开位 0x2）+ 消费者子程序同名 → 不报
    //    （模块导出视为“已有绑定”）。
    {
        ast::Program program = build_program(model::kDllPublicFlag, 1);
        bind::BindOptions options;
        options.source_name = "public_module_dll_method.e";
        options.preserved_tags = {0x0A010001u};
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("public module dll: " + checked.status().to_string());
        }
        if (checked.value().count("DECL_DLL_METHOD_DUPLICATE") != 0 ||
            checked.value().stats.errors != 0) {
            return fail("public module dll: 模块导出不应参与判重 detail=" +
                        c26_detail(checked.value()));
        }
    }
    return {};
}

// 用户补充修正（2026-12-03）：DLL 命令只与**子程序**同名报错。类成员
// 方法不属于子程序，不占全局命名空间：类程序集（0x49 空间 / 导入类 TAG）
// 的方法与公开 DLL 同名 → 不报；普通/窗口程序集的子程序/事件方法同名 →
// 报 DECL_DLL_METHOD_DUPLICATE。
Status test_class_method_dll_name_uniqueness() {
    struct Case {
        const char* label;
        std::string_view method_name;
        std::uint32_t owner;
        std::uint32_t assembly_tag;
        bool add_assembly;
        bool class_assembly;
        bool imported_class;
        std::uint32_t expected_cross;
    };
    const Case cases[] = {
        // 类程序集成员方法同名 → 不报。
        {"class method", "同名目标", 0x49000001u, 0x49000001u, true, true,
         false, 0u},
        // 导入模块类 TAG（不在 0x49 空间，由 imported_class_tags 标记）→ 不报。
        {"imported class method", "同名目标", 0x09000003u, 0u, false, false,
         true, 0u},
        // 普通程序集子程序同名 → 报。
        {"assembly subroutine", "同名目标", 0x09000001u, 0x09000001u, true,
         false, false, 1u},
        // 窗口程序集事件方法同名 → 报。
        {"event subroutine", "_按钮_被单击", 0x19000001u, 0x19000001u, true,
         false, false, 1u},
    };
    for (const Case& item : cases) {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        ast::DllDecl dll;
        dll.name = builder.intern(item.method_name);
        dll.tag = 0x0A020001u;
        dll.flag = model::kDllPublicFlag;
        dll.dll_name = builder.intern("user32.dll");
        dll.func_name = builder.intern("MessageBoxA");
        program.dlls.push_back(dll);
        ast::Method method;
        method.name = builder.intern(item.method_name);
        method.tag = 0x04000001u;
        method.owner = item.owner;
        method.body = builder.add_stmt(block);
        program.methods.push_back(method);
        if (item.add_assembly) {
            ast::Assembly assembly;
            assembly.name =
                builder.intern(item.class_assembly ? "类" : "程序集");
            assembly.tag = item.assembly_tag;
            assembly.methods = ast::Range{0, 1};
            program.assemblies.push_back(assembly);
        }
        bind::BindOptions options;
        options.source_name = std::string("class_method_dll_") + item.label;
        if (item.imported_class) {
            options.imported_class_tags = {item.owner};
        }
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail(std::string("class-method dll ") + item.label + ": " +
                        checked.status().to_string());
        }
        if (checked.value().count("DECL_DLL_METHOD_DUPLICATE") !=
                item.expected_cross ||
            checked.value().stats.errors != item.expected_cross) {
            return fail(std::string("class-method dll ") + item.label +
                        ": cross=" +
                        std::to_string(
                            checked.value().count("DECL_DLL_METHOD_DUPLICATE")) +
                        " detail=" + c26_detail(checked.value()));
        }
    }
    return {};
}

// 用户决策（2026-12-03 追加）：调用名命中 DLL 命令后参数必须严格匹配；
// 不匹配报参数错误且不得回退到同名子程序/库命令；多个同名 DLL（如模块
// 导出的多个公开签名）按签名选唯一匹配，无匹配报错、多匹配报歧义。
Status test_dll_call_strict_signature() {
    struct DllSpec {
        std::uint32_t tag;
        std::vector<std::uint32_t> params;
        std::uint32_t flag;
    };
    struct Built {
        ast::Program program;
        ast::RefId call_ref = 0;
    };
    enum class Arg { None, Int, Text };
    const auto build = [](const std::vector<DllSpec>& specs, bool add_sub,
                          Arg arg) {
        Built out;
        ast::AstBuilder builder(out.program.arena);
        const ast::StringId name = builder.intern("Foo");
        for (const DllSpec& spec : specs) {
            ast::DllDecl dll;
            dll.name = name;
            dll.tag = spec.tag;
            dll.flag = spec.flag;
            dll.ret_type = bind::kTypeInt;
            dll.dll_name = builder.intern("user32.dll");
            dll.func_name = builder.intern("MessageBoxA");
            const std::uint32_t begin =
                static_cast<std::uint32_t>(out.program.vars.size());
            for (std::size_t i = 0; i < spec.params.size(); ++i) {
                ast::VarDecl param;
                param.tag = spec.tag + 0x100u + static_cast<std::uint32_t>(i);
                param.type = spec.params[i];
                param.name = builder.intern("p");
                out.program.vars.push_back(param);
            }
            dll.params = {begin,
                          static_cast<std::uint32_t>(spec.params.size())};
            out.program.dlls.push_back(dll);
        }
        if (add_sub) {
            ast::Method sub;
            sub.name = name;
            sub.tag = 0x04000010u;
            sub.ret_type = bind::kTypeInt;
            ast::VarDecl param;
            param.tag = 0x25000010u;
            param.type = bind::kTypeInt;
            param.name = builder.intern("a");
            const std::uint32_t begin =
                static_cast<std::uint32_t>(out.program.vars.size());
            out.program.vars.push_back(param);
            sub.params = {begin, 1};
            ast::Stmt empty;
            empty.kind = ast::StmtKind::Empty;
            sub.body = builder.add_stmt(empty);
            out.program.methods.push_back(sub);
        }
        ast::Ref call;
        call.kind = ast::RefKind::Method;
        call.name = name;
        call.lib = 0xFFFEu;
        call.bound = 0;
        out.call_ref = builder.add_ref(call);
        std::vector<ast::ExprId> args;
        if (arg != Arg::None) {
            ast::Expr literal;
            literal.kind = ast::ExprKind::Literal;
            if (arg == Arg::Int) {
                literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
                literal.value = 1;
            } else {
                literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Text);
                literal.text = builder.intern("x");
            }
            args.push_back(builder.add_expr(literal));
        }
        ast::Stmt call_stmt;
        call_stmt.kind = ast::StmtKind::CallStmt;
        call_stmt.ref = out.call_ref;
        call_stmt.kids = builder.add_expr_children(args);
        const ast::StmtId call_id = builder.add_stmt(call_stmt);
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        block.kids = builder.add_stmt_children(
            std::span<const ast::StmtId>(&call_id, 1));
        ast::Method startup;
        startup.name = builder.intern("_启动子程序");
        startup.tag = 0x04000001u;
        startup.body = builder.add_stmt(block);
        out.program.methods.push_back(startup);
        return out;
    };
    const auto run = [](Built& built, const std::vector<std::uint32_t>& tags,
                        std::vector<bind::BindDiagnostic>* diagnostics) {
        bind::BindOptions options;
        options.source_name = "dll_call_strict.e";
        options.load_library_metadata = false;
        options.preserved_tags = tags;
        auto bound = bind::bind_program(built.program, options);
        if (!bound.ok()) return std::string();
        if (diagnostics != nullptr) *diagnostics = bound.value().diagnostics;
        return std::to_string(bound.value().stats.errors);
    };
    const auto has_code = [](const std::vector<bind::BindDiagnostic>& diags,
                             const char* code) {
        for (const bind::BindDiagnostic& diagnostic : diags) {
            if (diagnostic.code == code) return true;
        }
        return false;
    };
    const std::uint32_t int_type = bind::kTypeInt;
    const std::uint32_t text_type = bind::kTypeText;
    // 1) 本地 DLL Foo(int,int)，调用 Foo(1) → 10056，且不回退同名子程序
    //    （同名子程序只收 1 个参数，若回退会成功绑定）。
    {
        Built built = build({{0x0A020001u, {int_type, int_type}, 0}}, true,
                            Arg::Int);
        std::vector<bind::BindDiagnostic> diags;
        run(built, {}, &diags);
        const ast::Ref* call = ast::ref_at(built.program, built.call_ref);
        if (call == nullptr || call->kind != ast::RefKind::Dll ||
            call->tag != built.program.dlls.front().tag) {
            return fail("dll-call strict: 未绑定本地 DLL（疑似回退子程序）");
        }
        if (!has_code(diags, "ECL_10056")) {
            return fail("dll-call strict: Foo(1) 应报 ECL_10056");
        }
    }
    // 2) 类型不匹配 → 10044。
    {
        Built built = build({{0x0A020002u, {int_type}, 0}}, false, Arg::Text);
        std::vector<bind::BindDiagnostic> diags;
        run(built, {}, &diags);
        const ast::Ref* call = ast::ref_at(built.program, built.call_ref);
        if (call == nullptr || call->kind != ast::RefKind::Dll) {
            return fail("dll-call strict: 类型不匹配未绑定 DLL");
        }
        if (!has_code(diags, "ECL_10044")) {
            return fail("dll-call strict: Foo(text) 应报 ECL_10044");
        }
    }
    // 3) 同名模块导出 DLL 两个签名（int / text），Foo(1) 唯一匹配 int。
    {
        Built built = build({{0x0A020011u, {int_type}, model::kDllPublicFlag},
                             {0x0A020012u, {text_type},
                              model::kDllPublicFlag}},
                            false, Arg::Int);
        std::vector<bind::BindDiagnostic> diags;
        run(built, {0x0A020011u, 0x0A020012u}, &diags);
        const ast::Ref* call = ast::ref_at(built.program, built.call_ref);
        if (call == nullptr || call->kind != ast::RefKind::Dll ||
            call->tag != built.program.dlls.front().tag) {
            return fail("dll-call strict: 多签名未唯一匹配 int DLL");
        }
        if (has_code(diags, "ECL_10056") || has_code(diags, "ECL_10044") ||
            has_code(diags, bind::diagnostic_code_ambiguous())) {
            return fail("dll-call strict: 唯一匹配仍报参数/歧义错误");
        }
    }
    // 4) 同上多个签名，调用 Foo() → 无匹配，报参数错误（10056）。
    {
        Built built = build({{0x0A020011u, {int_type}, model::kDllPublicFlag},
                             {0x0A020012u, {text_type},
                              model::kDllPublicFlag}},
                            false, Arg::None);
        std::vector<bind::BindDiagnostic> diags;
        run(built, {0x0A020011u, 0x0A020012u}, &diags);
        if (!has_code(diags, "ECL_10056")) {
            return fail("dll-call strict: 无匹配签名应报 ECL_10056");
        }
    }
    // 5) 两个同名 DLL 签名都匹配 → 歧义，不静默取第一个。
    {
        Built built = build({{0x0A020011u, {int_type}, model::kDllPublicFlag},
                             {0x0A020012u, {int_type},
                              model::kDllPublicFlag}},
                            false, Arg::Int);
        std::vector<bind::BindDiagnostic> diags;
        run(built, {0x0A020011u, 0x0A020012u}, &diags);
        if (!has_code(diags, bind::diagnostic_code_ambiguous())) {
            return fail("dll-call strict: 多匹配应报 BIND_AMBIGUOUS");
        }
    }
    return {};
}

// 用户决策（2026-12-16）：易模块工程（程序类型 1000）导入的依赖模块各自
// 公开的同名 DLL 命令不属于本工程重复声明。模块导入判据（0x4 导入标记 /
// 0x0C 记录区间 / preserved_tags）在**任何**工程类型下都豁免；本地同名
// 两条照报 10131。ECL 实测 `main_fix.e`（12 个 0x0C 依赖模块）接受两个
// 依赖模块各自公开的同名 `CoInitialize`/`CoUninitialize`（rc=0）。
Status test_module_project_imported_dll_same_name_ok() {
    model::ModuleInfo info;
    for (const auto& [module_name, space] :
         {std::pair<const char*, std::uint32_t>{"精易模块", 0x0A07E410u},
          std::pair<const char*, std::uint32_t>{"鱼刺类_HTTP",
                                                0x0A07FB9Fu}}) {
        model::ModuleRecord record;
        record.name = module_name;
        record.spaces.push_back(model::ModuleSpace{space, 0x1000u});
        info.modules.modules.push_back(record);
    }
    model::ModuleInfoScope scope(&info);
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const ast::StringId name = builder.intern("CoInitialize");
    for (const std::uint32_t tag : {0x0A07E410u + 601u, 0x0A07FB9Fu + 3u}) {
        ast::DllDecl dll;
        dll.name = name;
        dll.tag = tag;
        dll.flag = model::kDllImportFlag;
        dll.ret_type = bind::kTypeInt;
        dll.dll_name = builder.intern("ole32.dll");
        dll.func_name = name;
        program.dlls.push_back(dll);
    }
    bind::BindOptions options;
    options.source_name = "main_fix.e";
    options.module_project = true;
    options.load_library_metadata = false;
    auto checked = bind::check_bound_program(program, options);
    if (!checked.ok()) {
        return fail("module_project imported dll: " +
                    checked.status().to_string());
    }
    if (checked.value().count("ECL_10131") != 0 ||
        checked.value().stats.errors != 0) {
        return fail(
            "module_project imported dll: 依赖模块同名 DLL 不应报 10131 "
            "detail=" +
            c26_detail(checked.value()));
    }
    return {};
}

// 同上：模块工程**自身源码**声明的两条同名 DLL（无 0x4 导入标记、TAG
// 不在任何依赖记录区间）仍是本地声明，本地同名两条照报 10131。
Status test_module_project_local_dll_duplicate_reports() {
    model::ModuleInfo info;
    for (const auto& [module_name, space] :
         {std::pair<const char*, std::uint32_t>{"精易模块", 0x0A07E410u},
          std::pair<const char*, std::uint32_t>{"鱼刺类_HTTP",
                                                0x0A07FB9Fu}}) {
        model::ModuleRecord record;
        record.name = module_name;
        record.spaces.push_back(model::ModuleSpace{space, 0x1000u});
        info.modules.modules.push_back(record);
    }
    model::ModuleInfoScope scope(&info);
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const ast::StringId name = builder.intern("CoInitialize");
    for (const std::uint32_t tag : {0x0A010001u, 0x0A010002u}) {
        ast::DllDecl dll;
        dll.name = name;
        dll.tag = tag;
        dll.flag = 0;
        dll.ret_type = bind::kTypeInt;
        dll.dll_name = builder.intern("ole32.dll");
        dll.func_name = name;
        program.dlls.push_back(dll);
    }
    bind::BindOptions options;
    options.source_name = "local_dup.e";
    options.module_project = true;
    options.load_library_metadata = false;
    auto checked = bind::check_bound_program(program, options);
    if (!checked.ok()) {
        return fail("module_project local dll dup: " +
                    checked.status().to_string());
    }
    if (checked.value().count("ECL_10131") != 1 ||
        checked.value().stats.errors != 1) {
        return fail(
            "module_project local dll dup: 本地同名两条应报 1×ECL_10131 "
            "detail=" +
            c26_detail(checked.value()));
    }
    return {};
}

// 用户补充（2026-12-16）：模块导入同名 DLL 的**调用侧**语义——
//   - 文本工程（无 TAG、按名解析）多个同签名候选无法唯一确定 → 报歧义；
//   - `.e`（TAG 已绑定）同一调用 → 正常绑定，不报错。
Status test_module_imported_dll_call_ambiguous() {
    struct Built {
        ast::Program program;
        ast::RefId call_ref = 0;
    };
    const auto build = [](bool tag_bound) {
        Built out;
        ast::AstBuilder builder(out.program.arena);
        const ast::StringId name = builder.intern("CoInitialize");
        for (const std::uint32_t tag : {0x0A07E410u + 601u,
                                        0x0A07FB9Fu + 3u}) {
            ast::DllDecl dll;
            dll.name = name;
            dll.tag = tag;
            dll.flag = model::kDllImportFlag;
            dll.ret_type = bind::kTypeInt;
            dll.dll_name = builder.intern("ole32.dll");
            dll.func_name = name;
            out.program.dlls.push_back(dll);
        }
        ast::Ref call;
        call.kind = tag_bound ? ast::RefKind::Dll : ast::RefKind::Method;
        call.name = name;
        call.lib = 0xFFFEu;
        // `.e`：实际 TAG 已由官方编译器/parse_e 写入，绑定阶段跳过。
        call.bound = tag_bound ? 1u : 0u;
        call.tag = tag_bound ? 0x0A07E410u + 601u : 0u;
        out.call_ref = builder.add_ref(call);
        ast::Stmt call_stmt;
        call_stmt.kind = ast::StmtKind::CallStmt;
        call_stmt.ref = out.call_ref;
        const ast::StmtId call_id = builder.add_stmt(call_stmt);
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        block.kids = builder.add_stmt_children(
            std::span<const ast::StmtId>(&call_id, 1));
        ast::Method method;
        method.name = builder.intern("测试子程序");
        method.tag = 0x04000001u;
        method.body = builder.add_stmt(block);
        out.program.methods.push_back(method);
        return out;
    };
    const std::vector<std::uint32_t> tags = {0x0A07E410u + 601u,
                                             0x0A07FB9Fu + 3u};
    const auto run = [&](Built& built, std::string_view source_name,
                         bool trust_tag_refs) {
        bind::BindOptions options;
        options.source_name = std::string(source_name);
        options.trust_tag_refs = trust_tag_refs;
        options.preserved_tags = tags;
        options.load_library_metadata = false;
        return bind::bind_program(built.program, options);
    };
    // 1) 文本工程：无 TAG，两条同签名候选 → BIND_AMBIGUOUS。
    {
        Built built = build(false);
        auto bound = run(built, "", false);
        if (!bound.ok()) {
            return fail("module imported dll call txt: " +
                        bound.status().to_string());
        }
        const bool ambiguous =
            bound.value().count(bind::diagnostic_code_ambiguous()) != 0;
        if (!ambiguous || bound.value().stats.errors == 0) {
            return fail(
                "module imported dll call txt: 同签名多候选应报歧义 detail=" +
                c26_detail(bound.value()));
        }
    }
    // 2) `.e`：TAG 已绑定 → 正常绑定，不报错。
    {
        Built built = build(true);
        auto bound = run(built, "module_imported_call.e", true);
        if (!bound.ok()) {
            return fail("module imported dll call e: " +
                        bound.status().to_string());
        }
        if (bound.value().stats.errors != 0) {
            return fail(
                "module imported dll call e: TAG 已绑定不应报错 detail=" +
                c26_detail(bound.value()));
        }
    }
    return {};
}

// 用户决策（2026-12-03）：DLL 命令与子程序同名一律报
// DECL_DLL_METHOD_DUPLICATE（DLL 命令等价于全局静态方法）。只按名字，
// 不看目标 DLL/函数/参数/返回类型；覆盖全局方法、程序集方法、事件
// （程序集方法）与导入模块公开方法（隐藏容器方法）。
Status test_dll_method_name_uniqueness() {
    const auto build_program = [](bool same_name, bool with_assembly) {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        ast::DllDecl dll;
        dll.name = builder.intern("同名命令");
        dll.tag = 0x0A020001u;
        dll.dll_name = builder.intern("user32.dll");
        dll.func_name = builder.intern("MessageBoxA");
        program.dlls.push_back(dll);

        ast::Method method;
        method.name = builder.intern(same_name ? "同名命令" : "别的子程序");
        method.tag = 0x04000001u;
        method.body = builder.add_stmt(block);
        if (with_assembly) {
            method.owner = 0x09000001u;
            ast::Assembly assembly;
            assembly.name = builder.intern("__HIDDEN_TEMP_MOD__");
            assembly.tag = 0x09000001u;
            assembly.methods = ast::Range{0, 1};
            program.assemblies.push_back(assembly);
        }
        program.methods.push_back(method);
        return program;
    };
    const auto count_code = [](const bind::BindResult& result,
                               const char* code) {
        return result.count(code);
    };
    // 1) 全局方法同名 → 报错。
    {
        ast::Program program = build_program(true, false);
        bind::BindOptions options;
        options.source_name = "dll_method_same_global.e";
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("dll-method global: " + checked.status().to_string());
        }
        if (count_code(checked.value(), "DECL_DLL_METHOD_DUPLICATE") != 1 ||
            checked.value().count("ECL_10131") != 0) {
            return fail("dll-method global: 应报 1×DECL_DLL_METHOD_DUPLICATE detail=" +
                        c26_detail(checked.value()));
        }
    }
    // 2) 导入模块公开方法（隐藏容器）同名 → 模块方法不参与，不报。
    {
        ast::Program program = build_program(true, true);
        bind::BindOptions options;
        options.source_name = "dll_method_same_import.e";
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("dll-method import: " + checked.status().to_string());
        }
        if (count_code(checked.value(), "DECL_DLL_METHOD_DUPLICATE") != 0 ||
            checked.value().stats.errors != 0) {
            return fail("dll-method import: 模块方法不应参与交叉判重 detail=" +
                        c26_detail(checked.value()));
        }
    }
    // 3) 不同名（同目标 API 无关）→ 0。
    {
        ast::Program program = build_program(false, false);
        bind::BindOptions options;
        options.source_name = "dll_method_distinct.e";
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("dll-method distinct: " +
                        checked.status().to_string());
        }
        if (checked.value().stats.errors != 0 ||
            count_code(checked.value(), "DECL_DLL_METHOD_DUPLICATE") != 0) {
            return fail("dll-method distinct: 不同名不应报 detail=" +
                        c26_detail(checked.value()));
        }
    }
    // 4) DLL-DLL + 方法同名：只报 DLL-DLL 10131（每名字一条，不重复交叉）。
    {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        const ast::StringId name = builder.intern("三向同名");
        for (int i = 0; i < 2; ++i) {
            ast::DllDecl dll;
            dll.name = name;
            dll.tag = 0x0A020010u + static_cast<std::uint32_t>(i);
            dll.dll_name = builder.intern(i == 0 ? "a.dll" : "b.dll");
            dll.func_name = builder.intern(i == 0 ? "FuncA" : "FuncB");
            program.dlls.push_back(dll);
        }
        ast::Method method;
        method.name = name;
        method.tag = 0x04000010u;
        method.body = builder.add_stmt(block);
        program.methods.push_back(method);
        bind::BindOptions options;
        options.source_name = "dll_method_three_way.e";
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("dll-method three way: " +
                        checked.status().to_string());
        }
        if (checked.value().count("ECL_10131") != 1 ||
            count_code(checked.value(), "DECL_DLL_METHOD_DUPLICATE") != 0 ||
            checked.value().stats.errors != 1) {
            return fail("dll-method three way: 应只报 1×ECL_10131 detail=" +
                        c26_detail(checked.value()));
        }
    }
    return {};
}

// B104：数据类型判重（ECL_10129）正反例。本地重复类型不再报通用
// DECL_DUPLICATE；文本工程的公开导入克隆与消费者声明桩同名 ≥2 → 10129；
// 本地 + 导入同名、`.e` 裸记录克隆、私有合成名（不同名）→ 0。
Status test_b104_duplicate_type_code_10129() {
    const auto build_program = [](const std::vector<std::uint32_t>& tags) {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        const ast::StringId name = builder.intern("重复类型");
        for (const std::uint32_t tag : tags) {
            ast::TypeDecl type;
            type.name = name;
            type.tag = tag;
            program.types.push_back(type);
        }
        return program;
    };
    // 1) 消费者本地两个同名类型 → 1×ECL_10129（不是 DECL_DUPLICATE）。
    {
        ast::Program program = build_program({0x41010001u, 0x41010002u});
        bind::BindOptions options;
        options.source_name = "b104_local_dup_type.e";
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("b104 local dup type: " +
                        checked.status().to_string());
        }
        if (checked.value().count("ECL_10129") != 1 ||
            checked.value().count(bind::diagnostic_code_decl_duplicate()) !=
                0 ||
            checked.value().stats.errors != 1) {
            return fail("b104 local dup type: 期望 1×ECL_10129 detail=" +
                        c26_detail(checked.value()));
        }
    }
    // 2) 文本工程导入两个公开同名类型克隆 → 1×ECL_10129。
    {
        ast::Program program = build_program({0x41010001u, 0x41010002u});
        bind::BindOptions options;
        options.preserved_tags = {0x41010001u, 0x41010002u};
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("b104 imported dup type: " +
                        checked.status().to_string());
        }
        if (checked.value().count("ECL_10129") != 1 ||
            checked.value().stats.errors != 1) {
            return fail("b104 imported dup type: 期望 1×ECL_10129 detail=" +
                        c26_detail(checked.value()));
        }
    }
    // 3) `.e` 0x0C 模块记录区间两条同名声明桩 → 1×ECL_10129。
    {
        model::ModuleInfo info;
        model::ModuleRecord record;
        record.name = "dupmod";
        record.spaces.push_back(model::ModuleSpace{0x41E00003u, 2u});
        info.modules.modules.push_back(record);
        model::ModuleInfoScope scope(&info);
        ast::Program program = build_program({0x41E00003u, 0x41E00004u});
        bind::BindOptions options;
        options.source_name = "b104_record_dup_type.e";
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("b104 record dup type: " +
                        checked.status().to_string());
        }
        if (checked.value().count("ECL_10129") != 1 ||
            checked.value().stats.errors != 1) {
            return fail("b104 record dup type: 期望 1×ECL_10129 detail=" +
                        c26_detail(checked.value()));
        }
    }
    // 4) 本地声明 + 导入同名 → 0（本地优先）。
    {
        ast::Program program = build_program({0x41020001u, 0x41010002u});
        bind::BindOptions options;
        options.source_name = "b104_local_imported_type.e";
        options.preserved_tags = {0x41010002u};
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("b104 local/imported type: " +
                        checked.status().to_string());
        }
        if (checked.value().count("ECL_10129") != 0 ||
            checked.value().stats.errors != 0) {
            return fail(
                "b104 local/imported type: 本地/导入同名被误报 detail=" +
                c26_detail(checked.value()));
        }
    }
    // 5) `.e` 裸记录克隆同名 → 0（ECL 接受，b104 §3.2）。
    {
        ast::Program program = build_program({0x41010001u, 0x41010002u});
        bind::BindOptions options;
        options.source_name = "b104_bare_record_dup_type.e";
        options.preserved_tags = {0x41010001u, 0x41010002u};
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("b104 bare record dup type: " +
                        checked.status().to_string());
        }
        if (checked.value().count("ECL_10129") != 0 ||
            checked.value().stats.errors != 0) {
            return fail(
                "b104 bare record dup type: 裸记录克隆被误报 detail=" +
                c26_detail(checked.value()));
        }
    }
    return {};
}

// B100-R8 Q4：模块导入的同名同签名多候选按模块/方法表顺序绑定第一个。
// ECL 消费者导入含重复子程序的 `.ec` rc=1 接受，调用命中第一个实现
// （探针 q4_call_dup_method 运行输出 1）。仅对全部候选都是模块导入符号
// （TAG ∈ preserved_tags）且签名一致时生效；源码本地同名仍报歧义。
Status test_b100r8_imported_method_duplicate_first() {
    constexpr std::uint32_t kInt = bind::kTypeInt;
    const auto bind_once = [&](bool imported, ast::Program& program,
                               ast::RefId& call_ref,
                               bind::BindResult& result) -> Status {
        C26AstHelpers ast(program);
        ast::AstBuilder& builder = ast.builder;
        program.libraries.push_back(builder.intern("krnln"));
        const ast::StringId name = builder.intern("同名");
        const auto add_method = [&](ast::StringId method_name,
                                    std::uint32_t tag, std::uint32_t owner,
                                    const std::vector<ast::StmtId>& body) {
            ast::Method method;
            method.name = method_name;
            method.tag = tag;
            method.owner = owner;
            method.attr = owner == 0 ? 0u : 8u;
            method.ret_type = kInt;
            method.body = ast.block(body);
            program.methods.push_back(method);
        };
        add_method(name, 0x04000002u, 0x09000001u, {ast.int_return()});
        add_method(name, 0x04000003u, 0x09000001u, {ast.int_return()});
        ast::Assembly assembly;
        // 集成容器：与 t2e 的 __HIDDEN_TEMP_MOD__ / __ecmod* 同形，
        // 模块方法重复不由消费者判重（ECL 模块内部重复不致命）。
        assembly.name = builder.intern("__HIDDEN_TEMP_MOD__");
        assembly.tag = 0x09000001u;
        assembly.methods = ast::Range{0, 2};
        program.assemblies.push_back(assembly);
        ast::Ref call;
        call.kind = ast::RefKind::Method;
        call.lib = 0xFFFEu;
        call.tag = 0;
        call.bound = 0;
        call.name = name;
        call_ref = builder.add_ref(call);
        ast::Stmt call_stmt;
        call_stmt.kind = ast::StmtKind::CallStmt;
        call_stmt.ref = call_ref;
        const ast::StmtId call_id = builder.add_stmt(call_stmt);
        add_method(builder.intern("_启动子程序"), 0x04000004u, 0,
                   {call_id, ast.int_return()});
        bind::BindOptions options;
        options.source_name = "b100r8_imported_dup_method.e";
        options.fixed_tags = {0x04000002u, 0x04000003u, 0x04000004u,
                              0x09000001u};
        if (imported) {
            options.preserved_tags = {0x04000002u, 0x04000003u};
        }
        auto bound = bind::bind_program(program, options);
        if (!bound.ok()) {
            return fail("b100r8 imported dup method: " +
                        bound.status().to_string());
        }
        result = bound.take();
        return {};
    };
    // 1) 导入符号：绑定第一个实现（0x04000002），无歧义诊断。
    {
        ast::Program program;
        ast::RefId call_ref = 0;
        bind::BindResult result;
        if (Status status = bind_once(true, program, call_ref, result);
            !status.ok()) {
            return status;
        }
        const ast::Ref& bound = program.arena.refs[call_ref - 1];
        if (result.stats.errors != 0 || result.count("BIND_AMBIGUOUS") != 0) {
            return fail("b100r8 imported dup method: 导入重复未按第一个绑定 "
                        "detail=" +
                        c26_detail(result));
        }
        if (bound.bound == 0 || bound.tag != 0x04000002u) {
            return fail("b100r8 imported dup method: tag=" +
                        std::to_string(bound.tag) + " bound=" +
                        std::to_string(bound.bound));
        }
    }
    // 2) 源码本地同名同签名（无 preserved_tags）：仍报 BIND_AMBIGUOUS。
    {
        ast::Program program;
        ast::RefId call_ref = 0;
        bind::BindResult result;
        if (Status status = bind_once(false, program, call_ref, result);
            !status.ok()) {
            return status;
        }
        if (result.count("BIND_AMBIGUOUS") != 1 ||
            result.stats.errors != 1) {
            return fail("b100r8 local dup method: 源码重复未报歧义 detail=" +
                        c26_detail(result));
        }
    }
    return {};
}

// B101：跨模块/同模块同名同签名方法的 ECL 选择规则（ECL 1.2.5.7，
// docs/reference/b101-consumer-diag-probes.md §3）：
//   - 跨模块 → 最后一个导入模块的实现；
//   - 同模块 → 第一个实现；
//   - 签名不同 → 仍报 BIND_AMBIGUOUS（CLAUDE.md 验收口径 0）。
struct B101MethodDef {
    std::uint32_t method_tag = 0;
    std::uint32_t owner_tag = 0;
    std::uint32_t module = 0;   // imported_module_spaces 下标（导入顺序）
    std::uint32_t params = 0;   // 形参个数（签名比较用）
};

Status b101_bind_duplicate_method_call(const std::vector<B101MethodDef>& defs,
                                       std::uint32_t& bound_tag,
                                       std::uint32_t& ambiguous_count) {
    constexpr std::uint32_t kInt = bind::kTypeInt;
    constexpr std::uint32_t kStartupTag = 0x04000001u;
    ast::Program program;
    C26AstHelpers ast(program);
    ast::AstBuilder& builder = ast.builder;
    program.libraries.push_back(builder.intern("krnln"));
    const ast::StringId name = builder.intern("同名");
    std::uint32_t module_count = 0;
    for (const B101MethodDef& def : defs) {
        if (def.module + 1 > module_count) module_count = def.module + 1;
    }
    std::vector<std::vector<bind::ModuleTagSpace>> spaces(module_count);
    std::vector<std::uint32_t> fixed{kStartupTag};
    std::vector<std::uint32_t> preserved;
    for (const B101MethodDef& def : defs) {
        std::string hex = std::to_string(def.module + 1);
        hex = std::string(8 - hex.size(), '0') + hex;
        ast::Assembly assembly;
        assembly.name = builder.intern(
            "__ecmod" + std::to_string(def.module) + "_a_" + hex);
        assembly.tag = def.owner_tag;
        program.assemblies.push_back(assembly);
        ast::Method method;
        method.name = name;
        method.tag = def.method_tag;
        method.owner = def.owner_tag;
        method.attr = 8u;
        method.ret_type = kInt;
        std::vector<ast::StmtId> body;
        if (def.params != 0) {
            const std::uint32_t begin =
                static_cast<std::uint32_t>(program.vars.size());
            for (std::uint32_t p = 0; p < def.params; ++p) {
                ast::VarDecl param;
                param.name = builder.intern("p" + std::to_string(p));
                param.tag = 0x25E00000u + def.method_tag * 16u + p;
                param.type = kInt;
                program.vars.push_back(param);
            }
            method.params = ast::Range{begin, def.params};
        }
        body.push_back(ast.int_return());
        method.body = ast.block(body);
        program.methods.push_back(method);
        fixed.push_back(def.method_tag);
        fixed.push_back(def.owner_tag);
        preserved.push_back(def.method_tag);
        spaces[def.module].push_back({def.method_tag, 1});
        spaces[def.module].push_back({def.owner_tag, 1});
    }
    for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
        program.assemblies[i].methods =
            ast::Range{static_cast<std::uint32_t>(i), 1};
    }
    ast::Ref call;
    call.kind = ast::RefKind::Method;
    call.lib = 0xFFFEu;
    call.name = name;
    const ast::RefId call_ref = builder.add_ref(call);
    ast::Stmt call_stmt;
    call_stmt.kind = ast::StmtKind::CallStmt;
    call_stmt.ref = call_ref;
    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = kStartupTag;
    startup.owner = 0;
    startup.ret_type = kInt;
    startup.body =
        ast.block({builder.add_stmt(call_stmt), ast.int_return()});
    program.methods.push_back(startup);
    bind::BindOptions options;
    options.source_name = "b101_cross_module.e";
    options.fixed_tags = std::move(fixed);
    options.preserved_tags = std::move(preserved);
    options.imported_module_spaces = std::move(spaces);
    auto bound = bind::bind_program(program, options);
    if (!bound.ok()) return fail(bound.status().to_string());
    bound_tag = program.arena.refs[call_ref - 1].tag;
    ambiguous_count = bound.value().count(bind::diagnostic_code_ambiguous());
    return {};
}

Status test_b101_cross_module_method_last() {
    // [a,b] → b（最后模块）。
    {
        std::uint32_t tag = 0;
        std::uint32_t ambiguous = 0;
        if (Status status = b101_bind_duplicate_method_call(
                {{0x04E00001u, 0x09E00001u, 0, 0},
                 {0x04E00002u, 0x09E00002u, 1, 0}},
                tag, ambiguous);
            !status.ok()) {
            return status;
        }
        if (tag != 0x04E00002u || ambiguous != 0) {
            return fail("b101 cross module [a,b]: tag=" +
                        std::to_string(tag) + " ambiguous=" +
                        std::to_string(ambiguous));
        }
    }
    // [b,a] → a（最后模块）。
    {
        std::uint32_t tag = 0;
        std::uint32_t ambiguous = 0;
        if (Status status = b101_bind_duplicate_method_call(
                {{0x04E00002u, 0x09E00002u, 0, 0},
                 {0x04E00001u, 0x09E00001u, 1, 0}},
                tag, ambiguous);
            !status.ok()) {
            return status;
        }
        if (tag != 0x04E00001u || ambiguous != 0) {
            return fail("b101 cross module [b,a]: tag=" +
                        std::to_string(tag) + " ambiguous=" +
                        std::to_string(ambiguous));
        }
    }
    // 跨模块签名不同 → 仍报歧义。
    {
        std::uint32_t tag = 0;
        std::uint32_t ambiguous = 0;
        if (Status status = b101_bind_duplicate_method_call(
                {{0x04E00001u, 0x09E00001u, 0, 0},
                 {0x04E00002u, 0x09E00002u, 1, 1}},
                tag, ambiguous);
            !status.ok()) {
            return status;
        }
        if (ambiguous != 1) {
            return fail("b101 cross module different signature: 未报歧义 tag=" +
                        std::to_string(tag));
        }
    }
    return {};
}

Status test_b101_same_module_duplicate_first() {
    std::uint32_t tag = 0;
    std::uint32_t ambiguous = 0;
    if (Status status = b101_bind_duplicate_method_call(
            {{0x04E00001u, 0x09E00001u, 0, 0},
             {0x04E00002u, 0x09E00001u, 0, 0}},
            tag, ambiguous);
        !status.ok()) {
        return status;
    }
    if (tag != 0x04E00001u || ambiguous != 0) {
        return fail("b101 same module duplicate: tag=" + std::to_string(tag) +
                    " ambiguous=" + std::to_string(ambiguous));
    }
    return {};
}

// B101：ECL 本地常量优先于模块同名常量（探针输出 9），且不报重复。
Status test_b101_local_beats_module_const() {
    constexpr std::uint32_t kInt = bind::kTypeInt;
    ast::Program program;
    C26AstHelpers ast(program);
    ast::AstBuilder& builder = ast.builder;
    program.libraries.push_back(builder.intern("krnln"));
    const ast::StringId name = builder.intern("同名常量");
    const auto add_const = [&](std::uint32_t tag, std::uint64_t value) {
        ast::ConstDecl constant;
        constant.tag = tag;
        constant.kind = ast::LitKind::Int;
        constant.name = name;
        constant.value = value;
        program.consts.push_back(constant);
    };
    add_const(0x18000001u, 9u);      // 消费者本地声明
    add_const(0x18E00001u, 1u);      // 模块导入
    ast::Ref ref;
    ref.kind = ast::RefKind::Constant;
    ref.name = name;
    const ast::RefId ref_id = builder.add_ref(ref);
    ast::Expr expr;
    expr.kind = ast::ExprKind::RefExpr;
    expr.ref = ref_id;
    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    ret.expr_a = builder.add_expr(expr);
    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = 0x04000001u;
    startup.ret_type = kInt;
    startup.body = ast.block({builder.add_stmt(ret)});
    program.methods.push_back(startup);
    bind::BindOptions options;
    options.source_name = "b101_local_const.e";
    options.fixed_tags = {0x04000001u, 0x18000001u, 0x18E00001u};
    options.preserved_tags = {0x18E00001u};
    options.imported_module_spaces = {{{0x18E00001u, 1}}};
    auto bound = bind::bind_program(program, options);
    if (!bound.ok()) return fail(bound.status().to_string());
    const ast::Ref& resolved = program.arena.refs[ref_id - 1];
    if (resolved.tag != 0x18000001u) {
        return fail("b101 local const: tag=" + std::to_string(resolved.tag));
    }
    if (bound.value().count(bind::diagnostic_code_ambiguous()) != 0 ||
        bound.value().count(bind::diagnostic_code_decl_duplicate()) != 0) {
        return fail("b101 local const: 误报歧义/重复 detail=" +
                    c26_detail(bound.value()));
    }
    return {};
}

// B101：纯导入的重复常量不进入消费者重复检查；本工程本地重复仍报
// DECL_DUPLICATE（CLAUDE.md 验收口径 0）。
Status test_b101_imported_dup_const_scope() {
    constexpr std::uint32_t kInt = bind::kTypeInt;
    // 1) 同一模块导入两个同名不同值常量：取第一个，不报重复。
    {
        ast::Program program;
        C26AstHelpers ast(program);
        ast::AstBuilder& builder = ast.builder;
        program.libraries.push_back(builder.intern("krnln"));
        const ast::StringId name = builder.intern("重复常量");
        const auto add_const = [&](std::uint32_t tag, std::uint64_t value) {
            ast::ConstDecl constant;
            constant.tag = tag;
            constant.kind = ast::LitKind::Int;
            constant.name = name;
            constant.value = value;
            program.consts.push_back(constant);
        };
        add_const(0x18E00001u, 1u);
        add_const(0x18E00002u, 2u);
        ast::Ref ref;
        ref.kind = ast::RefKind::Constant;
        ref.name = name;
        const ast::RefId ref_id = builder.add_ref(ref);
        ast::Expr expr;
        expr.kind = ast::ExprKind::RefExpr;
        expr.ref = ref_id;
        ast::Stmt ret;
        ret.kind = ast::StmtKind::Return;
        ret.expr_a = builder.add_expr(expr);
        ast::Method startup;
        startup.name = builder.intern("_启动子程序");
        startup.tag = 0x04000001u;
        startup.ret_type = kInt;
        startup.body = ast.block({builder.add_stmt(ret)});
        program.methods.push_back(startup);
        bind::BindOptions options;
        options.source_name = "b101_imported_dup_const.e";
        options.fixed_tags = {0x04000001u, 0x18E00001u, 0x18E00002u};
        options.preserved_tags = {0x18E00001u, 0x18E00002u};
        options.imported_module_spaces = {{{0x18E00001u, 2}}};
        auto bound = bind::bind_program(program, options);
        if (!bound.ok()) return fail(bound.status().to_string());
        const ast::Ref& resolved = program.arena.refs[ref_id - 1];
        if (resolved.tag != 0x18E00001u) {
            return fail("b101 imported dup const: tag=" +
                        std::to_string(resolved.tag));
        }
        if (bound.value().count(bind::diagnostic_code_ambiguous()) != 0 ||
            bound.value().count(bind::diagnostic_code_decl_duplicate()) != 0) {
            return fail("b101 imported dup const: 误报 detail=" +
                        c26_detail(bound.value()));
        }
    }
    // 2) 本工程本地两个同名常量：DECL_DUPLICATE 保留。
    {
        ast::Program program;
        C26AstHelpers ast(program);
        ast::AstBuilder& builder = ast.builder;
        const ast::StringId name = builder.intern("本地重复");
        const auto add_const = [&](std::uint32_t tag, std::uint64_t value) {
            ast::ConstDecl constant;
            constant.tag = tag;
            constant.kind = ast::LitKind::Int;
            constant.name = name;
            constant.value = value;
            program.consts.push_back(constant);
        };
        add_const(0x18000001u, 7u);
        add_const(0x18000002u, 8u);
        ast::Method startup;
        startup.name = builder.intern("_启动子程序");
        startup.tag = 0x04000001u;
        startup.ret_type = kInt;
        startup.body = ast.block({ast.int_return()});
        program.methods.push_back(startup);
        bind::BindOptions options;
        options.source_name = "b101_local_dup_const.e";
        options.fixed_tags = {0x04000001u, 0x18000001u, 0x18000002u};
        auto bound = bind::bind_program(program, options);
        if (!bound.ok()) return fail(bound.status().to_string());
        if (bound.value().count("ECL_10133") != 1) {
            return fail("b101 local dup const: 未报 ECL_10133 detail=" +
                        c26_detail(bound.value()));
        }
    }
    return {};
}

// B101：有名空数据类型 ECL_10013；模块导入的公开空类型同样报，内部隐藏
// 名类型不报（ECL 消费者名称连接口径）。
Status test_b101_empty_type_10013() {
    ast::Program program;
    C26AstHelpers ast(program);
    ast::AstBuilder& builder = ast.builder;
    const auto add_type = [&](const char* name, std::uint32_t tag,
                              std::uint32_t members) {
        ast::TypeDecl type;
        type.name = builder.intern(name);
        type.tag = tag;
        type.members = ast::Range{
            static_cast<std::uint32_t>(program.vars.size()), members};
        program.types.push_back(type);
    };
    add_type("空类型", 0x41000001u, 0);       // 本地空类型
    add_type("模块空类型", 0x41E00001u, 0);   // 模块公开空类型
    add_type("__ecmod0_t_00410001", 0x41E00002u, 0);  // 隐藏内部类型
    // 有成员的类型作对照。
    ast::VarDecl member;
    member.name = builder.intern("x");
    member.tag = 0x15000001u;
    member.type = bind::kTypeInt;
    program.vars.push_back(member);
    add_type("有成员类型", 0x41000002u, 1);
    bind::BindResult result;
    bind::check_empty_data_types(program, result);
    if (result.stats.errors != 2 || result.diagnostics.size() != 2) {
        return fail("b101 empty type: errors=" +
                    std::to_string(result.stats.errors) + " detail=" +
                    c26_detail(result));
    }
    bool saw_local = false;
    bool saw_module = false;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code != "ECL_10013") {
            return fail("b101 empty type: code=" + diagnostic.code);
        }
        if (diagnostic.name == "空类型") {
            saw_local = true;
            if (diagnostic.message !=
                "错误(10013): 自定义数据类型“空类型”无成员变量。") {
                return fail("b101 empty type: message=" +
                            diagnostic.message);
            }
        } else if (diagnostic.name == "模块空类型") {
            saw_module = true;
        } else {
            return fail("b101 empty type: 误报 " + diagnostic.name);
        }
    }
    if (!saw_local || !saw_module) {
        return fail("b101 empty type: 缺少本地/模块诊断");
    }
    return {};
}

// C40-2：不同方法复用同一局部 TAG、但声明类型不同时，调用实参类型检查
// 必须按当前方法作用域解析。方法A 先声明 整数型（var_by_tag 首映射），
// _启动子程序 的同 TAG 局部是 文本型，传给整数形参 → ECL 10044。
Status test_r33_cross_method_local_tag_type() {
    constexpr std::uint32_t kInt = bind::kTypeInt;
    constexpr std::uint32_t kText = bind::kTypeText;
    ast::Program program;
    C26AstHelpers ast(program);
    program.libraries.push_back(ast.builder.intern("krnln"));
    const ast::StringId local_name = ast.builder.intern("局部变量1");
    const auto add_var = [&](ast::StringId name, std::uint32_t tag,
                             std::uint32_t type) {
        ast::VarDecl var;
        var.name = name;
        var.tag = tag;
        var.type = type;
        program.vars.push_back(var);
    };
    add_var(local_name, 0x25010017u, kInt);   // 方法A 局部（全表首映射）
    add_var(local_name, 0x25010017u, kText);  // 启动方法同 TAG 局部（文本）
    add_var(ast.builder.intern("p"), 0x25020001u, kInt);

    ast::Ref callee;
    callee.kind = ast::RefKind::Method;
    callee.lib = 0xFFFEu;
    callee.tag = 0x04000001u;
    callee.bound = 1;
    callee.name = ast.builder.intern("收整数");
    const ast::RefId callee_ref = ast.builder.add_ref(callee);

    ast::Ref arg_ref;
    arg_ref.kind = ast::RefKind::Variable;
    arg_ref.tag = 0x25010017u;
    arg_ref.bound = 1;
    arg_ref.name = local_name;
    const ast::RefId arg_ref_id = ast.builder.add_ref(arg_ref);
    ast::Expr arg;
    arg.kind = ast::ExprKind::RefExpr;
    arg.ref = arg_ref_id;
    const ast::ExprId arg_expr = ast.builder.add_expr(arg);

    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = callee_ref;
    call.kids = ast.builder.add_expr_children(
        std::span<const ast::ExprId>(&arg_expr, 1));

    ast::Method startup;
    startup.name = ast.builder.intern("_启动子程序");
    startup.tag = 0x04000004u;
    startup.ret_type = kInt;
    startup.locals = ast::Range{1, 1};  // 文本型局部（同 TAG）
    const std::vector<ast::StmtId> startup_body = {
        ast.builder.add_stmt(call), ast.int_return()};
    startup.body = ast.block(startup_body);
    program.methods.push_back(startup);

    ast::Method other;
    other.name = ast.builder.intern("方法A");
    other.tag = 0x04000002u;
    other.ret_type = kInt;
    other.locals = ast::Range{0, 1};  // 整数型局部（同 TAG，先声明）
    const std::vector<ast::StmtId> other_body = {ast.int_return()};
    other.body = ast.block(other_body);
    program.methods.push_back(other);

    ast::Method target;
    target.name = ast.builder.intern("收整数");
    target.tag = 0x04000001u;
    target.ret_type = kInt;
    target.params = ast::Range{2, 1};
    const std::vector<ast::StmtId> target_body = {ast.int_return()};
    target.body = ast.block(target_body);
    program.methods.push_back(target);

    bind::BindOptions options;
    options.source_name = "r33_cross_method_type.e";
    auto checked = bind::check_bound_program(program, options);
    if (!checked.ok()) {
        return fail("r33 cross-method type: " + checked.status().to_string());
    }
    const std::size_t mismatch =
        checked.value().count(bind::kReturnTypeMismatchCode);
    if (checked.value().stats.errors != 1 || mismatch != 1) {
        return fail("r33 cross-method type: errors=" +
                    std::to_string(checked.value().stats.errors) + " 10044=" +
                    std::to_string(mismatch) + " detail=" +
                    c26_detail(checked.value()));
    }
    return {};
}

// C40-2b：check_returns 的赋值/返回类型推断同样按当前方法作用域解析。
// 方法A 先声明同 TAG 局部为 整数型（全表首映射），_启动子程序 的同 TAG
// 局部为 文本型；`文本局部 ＝ 1` 必须报 10044（旧实现会取到整数型而漏报）。
Status test_r33_check_returns_method_scope() {
    constexpr std::uint32_t kInt = bind::kTypeInt;
    constexpr std::uint32_t kText = bind::kTypeText;
    ast::Program program;
    C26AstHelpers ast(program);
    program.libraries.push_back(ast.builder.intern("krnln"));
    const ast::StringId local_name = ast.builder.intern("局部变量1");
    const auto add_var = [&](std::uint32_t tag, std::uint32_t type) {
        ast::VarDecl var;
        var.name = local_name;
        var.tag = tag;
        var.type = type;
        program.vars.push_back(var);
    };
    add_var(0x25010017u, kInt);   // 方法A 局部（全表首映射）
    add_var(0x25010017u, kText);  // 启动方法同 TAG 局部（文本）

    ast::Ref lhs_ref;
    lhs_ref.kind = ast::RefKind::Variable;
    lhs_ref.tag = 0x25010017u;
    lhs_ref.bound = 1;
    lhs_ref.name = local_name;
    ast::Expr lhs;
    lhs.kind = ast::ExprKind::RefExpr;
    lhs.ref = ast.builder.add_ref(lhs_ref);
    ast::Expr rhs;
    rhs.kind = ast::ExprKind::Literal;
    rhs.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
    rhs.value = 1;
    ast::Stmt assign;
    assign.kind = ast::StmtKind::Assign;
    assign.expr_a = ast.builder.add_expr(lhs);
    assign.expr_b = ast.builder.add_expr(rhs);
    const ast::StmtId assign_id = ast.builder.add_stmt(assign);

    ast::Method startup;
    startup.name = ast.builder.intern("_启动子程序");
    startup.tag = 0x04000004u;
    startup.ret_type = kInt;
    startup.locals = ast::Range{1, 1};
    const std::vector<ast::StmtId> startup_body = {assign_id, ast.int_return()};
    startup.body = ast.block(startup_body);
    program.methods.push_back(startup);

    ast::Method other;
    other.name = ast.builder.intern("方法A");
    other.tag = 0x04000002u;
    other.ret_type = kInt;
    other.locals = ast::Range{0, 1};
    const std::vector<ast::StmtId> other_body = {ast.int_return()};
    other.body = ast.block(other_body);
    program.methods.push_back(other);

    bind::ReturnCheckOptions options;
    options.source_name = "r33_check_returns_scope.e";
    bind::BindResult result;
    bind::check_returns(program, options, result);
    const std::size_t mismatch = result.count(bind::kReturnTypeMismatchCode);
    if (result.stats.errors != 1 || mismatch != 1) {
        return fail("r33 check_returns scope: errors=" +
                    std::to_string(result.stats.errors) + " 10044=" +
                    std::to_string(mismatch) + " detail=" +
                    c26_detail(result));
    }
    return {};
}

// C40-2b：文本绑定期 expr_type 按当前方法取变量声明类型。两个方法复用
// 同一局部 TAG，分别声明为 结构A/结构B；启动方法访问 `局部.成员Y`，只有
// 结构B 有该成员。旧实现取首映射（结构A）会误报 BIND_NOT_FOUND。
Status test_r33_text_bind_method_scope() {
    constexpr std::uint32_t kInt = bind::kTypeInt;
    ast::Program program;
    C26AstHelpers ast(program);
    ast::AstBuilder& builder = ast.builder;
    program.libraries.push_back(builder.intern("krnln"));
    const auto add_var = [&](ast::StringId name, std::uint32_t tag,
                             std::uint32_t type) {
        ast::VarDecl var;
        var.name = name;
        var.tag = tag;
        var.type = type;
        program.vars.push_back(var);
    };
    const ast::StringId member_y = builder.intern("成员Y");
    add_var(builder.intern("成员X"), 0x15000001u, kInt);
    add_var(member_y, 0x15000002u, kInt);
    ast::TypeDecl type_a;
    type_a.name = builder.intern("结构A");
    type_a.tag = 0x41000001u;
    type_a.members = ast::Range{0, 1};
    program.types.push_back(type_a);
    ast::TypeDecl type_b;
    type_b.name = builder.intern("结构B");
    type_b.tag = 0x41000002u;
    type_b.members = ast::Range{1, 1};
    program.types.push_back(type_b);

    const ast::StringId local_name = builder.intern("局部变量1");
    add_var(local_name, 0x25010017u, 0x41000001u);  // 方法A 局部（结构A）
    add_var(local_name, 0x25010017u, 0x41000002u);  // 启动方法局部（结构B）

    ast::Ref local_ref;
    local_ref.kind = ast::RefKind::Variable;
    local_ref.tag = 0;
    local_ref.bound = 0;
    local_ref.name = local_name;
    ast::Expr local_expr;
    local_expr.kind = ast::ExprKind::RefExpr;
    local_expr.ref = builder.add_ref(local_ref);
    const ast::ExprId local_expr_id = builder.add_expr(local_expr);

    ast::Ref member_ref;
    member_ref.kind = ast::RefKind::Member;
    member_ref.tag = 0;
    member_ref.bound = 0;
    member_ref.name = member_y;
    const ast::RefId member_ref_id = builder.add_ref(member_ref);
    ast::Expr member_expr;
    member_expr.kind = ast::ExprKind::Member;
    member_expr.ref = member_ref_id;
    member_expr.expr_a = local_expr_id;
    ast::Expr literal;
    literal.kind = ast::ExprKind::Literal;
    literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
    literal.value = 1;
    ast::Stmt assign;
    assign.kind = ast::StmtKind::Assign;
    assign.expr_a = builder.add_expr(member_expr);
    assign.expr_b = builder.add_expr(literal);
    const ast::StmtId assign_id = builder.add_stmt(assign);

    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = 0x04000004u;
    startup.ret_type = kInt;
    startup.locals = ast::Range{3, 1};
    const std::vector<ast::StmtId> startup_body = {assign_id,
                                                   ast.int_return()};
    startup.body = ast.block(startup_body);
    program.methods.push_back(startup);

    ast::Method other;
    other.name = builder.intern("方法A");
    other.tag = 0x04000002u;
    other.ret_type = kInt;
    other.locals = ast::Range{2, 1};
    const std::vector<ast::StmtId> other_body = {ast.int_return()};
    other.body = ast.block(other_body);
    program.methods.push_back(other);

    bind::BindOptions options;
    options.source_name = "r33_text_bind_scope.e";
    // 保留显式 TAG（含两个方法复用的同 TAG 局部），避免 assign_tags 重排。
    options.fixed_tags = {0x41000001u, 0x41000002u, 0x15000001u,
                          0x15000002u, 0x25010017u};
    auto bound = bind::bind_program(program, options);
    if (!bound.ok()) {
        return fail("r33 text bind scope: " + bound.status().to_string());
    }
    if (bound.value().stats.errors != 0) {
        return fail("r33 text bind scope: errors=" +
                    std::to_string(bound.value().stats.errors) + " detail=" +
                    c26_detail(bound.value()));
    }
    const ast::Ref& bound_member = program.arena.refs[member_ref_id - 1];
    if (bound_member.bound == 0 || bound_member.tag != 0x15000002u) {
        return fail("r33 text bind scope: 成员未按结构B 解析，tag=" +
                    std::to_string(bound_member.tag) + " bound=" +
                    std::to_string(bound_member.bound));
    }
    return {};
}

// C40-3：字节集成员数组多级下标。ECL 1.2.5.7 对“1 维字节集数组元素再取
// 字节”（`c.b[i][j]`）与 ecxx 一样运行期挂起；用户决定静态维数可知时
// 编译期明确拒绝（ECL_BIN_ARRAY_DOUBLE_INDEX），不复刻挂起。
// 多维数组（整数/文本/字节集）必须继续合法，不得按 Index 层数误杀。
// 类成员严格可见性：类外成员访问改写为派生类方法（`c.d[i][j]` 的接收者
// 仍是 类1 实例），保持多级下标形态不变。
namespace {

std::string c40_bin_project_config(const char* name) {
    return std::string("{\n  \"程序类型\": 1,\n  \"名称\": \"") + name +
           "\",\n  \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
           "  \"支持库\": [\"krnln\"],\n  \"模块\": []\n}\n";
}

Status c40_make_bin_project(const char* name,
                            const std::vector<std::pair<std::string,
                                                        std::string>>& code,
                            std::string& directory) {
    std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", c40_bin_project_config(name)}};
    files.insert(files.end(), code.begin(), code.end());
    return w10b_make_project(files, directory);
}

bool c40_has_code(const CliResult& result, std::string_view code) {
    return result.out.find(code) != std::string::npos ||
           result.err.find(code) != std::string::npos;
}

}  // namespace

Status test_c40_bin_member_array_multi_dim_ok() {
    std::string directory;
    if (auto status = c40_make_bin_project(
            "c40-bin-legal2d",
            {{"代码/main.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".数据类型 容器\n"
              ".成员 m, 字节集, , \"2\"\n"
              ".数据类型 容器2\n"
              ".成员 n, 字节集, , \"2,3\"\n"
              ".程序集 main\n"
              ".子程序 _启动子程序, 整数型\n"
              "    .局部变量 i, 整数型\n"
              "    .局部变量 j, 整数型\n"
              "    .局部变量 v, 字节型\n"
              "    .局部变量 a, 整数型, , \"2,3\"\n"
              "    .局部变量 t, 文本型, , \"2,3\"\n"
              "    .局部变量 b, 字节集, , \"2,3\"\n"
              "    .局部变量 s, 字节集, , \"2\"\n"
              "    .局部变量 c, 容器\n"
              "    .局部变量 c2, 容器2\n"
              "    i ＝ 1\n"
              "    j ＝ 2\n"
              "    a [i] [j] ＝ 7\n"
              "    t [i] [j] ＝ \"x\"\n"
              "    v ＝ b [i] [j]\n"
              "    s [i] ＝ { 3, 4 }\n"
              "    c.m [i] ＝ { 5, 6 }\n"
              "    v ＝ c2.n [i] [j]\n"
              "    返回 (0)\n"}},
            directory);
        !status.ok()) {
        return status;
    }
    const auto txt_check = run_cli({"check", directory});
    if (txt_check.code != 0 ||
        c40_has_code(txt_check, "ECL_BIN_ARRAY_DOUBLE_INDEX")) {
        remove_directory_tree(directory);
        return fail("c40 bin legal2d: txt check rc=" +
                    std::to_string(txt_check.code) + " out=" +
                    txt_check.out);
    }
    const std::string e_path = common::path_join(directory, "legal2d.e");
    const std::string exe_path = common::path_join(directory, "legal2d.exe");
    const auto t2e = run_cli({"t2e", directory, e_path});
    if (t2e.code != 0 || !common::path_exists(e_path)) {
        remove_directory_tree(directory);
        return fail("c40 bin legal2d: t2e code=" + std::to_string(t2e.code) +
                    " " + t2e.err);
    }
    const auto check = run_cli({"check", e_path});
    if (check.code != 0 || c40_has_code(check, "ECL_BIN_ARRAY_DOUBLE_INDEX")) {
        remove_directory_tree(directory);
        return fail("c40 bin legal2d: check rc=" +
                    std::to_string(check.code) + " out=" + check.out);
    }
    const auto built = run_cli({"exe", e_path, exe_path});
    if (built.code != 0 ||
        c40_has_code(built, "ECL_BIN_ARRAY_DOUBLE_INDEX")) {
        remove_directory_tree(directory);
        return fail("c40 bin legal2d: exe rc=" +
                    std::to_string(built.code) + " out=" + built.out);
    }
    remove_directory_tree(directory);
    return {};
}

Status test_c40_bin_member_array_double_index() {
    std::string directory;
    if (auto status = c40_make_bin_project(
            "c40-bin-double1d",
            {{"代码/main.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".数据类型 容器\n"
              ".成员 b, 字节集, , \"2\"\n"
              ".程序集 main\n"
              ".子程序 _启动子程序, 整数型\n"
              "    .局部变量 c, 容器\n"
              "    .局部变量 i, 整数型\n"
              "    .局部变量 j, 整数型\n"
              "    i ＝ 1\n"
              "    j ＝ 1\n"
              "    c.b [i] [j] ＝ 9\n"
              "    返回 (0)\n"}},
            directory);
        !status.ok()) {
        return status;
    }
    const auto txt_check = run_cli({"check", directory});
    if (txt_check.code != 1 ||
        !c40_has_code(txt_check, "ECL_BIN_ARRAY_DOUBLE_INDEX")) {
        remove_directory_tree(directory);
        return fail("c40 bin double1d: txt check rc=" +
                    std::to_string(txt_check.code) + " out=" +
                    txt_check.out);
    }
    const std::string e_path = common::path_join(directory, "double1d.e");
    const std::string exe_path = common::path_join(directory, "double1d.exe");
    const auto t2e = run_cli({"t2e", directory, e_path});
    if (t2e.code != 0 || !common::path_exists(e_path)) {
        remove_directory_tree(directory);
        return fail("c40 bin double1d: t2e code=" + std::to_string(t2e.code) +
                    " " + t2e.err);
    }
    const auto check = run_cli({"check", e_path});
    if (check.code != 1 || !c40_has_code(check, "ECL_BIN_ARRAY_DOUBLE_INDEX") ||
        c40_has_code(check, "ECL_10044")) {
        remove_directory_tree(directory);
        return fail("c40 bin double1d: check rc=" +
                    std::to_string(check.code) + " out=" + check.out +
                    " err=" + check.err);
    }
    const auto built = run_cli({"exe", e_path, exe_path});
    if (built.code == 0 || built.code == 1 ||
        !c40_has_code(built, "ECL_BIN_ARRAY_DOUBLE_INDEX")) {
        remove_directory_tree(directory);
        return fail("c40 bin double1d: exe rc=" +
                    std::to_string(built.code) + " out=" + built.out +
                    " err=" + built.err);
    }
    remove_directory_tree(directory);
    return {};
}

Status test_c40_bin_member_array_dynamic_ok() {
    std::string directory;
    if (auto status = c40_make_bin_project(
            "c40-bin-dynclass",
            {{"代码/类1.class.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 类1\n"
              ".程序集变量 d, 字节集, , \"0\"\n"},
             {"代码/子类.class.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 子类, 公开, 派生\n"
              ".继承 类1\n"
              ".子程序 测, , 公开\n"
              ".局部变量 c, 类1\n"
              ".局部变量 i, 整数型\n"
              ".局部变量 j, 整数型\n"
              "    i ＝ 1\n"
              "    j ＝ 1\n"
              "    c.d [i] [j] ＝ 9\n"},
             {"代码/main.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 main\n"
              ".子程序 _启动子程序, 整数型\n"
              "    .局部变量 s, 子类\n"
              "    s.测 ()\n"
              "    返回 (0)\n"}},
            directory);
        !status.ok()) {
        return status;
    }
    const auto txt_check = run_cli({"check", directory});
    if (txt_check.code != 0 ||
        c40_has_code(txt_check, "ECL_BIN_ARRAY_DOUBLE_INDEX")) {
        remove_directory_tree(directory);
        return fail("c40 bin dynclass: txt check rc=" +
                    std::to_string(txt_check.code) + " out=" +
                    txt_check.out);
    }
    const std::string e_path = common::path_join(directory, "dynclass.e");
    const std::string exe_path = common::path_join(directory, "dynclass.exe");
    const auto t2e = run_cli({"t2e", directory, e_path});
    if (t2e.code != 0 || !common::path_exists(e_path)) {
        remove_directory_tree(directory);
        return fail("c40 bin dynclass: t2e code=" + std::to_string(t2e.code) +
                    " " + t2e.err);
    }
    const auto check = run_cli({"check", e_path});
    if (check.code != 0 || c40_has_code(check, "ECL_BIN_ARRAY_DOUBLE_INDEX")) {
        remove_directory_tree(directory);
        return fail("c40 bin dynclass: check rc=" +
                    std::to_string(check.code) + " out=" + check.out);
    }
    const auto built = run_cli({"exe", e_path, exe_path});
    if (built.code != 0 ||
        c40_has_code(built, "ECL_BIN_ARRAY_DOUBLE_INDEX")) {
        remove_directory_tree(directory);
        return fail("c40 bin dynclass: exe rc=" +
                    std::to_string(built.code) + " out=" + built.out);
    }
    remove_directory_tree(directory);
    return {};
}

// B100/B102：`通用型`（数组或非数组）作为数组目标实参时，ECL 1.2.5.7
// 逐字报 10051/10050（tmp/b100r2、tmp/b102 实测）；此前 bind/check 一律
// 放行（rc=0）并继续生成产物。各命令共用同一识别/文案路径，按 krnln
// 命令号判定，参数名取 .fne 元数据，不按命令名模糊匹配。
// 反例：整数型数组 + 三命令（ECL 成功、ecxx rc=0）。
Status test_b100_generic_array_commands() {
    const auto files_for = [](const std::string& param_decl,
                              const std::string& body,
                              const char* call = "xs") {
        return std::vector<std::pair<std::string, std::string>>{
            {"配置.config.json", w10b_config("b100-generic-array")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 xs, 整数型, , \"3\"\n"
             "    返回 (取数 (" + std::string(call) + "))\n"
             ".子程序 取数, 整数型\n" +
                 param_decl +
                 ".局部变量 xs, 整数型, , \"3\"\n" + body}};
    };
    struct Case {
        const char* param;
        const char* body;
        const char* call;  // 实参：数组形态传 xs，标量形态传 1
        const char* code;
        const char* needle;
    };
    const Case cases[] = {
        {".参数 a, 通用型, 数组\n",
         "    返回 (取数组成员数 (a))\n", "xs", "ECL_10051",
         "“取数组成员数”库命令的参数“欲检查的变量”需要直接提供数组或非数组"
         "变量。"},
        {".参数 a, 通用型, 数组\n",
         "    加入成员 (a, 1)\n    返回 (0)\n", "xs", "ECL_10050",
         "“加入成员”库命令的参数“欲加入成员的数组变量”需要直接提供数组变"
         "量。"},
        {".参数 a, 通用型, 数组\n",
         "    重定义数组 (a, 真, 5)\n    返回 (0)\n", "xs", "ECL_10050",
         "“重定义数组”库命令的参数“欲重定义的数组变量”需要直接提供数组变"
         "量。"},
        // B102：其余 6 条 krnln 数组命令。ECL 1.2.5.7 实测通用型数组与
        // 通用型非数组均报 10050，参数名取自 .fne 元数据（tmp/b102）。
        {".参数 a, 通用型\n",
         "    清除数组 (a)\n    返回 (0)\n", "1", "ECL_10050",
         "“清除数组”库命令的参数“欲删除成员的数组变量”需要直接提供数组变"
         "量。"},
        {".参数 a, 通用型, 数组\n",
         "    插入成员 (a, 1, 5)\n    返回 (0)\n", "xs", "ECL_10050",
         "“插入成员”库命令的参数“欲插入成员的数组变量”需要直接提供数组变"
         "量。"},
        {".参数 a, 通用型\n",
         "    删除成员 (a, 1)\n    返回 (0)\n", "1", "ECL_10050",
         "“删除成员”库命令的参数“欲删除成员的数组变量”需要直接提供数组变"
         "量。"},
        {".参数 a, 通用型, 数组\n",
         "    数组排序 (a, 真)\n    返回 (0)\n", "xs", "ECL_10050",
         "“数组排序”库命令的参数“数值数组变量”需要直接提供数组变量。"},
        {".参数 a, 通用型\n",
         "    数组清零 (a)\n    返回 (0)\n", "1", "ECL_10050",
         "“数组清零”库命令的参数“数值数组变量”需要直接提供数组变量。"},
        {".参数 a, 通用型, 数组\n",
         "    复制数组 (a, xs)\n    返回 (0)\n", "xs", "ECL_10050",
         "“复制数组”库命令的参数“复制到的数组变量”需要直接提供数组变量。"},
        // #64 取命令行（T4b 实测）：通用型数组/非数组均报 10050，参数名
        // “存放被取回命令行文本的数组变量”。
        {".参数 a, 通用型, 数组\n",
         "    取命令行 (a)\n    返回 (0)\n", "xs", "ECL_10050",
         "“取命令行”库命令的参数“存放被取回命令行文本的数组变量”需要直接"
         "提供数组变量。"},
        {".参数 a, 通用型\n",
         "    取命令行 (a)\n    返回 (0)\n", "1", "ECL_10050",
         "“取命令行”库命令的参数“存放被取回命令行文本的数组变量”需要直接"
         "提供数组变量。"},
    };
    for (std::size_t i = 0; i < std::size(cases); ++i) {
        const Case& item = cases[i];
        std::string directory;
        if (auto status = w10b_make_project(
                files_for(item.param, item.body, item.call), directory);
            !status.ok()) {
            return status;
        }
        const CliResult checked = run_cli({"check", directory});
        // 首个用例同时验证 exe 阶段：绑定失败 rc=3 且不产出可执行文件。
        if (i == 0) {
            const std::string exe_path =
                common::path_join(directory, "b100_generic_array.exe");
            const CliResult built = run_cli({"exe", directory, exe_path});
            const bool artifact = common::path_exists(exe_path);
            remove_directory_tree(directory);
            if (built.code != 3 ||
                built.err.find("ECL_10051") == std::string::npos || artifact) {
                return fail("b100_generic_array_commands: exe rc=" +
                            std::to_string(built.code) + " artifact=" +
                            (artifact ? "yes" : "no") + " err=" + built.err);
            }
        } else {
            remove_directory_tree(directory);
        }
        if (checked.code != 1 ||
            checked.out.find(item.code) == std::string::npos ||
            checked.out.find(item.needle) == std::string::npos) {
            return fail(std::string("b100_generic_array_commands: rc=") +
                        std::to_string(checked.code) + " out=" + checked.out);
        }
    }

    // 通用型局部数组：ECL 同样 10051（B26 §2.1）。
    {
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("b100-generic-local")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 ga, 通用型, , \"3\"\n"
             "    返回 (取数组成员数 (ga))\n"}};
        std::string directory;
        if (auto status = w10b_make_project(files, directory);
            !status.ok()) {
            return status;
        }
        const CliResult checked = run_cli({"check", directory});
        remove_directory_tree(directory);
        if (checked.code != 1 ||
            checked.out.find("ECL_10051") == std::string::npos) {
            return fail("b100_generic_array_commands: 通用型局部数组 rc=" +
                        std::to_string(checked.code) + " out=" + checked.out);
        }
    }

    // 反例 1：整数型数组 + 三命令，ECL 1.2.5.7 编译成功，ecxx 不得误报。
    {
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("b100-int-array")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 xs, 整数型, , \"3\"\n"
             "    返回 (取数 (xs))\n"
             ".子程序 取数, 整数型\n"
             ".参数 a, 整数型, 数组\n"
             "    加入成员 (a, 1)\n"
             "    重定义数组 (a, 真, 5)\n"
             "    返回 (取数组成员数 (a))\n"}};
        std::string directory;
        if (auto status = w10b_make_project(files, directory);
            !status.ok()) {
            return status;
        }
        const CliResult checked = run_cli({"check", directory});
        remove_directory_tree(directory);
        if (checked.code != 0 ||
            checked.out.find("ECL_10050") != std::string::npos ||
            checked.out.find("ECL_10051") != std::string::npos) {
            return fail("b100_generic_array_commands: 整数型数组对照 rc=" +
                        std::to_string(checked.code) + " out=" + checked.out);
        }
    }

    // 反例 1b（T4b）：文本型数组 + 取命令行，ECL 1.2.5.7 编译成功
    // （tmp/b102/probes/cmdline_ok），ecxx rc=0 不得误报。
    {
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("b100-cmdline-array")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 xs, 文本型, , \"3\"\n"
             "    返回 (取数 (xs))\n"
             ".子程序 取数, 整数型\n"
             ".参数 a, 文本型, 数组\n"
             "    取命令行 (a)\n"
             "    返回 (0)\n"}};
        std::string directory;
        if (auto status = w10b_make_project(files, directory);
            !status.ok()) {
            return status;
        }
        const CliResult checked = run_cli({"check", directory});
        remove_directory_tree(directory);
        if (checked.code != 0 ||
            checked.out.find("ECL_10050") != std::string::npos) {
            return fail("b100_generic_array_commands: 文本型数组取命令行 rc=" +
                        std::to_string(checked.code) + " out=" + checked.out);
        }
    }

    // 反例 2（B102 已修）：通用型非数组 + 取数组成员数。ECL 1.2.5.7 实测
    // 报 10051（tmp/b100r2/neg_gen_scalar），ecxx 现与之一致；文案逐字
    // 对齐（参数名“欲检查的变量”）。
    {
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("b100-generic-scalar")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             "    返回 (取数 (1))\n"
             ".子程序 取数, 整数型\n"
             ".参数 a, 通用型\n"
             "    返回 (取数组成员数 (a))\n"}};
        std::string directory;
        if (auto status = w10b_make_project(files, directory);
            !status.ok()) {
            return status;
        }
        const CliResult checked = run_cli({"check", directory});
        const std::string exe_path =
            common::path_join(directory, "b100_generic_scalar.exe");
        const CliResult built = run_cli({"exe", directory, exe_path});
        const bool artifact = common::path_exists(exe_path);
        remove_directory_tree(directory);
        const bool text_ok =
            checked.out.find("ECL_10051") != std::string::npos &&
            checked.out.find("“取数组成员数”库命令的参数“欲检查的变量”需要"
                             "直接提供数组或非数组变量。") != std::string::npos;
        if (checked.code != 1 || !text_ok || built.code != 3 || artifact) {
            return fail("b100_generic_array_commands: 通用型非数组 rc=" +
                        std::to_string(checked.code) + " exe=" +
                        std::to_string(built.code) + " artifact=" +
                        (artifact ? "yes" : "no") + " out=" + checked.out);
        }
    }
    return {};
}

// B100-R3 Q3：数组目标形参必须“直接提供变量”，判据取 .fne ARG_INFO.state：
//   * RECEIVE_VAR_ARRAY（bit3，krnln #55/#58..#63/#561/#64）只接受“直接的
//     具体类型数组变量”；标量、数组元素 `a[1]`、数组字面量都报 10050；
//   * RECEIVE_VAR_OR_ARRAY（bit16，#56 取数组成员数）只接受“直接变量”
//     （数组或非数组均可，`a[1]` 也算），字面量报 10051。
// ECL 1.2.5.7 实测 15 例同码同文案（tmp/q3work/probes）。
Status test_b100r3_q3_direct_array_target() {
    const auto files_for = [](const std::string& body) {
        return std::vector<std::pair<std::string, std::string>>{
            {"配置.config.json", w10b_config("b100r3-q3")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n" +
                 body + "    返回 (0)\n"}};
    };
    struct Case {
        const char* name;
        const char* body;
        const char* code;
        std::initializer_list<const char*> needles;
        bool check_exe;  // 首个正例同时验证 exe rc=3 且不产出产物
    };
    const Case positives[] = {
        // 普通标量 × 4 命令 → 10050（各命令文案逐字对齐）。
        {"q3r3_scalar_commands",
         ".局部变量 i, 整数型\n"
         "    加入成员 (i, 1)\n"
         "    清除数组 (i)\n"
         "    删除成员 (i, 1)\n"
         "    插入成员 (i, 1, 1)\n",
         "ECL_10050",
         {"“加入成员”库命令的参数“欲加入成员的数组变量”需要直接提供数组变"
          "量。",
          "“清除数组”库命令的参数“欲删除成员的数组变量”需要直接提供数组变"
          "量。",
          "“删除成员”库命令的参数“欲删除成员的数组变量”需要直接提供数组变"
          "量。",
          "“插入成员”库命令的参数“欲插入成员的数组变量”需要直接提供数组变"
          "量。"},
         true},
        // 数组元素 `a [1]` × 3 命令 → 10050。
        {"q3r3_element_commands",
         ".局部变量 a, 整数型, , \"3\"\n"
         "    加入成员 (a [1], 1)\n"
         "    清除数组 (a [1])\n"
         "    重定义数组 (a [1], 真, 2)\n",
         "ECL_10050",
         {"“加入成员”库命令的参数“欲加入成员的数组变量”需要直接提供数组变"
          "量。",
          "“清除数组”库命令的参数“欲删除成员的数组变量”需要直接提供数组变"
          "量。",
          "“重定义数组”库命令的参数“欲重定义的数组变量”需要直接提供数组变"
          "量。"},
         false},
        // 数组字面量 `{1, 2}` / `{}` × 2 命令 → 10050。
        {"q3r3_array_literal",
         "    加入成员 ({1, 2}, 1)\n"
         "    清除数组 ({})\n",
         "ECL_10050",
         {"“加入成员”库命令的参数“欲加入成员的数组变量”需要直接提供数组变"
          "量。",
          "“清除数组”库命令的参数“欲删除成员的数组变量”需要直接提供数组变"
          "量。"},
         false},
        // 取数组成员数(字面量) → 10051。
        {"q3r3_count_literal",
         ".局部变量 n, 整数型\n"
         "    n ＝ 取数组成员数 (1)\n",
         "ECL_10051",
         {"“取数组成员数”库命令的参数“欲检查的变量”需要直接提供数组或非数"
          "组变量。"},
         false},
    };
    for (const Case& item : positives) {
        std::string directory;
        if (auto status = w10b_make_project(files_for(item.body), directory);
            !status.ok()) {
            return status;
        }
        const CliResult checked = run_cli({"check", directory});
        if (item.check_exe) {
            const std::string exe_path =
                common::path_join(directory, "b100r3_q3.exe");
            const CliResult built = run_cli({"exe", directory, exe_path});
            const bool artifact = common::path_exists(exe_path);
            if (built.code != 3 || artifact ||
                built.err.find(item.code) == std::string::npos) {
                remove_directory_tree(directory);
                return fail(std::string("b100r3_q3: ") + item.name +
                            " exe rc=" + std::to_string(built.code) +
                            " artifact=" + (artifact ? "yes" : "no") +
                            " err=" + built.err);
            }
        }
        remove_directory_tree(directory);
        if (checked.code != 1 ||
            checked.out.find(item.code) == std::string::npos) {
            return fail(std::string("b100r3_q3: ") + item.name +
                        " check rc=" + std::to_string(checked.code) +
                        " out=" + checked.out);
        }
        for (const char* needle : item.needles) {
            if (checked.out.find(needle) == std::string::npos) {
                return fail(std::string("b100r3_q3: ") + item.name +
                            " 文案不符 out=" + checked.out);
            }
        }
    }

    // 反例 1：具体类型数组变量执行 9 条数组命令 + 取数组成员数，ECL 成功，
    // ecxx 不得误报。
    {
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("b100r3-q3-ok")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 a, 整数型, , \"0\"\n"
             ".局部变量 b, 整数型, , \"2\"\n"
             ".局部变量 t, 文本型, , \"0\"\n"
             ".局部变量 n, 整数型\n"
             "    加入成员 (a, 1)\n"
             "    插入成员 (a, 1, 2)\n"
             "    删除成员 (a, 1)\n"
             "    重定义数组 (a, 真, 3)\n"
             "    复制数组 (b, a)\n"
             "    数组排序 (a, 真)\n"
             "    数组清零 (b)\n"
             "    取命令行 (t)\n"
             "    清除数组 (a)\n"
             "    n ＝ 取数组成员数 (a)\n"
             "    返回 (n)\n"}};
        std::string directory;
        if (auto status = w10b_make_project(files, directory);
            !status.ok()) {
            return status;
        }
        const CliResult checked = run_cli({"check", directory});
        remove_directory_tree(directory);
        if (checked.code != 0 ||
            checked.out.find("ECL_10050") != std::string::npos ||
            checked.out.find("ECL_10051") != std::string::npos) {
            return fail("b100r3_q3: 整数型数组对照 rc=" +
                        std::to_string(checked.code) + " out=" + checked.out);
        }
    }

    // 反例 2：具体类型数组参数 + 加入成员/取数组成员数，ECL 成功。
    {
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("b100r3-q3-param")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 xs, 整数型, , \"1\"\n"
             "    返回 (取数 (xs))\n"
             ".子程序 取数, 整数型\n"
             ".参数 a, 整数型, 数组\n"
             "    加入成员 (a, 1)\n"
             "    返回 (取数组成员数 (a))\n"}};
        std::string directory;
        if (auto status = w10b_make_project(files, directory);
            !status.ok()) {
            return status;
        }
        const CliResult checked = run_cli({"check", directory});
        remove_directory_tree(directory);
        if (checked.code != 0 ||
            checked.out.find("ECL_10050") != std::string::npos ||
            checked.out.find("ECL_10051") != std::string::npos) {
            return fail("b100r3_q3: 整数型数组参数对照 rc=" +
                        std::to_string(checked.code) + " out=" + checked.out);
        }
    }

    // 反例 3：取数组成员数 接受非数组变量与数组元素（ECL 成功）。
    {
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("b100r3-q3-count-ok")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 i, 整数型\n"
             ".局部变量 a, 整数型, , \"3\"\n"
             ".局部变量 n, 整数型\n"
             "    n ＝ 取数组成员数 (i) ＋ 取数组成员数 (a [1])\n"
             "    返回 (n)\n"}};
        std::string directory;
        if (auto status = w10b_make_project(files, directory);
            !status.ok()) {
            return status;
        }
        const CliResult checked = run_cli({"check", directory});
        remove_directory_tree(directory);
        if (checked.code != 0 ||
            checked.out.find("ECL_10050") != std::string::npos ||
            checked.out.find("ECL_10051") != std::string::npos) {
            return fail("b100r3_q3: 取数组成员数变量对照 rc=" +
                        std::to_string(checked.code) + " out=" + checked.out);
        }
    }
    return {};
}

// ---------- B100-R4 Q1：bit16 判据三组修正 ----------
// ECL 1.2.5.7 实测（tmp/b100r4/q1*.tsv）：
//   * #57/#54/#171 的 bit16 形参接受“根节点为数值算术 ＋－×÷ / 一元 －
//     的非纯常量表达式”（临时值按 8B 双精度）；
//   * #669/#670 先做类型/尺寸检查（10157/10159），算术表达式按 Double；
//   * #203 是否为空只接受可空子程序参数，否则 10073/10074/10051。
namespace {

Status b100r4_run_check(const std::string& tag, const std::string& body,
                        bool expect_ok,
                        std::initializer_list<const char*> codes,
                        std::initializer_list<const char*> absent = {},
                        const std::string& extra_methods = "") {
    std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config(tag)},
        {"代码/main.e.txt", ".版本 2\n"
                            ".支持库 krnln\n"
                            ".程序集 main\n"
                            ".子程序 _启动子程序, 整数型\n" +
                                body + "    返回 (0)\n" + extra_methods}};
    std::string directory;
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    const CliResult checked = run_cli({"check", directory});
    remove_directory_tree(directory);
    if (expect_ok) {
        if (checked.code != 0 ||
            checked.out.find("error ECL_") != std::string::npos) {
            return fail("b100r4: " + tag + " 应成功 rc=" +
                        std::to_string(checked.code) + " out=" + checked.out);
        }
        return {};
    }
    if (checked.code == 0) {
        return fail("b100r4: " + tag + " 应报错但 rc=0 out=" +
                    checked.out);
    }
    for (const char* code : codes) {
        if (checked.out.find(code) == std::string::npos) {
            return fail("b100r4: " + tag + " 缺 " + code +
                        " out=" + checked.out);
        }
    }
    for (const char* code : absent) {
        if (checked.out.find(code) != std::string::npos) {
            return fail("b100r4: " + tag + " 不应出现 " + code +
                        " out=" + checked.out);
        }
    }
    return {};
}

}  // namespace

// 正向：四类数值算术表达式由 #57/#54/#171 接受（bit16 放宽）。
Status test_b100r4_q1_bit16_expr_ok() {
    return b100r4_run_check(
        "b100r4-q1-ok",
        ".局部变量 i, 整数型\n"
        ".局部变量 d, 双精度小数型\n"
        ".局部变量 n, 整数型\n"
        ".局部变量 fno, 整数型\n"
        "    n ＝ 取数组下标 (i ＋ 1, 1)\n"
        "    n ＝ 取数组下标 (i × 2 ＋ 1, 1)\n"
        "    n ＝ 取数组下标 (取整 (i) ＋ 1, 1)\n"
        "    n ＝ 取数组下标 (－i, 1)\n"
        "    n ＝ 取数组下标 (d ＋ d, 1)\n"
        "    参考 (n, i ＋ 1)\n"
        "    参考 (n, i × 2 ＋ 1)\n"
        "    参考 (n, 取整 (i) ＋ 1)\n"
        "    参考 (n, －i)\n"
        "    读入数据 (fno, i ＋ 1)\n"
        "    读入数据 (fno, i × 2 ＋ 1)\n"
        "    读入数据 (fno, 取整 (i) ＋ 1)\n"
        "    读入数据 (fno, －i)\n",
        true, {});
}

// 反向：根 ＼/％、纯常量、文本/逻辑表达式、字面量、数组字面量、调用、
// 通用型仍报 10051（bit3 严格判据不回归由下一用例覆盖）。
Status test_b100r4_q1_bit16_expr_reject() {
    return b100r4_run_check(
        "b100r4-q1-reject",
        ".局部变量 i, 整数型\n"
        ".局部变量 t, 文本型\n"
        ".局部变量 lb, 逻辑型\n"
        ".局部变量 g, 通用型\n"
        ".局部变量 n, 整数型\n"
        "    n ＝ 取数组下标 (i ＼ 2, 1)\n"
        "    n ＝ 取数组下标 (i ％ 2, 1)\n"
        "    n ＝ 取数组下标 (1 ＋ 2, 1)\n"
        "    n ＝ 取数组下标 (t ＋ “x”, 1)\n"
        "    n ＝ 取数组下标 (lb 且 lb, 1)\n"
        "    n ＝ 取数组下标 (1, 1)\n"
        "    n ＝ 取数组下标 ({1, 2}, 1)\n"
        "    n ＝ 取数组下标 (探针取整数 (), 1)\n"
        "    n ＝ 取数组下标 (g, 1)\n",
        false, {"ECL_10051"}, {},
        ".子程序 探针取整数, 整数型\n"
        "    返回 (1)\n");
}

// bit3 RECEIVE_VAR_ARRAY 保持严格：数值表达式仍须报 10050。
Status test_b100r4_q1_bit3_regression() {
    if (auto status = b100r4_run_check(
            "b100r4-q1-bit3",
            ".局部变量 i, 整数型\n"
            "    加入成员 (i ＋ 1, 1)\n"
            "    清除数组 (i × 2 ＋ 1)\n",
            false, {"ECL_10050"});
        !status.ok()) {
        return status;
    }
    return b100r4_run_check(
        "b100r4-q1-bit3-ok",
        ".局部变量 a, 整数型, , \"0\"\n"
        ".局部变量 i, 整数型\n"
        "    加入成员 (a, i ＋ 1)\n"
        "    清除数组 (a)\n",
        true, {});
}

// #669/#670：10157/10159 先于 10051；Double 变量 + 数值表达式接受；
// 纯常量表达式先折叠，仍报 10051。
Status test_b100r4_q1_swap_precedence() {
    if (auto status = b100r4_run_check(
            "b100r4-q1-swap-ok",
            ".局部变量 sv, 整数型\n"
            ".局部变量 sd, 双精度小数型\n"
            ".局部变量 i, 整数型\n"
            "    交换变量 (sd, i ＋ 1)\n"
            "    交换变量 (sd, i × 2 ＋ 1)\n"
            "    交换变量 (sd, 取整 (i) ＋ 1)\n"
            "    交换变量 (sd, －i)\n"
            "    强制交换变量 (sd, i ＋ 1)\n"
            "    强制交换变量 (sd, i × 2 ＋ 1)\n"
            "    强制交换变量 (sd, 取整 (i) ＋ 1)\n"
            "    强制交换变量 (sd, －i)\n",
            true, {});
        !status.ok()) {
        return status;
    }
    // 交换变量(int, i＋1) → 10157（类型错误优先于 10051）。
    if (auto status = b100r4_run_check(
            "b100r4-q1-swap-10157",
            ".局部变量 sv, 整数型\n"
            ".局部变量 i, 整数型\n"
            "    交换变量 (sv, i ＋ 1)\n",
            false, {"ECL_10157"}, {"ECL_10051"});
        !status.ok()) {
        return status;
    }
    // 强制交换变量(int, i＋1) → 10159（尺寸错误优先于 10051）。
    if (auto status = b100r4_run_check(
            "b100r4-q1-swap-10159",
            ".局部变量 sv, 整数型\n"
            ".局部变量 i, 整数型\n"
            "    强制交换变量 (sv, i ＋ 1)\n",
            false, {"ECL_10159"}, {"ECL_10051"});
        !status.ok()) {
        return status;
    }
    // 纯常量表达式（先折叠成字面量）与 ＼ 根表达式 → 10051。
    if (auto status = b100r4_run_check(
            "b100r4-q1-swap-pure",
            ".局部变量 sd, 双精度小数型\n"
            "    交换变量 (sd, 1 ＋ 2)\n",
            false, {"ECL_10051"}, {"ECL_10157"});
        !status.ok()) {
        return status;
    }
    return b100r4_run_check(
        "b100r4-q1-swap-idiv",
        ".局部变量 sd, 双精度小数型\n"
        ".局部变量 i, 整数型\n"
        "    强制交换变量 (sd, i ＼ 2)\n",
        false, {"ECL_10051"}, {"ECL_10159"});
}

// #203 是否为空：10073/10074/10051 与可空参数成功四类逐条对拍。
Status test_b100r4_q1_ismissing_rules() {
    // 局部变量 → 10073。
    if (auto status = b100r4_run_check(
            "b100r4-q1-ismissing-10073",
            ".局部变量 v, 整数型\n"
            ".局部变量 ok, 逻辑型\n"
            "    ok ＝ 是否为空 (v)\n",
            false, {"ECL_10073"},
            {"ECL_10051", "ECL_10074"});
        !status.ok()) {
        return status;
    }
    // 非可空参数 → 10074（序号 1 基）。
    {
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("b100r4-q1-ismissing-10074")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 ok, 逻辑型\n"
             "    ok ＝ 测试是否为空 (1)\n"
             "    返回 (0)\n"
             ".子程序 测试是否为空, 逻辑型\n"
             ".参数 参数1, 整数型\n"
             "    返回 (是否为空 (参数1))\n"}};
        std::string directory;
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        const CliResult checked = run_cli({"check", directory});
        remove_directory_tree(directory);
        if (checked.code == 0 ||
            checked.out.find("ECL_10074") == std::string::npos ||
            checked.out.find("测试的参数 1 没有设置“可空”标志。") ==
                std::string::npos ||
            checked.out.find("ECL_10073") != std::string::npos) {
            return fail("b100r4_q1: 10074 对拍失败 rc=" +
                        std::to_string(checked.code) + " out=" + checked.out);
        }
    }
    // 字面量 → 10051。
    if (auto status = b100r4_run_check(
            "b100r4-q1-ismissing-lit",
            ".局部变量 ok, 逻辑型\n"
            "    ok ＝ 是否为空 (1)\n",
            false, {"ECL_10051"}, {"ECL_10073", "ECL_10074"});
        !status.ok()) {
        return status;
    }
    // 通用型参数（含可空）→ 10051（T1 不回归）。
    if (auto status = b100r4_run_check(
            "b100r4-q1-ismissing-generic",
            ".局部变量 ok, 逻辑型\n"
            "    ok ＝ 测试是否为空 (1)\n",
            false, {"ECL_10051"}, {"ECL_10073", "ECL_10074"},
            ".子程序 测试是否为空, 逻辑型\n"
            ".参数 参数1, 通用型, 可空\n"
            "    返回 (是否为空 (参数1))\n");
        !status.ok()) {
        return status;
    }
    // 可空参数 → 成功（整数/文本两型）。
    if (auto status = b100r4_run_check(
            "b100r4-q1-ismissing-nullable",
            ".局部变量 ok, 逻辑型\n"
            "    ok ＝ 测试是否为空 (1)\n",
            true, {},
            {},
            ".子程序 测试是否为空, 逻辑型\n"
            ".参数 参数1, 整数型, 可空\n"
            "    返回 (是否为空 (参数1))\n");
        !status.ok()) {
        return status;
    }
    return b100r4_run_check(
        "b100r4-q1-ismissing-nullable-text",
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ 测试是否为空 (“x”)\n",
        true, {},
        {},
        ".子程序 测试是否为空, 逻辑型\n"
        ".参数 参数1, 文本型, 可空\n"
        "    返回 (是否为空 (参数1))\n");
}

// ---------- B100-R4 Q2：`取命令行` #64 的 10052 ----------
// ECL 1.2.5.7 判据有序（tmp/b100r4/q2_table.txt）：
//   1. 通用型实参 → 10050；
//   2. 非直接变量（字面量/数组字面量/调用）→ 10050；
//   3. 直接变量且基类型 != 文本型（标量/数组/元素/形参）→ 10052；
//   4. 文本型非数组（标量/元素）→ 10050；
//   5. 文本型数组 / 文本数组形参 → 成功。
Status test_b100r4_q2_cmdline_10052() {
    const auto expect = [](const std::string& tag, const std::string& locals,
                           const std::string& call, bool ok,
                           std::initializer_list<const char*> want,
                           std::initializer_list<const char*> absent = {},
                           const std::string& extra = "") {
        return b100r4_run_check(tag, locals + call, ok, want, absent, extra);
    };
    // 判据 3：整数标量 / 整数数组 / 整数数组元素 / 双精度数组 / 整数形参
    // → 10052（不是 10044/10050）。
    if (auto status = expect(
            "b100r4-q2-int-scalar", ".局部变量 i, 整数型\n",
            "    取命令行 (i)\n", false, {"ECL_10052"},
            {"ECL_10044", "ECL_10050"});
        !status.ok()) {
        return status;
    }
    if (auto status = expect(
            "b100r4-q2-int-array", ".局部变量 a, 整数型, , \"0\"\n",
            "    取命令行 (a)\n", false, {"ECL_10052"},
            {"ECL_10044", "ECL_10050"});
        !status.ok()) {
        return status;
    }
    if (auto status = expect(
            "b100r4-q2-int-element", ".局部变量 a, 整数型, , \"0\"\n",
            "    取命令行 (a [1])\n", false, {"ECL_10052"},
            {"ECL_10044", "ECL_10050"});
        !status.ok()) {
        return status;
    }
    if (auto status = expect(
            "b100r4-q2-double-array", ".局部变量 d, 双精度小数型, , \"0\"\n",
            "    取命令行 (d)\n", false, {"ECL_10052"},
            {"ECL_10044", "ECL_10050"});
        !status.ok()) {
        return status;
    }
    if (auto status = expect(
            "b100r4-q2-int-param", ".局部变量 n, 整数型\n",
            "    n ＝ 测试取命令行 (1)\n", false, {"ECL_10052"},
            {"ECL_10044", "ECL_10050"},
            ".子程序 测试取命令行, 整数型\n"
            ".参数 a, 整数型\n"
            "    取命令行 (a)\n"
            "    返回 (0)\n");
        !status.ok()) {
        return status;
    }
    // 判据 1：通用型标量/数组 → 10050（不是 10052）。
    if (auto status = expect(
            "b100r4-q2-generic-scalar", ".局部变量 g, 通用型\n",
            "    取命令行 (g)\n", false, {"ECL_10050"}, {"ECL_10052"});
        !status.ok()) {
        return status;
    }
    if (auto status = expect(
            "b100r4-q2-generic-array", ".局部变量 g, 通用型, , \"0\"\n",
            "    取命令行 (g)\n", false, {"ECL_10050"}, {"ECL_10052"});
        !status.ok()) {
        return status;
    }
    // 判据 2：字面量/数组字面量 → 10050。
    if (auto status = expect("b100r4-q2-literal", "",
                             "    取命令行 (1)\n", false, {"ECL_10050"},
                             {"ECL_10052"});
        !status.ok()) {
        return status;
    }
    if (auto status = expect("b100r4-q2-array-lit", "",
                             "    取命令行 ({“a”, “b”})\n", false,
                             {"ECL_10050"}, {"ECL_10052"});
        !status.ok()) {
        return status;
    }
    // 判据 4：文本型标量 → 10050（不是 10052）。
    if (auto status = expect(
            "b100r4-q2-text-scalar", ".局部变量 t, 文本型\n",
            "    取命令行 (t)\n", false, {"ECL_10050"}, {"ECL_10052"});
        !status.ok()) {
        return status;
    }
    // 判据 5：文本型数组 / 文本数组形参 → 成功。
    if (auto status = expect(
            "b100r4-q2-text-array", ".局部变量 t, 文本型, , \"0\"\n",
            "    取命令行 (t)\n", true, {});
        !status.ok()) {
        return status;
    }
    if (auto status = expect(
            "b100r4-q2-text-array-param",
            ".局部变量 n, 整数型\n.局部变量 t, 文本型, , \"0\"\n",
            "    n ＝ 测试取命令行文本 (t)\n", true, {}, {},
            ".子程序 测试取命令行文本, 整数型\n"
            ".参数 a, 文本型, 数组\n"
            "    取命令行 (a)\n"
            "    返回 (0)\n");
        !status.ok()) {
        return status;
    }
    // 文案逐字对齐（命令名/参数名取 libmeta）。
    {
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("b100r4-q2-msg")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 i, 整数型\n"
             "    取命令行 (i)\n"
             "    返回 (0)\n"}};
        std::string directory;
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        const CliResult checked = run_cli({"check", directory});
        remove_directory_tree(directory);
        const char* needle =
            "错误(10052): 为“取命令行”库命令参数“存放被取回命令行文本的"
            "数组变量”所提供变量的数据类型错误。";
        if (checked.code == 0 ||
            checked.out.find(needle) == std::string::npos) {
            return fail(std::string("b100r4_q2: 10052 文案不符 rc=") +
                        std::to_string(checked.code) + " out=" + checked.out);
        }
    }
    return {};
}

// ---------- B100-R4 Q3：结构（0x41）/类（0x49）参与运算符 ----------
// ECL 1.2.5.7（tmp/b100r4/q3_table.txt）：
//   * 结构：`＋` → 10072；`－ × ÷ ＼ ％` → 10044
//     （不能将“点”数据转换到“双精度小数型”数据。），左右操作数同；
//   * 已声明类实例：同上（＋ 10072，其余 10044 源名“类_T”）；
//   * 未解析类名：ECL 放行（原 q3 探针缺类声明）；
//   * 结构/类数值成员照常参与。
Status test_b100r4_q3_struct_class_operators() {
    const auto struct_check = [](const std::string& tag,
                                 const std::string& expr,
                                 const char* code, const char* needle) {
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config(tag)},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".数据类型 点\n"
             ".成员 x, 整数型\n"
             ".成员 y, 整数型\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 s, 点\n"
             ".局部变量 d, 双精度小数型\n"
             "    d ＝ " + expr + "\n"
             "    返回 (0)\n"}};
        std::string directory;
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        const CliResult checked = run_cli({"check", directory});
        remove_directory_tree(directory);
        if (checked.code == 0 ||
            checked.out.find(code) == std::string::npos ||
            checked.out.find(needle) == std::string::npos) {
            return fail(std::string("b100r4_q3: ") + tag + " rc=" +
                        std::to_string(checked.code) + " out=" + checked.out);
        }
        return Status{};
    };
    // 结构六运算符：＋ 10072；其余 10044（源类型显示结构名“点”）。
    if (auto status = struct_check(
            "b100r4-q3-struct-add", "s ＋ 1", "ECL_10072",
            "只能将数值、文本、字节集相加。");
        !status.ok()) {
        return status;
    }
    const char* const kStructOps[] = {"－", "×", "÷", "＼", "％"};
    for (const char* op : kStructOps) {
        if (auto status = struct_check(
                std::string("b100r4-q3-struct-") + op,
                std::string("s ") + op + " 1", "ECL_10044",
                "不能将“点”数据转换到“双精度小数型”数据。");
            !status.ok()) {
            return status;
        }
    }
    // 右操作数：`1 － s` / `1 ÷ s` 同样 10044（ECL 实测）。
    if (auto status = struct_check(
            "b100r4-q3-struct-right-sub", "1 － s", "ECL_10044",
            "不能将“点”数据转换到“双精度小数型”数据。");
        !status.ok()) {
        return status;
    }
    if (auto status = struct_check(
            "b100r4-q3-struct-right-div", "1 ÷ s", "ECL_10044",
            "不能将“点”数据转换到“双精度小数型”数据。");
        !status.ok()) {
        return status;
    }
    // 结构数值成员照常参与（不误报）。
    {
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("b100r4-q3-struct-member")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".数据类型 点\n"
             ".成员 x, 整数型\n"
             ".成员 y, 整数型\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 s, 点\n"
             ".局部变量 d, 双精度小数型\n"
             "    d ＝ s.x － 1\n"
             "    d ＝ s.y × 2\n"
             "    返回 (0)\n"}};
        std::string directory;
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        const CliResult checked = run_cli({"check", directory});
        remove_directory_tree(directory);
        if (checked.code != 0 ||
            checked.out.find("error ECL_") != std::string::npos) {
            return fail("b100r4_q3: 结构成员运算误报 rc=" +
                        std::to_string(checked.code) + " out=" + checked.out);
        }
    }
    // 已声明的类实例（0x49）：ECL 六运算符全部报错（证据更正：b100r4 原
    // q3 探针缺类声明文件，未解析类型 ECL 放行；tmp/b100r4/runs/
    // realclass_* 补声明后 ECL 1.2.5.7：＋ 10072，其余 10044 源名“类_T”）。
    {
        const auto class_check = [](const std::string& tag,
                                    const std::string& expr,
                                    const char* code, const char* needle) {
            const std::vector<std::pair<std::string, std::string>> files = {
                {"配置.config.json", w10b_config(tag)},
                {"代码/类_T.class.e.txt",
                 ".版本 2\n"
                 ".支持库 krnln\n"
                 ".程序集 类_T, , 类\n"
                 ".程序集变量 值, 整数型\n"},
                {"代码/main.e.txt",
                 ".版本 2\n"
                 ".支持库 krnln\n"
                 ".程序集 main\n"
                 ".子程序 _启动子程序, 整数型\n"
                 ".局部变量 c, 类_T\n"
                 ".局部变量 d, 双精度小数型\n"
                 "    d ＝ " + expr + "\n"
                 "    返回 (0)\n"}};
            std::string directory;
            if (auto status = w10b_make_project(files, directory);
                !status.ok()) {
                return status;
            }
            const CliResult checked = run_cli({"check", directory});
            remove_directory_tree(directory);
            if (checked.code == 0 ||
                checked.out.find(code) == std::string::npos ||
                checked.out.find(needle) == std::string::npos) {
                return fail(std::string("b100r4_q3: ") + tag + " rc=" +
                            std::to_string(checked.code) + " out=" +
                            checked.out);
            }
            return Status{};
        };
        if (auto status = class_check(
                "b100r4-q3-class-add", "c ＋ 1", "ECL_10072",
                "只能将数值、文本、字节集相加。");
            !status.ok()) {
            return status;
        }
        for (const char* op : kStructOps) {
            if (auto status = class_check(
                    std::string("b100r4-q3-class-") + op,
                    std::string("c ") + op + " 1", "ECL_10044",
                    "不能将“类_T”数据转换到“双精度小数型”数据。");
                !status.ok()) {
                return status;
            }
        }
        if (auto status = class_check(
                "b100r4-q3-class-right", "1 － c", "ECL_10044",
                "不能将“类_T”数据转换到“双精度小数型”数据。");
            !status.ok()) {
            return status;
        }
        // 类数值成员照常参与（ECL 实测 rc=1 成功）。
        const std::vector<std::pair<std::string, std::string>> member_files = {
            {"配置.config.json", w10b_config("b100r4-q3-class-member")},
            {"代码/类_T.class.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 类_T, , 类\n"
             ".程序集变量 值, 整数型\n"},
            {"代码/派生.class.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 派生, 公开, 派生\n"
             ".继承 类_T\n"
             ".子程序 测, , 公开\n"
             ".局部变量 c, 类_T\n"
             ".局部变量 d, 双精度小数型\n"
             "    d ＝ c.值 ＋ 1\n"
             "    d ＝ c.值 － 1\n"
             "    d ＝ c.值 × 2\n"},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 p, 派生\n"
             "    p.测 ()\n"
             "    返回 (0)\n"}};
        std::string member_dir;
        if (auto status = w10b_make_project(member_files, member_dir);
            !status.ok()) {
            return status;
        }
        const CliResult member_checked = run_cli({"check", member_dir});
        remove_directory_tree(member_dir);
        if (member_checked.code != 0 ||
            member_checked.out.find("error ECL_") != std::string::npos) {
            return fail("b100r4_q3: 类成员运算误报 rc=" +
                        std::to_string(member_checked.code) +
                        " out=" + member_checked.out);
        }
    }
    // 未声明类名（类型未解析）：ECL 放行六运算符（原 q3 探针场景），
    // ecxx 同样不得误报；类数值成员照常参与。
    {
        std::string ops;
        for (const char* op : {"＋", "－", "×", "÷", "＼", "％"}) {
            ops += std::string("    d ＝ c ") + op + " 1\n";
        }
        ops += "    d ＝ 1 － c\n";
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("b100r4-q3-class-unknown")},
            {"代码/类_T.class.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 类_T, , 类\n"
             ".程序集变量 值, 整数型\n"},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 c, 类_未解析\n"
             ".局部变量 d, 双精度小数型\n" + ops +
                 "    返回 (0)\n"}};
        std::string directory;
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        const CliResult checked = run_cli({"check", directory});
        remove_directory_tree(directory);
        if (checked.code != 0 ||
            checked.out.find("error ECL_") != std::string::npos) {
            return fail("b100r4_q3: 未解析类名放行 rc=" +
                        std::to_string(checked.code) + " out=" + checked.out);
        }
    }
    return {};
}

// 关键点拆条：判据 1/2/4/5（10050 与成功）——与判据 3（10052）分开，
// 失败时能直接定位是“误报 10052”还是“漏报 10050”。
Status test_b100r4_q2_cmdline_other_forms() {
    const auto expect = [](const std::string& tag, const std::string& locals,
                           const std::string& call, bool ok,
                           std::initializer_list<const char*> want,
                           std::initializer_list<const char*> absent = {}) {
        return b100r4_run_check(tag, locals + call, ok, want, absent);
    };
    // 判据 1：通用型 → 10050。
    if (auto status = expect(
            "b100r4-q2b-generic", ".局部变量 g, 通用型\n",
            "    取命令行 (g)\n", false, {"ECL_10050"}, {"ECL_10052"});
        !status.ok()) {
        return status;
    }
    // 判据 2：字面量 → 10050。
    if (auto status = expect("b100r4-q2b-literal", "",
                             "    取命令行 (1)\n", false, {"ECL_10050"},
                             {"ECL_10052"});
        !status.ok()) {
        return status;
    }
    // 判据 4：文本型标量 → 10050。
    if (auto status = expect(
            "b100r4-q2b-text-scalar", ".局部变量 t, 文本型\n",
            "    取命令行 (t)\n", false, {"ECL_10050"}, {"ECL_10052"});
        !status.ok()) {
        return status;
    }
    // 判据 5：文本型数组 → 成功。
    return expect("b100r4-q2b-text-array",
                  ".局部变量 t, 文本型, , \"0\"\n",
                  "    取命令行 (t)\n", true, {});
}

// 关键点拆条：结构 ＋（10072）/ －（10044）/ 成员运算成功。
Status test_b100r4_q3_struct_basic() {
    const auto check = [](const std::string& tag, const std::string& expr,
                          const char* code, const char* needle) {
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config(tag)},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".数据类型 点\n"
             ".成员 x, 整数型\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 s, 点\n"
             ".局部变量 d, 双精度小数型\n"
             "    d ＝ " + expr + "\n"
             "    返回 (0)\n"}};
        std::string directory;
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        const CliResult checked = run_cli({"check", directory});
        remove_directory_tree(directory);
        if (checked.code == 0 ||
            checked.out.find(code) == std::string::npos ||
            checked.out.find(needle) == std::string::npos) {
            return fail(std::string("b100r4_q3b: ") + tag + " rc=" +
                        std::to_string(checked.code) + " out=" + checked.out);
        }
        return Status{};
    };
    if (auto status = check("b100r4-q3b-add", "s ＋ 1", "ECL_10072",
                            "只能将数值、文本、字节集相加。");
        !status.ok()) {
        return status;
    }
    if (auto status = check(
            "b100r4-q3b-sub", "s － 1", "ECL_10044",
            "不能将“点”数据转换到“双精度小数型”数据。");
        !status.ok()) {
        return status;
    }
    // 结构成员运算成功（不误报）。
    {
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("b100r4-q3b-member")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".数据类型 点\n"
             ".成员 x, 整数型\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 s, 点\n"
             ".局部变量 d, 双精度小数型\n"
             "    d ＝ s.x － 1\n"
             "    返回 (0)\n"}};
        std::string directory;
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        const CliResult checked = run_cli({"check", directory});
        remove_directory_tree(directory);
        if (checked.code != 0 ||
            checked.out.find("error ECL_") != std::string::npos) {
            return fail("b100r4_q3b: 结构成员误报 rc=" +
                        std::to_string(checked.code) + " out=" +
                        checked.out);
        }
    }
    return {};
}

// ---------- B100-R5 Q1/Q3/Q4：运算符诊断对拍 ----------
// 证据：docs/reference/b100r5-residual-probes.md §1（＋ 左派发/右源类型）、
// §3（比较运算符）、§4.3（数值运算符右优先）；探针 tmp/b100r5/q1*_table.txt、
// q3*_table.txt、q4*_table.txt。黄金标准 ECL 1.2.5.7：编译错误 rc=-5。
namespace {

Status b100r5_run_check(
    const std::string& tag, const std::string& prelude,
    const std::string& body, int expected_rc,
    std::initializer_list<std::pair<const char*, int>> codes,
    std::initializer_list<const char*> messages = {},
    std::initializer_list<const char*> absent = {},
    const std::vector<std::pair<std::string, std::string>>& extra = {}) {
    std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config(tag)},
        {"代码/main.e.txt", ".版本 2\n"
                            ".支持库 krnln\n"
                            ".程序集 main\n" +
                                prelude +
                                ".子程序 _启动子程序, 整数型\n" + body +
                                "    返回 (0)\n"}};
    for (const auto& file : extra) files.push_back(file);
    std::string directory;
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    const CliResult checked = run_cli({"check", directory});
    remove_directory_tree(directory);
    if (checked.code != expected_rc) {
        return fail("b100r5: " + tag + " rc=" +
                    std::to_string(checked.code) + " want=" +
                    std::to_string(expected_rc) + " out=" + checked.out);
    }
    const auto count_of = [&](const char* needle) {
        std::size_t count = 0;
        std::size_t at = 0;
        const std::string text(needle);
        while ((at = checked.out.find(text, at)) != std::string::npos) {
            ++count;
            at += text.size();
        }
        return count;
    };
    for (const auto& [code, want] : codes) {
        const std::size_t got = count_of(code);
        if (got != static_cast<std::size_t>(want)) {
            return fail("b100r5: " + tag + " " + code + "=" +
                        std::to_string(got) + " want=" +
                        std::to_string(want) + " out=" + checked.out);
        }
    }
    for (const char* message : messages) {
        if (checked.out.find(message) == std::string::npos) {
            return fail("b100r5: " + tag + " 缺文案 “" + message +
                        "” out=" + checked.out);
        }
    }
    for (const char* message : absent) {
        if (checked.out.find(message) != std::string::npos) {
            return fail("b100r5: " + tag + " 不应出现 “" + message +
                        "” out=" + checked.out);
        }
    }
    return {};
}

constexpr const char* kR5StructPrelude =
    ".数据类型 点\n.成员 x, 整数型\n";

std::vector<std::pair<std::string, std::string>> b100r5_class_files() {
    return {{"代码/类_T.class.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 类_T, , 类\n"
             ".程序集变量 值, 整数型\n"}};
}

}  // namespace

// Q3/Q5：同一种复合类型（结构/类/字体/变体型）比较 → 10080。
Status test_b100r5_q3_compare_composite() {
    return b100r5_run_check(
        "b100r5-q3-composite", kR5StructPrelude,
        ".局部变量 s, 点\n"
        ".局部变量 s2, 点\n"
        ".局部变量 c, 类_T\n"
        ".局部变量 c2, 类_T\n"
        ".局部变量 f, 字体\n"
        ".局部变量 f2, 字体\n"
        ".局部变量 v, 变体型\n"
        ".局部变量 v2, 变体型\n"
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ s ＝ s2\n"
        "    ok ＝ s ＜ s2\n"
        "    ok ＝ c ＝ c2\n"
        "    ok ＝ f ＝ f2\n"
        "    ok ＝ v ＝ v2\n",
        1, {{"ECL_10080", 5}},
        {"复合类型数据之间不能进行比较。"},
        {"ECL_10044"}, b100r5_class_files());
}

// Q3：不同复合类型或复合 vs 其它 → 10044，方向恒为左→右；
// 基础类型不同（整数/文本/逻辑/日期）同样 10044 左→右。
Status test_b100r5_q3_compare_direction() {
    return b100r5_run_check(
        "b100r5-q3-direction", kR5StructPrelude,
        ".局部变量 s, 点\n"
        ".局部变量 c, 类_T\n"
        ".局部变量 v, 变体型\n"
        ".局部变量 f, 字体\n"
        ".局部变量 i, 整数型\n"
        ".局部变量 t, 文本型\n"
        ".局部变量 lb, 逻辑型\n"
        ".局部变量 dt, 日期时间型\n"
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ i ＝ t\n"
        "    ok ＝ t ＝ i\n"
        "    ok ＝ lb ＝ i\n"
        "    ok ＝ i ＝ dt\n"
        "    ok ＝ i ＝ s\n"
        "    ok ＝ s ＝ c\n"
        "    ok ＝ i ＝ v\n"
        "    ok ＝ v ＝ i\n"
        "    ok ＝ i ＝ f\n",
        1, {{"ECL_10044", 9}},
        {"不能将“整数型”数据转换到“文本型”数据。",
         "不能将“文本型”数据转换到“整数型”数据。",
         "不能将“逻辑型”数据转换到“整数型”数据。",
         "不能将“整数型”数据转换到“日期时间型”数据。",
         "不能将“整数型”数据转换到“点”数据。",
         "不能将“点”数据转换到“类_T”数据。",
         "不能将“整数型”数据转换到“变体型”数据。",
         "不能将“变体型”数据转换到“整数型”数据。",
         "不能将“整数型”数据转换到“字体”数据。"},
        {"ECL_10080"}, b100r5_class_files());
}

// Q3：任一整个数组参与比较 → 10044，“<数组>”→“通用型”，右数组优先。
Status test_b100r5_q3_compare_array() {
    return b100r5_run_check(
        "b100r5-q3-array", "",
        ".局部变量 a, 整数型, , \"2\"\n"
        ".局部变量 b, 整数型, , \"2\"\n"
        ".局部变量 t, 文本型, , \"2\"\n"
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ a ＝ b\n"
        "    ok ＝ t ＝ a\n"
        "    ok ＝ a ＝ 1\n",
        1, {{"ECL_10044", 3}},
        {"不能将“整数型 数组”数据转换到“通用型”数据。"},
        {"ECL_10080", "文本型 数组"});
}

// Q3：`≈` 只接受文本；两侧都可能非法时右操作数优先。
Status test_b100r5_q3_compare_approx() {
    return b100r5_run_check(
        "b100r5-q3-approx", kR5StructPrelude,
        ".局部变量 i, 整数型\n"
        ".局部变量 d, 双精度小数型\n"
        ".局部变量 t, 文本型\n"
        ".局部变量 s, 点\n"
        ".局部变量 s2, 点\n"
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ t ≈ t\n"
        "    ok ＝ i ≈ i\n"
        "    ok ＝ t ≈ i\n"
        "    ok ＝ i ≈ t\n"
        "    ok ＝ s ≈ d\n"
        "    ok ＝ s ≈ s2\n",
        1, {{"ECL_10044", 5}},
        {"不能将“整数型”数据转换到“文本型”数据。",
         "不能将“双精度小数型”数据转换到“文本型”数据。",
         "不能将“点”数据转换到“文本型”数据。"},
        {"ECL_10080"});
}

// B100-R6 Q4e 修正：语句型是 8B 句柄，同类型六种关系比较合法；子程序
// 指针仅 `＝/≠` 合法。旧断言的 `sp ＝ 0` 与 ECL 1.2.5.7 冲突（实测
// 10044 子程序指针→整数型，tmp/b100r6 q4c/q4g），已删除。
Status test_b100r5_q3_compare_handles_ok() {
    return b100r5_run_check(
        "b100r5-q3-handles", "",
        ".局部变量 s1, 语句型\n"
        ".局部变量 s2, 语句型\n"
        ".局部变量 sp, 子程序指针\n"
        ".局部变量 sp2, 子程序指针\n"
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ s1 ＝ s2\n"
        "    ok ＝ s1 ＞ s2\n"
        "    ok ＝ s1 ≤ s2\n"
        "    ok ＝ sp ＝ sp2\n"
        "    ok ＝ sp ≠ sp2\n",
        0, {}, {}, {"ECL_10080", "ECL_10044", "ECL_10076"});
}

// B100-R6 Q4b：整数组参与 `＋` → 10044 `“<类型> 数组”→“通用型”`；
// 两侧都是数组时右侧优先（tmp/b100r6 q4/q4b）。
Status test_b100r6_q4_add_array() {
    return b100r5_run_check(
        "b100r6-q4-add-array", "",
        ".局部变量 a, 整数型, , \"2\"\n"
        ".局部变量 a2, 整数型, , \"2\"\n"
        ".局部变量 t, 文本型, , \"2\"\n"
        ".局部变量 i, 整数型\n"
        "    i ＝ a ＋ 1\n"
        "    i ＝ 1 ＋ a\n"
        "    i ＝ a ＋ a2\n"
        "    i ＝ a ＋ t\n"
        "    i ＝ t ＋ a\n",
        1, {{"ECL_10044", 5}},
        {"不能将“整数型 数组”数据转换到“通用型”数据。",
         "不能将“文本型 数组”数据转换到“通用型”数据。"},
        {"ECL_10072", "ECL_10080"});
}

// B100-R6 Q4b 附带：`{ 1 }` 字面量数组在 `＋` 中按**字节集**参与，
// `b 字节集 ＋ {1} ＋ {2}` 合法；它与整数组变量相加仍报整数组（q4i）。
Status test_b100r6_q4_add_literal_array() {
    return b100r5_run_check(
        "b100r6-q4-add-litarr", "",
        ".局部变量 b, 字节集\n"
        ".局部变量 c, 字节集\n"
        ".局部变量 a, 整数型, , \"2\"\n"
        ".局部变量 i, 整数型\n"
        "    b ＝ { 5 }\n"
        "    c ＝ b ＋ { 1 } ＋ { 2 }\n"
        "    i ＝ a ＋ { 1 }\n"
        "    i ＝ { 1 } ＋ a\n",
        1, {{"ECL_10044", 2}},
        {"不能将“整数型 数组”数据转换到“通用型”数据。"},
        {"ECL_10072", "字节型 数组"});
}

// B100-R6 Q4c：左数值**立即量/常量** + 右非数值变量（结构/日期/逻辑/
// 语句型/类）→ 10072；左数值**变量**仍 10044 右→双精度（q4b/q4d）。
Status test_b100r6_q4_add_literal_object() {
    return b100r5_run_check(
        "b100r6-q4-add-literal", kR5StructPrelude,
        ".局部变量 i, 整数型\n"
        ".局部变量 r, 整数型\n"
        ".局部变量 s, 点\n"
        ".局部变量 dt, 日期时间型\n"
        ".局部变量 lb, 逻辑型\n"
        ".局部变量 st, 语句型\n"
        ".局部变量 o, 类_T\n"
        "    r ＝ 1 ＋ s\n"
        "    r ＝ 1.5 ＋ dt\n"
        "    r ＝ 1 ＋ lb\n"
        "    r ＝ 1 ＋ st\n"
        "    r ＝ 1 ＋ o\n"
        "    r ＝ i ＋ s\n"
        "    r ＝ i ＋ dt\n",
        3, {{"ECL_10072", 5}, {"ECL_10044", 2}},
        {"只能将数值、文本、字节集相加。",
         "不能将“点”数据转换到“双精度小数型”数据。",
         "不能将“日期时间型”数据转换到“双精度小数型”数据。"},
        {"ECL_10080"}, b100r5_class_files());
}

// B100-R6 Q4e：语句型/子程序指针只与同类型比较合法；与数值比较 10044
// 左→右（q4b/q4c/q4d/q4g）。
Status test_b100r6_q4_compare_handles_mismatch() {
    return b100r5_run_check(
        "b100r6-q4-compare-handles", "",
        ".局部变量 st, 语句型\n"
        ".局部变量 st2, 语句型\n"
        ".局部变量 sp, 子程序指针\n"
        ".局部变量 sp2, 子程序指针\n"
        ".局部变量 i, 整数型\n"
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ st ＝ i\n"
        "    ok ＝ i ＝ st\n"
        "    ok ＝ sp ＝ 0\n"
        "    ok ＝ sp ≠ i\n"
        "    ok ＝ st ＝ st2\n"
        "    ok ＝ sp ＝ sp2\n",
        1, {{"ECL_10044", 4}},
        {"不能将“条件语句型”数据转换到“整数型”数据。",
         "不能将“整数型”数据转换到“条件语句型”数据。",
         "不能将“子程序指针”数据转换到“整数型”数据。"},
        {"ECL_10076", "ECL_10080"});
}

// B100-R6 Q4e：子程序指针 `＜ ＞ ≤ ≥` → 10076；`≈` 仍 10044 右→文本；
// 与数值的比较先走类型不匹配 10044（`sp ＜ 0`，q4d/q4e/q4g）。
Status test_b100r6_q4_compare_subptr_relational() {
    return b100r5_run_check(
        "b100r6-q4-subptr-rel", "",
        ".局部变量 sp, 子程序指针\n"
        ".局部变量 sp2, 子程序指针\n"
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ sp ＜ sp2\n"
        "    ok ＝ sp ＞ sp2\n"
        "    ok ＝ sp ≤ sp2\n"
        "    ok ＝ sp ≥ sp2\n"
        "    ok ＝ sp ≈ sp2\n"
        "    ok ＝ sp ＜ 0\n",
        1, {{"ECL_10076", 4}, {"ECL_10044", 2}},
        {"子程序指针只能使用“等于”或“不等于”命令进行比较。",
         "不能将“子程序指针”数据转换到“文本型”数据。",
         "不能将“子程序指针”数据转换到“整数型”数据。"},
        {"ECL_10080"});
}

// B100-R7 Q1：数值字面量数组在比较中按字节集**值**参与（ECL 实测
// tmp/b100r7 q1）：`{1}＝{2}`、`{1,2}＝{1,2}`、`{}= {}`、`字节集＝{1}`、
// `{1}＝字节集`、`字节集＝{}` 全部编译成功。
Status test_b100r7_cmp_literal_array_byteset() {
    return b100r5_run_check(
        "b100r7-cmp-litarr-byteset", "",
        ".局部变量 b, 字节集\n"
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ { 1 } ＝ { 2 }\n"
        "    ok ＝ { 1, 2 } ＝ { 1, 2 }\n"
        "    ok ＝ { } ＝ { }\n"
        "    ok ＝ b ＝ { 1 }\n"
        "    ok ＝ { 1 } ＝ b\n"
        "    ok ＝ b ＝ { }\n",
        0, {}, {}, {"ECL_10044", "字节型 数组"});
}

// B100-R7 Q1：数值字面量数组与整数组变量比较仍按整数组报 10044，
// 且报**数组变量那一侧**（`a＝{1}` 左、`{1}＝a` 右）→“通用型”
// （ECL 实测 tmp/b100r7 q1 cmp_litarr_intarr / q2）。
Status test_b100r7_cmp_literal_array_vs_array() {
    return b100r5_run_check(
        "b100r7-cmp-litarr-array", "",
        ".局部变量 a, 整数型, , \"2\"\n"
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ a ＝ { 1 }\n"
        "    ok ＝ { 1 } ＝ a\n",
        1, {{"ECL_10044", 2}},
        {"不能将“整数型 数组”数据转换到“通用型”数据。"},
        {"字节型 数组"});
}

// B100-R7 Q1：文本字面量数组在 ECL 比较里仍是“文本型 数组”（不按
// 字节集），与文本/字节集/另一个文本字面量数组比较都报整数组 10044
// （ECL 实测 tmp/b100r7 q1/q2）。
Status test_b100r7_cmp_text_literal_array() {
    return b100r5_run_check(
        "b100r7-cmp-txt-litarr", "",
        ".局部变量 t, 文本型\n"
        ".局部变量 b, 字节集\n"
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ { “a” } ＝ { “b” }\n"
        "    ok ＝ t ＝ { “a” }\n"
        "    ok ＝ b ＝ { “a” }\n",
        1, {{"ECL_10044", 3}},
        {"不能将“文本型 数组”数据转换到“通用型”数据。"});
}

// B100-R7 Q1：数值字面量数组与非字节集**标量**比较 → 10044
// `<另一侧类型>→字节集`；与数值立即量比较按左→右原文案；
// `≈` 仍按右操作数→文本型（ECL 实测 tmp/b100r7 q3/q4/q5）。
Status test_b100r7_cmp_literal_array_scalar() {
    return b100r5_run_check(
        "b100r7-cmp-litarr-scalar", "",
        ".局部变量 i, 整数型\n"
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ i ＝ { 1 }\n"
        "    ok ＝ { 1 } ＝ i\n"
        "    ok ＝ { 1 } ＝ 2\n"
        "    ok ＝ 2 ＝ { 1 }\n"
        "    ok ＝ { 1 } ≈ { 2 }\n",
        1, {{"ECL_10044", 5}},
        {"不能将“整数型”数据转换到“字节集”数据。",
         "不能将“字节型 数组”数据转换到“整数型”数据。",
         "不能将“整数型”数据转换到“字节型 数组”数据。",
         "不能将“字节型 数组”数据转换到“文本型”数据。"});
}

// B100-R8 Q2：`{}` 静态定型为“整数型 数组”（不是空字节集）：
// `i＝{}`/`t＝{}` → 10044；`b＝{}` 成功（ECL 实测 tmp/b100r8 q2）。
Status test_b100r8_q2_empty_literal_array() {
    return b100r5_run_check(
        "b100r8-q2-empty-array", "",
        ".局部变量 i, 整数型\n"
        ".局部变量 t, 文本型\n"
        ".局部变量 b, 字节集\n"
        "    i ＝ {}\n"
        "    t ＝ {}\n"
        "    b ＝ {}\n",
        1, {{"ECL_10044", 2}},
        {"不能将“整数型 数组”数据转换到“整数型”数据。",
         "不能将“整数型 数组”数据转换到“文本型”数据。"},
        {"ECL_10082"});
}

// B100-R8 Q2：字面量数组显示名按元素类型：整数元素→字节型 数组，
// 双精度元素→双精度小数型 数组（此前一律显示 字节型 数组）。
Status test_b100r8_q2_literal_array_display() {
    return b100r5_run_check(
        "b100r8-q2-litarr-display", "",
        ".局部变量 i, 整数型\n"
        "    i ＝ { 1 }\n"
        "    i ＝ { 1.5 }\n",
        1, {{"ECL_10044", 2}},
        {"不能将“字节型 数组”数据转换到“整数型”数据。",
         "不能将“双精度小数型 数组”数据转换到“整数型”数据。"});
}

// B100-R8 Q2：空字面量数组与数值字面量数组/字节集按值比较合法；
// 与文本字面量数组比较报 文本型 数组→通用型（右/左数组侧）。
Status test_b100r8_q2_empty_literal_array_compare() {
    return b100r5_run_check(
        "b100r8-q2-empty-array-cmp", "",
        ".局部变量 b, 字节集\n"
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ {} ＝ {}\n"
        "    ok ＝ {} ＝ { 1 }\n"
        "    ok ＝ {} ＝ { 1.5 }\n"
        "    ok ＝ {} ＝ b\n"
        "    ok ＝ b ＝ {}\n"
        "    ok ＝ {} ＝ { “a” }\n"
        "    ok ＝ { “a” } ＝ {}\n"
        "    ok ＝ {} ≠ { “a” }\n",
        1, {{"ECL_10044", 3}},
        {"不能将“文本型 数组”数据转换到“通用型”数据。"},
        {"ECL_10082", "ECL_10077"});
}

// B100-R8 Q2：数组常数之间只能 `＝/≠`，`{}＜{}` → 10082（ECL 原文）。
Status test_b100r8_q2_array_constant_relational() {
    return b100r5_run_check(
        "b100r8-q2-array-const-rel", "",
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ {} ＜ {}\n",
        1, {{"ECL_10082", 1}},
        {"数组常数之间只能使用“等于”或“不等于”命令进行比较。"},
        {"ECL_10044"});
}

// B100-R8 Q5：文本字面量数组是真数组，任一侧出现 → 10044
// 文本型 数组→通用型（标量/文本/字节集/空/整数字面量数组同）。
Status test_b100r8_q5_text_literal_array_add() {
    return b100r5_run_check(
        "b100r8-q5-text-litarr-add", "",
        ".局部变量 i, 整数型\n"
        ".局部变量 t, 文本型\n"
        ".局部变量 b, 字节集\n"
        "    i ＝ { “a” } ＋ 1\n"
        "    i ＝ 1 ＋ { “a” }\n"
        "    i ＝ { “a” } ＋ { “b” }\n"
        "    i ＝ { “a” } ＋ t\n"
        "    i ＝ { “a” } ＋ b\n"
        "    i ＝ { “a” } ＋ {}\n"
        "    i ＝ { “a” } ＋ { 1 }\n",
        3, {{"ECL_10044", 7}},
        {"不能将“文本型 数组”数据转换到“通用型”数据。"},
        {"不能将“整数型”数据转换到“字节集”数据。"});
}

// B100-R8 Q5：无整数字面量锚点的 `{}` / `{1.5}` 不是字节集常量，
// `＋` 按数组侧报 `<X 数组>→双精度小数型`。
Status test_b100r8_q5_empty_literal_array_add() {
    return b100r5_run_check(
        "b100r8-q5-empty-litarr-add", "",
        ".局部变量 i, 整数型\n"
        ".局部变量 t, 文本型\n"
        ".局部变量 b, 字节集\n"
        ".局部变量 b2, 字节集\n"
        "    i ＝ {} ＋ 1\n"
        "    i ＝ 1 ＋ {}\n"
        "    i ＝ {} ＋ {}\n"
        "    b2 ＝ {} ＋ b\n"
        "    i ＝ {} ＋ t\n"
        "    i ＝ {} ＋ { 1.5 }\n",
        3, {{"ECL_10044", 6}},
        {"不能将“整数型 数组”数据转换到“双精度小数型”数据。"},
        {"不能将“整数型”数据转换到“字节集”数据。"});
}

// B100-R8 Q5：双精度字面量数组在无整数锚点时同样报
// `<左数组>→双精度小数型`（`{}＋{1.5}` 取左空数组显示）。
Status test_b100r8_q5_double_literal_array_add() {
    return b100r5_run_check(
        "b100r8-q5-double-litarr-add", "",
        ".局部变量 i, 整数型\n"
        ".局部变量 b, 字节集\n"
        ".局部变量 b2, 字节集\n"
        "    i ＝ { 1.5 } ＋ 1\n"
        "    i ＝ 1 ＋ { 1.5 }\n"
        "    b2 ＝ { 1.5 } ＋ b\n"
        "    i ＝ { 1.5 } ＋ { 2.5 }\n"
        "    i ＝ {} ＋ { 1.5 }\n"
        "    i ＝ { 1.5 } ＋ {}\n",
        3, {{"ECL_10044", 6}, {"ECL_10082", 0}},
        {"不能将“双精度小数型 数组”数据转换到“双精度小数型”数据。",
         "不能将“整数型 数组”数据转换到“双精度小数型”数据。"});
}

// B100-R8 Q5：整数字面量数组（锚点）与字节集/字面量数组相加成功；
// `{} ＋ {1}`、`{1} ＋ {}`、`{1} ＋ {1.5}`、`{1.5} ＋ {1}` 均为字节集。
Status test_b100r8_q5_integer_anchor_add_ok() {
    return b100r5_run_check(
        "b100r8-q5-int-anchor-add", "",
        ".局部变量 b, 字节集\n"
        ".局部变量 b2, 字节集\n"
        "    b ＝ { 1 }\n"
        "    b2 ＝ { 1 } ＋ b\n"
        "    b2 ＝ b ＋ { 1 }\n"
        "    b2 ＝ {} ＋ { 1 }\n"
        "    b2 ＝ { 1 } ＋ {}\n"
        "    b2 ＝ { 1 } ＋ { 2 }\n"
        "    b2 ＝ { 1.5 } ＋ { 1 }\n"
        "    b2 ＝ { 1 } ＋ { 1.5 }\n"
        "    b2 ＝ {} ＋ { 1, 2 }\n"
        "    b2 ＝ b ＋ { 1 } ＋ { 2 }\n",
        0, {}, {}, {"ECL_10044", "ECL_10082"});
}

// B100-R8 Q5：`{1}＋{2}` 折叠为字节集，赋给逻辑目标报
// 10044 字节集→逻辑型（此前表达式推断未知导致漏报）。
Status test_b100r8_q5_byteset_result_assign_logic() {
    return b100r5_run_check(
        "b100r8-q5-byteset-assign-logic", "",
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ { 1 } ＋ { 2 }\n"
        "    ok ＝ {} ＋ { 1 }\n",
        1, {{"ECL_10044", 2}},
        {"不能将“字节集”数据转换到“逻辑型”数据。"},
        {"ECL_10082"});
}

// B100-T17：逻辑字面量数组是真实数组，`＋` 任一侧出现 → 10044
// “逻辑型 数组”→“通用型”（ECL 1.2.5.7 实测 tmp/b100t17）。两侧同时是
// 真实数组时点名右侧（`{真}＋{"a"}` 报文本数组、`{"a"}＋{真}` 报逻辑数组）。
Status test_b100t17_bool_literal_array_add() {
    return b100r5_run_check(
        "b100t17-bool-litarr-add", "",
        ".局部变量 t, 文本型\n"
        ".局部变量 b, 字节集\n"
        ".局部变量 lb, 逻辑型\n"
        "    lb ＝ { 真 } ＋ { 1 }\n"
        "    lb ＝ { 真 } ＋ { 假 }\n"
        "    lb ＝ { 真 } ＋ b\n"
        "    lb ＝ b ＋ { 真 }\n"
        "    lb ＝ { 真 } ＋ 真\n"
        "    lb ＝ { 真 } ＋ { “a” }\n"
        "    lb ＝ { “a” } ＋ { 真 }\n",
        3, {{"ECL_10044", 7}},
        {"不能将“逻辑型 数组”数据转换到“通用型”数据。",
         "不能将“文本型 数组”数据转换到“通用型”数据。"},
        {"不能将“整数型”数据转换到“字节集”数据。"});
}

// B100-T17b：字节集（含按字节集值参与的数值字面量数组）只能 `＝/≠`，
// 关系比较报 10077（ECL 原文：`{1}＜b`/`b＜{1}`/`{}＜b`/`{1.5}≤b`/`b＞b`；
// `＝/≠` 合法）。
Status test_b100t17_byteset_relational_compare() {
    return b100r5_run_check(
        "b100t17-byteset-rel", "",
        ".局部变量 b, 字节集\n"
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ { 1 } ＜ b\n"
        "    ok ＝ b ＜ { 1 }\n"
        "    ok ＝ {} ＜ b\n"
        "    ok ＝ { 1.5 } ≤ b\n"
        "    ok ＝ b ＞ b\n"
        "    ok ＝ { 1 } ＝ b\n"
        "    ok ＝ b ≠ { 1 }\n"
        "    ok ＝ b ＝ b\n",
        1, {{"ECL_10077", 5}, {"ECL_10044", 0}},
        {"字节集只能使用“等于”或“不等于”命令进行比较。"});
}

// B100-T17b：两个数值字面量数组（数组常数）关系比较统一报 10082，
// 不再区分是否有整数锚点（`{1}＜{2}`、`{1}＜{}`、`{1.5}＜{1}`）。
Status test_b100t17_array_constant_relational() {
    return b100r5_run_check(
        "b100t17-array-const-rel", "",
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ { 1 } ＜ { 2 }\n"
        "    ok ＝ { 1 } ＜ {}\n"
        "    ok ＝ { 1.5 } ＜ { 1 }\n",
        1, {{"ECL_10082", 3}, {"ECL_10077", 0}},
        {"数组常数之间只能使用“等于”或“不等于”命令进行比较。"});
}

// B100-T17c：无锚点字面量数组 `＋`（`{}＋{}`、`{}＋{1.5}`）在 ECL 是
// 编译失败（10044）。ecxx 必须在 bind 阶段拒绝：exe rc=3、无产物、
// 诊断即 bind 原文，不再出现 codegen 补充诊断。
Status test_b100t17_unanchored_array_add_exe() {
    std::string directory;
    if (auto status = w10b_make_project(
            {{"配置.config.json", w10b_config("t17-unanchored-exe")},
             {"代码/main.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 main\n"
              ".子程序 _启动子程序, 整数型\n"
              "    .局部变量 b, 字节集\n"
              "    b ＝ {} ＋ {}\n"
              "    b ＝ {} ＋ { 1.5 }\n"
              "    返回 (0)\n"}},
            directory);
        !status.ok()) {
        return status;
    }
    const std::string exe_path =
        common::path_join(directory, "unanchored.exe");
    const CliResult exe = run_cli({"exe", directory, exe_path});
    const bool produced = common::path_exists(exe_path);
    remove_directory_tree(directory);
    const std::string text = exe.err + exe.out;
    if (exe.code != 3 || produced ||
        text.find("不能将“整数型 数组”数据转换到“双精度小数型”数据。") ==
            std::string::npos ||
        text.find("codegen:") != std::string::npos) {
        return fail("b100t17 unanchored exe rc=" + std::to_string(exe.code) +
                    " produced=" + (produced ? "1" : "0") + " out=" + text);
    }
    return {};
}

// B101：字面量数组显示名按元素**值**三档（ECL 1.2.5.7 实测
// docs/reference/b101-literal-array-probes.md §2）：
// 0..255→字节型 数组；int32 内其余整数→整数型 数组；
// 非整数/超 int32→双精度小数型 数组。`{256.0}` 也按值归整数型。
Status test_b101_literal_array_display_value_tiers() {
    return b100r5_run_check(
        "b101-litarr-display-tiers", "",
        ".局部变量 i, 整数型\n"
        "    i ＝ { 1 }\n"
        "    i ＝ { 255 }\n"
        "    i ＝ { 256 }\n"
        "    i ＝ { 300 }\n"
        "    i ＝ { 2147483647 }\n"
        "    i ＝ { 256.0 }\n"
        "    i ＝ { 1, 300 }\n"
        "    i ＝ { 1, 2 }\n"
        "    i ＝ { 1.5 }\n"
        "    i ＝ { 1, 1.5 }\n"
        "    i ＝ { 2147483648 }\n",
        1, {{"ECL_10044", 11}},
        {"不能将“字节型 数组”数据转换到“整数型”数据。",
         "不能将“整数型 数组”数据转换到“整数型”数据。",
         "不能将“双精度小数型 数组”数据转换到“整数型”数据。"},
        {"短整数型 数组", "长整数型 数组"});
}

// B101：字节集锚点 = **所有元素都在 0..255**（ECL 1.2.5.7 实测
// b101-literal-array-probes §4.2）：`{256}`/`{300}`/`{1,300}`/`{1.5}`/
// `{}` 都不是锚点，单独与标量/字节集 `＋` 报
// `“整数型 数组”→“双精度小数型”`；另一侧是 0..255 锚点时成功。
Status test_b101_literal_array_anchor_boundary() {
    return b100r5_run_check(
        "b101-litarr-anchor", "",
        ".局部变量 b, 字节集\n"
        ".局部变量 b2, 字节集\n"
        "    b2 ＝ { 256 } ＋ 1\n"
        "    b2 ＝ { 256 } ＋ b\n"
        "    b2 ＝ { 300 } ＋ { 400 }\n"
        "    b2 ＝ { 300 } ＋ { 1.5 }\n"
        "    b2 ＝ {} ＋ { 256 }\n"
        "    b2 ＝ { 256 } ＋ { 1 }\n"
        "    b2 ＝ { 255 } ＋ { 1.5 }\n"
        "    b2 ＝ {} ＋ { 255 }\n",
        3, {{"ECL_10044", 5}},
        {"不能将“整数型 数组”数据转换到“双精度小数型”数据。"},
        {"不能将“整数型”数据转换到“字节集”数据。"});
}

// B101：日期字面量数组是**真实数组**，`＋` 无论另一侧是什么都报
// `“日期时间型 数组”→“通用型”`（ECL 1.2.5.7 实测 b101 §4.3）；
// `dt＋{[日期]}` 不再是 10072。
Status test_b101_date_literal_array_add() {
    return b100r5_run_check(
        "b101-date-litarr-add", "",
        ".局部变量 b, 字节集\n"
        ".局部变量 t, 文本型\n"
        ".局部变量 dt, 日期时间型\n"
        "    b ＝ { [2020年1月2日] } ＋ { [2020年1月2日] }\n"
        "    b ＝ { [2020年1月2日] } ＋ 1\n"
        "    b ＝ dt ＋ { [2020年1月2日] }\n"
        "    b ＝ { [2020年1月2日] } ＋ b\n"
        "    b ＝ { [2020年1月2日] } ＋ t\n"
        "    b ＝ t ＋ { [2020年1月2日] }\n",
        3, {{"ECL_10044", 6}, {"ECL_10072", 0}},
        {"不能将“日期时间型 数组”数据转换到“通用型”数据。"});
}

// B101：`≈` 分支在数组分支之前，右操作数优先且目标恒为“文本型”
// （ECL 1.2.5.7 实测 b101 §5）：文本/逻辑/日期/数值字面量数组都按
// `“<X 数组>”→“文本型”`，字节集恒 `“字节集”→“文本型”`（非 10077）。
Status test_b101_approx_array_operand() {
    return b100r5_run_check(
        "b101-approx-litarr", "",
        ".局部变量 b, 字节集\n"
        ".局部变量 t, 文本型\n"
        ".局部变量 r, 逻辑型\n"
        "    r ＝ { 真 } ≈ b\n"
        "    r ＝ { [2020年1月2日] } ≈ b\n"
        "    r ＝ { “a” } ≈ { “b” }\n"
        "    r ＝ { “a” } ≈ t\n"
        "    r ＝ { 真 } ≈ t\n"
        "    r ＝ t ≈ { “a” }\n"
        "    r ＝ {} ≈ t\n"
        "    r ＝ b ≈ {}\n",
        1, {{"ECL_10044", 8}, {"ECL_10077", 0}, {"ECL_10082", 0}},
        {"不能将“字节集”数据转换到“文本型”数据。",
         "不能将“文本型 数组”数据转换到“文本型”数据。",
         "不能将“逻辑型 数组”数据转换到“文本型”数据。",
         "不能将“整数型 数组”数据转换到“文本型”数据。"},
        {"通用型"});
}

// B100-R7 Q2：`exe <txt dir>` 直编通路也必须把被可达 `载入` 引用的
// 窗口事件方法当作检查根（T13b 已接入 check <dir>/check <.e>/exe <.e>）。
// 同一 txt 工程：check rc=1、exe rc=3，均报事件方法体内的 ECL_10044。
Status test_b100r7_exe_txt_window_event_root() {
    std::string directory;
    if (auto status = w10b_make_project(
            b100r6_window_files("    载入 (窗口1, , 真)\n"), directory);
        !status.ok()) {
        return status;
    }
    const CliResult txt_check = run_cli({"check", directory});
    const std::string exe_path = common::path_join(directory, "winload.exe");
    const CliResult txt_exe = run_cli({"exe", directory, exe_path});
    remove_directory_tree(directory);
    if (txt_check.code != 1 ||
        txt_check.out.find("ECL_10044") == std::string::npos) {
        return fail("b100r7 exe txt window: check rc=" +
                    std::to_string(txt_check.code) + " out=" +
                    txt_check.out);
    }
    const std::string exe_text = txt_exe.err + txt_exe.out;
    if (txt_exe.code != 3 || exe_text.find("ECL_10044") == std::string::npos) {
        return fail("b100r7 exe txt window: exe rc=" +
                    std::to_string(txt_exe.code) + " out=" + exe_text);
    }
    return {};
}

// Q1：`＋` 的左操作数派发 —— 10072 只由左拒绝集（逻辑左）产生；
// 数值左侧遇逻辑右侧 → 10044 逻辑型→双精度小数型；数值互加成功。
Status test_b100r5_q1_add_left_dispatch() {
    return b100r5_run_check(
        "b100r5-q1-left", "",
        ".局部变量 i, 整数型\n"
        ".局部变量 l, 长整数型\n"
        ".局部变量 d, 双精度小数型\n"
        ".局部变量 lb, 逻辑型\n"
        ".局部变量 r, 双精度小数型\n"
        "    r ＝ i ＋ lb\n"
        "    r ＝ lb ＋ i\n"
        "    r ＝ i ＋ l\n"
        "    r ＝ l ＋ i\n"
        "    r ＝ l ＋ l\n"
        "    r ＝ d ＋ i\n",
        3, {{"ECL_10044", 1}, {"ECL_10072", 1}},
        {"不能将“逻辑型”数据转换到“双精度小数型”数据。",
         "只能将数值、文本、字节集相加。"});
}

// Q1/Q4：右源类型按声明类型显示（数值字面量折双精度）；右对象类型
// 走 10044 而不是 10072。
Status test_b100r5_q1_add_right_source() {
    return b100r5_run_check(
        "b100r5-q1-right", kR5StructPrelude,
        ".局部变量 i, 整数型\n"
        ".局部变量 l, 长整数型\n"
        ".局部变量 t, 文本型\n"
        ".局部变量 bs, 字节集\n"
        ".局部变量 v, 变体型\n"
        ".局部变量 f, 字体\n"
        ".局部变量 s, 点\n"
        ".局部变量 r, 双精度小数型\n"
        "    r ＝ i ＋ t\n"
        "    r ＝ t ＋ i\n"
        "    r ＝ t ＋ l\n"
        "    r ＝ i ＋ bs\n"
        "    r ＝ bs ＋ i\n"
        "    r ＝ 1 ＋ t\n"
        "    r ＝ i ＋ v\n"
        "    r ＝ t ＋ v\n"
        "    r ＝ bs ＋ v\n"
        "    r ＝ i ＋ f\n"
        "    r ＝ i ＋ s\n",
        3, {{"ECL_10044", 11}, {"ECL_10072", 0}},
        {"不能将“文本型”数据转换到“双精度小数型”数据。",
         "不能将“整数型”数据转换到“文本型”数据。",
         "不能将“长整数型”数据转换到“文本型”数据。",
         "不能将“字节集”数据转换到“双精度小数型”数据。",
         "不能将“整数型”数据转换到“字节集”数据。",
         "不能将“双精度小数型”数据转换到“文本型”数据。",
         "不能将“变体型”数据转换到“双精度小数型”数据。",
         "不能将“变体型”数据转换到“文本型”数据。",
         "不能将“变体型”数据转换到“字节集”数据。",
         "不能将“字体”数据转换到“双精度小数型”数据。",
         "不能将“点”数据转换到“双精度小数型”数据。"});
}

// Q4：枚举库类型（变体类型）按整数型参与 `＋`；`变体类型 ＋ "x"` 报
// 文本型→双精度，`"x" ＋ 变体类型` 报 整数型→文本型。
Status test_b100r5_q4_enum_text() {
    return b100r5_run_check(
        "b100r5-q4-enum", "",
        ".局部变量 v, 变体类型\n"
        ".局部变量 i, 整数型\n"
        ".局部变量 t, 文本型\n"
        "    t ＝ v ＋ “x”\n"
        "    t ＝ “x” ＋ v\n"
        "    i ＝ v ＋ 1\n",
        3, {{"ECL_10044", 2}},
        {"不能将“文本型”数据转换到“双精度小数型”数据。",
         "不能将“整数型”数据转换到“文本型”数据。"});
}

// Q4b：`－ × ÷ ＼ ％` 两侧都非法时优先点名右操作数；只有一侧非法时
// 仍报该侧。
Status test_b100r5_q4b_numeric_right_priority() {
    const Status both = b100r5_run_check(
        "b100r5-q4b-both", kR5StructPrelude,
        ".局部变量 i, 整数型\n"
        ".局部变量 t, 文本型\n"
        ".局部变量 s, 点\n"
        ".局部变量 lb, 逻辑型\n"
        "    i ＝ t － s\n"
        "    i ＝ lb － t\n",
        3, {{"ECL_10044", 2}},
        {"不能将“点”数据转换到“双精度小数型”数据。",
         "不能将“文本型”数据转换到“双精度小数型”数据。"},
        {"不能将“逻辑型”数据转换到“双精度小数型”数据。"});
    if (!both.ok()) return both;
    return b100r5_run_check(
        "b100r5-q4b-single", kR5StructPrelude,
        ".局部变量 i, 整数型\n"
        ".局部变量 s, 点\n"
        "    i ＝ s － 1\n"
        "    i ＝ 1 － s\n",
        3, {{"ECL_10044", 2}},
        {"不能将“点”数据转换到“双精度小数型”数据。"});
}

// Q2/T2 回归：布尔自增矩阵不因 `＋` 左派发改写而回退
// （`b ＝ b ＋ 1`/`b ＋ #一` → 10044；`b ＋ 0`/`b ＋ #零`/`b2 ＝ b ＋ 1`
// /`b ＋ t` → 10072）。
Status test_b100r5_q2_bool_self_add_regression() {
    return b100r5_run_check(
        "b100r5-q2-bool", "",
        ".局部变量 b, 逻辑型\n"
        ".局部变量 b2, 逻辑型\n"
        ".局部变量 i, 整数型\n"
        ".局部变量 t, 文本型\n"
        "    b ＝ b ＋ 1\n"
        "    b ＝ b ＋ #一\n"
        "    b ＝ b ＋ 0\n"
        "    b ＝ b ＋ #零\n"
        "    b2 ＝ b ＋ 1\n"
        "    b ＝ b ＋ t\n",
        3, {{"ECL_10044", 2}, {"ECL_10072", 4}},
        {"不能将“双精度小数型”数据转换到“逻辑型”数据。",
         "只能将数值、文本、字节集相加。"},
        {}, {{"常量.e.txt", ".版本 2\n.常量 一, \"1\"\n.常量 零, \"0\"\n"}});
}

// B101：`.e` 无 TAG 文本行（TextCode）→ AST 语句展开/窄口径绑定。
// 合法源码绑定到同名子程序；未知命令 → ECL_37；非法表达式 → ECL_14；
// 注释/空行按空语句处理；tolerant（t2e）不展开。
namespace {

ast::Program b101_text_code_program(std::string_view text) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    {
        ast::Stmt empty;
        empty.kind = ast::StmtKind::Empty;
        const ast::StmtId kids[1] = {builder.add_stmt(empty)};
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        block.kids = builder.add_stmt_children(kids);
        ast::Method method;
        method.name = builder.intern("f");
        method.tag = 0x04000001u;
        method.attr = 8u;
        method.ret_type = 0x80000301u;
        method.body = builder.add_stmt(block);
        program.methods.push_back(method);
    }
    {
        ast::Stmt text_code;
        text_code.kind = ast::StmtKind::TextCode;
        text_code.text = builder.intern(text);
        text_code.loc.line = 3;
        text_code.loc.column = 5;
        const ast::StmtId kids[1] = {builder.add_stmt(text_code)};
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        block.kids = builder.add_stmt_children(kids);
        ast::Method caller;
        caller.name = builder.intern("caller");
        caller.tag = 0x04000002u;
        caller.body = builder.add_stmt(block);
        program.methods.push_back(caller);
    }
    return program;
}

const ast::Stmt* b101_text_code_first_stmt(const ast::Program& program) {
    const ast::Method& caller = program.methods[1];
    const ast::Stmt* block = ast::stmt_at(program, caller.body);
    if (block == nullptr || block->kids.count == 0 ||
        block->kids.begin >= program.arena.stmt_children.size()) {
        return nullptr;
    }
    return ast::stmt_at(program, program.arena.stmt_children[block->kids.begin]);
}

}  // namespace

Status test_b101_text_code_expand_bind() {
    // 1) 合法源码：展开为 CallStmt 并绑定到同名子程序。
    {
        ast::Program program = b101_text_code_program("f ()");
        bind::BindOptions options;
        options.source_name = "textcode.e";
        bind::BindResult result;
        bind::TextCodeExpansion expansion;
        bind::expand_text_code_syntax(program, options, result, expansion);
        if (!result.ok() || expansion.expanded != 1 ||
            expansion.syntax_errors != 0) {
            return fail("b101_text_code: 合法行展开失败 errors=" +
                        std::to_string(result.stats.errors) +
                        " expanded=" + std::to_string(expansion.expanded));
        }
        const ast::Stmt* stmt = b101_text_code_first_stmt(program);
        if (stmt == nullptr || stmt->kind != ast::StmtKind::CallStmt) {
            return fail("b101_text_code: 合法行未替换为 CallStmt");
        }
        bind::bind_expanded_text_code(program, options, result, expansion);
        if (!result.ok()) return fail("b101_text_code: 合法行绑定报错");
        const ast::Ref* ref = ast::ref_at(program, stmt->ref);
        if (ref == nullptr || ref->bound == 0 ||
            ref->kind != ast::RefKind::Method || ref->tag != 0x04000001u) {
            return fail("b101_text_code: 合法行未绑定到子程序 f");
        }
    }
    // 2) 未知命令：ECL 错误(37) 文案。
    {
        ast::Program program = b101_text_code_program("不存在的命令 (1)");
        bind::BindOptions options;
        options.source_name = "textcode.e";
        bind::BindResult result;
        bind::TextCodeExpansion expansion;
        bind::expand_text_code_syntax(program, options, result, expansion);
        bind::bind_expanded_text_code(program, options, result, expansion);
        bool found = false;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (diagnostic.code == "ECL_37" &&
                diagnostic.message ==
                    "错误(37): 找不到指定的命令／子程序／Dll命令调用名称"
                    "“不存在的命令”。") {
                found = true;
            }
        }
        if (!found || result.ok()) {
            return fail("b101_text_code: 未知命令未报 错误(37)");
        }
    }
    // 3) 非法表达式：ECL 错误(14) 文案，语句替换为空语句。
    {
        ast::Program program =
            b101_text_code_program("标准输出 (, 1) 多余后缀");
        bind::BindOptions options;
        options.source_name = "textcode.e";
        bind::BindResult result;
        bind::TextCodeExpansion expansion;
        bind::expand_text_code_syntax(program, options, result, expansion);
        if (expansion.syntax_errors != 1 || result.stats.errors != 1 ||
            result.diagnostics.size() != 1 ||
            result.diagnostics[0].code != "ECL_14" ||
            result.diagnostics[0].message !=
                "错误(14): 存在无效的字符、名称、运算符或表达式。") {
            return fail("b101_text_code: 非法表达式未报 错误(14)");
        }
        const ast::Stmt* stmt = b101_text_code_first_stmt(program);
        if (stmt == nullptr || stmt->kind != ast::StmtKind::Empty) {
            return fail("b101_text_code: 非法行未替换为空语句");
        }
    }
    // 4) 注释/空行：ECL 忽略，不产生诊断。
    for (const std::string_view line : {std::string_view("'说明"),
                                        std::string_view("   ")}) {
        ast::Program program = b101_text_code_program(line);
        bind::BindOptions options;
        options.source_name = "textcode.e";
        bind::BindResult result;
        bind::TextCodeExpansion expansion;
        bind::expand_text_code_syntax(program, options, result, expansion);
        if (!result.ok() || result.diagnostics.size() != 0 ||
            expansion.skipped != 1) {
            return fail("b101_text_code: 注释/空行不应报错");
        }
        const ast::Stmt* stmt = b101_text_code_first_stmt(program);
        if (stmt == nullptr || stmt->kind != ast::StmtKind::Empty) {
            return fail("b101_text_code: 注释/空行未替换为空语句");
        }
    }
    // 5) tolerant（t2e/e2t）：不展开，AST 结构不变。
    {
        ast::Program program = b101_text_code_program("f ()");
        bind::BindOptions options;
        options.source_name = "textcode.e";
        options.tolerant = true;
        bind::BindResult result;
        bind::TextCodeExpansion expansion;
        bind::expand_text_code_syntax(program, options, result, expansion);
        const ast::Stmt* stmt = b101_text_code_first_stmt(program);
        if (stmt == nullptr || stmt->kind != ast::StmtKind::TextCode ||
            expansion.expanded != 0) {
            return fail("b101_text_code: tolerant 模式不应展开文本行");
        }
    }
    return {};
}

// 0x20 注释/调试文本行（真实样本 `远程求助.e` 的 `edge_解析console_json`）：
// ECL 编译通过且产物不含其文本，即不产生指令；ecxx 不展开、不报 ECL_14/30，
// 也不把整行当伪装代码。
Status test_b101_text_code_comment_0x20() {
    ast::Program program = b101_text_code_program("输出调试文本 (str)");
    const ast::Stmt* stmt = b101_text_code_first_stmt(program);
    if (stmt == nullptr) return fail("b101_text_code_0x20: 缺少语句");
    const std::uint32_t index = static_cast<std::uint32_t>(
        stmt - program.arena.stmts.data()) + 1;
    {
        ast::AstBuilder builder(program.arena);
        const std::uint8_t raw[9] = {0x6A, 0, 0, 0, 0, 0xFF, 0xFF,
                                     0x20, 0x00};
        program.arena.stmts[index - 1].kids =
            builder.add_blob(std::span<const std::uint8_t>(raw, sizeof(raw)));
    }
    if (ast::text_code_flags(program, program.arena.stmts[index - 1]) !=
        0x0020u) {
        return fail("b101_text_code_0x20: flags 读取失败");
    }
    bind::BindOptions options;
    options.source_name = "textcode.e";
    bind::BindResult result;
    bind::TextCodeExpansion expansion;
    bind::expand_text_code_syntax(program, options, result, expansion);
    if (!result.ok() || !result.diagnostics.empty() ||
        expansion.expanded != 0 || expansion.syntax_errors != 0) {
        return fail("b101_text_code_0x20: 0x20 行不应展开/报错");
    }
    bind::bind_expanded_text_code(program, options, result, expansion);
    if (!result.ok() || !result.diagnostics.empty()) {
        return fail("b101_text_code_0x20: 0x20 行不应产生绑定诊断");
    }
    if (program.arena.stmts[index - 1].kind != ast::StmtKind::TextCode) {
        return fail("b101_text_code_0x20: 原始 TextCode 应保留");
    }
    auto checked = bind::check_bound_program(program, options);
    if (!checked.ok()) return fail("b101_text_code_0x20: check 失败");
    for (const bind::BindDiagnostic& diagnostic :
         checked.value().diagnostics) {
        if (diagnostic.code == "PARSE_DISGUISED_CODE") {
            return fail("b101_text_code_0x20: 0x20 行被当作伪装代码");
        }
    }
    return {};
}

// ---------- B101：TextCode 窗口接收者预绑定（b101-textcode-window.md） ----------
// 合法控件属性/窗口属性/成员命令、限定链与非窗口程序集可见性、非法 30/34
// 单条诊断。构造最小 Program + BindOptions（0x400 WindowSet 等价映射），
// 只走 expand/bind 两入口，验证 AST 绑定结果与 ECL 名称连接口径一致。
namespace {

constexpr std::uint32_t kB101WindowSelfTag = 0x06010004u;
constexpr std::uint32_t kB101WindowObjectTag = 0x52010005u;
constexpr std::uint32_t kB101WindowAsmTag = 0x19010006u;
constexpr std::uint32_t kB101ProgramAsmTag = 0x09000001u;
constexpr std::uint32_t kB101ButtonTag = 0x16000001u;
constexpr std::uint32_t kB101ButtonType = 0x0001000Bu;
constexpr std::uint32_t kB101ListTag = 0x16000004u;
constexpr std::uint32_t kB101ListType = 0x0001000Fu;
constexpr std::uint32_t kB101EditTag = 0x16000005u;
constexpr std::uint32_t kB101EditType = 0x00010005u;
constexpr std::uint32_t kB101MenuTag = 0x26000001u;
constexpr std::uint32_t kB101MenuType = 0x00010003u;
// krnln 菜单类型（0x00010003）属性表：标题/选中/禁止/可视（0 基下标 0）。
constexpr std::uint32_t kB101MenuTitlePropertyTag = 1u;
constexpr std::uint32_t kB101CountMemberTag = 0x15010001u;
// krnln 按钮类型 0x0001000B 的 `标题` 属性：ECL OBJ 实测 `push 0xA`
// 是 MWriteProperty 的 0 基 propIdx，Member.tag 为 1 基属性号 11
// （codegen propIdx = tag - 1）。
constexpr std::uint32_t kB101ControlTitlePropertyTag = 11u;
// krnln 窗口类型 0x00010001 的 `标题`：`窗口1.标题` 的 Member.tag=9
// （t2e 绑定样本 b101-textcode-window.md §3；0 基 propIdx=8）。
constexpr std::uint32_t kB101WindowTitlePropertyTag = 9u;

// method_owner：文本行所在方法 owner（窗口程序集或普通程序集）。
ast::Program b101_window_text_code_program(std::string_view text,
                                           std::uint32_t method_owner) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    // 窗口程序集成员 `计数, 整数型`。
    {
        ast::VarDecl member;
        member.name = builder.intern("计数");
        member.tag = kB101CountMemberTag;
        member.type = 0x80000301u;
        program.vars.push_back(member);
    }
    {
        ast::Assembly window_asm;
        window_asm.name = builder.intern("窗口程序集_窗口1");
        window_asm.tag = kB101WindowAsmTag;
        window_asm.members.begin = 0;
        window_asm.members.count = 1;
        program.assemblies.push_back(window_asm);
    }
    {
        ast::Assembly program_asm;
        program_asm.name = builder.intern("程序集1");
        program_asm.tag = kB101ProgramAsmTag;
        program.assemblies.push_back(program_asm);
    }
    {
        ast::Window window;
        window.name = builder.intern("窗口1");
        window.self_tag = kB101WindowSelfTag;
        window.asm_tag = kB101WindowAsmTag;
        program.windows.push_back(window);
    }
    {
        ast::Stmt text_code;
        text_code.kind = ast::StmtKind::TextCode;
        text_code.text = builder.intern(text);
        text_code.loc.line = 3;
        text_code.loc.column = 5;
        const ast::StmtId kids[1] = {builder.add_stmt(text_code)};
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        block.kids = builder.add_stmt_children(kids);
        ast::Method method;
        method.name = builder.intern("_窗口1_创建完毕");
        method.tag = method_owner == kB101WindowAsmTag ? 0x04010002u
                                                       : 0x04010001u;
        method.owner = method_owner;
        method.body = builder.add_stmt(block);
        program.methods.push_back(method);
    }
    return program;
}

bind::BindOptions b101_window_bind_options() {
    bind::BindOptions options;
    options.source_name = "b101_window_textcode.e";
    bind::BindOptions::WindowObjectRef window;
    window.self_tag = kB101WindowSelfTag;
    window.object_tag = kB101WindowObjectTag;
    window.asm_tag = kB101WindowAsmTag;
    options.window_objects.emplace("窗口1", window);
    auto& components = options.window_components[kB101WindowAsmTag];
    components.emplace("按钮1", bind::BindOptions::WindowComponentRef{
                                    kB101ButtonTag, kB101ButtonType, false});
    components.emplace("列表框1", bind::BindOptions::WindowComponentRef{
                                     kB101ListTag, kB101ListType, false});
    components.emplace("编辑框1", bind::BindOptions::WindowComponentRef{
                                     kB101EditTag, kB101EditType, false});
    components.emplace("菜单1", bind::BindOptions::WindowComponentRef{
                                    kB101MenuTag, kB101MenuType, true});
    options.control_types.emplace(kB101ButtonTag, kB101ButtonType);
    options.control_types.emplace(kB101ListTag, kB101ListType);
    options.control_types.emplace(kB101EditTag, kB101EditType);
    options.control_types.emplace(kB101MenuTag, kB101MenuType);
    options.window_component_names[kB101WindowAsmTag] = {
        "窗口1", "按钮1", "列表框1", "编辑框1", "菜单1"};
    return options;
}

// 展开 + 绑定一行 TextCode；返回展开后的根语句（失败返回 nullptr）。
const ast::Stmt* b101_run_window_text_code(std::string_view text,
                                           std::uint32_t method_owner,
                                           ast::Program& program,
                                           bind::BindResult& result) {
    program = b101_window_text_code_program(text, method_owner);
    bind::BindOptions options = b101_window_bind_options();
    bind::TextCodeExpansion expansion;
    bind::expand_text_code_syntax(program, options, result, expansion);
    bind::bind_expanded_text_code(program, options, result, expansion);
    if (expansion.statements.size() != 1) return nullptr;
    return ast::stmt_at(program, expansion.statements.front().stmt);
}

std::string b101_diag_codes(const bind::BindResult& result) {
    std::string text;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (!text.empty()) text += ",";
        text += diagnostic.code;
    }
    return text;
}

}  // namespace

// B128/D/E：声明 krnln+eGrid、含名为 g 的 eGrid 类型局部变量的单行 TextCode
// 程序。libraries 顺序固定 [krnln, eGrid]，故 eGrid 类型码高 16 位为 0x0002。
ast::Program b128_libtype_text_code_program(std::string_view text,
                                            std::uint32_t local_type) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eGrid"));
    ast::VarDecl local;
    local.name = builder.intern("g");
    local.tag = 0x25000001u;
    local.type = local_type;
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(local);
    ast::Stmt text_code;
    text_code.kind = ast::StmtKind::TextCode;
    text_code.text = builder.intern(text);
    text_code.loc.line = 3;
    text_code.loc.column = 5;
    const ast::StmtId kids[1] = {builder.add_stmt(text_code)};
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    block.kids = builder.add_stmt_children(kids);
    ast::Method method;
    method.name = builder.intern("caller");
    method.tag = 0x04000001u;
    method.owner = 0;
    method.locals.begin = local_index;
    method.locals.count = 1;
    method.body = builder.add_stmt(block);
    program.methods.push_back(method);
    return program;
}

Status b128_run_libtype_text_code(std::string_view text,
                                  std::uint32_t local_type,
                                  ast::Program& program, bind::BindResult& result) {
    program = b128_libtype_text_code_program(text, local_type);
    bind::BindOptions options;
    options.source_name = "b128_libtype.e";
    bind::TextCodeExpansion expansion;
    bind::expand_text_code_syntax(program, options, result, expansion);
    bind::bind_expanded_text_code(program, options, result, expansion);
    return {};
}

// B128/D：非 krnln 库类型（eGrid）接收者的成员命令按该库类型命令表解析；
// 不存在的成员命令仍报 ECL_37（不得放宽）。本机缺 eGrid.fne 时跳过。
Status test_b128_library_type_member_command() {
    if (!libmeta::load_library("eGrid").ok()) return {};  // 缺 eGrid 跳过
    constexpr std::uint32_t kEGridTable = 0x00020001u;  // eGrid 高级表格
    // 1) `g.置数据` 绑定到 eGrid #9（lib=1）。
    {
        ast::Program program;
        bind::BindResult result;
        b128_run_libtype_text_code("g.置数据 (0, 0, 1, \"x\")", kEGridTable,
                                   program, result);
        bool bound = false;
        for (const ast::Ref& ref : program.arena.refs) {
            if (ref.kind == ast::RefKind::Lib && ref.lib == 1 &&
                ref.tag == 9u) {
                bound = true;
            }
        }
        if (!bound) {
            return fail("b128_libtype: eGrid 置数据 未绑定到 lib1#9");
        }
        if (!result.ok()) {
            return fail("b128_libtype: 合法 eGrid 成员命令报错 " +
                        b101_diag_codes(result));
        }
    }
    // 2) 未知成员命令仍报 ECL_37/36（不放宽）。
    {
        ast::Program program;
        bind::BindResult result;
        b128_run_libtype_text_code("g.不存在的成员 ()", kEGridTable, program,
                                   result);
        bool found = false;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if ((diagnostic.code == "ECL_37" || diagnostic.code == "ECL_36") &&
                diagnostic.name == "不存在的成员") {
                found = true;
            }
        }
        if (!found || result.ok()) {
            return fail("b128_libtype: 未知 eGrid 成员命令未报 36/37");
        }
    }
    return {};
}

// B128/E：`#表格常量.文本型` 解析为 0x23 库类型枚举常量（tag=0x00020002，
// u32c=6=元素下标+1）；未知元素仍报 ECL_37。本机缺 eGrid.fne 时跳过。
Status test_b128_library_element_constant() {
    if (!libmeta::load_library("eGrid").ok()) return {};  // 缺 eGrid 跳过
    constexpr std::uint32_t kEGridTable = 0x00020001u;
    // 1) 文本型 → TypeEnum tag=0x00020002 u32b=1(类型下标) u32c=6。
    {
        ast::Program program;
        bind::BindResult result;
        b128_run_libtype_text_code("标准输出 (, #表格常量.文本型)",
                                   kEGridTable, program, result);
        bool found = false;
        for (const ast::Expr& expr : program.arena.exprs) {
            if (expr.kind != ast::ExprKind::Literal ||
                expr.lit_kind !=
                    static_cast<std::uint8_t>(ast::LitKind::TypeEnum)) {
                continue;
            }
            const ast::Ref* ref = ast::ref_at(program, expr.ref);
            if (ref != nullptr && ref->kind == ast::RefKind::TypeEnum &&
                ref->tag == 0x00020002u && ref->lib == 1u &&
                expr.u32b == 1u && expr.u32c == 6u) {
                found = true;
            }
        }
        if (!found) {
            return fail("b128_element: #表格常量.文本型 未解析为 TypeEnum");
        }
        if (!result.ok()) {
            return fail("b128_element: 合法元素常量报错 " +
                        b101_diag_codes(result));
        }
    }
    // 2) 未知元素仍报 ECL_37（不放宽）。
    {
        ast::Program program;
        bind::BindResult result;
        b128_run_libtype_text_code("标准输出 (, #表格常量.不存在的元素)",
                                   kEGridTable, program, result);
        bool found = false;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (diagnostic.code == "ECL_37" &&
                diagnostic.name == "表格常量.不存在的元素") {
                found = true;
            }
        }
        if (!found || result.ok()) {
            return fail("b128_element: 未知元素常量未报 37");
        }
    }
    return {};
}

Status test_b101_textcode_window_control_property() {
    ast::Program program;
    bind::BindResult result;
    const ast::Stmt* stmt = b101_run_window_text_code(
        "按钮1.标题 ＝ “x”", kB101WindowAsmTag, program, result);
    if (stmt == nullptr || stmt->kind != ast::StmtKind::Assign) {
        return fail("b101_window_prop: 未展开为 Assign");
    }
    if (!result.ok()) {
        return fail("b101_window_prop: 合法控件属性写报错 codes=" +
                    b101_diag_codes(result));
    }
    const ast::Expr* lhs = ast::expr_at(program, stmt->expr_a);
    if (lhs == nullptr || lhs->kind != ast::ExprKind::Member) {
        return fail("b101_window_prop: 左值不是 Member");
    }
    const ast::Expr* base = ast::expr_at(program, lhs->expr_a);
    const ast::Ref* base_ref =
        base != nullptr ? ast::ref_at(program, base->ref) : nullptr;
    const ast::Ref* member = ast::ref_at(program, lhs->ref);
    if (base_ref == nullptr || base_ref->bound == 0 ||
        base_ref->kind != ast::RefKind::Variable ||
        base_ref->tag != kB101ButtonTag) {
        return fail("b101_window_prop: 控件接收者未绑定 0x16000001");
    }
    if (member == nullptr || member->bound == 0 ||
        member->kind != ast::RefKind::Member ||
        member->tag != kB101ControlTitlePropertyTag) {
        return fail("b101_window_prop: `标题` 未绑定 1 基属性号 11，实际 tag=" +
                    std::to_string(member == nullptr ? 0 : member->tag) +
                    " bound=" +
                    std::to_string(member == nullptr ? 0 : member->bound));
    }
    if (lhs->u32a != kB101ButtonType) {
        return fail("b101_window_prop: 成员接收者类型码不是 0x0001000B");
    }
    return {};
}

Status test_b101_textcode_window_window_property() {
    ast::Program program;
    bind::BindResult result;
    const ast::Stmt* stmt = b101_run_window_text_code(
        "窗口1.标题 ＝ “x”", kB101WindowAsmTag, program, result);
    if (stmt == nullptr || stmt->kind != ast::StmtKind::Assign) {
        return fail("b101_window_winprop: 未展开为 Assign");
    }
    if (!result.ok()) {
        return fail("b101_window_winprop: 合法窗口属性写报错 codes=" +
                    b101_diag_codes(result));
    }
    const ast::Expr* lhs = ast::expr_at(program, stmt->expr_a);
    if (lhs == nullptr || lhs->kind != ast::ExprKind::Member) {
        return fail("b101_window_winprop: 左值不是 Member");
    }
    const ast::Expr* base = ast::expr_at(program, lhs->expr_a);
    const ast::Ref* base_ref =
        base != nullptr ? ast::ref_at(program, base->ref) : nullptr;
    const ast::Ref* member = ast::ref_at(program, lhs->ref);
    if (base_ref == nullptr || base_ref->bound == 0 ||
        base_ref->kind != ast::RefKind::Window ||
        base_ref->tag != kB101WindowSelfTag) {
        return fail("b101_window_winprop: 窗口对象未绑 self_tag");
    }
    if (member == nullptr || member->bound == 0 ||
        member->tag != kB101WindowTitlePropertyTag) {
        return fail("b101_window_winprop: `标题` 未绑 1 基属性号 9，实际 tag=" +
                    std::to_string(member == nullptr ? 0 : member->tag) +
                    " bound=" +
                    std::to_string(member == nullptr ? 0 : member->bound));
    }
    if (lhs->u32a != kB101WindowObjectTag) {
        return fail("b101_window_winprop: Member.u32a 不是窗口对象 TAG");
    }
    return {};
}

Status test_b101_textcode_window_member_command_and_chain() {
    // 控件成员命令：接收者绑控件 TAG，命令按控件类型命令表绑定。
    {
        ast::Program program;
        bind::BindResult result;
        const ast::Stmt* stmt = b101_run_window_text_code(
            "列表框1.加入项目 (“A”, )", kB101WindowAsmTag, program, result);
        if (stmt == nullptr || stmt->kind != ast::StmtKind::CallStmt) {
            return fail("b101_window_call: 未展开为 CallStmt");
        }
        if (!result.ok()) {
            return fail("b101_window_call: 合法成员命令报错 codes=" +
                        b101_diag_codes(result));
        }
        const ast::Ref* callee = ast::ref_at(program, stmt->ref);
        const ast::Expr* receiver = ast::expr_at(program, stmt->expr_a);
        const ast::Ref* receiver_ref =
            receiver != nullptr ? ast::ref_at(program, receiver->ref) : nullptr;
        if (callee == nullptr || callee->bound == 0 ||
            (callee->kind != ast::RefKind::Core &&
             callee->kind != ast::RefKind::Lib)) {
            return fail("b101_window_call: 成员命令未绑定");
        }
        if (receiver_ref == nullptr || receiver_ref->bound == 0 ||
            receiver_ref->tag != kB101ListTag) {
            return fail("b101_window_call: 接收者未绑列表框 TAG");
        }
    }
    // `窗口1.按钮1.标题`：内层扁平化为控件 RefExpr。
    {
        ast::Program program;
        bind::BindResult result;
        const ast::Stmt* stmt = b101_run_window_text_code(
            "窗口1.按钮1.标题 ＝ “x”", kB101WindowAsmTag, program, result);
        if (stmt == nullptr || stmt->kind != ast::StmtKind::Assign) {
            return fail("b101_window_chain: 未展开为 Assign");
        }
        if (!result.ok()) {
            return fail("b101_window_chain: 合法限定链报错 codes=" +
                        b101_diag_codes(result));
        }
        const ast::Expr* lhs = ast::expr_at(program, stmt->expr_a);
        const ast::Expr* base =
            lhs != nullptr ? ast::expr_at(program, lhs->expr_a) : nullptr;
        const ast::Ref* base_ref =
            base != nullptr ? ast::ref_at(program, base->ref) : nullptr;
        const ast::Ref* member =
            lhs != nullptr ? ast::ref_at(program, lhs->ref) : nullptr;
        if (base == nullptr || base->kind != ast::ExprKind::RefExpr ||
            base_ref == nullptr || base_ref->bound == 0 ||
            base_ref->tag != kB101ButtonTag) {
            return fail("b101_window_chain: 内层未扁平化为控件 RefExpr");
        }
        if (member == nullptr || member->bound == 0 ||
            member->tag != kB101ControlTitlePropertyTag) {
            return fail("b101_window_chain: 属性未绑定");
        }
    }
    // `窗口1.计数`：窗口程序集成员归一化为直接变量引用（codegen ABI）。
    {
        ast::Program program;
        bind::BindResult result;
        const ast::Stmt* stmt = b101_run_window_text_code(
            "窗口1.计数 ＝ 5", kB101WindowAsmTag, program, result);
        if (stmt == nullptr || stmt->kind != ast::StmtKind::Assign) {
            return fail("b101_window_member: 未展开为 Assign");
        }
        if (!result.ok()) {
            return fail("b101_window_member: 合法程序集成员报错 codes=" +
                        b101_diag_codes(result));
        }
        const ast::Expr* lhs = ast::expr_at(program, stmt->expr_a);
        const ast::Ref* ref =
            lhs != nullptr ? ast::ref_at(program, lhs->ref) : nullptr;
        if (lhs == nullptr || lhs->kind != ast::ExprKind::RefExpr ||
            ref == nullptr || ref->bound == 0 ||
            ref->kind != ast::RefKind::Variable ||
            ref->tag != kB101CountMemberTag) {
            return fail("b101_window_member: 未归一化为直接变量引用");
        }
    }
    return {};
}

Status test_b101_textcode_window_diagnostics() {
    // 按钮2.标题：ECL 只报一条 错误(30)。
    {
        ast::Program program;
        bind::BindResult result;
        b101_run_window_text_code("按钮2.标题 ＝ “x”", kB101WindowAsmTag,
                                  program, result);
        if (result.diagnostics.size() != 1 ||
            result.diagnostics[0].code != "ECL_30" ||
            result.diagnostics[0].message !=
                "错误(30): 找不到指定的变量名称“按钮2”。") {
            return fail("b101_window_diag: 按钮2.标题 期望单条 ECL_30，实际 " +
                        b101_diag_codes(result));
        }
    }
    // 按钮1.不存在的属性：ECL 只报一条 错误(34)。
    {
        ast::Program program;
        bind::BindResult result;
        b101_run_window_text_code("按钮1.不存在的属性 ＝ “x”",
                                  kB101WindowAsmTag, program, result);
        if (result.diagnostics.size() != 1 ||
            result.diagnostics[0].code != "ECL_34" ||
            result.diagnostics[0].message !=
                "错误(34): 找不到指定的对象成员名称“不存在的属性”。") {
            return fail(
                "b101_window_diag: 按钮1.不存在的属性 期望单条 ECL_34，实际 " +
                b101_diag_codes(result));
        }
    }
    // 窗口1.按钮2.标题：ECL 只报一条 错误(34)。
    {
        ast::Program program;
        bind::BindResult result;
        b101_run_window_text_code("窗口1.按钮2.标题 ＝ “x”",
                                  kB101WindowAsmTag, program, result);
        if (result.diagnostics.size() != 1 ||
            result.diagnostics[0].code != "ECL_34" ||
            result.diagnostics[0].name != "按钮2") {
            return fail(
                "b101_window_diag: 窗口1.按钮2.标题 期望单条 ECL_34，实际 " +
                b101_diag_codes(result));
        }
    }
    // 非窗口程序集：裸控件 错误(30)；窗口对象名工程级可见（0 诊断）。
    {
        ast::Program program;
        bind::BindResult result;
        b101_run_window_text_code("按钮1.标题 ＝ “x”", kB101ProgramAsmTag,
                                  program, result);
        if (result.diagnostics.size() != 1 ||
            result.diagnostics[0].code != "ECL_30" ||
            result.diagnostics[0].name != "按钮1") {
            return fail("b101_window_diag: 非窗口程序集裸控件 期望单条 "
                        "ECL_30，实际 " +
                        b101_diag_codes(result));
        }
    }
    for (const std::string_view line : {
             std::string_view("窗口1.标题 ＝ “x”"),
             std::string_view("窗口1.按钮1.标题 ＝ “x”")}) {
        ast::Program program;
        bind::BindResult result;
        b101_run_window_text_code(line, kB101ProgramAsmTag, program, result);
        if (result.diagnostics.size() != 0) {
            return fail("b101_window_diag: 非窗口程序集窗口限定链应 0 诊断，"
                        "实际 " +
                        b101_diag_codes(result));
        }
    }
    return {};
}

// ---------- B101：诊断 message 与 ECL 原文逐字一致（前缀/句号） ----------
namespace {

const bind::BindDiagnostic* b101_find_diag(const bind::BindResult& result,
                                           std::string_view code) {
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == code) return &diagnostic;
    }
    return nullptr;
}

std::string b101_diag_source(std::string_view body) {
    return ".版本 2\n"
           ".支持库 krnln\n"
           ".程序集 程序集1\n"
           ".子程序 _启动子程序, 整数型\n"
           ".局部变量 i, 整数型\n"
           ".局部变量 by, 字节型\n"
           ".局部变量 l, 长整数型\n"
           ".局部变量 lb, 逻辑型\n"
           ".局部变量 lb2, 逻辑型\n"
           ".局部变量 t, 文本型\n"
           ".局部变量 b, 字节集\n"
           ".局部变量 r, 逻辑型\n"
           ".局部变量 a, 整数型, , \"3\"\n" +
           std::string(body) +
           "    返回 (0)\n";
}

}  // namespace

// ECL 每行诊断都带 `错误(N): ` 前缀与句号；`check --json` 的 message 字段
// 必须与 ECL 整行逐字一致（b101-diag-text-parity §7.4）。
Status test_b101_diag_message_prefix_parity() {
    std::string directory;
    if (auto status = w10b_make_project(
            {{"配置.config.json",
              "{\"程序类型\":1,\"名称\":\"b101msg\",\"支持库\":[\"krnln\"],"
              "\"模块\":[]}\n"},
             {"代码/程序集1.static.e.txt",
              b101_diag_source("    i ＝ \"x\"\n"
                               "    a ＝ {t}\n"
                               "    lb2 ＝ (lb ＋ lb)\n"
                               "    r ＝ (b ＜ b)\n"
                               "    r ＝ ({1} ＜ {2})\n"
                               "    交换变量 (i, by)\n"
                               "    强制交换变量 (i, l)\n"
                               "    i ＝ i\n")},
             {"全局变量.e.txt", ".版本 2\n\n"}},
            directory);
        !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    remove_directory_tree(directory);
    const std::pair<std::string_view, std::string> expected[] = {
        {"ECL_10044",
         "错误(10044): 不能将“文本型”数据转换到“整数型”数据。"},
        {"ECL_10040", "错误(10040): 未定义错误。"},
        {"ECL_10072", "错误(10072): 只能将数值、文本、字节集相加。"},
        {"ECL_10077",
         "错误(10077): 字节集只能使用“等于”或“不等于”命令进行比较。"},
        {"ECL_10082",
         "错误(10082): 数组常数之间只能使用“等于”或“不等于”命令进行"
         "比较。"},
        {"ECL_10157",
         "错误(10157): \"交换变量\"命令的两个变量参数的数据类型必须"
         "完全一致。"},
        {"ECL_10159",
         "错误(10159): \"交换变量\"命令的两个变量参数的数据尺寸不一致。"},
        {"ECL_10092", "错误(10092): 不能将变量自身赋值给自身。"},
    };
    for (const auto& [code, message] : expected) {
        const bind::BindDiagnostic* found = b101_find_diag(result, code);
        if (found == nullptr) {
            return fail("b101_diag_message: 缺少 " + std::string(code));
        }
        if (found->message != message) {
            return fail("b101_diag_message: " + std::string(code) +
                        " message=" + found->message);
        }
    }
    return {};
}

// 10019 的 message 明确列出「类型名.成员名 维长 0」与修复提示
// （2026-12-02 用户要求；不再只保留 ECL 原文）。
Status test_b101_10019_message_context() {
    std::string directory;
    if (auto status = w10b_make_project(
            {{"配置.config.json",
              "{\"程序类型\":1,\"名称\":\"b101_10019\",\"支持库\":[\"krnln\"],"
              "\"模块\":[]}\n"},
             {"代码/程序集1.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".数据类型 坏类型\n"
              ".成员 成员数组, 整数型, , \"0\"\n"
              ".程序集 程序集1\n"
              ".子程序 _启动子程序, 整数型\n"
              "    返回 (0)\n"},
             {"全局变量.e.txt", ".版本 2\n\n"}},
            directory);
        !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    remove_directory_tree(directory);
    bind::check_type_member_arrays(project.program, result);
    const bind::BindDiagnostic* found = b101_find_diag(result, "ECL_10019");
    if (found == nullptr) {
        return fail("b101_10019: 缺少 ECL_10019");
    }
    const std::string expected =
        "错误(10019): 坏类型.成员数组 维长 0：自定义数据类型成员数组必须"
        "指定 ≥1 的维长。";
    if (found->message != expected) {
        return fail("b101_10019: message=" + found->message);
    }
    if (found->reason != "坏类型") {
        return fail("b101_10019: reason=" + found->reason);
    }
    return {};
}

// 常数集文本行词法/上下文分类（B101 S2，tmp/b101-static-probe §3）：
//   - “数字 + 非法 ASCII 后缀”与**未定义裸标识符**元素 → ECL 42；
//   - 已声明变量/表达式元素保持 10040（不是 42）；
//   - `{1.5e3}`/`{1,}` 不是 42。
Status test_b101_text_code_array_constant_42() {
    const auto expand_text = [](std::string_view text, bind::BindResult& result) {
        ast::Program program = b101_text_code_program(text);
        bind::BindOptions options;
        options.source_name = "textcode.e";
        bind::TextCodeExpansion expansion;
        bind::expand_text_code_syntax(program, options, result, expansion);
    };
    for (const std::string_view line :
         {std::string_view("a ＝ {1.5f}"),
          std::string_view("a ＝ {1.5e3f}"),
          std::string_view("a ＝ {\"a\", 1.5f}"),
          std::string_view("a ＝ {1} ＋ {1.5f}"),
          std::string_view("a ＝ {abc}"),
          std::string_view("a ＝ {\"a\",abc}"),
          std::string_view("a ＝ {1} ＋ {abc}"),
          std::string_view("a ＝ {abc} ＋ {1}")}) {
        bind::BindResult result;
        expand_text(line, result);
        const bind::BindDiagnostic* found = b101_find_diag(result, "ECL_42");
        if (found == nullptr ||
            found->message != "错误(42): 常数集定义串格式错误。") {
            return fail("b101_text_code_42: " + std::string(line) +
                        " 未报 ECL_42");
        }
    }
    for (const std::string_view line :
         {std::string_view("a ＝ {1.5e3}"), std::string_view("a ＝ {1,}")}) {
        bind::BindResult result;
        expand_text(line, result);
        if (b101_find_diag(result, "ECL_42") != nullptr) {
            return fail("b101_text_code_42: " + std::string(line) +
                        " 不应报 ECL_42");
        }
    }
    // 通用型目标的 `{1.5.5}` → ECL 10051（整数数组目标 ECL 接受，不在
    // 本轮窄口径；见 backlog B101-D6）。
    {
        ast::Program program = b101_text_code_program("a ＝ {1.5.5}");
        // 声明 `a, 通用型`：b101_text_code_program 的方法无局部，手工追加。
        ast::AstBuilder builder(program.arena);
        ast::VarDecl local;
        local.name = builder.intern("a");
        local.tag = 0x25550001u;
        local.type = 0x80000000u;
        program.vars.push_back(local);
        program.methods[1].locals = ast::Range{
            static_cast<std::uint32_t>(program.vars.size() - 1), 1};
        bind::BindOptions options;
        options.source_name = "textcode.e";
        bind::BindResult result;
        bind::TextCodeExpansion expansion;
        bind::expand_text_code_syntax(program, options, result, expansion);
        const bind::BindDiagnostic* found =
            b101_find_diag(result, "ECL_10051");
        if (found == nullptr ||
            found->message.find("“赋值”库命令的参数") == std::string::npos) {
            return fail("b101_text_code_42: `{1.5.5}` 通用型目标未报 10051");
        }
    }
    return {};
}

// 程序类型 1000 的公开方法体是 ECL 模块编译根：数组命令错误 → check rc=1、
// ec rc=3 不写 `.ec`、exe rc=3 且给出 bind 诊断（b101-diag-text-parity §7.5）。
Status test_b101_module_project_check_roots() {
    const std::string source =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 取数, , 公开\n"
        ".参数 a, 通用型\n"
        "    加入成员 (a, 1)\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n";
    std::string directory;
    if (auto status = w10b_make_project(
            {{"配置.config.json",
              "{\"程序类型\":1000,\"名称\":\"b101mod\","
              "\"支持库\":[\"krnln\"],\"模块\":[]}\n"},
             {"代码/程序集1.static.e.txt", source},
             {"全局变量.e.txt", ".版本 2\n\n"}},
            directory);
        !status.ok()) {
        return status;
    }
    const CliResult check = run_cli({"check", directory});
    const std::string out = check.out + check.err;
    const std::string ec_path = common::path_join(directory, "out.ec");
    const CliResult ec = run_cli({"ec", directory, ec_path});
    const bool ec_written = common::path_exists(ec_path);
    const std::string e_path = directory + ".e";
    const CliResult t2e = run_cli({"t2e", directory, e_path});
    const std::string exe_path = common::path_join(directory, "out.exe");
    CliResult exe;
    if (t2e.code == 0) {
        exe = run_cli({"exe", "--quiet", e_path, exe_path});
    }
    const std::string exe_out = exe.out + exe.err;
    const bool exe_written = common::path_exists(exe_path);
    remove_directory_tree(directory);
    if (check.code != 1 || out.find("ECL_10050") == std::string::npos) {
        return fail("b101_module_roots: check rc=" +
                    std::to_string(check.code) + " out=" + out);
    }
    if (ec.code != 3 || ec_written) {
        return fail("b101_module_roots: ec rc=" + std::to_string(ec.code) +
                    " written=" + (ec_written ? "1" : "0"));
    }
    if (t2e.code != 0) {
        return fail("b101_module_roots: t2e rc=" + std::to_string(t2e.code));
    }
    if (exe.code != 3 || exe_written ||
        exe_out.find("ECL_10050") == std::string::npos ||
        exe_out.find("codegen:") != std::string::npos) {
        return fail("b101_module_roots: exe rc=" +
                    std::to_string(exe.code) + " out=" + exe_out);
    }
    return {};
}

// `lb ＝ (lb ＋ "x")` / `lb ＝ ("x" ＋ lb)`：赋值目标是同一逻辑变量且另一
// 操作数是文本字面量 → ECL 10044 文本型→逻辑型（b101-parity10 lb1/lb5）。
// 不同逻辑变量（lb2）仍是 10072。
Status test_b101_bool_self_text_add() {
    const auto check_body = [](std::string_view body, std::string& code,
                               std::string& message) -> Status {
        std::string directory;
        if (auto status = w10b_make_project(
                {{"配置.config.json",
                  "{\"程序类型\":1,\"名称\":\"b101lb\",\"支持库\":[\"krnln\"],"
                  "\"模块\":[]}\n"},
                 {"代码/程序集1.static.e.txt",
                  std::string(".版本 2\n.支持库 krnln\n.程序集 程序集1\n"
                              ".子程序 _启动子程序, 整数型\n"
                              ".局部变量 lb, 逻辑型\n"
                              ".局部变量 lb2, 逻辑型\n") +
                      std::string(body) + "    返回 (0)\n"},
                 {"全局变量.e.txt", ".版本 2\n\n"}},
                directory);
            !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        double bind_ms = 0.0;
        if (auto status =
                w10b_parse_and_bind(directory, project, result, bind_ms);
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
        remove_directory_tree(directory);
        if (result.diagnostics.empty()) {
            return fail("b101_bool_self_text: 无诊断 body=" +
                        std::string(body));
        }
        code = result.diagnostics.front().code;
        message = result.diagnostics.front().message;
        return {};
    };
    std::string code;
    std::string message;
    if (auto status = check_body("    lb ＝ (lb ＋ \"x\")\n", code, message);
        !status.ok()) {
        return status;
    }
    if (code != "ECL_10044" ||
        message != "错误(10044): 不能将“文本型”数据转换到“逻辑型”数据。") {
        return fail("b101_bool_self_text: lb1 code=" + code +
                    " message=" + message);
    }
    if (auto status = check_body("    lb ＝ (\"x\" ＋ lb)\n", code, message);
        !status.ok()) {
        return status;
    }
    if (code != "ECL_10044" ||
        message != "错误(10044): 不能将“文本型”数据转换到“逻辑型”数据。") {
        return fail("b101_bool_self_text: lb5 code=" + code +
                    " message=" + message);
    }
    if (auto status = check_body("    lb2 ＝ (lb ＋ \"x\")\n", code, message);
        !status.ok()) {
        return status;
    }
    if (code != "ECL_10072" ||
        message != "错误(10072): 只能将数值、文本、字节集相加。") {
        return fail("b101_bool_self_text: lb2 code=" + code +
                    " message=" + message);
    }
    // B101 S3/D7：n 元链。赋值目标变量本身出现在 RHS 文本链中 → ECL
    // 优先按整条 RHS 的文本类型报 10044 文本型→逻辑型（无论目标在链首/
    // 链中）；目标换成另一逻辑变量 lb2 时恢复逐对规则（负例）。
    for (const std::string_view body :
         {std::string_view("    lb ＝ (lb ＋ \"x\" ＋ \"y\")\n"),
          std::string_view("    lb ＝ (\"x\" ＋ lb ＋ \"y\")\n")}) {
        if (auto status = check_body(body, code, message); !status.ok()) {
            return status;
        }
        if (code != "ECL_10044" ||
            message !=
                "错误(10044): 不能将“文本型”数据转换到“逻辑型”数据。") {
            return fail("b101_bool_self_text: chain " + std::string(body) +
                        " code=" + code + " message=" + message);
        }
    }
    if (auto status =
            check_body("    lb2 ＝ (lb ＋ \"x\" ＋ \"y\")\n", code, message);
        !status.ok()) {
        return status;
    }
    if (code != "ECL_10072" ||
        message != "错误(10072): 只能将数值、文本、字节集相加。") {
        return fail("b101_bool_self_text: lb2 chain code=" + code +
                    " message=" + message);
    }
    if (auto status =
            check_body("    lb2 ＝ (\"x\" ＋ lb ＋ \"y\")\n", code, message);
        !status.ok()) {
        return status;
    }
    if (code != "ECL_10044" ||
        message != "错误(10044): 不能将“逻辑型”数据转换到“文本型”数据。") {
        return fail("b101_bool_self_text: lb2 chain2 code=" + code +
                    " message=" + message);
    }
    return {};
}

// ---------- B101 S1/S5/S6：模块公开根 10044、控件属性类型、菜单 ----------
namespace {

// 文本行展开 + 绑定 + 全量 check（CallChecker + 返回值检查）。方法改名为
// `_启动子程序` 使其成为可达根，等价“文本行位于 ECL 编译根方法体”。
bind::BindResult b101_window_text_full_check(std::string_view text) {
    ast::Program program =
        b101_window_text_code_program(text, kB101WindowAsmTag);
    {
        ast::AstBuilder builder(program.arena);
        program.methods[0].name = builder.intern("_启动子程序");
    }
    bind::BindOptions options = b101_window_bind_options();
    bind::BindResult binder_result;
    bind::TextCodeExpansion expansion;
    bind::expand_text_code_syntax(program, options, binder_result, expansion);
    bind::bind_expanded_text_code(program, options, binder_result, expansion);
    auto checked = bind::check_bound_program(program, options);
    if (!checked.ok()) return binder_result;
    bind::BindResult merged = checked.take();
    for (bind::BindDiagnostic& diagnostic : binder_result.diagnostics) {
        if (diagnostic.severity == bind::Severity::Error) {
            ++merged.stats.errors;
        } else {
            ++merged.stats.warnings;
        }
        merged.diagnostics.push_back(std::move(diagnostic));
    }
    return merged;
}

}  // namespace

// B101 S5：控件属性赋值参与 10044 类型检查（编辑框.内容 / 按钮.标题 是
// UD_TEXT）；S6：菜单属性按 krnln 菜单类型属性表绑定（ECL 接受），未知
// 成员命令 → 错误(36)；S5：成员命令参数不足/过多 → 10048（首个省略必填
// 参数名）/ 39。
Status test_b101_textcode_control_menu_errors() {
    for (const std::string_view line :
         {std::string_view("编辑框1.内容 ＝ 1"),
          std::string_view("按钮1.标题 ＝ 1")}) {
        const bind::BindResult result = b101_window_text_full_check(line);
        const bind::BindDiagnostic* found =
            b101_find_diag(result, "ECL_10044");
        if (found == nullptr ||
            found->message !=
                "错误(10044): 不能将“整数型”数据转换到“文本型”数据。") {
            return fail("b101_tcw_type: " + std::string(line) +
                        " code=" +
                        (found == nullptr ? std::string("<none>")
                                          : found->code) +
                        " message=" +
                        (found == nullptr ? std::string() : found->message));
        }
    }
    // 菜单属性读写与 `窗口1.菜单1.标题`：ECL 接受（0 诊断）。
    for (const std::string_view line :
         {std::string_view("菜单1.标题 ＝ “x”"),
          std::string_view("窗口1.菜单1.标题 ＝ “x”"),
          std::string_view("菜单1.选中 ＝ 真")}) {
        const bind::BindResult result = b101_window_text_full_check(line);
        if (result.stats.errors != 0 || !result.diagnostics.empty()) {
            return fail("b101_tcw_menu: " + std::string(line) +
                        " 应 0 诊断，实际 " + b101_diag_codes(result));
        }
    }
    // 菜单成员命令未找到：ECL 错误(36)。
    {
        const bind::BindResult result =
            b101_window_text_full_check("菜单1.加入项目 (“A”)");
        const bind::BindDiagnostic* found = b101_find_diag(result, "ECL_36");
        if (found == nullptr ||
            found->message !=
                "错误(36): 找不到指定的对象成员命令名称“加入项目”。") {
            return fail("b101_tcw_menu: 成员命令期望 36，实际 " +
                        b101_diag_codes(result));
        }
    }
    // 成员命令参数不足：首个被省略的必填参数名“欲加入项目的文本”。
    {
        const bind::BindResult result =
            b101_window_text_full_check("列表框1.加入项目 ()");
        const bind::BindDiagnostic* found =
            b101_find_diag(result, "ECL_10048");
        if (found == nullptr ||
            found->message !=
                "“加入项目”库命令的参数“欲加入项目的文本”不能接受空数据。") {
            return fail("b101_tcw_args: 空参期望 10048/欲加入项目的文本，实际 " +
                        (found == nullptr ? b101_diag_codes(result)
                                          : found->message));
        }
    }
    // 成员命令参数过多：ECL 1.2.5.7 实测（真实窗口列表框/第三方成员命令）
    // 统一报 10045，与普通库命令相同（旧 ECL_39 口径已证伪）。
    {
        const bind::BindResult result =
            b101_window_text_full_check("列表框1.加入项目 (“a”, 1, 2)");
        const bind::BindDiagnostic* found =
            b101_find_diag(result, "ECL_10045");
        if (found == nullptr ||
            found->message !=
                "错误(10045): 调用库命令“加入项目”时传递了过多的参数。") {
            return fail("b101_tcw_args: 多参期望 10045，实际 " +
                        b101_diag_codes(result));
        }
    }
    return {};
}

// B101 S1：程序类型 1000 的公开方法体 10044 在 ECL `make -p` 下致命；
// 私有未调用方法不检查。check rc=1、ec rc=3 不写、t2e rc=0、exe rc=3。
Status test_b101_module_public_10044_fatal() {
    const auto make = [](std::string_view method_decl,
                         std::string& directory) -> Status {
        return w10b_make_project(
            {{"配置.config.json",
              "{\"程序类型\":1000,\"名称\":\"b101m10044\","
              "\"支持库\":[\"krnln\"],\"模块\":[]}\n"},
             {"代码/程序集1.static.e.txt",
              std::string(".版本 2\n.支持库 krnln\n.程序集 程序集1\n") +
                  std::string(method_decl) +
                  ".子程序 _启动子程序, 整数型\n    返回 (0)\n"},
             {"全局变量.e.txt", ".版本 2\n\n"}},
            directory);
    };
    // 公开方法（无调用者）：10044 致命。
    {
        std::string directory;
        if (auto status = make(
                ".子程序 取数, 整数型, 公开\n"
                ".局部变量 i, 整数型\n"
                "    i ＝ \"x\"\n",
                directory);
            !status.ok()) {
            return status;
        }
        const CliResult check = run_cli({"check", directory});
        const std::string out = check.out + check.err;
        const std::string ec_path =
            common::path_join(directory, "out.ec");
        const CliResult ec = run_cli({"ec", directory, ec_path});
        const bool ec_written = common::path_exists(ec_path);
        const std::string e_path = directory + ".e";
        const CliResult t2e = run_cli({"t2e", directory, e_path});
        const std::string exe_path =
            common::path_join(directory, "out.exe");
        CliResult exe;
        if (t2e.code == 0) {
            exe = run_cli({"exe", "--quiet", e_path, exe_path});
        }
        const std::string exe_out = exe.out + exe.err;
        const bool exe_written = common::path_exists(exe_path);
        remove_directory_tree(directory);
        if (check.code != 1 ||
            out.find("ECL_10044") == std::string::npos ||
            out.find("不能将“文本型”数据转换到“整数型”数据。") ==
                std::string::npos) {
            return fail("b101_module_10044: check rc=" +
                        std::to_string(check.code) + " out=" + out);
        }
        if (ec.code != 3 || ec_written) {
            return fail("b101_module_10044: ec rc=" +
                        std::to_string(ec.code) + " written=" +
                        (ec_written ? "1" : "0"));
        }
        if (t2e.code != 0) {
            return fail("b101_module_10044: t2e rc=" +
                        std::to_string(t2e.code));
        }
        if (exe.code != 3 || exe_written ||
            exe_out.find("ECL_10044") == std::string::npos) {
            return fail("b101_module_10044: exe rc=" +
                        std::to_string(exe.code) + " out=" + exe_out);
        }
    }
    // 私有未调用方法：ECL 不检查 → check rc=0、ec rc=0 写出。
    {
        std::string directory;
        if (auto status = make(
                ".子程序 取数, 整数型\n"
                ".局部变量 i, 整数型\n"
                "    i ＝ \"x\"\n",
                directory);
            !status.ok()) {
            return status;
        }
        const CliResult check = run_cli({"check", directory});
        const std::string ec_path =
            common::path_join(directory, "out.ec");
        const CliResult ec = run_cli({"ec", directory, ec_path});
        const bool ec_written = common::path_exists(ec_path);
        remove_directory_tree(directory);
        if (check.code != 0 ||
            (check.out + check.err).find("ECL_10044") != std::string::npos) {
            return fail("b101_module_10044: 私有方法 check rc=" +
                        std::to_string(check.code) + " out=" + check.out);
        }
        if (ec.code != 0 || !ec_written) {
            return fail("b101_module_10044: 私有方法 ec rc=" +
                        std::to_string(ec.code) + " written=" +
                        (ec_written ? "1" : "0"));
        }
    }
    // 公开方法调用的**私有**方法也在 ECL 模块编译的调用树内 → 10044 致命。
    {
        std::string directory;
        if (auto status = make(
                ".子程序 取数, 整数型, 公开\n"
                "    辅助 ()\n"
                "    返回 (0)\n"
                ".子程序 辅助\n"
                ".局部变量 i, 整数型\n"
                "    i ＝ \"x\"\n",
                directory);
            !status.ok()) {
            return status;
        }
        const CliResult check = run_cli({"check", directory});
        const std::string out = check.out + check.err;
        const std::string ec_path =
            common::path_join(directory, "out.ec");
        const CliResult ec = run_cli({"ec", directory, ec_path});
        const bool ec_written = common::path_exists(ec_path);
        remove_directory_tree(directory);
        if (check.code != 1 || out.find("ECL_10044") == std::string::npos) {
            return fail("b101_module_10044: 调用树 check rc=" +
                        std::to_string(check.code) + " out=" + out);
        }
        if (ec.code != 3 || ec_written) {
            return fail("b101_module_10044: 调用树 ec rc=" +
                        std::to_string(ec.code) + " written=" +
                        (ec_written ? "1" : "0"));
        }
    }
    return {};
}

// B103（用户决策 2026-11-21）：同名一律编译报错。以下 5 条覆盖
// 控件名 vs 局部变量（check + exe 绑定路径）、窗口属性 vs 程序集成员、
// 同窗口控件重名 + 窗口名重名、txt/.e 两通路、无冲突正例。
namespace {

bind::BindOptions::WindowComponentGroup b103_group(
    std::string window_name, std::uint32_t asm_tag,
    std::vector<std::string> components) {
    bind::BindOptions::WindowComponentGroup group;
    group.window_name = std::move(window_name);
    group.asm_tag = asm_tag;
    for (std::string& name : components) {
        group.components.push_back({std::move(name), false});
    }
    return group;
}

// 单个窗口程序集：可选一个成员变量 + 一个方法（可选一个局部变量）。
ast::Program b103_window_program(std::string_view member_name,
                                 std::string_view local_name,
                                 ast::SourceLoc local_loc) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t assembly_tag = 0x09010001u;
    if (!member_name.empty()) {
        ast::VarDecl member;
        member.name = builder.intern(member_name);
        member.tag = 0x15010001u;
        member.type = 0x00000004u;  // 文本型
        program.vars.push_back(member);
    }
    if (!local_name.empty()) {
        ast::VarDecl local;
        local.name = builder.intern(local_name);
        local.tag = 0x25010001u;
        local.type = 0x00000002u;  // 整数型
        local.loc = local_loc;
        program.vars.push_back(local);
    }
    ast::Assembly assembly;
    assembly.name = builder.intern("窗口程序集_窗口1");
    assembly.tag = assembly_tag;
    assembly.members = ast::Range{
        0, static_cast<std::uint32_t>(member_name.empty() ? 0 : 1)};
    assembly.methods = ast::Range{0, 1};
    program.assemblies.push_back(assembly);
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    ast::Method method;
    method.name = builder.intern("_窗口1_创建完毕");
    method.tag = 0x04010001u;
    method.owner = assembly_tag;
    method.locals = ast::Range{
        static_cast<std::uint32_t>(!local_name.empty() ? program.vars.size() - 1
                                                       : 0),
        static_cast<std::uint32_t>(local_name.empty() ? 0 : 1)};
    method.body = builder.add_stmt(block);
    program.methods.push_back(method);
    ast::Window window;
    window.name = builder.intern("窗口1");
    window.self_tag = 0x52010001u;
    window.asm_tag = assembly_tag;
    program.windows.push_back(window);
    return program;
}

}  // namespace

Status test_b103_control_vs_local_variable() {
    ast::SourceLoc loc;
    loc.line = 7;
    loc.column = 3;
    ast::Program program = b103_window_program("", "按钮1", loc);
    bind::BindOptions options;
    options.source_name = "b103_control_local.e";
    options.window_component_groups.push_back(
        b103_group("窗口1", 0x09010001u, {"按钮1"}));

    auto checked = bind::check_bound_program(program, options);
    if (!checked.ok()) {
        return fail("b103 control/local: " + checked.status().to_string());
    }
    const bind::BindResult& result = checked.value();
    if (result.stats.errors != 1 ||
        result.count(bind::diagnostic_code_decl_duplicate()) != 1) {
        return fail("b103 control/local: check 期望 1×DECL_DUPLICATE，实际 " +
                    c26_detail(result));
    }
    bool message_ok = false;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code != bind::diagnostic_code_decl_duplicate()) continue;
        if (diagnostic.message.find("控件/菜单") == std::string::npos ||
            diagnostic.message.find("按钮1") == std::string::npos) {
            return fail("b103 control/local: 文案缺少名字/类别: " +
                        diagnostic.message);
        }
        if (diagnostic.line != 7 || diagnostic.column != 3) {
            return fail("b103 control/local: 位置未指向局部变量声明行");
        }
        message_ok = true;
    }
    if (!message_ok) return fail("b103 control/local: 未产生诊断");

    // `.e exe` 通路（check_returns_with_libraries）必须同码（rc=3）。
    bind::BindResult exe_checked;
    bind::check_returns_with_libraries(program, options, exe_checked);
    if (exe_checked.stats.errors != 1 ||
        exe_checked.count(bind::diagnostic_code_decl_duplicate()) != 1) {
        return fail("b103 control/local: exe 期望 1×DECL_DUPLICATE，实际 " +
                    c26_detail(exe_checked));
    }
    return {};
}

Status test_b103_window_property_vs_member() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过（与既有窗口属性用例一致）。
    }
    ast::Program program = b103_window_program("标题", "", {});
    bind::BindOptions options;
    options.source_name = "b103_property_member.e";
    options.window_component_groups.push_back(
        b103_group("窗口1", 0x09010001u, {}));
    auto checked = bind::check_bound_program(program, options);
    if (!checked.ok()) {
        return fail("b103 property/member: " + checked.status().to_string());
    }
    const bind::BindResult& result = checked.value();
    if (result.stats.errors != 1 ||
        result.count(bind::diagnostic_code_decl_duplicate()) != 1) {
        return fail("b103 property/member: 期望 1×DECL_DUPLICATE，实际 " +
                    c26_detail(result));
    }
    const bind::BindDiagnostic& diagnostic = result.diagnostics.front();
    if (diagnostic.message.find("窗口属性名") == std::string::npos ||
        diagnostic.message.find("标题") == std::string::npos) {
        return fail("b103 property/member: 文案缺少名字/类别: " +
                    diagnostic.message);
    }
    return {};
}

Status test_b103_window_component_name_duplicates() {
    ast::Program program;
    bind::BindOptions options;
    options.source_name = "b103_window_dups.e";
    // 同一窗口两个同名控件；两个窗口同名（asm_tag=0，不做属性检查）。
    options.window_component_groups.push_back(
        b103_group("窗口1", 0, {"按钮1", "按钮1"}));
    options.window_component_groups.push_back(b103_group("窗口1", 0, {}));
    auto checked = bind::check_bound_program(program, options);
    if (!checked.ok()) {
        return fail("b103 window dups: " + checked.status().to_string());
    }
    const bind::BindResult& result = checked.value();
    if (result.stats.errors != 2 ||
        result.count(bind::diagnostic_code_decl_duplicate()) != 2) {
        return fail("b103 window dups: 期望 2×DECL_DUPLICATE，实际 " +
                    c26_detail(result));
    }
    bool control_dup = false;
    bool window_dup = false;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.message.find("控件/菜单名“按钮1”") !=
            std::string::npos) {
            control_dup = true;
        }
        if (diagnostic.message.find("窗口名“窗口1”") != std::string::npos) {
            window_dup = true;
        }
    }
    if (!control_dup || !window_dup) {
        return fail("b103 window dups: 缺少控件/窗口重名文案");
    }
    return {};
}

namespace {

std::vector<std::pair<std::string, std::string>> b103_window_project_files(
    bool duplicate_control) {
    const std::string control =
        "{\"备注\": \"\", \"鼠标指针\": \"00000000\", \"组件类型\": "
        "\"按钮\", \"禁止\": false, \"属性\": {}, \"高度\": 30, "
        "\"宽度\": 80, \"左边\": 20, \"名称\": \"按钮1\", \"标记\": "
        "\"1\", \"顶边\": 20, \"可视\": true, \"可获焦点\": true, "
        "\"子控件\": []}";
    const std::string controls =
        duplicate_control ? "[" + control + ", " + control + "]"
                          : "[" + control + "]";
    const std::string form =
        "{\n"
        "    \"组件类型\": \"窗口\",\n"
        "    \"名称\": \"窗口1\",\n"
        "    \"绑定程序集\": \"窗口程序集_窗口1\",\n"
        "    \"高度\": 200,\n"
        "    \"宽度\": 300,\n"
        "    \"左边\": 10,\n"
        "    \"顶边\": 10,\n"
        "    \"子控件\": " +
        controls +
        "\n"
        "}\n";
    return {
        {"配置.config.json",
         "{\n"
         "    \"程序类型\": 0,\n"
         "    \"名称\": \"b103_window_conflict\",\n"
         "    \"支持库\": [\"krnln\"],\n"
         "    \"模块\": []\n"
         "}\n"},
        {"代码/程序集1.static.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 程序集1\n"
         ".子程序 _启动子程序, 整数型\n"
         "    载入 (窗口1, , 假)\n"
         "    返回 (0)\n"},
        {"代码/窗口程序集_窗口1.form.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 窗口程序集_窗口1\n"
         ".子程序 _窗口1_创建完毕\n"
         "    返回 ()\n"},
        {"窗口/窗口1.form.json", form},
    };
}

}  // namespace

// txt 工程与 `.e` 直读两通路都拒绝同窗口控件重名；t2e 容错不受影响。
Status test_b103_window_conflict_txt_and_e() {
    std::string directory;
    if (auto status = w10b_make_project(b103_window_project_files(true),
                                        directory);
        !status.ok()) {
        return status;
    }
    const CliResult txt_check = run_cli({"check", directory});
    const std::string e_path = common::path_join(directory, "dup_window.e");
    const CliResult t2e = run_cli({"t2e", directory, e_path});
    const CliResult e_check =
        t2e.code == 0 ? run_cli({"check", e_path}) : CliResult{};
    const std::string exe_path = common::path_join(directory, "dup_window.exe");
    const CliResult e_exe =
        t2e.code == 0 ? run_cli({"exe", e_path, exe_path}) : CliResult{};
    remove_directory_tree(directory);
    if (txt_check.code != 1 ||
        txt_check.out.find("DECL_DUPLICATE") == std::string::npos ||
        txt_check.out.find("按钮1") == std::string::npos) {
        return fail("b103 txt/e: txt check rc=" +
                    std::to_string(txt_check.code) + " out=" +
                    txt_check.out + txt_check.err);
    }
    if (t2e.code != 0) {
        // t2e/e2t 容错：重名不应阻断文本工具链。
        return fail("b103 txt/e: t2e rc=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    if (e_check.code != 1 ||
        e_check.out.find("DECL_DUPLICATE") == std::string::npos) {
        return fail("b103 txt/e: .e check rc=" +
                    std::to_string(e_check.code) + " out=" + e_check.out);
    }
    if (e_exe.code != 3) {
        return fail("b103 txt/e: .e exe rc=" +
                    std::to_string(e_exe.code) + " err=" + e_exe.err);
    }
    return {};
}

// 正例：不重名窗口工程在 txt/.e 两通路仍 rc=0（不误伤）。
Status test_b103_window_conflict_free_ok() {
    std::string directory;
    if (auto status = w10b_make_project(b103_window_project_files(false),
                                        directory);
        !status.ok()) {
        return status;
    }
    const CliResult txt_check = run_cli({"check", directory});
    const std::string e_path = common::path_join(directory, "ok_window.e");
    const CliResult t2e = run_cli({"t2e", directory, e_path});
    const CliResult e_check =
        t2e.code == 0 ? run_cli({"check", e_path}) : CliResult{};
    remove_directory_tree(directory);
    if (t2e.code != 0) {
        return fail("b103 positive: t2e rc=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    if (txt_check.code != 0) {
        return fail("b103 positive: txt check rc=" +
                    std::to_string(txt_check.code) + " out=" +
                    txt_check.out + txt_check.err);
    }
    if (e_check.code != 0) {
        return fail("b103 positive: .e check rc=" +
                    std::to_string(e_check.code) + " out=" + e_check.out);
    }
    return {};
}

// ECL 1.2.5.7 控制上下文类型检查（条件 / 数组下标 / 循环头）。
// 校准来源：tmp/calib/probes（2026-11-27）。本用例固化负例：
//   .如果真/.如果/.判断开始/.判断循环首/.循环判断尾 的条件必须是逻辑型；
//   变量循环首 首/尾/步 必须数值型；计次循环首 计数必须数值型；
//   计次循环首/变量循环首 的循环变量必须直接非数组整数变量（10049/10052）；
//   数组下标必须是数值型（逻辑/文本 → 10044）。
Status test_ecl_ctrl_context_checks() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("ecl-ctrl-checks")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 i, 整数型\n"
         ".局部变量 t, 文本型\n"
         ".局部变量 a, 整数型, , \"1\"\n"
         "    .如果真 (i)\n"
         "    .如果真结束\n"
         "    .如果 (t)\n"
         "    .否则\n"
         "    .如果结束\n"
         "    .判断开始 (i)\n"
         "    .判断 (1 ＝ 1)\n"
         "    .默认\n"
         "    .判断结束\n"
         "    .判断循环首 (i)\n"
         "    .判断循环尾 ()\n"
         "    .循环判断首 ()\n"
         "    .循环判断尾 (i)\n"
         "    .变量循环首 (1 ＝ 1, 3, 1, i)\n"
         "    .变量循环尾 ()\n"
         "    .变量循环首 (1, 3, 1, t)\n"
         "    .变量循环尾 ()\n"
         "    .计次循环首 (3, 1 ＝ 1)\n"
         "    .计次循环尾 ()\n"
         "    .计次循环首 (3, t)\n"
         "    .计次循环尾 ()\n"
         "    a [1 ＝ 1] ＝ 1\n"
         "    a [t] ＝ 1\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    std::string detail;
    std::size_t n10044 = 0;
    std::size_t n10049 = 0;
    std::size_t n10052 = 0;
    bool int_to_bool = false;
    bool text_to_bool = false;
    bool bool_to_int = false;
    bool text_to_int = false;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (!detail.empty()) detail += "; ";
        detail += diagnostic.code + "@" + std::to_string(diagnostic.line) +
                  ":" + diagnostic.message;
        if (diagnostic.code == "ECL_10044") ++n10044;
        if (diagnostic.code == "ECL_10049") ++n10049;
        if (diagnostic.code == "ECL_10052") ++n10052;
        const std::string& message = diagnostic.message;
        if (message.find("“整数型”数据转换到“逻辑型”") != std::string::npos) {
            int_to_bool = true;
        }
        if (message.find("“文本型”数据转换到“逻辑型”") != std::string::npos) {
            text_to_bool = true;
        }
        if (message.find("“逻辑型”数据转换到“整数型”") != std::string::npos) {
            bool_to_int = true;
        }
        if (message.find("“文本型”数据转换到“整数型”") != std::string::npos) {
            text_to_int = true;
        }
    }
    if (result.stats.errors != 11 || n10044 != 8 || n10049 != 1 ||
        n10052 != 2 || !int_to_bool || !text_to_bool || !bool_to_int ||
        !text_to_int) {
        return fail("ecl ctrl checks: errors=" +
                    std::to_string(result.stats.errors) + " 10044=" +
                    std::to_string(n10044) + " 10049=" +
                    std::to_string(n10049) + " 10052=" +
                    std::to_string(n10052) + " detail=" + detail);
    }
    const auto cli = run_cli({"check", directory});
    if (cli.code != 1 ||
        cli.out.find("ECL_10044") == std::string::npos ||
        cli.out.find("ECL_10049") == std::string::npos ||
        cli.out.find("ECL_10052") == std::string::npos) {
        return fail("ecl ctrl checks: check exit/output code=" +
                    std::to_string(cli.code));
    }
    return {};
}

// 同一批规则的**正例**：ECL 编译成功的形态不得误报。
//   .判断开始 逻辑 + .判断 逻辑分支；变量循环首 双精度/长整数首值；
//   计次循环 整数计数变量；长整数/双精度数组下标；循环变量为整数变量；
//   `循环判断首 ()` 无头条件（kind5 头不是条件）。
Status test_ecl_ctrl_context_legal() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("ecl-ctrl-legal")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 i, 整数型\n"
         ".局部变量 b, 逻辑型\n"
         ".局部变量 d, 双精度小数型\n"
         ".局部变量 l, 长整数型\n"
         ".局部变量 a, 整数型, , \"1\"\n"
         "    .如果真 (1 ＝ 1)\n"
         "    .如果真结束\n"
         "    .如果真 (b)\n"
         "    .如果真结束\n"
         "    .判断开始 (1 ＝ 1)\n"
         "    .判断 (i ＝ 2)\n"
         "    .默认\n"
         "    .判断结束\n"
         "    .判断循环首 (1 ＝ 1)\n"
         "        跳出循环 ()\n"
         "    .判断循环尾 ()\n"
         "    .循环判断首 ()\n"
         "    .循环判断尾 (b)\n"
         "    .变量循环首 (1.5, 3, 1, i)\n"
         "    .变量循环尾 ()\n"
         "    .变量循环首 (l, 3, 1, i)\n"
         "    .变量循环尾 ()\n"
         "    .计次循环首 (3, i)\n"
         "    .计次循环尾 ()\n"
         "    a [d] ＝ 1\n"
         "    a [l] ＝ 1\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    if (result.stats.errors != 0) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (!detail.empty()) detail += "; ";
            detail += diagnostic.code + "@" +
                      std::to_string(diagnostic.line) + ":" +
                      diagnostic.message;
        }
        return fail("ecl ctrl legal: unexpected errors=" +
                    std::to_string(result.stats.errors) + " detail=" + detail);
    }
    const auto cli = run_cli({"check", directory});
    if (cli.code != 0) {
        return fail("ecl ctrl legal: check rc=" + std::to_string(cli.code) +
                    " out=" + cli.out + cli.err);
    }
    return {};
}

// 省略循环变量：ECL 1.2.5.7 接受 `.计次循环首 (3, )` 与
// `.变量循环首 (1, 3, 1, )`（探针 tmp/typeprobe9/count_empty、var_empty；
// 真实样本 edge.e 方法 0x04010EE7）。文本路径省略时实参 id=0；`.e` 路径
// 保留空槽字面量（ExprKind::Literal + LitKind::Empty），两条路径都必须
// 0 错误（回归：`.e` 路径曾误报 ECL_10049）。
Status test_ecl_loop_var_empty_omit() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("ecl-loop-empty-var")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         "    .计次循环首 (3, )\n"
         "    .计次循环尾 ()\n"
         "    .变量循环首 (1, 3, 1, )\n"
         "    .变量循环尾 ()\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    if (result.stats.errors != 0) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (!detail.empty()) detail += "; ";
            detail += diagnostic.code + "@" + std::to_string(diagnostic.line) +
                      ":" + diagnostic.message;
        }
        return fail("ecl loop empty var: txt errors=" +
                    std::to_string(result.stats.errors) + " detail=" + detail);
    }
    const std::string e_path =
        common::path_join(directory, "loop_empty_var.e");
    const auto t2e = run_cli({"t2e", directory, e_path});
    if (t2e.code != 0 || !common::path_exists(e_path)) {
        return fail("ecl loop empty var: t2e code=" +
                    std::to_string(t2e.code) + " err=" + t2e.err);
    }
    const auto e_check = run_cli({"check", e_path});
    if (e_check.code != 0 ||
        e_check.out.find("errors=0") == std::string::npos) {
        return fail("ecl loop empty var: .e check rc=" +
                    std::to_string(e_check.code) + " out=" + e_check.out +
                    e_check.err);
    }
    // 真实样本 edge.e（外部只读；未设置 ECXX_TEST2_DIR 时跳过）。
    const std::string edge = test2_external_sample_path("edge.e");
    if (common::path_exists(edge)) {
        const auto edge_check = run_cli({"check", edge});
        if (edge_check.code != 0 ||
            edge_check.out.find("errors=0") == std::string::npos) {
            return fail("ecl loop empty var: edge.e check rc=" +
                        std::to_string(edge_check.code) + " out=" +
                        edge_check.out + edge_check.err);
        }
    }
    return {};
}

// ECL 1.2.5.7：循环块头必填参数省略 → 10048（tmp/calibprobe/*.exe.ecl.log 与
// docs/reference/strict-param-checks.md §9，2026-11-27）。计次循环首“循环次数”、
// 变量循环首“变量起始值/目标值/递增值”省略均报 10048；多个空必填只报一条，
// 取**最后一个为空**者（起始<目标<递增）。文案与库命令 10048 同口径，rc=1。
Status test_ecl_loop_head_omit_10048() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("ecl-loop-head-omit")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 i, 整数型\n"
         "    .计次循环首 (, i)\n"
         "    .计次循环尾 ()\n"
         "    .计次循环首 (, )\n"
         "    .计次循环尾 ()\n"
         "    .变量循环首 (, 3, 1, i)\n"
         "    .变量循环尾 ()\n"
         "    .变量循环首 (1, , 1, i)\n"
         "    .变量循环尾 ()\n"
         "    .变量循环首 (1, 3, , i)\n"
         "    .变量循环尾 ()\n"
         "    .变量循环首 (, , 1, i)\n"
         "    .变量循环尾 ()\n"
         "    .变量循环首 (, , , i)\n"
         "    .变量循环尾 ()\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    std::size_t count_omit = 0;
    std::size_t first_omit = 0;
    std::size_t tail_omit = 0;
    std::size_t step_omit = 0;
    std::size_t n10048 = 0;
    std::string detail;
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (!detail.empty()) detail += "; ";
        detail += diagnostic.code + "@" + std::to_string(diagnostic.line) +
                  ":" + diagnostic.message;
        if (diagnostic.code != "ECL_10048") continue;
        ++n10048;
        const std::string& m = diagnostic.message;
        if (m.find("“计次循环首”库命令的参数“循环次数”不能接受空数据。") !=
            std::string::npos) {
            ++count_omit;
        }
        if (m.find("“变量循环首”库命令的参数“变量起始值”不能接受空数据。") !=
            std::string::npos) {
            ++first_omit;
        }
        if (m.find("“变量循环首”库命令的参数“变量目标值”不能接受空数据。") !=
            std::string::npos) {
            ++tail_omit;
        }
        if (m.find("“变量循环首”库命令的参数“变量递增值”不能接受空数据。") !=
            std::string::npos) {
            ++step_omit;
        }
    }
    // 7 条语句各 1 条 10048；多空必填取最后一个：起始1、目标2、递增2、次数2。
    if (result.stats.errors != 7 || n10048 != 7 || count_omit != 2 ||
        first_omit != 1 || tail_omit != 2 || step_omit != 2) {
        return fail("ecl loop head omit 10048: errors=" +
                    std::to_string(result.stats.errors) + " n10048=" +
                    std::to_string(n10048) + " 次数=" +
                    std::to_string(count_omit) + " 起始=" +
                    std::to_string(first_omit) + " 目标=" +
                    std::to_string(tail_omit) + " 递增=" +
                    std::to_string(step_omit) + " detail=" + detail);
    }
    const auto cli = run_cli({"check", directory});
    if (cli.code != 1 ||
        cli.out.find("ECL_10048") == std::string::npos ||
        cli.out.find("“计次循环首”库命令的参数“循环次数”不能接受空数据。") ==
            std::string::npos) {
        return fail("ecl loop head omit 10048: check rc=" +
                    std::to_string(cli.code) + " out=" + cli.out);
    }
    return {};
}

// 10048 正例 + 先后顺序：同时省略次数与循环变量时先报次数（不再报
// 已循环次数记录变量）；省略循环变量（`.计次循环首 (3, )` /
// `.变量循环首 (d, l, 1, )`）合法；数值族首/尾（双精度/长整数）合法。
Status test_ecl_loop_head_omit_legal() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("ecl-loop-head-legal")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 _启动子程序, 整数型\n"
         ".局部变量 i, 整数型\n"
         ".局部变量 d, 双精度小数型\n"
         ".局部变量 l, 长整数型\n"
         "    .计次循环首 (, )\n"
         "    .计次循环尾 ()\n"
         "    .计次循环首 (3, )\n"
         "    .计次循环尾 ()\n"
         "    .变量循环首 (d, l, 1, )\n"
         "    .变量循环尾 ()\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    if (result.stats.errors != 1 || result.diagnostics.size() != 1 ||
        result.diagnostics[0].code != "ECL_10048" ||
        result.diagnostics[0].message.find(
            "“计次循环首”库命令的参数“循环次数”不能接受空数据。") ==
            std::string::npos) {
        std::string detail;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (!detail.empty()) detail += "; ";
            detail += diagnostic.code + "@" + std::to_string(diagnostic.line) +
                      ":" + diagnostic.message;
        }
        return fail("ecl loop head omit legal: errors=" +
                    std::to_string(result.stats.errors) + " detail=" + detail);
    }
    return {};
}

// D：`.判断` 后续分支条件须逻辑型（ECL 1.2.5.7，本轮补测
// tests/fixtures/strict-checks/judge-branch-{int,text}）：
//   `.判断开始 (逻辑)` + `.判断 (整数/文本)` → 10044 源→逻辑型；
//   全逻辑分支（judge-branch-ok）0 错误。
Status test_ecl_judge_branch_10044() {
    const std::vector<std::pair<std::string, std::vector<std::string>>> cases = {
        // 整型分支。
        {"ecl-judge-branch-int",
         {".版本 2", ".支持库 krnln", ".程序集 main",
          ".子程序 _启动子程序, 整数型", ".局部变量 i, 整数型",
          ".局部变量 j, 整数型", "    .判断开始 (i ＞ 0)", "    .判断 (j)",
          "    .默认", "    .判断结束", "    返回 (0)"}},
        // 文本分支。
        {"ecl-judge-branch-text",
         {".版本 2", ".支持库 krnln", ".程序集 main",
          ".子程序 _启动子程序, 整数型", ".局部变量 i, 整数型",
          ".局部变量 t, 文本型", "    .判断开始 (i ＞ 0)", "    .判断 (t)",
          "    .默认", "    .判断结束", "    返回 (0)"}},
    };
    const char* want[] = {"不能将“整数型”数据转换到“逻辑型”数据。",
                          "不能将“文本型”数据转换到“逻辑型”数据。"};
    std::size_t index = 0;
    for (const auto& item : cases) {
        std::string code;
        for (const std::string& line : item.second) code += line + "\n";
        std::string directory;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config(item.first)},
            {"代码/main.e.txt", code}};
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        double bind_ms = 0.0;
        if (auto status =
                w10b_parse_and_bind(directory, project, result, bind_ms);
            !status.ok()) {
            return status;
        }
        bool found = false;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (diagnostic.code == "ECL_10044" &&
                diagnostic.message.find(want[index]) != std::string::npos) {
                found = true;
            }
        }
        if (result.stats.errors != 1 || !found) {
            std::string detail;
            for (const bind::BindDiagnostic& diagnostic :
                 result.diagnostics) {
                detail += diagnostic.code + ":" + diagnostic.message + "; ";
            }
            return fail("ecl judge branch 10044 " + item.first + ": errors=" +
                        std::to_string(result.stats.errors) + " detail=" +
                        detail);
        }
        ++index;
    }
    // 全逻辑分支：0 错误。
    {
        std::string directory;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("ecl-judge-branch-ok")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 i, 整数型\n"
             "    .判断开始 (i ＞ 0)\n"
             "    .判断 (i ＝ 2)\n"
             "    .判断 (i ＜ 9)\n"
             "    .默认\n"
             "    .判断结束\n"
             "    返回 (0)\n"}};
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        double bind_ms = 0.0;
        if (auto status =
                w10b_parse_and_bind(directory, project, result, bind_ms);
            !status.ok()) {
            return status;
        }
        if (result.stats.errors != 0) {
            std::string detail;
            for (const bind::BindDiagnostic& diagnostic :
                 result.diagnostics) {
                detail += diagnostic.code + ":" + diagnostic.message + "; ";
            }
            return fail("ecl judge branch ok: unexpected errors=" +
                        std::to_string(result.stats.errors) + " detail=" +
                        detail);
        }
    }
    return {};
}

// D：条件块头空条件 → 10048（块名对应），普通错误；`.循环判断首 ()` 头不是
// 条件（空头放行），只有尾须逻辑型。多空分支只报 1 条。
Status test_ecl_cond_empty_10048() {
    // 各块头空条件 → 1 条 10048，块名 + "条件"，无 `错误(NNNNN): ` 前缀。
    struct Case {
        const char* name;
        const char* body;  // 含空条件块
        const char* block;  // 期望块名
    };
    const Case cases[] = {
        {"ecl-cond-empty-if", "    .如果 ()\n    .如果结束\n", "如果"},
        {"ecl-cond-empty-iftrue", "    .如果真 ()\n    .如果真结束\n", "如果真"},
        {"ecl-cond-empty-judge",
         "    .判断开始 ()\n    .默认\n    .判断结束\n", "判断"},
        {"ecl-cond-empty-loopcond",
         "    .判断循环首 ()\n    .判断循环尾 ()\n", "判断循环首"},
        {"ecl-cond-empty-looptail",
         "    .循环判断首 ()\n    .循环判断尾 ()\n", "循环判断尾"},
    };
    for (const Case& item : cases) {
        std::string directory;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config(item.name)},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n" +
                 std::string(item.body) + "    返回 (0)\n"}};
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        double bind_ms = 0.0;
        if (auto status =
                w10b_parse_and_bind(directory, project, result, bind_ms);
            !status.ok()) {
            return status;
        }
        const std::string want = std::string("“") + item.block +
                                 "”库命令的参数“条件”不能接受空数据。";
        std::size_t n10048 = 0;
        bool matched = false;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (diagnostic.code != "ECL_10048") continue;
            ++n10048;
            if (diagnostic.message.find(want) != std::string::npos) {
                matched = true;
            }
        }
        if (result.stats.errors != 1 || n10048 != 1 || !matched) {
            std::string detail;
            for (const bind::BindDiagnostic& diagnostic :
                 result.diagnostics) {
                detail += diagnostic.code + ":" + diagnostic.message + "; ";
            }
            return fail(std::string("ecl cond empty ") + item.name +
                        ": errors=" + std::to_string(result.stats.errors) +
                        " n10048=" + std::to_string(n10048) +
                        " want=" + want + " detail=" + detail);
        }
    }
    // 多个空分支只报 1 条（`.判断 ()\n.判断 ()`）。
    {
        std::string directory;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("ecl-judge-two-empty")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 i, 整数型\n"
             "    .判断开始 (i ＞ 0)\n"
             "    .判断 ()\n"
             "    .判断 ()\n"
             "    .默认\n"
             "    .判断结束\n"
             "    返回 (0)\n"}};
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        double bind_ms = 0.0;
        if (auto status =
                w10b_parse_and_bind(directory, project, result, bind_ms);
            !status.ok()) {
            return status;
        }
        if (result.stats.errors != 1 || result.count("ECL_10048") != 1) {
            return fail("ecl judge two empty: errors=" +
                        std::to_string(result.stats.errors) + " n10048=" +
                        std::to_string(result.count("ECL_10048")));
        }
    }
    // `.循环判断首 ()` 空头 + `.循环判断尾 (逻辑)`：0 错误（kind5 头非条件）。
    {
        std::string directory;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("ecl-loopcond-head-empty-ok")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             ".局部变量 b, 逻辑型\n"
             "    .循环判断首 ()\n"
             "    .循环判断尾 (b)\n"
             "    返回 (0)\n"}};
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        double bind_ms = 0.0;
        if (auto status =
                w10b_parse_and_bind(directory, project, result, bind_ms);
            !status.ok()) {
            return status;
        }
        if (result.stats.errors != 0) {
            std::string detail;
            for (const bind::BindDiagnostic& diagnostic :
                 result.diagnostics) {
                detail += diagnostic.code + ":" + diagnostic.message + "; ";
            }
            return fail("ecl loopcond head empty ok: errors=" +
                        std::to_string(result.stats.errors) + " detail=" +
                        detail);
        }
    }
    return {};
}

// A：库命令可省略性 = ARG_INFO.state bit1（不是 bit0）。
// 寻找文本 第4“是否不区分大小写”（state=1）必填 → 10048；
// 信息框 第2“按钮”（state=1）必填 → 10048；
// 数值到格式文本 第3“是否进行千分位分隔”（state=1）必填 → 10048；
// 真可空：标准输出 第1（state=2）/信息框 第3/4（state=2）显式空放行。
Status test_lib_optional_bit1() {
    {
        std::string directory;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("ecl-lib-optional-bit")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             "    寻找文本 (“abc”, “b”)\n"
             "    信息框 (“hi”)\n"
             "    数值到格式文本 (1.5, 2)\n"
             "    返回 (0)\n"}};
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        double bind_ms = 0.0;
        if (auto status =
                w10b_parse_and_bind(directory, project, result, bind_ms);
            !status.ok()) {
            return status;
        }
        const char* wants[] = {
            "“寻找文本”库命令的参数“是否不区分大小写”不能接受空数据。",
            "“信息框”库命令的参数“按钮”不能接受空数据。",
            "“数值到格式文本”库命令的参数“是否进行千分位分隔”不能接受空数据。",
        };
        bool matched[3] = {false, false, false};
        std::size_t n10048 = 0;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (diagnostic.code != "ECL_10048") continue;
            ++n10048;
            for (int i = 0; i < 3; ++i) {
                if (diagnostic.message.find(wants[i]) != std::string::npos) {
                    matched[i] = true;
                }
            }
        }
        if (result.stats.errors != 3 || n10048 != 3 || !matched[0] ||
            !matched[1] || !matched[2]) {
            std::string detail;
            for (const bind::BindDiagnostic& diagnostic :
                 result.diagnostics) {
                detail += diagnostic.code + ":" + diagnostic.message + "; ";
            }
            return fail("ecl lib optional bit: errors=" +
                        std::to_string(result.stats.errors) + " n10048=" +
                        std::to_string(n10048) + " detail=" + detail);
        }
    }
    // 真可空参数显式空放行（bit1）。
    {
        std::string directory;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("ecl-lib-optional-ok")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             "    标准输出 (, “x”)\n"
             "    信息框 (“x”, 0)\n"
             "    返回 (0)\n"}};
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        double bind_ms = 0.0;
        if (auto status =
                w10b_parse_and_bind(directory, project, result, bind_ms);
            !status.ok()) {
            return status;
        }
        if (result.stats.errors != 0) {
            std::string detail;
            for (const bind::BindDiagnostic& diagnostic :
                 result.diagnostics) {
                detail += diagnostic.code + ":" + diagnostic.message + "; ";
            }
            return fail("ecl lib optional ok: unexpected errors=" +
                        std::to_string(result.stats.errors) + " detail=" +
                        detail);
        }
    }
    return {};
}

// B/C：DLL 参数 `可空` 不放松必填（省略仍 10056 参数 1，取最后空必填）；
// 用户子程序多个显式空必填只报一条，取最后一个（10043 参数 2）。
Status test_dll_optional_and_user_empty_10056() {
    {
        std::string directory;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("ecl-dll-optional-omit")},
            {"DLL.e.txt",
             ".版本 2\n"
             ".DLL命令 API_测试, 整数型, \"kernel32\", \"GetTickCount\"\n"
             "    .参数 a, 整数型, 可空\n"},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 _启动子程序, 整数型\n"
             "    API_测试 ()\n"
             "    返回 (0)\n"}};
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        double bind_ms = 0.0;
        if (auto status =
                w10b_parse_and_bind(directory, project, result, bind_ms);
            !status.ok()) {
            return status;
        }
        bool found = false;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (diagnostic.code == "ECL_10056" &&
                diagnostic.message.find(
                    "“API_测试”DLL命令的参数 1 不能接受空数据。") !=
                    std::string::npos) {
                found = true;
            }
        }
        if (result.stats.errors != 1 || !found) {
            std::string detail;
            for (const bind::BindDiagnostic& diagnostic :
                 result.diagnostics) {
                detail += diagnostic.code + ":" + diagnostic.message + "; ";
            }
            return fail("ecl dll optional omit: errors=" +
                        std::to_string(result.stats.errors) + " detail=" +
                        detail);
        }
    }
    {
        std::string directory;
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", w10b_config("ecl-user-empty-both")},
            {"代码/main.e.txt",
             ".版本 2\n"
             ".支持库 krnln\n"
             ".程序集 main\n"
             ".子程序 目标, 整数型\n"
             ".参数 a, 整数型\n"
             ".参数 b, 整数型\n"
             "    返回 (a ＋ b)\n"
             ".子程序 _启动子程序, 整数型\n"
             "    目标 (, )\n"
             "    返回 (0)\n"}};
        if (auto status = w10b_make_project(files, directory); !status.ok()) {
            return status;
        }
        text::ParseTxtProject project;
        bind::BindResult result;
        double bind_ms = 0.0;
        if (auto status =
                w10b_parse_and_bind(directory, project, result, bind_ms);
            !status.ok()) {
            return status;
        }
        bool found = false;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (diagnostic.code == "ECL_10043" &&
                diagnostic.message.find(
                    "“目标”子程序的参数 2 不能接受空数据。") !=
                    std::string::npos) {
                found = true;
            }
        }
        if (result.stats.errors != 1 || result.count("ECL_10043") != 1 ||
            !found) {
            std::string detail;
            for (const bind::BindDiagnostic& diagnostic :
                 result.diagnostics) {
                detail += diagnostic.code + ":" + diagnostic.message + "; ";
            }
            return fail("ecl user empty both: errors=" +
                        std::to_string(result.stats.errors) + " n10043=" +
                        std::to_string(result.count("ECL_10043")) +
                        " detail=" + detail);
        }
    }
    return {};
}

// ECL 未写类型的用户参数 = 整数型（tmp/calib/probes arg_bool_to_untyped）：
// `测 (真)` → 10044 逻辑型→整数型；`测 (1)` 通过。
Status test_ecl_untyped_param_arg() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("ecl-untyped-param")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 main\n"
         ".子程序 测\n"
         ".参数 b\n"
         "    返回 ()\n"
         ".子程序 _启动子程序, 整数型\n"
         "    测 (真)\n"
         "    测 (1)\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    text::ParseTxtProject project;
    bind::BindResult result;
    double bind_ms = 0.0;
    if (auto status = w10b_parse_and_bind(directory, project, result, bind_ms);
        !status.ok()) {
        return status;
    }
    if (result.stats.errors != 1 || result.diagnostics.size() != 1 ||
        result.diagnostics[0].code != "ECL_10044" ||
        result.diagnostics[0].message.find(
            "不能将“逻辑型”数据转换到“整数型”数据。") ==
            std::string::npos) {
        return fail("ecl untyped param arg: errors=" +
                    std::to_string(result.stats.errors));
    }
    const auto cli = run_cli({"check", directory});
    if (cli.code != 1 ||
        cli.out.find("ECL_10044") == std::string::npos) {
        return fail("ecl untyped param arg: check rc=" +
                    std::to_string(cli.code));
    }
    return {};
}

// 2026-11-28 用户规则：类实例数据成员只能在类自身/派生类内读写；类外
// （含同工程兄弟程序集与跨模块消费者）一律 ECL_10008，且 `公开` 标志对
// 类成员无效。规则对自测与 CLI 通路一致（无自测专用开关）。
Status test_class_member_visibility() {
    const auto config = [](const std::string& modules) {
        return std::string("{\n"
                           "  \"程序类型\": 1,\n"
                           "  \"名称\": \"classvis\",\n"
                           "  \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
                           "  \"支持库\": [\"krnln\"],\n"
                           "  \"模块\": [") +
               modules +
               "]\n"
               "}\n";
    };
    const auto count_of = [](const std::string& text,
                             std::string_view needle) {
        std::size_t count = 0;
        for (std::size_t pos = text.find(needle); pos != std::string::npos;
             pos = text.find(needle, pos + needle.size())) {
            ++count;
        }
        return count;
    };
    const std::string tuple_array_config = config("");
    const auto run_case =
        [&](const char* name, const std::string& cfg,
            std::vector<std::pair<std::string, std::string>> files, int want_rc,
            std::size_t want_10008, std::string_view want_text) -> Status {
        const std::string root = w13b_make_directory();
        if (root.empty()) {
            return fail(std::string("class_member_visibility ") + name +
                        ": 临时目录失败");
        }
        const std::string project = common::path_join(root, name);
        files.insert(files.begin(), {"配置.config.json", cfg});
        Status status = w13b_write_project(project, files);
        CliResult result;
        if (status.ok()) result = run_cli({"check", project});
        remove_directory_tree(root);
        if (!status.ok()) return status;
        if (result.code != want_rc) {
            return fail(std::string("class_member_visibility ") + name +
                        ": rc=" + std::to_string(result.code) + " out=" +
                        result.out + " err=" + result.err);
        }
        const std::size_t got = count_of(result.out, "ECL_10008");
        if (got != want_10008) {
            return fail(std::string("class_member_visibility ") + name +
                        ": 10008=" + std::to_string(got) + " out=" +
                        result.out);
        }
        if (!want_text.empty() &&
            result.out.find(want_text) == std::string::npos) {
            return fail(std::string("class_member_visibility ") + name +
                        ": 缺少文案 " + std::string(want_text) +
                        " out=" + result.out);
        }
        return {};
    };

    const std::string class_with_member =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 类\n"
        ".程序集变量 n, 整数型\n";
    const std::string main_open =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 c, 类\n";

    // 1) 类外读成员：rc=1，恰 1 条 ECL_10008，位置/文案为成员名。
    if (auto status = run_case(
            "ext_read", tuple_array_config,
            {{"代码/类.class.e.txt", class_with_member},
             {"代码/main.static.e.txt",
              main_open + "    标准输出 (, 到文本 (c.n))\n    返回 (0)\n"}},
            1, 1, "指定的成员名称“n”未找到");
        !status.ok()) {
        return status;
    }
    // 2) 类外写成员：同样 1 条 10008。
    if (auto status = run_case(
            "ext_write", tuple_array_config,
            {{"代码/类.class.e.txt", class_with_member},
             {"代码/main.static.e.txt",
              main_open + "    c.n ＝ 1\n    返回 (0)\n"}},
            1, 1, "“n”未找到");
        !status.ok()) {
        return status;
    }
    // 3) 类自身方法内读写成员：放行。
    {
        const std::string class_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 类\n"
            ".程序集变量 n, 整数型\n"
            ".子程序 置, , 公开\n"
            ".参数 值, 整数型\n"
            "    n ＝ 值\n"
            ".子程序 取, 整数型, 公开\n"
            "    返回 (n)\n";
        const std::string main_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 c, 类\n"
            "    c.置 (5)\n"
            "    标准输出 (, 到文本 (c.取 ()))\n"
            "    返回 (0)\n";
        if (auto status = run_case(
                "inside", tuple_array_config,
                {{"代码/类.class.e.txt", class_code},
                 {"代码/main.static.e.txt", main_code}},
                0, 0, "errors=0");
            !status.ok()) {
            return status;
        }
    }
    // 4) 派生类方法访问基类成员：放行；外部只经派生类公开方法。
    {
        const std::string base_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 基\n"
            ".程序集变量 n, 整数型\n"
            ".子程序 取, 整数型, 公开\n"
            "    返回 (n)\n";
        const std::string derived_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 子, 公开, 子\n"
            ".继承 基\n"
            ".子程序 置祖, , 公开\n"
            ".参数 目标, 基\n"
            ".参数 值, 整数型\n"
            "    目标.n ＝ 值\n";
        const std::string main_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 x, 子\n"
            "    x.置祖 (x, 7)\n"
            "    标准输出 (, 到文本 (x.取 ()))\n"
            "    返回 (0)\n";
        if (auto status = run_case(
                "derived", tuple_array_config,
                {{"代码/基.class.e.txt", base_code},
                 {"代码/子.class.e.txt", derived_code},
                 {"代码/main.static.e.txt", main_code}},
                0, 0, "errors=0");
            !status.ok()) {
            return status;
        }
    }
    // 5) 同工程兄弟程序集（非派生）访问类成员：1 条 10008。
    {
        const std::string a_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 甲\n"
            ".程序集变量 n, 整数型\n";
        const std::string b_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 乙\n"
            ".子程序 改, , 公开\n"
            ".参数 a, 甲\n"
            "    a.n ＝ 1\n";
        const std::string main_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 a, 甲\n"
            ".局部变量 b, 乙\n"
            "    b.改 (a)\n"
            "    返回 (0)\n";
        if (auto status = run_case(
                "sibling", tuple_array_config,
                {{"代码/甲.class.e.txt", a_code},
                 {"代码/乙.class.e.txt", b_code},
                 {"代码/main.static.e.txt", main_code}},
                1, 1, "“n”未找到");
            !status.ok()) {
            return status;
        }
    }
    // 6) 类成员标 `公开` 不授予可见性：类外读仍 1 条 10008。
    {
        const std::string class_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 类\n"
            ".程序集变量 n, 整数型, 公开\n";
        if (auto status = run_case(
                "public_flag", tuple_array_config,
                {{"代码/类.class.e.txt", class_code},
                 {"代码/main.static.e.txt",
                  main_open + "    标准输出 (, 到文本 (c.n))\n    返回 (0)\n"}},
                1, 1, "“n”未找到");
            !status.ok()) {
            return status;
        }
    }
    // 7) 跨模块消费者：模块公开类成员仍不可从外部读写（ECL 实测 10008）。
    {
        const std::string root = w13b_repo_root();
        auto module_bytes = common::read_all(common::path_join(
            root, "tests/fixtures/r33-diagnostics/r33_mod.ec"));
        if (!module_bytes.ok()) {
            return fail("class_member_visibility consumer: 缺少 r33_mod.ec");
        }
        const std::string module(
            reinterpret_cast<const char*>(module_bytes.value().data()),
            module_bytes.value().size());
        const std::string main_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 x, 基\n"
            "    x.n ＝ 1\n"
            "    返回 (0)\n";
        if (auto status = run_case(
                "consumer", config("\"r33_mod.ec\""),
                {{"r33_mod.ec", module},
                 {"代码/main.static.e.txt", main_code}},
                1, 1, "“n”未找到");
            !status.ok()) {
            return status;
        }
    }
    return {};
}

// B107：`插入成员`/`删除成员` 的常量位置 <1 是 ECL 名称连接后的编译期
// 错误（10088/10089），与元素类型无关；B107 起在 bind 提前判定，`check`
// 与 `exe` 同码（codegen 兜底保留）。fixture：b107-member-position。
// ECL 取证（-s -nologo -utf8）：0 / 0.5 / `1 － 2` 均拒绝，1.5 接受。
Status test_b107_member_position_const_lt_one() {
    const std::string fixture = common::path_join(
        w13b_repo_root(), "tests/fixtures/b107-member-position");
    struct Case {
        const char* project;
        const char* code;
        const char* needle;
    };
    const Case cases[] = {
        {"ins_pos0", "ECL_10088",
         "错误(10088): “插入成员”命令的欲插入位置参数值必须大于或等于一。"},
        {"del_pos0", "ECL_10089",
         "错误(10089): “删除成员”命令的欲删除位置参数值必须大于或等于一。"},
        // 常量算术表达式：旧 codegen 只查字面量，bind 折叠后覆盖。
        {"ins_expr", "ECL_10088",
         "错误(10088): “插入成员”命令的欲插入位置参数值必须大于或等于一。"},
    };
    for (const Case& item : cases) {
        const std::string project = common::path_join(fixture, item.project);
        if (!common::path_exists(project)) {
            return fail(std::string("b107 member position: 缺少 fixture ") +
                        item.project);
        }
        const CliResult checked = run_cli({"check", project});
        if (checked.code != 1 ||
            checked.out.find(item.code) == std::string::npos ||
            checked.out.find(item.needle) == std::string::npos) {
            return fail(std::string("b107 ") + item.project +
                        ": check rc=" + std::to_string(checked.code) +
                        " out=" + checked.out + " err=" + checked.err);
        }
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("b107 member position: 无法创建临时目录");
        }
        const std::string exe_path =
            common::path_join(directory, std::string(item.project) + ".exe");
        const CliResult built = run_cli({"exe", project, exe_path});
        const bool artifact = common::path_exists(exe_path);
        remove_directory_tree(directory);
        const std::string diagnostics = built.out + built.err;
        if (built.code != 3 ||
            diagnostics.find(item.code) == std::string::npos ||
            diagnostics.find(item.needle) == std::string::npos || artifact) {
            return fail(std::string("b107 ") + item.project +
                        ": exe rc=" + std::to_string(built.code) +
                        " artifact=" + (artifact ? "yes" : "no") +
                        " out=" + built.out + " err=" + built.err);
        }
    }
    return {};
}

// ---------- B123：大样本审计 5 处修复的回归 ----------

// B123 #1：窗口事件方法的空白 `返回 ()` 不报 10044（返回类型来自事件
// 签名）；普通方法仍报。覆盖两种字节码形态：expr_a==0 与空字面量实参。
Status test_b123_event_method_empty_return() {
    ast::Program program;
    C26AstHelpers ast(program);
    program.libraries.push_back(ast.builder.intern("krnln"));
    const auto add_method = [&](const char* name, std::uint32_t tag,
                                ast::ExprId value) {
        ast::Method method;
        method.name = ast.builder.intern(name);
        method.tag = tag;
        method.ret_type = bind::kTypeBool;
        ast::Stmt ret;
        ret.kind = ast::StmtKind::Return;
        ret.expr_a = value;
        method.body = ast.block({ast.builder.add_stmt(ret)});
        program.methods.push_back(method);
    };
    ast::Expr empty_lit;
    empty_lit.kind = ast::ExprKind::Literal;
    empty_lit.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Empty);
    const ast::ExprId empty_id = ast.builder.add_expr(empty_lit);
    constexpr std::uint32_t kEventA = 0x04020001u;  // 事件，expr_a==0
    constexpr std::uint32_t kEventB = 0x04020002u;  // 事件，空字面量
    constexpr std::uint32_t kPlain = 0x04020003u;   // 普通，expr_a==0
    add_method("_窗口1_创建完毕", kEventA, 0);
    add_method("_窗口1_被激活", kEventB, empty_id);
    add_method("普通方法", kPlain, 0);
    bind::ReturnCheckOptions options;
    options.source_name = "b123_event_empty.e";
    options.check_unreachable = true;
    options.event_method_tags = [](std::uint32_t tag) {
        return tag == kEventA || tag == kEventB;
    };
    bind::BindResult result;
    bind::check_returns(program, options, result);
    if (result.count(bind::kReturnTypeMismatchCode) != 1 ||
        result.stats.errors != 1) {
        return fail("b123 event empty return: errors=" +
                    std::to_string(result.stats.errors) + " 10044=" +
                    std::to_string(
                        result.count(bind::kReturnTypeMismatchCode)) +
                    " detail=" + c26_detail(result));
    }
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == bind::kReturnTypeMismatchCode &&
            diagnostic.name != "普通方法") {
            return fail("b123 event empty return: 事件方法被误报: " +
                        diagnostic.name);
        }
    }
    return {};
}

// B123 #2：组件型（LDT_WIN_UNIT）句柄之间比较不算复合类型（10080）；
// 同类型结构之间仍报 10080。
Status test_b123_component_compare() {
    ast::Program program;
    C26AstHelpers ast(program);
    program.libraries.push_back(ast.builder.intern("krnln"));
    constexpr std::uint32_t kComponent = 0x00010050u;
    constexpr std::uint32_t kStruct = 0x41000010u;
    const auto add_var = [&](const char* name, std::uint32_t tag,
                             std::uint32_t type) {
        ast::VarDecl var;
        var.name = ast.builder.intern(name);
        var.tag = tag;
        var.type = type;
        program.vars.push_back(var);
    };
    const auto add_ref = [&](std::uint32_t tag, const char* name) {
        ast::Ref ref;
        ref.kind = ast::RefKind::Variable;
        ref.tag = tag;
        ref.bound = 1;
        ref.name = ast.builder.intern(name);
        ast::Expr expr;
        expr.kind = ast::ExprKind::RefExpr;
        expr.ref = ast.builder.add_ref(ref);
        return ast.builder.add_expr(expr);
    };
    const auto eq_call = [&](std::uint32_t left_tag, std::uint32_t right_tag,
                             const char* l, const char* r) {
        ast::Ref ref;
        ref.kind = ast::RefKind::Core;
        ref.tag = 38;  // ＝
        ref.bound = 1;
        ref.name = ast.builder.intern("等于");
        ast::Expr call;
        call.kind = ast::ExprKind::CallExpr;
        call.ref = ast.builder.add_ref(ref);
        const ast::ExprId kids[2] = {add_ref(left_tag, l),
                                     add_ref(right_tag, r)};
        call.kids = ast.builder.add_expr_children(kids);
        return ast.builder.add_expr(call);
    };
    add_var("g1", 0x25010001u, kComponent);
    add_var("g2", 0x25010002u, kComponent);
    add_var("s1", 0x25010003u, kStruct);
    add_var("s2", 0x25010004u, kStruct);
    const auto ret_bool = [&](ast::ExprId value) {
        ast::Stmt ret;
        ret.kind = ast::StmtKind::Return;
        ret.expr_a = value;
        return ast.builder.add_stmt(ret);
    };
    ast::Method startup;
    startup.name = ast.builder.intern("_启动子程序");
    startup.tag = 0x04020001u;
    startup.ret_type = bind::kTypeBool;
    const std::vector<ast::StmtId> body = {
        ret_bool(eq_call(0x25010001u, 0x25010002u, "g1", "g2")),
        ret_bool(eq_call(0x25010003u, 0x25010004u, "s1", "s2"))};
    startup.body = ast.block(body);
    program.methods.push_back(startup);
    bind::ReturnCheckOptions options;
    options.source_name = "b123_component_compare.e";
    options.component_type_name = [](std::uint32_t code) {
        return code == kComponent ? std::string("编辑框") : std::string{};
    };
    options.library_type_probe = [](std::uint32_t code) {
        bind::LibraryTypeProbeResult info;
        info.is_library_type = code == kComponent;
        info.is_enum = false;
        info.name = code == kComponent ? "编辑框" : std::string{};
        return info;
    };
    bind::BindResult result;
    bind::check_returns(program, options, result);
    if (result.count(bind::kReturnCompareComplexCode) != 1 ||
        result.stats.errors != 1) {
        return fail("b123 component compare: errors=" +
                    std::to_string(result.stats.errors) + " 10080=" +
                    std::to_string(
                        result.count(bind::kReturnCompareComplexCode)) +
                    " detail=" + c26_detail(result));
    }
    return {};
}

// B123 #3：导入模块方法体的参数/局部不参与消费者判重；本地方法仍报。
Status test_b123_imported_method_dup() {
    ast::Program program;
    C26AstHelpers ast(program);
    ast::AstBuilder& builder = ast.builder;
    program.libraries.push_back(builder.intern("krnln"));
    const ast::StringId global_name = builder.intern("SQL语句");
    const ast::StringId local_name = builder.intern("SQL语句");
    const auto add_var = [&](ast::StringId name, std::uint32_t tag) {
        ast::VarDecl var;
        var.name = name;
        var.tag = tag;
        var.type = bind::kTypeInt;
        program.vars.push_back(var);
    };
    add_var(global_name, 0x15000001u);  // 全局
    add_var(local_name, 0x25000001u);   // 本地方法 A 局部
    add_var(local_name, 0x25000002u);   // 导入方法 B 局部
    program.globals = ast::Range{0, 1};
    ast::Assembly main;
    main.name = builder.intern("main");
    main.tag = 0x09010001u;
    main.members = ast::Range{0, 0};
    main.methods = ast::Range{0, 3};
    program.assemblies.push_back(main);
    const auto add_method = [&](const char* name, std::uint32_t tag,
                                ast::Range locals, std::uint32_t ret) {
        ast::Method method;
        method.name = builder.intern(name);
        method.tag = tag;
        method.owner = 0x09010001u;
        method.locals = locals;
        method.ret_type = ret;
        method.body = ast.block({ast.int_return()});
        program.methods.push_back(method);
    };
    add_method("本地方法", 0x04010001u, ast::Range{1, 1}, 0);
    add_method("导入方法", 0x04010002u, ast::Range{2, 1}, 0);
    add_method("_启动子程序", 0x04010003u, ast::Range{0, 0},
               bind::kTypeInt);
    bind::BindOptions options;
    options.source_name = "b123_imported_dup.e";
    options.imported_method_tags = {0x04010002u};
    auto checked = bind::check_bound_program(program, options);
    if (!checked.ok()) {
        return fail("b123 imported dup: check failed: " +
                    checked.status().to_string());
    }
    const bind::BindResult& result = checked.value();
    if (result.count("DECL_DUPLICATE") != 1) {
        return fail("b123 imported dup: DECL=" +
                    std::to_string(result.count("DECL_DUPLICATE")) +
                    " detail=" + c26_detail(result));
    }
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == "DECL_DUPLICATE" &&
            diagnostic.method_tag != 0x04010001u) {
            return fail("b123 imported dup: 导入方法被误报 tag=" +
                        std::to_string(diagnostic.method_tag));
        }
    }
    return {};
}

// B123 #4：`lib=0xFFFF`（kNoModuleLibrary）Core 哨兵调用合法（ECL rc=1）；
// 其它非 0 lib 仍报 BIND_TAG_RANGE。
Status test_b123_core_lib_sentinel() {
    const auto build = [](std::uint16_t lib) {
        ast::Program program;
        C26AstHelpers ast(program);
        ast::AstBuilder& builder = ast.builder;
        program.libraries.push_back(builder.intern("krnln"));
        ast::Assembly main;
        main.name = builder.intern("main");
        main.tag = 0x09010001u;
        main.members = ast::Range{0, 0};
        main.methods = ast::Range{0, 1};
        program.assemblies.push_back(main);
        ast::Ref ref;
        ref.kind = ast::RefKind::Core;
        ref.tag = 1580;
        ref.lib = lib;
        ref.bound = 1;
        ref.name = builder.intern("empty");
        ast::Stmt call;
        call.kind = ast::StmtKind::CallStmt;
        call.ref = builder.add_ref(ref);
        ast::Method startup;
        startup.name = builder.intern("_启动子程序");
        startup.tag = 0x04010001u;
        startup.owner = 0x09010001u;
        startup.body = ast.block({builder.add_stmt(call)});
        program.methods.push_back(startup);
        return program;
    };
    bind::BindOptions options;
    options.source_name = "b123_lib_sentinel.e";
    {
        ast::Program program = build(0xFFFFu);
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok() ||
            checked.value().count("BIND_TAG_RANGE") != 0) {
            return fail("b123 lib sentinel: 0xFFFF 仍报 BIND_TAG_RANGE: " +
                        (checked.ok() ? c26_detail(checked.value())
                                      : checked.status().to_string()));
        }
    }
    {
        ast::Program program = build(5u);
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok() ||
            checked.value().count("BIND_TAG_RANGE") == 0) {
            return fail("b123 lib sentinel: 非法 lib 未报 BIND_TAG_RANGE");
        }
    }
    return {};
}

// B123 #5：程序集重名 → ECL_10130 + ECL 文案（不是 DECL_DUPLICATE）。
Status test_b123_assembly_duplicate_10130() {
    std::string directory;
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", w10b_config("b123-assembly-dup")},
        {"代码/main.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 同名, , 公开\n"
         ".子程序 方法A, 整数型\n"
         "    返回 (0)\n"
         ".程序集 同名, , 公开\n"
         ".子程序 方法B, 整数型\n"
         "    返回 (0)\n"
         ".子程序 _启动子程序, 整数型\n"
         "    返回 (0)\n"}};
    if (auto status = w10b_make_project(files, directory); !status.ok()) {
        return status;
    }
    const CliResult checked = run_cli({"check", directory});
    if (checked.code != 1) {
        return fail("b123 assembly dup: check rc=" +
                    std::to_string(checked.code) + " out=" + checked.out +
                    " err=" + checked.err);
    }
    const std::string text = checked.out + checked.err;
    if (text.find("ECL_10130") == std::string::npos) {
        return fail("b123 assembly dup: 缺少 ECL_10130: " + text);
    }
    if (text.find("错误(10130): 发现重复的程序集名称“同名”。") ==
        std::string::npos) {
        return fail("b123 assembly dup: 文案不符: " + text);
    }
    if (text.find("DECL_DUPLICATE") != std::string::npos) {
        return fail("b123 assembly dup: 仍报 DECL_DUPLICATE: " + text);
    }
    return {};
}

// B126/C：跳过填充的声明桩签名回填。模块 UI/外库方法不内联时，消费者
// 声明桩保留 `.e` 里的 type=0 形参；backfill_stub_signature 必须把模块
// `.ec` 的真实签名（形参类型/flags/维数、返回类型）回填进桩，否则调用
// 检查按“type=0 视作整数型”误报 10044/10042/10043（关检融合样本 52 条）。
Status test_b126_stub_signature_backfill() {
    constexpr std::uint32_t kText = 0x80000301u;
    constexpr std::uint32_t kInt = 0x80000002u;
    const std::unordered_map<std::uint32_t, std::uint32_t> type_map;
    {
        ast::Program consumer;
        ast::Program module;
        ast::AstBuilder cb(consumer.arena);
        ast::AstBuilder mb(module.arena);
        // 模块真实签名：p0 文本型(可空 flags=4)；p1 整数型(参考 flags=2)；
        // p2 文本型 数组(dims=1, dim_lens=[3])。返回文本型。
        {
            ast::VarDecl p0;
            p0.tag = 0x25000001u;
            p0.type = kText;
            p0.flags = 0x4u;
            ast::VarDecl p1;
            p1.tag = 0x25000002u;
            p1.type = kInt;
            p1.flags = 0x2u;
            ast::VarDecl p2;
            p2.tag = 0x25000003u;
            p2.type = kText;
            p2.dims = 1;
            module.arena.dim_lens.push_back(3);
            p2.dim_lens = {0, 1};
            module.vars.push_back(p0);
            module.vars.push_back(p1);
            module.vars.push_back(p2);
        }
        ast::Method module_method;
        module_method.name = mb.intern("取值");
        module_method.tag = 0x04A00001u;
        module_method.params = {0, 3};
        module_method.ret_type = kText;
        module.methods.push_back(module_method);
        // 消费者声明桩：3 个 type=0 形参、返回整数型（`.e` 里的桩形态）。
        ast::Method stub;
        stub.name = cb.intern("取值");
        stub.tag = 0x04310001u;
        stub.attr = 0x80u;
        stub.ret_type = kInt;
        for (int i = 0; i < 3; ++i) {
            ast::VarDecl v;
            v.tag = 0x25000010u + static_cast<std::uint32_t>(i);
            v.type = 0;
            v.flags = 0;
            consumer.vars.push_back(v);
        }
        stub.params = {0, 3};
        consumer.methods.push_back(stub);

        bind::module_import_detail::backfill_stub_signature(
            consumer, module, consumer.methods[0], module.methods[0],
            type_map);

        const ast::Method& filled = consumer.methods[0];
        const ast::VarDecl& f0 = consumer.vars[filled.params.begin + 0];
        const ast::VarDecl& f1 = consumer.vars[filled.params.begin + 1];
        const ast::VarDecl& f2 = consumer.vars[filled.params.begin + 2];
        if (f0.type != kText || f0.flags != 0x4u) {
            return fail("b126 stub backfill: p0 类型/flags 未回填");
        }
        if (f1.type != kInt || f1.flags != 0x2u) {
            return fail("b126 stub backfill: p1 类型/flags 未回填");
        }
        if (f2.type != kText || f2.dims != 1 || f2.dim_lens.count != 1 ||
            f2.dim_lens.begin >= consumer.arena.dim_lens.size() ||
            consumer.arena.dim_lens[f2.dim_lens.begin] != 3) {
            return fail("b126 stub backfill: p2 数组维数未回填");
        }
        if (filled.ret_type != kText) {
            return fail("b126 stub backfill: 返回类型未回填");
        }
    }
    {
        // 负例：形参数不一致（桩 2 参 vs 模块 3 参）时不回填。
        ast::Program consumer;
        ast::Program module;
        ast::AstBuilder cb(consumer.arena);
        ast::AstBuilder mb(module.arena);
        for (int i = 0; i < 3; ++i) {
            ast::VarDecl p;
            p.tag = 0x25000001u + static_cast<std::uint32_t>(i);
            p.type = kText;
            module.vars.push_back(p);
        }
        ast::Method module_method;
        module_method.name = mb.intern("取值");
        module_method.tag = 0x04A00001u;
        module_method.params = {0, 3};
        module.methods.push_back(module_method);
        ast::Method stub;
        stub.name = cb.intern("取值");
        stub.tag = 0x04310001u;
        stub.attr = 0x80u;
        for (int i = 0; i < 2; ++i) {
            ast::VarDecl v;
            v.tag = 0x25000010u + static_cast<std::uint32_t>(i);
            consumer.vars.push_back(v);
        }
        stub.params = {0, 2};
        consumer.methods.push_back(stub);
        bind::module_import_detail::backfill_stub_signature(
            consumer, module, consumer.methods[0], module.methods[0],
            type_map);
        if (consumer.vars[0].type != 0 || consumer.vars[1].type != 0) {
            return fail("b126 stub backfill: 形参数不一致仍回填");
        }
    }
    return {};
}

// B126/F：窗口自身（`0x06xxxxxx`）成员命令回退。`窗口.销毁()` 走 krnln
// 窗口类型 0x00010001 的成员命令表（#216），ECL 接受；但同表的未知成员
// 命令仍须报错（不能因回退放宽）。
Status test_b126_window_self_command() {
    const auto build = [](const char* command, ast::Program& program) {
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        ast::Ref win;
        win.kind = ast::RefKind::Window;
        win.tag = 0x06010001u;
        win.name = builder.intern("窗口1");
        win.bound = 1;
        const ast::RefId win_id = builder.add_ref(win);
        ast::Expr win_expr;
        win_expr.kind = ast::ExprKind::RefExpr;
        win_expr.ref = win_id;
        const ast::ExprId win_expr_id = builder.add_expr(win_expr);
        ast::Ref cmd;
        cmd.kind = ast::RefKind::Method;
        cmd.lib = 0xFFFEu;
        cmd.tag = 0;
        cmd.name = builder.intern(command);
        cmd.bound = 0;
        const ast::RefId cmd_id = builder.add_ref(cmd);
        ast::Stmt call;
        call.kind = ast::StmtKind::CallStmt;
        call.ref = cmd_id;
        call.expr_a = win_expr_id;
        const ast::StmtId call_id = builder.add_stmt(call);
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        const ast::StmtId kids[] = {call_id};
        block.kids = builder.add_stmt_children(kids);
        ast::Method root;
        root.name = builder.intern("_启动子程序");
        root.tag = 0x04010001u;
        root.body = builder.add_stmt(block);
        program.methods.push_back(root);
    };
    {
        ast::Program program;
        build("销毁", program);
        bind::BindOptions options;
        options.source_name = "b126_window_destroy.e";
        auto checked = bind::bind_program(program, options);
        if (!checked.ok()) {
            return fail("b126 window destroy: " +
                        checked.status().to_string());
        }
        if (checked.value().stats.errors != 0) {
            std::string detail;
            for (const bind::BindDiagnostic& d :
                 checked.value().diagnostics) {
                if (!detail.empty()) detail += ";";
                detail += d.code;
            }
            return fail("b126 window destroy: `窗口.销毁()` 误报 errors=" +
                        std::to_string(checked.value().stats.errors) +
                        " codes=" + detail);
        }
        bool bound_destroy = false;
        for (const ast::Ref& r : program.arena.refs) {
            if (r.bound != 0 && r.lib == 0 && r.tag == 216u) {
                bound_destroy = true;
            }
        }
        if (!bound_destroy) {
            return fail("b126 window destroy: 未绑定到 krnln #216（路径未执行）");
        }
    }
    {
        ast::Program program;
        build("不存在的窗口成员", program);
        bind::BindOptions options;
        options.source_name = "b126_window_unknown.e";
        auto checked = bind::bind_program(program, options);
        if (!checked.ok()) {
            return fail("b126 window unknown: " +
                        checked.status().to_string());
        }
        if (checked.value().stats.errors == 0) {
            return fail("b126 window unknown: 未知窗口成员命令未报错");
        }
    }
    return {};
}

// B126/H：`.e` 段 5 字节码 `1B <TAG>` 引用的无名陈旧常量（样本
// 0x280201D2）ECL 接受；ecxx 不得报 BIND_NOT_FOUND。带名未知常量（源码
// `#X`/0x500 名）仍须报，不放宽。
Status test_b126_stale_constant_tolerated() {
    const auto build = [](std::uint32_t tag, const char* name,
                          ast::Program& program) {
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        ast::Ref constant;
        constant.kind = ast::RefKind::Constant;
        constant.tag = tag;
        constant.bound = 1;
        if (name != nullptr) constant.name = builder.intern(name);
        const ast::RefId ref_id = builder.add_ref(constant);
        ast::Expr expr;
        expr.kind = ast::ExprKind::Literal;
        expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Const);
        expr.ref = ref_id;
        const ast::ExprId expr_id = builder.add_expr(expr);
        ast::Expr lhs;
        lhs.kind = ast::ExprKind::Literal;
        lhs.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
        lhs.value = 0;
        const ast::ExprId lhs_id = builder.add_expr(lhs);
        ast::Stmt assign;
        assign.kind = ast::StmtKind::Assign;
        assign.expr_a = lhs_id;
        assign.expr_b = expr_id;
        const ast::StmtId assign_id = builder.add_stmt(assign);
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        const ast::StmtId kids[] = {assign_id};
        block.kids = builder.add_stmt_children(kids);
        ast::Method root;
        root.name = builder.intern("_启动子程序");
        root.tag = 0x04010001u;
        root.body = builder.add_stmt(block);
        program.methods.push_back(root);
    };
    {
        ast::Program program;
        build(0x280201D2u, nullptr, program);
        bind::BindOptions options;
        options.source_name = "b126_stale_const.e";
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("b126 stale const: " + checked.status().to_string());
        }
        if (checked.value().count(bind::diagnostic_code_not_found()) != 0) {
            return fail("b126 stale const: 无名字节码常量仍报 BIND_NOT_FOUND");
        }
    }
    {
        ast::Program program;
        build(0x1802FFFFu, "不存在的常量", program);
        bind::BindOptions options;
        options.source_name = "b126_named_const.e";
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("b126 named const: " + checked.status().to_string());
        }
        if (checked.value().count(bind::diagnostic_code_not_found()) == 0) {
            return fail("b126 named const: 有名未知常量未报 BIND_NOT_FOUND");
        }
    }
    return {};
}

// B104：致命诊断必须在写出前停止：exe/ec/epk 都不得产出/覆盖目标，
// 也不得继续输出后续阶段（prune/codegen/link/最终产物摘要）日志。
// 用最小工程制造已知绑定错误（10044），并预置目标文件校验“保持不变”。
constexpr std::string_view kB104FatalConsumerCode =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 main\n"
    ".子程序 _启动子程序, 整数型\n"
    "    .局部变量 b, 字节集\n"
    "    b ＝ {} ＋ {}\n"
    "    返回 (0)\n";

constexpr std::string_view kB104FatalModuleCode =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 程序集1\n"
    ".子程序 导出, 整数型, 公开\n"
    "    .局部变量 a, 整数型\n"
    "    a ＝ “x”\n"
    "    返回 (a)\n";

constexpr std::string_view kB104FatalModuleConfig =
    "{\n"
    "  \"程序类型\": 1000,\n"
    "  \"名称\": \"b104_fatal_mod\",\n"
    "  \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
    "  \"支持库\": [\"krnln\"],\n"
    "  \"模块\": []\n"
    "}\n";

Status b104_read_bytes(const std::string& path, std::string& out) {
    auto bytes = common::read_all(path);
    if (!bytes.ok()) return bytes.status();
    out.assign(reinterpret_cast<const char*>(bytes.value().data()),
               bytes.value().size());
    return {};
}

Status test_b104_fatal_error_stops_before_output() {
    // exe：绑定错误必须在 codegen/link 之前返回，目标保持原样。
    {
        std::string directory;
        if (auto status = w10b_make_project(
                {{"配置.config.json", w10b_config("b104_fatal_exe")},
                 {"代码/main.e.txt", std::string(kB104FatalConsumerCode)}},
                directory);
            !status.ok()) {
            return status;
        }
        const std::string exe_path = common::path_join(directory, "out.exe");
        if (auto status = w13b_write_project(
                directory, {{"out.exe", "CONSUMER_OLD"}});
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
        const CliResult exe = run_cli({"exe", directory, exe_path});
        std::string after;
        const Status read_status = b104_read_bytes(exe_path, after);
        remove_directory_tree(directory);
        if (!read_status.ok()) return read_status;
        const std::string text = exe.out + exe.err;
        if (exe.code != 3 || after != "CONSUMER_OLD") {
            return fail("b104 fatal exe rc=" + std::to_string(exe.code) +
                        " changed=" + (after != "CONSUMER_OLD" ? "1" : "0") +
                        " out=" + text);
        }
        for (const std::string_view stage :
             {"exe: prune", "exe: prune root:", "exe: prune removed:",
              "exe: link_exit", "exe: startup=", "exe: exe=", "codegen:"}) {
            if (text.find(stage) != std::string::npos) {
                return fail("b104 fatal exe: 出现后续阶段日志 " +
                            std::string(stage) + ": " + text);
            }
        }
    }
    // ec / epk：模块公开方法体的致命错误在写出前返回；目标不被创建/覆盖。
    {
        const std::string directory = w13b_make_directory();
        if (directory.empty()) {
            return fail("b104 fatal ec/epk: 无法创建临时目录");
        }
        if (auto status = w13b_write_project(
                directory,
                {{"配置.config.json", std::string(kB104FatalModuleConfig)},
                 {"代码/main.static.e.txt",
                  std::string(kB104FatalModuleCode)}});
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
        const std::string ec_path = common::path_join(directory, "out.ec");
        const std::string epk_path = common::path_join(directory, "out.epk");
        const std::string declaration_path =
            common::path_join(directory, "out.ec");
        if (auto status = w13b_write_project(
                directory, {{"out.ec", "EC_OLD"}, {"out.epk", "EPK_OLD"}});
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
        const CliResult ec = run_cli({"ec", directory, ec_path});
        std::string ec_after;
        Status read_status = b104_read_bytes(ec_path, ec_after);
        const CliResult epk = run_cli({"epk", directory, epk_path});
        std::string epk_after;
        std::string declaration_after;
        if (read_status.ok()) read_status = b104_read_bytes(epk_path, epk_after);
        if (read_status.ok()) {
            read_status = b104_read_bytes(declaration_path, declaration_after);
        }
        remove_directory_tree(directory);
        if (!read_status.ok()) return read_status;
        const std::string ec_text = ec.out + ec.err;
        const std::string epk_text = epk.out + epk.err;
        if (ec.code != 3 || ec_after != "EC_OLD") {
            return fail("b104 fatal ec rc=" + std::to_string(ec.code) +
                        " changed=" + (ec_after != "EC_OLD" ? "1" : "0") +
                        " out=" + ec_text);
        }
        if (epk.code != 3 || epk_after != "EPK_OLD" ||
            declaration_after != "EC_OLD") {
            return fail("b104 fatal epk rc=" + std::to_string(epk.code) +
                        " epk_changed=" + (epk_after != "EPK_OLD" ? "1" : "0") +
                        " decl_changed=" +
                        (declaration_after != "EC_OLD" ? "1" : "0") +
                        " out=" + epk_text);
        }
        for (const std::string_view stage :
             {"ec: file=", "epk: file=", "link-image: startup="}) {
            if (ec_text.find(stage) != std::string::npos ||
                epk_text.find(stage) != std::string::npos) {
                return fail("b104 fatal ec/epk: 出现后续阶段日志 " +
                            std::string(stage));
            }
        }
    }
    return {};
}

// t2e 裁剪：每个依赖模块的平坦程序集（0x09）必须各自保留自己的 owner。
// 旧实现只挑一个全局 flat_tag，把其余模块的公开平坦方法按名塞进第一个
// 具名类，裸名调用按类方法不可见（ECL_10002）。这里两个模块各有一个同名
// 平坦方法，裁剪后必须仍分别属于 0x09E00001/0x09E00002，且两个平坦程序集
// 都保留（改名 __HIDDEN_TEMP_MOD__）。隐藏类方法仍按既有规则重归属到具名类。
Status test_t2e_prune_multi_flat_assemblies() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const auto add_assembly = [&](std::uint32_t tag, std::string_view name) {
        ast::Assembly assembly;
        assembly.tag = tag;
        assembly.attr = 0;
        assembly.base = 0;
        assembly.name = builder.intern(name);
        program.assemblies.push_back(assembly);
    };
    add_assembly(0x49E00001u, "具名类");
    add_assembly(0x49E00003u, "__ecmod0_c_49E00003");
    add_assembly(0x09E00001u, "__ecmod0_asm");
    add_assembly(0x09E00002u, "__ecmod1_asm");
    const auto add_method = [&](std::uint32_t tag, std::uint32_t owner,
                                std::string_view name) {
        ast::Method method;
        method.tag = tag;
        method.owner = owner;
        method.name = builder.intern(name);
        method.attr = 0x8u;
        program.methods.push_back(method);
    };
    add_method(0x04010001u, 0x09E00001u, "共享");
    add_method(0x04010002u, 0x09E00002u, "共享");
    add_method(0x04010003u, 0x49E00003u, "仅类");

    bind::ModuleImportResult result;
    result.preserved_tags = {0x49E00001u, 0x49E00003u, 0x09E00001u,
                             0x09E00002u, 0x04010001u, 0x04010002u,
                             0x04010003u};
    result.merged_method_tags = {0x04010001u, 0x04010002u, 0x04010003u};
    bind::ModuleDeclarationSymbols module0;
    module0.methods = {0x04010001u, 0x04010003u};
    module0.classes = {0x49E00001u};
    module0.flat_assembly = 0x09E00001u;
    bind::ModuleDeclarationSymbols module1;
    module1.methods = {0x04010002u};
    module1.flat_assembly = 0x09E00002u;
    result.module_declarations = {module0, module1};

    const bind::ModulePruneStats stats =
        bind::prune_module_implementations(program, result);
    if (stats.methods_dropped != 0) {
        return fail("t2e_prune_multi_flat: 公开平坦方法被裁剪 dropped=" +
                    std::to_string(stats.methods_dropped));
    }
    const auto find_method = [&](std::uint32_t tag) -> const ast::Method* {
        for (const ast::Method& method : program.methods) {
            if (method.tag == tag) return &method;
        }
        return nullptr;
    };
    const ast::Method* flat0 = find_method(0x04010001u);
    const ast::Method* flat1 = find_method(0x04010002u);
    const ast::Method* hidden = find_method(0x04010003u);
    if (flat0 == nullptr || flat1 == nullptr || hidden == nullptr) {
        return fail("t2e_prune_multi_flat: 裁剪后方法丢失");
    }
    if (flat0->owner != 0x09E00001u || flat1->owner != 0x09E00002u) {
        return fail("t2e_prune_multi_flat: 平坦方法被改归属 owner=0x" +
                    std::to_string(flat0->owner) + "/0x" +
                    std::to_string(flat1->owner));
    }
    if ((flat0->attr & 0x80u) == 0 || (flat1->attr & 0x80u) == 0) {
        return fail("t2e_prune_multi_flat: 公开声明未改成 19B 声明桩");
    }
    if (hidden->owner == 0x49E00003u ||
        hidden->owner != 0x49E00001u) {
        return fail("t2e_prune_multi_flat: 隐藏类方法未重归属到具名类 owner=0x" +
                    std::to_string(hidden->owner));
    }
    const auto find_assembly =
        [&](std::uint32_t tag) -> const ast::Assembly* {
        for (const ast::Assembly& assembly : program.assemblies) {
            if (assembly.tag == tag) return &assembly;
        }
        return nullptr;
    };
    const ast::Assembly* asm0 = find_assembly(0x09E00001u);
    const ast::Assembly* asm1 = find_assembly(0x09E00002u);
    if (asm0 == nullptr || asm1 == nullptr) {
        return fail("t2e_prune_multi_flat: 某个模块的平坦程序集被丢弃");
    }
    if (asm0->methods.count != 1 || asm1->methods.count != 1 ||
        program.methods[asm0->methods.begin].tag != 0x04010001u ||
        program.methods[asm1->methods.begin].tag != 0x04010002u) {
        return fail("t2e_prune_multi_flat: 平坦程序集方法区间不正确");
    }
    if (ast::string_at(program, asm0->name) != "__HIDDEN_TEMP_MOD__" ||
        ast::string_at(program, asm1->name) != "__HIDDEN_TEMP_MOD__") {
        return fail("t2e_prune_multi_flat: 平坦程序集未改名");
    }
    return {};
}

// 根因 B：窗口程序集（0x19）成员是消费者自己声明的变量。导入模块时
// add_public_mapping 的 declared_tags 门控必须收录这些 TAG，否则模块内部
// 成员 TAG 与窗口成员 TAG 数值相撞时，消费者窗口成员引用会被错误改指
// （ECL_10008/10044）。
Status test_t2e_window_member_declared_tags() {
    ast::Program consumer;
    ast::AstBuilder builder(consumer.arena);
    ast::VarDecl member;
    member.tag = 0x15010018u;
    member.type = 0x80000004u;
    member.name = builder.intern("窗口成员");
    consumer.vars.push_back(member);
    ast::Assembly assembly;
    assembly.tag = 0x19E00001u;
    assembly.attr = 0x52E00001u;
    assembly.name = builder.intern("窗口程序集");
    assembly.members = {0, 1};
    consumer.assemblies.push_back(assembly);

    const bind::module_import_detail::ConsumerDeclarations declarations =
        bind::module_import_detail::build_consumer_declarations(consumer, 0);
    if (declarations.declared_tags.find(0x15010018u) ==
        declarations.declared_tags.end()) {
        return fail("t2e_window_member: 窗口程序集成员 TAG 未登记 declared_tags");
    }
    if (declarations.declared_tags.find(0x19E00001u) ==
        declarations.declared_tags.end()) {
        return fail("t2e_window_member: 窗口程序集 TAG 未登记 declared_tags");
    }
    return {};
}

// ---------- 2026-12-19 错误代码对拍批次 ----------
// 故意构造的错误程序：ECL 报错而 ecxx 曾放行/报错不准的用例回归。
// 证据：tmp/errprobe（对拍探针），黄金标准 D:\e\ecl 1.2.5.7。
Status errprobe_run_check(
    const char* name,
    const std::vector<std::pair<std::string, std::string>>& files,
    int expect_rc, const std::vector<std::string>& must_contain,
    const std::vector<std::string>& must_not_contain = {}) {
    std::vector<std::pair<std::string, std::string>> all;
    all.push_back({"配置.config.json", w10b_config(name)});
    all.insert(all.end(), files.begin(), files.end());
    std::string directory;
    if (auto status = w10b_make_project(all, directory); !status.ok()) {
        return status;
    }
    const CliResult result = run_cli({"check", directory});
    remove_directory_tree(directory);
    const std::string combined = result.out + result.err;
    if (result.code != expect_rc) {
        return fail(std::string(name) + ": rc=" +
                    std::to_string(result.code) + " expect " +
                    std::to_string(expect_rc) + " out=" + combined);
    }
    for (const std::string& needle : must_contain) {
        if (combined.find(needle) == std::string::npos) {
            return fail(std::string(name) + ": missing " + needle +
                        " out=" + combined);
        }
    }
    for (const std::string& needle : must_not_contain) {
        if (combined.find(needle) != std::string::npos) {
            return fail(std::string(name) + ": unexpected " + needle +
                        " out=" + combined);
        }
    }
    return {};
}

std::pair<std::string, std::string> errprobe_main(const std::string& body) {
    return {"代码/main.static.e.txt",
            ".版本 2\n.支持库 krnln\n.程序集 main\n" + body};
}

Status test_errprobe_loop_and_index() {
    if (auto status = errprobe_run_check(
            "errprobe_break_outside",
            {errprobe_main(
                ".子程序 _启动子程序, 整数型\n    跳出循环 ()\n    返回 (0)\n")},
            1, {"ECL_10068", "只能在循环中使用"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_continue_outside",
            {errprobe_main(
                ".子程序 _启动子程序, 整数型\n    到循环尾 ()\n    返回 (0)\n")},
            1, {"ECL_10067", "只能在循环中使用"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_scalar_index_int",
            {errprobe_main(".子程序 _启动子程序, 整数型\n"
                           ".局部变量 a, 整数型\n"
                           "    标准输出 (, 到文本 (a [1]) ＋ 字符 (10))\n"
                           "    返回 (0)\n")},
            1, {"ECL_10031", "变量指定格式错误"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_scalar_index_text",
            {errprobe_main(".子程序 _启动子程序, 整数型\n"
                           ".局部变量 s, 文本型\n"
                           "    标准输出 (, s [1])\n"
                           "    返回 (0)\n")},
            1, {"ECL_10031"}); !status.ok()) {
        return status;
    }
    // 正例：循环内控制、数组/字节集/结构数组成员下标合法；不可达方法
    // 中的循环外控制与标量下标 ECL 不检查（check rc=0）。
    if (auto status = errprobe_run_check(
            "errprobe_index_loop_ok",
            {errprobe_main(
                 ".子程序 never_called\n"
                 "    跳出循环 ()\n"
                 ".子程序 _启动子程序, 整数型\n"
                 ".局部变量 a, 整数型, , “3”\n"
                 ".局部变量 b, 字节集\n"
                 ".局部变量 i, 整数型\n"
                 "    a [1] ＝ 1\n"
                 "    标准输出 (, 到文本 (a [1]) ＋ 到文本 (b [1]) ＋ 字符 (10))\n"
                 "   .计次循环首 (3, i)\n"
                 "       跳出循环 ()\n"
                 "   .计次循环尾 ()\n"
                 "    返回 (0)\n"),
             {"自定义类型.e.txt", ".版本 2\n.数据类型 带数组\n.成员 v, 整数型, , “2”\n"},
             {"代码/more.e.txt", ".版本 2\n.支持库 krnln\n.程序集 more\n"
              ".子程序 f\n.参数 p, 带数组, 参考\n    p.v [1] ＝ 2\n"}},
            0, {"errors=0"}, {"ECL_10031", "ECL_10067", "ECL_10068"}); !status.ok()) {
        return status;
    }
    return {};
}

Status test_errprobe_dead_loop_and_loops() {
    if (auto status = errprobe_run_check(
            "errprobe_dead_loop",
            {errprobe_main(".子程序 _启动子程序, 整数型\n"
                           "   .判断循环首 (真)\n"
                           "       标准输出 (, “x”)\n"
                           "   .判断循环尾 ()\n"
                           "    返回 (0)\n")},
            1, {"ECL_10064", "发现死循环代码"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_dead_loop_const_false_break",
            {errprobe_main(".子程序 _启动子程序, 整数型\n"
                           "   .判断循环首 (1 ＝ 1)\n"
                           "       .如果 (假)\n"
                           "           跳出循环 ()\n"
                           "       .如果结束\n"
                           "   .判断循环尾 ()\n"
                           "    返回 (0)\n")},
            1, {"ECL_10064"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_dead_loop_return_ok",
            {errprobe_main(".子程序 _启动子程序, 整数型\n"
                           "   .判断循环首 (真)\n"
                           "       返回 (0)\n"
                           "   .判断循环尾 ()\n"
                           "    返回 (0)\n")},
            0, {"errors=0"}, {"ECL_10064"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_loop_head_extra",
            {errprobe_main(".子程序 _启动子程序, 整数型\n"
                           ".局部变量 i, 整数型\n"
                           "   .变量循环首 (1, 10, 1, i, 5)\n"
                           "   .变量循环尾 ()\n"
                           "    返回 (0)\n")},
            1, {"ECL_10045", "变量循环首"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_copy_array_mismatch",
            {errprobe_main(".子程序 _启动子程序, 整数型\n"
                           ".局部变量 a, 整数型, , “0”\n"
                           ".局部变量 b, 文本型, , “0”\n"
                           "    复制数组 (a, b)\n"
                           "    返回 (0)\n")},
            1, {"ECL_10044", "数组"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_chain_literal",
            {errprobe_main(".子程序 _启动子程序, 整数型\n"
                           "    连续赋值 (1, 2)\n"
                           "    返回 (0)\n")},
            1, {"ECL_10051", "连续赋值"}); !status.ok()) {
        return status;
    }
    return {};
}

Status test_errprobe_assign_return_compare() {
    if (auto status = errprobe_run_check(
            "errprobe_assign_call",
            {errprobe_main(".子程序 f, 整数型\n    返回 (1)\n"
                           ".子程序 _启动子程序, 整数型\n"
                           "    f () ＝ 2\n    返回 (0)\n")},
            1, {"ECL_10051"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_assign_void_call",
            {errprobe_main(".子程序 f\n    标准输出 (, “x”)\n"
                           ".子程序 _启动子程序, 整数型\n"
                           "    f () ＝ 2\n    返回 (0)\n")},
            1, {"ECL_10066"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_assign_literal",
            {errprobe_main(".子程序 _启动子程序, 整数型\n"
                           "    1 ＝ 2\n    返回 (0)\n")},
            1, {"ECL_10051"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_return_multi",
            {errprobe_main(".子程序 f, 整数型\n    返回 (1, 2)\n"
                           ".子程序 _启动子程序, 整数型\n"
                           "    f ()\n    返回 (0)\n")},
            1, {"ECL_10045", "返回"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_compare_both_literals",
            {errprobe_main(".子程序 _启动子程序, 整数型\n"
                           ".局部变量 b, 逻辑型\n"
                           "    b ＝ (1 ＝ “x”)\n    返回 (0)\n")},
            1, {"ECL_10075"}, {"ECL_10044"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_compare_const_literal",
            {{"常量.e.txt", ".版本 2\n.常量 c, “1”\n"},
             errprobe_main(".子程序 _启动子程序, 整数型\n"
                           ".局部变量 b, 逻辑型\n"
                           "    b ＝ (#c ＝ “x”)\n    返回 (0)\n")},
            1, {"ECL_10075"}, {"ECL_10044"}); !status.ok()) {
        return status;
    }
    // 一侧变量仍 10044（不是 10075）。
    if (auto status = errprobe_run_check(
            "errprobe_compare_var_mismatch",
            {errprobe_main(".子程序 _启动子程序, 整数型\n"
                           ".局部变量 i, 整数型\n"
                           ".局部变量 s, 文本型\n"
                           ".局部变量 b, 逻辑型\n"
                           "    b ＝ (i ＝ s)\n    返回 (0)\n")},
            1, {"ECL_10044"}, {"ECL_10075"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_if_two_args",
            {errprobe_main(".子程序 _启动子程序, 整数型\n"
                           ".如果 (真, 假)\n    标准输出 (, “a”)\n"
                           ".如果结束\n    返回 (0)\n")},
            1, {"ECL_10045", "如果"}); !status.ok()) {
        return status;
    }
    return {};
}

Status test_errprobe_decl_codes() {
    if (auto status = errprobe_run_check(
            "errprobe_dup_param",
            {errprobe_main(".子程序 f, 整数型\n.参数 a, 整数型\n"
                           ".参数 a, 整数型\n    返回 (a)\n"
                           ".子程序 _启动子程序, 整数型\n    f (1)\n    返回 (0)\n")},
            1, {"ECL_10137", "另一参数重名"}, {"ECL_10138"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_dup_asm_var",
            {errprobe_main(".程序集变量 g, 整数型\n.程序集变量 g, 文本型\n"
                           ".子程序 _启动子程序, 整数型\n    g ＝ 1\n    返回 (0)\n")},
            1, {"ECL_10135", "程序集变量名称"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_dup_const",
            {{"常量.e.txt", ".版本 2\n.常量 c, “1”\n.常量 c, “2”\n"},
             errprobe_main(".子程序 _启动子程序, 整数型\n"
                           "    标准输出 (, #c)\n    返回 (0)\n")},
            1, {"ECL_10133", "常量或资源名称"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_dup_local",
            {errprobe_main(".子程序 _启动子程序, 整数型\n"
                           ".局部变量 a, 整数型\n.局部变量 a, 整数型\n"
                           "    返回 (0)\n")},
            1, {"ECL_10138"}); !status.ok()) {
        return status;
    }
    return {};
}

Status test_errprobe_not_found_codes() {
    if (auto status = errprobe_run_check(
            "errprobe_undef_var",
            {errprobe_main(".子程序 _启动子程序, 整数型\n"
                           "    标准输出 (, 到文本 (不存在变量))\n    返回 (0)\n")},
            1, {"ECL_30", "找不到指定的变量名称"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_undef_member",
            {errprobe_main(".子程序 _启动子程序, 整数型\n"
                           ".局部变量 a, 整数型\n"
                           "    标准输出 (, 到文本 (a.不存在))\n    返回 (0)\n")},
            1, {"ECL_34", "找不到指定的对象成员名称"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_undef_member_cmd",
            {{"代码/盒.class.e.txt",
              ".版本 2\n.支持库 krnln\n.程序集 盒\n.程序集变量 v, 整数型\n"
              ".子程序 取, 整数型, 公开\n    返回 (v)\n"},
             errprobe_main(".子程序 _启动子程序, 整数型\n"
                           ".局部变量 c, 盒\n    c.不存在 ()\n    返回 (0)\n")},
            1, {"ECL_36", "找不到指定的对象成员命令名称"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_undef_call",
            {errprobe_main(".子程序 _启动子程序, 整数型\n"
                           "    不存在的方法 ()\n    返回 (0)\n")},
            1, {"ECL_37", "命令／子程序／Dll命令调用名称"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_undef_const",
            {errprobe_main(".子程序 _启动子程序, 整数型\n"
                           "    标准输出 (, 到文本 (#不存在))\n    返回 (0)\n")},
            1, {"ECL_55", "找不到指定的常量名称"}); !status.ok()) {
        return status;
    }
    return {};
}

Status test_errprobe_override_startup_recursion() {
    const char* kBase =
        ".版本 2\n.支持库 krnln\n.程序集 基\n"
        ".子程序 取, 整数型, 公开\n.参数 a, 整数型\n    返回 (a)\n";
    if (auto status = errprobe_run_check(
            "errprobe_override_mismatch",
            {{"代码/基.class.e.txt", kBase},
             {"代码/派.class.e.txt",
              ".版本 2\n.支持库 krnln\n.程序集 派\n.继承 基\n"
              ".子程序 取, 文本型, 公开\n.参数 a, 整数型\n    返回 (“x”)\n"},
             errprobe_main(".子程序 _启动子程序, 整数型\n"
                           ".局部变量 d, 派\n    d.取 (1)\n    返回 (0)\n")},
            1, {"ECL_10117", "调用定义格式却不相同"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_override_same_ok",
            {{"代码/基.class.e.txt", kBase},
             {"代码/派.class.e.txt",
              ".版本 2\n.支持库 krnln\n.程序集 派\n.继承 基\n"
              ".子程序 取, 整数型, 公开\n.参数 b, 整数型\n    返回 (b ＋ 1)\n"},
             errprobe_main(".子程序 _启动子程序, 整数型\n"
                           ".局部变量 d, 派\n    d.取 (1)\n    返回 (0)\n")},
            0, {"errors=0"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_startup_ret",
            {errprobe_main(".子程序 _启动子程序, 文本型\n    返回 (“x”)\n")},
            1, {"ECL_10020", "启动子程序格式错误"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_startup_param",
            {errprobe_main(".子程序 _启动子程序, 整数型\n"
                           ".参数 a, 整数型\n    返回 (0)\n")},
            1, {"ECL_10020"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_struct_recursion",
            {{"自定义类型.e.txt",
              ".版本 2\n.数据类型 甲\n.成员 b, 乙\n.数据类型 乙\n.成员 a, 甲\n"},
             errprobe_main(".子程序 _启动子程序, 整数型\n"
                           ".局部变量 p, 甲\n    返回 (0)\n")},
            1, {"ECL_10017", "被递归嵌套定义"}); !status.ok()) {
        return status;
    }
    if (auto status = errprobe_run_check(
            "errprobe_inherit_cycle",
            {{"代码/甲.class.e.txt",
              ".版本 2\n.支持库 krnln\n.程序集 甲\n.继承 乙\n"
              ".程序集变量 x, 整数型\n"},
             {"代码/乙.class.e.txt",
              ".版本 2\n.支持库 krnln\n.程序集 乙\n.继承 甲\n"
              ".程序集变量 y, 整数型\n"},
             errprobe_main(".子程序 _启动子程序, 整数型\n    返回 (0)\n")},
            1, {"ECL_10113", "私有成员形成数据类型定义递归嵌套"}); !status.ok()) {
        return status;
    }
    return {};
}

// 2026-12-19 EPK 样本（程序类型 1000，`module_project=true`）：
// 导入模块公开类的声明桩/私有克隆继承链由模块导入合成，ECL 不在消费者
// 侧报 10117；消费者/模块自身源码类（不在 imported tags/类集合）的覆盖
// 签名不一致仍必须报 ECL_10117。
Status test_epk_imported_override_no_10117() {
    const auto build = [](ast::Program& program, bool local,
                          std::uint32_t& derived_method_tag) {
        C26AstHelpers ast(program);
        program.libraries.push_back(ast.builder.intern("krnln"));
        const auto add_assembly = [&](const char* name, std::uint32_t tag,
                                      std::uint32_t base) {
            ast::Assembly assembly;
            assembly.name = ast.builder.intern(name);
            assembly.tag = tag;
            assembly.base = base;
            assembly.members = ast::Range{0, 0};
            program.assemblies.push_back(assembly);
        };
        add_assembly("main", 0x09000001u, 0);
        const std::uint32_t base_tag = local ? 0x49020002u : 0x49E00002u;
        const std::uint32_t derived_tag = local ? 0x49020003u : 0x49138CABu;
        add_assembly(local ? "本地基" : "模块基", base_tag, 0);
        add_assembly(local ? "本地派" : "EDGE", derived_tag, base_tag);
        const auto add_method = [&](const char* name, std::uint32_t tag,
                                    std::uint32_t owner, std::uint32_t ret) {
            ast::Method method;
            method.name = ast.builder.intern(name);
            method.tag = tag;
            method.owner = owner;
            method.ret_type = ret;
            method.body = ast.block({ast.int_return()});
            program.methods.push_back(method);
        };
        add_method("_启动子程序", 0x04000001u, 0x09000001u, bind::kTypeInt);
        add_method("取数", local ? 0x04020002u : 0x04E00002u, base_tag,
                   bind::kTypeInt);
        derived_method_tag = local ? 0x04020003u : 0x04138C5Du;
        add_method("取数", derived_method_tag, derived_tag, bind::kTypeText);
    };
    {
        ast::Program program;
        std::uint32_t derived_method_tag = 0;
        build(program, false, derived_method_tag);
        bind::BindOptions options;
        options.source_name = "epk_imported_override.e";
        options.module_project = true;
        options.imported_method_tags = {derived_method_tag};
        options.imported_class_tags = {0x49138CABu, 0x49E00002u};
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("epk_imported_override: " +
                        checked.status().to_string());
        }
        if (checked.value().count("ECL_10117") != 0) {
            return fail("epk_imported_override: 导入模块类误报 10117: " +
                        c26_detail(checked.value()));
        }
    }
    {
        ast::Program program;
        std::uint32_t derived_method_tag = 0;
        build(program, true, derived_method_tag);
        bind::BindOptions options;
        options.source_name = "module_local_override.e";
        options.module_project = true;
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("module_local_override: " +
                        checked.status().to_string());
        }
        if (checked.value().count("ECL_10117") != 1) {
            return fail("module_local_override: 本地类覆盖不一致应报 1×10117: " +
                        c26_detail(checked.value()));
        }
    }
    return {};
}

// 2026-12-19 用户口径：程序集（类）重名判重区分来源形态——
// `.e` 输入每个声明有 TAG/记录空间、引用可确定目标，不报 10130（含本地
// 私有类 + 模块公开同名类、两模块公开同名类、本地重名）；文本工程无 TAG
// 无法消歧，同名必须报 ECL_10130（本地 + 模块公开克隆、本地重名）。
Status test_e_module_assembly_duplicate_loose() {
    const auto build = [](ast::Program& program, bool with_module_clone,
                          bool two_local) {
        C26AstHelpers ast(program);
        program.libraries.push_back(ast.builder.intern("krnln"));
        const auto add_assembly = [&](const char* name, std::uint32_t tag,
                                      std::uint32_t attr) {
            ast::Assembly assembly;
            assembly.name = ast.builder.intern(name);
            assembly.tag = tag;
            assembly.attr = attr;
            assembly.base = 0xFFFFFFFFu;
            assembly.members = ast::Range{0, 0};
            program.assemblies.push_back(assembly);
        };
        add_assembly("main", 0x09010000u, 0);
        add_assembly("类_SQL条件生成", 0x490CF623u, 0);  // 本地普通/私有类
        if (two_local) {
            add_assembly("类_SQL条件生成", 0x490CF624u, 0);
        }
        if (with_module_clone) {
            // 模块导入克隆的公开同名类（文本工程/导入克隆 TAG）。
            add_assembly("类_SQL条件生成", 0x4913DBB6u, 0);
        }
        ast::Method startup;
        startup.name = ast.builder.intern("_启动子程序");
        startup.tag = 0x04010000u;
        startup.owner = 0x09010000u;
        startup.ret_type = bind::kTypeInt;
        startup.body = ast.block({ast.int_return()});
        program.methods.push_back(startup);
    };
    {
        // `.e` 路径（程序类型 1000）：本地类 + 模块公开同名类不报 10130。
        ast::Program program;
        build(program, true, false);
        bind::BindOptions options;
        options.source_name = "epk_local_module_class.e";
        options.module_project = true;
        options.preserved_tags = {0x4913DBB6u};
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("e_local_module_class: " + checked.status().to_string());
        }
        if (checked.value().count("ECL_10130") != 0) {
            return fail("e_local_module_class: .e 路径不应报 10130: " +
                        c26_detail(checked.value()));
        }
    }
    {
        // `.e` 路径两个本地同名类：TAG 可确定目标，同样不报 10130。
        ast::Program program;
        build(program, false, true);
        bind::BindOptions options;
        options.source_name = "epk_local_dup_class.e";
        options.module_project = true;
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("e_local_dup_class: " + checked.status().to_string());
        }
        if (checked.value().count("ECL_10130") != 0) {
            return fail("e_local_dup_class: .e 路径不应报 10130: " +
                        c26_detail(checked.value()));
        }
    }
    {
        // 文本工程：本地类 + 模块公开同名类无 TAG 消歧 → ECL_10130。
        ast::Program program;
        build(program, true, false);
        bind::BindOptions options;  // source_name 为空 = 文本 AST
        options.module_project = true;
        options.preserved_tags = {0x4913DBB6u};
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("txt_local_module_class: " +
                        checked.status().to_string());
        }
        if (checked.value().count("ECL_10130") != 1) {
            return fail("txt_local_module_class: 文本工程应报 1×10130: " +
                        c26_detail(checked.value()));
        }
    }
    {
        // 文本工程两个本地同名类 → ECL_10130。
        ast::Program program;
        build(program, false, true);
        bind::BindOptions options;
        options.module_project = true;
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("txt_local_dup_class: " +
                        checked.status().to_string());
        }
        if (checked.value().count("ECL_10130") != 1) {
            return fail("txt_local_dup_class: 文本工程应报 1×10130: " +
                        c26_detail(checked.value()));
        }
    }
    return {};
}

// 2026-12-19（补充用户口径）：`.e` 同名程序集只有在 TAG 合法且能唯一
// 确定目标时才放行；TAG 缺失(0)/非法空间/空间基址/同组重复仍报 10130。
// ECL 探针（tmp/epk10130）：本地类 L_X + 模块导入声明桩 L_X 时，模块桩
// TAG 改 0 / 0x04 空间 / 0xFF / 改成本地类 TAG（或把 0x0C 记录 TAG 改 0）
// ECL 均 `-5 错误(10130): 发现重复的程序集名称“L_X”。`；TAG 合法唯一
//（0x09010001 + 0x49E00001）ECL rc=1 接受。
Status test_e_module_assembly_bad_tag_reports() {
    const auto run = [](const char* label, std::uint32_t local_tag,
                        std::uint32_t clone_tag, std::uint32_t expect_10130) {
        ast::Program program;
        C26AstHelpers ast(program);
        program.libraries.push_back(ast.builder.intern("krnln"));
        const auto add_assembly = [&](const char* name, std::uint32_t tag) {
            ast::Assembly assembly;
            assembly.name = ast.builder.intern(name);
            assembly.tag = tag;
            assembly.base = 0xFFFFFFFFu;
            assembly.members = ast::Range{0, 0};
            program.assemblies.push_back(assembly);
        };
        add_assembly("main", 0x09010000u);
        add_assembly("类_同名", local_tag);
        add_assembly("类_同名", clone_tag);
        ast::Method startup;
        startup.name = ast.builder.intern("_启动子程序");
        startup.tag = 0x04010000u;
        startup.owner = 0x09010000u;
        startup.ret_type = bind::kTypeInt;
        startup.body = ast.block({ast.int_return()});
        program.methods.push_back(startup);
        bind::BindOptions options;
        options.source_name = "bad_tag_dup.e";
        options.module_project = true;
        options.preserved_tags = {clone_tag};
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail(std::string("e_bad_tag ") + label + ": " +
                        checked.status().to_string());
        }
        const std::uint32_t got = checked.value().count("ECL_10130");
        if (got != expect_10130) {
            return fail(std::string("e_bad_tag ") + label + ": 10130=" +
                        std::to_string(got) + " expected=" +
                        std::to_string(expect_10130) + " detail=" +
                        c26_detail(checked.value()));
        }
        return Status{};
    };
    if (auto status = run("good_distinct", 0x490CF623u, 0x4913DBB6u, 0);
        !status.ok()) {
        return status;
    }
    if (auto status = run("clone_tag_zero", 0x490CF623u, 0u, 1);
        !status.ok()) {
        return status;
    }
    if (auto status = run("local_tag_zero", 0u, 0x4913DBB6u, 1);
        !status.ok()) {
        return status;
    }
    if (auto status = run("duplicate_tag", 0x4913DBB6u, 0x4913DBB6u, 1);
        !status.ok()) {
        return status;
    }
    if (auto status = run("method_space", 0x490CF623u, 0x04134567u, 1);
        !status.ok()) {
        return status;
    }
    if (auto status = run("space_base", 0x490CF623u, 0x49000000u, 1);
        !status.ok()) {
        return status;
    }
    return {};
}

// 2026-12-28：导入模块方法体是预编译代码，不属于消费者源码。exe 通路
// （check_returns_with_libraries）此前未像 check 那样把 imported_method_tags
// 从可达集合剔除，导致模块方法体内类型错误（如逻辑型局部被赋整数）在消费者
// 编译时报 ECL_10044；普通用户代码仍必须报。
Status test_imported_method_body_not_type_checked() {
    const auto build = [](ast::Program& program) {
        C26AstHelpers ast(program);
        ast::AstBuilder& builder = ast.builder;
        program.libraries.push_back(builder.intern("krnln"));
        const ast::StringId lb_name = builder.intern("lb");
        ast::VarDecl lb;
        lb.name = lb_name;
        lb.tag = 0x25000001u;
        lb.type = bind::kTypeBool;
        program.vars.push_back(lb);
        ast::Assembly main;
        main.name = builder.intern("main");
        main.tag = 0x09000001u;
        main.methods = ast::Range{0, 2};
        program.assemblies.push_back(main);

        // 模块方法体：逻辑型局部 ← 整数型字面量（若被检查即 10044）。
        ast::Ref lb_ref;
        lb_ref.kind = ast::RefKind::Variable;
        lb_ref.tag = lb.tag;
        lb_ref.bound = 1;
        lb_ref.name = lb_name;
        const ast::RefId lb_ref_id = builder.add_ref(lb_ref);
        ast::Expr lb_expr;
        lb_expr.kind = ast::ExprKind::RefExpr;
        lb_expr.ref = lb_ref_id;
        const ast::ExprId lb_expr_id = builder.add_expr(lb_expr);
        ast::Expr one;
        one.kind = ast::ExprKind::Literal;
        one.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
        one.value = 1;
        const ast::ExprId one_id = builder.add_expr(one);
        ast::Stmt assign;
        assign.kind = ast::StmtKind::Assign;
        assign.expr_a = lb_expr_id;
        assign.expr_b = one_id;
        const ast::StmtId assign_id = builder.add_stmt(assign);
        ast::Method imported;
        imported.name = builder.intern("模块方法");
        imported.tag = 0x04000002u;
        imported.owner = 0x09000001u;
        imported.ret_type = bind::kTypeInt;
        imported.locals = ast::Range{0, 1};
        imported.body = ast.block({assign_id, ast.int_return()});
        program.methods.push_back(imported);

        // 消费者启动方法调用该模块方法，使其进入可达集合。
        ast::Ref call_ref;
        call_ref.kind = ast::RefKind::Method;
        call_ref.lib = 0xFFFEu;
        call_ref.tag = imported.tag;
        call_ref.bound = 1;
        call_ref.name = imported.name;
        const ast::RefId call_ref_id = builder.add_ref(call_ref);
        ast::Stmt call;
        call.kind = ast::StmtKind::CallStmt;
        call.ref = call_ref_id;
        const ast::StmtId call_id = builder.add_stmt(call);
        ast::Method startup;
        startup.name = builder.intern("_启动子程序");
        startup.tag = 0x04000001u;
        startup.owner = 0x09000001u;
        startup.ret_type = bind::kTypeInt;
        startup.body = ast.block({call_id, ast.int_return()});
        program.methods.push_back(startup);
    };

    // 导入方法：check 与 exe 通路都不报 10044。
    {
        ast::Program program;
        build(program);
        bind::BindOptions options;
        options.source_name = "imported_method_body.e";
        options.imported_method_tags = {0x04000002u};
        auto checked = bind::check_bound_program(program, options);
        if (!checked.ok()) {
            return fail("imported_method_body check: " +
                        checked.status().to_string());
        }
        if (checked.value().count("ECL_10044") != 0) {
            return fail("imported_method_body check: 导入方法不应报 10044: " +
                        c26_detail(checked.value()));
        }
        bind::BindResult exe_checked;
        bind::check_returns_with_libraries(program, options, exe_checked);
        if (exe_checked.count("ECL_10044") != 0 ||
            exe_checked.stats.errors != 0) {
            return fail("imported_method_body exe: 导入方法不应报 10044: " +
                        c26_detail(exe_checked));
        }
    }
    // 对照：同一方法不是导入方法时（普通用户代码），10044 照常报。
    {
        ast::Program program;
        build(program);
        bind::BindOptions options;
        options.source_name = "user_method_body.e";
        bind::BindResult exe_checked;
        bind::check_returns_with_libraries(program, options, exe_checked);
        if (exe_checked.count("ECL_10044") != 1) {
            return fail("user_method_body exe: 普通方法应报 1×10044: " +
                        c26_detail(exe_checked));
        }
    }
    return {};
}

constexpr TestCase kW10DTests[] = {
    // t2e 模块裁剪：多模块平坦程序集各自保留 / 窗口成员 TAG 登记。
    {"t2e_prune_multi_flat_assemblies", TestGroup::kAst,
     &test_t2e_prune_multi_flat_assemblies},
    {"t2e_window_member_declared_tags", TestGroup::kAst,
     &test_t2e_window_member_declared_tags},
    {"c95_generic_assign_10051", TestGroup::kEmit,
     &test_c95_generic_assign_10051},
    {"valid", TestGroup::kEmit, &test_w10d_valid},
    {"counts", TestGroup::kEmit, &test_w10d_counts},
    {"ref_array", TestGroup::kEmit, &test_w10d_ref_array},
    // W11：返回值检查（与 W10D 同属严格绑定检查，共用运行段）。
    {"w11_return_type", TestGroup::kEmit, &test_w11_return_type},
    {"w11_return_complete", TestGroup::kEmit, &test_w11_return_complete},
    // W11 剩余：实参类型矩阵 / 数组·参考·void / 用户方法·库命令·DLL。
    {"w11_type_args_conversion", TestGroup::kEmit,
     &test_w11_type_args_conversion},
    // ECL 1.2.5.7 控制上下文类型检查：条件/数组下标/循环头（负例+正例）
    // 与未写类型参数=整数型（tmp/calib/probes 校准）。
    {"ecl_ctrl_context_checks", TestGroup::kEmit,
     &test_ecl_ctrl_context_checks},
    {"ecl_ctrl_context_legal", TestGroup::kEmit,
     &test_ecl_ctrl_context_legal},
    // 省略循环变量（ECL 接受）：txt 与 t2e 后 `.e` 均 0 错误；edge.e 回归。
    {"ecl_loop_var_empty_omit", TestGroup::kEmit,
     &test_ecl_loop_var_empty_omit},
    // ECL 10048：循环块头必填参数（次数/起始值/目标值/递增值）省略。
    {"ecl_loop_head_omit_10048", TestGroup::kEmit,
     &test_ecl_loop_head_omit_10048},
    {"ecl_loop_head_omit_legal", TestGroup::kEmit,
     &test_ecl_loop_head_omit_legal},
    // D：`.判断` 后续分支条件须逻辑型（10044）。
    {"ecl_judge_branch_10044", TestGroup::kEmit,
     &test_ecl_judge_branch_10044},
    // D：条件块头空条件 10048（块名对应）+ `.判断` 多空分支只报 1 条 +
    // `.循环判断首 ()` 空头放行。
    {"ecl_cond_empty_10048", TestGroup::kEmit, &test_ecl_cond_empty_10048},
    // A：库命令可省略性 = ARG_INFO.state bit1（不是 bit0）。
    {"lib_optional_bit1", TestGroup::kEmit, &test_lib_optional_bit1},
    // B/C：DLL 参数 `可空` 不放松必填 + 用户多空必填只报一条取最后。
    {"dll_optional_user_empty", TestGroup::kEmit,
     &test_dll_optional_and_user_empty_10056},
    {"ecl_untyped_param_arg", TestGroup::kEmit,
     &test_ecl_untyped_param_arg},
    {"w11_type_args_forms", TestGroup::kEmit, &test_w11_type_args_forms},
    // C22-1：check 通路组件型实参/赋值/返回精确类型校验（ECL 10044）。
    {"w22_component_arg_type_check", TestGroup::kEmit,
     &test_w22_component_arg_type_check},
    {"w22_component_assign_return_check", TestGroup::kEmit,
     &test_w22_component_assign_return_check},
    // C24-5：DLL 组件类型 10057/10053 提前到 bind/check（.e/txt 共用）。
    {"c24_dll_component_params", TestGroup::kEmit,
     &test_c24_dll_component_params},
    // C25-3：`.e` 直接 exe 通路接入 10057/10053 + 模块记录区间跳过。
    {"c25_exe_dll_component_params", TestGroup::kEmit,
     &test_c25_exe_dll_component_params},
    {"w11_type_lib_and_dll", TestGroup::kEmit, &test_w11_type_lib_and_dll},
    // W40：调用参数检查可达性门控（不可达方法不报，可达方法仍拒绝）。
    {"w40_unreachable_arg_gate", TestGroup::kEmit,
     &test_w40_unreachable_arg_gate},
    // W30：显式常量 TAG（ECL -5 / 10040）诊断，合法 TAG 不误伤。
    {"w30_fix_explicit_tag", TestGroup::kEmit, &test_w30_fix_explicit_tag},
    // R14-6：严格 t2e 原 TAG 歧义裁决。
    {"r14_tag_bind_method", TestGroup::kEmit, &test_r14_tag_bind_method},
    {"r14_tag_bind_constant", TestGroup::kEmit, &test_r14_tag_bind_constant},
    {"r14_tag_bind_duplicate_tag_still_ambiguous", TestGroup::kEmit,
     &test_r14_tag_bind_duplicate_tag_still_ambiguous},
    // R17-2：模块 SubPtr 旧 TAG 按名唯一回绑（保持 kind/bound）。
    {"r17_subptr_rebind", TestGroup::kEmit, &test_r17_subptr_rebind},
    // 用户决策（2026-12-16）：`ec` 模块工程允许把 0x500 旧方法 TAG 回绑到
    // 0x0C 记录区间内的 19B 声明桩（目标可确定）；check/exe 保持拒绝。
    {"module_stub_rebind_only_for_ec", TestGroup::kEmit,
     &test_module_stub_rebind_only_for_ec},
    // C27-2：变量声明类型码 0 按 ECL 视为整数型（10044 保真）与负例。
    {"c27_type_zero_int_10044", TestGroup::kEmit,
     &test_c27_type_zero_int_10044},
    {"c27_type_zero_int_negative", TestGroup::kEmit,
     &test_c27_type_zero_int_negative},
    {"c28_member_type_zero_int", TestGroup::kEmit,
     &test_c28_member_type_zero_int},
    // C33-2/C40-1：同一 `.e` 的 check/exe 消费者诊断口径一致
    // （10008/10006/10128/10134/DECL_DUPLICATE），exe 不得进入 codegen 才报。
    {"r33_check_exe_dangling_member_10008", TestGroup::kEmit,
     &test_r33_check_exe_dangling_member_10008},
    {"r33_check_exe_local_derived_dangling_member", TestGroup::kEmit,
     &test_r33_check_exe_local_derived_dangling_member},
    {"r33_check_exe_module_bare_10006", TestGroup::kEmit,
     &test_r33_check_exe_module_bare_10006},
    {"r33_check_exe_module_original_tag_10008", TestGroup::kEmit,
     &test_r33_check_exe_module_original_tag_10008},
    {"r33_check_exe_duplicate_method", TestGroup::kEmit,
     &test_r33_check_exe_duplicate_method},
    {"r33_check_exe_duplicate_global", TestGroup::kEmit,
     &test_r33_check_exe_duplicate_global},
    {"r33_cross_method_local_tag_scope", TestGroup::kEmit,
     &test_r33_cross_method_local_tag_scope},
    // B124：同名类型的旧 TAG（0x500 符号名别名）与声明 TAG 在检查期归
    // 一；无别名仍报 10044。
    {"b124_type_code_alias_assignment", TestGroup::kEmit,
     &test_b124_type_code_alias_assignment},
    // T16：消费者导入坏 `.ec`（模块方法体祖先成员引用）→ 10006/10008；
    // 合法模块（继承方法调用）不得新增诊断。
    {"t16_imported_ancestor_bare_10006", TestGroup::kEmit,
     &test_t16_imported_ancestor_bare_10006},
    {"t16_imported_ancestor_explicit_10008", TestGroup::kEmit,
     &test_t16_imported_ancestor_explicit_10008},
    {"t16_imported_ancestor_legal_ok", TestGroup::kEmit,
     &test_t16_imported_ancestor_legal_ok},
    // B101：导入模块名称连接在 txt / 0x0C 内联 / 非公开类 / ec 写侧四条
    // 通路的补扫。
    {"b101_txt_imported_bare_10006", TestGroup::kEmit,
     &test_b101_txt_imported_bare_10006},
    {"b101_txt_imported_explicit_10008", TestGroup::kEmit,
     &test_b101_txt_imported_explicit_10008},
    {"b101_e_inline_imported_link", TestGroup::kEmit,
     &test_b101_e_inline_imported_link},
    {"b101_imported_private_class_10006", TestGroup::kEmit,
     &test_b101_imported_private_class_10006},
    {"b101_ec_bad_module_dep_rejected", TestGroup::kEmit,
     &test_b101_ec_bad_module_dep_rejected},
    // C40-1：重复声明 ECL 码（10128/10134/10131）与 C40-2 方法级变量类型。
    {"r33_duplicate_method_code_10128", TestGroup::kEmit,
     &test_r33_duplicate_method_code_10128},
    {"r33_duplicate_global_code_10134", TestGroup::kEmit,
     &test_r33_duplicate_global_code_10134},
    {"r33_duplicate_dll_code_10131", TestGroup::kEmit,
     &test_r33_duplicate_dll_code_10131},
    // B104：公开导出/跨模块同名的 DLL/类型进入消费者声明表 → 10131/10129。
    // 用户决策（2026-12-03）：DLL 纯名字判重，裸模块记录/本地+导入同名也报。
    {"b100r8_imported_dll_duplicate_scope", TestGroup::kEmit,
     &test_b100r8_imported_dll_duplicate_scope},
    // 用户决策（2026-12-03 最终口径）：模块导入/导出的 DLL（含 0x0C
    // 记录桩、flag=0x4）一律不参与消费者全局判重。
    {"dll_name_uniqueness_module_imports_excluded", TestGroup::kEmit,
     &test_dll_name_uniqueness_module_imports_excluded},
    // 用户决策（2026-12-03）：DLL 命令与本地子程序同名报
    // DECL_DLL_METHOD_DUPLICATE。
    {"dll_method_name_uniqueness", TestGroup::kEmit,
     &test_dll_method_name_uniqueness},
    // 用户决策（2026-12-03 最终口径）：模块公开/私有 DLL 均不参与全局判重。
    {"module_dll_excluded_from_global_names", TestGroup::kEmit,
     &test_module_dll_excluded_from_global_names},
    // 用户补充修正（2026-12-03）：类成员方法不属于子程序，不触发交叉同名；
    // 普通/事件子程序仍触发。
    {"class_method_dll_name_uniqueness", TestGroup::kEmit,
     &test_class_method_dll_name_uniqueness},
    // 用户决策（2026-12-03 追加）：DLL 调用参数严格匹配、不回退；
    // 多同名 DLL 按签名唯一选择/歧义/参数错误。
    {"dll_call_strict_signature", TestGroup::kEmit,
     &test_dll_call_strict_signature},
    // 用户决策（2026-12-16）：易模块工程导入的依赖模块同名 DLL 不属于
    // 本工程重复（ECL `main_fix.e` 接受）；本地同名两条照报 10131。
    {"module_project_imported_dll_same_name_ok", TestGroup::kEmit,
     &test_module_project_imported_dll_same_name_ok},
    {"module_project_local_dll_duplicate_reports", TestGroup::kEmit,
     &test_module_project_local_dll_duplicate_reports},
    // 用户补充（2026-12-16）：模块导入同名 DLL 的调用侧——文本工程按名
    // 多候选报歧义；`.e` TAG 已绑定正常放行。
    {"module_imported_dll_call_ambiguous", TestGroup::kEmit,
     &test_module_imported_dll_call_ambiguous},
    {"b104_duplicate_type_code_10129", TestGroup::kEmit,
     &test_b104_duplicate_type_code_10129},
    // B100-R8 Q4：模块导入的同名同签名多候选绑定第一个（本地仍报歧义）。
    {"b100r8_imported_method_duplicate_first", TestGroup::kEmit,
     &test_b100r8_imported_method_duplicate_first},
    // B101：跨模块取最后模块 / 同模块取第一个 / 本地常量优先 /
    // 导入重复常量不误报（本地重复仍报）/ 空数据类型 ECL_10013。
    {"b101_cross_module_method_last", TestGroup::kEmit,
     &test_b101_cross_module_method_last},
    {"b101_same_module_duplicate_first", TestGroup::kEmit,
     &test_b101_same_module_duplicate_first},
    {"b101_local_beats_module_const", TestGroup::kEmit,
     &test_b101_local_beats_module_const},
    {"b101_imported_dup_const_scope", TestGroup::kEmit,
     &test_b101_imported_dup_const_scope},
    {"b101_empty_type_10013", TestGroup::kEmit,
     &test_b101_empty_type_10013},
    {"r33_cross_method_local_tag_type", TestGroup::kEmit,
     &test_r33_cross_method_local_tag_type},
    // C40-2b：check_returns / 文本绑定期 expr_type 的方法级变量作用域。
    {"r33_check_returns_method_scope", TestGroup::kEmit,
     &test_r33_check_returns_method_scope},
    {"r33_text_bind_method_scope", TestGroup::kEmit,
     &test_r33_text_bind_method_scope},
    // C40-3：字节集成员数组多级下标（多维合法；1 维元素取字节拒绝；动态不报）。
    {"c40_bin_member_array_multi_dim_ok", TestGroup::kEmit,
     &test_c40_bin_member_array_multi_dim_ok},
    {"c40_bin_member_array_double_index", TestGroup::kEmit,
     &test_c40_bin_member_array_double_index},
    {"c40_bin_member_array_dynamic_ok", TestGroup::kEmit,
     &test_c40_bin_member_array_dynamic_ok},
    // B100：通用型数组上的数组命令（10050/10051）+ 反例不误报。
    {"b100_generic_array_commands", TestGroup::kEmit,
     &test_b100_generic_array_commands},
    // B107：插入成员/删除成员 常量位置 <1（10088/10089）在 check 提前。
    {"b107_member_position_const_lt_one", TestGroup::kEmit,
     &test_b107_member_position_const_lt_one},
    // B100-R3 Q3：数组目标形参的“直接变量”判据（标量/元素/字面量 10050，
    // 取数组成员数 字面量 10051）+ 具体类型数组反例不误报。
    {"b100r3_q3_direct_array_target", TestGroup::kEmit,
     &test_b100r3_q3_direct_array_target},
    // B100-R4 Q1：bit16 数值算术临时表达式收窄（#57/#54/#171）、
    // #669/#670 10157/10159 优先级、#203 是否为空 10073/10074/10051，
    // 以及 bit3 严格判据不回归。
    {"b100r4_q1_bit16_expr_ok", TestGroup::kEmit,
     &test_b100r4_q1_bit16_expr_ok},
    {"b100r4_q1_bit16_expr_reject", TestGroup::kEmit,
     &test_b100r4_q1_bit16_expr_reject},
    {"b100r4_q1_bit3_regression", TestGroup::kEmit,
     &test_b100r4_q1_bit3_regression},
    {"b100r4_q1_swap_precedence", TestGroup::kEmit,
     &test_b100r4_q1_swap_precedence},
    {"b100r4_q1_ismissing_rules", TestGroup::kEmit,
     &test_b100r4_q1_ismissing_rules},
    // B100-R4 Q2/Q3：取命令行 #64 的 10052（码/文案/5 类判据）与
    // 结构 0x41 / 类 0x49 运算符（结构拒绝、类放行）。
    {"b100r4_q2_cmdline_10052", TestGroup::kEmit,
     &test_b100r4_q2_cmdline_10052},
    {"b100r4_q2_cmdline_other_forms", TestGroup::kEmit,
     &test_b100r4_q2_cmdline_other_forms},
    {"b100r4_q3_struct_class_operators", TestGroup::kEmit,
     &test_b100r4_q3_struct_class_operators},
    {"b100r4_q3_struct_basic", TestGroup::kEmit,
     &test_b100r4_q3_struct_basic},
    // B100-R5 Q1/Q3/Q4：比较运算符（10080/10044/数组/≈）、`＋` 左派发与
    // 右源类型、枚举库类型方向、数值运算符右优先、布尔自增回归。
    {"b100r5_q3_compare_composite", TestGroup::kEmit,
     &test_b100r5_q3_compare_composite},
    {"b100r5_q3_compare_direction", TestGroup::kEmit,
     &test_b100r5_q3_compare_direction},
    {"b100r5_q3_compare_array", TestGroup::kEmit,
     &test_b100r5_q3_compare_array},
    {"b100r5_q3_compare_approx", TestGroup::kEmit,
     &test_b100r5_q3_compare_approx},
    {"b100r5_q3_compare_handles_ok", TestGroup::kEmit,
     &test_b100r5_q3_compare_handles_ok},
    // B100-R6 Q4：`＋` 数组 10044（右数组优先）、数值立即量＋对象 10072、
    // 语句型/子程序指针与数值比较 10044、子程序指针关系比较 10076。
    {"b100r6_q4_add_array", TestGroup::kEmit, &test_b100r6_q4_add_array},
    {"b100r6_q4_add_literal_array", TestGroup::kEmit,
     &test_b100r6_q4_add_literal_array},
    {"b100r6_q4_add_literal_object", TestGroup::kEmit,
     &test_b100r6_q4_add_literal_object},
    {"b100r6_q4_compare_handles_mismatch", TestGroup::kEmit,
     &test_b100r6_q4_compare_handles_mismatch},
    {"b100r6_q4_compare_subptr_relational", TestGroup::kEmit,
     &test_b100r6_q4_compare_subptr_relational},
    // B100-R7 Q1/Q2：字面量数组比较按字节集值；exe <txt dir> 窗口事件根。
    {"b100r7_cmp_literal_array_byteset", TestGroup::kEmit,
     &test_b100r7_cmp_literal_array_byteset},
    {"b100r7_cmp_literal_array_vs_array", TestGroup::kEmit,
     &test_b100r7_cmp_literal_array_vs_array},
    {"b100r7_cmp_text_literal_array", TestGroup::kEmit,
     &test_b100r7_cmp_text_literal_array},
    {"b100r7_cmp_literal_array_scalar", TestGroup::kEmit,
     &test_b100r7_cmp_literal_array_scalar},
    // B100-R8 Q2/Q5：`{}` 定型为整数型数组、字面量数组显示名、
    // 数组常数 10082、文本/空/双精度字面量数组 `＋` 与整数锚点分派。
    {"b100r8_q2_empty_literal_array", TestGroup::kEmit,
     &test_b100r8_q2_empty_literal_array},
    {"b100r8_q2_literal_array_display", TestGroup::kEmit,
     &test_b100r8_q2_literal_array_display},
    {"b100r8_q2_empty_literal_array_compare", TestGroup::kEmit,
     &test_b100r8_q2_empty_literal_array_compare},
    {"b100r8_q2_array_constant_relational", TestGroup::kEmit,
     &test_b100r8_q2_array_constant_relational},
    {"b100r8_q5_text_literal_array_add", TestGroup::kEmit,
     &test_b100r8_q5_text_literal_array_add},
    {"b100r8_q5_empty_literal_array_add", TestGroup::kEmit,
     &test_b100r8_q5_empty_literal_array_add},
    {"b100r8_q5_double_literal_array_add", TestGroup::kEmit,
     &test_b100r8_q5_double_literal_array_add},
    {"b100r8_q5_integer_anchor_add_ok", TestGroup::kEmit,
     &test_b100r8_q5_integer_anchor_add_ok},
    {"b100r8_q5_byteset_result_assign_logic", TestGroup::kEmit,
     &test_b100r8_q5_byteset_result_assign_logic},
    // B100-T17：逻辑字面量数组 `＋`、字节集关系比较 10077、锚点数组常数
    // 10082 泛化、无锚点字面量数组 `＋` 的 bind 拒绝（无 codegen 兜底）。
    {"b100t17_bool_literal_array_add", TestGroup::kEmit,
     &test_b100t17_bool_literal_array_add},
    {"b100t17_byteset_relational_compare", TestGroup::kEmit,
     &test_b100t17_byteset_relational_compare},
    {"b100t17_array_constant_relational", TestGroup::kEmit,
     &test_b100t17_array_constant_relational},
    {"b100t17_unanchored_array_add_exe", TestGroup::kEmit,
     &test_b100t17_unanchored_array_add_exe},
    // B101：字面量数组按值分档显示名/锚点、日期数组真实化、≈ 分支前移
    // （ECL 1.2.5.7 实测 docs/reference/b101-literal-array-probes.md）。
    {"b101_literal_array_display_value_tiers", TestGroup::kEmit,
     &test_b101_literal_array_display_value_tiers},
    {"b101_literal_array_anchor_boundary", TestGroup::kEmit,
     &test_b101_literal_array_anchor_boundary},
    {"b101_date_literal_array_add", TestGroup::kEmit,
     &test_b101_date_literal_array_add},
    {"b101_approx_array_operand", TestGroup::kEmit,
     &test_b101_approx_array_operand},
    {"b100r7_exe_txt_window_event_root", TestGroup::kEmit,
     &test_b100r7_exe_txt_window_event_root},
    {"b100r5_q1_add_left_dispatch", TestGroup::kEmit,
     &test_b100r5_q1_add_left_dispatch},
    {"b100r5_q1_add_right_source", TestGroup::kEmit,
     &test_b100r5_q1_add_right_source},
    {"b100r5_q4_enum_text", TestGroup::kEmit,
     &test_b100r5_q4_enum_text},
    {"b100r5_q4b_numeric_right_priority", TestGroup::kEmit,
     &test_b100r5_q4b_numeric_right_priority},
    {"b100r5_q2_bool_self_add_regression", TestGroup::kEmit,
     &test_b100r5_q2_bool_self_add_regression},
    // B101：`.e` 无 TAG 文本行按 ECL 语义展开（合法源码绑定；37/14/30）。
    {"b101_text_code_expand_bind", TestGroup::kEmit,
     &test_b101_text_code_expand_bind},
    {"b101_text_code_comment_0x20", TestGroup::kEmit,
     &test_b101_text_code_comment_0x20},
    // B128 D/E：非 krnln 库类型成员命令 + 库类型元素常量（eGrid）。
    {"b128_library_type_member_command", TestGroup::kEmit,
     &test_b128_library_type_member_command},
    {"b128_library_element_constant", TestGroup::kEmit,
     &test_b128_library_element_constant},
    // B101 第 11 项：TextCode 窗口接收者预绑定（控件属性/窗口属性/成员命令/
    // 限定链/程序集成员；非法 30/34 单条；非窗口程序集可见性）。
    {"b101_textcode_window_control_property", TestGroup::kEmit,
     &test_b101_textcode_window_control_property},
    {"b101_textcode_window_window_property", TestGroup::kEmit,
     &test_b101_textcode_window_window_property},
    {"b101_textcode_window_member_command_and_chain", TestGroup::kEmit,
     &test_b101_textcode_window_member_command_and_chain},
    {"b101_textcode_window_diagnostics", TestGroup::kEmit,
     &test_b101_textcode_window_diagnostics},
    // B101 第 10 项：诊断 message 逐字对齐 ECL（前缀/句号）、10019 无后缀、
    // `{1.5f}` 42、程序类型 1000 公开方法检查根、`lb ＝ (lb ＋ "x")` 10044。
    {"b101_diag_message_prefix_parity", TestGroup::kEmit,
     &test_b101_diag_message_prefix_parity},
    {"b101_10019_message_context", TestGroup::kEmit,
     &test_b101_10019_message_context},
    {"b101_text_code_array_constant_42", TestGroup::kEmit,
     &test_b101_text_code_array_constant_42},
    {"b101_module_project_check_roots", TestGroup::kEmit,
     &test_b101_module_project_check_roots},
    {"b101_bool_self_text_add", TestGroup::kEmit,
     &test_b101_bool_self_text_add},
    // B101 后续修复：S1 模块公开根 10044、S5 控件属性类型/成员命令参数、
    // S6 菜单属性与成员命令 36。
    {"b101_module_public_10044_fatal", TestGroup::kEmit,
     &test_b101_module_public_10044_fatal},
    {"b101_textcode_control_menu_errors", TestGroup::kEmit,
     &test_b101_textcode_control_menu_errors},
    // B103（用户决策 2026-11-21）：同名一律编译报错（控件/局部、窗口属性/
    // 成员、控件重名、窗口名重名；txt/.e 两通路；无冲突正例）。
    {"b103_control_vs_local_variable", TestGroup::kEmit,
     &test_b103_control_vs_local_variable},
    {"b103_window_property_vs_member", TestGroup::kEmit,
     &test_b103_window_property_vs_member},
    {"b103_window_component_name_duplicates", TestGroup::kEmit,
     &test_b103_window_component_name_duplicates},
    {"b103_window_conflict_txt_and_e", TestGroup::kEmit,
     &test_b103_window_conflict_txt_and_e},
    {"b103_window_conflict_free_ok", TestGroup::kEmit,
     &test_b103_window_conflict_free_ok},
    // B108：`&x.成员/方法` 点号形态只报 ECL_19（txt + `.e`），正例自由子程序。
    {"b108_subptr_dot_only_ecl19", TestGroup::kEmit,
     &test_b108_subptr_dot_only_ecl19},
    // 2026-11-28 用户规则：类成员严格可见性（类内/派生放行、类外/兄弟/
    // 模块消费者 10008、类成员 `公开` 无效）。显式关闭自测兼容开关。
    {"class_member_visibility", TestGroup::kEmit,
     &test_class_member_visibility},
    // B123：大样本审计 5 处修复的回归。
    {"b123_event_method_empty_return", TestGroup::kEmit,
     &test_b123_event_method_empty_return},
    {"b123_component_compare", TestGroup::kEmit,
     &test_b123_component_compare},
    {"b123_imported_method_dup", TestGroup::kEmit,
     &test_b123_imported_method_dup},
    {"b123_core_lib_sentinel", TestGroup::kEmit,
     &test_b123_core_lib_sentinel},
    {"b123_assembly_duplicate_10130", TestGroup::kEmit,
     &test_b123_assembly_duplicate_10130},
    // B126：关检融合大样本 C/F/H 三类误报回归。
    {"b126_stub_signature_backfill", TestGroup::kEmit,
     &test_b126_stub_signature_backfill},
    {"b126_window_self_command", TestGroup::kEmit,
     &test_b126_window_self_command},
    {"b126_stale_constant_tolerated", TestGroup::kEmit,
     &test_b126_stale_constant_tolerated},
    // B104：致命错误立即停止，不产出/不覆盖产物，不继续后续阶段日志。
    {"b104_fatal_error_stops_before_output", TestGroup::kEmit,
     &test_b104_fatal_error_stops_before_output},
    // 2026-12-19 错误代码对拍：循环外控制/标量下标/非左值赋值/返回多参/
    // 字面量比较 10075/声明码 10133·10135·10137/名称连接 30·34·36·37·55/
    // 覆盖 10117/启动格式 10020/类型递归 10017·10113。
    {"errprobe_loop_and_index", TestGroup::kEmit,
     &test_errprobe_loop_and_index},
    {"errprobe_dead_loop_and_loops", TestGroup::kEmit,
     &test_errprobe_dead_loop_and_loops},
    {"errprobe_assign_return_compare", TestGroup::kEmit,
     &test_errprobe_assign_return_compare},
    {"errprobe_decl_codes", TestGroup::kEmit,
     &test_errprobe_decl_codes},
    {"errprobe_not_found_codes", TestGroup::kEmit,
     &test_errprobe_not_found_codes},
    {"errprobe_override_startup_recursion", TestGroup::kEmit,
     &test_errprobe_override_startup_recursion},
    // 2026-12-19 EPK 样本回归：导入模块类继承不误报 10117；程序集重名
    // `.e` 路径按 TAG 宽松、文本工程严格 10130。
    {"epk_imported_override_no_10117", TestGroup::kEmit,
     &test_epk_imported_override_no_10117},
    {"e_module_assembly_duplicate_loose", TestGroup::kEmit,
     &test_e_module_assembly_duplicate_loose},
    {"e_module_assembly_bad_tag_reports", TestGroup::kEmit,
     &test_e_module_assembly_bad_tag_reports},
    // 2026-12-28：导入模块方法体预编译，不参与消费者类型检查（check/exe
    // 同口径）；普通用户方法 10044 不受影响。
    {"imported_method_body_not_type_checked", TestGroup::kEmit,
     &test_imported_method_body_not_type_checked},
};

void RegisterBindTests(TestRegistry& registry) {
    registry.add("W10B", kW10BTests);
    registry.add("W10D", kW10DTests);
}

}  // namespace detail
}  // namespace ecxx::cli
