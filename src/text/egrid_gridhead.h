// ecxx — 高级表格（eGrid）`表头` UD1024 GridHead 设计期列编解码
//
// 依据：docs/reference/form-egrid-extension.md §11、§11.7 与
//       docs/reference/egrid-gridhead-codec.md。
//
// eGrid 属性块偏移 132 起是 UD1024 `表头`（CFreqMem）：
//   u32 gridhead_len + gridhead[gridhead_len]
// 载荷：
//   u32 version(=1) + u32 count +
//   count × {u32 type, u32 align, u32 width, u32 marker(=2),
//            u32 title_bytes, UTF-16LE title(title_bytes, 含 NUL)}
// 记录之间无填充。
//
// 支持库 `NotifyPropertyChanged` 不支持 UD_CUSTOMIZE(1024) 写入，所以
// t2e 不能把 `表头` 交给 `__winprop write`；必须由本 codec 直接编解码并
// splice 回属性块。decode→encode 必须逐字节相同，否则调用方回退 hex
// （e2t）或诊断失败（t2e），绝不输出会丢列的 `属性`。
#pragma once

#include "common/json.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::text {

struct EGridColumn {
    std::uint32_t type = 0;    // 列类型（EGridConst；0 默认/1 文本/4 列表/5 选择/9 组件…）
    std::uint32_t align = 1;   // 对齐：1 左 / 2 中 / 3 右
    std::uint32_t width = 0;   // 像素；0 隐藏；0xFFFFFFFF(-1) 自动
    std::uint32_t marker = 2;  // 固定标记（样本恒 2，原样保留）
    std::string title;         // UTF-8 标题（不含 NUL）
};

struct EGridGridHead {
    std::uint32_t version = 1;
    std::vector<EGridColumn> columns;
};

// 库短名是否为 eGrid（大小写不敏感）。只有该库的 `表头` 走本 codec。
bool is_egrid_lib_name(std::string_view lib_short_name);

// GH 载荷 → 结构化列。要求 version==1、count 合理、每条记录完整、
// 标题字节偶数且以 UTF-16LE NUL 结尾、UTF-16LE 可严格解码、无尾随字节。
bool decode_gridhead(std::span<const std::uint8_t> bytes, EGridGridHead& out,
                     std::string& error);

// 结构化列 → GH 载荷。version 必须 1；标题非空且无内嵌 NUL；
// width 接受 -1(0xFFFFFFFF) 等 32 位值；UTF-8 必须可严格转 UTF-16。
bool encode_gridhead(const EGridGridHead& head,
                     std::vector<std::uint8_t>& out, std::string& error);

// decode→encode 与原字节逐字节相同（无损判定）。
bool is_egrid_gridhead(std::span<const std::uint8_t> bytes, EGridGridHead& out,
                       std::string& error);

// GH 载荷 → `{"版本":1,"列":[{标题,宽度,类型,对齐,标记},…]}`。
// 内部先做 decode→encode 无损校验；失败返回 false（调用方回退 hex）。
bool gridhead_bytes_to_json(std::span<const std::uint8_t> bytes,
                            common::json::Value& out, std::string& error);

// `{"版本":1,"列":[…]}` → GH 载荷。语义/类型错误写 error 并返回 false；
// 未知字段（顶层/列内）追加到 warnings（可为 nullptr），不影响编码。
bool gridhead_json_to_bytes(const common::json::Value& value,
                            std::vector<std::uint8_t>& out,
                            std::string& error,
                            std::vector<std::string>* warnings = nullptr);

}  // namespace ecxx::text
