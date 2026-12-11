// ecxx — test_libmeta.cpp 自测用例
#include "cli/tests/self_test_common.h"

#include <cstdio>

namespace ecxx::cli {
namespace detail {

Status test_w22a1_sha256() {
    constexpr std::string_view text = "abc";
    const std::vector<std::uint8_t> bytes(text.begin(), text.end());
    return expect_str(
        codegen::sha256_hex(std::span<const std::uint8_t>(bytes)),
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
        "sha256(\"abc\")");
}

Status test_w22a1_static_mode_rejects_fne_only() {
    auto libraries = codegen::load_static_libraries(
        {"krnln", "w22a1_missing_lib"}, ".", "D:\\e\\static_lib", false);
    if (libraries.ok()) {
        return fail("w22a1: 静态模式不应接受缺 <短名>_static.lib 的库");
    }
    const std::string message = libraries.status().to_string();
    if (message.find("STATIC_LIB_MISSING") == std::string::npos) {
        return fail("w22a1: 缺静态库错误未包含 STATIC_LIB_MISSING: " +
                    message);
    }
    return {};
}

Status test_w22a1_asset_roundtrip() {
    const std::vector<std::uint8_t> payload = {0x4D, 0x5A, 0x90, 0x00,
                                               0x03, 0x00, 0x00, 0x00};
    codegen::DynamicLibrarySpec spec;
    spec.short_name = "demo";
    spec.guid = "00112233445566778899aabbccddeeff";
    spec.file_name = "demo.fne";
    spec.path = "demo.fne";
    spec.sha256 = codegen::sha256_hex(payload);
    spec.sha8 = spec.sha256.substr(0, 8);
    spec.resource_name = "ecxx_fne_demo_" + spec.sha8;
    spec.allow_embedded = true;
    auto asset = codegen::make_dynamic_asset(spec, payload);
    if (!asset.ok()) return asset.status();
    auto parsed = codegen::parse_dynamic_asset(asset.value(), spec);
    if (!parsed.ok()) return parsed.status();
    if (parsed.value() != payload) {
        return fail("w22a1: 资源解包内容不一致");
    }
    codegen::DynamicLibrarySpec tampered = spec;
    tampered.sha256[0] = tampered.sha256[0] == '0' ? '1' : '0';
    if (codegen::parse_dynamic_asset(asset.value(), tampered).ok()) {
        return fail("w22a1: SHA 不符的资源不应通过校验");
    }
    return {};
}

W7A1Stats g_w7a1_stats;

const libmeta::CommandInfo* w7a1_find_command(const libmeta::LibraryInfo& info,
                                              std::string_view name) {
    for (const libmeta::CommandInfo& command : info.commands) {
        if (command.name == name) return &command;
    }
    return nullptr;
}

Status test_w7a1_pointer_size() {
    if (sizeof(void*) != 4u) {
        return fail("W7A1 需要 32 位（x86）构建，当前 sizeof(void*)=" +
                    std::to_string(sizeof(void*)) +
                    "；请用 scripts/build.ps1 -Arch x86");
    }
    return {};
}

Status test_w7a1_krnln() {
    libmeta::LoadOptions options;
    options.expected_guid = "d09f2340818511d396f6aaf844c7e325";
    options.expected_major = 5;
    options.expected_minor = 7;

    const auto first_start = BenchClock::now();
    auto loaded = libmeta::load_library("krnln", options);
    const auto first_end = BenchClock::now();
    if (!loaded.ok()) {
        return fail("w7a1 krnln: " + loaded.status().to_string());
    }
    const auto info = loaded.value();
    g_w7a1_stats.first_ms = elapsed_ms(first_start, first_end);
    g_w7a1_stats.krnln_commands = info->command_count();
    g_w7a1_stats.krnln_types = info->type_count();
    g_w7a1_stats.krnln_constants = info->constant_count();
    g_w7a1_stats.krnln_varargs = info->vararg_count();

    if (g_w7a1_stats.krnln_commands != 688) {
        return fail("w7a1 krnln commands=" +
                    std::to_string(g_w7a1_stats.krnln_commands) +
                    "（期望 688）");
    }
    if (g_w7a1_stats.krnln_types != 51) {
        return fail("w7a1 krnln types=" +
                    std::to_string(g_w7a1_stats.krnln_types) + "（期望 51）");
    }
    if (g_w7a1_stats.krnln_constants != 335) {
        return fail("w7a1 krnln constants=" +
                    std::to_string(g_w7a1_stats.krnln_constants) +
                    "（期望 335）");
    }
    if (g_w7a1_stats.krnln_varargs != 71) {
        return fail("w7a1 krnln varargs=" +
                    std::to_string(g_w7a1_stats.krnln_varargs) +
                    "（期望 71）");
    }
    if (info->format_version != libmeta::kLibFormatVersion) {
        return fail("w7a1 krnln format 不匹配: " +
                    std::to_string(info->format_version));
    }
    if (info->guid != "d09f2340818511d396f6aaf844c7e325") {
        return fail("w7a1 krnln guid=" + info->guid);
    }
    if (info->name != "系统核心支持库") {
        return fail("w7a1 krnln name=" + info->name);
    }
    if (!info->has_static_symbol_naming()) {
        return fail("w7a1 krnln 应具备静态符号命名规则");
    }

    const libmeta::CommandInfo& add = info->commands[19];
    if (add.name != "相加" || add.reserved != 19 || !add.varargs()) {
        return fail("w7a1 krnln 命令 19 不符: name=" + add.name +
                    " reserved=" + std::to_string(add.reserved));
    }
    if (add.arg_count != 2 || add.args.size() != 2) {
        return fail("w7a1 krnln 相加 参数数=" + std::to_string(add.arg_count) +
                    "/" + std::to_string(add.args.size()));
    }

    const libmeta::CommandInfo& hex = info->commands[117];
    if (hex.name != "取十六进制文本" || hex.reserved != 0 || hex.varargs()) {
        return fail("w7a1 krnln 命令 117 不符: name=" + hex.name +
                    " reserved=" + std::to_string(hex.reserved));
    }

    const libmeta::CommandInfo* stdout_command =
        w7a1_find_command(*info, "标准输出");
    if (stdout_command == nullptr) {
        return fail("w7a1 krnln 找不到 标准输出");
    }
    if (stdout_command->category != 22 || stdout_command->arg_count != 2 ||
        !stdout_command->varargs()) {
        return fail("w7a1 krnln 标准输出 元数据不符: category=" +
                    std::to_string(stdout_command->category) +
                    " argc=" + std::to_string(stdout_command->arg_count));
    }

    // 缓存：同一对象指针 + 二次加载耗时。
    const auto second_start = BenchClock::now();
    auto again = libmeta::load_library("krnln", options);
    const auto second_end = BenchClock::now();
    if (!again.ok()) {
        return fail("w7a1 krnln 二次加载: " + again.status().to_string());
    }
    if (again.value().get() != info.get()) {
        return fail("w7a1 krnln 缓存未复用同一对象");
    }
    g_w7a1_stats.second_ms = elapsed_ms(second_start, second_end);

    if (g_w7a1_stats.first_ms >= 20.0) {
        return fail("w7a1 perf: 首次加载 krnln=" +
                    std::to_string(g_w7a1_stats.first_ms) + "ms（预算 <20ms）");
    }
    if (g_w7a1_stats.second_ms >= 1.0) {
        return fail("w7a1 perf: 缓存命中加载 krnln=" +
                    std::to_string(g_w7a1_stats.second_ms) + "ms（预算 <1ms）");
    }
    return {};
}

Status test_w7a1_spec() {
    if (!common::path_exists("D:\\e\\lib\\spec.fne")) return {};
    g_w7a1_stats.spec_present = true;
    auto loaded = libmeta::load_library("spec");
    if (!loaded.ok()) {
        return fail("w7a1 spec: " + loaded.status().to_string());
    }
    const auto info = loaded.value();
    g_w7a1_stats.spec_commands = info->command_count();
    g_w7a1_stats.spec_types = info->type_count();
    g_w7a1_stats.spec_constants = info->constant_count();
    if (g_w7a1_stats.spec_commands != 16 ||
        g_w7a1_stats.spec_types != 0 ||
        g_w7a1_stats.spec_constants != 0) {
        return fail("w7a1 spec 计数=" +
                    std::to_string(g_w7a1_stats.spec_commands) + "/" +
                    std::to_string(g_w7a1_stats.spec_types) + "/" +
                    std::to_string(g_w7a1_stats.spec_constants) +
                    "（期望 16/0/0）");
    }
    if (info->name != "特殊功能支持库") {
        return fail("w7a1 spec name=" + info->name);
    }
    if (info->guid != "A512548E76954B6E92C21055517615B0") {
        return fail("w7a1 spec guid=" + info->guid);
    }
    if (info->commands[0].name != "置入代码") {
        return fail("w7a1 spec 命令 0=" + info->commands[0].name);
    }
    const libmeta::CommandInfo* get_text = w7a1_find_command(*info, "取文本");
    if (get_text == nullptr || get_text->index != 12) {
        return fail("w7a1 spec 找不到 取文本(index 12)");
    }
    return {};
}

Status test_w7a1_errors() {
    auto missing = libmeta::load_library("ecxx_w7a1_no_such_library");
    if (missing.ok()) return fail("w7a1 缺失库应失败");
    auto invalid_path =
        libmeta::load_library("C:\\__ecxx_w7a1__\\missing.fne");
    if (invalid_path.ok()) return fail("w7a1 非法路径应失败");

    libmeta::LoadOptions wrong_guid;
    wrong_guid.expected_guid = "00000000000000000000000000000000";
    auto guid_mismatch = libmeta::load_library("krnln", wrong_guid);
    if (guid_mismatch.ok()) return fail("w7a1 GUID 校验未生效");

    libmeta::LoadOptions wrong_version;
    wrong_version.expected_major = 99;
    auto version_mismatch = libmeta::load_library("krnln", wrong_version);
    if (version_mismatch.ok()) return fail("w7a1 版本校验未生效");
    return {};
}

Status test_w7a1_cache() {
    const libmeta::CacheStats before = libmeta::cache_stats();
    const auto start = BenchClock::now();
    auto loaded = libmeta::load_library("krnln");
    const double milliseconds = elapsed_ms(start, BenchClock::now());
    if (!loaded.ok()) {
        return fail("w7a1 cache: " + loaded.status().to_string());
    }
    const libmeta::CacheStats after = libmeta::cache_stats();
    if (after.hits <= before.hits) {
        return fail("w7a1 cache 未命中");
    }
    if (after.loads != before.loads) {
        return fail("w7a1 cache 命中时仍重新加载");
    }
    if (milliseconds >= 1.0) {
        return fail("w7a1 cache 耗时=" + std::to_string(milliseconds) +
                    "ms（预算 <1ms）");
    }
    g_w7a1_stats.cache_hits = after.hits;
    g_w7a1_stats.cache_loads = after.loads;
    g_w7a1_stats.second_ms = milliseconds;
    return {};
}

Status test_w7a1_cli() {
    auto no_arg = run_cli({"lib-info"});
    if (no_arg.code != 2) return fail("w7a1 lib-info 无参数退出码不是 2");
    ++g_w7a1_stats.cli_checks;

    auto unknown = run_cli({"lib-info", "--bogus", "krnln"});
    if (unknown.code != 2) return fail("w7a1 lib-info 未知选项退出码不是 2");
    ++g_w7a1_stats.cli_checks;

    auto missing = run_cli({"lib-info", "ecxx_w7a1_no_such_library"});
    if (missing.code != 3) return fail("w7a1 lib-info 缺失库退出码不是 3");
    ++g_w7a1_stats.cli_checks;

    auto summary = run_cli({"lib-info", "krnln"});
    if (summary.code != 0) {
        return fail("w7a1 lib-info krnln 退出码=" +
                    std::to_string(summary.code) + ": " + summary.err);
    }
    for (const std::string_view expected :
         {"commands=688", "types=51", "constants=335", "varargs=71",
          "static_names=yes"}) {
        if (summary.out.find(expected) == std::string::npos) {
            return fail("w7a1 lib-info 摘要缺少 " + std::string(expected));
        }
    }
    ++g_w7a1_stats.cli_checks;

    // B104：默认 --json 只输出概要（<10KB），不含大数组。
    auto json = run_cli({"lib-info", "krnln", "--json"});
    if (json.code != 0) return fail("w7a1 lib-info --json 退出码不是 0");
    auto parsed = common::json::parse(json.out);
    if (!parsed.ok()) {
        return fail("w7a1 lib-info --json 不是合法 JSON: " +
                    parsed.status().to_string());
    }
    if (json.out.size() >= 10 * 1024) {
        return fail("b104 lib-info 默认 --json 体积=" +
                    std::to_string(json.out.size()) + "B（期望 <10KB）");
    }
    const common::json::Value* lib = parsed.value().find("lib");
    if (lib == nullptr) return fail("w7a1 lib-info --json 缺少 lib");
    const common::json::Value* cmd_count = lib->find("cmd_count");
    if (cmd_count == nullptr || cmd_count->as_int64() != 688) {
        return fail("w7a1 lib-info --json lib.cmd_count 不是 688");
    }
    const common::json::Value* view = parsed.value().find("view");
    if (view == nullptr || view->as_string() != "summary") {
        return fail("b104 lib-info 默认 view 不是 summary");
    }
    for (const std::string_view absent : {"types", "commands", "constants"}) {
        if (parsed.value().find(absent) != nullptr) {
            return fail("b104 lib-info 默认 --json 不应包含 " +
                        std::string(absent));
        }
    }
    const common::json::Value* categories = parsed.value().find("categories");
    if (categories == nullptr || categories->items().empty()) {
        return fail("b104 lib-info 默认缺少 categories");
    }
    ++g_w7a1_stats.cli_checks;

    // C38-4/B104：--all 恢复全量公开视图（原默认断言迁移到这里）。
    auto all = run_cli({"lib-info", "krnln", "--all", "--json"});
    if (all.code != 0) return fail("b104 lib-info --all 退出码不是 0");
    auto all_json = common::json::parse(all.out);
    if (!all_json.ok()) return fail("b104 --all JSON 解析失败");
    const common::json::Value* all_commands = all_json.value().find("commands");
    const common::json::Value* all_types = all_json.value().find("types");
    const common::json::Value* all_constants =
        all_json.value().find("constants");
    if (all_commands == nullptr || all_commands->items().size() != 688) {
        return fail("b104 --all commands 数组长度不是 688");
    }
    if (all_types == nullptr || all_types->items().size() != 51) {
        return fail("b104 --all types 数组长度不是 51");
    }
    if (all_constants == nullptr || all_constants->items().size() != 335) {
        return fail("b104 --all constants 数组长度不是 335");
    }
    const common::json::Value& command19 = all_commands->items()[19];
    const common::json::Value* name = command19.find("name");
    if (name == nullptr || name->as_string() != "相加") {
        return fail("w7a1 --all commands[19].name 不是 相加");
    }
    const common::json::Value* args = command19.find("args");
    if (args == nullptr || args->items().size() != 2) {
        return fail("w7a1 --all commands[19].args 不是 2 个");
    }
    const common::json::Value* visibility = all_json.value().find("visibility");
    if (visibility == nullptr || visibility->as_string() != "public") {
        return fail("c38-4 --all 默认 visibility 不是 public");
    }
    if (command19.find("reserved") != nullptr ||
        command19.find("state") != nullptr) {
        return fail("c38-4 --all 公开视图泄露 reserved/state");
    }
    const common::json::Value* ret_hex = command19.find("ret_type_hex");
    if (ret_hex == nullptr || ret_hex->as_string().size() != 10 ||
        ret_hex->as_string().rfind("0x", 0) != 0) {
        return fail("c38-4 --all ret_type_hex 不是固定 8 位十六进制");
    }
    const common::json::Value* symbol = command19.find("static_symbol");
    if (symbol == nullptr || !symbol->is_string() ||
        symbol->as_string().rfind("_krnln_fn", 0) != 0) {
        return fail("c38-4 --all static_symbol 缺失/不是 _krnln_fn*");
    }
    const common::json::Value& info_box = all_commands->items()[192];
    const common::json::Value* info_name = info_box.find("name");
    const common::json::Value* info_ret = info_box.find("ret_type");
    if (info_name == nullptr || info_name->as_string() != "信息框" ||
        info_ret == nullptr) {
        return fail("c38-4 --all commands[192] 不是 信息框/缺 ret_type");
    }
    const common::json::Value* info_args = info_box.find("args");
    if (info_args == nullptr || info_args->items().size() != 4) {
        return fail("c38-4 --all 信息框 args 不是 4 个");
    }
    const common::json::Value* arg_type_hex =
        info_args->items()[0].find("type_hex");
    if (arg_type_hex == nullptr || arg_type_hex->as_string() != "0x80000000") {
        return fail("c38-4 --all 信息框参数 type_hex 不是 0x80000000");
    }
    ++g_w7a1_stats.cli_checks;

    // B104：--types 目录（51 条摘要，不含详情子数组）。
    auto types_dir = run_cli({"lib-info", "krnln", "--types", "--json"});
    if (types_dir.code != 0) {
        return fail("b104 --types rc=" + std::to_string(types_dir.code));
    }
    auto types_dir_json = common::json::parse(types_dir.out);
    if (!types_dir_json.ok()) return fail("b104 --types JSON 解析失败");
    const common::json::Value* type_items = types_dir_json.value().find("types");
    if (type_items == nullptr || type_items->items().size() != 51) {
        return fail("b104 --types 不是 51 条");
    }
    for (const common::json::Value& item : type_items->items()) {
        if (item.find("events") != nullptr ||
            item.find("properties") != nullptr ||
            item.find("elements") != nullptr ||
            item.find("state") == nullptr ||
            item.find("is_window_unit") == nullptr ||
            item.find("is_container") == nullptr ||
            item.find("is_hidden") == nullptr ||
            item.find("is_error") == nullptr ||
            item.find("is_function_provider") == nullptr ||
            item.find("cmd_count") == nullptr ||
            item.find("event_count") == nullptr ||
            item.find("property_count") == nullptr ||
            item.find("element_count") == nullptr) {
            return fail("b104 --types 目录条目字段不符");
        }
    }
    {
        const auto find_type = [type_items](std::string_view name)
            -> const common::json::Value* {
            for (const common::json::Value& item : type_items->items()) {
                const common::json::Value* type_name = item.find("name");
                if (type_name != nullptr &&
                    type_name->as_string() == name) {
                    return &item;
                }
            }
            return nullptr;
        };
        const auto flag = [](const common::json::Value* item,
                             const char* key) {
            const common::json::Value* value = item->find(key);
            return value != nullptr && value->is_bool() && value->as_bool();
        };
        const common::json::Value* window_type = find_type("窗口");
        const common::json::Value* button_type = find_type("按钮");
        const common::json::Value* font_type = find_type("字体");
        const common::json::Value* menu_type = find_type("菜单");
        if (window_type == nullptr || button_type == nullptr ||
            font_type == nullptr || menu_type == nullptr) {
            return fail("form_key: --types 缺少 窗口/按钮/字体/菜单");
        }
        if (!flag(window_type, "is_window_unit") ||
            !flag(window_type, "is_container") ||
            flag(window_type, "is_hidden") || flag(window_type, "is_error") ||
            !flag(button_type, "is_window_unit") ||
            flag(button_type, "is_container") ||
            flag(font_type, "is_window_unit") ||
            flag(font_type, "is_container") ||
            flag(menu_type, "is_window_unit") ||
            flag(menu_type, "is_container")) {
            return fail("b104 --types 派生布尔位与 state 不一致");
        }
    }
    ++g_w7a1_stats.cli_checks;

    // B104：--type 单类型完整（字体含 elements；窗口含属性/事件）。
    auto typed = run_cli({"lib-info", "krnln", "--type", "字体", "--json"});
    if (typed.code != 0) {
        return fail("c38-4 lib-info --type rc=" + std::to_string(typed.code));
    }
    auto typed_json = common::json::parse(typed.out);
    if (!typed_json.ok()) return fail("c38-4 --type JSON 解析失败");
    const common::json::Value* typed_types = typed_json.value().find("types");
    if (typed_types == nullptr || typed_types->items().size() != 1 ||
        typed_types->items()[0].find("name")->as_string() != "字体") {
        return fail("c38-4 lib-info --type 未收敛到 1 个 字体");
    }
    const common::json::Value* elements =
        typed_types->items()[0].find("elements");
    if (elements == nullptr || elements->items().empty()) {
        return fail("c38-4 lib-info --type 字体 未返回 elements");
    }
    if (typed_json.value().find("commands") != nullptr) {
        return fail("b104 --type 不应附带 commands 数组");
    }
    auto window = run_cli({"lib-info", "krnln", "--type", "窗口", "--json"});
    if (window.code != 0) return fail("b104 --type 窗口 rc 非 0");
    auto window_json = common::json::parse(window.out);
    if (!window_json.ok()) return fail("b104 --type 窗口 JSON 解析失败");
    const common::json::Value* window_types =
        window_json.value().find("types");
    if (window_types == nullptr || window_types->items().size() != 1) {
        return fail("b104 --type 窗口 不是 1 条");
    }
    const common::json::Value* properties =
        window_types->items()[0].find("properties");
    const common::json::Value* events =
        window_types->items()[0].find("events");
    bool has_title = false;
    static constexpr const char* kFormKeys[8] = {
        "左边", "顶边", "宽度", "高度", "标记", "可视", "禁止", "鼠标指针"};
    if (properties != nullptr) {
        for (const common::json::Value& property : properties->items()) {
            const common::json::Value* property_name = property.find("name");
            const common::json::Value* index = property.find("index");
            const common::json::Value* form_key = property.find("form_key");
            if (form_key == nullptr || !form_key->is_string()) {
                return fail("form_key: --type 窗口 属性缺少 form_key");
            }
            if (index != nullptr && index->is_integer_number()) {
                const std::int64_t at = index->as_int64(-1);
                if (at >= 0 && at < 8) {
                    if (form_key->as_string() != kFormKeys[at]) {
                        return fail("form_key: 基本属性下标 " +
                                    std::to_string(at) + " 映射错误");
                    }
                } else if (form_key->as_string() != "属性") {
                    return fail("form_key: 专属属性应映射到 属性");
                }
            }
            if (property_name != nullptr &&
                property_name->as_string() == "标题") {
                has_title = true;
                if (form_key->as_string() != "属性") {
                    return fail("form_key: 标题 应映射到 属性");
                }
            }
        }
    }
    if (!has_title || events == nullptr || events->items().empty()) {
        return fail("b104 --type 窗口 缺少 标题 属性或 events");
    }
    ++g_w7a1_stats.cli_checks;

    // B104：--commands 目录 + --search/--category 过滤。
    auto commands_dir =
        run_cli({"lib-info", "krnln", "--commands", "--json"});
    if (commands_dir.code != 0) return fail("b104 --commands rc 非 0");
    auto commands_dir_json = common::json::parse(commands_dir.out);
    if (!commands_dir_json.ok()) return fail("b104 --commands JSON 解析失败");
    const common::json::Value* command_items =
        commands_dir_json.value().find("commands");
    if (command_items == nullptr || command_items->items().size() != 688) {
        return fail("b104 --commands 不是 688 条");
    }
    for (const common::json::Value& item : command_items->items()) {
        if (item.find("explain") != nullptr || item.find("args") != nullptr) {
            return fail("b104 --commands 目录不应含 explain/args");
        }
    }
    auto search = run_cli({"lib-info", "krnln", "--commands", "--search",
                           "信息框", "--json"});
    if (search.code != 0) return fail("b104 --search rc 非 0");
    auto search_json = common::json::parse(search.out);
    if (!search_json.ok()) return fail("b104 --search JSON 解析失败");
    const common::json::Value* search_items =
        search_json.value().find("commands");
    bool found_info_box = false;
    if (search_items != nullptr) {
        for (const common::json::Value& item : search_items->items()) {
            const common::json::Value* item_name = item.find("name");
            if (item_name != nullptr &&
                item_name->as_string() == "信息框") {
                found_info_box = true;
            }
        }
    }
    if (!found_info_box) return fail("b104 --search 信息框 未命中");
    auto search_ci = run_cli({"lib-info", "krnln", "--commands", "--search",
                              "MSGBOX", "--json"});
    if (search_ci.code != 0 ||
        search_ci.out.find("信息框") == std::string::npos) {
        return fail("b104 --search 大小写不敏感未命中 信息框/MsgBox");
    }
    auto category = run_cli({"lib-info", "krnln", "--commands", "--category",
                             "流程控制", "--json"});
    if (category.code != 0) return fail("b104 --category rc 非 0");
    auto category_json = common::json::parse(category.out);
    if (!category_json.ok()) return fail("b104 --category JSON 解析失败");
    const common::json::Value* category_commands =
        category_json.value().find("commands");
    if (category_commands == nullptr || category_commands->items().empty()) {
        return fail("b104 --category 过滤后为空");
    }
    std::int64_t flow_index = -1;
    const common::json::Value* category_defs =
        category_json.value().find("categories");
    if (category_defs != nullptr) {
        for (const common::json::Value& def : category_defs->items()) {
            const common::json::Value* def_name = def.find("name");
            const common::json::Value* def_index = def.find("index");
            if (def_name != nullptr && def_name->as_string() == "流程控制" &&
                def_index != nullptr) {
                flow_index = def_index->as_int64();
            }
        }
    }
    for (const common::json::Value& item : category_commands->items()) {
        const common::json::Value* item_category = item.find("category");
        if (flow_index < 0 || item_category == nullptr ||
            item_category->as_int64() != flow_index) {
            return fail("b104 --category 过滤结果类别不符");
        }
    }
    ++g_w7a1_stats.cli_checks;

    // B104：--constants 目录与 --constant 详情。
    auto constants_dir =
        run_cli({"lib-info", "krnln", "--constants", "--json"});
    if (constants_dir.code != 0) return fail("b104 --constants rc 非 0");
    auto constants_dir_json = common::json::parse(constants_dir.out);
    if (!constants_dir_json.ok()) return fail("b104 --constants JSON 解析失败");
    const common::json::Value* constant_items =
        constants_dir_json.value().find("constants");
    if (constant_items == nullptr || constant_items->items().size() != 335) {
        return fail("b104 --constants 不是 335 条");
    }
    for (const common::json::Value& item : constant_items->items()) {
        if (item.find("explain") != nullptr) {
            return fail("b104 --constants 目录不应含 explain");
        }
    }
    auto constant = run_cli({"lib-info", "krnln", "--constant", "0", "--json"});
    if (constant.code != 0) return fail("b104 --constant rc 非 0");
    auto constant_json = common::json::parse(constant.out);
    if (!constant_json.ok()) return fail("b104 --constant JSON 解析失败");
    const common::json::Value* one_constant =
        constant_json.value().find("constants");
    if (one_constant == nullptr || one_constant->items().size() != 1 ||
        one_constant->items()[0].find("explain") == nullptr) {
        return fail("b104 --constant 单条缺 explain");
    }
    ++g_w7a1_stats.cli_checks;

    // B104：--command 单命令完整（参数 4 个）。
    auto filtered = run_cli({"lib-info", "krnln", "--command", "信息框",
                             "--json"});
    if (filtered.code != 0) {
        return fail("c38-4 lib-info --command rc=" +
                    std::to_string(filtered.code));
    }
    auto filtered_json = common::json::parse(filtered.out);
    if (!filtered_json.ok()) return fail("c38-4 --command JSON 解析失败");
    const common::json::Value* filtered_commands =
        filtered_json.value().find("commands");
    if (filtered_commands == nullptr ||
        filtered_commands->items().size() != 1 ||
        filtered_commands->items()[0].find("name")->as_string() != "信息框") {
        return fail("c38-4 lib-info --command 未收敛到 1 条 信息框");
    }
    const common::json::Value* filtered_args =
        filtered_commands->items()[0].find("args");
    if (filtered_args == nullptr || filtered_args->items().size() != 4) {
        return fail("b104 --command 信息框 args 不是 4 个");
    }
    if (filtered_json.value().find("types") != nullptr) {
        return fail("b104 --command 不应附带 types 数组");
    }
    ++g_w7a1_stats.cli_checks;

    // B104：冲突参数 rc=2。
    for (const auto& conflict :
         {std::vector<std::string>{"lib-info", "krnln", "--types", "--type",
                                   "字体"},
          std::vector<std::string>{"lib-info", "krnln", "--commands",
                                   "--command", "信息框"}}) {
        const CliResult result = run_cli(conflict);
        if (result.code != 2) {
            return fail("b104 lib-info 冲突参数 rc=" +
                        std::to_string(result.code) + "（期望 2）");
        }
    }
    ++g_w7a1_stats.cli_checks;

    auto unknown_command = run_cli({"lib-info", "krnln", "--command",
                                    "ecxx_no_such_command", "--json"});
    auto unknown_type =
        run_cli({"lib-info", "krnln", "--type", "ecxx_no_such_type", "--json"});
    auto unknown_constant = run_cli({"lib-info", "krnln", "--constant",
                                     "ecxx_no_such_constant", "--json"});
    for (const auto* result :
         {&unknown_command, &unknown_type, &unknown_constant}) {
        if (result->code != 3) {
            return fail("c38-4 lib-info 未知过滤 rc=" +
                        std::to_string(result->code) + "（期望 3）");
        }
        auto body = common::json::parse(result->out);
        if (!body.ok()) return fail("c38-4 过滤失败 JSON 解析失败");
        const common::json::Value* ok_field = body.value().find("ok");
        const common::json::Value* diagnostics =
            body.value().find("diagnostics");
        if (ok_field == nullptr || ok_field->as_bool(true) ||
            diagnostics == nullptr || diagnostics->items().empty()) {
            return fail("c38-4 过滤失败 JSON 缺少 ok=false/diagnostics");
        }
        const common::json::Value* code =
            diagnostics->items()[0].find("code");
        if (code == nullptr || code->as_string() != "FILTER_NOT_FOUND") {
            return fail("c38-4 过滤失败 code 不是 FILTER_NOT_FOUND");
        }
    }
    ++g_w7a1_stats.cli_checks;

    // C38-4：--all --internal / 裸 --internal 恢复内部位。
    auto internal = run_cli({"lib-info", "krnln", "--all", "--internal",
                             "--json"});
    if (internal.code != 0) {
        return fail("c38-4 lib-info --internal rc=" +
                    std::to_string(internal.code));
    }
    auto internal_json = common::json::parse(internal.out);
    if (!internal_json.ok()) return fail("c38-4 --internal JSON 解析失败");
    const common::json::Value* internal_visibility =
        internal_json.value().find("visibility");
    if (internal_visibility == nullptr ||
        internal_visibility->as_string() != "internal") {
        return fail("c38-4 lib-info --internal visibility 不是 internal");
    }
    const common::json::Value* internal_lib = internal_json.value().find("lib");
    if (internal_lib == nullptr) return fail("c38-4 --internal 缺 lib");
    for (const std::string_view key :
         {"static_notify_probed", "static_notify_ok", "static_dependent_libs",
          "static_command_function_names"}) {
        if (internal_lib->find(key) == nullptr) {
            return fail("c38-4 --internal lib 缺 " + std::string(key));
        }
    }
    const common::json::Value* notify_names =
        internal_lib->find("static_command_function_names");
    if (notify_names == nullptr || !notify_names->is_array() ||
        notify_names->items().size() != 688) {
        return fail("c38-4 --internal static_command_function_names 不是 688");
    }
    const common::json::Value* internal_commands =
        internal_json.value().find("commands");
    if (internal_commands == nullptr ||
        internal_commands->items().size() != 688) {
        return fail("c38-4 --internal commands 不是 688");
    }
    if (internal_commands->items()[19].find("reserved") == nullptr ||
        internal_commands->items()[19].find("state") == nullptr ||
        internal_commands->items()[19].find("bitmap_index") == nullptr) {
        return fail("c38-4 --internal 命令缺 reserved/state/bitmap");
    }
    auto bare_internal = run_cli({"lib-info", "krnln", "--internal", "--json"});
    if (bare_internal.code != 0 ||
        bare_internal.out.find("\"visibility\": \"internal\"") ==
            std::string::npos) {
        return fail("c38-4 裸 --internal 未保持内部全量视图");
    }
    ++g_w7a1_stats.cli_checks;

    // B104：文本模式默认 3 行概要；--types/--commands 目录可读。
    auto types_text = run_cli({"lib-info", "krnln", "--types"});
    if (types_text.code != 0 ||
        types_text.out.find("lib-info: types=51") == std::string::npos ||
        types_text.out.find("type 0 ") == std::string::npos) {
        return fail("b104 lib-info --types 文本输出不符");
    }
    auto commands_text =
        run_cli({"lib-info", "krnln", "--commands", "--search", "信息框"});
    if (commands_text.code != 0 ||
        commands_text.out.find("cmd ") == std::string::npos ||
        commands_text.out.find("信息框") == std::string::npos) {
        return fail("b104 lib-info --commands 文本输出不符");
    }
    ++g_w7a1_stats.cli_checks;
    return {};
}

// ---------- lib-info 属性候选文本（m_szzPickStr） ----------
Status test_w7a1_pick_texts() {
    // 64 位构建不能读 32 位库映像，property_pick_texts 固定返回空。
    if (sizeof(void*) != 4) return {};

    const auto make_pick = [](std::string& storage) {
        return static_cast<std::uint32_t>(
            reinterpret_cast<std::uintptr_t>(storage.data()));
    };
    const auto has = [](const std::vector<std::string>& values,
                        std::string_view expected) {
        return std::find(values.begin(), values.end(), expected) !=
               values.end();
    };

    // 库内候选是 GBK；合成 buffer 同样按 GBK 写入。
    const auto append_gbk = [](std::string& storage,
                               std::string_view utf8) -> bool {
        auto gbk = common::utf8_to_gbk(utf8);
        if (!gbk.ok()) return false;
        storage.append(gbk.value());
        storage.push_back('\0');
        return true;
    };

    // 标准格式：候选项列表，双 NUL 结尾。
    std::string list;
    for (const std::string_view item : {"主窗口", "对话框"}) {
        if (!append_gbk(list, item)) return fail("pick_texts: GBK 编码失败");
    }
    list.push_back('\0');
    libmeta::DataTypePropertyInfo standard;
    standard.ud_type = 1006;  // UD_PICK_INT
    standard.pick = make_pick(list);
    const std::vector<std::string>& standard_texts =
        libmeta::property_pick_texts(standard);
    if (standard_texts.size() != 2 || !has(standard_texts, "主窗口") ||
        !has(standard_texts, "对话框")) {
        return fail("pick_texts: 标准候选列表解析不符");
    }
    // 第二次读取命中缓存（指针稳定且不再扫描）。
    if (&libmeta::property_pick_texts(standard) != &standard.pick_texts) {
        return fail("pick_texts: 未缓存在 property.pick_texts");
    }

    // UD_PICK_SPEC_INT(1000)：值/说明成对交替。
    std::string pairs;
    for (const std::string_view item : {"0", "关闭", "1", "打开"}) {
        if (!append_gbk(pairs, item)) return fail("pick_texts: GBK 编码失败");
    }
    pairs.push_back('\0');
    libmeta::DataTypePropertyInfo spec;
    spec.ud_type = 1000;
    spec.pick = make_pick(pairs);
    const std::vector<std::string>& spec_texts =
        libmeta::property_pick_texts(spec);
    const std::vector<std::string> expected_spec = {"0", "关闭", "1", "打开"};
    if (spec_texts != expected_spec) {
        return fail("pick_texts: UD_PICK_SPEC_INT 成对解析不符");
    }

    // 无候选/不可读指针 → 空。
    libmeta::DataTypePropertyInfo empty;
    empty.ud_type = 1006;
    empty.pick = 0;
    if (!libmeta::property_pick_texts(empty).empty()) {
        return fail("pick_texts: pick=0 应返回空");
    }
    libmeta::DataTypePropertyInfo unreadable;
    unreadable.ud_type = 1006;
    unreadable.pick = 1;
    if (!libmeta::property_pick_texts(unreadable).empty()) {
        return fail("pick_texts: 不可读指针应返回空");
    }

    // 真实库：按钮 style/HorzAlign；窗口 border/pos；标签对齐。
    const auto load_type = [](const char* name) {
        return run_cli({"lib-info", "krnln", "--type", name, "--json"});
    };
    const auto find_property = [](const common::json::Value& root,
                                  std::string_view type_name,
                                  std::string_view property_name)
        -> const common::json::Value* {
        const common::json::Value* types = root.find("types");
        if (types == nullptr) return nullptr;
        for (const common::json::Value& type : types->items()) {
            const common::json::Value* name = type.find("name");
            if (name == nullptr || name->as_string() != type_name) continue;
            const common::json::Value* properties = type.find("properties");
            if (properties == nullptr) return nullptr;
            for (const common::json::Value& property : properties->items()) {
                const common::json::Value* property_name_value =
                    property.find("name");
                if (property_name_value != nullptr &&
                    property_name_value->as_string() == property_name) {
                    return &property;
                }
            }
        }
        return nullptr;
    };
    const auto pick_texts_of = [](const common::json::Value& property)
        -> const common::json::Value* { return property.find("pick_texts"); };

    auto button = load_type("按钮");
    if (button.code != 0) {
        return fail("pick_texts: lib-info --type 按钮 rc=" +
                    std::to_string(button.code));
    }
    auto button_json = common::json::parse(button.out);
    if (!button_json.ok()) return fail("pick_texts: 按钮 JSON 解析失败");
    const common::json::Value* style =
        find_property(button_json.value(), "按钮", "类型");
    const common::json::Value* style_texts =
        style == nullptr ? nullptr : pick_texts_of(*style);
    if (style_texts == nullptr || style_texts->items().size() < 2 ||
        style_texts->items()[0].as_string() != "通常" ||
        style_texts->items()[1].as_string() != "默认") {
        return fail("pick_texts: 按钮 类型 候选不是 通常/默认");
    }
    const common::json::Value* horz =
        find_property(button_json.value(), "按钮", "横向对齐方式");
    const common::json::Value* horz_texts =
        horz == nullptr ? nullptr : pick_texts_of(*horz);
    if (horz_texts == nullptr || horz_texts->items().size() != 3 ||
        horz_texts->items()[0].as_string() != "左边" ||
        horz_texts->items()[1].as_string() != "居中" ||
        horz_texts->items()[2].as_string() != "右边") {
        return fail("pick_texts: 按钮 横向对齐方式 候选不符");
    }
    const common::json::Value* caption =
        find_property(button_json.value(), "按钮", "标题");
    if (caption == nullptr || caption->find("pick_texts") != nullptr ||
        caption->find("pick_choices") != nullptr) {
        return fail("pick_texts: 无候选属性不应出现 pick_texts");
    }

    auto window = load_type("窗口");
    if (window.code != 0) return fail("pick_texts: --type 窗口 rc 非 0");
    auto window_json = common::json::parse(window.out);
    if (!window_json.ok()) return fail("pick_texts: 窗口 JSON 解析失败");
    const common::json::Value* border =
        find_property(window_json.value(), "窗口", "边框");
    const common::json::Value* border_texts =
        border == nullptr ? nullptr : pick_texts_of(*border);
    if (border_texts == nullptr ||
        border_texts->items()[0].as_string() != "无边框") {
        return fail("pick_texts: 窗口 边框 候选不符");
    }
    const common::json::Value* pos =
        find_property(window_json.value(), "窗口", "位置");
    const common::json::Value* pos_texts =
        pos == nullptr ? nullptr : pick_texts_of(*pos);
    if (pos_texts == nullptr ||
        pos_texts->items().back().as_string() != "最大化") {
        return fail("pick_texts: 窗口 位置 候选不符");
    }

    auto label = load_type("标签");
    if (label.code != 0) return fail("pick_texts: --type 标签 rc 非 0");
    auto label_json = common::json::parse(label.out);
    if (!label_json.ok()) return fail("pick_texts: 标签 JSON 解析失败");
    const common::json::Value* label_horz =
        find_property(label_json.value(), "标签", "横向对齐方式");
    const common::json::Value* label_texts =
        label_horz == nullptr ? nullptr : pick_texts_of(*label_horz);
    if (label_texts == nullptr ||
        label_texts->items()[0].as_string() != "左对齐") {
        return fail("pick_texts: 标签 横向对齐方式 候选不符");
    }

    // 文本详情展示候选；目录视图（--types/--commands）不输出候选。
    auto button_text = run_cli({"lib-info", "krnln", "--type", "按钮"});
    if (button_text.code != 0 ||
        button_text.out.find("pick_text=通常") == std::string::npos) {
        return fail("pick_texts: 文本详情未展示候选");
    }
    auto types_dir = run_cli({"lib-info", "krnln", "--types", "--json"});
    auto commands_dir = run_cli({"lib-info", "krnln", "--commands", "--json"});
    auto types_text = run_cli({"lib-info", "krnln", "--types"});
    for (const CliResult* result : {&types_dir, &commands_dir}) {
        if (result->code != 0 ||
            result->out.find("pick_texts") != std::string::npos ||
            result->out.find("pick_choices") != std::string::npos) {
            return fail("pick_texts: 目录视图不应输出候选文本");
        }
    }
    if (types_text.code != 0 ||
        types_text.out.find("pick_text") != std::string::npos) {
        return fail("pick_texts: --types 文本不应输出候选");
    }
    auto all = run_cli({"lib-info", "krnln", "--all", "--json"});
    if (all.code != 0 || all.out.find("\"pick_texts\"") == std::string::npos) {
        return fail("pick_texts: --all 应输出候选文本");
    }
    return {};
}

// ---------- B104：支持库 DllMain 初始化失败后的退出路径 ----------
//
// 实测 eFrame.fne 的 DllMain 返回 FALSE（LoadLibraryExW 报 error 1114）：
// 加载器跑完 DLL_PROCESS_DETACH 并卸载该模块后，本线程仍残留指向它的
// TLS/FLS 退出回调；进程正常退出时 ntdll 的 LdrShutdownProcess 会回调已
// 卸载代码 → 0xC0000005（崩溃地址 = eFrame 基址 + 0x18703）。
// ecxx 侧在 main 里按 libmeta::loader_exit_unsafe() 改用 TerminateProcess
// 结束进程（见 src/main.cpp）。
//
// 本用例在**子进程**里复现，避免把自测进程自身置于危险退出状态；
// eFrame.fne 不存在或在该环境里能正常加载时跳过。
Status test_b104_load_failure_exit() {
    wchar_t buffer[32768] = {};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, 32768);
    if (length == 0 || length >= 32768) {
        return fail("b104: GetModuleFileNameW 失败");
    }
    auto exe = common::wide_to_utf8(std::wstring_view(buffer, length));
    if (!exe.ok()) return exe.status();

