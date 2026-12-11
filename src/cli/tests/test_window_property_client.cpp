// ecxx — e2t 支持库运行时属性探测 IPC 客户端自测（动态化第一步）
//
// 覆盖：真实 krnln Button/Label 块、iext TransLabel（第三方无类型表）、
// 窗口自身 169B、缺库/未知类型回退、form.json 同时输出 属性+扩展数据、
// 严格模式只输出 扩展数据。
//
// 依赖本机安装的 krnln/iext（D:\e\lib）；缺失时用例跳过并 PASS。
#include "cli/tests/self_test_common.h"

#include "text/form_render.h"
#include "text/window_property_probe_client.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::cli {
namespace detail {
namespace {

using text::ProbeBlock;
using text::ProbeItem;
using text::ProbeProperty;
using text::ProbeValueKind;
using text::WindowPropertyProbe;

constexpr std::uint32_t kKrnlnButton = 0x0001000Bu;
constexpr std::uint32_t kKrnlnLabel = 0x0001000Au;
constexpr std::uint32_t kIextTransLabel = 0x00020005u;
constexpr std::uint32_t kKrnlnWindow = model::kWindowTypeCode;

// 样本（window-property-stream.md §5.2 / window-property-probe.md §3）。
constexpr std::string_view kButtonHex =
    "01000000000000000100000001000000000000000000000004000000D6D8C1AC";
constexpr std::string_view kLabelHex =
    "0200000000000000080000000000000080808000FFFFFF0080808000FF000000"
    "000000FF010000000000000080808000FFFFFF00808080000000000001000000"
    "000000003C000000F0FFFFFF0000000000000000000000009001000000000086"
    "0000000000696D53756E00000000000000000000000000000000000000000000"
    "000000000000000005000000B4B0BFDA310000000000000000";
// iext 透明标签 40B：把默认标题“透明标签”换成“测试透明”（GBK），其余保持
// 默认。默认标题=类型名，按“默认值省略”规则会被省略，必须用非默认标题
// 才能验证第三方动态解码输出 `属性`。
constexpr std::string_view kTransLabelHex =
    "0100000000000000000000000000000001000000000000000000000008000000"
    "B2E2CAD4CDB8C3F7";
constexpr std::string_view kWindowHex =
    "060000000600000000000000000000FF00000000010000000100000001000000"
    "0100000000000000000000000000000000000000000000000100000000000000"
    "0000000000000000000000000000000000000000000000000000000045000000"
    "B5A5D2BBB4B0BFDAC2BCB5A5CFB5CDB32D2DCBABBBF7BCC7C2BCBFC9D4D8C8EB"
    "D0DEB8C4CAFDBEDD2CC6E4CBFBB2D9D7F7C7EBD4DAC1D0B1EDB5E3BBF7CAF3B1"
    "EAD3D2BCFC00000000";

std::vector<std::uint8_t> client_hex(std::string_view text) {
    const auto nibble = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };
    std::vector<std::uint8_t> out;
    out.reserve(text.size() / 2);
    for (std::size_t i = 0; i + 1 < text.size(); i += 2) {
        out.push_back(static_cast<std::uint8_t>((nibble(text[i]) << 4) |
                                                nibble(text[i + 1])));
    }
    return out;
}

bool library_available(std::string_view short_name) {
    return libmeta::locate_library(short_name).ok();
}

const ProbeProperty* property_at(const ProbeBlock* block, std::uint32_t index) {
    if (block == nullptr || !block->ok) return nullptr;
    for (const ProbeProperty& property : block->properties) {
        if (property.index == index) return &property;
    }
    return nullptr;
}

ProbeItem make_item(std::string_view lib, std::uint32_t type_code,
                    std::string_view hex) {
    ProbeItem item;
    item.lib = std::string(lib);
    item.type_code = type_code;
    item.block = client_hex(hex);
    return item;
}

// ---------- 1. Button/Label 真实块 + 默认值 ----------
Status test_wpp_client_button_label() {
    if (!library_available("krnln")) return {};  // 无 D:\e\lib：跳过
    WindowPropertyProbe probe;
    std::string warning;
    std::vector<ProbeItem> items = {make_item("krnln", kKrnlnButton, kButtonHex),
                                    make_item("krnln", kKrnlnLabel, kLabelHex)};
    if (!probe.probe(items, warning)) {
        return fail("wpp client button: 探测失败: " + warning);
    }
    const ProbeBlock* button =
        probe.find(kKrnlnButton, client_hex(kButtonHex));
    if (button == nullptr) return fail("wpp client button: 缺少结果");
    const ProbeProperty* caption = property_at(button, 2);
    if (caption == nullptr || caption->kind != ProbeValueKind::kText ||
        caption->text != "重连") {
        return fail("wpp client button: 标题应为 重连");
    }
    // 默认值来自空块探测：类型 0 / 横向 1 / 纵向 1。
    const ProbeBlock* defaults = probe.find_default(kKrnlnButton);
    if (property_at(defaults, 1) == nullptr ||
        property_at(defaults, 1)->i32 != 0 ||
        property_at(defaults, 3)->i32 != 1 ||
        property_at(defaults, 4)->i32 != 1) {
        return fail("wpp client button: 默认值不符");
    }
    const ProbeBlock* label = probe.find(kKrnlnLabel, client_hex(kLabelHex));
    if (label == nullptr) return fail("wpp client label: 缺少结果");
    const ProbeProperty* title = property_at(label, 0);
    if (title == nullptr || title->text != "窗口1") {
        return fail("wpp client label: 标题应为 窗口1");
    }
    const ProbeProperty* font = property_at(label, 7);
    if (font == nullptr || font->kind != ProbeValueKind::kBytes ||
        font->bytes.size() != 60) {
        return fail("wpp client label: 字体应为 60B");
    }
    return {};
}

// ---------- 2. 第三方 iext TransLabel（无类型表解码） ----------
Status test_wpp_client_third_party() {
    if (!library_available("iext")) return {};
    WindowPropertyProbe probe;
    std::string warning;
    std::vector<ProbeItem> items = {
        make_item("iext", kIextTransLabel, kTransLabelHex)};
    if (!probe.probe(items, warning)) {
        return fail("wpp client iext: 探测失败: " + warning);
    }
    const ProbeBlock* block = probe.find(kIextTransLabel,
                                         client_hex(kTransLabelHex));
    if (block == nullptr) return fail("wpp client iext: 缺少结果");
    const ProbeProperty* caption = property_at(block, 0);
    if (caption == nullptr || caption->text != "测试透明") {
        return fail("wpp client iext: 标题应为 测试透明");
    }
    return {};
}

// ---------- 3. 窗口自身 169B ----------
Status test_wpp_client_window_self() {
    if (!library_available("krnln")) return {};
    WindowPropertyProbe probe;
    std::string warning;
    std::vector<ProbeItem> items = {
        make_item("krnln", kKrnlnWindow, kWindowHex)};
    if (!probe.probe(items, warning)) {
        return fail("wpp client window: 探测失败: " + warning);
    }
    const ProbeBlock* block = probe.find(kKrnlnWindow, client_hex(kWindowHex));
    if (block == nullptr) return fail("wpp client window: 缺少结果");
    const ProbeProperty* caption = property_at(block, 0);
    if (caption == nullptr || caption->kind != ProbeValueKind::kText ||
        caption->text.find("单一窗口录单系统") == std::string::npos) {
        return fail("wpp client window: 标题不符");
    }
    return {};
}

// ---------- 4. 缺库/未知类型回退 ----------
Status test_wpp_client_fallback() {
    WindowPropertyProbe probe;
    std::string warning;
    // 不存在的库：子进程单请求失败，整体探测仍成功（不崩溃）。
    std::vector<ProbeItem> missing = {
        make_item("no_such_lib_zzz", kKrnlnButton, kButtonHex)};
    if (!probe.probe(missing, warning)) {
        return fail("wpp client fallback: 缺库不应导致整体失败: " + warning);
    }
    if (probe.find(kKrnlnButton, client_hex(kButtonHex)) != nullptr) {
        return fail("wpp client fallback: 缺库不应产生结果");
    }
    // 未知类型序号（krnln 越界）。
    WindowPropertyProbe unknown_probe;
    std::vector<ProbeItem> unknown = {
        make_item("krnln", 0x0001FFFFu, kButtonHex)};
    std::string unknown_warning;
    if (!unknown_probe.probe(unknown, unknown_warning)) {
        return {};
    }
    if (unknown_probe.find(0x0001FFFFu, client_hex(kButtonHex)) != nullptr) {
        return fail("wpp client fallback: 未知类型不应产生结果");
    }
    return {};
}

// ---------- 5. 默认跳过危险库 + 超时拆分纯函数 ----------
//
// 危险库（wke/ExuiKrnln）绝不真跑：这里只验证分类/解析/预算纯函数，以及
// 跳过发生在任何子进程之前（wke-only 列表直接返回 true 且无结果）。
Status test_wpp_skip_libraries_and_budget() {
    // 纯解析：去空白、忽略空项。
    const std::vector<std::string> parsed =
        text::parse_probe_skip_libraries(" wke ;ExuiKrnln;; ");
    if (parsed.size() != 2 || parsed[0] != "wke" ||
        parsed[1] != "ExuiKrnln") {
        return fail("wpp skip: parse_probe_skip_libraries 不符");
    }
    if (!text::parse_probe_skip_libraries("").empty()) {
        return fail("wpp skip: 空规格应解析为空");
    }

    // 超时判定与单项预算。
    if (!text::probe_error_is_timeout(
            "支持库属性探测子进程超时（5000ms）")) {
        return fail("wpp skip: 超时错误未识别");
    }
    if (text::probe_error_is_timeout("CreateProcessW 失败（错误码 2）")) {
        return fail("wpp skip: 非超时错误被误判");
    }
    if (text::probe_retry_timeout_ms(60000, 5000) != 5000 ||
        text::probe_retry_timeout_ms(1234, 5000) != 1234 ||
        text::probe_retry_timeout_ms(0, 5000) != 0) {
        return fail("wpp skip: 重试预算分配不符");
    }

    // 环境变量覆盖与恢复。
    const char* saved = std::getenv("ECXX_PROBE_SKIP_LIBS");
    const bool had_saved = saved != nullptr;
    const std::string saved_value = had_saved ? saved : std::string();
    const char* saved_verbose = std::getenv("ECXX_PROBE_VERBOSE");
    const bool had_verbose = saved_verbose != nullptr;
    const std::string saved_verbose_value =
        had_verbose ? saved_verbose : std::string();

    SetEnvironmentVariableA("ECXX_PROBE_SKIP_LIBS", nullptr);  // 默认列表
    SetEnvironmentVariableA("ECXX_PROBE_VERBOSE", nullptr);    // 默认无噪音
    const bool defaults_ok = text::is_probe_skipped_library("wke") &&
                             text::is_probe_skipped_library("WKE") &&
                             text::is_probe_skipped_library("ExuiKrnln") &&
                             text::is_probe_skipped_library("exuikrnln") &&
                             !text::is_probe_skipped_library("krnln");
    if (!defaults_ok) {
        if (had_saved) {
            SetEnvironmentVariableA("ECXX_PROBE_SKIP_LIBS",
                                    saved_value.c_str());
        } else {
            SetEnvironmentVariableA("ECXX_PROBE_SKIP_LIBS", nullptr);
        }
        if (had_verbose) {
            SetEnvironmentVariableA("ECXX_PROBE_VERBOSE",
                                    saved_verbose_value.c_str());
        } else {
            SetEnvironmentVariableA("ECXX_PROBE_VERBOSE", nullptr);
        }
        return fail("wpp skip: 默认跳过列表不符");
    }

    // wke-only 列表：默认跳过发生在启动子进程之前（不会真的 CreateUnit）。
    WindowPropertyProbe probe;
    std::string warning;
    const std::vector<ProbeItem> wke_items = {
        make_item("wke", 0x00080005u, kButtonHex)};
    const bool wke_probe_ok = probe.probe(wke_items, warning) &&
                              warning.empty() &&
                              probe.find(0x00080005u, client_hex(kButtonHex)) ==
                                  nullptr;

    SetEnvironmentVariableA("ECXX_PROBE_SKIP_LIBS", "krnln;foo");
    const bool override_ok =
        text::is_probe_skipped_library("krnln") &&
        text::is_probe_skipped_library("FOO") &&
        !text::is_probe_skipped_library("wke");
    // 空串 = 不跳过任何库。
    SetEnvironmentVariableA("ECXX_PROBE_SKIP_LIBS", "");
    const bool empty_ok = !text::is_probe_skipped_library("wke") &&
                          !text::is_probe_skipped_library("ExuiKrnln");

    if (had_saved) {
        SetEnvironmentVariableA("ECXX_PROBE_SKIP_LIBS", saved_value.c_str());
    } else {
        SetEnvironmentVariableA("ECXX_PROBE_SKIP_LIBS", nullptr);
    }
    if (had_verbose) {
        SetEnvironmentVariableA("ECXX_PROBE_VERBOSE",
                                saved_verbose_value.c_str());
    } else {
        SetEnvironmentVariableA("ECXX_PROBE_VERBOSE", nullptr);
    }

    if (!override_ok) return fail("wpp skip: 环境变量覆盖不符");
    if (!empty_ok) return fail("wpp skip: 空串应不跳过");
    if (!wke_probe_ok) return fail("wpp skip: wke 条目未在子进程前跳过");
    return {};
}

// ---------- form.json 集成（属性 + 扩展数据、默认值省略、第三方） ----------

struct ClientFormNames final : text::FormRenderNames {
    libmeta::LibMetadataSet libs;
    const WindowPropertyProbe* probe = nullptr;
    bool ready = false;

