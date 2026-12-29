// ecxx — test_new.cpp：`ecxx new` 文本工程脚手架（B102）
#include "cli/tests/self_test_common.h"

#include "common/json.h"
#include "libmeta/reader.h"
#include "text/resource_manifest.h"

#include <filesystem>

namespace ecxx::cli {
namespace detail {
namespace {

Status write_text_file(const std::string& path, std::string_view text) {
    const auto bytes = std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    const Status status = common::write_all(path, bytes);
    if (!status.ok()) {
        return fail("写入 " + path + " 失败: " + status.to_string());
    }
    return {};
}

Status read_text_file(const std::string& path, std::string& text) {
    auto bytes = common::read_all(path);
    if (!bytes.ok()) {
        return fail("读取 " + path + " 失败: " + bytes.status().to_string());
    }
    text.assign(reinterpret_cast<const char*>(bytes.value().data()),
                bytes.value().size());
    return {};
}

Status make_directory(const std::string& path) {
    auto wide = common::utf8_to_wide(path);
    if (!wide.ok()) return fail("目录路径不是合法 UTF-8: " + path);
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::path(wide.value()),
                                        error);
    if (error) {
        return fail("创建目录 " + path + " 失败: " + error.message());
    }
    return {};
}

bool contains(std::string_view text, std::string_view needle) {
    return text.find(needle) != std::string_view::npos;
}

// 新建一个干净的临时工程目录（同名目录先删除）。
std::string fresh_project(const char* name) {
    const std::string directory =
        common::path_join(temp_directory(), name);
    remove_directory_tree(directory);
    return directory;
}

Status run_new_checked(const std::string& directory, const char* type,
                       CliResult& result) {
    result = run_cli({"new", directory, "--type", type});
    if (result.code != 0) {
        return fail(std::string("new --type ") + type + " rc=" +
                    std::to_string(result.code) + " err=" + result.err);
    }
    return {};
}

Status run_check_ok(const std::string& directory, std::string_view label) {
    const CliResult check = run_cli({"check", directory});
    if (check.code != 0) {
        return fail(std::string(label) + " check rc=" +
                    std::to_string(check.code) + " err=" + check.err);
    }
    if (!contains(check.out, "errors=0") || !contains(check.out, "warnings=0")) {
        return fail(std::string(label) + " check 非零诊断: " + check.out);
    }
    return {};
}

Status read_config_program_type(const std::string& directory, int& type) {
    std::string text;
    if (auto status =
            read_text_file(common::path_join(directory, "配置.config.json"),
                           text);
        !status.ok()) {
        return status;
    }
    auto parsed = common::json::parse(text);
    if (!parsed.ok()) {
        return fail("配置.config.json 解析失败: " +
                    parsed.status().to_string());
    }
    const common::json::Value* value =
        parsed.value().find("程序类型");
    if (value == nullptr || !value->is_number()) {
        return fail("配置.config.json 缺少整数字段 程序类型");
    }
    type = static_cast<int>(value->as_int64());
    return {};
}

Status require_file(const std::string& path) {
    if (!common::path_exists(path)) return fail("缺少文件: " + path);
    return {};
}

// 四种类型：new 后 check rc=0，配置/模板形态正确，README 可读。
Status test_b102_new_console() {
    const std::string directory = fresh_project("b102_new_console");
    CliResult result;
    if (auto status = run_new_checked(directory, "console", result);
        !status.ok()) {
        return status;
    }
    if (!contains(result.out, "new: type=console") ||
        !contains(result.out, "doc=yes")) {
        return fail("new 成功输出缺字段: " + result.out);
    }
    if (!contains(result.out, "README.md") ||
        !contains(result.out, "ecxx test ") ||
        !contains(result.out, "lib-info") ||
        !contains(result.out, "发布用 ecxx exe") ||
        contains(result.out, "调试编译加 --debug-build")) {
        return fail("new 下一步提示缺 README/test/lib-info/发布: " +
                    result.out);
    }
    int type = -1;
    if (auto status = read_config_program_type(directory, type); !status.ok()) {
        return status;
    }
    if (type != 1) return fail("console 程序类型应为 1，实际 " +
                               std::to_string(type));
    if (auto status = require_file(common::path_join(
            common::path_join(directory, "代码"), "main.static.e.txt"));
        !status.ok()) {
        return status;
    }
    // 所有类型都生成真实文本资源示例：文件 + 清单条目 + `.常量` 声明。
    const std::string resource_path =
        common::path_join(directory, "资源/说明.txt");
    if (auto status = require_file(resource_path); !status.ok()) {
        return status;
    }
    auto resource_bytes = common::read_all(resource_path);
    if (!resource_bytes.ok()) {
        return fail("读取 资源/说明.txt 失败: " +
                    resource_bytes.status().to_string());
    }
    const std::string expected_size =
        std::to_string(resource_bytes.value().size());
    const std::string expected_sha =
        text::lowercase_hex(common::sha256_upper_hex(resource_bytes.value()));
    std::string constants_text;
    if (auto status = read_text_file(common::path_join(directory, "常量.e.txt"),
                                     constants_text);
        !status.ok()) {
        return status;
    }
    if (!contains(constants_text,
                  ".常量 说明, \"<文本长度: " + expected_size + ">\"")) {
        return fail("常量.e.txt 缺少资源常量 说明: " + constants_text);
    }
    std::string manifest_text;
    if (auto status = read_text_file(
            common::path_join(directory, "资源/资源.desc.json"),
            manifest_text);
        !status.ok()) {
        return status;
    }
    for (const std::string& needle :
         {std::string("\"说明\":"),
          std::string("\"file\": \"资源/说明.txt\""),
          std::string("\"kind\": \"text\""),
          std::string("\"type\": \"text/plain\""),
          std::string("\"size\": ") + expected_size,
          std::string("\"sha256\": \"") + expected_sha + "\"",
          std::string("\"encoding\": \"utf-8\""),
          std::string("\"public\": false"),
          std::string("\"remark\": \"脚手架示例资源\"")}) {
        if (!contains(manifest_text, needle)) {
            return fail("资源.desc.json 缺少条目字段: " + needle);
        }
    }
    std::string readme;
    if (auto status = read_text_file(common::path_join(directory, "README.md"),
                                     readme);
        !status.ok()) {
        return status;
    }
    for (const std::string_view needle :
         {"## 目录", "main.static.e.txt", "常量.e.txt", "资源/说明.txt",
          "## 文件作用", "ecxx check .", "_临时子程序", "--debug-build"}) {
        if (!contains(readme, needle)) {
            return fail("README 缺少内容: " + std::string(needle));
        }
    }
    // README 的资源示例必须与真实清单逐字一致（不得留占位 sha256）。
    if (!contains(readme, "\"sha256\": \"" + expected_sha + "\"")) {
        return fail("README 资源示例 sha256 与 资源.desc.json 不一致");
    }
    if (contains(readme, "<64 位小写 hex>")) {
        return fail("README 资源示例仍含 sha256 占位符");
    }
    if (auto status = run_check_ok(directory, "console"); !status.ok()) {
        return status;
    }
    remove_directory_tree(directory);
    return {};
}

Status test_b102_new_window() {
    const std::string directory = fresh_project("b102_new_window");
    CliResult result;
    if (auto status = run_new_checked(directory, "window", result);
        !status.ok()) {
        return status;
    }
    int type = -1;
    if (auto status = read_config_program_type(directory, type); !status.ok()) {
        return status;
    }
    if (type != 0) return fail("window 程序类型应为 0，实际 " +
                               std::to_string(type));
    for (const std::string& relative :
         {std::string("窗口/_启动窗口.form.json"),
          std::string("代码/窗口程序集_启动窗口.form.e.txt"),
          std::string("常量.e.txt"), std::string("资源/说明.txt")}) {
        if (auto status = require_file(common::path_join(
                directory, relative));
            !status.ok()) {
            return status;
        }
    }
    // 入口二选一（用户 2026-12-04）：脚手架只保留 `_启动窗口` 自动启动，
    // 不再生成 `_启动子程序`。窗口名/绑定程序集/事件必须一致。
    std::string form_json;
    if (auto status = read_text_file(
            common::path_join(directory, "窗口/_启动窗口.form.json"),
            form_json);
        !status.ok()) {
        return status;
    }
    for (const std::string_view needle :
         {"\"名称\": \"_启动窗口\"",
          "\"绑定程序集\": \"窗口程序集_启动窗口\"",
          "\"创建完毕\": \"_启动窗口_创建完毕\"",
          "\"被单击\": \"_按钮1_被单击\""}) {
        if (!contains(form_json, needle)) {
            return fail("window form JSON 缺少: " + std::string(needle));
        }
    }
    std::string main_source;
    if (auto status = read_text_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            main_source);
        !status.ok()) {
        return status;
    }
    if (contains(main_source, "_启动子程序") ||
        !contains(main_source, "主程序初始化")) {
        return fail("window main 应只保留非入口辅助子程序: " + main_source);
    }
    std::string assembly_source;
    if (auto status = read_text_file(
            common::path_join(common::path_join(directory, "代码"),
                              "窗口程序集_启动窗口.form.e.txt"),
            assembly_source);
        !status.ok()) {
        return status;
    }
    for (const std::string_view needle :
         {".程序集 窗口程序集_启动窗口",
          ".子程序 _启动窗口_创建完毕",
          "信息框 (“按钮被单击”, 0, , _启动窗口)"}) {
        if (!contains(assembly_source, needle)) {
            return fail("window 程序集缺少: " + std::string(needle));
        }
    }
    std::string readme;
    if (auto status = read_text_file(common::path_join(directory, "README.md"),
                                     readme);
        !status.ok()) {
        return status;
    }
    for (const std::string_view needle :
         {"_启动窗口.form.json", "窗口程序集_启动窗口",
          "绑定程序集", "`_启动窗口`", "## 给控件加属性",
          "\"属性\": {", "\"标题\": \"点我\"", "文本颜色\": 255",
          "改用顶层键"}) {
        if (!contains(readme, needle)) {
            return fail("window README 缺少内容: " + std::string(needle));
        }
    }
    if (auto status = run_check_ok(directory, "window"); !status.ok()) {
        return status;
    }
    remove_directory_tree(directory);
    return {};
}

Status test_b102_new_dll_module() {
    for (const auto& sample :
         {std::pair{"dll", 2}, std::pair{"module", 1000}}) {
        const std::string directory =
            fresh_project(sample.first == std::string("dll")
                              ? "b102_new_dll"
                              : "b102_new_module");
        CliResult result;
        if (auto status = run_new_checked(directory, sample.first, result);
            !status.ok()) {
            return status;
        }
        int type = -1;
        if (auto status = read_config_program_type(directory, type);
            !status.ok()) {
            return status;
        }
        if (type != sample.second) {
            return fail(std::string(sample.first) + " 程序类型应为 " +
                        std::to_string(sample.second) + "，实际 " +
                        std::to_string(type));
        }
        std::string main_source;
        const std::string main_path =
            sample.first == std::string("dll")
                ? common::path_join(common::path_join(directory, "代码"),
                                    "程序集1.static.e.txt")
                : common::path_join(common::path_join(directory, "代码"),
                                    "main.static.e.txt");
        if (auto status = read_text_file(main_path, main_source);
            !status.ok()) {
            return status;
        }
        if (!contains(main_source, "公开") ||
            !contains(main_source, "加法")) {
            return fail(std::string(sample.first) + " 模板缺少公开子程序");
        }
        if (sample.second == 2 && !contains(main_source, "_启动子程序")) {
            return fail("dll 模板缺少 _启动子程序");
        }
        if (sample.second == 1000) {
            // module README 必须区分“带实现源码模块”与“EPK 声明桩”，
            // 且 `ec` 输出名不得与 `epk` 自动写出的声明同名。
            std::string readme;
            if (auto status = read_text_file(
                    common::path_join(directory, "README.md"), readme);
                !status.ok()) {
                return status;
            }
            for (const std::string_view needle :
                 {"out/b102_new_module_src.ec", "仅供编译期导入",
                  "不要与 `ec` 输出同名"}) {
                if (!contains(readme, needle)) {
                    return fail("module README 缺少内容: " +
                                std::string(needle));
                }
            }
            if (contains(readme, "ecxx ec . out/b102_new_module.ec\n")) {
                return fail("module README 的 ec 输出与 epk 声明同名");
            }
        }
        if (auto status = run_check_ok(directory, sample.first);
            !status.ok()) {
            return status;
        }
        remove_directory_tree(directory);
    }
    return {};
}

// 冲突/--force：失败不留半成品，force 只覆盖计划内文件。
Status test_b102_conflict_force() {
    const std::string directory = fresh_project("b102_new_force");
    if (auto status = make_directory(directory); !status.ok()) return status;
    const std::string keep_path = common::path_join(directory, "keep.txt");
    if (auto status = write_text_file(keep_path, "keep"); !status.ok()) {
        return status;
    }

    const std::string config =
        common::path_join(directory, "配置.config.json");
    const CliResult conflict = run_cli({"new", directory, "--type", "console"});
    if (conflict.code != 3) {
        return fail("非空目录未 --force 应 rc=3，实际 " +
                    std::to_string(conflict.code) + " err=" + conflict.err);
    }
    if (!contains(conflict.err, "NEW_TARGET_EXISTS")) {
        return fail("冲突诊断缺少 NEW_TARGET_EXISTS: " + conflict.err);
    }
    if (common::path_exists(config)) {
        return fail("冲突失败后不应写入 配置.config.json");
    }

    CliResult forced = run_cli(
        {"new", directory, "--type", "console", "--force"});
    if (forced.code != 0) {
        return fail("--force rc=" + std::to_string(forced.code) + " err=" +
                    forced.err);
    }
    std::string keep;
    if (auto status = read_text_file(keep_path, keep); !status.ok()) {
        return status;
    }
    if (keep != "keep") return fail("--force 改动了无关文件 keep.txt");
    if (!common::path_exists(config)) return fail("--force 未生成配置");

    if (auto status = write_text_file(config, "changed"); !status.ok()) {
        return status;
    }
    const CliResult forced_again = run_cli(
        {"new", directory, "--type", "console", "--force"});
    if (forced_again.code != 0) {
        return fail("第二次 --force rc=" + std::to_string(forced_again.code) +
                    " err=" + forced_again.err);
    }
    int type = -1;
    if (auto status = read_config_program_type(directory, type); !status.ok()) {
        return status;
    }
    if (type != 1) return fail("--force 未覆盖计划内配置");
    if (auto status = read_text_file(keep_path, keep); !status.ok()) {
        return status;
    }
    if (keep != "keep") return fail("第二次 --force 删除了无关文件");
    remove_directory_tree(directory);
    return {};
}

// --json 契约 + --no-doc + 重复执行 status=overwritten。
Status test_b102_json_no_doc() {
    const std::string directory = fresh_project("b102_new_json");
    const CliResult result = run_cli(
        {"new", directory, "--type", "module", "--json", "--no-doc"});
    if (result.code != 0) {
        return fail("new --json rc=" + std::to_string(result.code) +
                    " err=" + result.err);
    }
    auto parsed = common::json::parse(result.out);
    if (!parsed.ok()) {
        return fail("new --json 输出不是 JSON: " + result.out);
    }
    const common::json::Value& root = parsed.value();
    const auto require_string = [&root](std::string_view key,
                                        std::string_view expected) -> Status {
        const common::json::Value* value = root.find(key);
        if (value == nullptr || !value->is_string()) {
            return fail("JSON 缺少字符串字段 " + std::string(key));
        }
        if (value->as_string() != expected) {
            return fail("JSON " + std::string(key) + "=" + value->as_string() +
                        "，期望 " + std::string(expected));
        }
        return {};
    };
    if (auto status = require_string("schema", "ecxx-new/1");
        !status.ok()) {
        return status;
    }
    if (auto status = require_string("command", "new"); !status.ok()) {
        return status;
    }
    const common::json::Value* ok = root.find("ok");
    if (ok == nullptr || !ok->is_bool() || !ok->as_bool()) {
        return fail("JSON ok 应为 true");
    }
    const common::json::Value* exit_code = root.find("exit_code");
    if (exit_code == nullptr || exit_code->as_int64() != 0) {
        return fail("JSON exit_code 应为 0");
    }
    const common::json::Value* project = root.find("project");
    if (project == nullptr || !project->is_object()) {
        return fail("JSON 缺少 project 对象");
    }
    const auto* type = project->find("type");
    if (type == nullptr || type->as_string() != "module") {
        return fail("JSON project.type 应为 module");
    }
    const common::json::Value* name = project->find("name");
    if (name == nullptr || name->as_string() != "b102_new_json") {
        return fail("JSON project.name 应为目录名");
    }
    const common::json::Value* file_stem = project->find("file_stem");
    if (file_stem == nullptr || file_stem->as_string() != "b102_new_json") {
        return fail("JSON project.file_stem 错误");
    }
    const common::json::Value* root_path = project->find("root");
    if (root_path == nullptr || !root_path->is_string() ||
        !contains(root_path->as_string(), "b102_new_json") ||
        !contains(root_path->as_string(), ":\\")) {
        return fail("JSON project.root 应为绝对路径");
    }
    const common::json::Value* root_relative = project->find("root_relative");
    if (root_relative == nullptr || !root_relative->is_string() ||
        contains(root_relative->as_string(), "\\")) {
        return fail("JSON project.root_relative 应使用 /");
    }

    const common::json::Value* directories = root.find("directories");
    if (directories == nullptr || !directories->is_array() ||
        directories->items().size() != 2 ||
        directories->items()[0].as_string() != "代码" ||
        directories->items()[1].as_string() != "资源") {
        return fail("JSON directories 应含新建的 代码/资源");
    }
    const common::json::Value* files = root.find("files");
    if (files == nullptr || !files->is_array() || files->items().size() != 5) {
        return fail("JSON files 应为 5 个（--no-doc）");
    }
    const auto& items = files->items();
    bool config_seen = false;
    bool main_seen = false;
    bool manifest_seen = false;
    bool constants_seen = false;
    bool resource_seen = false;
    for (const common::json::Value& file : items) {
        const auto* relative = file.find("relative");
        const auto* path = file.find("path");
        const auto* role = file.find("role");
        const auto* bytes = file.find("bytes");
        const auto* status = file.find("status");
        if (relative == nullptr || path == nullptr || role == nullptr ||
            bytes == nullptr || status == nullptr) {
            return fail("JSON file 项字段不完整");
        }
        if (contains(relative->as_string(), "\\")) {
            return fail("JSON file.relative 应使用 /");
        }
        if (!contains(path->as_string(), ":\\") ||
            !contains(path->as_string(), "b102_new_json")) {
            return fail("JSON file.path 应为绝对路径");
        }
        if (role->as_string() == "readme") {
            return fail("--no-doc 不应出现在 files 中");
        }
        if (role->as_string() == "config") {
            if (relative->as_string() != "配置.config.json") {
                return fail("config role 文件名错误");
            }
            config_seen = true;
        }
        if (relative->as_string() == "代码/main.static.e.txt") {
            main_seen = true;
        }
        if (relative->as_string() == "资源/资源.desc.json") {
            manifest_seen = true;
        }
        if (relative->as_string() == "常量.e.txt") {
            constants_seen = true;
        }
        if (relative->as_string() == "资源/说明.txt") {
            resource_seen = true;
        }
        if (bytes->as_int64() <= 0) {
            return fail("JSON file.bytes 应为正数");
        }
        if (status->as_string() != "created") {
            return fail("首次 new 的 status 应为 created");
        }
    }
    if (!config_seen) return fail("JSON files 缺少 config role");
    if (!main_seen) return fail("JSON files 缺少 代码/main.static.e.txt");
    if (!manifest_seen) return fail("JSON files 缺少 资源/资源.desc.json");
    if (!constants_seen) return fail("JSON files 缺少 常量.e.txt");
    if (!resource_seen) return fail("JSON files 缺少 资源/说明.txt");
    if (common::path_exists(common::path_join(directory, "README.md"))) {
        return fail("--no-doc 仍生成了 README.md");
    }

    const common::json::Value* next = root.find("next_commands");
    if (next == nullptr || !next->is_array()) {
        return fail("JSON 缺少 next_commands");
    }
    std::vector<std::string> labels;
    for (const common::json::Value& command : next->items()) {
        labels.push_back(command.find("label")->as_string());
        const auto* argv = command.find("argv");
        if (argv == nullptr || !argv->is_array() || argv->items().empty() ||
            argv->items().front().as_string() != "ecxx") {
            return fail("JSON next_commands.argv 错误");
        }
    }
    if (labels != std::vector<std::string>{"check", "test", "ec", "epk",
                                           "t2e", "e2t"}) {
        return fail("module next_commands 顺序错误");
    }
    // `ec` 输出必须与 `epk` 自动写出的声明 `out/<stem>.ec` 不同名。
    for (const common::json::Value& command : next->items()) {
        const std::string label = command.find("label")->as_string();
        const auto& argv = command.find("argv")->items();
        const std::string& last = argv.back().as_string();
        if (label == "ec" && !contains(last, "b102_new_json_src.ec")) {
            return fail("module next_commands.ec 应输出 _src.ec，实际 " + last);
        }
        if (label == "epk" && !contains(last, "b102_new_json.epk")) {
            return fail("module next_commands.epk 输出错误: " + last);
        }
    }

    const CliResult again = run_cli(
        {"new", directory, "--type", "module", "--json", "--no-doc", "--force"});
    if (again.code != 0) {
        return fail("重复 --force --json rc=" + std::to_string(again.code));
    }
    auto parsed_again = common::json::parse(again.out);
    if (!parsed_again.ok()) return fail("重复 --json 输出不是 JSON");
    const common::json::Value* again_files = parsed_again.value().find("files");
    if (again_files == nullptr || again_files->items().empty()) {
        return fail("重复 --json files 为空");
    }
    for (const common::json::Value& file : again_files->items()) {
        if (file.find("status")->as_string() != "overwritten") {
            return fail("重复 --force 的 status 应为 overwritten");
        }
    }
    remove_directory_tree(directory);
    return {};
}

// full：window/dll/module 静态编译 rc=0（不运行产物）。
Status test_b102_static_builds() {
    for (const char* type : {"window", "dll", "module"}) {
        const std::string directory =
            fresh_project((std::string("b102_static_") + type).c_str());
        CliResult result;
        if (auto status = run_new_checked(directory, type, result);
            !status.ok()) {
            return status;
        }
        if (std::string(type) == "window") {
            // 重命名后静态编译用例也必须用新模板文件；旧文件不得残留。
            for (const char* relative : {"窗口/_启动窗口.form.json",
                                         "代码/窗口程序集_启动窗口.form.e.txt"}) {
                if (auto status = require_file(
                        common::path_join(directory, relative));
                    !status.ok()) {
                    remove_directory_tree(directory);
                    return status;
                }
            }
            if (common::path_exists(common::path_join(
                    common::path_join(directory, "窗口"), "窗口1.form.json"))) {
                remove_directory_tree(directory);
                return fail("window 模板仍生成旧窗口名 窗口1");
            }
        }
        const std::string extension =
            std::string(type) == "dll" ? ".dll" : ".exe";
        const std::string output = common::path_join(
            common::path_join(directory, "out"),
            std::string("app") + extension);
        const CliResult build =
            run_cli({"exe", "--static", directory, output});
        if (std::string(type) == "module") {
            // 严格入口（047a1ae）：模块工程不能再机械编译为 exe。
            if (build.code != 3 ||
                build.err.find("EXE_MODULE_PROJECT") == std::string::npos ||
                common::path_exists(output)) {
                remove_directory_tree(directory);
                return fail("module exe --static 应 rc=3/无产物, rc=" +
                            std::to_string(build.code) + " err=" +
                            build.err);
            }
            remove_directory_tree(directory);
            continue;
        }
        if (build.code != 0) {
            remove_directory_tree(directory);
            return fail(std::string(type) + " exe --static rc=" +
                        std::to_string(build.code) + " err=" + build.err);
        }
        if (!common::path_exists(output)) {
            remove_directory_tree(directory);
            return fail(std::string(type) + " exe --static 未产出 " + output);
        }
        remove_directory_tree(directory);
    }
    return {};
}

// example：生成语法示例工程；声明文件/内存指针/内联汇编/类内容齐全且 check 通过。
Status test_b102_new_example() {
    const std::string directory = fresh_project("b102_new_example");
    CliResult result;
    if (auto status = run_new_checked(directory, "example", result);
        !status.ok()) {
        return status;
    }
    if (!contains(result.out, "new: type=example") ||
        !contains(result.out, "doc=yes")) {
        return fail("example 成功输出缺字段: " + result.out);
    }
    int type = -1;
    if (auto status = read_config_program_type(directory, type); !status.ok()) {
        return status;
    }
    if (type != 1) {
        return fail("example 程序类型应为 1，实际 " + std::to_string(type));
    }
    std::string config;
    if (auto status = read_text_file(
            common::path_join(directory, "配置.config.json"), config);
        !status.ok()) {
        return status;
    }
    // 示例必须同时声明 krnln 与 spec（内存命令分属两个库）。
    if (!contains(config, "\"krnln\"") || !contains(config, "\"spec\"")) {
        return fail("example 配置缺少 krnln/spec 支持库: " + config);
    }
    for (const std::string& relative :
         {std::string("常量.e.txt"), std::string("全局变量.e.txt"),
          std::string("自定义类型.e.txt"),
          std::string("代码/main.static.e.txt"),
          std::string("代码/计数器类.class.e.txt")}) {
        if (auto status =
                require_file(common::path_join(directory, relative));
            !status.ok()) {
            return status;
        }
    }
    const auto require_snippets = [&directory](
                                      std::string_view relative,
                                      std::initializer_list<std::string_view>
                                          needles) -> Status {
        std::string text;
        if (auto status =
                read_text_file(common::path_join(directory, relative), text);
            !status.ok()) {
            return status;
        }
        for (const std::string_view needle : needles) {
            if (!contains(text, needle)) {
                return fail(std::string(relative) + " 缺少内容: " +
                            std::string(needle));
            }
        }
        return {};
    };
    if (auto status = require_snippets(
            "全局变量.e.txt", {".全局变量 计数器, 整数型"});
        !status.ok()) {
        return status;
    }
    if (auto status = require_snippets(
            "常量.e.txt",
            {".常量 问候语", ".常量 缓冲区大小", ".常量 说明, \"<文本长度:"});
        !status.ok()) {
        return status;
    }
    if (auto status = require_snippets(
            "自定义类型.e.txt", {".数据类型 点", ".成员 x, 整数型"});
        !status.ok()) {
        return status;
    }
    if (auto status = require_snippets(
            "代码/main.static.e.txt",
            // 内存/指针命令与库归属、内联汇编、基础控制流、类调用。
            {"申请内存", "释放内存", "写到内存", "指针到字节集",
             "指针到整数", "取变量数据地址", "置入代码 ({ 139, 69, 8",
             ".判断开始", ".计次循环首", "计数器类"});
        !status.ok()) {
        return status;
    }
    if (auto status = require_snippets(
            "代码/计数器类.class.e.txt",
            {".程序集 计数器类", ".子程序 _初始化", ".程序集变量 次数"});
        !status.ok()) {
        return status;
    }
    if (auto status = require_snippets(
            "README.md",
            // 示例 README 必须给出运行/ECL 对拍命令与预期输出。
            {"InlineAssembler", "run-exe-timeout", "内存输出=587",
             "--type example"});
        !status.ok()) {
        return status;
    }
    if (auto status = run_check_ok(directory, "example"); !status.ok()) {
        return status;
    }
    remove_directory_tree(directory);
    return {};
}

// full：example 编译并运行，stdout 原始字节与预期 GBK 一致。
Status test_b102_example_build_run() {
    const std::string directory = fresh_project("b102_example_run");
    CliResult result;
    if (auto status = run_new_checked(directory, "example", result);
        !status.ok()) {
        return status;
    }
    const std::string output = common::path_join(
        common::path_join(directory, "out"), "example.exe");
    const CliResult build = run_cli({"exe", directory, output});
    if (build.code != 0 || !exe_build_ok(build.out)) {
        remove_directory_tree(directory);
        return fail("example exe rc=" + std::to_string(build.code) +
                    " out=" + build.out + " err=" + build.err);
    }
    int exit_code = -1;
    std::string stdout_bytes;
    if (auto status = run_executable_capture(output, exit_code, stdout_bytes);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    remove_directory_tree(directory);
    if (exit_code != 0) {
        return fail("example 运行退出码 " + std::to_string(exit_code));
    }
    auto expected = common::utf8_to_gbk(
        "你好，ecxx 示例！ 计数器=1\r\n"
        "点=3,4 距离平方=25\r\n"
        "判断输出=及格\r\n"
        "循环输出=15\r\n"
        "数组输出=150\r\n"
        "内存输出=587\r\n"
        "指针输出=456\r\n"
        "汇编输出=42\r\n"
        "类输出=5\r\n");
    if (!expected.ok()) return expected.status();
    if (stdout_bytes != expected.value()) {
        return fail("example stdout 不符（得到 " +
                    std::to_string(stdout_bytes.size()) + " 字节，期望 " +
                    std::to_string(expected.value().size()) + " 字节）");
    }
    return {};
}

// 列出目录下一级普通文件名（UTF-8 basename，排序）。
Status list_regular_files(const std::string& directory,
                          std::vector<std::string>& names) {
    auto wide = common::utf8_to_wide(directory);
    if (!wide.ok()) return fail("目录路径不是合法 UTF-8: " + directory);
    std::error_code error;
    std::filesystem::directory_iterator it(std::filesystem::path(wide.value()),
                                           error);
    if (error) {
        return fail("读取目录 " + directory + " 失败: " + error.message());
    }
    const std::filesystem::directory_iterator end;
    for (; it != end; it.increment(error)) {
        if (error) {
            return fail("读取目录 " + directory + " 失败: " + error.message());
        }
        std::error_code type_error;
        if (!it->is_regular_file(type_error) || type_error) continue;
        auto name = common::wide_to_utf8(it->path().filename().wstring());
        if (!name.ok()) return fail("文件名不是合法 UTF-8");
        names.push_back(name.take());
    }
    std::sort(names.begin(), names.end());
    return {};
}

// --type image：窗口图片外置范例（@img_ 引用 + 资源/窗口资源/<hash>.png）。
Status test_b102_new_image() {
    const std::string directory = fresh_project("b102_new_image");
    CliResult result;
    if (auto status = run_new_checked(directory, "image", result);
        !status.ok()) {
        return status;
    }
    if (!contains(result.out, "new: type=image")) {
        return fail("new image 成功输出缺 type=image: " + result.out);
    }
    int type = -1;
    if (auto status = read_config_program_type(directory, type); !status.ok()) {
        return status;
    }
    if (type != 0) {
        return fail("image 程序类型应为 0，实际 " + std::to_string(type));
    }
    std::string form_json;
    if (auto status = read_text_file(
            common::path_join(directory, "窗口/_启动窗口.form.json"),
            form_json);
        !status.ok()) {
        return status;
    }
    if (!contains(form_json, "\"@img_")) {
        return fail("image form.json 缺少 @img_ 引用: " + form_json);
    }
    if (!contains(form_json, "\"图片框\"")) {
        return fail("image form.json 缺少 图片框 控件");
    }
    if (!contains(form_json, "\"分组框\"")) {
        return fail("image form.json 缺少 分组框 容器");
    }
    if (!contains(form_json, "\"组合框\"")) {
        return fail("image form.json 缺少 组合框 控件");
    }
    if (contains(form_json, "47494638") || contains(form_json, "89504E47")) {
        return fail("image form.json 不应内联图片 hex");
    }
    // 组合框的 `列表项目`/`项目数值` 必须是结构化数组（不是 hex）。
    auto parsed_form = common::json::parse(form_json);
    if (!parsed_form.ok()) {
        return fail("image form.json 解析失败: " +
                    parsed_form.status().to_string());
    }
    const common::json::Value* controls =
        parsed_form.value().find("子控件");
    if (controls == nullptr || !controls->is_array()) {
        return fail("image form.json 缺少 子控件 数组");
    }
    // 分组框是容器：组合框必须嵌套在它的 `子控件` 内（坐标相对父控件）。
    const common::json::Value* group = nullptr;
    for (const common::json::Value& control : controls->items()) {
        const common::json::Value* name = control.find("名称");
        if (name != nullptr && name->is_string() &&
            name->as_string() == "分组框1") {
            group = &control;
            break;
        }
    }
    if (group == nullptr) {
        return fail("image form.json 缺少 分组框1 容器");
    }
    const common::json::Value* group_props = group->find("属性");
    if (group_props == nullptr) {
        return fail("分组框1 缺少 属性 对象");
    }
    const common::json::Value* group_title = group_props->find("标题");
    if (group_title == nullptr || !group_title->is_string() ||
        group_title->as_string().empty()) {
        return fail("分组框1 缺少 标题");
    }
    const common::json::Value* group_children = group->find("子控件");
    if (group_children == nullptr || !group_children->is_array()) {
        return fail("分组框1 缺少 子控件 数组");
    }
    const common::json::Value* combo = nullptr;
    for (const common::json::Value& control : group_children->items()) {
        const common::json::Value* name = control.find("名称");
        if (name != nullptr && name->is_string() &&
            name->as_string() == "组合框1") {
            combo = &control;
            break;
        }
    }
    if (combo == nullptr) {
        return fail("组合框1 未嵌套在 分组框1.子控件 内");
    }
    // 容器内子控件坐标相对父控件。
    const common::json::Value* combo_left = combo->find("左边");
    if (combo_left == nullptr || combo_left->as_int64(-1) < 0) {
        return fail("组合框1 缺少相对父控件的 左边");
    }
    const common::json::Value* combo_props = combo->find("属性");
    if (combo_props == nullptr) {
        return fail("组合框1 缺少 属性 对象");
    }
    const common::json::Value* list_items = combo_props->find("列表项目");
    if (list_items == nullptr || !list_items->is_array() ||
        list_items->items().size() != 3) {
        return fail("组合框1.列表项目 应为 3 项字符串数组");
    }
    const char* expected_items[] = {"全部", "出口", "进口"};
    for (std::size_t i = 0; i < 3; ++i) {
        const common::json::Value& item = list_items->items()[i];
        if (!item.is_string() || item.as_string() != expected_items[i]) {
            return fail("组合框1.列表项目 第 " + std::to_string(i) +
                        " 项不符");
        }
    }
    const common::json::Value* item_values = combo_props->find("项目数值");
    if (item_values == nullptr || !item_values->is_array() ||
        item_values->items().size() != 3) {
        return fail("组合框1.项目数值 应为 3 项整数数组");
    }
    const std::int64_t expected_values[] = {20, 50, 100};
    for (std::size_t i = 0; i < 3; ++i) {
        const common::json::Value& value = item_values->items()[i];
        if (!value.is_number() || value.as_int64(-1) != expected_values[i]) {
            return fail("组合框1.项目数值 第 " + std::to_string(i) +
                        " 项不符");
        }
    }
    const std::string image_dir = common::path_join(directory, "资源/窗口资源");
    std::vector<std::string> files;
    if (auto status = list_regular_files(image_dir, files); !status.ok()) {
        return status;
    }
    if (files.size() != 1) {
        return fail("资源/窗口资源/ 应恰好一个文件，实际 " +
                    std::to_string(files.size()));
    }
    const std::string& name = files.front();
    if (name.size() <= 4 || name.substr(name.size() - 4) != ".png") {
        return fail("图片文件应以 .png 结尾: " + name);
    }
    const std::string stem = name.substr(0, name.size() - 4);
    auto bytes = common::read_all(common::path_join(image_dir, name));
    if (!bytes.ok()) {
        return fail("读取图片失败: " + bytes.status().to_string());
    }
    const std::string expected_id =
        "img_" + text::lowercase_hex(common::sha256_upper_hex(bytes.value()))
                     .substr(0, 16);
    if (stem != expected_id) {
        return fail("图片 id 不是内容哈希: " + stem + " != " + expected_id);
    }
    if (!contains(form_json, "\"@" + expected_id + "\"")) {
        return fail("form.json 引用的 id 与图片文件不一致");
    }
    // 清单只登记文本资源 `说明`，不登记 `资源/窗口资源/` 下的图片。
    std::string desc;
    if (auto status = read_text_file(
            common::path_join(directory, "资源/资源.desc.json"), desc);
        !status.ok()) {
        return status;
    }
    if (contains(desc, "img_")) {
        return fail("资源.desc.json 不应包含图片条目: " + desc);
    }
    auto parsed_desc = common::json::parse(desc);
    if (!parsed_desc.ok()) {
        return fail("资源.desc.json 解析失败: " +
                    parsed_desc.status().to_string());
    }
    const common::json::Value* resources =
        parsed_desc.value().find("resources");
    if (resources == nullptr || !resources->is_object() ||
        resources->members().size() != 1) {
        return fail("资源.desc.json 应只有 说明 一条文本资源: " + desc);
    }
    const common::json::Value* explain = resources->find("说明");
    if (explain == nullptr || explain->find("file") == nullptr ||
        explain->find("file")->as_string() != "资源/说明.txt") {
        return fail("资源.desc.json 的 说明 条目应指向 资源/说明.txt: " +
                    desc);
    }
    std::string readme;
    if (auto status = read_text_file(common::path_join(directory, "README.md"),
                                     readme);
        !status.ok()) {
        return status;
    }
    const std::vector<std::string> readme_needles = {
        "图片外置示例", "@" + expected_id, "资源.desc.json", "不要写",
        "窗口字段特例", "资源/窗口资源", "子夹数", "子夹索引", "表头",
        "分组框", "属性默认", "相对父"};
    for (const std::string& needle : readme_needles) {
        if (!contains(readme, needle)) {
            return fail("image README 缺少内容: " + needle);
        }
    }
    if (auto status = run_check_ok(directory, "image"); !status.ok()) {
        return status;
    }
    // check 之外 t2e 也必须 rc=0（组合框数组编码走既有白名单）。
    const std::string out_dir = common::path_join(directory, "out");
    if (auto status = make_directory(out_dir); !status.ok()) return status;
    const std::string out_e = common::path_join(out_dir, "image.e");
    const CliResult t2e = run_cli({"t2e", directory, out_e});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("image t2e rc=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    remove_directory_tree(directory);
    return {};
}

// full：image 工程 t2e → e2t 回环，@id 引用与图片字节保持不变。
Status test_b102_image_t2e_roundtrip() {
    const std::string directory = fresh_project("b102_image_rt");
    CliResult result;
    if (auto status = run_new_checked(directory, "image", result);
        !status.ok()) {
        return status;
    }
    const std::string out_dir = common::path_join(
        common::path_join(directory, "out"), "roundtrip");
    if (auto status = make_directory(out_dir); !status.ok()) return status;
    const std::string out_e = common::path_join(out_dir, "image.e");
    const CliResult t2e = run_cli({"t2e", directory, out_e});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("image t2e rc=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    const std::string rt_dir = common::path_join(out_dir, "e2t");
    const CliResult e2t = run_cli({"e2t", out_e, rt_dir});
    if (e2t.code != 0) {
        remove_directory_tree(directory);
        return fail("image e2t rc=" + std::to_string(e2t.code) +
                    " err=" + e2t.err);
    }
    std::string form_json;
    if (auto status = read_text_file(
            common::path_join(rt_dir, "窗口/_启动窗口.form.json"), form_json);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    if (!contains(form_json, "\"@img_")) {
        remove_directory_tree(directory);
        return fail("e2t 回环 form.json 丢失 @img_ 引用");
    }
    std::vector<std::string> files;
    if (auto status = list_regular_files(
            common::path_join(rt_dir, "资源/窗口资源"), files);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    if (files.size() != 1) {
        remove_directory_tree(directory);
        return fail("e2t 回环 资源/窗口资源/ 应恰好一个文件");
    }
    auto original = common::read_all(
        common::path_join(common::path_join(directory, "资源/窗口资源"),
                          files.front()));
    auto rebuilt = common::read_all(
        common::path_join(common::path_join(rt_dir, "资源/窗口资源"),
                          files.front()));
    remove_directory_tree(directory);
    if (!original.ok() || !rebuilt.ok()) {
        return fail("e2t 回环读取图片失败");
    }
    if (original.value() != rebuilt.value()) {
        return fail("e2t 回环图片字节不一致");
    }
    return {};
}

// 入口规则（2026-12-04）：控制台/DLL/ec/epk 唯一 `_启动子程序`；窗口
// exe `_启动子程序` 与 `_启动窗口` 二选一；`启动子程序` 不是入口；
// `exe` 拒绝程序类型 1000。文案必须可操作（候选 + 修复）。
Status test_entry_rules() {
    const auto write = [](const std::string& path, std::string_view text) {
        return write_text_file(path, text);
    };
    const auto combined = [](const CliResult& result) {
        return result.out + result.err;
    };

    // 控制台无入口：候选 + 修复。
    const std::string no_entry = fresh_project("entry_no");
    if (auto status = make_directory(no_entry); !status.ok()) return status;
    if (auto status = write(common::path_join(no_entry, "配置.config.json"),
                            "{\"程序类型\":1,\"名称\":\"n\","
                            "\"支持库\":[\"krnln\"]}\n");
        !status.ok()) {
        return status;
    }
    if (auto status =
            make_directory(common::path_join(no_entry, "代码"));
        !status.ok()) {
        return status;
    }
    if (auto status = write(
            common::path_join(common::path_join(no_entry, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n.支持库 krnln\n.程序集 main\n"
            ".子程序 普通子程序, 整数型\n    返回 (0)\n");
        !status.ok()) {
        return status;
    }
    const CliResult no_entry_exe =
        run_cli({"exe", no_entry, common::path_join(no_entry, "a.exe")});
    const std::string no_entry_text = combined(no_entry_exe);
    if (no_entry_exe.code != 3 ||
        no_entry_text.find("ENTRY_NOT_FOUND") == std::string::npos ||
        no_entry_text.find("候选方法") != std::string::npos ||
        no_entry_text.find("普通子程序") != std::string::npos ||
        no_entry_text.find("?:") != std::string::npos ||
        no_entry_text.find("修复：") == std::string::npos) {
        return fail("entry_no: exe rc=" + std::to_string(no_entry_exe.code) +
                    " out=" + no_entry_text);
    }
    const CliResult no_entry_human = run_cli({"check", no_entry});
    if (no_entry_human.code != 1 ||
        combined(no_entry_human).find("?:") != std::string::npos ||
        combined(no_entry_human).find("error ENTRY_NOT_FOUND") ==
            std::string::npos) {
        return fail("entry_no: check 人类输出不符: " +
                    combined(no_entry_human));
    }
    const CliResult no_entry_check = run_cli({"check", no_entry, "--json"});
    if (no_entry_check.code != 1 ||
        no_entry_check.out.find("\"code\": \"ENTRY_NOT_FOUND\"") ==
            std::string::npos ||
        no_entry_check.out.find("普通子程序") != std::string::npos ||
        no_entry_check.out.find("\"candidates\"") == std::string::npos) {
        return fail("entry_no: ENTRY_NOT_FOUND 诊断不符: " +
                    no_entry_check.out);
    }

    // 只有 `启动子程序`（无下划线）：不是入口。
    const std::string plain = fresh_project("entry_plain");
    if (auto status = make_directory(plain); !status.ok()) return status;
    if (auto status = make_directory(common::path_join(plain, "代码"));
        !status.ok()) {
        return status;
    }
    if (auto status = write(common::path_join(plain, "配置.config.json"),
                            "{\"程序类型\":1,\"名称\":\"p\","
                            "\"支持库\":[\"krnln\"]}\n");
        !status.ok()) {
        return status;
    }
    if (auto status = write(
            common::path_join(common::path_join(plain, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n.支持库 krnln\n.程序集 main\n"
            ".子程序 启动子程序, 整数型\n    返回 (0)\n");
        !status.ok()) {
        return status;
    }
    const CliResult plain_exe =
        run_cli({"exe", plain, common::path_join(plain, "a.exe")});
    if (plain_exe.code != 3 ||
        combined(plain_exe).find("不是入口") == std::string::npos) {
        return fail("entry_plain: 缺少无下划线提示: " + combined(plain_exe));
    }

    // 正常控制台 + epk 强制打包。
    const std::string ok = fresh_project("entry_ok");
    CliResult created;
    if (auto status = run_new_checked(ok, "console", created);
        !status.ok()) {
        return status;
    }
    const CliResult ok_exe =
        run_cli({"exe", ok, common::path_join(ok, "a.exe")});
    if (ok_exe.code != 0) return fail("entry_ok: exe rc=" +
                                      std::to_string(ok_exe.code));
    const CliResult ok_epk =
        run_cli({"epk", ok, common::path_join(ok, "ok.epk")});
    if (ok_epk.code != 0) {
        return fail("entry_ok: epk rc=" + std::to_string(ok_epk.code) +
                    " err=" + ok_epk.err);
    }

    // 模块：脚手架含 `_启动子程序`；ec/epk 成功；删掉后两者都 rc=3。
    const std::string mod = fresh_project("entry_mod");
    if (auto status = run_new_checked(mod, "module", created);
        !status.ok()) {
        return status;
    }
    if (run_cli({"ec", mod, common::path_join(mod, "m_src.ec")}).code != 0) {
        return fail("entry_mod: 带入口 ec 应成功");
    }
    if (run_cli({"epk", mod, common::path_join(mod, "m.epk")}).code != 0) {
        return fail("entry_mod: 带入口 epk 应成功");
    }
    const std::string mod_main = common::path_join(
        common::path_join(mod, "代码"), "main.static.e.txt");
    if (auto status = write(mod_main,
                            ".版本 2\n.支持库 krnln\n.程序集 程序集1\n"
                            ".子程序 加法, 整数型, 公开\n"
                            ".参数 a, 整数型\n.参数 b, 整数型\n"
                            "    返回 (a ＋ b)\n");
        !status.ok()) {
        return status;
    }
    const CliResult mod_ec =
        run_cli({"ec", mod, common::path_join(mod, "ns.ec")});
    const CliResult mod_epk =
        run_cli({"epk", mod, common::path_join(mod, "ns.epk")});
    if (mod_ec.code != 3 ||
        combined(mod_ec).find("ENTRY_NOT_FOUND") == std::string::npos ||
        mod_epk.code != 3 ||
        combined(mod_epk).find("ENTRY_NOT_FOUND") == std::string::npos) {
        return fail("entry_mod: 无入口 ec/epk 应 rc=3: ec=" +
                    combined(mod_ec) + " epk=" + combined(mod_epk));
    }

    // 程序类型 1000 的 `exe` 直接拒绝。
    const CliResult mod_exe =
        run_cli({"exe", mod, common::path_join(mod, "x.exe")});
    if (mod_exe.code != 3 ||
        combined(mod_exe).find("EXE_MODULE_PROJECT") == std::string::npos ||
        combined(mod_exe).find("ec 或 epk") == std::string::npos) {
        return fail("entry_mod: exe 应拒绝类型 1000: " + combined(mod_exe));
    }

    // 窗口脚手架只保留 `_启动窗口`（无 `_启动子程序`）：check/exe rc=0。
    const std::string win = fresh_project("entry_win");
    if (auto status = run_new_checked(win, "window", created);
        !status.ok()) {
        return status;
    }
    std::string win_main;
    if (auto status = read_text_file(
            common::path_join(common::path_join(win, "代码"),
                              "main.static.e.txt"),
            win_main);
        !status.ok()) {
        return status;
    }
    if (contains(win_main, "_启动子程序")) {
        return fail("entry_win: 窗口脚手架不应生成 _启动子程序");
    }
    if (run_cli({"check", win}).code != 0 ||
        run_cli({"exe", win, common::path_join(win, "w.exe")}).code != 0) {
        return fail("entry_win: 仅 _启动窗口 的脚手架 check/exe 应成功");
    }

    // 窗口两者并存 → ENTRY_AMBIGUOUS。
    if (auto status = write(
            common::path_join(common::path_join(win, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n.支持库 krnln\n.程序集 程序集1\n"
            ".子程序 _启动子程序, 整数型\n    返回 (0)\n");
        !status.ok()) {
        return status;
    }
    const CliResult win_both =
        run_cli({"exe", win, common::path_join(win, "w2.exe")});
    if (win_both.code != 3 ||
        combined(win_both).find("ENTRY_AMBIGUOUS") == std::string::npos ||
        combined(win_both).find("只能保留一个") == std::string::npos) {
        return fail("entry_win: 两者并存应 ENTRY_AMBIGUOUS: " +
                    combined(win_both));
    }

    // 窗口工程只有 `窗口1`、无 `_启动子程序`/`_启动窗口` → rc=3。
    const std::string win_none = fresh_project("entry_win_none");
    if (auto status = make_directory(
            common::path_join(win_none, "窗口"));
        !status.ok()) {
        return status;
    }
    if (auto status = make_directory(
            common::path_join(win_none, "代码"));
        !status.ok()) {
        return status;
    }
    if (auto status = write(
            common::path_join(win_none, "配置.config.json"),
            "{\"程序类型\":0,\"名称\":\"w\",\"支持库\":[\"krnln\"]}\n");
        !status.ok()) {
        return status;
    }
    if (auto status = write(
            common::path_join(common::path_join(win_none, "窗口"),
                              "窗口1.form.json"),
            "{\"组件类型\":\"窗口\",\"名称\":\"窗口1\","
            "\"绑定程序集\":\"窗口程序集_窗口1\",\"高度\":100,\"宽度\":100,"
            "\"子控件\":[]}\n");
        !status.ok()) {
        return status;
    }
    if (auto status = write(
            common::path_join(common::path_join(win_none, "代码"),
                              "窗口程序集_窗口1.form.e.txt"),
            ".版本 2\n.支持库 krnln\n.程序集 窗口程序集_窗口1\n"
            ".子程序 _窗口1_创建完毕\n");
        !status.ok()) {
        return status;
    }
    const CliResult win_none_exe = run_cli(
        {"exe", win_none, common::path_join(win_none, "n.exe")});
    if (win_none_exe.code != 3 ||
        combined(win_none_exe).find("ENTRY_NOT_FOUND") == std::string::npos ||
        combined(win_none_exe).find("候选窗口") != std::string::npos ||
        combined(win_none_exe).find("窗口1") != std::string::npos ||
        combined(win_none_exe).find("把主窗口命名为 `_启动窗口`") ==
            std::string::npos ||
        combined(win_none_exe).find("修复：") == std::string::npos) {
        return fail("entry_win_none: " + combined(win_none_exe));
    }

    remove_directory_tree(no_entry);
    remove_directory_tree(plain);
    remove_directory_tree(ok);
    remove_directory_tree(mod);
    remove_directory_tree(win);
    remove_directory_tree(win_none);
    return {};
}

// `ecxx run`：一键调试编译 + 运行 + 超时/捕获/编码。
Status make_run_project(const std::string& directory, int program_type,
                        std::string_view name, std::string_view code) {
    const std::string code_dir = common::path_join(directory, "代码");
    auto wide = common::utf8_to_wide(code_dir);
    if (!wide.ok()) return wide.status();
    std::error_code error;
    std::filesystem::create_directories(
        std::filesystem::path(wide.value()), error);
    if (error) {
        return fail("run: create code dir failed: " +
                    std::to_string(error.value()));
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": " + std::to_string(program_type) + ",\n"
        "    \"名称\": \"" + std::string(name) + "\",\n"
        "    \"支持库\": [\"krnln\", \"spec\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = write_text_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = write_text_file(
            common::path_join(code_dir, "main.static.e.txt"), code);
    }
    return status;
}

// 盒式对象（e2ee `存取键值表`）变量整体赋值必须按 ECL 克隆协议：
// `retMap ＝ map`（参考参数）与 `m2 ＝ m1` 都要深拷贝源对象，不能把
// 4B 块指针浅拷贝；旧实现让被调方退出时 MFree 源块，调用方留悬空块，
// `map.取文本` 解引用空对象 AV（master_1228_box_dynamic(1).e）。
Status test_run_e2ee_boxed_assign_clone() {
    if (!libmeta::load_library("e2ee").ok()) return {};
    const std::string directory = fresh_project("e2ee_box_clone");
    const std::string code_dir = common::path_join(directory, "代码");
    auto wide = common::utf8_to_wide(code_dir);
    if (!wide.ok()) return wide.status();
    std::error_code error;
    std::filesystem::create_directories(
        std::filesystem::path(wide.value()), error);
    if (error) {
        return fail("e2ee_box_clone: create code dir failed: " +
                    std::to_string(error.value()));
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"e2ee_box_clone\",\n"
        "    \"支持库\": [\"krnln\", \"e2ee\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string code =
        ".版本 2\n.支持库 krnln\n.支持库 e2ee\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 map, 存取键值表\n"
        ".局部变量 m1, 存取键值表\n"
        ".局部变量 m2, 存取键值表\n"
        ".局部变量 ok, 逻辑型\n"
        "ok ＝ 填充数据 (map)\n"
        "m1 ＝ 创建键值表 (“a”, 1)\n"
        "m2 ＝ m1\n"
        "m1.置整数 (“a”, 2)\n"
        "标准输出 (, “ok=”, 到文本 (ok), “ time=”, map.取文本 (“time”), "
        "“ m1=”, m1.到JSON (假, , , , ), “ m2=”, m2.到JSON (假, , , , ), "
        "字符 (10))\n"
        "返回 (0)\n"
        ".子程序 填充数据, 逻辑型\n"
        ".参数 retMap, 存取键值表, 参考\n"
        ".局部变量 map, 存取键值表\n"
        ".局部变量 jsonText, 文本型\n"
        "jsonText ＝ 子文本替换 (“{`time`:`2026-12-29`}”, “`”, #引号, , , 真)\n"
        "map.从JSON载入 (jsonText, , , )\n"
        "retMap ＝ map\n"
        "返回 (真)\n";
    Status status = write_text_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = write_text_file(
            common::path_join(code_dir, "main.static.e.txt"), code);
    }
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const CliResult result = run_cli({"test", directory, "--json"});
    if (result.code != 0) {
        remove_directory_tree(directory);
        return fail("e2ee_box_clone: rc=" + std::to_string(result.code) +
                    " out=" + result.out + " err=" + result.err);
    }
    auto parsed = common::json::parse(result.out);
    const common::json::Value* run =
        parsed.ok() && parsed.value().is_object()
            ? parsed.value().find("run")
            : nullptr;
    const common::json::Value* stdout_value =
        run != nullptr ? run->find("stdout") : nullptr;
    const std::string out = stdout_value != nullptr &&
                                    stdout_value->is_string()
                                ? stdout_value->as_string()
                                : std::string();
    if (out.find("ok=真 time=2026-12-29 "
                 "m1={\"a\":2} m2={\"a\":1}") == std::string::npos ||
        result.out.find("unhandled exception") != std::string::npos) {
        remove_directory_tree(directory);
        return fail("e2ee_box_clone: 输出不符合 ECL 克隆语义: " + result.out +
                    " err=" + result.err);
    }
    remove_directory_tree(directory);
    return {};
}

Status test_run_console_trace_json() {
    const std::string directory = fresh_project("run_trace");
    const std::string code =
        ".版本 2\n.支持库 krnln\n.支持库 spec\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        "    输出调试文本 (“KRNDBG”)\n"
        "    调试输出 (“TRACEDBG”, 123)\n"
        "    返回 (0)\n";
    if (auto status = make_run_project(directory, 1, "run_trace", code);
        !status.ok()) {
        return status;
    }
    const CliResult result = run_cli({"test", directory, "--json"});
    if (result.code != 0) {
        return fail("test: console rc=" + std::to_string(result.code) +
                    " err=" + result.err);
    }
    auto parsed = common::json::parse(result.out);
    if (!parsed.ok() || !parsed.value().is_object()) {
        return fail("test: JSON 解析失败: " + result.out);
    }
    const common::json::Value& root = parsed.value();
    const common::json::Value* schema = root.find("schema");
    const common::json::Value* check = root.find("check");
    const common::json::Value* run = root.find("run");
    if (schema == nullptr || schema->as_string() != "ecxx-test/1" ||
        check == nullptr || !check->is_object() || run == nullptr ||
        !run->is_object()) {
        return fail("test: JSON 字段缺失: " + result.out);
    }
    // test 的 check 计数必须与 `check --json` 完全一致。
    const CliResult check_json =
        run_cli({"check", directory, "--json"});
    auto check_parsed = common::json::parse(check_json.out);
    if (!check_parsed.ok()) {
        return fail("test: check --json 解析失败");
    }
    const common::json::Value* check_errors = check->find("errors");
    const common::json::Value* check_warnings = check->find("warnings");
    const common::json::Value* expected_errors =
        check_parsed.value().find("errors");
    const common::json::Value* expected_warnings =
        check_parsed.value().find("warnings");
    if (check_errors == nullptr || check_warnings == nullptr ||
        expected_errors == nullptr || expected_warnings == nullptr ||
        check_errors->as_int64() != expected_errors->as_int64() ||
        check_warnings->as_int64() != expected_warnings->as_int64()) {
        return fail("test: check 计数与 check --json 不一致: " +
                    result.out + " vs " + check_json.out);
    }
    const common::json::Value* stdout_value = run->find("stdout");
    if (stdout_value == nullptr || !stdout_value->is_string()) {
        return fail("test: run.stdout 缺失: " + result.out);
    }
    const std::string& out = stdout_value->as_string();
    // test 已把子进程 GBK 输出转 UTF-8；全角引号是 UTF-8 E2 80 9C/9D。
    const std::string trace =
        "* \xE2\x80\x9CTRACEDBG\xE2\x80\x9D | 123";
    if (out.find("* KRNDBG") == std::string::npos ||
        out.find(trace) == std::string::npos) {
        return fail("test: 缺少调试输出: " + out);
    }
    const common::json::Value* exe = run->find("exe");
    if (exe == nullptr || !exe->is_string() ||
        !common::path_exists(exe->as_string())) {
        return fail("test: run.exe 缺失或未产出");
    }
    const std::string expected =
        common::path_join(common::path_join(directory, "out"),
                          "run_trace_debug.exe");
    if (!common::path_exists(expected)) {
        return fail("test: 默认输出路径未生成: " + expected);
    }
    return {};
}

Status test_run_error_and_timeout() {
    // 越界：错误文本 + 内联源码位置，非 0、非模态。
    const std::string directory = fresh_project("run_oob");
    const std::string code =
        ".版本 2\n.支持库 krnln\n.程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        "    .局部变量 a, 整数型, , \"3\"\n"
        "    a [9] ＝ 9\n"
        "    返回 (0)\n";
    if (auto status = make_run_project(directory, 1, "run_oob", code);
        !status.ok()) {
        return status;
    }
    const CliResult error_run = run_cli({"test", directory});
    if (error_run.code == 0 ||
        error_run.out.find("数组成员引用下标超出定义范围") ==
            std::string::npos ||
        error_run.out.find("ecxx-debug: at") == std::string::npos) {
        return fail("test: 越界输出/rc=" + std::to_string(error_run.code) +
                    " out=" + error_run.out + " err=" + error_run.err);
    }

    // check 失败：rc=1、不编译/不运行、无默认 exe。
    const std::string broken = fresh_project("test_check_fail");
    const std::string broken_code =
        ".版本 2\n.支持库 krnln\n.程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        "    标准输出 (, 未定义方法 ())\n"
        "    返回 (0)\n";
    if (auto status =
            make_run_project(broken, 1, "test_check_fail", broken_code);
        !status.ok()) {
        return status;
    }
    const CliResult check_fail =
        run_cli({"test", broken, "--json"});
    if (check_fail.code != 1) {
        return fail("test: check 失败 rc=" +
                    std::to_string(check_fail.code) + " out=" +
                    check_fail.out + " err=" + check_fail.err);
    }
    const std::string broken_exe =
        common::path_join(common::path_join(broken, "out"),
                          "test_check_fail_debug.exe");
    if (common::path_exists(broken_exe)) {
        return fail("test: check 失败仍产出 exe");
    }
    auto fail_parsed = common::json::parse(check_fail.out);
    if (!fail_parsed.ok() || !fail_parsed.value().is_object() ||
        fail_parsed.value().find("check") == nullptr ||
        fail_parsed.value().find("run") == nullptr) {
        return fail("test: check 失败 JSON 不合法: " + check_fail.out);
    }
    const CliResult broken_check_json =
        run_cli({"check", broken, "--json"});
    auto broken_check_parsed = common::json::parse(broken_check_json.out);
    const common::json::Value* fail_check =
        fail_parsed.value().find("check");
    if (!broken_check_parsed.ok() || fail_check == nullptr ||
        fail_check->find("errors") == nullptr ||
        fail_check->find("warnings") == nullptr ||
        broken_check_parsed.value().find("errors") == nullptr ||
        broken_check_parsed.value().find("warnings") == nullptr ||
        fail_check->find("errors")->as_int64() !=
            broken_check_parsed.value().find("errors")->as_int64() ||
        fail_check->find("warnings")->as_int64() !=
            broken_check_parsed.value().find("warnings")->as_int64()) {
        return fail("test: check 失败计数与 check --json 不一致: " +
                    check_fail.out + " vs " + broken_check_json.out);
    }

    // 窗口工程默认消息循环 → 1s 超时，rc=124、JSON run.timed_out。
    const std::string window = fresh_project("test_window");
    const CliResult created = run_cli({"new", window, "--type", "window"});
    if (created.code != 0) {
        return fail("test: window scaffold rc=" +
                    std::to_string(created.code) + " err=" + created.err);
    }
    const CliResult timeout = run_cli(
        {"test", window, "--timeout", "1", "--json"});
    if (timeout.code != 124) {
        return fail("test: timeout rc=" + std::to_string(timeout.code) +
                    " out=" + timeout.out + " err=" + timeout.err);
    }
    auto parsed = common::json::parse(timeout.out);
    if (!parsed.ok()) {
        return fail("test: timeout JSON 解析失败");
    }
    const common::json::Value* run = parsed.value().find("run");
    const common::json::Value* timed_out =
        run != nullptr ? run->find("timed_out") : nullptr;
    const common::json::Value* exit_code =
        run != nullptr ? run->find("exit_code") : nullptr;
    if (timed_out == nullptr || !timed_out->as_bool() ||
        exit_code == nullptr || exit_code->as_int64() != 124) {
        return fail("test: timeout JSON 字段不符: " + timeout.out);
    }
    return {};
}

Status test_run_module_dll() {
    const std::string module = fresh_project("run_module");
    const std::string module_code =
        ".版本 2\n.支持库 krnln\n.程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    输出调试文本 (“MODDBG”)\n"
        "    返回 (0)\n"
        ".子程序 加法, 整数型, 公开\n"
        ".参数 a, 整数型\n.参数 b, 整数型\n"
        "    返回 (a ＋ b)\n";
    if (auto status =
            make_run_project(module, 1000, "run_module", module_code);
        !status.ok()) {
        return status;
    }
    const CliResult module_run = run_cli({"test", module});
    if (module_run.code != 0 ||
        module_run.out.find("MODDBG") == std::string::npos) {
        return fail("test: 模块 rc=" + std::to_string(module_run.code) +
                    " out=" + module_run.out + " err=" + module_run.err);
    }
    const std::string dll = fresh_project("run_dll");
    const CliResult dll_new = run_cli({"new", dll, "--type", "dll"});
    if (dll_new.code != 0) {
        return fail("run: dll scaffold rc=" + std::to_string(dll_new.code));
    }
    const CliResult dll_run = run_cli({"test", dll});
    if (dll_run.code != 0) {
        return fail("test: DLL debug exe rc=" + std::to_string(dll_run.code) +
                    " out=" + dll_run.out + " err=" + dll_run.err);
    }
    return {};
}

// `exe --json` 多行错误块合并为一条 diagnostic，后续行不再产生 EXE_ERROR。
Status test_exe_json_block_diagnostics() {
    const std::string directory = fresh_project("json_blocks");
    if (auto status = make_run_project(
            directory, 1, "json_blocks",
            ".版本 2\n.支持库 krnln\n.程序集 main\n"
            ".子程序 普通子程序, 整数型\n    返回 (0)\n");
        !status.ok()) {
        return status;
    }
    const auto diagnostic_count = [](const CliResult& result,
                                     std::string_view expected_code,
                                     std::string_view message_needle)
        -> Status {
        auto parsed = common::json::parse(result.out);
        if (!parsed.ok() || !parsed.value().is_object()) {
            return fail("json_blocks: JSON 解析失败: " + result.out);
        }
        const common::json::Value* diagnostics =
            parsed.value().find("diagnostics");
        if (diagnostics == nullptr || !diagnostics->is_array()) {
            return fail("json_blocks: 缺少 diagnostics");
        }
        if (diagnostics->items().size() != 1) {
            return fail("json_blocks: diagnostics 应合并为 1 条，实际 " +
                        std::to_string(diagnostics->items().size()) +
                        ": " + result.out);
        }
        const common::json::Value& item = diagnostics->items().front();
        const common::json::Value* code = item.find("code");
        const common::json::Value* message = item.find("message");
        if (code == nullptr || code->as_string() != expected_code) {
            return fail("json_blocks: code=" +
                        (code == nullptr ? std::string("(null)")
                                         : code->as_string()) +
                        " 期望 " + std::string(expected_code));
        }
        if (message == nullptr ||
            message->as_string().find(message_needle) == std::string::npos) {
            return fail("json_blocks: message 缺少 \"" +
                        std::string(message_needle) + "\"");
        }
        return {};
    };
    const std::string entry_out =
        common::path_join(directory, "entry.exe");
    const CliResult entry =
        run_cli({"exe", directory, entry_out, "--json"});
    if (auto status =
            diagnostic_count(entry, "ENTRY_NOT_FOUND", "修复：");
        !status.ok()) {
        return status;
    }
    const std::string static_out =
        common::path_join(directory, "static.exe");
    const CliResult static_debug = run_cli(
        {"exe", "--static", "--debug-build", directory, static_out,
         "--json"});
    if (auto status = diagnostic_count(
            static_debug, "STATIC_DEBUG_UNSUPPORTED", "修复：");
        !status.ok()) {
        return status;
    }
    const std::string missing = common::path_join(directory, "missing.e");
    const CliResult missing_result = run_cli(
        {"exe", missing, common::path_join(directory, "missing.exe"),
         "--json"});
    if (auto status = diagnostic_count(missing_result, "EXE_ERROR",
                                       "open failed");
        !status.ok()) {
        return status;
    }
    return {};
}

constexpr TestCase kB102Tests[] = {
    {"new_console", TestGroup::kCli, &test_b102_new_console},
    {"new_window", TestGroup::kCli, &test_b102_new_window},
    {"new_dll_module", TestGroup::kCli, &test_b102_new_dll_module},
    {"new_conflict_force", TestGroup::kCli, &test_b102_conflict_force},
    {"new_json_no_doc", TestGroup::kCli, &test_b102_json_no_doc},
    {"new_example", TestGroup::kCli, &test_b102_new_example},
    {"new_image", TestGroup::kCli, &test_b102_new_image},
    {"new_image_t2e_roundtrip", TestGroup::kCli,
     &test_b102_image_t2e_roundtrip, true},
    {"new_static_builds", TestGroup::kCli, &test_b102_static_builds, true},
    {"new_example_build_run", TestGroup::kCli, &test_b102_example_build_run,
     true},
    {"entry_rules", TestGroup::kCli, &test_entry_rules},
    // 2026-12-05：`ecxx run` 一键调试运行（JSON/错误位置/超时/模块/DLL）。
    {"test_console_trace_json", TestGroup::kCli,
     &test_run_console_trace_json},
    {"test_e2ee_boxed_assign_clone", TestGroup::kCli,
     &test_run_e2ee_boxed_assign_clone},
    {"test_error_timeout_checkfail", TestGroup::kCli,
     &test_run_error_and_timeout},
    {"test_module_dll", TestGroup::kCli, &test_run_module_dll},
    {"exe_json_block_diagnostics", TestGroup::kCli,
     &test_exe_json_block_diagnostics},
};

}  // namespace

void RegisterNewTests(TestRegistry& registry) {
    registry.add("B102", kB102Tests);
}

}  // namespace detail
}  // namespace ecxx::cli
