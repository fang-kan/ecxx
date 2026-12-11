// ecxx — form.json 字体值（60B LOGFONTA）结构化规则实现。
#include "text/form_font.h"

#include "common/encoding.h"

#include <cstring>

namespace ecxx::text {
namespace {

bool hex_bytes(std::string_view text, std::array<std::uint8_t, 32>& out,
               std::string& error) {
    if (text.size() % 2 != 0) {
        error = "非法 hex: 长度为奇数";
        return false;
    }
    const auto nibble = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };
    if (text.size() / 2 != out.size()) {
        error = "长度应为 32 字节，实际 " + std::to_string(text.size() / 2);
        return false;
    }
    for (std::size_t i = 0; i < out.size(); ++i) {
        const int high = nibble(text[i * 2]);
        const int low = nibble(text[i * 2 + 1]);
        if (high < 0 || low < 0) {
            error = "非法 hex 字符";
            return false;
        }
        out[i] = static_cast<std::uint8_t>((high << 4) | low);
    }
    return true;
}

std::string decode_face_name(const std::array<std::uint8_t, 32>& raw) {
    std::size_t length = 0;
    while (length < raw.size() && raw[length] != 0) ++length;
    return common::gbk_to_utf8_lossy(
        std::string_view(reinterpret_cast<const char*>(raw.data()), length));
}

bool read_int_field(const common::json::Value& value, const char* key,
                    std::int32_t& out, std::string& error) {
    const common::json::Value* field = value.find(key);
    if (field == nullptr) {
        error = std::string("字体对象缺少字段: ") + key;
        return false;
    }
    if (!field->is_number() || !field->is_integer_number()) {
        error = std::string("字体字段 ") + key + " 应为整数";
        return false;
    }
    const std::int64_t number = field->as_int64(-1);
    if (number < -2147483648LL || number > 4294967295LL) {
        error = std::string("字体字段 ") + key + " 超出 32 位整数范围";
        return false;
    }
    const std::uint32_t bits =
        static_cast<std::uint32_t>(static_cast<std::uint64_t>(number) &
                                   0xFFFFFFFFu);
    std::memcpy(&out, &bits, sizeof(out));
    return true;
}

bool read_byte_field(const common::json::Value& value, const char* key,
                     std::uint8_t& out, std::string& error) {
    const common::json::Value* field = value.find(key);
    if (field == nullptr) {
        error = std::string("字体对象缺少字段: ") + key;
        return false;
    }
    if (!field->is_number() || !field->is_integer_number()) {
        error = std::string("字体字段 ") + key + " 应为整数";
        return false;
    }
    const std::int64_t number = field->as_int64(-1);
    if (number < 0 || number > 255) {
        error = std::string("字体字段 ") + key + " 超出 0..255 范围";
        return false;
    }
    out = static_cast<std::uint8_t>(number);
    return true;
}

}  // namespace

bool font_bytes_to_json(std::span<const std::uint8_t> bytes,
                        common::json::Value& out) {
    if (bytes.size() != 60) return false;
    FormFont font;
    const auto read_i32 = [&](std::size_t offset) {
        std::int32_t value = 0;
        std::memcpy(&value, bytes.data() + offset, sizeof(value));
        return value;
    };
    font.height = read_i32(0);
    font.width = read_i32(4);
    font.escapement = read_i32(8);
    font.orientation = read_i32(12);
    font.weight = read_i32(16);
    font.italic = bytes[20];
    font.underline = bytes[21];
    font.strike_out = bytes[22];
    font.charset = bytes[23];
    font.out_precision = bytes[24];
    font.clip_precision = bytes[25];
    font.quality = bytes[26];
    font.pitch_and_family = bytes[27];
    std::memcpy(font.face_name_raw.data(), bytes.data() + 28, 32);
    font.face_name = decode_face_name(font.face_name_raw);

    common::json::Value object = common::json::Value::object();
    object.set("高度", common::json::Value::integer(font.height));
    object.set("宽度", common::json::Value::integer(font.width));
    object.set("倾斜角度", common::json::Value::integer(font.escapement));
    object.set("方向", common::json::Value::integer(font.orientation));
    object.set("粗细", common::json::Value::integer(font.weight));
    object.set("斜体", common::json::Value::integer(font.italic));
    object.set("下划线", common::json::Value::integer(font.underline));
    object.set("删除线", common::json::Value::integer(font.strike_out));
    object.set("字符集", common::json::Value::integer(font.charset));
    object.set("输出精度", common::json::Value::integer(font.out_precision));
    object.set("裁剪精度", common::json::Value::integer(font.clip_precision));
    object.set("质量", common::json::Value::integer(font.quality));
    object.set("间距和族", common::json::Value::integer(font.pitch_and_family));
    // 默认不再输出 `名称原始`：样本中该键全是“名称 GBK + NUL + IDE 未初始化
    // 残留字节”，GDI 只读到第一个 NUL，`lfFaceName` NUL 之后无运行期语义。
    // t2e 仍兼容读取旧 json 的该键（见 font_from_json）。
    object.set("名称", common::json::Value::string(font.face_name));
    out = std::move(object);
    return true;
}

