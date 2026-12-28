// ecxx — 窗口模型 → `窗口/*.form.json` 实现（G1b 从 emit_txt 抽出）
#include "text/form_render.h"

#include "common/encoding.h"
#include "common/hash.h"
#include "common/hex.h"
#include "model/module_segment.h"
#include "model/program_segment.h"
#include "text/egrid_gridhead.h"
#include "text/form_font.h"
#include "text/iext3_pages.h"
#include "text/iext_listview_cols.h"
#include "text/form_list_values.h"
#include "text/resource_manifest.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ecxx::text {
namespace {

using common::json::Value;

// e2t 的 扩展数据/结构保留 十六进制：大写、无空格、字节原序。
std::string hex_bytes_upper(std::span<const std::uint8_t> bytes) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string text;
    text.reserve(bytes.size() * 2);
    for (const std::uint8_t byte : bytes) {
        text.push_back(kHex[byte >> 4]);
        text.push_back(kHex[byte & 0x0F]);
    }
    return text;
}

bool has_nonzero_byte(std::span<const std::uint8_t> bytes) {
    for (const std::uint8_t byte : bytes) {
        if (byte != 0) return true;
    }
    return false;
}

// 设计期属性块 → form.json `属性`（非严格 e2t）。
//
// 本层不再使用写死的类型字段表：属性值全部来自支持库运行时探测
// （text::WindowPropertyProbe，子进程 `__winprop`）。值映射：Int32/U32
// 输出非负 JSON 整数；Bool → true/false；Text 用 UTF-8；Bytes 用大写无空格
// hex；Font（UD1013，60B）展开为 LOGFONTA 字段对象；日期为 {低,高}。
// 无法结构化（非 60B 字体、未知 UD、旧版本块等）返回 false → 整条回退。

// i32 的位模式按无符号 JSON 整数输出（低于 2^31 的自然正数保持不变）。
std::int64_t unsigned_json_int(std::int32_t value) {
    if (value >= 0) return value;
    return static_cast<std::int64_t>(static_cast<std::uint32_t>(value));
}

// UD1013 为字体；其余字节集按 hex 输出。
constexpr std::uint32_t kUdFont = 1013;
// UD_CUSTOMIZE(1024)：库私有块。eGrid `表头` 由专用 codec 展开为列对象。
constexpr std::uint32_t kUdCustomize = 1024;
// 图片类 UD（`属性` 路径可外置为 `资源/窗口资源/<id><ext>`，P0）。
constexpr std::uint32_t kUdPic = 1009;
constexpr std::uint32_t kUdIcon = 1010;
constexpr std::uint32_t kUdImageList = 1023;

bool is_externalizable_image_ud(std::uint32_t ud) {
    return ud == kUdPic || ud == kUdIcon || ud == kUdImageList;
}

bool probe_property_to_json(const ProbeProperty& property, Value& out) {
    switch (property.kind) {
        case ProbeValueKind::kInt32:
            out = Value::integer(unsigned_json_int(property.i32));
            return true;
        case ProbeValueKind::kUInt32:
            out = Value::integer(static_cast<std::int64_t>(property.u32));
            return true;
        case ProbeValueKind::kDouble:
            // JSON 无法表达 NaN/Inf：退回 `扩展数据`，保证输出合法 JSON。
            if (!std::isfinite(property.f64)) return false;
            out = Value::number(property.f64);
            return true;
        case ProbeValueKind::kDate: {
            const auto read_u32 = [&](std::size_t offset) {
                return static_cast<std::uint32_t>(property.raw8[offset]) |
                       (static_cast<std::uint32_t>(property.raw8[offset + 1])
                        << 8) |
                       (static_cast<std::uint32_t>(property.raw8[offset + 2])
                        << 16) |
                       (static_cast<std::uint32_t>(property.raw8[offset + 3])
                        << 24);
            };
            Value date = Value::object();
            date.set("低", Value::integer(
                               static_cast<std::int64_t>(read_u32(0))));
            date.set("高", Value::integer(
                               static_cast<std::int64_t>(read_u32(4))));
            out = std::move(date);
            return true;
        }
        case ProbeValueKind::kBool:
            out = Value::boolean(property.boolean);
            return true;
        case ProbeValueKind::kText:
            out = Value::string(property.text);
            return true;
        case ProbeValueKind::kBytes:
            if (property.ud == kUdFont) {
                return font_bytes_to_json(property.bytes, out);
            }
            out = Value::string(hex_bytes_upper(property.bytes));
            return true;
    }
    return false;
}

const ProbeProperty* find_probe_property(const ProbeBlock& block,
                                         std::uint32_t index) {
    for (const ProbeProperty& property : block.properties) {
        if (property.index == index) return &property;
    }
    return nullptr;
}

// 数值 TAG → `0xXXXXXXXX`（人工可读；解析接受大小写/纯数字）。
std::string hex_tag(std::uint32_t tag) {
    return common::format_hex_u32(tag, 8, "0x");
}

// u32 按小端字节序写成 8 位 hex（资源头地址槽约定，与结构保留一致）。
std::string hex_u32_le(std::uint32_t value) {
    const std::uint8_t bytes[4] = {
        static_cast<std::uint8_t>(value),
        static_cast<std::uint8_t>(value >> 8),
        static_cast<std::uint8_t>(value >> 16),
        static_cast<std::uint8_t>(value >> 24)};
    return hex_bytes_upper(bytes);
}

