// ecxx — 十六进制格式化（诊断/文本输出）
//
// 只做格式化，不解析。宽度、前缀、大小写全部由调用点显式给出，
// 以保证既有输出逐字节不变；各调用点的分组见
// docs/reference/structure-audit-20261118.md §5.1。
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace ecxx::common {

// 十六进制字母大小写；默认大写（当前全部调用点）。
enum class HexCase : std::uint8_t { kUpper, kLower };

// 固定 width 位（左侧补 '0'），prefix 原样前置。
// width 超过 8 时高位补 '0'（uint32_t 只有 8 个半字节）。
inline std::string format_hex_u32(std::uint32_t value, int width,
                                  std::string_view prefix = {},
                                  HexCase hex_case = HexCase::kUpper) {
    static constexpr char kUpper[] = "0123456789ABCDEF";
    static constexpr char kLower[] = "0123456789abcdef";
    const char* digits_table = hex_case == HexCase::kUpper ? kUpper : kLower;
    const std::size_t digits =
        width > 0 ? static_cast<std::size_t>(width) : std::size_t{0};
    std::string text(prefix);
    const std::size_t start = text.size();
    text.resize(start + digits, '0');
    for (std::size_t i = 0; i < digits; ++i) {
        const unsigned digit =
            i < 8 ? static_cast<unsigned>((value >> (4 * i)) & 0x0Fu) : 0u;
        text[start + digits - 1 - i] = digits_table[digit];
    }
    return text;
}

// 字节串的十六进制（无分隔符、无前缀），最多 limit 字节。
inline std::string format_hex_bytes(std::span<const std::uint8_t> bytes,
                                    std::size_t limit,
                                    HexCase hex_case = HexCase::kUpper) {
    static constexpr char kUpper[] = "0123456789ABCDEF";
    static constexpr char kLower[] = "0123456789abcdef";
    const char* digits_table = hex_case == HexCase::kUpper ? kUpper : kLower;
    const std::size_t count = bytes.size() < limit ? bytes.size() : limit;
    std::string text;
    text.reserve(count * 2);
    for (std::size_t i = 0; i < count; ++i) {
        text.push_back(digits_table[bytes[i] >> 4]);
        text.push_back(digits_table[bytes[i] & 0x0F]);
    }
    return text;
}

}  // namespace ecxx::common
