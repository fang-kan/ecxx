// ecxx — `new`：无交互、确定性地生成最小文本工程脚手架（B102）
//
// 只写文本工程源文件（配置 + 代码/*.e.txt + 窗口/*.form.json + README.md），
// 不建 AST、不写 `.e`、不读支持库、不编译、不运行、不联网、不读时间/随机数。
// 设计见 docs/reference/b102-new-project.md。
#include "cli/cli_internal.h"

#include "text/resource_manifest.h"

#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::cli {
namespace {

namespace fs = std::filesystem;

enum class ProjectType { kConsole, kWindow, kDll, kModule, kExample, kImage };

std::string_view type_name(ProjectType type) {
    switch (type) {
        case ProjectType::kConsole: return "console";
        case ProjectType::kWindow: return "window";
        case ProjectType::kDll: return "dll";
        case ProjectType::kModule: return "module";
        case ProjectType::kExample: return "example";
        case ProjectType::kImage: return "image";
    }
    return "console";
}

std::string_view type_name_cn(ProjectType type) {
    switch (type) {
        case ProjectType::kConsole: return "控制台";
        case ProjectType::kWindow: return "窗口";
        case ProjectType::kDll: return "动态链接库";
        case ProjectType::kModule: return "易模块";
        case ProjectType::kExample: return "控制台示例";
        case ProjectType::kImage: return "窗口图片示例";
    }
    return "控制台";
}

int program_type(ProjectType type) {
    switch (type) {
        case ProjectType::kConsole: return 1;
        case ProjectType::kWindow: return 0;
        case ProjectType::kDll: return 2;
        case ProjectType::kModule: return 1000;
        case ProjectType::kExample: return 1;
        case ProjectType::kImage: return 0;
    }
    return 1;
}

std::string_view type_description(ProjectType type) {
    switch (type) {
        case ProjectType::kConsole: return "ecxx new 最小控制台工程";
        case ProjectType::kWindow: return "ecxx new 最小窗口工程";
        case ProjectType::kDll: return "ecxx new 最小 DLL 工程";
        case ProjectType::kModule: return "ecxx new 最小易模块工程";
        case ProjectType::kExample:
            return "ecxx new 语法示例控制台工程（全局变量/常量/自定义类型/"
                   "内存指针/内联汇编/类）";
        case ProjectType::kImage:
            return "ecxx new 窗口图片外置示例工程（资源/窗口资源/ + @img_ 引用）";
    }
    return "ecxx new 最小控制台工程";
}

struct NewOptions {
    std::string root;
    ProjectType type = ProjectType::kConsole;
    std::string name;
    bool force = false;
    bool no_doc = false;
    bool json = false;
};

struct GeneratedFile {
    std::string relative;  // `/` 分隔
    std::string role;      // config/code/window-form/readme
    std::string content;   // UTF-8 无 BOM、LF
};

struct NewPlan {
    NewOptions options;
    std::string root_absolute;
    std::string root_relative;
    std::string name;
    std::string file_stem;
    std::vector<GeneratedFile> files;  // 按 relative 字节序排序
    std::vector<std::string> directories;
};

struct NewError {
    std::string code;
    std::string message;
    int exit_code = 0;

    explicit operator bool() const { return exit_code != 0; }
};

NewError make_error(std::string code, std::string message, int exit_code) {
    NewError error;
    error.code = std::move(code);
    error.message = std::move(message);
    error.exit_code = exit_code;
    return error;
}

// ---------- 路径工具 ----------

bool path_to_native(std::string_view utf8, fs::path& out) {
    auto wide = common::utf8_to_wide(utf8);
    if (!wide.ok()) return false;
    out = fs::path(wide.value());
    return true;
}

std::string slash_to_backslash(std::string_view text) {
    std::string result(text);
    for (char& ch : result) {
        if (ch == '/') ch = '\\';
    }
    return result;
}

std::string backslash_to_slash(std::string_view text) {
    std::string result(text);
    for (char& ch : result) {
        if (ch == '\\') ch = '/';
    }
    return result;
}

// 相对当前工作目录、使用 `/`；跨盘等无法表示时回退绝对路径。
std::string relative_to_cwd(std::string_view absolute_utf8) {
    fs::path absolute;
    if (!path_to_native(absolute_utf8, absolute)) {
        return backslash_to_slash(absolute_utf8);
    }
    std::error_code error;
    const fs::path cwd = fs::current_path(error);
    if (error) return backslash_to_slash(absolute_utf8);
    const fs::path relative = absolute.lexically_relative(cwd);
    if (relative.empty()) return backslash_to_slash(absolute_utf8);
    return relative.generic_string();
}

// 目录名；`.`、根目录等无 basename 时返回 `project`。
std::string default_project_name(std::string_view root) {
    // 去掉尾部路径分隔符（`tmp/hello/` 的目录名仍是 hello）。
    std::string_view trimmed = root;
    while (trimmed.size() > 1 && (trimmed.back() == '/' || trimmed.back() == '\\')) {
        trimmed.remove_suffix(1);
    }
    const bool is_root = trimmed == "/" || trimmed == "\\" ||
                         (trimmed.size() == 2 && trimmed[1] == ':') ||
                         (trimmed.size() == 3 && trimmed[1] == ':' &&
                          (trimmed[2] == '/' || trimmed[2] == '\\'));
    fs::path path;
    if (!is_root && !trimmed.empty() && path_to_native(trimmed, path)) {
        const std::wstring filename = path.filename().wstring();
        if (!filename.empty() && filename != L"." && filename != L"..") {
            auto utf8 = common::wide_to_utf8(filename);
            if (utf8.ok() && !utf8.value().empty()) return utf8.take();
        }
    }
    return "project";
}

// 建议输出文件名：把非法/控制字符替换为 `_`，去掉首尾空格与点，空则 project。
std::string sanitize_file_stem(std::string_view name) {
    std::string result;
    result.reserve(name.size());
    for (const char ch : name) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte < 0x20 || byte == 0x7F || ch == '\\' || ch == '/' ||
            ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' ||
            ch == '>' || ch == '|') {
            result.push_back('_');
        } else {
            result.push_back(ch);
        }
    }
    while (!result.empty() &&
           (result.front() == ' ' || result.front() == '.')) {
        result.erase(result.begin());
    }
    while (!result.empty() &&
           (result.back() == ' ' || result.back() == '.')) {
        result.pop_back();
    }
    return result.empty() ? std::string("project") : result;
}

bool directory_is_empty(const fs::path& path, std::error_code& error) {
    fs::directory_iterator it(path, error);
    if (error) return false;
    return it == fs::directory_iterator();
}

bool path_is_regular_file(const fs::path& path) {
    std::error_code error;
    return fs::is_regular_file(path, error) && !error;
}

bool path_is_directory(const fs::path& path) {
    std::error_code error;
    return fs::is_directory(path, error) && !error;
}

// ---------- 参数解析 ----------

struct ParseOutcome {
    NewOptions options;
    NewError error;
};

ParseOutcome parse_new_arguments(std::span<const std::string_view> args) {
    ParseOutcome outcome;
    NewOptions& options = outcome.options;
    bool have_positional = false;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string_view argument = args[i];
        if (argument == "--json") {
            options.json = true;
        } else if (argument == "--force") {
            options.force = true;
        } else if (argument == "--no-doc") {
            options.no_doc = true;
        } else if (argument == "--type" || argument == "--name") {
            const bool is_type = argument == "--type";
            // 值不能是另一个已知选项：`--name --json` 视为缺值。
            const auto is_known_option = [](std::string_view value) {
                return value == "--json" || value == "--force" ||
                       value == "--no-doc" || value == "--type" ||
                       value == "--name";
            };
            if (i + 1 >= args.size() || is_known_option(args[i + 1]) ||
                args[i + 1].empty()) {
                outcome.error = make_error(
                    "NEW_BAD_ARGUMENT",
                    std::string(argument) + " 需要一个值", 2);
                return outcome;
            }
            const std::string_view value = args[++i];
            if (is_type) {
                if (value == "console") {
                    options.type = ProjectType::kConsole;
                } else if (value == "window") {
                    options.type = ProjectType::kWindow;
                } else if (value == "dll") {
                    options.type = ProjectType::kDll;
                } else if (value == "module") {
                    options.type = ProjectType::kModule;
                } else if (value == "example") {
                    options.type = ProjectType::kExample;
                } else if (value == "image") {
                    options.type = ProjectType::kImage;
                } else {
                    outcome.error = make_error(
                        "NEW_UNKNOWN_TYPE",
                        "未知工程类型「" + std::string(value) +
                            "」（可选 console|window|dll|module|example|image）",
                        2);
                    return outcome;
                }
            } else {
                if (value.empty()) {
                    outcome.error = make_error(
                        "NEW_BAD_ARGUMENT", "--name 需要一个值", 2);
                    return outcome;
                }
                options.name = std::string(value);
            }
        } else if (!argument.empty() && argument.front() == '-') {
            outcome.error = make_error(
                "NEW_BAD_ARGUMENT",
                "未知选项「" + std::string(argument) + "」", 2);
            return outcome;
        } else if (!have_positional) {
            options.root = std::string(argument);
            have_positional = true;
        } else {
            outcome.error = make_error(
                "NEW_BAD_ARGUMENT",
                "多余的位置参数「" + std::string(argument) + "」", 2);
            return outcome;
        }
    }
    if (!have_positional) {
        outcome.error = make_error("NEW_BAD_ARGUMENT", "缺少目标目录", 2);
    }
    return outcome;
}