    const std::string trigger = "D:\\e\\lib\\eFrame.fne";
    if (!common::path_exists(trigger)) return {};  // 环境缺库：跳过

    const auto crash_code = [](int code) {
        return static_cast<DWORD>(code) >= 0xC0000000ul;
    };
    const auto describe = [](int code) {
        char text[32] = {};
        std::snprintf(text, sizeof(text), "0x%08lX",
                      static_cast<unsigned long>(static_cast<DWORD>(code)));
        return std::string(text);
    };

    // 1) 文本输出：rc=3、诊断清晰、不能是崩溃码。
    int code = 0;
    std::string output;
    const Status ran =
        run_process_capture(exe.value(), {"lib-info", trigger}, code, output);
    if (!ran.ok()) return ran;
    if (crash_code(code)) {
        return fail("b104: lib-info 加载失败后崩溃，exit=" + describe(code));
    }
    if (code == 0) return {};  // 该环境里 eFrame 能正常加载：跳过
    if (code != 3) {
        return fail("b104: lib-info 期望 rc=3，实际 rc=" +
                    std::to_string(code) + ": " + output);
    }
    if (output.find("加载支持库失败") == std::string::npos) {
        return fail("b104: lib-info 缺少加载失败诊断: " + output);
    }

    // 2) --json：同样 rc=3、不崩溃、stdout 是合法 JSON。
    int json_code = 0;
    std::string json_output;
    const Status ran_json =
        run_process_capture(exe.value(), {"lib-info", trigger, "--json"},
                            json_code, json_output);
    if (!ran_json.ok()) return ran_json;
    if (crash_code(json_code)) {
        return fail("b104: lib-info --json 加载失败后崩溃，exit=" +
                    describe(json_code));
    }
    if (json_code == 0) return {};
    if (json_code != 3) {
        return fail("b104: lib-info --json 期望 rc=3，实际 rc=" +
                    std::to_string(json_code) + ": " + json_output);
    }
    const std::size_t brace = json_output.find('{');
    if (brace == std::string::npos) {
        return fail("b104: lib-info --json 未输出 JSON: " + json_output);
    }
    auto parsed = common::json::parse(json_output.substr(brace));
    if (!parsed.ok()) {
        return fail("b104: lib-info --json 输出不是合法 JSON: " +
                    parsed.status().to_string() + ": " + json_output);
    }
    const common::json::Value* ok = parsed.value().find("ok");
    if (ok == nullptr || ok->as_bool()) {
        return fail("b104: lib-info --json 失败结果缺少 ok=false");
    }
    return {};
}

// ---------- W7a2：text 适配层 / 移除 tools/libmeta 运行时依赖 ----------

W7A2Stats g_w7a2_stats;

std::uint32_t w7a2_find_command(const libmeta::LibMetadata& library,
                                std::string_view name) {
    for (std::uint32_t i = 0;
         i < static_cast<std::uint32_t>(library.command_count()); ++i) {
        const std::string* candidate = library.command_name(i);
        if (candidate != nullptr && *candidate == name) return i;
    }
    return 0xFFFFFFFFu;
}

Status test_w7a2_adapter() {
    libmeta::LibMetadataSet set;
    if (!set.load("krnln")) {
        return fail("w7a2 adapter: krnln 加载失败: " + set.warning);
    }
    const libmeta::LibMetadata* krnln = set.find("krnln");
    if (krnln == nullptr || !krnln->valid()) {
        return fail("w7a2 adapter: krnln 未进入集合");
    }
    if (krnln->command_count() != 688) {
        return fail("w7a2 adapter: krnln 命令数=" +
                    std::to_string(krnln->command_count()));
    }
    const libmeta::CommandInfo* add = krnln->command(19);
    if (add == nullptr || add->name != "相加" || add->eg_name != "add" ||
        add->reserved != 19 || add->ret_type != 0x80000000u ||
        add->arg_count != 2 || add->args.size() != 2 || add->is_member()) {
        return fail("w7a2 adapter: 命令 19 元数据不符");
    }
    const std::vector<libmeta::ArgInfo>* args = krnln->command_args(19);
    if (args == nullptr || args->size() != 2 || (*args)[0].name.empty()) {
        return fail("w7a2 adapter: 命令 19 参数表不符");
    }
    if (krnln->command_name(19) == nullptr ||
        *krnln->command_name(19) != "相加" ||
        krnln->command_eg_name(19) == nullptr ||
        *krnln->command_eg_name(19) != "add" ||
        krnln->command_reserved(19) != 19 ||
        krnln->command_return_type(19) != 0x80000000u ||
        krnln->command_arg_count(19) != 2) {
        return fail("w7a2 adapter: 标量查询与命令表不符");
    }
    if (krnln->type_name(0) == nullptr || krnln->constant_name(0) == nullptr) {
        return fail("w7a2 adapter: 类型/常量名查询为空");
    }
    if (krnln->command_name(99999) != nullptr ||
        krnln->type_name(99999) != nullptr ||
        krnln->constant_name(99999) != nullptr) {
        return fail("w7a2 adapter: 越界查询未返回空");
    }

    // 缺失库不失败，只累计 warning/missing（e2t 回退依据）。
    if (set.load("ecxx_w7a2_no_such_library")) {
        return fail("w7a2 adapter: 缺失库不应加载成功");
    }
    if (set.find("ecxx_w7a2_no_such_library") != nullptr ||
        set.missing != 1 || set.warning.empty()) {
        return fail("w7a2 adapter: 缺失库未记录 warning");
    }
    g_w7a2_stats.fallback += set.missing;

    const auto count_commands = [](const libmeta::LibMetadataSet& source) {
        std::size_t total = 0;
        for (const auto& item : source.libs) total += item.second.command_count();
        return total;
    };
    g_w7a2_stats.libs += set.loaded;
    g_w7a2_stats.commands += count_commands(set);

    // spec.fne：内置命令名表已删除，名字必须来自真实库。
    if (common::path_exists("D:\\e\\lib\\spec.fne")) {
        libmeta::LibMetadataSet spec_set;
        if (!spec_set.load("spec")) {
            return fail("w7a2 adapter: spec 加载失败: " + spec_set.warning);
        }
        const libmeta::LibMetadata* spec = spec_set.find("spec");
        if (spec == nullptr || spec->command_count() != 16) {
            return fail("w7a2 adapter: spec 命令数不符");
        }
        const std::uint32_t data_address =
            w7a2_find_command(*spec, "取变量数据地址");
        if (data_address == 0xFFFFFFFFu) {
            return fail("w7a2 adapter: spec 缺少 取变量数据地址");
        }
        for (const std::string_view name :
             {"置入代码", "取变量地址", "取子程序地址", "调试输出"}) {
            if (w7a2_find_command(*spec, name) == 0xFFFFFFFFu) {
                return fail("w7a2 adapter: spec 缺少 " + std::string(name));
            }
        }
        if (spec->command_eg_name(data_address) == nullptr) {
            return fail("w7a2 adapter: spec egName 查询为空");
        }
        g_w7a2_stats.libs += spec_set.loaded;
        g_w7a2_stats.commands += count_commands(spec_set);
    }
    return {};
}

Status test_w7a2_fallback_emit() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    model::ProgramSegment model;
    model::SupportLib krnln;
    krnln.short_name = "krnln";
    model.support_libs.push_back(krnln);
    model::SupportLib missing;
    missing.short_name = "ecxx_w7a2_missing";
    model.support_libs.push_back(missing);

