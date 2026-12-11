#include "container/container.h"

#include "common/encoding.h"
#include "common/file_io.h"
#include "common/hex.h"

#include <array>
#include <cstring>
#include <string>
#include <utility>

namespace ecxx::container {
namespace {

std::uint32_t read_u32(const std::uint8_t* data) {
    std::uint32_t value = 0;
    std::memcpy(&value, data, sizeof(value));
    return value;
}

void write_u32(std::uint8_t* data, std::uint32_t value) {
    std::memcpy(data, &value, sizeof(value));
}

// 已知类型按 TAG 的最高字节分类（0x02007319 -> 0x02）。
std::uint8_t type_code(std::uint32_t type_tag) {
    return static_cast<std::uint8_t>(type_tag >> 24);
}

std::string hex_u32(std::uint32_t value) {
    return common::format_hex_u32(value, 8);
}

std::string escape_invalid_gbk(const std::array<char, 32>& bytes, std::size_t size) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string result;
    result.reserve(size);
    for (std::size_t i = 0; i < size; ++i) {
        const auto byte = static_cast<unsigned char>(bytes[i]);
        if (byte >= 0x20 && byte < 0x7F && byte != '\\') {
            result.push_back(static_cast<char>(byte));
        } else {
            result += "\\x";
            result.push_back(kHex[byte >> 4]);
            result.push_back(kHex[byte & 0x0F]);
        }
    }
    return result;
}

}  // namespace

std::uint32_t segment_checksum(std::span<const std::uint8_t> data) {
    std::uint32_t acc = 0;
    std::size_t offset = 0;
    // 整 4 字节按小端 u32 异或，等价于 acc[i&3] ^= byte[i]。
    for (; offset + 4 <= data.size(); offset += 4) {
        std::uint32_t word = 0;
        std::memcpy(&word, data.data() + offset, sizeof(word));
        acc ^= word;
    }
    std::size_t shift = 0;
    for (; offset < data.size(); ++offset, shift += 8) {
        acc ^= static_cast<std::uint32_t>(data[offset]) << shift;
    }
    return acc;
}

std::string decode_segment_name(std::span<const std::uint8_t> raw_name,
                                std::uint32_t type_tag) {
    std::array<char, 32> bytes{};
    std::size_t size = 0;
    for (std::size_t i = 0; i < 32; ++i) {
        const std::uint8_t source = i < raw_name.size() ? raw_name[i] : 0;
        const std::uint8_t key =
            static_cast<std::uint8_t>(type_tag >> (8 * ((i + 1) & 3)));
        const std::uint8_t decoded = static_cast<std::uint8_t>(source ^ key);
        if (decoded == 0) break;
        bytes[size++] = static_cast<char>(decoded);
    }

    auto utf8 = common::gbk_to_utf8(std::string_view(bytes.data(), size));
    if (utf8.ok()) return utf8.take();
    return escape_invalid_gbk(bytes, size);
}

std::string_view segment_type_name(std::uint32_t type_tag) noexcept {
    switch (type_code(type_tag)) {
        case 0x01: return "用户信息";
        case 0x02: return "系统信息";
        case 0x03: return "程序";
        case 0x04: return "资源";
        case 0x05: return "符号名";
        case 0x07: return "空段";
        case 0x08: return "初始模块";
        case 0x09: return "编辑信息2";
        case 0x0A: return "事件";
        case 0x0B: return "公开动作";
        case 0x0C: return "模块记录";
        case 0x0D: return "易包";
        case 0x0E: return "分组";
        case 0x0F: return "易模块记录2";
        default: return {};
    }
}

common::Status Container::parse_file(std::string_view utf8_path) {
    auto read = common::read_all(utf8_path);
    if (!read.ok()) return read.status();
    return parse_buffer(read.take());
}

common::Status Container::parse_buffer(std::vector<std::uint8_t> file_data) {
    file_data_ = std::move(file_data);
    segments_.clear();
    owned_data_.clear();

    const std::uint8_t* bytes = file_data_.data();
    const std::size_t size = file_data_.size();

    if (size < kFileSignatureSize) {
        return common::Status::failure(
            "file too small for " + std::string(kFileSignature) +
                " signature: " + std::to_string(size) + " bytes",
            0);
    }
    for (std::size_t i = 0; i < kFileSignatureSize; ++i) {
        if (bytes[i] != static_cast<std::uint8_t>(kFileSignature[i])) {
            return common::Status::failure(
                std::string("invalid file signature: expected ") + kFileSignature,
                i);
        }
    }

    std::vector<SegmentHeader> parsed_segments;
    std::size_t offset = kFileSignatureSize;
    std::size_t segment_index = 0;
    while (offset < size) {
        const std::size_t header_offset = offset;
        if (size - offset < kSegmentHeaderSize) {
            return common::Status::failure(
                "segment " + std::to_string(segment_index) +
                    ": truncated 100-byte header, only " +
                    std::to_string(size - offset) + " bytes remain",
                header_offset);
        }

        const std::uint32_t magic = read_u32(bytes + offset);
        if (magic != kSegmentMagic) {
            return common::Status::failure(
                "segment " + std::to_string(segment_index) +
                    ": bad magic (expected 0x15117319, got 0x" + hex_u32(magic) +
                    ")",
                header_offset);
        }

        const std::uint32_t stored_header_check = read_u32(bytes + offset + 4);
        const std::uint32_t computed_header_check =
            segment_checksum(std::span<const std::uint8_t>(bytes + offset + 8, 92));
        if (stored_header_check != computed_header_check) {
            return common::Status::failure(
                "segment " + std::to_string(segment_index) +
                    ": header checksum mismatch (stored 0x" +
                    hex_u32(stored_header_check) + ", computed 0x" +
                    hex_u32(computed_header_check) + ")",
                header_offset + 4);
        }

        SegmentHeader header;
        header.magic = magic;
        header.header_check = stored_header_check;
        header.type_tag = read_u32(bytes + offset + 8);
        header.name = decode_segment_name(
            std::span<const std::uint8_t>(bytes + offset + 12, 32),
            header.type_tag);
        header.ordinal = read_u32(bytes + offset + 44);
        header.flags = read_u32(bytes + offset + 48);
        header.data_check = read_u32(bytes + offset + 52);
        header.data_length = read_u32(bytes + offset + 56);
        header.header_offset = header_offset;
        header.data_offset = header_offset + kSegmentHeaderSize;
        header.header_check_ok = true;
        std::memcpy(header.raw_header.data(), bytes + header_offset,
                    kSegmentHeaderSize);

        const std::size_t available_data = size - header.data_offset;
        if (header.data_length > available_data) {
            return common::Status::failure(
                "segment " + std::to_string(segment_index) +
                    ": data length " + std::to_string(header.data_length) +
                    " exceeds file bounds (" + std::to_string(available_data) +
                    " bytes available)",
                header_offset + 56);
        }

        const auto segment_data =
            std::span<const std::uint8_t>(bytes + header.data_offset, header.data_length);
        header.data_check_ok = header.data_check == segment_checksum(segment_data);

        parsed_segments.push_back(std::move(header));
        offset = header.data_offset + header.data_length;
        ++segment_index;
    }

    segments_ = std::move(parsed_segments);
    owned_data_.resize(segments_.size());
    return {};
}