class FormRenderer {
public:
    FormRenderer(const model::WindowModel& window,
                 const model::WindowSet& windows, std::size_t window_index,
                 const model::ProgramSegment& program_model,
                 const FormRenderNames& names, std::uint64_t source_size,
                 const std::vector<model::EventRecord>* events, bool minimal)
        : window_(window),
          windows_(windows),
          window_index_(window_index),
          program_model_(program_model),
          names_(names),
          source_size_(source_size),
          events_(events),
          minimal_(minimal) {
        method_names_shared_ = names_.method_names_map();
        if (method_names_shared_ == nullptr) {
            method_names_.reserve(program_model_.methods.size() * 2 + 1);
            for (const model::Method& method : program_model_.methods) {
                if (!method.name.empty()) {
                    method_names_.emplace(method.tag, method.name);
                }
            }
        }
        if (events_ != nullptr) {
            events_by_target_.reserve(events_->size() * 2 + 1);
            for (const model::EventRecord& record : *events_) {
                const std::uint64_t key =
                    (static_cast<std::uint64_t>(record.window_tag) << 32) |
                    record.target_tag;
                events_by_target_[key].push_back(&record);
            }
        }
        if (minimal_) needs_physical_index_ = compute_needs_physical_index();
    }

    Value render_window() const {
        const model::WindowModel& window = window_;
        Value value = Value::object();
        const model::Control& self = window.self_entry;
        if (!minimal_ || !window.remark.empty()) {
            value.set("备注", Value::string(window.remark));
        }
        if (!minimal_ || has_nonzero_byte(self.cursor)) {
            value.set("鼠标指针", Value::string(hex_bytes_upper(self.cursor)));
        }
        value.set("组件类型", Value::string("窗口"));
        if (!minimal_ || self.disabled) {
            value.set("禁止", Value::boolean(self.disabled));
        }
        append_payload(value, self.extension_raw,
                       self.type_code != 0 ? self.type_code
                                           : model::kWindowTypeCode);
        if (!minimal_ || self.h != 0) value.set("高度", Value::integer(self.h));
        if (!minimal_ || self.w != 0) value.set("宽度", Value::integer(self.w));
        if (!minimal_ || self.x != 0) value.set("左边", Value::integer(self.x));
        value.set("名称", Value::string(window.name));
        if (!minimal_ || !self.marker.empty()) {
            value.set("标记", Value::string(self.marker));
        }
        if (!minimal_ || self.y != 0) value.set("顶边", Value::integer(self.y));
        if (!minimal_ || !self.visible) {
            value.set("可视", Value::boolean(self.visible));
        }
        if (!minimal_ || self.focusable) {
            value.set("可获焦点", Value::boolean(self.focusable));
        }
        // 非严格用更直观的 `绑定程序集`；严格回环保持 `类名` 不变。
        value.set(minimal_ ? "绑定程序集" : "类名",
                  Value::string(assembly_name(window.asm_tag)));

        if (!minimal_) {
            append_root_structure(value, window);
            append_original_ids(value, window);
        } else {
            // 代码中以 `[TAG:xxxxxxxx]` 引用的窗口 TAG 必须保留，否则 t2e
            // 无法把接收者绑定到窗口/程序集；未命中的窗口保持干净输出。
            const bool object_hit =
                window.object_tag != 0 &&
                names_.needs_explicit_tag(window.object_tag);
            const bool assembly_hit =
                window.asm_tag != 0 && names_.needs_explicit_tag(window.asm_tag);
            const bool self_hit =
                window.self_tag != 0 &&
                names_.needs_explicit_tag(window.self_tag);
            if (object_hit || assembly_hit || self_hit) {
                Value ids = Value::object();
                if (object_hit) {
                    ids.set("对象TAG", Value::string(hex_tag(window.object_tag)));
                }
                if (assembly_hit) {
                    ids.set("程序集TAG", Value::string(hex_tag(window.asm_tag)));
                }
                if (self_hit) {
                    ids.set("自身TAG", Value::string(hex_tag(window.self_tag)));
                }
                value.set("原始标识", std::move(ids));
            }
        }
        append_events(value, window.object_tag, window.self_tag,
                      self.type_code);

        // et 的空名菜单占位序号按“窗口内空名出现次序”从 1 递增，
        // 与整张菜单表的下标无关；非空名菜单不消耗序号。
        std::unordered_map<std::uint32_t, std::size_t> physical;
        physical.reserve(window.control_tags.size() * 2 + 1);
        for (std::size_t i = 0; i < window.control_tags.size(); ++i) {
            physical.emplace(window.control_tags[i], i);
        }
        Value menus = Value::array();
        std::size_t empty_menu_ordinal = 0;
        for (const model::Menu& menu : window.menus) {
            if (menu.name.empty()) ++empty_menu_ordinal;
            const bool last_entry =
                !window.control_tags.empty() &&
                window.control_tags.back() == menu.tag;
            const auto position = physical.find(menu.tag);
            const std::size_t ordinal =
                position == physical.end() ? 0 : position->second;
            menus.push(render_menu(window, menu, empty_menu_ordinal, ordinal,
                                   last_entry));
        }
        if (!minimal_ || !menus.items().empty()) {
            value.set("菜单", std::move(menus));
        }

        std::vector<std::vector<std::size_t>> children;
        std::vector<std::size_t> roots;
        build_children(children, roots);
        Value sub_controls = Value::array();
        for (const std::size_t root : roots) {
            sub_controls.push(render_control(root, children, physical));
        }
        if (!minimal_ || !sub_controls.items().empty()) {
            value.set("子控件", std::move(sub_controls));
        }
        return value;
    }

private:
    // 控件树：父 → 子下标（父内顺序按 child_tags，未覆盖者按全局先序），
    // 以及窗口根的直接子控件。渲染与条目顺序推导共用。
    void build_children(std::vector<std::vector<std::size_t>>& children,
                        std::vector<std::size_t>& roots) const {
        const model::WindowModel& window = window_;
        std::unordered_map<std::uint32_t, std::size_t> index;
        index.reserve(window.controls.size() * 2 + 1);
        for (std::size_t i = 0; i < window.controls.size(); ++i) {
            index.emplace(window.controls[i].tag, i);
        }
        children.assign(window.controls.size(), std::vector<std::size_t>{});
        roots.clear();
        for (std::size_t i = 0; i < window.controls.size(); ++i) {
            const model::Control& control = window.controls[i];
            const auto parent = index.find(control.parent_tag);
            if (control.parent_tag != 0 && parent != index.end() &&
                parent->second != i) {
                children[parent->second].push_back(i);
            } else {
                roots.push_back(i);
            }
        }
        for (std::size_t parent = 0; parent < children.size(); ++parent) {
            const std::vector<std::uint32_t>& order =
                window.controls[parent].child_tags;
            if (order.empty() || children[parent].size() < 2) continue;
            std::unordered_map<std::uint32_t, std::size_t> rank;
            rank.reserve(order.size() * 2 + 1);
            for (std::size_t p = 0; p < order.size(); ++p) {
                rank.emplace(order[p], p);
            }
            std::stable_sort(
                children[parent].begin(), children[parent].end(),
                [&](std::size_t a, std::size_t b) {
                    const auto ra = rank.find(window.controls[a].tag);
                    const auto rb = rank.find(window.controls[b].tag);
                    const std::size_t va =
                        ra == rank.end() ? order.size() : ra->second;
                    const std::size_t vb =
                        rb == rank.end() ? order.size() : rb->second;
                    return va < vb;
                });
        }
    }