// ---------- 模板 ----------

std::string make_config_json(ProjectType type, std::string_view name) {
    using common::json::Value;
    Value root = Value::object();
    root.set("程序类型", Value::integer(program_type(type)));
    root.set("名称", Value::string(std::string(name)));
    root.set("作者", Value::string(""));
    root.set("描述", Value::string(std::string(type_description(type))));
    Value version = Value::object();
    version.set("主版本", Value::integer(1));
    version.set("次版本", Value::integer(0));
    root.set("版本", std::move(version));
    Value libraries = Value::array();
    libraries.push(Value::string("krnln"));
    if (type == ProjectType::kExample) {
        // 示例同时演示 spec 的 申请内存/释放内存/取变量数据地址。
        libraries.push(Value::string("spec"));
    }
    root.set("支持库", std::move(libraries));
    root.set("模块", Value::array());
    return common::json::serialize(root, 4);  // 末尾无换行（与 e2t 一致）
}

// ---------- 示例文本资源（所有 --type 共用） ----------
//
// 脚手架生成一个真实存在的文本资源，并同时写清单条目与 `.常量` 声明，保证
// `ecxx check`/`t2e` 不出现“资源/ 下未引用文件”的孤立告警。
constexpr std::string_view kSampleResourceName = "说明";
constexpr std::string_view kSampleResourceRelative = "资源/说明.txt";
constexpr std::string_view kSampleResourceText =
    "本文件是 ecxx new 生成的资源示例。\n"
    "修改后请同步 资源.desc.json 的 size/sha256，并在 常量.e.txt 中引用。\n";

std::string make_resource_manifest_json() {
    using common::json::Value;
    Value root = Value::object();
    root.set("schema", Value::string("ecxx-resources/1"));
    Value resources = Value::object();
    Value entry = Value::object();
    entry.set("file", Value::string(std::string(kSampleResourceRelative)));
    entry.set("kind", Value::string("text"));
    entry.set("type", Value::string("text/plain"));
    entry.set(
        "size",
        Value::integer(static_cast<std::int64_t>(kSampleResourceText.size())));
    entry.set("sha256", Value::string(text::lowercase_hex(
                            common::sha256_upper_hex(kSampleResourceText))));
    entry.set("encoding", Value::string("utf-8"));
    entry.set("public", Value::boolean(false));
    entry.set("remark", Value::string("脚手架示例资源"));
    resources.set(std::string(kSampleResourceName), std::move(entry));
    root.set("resources", std::move(resources));
    return common::json::serialize(root, 4);  // 末尾无换行
}

// 资源常量声明；example 另含普通常量示例。
std::string make_constants_file(bool with_example_declarations) {
    std::string text = ".版本 2\n\n";
    if (with_example_declarations) {
        text +=
            "' 常量：定义后不可修改；文本工程里值一律写成带引号的字符串。\n"
            "' 写法：.常量 名, \"值\"[, 公开][, 备注]\n"
            ".常量 问候语, \"你好，ecxx 示例！\"\n"
            ".常量 缓冲区大小, \"16\"\n";
    }
    text +=
        "' 资源常量：清单 资源/资源.desc.json 的「说明」指向 资源/说明.txt。\n"
        ".常量 说明, \"<文本长度: ";
    text += std::to_string(kSampleResourceText.size());
    text += ">\"\n";
    return text;
}

std::string make_console_main() {
    return R"(.版本 2
.支持库 krnln

.程序集 main

.子程序 _启动子程序, 整数型
    标准输出 (, “你好，ecxx！” ＋ 字符 (10))
    返回 (0)
)";
}

std::string make_window_main() {
    // 窗口工程入口二选一：脚手架只保留 `_启动窗口` 自动启动，因此本文件
    // 不再有 `_启动子程序`，只放一个非入口辅助子程序（初始化放在
    // `_启动窗口_创建完毕`）。
    return R"(.版本 2
.支持库 krnln

.程序集 程序集1

.子程序 主程序初始化
)";
}

std::string make_window_assembly() {
    return R"(.版本 2
.支持库 krnln

.程序集 窗口程序集_启动窗口

.子程序 _启动窗口_创建完毕

.子程序 _按钮1_被单击
    信息框 (“按钮被单击”, 0, , _启动窗口)
)";
}

std::string make_image_window_assembly() {
    return R"(.版本 2
.支持库 krnln

.程序集 窗口程序集_启动窗口

.子程序 _启动窗口_创建完毕
)";
}

// ---------- 窗口图片外置示例（--type image） ----------
//
// 内置 16×16 PNG（蓝底白框 + 黄色对角线），不依赖外部文件；id 按 P0 规则
// 运行时计算：`img_` + SHA-256(原始字节) 前 16 位小写 hex，保证 form.json
// 的 `@id` 与文件名一致。
constexpr std::uint8_t kImagePng[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D,
    0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x10,
    0x08, 0x02, 0x00, 0x00, 0x00, 0x90, 0x91, 0x68, 0x36, 0x00, 0x00, 0x00,
    0x4C, 0x49, 0x44, 0x41, 0x54, 0x78, 0xDA, 0xA5, 0xD2, 0xC1, 0x0D, 0x00,
    0x20, 0x08, 0x03, 0x40, 0xC6, 0x71, 0x26, 0x27, 0x66, 0x2B, 0x8D, 0x31,
    0x31, 0x8A, 0x40, 0x41, 0x9B, 0x7E, 0xFA, 0xB8, 0x5F, 0xA9, 0x25, 0x43,
    0xAF, 0x80, 0xA9, 0x54, 0xF6, 0x7B, 0x80, 0xB1, 0x91, 0x91, 0x00, 0x1A,
    0x05, 0xF8, 0x46, 0x07, 0x8E, 0x31, 0x81, 0x65, 0x3C, 0xA0, 0x1A, 0x00,
    0x6E, 0x83, 0x81, 0x30, 0x21, 0xB0, 0x9B, 0x28, 0x58, 0x26, 0x01, 0xA6,
    0xF9, 0x3C, 0x5F, 0x38, 0x1D, 0x9F, 0x0F, 0x0E, 0x4B, 0x87, 0x41, 0xB3,
    0xE2, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60,
    0x82,
};

std::span<const std::uint8_t> embedded_image_bytes() {
    return std::span<const std::uint8_t>(kImagePng, sizeof(kImagePng));
}

// 与 P0 e2t 相同的 id 规则（docs/reference/form-image-externalization.md §4）。
std::string embedded_image_id() {
    const std::string digest =
        text::lowercase_hex(common::sha256_upper_hex(embedded_image_bytes()));
    return "img_" + digest.substr(0, 16);
}

std::string embedded_image_relative_path() {
    return "资源/窗口资源/" + embedded_image_id() + ".png";
}

std::string make_image_window_form_json(std::string_view image_id) {
    using common::json::Value;
    Value form = Value::object();
    form.set("组件类型", Value::string("窗口"));
    form.set("高度", Value::integer(260));
    form.set("宽度", Value::integer(360));
    form.set("左边", Value::integer(100));
    form.set("顶边", Value::integer(100));
    form.set("名称", Value::string("_启动窗口"));
    form.set("绑定程序集", Value::string("窗口程序集_启动窗口"));
    Value events = Value::object();
    events.set("创建完毕", Value::string("_启动窗口_创建完毕"));
    form.set("事件", std::move(events));
    Value picture = Value::object();
    picture.set("组件类型", Value::string("图片框"));
    picture.set("高度", Value::integer(120));
    picture.set("宽度", Value::integer(160));
    picture.set("左边", Value::integer(40));
    picture.set("顶边", Value::integer(40));
    picture.set("名称", Value::string("图片框1"));
    Value properties = Value::object();
    // 图片外置：form.json 只写 `@<id>`，不写 hex；文件在
    // 资源/窗口资源/<id>.png。
    properties.set("图片", Value::string("@" + std::string(image_id)));
    properties.set("显示方式", Value::integer(1));  // 缩放图片
    picture.set("属性", std::move(properties));

    // 组合框：演示 form.json 特例结构化数组（列表项目/项目数值），
    // 与旧 hex 写法并存（见 docs/reference/form-special-keys.md）。
    Value combo = Value::object();
    combo.set("组件类型", Value::string("组合框"));
    combo.set("名称", Value::string("组合框1"));
    combo.set("高度", Value::integer(24));
    combo.set("宽度", Value::integer(200));
    // 容器子控件坐标相对父控件（分组框左上角），不是窗口绝对坐标。
    combo.set("左边", Value::integer(20));
    combo.set("顶边", Value::integer(30));
    Value combo_properties = Value::object();
    Value list_items = Value::array();
    list_items.push(Value::string("全部"));
    list_items.push(Value::string("出口"));
    list_items.push(Value::string("进口"));
    combo_properties.set("列表项目", std::move(list_items));
    Value item_values = Value::array();
    item_values.push(Value::integer(20));
    item_values.push(Value::integer(50));
    item_values.push(Value::integer(100));
    combo_properties.set("项目数值", std::move(item_values));
    combo.set("属性", std::move(combo_properties));

    // 分组框：容器控件，子控件放在它的 `子控件` 数组里，坐标相对父控件。
    // `标题` 是专属属性；全默认分组框可用 `"属性默认": true` 代替 hex。
    Value group = Value::object();
    group.set("组件类型", Value::string("分组框"));
    group.set("名称", Value::string("分组框1"));
    group.set("高度", Value::integer(70));
    group.set("宽度", Value::integer(300));
    group.set("左边", Value::integer(30));
    group.set("顶边", Value::integer(180));
    Value group_properties = Value::object();
    group_properties.set("标题", Value::string("筛查范围"));
    group.set("属性", std::move(group_properties));
    Value group_children = Value::array();
    group_children.push(std::move(combo));
    group.set("子控件", std::move(group_children));

    Value children = Value::array();
    children.push(std::move(picture));
    children.push(std::move(group));
    form.set("子控件", std::move(children));
    return common::json::serialize(form, 4);  // 末尾无换行
}

