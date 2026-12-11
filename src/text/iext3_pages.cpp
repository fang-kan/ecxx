// ecxx — iext3 `子夹管理` Items 编解码实现。
#include "text/iext3_pages.h"

#include "common/encoding.h"
#include "common/hex.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ecxx::text {
namespace {

using common::json::Value;

// 防御上限：真实样本最多 26 页；避免畸形 count 触发大分配。
constexpr std::uint32_t kMaxPages = 100000;

// IDE 默认 88B 页记录模板（FF×3, 0×3, FF×8, 0, 1, 1, 0×5）。
constexpr std::array<std::uint8_t, kIext3PageTemplateSize>
    kDefaultPageTemplate = {
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

std::uint32_t read_u32(std::span<const std::uint8_t> bytes,
                       std::size_t offset) {
    return static_cast<std::uint32_t>(bytes[offset]) |
           (static_cast<std::uint32_t>(bytes[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(bytes[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
}

std::int32_t read_i32(std::span<const std::uint8_t> bytes,
                      std::size_t offset) {
    return static_cast<std::int32_t>(read_u32(bytes, offset));
}

void write_u32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value >> 16));
    out.push_back(static_cast<std::uint8_t>(value >> 24));
}

void write_i32(std::vector<std::uint8_t>& out, std::int32_t value) {
    write_u32(out, static_cast<std::uint32_t>(value));
}

std::string hex_upper(std::span<const std::uint8_t> bytes) {
    return common::format_hex_bytes(bytes, bytes.size());
}

bool decode_hex(std::string_view text, std::vector<std::uint8_t>& out,
                std::string& error) {
    out.clear();
    if (text.size() % 2 != 0) {
        error = "hex 长度为奇数";
        return false;
    }
    const auto nibble = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };
    out.reserve(text.size() / 2);
    for (std::size_t i = 0; i + 1 < text.size(); i += 2) {
        const int high = nibble(text[i]);
        const int low = nibble(text[i + 1]);
        if (high < 0 || low < 0) {
            out.clear();
            error = "hex 含非法字符";
            return false;
        }
        out.push_back(static_cast<std::uint8_t>((high << 4) | low));
    }
    return true;
}

}  // namespace

std::span<const std::uint8_t> iext3_default_page_template() {
    return std::span<const std::uint8_t>(kDefaultPageTemplate.data(),
                                         kDefaultPageTemplate.size());
}

bool is_iext3_lib_name(std::string_view lib_short_name) {
    if (lib_short_name.size() != 5) return false;
    constexpr std::string_view kName = "iext3";
    for (std::size_t i = 0; i < kName.size(); ++i) {
        char ch = lib_short_name[i];
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        if (ch != kName[i]) return false;
    }
    return true;
}

bool decode_iext3_pages(std::span<const std::uint8_t> bytes, IExt3Pages& out,
                        std::string& error) {
    out = IExt3Pages{};
    error.clear();
    if (bytes.size() < 8) {
        error = "子夹管理数据长度不足 8 字节";
        return false;
    }
    const std::uint32_t version = read_u32(bytes, 0);
    if (version != kIext3PagesVersion) {
        error = "子夹管理版本 " + std::to_string(version) +
                " 不支持（仅支持 3）";
        return false;
    }
    const std::uint32_t count = read_u32(bytes, 4);
    if (count > kMaxPages) {
        error = "子夹数 " + std::to_string(count) + " 超出合理上限";
        return false;
    }
    // 每页至少 4B 标题长度 + 92B 页记录。
    constexpr std::size_t kMinPageSize =
        4 + static_cast<std::size_t>(kIext3PageRecordSize);
    const std::size_t remaining = bytes.size() - 8;
    if (static_cast<std::size_t>(count) > remaining / kMinPageSize) {
        error = "子夹数 " + std::to_string(count) + " 超出数据长度";
        return false;
    }
    out.version = version;
    out.pages.reserve(count);
    std::size_t pos = 8;
    std::vector<std::uint8_t> template_bytes;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (pos + 4 > bytes.size()) {
            error = "子夹[" + std::to_string(i) + "] 缺少标题长度";
            return false;
        }
        const std::uint32_t title_len = read_u32(bytes, pos);
        pos += 4;
        if (static_cast<std::size_t>(title_len) > bytes.size() - pos) {
            error = "子夹[" + std::to_string(i) + "] 标题超出数据长度";
            return false;
        }
        const auto title_bytes = bytes.subspan(pos, title_len);
        pos += title_len;
        if (bytes.size() - pos < kIext3PageRecordSize) {
            error = "子夹[" + std::to_string(i) + "] 页记录不完整";
            return false;
        }
        if (std::find(title_bytes.begin(), title_bytes.end(),
                      static_cast<std::uint8_t>(0)) != title_bytes.end()) {
            error = "子夹[" + std::to_string(i) + "] 标题含 NUL";
            return false;
        }
        auto title = common::gbk_to_utf8(
            std::string_view(reinterpret_cast<const char*>(title_bytes.data()),
                             title_bytes.size()));
        if (!title.ok()) {
            error = "子夹[" + std::to_string(i) + "] 标题不是合法 GBK";
            return false;
        }
        IExt3Page page;
        page.title = title.take();
        page.icon = read_i32(bytes, pos);
        const auto page_template =
            bytes.subspan(pos + 4, kIext3PageTemplateSize);
        if (i == 0) {
            template_bytes.assign(page_template.begin(), page_template.end());
        } else if (!std::equal(page_template.begin(), page_template.end(),
                               template_bytes.begin())) {
            error = "子夹[" + std::to_string(i) +
                    "] 页记录模板与第 0 页不同";
            return false;
        }
        pos += kIext3PageRecordSize;
        out.pages.push_back(std::move(page));
    }
    if (pos != bytes.size()) {
        error = "子夹管理数据有 " + std::to_string(bytes.size() - pos) +
                " 字节尾随数据";
        return false;
    }
    if (count == 0) {
        template_bytes.assign(kDefaultPageTemplate.begin(),
                              kDefaultPageTemplate.end());
    }
    out.record_template = std::move(template_bytes);
    return true;
}

bool encode_iext3_pages(const IExt3Pages& pages,
                        std::vector<std::uint8_t>& out, std::string& error) {
    out.clear();
    error.clear();
    if (pages.version != kIext3PagesVersion) {
        error = "子夹管理版本 " + std::to_string(pages.version) +
                " 不支持（仅支持 3）";
        return false;
    }
    if (pages.pages.size() > kMaxPages) {
        error = "子夹数 " + std::to_string(pages.pages.size()) +
                " 超出合理上限";
        return false;
    }
    std::vector<std::uint8_t> record_template;
    if (pages.record_template.empty()) {
        record_template.assign(kDefaultPageTemplate.begin(),
                               kDefaultPageTemplate.end());
    } else {
        if (pages.record_template.size() != kIext3PageTemplateSize) {
            error = "页记录模板必须 " +
                    std::to_string(kIext3PageTemplateSize) + " 字节（实际 " +
                    std::to_string(pages.record_template.size()) + "）";
            return false;
        }
        record_template = pages.record_template;
    }
    out.reserve(8 + pages.pages.size() * (4 + 16 + kIext3PageRecordSize));
    write_u32(out, kIext3PagesVersion);
    write_u32(out, static_cast<std::uint32_t>(pages.pages.size()));
    for (std::size_t i = 0; i < pages.pages.size(); ++i) {
        const IExt3Page& page = pages.pages[i];
        if (page.title.find('\0') != std::string::npos) {
            error = "子夹[" + std::to_string(i) + "] 标题含 NUL";
            return false;
        }
        auto gbk = common::utf8_to_gbk(page.title);
        if (!gbk.ok()) {
            error = "子夹[" + std::to_string(i) + "] 标题不是合法 UTF-8/GBK";
            return false;
        }
        const std::string& text = gbk.value();
        if (text.size() > std::numeric_limits<std::uint32_t>::max()) {
            error = "子夹[" + std::to_string(i) + "] 标题过长";
            return false;
        }
        write_u32(out, static_cast<std::uint32_t>(text.size()));
        out.insert(out.end(), text.begin(), text.end());
        write_i32(out, page.icon);
        out.insert(out.end(), record_template.begin(), record_template.end());
    }
    return true;
}

bool is_iext3_pages(std::span<const std::uint8_t> bytes, IExt3Pages& out,
                    std::string& error) {
    if (!decode_iext3_pages(bytes, out, error)) return false;
    std::vector<std::uint8_t> reencoded;
    if (!encode_iext3_pages(out, reencoded, error)) return false;
    if (reencoded.size() != bytes.size() ||
        !std::equal(reencoded.begin(), reencoded.end(), bytes.begin())) {
        error = "子夹管理解码→重编码与原字节不一致";
        return false;
    }
    return true;
}

bool iext3_pages_bytes_to_json(std::span<const std::uint8_t> bytes,
                               common::json::Value& out, std::string& error) {
    IExt3Pages decoded;
    if (!is_iext3_pages(bytes, decoded, error)) return false;
    Value object = Value::object();
    object.set("版本",
               Value::integer(static_cast<std::int64_t>(decoded.version)));
    Value pages = Value::array();
    for (const IExt3Page& page : decoded.pages) {
        Value item = Value::object();
        item.set("标题", Value::string(page.title));
        item.set("图标", Value::integer(static_cast<std::int64_t>(page.icon)));
        pages.push(std::move(item));
    }
    object.set("子夹", std::move(pages));
    const bool default_template =
        decoded.record_template.size() == kIext3PageTemplateSize &&
        std::equal(decoded.record_template.begin(),
                   decoded.record_template.end(),
                   kDefaultPageTemplate.begin());
    if (!default_template) {
        object.set("模板", Value::string(hex_upper(decoded.record_template)));
    }
    out = std::move(object);
    return true;
}

namespace {

bool json_int32(const Value& value, std::string_view label, std::int32_t& out,
                std::string& error) {
    if (!value.is_number() || !value.is_integer_number()) {
        error = "`" + std::string(label) + "` 应为整数";
        return false;
    }
    const std::int64_t number = value.as_int64(0);
    if (number < -2147483648LL || number > 2147483647LL) {
        error = "`" + std::string(label) + "` 超出 32 位有符号整数范围";
        return false;
    }
    out = static_cast<std::int32_t>(number);
    return true;
}

}  // namespace

bool iext3_pages_json_to_bytes(const common::json::Value& value,
                               std::vector<std::uint8_t>& out,
                               std::string& error,
                               std::vector<std::string>* warnings) {
    out.clear();
    error.clear();
    if (!value.is_object()) {
        error = "子夹管理应为对象";
        return false;
    }
    IExt3Pages pages;
    const Value* version = value.find("版本");
    if (version != nullptr) {
        if (!version->is_number() || !version->is_integer_number()) {
            error = "`版本` 应为整数";
            return false;
        }
        const std::int64_t number = version->as_int64(-1);
        if (number != static_cast<std::int64_t>(kIext3PagesVersion)) {
            error = "子夹管理版本 " + std::to_string(number) +
                    " 不支持（仅支持 3）";
            return false;
        }
        pages.version = kIext3PagesVersion;
    }
    const Value* list = value.find("子夹");
    if (list == nullptr || !list->is_array()) {
        error = "缺少 `子夹` 数组";
        return false;
    }
    if (warnings != nullptr) {
        for (const auto& [key, member] : value.members()) {
            (void)member;
            if (key != "版本" && key != "子夹" && key != "模板") {
                warnings->push_back("未知字段 “" + key + "”");
            }
        }
    }
    const Value* template_value = value.find("模板");
    if (template_value != nullptr) {
        if (!template_value->is_string()) {
            error = "`模板` 应为 hex 字符串";
            return false;
        }
        std::vector<std::uint8_t> decoded;
        std::string hex_error;
        if (!decode_hex(template_value->as_string(), decoded, hex_error)) {
            error = "`模板` " + hex_error;
            return false;
        }
        if (decoded.size() != kIext3PageTemplateSize) {
            error = "`模板` 必须 " +
                    std::to_string(kIext3PageTemplateSize) + " 字节（实际 " +
                    std::to_string(decoded.size()) + "）";
            return false;
        }
        pages.record_template = std::move(decoded);
    }
    pages.pages.reserve(list->items().size());
    for (std::size_t i = 0; i < list->items().size(); ++i) {
        const Value& item = list->items()[i];
        const std::string prefix = "子夹[" + std::to_string(i) + "] ";
        if (!item.is_object()) {
            error = prefix + "应为对象";
            return false;
        }
        if (warnings != nullptr) {
            for (const auto& [key, member] : item.members()) {
                (void)member;
                if (key != "标题" && key != "图标") {
                    warnings->push_back(prefix + "未知字段 “" + key + "”");
                }
            }
        }
        IExt3Page page;
        const Value* title = item.find("标题");
        if (title == nullptr || !title->is_string()) {
            error = prefix + "`标题` 应为字符串";
            return false;
        }
        page.title = title->as_string();
        const Value* icon = item.find("图标");
        if (icon != nullptr) {
            if (!json_int32(*icon, "图标", page.icon, error)) {
                error = prefix + error;
                return false;
            }
        }
        pages.pages.push_back(std::move(page));
    }
    return encode_iext3_pages(pages, out, error);
}

}  // namespace ecxx::text
