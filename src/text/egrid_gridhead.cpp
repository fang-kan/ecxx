// ecxx — eGrid `表头` UD1024 GridHead 设计期列编解码实现。
#include "text/egrid_gridhead.h"

#include "common/encoding.h"

#include <algorithm>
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

constexpr std::uint32_t kGridHeadVersion = 1;
constexpr std::uint32_t kDefaultMarker = 2;
// 单条列记录最小字节数：type/align/width/marker/title_bytes = 5 × u32。
constexpr std::size_t kColumnFixedSize = 20;
// count 的防御上限（真实样本最多 28 列；避免畸形数据导致大分配）。
constexpr std::uint32_t kMaxColumns = 100000;

std::uint32_t read_u32(std::span<const std::uint8_t> bytes, std::size_t offset) {
    return static_cast<std::uint32_t>(bytes[offset]) |
           (static_cast<std::uint32_t>(bytes[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(bytes[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
}

void write_u32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value >> 16));
    out.push_back(static_cast<std::uint8_t>(value >> 24));
}

}  // namespace

bool is_egrid_lib_name(std::string_view lib_short_name) {
    if (lib_short_name.size() != 5) return false;
    constexpr std::string_view kName = "egrid";
    for (std::size_t i = 0; i < kName.size(); ++i) {
        char ch = lib_short_name[i];
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        if (ch != kName[i]) return false;
    }
    return true;
}

bool decode_gridhead(std::span<const std::uint8_t> bytes, EGridGridHead& out,
                     std::string& error) {
    out = EGridGridHead{};
    error.clear();
    if (bytes.size() < 8) {
        error = "表头数据长度不足 8 字节";
        return false;
    }
    const std::uint32_t version = read_u32(bytes, 0);
    if (version != kGridHeadVersion) {
        error = "表头版本 " + std::to_string(version) + " 不支持（仅支持 1）";
        return false;
    }
    const std::uint32_t count = read_u32(bytes, 4);
    if (count > kMaxColumns) {
        error = "表头列数 " + std::to_string(count) + " 超出合理上限";
        return false;
    }
    const std::size_t remaining = bytes.size() - 8;
    if (static_cast<std::size_t>(count) > remaining / kColumnFixedSize) {
        error = "表头列数 " + std::to_string(count) + " 超出数据长度";
        return false;
    }
    out.version = version;
    out.columns.reserve(count);
    std::size_t pos = 8;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (pos + kColumnFixedSize > bytes.size()) {
            error = "列[" + std::to_string(i) + "] 记录不完整";
            return false;
        }
        EGridColumn column;
        column.type = read_u32(bytes, pos);
        column.align = read_u32(bytes, pos + 4);
        column.width = read_u32(bytes, pos + 8);
        column.marker = read_u32(bytes, pos + 12);
        const std::uint32_t title_bytes = read_u32(bytes, pos + 16);
        pos += kColumnFixedSize;
        if (title_bytes == 0 || (title_bytes % 2) != 0) {
            error = "列[" + std::to_string(i) + "] 标题字节数非法（" +
                    std::to_string(title_bytes) + "）";
            return false;
        }
        if (title_bytes > bytes.size() - pos) {
            error = "列[" + std::to_string(i) + "] 标题超出数据长度";
            return false;
        }
        const std::size_t units = title_bytes / 2;
        if (units == 0 || bytes[pos + title_bytes - 2] != 0 ||
            bytes[pos + title_bytes - 1] != 0) {
            error = "列[" + std::to_string(i) + "] 标题缺少 UTF-16LE NUL 结尾";
            return false;
        }
        std::wstring wide;
        wide.reserve(units - 1);
        for (std::size_t u = 0; u + 1 < units; ++u) {
            const std::uint16_t unit =
                static_cast<std::uint16_t>(bytes[pos + u * 2]) |
                static_cast<std::uint16_t>(
                    static_cast<std::uint16_t>(bytes[pos + u * 2 + 1]) << 8);
            if (unit == 0) {
                error = "列[" + std::to_string(i) + "] 标题内嵌 NUL";
                return false;
            }
            wide.push_back(static_cast<wchar_t>(unit));
        }
        auto utf8 = common::wide_to_utf8(wide);
        if (!utf8.ok()) {
            error = "列[" + std::to_string(i) + "] 标题不是合法 UTF-16LE";
            return false;
        }
        column.title = utf8.take();
        pos += title_bytes;
        out.columns.push_back(std::move(column));
    }
    if (pos != bytes.size()) {
        error = "表头数据有 " + std::to_string(bytes.size() - pos) +
                " 字节尾随数据";
        return false;
    }
    return true;
}

