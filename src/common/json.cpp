#include "common/json.h"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace ecxx::common::json {
namespace {

Status error_at(std::string message, std::size_t offset) {
    return Status::failure(std::move(message), offset);
}

void append_utf8(std::string& out, std::uint32_t code) {
    if (code <= 0x7F) {
        out.push_back(static_cast<char>(code));
    } else if (code <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (code >> 6)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    } else if (code <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (code >> 12)));
        out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (code >> 18)));
        out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    }
}

int hex_value(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    Result<Value> run() {
        skip_bom();
        skip_space();
        Value value;
        if (auto status = parse_value(value, 0); !status.ok()) return status;
        skip_space();
        if (position_ != text_.size()) {
            return error_at("JSON 解析失败: 值之后还有多余内容", position_);
        }
        return value;
    }

private:
    void skip_bom() {
        if (text_.size() >= 3 &&
            static_cast<unsigned char>(text_[0]) == 0xEF &&
            static_cast<unsigned char>(text_[1]) == 0xBB &&
            static_cast<unsigned char>(text_[2]) == 0xBF) {
            position_ = 3;
        }
    }

    void skip_space() {
        while (position_ < text_.size()) {
            const char ch = text_[position_];
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
                ++position_;
            } else {
                break;
            }
        }
    }

    bool consume(char expected) {
        if (position_ < text_.size() && text_[position_] == expected) {
            ++position_;
            return true;
        }
        return false;
    }

    Status parse_value(Value& out, int depth) {
        if (depth > 512) {
            return error_at("JSON 解析失败: 嵌套超过 512 层", position_);
        }
        if (position_ >= text_.size()) {
            return error_at("JSON 解析失败: 意外的输入结束", position_);
        }
        const char ch = text_[position_];
        switch (ch) {
            case '{': return parse_object(out, depth);
            case '[': return parse_array(out, depth);
            case '"': {
                std::string text;
                if (auto status = parse_string(text); !status.ok()) return status;
                out = Value::string(std::move(text));
                return {};
            }
            case 't':
                if (text_.substr(position_, 4) == "true") {
                    position_ += 4;
                    out = Value::boolean(true);
                    return {};
                }
                break;
            case 'f':
                if (text_.substr(position_, 5) == "false") {
                    position_ += 5;
                    out = Value::boolean(false);
                    return {};
                }
                break;
            case 'n':
                if (text_.substr(position_, 4) == "null") {
                    position_ += 4;
                    out = Value::null();
                    return {};
                }
                break;
            default:
                if (ch == '-' || (ch >= '0' && ch <= '9')) {
                    return parse_number(out);
                }
                break;
        }
        return error_at(std::string("JSON 解析失败: 非法值起始字符 '") + ch + "'",
                        position_);
    }

    Status parse_object(Value& out, int depth) {
        ++position_;  // '{'
        out = Value::object();
        skip_space();
        if (consume('}')) return {};
        while (true) {
            skip_space();
            if (position_ >= text_.size() || text_[position_] != '"') {
                return error_at("JSON 解析失败: 对象键必须是字符串", position_);
            }
            std::string key;
            if (auto status = parse_string(key); !status.ok()) return status;
            skip_space();
            if (!consume(':')) {
                return error_at("JSON 解析失败: 对象键后缺少 ':'", position_);
            }
            skip_space();
            Value value;
            if (auto status = parse_value(value, depth + 1); !status.ok()) {
                return status;
            }
            out.set(std::move(key), std::move(value));
            skip_space();
            if (consume(',')) continue;
            if (consume('}')) return {};
            return error_at("JSON 解析失败: 对象缺少 ',' 或 '}'", position_);
        }
    }

    Status parse_array(Value& out, int depth) {
        ++position_;  // '['
        out = Value::array();
        skip_space();
        if (consume(']')) return {};
        while (true) {
            skip_space();
            Value value;
            if (auto status = parse_value(value, depth + 1); !status.ok()) {
                return status;
            }
            out.push(std::move(value));
            skip_space();
            if (consume(',')) continue;
            if (consume(']')) return {};
            return error_at("JSON 解析失败: 数组缺少 ',' 或 ']'", position_);
        }
    }

    Status parse_hex4(std::uint32_t& value) {
        if (position_ + 4 > text_.size()) {
            return error_at("JSON 解析失败: \\u 转义不完整", position_);
        }
        value = 0;
        for (int i = 0; i < 4; ++i) {
            const int digit = hex_value(text_[position_ + static_cast<std::size_t>(i)]);
            if (digit < 0) {
                return error_at("JSON 解析失败: \\u 转义含非十六进制字符",
                                position_ + static_cast<std::size_t>(i));
            }
            value = (value << 4) | static_cast<std::uint32_t>(digit);
        }
        position_ += 4;
        return {};
    }

    Status parse_string(std::string& out) {
        ++position_;  // '"'
        out.clear();
        while (position_ < text_.size()) {
            const char ch = text_[position_];
            if (ch == '"') {
                ++position_;
                return {};
            }
            if (ch == '\\') {
                const std::size_t escape_offset = position_;
                ++position_;
                if (position_ >= text_.size()) {
                    return error_at("JSON 解析失败: 字符串转义不完整", escape_offset);
                }
                const char code = text_[position_++];
                switch (code) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        std::uint32_t first = 0;
                        if (auto status = parse_hex4(first); !status.ok()) {
                            return status;
                        }
                        std::uint32_t value = first;
                        if (first >= 0xD800 && first <= 0xDBFF) {
                            if (position_ + 1 >= text_.size() ||
                                text_[position_] != '\\' ||
                                text_[position_ + 1] != 'u') {
                                return error_at(
                                    "JSON 解析失败: 高代理项后缺少低代理项",
                                    position_);
                            }
                            position_ += 2;
                            std::uint32_t second = 0;
                            if (auto status = parse_hex4(second); !status.ok()) {
                                return status;
                            }
                            if (second < 0xDC00 || second > 0xDFFF) {
                                return error_at(
                                    "JSON 解析失败: 低代理项范围非法", position_ - 4);
                            }
                            value = 0x10000 + ((first - 0xD800) << 10) +
                                    (second - 0xDC00);
                        } else if (first >= 0xDC00 && first <= 0xDFFF) {
                            return error_at("JSON 解析失败: 孤立低代理项",
                                            escape_offset);
                        }
                        append_utf8(out, value);
                        break;
                    }
                    default:
                        return error_at(
                            std::string("JSON 解析失败: 未知转义 \\") + code,
                            escape_offset);
                }
                continue;
            }
            if (static_cast<unsigned char>(ch) < 0x20) {
                return error_at("JSON 解析失败: 字符串含未转义控制字符",
                                position_);
            }
            out.push_back(ch);
            ++position_;
        }
        return error_at("JSON 解析失败: 字符串缺少结束引号", position_);
    }

    Status parse_number(Value& out) {
        const std::size_t start = position_;
        if (text_[position_] == '-') ++position_;
        if (position_ >= text_.size()) {
            return error_at("JSON 解析失败: 数字不完整", start);
        }
        if (text_[position_] == '0') {
            ++position_;
        } else if (text_[position_] >= '1' && text_[position_] <= '9') {
            while (position_ < text_.size() && text_[position_] >= '0' &&
                   text_[position_] <= '9') {
                ++position_;
            }
        } else {
            return error_at("JSON 解析失败: 数字整数部分非法", position_);
        }
        bool integral = true;
        if (position_ < text_.size() && text_[position_] == '.') {
            integral = false;
            ++position_;
            if (position_ >= text_.size() || text_[position_] < '0' ||
                text_[position_] > '9') {
                return error_at("JSON 解析失败: 数字小数部分非法", position_);
            }
            while (position_ < text_.size() && text_[position_] >= '0' &&
                   text_[position_] <= '9') {
                ++position_;
            }
        }
        if (position_ < text_.size() &&
            (text_[position_] == 'e' || text_[position_] == 'E')) {
            integral = false;
            ++position_;
            if (position_ < text_.size() &&
                (text_[position_] == '+' || text_[position_] == '-')) {
                ++position_;
            }
            if (position_ >= text_.size() || text_[position_] < '0' ||
                text_[position_] > '9') {
                return error_at("JSON 解析失败: 数字指数部分非法", position_);
            }
            while (position_ < text_.size() && text_[position_] >= '0' &&
                   text_[position_] <= '9') {
                ++position_;
            }
        }
        const std::string token(text_.substr(start, position_ - start));
        if (integral) {
            errno = 0;
            char* end = nullptr;
            const long long parsed = std::strtoll(token.c_str(), &end, 10);
            if (errno != ERANGE && end != nullptr &&
                static_cast<std::size_t>(end - token.c_str()) == token.size()) {
                out = Value::integer(static_cast<std::int64_t>(parsed));
                return {};
            }
        }
        char* end = nullptr;
        const double parsed = std::strtod(token.c_str(), &end);
        if (end == nullptr ||
            static_cast<std::size_t>(end - token.c_str()) != token.size()) {
            return error_at("JSON 解析失败: 数字格式非法", start);
        }
        out = Value::number(parsed);
        return {};
    }

    std::string_view text_;
    std::size_t position_ = 0;
};