    // lib=1 指向不存在的支持库、命令序号 5、Ref 无名字 → `短名:索引`。
    const ast::RefId call_ref =
        w13_add_ref(builder, ast::RefKind::Lib, 5, "", 1, true);
    const ast::StmtId call =
        w13_call(builder, call_ref, {}, ast::MemberStyle::Flat, 0);
    const ast::StmtId root =
        w13_root_block(builder, std::span<const ast::StmtId>(&call, 1));
    ast::Method method;
    method.name = builder.intern("测试");
    method.tag = 0x04000001u;
    method.body = root;
    program.methods.push_back(method);
    ast::Assembly assembly;
    assembly.name = builder.intern("main");
    assembly.tag = 0x09010000u;
    assembly.methods = {0, 1};
    program.assemblies.push_back(assembly);

    model::ResourceSegment resource;
    text::EmitTxtOptions options;
    options.meta.program_type = 1;
    options.meta.name = "fallback";
    auto emitted = text::emit_txt(program, model, resource, options);
    if (!emitted.ok()) {
        return fail("w7a2 fallback: emit_txt 失败: " +
                    emitted.status().to_string());
    }
    const text::TextFile* code =
        w13_find_file(emitted.value(), "代码/main.static.e.txt");
    if (code == nullptr) return fail("w7a2 fallback: 代码文件缺失");
    if (w13_file_text(*code).find("ecxx_w7a2_missing:5") ==
        std::string_view::npos) {
        return fail("w7a2 fallback: 未输出 短名:索引");
    }
    if (emitted.value().warning.find("ecxx_w7a2_missing") ==
        std::string::npos) {
        return fail("w7a2 fallback: 缺少缺失库 warning");
    }
    ++g_w7a2_stats.fallback;
    return {};
}

