// ecxx — fne-only 动态支持库打包/加载实现（W22a1）
#include "codegen/dynamic_libs.h"

#include "codegen/static_libs.h"

#include "common/encoding.h"
#include "common/file_io.h"
#include "common/hash.h"
#include "common/text_util.h"

// 预编译运行期桩（scripts/gen_dynamic_stub.ps1 生成，随仓库提供）。
#include "../../scripts/stub/dynamic_runtime_stub_inc.h"
// 批 81（C81-1a）：独立编译桩（-Independent 生成）；外部模式绝不使用。
#include "../../scripts/stub/dynamic_runtime_stub_independent_inc.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <numeric>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ecxx::codegen {
namespace {

void append_u16(std::vector<std::uint8_t>& data, std::uint16_t value) {
    data.push_back(static_cast<std::uint8_t>(value & 0xFF));
    data.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
}

void append_u32(std::vector<std::uint8_t>& data, std::uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8) {
        data.push_back(static_cast<std::uint8_t>((value >> shift) & 0xFF));
    }
}

// ---- 预编译运行期桩：描述表与 .edesc 节补丁（W22a1） ----
//
// 描述记录布局与 scripts/stub/dynamic_runtime_stub.c 的 ECXX_DYN_DESC
// 必须逐字节一致：定长字段，无指针，因此不需要运行期重定位。

constexpr std::size_t kDynamicDescShortNameBytes = 32;
constexpr std::size_t kDynamicDescGuidBytes = 40;
constexpr std::size_t kDynamicDescFileNameChars = 64;
constexpr std::size_t kDynamicDescFileNameBytes = 64;
constexpr std::size_t kDynamicDescResourceChars = 96;
constexpr std::size_t kDynamicDescRecordBytes =
    kDynamicDescShortNameBytes + kDynamicDescGuidBytes +
    kDynamicDescFileNameChars * 2 + kDynamicDescFileNameBytes +
    kDynamicDescResourceChars * 2 + 3 * 4 + 32 + 4 + 4;
static_assert(kDynamicDescRecordBytes == 508,
              "ECXX_DYN_DESC 记录布局与运行期桩不一致");

// 批 81：独立桩描述表布局（scripts/stub/dynamic_runtime_stub.c 的
// ECXX_DESC_HEADER + ECXX_DYN_DESC，-DECXX_INDEPENDENT_STUB 分支）：
//   header: u32 count; u32 flags(bit0=debug); wchar_t outlib_dir[260]
//   record: 原有 508B 记录 + int extract_only
constexpr std::size_t kIndependentDescOutlibChars = 260;
constexpr std::size_t kIndependentDescHeaderBytes =
    4 + 4 + kIndependentDescOutlibChars * 2;  // 528
constexpr std::size_t kIndependentDescRecordBytes =
    kDynamicDescRecordBytes + 4;  // 512
static_assert(kIndependentDescHeaderBytes == 528,
              "独立桩描述表头布局与运行期桩不一致");
static_assert(kIndependentDescRecordBytes == 512,
              "独立桩描述记录布局与运行期桩不一致");

void append_fixed(std::vector<std::uint8_t>& out, std::string_view text,
                  std::size_t capacity) {
    out.insert(out.end(), text.begin(), text.end());
    out.resize(out.size() + (capacity - text.size()), 0);
}

void append_wide_fixed(std::vector<std::uint8_t>& out,
                       std::wstring_view text, std::size_t capacity_chars) {
    for (const wchar_t ch : text) {
        const auto value = static_cast<std::uint16_t>(ch);
        out.push_back(static_cast<std::uint8_t>(value & 0xFF));
        out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
    }
    out.resize(out.size() + (capacity_chars - text.size()) * 2, 0);
}

bool parse_sha256_hex(std::string_view text, std::vector<std::uint8_t>& out) {
    if (text.size() != 64) return false;
    out.reserve(32);
    for (std::size_t i = 0; i < text.size(); i += 2) {
        auto digit = [](char ch) -> int {
            if (ch >= '0' && ch <= '9') return ch - '0';
            if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
            if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
            return -1;
        };
        const int hi = digit(text[i]);
        const int lo = digit(text[i + 1]);
        if (hi < 0 || lo < 0) return false;
        out.push_back(static_cast<std::uint8_t>((hi << 4) | lo));
    }
    return true;
}

std::uint16_t read_u16_at(std::span<const std::uint8_t> data,
                          std::size_t offset) {
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(data[offset]) |
        static_cast<std::uint16_t>(data[offset + 1] << 8));
}

