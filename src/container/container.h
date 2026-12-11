// ecxx — .e 容器解析（CNWTEPRG / 100B 段头 / 分组 XOR 校验）
//
// 只认识“段”，不认识方法或资源。段数据以文件缓冲上的 offset/length 视图
// 暴露，解析期不复制；整个文件缓冲由 Container 持有。
#pragma once

#include "common/result.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::container {

inline constexpr char kFileSignature[] = "CNWTEPRG";
inline constexpr std::size_t kFileSignatureSize = 8;
inline constexpr std::size_t kSegmentHeaderSize = 100;
inline constexpr std::uint32_t kSegmentMagic = 0x15117319u;

struct SegmentHeader {
    std::uint32_t magic = 0;
    std::uint32_t header_check = 0;
    std::uint32_t type_tag = 0;
    std::string name;  // 解码后的 32B 名称字段（GBK -> UTF-8）
    std::uint32_t ordinal = 0;
    std::uint32_t flags = 0;
    std::uint32_t data_check = 0;
    std::uint32_t data_length = 0;
    std::size_t header_offset = 0;  // 100B 段头在文件中的绝对偏移
    std::size_t data_offset = 0;    // 段数据在文件中的绝对偏移
    bool header_check_ok = false;
    bool data_check_ok = false;
    // 原始 100B 段头。写回时以它为底本，只重算 +4/+52/+56；
    // 段名原始字节与 60..99 未知区由此原样保留，绝不按解码结果重新编码。
    std::array<std::uint8_t, kSegmentHeaderSize> raw_header{};
};

// 4 字节分组 XOR 校验：acc[i&3] ^= byte[i]，
// 结果 = acc0 | acc1<<8 | acc2<<16 | acc3<<24。
std::uint32_t segment_checksum(std::span<const std::uint8_t> data);

// 还原 32B 名称字段：第 i 字节与类型字节 ((i+1)&3) 做 XOR，取首个 NUL 前
// 的 GBK 文本并转成 UTF-8。GBK 非法时用 \xNN 转义，保证输出始终是 UTF-8。
std::string decode_segment_name(std::span<const std::uint8_t> raw_name,
                                std::uint32_t type_tag);

// 已知段类型名（UTF-8）；未知类型返回空串，由调用方决定展示方式。
std::string_view segment_type_name(std::uint32_t type_tag) noexcept;

class Container {
public:
    // 读取并解析整个 .e 文件。解析错误带绝对文件偏移。
    common::Status parse_file(std::string_view utf8_path);

    // 接管文件缓冲并解析，不复制数据。
    common::Status parse_buffer(std::vector<std::uint8_t> file_data);

    const std::vector<SegmentHeader>& segments() const { return segments_; }
    std::size_t segment_count() const { return segments_.size(); }

    // 第 i 段数据的只读视图（解析得到的段指向 file_data_ 内部）：
    // 越界返回空视图。
    std::span<const std::uint8_t> data(std::size_t index) const;

    // 整个文件缓冲；用于校验零拷贝视图的指针归属。
    const std::vector<std::uint8_t>& file_data() const { return file_data_; }

    // 写回：文件签名 + 每段（100B 段头 + 段数据）。
    // 段头从 raw_header 原样复制，+52 数据校验、+56 数据长度按当前段数据重算，
    // +4 头校验覆盖 +8..+99 重算；其余字节（含段名原始字节与 60..99）不变。
    // 输出一次预留容量、单遍写出。
    common::Result<std::vector<std::uint8_t>> serialize() const;

    // 可修改入口，供后续 t2e 使用；越界返回 nullptr。
    // 注意：改类型 TAG 不会重新编码段名原始字节，调用方需自行维护 raw_header。
    SegmentHeader* segment_mut(std::size_t index);

    // 替换第 i 段数据（接管所有权）；同时更新 data_length/data_check。
    // 越界或长度超过 u32 返回 Status。解析得到的未替换段仍用 file_data_ 视图。
    common::Status set_segment_data(std::size_t index,
                                    std::vector<std::uint8_t> data);

private:
    std::vector<std::uint8_t> file_data_;
    std::vector<SegmentHeader> segments_;
    // 与 segments_ 平行的数据覆盖区；无值为空表示沿用 file_data_ 中的视图。
    std::vector<std::optional<std::vector<std::uint8_t>>> owned_data_;
};

}  // namespace ecxx::container
