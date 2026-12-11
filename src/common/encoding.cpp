#include "common/encoding.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <climits>
#include <string>
#include <vector>

namespace ecxx::common {
namespace {

constexpr UINT kGbkCodePage = 936;

// 线程级有损 GBK 开关；由 GbkLossyScope 管理，默认严格。
thread_local bool g_gbk_lossy_enabled = false;

// MinGW 的旧版 windows.h 可能没有定义（Vista+ 的 CP_UTF8 严格模式）。
#ifndef WC_ERR_INVALID_CHARS
constexpr DWORD WC_ERR_INVALID_CHARS = 0x00000080;
#endif

Status win32_failure(const char* what, DWORD error) {
    std::string message = what;
    message += " failed (Windows error ";
    message += std::to_string(static_cast<unsigned long>(error));
    message += ")";
    return Status::failure(std::move(message));
}

Result<std::wstring> multibyte_to_wide(UINT code_page, DWORD flags,
                                       std::string_view input) {
    if (input.empty()) return std::wstring{};
    if (input.size() > static_cast<std::size_t>(INT_MAX)) {
        return Status::failure("multibyte_to_wide: input too large");
    }
    const int input_length = static_cast<int>(input.size());
    const int length = MultiByteToWideChar(code_page, flags, input.data(), input_length,
                                           nullptr, 0);
    if (length <= 0) return win32_failure("MultiByteToWideChar", GetLastError());
    std::wstring output(static_cast<std::size_t>(length), L'\0');
    const int written = MultiByteToWideChar(code_page, flags, input.data(), input_length,
                                            output.data(), length);
    if (written != length) return win32_failure("MultiByteToWideChar", GetLastError());
    return output;
}

Result<std::string> wide_to_multibyte(UINT code_page, DWORD flags,
                                      std::wstring_view input, bool* used_default) {
    if (input.empty()) return std::string{};
    if (input.size() > static_cast<std::size_t>(INT_MAX)) {
        return Status::failure("wide_to_multibyte: input too large");
    }
    const int input_length = static_cast<int>(input.size());
    BOOL default_used = FALSE;
    const int length = WideCharToMultiByte(code_page, flags, input.data(), input_length,
                                           nullptr, 0, nullptr, &default_used);
    if (length <= 0) return win32_failure("WideCharToMultiByte", GetLastError());
    std::string output(static_cast<std::size_t>(length), '\0');
    default_used = FALSE;
    const int written = WideCharToMultiByte(code_page, flags, input.data(), input_length,
                                            output.data(), length, nullptr, &default_used);
    if (written != length) return win32_failure("WideCharToMultiByte", GetLastError());
    if (used_default != nullptr) *used_default = default_used != FALSE;
    return output;
}

// 严格 UTF-8 解码一个码点。失败返回 false（不产出 U+FFFD）。
bool decode_utf8_one(std::string_view utf8, std::size_t offset, char32_t& code_point,
                     std::size_t& length) {
    if (offset >= utf8.size()) return false;
    const auto byte = static_cast<unsigned char>(utf8[offset]);
    if (byte < 0x80) {
        code_point = byte;
        length = 1;
        return true;
    }
    std::size_t need = 0;
    char32_t value = 0;
    if ((byte & 0xE0) == 0xC0) {
        need = 1;
        value = byte & 0x1F;
    } else if ((byte & 0xF0) == 0xE0) {
        need = 2;
        value = byte & 0x0F;
    } else if ((byte & 0xF8) == 0xF0) {
        need = 3;
        value = byte & 0x07;
    } else {
        return false;
    }
    if (offset + need >= utf8.size()) return false;
    for (std::size_t i = 1; i <= need; ++i) {
        const auto next = static_cast<unsigned char>(utf8[offset + i]);
        if ((next & 0xC0) != 0x80) return false;
        value = (value << 6) | (next & 0x3F);
    }
    // 拒绝过长编码/代理项/越界码点。
    if (need == 1 && value < 0x80) return false;
    if (need == 2 && value < 0x800) return false;
    if (need == 3 && value < 0x10000) return false;
    if (value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) return false;
    code_point = value;
    length = need + 1;
    return true;
}

// 单个码点 → GBK。可表示返回 true 并写 out；不可表示返回 false。
bool encode_codepoint_gbk(char32_t code_point, std::string& out,
                          std::string* error) {
    if (code_point < 0x80) {
        out.push_back(static_cast<char>(code_point));
        return true;
    }
    std::wstring wide;
    if (code_point <= 0xFFFF) {
        wide.push_back(static_cast<wchar_t>(code_point));
    } else {
        const char32_t value = code_point - 0x10000;
        wide.push_back(static_cast<wchar_t>(0xD800 | (value >> 10)));
        wide.push_back(static_cast<wchar_t>(0xDC00 | (value & 0x3FF)));
    }
    bool used_default = false;
    auto gbk = wide_to_multibyte(kGbkCodePage, WC_NO_BEST_FIT_CHARS, wide,
                                 &used_default);
    if (!gbk.ok()) {
        if (error != nullptr) *error = gbk.status().message();
        return false;
    }
    if (used_default) return false;
    out += gbk.value();
    return true;
}

std::string hex_code_point(char32_t code_point) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string text;
    for (int shift = 20; shift >= 0; shift -= 4) {
        const char digit = kHex[(code_point >> shift) & 0x0F];
        if (text.empty() && digit == '0' && shift > 0) continue;
        text.push_back(digit);
    }
    while (text.size() < 4) text.insert(text.begin(), '0');
    return text;
}

void append_utf8(std::string& out, char32_t code_point) {
    if (code_point < 0x80) {
        out.push_back(static_cast<char>(code_point));
    } else if (code_point < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (code_point >> 6)));
        out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    } else if (code_point < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (code_point >> 12)));
        out.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (code_point >> 18)));
        out.push_back(static_cast<char>(0x80 | ((code_point >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    }
}

// 片段必须保持 UTF-8：可表示字符按原 UTF-8 码点输回（中文/· 可读），
// 不可表示字符用 \uXXXX 转义；绝不把 GBK 字节拼进 UTF-8 message。
std::string escape_snippet_codepoint(char32_t code_point, bool encodable) {
    if (code_point == '\\') return "\\\\";
    if (code_point == '"') return "\\\"";
    if (code_point < 0x20 || code_point == 0x7F) {
        return "\\u" + hex_code_point(code_point);
    }
    if (encodable) {
        std::string out;
        append_utf8(out, code_point);
        return out;
    }
    return "\\u" + hex_code_point(code_point);
}

}  // namespace

bool gbk_lossy_enabled() noexcept { return g_gbk_lossy_enabled; }

bool is_valid_utf8(std::string_view utf8) noexcept {
    std::size_t offset = 0;
    while (offset < utf8.size()) {
        char32_t code_point = 0;
        std::size_t length = 0;
        if (!decode_utf8_one(utf8, offset, code_point, length)) return false;
        offset += length;
    }
    return true;
}

GbkLossyScope::GbkLossyScope(bool enable) {
    previous_ = g_gbk_lossy_enabled;
    if (enable) g_gbk_lossy_enabled = true;
}

GbkLossyScope::~GbkLossyScope() { g_gbk_lossy_enabled = previous_; }

Result<std::string> utf8_to_gbk_strict(std::string_view utf8) {
    if (utf8.empty()) return std::string{};
    auto wide = multibyte_to_wide(CP_UTF8, MB_ERR_INVALID_CHARS, utf8);
    if (!wide.ok()) return wide.status();
    bool used_default = false;
    auto gbk = wide_to_multibyte(kGbkCodePage, WC_NO_BEST_FIT_CHARS, wide.value(),
                                 &used_default);
    if (!gbk.ok()) return gbk.status();
    if (used_default) {
        return Status::failure("utf8_to_gbk: character not representable in GBK");
    }
    return gbk;
}

Result<std::string> utf8_to_gbk(std::string_view utf8) {
    // 命令显式开启 --lossy-gbk 时按有损模式返回；默认仍是严格错误。
    if (g_gbk_lossy_enabled) {
        // 常见文本严格可表示：先走整串快速路径，只有失败才逐码点替换。
        auto strict = utf8_to_gbk_strict(utf8);
        if (strict.ok()) return strict;
        return utf8_to_gbk_lossy(utf8);
    }
    return utf8_to_gbk_strict(utf8);
}

std::optional<GbkUnencodable> find_gbk_unencodable(std::string_view utf8) {
    std::size_t offset = 0;
    std::size_t index = 0;
    while (offset < utf8.size()) {
        char32_t code_point = 0;
        std::size_t length = 0;
        if (!decode_utf8_one(utf8, offset, code_point, length)) return std::nullopt;
        if (code_point >= 0x80) {
            std::string flattened;
            std::string error;
            if (!encode_codepoint_gbk(code_point, flattened, &error)) {
                return GbkUnencodable{code_point, offset, index};
            }
        }
        offset += length;
        ++index;
    }
    return std::nullopt;
}

Result<std::string> utf8_to_gbk_lossy(
    std::string_view utf8, std::size_t* replaced,
    std::vector<GbkLossyReplacement>* replacements) {
    if (replaced != nullptr) *replaced = 0;
    if (replacements != nullptr) replacements->clear();
    if (utf8.empty()) return std::string{};
    std::string out;
    out.reserve(utf8.size());
    std::size_t offset = 0;
    std::size_t index = 0;
    std::size_t count = 0;
    while (offset < utf8.size()) {
        char32_t code_point = 0;
        std::size_t length = 0;
        if (!decode_utf8_one(utf8, offset, code_point, length)) {
            return Status::failure(
                "utf8_to_gbk_lossy: invalid UTF-8 at byte offset " +
                std::to_string(offset));
        }
        std::string encoded;
        std::string error;
        if (encode_codepoint_gbk(code_point, encoded, &error)) {
            out += encoded;
        } else {
            // Windows API 层面失败（非“不可表示”）也视为不可表示，替换为
            // '?'；调用方已在严格模式失败后才进入有损路径。
            out.push_back('?');
            ++count;
            if (replacements != nullptr) {
                replacements->push_back(
                    GbkLossyReplacement{code_point, offset, index});
            }
        }
        offset += length;
        ++index;
    }
    if (replaced != nullptr) *replaced = count;
    return out;
}

std::string format_gbk_unencodable(std::string_view utf8) {
    struct Point {
        char32_t code_point = 0;
        std::size_t offset = 0;
        std::size_t length = 0;
        bool encodable = true;
    };
    std::vector<Point> points;
    points.reserve(utf8.size());
    std::size_t offset = 0;
    std::size_t first_bad = static_cast<std::size_t>(-1);
    while (offset < utf8.size()) {
        char32_t code_point = 0;
        std::size_t length = 0;
        if (!decode_utf8_one(utf8, offset, code_point, length)) {
            return "文本不是合法 UTF-8";
        }
        Point point;
        point.code_point = code_point;
        point.offset = offset;
        point.length = length;
        if (code_point >= 0x80) {
            std::string flattened;
            std::string error;
            point.encodable = encode_codepoint_gbk(code_point, flattened, &error);
        }
        if (!point.encodable && first_bad == static_cast<std::size_t>(-1)) {
            first_bad = points.size();
        }
        points.push_back(point);
        offset += length;
    }
    if (first_bad == static_cast<std::size_t>(-1)) return {};
    const Point& bad = points[first_bad];
    // 片段以坏字符为中心，最多 72 个码点。
    constexpr std::size_t kMaxSnippet = 72;
    std::size_t start = first_bad > 24 ? first_bad - 24 : 0;
    if (start + kMaxSnippet < points.size()) {
        // 保证坏字符落在窗口内。
        if (first_bad >= start + kMaxSnippet) start = first_bad - kMaxSnippet / 2;
    }
    const std::size_t end =
        std::min(points.size(), start + kMaxSnippet);
    std::string snippet;
    if (start != 0) snippet += "…";
    for (std::size_t i = start; i < end; ++i) {
        snippet += escape_snippet_codepoint(points[i].code_point,
                                            points[i].encodable);
    }
    if (end != points.size()) snippet += "…";
    std::string message = "字符 U+" + hex_code_point(bad.code_point) +
                          " 无法表示为 GBK（UTF-8 字节偏移 " +
                          std::to_string(bad.offset) + "，字符序号 " +
                          std::to_string(first_bad) + "）；文本=\"" + snippet +
                          "\"";
    return message;
}

Result<std::string> gbk_to_utf8(std::string_view gbk) {
    if (gbk.empty()) return std::string{};
    auto wide = multibyte_to_wide(kGbkCodePage, MB_ERR_INVALID_CHARS, gbk);
    if (!wide.ok()) return wide.status();
    return wide_to_utf8(wide.value());
}

std::string gbk_to_utf8_lossy(std::span<const std::uint8_t> bytes) {
    if (bytes.empty()) return {};
    const std::string_view view(reinterpret_cast<const char*>(bytes.data()),
                                bytes.size());
    auto converted = gbk_to_utf8(view);
    if (converted.ok()) return converted.take();
    std::string out;
    out.reserve(bytes.size());
    std::size_t i = 0;
    while (i < bytes.size()) {
        const std::uint8_t byte = bytes[i];
        if (byte < 0x80) {
            out.push_back(static_cast<char>(byte));
            ++i;
            continue;
        }
        if (i + 1 < bytes.size()) {
            const std::string_view pair(
                reinterpret_cast<const char*>(bytes.data() + i), 2);
            auto pair_text = gbk_to_utf8(pair);
            out += pair_text.ok() ? pair_text.value() : "\xEF\xBF\xBD";
            i += 2;
        } else {
            out += "\xEF\xBF\xBD";
            ++i;
        }
    }
    return out;
}

std::string gbk_to_utf8_lossy(std::string_view gbk) {
    return gbk_to_utf8_lossy(std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(gbk.data()), gbk.size()));
}