// e2t 0x23 渲染：库元数据可解析时输出 `#类型名.元素名`，否则保持
// `#类型<code>:<raw>` 无损回退。AST 手工构造（与 parse_e 同形态）。
std::string w7a2_emit_typeenum_code(
    const std::vector<std::string>& libraries, bool& ok) {
    ok = false;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    model::ProgramSegment model;
    for (const std::string& name : libraries) {
        model::SupportLib library;
        library.short_name = name;
        model.support_libs.push_back(std::move(library));
    }

    ast::Ref enum_ref;
    enum_ref.kind = ast::RefKind::TypeEnum;
    enum_ref.tag = 0x00060002u;
    enum_ref.lib = 5;
    enum_ref.bound = 1;
    const ast::RefId ref_id = builder.add_ref(enum_ref);
    ast::Expr literal;
    literal.kind = ast::ExprKind::Literal;
    literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::TypeEnum);
    literal.ref = ref_id;
    literal.u32b = 1;  // 类型下标 0 基
    literal.u32c = 6;  // 原始元素字段（1 基）
    const ast::ExprId arg = builder.add_expr(literal);

    const ast::RefId call_ref =
        w13_add_ref(builder, ast::RefKind::Lib, 0, "", 0, true);
    const ast::StmtId call = w13_call(
        builder, call_ref, std::span<const ast::ExprId>(&arg, 1),
        ast::MemberStyle::Flat, 0);
    const ast::StmtId root =
        w13_root_block(builder, std::span<const ast::StmtId>(&call, 1));

    ast::Method method;
    method.name = builder.intern("测试");
    method.tag = 0x04000001u;
    method.body = root;
    program.methods.push_back(method);
    ast::Assembly assembly;
    assembly.name = builder.intern("main");
    assembly.tag = 0x09010000u;
    assembly.methods = {0, 1};
    program.assemblies.push_back(assembly);

    model::ResourceSegment resource;
    text::EmitTxtOptions options;
    options.meta.program_type = 1;
    options.meta.name = "typeenum";
    auto emitted = text::emit_txt(program, model, resource, options);
    if (!emitted.ok()) return {};
    const text::TextFile* code =
        w13_find_file(emitted.value(), "代码/main.static.e.txt");
    if (code == nullptr) return {};
    ok = true;
    return std::string(w13_file_text(*code));
}