    void append_traversal(std::size_t index,
                          const std::vector<std::vector<std::size_t>>& children,
                          std::vector<model::WindowEntryRef>& out) const {
        out.push_back({false, index});
        for (const std::size_t child : children[index]) {
            append_traversal(child, children, out);
        }
    }

    // 无 `条目序号` 时，解析端按“控件先序 + 菜单声明序”重建物理顺序。
    // 只有该默认顺序与原始物理顺序不一致时才需要写 `条目序号`。
    bool compute_needs_physical_index() const {
        const std::vector<model::WindowEntryRef> actual =
            model::ordered_entries(window_);
        std::vector<std::vector<std::size_t>> children;
        std::vector<std::size_t> roots;
        build_children(children, roots);
        std::vector<model::WindowEntryRef> fallback;
        fallback.reserve(actual.size());
        for (const std::size_t root : roots) {
            append_traversal(root, children, fallback);
        }
        for (std::size_t i = 0; i < window_.menus.size(); ++i) {
            fallback.push_back({true, i});
        }
        if (actual.size() != fallback.size()) return true;
        for (std::size_t i = 0; i < actual.size(); ++i) {
            if (actual[i].menu != fallback[i].menu ||
                actual[i].index != fallback[i].index) {
                return true;
            }
        }
        return false;
    }

    std::string component_type(std::uint32_t type_code) const {
        std::string name = names_.type_name(type_code);
        if (name.empty() || name.front() == '<') {
            const std::uint32_t lib = (type_code >> 16) & 0xFFFFu;
            const std::uint32_t type_index = type_code & 0xFFFFu;
            if (lib > 0 && lib <= program_model_.support_libs.size() &&
                type_index > 0) {
                return program_model_.support_libs[lib - 1].short_name + ":" +
                       std::to_string(type_index - 1);
            }
        }
        return name;
    }

    std::string assembly_name(std::uint32_t tag) const {
        for (const model::Assembly& assembly : program_model_.assemblies) {
            if (assembly.tag == tag) return assembly.name;
        }
        return names_.assembly_name(tag);
    }

    // 组件类型码里的库序号 → 支持库短名（越界返回空）。
    std::string support_lib_short_name(std::uint32_t code) const {
        const std::uint32_t lib = (code >> 16) & 0xFFFFu;
        if (lib == 0 || lib > program_model_.support_libs.size()) return {};
        return program_model_.support_libs[lib - 1].short_name;
    }

