// ecxx — iext 超级列表框 `报表列`（UD1024）设计期列编解码
//
// 依据：docs/reference/iext-listview-form-codec.md。
//
// 载荷格式（无列数头、无版本、无尾随字节）：
//   repeat until end:
//     u8    flag        // 图片居右：0=否，1=是（仅 0/1 可结构化）
//     i32   image       // 图片索引，-1=无图片
//     i32   align       // 对齐：0=左、1=中、2=右（其它原样保留）
//     i32   width       // 宽度（32 位原样保留）
//     u8    title[]     // NUL 结尾 GBK 标题（可为空）
//
// 空载荷 = 0 列。decode→encode 必须逐字节相同，否则调用方回退 hex；
// t2e 数组编码为 bytes 后走现有 `__winprop write`（Notify 可写回 UD1024），
// 旧 hex 字符串保持原路径原样写字节。
#pragma once

#include "common/json.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::text {

struct IExtListViewColumn {
    std::string title;              // UTF-8 标题（可为空，不含 NUL）
    std::int32_t width = 0;         // 列宽（32 位原样）
    std::int32_t align = 0;         // 对齐：0 左 / 1 中 / 2 右（其它原样）
    std::int32_t image = -1;        // 图片索引，-1=无图片
    bool image_right = false;       // 图片是否居右（flag 字节 0/1）
};

// 库短名是否为 iext（大小写不敏感）。只有该库的 `报表列` 走本 codec。
bool is_iext_lib_name(std::string_view lib_short_name);

// `报表列` 载荷 → 结构化列。空载荷 = 0 列；要求每条记录头 ≥13B、
// flag 仅 0/1、标题有 NUL 结尾且严格 GBK、完整消费无尾随字节、
// 列数不超防御上限。
bool decode_iext_listview_columns(std::span<const std::uint8_t> bytes,
                                  std::vector<IExtListViewColumn>& out,
                                  std::string& error);

// 结构化列 → `报表列` 载荷。标题严格 UTF-8→GBK、不得含 NUL；
// `[]` 编码为 0 字节。
bool encode_iext_listview_columns(
    const std::vector<IExtListViewColumn>& columns,
    std::vector<std::uint8_t>& out, std::string& error);

// decode→encode 与原字节逐字节相同（无损判定）。
bool is_iext_listview_columns(std::span<const std::uint8_t> bytes,
                              std::vector<IExtListViewColumn>& out,
                              std::string& error);

// `报表列` 载荷 → 列对象数组（字段全部显式：标题/宽度/对齐/图片索引/
// 图片居右）。内部先做 decode→encode 无损校验；失败返回 false（回退 hex）。
bool iext_listview_columns_bytes_to_json(std::span<const std::uint8_t> bytes,
                                         common::json::Value& out,
                                         std::string& error);

// 列对象数组 → `报表列` 载荷。缺省字段：宽度 0、对齐 0、图片索引 -1、
// 图片居右 false；`标题` 必填（可为空串）。语义/类型错误写 error 并
// 返回 false；未知字段（列对象内）追加到 warnings（可为 nullptr）。
bool iext_listview_columns_json_to_bytes(
    const common::json::Value& value, std::vector<std::uint8_t>& out,
    std::string& error, std::vector<std::string>* warnings = nullptr);

}  // namespace ecxx::text
