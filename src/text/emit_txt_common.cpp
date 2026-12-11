// ecxx — emit_txt 共享文本/数值 helper（批 53 从 emit_txt.cpp 拆出）。
#include "text/emit_txt_internal.h"

#include <cmath>
#include <cstdio>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ecxx::text {

// CLASS-MODEL 2b：文本工程用“方法出现顺序”承载类方法声明序。e2t 按
// Assembly.method_decl_tags（程序集方法表原始顺序）输出；未列入声明表的
// 方法按 assembly.methods 物理序补末尾，保证不丢方法。返回下标而非指针，
// 调用方按 Program.methods 取。
std::vector<std::uint32_t> ordered_assembly_method_indices(
    const ast::Program& program, const ast::Assembly& assembly) {
    std::vector<std::uint32_t> order;
    const std::uint32_t begin = assembly.methods.begin;
    const std::uint32_t count = assembly.methods.count;
    if (begin > program.methods.size() ||
        count > program.methods.size() - begin) {
        return order;
    }
    order.reserve(count);
    std::vector<std::uint8_t> picked(count, 0);
    std::unordered_map<std::uint32_t, std::uint32_t> offset_by_tag;
    offset_by_tag.reserve(static_cast<std::size_t>(count) * 2 + 1);
    for (std::uint32_t i = 0; i < count; ++i) {
        offset_by_tag.emplace(program.methods[begin + i].tag, i);
    }
    for (const std::uint32_t decl_tag : assembly.method_decl_tags) {
        const auto found = offset_by_tag.find(decl_tag);
        if (found == offset_by_tag.end()) continue;
        if (picked[found->second] != 0) continue;
        picked[found->second] = 1;
        order.push_back(begin + found->second);
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        if (picked[i] == 0) order.push_back(begin + i);
    }
    return order;
}

std::string hex8_upper(std::uint32_t value) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string text(8, '0');
    for (int i = 7; i >= 0; --i) {
        text[static_cast<std::size_t>(i)] = kHex[value & 0x0F];
        value >>= 4;
    }
    return text;
}

std::string hex_bytes_upper(std::span<const std::uint8_t> bytes) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string text;
    text.reserve(bytes.size() * 2);
    for (const std::uint8_t byte : bytes) {
        text.push_back(kHex[byte >> 4]);
        text.push_back(kHex[byte & 0x0F]);
    }
    return text;
}

std::string tag_hex(std::uint32_t tag) {
    return "0x" + hex8_upper(tag);
}

bool is_missing_name(std::string_view name) {
    if (name.empty()) return true;
    bool all_ascii_space = true;
    for (const char ch : name) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte != 0x09u && byte != 0x0Au && byte != 0x0Bu &&
            byte != 0x0Cu && byte != 0x0Du && byte != 0x20u) {
            all_ascii_space = false;
            break;
        }
    }
    if (all_ascii_space) return true;
    // U+FFFD 替换符（EF BF BD）：GBK 解码失败的占位名视为无名。
    static constexpr char kReplacement[] = "\xEF\xBF\xBD";
    return name.find(std::string_view(kReplacement, 3)) !=
           std::string_view::npos;
}

std::string unsigned_text(std::uint32_t value) {
    return std::to_string(value);
}

// E2T_实数文本：安全范围内整数值用整数串，否则 %.17g。
// %.15g 会让 π / max double 等值丢尾位（π 尾位差 1 bit、
// 1.7976931348623157e308 解析回 inf），必须用能双向无损的 17 位有效数字。
// 整数值只在 2^53 内用 %.0f：超出后整数文本会极长且 double 已不能精确
// 表示全部整数（docs/reference/t2e-strict-roundtrip-plan.md §3.9）。
std::string real_text(double value) {
    constexpr double kMaxExactInteger = 9007199254740992.0;  // 2^53
    if (std::isfinite(value) && value >= -kMaxExactInteger &&
        value <= kMaxExactInteger) {
        const double truncated = std::trunc(value);
        if (value == truncated) {
            char buffer[32];
            std::snprintf(buffer, sizeof(buffer), "%.0f", truncated);
            return buffer;
        }
    }
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

std::int64_t floor_div(std::int64_t a, std::int64_t b) {
    std::int64_t q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) --q;
    return q;
}

// OLE 日期 → [Y年M月D日H时M分S秒]。
std::string date_text(double value) {
    if (!std::isfinite(value) || value > 2958465.0 || value < -693593.0) {
        return {};
    }
    std::int64_t days = static_cast<std::int64_t>(std::floor(value));
    double remainder = value - static_cast<double>(days);
    if (remainder < 0) {
        --days;
        remainder += 1.0;
    }
    std::int64_t seconds =
        static_cast<std::int64_t>(std::floor(remainder * 86400.0 + 0.5));
    if (seconds >= 86400) {
        seconds -= 86400;
        ++days;
    }
    const std::int64_t z = days - 25569 + 719468;
    const std::int64_t era = floor_div(z, 146097);
    const std::int64_t doe = z - era * 146097;
    const std::int64_t yoe =
        (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    std::int64_t y = yoe + era * 400;
    const std::int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const std::int64_t mp = (5 * doy + 2) / 153;
    const std::int64_t dd = doy - (153 * mp + 2) / 5 + 1;
    std::int64_t mm = mp + 3;
    if (mp >= 10) mm = mp - 9;
    if (mm <= 2) ++y;
    if (y < 1 || y > 9999) return {};
    const std::int64_t hh = seconds / 3600;
    const std::int64_t mi = (seconds - hh * 3600) / 60;
    const std::int64_t ss = seconds - hh * 3600 - mi * 60;
    std::string text = "[";
    text += std::to_string(y);
    text += "年";
    text += std::to_string(mm);
    text += "月";
    text += std::to_string(dd);
    text += "日";
    text += std::to_string(hh);
    text += "时";
    text += std::to_string(mi);
    text += "分";
    text += std::to_string(ss);
    text += "秒]";
    return text;
}

}  // namespace ecxx::text
