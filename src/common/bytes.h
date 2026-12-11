// ecxx — 字节读取/写入（小端）
#pragma once

#include "common/result.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ecxx::common {

// 只读视图上的索引式读取器；所有越界读取返回 Status，
// 并在 offset() 中给出绝对字节偏移（失败时位置不变）。
class ByteReader {
public:
    ByteReader(const std::uint8_t* data, std::size_t size)
        : data_(data, size) {}
    explicit ByteReader(std::span<const std::uint8_t> data) : data_(data) {}
    explicit ByteReader(const std::vector<std::uint8_t>& data)
        : data_(data.data(), data.size()) {}

    std::size_t position() const { return position_; }
    std::size_t size() const { return data_.size(); }
    std::size_t remaining() const { return data_.size() - position_; }
    bool eof() const { return position_ == data_.size(); }

    Result<std::uint8_t> read_u8();
    Result<std::uint16_t> read_u16();
    Result<std::uint32_t> read_u32();
    Result<std::uint64_t> read_u64();
    Result<float> read_f32();
    Result<double> read_f64();

    // 返回指向内部缓冲的视图（不拷贝）。
    Result<std::span<const std::uint8_t>> read_bytes(std::size_t count);
    Result<std::vector<std::uint8_t>> read_bytes_copy(std::size_t count);

    // 读取 NUL 结尾串（不含 NUL）；无 NUL 时返回错误。
    Result<std::string> read_cstr();

    Status skip(std::size_t count);
    Status seek(std::size_t position);

private:
    std::span<const std::uint8_t> data_;
    std::size_t position_ = 0;
};

// 动态增长的字节写入器；小端写入。
class ByteWriter {
public:
    ByteWriter() = default;
    explicit ByteWriter(std::size_t reserve) { buffer_.reserve(reserve); }

    void reserve(std::size_t capacity) { buffer_.reserve(capacity); }
    std::size_t size() const { return buffer_.size(); }
    std::size_t capacity() const { return buffer_.capacity(); }
    bool empty() const { return buffer_.empty(); }

    const std::vector<std::uint8_t>& data() const { return buffer_; }
    std::span<const std::uint8_t> span() const {
        return std::span<const std::uint8_t>(buffer_.data(), buffer_.size());
    }

    void write_u8(std::uint8_t value);
    void write_u16(std::uint16_t value);
    void write_u32(std::uint32_t value);
    void write_u64(std::uint64_t value);
    void write_f32(float value);
    void write_f64(double value);

    void write_bytes(const void* data, std::size_t count);
    void write_bytes(std::span<const std::uint8_t> data);
    // 写入文本字节及结尾 NUL。
    void write_cstr(std::string_view text);

    // 覆盖已写入的 4 字节；越界返回错误（offset 为 pos）。
    Status patch_u32(std::size_t position, std::uint32_t value);
    Status patch_bytes(std::size_t position, std::span<const std::uint8_t> data);

    // 用 fill 补齐到 alignment 的整数倍；alignment <= 1 时无操作。
    void align(std::size_t alignment, std::uint8_t fill = 0);

    // 清空但保留容量，便于复用大缓冲。
    void reset() { buffer_.clear(); }

    // 移出内部缓冲（不再拷贝），写入器随后为空。
    std::vector<std::uint8_t> take();

private:
    std::vector<std::uint8_t> buffer_;
};

}  // namespace ecxx::common
