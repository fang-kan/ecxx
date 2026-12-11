#include "text/project_meta.h"

#include "common/encoding.h"
#include "model/module_segment.h"
#include "model/program_segment.h"
#include "model/resource_segment.h"
#include "text/symbol_names.h"

#include <cstdint>
#include <string_view>
#include <utility>

namespace ecxx::text {
namespace {

constexpr std::uint32_t kSystemSegmentTag = 0x02007319u;
constexpr std::uint32_t kUserSegmentTag = 0x01007319u;
constexpr std::uint32_t kModuleSegmentTag = 0x0C007319u;

std::uint16_t load_u16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}

std::uint32_t load_u32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

std::string decode_gbk_lossy(std::span<const std::uint8_t> bytes) {
    if (bytes.empty()) return {};
    const std::string_view view(reinterpret_cast<const char*>(bytes.data()),
                                bytes.size());
    auto converted = common::gbk_to_utf8(view);
    if (converted.ok()) return converted.take();
    return std::string(view);
}

// 用户段：连续三个 [u32 长度][GBK 字节]：名称、描述、作者。
void read_user_strings(std::span<const std::uint8_t> data, ProjectMeta& meta) {
    std::string* targets[3] = {&meta.name, &meta.description, &meta.author};
    std::size_t pos = 0;
    for (std::string* target : targets) {
        if (pos + 4 > data.size()) return;
        const std::uint32_t length = load_u32(data.data() + pos);
        pos += 4;
        if (length > data.size() - pos) return;
        *target = decode_gbk_lossy(data.subspan(pos, length));
        pos += length;
    }
}

}  // namespace

std::span<const std::uint8_t> find_segment_data(
    const container::Container& container, std::uint32_t type_tag) {
    for (std::size_t i = 0; i < container.segment_count(); ++i) {
        if (container.segments()[i].type_tag == type_tag) {
            return container.data(i);
        }
    }
    return {};
}

ProjectMeta read_project_meta(const container::Container& container) {
    ProjectMeta meta;
    const auto& file = container.file_data();
    if (file.size() >= 136) {
        meta.program_type = static_cast<int>(load_u32(file.data() + 132));
    }

    const auto system = find_segment_data(container, kSystemSegmentTag);
    if (system.size() >= 16) {
        meta.version_major = load_u16(system.data() + 12);
        meta.version_minor = load_u16(system.data() + 14);
    }

    const auto user = find_segment_data(container, kUserSegmentTag);
    read_user_strings(user, meta);

    const auto modules = find_segment_data(container, kModuleSegmentTag);
    if (!modules.empty()) {
        // 用 model 层解析（含 name/size/FILETIME/flags/区间）；它同时校验
        // 段结构与边界。坏记录时保留已解析部分，不阻断 e2t。
        const model::ModuleInfo info = model::parse_module_info(container);
        meta.has_module_records = info.modules.present;
        for (const model::ModuleRecord& record : info.modules.modules) {
            ModuleSpec spec;
            spec.path = record.path;
            // 0x0C 记录 +16 的 flags：bit0 = `继续公开`；其他位原样保留。
            spec.flags = record.flags;
            spec.continue_public = (record.flags & 1u) != 0;
            // 名称/stat/区间/SHA 只在 e2t --strict 时另行填充（保持既有
            // 非严格 e2t 输出 golden 不变）。
            meta.modules.push_back(std::move(spec));
        }
    }
    return meta;
}

}  // namespace ecxx::text
