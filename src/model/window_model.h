// ecxx — 资源段 0x400 窗口/控件/菜单独立模型（W5b）
//
// 把 ResourceSegment 的窗口记录展开成可读结构，同时保留每个条目的
// 原始字节与段内偏移，供 e2t / W5c / W23 使用。本层不做 eform 生成，
// 也不渲染控件属性名。
//
// 布局（2026-11-08，test1/test5/edge/client 16 窗口复验）：
//   窗口记录：
//     [程序集 TAG][名长][名][备注长][备注][n][total][自身 TAG]
//     [控件/菜单 TAG×(n-1)][保留 0][偏移×n][自身条目][可选 4B tail]
//     [控件/菜单条目…]
//   偏移[0..n-2] 是控件/菜单条目相对条目区起点的偏移，严格递增；
//   偏移[n-1] 是自身条目长度。n>1 时自身条目之后固定 4B tail，其后
//   才是第一条控件/菜单（首偏移 = 自身长 + 4）。
//
// 控件条目（TAG 高字节不是 0x26）：
//   +0  类型码 u32
//   +4  20B 头（未解释，原样保留）
//   +24 名称 NUL；之后 1B 保留
//       地址4、X4、Y4、W4、H4、未知1 4、父TAG 4、子数4、子TAG×n
//       常数4、光标4、标记 NUL、未知2 4、状态4、未知28×28
//       扩展（条目末 4B 为 tail，其余为扩展；不足 4B 时全为扩展）
//
// 菜单条目（TAG 高字节 0x26）：
//   +0  类型码 u32；+4 20B 头；+24 名称 NUL；之后 1B 保留
//       热键4、级别4、标志4、文本 NUL、中段（到条目结束，通常 24B）
//
// 状态位：bit0 可视、bit1 禁止、bit2 可获焦点。
// 菜单标志：bit0 不可视、bit1 禁止、bit2 选中。
#pragma once

#include "common/result.h"
#include "model/resource_segment.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ecxx::model {

// 窗口自身（krnln types[0]）的类型码：库序号 0、类型序号 0 →
// 0x00010001。原定义在已删除的静态属性表模块（window_property_stream）中，
// 现由模型层统一提供。
inline constexpr std::uint32_t kWindowTypeCode = 0x00010001u;

// 段内原始字节区间：offset 相对资源段起点，bytes 是同一区间的副本。
struct RawSpan {
    std::size_t offset = 0;
    std::size_t size = 0;
    std::vector<std::uint8_t> bytes;

    bool empty() const { return size == 0; }
    std::size_t end() const { return offset + size; }
};

// form.json `事件` 条目：事件号 + 方法名 + 原方法 TAG。
// e2t 从 0x0A 事件表生成；t2e 按方法名映射到新 TAG 后写回 0x0A。
struct EntryEvent {
    std::uint32_t event_id = 0;
    std::uint32_t method_tag = 0;
    std::string method_name;
    // form.json 来源的事件键路径（如 `子控件[0].事件.被单击`）；用于
    // check/t2e 的事件方法未解析诊断。`.e`/模块来源为空。
    std::string json_path;
};

struct Control {
    std::uint32_t tag = 0;
    std::uint32_t type_code = 0;
    std::string name;

    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t w = 0;
    std::int32_t h = 0;

    std::uint32_t parent_tag = 0;
    std::vector<std::uint32_t> child_tags;

    std::uint32_t state = 0;
    bool visible = false;    // state bit0
    bool disabled = false;   // state bit1
    bool focusable = false;  // state bit2

    // 头部/未知字段原样保留，不丢弃。
    std::uint32_t address = 0;  // 地址字段（未知指针样式）
    std::uint32_t unknown1 = 0;
    std::uint32_t constant_value = 4;  // 真实样本/et t2e 恒为 4
    std::array<std::uint8_t, 4> cursor{};
    std::string marker;
    std::uint32_t unknown2 = 0;
    std::vector<std::uint8_t> unknown28;  // 28 字节
    std::vector<std::uint8_t> header_raw;  // +4 起 20 字节
    std::size_t header_offset = 0;

    RawSpan raw_span;  // 整条条目
    std::vector<std::uint8_t> extension_raw;
    std::size_t extension_offset = 0;
    std::vector<std::uint8_t> tail_raw;  // 条目末 4B（有尾时）
    std::size_t tail_offset = 0;

    // extension_raw/tail_raw 的来源。txt `form.json` 的 `扩展数据` 是窗口/
    // 控件属性块，ECL 会逐字节追加到 eform 条目尾；.e/模块原始条目的扩展区
    // 既可能是属性块（设计期标题等），也可能是事件表/链接等运行期数据。
    // form_json 解析时置 true；0x400 decode 按属性块结构分类后置位。
    bool extension_is_property = false;
    // tail_raw 是否属于属性块。.e decode 中只有窗口内最后一条物理条目的
    // 末尾 4B 属于属性块，其余条目的末尾 4B 是条目间链接，追加 eform 时
    // 必须排除；txt 来源默认按属性块处理（保持既有语义）。
    bool extension_tail_is_property = true;

    // form.json `事件`（模块/应用窗口事件表；e2t 写出，t2e 重建 0x0A）。
    std::vector<EntryEvent> events;

    // 物理条目序号（窗口内 controls+menus 的原始顺序，0 基）。form JSON
    // `条目序号` 与 0x400 偏移顺序写出；缺失时 writer 回退“控件先序 +
    // 菜单声明序”。
    std::uint32_t physical_index = 0;
    bool has_physical_index = false;
};

struct Menu {
    std::uint32_t tag = 0;
    std::uint32_t type_code = 0;
    std::string name;