bool encode_gridhead(const EGridGridHead& head,
                     std::vector<std::uint8_t>& out, std::string& error) {
    out.clear();
    error.clear();
    if (head.version != kGridHeadVersion) {
        error = "表头版本 " + std::to_string(head.version) +
                " 不支持（仅支持 1）";
        return false;
    }
    if (head.columns.size() > kMaxColumns) {
        error = "表头列数 " + std::to_string(head.columns.size()) +
                " 超出合理上限";
        return false;
    }
    out.reserve(8 + head.columns.size() * 24);
    write_u32(out, kGridHeadVersion);
    write_u32(out, static_cast<std::uint32_t>(head.columns.size()));
    for (std::size_t i = 0; i < head.columns.size(); ++i) {
        const EGridColumn& column = head.columns[i];
        if (column.title.empty()) {
            error = "列[" + std::to_string(i) + "] 标题为空";
            return false;
        }
        if (column.title.find('\0') != std::string::npos) {
            error = "列[" + std::to_string(i) + "] 标题含 NUL";
            return false;
        }
        auto wide = common::utf8_to_wide(column.title);
        if (!wide.ok()) {
            error = "列[" + std::to_string(i) + "] 标题不是合法 UTF-8";
            return false;
        }
        const std::wstring& text = wide.value();
        const std::uint64_t title_bytes =
            (static_cast<std::uint64_t>(text.size()) + 1) * 2;
        if (title_bytes > std::numeric_limits<std::uint32_t>::max()) {
            error = "列[" + std::to_string(i) + "] 标题过长";
            return false;
        }
        write_u32(out, column.type);
        write_u32(out, column.align);
        write_u32(out, column.width);
        write_u32(out, column.marker);
        write_u32(out, static_cast<std::uint32_t>(title_bytes));
        for (const wchar_t ch : text) {
            const std::uint16_t unit = static_cast<std::uint16_t>(ch);
            out.push_back(static_cast<std::uint8_t>(unit));
            out.push_back(static_cast<std::uint8_t>(unit >> 8));
        }
        out.push_back(0);
        out.push_back(0);
    }
    return true;
}

bool is_egrid_gridhead(std::span<const std::uint8_t> bytes, EGridGridHead& out,
                       std::string& error) {
    if (!decode_gridhead(bytes, out, error)) return false;
    std::vector<std::uint8_t> reencoded;
    if (!encode_gridhead(out, reencoded, error)) return false;
    if (reencoded.size() != bytes.size() ||
        !std::equal(reencoded.begin(), reencoded.end(), bytes.begin())) {
        error = "表头解码→重编码与原字节不一致";
        return false;
    }
    return true;
}

bool gridhead_bytes_to_json(std::span<const std::uint8_t> bytes,
                            common::json::Value& out, std::string& error) {
    EGridGridHead head;
    if (!is_egrid_gridhead(bytes, head, error)) return false;
    Value object = Value::object();
    object.set("版本", Value::integer(static_cast<std::int64_t>(head.version)));
    Value columns = Value::array();
    for (const EGridColumn& column : head.columns) {
        Value item = Value::object();
        item.set("标题", Value::string(column.title));
        // 宽度按有符号输出：0xFFFFFFFF → -1。
        item.set("宽度",
                 Value::integer(static_cast<std::int64_t>(
                     static_cast<std::int32_t>(column.width))));
        item.set("类型",
                 Value::integer(static_cast<std::int64_t>(column.type)));
        item.set("对齐",
                 Value::integer(static_cast<std::int64_t>(column.align)));
        item.set("标记",
                 Value::integer(static_cast<std::int64_t>(column.marker)));
        columns.push(std::move(item));
    }
    object.set("列", std::move(columns));
    out = std::move(object);
    return true;
}