// eGrid 元素型类型：`#类型00060002:6`（库 5/类型 1/元素 5）应渲染为
// t2e 可反解的可读名 `#表格常量.文本型`。
Status test_emit_typeenum_named_element() {
    if (!libmeta::load_library("eGrid").ok()) return {};  // 本机缺库跳过
    bool ok = false;
    const std::string code = w7a2_emit_typeenum_code(
        {"krnln", "eDB", "iext", "eAPI", "spec", "eGrid"}, ok);
    if (!ok) return fail("typeenum named: emit_txt 失败");
    if (code.find("#表格常量.文本型") == std::string::npos) {
        return fail("typeenum named: 缺少可读名\n--- 实际文本 ---\n" + code);
    }
    if (code.find("#类型") != std::string::npos) {
        return fail("typeenum named: 仍输出无损回退\n--- 实际文本 ---\n" +
                    code);
    }
    return {};
}

// 支持库表里没有 eGrid（或元数据缺失）：必须保持无损回退格式。
Status test_emit_typeenum_fallback() {
    bool ok = false;
    const std::string code =
        w7a2_emit_typeenum_code({"krnln"}, ok);
    if (!ok) return fail("typeenum fallback: emit_txt 失败");
    if (code.find("#类型00060002:6") == std::string::npos) {
        return fail("typeenum fallback: 缺少无损格式\n--- 实际文本 ---\n" +
                    code);
    }
    return {};
}