void write_indent(std::string& out, int indent, int depth) {
    if (indent <= 0) return;
    out.append(static_cast<std::size_t>(indent) * static_cast<std::size_t>(depth),
               ' ');
}

void write_value(std::string& out, const Value& value, int indent, int depth) {
    switch (value.kind()) {
        case Kind::Null: out += "null"; return;
        case Kind::Bool: out += value.as_bool() ? "true" : "false"; return;
        case Kind::Number: {
            if (value.is_integer_number()) {
                out += std::to_string(value.as_int64());
            } else {
                char buffer[64];
                std::snprintf(buffer, sizeof(buffer), "%.17g", value.as_number());
                out += buffer;
            }
            return;
        }
        case Kind::String: out += escape(value.as_string()); return;
        case Kind::Array: {
            const auto& items = value.items();
            if (items.empty()) {
                out += "[]";
                return;
            }
            out += '[';
            if (indent > 0) out += '\n';
            for (std::size_t i = 0; i < items.size(); ++i) {
                write_indent(out, indent, depth + 1);
                write_value(out, items[i], indent, depth + 1);
                if (i + 1 < items.size()) out += ',';
                if (indent > 0) out += '\n';
            }
            write_indent(out, indent, depth);
            out += ']';
            return;
        }
        case Kind::Object: {
            const auto& members = value.members();
            if (members.empty()) {
                out += "{}";
                return;
            }
            out += '{';
            if (indent > 0) out += '\n';
            for (std::size_t i = 0; i < members.size(); ++i) {
                write_indent(out, indent, depth + 1);
                out += escape(members[i].first);
                out += indent > 0 ? ": " : ":";
                write_value(out, members[i].second, indent, depth + 1);
                if (i + 1 < members.size()) out += ',';
                if (indent > 0) out += '\n';
            }
            write_indent(out, indent, depth);
            out += '}';
            return;
        }
    }
}

