#include "model/module_segment.h"

#include "common/bytes.h"
#include "common/encoding.h"
#include "container/container.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace ecxx::model {
namespace {

const ModuleInfo* g_active_module_info = nullptr;

void add_issue(std::vector<SegmentIssue>& issues, const char* segment,
               std::size_t offset, std::string message) {
    issues.push_back(SegmentIssue{segment, offset, std::move(message)});
}

std::optional<std::size_t> find_segment(const container::Container& container,
                                        std::uint32_t type_tag) {
    for (std::size_t i = 0; i < container.segment_count(); ++i) {
        if (container.segments()[i].type_tag == type_tag) return i;
    }
    return std::nullopt;
}

bool take_u32(common::ByteReader& reader, const char* segment,
              std::vector<SegmentIssue>& issues, const char* what,
              std::uint32_t& out) {
    auto value = reader.read_u32();
    if (!value.ok()) {
        const std::size_t offset =
            value.status().offset().has_value()
                ? static_cast<std::size_t>(*value.status().offset())
                : reader.position();
        add_issue(issues, segment, offset,
                  std::string(what) + ": " + value.status().message());
        return false;
    }
    out = value.value();
    return true;
}

bool take_u64(common::ByteReader& reader, const char* segment,
              std::vector<SegmentIssue>& issues, const char* what,
              std::uint64_t& out) {
    auto value = reader.read_u64();
    if (!value.ok()) {
        const std::size_t offset =
            value.status().offset().has_value()
                ? static_cast<std::size_t>(*value.status().offset())
                : reader.position();
        add_issue(issues, segment, offset,
                  std::string(what) + ": " + value.status().message());
        return false;
    }
    out = value.value();
    return true;
}

// [u32 字节数][GBK 字节]；长度越界或 GBK 非法只记录诊断，不中断。
bool take_lenstr(common::ByteReader& reader, const char* segment,
                 std::vector<SegmentIssue>& issues, const char* what,
                 std::string& out) {
    std::uint32_t length = 0;
    if (!take_u32(reader, segment, issues, what, length)) return false;
    if (length > reader.remaining()) {
        add_issue(issues, segment, reader.position(),
                  std::string(what) + ": 长度 " + std::to_string(length) +
                      " 超过剩余 " + std::to_string(reader.remaining()));
        return false;
    }
    auto bytes = reader.read_bytes(length);
    if (!bytes.ok()) {
        add_issue(issues, segment, reader.position(),
                  std::string(what) + ": " + bytes.status().message());
        return false;
    }
    out = common::gbk_to_utf8_lossy(bytes.value());
    return true;
}

SymbolNameTable parse_symbol_table(std::span<const std::uint8_t> data,
                                   std::vector<SegmentIssue>& issues) {
    constexpr const char* kSegment = "0x500";
    SymbolNameTable table;
    table.present = true;
    if (data.empty()) {
        add_issue(issues, kSegment, 0, "符号名段为空");
        return table;
    }

    common::ByteReader reader(data);
    if (!take_u32(reader, kSegment, issues, "路径长度", table.path_length)) {
        return table;
    }
    if (table.path_length > reader.remaining()) {
        add_issue(issues, kSegment, reader.position(),
                  "路径长度 " + std::to_string(table.path_length) + " 超过剩余 " +
                      std::to_string(reader.remaining()));
        return table;
    }
    auto path_bytes = reader.read_bytes(table.path_length);
    if (!path_bytes.ok()) {
        add_issue(issues, kSegment, reader.position(),
                  "路径: " + path_bytes.status().message());
        return table;
    }
    table.path = common::gbk_to_utf8_lossy(path_bytes.value());

    if (!take_u32(reader, kSegment, issues, "符号数", table.declared_count) ||
        !take_u32(reader, kSegment, issues, "块长", table.block_length)) {
        return table;
    }

    constexpr std::uint32_t kMaxSymbols = 4u * 1024u * 1024u;
    if (table.declared_count > kMaxSymbols) {
        add_issue(issues, kSegment, 4 + table.path_length,
                  "符号数 " + std::to_string(table.declared_count) + " 异常");
        return table;
    }

    const std::uint64_t tag_bytes =
        12ull * static_cast<std::uint64_t>(table.declared_count);
    if (tag_bytes > reader.remaining()) {
        add_issue(issues, kSegment, reader.position(),
                  "TAG/哈希/偏移表需要 " + std::to_string(tag_bytes) +
                      "B，剩余 " + std::to_string(reader.remaining()) + "B");
        return table;
    }

    const std::size_t names_base =
        reader.position() + static_cast<std::size_t>(tag_bytes);
    std::vector<std::uint32_t> tags(table.declared_count);
    std::vector<std::uint32_t> hashes(table.declared_count);
    std::vector<std::uint32_t> offsets(table.declared_count);
    for (std::uint32_t& value : tags) {
        if (!take_u32(reader, kSegment, issues, "TAG 表", value)) return table;
    }
    for (std::uint32_t& value : hashes) {
        if (!take_u32(reader, kSegment, issues, "名哈希表", value)) return table;
    }
    for (std::uint32_t& value : offsets) {
        if (!take_u32(reader, kSegment, issues, "名字偏移表", value)) {
            return table;
        }
    }

    // 块长 = 段长 - 路径字节数 - 32（4B 路径长 + 8B N/块长 + 20B 尾部）。
    // 只作诊断：部分 IDE 样本尾部为 32B 全零，公式可能有 12B 偏差。
    if (data.size() >= static_cast<std::size_t>(table.path_length) + 32) {
        const std::size_t expected =
            data.size() - table.path_length - 32;
        if (table.block_length != expected) {
            add_issue(issues, kSegment, 4 + table.path_length + 4,
                      "块长 " + std::to_string(table.block_length) +
                          " 与公式值 " + std::to_string(expected) + " 不一致");
        }
    }

    table.entries.reserve(table.declared_count);
    const std::size_t names_area = data.size() - names_base;
    for (std::uint32_t i = 0; i < table.declared_count; ++i) {
        SymbolName entry;
        entry.tag = tags[i];
        entry.hash = hashes[i];
        entry.name_offset = offsets[i];
        if (entry.name_offset >= names_area) {
            add_issue(issues, kSegment, names_base + entry.name_offset,
                      "第 " + std::to_string(i) + " 个名字偏移越界");
            table.entries.push_back(std::move(entry));
            continue;
        }
        const std::size_t begin = names_base + entry.name_offset;
        std::size_t end = begin;
        while (end < data.size() && data[end] != 0) ++end;
        if (end == data.size()) {
            add_issue(issues, kSegment, begin,
                      "第 " + std::to_string(i) + " 个名字缺少 NUL 结尾");
        }
        entry.name = common::gbk_to_utf8_lossy(data.subspan(begin, end - begin));
        if (!entry.name.empty()) {
            table.by_tag.emplace(entry.tag, entry.name);
        }
        table.entries.push_back(std::move(entry));
    }
    return table;
}

ModuleTable parse_module_table(std::span<const std::uint8_t> data,
                               std::vector<SegmentIssue>& issues) {
    constexpr const char* kSegment = "0x0C";
    ModuleTable table;
    table.present = true;
    common::ByteReader reader(data);
    if (!take_u32(reader, kSegment, issues, "模块数", table.declared_count)) {
        return table;
    }
    constexpr std::uint32_t kMaxModules = 65536;
    if (table.declared_count > kMaxModules) {
        add_issue(issues, kSegment, 0,
                  "模块数 " + std::to_string(table.declared_count) + " 异常");
        return table;
    }

    table.modules.reserve(table.declared_count);
    for (std::uint32_t i = 0; i < table.declared_count; ++i) {
        ModuleRecord record;
        record.raw_offset = reader.position();
        if (!take_u32(reader, kSegment, issues, "模块标记", record.marker) ||
            !take_u32(reader, kSegment, issues, "模块大小", record.file_size) ||
            !take_u64(reader, kSegment, issues, "模块时间", record.file_time)) {
            break;
        }
        if (!take_u32(reader, kSegment, issues, "模块保留字段", record.flags)) {
            break;
        }
        if (!take_lenstr(reader, kSegment, issues, "模块名", record.name) ||
            !take_lenstr(reader, kSegment, issues, "模块路径", record.path)) {
            break;
        }

        std::uint32_t tag_bytes = 0;
        if (!take_u32(reader, kSegment, issues, "TAG 表字节数", tag_bytes)) {
            break;
        }
        if (tag_bytes % 4 != 0 || tag_bytes > reader.remaining()) {
            add_issue(issues, kSegment, reader.position(),
                      "TAG 表字节数 " + std::to_string(tag_bytes) + " 非法");
            break;
        }
        std::vector<std::uint32_t> tags(tag_bytes / 4);
        bool tag_ok = true;
        for (std::uint32_t& value : tags) {
            if (!take_u32(reader, kSegment, issues, "模块 TAG", value)) {
                tag_ok = false;
                break;
            }
        }
        if (!tag_ok) break;

        std::uint32_t count_bytes = 0;
        if (!take_u32(reader, kSegment, issues, "计数表字节数", count_bytes)) {
            break;
        }
        if (count_bytes % 4 != 0 || count_bytes > reader.remaining()) {
            add_issue(issues, kSegment, reader.position(),
                      "计数表字节数 " + std::to_string(count_bytes) + " 非法");
            break;
        }
        std::vector<std::uint32_t> counts(count_bytes / 4);
        bool count_ok = true;
        for (std::uint32_t& value : counts) {
            if (!take_u32(reader, kSegment, issues, "模块计数", value)) {
                count_ok = false;
                break;
            }
        }
        if (!count_ok) break;

        if (tags.size() != counts.size()) {
            add_issue(issues, kSegment, record.raw_offset,
                      "模块「" + record.name + "」TAG 数 " +
                          std::to_string(tags.size()) + " 与计数 " +
                          std::to_string(counts.size()) + " 不一致");
        }
        const std::size_t pairs = std::min(tags.size(), counts.size());
        record.spaces.reserve(pairs);
        for (std::size_t s = 0; s < pairs; ++s) {
            record.spaces.push_back(ModuleSpace{tags[s], counts[s]});
        }
        record.raw_size = reader.position() - record.raw_offset;
        table.modules.push_back(std::move(record));
    }
    return table;
}

ModuleTable2 parse_module_table2(std::span<const std::uint8_t> data,
                                 std::vector<SegmentIssue>& issues) {
    constexpr const char* kSegment = "0x0F";
    ModuleTable2 table;
    table.present = true;
    common::ByteReader reader(data);
    if (!take_u32(reader, kSegment, issues, "模块数", table.declared_count)) {
        return table;
    }
    constexpr std::uint32_t kMaxModules = 65536;
    if (table.declared_count > kMaxModules) {
        add_issue(issues, kSegment, 0,
                  "模块数 " + std::to_string(table.declared_count) + " 异常");
        return table;
    }
    if (static_cast<std::uint64_t>(table.declared_count) * 8ull >
        reader.remaining()) {
        add_issue(issues, kSegment, 4,
                  "记录区需要 " +
                      std::to_string(static_cast<std::uint64_t>(
                                         table.declared_count) *
                                     8ull) +
                      "B，剩余 " + std::to_string(reader.remaining()) + "B");
        return table;
    }
    table.modules.reserve(table.declared_count);
    for (std::uint32_t i = 0; i < table.declared_count; ++i) {
        ModuleRecord2 record;
        if (!take_u32(reader, kSegment, issues, "记录字段0", record.value0) ||
            !take_u32(reader, kSegment, issues, "记录字段1", record.value1)) {
            break;
        }
        table.modules.push_back(record);
    }
    if (!table.modules.empty() && reader.remaining() != 0) {
        add_issue(issues, kSegment, reader.position(),
                  "记录后有 " + std::to_string(reader.remaining()) + "B 未消费");
    }
    return table;
}

GroupTable parse_group_table(std::span<const std::uint8_t> data,
                             std::vector<SegmentIssue>& issues) {
    constexpr const char* kSegment = "0x0E";
    GroupTable table;
    table.present = true;
    common::ByteReader reader(data);
    if (!take_u32(reader, kSegment, issues, "组数", table.declared_count)) {
        return table;
    }
    std::uint32_t current = 0;
    if (!take_u32(reader, kSegment, issues, "当前组号", current)) return table;
    (void)current;
    constexpr std::uint32_t kMaxGroups = 65536;
    if (table.declared_count > kMaxGroups) {
        add_issue(issues, kSegment, 0,
                  "组数 " + std::to_string(table.declared_count) + " 异常");
        return table;
    }

    table.groups.reserve(table.declared_count);
    for (std::uint32_t i = 0; i < table.declared_count; ++i) {
        GroupRecord group;
        group.raw_offset = reader.position();
        if (!take_u32(reader, kSegment, issues, "组号", group.id) ||
            !take_u32(reader, kSegment, issues, "父组号", group.parent)) {
            break;
        }
        if (!take_lenstr(reader, kSegment, issues, "组名", group.name)) break;

        std::uint32_t tag_bytes = 0;
        if (!take_u32(reader, kSegment, issues, "组 TAG 字节数", tag_bytes)) {
            break;
        }
        if (tag_bytes % 4 != 0 || tag_bytes > reader.remaining()) {
            add_issue(issues, kSegment, reader.position(),
                      "组 TAG 字节数 " + std::to_string(tag_bytes) + " 非法");
            break;
        }
        group.tags.resize(tag_bytes / 4);
        bool tags_ok = true;
        for (std::uint32_t& value : group.tags) {
            if (!take_u32(reader, kSegment, issues, "组 TAG", value)) {
                tags_ok = false;
                break;
            }
        }
        if (!tags_ok) break;

        // 规范：非末组后有 u32（真实样本为 0）。末组若还有 4B 也按尾部读。
        if ((i + 1 < table.declared_count && reader.remaining() >= 4) ||
            reader.remaining() == 4) {
            if (!take_u32(reader, kSegment, issues, "组尾字段",
                          group.trailer)) {
                break;
            }
            group.has_trailer = true;
        }
        table.groups.push_back(std::move(group));
    }
    return table;
}

void parse_events(std::span<const std::uint8_t> data, ModuleInfo& info) {
    constexpr const char* kSegment = "0x0A";
    info.has_events = true;
    const std::size_t count = data.size() / 16;
    info.events.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t offset = i * 16;
        EventRecord record;
        std::memcpy(&record.window_tag, data.data() + offset, 4);
        std::memcpy(&record.target_tag, data.data() + offset + 4, 4);
        std::memcpy(&record.event_id, data.data() + offset + 8, 4);
        std::memcpy(&record.method_tag, data.data() + offset + 12, 4);
        record.raw_offset = offset;
        info.events.push_back(record);
    }
    if (data.size() % 16 != 0) {
        add_issue(info.issues, kSegment, count * 16,
                  "事件段尾部有 " + std::to_string(data.size() % 16) +
                      "B 不足 16B 记录");
    }
}

