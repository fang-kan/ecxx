// ecxx — 通用错误与结果类型
// 错误通过 Status / Result<T> 返回，不用异常做控制流。
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace ecxx::common {

// 失败状态：人类可读消息 + 可选绝对偏移（字节偏移由调用方定义语境）。
// 默认构造为“成功”；任何带消息的构造都表示失败。
class Status {
public:
    Status() = default;

    Status(std::string message, std::optional<std::uint64_t> offset = std::nullopt)
        : ok_(false), message_(std::move(message)), offset_(offset) {}

    static Status failure(std::string message,
                          std::optional<std::uint64_t> offset = std::nullopt) {
        return Status(std::move(message), offset);
    }

    bool ok() const { return ok_; }

    const std::string& message() const { return message_; }

    const std::optional<std::uint64_t>& offset() const { return offset_; }

    // 形如 "read u32: out of bounds at offset 3"。
    std::string to_string() const {
        if (ok_) return "ok";
        std::string result = message_;
        if (offset_.has_value()) {
            result += " at offset ";
            result += std::to_string(*offset_);
        }
        return result;
    }

private:
    bool ok_ = true;
    std::string message_;
    std::optional<std::uint64_t> offset_;
};

// Result<T>：成功时持有 T，失败时持有 Status。
// value()/take() 要求 ok() 为真（调用方先检查）；不抛异常。
template <typename T>
class Result {
public:
    // 隐式构造，便于 `return value;` 与 `return Status::failure(...);`。
    Result(T value) : value_(std::move(value)) {}
    Result(Status status) : status_(std::move(status)) {}

    bool ok() const { return value_.has_value(); }

    T& value() { return *value_; }
    const T& value() const { return *value_; }

    // 移出成功值并清空；要求 ok()。
    T take() {
        T result = std::move(*value_);
        value_.reset();
        return result;
    }

    const Status& status() const { return status_; }

private:
    std::optional<T> value_;
    Status status_;
};

}  // namespace ecxx::common