    // 非严格 e2t：支持库运行时探测值 → `属性` 对象（默认值省略）。
    // 失败/未知类型/名字缺失/旧版本块一律回退（只保留 `扩展数据`），不丢字节。
    bool append_probed_property_block(
        Value& value, std::span<const std::uint8_t> extension,
        std::uint32_t type_code) const {
        const std::uint32_t code = type_code & ~0x20000000u;
        if (code == 0) return false;
        const ProbeBlock* probed = names_.probe_block(code, extension);
        if (probed == nullptr || !probed->ok) return false;
        const ProbeBlock* defaults = names_.probe_default(code);
        const std::string lib_name = support_lib_short_name(code);
        Value properties = Value::object();
        for (const ProbeProperty& property : probed->properties) {
            // 默认值不输出（默认值同样来自支持库探测，不用静态表）。
            if (defaults != nullptr && defaults->ok) {
                const ProbeProperty* fallback =
                    find_probe_property(*defaults, property.index);
                if (fallback != nullptr &&
                    probe_values_equal(property, *fallback)) {
                    continue;
                }
            }
            const std::string name =
                names_.property_name(code, property.index + 8);
            if (name.empty()) return false;  // 属性名不可解析：整条回退
            Value json_value;
            // 白名单列表型属性优先结构化；失败只对该属性回退 hex，
            // 不让整条属性块回退（与字体 60B 失败语义不同）。
            const FormListProperty list_property =
                property.kind == ProbeValueKind::kBytes
                    ? classify_form_list_property(
                          support_lib_short_name(code), name, property.ud)
                    : FormListProperty::kNone;
            bool structured = false;
            // eGrid `表头`（UD1024）：库私有 GridHead 含设计期列。只有库短名
            // eGrid、属性名 表头、UD1024 且 decode→encode 逐字节无损时才展开；
            // 默认 GH（版本 1、count 0）按默认值省略。任何失败回退 hex。
            if (property.kind == ProbeValueKind::kBytes &&
                property.ud == kUdCustomize &&
                is_egrid_lib_name(lib_name) && name == "表头") {
                EGridGridHead head;
                std::string gridhead_error;
                if (decode_gridhead(property.bytes, head, gridhead_error)) {
                    if (head.version == 1 && head.columns.empty()) {
                        continue;  // 默认表头不额外写出
                    }
                    if (is_egrid_gridhead(property.bytes, head,
                                          gridhead_error)) {
                        structured = gridhead_bytes_to_json(
                            property.bytes, json_value, gridhead_error);
                    }
                }
            }
            // iext3 `子夹管理`（UD1024）：页标题/图标/模板结构化。只有库短名
            // iext3、属性名 子夹管理、UD1024 且 decode→encode 逐字节无损时才
            // 展开；版本≠3/模板逐页不同/GBK 非法等任何失败回退 hex。
            if (!structured && property.kind == ProbeValueKind::kBytes &&
                property.ud == kUdCustomize &&
                is_iext3_lib_name(lib_name) && name == "子夹管理") {
                IExt3Pages pages;
                std::string pages_error;
                if (is_iext3_pages(property.bytes, pages, pages_error)) {
                    structured = iext3_pages_bytes_to_json(
                        property.bytes, json_value, pages_error);
                }
            }
            // iext 超级列表框 `报表列`（UD1024）：列对象数组。只有库短名
            // iext、属性名 报表列、UD1024 且 decode→encode 逐字节无损时
            // 才展开；flag 非 0/1/非法 GBK/尾随字节等任何失败回退 hex。
            if (!structured && property.kind == ProbeValueKind::kBytes &&
                property.ud == kUdCustomize &&
                is_iext_lib_name(lib_name) && name == "报表列") {
                std::string cols_error;
                structured = iext_listview_columns_bytes_to_json(
                    property.bytes, json_value, cols_error);
            }
            if (!structured && list_property == FormListProperty::kListItems) {
                std::string error;
                structured =
                    list_items_bytes_to_json(property.bytes, json_value, error);
            } else if (list_property == FormListProperty::kItemValues) {
                std::string error;
                structured = item_values_bytes_to_json(property.bytes,
                                                       json_value, error);
            }
            // 图片类属性（UD1009/1010/1023）非空字节优先外置为 `@<id>`；
            // 无 sink/失败（如 32 位 hash 仍冲突）回退 hex，字节不丢。
            if (!structured && property.kind == ProbeValueKind::kBytes &&
                is_externalizable_image_ud(property.ud) &&
                !property.bytes.empty()) {
                std::string reference;
                if (names_.externalize_property_image(property.bytes,
                                                      property.ud, reference)) {
                    json_value = Value::string("@" + reference);
                    structured = true;
                }
            }
            if (!structured && !probe_property_to_json(property, json_value)) {
                return false;
            }
            properties.set(name, std::move(json_value));
        }
        // 全默认块写成空 `属性` 会与“无属性”歧义。若真实块与支持库当前
        // 版本的默认块逐字节相同，写 `"属性默认": true`（t2e 用空 base
        // 重建默认块）；否则仍回退原始 hex，保证字节不丢。
        if (properties.members().empty()) {
            if (names_.block_equals_default(code, extension)) {
                value.set("属性默认", Value::boolean(true));
                return true;
            }
            return false;
        }
        value.set("属性", std::move(properties));
        return true;
    }

    void append_payload(Value& value, std::span<const std::uint8_t> extension,
                        std::uint32_t type_code) const {
        if (extension.empty()) {
            // 非严格：空属性块不写（解析端缺失即视为空）。
            if (!minimal_) value.set("属性", Value::object());
            return;
        }
        // 非严格 e2t：能动态探测出 `属性` 时只写 `属性`（t2e 由支持库
        // 运行时重建属性块）；全默认块/旧版本/UD 不支持/库缺失/探测失败/
        // 严格模式才回退原生 `扩展数据`。
        if (minimal_ &&
            append_probed_property_block(value, extension, type_code)) {
            return;
        }
        value.set("扩展数据", Value::string(hex_bytes_upper(extension)));
    }