    std::uint32_t hotkey = 0;
    std::uint32_t level = 0;
    std::uint32_t flags = 0;
    bool visible = false;    // !(flags bit0)
    bool disabled = false;   // flags bit1
    bool selected = false;   // flags bit2

    std::string text;
    std::vector<std::uint8_t> mid_raw;  // 文本 NUL 之后到条目结束（含链接槽）
    std::size_t mid_offset = 0;
    std::vector<std::uint8_t> header_raw;  // +4 起 20 字节
    // true 表示 mid_raw 末 4B 是本条目与下一物理条目之间的链接槽；
    // false 表示 mid_raw 就是正文（最后条目或旧 JSON）。
    bool mid_has_link = false;

    RawSpan raw_span;

    // form.json `事件`。
    std::vector<EntryEvent> events;

    // 物理条目序号，语义同 Control::physical_index。
    std::uint32_t physical_index = 0;
    bool has_physical_index = false;
};

struct WindowModel {
    std::uint32_t asm_tag = 0;
    std::uint32_t self_tag = 0;
    std::uint32_t object_tag = 0;  // 资源段窗口头对象 TAG（按顺序对应）
    std::string name;
    std::string remark;

    std::uint32_t record_count = 0;  // n（自身 + 控件/菜单）
    std::uint32_t total = 0;         // 记录 total（含自身/偏移/条目区）
    std::uint32_t reserved = 0;      // 控件 TAG 表后的保留槽
    std::vector<std::uint32_t> control_tags;  // n-1 个，按偏移顺序
    std::vector<std::uint32_t> entry_offsets;  // n 个；末项为自身条目长

    Control self_entry;  // 窗口自身条目（has_tail=false）
    std::vector<Control> controls;
    std::vector<Menu> menus;

    // 控件/菜单类型码高字所属的库短名表（0 基）。模块导入的窗口保留模块
    // 自己的库表顺序，typeinfos 解析按短名归一到工程库表；工程自有窗口
    // 为空（使用 program_library_names 顺序）。
    std::vector<std::string> source_library_names;

    RawSpan raw_window_span;   // 整条窗口记录
    RawSpan entry_area_span;   // 自身条目到条目区末尾

    bool has_first_entry_tail = false;  // n>1 时固定 4B
    RawSpan first_entry_tail;
    std::uint32_t first_entry_tail_value = 0;

    bool has_inter_window_slot = false;
    RawSpan inter_window_slot;
    std::uint32_t inter_window_slot_value = 0;

    // 窗口自身事件（form.json 根 `事件`；t2e 写 0x0A 用）。
    std::vector<EntryEvent> events;

    // 条目严格按偏移/窗口边界铺满 total（解析成功时恒真）。
    bool aligned = true;

    std::size_t control_count() const { return controls.size(); }
    std::size_t menu_count() const { return menus.size(); }
};

struct WindowSet {
    std::vector<std::uint32_t> window_object_tags;
    std::vector<std::uint32_t> window_address_slots;
    std::vector<WindowModel> windows;
    // 前 N 个窗口是工程自有窗口（txt 通路在追加模块窗口前记录）；0 表示
    // 来源未知，启动窗口判定回退到 module_window_flags / TAG 段。模块窗口
    // 由 `载入` 创建，不能仅凭 TAG 猜测（工程窗口 TAG 的低 24 位可能落在
    // 0xE00000 段）。
    std::size_t project_window_count = 0;
    // 与 windows 平行：1 = 来自导入模块，0 = 工程自有窗口。非空时是
    // `.e` 资源通路的权威来源信息（按模块窗口程序集 TAG + 窗口名匹配，
    // 覆盖 t2e 把模块窗口写进 0x400 并被同名程序集复用的情形）；空表示
    // 未分类，按 project_window_count / TAG 段回退。
    std::vector<std::uint8_t> module_window_flags;

    std::size_t control_count() const;
    std::size_t menu_count() const;
    std::size_t aligned_count() const;

    // data 必须是资源段 0x400 的内容（不是整个 .e 文件）。
    static common::Result<WindowSet> parse(std::span<const std::uint8_t> data);

    // 复用已解析的 ResourceSegment（避免二次解析记录头）。
    static common::Result<WindowSet> from_resource(
        const ResourceSegment& resource, std::span<const std::uint8_t> data);
};

// 一个窗口内控件/菜单的物理条目引用（writer 写 0x400 与 TAG/偏移表用）。
struct WindowEntryRef {
    bool menu = false;
    std::size_t index = 0;
};

// 按 `physical_index` 稳定排序；全部缺失时回退“控件先序 + 菜单声明序”。
// 部分缺失时缺失项排在已指定序号之后，并保持默认相对顺序。
std::vector<WindowEntryRef> ordered_entries(const WindowModel& window);

// 按 ordered_entries 的顺序重写 control_tags，并给全部条目补齐
// physical_index（保证后续 TAG 重编号/二次转换不丢顺序）。
void rebuild_control_tags(WindowModel& window);

// txt→0x400→WindowSet 往返（render_txt_resource_windows + from_resource）
// 会重新推断扩展来源标记。把 source 上的 `extension_is_property` /
// `extension_tail_is_property` 恢复到 target：
//   - 窗口自身条目按窗口下标（窗口顺序往返不变）；
//   - 控件按 TAG 配对，不能按下标：form.json 来源的 controls 是解析/声明
//     顺序（父先于子），from_resource 的 controls 是条目物理顺序
//     （`条目序号`）。两者在真实大窗口不同，下标配对会把属性块标成
//     非属性而被 eform 丢弃。
// target 中找不到同 TAG 的控件时跳过（不猜测）。
void restore_extension_source_flags(const WindowSet& source,
                                    WindowSet& target);

}  // namespace ecxx::model