Status test_w7a2_without_tools_json() {
    const std::string root = w13b_repo_root();
    const std::string source_dir =
        common::path_join(root, common::path_join("tools", "libmeta"));
    if (!common::path_exists(source_dir)) return {};

    const std::string disabled_dir =
        source_dir + ".w7a2_off_" +
        std::to_string(static_cast<unsigned long>(GetCurrentProcessId())) +
        "_" + std::to_string(static_cast<unsigned long>(GetTickCount()));
    struct RenameGuard {
        std::string source;
        std::string disabled;
        bool active = false;
        ~RenameGuard() {
            if (!active) return;
            auto from = common::utf8_to_wide(disabled);
            auto to = common::utf8_to_wide(source);
            if (!from.ok() || !to.ok()) return;
            std::error_code error;
            std::filesystem::rename(
                std::filesystem::path(from.value()),
                std::filesystem::path(to.value()), error);
        }
    } guard{source_dir, disabled_dir, true};
    {
        auto from = common::utf8_to_wide(source_dir);
        auto to = common::utf8_to_wide(disabled_dir);
        if (!from.ok() || !to.ok()) return fail("w7a2 no-tools: 路径编码失败");
        std::error_code error;
        std::filesystem::rename(std::filesystem::path(from.value()),
                                std::filesystem::path(to.value()), error);
        if (error) {
            guard.active = false;
            return fail("w7a2 no-tools: 临时改名失败");
        }
    }

    // parse-txt 仍工作（命令名查询来自 .fne）。
    {
        auto parsed = run_cli({"parse-txt", w13b_probe_path(root, "01_empty_a")});
        ++g_w7a2_stats.cli_checks;
        if (parsed.code != 0) {
            return fail("w7a2 no-tools: parse-txt rc=" +
                        std::to_string(parsed.code) + " " + parsed.err);
        }
    }

    // e2t console 仍输出正确命令名。
    std::string input;
    const std::string desktop = w9_desktop_root();
    if (!desktop.empty()) {
        const std::string candidate =
            common::path_join(common::path_join(desktop, "test2"), "console.e");
        if (common::path_exists(candidate)) input = candidate;
    }
    if (!input.empty()) {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) return fail("w7a2 no-tools: 无法创建临时目录");
        const std::string output = common::path_join(directory, "out");
        auto result = run_cli({"e2t", input, output});
        ++g_w7a2_stats.cli_checks;
        std::string code_text;
        auto code_bytes = common::read_all(
            common::path_join(output, common::path_join(
                                          "代码", "程序集1.static.e.txt")));
        if (code_bytes.ok()) {
            code_text.assign(
                reinterpret_cast<const char*>(code_bytes.value().data()),
                code_bytes.value().size());
        }
        remove_directory_tree(directory);
        if (result.code != 0) {
            return fail("w7a2 no-tools: e2t rc=" +
                        std::to_string(result.code) + " " + result.err);
        }
        if (code_text.find("标准输出") == std::string::npos) {
            return fail("w7a2 no-tools: e2t 命令名未从 .fne 解析");
        }
    }
    return {};
}