    static void append_structure(Value& value,
                                 std::span<const std::uint8_t> unknown28,
                                 std::span<const std::uint8_t> tail) {
        Value keep = Value::object();
        if (has_nonzero_byte(unknown28)) {
            keep.set("未知28", Value::string(hex_bytes_upper(unknown28)));
        }
        if (!tail.empty()) {
            keep.set("尾", Value::string(hex_bytes_upper(tail)));
        }
        if (!keep.members().empty()) value.set("结构保留", std::move(keep));
    }

    // 窗口根 结构保留：自身事件表 + 资源头地址槽 + 首控件前尾 + 窗口间槽。
    // 地址槽归属见 docs/reference/window-json-roundtrip.md §5.1：
    // 窗口 i 写 slots[i]；最后一个窗口另写 slots[N]，避免重复。
    void append_root_structure(Value& value,
                               const model::WindowModel& window) const {
        Value keep = Value::object();
        if (has_nonzero_byte(window.self_entry.unknown28)) {
            keep.set("未知28",
                     Value::string(hex_bytes_upper(window.self_entry.unknown28)));
        }
        const std::vector<std::uint32_t>& slots = windows_.window_address_slots;
        std::vector<std::uint32_t> own_slots;
        if (window_index_ < slots.size()) {
            own_slots.push_back(slots[window_index_]);
        }
        if (window_index_ + 1 == windows_.windows.size() &&
            window_index_ + 1 < slots.size()) {
            own_slots.push_back(slots[window_index_ + 1]);
        }
        if (!own_slots.empty()) {
            Value array = Value::array();
            for (const std::uint32_t slot : own_slots) {
                array.push(Value::string(hex_u32_le(slot)));
            }
            keep.set("地址槽", std::move(array));
        }
        if (window.has_first_entry_tail &&
            window.first_entry_tail.bytes.size() == 4) {
            keep.set("首控件前尾",
                     Value::string(hex_bytes_upper(window.first_entry_tail.bytes)));
        }
        if (window.has_inter_window_slot &&
            window.inter_window_slot.bytes.size() == 4) {
            keep.set("窗口间槽",
                     Value::string(hex_bytes_upper(window.inter_window_slot.bytes)));
        }
        if (!keep.members().empty()) value.set("结构保留", std::move(keep));
    }

    void append_original_ids(Value& value,
                             const model::WindowModel& window) const {
        Value ids = Value::object();
        ids.set("对象TAG", Value::string(hex_tag(window.object_tag)));
        ids.set("程序集TAG", Value::string(hex_tag(window.asm_tag)));
        ids.set("自身TAG", Value::string(hex_tag(window.self_tag)));
        // 窗口自身条目的人类字段无法表达的数值（与控件 原始标识 同构）。
        const model::Control& self = window.self_entry;
        ids.set("地址", Value::string(hex_tag(self.address)));
        ids.set("未知1", Value::integer(self.unknown1));
        ids.set("常数", Value::integer(self.constant_value));
        ids.set("未知2", Value::integer(self.unknown2));
        ids.set("状态原始", Value::integer(self.state));
        if (has_nonzero_byte(self.header_raw)) {
            ids.set("头部", Value::string(hex_bytes_upper(self.header_raw)));
        }
        value.set("原始标识", std::move(ids));
    }

    // 0x0A 事件表按 (窗口对象 TAG, 目标 TAG) 归属到窗口自身/控件/菜单。
    // 严格：数组 + 事件号/方法/方法TAG 原样保留。
    // 非严格：`{ "事件名": "方法名" }` 映射；无法解析事件名时键写 `#<事件号>`；
    // 若同一目标出现重名（映射会丢条目）则退回数组（仍不含 方法TAG）。
    void append_events(Value& value, std::uint32_t window_tag,
                       std::uint32_t target_tag,
                       std::uint32_t type_code) const {
        if (events_ == nullptr) return;
        const std::uint64_t key =
            (static_cast<std::uint64_t>(window_tag) << 32) | target_tag;
        const auto group = events_by_target_.find(key);
        if (group == events_by_target_.end() || group->second.empty()) {
            return;  // 空事件不写（解析端缺失即无事件）
        }
        const std::vector<const model::EventRecord*>& records = group->second;
        const auto& method_names =
            method_names_shared_ != nullptr ? *method_names_shared_
                                            : method_names_;
        const auto method_of = [&method_names](std::uint32_t tag) {
            const auto found = method_names.find(tag);
            return found == method_names.end() ? std::string()
                                               : found->second;
        };
        if (minimal_) {
            Value map = Value::object();
            std::unordered_map<std::string, std::size_t> seen;
            bool unique = true;
            for (const model::EventRecord* record : records) {
                std::string key = names_.event_name(type_code, record->event_id);
                if (key.empty()) key = "#" + std::to_string(record->event_id);
                if (!seen.emplace(key, seen.size()).second) {
                    unique = false;
                    break;
                }
                map.set(std::move(key), Value::string(method_of(record->method_tag)));
            }
            if (unique) {
                value.set("事件", std::move(map));
                return;
            }
        }
        Value array = Value::array();
        for (const model::EventRecord* record : records) {
            Value event = Value::object();
            const std::string method = method_of(record->method_tag);
            if (minimal_) {
                const std::string name =
                    names_.event_name(type_code, record->event_id);
                if (!name.empty()) {
                    event.set("事件", Value::string(name));
                } else {
                    event.set("事件号", Value::integer(
                        static_cast<std::int64_t>(record->event_id)));
                }
                if (!method.empty()) event.set("方法", Value::string(method));
            } else {
                event.set("事件号", Value::integer(
                    static_cast<std::int64_t>(record->event_id)));
                event.set("方法", Value::string(method));
                event.set("方法TAG",
                          Value::string(hex_tag(record->method_tag)));
            }
            array.push(std::move(event));
        }
        value.set("事件", std::move(array));
    }