// 输出容量粗估（只影响 reserve，不改变任何字节）。逐层加上缩进、键和
// 分隔符的固定开销；字符串按实际长度计。
std::size_t estimate_value_size(const Value& value, int indent, int depth) {
    switch (value.kind()) {
        case Kind::Null: return 4;
        case Kind::Bool: return 5;
        case Kind::Number: return 24;
        case Kind::String: return value.as_string().size() + 2;
        case Kind::Array: {
            const auto& items = value.items();
            std::size_t total = 2 + items.size();  // '[' ']' + 逗号
            if (indent > 0) {
                total += static_cast<std::size_t>(indent) *
                         static_cast<std::size_t>(depth + 1) *
                         (items.size() + 1);
                total += items.size() + 1;  // 每个 '\n'
            }
            for (const Value& item : items) {
                total += estimate_value_size(item, indent, depth + 1);
            }
            return total;
        }
        case Kind::Object: {
            const auto& members = value.members();
            std::size_t total = 2 + members.size();  // '{' '}' + 逗号
            if (indent > 0) {
                total += static_cast<std::size_t>(indent) *
                         static_cast<std::size_t>(depth + 1) *
                         (members.size() + 1);
                total += members.size() + 1;
            }
            for (const auto& member : members) {
                total += member.first.size() + 4;  // 引号 + ": "
                total += estimate_value_size(member.second, indent, depth + 1);
            }
            return total;
        }
    }
    return 16;
}

}  // namespace

