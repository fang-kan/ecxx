// ecxx — 文本工程资源清单（`资源/资源.desc.json`，schema ecxx-resources/1）
//
// 资源载荷永远留在 `资源/` 下的文件里；清单只记录“名字 → 文件/kind/type/
// size/sha256/encoding/public/remark”。读取兼容旧 map：
//   { "名字": { "备注": "...", "公开": "是|否" } }
//   { "名字": { "Comment": "...", "IsPublic": false, "Tag": "..." } }
// 旧条目没有 file/kind 时，t2e 继续走“名字 = 文件 stem”的旧约定。
//
// 文件名安全化是可逆的 UTF-8 百分号编码（只编码不安全字节，简单名字不变）：
//   `a/b` → `a%2Fb.bin`，`a_b` → `a_b.bin`，两者不再冲突、不丢载荷。
#pragma once

#include "common/result.h"
#include "common/string_hash.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ecxx::text {

inline constexpr std::string_view kResourceManifestSchema = "ecxx-resources/1";
inline constexpr std::string_view kResourceManifestRelativePath =
    "资源/资源.desc.json";

struct ResourceManifestEntry {
    std::string name;
    std::string file;      // 相对工程根、`/` 分隔；旧格式为空
    std::string kind;      // "binary" / "text"；旧格式为空
    std::string type;      // 建议 MIME（仅索引）
    std::string encoding;  // 文本资源：gbk / utf-8；二进制忽略
    std::string sha256;    // 小写 hex
    std::uint64_t size = 0;
    bool is_public = false;
    std::string remark;

    bool has_file = false;
    bool has_kind = false;
    bool has_size = false;
    bool has_public = false;
    bool has_remark = false;
};

struct ResourceManifest {
    bool present = false;
    bool structured = false;  // 新格式（schema + resources）
    std::string relative_path = std::string(kResourceManifestRelativePath);
    std::vector<ResourceManifestEntry> entries;
    std::unordered_map<std::string, std::size_t, common::TransparentStringHash,
                       common::TransparentStringEqual>
        index;

    const ResourceManifestEntry* find(std::string_view name) const;
};

// 解析清单文本（UTF-8，允许 BOM）。JSON 损坏或 schema 不识别时返回失败。
common::Result<ResourceManifest> parse_resource_manifest(
    std::string_view json, std::string_view relative_path);

// 读取 `<project_dir>/资源/资源.desc.json`；不存在时 present=false。
common::Result<ResourceManifest> load_resource_manifest(
    std::string_view project_dir);

// 可逆文件名编码：不安全字节 → `%XX`（大写）。首尾空格、末尾 `.` 也编码。
std::string encode_resource_file_component(std::string_view name);
std::string decode_resource_file_component(std::string_view encoded);

// `encode(name) + extension`；空名字回退 `资源`。
std::string resource_file_name(std::string_view name,
                               std::string_view extension);

// 魔数推断扩展名（含点）；未知返回 `.bin`。
std::string binary_extension_for(std::span<const std::uint8_t> data);
// 扩展名 → 建议 MIME；未知返回 `application/octet-stream`。
std::string binary_mime_for(std::string_view extension);

// 32B/64 位十六进制转小写（e2t 的 SHA-256 用）。
std::string lowercase_hex(std::string_view hex);

}  // namespace ecxx::text
