// ecxx — 最小 JSON 解析/序列化（W13）
//
// 仅覆盖本项目需要的 JSON 子集，但解析是完整的 RFC 8259 值语法：
//   - UTF-8 输入（可带 BOM）；
//   - 对象保持字段插入顺序（写回 config/form 时键序固定）；
//   - 字符串转义（含 \uXXXX 与代理对）；
//   - 数字解析为 double，同时记录是否为整数值；
//   - 错误带字节偏移。
// 序列化默认 4 空格缩进，空数组/空对象写成 `[]` / `{}` 单行。
#pragma once

#include "common/result.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ecxx::common::json {

enum class Kind : std::uint8_t { Null, Bool, Number, String, Array, Object };

class Value {
public:
    Value() = default;

    static Value null() { return Value(); }
    static Value boolean(bool value);
    static Value number(double value);
    static Value integer(std::int64_t value);
    static Value string(std::string value);
    static Value array();
    static Value object();

    Kind kind() const noexcept { return kind_; }
    bool is_null() const noexcept { return kind_ == Kind::Null; }
    bool is_bool() const noexcept { return kind_ == Kind::Bool; }
    bool is_number() const noexcept { return kind_ == Kind::Number; }
    bool is_string() const noexcept { return kind_ == Kind::String; }
    bool is_array() const noexcept { return kind_ == Kind::Array; }
    bool is_object() const noexcept { return kind_ == Kind::Object; }
    bool is_integer_number() const noexcept;

    bool as_bool(bool fallback = false) const noexcept;
    double as_number(double fallback = 0.0) const noexcept;
    std::int64_t as_int64(std::int64_t fallback = 0) const noexcept;
    const std::string& as_string() const noexcept;
    std::string& as_string() noexcept;

    const std::vector<Value>& items() const noexcept { return array_; }
    std::vector<Value>& items() noexcept { return array_; }
    const std::vector<std::pair<std::string, Value>>& members() const noexcept {
        return object_;
    }
    std::vector<std::pair<std::string, Value>>& members() noexcept {
        return object_;
    }

    const Value* find(std::string_view key) const noexcept;
    Value* find(std::string_view key) noexcept;
    void set(std::string key, Value value);
    void push(Value value);

private:
    Kind kind_ = Kind::Null;
    bool bool_ = false;
    double number_ = 0.0;
    bool integer_number_ = false;
    std::int64_t integer_ = 0;
    std::string string_;
    std::vector<Value> array_;
    std::vector<std::pair<std::string, Value>> object_;
};

// 解析 UTF-8 JSON 文本；失败返回带字节偏移的 Status。
Result<Value> parse(std::string_view text);

// JSON 字符串转义（含两侧引号）。
std::string escape(std::string_view text);

// 序列化；indent<0 表示紧凑输出，否则按给定空格数缩进。
// 空数组/空对象始终写成 `[]` / `{}`。
std::string serialize(const Value& value, int indent = 4);

}  // namespace ecxx::common::json
