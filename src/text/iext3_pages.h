// ecxx — iext3 高级选择夹 `子夹管理`（UD1024 Items）设计期页编解码
//
// 依据：docs/reference/form-advtab-extension.md §3.1–§3.3、
//       docs/reference/advtab-pages-codec.md。
//
// 载荷格式（两个真实样本逐字节验证）：
//   u32 version = 3
//   u32 page_count = N
//   N × { u32 title_len, u8 title[title_len] (GBK),
//         i32 icon, u8 template[88] }
//
// `icon` 是 92B 页记录首 i32（样本 -1..16，语义按“图标索引”命名）；
// 其余 88B 在两个样本的 29 页上完全一致（IDE 默认模板）。decode 要求
// 所有页模板相同；不同（或版本≠3/尾随字节/GBK 非法）即整体失败，调用方
// 回退 `扩展数据`/hex，绝不输出会丢字节的对象。
#pragma once

#include "common/json.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::text {

constexpr std::size_t kIext3PageRecordSize = 92;
constexpr std::size_t kIext3PageTemplateSize = 88;
constexpr std::uint32_t kIext3PagesVersion = 3;

struct IExt3Page {
    std::string title;      // UTF-8 标题（不含 NUL）
    std::int32_t icon = -1; // 页记录首 i32（-1=无图标；样本 -1..16）
};

struct IExt3Pages {
    std::uint32_t version = kIext3PagesVersion;
    std::vector<IExt3Page> pages;
    // 88B 页记录模板（不含首 i32）。空表示使用默认模板。
    std::vector<std::uint8_t> record_template;
};

// IDE 默认 88B 页记录模板（form-advtab-extension.md §3.3，两样本实测）。
std::span<const std::uint8_t> iext3_default_page_template();

// 库短名是否为 iext3（大小写不敏感）。只有该库的 `子夹管理` 走本 codec。
bool is_iext3_lib_name(std::string_view lib_short_name);

// Items 载荷 → 结构化页。要求 version==3、count 合理、每页完整、
// 标题可严格 GBK→UTF-8、所有页 88B 模板相同、无尾随字节。
bool decode_iext3_pages(std::span<const std::uint8_t> bytes, IExt3Pages& out,
                        std::string& error);

// 结构化页 → Items 载荷。version 必须 3；标题可严格 UTF-8→GBK 且无 NUL；
// `record_template` 为空用默认模板，否则必须 88B。
bool encode_iext3_pages(const IExt3Pages& pages,
                        std::vector<std::uint8_t>& out, std::string& error);

// decode→encode 与原字节逐字节相同（无损判定）。
bool is_iext3_pages(std::span<const std::uint8_t> bytes, IExt3Pages& out,
                    std::string& error);

// Items 载荷 → `{"版本":3,"子夹":[{标题,图标},…]}`；模板非默认时加
// `"模板":"<176 hex>"`。内部先做 decode→encode 无损校验；失败返回 false
// （调用方回退 hex）。
bool iext3_pages_bytes_to_json(std::span<const std::uint8_t> bytes,
                               common::json::Value& out, std::string& error);

// `{"版本":3,"子夹":[…]}` → Items 载荷。语义/类型错误写 error 并返回
// false；未知字段（顶层/页内）追加到 warnings（可为 nullptr）。
bool iext3_pages_json_to_bytes(const common::json::Value& value,
                               std::vector<std::uint8_t>& out,
                               std::string& error,
                               std::vector<std::string>* warnings = nullptr);

}  // namespace ecxx::text