void parse_public_actions(std::span<const std::uint8_t> data,
                          ModuleInfo& info) {
    constexpr const char* kSegment = "0x0B";
    info.has_public_actions = true;
    const std::size_t count = data.size() / 8;
    info.public_actions.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t offset = i * 8;
        PublicAction record;
        std::memcpy(&record.tag, data.data() + offset, 4);
        std::memcpy(&record.action, data.data() + offset + 4, 4);
        record.raw_offset = offset;
        info.public_actions.push_back(record);
    }
    if (data.size() % 8 != 0) {
        add_issue(info.issues, kSegment, count * 8,
                  "公开动作段尾部有 " + std::to_string(data.size() % 8) +
                      "B 不足 8B 记录");
    }
}

}  // namespace

ModuleInfo parse_module_info(const container::Container& container) {
    ModuleInfo info;

    if (const auto index = find_segment(container, kSymbolSegmentTag)) {
        info.symbols = parse_symbol_table(container.data(*index), info.issues);
    }
    if (const auto index = find_segment(container, kModuleSegmentTag)) {
        info.modules = parse_module_table(container.data(*index), info.issues);
    }
    if (const auto index = find_segment(container, kModule2SegmentTag)) {
        info.modules2 = parse_module_table2(container.data(*index), info.issues);
    }
    if (const auto index = find_segment(container, kGroupSegmentTag)) {
        info.groups = parse_group_table(container.data(*index), info.issues);
    }
    if (const auto index = find_segment(container, kEventSegmentTag)) {
        parse_events(container.data(*index), info);
    }
    if (const auto index = find_segment(container, kPublicActionSegmentTag)) {
        parse_public_actions(container.data(*index), info);
    }
    return info;
}

const ModuleInfo* active_module_info() noexcept { return g_active_module_info; }

ModuleInfoScope::ModuleInfoScope(const ModuleInfo* info) noexcept
    : previous_(g_active_module_info) {
    g_active_module_info = info;
}

ModuleInfoScope::~ModuleInfoScope() { g_active_module_info = previous_; }

}  // namespace ecxx::model