std::string make_window_form_json() {
    using common::json::Value;
    Value form = Value::object();
    form.set("组件类型", Value::string("窗口"));
    form.set("高度", Value::integer(300));
    form.set("宽度", Value::integer(400));
    form.set("左边", Value::integer(100));
    form.set("顶边", Value::integer(100));
    form.set("名称", Value::string("_启动窗口"));
    form.set("绑定程序集", Value::string("窗口程序集_启动窗口"));
    Value events = Value::object();
    events.set("创建完毕", Value::string("_启动窗口_创建完毕"));
    form.set("事件", std::move(events));
    Value button = Value::object();
    button.set("组件类型", Value::string("按钮"));
    button.set("高度", Value::integer(40));
    button.set("宽度", Value::integer(88));
    button.set("左边", Value::integer(50));
    button.set("顶边", Value::integer(50));
    button.set("名称", Value::string("按钮1"));
    button.set("可获焦点", Value::boolean(true));
    Value button_events = Value::object();
    button_events.set("被单击", Value::string("_按钮1_被单击"));
    button.set("事件", std::move(button_events));
    Value children = Value::array();
    children.push(std::move(button));
    form.set("子控件", std::move(children));
    return common::json::serialize(form, 4);  // 末尾无换行
}

std::string make_dll_assembly() {
    return R"(.版本 2
.支持库 krnln

.程序集 程序集1

.子程序 _启动子程序, 整数型
    返回 (0)

.子程序 加法, 整数型, 公开
.参数 a, 整数型
.参数 b, 整数型
    返回 (a ＋ b)
)";
}

std::string make_module_main() {
    return R"(.版本 2
.支持库 krnln

.程序集 程序集1

.子程序 _启动子程序, 整数型
    返回 (0)

.子程序 加法, 整数型, 公开
.参数 a, 整数型
.参数 b, 整数型
    返回 (a ＋ b)
)";
}

// example：声明文件（e2t/t2e 固定角色）。
std::string make_example_globals() {
    return R"(.版本 2

' 全局变量：整个工程可见，进程启动时初始化；可读写。
' 写法：.全局变量 名, 类型[, 公开/静态][, 维数][, 备注]
.全局变量 计数器, 整数型
.全局变量 全局问候, 文本型
)";
}

std::string make_example_constants() {
    return make_constants_file(true);
}

std::string make_sample_constants() {
    return make_constants_file(false);
}

std::string make_example_types() {
    return R"(.版本 2

' 自定义数据类型（结构体）：先 .数据类型 声明类型，再逐条 .成员。
' 写法：.数据类型 名[, 公开][, 备注]；.成员 名, 类型[, 公开][, 维数]
.数据类型 点
.成员 x, 整数型
.成员 y, 整数型
)";
}

std::string make_example_main() {
    return R"(.版本 2
.支持库 krnln
.支持库 spec

' 本示例使用两个支持库：
'   krnln：系统核心库（标准输出、写到内存、指针到整数/字节集、置入代码等）
'   spec  ：特殊功能支持库（申请内存、释放内存、取变量数据地址）
' 文本工程统一 UTF-8（无 BOM）、LF；声明见 常量/全局变量/自定义类型.e.txt。
.程序集 main

.子程序 _启动子程序, 整数型
.局部变量 p, 点
    ' 全局变量可读写；常量只读，#名字 引用。
    全局问候 ＝ #问候语
    计数器 ＝ 计数器 ＋ 1
    标准输出 (, 全局问候 ＋ “ 计数器=” ＋ 到文本 (计数器) ＋ 字符 (10))
    ' 自定义数据类型（结构体）；参考参数避免整体复制。
    p.x ＝ 3
    p.y ＝ 4
    标准输出 (, “点=” ＋ 到文本 (p.x) ＋ “,” ＋ 到文本 (p.y) ＋ “ 距离平方=” ＋ 到文本 (平方和 (p)) ＋ 字符 (10))
    ' 判断：.判断开始 / .判断 / .默认 / .判断结束。
    标准输出 (, “判断输出=” ＋ 判断示例 (75) ＋ 字符 (10))
    ' 计次循环：.计次循环首 (次数, 变量) / .计次循环尾 ()。
    标准输出 (, “循环输出=” ＋ 到文本 (循环求和 (5)) ＋ 字符 (10))
    ' 定长数组：.局部变量 名, 类型, , "维数"；下标从 1 开始。
    标准输出 (, “数组输出=” ＋ 到文本 (数组示例 ()) ＋ 字符 (10))
    ' 内存与指针：申请内存/释放内存 属 spec；写到内存/指针到整数/
    ' 指针到字节集 属 krnln。申请后必须释放，释放后地址立即失效。
    标准输出 (, “内存输出=” ＋ 到文本 (内存示例 ()) ＋ 字符 (10))
    ' 取变量数据地址 属 spec；变量重新赋值或离开作用域后地址失效。
    标准输出 (, “指针输出=” ＋ 到文本 (指针示例 ()) ＋ 字符 (10))
    ' 置入代码 属 krnln；ECL 编译需追加 -lib InlineAssembler。
    标准输出 (, “汇编输出=” ＋ 到文本 (汇编加法 (20, 22)) ＋ 字符 (10))
    ' 简单类：类程序集见 代码/计数器类.class.e.txt。
    标准输出 (, “类输出=” ＋ 到文本 (类示例 ()) ＋ 字符 (10))
    返回 (0)

' 自定义数据类型按参考传入，避免结构体整体复制。
.子程序 平方和, 整数型
.参数 p, 点, 参考
    返回 (p.x × p.x ＋ p.y × p.y)

' 判断：.判断开始 (条件) / .判断 (条件) / .默认 / .判断结束。
.子程序 判断示例, 文本型
.参数 分数, 整数型
.局部变量 结果, 文本型
    .判断开始 (分数 ≥ 90)
        结果 ＝ “优秀”
    .判断 (分数 ≥ 60)
        结果 ＝ “及格”
    .默认
        结果 ＝ “不及格”
    .判断结束
    返回 (结果)

' 循环：.计次循环首 (次数, 变量) / .计次循环尾 ()。
.子程序 循环求和, 整数型
.参数 n, 整数型
.局部变量 i, 整数型
.局部变量 和, 整数型
    .计次循环首 (n, i)
        和 ＝ 和 ＋ i
    .计次循环尾 ()
    返回 (和)

' 数组：.局部变量 名, 类型, , "5" 为 5 元素定长数组；下标从 1 开始。
.子程序 数组示例, 整数型
.局部变量 数, 整数型, , “5”
.局部变量 i, 整数型
.局部变量 和, 整数型
    .计次循环首 (5, i)
        数 [i] ＝ i × 10
    .计次循环尾 ()
    .计次循环首 (5, i)
        和 ＝ 和 ＋ 数 [i]
    .计次循环尾 ()
    返回 (和)

' 内存经典流程：申请内存（spec）→ 写入/读取（krnln）→ 释放内存（spec）。
.子程序 内存示例, 整数型
.局部变量 指针, 整数型
.局部变量 字节, 字节集
.局部变量 和, 整数型
    ' spec：申请 #缓冲区大小 字节并清零；失败返回 0。
    指针 ＝ 申请内存 (到整数 (#缓冲区大小), 真)
    .如果真 (指针 ＝ 0)
        返回 (-1)
    .如果真结束
    ' krnln：把整数写到指针处；第 3 参数是可用字节数，-1 表示不限制。
    写到内存 (123, 指针, 4)
    写到内存 (456, 指针 ＋ 4, 4)
    ' krnln：从指针读回整数；指针到字节集 按长度取一段字节集。
    和 ＝ 指针到整数 (指针) ＋ 指针到整数 (指针 ＋ 4)
    字节 ＝ 指针到字节集 (指针, 8)
    和 ＝ 和 ＋ 取字节集长度 (字节)
    ' spec：必须释放；之后指针不可再用，习惯上置 0 避免悬空指针。
    释放内存 (指针)
    指针 ＝ 0
    返回 (和)

' 取变量数据地址（spec）：取变量数据的内存地址；变量重新赋值/离开作用域后失效。
.子程序 指针示例, 整数型
.局部变量 数据, 字节集
.局部变量 地址, 整数型
    ' 字节集小端存 { 200, 1, 0, 0 } = 0x000001C8 = 456。
    数据 ＝ { 200, 1, 0, 0 }
    地址 ＝ 取变量数据地址 (数据)
    .如果真 (地址 ＝ 0)
        返回 (-1)
    .如果真结束
    ' krnln：按整数读取该地址处的 4 字节。
    返回 (指针到整数 (地址))

' 置入代码（krnln）：直接嵌入机器码，无编译期检查，责任自负。
' 字节序列 = mov eax,[ebp+8]; add eax,[ebp+12]; leave; ret 8（stdcall 加法）。
.子程序 汇编加法, 整数型
.参数 a, 整数型
.参数 b, 整数型
    置入代码 ({ 139, 69, 8, 3, 69, 12, 201, 194, 8, 0 })
    返回 (0)

' 类示例：局部变量类型为类名，实例方法经 . 调用。
.子程序 类示例, 整数型
.局部变量 计数, 计数器类
    计数.增加 (2)
    计数.增加 (3)
    返回 (计数.取次数 ())
)";
}

std::string make_example_class() {
    return R"(.版本 2
.支持库 krnln

' 类程序集：文件名后缀 .class.e.txt，程序集名即类名；
' 方法用 `公开` 导出，程序集变量是类的实例数据。
.程序集 计数器类

.程序集变量 次数, 整数型

.子程序 _初始化
    次数 ＝ 0

.子程序 增加, 整数型, 公开
.参数 n, 整数型
    次数 ＝ 次数 ＋ n
    返回 (次数)

.子程序 取次数, 整数型, 公开
    返回 (次数)
)";
}