    // 条目尾 4B 有两种含义：文件内偏移（可推算，et 丢弃）与运行期指针
    // （et 写入 结构保留.尾）。源文件大小是可用的判定边界。
    bool is_pointer_tail(std::span<const std::uint8_t> tail) const {
        if (!has_nonzero_byte(tail)) return false;
        if (source_size_ == 0) return true;
        if (tail.size() < 4) return true;
        const std::uint32_t value =
            static_cast<std::uint32_t>(tail[0]) |
            (static_cast<std::uint32_t>(tail[1]) << 8) |
            (static_cast<std::uint32_t>(tail[2]) << 16) |
            (static_cast<std::uint32_t>(tail[3]) << 24);
        return value >= source_size_;
    }

    bool is_last_entry_control(const model::Control& control) const {
        if (window_.control_tags.empty()) return false;
        const std::uint32_t last = window_.control_tags.back();
        return (last >> 24) != 0x26u && last == control.tag;
    }

    Value render_control(
        std::size_t index,
        const std::vector<std::vector<std::size_t>>& children,
        const std::unordered_map<std::uint32_t, std::size_t>& physical,
        int page_index = -1) const {
        const model::WindowModel& window = window_;
        const model::Control& control = window.controls[index];
        const bool last_entry = is_last_entry_control(control);

        // 窗口最后一个条目没有“条目间 4B tail”：这 4B 属于扩展数据，
        // 条目间的 4B 槽由窗口根 `结构保留.窗口间槽` 独立表达。
        std::vector<std::uint8_t> extension =
            form_entry_extension(window_, control);
        // 代码中以 `[TAG:xxxxxxxx]` 引用的控件必须保留原始 TAG（minimal 时
        // 其他对象仍省略 `原始标识`，避免无条件污染输出）。
        const bool explicit_tag =
            minimal_ && control.tag != 0 &&
            names_.needs_explicit_tag(control.tag);
        bool minimal_ids_written = false;

        Value value = Value::object();
        if (!minimal_) value.set("备注", Value::string(""));
        if (!minimal_ || has_nonzero_byte(control.cursor)) {
            value.set("鼠标指针", Value::string(hex_bytes_upper(control.cursor)));
        }
        value.set("组件类型", Value::string(component_type(control.type_code)));
        // 页边界：iext3 `高级选择夹`（PageControl）等容器用 u32 0 作
        // `child_tags` 的页分隔符。minimal 时把直接子控件的 0 基页号写成
        // `子夹索引`，父对象写 `子夹数`（= 0 的个数 + 1）；非零 TAG 顺序与
        // `子控件` 顺序不一致时改写 `原始标识.子TAG`（含 0）作字节兜底。
        // strict 已有完整 `原始标识`，不重复输出。
        bool has_page_separator = false;
        if (minimal_) {
            for (const std::uint32_t child : control.child_tags) {
                if (child == 0) {
                    has_page_separator = true;
                    break;
                }
            }
        }
        bool pages_encoded = false;
        int page_count = 0;
        std::vector<int> child_pages;
        if (has_page_separator) {
            std::vector<std::uint32_t> ordered_tags;
            ordered_tags.reserve(control.child_tags.size());
            child_pages.reserve(children[index].size());
            int page = 0;
            for (const std::uint32_t child : control.child_tags) {
                if (child == 0) {
                    ++page;
                    continue;
                }
                ordered_tags.push_back(child);
                child_pages.push_back(page);
            }
            page_count = page + 1;
            pages_encoded = ordered_tags.size() == children[index].size();
            if (pages_encoded) {
                for (std::size_t i = 0; i < ordered_tags.size(); ++i) {
                    if (window.controls[children[index][i]].tag !=
                        ordered_tags[i]) {
                        pages_encoded = false;
                        break;
                    }
                }
            }
            if (pages_encoded) {
                value.set("子夹数", Value::integer(page_count));
            } else {
                Value ids = Value::object();
                Value child_tags = Value::array();
                for (const std::uint32_t child : control.child_tags) {
                    child_tags.push(Value::string(hex_tag(child)));
                }
                ids.set("子TAG", std::move(child_tags));
                if (explicit_tag) {
                    ids.set("TAG", Value::string(hex_tag(control.tag)));
                }
                value.set("原始标识", std::move(ids));
                minimal_ids_written = true;
                child_pages.clear();
            }
        }
        if (page_index >= 0) {
            value.set("子夹索引", Value::integer(page_index));
        }
        if (!minimal_ || control.disabled) {
            value.set("禁止", Value::boolean(control.disabled));
        }
        append_payload(value, extension, control.type_code);
        // 非严格：0 值几何/默认布尔省略（解析端缺省 0 / true / false）。
        if (!minimal_ || control.h != 0) value.set("高度", Value::integer(control.h));
        if (!minimal_ || control.w != 0) value.set("宽度", Value::integer(control.w));
        if (!minimal_ || control.x != 0) value.set("左边", Value::integer(control.x));
        value.set("名称", Value::string(control.name));
        if (!minimal_ || !control.marker.empty()) {
            value.set("标记", Value::string(control.marker));
        }
        if (!minimal_ || control.y != 0) value.set("顶边", Value::integer(control.y));
        if (!minimal_ || !control.visible) {
            value.set("可视", Value::boolean(control.visible));
        }
        // 可获焦点按控件类型有不同默认值，无法仅凭 JSON 安全推断，
        // 非严格模式仍显式保留（仅在 true 时写；false 是解析端缺省）。
        if (!minimal_ || control.focusable) {
            value.set("可获焦点", Value::boolean(control.focusable));
        }

        if (!minimal_) {
            std::span<const std::uint8_t> tail;
            if (!last_entry && is_pointer_tail(control.tail_raw)) {
                tail = control.tail_raw;
            }
            append_structure(value, control.unknown28, tail);

            const auto position = physical.find(control.tag);
            if (position != physical.end()) {
                value.set("条目序号", Value::integer(
                                          static_cast<std::int64_t>(
                                              position->second)));
            }
            Value ids = Value::object();
            ids.set("TAG", Value::string(hex_tag(control.tag)));
            ids.set("父TAG", Value::string(hex_tag(control.parent_tag)));
            Value child_tags = Value::array();
            for (const std::uint32_t child : control.child_tags) {
                child_tags.push(Value::string(hex_tag(child)));
            }
            ids.set("子TAG", std::move(child_tags));
            ids.set("地址", Value::string(hex_tag(control.address)));
            ids.set("未知1", Value::integer(control.unknown1));
            ids.set("常数", Value::integer(control.constant_value));
            ids.set("未知2", Value::integer(control.unknown2));
            ids.set("状态原始", Value::integer(control.state));
            if (has_nonzero_byte(control.header_raw)) {
                ids.set("头部", Value::string(hex_bytes_upper(control.header_raw)));
            }
            value.set("原始标识", std::move(ids));
        } else {
            if (needs_physical_index_) {
                const auto position = physical.find(control.tag);
                if (position != physical.end()) {
                    value.set("条目序号", Value::integer(
                                              static_cast<std::int64_t>(
                                                  position->second)));
                }
            }
            // 页分隔兜底可能已写 `原始标识.子TAG`；此时把 TAG 合并进同一
            // 对象，不再另建一个 `原始标识`（会覆盖子TAG）。
            if (explicit_tag && !minimal_ids_written) {
                Value ids = Value::object();
                ids.set("TAG", Value::string(hex_tag(control.tag)));
                value.set("原始标识", std::move(ids));
            }
        }
        append_events(value, window.object_tag, control.tag,
                      control.type_code);

        Value sub_controls = Value::array();
        for (std::size_t i = 0; i < children[index].size(); ++i) {
            const std::size_t child = children[index][i];
            const int child_page =
                pages_encoded && i < child_pages.size() ? child_pages[i] : -1;
            sub_controls.push(
                render_control(child, children, physical, child_page));
        }
        if (!minimal_ || !sub_controls.items().empty()) {
            value.set("子控件", std::move(sub_controls));
        }
        return value;
    }