std::uint32_t read_u32_at(std::span<const std::uint8_t> data,
                          std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

void write_u32_at(std::vector<std::uint8_t>& data, std::size_t offset,
                  std::uint32_t value) {
    data[offset] = static_cast<std::uint8_t>(value & 0xFF);
    data[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    data[offset + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    data[offset + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
}

common::Result<std::vector<std::uint8_t>> make_dynamic_descriptor_blob(
    const std::vector<DynamicLibrarySpec>& libraries) {
    std::vector<std::uint8_t> blob;
    blob.reserve(4 + libraries.size() * kDynamicDescRecordBytes);
    append_u32(blob, static_cast<std::uint32_t>(libraries.size()));
    for (const DynamicLibrarySpec& lib : libraries) {
        if (lib.short_name.size() >= kDynamicDescShortNameBytes ||
            lib.guid.size() >= kDynamicDescGuidBytes ||
            lib.file_name.size() >= kDynamicDescFileNameBytes ||
            lib.resource_name.size() >= kDynamicDescResourceChars) {
            return common::Status::failure("动态库描述超长: " +
                                           lib.short_name);
        }
        const auto file_name = common::utf8_to_wide(lib.file_name);
        const auto resource_name = common::utf8_to_wide(lib.resource_name);
        if (!file_name.ok() || !resource_name.ok()) {
            return common::Status::failure("动态库描述 UTF-16 转换失败: " +
                                           lib.short_name);
        }
        if (file_name.value().size() >= kDynamicDescFileNameChars ||
            resource_name.value().size() >= kDynamicDescResourceChars) {
            return common::Status::failure("动态库描述超长: " +
                                           lib.short_name);
        }
        std::vector<std::uint8_t> sha;
        if (!parse_sha256_hex(lib.sha256, sha)) {
            return common::Status::failure("动态库 SHA-256 格式错误: " +
                                           lib.short_name);
        }
        append_fixed(blob, lib.short_name, kDynamicDescShortNameBytes);
        append_fixed(blob, lib.guid, kDynamicDescGuidBytes);
        append_wide_fixed(blob, file_name.value(),
                          kDynamicDescFileNameChars);
        append_fixed(blob, lib.file_name, kDynamicDescFileNameBytes);
        append_wide_fixed(blob, resource_name.value(),
                          kDynamicDescResourceChars);
        append_u32(blob, static_cast<std::uint32_t>(lib.major));
        append_u32(blob, static_cast<std::uint32_t>(lib.minor));
        append_u32(blob, static_cast<std::uint32_t>(lib.build));
        blob.insert(blob.end(), sha.begin(), sha.end());
        append_u32(blob, lib.command_count);
        append_u32(blob, lib.allow_embedded ? 1u : 0u);
    }
    return blob;
}

// 批 81（C81-1a）：独立桩描述表。头部带解包目录与 flags；记录多一个
// extract_only。运行期桩按此布局读取（见 stub 的 ECXX_INDEPENDENT_STUB）。
common::Result<std::vector<std::uint8_t>> make_independent_descriptor_blob(
    const std::vector<DynamicLibrarySpec>& libraries,
    std::wstring_view outlib_dir, bool debug_build) {
    if (outlib_dir.size() >= kIndependentDescOutlibChars) {
        return common::Status::failure("独立编译解包目录名过长");
    }
    std::vector<std::uint8_t> blob;
    blob.reserve(4 + 4 + kIndependentDescOutlibChars * 2 +
                 libraries.size() * kIndependentDescRecordBytes);
    append_u32(blob, static_cast<std::uint32_t>(libraries.size()));
    append_u32(blob, debug_build ? 1u : 0u);
    append_wide_fixed(blob, outlib_dir, kIndependentDescOutlibChars);
    for (const DynamicLibrarySpec& lib : libraries) {
        if (lib.short_name.size() >= kDynamicDescShortNameBytes ||
            lib.guid.size() >= kDynamicDescGuidBytes ||
            lib.file_name.size() >= kDynamicDescFileNameBytes ||
            lib.resource_name.size() >= kDynamicDescResourceChars) {
            return common::Status::failure("动态库描述超长: " +
                                           lib.short_name);
        }
        const auto file_name = common::utf8_to_wide(lib.file_name);
        const auto resource_name = common::utf8_to_wide(lib.resource_name);
        if (!file_name.ok() || !resource_name.ok()) {
            return common::Status::failure("动态库描述 UTF-16 转换失败: " +
                                           lib.short_name);
        }
        if (file_name.value().size() >= kDynamicDescFileNameChars ||
            resource_name.value().size() >= kDynamicDescResourceChars) {
            return common::Status::failure("动态库描述超长: " +
                                           lib.short_name);
        }
        std::vector<std::uint8_t> sha;
        if (!parse_sha256_hex(lib.sha256, sha)) {
            return common::Status::failure("动态库 SHA-256 格式错误: " +
                                           lib.short_name);
        }
        append_fixed(blob, lib.short_name, kDynamicDescShortNameBytes);
        append_fixed(blob, lib.guid, kDynamicDescGuidBytes);
        append_wide_fixed(blob, file_name.value(),
                          kDynamicDescFileNameChars);
        append_fixed(blob, lib.file_name, kDynamicDescFileNameBytes);
        append_wide_fixed(blob, resource_name.value(),
                          kDynamicDescResourceChars);
        append_u32(blob, static_cast<std::uint32_t>(lib.major));
        append_u32(blob, static_cast<std::uint32_t>(lib.minor));
        append_u32(blob, static_cast<std::uint32_t>(lib.build));
        blob.insert(blob.end(), sha.begin(), sha.end());
        append_u32(blob, lib.command_count);
        append_u32(blob, lib.allow_embedded ? 1u : 0u);
        append_u32(blob, lib.extract_only ? 1u : 0u);
    }
    return blob;
}

// 把描述表写入预编译桩的描述节：在文件尾追加数据并更新节头。
// 预编译桩里该节只有 4B 占位，避免运行期依赖外部 C 编译器。
// W31b：节名由 TargetProfile.runtime_stub.section 提供（默认 .edesc）。
common::Result<std::vector<std::uint8_t>> patch_dynamic_stub_object(
    std::span<const std::uint8_t> stub, std::span<const std::uint8_t> blob,
    std::string_view section_name) {
    constexpr std::size_t kCoffHeaderBytes = 20;
    constexpr std::size_t kCoffSectionBytes = 40;
    constexpr std::uint16_t kMachineI386 = 0x014C;
    if (section_name.empty() || section_name.size() > 8) {
        return common::Status::failure("动态库运行期桩节名无效: " +
                                       std::string(section_name));
    }
    if (stub.size() < kCoffHeaderBytes) {
        return common::Status::failure("预编译运行期桩过短");
    }
    if (read_u16_at(stub, 0) != kMachineI386) {
        return common::Status::failure("预编译运行期桩不是 i386 COFF");
    }
    const std::size_t section_count = read_u16_at(stub, 2);
    if (stub.size() <
        kCoffHeaderBytes + kCoffSectionBytes * section_count) {
        return common::Status::failure("预编译运行期桩节表不完整");
    }
    const std::string_view kWanted = section_name;
    for (std::size_t i = 0; i < section_count; ++i) {
        const std::size_t offset =
            kCoffHeaderBytes + kCoffSectionBytes * i;
        bool match = true;
        for (std::size_t k = 0; k < 8; ++k) {
            const char expected = k < kWanted.size() ? kWanted[k] : '\0';
            if (stub[offset + k] != static_cast<std::uint8_t>(expected)) {
                match = false;
                break;
            }
        }
        if (!match) continue;
        std::vector<std::uint8_t> out(stub.begin(), stub.end());
        while ((out.size() & 3u) != 0) out.push_back(0);
        const std::uint32_t raw_offset =
            static_cast<std::uint32_t>(out.size());
        out.insert(out.end(), blob.begin(), blob.end());
        // +16 SizeOfRawData / +20 PointerToRawData / +36 Characteristics
        //（+8/+12 是 VirtualSize/VirtualAddress，不是文件布局字段）。
        write_u32_at(out, offset + 16,
                     static_cast<std::uint32_t>(blob.size()));
        write_u32_at(out, offset + 20, raw_offset);
        std::uint32_t characteristics = read_u32_at(stub, offset + 36);
        characteristics &= ~0x00000080u;  // 清 CNT_UNINITIALIZED_DATA
        characteristics |= 0x00000040u;   // 置 CNT_INITIALIZED_DATA
        if ((characteristics & 0x00F00000u) == 0) {
            characteristics |= 0x00300000u;  // 4 字节对齐
        }
        write_u32_at(out, offset + 36, characteristics);
        return out;
    }
    return common::Status::failure("预编译运行期桩缺少 .edesc 节");
}

std::string system_error_text(DWORD code) {
    return "Win32 error " + std::to_string(code);
}

}  // namespace

std::string sha256_hex(std::span<const std::uint8_t> data) {
    const auto digest = common::sha256(data);
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out(64, '0');
    for (std::size_t i = 0; i < digest.size(); ++i) {
        out[i * 2] = kDigits[digest[i] >> 4];
        out[i * 2 + 1] = kDigits[digest[i] & 0x0F];
    }
    return out;
}

// R15-10：.fne 动辄 10MB（rocket_support.fne 10.1MB），手写 32 位 SHA-256
// 约 50MB/s，会让“普通编译”为单个动态库付 ~190ms。优先使用系统 CNG
// （bcrypt.dll，SHA 指令/优化实现），失败时回退到内置实现。SHA 结果必须
// 逐位一致：`ECXX_SHA_VERIFY=1` 时同时算两份并比对（仅诊断）。
struct BcryptApi {
    HMODULE module = nullptr;
    LONG(WINAPI* open)(void**, const wchar_t*, const wchar_t*, unsigned long) =
        nullptr;
    LONG(WINAPI* get_property)(void*, const wchar_t*, unsigned char*,
                               unsigned long, unsigned long*,
                               unsigned long) = nullptr;
    LONG(WINAPI* create_hash)(void*, void**, unsigned char*, unsigned long,
                              unsigned char*, unsigned long,
                              unsigned long) = nullptr;
    LONG(WINAPI* hash_data)(void*, unsigned char*, unsigned long,
                            unsigned long) = nullptr;
    LONG(WINAPI* finish_hash)(void*, unsigned char*, unsigned long,
                              unsigned long) = nullptr;
    LONG(WINAPI* destroy_hash)(void*) = nullptr;
    LONG(WINAPI* close)(void*, unsigned long) = nullptr;

    bool ok() const {
        return module != nullptr && open != nullptr &&
               get_property != nullptr && create_hash != nullptr &&
               hash_data != nullptr && finish_hash != nullptr &&
               destroy_hash != nullptr && close != nullptr;
    }
};

const BcryptApi& bcrypt_api() {
    static const BcryptApi api = [] {
        BcryptApi loaded;
        loaded.module = LoadLibraryW(L"bcrypt.dll");
        if (loaded.module == nullptr) return loaded;
        const auto load = [&loaded](const char* name) -> FARPROC {
            return GetProcAddress(loaded.module, name);
        };
        const auto assign = [](auto& target, FARPROC proc) {
            if (proc == nullptr) return;
            static_assert(sizeof(target) == sizeof(proc));
            std::memcpy(&target, &proc, sizeof(target));
        };
        assign(loaded.open, load("BCryptOpenAlgorithmProvider"));
        assign(loaded.get_property, load("BCryptGetProperty"));
        assign(loaded.create_hash, load("BCryptCreateHash"));
        assign(loaded.hash_data, load("BCryptHashData"));
        assign(loaded.finish_hash, load("BCryptFinishHash"));
        assign(loaded.destroy_hash, load("BCryptDestroyHash"));
        assign(loaded.close, load("BCryptCloseAlgorithmProvider"));
        return loaded;
    }();
    return api;
}

bool bcrypt_sha256_hex(std::span<const std::uint8_t> data,
                       std::string& out) {
    const bool debug = std::getenv("ECXX_SHA_DEBUG") != nullptr;
    const auto reject = [&debug](const char* reason) {
        if (debug) {
            std::fprintf(stderr, "sha-debug: bcrypt unavailable: %s\n",
                         reason);
        }
        return false;
    };
    const BcryptApi& api = bcrypt_api();
    if (!api.ok()) return reject("api load");
    void* algorithm = nullptr;
    LONG status = api.open(&algorithm, L"SHA256", nullptr, 0);
    if (status < 0) {
        if (debug) {
            std::fprintf(stderr, "sha-debug: open status=0x%08lX\n",
                         static_cast<unsigned long>(status));
        }
        return false;
    }
    bool ok = false;
    void* hash = nullptr;
    std::vector<unsigned char> object;
    std::array<unsigned char, 32> digest{};
    unsigned long object_length = 0;
    unsigned long result_length = 0;
    unsigned long hash_length = 0;
    status = api.get_property(algorithm, L"ObjectLength",
                              reinterpret_cast<unsigned char*>(&object_length),
                              sizeof(object_length), &result_length, 0);
    if (status < 0 || object_length == 0) {
        if (debug) {
            std::fprintf(stderr,
                         "sha-debug: ObjectLength status=0x%08lX len=%lu\n",
                         static_cast<unsigned long>(status), object_length);
        }
    } else {
        status = api.get_property(algorithm, L"HashDigestLength",
                                  reinterpret_cast<unsigned char*>(&hash_length),
                                  sizeof(hash_length), &result_length, 0);
        if (status < 0 || hash_length != digest.size()) {
            if (debug) {
                std::fprintf(
                    stderr, "sha-debug: HashLength status=0x%08lX len=%lu\n",
                    static_cast<unsigned long>(status), hash_length);
            }
        } else {
            object.resize(object_length);
            status = api.create_hash(algorithm, &hash, object.data(),
                                     object_length, nullptr, 0, 0);
            if (status < 0) {
                if (debug) {
                    std::fprintf(stderr,
                                 "sha-debug: CreateHash status=0x%08lX\n",
                                 static_cast<unsigned long>(status));
                }
            } else {
                ok = true;
                std::size_t offset = 0;
                constexpr std::size_t kChunk = 1u << 20;
                while (offset < data.size()) {
                    const unsigned long chunk = static_cast<unsigned long>(
                        std::min<std::size_t>(data.size() - offset, kChunk));
                    if (api.hash_data(
                            hash,
                            const_cast<unsigned char*>(data.data() + offset),
                            chunk, 0) < 0) {
                        ok = false;
                        break;
                    }
                    offset += chunk;
                }
                if (ok && api.finish_hash(hash, digest.data(), digest.size(),
                                          0) < 0) {
                    ok = false;
                }
                api.destroy_hash(hash);
            }
        }
    }
    api.close(algorithm, 0);
    if (!ok) return false;
    static constexpr char kDigits[] = "0123456789abcdef";
    out.assign(64, '0');
    for (std::size_t i = 0; i < digest.size(); ++i) {
        out[i * 2] = kDigits[digest[i] >> 4];
        out[i * 2 + 1] = kDigits[digest[i] & 0x0F];
    }
    return true;
}

common::Result<std::string> sha256_file_hex(std::string_view path) {
    auto data = common::read_all(path);
    if (!data.ok()) return data.status();
    std::string fast;
    if (bcrypt_sha256_hex(data.value(), fast)) {
        if (std::getenv("ECXX_SHA_VERIFY") != nullptr) {
            const std::string slow = sha256_hex(data.value());
            if (slow != fast) {
                return common::Status::failure(
                    "SHA-256 快速/内置实现不一致: " + std::string(path));
            }
        }
        return fast;
    }
    return sha256_hex(data.value());
}

common::Result<std::vector<std::uint8_t>> make_dynamic_asset(
    const DynamicLibrarySpec& spec, std::span<const std::uint8_t> fne_data) {
    const std::string digest = sha256_hex(fne_data);
    if (!spec.sha256.empty() && digest != spec.sha256) {
        return common::Status::failure(
            "动态库 " + spec.short_name + " 的 SHA-256 与分类结果不一致");
    }
    std::vector<std::uint8_t> asset;
    asset.reserve(50 + spec.file_name.size() + fne_data.size());
    asset.insert(asset.end(), kDynamicAssetMagic.begin(),
                 kDynamicAssetMagic.end());
    append_u32(asset, kDynamicAssetFormat);
    append_u32(asset, static_cast<std::uint32_t>(fne_data.size()));
    for (std::size_t i = 0; i < digest.size(); i += 2) {
        auto digit = [](char ch) -> unsigned {
            if (ch >= '0' && ch <= '9') return static_cast<unsigned>(ch - '0');
            if (ch >= 'a' && ch <= 'f') {
                return static_cast<unsigned>(ch - 'a' + 10);
            }
            if (ch >= 'A' && ch <= 'F') {
                return static_cast<unsigned>(ch - 'A' + 10);
            }
            return 0;
        };
        const unsigned hi = digit(digest[i]);
        const unsigned lo = digit(digest[i + 1]);
        asset.push_back(static_cast<std::uint8_t>((hi << 4) | lo));
    }
    append_u16(asset, static_cast<std::uint16_t>(spec.file_name.size()));
    asset.insert(asset.end(), spec.file_name.begin(), spec.file_name.end());
    asset.insert(asset.end(), fne_data.begin(), fne_data.end());
    return asset;
}

common::Result<std::vector<std::uint8_t>> parse_dynamic_asset(
    std::span<const std::uint8_t> asset, const DynamicLibrarySpec& spec) {
    if (asset.size() < 50 ||
        !std::equal(kDynamicAssetMagic.begin(), kDynamicAssetMagic.end(),
                    asset.begin())) {
        return common::Status::failure("内嵌资源 magic/长度不符");
    }
    auto read_u32 = [&](std::size_t offset) -> std::uint32_t {
        return static_cast<std::uint32_t>(asset[offset]) |
               (static_cast<std::uint32_t>(asset[offset + 1]) << 8) |
               (static_cast<std::uint32_t>(asset[offset + 2]) << 16) |
               (static_cast<std::uint32_t>(asset[offset + 3]) << 24);
    };
    const std::uint32_t format = read_u32(8);
    const std::uint32_t original = read_u32(12);
    const std::uint16_t name_length =
        static_cast<std::uint16_t>(asset[48]) |
        static_cast<std::uint16_t>(asset[49] << 8);
    const std::size_t header_size = 50u + name_length;
    if (format != kDynamicAssetFormat || asset.size() < header_size) {
        return common::Status::failure("内嵌资源头部格式不符");
    }
    if (original != asset.size() - header_size) {
        return common::Status::failure("内嵌资源原始大小不符");
    }
    std::string file_name(reinterpret_cast<const char*>(asset.data() + 50),
                          name_length);
    if (file_name != spec.file_name) {
        return common::Status::failure("内嵌资源文件名不符");
    }
    const auto payload = asset.subspan(header_size);
    if (sha256_hex(payload) != spec.sha256) {
        return common::Status::failure("内嵌资源 SHA-256 不符");
    }
    return std::vector<std::uint8_t>(payload.begin(), payload.end());
}

common::Result<std::string> compile_dynamic_runtime(
    const std::vector<DynamicLibrarySpec>& libraries,
    std::string_view obj_path, const link::RuntimeStubProfile& stub,
    const DynamicStubOptions& options) {
    if (libraries.empty()) {
        return common::Status::failure("没有动态支持库，无需生成运行期桩");
    }
    if (libraries.size() > 128) {
        return common::Status::failure("动态支持库数量超过 128");
    }
    // 批 81：独立编译用独立桩（解包到 %TEMP%\<outlibdir>、每次重写）。
    // 默认（--dynamic）继续使用原预编译桩，产物字节完全不变。
    auto blob = options.independent
                    ? make_independent_descriptor_blob(
                          libraries, options.outlib_dir,
                          options.debug_build)
                    : make_dynamic_descriptor_blob(libraries);
    if (!blob.ok()) return blob.status();
    std::vector<std::uint8_t> external_stub;
    std::span<const std::uint8_t> stub_bytes;
    if (stub.object_path.empty()) {
        stub_bytes = options.independent
                         ? std::span<const std::uint8_t>(
                               detail::kDynamicRuntimeStubIndependent,
                               detail::kDynamicRuntimeStubIndependentSize)
                         : std::span<const std::uint8_t>(
                               detail::kDynamicRuntimeStub,
                               detail::kDynamicRuntimeStubSize);
    } else {
        auto loaded = common::read_all(stub.object_path);
        if (!loaded.ok()) return loaded.status();
        external_stub = loaded.take();
        stub_bytes = external_stub;
    }
    auto object =
        patch_dynamic_stub_object(stub_bytes, blob.value(), stub.section);
    if (!object.ok()) return object.status();
    if (auto status = common::write_all(obj_path, object.value());
        !status.ok()) {
        return status;
    }
    return std::string(obj_path);
}

namespace {

// 把支持库文件写入 PE 的 RT_RCDATA（资源名 = spec.resource_name）。
// wrap_asset=true：ECXXFNE1 资产头（--independent exe 运行期桩解析）；
// false：原始文件字节（批 81 C81-2 loader DLL 的 C 桩直接写出）。
common::Status embed_library_resources(
    std::string_view exe_path,
    const std::vector<DynamicLibrarySpec>& libraries, bool wrap_asset) {
    if (libraries.empty()) return {};
    auto exe_wide = common::utf8_to_wide(exe_path);
    if (!exe_wide.ok()) {
        return common::Status::failure("动态库资源: exe 路径转换失败");
    }
    HANDLE update = BeginUpdateResourceW(exe_wide.value().c_str(), FALSE);
    if (update == nullptr) {
        return common::Status::failure(
            "动态库资源: BeginUpdateResourceW 失败: " +
            system_error_text(GetLastError()));
    }
    bool failed = false;
    std::string error;
    for (const DynamicLibrarySpec& library : libraries) {
        auto fne = common::read_all(library.path);
        if (!fne.ok()) {
            failed = true;
            error = "动态库资源: 读取 " + library.path + " 失败: " +
                    fne.status().to_string();
            break;
        }
        std::vector<std::uint8_t> payload;
        if (wrap_asset) {
            auto asset = make_dynamic_asset(library, fne.value());
            if (!asset.ok()) {
                failed = true;
                error = asset.status().to_string();
                break;
            }
            payload = asset.take();
        } else {
            payload = fne.take();
        }
        auto name_wide = common::utf8_to_wide(library.resource_name);
        if (!name_wide.ok()) {
            failed = true;
            error = "动态库资源: 资源名转换失败";
            break;
        }
        if (!UpdateResourceW(update, MAKEINTRESOURCEW(10),
                             name_wide.value().c_str(),
                             MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL),
                             payload.data(),
                             static_cast<DWORD>(payload.size()))) {
            failed = true;
            error = "动态库资源: UpdateResourceW 失败: " +
                    system_error_text(GetLastError());
            break;
        }
    }
    if (!EndUpdateResourceW(update, failed ? TRUE : FALSE)) {
        return common::Status::failure(
            "动态库资源: EndUpdateResourceW 失败: " +
            system_error_text(GetLastError()));
    }
    if (failed) return common::Status::failure(error);
    return {};
}

}  // namespace

common::Status embed_dynamic_resources(
    std::string_view exe_path,
    const std::vector<DynamicLibrarySpec>& libraries) {
    return embed_library_resources(exe_path, libraries, true);
}

common::Status embed_loader_dll_resources(
    std::string_view exe_path,
    const std::vector<DynamicLibrarySpec>& libraries) {
    return embed_library_resources(exe_path, libraries, false);
}

// ---- 通用静态支持库命令符号解析（W22b） ----

namespace {

std::string trim_ascii_space(std::string_view text) {
    return common::trim_ascii_copy(text, common::TrimAscii::kSpaceTabCrLf);
}

std::uint32_t read_be32(const std::uint8_t* data) {
    return (static_cast<std::uint32_t>(data[0]) << 24) |
           (static_cast<std::uint32_t>(data[1]) << 16) |
           (static_cast<std::uint32_t>(data[2]) << 8) |
           static_cast<std::uint32_t>(data[3]);
}

// 静态库符号表的不可变索引（P1.1）。符号表可能有数千项，匹配时不能每次
// 整表拷贝/排序/逐项构造小写串；这里在库首次加载时建一次：
//   symbols     排序去重后的原始符号（诊断/返回用）
//   lower       与 symbols 同序的 ASCII 小写副本（子串层直接扫描，零分配）
//   lower_order 按 (lower, 下标) 排序的下标表（精确层二分查找）
struct StaticSymbolIndex {
    std::vector<std::string> symbols;
    std::vector<std::string> lower;
    std::vector<std::uint32_t> lower_order;
};

StaticSymbolIndex build_symbol_index(std::vector<std::string> symbols) {
    StaticSymbolIndex index;
    std::sort(symbols.begin(), symbols.end());
    symbols.erase(std::unique(symbols.begin(), symbols.end()), symbols.end());
    index.symbols = std::move(symbols);
    index.lower.reserve(index.symbols.size());
    for (const std::string& symbol : index.symbols) {
        index.lower.push_back(common::ascii_lower_copy(symbol));
    }
    index.lower_order.resize(index.lower.size());
    std::iota(index.lower_order.begin(), index.lower_order.end(), 0u);
    const std::vector<std::string>& lower = index.lower;
    std::sort(index.lower_order.begin(), index.lower_order.end(),
              [&lower](std::uint32_t left, std::uint32_t right) {
                  if (lower[left] != lower[right]) return lower[left] < lower[right];
                  return left < right;
              });
    return index;
}

struct StaticLibraryCacheEntry {
    std::string path;
    StaticSymbolIndex index;
};

std::string locate_static_library_file(std::string_view short_name) {
    link::TargetProfile profile = link::resolved_target_profile();
    // 与 CLI 的 --target-profile/ECXX_TARGET_PROFILE 保持一致。
    if (const char* env = std::getenv("ECXX_TARGET_PROFILE");
        env != nullptr && *env != '\0') {
        auto loaded = link::load_target_profile(env);
        if (loaded.ok()) {
            profile = link::resolved_target_profile(loaded.take());
        }
    }
    // 手册 §3：静态库文件名使用全小写前缀（数字开头加 `_`）。Windows
    // 文件系统大小写不敏感，`comethttp_static.lib` 可命中
    // `CometHttp_Static.lib`；同时保留短名候选以兼容非标准命名。
    std::vector<std::string> file_names;
    auto prefix = static_library_prefix(short_name);
    if (prefix.ok()) {
        file_names.push_back(prefix.value() + "_static.lib");
    }
    const std::string short_name_lower = common::ascii_lower_copy(short_name);
    const std::string fallback = short_name_lower + "_static.lib";
    if (std::find(file_names.begin(), file_names.end(), fallback) ==
        file_names.end()) {
        file_names.push_back(fallback);
    }
    for (const std::string& file_name : file_names) {
        for (const std::string& dir : profile.static_lib_dirs) {
            const std::string candidate = common::path_join(dir, file_name);
            if (common::path_exists(candidate)) return candidate;
        }
    }
    return {};
}

}  // namespace

common::Result<std::vector<std::string>> read_static_library_symbols(
    std::string_view path) {
    auto loaded = common::read_all(path);
    if (!loaded.ok()) return loaded.status();
    const std::vector<std::uint8_t>& data = loaded.value();
    static constexpr char kMagic[] = "!<arch>\n";
    if (data.size() < 8 ||
        std::memcmp(data.data(), kMagic, 8) != 0) {
        return common::Status::failure(
            "静态库不是 COFF ar 归档: " + std::string(path));
    }
    std::size_t position = 8;
    while (position + 60 <= data.size()) {
        const std::uint8_t* header = data.data() + position;
        if (header[58] != 0x60 || header[59] != 0x0A) {
            return common::Status::failure(
                "静态库成员头损坏: " + std::string(path) + " @" +
                std::to_string(position));
        }
        std::string_view raw_name(
            reinterpret_cast<const char*>(header), 16);
        const std::string name = trim_ascii_space(raw_name);
        std::string_view raw_size(
            reinterpret_cast<const char*>(header + 48), 10);
        const std::string size_text = trim_ascii_space(raw_size);
        if (size_text.empty()) {
            return common::Status::failure(
                "静态库成员长度缺失: " + std::string(path));
        }
        std::uint64_t member_size = 0;
        for (const char ch : size_text) {
            if (ch < '0' || ch > '9') {
                return common::Status::failure(
                    "静态库成员长度非法: " + std::string(path));
            }
            member_size = member_size * 10 +
                          static_cast<std::uint64_t>(ch - '0');
            if (member_size > data.size()) {
                return common::Status::failure(
                    "静态库成员长度越界: " + std::string(path));
            }
        }
        const std::size_t payload = position + 60;
        if (member_size > data.size() - payload) {
            return common::Status::failure(
                "静态库成员越界: " + std::string(path));
        }
        // 第一个链接成员 "/" 是符号表（MSVC/GNU 同形：BE 数量 + BE 偏移
        // + NUL 结尾符号名）。只解析第一个，其余成员跳过。
        if (name == "/") {
            if (member_size < 4) {
                return common::Status::failure(
                    "静态库符号表过短: " + std::string(path));
            }
            const std::uint32_t count = read_be32(data.data() + payload);
            const std::uint64_t names_offset =
                4ull + static_cast<std::uint64_t>(count) * 4ull;
            if (names_offset > member_size) {
                return common::Status::failure(
                    "静态库符号表计数越界: " + std::string(path));
            }
            std::vector<std::string> symbols;
            symbols.reserve(count);
            std::size_t cursor =
                payload + static_cast<std::size_t>(names_offset);
            const std::size_t end = payload + member_size;
            while (cursor < end) {
                const char* text =
                    reinterpret_cast<const char*>(data.data() + cursor);
                const std::size_t remaining = end - cursor;
                std::size_t length = 0;
                while (length < remaining && text[length] != '\0') ++length;
                if (length != 0) symbols.emplace_back(text, length);
                cursor += length + 1;
            }
            std::sort(symbols.begin(), symbols.end());
            symbols.erase(std::unique(symbols.begin(), symbols.end()),
                          symbols.end());
            return symbols;
        }
        position = payload + static_cast<std::size_t>(member_size);
        if ((member_size & 1u) != 0) {
            if (position >= data.size()) break;
            ++position;  // ar 成员 2 字节对齐
        }
    }
    return common::Status::failure(
        "静态库不含 ar 符号表: " + std::string(path));
}

common::Result<std::string> match_static_symbol_index(
    const StaticSymbolIndex& index, std::string_view short_name,
    std::string_view eg_name) {
    if (short_name.empty()) {
        return common::Status::failure("命令缺少支持库短名，无法解析静态符号");
    }
    if (eg_name.empty()) {
        return common::Status::failure(
            "命令缺少 egName，无法解析静态入口符号（支持库 " +
            std::string(short_name) + "）");
    }
    // 手册 §3：命令符号 = `<前缀>_<函数名>`，前缀为全小写文件名
    // （数字开头加 `_`）。非 ASCII 文件名取不到前缀时退回小写短名。
    auto prefix = static_library_prefix(short_name);
    const std::string short_lower = prefix.ok()
                                        ? prefix.value()
                                        : common::ascii_lower_copy(short_name);
    const std::string eg_lower = common::ascii_lower_copy(eg_name);
    const std::vector<std::string>& symbols = index.symbols;
    const std::vector<std::string>& lower = index.lower;
    std::vector<std::uint32_t> hits;

    // lower_order 按 (lower, 下标) 排序；精确命名用二分查找，避免逐符号
    // 构造小写串。命中下标再排序去重，保持“按符号顺序”的诊断文本。
    const auto equal_range = [&index, &lower](const std::string& key) {
        const auto begin = std::lower_bound(
            index.lower_order.begin(), index.lower_order.end(), key,
            [&lower](std::uint32_t slot, const std::string& needle) {
                return lower[slot] < needle;
            });
        auto end = begin;
        while (end != index.lower_order.end() && lower[*end] == key) ++end;
        return std::make_pair(begin, end);
    };

    // 第 1 层：厂商最常见的精确命名。
    const std::string exact_candidates[] = {
        "_" + short_lower + "_fn" + eg_lower,
        "_" + short_lower + "_fn_" + eg_lower,
        "_" + short_lower + "_" + eg_lower,
        "_" + eg_lower,
    };
    for (const std::string& candidate : exact_candidates) {
        const auto range = equal_range(candidate);
        for (auto it = range.first; it != range.second; ++it) {
            hits.push_back(*it);
        }
    }
    std::sort(hits.begin(), hits.end());
    hits.erase(std::unique(hits.begin(), hits.end()), hits.end());
    if (hits.size() == 1) return symbols[hits.front()];
    if (hits.size() > 1) {
        std::string message = "静态命令符号歧义（精确命名命中 " +
                              std::to_string(hits.size()) + " 个：";
        constexpr std::size_t kShown = 5;
        for (std::size_t i = 0; i < hits.size() && i < kShown; ++i) {
            if (i != 0) message += ", ";
            message += symbols[hits[i]];
        }
        if (hits.size() > kShown) message += ", ...";
        message += "）";
        return common::Status::failure(message);
    }

    // 第 2..5 层：包装器命名。按“库短名 + egName”逐步放宽，唯一才接受。
    // 小写副本已预建，逐符号扫描零分配。
    const std::string needles[] = {
        "_" + short_lower + "_" + eg_lower + "_",
        "_" + eg_lower + "_",
        "_fn" + eg_lower,
        "_" + short_lower + "_" + eg_lower,
        "_" + eg_lower,
    };
    for (const std::string& needle : needles) {
        hits.clear();
        for (std::size_t i = 0; i < lower.size(); ++i) {
            if (lower[i].find(needle) != std::string::npos) {
                hits.push_back(static_cast<std::uint32_t>(i));
            }
        }
        if (hits.size() == 1) return symbols[hits.front()];
        if (hits.size() > 1) {
            return common::Status::failure(
                "静态命令符号歧义（模式 \"" + needle + "\" 命中 " +
                std::to_string(hits.size()) + " 个：" +
                symbols[hits.front()] + " ...）");
        }
    }
    return common::Status::failure(
        "静态库中未找到命令 egName \"" + std::string(eg_name) +
        "\" 的入口符号（支持库 " + std::string(short_name) + "）");
}

common::Result<std::string> match_static_command_symbol(
    const std::vector<std::string>& symbols_in, std::string_view short_name,
    std::string_view eg_name) {
    // 自测/诊断入口可能传入任意（未排序）符号表：按旧契约在此建一次索引。
    // 正式编译路径走 resolve_static_command_symbol 的会话级索引。
    const StaticSymbolIndex index = build_symbol_index(symbols_in);
    return match_static_symbol_index(index, short_name, eg_name);
}

// P1.1 结果缓存：按 (短名, preferred/egName, 命令标签) 缓存解析结果。
// 同一条命令在类型推断/发射/跨方法中会重复解析（client 实测数百次），
// 命中后只需一次哈希查找。条目只在库加载成功后才写入；定位/读库失败
// 不缓存，避免环境变化（ECXX_STATIC_LIB_DIR）影响同进程后续调用。
struct StaticResolutionEntry {
    bool ok = false;
    StaticCommandSymbol symbol;
    common::Status failure;
};

struct StaticLibraryCache {
    std::mutex mutex;
    std::unordered_map<std::string,
                       std::shared_ptr<const StaticLibraryCacheEntry>>
        libraries;
    std::unordered_map<std::string, StaticResolutionEntry> results;
};

common::Result<StaticCommandSymbol> resolve_static_command_symbol(
    std::string_view short_name, std::string_view eg_name,
    std::string_view command_label,
    std::string_view preferred_function_name) {
    static StaticLibraryCache cache;
    const std::string short_lower = common::ascii_lower_copy(short_name);
    // 键区分 preferred（通知 14 权威名）与 egName 推导；命令标签参与键，
    // 保持失败诊断中的命令名与调用点一致。
    std::string result_key;
    result_key.reserve(short_lower.size() +
                       (preferred_function_name.empty()
                            ? eg_name.size()
                            : preferred_function_name.size()) +
                       command_label.size() + 4);
    result_key += short_lower;
    result_key.push_back('\x1f');
    result_key.push_back(preferred_function_name.empty() ? 'E' : 'P');
    result_key += common::ascii_lower_copy(preferred_function_name.empty()
                                       ? eg_name
                                       : preferred_function_name);
    result_key.push_back('\x1f');
    result_key += command_label;
    {
        std::lock_guard<std::mutex> lock(cache.mutex);
        if (const auto found = cache.results.find(result_key);
            found != cache.results.end()) {
            if (found->second.ok) return found->second.symbol;
            return found->second.failure;
        }
    }

    std::shared_ptr<const StaticLibraryCacheEntry> entry;
    {
        std::lock_guard<std::mutex> lock(cache.mutex);
        if (const auto found = cache.libraries.find(short_lower);
            found != cache.libraries.end()) {
            entry = found->second;
        }
    }
    if (!entry) {
        const std::string path = locate_static_library_file(short_name);
        if (path.empty()) {
            return common::Status::failure(
                "静态支持库 \"" + std::string(short_name) + "\" 缺少 " +
                std::string(short_name) +
                "_static.lib（搜索 ECXX_STATIC_LIB_DIR 与 TargetProfile."
                "static_lib_dirs）");
        }
        auto symbols = read_static_library_symbols(path);
        if (!symbols.ok()) return symbols.status();
        auto built = std::make_shared<StaticLibraryCacheEntry>();
        built->path = path;
        built->index = build_symbol_index(symbols.take());
        std::lock_guard<std::mutex> lock(cache.mutex);
        const auto inserted =
            cache.libraries.emplace(short_lower, std::move(built));
        entry = inserted.first->second;
    }

    auto remember = [&result_key](bool ok, const StaticCommandSymbol& symbol,
                        const common::Status& failure)
        -> common::Result<StaticCommandSymbol> {
        {
            std::lock_guard<std::mutex> lock(cache.mutex);
            StaticResolutionEntry cached;
            cached.ok = ok;
            cached.symbol = symbol;
            cached.failure = failure;
            cache.results.emplace(result_key, std::move(cached));
        }
        if (ok) return symbol;
        return failure;
    };

    // 计算阶段在锁外进行；未命中库路径/读库失败不写结果缓存。
    if (!preferred_function_name.empty()) {
        // 官方手册 §2/§3：notify 14 应答的名称是唯一权威名称；
        // COFF cdecl 符号 = 前导 `_` + 名称（MSVC C 命名）。
        const std::string wanted =
            "_" + common::ascii_lower_copy(preferred_function_name);
        const std::string bare = common::ascii_lower_copy(preferred_function_name);
        const std::vector<std::string>& symbols = entry->index.symbols;
        const std::vector<std::string>& lower = entry->index.lower;
        const auto first_slot = [&entry, &lower](
                                    const std::string& key,
                                    std::size_t& slot) -> bool {
            const auto found = std::lower_bound(
                entry->index.lower_order.begin(),
                entry->index.lower_order.end(), key,
                [&lower](std::uint32_t candidate, const std::string& needle) {
                    return lower[candidate] < needle;
                });
            if (found == entry->index.lower_order.end() ||
                lower[*found] != key) {
                return false;
            }
            slot = *found;
            return true;
        };
        std::size_t wanted_slot = 0;
        std::size_t bare_slot = 0;
        const bool has_wanted = first_slot(wanted, wanted_slot);
        const bool has_bare = first_slot(bare, bare_slot);
        // 旧实现按符号顺序取第一个匹配；lower_order 内同小写按原下标排序，
        // 两个候选都命中时取较小的原下标，保持顺序语义。
        std::string found;
        if (has_wanted && (!has_bare || wanted_slot <= bare_slot)) {
            found = symbols[wanted_slot];
        } else if (has_bare) {
            found = symbols[bare_slot];
        }
        if (found.empty()) {
            return remember(
                false, {},
                common::Status::failure(
                    "静态库 \"" + entry->path + "\" 未导出动态库 "
                    "NL_GET_CMD_FUNC_NAMES(14) 返回的命令函数 \"" +
                    std::string(preferred_function_name) +
                    "\"（期望符号 \"" + "_" +
                    std::string(preferred_function_name) + "\"）" +
                    (command_label.empty()
                         ? std::string()
                         : "，命令 \"" + std::string(command_label) + "\"") +
                    "；静态编译规则要求动态库答复通知 14 且静态库导出同名"
                    "符号"));
        }
        StaticCommandSymbol result;
        result.symbol = std::move(found);
        result.library_path = entry->path;
        return remember(true, result, common::Status{});
    }

    auto matched = match_static_symbol_index(entry->index, short_name, eg_name);
    if (!matched.ok()) {
        return remember(
            false, {},
            common::Status::failure(
                "静态库 \"" + entry->path + "\": " +
                matched.status().to_string() +
                (command_label.empty()
                     ? std::string()
                     : "（命令 \"" + std::string(command_label) + "\"）") +
                "；无法生成静态调用，请改用支持动态加载的编译方式或更新该"
                "静态库"));
    }
    StaticCommandSymbol result;
    result.symbol = matched.take();
    result.library_path = entry->path;
    return remember(true, std::move(result), common::Status{});
}

bool has_dynamic_resource(std::string_view exe_path,
                          std::string_view resource_name) {
    auto exe_wide = common::utf8_to_wide(exe_path);
    auto name_wide = common::utf8_to_wide(resource_name);
    if (!exe_wide.ok() || !name_wide.ok()) return false;
    HMODULE module = LoadLibraryExW(exe_wide.value().c_str(), nullptr,
                                    LOAD_LIBRARY_AS_DATAFILE);
    if (module == nullptr) return false;
    HRSRC resource = FindResourceW(module, name_wide.value().c_str(),
                                   MAKEINTRESOURCEW(10));
    const bool found = resource != nullptr;
    FreeLibrary(module);
    return found;
}

}  // namespace ecxx::codegen