std::string make_tree(ProjectType type, std::string_view stem) {
    std::string tree(stem);
    tree += "/\n  配置.config.json\n";
    switch (type) {
        case ProjectType::kConsole:
        case ProjectType::kModule:
            tree +=
                "  常量.e.txt\n"
                "  代码/\n    main.static.e.txt\n";
            break;
        case ProjectType::kExample:
            tree +=
                "  常量.e.txt\n"
                "  全局变量.e.txt\n"
                "  自定义类型.e.txt\n"
                "  代码/\n    main.static.e.txt\n"
                "    计数器类.class.e.txt\n";
            break;
        case ProjectType::kWindow:
            tree +=
                "  常量.e.txt\n"
                "  代码/\n    main.static.e.txt\n"
                "    窗口程序集_启动窗口.form.e.txt\n"
                "  窗口/\n    _启动窗口.form.json\n";
            break;
        case ProjectType::kImage:
            tree +=
                "  常量.e.txt\n"
                "  代码/\n    main.static.e.txt\n"
                "    窗口程序集_启动窗口.form.e.txt\n"
                "  窗口/\n    _启动窗口.form.json\n";
            break;
        case ProjectType::kDll:
            tree +=
                "  常量.e.txt\n"
                "  代码/\n    程序集1.static.e.txt\n";
            break;
    }
    tree += "  资源/\n    资源.desc.json\n    说明.txt\n";
    if (type == ProjectType::kImage) {
        tree += "    窗口资源/\n      " + embedded_image_id() + ".png\n";
    }
    tree += "  README.md\n  out/\n";
    return tree;
}

std::string make_build_commands(ProjectType type, std::string_view stem) {
    const std::string out = std::string("out/") + std::string(stem);
    std::string text = "ecxx test .\necxx check .\n";
    switch (type) {
        case ProjectType::kConsole:
        case ProjectType::kWindow:
        case ProjectType::kImage:
        case ProjectType::kExample:
            text += "ecxx exe . " + out + ".exe\n";
            text += "ecxx exe --static . " + out + ".exe\n";
            break;
        case ProjectType::kDll:
            text += "ecxx exe . " + out + ".dll\n";
            text += "ecxx exe --static . " + out + ".dll\n";
            break;
        case ProjectType::kModule:
            // `epk` 会在 `.epk` 旁写同名声明 `<out>.ec`（无实现）；`ec`
            // 必须用不同名，避免声明桩覆盖带实现的源码模块。
            text += "ecxx ec . " + out + "_src.ec\n";
            text += "ecxx epk . " + out + ".epk\n";
            break;
    }
    text += "ecxx t2e . " + out + ".e\n";
    text += "ecxx e2t " + out + ".e out/e2t\n";
    return text;
}

std::string make_file_roles(ProjectType type, std::string_view stem) {
    std::string text =
        "- `配置.config.json`：工程配置；`程序类型` 决定 PE 子系统与工程形态\n"
        "  （0 窗口 / 1 控制台 / 2 DLL / 1000 易模块）；`支持库` 至少含 "
        "`krnln`（example 另加 `spec`）。\n";
    const std::string sample_constant_role =
        "- `常量.e.txt`：资源常量 `说明`（`<文本长度: " +
        std::to_string(kSampleResourceText.size()) +
        ">`，指向 `资源/说明.txt`）。\n";
    switch (type) {
        case ProjectType::kConsole:
            text += sample_constant_role;
            text +=
                "- `代码/main.static.e.txt`：程序集 `main` 的源码，入口 "
                "`_启动子程序`\n  （返回整数型）。\n";
            break;
        case ProjectType::kWindow:
            text += sample_constant_role;
            text +=
                "- `代码/main.static.e.txt`：辅助程序集 `程序集1`（非入口；"
                "窗口工程入口为 `_启动窗口`）。\n"
                "- `代码/窗口程序集_启动窗口.form.e.txt`：窗口事件方法"
                "（`_启动窗口_创建完毕`、`_按钮1_被单击`）。\n"
                "- `窗口/_启动窗口.form.json`：窗口与按钮；`名称`/`绑定程序集` "
                "决定绑定，`事件` 指向事件方法。\n";
            break;
        case ProjectType::kImage:
            text += sample_constant_role;
            text +=
                "- `代码/main.static.e.txt`：辅助程序集 `程序集1`（非入口；"
                "窗口工程入口为 `_启动窗口`）。\n"
                "- `代码/窗口程序集_启动窗口.form.e.txt`：窗口事件方法"
                "（`_启动窗口_创建完毕`）。\n"
                "- `窗口/_启动窗口.form.json`：窗口 + `图片框1` + `分组框1`"
                "（容器，`组合框1` 嵌套在其 `子控件` 内）；"
                "`属性.图片` 写 `@img_…` 引用，`组合框1` 示范 "
                "`列表项目`/`项目数值` 数组，均不含 hex。\n"
                "- `资源/窗口资源/" + embedded_image_id() +
                ".png`：内置示例图片（16×16 PNG）；文件名即内容哈希 id。\n";
            break;
        case ProjectType::kExample:
            text +=
                "- `常量.e.txt`：`.常量` 写法（值一律写成带引号的文本），"
                "含资源常量 `说明`。\n"
                "- `全局变量.e.txt`：`.全局变量` 写法。\n"
                "- `自定义类型.e.txt`：`.数据类型` + `.成员` 结构体写法。\n"
                "- `代码/main.static.e.txt`：入口 `_启动子程序`，依次演示"
                "判断、循环、数组、\n  内存/指针、置入代码与类的调用；每条命令"
                "前注释标明所属库。\n"
                "- `代码/计数器类.class.e.txt`：类程序集（`.class.e.txt`），"
                "演示 `_初始化`、\n  公开方法与程序集变量。\n";
            break;
        case ProjectType::kDll:
            text += sample_constant_role;
            text +=
                "- `代码/程序集1.static.e.txt`：`_启动子程序` + 公开子程序 "
                "`加法`（DLL 导出）。\n";
            break;
        case ProjectType::kModule: {
            text += sample_constant_role;
            text +=
                "- `代码/main.static.e.txt`：`_启动子程序`（易模块包入口，"
                "必须唯一）+ 公开子程序 `加法`。\n";
            const std::string out = std::string("out/") + std::string(stem);
            text += "- `" + out + "_src.ec`：`ec` 生成的源码模块（带实现），"
                    "消费者导入这一份。\n";
            text += "- `" + out + ".epk` 与 `" + out + ".ec`：`epk` 生成的"
                    "易包，以及它同时写出的同名声明 `.ec`\n  （无实现，仅供"
                    "编译期导入）。声明桩不要与 `ec` 输出同名。\n";
            break;
        }
    }
    text +=
        "- `资源/资源.desc.json`：资源清单（schema `ecxx-resources/1`）。"
        "载荷文件放 `资源/`，\n  清单键即**名称**，条目记录 file/kind/type/"
        "size/sha256/encoding、\n  public（是否公开）/remark（备注）；不内联 "
        "base64。本工程自带 `说明` → `资源/说明.txt`。\n";
    text +=
        "- `资源/说明.txt`：内置文本资源示例（UTF-8 无 BOM、LF），由 "
        "`.常量 说明` 引用。\n";
    text += "- `out/`：编译/转换产物，可删除，不要提交。\n";
    return text;
}

// 资源示例以本工程真实条目为准：放文件 → 清单加条目 → `.常量` 声明 →
// `#名称` 引用。
std::string make_resource_guide() {
    std::string text = R"(
## 添加资源（图片/文本）

本工程自带一个真实文本资源示例：文件 `资源/说明.txt`，清单
`资源/资源.desc.json` 的 `resources` 键 `说明` 指向它：

```json
{
    "schema": "ecxx-resources/1",
    "resources": {
        "说明": {
            "file": "资源/说明.txt",
            "kind": "text",
            "type": "text/plain",
            "size": )";
    text += std::to_string(kSampleResourceText.size());
    text += R"(,
            "sha256": ")";
    text += text::lowercase_hex(common::sha256_upper_hex(kSampleResourceText));
    text += R"(",
            "encoding": "utf-8",
            "public": false,
            "remark": "脚手架示例资源"
        }
    }
}
```

- `resources` 的键就是**名称**（`说明`）。
- `file` 必须是工程 `资源/` 下**实际存在**的文件；缺文件默认 rc=3。
- `public` = **是否公开**，`remark` = **备注**（读取兼容旧中文 `公开`/`备注`）。
- `kind=binary` 得到字节集；`kind=text` 按 `encoding`（`utf-8`/`gbk`）得到文本。

新增资源按四步做：

1. 把文件放进 `资源/`（例如 `资源/新资源.png`）。
2. 在 `资源/资源.desc.json` 的 `resources` 里按名称加一条，写真实
   `file`/`kind`/`type`/`size`/`sha256`/`encoding` 与 `public`/`remark`。
3. 在 `常量.e.txt` 声明（二进制 `<资源>`，文本 `<文本长度: N>`）：

```text
.常量 新资源, "<资源>"
.常量 说明, "<文本长度: )";
    text += std::to_string(kSampleResourceText.size());
    text += R"(>"
```

4. 在代码里用 `#名称` 引用：

```text
写到文件 (“out/新资源.png”, #新资源)
输出调试文本 (#说明)
```

   `size`/`sha256` 是清单索引，改动文件后要同步。t2e/check/exe 会读取
   清单；缺文件默认报错 rc=3，过渡期可加 `--tolerate-missing-resource`。
)";
    return text;
}