// ---------- C9-1：`.e` 库表声明前置校验 ----------
//
// `.e` 0x300 库表声明的 GUID/版本/命令数上限参与 libmeta 加载校验：
// 缺库/GUID/版本/命令数不符在 bind/codegen 前硬失败，所有编译模式一致。
// 本机 `rocket_support` 已升级为 2.9.4/681，2.9/625 的旧错配样本不再
// 存在，这里用合成 `.e` 复现同类声明（krnln/spec 恒可用）。

namespace {

constexpr std::string_view kC9SpecGuid = "A512548E76954B6E92C21055517615B0";

// 合成带库表声明的 `.e`（FromTxt 通路）：_启动子程序 直接返回 0。
Status c9_write_declared_e(
    const std::string& path,
    const std::vector<writer::SupportLibraryDescriptor>& libraries) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    for (const writer::SupportLibraryDescriptor& library : libraries) {
        if (!library.short_name.empty()) {
            program.libraries.push_back(builder.intern(library.short_name));
        }
    }

    ast::Expr zero;
    zero.kind = ast::ExprKind::Literal;
    zero.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
    zero.value = 0;
    const ast::ExprId zero_id = builder.add_expr(zero);

    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    ret.expr_a = zero_id;
    const ast::StmtId ret_id = builder.add_stmt(ret);

    ast::Stmt root;
    root.kind = ast::StmtKind::Block;
    root.kids = builder.add_stmt_children(std::span<const ast::StmtId>(
        &ret_id, 1));
    const ast::StmtId body_id = builder.add_stmt(root);

    ast::Method method;
    method.name = builder.intern("_启动子程序");
    method.tag = 0x04010001u;
    method.owner = 0x09010001u;
    method.ret_type = 0x80000301u;
    method.body = body_id;
    method.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(method);

    ast::Assembly assembly;
    assembly.name = builder.intern("main");
    assembly.tag = 0x09010001u;
    assembly.methods = ast::Range{0, 1};
    program.assemblies.push_back(assembly);

    writer::FromTxtMeta meta;
    meta.program_type = 1;
    meta.name = "c9_decl";
    meta.support_libraries = libraries;

    writer::ContainerWriteRequest request;
    request.program = &program;
    request.from_txt = &meta;
    auto written = writer::write_container(request);
    if (!written.ok()) return written.status();
    const std::vector<std::uint8_t>& bytes = written.value();
    return common::write_all(path, std::span<const std::uint8_t>(bytes));
}

writer::SupportLibraryDescriptor c9_krnln_descriptor() {
    writer::SupportLibraryDescriptor library;
    library.short_name = "krnln";
    library.guid = "d09f2340818511d396f6aaf844c7e325";
    library.major = "5";
    library.minor = "7";
    library.display_name = "系统核心支持库";
    return library;
}

codegen::SupportLibDeclaration c9_spec_declaration() {
    codegen::SupportLibDeclaration declaration;
    declaration.short_name = "spec";
    declaration.guid = std::string(kC9SpecGuid);
    declaration.major = 3;
    declaration.minor = 1;
    return declaration;
}

std::string c9_lib_error(const std::string& declared_short_name,
                         std::string_view guid, std::int32_t major,
                         std::int32_t minor, std::uint32_t limit) {
    std::vector<codegen::SupportLibDeclaration> declarations;
    codegen::SupportLibDeclaration declaration;
    declaration.short_name = declared_short_name;
    declaration.guid = std::string(guid);
    declaration.major = major;
    declaration.minor = minor;
    declaration.command_count_limit = limit;
    declarations.push_back(std::move(declaration));
    auto libraries = codegen::load_static_libraries(
        {"krnln", declared_short_name}, ".",
        "D:\\e\\static_lib", true,
        std::span<const codegen::SupportLibDeclaration>(declarations));
    return libraries.ok() ? std::string() : libraries.status().to_string();
}

}  // namespace

Status test_c9_decl_command_limit_overflow() {
    if (!common::path_exists("D:\\e\\lib\\spec.fne")) return {};
    const std::string message =
        c9_lib_error("spec", kC9SpecGuid, 3, 1, 17);
    if (message.empty()) {
        return fail("c9_decl_command_limit: 声明 17 > 实际 16 应硬失败");
    }
    for (const std::string_view expected :
         {"支持库 \"spec\"", "声明 3.1/17", "命令数 16"}) {
        if (message.find(expected) == std::string::npos) {
            return fail("c9_decl_command_limit: 诊断缺少 " +
                        std::string(expected) + ": " + message);
        }
    }
    return {};
}

