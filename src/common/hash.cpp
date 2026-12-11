#include "common/hash.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace ecxx::common {
namespace {

struct Md5Context {
    std::uint32_t state[4] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu,
                              0x10325476u};
    std::uint64_t length = 0;  // 已处理的明文字节数
    std::uint8_t buffer[64] = {};
    std::size_t buffer_size = 0;
};

constexpr std::uint32_t kShift[64] = {
    7,  12, 17, 22, 7,  12, 17, 22, 7,  12, 17, 22, 7,  12, 17, 22,
    5,  9,  14, 20, 5,  9,  14, 20, 5,  9,  14, 20, 5,  9,  14, 20,
    4,  11, 16, 23, 4,  11, 16, 23, 4,  11, 16, 23, 4,  11, 16, 23,
    6,  10, 15, 21, 6,  10, 15, 21, 6,  10, 15, 21, 6,  10, 15, 21};

constexpr std::uint32_t kK[64] = {
    0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu, 0xf57c0fafu,
    0x4787c62au, 0xa8304613u, 0xfd469501u, 0x698098d8u, 0x8b44f7afu,
    0xffff5bb1u, 0x895cd7beu, 0x6b901122u, 0xfd987193u, 0xa679438eu,
    0x49b40821u, 0xf61e2562u, 0xc040b340u, 0x265e5a51u, 0xe9b6c7aau,
    0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u, 0x21e1cde6u,
    0xc33707d6u, 0xf4d50d87u, 0x455a14edu, 0xa9e3e905u, 0xfcefa3f8u,
    0x676f02d9u, 0x8d2a4c8au, 0xfffa3942u, 0x8771f681u, 0x6d9d6122u,
    0xfde5380cu, 0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u,
    0x289b7ec6u, 0xeaa127fau, 0xd4ef3085u, 0x04881d05u, 0xd9d4d039u,
    0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u, 0xf4292244u, 0x432aff97u,
    0xab9423a7u, 0xfc93a039u, 0x655b59c3u, 0x8f0ccc92u, 0xffeff47du,
    0x85845dd1u, 0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u,
    0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u};

inline std::uint32_t rotl(std::uint32_t value, std::uint32_t shift) {
    return (value << shift) | (value >> (32u - shift));
}

void md5_transform(std::uint32_t state[4], const std::uint8_t block[64]) {
    std::uint32_t m[16];
    for (std::uint32_t i = 0; i < 16; ++i) {
        m[i] = static_cast<std::uint32_t>(block[i * 4]) |
               (static_cast<std::uint32_t>(block[i * 4 + 1]) << 8) |
               (static_cast<std::uint32_t>(block[i * 4 + 2]) << 16) |
               (static_cast<std::uint32_t>(block[i * 4 + 3]) << 24);
    }
    std::uint32_t a = state[0];
    std::uint32_t b = state[1];
    std::uint32_t c = state[2];
    std::uint32_t d = state[3];
    for (std::uint32_t i = 0; i < 64; ++i) {
        std::uint32_t f = 0;
        std::uint32_t g = 0;
        if (i < 16) {
            f = (b & c) | (~b & d);
            g = i;
        } else if (i < 32) {
            f = (d & b) | (~d & c);
            g = (5u * i + 1u) & 15u;
        } else if (i < 48) {
            f = b ^ c ^ d;
            g = (3u * i + 5u) & 15u;
        } else {
            f = c ^ (b | ~d);
            g = (7u * i) & 15u;
        }
        const std::uint32_t temp = d;
        d = c;
        c = b;
        b = b + rotl(a + f + kK[i] + m[g], kShift[i]);
        a = temp;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
}

void md5_update(Md5Context& ctx, const std::uint8_t* data, std::size_t size) {
    ctx.length += size;
    while (size != 0) {
        const std::size_t space = sizeof(ctx.buffer) - ctx.buffer_size;
        const std::size_t take = std::min(space, size);
        std::memcpy(ctx.buffer + ctx.buffer_size, data, take);
        ctx.buffer_size += take;
        data += take;
        size -= take;
        if (ctx.buffer_size == sizeof(ctx.buffer)) {
            md5_transform(ctx.state, ctx.buffer);
            ctx.buffer_size = 0;
        }
    }
}

std::array<std::uint8_t, 16> md5_final(Md5Context& ctx) {
    const std::uint64_t bit_length = ctx.length * 8u;
    const std::uint8_t pad = 0x80;
    md5_update(ctx, &pad, 1);
    static const std::uint8_t zero = 0;
    while (ctx.buffer_size != 56) {
        md5_update(ctx, &zero, 1);
    }
    std::uint8_t tail[8];
    for (std::uint32_t i = 0; i < 8; ++i) {
        tail[i] = static_cast<std::uint8_t>((bit_length >> (8u * i)) & 0xFFu);
    }
    // 末块含长度字段；直接写入缓冲并 transform（不再更新 length）。
    std::memcpy(ctx.buffer + 56, tail, 8);
    md5_transform(ctx.state, ctx.buffer);
    ctx.buffer_size = 0;
    std::array<std::uint8_t, 16> digest{};
    for (std::uint32_t i = 0; i < 4; ++i) {
        digest[i * 4] = static_cast<std::uint8_t>(ctx.state[i] & 0xFFu);
        digest[i * 4 + 1] =
            static_cast<std::uint8_t>((ctx.state[i] >> 8) & 0xFFu);
        digest[i * 4 + 2] =
            static_cast<std::uint8_t>((ctx.state[i] >> 16) & 0xFFu);
        digest[i * 4 + 3] =
            static_cast<std::uint8_t>((ctx.state[i] >> 24) & 0xFFu);
    }
    return digest;
}

}  // namespace