Value Value::boolean(bool value) {
    Value result;
    result.kind_ = Kind::Bool;
    result.bool_ = value;
    return result;
}

Value Value::number(double value) {
    Value result;
    result.kind_ = Kind::Number;
    result.number_ = value;
    return result;
}

Value Value::integer(std::int64_t value) {
    Value result;
    result.kind_ = Kind::Number;
    result.integer_number_ = true;
    result.integer_ = value;
    result.number_ = static_cast<double>(value);
    return result;
}

Value Value::string(std::string value) {
    Value result;
    result.kind_ = Kind::String;
    result.string_ = std::move(value);
    return result;
}

Value Value::array() {
    Value result;
    result.kind_ = Kind::Array;
    return result;
}

Value Value::object() {
    Value result;
    result.kind_ = Kind::Object;
    return result;
}

bool Value::as_bool(bool fallback) const noexcept {
    return kind_ == Kind::Bool ? bool_ : fallback;
}

double Value::as_number(double fallback) const noexcept {
    return kind_ == Kind::Number ? number_ : fallback;
}

std::int64_t Value::as_int64(std::int64_t fallback) const noexcept {
    if (kind_ != Kind::Number) return fallback;
    if (integer_number_) return integer_;
    if (!std::isfinite(number_) || number_ < -9.22e18 || number_ > 9.22e18) {
        return fallback;
    }
    return static_cast<std::int64_t>(number_);
}

const std::string& Value::as_string() const noexcept {
    static const std::string kEmpty;
    return kind_ == Kind::String ? string_ : kEmpty;
}

std::string& Value::as_string() noexcept {
    static std::string kEmpty;
    if (kind_ != Kind::String) kEmpty.clear();
    return kind_ == Kind::String ? string_ : kEmpty;
}

const Value* Value::find(std::string_view key) const noexcept {
    if (kind_ != Kind::Object) return nullptr;
    for (const auto& member : object_) {
        if (member.first == key) return &member.second;
    }
    return nullptr;
}

Value* Value::find(std::string_view key) noexcept {
    if (kind_ != Kind::Object) return nullptr;
    for (auto& member : object_) {
        if (member.first == key) return &member.second;
    }
    return nullptr;
}

void Value::set(std::string key, Value value) {
    if (kind_ != Kind::Object) {
        kind_ = Kind::Object;
        object_.clear();
        string_.clear();
        array_.clear();
    }
    for (auto& member : object_) {
        if (member.first == key) {
            member.second = std::move(value);
            return;
        }
    }
    object_.emplace_back(std::move(key), std::move(value));
}

void Value::push(Value value) {
    if (kind_ != Kind::Array) {
        kind_ = Kind::Array;
        array_.clear();
        object_.clear();
        string_.clear();
    }
    array_.push_back(std::move(value));
}

bool Value::is_integer_number() const noexcept {
    return kind_ == Kind::Number && integer_number_;
}

Result<Value> parse(std::string_view text) {
    Parser parser(text);
    return parser.run();
}

std::string escape(std::string_view text) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (const char ch : text) {
        const auto byte = static_cast<unsigned char>(ch);
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (byte < 0x20) {
                    out += "\\u00";
                    out.push_back(kHex[byte >> 4]);
                    out.push_back(kHex[byte & 0x0F]);
                } else {
                    out.push_back(ch);
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

std::string serialize(const Value& value, int indent) {
    std::string out;
    out.reserve(estimate_value_size(value, indent, 0));
    write_value(out, value, indent, 0);
    return out;
}

}  // namespace ecxx::common::json