    Value render_menu(const model::WindowModel& window, const model::Menu& menu,
                      std::size_t ordinal, std::size_t position,
                      bool last_entry) const {
        Value value = Value::object();
        value.set("组件类型", Value::string("菜单"));
        if (minimal_) {
            // 非严格：只写语义字段；空名菜单不写 `名称`/占位名，
            // 解析端缺失即空名。默认值（禁止=false/选中=false/可视=true/
            // 热键=0/级别=0/文本空）省略。
            if (menu.disabled) value.set("禁止", Value::boolean(true));
            if (menu.hotkey != 0) {
                value.set("热键",
                          Value::integer(static_cast<std::int64_t>(menu.hotkey)));
            }
            if (menu.level != 0) {
                value.set("级别",
                          Value::integer(static_cast<std::int64_t>(menu.level)));
            }
            if (!menu.name.empty()) {
                value.set("名称", Value::string(menu.name));
            }
            if (menu.selected) value.set("选中", Value::boolean(true));
            if (!menu.text.empty()) value.set("文本", Value::string(menu.text));
            if (!menu.visible) value.set("可视", Value::boolean(false));
            if (needs_physical_index_) {
                value.set("条目序号",
                          Value::integer(static_cast<std::int64_t>(position)));
            }
            // 代码中以 `[TAG:xxxxxxxx]` 引用的菜单必须保留原始 TAG。
            if (menu.tag != 0 && names_.needs_explicit_tag(menu.tag)) {
                Value ids = Value::object();
                ids.set("TAG", Value::string(hex_tag(menu.tag)));
                value.set("原始标识", std::move(ids));
            }
            append_events(value, window.object_tag, menu.tag,
                          menu.type_code);
            return value;
        }
        value.set("禁止", Value::boolean(menu.disabled));
        value.set("热键", Value::integer(static_cast<std::int64_t>(menu.hotkey)));
        value.set("级别", Value::integer(static_cast<std::int64_t>(menu.level)));
        std::string name = menu.name;
        if (name.empty()) name = "菜单_a_" + std::to_string(ordinal);
        value.set("名称", Value::string(name));
        // 保留真空名（`名称` 只是 et 兼容的人类可读占位）。
        value.set("原始名称", Value::string(menu.name));
        value.set("选中", Value::boolean(menu.selected));
        value.set("文本", Value::string(menu.text));
        value.set("可视", Value::boolean(menu.visible));
        value.set("条目序号", Value::integer(static_cast<std::int64_t>(position)));

        // 非最后条目的 mid_raw 末 4B 是链接槽，单独写；最后条目完整保留。
        std::span<const std::uint8_t> body = menu.mid_raw;
        bool has_link = false;
        if (!last_entry && body.size() >= 4) {
            body = body.first(body.size() - 4);
            has_link = true;
        }
        Value keep = Value::object();
        if (has_nonzero_byte(menu.header_raw)) {
            keep.set("头部", Value::string(hex_bytes_upper(menu.header_raw)));
        }
        if (!body.empty()) {
            keep.set("中段", Value::string(hex_bytes_upper(body)));
        }
        if (has_link) {
            const std::span<const std::uint8_t> link(menu.mid_raw);
            keep.set("链接槽",
                     Value::string(hex_bytes_upper(
                         link.subspan(link.size() - 4))));
        }
        if (!keep.members().empty()) value.set("结构保留", std::move(keep));

        Value ids = Value::object();
        ids.set("TAG", Value::string(hex_tag(menu.tag)));
        value.set("原始标识", std::move(ids));
        append_events(value, window.object_tag, menu.tag, menu.type_code);
        return value;
    }