std::array<std::uint8_t, 16> md5(std::span<const std::uint8_t> data) {
    Md5Context ctx;
    if (!data.empty()) md5_update(ctx, data.data(), data.size());
    return md5_final(ctx);
}

std::string md5_upper_hex(std::span<const std::uint8_t> data) {
    const std::array<std::uint8_t, 16> digest = md5(data);
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string text;
    text.reserve(32);
    for (const std::uint8_t byte : digest) {
        text.push_back(kHex[byte >> 4]);
        text.push_back(kHex[byte & 0x0Fu]);
    }
    return text;
}

std::string md5_upper_hex(std::string_view text) {
    return md5_upper_hex(std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

std::uint32_t fnv1a32(std::span<const std::uint8_t> data) {
    std::uint32_t hash = kFnv1a32OffsetBasis;
    for (const std::uint8_t byte : data) {
        hash ^= static_cast<std::uint32_t>(byte);
        hash *= kFnv1a32Prime;
    }
    return hash;
}

std::uint32_t fnv1a32(std::string_view text) {
    return fnv1a32(std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

std::uint64_t fnv1a64(std::span<const std::uint8_t> data) {
    std::uint64_t hash = kFnv1a64OffsetBasis;
    for (const std::uint8_t byte : data) {
        hash ^= static_cast<std::uint64_t>(byte);
        hash *= kFnv1a64Prime;
    }
    return hash;
}

std::uint64_t fnv1a64(std::string_view text) {
    return fnv1a64(std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

namespace {

constexpr std::uint32_t kSha256K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu,
    0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u,
    0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u,
    0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u,
    0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
    0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu,
    0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u,
    0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u, 0x1e376c08u,
    0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu,
    0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

inline std::uint32_t rotr32(std::uint32_t value, unsigned bits) {
    return (value >> bits) | (value << (32 - bits));
}

void sha256_block(std::array<std::uint32_t, 8>& state,
                  const std::uint8_t* block) {
    std::uint32_t w[64];
    for (std::size_t i = 0; i < 16; ++i) {
        w[i] = (static_cast<std::uint32_t>(block[i * 4]) << 24) |
               (static_cast<std::uint32_t>(block[i * 4 + 1]) << 16) |
               (static_cast<std::uint32_t>(block[i * 4 + 2]) << 8) |
               static_cast<std::uint32_t>(block[i * 4 + 3]);
    }
    for (std::size_t i = 16; i < 64; ++i) {
        const std::uint32_t s0 = rotr32(w[i - 15], 7) ^
                                 rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const std::uint32_t s1 = rotr32(w[i - 2], 17) ^
                                 rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    std::uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    std::uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
    for (std::size_t i = 0; i < 64; ++i) {
        const std::uint32_t s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        const std::uint32_t ch = (e & f) ^ (~e & g);
        const std::uint32_t temp1 = h + s1 + ch + kSha256K[i] + w[i];
        const std::uint32_t s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const std::uint32_t temp2 = s0 + maj;
        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
    state[5] += f;
    state[6] += g;
    state[7] += h;
}

}  // namespace

std::array<std::uint8_t, 32> sha256(std::span<const std::uint8_t> data) {
    std::array<std::uint32_t, 8> state = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    const std::size_t full = data.size() / 64 * 64;
    for (std::size_t offset = 0; offset < full; offset += 64) {
        sha256_block(state, data.data() + offset);
    }
    std::array<std::uint8_t, 128> tail{};
    const std::size_t rest = data.size() - full;
    if (rest != 0) {
        std::copy_n(data.data() + full, rest, tail.data());
    }
    tail[rest] = 0x80;
    const std::size_t padded = rest + 1 + 8 <= 64 ? 64 : 128;
    const std::uint64_t bits = static_cast<std::uint64_t>(data.size()) * 8u;
    for (std::size_t i = 0; i < 8; ++i) {
        tail[padded - 1 - i] =
            static_cast<std::uint8_t>((bits >> (i * 8)) & 0xFF);
    }
    sha256_block(state, tail.data());
    if (padded == 128) sha256_block(state, tail.data() + 64);
    std::array<std::uint8_t, 32> out{};
    for (std::size_t i = 0; i < 8; ++i) {
        out[i * 4] = static_cast<std::uint8_t>(state[i] >> 24);
        out[i * 4 + 1] = static_cast<std::uint8_t>(state[i] >> 16);
        out[i * 4 + 2] = static_cast<std::uint8_t>(state[i] >> 8);
        out[i * 4 + 3] = static_cast<std::uint8_t>(state[i]);
    }
    return out;
}

std::string sha256_upper_hex(std::span<const std::uint8_t> data) {
    const std::array<std::uint8_t, 32> digest = sha256(data);
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string text;
    text.reserve(64);
    for (const std::uint8_t byte : digest) {
        text.push_back(kHex[byte >> 4]);
        text.push_back(kHex[byte & 0x0Fu]);
    }
    return text;
}

std::string sha256_upper_hex(std::string_view text) {
    return sha256_upper_hex(std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

}  // namespace ecxx::common
