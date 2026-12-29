// ecxx — test_module.cpp 自测用例
#include "cli/tests/self_test_common.h"

#include "bind/module_import.h"
#include "bind/return_check.h"
#include "writer/epk_decl.h"
#include "codegen/module_ec_library.h"
#include "codegen/module_ec_limits.h"
#include "libmeta/reader.h"
#include "writer/container_writer.h"

#include <cstdint>
#include <cstdlib>
#include <set>

namespace ecxx::cli {
namespace detail {

W6AStats g_w6a_stats;

std::string w6a_root() {
    std::vector<std::string> roots;
    const std::string desktop = w9_desktop_root();
    if (!desktop.empty()) roots.push_back(desktop);
    roots.push_back("..");
    for (const std::string& candidate : roots) {
        if (common::path_exists(common::path_join(
                common::path_join(candidate, "test2"), "console.e"))) {
            return candidate;
        }
    }
    return {};
}

Status test_w6a_module_segments() {
    const std::string root = w6a_root();
    if (root.empty()) return {};
    const std::string path = common::path_join(
        common::path_join(root, "test3"),
        "客户端自用版本 - 关检融合版_.e");
    if (!common::path_exists(path)) return {};

    container::Container parsed;
    if (auto status = parsed.parse_file(path); !status.ok()) {
        return fail("w6a big parse: " + status.to_string());
    }
    const auto start = BenchClock::now();
    const model::ModuleInfo info = model::parse_module_info(parsed);
    const double parse_ms =
        elapsed_ms(start, BenchClock::now());
    if (parse_ms >= 100.0) {
        return fail("w6a module parse 超过 100ms: " +
                    std::to_string(parse_ms));
    }
    if (info.modules.modules.size() != 30) {
        return fail("w6a modules=" +
                    std::to_string(info.modules.modules.size()));
    }
    if (info.symbols.entries.size() != 17) {
        return fail("w6a symbols=" +
                    std::to_string(info.symbols.entries.size()));
    }
    if (info.groups.groups.size() != 2) {
        return fail("w6a groups=" +
                    std::to_string(info.groups.groups.size()));
    }
    if (info.events.size() != 676) {
        return fail("w6a events=" + std::to_string(info.events.size()));
    }
    if (info.modules2.modules.size() != 30) {
        return fail("w6a modules2=" +
                    std::to_string(info.modules2.modules.size()));
    }
    if (!info.issues.empty()) {
        const model::SegmentIssue& issue = info.issues.front();
        return fail("w6a 大样本段诊断: " + issue.segment + "@" +
                    std::to_string(issue.offset) + " " + issue.message);
    }

    g_w6a_stats.modules = info.modules.modules.size();
    g_w6a_stats.symbols = info.symbols.entries.size();
    g_w6a_stats.groups = info.groups.groups.size();
    g_w6a_stats.events = info.events.size();
    g_w6a_stats.parse_ms = parse_ms;
    g_w6a_stats.big_seen = true;

    // parse_e：方法表缺 0x04C683F1、变量表缺 0x25C683F5，名字应来自 0x500。
    std::size_t program_index = parsed.segment_count();
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag == model::kProgramSegmentTypeTag) {
            program_index = i;
            break;
        }
    }
    if (program_index == parsed.segment_count()) {
        return fail("w6a 大样本缺少程序段");
    }
    auto program_model =
        model::ProgramSegment::parse(parsed.data(program_index));
    if (!program_model.ok()) return program_model.status();
    const model::ModuleInfoScope scope(&info);
    auto ast = codec::parse_e(program_model.value(), nullptr);
    if (!ast.ok()) return ast.status();
    bool module_named = false;
    bool variable_named = false;
    for (const ast::Ref& ref : ast.value().arena.refs) {
        if (ref.tag == 0x04C683F1u && ref.kind == ast::RefKind::Module &&
            ast::string_at(ast.value(), ref.name) == "创建") {
            module_named = true;
        }
        if (ref.tag == 0x25C683F5u &&
            ast::string_at(ast.value(), ref.name) == "json") {
            variable_named = true;
        }
    }
    if (!module_named || !variable_named) {
        return fail("w6a parse_e 未回填大样本 0x500 名字");
    }

    const CliResult summary = run_cli({"info", path});
    if (summary.code != 0 ||
        summary.out.find("modules=30") == std::string::npos ||
        summary.out.find("groups=2") == std::string::npos ||
        summary.out.find("symbols=17") == std::string::npos ||
        summary.out.find("events=676") == std::string::npos) {
        return fail("w6a info 计数不符: " + summary.out);
    }

    const CliResult checked = run_cli({"check", path});
    if (checked.code != 1 ||
        checked.out.find("BIND_MODULE_SYMBOL") == std::string::npos) {
        return fail("w6a check 未分类模块符号: " + checked.out + checked.err);
    }
    const std::size_t marker = checked.out.find("module_symbols=");
    if (marker != std::string::npos) {
        const std::size_t begin = marker + std::strlen("module_symbols=");
        std::size_t end = begin;
        while (end < checked.out.size() && checked.out[end] >= '0' &&
               checked.out[end] <= '9') {
            ++end;
        }
        g_w6a_stats.module_symbols =
            static_cast<std::size_t>(std::stoul(checked.out.substr(begin,
                                                                   end - begin)));
    }
    if (g_w6a_stats.module_symbols == 0) {
        return fail("w6a module_symbols=0: " + checked.out);
    }
    return {};
}

Status test_w6a_e2t_symbols() {
    const std::string root = w6a_root();
    if (root.empty()) return {};
    const std::string path = common::path_join(
        common::path_join(common::path_join(root, "ete"), "test"), "test.e");
    if (!common::path_exists(path)) return {};

    container::Container parsed;
    if (auto status = parsed.parse_file(path); !status.ok()) {
        return fail("w6a test.e parse: " + status.to_string());
    }
    const model::ModuleInfo info = model::parse_module_info(parsed);
    const model::SymbolName* target = nullptr;
    for (const model::SymbolName& symbol : info.symbols.entries) {
        if (symbol.tag == 0x04E0000Au && !symbol.name.empty()) {
            target = &symbol;
            break;
        }
    }
    if (target == nullptr) {
        return fail("w6a test.e 0x500 缺少 TAG 0x04E0000A");
    }

    const std::size_t program_index =
        [&parsed]() {
            for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
                if (parsed.segments()[i].type_tag ==
                    model::kProgramSegmentTypeTag) {
                    return i;
                }
            }
            return parsed.segment_count();
        }();
    if (program_index == parsed.segment_count()) {
        return fail("w6a test.e 缺少程序段");
    }
    auto program_model =
        model::ProgramSegment::parse(parsed.data(program_index));
    if (!program_model.ok()) return program_model.status();

    const model::ModuleInfoScope scope(&info);
    auto ast = codec::parse_e(program_model.value(), nullptr);
    if (!ast.ok()) return ast.status();
    bool named = false;
    for (const ast::Ref& ref : ast.value().arena.refs) {
        if (ref.tag == target->tag &&
            ast::string_at(ast.value(), ref.name) == target->name) {
            named = true;
            break;
        }
    }
    if (!named) return fail("w6a parse_e 未回填 0x500 模块符号名");

    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w6a e2t: 无法创建临时目录");
    const std::string output = common::path_join(directory, "out");
    const CliResult result = run_cli({"e2t", path, output});
    if (result.code != 0) {
        remove_directory_tree(directory);
        return fail("w6a e2t code=" + std::to_string(result.code) +
                    " err=" + result.err);
    }
    auto code_bytes = common::read_all(
        common::path_join(output, common::path_join(
                                      "代码", "main.static.e.txt")));
    remove_directory_tree(directory);
    if (!code_bytes.ok()) return fail("w6a e2t 缺少 main 代码文件");
    const std::string_view code_text(
        reinterpret_cast<const char*>(code_bytes.value().data()),
        code_bytes.value().size());
    if (code_text.find(target->name) == std::string_view::npos) {
        return fail("w6a e2t 未输出 0x500 名字: " + target->name);
    }
    g_w6a_stats.e2t_seen = true;
    return {};
}

Status test_w6a_no_module_regression() {
    const std::string root = w6a_root();
    if (root.empty()) return {};
    const std::string path = common::path_join(
        common::path_join(root, "test2"), "console.e");
    if (!common::path_exists(path)) return {};

    container::Container parsed;
    if (auto status = parsed.parse_file(path); !status.ok()) {
        return fail("w6a console parse: " + status.to_string());
    }
    const model::ModuleInfo info = model::parse_module_info(parsed);
    if (!info.modules.modules.empty() || !info.symbols.entries.empty() ||
        !info.groups.groups.empty() || !info.events.empty() ||
        !info.issues.empty()) {
        return fail("w6a console 无模块样本出现模块段数据");
    }

    const CliResult summary = run_cli({"info", path});
    if (summary.code != 0 || summary.out.find("modules=0") == std::string::npos ||
        summary.out.find("symbols=0") == std::string::npos ||
        summary.out.find("groups=0") == std::string::npos ||
        summary.out.find("events=0") == std::string::npos) {
        return fail("w6a console info 回归: " + summary.out);
    }
    const CliResult checked = run_cli({"check", path});
    if (checked.code != 0 ||
        checked.out.find("module_symbols=0") == std::string::npos) {
        return fail("w6a console check 回归: " + checked.out + checked.err);
    }
    g_w6a_stats.console_seen = true;
    return {};
}

// ---------- W13B：parse_txt（文本工程 → 未绑定 AST） ----------

W6BStats g_w6b_stats;

std::size_t w6b_field(std::string_view text, std::string_view key) {
    const std::size_t marker = text.find(key);
    if (marker == std::string_view::npos) return 0;
    std::size_t begin = marker + key.size();
    std::size_t value = 0;
    bool any = false;
    while (begin < text.size() && text[begin] >= '0' && text[begin] <= '9') {
        value = value * 10 + static_cast<std::size_t>(text[begin] - '0');
        any = true;
        ++begin;
    }
    return any ? value : 0;
}

Status w6b_copy_file(const std::string& source, const std::string& target) {
    auto bytes = common::read_all(source);
    if (!bytes.ok()) return bytes.status();
    return common::write_all(target, bytes.value());
}

Status w6b_ecl_build(const std::string& e_path, const std::string& exe_path) {
    const std::string ecl = w27d2_ecl_path();
    if (ecl.empty()) return {};
    int code = 0;
    if (auto status = w13b_run_process(
            ecl,
            {"make", w13b_absolute(e_path), w13b_absolute(exe_path), "-epath",
             w27d2_epath(), "-s", "-nologo", "-utf8"},
            code);
        !status.ok()) {
        return status;
    }
    if (code != 1 || !common::path_exists(exe_path)) {
        return fail("w6b ECL 编译失败: " + e_path);
    }
    return {};
}

Status test_w6b_modules() {
    const std::string etecmd = w13b_etecmd_path();
    const std::string ecl = w27d2_ecl_path();
    if (etecmd.empty() || ecl.empty()) return {};

    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("w6b: 无法创建临时目录");

    const std::string module_project = common::path_join(directory, "modproj");
    const std::string module_ec = common::path_join(directory, "mod.ec");
    const std::string module_config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"mod\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W6b 测试模块\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 mod, , W6b 测试模块\n"
        ".子程序 加, 整数型, 公开, 两数相加\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n"
        ".子程序 秘密, 整数型, , 私有方法\n"
        ".参数 x, 整数型\n"
        "    返回 (x × 2)\n"
        ".子程序 问候, 文本型, 公开\n"
        ".参数 名, 文本型\n"
        "    返回 (“你好，” ＋ 名)\n";
    const std::string module_consts =
        ".版本 2\n\n"
        ".常量 模块答案, 42\n"
        ".常量 模块问候, \"来自模块\"\n"
        ".常量 私有常量, \"私有\"\n";
    if (auto status = w13b_write_project(
            module_project,
            {{"配置.config.json", module_config},
             {"代码/mod.static.e.txt", module_code},
             {"常量.e.txt", module_consts}});
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    int module_code_exit = 0;
    if (auto status = w13b_run_process(
            etecmd,
            {"t2e", w13b_absolute(module_project), w13b_absolute(module_ec)},
            module_code_exit);
        !status.ok() || module_code_exit != 0 ||
        !common::path_exists(module_ec)) {
        remove_directory_tree(directory);
        return fail("w6b: etecmd 生成 .ec 失败");
    }

    const std::string consumer_config_a =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"consa\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W6b a\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": [\"mod.ec\"]\n"
        "}";
    const std::string consumer_code_a =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main, , 消费工程\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 r, 整数型\n"
        "    r ＝ 加 (1, 2)\n"
        "    标准输出 (, 到文本 (r) ＋ 字符 (10))\n"
        "    返回 (0)\n";
    const std::string consumer_code_b =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main, , 消费工程\n"
        ".子程序 _启动子程序, 整数型\n"
        "    标准输出 (, #模块问候 ＋ 字符 (10))\n"
        "    返回 (0)\n";
    const std::string consumer_code_c =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main, , 消费工程\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 r, 整数型\n"
        "    r ＝ 秘密 (1)\n"
        "    标准输出 (, 到文本 (r) ＋ 字符 (10))\n"
        "    返回 (0)\n";

    struct Consumer {
        const char* name;
        const std::string* code;
    };
    const Consumer consumers[] = {
        {"consa", &consumer_code_a},
        {"consb", &consumer_code_b},
        {"consc", &consumer_code_c},
    };
    std::vector<std::string> projects;
    for (const Consumer& consumer : consumers) {
        const std::string project =
            common::path_join(directory, consumer.name);
        if (auto status = w13b_write_project(
                project,
                {{"配置.config.json", consumer_config_a},
                 {"代码/main.static.e.txt", *consumer.code}});
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
        if (auto status = w6b_copy_file(
                module_ec, common::path_join(project, "mod.ec"));
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
        projects.push_back(project);
    }

    // a) 公开方法调用：ecxx exe vs ECL 参考 stdout。
    const std::string output_a = common::path_join(directory, "consa.e");
    const auto compile_start = BenchClock::now();
    const CliResult t2e_a = run_cli({"t2e", projects[0], output_a});
    g_w6b_stats.compile_ms =
        elapsed_ms(compile_start, BenchClock::now());
    if (t2e_a.code != 0) {
        remove_directory_tree(directory);
        return fail("w6b t2e a: " + t2e_a.err);
    }
    g_w6b_stats.modules = w6b_field(t2e_a.out, " modules=");
    g_w6b_stats.methods = w6b_field(t2e_a.out, " module_methods=");
    g_w6b_stats.tagmap = w6b_field(t2e_a.out, " tagmap=");
    if (g_w6b_stats.modules != 1 || g_w6b_stats.methods != 2 ||
        g_w6b_stats.tagmap == 0) {
        remove_directory_tree(directory);
        return fail("w6b t2e a 统计不符: " + t2e_a.out);
    }
    const std::string ecl_a = common::path_join(directory, "consa_ecl.exe");
    if (auto status = w6b_ecl_build(output_a, ecl_a); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string exe_a = common::path_join(directory, "consa_ecxx.exe");
    const CliResult exe_run_a = run_cli({"exe", projects[0], exe_a});
    if (exe_run_a.code != 0) {
        remove_directory_tree(directory);
        return fail("w6b exe a: " + exe_run_a.err);
    }
    int code = 0;
    std::string ecl_out;
    std::string ecxx_out;
    if (auto status = run_executable_capture(ecl_a, code, ecl_out);
        !status.ok() || code != 0) {
        remove_directory_tree(directory);
        return fail("w6b ECL a 运行失败");
    }
    if (auto status = run_executable_capture(exe_a, code, ecxx_out);
        !status.ok() || code != 0) {
        remove_directory_tree(directory);
        return fail("w6b ecxx a 运行失败");
    }
    if ((ecl_out != "3\n" && ecl_out != "3\r\n") || ecxx_out != ecl_out) {
        remove_directory_tree(directory);
        return fail("w6b a stdout 不一致: ecl=" + w18_escape(ecl_out) +
                    " ecxx=" + w18_escape(ecxx_out));
    }
    ++g_w6b_stats.outputs;

    // b) 公开常量在消费者可用。
    const std::string output_b = common::path_join(directory, "consb.e");
    const CliResult t2e_b = run_cli({"t2e", projects[1], output_b});
    if (t2e_b.code != 0) {
        remove_directory_tree(directory);
        return fail("w6b t2e b: " + t2e_b.err);
    }
    const std::string ecl_b = common::path_join(directory, "consb_ecl.exe");
    if (auto status = w6b_ecl_build(output_b, ecl_b); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string exe_b = common::path_join(directory, "consb_ecxx.exe");
    const CliResult exe_run_b = run_cli({"exe", projects[1], exe_b});
    if (exe_run_b.code != 0) {
        remove_directory_tree(directory);
        return fail("w6b exe b: " + exe_run_b.err);
    }
    if (auto status = run_executable_capture(ecl_b, code, ecl_out);
        !status.ok() || code != 0) {
        remove_directory_tree(directory);
        return fail("w6b ECL b 运行失败");
    }
    if (auto status = run_executable_capture(exe_b, code, ecxx_out);
        !status.ok() || code != 0) {
        remove_directory_tree(directory);
        return fail("w6b ecxx b 运行失败");
    }
    if (ecl_out.empty() || ecxx_out != ecl_out) {
        remove_directory_tree(directory);
        return fail("w6b b stdout 不一致: ecl=" + w18_escape(ecl_out) +
                    " ecxx=" + w18_escape(ecxx_out));
    }
    ++g_w6b_stats.outputs;

    // c) 私有方法不可见：ecxx exe 必须明确报错。
    const std::string exe_c = common::path_join(directory, "consc_ecxx.exe");
    const CliResult exe_run_c = run_cli({"exe", projects[2], exe_c});
    if (exe_run_c.code == 0) {
        remove_directory_tree(directory);
        return fail("w6b c: 私有方法调用未被拒绝");
    }
    if (exe_run_c.err.find("ECL_37") == std::string::npos ||
        exe_run_c.err.find("私有") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("w6b c: 私有方法诊断不明确: " + exe_run_c.err);
    }
    ++g_w6b_stats.outputs;

    if (g_w6b_stats.compile_ms >= 2000.0) {
        remove_directory_tree(directory);
        return fail("w6b bench: 编译+链接 " +
                    std::to_string(g_w6b_stats.compile_ms) + "ms");
    }

    remove_directory_tree(directory);
    return {};
}
// W50：模块私有类按需克隆（IDE 消费者未声明的 0x49 类）。
// fixtures/private-class/probe.e 是 IDE 声明消费者（0x80 桩 + 0x0C 记录），
// mod.ec 里的 内部配置类 未被消费者声明；模块平坦方法 模块求和 调用它的
// _初始化/_销毁/读配置。修复前类被整体 skip、调用点变空 stub（flat:3,0）；
// 修复后闭包只克隆这 3 个方法，输出 ctor/final 且无 __ecmod0_x_ 桩。
std::string private_class_fixture_root() {
    const std::string root = w16_repo_root();
    if (root.empty()) return {};
    return common::path_join(
        root, common::path_join("tests", common::path_join(
                                                "fixtures",
                                                "private-class")));
}

struct PrivateClassBuild {
    CliResult cli;
    std::string exe_path;
    std::string directory;
};

Status compile_private_class_fixture(PrivateClassBuild& build) {
    const std::string fixture = private_class_fixture_root();
    if (fixture.empty()) return {};
    const std::string probe = common::path_join(fixture, "probe.e");
    if (!common::path_exists(probe) ||
        !common::path_exists(common::path_join(fixture, "mod.ec"))) {
        return {};
    }
    build.directory = unique_w16a_directory();
    if (build.directory.empty()) {
        return fail("private_class: cannot create temp directory");
    }
    build.exe_path =
        common::path_join(build.directory, "private_class.exe");
    build.cli = run_cli({"exe", probe, build.exe_path});
    return {};
}

Status test_w50_private_class_closure() {
    PrivateClassBuild build;
    if (auto status = compile_private_class_fixture(build); !status.ok()) {
        return status;
    }
    if (build.exe_path.empty()) return {};  // 样本缺失：跳过
    const std::string directory = build.directory;
    const auto cleanup = [&directory]() { remove_directory_tree(directory); };
    if (build.cli.code != 0) {
        cleanup();
        return fail("w50 closure: exe failed: " + build.cli.err);
    }
    if (build.cli.err.find("未声明的方法 TAG") != std::string::npos) {
        cleanup();
        return fail("w50 closure: 私有类方法仍按悬空 stub 处理");
    }
    if (build.cli.err.find("receiver is given but user method is not a "
                           "class method") != std::string::npos) {
        cleanup();
        return fail("w50 closure: receiver 误报未消除");
    }
    if (build.cli.err.find("填充了 7 个消费者声明桩") ==
        std::string::npos) {
        cleanup();
        return fail("w50 closure: 声明桩填充数不为 7: " + build.cli.err);
    }
    if (build.cli.out.find("methods=11/") == std::string::npos) {
        cleanup();
        return fail("w50 closure: methods 未包含私有类闭包: " +
                    build.cli.out);
    }
    cleanup();
    return {};
}

Status test_w50_private_class_runtime() {
    PrivateClassBuild build;
    if (auto status = compile_private_class_fixture(build); !status.ok()) {
        return status;
    }
    if (build.exe_path.empty()) return {};
    const std::string directory = build.directory;
    const auto cleanup = [&directory]() { remove_directory_tree(directory); };
    if (build.cli.code != 0) {
        cleanup();
        return fail("w50 runtime: exe failed: " + build.cli.err);
    }
    int code = 0;
    std::string out;
    if (auto status =
            run_executable_capture(build.exe_path, code, out);
        !status.ok() || code != 0) {
        cleanup();
        return fail("w50 runtime: 运行失败");
    }
    std::string normalized;
    normalized.reserve(out.size());
    for (const char ch : out) {
        if (ch != '\r') normalized.push_back(ch);
    }
    const std::string expected =
        "ctor\n"
        "final\n"
        "flat:3,5\n"
        "type:23\n"
        "ctor:1\n"
        "add:6\n"
        "final:6\n"
        "final:6\n";
    if (normalized != expected) {
        cleanup();
        return fail("w50 runtime stdout 不符: " + w18_escape(normalized));
    }
    cleanup();
    return {};
}

Status test_w50_private_class_rollback() {
    const std::string fixture = private_class_fixture_root();
    if (fixture.empty()) return {};
    const std::string probe = common::path_join(fixture, "probe.e");
    if (!common::path_exists(probe)) return {};
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w50 rollback: cannot create temp directory");
    }
    const auto cleanup = [&directory]() { remove_directory_tree(directory); };
    // 保留/恢复外部设置，避免污染后续用例。
    std::string previous;
    bool had_previous = false;
    if (const char* raw = std::getenv("ECXX_MODULE_PRIVATE_CLASS");
        raw != nullptr) {
        previous = raw;
        had_previous = true;
    }
    _putenv_s("ECXX_MODULE_PRIVATE_CLASS", "0");
    const std::string exe_path = common::path_join(directory, "off.exe");
    const CliResult cli = run_cli({"exe", probe, exe_path});
    if (had_previous) {
        _putenv_s("ECXX_MODULE_PRIVATE_CLASS", previous.c_str());
    } else {
        _putenv_s("ECXX_MODULE_PRIVATE_CLASS", "");
    }
    if (cli.code != 0) {
        cleanup();
        return fail("w50 rollback: exe failed: " + cli.err);
    }
    if (cli.err.find("未声明的方法 TAG") == std::string::npos) {
        cleanup();
        return fail("w50 rollback: 关闭开关后应有悬空 stub 诊断");
    }
    int code = 0;
    std::string out;
    if (auto status = run_executable_capture(exe_path, code, out);
        !status.ok() || code != 0) {
        cleanup();
        return fail("w50 rollback: 运行失败");
    }
    if (out.find("flat:3,0") == std::string::npos) {
        cleanup();
        return fail("w50 rollback: 关闭开关后应回到空 stub 输出: " +
                    w18_escape(out));
    }
    cleanup();
    return {};
}

// W50b：模块私有类继承链填充 + 方法级 TAG 别名 + 虚方法覆盖链。
// fixtures/private-class-chain 的模块里 计数器 → 内部派生类 → 内部基类
// 两级私有基类；消费者只声明 计数器（_初始化/_销毁 来自私有基类），
// 内部派生类覆盖 取值甲。默认输出 ctor:77/final:77 表示虚分派命中派生
// 覆盖；ECXX_MODULE_OVERRIDE_CHAIN=0 时退回基类 101。
std::string private_class_chain_fixture_root() {
    const std::string root = w16_repo_root();
    if (root.empty()) return {};
    return common::path_join(
        root, common::path_join("tests", common::path_join(
                                                "fixtures",
                                                "private-class-chain")));
}

struct ChainBuild {
    CliResult cli;
    std::string exe_path;
    std::string directory;
};

Status compile_chain_fixture(ChainBuild& build, const char* env_name,
                             const char* env_value) {
    const std::string fixture = private_class_chain_fixture_root();
    if (fixture.empty()) return {};
    const std::string probe = common::path_join(fixture, "probe.e");
    if (!common::path_exists(probe) ||
        !common::path_exists(common::path_join(fixture, "mod.ec"))) {
        return {};
    }
    build.directory = unique_w16a_directory();
    if (build.directory.empty()) {
        return fail("private_class_chain: cannot create temp directory");
    }
    build.exe_path = common::path_join(build.directory, "chain.exe");
    std::string previous;
    bool had_previous = false;
    if (env_name != nullptr) {
        if (const char* raw = std::getenv(env_name); raw != nullptr) {
            previous = raw;
            had_previous = true;
        }
        _putenv_s(env_name, env_value);
    }
    build.cli = run_cli({"exe", probe, build.exe_path});
    if (env_name != nullptr) {
        _putenv_s(env_name, had_previous ? previous.c_str() : "");
    }
    return {};
}

Status capture_chain_output(const std::string& exe_path, std::string& out) {
    int code = 0;
    std::string raw;
    if (auto status = run_executable_capture(exe_path, code, raw);
        !status.ok() || code != 0) {
        return fail("private_class_chain: 运行失败");
    }
    out.clear();
    out.reserve(raw.size());
    for (const char ch : raw) {
        if (ch != '\r') out.push_back(ch);
    }
    return {};
}

constexpr const char kChainExpected[] =
    "flat:3,5\n"
    "type:23\n"
    "ctor:77\n"
    "add:6\n"
    "final:77\n"
    "final:1\n";

Status test_w50b_private_class_chain() {
    ChainBuild build;
    if (auto status = compile_chain_fixture(build, nullptr, nullptr);
        !status.ok()) {
        return status;
    }
    if (build.exe_path.empty()) return {};
    const std::string directory = build.directory;
    const auto cleanup = [&directory]() { remove_directory_tree(directory); };
    if (build.cli.code != 0) {
        cleanup();
        return fail("w50b chain: exe failed: " + build.cli.err);
    }
    if (build.cli.err.find("class method call without receiver") !=
        std::string::npos) {
        cleanup();
        return fail("w50b chain: receiver 误报未消除");
    }
    if (build.cli.err.find("同名多候选声明桩") != std::string::npos) {
        cleanup();
        return fail("w50b chain: 继承链解析仍有同名多候选");
    }
    if (build.cli.err.find("方法级 TAG 别名 2 个") == std::string::npos) {
        cleanup();
        return fail("w50b chain: 私有基类 ctor/dtor 未别名: " +
                    build.cli.err);
    }
    if (build.cli.err.find("填充了 5 个消费者声明桩") == std::string::npos) {
        cleanup();
        return fail("w50b chain: 填充数不符（别名后应为 5）: " +
                    build.cli.err);
    }
    std::string out;
    if (auto status = capture_chain_output(build.exe_path, out);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (out != kChainExpected) {
        cleanup();
        return fail("w50b chain stdout 不符: " + w18_escape(out));
    }
    cleanup();
    return {};
}

Status test_w50b_private_class_override_rollback() {
    ChainBuild build;
    if (auto status = compile_chain_fixture(
            build, "ECXX_MODULE_OVERRIDE_CHAIN", "0");
        !status.ok()) {
        return status;
    }
    if (build.exe_path.empty()) return {};
    const std::string directory = build.directory;
    const auto cleanup = [&directory]() { remove_directory_tree(directory); };
    if (build.cli.code != 0) {
        cleanup();
        return fail("w50b override rollback: exe failed: " + build.cli.err);
    }
    std::string out;
    if (auto status = capture_chain_output(build.exe_path, out);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (out.find("ctor:101") == std::string::npos ||
        out.find("final:101") == std::string::npos) {
        cleanup();
        return fail("w50b override rollback: 关闭覆盖链后应回退基类实现: " +
                    w18_escape(out));
    }
    cleanup();
    return {};
}

Status test_w50b_private_class_alias_rollback() {
    ChainBuild build;
    if (auto status =
            compile_chain_fixture(build, "ECXX_MODULE_METHOD_ALIAS", "0");
        !status.ok()) {
        return status;
    }
    if (build.exe_path.empty()) return {};
    const std::string directory = build.directory;
    const auto cleanup = [&directory]() { remove_directory_tree(directory); };
    if (build.cli.code != 0) {
        cleanup();
        return fail("w50b alias rollback: exe failed: " + build.cli.err);
    }
    if (build.cli.err.find("方法级 TAG 别名 0 个") == std::string::npos) {
        cleanup();
        return fail("w50b alias rollback: 关闭别名后不应产生别名记录");
    }
    if (build.cli.err.find("填充了 7 个消费者声明桩") == std::string::npos) {
        cleanup();
        return fail("w50b alias rollback: 关闭别名后应回到就地填充 7 个: " +
                    build.cli.err);
    }
    cleanup();
    return {};
}

// ---------- W50k：0x500 符号名回绑 / 未声明占位定型 ----------

Status test_w50k_symbol_type_alias_layout() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    // 已声明类型 0x41000002（1 个 Int 成员）；符号名别名 0x41000001。
    ast::VarDecl member;
    member.tag = 0x35000003u;
    member.type = 0x80000301u;
    member.name = builder.intern("字段");
    program.vars.push_back(member);
    ast::TypeDecl type;
    type.tag = 0x41000002u;
    type.name = builder.intern("别名目标");
    type.members = {0, 1};
    program.types.push_back(type);
    program.type_code_aliases.emplace_back(0x41000001u, 0x41000002u);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) {
        return fail("w50k alias layout: " + layout.status().to_string());
    }
    const codegen::StructLayout* target =
        layout.value().find_struct(0x41000002u);
    const codegen::StructLayout* alias =
        layout.value().find_struct(0x41000001u);
    if (target == nullptr || alias != target) {
        return fail("w50k alias layout: 别名未复用目标布局");
    }
    return {};
}

Status test_w50k_symbol_variable_rebind() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    ast::VarDecl param;
    param.tag = 0x25C683E3u;
    param.type = 0x80000004u;
    param.name = builder.intern("json");
    program.vars.push_back(param);

    ast::Ref recv_ref;
    recv_ref.kind = ast::RefKind::Variable;
    recv_ref.tag = 0x25C683F5u;  // 0x500 符号 TAG，声明表不存在
    recv_ref.name = builder.intern("json");
    recv_ref.bound = 1;
    recv_ref.symbol_named = 1;
    const ast::RefId recv_ref_id = builder.add_ref(recv_ref);
    ast::Expr recv;
    recv.kind = ast::ExprKind::RefExpr;
    recv.source = 0x38;
    recv.ref = recv_ref_id;
    const ast::ExprId recv_id = builder.add_expr(recv);

    ast::Ref call_ref;
    call_ref.kind = ast::RefKind::Core;
    call_ref.tag = 0xC5u;
    call_ref.lib = 0;
    call_ref.bound = 1;
    const ast::RefId call_ref_id = builder.add_ref(call_ref);
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = call_ref_id;
    call.expr_a = recv_id;
    const ast::StmtId call_id = builder.add_stmt(call);

    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    const ast::StmtId block_id = builder.add_stmt(block);
    const ast::StmtId kids[1] = {call_id};
    program.arena.stmts[block_id - 1].kids =
        builder.add_stmt_children(std::span<const ast::StmtId>(kids, 1));

    ast::Method method;
    method.name = builder.intern("caller");
    method.tag = 0x04000001u;
    method.owner = 0x09000001u;
    method.body = block_id;
    method.params = {0, 1};
    program.methods.push_back(method);

    const bind::SymbolNameRebindStats stats =
        bind::resolve_symbol_name_refs(program);
    if (stats.variable_refs != 1 || stats.ambiguous_variable_refs != 0) {
        return fail("w50k variable rebind: stats variables=" +
                    std::to_string(stats.variable_refs) + " ambiguous=" +
                    std::to_string(stats.ambiguous_variable_refs));
    }
    const ast::Ref* rebound = ast::ref_at(program, recv_ref_id);
    if (rebound == nullptr || rebound->tag != 0x25C683E3u) {
        return fail("w50k variable rebind: TAG 未回绑到声明");
    }
    return {};
}

// 构造“接收者类 + 同名声明桩 + 未声明模块方法”的最小 AST。
Status test_w50k_symbol_module_rebind(bool ambiguous) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    // 类程序集 0x49C632C3 + 1/2 个同名声明桩。
    ast::Assembly assembly;
    assembly.tag = 0x49C632C3u;
    assembly.name = builder.intern("zyJsonValue");
    assembly.base = 0xFFFFFFFFu;
    assembly.methods = {0, 0};
    program.assemblies.push_back(assembly);

    const std::size_t stub_count = ambiguous ? 2 : 1;
    for (std::size_t i = 0; i < stub_count; ++i) {
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        ast::Method stub;
        stub.name = builder.intern("创建");
        stub.tag = static_cast<std::uint32_t>(0x04C63233u + i);
        stub.owner = 0x49C632C3u;
        stub.body = builder.add_stmt(block);
        program.methods.push_back(stub);
    }
    program.assemblies[0].methods = {
        0, static_cast<std::uint32_t>(program.methods.size())};

    // 调用方局部 json 的类型即接收者类。
    ast::VarDecl local;
    local.tag = 0x25C683E3u;
    local.type = 0x49C632C3u;
    local.name = builder.intern("json");
    program.vars.push_back(local);

    ast::Ref recv_ref;
    recv_ref.kind = ast::RefKind::Variable;
    recv_ref.tag = 0x25C683E3u;
    recv_ref.name = builder.intern("json");
    recv_ref.bound = 1;
    const ast::RefId recv_ref_id = builder.add_ref(recv_ref);
    ast::Expr recv;
    recv.kind = ast::ExprKind::RefExpr;
    recv.source = 0x38;
    recv.ref = recv_ref_id;
    const ast::ExprId recv_id = builder.add_expr(recv);

    ast::Ref call_ref;
    call_ref.kind = ast::RefKind::Module;
    call_ref.tag = 0x04C683F1u;
    call_ref.lib = 0xFFFEu;
    call_ref.name = builder.intern("创建");
    call_ref.bound = 1;
    call_ref.symbol_named = 1;
    const ast::RefId call_ref_id = builder.add_ref(call_ref);
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = call_ref_id;
    call.expr_a = recv_id;
    const ast::StmtId call_id = builder.add_stmt(call);
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    const ast::StmtId block_id = builder.add_stmt(block);
    const ast::StmtId kids[1] = {call_id};
    program.arena.stmts[block_id - 1].kids =
        builder.add_stmt_children(std::span<const ast::StmtId>(kids, 1));

    ast::Method caller;
    caller.name = builder.intern("caller");
    caller.tag = 0x04C60001u;
    caller.owner = 0x09000001u;
    caller.body = block_id;
    caller.locals = {0, 1};
    program.methods.push_back(caller);

    const bind::SymbolNameRebindStats stats =
        bind::resolve_symbol_name_refs(program);
    const ast::Ref* ref = ast::ref_at(program, call_ref_id);
    if (ref == nullptr) return fail("w50k module rebind: ref 丢失");
    if (ambiguous) {
        if (ref->kind != ast::RefKind::Module ||
            stats.ambiguous_module_refs != 1) {
            return fail("w50k module rebind: 多候选未报歧义");
        }
        if (stats.warnings.empty()) {
            return fail("w50k module rebind: 歧义无诊断");
        }
        return {};
    }
    if (stats.module_method_refs != 1 || ref->kind != ast::RefKind::Method ||
        ref->tag != 0x04C63233u) {
        return fail("w50k module rebind: 接收者类同名桩未回绑");
    }
    return {};
}

Status test_w50k_symbol_module_rebind_ok() {
    return test_w50k_symbol_module_rebind(false);
}

Status test_w50k_symbol_module_ambiguous() {
    return test_w50k_symbol_module_rebind(true);
}

// 0x49 旧类程序集符号（0x500）→ 当前声明 0x49 程序集：按名唯一才登记
// type_code_aliases；同名多候选、无声明、旧 TAG 本身已是当前程序集 TAG
// 一律不登记。
Status test_w50k_symbol_0x49_alias_registration() {
    model::ProgramSegment program;
    model::SupportLib library;
    library.short_name = "krnln";
    program.support_libs.push_back(library);
    const auto add_assembly = [&program](std::uint32_t tag,
                                         std::string_view name) {
        model::Assembly assembly;
        assembly.tag = tag;
        assembly.name = std::string(name);
        program.assemblies.push_back(std::move(assembly));
    };
    add_assembly(0x49C632C3u, "旧类");
    add_assembly(0x49C632C4u, "重复类");
    add_assembly(0x49C632C5u, "重复类");

    model::ModuleInfo info;
    info.symbols.present = true;
    const auto add_symbol = [&info](std::uint32_t tag, std::string_view name) {
        model::SymbolName symbol;
        symbol.tag = tag;
        symbol.name = std::string(name);
        info.symbols.entries.push_back(std::move(symbol));
    };
    add_symbol(0x49C60001u, "旧类");          // 唯一 → 登记
    add_symbol(0x49C60002u, "重复类");        // 多候选 → 不登记
    add_symbol(0x49C60003u, "没有声明的类");  // 无声明 → 不登记
    add_symbol(0x49C632C3u, "旧类");          // 已是当前程序集 TAG → 跳过
    model::ModuleInfoScope scope(&info);

    auto parsed = codec::parse_e(program, nullptr);
    if (!parsed.ok()) {
        return fail("w50k 0x49 alias: parse_e failed: " +
                    parsed.status().to_string());
    }
    const auto& aliases = parsed.value().type_code_aliases;
    const auto has_alias = [&aliases](std::uint32_t alias_code) {
        for (const auto& entry : aliases) {
            if (entry.first == alias_code) return true;
        }
        return false;
    };
    if (!has_alias(0x49C60001u)) {
        return fail("w50k 0x49 alias: 唯一同名旧类未登记别名");
    }
    if (has_alias(0x49C60002u) || has_alias(0x49C60003u)) {
        return fail("w50k 0x49 alias: 多候选/无声明旧类被错误登记");
    }
    for (const auto& entry : aliases) {
        if (entry.first == 0x49C632C3u) {
            return fail("w50k 0x49 alias: 已声明程序集 TAG 被当成别名");
        }
        if (entry.first == 0x49C60001u && entry.second != 0x49C632C3u) {
            return fail("w50k 0x49 alias: 别名目标错误");
        }
    }
    // 别名接入布局索引：旧类 TAG 与当前类 TAG 共用同一 ClassLayout。
    auto layout = codegen::build_program_data_layout(parsed.value());
    if (!layout.ok()) {
        return fail("w50k 0x49 alias: data layout: " +
                    layout.status().to_string());
    }
    if (layout.value().find_class(0x49C60001u) == nullptr ||
        layout.value().find_class(0x49C60001u) !=
            layout.value().find_class(0x49C632C3u)) {
        return fail("w50k 0x49 alias: 旧类 TAG 未复用当前类布局");
    }
    return {};
}

// ModuleSymbolRebinder：接收者声明类型是旧 0x49 类 TAG（登记别名后），
// 直接接收者与链式（占位 base + kids[0]）都应回绑到当前类同名方法。
Status test_w50k_symbol_module_stale_class_rebind() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    ast::Assembly assembly;
    assembly.tag = 0x49C632C3u;
    assembly.name = builder.intern("zyJsonValue");
    assembly.base = 0xFFFFFFFFu;
    program.assemblies.push_back(assembly);
    program.type_code_aliases.emplace_back(0x49C60001u, 0x49C632C3u);

    ast::Stmt target_body;
    target_body.kind = ast::StmtKind::Block;
    ast::Method target;
    target.name = builder.intern("创建");
    target.tag = 0x04C63233u;
    target.owner = 0x49C632C3u;
    target.body = builder.add_stmt(target_body);
    target.params = {0, 0};
    program.methods.push_back(target);

    ast::VarDecl local;
    local.tag = 0x25C683E3u;
    local.type = 0x49C60001u;  // 旧 0x49 类 TAG
    local.name = builder.intern("json");
    program.vars.push_back(local);

    ast::Ref recv_ref;
    recv_ref.kind = ast::RefKind::Variable;
    recv_ref.tag = 0x25C683E3u;
    recv_ref.name = builder.intern("json");
    recv_ref.bound = 1;
    const ast::RefId recv_ref_id = builder.add_ref(recv_ref);
    ast::Expr recv;
    recv.kind = ast::ExprKind::RefExpr;
    recv.source = 0x38;
    recv.ref = recv_ref_id;
    const ast::ExprId recv_id = builder.add_expr(recv);

    const auto make_call_ref = [&]() {
        ast::Ref call_ref;
        call_ref.kind = ast::RefKind::Module;
        call_ref.tag = 0x04C683F1u;
        call_ref.lib = 0xFFFEu;
        call_ref.name = builder.intern("创建");
        call_ref.bound = 1;
        call_ref.symbol_named = 1;
        return builder.add_ref(call_ref);
    };
    // 直接接收者形态：expr_a = 接收者。
    ast::Stmt direct;
    direct.kind = ast::StmtKind::CallStmt;
    direct.ref = make_call_ref();
    direct.expr_a = recv_id;
    const ast::StmtId direct_id = builder.add_stmt(direct);
    // 链式形态：expr_a = 0（占位），接收者在 kids[0]。
    ast::NodeExtra chain_extra;
    chain_extra.call_kind =
        static_cast<std::uint8_t>(ast::CallKind::ChainMember);
    ast::Stmt chain;
    chain.kind = ast::StmtKind::CallStmt;
    chain.ref = make_call_ref();
    chain.extra = builder.add_extra(chain_extra);
    chain.kids = builder.add_expr_children(
        std::span<const ast::ExprId>(&recv_id, 1));
    const ast::StmtId chain_id = builder.add_stmt(chain);

    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    const ast::StmtId block_id = builder.add_stmt(block);
    const ast::StmtId kids[2] = {direct_id, chain_id};
    program.arena.stmts[block_id - 1].kids =
        builder.add_stmt_children(std::span<const ast::StmtId>(kids, 2));

    ast::Method caller;
    caller.name = builder.intern("caller");
    caller.tag = 0x04C60001u;
    caller.owner = 0x09000001u;
    caller.body = block_id;
    program.methods.push_back(caller);

    const bind::SymbolNameRebindStats stats =
        bind::resolve_symbol_name_refs(program);
    if (stats.module_method_refs != 2 || stats.unresolved_module_refs != 0) {
        return fail("w50k stale class rebind: stats methods=" +
                    std::to_string(stats.module_method_refs) + " unresolved=" +
                    std::to_string(stats.unresolved_module_refs));
    }
    const ast::Stmt* rebound_direct = ast::stmt_at(program, direct_id);
    const ast::Stmt* rebound_chain = ast::stmt_at(program, chain_id);
    const ast::Ref* direct_ref =
        rebound_direct != nullptr ? ast::ref_at(program, rebound_direct->ref)
                                  : nullptr;
    const ast::Ref* chain_ref =
        rebound_chain != nullptr ? ast::ref_at(program, rebound_chain->ref)
                                 : nullptr;
    if (direct_ref == nullptr || chain_ref == nullptr ||
        direct_ref->kind != ast::RefKind::Method ||
        chain_ref->kind != ast::RefKind::Method ||
        direct_ref->tag != 0x04C63233u ||
        chain_ref->tag != 0x04C63233u) {
        return fail("w50k stale class rebind: 旧 0x49 接收者未回绑到当前方法");
    }
    return {};
}

// 0x500 符号名 DLL 回绑：DLL 声明表里只有现行 TAG，旧引用 TAG 靠 0x500
// 名字唯一命中现行声明（同名多候选保持歧义，不猜）。
Status test_w50k_symbol_dll_rebind() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    ast::DllDecl dll;
    dll.tag = 0x0A8DD960u;
    dll.name = builder.intern("API_Foo");
    dll.dll_name = builder.intern("Kernel32.dll");
    dll.func_name = builder.intern("Foo");
    dll.ret_type = 0x80000301u;
    program.dlls.push_back(dll);

    ast::Ref ref;
    ref.kind = ast::RefKind::Dll;
    ref.lib = 0xFFFDu;
    ref.tag = 0x0AA2FAFAu;
    ref.name = builder.intern("API_Foo");
    ref.bound = 1;
    ref.symbol_named = 1;
    const ast::RefId ref_id = builder.add_ref(ref);

    const bind::SymbolNameRebindStats stats =
        bind::resolve_symbol_name_refs(program);
    const ast::Ref* rebound = ast::ref_at(program, ref_id);
    if (rebound == nullptr || rebound->tag != 0x0A8DD960u ||
        rebound->symbol_named != 0 || stats.dll_refs != 1 ||
        stats.ambiguous_dll_refs != 0 || stats.unresolved_dll_refs != 0 ||
        !stats.warnings.empty()) {
        return fail("w50k dll rebind: 旧 DLL TAG 未按名回绑到声明");
    }
    return {};
}

Status test_w50k_symbol_dll_rebind_ambiguous() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    for (std::uint32_t i = 0; i < 2; ++i) {
        ast::DllDecl dll;
        dll.tag = 0x0A8DD960u + i;
        dll.name = builder.intern("API_Dup");
        dll.dll_name = builder.intern("Kernel32.dll");
        dll.func_name = builder.intern("Dup");
        dll.ret_type = 0x80000301u;
        program.dlls.push_back(dll);
    }
    ast::Ref ref;
    ref.kind = ast::RefKind::Dll;
    ref.lib = 0xFFFDu;
    ref.tag = 0x0AA2FAFAu;
    ref.name = builder.intern("API_Dup");
    ref.bound = 1;
    ref.symbol_named = 1;
    const ast::RefId ref_id = builder.add_ref(ref);

    const bind::SymbolNameRebindStats stats =
        bind::resolve_symbol_name_refs(program);
    const ast::Ref* rebound = ast::ref_at(program, ref_id);
    if (rebound == nullptr || rebound->tag != 0x0AA2FAFAu ||
        rebound->symbol_named != 1 || stats.dll_refs != 0 ||
        stats.ambiguous_dll_refs != 1 ||
        stats.warnings.size() != 1 ||
        stats.warnings.front().find("DLL 命令回绑歧义") ==
            std::string::npos) {
        return fail("w50k dll rebind ambiguous: 多候选未保持歧义");
    }
    return {};
}

// 符号名平坦方法回绑（最终一致）：无关 0x49 类方法不参与候选，且本地
// 方法优先于模块导入方法。调用者放在第三个程序集，避免“同类优先”代劳。
Status test_w50k_symbol_module_flat_local_first() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);

    const auto add_impl = [&](std::string_view name, std::uint32_t tag,
                              std::uint32_t owner) {
        ast::Stmt target_body;
        target_body.kind = ast::StmtKind::Block;
        ast::Method method;
        method.name = builder.intern(name);
        method.tag = tag;
        method.owner = owner;
        method.body = builder.add_stmt(target_body);
        method.ret_type = 0x80000301u;
        program.methods.push_back(method);
    };
    add_impl("keySeting_getValue", 0x0413F8BAu, 0x0913179Du);  // 本地实现
    add_impl("keySeting_getValue", 0x04C60002u, 0x09A2D185u);  // 模块导入
    add_impl("keySeting_getValue", 0x04A28AB6u, 0x49A28D05u);  // 无关类

    ast::Assembly local;
    local.tag = 0x0913179Du;
    local.name = builder.intern("程序集_小程序_辅助");
    local.methods = {0, 1};
    program.assemblies.push_back(local);
    ast::Assembly imported;
    imported.tag = 0x09A2D185u;
    imported.name = builder.intern("__ecmod1_m_1");
    imported.methods = {1, 1};
    program.assemblies.push_back(imported);
    ast::Assembly foreign;
    foreign.tag = 0x49A28D05u;
    foreign.name = builder.intern("数据库读写类");
    foreign.base = 0xFFFFFFFFu;
    foreign.methods = {2, 1};
    program.assemblies.push_back(foreign);

    ast::Ref call_ref;
    call_ref.kind = ast::RefKind::Module;
    call_ref.tag = 0x04A2F982u;
    call_ref.lib = 0xFFFEu;
    call_ref.name = builder.intern("keySeting_getValue");
    call_ref.bound = 1;
    call_ref.symbol_named = 1;
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = builder.add_ref(call_ref);
    const ast::StmtId call_id = builder.add_stmt(call);
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    block.kids = builder.add_stmt_children(
        std::span<const ast::StmtId>(&call_id, 1));
    const ast::StmtId block_id = builder.add_stmt(block);
    ast::Method caller;
    caller.name = builder.intern("caller");
    caller.tag = 0x04010001u;
    caller.owner = 0x09000003u;
    caller.body = block_id;
    program.methods.push_back(caller);

    const std::unordered_set<std::uint32_t> imported_tags{0x04C60002u};
    const bind::SymbolNameRebindStats stats = bind::resolve_symbol_name_refs(
        program, nullptr, false, &imported_tags);
    if (stats.module_method_refs != 1 ||
        stats.ambiguous_module_refs != 0 ||
        stats.unresolved_module_refs != 0 || !stats.warnings.empty()) {
        return fail("w50k flat local first: 统计不符 refs=" +
                    std::to_string(stats.module_method_refs) + " ambiguous=" +
                    std::to_string(stats.ambiguous_module_refs));
    }
    const ast::Stmt* rebound_call = ast::stmt_at(program, call_id);
    const ast::Ref* rebound =
        rebound_call != nullptr ? ast::ref_at(program, rebound_call->ref)
                                : nullptr;
    if (rebound == nullptr || rebound->kind != ast::RefKind::Method ||
        rebound->tag != 0x0413F8BAu) {
        return fail("w50k flat local first: 未回绑到本地方法");
    }
    return {};
}

// 两个本地非类实现同名（无无关类/模块导入可过滤）：仍须报歧义，不猜。
Status test_w50k_symbol_module_flat_ambiguous_kept() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const auto add_impl = [&](std::uint32_t tag, std::uint32_t owner) {
        ast::Stmt body;
        body.kind = ast::StmtKind::Block;
        ast::Method method;
        method.name = builder.intern("同名");
        method.tag = tag;
        method.owner = owner;
        method.body = builder.add_stmt(body);
        program.methods.push_back(method);
    };
    add_impl(0x04010010u, 0x09010010u);
    add_impl(0x04010011u, 0x09010011u);

    ast::Ref call_ref;
    call_ref.kind = ast::RefKind::Module;
    call_ref.tag = 0x04A2F982u;
    call_ref.lib = 0xFFFEu;
    call_ref.name = builder.intern("同名");
    call_ref.bound = 1;
    call_ref.symbol_named = 1;
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = builder.add_ref(call_ref);
    const ast::StmtId call_id = builder.add_stmt(call);
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    block.kids = builder.add_stmt_children(
        std::span<const ast::StmtId>(&call_id, 1));
    ast::Method caller;
    caller.name = builder.intern("caller");
    caller.tag = 0x04010001u;
    caller.owner = 0x09010000u;
    caller.body = builder.add_stmt(block);
    program.methods.push_back(caller);

    const bind::SymbolNameRebindStats stats =
        bind::resolve_symbol_name_refs(program);
    const ast::Stmt* rebound_call = ast::stmt_at(program, call_id);
    const ast::Ref* rebound =
        rebound_call != nullptr ? ast::ref_at(program, rebound_call->ref)
                                : nullptr;
    if (rebound == nullptr || rebound->kind != ast::RefKind::Module ||
        rebound->tag != 0x04A2F982u || stats.module_method_refs != 0 ||
        stats.ambiguous_module_refs != 1 || stats.warnings.empty()) {
        return fail("w50k flat ambiguous: 同名多实现被误绑/未报歧义");
    }
    return {};
}

// 合成 0x500 符号名段（单条 TAG→名字，格式同 container_writer
// build_txt_symbols）：用于端到端 check 验证 0x500 旧 TAG 回绑。
std::vector<std::uint8_t> w50k_single_symbol_segment(
    std::uint32_t tag, std::string_view gbk_name) {
    std::vector<std::uint8_t> out;
    const auto put_u32 = [&out](std::uint32_t value) {
        for (int i = 0; i < 4; ++i) {
            out.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFFu));
        }
    };
    std::uint32_t sum = 0;
    for (const char raw : gbk_name) {
        const std::uint8_t byte = static_cast<std::uint8_t>(raw);
        sum += (byte >= 'a' && byte <= 'z')
                   ? static_cast<std::uint32_t>(byte - 32)
                   : static_cast<std::uint32_t>(byte);
    }
    const std::uint32_t hash =
        static_cast<std::uint32_t>(
            static_cast<std::uint8_t>(gbk_name.front())) |
        ((sum & 0xFFFFu) << 8) |
        (static_cast<std::uint32_t>((gbk_name.size() + 1) & 0xFFu) << 24);
    const std::uint32_t block_length =
        static_cast<std::uint32_t>(12 + gbk_name.size() + 1);
    put_u32(0);  // 路径长
    put_u32(1);  // 条目数
    put_u32(block_length);
    put_u32(tag);
    put_u32(hash);
    put_u32(0);  // 名字偏移
    out.insert(out.end(), gbk_name.begin(), gbk_name.end());
    out.push_back(0);
    for (int i = 0; i < 16; ++i) out.push_back(0);
    put_u32(0xFFFFFFFFu);
    return out;
}

// 端到端 check：`.e` 方法体引用旧 DLL TAG，0x500 符号段给出同名；
// 必须按名绑定到现行 DLL 声明（errors=0，不再 BIND_NOT_FOUND）。
Status test_w50k_symbol_dll_check_rebinds() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w50k dll check: 临时目录失败");
    const std::string path = common::path_join(directory, "old_dll.e");

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    ast::DllDecl dll;
    dll.tag = 0x0A8DD960u;
    dll.name = builder.intern("API_Foo");
    dll.dll_name = builder.intern("Kernel32.dll");
    dll.func_name = builder.intern("Foo");
    dll.ret_type = 0x80000301u;
    program.dlls.push_back(dll);

    ast::Ref callee;
    callee.kind = ast::RefKind::Dll;
    callee.lib = 0xFFFDu;
    callee.tag = 0x0AA2FAFAu;  // 旧 TAG，不在声明表
    callee.bound = 1;
    const ast::RefId callee_id = builder.add_ref(callee);
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.offset = 0;
    call.ref = callee_id;
    const ast::StmtId call_id = builder.add_stmt(call);
    ast::Expr zero;
    zero.kind = ast::ExprKind::Literal;
    zero.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
    zero.value = 0;
    const ast::ExprId zero_id = builder.add_expr(zero);
    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    ret.offset = 0;
    ret.expr_a = zero_id;
    const ast::StmtId ret_id = builder.add_stmt(ret);
    const ast::StmtId statements[] = {call_id, ret_id};
    ast::Stmt root;
    root.kind = ast::StmtKind::Block;
    root.offset = 0;
    root.kids = builder.add_stmt_children(statements);
    const ast::StmtId body_id = builder.add_stmt(root);

    ast::Method method;
    method.name = builder.intern("_启动子程序");
    method.tag = 0x04010001u;
    method.owner = 0x09010000u;
    method.attr = 0;
    method.ret_type = 0x80000301u;
    method.body = body_id;
    method.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(method);

    ast::Assembly assembly;
    assembly.name = builder.intern("main");
    assembly.tag = 0x09010000u;
    assembly.methods = ast::Range{0, 1};
    program.assemblies.push_back(assembly);

    writer::FromTxtMeta meta;
    meta.program_type = 1;
    meta.name = "old_dll";
    meta.faithful.symbol_names =
        w50k_single_symbol_segment(0x0AA2FAFAu, "API_Foo");
    writer::ContainerWriteRequest request;
    request.program = &program;
    request.from_txt = &meta;
    auto written = writer::write_container(request);
    if (!written.ok()) {
        remove_directory_tree(directory);
        return fail("w50k dll check: 写 .e: " +
                    written.status().to_string());
    }
    if (auto status = common::write_all(path, written.value());
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const CliResult checked = run_cli({"check", path});
    remove_directory_tree(directory);
    if (checked.code != 0 ||
        checked.out.find("errors=0") == std::string::npos ||
        checked.err.find("BIND_NOT_FOUND") != std::string::npos ||
        checked.err.find("BIND_MODULE_SYMBOL") != std::string::npos ||
        checked.out.find("BIND_NOT_FOUND") != std::string::npos) {
        return fail("w50k dll check: 仍旧 TAG 未回绑 code=" +
                    std::to_string(checked.code) + " out=" + checked.out +
                    " err=" + checked.err);
    }
    return {};
}

// 端到端 check：`.e` 平坦调用旧方法 TAG（0x500 给出名字），同名候选含
// 本地方法/无关 0x49 类方法；必须过滤无关类并本地唯一命中，不产生
// 0x500 回绑歧义/BIND_MODULE_SYMBOL 警告。
Status test_w50k_symbol_flat_check_rebinds() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w50k flat check: 临时目录失败");
    const std::string path = common::path_join(directory, "old_flat.e");

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const auto make_return_method = [&](std::string_view name,
                                        std::uint32_t tag, std::uint32_t owner,
                                        int value) -> ast::Method {
        ast::Expr lit;
        lit.kind = ast::ExprKind::Literal;
        lit.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
        lit.value = value;
        const ast::ExprId lit_id = builder.add_expr(lit);
        ast::Stmt ret;
        ret.kind = ast::StmtKind::Return;
        ret.offset = 0;
        ret.expr_a = lit_id;
        const ast::StmtId ret_id = builder.add_stmt(ret);
        ast::Stmt root;
        root.kind = ast::StmtKind::Block;
        root.offset = 0;
        root.kids = builder.add_stmt_children(
            std::span<const ast::StmtId>(&ret_id, 1));
        ast::Method method;
        method.name = builder.intern(name);
        method.tag = tag;
        method.owner = owner;
        method.attr = 0;
        method.ret_type = 0x80000301u;
        method.body = builder.add_stmt(root);
        method.extra.origin =
            static_cast<std::uint8_t>(ast::Origin::FromTxt);
        return method;
    };
    program.methods.push_back(
        make_return_method("Foo", 0x0413F8BAu, 0x09010000u, 1));
    program.methods.push_back(
        make_return_method("Foo", 0x04A28AB6u, 0x49A28D05u, 2));

    // 调用者：平坦调用旧方法 TAG 0x04A2F982（0x500 名字 Foo）。
    ast::Ref callee;
    callee.kind = ast::RefKind::Method;
    callee.lib = 0xFFFEu;
    callee.tag = 0x04A2F982u;
    callee.bound = 1;
    const ast::RefId callee_id = builder.add_ref(callee);
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.offset = 0;
    call.ref = callee_id;
    const ast::StmtId call_id = builder.add_stmt(call);
    ast::Expr zero;
    zero.kind = ast::ExprKind::Literal;
    zero.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
    zero.value = 0;
    const ast::ExprId zero_id = builder.add_expr(zero);
    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    ret.offset = 0;
    ret.expr_a = zero_id;
    const ast::StmtId ret_id = builder.add_stmt(ret);
    const ast::StmtId statements[] = {call_id, ret_id};
    ast::Stmt root;
    root.kind = ast::StmtKind::Block;
    root.offset = 0;
    root.kids = builder.add_stmt_children(statements);
    ast::Method caller;
    caller.name = builder.intern("_启动子程序");
    caller.tag = 0x04010002u;
    caller.owner = 0x09010000u;
    caller.attr = 0;
    caller.ret_type = 0x80000301u;
    caller.body = builder.add_stmt(root);
    caller.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(caller);

    ast::Assembly local;
    local.name = builder.intern("main");
    local.tag = 0x09010000u;
    local.methods = ast::Range{0, 2};
    program.assemblies.push_back(local);
    ast::Assembly foreign;
    foreign.name = builder.intern("ForeignClass");
    foreign.tag = 0x49A28D05u;
    foreign.base = 0xFFFFFFFFu;
    foreign.methods = ast::Range{1, 1};
    program.assemblies.push_back(foreign);

    writer::FromTxtMeta meta;
    meta.program_type = 1;
    meta.name = "old_flat";
    meta.faithful.symbol_names =
        w50k_single_symbol_segment(0x04A2F982u, "Foo");
    writer::ContainerWriteRequest request;
    request.program = &program;
    request.from_txt = &meta;
    auto written = writer::write_container(request);
    if (!written.ok()) {
        remove_directory_tree(directory);
        return fail("w50k flat check: 写 .e: " +
                    written.status().to_string());
    }
    if (auto status = common::write_all(path, written.value());
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const CliResult checked = run_cli({"check", path});
    remove_directory_tree(directory);
    if (checked.code != 0 ||
        checked.out.find("errors=0") == std::string::npos ||
        checked.err.find("回绑歧义") != std::string::npos ||
        checked.err.find("BIND_MODULE_SYMBOL") != std::string::npos ||
        checked.out.find("BIND_MODULE_SYMBOL") != std::string::npos) {
        return fail("w50k flat check: 未按本地优先回绑 code=" +
                    std::to_string(checked.code) + " out=" + checked.out +
                    " err=" + checked.err);
    }
    return {};
}

// 未绑定 Module（无可回绑实现）的 codegen 诊断必须含方法名、TAG、
// lib=0xFFFE，并把 19B 声明桩分类为“无实现体”，不得泛化成 statement 未实现。
Status test_w50k_module_unbound_diagnostic() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    // 同名声明桩（19B，无实现体）。
    ast::Stmt stub_body;
    stub_body.kind = ast::StmtKind::Block;
    ast::Method stub;
    stub.name = builder.intern("无体方法");
    stub.tag = 0x04C63233u;
    stub.owner = 0x49C632C3u;
    stub.body = builder.add_stmt(stub_body);
    stub.extra.code_len = 19;
    program.methods.push_back(stub);

    ast::Ref call_ref;
    call_ref.kind = ast::RefKind::Module;
    call_ref.tag = 0x04C60001u;
    call_ref.lib = 0xFFFEu;
    call_ref.name = builder.intern("无体方法");
    call_ref.bound = 1;
    call_ref.symbol_named = 1;
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = builder.add_ref(call_ref);
    const ast::StmtId call_id = builder.add_stmt(call);
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    block.kids = builder.add_stmt_children(
        std::span<const ast::StmtId>(&call_id, 1));
    const ast::StmtId block_id = builder.add_stmt(block);
    ast::Method caller;
    caller.name = builder.intern("caller");
    caller.tag = 0x04C60001u;
    caller.owner = 0x09000001u;
    caller.body = block_id;
    program.methods.push_back(caller);

    auto code = codegen::generate_method(program, program.methods.back(),
                                         codegen::MethodLayout{});
    if (code.ok()) {
        return fail("w50k module diagnostic: 未绑定模块调用被静默发射");
    }
    const std::string message = code.status().message();
    if (message.find("module method") == std::string::npos ||
        message.find("无体方法") == std::string::npos ||
        message.find("0x04C60001") == std::string::npos ||
        message.find("lib=0xFFFE") == std::string::npos ||
        message.find("无实现体") == std::string::npos) {
        return fail("w50k module diagnostic: 缺少方法名/TAG/无实现体分类: " +
                    message);
    }
    return {};
}

// R15-14：模块内联的窗口程序集方法/旧方法 TAG 的按名回绑。
// 模块 `.ec` 里的旧 TAG（如 0x043DE28D）只由 0x500 符号段提供名字，
// 导入后必须回到消费者侧唯一同名实现；窗口程序集方法（0x19）是平坦
// 调用，同名唯一即可绑定。
Status test_r15_modwin_bind_old_tag() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    ast::Stmt target_body;
    target_body.kind = ast::StmtKind::Block;
    ast::Method target;
    target.name = builder.intern("_窗口_按钮_被单击");
    target.tag = 0x04A00011u;
    target.owner = 0x19A00001u;  // 窗口程序集
    target.body = builder.add_stmt(target_body);
    target.params = {0, 0};
    program.methods.push_back(target);

    ast::Ref call_ref;
    call_ref.kind = ast::RefKind::Module;
    call_ref.tag = 0x043DE28Du;
    call_ref.lib = 0xFFFEu;
    call_ref.name = builder.intern("_窗口_按钮_被单击");
    call_ref.bound = 1;
    call_ref.symbol_named = 1;
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = builder.add_ref(call_ref);
    const ast::StmtId call_id = builder.add_stmt(call);
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    block.kids = builder.add_stmt_children(
        std::span<const ast::StmtId>(&call_id, 1));
    const ast::StmtId block_id = builder.add_stmt(block);
    ast::Method caller;
    caller.name = builder.intern("caller");
    caller.tag = 0x04C60001u;
    caller.owner = 0x09000001u;
    caller.body = block_id;
    program.methods.push_back(caller);

    const bind::SymbolNameRebindStats stats =
        bind::resolve_symbol_name_refs(program);
    if (stats.module_method_refs != 1 || stats.unresolved_module_refs != 0) {
        return fail("r15_modwin_bind_old_tag: stats methods=" +
                    std::to_string(stats.module_method_refs) + " unresolved=" +
                    std::to_string(stats.unresolved_module_refs));
    }
    const ast::Stmt* rebound = ast::stmt_at(program, call_id);
    const ast::Ref* ref =
        rebound != nullptr ? ast::ref_at(program, rebound->ref) : nullptr;
    if (ref == nullptr || ref->kind != ast::RefKind::Method ||
        ref->tag != 0x04A00011u) {
        return fail("r15_modwin_bind_old_tag: 未回绑到窗口程序集方法");
    }
    return {};
}

// 同名多候选（两个类各一个 取属性）：接收者静态类型必须消歧到所属类，
// 不能按方法表顺序猜。
Status test_r15_modwin_bind_owner_disambiguates() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    for (const auto& [tag, cls] : {std::pair{0x04C00011u, 0x49C00001u},
                                   std::pair{0x04C00012u, 0x49C00002u}}) {
        ast::Assembly assembly;
        assembly.tag = cls;
        assembly.name = builder.intern(cls == 0x49C00001u ? "类A" : "类B");
        assembly.base = 0xFFFFFFFFu;
        program.assemblies.push_back(assembly);
        ast::Stmt body;
        body.kind = ast::StmtKind::Block;
        ast::Method method;
        method.name = builder.intern("取属性");
        method.tag = tag;
        method.owner = cls;
        method.body = builder.add_stmt(body);
        method.params = {0, 0};
        program.methods.push_back(method);
    }

    ast::VarDecl recv_var;
    recv_var.tag = 0x25C00001u;
    recv_var.type = 0x49C00002u;  // 类B
    recv_var.name = builder.intern("obj");
    program.vars.push_back(recv_var);
    ast::Ref recv_ref;
    recv_ref.kind = ast::RefKind::Variable;
    recv_ref.tag = recv_var.tag;
    recv_ref.name = recv_var.name;
    recv_ref.bound = 1;
    ast::Expr recv;
    recv.kind = ast::ExprKind::RefExpr;
    recv.source = 0x38;
    recv.ref = builder.add_ref(recv_ref);
    const ast::ExprId recv_id = builder.add_expr(recv);

    ast::Ref call_ref;
    call_ref.kind = ast::RefKind::Module;
    call_ref.tag = 0x043DE28Du;
    call_ref.lib = 0xFFFEu;
    call_ref.name = builder.intern("取属性");
    call_ref.bound = 1;
    call_ref.symbol_named = 1;
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = builder.add_ref(call_ref);
    call.expr_a = recv_id;
    const ast::StmtId call_id = builder.add_stmt(call);
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    block.kids = builder.add_stmt_children(
        std::span<const ast::StmtId>(&call_id, 1));
    const ast::StmtId block_id = builder.add_stmt(block);
    ast::Method caller;
    caller.name = builder.intern("caller");
    caller.tag = 0x04C60001u;
    caller.owner = 0x09000001u;
    caller.body = block_id;
    program.methods.push_back(caller);

    const bind::SymbolNameRebindStats stats =
        bind::resolve_symbol_name_refs(program);
    const ast::Stmt* rebound = ast::stmt_at(program, call_id);
    const ast::Ref* ref =
        rebound != nullptr ? ast::ref_at(program, rebound->ref) : nullptr;
    if (stats.module_method_refs != 1 || stats.unresolved_module_refs != 0 ||
        ref == nullptr || ref->kind != ast::RefKind::Method ||
        ref->tag != 0x04C00012u) {
        return fail("r15_modwin_bind_owner: 未按接收者类型消歧到类B");
    }
    return {};
}

// 无同名候选：必须保留 RefKind::Module（codegen 报“模块方法未绑定”），
// 不能按名猜测或静默发射。
Status test_r15_modwin_bind_unresolved() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    ast::Stmt body;
    body.kind = ast::StmtKind::Block;
    ast::Method other;
    other.name = builder.intern("其它方法");
    other.tag = 0x04C00011u;
    other.owner = 0x49C00001u;
    other.body = builder.add_stmt(body);
    other.params = {0, 0};
    program.methods.push_back(other);

    const std::uint32_t old_tag = 0x043DE28Du;
    ast::Ref call_ref;
    call_ref.kind = ast::RefKind::Module;
    call_ref.tag = old_tag;
    call_ref.lib = 0xFFFEu;
    call_ref.name = builder.intern("不存在的模块方法");
    call_ref.bound = 1;
    call_ref.symbol_named = 1;
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = builder.add_ref(call_ref);
    const ast::StmtId call_id = builder.add_stmt(call);
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    block.kids = builder.add_stmt_children(
        std::span<const ast::StmtId>(&call_id, 1));
    const ast::StmtId block_id = builder.add_stmt(block);
    ast::Method caller;
    caller.name = builder.intern("caller");
    caller.tag = 0x04C60001u;
    caller.owner = 0x09000001u;
    caller.body = block_id;
    program.methods.push_back(caller);

    const bind::SymbolNameRebindStats stats =
        bind::resolve_symbol_name_refs(program);
    const ast::Stmt* rebound = ast::stmt_at(program, call_id);
    const ast::Ref* ref =
        rebound != nullptr ? ast::ref_at(program, rebound->ref) : nullptr;
    if (stats.module_method_refs != 0 || stats.unresolved_module_refs != 1 ||
        ref == nullptr || ref->kind != ast::RefKind::Module ||
        ref->tag != old_tag) {
        return fail("r15_modwin_bind_unresolved: 无候选被错误绑定/吞掉");
    }
    return {};
}

// 旧成员 TAG 按“owner 别名 → 当前类型 + 成员名唯一”迁移；同名多候选
// 必须保留原 TAG 并记歧义，不得按位置/偏移猜测。
Status test_w50k_symbol_member_rebind(bool ambiguous) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    ast::VarDecl member;
    member.tag = 0x35000001u;
    member.type = 0x80000301u;
    member.name = builder.intern("字段");
    program.vars.push_back(member);
    if (ambiguous) {
        ast::VarDecl second;
        second.tag = 0x35000002u;
        second.type = 0x80000301u;
        second.name = builder.intern("字段");
        program.vars.push_back(second);
    }
    ast::TypeDecl type;
    type.tag = 0x41000002u;
    type.name = builder.intern("数据类型_A");
    type.members = {0, static_cast<std::uint32_t>(program.vars.size())};
    program.types.push_back(type);
    program.type_code_aliases.emplace_back(0x41000001u, 0x41000002u);

    ast::Ref recv_ref;
    recv_ref.kind = ast::RefKind::Variable;
    recv_ref.tag = 0x25000001u;
    recv_ref.bound = 1;
    const ast::RefId recv_ref_id = builder.add_ref(recv_ref);
    ast::Expr recv;
    recv.kind = ast::ExprKind::RefExpr;
    recv.ref = recv_ref_id;
    const ast::ExprId recv_id = builder.add_expr(recv);

    ast::Ref member_ref;
    member_ref.kind = ast::RefKind::Member;
    member_ref.tag = 0x35000009u;  // 旧成员 TAG，声明表不存在
    member_ref.name = builder.intern("字段");
    member_ref.bound = 1;
    member_ref.symbol_named = 1;
    const ast::RefId member_ref_id = builder.add_ref(member_ref);
    ast::Expr access;
    access.kind = ast::ExprKind::Member;
    access.u32a = 0x41000001u;  // 旧 owner 别名
    access.ref = member_ref_id;
    access.expr_a = recv_id;
    const ast::ExprId access_id = builder.add_expr(access);

    const bind::SymbolNameRebindStats stats =
        bind::resolve_symbol_name_refs(program);
    const ast::Expr* rebound_expr = ast::expr_at(program, access_id);
    const ast::Ref* rebound_ref = ast::ref_at(program, member_ref_id);
    if (rebound_expr == nullptr || rebound_ref == nullptr) {
        return fail("w50k member rebind: 节点丢失");
    }
    if (ambiguous) {
        if (rebound_expr->u32a != 0x41000001u ||
            rebound_ref->tag != 0x35000009u ||
            stats.ambiguous_member_refs != 1 ||
            stats.warnings.empty()) {
            return fail("w50k member rebind: 多候选未保留原 TAG/诊断");
        }
        return {};
    }
    if (stats.member_refs != 1 || rebound_expr->u32a != 0x41000002u ||
        rebound_ref->tag != 0x35000001u) {
        return fail("w50k member rebind: 唯一成员未迁移");
    }
    return {};
}

Status test_w50k_symbol_member_rebind_ok() {
    return test_w50k_symbol_member_rebind(false);
}

Status test_w50k_symbol_member_ambiguous() {
    return test_w50k_symbol_member_rebind(true);
}

// 旧模块常量 TAG 按 0x500 名迁移；当前常量表同名多候选（跨模块）时
// 保留诊断，不跨模块猜。
Status test_w50k_symbol_constant_rebind(bool ambiguous) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    ast::ConstDecl constant;
    constant.tag = 0x18700001u;
    constant.name = builder.intern("portType_nb");
    program.consts.push_back(constant);
    if (ambiguous) {
        ast::ConstDecl other;
        other.tag = 0x18700002u;
        other.name = builder.intern("portType_nb");
        program.consts.push_back(other);
    }

    ast::Ref ref;
    ref.kind = ast::RefKind::Constant;
    ref.tag = 0x1871F859u;  // 旧导入 TAG
    ref.name = builder.intern("portType_nb");
    ref.bound = 1;
    ref.symbol_named = 1;
    const ast::RefId ref_id = builder.add_ref(ref);

    const bind::SymbolNameRebindStats stats =
        bind::resolve_symbol_name_refs(program);
    const ast::Ref* rebound = ast::ref_at(program, ref_id);
    if (rebound == nullptr) return fail("w50k constant rebind: ref 丢失");
    if (ambiguous) {
        if (rebound->tag != 0x1871F859u ||
            stats.ambiguous_constant_refs != 1 || stats.warnings.empty()) {
            return fail("w50k constant rebind: 多候选未保留原 TAG/诊断");
        }
        return {};
    }
    if (stats.constant_refs != 1 || rebound->tag != 0x18700001u) {
        return fail("w50k constant rebind: 唯一常量未迁移");
    }
    return {};
}

Status test_w50k_symbol_constant_rebind_ok() {
    return test_w50k_symbol_constant_rebind(false);
}

Status test_w50k_symbol_constant_ambiguous() {
    return test_w50k_symbol_constant_rebind(true);
}

// owner 收窄：旧块序号与模块常量区间同一 delta 对齐，且支持数严格最大。
// 两个模块有同名常量（c2/c3）时仍能绑定到支持数更高的模块区间。
void w50k_add_constant_space(model::ModuleInfo& info, std::uint32_t first,
                             std::uint32_t count) {
    model::ModuleRecord record;
    record.spaces.push_back(model::ModuleSpace{first, count});
    info.modules.modules.push_back(std::move(record));
}

void w50k_add_old_symbol(model::ModuleInfo& info, std::uint32_t tag,
                         std::string_view name) {
    model::SymbolName symbol;
    symbol.tag = tag;
    symbol.name = std::string(name);
    info.symbols.entries.push_back(std::move(symbol));
}

void w50k_add_const(ast::Program& program, ast::AstBuilder& builder,
                    std::uint32_t tag, std::string_view name) {
    ast::ConstDecl constant;
    constant.tag = tag;
    constant.name = builder.intern(name);
    program.consts.push_back(constant);
}

Status test_w50k_symbol_constant_owner_narrow() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    // 模块 A：c0..c7 连续（支持数 6）；模块 B：仅同名 c2/c3（支持数 2）。
    for (std::uint32_t i = 0; i < 8; ++i) {
        w50k_add_const(program, builder, 0x18710000u + i,
                       "c" + std::to_string(i));
    }
    w50k_add_const(program, builder, 0x18720000u, "c2");
    w50k_add_const(program, builder, 0x18720001u, "c3");

    model::ModuleInfo info;
    w50k_add_constant_space(info, 0x18710000u, 8);
    w50k_add_constant_space(info, 0x18720000u, 2);
    for (std::uint32_t i = 0; i < 6; ++i) {
        w50k_add_old_symbol(info, 0x18700000u + i, "c" + std::to_string(i));
    }
    const model::ModuleInfoScope scope(&info);

    ast::Ref ref;
    ref.kind = ast::RefKind::Constant;
    ref.tag = 0x18700002u;
    ref.name = builder.intern("c2");
    ref.bound = 1;
    ref.symbol_named = 1;
    const ast::RefId ref_id = builder.add_ref(ref);

    const bind::SymbolNameRebindStats stats =
        bind::resolve_symbol_name_refs(program);
    const ast::Ref* rebound = ast::ref_at(program, ref_id);
    if (rebound == nullptr) return fail("const owner: ref 丢失");
    if (stats.constant_owner_blocks != 1 ||
        stats.constant_owner_refs != 1 || stats.constant_refs != 1) {
        return fail("const owner: 统计不符 blocks=" +
                    std::to_string(stats.constant_owner_blocks) + " owner=" +
                    std::to_string(stats.constant_owner_refs) + " consts=" +
                    std::to_string(stats.constant_refs));
    }
    if (rebound->tag != 0x18710002u || rebound->symbol_named != 0) {
        return fail("const owner: 未绑定到支持数最高的模块区间 tag=0x" +
                    std::to_string(rebound->tag));
    }
    return {};
}

// delta 不一致或候选不足：不得猜 owner，也不得按全局唯一误绑；
// c0 在两个模块同名 → 保留原 TAG 并计歧义。
Status test_w50k_symbol_constant_owner_insufficient() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    w50k_add_const(program, builder, 0x18710000u, "c0");
    w50k_add_const(program, builder, 0x18710003u, "c1");
    w50k_add_const(program, builder, 0x18710006u, "c2");
    w50k_add_const(program, builder, 0x18720001u, "c0");
    w50k_add_const(program, builder, 0x18720003u, "c1");
    w50k_add_const(program, builder, 0x18720005u, "c2");

    model::ModuleInfo info;
    w50k_add_constant_space(info, 0x18710000u, 8);
    w50k_add_constant_space(info, 0x18720000u, 8);
    w50k_add_old_symbol(info, 0x18700000u, "c0");
    w50k_add_old_symbol(info, 0x18700001u, "c1");
    w50k_add_old_symbol(info, 0x18700002u, "c2");
    const model::ModuleInfoScope scope(&info);

    ast::Ref ref;
    ref.kind = ast::RefKind::Constant;
    ref.tag = 0x18700000u;
    ref.name = builder.intern("c0");
    ref.bound = 1;
    ref.symbol_named = 1;
    const ast::RefId ref_id = builder.add_ref(ref);

    const bind::SymbolNameRebindStats stats =
        bind::resolve_symbol_name_refs(program);
    const ast::Ref* rebound = ast::ref_at(program, ref_id);
    if (rebound == nullptr) return fail("const owner bad: ref 丢失");
    if (stats.constant_owner_blocks != 0 ||
        stats.constant_owner_unresolved_blocks != 1 ||
        stats.constant_owner_refs != 0) {
        return fail("const owner bad: 不应推断 owner blocks=" +
                    std::to_string(stats.constant_owner_blocks) +
                    " unresolved_blocks=" +
                    std::to_string(stats.constant_owner_unresolved_blocks));
    }
    if (rebound->tag != 0x18700000u || rebound->symbol_named != 1 ||
        stats.ambiguous_constant_refs != 1) {
        char detail[128] = {0};
        std::snprintf(detail, sizeof(detail),
                      "tag=0x%08X named=%u amb=%zu owner_refs=%zu", rebound->tag,
                      static_cast<unsigned>(rebound->symbol_named),
                      stats.ambiguous_constant_refs,
                      stats.constant_owner_refs);
        return fail(std::string("const owner bad: 未保留原 TAG/歧义 ") +
                    detail);
    }
    return {};
}

// 有 0x0C 模块记录但旧 TAG 不构成可推断的旧块（块太小）时，
// 全局唯一名字仍走原路径。
Status test_w50k_symbol_constant_global_unique_fallback() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    w50k_add_const(program, builder, 0x18740001u, "unique_c");

    model::ModuleInfo info;
    w50k_add_constant_space(info, 0x18740000u, 8);
    w50k_add_old_symbol(info, 0x18730001u, "unique_c");
    const model::ModuleInfoScope scope(&info);

    ast::Ref ref;
    ref.kind = ast::RefKind::Constant;
    ref.tag = 0x18730001u;
    ref.name = builder.intern("unique_c");
    ref.bound = 1;
    ref.symbol_named = 1;
    const ast::RefId ref_id = builder.add_ref(ref);

    const bind::SymbolNameRebindStats stats =
        bind::resolve_symbol_name_refs(program);
    const ast::Ref* rebound = ast::ref_at(program, ref_id);
    if (rebound == nullptr) return fail("const global fallback: ref 丢失");
    if (rebound->tag != 0x18740001u || rebound->symbol_named != 0 ||
        stats.constant_refs != 1 || stats.constant_owner_refs != 0) {
        return fail("const global fallback: 全局唯一路径回归 consts=" +
                    std::to_string(stats.constant_refs) + " owner=" +
                    std::to_string(stats.constant_owner_refs));
    }
    return {};
}

Status test_w50k_undeclared_usage() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    // 已知目标类型 0x413D0CDF（成员 0x353D0F5D）。
    ast::VarDecl member;
    member.tag = 0x353D0F5Du;
    member.type = 0x80000301u;
    member.name = builder.intern("字段");
    program.vars.push_back(member);
    ast::TypeDecl type;
    type.tag = 0x413D0CDFu;
    type.name = builder.intern("结构");
    type.members = {0, 1};
    program.types.push_back(type);

    // 取数组成员数(未声明 0x25225953)
    ast::Ref array_ref;
    array_ref.kind = ast::RefKind::Variable;
    array_ref.tag = 0x25225953u;
    array_ref.bound = 1;
    const ast::RefId array_ref_id = builder.add_ref(array_ref);
    ast::Expr array_expr;
    array_expr.kind = ast::ExprKind::RefExpr;
    array_expr.source = 0x1D;
    array_expr.ref = array_ref_id;
    const ast::ExprId array_expr_id = builder.add_expr(array_expr);
    ast::Ref count_ref;
    count_ref.kind = ast::RefKind::Core;
    count_ref.tag = 56u;
    count_ref.bound = 1;
    const ast::RefId count_ref_id = builder.add_ref(count_ref);
    ast::Expr count_call;
    count_call.kind = ast::ExprKind::CallExpr;
    count_call.ref = count_ref_id;
    const ast::ExprId count_kids[1] = {array_expr_id};
    count_call.kids =
        builder.add_expr_children(std::span<const ast::ExprId>(count_kids, 1));
    const ast::ExprId count_call_id = builder.add_expr(count_call);

    // Member(未声明 0x253D15EE, 成员 0x353D0F5D, owner 0x413D0CDF)
    ast::Ref base_ref;
    base_ref.kind = ast::RefKind::Variable;
    base_ref.tag = 0x253D15EEu;
    base_ref.bound = 1;
    const ast::RefId base_ref_id = builder.add_ref(base_ref);
    ast::Expr base_expr;
    base_expr.kind = ast::ExprKind::RefExpr;
    base_expr.source = 0x1D;
    base_expr.ref = base_ref_id;
    const ast::ExprId base_expr_id = builder.add_expr(base_expr);
    ast::Ref member_ref;
    member_ref.kind = ast::RefKind::Member;
    member_ref.tag = 0x353D0F5Du;
    member_ref.bound = 1;
    const ast::RefId member_ref_id = builder.add_ref(member_ref);
    ast::Expr member_expr;
    member_expr.kind = ast::ExprKind::Member;
    member_expr.expr_a = base_expr_id;
    member_expr.ref = member_ref_id;
    member_expr.u32a = 0x413D0CDFu;
    const ast::ExprId member_expr_id = builder.add_expr(member_expr);

    // Return(count_call) + Return(member_expr) 保证两种用法都被访问。
    ast::Stmt ret1;
    ret1.kind = ast::StmtKind::Return;
    ret1.expr_a = count_call_id;
    const ast::StmtId ret1_id = builder.add_stmt(ret1);
    ast::Stmt ret2;
    ret2.kind = ast::StmtKind::Return;
    ret2.expr_a = member_expr_id;
    const ast::StmtId ret2_id = builder.add_stmt(ret2);
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    const ast::StmtId block_id = builder.add_stmt(block);
    const ast::StmtId stmts[2] = {ret1_id, ret2_id};
    program.arena.stmts[block_id - 1].kids =
        builder.add_stmt_children(std::span<const ast::StmtId>(stmts, 2));
    ast::Method method;
    method.name = builder.intern("m");
    method.tag = 0x04000002u;
    method.owner = 0x09000002u;
    method.body = block_id;
    program.methods.push_back(method);

    std::unordered_map<std::uint32_t, bind::UndeclaredLocalUsage> usage;
    bind::collect_undeclared_local_usage(program, {}, usage);
    const auto array = usage.find(0x25225953u);
    if (array == usage.end() || !array->second.used_as_array) {
        return fail("w50k undeclared: 取数组成员数实参未定型为数组");
    }
    const auto base = usage.find(0x253D15EEu);
    if (base == usage.end() || !base->second.has_member_base ||
        base->second.member_owner != 0x413D0CDFu ||
        base->second.member_tags.size() != 1 ||
        base->second.member_tags.front() != 0x353D0F5Du) {
        return fail("w50k undeclared: Member 基址 owner/成员未记录");
    }
    return {};
}

// ---------- 批 B+D：0x0C low24 区间与不可恢复诊断 ----------

// JBec 记录 `0x283BA61E:1096` 实际覆盖 2×0x28 + 1094×0x18；区间比较必须
// 用低 24 位序号，否则 1094 条 0x18 常量全部漏判。
Status test_w39_module_range_low24() {
    using bind::module_range_contains;
    const std::uint32_t first = 0x283BA61Eu;
    const std::uint32_t count = 1096u;
    if (!module_range_contains(first, count, 0x283BA61Eu) ||
        !module_range_contains(first, count, 0x283BA61Fu)) {
        return fail("w39 range: 0x28 首段未命中");
    }
    if (!module_range_contains(first, count, 0x183BA620u) ||
        !module_range_contains(first, count, 0x183BAA65u)) {
        return fail("w39 range: 跨空间 0x18 段未命中");
    }
    if (module_range_contains(first, count, 0x183BA61Du)) {
        return fail("w39 range: 首 TAG 之前的序号误判命中");
    }
    if (module_range_contains(first, count, 0x183BAA66u)) {
        return fail("w39 range: 越过 count 的序号误判命中");
    }
    if (module_range_contains(first, 0u, 0x283BA61Eu)) {
        return fail("w39 range: count=0 误判命中");
    }
    if (!module_range_contains(0x18010003u, 5u, 0x28010005u)) {
        return fail("w39 range: 常量空间（0x18/0x28）应允许跨空间");
    }
    return {};
}

// 不同空间（非常量家族）即使 low24 相同也不得命中；同空间仍按序号比较。
Status test_w39_module_range_space_isolation() {
    using bind::module_range_contains;
    if (module_range_contains(0x04000010u, 16u, 0x41000012u)) {
        return fail("w39 range: 方法区间误命中同 low24 的类型 TAG");
    }
    if (module_range_contains(0x49000010u, 16u, 0x19000012u)) {
        return fail("w39 range: 类区间误命中同 low24 的窗口 TAG");
    }
    if (!module_range_contains(0x04000010u, 16u, 0x04000012u)) {
        return fail("w39 range: 同空间方法 TAG 未命中");
    }
    return {};
}

// 缺失常量诊断：0x500 名字可用时必须带上名称与“无唯一同名常量”分类；
// 无名字时不得伪造 0x500 名称，仍保留可定位的 TAG。
Status test_w39_missing_const_diagnostic() {
    ast::Program program;
    ast::Ref ref;
    ref.tag = 0x28225C3Cu;
    ref.kind = ast::RefKind::Constant;
    ref.bound = 1;
    ref.name = program.arena.strings.intern("EXE_EntryView");
    ref.symbol_named = 1;
    const std::string named =
        codegen::missing_const_reference_error(program, &ref);
    if (named.find("0x28225C3C") == std::string::npos ||
        named.find("EXE_EntryView") == std::string::npos ||
        named.find("无唯一同名常量") == std::string::npos) {
        return fail("w39 diag: 0x500 名称/分类缺失: " + named);
    }
    ref.symbol_named = 0;
    const std::string unnamed =
        codegen::missing_const_reference_error(program, &ref);
    if (unnamed.find("0x28225C3C") == std::string::npos) {
        return fail("w39 diag: 无名常量缺少 TAG: " + unnamed);
    }
    if (unnamed.find("0x500 名") != std::string::npos) {
        return fail("w39 diag: 无 0x500 名字时伪造了名称: " + unnamed);
    }
    return {};
}

// 常量恢复测试用参考块：[u32 块体长][u16 flags][名 NUL][备注 NUL][值]。
std::vector<std::uint8_t> w39_reference_raw_block(
    std::string_view name, std::string_view remark,
    const std::vector<std::uint8_t>& payload) {
    const std::uint32_t body = static_cast<std::uint32_t>(
        2 + name.size() + 1 + remark.size() + 1 + 4 + payload.size());
    std::vector<std::uint8_t> raw;
    raw.reserve(4 + body);
    const auto push_u32 = [&raw](std::uint32_t value) {
        for (int i = 0; i < 4; ++i) {
            raw.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFFu));
        }
    };
    push_u32(body);
    raw.push_back(0);  // flags 低字节
    raw.push_back(0);  // flags 高字节
    raw.insert(raw.end(), name.begin(), name.end());
    raw.push_back(0);
    raw.insert(raw.end(), remark.begin(), remark.end());
    raw.push_back(0);
    push_u32(static_cast<std::uint32_t>(payload.size()));
    raw.insert(raw.end(), payload.begin(), payload.end());
    return raw;
}

// exe --recover-constants：参考 .e 同 TAG/同名资源常量补齐缺失声明后，
// 0x500 旧 TAG 引用被按名回绑，codegen 能查到恢复值。
Status test_constant_recover_missing() {
    ast::Program program;
    const ast::StringId name =
        program.arena.strings.intern("EXE_Update");
    ast::Ref ref;
    ref.tag = 0x280201D2u;
    ref.name = name;
    ref.kind = ast::RefKind::Constant;
    ref.bound = 1;
    ref.symbol_named = 1;
    program.arena.refs.push_back(ref);

    const std::vector<std::uint8_t> payload = {0x4D, 0x5A, 0x90, 0x00,
                                               0x03, 0x00};
    bind::ReferenceConstantSource source;
    source.path = "ref.e";
    bind::ReferenceConstant constant;
    constant.tag = 0x280201D2u;
    constant.kind = ast::LitKind::ByteSet;
    constant.name = "EXE_Update";
    constant.bytes = payload;
    constant.raw_block =
        w39_reference_raw_block(constant.name, "", payload);
    source.constants.push_back(constant);

    const std::array<bind::ReferenceConstantSource, 1> sources{source};
    const bind::ConstantRecoveryReport report =
        bind::recover_missing_constants(program, sources);
    if (report.recovered != 1 || report.skipped != 0) {
        return fail("const_recover: recovered=" +
                    std::to_string(report.recovered) + " skipped=" +
                    std::to_string(report.skipped));
    }
    if (program.consts.size() != 1) {
        return fail("const_recover: 常量声明数=" +
                    std::to_string(program.consts.size()));
    }
    const ast::ConstDecl& decl = program.consts.front();
    if (decl.tag != 0x280201D2u ||
        std::string(ast::string_at(program, decl.name)) != "EXE_Update") {
        return fail("const_recover: TAG/名不匹配");
    }
    if (decl.kind != ast::LitKind::ByteSet ||
        decl.bytes.count != payload.size() ||
        program.arena.blobs[decl.bytes.begin] != 0x4D) {
        return fail("const_recover: 资源值未复制");
    }
    if (report.log.size() != 1 ||
        report.log.front().find("0x280201D2") == std::string::npos ||
        report.log.front().find("EXE_Update") == std::string::npos ||
        report.log.front().find("len=6") == std::string::npos) {
        return fail("const_recover: 成功日志缺失: " +
                    (report.log.empty() ? std::string() : report.log.front()));
    }

    // 补声明后既有按名回绑清掉 symbol_named；codegen 按 TAG 可查到声明，
    // 不再走 missing_const_reference_error。
    (void)bind::resolve_symbol_name_refs(program);
    if (program.arena.refs.front().symbol_named != 0) {
        return fail("const_recover: 旧 TAG 引用未按名回绑");
    }
    const bool found = std::any_of(
        program.consts.begin(), program.consts.end(),
        [](const ast::ConstDecl& item) { return item.tag == 0x280201D2u; });
    if (!found) return fail("const_recover: codegen 查不到恢复常量");
    return {};
}

// 冲突保护：已有常量不覆盖；TAG 同名不符时跳过并告警，不伪造值。
Status test_constant_recover_conflicts() {
    ast::Program program;
    const ast::StringId keep_text =
        program.arena.strings.intern("keep");
    ast::ConstDecl existing;
    existing.tag = 0x280201D2u;
    existing.kind = ast::LitKind::Text;
    existing.name = program.arena.strings.intern("EXE_Update");
    existing.text = keep_text;
    program.consts.push_back(existing);

    // 同名引用（TAG 已声明）→ 不改值。
    ast::Ref same_name;
    same_name.tag = 0x280201D2u;
    same_name.name = existing.name;
    same_name.kind = ast::RefKind::Constant;
    same_name.symbol_named = 1;
    program.arena.refs.push_back(same_name);
    // 同 TAG 但 0x500 名不同 → 只告警，不改值。
    ast::Ref other_name = same_name;
    other_name.name = program.arena.strings.intern("EXE_Other");
    program.arena.refs.push_back(other_name);

    const std::vector<std::uint8_t> payload = {0x00, 0x01};
    bind::ReferenceConstantSource source;
    source.path = "ref.e";
    bind::ReferenceConstant constant;
    constant.tag = 0x280201D2u;
    constant.kind = ast::LitKind::ByteSet;
    constant.name = "EXE_Update";
    constant.bytes = payload;
    constant.raw_block =
        w39_reference_raw_block(constant.name, "", payload);
    source.constants.push_back(constant);
    const std::array<bind::ReferenceConstantSource, 1> sources{source};

    const bind::ConstantRecoveryReport report =
        bind::recover_missing_constants(program, sources);
    if (report.recovered != 0) {
        return fail("const_recover_conflict: 覆盖了已有常量");
    }
    if (program.consts.size() != 1 ||
        std::string(ast::string_at(program, program.consts.front().text)) !=
            "keep") {
        return fail("const_recover_conflict: 已有常量值被改动");
    }
    bool conflict_warned = false;
    for (const std::string& warning : report.warnings) {
        if (warning.find("reason=name-conflict") != std::string::npos) {
            conflict_warned = true;
        }
    }
    if (!conflict_warned) {
        return fail("const_recover_conflict: 同名不符未告警");
    }

    // 缺失 TAG 但参考常量名字不同 → 不得恢复。
    ast::Program other;
    ast::Ref mismatched;
    mismatched.tag = 0x280201D2u;
    mismatched.name = other.arena.strings.intern("EXE_Other");
    mismatched.kind = ast::RefKind::Constant;
    mismatched.symbol_named = 1;
    other.arena.refs.push_back(mismatched);
    const bind::ConstantRecoveryReport mismatch_report =
        bind::recover_missing_constants(other, sources);
    if (mismatch_report.recovered != 0 || !other.consts.empty()) {
        return fail("const_recover_conflict: TAG 同名不符仍恢复");
    }
    bool not_found_warned = false;
    for (const std::string& warning : mismatch_report.warnings) {
        if (warning.find("reason=not-found") != std::string::npos) {
            not_found_warned = true;
        }
    }
    if (!not_found_warned) {
        return fail("const_recover_conflict: 未命中未告警");
    }
    return {};
}

// t2e --module-decls：模块工程只写依赖模块的公开声明桩（19B + attr 0x80），
// 不克隆私有方法体；工程常量与模块同名常量按名合并；默认模式不变。
Status test_t2e_module_decls() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("module_decls: 无法创建临时目录");
    const std::string module_project = common::path_join(directory, "md");
    const std::string module_ec = common::path_join(directory, "md.ec");
    const std::string module_config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"md\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"decl\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 md, , decl 模块\n"
        ".子程序 公开加, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n"
        ".子程序 私有乘, 整数型, , 私有\n"
        ".参数 x, 整数型\n"
        "    返回 (x × 2)\n";
    const std::string module_consts =
        ".版本 2\n\n"
        ".常量 模块答案, 42\n"
        ".常量 共享常量, \"模块\"\n";
    if (auto status = w13b_write_project(
            module_project,
            {{"配置.config.json", module_config},
             {"代码/md.static.e.txt", module_code},
             {"常量.e.txt", module_consts}});
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const CliResult module_t2e = run_cli({"t2e", module_project, module_ec});
    if (module_t2e.code != 0 || !common::path_exists(module_ec)) {
        remove_directory_tree(directory);
        return fail("module_decls: 生成依赖 .ec 失败: " + module_t2e.err);
    }

    const std::string consumer = common::path_join(directory, "cons");
    const std::string consumer_config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"cons\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"decl\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": [\"md.ec\"]\n"
        "}";
    const std::string consumer_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main, , decl 消费工程\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 r, 整数型\n"
        "    r ＝ 公开加 (1, 2)\n"
        "    标准输出 (, 到文本 (r) ＋ 字符 (10))\n"
        "    返回 (0)\n";
    const std::string consumer_consts =
        ".版本 2\n\n"
        ".常量 共享常量, \"工程\"\n";
    if (auto status = w13b_write_project(
            consumer,
            {{"配置.config.json", consumer_config},
             {"代码/main.static.e.txt", consumer_code},
             {"常量.e.txt", consumer_consts}});
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    if (auto status =
            w6b_copy_file(module_ec, common::path_join(consumer, "md.ec"));
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }

    const std::string full_e = common::path_join(directory, "cons_full.e");
    const std::string decl_e = common::path_join(directory, "cons_decl.e");
    const CliResult full = run_cli({"t2e", consumer, full_e});
    const CliResult decl =
        run_cli({"t2e", consumer, decl_e, "--module-decls"});
    if (full.code != 0 || decl.code != 0) {
        remove_directory_tree(directory);
        return fail("module_decls: t2e 失败 full=" +
                    std::to_string(full.code) + " " + full.err + " decl=" +
                    std::to_string(decl.code) + " " + decl.err);
    }

    const auto load = [](const std::string& path, ast::Program& program,
                         model::ModuleInfo* module_info) -> Status {
        container::Container parsed;
        if (auto status = parsed.parse_file(path); !status.ok()) {
            return status;
        }
        std::size_t program_index = parsed.segment_count();
        for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
            if (parsed.segments()[i].type_tag ==
                model::kProgramSegmentTypeTag) {
                program_index = i;
                break;
            }
        }
        if (program_index == parsed.segment_count()) {
            return fail("module_decls: 缺少程序段: " + path);
        }
        auto model =
            model::ProgramSegment::parse(parsed.data(program_index));
        if (!model.ok()) return model.status();
        model::ResourceSegment resource;
        bool has_resource = false;
        for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
            if (parsed.segments()[i].type_tag !=
                model::kResourceSegmentTypeTag) {
                continue;
            }
            auto parsed_resource =
                model::ResourceSegment::parse(parsed.data(i));
            if (!parsed_resource.ok()) return parsed_resource.status();
            resource = parsed_resource.take();
            has_resource = true;
            break;
        }
        // 0x500 名称/0x400 常量名来自模块信息段。
        model::ModuleInfo info = model::parse_module_info(parsed);
        if (module_info != nullptr) *module_info = info;
        const model::ModuleInfoScope scope(&info);
        auto ast = codec::parse_e(model.value(),
                                  has_resource ? &resource : nullptr);
        if (!ast.ok()) return ast.status();
        program = ast.take();
        return {};
    };
    ast::Program full_program;
    ast::Program decl_program;
    model::ModuleInfo decl_info;
    if (auto status = load(full_e, full_program, nullptr); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    if (auto status = load(decl_e, decl_program, &decl_info);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }

    // 默认模式仍克隆模块方法（含私有）；声明模式只保留依赖模块的公开
    // 声明桩（19B/attr 0x80），不写私有实现（等价 ECL 模块源 `.e` 的
    // “本工程方法 + 0x0C 区间 + 区间内声明桩”形态）。
    bool decl_has_public = false;
    bool decl_has_private = false;
    bool decl_has_own = false;
    bool decl_public_is_stub = false;
    for (const ast::Method& method : decl_program.methods) {
        const std::string name(ast::string_at(decl_program, method.name));
        if (name == "公开加") {
            decl_has_public = true;
            // 声明桩：attr 公开位 0x80，body 为 19B 空块（无实现）。
            decl_public_is_stub = (method.attr & 0x80u) != 0;
        }
        if (name == "私有乘") decl_has_private = true;
        if (name == "_启动子程序") decl_has_own = true;
    }
    if (!decl_has_public || decl_has_private || !decl_has_own ||
        !decl_public_is_stub) {
        remove_directory_tree(directory);
        return fail("module_decls: 声明模式应保留公开声明桩且不含私有方法 "
                    "public=" +
                    std::to_string(decl_has_public) + " stub=" +
                    std::to_string(decl_public_is_stub) + " private=" +
                    std::to_string(decl_has_private) + " own=" +
                    std::to_string(decl_has_own));
    }
    bool full_has_public = false;
    for (const ast::Method& method : full_program.methods) {
        if (ast::string_at(full_program, method.name) == "公开加") {
            full_has_public = true;
            break;
        }
    }
    if (!full_has_public) {
        remove_directory_tree(directory);
        return fail("module_decls: 默认模式不再克隆模块方法");
    }
    if (decl_info.modules.modules.size() != 1) {
        remove_directory_tree(directory);
        return fail("module_decls: 0x0C 模块记录缺失");
    }
    bool method_space = false;
    for (const model::ModuleSpace& space :
         decl_info.modules.modules.front().spaces) {
        if ((space.tag >> 24) == 0x04u && space.count != 0) {
            method_space = true;
        }
    }
    if (!method_space) {
        remove_directory_tree(directory);
        return fail("module_decls: 0x0C 缺少方法 TAG 区间");
    }
    // 工程与模块同名常量按名合并：输出只保留一条声明。
    const auto count_const = [](const ast::Program& program,
                                std::string_view name) {
        std::size_t count = 0;
        for (const ast::ConstDecl& constant : program.consts) {
            if (ast::string_at(program, constant.name) == name) ++count;
        }
        return count;
    };
    if (count_const(decl_program, "共享常量") != 1) {
        remove_directory_tree(directory);
        return fail("module_decls: 同名常量未合并 decl=" +
                    std::to_string(count_const(decl_program, "共享常量")) +
                    " full=" +
                    std::to_string(count_const(full_program, "共享常量")));
    }
    // C41-2：模块私有常量不再按名暴露。默认模式仍克隆实现，但同名模块
    // 常量只能以隐藏名存在（或按可达性裁剪），具名 `共享常量` 只剩消费者
    // 自己的一条。
    if (count_const(full_program, "共享常量") != 1) {
        remove_directory_tree(directory);
        return fail("module_decls: 模块私有常量仍暴露为具名 full=" +
                    std::to_string(count_const(full_program, "共享常量")));
    }
    if (full.out.find("modules=1") == std::string::npos ||
        decl.out.find("modules=1") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("module_decls: 模块记录数不符 full=" + full.out +
                    " decl=" + decl.out);
    }
    remove_directory_tree(directory);
    return {};
}

// t2e --module-decls 往返（原始 main_fix.e 形态）：依赖模块的公开接口
// （方法/类型/全局/常量/DLL）必须以 19B 声明桩 + 0x0C 区间写入消费者 `.e`，
// 不得 strip 掉；`check` rc=0。见 docs/reference/t2e-roundtrip-ide.md。
Status test_t2e_module_decls_public_surface() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("decl_surface: 无法创建临时目录");
    const std::string module_project = common::path_join(directory, "md");
    const std::string module_ec = common::path_join(directory, "md.ec");
    const std::string module_config =
        "{\"程序类型\":1000,\"名称\":\"md\",\"版本\":{\"主版本\":0,"
        "\"次版本\":1},\"支持库\":[\"krnln\"],\"模块\":[]}";
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 md, , 模块\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 公开加, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        "    返回 (a)\n"
        ".子程序 私有乘, 整数型\n"
        ".参数 x, 整数型\n"
        "    返回 (x)\n";
    if (auto status = w13b_write_project(
            module_project,
            {{"配置.config.json", module_config},
             {"代码/md.static.e.txt", module_code},
             {"全局变量.e.txt",
              ".版本 2\n\n.全局变量 g_pub, 整数型, 公开\n"
              ".全局变量 g_priv, 整数型\n"},
             {"常量.e.txt",
              ".版本 2\n\n.常量 K_PUB, 42, 公开\n.常量 K_PRIV, 7\n"},
             {"自定义类型.e.txt",
              ".版本 2\n\n.数据类型 T_PUB, 公开\n.成员 a, 整数型\n"
              ".数据类型 T_PRIV\n.成员 b, 整数型\n"},
             {"DLL.e.txt",
              ".版本 2\n\n.DLL命令 API_PUB, 整数型, \"kernel32\", "
              "\"GetTickCount\", 公开\n"}});
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const CliResult module_build = run_cli({"ec", module_project, module_ec});
    if (module_build.code != 0 || !common::path_exists(module_ec)) {
        remove_directory_tree(directory);
        return fail("decl_surface: 生成依赖 .ec 失败: " + module_build.err);
    }

    const std::string consumer = common::path_join(directory, "cons");
    const std::string consumer_config =
        "{\"程序类型\":1,\"名称\":\"cons\",\"版本\":{\"主版本\":0,"
        "\"次版本\":1},\"支持库\":[\"krnln\"],\"模块\":[\"md.ec\"]}";
    const std::string consumer_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main, , 消费工程\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 r, 整数型\n"
        "    r ＝ 公开加 (1)\n"
        "    返回 (r)\n";
    if (auto status = w13b_write_project(
            consumer, {{"配置.config.json", consumer_config},
                       {"代码/main.static.e.txt", consumer_code}});
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    if (auto status =
            w6b_copy_file(module_ec, common::path_join(consumer, "md.ec"));
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }

    const std::string out_e = common::path_join(directory, "cons_decl.e");
    const CliResult t2e =
        run_cli({"t2e", consumer, out_e, "--module-decls"});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("decl_surface: t2e rc=" + std::to_string(t2e.code) +
                    " " + t2e.err);
    }
    // 结构断言：模块公开方法/类型/全局/常量/DLL 均写入，私有符号不写入。
    const CliResult info = run_cli({"info", "--verbose", out_e});
    if (info.code != 0) {
        remove_directory_tree(directory);
        return fail("decl_surface: info 失败");
    }
    const auto has = [&info](std::string_view needle) {
        return info.out.find(needle) != std::string::npos;
    };
    bool public_stub_19b = false;
    std::size_t line_start = 0;
    while (line_start < info.out.size()) {
        const std::size_t line_end = info.out.find('\n', line_start);
        const std::string_view line(
            info.out.data() + line_start,
            (line_end == std::string::npos ? info.out.size() : line_end) -
                line_start);
        if (line.rfind("method\t", 0) == 0 &&
            line.find("\t公开加\t") != std::string_view::npos) {
            // 19B 声明桩：最后一段长度 = 19（`6A ... 3601`）。
            public_stub_19b = line.size() >= 3 &&
                              line.substr(line.size() - 3) == "\t19";
        }
        if (line_end == std::string::npos) break;
        line_start = line_end + 1;
    }
    const bool ok = public_stub_19b && has("types=1") &&
                    has("globals=1") && has("constants=1") &&
                    has("dlls=1") && has("0x04") && has("0x41") &&
                    has("0x05") && has("0x0A") && has("0x18");
    if (!ok) {
        remove_directory_tree(directory);
        return fail("decl_surface: 声明桩/0x0C 区间不符 stub19=" +
                    std::to_string(public_stub_19b) + " info=" + info.out);
    }
    if (info.out.find("私有乘") != std::string::npos ||
        info.out.find("T_PRIV") != std::string::npos ||
        info.out.find("g_priv") != std::string::npos ||
        info.out.find("K_PRIV") != std::string::npos) {
        remove_directory_tree(directory);
        return fail("decl_surface: 私有符号泄漏");
    }
    const CliResult check = run_cli({"check", out_e});
    if (check.code != 0 ||
        check.out.find("errors=0") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("decl_surface: check 非 0: " + check.out);
    }
    remove_directory_tree(directory);
    return {};
}

// P1：`窗口.窗口程序集变量` → RefExpr Variable(成员 TAG)。
// ECL OBJ 证明该访问是进程级数据槽直接读写，不是 krnln 窗口属性
// （docs/reference/latest-window-props-plan.md §4/§6.1）。
// use_object_tag=true 用 0x52 窗口对象 TAG 作接收者；false 用 0x06 窗口
// 自身 TAG。attr_matches/member_in_window_asm=false 时断言不改写。
Status test_w50k_window_assembly_member_case(bool use_object_tag,
                                             bool attr_matches,
                                             bool member_in_window_asm,
                                             bool expect_rewrite,
                                             std::string_view what) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);

    ast::VarDecl member;
    member.tag = 0x1569843Cu;
    member.type = 0x80000004u;
    member.name = builder.intern("计数器");
    program.vars.push_back(member);

    ast::Assembly window_assembly;
    window_assembly.tag = 0x1908F06Cu;
    window_assembly.attr = attr_matches ? 0x520846A2u : 0x520846A3u;
    window_assembly.name = builder.intern("窗口程序集_窗口_主界面");
    window_assembly.members = member_in_window_asm ? ast::Range{0, 1}
                                                   : ast::Range{1, 0};
    program.assemblies.push_back(window_assembly);
    if (!member_in_window_asm) {
        // 成员声明落在普通 0x09 程序集：不是窗口程序集成员。
        ast::Assembly normal;
        normal.tag = 0x09000001u;
        normal.name = builder.intern("普通程序集");
        normal.members = {0, 1};
        program.assemblies.push_back(normal);
    }

    ast::Window window;
    window.asm_tag = window_assembly.tag;
    window.self_tag = 0x060846A3u;
    window.name = builder.intern("窗口_主界面");
    program.windows.push_back(window);

    ast::Ref base_ref;
    base_ref.kind = ast::RefKind::Variable;
    base_ref.tag = use_object_tag ? 0x520846A2u : 0x060846A3u;
    base_ref.bound = 1;
    const ast::RefId base_ref_id = builder.add_ref(base_ref);
    ast::Expr base;
    base.kind = ast::ExprKind::RefExpr;
    base.source = 0x1D;
    base.ref = base_ref_id;
    const ast::ExprId base_id = builder.add_expr(base);

    ast::Ref member_ref;
    member_ref.kind = ast::RefKind::Member;
    member_ref.tag = member.tag;
    member_ref.name = member.name;
    member_ref.bound = 1;
    const ast::RefId member_ref_id = builder.add_ref(member_ref);
    ast::Expr expr;
    expr.kind = ast::ExprKind::Member;
    expr.expr_a = base_id;
    expr.ref = member_ref_id;
    expr.u32a = 0x520846A2u;
    expr.loc.line = 7;  // 改写必须保留源位置
    const ast::ExprId expr_id = builder.add_expr(expr);

    ast::Stmt assign;
    assign.kind = ast::StmtKind::Assign;
    assign.expr_a = expr_id;
    const ast::StmtId assign_id = builder.add_stmt(assign);
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    const ast::StmtId block_id = builder.add_stmt(block);
    const ast::StmtId kids[1] = {assign_id};
    program.arena.stmts[block_id - 1].kids =
        builder.add_stmt_children(std::span<const ast::StmtId>(kids, 1));

    ast::Method method;
    method.name = builder.intern("方法1");
    method.tag = 0x04000001u;
    method.owner = window_assembly.tag;
    method.body = block_id;
    program.methods.push_back(method);

    const bind::SymbolNameRebindStats stats =
        bind::resolve_symbol_name_refs(program);
    const ast::Expr* result = ast::expr_at(program, expr_id);
    const ast::Ref* ref = ast::ref_at(program, member_ref_id);
    if (result == nullptr || ref == nullptr) {
        return fail(std::string(what) + ": 节点丢失");
    }
    if (expect_rewrite) {
        if (stats.window_assembly_member_refs != 1) {
            return fail(std::string(what) + ": 未归一化 count=" +
                        std::to_string(stats.window_assembly_member_refs));
        }
        if (result->kind != ast::ExprKind::RefExpr || result->expr_a != 0 ||
            result->u32a != 0) {
            return fail(std::string(what) + ": 表达式未改写为 RefExpr");
        }
        if (ref->kind != ast::RefKind::Variable || ref->tag != member.tag ||
            ref->bound == 0 || ref->symbol_named != 0 ||
            ref->name != member.name) {
            return fail(std::string(what) + ": Ref 未改写为已绑定变量");
        }
        if (result->loc.line != 7) {
            return fail(std::string(what) + ": loc 未保留");
        }
    } else {
        if (stats.window_assembly_member_refs != 0) {
            return fail(std::string(what) + ": 不应归一化 count=" +
                        std::to_string(stats.window_assembly_member_refs));
        }
        if (result->kind != ast::ExprKind::Member ||
            ref->kind != ast::RefKind::Member || ref->tag != member.tag) {
            return fail(std::string(what) + ": 不匹配形态被改写");
        }
    }
    return {};
}

Status test_w50k_window_assembly_member_normalize() {
    return test_w50k_window_assembly_member_case(
        true, true, true, true, "window asm member object tag");
}

Status test_w50k_window_assembly_member_self_tag() {
    return test_w50k_window_assembly_member_case(
        false, true, true, true, "window asm member self tag");
}

Status test_w50k_window_assembly_member_no_match() {
    if (auto status = test_w50k_window_assembly_member_case(
            true, false, true, false, "window asm member attr mismatch");
        !status.ok()) {
        return status;
    }
    return test_w50k_window_assembly_member_case(
        true, true, false, false, "window asm member not in 0x19 assembly");
}

// ---------- 批 B：模块 UI 方法安全填充 + 表达式位置 `载入` ----------

// 构造最小模块 AST：Assemble 一个 Block，内含 load_call 与可选其它语句。
namespace {
struct B7Fixture {
    ast::Program program;
    ast::AstBuilder builder{program.arena};
    B7Fixture() { program.methods.reserve(16); }

    ast::ExprId ref_expr(ast::RefKind kind, std::uint32_t tag,
                         std::uint8_t bound = 1) {
        ast::Ref ref;
        ref.kind = kind;
        ref.tag = tag;
        ref.bound = bound;
        const ast::RefId ref_id = builder.add_ref(ref);
        ast::Expr expr;
        expr.kind = ast::ExprKind::RefExpr;
        expr.ref = ref_id;
        return builder.add_expr(expr);
    }

    // 载入(窗口对象[, 其它实参…]) —— CallStmt 或 CallExpr 形态。
    ast::ExprId load_call(const std::vector<ast::ExprId>& args) {
        ast::Ref load;
        load.kind = ast::RefKind::Core;
        load.tag = 200;
        load.bound = 1;
        const ast::RefId load_id = builder.add_ref(load);
        ast::Expr call;
        call.kind = ast::ExprKind::CallExpr;
        call.ref = load_id;
        call.kids = builder.add_expr_children(
            std::span<const ast::ExprId>(args.data(), args.size()));
        return builder.add_expr(call);
    }

    ast::StmtId load_stmt(const std::vector<ast::ExprId>& args) {
        ast::Ref load;
        load.kind = ast::RefKind::Core;
        load.tag = 200;
        load.bound = 1;
        const ast::RefId load_id = builder.add_ref(load);
        ast::Stmt stmt;
        stmt.kind = ast::StmtKind::CallStmt;
        stmt.ref = load_id;
        stmt.kids = builder.add_expr_children(
            std::span<const ast::ExprId>(args.data(), args.size()));
        return builder.add_stmt(stmt);
    }

    ast::StmtId assign_stmt(ast::ExprId lhs, ast::ExprId rhs) {
        ast::Stmt stmt;
        stmt.kind = ast::StmtKind::Assign;
        stmt.expr_a = lhs;
        stmt.expr_b = rhs;
        return builder.add_stmt(stmt);
    }

    ast::StmtId block(const std::vector<ast::StmtId>& stmts) {
        ast::Stmt stmt;
        stmt.kind = ast::StmtKind::Block;
        const ast::StmtId id = builder.add_stmt(stmt);
        program.arena.stmts[id - 1].kids = builder.add_stmt_children(
            std::span<const ast::StmtId>(stmts.data(), stmts.size()));
        return id;
    }

    ast::Method& method(std::uint32_t tag, std::uint32_t owner,
                        std::string_view name, ast::StmtId body) {
        ast::Method m;
        m.tag = tag;
        m.owner = owner;
        m.name = builder.intern(name);
        m.body = body;
        program.methods.push_back(m);
        return program.methods.back();
    }
};
}  // namespace

// ECL 语义：模块 UI 方法内联进消费者。安全类（0x52 仅作 `载入` 第 1 实参、
// 无控件/菜单 TAG）必须被识别为 SafeLoadOnly；窗口程序集方法与不安全
// 0x52 用法保持跳过（消费者声明桩）。
Status test_b7_module_ui_classify() {
    B7Fixture f;
    ast::Assembly window_assembly;
    window_assembly.tag = 0x19000001u;
    window_assembly.name = f.builder.intern("窗口程序集");
    f.program.assemblies.push_back(window_assembly);

    // 1) 安全：载入(窗口对象)
    const ast::ExprId window1 = f.ref_expr(ast::RefKind::Variable, 0x52000001u);
    const ast::StmtId safe_body = f.block({f.load_stmt({window1})});
    const ast::Method& safe =
        f.method(0x04000001u, 0x09000002u, "安全UI", safe_body);

    // 2) 窗口程序集方法（事件桩）：即使有正常载入也保持 WindowAssembly。
    const ast::ExprId window2 = f.ref_expr(ast::RefKind::Variable, 0x52000002u);
    const ast::StmtId win_body = f.block({f.load_stmt({window2})});
    const ast::Method& window_method =
        f.method(0x04000002u, 0x19000001u, "窗口事件", win_body);

    // 3) 不安全：方法体引用 0x16 控件单元 TAG。
    const ast::ExprId window3 = f.ref_expr(ast::RefKind::Variable, 0x52000003u);
    const ast::ExprId control = f.ref_expr(ast::RefKind::Variable, 0x16000004u);
    const ast::StmtId control_body = f.block({f.load_stmt({window3, control})});
    const ast::Method& control_method =
        f.method(0x04000003u, 0x09000003u, "控件UI", control_body);

    // 4) 不安全：0x52 出现在 `载入` 第 1 实参之外。
    const ast::ExprId window4 = f.ref_expr(ast::RefKind::Variable, 0x52000005u);
    const ast::ExprId target = f.ref_expr(ast::RefKind::Variable, 0x25000006u);
    const ast::StmtId window_ref_body = f.block(
        {f.load_stmt({window4}),
         f.assign_stmt(target,
                       f.ref_expr(ast::RefKind::Variable, 0x52000005u))});
    const ast::Method& window_ref_method =
        f.method(0x04000004u, 0x09000004u, "窗口对象其它用法",
                 window_ref_body);

    // 5) 普通方法（无 0x52）不受 UI 规则影响。
    const ast::StmtId plain_body = f.block(
        {f.assign_stmt(f.ref_expr(ast::RefKind::Variable, 0x25000007u),
                       f.ref_expr(ast::RefKind::Variable, 0x25000008u))});
    const ast::Method& plain =
        f.method(0x04000005u, 0x09000005u, "普通方法", plain_body);

    const auto kind_of = [&f](const ast::Method& m) {
        return bind::classify_module_ui_method(f.program, m);
    };
    if (kind_of(safe) != bind::ModuleUiMethodKind::SafeLoadOnly) {
        return fail("b7_module_ui: 安全 UI 方法未识别为 SafeLoadOnly");
    }
    if (kind_of(window_method) != bind::ModuleUiMethodKind::WindowAssembly) {
        return fail("b7_module_ui: 窗口程序集方法未保持 WindowAssembly");
    }
    if (kind_of(control_method) != bind::ModuleUiMethodKind::UnsafeControlRef) {
        return fail("b7_module_ui: 0x16 控件引用未判为不安全");
    }
    if (kind_of(window_ref_method) !=
        bind::ModuleUiMethodKind::UnsafeWindowRef) {
        return fail("b7_module_ui: 非载入位置的 0x52 未判为不安全");
    }
    if (kind_of(plain) != bind::ModuleUiMethodKind::NotUi) {
        return fail("b7_module_ui: 无 0x52 的普通方法被误判为 UI");
    }
    return {};
}

// `ok ＝ 载入 (窗口对象)` 是表达式位置调用；StartupWindowScan 必须与
// CallStmt 形态一样收集，否则窗口不会写入 eform，codegen 报 unknown tag。
Status test_b7_startup_window_expr_load() {
    B7Fixture f;
    const ast::ExprId window_expr =
        f.ref_expr(ast::RefKind::Variable, 0x52000009u);
    const ast::ExprId call = f.load_call({window_expr});
    const ast::ExprId target = f.ref_expr(ast::RefKind::Variable, 0x2500000Au);
    const ast::StmtId body = f.block({f.assign_stmt(target, call)});
    f.method(0x04000010u, 0x09000010u, "表达式载入", body);

    const auto refs = ecxx::cli::collect_static_window_load_refs(f.program, body);
    if (refs.size() != 1 || refs.front().tag != 0x52000009u) {
        return fail("b7_startup_window: 表达式位置载入未被识别");
    }

    // CallStmt 形态保持原行为（回归保护）。
    const ast::ExprId window_stmt_ref =
        f.ref_expr(ast::RefKind::Variable, 0x5200000Bu);
    const ast::StmtId stmt_body = f.block({f.load_stmt({window_stmt_ref})});
    const auto stmt_refs =
        ecxx::cli::collect_static_window_load_refs(f.program, stmt_body);
    if (stmt_refs.size() != 1 || stmt_refs.front().tag != 0x5200000Bu) {
        return fail("b7_startup_window: CallStmt 形态载入回归");
    }
    return {};
}

// ---------- R21-C1：A6 惰性导入开关 / closure-guard 门禁 ----------
// `ECXX_LAZY_NAME_SEED` / `ECXX_LAZY_CLASS_STUB_FALLBACK` 只在
// `parse_lazy_module_bodies` 内生效，`stage-trace`（ECXX_STAGE_TRACE）与
// `class-fallback-debug` 走 stderr。run_cli 是同进程调用且 stage_trace
// 缓存首次 getenv 结果，因此这里用当前 ecxx.exe 子进程 + stderr 重定向，
// 在真实默认 exe 路径上观察 A/B 门禁。
struct R21ScopedEnv {
    std::string name;
    std::string saved;
    bool had = false;
    R21ScopedEnv(const char* key, const char* value) : name(key) {
        const char* old = std::getenv(key);
        if (old != nullptr) {
            saved = old;
            had = true;
        }
        _putenv((name + "=" + value).c_str());
    }
    ~R21ScopedEnv() {
        _putenv(had ? (name + "=" + saved).c_str()
                    : (name + "=").c_str());
    }
};

Status r21_run_self_capture(const std::vector<std::string>& args,
                            const std::string& output_path, int& exit_code,
                            std::string& output) {
    wchar_t exe_buffer[32768] = {};
    const DWORD exe_length =
        GetModuleFileNameW(nullptr, exe_buffer, 32768);
    if (exe_length == 0 || exe_length >= 32768) {
        return fail("r21_lazy_gates: 取当前 exe 路径失败");
    }
    auto output_wide = common::utf8_to_wide(output_path);
    if (!output_wide.ok()) return output_wide.status();
    SECURITY_ATTRIBUTES attributes{};
    attributes.nLength = sizeof(attributes);
    attributes.bInheritHandle = TRUE;
    HANDLE file = CreateFileW(output_wide.value().c_str(), GENERIC_WRITE,
                              FILE_SHARE_READ, &attributes, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return fail("r21_lazy_gates: CreateFileW 失败");
    }
    std::wstring command = L"\"";
    command.append(exe_buffer, exe_length);
    command += L"\"";
    for (const std::string& arg : args) {
        auto wide = common::utf8_to_wide(arg);
        if (!wide.ok()) {
            CloseHandle(file);
            return wide.status();
        }
        command += L" \"";
        command += wide.value();
        command += L"\"";
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = file;
    startup.hStdError = file;
    PROCESS_INFORMATION process{};
    const BOOL created =
        CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE,
                       CREATE_NO_WINDOW, nullptr, nullptr, &startup,
                       &process);
    CloseHandle(file);
    if (created == 0) {
        return fail("r21_lazy_gates: CreateProcessW 失败");
    }
    DWORD code = 1;
    const Status waited =
        wait_child_exit(process.hProcess, 30000, "r21_lazy_gates", code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    if (!waited.ok()) return waited;
    exit_code = static_cast<int>(code);
    auto data = common::read_all(output_path);
    if (!data.ok()) return data.status();
    output.assign(data.value().begin(), data.value().end());
    return {};
}

std::string r21_output_field(std::string_view text, std::string_view key) {
    const std::size_t pos = text.find(key);
    if (pos == std::string_view::npos) return {};
    const std::size_t begin = pos + key.size();
    const std::size_t end = text.find_first_of(" \r\n", begin);
    return std::string(text.substr(begin, end - begin));
}

// 小 fixture（private-class）A/B：
//   gates=1（默认 A+）：expand_always 只含消费者可见类 → expand_always=1；
//   gates=0（baseline 宽种子/宽兜底）：跳过 expand_always 计算 → 0。
// 两者 methods/class_methods 计数与产物字节必须一致，并输出
// `stage-trace: closure-guard unparsed=0`（闭包选中的方法均有 body）。
Status test_r21_lazy_gates_baseline() {
    constexpr const char* kLabel = "r21_lazy_gates_baseline";
    const std::string fixture = private_class_fixture_root();
    if (fixture.empty()) return {};
    const std::string probe = common::path_join(fixture, "probe.e");
    if (!common::path_exists(probe) ||
        !common::path_exists(common::path_join(fixture, "mod.ec"))) {
        return {};  // 样本缺失：跳过
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail(std::string(kLabel) + ": 临时目录失败");
    }
    const auto cleanup = [&directory]() { remove_directory_tree(directory); };
    const std::string exe_a = common::path_join(directory, "r21_gate_a.exe");
    const std::string exe_b = common::path_join(directory, "r21_gate_b.exe");
    int code_a = -1;
    int code_b = -1;
    std::string log_a;
    std::string log_b;
    Status status;
    {
        R21ScopedEnv trace("ECXX_STAGE_TRACE", "1");
        R21ScopedEnv debug("ECXX_DEBUG_CLASS_FALLBACK", "1");
        R21ScopedEnv lazy("ECXX_LAZY_BODY_PARSE", "1");
        R21ScopedEnv seed("ECXX_LAZY_NAME_SEED", "1");
        R21ScopedEnv stub("ECXX_LAZY_CLASS_STUB_FALLBACK", "1");
        status = r21_run_self_capture({"exe", probe, exe_a},
                                      exe_a + ".log", code_a, log_a);
    }
    if (status.ok()) {
        R21ScopedEnv trace("ECXX_STAGE_TRACE", "1");
        R21ScopedEnv debug("ECXX_DEBUG_CLASS_FALLBACK", "1");
        R21ScopedEnv lazy("ECXX_LAZY_BODY_PARSE", "1");
        R21ScopedEnv seed("ECXX_LAZY_NAME_SEED", "0");
        R21ScopedEnv stub("ECXX_LAZY_CLASS_STUB_FALLBACK", "0");
        status = r21_run_self_capture({"exe", probe, exe_b},
                                      exe_b + ".log", code_b, log_b);
    }
    if (status.ok()) {
        if (code_a != 0 || code_b != 0) {
            status = fail(std::string(kLabel) + ": rc A=" +
                          std::to_string(code_a) + " B=" +
                          std::to_string(code_b) + " A.log=" + log_a +
                          " B.log=" + log_b);
        }
    }
    std::string methods_a;
    std::string methods_b;
    std::string classes_a;
    std::string classes_b;
    if (status.ok()) {
        methods_a = r21_output_field(log_a, "prune=on methods=");
        methods_b = r21_output_field(log_b, "prune=on methods=");
        classes_a =
            r21_output_field(log_a, "prune-class: class_methods=");
        classes_b =
            r21_output_field(log_b, "prune-class: class_methods=");
        // baseline（C20-6 前宽种子）在该 fixture 的已知计数；两者一致说明
        // 关闭门控仍回到 baseline 行为。
        if (methods_a != methods_b || methods_a != "11/12") {
            status = fail(std::string(kLabel) + ": methods A=" + methods_a +
                          " B=" + methods_b + "（baseline 期望 11/12）");
        } else if (classes_a != classes_b || classes_a != "7/7") {
            status = fail(std::string(kLabel) + ": class_methods A=" +
                          classes_a + " B=" + classes_b +
                          "（baseline 期望 7/7）");
        }
    }
    if (status.ok()) {
        // 门控正向断言：A+ 计算 expand_always，baseline 不计算。
        if (log_a.find("stage-trace: module#0 class-fallback") ==
                std::string::npos ||
            log_a.find("expand_always=1") == std::string::npos) {
            status = fail(std::string(kLabel) +
                          ": gates=1 未观察到 expand_always=1");
        } else if (log_b.find("expand_always=0") == std::string::npos) {
            status = fail(std::string(kLabel) +
                          ": gates=0 未观察到 expand_always=0");
        }
    }
    if (status.ok()) {
        // closure-guard 可观察：正常闭包全部已解析（unparsed=0）。
        if (log_a.find("closure-guard unparsed=0") == std::string::npos ||
            log_b.find("closure-guard unparsed=0") == std::string::npos) {
            status = fail(std::string(kLabel) +
                          ": 缺少 closure-guard unparsed=0 诊断");
        } else if (log_a.find("closure-guard: unparsed=") !=
                       std::string::npos ||
                   log_b.find("closure-guard: unparsed=") !=
                       std::string::npos) {
            status = fail(std::string(kLabel) +
                          ": closure-guard 检测到未解析闭包方法");
        }
    }
    if (status.ok()) {
        auto bytes_a = common::read_all(exe_a);
        auto bytes_b = common::read_all(exe_b);
        if (!bytes_a.ok()) {
            status = bytes_a.status();
        } else if (!bytes_b.ok()) {
            status = bytes_b.status();
        } else if (bytes_a.value() != bytes_b.value()) {
            status = fail(std::string(kLabel) +
                          ": gates 1/0 产物字节不一致");
        }
    }
    cleanup();
    return status;
}

constexpr TestCase kW39Tests[] = {
    {"module_range_low24", TestGroup::kModel, &test_w39_module_range_low24},
    {"module_range_space_isolation", TestGroup::kModel,
     &test_w39_module_range_space_isolation},
    {"missing_const_diagnostic", TestGroup::kCodegen,
     &test_w39_missing_const_diagnostic},
    {"constant_recover_missing", TestGroup::kModel,
     &test_constant_recover_missing},
    {"constant_recover_conflicts", TestGroup::kModel,
     &test_constant_recover_conflicts},
};

constexpr TestCase kW6ATests[] = {
    {"module_segments", TestGroup::kModel, &test_w6a_module_segments},
    {"e2t_symbols", TestGroup::kEmit, &test_w6a_e2t_symbols},
    {"no_module_regression", TestGroup::kModel,
     &test_w6a_no_module_regression},
};

constexpr TestCase kW50Tests[] = {
    {"private_class_closure", TestGroup::kEmit,
     &test_w50_private_class_closure},
    {"private_class_runtime", TestGroup::kEmit,
     &test_w50_private_class_runtime},
    {"private_class_rollback", TestGroup::kEmit,
     &test_w50_private_class_rollback},
    {"private_class_chain", TestGroup::kEmit,
     &test_w50b_private_class_chain},
    {"private_class_override_rollback", TestGroup::kEmit,
     &test_w50b_private_class_override_rollback},
    {"private_class_alias_rollback", TestGroup::kEmit,
     &test_w50b_private_class_alias_rollback},
    {"symbol_type_alias_layout", TestGroup::kAst,
     &test_w50k_symbol_type_alias_layout},
    {"symbol_variable_rebind", TestGroup::kAst,
     &test_w50k_symbol_variable_rebind},
    {"symbol_module_rebind", TestGroup::kAst,
     &test_w50k_symbol_module_rebind_ok},
    {"symbol_module_ambiguous", TestGroup::kAst,
     &test_w50k_symbol_module_ambiguous},
    {"symbol_0x49_alias_registration", TestGroup::kAst,
     &test_w50k_symbol_0x49_alias_registration},
    {"symbol_module_stale_class_rebind", TestGroup::kAst,
     &test_w50k_symbol_module_stale_class_rebind},
    {"symbol_dll_rebind", TestGroup::kAst,
     &test_w50k_symbol_dll_rebind},
    {"symbol_dll_rebind_ambiguous", TestGroup::kAst,
     &test_w50k_symbol_dll_rebind_ambiguous},
    {"symbol_dll_check_rebinds", TestGroup::kEmit,
     &test_w50k_symbol_dll_check_rebinds},
    {"symbol_module_flat_local_first", TestGroup::kAst,
     &test_w50k_symbol_module_flat_local_first},
    {"symbol_module_flat_ambiguous_kept", TestGroup::kAst,
     &test_w50k_symbol_module_flat_ambiguous_kept},
    {"symbol_flat_check_rebinds", TestGroup::kEmit,
     &test_w50k_symbol_flat_check_rebinds},
    {"symbol_module_unbound_diagnostic", TestGroup::kAst,
     &test_w50k_module_unbound_diagnostic},
    {"r15_modwin_bind_old_tag", TestGroup::kAst,
     &test_r15_modwin_bind_old_tag},
    {"r15_modwin_bind_owner_disambiguates", TestGroup::kAst,
     &test_r15_modwin_bind_owner_disambiguates},
    {"r15_modwin_bind_unresolved", TestGroup::kAst,
     &test_r15_modwin_bind_unresolved},
    {"symbol_member_rebind", TestGroup::kAst,
     &test_w50k_symbol_member_rebind_ok},
    {"symbol_member_ambiguous", TestGroup::kAst,
     &test_w50k_symbol_member_ambiguous},
    {"symbol_constant_rebind", TestGroup::kAst,
     &test_w50k_symbol_constant_rebind_ok},
    {"symbol_constant_ambiguous", TestGroup::kAst,
     &test_w50k_symbol_constant_ambiguous},
    {"symbol_constant_owner_narrow", TestGroup::kAst,
     &test_w50k_symbol_constant_owner_narrow},
    {"symbol_constant_owner_insufficient", TestGroup::kAst,
     &test_w50k_symbol_constant_owner_insufficient},
    {"symbol_constant_global_unique_fallback", TestGroup::kAst,
     &test_w50k_symbol_constant_global_unique_fallback},
    {"undeclared_usage_typing", TestGroup::kAst,
     &test_w50k_undeclared_usage},
    {"window_asm_member_normalize", TestGroup::kAst,
     &test_w50k_window_assembly_member_normalize},
    {"window_asm_member_self_tag", TestGroup::kAst,
     &test_w50k_window_assembly_member_self_tag},
    {"window_asm_member_no_match", TestGroup::kAst,
     &test_w50k_window_assembly_member_no_match},
};

// ---------- W58：普通编译 EPK 派发（P2 结构返回/可达过滤/静态 10148） ----------
// 与 test_e2e.cpp 共用的同二进制 helper（非 static，namespace detail）。
Status w19_write_file(const std::string& path, std::string_view content);

// 用文本模块工程生成 EPK + 声明 `.ec`（模拟 IDE 的 19B 外部易包声明桩）。
Status w58_build_module(const std::string& directory,
                        const std::string& name,
                        const std::string& module_code,
                        std::string* declaration_path) {
    const std::string project = common::path_join(directory, name);
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"" + name + "\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    if (auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        !status.ok()) {
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "程序集1.static.e.txt"),
            module_code);
        !status.ok()) {
        return status;
    }
    const std::string epk_path = common::path_join(directory, name + ".epk");
    const CliResult built = run_cli({"epk", project, epk_path});
    if (built.code != 0) {
        return fail("w58: epk 失败 code=" + std::to_string(built.code) +
                    " out=" + built.out + " err=" + built.err);
    }
    *declaration_path =
        common::path_join(directory, name + ".ec");
    if (!common::path_exists(*declaration_path)) {
        return fail("w58: 缺少声明 .ec: " + *declaration_path);
    }
    return {};
}

Status w58_write_consumer(const std::string& project,
                          const std::string& name,
                          const std::string& declaration_path,
                          const std::string& code) {
    std::string module_json = declaration_path;
    for (char& ch : module_json) {
        if (ch == '\\') ch = '/';
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 0,\n"
        "    \"名称\": \"" + name + "\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": [\"" + module_json + "\"]\n"
        "}\n";
    if (auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        !status.ok()) {
        return status;
    }
    return w19_write_file(
        common::path_join(common::path_join(project, "代码"),
                          "程序集1.static.e.txt"),
        code);
}

// 把 `ecxx epk` 生成的声明 `.ec` 的 0x0D 段清零：公开方法仍是 19B 声明
// 桩，但不再标记为外部易包（模拟“无 0x0D 的无实现体公开方法”模块）。
Status w58_clear_epk_method_map(const std::string& path) {
    container::Container parsed;
    if (auto status = parsed.parse_file(path); !status.ok()) return status;
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag != 0x0D007319u) continue;
        // 原段按“每条方法一个 u32 长度 + GBK 名”编码；清零后每方法只留
        // 一个 0 长度 u32（不能保留原长度，否则尾部多余字节会判格式错）。
        const auto data = parsed.data(i);
        std::size_t methods = 0;
        std::size_t position = 0;
        while (position + 4 <= data.size()) {
            std::uint32_t length = 0;
            for (int shift = 0; shift < 32; shift += 8) {
                length |= static_cast<std::uint32_t>(
                              data[position + static_cast<std::size_t>(
                                                shift / 8)])
                          << shift;
            }
            position += 4;
            if (length > data.size() - position) break;
            position += length;
            ++methods;
        }
        std::vector<std::uint8_t> zeros(methods * 4, 0);
        if (auto status = parsed.set_segment_data(i, std::move(zeros));
            !status.ok()) {
            return status;
        }
        auto bytes = parsed.serialize();
        if (!bytes.ok()) return bytes.status();
        return common::write_all(path, bytes.value());
    }
    return common::Status::failure("w58_clear_epk: 缺少 0x0D 段");
}

// P2 根因：0x0D 外部易包方法的 19B 声明桩在导入后必须保留消费者声明
// 返回类型（自定义结构），不得被 append_default_return 清零。
Status test_w58_epk_struct_ret_preserved() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w58_struct_ret: 临时目录失败");
    }
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".数据类型 列, 公开\n"
        ".成员 值, 整数型\n"
        ".子程序 取列, 列, 公开\n"
        ".局部变量 c, 列\n"
        "    c.值 ＝ 42\n"
        "    返回 (c)\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n";
    Status status;
    do {
        std::string declaration;
        if (auto s = w58_build_module(directory, "w58ret", module_code,
                                      &declaration);
            !s.ok()) {
            status = s;
            break;
        }
        // 空消费者：导入模块声明，检查合并后的外部方法签名。
        ast::Program program;
        const std::vector<bind::ModuleSpec> specs{bind::ModuleSpec(
            declaration)};
        auto imported = bind::import_modules(program, specs, directory);
        if (!imported.ok()) {
            status = fail("w58_struct_ret: import 失败: " +
                          imported.status().to_string());
            break;
        }
        const ast::Method* stub = nullptr;
        for (const ast::Method& method : program.methods) {
            if (ast::string_at(program, method.name) == "取列") {
                stub = &method;
                break;
            }
        }
        if (stub == nullptr) {
            status = fail("w58_struct_ret: 未导入方法 取列");
            break;
        }
        const std::uint32_t ret = stub->ret_type & ~0x20000000u;
        if (ret == 0) {
            status = fail("w58_struct_ret: 声明 ret 被清零");
            break;
        }
        bool type_found = false;
        for (const ast::TypeDecl& type : program.types) {
            if (type.tag == ret &&
                ast::string_at(program, type.name) == "列") {
                type_found = true;
                break;
            }
        }
        if (!type_found) {
            status = fail("w58_struct_ret: ret 未落到导入类型 列（tag=" +
                          w12_hex(ret) + "）");
            break;
        }
        // 桩体补的是 Return Empty（unknown 类型），不是把 ret 清 0。
        const ast::Stmt* body = ast::stmt_at(program, stub->body);
        if (body == nullptr) {
            status = fail("w58_struct_ret: 桩体缺失");
            break;
        }
        bool has_empty_return = false;
        for (std::uint32_t i = 0; i < body->kids.count; ++i) {
            const ast::Stmt* stmt = ast::stmt_at(
                program, program.arena.stmt_children[body->kids.begin + i]);
            if (stmt == nullptr || stmt->kind != ast::StmtKind::Return) {
                continue;
            }
            const ast::Expr* expr = ast::expr_at(program, stmt->expr_a);
            if (expr != nullptr && expr->kind == ast::ExprKind::Literal &&
                static_cast<ast::LitKind>(expr->lit_kind) ==
                    ast::LitKind::Empty) {
                has_empty_return = true;
            }
        }
        if (!has_empty_return) {
            status = fail("w58_struct_ret: 桩体缺少 Return Empty");
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 普通编译默认按可达引用自动派发：派发表只含被调用方法（consumer+module
// 两个 TAG → targets=2）；不可达且签名无法解析的外部方法不得让整体失败。
// --no-epk-dispatch 关闭派发（不链接运行期桩）。
Status test_w58_epk_dispatch_auto_filter() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w58_auto: 临时目录失败");
    }
    // 私有结构返回类型：声明 .ec 不含该类型 → 若对它计算签名哈希会失败。
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".数据类型 私\n"
        ".成员 a, 整数型\n"
        ".子程序 取私, 私, 公开\n"
        ".局部变量 x, 私\n"
        "    返回 (x)\n"
        ".子程序 好, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        "    返回 (a)\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n";
    Status status;
    do {
        std::string declaration;
        if (auto s = w58_build_module(directory, "w58auto", module_code,
                                      &declaration);
            !s.ok()) {
            status = s;
            break;
        }
        const std::string project = common::path_join(directory, "auto");
        if (auto s = w58_write_consumer(
                project, "w58auto",
                declaration,
                ".版本 2\n"
                ".支持库 krnln\n"
                ".程序集 程序集1\n"
                ".子程序 _启动子程序, 整数型\n"
                "    标准输出 (, 到文本 (好 (2)))\n"
                "    返回 (0)\n");
            !s.ok()) {
            status = s;
            break;
        }
        const std::string exe_path =
            common::path_join(directory, "auto.exe");
        const CliResult built = run_cli({"exe", project, exe_path});
        if (built.code != 0) {
            status = fail("w58_auto: 默认编译失败 code=" +
                          std::to_string(built.code) + " out=" + built.out +
                          " err=" + built.err);
            break;
        }
        if (built.out.find("epk-dispatch=on targets=2") ==
            std::string::npos) {
            status = fail("w58_auto: 未按可达引用过滤/未启用: " +
                          built.out);
            break;
        }
        if (built.err.find("签名哈希失败") != std::string::npos) {
            status = fail("w58_auto: 不可达方法签名失败影响整体: " +
                          built.err);
            break;
        }
        const std::string off_path =
            common::path_join(directory, "off.exe");
        // R12-10c：可达外部方法存在时 --no-epk-dispatch 不再是“关闭派发
        // 后走空桩”，而是编译期硬错误。
        const CliResult off =
            run_cli({"exe", "--no-epk-dispatch", project, off_path});
        if (off.code == 0 ||
            off.err.find("EPK 派发被显式关闭") == std::string::npos) {
            status = fail("w58_auto: --no-epk-dispatch 未报错 code=" +
                          std::to_string(off.code) + " out=" + off.out +
                          " err=" + off.err);
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// R12-10c：模块公开方法只有 19B 声明桩且 0x0D 为空（未声明为外部易包）。
// 可达调用必须编译期报错，不得静默返回本地空桩；不可达引用仍可编译。
Status test_r1210c_bodyless_module_method_reachable() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r1210c_bodyless: 临时目录失败");
    }
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 无体, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        "    返回 (a)\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n";
    Status status;
    do {
        std::string declaration;
        if (auto s = w58_build_module(directory, "w58body", module_code,
                                      &declaration);
            !s.ok()) {
            status = s;
            break;
        }
        if (auto s = w58_clear_epk_method_map(declaration); !s.ok()) {
            status = fail("r1210c_bodyless: 清 0x0D 失败: " +
                          s.to_string());
            break;
        }
        // 可达调用：必须在生成 exe 前报错。
        const std::string reachable_project =
            common::path_join(directory, "reach");
        if (auto s = w58_write_consumer(
                reachable_project, "w58bodyc", declaration,
                ".版本 2\n"
                ".支持库 krnln\n"
                ".程序集 程序集1\n"
                ".子程序 _启动子程序, 整数型\n"
                "    标准输出 (, 到文本 (无体 (7)))\n"
                "    返回 (0)\n");
            !s.ok()) {
            status = s;
            break;
        }
        const std::string reachable_exe =
            common::path_join(directory, "reach.exe");
        const CliResult built =
            run_cli({"exe", reachable_project, reachable_exe});
        if (built.code == 0 ||
            built.err.find("无实现体且未声明为外部易包") ==
                std::string::npos ||
            built.err.find("无体") == std::string::npos) {
            status = fail("r1210c_bodyless: 可达调用未报错 code=" +
                          std::to_string(built.code) + " out=" +
                          built.out + " err=" + built.err);
            break;
        }
        if (common::path_exists(reachable_exe)) {
            status = fail("r1210c_bodyless: 报错后仍产出 exe");
            break;
        }
        // 不可达引用：模块方法被 LinkPlan 裁掉，不得误报。
        const std::string unused_project =
            common::path_join(directory, "unused");
        if (auto s = w58_write_consumer(
                unused_project, "w58bodyu", declaration,
                ".版本 2\n"
                ".支持库 krnln\n"
                ".程序集 程序集1\n"
                ".子程序 _启动子程序, 整数型\n"
                "    返回 (0)\n");
            !s.ok()) {
            status = s;
            break;
        }
        const std::string unused_exe =
            common::path_join(directory, "unused.exe");
        const CliResult unused =
            run_cli({"exe", unused_project, unused_exe});
        if (unused.code != 0) {
            status = fail("r1210c_bodyless: 不可达误报 code=" +
                          std::to_string(unused.code) + " out=" +
                          unused.out + " err=" + unused.err);
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 生成“IDE 形态”消费者 `.e`：0x0C 模块记录 + attr=0x80 声明桩，
// `_启动子程序` 直接调用声明桩（模拟 P2 的真实消费者形态）。
Status w58_write_stub_consumer(const std::string& path,
                               const std::string& module_file,
                               const std::string& stub_name,
                               std::uint32_t space_tag,
                               std::uint32_t stub_tag) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    ast::Ref callee;
    callee.tag = stub_tag;
    callee.name = builder.intern(stub_name);
    callee.lib = 0xFFFEu;
    callee.kind = ast::RefKind::Method;
    callee.bound = 1;
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = builder.add_ref(callee);

    ast::Expr zero;
    zero.kind = ast::ExprKind::Literal;
    zero.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
    zero.value = 0;
    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    ret.expr_a = builder.add_expr(zero);

    const ast::StmtId startup_stmts[] = {builder.add_stmt(call),
                                         builder.add_stmt(ret)};
    ast::Stmt root;
    root.kind = ast::StmtKind::Block;
    root.kids = builder.add_stmt_children(startup_stmts);
    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = 0x04010001u;
    startup.owner = 0x09010001u;
    startup.ret_type = 0x80000301u;
    startup.body = builder.add_stmt(root);
    startup.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(startup);

    ast::Stmt empty;
    empty.kind = ast::StmtKind::Empty;
    ast::Stmt stub_block;
    stub_block.kind = ast::StmtKind::Block;
    const ast::StmtId stub_kids[] = {builder.add_stmt(empty)};
    stub_block.kids = builder.add_stmt_children(stub_kids);
    ast::Method stub;
    stub.name = builder.intern(stub_name);
    stub.tag = stub_tag;
    stub.owner = 0x09C60101u;
    stub.attr = 0x80u;
    stub.ret_type = 0x80000301u;
    stub.body = builder.add_stmt(stub_block);
    stub.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(stub);

    ast::Assembly main_assembly;
    main_assembly.name = builder.intern("main");
    main_assembly.tag = 0x09010001u;
    main_assembly.methods = ast::Range{0, 1};
    program.assemblies.push_back(main_assembly);
    ast::Assembly hidden;
    hidden.name = builder.intern("__HIDDEN_TEMP_MOD__");
    hidden.tag = 0x09C60101u;
    hidden.methods = ast::Range{1, 1};
    program.assemblies.push_back(hidden);

    writer::ContainerWriteRequest request;
    request.program = &program;
    writer::FromTxtModule module;
    module.name = "w58static";
    module.path = module_file;
    module.spaces.push_back(writer::FromTxtModuleSpace{space_tag, 4});
    request.modules.push_back(std::move(module));
    auto written = writer::write_container(request);
    if (!written.ok()) return written.status();
    return common::write_all(path, written.take());
}

// 静态编译保持 ECL 10148：可达的“声明桩 → 0x0D 外部易包方法”直达边。
Status test_w58_epk_static_10148() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w58_static: 临时目录失败");
    }
    const std::string consumer_e = common::path_join(directory, "consumer.e");
    const std::string out_exe = common::path_join(directory, "out.exe");
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 外部方法A, 整数型, 公开\n"
        "    返回 (1)\n";
    Status status;
    do {
        std::string declaration;
        if (auto s = w58_build_module(directory, "w58static", module_code,
                                      &declaration);
            !s.ok()) {
            status = s;
            break;
        }
        if (auto s = w58_write_stub_consumer(consumer_e, "w58static.ec",
                                             "外部方法A", 0x04C60100u,
                                             0x04C60101u);
            !s.ok()) {
            status = s;
            break;
        }
        const CliResult built =
            run_cli({"exe", "--static", consumer_e, out_exe});
        if (built.code == 0) {
            status = fail("w58_static: 静态编译未失败");
            break;
        }
        if (built.err.find("错误(10148)") == std::string::npos) {
            status = fail("w58_static: 缺少 10148: " + built.err);
            break;
        }
        if (common::path_exists(out_exe)) {
            status = fail("w58_static: 失败仍产出 exe");
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// C10-1：结构返回声明桩的合成 `Return Empty` 必须放行。消费者文本工程
// 走模块导入（append_default_return 打内存标记），编译 + 运行期验证返回块
// 所有权（调用方赋值、析构字段 + MFree）。
Status test_w58_epk_struct_ret_compiles() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w58_struct_compile: 临时目录失败");
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".数据类型 列, 公开\n"
        ".成员 值, 整数型\n"
        ".子程序 取列, 列, 公开\n"
        ".局部变量 c, 列\n"
        "    c.值 ＝ 42\n"
        "    返回 (c)\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n";
    Status status;
    do {
        std::string declaration;
        if (auto s = w58_build_module(directory, "w58sc", module_code,
                                      &declaration);
            !s.ok()) {
            status = s;
            break;
        }
        std::string epk_path = common::path_join(directory, "w58sc.epk");
        for (char& ch : epk_path) {
            if (ch == '\\') ch = '/';
        }
        const std::string consumer_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 程序集1\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 c, 列\n"
            "    载入易包文件 (“" + epk_path + "”, “w58sc”)\n"
            "    c ＝ 取列 ()\n"
            "    标准输出 (1, 到文本 (c.值))\n"
            "    返回 (0)\n";
        const std::string project = common::path_join(directory, "run");
        if (auto s = w58_write_consumer(project, "w58scr", declaration,
                                        consumer_code);
            !s.ok()) {
            status = s;
            break;
        }
        const std::string exe_path = common::path_join(directory, "run.exe");
        const CliResult built = run_cli({"exe", project, exe_path});
        if (built.code != 0) {
            status = fail("w58_struct_compile: 编译失败 code=" +
                          std::to_string(built.code) + " out=" + built.out +
                          " err=" + built.err);
            break;
        }
        if (built.err.find("ECL_10044") != std::string::npos) {
            status = fail("w58_struct_compile: 结构返回仍报 10044: " +
                          built.err);
            break;
        }
        if (built.out.find("epk-dispatch=on") == std::string::npos) {
            status = fail("w58_struct_compile: 未启用 EPK 派发: " +
                          built.out);
            break;
        }
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 || output != "42") {
            status = fail("w58_struct_compile: 运行 exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// C10-1：`.e` 已序列化形态（t2e/rebuild-e 把导入结果写回后内存标记丢失，
// 只剩“声明桩唯一语句 Return Empty”）。check 与 exe 都必须放行。
Status test_w58_epk_struct_ret_serialized() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w58_struct_serialized: 临时目录失败");
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".数据类型 列, 公开\n"
        ".成员 值, 整数型\n"
        ".子程序 取列, 列, 公开\n"
        ".局部变量 c, 列\n"
        "    c.值 ＝ 42\n"
        "    返回 (c)\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n";
    Status status;
    do {
        std::string declaration;
        if (auto s = w58_build_module(directory, "w58sr", module_code,
                                      &declaration);
            !s.ok()) {
            status = s;
            break;
        }
        const std::string project = common::path_join(directory, "src");
        if (auto s = w58_write_consumer(
                project, "w58srs", declaration,
                ".版本 2\n"
                ".支持库 krnln\n"
                ".程序集 程序集1\n"
                ".子程序 _启动子程序, 整数型\n"
                "    取列 ()\n"
                "    返回 (0)\n");
            !s.ok()) {
            status = s;
            break;
        }
        const std::string consumer_e =
            common::path_join(directory, "consumer.e");
        const CliResult converted = run_cli({"t2e", project, consumer_e});
        if (converted.code != 0) {
            status = fail("w58_struct_serialized: t2e 失败 code=" +
                          std::to_string(converted.code) + " err=" +
                          converted.err);
            break;
        }
        const CliResult checked = run_cli({"check", consumer_e});
        if (checked.code != 0 ||
            checked.out.find("ECL_10044") != std::string::npos ||
            checked.err.find("ECL_10044") != std::string::npos) {
            status = fail("w58_struct_serialized: check 仍报错 code=" +
                          std::to_string(checked.code) + " out=" +
                          checked.out + " err=" + checked.err);
            break;
        }
        const std::string exe_path = common::path_join(directory, "ser.exe");
        const CliResult built = run_cli({"exe", consumer_e, exe_path});
        if (built.code != 0 ||
            built.err.find("ECL_10044") != std::string::npos) {
            status = fail("w58_struct_serialized: exe 失败 code=" +
                          std::to_string(built.code) + " err=" + built.err);
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// C10-1 负例：用户显式 `返回 ()` + 结构返回类型仍报 10044（不得被
// “声明桩放行”规则误放行）。
Status test_w58_explicit_empty_return_struct_10044() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w58_explicit_empty: 临时目录失败");
    const std::string project = common::path_join(directory, "neg");
    Status status;
    do {
        if (auto s = w19_write_file(
                common::path_join(project, "配置.config.json"),
                "{\n"
                "    \"程序类型\": 0,\n"
                "    \"名称\": \"w58neg\",\n"
                "    \"支持库\": [\"krnln\"],\n"
                "    \"模块\": []\n"
                "}\n");
            !s.ok()) {
            status = s;
            break;
        }
        if (auto s = w19_write_file(
                common::path_join(common::path_join(project, "代码"),
                                  "程序集1.static.e.txt"),
                ".版本 2\n"
                ".支持库 krnln\n"
                ".程序集 程序集1\n"
                ".数据类型 列\n"
                ".成员 值, 整数型\n"
                ".子程序 取列, 列\n"
                "返回 ()\n"
                ".子程序 _启动子程序, 整数型\n"
                ".局部变量 x, 列\n"
                "x ＝ 取列 ()\n"
                "返回 (0)\n");
            !s.ok()) {
            status = s;
            break;
        }
        const std::string exe_path = common::path_join(directory, "neg.exe");
        const CliResult built = run_cli({"exe", project, exe_path});
        if (built.code != 3) {
            status = fail("w58_explicit_empty: 未拒绝 code=" +
                          std::to_string(built.code) + " err=" + built.err);
            break;
        }
        if (built.err.find("ECL_10044") == std::string::npos ||
            built.err.find("空白型") == std::string::npos) {
            status = fail("w58_explicit_empty: 诊断不符: " + built.err);
            break;
        }
        if (common::path_exists(exe_path)) {
            status = fail("w58_explicit_empty: 报错仍产出 exe");
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// C10-1：类返回声明桩放行。三种形态：
//   1. 内存标记（bind 合成）；
//   2. 已序列化但所属程序集是模块隐藏 `__ecmod*`（t2e/.e 形态）；
//   3. 用户显式 `返回 ()`（用户程序集、无标记）仍报 10044。
Status test_w58_class_ret_declaration_stub_allowed() {
    const auto run_case = [](bool marker, bool hidden) {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        ast::Assembly cls;
        cls.tag = 0x49010001u;
        cls.name = builder.intern("类1");
        program.assemblies.push_back(cls);
        ast::Assembly owner;
        if (hidden) {
            owner.tag = 0x09C60001u;
            owner.name = builder.intern("__ecmod0_asm_09C60001");
        } else {
            owner.tag = 0x09010001u;
            owner.name = builder.intern("程序集1");
        }
        program.assemblies.push_back(owner);
        ast::Expr empty;
        empty.kind = ast::ExprKind::Literal;
        empty.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Empty);
        const ast::ExprId empty_id = builder.add_expr(empty);
        ast::Stmt ret;
        ret.kind = ast::StmtKind::Return;
        ret.expr_a = empty_id;
        if (marker) ret.u8a = ast::kStmtSyntheticReturn;
        const ast::StmtId ret_id = builder.add_stmt(ret);
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        const ast::StmtId kids[] = {ret_id};
        block.kids = builder.add_stmt_children(kids);
        ast::Method method;
        method.name = builder.intern("取类");
        method.tag = 0x04010001u;
        method.owner = owner.tag;
        method.ret_type = cls.tag;
        method.body = builder.add_stmt(block);
        program.methods.push_back(method);
        bind::ReturnCheckOptions options;
        // B100 R6 Q1：可达根只认精确名 `_启动子程序`（ECL 不再回退方法 0）。
        // 本用例只验证声明桩识别，显式把唯一方法设为根。
        options.extra_roots.push_back(0);
        bind::BindResult result;
        bind::check_returns(program, options, result);
        std::string codes;
        for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
            if (!codes.empty()) codes += ',';
            codes += diagnostic.code;
        }
        return std::pair<int, std::string>(
            static_cast<int>(result.stats.errors), codes);
    };
    const auto marked = run_case(true, false);
    if (marked.first != 0) {
        return fail("w58_class_stub: 内存标记未放行 errors=" +
                    std::to_string(marked.first) + " codes=" + marked.second);
    }
    const auto serialized = run_case(false, true);
    if (serialized.first != 0) {
        return fail("w58_class_stub: __ecmod 序列化形态未放行 errors=" +
                    std::to_string(serialized.first) +
                    " codes=" + serialized.second);
    }
    const auto explicit_empty = run_case(false, false);
    if (explicit_empty.first != 1 ||
        explicit_empty.second.find("ECL_10044") == std::string::npos) {
        return fail("w58_class_stub: 显式 返回 () 未报 10044 errors=" +
                    std::to_string(explicit_empty.first) +
                    " codes=" + explicit_empty.second);
    }
    return {};
}

// ---------- R14-8：模块 `.ec` 版本/签名不符的通用诊断 ----------
// 用文本工程 → t2e 生成一个含公开 3 参方法的模块 `.ec`。0x0C 记录的
// size/FILETIME 只作记录（用户决策 2026-12-03）：大小不符不再告警，
// 模块照常按路径装载；同名形参不符仍要诊断，不改变绑定行为。
Status r14_write_module_ec(const std::string& directory,
                           const std::string& module_ec,
                           const std::string& method_name) {
    const std::string project = common::path_join(directory, "r14modsrc");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"r14diag\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    if (auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        !status.ok()) {
        return status;
    }
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 " + method_name + ", 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        ".参数 c, 整数型\n"
        "    返回 (a)\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n";
    if (auto status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "程序集1.static.e.txt"),
            code);
        !status.ok()) {
        return status;
    }
    const CliResult built = run_cli({"t2e", project, module_ec});
    if (built.code != 0) {
        return fail("r14_module_diag: t2e 失败 code=" +
                    std::to_string(built.code) + " out=" + built.out +
                    " err=" + built.err);
    }
    return {};
}

std::string r14_join_warnings(const bind::ModuleImportResult& result) {
    std::string joined;
    for (const std::string& warning : result.warnings) {
        joined += warning;
        joined += '\n';
    }
    return joined;
}

Status test_r14_module_diag_file_size() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r14_module_diag_file_size: 临时目录失败");
    }
    const std::string module_ec = common::path_join(directory, "r14diag.ec");
    Status status = r14_write_module_ec(directory, module_ec, "卡服务");
    if (status.ok()) {
        auto bytes = common::read_all(module_ec);
        if (!bytes.ok()) {
            status = fail("r14_module_diag_file_size: 读取模块失败: " +
                          bytes.status().to_string());
        } else {
            ast::Program consumer;
            bind::ModuleSpec spec(module_ec);
            spec.name = "诊断模块";
            spec.file_size =
                static_cast<std::uint32_t>(bytes.value().size()) + 466u;
            auto imported = bind::import_modules(consumer, {spec}, directory);
            if (!imported.ok()) {
                status = fail("r14_module_diag_file_size: import 失败: " +
                              imported.status().to_string());
            } else {
                const std::string joined =
                    r14_join_warnings(imported.value());
                // 记录大小与实际不同也必须放行：路径上的 .ec 才是真值。
                if (joined.find("大小与 0x0C 记录不符") !=
                    std::string::npos) {
                    status = fail(
                        "r14_module_diag_file_size: 不应再报大小不符警告: " +
                        joined);
                } else if (joined.find("找不到模块文件") !=
                           std::string::npos) {
                    status = fail(
                        "r14_module_diag_file_size: 大小不符不应影响装载: " +
                        joined);
                }
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

Status test_r14_module_diag_param_mismatch() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r14_module_diag_param_mismatch: 临时目录失败");
    }
    const std::string module_ec = common::path_join(directory, "r14diag.ec");
    Status status = r14_write_module_ec(directory, module_ec, "卡服务");
    if (status.ok()) {
        ast::Program consumer;
        ast::AstBuilder builder(consumer.arena);
        consumer.libraries.push_back(builder.intern("krnln"));
        // 消费者 IDE 0x0C 声明桩：同名方法只有 2 个形参（模块实现是 3 参）。
        ast::VarDecl param_a;
        param_a.name = builder.intern("a");
        param_a.type = 0x80000301u;  // 整数型
        ast::VarDecl param_b;
        param_b.name = builder.intern("b");
        param_b.type = 0x80000301u;
        consumer.vars.push_back(param_a);
        consumer.vars.push_back(param_b);
        ast::Stmt empty;
        empty.kind = ast::StmtKind::Empty;
        const ast::StmtId empty_id = builder.add_stmt(empty);
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        const ast::StmtId block_kids[] = {empty_id};
        block.kids = builder.add_stmt_children(block_kids);
        ast::Method stub;
        stub.name = builder.intern("卡服务");
        stub.tag = 0x04C60002u;
        stub.owner = 0x09010001u;
        stub.attr = 0x80u;
        stub.params = ast::Range{0, 2};
        stub.body = builder.add_stmt(block);
        consumer.methods.push_back(stub);
        ast::Assembly assembly;
        assembly.name = builder.intern("程序集1");
        assembly.tag = 0x09010001u;
        assembly.methods = ast::Range{0, 1};
        consumer.assemblies.push_back(assembly);

        bind::ModuleSpec spec(module_ec);
        spec.name = "诊断模块";
        auto imported = bind::import_modules(consumer, {spec}, directory);
        if (!imported.ok()) {
            status = fail("r14_module_diag_param_mismatch: import 失败: " +
                          imported.status().to_string());
        } else {
            const std::string joined = r14_join_warnings(imported.value());
            if (joined.find("形参个数不符") == std::string::npos ||
                joined.find("「卡服务」声明 2 参 vs 实现 3 参") ==
                    std::string::npos) {
                status = fail(
                    "r14_module_diag_param_mismatch: 缺少形参不符警告: " +
                    joined);
            } else if (imported.value()
                           .stats.filled_declaration_methods != 0) {
                status = fail("r14_module_diag_param_mismatch: 不应填充"
                              "旧签名声明桩 filled=" +
                              std::to_string(
                                  imported.value()
                                      .stats.filled_declaration_methods));
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- R30-R4 T1：0x0C 绝对路径不存在 → 按文件名回退 ----------
// ECL 实测（docs/reference/r30-module-path.md §2.2 A2/A3/M/Q/K2）：记录里
// 的绝对路径在本机不存在时，ECL 按 basename 回退到 `.e` 同目录，再查
// `D:\e\ecom`。ecxx 顺序：工程目录 → ET_ECOM_DIR → 安装目录 → 父/祖父目录。

Status test_r30_abs_module_fallback_project() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r30_abs_fallback: 临时目录失败");
    const std::string module_ec = common::path_join(directory, "r30abs.ec");
    Status status = r14_write_module_ec(directory, module_ec, "回退方法");
    if (status.ok()) {
        ast::Program consumer;
        bind::ModuleSpec spec("C:\\no\\such\\r30abs.ec");
        spec.name = "r30abs";
        auto imported = bind::import_modules(consumer, {spec}, directory);
        if (!imported.ok()) {
            status = fail("r30_abs_fallback: import 失败: " +
                          imported.status().to_string());
        } else {
            const std::string joined = r14_join_warnings(imported.value());
            if (joined.find("0x0C 绝对路径不存在") == std::string::npos ||
                joined.find("C:\\no\\such\\r30abs.ec") == std::string::npos ||
                joined.find("来源=工程目录") == std::string::npos ||
                joined.find(module_ec) == std::string::npos) {
                status = fail("r30_abs_fallback: 回退警告不完整: " + joined);
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

Status test_r30_abs_module_fallback_missing() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r30_abs_missing: 临时目录失败");
    ast::Program consumer;
    bind::ModuleSpec spec("C:\\no\\such\\r30missing.ec");
    spec.name = "r30missing";
    auto imported = bind::import_modules(consumer, {spec}, directory);
    Status status;
    if (!imported.ok()) {
        status = fail("r30_abs_missing: import 失败: " +
                      imported.status().to_string());
    } else {
        const std::string joined = r14_join_warnings(imported.value());
        if (joined.find("找不到模块文件: C:\\no\\such\\r30missing.ec") ==
            std::string::npos) {
            status = fail("r30_abs_missing: 缺少既有缺失警告: " + joined);
        } else if (joined.find("0x0C 绝对路径不存在") != std::string::npos) {
            status = fail("r30_abs_missing: 无候选时不应报回退: " + joined);
        }
    }
    remove_directory_tree(directory);
    return status;
}

Status test_r30_abs_module_fallback_env() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r30_abs_env: 临时目录失败");
    const std::string ecom = common::path_join(directory, "ecom");
    const std::string module_ec = common::path_join(ecom, "r30env.ec");
    Status status = r14_write_module_ec(directory, module_ec, "环境方法");
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    std::string previous;
    if (const char* env = std::getenv("ET_ECOM_DIR"); env != nullptr) {
        previous = env;
    }
    _putenv_s("ET_ECOM_DIR", ecom.c_str());
    ast::Program consumer;
    bind::ModuleSpec spec("C:\\no\\such\\r30env.ec");
    spec.name = "r30env";
    const std::string project = common::path_join(directory, "emptyproj");
    auto imported = bind::import_modules(consumer, {spec}, project);
    _putenv_s("ET_ECOM_DIR", previous.c_str());
    if (!imported.ok()) {
        status = fail("r30_abs_env: import 失败: " +
                      imported.status().to_string());
    } else {
        const std::string joined = r14_join_warnings(imported.value());
        if (joined.find("0x0C 绝对路径不存在") == std::string::npos ||
            joined.find("来源=ET_ECOM_DIR") == std::string::npos ||
            joined.find(module_ec) == std::string::npos) {
            status = fail("r30_abs_env: 回退警告不完整: " + joined);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 文本工程 t2e：配置里的模块绝对路径失效，`.ec` 放在工程目录 → 预载按
// basename 回退；输出 0x0C 写工程相对路径，`.e` 可被 check 解析。
Status test_r30_t2e_abs_module_fallback() {
    const std::string fixture = common::path_join(
        common::path_join(common::path_join(
                              common::path_join(w16_repo_root(), "tests"),
                              "fixtures"),
                          "r19-tag-collision"),
        "coll_const.ec");
    if (!common::path_exists(fixture)) return {};  // 外部 fixture 缺失时跳过
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r30_t2e_fallback: 临时目录失败");
    const std::string project = common::path_join(directory, "proj");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json",
          "{\n"
          "    \"程序类型\": 0,\n"
          "    \"名称\": \"r30t2e\",\n"
          "    \"支持库\": [\"krnln\"],\n"
          "    \"模块\": [\"C:\\\\no\\\\such\\\\coll_const.ec\"]\n"
          "}\n"},
         {"代码/程序集1.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 程序集1\n"
          ".子程序 _启动子程序, 整数型\n"
          "    返回 (0)\n"}});
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    auto module_bytes = common::read_all(fixture);
    if (!module_bytes.ok()) {
        remove_directory_tree(directory);
        return fail("r30_t2e_fallback: 读取 fixture 失败: " +
                    module_bytes.status().to_string());
    }
    if (auto written = common::write_all(
            common::path_join(project, "coll_const.ec"),
            module_bytes.value());
        !written.ok()) {
        remove_directory_tree(directory);
        return fail("r30_t2e_fallback: 写入 .ec 失败: " +
                    written.to_string());
    }
    const std::string out_e = common::path_join(project, "out.e");
    const CliResult built = run_cli({"t2e", project, out_e});
    if (built.code != 0) {
        status = fail("r30_t2e_fallback: t2e rc=" +
                      std::to_string(built.code) + " err=" + built.err);
    } else if (built.err.find("0x0C 绝对路径不存在") == std::string::npos ||
               built.err.find("来源=工程目录") == std::string::npos) {
        status = fail("r30_t2e_fallback: t2e 缺少回退警告: " + built.err);
    } else {
        container::Container parsed;
        if (auto parsed_status = parsed.parse_file(out_e);
            !parsed_status.ok()) {
            status = fail("r30_t2e_fallback: 解析输出失败: " +
                          parsed_status.to_string());
        } else {
            const model::ModuleInfo info = model::parse_module_info(parsed);
            if (info.modules.modules.size() != 1) {
                status = fail("r30_t2e_fallback: 模块记录数=" +
                              std::to_string(info.modules.modules.size()));
            } else if (info.modules.modules[0].path != "coll_const.ec") {
                status = fail("r30_t2e_fallback: 0x0C path=" +
                              info.modules.modules[0].path);
            } else {
                const CliResult checked = run_cli({"check", out_e});
                if (checked.code != 0) {
                    status = fail("r30_t2e_fallback: check rc=" +
                                  std::to_string(checked.code) +
                                  " err=" + checked.err);
                }
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

Status r30_write_module_e(const std::string& path,
                          const std::string& module_path,
                          std::uint32_t file_size = 0,
                          std::uint64_t file_time = 0);
Status r30_copy_fixture(const std::string& fixture,
                        const std::string& destination);

// 0x0C 模块绝对路径缺失 → 按 basename 回退到工程目录的 edge.ec。
// 批 86（C86-1）：不依赖本机 `test2/edge配置.e` 记录的绝对路径状态；
// 用最小 `.e` 指向保证不存在的路径，工程目录放一份 edge.ec。
// 链接较重，仅 `--full` 运行。样本缺失时 SKIP。
Status test_r30_edge_config_abs_fallback() {
    const std::string root = w6a_root();
    if (root.empty()) return {};
    const std::string source_ec = common::path_join(
        common::path_join(root, "test2"), "edge.ec");
    if (!common::path_exists(source_ec)) return {};
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r30_edge_config: 临时目录失败");
    const std::string edge_ec = common::path_join(directory, "edge.ec");
    Status status;
    if (auto copied = r30_copy_fixture(source_ec, edge_ec); !copied.ok()) {
        status = copied;
    }
    const std::string e_path = common::path_join(directory, "r30edge.e");
    if (status.ok()) {
        auto size = common::file_size(edge_ec);
        status = r30_write_module_e(
            e_path, "C:\\no-such-r30-dir\\edge.ec",
            size.ok() ? static_cast<std::uint32_t>(size.value()) : 0);
    }
    const std::string out = common::path_join(directory, "r30edge.exe");
    CliResult built;
    if (status.ok()) built = run_cli({"exe", e_path, out});
    if (status.ok() && built.code != 0) {
        status = fail("r30_edge_config: rc=" + std::to_string(built.code) +
                      " err=" + built.err.substr(0, 800));
    } else if (status.ok() &&
               (built.err.find("0x0C 绝对路径不存在") == std::string::npos ||
                built.err.find("来源=工程目录") == std::string::npos)) {
        status = fail("r30_edge_config: 缺少回退警告: " +
                      built.err.substr(0, 800));
    } else if (status.ok() && !exe_build_ok(built.out + built.err)) {
        status = fail("r30_edge_config: 构建未成功: " + built.out +
                      built.err.substr(0, 800));
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- R30-R4 T2：--module-dir + 缺失/多候选硬诊断 ----------

// 最小 `.e`：空程序 + 一条 0x0C 模块记录。用于 CLI 模块解析诊断。
Status r30_write_module_e(const std::string& path,
                          const std::string& module_path,
                          std::uint32_t file_size,
                          std::uint64_t file_time) {
    ast::Program program;
    // 入口规则：合成消费者 `.e` 也需要唯一的 `_启动子程序`。
    {
        ast::AstBuilder builder(program.arena);
        ast::Assembly assembly;
        assembly.name = builder.intern("main");
        assembly.tag = 0x01000001u;
        program.assemblies.push_back(assembly);
        ast::Expr zero;
        zero.kind = ast::ExprKind::Literal;
        zero.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
        zero.value = 0;
        const ast::ExprId zero_id = builder.add_expr(zero);
        ast::Stmt ret;
        ret.kind = ast::StmtKind::Return;
        ret.expr_a = zero_id;
        const ast::StmtId ret_id = builder.add_stmt(ret);
        const ast::StmtId body_kids[] = {ret_id};
        ast::Stmt body;
        body.kind = ast::StmtKind::Block;
        body.kids = builder.add_stmt_children(body_kids);
        ast::Method startup;
        startup.name = builder.intern("_启动子程序");
        startup.tag = 0x04000001u;
        startup.owner = assembly.tag;
        startup.ret_type = 0x80000301u;  // 整数型
        startup.body = builder.add_stmt(body);
        program.methods.push_back(startup);
    }
    writer::ContainerWriteRequest request;
    request.program = &program;
    writer::FromTxtModule module;
    module.name = "r30mod";
    module.path = module_path;
    module.file_size = file_size;
    module.file_time = file_time;
    request.modules = {module};
    auto bytes = writer::write_container(request);
    if (!bytes.ok()) {
        return fail("r30_write_module_e: " + bytes.status().to_string());
    }
    return common::write_all(path, bytes.value());
}

Status r30_copy_fixture(const std::string& fixture,
                        const std::string& destination) {
    auto bytes = common::read_all(fixture);
    if (!bytes.ok()) return bytes.status();
    return common::write_all(destination, bytes.value());
}

// bind 层：绝对路径缺失时 --module-dir 按命令行顺序优先于工程目录。
Status test_r30_module_dir_hit() {
    const std::string fixture = common::path_join(
        common::path_join(common::path_join(
                              common::path_join(w16_repo_root(), "tests"),
                              "fixtures"),
                          "r19-tag-collision"),
        "coll_const.ec");
    if (!common::path_exists(fixture)) return {};  // fixture 缺失时跳过
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r30_module_dir_hit: 临时目录失败");
    const std::string mods = common::path_join(directory, "mods");
    const std::string module_ec = common::path_join(mods, "r30hit.ec");
    Status status = w13b_write_project(directory, {{"mods/.keep", ""}});
    if (status.ok()) status = r30_copy_fixture(fixture, module_ec);
    if (status.ok()) {
        ast::Program consumer;
        bind::ModuleSpec spec("C:\\no\\such\\r30hit.ec");
        spec.name = "r30hit";
        bind::ModuleImportOptions options;
        options.search_dirs = {mods};
        auto imported =
            bind::import_modules(consumer, {spec}, directory, false, &options);
        if (!imported.ok()) {
            status = fail("r30_module_dir_hit: import 失败: " +
                          imported.status().to_string());
        } else {
            const std::string joined = r14_join_warnings(imported.value());
            if (joined.find("来源=--module-dir") == std::string::npos ||
                joined.find(module_ec) == std::string::npos) {
                status = fail("r30_module_dir_hit: 未按 --module-dir 命中: " +
                              joined);
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// CLI 参数：`--module-dir` 缺值 / 不是目录 → rc=2 + 用法。
Status test_r30_module_dir_bad_value() {
    const std::string e =
        common::path_join(common::path_join(
                              common::path_join(w16_repo_root(), "tests"),
                              "fixtures"),
                          "r19-tag-collision/const_collision.e");
    if (!common::path_exists(e)) return {};
    const CliResult missing = run_cli({"check", e, "--module-dir"});
    Status status;
    if (missing.code != 2 ||
        missing.err.find("--module-dir 需要目录参数") == std::string::npos) {
        status = fail("r30_module_dir_bad_value: 缺值 rc=" +
                      std::to_string(missing.code) + " err=" + missing.err);
    } else {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("r30_module_dir_bad_value: 临时目录失败");
        }
        const std::string nonexistent = common::path_join(directory, "nope");
        const CliResult bad = run_cli(
            {"check", e, "--module-dir=" + nonexistent});
        if (bad.code != 2 ||
            bad.err.find("--module-dir 需要已存在的目录") ==
                std::string::npos) {
            status = fail("r30_module_dir_bad_value: 非目录 rc=" +
                          std::to_string(bad.code) + " err=" + bad.err);
        }
        remove_directory_tree(directory);
    }
    return status;
}

// exe：模块缺失在导入阶段直接 rc=3（不再落到 codegen rc=6），文案含
// `模块缺失`、`ECL -15 缺乏模块` 与 `--module-dir` 提示。
Status test_r30_module_missing_is_error() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r30_missing_error: 临时目录失败");
    const std::string project = common::path_join(directory, "proj");
    const std::string e = common::path_join(project, "r30miss.e");
    const std::string empty_dir = common::path_join(directory, "mods");
    Status status =
        w13b_write_project(directory, {{"proj/.keep", ""}, {"mods/.keep", ""}});
    if (status.ok()) {
        status = r30_write_module_e(e, "C:\\no\\such\\r30miss.ec");
    }
    if (status.ok()) {
        const std::string out = common::path_join(directory, "out.exe");
        const CliResult built =
            run_cli({"exe", e, out, "--module-dir", empty_dir});
        if (built.code != 3) {
            status = fail("r30_missing_error: rc=" +
                          std::to_string(built.code) + " err=" +
                          built.err.substr(0, 400));
        } else if (built.err.find("模块缺失") == std::string::npos ||
                   built.err.find("ECL -15 缺乏模块") == std::string::npos ||
                   built.err.find("--module-dir") == std::string::npos ||
                   built.err.find("C:\\no\\such\\r30miss.ec") ==
                       std::string::npos) {
            status = fail("r30_missing_error: 文案不完整: " +
                          built.err.substr(0, 600));
        }
    }
    remove_directory_tree(directory);
    return status;
}

// exe：工程目录 + --module-dir 两个内容不同的同名候选 → rc=3，列出全部
// 候选（路径/大小/来源）；check 保持 warning 并按优先级选择。
Status test_r30_module_ambiguous() {
    const std::string base = common::path_join(
        common::path_join(common::path_join(w16_repo_root(), "tests"),
                          "fixtures"),
        "r19-tag-collision");
    const std::string first = common::path_join(base, "coll_const.ec");
    const std::string second = common::path_join(base, "coll_method_tags.ec");
    if (!common::path_exists(first) || !common::path_exists(second)) return {};
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r30_ambiguous: 临时目录失败");
    const std::string project = common::path_join(directory, "proj");
    const std::string mods = common::path_join(directory, "mods");
    const std::string e = common::path_join(project, "r30amb.e");
    const std::string project_ec = common::path_join(project, "r30amb.ec");
    const std::string mods_ec = common::path_join(mods, "r30amb.ec");
    Status status =
        w13b_write_project(directory, {{"proj/.keep", ""}, {"mods/.keep", ""}});
    if (status.ok()) status = r30_write_module_e(e, "C:\\no\\such\\r30amb.ec");
    if (status.ok()) status = r30_copy_fixture(first, project_ec);
    if (status.ok()) status = r30_copy_fixture(second, mods_ec);
    if (status.ok()) {
        const std::string out = common::path_join(directory, "out.exe");
        const CliResult built =
            run_cli({"exe", e, out, "--module-dir", mods});
        if (built.code != 3) {
            status = fail("r30_ambiguous: exe rc=" +
                          std::to_string(built.code) + " err=" +
                          built.err.substr(0, 400));
        } else if (built.err.find("多个同名候选且内容不同") ==
                       std::string::npos ||
                   built.err.find(project_ec) == std::string::npos ||
                   built.err.find(mods_ec) == std::string::npos ||
                   built.err.find("来源=") == std::string::npos) {
            status = fail("r30_ambiguous: exe 未列出全部候选: " +
                          built.err.substr(0, 800));
        }
    }
    if (status.ok()) {
        const CliResult checked =
            run_cli({"check", e, "--module-dir", mods});
        if (checked.code != 0) {
            status = fail("r30_ambiguous: check rc=" +
                          std::to_string(checked.code) + " err=" +
                          checked.err.substr(0, 400));
        } else if (checked.err.find("多个同名候选且内容不同") ==
                       std::string::npos ||
                   checked.err.find("请用 --module-dir") ==
                       std::string::npos) {
            status = fail("r30_ambiguous: check 缺少多候选 warning: " +
                          checked.err.substr(0, 800));
        }
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- C36-1：裸文件名 `.e` 的工程目录必须回退到 CWD ----------
// 复现：`cd test2 && ecxx exe edge配置.e` 时 `common::parent_path` 为空，
// 模块回退与相对模块（`coll_const.ec`）都不会查当前目录，导致 rc=3。
// 修复后工程目录为空串时按 `.` 处理；check/exe 共用该推导。

// 在指定目录下执行进程内 CLI，退出后恢复 CWD（自测串行，无并发风险）。
Status c36_run_cli_in_directory(const std::string& directory,
                                const std::vector<std::string>& args,
                                CliResult* result) {
    wchar_t previous[32768] = {};
    const DWORD length = GetCurrentDirectoryW(32768, previous);
    auto wide = common::utf8_to_wide(directory);
    if (!wide.ok()) return wide.status();
    if (SetCurrentDirectoryW(wide.value().c_str()) == 0) {
        return fail("c36: SetCurrentDirectoryW failed");
    }
    *result = run_cli(args);
    if (length != 0) (void)SetCurrentDirectoryW(previous);
    return {};
}

// 合成用例：`.e` 与相对路径模块 `.ec` 同目录，以裸文件名运行 check/exe。
Status test_c36_bare_filename_module_fallback() {
    const std::string base = common::path_join(
        common::path_join(common::path_join(w16_repo_root(), "tests"),
                          "fixtures"),
        "r19-tag-collision");
    const std::string e_fixture = common::path_join(base, "const_collision.e");
    const std::string ec_fixture = common::path_join(base, "coll_const.ec");
    if (!common::path_exists(e_fixture) || !common::path_exists(ec_fixture)) {
        return {};  // fixture 缺失时跳过
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("c36_bare_filename: 临时目录失败");
    Status status = r30_copy_fixture(
        e_fixture, common::path_join(directory, "const_collision.e"));
    if (status.ok()) {
        status = r30_copy_fixture(ec_fixture,
                                  common::path_join(directory, "coll_const.ec"));
    }
    if (status.ok()) {
        CliResult checked;
        status = c36_run_cli_in_directory(
            directory, {"check", "const_collision.e"}, &checked);
        if (status.ok() && checked.code != 0) {
            status = fail("c36_bare_filename check rc=" +
                          std::to_string(checked.code) +
                          " err=" + checked.err.substr(0, 600));
        }
    }
    if (status.ok()) {
        CliResult built;
        status = c36_run_cli_in_directory(
            directory, {"exe", "const_collision.e", "out.exe"}, &built);
        if (status.ok() && built.code != 0) {
            status = fail("c36_bare_filename exe rc=" +
                          std::to_string(built.code) +
                          " err=" + built.err.substr(0, 600));
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 裸文件名编译：工程目录内的 `.e` 以相对名给出；0x0C 绝对路径失效时按
// basename 回退到同目录 `edge.ec`。批 86（C86-1）：不依赖本机原始样本
// 记录的绝对路径是否恰好存在，用最小 `.e` + 复制的 edge.ec 构造。
// 链接较重，仅 `--full` 运行。
Status test_c36_bare_filename_edge_config() {
    const std::string root = w6a_root();
    if (root.empty()) return {};
    const std::string source_ec =
        common::path_join(common::path_join(root, "test2"), "edge.ec");
    if (!common::path_exists(source_ec)) return {};
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("c36_edge: 临时目录失败");
    const std::string edge_ec = common::path_join(directory, "edge.ec");
    Status status;
    if (auto copied = r30_copy_fixture(source_ec, edge_ec); !copied.ok()) {
        status = copied;
    }
    const std::string e_name = "c36edge.e";
    if (status.ok()) {
        auto size = common::file_size(edge_ec);
        status = r30_write_module_e(
            common::path_join(directory, e_name),
            "C:\\no-such-c36-dir\\edge.ec",
            size.ok() ? static_cast<std::uint32_t>(size.value()) : 0);
    }
    const std::string out = common::path_join(directory, "c36edge.exe");
    CliResult built;
    if (status.ok()) {
        status = c36_run_cli_in_directory(
            directory, {"exe", e_name, out}, &built);
    }
    if (status.ok() && built.code != 0) {
        status = fail("c36_edge: rc=" + std::to_string(built.code) +
                      " err=" + built.err.substr(0, 800));
    } else if (status.ok()) {
        const std::string all = built.out + built.err;
        if (!exe_build_ok(all)) {
            status = fail("c36_edge: 构建未成功: " + built.out +
                          built.err.substr(0, 800));
        } else if (built.err.find("0x0C 绝对路径不存在") ==
                       std::string::npos ||
                   built.err.find("来源=工程目录") == std::string::npos) {
            status = fail("c36_edge: 缺少裸文件名回退警告: " +
                          built.err.substr(0, 800));
        }
    }
    remove_directory_tree(directory);
    return status;
}

// R23-R1：复用消费者类的基类回填不依赖私有类闭包。模块 #6（HP_Socket
// 类型链）没有延迟私有类时，原实现把回填循环包在 `deferred_private`
// 非空分支内而不执行，派生消费者类布局缺基类成员（OnReceive 的
// m_hListener）。用最小合成模块（基类 → 中间类 → 派生类 + 公开方法）
// 验证：消费者声明的派生类导入后 base 指向合并后的中间类。
Status test_r23_reuse_consumer_base_backfill() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r23_reuse_base: 临时目录失败");
    const std::string project = common::path_join(directory, "modsrc");
    const std::string module_ec = common::path_join(directory, "r23base.ec");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"r23base\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w13b_write_project(
        project,
        {{"配置.config.json", config},
         {"代码/程序集1.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 程序集1\n"
          ".子程序 _启动子程序, 整数型\n"
          "    返回 (0)\n"},
         {"代码/基类.class.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 基类, 公开, 基类\n"
          ".程序集变量 m_listener, 整数型\n"},
         {"代码/中间类.class.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 中间类, 公开, 中间类\n"
          ".继承 基类\n"},
         {"代码/派生类.class.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 派生类, 公开, 派生类\n"
          ".继承 中间类\n"
          ".子程序 探针, 整数型, 公开\n"
          "    返回 (m_listener)\n"}});
    if (status.ok()) {
        const CliResult built = run_cli({"t2e", project, module_ec});
        if (built.code != 0) {
            status = fail("r23_reuse_base: t2e 失败 code=" +
                          std::to_string(built.code) + " err=" + built.err);
        }
    }

    // 消费者：IDE 声明格式（attr=0x80 声明桩），声明派生类与中间类但
    // 不带 `.继承`（misc 消费者 `.e` 的扁平化形态）。派生类的基类回填
    // 必须由导入器完成，否则布局缺基类成员。
    constexpr std::uint32_t kDerivedTag = 0x49C6A100u;
    constexpr std::uint32_t kMiddleTag = 0x49C6A101u;
    constexpr std::uint32_t kStubTag = 0x04C6A100u;
    ast::Program consumer;
    ast::AstBuilder builder(consumer.arena);
    consumer.libraries.push_back(builder.intern("krnln"));
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    const ast::StmtId block_id = builder.add_stmt(block);
    ast::Method stub;
    stub.name = builder.intern("探针");
    stub.tag = kStubTag;
    stub.owner = kDerivedTag;
    stub.attr = 0x80u;
    stub.ret_type = 0x80000301u;
    stub.body = block_id;
    consumer.methods.push_back(stub);
    ast::Assembly derived;
    derived.name = builder.intern("派生类");
    derived.tag = kDerivedTag;
    derived.base = 0xFFFFFFFFu;
    derived.methods = ast::Range{0, 1};
    consumer.assemblies.push_back(derived);
    ast::Assembly middle;
    middle.name = builder.intern("中间类");
    middle.tag = kMiddleTag;
    middle.base = 0xFFFFFFFFu;
    consumer.assemblies.push_back(middle);

    if (status.ok()) {
        // 0x0C 记录：类区间覆盖消费者声明的派生类/中间类 TAG，导入器
        // 才能按名复用消费者类声明（decl_ranges.classes）。
        model::ModuleInfo info;
        info.modules.present = true;
        info.modules.declared_count = 1;
        model::ModuleRecord record;
        record.marker = 2;
        record.name = "r23base";
        record.path = module_ec;
        record.spaces.push_back(model::ModuleSpace{kDerivedTag, 1});
        record.spaces.push_back(model::ModuleSpace{kMiddleTag, 1});
        info.modules.modules.push_back(std::move(record));
        const model::ModuleInfoScope scope(&info);
        bind::ModuleSpec spec(module_ec);
        spec.name = "r23base";
        auto imported = bind::import_modules(consumer, {spec}, directory);
        if (!imported.ok()) {
            status = fail("r23_reuse_base: import 失败: " +
                          imported.status().to_string());
        } else {
            std::uint32_t base = 0;
            for (const ast::Assembly& assembly : consumer.assemblies) {
                if (assembly.tag == kDerivedTag) base = assembly.base;
            }
            if (base == 0 || base == 0xFFFFFFFFu) {
                status = fail(
                    "r23_reuse_base: 派生类基类未回填（deferred_private 为空"
                    "时仍必须执行基类回填）");
            } else if (base != kMiddleTag) {
                status = fail("r23_reuse_base: 派生类 base=0x" +
                              std::to_string(base) +
                              "，期望消费者中间类 TAG");
            } else {
                std::string base_name;
                bool base_found = false;
                for (const ast::Assembly& assembly : consumer.assemblies) {
                    if (assembly.tag != base) continue;
                    base_found = true;
                    base_name = std::string(
                        ast::string_at(consumer, assembly.name));
                }
                if (!base_found || base_name.find("中间类") ==
                                       std::string::npos) {
                    status = fail(
                        "r23_reuse_base: base=0x" + std::to_string(base) +
                        " 未映射到合并后的中间类（name=\"" + base_name +
                        "\"）");
                }
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// B129：复用消费者类的成员声明（IDE `.e`）可能丢失数组维数/保留模块库序
// 之外的类型码；模块 `.ec` 的成员才是类布局真值。按名命中时必须用模块成员
// 重映射后的 type/dims 覆盖消费者成员（真实样本 m_Arr_CList_java 原本被
// 当成标量文本型，导致模块方法体赋值报 10044 `文本型 数组→文本型`）。
Status test_b129_reuse_class_member_shape() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b129_member_shape: 临时目录失败");
    const std::string project = common::path_join(directory, "b129modsrc");
    const std::string module_ec = common::path_join(directory, "b129cls.ec");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"b129cls\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w13b_write_project(
        project,
        {{"配置.config.json", config},
         {"代码/程序集1.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 程序集1\n"
          ".子程序 _启动子程序, 整数型\n"
          "    返回 (0)\n"},
         {"代码/类A.class.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 类A, 公开, 类A\n"
          ".程序集变量 m_arr, 文本型, , \"2\"\n"
          ".子程序 探针, 整数型, 公开\n"
          "    返回 (0)\n"}});
    if (status.ok()) {
        const CliResult built = run_cli({"t2e", project, module_ec});
        if (built.code != 0) {
            status = fail("b129_member_shape: t2e 失败 code=" +
                          std::to_string(built.code) + " err=" + built.err);
        }
    }

    constexpr std::uint32_t kClassTag = 0x49C6B200u;
    constexpr std::uint32_t kMemberTag = 0x15C6B200u;
    constexpr std::uint32_t kStubTag = 0x04C6B200u;
    ast::Program consumer;
    ast::AstBuilder builder(consumer.arena);
    consumer.libraries.push_back(builder.intern("krnln"));
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    const ast::StmtId block_id = builder.add_stmt(block);
    ast::Method stub;
    stub.name = builder.intern("探针");
    stub.tag = kStubTag;
    stub.owner = kClassTag;
    stub.attr = 0x80u;  // IDE 声明桩 → ide_format
    stub.ret_type = 0x80000301u;
    stub.body = block_id;
    consumer.methods.push_back(stub);
    // 消费者类成员 m_arr 被声明成标量文本型（丢失维数）：模拟 IDE 复用类
    // 成员声明。导入后必须由模块成员的数组形态覆盖。
    ast::VarDecl member;
    member.name = builder.intern("m_arr");
    member.tag = kMemberTag;
    member.type = 0x80000004u;
    member.dims = 0;
    const std::uint32_t member_index =
        static_cast<std::uint32_t>(consumer.vars.size());
    consumer.vars.push_back(member);
    ast::Assembly class_assembly;
    class_assembly.name = builder.intern("类A");
    class_assembly.tag = kClassTag;
    class_assembly.methods = ast::Range{0, 1};
    class_assembly.members = ast::Range{member_index, 1};
    consumer.assemblies.push_back(class_assembly);

    if (status.ok()) {
        model::ModuleInfo info;
        info.modules.present = true;
        info.modules.declared_count = 1;
        model::ModuleRecord record;
        record.marker = 2;
        record.name = "b129cls";
        record.path = module_ec;
        record.spaces.push_back(model::ModuleSpace{kClassTag, 1});
        info.modules.modules.push_back(std::move(record));
        const model::ModuleInfoScope scope(&info);
        bind::ModuleSpec spec(module_ec);
        spec.name = "b129cls";
        auto imported = bind::import_modules(consumer, {spec}, directory);
        if (!imported.ok()) {
            status = fail("b129_member_shape: import 失败: " +
                          imported.status().to_string());
        } else {
            std::uint32_t type = 0;
            std::uint32_t dims = 0;
            bool found = false;
            for (const ast::Assembly& assembly : consumer.assemblies) {
                if (assembly.tag != kClassTag) continue;
                for (std::uint32_t i = 0; i < assembly.members.count; ++i) {
                    const std::size_t index = assembly.members.begin + i;
                    if (index >= consumer.vars.size()) break;
                    const ast::VarDecl& var = consumer.vars[index];
                    if (var.tag != kMemberTag) continue;
                    found = true;
                    type = var.type;
                    dims = var.dims;
                }
            }
            if (!found) {
                status = fail("b129_member_shape: 复用类成员 m_arr 丢失");
            } else if (type != 0x80000004u) {
                status = fail("b129_member_shape: 成员类型被改写 0x" +
                              std::to_string(type));
            } else if (dims == 0) {
                status = fail(
                    "b129_member_shape: 复用类成员未继承模块数组维数"
                    "（m_arr 仍为标量）");
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// W15 同口径回归：IDE 0x0C 消费者的裸 TAG 声明复用必须同时命中**同名**
// 声明。合成模块公开类型/全局/常量/DLL/类，消费者分别声明同 TAG 但不同名
// 的符号：模块侧必须克隆新 TAG（IDE 私有类不进入消费者，方法不得并入），
// 消费者符号原样保留；同名时仍按 TAG 复用。
Status test_w15_bare_tag_name_guard() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w15_bare_tag: 临时目录失败");
    const std::string project = common::path_join(directory, "w15modsrc");
    const std::string module_ec = common::path_join(directory, "w15tag.ec");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"w15tag\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w13b_write_project(
        project,
        {{"配置.config.json", config},
         {"代码/程序集1.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 程序集1\n"
          ".数据类型 模块类型A, 公开\n"
          "    .成员 成员x, 整数型\n"
          ".全局变量 模块全局A, 整数型, 公开\n"
          ".常量 模块常量A, \"7\", 公开\n"
          ".DLL命令 模块DLLA, 整数型, \"user32.dll\", \"MessageBeep\", 公开\n"
          "    .参数 code, 整数型\n"
          ".子程序 模块方法A, 整数型, 公开\n"
          "    .局部变量 v, 模块类型A\n"
          "    v.成员x = 模块全局A + #模块常量A\n"
          "    模块DLLA (v.成员x)\n"
          "    返回 (v.成员x)\n"
          ".子程序 _启动子程序, 整数型\n"
          "    返回 (0)\n"},
         {"代码/类A.class.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 类A, 公开, 类A\n"
          ".子程序 类方法, 整数型, 公开\n"
          "    返回 (1)\n"}});
    if (status.ok()) {
        const CliResult built = run_cli({"ec", project, module_ec});
        if (built.code != 0) {
            status = fail("w15_bare_tag: ec 失败 code=" +
                          std::to_string(built.code) + " err=" + built.err);
        }
    }

    // 先向空消费者导入一次，按映射种类取得模块内部 TAG（非 IDE 通路全部
    // 克隆并登记 old→new），避免测试硬编码合成模块的 TAG 编号。
    std::uint32_t old_type = 0;
    std::uint32_t old_global = 0;
    std::uint32_t old_const = 0;
    std::uint32_t old_dll = 0;
    std::uint32_t old_class = 0;
    if (status.ok()) {
        ast::Program probe;
        ast::AstBuilder probe_builder(probe.arena);
        probe.libraries.push_back(probe_builder.intern("krnln"));
        bind::ModuleSpec spec(module_ec);
        spec.name = "w15tag";
        auto imported = bind::import_modules(probe, {spec}, directory);
        if (!imported.ok()) {
            status = fail("w15_bare_tag: 探测导入失败: " +
                          imported.status().to_string());
        } else {
            for (const bind::ModuleTagMapping& mapping :
                 imported.value().tag_map) {
                const std::uint32_t space = mapping.old_tag >> 24;
                switch (mapping.kind) {
                case ast::RefKind::Type:
                    if (space == 0x41u && old_type == 0) {
                        old_type = mapping.old_tag;
                    } else if (space == 0x49u && old_class == 0) {
                        old_class = mapping.old_tag;
                    }
                    break;
                case ast::RefKind::Variable:
                    if (space == 0x05u && old_global == 0) {
                        old_global = mapping.old_tag;
                    }
                    break;
                case ast::RefKind::Constant:
                    if ((space == 0x18u || space == 0x28u) && old_const == 0) {
                        old_const = mapping.old_tag;
                    }
                    break;
                case ast::RefKind::Dll:
                    if (space == 0x0Au && old_dll == 0) {
                        old_dll = mapping.old_tag;
                    }
                    break;
                default:
                    break;
                }
            }
            if (old_type == 0 || old_global == 0 || old_const == 0 ||
                old_dll == 0 || old_class == 0) {
                status = fail("w15_bare_tag: 未取得模块声明 TAG type=0x" +
                              std::to_string(old_type) + " global=0x" +
                              std::to_string(old_global) + " const=0x" +
                              std::to_string(old_const) + " dll=0x" +
                              std::to_string(old_dll) + " class=0x" +
                              std::to_string(old_class));
            }
        }
    }

    // 构造 IDE 消费者（attr&0x80 声明桩 → ide_format）并导入。
    // same_names=false：消费者声明同 TAG 不同名；true：同名（合法复用）。
    const auto run_case = [&](bool same_names) -> Status {
        ast::Program consumer;
        ast::AstBuilder builder(consumer.arena);
        consumer.libraries.push_back(builder.intern("krnln"));
        ast::Stmt empty;
        empty.kind = ast::StmtKind::Empty;
        const ast::StmtId empty_id = builder.add_stmt(empty);
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        const ast::StmtId block_kids[] = {empty_id};
        block.kids = builder.add_stmt_children(block_kids);
        const ast::StmtId block_id = builder.add_stmt(block);
        ast::Method stub;
        stub.name = builder.intern("消费者声明");
        stub.tag = 0x04C60001u;
        stub.owner = 0x09010001u;
        stub.attr = 0x80u;
        stub.ret_type = 0x80000301u;
        stub.body = block_id;
        consumer.methods.push_back(stub);
        ast::Assembly assembly;
        assembly.name = builder.intern("程序集1");
        assembly.tag = 0x09010001u;
        assembly.methods = ast::Range{0, 1};
        consumer.assemblies.push_back(assembly);
        ast::Assembly class_assembly;
        class_assembly.name =
            builder.intern(same_names ? "类A" : "消费者类");
        class_assembly.tag = old_class;
        consumer.assemblies.push_back(class_assembly);

        ast::VarDecl member;
        member.name = builder.intern("cm");
        member.type = 0x80000301u;
        const std::uint32_t member_index =
            static_cast<std::uint32_t>(consumer.vars.size());
        consumer.vars.push_back(member);
        ast::TypeDecl type;
        type.name =
            builder.intern(same_names ? "模块类型A" : "消费者类型");
        type.tag = old_type;
        type.members = ast::Range{member_index, 1};
        consumer.types.push_back(type);

        ast::VarDecl global;
        global.name =
            builder.intern(same_names ? "模块全局A" : "消费者全局");
        global.tag = old_global;
        global.type = 0x80000301u;
        const std::uint32_t global_index =
            static_cast<std::uint32_t>(consumer.vars.size());
        consumer.vars.push_back(global);
        consumer.globals = ast::Range{global_index, 1};

        ast::ConstDecl constant;
        constant.name =
            builder.intern(same_names ? "模块常量A" : "消费者常量");
        constant.tag = old_const;
        constant.flags = 4u;
        constant.kind = ast::LitKind::Int;
        constant.value = 7;
        consumer.consts.push_back(constant);

        ast::VarDecl dll_param;
        dll_param.name = builder.intern("code");
        dll_param.type = 0x80000301u;
        const std::uint32_t dll_param_index =
            static_cast<std::uint32_t>(consumer.vars.size());
        consumer.vars.push_back(dll_param);
        ast::DllDecl dll;
        dll.name = builder.intern(same_names ? "模块DLLA" : "消费者DLL");
        dll.tag = old_dll;
        dll.flag = 4u;
        dll.ret_type = 0x80000301u;
        dll.dll_name = builder.intern("user32.dll");
        dll.func_name = builder.intern("MessageBeep");
        dll.params = ast::Range{dll_param_index, 1};
        consumer.dlls.push_back(dll);

        bind::ModuleSpec spec(module_ec);
        spec.name = "w15tag";
        auto imported = bind::import_modules(consumer, {spec}, directory);
        if (!imported.ok()) {
            return fail("w15_bare_tag: 导入失败: " +
                        imported.status().to_string());
        }
        const auto type_name = [&](std::uint32_t tag) -> std::string {
            for (const ast::TypeDecl& item : consumer.types) {
                if (item.tag == tag) {
                    return std::string(ast::string_at(consumer, item.name));
                }
            }
            return std::string();
        };
        const auto const_name = [&](std::uint32_t tag) -> std::string {
            for (const ast::ConstDecl& item : consumer.consts) {
                if (item.tag == tag) {
                    return std::string(ast::string_at(consumer, item.name));
                }
            }
            return std::string();
        };
        const auto dll_name = [&](std::uint32_t tag) -> std::string {
            for (const ast::DllDecl& item : consumer.dlls) {
                if (item.tag == tag) {
                    return std::string(ast::string_at(consumer, item.name));
                }
            }
            return std::string();
        };
        const auto global_name = [&](std::uint32_t tag) -> std::string {
            for (const ast::VarDecl& item : consumer.vars) {
                if (item.tag == tag) {
                    return std::string(ast::string_at(consumer, item.name));
                }
            }
            return std::string();
        };
        const auto has_clone = [](const auto& items, std::uint32_t original) {
            for (const auto& item : items) {
                if (item.tag != original) return true;
            }
            return false;
        };
        const auto assembly_name = [&](std::uint32_t tag) -> std::string {
            for (const ast::Assembly& item : consumer.assemblies) {
                if (item.tag == tag) {
                    return std::string(ast::string_at(consumer, item.name));
                }
            }
            return std::string();
        };
        const auto owned_method_count = [&](std::uint32_t owner) {
            std::size_t count = 0;
            for (const ast::Method& item : consumer.methods) {
                if (item.owner == owner) ++count;
            }
            return count;
        };

        if (same_names) {
            // 合法同名导入：仍按裸 TAG 复用，不新增声明。
            if (consumer.types.size() != 1 ||
                type_name(old_type) != "模块类型A") {
                return fail("w15_bare_tag: 同名类型未复用");
            }
            if (consumer.consts.size() != 1 ||
                const_name(old_const) != "模块常量A") {
                return fail("w15_bare_tag: 同名常量未复用");
            }
            if (consumer.dlls.size() != 1 ||
                dll_name(old_dll) != "模块DLLA") {
                return fail("w15_bare_tag: 同名 DLL 未复用");
            }
            if (consumer.globals.count != 1 ||
                global_name(old_global) != "模块全局A") {
                return fail("w15_bare_tag: 同名全局未复用");
            }
            if (assembly_name(old_class) != "类A") {
                return fail("w15_bare_tag: 消费者类声明被改写");
            }
            if (owned_method_count(old_class) == 0) {
                return fail("w15_bare_tag: 同名类方法未复用");
            }
            return {};
        }

        // 不同名：消费者声明保留原名，模块符号克隆到新 TAG。
        if (type_name(old_type) != "消费者类型") {
            return fail("w15_bare_tag: 消费者类型被模块类型吞并");
        }
        if (const_name(old_const) != "消费者常量") {
            return fail("w15_bare_tag: 消费者常量被模块常量吞并");
        }
        if (dll_name(old_dll) != "消费者DLL") {
            return fail("w15_bare_tag: 消费者 DLL 被模块 DLL 吞并");
        }
        if (global_name(old_global) != "消费者全局") {
            return fail("w15_bare_tag: 消费者全局被模块全局吞并");
        }
        if (!has_clone(consumer.types, old_type) ||
            consumer.types.size() < 2) {
            return fail("w15_bare_tag: 模块类型未克隆新 TAG");
        }
        if (!has_clone(consumer.consts, old_const) ||
            consumer.consts.size() < 2) {
            return fail("w15_bare_tag: 模块常量未克隆新 TAG");
        }
        if (!has_clone(consumer.dlls, old_dll) ||
            consumer.dlls.size() < 2) {
            return fail("w15_bare_tag: 模块 DLL 未克隆新 TAG");
        }
        if (consumer.globals.count < 2) {
            return fail("w15_bare_tag: 模块全局未克隆新 TAG");
        }
        bool cloned_global = false;
        for (std::uint32_t i = 0; i < consumer.globals.count; ++i) {
            const std::size_t index = consumer.globals.begin + i;
            if (index < consumer.vars.size() &&
                consumer.vars[index].tag != old_global) {
                cloned_global = true;
            }
        }
        if (!cloned_global) {
            return fail("w15_bare_tag: 模块全局未克隆新 TAG");
        }
        if (assembly_name(old_class) != "消费者类") {
            return fail("w15_bare_tag: 消费者类被模块类吞并");
        }
        if (owned_method_count(old_class) != 0) {
            return fail("w15_bare_tag: 模块类方法被并入消费者类");
        }
        return {};
    };

    if (status.ok()) status = run_case(false);
    if (status.ok()) status = run_case(true);
    remove_directory_tree(directory);
    return status;
}

// W15 同口径（B99 补 0x19）：模块窗口程序集（0x19）的裸 TAG 复用也必须
// 命中**同归一化名**（窗口名允许前导 `_` 差异）。合成 `.ec` 模块只含一个
// 0x19 程序集 + 一个事件方法；消费者为 IDE 0x0C 声明格式（attr 0x80）。
//   同名 / `_` 前缀 → 复用消费者程序集，不新增 0x19；
//   不同名 → 模块程序集克隆到新 0x19 TAG，消费者声明原样保留。
// 覆盖到程序集合并层；0x400 窗口资源/事件重定位不在本用例（见常量解析
// 与窗口导入的其它用例）。
Status test_w15b_window_bare_tag_name_guard() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w15b_window_tag: 临时目录失败");
    const std::string module_ec =
        common::path_join(directory, "w15win.ec");
    constexpr std::uint32_t kWindowAssembly = 0x19010001u;
    constexpr std::uint32_t kWindowObject = 0x52010001u;
    constexpr std::uint32_t kEvent = 0x04010001u;

    // 合成模块 `.ec`：0x19 窗口程序集 + 公开事件方法（空块）。
    {
        ast::Program module;
        ast::AstBuilder builder(module.arena);
        module.libraries.push_back(builder.intern("krnln"));
        ast::Stmt empty;
        empty.kind = ast::StmtKind::Empty;
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        const ast::StmtId kids[] = {builder.add_stmt(empty)};
        block.kids = builder.add_stmt_children(kids);
        ast::Method event;
        event.name = builder.intern("模块窗口事件");
        event.tag = kEvent;
        event.owner = kWindowAssembly;
        event.attr = 8u;
        event.ret_type = 0x80000301u;
        event.body = builder.add_stmt(block);
        event.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
        module.methods.push_back(event);
        ast::Assembly window_assembly;
        window_assembly.name = builder.intern("模块窗口");
        window_assembly.tag = kWindowAssembly;
        window_assembly.attr = kWindowObject;
        window_assembly.methods = ast::Range{0, 1};
        module.assemblies.push_back(window_assembly);

        writer::FromTxtMeta meta;
        meta.program_type = 1000;
        meta.name = "w15win";
        writer::ContainerWriteRequest request;
        request.program = &module;
        request.from_txt = &meta;
        auto written = writer::write_container(request);
        if (!written.ok()) {
            return fail("w15b_window_tag: 写模块 .ec: " +
                        written.status().to_string());
        }
        if (auto status = common::write_all(module_ec, written.value());
            !status.ok()) {
            return status;
        }
    }

    // consumer_window_name:
    //   "模块窗口"   同名 → 复用
    //   "_模块窗口"  归一化同名（前导 `_`）→ 复用
    //   "消费者窗口" 不同名 → 克隆新 0x19 TAG
    const auto run_case = [&](std::string_view consumer_window_name,
                              bool expect_reuse) -> Status {
        ast::Program consumer;
        ast::AstBuilder builder(consumer.arena);
        consumer.libraries.push_back(builder.intern("krnln"));
        ast::Stmt empty;
        empty.kind = ast::StmtKind::Empty;
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        const ast::StmtId kids[] = {builder.add_stmt(empty)};
        block.kids = builder.add_stmt_children(kids);
        ast::Method stub;
        stub.name = builder.intern("消费者声明");
        stub.tag = 0x04C60001u;
        stub.owner = 0x09010001u;
        stub.attr = 0x80u;
        stub.ret_type = 0x80000301u;
        stub.body = builder.add_stmt(block);
        consumer.methods.push_back(stub);
        // 消费者窗口内已有同名的完整实现体：复用路径必须把它映射到模块
        // 事件 TAG（result.tag_map Method 项），克隆/跳过路径不会产生该映射。
        ast::Method consumer_event;
        consumer_event.name = builder.intern("模块窗口事件");
        consumer_event.tag = 0x04C60002u;
        consumer_event.owner = kWindowAssembly;
        consumer_event.ret_type = 0x80000301u;
        consumer_event.body = builder.add_stmt(block);
        consumer.methods.push_back(consumer_event);
        ast::Assembly main_assembly;
        main_assembly.name = builder.intern("程序集1");
        main_assembly.tag = 0x09010001u;
        main_assembly.methods = ast::Range{0, 1};
        consumer.assemblies.push_back(main_assembly);
        ast::Assembly window_assembly;
        window_assembly.name = builder.intern(consumer_window_name);
        window_assembly.tag = kWindowAssembly;
        window_assembly.attr = kWindowObject;
        window_assembly.methods = ast::Range{1, 1};
        consumer.assemblies.push_back(window_assembly);

        model::ModuleInfo info;
        info.modules.present = true;
        info.modules.declared_count = 1;
        model::ModuleRecord record;
        record.marker = 2;
        record.name = "w15win";
        record.path = module_ec;
        record.spaces.push_back(
            model::ModuleSpace{kWindowAssembly, 1});
        info.modules.modules.push_back(std::move(record));
        const model::ModuleInfoScope scope(&info);
        bind::ModuleSpec spec(module_ec);
        spec.name = "w15win";
        auto imported = bind::import_modules(consumer, {spec}, directory);
        if (!imported.ok()) {
            return fail("w15b_window_tag: 导入失败: " +
                        imported.status().to_string());
        }

        std::size_t window_assemblies = 0;
        std::string original_name;
        std::string cloned_name;
        std::uint32_t cloned_tag = 0;
        for (const ast::Assembly& assembly : consumer.assemblies) {
            if ((assembly.tag >> 24) != 0x19u) continue;
            ++window_assemblies;
            const std::string name(ast::string_at(consumer, assembly.name));
            if (assembly.tag == kWindowAssembly) {
                original_name = name;
            } else {
                cloned_tag = assembly.tag;
                cloned_name = name;
            }
        }
        if (original_name != consumer_window_name) {
            return fail("w15b_window_tag: 消费者窗口名被改写 \"" +
                        original_name + "\"");
        }
        std::uint32_t mapped_event = 0;
        for (const bind::ModuleTagMapping& mapping :
             imported.value().tag_map) {
            if (mapping.old_tag == kEvent) {
                mapped_event = mapping.new_tag;
                break;
            }
        }
        if (expect_reuse) {
            if (window_assemblies != 1 || cloned_tag != 0) {
                return fail("w15b_window_tag: 同名窗口程序集未复用（0x19 数=" +
                            std::to_string(window_assemblies) + "）");
            }
            // 复用分支把模块窗口事件映射到消费者同名实现体；若守卫把
            // 同名误判为不同名，会克隆程序集/事件，此映射不存在。
            if (mapped_event != 0x04C60002u) {
                return fail("w15b_window_tag: 同名窗口事件未映射到消费者"
                            "实现体（映射=0x" +
                            std::to_string(mapped_event) + "）");
            }
            return {};
        }
        if (window_assemblies != 2 || cloned_tag == 0) {
            return fail("w15b_window_tag: 不同名窗口程序集未克隆新 TAG");
        }
        if (cloned_name != "模块窗口") {
            return fail("w15b_window_tag: 克隆窗口名=\"" + cloned_name +
                        "\"（期望 模块窗口）");
        }
        if (mapped_event == 0x04C60002u) {
            return fail("w15b_window_tag: 不同名窗口事件误并入消费者实现体");
        }
        return {};
    };

    Status status = run_case("模块窗口", true);
    if (status.ok()) status = run_case("_模块窗口", true);
    if (status.ok()) status = run_case("消费者窗口", false);
    remove_directory_tree(directory);
    return status;
}

constexpr TestCase kW58Tests[] = {
    {"epk_struct_ret_preserved", TestGroup::kCodegen,
     &test_w58_epk_struct_ret_preserved},
    {"epk_struct_ret_compiles", TestGroup::kCodegen,
     &test_w58_epk_struct_ret_compiles},
    {"epk_struct_ret_serialized", TestGroup::kCodegen,
     &test_w58_epk_struct_ret_serialized},
    {"explicit_empty_return_struct_10044", TestGroup::kCodegen,
     &test_w58_explicit_empty_return_struct_10044},
    {"class_ret_declaration_stub_allowed", TestGroup::kCodegen,
     &test_w58_class_ret_declaration_stub_allowed},
    {"epk_dispatch_auto_filter", TestGroup::kCodegen,
     &test_w58_epk_dispatch_auto_filter},
    {"bodyless_module_method_reachable", TestGroup::kCodegen,
     &test_r1210c_bodyless_module_method_reachable},
    {"epk_static_10148", TestGroup::kCodegen, &test_w58_epk_static_10148},
    {"r14_module_diag_file_size", TestGroup::kEmit,
     &test_r14_module_diag_file_size},
    {"r14_module_diag_param_mismatch", TestGroup::kEmit,
     &test_r14_module_diag_param_mismatch},
    {"r23_reuse_consumer_base_backfill", TestGroup::kEmit,
     &test_r23_reuse_consumer_base_backfill},
    {"b129_reuse_class_member_shape", TestGroup::kEmit,
     &test_b129_reuse_class_member_shape},
    {"w15_bare_tag_name_guard", TestGroup::kEmit,
     &test_w15_bare_tag_name_guard},
    // B99：0x19 窗口程序集的裸 TAG 同名守卫（同名/`_` 前缀复用、不同名克隆）。
    {"w15b_window_bare_tag_name_guard", TestGroup::kEmit,
     &test_w15b_window_bare_tag_name_guard},
};

// ---------- W59/C9-3：EPK 派发收敛 + 模式不变性 + 跨库实例安全闸 ----------

std::size_t w59_prune_root_count(const std::string& out) {
    const std::string needle = "exe: prune root:";
    std::size_t count = 0;
    for (std::size_t at = out.find(needle); at != std::string::npos;
         at = out.find(needle, at + needle.size())) {
        ++count;
    }
    return count;
}

std::uint32_t w59_prune_methods(const std::string& out) {
    const std::string needle = "exe: prune=on methods=";
    const std::size_t at = out.find(needle);
    if (at == std::string::npos) return 0xFFFFFFFFu;
    std::size_t pos = at + needle.size();
    std::uint32_t value = 0;
    while (pos < out.size() && out[pos] >= '0' && out[pos] <= '9') {
        value = value * 10u + static_cast<std::uint32_t>(out[pos] - '0');
        ++pos;
    }
    return value;
}

// 与 w58 相同，但模块/消费者支持库可配置（BmpOperate 等第三方库）。
Status w59_build_module(const std::string& directory,
                        const std::string& name,
                        const std::string& libraries_json,
                        const std::string& module_code,
                        std::string* epk_path,
                        std::string* declaration_path) {
    const std::string project = common::path_join(directory, name);
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"" + name + "\",\n"
        "    \"支持库\": [" + libraries_json + "],\n"
        "    \"模块\": []\n"
        "}\n";
    if (auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        !status.ok()) {
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "程序集1.static.e.txt"),
            module_code);
        !status.ok()) {
        return status;
    }
    *epk_path = common::path_join(directory, name + ".epk");
    *declaration_path = common::path_join(directory, name + ".ec");
    const CliResult built = run_cli({"epk", project, *epk_path});
    if (built.code != 0) {
        return fail("w59: epk 失败 code=" + std::to_string(built.code) +
                    " out=" + built.out + " err=" + built.err);
    }
    return {};
}

Status w59_write_consumer(const std::string& project,
                          const std::string& name,
                          const std::string& declaration_path,
                          const std::string& libraries_json,
                          const std::string& code) {
    std::string module_json = declaration_path;
    for (char& ch : module_json) {
        if (ch == '\\') ch = '/';
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 0,\n"
        "    \"名称\": \"" + name + "\",\n"
        "    \"支持库\": [" + libraries_json + "],\n"
        "    \"模块\": [\"" + module_json + "\"]\n"
        "}\n";
    if (auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        !status.ok()) {
        return status;
    }
    return w19_write_file(
        common::path_join(common::path_join(project, "代码"),
                          "程序集1.static.e.txt"),
        code);
}

// 显式 --epk-dispatch 与普通模式自动派发使用同一可达引用过滤：模块有
// 2 个公开方法、消费者只调用 1 个 → 派发键只 2 条（模块 TAG + 声明桩
// TAG），LinkPlan 方法数不得因未引用方法增加（旧实现保留全部声明桩）。
Status test_w59_epk_dispatch_explicit_filtered() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w59_filter: 临时目录失败");
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 好, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        "    返回 (a)\n"
        ".子程序 未用, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        "    返回 (a)\n";
    Status status;
    do {
        std::string epk_path;
        std::string declaration_path;
        if (auto s = w59_build_module(directory, "w59f", "\"krnln\"",
                                      module_code, &epk_path,
                                      &declaration_path);
            !s.ok()) {
            status = s;
            break;
        }
        const std::string project = common::path_join(directory, "conf");
        if (auto s = w59_write_consumer(
                project, "w59fc", declaration_path, "\"krnln\"",
                ".版本 2\n"
                ".支持库 krnln\n"
                ".程序集 程序集1\n"
                ".子程序 _启动子程序, 整数型\n"
                "    标准输出 (, 到文本 (好 (2)))\n"
                "    返回 (0)\n");
            !s.ok()) {
            status = s;
            break;
        }
        // 本用例按 LinkPlan 根数做 A/B；根明细默认静默，显式打开 dump。
        R21ScopedEnv prune_dump("ECXX_PRUNE_DUMP", "1");
        const CliResult auto_built = run_cli(
            {"exe", project, common::path_join(directory, "auto.exe")});
        const CliResult explicit_built = run_cli(
            {"exe", "--epk-dispatch", project,
             common::path_join(directory, "explicit.exe")});
        if (auto_built.code != 0 || explicit_built.code != 0) {
            status = fail(
                "w59_filter: 编译失败 auto=" +
                std::to_string(auto_built.code) + " explicit=" +
                std::to_string(explicit_built.code) + " err=" +
                explicit_built.err);
            break;
        }
        const std::uint32_t auto_methods =
            w59_prune_methods(auto_built.out);
        const std::uint32_t explicit_methods =
            w59_prune_methods(explicit_built.out);
        if (auto_methods == 0xFFFFFFFFu ||
            explicit_methods == 0xFFFFFFFFu) {
            status = fail("w59_filter: 缺少 prune 统计");
            break;
        }
        if (explicit_methods != auto_methods) {
            status = fail("w59_filter: 显式/自动方法数不一致 auto=" +
                          std::to_string(auto_methods) + " explicit=" +
                          std::to_string(explicit_methods));
            break;
        }
        const std::size_t auto_roots = w59_prune_root_count(auto_built.out);
        const std::size_t explicit_roots =
            w59_prune_root_count(explicit_built.out);
        if (auto_roots == 0 || explicit_roots != auto_roots) {
            status = fail("w59_filter: LinkPlan 根数不一致 auto=" +
                          std::to_string(auto_roots) + " explicit=" +
                          std::to_string(explicit_roots));
            break;
        }
        // 未引用的 `未用` 不得进入发射集合：只应有启动 + 被调声明桩。
        if (explicit_methods != 2) {
            status = fail("w59_filter: 未引用声明桩未被过滤 methods=" +
                          std::to_string(explicit_methods));
            break;
        }
        if (explicit_built.out.find("epk-dispatch=on targets=2") ==
            std::string::npos) {
            status = fail("w59_filter: 派发键不是 2: " + explicit_built.out);
            break;
        }
        if (explicit_built.err.find("签名哈希失败") != std::string::npos) {
            status = fail("w59_filter: 未引用方法签名影响整体: " +
                          explicit_built.err);
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 模式不变性：--static / --independent 不自动启用 EPK 派发；三模式下
// LinkPlan 方法数一致、后两者不链接 EPK 运行期桩。
Status test_w59_epk_dispatch_mode_invariance() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w59_mode: 临时目录失败");
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 好, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        "    返回 (a)\n";
    Status status;
    do {
        std::string epk_path;
        std::string declaration_path;
        if (auto s = w59_build_module(directory, "w59m", "\"krnln\"",
                                      module_code, &epk_path,
                                      &declaration_path);
            !s.ok()) {
            status = s;
            break;
        }
        const std::string project = common::path_join(directory, "minv");
        if (auto s = w59_write_consumer(
                project, "w59mv", declaration_path, "\"krnln\"",
                ".版本 2\n"
                ".支持库 krnln\n"
                ".程序集 程序集1\n"
                ".子程序 _启动子程序, 整数型\n"
                "    标准输出 (, 到文本 (好 (2)))\n"
                "    返回 (0)\n");
            !s.ok()) {
            status = s;
            break;
        }
        struct ModeCase {
            const char* label;
            std::vector<std::string> args;
            bool expect_dispatch;
            // 批 82（C82-1）：独立编译已支持 EPK import/help+0x34，与普通
            // 编译一样自动派发；LinkImage 通路不打印 epk_runtime 行。
            bool expect_runtime = true;
        };
        const ModeCase cases[] = {
            // 批 86（C86-1）：默认普通编译也走 LinkImage 原生派发，
            // 不再链接 COFF epk_runtime 桩（与 independent 一致）。
            {"normal", {"exe", project}, true, false},
            {"independent", {"exe", "--independent", project}, true, false},
            {"static", {"exe", "--static", project}, false, true},
        };
        std::uint32_t expected_methods = 0;
        bool have_methods = false;
        for (const ModeCase& test : cases) {
            std::vector<std::string> args = test.args;
            const std::string exe_path = common::path_join(
                directory, std::string(test.label) + ".exe");
            args.push_back(exe_path);
            const CliResult built = run_cli(args);
            if (built.code != 0) {
                status = fail(std::string("w59_mode: ") + test.label +
                              " 编译失败 code=" +
                              std::to_string(built.code) + " err=" +
                              built.err);
                break;
            }
            const bool dispatch =
                built.out.find("epk-dispatch=on") != std::string::npos;
            const bool runtime =
                built.out.find("epk_runtime=") != std::string::npos;
            if (dispatch != test.expect_dispatch ||
                runtime != (test.expect_dispatch && test.expect_runtime)) {
                status = fail(std::string("w59_mode: ") + test.label +
                              " 派发开关不符 dispatch=" +
                              std::to_string(dispatch) + " runtime=" +
                              std::to_string(runtime));
                break;
            }
            const std::uint32_t methods = w59_prune_methods(built.out);
            if (methods == 0xFFFFFFFFu) {
                status = fail(std::string("w59_mode: ") + test.label +
                              " 缺少 prune 统计");
                break;
            }
            if (!have_methods) {
                expected_methods = methods;
                have_methods = true;
            } else if (methods != expected_methods) {
                status = fail(std::string("w59_mode: ") + test.label +
                              " 方法数变化 " +
                              std::to_string(expected_methods) + " → " +
                              std::to_string(methods));
                break;
            }
            if (!common::path_exists(exe_path)) {
                status = fail(std::string("w59_mode: ") + test.label +
                              " 未产出 exe");
                break;
            }
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 跨库实例安全闸：EPK 返回库元素块（位图）时，静态链接 BmpOperate 的
// 消费者赋值/消费该返回值必须编译期拒绝（R9-4 cons_e2 运行期
// 0xC0000374）。语句丢弃路径只 MFree 块，仍可编译。
Status test_w59_epk_lib_element_return_gate() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w59_gate: 临时目录失败");
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 BmpOperate\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 取位图, 位图, 公开\n"
        ".局部变量 b, 位图\n"
        "    返回 (b)\n";
    Status status;
    do {
        std::string epk_path;
        std::string declaration_path;
        if (auto s = w59_build_module(
                directory, "w59g", "\"krnln\", \"BmpOperate\"",
                module_code, &epk_path, &declaration_path);
            !s.ok()) {
            status = s;
            break;
        }
        const std::string project =
            common::path_join(directory, "gcons");
        if (auto s = w59_write_consumer(
                project, "w59gc", declaration_path,
                "\"krnln\", \"BmpOperate\"",
                ".版本 2\n"
                ".支持库 krnln\n"
                ".支持库 BmpOperate\n"
                ".程序集 程序集1\n"
                ".子程序 _启动子程序, 整数型\n"
                ".局部变量 b, 位图\n"
                "    b ＝ 取位图 ()\n"
                "    返回 (0)\n");
            !s.ok()) {
            status = s;
            break;
        }
        const std::string exe_path =
            common::path_join(directory, "gated.exe");
        const CliResult built = run_cli({"exe", project, exe_path});
        if (built.code != 3) {
            status = fail("w59_gate: 未拒绝 code=" +
                          std::to_string(built.code) + " err=" + built.err);
            break;
        }
        if (built.err.find("EPK") == std::string::npos ||
            built.err.find("BmpOperate") == std::string::npos ||
            built.err.find("0xC0000374") == std::string::npos) {
            status = fail("w59_gate: 诊断不明确: " + built.err);
            break;
        }
        if (common::path_exists(exe_path)) {
            status = fail("w59_gate: 拒绝后仍产出 exe");
            break;
        }
        // 语句丢弃：只 MFree 返回块、不调用静态库析构，允许编译。
        const std::string discard_project =
            common::path_join(directory, "gdiscard");
        if (auto s = w59_write_consumer(
                discard_project, "w59gd", declaration_path,
                "\"krnln\", \"BmpOperate\"",
                ".版本 2\n"
                ".支持库 krnln\n"
                ".支持库 BmpOperate\n"
                ".程序集 程序集1\n"
                ".子程序 _启动子程序, 整数型\n"
                "    取位图 ()\n"
                "    返回 (0)\n");
            !s.ok()) {
            status = s;
            break;
        }
        const std::string discard_exe =
            common::path_join(directory, "discard.exe");
        const CliResult discarded =
            run_cli({"exe", discard_project, discard_exe});
        if (discarded.code != 0 ||
            discarded.out.find("epk-dispatch=on") == std::string::npos) {
            status = fail("w59_gate: 语句丢弃路径应可编译 code=" +
                          std::to_string(discarded.code) +
                          " err=" + discarded.err);
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// C10-1/C9-3：结构返回放行后，递归含库元素字段的结构仍必须被跨库实例
// 安全闸拒绝（R9-4 §4.2：块内资源属于 EPK 侧动态库实例）。
Status test_w59_epk_struct_with_element_return_gate() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w59_struct_gate: 临时目录失败");
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 BmpOperate\n"
        ".程序集 程序集1\n"
        ".数据类型 含图, 公开\n"
        ".成员 b, 位图\n"
        ".成员 n, 整数型\n"
        ".子程序 取含图, 含图, 公开\n"
        ".局部变量 s, 含图\n"
        "    返回 (s)\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n";
    Status status;
    do {
        std::string epk_path;
        std::string declaration_path;
        if (auto s = w59_build_module(directory, "w59sg",
                                      "\"krnln\", \"BmpOperate\"",
                                      module_code, &epk_path,
                                      &declaration_path);
            !s.ok()) {
            status = s;
            break;
        }
        const std::string project = common::path_join(directory, "sgcons");
        if (auto s = w59_write_consumer(
                project, "w59sgc", declaration_path,
                "\"krnln\", \"BmpOperate\"",
                ".版本 2\n"
                ".支持库 krnln\n"
                ".支持库 BmpOperate\n"
                ".程序集 程序集1\n"
                ".子程序 _启动子程序, 整数型\n"
                ".局部变量 x, 含图\n"
                "    x ＝ 取含图 ()\n"
                "    返回 (0)\n");
            !s.ok()) {
            status = s;
            break;
        }
        const std::string exe_path = common::path_join(directory, "sg.exe");
        const CliResult built = run_cli({"exe", project, exe_path});
        if (built.code != 3) {
            status = fail("w59_struct_gate: 未拒绝 code=" +
                          std::to_string(built.code) + " err=" + built.err);
            break;
        }
        if (built.err.find("EPK") == std::string::npos ||
            built.err.find("BmpOperate") == std::string::npos ||
            built.err.find("0xC0000374") == std::string::npos) {
            status = fail("w59_struct_gate: 诊断不明确: " + built.err);
            break;
        }
        if (common::path_exists(exe_path)) {
            status = fail("w59_struct_gate: 拒绝后仍产出 exe");
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

constexpr TestCase kW59Tests[] = {
    {"epk_dispatch_explicit_filtered", TestGroup::kCodegen,
     &test_w59_epk_dispatch_explicit_filtered},
    {"epk_dispatch_mode_invariance", TestGroup::kCodegen,
     &test_w59_epk_dispatch_mode_invariance},
    {"epk_lib_element_return_gate", TestGroup::kCodegen,
     &test_w59_epk_lib_element_return_gate},
    {"epk_struct_with_element_return_gate", TestGroup::kCodegen,
     &test_w59_epk_struct_with_element_return_gate},
};

// R13-2 / N4-3 / C91-0(d)：声明 `.ec`（ECL `-p` 声明）不写 0x0B 公开动作。
// ECL 实测同一模块声明 public_actions=0（b90-epk-class-return §2.2/§9）；
// 源容器 0x0B（含 action=1/2）仍由 exported_class_tags 供 LinkPlan 保活，
// 但声明本身不导出 0x49 类程序集，写出悬空公开类会与 ECL 不一致。
Status test_r13_n4_decl_no_actions() {
    std::vector<std::uint8_t> actions;
    const auto add_action = [&actions](std::uint32_t tag,
                                       std::uint32_t action) {
        for (int b = 0; b < 4; ++b) {
            actions.push_back(
                static_cast<std::uint8_t>((tag >> (8 * b)) & 0xFFu));
        }
        for (int b = 0; b < 4; ++b) {
            actions.push_back(
                static_cast<std::uint8_t>((action >> (8 * b)) & 0xFFu));
        }
    };
    add_action(0x49000001u, 1);
    add_action(0x49000002u, 1);
    add_action(0x49000003u, 2);
    add_action(0x49000004u, 2);

    ast::Program source_program;
    writer::FromTxtMeta meta;
    meta.program_type = 1000;
    meta.name = "decl";
    meta.faithful.public_actions = actions;
    writer::ContainerWriteRequest request;
    request.program = &source_program;
    request.from_txt = &meta;
    auto source = writer::write_container(request);
    if (!source.ok()) {
        return fail("r13_n4_decl_no_actions: 源容器: " +
                    source.status().to_string());
    }

    ast::Program declaration_program;
    auto declaration = writer::emit_declaration_ec(
        declaration_program, "decl",
        std::span<const std::uint8_t>(source.value()));
    if (!declaration.ok()) {
        return fail("r13_n4_decl_no_actions: " +
                    declaration.status().to_string());
    }
    container::Container container;
    if (auto status = container.parse_buffer(declaration.take());
        !status.ok()) {
        return fail("r13_n4_decl_no_actions: parse: " + status.to_string());
    }
    const model::ModuleInfo info = model::parse_module_info(container);
    if (!info.public_actions.empty()) {
        return fail("r13_n4_decl_no_actions: public_actions=" +
                    std::to_string(info.public_actions.size()) +
                    "（ECL -p 声明应为 0）");
    }
    return {};
}

// ---------- C25-5：`ecxx ec` 三上限重算 ----------

ast::StmtId c25_block(ast::AstBuilder& builder,
                      const std::vector<ast::StmtId>& kids) {
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    block.kids = builder.add_stmt_children(kids);
    return builder.add_stmt(block);
}

ast::StmtId c25_call_delay(ast::AstBuilder& builder) {
    ast::Expr argument;
    argument.kind = ast::ExprKind::Literal;
    argument.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
    argument.value = 1;
    const ast::ExprId argument_id = builder.add_expr(argument);
    ast::Ref ref;
    ref.tag = 415;  // 延时
    ref.lib = 0;
    ref.kind = ast::RefKind::Core;
    ref.bound = 1;
    ref.name = builder.intern("延时");
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = builder.add_ref(ref);
    call.kids = builder.add_expr_children(
        std::span<const ast::ExprId>(&argument_id, 1));
    return builder.add_stmt(call);
}

ast::StmtId c25_assign_libconst(ast::AstBuilder& builder, std::uint32_t index) {
    ast::Ref ref;
    ref.tag = ((index + 1) << 16) | 1u;
    ref.lib = 0;
    ref.kind = ast::RefKind::LibConst;
    ref.bound = 1;
    ast::Expr literal;
    literal.kind = ast::ExprKind::Literal;
    literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::LibConst);
    literal.u32b = index;
    literal.ref = builder.add_ref(ref);
    ast::Stmt assign;
    assign.kind = ast::StmtKind::Assign;
    assign.expr_b = builder.add_expr(literal);
    return builder.add_stmt(assign);
}

Status test_c25_module_ec_limits_scan() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    ast::VarDecl param;
    param.tag = 0x42000001u;
    param.type = 0x00010030u;  // 对象：低 16 位 48
    param.name = builder.intern("obj");
    program.vars.push_back(param);

    ast::Method method;
    method.tag = 0x41000001u;
    method.name = builder.intern("add");
    method.params = ast::Range{0, 1};
    method.body = c25_block(builder, {c25_call_delay(builder),
                                      c25_assign_libconst(builder, 3)});
    program.methods.push_back(method);

    const codegen::ModuleEcLimitResult result =
        codegen::scan_module_ec_limits(program);
    if (!result.ok()) return fail("c25 limits: " + result.errors.front());
    if (result.libraries.size() != 1) {
        return fail("c25 limits: 库行数=" +
                    std::to_string(result.libraries.size()));
    }
    const codegen::SupportLibraryLimits& limits = result.libraries[0];
    if (limits.command != 416 || limits.object != 48 || limits.constant != 4) {
        return fail("c25 limits: got " + std::to_string(limits.command) + "/" +
                    std::to_string(limits.object) + "/" +
                    std::to_string(limits.constant) + "，期望 416/48/4");
    }
    return {};
}

Status test_c25_module_ec_limits_temp_subprogram() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    ast::VarDecl temp_param;
    temp_param.tag = 0x42000002u;
    temp_param.type = 0x00010030u;  // 临时子程序参数不计对象
    temp_param.name = builder.intern("obj");
    program.vars.push_back(temp_param);

    ast::Method temporary;
    temporary.tag = 0x41000002u;
    temporary.name = builder.intern("_临时子程序");
    temporary.params = ast::Range{0, 1};
    temporary.body = c25_block(builder, {c25_call_delay(builder),
                                         c25_assign_libconst(builder, 3)});
    program.methods.push_back(temporary);

    ast::Method startup;
    startup.tag = 0x41000003u;
    startup.name = builder.intern("_启动子程序");
    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;  // 返回 = 13
    startup.body = c25_block(builder, {builder.add_stmt(ret)});
    program.methods.push_back(startup);

    const codegen::ModuleEcLimitResult result =
        codegen::scan_module_ec_limits(program);
    if (!result.ok()) return fail("c25 temp: " + result.errors.front());
    const codegen::SupportLibraryLimits& limits = result.libraries[0];
    if (limits.command != 14 || limits.object != 0 || limits.constant != 0) {
        return fail("c25 temp: got " + std::to_string(limits.command) + "/" +
                    std::to_string(limits.object) + "/" +
                    std::to_string(limits.constant) + "，期望 14/0/0");
    }
    return {};
}

Status test_c25_module_ec_limits_dependency_max() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    ast::Method method;
    method.tag = 0x41000004u;
    method.name = builder.intern("start");
    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    method.body = c25_block(builder, {builder.add_stmt(ret)});
    program.methods.push_back(method);

    model::ProgramSegment dependency;
    model::SupportLib krnln;
    krnln.short_name = "krnln";
    krnln.guid = "{00000000-0000-0000-0000-000000000000}";
    krnln.command_count_limit = 77;
    krnln.object_ref_limit = 48;
    krnln.constant_ref_limit = 4;
    dependency.support_libs.push_back(krnln);
    model::SupportLib spec;
    spec.short_name = "spec";
    spec.command_count_limit = 9;
    spec.object_ref_limit = 2;
    spec.constant_ref_limit = 1;
    dependency.support_libs.push_back(spec);

    const codegen::ModuleEcLimitResult result =
        codegen::scan_module_ec_limits(
            program, nullptr,
            std::span<const model::ProgramSegment>(&dependency, 1));
    if (!result.ok()) return fail("c25 dep: " + result.errors.front());
    if (result.libraries.size() != 1) {
        return fail("c25 dep: 库行数=" +
                    std::to_string(result.libraries.size()));
    }
    const codegen::SupportLibraryLimits& limits = result.libraries[0];
    if (limits.command != 77 || limits.object != 48 || limits.constant != 4) {
        return fail("c25 dep: got " + std::to_string(limits.command) + "/" +
                    std::to_string(limits.object) + "/" +
                    std::to_string(limits.constant) + "，期望 77/48/4");
    }
    return {};
}

Status test_c25_module_ec_limits_array_object() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    ast::VarDecl local;
    local.tag = 0x42000005u;
    local.type = 0x20010030u;  // 数组位 + 对象(48)
    local.name = builder.intern("objects");
    program.vars.push_back(local);

    ast::Method method;
    method.tag = 0x41000005u;
    method.name = builder.intern("start");
    method.locals = ast::Range{0, 1};
    method.body = c25_block(builder, {});
    program.methods.push_back(method);

    const codegen::ModuleEcLimitResult result =
        codegen::scan_module_ec_limits(program);
    if (!result.ok()) return fail("c25 array: " + result.errors.front());
    if (result.libraries[0].object != 48) {
        return fail("c25 array: object=" +
                    std::to_string(result.libraries[0].object) + "，期望 48");
    }
    return {};
}

// ---------- C26-3：`ecxx ec` 库表 S1/S2 ----------

Status test_c26_module_ec_trim_plan() {
    using codegen::SupportLibraryLimits;
    // 末尾连续全 0 → 删除。
    const SupportLibraryLimits tail[] = {{1, 1, 1}, {0, 0, 0}, {0, 0, 0}};
    const auto tail_plan = codegen::plan_module_ec_trailing_trim(
        std::span<const SupportLibraryLimits>(tail, 3), false);
    if (tail_plan.keep != 1 || tail_plan.zero_tail != 2 ||
        !tail_plan.removed || tail_plan.blocked_by_windows) {
        return fail("c26 trim: keep=" + std::to_string(tail_plan.keep) +
                    " zero_tail=" + std::to_string(tail_plan.zero_tail));
    }
    // 中间全 0 行：不删除、不重映射。
    const SupportLibraryLimits middle[] = {{1, 0, 0}, {0, 0, 0}, {2, 0, 0}};
    const auto middle_plan = codegen::plan_module_ec_trailing_trim(
        std::span<const SupportLibraryLimits>(middle, 3), false);
    if (middle_plan.keep != 3 || middle_plan.zero_tail != 0 ||
        middle_plan.removed) {
        return fail("c26 trim: 中间全 0 行被删/影响行数 keep=" +
                    std::to_string(middle_plan.keep));
    }
    // 有窗口/资源：保留末尾全 0 行并标记告警。
    const SupportLibraryLimits window[] = {{1, 0, 0}, {0, 0, 0}};
    const auto window_plan = codegen::plan_module_ec_trailing_trim(
        std::span<const SupportLibraryLimits>(window, 2), true);
    if (window_plan.keep != 2 || window_plan.zero_tail != 1 ||
        window_plan.removed || !window_plan.blocked_by_windows) {
        return fail("c26 trim: 有窗口时不应删除，keep=" +
                    std::to_string(window_plan.keep));
    }
    return {};
}

Status test_c26_module_ec_library_table_writer() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    for (const char* name : {"krnln", "spec", "eDB"}) {
        program.libraries.push_back(builder.intern(name));
    }
    model::ProgramSegment original;
    const auto add_source = [&original](const char* short_name,
                                        std::uint32_t command,
                                        std::uint16_t object,
                                        std::uint16_t constant) {
        model::SupportLib lib;
        lib.short_name = short_name;
        lib.guid = "{OLD}";
        lib.major = "1";
        lib.minor = "2";
        lib.display_name = "OLD";
        lib.command_count_limit = command;
        lib.object_ref_limit = object;
        lib.constant_ref_limit = constant;
        original.support_libs.push_back(lib);
    };
    add_source("krnln", 1, 1, 1);
    add_source("spec", 0, 0, 0);  // 中间全 0 行：必须保留
    add_source("eDB", 2, 2, 2);
    original.library_tail = {11, 22};

    const auto build_table = [](std::size_t count,
                                std::vector<writer::SupportLibraryDescriptor>& out) {
        out.clear();
        out.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            out[i].short_name = i == 0 ? "krnln" : (i == 1 ? "spec" : "eDB");
            out[i].guid = "{NEW}";
            out[i].major = "5";
            out[i].minor = "7";
            out[i].display_name = "NEW";
            out[i].command_count_limit = static_cast<std::uint32_t>(i + 1);
            out[i].object_ref_limit = 0;
            out[i].constant_ref_limit = 0;
        }
    };
    const auto write_and_parse =
        [&](std::span<const writer::SupportLibraryDescriptor> table,
            model::ProgramSegment& parsed) -> Status {
        writer::ProgramWriteRequest request;
        request.program = &program;
        request.original = &original;
        request.module_ec = true;
        request.module_ec_libraries = table;
        request.module_ec_libraries_override = true;
        auto written = writer::write_program_segment(request);
        if (!written.ok()) return written.status();
        auto model = model::ProgramSegment::parse(written.value());
        if (!model.ok()) return model.status();
        parsed = model.take();
        return {};
    };

    std::vector<writer::SupportLibraryDescriptor> full;
    build_table(3, full);
    model::ProgramSegment kept;
    if (auto status = write_and_parse(
            std::span<const writer::SupportLibraryDescriptor>(full), kept);
        !status.ok()) {
        return fail("c26 table: " + status.to_string());
    }
    if (kept.support_libs.size() != 3) {
        return fail("c26 table: 中间全 0 行被删，行数=" +
                    std::to_string(kept.support_libs.size()));
    }
    for (std::size_t i = 0; i < 3; ++i) {
        const model::SupportLib& row = kept.support_libs[i];
        if (row.guid != "{NEW}" || row.major != "5" || row.minor != "7" ||
            row.display_name != "NEW") {
            return fail("c26 table: 第 " + std::to_string(i) +
                        " 行元数据未刷新（" + row.guid + "/" + row.major +
                        "/" + row.minor + "/" + row.display_name + "）");
        }
        if (row.command_count_limit != i + 1) {
            return fail("c26 table: 第 " + std::to_string(i) + " 行命令上限=" +
                        std::to_string(row.command_count_limit));
        }
    }
    if (kept.library_tail[0] != 11 || kept.library_tail[1] != 22) {
        return fail("c26 table: library_tail 未保留");
    }

    // 末尾全 0 行已按计划裁掉（表 1 行）：行数减少且尾字段保留。
    std::vector<writer::SupportLibraryDescriptor> trimmed;
    build_table(1, trimmed);
    model::ProgramSegment one;
    if (auto status = write_and_parse(
            std::span<const writer::SupportLibraryDescriptor>(trimmed), one);
        !status.ok()) {
        return fail("c26 table trim: " + status.to_string());
    }
    if (one.support_libs.size() != 1 ||
        one.support_libs[0].short_name != "krnln") {
        return fail("c26 table trim: 行数=" +
                    std::to_string(one.support_libs.size()));
    }
    return {};
}

Status test_c26_module_ec_refresh_metadata() {
    auto installed = libmeta::load_library("krnln");
    if (!installed.ok()) return {};  // 64 位/缺库环境：跳过（x86 自测覆盖）
    const libmeta::LibraryInfo& info = *installed.value();

    model::ProgramSegment model;
    model::SupportLib row;
    row.short_name = "krnln";
    row.guid = info.guid;      // GUID 匹配
    row.major = "0";           // 源旧版本 → 刷新为本机版本
    row.minor = "0";
    row.display_name = "WRONGDISPLAY";
    row.command_count_limit = 9;
    model.support_libs.push_back(row);

    const codegen::SupportLibraryLimits limits[] = {{9, 3, 1}};
    auto refreshed = codegen::refresh_module_ec_libraries(
        model,
        std::span<const codegen::SupportLibraryLimits>(limits, 1), "");
    if (!refreshed.ok()) {
        return fail("c26 refresh: " + refreshed.status().to_string());
    }
    const codegen::ModuleEcLibraryRow& out = refreshed.value().front();
    if (out.major != std::to_string(info.major_version) ||
        out.minor != std::to_string(info.minor_version) ||
        out.display_name != info.name || out.guid != info.guid) {
        return fail("c26 refresh: got " + out.major + "." + out.minor + "/" +
                    out.display_name + "，期望 " +
                    std::to_string(info.major_version) + "." +
                    std::to_string(info.minor_version) + "/" + info.name);
    }
    if (out.limits.command != 9 || out.limits.object != 3 ||
        out.limits.constant != 1) {
        return fail("c26 refresh: 三上限未保留");
    }

    // 缺库：必须报错，不得静默保留旧元数据。
    model.support_libs[0].short_name = "ecxx_missing_library_zz";
    model.support_libs[0].guid.clear();
    auto missing = codegen::refresh_module_ec_libraries(
        model,
        std::span<const codegen::SupportLibraryLimits>(limits, 1), "");
    if (missing.ok()) return fail("c26 refresh: 缺库应报错");
    return {};
}

// 黄金样本 Desktop/code/test2/ec.e：元数据刷新 + 末尾零行规则不得改变体积/字段。
Status test_c26_ec_golden_library_table() {
    const std::string desktop = w9_desktop_root();
    if (desktop.empty()) return {};
    const std::string e_path =
        common::path_join(common::path_join(desktop, "test2"), "ec.e");
    if (!common::path_exists(e_path)) return {};  // 外部样本缺失：跳过
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("c26 golden: 临时目录失败");
    const std::string out = common::path_join(directory, "ec_c26.ec");
    Status status;
    do {
        const CliResult built = run_cli({"ec", e_path, out});
        if (built.code != 0) {
            status = fail("c26 golden: ec code=" +
                          std::to_string(built.code) + " err=" + built.err);
            break;
        }
        auto bytes = common::read_all(out);
        if (!bytes.ok()) {
            status = bytes.status();
            break;
        }
        if (bytes.value().size() != 1988) {
            status = fail("c26 golden: 体积=" +
                          std::to_string(bytes.value().size()) + "，期望 1988");
            break;
        }
        container::Container parsed;
        if (auto read = parsed.parse_file(out); !read.ok()) {
            status = read;
            break;
        }
        std::size_t program_index = parsed.segment_count();
        for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
            if (parsed.segments()[i].type_tag ==
                model::kProgramSegmentTypeTag) {
                program_index = i;
                break;
            }
        }
        if (program_index == parsed.segment_count()) {
            status = fail("c26 golden: 缺少 0x300");
            break;
        }
        if (parsed.segments()[program_index].data_length != 1084) {
            status = fail("c26 golden: 0x300 长度=" +
                          std::to_string(
                              parsed.segments()[program_index].data_length) +
                          "，期望 1084");
            break;
        }
        auto program =
            model::ProgramSegment::parse(parsed.data(program_index));
        if (!program.ok()) {
            status = program.status();
            break;
        }
        if (program.value().support_libs.size() != 1) {
            status = fail("c26 golden: 库行数=" +
                          std::to_string(
                              program.value().support_libs.size()));
            break;
        }
        const model::SupportLib& krnln = program.value().support_libs[0];
        if (krnln.short_name != "krnln" ||
            krnln.command_count_limit != 20 ||
            krnln.object_ref_limit != 0 ||
            krnln.constant_ref_limit != 0) {
            status = fail("c26 golden: krnln 三上限=" +
                          std::to_string(krnln.command_count_limit) + "/" +
                          std::to_string(krnln.object_ref_limit) + "/" +
                          std::to_string(krnln.constant_ref_limit) +
                          "，期望 20/0/0");
            break;
        }
        if (krnln.display_name.empty() || krnln.guid.empty()) {
            status = fail("c26 golden: krnln 元数据为空");
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// ---------- C28-3：`ecxx ec` S3-lite 库索引空间 U ----------

model::SupportLib c28_lib(std::string short_name, std::string guid = {},
                          std::uint32_t command = 0,
                          std::uint16_t object = 0,
                          std::uint16_t constant = 0) {
    model::SupportLib library;
    library.short_name = std::move(short_name);
    library.guid = std::move(guid);
    library.command_count_limit = command;
    library.object_ref_limit = object;
    library.constant_ref_limit = constant;
    return library;
}

Status test_c28_module_ec_library_space() {
    // 声明 [krnln,spec] + 模块依赖 [eDB,spec] + [spec,eDB] → U=[krnln,spec,eDB]
    // （spec 命中声明行，不重复追加）。
    std::vector<model::SupportLib> declared;
    declared.push_back(c28_lib("krnln"));
    declared.push_back(c28_lib("spec", "SPECGUID"));
    std::vector<std::vector<model::SupportLib>> tables(2);
    tables[0].push_back(c28_lib("eDB", "EDBGUID"));
    tables[0].push_back(c28_lib("spec", "SPECGUID"));
    tables[1].push_back(c28_lib("spec", "SPECGUID"));
    tables[1].push_back(c28_lib("eDB", "EDBGUID"));
    const auto space = codegen::build_module_ec_library_space(
        declared,
        std::span<const std::vector<model::SupportLib>>(tables));
    if (space.size() != 3) {
        return fail("c28 space: 行数=" + std::to_string(space.size()) +
                    "，期望 3");
    }
    const char* expected[] = {"krnln", "spec", "eDB"};
    for (std::size_t i = 0; i < 3; ++i) {
        if (space[i].short_name != expected[i]) {
            return fail("c28 space: 第 " + std::to_string(i) + " 行=" +
                        space[i].short_name + "，期望 " + expected[i]);
        }
    }
    if (!space[0].declared || !space[1].declared || space[2].declared) {
        return fail("c28 space: declared 标记错误");
    }
    // 依赖顺序决定追加顺序：[spec,eDB] 先于 [eDB,spec] 时 eDB 在 spec 后，
    // 这里用第二组反向表验证“模块内表顺序”。
    std::vector<std::vector<model::SupportLib>> reversed(2);
    reversed[0].push_back(c28_lib("spec", "SPECGUID"));
    reversed[0].push_back(c28_lib("eDB", "EDBGUID"));
    const auto reversed_space = codegen::build_module_ec_library_space(
        declared,
        std::span<const std::vector<model::SupportLib>>(reversed));
    if (reversed_space.size() != 3 ||
        reversed_space[2].short_name != "eDB") {
        return fail("c28 space: 反向依赖表顺序错误");
    }
    return {};
}

Status test_c28_module_ec_space_scan() {
    // U=[krnln,spec,eDB]：类型码 0x00030005 的库号 3 → U 行 2（eDB）；
    // 命令 lib=2 同样落到 eDB；依赖头三上限多来源逐字段 max。
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    ast::Method method;
    method.tag = 0x41000010u;
    method.name = builder.intern("m");
    method.ret_type = 0x00030005u;  // 库号 3 → U 行 2
    ast::Ref call;
    call.kind = ast::RefKind::Lib;
    call.lib = 2;
    call.tag = 41;
    call.bound = 1;
    ast::Stmt stmt;
    stmt.kind = ast::StmtKind::CallStmt;
    stmt.ref = builder.add_ref(call);
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    const ast::StmtId stmt_id = builder.add_stmt(stmt);
    block.kids = builder.add_stmt_children(
        std::span<const ast::StmtId>(&stmt_id, 1));
    method.body = builder.add_stmt(block);
    program.methods.push_back(method);

    model::ProgramSegment first;
    first.support_libs.push_back(c28_lib("krnln", "", 10, 1, 2));
    first.support_libs.push_back(c28_lib("eDB", "EDBGUID", 3, 4, 5));
    model::ProgramSegment second;
    second.support_libs.push_back(c28_lib("krnln", "", 7, 9, 1));
    second.support_libs.push_back(c28_lib("eDB", "EDBGUID", 0, 2, 9));
    const model::ProgramSegment dependencies[] = {first, second};

    const codegen::ModuleEcLibraryIdentity identities[] = {
        {"krnln", ""}, {"spec", "SPECGUID"}, {"eDB", "EDBGUID"}};
    const codegen::ModuleEcLimitResult result =
        codegen::scan_module_ec_limits(
            program, nullptr,
            std::span<const model::ProgramSegment>(dependencies, 2),
            std::span<const codegen::ModuleEcLibraryIdentity>(identities, 3));
    if (!result.ok()) return fail("c28 scan: " + result.errors.front());
    if (result.libraries.size() != 3) {
        return fail("c28 scan: 行数=" +
                    std::to_string(result.libraries.size()) + "，期望 3");
    }
    const codegen::SupportLibraryLimits& eDB = result.libraries[2];
    if (eDB.object != 5) {
        return fail("c28 scan: eDB object=" + std::to_string(eDB.object) +
                    "，期望 5（类型码 0x00030005）");
    }
    if (eDB.command != 42) {
        return fail("c28 scan: eDB command=" + std::to_string(eDB.command) +
                    "，期望 42（lib=2 tag=41 → 41+1）");
    }
    if (eDB.constant != 9) {
        return fail("c28 scan: eDB constant=" + std::to_string(eDB.constant) +
                    "，期望 9（依赖头 max）");
    }
    const codegen::SupportLibraryLimits& krnln = result.libraries[0];
    if (krnln.command != 10 || krnln.object != 9 || krnln.constant != 2) {
        return fail("c28 scan: krnln=" + std::to_string(krnln.command) + "/" +
                    std::to_string(krnln.object) + "/" +
                    std::to_string(krnln.constant) + "，期望 10/9/2");
    }
    if (result.libraries[1].command != 0 ||
        result.libraries[1].object != 0) {
        return fail("c28 scan: spec 不应有引用");
    }
    return {};
}

Status test_c28_module_ec_space_missing_library() {
    auto installed = libmeta::load_library("krnln");
    if (!installed.ok()) return {};  // 64 位/缺库环境：跳过
    std::vector<codegen::ModuleEcLibrarySource> space;
    space.push_back({"krnln", installed.value()->guid, "0", "0", true});
    space.push_back({"ecxx_missing_library_zz", "", "", "", false});
    const codegen::SupportLibraryLimits limits[] = {{1, 0, 0}, {0, 0, 0}};
    auto refreshed = codegen::refresh_module_ec_libraries(
        std::span<const codegen::ModuleEcLibrarySource>(space),
        std::span<const codegen::SupportLibraryLimits>(limits, 2), "");
    if (refreshed.ok()) {
        return fail("c28 missing: 依赖独占库缺库应报错");
    }
    return {};
}

// ---------- C31：S3 最终库表 F + S4-lite（tests/fixtures/r31-s3） ----------

std::string r31_s3_fixture_root() {
    const std::string root = w16_repo_root();
    if (root.empty()) return {};
    return common::path_join(
        root, common::path_join("tests", common::path_join(
                                                "fixtures", "r31-s3")));
}

struct R31RowExpectation {
    std::string short_name;
    std::uint32_t command = 0;
    std::uint16_t object = 0;
    std::uint16_t constant = 0;
};

std::size_t r31_find_segment(const container::Container& container,
                             std::uint32_t type_tag) {
    for (std::size_t i = 0; i < container.segment_count(); ++i) {
        if (container.segments()[i].type_tag == type_tag) return i;
    }
    return container.segment_count();
}

Status r31_parse_program(const std::string& path,
                         model::ProgramSegment& program,
                         model::ResourceSegment* resource = nullptr) {
    container::Container container;
    if (auto status = container.parse_file(path); !status.ok()) {
        return fail("r31 parse: " + status.to_string());
    }
    const std::size_t index =
        r31_find_segment(container, model::kProgramSegmentTypeTag);
    if (index == container.segment_count()) {
        return fail("r31 parse: 缺少 0x300: " + path);
    }
    auto parsed = model::ProgramSegment::parse(container.data(index));
    if (!parsed.ok()) {
        return fail("r31 parse 0x300: " + parsed.status().to_string());
    }
    program = parsed.take();
    if (resource != nullptr) {
        const std::size_t resource_index =
            r31_find_segment(container, model::kResourceSegmentTypeTag);
        if (resource_index != container.segment_count()) {
            auto parsed_resource =
                model::ResourceSegment::parse(container.data(resource_index));
            if (parsed_resource.ok()) *resource = parsed_resource.take();
        }
    }
    return {};
}

Status r31_check_rows(const std::string& path,
                      const std::vector<R31RowExpectation>& expected) {
    model::ProgramSegment program;
    if (auto status = r31_parse_program(path, program); !status.ok()) {
        return status;
    }
    if (program.support_libs.size() != expected.size()) {
        return fail("r31 rows: libs=" +
                    std::to_string(program.support_libs.size()) + "，期望 " +
                    std::to_string(expected.size()) + "（" + path + "）");
    }
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const model::SupportLib& row = program.support_libs[i];
        const R31RowExpectation& want = expected[i];
        if (row.short_name != want.short_name ||
            row.command_count_limit != want.command ||
            row.object_ref_limit != want.object ||
            row.constant_ref_limit != want.constant) {
            return fail("r31 rows[" + std::to_string(i) + "]: " +
                        row.short_name + " " +
                        std::to_string(row.command_count_limit) + "/" +
                        std::to_string(row.object_ref_limit) + "/" +
                        std::to_string(row.constant_ref_limit) + "，期望 " +
                        want.short_name + " " + std::to_string(want.command) +
                        "/" + std::to_string(want.object) + "/" +
                        std::to_string(want.constant));
        }
    }
    return {};
}

Status r31_parse_ast(const std::string& path, ast::Program& program) {
    model::ProgramSegment model;
    model::ResourceSegment resource;
    if (auto status = r31_parse_program(path, model, &resource);
        !status.ok()) {
        return status;
    }
    codec::ParseEOptions options;
    options.fill_names = false;
    options.collect_diagnostics = false;
    auto parsed = codec::parse_e(model, &resource, options);
    if (!parsed.ok()) {
        return fail("r31 ast: " + parsed.status().to_string());
    }
    program = parsed.take();
    return {};
}

bool r31_has_lib_ref(const ast::Program& program, std::uint32_t tag,
                     std::uint16_t lib) {
    for (const ast::Ref& ref : program.arena.refs) {
        if (ref.kind == ast::RefKind::Lib && ref.tag == tag &&
            ref.lib == lib) {
            return true;
        }
    }
    return false;
}

bool r31_has_literal_tag(const ast::Program& program, ast::LitKind kind,
                         std::uint32_t tag) {
    for (const ast::Expr& expr : program.arena.exprs) {
        if (expr.kind != ast::ExprKind::Literal ||
            expr.lit_kind != static_cast<std::uint8_t>(kind)) {
            continue;
        }
        const ast::Ref* ref = ast::ref_at(program, expr.ref);
        if (ref != nullptr && ref->tag == tag) return true;
    }
    return false;
}

std::string r31_out_path(std::string_view name) {
    return common::path_join(temp_directory(), "r31_s3_" + std::string(name) +
                                                  ".ec");
}

Status r31_run_fixture(std::string_view relative, std::string_view out_name,
                       std::string& out_path) {
    const std::string root = r31_s3_fixture_root();
    if (root.empty()) return fail("r31: 找不到 fixture 根");
    const std::string input = common::path_join(root, std::string(relative));
    if (!common::path_exists(input)) {
        return fail("r31: 缺少 fixture " + input);
    }
    out_path = r31_out_path(out_name);
    std::error_code ignored;
    std::filesystem::remove(
        std::filesystem::path(common::utf8_to_wide(out_path).value()),
        ignored);
    const CliResult built = run_cli({"ec", input, out_path});
    if (built.code != 0) {
        return fail("r31 ec rc=" + std::to_string(built.code) + ": " +
                    built.err);
    }
    return {};
}

Status test_c31_s3_t1_hidstub() {
    const std::string root = r31_s3_fixture_root();
    if (root.empty()) return {};
    std::string out;
    if (auto status = r31_run_fixture("c/hid/hid.e", "t1", out);
        !status.ok()) {
        return status;
    }
    const R31RowExpectation rows[] = {
        {"krnln", 14, 0, 0}, {"eDB", 17, 2, 0}, {"spec", 8, 0, 0}};
    if (auto status = r31_check_rows(
            out, std::vector<R31RowExpectation>(std::begin(rows),
                                                std::end(rows)));
        !status.ok()) {
        return status;
    }
    ast::Program ast_program;
    if (auto status = r31_parse_ast(out, ast_program); !status.ok()) {
        return status;
    }
    if (!r31_has_lib_ref(ast_program, 7, 2)) {
        return fail("t1: 缺少 spec 命令 Ref.lib=2（模块方法重映射）");
    }
    return {};
}

Status test_c31_s3_t2_midzstub() {
    const std::string root = r31_s3_fixture_root();
    if (root.empty()) return {};
    std::string out;
    if (auto status = r31_run_fixture("c/midzstub/midzstub.e", "t2", out);
        !status.ok()) {
        return status;
    }
    const R31RowExpectation rows[] = {
        {"krnln", 14, 0, 0}, {"eDB", 0, 2, 0}, {"spec", 8, 0, 0}};
    if (auto status = r31_check_rows(
            out, std::vector<R31RowExpectation>(std::begin(rows),
                                                std::end(rows)));
        !status.ok()) {
        return status;
    }
    model::ProgramSegment program;
    if (auto status = r31_parse_program(out, program); !status.ok()) {
        return status;
    }
    bool found = false;
    for (const model::Method& method : program.methods) {
        if (method.tag != 0x04010002u) continue;
        found = true;
        if (method.return_type != 0x00020002u) {
            return fail("t2: 接口y ret=" + std::to_string(method.return_type) +
                        "，期望 0x00020002（3→2 重映射）");
        }
    }
    if (!found) return fail("t2: 找不到 接口y 方法 TAG 0x04010002");
    return {};
}

Status test_c31_s3_t3_edbx_reverse() {
    const std::string root = r31_s3_fixture_root();
    if (root.empty()) return {};
    std::string out;
    if (auto status = r31_run_fixture("c/eDBx/eDBx.e", "t3", out);
        !status.ok()) {
        return status;
    }
    const R31RowExpectation rows[] = {
        {"krnln", 14, 0, 0}, {"spec", 8, 0, 0}, {"eDB", 17, 2, 0}};
    return r31_check_rows(
        out, std::vector<R31RowExpectation>(std::begin(rows), std::end(rows)));
}

Status test_c31_s3_t4_s4v() {
    const std::string root = r31_s3_fixture_root();
    if (root.empty()) return {};
    std::string out;
    if (auto status = r31_run_fixture("src/s4v", "t4", out); !status.ok()) {
        return status;
    }
    const R31RowExpectation rows[] = {{"krnln", 14, 0, 0},
                                      {"spec", 8, 0, 0}};
    if (auto status = r31_check_rows(
            out, std::vector<R31RowExpectation>(std::begin(rows),
                                                std::end(rows)));
        !status.ok()) {
        return status;
    }
    ast::Program ast_program;
    if (auto status = r31_parse_ast(out, ast_program); !status.ok()) {
        return status;
    }
    if (!r31_has_lib_ref(ast_program, 7, 1)) {
        return fail("t4: 缺少 Lib(spec#7,lib=1)");
    }
    return {};
}

Status test_c31_s3_t5_w_wbs() {
    const std::string root = r31_s3_fixture_root();
    if (root.empty()) return {};
    std::string out;
    if (auto status = r31_run_fixture("c/w_WBS/w_WBS.e", "t5", out);
        !status.ok()) {
        return status;
    }
    const R31RowExpectation rows[] = {{"krnln", 14, 1, 0},
                                      {"eGrid", 0, 1, 0},
                                      {"BmpOperate", 0, 1, 0},
                                      {"spec", 8, 0, 0}};
    return r31_check_rows(
        out, std::vector<R31RowExpectation>(std::begin(rows), std::end(rows)));
}

Status test_c31_s3_t6_winown() {
    const std::string root = r31_s3_fixture_root();
    if (root.empty()) return {};
    std::string out;
    if (auto status = r31_run_fixture("c/winown/winown.e", "t6", out);
        !status.ok()) {
        return status;
    }
    const R31RowExpectation rows[] = {{"krnln", 14, 1, 0},
                                      {"eGrid", 0, 1, 0}};
    return r31_check_rows(
        out, std::vector<R31RowExpectation>(std::begin(rows), std::end(rows)));
}

Status test_c31_s3_t7_missing_module() {
    const std::string root = r31_s3_fixture_root();
    if (root.empty()) return {};
    const std::string input =
        common::path_join(root, "c/t7-missing/missing.e");
    if (!common::path_exists(input)) return fail("t7: 缺少 fixture");
    const std::string out = r31_out_path("t7");
    std::error_code ignored;
    std::filesystem::remove(
        std::filesystem::path(common::utf8_to_wide(out).value()), ignored);
    const CliResult built = run_cli({"ec", input, out});
    if (built.code != 3) {
        return fail("t7: rc=" + std::to_string(built.code) + "，期望 3");
    }
    if (built.err.find("EC_MODULE_MISSING") == std::string::npos) {
        return fail("t7: stderr 缺少 EC_MODULE_MISSING: " + built.err);
    }
    if (common::path_exists(out)) {
        return fail("t7: 失败时不得写 out.ec");
    }
    return {};
}

Status test_c31_s4_lite() {
    const std::string root = r31_s3_fixture_root();
    if (root.empty()) return {};
    // s4o：中间 eGrid 删除，eDB 命令 17/对象 2，Lib(eDB#16,lib=1)。
    {
        std::string out;
        if (auto status = r31_run_fixture("src/s4o", "s4o", out);
            !status.ok()) {
            return status;
        }
        const R31RowExpectation rows[] = {{"krnln", 14, 0, 0},
                                          {"eDB", 17, 2, 0}};
        if (auto status = r31_check_rows(
                out, std::vector<R31RowExpectation>(std::begin(rows),
                                                    std::end(rows)));
            !status.ok()) {
            return status;
        }
        ast::Program ast_program;
        if (auto status = r31_parse_ast(out, ast_program); !status.ok()) {
            return status;
        }
        if (!r31_has_lib_ref(ast_program, 16, 1)) {
            return fail("s4o: 缺少 Lib(eDB#16,lib=1)");
        }
    }
    // s4w2：LibConst tag 低 16 位 3→2。
    {
        std::string out;
        if (auto status = r31_run_fixture("src/s4w2", "s4w2", out);
            !status.ok()) {
            return status;
        }
        const R31RowExpectation rows[] = {{"krnln", 53, 0, 0},
                                          {"const", 0, 0, 5}};
        if (auto status = r31_check_rows(
                out, std::vector<R31RowExpectation>(std::begin(rows),
                                                    std::end(rows)));
            !status.ok()) {
            return status;
        }
        ast::Program ast_program;
        if (auto status = r31_parse_ast(out, ast_program); !status.ok()) {
            return status;
        }
        if (!r31_has_literal_tag(ast_program, ast::LitKind::LibConst,
                                 0x00050002u)) {
            return fail("s4w2: 缺少 LibConst tag=0x00050002");
        }
    }
    // s4x2：TypeEnum tag 高 16 位 3→2，eGrid object=2。
    {
        std::string out;
        if (auto status = r31_run_fixture("src/s4x2", "s4x2", out);
            !status.ok()) {
            return status;
        }
        const R31RowExpectation rows[] = {{"krnln", 53, 0, 0},
                                          {"eGrid", 0, 2, 0}};
        if (auto status = r31_check_rows(
                out, std::vector<R31RowExpectation>(std::begin(rows),
                                                    std::end(rows)));
            !status.ok()) {
            return status;
        }
        ast::Program ast_program;
        if (auto status = r31_parse_ast(out, ast_program); !status.ok()) {
            return status;
        }
        if (!r31_has_literal_tag(ast_program, ast::LitKind::TypeEnum,
                                 0x00020002u)) {
            return fail("s4x2: 缺少 TypeEnum tag=0x00020002");
        }
    }
    return {};
}

// C38-3：`ec-info` 默认只给公开面；`--internal` 才恢复 C38-1 完整视图。
const common::json::Value* c38_field(const common::json::Value& object,
                                     std::string_view key) {
    return object.find(key);
}

std::int64_t c38_int(const common::json::Value& object, std::string_view key,
                     std::int64_t fallback = -1) {
    const common::json::Value* value = c38_field(object, key);
    return value == nullptr ? fallback : value->as_int64(fallback);
}

std::string c38_str(const common::json::Value& object, std::string_view key) {
    const common::json::Value* value = c38_field(object, key);
    return value == nullptr ? std::string() : value->as_string();
}

bool c38_has(const common::json::Value& object, std::string_view key) {
    return object.find(key) != nullptr;
}

Status c38_parse_json(const CliResult& result, common::json::Value& root,
                      std::string_view label) {
    auto parsed = common::json::parse(result.out);
    if (!parsed.ok()) {
        return fail(std::string(label) + ": JSON 解析失败: " +
                    parsed.status().to_string());
    }
    root = parsed.take();
    return {};
}

bool c38_array_has_name(const common::json::Value* array,
                        std::string_view name) {
    if (array == nullptr || !array->is_array()) return false;
    for (const common::json::Value& item : array->items()) {
        if (c38_str(item, "name") == name) return true;
    }
    return false;
}

// C38-1：`ec-info --internal` 的 JSON/摘要与错误码。
Status test_c38_ec_info_fixture() {
    const std::string path = common::path_join(
        w13b_repo_root(), "tests/fixtures/r19-tag-collision/coll_const.ec");
    if (!common::path_exists(path)) {
        return fail("c38_ec_info: 缺少 " + path);
    }
    const CliResult json =
        run_cli({"ec-info", path, "--json", "--verbose", "--internal"});
    if (json.code != 0) {
        return fail("c38_ec_info: --json rc=" + std::to_string(json.code) +
                    " err=" + json.err);
    }
    // stdout 必须整体可被 JSON.parse（无额外文本）。
    auto parsed = common::json::parse(json.out);
    if (!parsed.ok()) {
        return fail("c38_ec_info: JSON 解析失败: " +
                    parsed.status().to_string());
    }
    const common::json::Value& root = parsed.value();
    auto field_int = [](const common::json::Value& object,
                        std::string_view key) {
        const auto* value = object.find(key);
        return value == nullptr ? std::int64_t{-1}
                                : value->as_int64(-1);
    };
    auto field_str = [](const common::json::Value& object,
                        std::string_view key) {
        const auto* value = object.find(key);
        return value == nullptr ? std::string() : value->as_string();
    };

    if (field_str(root, "schema") != "ecxx-ec-info/1" ||
        field_str(root, "command") != "ec-info" ||
        field_str(root, "visibility") != "internal") {
        return fail("c38_ec_info: schema/command/visibility 不符");
    }
    const auto* ok = root.find("ok");
    if (ok == nullptr || !ok->as_bool(false)) {
        return fail("c38_ec_info: ok 不是 true");
    }
    const auto* file = root.find("file");
    if (file == nullptr || field_int(*file, "bytes") <= 0 ||
        field_int(*file, "program_type") != 1000) {
        return fail("c38_ec_info: file 字段不符");
    }

    const auto* libraries = root.find("libraries");
    if (libraries == nullptr || !libraries->is_array() ||
        libraries->items().empty()) {
        return fail("c38_ec_info: libraries 为空");
    }
    const common::json::Value& library = libraries->items().front();
    if (field_str(library, "short_name") != "krnln" ||
        field_int(library, "command_limit") != 578 ||
        field_str(library, "guid") !=
            "d09f2340818511d396f6aaf844c7e325") {
        return fail("c38_ec_info: libraries[0] 字段不符");
    }

    const auto* methods = root.find("methods");
    if (methods == nullptr || !methods->is_array() ||
        methods->items().size() != 1) {
        return fail("c38_ec_info: methods 数量不符");
    }
    const common::json::Value& method = methods->items().front();
    if (field_int(method, "tag") != 0x04010001ll ||
        field_int(method, "owner") != 0x09010001ll ||
        field_int(method, "param_count") != 0 ||
        field_int(method, "local_count") != 0) {
        return fail("c38_ec_info: method 字段不符");
    }
    const auto* sections = method.find("section_lengths");
    if (sections == nullptr || !sections->is_array() ||
        sections->items().size() != 6 ||
        sections->items()[4].as_int64(-1) != 4 ||
        sections->items()[5].as_int64(-1) != 53) {
        return fail("c38_ec_info: section_lengths 不符");
    }

    const auto* constants = root.find("constants");
    if (constants == nullptr || !constants->is_array() ||
        constants->items().size() != 1) {
        return fail("c38_ec_info: constants 数量不符");
    }
    const common::json::Value& constant = constants->items().front();
    if (field_int(constant, "tag") != 0x18010001ll ||
        field_str(constant, "name") != "模块常量" ||
        field_str(constant, "kind") != "number") {
        return fail("c38_ec_info: constant 字段不符");
    }

    const CliResult summary = run_cli({"ec-info", path, "--internal"});
    if (summary.code != 0 ||
        summary.out.find("visibility=internal") == std::string::npos ||
        summary.out.find("libraries=1") == std::string::npos ||
        summary.out.find("methods=1") == std::string::npos ||
        summary.out.find("constants=1") == std::string::npos) {
        return fail("c38_ec_info: 摘要输出不符: " + summary.out);
    }

    // 默认公开面：coll_const.ec 的 attr=0 方法不公开，只剩公开常量。
    const CliResult public_json = run_cli({"ec-info", path, "--all", "--json"});
    if (public_json.code != 0) {
        return fail("c38_ec_info: 公开视图 rc=" +
                    std::to_string(public_json.code));
    }
    common::json::Value public_root;
    if (auto status = c38_parse_json(public_json, public_root, "c38_ec_info");
        !status.ok()) {
        return status;
    }
    if (c38_str(public_root, "visibility") != "public" ||
        c38_has(public_root, "libraries") || c38_has(public_root, "modules") ||
        c38_has(public_root, "public_actions") ||
        c38_has(public_root, "assemblies")) {
        return fail("c38_ec_info: 公开视图泄漏内部键");
    }
    const common::json::Value* public_methods = c38_field(public_root, "methods");
    const common::json::Value* public_constants =
        c38_field(public_root, "constants");
    const common::json::Value* public_windows = c38_field(public_root, "windows");
    if (public_methods == nullptr || !public_methods->is_array() ||
        !public_methods->items().empty() || public_constants == nullptr ||
        !public_constants->is_array() ||
        public_constants->items().size() != 1 ||
        !c38_array_has_name(public_constants, "模块常量") ||
        public_windows == nullptr || !public_windows->is_object() ||
        c38_field(*public_windows, "exposed") == nullptr ||
        c38_field(*public_windows, "exposed")->as_bool(true)) {
        return fail("c38_ec_info: 公开面字段不符");
    }
    return {};
}

// 外部样本 `test2/ec.ec`（黄金 bytes=1988）；不存在时 SKIP。
// 公开面必须只剩平坦方法 add，私有类里的 `方法1` 不出现。
Status test_c38_ec_info_test2() {
    const std::string path = common::path_join(
        common::path_join(w9_desktop_root(), "test2"), "ec.ec");
    if (!common::path_exists(path)) return {};
    const CliResult json = run_cli({"ec-info", path, "--all", "--json"});
    if (json.code != 0) {
        return fail("c38_ec_info_test2: rc=" + std::to_string(json.code) +
                    " err=" + json.err);
    }
    common::json::Value root;
    if (auto status = c38_parse_json(json, root, "c38_ec_info_test2");
        !status.ok()) {
        return status;
    }
    const auto* file = c38_field(root, "file");
    if (file == nullptr || c38_int(*file, "bytes") != 1988) {
        return fail("c38_ec_info_test2: bytes != 1988");
    }
    if (c38_str(root, "visibility") != "public" ||
        c38_has(root, "libraries") || c38_has(root, "assemblies")) {
        return fail("c38_ec_info_test2: 公开视图不符");
    }
    const auto* methods = c38_field(root, "methods");
    const auto* classes = c38_field(root, "classes");
    if (methods == nullptr || !methods->is_array() ||
        methods->items().size() != 1 ||
        c38_str(methods->items().front(), "name") != "add" ||
        classes == nullptr || !classes->is_array() ||
        !classes->items().empty()) {
        return fail("c38_ec_info_test2: 公开面应只含 add");
    }
    if (json.out.find("方法1") != std::string::npos) {
        return fail("c38_ec_info_test2: 私有类方法泄漏");
    }

    // --internal 恢复 C38-1 完整视图：6 个方法、2 个程序集、支持库。
    const CliResult internal = run_cli({"ec-info", path, "--json", "--internal"});
    if (internal.code != 0) {
        return fail("c38_ec_info_test2: --internal rc=" +
                    std::to_string(internal.code));
    }
    common::json::Value internal_root;
    if (auto status =
            c38_parse_json(internal, internal_root, "c38_ec_info_test2 internal");
        !status.ok()) {
        return status;
    }
    const auto* internal_methods = c38_field(internal_root, "methods");
    const auto* internal_libraries = c38_field(internal_root, "libraries");
    if (c38_str(internal_root, "visibility") != "internal" ||
        internal_methods == nullptr || !internal_methods->is_array() ||
        internal_methods->items().size() != 6 || internal_libraries == nullptr ||
        !internal_libraries->is_array() ||
        internal_libraries->items().empty()) {
        return fail("c38_ec_info_test2: --internal 完整视图不符");
    }
    return {};
}

// 真实标志：平坦公开方法、公开类型/常量；隐藏 attr=0 方法。
Status test_c38_public_kinds() {
    const std::string fixture_root =
        common::path_join(w13b_repo_root(), "tests/fixtures/r19-tag-collision");
    const std::string method_path =
        common::path_join(fixture_root, "coll_method_tags.ec");
    const std::string type_path = common::path_join(fixture_root, "coll_type.ec");
    const std::string const_path =
        common::path_join(fixture_root, "coll_const.ec");
    const std::string dll_path = common::path_join(fixture_root, "coll_dll.ec");
    if (!common::path_exists(method_path) || !common::path_exists(type_path) ||
        !common::path_exists(const_path) || !common::path_exists(dll_path)) {
        return fail("c38_public_kinds: 缺少 r19 fixture");
    }

    common::json::Value method_root;
    const CliResult method_json = run_cli({"ec-info", method_path, "--all", "--json"});
    if (method_json.code != 0) {
        return fail("c38_public_kinds: method rc=" +
                    std::to_string(method_json.code));
    }
    if (auto status =
            c38_parse_json(method_json, method_root, "c38_public_kinds method");
        !status.ok()) {
        return status;
    }
    const auto* methods = c38_field(method_root, "methods");
    if (c38_str(method_root, "visibility") != "public" || methods == nullptr ||
        !methods->is_array() || methods->items().size() != 1 ||
        c38_str(methods->items().front(), "name") != "另一个" ||
        c38_int(methods->items().front(), "attr") != 0x8) {
        return fail("c38_public_kinds: 平坦公开方法不符");
    }

    common::json::Value type_root;
    const CliResult type_json = run_cli({"ec-info", type_path, "--all", "--json"});
    if (type_json.code != 0) {
        return fail("c38_public_kinds: type rc=" +
                    std::to_string(type_json.code));
    }
    if (auto status =
            c38_parse_json(type_json, type_root, "c38_public_kinds type");
        !status.ok()) {
        return status;
    }
    const auto* types = c38_field(type_root, "types");
    if (types == nullptr || !types->is_array() || types->items().size() != 1 ||
        c38_str(types->items().front(), "name") != "模块类型") {
        return fail("c38_public_kinds: 公开类型不符");
    }
    const auto* members = c38_field(types->items().front(), "members");
    if (members == nullptr || !members->is_array() ||
        members->items().size() != 2) {
        return fail("c38_public_kinds: 类型成员签名不符");
    }

    // coll_dll.ec 的 DLL flag=0：公开视图 dlls 为空。
    common::json::Value dll_root;
    const CliResult dll_json = run_cli({"ec-info", dll_path, "--all", "--json"});
    if (dll_json.code != 0) {
        return fail("c38_public_kinds: dll rc=" +
                    std::to_string(dll_json.code));
    }
    if (auto status =
            c38_parse_json(dll_json, dll_root, "c38_public_kinds dll");
        !status.ok()) {
        return status;
    }
    const auto* dlls = c38_field(dll_root, "dlls");
    if (dlls == nullptr || !dlls->is_array() || !dlls->items().empty()) {
        return fail("c38_public_kinds: 私有 DLL 泄漏");
    }
    return {};
}

// 模块工程（t2e 文本）→ `.ec` → 公开面：类/平坦/常量/全局/DLL/类型。
Status test_c38_public_module_project() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("c38_public_project: 临时目录失败");
    const std::string project = common::path_join(directory, "pubproj");
    const std::string e_path = common::path_join(directory, "pubproj.e");
    const std::string ec_path = common::path_join(directory, "pubproj.ec");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"pubproj\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string main_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 公开子程序, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        "    返回 (a)\n"
        ".子程序 私有子程序, 整数型\n"
        "    返回 (2)\n";
    const std::string private_class =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 私类\n"
        ".子程序 私类公开法, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        "    返回 (a)\n";
    const std::string counter_class =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 计数器, 公开\n"
        ".子程序 加, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        "    返回 (a)\n"
        ".子程序 私, 整数型\n"
        "    返回 (1)\n";
    const std::string dll_text =
        ".版本 2\n\n"
        ".DLL命令 API_PUB, 整数型, \"kernel32\", \"GetTickCount\", 公开\n"
        ".DLL命令 API_PRIV, 整数型, \"kernel32\", \"GetTickCount\"\n";
    const std::string globals_text =
        ".版本 2\n\n"
        ".全局变量 g_pub, 整数型, 公开\n"
        ".全局变量 g_priv, 整数型\n";
    const std::string constants_text =
        ".版本 2\n\n"
        ".常量 K_PUB, 42, 公开\n"
        ".常量 K_PRIV, 7\n";
    const std::string types_text =
        ".版本 2\n\n"
        ".数据类型 T_PUB, 公开\n"
        ".成员 a, 整数型\n"
        ".数据类型 T_PRIV\n"
        ".成员 b, 整数型\n";
    Status status = w13b_write_project(
        project,
        {{"配置.config.json", config},
         {"代码/main.static.e.txt", main_code},
         {"代码/类/私类.class.e.txt", private_class},
         {"代码/类/计数器.class.e.txt", counter_class},
         {"DLL.e.txt", dll_text},
         {"全局变量.e.txt", globals_text},
         {"常量.e.txt", constants_text},
         {"自定义类型.e.txt", types_text}});
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const CliResult t2e = run_cli({"t2e", project, e_path});
    if (t2e.code != 0 || !common::path_exists(e_path)) {
        remove_directory_tree(directory);
        return fail("c38_public_project: t2e rc=" + std::to_string(t2e.code) +
                    " " + t2e.err);
    }
    const CliResult ec = run_cli({"ec", e_path, ec_path});
    if (ec.code != 0 || !common::path_exists(ec_path)) {
        remove_directory_tree(directory);
        return fail("c38_public_project: ec rc=" + std::to_string(ec.code) +
                    " " + ec.err);
    }

    common::json::Value root;
    const CliResult info = run_cli({"ec-info", ec_path, "--all", "--json"});
    status = [&]() -> Status {
        if (info.code != 0) {
            return fail("c38_public_project: ec-info rc=" +
                        std::to_string(info.code) + " " + info.err);
        }
        return c38_parse_json(info, root, "c38_public_project");
    }();
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }

    const auto* classes = c38_field(root, "classes");
    const auto* methods = c38_field(root, "methods");
    const auto* constants = c38_field(root, "constants");
    const auto* globals = c38_field(root, "globals");
    const auto* dlls = c38_field(root, "dlls");
    const auto* types = c38_field(root, "types");
    const auto* resources = c38_field(root, "resources");
    const auto* windows = c38_field(root, "windows");
    const bool shape_ok =
        c38_str(root, "visibility") == "public" &&
        !c38_has(root, "libraries") && !c38_has(root, "assemblies") &&
        !c38_has(root, "modules") && !c38_has(root, "public_actions") &&
        classes != nullptr && classes->is_array() &&
        classes->items().size() == 1 &&
        c38_str(classes->items().front(), "name") == "计数器" &&
        methods != nullptr && methods->is_array() &&
        methods->items().size() == 1 &&
        c38_str(methods->items().front(), "name") == "公开子程序" &&
        constants != nullptr && constants->items().size() == 1 &&
        c38_array_has_name(constants, "K_PUB") &&
        globals != nullptr && globals->items().size() == 1 &&
        c38_array_has_name(globals, "g_pub") && dlls != nullptr &&
        dlls->items().size() == 1 && c38_array_has_name(dlls, "API_PUB") &&
        types != nullptr && types->items().size() == 1 &&
        c38_array_has_name(types, "T_PUB") && resources != nullptr &&
        resources->items().empty() && windows != nullptr &&
        c38_field(*windows, "exposed") != nullptr &&
        !c38_field(*windows, "exposed")->as_bool(true);
    if (!shape_ok) {
        remove_directory_tree(directory);
        return fail("c38_public_project: 公开面字段不符");
    }
    const auto* class_methods = c38_field(classes->items().front(), "methods");
    if (class_methods == nullptr || class_methods->items().size() != 1 ||
        c38_str(class_methods->items().front(), "name") != "加") {
        remove_directory_tree(directory);
        return fail("c38_public_project: 计数器.加 不符");
    }
    const char* hidden[] = {"私类公开法", "私有子程序", "K_PRIV",
                            "API_PRIV",   "g_priv",     "T_PRIV"};
    for (const char* name : hidden) {
        if (info.out.find(name) != std::string::npos) {
            remove_directory_tree(directory);
            return fail(std::string("c38_public_project: 私有符号泄漏: ") +
                        name);
        }
    }
    const auto* class_method_names = class_methods;
    if (c38_array_has_name(class_method_names, "私")) {
        remove_directory_tree(directory);
        return fail("c38_public_project: 私有类方法泄漏");
    }
    remove_directory_tree(directory);
    return {};
}

// r17/minmod：t2e → `.ec`，公开面只有平坦方法“加法”（2 参数）。
Status test_c38_public_minmod() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("c38_public_minmod: 临时目录失败");
    const std::string fixture = w13b_absolute(common::path_join(
        w13b_repo_root(), "tests/fixtures/r17/minmod"));
    if (!common::path_exists(fixture)) {
        remove_directory_tree(directory);
        return fail("c38_public_minmod: 缺少 minmod fixture");
    }
    const std::string e_path = common::path_join(directory, "minmod.e");
    const std::string ec_path = common::path_join(directory, "minmod.ec");
    const CliResult t2e = run_cli({"t2e", fixture, e_path});
    if (t2e.code != 0 || !common::path_exists(e_path)) {
        remove_directory_tree(directory);
        return fail("c38_public_minmod: t2e rc=" + std::to_string(t2e.code) +
                    " " + t2e.err);
    }
    const CliResult ec = run_cli({"ec", e_path, ec_path});
    if (ec.code != 0 || !common::path_exists(ec_path)) {
        remove_directory_tree(directory);
        return fail("c38_public_minmod: ec rc=" + std::to_string(ec.code) +
                    " " + ec.err);
    }
    common::json::Value root;
    const CliResult info = run_cli({"ec-info", ec_path, "--all", "--json"});
    Status status = info.code == 0
                        ? c38_parse_json(info, root, "c38_public_minmod")
                        : fail("c38_public_minmod: ec-info rc=" +
                               std::to_string(info.code));
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const auto* methods = c38_field(root, "methods");
    const auto* classes = c38_field(root, "classes");
    if (methods == nullptr || !methods->is_array() ||
        methods->items().size() != 1 ||
        c38_str(methods->items().front(), "name") != "加法" ||
        classes == nullptr || !classes->items().empty()) {
        remove_directory_tree(directory);
        return fail("c38_public_minmod: 公开面不符");
    }
    const auto* params = c38_field(methods->items().front(), "params");
    if (params == nullptr || !params->is_array() ||
        params->items().size() != 2) {
        remove_directory_tree(directory);
        return fail("c38_public_minmod: 参数签名不符");
    }
    remove_directory_tree(directory);
    return {};
}

// 外部 edge.ec：18 公开类；唯一类方法 110（92 自身 + 18 继承）；平坦 13。
Status test_c38_public_edge() {
    const std::string path = common::path_join(
        common::path_join(w9_desktop_root(), "test2"), "edge.ec");
    if (!common::path_exists(path)) return {};
    common::json::Value root;
    const CliResult info = run_cli({"ec-info", path, "--all", "--json"});
    if (info.code != 0) {
        return fail("c38_public_edge: rc=" + std::to_string(info.code) +
                    " err=" + info.err);
    }
    if (auto status = c38_parse_json(info, root, "c38_public_edge");
        !status.ok()) {
        return status;
    }
    const auto* classes = c38_field(root, "classes");
    const auto* methods = c38_field(root, "methods");
    const auto* constants = c38_field(root, "constants");
    const auto* resources = c38_field(root, "resources");
    const auto* windows = c38_field(root, "windows");
    if (c38_str(root, "visibility") != "public" || classes == nullptr ||
        classes->items().size() != 18 || methods == nullptr ||
        methods->items().size() != 13 || constants == nullptr ||
        !constants->items().empty() || resources == nullptr ||
        !resources->items().empty() || windows == nullptr ||
        c38_field(*windows, "exposed") == nullptr ||
        c38_field(*windows, "exposed")->as_bool(true) ||
        c38_has(root, "libraries") || c38_has(root, "modules")) {
        return fail("c38_public_edge: 顶层公开面不符");
    }
    std::set<std::uint32_t> class_method_tags;
    std::set<std::uint32_t> inherited_tags;
    for (const common::json::Value& cls : classes->items()) {
        const auto* class_methods = c38_field(cls, "methods");
        if (class_methods == nullptr) continue;
        for (const common::json::Value& method : class_methods->items()) {
            const auto tag =
                static_cast<std::uint32_t>(c38_int(method, "tag", 0));
            class_method_tags.insert(tag);
            const auto* inherited = c38_field(method, "inherited");
            if (inherited != nullptr && inherited->as_bool(false)) {
                inherited_tags.insert(tag);
            }
        }
    }
    if (class_method_tags.size() != 110 || inherited_tags.size() != 18) {
        return fail("c38_public_edge: 类方法/继承计数=" +
                    std::to_string(class_method_tags.size()) + "/" +
                    std::to_string(inherited_tags.size()));
    }

    common::json::Value internal_root;
    const CliResult internal = run_cli({"ec-info", path, "--json", "--internal"});
    if (internal.code != 0) {
        return fail("c38_public_edge: --internal rc=" +
                    std::to_string(internal.code));
    }
    if (auto status =
            c38_parse_json(internal, internal_root, "c38_public_edge internal");
        !status.ok()) {
        return status;
    }
    const auto* internal_methods = c38_field(internal_root, "methods");
    const auto* internal_assemblies = c38_field(internal_root, "assemblies");
    const auto* public_actions = c38_field(internal_root, "public_actions");
    if (c38_str(internal_root, "visibility") != "internal" ||
        internal_methods == nullptr ||
        internal_methods->items().size() != 250 ||
        internal_assemblies == nullptr ||
        internal_assemblies->items().size() != 31 ||
        public_actions == nullptr || c38_int(*public_actions, "count") != 18) {
        return fail("c38_public_edge: --internal 完整视图不符");
    }
    return {};
}

// 窗口私有：模块 .ec/.e 的 windows 命令 rc=3、info 不打印窗口数。
Status test_c38_window_privacy() {
    const std::string repo = w13b_repo_root();
    const std::string depwin =
        common::path_join(repo, "tests/fixtures/r31-s3/p/depwin/depwin.ec");
    const std::string winown =
        common::path_join(repo, "tests/fixtures/r31-s3/c/winown/winown.e");
    if (!common::path_exists(depwin) || !common::path_exists(winown)) {
        return fail("c38_window_privacy: 缺少 r31-s3 窗口 fixture");
    }

    const CliResult depwin_windows = run_cli({"windows", depwin});
    if (depwin_windows.code != 3 ||
        depwin_windows.err.find("EC 模块不公开窗口资源") ==
            std::string::npos) {
        return fail("c38_window_privacy: depwin windows 未拒绝");
    }
    const CliResult depwin_info = run_cli({"info", depwin});
    if (depwin_info.code != 0 ||
        depwin_info.out.find("windows=private") == std::string::npos ||
        depwin_info.out.find("windows=1") != std::string::npos) {
        return fail("c38_window_privacy: depwin info 泄漏窗口数: " +
                    depwin_info.out);
    }

    const CliResult winown_windows = run_cli({"windows", winown});
    if (winown_windows.code != 3 ||
        winown_windows.err.find("EC 模块不公开窗口资源") ==
            std::string::npos) {
        return fail("c38_window_privacy: 模块 .e windows 未拒绝");
    }
    const CliResult winown_info = run_cli({"info", winown});
    if (winown_info.code != 0 ||
        winown_info.out.find("windows=private") == std::string::npos ||
        winown_info.out.find("windows=1") != std::string::npos) {
        return fail("c38_window_privacy: 模块 .e info 泄漏窗口数");
    }
    common::json::Value winown_json;
    const CliResult winown_info_json =
        run_cli({"ec-info", winown, "--all", "--json"});
    if (winown_info_json.code != 0) {
        return fail("c38_window_privacy: 模块 .e ec-info rc=" +
                    std::to_string(winown_info_json.code));
    }
    if (auto status =
            c38_parse_json(winown_info_json, winown_json, "c38_window_privacy");
        !status.ok()) {
        return status;
    }
    const auto* windows = c38_field(winown_json, "windows");
    if (windows == nullptr || c38_has(*windows, "windows") ||
        c38_field(*windows, "exposed") == nullptr ||
        c38_field(*windows, "exposed")->as_bool(true)) {
        return fail("c38_window_privacy: 模块 .e ec-info 泄漏窗口计数");
    }

    // 消费者 `.e` 仍显示自己的窗口计数（外部样本缺失时跳过）。
    const std::string consumer = common::path_join(
        common::path_join(w9_desktop_root(), "test2"), "test1.e");
    if (common::path_exists(consumer)) {
        const CliResult consumer_info = run_cli({"info", consumer});
        if (consumer_info.code != 0 ||
            consumer_info.out.find("windows=1") == std::string::npos) {
            return fail("c38_window_privacy: 消费者 .e 窗口计数丢失");
        }
        common::json::Value consumer_json;
        const CliResult consumer_ec_info =
            run_cli({"ec-info", consumer, "--all", "--json"});
        if (auto status = consumer_ec_info.code == 0
                              ? c38_parse_json(consumer_ec_info, consumer_json,
                                               "c38_window_privacy consumer")
                              : fail("c38_window_privacy: 消费者 ec-info rc=" +
                                     std::to_string(consumer_ec_info.code));
            !status.ok()) {
            return status;
        }
        const auto* consumer_windows = c38_field(consumer_json, "windows");
        if (c38_str(consumer_json, "visibility") != "project" ||
            consumer_windows == nullptr ||
            c38_int(*consumer_windows, "windows") != 1) {
            return fail("c38_window_privacy: 消费者工程视图不符");
        }
    }
    return {};
}

Status test_c38_ec_info_errors() {
    const CliResult missing = run_cli({"ec-info", "c38_no_such_module.ec"});
    if (missing.code != 3) {
        return fail("c38_ec_info_errors: 缺失文件 rc=" +
                    std::to_string(missing.code));
    }
    const CliResult missing_json =
        run_cli({"ec-info", "c38_no_such_module.ec", "--json"});
    if (missing_json.code != 3) {
        return fail("c38_ec_info_errors: 缺失文件 --json rc=" +
                    std::to_string(missing_json.code));
    }
    auto parsed = common::json::parse(missing_json.out);
    if (!parsed.ok()) {
        return fail("c38_ec_info_errors: 错误 JSON 解析失败");
    }
    const common::json::Value& root = parsed.value();
    const auto* ok = root.find("ok");
    const auto* diagnostics = root.find("diagnostics");
    const auto* code = root.find("schema");
    if (ok == nullptr || ok->as_bool(true) || diagnostics == nullptr ||
        !diagnostics->is_array() || diagnostics->items().empty() ||
        diagnostics->items().front().find("code") == nullptr ||
        diagnostics->items().front().find("code")->as_string() !=
            "FILE_ERROR" ||
        code == nullptr || code->as_string() != "ecxx-ec-info/1") {
        return fail("c38_ec_info_errors: 缺失文件 JSON 诊断不符");
    }

    const CliResult unknown = run_cli({"ec-info", "--bogus", "--json"});
    if (unknown.code != 2) {
        return fail("c38_ec_info_errors: 未知选项 rc=" +
                    std::to_string(unknown.code));
    }
    auto unknown_json = common::json::parse(unknown.out);
    if (!unknown_json.ok()) {
        return fail("c38_ec_info_errors: 未知选项 JSON 解析失败");
    }
    const auto* unknown_diag =
        unknown_json.value().find("diagnostics");
    if (unknown_diag == nullptr || !unknown_diag->is_array() ||
        unknown_diag->items().empty() ||
        unknown_diag->items().front().find("code")->as_string() !=
            "BAD_ARGUMENTS") {
        return fail("c38_ec_info_errors: 未知选项诊断不符");
    }

    const CliResult no_target = run_cli({"ec-info"});
    if (no_target.code != 2) {
        return fail("c38_ec_info_errors: 缺参数 rc=" +
                    std::to_string(no_target.code));
    }
    return {};
}

constexpr TestCase kC31Tests[] = {
    {"s3_t1_hidstub", TestGroup::kEmit, &test_c31_s3_t1_hidstub},
    {"s3_t2_midzstub", TestGroup::kEmit, &test_c31_s3_t2_midzstub},
    {"s3_t3_edbx_reverse", TestGroup::kEmit, &test_c31_s3_t3_edbx_reverse},
    {"s3_t4_s4v", TestGroup::kEmit, &test_c31_s3_t4_s4v},
    {"s3_t5_w_wbs", TestGroup::kEmit, &test_c31_s3_t5_w_wbs},
    {"s3_t6_winown", TestGroup::kEmit, &test_c31_s3_t6_winown},
    {"s3_t7_missing_module", TestGroup::kEmit,
     &test_c31_s3_t7_missing_module},
    {"s4_lite", TestGroup::kEmit, &test_c31_s4_lite},
};

constexpr TestCase kC26Tests[] = {
    {"module_ec_trim_plan", TestGroup::kEmit,
     &test_c26_module_ec_trim_plan},
    {"module_ec_library_table", TestGroup::kEmit,
     &test_c26_module_ec_library_table_writer},
    {"module_ec_refresh_metadata", TestGroup::kEmit,
     &test_c26_module_ec_refresh_metadata},
    {"module_ec_golden_table", TestGroup::kEmit,
     &test_c26_ec_golden_library_table},
};

constexpr TestCase kC28Tests[] = {
    {"module_ec_library_space", TestGroup::kEmit,
     &test_c28_module_ec_library_space},
    {"module_ec_space_scan", TestGroup::kEmit,
     &test_c28_module_ec_space_scan},
    {"module_ec_space_missing", TestGroup::kEmit,
     &test_c28_module_ec_space_missing_library},
};

constexpr TestCase kC25Tests[] = {
    {"module_ec_limits_scan", TestGroup::kEmit,
     &test_c25_module_ec_limits_scan},
    {"module_ec_limits_temp", TestGroup::kEmit,
     &test_c25_module_ec_limits_temp_subprogram},
    {"module_ec_limits_dep", TestGroup::kEmit,
     &test_c25_module_ec_limits_dependency_max},
    {"module_ec_limits_array", TestGroup::kEmit,
     &test_c25_module_ec_limits_array_object},
};

constexpr TestCase kW6BTests[] = {
    {"modules", TestGroup::kEmit, &test_w6b_modules, true},
    {"module_decls", TestGroup::kEmit, &test_t2e_module_decls},
    {"module_decls_public_surface", TestGroup::kEmit,
     &test_t2e_module_decls_public_surface},
    // 批 B：模块 UI 安全填充 + 表达式位置 `载入`。
    {"module_ui_classify", TestGroup::kAst, &test_b7_module_ui_classify},
    {"startup_window_expr_load", TestGroup::kAst,
     &test_b7_startup_window_expr_load},
    {"r13_n4_decl_no_actions", TestGroup::kEmit,
     &test_r13_n4_decl_no_actions},
};

constexpr TestCase kC30Tests[] = {
    // C36-1：裸文件名 `.e` 的工程目录推导（CWD）。
    {"bare_filename_module_fallback", TestGroup::kEmit,
     &test_c36_bare_filename_module_fallback},
    {"bare_filename_edge_config", TestGroup::kEmit,
     &test_c36_bare_filename_edge_config, true},
    // R30-R4 T1：0x0C 绝对路径失效 → 按 basename 回退。
    {"r30_abs_module_fallback", TestGroup::kModel,
     &test_r30_abs_module_fallback_project},
    {"r30_abs_module_missing", TestGroup::kModel,
     &test_r30_abs_module_fallback_missing},
    {"r30_abs_module_env_fallback", TestGroup::kModel,
     &test_r30_abs_module_fallback_env},
    {"r30_t2e_abs_module_fallback", TestGroup::kEmit,
     &test_r30_t2e_abs_module_fallback},
    {"r30_edge_config_abs_fallback", TestGroup::kEmit,
     &test_r30_edge_config_abs_fallback, true},
    // R30-R4 T2：--module-dir + 缺失/多候选硬诊断。
    {"r30_module_dir_hit", TestGroup::kModel, &test_r30_module_dir_hit},
    {"r30_module_dir_bad_value", TestGroup::kEmit,
     &test_r30_module_dir_bad_value},
    {"r30_module_missing_is_error", TestGroup::kEmit,
     &test_r30_module_missing_is_error},
    {"r30_module_ambiguous", TestGroup::kEmit, &test_r30_module_ambiguous},
};

// ---------- 批 70：`ecxx ec` 按 0x500 名回绑旧方法 TAG ----------
//
// fixture 由 write_container 生成（不依赖外部样本）：现行方法表只有
// `目标`(0x04000002)；`调用者`(0x04000001) 的方法体以旧 TAG 0x04000010
// 调用；0x500 把旧 TAG 命名为 `name_utf8`。ECL 模块编译会按名回绑，
// `ecxx ec` 必须写出现行 TAG、且不写 0x500。

namespace {

void c70_append_u32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFFu));
    }
}

// 单条 0x500（段类型 0x05007319）数据：无路径 + 1 条 TAG/哈希/偏移 + 名。
std::vector<std::uint8_t> c70_symbol_name_segment(
    std::uint32_t tag, std::string_view name_utf8) {
    common::Result<std::string> gbk = common::utf8_to_gbk(name_utf8);
    const std::string name = gbk.ok() ? gbk.take() : std::string();
    std::vector<std::uint8_t> out;
    c70_append_u32(out, 0);  // path_len
    c70_append_u32(out, 1);  // N
    c70_append_u32(out, static_cast<std::uint32_t>(12 + name.size() + 1));
    c70_append_u32(out, tag);
    std::uint32_t sum = 0;
    for (const unsigned char byte : name) {
        sum += (byte >= 'a' && byte <= 'z')
                   ? static_cast<std::uint32_t>(byte - 32)
                   : static_cast<std::uint32_t>(byte);
    }
    const std::uint32_t hash =
        (name.empty()
             ? 0u
             : static_cast<std::uint32_t>(
                   static_cast<unsigned char>(name.front()))) |
        ((sum & 0xFFFFu) << 8) |
        (static_cast<std::uint32_t>((name.size() + 1) & 0xFFu) << 24);
    c70_append_u32(out, hash);
    c70_append_u32(out, 0);  // name_offset
    out.insert(out.end(), name.begin(), name.end());
    out.push_back(0);
    for (int i = 0; i < 16; ++i) out.push_back(0);
    c70_append_u32(out, 0xFFFFFFFFu);
    return out;
}

Status c70_write_old_tag_module(const std::string& path,
                                std::string_view name_utf8,
                                bool caller_public = false) {
    ast::Program program;
    ast::AstBuilder builder{program.arena};

    ast::Ref old_ref;
    old_ref.kind = ast::RefKind::Module;
    old_ref.tag = 0x04000010u;
    old_ref.lib = 0xFFFEu;
    old_ref.name = builder.intern(name_utf8);
    old_ref.symbol_named = 1;
    old_ref.bound = 1;
    const ast::RefId old_ref_id = builder.add_ref(old_ref);

    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = old_ref_id;
    const ast::StmtId call_id = builder.add_stmt(call);

    ast::Stmt caller_block;
    caller_block.kind = ast::StmtKind::Block;
    const ast::StmtId caller_kids[] = {call_id};
    caller_block.kids = builder.add_stmt_children(
        std::span<const ast::StmtId>(caller_kids, 1));

    // 两条 Empty：确保解析回的 `目标` 不是 19B 声明桩
    // （method_has_implementation 要求 seg0 登记数 > 1 或段长非 19）。
    ast::Stmt target_empty_a;
    target_empty_a.kind = ast::StmtKind::Empty;
    ast::Stmt target_empty_b;
    target_empty_b.kind = ast::StmtKind::Empty;
    const ast::StmtId target_kids[] = {builder.add_stmt(target_empty_a),
                                       builder.add_stmt(target_empty_b)};
    ast::Stmt target_block;
    target_block.kind = ast::StmtKind::Block;
    target_block.kids = builder.add_stmt_children(
        std::span<const ast::StmtId>(target_kids, 2));

    ast::Method target;
    target.name = builder.intern("目标");
    target.tag = 0x04000002u;
    target.owner = 0x09000001u;
    target.body = builder.add_stmt(target_block);
    target.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(target);

    ast::Method caller;
    caller.name = builder.intern("调用者");
    caller.tag = 0x04000001u;
    caller.owner = 0x09000001u;
    caller.attr = caller_public ? 8u : 0u;
    caller.body = builder.add_stmt(caller_block);
    caller.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(caller);

    // 严格入口（047a1ae）后 `ec` 要求模块有唯一 `_启动子程序`。
    ast::Stmt startup_empty;
    startup_empty.kind = ast::StmtKind::Empty;
    ast::Stmt startup_block;
    startup_block.kind = ast::StmtKind::Block;
    const ast::StmtId startup_kids[] = {builder.add_stmt(startup_empty)};
    startup_block.kids = builder.add_stmt_children(
        std::span<const ast::StmtId>(startup_kids, 1));
    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = 0x04000003u;
    startup.owner = 0x09000001u;
    startup.body = builder.add_stmt(startup_block);
    startup.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(startup);

    ast::Assembly assembly;
    assembly.tag = 0x09000001u;
    assembly.name = builder.intern("程序集1");
    assembly.methods = ast::Range{0, 3};
    program.assemblies.push_back(assembly);

    writer::FromTxtMeta meta;
    meta.program_type = 1000;
    meta.name = "oldtag";
    meta.faithful.symbol_names =
        c70_symbol_name_segment(0x04000010u, name_utf8);

    writer::ContainerWriteRequest request;
    request.program = &program;
    request.from_txt = &meta;
    auto written = writer::write_container(request);
    if (!written.ok()) return written.status();
    return common::write_all(path, written.value());
}

}  // namespace

Status test_c70_ec_old_tag_rebind() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("c70: 临时目录失败");

    Status status;
    do {
        // 正例：0x500 旧名命中唯一有实现体的现行方法 → 写出现行 TAG。
        const std::string module = common::path_join(directory, "oldtag.e");
        if (auto written = c70_write_old_tag_module(module, "目标");
            !written.ok()) {
            status = fail("c70: 写 fixture: " + written.to_string());
            break;
        }
        const std::string out = common::path_join(directory, "oldtag.ec");
        const CliResult ec = run_cli({"ec", module, out});
        if (ec.code != 0) {
            status = fail("c70: ec rc=" + std::to_string(ec.code) + " " +
                          ec.err);
            break;
        }
        ast::Program reparsed;
        if (auto parsed = r31_parse_ast(out, reparsed); !parsed.ok()) {
            status = fail("c70: 解析产物: " + parsed.to_string());
            break;
        }
        std::size_t rebound = 0;
        bool old_left = false;
        for (const ast::Ref& ref : reparsed.arena.refs) {
            if (ref.lib != 0xFFFEu) continue;
            if (ref.tag == 0x04000010u) old_left = true;
            if (ref.tag == 0x04000002u && ref.kind == ast::RefKind::Method) {
                ++rebound;
            }
        }
        if (old_left) {
            status = fail("c70: 产物仍含旧 TAG 0x04000010");
            break;
        }
        if (rebound != 1) {
            status = fail("c70: 回绑调用点数=" + std::to_string(rebound) +
                          "（期望 1）");
            break;
        }

        // 负例 1：公开方法（attr=8）里 0x500 名称无同名方法 → 拒绝写出
        // （rc=3），不复刻 ECL 静默失败。
        const std::string bad_module = common::path_join(directory, "bad.e");
        if (auto written =
                c70_write_old_tag_module(bad_module, "不存在", true);
            !written.ok()) {
            status = fail("c70: 写负例 fixture: " + written.to_string());
            break;
        }
        const std::string bad_out = common::path_join(directory, "bad.ec");
        const CliResult bad = run_cli({"ec", bad_module, bad_out});
        if (bad.code != 3) {
            status = fail("c70: 负例 rc=" + std::to_string(bad.code) +
                          "（期望 3） " + bad.err);
            break;
        }
        if (bad.err.find("error[EC_OLD_METHOD_TAG_UNRESOLVED]") ==
            std::string::npos) {
            status = fail("c70: 负例缺少诊断: " + bad.err);
            break;
        }
        if (common::path_exists(bad_out)) {
            status = fail("c70: 负例失败仍写出 .ec");
            break;
        }

        // 负例 2（批 72）：非公开方法（attr=0）里 0x500 名称无同名方法，
        // ECL 接受并原样写出旧 TAG → rc=0 + warning + 旧 TAG 保留一次。
        const std::string priv_module = common::path_join(directory, "priv.e");
        if (auto written =
                c70_write_old_tag_module(priv_module, "不存在", false);
            !written.ok()) {
            status = fail("c70: 写私有残差 fixture: " + written.to_string());
            break;
        }
        const std::string priv_out = common::path_join(directory, "priv.ec");
        const CliResult priv = run_cli({"ec", priv_module, priv_out});
        if (priv.code != 0) {
            status = fail("c70: 私有残差 rc=" + std::to_string(priv.code) +
                          "（期望 0） " + priv.err);
            break;
        }
        if (priv.err.find("warning[EC_OLD_METHOD_TAG_UNRESOLVED]") ==
            std::string::npos) {
            status = fail("c70: 私有残差缺少 warning: " + priv.err);
            break;
        }
        if (!common::path_exists(priv_out)) {
            status = fail("c70: 私有残差未写出 .ec");
            break;
        }
        ast::Program priv_reparsed;
        if (auto parsed = r31_parse_ast(priv_out, priv_reparsed);
            !parsed.ok()) {
            status = fail("c70: 解析私有残差产物: " + parsed.to_string());
            break;
        }
        std::size_t priv_old = 0;
        bool priv_rebound = false;
        for (const ast::Ref& ref : priv_reparsed.arena.refs) {
            if (ref.lib != 0xFFFEu) continue;
            if (ref.tag == 0x04000010u) ++priv_old;
            if (ref.tag == 0x04000002u && ref.kind == ast::RefKind::Method) {
                priv_rebound = true;
            }
        }
        if (priv_old != 1) {
            status = fail("c70: 私有残差产物旧 TAG 次数=" +
                          std::to_string(priv_old) + "（期望 1）");
            break;
        }
        if (priv_rebound) {
            status = fail("c70: 私有残差不存在的名称仍被回绑");
            break;
        }
    } while (false);

    remove_directory_tree(directory);
    return status;
}

// B104：ec-info 分级视图（默认概要、目录分页、详情/歧义、--all 兼容）。
Status test_ec_info_tiered() {
    const std::string repo = w13b_repo_root();
    const std::string coll = common::path_join(
        repo, "tests/fixtures/r19-tag-collision/coll_const.ec");
    if (!common::path_exists(coll)) {
        return fail("ec_info_tiered: 缺少 coll_const.ec");
    }

    common::json::Value summary_root;
    const CliResult summary = run_cli({"ec-info", coll, "--json"});
    if (const auto status =
            summary.code == 0
                ? c38_parse_json(summary, summary_root, "ec_info_tiered summary")
                : fail("ec_info_tiered: summary rc=" +
                       std::to_string(summary.code));
        !status.ok()) {
        return status;
    }
    if (c38_str(summary_root, "view") != "summary" ||
        c38_has(summary_root, "methods") ||
        c38_has(summary_root, "assemblies") ||
        c38_has(summary_root, "libraries") ||
        summary.out.size() >= 10 * 1024) {
        return fail("ec_info_tiered: 默认概要结构/体积不符");
    }
    const auto* summary_counts = c38_field(summary_root, "counts");
    if (summary_counts == nullptr ||
        c38_int(*summary_counts, "constants") != 1 ||
        c38_int(*summary_counts, "resources") != 0) {
        return fail("ec_info_tiered: 概要 counts 不符");
    }
    const auto* summary_windows = c38_field(summary_root, "windows");
    if (summary_windows == nullptr ||
        c38_field(*summary_windows, "exposed") == nullptr ||
        c38_field(*summary_windows, "exposed")->as_bool(true)) {
        return fail("ec_info_tiered: 概要窗口隐私不符");
    }

    common::json::Value constants_root;
    const CliResult constants =
        run_cli({"ec-info", coll, "--constants", "--json"});
    if (const auto status =
            constants.code == 0
                ? c38_parse_json(constants, constants_root,
                                 "ec_info_tiered constants")
                : fail("ec_info_tiered: --constants rc=" +
                       std::to_string(constants.code));
        !status.ok()) {
        return status;
    }
    const auto* constants_page = c38_field(constants_root, "page");
    const auto* constants_items = c38_field(constants_root, "constants");
    if (c38_str(constants_root, "view") != "constants" ||
        constants_items == nullptr || !constants_items->is_array() ||
        constants_items->items().size() != 1 ||
        constants_page == nullptr ||
        c38_int(*constants_page, "total") != 1 ||
        c38_int(*constants_page, "limit") != 20 ||
        c38_int(*constants_page, "returned") != 1) {
        return fail("ec_info_tiered: 常量目录/分页不符");
    }

    common::json::Value detail_root;
    const CliResult detail =
        run_cli({"ec-info", coll, "--constant", "模块常量", "--json"});
    if (const auto status =
            detail.code == 0
                ? c38_parse_json(detail, detail_root,
                                 "ec_info_tiered detail")
                : fail("ec_info_tiered: --constant rc=" +
                       std::to_string(detail.code));
        !status.ok()) {
        return status;
    }
    const auto* detail_items = c38_field(detail_root, "constants");
    if (c38_str(detail_root, "view") != "constant" ||
        detail_items == nullptr || !detail_items->is_array() ||
        detail_items->items().size() != 1 ||
        c38_str(detail_items->items().front(), "name") != "模块常量" ||
        c38_field(detail_items->items().front(), "value") == nullptr) {
        return fail("ec_info_tiered: 常量详情不符");
    }

    // --all 保持旧全量（额外 view=all）；--legacy-full 不新增 view。
    common::json::Value all_root;
    const CliResult all = run_cli({"ec-info", coll, "--all", "--json"});
    if (const auto status =
            all.code == 0
                ? c38_parse_json(all, all_root, "ec_info_tiered all")
                : fail("ec_info_tiered: --all rc=" +
                       std::to_string(all.code));
        !status.ok()) {
        return status;
    }
    const auto* all_constants = c38_field(all_root, "constants");
    if (c38_str(all_root, "view") != "all" ||
        all_constants == nullptr || !all_constants->is_array() ||
        all_constants->items().size() != 1 ||
        c38_field(all_root, "methods") == nullptr ||
        c38_field(all_root, "classes") == nullptr) {
        return fail("ec_info_tiered: --all 旧全量字段不符");
    }

    common::json::Value legacy_root;
    const CliResult legacy =
        run_cli({"ec-info", coll, "--legacy-full", "--json"});
    if (const auto status =
            legacy.code == 0
                ? c38_parse_json(legacy, legacy_root,
                                 "ec_info_tiered legacy")
                : fail("ec_info_tiered: --legacy-full rc=" +
                       std::to_string(legacy.code));
        !status.ok()) {
        return status;
    }
    if (c38_has(legacy_root, "view") ||
        c38_field(legacy_root, "classes") == nullptr) {
        return fail("ec_info_tiered: --legacy-full 不是旧行为");
    }

    // 旧 --verbose / --internal 单独使用保持旧全量语义。
    const CliResult verbose = run_cli({"ec-info", coll, "--verbose"});
    if (verbose.code != 0 ||
        verbose.out.find("visibility=public") == std::string::npos ||
        verbose.out.find("ec-info: view=") != std::string::npos) {
        return fail("ec_info_tiered: --verbose 旧语义不符");
    }
    common::json::Value internal_root;
    const CliResult internal =
        run_cli({"ec-info", coll, "--json", "--internal"});
    if (const auto status =
            internal.code == 0
                ? c38_parse_json(internal, internal_root,
                                 "ec_info_tiered internal")
                : fail("ec_info_tiered: --internal rc=" +
                       std::to_string(internal.code));
        !status.ok()) {
        return status;
    }
    const auto* internal_methods = c38_field(internal_root, "methods");
    if (c38_str(internal_root, "visibility") != "internal" ||
        c38_has(internal_root, "view") || internal_methods == nullptr ||
        internal_methods->items().size() != 1) {
        return fail("ec_info_tiered: --internal 旧语义不符");
    }
    common::json::Value compat_root;
    const CliResult compat =
        run_cli({"ec-info", coll, "--json", "--verbose"});
    if (const auto status =
            compat.code == 0
                ? c38_parse_json(compat, compat_root, "ec_info_tiered compat")
                : fail("ec_info_tiered: --json --verbose rc=" +
                       std::to_string(compat.code));
        !status.ok()) {
        return status;
    }
    if (c38_has(compat_root, "view")) {
        return fail("ec_info_tiered: --verbose 新语义混入 view");
    }

    // 冲突与视图错误。
    if (run_cli({"ec-info", coll, "--classes", "--methods"}).code != 2) {
        return fail("ec_info_tiered: 视图冲突未 rc=2");
    }
    if (run_cli({"ec-info", coll, "--all", "--limit", "1"}).code != 2) {
        return fail("ec_info_tiered: --all --limit 未 rc=2");
    }
    if (run_cli({"ec-info", coll, "--search", "x"}).code != 2) {
        return fail("ec_info_tiered: 裸 --search 未 rc=2");
    }
    auto expect_diag = [&](const std::vector<std::string>& args,
                           std::string_view code,
                           std::string_view label) -> Status {
        const CliResult result = run_cli(args);
        if (result.code != 3) {
            return fail(std::string(label) + ": rc=" +
                        std::to_string(result.code));
        }
        auto parsed_result = common::json::parse(result.out);
        if (!parsed_result.ok()) {
            return fail(std::string(label) + ": JSON 解析失败");
        }
        const auto* diagnostics = parsed_result.value().find("diagnostics");
        if (diagnostics == nullptr || !diagnostics->is_array() ||
            diagnostics->items().empty() ||
            diagnostics->items().front().find("code") == nullptr ||
            diagnostics->items().front().find("code")->as_string() != code) {
            return fail(std::string(label) + ": 诊断码不符");
        }
        return {};
    };
    if (auto status = expect_diag({"ec-info", coll, "--windows", "--json"},
                                  "WINDOWS_PRIVATE", "ec_info_tiered windows");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_diag({"ec-info", coll, "--assemblies", "--json"},
                                  "UNSUPPORTED_VIEW",
                                  "ec_info_tiered assemblies");
        !status.ok()) {
        return status;
    }

    // 同名方法跨类：目录列出两条，--method 名字返回 AMBIGUOUS_MATCH。
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("ec_info_tiered: 临时目录失败");
    const std::string project = common::path_join(directory, "tierproj");
    const std::string e_path = common::path_join(directory, "tierproj.e");
    const std::string ec_path = common::path_join(directory, "tierproj.ec");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"tierproj\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string main_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n";
    const auto class_code = [](std::string_view name) {
        return ".版本 2\n"
               ".支持库 krnln\n"
               ".程序集 " + std::string(name) + ", 公开\n"
               ".子程序 同名, 整数型, 公开\n"
               ".参数 x, 整数型\n"
               "    返回 (x)\n";
    };
    Status status = w13b_write_project(
        project, {{"配置.config.json", config},
                  {"代码/main.static.e.txt", main_code},
                  {"代码/类/A.class.e.txt", class_code("A")},
                  {"代码/类/B.class.e.txt", class_code("B")}});
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const CliResult t2e = run_cli({"t2e", project, e_path});
    if (t2e.code != 0 || !common::path_exists(e_path)) {
        remove_directory_tree(directory);
        return fail("ec_info_tiered: t2e rc=" + std::to_string(t2e.code) +
                    " " + t2e.err);
    }
    const CliResult ec = run_cli({"ec", e_path, ec_path});
    if (ec.code != 0 || !common::path_exists(ec_path)) {
        remove_directory_tree(directory);
        return fail("ec_info_tiered: ec rc=" + std::to_string(ec.code) +
                    " " + ec.err);
    }

    common::json::Value generated_summary;
    const CliResult generated =
        run_cli({"ec-info", ec_path, "--json"});
    status = generated.code == 0
                 ? c38_parse_json(generated, generated_summary,
                                  "ec_info_tiered generated")
                 : fail("ec_info_tiered: generated summary rc=" +
                        std::to_string(generated.code));
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const auto* generated_counts = c38_field(generated_summary, "counts");
    if (c38_str(generated_summary, "view") != "summary" ||
        generated_counts == nullptr ||
        c38_int(*generated_counts, "classes") != 2 ||
        c38_int(*generated_counts, "methods") != 0 ||
        c38_int(*generated_counts, "class_methods") != 2 ||
        c38_int(*generated_counts, "callables") != 2) {
        remove_directory_tree(directory);
        return fail("ec_info_tiered: 生成模块概要计数不符");
    }

    common::json::Value methods_root;
    const CliResult methods =
        run_cli({"ec-info", ec_path, "--methods", "--json"});
    status = methods.code == 0
                 ? c38_parse_json(methods, methods_root,
                                  "ec_info_tiered methods")
                 : fail("ec_info_tiered: --methods rc=" +
                        std::to_string(methods.code));
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const auto* generated_methods = c38_field(methods_root, "methods");
    const auto* generated_page = c38_field(methods_root, "page");
    if (c38_str(methods_root, "view") != "methods" ||
        generated_methods == nullptr || !generated_methods->is_array() ||
        generated_methods->items().size() != 2 ||
        generated_page == nullptr ||
        c38_int(*generated_page, "total") != 2 ||
        c38_int(*generated_page, "limit") != 20) {
        remove_directory_tree(directory);
        return fail("ec_info_tiered: 方法目录不符");
    }
    std::set<std::string> owners;
    for (const common::json::Value& method : generated_methods->items()) {
        if (c38_str(method, "name") != "同名") {
            remove_directory_tree(directory);
            return fail("ec_info_tiered: 方法名不符");
        }
        owners.insert(c38_str(method, "owner_name"));
    }
    if (owners != std::set<std::string>{"A", "B"}) {
        remove_directory_tree(directory);
        return fail("ec_info_tiered: 方法 owner_name 不符");
    }

    // 搜索 + 单页截断，两次结果稳定。
    const CliResult search1 = run_cli(
        {"ec-info", ec_path, "--methods", "--search", "同名", "--limit", "1",
         "--json"});
    const CliResult search2 = run_cli(
        {"ec-info", ec_path, "--methods", "--search", "同名", "--limit", "1",
         "--json"});
    common::json::Value search_root;
    status = search1.code == 0
                 ? c38_parse_json(search1, search_root,
                                  "ec_info_tiered search")
                 : fail("ec_info_tiered: --search rc=" +
                        std::to_string(search1.code));
    if (!status.ok() || search1.out != search2.out) {
        remove_directory_tree(directory);
        return status.ok() ? fail("ec_info_tiered: 搜索顺序不稳定") : status;
    }
    const auto* search_methods = c38_field(search_root, "methods");
    const auto* search_page = c38_field(search_root, "page");
    if (search_methods == nullptr || search_methods->items().size() != 1 ||
        search_page == nullptr ||
        c38_int(*search_page, "returned") != 1 ||
        !c38_field(*search_page, "truncated")->as_bool(false) ||
        c38_int(*search_page, "next_offset") != 1 ||
        c38_field(search_root, "hint") == nullptr) {
        remove_directory_tree(directory);
        return fail("ec_info_tiered: 搜索分页/截断提示不符");
    }

    // 同名方法歧义。
    common::json::Value ambiguous_root;
    const CliResult ambiguous =
        run_cli({"ec-info", ec_path, "--method", "同名", "--json"});
    status = ambiguous.code == 3
                 ? c38_parse_json(ambiguous, ambiguous_root,
                                  "ec_info_tiered ambiguous")
                 : fail("ec_info_tiered: 歧义 rc=" +
                        std::to_string(ambiguous.code));
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const auto* ambiguous_diag = c38_field(ambiguous_root, "diagnostics");
    if (ambiguous_diag == nullptr || ambiguous_diag->items().empty() ||
        c38_str(ambiguous_diag->items().front(), "code") !=
            "AMBIGUOUS_MATCH" ||
        c38_field(ambiguous_diag->items().front(), "candidates") == nullptr) {
        remove_directory_tree(directory);
        return fail("ec_info_tiered: 歧义诊断不符");
    }

    // 单方法详情：用目录里的 TAG 收窄。
    const std::int64_t method_tag =
        c38_int(generated_methods->items().front(), "tag");
    const std::string method_tag_text = std::to_string(method_tag);
    common::json::Value method_detail_root;
    const CliResult method_detail = run_cli(
        {"ec-info", ec_path, "--method", method_tag_text, "--json"});
    status = method_detail.code == 0
                 ? c38_parse_json(method_detail, method_detail_root,
                                  "ec_info_tiered method_detail")
                 : fail("ec_info_tiered: --method rc=" +
                        std::to_string(method_detail.code));
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const auto* detail_methods = c38_field(method_detail_root, "methods");
    if (c38_str(method_detail_root, "view") != "method" ||
        detail_methods == nullptr || detail_methods->items().size() != 1) {
        remove_directory_tree(directory);
        return fail("ec_info_tiered: 单方法详情不符");
    }
    const common::json::Value& detail_method = detail_methods->items().front();
    const auto* detail_params = c38_field(detail_method, "params");
    if (c38_str(detail_method, "name") != "同名" ||
        c38_int(detail_method, "param_count") != 1 ||
        detail_params == nullptr || detail_params->items().size() != 1 ||
        c38_str(detail_params->items().front(), "name") != "x") {
        remove_directory_tree(directory);
        return fail("ec_info_tiered: 单方法参数不符");
    }
    if (run_cli({"ec-info", ec_path, "--method", "不存在"})
            .code != 3) {
        remove_directory_tree(directory);
        return fail("ec_info_tiered: 方法不存在未 rc=3");
    }
    remove_directory_tree(directory);

    // 大样本（存在时）：摘要体积与搜索分页。
    const std::string big = "D:/e/ecom/精易模块[v11.1.5].ec";
    if (common::path_exists(big)) {
        common::json::Value big_root;
        const CliResult big_summary = run_cli({"ec-info", big, "--json"});
        if (const auto big_status =
                big_summary.code == 0
                    ? c38_parse_json(big_summary, big_root,
                                     "ec_info_tiered big")
                    : fail("ec_info_tiered: 大样本 summary rc=" +
                           std::to_string(big_summary.code));
            !big_status.ok()) {
            return big_status;
        }
        const auto* big_counts = c38_field(big_root, "counts");
        if (big_summary.out.size() >= 10 * 1024 ||
            c38_str(big_root, "view") != "summary" ||
            big_counts == nullptr ||
            c38_int(*big_counts, "callables") !=
                c38_int(*big_counts, "methods") +
                    c38_int(*big_counts, "class_methods") ||
            c38_int(*big_counts, "callables") < 1000 ||
            c38_has(big_root, "methods")) {
            return fail("ec_info_tiered: 大样本概要体积/计数不符");
        }
        common::json::Value big_search_root;
        const CliResult big_search = run_cli(
            {"ec-info", big, "--methods", "--search", "进程", "--limit", "5",
             "--json"});
        if (const auto big_status =
                big_search.code == 0
                    ? c38_parse_json(big_search, big_search_root,
                                     "ec_info_tiered big_search")
                    : fail("ec_info_tiered: 大样本 search rc=" +
                           std::to_string(big_search.code));
            !big_status.ok()) {
            return big_status;
        }
        const auto* big_methods = c38_field(big_search_root, "methods");
        const auto* big_page = c38_field(big_search_root, "page");
        if (big_methods == nullptr || big_methods->items().size() != 5 ||
            big_page == nullptr || c38_int(*big_page, "total") <= 5 ||
            c38_int(*big_page, "returned") != 5 ||
            !c38_field(*big_page, "truncated")->as_bool(false) ||
            big_search.out.size() >= 10 * 1024) {
            return fail("ec_info_tiered: 大样本搜索分页不符");
        }
        const std::string big_tag =
            std::to_string(c38_int(big_methods->items().front(), "tag"));
        common::json::Value big_detail_root;
        const CliResult big_detail =
            run_cli({"ec-info", big, "--method", big_tag, "--json"});
        if (const auto big_status =
                big_detail.code == 0
                    ? c38_parse_json(big_detail, big_detail_root,
                                     "ec_info_tiered big_detail")
                    : fail("ec_info_tiered: 大样本 method rc=" +
                           std::to_string(big_detail.code));
            !big_status.ok()) {
            return big_status;
        }
        const auto* big_detail_methods = c38_field(big_detail_root, "methods");
        if (big_detail_methods == nullptr ||
            big_detail_methods->items().size() != 1 ||
            c38_field(big_detail_methods->items().front(), "params") ==
                nullptr) {
            return fail("ec_info_tiered: 大样本方法详情不符");
        }
    }
    return {};
}

constexpr TestCase kC38Tests[] = {
    {"ec_info_fixture", TestGroup::kCli, &test_c38_ec_info_fixture},
    {"ec_info_test2", TestGroup::kCli, &test_c38_ec_info_test2},
    {"public_kinds", TestGroup::kCli, &test_c38_public_kinds},
    {"public_module_project", TestGroup::kCli,
     &test_c38_public_module_project},
    {"public_minmod", TestGroup::kCli, &test_c38_public_minmod},
    {"public_edge", TestGroup::kCli, &test_c38_public_edge},
    {"window_privacy", TestGroup::kCli, &test_c38_window_privacy},
    {"ec_info_errors", TestGroup::kCli, &test_c38_ec_info_errors},
    {"ec_info_tiered", TestGroup::kCli, &test_ec_info_tiered},
    // 批 70：0x500 旧方法 TAG 按名回绑（full：覆盖真实 `.e` 写/读/ec 通路）。
    {"ec_old_tag_rebind", TestGroup::kCli, &test_c70_ec_old_tag_rebind, true},
};

void RegisterModuleTests(TestRegistry& registry) {
    registry.add("C38", kC38Tests);
    registry.add("C26", kC26Tests);
    registry.add("C31", kC31Tests);
    registry.add("C30", kC30Tests);
    registry.add("C28", kC28Tests);
    registry.add("C25", kC25Tests);
    registry.add("W6A", kW6ATests);
    registry.add("W6B", kW6BTests);
    registry.add("W39", kW39Tests);
    registry.add("W50", kW50Tests);
    registry.add("W58", kW58Tests);
    registry.add("W59", kW59Tests);
}

}  // namespace detail
}  // namespace ecxx::cli
