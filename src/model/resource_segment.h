// ecxx — 资源段 0x400 装载模型（顶层 / 窗口头 / 常量表）
//
// 只负责把资源段字节解析成结构视图；窗口条目本体留给 W5b。
// 所有记录保留段内原始偏移与常量块原始字节，供后续 emit_e 保真。
//
// 布局事实（2026-11-07，9 个真实样本 + 合成样本复验）：
//   顶层：  [u32 8N][窗口对象 TAG×N][地址槽×(N+1)]；N=0 时没有地址槽，
//           资源段为 [u32 0][常量表][u32 尾部]。
//   窗口：  [程序集 TAG][名长][名][备注长][备注][n][total][自身 TAG]
//           [控件 TAG×(n-1)][u32 0][偏移×n][自身条目][可选 4B tail][条目区]
//           记录长 = 20 + 名长 + 备注长 + total。
//           total 从 total 字段之后起算，含 n 个头字段/偏移/自身条目/条目区，
//           但不含记录最前面的 20 字节与名字/备注体；首条目之前有 4B tail
//           （n>1 时）且计入 total。
//           相邻窗口之间另有独立 4 字节槽位；最后一个窗口之后没有。
//   常量表：[u32 n][u32 body][TAG×n][u32 0][偏移×(n-1)][块×n]
//           body = 8n + Σ(4 + 块长)，块起点偏移相对块区起点。
//           块 = [u32 块长][u16 标志][NUL 名][NUL 备注][值]。
//   值：    0x17 f64 / 0x18 u16 逻辑 / 0x19 f64 OLE 日期 /
//           0x1A [u32 长度含 NUL][GBK][NUL] / 其他 [u32 n][n 字节]。
//   段尾：  常量表之后的剩余字节（真实样本恒为 4 字节 0），原样保留。
#pragma once

#include "common/result.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ecxx::model {

inline constexpr std::uint32_t kResourceSegmentTypeTag = 0x04007319u;

enum class ConstantKind {
    Number,
    Bool,
    Date,
    Text,
    Resource,
    Unknown,
};

// 常量值按首字节分类。raw_block 保留完整 [u32 块长][块体]，供 emit_e 原样写回。
struct Constant {
    std::uint32_t tag = 0;
    std::uint16_t flags = 0;
    std::string name;
    std::string remark;
    ConstantKind kind = ConstantKind::Unknown;
    double double_value = 0.0;  // Number / Date（OLE 日期天数）
    bool bool_value = false;    // Bool
    std::string text_utf8;      // Text
    std::vector<std::uint8_t> bytes;  // Resource 载荷；Unknown 原始值字节
    std::size_t raw_offset = 0;       // 块起点（含块长字段）
    std::vector<std::uint8_t> raw_block;  // 完整块原始字节
};

// 窗口记录头（条目本体由 W5b window_model 解析）。
struct WindowHeader {
    std::uint32_t asm_tag = 0;
    std::uint32_t self_tag = 0;
    std::string name;
    std::string remark;
    std::uint32_t name_length = 0;    // GBK 字节数（非 UTF-8）
    std::uint32_t remark_length = 0;  // GBK 字节数
    std::vector<std::uint32_t> control_tags;  // n-1 个
    std::size_t raw_offset = 0;  // 记录起点
    std::size_t raw_length = 0;  // 20 + 名长 + 备注长 + total
    std::uint32_t record_count = 0;  // n（自身 + 控件/菜单）
    std::uint32_t total = 0;
    std::uint32_t reserved = 0;       // 控件 TAG 表后的保留槽（真实样本恒 0）
    std::size_t offsets_offset = 0;   // 偏移表起点
    std::vector<std::uint32_t> entry_offsets;  // n 项；末项为自身条目长度
    std::size_t entry_offset = 0;     // 条目区起点（自身条目）
    std::size_t entry_area_size = 0;  // total - 8n - 4
};

struct ResourceSegment {
    std::vector<std::uint32_t> window_tags;
    std::vector<std::uint32_t> window_address_slots;  // N+1；N=0 时为空
    std::vector<WindowHeader> windows;
    std::vector<Constant> constants;

    std::size_t constants_offset = 0;  // 常量表 [u32 n] 起点
    std::size_t trailing_offset = 0;   // 段尾起点
    std::vector<std::uint8_t> trailing;  // 段尾原始字节（真实样本恒 4 字节 0）

    std::size_t raw_size = 0;

    // 解析资源段 0x400。错误消息带段内偏移（相对传入 span）。
    static common::Result<ResourceSegment> parse(
        std::span<const std::uint8_t> data);
};

}  // namespace ecxx::model
