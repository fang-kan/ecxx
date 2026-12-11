// ecxx — 文本小工具（ASCII 小写 / GUID 规范化 / trim）
//
// 这些 helper 只收敛“逐字节相同的实现”，不统一调用点语义：
// - trim 的空白集合由调用点通过 TrimAscii 显式选择，禁止隐式扩大/缩小；
// - GUID 是否去 tab 由 strip_tab 显式传入（`.e` 库表与 libmeta 口径不同）。
// 依据：docs/reference/structure-audit-20261118.md §5.1。
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace ecxx::common {

// ASCII A-Z → a-z；其余字节原样。
inline std::string ascii_lower_copy(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char ch : text) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        out.push_back(ch);
    }
    return out;
}

// ASCII 大小写不敏感比较：逐字节，仅折叠 `A-Z`；非 ASCII 原样比较。
inline bool ascii_iequal(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) return false;
    for (std::size_t i = 0; i < left.size(); ++i) {
        char a = left[i];
        char b = right[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

// 去 `{}`/`-`/空格，可选取 tab，其余字符 ASCII 小写。// strip_tab=true：bind 的 `.e` 库表口径；false：libmeta/module_import 口径。
inline std::string normalize_guid(std::string_view guid, bool strip_tab) {
    std::string out;
    out.reserve(guid.size());
    for (char ch : guid) {
        if (ch == '{' || ch == '}' || ch == '-' || ch == ' ') continue;
        if (strip_tab && ch == '\t') continue;
        out.push_back(ch >= 'A' && ch <= 'Z'
                          ? static_cast<char>(ch - 'A' + 'a')
                          : ch);
    }
    return out;
}

// ASCII 空白：空格 / tab / CR / LF / VT / FF（C isspace 的 ASCII 子集）。
inline bool is_ascii_space(char ch) {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\v' ||
           ch == '\f';
}

// 每个调用点原实现的空白集合；不得跨组“顺便统一”。
enum class TrimAscii : std::uint8_t {
    kSpaceTab,       // bind normalize_guid 后的版本串 trim
    kSpaceTabCr,     // bind 源码行 trim（保留 CR 以兼容 CRLF 行尾）
    kSpaceTabCrLf,   // 模块/静态库/目标 profile 的字段 trim
    kAsciiWhitespace,  // C isspace 六种（emit_txt）
    kControlOrQuote,  // byte <= 0x20 或 '"' / '\''（libmeta 支持库描述串）
};

inline bool ascii_blank(char ch, TrimAscii set) {
    switch (set) {
        case TrimAscii::kSpaceTab:
            return ch == ' ' || ch == '\t';
        case TrimAscii::kSpaceTabCr:
            return ch == ' ' || ch == '\t' || ch == '\r';
        case TrimAscii::kSpaceTabCrLf:
            return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
        case TrimAscii::kAsciiWhitespace:
            return is_ascii_space(ch);
        case TrimAscii::kControlOrQuote: {
            const auto byte = static_cast<unsigned char>(ch);
            return byte <= 0x20 || ch == '"' || ch == '\'';
        }
    }
    return false;
}

inline std::string_view trim_ascii_view(std::string_view text, TrimAscii set) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && ascii_blank(text[begin], set)) ++begin;
    while (end > begin && ascii_blank(text[end - 1], set)) --end;
    return text.substr(begin, end - begin);
}

inline std::string trim_ascii_copy(std::string_view text, TrimAscii set) {
    return std::string(trim_ascii_view(text, set));
}

// 全角空格 U+3000（E3 80 80）与 NBSP U+00A0（C2 A0）的匹配。
inline bool match_unicode_space_at(std::string_view text, std::size_t pos,
                                   std::size_t& width) {
    if (pos + 3 <= text.size() &&
        static_cast<unsigned char>(text[pos]) == 0xE3 &&
        static_cast<unsigned char>(text[pos + 1]) == 0x80 &&
        static_cast<unsigned char>(text[pos + 2]) == 0x80) {
        width = 3;
        return true;
    }
    if (pos + 2 <= text.size() &&
        static_cast<unsigned char>(text[pos]) == 0xC2 &&
        static_cast<unsigned char>(text[pos + 1]) == 0xA0) {
        width = 2;
        return true;
    }
    width = 0;
    return false;
}

inline std::string_view trim_unicode_space_left_view(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size()) {
        if (is_ascii_space(text[begin])) {
            ++begin;
            continue;
        }
        std::size_t width = 0;
        if (match_unicode_space_at(text, begin, width)) {
            begin += width;
            continue;
        }
        break;
    }
    return text.substr(begin);
}

inline std::string_view trim_unicode_space_right_view(std::string_view text) {
    std::size_t end = text.size();
    while (end > 0) {
        if (is_ascii_space(text[end - 1])) {
            --end;
            continue;
        }
        std::size_t width = 0;
        if (end >= 3 && match_unicode_space_at(text, end - 3, width) &&
            width == 3) {
            end -= 3;
            continue;
        }
        if (end >= 2 && match_unicode_space_at(text, end - 2, width) &&
            width == 2) {
            end -= 2;
            continue;
        }
        break;
    }
    return text.substr(0, end);
}

// ASCII 空白（六种）+ 全角空格 + NBSP。
inline std::string_view trim_unicode_space_view(std::string_view text) {
    return trim_unicode_space_right_view(trim_unicode_space_left_view(text));
}

}  // namespace ecxx::common
