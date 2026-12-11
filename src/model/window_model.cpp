#include "model/window_model.h"

#include "common/encoding.h"

#include <algorithm>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace ecxx::model {
namespace {

using common::Result;
using common::Status;

constexpr std::uint8_t kMenuTagSpace = 0x26;
constexpr std::size_t kEntryHeaderLength = 20;
constexpr std::size_t kEntryNameOffset = 24;
constexpr std::size_t kUnknown28Length = 28;
constexpr std::size_t kEntryTailLength = 4;
constexpr std::size_t kMaxChildCount = 5000;

// 0x400 条目扩展区（`扩展数据`）的来源分类：设计期属性块 vs 运行期数据。
// 运行期数据（模块事件表/条目链接等）不得追加到 eform（见
// window/krnln/window_launch.h）。
//
// 属性块 = 支持库 `CPropertyInfo::SaveData` 的序列化结果，首字段是 u32
// 版本号（krnln 实测 1/2/3/4/6/7/12；第三方 iext 等同样从小版本开始）。
// 属性项取值本身没有统一上界：字体 LOGFONT 含 lfHeight=-32/lfWeight 等
// 负值，颜色高字节 0xFF，字体名是原始 GBK 字节，不能用“小值”过滤。
// 模块窗口条目的扩展区前可能有若干个 4B 零槽（事件表未用槽/对齐），属性
// 块紧随其后；真实样本 `06020070` 即 8B 零 + 版本 6 的窗口属性块，ECL
// eform 逐字节保留。
// 运行期事件表续写以方法 TAG（0x04xxxxxx/0x16xxxxxx 等）开头，远大于
// 版本号上限；4B/8B 条目间链接由最小长度排除。
// 因此判据：跳过前导 4B 零槽，首个非零 u32 落在 [1, 0xFFFF] 且候选区
// >=12B 即视为属性块。client/fusion 全部 1299 个条目与该判据对照：940 个
// 判为属性的候选区全部能在 ECL 产物中找到原文（含无尾随文本的组合框/
// 外形框属性块），事件表/链接不在其中。
constexpr std::uint32_t kMaxPropertyVersion = 0xFFFFu;
constexpr std::size_t kMaxPropertyPrefix = 32;
constexpr std::size_t kMinPropertyPayload = 12;

Status error_at(std::string message, std::size_t offset) {
    return Status::failure(std::move(message), offset);
}

Result<std::uint32_t> read_u32_at(std::span<const std::uint8_t> data,
                                  std::size_t offset, std::string_view what) {
    if (offset > data.size() || kEntryTailLength > data.size() - offset) {
        return error_at(std::string(what) + ": 越界", offset);
    }
    const std::uint32_t value =
        static_cast<std::uint32_t>(data[offset]) |
        (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
        (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
        (static_cast<std::uint32_t>(data[offset + 3]) << 24);
    return value;
}

Result<std::int32_t> read_i32_at(std::span<const std::uint8_t> data,
                                 std::size_t offset, std::string_view what) {
    auto value = read_u32_at(data, offset, what);
    if (!value.ok()) return value.status();
    return static_cast<std::int32_t>(value.value());
}

// 跨两段连续字节读取 u32（首段 extension_raw、次段 4B tail）。
// 调用方保证 offset+4 <= first.size()+second.size()。
std::uint32_t peek_u32_pair(std::span<const std::uint8_t> first,
                            std::span<const std::uint8_t> second,
                            std::size_t offset) {
    const auto byte = [&first, &second](std::size_t index) {
        return index < first.size() ? first[index]
                                    : second[index - first.size()];
    };
    return static_cast<std::uint32_t>(byte(offset)) |
           (static_cast<std::uint32_t>(byte(offset + 1)) << 8) |
           (static_cast<std::uint32_t>(byte(offset + 2)) << 16) |
           (static_cast<std::uint32_t>(byte(offset + 3)) << 24);
}

// 候选区（扩展区 + 可选的末尾 4B）是否以属性块版本号开头。前缀的 4B 零槽
// 允许出现在模块窗口条目（事件表未用槽/对齐），最多跳过 32B。
bool looks_like_property_payload(std::span<const std::uint8_t> first,
                                 std::span<const std::uint8_t> second) {
    const std::size_t total = first.size() + second.size();
    if (total < kMinPropertyPayload) return false;
    for (std::size_t offset = 0; offset + 4 <= total; offset += 4) {
        const std::uint32_t value = peek_u32_pair(first, second, offset);
        if (value != 0) return value <= kMaxPropertyVersion;
        if (offset >= kMaxPropertyPrefix) return false;
    }
    return false;
}

// 在 [from, to) 内找 NUL；找不到返回 to（调用方按“缺少 NUL”报错）。
std::size_t find_nul(std::span<const std::uint8_t> data, std::size_t from,
                     std::size_t to) {
    for (std::size_t i = from; i < to; ++i) {
        if (data[i] == 0) return i;
    }
    return to;
}

Result<std::string> decode_gbk(std::span<const std::uint8_t> data,
                               std::size_t offset, std::size_t length,
                               std::string_view what) {
    if (offset > data.size() || length > data.size() - offset) {
        return error_at(std::string(what) + ": 越界", offset);
    }
    if (length == 0) return std::string();
    bool ascii = true;
    for (std::size_t i = 0; i < length; ++i) {
        if (data[offset + i] >= 0x80) {
            ascii = false;
            break;
        }
    }
    const std::string_view bytes(
        reinterpret_cast<const char*>(data.data() + offset), length);
    if (ascii) return std::string(bytes);
    auto utf8 = common::gbk_to_utf8(bytes);
    if (!utf8.ok()) {
        return error_at(std::string(what) + ": GBK 解码失败: " +
                            utf8.status().message(),
                        offset);
    }
    return utf8.take();
}

std::string entry_label(std::size_t window_index, std::size_t entry_index,
                        bool is_self) {
    std::string label = "窗口 " + std::to_string(window_index);
    if (is_self) {
        label += " 自身条目";
    } else {
        label += " 条目 " + std::to_string(entry_index);
    }
    return label;
}

Status entry_error(const std::string& label, std::string message,
                   std::size_t offset) {
    return error_at(label + ": " + std::move(message), offset);
}

RawSpan make_span(std::span<const std::uint8_t> data, std::size_t offset,
                  std::size_t size) {
    RawSpan span;
    span.offset = offset;
    span.size = size;
    if (offset <= data.size() && size <= data.size() - offset) {
        span.bytes.assign(data.begin() + static_cast<std::ptrdiff_t>(offset),
                          data.begin() + static_cast<std::ptrdiff_t>(offset + size));
    }
    return span;
}

bool is_menu_tag(std::uint32_t tag) {
    return static_cast<std::uint8_t>(tag >> 24) == kMenuTagSpace;
}

// 控件条目（窗口自身条目也走这里，has_tail=false）。
// tail_is_extension=true 表示该条目是窗口内最后一条物理条目，末尾 4B
// 属于扩展区（属性块）而不是条目间链接。
Result<Control> decode_control(std::span<const std::uint8_t> data,
                               std::size_t window_index, std::size_t entry_index,
                               bool is_self, std::uint32_t tag,
                               std::size_t start, std::size_t end,
                               bool has_tail, bool tail_is_extension) {
    const std::string label = entry_label(window_index, entry_index, is_self);
    if (start > end || end > data.size()) {
        return entry_error(label, "条目边界非法", start);
    }
    if (end - start < 26) {
        return entry_error(label, "条目长度小于 26", start);
    }

    Control control;
    control.tag = tag;
    control.raw_span = make_span(data, start, end - start);

    auto type_code = read_u32_at(data, start, "类型码");
    if (!type_code.ok()) return entry_error(label, type_code.status().message(), start);
    control.type_code = type_code.value();

    control.header_offset = start + 4;
    control.header_raw.assign(
        data.begin() + static_cast<std::ptrdiff_t>(control.header_offset),
        data.begin() + static_cast<std::ptrdiff_t>(control.header_offset +
                                                   kEntryHeaderLength));

    const std::size_t name_nul =
        find_nul(data, start + kEntryNameOffset, end);
    if (name_nul == end) {
        return entry_error(label, "名称缺少 NUL 结尾", start + kEntryNameOffset);
    }
    auto name = decode_gbk(data, start + kEntryNameOffset,
                           name_nul - (start + kEntryNameOffset), "名称");
    if (!name.ok()) return entry_error(label, name.status().message(), start + kEntryNameOffset);
    control.name = name.take();

    // 名称 NUL 后还有 1 字节保留位，地址字段从 NUL+2 开始。
    const std::size_t fields = name_nul + 2;
    if (fields > end || 32 > end - fields) {
        return entry_error(label, "地址/父/子字段越过条目尾", fields);
    }
    auto address = read_u32_at(data, fields, "地址");
    auto x = read_i32_at(data, fields + 4, "X");
    auto y = read_i32_at(data, fields + 8, "Y");
    auto w = read_i32_at(data, fields + 12, "W");
    auto h = read_i32_at(data, fields + 16, "H");
    auto unknown1 = read_u32_at(data, fields + 20, "未知1");
    auto parent = read_u32_at(data, fields + 24, "父 TAG");
    auto child_count = read_u32_at(data, fields + 28, "子控件数");
    if (!address.ok()) return entry_error(label, address.status().message(), fields);
    if (!x.ok()) return entry_error(label, x.status().message(), fields + 4);
    if (!y.ok()) return entry_error(label, y.status().message(), fields + 8);
    if (!w.ok()) return entry_error(label, w.status().message(), fields + 12);
    if (!h.ok()) return entry_error(label, h.status().message(), fields + 16);
    if (!unknown1.ok()) return entry_error(label, unknown1.status().message(), fields + 20);
    if (!parent.ok()) return entry_error(label, parent.status().message(), fields + 24);
    if (!child_count.ok()) return entry_error(label, child_count.status().message(), fields + 28);

    control.address = address.value();
    control.x = x.value();
    control.y = y.value();
    control.w = w.value();
    control.h = h.value();
    control.unknown1 = unknown1.value();
    control.parent_tag = parent.value();

    const std::uint32_t children = child_count.value();
    const std::size_t child_table = fields + 32;
    if (children > kMaxChildCount || child_table > end ||
        children > (end - child_table) / 4) {
        return entry_error(label, "子控件数越过条目尾", fields + 28);
    }
    control.child_tags.reserve(children);
    for (std::uint32_t i = 0; i < children; ++i) {
        auto child = read_u32_at(data, child_table + 4 * i, "子控件 TAG");
        if (!child.ok()) return entry_error(label, child.status().message(), child_table + 4 * i);
        control.child_tags.push_back(child.value());
    }

    std::size_t position = child_table + 4 * children;
    if (position > end || 44 > end - position) {
        return entry_error(label, "常数/光标/标记字段越过条目尾", position);
    }
    auto constant = read_u32_at(data, position, "常数");
    if (!constant.ok()) return entry_error(label, constant.status().message(), position);
    control.constant_value = constant.value();
    for (std::size_t i = 0; i < control.cursor.size(); ++i) {
        control.cursor[i] = data[position + 4 + i];
    }
    position += 8;

    const std::size_t marker_nul = find_nul(data, position, end);
    if (marker_nul == end) {
        return entry_error(label, "标记缺少 NUL 结尾", position);
    }
    auto marker =
        decode_gbk(data, position, marker_nul - position, "标记");
    if (!marker.ok()) return entry_error(label, marker.status().message(), position);
    control.marker = marker.take();

    const std::size_t fixed = marker_nul + 1;
    if (fixed > end || 36 > end - fixed) {
        return entry_error(label, "未知2/状态/未知28 越过条目尾", fixed);
    }
    auto unknown2 = read_u32_at(data, fixed, "未知2");
    auto state = read_u32_at(data, fixed + 4, "状态");
    if (!unknown2.ok()) return entry_error(label, unknown2.status().message(), fixed);
    if (!state.ok()) return entry_error(label, state.status().message(), fixed + 4);
    control.unknown2 = unknown2.value();
    control.state = state.value();
    control.visible = (control.state & 1u) != 0;
    control.disabled = (control.state & 2u) != 0;
    control.focusable = (control.state & 4u) != 0;
    control.unknown28.assign(
        data.begin() + static_cast<std::ptrdiff_t>(fixed + 8),
        data.begin() + static_cast<std::ptrdiff_t>(fixed + 8 + kUnknown28Length));

    position = fixed + 8 + kUnknown28Length;
    std::size_t extension_end = end;
    if (has_tail && end - position >= kEntryTailLength) {
        extension_end = end - kEntryTailLength;
        control.tail_offset = extension_end;
        control.tail_raw.assign(
            data.begin() + static_cast<std::ptrdiff_t>(extension_end),
            data.begin() + static_cast<std::ptrdiff_t>(end));
    }
    control.extension_offset = position;
    control.extension_raw.assign(
        data.begin() + static_cast<std::ptrdiff_t>(position),
        data.begin() + static_cast<std::ptrdiff_t>(extension_end));

    // 分类扩展区来源：属性块以版本号开头；事件表续写/链接不符（见文件头
    // 常量注释）。末尾 4B 仅在最后一条物理条目时属于属性块。
    const std::span<const std::uint8_t> extension(
        data.data() + position, extension_end - position);
    std::span<const std::uint8_t> tail;
    if (tail_is_extension) tail = control.tail_raw;
    const bool is_property = looks_like_property_payload(extension, tail);
    control.extension_is_property = is_property;
    control.extension_tail_is_property = is_property && tail_is_extension;
    return control;
}

Result<Menu> decode_menu(std::span<const std::uint8_t> data,
                         std::size_t window_index, std::size_t entry_index,
                         std::uint32_t tag, std::size_t start, std::size_t end) {
    const std::string label = entry_label(window_index, entry_index, false);
    if (start > end || end > data.size()) {
        return entry_error(label, "条目边界非法", start);
    }
    if (end - start < 26) {
        return entry_error(label, "条目长度小于 26", start);
    }

    Menu menu;
    menu.tag = tag;
    menu.raw_span = make_span(data, start, end - start);

    auto type_code = read_u32_at(data, start, "类型码");
    if (!type_code.ok()) return entry_error(label, type_code.status().message(), start);
    menu.type_code = type_code.value();
    menu.header_raw.assign(
        data.begin() + static_cast<std::ptrdiff_t>(start + 4),
        data.begin() + static_cast<std::ptrdiff_t>(start + 4 + kEntryHeaderLength));

    const std::size_t name_nul =
        find_nul(data, start + kEntryNameOffset, end);
    if (name_nul == end) {
        return entry_error(label, "名称缺少 NUL 结尾", start + kEntryNameOffset);
    }
    auto name = decode_gbk(data, start + kEntryNameOffset,
                           name_nul - (start + kEntryNameOffset), "名称");
    if (!name.ok()) return entry_error(label, name.status().message(), start + kEntryNameOffset);
    menu.name = name.take();

    const std::size_t fields = name_nul + 2;
    if (fields > end || 12 > end - fields) {
        return entry_error(label, "热键/级别/标志越过条目尾", fields);
    }
    auto hotkey = read_u32_at(data, fields, "热键");
    auto level = read_u32_at(data, fields + 4, "级别");
    auto flags = read_u32_at(data, fields + 8, "标志");
    if (!hotkey.ok()) return entry_error(label, hotkey.status().message(), fields);
    if (!level.ok()) return entry_error(label, level.status().message(), fields + 4);
    if (!flags.ok()) return entry_error(label, flags.status().message(), fields + 8);
    menu.hotkey = hotkey.value();
    menu.level = level.value();
    menu.flags = flags.value();
    menu.visible = (menu.flags & 1u) == 0;  // bit0 不可视
    menu.disabled = (menu.flags & 2u) != 0;
    menu.selected = (menu.flags & 4u) != 0;

    const std::size_t text_start = fields + 12;
    const std::size_t text_nul = find_nul(data, text_start, end);
    if (text_nul == end) {
        return entry_error(label, "文本缺少 NUL 结尾", text_start);
    }
    auto text = decode_gbk(data, text_start, text_nul - text_start, "文本");
    if (!text.ok()) return entry_error(label, text.status().message(), text_start);
    menu.text = text.take();

    menu.mid_offset = text_nul + 1;
    menu.mid_raw.assign(
        data.begin() + static_cast<std::ptrdiff_t>(menu.mid_offset),
        data.begin() + static_cast<std::ptrdiff_t>(end));
    return menu;
}

}  // namespace

std::size_t WindowSet::control_count() const {
    std::size_t total = 0;
    for (const WindowModel& window : windows) total += window.controls.size();
    return total;
}

std::size_t WindowSet::menu_count() const {
    std::size_t total = 0;
    for (const WindowModel& window : windows) total += window.menus.size();
    return total;
}

std::size_t WindowSet::aligned_count() const {
    std::size_t total = 0;
    for (const WindowModel& window : windows) {
        if (window.aligned) ++total;
    }
    return total;
}

Result<WindowSet> WindowSet::parse(std::span<const std::uint8_t> data) {
    auto resource = ResourceSegment::parse(data);
    if (!resource.ok()) return resource.status();
    return from_resource(resource.value(), data);
}

Result<WindowSet> WindowSet::from_resource(const ResourceSegment& resource,
                                           std::span<const std::uint8_t> data) {
    WindowSet out;
    out.window_object_tags = resource.window_tags;
    out.window_address_slots = resource.window_address_slots;
    out.windows.reserve(resource.windows.size());

    for (std::size_t wi = 0; wi < resource.windows.size(); ++wi) {
        const WindowHeader& header = resource.windows[wi];
        WindowModel window;
        window.asm_tag = header.asm_tag;
        window.self_tag = header.self_tag;
        window.object_tag =
            wi < resource.window_tags.size() ? resource.window_tags[wi] : 0;
        window.name = header.name;
        window.remark = header.remark;
        window.record_count = header.record_count;
        window.total = header.total;
        window.reserved = header.reserved;
        window.control_tags = header.control_tags;
        window.entry_offsets = header.entry_offsets;
        window.raw_window_span =
            make_span(data, header.raw_offset, header.raw_length);
        window.entry_area_span =
            make_span(data, header.entry_offset, header.entry_area_size);

        if (header.record_count == 0 ||
            header.entry_offsets.size() != header.record_count) {
            return entry_error("窗口 " + std::to_string(wi),
                               "偏移表项数与 n 不一致", header.offsets_offset);
        }
        if (header.entry_offset > data.size() ||
            header.entry_area_size > data.size() - header.entry_offset) {
            return entry_error("窗口 " + std::to_string(wi),
                               "条目区越过资源段尾", header.entry_offset);
        }

        const std::size_t self_length =
            header.entry_offsets[header.record_count - 1];
        if (self_length > header.entry_area_size) {
            return entry_error("窗口 " + std::to_string(wi),
                               "自身条目长度越过条目区",
                               header.offsets_offset +
                                   4 * (header.record_count - 1));
        }

        auto self = decode_control(data, wi, 0, true, header.self_tag,
                                   header.entry_offset,
                                   header.entry_offset + self_length, false,
                                   false);
        if (!self.ok()) return self.status();
        window.self_entry = self.take();

        std::size_t next_offset = self_length;
        if (header.record_count > 1) {
            if (self_length > header.entry_area_size ||
                kEntryTailLength > header.entry_area_size - self_length) {
                return entry_error("窗口 " + std::to_string(wi),
                                   "首控件前 4B tail 越过条目区",
                                   header.entry_offset + self_length);
            }
            const std::size_t tail_offset = header.entry_offset + self_length;
            window.has_first_entry_tail = true;
            window.first_entry_tail = make_span(data, tail_offset, kEntryTailLength);
            auto tail_value = read_u32_at(data, tail_offset, "首控件前 tail");
            if (!tail_value.ok()) return tail_value.status();
            window.first_entry_tail_value = tail_value.value();
            next_offset = self_length + kEntryTailLength;
            if (header.entry_offsets[0] != next_offset) {
                return entry_error(
                    "窗口 " + std::to_string(wi),
                    "首控件偏移与自身条目/tail 不衔接: " +
                        std::to_string(header.entry_offsets[0]) + " != " +
                        std::to_string(next_offset),
                    header.offsets_offset);
            }
        } else if (self_length != header.entry_area_size) {
            return entry_error("窗口 " + std::to_string(wi),
                               "空窗口条目区未恰好耗尽: " +
                                   std::to_string(header.entry_area_size) +
                                   " != " + std::to_string(self_length),
                               header.entry_offset);
        }

        window.controls.reserve(header.record_count > 1
                                    ? header.record_count - 1
                                    : 0);
        for (std::size_t k = 0; k + 1 < header.record_count; ++k) {
            const std::size_t start_offset = header.entry_offsets[k];
            const std::size_t stop_offset =
                (k + 2 < header.record_count) ? header.entry_offsets[k + 1]
                                              : header.entry_area_size;
            const std::size_t offset_entry = header.offsets_offset + 4 * k;
            if (start_offset != next_offset) {
                return entry_error("窗口 " + std::to_string(wi),
                                   "条目 " + std::to_string(k) +
                                       " 与前一条目未衔接: " +
                                       std::to_string(start_offset) + " != " +
                                       std::to_string(next_offset),
                                   offset_entry);
            }
            if (start_offset >= stop_offset ||
                stop_offset > header.entry_area_size) {
                return entry_error("窗口 " + std::to_string(wi),
                                   "条目 " + std::to_string(k) +
                                       " 边界非法: [" +
                                       std::to_string(start_offset) + ", " +
                                       std::to_string(stop_offset) + ")",
                                   offset_entry);
            }
            const std::size_t entry_start = header.entry_offset + start_offset;
            const std::size_t entry_end = header.entry_offset + stop_offset;
            const std::uint32_t tag = header.control_tags[k];
            if (is_menu_tag(tag)) {
                auto menu = decode_menu(data, wi, k, tag, entry_start, entry_end);
                if (!menu.ok()) return menu.status();
                model::Menu entry = menu.take();
                entry.physical_index = static_cast<std::uint32_t>(k);
                entry.has_physical_index = true;
                window.menus.push_back(std::move(entry));
            } else {
                // 最后一条物理条目（k+2 == record_count）的末尾 4B 属于
                // 扩展区；菜单跟随在控件之后，所以带菜单时最后一条控件
                // 的末尾 4B 仍是条目间链接。
                const bool last_entry = k + 2 == header.record_count;
                auto control = decode_control(data, wi, k, false, tag,
                                              entry_start, entry_end, true,
                                              last_entry);
                if (!control.ok()) return control.status();
                model::Control entry = control.take();
                entry.physical_index = static_cast<std::uint32_t>(k);
                entry.has_physical_index = true;
                window.controls.push_back(std::move(entry));
            }
            next_offset = stop_offset;
        }
        if (next_offset != header.entry_area_size) {
            return entry_error("窗口 " + std::to_string(wi),
                               "条目区未恰好耗尽: " +
                                   std::to_string(next_offset) + " != " +
                                   std::to_string(header.entry_area_size),
                               header.entry_offset);
        }

        if (wi + 1 < resource.windows.size()) {
            const std::size_t slot_offset =
                header.raw_offset + header.raw_length;
            if (slot_offset > data.size() ||
                kEntryTailLength > data.size() - slot_offset) {
                return entry_error("窗口 " + std::to_string(wi),
                                   "窗口间 4B 槽位越过资源段尾", slot_offset);
            }
            window.has_inter_window_slot = true;
            window.inter_window_slot =
                make_span(data, slot_offset, kEntryTailLength);
            auto slot_value = read_u32_at(data, slot_offset, "窗口间槽位");
            if (!slot_value.ok()) return slot_value.status();
            window.inter_window_slot_value = slot_value.value();
        }

        window.aligned = true;
        out.windows.push_back(std::move(window));
    }
    return out;
}

std::vector<WindowEntryRef> ordered_entries(const WindowModel& window) {
    struct Ranked {
        WindowEntryRef ref;
        std::uint64_t order = 0;
        bool has_order = false;
    };
    std::vector<Ranked> ranked;
    ranked.reserve(window.controls.size() + window.menus.size());
    for (std::size_t i = 0; i < window.controls.size(); ++i) {
        const Control& control = window.controls[i];
        ranked.push_back({{false, i},
                          control.has_physical_index ? control.physical_index
                                                     : 0,
                          control.has_physical_index});
    }
    for (std::size_t i = 0; i < window.menus.size(); ++i) {
        const Menu& menu = window.menus[i];
        ranked.push_back({{true, i},
                          menu.has_physical_index ? menu.physical_index : 0,
                          menu.has_physical_index});
    }
    // 全部缺失：保持插入顺序（控件先序 + 菜单声明序）。
    bool any_order = false;
    for (const Ranked& item : ranked) any_order = any_order || item.has_order;
    if (any_order) {
        std::stable_sort(ranked.begin(), ranked.end(),
                         [](const Ranked& a, const Ranked& b) {
                             if (a.has_order != b.has_order) {
                                 return a.has_order;
                             }
                             if (!a.has_order) return false;
                             return a.order < b.order;
                         });
    }
    std::vector<WindowEntryRef> out;
    out.reserve(ranked.size());
    for (const Ranked& item : ranked) out.push_back(item.ref);
    return out;
}

void rebuild_control_tags(WindowModel& window) {
    const std::vector<WindowEntryRef> entries = ordered_entries(window);
    window.control_tags.clear();
    window.control_tags.reserve(entries.size());
    std::size_t position = 0;
    for (const WindowEntryRef& entry : entries) {
        std::uint32_t tag = 0;
        if (entry.menu) {
            Menu& menu = window.menus[entry.index];
            menu.physical_index = static_cast<std::uint32_t>(position);
            menu.has_physical_index = true;
            tag = menu.tag;
        } else {
            Control& control = window.controls[entry.index];
            control.physical_index = static_cast<std::uint32_t>(position);
            control.has_physical_index = true;
            tag = control.tag;
        }
        window.control_tags.push_back(tag);
        ++position;
    }
}

void restore_extension_source_flags(const WindowSet& source,
                                    WindowSet& target) {
    const std::size_t windows =
        std::min(source.windows.size(), target.windows.size());
    for (std::size_t i = 0; i < windows; ++i) {
        target.windows[i].self_entry.extension_is_property =
            source.windows[i].self_entry.extension_is_property;
        target.windows[i].self_entry.extension_tail_is_property =
            source.windows[i].self_entry.extension_tail_is_property;
        // 控件顺序不能按 vector 下标对应（见头文件说明）；TAG 在同一窗口
        // 内唯一且渲染往返不变，按 TAG 配对。
        std::unordered_map<std::uint32_t, std::size_t> target_by_tag;
        target_by_tag.reserve(target.windows[i].controls.size() * 2 + 1);
        for (std::size_t j = 0; j < target.windows[i].controls.size(); ++j) {
            target_by_tag[target.windows[i].controls[j].tag] = j;
        }
        for (const Control& control : source.windows[i].controls) {
            const auto found = target_by_tag.find(control.tag);
            if (found == target_by_tag.end()) continue;
            Control& dst = target.windows[i].controls[found->second];
            dst.extension_is_property = control.extension_is_property;
            dst.extension_tail_is_property = control.extension_tail_is_property;
        }
    }
}

}  // namespace ecxx::model
