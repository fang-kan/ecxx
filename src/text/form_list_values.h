// ecxx — form.json 列表型属性（krnln `列表项目` / `项目数值`）结构化规则
//
// 依据：docs/reference/form-combo-list-items.md
//   - `列表项目` = MFC CStringArray：u16 项数 N + N×(u32 GBK 字节长 + GBK 字节)；
//   - `项目数值` = 无项数前缀的 u32 小端数组（长度 4×N）。
//
// 白名单只认“库短名 == krnln + 属性名 ∈ {列表项目, 项目数值} + UD1024”，
// **不按 UD1024 通用解码**：eGrid `表头`、iext `表项`、`子夹管理` 等格式各异。
// 解码/编码失败返回 false + 诊断字符串，调用方对该属性回退 hex（字节不丢）。
// `列表框` / `选择列表框` 格式相同，但尚无真实块读取样本，本批不启用；
// 见 docs/backlog.md。
#pragma once

#include "common/json.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::text {

enum class FormListProperty : std::uint8_t {
    kNone,
    kListItems,   // 列表项目
    kItemValues,  // 项目数值
};

// UD_CUSTOMIZE(1024)。
constexpr std::uint32_t kUdCustomizeList = 1024;

// 白名单判定：返回该属性的结构化种类。未知/非白名单返回 kNone。
FormListProperty classify_form_list_property(std::string_view lib_short_name,
                                             std::string_view property_name,
                                             std::uint32_t ud_type);

// `列表项目` 原始字节 → UTF-8 字符串 JSON 数组。要求 u16 项数精确消费、
// 每项非空、合法 GBK、无内嵌 NUL、项数 < 0xFFFF；任一不满足返回 false。
bool list_items_bytes_to_json(std::span<const std::uint8_t> bytes,
                              common::json::Value& out, std::string& error);

// `项目数值` 原始字节 → 无符号整数 JSON 数组。长度必须是 4 的倍数。
bool item_values_bytes_to_json(std::span<const std::uint8_t> bytes,
                               common::json::Value& out, std::string& error);

// JSON 字符串数组 → `列表项目` 原始字节（u16 项数 + u32 长度 + GBK）。
// 项必须是可严格编码 GBK 的非空文本、无 NUL、项数 < 0xFFFF。
bool list_items_json_to_bytes(const common::json::Value& value,
                              std::vector<std::uint8_t>& out,
                              std::string& error);

// JSON 整数数组 → `项目数值` 原始字节（连续 u32 小端，无项数前缀）。
// 每项必须是 0..0xFFFFFFFF 的整数。
bool item_values_json_to_bytes(const common::json::Value& value,
                               std::vector<std::uint8_t>& out,
                               std::string& error);

}  // namespace ecxx::text