    ClientFormNames() {
        if (!libs.load("krnln")) return;
        (void)libs.load("iext");  // 第三方用例按需；缺失时属性名回退
        ready = libs.find("krnln") != nullptr;
    }

    std::string type_name(std::uint32_t code) const override {
        const std::uint32_t masked = code & ~0x20000000u;
        const std::uint32_t lib = (masked >> 16) & 0xFFFFu;
        const std::uint32_t type = masked & 0xFFFFu;
        const libmeta::LibMetadata* metadata =
            lib >= 1 ? libs.find(lib == 1 ? "krnln" : "iext") : nullptr;
        if (metadata != nullptr && type > 0) {
            if (const std::string* name = metadata->type_name(type - 1)) {
                return *name;
            }
        }
        return "<TAG>";
    }
    std::string property_name(std::uint32_t code,
                              std::uint32_t index) const override {
        const std::uint32_t masked = code & ~0x20000000u;
        const std::uint32_t lib = (masked >> 16) & 0xFFFFu;
        const std::uint32_t type = masked & 0xFFFFu;
        const libmeta::LibMetadata* metadata =
            lib >= 1 ? libs.find(lib == 1 ? "krnln" : "iext") : nullptr;
        if (metadata != nullptr && type > 0) {
            if (const std::string* name =
                    metadata->type_property_name(type - 1, index)) {
                return *name;
            }
        }
        return {};
    }
    std::string assembly_name(std::uint32_t) const override {
        return "窗口程序集_窗口1";
    }
    const ProbeBlock* probe_block(
        std::uint32_t code,
        std::span<const std::uint8_t> block) const override {
        return probe == nullptr ? nullptr
                                : probe->find(code & ~0x20000000u, block);
    }
    const ProbeBlock* probe_default(std::uint32_t code) const override {
        return probe == nullptr
                   ? nullptr
                   : probe->find_default(code & ~0x20000000u);
    }
};

struct ControlSpec {
    std::uint32_t type_code = 0;
    std::string_view name;
    std::string_view hex;
};

void add_control(model::WindowModel& window, const ControlSpec& spec,
                 std::uint32_t tag) {
    model::Control control;
    control.tag = tag;
    control.type_code = spec.type_code;
    control.name = std::string(spec.name);
    control.visible = true;
    control.unknown28.assign(28, 0);
    control.extension_raw = client_hex(spec.hex);
    window.control_tags.push_back(control.tag);
    window.controls.push_back(std::move(control));
}

model::WindowModel make_window(const std::vector<ControlSpec>& specs,
                               std::string_view self_hex) {
    model::WindowModel window;
    window.name = "窗口1";
    window.object_tag = 0x5201000Au;
    window.asm_tag = 0x1901000Eu;
    window.self_tag = 0x06010009u;
    model::Control& self = window.self_entry;
    self.tag = window.self_tag;
    self.type_code = model::kWindowTypeCode;
    self.visible = true;
    self.unknown28.assign(28, 0);
    self.extension_raw = client_hex(self_hex);
    std::uint32_t tag = 0x16000001u;
    for (const ControlSpec& spec : specs) add_control(window, spec, tag++);
    window.record_count = 1 + static_cast<std::uint32_t>(window.controls.size());
    return window;
}

// 以 support_libs 表把条目交给探测客户端（与 emit_txt 收集规则一致）。
bool probe_window(WindowPropertyProbe& probe,
                  const model::WindowModel& window,
                  const model::ProgramSegment& program) {
    std::vector<ProbeItem> items;
    const auto lib_for = [&](std::uint32_t code) -> std::string {
        const std::uint32_t lib = (code >> 16) & 0xFFFFu;
        const std::uint32_t type = code & 0xFFFFu;
        if (lib == 0 || type == 0 || lib > program.support_libs.size()) {
            return {};
        }
        return program.support_libs[lib - 1].short_name;
    };
    const auto add = [&](std::uint32_t raw_code,
                         std::span<const std::uint8_t> block,
                         bool is_self) {
        if (block.empty()) return;
        std::uint32_t code = raw_code & ~0x20000000u;
        if (code == 0) {
            if (!is_self) return;
            code = model::kWindowTypeCode;
        }
        std::string lib = lib_for(code);
        if (lib.empty()) return;
        ProbeItem item;
        item.lib = std::move(lib);
        item.type_code = code;
        item.block.assign(block.begin(), block.end());
        items.push_back(std::move(item));
    };
    add(window.self_entry.type_code, window.self_entry.extension_raw, true);
    for (const model::Control& control : window.controls) {
        const std::vector<std::uint8_t> extension =
            text::form_entry_extension(window, control);
        add(control.type_code, extension, false);
    }
    if (items.empty()) return true;
    std::string warning;
    return probe.probe(items, warning);
}

model::ProgramSegment make_program(bool with_iext) {
    model::ProgramSegment program;
    model::SupportLib krnln;
    krnln.short_name = "krnln";
    program.support_libs.push_back(krnln);
    if (with_iext) {
        model::SupportLib iext;
        iext.short_name = "iext";
        program.support_libs.push_back(iext);
    }
    return program;
}

Status test_wpp_client_form_json() {
    if (!library_available("krnln")) return {};
    const model::WindowModel window =
        make_window({{kKrnlnButton, "按钮1", kButtonHex},
                     {kKrnlnLabel, "标签1", kLabelHex}},
                    "");
    const model::ProgramSegment program = make_program(false);
    WindowPropertyProbe probe;
    if (!probe_window(probe, window, program)) {
        return fail("wpp client form: 探测失败");
    }
    ClientFormNames names;
    names.probe = &probe;
    if (!names.ready) return fail("wpp client form: krnln 元数据不可用");
    model::WindowSet set;
    set.windows.push_back(window);
    const common::json::Value form = text::render_window_form(
        set.windows[0], set, 0, program, names, 0x10000, nullptr, true);
    const common::json::Value* children = form.find("子控件");
    if (children == nullptr || children->items().size() != 2) {
        return fail("wpp client form: 子控件数量不符");
    }
    const common::json::Value& button = children->items()[0];
    if (button.find("扩展数据") != nullptr) {
        return fail("wpp client form: 属性成功时不应输出扩展数据");
    }
    const common::json::Value* props = button.find("属性");
    if (props == nullptr || !props->is_object()) {
        return fail("wpp client form: 按钮缺少属性");
    }
    if (props->find("类型") != nullptr ||
        props->find("横向对齐方式") != nullptr ||
        props->find("纵向对齐方式") != nullptr) {
        return fail("wpp client form: 按钮默认值未省略");
    }
    const common::json::Value* title = props->find("标题");
    if (title == nullptr || title->as_string() != "重连") {
        return fail("wpp client form: 按钮标题不符");
    }
    const common::json::Value& label = children->items()[1];
    const common::json::Value* label_props = label.find("属性");
    if (label_props == nullptr || label.find("扩展数据") != nullptr) {
        return fail("wpp client form: 标签应只有属性");
    }
    const common::json::Value* label_title = label_props->find("标题");
    if (label_title == nullptr || label_title->as_string() != "窗口1") {
        return fail("wpp client form: 标签标题不符");
    }
    const common::json::Value* font = label_props->find("字体");
    if (font == nullptr || !font->is_object() ||
        font->find("名称") == nullptr ||
        font->find("名称原始") != nullptr) {
        return fail("wpp client form: 标签字体不应输出名称原始");
    }
    return {};
}

Status test_wpp_client_form_third_party() {
    if (!library_available("iext")) return {};
    const model::WindowModel window =
        make_window({{kIextTransLabel, "透明标签1", kTransLabelHex}}, "");
    const model::ProgramSegment program = make_program(true);
    WindowPropertyProbe probe;
    if (!probe_window(probe, window, program)) {
        return fail("wpp client form iext: 探测失败");
    }
    ClientFormNames names;
    names.probe = &probe;
    if (!names.ready) return fail("wpp client form iext: krnln 元数据不可用");
    model::WindowSet set;
    set.windows.push_back(window);
    const common::json::Value form = text::render_window_form(
        set.windows[0], set, 0, program, names, 0x10000, nullptr, true);
    const common::json::Value* children = form.find("子控件");
    if (children == nullptr || children->items().empty()) {
        return fail("wpp client form iext: 子控件缺失");
    }
    const common::json::Value* props = children->items()[0].find("属性");
    if (props == nullptr) return fail("wpp client form iext: 缺少属性");
    const common::json::Value* title = props->find("标题");
    if (title == nullptr || title->as_string() != "测试透明") {
        return fail("wpp client form iext: 标题应为 测试透明");
    }
    return {};
}

Status test_wpp_client_form_window_self() {
    if (!library_available("krnln")) return {};
    const model::WindowModel window = make_window({}, kWindowHex);
    const model::ProgramSegment program = make_program(false);
    WindowPropertyProbe probe;
    if (!probe_window(probe, window, program)) {
        return fail("wpp client form window: 探测失败");
    }
    ClientFormNames names;
    names.probe = &probe;
    if (!names.ready) return fail("wpp client form window: 元数据不可用");
    model::WindowSet set;
    set.windows.push_back(window);
    const common::json::Value form = text::render_window_form(
        set.windows[0], set, 0, program, names, 0x10000, nullptr, true);
    if (form.find("扩展数据") != nullptr) {
        return fail("wpp client form window: 属性成功时不应输出扩展数据");
    }
    const common::json::Value* props = form.find("属性");
    if (props == nullptr) return fail("wpp client form window: 缺少属性");
    const common::json::Value* title = props->find("标题");
    if (title == nullptr ||
        title->as_string().find("单一窗口录单系统") == std::string::npos) {
        return fail("wpp client form window: 标题不符");
    }
    return {};
}

Status test_wpp_client_form_fallback_and_strict() {
    if (!library_available("krnln")) return {};
    // 缺库（lib 序号 3 未在 support_libs 中）→ 只有扩展数据。
    const model::WindowModel window =
        make_window({{0x00030001u, "缺库控件", kButtonHex}}, "");
    const model::ProgramSegment program = make_program(false);
    WindowPropertyProbe probe;
    (void)probe_window(probe, window, program);
    ClientFormNames names;
    names.probe = &probe;
    if (!names.ready) return fail("wpp client form fallback: 元数据不可用");
    model::WindowSet set;
    set.windows.push_back(window);
    const common::json::Value form = text::render_window_form(
        set.windows[0], set, 0, program, names, 0x10000, nullptr, true);
    const common::json::Value* children = form.find("子控件");
    if (children == nullptr || children->items().empty()) {
        return fail("wpp client form fallback: 子控件缺失");
    }
    if (children->items()[0].find("属性") != nullptr) {
        return fail("wpp client form fallback: 缺库不应输出属性");
    }
    if (children->items()[0].find("扩展数据") == nullptr) {
        return fail("wpp client form fallback: 缺库应保留扩展数据");
    }

    // 严格模式（minimal=false）仍只输出扩展数据，不启动/使用探测。
    const model::WindowModel button_window =
        make_window({{kKrnlnButton, "按钮1", kButtonHex}}, "");
    model::WindowSet strict_set;
    strict_set.windows.push_back(button_window);
    const common::json::Value strict_form = text::render_window_form(
        strict_set.windows[0], strict_set, 0, program, names, 0x10000, nullptr,
        false);
    const common::json::Value* strict_children = strict_form.find("子控件");
    if (strict_children == nullptr || strict_children->items().empty()) {
        return fail("wpp client strict: 子控件缺失");
    }
    if (strict_children->items()[0].find("属性") != nullptr) {
        return fail("wpp client strict: 严格模式不应输出属性");
    }
    if (strict_children->items()[0].find("扩展数据") == nullptr) {
        return fail("wpp client strict: 严格模式应保留扩展数据");
    }
    return {};
}

constexpr TestCase kW5fTests[] = {
    {"wpp_client_button_label", TestGroup::kEmit,
     &test_wpp_client_button_label},
    {"wpp_client_third_party", TestGroup::kEmit,
     &test_wpp_client_third_party},
    {"wpp_client_window_self", TestGroup::kEmit,
     &test_wpp_client_window_self},
    {"wpp_client_fallback", TestGroup::kEmit, &test_wpp_client_fallback},
    {"wpp_skip_libraries_and_budget", TestGroup::kEmit,
     &test_wpp_skip_libraries_and_budget},
    {"wpp_client_form_json", TestGroup::kEmit, &test_wpp_client_form_json},
    {"wpp_client_form_third_party", TestGroup::kEmit,
     &test_wpp_client_form_third_party},
    {"wpp_client_form_window_self", TestGroup::kEmit,
     &test_wpp_client_form_window_self},
    {"wpp_client_form_fallback_strict", TestGroup::kEmit,
     &test_wpp_client_form_fallback_and_strict},
};

}  // namespace

void RegisterWindowPropertyClientTests(TestRegistry& registry) {
    registry.add("W5f", kW5fTests);
}

}  // namespace detail
}  // namespace ecxx::cli