    const model::WindowModel& window_;
    const model::WindowSet& windows_;
    std::size_t window_index_ = 0;
    const model::ProgramSegment& program_model_;
    const FormRenderNames& names_;
    std::uint64_t source_size_ = 0;
    const std::vector<model::EventRecord>* events_ = nullptr;
    std::unordered_map<std::uint32_t, std::string> method_names_;
    const std::unordered_map<std::uint32_t, std::string>* method_names_shared_ =
        nullptr;
    std::unordered_map<std::uint64_t, std::vector<const model::EventRecord*>>
        events_by_target_;
    bool minimal_ = false;
    // 仅 minimal：默认“控件先序 + 菜单声明序”与原始物理顺序不一致时为真。
    bool needs_physical_index_ = false;
};

}  // namespace

bool FormImageExternalizer::externalize(std::span<const std::uint8_t> bytes,
                                        std::uint32_t ud,
                                        std::string& reference) {
    if (bytes.empty()) return false;
    // 完整 SHA-256（小写 64 hex）作为去重键；id 取其前 16 位。
    const std::string digest = lowercase_hex(common::sha256_upper_hex(bytes));
    const auto existing = by_digest_.find(digest);
    if (existing != by_digest_.end()) {
        reference = images_[existing->second].id;
        return true;
    }
    std::string id;
    for (const std::size_t hex_length : {std::size_t{16}, std::size_t{24},
                                         std::size_t{32}}) {
        std::string candidate = "img_" + digest.substr(0, hex_length);
        const auto used = id_digest_.find(candidate);
        if (used == id_digest_.end()) {
            id = std::move(candidate);
            break;
        }
        // 完整 digest 相同的情况已在上面去重；这里只可能是截断碰撞。
    }
    if (id.empty()) {
        error_ = "窗口图片 id 冲突：SHA-256 前 32 位 hex 仍与不同内容重复";
        return false;
    }
    Image image;
    image.id = id;
    // UD1023 图片组按用户确认整体是不透明 bin（不解析 MITL/不转码）。
    image.extension =
        ud == kUdImageList ? std::string(".bin") : binary_extension_for(bytes);
    image.bytes.assign(bytes.begin(), bytes.end());
    id_digest_.emplace(image.id, digest);
    by_digest_.emplace(digest, images_.size());
    reference = image.id;
    images_.push_back(std::move(image));
    return true;
}

std::vector<std::uint8_t> form_entry_extension(
    const model::WindowModel& window, const model::Control& control) {
    std::vector<std::uint8_t> extension = control.extension_raw;
    // 窗口最后一个控件条目（菜单 TAG 高字节 0x26 除外）的 tail 4B 属于
    // 属性块；其余条目的 tail 是条目间链接，不并入扩展数据。
    if (!window.control_tags.empty() &&
        window.control_tags.back() == control.tag &&
        (window.control_tags.back() >> 24) != 0x26u) {
        extension.insert(extension.end(), control.tail_raw.begin(),
                         control.tail_raw.end());
    }
    return extension;
}

Value render_window_form(const model::WindowModel& window,
                         const model::WindowSet& windows,
                         std::size_t window_index,
                         const model::ProgramSegment& program_model,
                         const FormRenderNames& names,
                         std::uint64_t source_size,
                         const std::vector<model::EventRecord>* events,
                         bool minimal) {
    FormRenderer renderer(window, windows, window_index, program_model, names,
                          source_size, events, minimal);
    return renderer.render_window();
}

}  // namespace ecxx::text
