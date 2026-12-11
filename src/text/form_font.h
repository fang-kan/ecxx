// ecxx — form.json 字体值（60B LOGFONTA）结构化规则
//
// 设计期字体属性（libmeta UD1013）在支持库属性块里是 60 字节 LOGFONTA。
// e2t 把它展开成 JSON 字段对象，t2e 再由对象还原字节。两条方向共用本层，
// 避免规则分叉：
//   - 名称来自 lfFaceName 按 NUL 截断后的 GBK 解码；
//   - e2t **默认不再输出** `名称原始`：样本中该键全是“名称 GBK + NUL + IDE
//     未初始化残留字节”，GDI 只读到第一个 NUL，NUL 之后无运行期语义；
//   - t2e 仍兼容读取旧 json 的 `名称原始`（存在时优先按 raw 回写）；
//   - 无 `名称原始` 时按“名称 GBK + NUL 补齐”重建，超过 31B 报错。
// 严格 e2t 不渲染 `属性/字体`（整块写 `扩展数据`），因此无需额外开关。
#pragma once

#include "common/json.h"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ecxx::text {

struct FormFont {
    std::int32_t height = 0;         // lfHeight
    std::int32_t width = 0;          // lfWidth
    std::int32_t escapement = 0;     // lfEscapement
    std::int32_t orientation = 0;    // lfOrientation
    std::int32_t weight = 0;         // lfWeight
    std::uint8_t italic = 0;         // lfItalic
    std::uint8_t underline = 0;      // lfUnderline
    std::uint8_t strike_out = 0;     // lfStrikeOut
    std::uint8_t charset = 0;        // lfCharSet
    std::uint8_t out_precision = 0;  // lfOutPrecision
    std::uint8_t clip_precision = 0; // lfClipPrecision
    std::uint8_t quality = 0;        // lfQuality
    std::uint8_t pitch_and_family = 0;  // lfPitchAndFamily
    std::string face_name;              // UTF-8，按 NUL 截断解码
    std::array<std::uint8_t, 32> face_name_raw{};  // 原始 lfFaceName

    bool operator==(const FormFont&) const = default;
};

// 60B LOGFONTA → JSON 字段对象。长度不是 60 时返回 false。
bool font_bytes_to_json(std::span<const std::uint8_t> bytes,
                        common::json::Value& out);

// JSON 字段对象 → 结构化字体。错误写入 error（含“字体对象缺少字段”等
// 既有诊断用语），调用方按属性级诊断处理。
bool font_from_json(const common::json::Value& value, FormFont& out,
                    std::string& error);

// 结构化字体 → 60B LOGFONTA。face_name_raw 已按规则填好，直接写出。
bool font_to_logfonta_bytes(const FormFont& font,
                            std::vector<std::uint8_t>& out,
                            std::string& error);

}  // namespace ecxx::text