std::size_t gbk_complete_prefix(std::string_view bytes) {
    // 与 gbk_to_utf8_lossy 的逐字节回退分组保持一致：ASCII 单字节，
    // 其余字节与紧随的下一字节组成一对。悬挂的非 ASCII 字节留到下次。
    std::size_t i = 0;
    const std::size_t size = bytes.size();
    while (i < size) {
        if (static_cast<std::uint8_t>(bytes[i]) < 0x80) {
            ++i;
            continue;
        }
        if (i + 1 >= size) return i;
        i += 2;
    }
    return size;
}

std::size_t utf8_complete_prefix(std::string_view bytes) {
    const std::size_t size = bytes.size();
    if (size == 0) return 0;
    std::size_t i = size - 1;
    std::size_t continuations = 0;
    while (i > 0 && continuations < 3 &&
           (static_cast<std::uint8_t>(bytes[i]) & 0xC0) == 0x80) {
        --i;
        ++continuations;
    }
    const std::uint8_t lead = static_cast<std::uint8_t>(bytes[i]);
    std::size_t needed = 0;
    if ((lead & 0x80) == 0) {
        needed = 1;
    } else if ((lead & 0xE0) == 0xC0) {
        needed = 2;
    } else if ((lead & 0xF0) == 0xE0) {
        needed = 3;
    } else if ((lead & 0xF8) == 0xF0) {
        needed = 4;
    } else {
        return size;  // 畸形 lead / 纯连续字节：原样放行
    }
    return size - i < needed ? i : size;
}

Result<std::wstring> utf8_to_wide(std::string_view utf8) {
    return multibyte_to_wide(CP_UTF8, MB_ERR_INVALID_CHARS, utf8);
}

Result<std::string> wide_to_utf8(std::wstring_view wide) {
    return wide_to_multibyte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, nullptr);
}

Result<std::string> acp_to_utf8(std::string_view acp) {
    if (acp.empty()) return std::string{};
    // 优先严格解码；某些代码页不支持 MB_ERR_INVALID_CHARS 时退回替换模式，
    // 保证命令行参数总能得到可用文本。
    auto wide = multibyte_to_wide(CP_ACP, MB_ERR_INVALID_CHARS, acp);
    if (!wide.ok()) {
        wide = multibyte_to_wide(CP_ACP, 0, acp);
        if (!wide.ok()) return wide.status();
    }
    return wide_to_utf8(wide.value());
}

unsigned int system_ansi_code_page() {
    return static_cast<unsigned int>(GetACP());
}

}  // namespace ecxx::common
