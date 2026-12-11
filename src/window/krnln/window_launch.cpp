// ecxx — 窗口工程运行期启动表实现（W23a）
#include "window/krnln/window_launch.h"

#include "libmeta/static_library.h"
#include "window/krnln/control_properties.h"
#include "common/encoding.h"
#include "common/hex.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ecxx::window::krnln {

using libmeta::StaticLibraryInfo;
using libmeta::StaticTypeInfo;

namespace {

using common::Result;
using common::Status;

constexpr std::size_t kWindowTypeCount = 51;
constexpr std::size_t kWindowTypeSize = 56;
constexpr std::size_t kEntryNameOffset = 24;
constexpr std::size_t kEntryHeaderLength = 20;
constexpr std::size_t kEntryTailLength = 4;
constexpr std::size_t kEformTailLength = 28;  // 无事件：3×u32 + 16B 0
constexpr std::uint32_t kWindowTypeState = 0x800000D0u;
constexpr std::uint32_t kWindowPropertyCount = 32;
constexpr std::uint32_t kWindowPropertyOffset = 12;  // extra 中属性表偏移

// krnln 5.7 build 64 窗口类型（dataType index 0）的 typeinfos_extra，
// 共 0x28C B：GBK "窗口\0"、ASCII "window\0"、32×20B 属性项。
// 来源 tmp/r4/eclobj_t5/test5_retain.obj .rdata（0x1700 起），无重定位。
constexpr std::uint8_t kWindowTypeExtra[] = {
    0xB4, 0xB0, 0xBF, 0xDA, 0x00, 0x77, 0x69, 0x6E, 0x64, 0x6F, 0x77, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xE9, 0x03, 0x00, 0xE0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE9, 0x03, 0x00, 0xE0,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xE9, 0x03, 0x00, 0xE0, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xE9, 0x03, 0x00, 0xE0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xED, 0x03, 0x00, 0xE0,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xEB, 0x03, 0x00, 0xE0, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xEB, 0x03, 0x00, 0xE0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF3, 0x03, 0x00, 0xE0,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xED, 0x03, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xEE, 0x03, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF9, 0x03, 0x00, 0x80,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xF1, 0x03, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xEE, 0x03, 0x01, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF4, 0x03, 0x00, 0x80,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xEE, 0x03, 0x01, 0x80, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xEB, 0x03, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xEB, 0x03, 0x01, 0x80,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xEB, 0x03, 0x01, 0x80, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xEE, 0x03, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xEB, 0x03, 0x00, 0x80,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xF2, 0x03, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xEB, 0x03, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xEB, 0x03, 0x00, 0x80,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xEB, 0x03, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xF8, 0x03, 0x01, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE9, 0x03, 0x01, 0x80,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xEB, 0x03, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xEB, 0x03, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xEE, 0x03, 0x00, 0x80,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xEB, 0x03, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xEB, 0x03, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xED, 0x03, 0x00, 0x80,
    0x00, 0x00, 0x00, 0x00,
};
static_assert(sizeof(kWindowTypeExtra) == 0x28C,
              "窗口 typeinfos_extra 必须与 ECL test5 OBJ 一致（0x28C B）");

void write_u32(std::vector<std::uint8_t>& data, std::size_t offset,
               std::uint32_t value) {
    data[offset] = static_cast<std::uint8_t>(value & 0xFF);
    data[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    data[offset + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    data[offset + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
}

void append_u32(std::vector<std::uint8_t>& data, std::uint32_t value) {
    data.push_back(static_cast<std::uint8_t>(value & 0xFF));
    data.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
    data.push_back(static_cast<std::uint8_t>((value >> 16) & 0xFF));
    data.push_back(static_cast<std::uint8_t>((value >> 24) & 0xFF));
}

// typeinfos_extra 的属性项（20B）：三个指针字段清零，只保留 +0x0C 的
// 属性 id/标志；+0x10 在 ECL 产物中恒为 0。
void append_property_item(std::vector<std::uint8_t>& data,
                          std::uint32_t flags) {
    data.insert(data.end(), 12, 0);
    append_u32(data, flags);
    append_u32(data, 0);
}

std::size_t find_nul(std::span<const std::uint8_t> data, std::size_t from) {
    for (std::size_t i = from; i < data.size(); ++i) {
        if (data[i] == 0) return i;
    }
    return data.size();
}

// 0x400 条目“到 state 为止”的前缀长度与地址字段偏移（窗口自身条目）。
Result<std::size_t> entry_prefix_length(std::span<const std::uint8_t> entry,
                                        std::size_t& address_offset) {
    if (entry.size() < kEntryNameOffset + 2) {
        return Status::failure("eform: 窗口自身条目过短");
    }
    const std::size_t name_nul = find_nul(entry, kEntryNameOffset);
    if (name_nul == entry.size()) {
        return Status::failure("eform: 窗口自身条目名称缺少 NUL");
    }
    const std::size_t fields = name_nul + 2;
    if (fields > entry.size() || 32 > entry.size() - fields) {
        return Status::failure("eform: 窗口自身条目字段越界");
    }
    const std::uint32_t child_count =
        static_cast<std::uint32_t>(entry[fields + 28]) |
        (static_cast<std::uint32_t>(entry[fields + 29]) << 8) |
        (static_cast<std::uint32_t>(entry[fields + 30]) << 16) |
        (static_cast<std::uint32_t>(entry[fields + 31]) << 24);
    const std::size_t child_table = fields + 32;
    if (child_count > (entry.size() - child_table) / 4) {
        return Status::failure("eform: 窗口自身条目子控件表越界");
    }
    const std::size_t position = child_table + 4 * child_count;
    if (position > entry.size() || 8 > entry.size() - position) {
        return Status::failure("eform: 窗口自身条目常数/光标越界");
    }
    const std::size_t marker_nul = find_nul(entry, position + 8);
    if (marker_nul == entry.size()) {
        return Status::failure("eform: 窗口自身条目标记缺少 NUL");
    }
    const std::size_t fixed = marker_nul + 1;
    if (fixed > entry.size() || 8 > entry.size() - fixed) {
        return Status::failure("eform: 窗口自身条目状态字段越界");
    }
    address_offset = fields;
    return fixed + 8;  // unknown2(4) + state(4) 之后
}

// 控制类型码高 16 位 = 工程支持库序号 + 1；低 16 位 = 类型下标 + 1。
std::string hex_u32(std::uint32_t value) {
    return common::format_hex_u32(value, 8, "0x");
}

// 按工程支持库元数据生成 typeinfos/typeinfos_extra：
//   - 全局数组 = Σ 各库类型数 × 56B（krnln 固定 51 项在前）；
//   - 只填窗口类型与实际用到的控件类型，其余保持 0；
//   - 类型名/egName/属性表追加到 typeinfos_extra；
//   - GetInterface 符号 = `_<小写短名>_GetInterface_<eg>@4`。
common::Result<std::size_t> make_window_typeinfos(
    WindowImage& out,
    const std::vector<const model::WindowModel*>& windows,
    const std::vector<StaticLibraryInfo>* libraries,
    const std::vector<std::string>* library_names) {
    StaticLibraryInfo krnln_fallback;
    const std::vector<StaticLibraryInfo>* libs = libraries;
    if (libs == nullptr || libs->empty()) {
        // G 批次 10：原先调用 codegen::default_krnln_library()。本函数只用
        // type_count（此时 types 为空，resolve 恒失败，与旧行为一致），
        // 因此不再依赖 codegen；type_count 与旧默认值同为 51。
        krnln_fallback.type_count = kWindowTypeCount;
        libs = nullptr;
    }
    const std::size_t library_count =
        libs != nullptr ? libs->size() : 1;
    std::vector<std::uint32_t> base(library_count, 0);
    std::uint32_t total_types = 0;
    for (std::size_t i = 0; i < library_count; ++i) {
        const StaticLibraryInfo& lib =
            libs != nullptr ? (*libs)[i] : krnln_fallback;
        base[i] = total_types;
        total_types += lib.type_count;
    }
    if (total_types < kWindowTypeCount) total_types = kWindowTypeCount;
    if (std::getenv("ECXX_DEBUG_TYPEINFOS") != nullptr) {
        std::fprintf(stderr,
                     "typeinfos-libs: count=%zu total_types=%u\n",
                     library_count, total_types);
        for (std::size_t i = 0; i < library_count; ++i) {
            const StaticLibraryInfo& lib =
                libs != nullptr ? (*libs)[i] : krnln_fallback;
            std::fprintf(stderr,
                         "  lib%zu name=%s type_count=%u types=%zu "
                         "dynamic=%d base=%u\n",
                         i, lib.short_name.c_str(), lib.type_count,
                         lib.types.size(), lib.dynamic ? 1 : 0, base[i]);
        }
    }
    out.typeinfos.assign(total_types * kWindowTypeSize, 0);
    // 第 0 条：窗口类型。名字/属性表偏移由 templates 的重定位写入最终地址。
    write_u32(out.typeinfos, 0x00, 0);  // typeinfos_extra + 0（"窗口"）
    write_u32(out.typeinfos, 0x04, 5);  // typeinfos_extra + 5（"window"）
    write_u32(out.typeinfos, 0x14, kWindowTypeState);
    write_u32(out.typeinfos, 0x24, kWindowPropertyCount);
    write_u32(out.typeinfos, 0x28, kWindowPropertyOffset);
    // +0x2c 由 templates 重定位到 _krnln_GetInterface_window@4。
    out.typeinfos_extra.assign(std::begin(kWindowTypeExtra),
                               std::end(kWindowTypeExtra));

    struct ResolvedType {
        std::uint32_t lib_index = 0;
        std::uint32_t local_index = 0;
        std::uint32_t global_index = 0;
    };
    const auto resolve = [&](std::uint32_t type_code,
                             const std::vector<std::string>* names,
                             ResolvedType& resolved) -> bool {
        const std::uint32_t high = (type_code >> 16) & 0xFFFFu;
        const std::uint32_t low = type_code & 0xFFFFu;
        if (low == 0) return false;
        std::size_t lib_index = library_count;
        if (names != nullptr && high != 0 &&
            static_cast<std::size_t>(high - 1) < names->size()) {
            // 类型码高字按完整库短名表（program_library_names 顺序）解释；
            // libraries 可能因动态库不写 typeinfos 被过滤，不能直接按下标
            // 取。找到短名后再定位过滤后的库切片。
            const std::string& name = (*names)[high - 1];
            if (libs != nullptr && !name.empty()) {
                for (std::size_t i = 0; i < libs->size(); ++i) {
                    if ((*libs)[i].short_name == name) {
                        lib_index = i;
                        break;
                    }
                }
            }
        } else {
            const std::uint32_t index = high <= 1 ? 0 : high - 1;
            if (index < library_count) lib_index = index;
        }
        if (lib_index >= library_count) return false;
        const StaticLibraryInfo& lib =
            libs != nullptr ? (*libs)[lib_index] : krnln_fallback;
        const std::uint32_t local_index = low - 1;
        if (local_index >= lib.type_count ||
            local_index >= lib.types.size()) {
            return false;
        }
        resolved.lib_index = static_cast<std::uint32_t>(lib_index);
        resolved.local_index = local_index;
        resolved.global_index = base[lib_index] + local_index;
        return resolved.global_index < total_types;
    };

    // 收集实际用到的类型，按全局下标升序（与 ECL typeinfos_extra 一致）。
    // 菜单也是支持库类型（krnln 类型 2「菜单」，type_code 0x00010003），
    // ECL 会把它们和控件一起写进 typeinfos；缺菜单条目会导致运行期
    // WM_COMMAND 派发找不到菜单单元的类型信息（W24/P4）。
    std::vector<std::uint32_t> used;
    const auto collect_type = [&](
        std::uint32_t type_code, const std::string& label,
        const std::vector<std::string>* names) {
        ResolvedType resolved;
        if (!resolve(type_code, names, resolved)) {
            out.warnings.push_back(
                label + " 的类型 " + hex_u32(type_code) +
                " 未在支持库元数据中找到，跳过 typeinfos");
            return;
        }
        if (std::find(used.begin(), used.end(), resolved.global_index) ==
            used.end()) {
            used.push_back(resolved.global_index);
        }
    };
    for (const model::WindowModel* window : windows) {
        const std::string prefix =
            "窗口 \"" + window->name + "\" 的";
        // 模块导入的窗口：类型码在模块自己的库表序号空间，按短名归一；
        // 工程自有窗口：按完整工程库表名解析（过滤动态库后下标会变）。
        const std::vector<std::string>* names =
            window->source_library_names.empty()
                ? library_names
                : &window->source_library_names;
        for (const model::Control& control : window->controls) {
            collect_type(control.type_code,
                         prefix + "控件 \"" + control.name + "\"", names);
        }
        for (const model::Menu& menu : window->menus) {
            collect_type(menu.type_code,
                         prefix + "菜单 \"" + menu.name + "\"", names);
        }
    }
    std::sort(used.begin(), used.end());

    for (const std::uint32_t global_index : used) {
        std::uint32_t lib_index = 0;
        for (std::size_t i = 0; i < library_count; ++i) {
            const StaticLibraryInfo& lib =
                libs != nullptr ? (*libs)[i] : krnln_fallback;
            if (global_index < base[i] + lib.type_count) {
                lib_index = static_cast<std::uint32_t>(i);
                break;
            }
        }
        const StaticLibraryInfo& lib =
            libs != nullptr ? (*libs)[lib_index] : krnln_fallback;
        if (lib.types.empty()) continue;
        const std::uint32_t local_index = global_index - base[lib_index];
        if (local_index >= lib.types.size()) continue;
        const StaticTypeInfo& type = lib.types[local_index];
        if (type.name.empty() || type.eg_name.empty()) {
            out.warnings.push_back("控件类型下标 " +
                                   std::to_string(global_index) +
                                   " 缺少名字/egName，跳过");
            continue;
        }
        auto name_gbk = common::utf8_to_gbk(type.name);
        if (!name_gbk.ok()) {
            return common::Status::failure(
                "eform: 控件类型名 GBK 编码失败: " + type.name);
        }
        const std::uint32_t name_offset =
            static_cast<std::uint32_t>(out.typeinfos_extra.size());
        out.typeinfos_extra.insert(out.typeinfos_extra.end(),
                                   name_gbk.value().begin(),
                                   name_gbk.value().end());
        out.typeinfos_extra.push_back(0);
        const std::uint32_t eg_offset =
            static_cast<std::uint32_t>(out.typeinfos_extra.size());
        out.typeinfos_extra.insert(out.typeinfos_extra.end(),
                                   type.eg_name.begin(), type.eg_name.end());
        out.typeinfos_extra.push_back(0);
        const std::uint32_t property_offset =
            static_cast<std::uint32_t>(out.typeinfos_extra.size());
        // P5：属性表与 ECL 对齐（20B/项，前 12B 清零，+0x0C = 属性 id/标志，
        // +0x10 = 0）。数据按需从本机 `<短名>.fne` 的 GetNewInf 读取；读不到
        // 时保持全零（旧行为）。
        const std::vector<std::uint32_t> property_flags =
            load_control_property_flags(
                lib.short_name, local_index,
                static_cast<std::uint32_t>(type.property_count));
        for (std::uint32_t pi = 0; pi < type.property_count; ++pi) {
            append_property_item(out.typeinfos_extra,
                                 pi < property_flags.size() ? property_flags[pi]
                                                            : 0u);
        }

        const std::size_t entry =
            static_cast<std::size_t>(global_index) * kWindowTypeSize;
        write_u32(out.typeinfos, entry + 0x00, name_offset);
        write_u32(out.typeinfos, entry + 0x04, eg_offset);
        write_u32(out.typeinfos, entry + 0x14, type.state);
        write_u32(out.typeinfos, entry + 0x24, type.property_count);
        write_u32(out.typeinfos, entry + 0x28, property_offset);
        if (type.has_interface) {
            WindowTypeInfoRelocation relocation;
            relocation.index = global_index;
            relocation.interface_symbol =
                "_" + lib.interface_prefix + "_GetInterface_" +
                type.eg_name + "@4";
            out.typeinfo_relocations.push_back(std::move(relocation));
        }
        // 菜单等纯数据类型没有 GetInterface（ECL typeinfos 同样只留
        // +0x2c=0），不属于警告。
    }
    return total_types;
}

}  // namespace

namespace {

constexpr std::size_t kEventTailFixed = 28;  // 3×u32 + 16B 0

std::uint32_t read_u32_span(std::span<const std::uint8_t> data,
                            std::size_t offset) {
    if (offset + 4 > data.size()) return 0;
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

// 模块（.ec）条目的事件链写在 unknown28 开头（count>2 时会溢出到
// extension_raw 前部）；链后紧跟 16B 零（eform 自身要写的零事件尾，
// builder 会重建），再后面才是属性块。ECL eform 实测把这三段拆开重排
// （docs/reference/window-create-begin-event-chain.md）。返回值是“要在
// 重建后的事件尾之后追加”的属性块；property=false 表示不追加。
struct EformExtension {
    std::span<const std::uint8_t> bytes;
    bool property = false;
};

EformExtension eform_extension(const model::Control& entry) {
    EformExtension out;
    std::span<const std::uint8_t> ext(entry.extension_raw.data(),
                                      entry.extension_raw.size());
    // 只有事件链头（unknown28[0]==0）才按链解析；合成/旧条目的
    // unknown28 是任意“未知”数据，不能当 count/链字段。
    const bool chain_header =
        entry.unknown28.size() >= 12 &&
        read_u32_span(entry.unknown28, 0) == 0;
    const std::uint32_t chain_count =
        chain_header ? read_u32_span(entry.unknown28, 4) : 0;
    // count 与已尝试解析的事件区容量同口径（最多 4096 对）；异常值视为
    // 非事件表，避免把任意 unknown28 误当链。
    const bool has_chain = chain_header && chain_count <= 4096;
    std::size_t spill = 0;
    if (has_chain) {
        const std::uint64_t table = 12ull + 8ull * chain_count;
        if (table > entry.unknown28.size()) {
            spill = static_cast<std::size_t>(table -
                                             entry.unknown28.size());
        }
    }
    if (spill > ext.size()) spill = ext.size();
    const bool had_chain = spill != 0;
    ext = ext.subspan(spill);
    bool stripped_tail = false;
    // count>0 才可能是“链后的 16B 零事件尾”；count==0（工程窗口、无事件
    // 模块条目）扩展区直接就是属性块。
    if (has_chain && chain_count > 0 && ext.size() >= 16) {
        bool zero = true;
        for (std::size_t i = 0; i < 16; ++i) {
            if (ext[i] != 0) {
                zero = false;
                break;
            }
        }
        if (zero) {
            ext = ext.subspan(16);
            stripped_tail = true;
        }
    }
    if (had_chain || stripped_tail) {
        // 模块条目：链/零尾之后应是属性块（版本号 1..0xFFFF），最多允许
        // 32B 前导零槽。
        std::size_t off = 0;
        while (off + 4 <= ext.size() && off <= 32) {
            const std::uint32_t value = read_u32_span(ext, off);
            if (value != 0) {
                if (value <= 0xFFFFu && ext.size() - off >= 12) {
                    out.bytes = ext.subspan(off);
                    out.property = true;
                }
                break;
            }
            off += 4;
        }
        return out;
    }
    if (entry.extension_is_property) {
        out.bytes = ext;
        out.property = true;
    }
    return out;
}

// 菜单条目布局（windows.md / et XE_ef写菜单前缀）：
//   +0 类型码；+4 20B 头；+24 名称 NUL；+1 保留；热键/级别/标志各 4B；
//   文本 NUL；之后是 .e 的 24B 中段。
// eform 的菜单前缀会删除名称字节（只保留空名 NUL + 保留位），其余原样。
struct MenuPrefix {
    std::size_t name_nul = 0;   // 名称 NUL 的位置（相对条目起点）
    std::size_t fields = 0;     // 名称 NUL + 保留位之后（热键起点）
    std::size_t text_end = 0;   // 文本 NUL 之后（.e 中段起点）
};

Result<MenuPrefix> menu_prefix(std::span<const std::uint8_t> entry) {
    if (entry.size() < kEntryNameOffset + 2) {
        return Status::failure("eform: 菜单条目过短");
    }
    MenuPrefix prefix;
    prefix.name_nul = find_nul(entry, kEntryNameOffset);
    if (prefix.name_nul == entry.size()) {
        return Status::failure("eform: 菜单条目名称缺少 NUL");
    }
    prefix.fields = prefix.name_nul + 2;  // +1 保留、热键
    if (prefix.fields > entry.size() || 12 > entry.size() - prefix.fields) {
        return Status::failure("eform: 菜单条目热键/级别/标志越界");
    }
    prefix.text_end = find_nul(entry, prefix.fields + 12);
    if (prefix.text_end == entry.size()) {
        return Status::failure("eform: 菜单条目文本缺少 NUL");
    }
    ++prefix.text_end;  // 含文本 NUL
    return prefix;
}

struct EformEntry {
    const model::Control* control = nullptr;
    const model::Menu* menu = nullptr;
    std::uint32_t tag = 0;
    std::size_t prefix = 0;        // 到 state（控件）或文本 NUL（菜单）
    // 控件 `扩展数据`（0x400 条目 fixed 字段之后、4B tail 之前）与条目
    // 末 4B tail。ECL 的 eform 控件条目 = 前缀 + 事件尾 + extension_raw
    // + tail_raw（§1.3 实测：title2 按钮扩展 40B = 36 + 4）。
    std::span<const std::uint8_t> extension;
    std::span<const std::uint8_t> tail_extension;
    std::size_t address_offset = 0;  // 控件地址字段（清零）
    std::size_t source_length = 0;   // .e 条目长度（链接换算用）
    std::size_t menu_fields = 0;     // 菜单热键字段起点（名称 NUL + 保留位后）
    std::size_t menu_eform_prefix = 0;  // 菜单 eform 前缀长度（不含名字）
    std::size_t menu_name_length = 0;  // 菜单名 GBK 字节数（eform 省略名字）
    std::uint32_t source_link = 0;   // .e 条目末 4B（尾/中段链接）
    bool has_source_link = false;
    std::vector<WindowEventInput> events;
    std::size_t unit_length = 0;   // 条目本体（不含前面的 u32 链接槽）
    std::size_t offset = 0;        // 相对条目区起点（无自身条目）
};

}  // namespace

common::Result<WindowImage> build_window_launch(
    const model::WindowSet& windows, std::size_t index,
    const std::vector<WindowEventInput>& events,
    const std::vector<std::uint32_t>* address_slots,
    const std::vector<StaticLibraryInfo>* libraries,
    const std::vector<std::string>* library_names) {
    WindowImage out;
    if (index >= windows.windows.size()) return out;
    const model::WindowModel& window = windows.windows[index];

    std::span<const std::uint8_t> self_entry(
        window.self_entry.raw_span.bytes.data(),
        window.self_entry.raw_span.bytes.size());
    std::size_t self_address_offset = 0;
    auto self_prefix = entry_prefix_length(self_entry, self_address_offset);
    if (!self_prefix.ok()) return self_prefix.status();
    const std::size_t self_prefix_length = self_prefix.value();
    if (self_prefix_length > self_entry.size()) {
        return Status::failure("eform: 窗口自身条目前缀越界");
    }

    // 条目顺序与 et XE_写eform 一致：控件在前，菜单在后。
    std::vector<EformEntry> entries;
    entries.reserve(window.controls.size() + window.menus.size());
    for (const model::Control& control : window.controls) {
        EformEntry entry;
        entry.control = &control;
        entry.tag = control.tag;
        std::span<const std::uint8_t> raw(control.raw_span.bytes.data(),
                                          control.raw_span.bytes.size());
        auto prefix = entry_prefix_length(raw, entry.address_offset);
        if (!prefix.ok()) return prefix.status();
        entry.prefix = prefix.value();
        if (entry.prefix > raw.size()) {
            return Status::failure("eform: 控件条目前缀越界");
        }
        entry.source_length = raw.size();
        // 只有分类为属性块（txt `扩展数据` 或 `.e` 设计期属性）才追加到
        // eform；.e/模块原始条目的事件表/尾等运行期数据不重复写入。
        // 模块条目的属性块前可能还压着事件链溢出与 16B 零事件尾，
        // eform_extension 会跳过这两段，只返回属性块本体。
        // 条目的末尾 4B 仅在它属于属性块时追加（非最后条目的 4B 是链接）。
        const EformExtension extension = eform_extension(control);
        if (extension.property) {
            entry.extension = extension.bytes;
            if (control.extension_tail_is_property) {
                entry.tail_extension = control.tail_raw;
            }
        }
        if (control.tail_raw.size() >= 4) {
            entry.source_link = read_u32_span(
                std::span<const std::uint8_t>(control.tail_raw.data(),
                                              control.tail_raw.size()),
                0);
            entry.has_source_link = true;
        }
        entries.push_back(std::move(entry));
    }
    for (const model::Menu& menu : window.menus) {
        EformEntry entry;
        entry.menu = &menu;
        entry.tag = menu.tag;
        std::span<const std::uint8_t> raw(menu.raw_span.bytes.data(),
                                          menu.raw_span.bytes.size());
        auto prefix = menu_prefix(raw);
        if (!prefix.ok()) return prefix.status();
        entry.prefix = prefix.value().text_end;
        entry.menu_fields = prefix.value().fields;
        entry.menu_name_length =
            prefix.value().name_nul - kEntryNameOffset;
        // ECL 实测（接单系统 _ecl_dbg.exe，2026-12-03）：eform 菜单条目
        // 保留名称字节（只有 +4 的 20B 头清零），前缀长度 = 原始条目
        // 到文本 NUL 的长度 prefix；不再删除名称/改写链接。
        entry.menu_eform_prefix = entry.prefix;
        entry.source_length = raw.size();
        // et 窗口_菜单中段链接：只有标准 24B 中段才取 u32@20 作源链接；
        // 其他长度按“无源链接”处理，让链接改由下一条目长度推算。
        if (menu.mid_raw.size() == 24) {
            entry.source_link = read_u32_span(
                std::span<const std::uint8_t>(menu.mid_raw.data(),
                                              menu.mid_raw.size()),
                20);
            entry.has_source_link = true;
        }
        entries.push_back(std::move(entry));
    }

    // ECL eform 的条目顺序 = .e 物理条目顺序（控件/菜单按资源段中的
    // 位置交错：实测接单主窗口为 控件0..569、菜单570..1105、控件570..615）。
    // ecxx 的 WindowModel 保留了物理下标；全部具备时按物理下标排序，
    // 使 TAG 表/偏移表与 ECL 同序。txt 通路没有物理下标时保持控件在前。
    {
        bool all_physical = true;
        for (const EformEntry& entry : entries) {
            const bool has =
                entry.control != nullptr
                    ? entry.control->has_physical_index
                    : entry.menu != nullptr && entry.menu->has_physical_index;
            if (!has) {
                all_physical = false;
                break;
            }
        }
        if (all_physical) {
            std::stable_sort(
                entries.begin(), entries.end(),
                [](const EformEntry& a, const EformEntry& b) {
                    const std::uint32_t ai =
                        a.control != nullptr ? a.control->physical_index
                                             : a.menu->physical_index;
                    const std::uint32_t bi =
                        b.control != nullptr ? b.control->physical_index
                                             : b.menu->physical_index;
                    return ai < bi;
                });
        }
    }

    if (std::getenv("ECXX_DEBUG_WINDOW_ENTRIES") != nullptr) {
        std::fprintf(stderr, "win-entries: window=[%s] entries=%zu self=0x%X\n",
                     window.name.c_str(), entries.size(), window.self_tag);
        for (const EformEntry& entry : entries) {
            const std::uint32_t type_code =
                entry.control != nullptr ? entry.control->type_code
                                         : entry.menu->type_code;
            const std::string& name = entry.control != nullptr
                                          ? entry.control->name
                                          : entry.menu->name;
            std::fprintf(stderr, "  entry tag=0x%X type=0x%08X name=[%s]\n",
                         entry.tag, type_code, name.c_str());
        }
    }
    // 0x0A 事件按 .e 记录顺序归组到窗口自身/控件/菜单。
    std::vector<WindowEventInput> self_events;
    std::size_t skipped = 0;
    for (const WindowEventInput& event : events) {
        if (event.target_tag == window.self_tag) {
            self_events.push_back(event);
            continue;
        }
        bool matched = false;
        for (EformEntry& entry : entries) {
            if (entry.tag == event.target_tag) {
                entry.events.push_back(event);
                matched = true;
                break;
            }
        }
        if (!matched) ++skipped;
    }

    // eform 事件对按事件号升序排列：第二字段是“下一个事件号”（最后一个
    // 写 0 作为链尾）。运行时从事件 0 起沿链派发，若把乱序的 0x0A/模块
    // 事件原样写入，事件号与派发位置错位（实测 0x0A 顺序反转时窗口创建
    // 事件会调用“可否被关闭”）。ECL 产物（含事件号 0/1/3 的空洞样本）
    // 也是按事件号升序、next=下一事件号；此处统一稳定排序。
    const auto sort_events_by_id = [](std::vector<WindowEventInput>& list) {
        std::stable_sort(
            list.begin(), list.end(),
            [](const WindowEventInput& a, const WindowEventInput& b) {
                return a.event_id < b.event_id;
            });
    };
    sort_events_by_id(self_events);
    for (EformEntry& entry : entries) sort_events_by_id(entry.events);

    // 去重事件方法 TAG（可达集合种子）。
    for (const WindowEventInput& event : events) {
        if (std::find(out.event_method_tags.begin(),
                      out.event_method_tags.end(),
                      event.method_tag) == out.event_method_tags.end()) {
            out.event_method_tags.push_back(event.method_tag);
        }
    }

    const EformExtension self_extension = eform_extension(window.self_entry);

    const auto build_variant = [&](bool include_events,
                                   std::vector<std::uint8_t>& eform,
                                   std::vector<WindowEventPatch>& patches)
        -> Result<std::size_t> {
        patches.clear();
        std::size_t event_total = 0;
        const std::size_t self_count =
            include_events ? self_events.size() : 0;
        event_total += self_count;
        for (EformEntry& entry : entries) {
            const std::size_t count =
                include_events ? entry.events.size() : 0;
            event_total += count;
            if (entry.menu == nullptr) {
                // 窗口/控件 tail：u32 0, eventCount, u32 0,
                // eventCount × {offset, nextEventId}, 16B 0，
                // 之后追加条目的 `扩展数据`（ECL 逐字节保留）。
                entry.unit_length =
                    entry.prefix + kEventTailFixed + 8 * count +
                    entry.extension.size() + entry.tail_extension.size();
            } else {
                // 菜单：保留名称的 eform 前缀（20B 头清零）
                // + 无事件 0xFFFFFFFF / 每事件一个偏移 + 16B 0。
                entry.unit_length = entry.menu_eform_prefix +
                                    (count == 0 ? 4 : 4 * count) + 16;
            }
        }
        const std::size_t self_extension_length =
            self_extension.property ? self_extension.bytes.size() : 0;
        const std::size_t self_length = self_prefix_length + kEventTailFixed +
                                        8 * self_count +
                                        self_extension_length;

        // 条目区：[自身条目][u32 链接][条目]×总条目。
        // offset 指向条目本体，前面的 u32 按 et XE_写eform 规则写链接值。
        std::size_t position = self_length;
        for (EformEntry& entry : entries) {
            entry.offset = position + 4;
            position += 4 + entry.unit_length;
        }
        const std::size_t entry_area = position;
        const std::uint32_t n = static_cast<std::uint32_t>(1 + entries.size());
        // total 字段后的实际字节数（不是 .e total 的简单外推）。
        const std::uint32_t total =
            static_cast<std::uint32_t>(8 * n + 4 + entry_area);

        const std::size_t reserve =
            16 + 24 + 4 * entries.size() + 4 + 4 * n + entry_area;
        eform.clear();
        eform.reserve(reserve);
        append_u32(eform, 8);  // [u32 8N]，N=1
        append_u32(eform, window.object_tag);
        // 表头槽位：优先沿用 .e 资源段的地址槽（运行时可能只作非零标记），
        // 无源时写 0。
        append_u32(eform, address_slots != nullptr &&
                                  address_slots->size() >= 1
                              ? (*address_slots)[0]
                              : 0);
        append_u32(eform, address_slots != nullptr &&
                                  address_slots->size() >= 2
                              ? (*address_slots)[1]
                              : 0);
        append_u32(eform, window.asm_tag);
        append_u32(eform, 0);  // 名长清零
        append_u32(eform, 0);  // 备注长清零
        append_u32(eform, n);
        append_u32(eform, total);
        append_u32(eform, window.self_tag);
        for (const EformEntry& entry : entries) {
            append_u32(eform, entry.tag);
        }
        append_u32(eform, 0);  // 控件 TAG 表后的保留字
        for (const EformEntry& entry : entries) {
            append_u32(eform, static_cast<std::uint32_t>(entry.offset));
        }
        append_u32(eform, static_cast<std::uint32_t>(self_length));

        const auto append_control_unit =
            [&](std::span<const std::uint8_t> prefix_bytes,
                std::size_t address_offset,
                const std::vector<WindowEventInput>& list,
                std::span<const std::uint8_t> extension,
                std::span<const std::uint8_t> tail_extension) {
                const std::size_t prefix_start = eform.size();
                eform.insert(eform.end(), prefix_bytes.begin(),
                             prefix_bytes.end());
                // 地址字段清零（ECL eform 唯一从 0x400 条目中抹掉的字段）。
                write_u32(eform, prefix_start + address_offset, 0);
                append_u32(eform, 0);
                append_u32(eform,
                           static_cast<std::uint32_t>(list.size()));
                // 事件链头：第一对（排序后事件号最小）的真实事件号。
                // ECL 对模块/控件的非 0 起始号（如 0xFFFFFFFD）原样写在
                // 该字段，运行时据此解析后续 next 链。
                append_u32(eform, list.empty() ? 0u : list.front().event_id);
                for (std::size_t i = 0; i < list.size(); ++i) {
                    patches.push_back({eform.size(), list[i].method_tag});
                    append_u32(eform, 0);
                    const std::uint32_t next =
                        i + 1 < list.size() ? list[i + 1].event_id : 0;
                    append_u32(eform, next);
                }
                eform.insert(eform.end(), 16, 0);
                eform.insert(eform.end(), extension.begin(),
                             extension.end());
                eform.insert(eform.end(), tail_extension.begin(),
                             tail_extension.end());
            };

        // 兜底变体（include_events=false）不得写任何事件对；否则条目长度
        // 按 0 事件计算、实际却写入 8×N 字节，后续条目整体错位（W24a2）。
        const std::vector<WindowEventInput> kNoEvents;

        // 自身条目（不含前面链接槽）。
        const std::size_t self_start = eform.size();
        eform.insert(eform.end(), self_entry.begin(),
                     self_entry.begin() + static_cast<std::ptrdiff_t>(
                                               self_prefix_length));
        write_u32(eform, self_start + self_address_offset, 0);
        append_u32(eform, 0);
        append_u32(eform, static_cast<std::uint32_t>(self_count));
        append_u32(eform,
                   self_events.empty() ? 0u : self_events.front().event_id);
        for (std::size_t i = 0; i < self_count; ++i) {
            patches.push_back({eform.size(), self_events[i].method_tag});
            append_u32(eform, 0);
            const std::uint32_t next =
                i + 1 < self_count ? self_events[i + 1].event_id : 0;
            append_u32(eform, next);
        }
        eform.insert(eform.end(), 16, 0);
        if (self_extension.property) {
            eform.insert(eform.end(), self_extension.bytes.begin(),
                         self_extension.bytes.end());
        }

        for (std::size_t k = 0; k < entries.size(); ++k) {
            const EformEntry& entry = entries[k];
            // ECL eform：每个条目前的 4B 链接 = 该条目本体长度
            // （实测 _ecl_dbg.exe 菜单/控件均如此）。
            append_u32(eform, static_cast<std::uint32_t>(entry.unit_length));
            if (entry.control != nullptr) {
                const model::Control& control = *entry.control;
                append_control_unit(
                    std::span<const std::uint8_t>(control.raw_span.bytes.data(),
                                                  entry.prefix),
                    entry.address_offset,
                    include_events ? entry.events : kNoEvents,
                    entry.extension, entry.tail_extension);
            } else {
                const model::Menu& menu = *entry.menu;
                // ECL eform 菜单前缀：类型码 + 20B 清零头 + 名称/保留位/
                // 热键/级别/标志/文本（与 .e 原始条目同字节，仅 20B 头清零）。
                append_u32(eform, menu.type_code);
                eform.insert(eform.end(), kEntryHeaderLength, 0);
                const auto& raw = menu.raw_span.bytes;
                eform.insert(eform.end(),
                             raw.begin() + static_cast<std::ptrdiff_t>(
                                               kEntryNameOffset),
                             raw.begin() +
                                 static_cast<std::ptrdiff_t>(entry.prefix));
                if (!include_events || entry.events.empty()) {
                    append_u32(eform, 0xFFFFFFFFu);
                } else {
                    for (const WindowEventInput& event : entry.events) {
                        patches.push_back({eform.size(), event.method_tag});
                        append_u32(eform, 0);
                    }
                }
                eform.insert(eform.end(), 16, 0);
            }
        }
        return entry_area;
    };

    const std::size_t event_total = self_events.size() +
        [&entries] {
            std::size_t count = 0;
            for (const EformEntry& entry : entries) {
                count += entry.events.size();
            }
            return count;
        }();
    out.control_count = window.controls.size();
    out.menu_count = window.menus.size();
    out.event_count = event_total;
    out.skipped_events = skipped;

    if (auto status = build_variant(false, out.eform_no_events,
                                    out.event_patches);
        !status.ok()) {
        return status.status();
    }
    if (auto status = build_variant(true, out.eform, out.event_patches);
        !status.ok()) {
        return status.status();
    }

    out.has_window = true;
    out.object_tag = window.object_tag;
    out.self_tag = window.self_tag;
    out.name = window.name;
    const std::vector<const model::WindowModel*> selected{&window};
    if (auto status = make_window_typeinfos(out, selected, libraries,
                                            library_names);
        !status.ok()) {
        return status.status();
    }
    return out;
}

// W23：多窗口 eform。逐窗口复用单窗口生成器（保证每个 unit 与已验证的
// 单窗口字节完全一致），再拼成 [8N][TAG×N][槽×(N+1)] + unit×N，
// 相邻 unit 之间写 4B link（ECL p3b 实测为 0）。
common::Result<WindowImage> build_window_launch(
    const model::WindowSet& windows,
    const std::vector<std::size_t>& indices, std::size_t startup_index,
    const std::vector<WindowEventInput>& events,
    const std::vector<std::uint32_t>* address_slots,
    const std::vector<StaticLibraryInfo>* libraries,
    const std::vector<std::string>* library_names) {
    WindowImage out;
    if (indices.empty() || startup_index >= windows.windows.size()) return out;

    std::vector<std::size_t> unique;
    unique.reserve(indices.size());
    for (const std::size_t index : indices) {
        if (index >= windows.windows.size()) {
            return Status::failure("eform: 窗口下标越界");
        }
        if (std::find(unique.begin(), unique.end(), index) == unique.end()) {
            unique.push_back(index);
        }
    }
    if (std::find(unique.begin(), unique.end(), startup_index) ==
        unique.end()) {
        return Status::failure("eform: 启动窗口不在嵌入窗口集合中");
    }

    // 每个窗口可接收的事件目标 TAG（自身/控件/菜单）。
    std::vector<std::vector<std::uint32_t>> target_tags;
    target_tags.reserve(unique.size());
    for (const std::size_t index : unique) {
        const model::WindowModel& window = windows.windows[index];
        std::vector<std::uint32_t> tags;
        tags.reserve(1 + window.controls.size() + window.menus.size());
        tags.push_back(window.self_tag);
        for (const model::Control& control : window.controls) {
            tags.push_back(control.tag);
        }
        for (const model::Menu& menu : window.menus) {
            tags.push_back(menu.tag);
        }
        target_tags.push_back(std::move(tags));
    }

    // 事件按 target_tag 归组；不属于任何嵌入窗口的事件计入 skipped。
    std::vector<std::vector<WindowEventInput>> window_events(unique.size());
    for (const WindowEventInput& event : events) {
        bool matched = false;
        for (std::size_t i = 0; i < unique.size(); ++i) {
            if (std::find(target_tags[i].begin(), target_tags[i].end(),
                          event.target_tag) != target_tags[i].end()) {
                window_events[i].push_back(event);
                matched = true;
                break;
            }
        }
        if (!matched) ++out.skipped_events;
    }

    const bool full_set = unique.size() == windows.windows.size();
    const auto header_slot = [&](std::size_t index) -> std::uint32_t {
        if (!full_set || address_slots == nullptr ||
            index >= address_slots->size()) {
            return 0;
        }
        return (*address_slots)[index];
    };

    const std::size_t n = unique.size();
    append_u32(out.eform, static_cast<std::uint32_t>(8 * n));
    append_u32(out.eform_no_events, static_cast<std::uint32_t>(8 * n));
    for (const std::size_t index : unique) {
        append_u32(out.eform, windows.windows[index].object_tag);
        append_u32(out.eform_no_events, windows.windows[index].object_tag);
    }
    for (std::size_t i = 0; i <= n; ++i) {
        append_u32(out.eform, header_slot(i));
        append_u32(out.eform_no_events, header_slot(i));
    }

    // 单窗口生成器的表头固定 16B（8N + 对象 TAG + 2 个地址槽）。
    constexpr std::size_t kSingleHeader = 16;
    std::vector<const model::WindowModel*> selected;
    selected.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        selected.push_back(&windows.windows[unique[i]]);
        auto single = build_window_launch(
            windows, unique[i], window_events[i], nullptr, libraries);
        if (!single.ok()) return single.status();
        const WindowImage& image = single.value();
        if (image.eform.size() < kSingleHeader ||
            image.eform_no_events.size() < kSingleHeader) {
            return Status::failure("eform: 单窗口镜像表头过短");
        }
        const std::size_t base = out.eform.size();
        out.eform.insert(out.eform.end(),
                         image.eform.begin() +
                             static_cast<std::ptrdiff_t>(kSingleHeader),
                         image.eform.end());
        out.eform_no_events.insert(
            out.eform_no_events.end(),
            image.eform_no_events.begin() +
                static_cast<std::ptrdiff_t>(kSingleHeader),
            image.eform_no_events.end());
        for (const WindowEventPatch& patch : image.event_patches) {
            if (patch.offset < kSingleHeader) {
                return Status::failure("eform: 事件偏移小于单窗口表头");
            }
            out.event_patches.push_back(
                {base + patch.offset - kSingleHeader, patch.method_tag});
        }
        for (const std::uint32_t tag : image.event_method_tags) {
            if (std::find(out.event_method_tags.begin(),
                          out.event_method_tags.end(),
                          tag) == out.event_method_tags.end()) {
                out.event_method_tags.push_back(tag);
            }
        }
        out.control_count += image.control_count;
        out.menu_count += image.menu_count;
        out.event_count += image.event_count;
        if (i + 1 < n) {
            // 相邻窗口之间的 4B link（ECL p3b = 0）。
            append_u32(out.eform, 0);
            append_u32(out.eform_no_events, 0);
        }
    }

    const model::WindowModel& startup = windows.windows[startup_index];
    out.has_window = true;
    out.object_tag = startup.object_tag;
    out.self_tag = startup.self_tag;
    out.name = startup.name;
    if (auto status = make_window_typeinfos(out, selected, libraries,
                                            library_names);
        !status.ok()) {
        return status.status();
    }
    return out;
}

std::vector<WindowVariableRef> make_window_variable_refs(
    const model::WindowSet& windows) {
    std::vector<WindowVariableRef> refs;
    refs.reserve(windows.windows.size());
    for (const model::WindowModel& window : windows.windows) {
        WindowVariableRef ref;
        ref.object_tag = window.object_tag;
        ref.self_tag = window.self_tag;
        ref.tag = window.object_tag;
        ref.name = window.name;
        refs.push_back(std::move(ref));
    }
    return refs;
}

common::Result<WindowStartupHooks> make_window_wrapper(
    std::uint32_t object_tag, bool synthetic_lifecycle) {
    WindowStartupHooks out;
    auto& code = out.code;
    // 批 82（C82-3）：包装只服务合成启动（无显式 `_启动子程序`），与 ECL
    // `_EStartup` 同形。显式启动工程不再自动载入窗口（用户 2026-11-19
    // 决策“按 ECL 的来”：ECL 实测 0 窗口、exit 0），原三参
    // `_krnln_fnLoadWin`（COFF 48B 槽）与 `MCallKrnlLibCmd(200)`
    // （LinkImage）分支已整体删除。栈帧保留，合成启动产物字节不变。
    code.insert(code.end(), {0x55, 0x8B, 0xEC});              // push ebp; mov ebp,esp
    code.insert(code.end(), {0x81, 0xEC, 0x30, 0x00, 0x00, 0x00});  // sub esp,0x30
    // R15-12：合成启动先构造全局/程序集容器，再载入窗口，使窗口创建事件
    // 看到已初始化的全局槽。栈帧已建立，片段自带 callee-saved。
    if (synthetic_lifecycle) {
        code.push_back(0xE8);
        out.lifecycle_init_call_rel32_offset =
            static_cast<std::uint32_t>(code.size());
        append_u32(code, 0);
    }
    // R15-13：与 ECL `_EStartup` 完全一致：
    //   push 窗口对象 TAG; call _krnl_MLoadBeginWin; add esp,4;
    //   call _krnl_MMessageLoop
    // ECL test2 OBJ/exe 实测（tmp/r15-test2-ecl.exe 0x4010a5..0x4010b9）
    // 只传对象 TAG 走非模态载入，消息循环由 MMessageLoop 泵。不能用三参
    // 模态 `载入`：跨进程同步 SendMessage(WM_CLOSE) 时模态循环先返回而
    // 应用级消息循环从未处理关闭，krnln WinMain 最终返回 1（CRT
    // exit(1)）；ECL 同一操作 exit 0。
    code.push_back(0x68);  // push imm32
    append_u32(code, object_tag);
    code.push_back(0xE8);
    out.loadwin_rel32_offset = static_cast<std::uint32_t>(code.size());
    append_u32(code, 0);
    code.insert(code.end(), {0x83, 0xC4, 0x04});  // add esp,4（cdecl）
    code.push_back(0xE8);
    out.message_loop_rel32_offset = static_cast<std::uint32_t>(code.size());
    append_u32(code, 0);
    if (synthetic_lifecycle) {
        // 窗口载入/消息循环已返回（窗口关闭）：析构/释放全局容器。
        code.push_back(0xE8);
        out.lifecycle_cleanup_call_rel32_offset =
            static_cast<std::uint32_t>(code.size());
        append_u32(code, 0);
    }
    code.insert(code.end(), {0x33, 0xC0});  // xor eax,eax
    // mov esp,ebp; pop ebp; ret
    code.insert(code.end(), {0x8B, 0xE5, 0x5D, 0xC3});
    return out;
}

}  // namespace ecxx::window::krnln
