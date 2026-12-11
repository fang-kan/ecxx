#include "text/symbol_names.h"

#include "common/encoding.h"

#include <cstring>

namespace ecxx::text {
namespace {

std::uint32_t load_u32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

bool read_cstr(const std::span<const std::uint8_t> data, std::size_t begin,
               std::string& out) {
    if (begin >= data.size()) return false;
    std::size_t end = begin;
    while (end < data.size() && data[end] != 0) ++end;
    out = common::gbk_to_utf8_lossy(data.subspan(begin, end - begin));
    return true;
}

bool read_lenstr(const std::span<const std::uint8_t> data, std::size_t& pos,
                 std::string& out) {
    if (pos + 4 > data.size()) return false;
    const std::uint32_t length = load_u32(data.data() + pos);
    pos += 4;
    if (length > data.size() - pos) return false;
    out = common::gbk_to_utf8_lossy(data.subspan(pos, length));
    pos += length;
    return true;
}

}  // namespace

common::Result<SymbolTable> parse_symbol_names(
    std::span<const std::uint8_t> data) {
    SymbolTable table;
    if (data.size() < 12 || load_u32(data.data()) != 0) {
        return table;  // 模块路径形态或空段。
    }
    const std::uint32_t count = load_u32(data.data() + 4);
    constexpr std::uint32_t kMaxSymbols = 4u * 1024u * 1024u;
    if (count == 0 || count > kMaxSymbols) return table;
    const std::uint64_t header =
        12ull + 12ull * static_cast<std::uint64_t>(count);
    if (header > data.size()) return table;

    const std::size_t tags_offset = 12;
    const std::size_t name_offset_array = tags_offset + 8ull * count;
    const std::size_t names_base = static_cast<std::size_t>(header);
    table.entries.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t tag = load_u32(data.data() + tags_offset + 4ull * i);
        const std::uint32_t offset =
            load_u32(data.data() + name_offset_array + 4ull * i);
        if (offset >= data.size() - names_base) continue;
        SymbolName entry;
        entry.tag = tag;
        if (!read_cstr(data, names_base + offset, entry.name)) continue;
        if (entry.name.empty()) continue;
        if (table.by_tag.emplace(tag, entry.name).second) {
            table.entries.push_back(std::move(entry));
        }
    }
    return table;
}

ModuleTable parse_module_records(std::span<const std::uint8_t> data) {
    ModuleTable table;
    if (data.size() < 24) return table;
    const std::uint32_t count = load_u32(data.data());
    constexpr std::uint32_t kMaxModules = 65536;
    if (count == 0 || count > kMaxModules) return table;

    // [u32 count] 之后每条记录先有 20B 固定头：
    //   marker(4) / ec_size(4) / FILETIME(8) / flags(4)。
    // 记录 +16 的 flags 低 bit0 = `继续公开`，保留完整 u32。
    std::size_t pos = 4;
    for (std::uint32_t i = 0; i < count; ++i) {
        ModuleRecord record;
        if (pos + 20 > data.size()) break;
        record.flags = load_u32(data.data() + pos + 16);
        pos += 20;
        if (!read_lenstr(data, pos, record.name)) break;
        if (!read_lenstr(data, pos, record.path)) break;
        if (pos + 4 > data.size()) break;
        const std::uint32_t first = load_u32(data.data() + pos);
        pos += 4;
        if (first > data.size() - pos) break;
        pos += first;
        if (pos + 4 > data.size()) break;
        const std::uint32_t second = load_u32(data.data() + pos);
        pos += 4;
        if (second > data.size() - pos) break;
        pos += second;
        if (!record.path.empty()) table.modules.push_back(std::move(record));
    }
    table.has_records = count != 0;
    return table;
}

std::vector<GroupRecord> parse_group_records(
    std::span<const std::uint8_t> data) {
    std::vector<GroupRecord> groups;
    if (data.size() < 8) return groups;
    const std::uint32_t count = load_u32(data.data());
    constexpr std::uint32_t kMaxGroups = 65536;
    if (count == 0 || count > kMaxGroups) return groups;
    std::size_t pos = 8;  // [u32 count][u32 当前分组 id]
    for (std::uint32_t i = 0; i < count; ++i) {
        if (pos + 12 > data.size()) break;
        GroupRecord group;
        group.id = load_u32(data.data() + pos);
        group.parent = load_u32(data.data() + pos + 4);
        const std::uint32_t name_length = load_u32(data.data() + pos + 8);
        pos += 12;
        if (name_length > data.size() - pos) break;
        group.name = common::gbk_to_utf8_lossy(data.subspan(pos, name_length));
        pos += name_length;
        if (pos + 4 > data.size()) break;
        const std::uint32_t tags_bytes = load_u32(data.data() + pos);
        pos += 4;
        if (tags_bytes > data.size() - pos) break;
        const std::uint32_t tag_count = tags_bytes / 4;
        group.tags.reserve(tag_count);
        for (std::uint32_t t = 0; t < tag_count; ++t) {
            group.tags.push_back(load_u32(data.data() + pos + 4ull * t));
        }
        pos += tags_bytes;
        if (pos + 4 <= data.size()) pos += 4;
        if (!group.name.empty()) groups.push_back(std::move(group));
    }
    return groups;
}

std::vector<std::uint32_t> parse_public_tags(
    std::span<const std::uint8_t> data) {
    std::vector<std::uint32_t> tags;
    const std::size_t count = data.size() / 8;
    tags.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        tags.push_back(load_u32(data.data() + i * 8));
    }
    return tags;
}

}  // namespace ecxx::text
