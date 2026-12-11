// ecxx — FNV-1a 哈希（32/64 位）
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace ecxx::common {

inline constexpr std::uint32_t kFnv1a32OffsetBasis = 0x811C9DC5u;
inline constexpr std::uint32_t kFnv1a32Prime = 0x01000193u;
inline constexpr std::uint64_t kFnv1a64OffsetBasis = 0xCBF29CE484222325ull;
inline constexpr std::uint64_t kFnv1a64Prime = 0x100000001B3ull;

std::uint32_t fnv1a32(std::span<const std::uint8_t> data);
std::uint32_t fnv1a32(std::string_view text);

std::uint64_t fnv1a64(std::span<const std::uint8_t> data);
std::uint64_t fnv1a64(std::string_view text);

// 标准 MD5（RFC 1321）。EPK export 的 `name@GUID` 中 GUID 是
// uppercase_hex(MD5(GBK 签名串))，见 docs/reference/epk-dispatch-plan.md §1。
std::array<std::uint8_t, 16> md5(std::span<const std::uint8_t> data);
// 16B 摘要 → 32 个大写十六进制 ASCII。
std::string md5_upper_hex(std::span<const std::uint8_t> data);
std::string md5_upper_hex(std::string_view text);

// 标准 SHA-256（FIPS 180-4）。t2e 严格回环用模块 `.ec` 的 SHA256 校验
// e2t 与 t2e 之间文件未被重建（docs/reference/t2e-strict-roundtrip-plan.md
// §4.3 E1、§7.1）。
std::array<std::uint8_t, 32> sha256(std::span<const std::uint8_t> data);
// 32B 摘要 → 64 个大写十六进制 ASCII。
std::string sha256_upper_hex(std::span<const std::uint8_t> data);
std::string sha256_upper_hex(std::string_view text);

}  // namespace ecxx::common