namespace {

bool json_uint32(const Value& value, std::string_view label, std::uint32_t& out,
                 std::string& error) {
    if (!value.is_number() || !value.is_integer_number()) {
        error = "`" + std::string(label) + "` 应为整数";
        return false;
    }
    const std::int64_t number = value.as_int64(0);
    if (number < 0 || number > 4294967295LL) {
        error = "`" + std::string(label) + "` 超出 32 位无符号整数范围";
        return false;
    }
    out = static_cast<std::uint32_t>(number);
    return true;
}

bool json_width(const Value& value, std::uint32_t& out, std::string& error) {
    if (!value.is_number() || !value.is_integer_number()) {
        error = "`宽度` 应为整数";
        return false;
    }
    const std::int64_t number = value.as_int64(0);
    if (number < -2147483648LL || number > 4294967295LL) {
        error = "`宽度` 超出 32 位整数范围";
        return false;
    }
    out = static_cast<std::uint32_t>(
        static_cast<std::uint64_t>(number) & 0xFFFFFFFFu);
    return true;
}

}  // namespace

bool gridhead_json_to_bytes(const common::json::Value& value,
                            std::vector<std::uint8_t>& out, std::string& error,
                            std::vector<std::string>* warnings) {
    out.clear();
    error.clear();
    if (!value.is_object()) {
        error = "表头应为对象";
        return false;
    }
    EGridGridHead head;
    const Value* version = value.find("版本");
    if (version != nullptr) {
        if (!version->is_number() || !version->is_integer_number()) {
            error = "`版本` 应为整数";
            return false;
        }
        const std::int64_t number = version->as_int64(-1);
        if (number != static_cast<std::int64_t>(kGridHeadVersion)) {
            error = "表头版本 " + std::to_string(number) +
                    " 不支持（仅支持 1）";
            return false;
        }
        head.version = kGridHeadVersion;
    }
    const Value* columns = value.find("列");
    if (columns == nullptr || !columns->is_array()) {
        error = "缺少 `列` 数组";
        return false;
    }
    if (warnings != nullptr) {
        for (const auto& [key, member] : value.members()) {
            (void)member;
            if (key != "版本" && key != "列") {
                warnings->push_back("未知字段 “" + key + "”");
            }
        }
    }
    head.columns.reserve(columns->items().size());
    for (std::size_t i = 0; i < columns->items().size(); ++i) {
        const Value& item = columns->items()[i];
        const std::string prefix = "列[" + std::to_string(i) + "] ";
        if (!item.is_object()) {
            error = prefix + "应为对象";
            return false;
        }
        if (warnings != nullptr) {
            for (const auto& [key, member] : item.members()) {
                (void)member;
                if (key != "标题" && key != "宽度" && key != "类型" &&
                    key != "对齐" && key != "标记") {
                    warnings->push_back(prefix + "未知字段 “" + key + "”");
                }
            }
        }
        EGridColumn column;
        const Value* title = item.find("标题");
        if (title == nullptr || !title->is_string()) {
            error = prefix + "`标题` 应为字符串";
            return false;
        }
        column.title = title->as_string();
        if (column.title.empty()) {
            error = prefix + "`标题` 不能为空";
            return false;
        }
        const Value* width = item.find("宽度");
        if (width != nullptr && !json_width(*width, column.width, error)) {
            error = prefix + error;
            return false;
        }
        const Value* type = item.find("类型");
        if (type != nullptr && !json_uint32(*type, "类型", column.type, error)) {
            error = prefix + error;
            return false;
        }
        const Value* align = item.find("对齐");
        if (align != nullptr &&
            !json_uint32(*align, "对齐", column.align, error)) {
            error = prefix + error;
            return false;
        }
        column.marker = kDefaultMarker;
        const Value* marker = item.find("标记");
        if (marker != nullptr &&
            !json_uint32(*marker, "标记", column.marker, error)) {
            error = prefix + error;
            return false;
        }
        head.columns.push_back(std::move(column));
    }
    return encode_gridhead(head, out, error);
}

}  // namespace ecxx::text