std::string make_entry_points(ProjectType type) {
    switch (type) {
        case ProjectType::kConsole:
            return
                "- 改输出文本：编辑 `代码/main.static.e.txt` 的 "
                "`标准输出 (...)` 行。\n"
                "- 增加子程序：在 `.程序集 main` 下追加 "
                "`.子程序 名字[, 返回类型]`，\n  方法体缩进 4 个空格。\n"
                "- 多程序集：新建 `代码/<程序集名>.static.e.txt`，"
                "每个文件一个 `.程序集`。\n";
        case ProjectType::kWindow:
            return
                "- 改提示文本：编辑 `代码/窗口程序集_启动窗口.form.e.txt` 的 "
                "`信息框` 行。\n"
                "- 改窗口/按钮位置尺寸：编辑 `窗口/_启动窗口.form.json` 的 "
                "`高度/宽度/左边/顶边`。\n"
                "- 加事件：先在 form JSON 的事件里填写方法名，再到对应"
                "程序集追加同名 `.子程序`。\n";
        case ProjectType::kImage:
            return
                "- 换图片：把新文件放进 `资源/窗口资源/` 并按内容哈希命名，或在 "
                "form.json 写已有的 `@img_…` id（缺文件/非法 id 直接报错）。\n"
                "- 改位置尺寸：编辑 `窗口/_启动窗口.form.json` 的 "
                "`高度/宽度/左边/顶边`；容器内子控件相对父控件坐标。\n"
                "- 加容器：新增 `\"组件类型\":\"分组框\"` 条目，把子控件放进"
                "它的 `子控件`。\n"
                "- 改显示方式：`属性.显示方式` 为整数（0 居左上 / 1 缩放 / "
                "2 居中）。\n";
        case ProjectType::kExample:
            return
                "- 改全局变量：编辑 `全局变量.e.txt` 的 `.全局变量` 行。\n"
                "- 改常量：编辑 `常量.e.txt`；文本值保持双引号，数值用"
                "`到整数 (#常量)` 转换。\n"
                "- 改结构体：在 `自定义类型.e.txt` 追加 `.数据类型` 与 "
                "`.成员`。\n"
                "- 改示例逻辑：编辑 `代码/main.static.e.txt` 对应子程序；"
                "类在 `代码/计数器类.class.e.txt`。\n";
        case ProjectType::kDll:
            return
                "- 改公开方法：编辑 `代码/程序集1.static.e.txt` 的 `加法` "
                "方法体。\n"
                "- 新增导出：追加 `.子程序 名, 返回类型, 公开`"
                "（参数/返回类型须在支持 ABI 内）。\n"
                "- 初始化：需要 DLL 加载时执行的代码写在 "
                "`_启动子程序`。\n";
        case ProjectType::kModule:
            return
                "- 包入口：保留唯一的 `_启动子程序`（易模块/EPK 都要求）。\n"
                "- 改公开方法：编辑 `代码/main.static.e.txt` 的 `加法` "
                "方法体。\n"
                "- 新增导出：追加 `.子程序 名, 返回类型, 公开`。\n"
                "- 消费方在 `配置.config.json` 的 "
                "`\"模块\": [\"xxx.ec\"]` 导入本模块。\n";
    }
    return {};
}

std::string make_common_errors(ProjectType type, std::string_view stem) {
    switch (type) {
        case ProjectType::kConsole:
            return
                "- `BIND_NOT_FOUND 找不到目标`：命令/变量名拼错，或漏写 "
                "`.支持库 krnln`。\n"
                "- `ECL_10128` / `DECL_DUPLICATE`：同一程序集内方法或"
                "变量重名。\n"
                "- `STATIC_LIB_MISSING`：`--static` 缺 "
                "`<短名>_static.lib`；改用默认编译。\n"
                "- `配置.config.json 解析失败`：JSON 缺逗号/引号；"
                "保持 UTF-8 编码。\n";
        case ProjectType::kWindow:
            return
                "- 窗口事件方法不存在：form JSON 的 `事件` 值必须在绑定"
                "程序集里有同名 `.子程序`。\n"
                "- `绑定程序集` 与 `.程序集` 不一致：两处名字必须完全"
                "相同。\n"
                "- `窗口/_启动窗口.form.json` 语法错误：JSON 缺逗号/引号。\n"
                "- GUI 工程没有控制台输出：窗口程序输出的是窗口和"
                "消息框。\n";
        case ProjectType::kImage:
            return
                "- `图片文件缺失` / `图片引用 id 非法`：form.json 的 "
                "`@<id>` 必须在 `资源/窗口资源/` 有同 id 文件（id 语法 "
                "`img_[A-Za-z0-9_-]{1,60}`），否则 t2e/check/exe rc=3。\n"
                "- `图片 id 歧义`：同一 id 同时存在多个扩展名"
                "（如 `.png` 与 `.bin`）；每个 id 只保留一个文件。\n"
                "- 窗口事件方法不存在：form JSON 的 `事件` 值必须在绑定"
                "程序集里有同名 `.子程序`。\n"
                "- 图片不要写进 `资源.desc.json` 或 `.常量`："
                "`资源/窗口资源/` 是保留目录，只按 id 找文件。\n";
        case ProjectType::kExample:
            return
                "- `BIND_NOT_FOUND 找不到目标`：命令名拼错或漏写 "
                "`.支持库 spec`（申请内存/释放内存/取变量数据地址）。\n"
                "- `ECL_10128` / `DECL_DUPLICATE`：全局变量、常量、子程序或"
                "类型重名；\n  符号在命名空间内必须唯一。\n"
                "- 运行期崩溃：释放内存后继续读写同一指针、或使用已失效的"
                "`取变量数据地址`\n  结果；内存必须在离开作用域前释放，"
                "释放后置 0。\n"
                "- ECL 编译含 `置入代码` 的工程报错：缺少 "
                "`-lib InlineAssembler`（ecxx 不需要该选项）。\n"
                "- `STATIC_LIB_MISSING`：`--static` 缺 "
                "`krnln_static.lib` 或 `spec_static.lib`；改用默认编译。\n";
        case ProjectType::kDll:
            return
                "- `错误(10109)`：没有公开子程序；至少一个 "
                "`.子程序 ..., 公开`。\n"
                "- DLL 工程缺少 `_启动子程序`：补 "
                "`.子程序 _启动子程序, 整数型`。\n"
                "- 导出参数/返回类型不在支持 ABI：改用整数族/长整数/"
                "小数/双精度/文本/无参。\n"
                "- `STATIC_LIB_MISSING`：`--static` 缺 "
                "`<短名>_static.lib`。\n";
        case ProjectType::kModule: {
            const std::string out = std::string("out/") + std::string(stem);
            return
                "- `ec` 报程序类型错误：`.e` 输入必须是程序类型 1000；"
                "本工程配置已写 1000。\n"
                "- 公开方法重名：模块内公开子程序名必须唯一。\n"
                "- `ec` 与 `epk` 输出同名：`epk` 会同时写出声明 `" + out +
                ".ec`，覆盖同名的带实现源码模块，消费者随后按空实现导入"
                "（调用结果全为 0）。`ec` 请改用 `" + out + "_src.ec` 等"
                "不同名。\n"
                "- `ec`/`epk` 产物运行期跨包派发仍受限（W35）。\n"
                "- `配置.config.json 解析失败`：JSON 缺逗号/引号；"
                "保持 UTF-8 编码。\n";
        }
    }
    return {};
}

