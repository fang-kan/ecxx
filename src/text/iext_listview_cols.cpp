// ecxx — iext 超级列表框 `报表列` 编解码实现。
#include "text/iext_listview_cols.h"

#include "common/encoding.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ecxx::text {
namespace {

using common::json::Value;

// 每条记录头：u8 flag + 3 × i32 = 13B；再加至少 1B NUL 标题。
constexpr std::size_t kRecordHeaderSize = 13;
constexpr std::size_t kMinRecordSize = kRecordHeaderSize + 1;
// 防御上限：真实样本最多 10 列；避免畸形数据触发大分配。
constexpr std::size_t kMaxColumns = 100000;

std::int32_t read_i32(std::span<const std::uint8_t> bytes,
                      std::size_t offset) {
    const std::uint32_t value =
        static_cast<std::uint32_t>(bytes[offset]) |
        (static_cast<std::uint32_t>(bytes[offset + 1]) << 8) |
        (static_cast<std::uint32_t>(bytes[offset + 2]) << 16) |
        (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
    std::int32_t signed_value = 0;
    std::memcpy(&signed_value, &value, sizeof(signed_value));
    return signed_value;
}

void write_i32(std::vector<std::uint8_t>& out, std::int32_t value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    out.push_back(static_cast<std::uint8_t>(bits));
    out.push_back(static_cast<std::uint8_t>(bits >> 8));
    out.push_back(static_cast<std::uint8_t>(bits >> 16));
    out.push_back(static_cast<std::uint8_t>(bits >> 24));
}

bool json_int32(const Value& value, std::string_view label,
                std::int32_t& out, std::string& error) {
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

bool json_width(const Value& value, std::int32_t& out, std::string& error) {
    if (!value.is_number() || !value.is_integer_number()) {
        error = "`宽度` 应为整数";
        return false;
    }
    const std::int64_t number = value.as_int64(0);
    if (number < -2147483648LL || number > 4294967295LL) {
        error = "`宽度` 超出 32 位整数范围";
        return false;
    }
    const std::uint32_t bits = static_cast<std::uint32_t>(
        static_cast<std::uint64_t>(number) & 0xFFFFFFFFu);
    std::int32_t signed_value = 0;
    std::memcpy(&signed_value, &bits, sizeof(signed_value));
    out = signed_value;
    return true;
}

}  // namespace

bool is_iext_lib_name(std::string_view lib_short_name) {
    if (lib_short_name.size() != 4) return false;
    constexpr std::string_view kName = "iext";
    for (std::size_t i = 0; i < kName.size(); ++i) {
        char ch = lib_short_name[i];
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        if (ch != kName[i]) return false;
    }
    return true;
}

bool decode_iext_listview_columns(std::span<const std::uint8_t> bytes,
                                  std::vector<IExtListViewColumn>& out,
                                  std::string& error) {
    out.clear();
    error.clear();
    if (bytes.empty()) return true;
    out.reserve(std::min<std::size_t>(bytes.size() / kMinRecordSize,
                                      kMaxColumns));
    std::size_t pos = 0;
    while (pos < bytes.size()) {
        if (out.size() >= kMaxColumns) {
            error = "报表列数超过合理上限（" +
                    std::to_string(kMaxColumns) + "）";
            return false;
        }
        const std::size_t index = out.size();
        if (bytes.size() - pos < kRecordHeaderSize) {
            error = "列[" + std::to_string(index) +
                    "] 记录头不足 13 字节";
            return false;
        }
        const std::uint8_t flag = bytes[pos];
        if (flag != 0 && flag != 1) {
            error = "列[" + std::to_string(index) + "] 图片居右标记 " +
                    std::to_string(flag) + " 非 0/1";
            return false;
        }
        IExtListViewColumn column;
        column.image_right = flag == 1;
        column.image = read_i32(bytes, pos + 1);
        column.align = read_i32(bytes, pos + 5);
        column.width = read_i32(bytes, pos + 9);
        pos += kRecordHeaderSize;
        std::size_t nul = pos;
        while (nul < bytes.size() && bytes[nul] != 0) ++nul;
        if (nul == bytes.size()) {
            error = "列[" + std::to_string(index) + "] 标题缺少 NUL 结尾";
            return false;
        }
        const std::string_view title_bytes(
            reinterpret_cast<const char*>(bytes.data() + pos), nul - pos);
        auto utf8 = common::gbk_to_utf8(title_bytes);
        if (!utf8.ok()) {
            error = "列[" + std::to_string(index) + "] 标题不是合法 GBK";
            return false;
        }
        column.title = utf8.take();
        pos = nul + 1;
        out.push_back(std::move(column));
    }
    return true;
}

bool encode_iext_listview_columns(
    const std::vector<IExtListViewColumn>& columns,
    std::vector<std::uint8_t>& out, std::string& error) {
    out.clear();
    error.clear();
    if (columns.size() > kMaxColumns) {
        error = "报表列数 " + std::to_string(columns.size()) +
                " 超出合理上限";
        return false;
    }
    out.reserve(columns.size() * 16);
    for (std::size_t i = 0; i < columns.size(); ++i) {
        const IExtListViewColumn& column = columns[i];
        if (column.title.find('\0') != std::string::npos) {
            error = "列[" + std::to_string(i) + "] 标题含 NUL";
            return false;
        }
        auto gbk = common::utf8_to_gbk_strict(column.title);
        if (!gbk.ok()) {
            error = "列[" + std::to_string(i) + "] 标题不是合法 UTF-8/GBK";
            return false;
        }
        out.push_back(column.image_right ? 1 : 0);
        write_i32(out, column.image);
        write_i32(out, column.align);
        write_i32(out, column.width);
        const std::string& text = gbk.value();
        out.insert(out.end(), text.begin(), text.end());
        out.push_back(0);
    }
    return true;
}

bool is_iext_listview_columns(std::span<const std::uint8_t> bytes,
                              std::vector<IExtListViewColumn>& out,
                              std::string& error) {
    if (!decode_iext_listview_columns(bytes, out, error)) return false;
    std::vector<std::uint8_t> reencoded;
    if (!encode_iext_listview_columns(out, reencoded, error)) return false;
    if (reencoded.size() != bytes.size() ||
        !std::equal(reencoded.begin(), reencoded.end(), bytes.begin())) {
        error = "报表列解码→重编码与原字节不一致";
        return false;
    }
    return true;
}

bool iext_listview_columns_bytes_to_json(std::span<const std::uint8_t> bytes,
                                         common::json::Value& out,
                                         std::string& error) {
    std::vector<IExtListViewColumn> columns;
    if (!is_iext_listview_columns(bytes, columns, error)) return false;
    Value array = Value::array();
    array.items().reserve(columns.size());
    for (const IExtListViewColumn& column : columns) {
        Value item = Value::object();
        item.set("标题", Value::string(column.title));
        item.set("宽度",
                 Value::integer(static_cast<std::int64_t>(column.width)));
        item.set("对齐",
                 Value::integer(static_cast<std::int64_t>(column.align)));
        item.set("图片索引",
                 Value::integer(static_cast<std::int64_t>(column.image)));
        item.set("图片居右", Value::boolean(column.image_right));
        array.push(std::move(item));
    }
    out = std::move(array);
    return true;
}

bool iext_listview_columns_json_to_bytes(
    const common::json::Value& value, std::vector<std::uint8_t>& out,
    std::string& error, std::vector<std::string>* warnings) {
    out.clear();
    error.clear();
    if (!value.is_array()) {
        error = "报表列应为数组";
        return false;
    }
    if (value.items().size() > kMaxColumns) {
        error = "报表列数 " + std::to_string(value.items().size()) +
                " 超出合理上限";
        return false;
    }
    std::vector<IExtListViewColumn> columns;
    columns.reserve(value.items().size());
    for (std::size_t i = 0; i < value.items().size(); ++i) {
        const Value& item = value.items()[i];
        const std::string prefix = "列[" + std::to_string(i) + "] ";
        if (!item.is_object()) {
            error = prefix + "应为对象";
            return false;
        }
        if (warnings != nullptr) {
            for (const auto& [key, member] : item.members()) {
                (void)member;
                if (key != "标题" && key != "宽度" && key != "对齐" &&
                    key != "图片索引" && key != "图片居右") {
                    warnings->push_back(prefix + "未知字段 “" + key + "”");
                }
            }
        }
        IExtListViewColumn column;
        const Value* title = item.find("标题");
        if (title == nullptr || !title->is_string()) {
            error = prefix + "`标题` 应为字符串";
            return false;
        }
        column.title = title->as_string();
        const Value* width = item.find("宽度");
        if (width != nullptr && !json_width(*width, column.width, error)) {
            error = prefix + error;
            return false;
        }
        const Value* align = item.find("对齐");
        if (align != nullptr &&
            !json_int32(*align, "对齐", column.align, error)) {
            error = prefix + error;
            return false;
        }
        const Value* image = item.find("图片索引");
        if (image != nullptr &&
            !json_int32(*image, "图片索引", column.image, error)) {
            error = prefix + error;
            return false;
        }
        const Value* image_right = item.find("图片居右");
        if (image_right != nullptr) {
            if (!image_right->is_bool()) {
                error = prefix + "`图片居右` 应为布尔值";
                return false;
            }
            column.image_right = image_right->as_bool();
        }
        columns.push_back(std::move(column));
    }
    return encode_iext_listview_columns(columns, out, error);
}

}  // namespace ecxx::text
