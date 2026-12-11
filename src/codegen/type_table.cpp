// ecxx — 支持库 typeinfos 类型表构建（C28-2）
#include "codegen/type_table.h"

#include "common/encoding.h"
#include "common/hex.h"

#include <algorithm>
#include <cstdio>

namespace ecxx::codegen {

namespace {

constexpr std::uint32_t kWindowTypeCount = 51;

void write_u32(std::vector<std::uint8_t>& data, std::size_t offset,
               std::uint32_t value) {
    data[offset] = static_cast<std::uint8_t>(value & 0xFF);
    data[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    data[offset + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    data[offset + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
}

std::uint32_t read_u32(const std::vector<std::uint8_t>& data,
                       std::size_t offset) {
    if (offset + 4 > data.size()) return 0;
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

void append_u32(std::vector<std::uint8_t>& data, std::uint32_t value) {
    data.push_back(static_cast<std::uint8_t>(value & 0xFF));
    data.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
    data.push_back(static_cast<std::uint8_t>((value >> 16) & 0xFF));
    data.push_back(static_cast<std::uint8_t>((value >> 24) & 0xFF));
}

// 属性项（20B）：三个指针字段清零，+0x0C = 属性 id/标志，+0x10 = 0。
// 与 window_launch 的 append_property_item 同形；flags 来自
// StaticTypeInfo::property_flags（ud_type | state<<16，ECL OBJ 实测）。
void append_property_item(std::vector<std::uint8_t>& data,
                          std::uint32_t flags) {
    data.insert(data.end(), 12, 0);
    append_u32(data, flags);
    append_u32(data, 0);
}

std::string hex_u32(std::uint32_t value) {
    return common::format_hex_u32(value, 8, "0x");
}

}  // namespace

std::uint32_t type_table_total_types(
    const std::vector<StaticLibraryInfo>& libraries) {
    std::uint32_t total = 0;
    for (const StaticLibraryInfo& library : libraries) {
        total += library.type_count;
    }
    if (total == 0) total = kWindowTypeCount;
    return total;
}

common::Result<TypeInfoTable> build_names_only_type_table(
    const std::vector<StaticLibraryInfo>& libraries, TypeInfoTable table,
    std::vector<TypeInfoRelocation>* relocations,
    std::vector<std::string>* warnings) {
    if (libraries.empty()) return table;
    const std::uint32_t total_types = type_table_total_types(libraries);
    const std::size_t expected_size =
        static_cast<std::size_t>(total_types) * kTypeInfoEntrySize;
    if (table.typeinfos.empty()) {
        table.typeinfos.assign(expected_size, 0);
    } else if (table.typeinfos.size() != expected_size) {
        return common::Status::failure(
            "typeinfos(names-only): 尺寸 " +
            std::to_string(table.typeinfos.size()) + " 与支持库类型总数 " +
            std::to_string(total_types) + "×56 不一致");
    }
    std::uint32_t base = 0;
    for (const StaticLibraryInfo& lib : libraries) {
        const std::uint32_t count =
            std::min<std::uint32_t>(
                lib.type_count,
                static_cast<std::uint32_t>(lib.types.size()));
        for (std::uint32_t local = 0; local < count; ++local) {
            const std::size_t entry =
                static_cast<std::size_t>(base + local) *
                kTypeInfoEntrySize;
            if (entry + kTypeInfoEntrySize > table.typeinfos.size()) continue;
            // 已由窗口后端/实际使用类型填过的条目保持原样。
            if (read_u32(table.typeinfos, entry + 0x00) != 0 ||
                read_u32(table.typeinfos, entry + 0x04) != 0) {
                continue;
            }
            const StaticTypeInfo& type = lib.types[local];
            if (type.name.empty() || type.eg_name.empty()) {
                if (warnings != nullptr) {
                    warnings->push_back(
                        "typeinfos(names-only): 类型下标 " +
                        std::to_string(base + local) +
                        " 缺少名字/egName，跳过");
                }
                continue;
            }
            auto name_gbk = common::utf8_to_gbk(type.name);
            if (!name_gbk.ok()) {
                return common::Status::failure(
                    "typeinfos(names-only): 类型名 GBK 编码失败: " +
                    type.name);
            }
            const std::uint32_t name_offset = static_cast<std::uint32_t>(
                table.typeinfos_extra.size());
            table.typeinfos_extra.insert(table.typeinfos_extra.end(),
                                         name_gbk.value().begin(),
                                         name_gbk.value().end());
            table.typeinfos_extra.push_back(0);
            const std::uint32_t eg_offset = static_cast<std::uint32_t>(
                table.typeinfos_extra.size());
            table.typeinfos_extra.insert(table.typeinfos_extra.end(),
                                         type.eg_name.begin(),
                                         type.eg_name.end());
            table.typeinfos_extra.push_back(0);
            write_u32(table.typeinfos, entry + 0x00, name_offset);
            write_u32(table.typeinfos, entry + 0x04, eg_offset);
            write_u32(table.typeinfos, entry + 0x14, type.state);
            if (relocations != nullptr) {
                TypeInfoRelocation relocation;
                relocation.index = base + local;
                relocations->push_back(relocation);
            }
        }
        base += lib.type_count;
    }
    return table;
}

common::Result<TypeInfoTable> build_used_type_table(
    const std::vector<StaticLibraryInfo>& libraries,
    std::span<const std::uint32_t> used_type_codes, TypeInfoTable table,
    std::vector<TypeInfoRelocation>* relocations,
    std::vector<std::string>* warnings) {
    std::vector<StaticLibraryInfo> krnln_fallback;
    const std::vector<StaticLibraryInfo>* libs = &libraries;
    if (libraries.empty()) {
        krnln_fallback.push_back(default_krnln_library());
        libs = &krnln_fallback;
    }
    const std::size_t library_count = libs->size();
    std::vector<std::uint32_t> base(library_count, 0);
    std::uint32_t total_types = 0;
    for (std::size_t i = 0; i < library_count; ++i) {
        base[i] = total_types;
        total_types += (*libs)[i].type_count;
    }
    // 与 templates.cpp 口径一致：Σ type_count；全空回退 51。
    if (total_types == 0) total_types = kWindowTypeCount;

    struct ResolvedType {
        std::uint32_t lib_index = 0;
        std::uint32_t local_index = 0;
        std::uint32_t global_index = 0;
    };
    const auto resolve = [&](std::uint32_t type_code,
                             ResolvedType& resolved) -> bool {
        type_code &= ~0x20000000u;  // 数组标志
        if (type_code == 0) return false;
        const std::uint32_t high = (type_code >> 16) & 0xFFFFu;
        const std::uint32_t low = type_code & 0xFFFFu;
        if (low == 0) return false;
        const std::uint32_t lib_index = high <= 1 ? 0 : high - 1;
        if (lib_index >= library_count) return false;
        const StaticLibraryInfo& lib = (*libs)[lib_index];
        const std::uint32_t local_index = low - 1;
        if (local_index >= lib.type_count ||
            local_index >= lib.types.size()) {
            return false;
        }
        resolved.lib_index = lib_index;
        resolved.local_index = local_index;
        resolved.global_index = base[lib_index] + local_index;
        return resolved.global_index < total_types;
    };

    // 先解析并按全局下标升序（与 ECL typeinfos_extra 顺序一致），再分配。
    std::vector<ResolvedType> used;
    used.reserve(used_type_codes.size());
    for (const std::uint32_t code : used_type_codes) {
        ResolvedType resolved;
        if (!resolve(code, resolved)) {
            if (warnings != nullptr && code != 0 &&
                (code & ~0x20000000u) != 0) {
                const std::uint32_t high = (code >> 16) & 0xFFFFu;
                // 内建类型（0x8000xxxx）与用户结构/类（0x41/0x49）本来
                // 就不在支持库类型表里，不告警。
                if (high < 0x8000u && (high >> 8) != 0x41u &&
                    (high >> 8) != 0x49u) {
                    warnings->push_back(
                        "typeinfos: 类型 " + hex_u32(code) +
                        " 未在支持库元数据中找到，跳过");
                }
            }
            continue;
        }
        used.push_back(resolved);
    }
    std::sort(used.begin(), used.end(),
              [](const ResolvedType& a, const ResolvedType& b) {
                  return a.global_index < b.global_index;
              });
    used.erase(std::unique(used.begin(), used.end(),
                           [](const ResolvedType& a, const ResolvedType& b) {
                               return a.global_index == b.global_index;
                           }),
               used.end());

    const std::size_t expected_size =
        static_cast<std::size_t>(total_types) * kTypeInfoEntrySize;
    if (used.empty() && table.typeinfos.empty()) {
        return table;  // 无窗口、无库类型：保持 templates 的全 0 兜底
    }
    if (table.typeinfos.empty()) {
        table.typeinfos.assign(expected_size, 0);
    } else if (table.typeinfos.size() != expected_size) {
        return common::Status::failure(
            "typeinfos: 尺寸 " + std::to_string(table.typeinfos.size()) +
            " 与支持库类型总数 " + std::to_string(total_types) +
            "×56 不一致");
    }

    for (const ResolvedType& resolved : used) {
        const std::size_t entry =
            static_cast<std::size_t>(resolved.global_index) *
            kTypeInfoEntrySize;
        if (entry + kTypeInfoEntrySize > table.typeinfos.size()) continue;
        // 窗口/控件/菜单条目已由窗口后端填好，不覆盖。
        if (read_u32(table.typeinfos, entry + 0x00) != 0 ||
            read_u32(table.typeinfos, entry + 0x04) != 0) {
            continue;
        }
        const StaticLibraryInfo& lib = (*libs)[resolved.lib_index];
        const StaticTypeInfo& type = lib.types[resolved.local_index];
        if (type.name.empty() || type.eg_name.empty()) {
            if (warnings != nullptr) {
                warnings->push_back("typeinfos: 类型下标 " +
                                    std::to_string(resolved.global_index) +
                                    " 缺少名字/egName，跳过");
            }
            continue;
        }
        auto name_gbk = common::utf8_to_gbk(type.name);
        if (!name_gbk.ok()) {
            return common::Status::failure(
                "typeinfos: 类型名 GBK 编码失败: " + type.name);
        }
        const std::uint32_t name_offset =
            static_cast<std::uint32_t>(table.typeinfos_extra.size());
        table.typeinfos_extra.insert(table.typeinfos_extra.end(),
                                     name_gbk.value().begin(),
                                     name_gbk.value().end());
        table.typeinfos_extra.push_back(0);
        const std::uint32_t eg_offset =
            static_cast<std::uint32_t>(table.typeinfos_extra.size());
        table.typeinfos_extra.insert(table.typeinfos_extra.end(),
                                     type.eg_name.begin(),
                                     type.eg_name.end());
        table.typeinfos_extra.push_back(0);

        write_u32(table.typeinfos, entry + 0x00, name_offset);
        write_u32(table.typeinfos, entry + 0x04, eg_offset);
        write_u32(table.typeinfos, entry + 0x14, type.state);
        write_u32(table.typeinfos, entry + 0x24, type.property_count);

        TypeInfoRelocation relocation;
        relocation.index = resolved.global_index;
        // ECL 实测：Variant/Object property_count=0 时 +0x28 保持 0，
        // 无 GetInterface 时 +0x2c 保持 0。
        if (type.property_count > 0) {
            const std::uint32_t property_offset =
                static_cast<std::uint32_t>(table.typeinfos_extra.size());
            for (std::uint32_t i = 0; i < type.property_count; ++i) {
                const std::uint32_t flags =
                    i < type.property_flags.size() ? type.property_flags[i] : 0;
                append_property_item(table.typeinfos_extra, flags);
            }
            write_u32(table.typeinfos, entry + 0x28, property_offset);
            relocation.relocate_property = true;
        }
        if (type.has_interface) {
            relocation.relocate_interface = true;
            relocation.interface_symbol =
                "_" + lib.interface_prefix + "_GetInterface_" +
                type.eg_name + "@4";
        }
        if (relocations != nullptr) {
            relocations->push_back(std::move(relocation));
        }
    }
    return table;
}

}  // namespace ecxx::codegen