std::string make_minimal_change(ProjectType type, std::string_view stem) {
    const std::string out = std::string("out/") + std::string(stem);
    std::string text = "把\n\n```text\n";
    switch (type) {
        case ProjectType::kConsole:
            text += "    标准输出 (, “你好，ecxx！” ＋ 字符 (10))\n";
            text += "```\n\n改成\n\n```text\n";
            text += "    标准输出 (, “你好，世界！” ＋ 字符 (10))\n";
            text += "```\n\n然后：\n\n```powershell\n";
            text += "ecxx test .\necxx check .\necxx exe . " + out + ".exe\n";
            text += "```\n\n运行 `" + out + ".exe` 应输出 `你好，世界！`。\n";
            return text;
        case ProjectType::kWindow:
            text += "    信息框 (“按钮被单击”, 0, , _启动窗口)\n";
            text += "```\n\n改成\n\n```text\n";
            text += "    信息框 (“你好，世界！”, 0, , _启动窗口)\n";
            text += "```\n\n然后：\n\n```powershell\n";
            text += "ecxx test .\necxx check .\necxx exe . " + out + ".exe\n";
            text += "```\n\n点击按钮应弹出新文本。\n";
            return text;
        case ProjectType::kImage:
            text += "\"显示方式\": 1\n";
            text += "```\n\n改成\n\n```text\n";
            text += "\"显示方式\": 2\n";
            text += "```\n\n然后：\n\n```powershell\n";
            text += "ecxx test .\necxx check .\necxx exe . " + out + ".exe\n";
            text += "```\n\n图片框应改为居中显示。\n";
            return text;
        case ProjectType::kExample:
            text += ".常量 问候语, \"你好，ecxx 示例！\"\n";
            text += "```\n\n改成\n\n```text\n";
            text += ".常量 问候语, \"你好，世界！\"\n";
            text += "```\n\n然后：\n\n```powershell\n";
            text += "ecxx test .\necxx check .\necxx exe . " + out + ".exe\n";
            text += "powershell -File scripts/run-exe-timeout.ps1 `\n";
            text += "    -Exe " + out + ".exe -TimeoutSec 8\n";
            text += "```\n\n第一行输出应变为 `你好，世界！ 计数器=1`。\n";
            return text;
        case ProjectType::kDll:
            text += "    返回 (a ＋ b)\n";
            text += "```\n\n改成\n\n```text\n";
            text += "    返回 (a － b)\n";
            text += "```\n\n然后：\n\n```powershell\n";
            text += "ecxx test .\necxx check .\necxx exe --static . " + out + ".dll\n";
            text += "```\n\n再次调用导出应得到差而不是和。\n";
            return text;
        case ProjectType::kModule:
            text += "    返回 (a ＋ b)\n";
            text += "```\n\n改成\n\n```text\n";
            text += "    返回 (a － b)\n";
            text += "```\n\n然后：\n\n```powershell\n";
            text += "ecxx test .\necxx check .\necxx ec . " + out + "_src.ec\n";
            text += "```\n\n再次调用导出应得到差而不是和。\n";
            return text;
    }
    return {};
}

std::string make_readme(ProjectType type, std::string_view name,
                        std::string_view stem) {
    std::string text;
    text += "# ";
    text += name;
    text += "\n\n";
    text += "由 `ecxx new --type ";
    text += type_name(type);
    text += "` 生成的易语言文本工程。\n";
    text += "程序类型：";
    text += type_name_cn(type);
    text += "（`配置.config.json` 的 `程序类型` = ";
    text += std::to_string(program_type(type));
    text += "）。\n";
    text += "所有源文件为 UTF-8（无 BOM）、LF。\n\n";
    text += "## 目录\n\n```text\n";
    text += make_tree(type, stem);
    text += "```\n\n";
    text +=
        "`out/` 是构建产物目录，首次编译时自动创建，可删除，不要提交。\n\n";
    text += "## 文件作用\n\n";
    text += make_file_roles(type, stem);
    text += "\n## 常用命令\n\n在当前目录执行：\n\n```powershell\n";
    text += make_build_commands(type, stem);
    text += "```\n\n";
    text +=
        "- `check`：只做解析、绑定、参数/类型检查，不生成产物。\n"
        "- `exe`：直接编译文本工程，默认输出 PE32；加 `--static` 走静态编译\n"
        "  （需要 `D:\\e\\static_lib\\<短名>_static.lib`）。\n"
        "- `t2e`：文本工程 → `.e` 容器（另写 `<out>.etags.json`）。\n"
        "- `e2t`：`.e` → 文本工程，用于回环或查看官方格式。\n"
        "- 需要模块时用 `--module-dir <目录>`；本工程默认无外部模块。\n";
    const std::string debug_out = std::string("out/") + std::string(stem);
    text +=
        "\n## 调试（写代码时优先）\n\n"
        "源码里用 `输出调试文本 (“...”)`；临时验证代码放 `_临时子程序`。\n\n"
        "```text\n";
    if (type == ProjectType::kModule) {
        text += "ecxx ec --debug-build . " + debug_out + "_src.ec\n";
        text += "ecxx epk --debug-build . " + debug_out + ".epk\n";
    } else if (type == ProjectType::kDll) {
        text += "ecxx exe --debug-build . " + debug_out + ".dll\n";
    } else {
        text += "ecxx exe --debug-build . " + debug_out + ".exe\n";
    }
    text +=
        "```\n\n"
        "- 调试行在运行时以 `* ...` 输出；运行错误走 stderr、不弹模态框\n"
        "  （亦可用 `ECXX_DEBUG_BUILD=1`）。\n"
        "- `_临时子程序` **不会自动执行**：必须在 `_启动子程序` 等入口显式调用。\n"
        "- 不带 `--debug-build` 的发布编译会删除调试命令并清空 "
        "`_临时子程序`。\n";
    if (type == ProjectType::kModule) {
        text +=
            "- `ec`/`epk --debug-build` 保留调试命令与 `_临时子程序` 体；"
            "运行期可见性\n  由消费者 exe 的编译模式决定。\n";
    } else {
        text +=
            "- 模块工程用 `ecxx ec --debug-build` / `ecxx epk --debug-build`；"
            "运行期可见性\n  由消费者 exe 的编译模式决定。\n";
    }
    if (type == ProjectType::kExample) {
        const std::string out = std::string("out/") + std::string(stem);
        text +=
            "- 运行（自动化必须带超时，避免模态框阻塞）：\n\n"
            "```powershell\n"
            "powershell -File scripts/run-exe-timeout.ps1 `\n"
            "    -Exe " + out + ".exe -TimeoutSec 8\n"
            "```\n\n";
        text +=
            "## 预期输出\n\n"
            "```text\n"
            "你好，ecxx 示例！ 计数器=1\n"
            "点=3,4 距离平方=25\n"
            "判断输出=及格\n"
            "循环输出=15\n"
            "数组输出=150\n"
            "内存输出=587\n"
            "指针输出=456\n"
            "汇编输出=42\n"
            "类输出=5\n"
            "```\n\n";
        text +=
            "## 与 ECL 对拍\n\n"
            "先用 `ecxx t2e` 生成 `.e`，再用 ECL 编译。含 `置入代码` 的工程\n"
            "必须加 `-lib InlineAssembler`（ecxx 不需要该选项）：\n\n"
            "```powershell\n"
            "ecxx t2e . " + out + ".e\n"
            "D:\\e\\ecl\\ecl.exe make " + out + ".e " + out + "_ecl.exe `\n"
            "    -epath D:\\e\\e59pj.exe -lib InlineAssembler -nologo\n"
            "```\n\n"
            "两次运行的 stdout 原始字节应逐字节相同（ECL 编译成功 rc=1）。\n\n";
    }
    if (type == ProjectType::kModule) {
        const std::string out = std::string("out/") + std::string(stem);
        text +=
            "- `ec`：生成源码模块 `.ec`（带实现），消费者导入这一份；"
            "模板用 `" + out + "_src.ec`。\n"
            "- `epk`：生成 `.epk`，并同时写出声明 `" + out + ".ec`"
            "（无实现，仅供编译期导入）；不要与 `ec` 输出同名，"
            "否则声明桩会覆盖源码模块。\n";
    }
    text += "\n";
    text += "## 修改入口\n\n";
    text += make_entry_points(type);
    if (type == ProjectType::kWindow) {
        text +=
            "\n## 给控件加属性\n\n"
            "`form.json` 的控件/窗口条目分两层：**基本属性**写在条目顶层，"
            "**专属属性**放进 `属性` 对象。\n\n"
            "- 基本属性（顶层键）：`左边` `顶边` `宽度` `高度` `标记` "
            "`可视` `禁止` `鼠标指针`。\n"
            "- 专属属性（`属性` 对象）：标题、颜色、字体、对齐方式等；"
            "值类型由支持库决定（颜色是整数，`255` 表示红色）。\n\n"
            "例如给按钮加标题：\n\n"
            "```json\n"
            "\"属性\": {\n"
            "    \"标题\": \"点我\"\n"
            "}\n"
            "```\n\n"
            "颜色同理按整数写，例如标签的 `文本颜色`：\n\n"
            "```json\n"
            "\"属性\": {\n"
            "    \"文本颜色\": 255\n"
            "}\n"
            "```\n\n"
            "窗口标题同理写在窗口根条目的 `属性` 里（`\"标题\": \"我的窗口\"`）。"
            "写错层级时 `ecxx check` 会 warning：顶层写专属属性会提示放入 "
            "`属性`，`属性` 里写基本属性会提示改用顶层键。\n"
            "可用 `ecxx lib-info krnln --type 按钮 --json` 查属性名/类型"
            "（`form_key` 指明该属性应写在顶层还是 `属性`）。\n";
    }
    if (type == ProjectType::kImage) {
        const std::string id = embedded_image_id();
        text +=
            "\n## 图片外置示例\n\n"
            "窗口声明资源不写进 form.json 的 hex，而是外置到 "
            "`资源/窗口资源/`；form.json 只存 `@<id>` 引用。三步：\n\n"
            "1. 把图片文件放进 `资源/窗口资源/`，文件名 = id + 扩展名。"
            "本工程的 `资源/窗口资源/" + id + ".png` 就是这样生成的：\n"
            "   id = `img_` + 文件内容 SHA-256 前 16 位小写 hex。\n"
            "2. 在 `窗口/_启动窗口.form.json` 的图片类属性写 `\"@<id>\"`，"
            "例如 `\"图片\": \"@" + id + "\"`；不要写 hex。\n"
            "3. **图片不要写进** `资源.desc.json`，也**不要**为图片写 "
            "`.常量`：`资源/窗口资源/` 是保留目录，\n"
            "   t2e/check/exe 直接按 id 找文件；文本资源 `说明` 照常登记。\n\n"
            "```json\n"
            "\"属性\": {\n"
            "    \"图片\": \"@" + id + "\",\n"
            "    \"显示方式\": 1\n"
            "}\n"
            "```\n\n"
            "- 改图片文件内容后，再次 `ecxx e2t` 会生成新 id 和新文件；"
            "旧文件保留但不再被引用。\n"
            "- 图片组（UD1023）整体按 `.bin` 外置，不解析、不转码。\n"
            "- 缺文件、非法 id、同一 id 多个扩展名都会让 t2e/check/exe "
            "rc=3，不会静默丢图。\n";
        text +=
            "\n## 窗口字段特例\n\n"
            "`form.json` 的 `属性` 除普通标量外，部分键有结构化写法（旧 hex "
            "仍兼容、可混用）：\n\n"
            "- 图片：`\"图片\": \"@img_<sha256前16>\"`；文件放 "
            "`资源/窗口资源/<id>.png|.bin`（单图按魔数 `.png/.gif/.jpg/.bmp/.ico`，"
            "未知与图片组整体 `.bin`）；`资源.desc.json` 不写图片条目"
            "（文本资源 `说明` 照常登记）。\n"
            "- 组合框：`列表项目` 字符串数组、`项目数值` 整数数组；本工程 "
            "`组合框1` 示范 3 对 3。\n"
            "- 分组框（容器）：子控件放在它的 `子控件` 数组里，坐标相对父"
            "控件（不是窗口绝对坐标）；`属性.标题` 写分组标题。本工程的 "
            "`组合框1` 就在 `分组框1` 内。\n"
            "- `属性默认`：e2t 发现某条目属性**全部等于支持库默认值**时，"
            "写 `\"属性默认\": true` 代替 `属性`/`扩展数据`（如全默认分组框）；"
            "t2e 用空 base 写回默认块。旧 hex 仍兼容；非默认块不要强行标记。\n"
            "- 高级选择夹（需 iext3，仅片段）：容器写 `\"子夹数\": 26`，每个"
            "直接子控件写 `\"子夹索引\": n`（0 基页号）。\n"
            "- 高级表格（需 eGrid，仅片段）：`\"表头\": {\"版本\":1,\"列\":"
            "[{\"标题\":\"序号\",\"宽度\":60,\"类型\":0,\"对齐\":1,"
            "\"标记\":2}]}`；只有列、没有设计期单元格数据，`列数` 应与列数"
            "一致。\n"
            "- 字体：默认不写 `名称原始`；`e2t --strict` 保留整块 "
            "`扩展数据`。\n"
            "- 回退：默认值省略；解析失败、旧版本或危险库仍写 `扩展数据`"
            "（原始 hex）；旧 hex 与结构化写法可混用。\n";
    }
    text += make_resource_guide();
    text += "\n## 常见错误\n\n";
    text += make_common_errors(type, stem);
    text += "\n## 最小改动样例\n\n";
    text += make_minimal_change(type, stem);
    text += "\n编译不会运行产物；是否运行、如何运行由使用者决定。\n";
    return text;
}