std::span<const std::uint8_t> Container::data(std::size_t index) const {
    if (index >= segments_.size()) return {};
    if (index < owned_data_.size() && owned_data_[index].has_value()) {
        const std::vector<std::uint8_t>& owned = *owned_data_[index];
        return std::span<const std::uint8_t>(owned.data(), owned.size());
    }
    const SegmentHeader& header = segments_[index];
    if (header.data_offset > file_data_.size() ||
        header.data_length > file_data_.size() - header.data_offset) {
        return {};
    }
    return std::span<const std::uint8_t>(file_data_.data() + header.data_offset,
                                         header.data_length);
}

SegmentHeader* Container::segment_mut(std::size_t index) {
    if (index >= segments_.size()) return nullptr;
    return &segments_[index];
}

common::Status Container::set_segment_data(std::size_t index,
                                           std::vector<std::uint8_t> data) {
    if (index >= segments_.size()) {
        return common::Status::failure("segment index " + std::to_string(index) +
                                       " out of range (count " +
                                       std::to_string(segments_.size()) + ")");
    }
    if (data.size() > 0xFFFFFFFFu) {
        return common::Status::failure(
            "segment " + std::to_string(index) + ": data length " +
            std::to_string(data.size()) + " exceeds u32");
    }

    if (owned_data_.size() != segments_.size()) {
        owned_data_.resize(segments_.size());
    }
    SegmentHeader& header = segments_[index];
    header.data_length = static_cast<std::uint32_t>(data.size());
    header.data_check = segment_checksum(data);
    owned_data_[index] = std::move(data);
    return {};
}

common::Result<std::vector<std::uint8_t>> Container::serialize() const {
    // 先算总长并一次预留，避免逐段扩容造成 O(n²) 拷贝。
    std::size_t total = kFileSignatureSize;
    for (std::size_t i = 0; i < segments_.size(); ++i) {
        const std::span<const std::uint8_t> segment_data = data(i);
        if (segment_data.size() > 0xFFFFFFFFu) {
            return common::Status::failure(
                "segment " + std::to_string(i) + ": data length " +
                std::to_string(segment_data.size()) + " exceeds u32");
        }
        if (total > static_cast<std::size_t>(-1) - kSegmentHeaderSize ||
            total + kSegmentHeaderSize >
                static_cast<std::size_t>(-1) - segment_data.size()) {
            return common::Status::failure("container too large to serialize");
        }
        total += kSegmentHeaderSize + segment_data.size();
    }

    std::vector<std::uint8_t> out;
    out.reserve(total);
    out.insert(out.end(), kFileSignature,
               kFileSignature + kFileSignatureSize);

    for (std::size_t i = 0; i < segments_.size(); ++i) {
        const SegmentHeader& segment = segments_[i];
        const std::span<const std::uint8_t> segment_data = data(i);

        // 以原始 100B 段头为底本：段名原始字节与 60..99 未知区一律不动。
        std::array<std::uint8_t, kSegmentHeaderSize> header = segment.raw_header;
        write_u32(header.data(), segment.magic);
        write_u32(header.data() + 8, segment.type_tag);
        write_u32(header.data() + 44, segment.ordinal);
        write_u32(header.data() + 48, segment.flags);
        write_u32(header.data() + 52, segment_checksum(segment_data));
        write_u32(header.data() + 56,
                  static_cast<std::uint32_t>(segment_data.size()));
        // +4 覆盖 +8..+99，必须在其余字段落定后再算。
        write_u32(header.data() + 4,
                  segment_checksum(std::span<const std::uint8_t>(
                      header.data() + 8, kSegmentHeaderSize - 8)));

        out.insert(out.end(), header.begin(), header.end());
        out.insert(out.end(), segment_data.begin(), segment_data.end());
    }

    return out;
}

}  // namespace ecxx::container