bool font_from_json(const common::json::Value& value, FormFont& out,
                    std::string& error) {
    if (!value.is_object()) {
        error = "字体应为对象";
        return false;
    }
    FormFont font;
    if (!read_int_field(value, "高度", font.height, error) ||
        !read_int_field(value, "宽度", font.width, error) ||
        !read_int_field(value, "倾斜角度", font.escapement, error) ||
        !read_int_field(value, "方向", font.orientation, error) ||
        !read_int_field(value, "粗细", font.weight, error) ||
        !read_byte_field(value, "斜体", font.italic, error) ||
        !read_byte_field(value, "下划线", font.underline, error) ||
        !read_byte_field(value, "删除线", font.strike_out, error) ||
        !read_byte_field(value, "字符集", font.charset, error) ||
        !read_byte_field(value, "输出精度", font.out_precision, error) ||
        !read_byte_field(value, "裁剪精度", font.clip_precision, error) ||
        !read_byte_field(value, "质量", font.quality, error) ||
        !read_byte_field(value, "间距和族", font.pitch_and_family, error)) {
        return false;
    }
    const common::json::Value* name = value.find("名称");
    if (name == nullptr) {
        error = "字体对象缺少字段: 名称";
        return false;
    }
    if (!name->is_string()) {
        error = "字体字段 名称 应为字符串";
        return false;
    }
    font.face_name = name->as_string();
    if (const common::json::Value* raw = value.find("名称原始");
        raw != nullptr) {
        if (!raw->is_string()) {
            error = "名称原始 应为 hex 字符串";
            return false;
        }
        if (!hex_bytes(raw->as_string(), font.face_name_raw, error)) {
            return false;
        }
    } else {
        auto gbk = common::utf8_to_gbk(font.face_name);
        if (!gbk.ok()) {
            error = "字体名称无法编码为 GBK: " + gbk.status().to_string();
            return false;
        }
        if (gbk.value().size() > 31) {
            error = "字体名称超过 LOGFONTA 32 字节上限";
            return false;
        }
        font.face_name_raw.fill(0);
        std::memcpy(font.face_name_raw.data(), gbk.value().data(),
                    gbk.value().size());
    }
    out = font;
    return true;
}

bool font_to_logfonta_bytes(const FormFont& font,
                            std::vector<std::uint8_t>& out,
                            std::string& error) {
    (void)error;
    std::vector<std::uint8_t> bytes(60, 0);
    std::memcpy(bytes.data() + 0, &font.height, 4);
    std::memcpy(bytes.data() + 4, &font.width, 4);
    std::memcpy(bytes.data() + 8, &font.escapement, 4);
    std::memcpy(bytes.data() + 12, &font.orientation, 4);
    std::memcpy(bytes.data() + 16, &font.weight, 4);
    bytes[20] = font.italic;
    bytes[21] = font.underline;
    bytes[22] = font.strike_out;
    bytes[23] = font.charset;
    bytes[24] = font.out_precision;
    bytes[25] = font.clip_precision;
    bytes[26] = font.quality;
    bytes[27] = font.pitch_and_family;
    std::memcpy(bytes.data() + 28, font.face_name_raw.data(), 32);
    out = std::move(bytes);
    return true;
}

}  // namespace ecxx::text
