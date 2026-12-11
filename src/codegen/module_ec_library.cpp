#include "codegen/module_ec_library.h"

#include "common/text_util.h"
#include "libmeta/reader.h"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <optional>
#include <utility>

namespace ecxx::codegen {
namespace {

common::Status fail(std::string message) {
    return common::Status::failure(std::move(message));
}

// `.e` 库表版本字段是十进制文本；空/非数字按“不校验”(-1) 处理，与
// libmeta::LoadOptions 的约定一致。
std::int32_t parse_version_field(std::string_view text) {
    if (text.empty()) return -1;
    std::int32_t value = 0;
    const char* first = text.data();
    const char* last = text.data() + text.size();
    const auto parsed = std::from_chars(first, last, value);
    if (parsed.ec != std::errc() || parsed.ptr != last) return -1;
    return value;
}

// 在 space 前缀里找身份：GUID 优先、短名兜底（均按规范化口径）。
std::optional<std::size_t> find_source(
    const std::vector<ModuleEcLibrarySource>& space, std::string_view short_name,
    std::string_view guid) {
    const std::string wanted_guid = common::normalize_guid(guid, /*strip_tab=*/false);
    if (!wanted_guid.empty()) {
        for (std::size_t i = 0; i < space.size(); ++i) {
            if (!space[i].guid.empty() &&
                common::normalize_guid(space[i].guid, /*strip_tab=*/false) == wanted_guid) {
                return i;
            }
        }
    }
    if (!short_name.empty()) {
        const std::string wanted = common::ascii_lower_copy(short_name);
        for (std::size_t i = 0; i < space.size(); ++i) {
            if (common::ascii_lower_copy(space[i].short_name) == wanted) return i;
        }
    }
    return std::nullopt;
}

// 在最终表 F 中按身份定位（GUID 优先、短名兜底，口径同 find_source）。
std::optional<std::size_t> find_final(
    const std::vector<ModuleEcFinalRow>& rows, std::string_view short_name,
    std::string_view guid) {
    const std::string wanted_guid = common::normalize_guid(guid, /*strip_tab=*/false);
    if (!wanted_guid.empty()) {
        for (std::size_t i = 0; i < rows.size(); ++i) {
            if (!rows[i].guid.empty() &&
                common::normalize_guid(rows[i].guid, /*strip_tab=*/false) == wanted_guid) {
                return i;
            }
        }
    }
    if (!short_name.empty()) {
        const std::string wanted = common::ascii_lower_copy(short_name);
        for (std::size_t i = 0; i < rows.size(); ++i) {
            if (common::ascii_lower_copy(rows[i].short_name) == wanted) return i;
        }
    }
    return std::nullopt;
}

bool zero_limits(const SupportLibraryLimits& limits) {
    return limits.command == 0 && limits.object == 0 && limits.constant == 0;
}

void max_limits(SupportLibraryLimits& target,
                const SupportLibraryLimits& source) {
    target.command = std::max(target.command, source.command);
    target.object = std::max(target.object, source.object);
    target.constant = std::max(target.constant, source.constant);
}

}  // namespace

std::vector<ModuleEcLibrarySource> build_module_ec_library_space(
    std::span<const model::SupportLib> declared,
    std::span<const std::vector<model::SupportLib>> module_tables) {
    std::vector<ModuleEcLibrarySource> space;
    std::size_t estimate = declared.size();
    for (const std::vector<model::SupportLib>& table : module_tables) {
        estimate += table.size();
    }
    space.reserve(estimate);
    // 声明行：保持原顺序与重复项，绝不删行/去重（下标必须与源一致）。
    for (const model::SupportLib& library : declared) {
        ModuleEcLibrarySource source;
        source.short_name = library.short_name;
        source.guid = library.guid;
        source.major = library.major;
        source.minor = library.minor;
        source.declared = true;
        space.push_back(std::move(source));
    }
    // 依赖独占行：按模块（0x0C）顺序、每个 `.ec` 库表顺序追加；身份已
    // 存在（GUID 或短名命中）则复用，不再新增。
    for (const std::vector<model::SupportLib>& table : module_tables) {
        for (const model::SupportLib& library : table) {
            if (library.short_name.empty()) continue;  // 无短名无法刷新元数据
            if (find_source(space, library.short_name, library.guid)) continue;
            ModuleEcLibrarySource source;
            source.short_name = library.short_name;
            source.guid = library.guid;
            source.major = library.major;
            source.minor = library.minor;
            source.declared = false;
            space.push_back(std::move(source));
        }
    }
    return space;
}

std::size_t module_ec_zero_tail(std::span<const SupportLibraryLimits> limits) {
    std::size_t count = 0;
    while (count < limits.size()) {
        const SupportLibraryLimits& row = limits[limits.size() - 1 - count];
        if (row.command != 0 || row.object != 0 || row.constant != 0) break;
        ++count;
    }
    return count;
}

ModuleEcTrimPlan plan_module_ec_trailing_trim(
    std::span<const SupportLibraryLimits> limits, bool has_windows) {
    ModuleEcTrimPlan plan;
    plan.keep = limits.size();
    plan.zero_tail = module_ec_zero_tail(limits);
    if (plan.zero_tail == 0) return plan;
    if (has_windows) {
        // 0x400 组件类型可能引用库行；当前扫描器未覆盖，禁止删行。
        plan.blocked_by_windows = true;
        return plan;
    }
    plan.keep = limits.size() - plan.zero_tail;
    plan.removed = true;
    return plan;
}

common::Result<std::vector<ModuleEcLibraryRow>> refresh_module_ec_libraries(
    const model::ProgramSegment& model,
    std::span<const SupportLibraryLimits> limits,
    std::string_view project_dir) {
    std::vector<ModuleEcLibrarySource> space;
    space.reserve(model.support_libs.size());
    for (const model::SupportLib& library : model.support_libs) {
        ModuleEcLibrarySource source;
        source.short_name = library.short_name;
        source.guid = library.guid;
        source.major = library.major;
        source.minor = library.minor;
        source.declared = true;
        space.push_back(std::move(source));
    }
    return refresh_module_ec_libraries(
        std::span<const ModuleEcLibrarySource>(space), limits, project_dir);
}

common::Result<std::vector<ModuleEcLibraryRow>> refresh_module_ec_libraries(
    std::span<const ModuleEcLibrarySource> space,
    std::span<const SupportLibraryLimits> limits,
    std::string_view project_dir) {
    std::vector<ModuleEcLibraryRow> rows;
    rows.reserve(space.size());
    for (std::size_t i = 0; i < space.size(); ++i) {
        const ModuleEcLibrarySource& source = space[i];
        ModuleEcLibraryRow row;
        row.short_name = source.short_name;
        if (i < limits.size()) row.limits = limits[i];
        if (row.short_name.empty()) {
            return fail("error[EC_LIB_IDENTITY]: 支持库第 " +
                        std::to_string(i) +
                        " 行短名为空，无法读取本机元数据");
        }
        libmeta::LoadOptions options;
        options.project_dir = std::string(project_dir);
        options.expected_guid = source.guid;
        if (source.declared) {
            // S1：声明行保留“声明版本高于安装”拒绝；依赖独占行的版本串
            // 来自依赖 `.ec` 编译时环境，不用于拒绝本机安装。
            options.expected_major = parse_version_field(source.major);
            options.expected_minor = parse_version_field(source.minor);
        }
        auto loaded = libmeta::load_library(row.short_name, options);
        if (!loaded.ok()) {
            return fail("error[EC_LIB_MISMATCH]: 支持库 " + row.short_name +
                        " 元数据加载失败: " + loaded.status().to_string());
        }
        const libmeta::LibraryInfo& info = *loaded.value();
        row.guid = info.guid;
        row.major = std::to_string(info.major_version);
        row.minor = std::to_string(info.minor_version);
        row.display_name = info.name;
        rows.push_back(std::move(row));
    }
    return rows;
}

common::Result<ModuleEcFinalPlan> plan_module_ec_final(
    std::span<const ModuleEcLibrarySource> space,
    std::span<const SupportLibraryLimits> own_limits,
    std::span<const std::vector<model::SupportLib>> module_tables) {
    ModuleEcFinalPlan plan;
    plan.map.assign(space.size(), -1);
    plan.rows.reserve(space.size());

    // 1) 声明行：own 全 0 删除；其余保持源顺序进入 F。
    for (std::size_t i = 0; i < space.size(); ++i) {
        if (!space[i].declared) continue;
        const SupportLibraryLimits own =
            i < own_limits.size() ? own_limits[i] : SupportLibraryLimits{};
        if (space[i].short_name.empty()) {
            return fail("error[EC_LIB_IDENTITY]: 支持库第 " +
                        std::to_string(i) +
                        " 行短名为空，无法确定模块库身份");
        }
        if (zero_limits(own)) {
            ++plan.removed;  // map 保持 -1（若后续模块行同身份会在下面修正）
            continue;
        }
        ModuleEcFinalRow row;
        row.short_name = space[i].short_name;
        row.guid = space[i].guid;
        row.major = space[i].major;
        row.minor = space[i].minor;
        row.declared = true;
        row.limits = own;
        plan.map[i] = static_cast<std::int32_t>(plan.rows.size());
        plan.rows.push_back(std::move(row));
    }

    // 2) 模块行：0x0C 正序、每表库表正序。身份命中存活行即逐字段 max；
    //    命中被删声明行不复活声明行，按模块行追加到末尾。
    for (const std::vector<model::SupportLib>& table : module_tables) {
        for (const model::SupportLib& library : table) {
            if (library.short_name.empty()) {
                return fail(
                    "error[EC_LIB_IDENTITY]: 依赖模块支持库短名为空，无法"
                    "确定模块库身份");
            }
            const SupportLibraryLimits limits{library.command_count_limit,
                                              library.object_ref_limit,
                                              library.constant_ref_limit};
            if (const std::optional<std::size_t> found = find_final(
                    plan.rows, library.short_name, library.guid)) {
                max_limits(plan.rows[*found].limits, limits);
                continue;
            }
            ModuleEcFinalRow row;
            row.short_name = library.short_name;
            row.guid = library.guid;
            row.major = library.major;
            row.minor = library.minor;
            row.declared = false;
            row.limits = limits;
            plan.rows.push_back(std::move(row));
        }
    }

    // 3) U → F：按身份反查（被删声明行若同身份模块行存在也映射过去）。
    for (std::size_t i = 0; i < space.size(); ++i) {
        if (plan.map[i] >= 0) continue;
        if (const std::optional<std::size_t> found = find_final(
                plan.rows, space[i].short_name, space[i].guid)) {
            plan.map[i] = static_cast<std::int32_t>(*found);
        }
    }
    return plan;
}

}  // namespace ecxx::codegen
