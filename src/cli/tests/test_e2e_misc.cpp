// ecxx — test_e2e_misc.cpp t2e/W30/W39/backlog/W58/LINUX
// 批 51：自 src/cli/tests/test_e2e.cpp 纯移动拆分；测试名/注册顺序/full_only 不变。
#include "cli/tests/test_internal.h"

namespace ecxx::cli {
namespace detail {

// ---------- t2e 0x0C/0x0F 模块记录 ----------


// Windows FILETIME（100ns since 1601-01-01 UTC），与 writer 写入口径一致。
namespace {
Status t2e_module_file_time(std::string_view path, std::uint64_t* file_time) {
    auto wide = common::utf8_to_wide(path);
    if (!wide.ok()) return wide.status();
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (GetFileAttributesExW(wide.value().c_str(), GetFileExInfoStandard,
                             &info) == 0) {
        return fail("t2e_module_record: GetFileAttributesExW 失败");
    }
    *file_time =
        (static_cast<std::uint64_t>(info.ftLastWriteTime.dwHighDateTime)
         << 32) |
        static_cast<std::uint64_t>(info.ftLastWriteTime.dwLowDateTime);
    return {};
}
}  // namespace

// 把 tests/fixtures/t2e-module-record 下的文本工程复制到临时目录。
// 配置里的 `"模块": ["c9fix.ec"]` 是工程内相对路径，保证产物可复现。
namespace {
Status t2e_module_write_fixture_project(const std::string& project) {
    const std::string root = w16_repo_root();
    if (root.empty()) return fail("t2e_module_record: 找不到仓库根目录");
    const std::string fixture = common::path_join(
        root, common::path_join("tests", common::path_join(
                                             "fixtures",
                                             "t2e-module-record")));
    for (const char* relative :
         {"配置.config.json", "代码\\程序集1.static.e.txt"}) {
        auto bytes =
            common::read_all(common::path_join(fixture, relative));
        if (!bytes.ok()) {
            return fail(std::string("t2e_module_record: 缺少 fixture ") +
                        relative);
        }
        if (auto status = w19_write_file(
                common::path_join(project, relative),
                std::string(bytes.value().begin(), bytes.value().end()));
            !status.ok()) {
            return status;
        }
    }
    return {};
}
}  // namespace

// 生成声明 .ec + EPK，并把 .ec 放入消费者工程目录（相对路径命中）。
namespace {
Status t2e_module_build_inputs(const std::string& directory,
                               const std::string& project,
                               std::string* declaration_path,
                               std::string* epk_path) {
    std::string declaration;
    std::string epk;
    if (auto status = w54_build_module_epk(
            directory, "c9fix", w57_c9fix_module_code(), std::string(),
            std::string(), &epk, &declaration);
        !status.ok()) {
        return status;
    }
    auto bytes = common::read_all(declaration);
    if (!bytes.ok()) return bytes.status();
    if (auto status = common::write_all(
            common::path_join(project, "c9fix.ec"), bytes.value());
        !status.ok()) {
        return status;
    }
    *declaration_path = common::path_join(project, "c9fix.ec");
    *epk_path = epk;
    return {};
}
}  // namespace

namespace {
const container::SegmentHeader* t2e_find_segment(
    const container::Container& parsed, std::uint32_t type_tag) {
    for (const container::SegmentHeader& segment : parsed.segments()) {
        if (segment.type_tag == type_tag) return &segment;
    }
    return nullptr;
}
}  // namespace

// C19-1：复制 t2e 告警样本到临时工程。positive（r19-t2e-warn）含模块类
// 消费者；negative（r19-t2e-warn-nomod）是同一代码但 `模块` 为空。
namespace {
Status r19_copy_t2e_warning_fixture(const std::string& fixture_name,
                                    const std::string& project) {
    const std::string root = w16_repo_root();
    if (root.empty()) return fail("r19_t2e_warn: 找不到仓库根目录");
    const std::string fixture = common::path_join(
        root, common::path_join("tests", common::path_join(
                                             "fixtures", fixture_name)));
    for (const char* relative :
         {"配置.config.json", "代码\\程序集1.static.e.txt",
          "代码\\类_派生.class.e.txt"}) {
        const std::string path = common::path_join(fixture, relative);
        if (!common::path_exists(path)) {
            if (std::string(relative).find("类_派生") != std::string::npos) {
                continue;  // 负例没有类文件
            }
            return fail("r19_t2e_warn: 缺少 fixture " + std::string(relative));
        }
        auto bytes = common::read_all(path);
        if (!bytes.ok()) return fail("r19_t2e_warn: 读取 fixture 失败");
        if (auto status = w19_write_file(
                common::path_join(project, relative),
                std::string(bytes.value().begin(), bytes.value().end()));
            !status.ok()) {
            return status;
        }
    }
    return {};
}
}  // namespace

// C19-1：生成模块类 `加法类`（公开类 + 公开方法 `加法`）的声明 .ec。
namespace {
Status r19_build_module_class(const std::string& directory,
                              std::string* declaration_path) {
    const std::string project = common::path_join(directory, "r19mod");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"r19mod\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    if (auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        !status.ok()) {
        return status;
    }
    const char* module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n";
    if (auto status = w54_write_source(
            project, common::path_join("代码", "程序集1.static.e.txt"),
            module_code);
        !status.ok()) {
        return status;
    }
    const char* class_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 加法类, 公开\n"
        ".子程序 加法, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n";
    if (auto status = w54_write_source(
            project, common::path_join("代码", "加法类.class.e.txt"),
            class_code);
        !status.ok()) {
        return status;
    }
    // 用 `ec` 而非 `epk`：EPK 会按可达性裁剪未引用的公开类，而这里需要
    // 声明 .ec 保留公开类 `加法类` 供消费者导入。
    *declaration_path = common::path_join(directory, "r19mod.ec");
    const CliResult built = run_cli({"ec", project, *declaration_path});
    if (built.code != 0) {
        return fail("r19_t2e_warn: ec exit=" +
                    std::to_string(built.code) + " err=" + built.err);
    }
    return {};
}
}  // namespace


// t2e 段表含 0x0C/0x0F；解析回的模块字段（名称/相对路径/大小/FILETIME/
// TAG 空间）与声明 .ec 及导入分配一致。默认自测不链接、不跑 ECL。
Status test_t2e_module_records() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("t2e_module_record: 临时目录失败");
    const std::string project = common::path_join(directory, "cons");
    const std::string output = common::path_join(project, "cons.e");
    Status status;
    std::string declaration;
    std::string epk;
    do {
        status = t2e_module_write_fixture_project(project);
        if (!status.ok()) break;
        status =
            t2e_module_build_inputs(directory, project, &declaration, &epk);
        if (!status.ok()) break;
        const CliResult t2e = run_cli({"t2e", project, output});
        if (t2e.code != 0) {
            status = fail("t2e_module_record: t2e exit=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
            break;
        }
        container::Container parsed;
        if (auto parsed_status = parsed.parse_file(output);
            !parsed_status.ok()) {
            status = parsed_status;
            break;
        }
        const container::SegmentHeader* module_segment =
            t2e_find_segment(parsed, model::kModuleSegmentTag);
        const container::SegmentHeader* module2_segment =
            t2e_find_segment(parsed, model::kModule2SegmentTag);
        if (module_segment == nullptr || module2_segment == nullptr) {
            status = fail("t2e_module_record: 缺少 0x0C/0x0F 段");
            break;
        }
        const model::ModuleInfo info = model::parse_module_info(parsed);
        if (!info.issues.empty()) {
            status = fail("t2e_module_record: 段解析 issue=" +
                          std::to_string(info.issues.size()));
            break;
        }
        if (info.modules.modules.size() != 1) {
            status = fail("t2e_module_record: 模块数=" +
                          std::to_string(info.modules.modules.size()));
            break;
        }
        const model::ModuleRecord& module = info.modules.modules[0];
        auto ec_bytes = common::read_all(declaration);
        if (!ec_bytes.ok()) {
            status = ec_bytes.status();
            break;
        }
        std::uint64_t expected_time = 0;
        if (auto stamp = t2e_module_file_time(declaration, &expected_time);
            !stamp.ok()) {
            status = stamp;
            break;
        }
        if (module.marker != 2 ||
            module.name != "c9fix" ||
            module.path != "c9fix.ec" ||
            module.file_size != ec_bytes.value().size() ||
            module.file_time != expected_time) {
            status = fail(
                "t2e_module_record: 记录字段不符 name=" + module.name +
                " path=" + module.path +
                " size=" + std::to_string(module.file_size) + "/" +
                std::to_string(ec_bytes.value().size()) +
                " time=" + std::to_string(module.file_time) + "/" +
                std::to_string(expected_time) + " marker=" +
                std::to_string(module.marker));
            break;
        }
        bool has_method_space = false;
        bool has_assembly_space = false;
        for (const model::ModuleSpace& space : module.spaces) {
            if (space.count == 0) {
                status = fail("t2e_module_record: 空间计数为 0 tag=" +
                              w12_hex(space.tag));
                break;
            }
            if ((space.tag >> 24) == 0x04u) has_method_space = true;
            if ((space.tag >> 24) == 0x09u) has_assembly_space = true;
        }
        if (!status.ok()) break;
        // 非严格 t2e 只写公开声明符号区间，但必须显式登记平坦程序集
        // 0x09（黄金 `调用epk.e` 的 `0x09…:1`）：否则 IDE 按 0x0C 判定
        // 归属时会把隐藏临时程序集的方法显示成工程项。
        if (!has_method_space) {
            status = fail("t2e_module_record: TAG 空间缺少 0x04");
            break;
        }
        if (!has_assembly_space) {
            status = fail("t2e_module_record: 0x0C 缺少平坦程序集 0x09");
            break;
        }
        if (info.modules2.modules.size() != 1 ||
            info.modules2.modules[0].value0 != 0 ||
            info.modules2.modules[0].value1 != 0) {
            status = fail("t2e_module_record: 0x0F 模块记录不为 8B 0");
            break;
        }
        if (module2_segment->data_length != 4 + 8) {
            status = fail("t2e_module_record: 0x0F 长度=" +
                          std::to_string(module2_segment->data_length));
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}


// t2e 消费者 `.e` 的“导入模块”标注（t2e-module-inline-ide.md）：
// 1) 默认 t2e 给每个模块程序集（含 0x09 平坦程序集）写 0x0B action=2，
//    否则 IDE 会把模块声明桩当成本工程子程序显示；
// 2) --module-decls 的 ec_fallback 声明节点随后被 strip 删除，0x0B 不得
//    留下指向已删除程序集的悬空记录。
Status test_t2e_module_public_actions() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("t2e_module_public_actions: 临时目录失败");
    }
    const std::string project = common::path_join(directory, "cons");
    const std::string output = common::path_join(project, "cons.e");
    Status status;
    std::string declaration;
    std::string epk;
    do {
        status = t2e_module_write_fixture_project(project);
        if (!status.ok()) break;
        status =
            t2e_module_build_inputs(directory, project, &declaration, &epk);
        if (!status.ok()) break;
        const CliResult t2e = run_cli({"t2e", project, output});
        if (t2e.code != 0) {
            status = fail("t2e_module_public_actions: t2e exit=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
            break;
        }
        container::Container parsed;
        if (auto parsed_status = parsed.parse_file(output);
            !parsed_status.ok()) {
            status = parsed_status;
            break;
        }
        const model::ModuleInfo info = model::parse_module_info(parsed);
        if (!info.issues.empty() || info.modules.modules.size() != 1) {
            status = fail("t2e_module_public_actions: 模块段解析失败");
            break;
        }
        const model::ModuleRecord& module = info.modules.modules[0];
        std::uint32_t flat_tag = 0;
        for (const model::ModuleSpace& space : module.spaces) {
            if ((space.tag >> 24) == 0x09u) flat_tag = space.tag;
        }
        if (flat_tag == 0) {
            status = fail("t2e_module_public_actions: 0x0C 缺少 0x09 平坦程序集");
            break;
        }
        // 本 fixture 的模块只有一个平坦公开方法：0x0B 恰好 1 条 action=2，
        // TAG 指向 0x0C 里的平坦程序集。
        if (!info.has_public_actions || info.public_actions.size() != 1 ||
            info.public_actions[0].tag != flat_tag ||
            info.public_actions[0].action != 2) {
            status = fail(
                "t2e_module_public_actions: 0x0B 模块程序集 action=2 不符 "
                "count=" +
                std::to_string(info.public_actions.size()) +
                " tag=" +
                (info.public_actions.empty()
                     ? std::string("-")
                     : w12_hex(info.public_actions[0].tag)) +
                " action=" +
                (info.public_actions.empty()
                     ? std::string("-")
                     : std::to_string(info.public_actions[0].action)));
            break;
        }
        // --module-decls 同样保留导入模块的公开声明桩与 0x0C 区间，
        // 因此也必须给模块程序集写 0x0B action=2（与默认消费者一致）。
        const std::string decls_output =
            common::path_join(project, "cons_decls.e");
        const CliResult decls =
            run_cli({"t2e", project, decls_output, "--module-decls"});
        if (decls.code != 0) {
            status = fail("t2e_module_public_actions: --module-decls exit=" +
                          std::to_string(decls.code) + " err=" + decls.err);
            break;
        }
        container::Container decls_parsed;
        if (auto parsed_status = decls_parsed.parse_file(decls_output);
            !parsed_status.ok()) {
            status = parsed_status;
            break;
        }
        const model::ModuleInfo decls_info =
            model::parse_module_info(decls_parsed);
        std::uint32_t decls_flat_tag = 0;
        for (const model::ModuleRecord& record :
             decls_info.modules.modules) {
            for (const model::ModuleSpace& space : record.spaces) {
                if ((space.tag >> 24) == 0x09u) decls_flat_tag = space.tag;
            }
        }
        if (decls_flat_tag == 0 ||
            !decls_info.has_public_actions ||
            decls_info.public_actions.size() != 1 ||
            decls_info.public_actions[0].tag != decls_flat_tag ||
            decls_info.public_actions[0].action != 2) {
            status = fail("t2e_module_public_actions: --module-decls 0x0B "
                          "模块程序集 action=2 不符");
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// t2e 产物分别交给 ECL 与 ecxx --epk-dispatch，运行输出必须一致：
// LOAD=真 ADD=5。ECL 缺失时跳过（返回成功）。仅 --full 运行。
Status test_t2e_module_records_run() {
    const std::string ecl = w27d2_ecl_path();
    const std::string epath = w27d2_epath();
    const bool have_ecl =
        !ecl.empty() && common::path_exists(ecl) && common::path_exists(epath);
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("t2e_module_run: 临时目录失败");
    const std::string project = common::path_join(directory, "cons");
    const std::string e_path = common::path_join(project, "cons.e");
    const std::string ecxx_exe = common::path_join(directory, "ecxx_cons.exe");
    Status status;
    std::string declaration;
    std::string epk;
    do {
        status = t2e_module_write_fixture_project(project);
        if (!status.ok()) break;
        status =
            t2e_module_build_inputs(directory, project, &declaration, &epk);
        if (!status.ok()) break;
        std::string epk_slashes = epk;
        for (char& ch : epk_slashes) {
            if (ch == '\\') ch = '/';
        }
        // 消费者：先载入 EPK，再调用模块公开方法。
        const std::string code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 程序集1\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 data, 字节集\n"
            ".局部变量 ok, 逻辑型\n"
            "    data ＝ 读入文件 (“" +
            epk_slashes +
            "”)\n"
            "    ok ＝ 载入易包数据 (“c9fix”, data)\n"
            "    标准输出 (, “LOAD=” ＋ 到文本 (ok))\n"
            "    标准输出 (, “ ADD=” ＋ 到文本 (c9add (2, 3)))\n"
            "    返回 (0)\n";
        if (auto written =
                w19_write_file(common::path_join(
                                   project,
                                   common::path_join(
                                       "代码", "程序集1.static.e.txt")),
                               code);
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("t2e_module_run: t2e exit=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
            break;
        }
        const CliResult compiled =
            run_cli({"exe", "--epk-dispatch", e_path, ecxx_exe});
        if (compiled.code != 0 ||
            !exe_build_ok(compiled.out)) {
            status = fail("t2e_module_run: ecxx exit=" +
                          std::to_string(compiled.code) + " out=" +
                          compiled.out + " err=" + compiled.err);
            break;
        }
        const std::string expected = "LOAD=\xD5\xE6 ADD=5";
        int exit_code = -1;
        std::string output;
        if (auto run =
                run_executable_capture(ecxx_exe, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 || output != expected) {
            status = fail("t2e_module_run: ecxx run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
            break;
        }
        if (!have_ecl) break;  // 缺 ECL/环境：跳过对拍
        const std::string ecl_exe = common::path_join(directory, "ecl_cons.exe");
        int compile_code = 0;
        if (auto run = w13b_run_process(
                ecl,
                {"make", w13b_absolute(e_path), w13b_absolute(ecl_exe),
                 "-epath", epath, "-utf8", "-nologo"},
                compile_code);
            !run.ok()) {
            status = run;
            break;
        }
        if (!common::path_exists(ecl_exe)) {
            status = fail("t2e_module_run: ECL 未生成 exe exit=" +
                          std::to_string(compile_code));
            break;
        }
        if (auto run =
                run_executable_capture(ecl_exe, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 || output != expected) {
            status = fail("t2e_module_run: ECL run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// C19-1：模块公开类/类方法的 parse 期名字/类型告警在 bind 之后回收。
// 同一份源码导入 `加法类` 模块后，t2e stderr 不得再出现：
//   - 未找到目标（子程序）: 加法        （类体内裸调用，bind 按继承链解析）
//   - 未找到目标（成员命令）: 加法      （x.加法，bind 按接收者类型解析）
//   - 未定义的数据类型                  （.局部变量 x, 加法类，导入后补回）
Status test_r19_t2e_module_warning_suppressed() {
    constexpr const char* kLabel = "r19_t2e_module_warning_suppressed";
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail(std::string(kLabel) + ": 临时目录失败");
    const std::string project = common::path_join(directory, "cons");
    const std::string output = common::path_join(directory, "cons.e");
    Status status;
    do {
        status = r19_copy_t2e_warning_fixture("r19-t2e-warn", project);
        if (!status.ok()) break;
        std::string declaration;
        status = r19_build_module_class(directory, &declaration);
        if (!status.ok()) break;
        auto bytes = common::read_all(declaration);
        if (!bytes.ok()) {
            status = bytes.status();
            break;
        }
        if (auto written = common::write_all(
                common::path_join(project, "r19mod.ec"), bytes.value());
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult t2e = run_cli({"t2e", project, output});
        if (t2e.code != 0) {
            status = fail(std::string(kLabel) + ": t2e exit=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
            break;
        }
        const char* const noise[] = {"未找到目标（子程序）: 加法",
                                     "未找到目标（成员命令）: 加法",
                                     "未定义的数据类型"};
        for (const char* needle : noise) {
            if (t2e.err.find(needle) != std::string::npos) {
                status = fail(std::string(kLabel) + ": 残留告警 " + needle +
                              " err=" + t2e.err);
                break;
            }
        }
        if (!status.ok()) break;
        if (!common::path_exists(output)) {
            status = fail(std::string(kLabel) + ": t2e 未生成 .e");
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// C19-1 负例：同一份代码不导入模块。类型/成员告警必须保留，
// `check` 以非 0 退出并给出 BIND_RECEIVER_UNKNOWN。
Status test_r19_t2e_module_warning_negative() {
    constexpr const char* kLabel = "r19_t2e_module_warning_negative";
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail(std::string(kLabel) + ": 临时目录失败");
    const std::string project = common::path_join(directory, "cons");
    const std::string output = common::path_join(directory, "cons.e");
    Status status;
    do {
        status = r19_copy_t2e_warning_fixture("r19-t2e-warn-nomod", project);
        if (!status.ok()) break;
        const CliResult check = run_cli({"check", project});
        if (check.code == 0) {
            status = fail(std::string(kLabel) + ": check 应失败，实际 exit=0");
            break;
        }
        const std::string combined = check.out + check.err;
        if (combined.find("BIND_RECEIVER_UNKNOWN") == std::string::npos &&
            combined.find("接收者类型无法静态确定") == std::string::npos) {
            status = fail(std::string(kLabel) +
                          ": 缺少 BIND_RECEIVER_UNKNOWN out=" + check.out +
                          " err=" + check.err);
            break;
        }
        const CliResult t2e = run_cli({"t2e", project, output});
        if (t2e.code != 0) {
            status = fail(std::string(kLabel) + ": t2e exit=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
            break;
        }
        if (t2e.err.find("未定义的数据类型") == std::string::npos ||
            t2e.err.find("未找到目标（成员命令）: 加法") ==
                std::string::npos) {
            status = fail(std::string(kLabel) + ": 告警被误删 err=" + t2e.err);
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// C19-4：`.ec` 名称清空按公开/私有作用域分裂。真实 `.ec` 规则（298 文件
// 零例外）：私有作用域 name+remark 全清；公开作用域 name 保留、remark 按
// 原值；局部变量无公开概念恒清。
Status r19_ec_names_load_program(const std::string& path,
                                 model::ProgramSegment& program) {
    container::Container parsed;
    if (auto status = parsed.parse_file(path); !status.ok()) return status;
    std::size_t program_index = parsed.segment_count();
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag == model::kProgramSegmentTypeTag) {
            program_index = i;
        }
    }
    if (program_index == parsed.segment_count()) {
        return fail("r19_ec_names: 缺少程序段");
    }
    auto model = model::ProgramSegment::parse(parsed.data(program_index));
    if (!model.ok()) return model.status();
    program = std::move(model.value());
    return {};
}

Status r19_ec_names_expect(bool condition, const char* label,
                           const std::string& detail) {
    if (condition) return {};
    return fail(std::string("r19_ec_names: ") + label + " " + detail);
}

Status test_r19_ec_names_module() {
    constexpr const char* kLabel = "r19_ec_names_module";
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail(std::string(kLabel) + ": 临时目录失败");
    const std::string project = common::path_join(directory, "mod");
    const std::string output = common::path_join(directory, "mod.ec");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"r19names\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"r19 ec names\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status;
    do {
        status = w13b_write_project(
            project,
            {{"配置.config.json", config},
             {"常量.e.txt", ".版本 2\n"},
             {"代码/mod.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 私有集\n"
              ".程序集变量 私有成员, 整数型, , , 私有成员备注\n"
              ".子程序 _启动子程序, 整数型\n"
              "    返回 (0)\n"
              ".子程序 公开方法, 整数型, 公开, 公开方法备注\n"
              ".参数 公开参数, 整数型, , , 公开参数备注\n"
              ".局部变量 公开局部, 整数型, , , 公开局部备注\n"
              "    返回 (0)\n"
              ".子程序 私有方法, 整数型, , 私有方法备注\n"
              ".参数 私有参数, 整数型, , , 私有参数备注\n"
              ".局部变量 私有局部, 整数型, , , 私有局部备注\n"
              "    返回 (0)\n"},
             {"代码/公开类.class.e.txt",
              ".版本 2\n"
              ".程序集 公开类, 公开\n"
              // 类成员没有 `公开` 语义：即使标了，模块导出也不保留
              // name/remark，公开位（0x2）清除。
              ".程序集变量 公开成员, 整数型, 公开, , 公开成员备注\n"},
             {"自定义类型.e.txt",
              ".版本 2\n"
              ".数据类型 公开类型, 公开, 公开类型备注\n"
              ".成员 公开类型成员, 整数型, , , 公开类型成员备注\n"
              ".数据类型 私有类型, , 私有类型备注\n"
              ".成员 私有类型成员, 整数型, , , 私有类型成员备注\n"},
             {"全局变量.e.txt",
              ".版本 2\n"
              ".全局变量 私有全局, 整数型, , , 私有全局备注\n"},
             {"DLL.e.txt",
              ".版本 2\n"
              ".DLL命令 公开DLL, 整数型, \"kernel32\", \"GetTickCount\", "
              "公开, 公开DLL备注\n"
              ".参数 公开DLL参数, 整数型, , , 公开DLL参数备注\n"
              ".DLL命令 私有DLL, 整数型, \"kernel32\", \"GetTickCount\", , "
              "私有DLL备注\n"
              ".参数 私有DLL参数, 整数型, , , 私有DLL参数备注\n"}});
        if (!status.ok()) break;
        const CliResult built = run_cli({"ec", project, output});
        if (built.code != 0) {
            status = fail(std::string(kLabel) + ": ec exit=" +
                          std::to_string(built.code) + " err=" + built.err);
            break;
        }
        model::ProgramSegment program;
        status = r19_ec_names_load_program(output, program);
        if (!status.ok()) break;

        const model::Assembly* public_asm = nullptr;
        const model::Assembly* private_asm = nullptr;
        for (const model::Assembly& assembly : program.assemblies) {
            if (assembly.name == "公开类") public_asm = &assembly;
            if (assembly.remark == "_-@M<私有集>") private_asm = &assembly;
        }
        if (public_asm == nullptr || private_asm == nullptr) {
            status = fail(std::string(kLabel) + ": 程序集未找到");
            break;
        }
        status = r19_ec_names_expect(
            private_asm->name.empty(), "私有程序集名",
            "应清空，实际 " + private_asm->name);
        if (status.ok() && private_asm->members.vars.size() == 1) {
            const model::Variable& member = private_asm->members.vars[0];
            status = r19_ec_names_expect(
                member.name.empty() && member.remark.empty(),
                "私有程序集成员", "应清空 name+remark");
        }
        if (status.ok() && public_asm->members.vars.size() == 1) {
            const model::Variable& member = public_asm->members.vars[0];
            // 2026-11-28 用户规则：类成员一律不导出（类成员没有 `公开`
            // 语义，公开方法才是类的外部入口），公开位也清除。
            status = r19_ec_names_expect(
                member.name.empty() && member.remark.empty() &&
                    (member.flags & 2u) == 0,
                "公开类成员不导出", "name=" + member.name +
                                         " remark=" + member.remark +
                                         " flags=" +
                                         std::to_string(member.flags));
        }
        if (!status.ok()) break;

        const model::Method* public_method = nullptr;
        const model::Method* private_method = nullptr;
        for (const model::Method& method : program.methods) {
            if (method.name == "公开方法") public_method = &method;
            if (method.remark == "_-@S<私有方法>") private_method = &method;
        }
        if (public_method == nullptr || private_method == nullptr) {
            status = fail(std::string(kLabel) + ": 方法未找到");
            break;
        }
        if (public_method->locals.vars.size() != 1 ||
            public_method->params.vars.size() != 1 ||
            private_method->locals.vars.size() != 1 ||
            private_method->params.vars.size() != 1) {
            status = fail(std::string(kLabel) + ": 局部/参数数量不符");
            break;
        }
        const model::Variable& pub_param = public_method->params.vars[0];
        const model::Variable& pub_local = public_method->locals.vars[0];
        const model::Variable& priv_param = private_method->params.vars[0];
        const model::Variable& priv_local = private_method->locals.vars[0];
        status = r19_ec_names_expect(
            pub_param.name == "公开参数" && pub_param.remark == "公开参数备注",
            "公开参数", "name=" + pub_param.name +
                            " remark=" + pub_param.remark);
        if (!status.ok()) break;
        status = r19_ec_names_expect(
            priv_param.name.empty() && priv_param.remark.empty(),
            "私有参数", "应清空 name+remark");
        if (!status.ok()) break;
        status = r19_ec_names_expect(
            pub_local.name.empty() && pub_local.remark.empty() &&
                priv_local.name.empty() && priv_local.remark.empty(),
            "局部变量", "应恒清 name+remark");
        if (!status.ok()) break;

        if (program.globals.size() != 1) {
            status = fail(std::string(kLabel) + ": 全局变量数量不符");
            break;
        }
        const model::GlobalVar& global = program.globals[0];
        status = r19_ec_names_expect(
            global.name.empty() && global.remark.empty(), "私有全局变量",
            "应清空 name+remark");
        if (!status.ok()) break;

        const model::TypeDecl* public_type = nullptr;
        const model::TypeDecl* private_type = nullptr;
        for (const model::TypeDecl& type : program.types) {
            if (type.flag & 1u) public_type = &type;
            else private_type = &type;
        }
        if (public_type == nullptr || private_type == nullptr) {
            status = fail(std::string(kLabel) + ": 类型未找到");
            break;
        }
        status = r19_ec_names_expect(
            public_type->name == "公开类型" &&
                public_type->remark == "公开类型备注",
            "公开类型", "name=" + public_type->name +
                            " remark=" + public_type->remark);
        if (!status.ok()) break;
        status = r19_ec_names_expect(
            private_type->name.empty() && private_type->remark.empty(),
            "私有类型", "应清空 name+remark");
        if (!status.ok() || public_type->members.vars.size() != 1 ||
            private_type->members.vars.size() != 1) {
            if (status.ok()) {
                status = fail(std::string(kLabel) + ": 类型成员数量不符");
            }
            break;
        }
        const model::Variable& pub_member = public_type->members.vars[0];
        const model::Variable& priv_member = private_type->members.vars[0];
        status = r19_ec_names_expect(
            pub_member.name == "公开类型成员" &&
                pub_member.remark == "公开类型成员备注",
            "公开类型成员", "name=" + pub_member.name +
                                " remark=" + pub_member.remark);
        if (!status.ok()) break;
        status = r19_ec_names_expect(
            priv_member.name.empty() && priv_member.remark.empty(),
            "私有类型成员", "应清空 name+remark");
        if (!status.ok()) break;

        const model::DllCommand* public_dll = nullptr;
        const model::DllCommand* private_dll = nullptr;
        for (const model::DllCommand& dll : program.dlls) {
            if (dll.flag & 2u) public_dll = &dll;
            else private_dll = &dll;
        }
        if (public_dll == nullptr || private_dll == nullptr) {
            status = fail(std::string(kLabel) + ": DLL 未找到");
            break;
        }
        status = r19_ec_names_expect(
            public_dll->name == "公开DLL" &&
                public_dll->remark == "公开DLL备注" &&
                public_dll->params.vars.size() == 1 &&
                public_dll->params.vars[0].name == "公开DLL参数" &&
                public_dll->params.vars[0].remark == "公开DLL参数备注",
            "公开 DLL", "name=" + public_dll->name +
                            " remark=" + public_dll->remark);
        if (!status.ok()) break;
        status = r19_ec_names_expect(
            private_dll->name.empty() && private_dll->remark.empty() &&
                private_dll->params.vars.size() == 1 &&
                private_dll->params.vars[0].name.empty() &&
                private_dll->params.vars[0].remark.empty(),
            "私有 DLL", "应清空 name+remark+参数");
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// C19-4：公开全局 flags&0x100 必须保留 name/remark（ECL 规则）；私有
// 全局 name+remark 全清。直接走 writer 避免文本 `公开` 现有 0x200 编码。
Status test_r19_ec_names_public_global() {
    constexpr const char* kLabel = "r19_ec_names_public_global";
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const auto add_global = [&](std::uint32_t tag, std::uint32_t flags,
                                std::string_view name,
                                std::string_view remark) {
        ast::VarDecl decl;
        decl.tag = tag;
        decl.type = 0x80000301u;
        decl.flags = flags;
        decl.name = builder.intern(name);
        decl.remark = builder.intern(remark);
        program.vars.push_back(decl);
    };
    add_global(0x05010001u, 0x100u, "公开全局", "公开备注");
    add_global(0x05010002u, 0u, "私有全局", "私有备注");
    program.globals.begin = 0;
    program.globals.count = 2;
    writer::ProgramWriteRequest request;
    request.program = &program;
    request.module_ec = true;
    auto written = writer::write_program_segment(request);
    if (!written.ok()) {
        return fail(std::string(kLabel) + ": " + written.status().to_string());
    }
    auto parsed = model::ProgramSegment::parse(written.value());
    if (!parsed.ok()) {
        return fail(std::string(kLabel) + ": " + parsed.status().to_string());
    }
    const std::vector<model::GlobalVar>& globals = parsed.value().globals;
    if (globals.size() != 2) {
        return fail(std::string(kLabel) + ": 全局数量 " +
                    std::to_string(globals.size()));
    }
    if (globals[0].name != "公开全局" ||
        globals[0].remark != "公开备注") {
        return fail(std::string(kLabel) + ": 公开全局被清空 name=" +
                    globals[0].name + " remark=" + globals[0].remark);
    }
    if (!globals[1].name.empty() || !globals[1].remark.empty()) {
        return fail(std::string(kLabel) + ": 私有全局未清空 name=" +
                    globals[1].name + " remark=" + globals[1].remark);
    }
    return {};
}

// ---------- W30：difftest 已知不一致修复回归 ----------

Status w30fix_run(std::string_view label, std::string_view code,
                  std::string_view expected) {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w30fix: cannot create temp directory");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w30fix\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W30 fix regression\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    if (auto status =
            w19_write_file(common::path_join(directory, "配置.config.json"),
                           config);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(
                directory,
                common::path_join("代码", "main.static.e.txt")),
            std::string(code));
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string exe_path =
        common::path_join(directory, std::string(label) + ".exe");
    const auto compiled = run_cli({"exe", directory, exe_path});
    if (compiled.code != 0 ||
        !exe_build_ok(compiled.out)) {
        remove_directory_tree(directory);
        return fail("w30fix " + std::string(label) + ": exe failed code=" +
                    std::to_string(compiled.code) + " out=" + compiled.out +
                    " err=" + compiled.err);
    }
    int exit_code = -1;
    std::string stdout_bytes;
    const Status run_status =
        run_executable_capture(exe_path, exit_code, stdout_bytes);
    remove_directory_tree(directory);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail("w30fix " + std::string(label) + ": exit code " +
                    std::to_string(exit_code));
    }
    if (stdout_bytes != expected) {
        return fail("w30fix " + std::string(label) + ": stdout " +
                    w18_escape(stdout_bytes) + " != " +
                    w18_escape(std::string(expected)));
    }
    return {};
}

// 文本比较：无符号 GBK 字节序；≈ 为右串是左串首部前缀。
Status test_w30_fix_text_compare() {
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 a, 文本型\n"
        ".局部变量 b, 文本型\n"
        "    a ＝ \"abc\"\n"
        "    b ＝ \"abd\"\n"
        "    标准输出 (, 到文本 (a ＜ b) ＋ 到文本 (a ＞ b) ＋ 字符 (10))\n"
        "    a ＝ \"中\"\n"
        "    b ＝ \"z\"\n"
        "    标准输出 (, 到文本 (a ＞ b) ＋ 到文本 (a ＜ b) ＋ 字符 (10))\n"
        "    a ＝ \"abc\"\n"
        "    b ＝ \"ab\"\n"
        "    标准输出 (, 到文本 (a ≈ b) ＋ 到文本 (b ≈ a) ＋ 字符 (10))\n"
        "    返回 (0)\n";
    // 真/假 = GBK D5E6/BCD9。
    const std::string expected =
        "\xD5\xE6\xBC\xD9\r\n" "\xD5\xE6\xBC\xD9\r\n" "\xD5\xE6\xBC\xD9\r\n";
    return w30fix_run("w30_fix_text_cmp", code, expected);
}

// 空文本比较（2026-12-02 接单系统启动失败）：ECL 把 NULL 文本等同空串，
// 因此未赋值文本局部 `s` 与 `""` 的 `＝/≠/</>/≤/≥/≈` 必须按空串语义。
// 10 行对拍表见 docs/reference/client-runtime-failure-20261202.md §3。
Status test_text_null_as_empty_compare() {
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 s, 文本型\n"
        ".局部变量 t, 文本型\n"
        ".局部变量 u, 文本型\n"
        // 第 1 行：s（NULL）与 "" 的六种比较 + ≈。
        "    标准输出 (, 到文本 (s ＝ \"\") ＋ 到文本 (s ≠ \"\") ＋ 到文本 (s ＜ \"\") ＋ 到文本 (s ＞ \"\") ＋ 到文本 (s ≤ \"\") ＋ 到文本 (s ≥ \"\") ＋ 到文本 (s ≈ \"\") ＋ 字符 (10))\n"
        // 第 2 行：NULL ≈ NULL、两个 NULL 局部相等。
        "    标准输出 (, 到文本 (\"\" ≈ s) ＋ 到文本 (s ＝ t) ＋ 到文本 (s ≠ t) ＋ 字符 (10))\n"
        // 第 3 行：显式赋空串后仍一致。
        "    s ＝ \"\"\n"
        "    标准输出 (, 到文本 (s ＝ \"\") ＋ 到文本 (s ≠ \"\") ＋ 到文本 (s ≈ \"\") ＋ 字符 (10))\n"
        // 第 4 行：运行期产生的空串（取文本左边 长度 0）。
        "    u ＝ 取文本左边 (\"abc\", 0)\n"
        "    标准输出 (, 到文本 (u ＝ \"\") ＋ 到文本 (u ≈ \"\") ＋ 到文本 (\"\" ≈ u) ＋ 到文本 (u ＜ \"\") ＋ 字符 (10))\n"
        // 第 5 行：NULL 文本取前缀返回空串；右串为 NULL 时按空前缀处理
        // （"abc" ≈ NULL 真），非空前缀对 NULL 文本（t ≈ "abc"）为假。
        // 用从未赋值的 t（仍为 NULL），s 已在第 3 行赋成非 NULL 空串。
        "    标准输出 (, 到文本 (取文本左边 (t, 1) ＝ \"\") ＋ 到文本 (\"abc\" ≈ t) ＋ 到文本 (t ≈ \"abc\") ＋ 到文本 (取文本左边 (t, 1) ≈ \"\") ＋ 字符 (10))\n"
        "    返回 (0)\n";
    // 真/假 = GBK D5E6/BCD9；逐行期望见上方注释（T=真 F=假）。
    const std::string expected =
        "\xD5\xE6\xBC\xD9\xBC\xD9\xBC\xD9\xD5\xE6\xD5\xE6\xD5\xE6\r\n"
        "\xD5\xE6\xD5\xE6\xBC\xD9\r\n"
        "\xD5\xE6\xBC\xD9\xD5\xE6\r\n"
        "\xD5\xE6\xD5\xE6\xD5\xE6\xBC\xD9\r\n"
        "\xD5\xE6\xD5\xE6\xBC\xD9\xD5\xE6\r\n";
    return w30fix_run("text_null_as_empty", code, expected);
}

// B101：字面量数组之间的 `＝/≠` 按“长度相同且逐元素数值相等”比较
// （ECL 1.2.5.7 实测 docs/reference/b101-literal-array-probes.md §7）。
// 旧实现比较两个静态块指针，同值恒假。输出 T/T/F/F/T。
Status test_b101_literal_array_compare_runtime() {
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".如果 ({ 1 } ＝ { 1 })\n"
        "    标准输出 (, \"T\")\n"
        ".否则\n"
        "    标准输出 (, \"F\")\n"
        ".如果结束\n"
        ".如果 ({ 256 } ＝ { 256 })\n"
        "    标准输出 (, \"T\")\n"
        ".否则\n"
        "    标准输出 (, \"F\")\n"
        ".如果结束\n"
        ".如果 ({ 1 } ＝ { 1.5 })\n"
        "    标准输出 (, \"T\")\n"
        ".否则\n"
        "    标准输出 (, \"F\")\n"
        ".如果结束\n"
        ".如果 ({ 1 } ≠ { 1 })\n"
        "    标准输出 (, \"T\")\n"
        ".否则\n"
        "    标准输出 (, \"F\")\n"
        ".如果结束\n"
        ".如果 ({} ＝ {})\n"
        "    标准输出 (, \"T\")\n"
        ".否则\n"
        "    标准输出 (, \"F\")\n"
        ".如果结束\n"
        "    标准输出 (, 字符 (10))\n"
        "    返回 (0)\n";
    return w30fix_run("b101_litarr_cmp_rt", code, "TTFFT\r\n");
}

// 参考参数传非左值（临时槽）+ 类型化整数数组传 加入成员/重定义数组。
Status test_w30_fix_ref_typed_array() {
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 a, 整数型, , \"0\"\n"
        "    加入成员 (a, 3)\n"
        "    加入成员 (a, 8)\n"
        "    重定义数组 (a, 真, 4)\n"
        "    标准输出 (, 到文本 (加一 (1)) ＋ 到文本 (加一 (2 ＋ 3)) ＋ "
        "到文本 (取数组成员数 (a)) ＋ 字符 (10))\n"
        "    返回 (0)\n"
        ".子程序 加一, 整数型\n"
        ".参数 v, 整数型, 参考\n"
        "    v ＝ v ＋ 1\n"
        "    返回 (v)\n";
    return w30fix_run("w30_fix_ref_typed_array", code, "264\r\n");
}

// 数组字面量整体赋给动态数组 + 结构数组元素成员寻址。
Status test_w30_fix_array_struct() {
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".数据类型 点\n"
        ".成员 x, 整数型\n"
        ".成员 y, 整数型\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 a, 整数型, , \"0\"\n"
        ".局部变量 ps, 点, , \"2\"\n"
        "    a ＝ {1, 2, 3}\n"
        "    标准输出 (, 到文本 (取数组成员数 (a)) ＋ 到文本 (a [1]) ＋ "
        "到文本 (a [3]) ＋ 字符 (10))\n"
        "    ps [1].x ＝ 3\n"
        "    ps [1].y ＝ 4\n"
        "    ps [2].x ＝ 5\n"
        "    ps [2].y ＝ 6\n"
        "    标准输出 (, 到文本 (ps [1].x) ＋ 到文本 (ps [1].y) ＋ "
        "到文本 (ps [2].x) ＋ 到文本 (ps [2].y) ＋ 字符 (10))\n"
        "    标准输出 (, 到文本 (ps [1].x ＋ ps [2].y) ＋ 字符 (10))\n"
        "    返回 (0)\n";
    return w30fix_run("w30_fix_array_struct", code, "313\r\n3456\r\n9\r\n");
}

// W30：数组参考参数传非左值（`f({1, 2, 3})`）。ECL 实测接受：调用方在
// 栈帧内构造临时数组块传地址，调用后随帧释放。ecxx 不再报 ARG_REF_REQUIRED。
Status test_w30_fix_array_ref_temp() {
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        "    输出数组 ({1, 2, 3})\n"
        "    标准输出 (, 字符 (10))\n"
        "    返回 (0)\n"
        ".子程序 输出数组\n"
        ".参数 arr, 整数型, 参考 数组\n"
        "    标准输出 (, 到文本 (取数组成员数 (arr)))\n";
    return w30fix_run("w30_fix_array_ref_temp", code, "3\r\n");
}

// ---------- B100-T9：bit16 接收变量位置的数值算术临时值 ----------

// `读入数据(fno, i ＋ 1)`：ECL/ecxx 都把 i＋1 求值到 8B 双精度临时槽，
// 库写入丢弃，i 保持 7。输出与 ECL 实测一致（tmp/t9/rt）。
Status test_t9_read_temp_expr_runtime() {
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 i, 整数型\n"
        ".局部变量 fno, 整数型\n"
        ".局部变量 ok, 逻辑型\n"
        "    i ＝ 7\n"
        "    写到文件 (取运行目录 () ＋ \"t9.dat\", 到字节集 (\"ABCDEFGH\"))\n"
        "    fno ＝ 打开文件 (取运行目录 () ＋ \"t9.dat\")\n"
        "    ok ＝ 读入数据 (fno, i ＋ 1)\n"
        "    关闭文件 (fno)\n"
        "    标准输出 (, 到文本 (选择 (ok, 1, 0)) ＋ \",\" ＋ 到文本 (i) ＋ "
        "字符 (10))\n"
        "    返回 (0)\n";
    return w30fix_run("t9_read_temp_expr", code, "1,7\r\n");
}

// `交换变量(sd, i × 2 ＋ 1)`：表达式按 8B Double 参与交换，sd 得到 3.0。
Status test_t9_xchg_temp_expr_runtime() {
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 i, 整数型\n"
        ".局部变量 sd, 双精度小数型\n"
        "    i ＝ 1\n"
        "    sd ＝ 2.5\n"
        "    交换变量 (sd, i × 2 ＋ 1)\n"
        "    标准输出 (, 到文本 (取整 (sd)) ＋ \",\" ＋ 到文本 (i) ＋ "
        "字符 (10))\n"
        "    返回 (0)\n";
    return w30fix_run("t9_xchg_temp_expr", code, "3,1\r\n");
}

// `强制交换变量(sd, i ＋ 1)`：ECL 只比较数据尺寸；表达式 8B Double 与
// 双精度变量互换，sd 得到 2.0。
Status test_t9_force_xchg_temp_expr_runtime() {
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 i, 整数型\n"
        ".局部变量 sd, 双精度小数型\n"
        "    i ＝ 1\n"
        "    sd ＝ 2.5\n"
        "    强制交换变量 (sd, i ＋ 1)\n"
        "    标准输出 (, 到文本 (取整 (sd)) ＋ \",\" ＋ 到文本 (i) ＋ "
        "字符 (10))\n"
        "    返回 (0)\n";
    return w30fix_run("t9_force_xchg_temp_expr", code, "2,1\r\n");
}

// `参考(v, i ＋ 1)`：ECL 已废弃该命令且运行期必弹模态错误，因此放在
// 永不调用的子程序里，只验证 codegen 接受临时表达式且产物可运行。
Status test_t9_ref_temp_expr_codegen() {
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        "    标准输出 (, \"ok\" ＋ 字符 (10))\n"
        "    返回 (0)\n"
        ".子程序 未调用, , 公开\n"
        ".局部变量 i, 整数型\n"
        ".局部变量 v, 整数型\n"
        "    i ＝ 1\n"
        "    v ＝ 7\n"
        "    参考 (v, i ＋ 1)\n";
    return w30fix_run("t9_ref_temp_expr", code, "ok\r\n");
}

// B114：对象源（方法返回，owned）+ 多目标中的对象数组元素目标。
// ECL 1.2.5.7 实测接受并运行（tmp/b114/probes s1c/s1d/s1f）；此前对象链
// 分支只走 resolve_lvalue，遇到 Index 目标报
// “codegen not implemented for assignment target Index”。链只求值源一次。
Status test_b114_object_chain_element_runtime() {
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 oa, 对象, , \"3\"\n"
        ".局部变量 o, 对象\n"
        "    连续赋值 (造对象 (), o, oa [1], oa [2])\n"
        "    标准输出 (, \"ok\" ＋ 字符 (10))\n"
        "    返回 (0)\n"
        ".子程序 造对象, 对象\n"
        ".局部变量 r, 对象\n"
        "    返回 (r)\n";
    return w30fix_run("b114_object_chain_elem", code, "ok\r\n");
}

// B114：内建 `对象` 与内置标量双向赋值 ECL 10044（tmp/b114 pair_* 实测）。
// 此前 bind 对“非枚举库类型 ↔ 数值”保守放行，`连续赋值(整数, 对象元素)`
// 在 check 放行、运行期把整数写进 4B 对象槽崩溃；本项锁 bind 口径。
Status test_b114_object_scalar_assign_10044() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b114 obj10044: cannot create temp directory");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b114obj\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B114 object scalar assign\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 i, 整数型\n"
        ".局部变量 oa, 对象, , \"3\"\n"
        "    i ＝ 7\n"
        "    连续赋值 (i, oa [1], oa [2])\n"
        "    返回 (0)\n";
    auto cleanup = [&] { remove_directory_tree(directory); };
    if (auto status =
            w19_write_file(common::path_join(directory, "配置.config.json"),
                           config);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(
                directory,
                common::path_join("代码", "main.static.e.txt")),
            code);
        !status.ok()) {
        cleanup();
        return status;
    }
    const auto cli = run_cli({"check", directory});
    cleanup();
    if (cli.code != 1) {
        return fail("b114 obj10044: check exit=" +
                    std::to_string(cli.code) + " out=" + cli.out);
    }
    if (cli.out.find("ECL_10044") == std::string::npos) {
        return fail("b114 obj10044: check output missing ECL_10044: " +
                    cli.out);
    }
    return {};
}

// B115：非枚举库类型（字体/数据源等）与内置标量双向赋值、以及组件型
// 结构成员/数组元素目标 ECL 10044（tmp/b115 逐类型矩阵实测）。正向对照：
// 同类↔同类、组件←通用型（数据源＝通用型）ECL 接受，不得误报。
Status test_b115_library_scalar_assign_10044() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b115 lib10044: cannot create temp directory");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b115lib\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B115 library scalar assign\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".数据类型 容器\n"
        ".成员 编, 编辑框\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 i, 整数型\n"
        ".局部变量 f, 字体\n"
        ".局部变量 ds, 数据源\n"
        ".局部变量 c, 容器\n"
        ".局部变量 g, 通用型\n"
        ".局部变量 fa, 字体, , \"3\"\n"
        ".局部变量 ea, 编辑框, , \"3\"\n"
        ".局部变量 f2, 字体\n"
        ".局部变量 ds2, 数据源\n"
        "    f ＝ i\n"
        "    i ＝ ds\n"
        "    c.编 ＝ i\n"
        "    fa [1] ＝ i\n"
        "    ea [1] ＝ i\n"
        "    ds ＝ g\n"
        "    f2 ＝ f\n"
        "    ds2 ＝ ds\n"
        "    返回 (0)\n";
    auto cleanup = [&] { remove_directory_tree(directory); };
    if (auto status =
            w19_write_file(common::path_join(directory, "配置.config.json"),
                           config);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(
                directory,
                common::path_join("代码", "main.static.e.txt")),
            code);
        !status.ok()) {
        cleanup();
        return status;
    }
    const auto cli = run_cli({"check", directory});
    cleanup();
    if (cli.code != 1) {
        return fail("b115 lib10044: check exit=" +
                    std::to_string(cli.code) + " out=" + cli.out);
    }
    std::size_t mismatches = 0;
    for (std::size_t pos = cli.out.find("ECL_10044"); pos != std::string::npos;
         pos = cli.out.find("ECL_10044", pos + 1)) {
        ++mismatches;
    }
    if (mismatches != 5) {
        return fail("b115 lib10044: ECL_10044 count=" +
                    std::to_string(mismatches) + " out=" + cli.out);
    }
    if (cli.out.find("不能将“整数型”数据转换到“字体”数据。") ==
            std::string::npos ||
        cli.out.find("不能将“数据源”数据转换到“整数型”数据。") ==
            std::string::npos ||
        cli.out.find("不能将“整数型”数据转换到“编辑框”数据。") ==
            std::string::npos) {
        return fail("b115 lib10044: message mismatch out=" + cli.out);
    }
    return {};
}

// B115：子程序返回方向同样受 10044 约束（tmp/b115 ret2/ret4 可达方法实测）：
// 返回类型为库类型而返回标量、返回类型为标量而返回库变量，ECL 均 10044。
// 正向对照：库类型方法返回同类型变量 ECL 接受。
Status test_b115_library_return_10044() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b115 ret10044: cannot create temp directory");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b115ret\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B115 library scalar return\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 xf, 字体\n"
        ".局部变量 xd, 数据源\n"
        "    xf ＝ 取字体 ()\n"
        "    xd ＝ 取数据源 ()\n"
        "    返回 (0)\n"
        ".子程序 取字体, 字体\n"
        ".局部变量 i, 整数型\n"
        "    返回 (i)\n"
        ".子程序 取数据源, 数据源\n"
        ".局部变量 n, 整数型\n"
        "    返回 (n)\n"
        ".子程序 取整数, 整数型\n"
        ".局部变量 f, 字体\n"
        "    返回 (f)\n";
    // 取整数 未被调用 → 不可达，ECL 不检查其返回类型；ecxx 同口径。
    auto cleanup = [&] { remove_directory_tree(directory); };
    if (auto status =
            w19_write_file(common::path_join(directory, "配置.config.json"),
                           config);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(
                directory,
                common::path_join("代码", "main.static.e.txt")),
            code);
        !status.ok()) {
        cleanup();
        return status;
    }
    const auto cli = run_cli({"check", directory});
    cleanup();
    if (cli.code != 1) {
        return fail("b115 ret10044: check exit=" +
                    std::to_string(cli.code) + " out=" + cli.out);
    }
    std::size_t mismatches = 0;
    for (std::size_t pos = cli.out.find("ECL_10044"); pos != std::string::npos;
         pos = cli.out.find("ECL_10044", pos + 1)) {
        ++mismatches;
    }
    if (mismatches != 2) {
        return fail("b115 ret10044: ECL_10044 count=" +
                    std::to_string(mismatches) + " out=" + cli.out);
    }
    if (cli.out.find("不能将“整数型”数据转换到“字体”数据。") ==
            std::string::npos ||
        cli.out.find("不能将“整数型”数据转换到“数据源”数据。") ==
            std::string::npos) {
        return fail("b115 ret10044: message mismatch out=" + cli.out);
    }
    return {};
}

// B116：库类型**数组** / 组件型**数组** / 通用型数组目标的赋值矩阵。
// ECL 1.2.5.7 逐形态实测（tmp/b116 larr_*/carr_*/ga_*/chain_*/字面量）：
//   - 同类库数组/组件数组互相赋值接受（fb＝fa、eb＝ea）；
//   - 库数组↔内置数组、库数组↔标量、组件数组↔内置数组/标量、
//     不同组件数组、库/组件目标←字面量数组 恒 10044；
//   - 通用型数组作为赋值目标是 10051（`ga＝整数数组`）。
Status test_b116_array_forms_10044_10051() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b116 arr: cannot create temp directory");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b116arr\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B116 array forms\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 i, 整数型\n"
        ".局部变量 fa, 字体, , \"3\"\n"
        ".局部变量 fb, 字体, , \"3\"\n"
        ".局部变量 ia, 整数型, , \"3\"\n"
        ".局部变量 ea, 编辑框, , \"3\"\n"
        ".局部变量 eb, 编辑框, , \"3\"\n"
        ".局部变量 da, 数据源, , \"3\"\n"
        ".局部变量 ga, 通用型, , \"3\"\n"
        "    fa ＝ ia\n"
        "    i ＝ fa\n"
        "    fa ＝ i\n"
        "    ea ＝ ia\n"
        "    i ＝ ea\n"
        "    ea ＝ da\n"
        "    fa ＝ {1, 2}\n"
        "    ea ＝ {}\n"
        "    连续赋值 (ia, fa)\n"
        "    ga ＝ ia\n"
        "    fb ＝ fa\n"
        "    eb ＝ ea\n"
        "    返回 (0)\n";
    auto cleanup = [&] { remove_directory_tree(directory); };
    if (auto status =
            w19_write_file(common::path_join(directory, "配置.config.json"),
                           config);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(
                directory,
                common::path_join("代码", "main.static.e.txt")),
            code);
        !status.ok()) {
        cleanup();
        return status;
    }
    const auto cli = run_cli({"check", directory});
    cleanup();
    if (cli.code != 1) {
        return fail("b116 arr: check exit=" + std::to_string(cli.code) +
                    " out=" + cli.out);
    }
    std::size_t mismatches = 0;
    for (std::size_t pos = cli.out.find("ECL_10044"); pos != std::string::npos;
         pos = cli.out.find("ECL_10044", pos + 1)) {
        ++mismatches;
    }
    if (mismatches != 9) {
        return fail("b116 arr: ECL_10044 count=" +
                    std::to_string(mismatches) + " out=" + cli.out);
    }
    if (cli.out.find("ECL_10051") == std::string::npos) {
        return fail("b116 arr: missing ECL_10051 out=" + cli.out);
    }
    if (cli.out.find("不能将“整数型 数组”数据转换到“字体 数组”数据。") ==
            std::string::npos ||
        cli.out.find("不能将“字体 数组”数据转换到“整数型”数据。") ==
            std::string::npos ||
        cli.out.find("不能将“数据源 数组”数据转换到“编辑框 数组”数据。") ==
            std::string::npos ||
        cli.out.find("不能将“字节型 数组”数据转换到“字体 数组”数据。") ==
            std::string::npos ||
        cli.out.find("不能将“整数型 数组”数据转换到“编辑框 数组”数据。") ==
            std::string::npos) {
        return fail("b116 arr: message mismatch out=" + cli.out);
    }
    return {};
}

// B118：语句型（条件语句型 0x80000008）标量目标只接受系统基本类型标量。
// ECL 1.2.5.7 逐形态实测（tmp/b118 矩阵）：
//   接受：字节/短整数/整数/长整数/小数/双精度/逻辑/日期/文本/字节集/
//         子程序指针/通用型/语句型；
//   10024：变体型/非枚举库类型/结构/类/数组变量；赋值、连续赋值、用户方法
//         实参、结构成员/数组元素目标同口径；方法返回已是既有 10024/10044。
Status test_b118_statement_target_10024() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b118 stmt: cannot create temp directory");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b118stmt\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B118 statement target\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 st, 语句型\n"
        ".局部变量 v, 变体型\n"
        ".局部变量 ia, 整数型, , \"3\"\n"
        ".局部变量 i, 整数型\n"
        "    st ＝ v\n"
        "    st ＝ ia\n"
        "    st ＝ i\n"
        "    连续赋值 (v, st)\n"
        "    helper (v)\n"
        "    返回 (0)\n"
        ".子程序 helper, 整数型\n"
        ".参数 p, 语句型\n"
        "    返回 (0)\n";
    auto cleanup = [&] { remove_directory_tree(directory); };
    if (auto status =
            w19_write_file(common::path_join(directory, "配置.config.json"),
                           config);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(
                directory,
                common::path_join("代码", "main.static.e.txt")),
            code);
        !status.ok()) {
        cleanup();
        return status;
    }
    const auto cli = run_cli({"check", directory});
    cleanup();
    // 10024 是硬错误：check rc=3（ECL make 为致命 -5）。
    if (cli.code != 3) {
        return fail("b118 stmt: check exit=" + std::to_string(cli.code) +
                    " out=" + cli.out);
    }
    std::size_t not_basic = 0;
    for (std::size_t pos = cli.out.find("ECL_10024");
         pos != std::string::npos; pos = cli.out.find("ECL_10024", pos + 1)) {
        ++not_basic;
    }
    // st＝v / st＝ia / 连续赋值(v,st) / helper(v) => 4；st＝i 必须放行。
    if (not_basic != 4) {
        return fail("b118 stmt: ECL_10024 count=" +
                    std::to_string(not_basic) + " out=" + cli.out);
    }
    if (cli.out.find("ECL_10044") != std::string::npos) {
        return fail("b118 stmt: unexpected ECL_10044 out=" + cli.out);
    }
    if (cli.out.find("子语句参数未返回数据或返回了非系统基本类型或数组型"
                     "数据。") == std::string::npos) {
        return fail("b118 stmt: message mismatch out=" + cli.out);
    }
    return {};
}

// B116：`&方法` 目标返回非基本数据类型 → ECL 10062（tmp/b116 subptr_*）。
// 返回 字体/数据源/编辑框/对象/变体型/枚举库类型/结构 均报；返回
// 通用型/数值/逻辑/日期/文本/字节集/子程序指针/语句型 接受；不可达方法
// 内的 `&方法` 不检查（subptr_unreachable 实测）。
Status test_b116_subptr_return_10062() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b116 subptr: cannot create temp directory");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b116subptr\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B116 subptr return\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 p, 子程序指针\n"
        ".局部变量 q, 子程序指针\n"
        "    p ＝ &取字体\n"
        "    q ＝ &取整数\n"
        "    返回 (0)\n"
        ".子程序 取字体, 字体\n"
        ".局部变量 f, 字体\n"
        "    返回 (f)\n"
        ".子程序 取整数, 整数型\n"
        "    返回 (1)\n"
        ".子程序 甲, 整数型\n"
        ".局部变量 r, 子程序指针\n"
        "    r ＝ &取数据\n"
        "    返回 (0)\n"
        ".子程序 取数据, 数据源\n"
        ".局部变量 d, 数据源\n"
        "    返回 (d)\n";
    auto cleanup = [&] { remove_directory_tree(directory); };
    if (auto status =
            w19_write_file(common::path_join(directory, "配置.config.json"),
                           config);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(
                directory,
                common::path_join("代码", "main.static.e.txt")),
            code);
        !status.ok()) {
        cleanup();
        return status;
    }
    const auto cli = run_cli({"check", directory});
    cleanup();
    if (cli.code != 3) {
        return fail("b116 subptr: check exit=" +
                    std::to_string(cli.code) + " out=" + cli.out);
    }
    std::size_t subptr_errors = 0;
    for (std::size_t pos = cli.out.find("ECL_10062"); pos != std::string::npos;
         pos = cli.out.find("ECL_10062", pos + 1)) {
        ++subptr_errors;
    }
    // 仅可达的 `&取字体` 报一次；`甲` 不可达，`&取数据` 不检查；
    // `&取整数`（返回整数）接受。
    if (subptr_errors != 1) {
        return fail("b116 subptr: ECL_10062 count=" +
                    std::to_string(subptr_errors) + " out=" + cli.out);
    }
    if (cli.out.find("错误(10062): 被取地址的子程序“取字体”不能返回非基本"
                     "数据类型数据。") == std::string::npos) {
        return fail("b116 subptr: message mismatch out=" + cli.out);
    }
    return {};
}

namespace {
std::size_t count_code(const std::string& out, std::string_view code) {
    std::size_t n = 0;
    for (std::size_t pos = out.find(code); pos != std::string::npos;
         pos = out.find(code, pos + 1)) {
        ++n;
    }
    return n;
}
}  // namespace

// B116b：`语句型`（0x80000008）方法的返回数据被 ECL 当作子语句载荷。
// tmp/b116b 矩阵（ECL 1.2.5.7）：
//   空（`返回` 省略 / `返回 ()`）/结构/类/变体型/对象/库类型 → 10024；
//   数组 → 10044（`<元素> 数组` → `通用型`）；void 调用 → 10066；
//   数值/逻辑/日期/文本/字节集/子程序指针/通用型/数值字面量数组 → 接受。
Status test_b116b_statement_method_return() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b116b stmt: cannot create temp directory");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b116bstmt\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B116b statement method return\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 p, 子程序指针\n"
        ".局部变量 q, 子程序指针\n"
        ".局部变量 r, 子程序指针\n"
        ".局部变量 s, 子程序指针\n"
        ".局部变量 t, 子程序指针\n"
        ".局部变量 u, 子程序指针\n"
        "    p ＝ &取空\n"
        "    q ＝ &取整\n"
        "    r ＝ &取结构\n"
        "    s ＝ &取变体\n"
        "    t ＝ &取数组\n"
        "    u ＝ &取无返回\n"
        "    返回 (0)\n"
        ".子程序 取空, 语句型\n"
        "    返回 ()\n"
        ".子程序 取整, 语句型\n"
        "    返回 (1)\n"
        ".子程序 取结构, 语句型\n"
        ".局部变量 c, 数据容器\n"
        "    返回 (c)\n"
        ".子程序 取变体, 语句型\n"
        ".局部变量 v, 变体型\n"
        "    返回 (v)\n"
        ".子程序 取数组, 语句型\n"
        ".局部变量 a, 整数型, , \"3\"\n"
        "    返回 (a)\n"
        ".子程序 取无返回, 语句型\n"
        "    返回 (无返回 ())\n"
        ".子程序 无返回, \n"
        "    返回 ()\n"
        ".数据类型 数据容器\n"
        ".成员 值, 整数型\n";
    auto cleanup = [&] { remove_directory_tree(directory); };
    if (auto status =
            w19_write_file(common::path_join(directory, "配置.config.json"),
                           config);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(
                directory,
                common::path_join("代码", "main.static.e.txt")),
            code);
        !status.ok()) {
        cleanup();
        return status;
    }
    const auto cli = run_cli({"check", directory});
    cleanup();
    if (cli.code != 3) {
        return fail("b116b stmt: check exit=" + std::to_string(cli.code) +
                    " out=" + cli.out);
    }
    // 取空/取结构/取变体 → 10024；取数组 → 10044；取无返回 → 10066；
    // 取整（返回整数）接受。
    if (count_code(cli.out, "ECL_10024") != 3 ||
        count_code(cli.out, "ECL_10044") != 1 ||
        count_code(cli.out, "ECL_10066") != 1) {
        return fail("b116b stmt: code counts mismatch out=" + cli.out);
    }
    if (cli.out.find("错误(10024): 子语句参数未返回数据或返回了非系统基本类型"
                     "或数组型数据。") == std::string::npos ||
        cli.out.find("不能将“整数型 数组”数据转换到“通用型”数据。") ==
            std::string::npos ||
        cli.out.find("用作提供参数数据的子语句未返回数据。") ==
            std::string::npos) {
        return fail("b116b stmt: message mismatch out=" + cli.out);
    }
    return {};
}

// B116b：多文件类工程中 `&方法` 目标返回**类实例**（0x49 原始空间）→
// ECL 10062（tmp/b116b g_classret2 实测；此前类工程脚本出错未能隔离）。
Status test_b116b_subptr_class_return_10062() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b116b class: cannot create temp directory");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b116bclass\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B116b class return subptr\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string main_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 p, 子程序指针\n"
        "    p ＝ &取类\n"
        "    返回 (0)\n"
        ".子程序 取类, 类\n"
        ".局部变量 c, 类\n"
        "    返回 (c)\n";
    const std::string class_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 类, 公开\n"
        "\n"
        ".子程序 _初始化, , , 当基于本类的对象被创建后，此方法会被自动调用\n"
        "\n"
        ".子程序 _销毁, , , 当基于本类的对象被销毁前，此方法会被自动调用\n";
    auto cleanup = [&] { remove_directory_tree(directory); };
    if (auto status =
            w19_write_file(common::path_join(directory, "配置.config.json"),
                           config);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(
                directory,
                common::path_join("代码", "main.static.e.txt")),
            main_code);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(
                directory,
                common::path_join(
                    "代码", common::path_join("类", "类.class.e.txt"))),
            class_code);
        !status.ok()) {
        cleanup();
        return status;
    }
    const auto cli = run_cli({"check", directory});
    cleanup();
    if (cli.code != 3) {
        return fail("b116b class: check exit=" + std::to_string(cli.code) +
                    " out=" + cli.out);
    }
    if (count_code(cli.out, "ECL_10062") != 1) {
        return fail("b116b class: ECL_10062 count mismatch out=" + cli.out);
    }
    if (cli.out.find("错误(10062): 被取地址的子程序“取类”不能返回非基本数据"
                     "类型数据。") == std::string::npos) {
        return fail("b116b class: message mismatch out=" + cli.out);
    }
    return {};
}

// B117：语句型（条件语句型 0x80000008）作为**源**参与赋值/返回/实参。
// ECL 1.2.5.7 逐形态实测（tmp/b117 矩阵）：语句型 → 任一非通用目标
// （整数/文本/逻辑/双精度/日期/子程序指针/字节集/变体型/结构/类/数组/
// 数组元素/结构成员/连续赋值/普通方法参数/库命令参数）一律 10044
// “不能将‘条件语句型’数据转换到‘<目标>’数据。”；接受的方向只有
// 语句型→语句型、语句型→通用型（赋值目标通用型仍按 10051）。
Status test_b117_statement_source_10044() {
    const std::string root = unique_w16a_directory();
    if (root.empty()) {
        return fail("b117 stmt: cannot create temp directory");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b117stmt\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B117 statement source\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string types =
        ".版本 2\n"
        ".数据类型 点\n"
        ".成员 x, 整数型\n";
    // 负例：8 个可达方法各含一处语句型→非通用目标。
    const std::string neg_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        "    A ()\n"
        "    B ()\n"
        "    C ()\n"
        "    D ()\n"
        "    E ()\n"
        "    F ()\n"
        "    G ()\n"
        "    H ()\n"
        "    返回 (0)\n"
        ".子程序 A\n"
        ".局部变量 st, 语句型\n"
        ".局部变量 x, 整数型\n"
        "    x ＝ st\n"
        ".子程序 B\n"
        ".局部变量 st, 语句型\n"
        ".局部变量 x, 文本型\n"
        "    x ＝ st\n"
        ".子程序 C\n"
        ".局部变量 st, 语句型\n"
        ".局部变量 x, 字节集\n"
        "    x ＝ st\n"
        ".子程序 D\n"
        ".局部变量 st, 语句型\n"
        ".局部变量 x, 整数型, , \"3\"\n"
        "    x ＝ st\n"
        ".子程序 E\n"
        ".局部变量 st, 语句型\n"
        ".局部变量 x, 点\n"
        "    x ＝ st\n"
        ".子程序 F, 整数型\n"
        ".局部变量 st, 语句型\n"
        "    返回 (st)\n"
        ".子程序 G\n"
        ".局部变量 st, 语句型\n"
        "    取文本长度 (st)\n"
        ".子程序 H\n"
        ".局部变量 st, 语句型\n"
        ".局部变量 a, 整数型, , \"3\"\n"
        "    加入成员 (a, st)\n";
    // 正例：语句型→语句型、→通用型（返回/库命令通用参数）均不得误报。
    const std::string pos_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 st, 语句型\n"
        ".局部变量 st2, 语句型\n"
        ".局部变量 t, 文本型\n"
        "    st2 ＝ st\n"
        "    t ＝ 到文本 (st)\n"
        "    收 (st)\n"
        "    取通用 ()\n"
        "    返回 (0)\n"
        ".子程序 收\n"
        ".参数 q, 语句型\n"
        ".子程序 取通用, 通用型\n"
        "    返回 (取语句 ())\n"
        ".子程序 取语句, 语句型\n"
        ".局部变量 s, 语句型\n"
        "    返回 (s)\n";
    auto cleanup = [&] { remove_directory_tree(root); };
    const std::string neg = common::path_join(root, "neg");
    const std::string pos = common::path_join(root, "pos");
    if (auto status =
            w19_write_file(common::path_join(neg, "配置.config.json"), config);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(neg, common::path_join(
                                       "代码", "main.static.e.txt")),
            neg_code);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status =
            w19_write_file(common::path_join(neg, "自定义类型.e.txt"), types);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status =
            w19_write_file(common::path_join(pos, "配置.config.json"), config);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(pos, common::path_join(
                                       "代码", "main.static.e.txt")),
            pos_code);
        !status.ok()) {
        cleanup();
        return status;
    }
    const CliResult checked = run_cli({"check", neg});
    if (checked.code != 1 || count_code(checked.out, "ECL_10044") != 8) {
        cleanup();
        return fail("b117 stmt: neg check rc=" +
                    std::to_string(checked.code) + " out=" + checked.out);
    }
    if (checked.out.find("不能将“条件语句型”数据转换到“整数型”数据。") ==
            std::string::npos ||
        checked.out.find("不能将“条件语句型”数据转换到“文本型”数据。") ==
            std::string::npos ||
        checked.out.find("不能将“条件语句型”数据转换到“字节集”数据。") ==
            std::string::npos ||
        checked.out.find("不能将“条件语句型”数据转换到“整数型 数组”数据。") ==
            std::string::npos ||
        checked.out.find("不能将“条件语句型”数据转换到“点”数据。") ==
            std::string::npos) {
        cleanup();
        return fail("b117 stmt: neg message mismatch out=" + checked.out);
    }
    // exe 同为 rc=3（绑定阶段拒绝，不产生产物）。
    const std::string exe_path = common::path_join(neg, "b117neg.exe");
    const CliResult built = run_cli({"exe", neg, exe_path});
    if (built.code != 3 || common::path_exists(exe_path)) {
        cleanup();
        return fail("b117 stmt: neg exe rc=" + std::to_string(built.code) +
                    " artifact=" +
                    (common::path_exists(exe_path) ? "yes" : "no"));
    }
    // 正例：rc=0，且无 10044/10024/10066 误报。
    const CliResult positive = run_cli({"check", pos});
    if (positive.code != 0 || count_code(positive.out, "ECL_10044") != 0 ||
        count_code(positive.out, "ECL_10024") != 0 ||
        count_code(positive.out, "ECL_10066") != 0) {
        cleanup();
        return fail("b117 stmt: pos check rc=" +
                    std::to_string(positive.code) + " out=" + positive.out);
    }
    cleanup();
    return {};
}

// ---------- W39：插入成员/置入代码/类静态局部/字节集成员数组 ----------

// 插入成员（krnln 60）：文本中间插入、整数/多维数组插入、8B 小数与
// 字节集元素。向量来自 tmp/implcmd2-probe-17025/p1、p5 的 ECL 对拍。
Status test_w39_insert_member_run() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w39 insert: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "insert");
    Status status = w20d_build_project(
        project, "W39 插入成员",
        ".子程序 join, 文本型\n"
        ".参数 arr, 文本型, 数组\n"
        "    .局部变量 s, 文本型\n"
        "    .局部变量 i, 整数型\n"
        "    s ＝ “”\n"
        "    .计次循环首 (取数组成员数 (arr), i)\n"
        "        s ＝ s ＋ arr [i] ＋ “|”\n"
        "    .计次循环尾 ()\n"
        "    返回 (s)\n",
        "    .局部变量 t, 文本型, , \"0\"\n"
        "    .局部变量 p, 整数型\n"
        "    .局部变量 b, 字节型, , \"0\"\n"
        "    .局部变量 m, 整数型, , \"2,3\"\n"
        "    .局部变量 d, 双精度小数型, , \"0\"\n"
        "    .局部变量 bs, 字节集, , \"0\"\n"
        "    .局部变量 x, 字节集\n"
        "    t ＝ { “a”, “b”, “c” }\n"
        "    p ＝ 2\n"
        "    插入成员 (t, p, “X”)\n"
        "    标准输出 (, join (t) ＋ 字符 (10))\n"
        "    b ＝ { 1, 2, 3 }\n"
        "    插入成员 (b, 2, 9)\n"
        "    标准输出 (, 到文本 (取数组成员数 (b)) ＋ “:” ＋ "
        "到文本 (b [1]) ＋ “,” ＋ 到文本 (b [2]) ＋ “,” ＋ "
        "到文本 (b [3]) ＋ “,” ＋ 到文本 (b [4]) ＋ 字符 (10))\n"
        "    m [1] [1] ＝ 1\n"
        "    m [1] [2] ＝ 2\n"
        "    m [1] [3] ＝ 3\n"
        "    m [2] [1] ＝ 4\n"
        "    m [2] [2] ＝ 5\n"
        "    m [2] [3] ＝ 6\n"
        "    插入成员 (m, 2, 9)\n"
        "    标准输出 (, 到文本 (取数组成员数 (m)) ＋ “:” ＋ "
        "到文本 (m [1]) ＋ “,” ＋ 到文本 (m [2]) ＋ “,” ＋ "
        "到文本 (m [3]) ＋ 字符 (10))\n"
        "    d ＝ { 1.5, 2.5, 3.5 }\n"
        "    插入成员 (d, 2, 9.5)\n"
        "    标准输出 (, 到文本 (d [1]) ＋ “,” ＋ 到文本 (d [2]) ＋ "
        "“,” ＋ 到文本 (d [3]) ＋ “,” ＋ 到文本 (d [4]) ＋ "
        "字符 (10))\n"
        "    重定义数组 (bs, 假, 2)\n"
        "    x ＝ { 1, 2 }\n"
        "    bs [1] ＝ x\n"
        "    x ＝ { 3, 4 }\n"
        "    bs [2] ＝ x\n"
        "    x ＝ { 5, 6 }\n"
        "    插入成员 (bs, 2, x)\n"
        "    标准输出 (, 到文本 (取字节集长度 (bs [1])) ＋ “,” ＋ "
        "到文本 (取字节集长度 (bs [2])) ＋ “,” ＋ "
        "到文本 (取字节集长度 (bs [3])) ＋ 字符 (10))\n");
    if (status.ok()) {
        std::string output;
        status = w20d_compile_run(
            "w39_insert_member", project,
            "a|X|b|c|\r\n4:1,9,2,3\r\n7:1,9,2\r\n"
            "1.5,9.5,2.5,3.5\r\n2,2,2\r\n",
            output);
    }
    remove_directory_tree(directory);
    return status;
}

// 插入成员位置边界：0/-1/5/6（count=3 时全部越界不修改）、4（=count+1
// 追加）、空数组位置 1（插入）/位置 2（越界不插入）。向量来自 p2/p3。
Status test_w39_insert_member_bounds() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w39 insert bounds: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "bounds");
    Status status = w20d_build_project(
        project, "W39 插入成员边界",
        ".子程序 join, 文本型\n"
        ".参数 arr, 文本型, 数组\n"
        "    .局部变量 s, 文本型\n"
        "    .局部变量 i, 整数型\n"
        "    s ＝ “”\n"
        "    .计次循环首 (取数组成员数 (arr), i)\n"
        "        s ＝ s ＋ arr [i] ＋ “|”\n"
        "    .计次循环尾 ()\n"
        "    返回 (s)\n",
        "    .局部变量 t, 文本型, , \"0\"\n"
        "    .局部变量 u, 文本型, , \"0\"\n"
        "    .局部变量 v, 文本型, , \"0\"\n"
        "    .局部变量 p, 整数型\n"
        "    t ＝ { “a”, “b”, “c” }\n"
        "    p ＝ 0\n"
        "    插入成员 (t, p, “X”)\n"
        "    标准输出 (, “p0:” ＋ join (t) ＋ 字符 (10))\n"
        "    p ＝ －1\n"
        "    插入成员 (t, p, “Y”)\n"
        "    标准输出 (, “pn:” ＋ join (t) ＋ 字符 (10))\n"
        "    插入成员 (t, 5, “Z”)\n"
        "    标准输出 (, “p5:” ＋ join (t) ＋ 字符 (10))\n"
        "    插入成员 (t, 6, “W”)\n"
        "    标准输出 (, “p6:” ＋ join (t) ＋ 字符 (10))\n"
        "    插入成员 (t, 4, “W”)\n"
        "    标准输出 (, “p4:” ＋ join (t) ＋ 字符 (10))\n"
        "    插入成员 (u, 1, “Q”)\n"
        "    标准输出 (, “u1:” ＋ 到文本 (取数组成员数 (u)) ＋ "
        "字符 (10))\n"
        "    插入成员 (v, 2, “Q”)\n"
        "    标准输出 (, “u2:” ＋ 到文本 (取数组成员数 (v)) ＋ "
        "字符 (10))\n");
    if (status.ok()) {
        std::string output;
        status = w20d_compile_run(
            "w39_insert_member_bounds", project,
            "p0:a|b|c|\r\npn:a|b|c|\r\np5:a|b|c|\r\np6:a|b|c|\r\n"
            "p4:a|b|c|W|\r\nu1:1\r\nu2:0\r\n",
            output);
    }
    remove_directory_tree(directory);
    return status;
}

// 插入成员无返回值：表达式位置 ECL 10066（与 p4 对拍一致）。
Status test_w39_insert_member_value() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w39 insert value: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "value");
    Status status = w20d_build_project(
        project, "W39 插入成员无返回值",
        "",
        "    .局部变量 t, 文本型, , \"0\"\n"
        "    .局部变量 r, 整数型\n"
        "    t ＝ { “a”, “b” }\n"
        "    r ＝ 插入成员 (t, 2, “X”)\n"
        "    标准输出 (, 到文本 (r))\n");
    if (status.ok()) {
        const CliResult cli = run_cli({"check", project});
        const std::string all = cli.out + cli.err;
        if (cli.code != 1) {
            status = fail("w39 insert value: check exit=" +
                          std::to_string(cli.code) + " out=" + all);
        } else if (all.find("ECL_10066") == std::string::npos) {
            status = fail("w39 insert value: missing ECL_10066: " + all);
        }
    }
    remove_directory_tree(directory);
    if (!status.ok()) return status;
    {
        // 结构元素数组同样无返回值（tmp/typecheck-gaps-075236/D4 的 ECL
        // 10066 向量）；codegen 不应因结构元素数组而绕过 check。
        const std::string struct_directory = unique_w16a_directory();
        if (struct_directory.empty()) {
            return fail("w39 insert value struct: cannot create temp directory");
        }
        const std::string struct_project =
            common::path_join(struct_directory, "value");
        status = w20d_build_project(
            struct_project, "W39 插入成员结构元素无返回值",
            ".数据类型 点\n"
            ".成员 x, 整数型\n"
            ".成员 y, 整数型\n",
            "    .局部变量 pts, 点, , \"0\"\n"
            "    .局部变量 p, 点\n"
            "    .局部变量 r, 整数型\n"
            "    p.x ＝ 11\n"
            "    r ＝ 插入成员 (pts, 1, p)\n"
            "    标准输出 (, 到文本 (r))\n");
        if (status.ok()) {
            const CliResult cli = run_cli({"check", struct_project});
            const std::string all = cli.out + cli.err;
            if (cli.code != 1) {
                status = fail("w39 insert value struct: check exit=" +
                              std::to_string(cli.code) + " out=" + all);
            } else if (all.find("ECL_10066") == std::string::npos) {
                status =
                    fail("w39 insert value struct: missing ECL_10066: " + all);
            }
        }
        remove_directory_tree(struct_directory);
    }
    return status;
}

// 插入成员结构元素数组（D25）：位置 1 基、count+1 等价追加、运行期越界
// 静默不修改、新元素深拷贝（改源不影响数组内元素），文本成员按 D25 深
// 拷贝。向量来自 tmp/typecheck-gaps-075236/D、D2 与 tmp/insert-probe/e1、
// e2 的 ECL 对拍：`2,33,44,11,22` / `deep=11` / `2:bb,2,aa,1`。
Status test_w39_insert_member_struct() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w39 insert struct: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "struct");
    Status status = w20d_build_project(
        project, "W39 插入成员结构元素",
        ".数据类型 点\n"
        ".成员 x, 整数型\n"
        ".成员 y, 整数型\n"
        ".数据类型 记录\n"
        ".成员 name, 文本型\n"
        ".成员 n, 整数型\n",
        "    .局部变量 pts, 点, , \"0\"\n"
        "    .局部变量 p, 点\n"
        "    .局部变量 q, 点\n"
        "    .局部变量 z, 整数型\n"
        "    .局部变量 arr, 记录, , \"0\"\n"
        "    .局部变量 a, 记录\n"
        "    .局部变量 b, 记录\n"
        "    p.x ＝ 11\n"
        "    p.y ＝ 22\n"
        "    加入成员 (pts, p)\n"
        "    q.x ＝ 33\n"
        "    q.y ＝ 44\n"
        "    插入成员 (pts, 1, q)\n"
        "    标准输出 (, 到文本 (取数组成员数 (pts)) ＋ “,” ＋ "
        "到文本 (pts [1].x) ＋ “,” ＋ 到文本 (pts [1].y) ＋ “,” ＋ "
        "到文本 (pts [2].x) ＋ “,” ＋ 到文本 (pts [2].y) ＋ 字符 (10))\n"
        "    p.x ＝ 99\n"
        "    标准输出 (, “deep=” ＋ 到文本 (pts [2].x) ＋ 字符 (10))\n"
        "    q.x ＝ 55\n"
        "    q.y ＝ 66\n"
        "    插入成员 (pts, 取数组成员数 (pts) ＋ 1, q)\n"
        "    标准输出 (, “append=” ＋ 到文本 (取数组成员数 (pts)) ＋ "
        "“,” ＋ 到文本 (pts [3].x) ＋ “,” ＋ 到文本 (pts [3].y) ＋ "
        "字符 (10))\n"
        "    z ＝ 0\n"
        "    插入成员 (pts, z, p)\n"
        "    插入成员 (pts, 9, p)\n"
        "    标准输出 (, “bounds=” ＋ 到文本 (取数组成员数 (pts)) ＋ "
        "“,” ＋ 到文本 (pts [2].x) ＋ 字符 (10))\n"
        "    a.name ＝ “aa”\n"
        "    a.n ＝ 1\n"
        "    加入成员 (arr, a)\n"
        "    b.name ＝ “bb”\n"
        "    b.n ＝ 2\n"
        "    插入成员 (arr, 1, b)\n"
        "    b.name ＝ “zz”\n"
        "    标准输出 (, 到文本 (取数组成员数 (arr)) ＋ “:” ＋ "
        "arr [1].name ＋ “,” ＋ 到文本 (arr [1].n) ＋ “,” ＋ "
        "arr [2].name ＋ “,” ＋ 到文本 (arr [2].n) ＋ 字符 (10))\n"
        "    b.name ＝ “”\n"
        "    标准输出 (, arr [1].name ＋ “,” ＋ arr [2].name ＋ "
        "字符 (10))\n");
    if (status.ok()) {
        std::string output;
        status = w20d_compile_run(
            "w39_insert_member_struct", project,
            "2,33,44,11,22\r\ndeep=11\r\nappend=3,55,66\r\nbounds=3,11\r\n"
            "2:bb,2,aa,1\r\nbb,aa\r\n",
            output);
    }
    remove_directory_tree(directory);
    return status;
}

// 插入成员类元素数组：深拷贝类对象（含文本成员），count+1 等价追加，
// 运行期越界静默不修改。向量来自 tmp/typecheck-gaps-075236/D3 与
// tmp/insert-probe/e3 的 ECL 对拍：`2:pp,11,qq,22`。
Status test_w39_insert_member_class() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w39 insert class: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "class");
    Status status = w20c2a_build_project(
        project, "W39 插入成员类元素", "计数器.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 计数器\n"
        ".程序集变量 name, 文本型\n"
        ".程序集变量 n, 整数型\n"
        "\n"
        // 类成员不可从类外读写（2026-11-28 用户规则），外部只经公开方法。
        ".子程序 置, , 公开\n"
        ".参数 名, 文本型\n"
        ".参数 数, 整数型\n"
        "    name ＝ 名\n"
        "    n ＝ 数\n"
        "\n"
        ".子程序 取名, 文本型, 公开\n"
        "    返回 (name)\n"
        "\n"
        ".子程序 取数, 整数型, 公开\n"
        "    返回 (n)\n",
        "    .局部变量 arr, 计数器, , \"0\"\n"
        "    .局部变量 p, 计数器\n"
        "    .局部变量 q, 计数器\n"
        "    p.置 (“pp”, 11)\n"
        "    加入成员 (arr, p)\n"
        "    q.置 (“qq”, 22)\n"
        "    插入成员 (arr, 取数组成员数 (arr) ＋ 1, q)\n"
        "    插入成员 (arr, 9, p)\n"
        "    p.置 (“zz”, 0)\n"
        "    标准输出 (, 到文本 (取数组成员数 (arr)) ＋ “:” ＋ "
        "arr [1].取名 () ＋ “,” ＋ 到文本 (arr [1].取数 ()) ＋ “,” ＋ "
        "arr [2].取名 () ＋ “,” ＋ 到文本 (arr [2].取数 ()) ＋ 字符 (10))\n");
    if (status.ok()) {
        std::string output;
        status = w20c2a_compile_run(
            "w39_insert_member_class", project, "2:pp,11,qq,22\r\n", output);
    }
    remove_directory_tree(directory);
    return status;
}

// 批 3j：`加入成员(a, {文本,文本})`。ECL 实测（tmp/b3j/probe-append）把
// 字面量中的每个文本依次追加为数组元素（不是把整个数组作为一个元素）。
Status test_w50j_append_text_array_literal() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w50j append text literal: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "append");
    Status status = w20d_build_project(
        project, "W50j 加入成员文本数组字面量", "",
        "    .局部变量 a, 文本型, , \"0\"\n"
        "    .局部变量 s, 文本型\n"
        "    .局部变量 n, 整数型\n"
        "    加入成员 (a, { “A”, “B” })\n"
        "    n ＝ 取数组成员数 (a)\n"
        "    s ＝ 到文本 (n)\n"
        "    .如果真 (n ≥ 1)\n"
        "        s ＝ s ＋ “,” ＋ a [1]\n"
        "    .如果真结束\n"
        "    .如果真 (n ≥ 2)\n"
        "        s ＝ s ＋ “,” ＋ a [2]\n"
        "    .如果真结束\n"
        "    .如果真 (n ≥ 3)\n"
        "        s ＝ s ＋ “,” ＋ a [3]\n"
        "    .如果真结束\n"
        "    标准输出 (, s ＋ 字符 (10))\n");
    if (status.ok()) {
        std::string output;
        status = w20d_compile_run("w50j_append_text_array_literal", project,
                                  "2,A,B\r\n", output);
    }
    remove_directory_tree(directory);
    return status;
}

// 批 3j：`删除成员` 结构元素数组（D25）。先递归析构/释放被删元素块，再
// 按 4B 指针槽搬移，count-1；越界静默返回 0。向量来自 ECL 对拍
// tmp/b3j/probe-remove-struct：`1,2,1,a,3,c` / `0,2` / `2,0`。
Status test_w50j_remove_member_struct() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w50j remove struct: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "remove");
    Status status = w20d_build_project(
        project, "W50j 删除成员结构元素",
        ".数据类型 点\n"
        ".成员 x, 整数型\n"
        ".成员 y, 文本型\n",
        "    .局部变量 pts, 点, , \"0\"\n"
        "    .局部变量 p, 点\n"
        "    .局部变量 n, 整数型\n"
        "    p.x ＝ 1\n"
        "    p.y ＝ “a”\n"
        "    加入成员 (pts, p)\n"
        "    p.x ＝ 2\n"
        "    p.y ＝ “b”\n"
        "    加入成员 (pts, p)\n"
        "    p.x ＝ 3\n"
        "    p.y ＝ “c”\n"
        "    加入成员 (pts, p)\n"
        "    n ＝ 删除成员 (pts, 2)\n"
        "    标准输出 (, 到文本 (n) ＋ “,” ＋ 到文本 (取数组成员数 (pts)) "
        "＋ “,” ＋ 到文本 (pts [1].x) ＋ “,” ＋ pts [1].y ＋ “,” ＋ "
        "到文本 (pts [2].x) ＋ “,” ＋ pts [2].y ＋ 字符 (10))\n"
        "    n ＝ 删除成员 (pts, 9)\n"
        "    标准输出 (, 到文本 (n) ＋ “,” ＋ 到文本 (取数组成员数 (pts)) "
        "＋ 字符 (10))\n"
        "    n ＝ 删除成员 (pts, 1, 5)\n"
        "    标准输出 (, 到文本 (n) ＋ “,” ＋ 到文本 (取数组成员数 (pts)) "
        "＋ 字符 (10))\n");
    if (status.ok()) {
        std::string output;
        status = w20d_compile_run(
            "w50j_remove_member_struct", project,
            "1,2,1,a,3,c\r\n0,2\r\n2,0\r\n", output);
    }
    remove_directory_tree(directory);
    return status;
}

// 批 3j：成员数组整体赋值接受「数组返回调用」（分割文本）与文本数组
// 字面量；两种源都由目标数组接管独立堆块。ECL 对拍：
// tmp/b3j/probe-memberassign `3,aa,bb,cc`、probe-memberliteral `3,x,y,z`。
Status test_w50j_member_array_assign_sources() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w50j member array: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "member");
    Status status = w20d_build_project(
        project, "W50j 成员数组整体赋值源",
        ".数据类型 包\n"
        ".成员 列表, 文本型, , \"4\"\n"
        ".成员 其他, 文本型, , \"4\"\n",
        "    .局部变量 s, 包\n"
        "    s.列表 ＝ { “x”, “y”, “z” }\n"
        "    标准输出 (, 到文本 (取数组成员数 (s.列表)) ＋ “,” ＋ "
        "s.列表 [1] ＋ “,” ＋ s.列表 [2] ＋ “,” ＋ s.列表 [3] ＋ "
        "字符 (10))\n"
        "    s.其他 ＝ 分割文本 (“aa,bb,cc”, “,”, )\n"
        "    标准输出 (, 到文本 (取数组成员数 (s.其他)) ＋ “,” ＋ "
        "s.其他 [1] ＋ “,” ＋ s.其他 [2] ＋ “,” ＋ s.其他 [3] ＋ "
        "字符 (10))\n");
    if (status.ok()) {
        std::string output;
        status = w20d_compile_run(
            "w50j_member_array_assign_sources", project,
            "3,x,y,z\r\n3,aa,bb,cc\r\n", output);
    }
    remove_directory_tree(directory);
    return status;
}

// 数组返回调用（`分割文本`/`分割字节集`）整体赋给普通局部/程序集数组
// 变量：返回块所有权直接转入目标槽（不克隆、释放目标旧块），覆盖文本与
// 字节集元素、局部与程序集变量以及重复赋值。ECL 对拍：llm-infer 的
// `词表 ＝ 分割字节集 (...)` 曾因漏判 CallExpr 落入字节集浅拷贝导致 AV。
Status test_w50j_array_variable_call_return() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w50j array variable call: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "arraycall");
    Status status = w20d_build_project(
        project, "W50j 数组变量调用返回赋值",
        ".程序集变量 全局词, 文本型, , \"0\"\n"
        ".程序集变量 全局字节, 字节集, , \"0\"\n",
        "    .局部变量 词表, 文本型, , \"0\"\n"
        "    .局部变量 词表字节, 字节集, , \"0\"\n"
        "    词表 ＝ 分割文本 (“aa,bb,cc”, “,”, )\n"
        "    标准输出 (, “LT=” ＋ 到文本 (取数组成员数 (词表)) ＋ “,” ＋ "
        "词表 [1] ＋ “,” ＋ 词表 [3] ＋ 字符 (10))\n"
        "    词表字节 ＝ 分割字节集 (到字节集 (“aa,bb,cc”), "
        "到字节集 (“,”), )\n"
        "    标准输出 (, “LB=” ＋ 到文本 (取数组成员数 (词表字节)) ＋ “,” ＋ "
        "到文本 (取字节集长度 (词表字节 [1])) ＋ “,” ＋ "
        "到文本 (取字节集长度 (词表字节 [3])) ＋ 字符 (10))\n"
        "    全局词 ＝ 分割文本 (“x,y”, “,”, )\n"
        "    标准输出 (, “GT=” ＋ 到文本 (取数组成员数 (全局词)) ＋ “,” ＋ "
        "全局词 [2] ＋ 字符 (10))\n"
        "    全局字节 ＝ 分割字节集 (到字节集 (“pp,qqq”), "
        "到字节集 (“,”), )\n"
        "    标准输出 (, “GB=” ＋ 到文本 (取数组成员数 (全局字节)) ＋ “,” ＋ "
        "到文本 (取字节集长度 (全局字节 [1])) ＋ “,” ＋ "
        "到文本 (取字节集长度 (全局字节 [2])) ＋ 字符 (10))\n"
        "    词表 ＝ 分割文本 (“z1,z2,z3,z4”, “,”, )\n"
        "    标准输出 (, “L2=” ＋ 到文本 (取数组成员数 (词表)) ＋ “,” ＋ "
        "词表 [4] ＋ 字符 (10))\n"
        "    全局词 ＝ 分割文本 (“m,n,o”, “,”, )\n"
        "    标准输出 (, “G2=” ＋ 到文本 (取数组成员数 (全局词)) ＋ “,” ＋ "
        "全局词 [3] ＋ 字符 (10))\n");
    if (status.ok()) {
        std::string output;
        status = w20d_compile_run(
            "w50j_array_variable_call_return", project,
            "LT=3,aa,cc\r\nLB=3,2,2\r\nGT=2,y\r\nGB=2,2,3\r\nL2=4,z4\r\n"
            "G2=3,o\r\n",
            output);
    }
    remove_directory_tree(directory);
    return status;
}

// 批 3j：`寻找文件` 内联状态机。同一方法的所有调用共享一个隐藏句柄槽：
// 首次给定文件模式返回匹配文件名，随后空模式继续；无更多匹配返回空。
// ECL 对拍 tmp/b3j/probe-find（三次调用输出 ecl.exe / EclCaller.exe / 空）。
Status test_w50j_find_file_runtime() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w50j find file: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "find");
    std::string pattern = common::path_join(
        common::path_join(project, "代码"), "*.e.txt");
    for (char& ch : pattern) {
        if (ch == '/') ch = '\\';
    }
    const std::string body =
        "    .局部变量 n, 文本型\n"
        "    n ＝ 寻找文件 (“" +
        pattern +
        "”, )\n"
        "    标准输出 (, n ＋ “|” ＋ 字符 (10))\n"
        "    n ＝ 寻找文件 (“”, )\n"
        "    标准输出 (, n ＋ “|” ＋ 字符 (10))\n";
    Status status = w20d_build_project(project, "W50j 寻找文件", "", body);
    if (status.ok()) {
        std::string output;
        status = w20d_compile_run("w50j_find_file_runtime", project,
                                  "main.static.e.txt|\r\n|\r\n", output);
    }
    remove_directory_tree(directory);
    return status;
}

// §13：`寻找文件` owned 临时 pattern 的释放。
// ECL OBJ（tmp/r-backlog/find_concat/ecl.objdump.txt 0x1e1）在
// MOtherHelp(0,...) 后立即对拼接产生的 pattern 调 MFree；字面量/借用
// 变量不释放。这里验证：功能输出与 ECL 一致；拼接 pattern 的生成码比
// 字面量/变量 pattern 恰好多一次 `_krnl_MFree`。
Status w50j_find_pattern_frees(const std::string& project,
                               const std::string& startup,
                               std::size_t& pattern_frees) {
    Status status = w20d_build_project(project, "W50j 寻找文件所有权", "",
                                       startup);
    if (!status.ok()) return status;
    ast::Program program;
    status = w16_load_txt_probe(project, program);
    if (!status.ok()) return status;
    auto selected = codegen::find_startup_method(program);
    if (!selected.ok()) return selected.status();
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    auto code = codegen::generate_method_ex(
        program, program.methods[selected.value()], layout.value());
    if (!code.ok()) return code.status();
    // ECL 的 pattern 释放紧跟在首次 MOtherHelp(0,...) 之后。只统计第一个
    // 与第二个 MOtherHelp 之间的 MFree，排除文本拼接 helper（附在方法码
    // 尾部）自身的 MFree，避免把 helper 内部释放算进来。
    constexpr std::uint32_t kNone = 0xFFFFFFFFu;
    std::uint32_t first_other = kNone;
    std::uint32_t second_other = kNone;
    for (const codegen::GlobalFixup& fixup : code.value().fixups) {
        if (fixup.symbol != "_krnl_MOtherHelp") continue;
        if (first_other == kNone) {
            first_other = fixup.code_offset;
        } else if (second_other == kNone) {
            second_other = fixup.code_offset;
        }
    }
    pattern_frees = 0;
    for (const codegen::GlobalFixup& fixup : code.value().fixups) {
        if (fixup.symbol != "_krnl_MFree") continue;
        if (fixup.code_offset <= first_other) continue;
        if (second_other != kNone && fixup.code_offset >= second_other) {
            continue;
        }
        ++pattern_frees;
    }
    return {};
}

Status test_w50j_find_file_pattern_owner() {
    // 1) 功能：拼接 pattern 首次寻找后释放临时串；随后字面量/变量 pattern
    //    仍能正常开始新搜索（误释放借用槽会堆损坏或输出错误）。
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("w50j find pattern: cannot create temp directory");
        }
        const std::string project =
            common::path_join(directory, "find_pattern");
        const std::string data = common::path_join(project, "data");
        Status status = w19_write_file(common::path_join(data, "a.t"), "a");
        if (status.ok()) {
            status = w19_write_file(common::path_join(data, "b.t"), "b");
        }
        std::string dir_literal = data;
        for (char& ch : dir_literal) {
            if (ch == '/') ch = '\\';
        }
        const std::string body =
            "    .局部变量 h, 文本型\n"
            "    .局部变量 n, 整数型\n"
            "    .局部变量 dir, 文本型\n"
            "    dir ＝ “" +
            dir_literal +
            "”\n"
            "    h ＝ 寻找文件 (dir ＋ “\\*.t”, )\n"
            "    .判断循环首 (h ≠ “”)\n"
            "        n ＝ n ＋ 1\n"
            "        h ＝ 寻找文件 (, )\n"
            "    .判断循环尾 ()\n"
            "    标准输出 (, 到文本 (n) ＋ “,”)\n"
            "    h ＝ 寻找文件 (“" +
            dir_literal +
            "\\a.t”, )\n"
            "    标准输出 (, h ＋ “,”)\n"
            "    h ＝ 寻找文件 (dir ＋ “\\b.t”, )\n"
            "    标准输出 (, h)\n";
        if (status.ok()) {
            status = w20d_build_project(project, "W50j 寻找文件所有权", "",
                                        body);
        }
        if (status.ok()) {
            std::string output;
            status = w20d_compile_run("w50j_find_pattern_owner", project,
                                      "2,a.t,b.t", output);
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    // 2) 生成码所有权：首个 MOtherHelp 之后统计 MFree（排除方法尾部的
    //    文本 helper）；拼接 pattern 恰好多一次，字面量/变量 pattern 不发
    //    （避免双重释放）。
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("w50j find pattern: cannot create temp directory");
        }
        const std::string head =
            "    .局部变量 h, 文本型\n"
            "    .局部变量 dir, 文本型\n"
            "    dir ＝ “x”\n"
            "    h ＝ 寻找文件 (";
        const std::string literal = head + "“x*”, )\n";
        const std::string variable = head + "dir, )\n";
        const std::string owned = head + "dir ＋ “*”, )\n";
        std::size_t literal_frees = 0;
        std::size_t variable_frees = 0;
        std::size_t owned_frees = 0;
        Status status = w50j_find_pattern_frees(
            common::path_join(directory, "literal"), literal, literal_frees);
        if (status.ok()) {
            status = w50j_find_pattern_frees(
                common::path_join(directory, "variable"), variable,
                variable_frees);
        }
        if (status.ok()) {
            status = w50j_find_pattern_frees(
                common::path_join(directory, "owned"), owned, owned_frees);
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
        // 窗口内还包含赋值时释放旧 h 的 MFree，三种形态相同；拼接 pattern
        // 恰好多一次。
        if (owned_frees != literal_frees + 1) {
            return fail("w50j find pattern: owned frees=" +
                        std::to_string(owned_frees) + " literal=" +
                        std::to_string(literal_frees));
        }
        if (variable_frees != literal_frees) {
            return fail("w50j find pattern: variable frees=" +
                        std::to_string(variable_frees) + " literal=" +
                        std::to_string(literal_frees));
        }
    }
    return {};
}

// 置入代码（krnln 656）：机器码原样嵌入执行；非字节集参数按 ECL 1.2.5.7
// 实测为 no-op（P6/P6B：编译成功、零指令、实参不求值）。
Status test_w39_inline_machine_code() {
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("w39 raw: cannot create temp directory");
        }
        const std::string project = common::path_join(directory, "raw");
        Status status = w20d_build_project(
            project, "W39 置入代码",
            "",
            "    .局部变量 x, 整数型\n"
            "    x ＝ 1\n"
            "    置入代码 ({ 199, 69, 252, 42, 0, 0, 0 })\n"
            "    标准输出 (, 到文本 (x) ＋ 字符 (10))\n");
        if (status.ok()) {
            std::string output;
            status = w20d_compile_run("w39_inline_machine_code", project,
                                      "42\r\n", output);
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    {
        // ECL 实测：`置入代码 (123)` / `置入代码 (x)` 编译成功且无任何
        // 新指令（x 不会被 load）；输出与没有这条语句时一致。
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("w39 raw noop: cannot create temp directory");
        }
        const std::string project = common::path_join(directory, "noop");
        Status status = w20d_build_project(
            project, "W39 置入代码非字节集参数",
            "",
            "    .局部变量 x, 整数型\n"
            "    x ＝ 1\n"
            "    置入代码 (123)\n"
            "    置入代码 (x)\n"
            "    标准输出 (, 到文本 (x) ＋ 字符 (10))\n");
        if (status.ok()) {
            std::string output;
            status = w20d_compile_run("w39_inline_machine_code_noop", project,
                                      "1\r\n", output);
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    return {};
}

// 类静态局部：启动时构造一次（C），跨调用保持计数（1,2），退出析构一次（D）。
// 与 tmp/staticcls-probe 的 ECL 对拍一致。
Status test_w39_class_static_local() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w39 class static: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "classstatic");
    Status status = w20c2a_build_project(
        project, "W39 类静态局部",
        "计数器.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 计数器\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        "    n ＝ 0\n"
        "    标准输出 (, “C”)\n"
        ".子程序 _销毁, , , 析构\n"
        "    标准输出 (, “D”)\n"
        ".子程序 加, 整数型, 公开, 加一\n"
        "    n ＝ n ＋ 1\n"
        "    返回 (n)\n",
        "");
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main, , W39 类静态局部\n"
            ".子程序 取计数, 整数型\n"
            "    .局部变量 c, 计数器, 静态\n"
            "    返回 (c.加 ())\n"
            ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
            "    标准输出 (, 到文本 (取计数 ()) ＋ “,” ＋ "
            "到文本 (取计数 ()) ＋ 字符 (10))\n"
            "    返回 (0)\n");
    }
    if (status.ok()) {
        std::string output;
        status = w20c2a_compile_run("w39_class_static_local", project,
                                    "C1,2\r\nD", output);
    }
    remove_directory_tree(directory);
    return status;
}

// 字节集元素成员数组：自定义类型定长数组（加入成员/下标读写/数量/长度）
// 与类程序集动态数组（0 维）分别对拍 ECL；自定义类型 0 维按 ECL 10019 拒绝。
Status test_w39_binary_member_array() {
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("w39 bin member: cannot create temp directory");
        }
        const std::string project = common::path_join(directory, "struct");
        Status status = w20d_build_project(
            project, "W39 字节集成员数组",
            ".数据类型 容器, , 测试结构\n"
            ".成员 b, 字节集, , \"2\"\n",
            "    .局部变量 c, 容器\n"
            "    .局部变量 x, 字节集\n"
            "    .局部变量 y, 字节集\n"
            "    c.b [1] ＝ { 1, 2, 3 }\n"
            "    c.b [2] ＝ { 4, 5 }\n"
            "    标准输出 (, “N=” ＋ 到文本 (取数组成员数 (c.b)) ＋ "
            "“,L1=” ＋ 到文本 (取字节集长度 (c.b [1])) ＋ “,L2=” ＋ "
            "到文本 (取字节集长度 (c.b [2])) ＋ 字符 (10))\n"
            "    c.b [2] ＝ { 9, 8, 7, 6 }\n"
            "    y ＝ c.b [2]\n"
            "    标准输出 (, “L2b=” ＋ 到文本 (取字节集长度 (y)) ＋ "
            "“,B=” ＋ 到文本 (y [1]) ＋ “,” ＋ 到文本 (y [4]) ＋ "
            "字符 (10))\n"
            "    x ＝ { 7, 7 }\n"
            "    加入成员 (c.b, x)\n"
            "    标准输出 (, “N2=” ＋ 到文本 (取数组成员数 (c.b)) ＋ "
            "“,L3=” ＋ 到文本 (取字节集长度 (c.b [3])) ＋ 字符 (10))\n");
        if (status.ok()) {
            std::string output;
            status = w20d_compile_run(
                "w39_binary_member_struct", project,
                "N=2,L1=3,L2=2\r\nL2b=4,B=9,6\r\nN2=3,L3=2\r\n", output);
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("w39 bin class member: cannot create temp directory");
        }
        const std::string project = common::path_join(directory, "class");
        Status status = w20c2a_build_project(
            project, "W39 类字节集成员数组", "容器.class.e.txt",
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 容器\n"
            ".程序集变量 b, 字节集, , \"0\"\n"
            ".子程序 加入_b, , 公开\n"
            ".参数 v, 字节集\n"
            "    加入成员 (b, v)\n"
            ".子程序 置_b_项, , 公开\n"
            ".参数 i, 整数型\n"
            ".参数 v, 字节集\n"
            "    b [i] ＝ v\n"
            ".子程序 取_b_项, 字节集, 公开\n"
            ".参数 i, 整数型\n"
            "    返回 (b [i])\n"
            ".子程序 取_b_数, 整数型, 公开\n"
            "    返回 (取数组成员数 (b))\n"
            ".子程序 取_b_长度, 整数型, 公开\n"
            ".参数 i, 整数型\n"
            "    返回 (取字节集长度 (b [i]))\n",
            "    .局部变量 c, 容器\n"
            "    .局部变量 x, 字节集\n"
            "    .局部变量 y, 字节集\n"
            "    x ＝ { 1, 2, 3 }\n"
            "    c.加入_b (x)\n"
            "    x ＝ { 4, 5 }\n"
            "    c.加入_b (x)\n"
            "    c.置_b_项 (2, { 9, 8, 7, 6 })\n"
            "    y ＝ c.取_b_项 (1)\n"
            "    标准输出 (, “N=” ＋ 到文本 (c.取_b_数 ()) ＋ "
            "“,L1=” ＋ 到文本 (取字节集长度 (y)) ＋ “,L2=” ＋ "
            "到文本 (c.取_b_长度 (2)) ＋ “,B=” ＋ "
            "到文本 (y [2]) ＋ 字符 (10))\n");
        if (status.ok()) {
            std::string output;
            status = w20c2a_compile_run(
                "w39_binary_member_class", project,
                "N=2,L1=3,L2=4,B=2\r\n", output);
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("w39 bin dynamic: cannot create temp directory");
        }
        const std::string project = common::path_join(directory, "dynamic");
        Status status = w20d_build_project(
            project, "W39 字节集动态成员数组",
            ".数据类型 容器, , 测试结构\n"
            ".成员 b, 字节集, , \"0\"\n",
            "    .局部变量 c, 容器\n");
        if (status.ok()) {
            const std::string exe_path =
                common::path_join(directory, "dynamic.exe");
            const CliResult cli = run_cli({"exe", project, exe_path});
            const std::string all = cli.out + cli.err;
            if (cli.code == 0) {
                status = fail("w39 bin dynamic: unexpected success");
            } else if (all.find("10019") == std::string::npos) {
                status = fail("w39 bin dynamic: missing 10019: " + all);
            }
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    return {};
}

// W41：内联伪命令（选择/取程序名称）作为**文本实参**时的表达式类型。
// 回归：infer_expr 曾在伪命令 case 内直接 return，绕过 expr_types/
// expr_ready 写入，调用方 type_of() 回落 Int，于是误报
// “text parameter ... requires a text argument”（窗口事件 138 条的根因）。
// 同一用例顺带覆盖数组字面量 `#常量` 元素（.e 的 LitKind::Const）按常量
// 值构造静态块。
Status test_w41_inline_pseudo_memo() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w41: cannot create temp directory");
    const std::string project = common::path_join(directory, "proj");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w41_synth\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W41 inline pseudo type memo\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(common::path_join(project, "常量.e.txt"),
                                ".版本 2\n.常量 基准, \"3\"\n");
    }
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".程序集 main, , W41\n"
            "\n"
            ".子程序 显示, , , 打印文本长度\n"
            ".参数 文本, 文本型\n"
            "    标准输出 (, 到文本 (取文本长度 (文本)) ＋ “|”)\n"
            "\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 单位组, 整数型, , \"0\"\n"
            "    显示 (选择 (真, “a”, “b”))\n"
            "    显示 (取程序名称 (1))\n"
            "    单位组 ＝ { #基准, 5 }\n"
            "    标准输出 (, 到文本 (单位组 [1]) ＋ “,” ＋ 到文本 "
            "(单位组 [2]) ＋ 字符 (10))\n"
            "    返回 (0)\n");
    }
    const std::string e_path = common::path_join(directory, "w41.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w41: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    const std::string exe_path = common::path_join(directory, "w41.exe");
    if (status.ok()) {
        const CliResult built = run_cli({"exe", e_path, exe_path});
        if (built.code != 0 ||
            !exe_build_ok(built.out)) {
            status = fail("w41: exe code=" + std::to_string(built.code) +
                          " out=" + built.out + " err=" + built.err);
        }
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string stdout_bytes;
        status = run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (status.ok() && exit_code != 0) {
            status = fail("w41: exe exit code " +
                          std::to_string(exit_code));
        }
        // 选择→"a"(长度 1)、取程序名称(1)→"_启动子程序"(GBK 11B)、
        // 数组 #基准→3 / 5。
        if (status.ok() && stdout_bytes != "1|11|3,5\r\n") {
            status = fail("w41: stdout " + w18_escape(stdout_bytes) +
                          " != [1|11|3,5\\r\\n]");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// W41：文本属性赋值右侧为 `选择(...)` 时不得误报“文本属性收到非文本”
// （客户端 5 条降级的根因）。这里做编译级验收：旧实现会把创建事件降级成
// 空实现并打印“拒绝非文本赋值”；窗口运行期读回由 --full 的 W25 用例覆盖。
Status test_w41_select_property_write() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w41: cannot create temp directory");
    const std::string project = common::path_join(directory, "proj");
    const std::string marker =
        w25_forward_slashes(common::path_join(directory, "w41_prop.txt"));
    const std::string window_code =
        ".子程序 _窗口1_创建完毕\n"
        "    按钮1.标题 ＝ 选择 (真, “M”, “0”)\n"
        "    写到文件 (“" +
        marker + "”, 到字节集 (按钮1.标题))\n";
    Status status = w24_write_project(project, kW25PropertyForm, window_code,
                                      "    载入 (窗口1, , 假)\n");
    const std::string e_path = common::path_join(directory, "w41_prop.e");
    const std::string exe_path =
        common::path_join(directory, "w41_prop.exe");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w41_prop: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    if (status.ok()) {
        const CliResult built = run_cli({"exe", e_path, exe_path});
        if (built.code != 0 ||
            !exe_build_ok(built.out)) {
            status = fail("w41_prop: exe code=" +
                          std::to_string(built.code) + " out=" + built.out +
                          " err=" + built.err);
        } else if (built.err.find("拒绝非文本") != std::string::npos ||
                   built.err.find("未编译") != std::string::npos) {
            status = fail("w41_prop: 文本属性被误判降级: " + built.err);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// W42：批 1/2 关键回归。
// 1) `多项选择`/`交换变量`/`到字节` 作为表达式或语句的执行语义。
//    ECL：多项选择索引与全部分支按源码顺序急切求值；交换变量只换值，
//    支持变量/数组元素/文本；到字节 返回 BYTE（按整数读回）。
Status test_w42_choose_xchg_runtime() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w42: cannot create temp directory");
    const std::string project = common::path_join(directory, "proj");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w42_choose\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W42 choose/xchg/to-byte\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".程序集 main, , W42\n"
            "\n"
            ".子程序 取A, 整数型\n"
            "    标准输出 (, “A”)\n"
            "    返回 (1)\n"
            "\n"
            ".子程序 取B, 整数型\n"
            "    标准输出 (, “B”)\n"
            "    返回 (2)\n"
            "\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 i, 整数型\n"
            "    .局部变量 j, 整数型\n"
            "    .局部变量 t1, 文本型\n"
            "    .局部变量 t2, 文本型\n"
            "    .局部变量 arr, 整数型, , \"3\"\n"
            "    i ＝ 多项选择 (2, 取A (), 取B ())\n"
            "    标准输出 (, 到文本 (i) ＋ “|”)\n"
            "    i ＝ 10\n"
            "    j ＝ 20\n"
            "    交换变量 (i, j)\n"
            "    标准输出 (, 到文本 (i) ＋ “,” ＋ 到文本 (j) ＋ “|”)\n"
            "    t1 ＝ “A”\n"
            "    t2 ＝ “B”\n"
            "    交换变量 (t1, t2)\n"
            "    标准输出 (, t1 ＋ t2 ＋ “|”)\n"
            "    arr [1] ＝ 5\n"
            "    arr [2] ＝ 7\n"
            "    交换变量 (arr [1], arr [2])\n"
            "    标准输出 (, 到文本 (arr [1]) ＋ “,” ＋ 到文本 (arr [2]) "
            "＋ “|”)\n"
            "    i ＝ 3\n"
            "    arr [i － 1] ＝ 9\n"
            "    交换变量 (arr [i － 2], arr [i － 1])\n"
            "    标准输出 (, 到文本 (arr [1]) ＋ “,” ＋ 到文本 (arr [2]) "
            "＋ “|”)\n"
            "    标准输出 (, 到文本 (到字节 (“65”)) ＋ 字符 (10))\n"
            "    返回 (0)\n");
    }
    const std::string e_path = common::path_join(directory, "w42.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w42: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    const std::string exe_path = common::path_join(directory, "w42.exe");
    if (status.ok()) {
        const CliResult built = run_cli({"exe", e_path, exe_path});
        if (built.code != 0 ||
            !exe_build_ok(built.out)) {
            status = fail("w42: exe code=" + std::to_string(built.code) +
                          " out=" + built.out + " err=" + built.err);
        }
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string stdout_bytes;
        status = run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (status.ok() && exit_code != 0) {
            status = fail("w42: exe exit code " + std::to_string(exit_code));
        }
        // 多项选择急切求值 → AB2；交换整数/文本/数组元素（含下标为表达式
        // 的 IndexKind::Call 目标）；到字节("65")=65。
        if (status.ok() &&
            stdout_bytes != "AB2|20,10|BA|7,5|9,7|65\r\n") {
            status = fail("w42: stdout " + w18_escape(stdout_bytes) +
                          " != [AB2|20,10|BA|7,5|9,7|65\\r\\n]");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 2) 多项选择常量索引越界：ECL 10085（编译期）。
Status test_w42_choose_const_oob() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w42_oob: cannot create temp directory");
    const std::string project = common::path_join(directory, "proj");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w42_oob\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W42 choose const oob\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".程序集 main, , W42\n"
            "\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 i, 整数型\n"
            "    i ＝ 多项选择 (3, “a”, “b”)\n"
            "    返回 (i)\n");
    }
    const std::string e_path = common::path_join(directory, "w42_oob.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w42_oob: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    if (status.ok()) {
        const CliResult built = run_cli(
            {"exe", e_path, common::path_join(directory, "w42_oob.exe")});
        const std::string all = built.out + built.err;
        if (built.code == 0) {
            status = fail("w42_oob: 常量索引越界未被拒绝");
        } else if (all.find("10085") == std::string::npos) {
            status = fail("w42_oob: 缺少 10085: " + all);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 3) 字节集 n 元 `＋`：`b ＋ {1} ＋ {2}` 在 .e 里是 3 实参 CallExpr，
//    类型推断与发射都必须按“Binary + 数值数组字面量”提升。
Status test_w42_byteset_variadic() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w42_bin: cannot create temp directory");
    const std::string project = common::path_join(directory, "proj");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w42_bin\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W42 byteset variadic\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".程序集 main, , W42\n"
            "\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 b, 字节集\n"
            "    .局部变量 c, 字节集\n"
            "    b ＝ { 5 }\n"
            "    c ＝ b ＋ { 1 } ＋ { 2 }\n"
            "    标准输出 (, 到文本 (取字节集长度 (c)) ＋ “,” ＋ 到文本 "
            "(c [1]) ＋ “,” ＋ 到文本 (c [2]) ＋ “,” ＋ 到文本 (c [3]) "
            "＋ 字符 (10))\n"
            "    返回 (0)\n");
    }
    const std::string e_path = common::path_join(directory, "w42_bin.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w42_bin: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    const std::string exe_path = common::path_join(directory, "w42_bin.exe");
    if (status.ok()) {
        const CliResult built = run_cli({"exe", e_path, exe_path});
        if (built.code != 0 ||
            !exe_build_ok(built.out)) {
            status = fail("w42_bin: exe code=" +
                          std::to_string(built.code) + " out=" + built.out +
                          " err=" + built.err);
        } else if (built.err.find("byteset operator") != std::string::npos) {
            status = fail("w42_bin: 字节集 n 元 + 仍降级: " + built.err);
        }
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string stdout_bytes;
        status = run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (status.ok() && exit_code != 0) {
            status = fail("w42_bin: exe exit code " +
                          std::to_string(exit_code));
        }
        if (status.ok() && stdout_bytes != "3,5,1,2\r\n") {
            status = fail("w42_bin: stdout " + w18_escape(stdout_bytes) +
                          " != [3,5,1,2\\r\\n]");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 4) 交换变量两侧类型必须完全一致（ECL 10157 语义）。
Status test_w42_xchg_type_mismatch() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w42_xchg: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "proj");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w42_xchg\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W42 xchg type mismatch\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".程序集 main, , W42\n"
            "\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 i, 整数型\n"
            "    .局部变量 t, 文本型\n"
            "    i ＝ 1\n"
            "    t ＝ “a”\n"
            "    交换变量 (i, t)\n"
            "    返回 (0)\n");
    }
    const std::string e_path = common::path_join(directory, "w42_xchg.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w42_xchg: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    if (status.ok()) {
        const CliResult built = run_cli(
            {"exe", e_path, common::path_join(directory, "w42_xchg.exe")});
        const std::string all = built.out + built.err;
        if (built.code == 0) {
            status = fail("w42_xchg: 类型不一致未被拒绝");
        } else if (all.find("10157") == std::string::npos ||
                   all.find("两个变量参数的数据类型必须完全一致") ==
                       std::string::npos) {
            status = fail("w42_xchg: 缺少 10157 原文: " + all);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- 2026-11-11 backlog ECL 定标修复（#1/#2/#3/#4/#5/#6） ----------

Status r_backlog_compile_run(std::string_view label, std::string_view input,
                             std::string_view expected) {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail(std::string(label) + ": cannot create temp directory");
    }
    const std::string exe_path =
        common::path_join(directory, std::string(label) + ".exe");
    auto result =
        run_cli({"exe", "--static", std::string(input), exe_path});
    if (result.code != 0 ||
        !exe_build_ok(result.out)) {
        remove_directory_tree(directory);
        return fail(std::string(label) + ": exe failed code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    int exit_code = -1;
    std::string stdout_bytes;
    const Status run_status =
        run_executable_capture(exe_path, exit_code, stdout_bytes);
    remove_directory_tree(directory);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail(std::string(label) + ": exit code " +
                    std::to_string(exit_code));
    }
    if (stdout_bytes != expected) {
        return fail(std::string(label) + ": stdout " +
                    w18_escape(stdout_bytes) + " != " +
                    w18_escape(expected));
    }
    return {};
}


Status r_backlog_check_ok(std::string_view label, std::string_view input) {
    const CliResult result = run_cli({"check", std::string(input)});
    if (result.code != 0) {
        return fail(std::string(label) + ": check failed code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    return {};
}

// #1 交换变量 定长 ↔ 动态数组（ECL: 1:8|3:1，进程正常退出）。
Status test_r_backlog_swap_array_shape() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r1: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "proj");
    Status status = w20d_build_project(
        project, "R1 swap array", "",
        "    .局部变量 a, 整数型, , \"3\"\n"
        "    .局部变量 d, 整数型, , \"0\"\n"
        "    a [1] ＝ 1\n"
        "    a [2] ＝ 2\n"
        "    a [3] ＝ 3\n"
        "    加入成员 (d, 8)\n"
        "    交换变量 (a, d)\n"
        "    标准输出 (, 到文本 (取数组成员数 (a)) ＋ “:” ＋ "
        "到文本 (a [1]) ＋ “|” ＋ 到文本 (取数组成员数 (d)) ＋ “:” ＋ "
        "到文本 (d [1]))\n");
    if (status.ok()) {
        status = r_backlog_compile_run("r1_txt", project, "1:8|3:1");
    }
    if (status.ok()) {
        const std::string e_path = common::path_join(directory, "r1.e");
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("r1: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        } else {
            status = r_backlog_compile_run("r1_e", e_path, "1:8|3:1");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// #2 数组字面量含 #常量（ECL: 1:7，txt 与 .e 两通路）。
Status test_r_backlog_const_literal_array() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r2: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "proj");
    Status status = w20d_build_project(
        project, "R2 const literal", "",
        "    .局部变量 a, 整数型, , \"0\"\n"
        "    加入成员 (a, { #K })\n"
        "    标准输出 (, 到文本 (取数组成员数 (a)) ＋ “:” ＋ "
        "到文本 (a [1]))\n");
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(project, "常量.e.txt"),
            ".版本 2\n"
            ".常量 K, \"7\"\n");
    }
    if (status.ok()) status = r_backlog_check_ok("r2_check", project);
    if (status.ok()) {
        status = r_backlog_compile_run("r2_txt", project, "1:7");
    }
    if (status.ok()) {
        const std::string e_path = common::path_join(directory, "r2.e");
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("r2: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        } else {
            status = r_backlog_compile_run("r2_e", e_path, "1:7");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// #3 类元素数组继承协变：基数组持派生对象；虚方法读 2，退出时按运行期
// 类分派 `_销毁`（ECL 同源输出 1:2DBDB）。
Status test_r_backlog_class_covariant() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r3: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "proj");
    Status status = w20c2a_build_project(
        project, "R3 class covariant", "基.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 基\n"
        ".子程序 值, 整数型, 公开\n"
        "    返回 (1)\n"
        ".子程序 _销毁\n"
        "    标准输出 (, “B”)\n",
        "    .局部变量 arr, 基, , \"0\"\n"
        "    .局部变量 c, 子\n"
        "    加入成员 (arr, c)\n"
        "    标准输出 (, 到文本 (取数组成员数 (arr)) ＋ “:” ＋ "
        "到文本 (arr [1].值 ()))\n");
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "子.class.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 子\n"
            ".继承 基\n"
            ".子程序 值, 整数型, 公开\n"
            "    返回 (2)\n"
            ".子程序 _销毁\n"
            "    标准输出 (, “D”)\n");
    }
    if (status.ok()) {
        status = r_backlog_compile_run("r3_txt", project, "1:2DBDB");
    }
    remove_directory_tree(directory);
    return status;
}

// #4 自定义类型动态数组成员 "0" → ECL 10019；类程序集动态成员数组允许。
Status test_r_backlog_member_array_zero() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r4: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "bad");
    Status status = w20d_build_project(
        project, "R4 member zero",
        ".数据类型 容器\n"
        ".成员 b, 字节集, , \"0\"\n",
        "");
    if (status.ok()) {
        status = r_backlog_check_has("r4_txt", project,
                                     "ECL_10019");
    }
    if (status.ok()) {
        // 2026-12-02 用户要求：message 必须列出「类型名.成员名 维长 0」
        // 与修复提示。
        status = r_backlog_check_has(
            "r4_txt_message", project,
            "错误(10019): 容器.b 维长 0：自定义数据类型成员数组必须指定 "
            "≥1 的维长。");
    }
    if (status.ok()) {
        // 成员上下文仍保留在结构化字段里（JSON `name`）。
        const CliResult json = run_cli({"check", project, "--json"});
        if ((json.out + json.err).find("\"name\": \"b\"") ==
            std::string::npos) {
            status = fail("r4_txt_name: check --json 缺少 name=b");
        }
    }
    if (status.ok()) {
        const std::string e_path = common::path_join(directory, "r4.e");
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("r4: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        } else {
            status = r_backlog_check_has("r4_e", e_path, "ECL_10019");
        }
    }
    if (status.ok()) {
        const std::string cls = common::path_join(directory, "cls");
        status = w20c2a_build_project(
            cls, "R4 class dynamic member", "计数.class.e.txt",
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 计数\n"
            ".程序集变量 a, 整数型, , \"0\"\n",
            "");
        if (status.ok()) status = r_backlog_check_ok("r4_class", cls);
    }
    remove_directory_tree(directory);
    return status;
}

// 2026-12-02（边界修正）：只有自定义数据类型（TypeDecl）成员数组维长 0
// 报 ECL_10019；类程序集成员数组与普通/窗口程序集变量数组长度 0 合法。
// `ECXX_DYNAMIC_MEMBER_CLAMP=1` 仅对模块导入恢复旧的“钳制为 1 + warning”
// 排查行为。
Status test_ecl_10019_type_member_array_fatal() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("10019: cannot create temp directory");
    const auto config = [](int program_type, const std::string& modules) {
        return "{\n"
               "    \"程序类型\": " + std::to_string(program_type) + ",\n"
               "    \"名称\": \"member_array\",\n"
               "    \"作者\": \"\",\n"
               "    \"描述\": \"\",\n"
               "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
               "    \"支持库\": [\"krnln\"],\n"
               "    \"模块\": " + modules + "\n}";
    };
    const auto code_with_type = [](const std::string& type_member_dim,
                                   const std::string& extra) {
        return ".版本 2\n"
               ".支持库 krnln\n"
               ".数据类型 容器, 公开\n"
               ".成员 数组, 整数型, , \"" + type_member_dim + "\"\n" +
               extra;
    };
    Status status;
    // 1) 维长 0：check/exe/ec/epk 全部 rc!=0 且不产出目标文件。
    const std::string bad = common::path_join(directory, "bad");
    if (status.ok()) {
        status = w13b_write_project(
            bad, {{"配置.config.json", config(1, "[]")},
                  {"代码/main.static.e.txt",
                   code_with_type("0",
                                  ".程序集 main\n"
                                  ".子程序 _启动子程序, 整数型\n"
                                  "    返回 (0)\n")}});
    }
    if (status.ok()) {
        status = r_backlog_check_has("10019_check", bad, "ECL_10019");
    }
    if (status.ok()) {
        status = r_backlog_check_has("10019_check_msg", bad,
                                     "容器.数组 维长 0");
    }
    if (status.ok()) {
        const std::string exe_path = common::path_join(directory, "bad.exe");
        const CliResult exe = run_cli({"exe", bad, exe_path});
        if (exe.code == 0 || common::path_exists(exe_path)) {
            status = fail("10019_exe: rc=" + std::to_string(exe.code) +
                          " exists=" +
                          (common::path_exists(exe_path) ? "yes" : "no"));
        }
    }
    const std::string bad_mod = common::path_join(directory, "badmod");
    if (status.ok()) {
        status = w13b_write_project(
            bad_mod,
            {{"配置.config.json", config(1000, "[]")},
             {"代码/mod.static.e.txt",
              code_with_type("0",
                             ".程序集 mod\n"
                             ".子程序 取数, 整数型, 公开\n"
                             "    返回 (1)\n")}});
    }
    if (status.ok()) {
        const std::string ec_path = common::path_join(directory, "bad.ec");
        const CliResult ec = run_cli({"ec", bad_mod, ec_path});
        if (ec.code == 0 || common::path_exists(ec_path)) {
            status = fail("10019_ec: rc=" + std::to_string(ec.code) +
                          " err=" + ec.err);
        }
    }
    if (status.ok()) {
        const std::string epk_path =
            common::path_join(directory, "badmod.epk");
        const CliResult epk = run_cli({"epk", bad_mod, epk_path});
        if (epk.code == 0 || common::path_exists(epk_path)) {
            status = fail("10019_epk: rc=" + std::to_string(epk.code) +
                          " err=" + epk.err);
        }
    }
    // 2) 维长 1/2 正例：check rc=0。
    for (const std::string_view dim : {"1", "2"}) {
        if (!status.ok()) break;
        const std::string good = common::path_join(
            directory, "good" + std::string(dim));
        status = w13b_write_project(
            good, {{"配置.config.json", config(1, "[]")},
                   {"代码/main.static.e.txt",
                    code_with_type(std::string(dim),
                                   ".程序集 main\n"
                                   ".子程序 _启动子程序, 整数型\n"
                                   "    返回 (0)\n")}});
        if (status.ok()) {
            const CliResult check = run_cli({"check", good});
            if (check.code != 0) {
                status = fail("10019_good" + std::string(dim) +
                              ": rc=" + std::to_string(check.code) +
                              " err=" + check.err);
            }
        }
    }
    // 3) 普通数组（局部/全局/程序集变量）长度 0 不误伤。
    if (status.ok()) {
        const std::string normal = common::path_join(directory, "normal");
        status = w13b_write_project(
            normal,
            {{"配置.config.json", config(1, "[]")},
             {"代码/main.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 main\n"
              ".程序集变量 程序集数组, 整数型, , \"0\"\n"
              ".子程序 _启动子程序, 整数型\n"
              ".局部变量 局部数组, 整数型, , \"0\"\n"
              "    返回 (0)\n"},
             {"全局变量.e.txt",
              ".版本 2\n\n.全局变量 全局数组, 整数型, , \"0\"\n"}});
        if (status.ok()) {
            const CliResult check = run_cli({"check", normal});
            if (check.code != 0) {
                status = fail("10019_normal: rc=" +
                              std::to_string(check.code) +
                              " err=" + check.err);
            }
        }
    }
    // 3a) 窗口程序集变量数组（元素是自定义类型）长度 0 合法。
    if (status.ok()) {
        const std::string winproj = common::path_join(directory, "winasm");
        status = w13b_write_project(
            winproj,
            {{"配置.config.json", config(1, "[]")},
             {"自定义类型.e.txt",
              ".版本 2\n\n.数据类型 元素, 公开\n.成员 x, 整数型\n"},
             {"代码/程序集1.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 程序集1\n"
              ".子程序 _启动子程序, 整数型\n"
              "    返回 (0)\n"},
             {"代码/窗口程序集_窗口1.form.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 窗口程序集_窗口1\n"
              ".程序集变量 窗口数组, 元素, , \"0\"\n"},
             {"窗口/窗口1.form.json",
              w23_form_json("窗口1", "窗口程序集_窗口1")}});
        if (status.ok()) {
            const CliResult check = run_cli({"check", winproj});
            if (check.code != 0) {
                status = fail("10019_window: rc=" +
                              std::to_string(check.code) +
                              " err=" + check.err);
            }
        }
    }
    // 3b) 模块普通程序集变量数组（元素是自定义类型）长度 0 合法：
    // 导入时不得当作“结构成员”钳制/报错。
    const std::string flatmod_dir = common::path_join(directory, "flatmod");
    const std::string flatmod_ec = common::path_join(directory, "flatmod.ec");
    if (status.ok()) {
        status = w13b_write_project(
            flatmod_dir,
            {{"配置.config.json", config(1000, "[]")},
             {"代码/mod.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".数据类型 元素, 公开\n"
              ".成员 x, 整数型\n"
              ".程序集 mod\n"
              ".程序集变量 元素数组, 元素, , \"0\"\n"
              ".子程序 取数, 整数型, 公开\n"
              "    返回 (1)\n"}});
    }
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", flatmod_dir, flatmod_ec});
        if (t2e.code != 0) {
            status = fail("10019_flat_import: t2e rc=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    const std::string flat_cons = common::path_join(directory, "flatcons");
    if (status.ok()) {
        status = w13b_write_project(
            flat_cons,
            {{"配置.config.json", config(1, "[\"flatmod.ec\"]")},
             {"代码/main.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 main\n"
              ".子程序 _启动子程序, 整数型\n"
              "    返回 (取数 ())\n"}});
        if (status.ok()) {
            auto bytes = common::read_all(flatmod_ec);
            if (!bytes.ok()) {
                status = bytes.status();
            } else {
                status = common::write_all(
                    common::path_join(flat_cons, "flatmod.ec"),
                    std::span<const std::uint8_t>(bytes.value().data(),
                                                  bytes.value().size()));
            }
        }
    }
    if (status.ok()) {
        const CliResult check = run_cli({"check", flat_cons});
        if (check.code != 0) {
            status = fail("10019_flat_import: rc=" +
                          std::to_string(check.code) +
                          " err=" + check.err);
        }
    }

    // 4) 模块导入路径：只有 TypeDecl 成员维长 0 报错；类成员数组 0 合法。
    const std::string type_mod = common::path_join(directory, "typemod");
    const std::string type_ec = common::path_join(directory, "typemod.ec");
    if (status.ok()) {
        status = w13b_write_project(
            type_mod,
            {{"配置.config.json", config(1000, "[]")},
             {"代码/mod.static.e.txt",
              // 元素是自定义类型：旧 clamp 与回退开关覆盖的正是这种结构数组。
              ".版本 2\n"
              ".支持库 krnln\n"
              ".数据类型 元素\n"
              ".成员 x, 整数型\n"
              ".数据类型 容器, 公开\n"
              ".成员 数组, 元素, , \"0\"\n"
              ".程序集 mod\n"
              ".子程序 取数, 整数型, 公开\n"
              "    返回 (1)\n"}});
    }
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", type_mod, type_ec});
        if (t2e.code != 0) {
            status = fail("10019_import: t2e rc=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    const std::string type_cons = common::path_join(directory, "typecons");
    if (status.ok()) {
        status = w13b_write_project(
            type_cons,
            {{"配置.config.json", config(1, "[\"typemod.ec\"]")},
             {"代码/main.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 main\n"
              ".子程序 _启动子程序, 整数型\n"
              "    返回 (取数 ())\n"}});
        if (status.ok()) {
            auto bytes = common::read_all(type_ec);
            if (!bytes.ok()) {
                status = bytes.status();
            } else {
                status = common::write_all(
                    common::path_join(type_cons, "typemod.ec"),
                    std::span<const std::uint8_t>(bytes.value().data(),
                                                  bytes.value().size()));
            }
        }
    }
    if (status.ok()) {
        status = r_backlog_check_has("10019_import_check", type_cons,
                                     "ECL_10019");
    }
    // 类程序集成员（0x49）数组元素是自定义数据类型、维长 "0"：ECL 实测
    // 编译成功，ecxx 默认（不钳制）也必须 rc=0。
    const std::string cls_mod = common::path_join(directory, "clsmod");
    const std::string cls_ec = common::path_join(directory, "clsmod.ec");
    if (status.ok()) {
        status = w13b_write_project(
            cls_mod,
            {{"配置.config.json", config(1000, "[]")},
             {"代码/mod.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 mod\n"
              ".子程序 取数, 整数型, 公开\n"
              "    返回 (1)\n"},
             // 类必须放在 `*.class.e.txt`（e2t 用文件名区分 0x49/0x09）。
             {"代码/容器类.class.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 容器类, 公开, 模块公开类\n"
              ".程序集变量 点数组, 点, , \"0\"\n"
              ".子程序 _初始化, , , 构造\n"
              ".子程序 _销毁, , , 析构\n"},
             {"自定义类型.e.txt",
              ".版本 2\n\n.数据类型 点, 公开\n.成员 x, 整数型\n"}});
    }
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", cls_mod, cls_ec});
        if (t2e.code != 0) {
            status = fail("10019_cls_import: t2e rc=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    const std::string cls_cons = common::path_join(directory, "clscons");
    if (status.ok()) {
        status = w13b_write_project(
            cls_cons,
            {{"配置.config.json", config(1, "[\"clsmod.ec\"]")},
             {"代码/main.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 main\n"
              ".子程序 _启动子程序, 整数型\n"
              "    返回 (取数 ())\n"}});
        if (status.ok()) {
            auto bytes = common::read_all(cls_ec);
            if (!bytes.ok()) {
                status = bytes.status();
            } else {
                status = common::write_all(
                    common::path_join(cls_cons, "clsmod.ec"),
                    std::span<const std::uint8_t>(bytes.value().data(),
                                                  bytes.value().size()));
            }
        }
    }
    if (status.ok()) {
        const CliResult check = run_cli({"check", cls_cons});
        if (check.code != 0) {
            status = fail("10019_cls_import: rc=" +
                          std::to_string(check.code) +
                          " err=" + check.err);
        }
    }
    // 5) 回退开关：模块导入维长 0 重新钳制为 1，check rc=0。
    if (status.ok()) {
        _putenv("ECXX_DYNAMIC_MEMBER_CLAMP=1");
        const CliResult fallback = run_cli({"check", type_cons});
        _putenv("ECXX_DYNAMIC_MEMBER_CLAMP=");
        if (fallback.code != 0) {
            status = fail("10019_fallback: rc=" +
                          std::to_string(fallback.code) +
                          " err=" + fallback.err);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// AS_RECEIVE_VAR（state bit2）标量接收变量：ECL 实测传变量槽地址
// （MDATA {lo=&slot, hi=0, dt=声明类型}），库把结果写回槽。
// ECL 输出（tmp/r-rest/asrv_scalar/run_ecl.out）逐字节为
// `out=HI\r\r\n|err=|rc=0\r\n`（cmd 自带 \r\n + 字符(10)）。
Status test_r_backlog_receive_var_scalar() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r7: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "proj");
    Status status = w20d_build_project(
        project, "R7 AS_RECEIVE_VAR scalar", "",
        "    .局部变量 out, 文本型\n"
        "    .局部变量 err, 文本型\n"
        "    .局部变量 rc, 整数型\n"
        "    运行控制台程序 (“cmd /c echo HI”, out, err, rc)\n"
        "    标准输出 (, “out=” ＋ out ＋ “|err=” ＋ err ＋ “|rc=” ＋ "
        "到文本 (rc) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = r_backlog_compile_run("r7_txt", project,
                                       "out=HI\r\r\n|err=|rc=0\r\n");
    }
    remove_directory_tree(directory);
    return status;
}

// AS_RECEIVE_VAR 组件目标：`复制窗口组件(src, dst/arr[1])` 传 8B 组件槽
// 地址（lo=&slot, hi=0, dt=组件类型码），不是按值 {obj,unit}。
// 零初始化组件的复制在 ECL/ecxx 都不产生输出，运行退出码 0。
Status test_r_backlog_receive_var_component() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r8: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "proj");
    Status status = w20d_build_project(
        project, "R8 AS_RECEIVE_VAR component", "",
        "    .局部变量 src, 按钮\n"
        "    .局部变量 dst, 按钮\n"
        "    .局部变量 arr, 按钮, , \"0\"\n"
        "    重定义数组 (arr, 假, 2)\n"
        "    复制窗口组件 (src, dst)\n"
        "    复制窗口组件 (src, arr [1])\n");
    if (status.ok()) {
        status = r_backlog_compile_run("r8_txt", project, "");
    }
    remove_directory_tree(directory);
    return status;
}

// 组件型用户方法 `参考` 形参：ECL 调用方压 4B 槽地址、被调方解引用取
// {obj,unit}、`ret 4`（tmp/r-rest/comp_ref/ecl.dis）。这里用不访问属性
// 的取一() 验证形参槽宽/清栈（两次调用后栈必须平衡），输出 "00\r\n"。
Status test_r_backlog_component_ref_param() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r9: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "proj");
    Status status = w20d_build_project(
        project, "R9 component ref param",
        ".子程序 取一, 整数型, , 参考参数\n"
        ".参数 p, 编辑框, 参考\n"
        "    返回 (0)\n",
        "    .局部变量 one, 编辑框\n"
        "    .局部变量 arr, 编辑框, , \"0\"\n"
        "    重定义数组 (arr, 假, 1)\n"
        "    标准输出 (, 到文本 (取一 (arr [1])) ＋ "
        "到文本 (取一 (one)) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = r_backlog_compile_run("r9_txt", project, "00\r\n");
    }
    remove_directory_tree(directory);
    return status;
}

// 类程序集变量的自定义类型动态成员数组 `"0"`：ECL 1.2.5.7 接受并输出
// `7\r\n`（tmp/r-rest/member_array_class_struct/run_ecl.out）；结构体
// （.数据类型）成员的 `"0"` 仍由 r4 覆盖为 10019。
Status test_r_backlog_class_struct_dynamic_array() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r10: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "proj");
    Status status = w20d_build_project(
        project, "R10 class struct dynamic array", "",
        "    .局部变量 c, 容器\n"
        "    .局部变量 q, Q\n"
        "    q.x ＝ 7\n"
        "    c.加入 (q)\n"
        "    标准输出 (, 到文本 (c.取一 ()) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, "自定义类型.e.txt",
            ".版本 2\n"
            "\n"
            ".数据类型 Q\n"
            ".成员 x, 整数型\n");
    }
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, "代码/容器.class.e.txt",
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".程序集 容器\n"
            ".程序集变量 qs, Q, , \"0\"\n"
            "\n"
            ".子程序 加入, , 公开\n"
            ".参数 q, Q\n"
            "    加入成员 (qs, q)\n"
            "    返回 ()\n"
            "\n"
            ".子程序 取一, 整数型, 公开\n"
            "    返回 (qs [1].x)\n");
    }
    if (status.ok()) {
        status = r_backlog_compile_run("r10_txt", project, "7\r\n");
    }
    remove_directory_tree(directory);
    return status;
}

// #5 取数组成员数(非数组表达式) → 运行期 -1（整数变量与 a[1]）。
Status test_r_backlog_array_count_scalar() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r5: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "proj");
    Status status = w20d_build_project(
        project, "R5 array count scalar", "",
        "    .局部变量 i, 整数型\n"
        "    .局部变量 a, 整数型, , \"2,3\"\n"
        "    a [1] ＝ 1\n"
        "    标准输出 (, “cnt=” ＋ 到文本 (取数组成员数 (i)) ＋ “,” ＋ "
        "到文本 (取数组成员数 (a [1])))\n");
    if (status.ok()) {
        status = r_backlog_compile_run("r5_txt", project, "cnt=-1,-1");
    }
    if (status.ok()) {
        const std::string e_path = common::path_join(directory, "r5.e");
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("r5: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        } else {
            status = r_backlog_compile_run("r5_e", e_path, "cnt=-1,-1");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// #6 交换变量类型不匹配 → ECL 10157 原文（check 与 codegen 一致）。
Status test_r_backlog_swap_error_code() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r6: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "proj");
    Status status = w20d_build_project(
        project, "R6 swap error", "",
        "    .局部变量 i, 整数型\n"
        "    .局部变量 b, 字节型\n"
        "    i ＝ 300\n"
        "    b ＝ 7\n"
        "    交换变量 (i, b)\n");
    if (status.ok()) {
        status = r_backlog_check_has(
            "r6_txt", project, "ECL_10157");
    }
    if (status.ok()) {
        status = r_backlog_check_has(
            "r6_txt_text", project,
            "两个变量参数的数据类型必须完全一致");
    }
    if (status.ok()) {
        const std::string e_path = common::path_join(directory, "r6.e");
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("r6: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        } else {
            status = r_backlog_check_has("r6_e", e_path, "ECL_10157");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- 2026-11-12 自交换 no-op 与确定性产物 ----------

// `交换变量(i, i)` 同一标量变量自交换：no-op，值不变，不破坏相邻变量。
Status test_swap_self_scalar() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w57_scalar: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "proj");
    Status status = w20d_build_project(
        project, "W57 swap self scalar", "",
        "    .局部变量 i, 整数型\n"
        "    .局部变量 j, 整数型\n"
        "    i ＝ 7\n"
        "    j ＝ 9\n"
        "    交换变量 (i, i)\n"
        "    交换变量 (j, j)\n"
        "    交换变量 (i, j)\n"
        "    标准输出 (, 到文本 (i) ＋ “,” ＋ 到文本 (j))\n");
    if (status.ok()) {
        status = r_backlog_compile_run("w57_scalar", project, "9,7");
    }
    remove_directory_tree(directory);
    return status;
}

// `交换变量(a, a)` 同一数组变量自交换（定长/动态/下标元素/文本）：
// 直接 no-op，不克隆/不释放；值保持不变，进程正常退出。
Status test_swap_self_array() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w57_array: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "proj");
    Status status = w20d_build_project(
        project, "W57 swap self array", "",
        "    .局部变量 a, 整数型, , \"3\"\n"
        "    .局部变量 d, 整数型, , \"0\"\n"
        "    .局部变量 s, 文本型\n"
        "    a [1] ＝ 1\n"
        "    a [2] ＝ 2\n"
        "    a [3] ＝ 3\n"
        "    加入成员 (d, 8)\n"
        "    交换变量 (a, a)\n"
        "    交换变量 (d, d)\n"
        "    交换变量 (a [2], a [2])\n"
        "    s ＝ “X”\n"
        "    交换变量 (s, s)\n"
        "    标准输出 (, 到文本 (取数组成员数 (d)) ＋ “:” ＋ "
        "到文本 (d [1]) ＋ “|” ＋ 到文本 (取数组成员数 (a)) ＋ “:” ＋ "
        "到文本 (a [1]) ＋ “,” ＋ 到文本 (a [2]) ＋ “,” ＋ "
        "到文本 (a [3]) ＋ “|” ＋ s)\n");
    if (status.ok()) {
        status = r_backlog_compile_run("w57_array", project, "1:8|3:1,2,3|X");
    }
    remove_directory_tree(directory);
    return status;
}

// 同一工程连续两次 exe 编译：PE COFF TimeDateStamp 固定为 0，sha256 相同。
Status test_pe_timestamp_deterministic() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w57_pe: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "proj");
    Status status = w20d_build_project(
        project, "W57 deterministic PE", "",
        "    .局部变量 i, 整数型\n"
        "    i ＝ 1\n"
        "    标准输出 (, 到文本 (i))\n");
    const std::string first = common::path_join(directory, "det1.exe");
    const std::string second = common::path_join(directory, "det2.exe");
    for (const std::string* output : {&first, &second}) {
        if (!status.ok()) break;
        const CliResult result = run_cli({"exe", project, *output});
        if (result.code != 0 ||
            !exe_build_ok(result.out)) {
            status = fail("w57_pe: exe 失败 code=" +
                          std::to_string(result.code) + " out=" + result.out +
                          " err=" + result.err);
        }
    }
    auto read_first = common::read_all(first);
    auto read_second = common::read_all(second);
    if (status.ok() && (!read_first.ok() || !read_second.ok())) {
        status = fail("w57_pe: 无法读取产物");
    }
    if (status.ok()) {
        const std::vector<std::uint8_t>& a = read_first.value();
        const std::vector<std::uint8_t>& b = read_second.value();
        if (codegen::sha256_hex(std::span<const std::uint8_t>(a)) !=
            codegen::sha256_hex(std::span<const std::uint8_t>(b))) {
            status = fail("w57_pe: 两次编译 sha256 不同");
        } else if (a.size() < 0x40 || a[0] != 'M' || a[1] != 'Z') {
            status = fail("w57_pe: 产物不是 MZ/PE");
        } else {
            const std::uint32_t pe =
                static_cast<std::uint32_t>(a[0x3C]) |
                (static_cast<std::uint32_t>(a[0x3D]) << 8) |
                (static_cast<std::uint32_t>(a[0x3E]) << 16) |
                (static_cast<std::uint32_t>(a[0x3F]) << 24);
            if (pe > a.size() || a.size() - pe < 12) {
                status = fail("w57_pe: e_lfanew 越界");
            } else if (a[pe] != 'P' || a[pe + 1] != 'E' ||
                       a[pe + 2] != 0 || a[pe + 3] != 0) {
                status = fail("w57_pe: 缺少 PE 签名");
            } else {
                const std::uint32_t stamp =
                    static_cast<std::uint32_t>(a[pe + 8]) |
                    (static_cast<std::uint32_t>(a[pe + 9]) << 8) |
                    (static_cast<std::uint32_t>(a[pe + 10]) << 16) |
                    (static_cast<std::uint32_t>(a[pe + 11]) << 24);
                if (stamp != 0) {
                    status = fail("w57_pe: TimeDateStamp 非 0");
                }
            }
        }
    }
    // 非 PE 输入：不改文件并给出错误（跳过），不崩溃。
    if (status.ok()) {
        const std::string junk_path =
            common::path_join(directory, "not_pe.bin");
        const std::vector<std::uint8_t> junk = {'n', 'o', 't', ' ', 'p', 'e'};
        if (auto written = common::write_all(junk_path, junk);
            !written.ok()) {
            status = fail("w57_pe: 写非 PE 样本失败");
        } else {
            std::string error;
            if (link::make_pe_timestamp_deterministic(junk_path, &error)) {
                status = fail("w57_pe: 非 PE 输入未被拒绝");
            } else if (error.empty()) {
                status = fail("w57_pe: 非 PE 输入缺少错误原因");
            } else {
                auto unchanged = common::read_all(junk_path);
                if (!unchanged.ok() || unchanged.value() != junk) {
                    status = fail("w57_pe: 非 PE 输入被修改");
                }
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// C20-7 D-11：构造最小 PE32，校验导出目录 TimeDateStamp 被清零。
// 无导出目录时只改 COFF 时间戳；畸形/越界导出目录不改文件并报错。
Status r20_pe_export_timestamp() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r20_pe: cannot create temp directory");
    }
    const auto put16 = [](std::vector<std::uint8_t>& data, std::size_t at,
                          std::uint16_t value) {
        data[at] = static_cast<std::uint8_t>(value & 0xFF);
        data[at + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    };
    const auto put32 = [](std::vector<std::uint8_t>& data, std::size_t at,
                          std::uint32_t value) {
        data[at] = static_cast<std::uint8_t>(value & 0xFF);
        data[at + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
        data[at + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
        data[at + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
    };
    constexpr std::size_t kPe = 0x40;
    constexpr std::size_t kOptional = kPe + 24;  // 0x58
    constexpr std::size_t kSection = kOptional + 0xE0;  // 0x138
    constexpr std::size_t kExportOffset = 0x200;
    const auto make_pe = [&](bool with_export, std::uint32_t rva,
                             std::uint32_t size) {
        std::vector<std::uint8_t> data(0x400, 0);
        data[0] = 'M';
        data[1] = 'Z';
        put32(data, 0x3C, kPe);
        data[kPe] = 'P';
        data[kPe + 1] = 'E';
        put16(data, kPe + 4, 0x014C);  // Machine i386
        put16(data, kPe + 6, 1);       // NumberOfSections
        put32(data, kPe + 8, 0x6AFABC12);  // COFF TimeDateStamp
        put16(data, kPe + 20, 0xE0);   // SizeOfOptionalHeader
        put16(data, kOptional, 0x010B);  // PE32
        put32(data, kOptional + 92, 16);  // NumberOfRvaAndSizes
        if (with_export) {
            put32(data, kOptional + 96, rva);
            put32(data, kOptional + 100, size);
        }
        put32(data, kSection + 8, 0x200);   // VirtualSize
        put32(data, kSection + 12, 0x1000); // VirtualAddress
        put32(data, kSection + 16, 0x200);  // SizeOfRawData
        put32(data, kSection + 20, 0x200);  // PointerToRawData
        put32(data, kExportOffset + 4, 0x12345678);  // 导出时间戳
        return data;
    };
    const auto write_sample = [&](const std::string& name,
                                  const std::vector<std::uint8_t>& data,
                                  std::string* path) {
        *path = common::path_join(directory, name);
        return common::write_all(*path, data);
    };
    Status status;
    // 1) 正常导出目录（RVA 0x1000 → 文件 0x200）：+4 清零，COFF 清零，
    //    其它字节不变。
    if (status.ok()) {
        std::vector<std::uint8_t> data = make_pe(true, 0x1000, 0x179);
        std::vector<std::uint8_t> expected = data;
        put32(expected, kPe + 8, 0);
        put32(expected, kExportOffset + 4, 0);
        std::string path;
        if (auto written = write_sample("export.exe", data, &path);
            !written.ok()) {
            status = fail("r20_pe: 写导出样本失败");
        } else {
            std::string error;
            if (!link::make_pe_timestamp_deterministic(path, &error)) {
                status = fail("r20_pe: 导出 PE 处理失败: " + error);
            } else {
                auto read = common::read_all(path);
                if (!read.ok() || read.value() != expected) {
                    status = fail("r20_pe: 导出目录时间戳未按预期清零");
                }
            }
        }
    }
    // 2) 无导出目录：只清 COFF 时间戳，其它字节不变。
    if (status.ok()) {
        std::vector<std::uint8_t> data = make_pe(false, 0, 0);
        std::vector<std::uint8_t> expected = data;
        put32(expected, kPe + 8, 0);
        std::string path;
        if (auto written = write_sample("noexport.exe", data, &path);
            !written.ok()) {
            status = fail("r20_pe: 写无导出样本失败");
        } else {
            std::string error;
            if (!link::make_pe_timestamp_deterministic(path, &error)) {
                status = fail("r20_pe: 无导出 PE 处理失败: " + error);
            } else {
                auto read = common::read_all(path);
                if (!read.ok() || read.value() != expected) {
                    status = fail("r20_pe: 无导出 PE 被多余修改");
                }
            }
        }
    }
    // 3) 导出 RVA 不在任何节内 / 映射后不足 8B：拒绝且不改文件。
    const auto expect_rejected = [&](const char* name, std::uint32_t rva,
                                     std::uint32_t size) {
        std::vector<std::uint8_t> data = make_pe(true, rva, size);
        std::string path;
        if (auto written = write_sample(name, data, &path); !written.ok()) {
            return fail("r20_pe: 写畸形样本失败");
        }
        std::string error;
        if (link::make_pe_timestamp_deterministic(path, &error)) {
            return fail(std::string("r20_pe: ") + name + " 未被拒绝");
        }
        auto read = common::read_all(path);
        if (!read.ok() || read.value() != data) {
            return fail(std::string("r20_pe: ") + name + " 被修改");
        }
        return Status{};
    };
    if (status.ok()) {
        status = expect_rejected("bad_rva.exe", 0x5000, 0x10);
    }
    if (status.ok()) {
        status = expect_rejected("short_map.exe", 0x11FC, 0x10);
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- EPK 模块窗口 form 生成（epk-generation-remaining §2.5） ----------
//
// ECL 只有可达调用图里的 `载入 (窗口X)` 才把窗口写进 form；模块没有
// 可达 `载入` 时 form = 4B 0。ecxx 复用 exe 的 eform 生成器，事件偏移
// 由 ProgramObject 回填。运行级用 `D:\e\el.exe`（缺省时跳过）。


namespace {
struct EpkFormProbe {
    std::uint32_t size = 0;
    std::vector<std::uint8_t> bytes;
    std::uint32_t code_data = 0;
    std::uint32_t code_size = 0;
    std::size_t exports = 0;
};
}  // namespace

namespace {
Status epk_probe_form(const std::string& epk_path, EpkFormProbe& out) {
    auto read = common::read_all(epk_path);
    if (!read.ok()) return read.status();
    auto parsed = codegen::parse_link_image(read.value());
    if (!parsed.ok()) {
        return fail("epk form: parse_link_image 失败: " +
                    parsed.status().to_string());
    }
    for (const codegen::LinkImageRecordInfo& record :
         parsed.value().records) {
        if (record.name == "form") {
            out.size = record.data_size;
            if (record.data_offset + record.data_size <= read.value().size()) {
                out.bytes.assign(
                    read.value().begin() + record.data_offset,
                    read.value().begin() + record.data_offset +
                        record.data_size);
            }
        } else if (record.name == "code") {
            out.code_data = record.data_offset;
            out.code_size = record.data_size;
        }
    }
    out.exports = parsed.value().exports.size();
    return {};
}
}  // namespace

namespace {
Status epk_write_module_window_project(const std::string& project,
                                       const std::string& main_code,
                                       const std::string& window_code,
                                       const std::string& form_json) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"epk_win\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"epk module window\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    return w13b_write_project(
        project,
        {{"配置.config.json", config},
         {"常量.e.txt", ".版本 2\n"},
         {"自定义类型.e.txt", ".版本 2\n"},
         {"DLL.e.txt", ".版本 2\n"},
         {"全局变量.e.txt", ".版本 2\n"},
         {"代码/程序集1.static.e.txt",
          ".版本 2\n.支持库 krnln\n.程序集 程序集1\n" +
              // 严格入口：调用方已自带 `_启动子程序` 时不再追加空入口。
              (main_code.find("_启动子程序") == std::string::npos
                   ? std::string(".子程序 _启动子程序, 整数型\n"
                                 "    返回 (0)\n")
                   : std::string()) +
              main_code},
         {"代码/窗口程序集_窗口1.form.e.txt",
          ".版本 2\n.支持库 krnln\n.程序集 窗口程序集_窗口1\n" +
              window_code},
         {"窗口/窗口1.form.json", form_json}});
}
}  // namespace


// 可达 `载入`：form = 159B，事件对偏移指向真实方法码。
Status test_epk_module_window_reachable() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("epk_win_reach: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    Status status = epk_write_module_window_project(
        project,
        ".子程序 win_mark, 整数型, 公开\n"
        "    返回 (41)\n"
        ".子程序 win_load, 整数型, 公开\n"
        "    载入 (窗口1, , 假)\n"
        "    返回 (1)\n",
        ".子程序 _窗口1_创建完毕\n"
        "    标准输出 (, \"epkwin\")\n",
        w23_form_json("窗口1", "窗口程序集_窗口1"));
    const std::string epk_path = common::path_join(directory, "reach.epk");
    if (status.ok()) {
        const CliResult result = run_cli({"epk", project, epk_path});
        if (result.code != 0) {
            status = fail("epk_win_reach: epk exit=" +
                          std::to_string(result.code) + " err=" + result.err);
        }
    }
    EpkFormProbe form;
    if (status.ok()) status = epk_probe_form(epk_path, form);
    if (status.ok() && form.size != 159) {
        status = fail("epk_win_reach: form size=" +
                      std::to_string(form.size) + " != 159");
    }
    if (status.ok()) {
        const auto u32 = [&form](std::size_t offset) {
            if (offset + 4 > form.bytes.size()) return 0u;
            return static_cast<std::uint32_t>(form.bytes[offset]) |
                   (static_cast<std::uint32_t>(form.bytes[offset + 1]) << 8) |
                   (static_cast<std::uint32_t>(form.bytes[offset + 2]) << 16) |
                   (static_cast<std::uint32_t>(form.bytes[offset + 3])
                    << 24);
        };
        if (u32(0) != 8) {
            status = fail("epk_win_reach: form 头 8N 不是 8");
        } else if ((u32(4) >> 24) != 0x52u || u32(4) == 0) {
            // 窗口对象 TAG 的空间恒为 0x52；具体低 24 位由全局唯一
            // 序号决定（self 先分配、object = self + 1），不再固定。
            status = fail("epk_win_reach: 窗口对象 TAG 不符");
        } else if (form.exports != 2) {
            status = fail("epk_win_reach: export 数 " +
                          std::to_string(form.exports) + " != 2");
        } else {
            // 事件对位于自身条目尾部（159B 无控件窗口 = +0x87）。
            const std::uint32_t event_offset = u32(0x87);
            if (event_offset == 0 || event_offset >= form.code_size) {
                status = fail("epk_win_reach: 事件偏移未回填 (" +
                              std::to_string(event_offset) + ")");
            } else {
                auto epk = common::read_all(epk_path);
                const std::size_t at =
                    static_cast<std::size_t>(form.code_data) + event_offset;
                if (!epk.ok() || at + 3 > epk.value().size() ||
                    epk.value()[at] != 0x55 || epk.value()[at + 1] != 0x8B ||
                    epk.value()[at + 2] != 0xEC) {
                    status = fail(
                        "epk_win_reach: 事件偏移未指向方法序言");
                }
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 不可达私有方法里的 `载入`：form 保持 4B 0。
Status test_epk_module_window_unreachable() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("epk_win_priv: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    Status status = epk_write_module_window_project(
        project,
        ".子程序 win_mark, 整数型, 公开\n"
        "    返回 (41)\n"
        ".子程序 do_load\n"
        "    载入 (窗口1, , 假)\n",
        ".子程序 _窗口1_创建完毕\n"
        "    标准输出 (, \"epkwin\")\n",
        w23_form_json("窗口1", "窗口程序集_窗口1"));
    const std::string epk_path = common::path_join(directory, "priv.epk");
    if (status.ok()) {
        const CliResult result = run_cli({"epk", project, epk_path});
        if (result.code != 0) {
            status = fail("epk_win_priv: epk exit=" +
                          std::to_string(result.code) + " err=" + result.err);
        }
    }
    EpkFormProbe form;
    if (status.ok()) status = epk_probe_form(epk_path, form);
    if (status.ok()) {
        if (form.size != 4) {
            status = fail("epk_win_priv: form size=" +
                          std::to_string(form.size) + " != 4");
        } else if (form.bytes.size() == 4 &&
                   (form.bytes[0] != 0 || form.bytes[1] != 0 ||
                    form.bytes[2] != 0 || form.bytes[3] != 0)) {
            status = fail("epk_win_priv: form 非 4B 0");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 只读窗口属性（无 `载入`）：方法可编译，但 form 仍为 4B。
Status test_epk_module_window_readonly() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("epk_win_size: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    Status status = epk_write_module_window_project(
        project,
        ".子程序 win_mark, 整数型, 公开\n"
        "    返回 (41)\n"
        ".子程序 win_size, 整数型, 公开\n"
        "    返回 (窗口1.宽度)\n",
        ".子程序 _窗口1_创建完毕\n"
        "    标准输出 (, \"epkwin\")\n",
        w23_form_json("窗口1", "窗口程序集_窗口1"));
    // txt 绑定对窗口成员接收者仍缺静态类型（既有限制）；走 t2e → .e
    // 与真实工程一致。
    const std::string e_path = common::path_join(directory, "size.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("epk_win_size: t2e exit=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    const std::string epk_path = common::path_join(directory, "size.epk");
    if (status.ok()) {
        const CliResult result = run_cli({"epk", e_path, epk_path});
        if (result.code != 0) {
            status = fail("epk_win_size: epk exit=" +
                          std::to_string(result.code) + " err=" + result.err);
        }
    }
    EpkFormProbe form;
    if (status.ok()) status = epk_probe_form(epk_path, form);
    if (status.ok() && form.size != 4) {
        status = fail("epk_win_size: form size=" +
                      std::to_string(form.size) + " != 4");
    }
    remove_directory_tree(directory);
    return status;
}

// 运行级：el.exe 加载含可达 `载入` 的模块 EPK → 建窗、事件触发、退出 0。
Status test_epk_module_window_runtime() {
    const std::string el_path = "D:\\e\\el.exe";
    if (!common::path_exists(el_path)) {
        return {};  // 无 el.exe 时跳过（不影响默认/全量自测）
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("epk_win_run: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    const std::string before = common::path_join(directory, "before.txt");
    const std::string after = common::path_join(directory, "after.txt");
    const std::string event_marker =
        common::path_join(directory, "event.txt");
    Status status = epk_write_module_window_project(
        project,
        ".子程序 _启动子程序, 整数型\n"
        "    写到文件 (\"" +
            before +
            "\", 到字节集 (\"BEFORE\"))\n"
            "    载入 (窗口1, , 假)\n"
            "    写到文件 (\"" +
            after +
            "\", 到字节集 (\"LOAD_DONE\"))\n"
            "    返回 (0)\n"
            ".子程序 win_mark, 整数型, 公开\n"
            "    返回 (41)\n",
        ".子程序 _窗口1_创建完毕\n"
        "    写到文件 (\"" +
            event_marker + "\", 到字节集 (\"EVENT_FIRED\"))\n",
        w23_form_json("窗口1", "窗口程序集_窗口1"));
    const std::string epk_path = common::path_join(directory, "run.epk");
    if (status.ok()) {
        const CliResult result = run_cli({"epk", project, epk_path});
        if (result.code != 0) {
            status = fail("epk_win_run: epk exit=" +
                          std::to_string(result.code) + " err=" + result.err);
        }
    }
    EpkFormProbe form;
    if (status.ok()) status = epk_probe_form(epk_path, form);
    if (status.ok() && form.size != 159) {
        status = fail("epk_win_run: form size=" +
                      std::to_string(form.size) + " != 159");
    }

    auto wide_el = common::utf8_to_wide(el_path);
    auto wide_epk = common::utf8_to_wide(epk_path);
    PROCESS_INFORMATION process{};
    const auto cleanup = [&process]() {
        if (process.hThread != nullptr) CloseHandle(process.hThread);
        if (process.hProcess != nullptr) CloseHandle(process.hProcess);
        process = PROCESS_INFORMATION{};
    };
    if (status.ok() && (!wide_el.ok() || !wide_epk.ok())) {
        status = fail("epk_win_run: 路径转宽字符失败");
    }
    if (status.ok()) {
        std::wstring command = L"\"" + wide_el.value() + L"\" \"" +
                               wide_epk.value() + L"\"";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        if (CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE,
                           CREATE_NO_WINDOW, nullptr, nullptr, &startup,
                           &process) == 0) {
            status = fail("epk_win_run: el.exe CreateProcess 失败");
        }
    }
    HWND hwnd = nullptr;
    if (status.ok()) {
        hwnd = w24_find_main_window(process.dwProcessId, 60, 100);
        if (hwnd == nullptr) {
            status = fail("epk_win_run: el.exe 未建立模块窗口");
        }
    }
    if (status.ok() && !w24_wait_file(event_marker, 50, 100)) {
        status = fail("epk_win_run: _窗口1_创建完毕 未触发");
    }
    // 非模态 `载入(...,假)` 在创建事件之后才返回，启动方法末尾的 after.txt
    // 可能稍后才写出；before/after 都必须带超时等待，不能立即 path_exists。
    if (status.ok() && !w24_wait_file(before, 50, 100)) {
        status = fail("epk_win_run: 启动方法未写出 before");
    }
    if (status.ok() && !w24_wait_file(after, 50, 100)) {
        status = fail("epk_win_run: 启动方法未完整执行");
    }
    // 保留最终结果断言（等待超时后仍需路径存在）。
    if (status.ok()) {
        if (!common::path_exists(before) || !common::path_exists(after)) {
            status = fail("epk_win_run: 启动方法未完整执行");
        }
    }
    if (process.hProcess != nullptr) {
        if (hwnd != nullptr && IsWindow(hwnd)) {
            PostMessageA(hwnd, WM_CLOSE, 0, 0);
        }
        if (WaitForSingleObject(process.hProcess, 5000) == WAIT_TIMEOUT) {
            TerminateProcess(process.hProcess, 1);
            WaitForSingleObject(process.hProcess, 2000);
            if (status.ok()) {
                status = fail("epk_win_run: 窗口关闭后进程未退出");
            }
        } else if (status.ok()) {
            DWORD exit_code = 1;
            if (GetExitCodeProcess(process.hProcess, &exit_code) == 0 ||
                exit_code != 0) {
                status = fail("epk_win_run: el.exe 退出码 " +
                              std::to_string(exit_code) + " != 0");
            }
        }
    }
    cleanup();
    remove_directory_tree(directory);
    return status;
}

// ---------- C19-3：EPK/LinkImage 启动桩调用直接引入模块的启动方法 ----------
//
// 最小文本工程：模块 `_启动子程序` + 公开方法；消费者模块记录为
// `--module-decls`（正常 0x0C 导入）或默认 t2e（私有实现已内联，走
// skip_inlined_module）。两种场景都要求 EPK 启动桩在消费者启动方法前
// 调用模块启动方法，el.exe 输出与 ECL 一致；无 el.exe 时至少断言启动桩
// 的 E8 调用个数/目标（模块方法 < startup_offset、方法0 = 0、help thunk）。


namespace {
Status c19_write_project(const std::string& project, const std::string& name,
                         const std::string& module_list,
                         const std::string& globals,
                         const std::string& code) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"" +
        name +
        "\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": [" +
        module_list +
        "]\n"
        "}\n";
    return w13b_write_project(
        project,
        {{"配置.config.json", config},
         {"常量.e.txt", ".版本 2\n"},
         {"自定义类型.e.txt", ".版本 2\n"},
         {"DLL.e.txt", ".版本 2\n"},
         {"全局变量.e.txt", globals},
         {"代码/程序集1.static.e.txt",
          ".版本 2\n.支持库 krnln\n.程序集 程序集1\n" + code}});
}
}  // namespace

// C3 场景：模块启动方法设置模块全局 h=42，公开 `取h` 返回它；消费者启动
// 方法打印 `取h()`。模块启动未调用时输出 0（C19-3 前缺陷），修复后 42。
namespace {
Status c19_build_direct_fixture(const std::string& directory,
                                std::string& consumer_e) {
    const std::string module = common::path_join(directory, "A3");
    const std::string consumer = common::path_join(directory, "C3");
    Status status = c19_write_project(
        module, "A3", "", ".版本 2\n.全局变量 h, 整数型\n",
        ".子程序 _启动子程序, 整数型\n"
        "    h ＝ 42\n"
        "    返回 (0)\n"
        ".子程序 取h, 整数型, 公开\n"
        "    返回 (h)\n");
    if (!status.ok()) return status;
    status = c19_write_project(
        consumer, "C3", "\"A3.ec\"", ".版本 2\n",
        ".子程序 _启动子程序, 整数型\n"
        "    标准输出 (, 到文本 (取h ()) ＋ 字符 (10))\n"
        "    返回 (0)\n");
    if (!status.ok()) return status;
    const std::string module_ec = common::path_join(consumer, "A3.ec");
    const CliResult built = run_cli({"ec", module, module_ec});
    if (built.code != 0) {
        return fail("c19_direct: ec exit=" + std::to_string(built.code) +
                    " err=" + built.err);
    }
    consumer_e = common::path_join(consumer, "C3.e");
    const CliResult t2e =
        run_cli({"t2e", "--module-decls", consumer, consumer_e});
    if (t2e.code != 0) {
        return fail("c19_direct: t2e exit=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    return {};
}
}  // namespace

// A5 场景：模块启动打印 B，消费者启动打印 A；默认 t2e 把模块私有启动
// 实现内联为 `__ecmod0_m_<旧TAG>`（0x0C 记录 + 同名实现），导入时走
// skip_inlined_module，必须按 0x04 区间/隐藏名回映射启动 TAG。
namespace {
Status c19_build_inlined_fixture(const std::string& directory,
                                 std::string& consumer_e) {
    const std::string module = common::path_join(directory, "B5");
    const std::string consumer = common::path_join(directory, "A5");
    Status status = c19_write_project(
        module, "B5", "", ".版本 2\n",
        ".子程序 _启动子程序, 整数型\n"
        "    标准输出 (, \"B\" ＋ 字符 (10))\n"
        "    返回 (0)\n"
        ".子程序 取B, 整数型, 公开\n"
        "    返回 (2)\n");
    if (!status.ok()) return status;
    status = c19_write_project(
        consumer, "A5", "\"B5.ec\"", ".版本 2\n",
        ".子程序 _启动子程序, 整数型\n"
        "    标准输出 (, \"A\" ＋ 字符 (10))\n"
        "    返回 (0)\n"
        ".子程序 取A, 整数型, 公开\n"
        "    返回 (取B () ＋ 1)\n");
    if (!status.ok()) return status;
    const std::string module_ec = common::path_join(consumer, "B5.ec");
    const CliResult built = run_cli({"ec", module, module_ec});
    if (built.code != 0) {
        return fail("c19_inlined: ec exit=" + std::to_string(built.code) +
                    " err=" + built.err);
    }
    consumer_e = common::path_join(consumer, "A5.e");
    const CliResult t2e = run_cli({"t2e", consumer, consumer_e});
    if (t2e.code != 0) {
        return fail("c19_inlined: t2e exit=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    return {};
}
}  // namespace

namespace {
struct C19StartupCalls {
    std::uint32_t startup_offset = 0;
    std::vector<std::int64_t> calls;  // 目标 = code 数据内偏移
};
}  // namespace

// 解析 EPK code 记录的启动桩（与 link_image.cpp 的发射顺序一致）：
//   cld;fninit;call C3;[call init];push C3;mov eax,3;call help;add esp,4;
//   [模块启动方法 E8...];call 方法0;call help+0x28;ret
// 返回 `add esp,4` 之后到 ret 之前的全部 E8 目标。
namespace {
Status c19_parse_startup_calls(const std::string& epk_path,
                               C19StartupCalls& out) {
    auto read = common::read_all(epk_path);
    if (!read.ok()) return read.status();
    auto parsed = codegen::parse_link_image(read.value());
    if (!parsed.ok()) {
        return fail("c19 startup: parse_link_image: " +
                    parsed.status().to_string());
    }
    const std::vector<std::uint8_t>& bytes = read.value();
    std::uint32_t data_offset = 0;
    std::uint32_t data_size = 0;
    for (const codegen::LinkImageRecordInfo& record :
         parsed.value().records) {
        if (record.name == "code") {
            data_offset = record.data_offset;
            data_size = record.data_size;
        }
    }
    // parse_link_image 不回填 startup_offset；EPK 头 0x3C 的入口 = code 数据
    // 基址 + 启动桩偏移。
    if (parsed.value().entry < data_offset) {
        return fail("c19 startup: 入口早于 code 数据");
    }
    out.startup_offset =
        static_cast<std::uint32_t>(parsed.value().entry - data_offset);
    if (data_offset == 0 || out.startup_offset >= data_size) {
        return fail("c19 startup: 缺少 code 记录或启动桩偏移越界");
    }
    const std::size_t begin =
        static_cast<std::size_t>(data_offset) + out.startup_offset;
    const std::size_t end = static_cast<std::size_t>(data_offset) + data_size;
    const auto at = [&](std::size_t index) {
        return index < end ? static_cast<int>(bytes[index]) : -1;
    };
    std::size_t i = begin;
    const auto expect = [&](int value, const char* label) -> Status {
        if (at(i) != value) {
            return fail("c19 startup: " + std::string(label) + " @+" +
                        std::to_string(i - begin));
        }
        return {};
    };
    if (auto status = expect(0xFC, "cld"); !status.ok()) return status;
    ++i;
    if (auto status = expect(0xDB, "fninit"); !status.ok()) return status;
    ++i;
    if (auto status = expect(0xE3, "fninit2"); !status.ok()) return status;
    ++i;
    if (auto status = expect(0xE8, "call C3"); !status.ok()) return status;
    i += 5;
    if (at(i) == 0xE8) i += 5;  // 可选全局 init 片段
    if (auto status = expect(0x68, "push C3"); !status.ok()) return status;
    i += 5;
    if (auto status = expect(0xB8, "mov eax,3"); !status.ok()) return status;
    i += 5;
    if (auto status = expect(0xE8, "MOtherHelp(3)"); !status.ok()) {
        return status;
    }
    i += 5;
    if (auto status = expect(0x83, "add esp"); !status.ok()) return status;
    ++i;
    if (auto status = expect(0xC4, "add esp/reg"); !status.ok()) return status;
    ++i;
    if (auto status = expect(0x04, "add esp,4"); !status.ok()) return status;
    ++i;
    while (at(i) == 0xE8) {
        if (i + 5 > end) {
            return fail("c19 startup: E8 操作数越界");
        }
        const std::uint32_t raw =
            static_cast<std::uint32_t>(bytes[i + 1]) |
            (static_cast<std::uint32_t>(bytes[i + 2]) << 8) |
            (static_cast<std::uint32_t>(bytes[i + 3]) << 16) |
            (static_cast<std::uint32_t>(bytes[i + 4]) << 24);
        const std::int32_t rel = static_cast<std::int32_t>(raw);
        const std::int64_t next = static_cast<std::int64_t>(out.startup_offset) +
                                  static_cast<std::int64_t>(i - begin) + 5;
        out.calls.push_back(next + rel);
        i += 5;
    }
    if (auto status = expect(0xC3, "ret"); !status.ok()) return status;
    return {};
}
}  // namespace

// 断言启动桩调用了 expected_module_calls 个模块方法（< startup_offset 且
// 非 0），且 `call 方法0` 与 help thunk 仍在。
namespace {
Status c19_assert_startup(const std::string& epk_path,
                          std::size_t expected_module_calls) {
    C19StartupCalls calls;
    if (auto status = c19_parse_startup_calls(epk_path, calls);
        !status.ok()) {
        return status;
    }
    // 模块启动 + 消费者启动 + help thunk。
    if (calls.calls.size() != expected_module_calls + 2) {
        return fail("c19 startup: E8 个数 " +
                    std::to_string(calls.calls.size()) + " != " +
                    std::to_string(expected_module_calls + 2));
    }
    std::size_t module_calls = 0;
    bool has_method_zero = false;
    bool has_help = false;
    for (const std::int64_t target : calls.calls) {
        if (target == 0) {
            has_method_zero = true;
        } else if (target > 0 &&
                   target < static_cast<std::int64_t>(calls.startup_offset)) {
            ++module_calls;
        } else if (target > static_cast<std::int64_t>(calls.startup_offset)) {
            has_help = true;
        } else {
            return fail("c19 startup: E8 目标越界 " +
                        std::to_string(target));
        }
    }
    if (!has_method_zero || !has_help ||
        module_calls != expected_module_calls) {
        return fail("c19 startup: 模块调用=" + std::to_string(module_calls) +
                    " method0=" + (has_method_zero ? "1" : "0") +
                    " help=" + (has_help ? "1" : "0"));
    }
    return {};
}
}  // namespace

// el.exe 可用时再断言运行输出；不可用时字节序列断言已覆盖。
namespace {
Status c19_run_el(const std::string& epk_path,
                  const std::string& expected_out) {
    const std::string el_path = "D:\\e\\el.exe";
    if (!common::path_exists(el_path)) return {};
    int exit_code = -1;
    std::string output;
    if (auto status = run_process_capture(
            el_path, {epk_path}, exit_code, output);
        !status.ok()) {
        return status;
    }
    if (exit_code != 0) {
        return fail("c19 run: el.exe exit=" + std::to_string(exit_code) +
                    " out=" + w18_escape(output));
    }
    if (output != expected_out) {
        return fail("c19 run: stdout " + w18_escape(output) + " != " +
                    w18_escape(expected_out));
    }
    return {};
}
}  // namespace


Status test_c19_epk_module_startup_direct() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("c19_direct: 临时目录失败");
    std::string consumer_e;
    std::string epk_path;
    Status status = c19_build_direct_fixture(directory, consumer_e);
    if (status.ok()) {
        epk_path = common::path_join(directory, "C3.epk");
        const CliResult result = run_cli({"epk", consumer_e, epk_path});
        if (result.code != 0) {
            status = fail("c19_direct: epk exit=" +
                          std::to_string(result.code) + " err=" +
                          result.err);
        }
    }
    if (status.ok()) status = c19_assert_startup(epk_path, 1);
    // krnln `标准输出` 写到重定向文件时行尾为 CRLF（与 w18 用例一致）。
    if (status.ok()) status = c19_run_el(epk_path, "42\r\n");
    remove_directory_tree(directory);
    return status;
}

Status test_c19_epk_module_startup_inlined() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("c19_inlined: 临时目录失败");
    std::string consumer_e;
    std::string epk_path;
    Status status = c19_build_inlined_fixture(directory, consumer_e);
    if (status.ok()) {
        epk_path = common::path_join(directory, "A5.epk");
        const CliResult result = run_cli({"epk", consumer_e, epk_path});
        if (result.code != 0) {
            status = fail("c19_inlined: epk exit=" +
                          std::to_string(result.code) + " err=" +
                          result.err);
        }
    }
    if (status.ok()) status = c19_assert_startup(epk_path, 1);
    if (status.ok()) status = c19_run_el(epk_path, "B\r\nA\r\n");
    remove_directory_tree(directory);
    return status;
}

// C90-2（b90-module-init.md §2.1/§2.3）：
//   * EPK 模块启动方法按 0x0C 表**逆序**调用（A,B → B,A）；
//   * 模块全局类 g 的 `_初始化` 在载入时执行，`_销毁` 由启动桩
//     `push <cleanup>; MOtherHelp(3)` 注册，el.exe 退出时执行。
// 期望 stdout（重定向行尾 CRLF）：I / B / A / C5 / X。
Status test_b90_module_init_e2e() {
    const std::string el_path = "D:\\e\\el.exe";
    if (!common::path_exists(el_path)) return {};  // 无 el.exe：跳过
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b90_module_init: 临时目录失败");
    const std::string mod_a = common::path_join(directory, "B90A");
    const std::string mod_b = common::path_join(directory, "B90B");
    const std::string consumer = common::path_join(directory, "B90");
    const std::string consumer_e = common::path_join(consumer, "B90.e");
    const std::string epk_path = common::path_join(directory, "B90.epk");
    Status status = c19_write_project(
        mod_a, "B90A", "", ".版本 2\n",
        ".子程序 _启动子程序, 整数型\n"
        "    标准输出 (, \"A\" ＋ 字符 (10))\n"
        "    返回 (0)\n"
        ".子程序 甲, 整数型, 公开\n"
        "    返回 (1)\n");
    if (status.ok()) {
        status = c19_write_project(
            mod_b, "B90B", "", ".版本 2\n",
            ".子程序 _启动子程序, 整数型\n"
            "    标准输出 (, \"B\" ＋ 字符 (10))\n"
            "    返回 (0)\n"
            ".子程序 乙, 整数型, 公开\n"
            "    返回 (2)\n");
    }
    if (status.ok()) {
        status = c19_write_project(
            consumer, "B90", "\"B90A.ec\", \"B90B.ec\"", ".版本 2\n",
            ".程序集变量 g, 类_X\n"
            ".子程序 _启动子程序, 整数型\n"
            "    标准输出 (, \"C\" ＋ 到文本 (g.取数 ()) ＋ 字符 (10))\n"
            "    返回 (0)\n"
            ".子程序 公开取数, 整数型, 公开\n"
            "    返回 (g.取数 ())\n");
    }
    if (status.ok()) {
        const std::string class_path = common::path_join(
            common::path_join(consumer, "代码"), "类_X.class.e.txt");
        status = w19_write_file(
            class_path,
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 类_X\n"
            ".程序集变量 n, 整数型\n"
            ".子程序 _初始化, , , 构造\n"
            "    n ＝ 5\n"
            "    标准输出 (, \"I\" ＋ 字符 (10))\n"
            ".子程序 _销毁, , , 析构\n"
            "    标准输出 (, \"X\" ＋ 字符 (10))\n"
            "    n ＝ 0\n"
            ".子程序 取数, 整数型, 公开\n"
            "    返回 (n)\n");
    }
    if (status.ok()) {
        const CliResult ec_a = run_cli(
            {"ec", mod_a, common::path_join(consumer, "B90A.ec")});
        if (ec_a.code != 0) {
            status = fail("b90_module_init: ec(B90A) exit=" +
                          std::to_string(ec_a.code) + " err=" + ec_a.err);
        }
    }
    if (status.ok()) {
        const CliResult ec_b = run_cli(
            {"ec", mod_b, common::path_join(consumer, "B90B.ec")});
        if (ec_b.code != 0) {
            status = fail("b90_module_init: ec(B90B) exit=" +
                          std::to_string(ec_b.code) + " err=" + ec_b.err);
        }
    }
    if (status.ok()) {
        const CliResult t2e =
            run_cli({"t2e", "--module-decls", consumer, consumer_e});
        if (t2e.code != 0) {
            status = fail("b90_module_init: t2e exit=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    if (status.ok()) {
        const CliResult epk = run_cli({"epk", consumer_e, epk_path});
        if (epk.code != 0) {
            status = fail("b90_module_init: epk exit=" +
                          std::to_string(epk.code) + " err=" + epk.err);
        }
    }
    // 启动桩字节：`push <cleanup>` 指向 cleanup 片段（prologue 53 56 57），
    // 且 cleanup 位于 code 数据内、启动桩之前。
    if (status.ok()) {
        auto read = common::read_all(epk_path);
        if (!read.ok()) {
            status = read.status();
        } else {
            auto parsed = codegen::parse_link_image(read.value());
            if (!parsed.ok()) {
                status = fail("b90_module_init: 解析 EPK 失败: " +
                              parsed.status().to_string());
            } else {
                std::uint32_t data_offset = 0;
                std::uint32_t data_size = 0;
                for (const codegen::LinkImageRecordInfo& record :
                     parsed.value().records) {
                    if (record.name == "code") {
                        data_offset = record.data_offset;
                        data_size = record.data_size;
                    }
                }
                const std::uint8_t* code =
                    read.value().data() + data_offset;
                const std::uint32_t startup =
                    static_cast<std::uint32_t>(parsed.value().entry -
                                               data_offset);
                const auto u32_at = [code](std::size_t at) {
                    std::uint32_t value = 0;
                    std::memcpy(&value, code + at, 4);
                    return value;
                };
                std::size_t i = startup;
                if (startup + 20 > data_size || code[i] != 0xFC ||
                    code[i + 1] != 0xDB || code[i + 2] != 0xE3 ||
                    code[i + 3] != 0xE8) {
                    status = fail("b90_module_init: 启动桩前缀不符");
                } else {
                    i += 8;  // cld; fninit; call C3
                    if (i < data_size && code[i] == 0xE8) i += 5;  // init
                    if (i + 5 > data_size || code[i] != 0x68) {
                        status = fail("b90_module_init: 缺 push cleanup");
                    } else {
                        const std::uint32_t cleanup = u32_at(i + 1);
                        if (cleanup < 2 ||
                            cleanup >= static_cast<std::uint32_t>(startup) ||
                            cleanup + 3 > data_size ||
                            code[cleanup] != 0x53 ||
                            code[cleanup + 1] != 0x56 ||
                            code[cleanup + 2] != 0x57) {
                            status = fail(
                                "b90_module_init: push cleanup=" +
                                std::to_string(cleanup) +
                                " 不是片段 prologue");
                        }
                    }
                }
            }
        }
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string output;
        if (auto run =
                run_process_capture(el_path, {epk_path}, exit_code, output);
            !run.ok()) {
            status = run;
        } else if (exit_code != 0 || output != "I\r\nB\r\nA\r\nC5\r\nX\r\n") {
            status = fail("b90_module_init: el.exe exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- backlog-ecl-repro4 §4：裸控件值预绑定 ----------


// 单个窗口 + 单个按钮的 form.json（类名 = 窗口程序集名）。
namespace {
std::string r_barectrl_form_json(const std::string& window_name,
                                 const std::string& assembly_name,
                                 const std::string& control_name) {
    return "{\n"
           "    \"备注\": \"\",\n"
           "    \"鼠标指针\": \"00000000\",\n"
           "    \"组件类型\": \"窗口\",\n"
           "    \"禁止\": false,\n"
           "    \"属性\": {},\n"
           "    \"高度\": 200,\n"
           "    \"宽度\": 300,\n"
           "    \"左边\": 100,\n"
           "    \"名称\": \"" +
           window_name +
           "\",\n"
           "    \"标记\": \"\",\n"
           "    \"顶边\": 100,\n"
           "    \"可视\": true,\n"
           "    \"可获焦点\": false,\n"
           "    \"类名\": \"" +
           assembly_name +
           "\",\n"
           "    \"菜单\": [],\n"
           "    \"子控件\": [{\"备注\": \"\", \"鼠标指针\": \"00000000\", "
           "\"组件类型\": \"按钮\", \"禁止\": false, \"属性\": {}, "
           "\"高度\": 30, \"宽度\": 80, \"左边\": 20, \"名称\": \"" +
           control_name +
           "\", \"标记\": \"1\", \"顶边\": 20, \"可视\": true, "
           "\"可获焦点\": true, \"子控件\": []}]\n"
           "}";
}
}  // namespace

namespace {
std::string r_barectrl_config_json() {
    return "{\n"
           "    \"程序类型\": 0,\n"
           "    \"名称\": \"r_barectrl\",\n"
           "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
           "    \"支持库\": [\"krnln\"],\n"
           "    \"模块\": []\n"
           "}";
}
}  // namespace

namespace {
Status r_barectrl_write_project(const std::string& project,
                                const std::vector<std::pair<
                                    std::string, std::string>>& files) {
    std::vector<std::pair<std::string, std::string>> all = {
        {"配置.config.json", r_barectrl_config_json()},
    };
    all.insert(all.end(), files.begin(), files.end());
    for (const auto& file : all) {
        if (auto status = w19_write_file(
                common::path_join(project, file.first), file.second);
            !status.ok()) {
            return status;
        }
    }
    return {};
}
}  // namespace


// 裸控件值（`探针 (按钮1)` / `复制窗口组件 (按钮1, dst)`）：t2e 必须把值
// 位置的 `按钮1` 绑定到 0x16 控件 TAG（不再降级为文本），check 目录与
// t2e 产物 .e 都应通过严格编译。
Status test_r_barectrl_prebind() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r_barectrl_prebind: 临时目录失败");
    const std::string project = common::path_join(directory, "project");
    const std::string e_path = common::path_join(directory, "barectrl.e");
    Status status;
    do {
        status = r_barectrl_write_project(
            project,
            {{"代码/main.static.e.txt",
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
              ".局部变量 dst, 按钮\n"
              "    探针 (按钮1)\n"
              "    复制窗口组件 (按钮1, dst)\n"
              "    返回 ()\n"
              "\n"
              ".子程序 探针, , , probe bare control arg\n"
              ".参数 c, 按钮\n"
              "    返回 ()\n"},
             {"窗口/窗口1.form.json",
              r_barectrl_form_json("窗口1", "窗口程序集_窗口1", "按钮1")}});
        if (!status.ok()) break;
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("r_barectrl_prebind: t2e exit=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
            break;
        }
        if (t2e.err.find("未找到目标（变量/参数）: 按钮1") !=
                std::string::npos ||
            t2e.err.find("未解析语句") != std::string::npos) {
            status = fail("r_barectrl_prebind: 裸控件仍被降级: " + t2e.err);
            break;
        }
        // t2e 产物里两处裸控件实参都必须绑定到 0x16 空间。
        container::Container parsed;
        if (auto parse_status = parsed.parse_file(e_path);
            !parse_status.ok()) {
            status = parse_status;
            break;
        }
        std::size_t program_index = parsed.segment_count();
        for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
            if (parsed.segments()[i].type_tag ==
                model::kProgramSegmentTypeTag) {
                program_index = i;
            }
        }
        if (program_index == parsed.segment_count()) {
            status = fail("r_barectrl_prebind: .e 缺少程序段");
            break;
        }
        auto program_model =
            model::ProgramSegment::parse(parsed.data(program_index));
        if (!program_model.ok()) {
            status = program_model.status();
            break;
        }
        auto ast = codec::parse_e(program_model.value(), nullptr);
        if (!ast.ok()) {
            status = ast.status();
            break;
        }
        std::size_t bound_controls = 0;
        for (const ast::Ref& ref : ast.value().arena.refs) {
            if (ref.bound != 0 && (ref.tag >> 24) == 0x16u) {
                ++bound_controls;
            }
        }
        if (bound_controls < 2) {
            status = fail(
                "r_barectrl_prebind: 绑定的 0x16 控件引用=" +
                std::to_string(bound_controls) + "（期望 >=2）");
            break;
        }
        const CliResult check_dir = run_cli({"check", project});
        if (check_dir.code != 0) {
            status = fail("r_barectrl_prebind: check <dir> exit=" +
                          std::to_string(check_dir.code) + " err=" +
                          check_dir.err);
            break;
        }
        const CliResult check_e = run_cli({"check", e_path});
        if (check_e.code != 0) {
            status = fail("r_barectrl_prebind: check <.e> exit=" +
                          std::to_string(check_e.code) + " err=" +
                          check_e.err);
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// C21-2b：裸菜单实参必须沿用 form.json `原始标识.TAG`，不能按声明顺序
// 重新分配。`弹出菜单 (菜单1, , )` 的实参 Tag 若被重编号，e2t→t2e
// 严格回环会丢失原 TAG（client/jiedan 实测）。
Status test_r21_bare_menu_original_tag() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r21_bare_menu_tag: 临时目录失败");
    }
    const std::string project = common::path_join(directory, "project");
    const std::string e_path = common::path_join(directory, "baremenu.e");
    Status status;
    do {
        status = r_barectrl_write_project(
            project,
            {{"代码/程序集1.static.e.txt",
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
              "    弹出菜单 (菜单1, , )\n"
              "    返回 ()\n"},
             {"窗口/窗口1.form.json",
              "{\n"
              "    \"组件类型\": \"窗口\",\n"
              "    \"名称\": \"窗口1\",\n"
              "    \"类名\": \"窗口程序集_窗口1\",\n"
              "    \"菜单\": [{\n"
              "        \"组件类型\": \"菜单\",\n"
              "        \"名称\": \"菜单1\",\n"
              "        \"原始名称\": \"菜单1\",\n"
              "        \"文本\": \"菜单1\",\n"
              "        \"级别\": 0,\n"
              "        \"条目序号\": 0,\n"
              "        \"原始标识\": {\"TAG\": \"0x260161F5\"}\n"
              "    }],\n"
              "    \"子控件\": []\n"
              "}"}});
        if (!status.ok()) break;
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("r21_bare_menu_tag: t2e exit=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
            break;
        }
        if (t2e.err.find("未解析语句") != std::string::npos ||
            t2e.err.find("未找到目标") != std::string::npos) {
            status = fail("r21_bare_menu_tag: 裸菜单实参被降级: " + t2e.err);
            break;
        }
        container::Container parsed;
        if (auto parse_status = parsed.parse_file(e_path);
            !parse_status.ok()) {
            status = parse_status;
            break;
        }
        std::size_t program_index = parsed.segment_count();
        for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
            if (parsed.segments()[i].type_tag ==
                model::kProgramSegmentTypeTag) {
                program_index = i;
            }
        }
        if (program_index == parsed.segment_count()) {
            status = fail("r21_bare_menu_tag: .e 缺少程序段");
            break;
        }
        auto program_model =
            model::ProgramSegment::parse(parsed.data(program_index));
        if (!program_model.ok()) {
            status = program_model.status();
            break;
        }
        auto ast = codec::parse_e(program_model.value(), nullptr);
        if (!ast.ok()) {
            status = ast.status();
            break;
        }
        std::size_t original = 0;
        std::size_t renumbered = 0;
        for (const ast::Ref& ref : ast.value().arena.refs) {
            if ((ref.tag >> 24) != 0x26u) continue;
            if (ref.tag == 0x260161F5u) ++original;
            if ((ref.tag & 0xFFFFFFu) == 0x010001u) ++renumbered;
        }
        if (original < 1 || renumbered != 0) {
            status = fail("r21_bare_menu_tag: 原 TAG=" +
                          std::to_string(original) + " 重编号=" +
                          std::to_string(renumbered) +
                          "（期望 1/0）");
            break;
        }
        // 严格回环：e2t --strict → t2e 必须逐字节相同。
        const std::string text_dir = common::path_join(directory, "text");
        const std::string again_e = common::path_join(directory, "again.e");
        auto e2t = run_cli(
            {"e2t", "--strict", e_path, text_dir});
        if (e2t.code != 0) {
            status = fail("r21_bare_menu_tag: e2t exit=" +
                          std::to_string(e2t.code) + " err=" + e2t.err);
            break;
        }
        auto again = run_cli({"t2e", text_dir, again_e});
        if (again.code != 0) {
            status = fail("r21_bare_menu_tag: 回环 t2e exit=" +
                          std::to_string(again.code) + " err=" + again.err);
            break;
        }
        auto first_bytes = common::read_all(e_path);
        auto again_bytes = common::read_all(again_e);
        if (!first_bytes.ok() || !again_bytes.ok() ||
            first_bytes.value() != again_bytes.value()) {
            status = fail("r21_bare_menu_tag: e2t→t2e 字节回环不为 cmp 0");
            break;
        }
        const CliResult check = run_cli({"check", project});
        if (check.code != 0) {
            status = fail("r21_bare_menu_tag: check exit=" +
                          std::to_string(check.code) + " err=" + check.err);
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 歧义负例：两个窗口都有 `按钮1`，方法位于普通程序集（无法确定所属
// 窗口）→ t2e 保持未绑定并 warning；check <dir> 严格编译报错。
Status test_r_barectrl_ambiguous() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r_barectrl_ambiguous: 临时目录失败");
    }
    const std::string project = common::path_join(directory, "project");
    const std::string e_path = common::path_join(directory, "ambiguous.e");
    Status status;
    do {
        status = r_barectrl_write_project(
            project,
            {{"代码/程序集1.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 程序集1\n"
              ".子程序 _启动子程序, 整数型\n"
              "    载入 (窗口1, , 假)\n"
              "    返回 (0)\n"
              "\n"
              ".子程序 测试\n"
              "    探针 (按钮1)\n"
              "    返回 ()\n"
              "\n"
              ".子程序 探针, , , probe\n"
              ".参数 c, 按钮\n"
              "    返回 ()\n"},
             {"代码/窗口程序集_窗口1.form.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 窗口程序集_窗口1\n"
              ".子程序 _窗口1_创建完毕\n"
              "    返回 ()\n"},
             {"代码/窗口程序集_窗口2.form.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 窗口程序集_窗口2\n"
              ".子程序 _窗口2_创建完毕\n"
              "    返回 ()\n"},
             {"窗口/窗口1.form.json",
              r_barectrl_form_json("窗口1", "窗口程序集_窗口1", "按钮1")},
             {"窗口/窗口2.form.json",
              r_barectrl_form_json("窗口2", "窗口程序集_窗口2", "按钮1")}});
        if (!status.ok()) break;
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("r_barectrl_ambiguous: t2e exit=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
            break;
        }
        if (t2e.err.find("在多个窗口重名") == std::string::npos) {
            status = fail("r_barectrl_ambiguous: 缺少歧义 warning: " +
                          t2e.err);
            break;
        }
        const CliResult check_dir = run_cli({"check", project});
        if (check_dir.code == 0) {
            status = fail(
                "r_barectrl_ambiguous: 歧义裸控件不应通过严格编译");
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// §4.4：用户方法 8B 组件实参 / 库实参 dt（test_codegen.cpp 实现）。
Status test_r_barectrl_user_arg();
Status test_r_barectrl_library_dt();

// ---------- W58：@reloc1 第 3 表（MCallLibCmd 库下标） ----------


namespace {
bool w58_has_spec() {
    return common::path_exists("D:\\e\\lib\\spec.fne");
}
}  // namespace

namespace {
std::string w58_slashes(std::string path) {
    for (char& ch : path) {
        if (ch == '\\') ch = '/';
    }
    return path;
}
}  // namespace

// 生成带第三方支持库（krnln + extra_libraries）的模块 EPK。
namespace {
Status w58_build_module_epk(const std::string& directory,
                            const std::string& name,
                            const std::vector<std::string>& extra_libraries,
                            const std::string& module_code,
                            const std::string& globals_code,
                            std::string* epk_path,
                            std::string* declaration_path) {
    const std::string project = common::path_join(directory, name);
    std::string libraries = "\"krnln\"";
    for (const std::string& library : extra_libraries) {
        libraries += ", \"" + library + "\"";
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"" + name + "\",\n"
        "    \"支持库\": [" + libraries + "],\n"
        "    \"模块\": []\n"
        "}\n";
    if (auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        !status.ok()) {
        return status;
    }
    if (auto status = w54_write_source(
            project, common::path_join("代码", "程序集1.static.e.txt"),
            module_code);
        !status.ok()) {
        return status;
    }
    if (!globals_code.empty()) {
        if (auto status =
                w54_write_source(project, "全局变量.e.txt", globals_code);
            !status.ok()) {
            return status;
        }
    }
    *epk_path = common::path_join(directory, name + ".epk");
    *declaration_path = common::path_join(directory, name + ".ec");
    const CliResult build = run_cli({"epk", project, *epk_path});
    if (build.code != 0) {
        return fail("w58 epk " + name + ": exit=" +
                    std::to_string(build.code) + " err=" + build.err);
    }
    if (!common::path_exists(*epk_path) ||
        !common::path_exists(*declaration_path)) {
        return fail("w58 epk " + name + ": 缺少 EPK/声明文件");
    }
    return {};
}
}  // namespace

namespace {
std::string w58_read_text(const std::string& path, bool* ok) {
    auto bytes = common::read_all(path);
    if (!bytes.ok()) {
        if (ok != nullptr) *ok = false;
        return {};
    }
    if (ok != nullptr) *ok = true;
    return std::string(reinterpret_cast<const char*>(bytes.value().data()),
                       bytes.value().size());
}
}  // namespace

namespace {
const std::string kW58SpecModuleBody =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".支持库 spec\n"
    ".程序集 程序集1\n"
    ".子程序 _启动子程序, 整数型\n"
    "    返回 (0)\n";
}  // namespace


// 第 3 表：`MCallLibCmd` 的 `mov eax,<库下标>` 立即数位置。
//   - 偏移指向 code 内的 B8 立即数（opcode+1）；
//   - 立即数等于编译期库下标（krnln=0、spec=1）；
//   - 表 3 非空时记录在 n3 后立即结束（无旧版尾槽 0）。
Status test_w58_epk_reloc1_table3() {
    if (!w58_has_spec()) return {};  // 本机无 spec：跳过。
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w58_epk_reloc1_table3: 临时目录失败");
    const std::string module_code =
        kW58SpecModuleBody +
        ".子程序 申请测试, 逻辑型, 公开\n"
        ".局部变量 p, 整数型\n"
        "    p ＝ 申请内存 (16, 真)\n"
        "    释放内存 (p)\n"
        "    返回 (p ≠ 0)\n";
    Status status;
    std::string epk_path;
    std::string declaration_path;
    do {
        status = w58_build_module_epk(directory, "w58rel3",
                                      std::vector<std::string>{"spec"},
                                      module_code, std::string(), &epk_path,
                                      &declaration_path);
        if (!status.ok()) break;
        auto bytes = common::read_all(epk_path);
        if (!bytes.ok()) {
            status = bytes.status();
            break;
        }
        auto parsed = codegen::parse_link_image(bytes.value());
        if (!parsed.ok()) {
            status = fail("w58_epk_reloc1_table3: 解析失败: " +
                          parsed.status().to_string());
            break;
        }
        const codegen::LinkImageRecordInfo* code =
            w54_find_record(parsed.value(), "code");
        const codegen::LinkImageRecordInfo* reloc =
            w54_find_record(parsed.value(), "@reloc1");
        if (code == nullptr || reloc == nullptr || reloc->data_size < 12) {
            status = fail("w58_epk_reloc1_table3: 缺少 code/@reloc1 记录");
            break;
        }
        const std::size_t base = reloc->data_offset;
        const std::size_t end = base + reloc->data_size;
        std::size_t pos = base;
        const std::uint32_t n1 = w54_u32(bytes.value(), pos);
        pos += 4 + 4 * static_cast<std::size_t>(n1);
        if (pos + 4 > end) {
            status = fail("w58_epk_reloc1_table3: 表 1 长度越界");
            break;
        }
        const std::uint32_t n2 = w54_u32(bytes.value(), pos);
        pos += 4 + 4 * static_cast<std::size_t>(n2);
        if (pos + 4 > end) {
            status = fail("w58_epk_reloc1_table3: 表 2 长度越界");
            break;
        }
        const std::uint32_t n3 = w54_u32(bytes.value(), pos);
        pos += 4;
        if (n3 < 2 || pos + 4 * static_cast<std::size_t>(n3) > end) {
            status = fail("w58_epk_reloc1_table3: 表 3 缺失/越界 n3=" +
                          std::to_string(n3));
            break;
        }
        for (std::uint32_t i = 0; i < n3; ++i) {
            const std::uint32_t offset =
                w54_u32(bytes.value(), pos + 4 * i);
            if (offset == 0 || offset + 4 > code->data_size) {
                status = fail("w58_epk_reloc1_table3: 表 3 偏移越界");
                break;
            }
            const std::size_t opcode = code->data_offset + offset - 1;
            if (bytes.value()[opcode] != 0xB8) {
                status = fail(
                    "w58_epk_reloc1_table3: 表 3 偏移未指向 mov eax 立即数");
                break;
            }
            const std::uint32_t library_index =
                w54_u32(bytes.value(), code->data_offset + offset);
            if (library_index != 1) {  // krnln=0, spec=1
                status = fail("w58_epk_reloc1_table3: 库下标=" +
                              std::to_string(library_index) + " 期望 1");
                break;
            }
        }
        if (!status.ok()) break;
        pos += 4 * static_cast<std::size_t>(n3);
        if (pos != end) {
            status = fail("w58_epk_reloc1_table3: 表 3 后存在多余字节");
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 第 3 表运行期改写：--epk-dispatch 桩解析表 3，把 `mov eax,<EPK 库下标>`
// 改写为进程级运行期库下标，spec 命令可正常调用。
Status test_w58_epk_reloc1_table3_run() {
    if (!w58_has_spec()) return {};  // 本机无 spec：跳过。
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w58_epk_reloc1_table3_run: 临时目录失败");
    }
    const std::string module_code =
        kW58SpecModuleBody +
        ".子程序 申请测试, 逻辑型, 公开\n"
        ".局部变量 p, 整数型\n"
        "    p ＝ 申请内存 (16, 真)\n"
        "    释放内存 (p)\n"
        "    返回 (p ≠ 0)\n";
    const std::string consumer_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    载入易包文件 (“w58run.epk”, )\n"
        "    标准输出 (1, 到文本 (申请测试 ()))\n"
        "    返回 (0)\n";
    Status status;
    std::string epk_path;
    std::string declaration_path;
    do {
        status = w58_build_module_epk(directory, "w58run",
                                      std::vector<std::string>{"spec"},
                                      module_code, std::string(), &epk_path,
                                      &declaration_path);
        if (!status.ok()) break;
        std::string exe_path;
        status = w54_build_consumer(directory, "w58runc",
                                    declaration_path, epk_path,
                                    consumer_code, &exe_path);
        if (!status.ok()) break;
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        // 逻辑型 真 的 GBK 编码。
        const std::string expected("\xD5\xE6", 2);
        if (exit_code != 0 || output != expected) {
            status = fail("w58_epk_reloc1_table3_run: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output) + " 期望=" +
                          w18_escape(expected));
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 跨 EPK `spec.调用子程序` 回调：ECL 消费者 + ecxx EPK。
// 缺 ECL/spec 时跳过。
Status test_w58_epk_spec_cross_callback() {
    const std::string ecl = w27d2_ecl_path();
    const std::string epath = w27d2_epath();
    if (ecl.empty() || !common::path_exists(ecl) || !w58_has_spec() ||
        !common::path_exists(epath) || !common::path_exists("D:\\e\\el.exe")) {
        return {};
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w58_epk_spec_cross_callback: 临时目录失败");
    }
    const std::string out = w58_slashes(directory);
    const std::string module_code =
        kW58SpecModuleBody +
        ".子程序 注册回调, , 公开\n"
        ".参数 回调, 子程序指针\n"
        "    g_p ＝ 回调\n"
        "    写到文件 (\"" + out + "/m_reg.txt\", 到字节集 (\"REG\"))\n"
        ".子程序 触发调用, 逻辑型, 公开\n"
        ".参数 n, 整数型\n"
        ".局部变量 ret, 整数型\n"
        ".局部变量 ok, 逻辑型\n"
        "    ret ＝ 0\n"
        "    ok ＝ 调用子程序 (g_p, 1, ret, n)\n"
        "    写到文件 (\"" + out + "/m_after.txt\", 到字节集 (\"OK=\" ＋ "
        "到文本 (ok) ＋ \" RET=\" ＋ 到文本 (ret)))\n"
        "    返回 (ok)\n"
        ".子程序 内部调用, 逻辑型, 公开\n"
        ".局部变量 ret, 整数型\n"
        ".局部变量 ok, 逻辑型\n"
        "    ret ＝ 0\n"
        "    ok ＝ 调用子程序 (&内部回调, 1, ret, 123)\n"
        "    写到文件 (\"" + out + "/m_self_after.txt\", 到字节集 (\"OK=\" ＋ "
        "到文本 (ok) ＋ \" RET=\" ＋ 到文本 (ret)))\n"
        "    返回 (ok)\n"
        ".子程序 内部回调, 整数型\n"
        ".参数 x, 整数型\n"
        "    写到文件 (\"" + out + "/m_self_cb.txt\", 到字节集 (\"CB=\" ＋ "
        "到文本 (x)))\n"
        "    返回 (7)\n";
    Status status;
    std::string epk_path;
    std::string declaration_path;
    do {
        status = w58_build_module_epk(directory, "w58cb",
                                      std::vector<std::string>{"spec"},
                                      module_code,
                                      ".版本 2\n.全局变量 g_p, 子程序指针\n",
                                      &epk_path, &declaration_path);
        if (!status.ok()) break;
        const std::string consumer_project =
            common::path_join(directory, "w58cbc");
        const std::string consumer_config =
            "{\n"
            "    \"程序类型\": 0,\n"
            "    \"名称\": \"w58cbc\",\n"
            "    \"支持库\": [\"krnln\"],\n"
            "    \"模块\": [\"" + w58_slashes(declaration_path) + "\"]\n"
            "}\n";
        if (auto written = w19_write_file(
                common::path_join(consumer_project, "配置.config.json"),
                consumer_config);
            !written.ok()) {
            status = written;
            break;
        }
        const std::string consumer_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 程序集1\n"
            ".子程序 _启动子程序, 整数型\n"
            "    载入易包文件 (\"" + w58_slashes(epk_path) +
            "\", \"w58cb\")\n"
            "    注册回调 (&回调)\n"
            "    内部调用 ()\n"
            "    触发调用 (123)\n"
            "    返回 (0)\n"
            ".子程序 回调, 整数型\n"
            ".参数 x, 整数型\n"
            "    写到文件 (\"" + out + "/c_cb.txt\", 到字节集 (\"CALLBACK=\" ＋ "
            "到文本 (x)))\n"
            "    返回 (7)\n";
        if (auto written = w54_write_source(
                consumer_project,
                common::path_join("代码", "程序集1.static.e.txt"),
                consumer_code);
            !written.ok()) {
            status = written;
            break;
        }
        const std::string e_path =
            common::path_join(directory, "w58cbc.e");
        const std::string exe_path =
            common::path_join(directory, "w58cbc.exe");
        const CliResult t2e = run_cli({"t2e", consumer_project, e_path});
        if (t2e.code != 0 || !common::path_exists(e_path)) {
            status = fail("w58_epk_spec_cross_callback: t2e exit=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
            break;
        }
        int compile_code = 0;
        if (auto run = w13b_run_process(
                ecl,
                {"make", w13b_absolute(e_path), w13b_absolute(exe_path),
                 "-epath", epath, "-utf8"},
                compile_code);
            !run.ok()) {
            status = run;
            break;
        }
        if (!common::path_exists(exe_path)) {
            status = fail(
                "w58_epk_spec_cross_callback: ECL 未生成消费者 exit=" +
                std::to_string(compile_code));
            break;
        }
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0) {
            status = fail("w58_epk_spec_cross_callback: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
            break;
        }
        bool ok = false;
        const std::string callback = w58_read_text(
            common::path_join(directory, "c_cb.txt"), &ok);
        if (!ok || callback.find("CALLBACK=123") == std::string::npos) {
            status = fail("w58_epk_spec_cross_callback: 回调未收到参数");
            break;
        }
        const std::string after = w58_read_text(
            common::path_join(directory, "m_after.txt"), &ok);
        if (!ok || after.find("RET=7") == std::string::npos) {
            status = fail("w58_epk_spec_cross_callback: 返回值丢失: " +
                          w18_escape(after));
            break;
        }
        const std::string self_cb = w58_read_text(
            common::path_join(directory, "m_self_cb.txt"), &ok);
        if (!ok || self_cb.find("CB=123") == std::string::npos) {
            status = fail("w58_epk_spec_cross_callback: EPK 内部回调未执行");
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// t2e 模块发射缺口回归：模块 .ec 同时含
//   1) 3A 21 链成员的隐式 self 占位 base（导入清 0 后必须写回 38 FE FF 00 05）；
//   2) 声明字节集返回值但无实现体（导入补 Literal(ByteSet)，必须写 1F 20）。
// 消费者文本工程导入该模块后 t2e 必须成功，产物含两种字节，且 emit-e 回环一致。
Status w2e_write_emit_gap_module(const std::string& path) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    ast::Assembly assembly;
    assembly.tag = 0x09010001u;
    assembly.name = builder.intern("mod");

    // 取字节：声明返回字节集、19B 空体（导入时成为声明桩）。
    ast::Stmt empty;
    empty.kind = ast::StmtKind::Empty;
    empty.offset = 0;
    const ast::StmtId empty_id = builder.add_stmt(empty);
    const ast::StmtId byteset_stmts[] = {empty_id};
    ast::Stmt byteset_body;
    byteset_body.kind = ast::StmtKind::Block;
    byteset_body.offset = 0;
    byteset_body.kids =
        builder.add_stmt_children(byteset_stmts);
    const ast::StmtId byteset_body_id = builder.add_stmt(byteset_body);
    ast::Method byteset_method;
    byteset_method.name = builder.intern("取字节");
    byteset_method.tag = 0x04010003u;
    byteset_method.owner = assembly.tag;
    byteset_method.attr = 1;
    byteset_method.ret_type = 0x80000005u;
    byteset_method.body = byteset_body_id;
    byteset_method.extra.origin =
        static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(byteset_method);

    // 链式：返回 取字节().成员 的链式调用；expr_a=0 表示隐式 self，
    // emit_e 写官方占位接收者。
    ast::Ref callee;
    callee.tag = 0x04010003u;
    callee.lib = 0xFFFEu;
    callee.kind = ast::RefKind::Method;
    callee.bound = 1;
    callee.name = builder.intern("取字节");
    const ast::RefId callee_id = builder.add_ref(callee);
    ast::NodeExtra call_extra;
    call_extra.call_kind =
        static_cast<std::uint8_t>(ast::CallKind::ChainMember);
    ast::Expr call;
    call.kind = ast::ExprKind::CallExpr;
    call.offset = 0;
    call.ref = callee_id;
    call.expr_a = 0;
    call.extra = builder.add_extra(call_extra);
    const ast::ExprId call_id = builder.add_expr(call);
    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    ret.offset = 0;
    ret.expr_a = call_id;
    const ast::StmtId ret_id = builder.add_stmt(ret);
    const ast::StmtId chain_stmts[] = {ret_id};
    ast::Stmt chain_body;
    chain_body.kind = ast::StmtKind::Block;
    chain_body.offset = 0;
    chain_body.kids = builder.add_stmt_children(chain_stmts);
    const ast::StmtId chain_body_id = builder.add_stmt(chain_body);
    ast::Method chain_method;
    chain_method.name = builder.intern("链式");
    chain_method.tag = 0x04010002u;
    chain_method.owner = assembly.tag;
    chain_method.attr = 1;
    chain_method.body = chain_body_id;
    chain_method.extra.origin =
        static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(chain_method);

    assembly.methods = {0, 2};
    program.assemblies.push_back(assembly);

    writer::FromTxtMeta meta;
    meta.program_type = 1000;
    meta.name = "mod";
    writer::SupportLibraryDescriptor library;
    library.short_name = "krnln";
    meta.support_libraries.push_back(library);

    writer::ContainerWriteRequest request;
    request.program = &program;
    request.from_txt = &meta;
    auto written = writer::write_container(request);
    if (!written.ok()) return written.status();
    const std::vector<std::uint8_t>& bytes = written.value();
    return common::write_all(path,
                             std::span<const std::uint8_t>(bytes));
}

// 批 59：省略可空 `参考` 形参的调用方必须压“清零临时槽”地址（ECL ABI），
// 不能传 NULL；否则被调方按参考写入会 SIGSEGV。覆盖：
//   * 本地类方法、平坦方法（COFF temp spill 区）；
//   * 整数 4B / 双精度 8B / 长整数 8B 槽（8B 槽写满 [槽]/[槽+4]）。
Status test_b59_omitted_ref_param() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("batch59: 临时目录失败");
    }
    const std::string project = common::path_join(directory, "proj");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b59_ref\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"batch59 omitted reference parameter\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "类1.class.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 类1, 公开\n"
            ".子程序 取文本, 文本型, 公开\n"
            ".参数 p, 文本型, 可空\n"
            ".参数 e, 整数型, 参考 可空\n"
            "    e ＝ 5\n"
            "    返回 (p ＋ 到文本 (e))\n");
    }
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 c, 类1\n"
            "    标准输出 (, c.取文本 (“a”) ＋ “|” ＋ 平坦引用 (“b”) ＋ "
            "“|” ＋ 到文本 (取数 ()) ＋ “|” ＋ 到文本 (取数 (, 3.5, 4)) ＋ "
            "“|” ＋ 到文本 (取数 (1, , 4)) ＋ 字符 (10))\n"
            "    返回 (0)\n"
            ".子程序 平坦引用, 文本型, 公开\n"
            ".参数 p, 文本型, 可空\n"
            ".参数 e, 整数型, 参考 可空\n"
            "    e ＝ 5\n"
            "    返回 (p ＋ 到文本 (e))\n"
            ".子程序 取数, 整数型, 公开\n"
            ".参数 e, 整数型, 参考 可空\n"
            ".参数 d, 双精度小数型, 参考 可空\n"
            ".参数 l, 长整数型, 参考 可空\n"
            "    e ＝ 2\n"
            "    d ＝ 3.5\n"
            "    l ＝ 4\n"
            "    返回 (e ＋ 取整 (d) ＋ 取整 (l))\n");
    }
    const std::string e_path = common::path_join(directory, "b59.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("batch59: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    const std::string exe_path = common::path_join(directory, "b59.exe");
    if (status.ok()) {
        const CliResult built = run_cli({"exe", e_path, exe_path});
        if (built.code != 0 ||
            !exe_build_ok(built.out)) {
            status = fail("batch59: exe code=" + std::to_string(built.code) +
                          " out=" + built.out + " err=" + built.err);
        }
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string stdout_bytes;
        status = run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (status.ok() && exit_code != 0) {
            status = fail("batch59: exe exit code " +
                          std::to_string(exit_code));
        }
        // 类方法 a5、平坦方法 b5；全省略 / 显式空 4B(e) / 显式空 8B(d)
        // 三种参考槽形态均得到 e+取整(d)+取整(l)=9。
        if (status.ok() && stdout_bytes != "a5|b5|9|9|9\r\n") {
            status = fail("batch59: stdout " + w18_escape(stdout_bytes) +
                          " != [a5|b5|9|9|9\\r\\n]");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 批 61：`置入代码` 自带 `ret N` 的用户方法（本地 + 模块导入）在 COFF
// 调用方不得再 `add esp,N`，否则 ESP 每次上漂。连续多次调用后仍应输出
// 与 ECL 一致的 V=98（本地 28 + 模块 70）。
Status test_b61_raw_ret_call_cleanup() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("batch61: 临时目录失败");
    }
    const std::string module = common::path_join(directory, "rmod");
    const std::string consumer = common::path_join(directory, "b61");
    const std::string module_config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"rmod\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"batch61 raw ret module\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string consumer_config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b61_rawret\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"batch61 raw ret calls\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": [\"rmod.ec\"]\n"
        "}";
    Status status = w19_write_file(
        common::path_join(module, "配置.config.json"), module_config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(module, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 程序集_r\n"
            ".子程序 _MID, 整数型, 公开\n"
            ".参数 x, 整数型\n"
            "    置入代码 ({ 139, 69, 8, 201, 194, 4, 0 })\n"
            "    返回 (0)\n"
            ".子程序 _MID2, 整数型, 公开\n"
            ".参数 a, 整数型\n"
            ".参数 b, 整数型\n"
            "    置入代码 ({ 139, 69, 8, 3, 69, 12, 201, 194, 8, 0 })\n"
            "    返回 (0)\n"
            // 严格入口（047a1ae）后 `ec` 要求模块有唯一 `_启动子程序`；
            // 本用例只测 _MID/_MID2 调用清理，空入口不改变断言。
            ".子程序 _启动子程序, 整数型\n"
            "    返回 (0)\n");
    }
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(consumer, "配置.config.json"),
            consumer_config);
    }
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(consumer, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _ID, 整数型, 公开\n"
            ".参数 x, 整数型\n"
            "    置入代码 ({ 139, 69, 8, 201, 194, 4, 0 })\n"
            "    返回 (0)\n"
            ".子程序 _ID2, 整数型, 公开\n"
            ".参数 a, 整数型\n"
            ".参数 b, 整数型\n"
            "    置入代码 ({ 139, 69, 8, 3, 69, 12, 201, 194, 8, 0 })\n"
            "    返回 (0)\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 v, 整数型\n"
            "    v ＝ 0\n"
            "    v ＝ v ＋ _ID (1)\n"
            "    v ＝ v ＋ _ID (2)\n"
            "    v ＝ v ＋ _ID (3)\n"
            "    v ＝ v ＋ _ID2 (4, 5)\n"
            "    v ＝ v ＋ _ID2 (6, 7)\n"
            "    v ＝ v ＋ _MID (10)\n"
            "    v ＝ v ＋ _MID (20)\n"
            "    v ＝ v ＋ _MID (30)\n"
            "    v ＝ v ＋ _MID2 (1, 2)\n"
            "    v ＝ v ＋ _MID2 (3, 4)\n"
            "    标准输出 (, “V=” ＋ 到文本 (v) ＋ 字符 (10))\n"
            "    返回 (0)\n");
    }
    const std::string module_ec = common::path_join(consumer, "rmod.ec");
    if (status.ok()) {
        const CliResult built = run_cli({"ec", module, module_ec});
        if (built.code != 0) {
            status = fail("batch61: ec code=" + std::to_string(built.code) +
                          " err=" + built.err);
        }
    }
    const std::string e_path = common::path_join(consumer, "b61.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", consumer, e_path});
        if (t2e.code != 0) {
            status = fail("batch61: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    const std::string exe_path = common::path_join(directory, "b61.exe");
    if (status.ok()) {
        const CliResult built = run_cli({"exe", e_path, exe_path});
        if (built.code != 0 ||
            !exe_build_ok(built.out)) {
            status = fail("batch61: exe code=" + std::to_string(built.code) +
                          " out=" + built.out + " err=" + built.err);
        }
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string stdout_bytes;
        status = run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (status.ok() && exit_code != 0) {
            status = fail("batch61: exe exit code " +
                          std::to_string(exit_code));
        }
        if (status.ok() && stdout_bytes != "V=98\r\n") {
            status = fail("batch61: stdout " + w18_escape(stdout_bytes) +
                          " != [V=98\\r\\n]");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 批 66：非参考 `字节集` 形参按 ECL ABI 传“调用方 4B 槽地址”，被调方
// 赋值时释放槽内旧块并写回调用方槽（docs/reference/batch64-byteset-param.md
// §2）。覆盖：整体赋值写回后的长度/首字节、槽到槽深拷贝不影响源变量、
// 字面量实参（临时 const 槽）与省略 `可空` 字节集（清零槽）。
Status test_b66_byteset_param_writeback() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("batch66: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b66_bin\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"batch66 byteset parameter writeback\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 改字节集, 整数型\n"
            ".参数 b, 字节集\n"
            "    b ＝ 到字节集 (“ABCDE”)\n"
            "    返回 (取字节集长度 (b))\n"
            ".子程序 抄字节集, 整数型\n"
            ".参数 p, 字节集\n"
            ".参数 q, 字节集\n"
            "    p ＝ q\n"
            "    返回 (取字节集长度 (p))\n"
            ".子程序 取长度, 整数型\n"
            ".参数 b, 字节集, 可空\n"
            "    返回 (取字节集长度 (b))\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 a, 字节集\n"
            ".局部变量 z, 字节集\n"
            "    a ＝ 到字节集 (“OLD”)\n"
            "    z ＝ 到字节集 (“WXYZ”)\n"
            "    标准输出 (, “L1=” ＋ 到文本 (取字节集长度 (a)) ＋ “,B1=” "
            "＋ 到文本 (a [1]) ＋ “,”)\n"
            "    标准输出 (, “L2=” ＋ 到文本 (改字节集 (a)) ＋ “,A=” ＋ "
            "到文本 (取字节集长度 (a)) ＋ “,” ＋ 到文本 (a [1]) ＋ “,”)\n"
            "    标准输出 (, “L3=” ＋ 到文本 (抄字节集 (a, z)) ＋ “,A2=” "
            "＋ 到文本 (取字节集长度 (a)) ＋ “,” ＋ 到文本 (a [1]) ＋ “,”)\n"
            "    标准输出 (, “L4=” ＋ 到文本 (改字节集 ({1, 2, 3})) ＋ "
            "“,Z=” ＋ 到文本 (取字节集长度 (z)) ＋ “,”)\n"
            "    标准输出 (, “L5=” ＋ 到文本 (取长度 ()) ＋ 字符 (10))\n"
            "    返回 (0)\n");
    }
    const std::string e_path = common::path_join(directory, "b66.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", directory, e_path});
        if (t2e.code != 0) {
            status = fail("batch66: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    const std::string exe_path = common::path_join(directory, "b66.exe");
    if (status.ok()) {
        const CliResult built = run_cli({"exe", e_path, exe_path});
        if (built.code != 0 ||
            !exe_build_ok(built.out)) {
            status = fail("batch66: exe code=" + std::to_string(built.code) +
                          " out=" + built.out + " err=" + built.err);
        }
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string stdout_bytes;
        status = run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (status.ok() && exit_code != 0) {
            status = fail("batch66: exe exit code " +
                          std::to_string(exit_code));
        }
        // ECL 语义（batch64 m1/m4/m13）：a 被改字节集写成 "ABCDE"（长度 5、
        // 首字节 'A'=65）；抄字节集 `p ＝ q` 深拷贝后写回首个实参槽，故 a
        // 变成 z 的内容 "WXYZ"（长度 4、首字节 'W'=87）而 z 不变；字面量
        // 临时槽调用后释放；省略可空字节集长度为 0。
        const std::string expected =
            "L1=3,B1=79,L2=5,A=5,65,L3=4,A2=4,87,L4=5,Z=4,L5=0\r\n";
        if (status.ok() && stdout_bytes != expected) {
            status = fail("batch66: stdout " + w18_escape(stdout_bytes) +
                          " != [" + w18_escape(expected) + "]");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 批 68 / 批 101 / 批 101-B1：普通 `通用型` 形参 ABI。
// 批 101 起按用户决策“全部按 ECL 来”改为 ECL 的自然宽度帧：
//   整数/文本/字节集/小数 → 4B value；长整数/双精度 → 8B value；
//   通用型值（如 `取字节集数据` 返回）仍按 ECL 压 12B MDATA。
// 批 101-B1：被调方普通 ALL 形参**栈占位**改为 ECL 的 0B（非可空）/4B
// （可空），读取仍是 12B，地址就是 ECL 的 `[ebp+disp]`
// （docs/reference/b101-all-present-abi.md §3.2/§4.3）。
// ECL 1.2.5.7 实测（tmp/b101-allpresent/b68probe，`ecl_b68.exe` 连跑 3 次）：
//   `看` 的前三个字段恒为 `G|0|0|` + 栈残留 dt（不可逐值断言）；
//   `看二(取字节集数据(...,10,1), 7)` 输出 `A|A|N|<文本指针>`——
//     ECL 认为 v 占 0B，`n` 读 [ebp+8] 即 v 的 lo（文本指针，逐次不同）；
//   `两个ALL("x","y")` → `Q||`，`三个(1,"m","n")` → `R|1||`。
// 本用例只锁定确定性部分（编译/运行成功、前缀与空串语义）；
// 帧字节与高低 dword 顺序由 `b101_all_present_value_jit` 静态断言，
// ALL 布局门禁由 `b101_all_param_layout`（ECL 5|1|120）覆盖。
Status test_b68_all_param_abi() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("batch68: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b68_all\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"batch68 ALL param 12B ABI\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 看\n"
            ".参数 v, 通用型\n"
            "    标准输出 (, “G|” ＋ 到文本 (到整数 (v)) ＋ “|” ＋ "
            "到文本 (到数值 (v)) ＋ “|” ＋ 到文本 (取运行时数据类型 (v)) "
            "＋ 字符 (10))\n"
            ".子程序 看二\n"
            ".参数 v, 通用型\n"
            ".参数 n, 整数型\n"
            "    标准输出 (, “A|” ＋ 到文本 (v) ＋ “|N|” ＋ 到文本 (n) ＋ "
            "字符 (10))\n"
            ".子程序 两个ALL\n"
            ".参数 a, 通用型\n"
            ".参数 b, 通用型\n"
            "    标准输出 (, “Q|” ＋ 到文本 (a) ＋ “|” ＋ 到文本 (b) ＋ "
            "字符 (10))\n"
            ".子程序 三个\n"
            ".参数 a, 整数型\n"
            ".参数 b, 通用型\n"
            ".参数 c, 通用型\n"
            "    标准输出 (, “R|” ＋ 到文本 (a) ＋ “|” ＋ 到文本 (b) ＋ "
            "“|” ＋ 到文本 (c) ＋ 字符 (10))\n"
            ".子程序 _启动子程序, 整数型\n"
            "    看 (1)\n"
            "    看 (“5”)\n"
            "    看 (2.5)\n"
            "    看 (真)\n"
            "    看二 (取字节集数据 (到字节集 (“A”), 10, 1), 7)\n"
            "    两个ALL (“x”, “y”)\n"
            "    三个 (1, “m”, “n”)\n"
            "    返回 (0)\n");
    }
    const std::string e_path = common::path_join(directory, "b68.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", directory, e_path});
        if (t2e.code != 0) {
            status = fail("batch68: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    const std::string exe_path = common::path_join(directory, "b68.exe");
    if (status.ok()) {
        const CliResult built = run_cli({"exe", e_path, exe_path});
        if (built.code != 0 ||
            !exe_build_ok(built.out)) {
            status = fail("batch68: exe code=" + std::to_string(built.code) +
                          " out=" + built.out + " err=" + built.err);
        }
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string stdout_bytes;
        status = run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (status.ok() && exit_code != 0) {
            status = fail("batch68: exe exit code " +
                          std::to_string(exit_code));
        }
        // 批 101-B1：具体实参不再装箱 12B，被调方按 ECL 口径读到栈垃圾 dt，
        // 因此 `看` 的前三个字段恒为 `G|0|0|`（dt 数值不可断言）；
        // `看二` 的非可空 ALL 占 0B → `n` 读 v 的 lo（文本指针，ECL 逐次
        // 不同），只断言前缀与数字后缀；其余行只依赖未读取的 ALL 输出
        // （空串）与 12B ALL 值实参后的标量偏移。
        std::vector<std::string> lines;
        std::size_t begin = 0;
        while (begin < stdout_bytes.size()) {
            const std::size_t end = stdout_bytes.find('\n', begin);
            std::string line = stdout_bytes.substr(
                begin, end == std::string::npos ? std::string::npos
                                                : end - begin);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines.push_back(line);
            if (end == std::string::npos) break;
            begin = end + 1;
        }
        const std::vector<std::string> prefixes = {
            "G|0|0|", "G|0|0|", "G|0|0|", "G|0|0|", "A|A|N|"};
        const std::vector<std::string> exact = {"Q||", "R|1||"};
        const auto digits_only = [](const std::string& s) {
            return !s.empty() &&
                   s.find_first_not_of("0123456789") == std::string::npos;
        };
        bool ok = lines.size() == prefixes.size() + exact.size();
        for (std::size_t n = 0; ok && n < prefixes.size(); ++n) {
            const std::string& want = prefixes[n];
            ok = lines[n].rfind(want, 0) == 0;
            if (ok && n + 1 == prefixes.size()) {
                // A|A|N|<lo 指针>：后缀必须是十进制数字。
                ok = digits_only(lines[n].substr(want.size()));
            }
        }
        for (std::size_t n = 0; ok && n < exact.size(); ++n) {
            ok = lines[prefixes.size() + n] == exact[n];
        }
        if (status.ok() && !ok) {
            status = fail("batch68: stdout " + w18_escape(stdout_bytes) +
                          " 与 ECL 0B/4B ALL 布局期望（0|0| 前缀 + 空串 + "
                          "n 读 v 的 lo）不符");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 批 101b：`返回(通用型形参)` 的消费侧不再把调用方栈残留当文本/字节集
// 指针。ECL 1.2.5.7 实测（tmp/b101ret）：
//   `到文本(转发(5))` / `到文本(转发("x"))` / `到文本(转发(1.5))`
//   全部 rc=0 且输出空串；`到文本(转发(取字节集数据(...,4,1)))` 输出
//   `16961`（完整 12B MDATA 实参保留真实 dt）。
// 回归：修复前默认（LinkImage）模式在 `返回(ALL)` 深拷贝处
// 0xC0000005（dt 残留命中字节集码）。本用例同时覆盖默认与 `--static`。
Status test_b101_all_return_forward() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b101b: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b101ret\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"batch101b ALL return forward\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 转发, 通用型\n"
            ".参数 v, 通用型\n"
            "    返回 (v)\n"
            ".子程序 _启动子程序, 整数型\n"
            "    标准输出 (, “A|”, 到文本 (转发 (5)), 字符 (10))\n"
            "    标准输出 (, “B|”, 到文本 (转发 (“x”)), 字符 (10))\n"
            "    标准输出 (, “C|”, 到文本 (转发 (1.5)), 字符 (10))\n"
            "    标准输出 (, “D|”, 到文本 (转发 (取字节集数据 "
            "(到字节集 (“AB”), 4, 1))), 字符 (10))\n"
            "    返回 (0)\n");
    }
    const std::string e_path = common::path_join(directory, "b101b.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", directory, e_path});
        if (t2e.code != 0) {
            status = fail("b101b: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    const std::string expected_stdout = "A|\r\nB|\r\nC|\r\nD|16961\r\n";
    const auto run_mode = [&](const char* name,
                              std::vector<std::string> extra) -> Status {
        std::vector<std::string> build_args = {"exe"};
        build_args.insert(build_args.end(), extra.begin(), extra.end());
        build_args.push_back(e_path);
        const std::string exe_path =
            common::path_join(directory, std::string("b101b_") + name + ".exe");
        build_args.push_back(exe_path);
        const CliResult built = run_cli(build_args);
        if (built.code != 0 || !exe_build_ok(built.out)) {
            return fail(std::string("b101b[") + name + "]: exe code=" +
                        std::to_string(built.code) + " err=" + built.err);
        }
        int exit_code = -1;
        std::string stdout_bytes;
        Status run_status =
            run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (!run_status.ok()) return run_status;
        if (exit_code != 0) {
            return fail(std::string("b101b[") + name + "]: exit code " +
                        std::to_string(exit_code));
        }
        if (stdout_bytes != expected_stdout) {
            return fail(std::string("b101b[") + name + "]: stdout " +
                        w18_escape(stdout_bytes) + " 期望 " +
                        w18_escape(expected_stdout));
        }
        return {};
    };
    if (status.ok()) status = run_mode("dynamic", {});
    if (status.ok()) status = run_mode("static", {"--static"});
    remove_directory_tree(directory);
    return status;
}

// 批 101-B1：被调方普通 `通用型` 形参栈占位按 ECL 1.2.5.7 改为
// **非可空 0B / 可空 4B**（读取仍是 12B `{lo,hi,dt}`，地址即 ECL 的
// `[ebp+disp]`）。证据 docs/reference/b101-all-present-abi.md §3.2/§4.3，
// 探针 tmp/b101-allpresent/{p5_offset,p6_multi,layoutprobe}：
//   `看后2(5,7)`（v ALL 非可空, n 整数）  → ECL 5（n 读 [ebp+8]=v 的 lo）
//   `看后(5,7)` （v ALL 可空, n 整数 可空）→ ECL 1（n 读 [ebp+0xc]=v 的标志）
//   `三个(1,2,3,9)`/`混(1,2,9)`/`取b(1,2)` → ECL 1/2/0
// 合并夹具 `5|1|120` 由 ECL 1.2.5.7 实测（tmp/b101-allpresent/layoutprobe/
// ecl_build.log + run_ecl.out）。四条入口都必须一致：
//   txt 直编 × {默认 LinkImage, --static COFF}、t2e `.e` × {默认, --static}。
Status test_b101_all_param_layout() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b101layout: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b101layout\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"b101 ALL callee placeholder layout\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 看后2, 整数型\n"
            ".参数 v, 通用型\n"
            ".参数 n, 整数型\n"
            "    返回 (n)\n"
            ".子程序 看后, 整数型\n"
            ".参数 v, 通用型, 可空\n"
            ".参数 n, 整数型, 可空\n"
            ".如果 (是否为空 (n))\n"
            "    返回 (1)\n"
            ".否则\n"
            "    返回 (n)\n"
            ".如果结束\n"
            ".子程序 三个, 整数型\n"
            ".参数 a, 通用型, 可空\n"
            ".参数 b, 通用型, 可空\n"
            ".参数 c, 通用型, 可空\n"
            ".参数 n, 整数型\n"
            "    返回 (n)\n"
            ".子程序 混, 整数型\n"
            ".参数 a, 通用型\n"
            ".参数 b, 通用型, 可空\n"
            ".参数 n, 整数型\n"
            "    返回 (n)\n"
            ".子程序 取b, 通用型\n"
            ".参数 a, 通用型, 可空\n"
            ".参数 b, 通用型, 可空\n"
            "    返回 (b)\n"
            ".子程序 _启动子程序, 整数型\n"
            "    标准输出 (, 到文本 (看后2 (5, 7)))\n"
            "    标准输出 (, “|”)\n"
            "    标准输出 (, 到文本 (看后 (5, 7)))\n"
            "    标准输出 (, “|”)\n"
            "    标准输出 (, 到文本 (三个 (1, 2, 3, 9)))\n"
            "    标准输出 (, 到文本 (混 (1, 2, 9)))\n"
            "    标准输出 (, 到文本 (到整数 (取b (1, 2))))\n"
            "    返回 (0)\n");
    }
    const std::string e_path = common::path_join(directory, "b101layout.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", directory, e_path});
        if (t2e.code != 0) {
            status = fail("b101layout: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    // 普通 COFF 入口：`ast --emit=obj` 必须成功（--static 链接的正是这一份
    // COFF 代码；运行语义由下方 --static 用例断言）。
    if (status.ok()) {
        const CliResult obj =
            run_cli({"ast", e_path, "--emit=obj", "--output",
                     common::path_join(directory, "b101layout.obj")});
        if (obj.code != 0) {
            status = fail("b101layout: ast --emit=obj code=" +
                          std::to_string(obj.code) + " err=" + obj.err);
        }
    }
    const std::string expected_stdout = "5|1|120";
    const auto run_case = [&](const char* label, const std::string& input,
                              std::vector<std::string> extra) -> Status {
        std::vector<std::string> args = {"exe"};
        args.insert(args.end(), extra.begin(), extra.end());
        args.push_back(input);
        const std::string exe_path = common::path_join(
            directory, std::string("b101layout_") + label + ".exe");
        args.push_back(exe_path);
        const CliResult built = run_cli(args);
        if (built.code != 0 || !exe_build_ok(built.out)) {
            return fail(std::string("b101layout[") + label + "]: exe code=" +
                        std::to_string(built.code) + " out=" + built.out +
                        " err=" + built.err);
        }
        int exit_code = -1;
        std::string stdout_bytes;
        Status run_status =
            run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (!run_status.ok()) return run_status;
        if (exit_code != 0) {
            return fail(std::string("b101layout[") + label +
                        "]: exit code " + std::to_string(exit_code));
        }
        if (stdout_bytes != expected_stdout) {
            return fail(std::string("b101layout[") + label + "]: stdout " +
                        w18_escape(stdout_bytes) + " 期望 " +
                        w18_escape(expected_stdout) + "（ECL 1.2.5.7）");
        }
        return {};
    };
    if (status.ok()) status = run_case("txt_dynamic", directory, {});
    if (status.ok()) status = run_case("txt_static", directory, {"--static"});
    if (status.ok()) status = run_case("e_dynamic", e_path, {});
    if (status.ok()) status = run_case("e_static", e_path, {"--static"});
    remove_directory_tree(directory);
    return status;
}

// 批 101（项 5）：数值字面量数组作为**通用型实参**时的 ECL 编组。
// ECL 1.2.5.7 传 dt=0x80000005（字节集）常量，数据按元素自然宽度拼接、
// 无数组计数头（docs/reference/b101-literal-array-probes.md §8）：
//   `取运行时数据类型({...})` 恒 -2147483643；`到字节集({300})` 长度 4
//   （int32 LE 2C 01 00 00）；`到文本({1,2})` 输出字节 01 02。
// 回归面：声明为字节集的形参仍是“逐元素截断 1B”（§6.1/§6.3，
// `取字节集长度({300})`=1），逻辑/文本/日期字面量数组在 bind 阶段即
// 10044，真实数组变量同样 10044（不进入本路径）。
Status test_b101_generic_literal_array_abi() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b101litarr: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b101litarr\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"b101 generic literal array boxing\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    标准输出 (, “R|”, 到文本 (取运行时数据类型 ({1, 2})), "
            "字符 (10))\n"
            "    标准输出 (, “R|”, 到文本 (取运行时数据类型 ({})), "
            "字符 (10))\n"
            "    标准输出 (, “R|”, 到文本 (取运行时数据类型 ({1.5})), "
            "字符 (10))\n"
            "    标准输出 (, “B|”, 到文本 (取字节集长度 (到字节集 "
            "({300}))), 字符 (10))\n"
            "    标准输出 (, “B|”, 到文本 (取字节集长度 (到字节集 "
            "({1, 2}))), 字符 (10))\n"
            "    标准输出 (, “B|”, 到文本 (取字节集长度 (到字节集 "
            "({1.5}))), 字符 (10))\n"
            "    标准输出 (, “B|”, 到文本 (取字节集长度 (到字节集 "
            "({}))), 字符 (10))\n"
            "    标准输出 (, “B|”, 到文本 (取字节集长度 (到字节集 "
            "({255, 256}))), 字符 (10))\n"
            "    标准输出 (, “B|”, 到文本 (取字节集长度 (到字节集 "
            "({2147483648}))), 字符 (10))\n"
            "    标准输出 (, “T|[”, 到文本 ({1, 2}), “]”, 字符 (10))\n"
            "    标准输出 (, “T|[”, 到文本 ({300}), “]”, 字符 (10))\n"
            // 声明为字节集的形参：保持逐元素截断（不受本路径影响）。
            "    标准输出 (, “L|”, 到文本 (取字节集长度 ({300})), "
            "字符 (10))\n"
            "    返回 (0)\n");
    }
    const std::string e_path = common::path_join(directory, "b101litarr.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", directory, e_path});
        if (t2e.code != 0) {
            status = fail("b101litarr: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    // ECL 1.2.5.7 实测（同一文本工程）：三个通用型 dt 全 -2147483643；
    // 自然宽度 1B/4B/8B/0B/4B/8B；`到文本` 按 NUL 截止输出元素字节。
    const std::string expected_stdout =
        "R|-2147483643\r\n"
        "R|-2147483643\r\n"
        "R|-2147483643\r\n"
        "B|4\r\n"
        "B|2\r\n"
        "B|8\r\n"
        "B|0\r\n"
        "B|8\r\n"
        "B|8\r\n"
        "T|[\x01\x02]\r\n"
        "T|[\x2C\x01]\r\n"
        "L|1\r\n";
    const auto run_mode = [&](const char* name,
                              std::vector<std::string> extra) -> Status {
        std::vector<std::string> build_args = {"exe"};
        build_args.insert(build_args.end(), extra.begin(), extra.end());
        build_args.push_back(e_path);
        const std::string exe_path = common::path_join(
            directory, std::string("b101litarr_") + name + ".exe");
        build_args.push_back(exe_path);
        const CliResult built = run_cli(build_args);
        if (built.code != 0 || !exe_build_ok(built.out)) {
            return fail(std::string("b101litarr[") + name + "]: exe code=" +
                        std::to_string(built.code) + " err=" + built.err);
        }
        int exit_code = -1;
        std::string stdout_bytes;
        Status run_status =
            run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (!run_status.ok()) return run_status;
        if (exit_code != 0) {
            return fail(std::string("b101litarr[") + name + "]: exit code " +
                        std::to_string(exit_code));
        }
        if (stdout_bytes != expected_stdout) {
            return fail(std::string("b101litarr[") + name + "]: stdout " +
                        w18_escape(stdout_bytes) + " 期望 " +
                        w18_escape(expected_stdout));
        }
        return {};
    };
    if (status.ok()) status = run_mode("dynamic", {});
    if (status.ok()) status = run_mode("static", {"--static"});
    if (status.ok()) status = run_mode("independent", {"--independent"});
    remove_directory_tree(directory);
    return status;
}

// 批 101c：通用型方法返回**具体类型**时，默认复刻 ECL 1.2.5.7 的寄存器
// 行为（只写自然宽度：4B 仅 EAX，double 写 EDX:EAX，不写 ECX=dt）。
// ECL 实测（tmp/b101c）：
//   `到文本(取文())` / `到文本(转发(取文()))` / `到文本(取数())` /
//   `到文本(取双())` 全部空串；`到整数(取文())` 输出 `0`。
// `--strict-all-return` 恢复正确 ABI：abc/abc/5/1.5/0。
Status test_b101c_all_return_concrete() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b101c: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b101c\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"b101c concrete ALL return registers\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 取文, 通用型\n"
            "    返回 (“abc”)\n"
            ".子程序 取数, 通用型\n"
            "    返回 (5)\n"
            ".子程序 取双, 通用型\n"
            "    返回 (1.5)\n"
            ".子程序 转发, 通用型\n"
            ".参数 v, 通用型\n"
            "    返回 (v)\n"
            ".子程序 _启动子程序, 整数型\n"
            "    标准输出 (, “A|”, 到文本 (取文 ()), 字符 (10))\n"
            "    标准输出 (, “B|”, 到文本 (转发 (取文 ())), 字符 (10))\n"
            "    标准输出 (, “C|”, 到文本 (取数 ()), 字符 (10))\n"
            "    标准输出 (, “D|”, 到文本 (取双 ()), 字符 (10))\n"
            "    标准输出 (, “E|”, 到文本 (到整数 (取文 ())), 字符 (10))\n"
            "    返回 (0)\n");
    }
    const std::string e_path = common::path_join(directory, "b101c.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", directory, e_path});
        if (t2e.code != 0) {
            status = fail("b101c: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    const auto run_mode = [&](const char* name,
                              std::vector<std::string> extra,
                              const std::string& expected) -> Status {
        std::vector<std::string> build_args = {"exe"};
        build_args.insert(build_args.end(), extra.begin(), extra.end());
        build_args.push_back(e_path);
        const std::string exe_path = common::path_join(
            directory, std::string("b101c_") + name + ".exe");
        build_args.push_back(exe_path);
        const CliResult built = run_cli(build_args);
        if (built.code != 0 || !exe_build_ok(built.out)) {
            return fail(std::string("b101c[") + name + "]: exe code=" +
                        std::to_string(built.code) + " err=" + built.err);
        }
        int exit_code = -1;
        std::string stdout_bytes;
        Status run_status =
            run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (!run_status.ok()) return run_status;
        if (exit_code != 0) {
            return fail(std::string("b101c[") + name + "]: exit code " +
                        std::to_string(exit_code));
        }
        if (stdout_bytes != expected) {
            return fail(std::string("b101c[") + name + "]: stdout " +
                        w18_escape(stdout_bytes) + " 期望 " +
                        w18_escape(expected));
        }
        return {};
    };
    const std::string ecl_expected = "A|\r\nB|\r\nC|\r\nD|\r\nE|0\r\n";
    const std::string strict_expected =
        "A|abc\r\nB|abc\r\nC|5\r\nD|1.5\r\nE|0\r\n";
    if (status.ok()) status = run_mode("dynamic", {}, ecl_expected);
    if (status.ok()) status = run_mode("static", {"--static"}, ecl_expected);
    if (status.ok()) {
        status = run_mode("strict", {"--static", "--strict-all-return"},
                          strict_expected);
    }
    remove_directory_tree(directory);
    return status;
}

// 批 101c：`通用型` 方法返回数值字面量 `{1,2}` 时 ECL 生成**字节集
// 字面量**（OBJ 仅 `mov eax,econst`），不是整数数组块。ArrayHint 不写入
// `.e`，因此 codegen 必须按“纯数值字面量数组”兜底。默认（ECL）不写
// ECX(dt)，`取字节集长度` 会走类型错误框；这里只用 strict 开关验证值
// 语义（字节集块 + dt=0x80000005），避免自测触发模态框。
Status test_b101c_byteset_literal_return() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b101c bin: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b101cbin\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"b101c byteset ALL return\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 取集, 通用型\n"
            "    返回 ({ 1, 2 })\n"
            ".子程序 _启动子程序, 整数型\n"
            "    标准输出 (, 到文本 (取字节集长度 (取集 ())))\n"
            "    返回 (0)\n");
    }
    const std::string e_path = common::path_join(directory, "b101cbin.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", directory, e_path});
        if (t2e.code != 0) {
            status = fail("b101c bin: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    if (status.ok()) {
        const std::string exe_path =
            common::path_join(directory, "b101cbin.exe");
        const CliResult built =
            run_cli({"exe", "--static", "--strict-all-return", e_path,
                     exe_path});
        if (built.code != 0 || !exe_build_ok(built.out)) {
            status = fail("b101c bin: exe code=" +
                          std::to_string(built.code) + " err=" + built.err);
        } else {
            int exit_code = -1;
            std::string stdout_bytes;
            status =
                run_executable_capture(exe_path, exit_code, stdout_bytes);
            if (status.ok() &&
                (exit_code != 0 || stdout_bytes != "2")) {
                status = fail("b101c bin: exit=" +
                              std::to_string(exit_code) + " stdout=" +
                              w18_escape(stdout_bytes));
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

Status test_t2e_module_emit_gaps() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("t2e_module_emit_gaps: 临时目录失败");
    }
    Status status = w2e_write_emit_gap_module(
        common::path_join(directory, "mod.ec"));
    if (status.ok()) {
        status = w6b_write_text_project(
            directory, "cons", 1000, "[\"mod.ec\"]",
            ".版本 2\n"
            ".程序集 main\n"
            ".子程序 测试, 整数型, 公开\n"
            "    返回 (0)\n");
    }
    const std::string e_path = common::path_join(directory, "cons.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", directory, e_path});
        if (t2e.code != 0) {
            status = fail("t2e_module_emit_gaps: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    if (status.ok()) {
        auto bytes = common::read_all(e_path);
        if (!bytes.ok()) {
            status = bytes.status();
        } else {
            const std::vector<std::uint8_t>& data = bytes.value();
            const std::uint8_t placeholder[] = {0x38, 0xFE, 0xFF, 0x00,
                                                0x05, 0x3A, 0x21};
            const std::uint8_t empty_set[] = {0x1F, 0x20};
            const auto has = [&data](const std::uint8_t* needle,
                                     std::size_t size) {
                return std::search(data.begin(), data.end(), needle,
                                   needle + size) != data.end();
            };
            if (!has(placeholder, sizeof(placeholder))) {
                status = fail(
                    "t2e_module_emit_gaps: 缺少隐式 self 链基字节");
            } else if (!has(empty_set, sizeof(empty_set))) {
                status = fail(
                    "t2e_module_emit_gaps: 缺少空字节集字面量 1F 20");
            }
        }
    }
    if (status.ok()) {
        const std::string rt_path =
            common::path_join(directory, "cons_rt.e");
        const CliResult rt = run_cli({"emit-e", e_path, rt_path});
        if (rt.code != 0) {
            status = fail("t2e_module_emit_gaps: emit-e code=" +
                          std::to_string(rt.code) + " err=" + rt.err);
        } else {
            auto a = common::read_all(e_path);
            auto b = common::read_all(rt_path);
            if (!a.ok()) {
                status = a.status();
            } else if (!b.ok()) {
                status = b.status();
            } else if (a.value() != b.value()) {
                status = fail(
                    "t2e_module_emit_gaps: emit-e 回环字节不一致");
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 批 77：raw-ret 方法（方法体 `置入代码` 自带 `ret N`）调用后的 owned
// 临时清理。批 61 只修了净栈平衡；调用后清理仍按 cdecl 实参帧偏移读取
// 槽，而 `ret N` 已抬高 ESP（文本临时 MFree 堆损坏 / 字节集泄漏）。
// 覆盖语句调用、表达式调用（返回值保存 push 会覆盖最低 N 字节实参槽）
// 与多次循环稳定性；stdout 与 ECL 一致：S1/S2/N=8。
Status test_b77_raw_ret_owned_temp() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("batch77: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b77_rawret\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"batch77 raw ret owned temp cleanup\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 程序集1\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 i, 整数型\n"
            "    raw1 (“a” ＋ “b”)\n"
            "    raw2 (“c” ＋ “d”, 5)\n"
            "    标准输出 (, “S1” ＋ 字符 (10))\n"
            "    .计次循环首 (2000, i)\n"
            "        raw1 (“x” ＋ 到文本 (i))\n"
            "        raw2 (“y” ＋ 到文本 (i), i)\n"
            "    .计次循环尾 ()\n"
            "    标准输出 (, “S2” ＋ 字符 (10))\n"
            "    标准输出 (, “N=” ＋ 到文本 (raw2 (“a” ＋ “b”, 5))"
            " ＋ 字符 (10))\n"
            "    返回 (0)\n"
            ".子程序 raw1, 整数型\n"
            ".参数 s, 文本型\n"
            "    置入代码 ({ 184, 7, 0, 0, 0, 201, 194, 4, 0 })\n"
            "    返回 (0)\n"
            ".子程序 raw2, 整数型\n"
            ".参数 a, 文本型\n"
            ".参数 b, 整数型\n"
            "    置入代码 ({ 184, 8, 0, 0, 0, 201, 194, 8, 0 })\n"
            "    返回 (0)\n");
    }
    const std::string e_path = common::path_join(directory, "b77.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", directory, e_path});
        if (t2e.code != 0) {
            status = fail("batch77: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    const std::string exe_path = common::path_join(directory, "b77.exe");
    if (status.ok()) {
        const CliResult built = run_cli({"exe", e_path, exe_path});
        if (built.code != 0 ||
            !exe_build_ok(built.out)) {
            status = fail("batch77: exe code=" + std::to_string(built.code) +
                          " out=" + built.out + " err=" + built.err);
        }
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string stdout_bytes;
        status = run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (status.ok() && exit_code != 0) {
            status = fail("batch77: exe exit code " +
                          std::to_string(exit_code));
        }
        if (status.ok() && stdout_bytes != "S1\r\nS2\r\nN=8\r\n") {
            status = fail("batch77: stdout " + w18_escape(stdout_bytes) +
                          " != [S1|S2|N=8]");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 批 100：分支/循环里的 raw `ret N`（混合出口）必须与 ECL 同构：
// 方法整体 callee-clean（普通尾声也 `ret N`），COFF 调用点不再 `add esp,N`。
// 旧实现只识别顶层直线尾部，分支 raw 路径返回时被调方已 `ret N` 而调用方
// 又 `add esp,N`，ESP 每次上漂 N（q2_loopret 曾输出 `3` vs ECL `2,3`）。
// 本用例：1000 次交替走 raw/普通出口并校验局部 guard，另覆盖循环内 raw ret
// 的返回值（ECL：Late(2)/Late(3) = 2/3）。
Status test_b100_mixed_raw_ret_branch() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b100: 临时目录失败");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b100_mixed_rawret\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"b100 mixed raw ret exits\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 程序集1\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 i, 整数型\n"
            ".局部变量 s, 整数型\n"
            "    .计次循环首 (1000, i)\n"
            "        s ＝ s ＋ Mix (i ％ 2)\n"
            "    .计次循环尾 ()\n"
            "    标准输出 (, “S=” ＋ 到文本 (s) ＋ “,T=” ＋"
            " 到文本 (Mix (2)) ＋ “,” ＋ 到文本 (Late (2)) ＋ “,” ＋"
            " 到文本 (Late (3)) ＋ 字符 (10))\n"
            "    返回 (0)\n"
            ".子程序 Mix, 整数型\n"
            ".参数 x, 整数型\n"
            ".局部变量 guard, 整数型\n"
            "    guard ＝ 12345\n"
            "    .如果真 (x ＝ 1)\n"
            "        置入代码 ({ 139, 69, 8, 201, 194, 4, 0 })\n"
            "    .如果真结束\n"
            "    .如果真 (guard ≠ 12345)\n"
            "        返回 (-1)\n"
            "    .如果真结束\n"
            "    返回 (x ＋ 100)\n"
            ".子程序 Late, 整数型\n"
            ".参数 n, 整数型\n"
            ".局部变量 k, 整数型\n"
            "    .计次循环首 (n, k)\n"
            "        .如果真 (k ＝ 1)\n"
            "            置入代码 ({ 139, 69, 8, 201, 194, 4, 0 })\n"
            "        .如果真结束\n"
            "    .计次循环尾 ()\n"
            "    返回 (n ＋ 100)\n");
    }
    const std::string e_path = common::path_join(directory, "b100.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", directory, e_path});
        if (t2e.code != 0) {
            status = fail("b100: t2e code=" + std::to_string(t2e.code) +
                          " err=" + t2e.err);
        }
    }
    const std::string exe_path = common::path_join(directory, "b100.exe");
    if (status.ok()) {
        const CliResult built =
            run_cli({"exe", "--static", e_path, exe_path});
        if (built.code != 0 || !exe_build_ok(built.out)) {
            status = fail("b100: exe code=" + std::to_string(built.code) +
                          " out=" + built.out + " err=" + built.err);
        }
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string stdout_bytes;
        status = run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (status.ok() && exit_code != 0) {
            status = fail("b100: exe exit code " +
                          std::to_string(exit_code));
        }
        // 500×Mix(1)=500 + 500×Mix(0)=50000 → S=50500；Mix(2)=102；
        // Late(2)/Late(3) 走循环内 raw ret 分别返回 2/3（ECL 同值）。
        if (status.ok() && stdout_bytes != "S=50500,T=102,2,3\r\n") {
            status = fail("b100: stdout " + w18_escape(stdout_bytes) +
                          " != [S=50500,T=102,2,3]");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// C97-1 / B98：ECL 1.2.5.7 对 `&方法`（RefKind::SubPtr）目标的形参在取地址
// 阶段按 数组 10060 → 可空 10061 → 字节集 10063 的顺序拒绝：
//   错误(10060): 被取地址的子程序“X”的参数 N 不能为数组。
//   错误(10061): 被取地址的子程序“X”的参数 N 不能具有“可空”标志。
//   错误(10063): 被取地址的子程序“X”的参数 N 必须是基本数据类型，且不能为字节集。
// 不生成任何 thunk（docs/reference/b95-thunk-byteset-return.md §2.1、
// docs/reference/b98-misc-probes.md §3.5；`可空 字节集` 报 10061，不是
// 10063）。本用例覆盖字节集值参/参考、参考可空字节集、字节集数组、可空
// 文本四种形态、txt 与 `.e` 两条 check 通路、`.e` exe 通路；文本/整数
// 形参保持 rc=0；类 vtable 方法（ecxx 外部 COM 扩展，ECL 无对应规则）不受
// 影响。
Status test_c97_subptr_byteset_param() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("c97: 临时目录失败");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"c97_subptr\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"C97 SubPtr byteset param\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string neg_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 回调值, 整数型\n"
        ".参数 b, 字节集\n"
        "    返回 (取字节集长度 (b))\n"
        ".子程序 回调参考, 整数型\n"
        ".参数 b, 字节集, 参考\n"
        "    返回 (取字节集长度 (b))\n"
        ".子程序 回调可空, 整数型\n"
        ".参数 b, 字节集, 参考 可空\n"
        "    返回 (取字节集长度 (b))\n"
        ".子程序 回调数组, 整数型\n"
        ".参数 b, 字节集, 数组\n"
        "    返回 (取字节集长度 (b))\n"
        ".子程序 回调可空文本, 整数型\n"
        ".参数 t, 文本型, 可空\n"
        "    返回 (取文本长度 (t))\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 p, 子程序指针\n"
        "    p ＝ &回调值\n"
        "    p ＝ &回调参考\n"
        "    p ＝ &回调可空\n"
        "    p ＝ &回调数组\n"
        "    p ＝ &回调可空文本\n"
        "    返回 (0)\n";
    const std::string neg_dir = common::path_join(directory, "neg");
    Status status = w13b_write_project(
        neg_dir,
        {{"配置.config.json", config}, {"代码/main.e.txt", neg_code}});
    // B98：按 ECL 的形参类别逐项断言错误码（数组 10060 / 可空 10061 /
    // 字节集 10063），不能只认 10063。
    const auto expect_codes = [](const std::string& text) {
        struct Want {
            const char* method;
            const char* code;
        };
        static const Want kWants[] = {
            {"回调值", "10063"},     // 字节集值参
            {"回调参考", "10063"},   // 参考 字节集
            {"回调可空", "10061"},   // 参考 可空 字节集
            {"回调数组", "10060"},   // 字节集 数组
            {"回调可空文本", "10061"},  // 可空 文本型
        };
        for (const Want& want : kWants) {
            const std::string needle =
                std::string("错误(") + want.code + "): 被取地址的子程序“" +
                want.method + "”";
            if (text.find(needle) == std::string::npos) {
                return "缺少 " + needle;
            }
            const std::string code = std::string("ECL_") + want.code;
            if (text.find(code) == std::string::npos) {
                return "缺少 " + code + " 诊断码";
            }
        }
        if (text.find("参数 1") == std::string::npos) {
            return std::string("缺少 1 基参数序号");
        }
        return std::string();
    };
    // txt check：rc=3 + 各形态按 10060/10061/10063 分类。
    if (status.ok()) {
        const CliResult checked = run_cli({"check", neg_dir});
        const std::string problem = expect_codes(checked.out);
        if (checked.code != 3 || !problem.empty()) {
            status = fail("c97: txt check rc=" +
                          std::to_string(checked.code) + " " + problem +
                          " out=" + checked.out);
        }
    }
    // t2e 容错：仍产出 `.e`（rc=0，诊断降级为 warning）。
    const std::string e_path = common::path_join(directory, "neg.e");
    if (status.ok()) {
        const CliResult emitted = run_cli({"t2e", neg_dir, e_path});
        if (emitted.code != 0 || !common::path_exists(e_path)) {
            status = fail("c97: t2e rc=" + std::to_string(emitted.code) +
                          " err=" + emitted.err);
        }
    }
    // `.e` check 与 exe 同为 rc=3（绑定阶段拒绝，不产生产物）。
    if (status.ok()) {
        const CliResult checked = run_cli({"check", e_path});
        const std::string problem = expect_codes(checked.out);
        if (checked.code != 3 || !problem.empty()) {
            status = fail("c97: .e check rc=" +
                          std::to_string(checked.code) + " " + problem +
                          " out=" + checked.out);
        }
    }
    if (status.ok()) {
        const std::string exe_path = common::path_join(directory, "neg.exe");
        const CliResult built = run_cli({"exe", e_path, exe_path});
        if (built.code != 3 ||
            built.err.find("ECL_10061") == std::string::npos ||
            built.err.find("ECL_10060") == std::string::npos) {
            status = fail("c97: .e exe rc=" + std::to_string(built.code) +
                          " err=" + built.err);
        }
    }
    // 正向：文本/整数形参的 `&方法` 仍 rc=0。
    const std::string pos_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 回调T, 整数型\n"
        ".参数 t, 文本型\n"
        "    返回 (取文本长度 (t))\n"
        ".子程序 回调I, 整数型\n"
        ".参数 n, 整数型\n"
        "    返回 (n)\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 p, 子程序指针\n"
        "    p ＝ &回调T\n"
        "    p ＝ &回调I\n"
        "    返回 (0)\n";
    const std::string pos_dir = common::path_join(directory, "pos");
    if (status.ok()) {
        status = w13b_write_project(
            pos_dir,
            {{"配置.config.json", config}, {"代码/main.e.txt", pos_code}});
    }
    if (status.ok()) {
        const CliResult checked = run_cli({"check", pos_dir});
        if (checked.code != 0 ||
            checked.out.find("ECL_10063") != std::string::npos) {
            status = fail("c97: 文本/整数 &方法 rc=" +
                          std::to_string(checked.code) + " out=" +
                          checked.out);
        }
    }
    // 类 vtable：公开方法含字节集形参，不取地址，绑定阶段不得拒绝。
    if (status.ok()) {
        status = w20c1_class_struct_write_project(
            common::path_join(directory, "cls"), "C97 vtable", ".版本 2\n",
            {{"基.class.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 基\n"
              ".子程序 置B, , 公开\n"
              ".参数 b, 字节集\n"
              "    返回 ()\n"}},
            "\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 c, 基\n"
            "    c.置B (到字节集 (“A”))\n"
            "    返回 (0)\n");
    }
    if (status.ok()) {
        const CliResult checked =
            run_cli({"check", common::path_join(directory, "cls")});
        if (checked.code != 0) {
            status = fail("c97: vtable 字节集方法 rc=" +
                          std::to_string(checked.code) + " out=" +
                          checked.out);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// B98：ECL 1.2.5.7 的 `v ＝ v × 1` 自赋值 10092。
// ECL 的 ×1/÷1 恒等消除把 RHS 化简成目标自身，随后撞自赋值检查；
// `v × 2`、`v ＋ 0`、`v － 0`、`v － (2 － 2)`、`1 ÷ v`、成员/数组元素
// 不报（docs/reference/b98-misc-probes.md §2）。只对可达方法报；
// `&方法` 目标算编译根。
Status test_b98_self_assign_mul_one() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b98_self_assign: 临时目录失败");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b98_self_assign\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B98 v=v*1 10092\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string types =
        ".数据类型 点, , 测试\n"
        ".成员 x, 整数型\n";
    // 负向：×1 / ÷1 / 1×v / 折叠后的 1 / +折叠 0 全部报 10092。
    const std::string neg_code =
        ".版本 2\n"
        ".支持库 krnln\n" + types +
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 i, 整数型\n"
        "    i ＝ i × 1\n"
        "    i ＝ i ÷ 1\n"
        "    i ＝ 1 × i\n"
        "    i ＝ i × (2 － 1)\n"
        "    i ＝ i ＋ (2 － 2)\n"
        "    返回 (i)\n";
    const std::string neg_dir = common::path_join(directory, "neg");
    Status status = w13b_write_project(
        neg_dir,
        {{"配置.config.json", config}, {"代码/main.e.txt", neg_code}});
    const auto count_10092 = [](const std::string& text) {
        std::size_t count = 0;
        std::size_t at = 0;
        while ((at = text.find("ECL_10092", at)) != std::string::npos) {
            ++count;
            at += 9;
        }
        return count;
    };
    if (status.ok()) {
        const CliResult checked = run_cli({"check", neg_dir});
        if (checked.code != 3 || count_10092(checked.out) != 5 ||
            checked.out.find("不能将变量自身赋值给自身") ==
                std::string::npos) {
            status = fail("b98_self_assign: txt check rc=" +
                          std::to_string(checked.code) + " n=" +
                          std::to_string(count_10092(checked.out)) + " out=" +
                          checked.out);
        }
    }
    // t2e 容错：仍产出 `.e`；随后 `.e → exe` 严格通路必须报 10092。
    const std::string e_path = common::path_join(directory, "neg.e");
    if (status.ok()) {
        const CliResult emitted = run_cli({"t2e", neg_dir, e_path});
        if (emitted.code != 0 || !common::path_exists(e_path)) {
            status = fail("b98_self_assign: t2e rc=" +
                          std::to_string(emitted.code) + " err=" +
                          emitted.err);
        }
    }
    if (status.ok()) {
        const CliResult built = run_cli(
            {"exe", e_path, common::path_join(directory, "neg.exe")});
        if (built.code != 3 ||
            built.err.find("ECL_10092") == std::string::npos ||
            built.err.find("不能将变量自身赋值给自身") ==
                std::string::npos) {
            status = fail("b98_self_assign: .e exe rc=" +
                          std::to_string(built.code) + " err=" + built.err);
        }
    }
    // 正向：×2 / +0 / -0 / ×0 / 1÷v / 成员 / 数组元素不报；
    // 不可达方法（含直接 v ＝ v）不报。
    const std::string pos_code =
        ".版本 2\n"
        ".支持库 krnln\n" + types +
        ".程序集 main\n"
        ".子程序 私有过程, 整数型\n"
        ".局部变量 i, 整数型\n"
        "    i ＝ i × 1\n"
        "    i ＝ i\n"
        "    返回 (i)\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 i, 整数型\n"
        ".局部变量 p, 点\n"
        ".局部变量 a, 整数型, , \"3\"\n"
        "    i ＝ i × 2\n"
        "    i ＝ i ＋ 0\n"
        "    i ＝ i － 0\n"
        "    i ＝ i × 0\n"
        "    i ＝ 1 ÷ i\n"
        "    i ＝ i － (2 － 2)\n"
        "    p.x ＝ p.x × 1\n"
        "    a [1] ＝ a [1] × 1\n"
        "    返回 (i)\n";
    const std::string pos_dir = common::path_join(directory, "pos");
    if (status.ok()) {
        status = w13b_write_project(
            pos_dir,
            {{"配置.config.json", config}, {"代码/main.e.txt", pos_code}});
    }
    if (status.ok()) {
        const CliResult checked = run_cli({"check", pos_dir});
        if (checked.code != 0 ||
            checked.out.find("ECL_10092") != std::string::npos) {
            status = fail("b98_self_assign: 正例 rc=" +
                          std::to_string(checked.code) + " out=" +
                          checked.out);
        }
    }
    // `&方法` 目标算编译根：仅被取地址、从未调用的方法仍报 10092。
    const std::string root_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 回调, 整数型\n"
        ".局部变量 i, 整数型\n"
        "    i ＝ i × 1\n"
        "    返回 (i)\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 p, 子程序指针\n"
        "    p ＝ &回调\n"
        "    返回 (0)\n";
    const std::string root_dir = common::path_join(directory, "root");
    if (status.ok()) {
        status = w13b_write_project(
            root_dir,
            {{"配置.config.json", config}, {"代码/main.e.txt", root_code}});
    }
    if (status.ok()) {
        const CliResult checked = run_cli({"check", root_dir});
        if (checked.code != 3 ||
            checked.out.find("ECL_10092") == std::string::npos) {
            status = fail("b98_self_assign: &根 rc=" +
                          std::to_string(checked.code) + " out=" +
                          checked.out);
        }
    }
    // B99 Q1：ECL 的 ×1/÷1 恒等消除先把 `#常量` 折成数值再判定
    // （docs/reference/b99-diag-probes.md §2）：`“1”`/`“1.0”` 报 10092，
    // `“2”`/`“0”`/`“-1”` 不报，`真` 走 10044（不是 10092）。
    const std::string const_neg_dir = common::path_join(directory, "const_neg");
    if (status.ok()) {
        status = w13b_write_project(
            const_neg_dir,
            {{"配置.config.json", config},
             {"常量.e.txt",
              ".版本 2\n"
              ".常量 一, \"1\"\n"
              ".常量 一点零, \"1.0\"\n"},
             {"代码/main.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 main\n"
              ".子程序 _启动子程序, 整数型\n"
              ".局部变量 i, 整数型\n"
              "    i ＝ i × #一\n"
              "    i ＝ i × #一点零\n"
              "    i ＝ i ÷ #一\n"
              "    返回 (i)\n"}});
    }
    if (status.ok()) {
        const CliResult checked = run_cli({"check", const_neg_dir});
        if (checked.code != 3 || count_10092(checked.out) != 3) {
            status = fail("b99_const_self_assign: 常量 ×1 check rc=" +
                          std::to_string(checked.code) + " n=" +
                          std::to_string(count_10092(checked.out)) + " out=" +
                          checked.out);
        }
    }
    const std::string const_pos_dir = common::path_join(directory, "const_pos");
    if (status.ok()) {
        status = w13b_write_project(
            const_pos_dir,
            {{"配置.config.json", config},
             {"常量.e.txt",
              ".版本 2\n"
              ".常量 二, \"2\"\n"
              ".常量 零, \"0\"\n"
              ".常量 一, \"1\"\n"},
             {"代码/main.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 main\n"
              ".子程序 _启动子程序, 整数型\n"
              ".局部变量 i, 整数型\n"
              "    i ＝ i × #二\n"
              "    i ＝ i × #零\n"
              "    i ＝ i ＋ #零\n"
              "    i ＝ i － #零\n"
              "    i ＝ i ＋ #一\n"
              "    i ＝ i ＋ #零 ＋ #零\n"
              "    返回 (i)\n"}});
    }
    if (status.ok()) {
        const CliResult checked = run_cli({"check", const_pos_dir});
        if (checked.code != 0 ||
            checked.out.find("ECL_10092") != std::string::npos) {
            status = fail("b99_const_self_assign: 常量 2 rc=" +
                          std::to_string(checked.code) + " out=" +
                          checked.out);
        }
    }
    // `真` 常量：ECL 报 10044（逻辑型 → 双精度），绝不能误报 10092。
    const std::string const_bool_dir = common::path_join(directory, "const_bool");
    if (status.ok()) {
        status = w13b_write_project(
            const_bool_dir,
            {{"配置.config.json", config},
             {"常量.e.txt", ".版本 2\n.常量 真值, \"真\"\n"},
             {"代码/main.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 main\n"
              ".子程序 _启动子程序, 整数型\n"
              ".局部变量 i, 整数型\n"
              "    i ＝ i × #真值\n"
              "    返回 (i)\n"}});
    }
    if (status.ok()) {
        const CliResult checked = run_cli({"check", const_bool_dir});
        if (checked.out.find("ECL_10092") != std::string::npos) {
            status = fail("b99_const_self_assign: 真常量误报 10092 rc=" +
                          std::to_string(checked.code) + " out=" +
                          checked.out);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// B99 Q2：`×/÷/＼/％/－` 数值专用运算符的非数值操作数 → ECL 10044
// （“<源类型>” → 双精度小数型），check 与 exe 同码 rc=3。
// B99 Q2b：`＋` 的操作数方向规则（文本/字节集连接、逻辑自增、日期/结构/类
// 的 10072），均按 ECL 1.2.5.7 实测（tmp/b99q2、tmp/b99plus/summary.json）。
//   `t ＝ t` 纯自赋值仍 10092；`t ＝ t ＋ 1` 的源类型为“双精度小数型”。
Status test_b99_text_arithmetic_10044() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b99_text_arith: 临时目录失败");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b99_text_arith\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B99 text/bool arithmetic 10044\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string preamble =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n";
    const std::string tail = "    返回 (0)\n";
    const auto count_of = [](const std::string& text,
                             const std::string& needle) {
        std::size_t count = 0;
        std::size_t at = 0;
        while ((at = text.find(needle, at)) != std::string::npos) {
            ++count;
            at += needle.size();
        }
        return count;
    };
    const std::string text_msg =
        "不能将“文本型”数据转换到“双精度小数型”数据。";
    const std::string bool_msg =
        "不能将“逻辑型”数据转换到“双精度小数型”数据。";

    Status status;

    // 1) 文本操作数：× ÷ ＼ ％ － 各 1 例 → 5 条 10044，rc=3。
    if (status.ok()) {
        const std::string dir = common::path_join(directory, "text_arith");
        status = w13b_write_project(
            dir,
            {{"配置.config.json", config},
             {"代码/main.e.txt",
              preamble +
                  ".局部变量 t, 文本型\n"
                  "    t ＝ t × 1\n"
                  "    t ＝ t ÷ 1\n"
                  "    t ＝ t ＼ 1\n"
                  "    t ＝ t ％ 1\n"
                  "    t ＝ t － 1\n" +
                  tail}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir});
            if (checked.code != 3 ||
                count_of(checked.out, "ECL_10044") != 5 ||
                count_of(checked.out, text_msg) != 5 ||
                checked.out.find("ECL_10092") != std::string::npos) {
                status = fail("b99_text_arith: text check rc=" +
                              std::to_string(checked.code) + " n10044=" +
                              std::to_string(count_of(checked.out,
                                                      "ECL_10044")) +
                              " msg=" +
                              std::to_string(count_of(checked.out, text_msg)) +
                              " out=" + checked.out);
            }
        }
    }

    // 2) 逻辑操作数：b ＝ b × 1 → 逻辑型 → 双精度。
    if (status.ok()) {
        const std::string dir = common::path_join(directory, "bool_arith");
        status = w13b_write_project(
            dir,
            {{"配置.config.json", config},
             {"代码/main.e.txt", preamble +
                                     ".局部变量 b, 逻辑型\n"
                                     "    b ＝ b × 1\n" +
                                     tail}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir});
            if (checked.code != 3 ||
                checked.out.find("ECL_10044") == std::string::npos ||
                checked.out.find(bool_msg) == std::string::npos ||
                checked.out.find("ECL_10092") != std::string::npos) {
                status = fail("b99_text_arith: bool check rc=" +
                              std::to_string(checked.code) + " out=" +
                              checked.out);
            }
        }
    }

    // 3) 纯 `t ＝ t` 仍 10092（rc=3，不是 10044）。
    if (status.ok()) {
        const std::string dir = common::path_join(directory, "text_direct");
        status = w13b_write_project(
            dir,
            {{"配置.config.json", config},
             {"代码/main.e.txt", preamble +
                                     ".局部变量 t, 文本型\n"
                                     "    t ＝ t\n" +
                                     tail}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir});
            if (checked.code != 3 ||
                checked.out.find("ECL_10092") == std::string::npos ||
                checked.out.find("ECL_10044") != std::string::npos) {
                status = fail("b99_text_arith: t=t rc=" +
                              std::to_string(checked.code) + " out=" +
                              checked.out);
            }
        }
    }

    // 4) `＋` 矩阵（B99 Q2b，ECL 1.2.5.7 实测，tmp/b99plus/summary.json）。
    //    文案与码值逐字对齐；运算符级诊断是编译期硬错误（rc=3）。
    const std::string double_text_msg =
        "不能将“双精度小数型”数据转换到“文本型”数据。";
    const std::string double_bool_msg =
        "不能将“双精度小数型”数据转换到“逻辑型”数据。";
    const std::string double_binary_msg =
        "不能将“双精度小数型”数据转换到“字节集”数据。";
    const std::string add_unsupported_msg = "只能将数值、文本、字节集相加。";

    // 4a) 文本＋数值（字面量/反向）→ 双精度→文本，与赋值目标无关；
    //     `t ＋ 1 ＋ 1` 链式同样一条。
    if (status.ok()) {
        const std::string dir = common::path_join(directory, "add_text");
        status = w13b_write_project(
            dir,
            {{"配置.config.json", config},
             {"代码/main.e.txt", preamble +
                                     ".局部变量 t, 文本型\n"
                                     ".局部变量 x, 整数型\n"
                                     "    t ＝ t ＋ 1\n"
                                     "    t ＝ t ＋ 1.5\n"
                                     "    t ＝ 1 ＋ t\n"
                                     "    x ＝ t ＋ 1\n"
                                     "    t ＝ t ＋ 1 ＋ 1\n" +
                                     tail}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir});
            if (checked.code != 3 ||
                count_of(checked.out, "ECL_10044") != 5 ||
                count_of(checked.out, double_text_msg) != 5 ||
                checked.out.find("ECL_10072") != std::string::npos ||
                checked.out.find("ECL_10092") != std::string::npos) {
                status = fail("b99_text_arith: t+n rc=" +
                              std::to_string(checked.code) + " n10044=" +
                              std::to_string(count_of(checked.out,
                                                      "ECL_10044")) +
                              " out=" + checked.out);
            }
        }
    }

    // 4b) 文本＋文本仍合法（rc=0）。
    if (status.ok()) {
        const std::string dir = common::path_join(directory, "add_text_ok");
        status = w13b_write_project(
            dir, {{"配置.config.json", config},
                  {"代码/main.e.txt", preamble +
                                          ".局部变量 t, 文本型\n"
                                          "    t ＝ t ＋ t\n" +
                                          tail}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir});
            if (checked.code != 0 ||
                checked.out.find("ECL_10044") != std::string::npos ||
                checked.out.find("ECL_10072") != std::string::npos) {
                status = fail("b99_text_arith: t+t rc=" +
                              std::to_string(checked.code) + " out=" +
                              checked.out);
            }
        }
    }

    // 4c) 逻辑自增形态 `b ＝ b ＋ 1` → 双精度→逻辑型；非自增的
    //     `b2 ＝ b ＋ 1`、逻辑＋逻辑、逻辑＋文本、整数目标下的 `b ＋ 1`
    //     均为 10072（ECL 实测同码）。
    if (status.ok()) {
        const std::string dir = common::path_join(directory, "add_bool");
        status = w13b_write_project(
            dir,
            {{"配置.config.json", config},
             {"代码/main.e.txt", preamble +
                                     ".局部变量 b, 逻辑型\n"
                                     ".局部变量 b2, 逻辑型\n"
                                     ".局部变量 i, 整数型\n"
                                     ".局部变量 t, 文本型\n"
                                     "    b ＝ b ＋ 1\n"
                                     "    b2 ＝ b ＋ 1\n"
                                     "    b ＝ b ＋ b\n"
                                     "    i ＝ b ＋ 1\n"
                                     "    b ＝ b ＋ t\n" +
                                     tail}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir});
            if (checked.code != 3 ||
                count_of(checked.out, double_bool_msg) != 1 ||
                count_of(checked.out, "ECL_10072") != 4 ||
                count_of(checked.out, add_unsupported_msg) != 4 ||
                checked.out.find("ECL_10044") == std::string::npos) {
                status = fail("b99_text_arith: bool add rc=" +
                              std::to_string(checked.code) + " n10072=" +
                              std::to_string(count_of(checked.out,
                                                      "ECL_10072")) +
                              " out=" + checked.out);
            }
        }
    }

    // 4c-2) B100 Q2：`#常量` 与零值特例。ECL 只有**非零**数值立即量
    //      （字面量或 `#常量` 折出的数值）触发 10044；0 / 0.0 / #零 /
    //      (-1) 全部 10072（docs/reference/b100-numeric-diag-probes.md
    //      §2.2，tmp/b100r1）。
    if (status.ok()) {
        const std::string dir =
            common::path_join(directory, "add_bool_const");
        status = w13b_write_project(
            dir,
            {{"配置.config.json", config},
             {"常量.e.txt", ".版本 2\n.常量 一, \"1\"\n.常量 零, \"0\"\n"},
             {"代码/main.e.txt", preamble +
                                     ".局部变量 b, 逻辑型\n"
                                     "    b ＝ b ＋ 1\n"
                                     "    b ＝ b ＋ #一\n"
                                     "    b ＝ b ＋ 0\n"
                                     "    b ＝ b ＋ #零\n"
                                     "    b ＝ b ＋ (-1)\n" +
                                     tail}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir});
            if (checked.code != 3 ||
                count_of(checked.out, "ECL_10044") != 2 ||
                count_of(checked.out, double_bool_msg) != 2 ||
                count_of(checked.out, "ECL_10072") != 3 ||
                count_of(checked.out, add_unsupported_msg) != 3) {
                status = fail("b99_text_arith: bool const add rc=" +
                              std::to_string(checked.code) + " n10044=" +
                              std::to_string(count_of(checked.out,
                                                      "ECL_10044")) +
                              " n10072=" +
                              std::to_string(count_of(checked.out,
                                                      "ECL_10072")) +
                              " out=" + checked.out);
            }
        }
    }

    // 4c-3) B100 T1：一元负的诊断源类型恒为双精度小数型（批 67 已确认
    //      ECL 一元负按 Double 计算）；`b ＝ －1` 报双精度→逻辑型，不是
    //      “整数型→逻辑型”。
    if (status.ok()) {
        const std::string dir = common::path_join(directory, "neg_bool");
        status = w13b_write_project(
            dir,
            {{"配置.config.json", config},
             {"代码/main.e.txt", preamble +
                                     ".局部变量 b, 逻辑型\n"
                                     "    b ＝ －1\n" +
                                     tail}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir});
            if (checked.code != 1 ||
                checked.out.find(double_bool_msg) == std::string::npos ||
                checked.out.find("整数型”数据转换到“逻辑型") !=
                    std::string::npos) {
                status = fail("b99_text_arith: unary neg rc=" +
                              std::to_string(checked.code) + " out=" +
                              checked.out);
            }
        }
    }

    // 4c-4) B100 Q3：变体型/语句型/库对象参与 `＋` → 10072（ECL 与赋值
    //      目标无关，tmp/b100r1 §3）；通用型 / 参考 通用型仍通过。
    if (status.ok()) {
        const std::string dir = common::path_join(directory, "add_objects");
        status = w13b_write_project(
            dir,
            {{"配置.config.json", config},
             {"代码/main.e.txt", preamble +
                                     ".局部变量 v, 变体型\n"
                                     ".局部变量 s, 语句型\n"
                                     ".局部变量 o, 对象\n"
                                     ".局部变量 f, 字体\n"
                                     ".局部变量 i, 整数型\n"
                                     ".局部变量 t, 文本型\n"
                                     "    i ＝ v ＋ 1\n"
                                     "    t ＝ v ＋ “a”\n"
                                     "    i ＝ s ＋ 1\n"
                                     "    t ＝ o ＋ “a”\n"
                                     "    i ＝ o ＋ 1\n"
                                     "    t ＝ f ＋ “a”\n" +
                                     tail}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir});
            if (checked.code != 3 ||
                count_of(checked.out, "ECL_10072") != 6 ||
                count_of(checked.out, add_unsupported_msg) != 6 ||
                count_of(checked.out, "ECL_10044") != 0) {
                status = fail("b99_text_arith: object add rc=" +
                              std::to_string(checked.code) + " n10072=" +
                              std::to_string(count_of(checked.out,
                                                      "ECL_10072")) +
                              " out=" + checked.out);
            }
        }
    }
    if (status.ok()) {
        const std::string dir = common::path_join(directory, "add_generic");
        status = w13b_write_project(
            dir,
            {{"配置.config.json", config},
             {"代码/main.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 main\n"
              ".子程序 f, 整数型\n"
              ".参数 a, 通用型\n"
              ".局部变量 i, 整数型\n"
              "    i ＝ a ＋ 1\n"
              "    返回 (i)\n"
              ".子程序 g, 整数型\n"
              ".参数 a, 通用型, 参考\n"
              ".局部变量 i, 整数型\n"
              "    i ＝ a ＋ 1\n"
              "    返回 (i)\n"
              ".子程序 _启动子程序, 整数型\n"
              ".局部变量 x, 整数型\n"
              "    x ＝ f (1)\n"
              "    x ＝ g (x)\n"
              "    返回 (x)\n"}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir});
            if (checked.code != 0 ||
                checked.out.find("ECL_10072") != std::string::npos ||
                checked.out.find("ECL_10044") != std::string::npos) {
                status = fail("b99_text_arith: generic add rc=" +
                              std::to_string(checked.code) + " out=" +
                              checked.out);
            }
        }
    }

    // 4d) 日期＋数值、结构＋数值、类对象＋数值 → 10072；
    //     字节集＋数值 → 双精度→字节集。
    if (status.ok()) {
        const std::string dir = common::path_join(directory, "add_date");
        status = w13b_write_project(
            dir, {{"配置.config.json", config},
                  {"代码/main.e.txt", preamble +
                                          ".局部变量 d, 日期时间型\n"
                                          "    d ＝ d ＋ 1\n" +
                                          tail}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir});
            if (checked.code != 3 ||
                checked.out.find("ECL_10072") == std::string::npos ||
                checked.out.find(add_unsupported_msg) ==
                    std::string::npos) {
                status = fail("b99_text_arith: date add rc=" +
                              std::to_string(checked.code) + " out=" +
                              checked.out);
            }
        }
    }
    if (status.ok()) {
        const std::string dir = common::path_join(directory, "add_binary");
        status = w13b_write_project(
            dir, {{"配置.config.json", config},
                  {"代码/main.e.txt", preamble +
                                          ".局部变量 r, 字节集\n"
                                          "    r ＝ r ＋ 1\n" +
                                          tail}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir});
            if (checked.code != 3 ||
                checked.out.find("ECL_10044") == std::string::npos ||
                checked.out.find(double_binary_msg) == std::string::npos) {
                status = fail("b99_text_arith: binary add rc=" +
                              std::to_string(checked.code) + " out=" +
                              checked.out);
            }
        }
    }
    if (status.ok()) {
        const std::string dir = common::path_join(directory, "add_struct");
        status = w13b_write_project(
            dir,
            {{"配置.config.json", config},
             {"自定义类型.e.txt",
              ".版本 2\n.数据类型 点\n.成员 x, 整数型\n"},
             {"代码/main.e.txt", preamble +
                                     ".局部变量 p, 点\n"
                                     "    p ＝ p ＋ 1\n" +
                                     tail}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir});
            if (checked.code != 3 ||
                checked.out.find("ECL_10072") == std::string::npos ||
                checked.out.find(add_unsupported_msg) ==
                    std::string::npos) {
                status = fail("b99_text_arith: struct add rc=" +
                              std::to_string(checked.code) + " out=" +
                              checked.out);
            }
        }
    }
    if (status.ok()) {
        const std::string dir = common::path_join(directory, "add_class");
        status = w13b_write_project(
            dir,
            {{"配置.config.json", config},
             {"代码/类1.class.e.txt",
              ".版本 2\n.支持库 krnln\n.程序集 类1\n"
              ".程序集变量 m_值, 整数型\n"},
             {"代码/main.e.txt", preamble +
                                     ".局部变量 c, 类1\n"
                                     "    c ＝ c ＋ 1\n" +
                                     tail}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir});
            if (checked.code != 3 ||
                checked.out.find("ECL_10072") == std::string::npos ||
                checked.out.find(add_unsupported_msg) ==
                    std::string::npos) {
                status = fail("b99_text_arith: class add rc=" +
                              std::to_string(checked.code) + " out=" +
                              checked.out);
            }
        }
    }

    // 5) 数值自赋值矩阵不回归：整数/长整数/小数/双精度 ×1 各 1 条 10092。
    if (status.ok()) {
        const std::string dir = common::path_join(directory, "numeric_self");
        status = w13b_write_project(
            dir,
            {{"配置.config.json", config},
             {"代码/main.e.txt",
              preamble +
                  ".局部变量 i, 整数型\n"
                  ".局部变量 l, 长整数型\n"
                  ".局部变量 f, 小数型\n"
                  ".局部变量 d, 双精度小数型\n"
                  "    i ＝ i × 1\n"
                  "    l ＝ l × 1\n"
                  "    f ＝ f × 1\n"
                  "    d ＝ d × 1\n" +
                  tail}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir});
            if (checked.code != 3 ||
                count_of(checked.out, "ECL_10092") != 4 ||
                checked.out.find("ECL_10044") != std::string::npos) {
                status = fail(
                    "b99_text_arith: numeric self rc=" +
                    std::to_string(checked.code) + " n10092=" +
                    std::to_string(count_of(checked.out, "ECL_10092")) +
                    " out=" + checked.out);
            }
        }
    }

    remove_directory_tree(directory);
    return status;
}

// B100 R3 Q1：`－ × ÷ ＼ ％` 对非数值库类型 6 类 × 5 运算符全部 10044，
// 源类型为 libmeta 中文原名，目标恒为“双精度小数型”；语句型显示
// “条件语句型”。ECL 黄金证据见 docs/reference/b100r3-diag-probes.md §1
// （tmp/b100r3/logs/q1_*）。
Status test_b100r3_q1_numeric_only_library() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b100r3_q1: 临时目录失败");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b100r3_q1\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B100 R3 Q1 numeric-only library types\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string preamble =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n";
    const std::string tail = "    返回 (0)\n";
    const auto count_of = [](const std::string& text,
                             const std::string& needle) {
        std::size_t count = 0;
        std::size_t at = 0;
        while ((at = text.find(needle, at)) != std::string::npos) {
            ++count;
            at += needle.size();
        }
        return count;
    };
    const std::string dir = common::path_join(directory, "q1_matrix");
    std::string body;
    const std::pair<const char*, const char*> types[] = {
        {"v", "变体型"},   {"s", "语句型"}, {"f", "字体"},
        {"o", "对象"},     {"e", "编辑框"}, {"q", "数据源"}};
    const char* const ops[] = {"－", "×", "÷", "＼", "％"};
    for (const auto& [name, type] : types) {
        body += std::string(".局部变量 ") + name + ", " + type + "\n";
    }
    body += ".局部变量 i, 整数型\n";
    for (const auto& [name, type] : types) {
        (void)type;
        for (const char* op : ops) {
            body += std::string("    i ＝ ") + name + " " + op + " 1\n";
        }
    }
    Status status = w13b_write_project(
        dir, {{"配置.config.json", config},
              {"代码/main.e.txt", preamble + body + tail}});
    if (!status.ok()) return status;
    const CliResult checked = run_cli({"check", dir});
    const std::string msg_tail = "数据转换到“双精度小数型”数据。";
    const std::pair<const char*, const char*> expected[] = {
        {"变体型", "不能将“变体型”"},
        {"条件语句型", "不能将“条件语句型”"},
        {"字体", "不能将“字体”"},
        {"对象", "不能将“对象”"},
        {"编辑框", "不能将“编辑框”"},
        {"数据源", "不能将“数据源”"}};
    if (checked.code != 3 ||
        count_of(checked.out, "ECL_10044") != 30 ||
        count_of(checked.out, "ECL_10072") != 0) {
        status = fail("b100r3_q1: rc=" + std::to_string(checked.code) +
                      " n10044=" +
                      std::to_string(count_of(checked.out, "ECL_10044")) +
                      " out=" + checked.out);
    }
    for (const auto& [name, prefix] : expected) {
        if (!status.ok()) break;
        if (count_of(checked.out, prefix) != 5 ||
            count_of(checked.out, std::string(prefix) + msg_tail) != 5) {
            status = fail(std::string("b100r3_q1: ") + name + " n=" +
                          std::to_string(count_of(checked.out, prefix)) +
                          " out=" + checked.out);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// B100 R3 Q1/Q2 反向：通用型/数值型/枚举库类型参与 `－ × ÷ ＼ ％ ＋`
// 仍成功（ECL 实测 rc=1，docs/reference/b100r3-diag-probes.md §1.2/§2.2）。
Status test_b100r3_q1_reverse_enums() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b100r3_q1r: 临时目录失败");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b100r3_q1r\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B100 R3 Q1 reverse enum/generic\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string content =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 vt, 变体类型\n"
        ".局部变量 g, 通用型\n"
        ".局部变量 i, 整数型\n"
        ".局部变量 d, 双精度小数型\n"
        "    i ＝ vt ＋ 1\n"
        "    i ＝ vt － 1\n"
        "    i ＝ vt × 1\n"
        "    i ＝ vt ÷ 1\n"
        "    i ＝ vt ＼ 1\n"
        "    i ＝ vt ％ 1\n"
        "    i ＝ g ＋ 1\n"
        "    i ＝ g － 1\n"
        "    i ＝ g × 1\n"
        "    i ＝ g ÷ 1\n"
        "    i ＝ g ＼ 1\n"
        "    i ＝ g ％ 1\n"
        "    i ＝ i ＋ 1\n"
        "    d ＝ d － 1\n"
        "    返回 (0)\n";
    const std::string dir = common::path_join(directory, "q1_reverse");
    Status status = w13b_write_project(
        dir, {{"配置.config.json", config},
              {"代码/main.e.txt", content}});
    if (!status.ok()) return status;
    const CliResult checked = run_cli({"check", dir});
    if (checked.code != 0 ||
        checked.out.find("ECL_10044") != std::string::npos ||
        checked.out.find("ECL_10072") != std::string::npos) {
        status = fail("b100r3_q1r: rc=" + std::to_string(checked.code) +
                      " out=" + checked.out);
    }
    remove_directory_tree(directory);
    return status;
}

// B104-R2：非枚举库类型（字体/对象/数据源）↔ 文本型的赋值/返回必须报
// ECL 10044（ECL 1.2.5.7 实测 tmp/r2 g6_assign_* / g6_return_* /
// g6b_assign_* / g6b_return_*；数据源在 libmeta 中带 LDT_WIN_UNIT 位，
// 走组件型分支）。同库类型（f ＝ f2）与通用型源（f ＝ g）保持原放行路径，
// 不新增拒绝。7 条漏报中 6 条在此用例覆盖。
Status test_b104_r2_library_assign_return_10044() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b104r2_lib: 临时目录失败");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b104r2_lib\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B104-R2 library/text assignment and return\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string content =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 取字体, 文本型\n"
        ".局部变量 f0, 字体\n"
        "    返回 (f0)\n"
        ".子程序 造对象, 文本型\n"
        ".局部变量 o0, 对象\n"
        "    返回 (o0)\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 f, 字体\n"
        ".局部变量 f2, 字体\n"
        ".局部变量 ds, 数据源\n"
        ".局部变量 t, 文本型\n"
        ".局部变量 g, 通用型\n"
        "    t ＝ f\n"
        "    f ＝ t\n"
        "    t ＝ ds\n"
        "    ds ＝ t\n"
        "    t ＝ 取字体 ()\n"
        "    t ＝ 造对象 ()\n"
        "    f ＝ f2\n"
        "    f ＝ g\n"
        "    返回 (0)\n";
    const std::string dir = common::path_join(directory, "b104r2_lib");
    Status status = w13b_write_project(
        dir, {{"配置.config.json", config},
              {"代码/main.e.txt", content}});
    if (!status.ok()) return status;
    const auto count_of = [](const std::string& text,
                             const std::string& needle) {
        std::size_t count = 0;
        std::size_t at = 0;
        while ((at = text.find(needle, at)) != std::string::npos) {
            ++count;
            at += needle.size();
        }
        return count;
    };
    const CliResult checked = run_cli({"check", dir});
    const std::pair<const char*, std::size_t> expected[] = {
        {"不能将“字体”数据转换到“文本型”数据。", 2},        // t=f + 返回
        {"不能将“文本型”数据转换到“字体”数据。", 1},        // f=t
        {"不能将“数据源”数据转换到“文本型”数据。", 1},      // t=ds
        {"不能将“文本型”数据转换到“数据源”数据。", 1},      // ds=t
        {"不能将“对象”数据转换到“文本型”数据。", 1},        // 返回
        // B115：非枚举库类型 ← 通用型 亦 ECL 10044（tmp/b115 font_generic_to）。
        {"不能将“通用型”数据转换到“字体”数据。", 1}};       // f=g
    if (checked.code != 1 ||
        count_of(checked.out, "ECL_10044") != 7) {
        status = fail("b104r2_lib: rc=" + std::to_string(checked.code) +
                      " n10044=" +
                      std::to_string(count_of(checked.out, "ECL_10044")) +
                      " out=" + checked.out);
    }
    for (const auto& [needle, want] : expected) {
        if (!status.ok()) break;
        const std::size_t got = count_of(checked.out, needle);
        if (got != want) {
            status = fail("b104r2_lib: n(" + std::string(needle) + ")=" +
                          std::to_string(got) + " want=" +
                          std::to_string(want) + " out=" + checked.out);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// B104-R2：枚举库类型（变体类型 0x00010032）在赋值/比较中按整数型规约，
// 比较诊断的标量字面量方向归一化为“非字面量 → 字面量类型”。
// ECL 1.2.5.7 实测 tmp/r2 g3_enum_assign_text（漏报）、g3_enum_cmp_text、
// g3_text_cmp_enum、g3_enum_eq_int/g3_int_eq_enum（ECL 通过）以及
// g2*/g2c*/g6c* 的方向矩阵。
Status test_b104_r2_enum_and_compare_direction() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b104r2_enum: 临时目录失败");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b104r2_enum\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B104-R2 enum normalization and compare direction\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string content =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 e, 变体类型\n"
        ".局部变量 e2, 变体类型\n"
        ".局部变量 i, 整数型\n"
        ".局部变量 r, 逻辑型\n"
        ".局部变量 t, 文本型\n"
        ".局部变量 s, 语句型\n"
        ".局部变量 f, 字体\n"
        "    e ＝ \"x\"\n"
        "    e ＝ 1\n"
        "    e ＝ e2\n"
        "    r ＝ e ＝ 1\n"
        "    r ＝ 1 ＝ e\n"
        "    r ＝ e ＝ \"x\"\n"
        "    r ＝ \"x\" ＝ e\n"
        "    r ＝ \"x\" ＝ i\n"
        "    r ＝ 0 ＝ t\n"
        "    r ＝ \"x\" ＝ s\n"
        "    r ＝ 真 ＝ s\n"
        "    r ＝ \"x\" ＝ f\n"
        "    返回 (0)\n";
    const std::string dir = common::path_join(directory, "b104r2_enum");
    Status status = w13b_write_project(
        dir, {{"配置.config.json", config},
              {"代码/main.e.txt", content}});
    if (!status.ok()) return status;
    const auto count_of = [](const std::string& text,
                             const std::string& needle) {
        std::size_t count = 0;
        std::size_t at = 0;
        while ((at = text.find(needle, at)) != std::string::npos) {
            ++count;
            at += needle.size();
        }
        return count;
    };
    const CliResult checked = run_cli({"check", dir});
    const std::pair<const char*, std::size_t> expected[] = {
        {"不能将“文本型”数据转换到“整数型”数据。", 2},        // e="x"、0=t
        {"不能将“整数型”数据转换到“文本型”数据。", 3},        // 枚举比较 ×2、文本字面量在左
        {"不能将“条件语句型”数据转换到“文本型”数据。", 1},
        {"不能将“条件语句型”数据转换到“逻辑型”数据。", 1},
        {"不能将“字体”数据转换到“文本型”数据。", 1}};
    if (checked.code != 1 ||
        count_of(checked.out, "ECL_10044") != 8) {
        status = fail("b104r2_enum: rc=" + std::to_string(checked.code) +
                      " n10044=" +
                      std::to_string(count_of(checked.out, "ECL_10044")) +
                      " out=" + checked.out);
    }
    for (const auto& [needle, want] : expected) {
        if (!status.ok()) break;
        const std::size_t got = count_of(checked.out, needle);
        if (got != want) {
            status = fail("b104r2_enum: n(" + std::string(needle) + ")=" +
                          std::to_string(got) + " want=" +
                          std::to_string(want) + " out=" + checked.out);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// B100 R3 Q2：`＋` 的库类型判据 = libmeta `state & 0x00400000 == 0`
// （krnln 8 类代表 + 变体类型枚举放行）。另验证枚举 + 文本走 10044
// （ECL 文案方向为“文本型→双精度”，ecxx 现有数值+文本方向存在已知
// backlog 差异，这里只要求同码 10044，不得再是 10072）。
Status test_b100r3_q2_add_library_state() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b100r3_q2: 临时目录失败");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b100r3_q2\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B100 R3 Q2 add library state\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string preamble =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n";
    const std::string tail = "    返回 (0)\n";
    const auto count_of = [](const std::string& text,
                             const std::string& needle) {
        std::size_t count = 0;
        std::size_t at = 0;
        while ((at = text.find(needle, at)) != std::string::npos) {
            ++count;
            at += needle.size();
        }
        return count;
    };
    Status status;
    // 7 个非枚举类型 → 10072；变体类型（0x00010032 枚举）成功。
    const std::string rejected =
        preamble +
        ".局部变量 w, 窗口\n"
        ".局部变量 f, 字体\n"
        ".局部变量 e, 编辑框\n"
        ".局部变量 o, 对象\n"
        ".局部变量 q, 数据源\n"
        ".局部变量 l, 列表框\n"
        ".局部变量 v, 变体型\n"
        ".局部变量 vt, 变体类型\n"
        ".局部变量 i, 整数型\n"
        "    i ＝ w ＋ 1\n"
        "    i ＝ f ＋ 1\n"
        "    i ＝ e ＋ 1\n"
        "    i ＝ o ＋ 1\n"
        "    i ＝ q ＋ 1\n"
        "    i ＝ l ＋ 1\n"
        "    i ＝ v ＋ 1\n"
        "    i ＝ vt ＋ 1\n" +
        tail;
    const std::string dir = common::path_join(directory, "q2_krnln");
    status = w13b_write_project(
        dir, {{"配置.config.json", config},
              {"代码/main.e.txt", rejected}});
    if (status.ok()) {
        const CliResult checked = run_cli({"check", dir});
        if (checked.code != 3 ||
            count_of(checked.out, "ECL_10072") != 7 ||
            count_of(checked.out, "ECL_10044") != 0) {
            status = fail("b100r3_q2: rc=" + std::to_string(checked.code) +
                          " n10072=" +
                          std::to_string(count_of(checked.out, "ECL_10072")) +
                          " out=" + checked.out);
        }
    }
    // 枚举 + 文本：ECL 10044（不是 10072）。
    if (status.ok()) {
        const std::string dir2 = common::path_join(directory, "q2_enum_text");
        status = w13b_write_project(
            dir2, {{"配置.config.json", config},
                   {"代码/main.e.txt", preamble +
                                           ".局部变量 vt, 变体类型\n"
                                           ".局部变量 i, 整数型\n"
                                           "    i ＝ vt ＋ “x”\n" +
                                           tail}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir2});
            if (checked.code != 3 ||
                count_of(checked.out, "ECL_10044") != 1 ||
                count_of(checked.out, "ECL_10072") != 0) {
                status = fail("b100r3_q2: enum+text rc=" +
                              std::to_string(checked.code) + " out=" +
                              checked.out);
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// B100 R3 Q2：非 krnln 库同一判据。eDataStructure 链表/栈/表 → 10072；
// `－` → 10044 原名（链表/表）；CnCalendar 农历日期框 → 10072；
// 天干（枚举）＋/－ 成功。
Status test_b100r3_q2_add_external_library() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b100r3_q2x: 临时目录失败");
    const auto count_of = [](const std::string& text,
                             const std::string& needle) {
        std::size_t count = 0;
        std::size_t at = 0;
        while ((at = text.find(needle, at)) != std::string::npos) {
            ++count;
            at += needle.size();
        }
        return count;
    };
    const std::string config_eds =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b100r3_q2x\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B100 R3 Q2 external add\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\", \"eDataStructure\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string header =
        ".版本 2\n"
        ".支持库 krnln\n";
    const std::string tail = "    返回 (0)\n";
    const std::string dir_eds = common::path_join(directory, "q2_eds");
    Status status = w13b_write_project(
        dir_eds,
        {{"配置.config.json", config_eds},
         {"代码/main.e.txt",
          header +
              ".支持库 eDataStructure\n"
              ".程序集 main\n"
              ".子程序 _启动子程序, 整数型\n"
              ".局部变量 a, 链表\n"
              ".局部变量 b, 栈\n"
              ".局部变量 c, 表\n"
              ".局部变量 i, 整数型\n"
              "    i ＝ a ＋ 1\n"
              "    i ＝ b ＋ 1\n"
              "    i ＝ c ＋ 1\n"
              "    i ＝ a － 1\n"
              "    i ＝ c － 1\n" +
              tail}});
    if (status.ok()) {
        const CliResult checked = run_cli({"check", dir_eds});
        if (checked.code != 3 ||
            count_of(checked.out, "ECL_10072") != 3 ||
            count_of(checked.out, "ECL_10044") != 2 ||
            checked.out.find("不能将“链表”数据转换到“双精度小数型”数据。") ==
                std::string::npos ||
            checked.out.find("不能将“表”数据转换到“双精度小数型”数据。") ==
                std::string::npos) {
            status = fail("b100r3_q2x: eds rc=" +
                          std::to_string(checked.code) + " out=" +
                          checked.out);
        }
    }
    if (status.ok()) {
        const std::string config_cncal =
            "{\n"
            "    \"程序类型\": 1,\n"
            "    \"名称\": \"b100r3_q2x\",\n"
            "    \"作者\": \"\",\n"
            "    \"描述\": \"B100 R3 Q2 external add\",\n"
            "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
            "    \"支持库\": [\"krnln\", \"CnCalendar\"],\n"
            "    \"模块\": []\n"
            "}";
        const std::string dir_cncal =
            common::path_join(directory, "q2_cncal");
        status = w13b_write_project(
            dir_cncal,
            {{"配置.config.json", config_cncal},
             {"代码/main.e.txt",
              header +
                  ".支持库 CnCalendar\n"
                  ".程序集 main\n"
                  ".子程序 _启动子程序, 整数型\n"
                  ".局部变量 v, 农历日期框\n"
                  ".局部变量 g, 天干\n"
                  ".局部变量 i, 整数型\n"
                  "    i ＝ v ＋ 1\n" + tail}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir_cncal});
            if (checked.code != 3 ||
                count_of(checked.out, "ECL_10072") != 1) {
                status = fail("b100r3_q2x: cncal rc=" +
                              std::to_string(checked.code) + " out=" +
                              checked.out);
            }
        }
        // 天干（枚举）+/- 成功。
        if (status.ok()) {
            const std::string dir2 =
                common::path_join(directory, "q2_tiangan");
            status = w13b_write_project(
                dir2,
                {{"配置.config.json", config_cncal},
                 {"代码/main.e.txt",
                  header +
                      ".支持库 CnCalendar\n"
                      ".程序集 main\n"
                      ".子程序 _启动子程序, 整数型\n"
                      ".局部变量 g, 天干\n"
                      ".局部变量 i, 整数型\n"
                      "    i ＝ g ＋ 1\n"
                      "    i ＝ g － 1\n" +
                      tail}});
            if (status.ok()) {
                const CliResult checked = run_cli({"check", dir2});
                if (checked.code != 0 ||
                    checked.out.find("ECL_10044") != std::string::npos ||
                    checked.out.find("ECL_10072") != std::string::npos) {
                    status = fail("b100r3_q2x: tiangan rc=" +
                                  std::to_string(checked.code) + " out=" +
                                  checked.out);
                }
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// B100 Q3：`&方法` 目标是 ECL 的编译根。`p ＝ &f` 后，f 方法体内的返回
// 类型/调用实参错误必须报 10044；未被取址且不可达的方法仍不检查
// （docs/reference/b100-subptr-reachability.md §0/§2）。
Status test_b100_subptr_reachability() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b100_subptr: 临时目录失败");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b100_subptr\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B100 subptr reachability\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string text_to_int =
        "不能将“文本型”数据转换到“整数型”数据。";
    const std::string head =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n";
    const std::string startup_tail =
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 p, 子程序指针\n";

    Status status;

    // 1) p ＝ &f，f 体内返回类型不符 → 10044。
    if (status.ok()) {
        const std::string dir = common::path_join(directory, "addrtarget");
        status = w13b_write_project(
            dir,
            {{"配置.config.json", config},
             {"代码/main.e.txt",
              head +
                  ".子程序 f, 整数型\n"
                  "    返回 (“abc”)\n" +
                  startup_tail +
                  "    p ＝ &f\n"
                  "    返回 (0)\n"}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir});
            if (checked.code != 1 ||
                checked.out.find("ECL_10044") == std::string::npos ||
                checked.out.find(text_to_int) == std::string::npos) {
                status = fail("b100_subptr: addrtarget rc=" +
                              std::to_string(checked.code) + " out=" +
                              checked.out);
            }
        }
    }

    // 2) p ＝ &g（g 干净），f 有错但不可达 → 不报。
    if (status.ok()) {
        const std::string dir = common::path_join(directory, "addrclean");
        status = w13b_write_project(
            dir,
            {{"配置.config.json", config},
             {"代码/main.e.txt",
              head +
                  ".子程序 f, 整数型\n"
                  "    返回 (“abc”)\n"
                  ".子程序 g, 整数型\n"
                  "    返回 (1)\n" +
                  startup_tail +
                  "    p ＝ &g\n"
                  "    返回 (0)\n"}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir});
            if (checked.code != 0 ||
                checked.out.find("ECL_10044") != std::string::npos) {
                status = fail("b100_subptr: addrclean rc=" +
                              std::to_string(checked.code) + " out=" +
                              checked.out);
            }
        }
    }

    // 3) 完全不引用 f → 不检查 f 的方法体。
    if (status.ok()) {
        const std::string dir = common::path_join(directory, "noref");
        status = w13b_write_project(
            dir,
            {{"配置.config.json", config},
             {"代码/main.e.txt",
              head +
                  ".子程序 f, 整数型\n"
                  "    返回 (“abc”)\n"
                  ".子程序 _启动子程序, 整数型\n"
                  "    返回 (0)\n"}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir});
            if (checked.code != 0 ||
                checked.out.find("ECL_10044") != std::string::npos) {
                status = fail("b100_subptr: noref rc=" +
                              std::to_string(checked.code) + " out=" +
                              checked.out);
            }
        }
    }

    // 4) p ＝ &f，f 体内调用实参类型不符 → CallChecker 同样以 & 目标为根。
    if (status.ok()) {
        const std::string dir = common::path_join(directory, "addrtarget_call");
        status = w13b_write_project(
            dir,
            {{"配置.config.json", config},
             {"代码/main.e.txt",
              head +
                  ".子程序 h, 整数型\n"
                  ".参数 a, 整数型\n"
                  ".参数 b, 整数型\n"
                  "    返回 (a ＋ b)\n"
                  ".子程序 f, 整数型\n"
                  "    返回 (h (“abc”, 1))\n" +
                  startup_tail +
                  "    p ＝ &f\n"
                  "    返回 (0)\n"}});
        if (status.ok()) {
            const CliResult checked = run_cli({"check", dir});
            if (checked.code != 1 ||
                checked.out.find("ECL_10044") == std::string::npos ||
                checked.out.find(text_to_int) == std::string::npos) {
                status = fail("b100_subptr: addrtarget_call rc=" +
                              std::to_string(checked.code) + " out=" +
                              checked.out);
            }
        }
    }

    remove_directory_tree(directory);
    return status;
}

// ---------- B100 R3 Q4：选择/多项选择 静态推断与崩溃消除 ----------
//
// 证据：docs/reference/b100r3-diag-probes.md §4。ECL 1.2.5.7 对常量
// 选择器静态折叠，只检查选中分支；非常量选择器才要求分支类型统一
//（10084）；常量索引越界是编译期 10085（“小于一…。”）。
namespace {

Status b100q4_write_project(const std::string& project,
                            const std::string& name,
                            std::string_view code) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"" + name + "\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B100 Q4 select/choose\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    return w13b_write_project(
        project, {{"配置.config.json", config},
                  {"代码/main.static.e.txt", std::string(code)}});
}

Status b100q4_prepare(const std::string& directory, const std::string& name,
                      std::string_view code, std::string& e_path) {
    const std::string project = common::path_join(directory, "proj");
    e_path = common::path_join(directory, name + ".e");
    Status status = b100q4_write_project(project, name, code);
    if (!status.ok()) return status;
    const CliResult t2e = run_cli({"t2e", project, e_path});
    if (t2e.code != 0) {
        return fail(name + ": t2e rc=" + std::to_string(t2e.code) + " " +
                    t2e.err);
    }
    return {};
}

Status b100q4_expect_check(const std::string& e_path,
                           std::string_view code_marker,
                           std::string_view message_marker,
                           const std::string& label) {
    const CliResult check = run_cli({"check", e_path});
    const std::string all = check.out + check.err;
    if (check.code == 0) return fail(label + ": check 未报错");
    if (all.find(code_marker) == std::string::npos) {
        return fail(label + ": 缺少 " + std::string(code_marker) + ": " + all);
    }
    if (!message_marker.empty() &&
        all.find(message_marker) == std::string::npos) {
        return fail(label + ": 缺少文案 " + std::string(message_marker) +
                    ": " + all);
    }
    return {};
}

Status b100q4_build_and_run(const std::string& e_path,
                            const std::string& exe_path,
                            std::string_view expected,
                            const std::string& label) {
    const CliResult built = run_cli({"exe", e_path, exe_path});
    if (built.code != 0 || !exe_build_ok(built.out)) {
        return fail(label + ": exe rc=" + std::to_string(built.code) +
                    " out=" + built.out + " err=" + built.err);
    }
    int exit_code = -1;
    std::string stdout_bytes;
    Status status = run_executable_capture(exe_path, exit_code, stdout_bytes);
    if (!status.ok()) return status;
    if (exit_code != 0 || stdout_bytes != std::string(expected)) {
        return fail(label + ": run exit=" + std::to_string(exit_code) +
                    " stdout=" + w18_escape(stdout_bytes));
    }
    return {};
}

}  // namespace

// 常量索引 1 选中整数分支：ECL 编译成功、输出 10；ecxx 此前 codegen
// 报 10084（过严）。
Status test_b100q4_choose_const_fold() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b100q4_fold: 临时目录失败");
    std::string e_path;
    Status status = b100q4_prepare(
        directory, "b100q4_fold",
        ".版本 2\n.支持库 krnln\n.程序集 main, , B100Q4\n\n"
        ".子程序 _启动子程序, 整数型\n"
        "    .局部变量 x, 整数型\n"
        "    x ＝ 多项选择 (1, 10, “a”, 20, “b”)\n"
        "    标准输出 (, 到文本 (x))\n"
        "    返回 (0)\n",
        e_path);
    if (status.ok()) {
        const CliResult check = run_cli({"check", e_path});
        if (check.code != 0) {
            status = fail("b100q4_fold: check rc=" +
                          std::to_string(check.code) + " " + check.out +
                          check.err);
        }
    }
    if (status.ok()) {
        status = b100q4_build_and_run(
            e_path, common::path_join(directory, "b100q4_fold.exe"), "10",
            "b100q4_fold");
    }
    remove_directory_tree(directory);
    return status;
}

// 常量索引 0 / -1 / 5（分支数 2）→ check 阶段 10085，文案“小于一…。”。
Status test_b100q4_choose_const_oob() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b100q4_oob: 临时目录失败");
    Status status;
    for (const char* index : {"0", "-1", "5"}) {
        const std::string name = std::string("b100q4_oob_") +
                                 (index[0] == '-' ? "neg" : index);
        std::string e_path;
        status = b100q4_prepare(
            directory, name,
            ".版本 2\n.支持库 krnln\n.程序集 main, , B100Q4\n\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 x, 整数型\n"
            "    x ＝ 多项选择 (" + std::string(index) + ", 10, 20)\n"
            "    返回 (0)\n",
            e_path);
        if (!status.ok()) break;
        status = b100q4_expect_check(
            e_path, "ECL_10085",
            "“多项选择”命令的索引值参数小于一或超出了所提供参数表范围。",
            name);
        if (!status.ok()) break;
    }
    remove_directory_tree(directory);
    return status;
}

// 非常量条件 + 分支类型不统一（整数/文本）→ check 阶段 10084。
Status test_b100q4_choose_var_mixed_10084() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b100q4_10084: 临时目录失败");
    std::string e_path;
    Status status = b100q4_prepare(
        directory, "b100q4_10084",
        ".版本 2\n.支持库 krnln\n.程序集 main, , B100Q4\n\n"
        ".子程序 _启动子程序, 整数型\n"
        "    .局部变量 b, 逻辑型\n"
        "    .局部变量 x, 整数型\n"
        "    x ＝ 选择 (b, 1, “a”)\n"
        "    返回 (0)\n",
        e_path);
    if (status.ok()) {
        status = b100q4_expect_check(
            e_path, "ECL_10084",
            "“选择”和“多项选择”命令的各备选参数数据类型必须相同或可以"
            "互相转换。",
            "b100q4_10084");
    }
    remove_directory_tree(directory);
    return status;
}

// 常量条件真假选中的分支与赋值目标不符 → 10044（选中分支口径），
// 且 exe 必须在 codegen 前拒绝（修复 `t ＝ 选择 (真, 1, 1.5)` 崩溃）。
Status test_b100q4_choose_const_selected_10044() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b100q4_sel10044: 临时目录失败");
    std::string e_path;
    Status status = b100q4_prepare(
        directory, "b100q4_sel10044",
        ".版本 2\n.支持库 krnln\n.程序集 main, , B100Q4\n\n"
        ".子程序 _启动子程序, 整数型\n"
        "    .局部变量 t, 文本型\n"
        "    t ＝ 选择 (真, 1, 1.5)\n"
        "    返回 (0)\n",
        e_path);
    if (status.ok()) {
        status = b100q4_expect_check(
            e_path, "ECL_10044",
            "不能将“整数型”数据转换到“文本型”数据。",
            "b100q4_sel10044");
    }
    if (status.ok()) {
        const std::string exe_path =
            common::path_join(directory, "b100q4_sel10044.exe");
        const CliResult built = run_cli({"exe", e_path, exe_path});
        const std::string all = built.out + built.err;
        if (built.code == 0 || all.find("10044") == std::string::npos) {
            status = fail("b100q4_sel10044: exe 未在编译期拒绝 rc=" +
                          std::to_string(built.code) + " " + all);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 常量条件真选中整数分支，数值混合分支仍编译成功且运行输出 1。
Status test_b100q4_choose_mixed_runtime() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b100q4_run: 临时目录失败");
    std::string e_path;
    Status status = b100q4_prepare(
        directory, "b100q4_run",
        ".版本 2\n.支持库 krnln\n.程序集 main, , B100Q4\n\n"
        ".子程序 _启动子程序, 整数型\n"
        "    .局部变量 x, 整数型\n"
        "    x ＝ 选择 (真, 1, 1.5)\n"
        "    标准输出 (, 到文本 (x))\n"
        "    返回 (0)\n",
        e_path);
    if (status.ok()) {
        status = b100q4_build_and_run(
            e_path, common::path_join(directory, "b100q4_run.exe"), "1",
            "b100q4_run");
    }
    remove_directory_tree(directory);
    return status;
}

// 常量索引 2 选中文本分支，赋值给整数变量 → 10044 文本型→整数型
// （ECL 与 ecxx 同码；未选中分支不参与推断）。
Status test_b100q4_multi_const_idx2_10044() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b100q4_idx2: 临时目录失败");
    std::string e_path;
    Status status = b100q4_prepare(
        directory, "b100q4_idx2",
        ".版本 2\n.支持库 krnln\n.程序集 main, , B100Q4\n\n"
        ".子程序 _启动子程序, 整数型\n"
        "    .局部变量 x, 整数型\n"
        "    x ＝ 多项选择 (2, 10, “a”, 20, “b”)\n"
        "    返回 (0)\n",
        e_path);
    if (status.ok()) {
        status = b100q4_expect_check(
            e_path, "ECL_10044",
            "不能将“文本型”数据转换到“整数型”数据。",
            "b100q4_idx2");
    }
    remove_directory_tree(directory);
    return status;
}

// 2026-11-27：自由子程序返回值作成员调用接收者（`造节点 (节点).取文本 ()`）
// 必须按 ECL 提升为隐式 self 链 `38 FE FF 00 05 3A 21 … 01 37`。官方
// IDE 实测（1.e 的 `测链` seg5）证明自由子程序与成员/模块方法一致。
namespace {
bool t2e_self_chain_contains(const std::vector<std::uint8_t>& bytes,
                             std::initializer_list<int> pattern) {
    if (pattern.size() == 0 || bytes.size() < pattern.size()) return false;
    const std::size_t last = bytes.size() - pattern.size();
    for (std::size_t start = 0; start <= last; ++start) {
        std::size_t offset = 0;
        bool match = true;
        for (const int value : pattern) {
            if (bytes[start + offset] != static_cast<std::uint8_t>(value)) {
                match = false;
                break;
            }
            ++offset;
        }
        if (match) return true;
    }
    return false;
}

Status t2e_self_chain_load_seg5(const std::string& path,
                                const std::string& method_name,
                                std::vector<std::uint8_t>* seg5) {
    container::Container parsed;
    if (auto status = parsed.parse_file(path); !status.ok()) return status;
    std::size_t index = parsed.segment_count();
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag == model::kProgramSegmentTypeTag) {
            index = i;
        }
    }
    if (index == parsed.segment_count()) {
        return fail("t2e_self_chain: 缺少程序段");
    }
    auto model = model::ProgramSegment::parse(parsed.data(index));
    if (!model.ok()) return model.status();
    for (const model::Method& method : model.value().methods) {
        if (method.name == method_name) {
            *seg5 = method.sections.data[5];
            return {};
        }
    }
    return fail("t2e_self_chain: 未找到方法 " + method_name);
}
}  // namespace

// 口径：t2e 产物 `测链` 的 seg5 与官方 1.e 黄金逐字节比较。TAG 因程序集/
// 声明顺序不同而不同（均为 4 字节 TAG 的首字节），故断言等长且所有差异都
// 只落在 TAG 低字节（后续 3 字节相同）——即“去掉 TAG 后结构完全一致”。
Status test_t2e_free_sub_self_chain() {
    const std::string root = w16_repo_root();
    if (root.empty()) return fail("t2e_self_chain: 找不到仓库根目录");
    const std::string project = common::path_join(
        root, common::path_join("tests", common::path_join(
                                         "fixtures", "t2e-self-chain")));
    const std::string project_dir = common::path_join(project, "project");
    const std::string golden_path =
        common::path_join(project, common::path_join("golden", "1.e"));
    if (!common::path_exists(common::path_join(project_dir,
                                               "配置.config.json"))) {
        return fail("t2e_self_chain: 缺少 fixture " + project_dir);
    }
    if (!common::path_exists(golden_path)) {
        return fail("t2e_self_chain: 缺少黄金 1.e: " + golden_path);
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("t2e_self_chain: 临时目录失败");
    auto cleanup = [&]() { remove_directory_tree(directory); };
    const std::string output = common::path_join(directory, "self_chain.e");
    const CliResult t2e = run_cli({"t2e", project_dir, output});
    if (t2e.code != 0) {
        cleanup();
        return fail("t2e_self_chain: t2e exit=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    std::vector<std::uint8_t> seg5;
    std::vector<std::uint8_t> golden;
    Status status = t2e_self_chain_load_seg5(output, "测链", &seg5);
    if (status.ok()) {
        status = t2e_self_chain_load_seg5(golden_path, "测链", &golden);
    }
    cleanup();
    if (!status.ok()) return status;
    if (!t2e_self_chain_contains(
            seg5, {0x38, 0xFE, 0xFF, 0x00, 0x05, 0x3A, 0x21})) {
        return fail("t2e_self_chain: seg5 缺少隐式 self 链 "
                    "38 FE FF 00 05 3A 21");
    }
    if (!t2e_self_chain_contains(seg5,
                                 {0x37, 0x01, 0x37, 0x01, 0x01})) {
        return fail("t2e_self_chain: seg5 缺少收尾结构 37 01 37 01 01");
    }
    if (seg5.size() != golden.size()) {
        return fail("t2e_self_chain: seg5 长度 " + std::to_string(seg5.size()) +
                    " != 黄金 " + std::to_string(golden.size()));
    }
    std::size_t diffs = 0;
    for (std::size_t i = 0; i < seg5.size(); ++i) {
        if (seg5[i] == golden[i]) continue;
        ++diffs;
        // 差异只能落在 4 字节 TAG 的首字节（低字节），其余 3 字节相同。
        if (i + 3 >= seg5.size() || seg5[i + 1] != golden[i + 1] ||
            seg5[i + 2] != golden[i + 2] || seg5[i + 3] != golden[i + 3]) {
            return fail("t2e_self_chain: seg5 第 " + std::to_string(i) +
                        " 字节非 TAG 差异: " +
                        std::to_string(static_cast<int>(seg5[i])) + " vs " +
                        std::to_string(static_cast<int>(golden[i])));
        }
    }
    if (diffs == 0 || diffs > 8) {
        return fail("t2e_self_chain: TAG 差异数 " + std::to_string(diffs) +
                    " 异常");
    }
    return {};
}

// 2026-11-27：用户子程序调用结果直接取数据成员（`取结果 ().文本`）必须
// 按 ECL 提升为**值上下文**隐式链 `1D 38 FE FF 00 05 3A 21 … 36 01 39 … 37`。
// 官方 IDE 重建样本 1.e 的 `测试` seg5 实测。修复前 t2e 直接写嵌套 `21`，
// ECL 编译报 10040（未定义错误）。
Status test_t2e_member_call_chain() {
    const std::string root = w16_repo_root();
    if (root.empty()) return fail("t2e_member_chain: 找不到仓库根目录");
    const std::string project = common::path_join(
        root, common::path_join("tests", common::path_join(
                                         "fixtures", "t2e-member-chain")));
    const std::string project_dir = common::path_join(project, "project");
    const std::string golden_path =
        common::path_join(project, common::path_join("golden", "1.e"));
    if (!common::path_exists(common::path_join(project_dir,
                                               "配置.config.json"))) {
        return fail("t2e_member_chain: 缺少 fixture " + project_dir);
    }
    if (!common::path_exists(golden_path)) {
        return fail("t2e_member_chain: 缺少黄金 1.e: " + golden_path);
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("t2e_member_chain: 临时目录失败");
    auto cleanup = [&]() { remove_directory_tree(directory); };
    const std::string output = common::path_join(directory, "member_chain.e");
    const CliResult t2e = run_cli({"t2e", project_dir, output});
    if (t2e.code != 0) {
        cleanup();
        return fail("t2e_member_chain: t2e exit=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    std::vector<std::uint8_t> seg5;
    std::vector<std::uint8_t> golden;
    Status status = t2e_self_chain_load_seg5(output, "测", &seg5);
    if (status.ok()) {
        status = t2e_self_chain_load_seg5(golden_path, "测试", &golden);
    }
    cleanup();
    if (!status.ok()) return status;
    if (!t2e_self_chain_contains(
            seg5, {0x1D, 0x38, 0xFE, 0xFF, 0x00, 0x05, 0x3A, 0x21})) {
        return fail("t2e_member_chain: seg5 缺少值上下文隐式链 "
                    "1D 38 FE FF 00 05 3A 21");
    }
    if (seg5.size() < 2 || seg5[seg5.size() - 2] != 0x37 ||
        seg5[seg5.size() - 1] != 0x01) {
        return fail("t2e_member_chain: seg5 结尾不是 37 01");
    }
    if (seg5.size() != golden.size()) {
        return fail("t2e_member_chain: seg5 长度 " +
                    std::to_string(seg5.size()) + " != 黄金 " +
                    std::to_string(golden.size()));
    }
    std::size_t diffs = 0;
    for (std::size_t i = 0; i < seg5.size(); ++i) {
        if (seg5[i] == golden[i]) continue;
        ++diffs;
        if (i + 3 >= seg5.size() || seg5[i + 1] != golden[i + 1] ||
            seg5[i + 2] != golden[i + 2] || seg5[i + 3] != golden[i + 3]) {
            return fail("t2e_member_chain: seg5 第 " + std::to_string(i) +
                        " 字节非 TAG 差异: " +
                        std::to_string(static_cast<int>(seg5[i])) + " vs " +
                        std::to_string(static_cast<int>(golden[i])));
        }
    }
    if (diffs == 0 || diffs > 8) {
        return fail("t2e_member_chain: TAG 差异数 " + std::to_string(diffs) +
                    " 异常");
    }
    return {};
}

// ---- T4：成员调用结果作成员基（`a.b.方法().字段`）三类接收者形态 ----
// 官方 golden 是 `dump-methods` 提取的 `测试` seg5；TAG 随程序集/声明顺序
// 不同，比较口径同上：等长 + 差异只落在 4 字节 TAG 低字节。
namespace {
// 等长 + 仅 TAG 低字节差异（diffs 为 0 也允许：完全逐字节相同亦可）。
Status t4_compare_seg5(const std::string& label,
                       const std::vector<std::uint8_t>& seg5,
                       const std::vector<std::uint8_t>& golden) {
    if (seg5.size() != golden.size()) {
        return fail(label + ": seg5 长度 " + std::to_string(seg5.size()) +
                    " != 黄金 " + std::to_string(golden.size()));
    }
    std::size_t diffs = 0;
    for (std::size_t i = 0; i < seg5.size(); ++i) {
        if (seg5[i] == golden[i]) continue;
        ++diffs;
        if (i + 3 >= seg5.size() || seg5[i + 1] != golden[i + 1] ||
            seg5[i + 2] != golden[i + 2] || seg5[i + 3] != golden[i + 3]) {
            return fail(label + ": seg5 第 " + std::to_string(i) +
                        " 字节非 TAG 差异: " +
                        std::to_string(static_cast<int>(seg5[i])) + " vs " +
                        std::to_string(static_cast<int>(golden[i])));
        }
    }
    return {};
}

Status t4_load_bytes(const std::string& path, std::vector<std::uint8_t>* out) {
    auto read = common::read_all(path);
    if (!read.ok()) return read.status();
    *out = std::move(read.value());
    return {};
}

// t2e fixture 工程 → 临时 .e → 提取 `测试` seg5 + 读 golden/seg5.bin。
Status t4_run_t2e_fixture(const std::string& label,
                          const std::string& fixture_name,
                          std::vector<std::uint8_t>* seg5,
                          std::vector<std::uint8_t>* golden) {
    const std::string root = w16_repo_root();
    if (root.empty()) return fail(label + ": 找不到仓库根目录");
    const std::string fixture = common::path_join(
        root, common::path_join("tests",
                                common::path_join("fixtures", fixture_name)));
    const std::string project_dir = common::path_join(fixture, "project");
    const std::string golden_path =
        common::path_join(fixture, common::path_join("golden", "seg5.bin"));
    if (!common::path_exists(common::path_join(project_dir,
                                               "配置.config.json"))) {
        return fail(label + ": 缺少 fixture " + project_dir);
    }
    if (!common::path_exists(golden_path)) {
        return fail(label + ": 缺少 golden/seg5.bin: " + golden_path);
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail(label + ": 临时目录失败");
    auto cleanup = [&]() { remove_directory_tree(directory); };
    const std::string output = common::path_join(directory, fixture_name + ".e");
    const CliResult t2e = run_cli({"t2e", project_dir, output});
    if (t2e.code != 0) {
        cleanup();
        return fail(label + ": t2e exit=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    Status status = t2e_self_chain_load_seg5(output, "测试", seg5);
    cleanup();
    if (!status.ok()) return status;
    return t4_load_bytes(golden_path, golden);
}

// t2e fixture（仓库相对路径）→ 指定方法 seg5；无 golden，供结构断言用。
// project 可以是 fixture 的 project/ 子目录，也可以是 strict-checks 的
// 工程根（含 配置.config.json）。
Status t2e_fixture_seg5(const std::string& label, const std::string& project,
                        const std::string& method,
                        std::vector<std::uint8_t>* seg5) {
    const std::string root = w16_repo_root();
    if (root.empty()) return fail(label + ": 找不到仓库根目录");
    const std::string project_dir = common::path_join(root, project);
    if (!common::path_exists(
            common::path_join(project_dir, "配置.config.json"))) {
        return fail(label + ": 缺少 fixture " + project_dir);
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail(label + ": 临时目录失败");
    const std::string output = common::path_join(directory, label + ".e");
    const CliResult t2e = run_cli({"t2e", project_dir, output});
    Status status;
    if (t2e.code != 0) {
        status = fail(label + ": t2e exit=" + std::to_string(t2e.code) +
                      " err=" + t2e.err);
    } else {
        status = t2e_self_chain_load_seg5(output, method, seg5);
    }
    remove_directory_tree(directory);
    return status;
}

// 找 pattern 首次出现的位置；找不到返回 npos。
std::size_t t2e_find_pattern(const std::vector<std::uint8_t>& bytes,
                             std::initializer_list<int> pattern) {
    if (pattern.size() == 0 || bytes.size() < pattern.size()) {
        return std::string::npos;
    }
    const std::size_t last = bytes.size() - pattern.size();
    for (std::size_t start = 0; start <= last; ++start) {
        std::size_t offset = 0;
        bool match = true;
        for (const int value : pattern) {
            if (bytes[start + offset] != static_cast<std::uint8_t>(value)) {
                match = false;
                break;
            }
            ++offset;
        }
        if (match) return start;
    }
    return std::string::npos;
}
}  // namespace

// `a.b.方法1 ().文本`：修复前 ECL 报 10040（关键回归）。官方 `测试` seg5：
// `1D 38 FEFF0005 3A 21 <方法1> …  38 <a> 39 <b> … 37 01 39 <文本> … 37 01`
Status test_t4_member_call_chain() {
    std::vector<std::uint8_t> seg5;
    std::vector<std::uint8_t> golden;
    Status status =
        t4_run_t2e_fixture("t4_member_call_chain", "t4-member-call-chain",
                           &seg5, &golden);
    if (!status.ok()) return status;
    if (!t2e_self_chain_contains(
            seg5, {0x1D, 0x38, 0xFE, 0xFF, 0x00, 0x05, 0x3A, 0x21})) {
        return fail("t4_member_call_chain: seg5 缺少值上下文隐式链 "
                    "1D 38 FE FF 00 05 3A 21");
    }
    return t4_compare_seg5("t4_member_call_chain", seg5, golden);
}

// `a.b [3].方法1 ().文本`：接收者是成员 + 常量下标链。
Status test_t4_member_index_chain() {
    std::vector<std::uint8_t> seg5;
    std::vector<std::uint8_t> golden;
    Status status =
        t4_run_t2e_fixture("t4_member_index_chain", "t4-member-index-chain",
                           &seg5, &golden);
    if (!status.ok()) return status;
    if (!t2e_self_chain_contains(
            seg5, {0x1D, 0x38, 0xFE, 0xFF, 0x00, 0x05, 0x3A, 0x21})) {
        return fail("t4_member_index_chain: seg5 缺少值上下文隐式链");
    }
    if (!t2e_self_chain_contains(seg5, {0x3A, 0x3B, 0x03, 0x00, 0x00, 0x00})) {
        return fail("t4_member_index_chain: seg5 缺少常量下标 3A 3B 3");
    }
    return t4_compare_seg5("t4_member_index_chain", seg5, golden);
}

// `a.b [3 － 子程序2 ()].方法1 ().文本`：接收者下标是二元运算 + 嵌套调用。
Status test_t4_member_indexexpr_chain() {
    std::vector<std::uint8_t> seg5;
    std::vector<std::uint8_t> golden;
    Status status = t4_run_t2e_fixture("t4_member_indexexpr_chain",
                                       "t4-member-indexexpr-chain", &seg5,
                                       &golden);
    if (!status.ok()) return status;
    if (!t2e_self_chain_contains(
            seg5, {0x1D, 0x38, 0xFE, 0xFF, 0x00, 0x05, 0x3A, 0x21})) {
        return fail("t4_member_indexexpr_chain: seg5 缺少值上下文隐式链");
    }
    return t4_compare_seg5("t4_member_indexexpr_chain", seg5, golden);
}

// 最新官方样本 golden/1.e：emit-e 必须逐字节 identical；
// e2t → t2e 后的 `测试` seg5 与 golden 同构（TAG 低字节以外相同）。
Status test_t4_official_latest_roundtrip() {
    const std::string root = w16_repo_root();
    if (root.empty()) return fail("t4_official_latest: 找不到仓库根目录");
    const std::string fixture = common::path_join(
        root, common::path_join(
                  "tests",
                  common::path_join("fixtures",
                                    "t4-member-indexexpr-chain")));
    const std::string official =
        common::path_join(fixture, common::path_join("golden", "1.e"));
    const std::string golden_seg5 =
        common::path_join(fixture, common::path_join("golden", "seg5.bin"));
    if (!common::path_exists(official)) {
        return fail("t4_official_latest: 缺少 golden/1.e: " + official);
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("t4_official_latest: 临时目录失败");
    auto cleanup = [&]() { remove_directory_tree(directory); };
    // 1) emit-e 回环逐字节一致。
    const std::string emitted = common::path_join(directory, "emit.e");
    {
        const CliResult emit = run_cli({"emit-e", official, emitted});
        if (emit.code != 0) {
            cleanup();
            return fail("t4_official_latest: emit-e exit=" +
                        std::to_string(emit.code) + " err=" + emit.err);
        }
        auto before = common::read_all(official);
        auto after = common::read_all(emitted);
        if (!before.ok()) {
            cleanup();
            return before.status();
        }
        if (!after.ok()) {
            cleanup();
            return after.status();
        }
        if (before.value() != after.value()) {
            cleanup();
            return fail("t4_official_latest: emit-e 不是逐字节回环");
        }
    }
    // 2) e2t → t2e → seg5 与 golden 同构。
    const std::string txt_dir = common::path_join(directory, "txt");
    {
        const CliResult e2t = run_cli({"e2t", official, txt_dir});
        if (e2t.code != 0) {
            cleanup();
            return fail("t4_official_latest: e2t exit=" +
                        std::to_string(e2t.code) + " err=" + e2t.err);
        }
    }
    const std::string rebuilt = common::path_join(directory, "rebuilt.e");
    {
        const CliResult t2e = run_cli({"t2e", txt_dir, rebuilt});
        if (t2e.code != 0) {
            cleanup();
            return fail("t4_official_latest: t2e exit=" +
                        std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    std::vector<std::uint8_t> seg5;
    std::vector<std::uint8_t> golden;
    Status status = t2e_self_chain_load_seg5(rebuilt, "测试", &seg5);
    cleanup();
    if (!status.ok()) return status;
    status = t4_load_bytes(golden_seg5, &golden);
    if (!status.ok()) return status;
    return t4_compare_seg5("t4_official_latest", seg5, golden);
}

// 带显式接收者的调用再作接收者（`o.返回自身 ().取文本 ()`）：edge.e 官方
// 字节实测（docs/reference/t2e-free-sub-chain.md 追加 5）内层同样提升，
// 占位链基为**裸 38**（不是 1D），接收者留在实参首位且无 36，外层无 36。
Status test_t4_receiver_call_chain() {
    std::vector<std::uint8_t> seg5;
    Status status =
        t2e_fixture_seg5("t4_receiver_call_chain",
                         "tests/fixtures/t4-receiver-call-chain/project",
                         "测试", &seg5);
    if (!status.ok()) return status;
    const std::size_t at =
        t2e_find_pattern(seg5, {0x38, 0xFE, 0xFF, 0x00, 0x05, 0x3A, 0x21});
    if (at == std::string::npos) {
        return fail("t4_receiver_call_chain: seg5 缺少裸 38 隐式链 "
                    "38 FE FF 00 05 3A 21");
    }
    // 外层调用无 36：占位链基前一个字节不是 36（21 头 10 个零字节收尾）。
    if (at == 0 || seg5[at - 1] == 0x36) {
        return fail("t4_receiver_call_chain: 外层调用不应写 36");
    }
    // 21 头 17B（21+4 TAG+2 lib+10 零）后接收者紧邻：38 <o> 37 01。
    const std::size_t receiver = at + 6 + 17;
    if (receiver + 5 >= seg5.size()) {
        return fail("t4_receiver_call_chain: seg5 过早结束");
    }
    if (seg5[receiver] != 0x38 || seg5[receiver + 5] != 0x37) {
        return fail("t4_receiver_call_chain: 接收者不是裸链接收者（缺 38/37）");
    }
    if (!t2e_self_chain_contains(seg5, {0x01, 0x37, 0x01, 0x01})) {
        return fail("t4_receiver_call_chain: seg5 缺少收尾 01 37 01 01");
    }
    return {};
}

// “块体以嵌套块结尾补空语句”只对**循环块**不成立：官方 zyJson2.6.e
// `取所有值W` 的 `.如果真` 体内以 `.计次循环尾 ()` 结尾，seg5 无 19B 空语句
// （docs/reference/t2e-free-sub-chain.md 追加 6）。条件块结尾的补空见
// test_t2e_block_tail_condition_empty。
Status test_t2e_no_trailing_empty() {
    std::vector<std::uint8_t> seg5;
    Status status =
        t2e_fixture_seg5("t2e_no_trailing_empty",
                         "tests/fixtures/strict-checks/no-trailing-empty",
                         "测试", &seg5);
    if (!status.ok()) return status;
    if (seg5.empty()) return fail("t2e_no_trailing_empty: seg5 为空");
    if (t2e_find_pattern(seg5, {0x6A, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF}) !=
        std::string::npos) {
        return fail("t2e_no_trailing_empty: 嵌套块结尾后多出 19B 空语句");
    }
    if (!t2e_self_chain_contains(seg5, {0x55, 0x71}) ||
        !t2e_self_chain_contains(seg5, {0x52, 0x73})) {
        return fail("t2e_no_trailing_empty: 缺少循环尾/如果真关闭字节");
    }
    return {};
}

// 2026-12-03 B104：IDE 流程线收尾锚点。t2e（FromTxt）在“块体最后一条语句
// 是条件块（.如果/.如果真/.判断）”时必须补一条 19B 空语句；循环块结尾不补；
// FromE（emit-e）必须逐字节保真（不得补）。
// 证据：docs/reference/t2e-ide-flowlines-5e.md §3/§6.1（5.e 与 7 个 IDE 样本
// 426 处、0 反例；zyJson2.6.e 循环尾反例）。
Status test_t2e_block_tail_condition_empty() {
    const std::string project =
        "tests/fixtures/strict-checks/block-tail-if-empty";
    // 内层 `.如果真结束`(52 73) → 19B Empty → 外层 `.如果真结束`(52 73)。
    std::vector<std::uint8_t> if_tail;
    if (Status status = t2e_fixture_seg5(
            "t2e_block_tail_if", project, "条件尾", &if_tail);
        !status.ok()) {
        return status;
    }
    if (t2e_find_pattern(if_tail, {0x52, 0x73, 0x6A, 0x00, 0x00, 0x00, 0x00,
                                   0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00,
                                   0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x01,
                                   0x52, 0x73}) == std::string::npos) {
        return fail("t2e_block_tail_if: 条件块结尾未补 19B 空语句");
    }
    // `.判断结束`(54 74) → 19B Empty → 外层 `.如果真结束`(52 73)。
    std::vector<std::uint8_t> judge_tail;
    if (Status status = t2e_fixture_seg5(
            "t2e_block_tail_judge", project, "判断尾", &judge_tail);
        !status.ok()) {
        return status;
    }
    if (t2e_find_pattern(judge_tail, {0x54, 0x74, 0x6A, 0x00, 0x00, 0x00, 0x00,
                                      0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00,
                                      0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                                      0x36, 0x01, 0x52, 0x73}) ==
        std::string::npos) {
        return fail("t2e_block_tail_judge: 判断块结尾未补 19B 空语句");
    }
    // `.计次循环尾`(55 71) 结尾不补（官方反例）。
    std::vector<std::uint8_t> loop_tail;
    if (Status status = t2e_fixture_seg5(
            "t2e_block_tail_loop", project, "循环尾", &loop_tail);
        !status.ok()) {
        return status;
    }
    if (t2e_find_pattern(loop_tail, {0x55, 0x71}) == std::string::npos) {
        return fail("t2e_block_tail_loop: 缺少循环尾字节");
    }
    if (t2e_find_pattern(loop_tail, {0x6A, 0x00, 0x00, 0x00, 0x00, 0xFF,
                                     0xFF}) != std::string::npos) {
        return fail("t2e_block_tail_loop: 循环块结尾不应补 19B 空语句");
    }

    // FromE（emit-e）不得改写：t2e 产物经 emit-e 回环必须逐字节相同。
    const std::string root = w16_repo_root();
    if (root.empty()) return fail("t2e_block_tail_emit: 找不到仓库根目录");
    const std::string project_dir = common::path_join(root, project);
    if (!common::path_exists(
            common::path_join(project_dir, "配置.config.json"))) {
        return fail("t2e_block_tail_emit: 缺少 fixture " + project_dir);
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("t2e_block_tail_emit: 临时目录失败");
    auto cleanup = [&]() { remove_directory_tree(directory); };
    const std::string e_path = common::path_join(directory, "tail.e");
    const std::string rt_path = common::path_join(directory, "tail_rt.e");
    const CliResult t2e = run_cli({"t2e", project_dir, e_path});
    if (t2e.code != 0) {
        cleanup();
        return fail("t2e_block_tail_emit: t2e exit=" +
                    std::to_string(t2e.code) + " err=" + t2e.err);
    }
    const CliResult emit = run_cli({"emit-e", e_path, rt_path});
    if (emit.code != 0) {
        cleanup();
        return fail("t2e_block_tail_emit: emit-e exit=" +
                    std::to_string(emit.code) + " err=" + emit.err);
    }
    std::vector<std::uint8_t> original;
    std::vector<std::uint8_t> roundtrip;
    Status load = t4_load_bytes(e_path, &original);
    if (load.ok()) load = t4_load_bytes(rt_path, &roundtrip);
    cleanup();
    if (!load.ok()) return load;
    if (original != roundtrip) {
        return fail("t2e_block_tail_emit: FromE 回环被改写（不应补空语句）");
    }
    return {};
}

// B119：核心位运算符（位取反/位与/位或/位异或，tag 48–51）的**调用形态**
// 操作数检查。ECL 1.2.5.7 实测（tmp/b119 矩阵，209 例）：每个操作数须可
// 转换为“整数型”；数值族与通用型（含数组）、枚举库类型、类实例接受，
// 逻辑/日期/文本/字节集/子程序指针/语句型/变体型/结构/非枚举库类型与
// 具体类型数组（含字面量数组）报 10044。多非法操作数只报最右一条。
Status test_b119_bit_operator_call_operand_10044() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b119 bit: cannot create temp directory");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b119bit\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B119 bit operator call operand\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    // 5 条 10044：文本/逻辑/变体型/最右逻辑（位与(t,b) 只报 b）/整数数组。
    // 位异或(i,g) 与 位与(ga,1)（通用型数组）放行。
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 t, 文本型\n"
        ".局部变量 b, 逻辑型\n"
        ".局部变量 v, 变体型\n"
        ".局部变量 i, 整数型\n"
        ".局部变量 g, 通用型\n"
        ".局部变量 ga, 通用型, , \"3\"\n"
        ".局部变量 ia, 整数型, , \"3\"\n"
        ".局部变量 r, 整数型\n"
        "    r ＝ 位取反 (t)\n"
        "    r ＝ 位与 (b, 1)\n"
        "    r ＝ 位或 (1, v)\n"
        "    r ＝ 位与 (t, b)\n"
        "    r ＝ 位取反 (ia)\n"
        "    r ＝ 位异或 (i, g)\n"
        "    r ＝ 位与 (ga, 1)\n"
        "    返回 (0)\n";
    auto cleanup = [&] { remove_directory_tree(directory); };
    if (auto status =
            w19_write_file(common::path_join(directory, "配置.config.json"),
                           config);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(
                directory,
                common::path_join("代码", "main.static.e.txt")),
            code);
        !status.ok()) {
        cleanup();
        return status;
    }
    const auto cli = run_cli({"check", directory});
    if (cli.code != 3) {
        cleanup();
        return fail("b119 bit: check exit=" + std::to_string(cli.code) +
                    " out=" + cli.out);
    }
    std::size_t mismatches = 0;
    for (std::size_t pos = cli.out.find("ECL_10044"); pos != std::string::npos;
         pos = cli.out.find("ECL_10044", pos + 1)) {
        ++mismatches;
    }
    if (mismatches != 5) {
        cleanup();
        return fail("b119 bit: ECL_10044 count=" +
                    std::to_string(mismatches) + " out=" + cli.out);
    }
    if (cli.out.find("不能将“文本型”数据转换到“整数型”数据。") ==
            std::string::npos ||
        cli.out.find("不能将“逻辑型”数据转换到“整数型”数据。") ==
            std::string::npos ||
        cli.out.find("不能将“变体型”数据转换到“整数型”数据。") ==
            std::string::npos ||
        cli.out.find("不能将“整数型 数组”数据转换到“整数型”数据。") ==
            std::string::npos) {
        cleanup();
        return fail("b119 bit: message mismatch out=" + cli.out);
    }
    // exe 同码 rc=3 且不产生产物（绑定阶段硬错误）。
    const std::string exe_dir = unique_w16a_directory();
    if (exe_dir.empty()) {
        cleanup();
        return fail("b119 bit: cannot create exe temp directory");
    }
    const std::string out = common::path_join(exe_dir, "out.exe");
    const auto exe = run_cli({"exe", directory, out});
    const bool produced = common::path_exists(out);
    remove_directory_tree(exe_dir);
    cleanup();
    if (exe.code != 3 || produced) {
        return fail("b119 bit: exe rc=" + std::to_string(exe.code) +
                    " produced=" + (produced ? "yes" : "no") +
                    " out=" + exe.out);
    }
    return {};
}

// B119：类实例（0x49）作为位运算符操作数 ECL 接受（`位与(类实例,1)` 编译
// 成功，tmp/b119 x_band49_class_a），ecxx 不得误报 10044。
Status test_b119_bit_operator_class_operand_ok() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b119 class: cannot create temp directory");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b119cls\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B119 bit operator class operand\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 c, 类_T\n"
        ".局部变量 r, 整数型\n"
        "    r ＝ 位与 (c, 1)\n"
        "    r ＝ 位取反 (c)\n"
        "    返回 (0)\n";
    const std::string klass =
        ".版本 2\n"
        ".程序集 类_T, , 类\n"
        ".子程序 _初始化, , , , 0\n"
        "返回 ()\n";
    auto cleanup = [&] { remove_directory_tree(directory); };
    if (auto status =
            w19_write_file(common::path_join(directory, "配置.config.json"),
                           config);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(
                directory,
                common::path_join("代码", "main.static.e.txt")),
            code);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(directory, common::path_join("代码", "类.e.txt")),
            klass);
        !status.ok()) {
        cleanup();
        return status;
    }
    const auto cli = run_cli({"check", directory});
    cleanup();
    if (cli.code != 0) {
        return fail("b119 class: check exit=" + std::to_string(cli.code) +
                    " out=" + cli.out);
    }
    if (cli.out.find("ECL_10044") != std::string::npos) {
        return fail("b119 class: unexpected ECL_10044 out=" + cli.out);
    }
    return {};
}

// B120：算术/比较/逻辑核心运算符**调用形态**的操作数检查。ECL 1.2.5.7
// 实测（tmp/b120 矩阵，756 例）：
//   - 算术（相乘/相除/整除/求余数/相减/负）操作数须可转“双精度小数型”；
//     接受集与 B119 位运算一致（数值族/通用型含数组/枚举库类型/类实例）。
//   - 逻辑（并且/或者/取反）操作数须可转“逻辑型”（逻辑型/通用型接受）。
//   - 比较（等于/不等于/小于/…/近似等于）复用 Binary 规则：同种复合类型
//     → 10080，其余不同普通类型 → 10044。
Status test_b120_operator_call_operands_10044() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b120 call ops: cannot create temp directory");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b120callops\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B120 operator call-form operands\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 t, 文本型\n"
        ".局部变量 b, 逻辑型\n"
        ".局部变量 v, 变体型\n"
        ".局部变量 i, 整数型\n"
        ".局部变量 d, 双精度小数型\n"
        ".局部变量 bl, 逻辑型\n"
        ".局部变量 p, 盒\n"
        "    d ＝ 相乘 (t, 1)\n"
        "    d ＝ 相减 (1, b)\n"
        "    d ＝ 相除 (v, 1)\n"
        "    d ＝ 负 (t)\n"
        "    bl ＝ 并且 (t, t)\n"
        "    bl ＝ 或者 (i, i)\n"
        "    bl ＝ 取反 (i)\n"
        "    bl ＝ 等于 (v, v)\n"
        "    bl ＝ 小于 (p, p)\n"
        "    返回 (0)\n";
    const std::string box =
        ".版本 2\n"
        ".数据类型 盒\n"
        ".成员 m, 整数型\n";
    auto cleanup = [&] { remove_directory_tree(directory); };
    if (auto status =
            w19_write_file(common::path_join(directory, "配置.config.json"),
                           config);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(
                directory,
                common::path_join("代码", "main.static.e.txt")),
            code);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(directory,
                              common::path_join("代码", "自定义类型.e.txt")),
            box);
        !status.ok()) {
        cleanup();
        return status;
    }
    const auto cli = run_cli({"check", directory});
    // 同一工程 t2e 成 .e 后再 check：`.e` 路径会经 parse_e 把运算符调用折成
    // Binary/Unary，必须与文本路径同码同文案（尤其是 `并且/或者` 的 Binary
    // 分支，避免 `.e` 直接编译漏报）。
    const std::string e_path = common::path_join(directory, "roundtrip.e");
    const auto t2e = run_cli({"t2e", directory, e_path});
    CliResult e_checked;
    if (t2e.code == 0 && common::path_exists(e_path)) {
        e_checked = run_cli({"check", e_path});
    }
    cleanup();
    if (cli.code != 3) {
        return fail("b120 call ops: check exit=" + std::to_string(cli.code) +
                    " out=" + cli.out);
    }
    const auto count_of = [](const std::string& text,
                             const std::string& needle) {
        std::size_t count = 0;
        std::size_t at = 0;
        while ((at = text.find(needle, at)) != std::string::npos) {
            ++count;
            at += needle.size();
        }
        return count;
    };
    if (count_of(cli.out, "ECL_10044") != 7 ||
        count_of(cli.out, "ECL_10080") != 2) {
        return fail("b120 call ops: n10044=" +
                    std::to_string(count_of(cli.out, "ECL_10044")) +
                    " n10080=" +
                    std::to_string(count_of(cli.out, "ECL_10080")) +
                    " out=" + cli.out);
    }
    const bool messages_ok =
        cli.out.find("不能将“文本型”数据转换到“双精度小数型”数据。") !=
            std::string::npos &&
        cli.out.find("不能将“逻辑型”数据转换到“双精度小数型”数据。") !=
            std::string::npos &&
        cli.out.find("不能将“变体型”数据转换到“双精度小数型”数据。") !=
            std::string::npos &&
        cli.out.find("不能将“文本型”数据转换到“逻辑型”数据。") !=
            std::string::npos &&
        cli.out.find("不能将“整数型”数据转换到“逻辑型”数据。") !=
            std::string::npos &&
        cli.out.find("复合类型数据之间不能进行比较。") != std::string::npos;
    if (!messages_ok) {
        return fail("b120 call ops: message mismatch out=" + cli.out);
    }
    // `负` 误报文案修正：不得再出现“→ 整数型”。
    if (cli.out.find("数据转换到“整数型”数据") != std::string::npos) {
        return fail("b120 call ops: unexpected integer target out=" +
                    cli.out);
    }
    // `.e` 直接编译路径必须与文本路径一致。
    if (t2e.code != 0 || e_checked.code != 3 ||
        count_of(e_checked.out, "ECL_10044") != 7 ||
        count_of(e_checked.out, "ECL_10080") != 2 ||
        e_checked.out.find("不能将“文本型”数据转换到“双精度小数型”数据。") ==
            std::string::npos ||
        e_checked.out.find("不能将“整数型”数据转换到“逻辑型”数据。") ==
            std::string::npos ||
        e_checked.out.find("复合类型数据之间不能进行比较。") ==
            std::string::npos) {
        return fail("b120 call ops: .e path t2e=" +
                    std::to_string(t2e.code) + " check=" +
                    std::to_string(e_checked.code) + " out=" +
                    e_checked.out);
    }
    return {};
}

// B120：调用形态操作数的**接受方向**不得误拒。ECL 实测接受：算术的通用型
// 数组/枚举库类型，逻辑的通用型与逻辑字面量、`或者(X, 真)` 常量折叠，
// 比较的同类型整数。ecxx 不得报 10044。
Status test_b120_operator_call_accept_ok() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b120 accept: cannot create temp directory");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b120accept\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B120 operator call-form accept\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 g, 通用型\n"
        ".局部变量 ga, 通用型, , \"3\"\n"
        ".局部变量 e, 变体类型\n"
        ".局部变量 b, 逻辑型\n"
        ".局部变量 i, 整数型\n"
        ".局部变量 r, 双精度小数型\n"
        "    r ＝ 相乘 (ga, 1)\n"
        "    r ＝ 相乘 (e, 1)\n"
        "    b ＝ 并且 (g, 真)\n"
        "    b ＝ 取反 (真)\n"
        "    b ＝ 等于 (i, i)\n"
        "    b ＝ 或者 (i, 真)\n"
        "    返回 (0)\n";
    auto cleanup = [&] { remove_directory_tree(directory); };
    if (auto status =
            w19_write_file(common::path_join(directory, "配置.config.json"),
                           config);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(
                directory,
                common::path_join("代码", "main.static.e.txt")),
            code);
        !status.ok()) {
        cleanup();
        return status;
    }
    const auto cli = run_cli({"check", directory});
    cleanup();
    if (cli.code != 0) {
        return fail("b120 accept: check exit=" + std::to_string(cli.code) +
                    " out=" + cli.out);
    }
    if (cli.out.find("ECL_10044") != std::string::npos) {
        return fail("b120 accept: unexpected ECL_10044 out=" + cli.out);
    }
    return {};
}

}  // namespace detail
}  // namespace ecxx::cli