// ---------- 计划 ----------

NewPlan build_new_plan(const NewOptions& options) {
    NewPlan plan;
    plan.options = options;
    plan.root_absolute = absolute_path(options.root);
    plan.root_relative = relative_to_cwd(plan.root_absolute);
    plan.name = options.name.empty() ? default_project_name(options.root)
                                     : options.name;
    plan.file_stem = sanitize_file_stem(plan.name);

    auto add = [&plan](std::string relative, std::string role,
                       std::string content) {
        plan.files.push_back(
            GeneratedFile{std::move(relative), std::move(role),
                          std::move(content)});
    };
    add("配置.config.json", "config",
        make_config_json(options.type, plan.name));
    // 资源载荷放 `资源/`；清单与 `.常量` 共同登记内置文本资源示例。
    add("资源/资源.desc.json", "resource-manifest",
        make_resource_manifest_json());
    add(std::string(kSampleResourceRelative), "resource-text",
        std::string(kSampleResourceText));
    switch (options.type) {
        case ProjectType::kConsole:
            add("常量.e.txt", "declaration", make_sample_constants());
            add("代码/main.static.e.txt", "code", make_console_main());
            break;
        case ProjectType::kExample:
            add("常量.e.txt", "declaration", make_example_constants());
            add("全局变量.e.txt", "declaration", make_example_globals());
            add("自定义类型.e.txt", "declaration", make_example_types());
            add("代码/main.static.e.txt", "code", make_example_main());
            add("代码/计数器类.class.e.txt", "code", make_example_class());
            break;
        case ProjectType::kWindow:
            add("常量.e.txt", "declaration", make_sample_constants());
            add("代码/main.static.e.txt", "code", make_window_main());
            add("代码/窗口程序集_启动窗口.form.e.txt", "code",
                make_window_assembly());
            add("窗口/_启动窗口.form.json", "window-form",
                make_window_form_json());
            break;
        case ProjectType::kImage: {
            add("常量.e.txt", "declaration", make_sample_constants());
            add("代码/main.static.e.txt", "code", make_window_main());
            add("代码/窗口程序集_启动窗口.form.e.txt", "code",
                make_image_window_assembly());
            add("窗口/_启动窗口.form.json", "window-form",
                make_image_window_form_json(embedded_image_id()));
            const std::span<const std::uint8_t> image = embedded_image_bytes();
            add(embedded_image_relative_path(), "resource-image",
                std::string(reinterpret_cast<const char*>(image.data()),
                            image.size()));
            break;
        }
        case ProjectType::kDll:
            add("常量.e.txt", "declaration", make_sample_constants());
            add("代码/程序集1.static.e.txt", "code", make_dll_assembly());
            break;
        case ProjectType::kModule:
            add("常量.e.txt", "declaration", make_sample_constants());
            add("代码/main.static.e.txt", "code", make_module_main());
            break;
    }
    if (!options.no_doc) {
        add("README.md", "readme",
            make_readme(options.type, plan.name, plan.file_stem));
    }
    std::sort(plan.files.begin(), plan.files.end(),
              [](const GeneratedFile& left, const GeneratedFile& right) {
                  return left.relative < right.relative;
              });

    // 计划内目录（不含根）：所有文件的父目录，排序去重。
    for (const GeneratedFile& file : plan.files) {
        std::size_t slash = file.relative.find('/');
        while (slash != std::string::npos) {
            plan.directories.push_back(file.relative.substr(0, slash));
            slash = file.relative.find('/', slash + 1);
        }
    }
    std::sort(plan.directories.begin(), plan.directories.end());
    plan.directories.erase(
        std::unique(plan.directories.begin(), plan.directories.end()),
        plan.directories.end());
    return plan;
}

std::string file_absolute_path(const NewPlan& plan,
                               std::string_view relative) {
    return common::path_join(plan.root_absolute,
                             slash_to_backslash(relative));
}

// 写前整体预检：根路径类型、目录非空、计划路径冲突。
NewError preflight_new_plan(const NewPlan& plan) {
    if (plan.options.root.empty() || plan.root_absolute.empty()) {
        return make_error("NEW_BAD_PATH",
                          "目标路径非法：" + plan.options.root, 3);
    }
    fs::path root;
    if (!path_to_native(plan.root_absolute, root)) {
        return make_error("NEW_BAD_PATH",
                          "目标路径非法：" + plan.options.root, 3);
    }
    std::error_code error;
    const bool exists = fs::exists(root, error);
    if (error) {
        return make_error("NEW_BAD_PATH",
                          "目标路径非法：" + plan.root_absolute, 3);
    }
    if (exists) {
        if (!path_is_directory(root)) {
            return make_error("NEW_TARGET_NOT_DIRECTORY",
                              "目标路径不是目录：" + plan.root_absolute, 3);
        }
        std::error_code list_error;
        if (!directory_is_empty(root, list_error)) {
            if (list_error) {
                return make_error(
                    "NEW_WRITE_FAILED",
                    "无法读取目录 " + plan.root_absolute + "（" +
                        list_error.message() + "）",
                    5);
            }
            if (!plan.options.force) {
                return make_error(
                    "NEW_TARGET_EXISTS",
                    "目标目录已存在且非空：" + plan.root_absolute +
                        "（加 --force 覆盖计划内文件，或换空目录）",
                    3);
            }
        }
    }
    for (const std::string& directory : plan.directories) {
        fs::path native;
        const std::string absolute = file_absolute_path(plan, directory);
        if (!path_to_native(absolute, native)) {
            return make_error("NEW_BAD_PATH", "目标路径非法：" + absolute, 3);
        }
        std::error_code dir_error;
        if (fs::exists(native, dir_error) && !dir_error &&
            !path_is_directory(native)) {
            return make_error("NEW_WRITE_FAILED",
                              "无法创建目录 " + absolute + "（目标已存在且不是目录）",
                              5);
        }
    }
    for (const GeneratedFile& file : plan.files) {
        fs::path native;
        const std::string absolute = file_absolute_path(plan, file.relative);
        if (!path_to_native(absolute, native)) {
            return make_error("NEW_BAD_PATH", "目标路径非法：" + absolute, 3);
        }
        std::error_code file_error;
        if (fs::exists(native, file_error) && !file_error &&
            path_is_directory(native)) {
            return make_error("NEW_WRITE_FAILED",
                              "无法写入 " + absolute + "（error 5）", 5);
        }
    }
    return NewError{};
}

struct WrittenFile {
    const GeneratedFile* file = nullptr;
    std::string status;  // created / overwritten
};

