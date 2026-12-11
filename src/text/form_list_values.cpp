// ecxx — form.json `列表项目` / `项目数值` 结构化规则实现。
#include "text/form_list_values.h"

#include "common/encoding.h"

#include <cstring>

namespace ecxx::text {
namespace {

constexpr std::uint32_t kMaxCStringItems = 0xFFFE;  // 0xFFFF 是 MFC 逃逸分支

std::uint16_t read_le_u16(const std::uint8_t* data) {
    return static_cast<std::uint16_t>(data[0]) |
           static_cast<std::uint16_t>(data[1] << 8);
}

std::uint32_t read_le_u32(const std::uint8_t* data) {
    return static_cast<std::uint32_t>(data[0]) |
           (static_cast<std::uint32_t>(data[1]) << 8) |
           (static_cast<std::uint32_t>(data[2]) << 16) |
           (static_cast<std::uint32_t>(data[3]) << 24);
}

void append_le_u32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value >> 16));
    out.push_back(static_cast<std::uint8_t>(value >> 24));
}

bool contains_nul(std::string_view text) {
    return text.find('\0') != std::string_view::npos;
}

}  // namespace

FormListProperty classify_form_list_property(std::string_view lib_short_name,
                                             std::string_view property_name,
                                             std::uint32_t ud_type) {
    if (lib_short_name != "krnln" || ud_type != kUdCustomizeList) {
        return FormListProperty::kNone;
    }
    if (property_name == "列表项目") return FormListProperty::kListItems;
    if (property_name == "项目数值") return FormListProperty::kItemValues;
    return FormListProperty::kNone;
}

bool list_items_bytes_to_json(std::span<const std::uint8_t> bytes,
                              common::json::Value& out, std::string& error) {
    if (bytes.size() < 2) {
        error = "列表项目长度不足（缺少 u16 项数）";
        return false;
    }
    const std::uint16_t count = read_le_u16(bytes.data());
    if (count == 0xFFFF) {
        error = "列表项目项数为 0xFFFF（MFC 逃逸分支未支持）";
        return false;
    }
    std::size_t offset = 2;
    common::json::Value array = common::json::Value::array();
    array.items().reserve(count);
    for (std::uint16_t i = 0; i < count; ++i) {
        if (bytes.size() - offset < 4) {
            error = "列表项目第 " + std::to_string(i) + " 项缺少 u32 长度";
            return false;
        }
        const std::uint32_t length = read_le_u32(bytes.data() + offset);
        offset += 4;
        if (length > bytes.size() - offset) {
            error = "列表项目第 " + std::to_string(i) + " 项长度越界";
            return false;
        }
        const std::string_view item(
            reinterpret_cast<const char*>(bytes.data() + offset), length);
        offset += length;
        if (item.empty()) {
            error = "列表项目第 " + std::to_string(i) + " 项为空";
            return false;
        }
        if (contains_nul(item)) {
            error = "列表项目第 " + std::to_string(i) + " 项含内嵌 NUL";
            return false;
        }
        auto utf8 = common::gbk_to_utf8(item);
        if (!utf8.ok()) {
            error = "列表项目第 " + std::to_string(i) + " 项不是合法 GBK";
            return false;
        }
        array.push(common::json::Value::string(std::move(utf8.value())));
    }
    if (offset != bytes.size()) {
        error = "列表项目尾部有 " + std::to_string(bytes.size() - offset) +
                " 字节未消费";
        return false;
    }
    out = std::move(array);
    return true;
}

bool item_values_bytes_to_json(std::span<const std::uint8_t> bytes,
                               common::json::Value& out, std::string& error) {
    if (bytes.size() % 4 != 0) {
        error = "项目数值长度 " + std::to_string(bytes.size()) +
                " 不是 4 的倍数";
        return false;
    }
    common::json::Value array = common::json::Value::array();
    array.items().reserve(bytes.size() / 4);
    for (std::size_t offset = 0; offset < bytes.size(); offset += 4) {
        array.push(common::json::Value::integer(
            static_cast<std::int64_t>(read_le_u32(bytes.data() + offset))));
    }
    out = std::move(array);
    return true;
}

bool list_items_json_to_bytes(const common::json::Value& value,
                              std::vector<std::uint8_t>& out,
                              std::string& error) {
    out.clear();
    if (!value.is_array()) {
        error = "应为字符串数组";
        return false;
    }
    if (value.items().size() > kMaxCStringItems) {
        error = "项数超过 65534（MFC 逃逸分支未支持）";
        return false;
    }
    out.push_back(static_cast<std::uint8_t>(value.items().size()));
    out.push_back(static_cast<std::uint8_t>(value.items().size() >> 8));
    for (std::size_t i = 0; i < value.items().size(); ++i) {
        const common::json::Value& item = value.items()[i];
        if (!item.is_string()) {
            error = "第 " + std::to_string(i) + " 项应为文本";
            return false;
        }
        const std::string& text = item.as_string();
        if (text.empty()) {
            error = "第 " + std::to_string(i) + " 项为空文本";
            return false;
        }
        if (contains_nul(text)) {
            error = "第 " + std::to_string(i) + " 项含内嵌 NUL";
            return false;
        }
        auto gbk = common::utf8_to_gbk(text);
        if (!gbk.ok()) {
            error = "第 " + std::to_string(i) + " 项无法编码为 GBK";
            return false;
        }
        append_le_u32(out, static_cast<std::uint32_t>(gbk.value().size()));
        out.insert(out.end(), gbk.value().begin(), gbk.value().end());
    }
    return true;
}

bool item_values_json_to_bytes(const common::json::Value& value,
                               std::vector<std::uint8_t>& out,
                               std::string& error) {
    out.clear();
    if (!value.is_array()) {
        error = "应为整数数组";
        return false;
    }
    out.reserve(value.items().size() * 4);
    for (std::size_t i = 0; i < value.items().size(); ++i) {
        const common::json::Value& item = value.items()[i];
        if (!item.is_number() || !item.is_integer_number()) {
            error = "第 " + std::to_string(i) + " 项应为整数";
            return false;
        }
        const std::int64_t number = item.as_int64(-1);
        if (number < 0 || number > 4294967295LL) {
            error = "第 " + std::to_string(i) + " 项超出 0..4294967295";
            return false;
        }
        append_le_u32(out, static_cast<std::uint32_t>(number));
    }
    return true;
}

}  // namespace ecxx::text
