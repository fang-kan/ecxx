// ecxx — W34 内部简单链接器阶段 1（LinkPlan 可达性裁剪）自测
//
// 只保留 3 个典型用例：
//   a) 合成 console 工程：未用私有方法/全局/常量/类型被剔除，默认与
//      --no-prune 行为一致且表项更少；
//   b) 可达方法/全局仍正常（调用输出正确）；
//   c) H1 03_text/07_ctrl 的 ecxx exe 输出与 ECL 一致。
// 另加 3.86MB AST 的 LinkPlan 性能门槛（full）。
// W34 整类保留（2026-11-09 用户规则）：类被用到时保留该类全部方法
// （含继承链祖先），未用类整类裁剪；见 w34_class_keep_all* 用例。
#include "cli/tests/self_test_common.h"

#include "writer/epk_decl.h"
#include "codegen/link_plan.h"

#include <cstdlib>

namespace ecxx::cli {
namespace detail {

W34Stats g_w34_stats;

namespace {

constexpr std::string_view kW34MainCode =
    ".版本 2\n"
    ".支持库 krnln\n"
    "\n"
    ".程序集 main, , W34 裁剪合成\n"
    "\n"
    ".子程序 _启动子程序, 整数型, , 启动\n"
    "    .局部变量 x, 整数型\n"
    "    x ＝ 可达加 (2, 3)\n"
    "    标准输出 (, 到文本 (x) ＋ “|” ＋ #已用常量 ＋ “|” ＋ "
    "到文本 (已用全局) ＋ “|” ＋ 字符 (10))\n"
    "    返回 (0)\n"
    "\n"
    ".子程序 可达加, 整数型, , 可达子程序\n"
    "    .参数 a, 整数型\n"
    "    .参数 b, 整数型\n"
    "    已用全局 ＝ 已用全局 ＋ 1\n"
    "    返回 (a ＋ b)\n"
    "\n"
    ".子程序 未用私有, 整数型, , 不可达私有方法\n"
    "    .局部变量 t, 未用类型\n"
    "    .局部变量 k, 整数型\n"
    "    k ＝ #未用常量\n"
    "    未用全局 ＝ k\n"
    "    返回 (t.x)\n";

constexpr std::string_view kW34Globals =
    ".版本 2\n"
    "\n"
    ".全局变量 已用全局, 整数型\n"
    ".全局变量 未用全局, 整数型\n";

constexpr std::string_view kW34Consts =
    ".版本 2\n"
    "\n"
    ".常量 已用常量, \"OK\"\n"
    ".常量 未用常量, \"UNUSED\"\n";

constexpr std::string_view kW34Types =
    ".版本 2\n"
    "\n"
    ".数据类型 未用类型, , 未被引用的类型\n"
    ".成员 x, 整数型\n";

constexpr std::string_view kW34Config =
    "{\n"
    "    \"程序类型\": 1,\n"
    "    \"名称\": \"w34_synth\",\n"
    "    \"作者\": \"\",\n"
    "    \"描述\": \"W34 裁剪合成用例\",\n"
    "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
    "    \"支持库\": [\"krnln\"],\n"
    "    \"模块\": []\n"
    "}\n";

Status w34_write_project(const std::string& directory) {
    return w13b_write_project(
        directory,
        {{"配置.config.json", std::string(kW34Config)},
         {"代码/main.static.e.txt", std::string(kW34MainCode)},
         {"全局变量.e.txt", std::string(kW34Globals)},
         {"常量.e.txt", std::string(kW34Consts)},
         {"自定义类型.e.txt", std::string(kW34Types)}});
}

const ast::Method* w34_find_method(const ast::Program& program,
                                   std::string_view name) {
    for (const ast::Method& method : program.methods) {
        if (ast::string_at(program, method.name) == name) return &method;
    }
    return nullptr;
}

Status w34_parse_project(const std::string& directory, ast::Program& program) {
    auto parsed = text::parse_txt(directory);
    if (!parsed.ok()) return parsed.status();
    text::ParseTxtProject project = parsed.take();
    bind::BindOptions options;
    options.project_dir = directory;
    // 与 CLI 的 bind_txt_program 同口径：parse_txt 已把类程序集名解析成
    // 0x49 类型码，bind 默认会把程序集 TAG 重分配到 0x09 空间；把本工程
    // 类 TAG 放进保留集，类成员解析才能命中（否则 类.方法 报 BIND_NOT_FOUND）。
    std::vector<std::pair<std::uint32_t, std::uint32_t>> class_attrs;
    for (const std::uint32_t tag : project.class_assembly_tags) {
        for (const ast::Assembly& assembly : project.program.assemblies) {
            if (assembly.tag != tag) continue;
            class_attrs.emplace_back(tag, assembly.attr);
            break;
        }
        options.preserved_tags.push_back(tag);
    }
    auto bound = bind::bind_program(project.program, options);
    if (!bound.ok()) return bound.status();
    if (!bound.value().ok()) {
        std::ostringstream message;
        message << "w34 bind: errors=" << bound.value().stats.errors;
        for (const bind::BindDiagnostic& diagnostic :
             bound.value().diagnostics) {
            if (diagnostic.severity != bind::Severity::Error) continue;
            message << "; " << diagnostic.code << ": " << diagnostic.message;
        }
        return fail(message.str());
    }
    // 保留 TAG 触发 bind 的“模块导入”降级公开位；恢复本工程类的 attr。
    for (const auto& [tag, attr] : class_attrs) {
        for (ast::Assembly& assembly : project.program.assemblies) {
            if (assembly.tag != tag) continue;
            assembly.attr = attr;
            break;
        }
    }
    program = std::move(project.program);
    return {};
}

std::string w34_ecl_path() {
    if (const char* env = std::getenv("ECL"); env != nullptr && *env != '\0') {
        if (common::path_exists(env)) return env;
    }
    const char* fallback = "D:\\e\\ecl\\ecl.exe";
    return common::path_exists(fallback) ? fallback : std::string();
}

std::string w34_epath() {
    if (const char* env = std::getenv("ECL_EPATH");
        env != nullptr && *env != '\0') {
        return env;
    }
    return "D:\\e\\e59pj.exe";
}

Status expect_contains(std::string_view text, std::string_view needle,
                       std::string_view what) {
    if (text.find(needle) == std::string_view::npos) {
        return fail(std::string("w34 ") + std::string(what) + ": 缺少 " +
                    std::string(needle));
    }
    return {};
}

// 测试内临时设置环境变量（run_cli 在当前进程内执行，直接 _putenv 生效）。
class ScopedEnvValue {
public:
    ScopedEnvValue(const char* name, const char* value) : name_(name) {
        if (const char* old = std::getenv(name); old != nullptr) {
            had_ = true;
            saved_ = old;
        }
        _putenv((name_ + "=" + value).c_str());
    }
    ~ScopedEnvValue() {
        _putenv((name_ + (had_ ? "=" + saved_ : "=")).c_str());
    }
    ScopedEnvValue(const ScopedEnvValue&) = delete;
    ScopedEnvValue& operator=(const ScopedEnvValue&) = delete;

private:
    std::string name_;
    std::string saved_;
    bool had_ = false;
};

Status test_w34_plan_synth() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("w34: 无法创建临时目录");
    if (auto status = w34_write_project(directory); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    ast::Program program;
    if (auto status = w34_parse_project(directory, program); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    auto planned = codegen::build_link_plan(program);
    remove_directory_tree(directory);
    if (!planned.ok()) return planned.status();
    const codegen::LinkPlan& plan = planned.value();

    // a) 未用私有方法/全局/常量/类型被剔除。
    if (plan.counts.methods != 3 || plan.counts.methods_kept != 2) {
        return fail("w34 counts: methods=" +
                    std::to_string(plan.counts.methods_kept) + "/" +
                    std::to_string(plan.counts.methods));
    }
    if (plan.counts.globals != 2 || plan.counts.globals_kept != 1) {
        return fail("w34 counts: globals=" +
                    std::to_string(plan.counts.globals_kept) + "/" +
                    std::to_string(plan.counts.globals));
    }
    if (plan.counts.consts != 2 || plan.counts.consts_kept != 1) {
        return fail("w34 counts: consts=" +
                    std::to_string(plan.counts.consts_kept) + "/" +
                    std::to_string(plan.counts.consts));
    }
    if (plan.counts.types != 1 || plan.counts.types_kept != 0) {
        return fail("w34 counts: types=" +
                    std::to_string(plan.counts.types_kept) + "/" +
                    std::to_string(plan.counts.types));
    }
    const ast::Method* unused = w34_find_method(program, "未用私有");
    if (unused == nullptr) return fail("w34: 未用私有 未绑定");
    const std::size_t unused_index = static_cast<std::size_t>(
        unused - program.methods.data());
    if (plan.method_kept(unused_index)) {
        return fail("w34: 未用私有 不应被保留");
    }
    const ast::Method* reachable = w34_find_method(program, "可达加");
    if (reachable == nullptr) return fail("w34: 可达加 未绑定");
    const std::size_t reachable_index = static_cast<std::size_t>(
        reachable - program.methods.data());
    if (!plan.method_kept(reachable_index)) {
        return fail("w34: 可达加 应被保留");
    }
    const std::string report = plan.report();
    for (const std::string_view name :
         {"未用私有", "未用全局", "未用常量", "未用类型"}) {
        if (auto status = expect_contains(report, name, "report");
            !status.ok()) {
            return status;
        }
    }
    if (plan.removals.size() != 4) {
        return fail("w34: removals=" + std::to_string(plan.removals.size()));
    }
    // 常量/类型/DLL 声明按 keep 集合物理裁剪；方法与全局由 codegen 处理。
    codegen::prune_program_declarations(program, plan);
    if (program.consts.size() != 1 || !program.types.empty() ||
        !program.dlls.empty()) {
        return fail("w34: declaration prune consts=" +
                    std::to_string(program.consts.size()) + " types=" +
                    std::to_string(program.types.size()) + " dlls=" +
                    std::to_string(program.dlls.size()));
    }

    g_w34_stats.methods = plan.counts.methods;
    g_w34_stats.methods_kept = plan.counts.methods_kept;
    g_w34_stats.globals = plan.counts.globals;
    g_w34_stats.globals_kept = plan.counts.globals_kept;
    g_w34_stats.consts = plan.counts.consts;
    g_w34_stats.consts_kept = plan.counts.consts_kept;
    g_w34_stats.types = plan.counts.types;
    g_w34_stats.types_kept = plan.counts.types_kept;
    g_w34_stats.bytes_kept = plan.counts.estimated_kept_bytes;
    g_w34_stats.bytes_total = plan.counts.estimated_kept_bytes +
                              plan.counts.estimated_removed_bytes;
    return {};
}

Status test_w34_compile_compare() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("w34 compile: 无法创建临时目录");
    const std::string project = common::path_join(directory, "project");
    const std::string default_exe = common::path_join(directory, "prune.exe");
    const std::string noprune_exe =
        common::path_join(directory, "noprune.exe");
    if (auto status = w34_write_project(project); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    // 本用例要校验裁剪明细（removed 名单）；明细默认静默，显式打开 dump。
    ScopedEnvValue prune_dump("ECXX_PRUNE_DUMP", "1");
    const auto default_result =
        run_cli({"exe", project, default_exe});
    const auto noprune_result =
        run_cli({"exe", "--no-prune", project, noprune_exe});
    if (default_result.code != 0 || noprune_result.code != 0) {
        remove_directory_tree(directory);
        return fail("w34 compile: default=" +
                    std::to_string(default_result.code) + " noprune=" +
                    std::to_string(noprune_result.code) +
                    " err=" + default_result.err + noprune_result.err);
    }
    if (auto status = expect_contains(default_result.out, "prune=on",
                                      "default prune report");
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    if (auto status = expect_contains(noprune_result.out, "prune=off",
                                      "no-prune marker");
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    for (const std::string_view name :
         {"未用私有", "未用全局", "未用常量", "未用类型"}) {
        if (auto status = expect_contains(default_result.out, name,
                                          "removed report");
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
    }
    const std::size_t default_methods =
        w18_field(default_result.out, " methods=");
    const std::size_t noprune_methods =
        w18_field(noprune_result.out, " methods=");
    const std::size_t default_ecode = w18_field(default_result.out, " ecode=");
    const std::size_t noprune_ecode =
        w18_field(noprune_result.out, " ecode=");
    if (default_methods != 2 || noprune_methods != 3) {
        remove_directory_tree(directory);
        return fail("w34 compile: methods default=" +
                    std::to_string(default_methods) + " noprune=" +
                    std::to_string(noprune_methods));
    }
    if (default_ecode == 0 || default_ecode >= noprune_ecode) {
        remove_directory_tree(directory);
        return fail("w34 compile: ecode default=" +
                    std::to_string(default_ecode) + " noprune=" +
                    std::to_string(noprune_ecode));
    }

    int default_exit = -1;
    int noprune_exit = -1;
    std::string default_stdout;
    std::string noprune_stdout;
    Status run_status =
        run_executable_capture(default_exe, default_exit, default_stdout);
    if (run_status.ok()) {
        run_status = run_executable_capture(noprune_exe, noprune_exit,
                                            noprune_stdout);
    }
    if (!run_status.ok()) {
        remove_directory_tree(directory);
        return run_status;
    }
    if (default_exit != 0 || noprune_exit != 0) {
        remove_directory_tree(directory);
        return fail("w34 compile: run exit default=" +
                    std::to_string(default_exit) + " noprune=" +
                    std::to_string(noprune_exit));
    }
    const std::string expected = "5|OK|1|\r\n";
    if (default_stdout != expected || noprune_stdout != expected) {
        remove_directory_tree(directory);
        return fail("w34 compile: stdout default=" +
                    w18_escape(default_stdout) + " noprune=" +
                    w18_escape(noprune_stdout));
    }

    const auto size_of = [](const std::string& path) -> std::size_t {
        auto bytes = common::read_all(path);
        return bytes.ok() ? bytes.value().size() : 0;
    };
    g_w34_stats.compile_seen = true;
    g_w34_stats.default_methods = default_methods;
    g_w34_stats.noprune_methods = noprune_methods;
    g_w34_stats.default_ecode = default_ecode;
    g_w34_stats.noprune_ecode = noprune_ecode;
    g_w34_stats.default_exe_bytes = size_of(default_exe);
    g_w34_stats.noprune_exe_bytes = size_of(noprune_exe);
    remove_directory_tree(directory);
    return {};
}

Status test_w34_h1_ecl() {
    const std::string ecl = w34_ecl_path();
    if (ecl.empty()) return {};  // 本机无 ECL：跳过。
    const std::string root = w13b_repo_root();
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("w34 h1: 无法创建临时目录");
    g_w34_stats.h1_seen = true;
    for (const char* name : {"03_text_a", "07_ctrl_a"}) {
        const std::string probe = w13b_probe_path(root, name);
        if (!common::path_exists(probe)) continue;
        const std::string ecxx_exe =
            common::path_join(directory, std::string(name) + ".ecxx.exe");
        const auto compiled = run_cli({"exe", probe, ecxx_exe});
        if (compiled.code != 0) {
            remove_directory_tree(directory);
            return fail(std::string("w34 h1 ") + name + ": ecxx exe 失败 " +
                        compiled.err);
        }
        int ecxx_exit = -1;
        std::string ecxx_stdout;
        if (auto status = run_executable_capture(ecxx_exe, ecxx_exit,
                                                 ecxx_stdout);
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
        if (ecxx_exit != 0) {
            remove_directory_tree(directory);
            return fail(std::string("w34 h1 ") + name + ": ecxx exit=" +
                        std::to_string(ecxx_exit));
        }

        const std::string e_path =
            common::path_join(directory, std::string(name) + ".e");
        const auto t2e = run_cli({"t2e", probe, e_path});
        if (t2e.code != 0) {
            remove_directory_tree(directory);
            return fail(std::string("w34 h1 ") + name + ": t2e 失败 " +
                        t2e.err);
        }
        const std::string ecl_exe =
            common::path_join(directory, std::string(name) + ".ecl.exe");
        int compile_code = 0;
        if (auto status = w13b_run_process(
                ecl,
                {"make", w13b_absolute(e_path), w13b_absolute(ecl_exe),
                 "-epath", w34_epath(), "-s", "-nologo", "-utf8"},
                compile_code);
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
        if (compile_code != 1 || !common::path_exists(ecl_exe)) {
            remove_directory_tree(directory);
            return fail(std::string("w34 h1 ") + name +
                        ": ECL 编译失败 code=" +
                        std::to_string(compile_code));
        }
        int ecl_exit = -1;
        std::string ecl_stdout;
        if (auto status = run_executable_capture(ecl_exe, ecl_exit,
                                                 ecl_stdout);
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
        if (ecl_exit != 0) {
            remove_directory_tree(directory);
            return fail(std::string("w34 h1 ") + name + ": ECL exit=" +
                        std::to_string(ecl_exit));
        }
        if (ecxx_stdout != ecl_stdout) {
            remove_directory_tree(directory);
            return fail(std::string("w34 h1 ") + name + ": stdout " +
                        w18_escape(ecxx_stdout) + " != " +
                        w18_escape(ecl_stdout));
        }
        ++g_w34_stats.h1_ok;
        ++g_w34_stats.h1_total;
    }
    remove_directory_tree(directory);
    return {};
}

Status test_w34_plan_perf() {
    const std::string desktop = w9_desktop_root();
    if (desktop.empty()) return {};
    const std::string path =
        common::path_join(desktop,
                          "test3/客户端自用版本 - 关检融合版_.e");
    if (!common::path_exists(path)) return {};
    ast::Program program;
    double parse_ms = 0.0;
    std::size_t file_size = 0;
    if (auto status =
            w9_parse_path(path, program, parse_ms, file_size, nullptr);
        !status.ok()) {
        return status;
    }
    const auto start = BenchClock::now();
    auto planned = codegen::build_link_plan(program);
    const double plan_ms = elapsed_ms(start, BenchClock::now());
    if (!planned.ok()) return planned.status();
    g_w34_stats.perf_seen = true;
    g_w34_stats.plan_ms = plan_ms;
    if (plan_ms > 100.0) {
        return fail("w34 perf: LinkPlan " + std::to_string(plan_ms) +
                    "ms > 100ms (bytes=" + std::to_string(file_size) +
                    " parse=" + std::to_string(parse_ms) + "ms)");
    }
    return {};
}

// ---------- W34 整类保留（2026-11-09 用户规则） ----------
//
// 规则：类被用到（局部变量/参数/返回/字段/数组元素/实例化/类型引用）时，
// 该类**全部方法**必须保留；继承链祖先类的方法一并保守保留。未被用到的
// 类/结构/常量/DLL/全局/子程序仍按原有规则裁剪。
constexpr std::string_view kW34ClassConfig =
    "{\n"
    "    \"程序类型\": 1,\n"
    "    \"名称\": \"w34_class_keep_all\",\n"
    "    \"作者\": \"\",\n"
    "    \"描述\": \"W34 整类保留用例\",\n"
    "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
    "    \"支持库\": [\"krnln\"],\n"
    "    \"模块\": []\n"
    "}\n";

// 被使用的类：启动代码只调用 被调用；_初始化/_销毁/未调用 必须一并保留
// （旧实现只保留 ctor/dtor + 被调方法，会裁掉 未调用）。
constexpr std::string_view kW34ClassUsed =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 甲\n"
    ".程序集变量 计数, 整数型\n"
    ".子程序 _初始化, , , 构造\n"
    "    计数 ＝ 0\n"
    ".子程序 _销毁, , , 析构\n"
    "    计数 ＝ 0\n"
    ".子程序 被调用, 整数型, 公开, 启动代码唯一调用\n"
    "    返回 (计数 ＋ 1)\n"
    ".子程序 未调用, 整数型, , 类内未调用也必须保留\n"
    "    返回 (计数 ＋ 2)\n";

// 完全未被引用的类：整类裁剪。
constexpr std::string_view kW34ClassUnused =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 乙\n"
    ".子程序 乙方法, 整数型, , 未用类的唯一方法\n"
    "    返回 (7)\n";

constexpr std::string_view kW34ClassMain =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 main, , W34 整类保留\n"
    "\n"
    ".子程序 _启动子程序, 整数型, , 启动\n"
    "    .局部变量 a, 甲\n"
    "    标准输出 (, 到文本 (a.被调用 ()) ＋ 字符 (10))\n"
    "    返回 (0)\n"
    "\n"
    ".子程序 未用子程序, 整数型, , 不可达\n"
    "    返回 (0)\n";

Status test_w34_class_keep_all() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("w34 class: 无法创建临时目录");
    const std::string project = common::path_join(directory, "project");
    const std::string exe_path = common::path_join(directory, "keep.exe");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json", std::string(kW34ClassConfig)},
         {"代码/main.static.e.txt", std::string(kW34ClassMain)},
         {"代码/甲.class.e.txt", std::string(kW34ClassUsed)},
         {"代码/乙.class.e.txt", std::string(kW34ClassUnused)},
         {"全局变量.e.txt",
          ".版本 2\n\n.全局变量 未用全局, 整数型\n"},
         {"常量.e.txt", ".版本 2\n\n.常量 未用常量, \"UNUSED\"\n"},
         {"自定义类型.e.txt",
          ".版本 2\n\n.数据类型 未用结构, , 未被引用的结构\n"
          ".成员 字段, 整数型\n"},
         {"DLL.e.txt",
          ".版本 2\n\n.DLL命令 未用DLL, 整数型, , \"kernel32.dll\", "
          "\"GetTickCount\"\n"}});
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    // 类裁剪明细（方法/类名）默认静默，显式打开 dump 校验。
    ScopedEnvValue prune_dump("ECXX_PRUNE_DUMP", "1");
    const auto result = run_cli({"exe", project, exe_path});
    if (result.code != 0) {
        remove_directory_tree(directory);
        return fail("w34 class: exe 失败 code=" +
                    std::to_string(result.code) + " err=" + result.err);
    }
    // R15-8 后：类无动态取址时只保留可达方法。甲 被用到，保留
    // 构造/析构 + 被调用；未调用 与 乙/未用子程序 一起被裁。
    // 总方法 = 1(启动) + 4(甲) + 1(乙) + 1(未用子程序) = 7，保留 4。
    status = expect_contains(result.out, "methods=4/7", "class keep reachable");
    if (status.ok()) {
        status = expect_contains(result.out, "types=1/3", "class types");
    }
    if (status.ok()) {
        status = expect_contains(result.out, "class_methods=3/5",
                                 "class method prune stats");
    }
    for (const std::string_view needle :
         {"方法 \"未用子程序\"", "方法 \"未调用\"", "类 \"乙\"",
          "常量 \"未用常量\"", "DLL 命令 \"未用DLL\"",
          "类型 \"未用结构\"", "全局变量 \"未用全局\""}) {
        if (!status.ok()) break;
        status = expect_contains(result.out, needle, "class prune report");
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string stdout_bytes;
        status = run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (status.ok() && (exit_code != 0 || stdout_bytes != "1\r\n")) {
            status = fail("w34 class: run exit=" +
                          std::to_string(exit_code) + " stdout=" +
                          w18_escape(stdout_bytes));
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 继承链：派生类 子 被使用；子 与基类 基 的全部方法都必须保留，
// 无关类 丙 整类裁剪。
constexpr std::string_view kW34ClassBase =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 基\n"
    ".程序集变量 基字段, 整数型\n"
    ".子程序 _初始化, , , 构造\n"
    "    基字段 ＝ 1\n"
    ".子程序 _销毁, , , 析构\n"
    "    基字段 ＝ 0\n"
    ".子程序 基方法甲, 整数型, , 被调用\n"
    "    返回 (基字段)\n"
    ".子程序 基方法乙, 整数型, , 未调用也必须保留\n"
    "    返回 (2)\n";

constexpr std::string_view kW34ClassDerived =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 子\n"
    ".继承 基\n"
    ".程序集变量 子字段, 整数型\n"
    ".子程序 _初始化, , , 构造\n"
    "    子字段 ＝ 3\n"
    ".子程序 _销毁, , , 析构\n"
    "    子字段 ＝ 0\n"
    ".子程序 子方法甲, 整数型, , 未调用也必须保留\n"
    "    返回 (4)\n"
    ".子程序 子方法乙, 整数型, 公开, 被调用\n"
    "    返回 (5)\n";

constexpr std::string_view kW34ClassOther =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 丙\n"
    ".子程序 丙方法, 整数型, , 无关类\n"
    "    返回 (6)\n";

constexpr std::string_view kW34ClassInheritMain =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 main, , W34 继承链整类保留\n"
    "\n"
    ".子程序 _启动子程序, 整数型, , 启动\n"
    "    .局部变量 s, 子\n"
    "    标准输出 (, 到文本 (s.子方法乙 ()) ＋ 字符 (10))\n"
    "    返回 (0)\n";

Status test_w34_class_keep_all_inherit() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("w34 inherit: 无法创建临时目录");
    const std::string project = common::path_join(directory, "project");
    const std::string exe_path = common::path_join(directory, "inherit.exe");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json", std::string(kW34ClassConfig)},
         {"代码/main.static.e.txt", std::string(kW34ClassInheritMain)},
         {"代码/基.class.e.txt", std::string(kW34ClassBase)},
         {"代码/子.class.e.txt", std::string(kW34ClassDerived)},
         {"代码/丙.class.e.txt", std::string(kW34ClassOther)}});
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    // 继承链裁剪明细（方法/类名）默认静默，显式打开 dump 校验。
    ScopedEnvValue prune_dump("ECXX_PRUNE_DUMP", "1");
    const auto result = run_cli({"exe", project, exe_path});
    if (result.code != 0) {
        remove_directory_tree(directory);
        return fail("w34 inherit: exe 失败 code=" +
                    std::to_string(result.code) + " err=" + result.err);
    }
    // R15-8 后：子 被用到 ⇒ 子及继承链 基 的构造/析构保留；启动只调
    // 子方法乙。基方法甲/乙、子方法甲、丙方法 均不可达被裁。
    // 基 4 + 子 4 + 启动 1 + 丙 1 = 10，保留 6（启动 + 两代 ctor/dtor + 子方法乙）。
    status = expect_contains(result.out, "methods=6/10", "inherit reachable");
    if (status.ok()) {
        status = expect_contains(result.out, "class_methods=5/9",
                                 "inherit class stats");
    }
    if (status.ok()) {
        status = expect_contains(result.out, "类 \"丙\"", "inherit prune");
    }
    for (const std::string_view needle :
         {"方法 \"丙方法\"", "方法 \"基方法甲\"", "方法 \"基方法乙\"",
          "方法 \"子方法甲\""}) {
        if (!status.ok()) break;
        status = expect_contains(result.out, needle, "inherit prune");
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string stdout_bytes;
        status = run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (status.ok() && (exit_code != 0 || stdout_bytes != "5\r\n")) {
            status = fail("w34 inherit: run exit=" +
                          std::to_string(exit_code) + " stdout=" +
                          w18_escape(stdout_bytes));
        }
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- R15-8：类无动态取址时按可达性裁剪类方法 ----------

Status run_r158_class_project(std::string_view name,
                              const std::vector<std::pair<std::string,
                                                          std::string>>& files,
                              int expected_exit, std::string_view expected_stdout,
                              std::string* out) {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("r15_prune_class: 无法创建临时目录");
    const std::string project = common::path_join(directory, "project");
    const std::string exe_path =
        common::path_join(directory, std::string(name) + ".exe");
    std::vector<std::pair<std::string, std::string>> all;
    all.emplace_back("配置.config.json",
                     "{\n"
                     "    \"程序类型\": 1,\n"
                     "    \"名称\": \"" + std::string(name) + "\",\n"
                     "    \"作者\": \"\",\n"
                     "    \"描述\": \"R15-8 类方法裁剪\",\n"
                     "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
                     "    \"支持库\": [\"krnln\", \"spec\"],\n"
                     "    \"模块\": []\n"
                     "}\n");
    all.insert(all.end(), files.begin(), files.end());
    Status status = w13b_write_project(project, all);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    // 裁剪明细（被裁方法名）默认静默，显式打开 dump 校验。
    ScopedEnvValue prune_dump("ECXX_PRUNE_DUMP", "1");
    const auto result = run_cli({"exe", project, exe_path});
    if (result.code != 0) {
        remove_directory_tree(directory);
        return fail("r15_prune_class " + std::string(name) +
                    ": exe 失败 code=" + std::to_string(result.code) +
                    " out=" + result.out + " err=" + result.err);
    }
    *out = result.out;
    int exit_code = -1;
    std::string stdout_bytes;
    status = run_executable_capture(exe_path, exit_code, stdout_bytes);
    if (status.ok() &&
        (exit_code != expected_exit || stdout_bytes != expected_stdout)) {
        status = fail("r15_prune_class " + std::string(name) +
                      ": run exit=" + std::to_string(exit_code) +
                      " stdout=" + w18_escape(stdout_bytes));
    }
    remove_directory_tree(directory);
    return status;
}

constexpr std::string_view kR158ClassBasicMain =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 main\n"
    ".子程序 _启动子程序, 整数型\n"
    "    .局部变量 a, 甲\n"
    "    标准输出 (, 到文本 (a.被调用 ()) ＋ 字符 (10))\n"
    "    返回 (0)\n";
constexpr std::string_view kR158ClassBasicClass =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 甲\n"
    ".程序集变量 计数, 整数型\n"
    ".子程序 _初始化\n"
    "    计数 ＝ 0\n"
    ".子程序 _销毁\n"
    "    计数 ＝ 0\n"
    ".子程序 被调用, 整数型, 公开\n"
    "    返回 (计数 ＋ 3)\n"
    ".子程序 未调用, 整数型\n"
    "    返回 (计数 ＋ 4)\n";

// 无动态取址：只保留构造/析构 + 被直接调用的方法；`未调用` 被裁。
Status test_r158_prune_class_basic() {
    std::string out;
    Status status = run_r158_class_project(
        "r158_basic",
        {{"代码/main.static.e.txt", std::string(kR158ClassBasicMain)},
         {"代码/甲.class.e.txt", std::string(kR158ClassBasicClass)}},
        0, "3\r\n", &out);
    if (!status.ok()) return status;
    if (out.find("methods=4/5") == std::string::npos) {
        return fail("r158_basic: 缺少 methods=4/5: " + out);
    }
    if (out.find("class_methods=3/4") == std::string::npos) {
        return fail("r158_basic: 缺少 class_methods=3/4: " + out);
    }
    if (out.find("方法 \"未调用\"") == std::string::npos) {
        return fail("r158_basic: 未调用 应被裁剪: " + out);
    }
    return {};
}

constexpr std::string_view kR158SubPtrMain =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 main\n"
    ".子程序 _启动子程序, 整数型\n"
    "    .局部变量 a, 甲\n"
    "    .局部变量 p, 整数型\n"
    "    p ＝ a.取地址 ()\n"
    "    .如果真 (p ≠ 0)\n"
    "        标准输出 (, \"1\" ＋ 字符 (10))\n"
    "    .如果真结束\n"
    "    返回 (0)\n";
constexpr std::string_view kR158SubPtrClass =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 甲\n"
    ".程序集变量 计数, 整数型\n"
    ".子程序 _初始化\n"
    "    计数 ＝ 0\n"
    ".子程序 _销毁\n"
    "    计数 ＝ 0\n"
    ".子程序 取地址, 整数型, 公开\n"
    "    返回 (到整数 (&方法乙))\n"
    ".子程序 方法乙, 整数型\n"
    "    返回 (22)\n";

// 类方法 SubPtr（&方法乙）：ECL 1.2.5.7 实测（2026-11-28，
// tmp/subptrprobe/cls_outside_pub 等）一律
//   错误(10063): 被取地址的子程序“方法乙”的参数 1 必须是基本数据类型，
//                且不能为字节集。
// （self 是参数 1，类内外/公开私有一致，不生成产物）。此前用例期待该类
// 整类保留，与 ECL 冲突；改用例为 10063 回归。类方法动态取址的 LinkPlan
// 整类保留覆盖由 raw 指针 helper 用例
// （test_r158_prune_class_dynamic_helper_keeps_all）保留。
Status test_r158_prune_class_subptr_keeps_all() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("r158_subptr: 无法创建临时目录");
    const std::string project = common::path_join(directory, "project");
    const std::string exe_path =
        common::path_join(directory, "r158_subptr.exe");
    std::vector<std::pair<std::string, std::string>> all;
    all.emplace_back("配置.config.json",
                     "{\n"
                     "    \"程序类型\": 1,\n"
                     "    \"名称\": \"r158_subptr\",\n"
                     "    \"作者\": \"\",\n"
                     "    \"描述\": \"R15-8 类方法取地址 10063\",\n"
                     "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
                     "    \"支持库\": [\"krnln\", \"spec\"],\n"
                     "    \"模块\": []\n"
                     "}\n");
    all.emplace_back("代码/main.static.e.txt", std::string(kR158SubPtrMain));
    all.emplace_back("代码/甲.class.e.txt", std::string(kR158SubPtrClass));
    Status status = w13b_write_project(project, all);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const auto result = run_cli({"exe", project, exe_path});
    remove_directory_tree(directory);
    if (result.code != 3) {
        return fail("r158_subptr: 类方法取地址应 rc=3，实际 " +
                    std::to_string(result.code) + " err=" + result.err);
    }
    if (result.err.find("ECL_10063") == std::string::npos) {
        return fail("r158_subptr: 缺少 ECL_10063: " + result.err);
    }
    return {};
}

constexpr std::string_view kR158HelperMain =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".支持库 spec\n"
    ".程序集 main\n"
    ".子程序 _启动子程序, 整数型\n"
    "    .局部变量 a, 甲\n"
    "    .局部变量 p, 整数型\n"
    "    p ＝ 取类方法地址 (取变量地址 (a), 2)\n"
    "    .如果真 (p ≠ 0)\n"
    "        标准输出 (, \"1\" ＋ 字符 (10))\n"
    "    .如果真结束\n"
    "    返回 (0)\n"
    "\n"
    ".子程序 取类方法地址, 整数型\n"
    "    .参数 this, 整数型\n"
    "    .参数 i, 整数型\n"
    "    .局部变量 方法, 整数型\n"
    "    置入代码 ({ 139, 77, 12, 139, 69, 8, 131, 233, 1, 139, 0, "
    "139, 0, 131, 192, 8, 139, 4, 136, 137, 69, 252 })\n"
    "    返回 (方法)\n";
constexpr std::string_view kR158HelperClass =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 甲\n"
    ".程序集变量 计数, 整数型\n"
    ".子程序 _初始化\n"
    "    计数 ＝ 0\n"
    ".子程序 _销毁\n"
    "    计数 ＝ 0\n"
    ".子程序 方法甲, 整数型\n"
    "    返回 (11)\n"
    ".子程序 方法乙, 整数型\n"
    "    返回 (22)\n";

// `取类方法地址`（内联汇编读 vtable）⇒ 目标类整类保留；槽地址非 0。
Status test_r158_prune_class_dynamic_helper_keeps_all() {
    std::string out;
    Status status = run_r158_class_project(
        "r158_helper",
        {{"代码/main.static.e.txt", std::string(kR158HelperMain)},
         {"代码/甲.class.e.txt", std::string(kR158HelperClass)}},
        0, "1\r\n", &out);
    if (!status.ok()) return status;
    if (out.find("methods=6/6") == std::string::npos) {
        return fail("r158_helper: 缺少 methods=6/6（整类保留）: " + out);
    }
    if (out.find("class_methods=4/4") == std::string::npos) {
        return fail("r158_helper: 缺少 class_methods=4/4: " + out);
    }
    if (out.find("dynamic_classes=1") == std::string::npos) {
        return fail("r158_helper: 缺少 dynamic_classes=1: " + out);
    }
    return {};
}

// B104/vtable：类持有 `对象`（COM）成员且 vtable 前三个用户槽是
// QueryInterface/AddRef/Release（伪造 IUnknown）时，`对象.清除` 会按
// COM ABI 外部调用这些私有槽；不能按 D2 裁成共享空桩，必须整类保留。
// 普通类（无该签名）仍按 D2 裁剪（r15_prune_class_basic）。
constexpr std::string_view kBD104ObjVtableMain =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".支持库 spec\n"
    ".程序集 main\n"
    ".子程序 _启动子程序, 整数型\n"
    "    .局部变量 a, 甲\n"
    "    标准输出 (, 到文本 (a.被调用 ()) ＋ 字符 (10))\n"
    "    返回 (0)\n";
constexpr std::string_view kBD104ObjVtableClass =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 甲\n"
    ".程序集变量 m_Object, 对象\n"
    ".子程序 _初始化\n"
    ".子程序 _销毁\n"
    ".子程序 QueryInterface, 整数型\n"
    ".参数 iid, 整数型\n"
    ".参数 ppv, 整数型, 参考\n"
    "    ppv ＝ 0\n"
    "    返回 (0)\n"
    ".子程序 AddRef, 整数型\n"
    "    返回 (1)\n"
    ".子程序 Release, 整数型\n"
    "    返回 (0)\n"
    ".子程序 被调用, 整数型, 公开\n"
    "    返回 (3)\n"
    ".子程序 未调用, 整数型\n"
    "    返回 (4)\n";

Status test_b104_object_vtable_keeps_private() {
    std::string out;
    Status status = run_r158_class_project(
        "b104_obj_vtable",
        {{"代码/main.static.e.txt", std::string(kBD104ObjVtableMain)},
         {"代码/甲.class.e.txt", std::string(kBD104ObjVtableClass)}},
        0, "3\r\n", &out);
    if (!status.ok()) return status;
    if (out.find("class_methods=7/7") == std::string::npos) {
        return fail("b104_obj_vtable: 伪造 IUnknown 类应整类保留"
                    "（class_methods=7/7）: " + out);
    }
    if (out.find("方法 \"未调用\"") != std::string::npos) {
        return fail("b104_obj_vtable: 私有 vtable 方法不应被裁: " + out);
    }
    return {};
}

// ---------- C24-7：Module/EPK 类方法可达性裁剪 ----------
//
// Module 模式默认保持整类保留；epk / link-image --module 显式开启
// prune_module_class_methods 后，只保留可达类方法，被裁槽由 codegen 用
// 共享 `xor eax,eax; xor edx,edx; ret N` 槽桩保持槽序。公开/导出类与
// 动态取址类仍整类保活。

Status r24_write_class_project(
    const std::string& directory, std::string_view name,
    const std::vector<std::pair<std::string, std::string>>& files) {
    const std::string project = common::path_join(directory, "project");
    std::vector<std::pair<std::string, std::string>> all;
    all.emplace_back("配置.config.json",
                     "{\n"
                     "    \"程序类型\": 1,\n"
                     "    \"名称\": \"" + std::string(name) + "\",\n"
                     "    \"作者\": \"\",\n"
                     "    \"描述\": \"C24-7 Module 类方法裁剪\",\n"
                     "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
                     "    \"支持库\": [\"krnln\"],\n"
                     "    \"模块\": []\n"
                     "}\n");
    all.insert(all.end(), files.begin(), files.end());
    return w13b_write_project(project, all);
}

Status r24_parse_class_project(
    std::string_view name,
    const std::vector<std::pair<std::string, std::string>>& files,
    ast::Program& program) {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("r24_module_class: 无法创建临时目录");
    Status status = r24_write_class_project(directory, name, files);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    status = w34_parse_project(common::path_join(directory, "project"),
                               program);
    remove_directory_tree(directory);
    return status;
}

std::uint32_t r24_assembly_tag(const ast::Program& program,
                               std::string_view name) {
    for (const ast::Assembly& assembly : program.assemblies) {
        if (ast::string_at(program, assembly.name) == name) return assembly.tag;
    }
    return 0;
}

Status r24_build_module_plan(const ast::Program& program, bool prune,
                             const std::unordered_set<std::uint32_t>* exported,
                             codegen::LinkPlan& plan) {
    codegen::LinkPlanOptions options;
    options.mode = codegen::LinkPlanMode::Module;
    options.prune_module_class_methods = prune;
    options.exported_class_tags = exported;
    auto planned = codegen::build_link_plan(program, options);
    if (!planned.ok()) return planned.status();
    plan = planned.take();
    return {};
}

bool r24_method_kept(const ast::Program& program,
                     const codegen::LinkPlan& plan, std::string_view owner,
                     std::string_view name) {
    const std::uint32_t owner_tag = r24_assembly_tag(program, owner);
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        const ast::Method& method = program.methods[i];
        if (method.owner != owner_tag) continue;
        if (ast::string_at(program, method.name) != name) continue;
        return plan.method_kept(i);
    }
    return false;
}

// Module+prune：`未调用` 被裁；构造/析构/被调用保留。prune=false
// （`ECXX_PRUNE_CLASS_METHODS=0` 同义）回退整类保留。
Status test_r24_module_prune_class_basic() {
    ast::Program program;
    Status status = r24_parse_class_project(
        "r24_basic",
        {{"代码/main.static.e.txt", std::string(kR158ClassBasicMain)},
         {"代码/甲.class.e.txt", std::string(kR158ClassBasicClass)}},
        program);
    if (!status.ok()) return status;
    codegen::LinkPlan plan;
    status = r24_build_module_plan(program, true, nullptr, plan);
    if (!status.ok()) return status;
    if (!plan.prune_class_methods) {
        return fail("r24_basic: Module+prune 未启用类裁剪");
    }
    if (plan.counts.methods != 5 || plan.counts.methods_kept != 4) {
        return fail("r24_basic: methods=" +
                    std::to_string(plan.counts.methods_kept) + "/" +
                    std::to_string(plan.counts.methods) + " != 4/5");
    }
    if (plan.counts.class_methods != 4 ||
        plan.counts.class_methods_kept != 3) {
        return fail("r24_basic: class_methods=" +
                    std::to_string(plan.counts.class_methods_kept) + "/" +
                    std::to_string(plan.counts.class_methods) + " != 3/4");
    }
    if (r24_method_kept(program, plan, "甲", "未调用")) {
        return fail("r24_basic: 未调用 不应被保留");
    }
    for (const std::string_view name : {"_初始化", "_销毁", "被调用"}) {
        if (!r24_method_kept(program, plan, "甲", name)) {
            return fail("r24_basic: " + std::string(name) + " 应被保留");
        }
    }
    // 回退：prune=false ⇒ 整类保留。
    codegen::LinkPlan whole;
    status = r24_build_module_plan(program, false, nullptr, whole);
    if (!status.ok()) return status;
    if (whole.counts.methods_kept != 5 ||
        whole.counts.class_methods_kept != 4) {
        return fail("r24_basic: prune=false 未整类保留 (" +
                    std::to_string(whole.counts.class_methods_kept) + "/4)");
    }
    // CLI：epk/link-image --module 默认 prune=module；`ECXX_PRUNE_CLASS_METHODS=0`
    // 回退整类保留（dump 的 class_methods 计数可区分）。
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("r24_basic: 无法创建临时目录");
    status = r24_write_class_project(
        directory, "r24_basic_cli",
        {{"代码/main.static.e.txt", std::string(kR158ClassBasicMain)},
         {"代码/甲.class.e.txt", std::string(kR158ClassBasicClass)}});
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string project = common::path_join(directory, "project");
    const std::string output = common::path_join(directory, "module.bin");
    const auto off_result = run_cli({"link-image", "--module", "--dump",
                                     project, output});
    _putenv("ECXX_PRUNE_CLASS_METHODS=0");
    const auto env_off_result = run_cli({"link-image", "--module", "--dump",
                                         project, output});
    _putenv("ECXX_PRUNE_CLASS_METHODS=");  // 清除（默认恢复 prune）
    remove_directory_tree(directory);
    if (off_result.code != 0 || env_off_result.code != 0) {
        return fail("r24_basic: link-image --module code=" +
                    std::to_string(off_result.code) + "/" +
                    std::to_string(env_off_result.code) + " err=" +
                    off_result.err + env_off_result.err);
    }
    if (off_result.out.find("prune=module") == std::string::npos ||
        off_result.out.find("class_methods=3/4") == std::string::npos) {
        return fail("r24_basic: 默认未按 Module 裁剪: " + off_result.out);
    }
    if (env_off_result.out.find("prune=off") == std::string::npos ||
        env_off_result.out.find("class_methods=4/4") == std::string::npos) {
        return fail("r24_basic: ECXX_PRUNE_CLASS_METHODS=0 未回退整类: " +
                    env_off_result.out);
    }
    return {};
}

// 公开类（attr&1）即使方法未被调用也整类保活：声明 `.ec` 的消费者会按
// 完整 vtable 调用，不能命中槽桩。
constexpr std::string_view kR24PublicClass =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 甲, 公开\n"
    ".程序集变量 计数, 整数型\n"
    ".子程序 _初始化\n"
    "    计数 ＝ 0\n"
    ".子程序 _销毁\n"
    "    计数 ＝ 0\n"
    ".子程序 被调用, 整数型, 公开\n"
    "    返回 (计数 ＋ 3)\n"
    ".子程序 未调用, 整数型\n"
    "    返回 (计数 ＋ 4)\n";

Status test_r24_module_prune_class_public_kept() {
    ast::Program program;
    Status status = r24_parse_class_project(
        "r24_public",
        {{"代码/main.static.e.txt", std::string(kR158ClassBasicMain)},
         {"代码/甲.class.e.txt", std::string(kR24PublicClass)}},
        program);
    if (!status.ok()) return status;
    const std::uint32_t tag = r24_assembly_tag(program, "甲");
    if (tag == 0 || (tag >> 24) != 0x49u) {
        return fail("r24_public: 类程序集 TAG 未绑定");
    }
    // 无源容器/无公开动作：回退 attr&1 的 0x49 类。
    const std::unordered_set<std::uint32_t> exported =
        writer::exported_class_tags(program, {});
    if (exported.find(tag) == exported.end()) {
        return fail("r24_public: exported_class_tags 未含公开类");
    }
    codegen::LinkPlan plan;
    status = r24_build_module_plan(program, true, &exported, plan);
    if (!status.ok()) return status;
    if (plan.counts.class_methods != 4 ||
        plan.counts.class_methods_kept != 4) {
        return fail("r24_public: class_methods=" +
                    std::to_string(plan.counts.class_methods_kept) + "/" +
                    std::to_string(plan.counts.class_methods) +
                    " != 4/4（公开类必须整类保留）");
    }
    if (!r24_method_kept(program, plan, "甲", "未调用")) {
        return fail("r24_public: 公开类的 未调用 被误裁");
    }
    return {};
}

// 动态取址类仍整类保留：槽指向真实方法而非桩。
// 2026-11-28：`&类方法` 已被 ECL 10063 拒绝（不再有合法源码），改用
// ECL 合法的运行期 helper `取类方法地址（取变量地址(a), N）` + 内联汇编
// 读取 vtable（kR158Helper*，与 r158 helper 用例同源）。
Status test_r24_epk_prune_class_dynamic_kept() {
    ast::Program program;
    Status status = r24_parse_class_project(
        "r24_dynamic",
        {{"代码/main.static.e.txt", std::string(kR158HelperMain)},
         {"代码/甲.class.e.txt", std::string(kR158HelperClass)}},
        program);
    if (!status.ok()) return status;
    codegen::LinkPlan plan;
    status = r24_build_module_plan(program, true, nullptr, plan);
    if (!status.ok()) return status;
    if (plan.dynamic_class_count == 0) {
        return fail("r24_dynamic: 未识别 SubPtr 动态取址类");
    }
    if (plan.counts.class_methods != 4 ||
        plan.counts.class_methods_kept != 4) {
        return fail("r24_dynamic: class_methods=" +
                    std::to_string(plan.counts.class_methods_kept) + "/" +
                    std::to_string(plan.counts.class_methods) +
                    " != 4/4（动态取址类必须整类保留）");
    }
    if (!r24_method_kept(program, plan, "甲", "方法乙")) {
        return fail("r24_dynamic: 动态取址类的 方法乙 被误裁");
    }
    return {};
}

// 0x500 类型别名：局部变量用旧导入 TAG（0x41000001）书写时，LinkPlan
// 必须沿 type_code_aliases 把真实类型（0x41000002）保留下来，否则 prune
// 后 codegen 无法注册别名/解析成员（接单 A 类缺口回归）。
Status test_w34_plan_type_alias_dep() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    ast::TypeDecl type;
    type.tag = 0x41000002u;
    type.name = builder.intern("数据类型_A");
    type.members = {0, 0};
    program.types.push_back(type);
    program.type_code_aliases.emplace_back(0x41000001u, 0x41000002u);

    ast::VarDecl local;
    local.tag = 0x25000001u;
    local.type = 0x41000001u;  // 旧别名
    local.name = builder.intern("v");
    program.vars.push_back(local);

    ast::Stmt empty;
    empty.kind = ast::StmtKind::Empty;
    const ast::StmtId empty_id = builder.add_stmt(empty);
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    const ast::StmtId block_id = builder.add_stmt(block);
    const ast::StmtId kids[1] = {empty_id};
    program.arena.stmts[block_id - 1].kids =
        builder.add_stmt_children(std::span<const ast::StmtId>(kids, 1));

    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = 0x04000001u;
    startup.owner = 0x09000001u;
    startup.body = block_id;
    startup.locals = {0, 1};
    program.methods.push_back(startup);
    ast::Assembly assembly;
    assembly.tag = 0x09000001u;
    assembly.name = builder.intern("程序集1");
    assembly.methods = {0, 1};
    program.assemblies.push_back(assembly);

    auto planned = codegen::build_link_plan(program);
    if (!planned.ok()) return planned.status();
    if (planned.value().keep_types.find(0x41000002u) ==
        planned.value().keep_types.end()) {
        return fail("w34 alias dep: 别名目标类型被裁掉");
    }
    return {};
}

// P1b：0x19 窗口程序集成员被 `窗口.程序集变量`（或残留 Member 形态）
// 引用时，LinkPlan 必须 keep 该变量的进程级数据槽；普通程序集成员不因
// Member 形态被误 keep（docs/reference/latest-window-props-plan.md §6 P1b）。
Status test_w34_plan_window_assembly_member_keep() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);

    ast::VarDecl window_member;
    window_member.tag = 0x15000001u;
    window_member.type = 0x80000004u;
    window_member.name = builder.intern("窗口变量");
    program.vars.push_back(window_member);
    ast::VarDecl normal_member;
    normal_member.tag = 0x25000001u;
    normal_member.type = 0x80000004u;
    normal_member.name = builder.intern("普通成员");
    program.vars.push_back(normal_member);

    ast::Assembly window_assembly;
    window_assembly.tag = 0x1908F06Cu;
    window_assembly.attr = 0x52000001u;
    window_assembly.name = builder.intern("窗口程序集");
    window_assembly.members = {0, 1};
    program.assemblies.push_back(window_assembly);
    ast::Assembly normal_assembly;
    normal_assembly.tag = 0x09000001u;
    normal_assembly.name = builder.intern("普通程序集");
    normal_assembly.members = {1, 1};
    normal_assembly.methods = {0, 1};
    program.assemblies.push_back(normal_assembly);

    const auto make_member_assign = [&builder](
                                        std::uint32_t member_tag,
                                        ast::StringId name) {
        ast::Ref base_ref;
        base_ref.kind = ast::RefKind::Variable;
        base_ref.tag = 0x52000001u;
        base_ref.bound = 1;
        const ast::RefId base_ref_id = builder.add_ref(base_ref);
        ast::Expr base;
        base.kind = ast::ExprKind::RefExpr;
        base.source = 0x1D;
        base.ref = base_ref_id;
        const ast::ExprId base_id = builder.add_expr(base);

        ast::Ref member_ref;
        member_ref.kind = ast::RefKind::Member;
        member_ref.tag = member_tag;
        member_ref.name = name;
        member_ref.bound = 1;
        const ast::RefId member_ref_id = builder.add_ref(member_ref);
        ast::Expr member;
        member.kind = ast::ExprKind::Member;
        member.expr_a = base_id;
        member.ref = member_ref_id;
        member.u32a = 0x52000001u;
        const ast::ExprId member_id = builder.add_expr(member);

        ast::Stmt assign;
        assign.kind = ast::StmtKind::Assign;
        assign.expr_a = member_id;
        return builder.add_stmt(assign);
    };
    const ast::StmtId assign_window =
        make_member_assign(0x15000001u, window_member.name);
    const ast::StmtId assign_normal =
        make_member_assign(0x25000001u, normal_member.name);

    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    const ast::StmtId block_id = builder.add_stmt(block);
    const ast::StmtId kids[2] = {assign_window, assign_normal};
    program.arena.stmts[block_id - 1].kids = builder.add_stmt_children(
        std::span<const ast::StmtId>(kids, 2));

    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = 0x04000001u;
    startup.owner = normal_assembly.tag;
    startup.body = block_id;
    program.methods.push_back(startup);

    auto planned = codegen::build_link_plan(program);
    if (!planned.ok()) return planned.status();
    const codegen::LinkPlan& plan = planned.value();
    if (plan.keep_data_vars.find(0x15000001u) == plan.keep_data_vars.end()) {
        return fail("w34 window asm member: 0x19 程序集成员被裁掉");
    }
    if (plan.keep_data_vars.find(0x25000001u) != plan.keep_data_vars.end()) {
        return fail("w34 window asm member: 普通程序集成员被误 keep");
    }
    return {};
}

// R20/D-9：内部 stub 承载类只认 `Assembly::internal_stub` 显式标志，
// 不再按 `__ecmod*` + `_xasm_` 名字启发式识别。构造两个 0x49 程序集：
// 用户类故意取相同名字形态（flag=false）不得被判内部；真正合成的
// （flag=true）必须命中；非 0x49 空间/未找到 TAG 仍返回 false。
Status test_r20_stub_class_flag() {
    constexpr const char* kLabel = "r20_stub_class_flag";
    ast::Program program;
    ast::AstBuilder builder(program.arena);

    ast::Assembly fake_user;
    fake_user.tag = 0x49000001u;
    fake_user.name = builder.intern("__ecmod1_xasm_FAKE");
    fake_user.internal_stub = false;
    program.assemblies.push_back(fake_user);

    ast::Assembly internal;
    internal.tag = 0x49000002u;
    internal.name = builder.intern("__ecmod1_xasm_00000247");
    internal.internal_stub = true;
    program.assemblies.push_back(internal);

    ast::Assembly flat_same_name;
    flat_same_name.tag = 0x09000001u;
    flat_same_name.name = builder.intern("__ecmod1_xasm_00000247");
    flat_same_name.internal_stub = true;  // 非 0x49 空间仍不得命中
    program.assemblies.push_back(flat_same_name);

    if (codegen::is_internal_stub_class(program, fake_user.tag)) {
        return fail(std::string(kLabel) +
                    ": 用户类（internal_stub=false）被误判为内部 stub");
    }
    if (!codegen::is_internal_stub_class(program, internal.tag)) {
        return fail(std::string(kLabel) +
                    ": 真正合成的内部 stub（internal_stub=true）未命中");
    }
    if (codegen::is_internal_stub_class(program, flat_same_name.tag)) {
        return fail(std::string(kLabel) +
                    ": 非 0x49 空间的同名程序集被误判为内部 stub");
    }
    if (codegen::is_internal_stub_class(program, 0x49000003u)) {
        return fail(std::string(kLabel) + ": 未找到的程序集 TAG 返回了 true");
    }
    return {};
}

// B104 + D1 + D2：Normal 模式不再把 `attr&8` 公开普通子程序当根（未调用
// 即裁），也不包含 0x0C 模块导入方法（excluded_method_tags）；0x49 类程序集
// 方法只在该类可达时保活（此处类 甲 未使用 ⇒ 整类裁）。显式导出/可达方法
// 不受影响。
constexpr std::string_view kB104Main =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".支持库 spec\n"
    ".程序集 main\n"
    ".子程序 _启动子程序, 整数型\n"
    "    返回 (可达方法 (1))\n"
    ".子程序 可达方法, 整数型\n"
    ".参数 x, 整数型\n"
    "    返回 (x)\n"
    ".子程序 未调用公开, 整数型, 公开\n"
    "    返回 (2)\n"
    ".子程序 被裁模块桩, 整数型, 公开\n"
    "    返回 (3)\n"
    ".子程序 显式导出, 整数型, 公开\n"
    "    返回 (4)\n";

constexpr std::string_view kB104Class =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 甲\n"
    ".子程序 未调用类公开, 整数型, 公开\n"
    "    返回 (5)\n";

std::size_t b104_method_index(const ast::Program& program,
                              std::string_view name) {
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        if (ast::string_at(program, program.methods[i].name) == name) return i;
    }
    return program.methods.size();
}

Status test_b104_normal_imported_root_prune() {
    ast::Program program;
    Status status = r24_parse_class_project(
        "b104_normal_roots",
        {{"代码/main.static.e.txt", std::string(kB104Main)},
         {"代码/甲.class.e.txt", std::string(kB104Class)}},
        program);
    if (!status.ok()) return status;
    const std::size_t reachable = b104_method_index(program, "可达方法");
    const std::size_t plain_public = b104_method_index(program, "未调用公开");
    const std::size_t imported = b104_method_index(program, "被裁模块桩");
    const std::size_t explicit_export = b104_method_index(program, "显式导出");
    const std::size_t class_public = b104_method_index(program, "未调用类公开");
    if (reachable == program.methods.size() ||
        plain_public == program.methods.size() ||
        imported == program.methods.size() ||
        explicit_export == program.methods.size() ||
        class_public == program.methods.size()) {
        return fail("b104_normal_roots: 方法查找失败");
    }
    std::vector<std::uint32_t> excluded = {program.methods[imported].tag};
    codegen::LinkPlanOptions options;
    options.mode = codegen::LinkPlanMode::Normal;
    options.excluded_method_tags = &excluded;
    options.explicit_exports = {program.methods[explicit_export].tag};
    auto planned = codegen::build_link_plan(program, options);
    if (!planned.ok()) return planned.status();
    const codegen::LinkPlan& plan = planned.value();
    if (!plan.method_kept(reachable)) {
        return fail("b104_normal_roots: 可达方法被误裁");
    }
    if (plan.method_kept(imported)) {
        return fail("b104_normal_roots: 0x0C 导入公开桩仍是根");
    }
    if (plan.method_kept(class_public)) {
        return fail("b104_normal_roots: 0x49 类公开方法仍是根");
    }
    if (!plan.method_kept(explicit_export)) {
        return fail("b104_normal_roots: 显式导出方法被误裁");
    }
    // D1（2026-12-01）：公开普通子程序不再无条件入根。ECL 普通 exe 对
    // 未调用的公开子程序同样裁剪（dce-exploration.md §1.2 b_dead_pub）。
    if (plan.method_kept(plain_public)) {
        return fail("b104_normal_roots: 未调用公开普通方法仍是根（D1 未生效）");
    }
    // D2（2026-12-01）：类 甲 不可达 ⇒ 整类裁，公开方法不再是根；不传
    // excluded 时也保持该口径（excluded 只影响 0x0C 导入桩）。
    codegen::LinkPlanOptions legacy;
    legacy.mode = codegen::LinkPlanMode::Normal;
    auto legacy_plan = codegen::build_link_plan(program, legacy);
    if (!legacy_plan.ok()) return legacy_plan.status();
    if (legacy_plan.value().method_kept(imported)) {
        return fail("b104_normal_roots: 未设 excluded 时公开普通方法仍是根");
    }
    if (legacy_plan.value().method_kept(plain_public)) {
        return fail("b104_normal_roots: 未设 excluded 时公开普通方法仍是根");
    }
    if (legacy_plan.value().method_kept(class_public)) {
        return fail("b104_normal_roots: 未用类的公开方法仍是根（D2 未生效）");
    }
    return {};
}

// D1（2026-12-01）：普通 exe 的公开普通子程序不再入根；DLL 静态/动态/
// 独立三通路把 `dll_export_specs`（公开导出集合）经 `explicit_exports`
// 入根，导出方法不得被 D1 误裁（--static DLL 依赖该机制）。
constexpr std::string_view kD1Main =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 main\n"
    ".子程序 _启动子程序, 整数型\n"
    "    返回 (0)\n"
    ".子程序 导出方法, 整数型, 公开\n"
    "    返回 (1)\n"
    ".子程序 未用公开, 整数型, 公开\n"
    "    返回 (2)\n";

Status test_d1_public_root_prune() {
    ast::Program program;
    Status status = r24_parse_class_project(
        "d1_public",
        {{"代码/main.static.e.txt", std::string(kD1Main)}}, program);
    if (!status.ok()) return status;
    const std::size_t startup = b104_method_index(program, "_启动子程序");
    const std::size_t exported = b104_method_index(program, "导出方法");
    const std::size_t unused = b104_method_index(program, "未用公开");
    if (startup == program.methods.size() ||
        exported == program.methods.size() || unused == program.methods.size()) {
        return fail("d1_public: 方法查找失败");
    }
    // 普通 exe（无显式导出）：两个公开方法都不是根，只保留启动闭包。
    codegen::LinkPlanOptions exe_options;
    exe_options.mode = codegen::LinkPlanMode::Normal;
    auto exe_plan = codegen::build_link_plan(program, exe_options);
    if (!exe_plan.ok()) return exe_plan.status();
    if (!exe_plan.value().method_kept(startup)) {
        return fail("d1_public: 启动方法被误裁");
    }
    if (exe_plan.value().method_kept(exported) ||
        exe_plan.value().method_kept(unused)) {
        return fail("d1_public: 普通 exe 未裁未调用公开方法");
    }
    // DLL 通路：导出集合经 explicit_exports 入根，只有导出方法保留。
    codegen::LinkPlanOptions dll_options;
    dll_options.mode = codegen::LinkPlanMode::Normal;
    dll_options.explicit_exports = {program.methods[exported].tag};
    auto dll_plan = codegen::build_link_plan(program, dll_options);
    if (!dll_plan.ok()) return dll_plan.status();
    if (!dll_plan.value().method_kept(exported)) {
        return fail("d1_public: 显式导出（DLL 导出表）方法被误裁");
    }
    if (dll_plan.value().method_kept(unused)) {
        return fail("d1_public: 非导出公开方法未被裁");
    }
    return {};
}

// D2（2026-12-01）：ECL 对完全不可达的类整类裁（含公开方法/类型）；对可达
// 类保留公开方法（即使未调用），裁掉未调用的私有方法。证据：
// docs/reference/dce-exploration.md §1.2 f_dead_class / j1 / j2 / j3。
constexpr std::string_view kD2Main =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 main\n"
    ".子程序 _启动子程序, 整数型\n"
    "    .局部变量 b, 乙\n"
    "    标准输出 (, 到文本 (b.被调用 ()) ＋ 字符 (10))\n"
    "    返回 (0)\n";

constexpr std::string_view kD2DeadClass =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 甲\n"
    ".子程序 死公开, 整数型, 公开\n"
    "    返回 (9)\n";

constexpr std::string_view kD2UsedClass =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 乙\n"
    ".程序集变量 m, 整数型\n"
    ".子程序 _初始化\n"
    "    m ＝ 1\n"
    ".子程序 被调用, 整数型, 公开\n"
    "    返回 (m)\n"
    ".子程序 未调用公开, 整数型, 公开\n"
    "    返回 (m ＋ 1)\n"
    ".子程序 未调用私有, 整数型\n"
    "    返回 (m ＋ 2)\n";

Status test_d2_public_class_methods() {
    ast::Program program;
    Status status = r24_parse_class_project(
        "d2_class_methods",
        {{"代码/main.static.e.txt", std::string(kD2Main)},
         {"代码/甲.class.e.txt", std::string(kD2DeadClass)},
         {"代码/乙.class.e.txt", std::string(kD2UsedClass)}},
        program);
    if (!status.ok()) return status;
    const std::uint32_t dead_tag = r24_assembly_tag(program, "甲");
    const std::uint32_t used_tag = r24_assembly_tag(program, "乙");
    if (dead_tag == 0 || used_tag == 0) {
        return fail("d2_class_methods: 类程序集 TAG 未绑定");
    }
    codegen::LinkPlanOptions options;
    options.mode = codegen::LinkPlanMode::Normal;
    auto planned = codegen::build_link_plan(program, options);
    if (!planned.ok()) return planned.status();
    const codegen::LinkPlan& plan = planned.value();
    // 未用类：整类裁（方法 + 类型都不保留）。
    if (r24_method_kept(program, plan, "甲", "死公开")) {
        return fail("d2_class_methods: 未用类的公开方法仍被保留（D2 未生效）");
    }
    if (plan.keep_types.find(dead_tag) != plan.keep_types.end()) {
        return fail("d2_class_methods: 未用类类型仍被保留（应整类裁）");
    }
    // 已用类：保留公开（即使未调用）、构造/析构与调用图方法；裁未调用私有。
    if (plan.keep_types.find(used_tag) == plan.keep_types.end()) {
        return fail("d2_class_methods: 已用类类型被误裁");
    }
    if (!r24_method_kept(program, plan, "乙", "被调用")) {
        return fail("d2_class_methods: 已用类的被调用方法被误裁");
    }
    if (!r24_method_kept(program, plan, "乙", "_初始化")) {
        return fail("d2_class_methods: 已用类的 _初始化 被误裁");
    }
    if (!r24_method_kept(program, plan, "乙", "未调用公开")) {
        return fail("d2_class_methods: 已用类的公开方法被误裁（应保留）");
    }
    if (r24_method_kept(program, plan, "乙", "未调用私有")) {
        return fail("d2_class_methods: 已用类的未调用私有方法未被裁");
    }
    return {};
}

// B104/T6：合成启动（无显式 `_启动子程序` 的窗口工程）不再无条件把
// 模块侧全局作为生命周期根。未被可达代码引用的模块全局被裁；被可达
// 方法引用的模块全局与本工程自有全局保留。`imported_global_tags` 为空
// 时完全回退旧行为。
constexpr std::string_view kB104LifecycleMain =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 main\n"
    ".子程序 读取可达全局, 整数型\n"
    "    可达全局 ＝ 可达全局 ＋ 1\n"
    "    返回 (可达全局)\n";

constexpr std::string_view kB104LifecycleGlobals =
    ".版本 2\n"
    "\n"
    ".全局变量 可达全局, 整数型\n"
    ".全局变量 不可达全局, 整数型\n"
    ".全局变量 本工程全局, 整数型\n";

std::uint32_t b104_var_tag(const ast::Program& program,
                           std::string_view name) {
    for (const ast::VarDecl& var : program.vars) {
        if (ast::string_at(program, var.name) == name) return var.tag;
    }
    return 0;
}

Status test_b104_module_global_lifecycle_prune() {
    ast::Program program;
    if (auto status = r24_parse_class_project(
            "b104_module_global_lifecycle",
            {{"代码/main.static.e.txt", std::string(kB104LifecycleMain)},
             {"全局变量.e.txt", std::string(kB104LifecycleGlobals)}},
            program);
        !status.ok()) {
        return status;
    }
    const std::uint32_t reachable = b104_var_tag(program, "可达全局");
    const std::uint32_t unreachable = b104_var_tag(program, "不可达全局");
    const std::uint32_t own = b104_var_tag(program, "本工程全局");
    const std::size_t reader = b104_method_index(program, "读取可达全局");
    if (reachable == 0 || unreachable == 0 || own == 0 ||
        reader == program.methods.size()) {
        return fail("b104_module_global_lifecycle: 解析/绑定失败");
    }
    // 无 `_启动子程序` + window_image ⇒ 合成启动路径（add_synthetic_
    // lifecycle_roots 生效）。显式导出让读取方法可达，从而引用可达全局。
    window::WindowImage window_image;
    window_image.has_window = true;
    std::unordered_set<std::uint32_t> imported = {reachable, unreachable};
    codegen::LinkPlanOptions options;
    options.mode = codegen::LinkPlanMode::Normal;
    options.window_image = &window_image;
    options.explicit_exports = {program.methods[reader].tag};
    options.imported_global_tags = &imported;
    auto planned = codegen::build_link_plan(program, options);
    if (!planned.ok()) return planned.status();
    const codegen::LinkPlan& plan = planned.value();
    if (!plan.global_kept(reachable)) {
        return fail("b104_module_global_lifecycle: 可达模块全局被误裁");
    }
    if (!plan.global_kept(own)) {
        return fail("b104_module_global_lifecycle: 本工程全局被误裁");
    }
    if (plan.global_kept(unreachable)) {
        return fail("b104_module_global_lifecycle: 不可达模块全局仍是根");
    }
    if (plan.keep_data_vars.find(unreachable) != plan.keep_data_vars.end()) {
        return fail("b104_module_global_lifecycle: 不可达模块全局仍占数据槽");
    }
    if (plan.counts.globals != 3 || plan.counts.globals_kept != 2) {
        return fail("b104_module_global_lifecycle: globals=" +
                    std::to_string(plan.counts.globals_kept) + "/" +
                    std::to_string(plan.counts.globals));
    }
    bool skipped_root = false;
    std::string roots_dump;
    for (const std::string& root : plan.roots) {
        roots_dump += "[" + root + "]";
        if (root.find("不无条件保根 2 个") != std::string::npos) {
            skipped_root = true;
        }
    }
    if (!skipped_root) {
        return fail("b104_module_global_lifecycle: 缺少裁剪诊断根 roots=" +
                    roots_dump);
    }
    // 回退口径：不传 imported_global_tags 时恢复旧行为（全部保根）。
    codegen::LinkPlanOptions legacy = options;
    legacy.imported_global_tags = nullptr;
    auto legacy_plan = codegen::build_link_plan(program, legacy);
    if (!legacy_plan.ok()) return legacy_plan.status();
    if (!legacy_plan.value().global_kept(unreachable)) {
        return fail("b104_module_global_lifecycle: 未设集合时旧行为被改变");
    }
    if (legacy_plan.value().counts.globals_kept != 3) {
        return fail("b104_module_global_lifecycle: 回退 globals=" +
                    std::to_string(
                        legacy_plan.value().counts.globals_kept) +
                    "（期望 3）");
    }
    return {};
}

// B104/T6：`ECXX_MODULE_STARTUP=0` 只做体积 A/B：默认（未设置）时模块
// 启动方法作为显式根并在启动桩调用（受控 ECL 实验证明普通模块会调用）；
// 设为 0 时既不保根也不调用。用 r19 global_collision（模块启动打印 5、
// 消费者启动打印 0）验证：默认 stdout="50"，开关关闭后 stdout="0"。
Status test_b104_module_startup_switch() {
    const std::string fixture = common::path_join(
        w13b_repo_root(), "tests/fixtures/r19-tag-collision/global_collision.e");
    if (!common::path_exists(fixture)) {
        return fail("b104_module_startup_switch: 缺少 fixture");
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b104_module_startup_switch: 临时目录失败");
    }
    // 产物名避开 `default.exe`：本机安全软件会使其在无窗口/文件句柄
    // 上下文以 -1 静默退出（同字节改名后正常），与产品逻辑无关。
    const std::string default_exe =
        common::path_join(directory, "b104_startup_default.exe");
    const std::string off_exe =
        common::path_join(directory, "b104_startup_off.exe");
    _putenv("ECXX_MODULE_STARTUP=");  // 清除（默认开启）
    const CliResult default_build = run_cli({"exe", fixture, default_exe});
    _putenv("ECXX_MODULE_STARTUP=0");
    const CliResult off_build = run_cli({"exe", fixture, off_exe});
    _putenv("ECXX_MODULE_STARTUP=");  // 恢复默认，避免污染后续用例
    if (default_build.code != 0 || off_build.code != 0) {
        remove_directory_tree(directory);
        return fail("b104_module_startup_switch: build default=" +
                    std::to_string(default_build.code) + " off=" +
                    std::to_string(off_build.code) + " err=" +
                    default_build.err + off_build.err);
    }
    int default_exit = 0;
    int off_exit = 0;
    std::string default_out;
    std::string off_out;
    Status status =
        run_executable_capture(default_exe, default_exit, default_out);
    if (status.ok()) {
        status = run_executable_capture(off_exe, off_exit, off_out);
    }
    if (status.ok()) {
        if (default_exit != 0 || off_exit != 0) {
            status = fail("b104_module_startup_switch: exit default=" +
                          std::to_string(default_exit) + " off=" +
                          std::to_string(off_exit) + " default_out=" +
                          w18_escape(default_out) + " off_out=" +
                          w18_escape(off_out));
        } else if (default_out != "50" && default_out != "50\r\n") {
            status = fail("b104_module_startup_switch: 默认 stdout=" +
                          w18_escape(default_out) + "（期望 50）");
        } else if (off_out != "0" && off_out != "0\r\n") {
            status = fail("b104_module_startup_switch: 关闭后 stdout=" +
                          w18_escape(off_out) + "（期望 0）");
        } else {
            const auto default_size = common::file_size(default_exe);
            const auto off_size = common::file_size(off_exe);
            if (!default_size.ok() || !off_size.ok()) {
                status = fail("b104_module_startup_switch: 无法读取产物大小");
            } else if (default_size.value() <= off_size.value()) {
                status = fail(
                    "b104_module_startup_switch: 关闭后产物未变小");
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 普通编译默认安静：不打印 prune root/removed 明细；ECXX_PRUNE_DUMP=1
// 才恢复原有明细（root/removed/其余 N 条），短汇总 `prune=on` 始终保留。
Status test_prune_dump_switch() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("prune_dump: 无法创建临时目录");
    const std::string project = common::path_join(directory, "project");
    const std::string quiet_exe = common::path_join(directory, "quiet.exe");
    const std::string dump_exe = common::path_join(directory, "dump.exe");
    if (auto status = w34_write_project(project); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    {
        const auto quiet = run_cli({"exe", project, quiet_exe});
        if (quiet.code != 0) {
            remove_directory_tree(directory);
            return fail("prune_dump: 默认编译失败 code=" +
                        std::to_string(quiet.code) + " err=" + quiet.err);
        }
        if (quiet.out.find("exe: prune=on") == std::string::npos) {
            remove_directory_tree(directory);
            return fail("prune_dump: 缺少 prune=on 汇总: " + quiet.out);
        }
        if (quiet.out.find("exe: prune root:") != std::string::npos ||
            quiet.out.find("exe: prune removed:") != std::string::npos) {
            remove_directory_tree(directory);
            return fail("prune_dump: 默认 stdout 不应含 prune 明细");
        }
    }
    {
        ScopedEnvValue prune_dump("ECXX_PRUNE_DUMP", "1");
        const auto dump = run_cli({"exe", project, dump_exe});
        if (dump.code != 0) {
            remove_directory_tree(directory);
            return fail("prune_dump: ECXX_PRUNE_DUMP=1 编译失败 code=" +
                        std::to_string(dump.code) + " err=" + dump.err);
        }
        for (const std::string_view needle :
             {"exe: prune root:", "exe: prune removed:", "未用私有"}) {
            if (dump.out.find(needle) == std::string::npos) {
                remove_directory_tree(directory);
                return fail("prune_dump: ECXX_PRUNE_DUMP=1 缺少 " +
                            std::string(needle));
            }
        }
    }
    remove_directory_tree(directory);
    return {};
}

constexpr TestCase kW34Tests[] = {
    {"prune_dump_switch", TestGroup::kCodegen, &test_prune_dump_switch},
    {"plan_window_assembly_member", TestGroup::kCodegen,
     &test_w34_plan_window_assembly_member_keep},
    {"r20_stub_class_flag", TestGroup::kCodegen, &test_r20_stub_class_flag},
    {"plan_synth", TestGroup::kCodegen, &test_w34_plan_synth},
    {"plan_type_alias_dep", TestGroup::kCodegen,
     &test_w34_plan_type_alias_dep},
    {"r15_prune_class_basic", TestGroup::kCodegen,
     &test_r158_prune_class_basic},
    {"r15_prune_class_subptr", TestGroup::kCodegen,
     &test_r158_prune_class_subptr_keeps_all},
    {"r15_prune_class_dynamic_helper", TestGroup::kCodegen,
     &test_r158_prune_class_dynamic_helper_keeps_all},
    {"b104_object_vtable_keeps_private", TestGroup::kCodegen,
     &test_b104_object_vtable_keeps_private},
    {"r24_module_prune_class_basic", TestGroup::kCodegen,
     &test_r24_module_prune_class_basic},
    {"r24_module_prune_class_public_kept", TestGroup::kCodegen,
     &test_r24_module_prune_class_public_kept},
    {"r24_epk_prune_class_dynamic_kept", TestGroup::kCodegen,
     &test_r24_epk_prune_class_dynamic_kept},
    {"b104_normal_imported_root_prune", TestGroup::kCodegen,
     &test_b104_normal_imported_root_prune},
    {"d1_public_root_prune", TestGroup::kCodegen,
     &test_d1_public_root_prune},
    {"d2_public_class_methods", TestGroup::kCodegen,
     &test_d2_public_class_methods},
    {"b104_module_global_lifecycle", TestGroup::kCodegen,
     &test_b104_module_global_lifecycle_prune},
    {"b104_module_startup_switch", TestGroup::kCodegen,
     &test_b104_module_startup_switch, true},
    {"compile_compare", TestGroup::kCodegen, &test_w34_compile_compare, true},
    {"h1_ecl", TestGroup::kCodegen, &test_w34_h1_ecl, true},
    {"plan_perf_3_86m", TestGroup::kCodegen, &test_w34_plan_perf, true},
    {"w34_class_keep_all", TestGroup::kCodegen, &test_w34_class_keep_all,
     true},
    {"w34_class_keep_all_inherit", TestGroup::kCodegen,
     &test_w34_class_keep_all_inherit, true},
};

}  // namespace

void RegisterW34Tests(TestRegistry& registry) {
    registry.add("W34", kW34Tests);
}

}  // namespace detail
}  // namespace ecxx::cli