// 预检通过后写文件；只创建/覆盖计划内路径，不删除任何无关文件。
NewError write_new_plan(const NewPlan& plan,
                        std::vector<WrittenFile>& written) {
    fs::path root;
    if (!path_to_native(plan.root_absolute, root)) {
        return make_error("NEW_BAD_PATH",
                          "目标路径非法：" + plan.root_absolute, 3);
    }
    std::error_code error;
    fs::create_directories(root, error);
    if (error || !path_is_directory(root)) {
        return make_error(
            "NEW_WRITE_FAILED",
            "无法创建目录 " + plan.root_absolute + "（error " +
                std::to_string(error ? error.value() : 5) + "）",
            5);
    }
    for (const std::string& directory : plan.directories) {
        fs::path native;
        if (!path_to_native(file_absolute_path(plan, directory), native)) {
            return make_error("NEW_BAD_PATH",
                              "目标路径非法：" +
                                  file_absolute_path(plan, directory),
                              3);
        }
        fs::create_directories(native, error);
        if (error || !path_is_directory(native)) {
            return make_error(
                "NEW_WRITE_FAILED",
                "无法创建目录 " + file_absolute_path(plan, directory) +
                    "（error " + std::to_string(error ? error.value() : 5) +
                    "）",
                5);
        }
    }
    written.reserve(plan.files.size());
    for (const GeneratedFile& file : plan.files) {
        const std::string absolute = file_absolute_path(plan, file.relative);
        fs::path native;
        path_to_native(absolute, native);
        const bool existed = path_is_regular_file(native);
        const auto bytes = std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(file.content.data()),
            file.content.size());
        const common::Status status = common::write_all(absolute, bytes);
        if (!status.ok()) {
            const DWORD last_error = GetLastError();
            return make_error(
                "NEW_WRITE_FAILED",
                "无法写入 " + absolute + "（error " +
                    std::to_string(last_error == 0 ? 5u : last_error) + "）",
                5);
        }
        written.push_back(
            WrittenFile{&file, existed ? "overwritten" : "created"});
    }
    return NewError{};
}

// ---------- 输出 ----------

common::json::Value new_result_json(
    const NewPlan& plan, const std::vector<WrittenFile>& written, bool ok,
    int exit_code, const NewError& error,
    const std::vector<std::string>& created_directories) {
    using common::json::Value;
    Value root = Value::object();
    root.set("schema", Value::string("ecxx-new/1"));
    root.set("ok", Value::boolean(ok));
    root.set("command", Value::string("new"));
    root.set("exit_code", Value::integer(exit_code));
    Value project = Value::object();
    project.set("type", Value::string(std::string(type_name(plan.options.type))));
    project.set("name", Value::string(plan.name));
    project.set("file_stem", Value::string(plan.file_stem));
    project.set("root", Value::string(plan.root_absolute));
    project.set("root_relative", Value::string(plan.root_relative));
    root.set("project", std::move(project));

    Value directories = Value::array();
    for (const std::string& directory : created_directories) {
        directories.push(Value::string(directory));
    }
    root.set("directories", std::move(directories));

    Value files = Value::array();
    for (const WrittenFile& item : written) {
        Value file = Value::object();
        file.set("relative", Value::string(item.file->relative));
        file.set("path",
                 Value::string(file_absolute_path(plan, item.file->relative)));
        file.set("role", Value::string(item.file->role));
        file.set("bytes",
                 Value::integer(
                     static_cast<std::int64_t>(item.file->content.size())));
        file.set("status", Value::string(item.status));
        files.push(std::move(file));
    }
    root.set("files", std::move(files));

    const std::string out_base = common::path_join(
        common::path_join(plan.root_absolute, "out"), plan.file_stem);
    std::vector<std::pair<std::string, std::vector<std::string>>> commands;
    if (!ok) {
        // 失败时 next_commands 为空（设计 4.2）。
        Value next_commands = Value::array();
        root.set("next_commands", std::move(next_commands));
        Value diagnostics = Value::array();
        Value diagnostic = Value::object();
        diagnostic.set("severity", Value::string("error"));
        diagnostic.set("code", Value::string(error.code));
        diagnostic.set("message", Value::string(error.message));
        diagnostic.set("path", Value::string(plan.root_absolute));
        diagnostics.push(std::move(diagnostic));
        root.set("diagnostics", std::move(diagnostics));
        return root;
    }
    commands.push_back(
        {"check", {"ecxx", "check", plan.root_absolute}});
    commands.push_back(
        {"test", {"ecxx", "test", plan.root_absolute}});
    switch (plan.options.type) {
        case ProjectType::kConsole:
        case ProjectType::kWindow:
        case ProjectType::kImage:
        case ProjectType::kExample:
            commands.push_back(
                {"exe", {"ecxx", "exe", plan.root_absolute,
                         out_base + ".exe"}});
            break;
        case ProjectType::kDll:
            commands.push_back(
                {"exe", {"ecxx", "exe", plan.root_absolute,
                         out_base + ".dll"}});
            commands.push_back(
                {"exe --static",
                 {"ecxx", "exe", "--static", plan.root_absolute,
                  out_base + ".dll"}});
            break;
        case ProjectType::kModule:
            // 与 README 一致：`ec` 用 `_src` 后缀，避免被 `epk` 同时写出的
            // 同名声明 `<out>.ec` 覆盖。
            commands.push_back(
                {"ec", {"ecxx", "ec", plan.root_absolute,
                        out_base + "_src.ec"}});
            commands.push_back(
                {"epk", {"ecxx", "epk", plan.root_absolute,
                         out_base + ".epk"}});
            break;
    }
    commands.push_back(
        {"t2e", {"ecxx", "t2e", plan.root_absolute, out_base + ".e"}});
    commands.push_back(
        {"e2t", {"ecxx", "e2t", out_base + ".e",
                 common::path_join(common::path_join(plan.root_absolute,
                                                     "out"),
                                   "e2t")}});
    Value next_commands = Value::array();
    for (const auto& [label, argv] : commands) {
        Value command = Value::object();
        command.set("label", Value::string(label));
        Value args = Value::array();
        for (const std::string& argument : argv) {
            args.push(Value::string(argument));
        }
        command.set("argv", std::move(args));
        next_commands.push(std::move(command));
    }
    root.set("next_commands", std::move(next_commands));

    Value diagnostics = Value::array();
    if (error) {
        Value diagnostic = Value::object();
        diagnostic.set("severity", Value::string("error"));
        diagnostic.set("code", Value::string(error.code));
        diagnostic.set("message", Value::string(error.message));
        diagnostic.set("path", Value::string(plan.root_absolute));
        diagnostics.push(std::move(diagnostic));
    }
    root.set("diagnostics", std::move(diagnostics));
    return root;
}

void print_json_error(std::ostream& out, const NewPlan& plan,
                      std::vector<std::string> directories,
                      const NewError& error) {
    const common::json::Value result =
        new_result_json(plan, {}, false, error.exit_code, error, directories);
    out << common::json::serialize(result, 2) << "\n";
}

}  // namespace

int new_command(CommandContext& context) {
    bool json_mode = false;
    for (const std::string_view argument : context.args) {
        if (argument == "--json") json_mode = true;
    }

    ParseOutcome parsed = parse_new_arguments(context.args);
    NewPlan plan = build_new_plan(parsed.options);
    if (parsed.error) {
        if (json_mode) {
            print_json_error(context.out, plan, {}, parsed.error);
        } else {
            context.err << kProgramName << ": new: error "
                        << parsed.error.code << ": " << parsed.error.message
                        << "\n";
        }
        return parsed.error.exit_code;
    }

    NewError error = preflight_new_plan(plan);
    if (error) {
        if (json_mode) {
            print_json_error(context.out, plan, {}, error);
        } else {
            context.err << kProgramName << ": new: error " << error.code
                        << ": " << error.message << "\n";
        }
        return error.exit_code;
    }

    // 记录写前不存在、将被本次新建的计划内目录。
    std::vector<std::string> created_directories;
    for (const std::string& directory : plan.directories) {
        fs::path native;
        if (path_to_native(file_absolute_path(plan, directory), native) &&
            !path_is_directory(native)) {
            created_directories.push_back(directory);
        }
    }

    std::vector<WrittenFile> written;
    error = write_new_plan(plan, written);
    if (error) {
        if (json_mode) {
            print_json_error(context.out, plan, {}, error);
        } else {
            context.err << kProgramName << ": new: error " << error.code
                        << ": " << error.message << "\n";
        }
        return error.exit_code;
    }

    if (json_mode) {
        const common::json::Value result =
            new_result_json(plan, written, true, 0, NewError{},
                            created_directories);
        context.out << common::json::serialize(result, 2) << "\n";
        return 0;
    }

    context.out << "new: type=" << type_name(plan.options.type)
                << " name=" << plan.name
                << " root=" << plan.root_absolute
                << " files=" << written.size()
                << " dirs=" << created_directories.size()
                << " doc=" << (plan.options.no_doc ? "no" : "yes") << "\n";
    if (!plan.options.no_doc) {
        context.out << "new: next: 阅读 "
                    << common::path_join(plan.root_absolute, "README.md")
                    << "\n";
    }
    context.out << "new: next: ecxx test " << plan.root_absolute
                << "          # 严格检查 + 调试运行（先测后发）\n";
    context.out << "new: next: ecxx lib-info <短名> --search <词>"
                   "  # 写代码前查支持库命令\n";
    context.out << "new: next: 发布用 ecxx exe " << plan.root_absolute
                << " out.exe\n";
    return 0;
}

}  // namespace ecxx::cli
