// ecxx — 支持库控件类型属性描述读取（W24/P5）
#include "window/krnln/control_properties.h"

#include "common/encoding.h"
#include "libmeta/native_info.h"
#include "libmeta/reader.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string>
#include <unordered_map>

#if defined(_WIN32) && !defined(_WIN64)
#define ECXX_WINDOWS_32BIT 1
#include <windows.h>
#endif

namespace ecxx::window::krnln {

#if defined(ECXX_WINDOWS_32BIT)

namespace {

using libmeta::native::NativeDataTypeInfo;
using libmeta::native::NativeLibInfo;
using libmeta::native::NativePropertyInfo;

using GetNewInfFn = NativeLibInfo*(__stdcall*)();

// 进程内缓存（ecxx 单线程编译；库句柄不卸载，与 libmeta 一致）。
std::unordered_map<std::string, std::vector<ControlPropertyInfo>>&
details_cache() {
    static std::unordered_map<std::string,
                              std::vector<ControlPropertyInfo>>
        value;
    return value;
}

bool plausible_pointer(std::uint32_t address) {
    return address >= 0x10000u;
}

// [address, address+bytes) 是否全部已提交可读；跨区域逐段 VirtualQuery。
bool readable_range(std::uint32_t address, std::uint64_t bytes) {
    if (!plausible_pointer(address) || bytes == 0) return bytes == 0;
    if (bytes > 0x7FFFFFFFull) return false;
    std::uint64_t current = address;
    const std::uint64_t limit = static_cast<std::uint64_t>(address) + bytes;
    while (current < limit) {
        MEMORY_BASIC_INFORMATION info{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(
                             static_cast<std::uintptr_t>(current)),
                         &info, sizeof info) == 0) {
            return false;
        }
        if (info.State != MEM_COMMIT ||
            (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) {
            return false;
        }
        const std::uint64_t region_end =
            static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(
                info.BaseAddress)) +
            static_cast<std::uint64_t>(info.RegionSize);
        if (region_end <= current) return false;
        current = region_end;
    }
    return true;
}

// GBK NUL 结尾串；无效指针/超长（>4096B）返回空串。
std::string read_gbk_cstring(std::uint32_t address) {
    if (!plausible_pointer(address)) return {};
    std::string gbk;
    std::uint32_t offset = 0;
    while (offset < 4096u) {
        MEMORY_BASIC_INFORMATION info{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(
                             static_cast<std::uintptr_t>(address + offset)),
                         &info, sizeof info) == 0) {
            return {};
        }
        if (info.State != MEM_COMMIT ||
            (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) {
            return {};
        }
        const std::uintptr_t base =
            reinterpret_cast<std::uintptr_t>(info.BaseAddress);
        const std::uintptr_t current =
            static_cast<std::uintptr_t>(address + offset);
        if (current < base || current >= base + info.RegionSize) return {};
        const std::size_t available =
            static_cast<std::size_t>(base + info.RegionSize - current);
        const auto* bytes = reinterpret_cast<const unsigned char*>(current);
        bool terminated = false;
        for (std::size_t i = 0; i < available && offset < 4096u; ++i) {
            if (bytes[i] == 0) {
                terminated = true;
                break;
            }
            gbk.push_back(static_cast<char>(bytes[i]));
            ++offset;
        }
        if (terminated) {
            auto utf8 = common::gbk_to_utf8(gbk);
            return utf8.ok() ? utf8.take() : std::string();
        }
    }
    return {};
}

}  // namespace

std::vector<ControlPropertyInfo> load_control_properties(
    std::string_view short_name, std::uint32_t type_index) {
    if (short_name.empty()) return {};
    std::string key(short_name);
    key.push_back('|');
    key += std::to_string(type_index);
    auto& entries = details_cache();
    if (const auto found = entries.find(key); found != entries.end()) {
        return found->second;
    }

    std::vector<ControlPropertyInfo> properties;
    auto located = libmeta::locate_library(short_name);
    if (located.ok()) {
        auto wide = common::utf8_to_wide(located.value());
        HMODULE module = nullptr;
        if (wide.ok()) {
            module = LoadLibraryExW(wide.value().c_str(), nullptr,
                                    LOAD_WITH_ALTERED_SEARCH_PATH);
        }
        if (module != nullptr) {
            // FARPROC → 具体原型：用 memcpy 避免 -Wcast-function-type。
            FARPROC proc = GetProcAddress(module, "GetNewInf");
            GetNewInfFn get_new_inf = nullptr;
            static_assert(sizeof(get_new_inf) == sizeof(proc),
                          "function pointer size");
            std::memcpy(&get_new_inf, &proc, sizeof(get_new_inf));
            NativeLibInfo* info =
                get_new_inf != nullptr ? get_new_inf() : nullptr;
            if (info != nullptr &&
                readable_range(static_cast<std::uint32_t>(
                                   reinterpret_cast<std::uintptr_t>(info)),
                               sizeof(NativeLibInfo)) &&
                info->datatype_count > 0 &&
                type_index <
                    static_cast<std::uint32_t>(info->datatype_count) &&
                readable_range(
                    info->datatypes,
                    (static_cast<std::uint64_t>(type_index) + 1) *
                        sizeof(NativeDataTypeInfo))) {
                const auto* types = reinterpret_cast<const NativeDataTypeInfo*>(
                    static_cast<std::uintptr_t>(info->datatypes));
                const NativeDataTypeInfo& type = types[type_index];
                if (type.property_count > 0 &&
                    static_cast<std::uint32_t>(type.property_count) <= 4096u &&
                    readable_range(
                        type.properties,
                        static_cast<std::uint64_t>(
                            static_cast<std::uint32_t>(type.property_count)) *
                            20u)) {
                    const auto* items =
                        reinterpret_cast<const NativePropertyInfo*>(
                            static_cast<std::uintptr_t>(type.properties));
                    const std::uint32_t count = static_cast<std::uint32_t>(
                        type.property_count);
                    properties.reserve(count);
                    for (std::uint32_t i = 0; i < count; ++i) {
                        ControlPropertyInfo property;
                        property.name = read_gbk_cstring(items[i].name);
                        property.eg_name = read_gbk_cstring(items[i].eg_name);
                        property.flags =
                            static_cast<std::uint32_t>(
                                static_cast<std::uint16_t>(items[i].type)) |
                            (static_cast<std::uint32_t>(items[i].state) << 16);
                        properties.push_back(std::move(property));
                    }
                }
            }
        }
    }
    entries.emplace(std::move(key), properties);
    return properties;
}

std::vector<std::uint32_t> load_control_property_flags(
    std::string_view short_name, std::uint32_t type_index,
    std::uint32_t property_count) {
    if (property_count == 0) return {};
    const std::vector<ControlPropertyInfo> properties =
        load_control_properties(short_name, type_index);
    const std::size_t count =
        std::min<std::size_t>(property_count, properties.size());
    std::vector<std::uint32_t> flags;
    flags.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        flags.push_back(properties[i].flags);
    }
    return flags;
}

#else  // 64 位构建：无法加载 32 位支持库。

std::vector<ControlPropertyInfo> load_control_properties(
    std::string_view, std::uint32_t) {
    return {};
}

std::vector<std::uint32_t> load_control_property_flags(
    std::string_view, std::uint32_t, std::uint32_t) {
    return {};
}

#endif

}  // namespace ecxx::window::krnln
