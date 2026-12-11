#include "common/bytes.h"

#include <bit>
#include <cstring>

namespace ecxx::common {
namespace {

Status out_of_bounds(const char* what, std::size_t position, std::size_t need,
                     std::size_t remaining) {
    std::string message = what;
    message += ": need ";
    message += std::to_string(need);
    message += " byte(s), only ";
    message += std::to_string(remaining);
    message += " remaining";
    return Status::failure(std::move(message), position);
}

}  // namespace

Result<std::uint8_t> ByteReader::read_u8() {
    if (remaining() < 1) return out_of_bounds("read u8", position_, 1, remaining());
    return data_[position_++];
}

Result<std::uint16_t> ByteReader::read_u16() {
    if (remaining() < 2) return out_of_bounds("read u16", position_, 2, remaining());
    const std::uint16_t value = static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(data_[position_]) |
        static_cast<std::uint16_t>(static_cast<std::uint16_t>(data_[position_ + 1]) << 8));
    position_ += 2;
    return value;
}

Result<std::uint32_t> ByteReader::read_u32() {
    if (remaining() < 4) return out_of_bounds("read u32", position_, 4, remaining());
    const std::uint32_t value =
        static_cast<std::uint32_t>(data_[position_]) |
        (static_cast<std::uint32_t>(data_[position_ + 1]) << 8) |
        (static_cast<std::uint32_t>(data_[position_ + 2]) << 16) |
        (static_cast<std::uint32_t>(data_[position_ + 3]) << 24);
    position_ += 4;
    return value;
}

Result<std::uint64_t> ByteReader::read_u64() {
    if (remaining() < 8) return out_of_bounds("read u64", position_, 8, remaining());
    std::uint64_t value = 0;
    for (unsigned i = 0; i < 8; ++i) {
        value |= static_cast<std::uint64_t>(data_[position_ + i]) << (8 * i);
    }
    position_ += 8;
    return value;
}

Result<float> ByteReader::read_f32() {
    auto bits = read_u32();
    if (!bits.ok()) return bits.status();
    return std::bit_cast<float>(bits.value());
}

Result<double> ByteReader::read_f64() {
    auto bits = read_u64();
    if (!bits.ok()) return bits.status();
    return std::bit_cast<double>(bits.value());
}

Result<std::span<const std::uint8_t>> ByteReader::read_bytes(std::size_t count) {
    if (remaining() < count) {
        return out_of_bounds("read bytes", position_, count, remaining());
    }
    const auto view = data_.subspan(position_, count);
    position_ += count;
    return view;
}

Result<std::vector<std::uint8_t>> ByteReader::read_bytes_copy(std::size_t count) {
    if (remaining() < count) {
        return out_of_bounds("read bytes", position_, count, remaining());
    }
    if (count == 0) return std::vector<std::uint8_t>{};
    const auto view = data_.subspan(position_, count);
    std::vector<std::uint8_t> result(view.begin(), view.end());
    position_ += count;
    return result;
}

Result<std::string> ByteReader::read_cstr() {
    const std::size_t start = position_;
    if (remaining() == 0) {
        return Status::failure("read cstr: missing NUL terminator", start);
    }
    const void* found = std::memchr(data_.data() + position_, 0, remaining());
    if (found == nullptr) {
        return Status::failure("read cstr: missing NUL terminator", start);
    }
    const auto* end_ptr = static_cast<const std::uint8_t*>(found);
    const std::size_t end = static_cast<std::size_t>(end_ptr - data_.data());
    std::string result(reinterpret_cast<const char*>(data_.data() + start), end - start);
    position_ = end + 1;
    return result;
}

Status ByteReader::skip(std::size_t count) {
    if (remaining() < count) {
        return out_of_bounds("skip", position_, count, remaining());
    }
    position_ += count;
    return {};
}

Status ByteReader::seek(std::size_t position) {
    if (position > data_.size()) {
        return Status::failure("seek: position past end", position);
    }
    position_ = position;
    return {};
}

void ByteWriter::write_u8(std::uint8_t value) {
    buffer_.push_back(value);
}

void ByteWriter::write_u16(std::uint16_t value) {
    const std::uint8_t bytes[2] = {
        static_cast<std::uint8_t>(value & 0xFFu),
        static_cast<std::uint8_t>((value >> 8) & 0xFFu),
    };
    write_bytes(bytes, sizeof(bytes));
}

void ByteWriter::write_u32(std::uint32_t value) {
    const std::uint8_t bytes[4] = {
        static_cast<std::uint8_t>(value & 0xFFu),
        static_cast<std::uint8_t>((value >> 8) & 0xFFu),
        static_cast<std::uint8_t>((value >> 16) & 0xFFu),
        static_cast<std::uint8_t>((value >> 24) & 0xFFu),
    };
    write_bytes(bytes, sizeof(bytes));
}

void ByteWriter::write_u64(std::uint64_t value) {
    std::uint8_t bytes[8] = {};
    for (unsigned i = 0; i < 8; ++i) {
        bytes[i] = static_cast<std::uint8_t>((value >> (8 * i)) & 0xFFu);
    }
    write_bytes(bytes, sizeof(bytes));
}

void ByteWriter::write_f32(float value) {
    write_u32(std::bit_cast<std::uint32_t>(value));
}

void ByteWriter::write_f64(double value) {
    write_u64(std::bit_cast<std::uint64_t>(value));
}

void ByteWriter::write_bytes(const void* data, std::size_t count) {
    if (count == 0) return;
    const std::size_t old_size = buffer_.size();
    if (count > buffer_.max_size() - old_size) {
        // 容量溢出；C++ 无法在不抛出的前提下继续，保留现有内容。
        return;
    }
    buffer_.resize(old_size + count);
    std::memcpy(buffer_.data() + old_size, data, count);
}

void ByteWriter::write_bytes(std::span<const std::uint8_t> data) {
    write_bytes(data.data(), data.size());
}

void ByteWriter::write_cstr(std::string_view text) {
    write_bytes(text.data(), text.size());
    write_u8(0);
}

Status ByteWriter::patch_u32(std::size_t position, std::uint32_t value) {
    if (position > buffer_.size() || buffer_.size() - position < 4) {
        return Status::failure("patch_u32: out of bounds", position);
    }
    buffer_[position] = static_cast<std::uint8_t>(value & 0xFFu);
    buffer_[position + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
    buffer_[position + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFFu);
    buffer_[position + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFFu);
    return {};
}

Status ByteWriter::patch_bytes(std::size_t position, std::span<const std::uint8_t> data) {
    if (position > buffer_.size() || data.size() > buffer_.size() - position) {
        return Status::failure("patch_bytes: out of bounds", position);
    }
    if (!data.empty()) {
        std::memcpy(buffer_.data() + position, data.data(), data.size());
    }
    return {};
}

void ByteWriter::align(std::size_t alignment, std::uint8_t fill) {
    if (alignment <= 1) return;
    const std::size_t remainder = buffer_.size() % alignment;
    if (remainder == 0) return;
    buffer_.resize(buffer_.size() + (alignment - remainder), fill);
}

std::vector<std::uint8_t> ByteWriter::take() {
    std::vector<std::uint8_t> result = std::move(buffer_);
    buffer_.clear();
    return result;
}

}  // namespace ecxx::common