Status test_c9_decl_guid_mismatch() {
    if (!common::path_exists("D:\\e\\lib\\spec.fne")) return {};
    const std::string message =
        c9_lib_error("spec", "00000000000000000000000000000000", 3, 1, 0);
    if (message.empty()) {
        return fail("c9_decl_guid: GUID 不符应硬失败");
    }
    if (message.find("GUID 不匹配") == std::string::npos ||
        message.find("spec") == std::string::npos) {
        return fail("c9_decl_guid: 诊断不符: " + message);
    }
    return {};
}

Status test_c9_decl_version_mismatch() {
    if (!common::path_exists("D:\\e\\lib\\spec.fne")) return {};
    const std::string message = c9_lib_error("spec", kC9SpecGuid, 9, 9, 0);
    if (message.empty()) {
        return fail("c9_decl_version: 声明版本不符应硬失败");
    }
    if (message.find("版本不匹配") == std::string::npos ||
        message.find("9.9") == std::string::npos) {
        return fail("c9_decl_version: 诊断不符: " + message);
    }
    return {};
}

Status test_c9_decl_older_version_ok() {
    if (!common::path_exists("D:\\e\\lib\\spec.fne")) return {};
    // C9-1 后续修正：声明旧版本按向后兼容放行（ECL 实测接受 5.3 对 5.7，
    // 大量历史 `.e` 声明旧版 krnln）。只有声明版本高于安装版本才硬失败。
    const std::string message = c9_lib_error("spec", kC9SpecGuid, 0, 0, 0);
    if (!message.empty()) {
        return fail("c9_decl_older_version: 旧版本声明不应失败: " + message);
    }
    return {};
}

Status test_c9_decl_zero_limit_ok() {
    if (!common::path_exists("D:\\e\\lib\\spec.fne")) return {};
    // 声明 0 = 无上限（ECL 实测 2.9/0 可加载）；恰好等于实际命令数也通过；
    // GUID 的 `{}`/`-`/大小写形态差异不构成不符。
    for (int variant = 0; variant < 3; ++variant) {
        codegen::SupportLibDeclaration declaration = c9_spec_declaration();
        if (variant == 1) declaration.command_count_limit = 16;
        if (variant == 2) {
            declaration.guid = "a512548e-7695-4b6e-92c2-1055517615b0";
        }
        std::vector<codegen::SupportLibDeclaration> declarations;
        declarations.push_back(declaration);
        auto libraries = codegen::load_static_libraries(
            {"krnln", "spec"}, ".", "D:\\e\\static_lib", true,
            std::span<const codegen::SupportLibDeclaration>(declarations));
        if (!libraries.ok()) {
            return fail("c9_decl_zero_limit: variant=" +
                        std::to_string(variant) + " 应通过: " +
                        libraries.status().to_string());
        }
        bool found = false;
        for (const codegen::StaticLibraryInfo& library :
             libraries.value().libraries) {
            if (library.short_name != "spec") continue;
            found = true;
            if (!library.metadata_loaded ||
                library.guid != std::string(kC9SpecGuid) ||
                library.major != 3 || library.minor != 1) {
                return fail("c9_decl_zero_limit: spec 元数据不符");
            }
        }
        if (!found) return fail("c9_decl_zero_limit: 缺少 spec");
    }
    return {};
}

Status test_c9_decl_cli_modes_hard_error() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("c9_decl_modes: 临时目录失败");
    writer::SupportLibraryDescriptor krnln = c9_krnln_descriptor();
    krnln.guid = "00000000000000000000000000000000";
    const std::string e_path =
        common::path_join(directory, "decl_guid.e");
    Status status = c9_write_declared_e(e_path, {krnln});
    if (!status.ok()) {
        remove_directory_tree(directory);
        return fail("c9_decl_modes: 写 .e 失败: " + status.to_string());
    }
    // 普通（exe/--dynamic）/--independent/--static/--epk-dispatch 都必须
    // 在 bind/codegen 前非 0 退出，且给出声明校验诊断。
    const std::vector<std::vector<std::string>> modes = {
        {}, {"--dynamic"}, {"--independent"}, {"--static"},
        {"--epk-dispatch"}};
    for (std::size_t i = 0; i < modes.size(); ++i) {
        std::vector<std::string> args = {"exe"};
        args.insert(args.end(), modes[i].begin(), modes[i].end());
        args.push_back(e_path);
        args.push_back(common::path_join(
            directory, "decl_guid_" + std::to_string(i) + ".exe"));
        const CliResult result = run_cli(args);
        const std::string label =
            modes[i].empty() ? std::string("exe") : modes[i].front();
        if (result.code == 0) {
            remove_directory_tree(directory);
            return fail("c9_decl_modes: " + label + " 不应成功（GUID 不符）");
        }
        if (result.err.find("GUID 不匹配") == std::string::npos) {
            remove_directory_tree(directory);
            return fail("c9_decl_modes: " + label + " 缺少诊断: " +
                        result.err);
        }
    }
    remove_directory_tree(directory);
    return {};
}

Status test_c9_decl_cli_command_limit_message() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("c9_decl_limit_cli: 临时目录失败");
    // 复现“声明 X.Y/N、实际 A.B.C/M”的诊断格式（rocket 2.9/625 同类）。
    writer::SupportLibraryDescriptor krnln = c9_krnln_descriptor();
    krnln.command_count_limit = 9999;
    const std::string e_path =
        common::path_join(directory, "decl_limit.e");
    Status status = c9_write_declared_e(e_path, {krnln});
    if (status.ok()) {
        const CliResult result = run_cli(
            {"exe", e_path, common::path_join(directory, "decl_limit.exe")});
        if (result.code == 0) {
            status = fail("c9_decl_limit_cli: 声明 9999 > 实际命令数不应成功");
        } else {
            for (const std::string_view expected :
                 {"声明 5.7/9999", "命令数 688"}) {
                if (result.err.find(expected) == std::string::npos) {
                    status = fail("c9_decl_limit_cli: 诊断缺少 " +
                                  std::string(expected) + ": " + result.err);
                    break;
                }
            }
        }
    } else {
        status = fail("c9_decl_limit_cli: 写 .e 失败: " + status.to_string());
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- 测试注册表 ----------
constexpr TestCase kW7A1Tests[] = {
    {"pointer_size", TestGroup::kLibmeta, &test_w7a1_pointer_size},
    {"krnln", TestGroup::kLibmeta, &test_w7a1_krnln},
    {"spec", TestGroup::kLibmeta, &test_w7a1_spec},
    {"errors", TestGroup::kLibmeta, &test_w7a1_errors},
    {"cache", TestGroup::kLibmeta, &test_w7a1_cache},
    {"cli", TestGroup::kLibmeta, &test_w7a1_cli},
    {"pick_texts", TestGroup::kLibmeta, &test_w7a1_pick_texts},
    // B104：DllMain 初始化失败（error 1114）后进程必须干净退出；子进程
    // 复现 eFrame.fne，缺库或可正常加载时跳过。
    {"b104_load_failure_exit", TestGroup::kLibmeta,
     &test_b104_load_failure_exit, true},
};

constexpr TestCase kW7A2Tests[] = {
    {"adapter", TestGroup::kLibmeta, &test_w7a2_adapter},
    {"fallback_emit", TestGroup::kLibmeta, &test_w7a2_fallback_emit},
    // e2t 0x23：优先可读名，元数据缺失时无损回退。
    {"typeenum_named_element", TestGroup::kEmit,
     &test_emit_typeenum_named_element},
    {"typeenum_fallback", TestGroup::kEmit, &test_emit_typeenum_fallback},
    {"without_tools_json", TestGroup::kLibmeta, &test_w7a2_without_tools_json},
};

constexpr TestCase kW22A1Tests[] = {
    {"sha256", TestGroup::kCodegen, &test_w22a1_sha256},
    {"static_missing", TestGroup::kCodegen,
     &test_w22a1_static_mode_rejects_fne_only},
    {"asset_roundtrip", TestGroup::kCodegen, &test_w22a1_asset_roundtrip},
    // C9-1：`.e` 库表声明（GUID/版本/命令数上限）前置硬校验。
    {"c9_decl_command_limit", TestGroup::kCodegen,
     &test_c9_decl_command_limit_overflow},
    {"c9_decl_guid", TestGroup::kCodegen, &test_c9_decl_guid_mismatch},
    {"c9_decl_version", TestGroup::kCodegen, &test_c9_decl_version_mismatch},
    {"c9_decl_older_version", TestGroup::kCodegen,
     &test_c9_decl_older_version_ok},
    {"c9_decl_zero_limit", TestGroup::kCodegen, &test_c9_decl_zero_limit_ok},
    {"c9_decl_cli_modes", TestGroup::kCodegen,
     &test_c9_decl_cli_modes_hard_error},
    {"c9_decl_limit_cli", TestGroup::kCodegen,
     &test_c9_decl_cli_command_limit_message},
};
void RegisterLibmetaTests(TestRegistry& registry) {
    registry.add("W7A1", kW7A1Tests);
    registry.add("W7A2", kW7A2Tests);
}
void RegisterW22A1Tests(TestRegistry& registry) {
    registry.add("W22A1", kW22A1Tests);
}

}  // namespace detail
}  // namespace ecxx::cli
