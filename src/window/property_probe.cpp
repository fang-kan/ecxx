// ecxx — 支持库窗口单元设计期属性动态读/写探测层（实现）
//
// 结构偏移与导出名复用 src/libmeta/reader.cpp 的实测结论：
//   LIB_INFO=0x90，LIB_DATA_TYPE_INFO=56B（get_interface 在 +44），
//   LIB_PROPERTY_INFO=20B（type 在 +12），属性表前 8 项是固定属性。
// 本文件不修改 reader，只在需要时重新 LoadLibrary + GetNewInf 读取原始表；
// 模块句柄永不卸载，保证缓存的原始指针在进程内始终有效。
#include "window/property_probe.h"

#include "common/encoding.h"
#include "common/hex.h"
#include "libmeta/reader.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <chrono>
#include <csetjmp>
#include <cstddef>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>

namespace ecxx::window {

#if defined(_WIN64)

// 64 位构建无法在进程内加载 PE32 支持库；不编译 32 位实现（其结构/函数
// 指针偏移只在 x86 成立）。
common::Result<std::vector<ProbedProperty>> probe_read(
    std::string_view, std::uint32_t, std::span<const std::uint8_t>,
    ProbeTiming*, ProbeReadBlock*) {
    return common::Status::failure(
        "ecxx 当前为 64 位构建，无法在进程内加载 32 位 .fne；请使用 "
        "scripts/build.ps1 -Arch x86 重新构建");
}

common::Result<std::vector<std::uint8_t>> probe_write(
    std::string_view, std::uint32_t, std::span<const std::uint8_t>,
    std::span<const PropertyUpdate>, ProbeTiming*) {
    return common::Status::failure(
        "ecxx 当前为 64 位构建，无法在进程内加载 32 位 .fne；请使用 "
        "scripts/build.ps1 -Arch x86 重新构建");
}

bool probe_loader_exit_unsafe() noexcept { return false; }

#else  // 32 位：完整实现

namespace {

using common::Result;
using common::Status;

constexpr std::size_t kMaxStringBytes = 65536;
constexpr std::int32_t kMaxPropertyCount = 65536;
constexpr std::int32_t kMaxDataBytes = 256 * 1024 * 1024;
constexpr std::int32_t kMaxTypeCount = 100000;
constexpr std::uint32_t kLdtWinUnit = 1u << 6;

// UD_*（D:\e\sdk\delphi\e.pas，UNIT_PROPERTY::m_shtType）。
constexpr int ud_pick_spec_int = 1000;
constexpr int ud_int = 1001;
constexpr int ud_double = 1002;
constexpr int ud_bool = 1003;
constexpr int ud_date_time = 1004;
constexpr int ud_text = 1005;
constexpr int ud_pick_int = 1006;
constexpr int ud_pick_text = 1007;
constexpr int ud_edit_pick_text = 1008;
constexpr int ud_pic = 1009;
constexpr int ud_icon = 1010;
constexpr int ud_cursor = 1011;
constexpr int ud_music = 1012;
constexpr int ud_font = 1013;
constexpr int ud_color = 1014;
constexpr int ud_color_trans = 1015;
constexpr int ud_file_name = 1016;
constexpr int ud_color_back = 1017;
// 1018..1022 未在 e.pas 常量区出现，但探针实测 Label 的「数据源/数据列」
// 等即为此区间且为文本（docs/reference/window-property-probe.md §4；旧 SDK
// 把 ODBC 连接/查询文本定义为 1021/1022）。统一按文本解释。
constexpr int ud_text_extra_1018 = 1018;
constexpr int ud_text_extra_1019 = 1019;
constexpr int ud_text_extra_1020 = 1020;
constexpr int ud_odbc_connect_str = 1021;
constexpr int ud_odbc_select_str = 1022;
constexpr int ud_image_list = 1023;
constexpr int ud_customize = 1024;

std::atomic<bool> g_loader_exit_unsafe{false};

// ---------- 崩溃防护（库代码可能对坏入参抛访问冲突） ----------

thread_local std::jmp_buf g_guard_jmp;
thread_local volatile int g_guard_active = 0;

LONG CALLBACK guard_handler(EXCEPTION_POINTERS*) {
    if (g_guard_active != 0) {
        g_guard_active = 0;
        std::longjmp(g_guard_jmp, 1);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void ensure_guard_handler() {
    static std::once_flag once;
    std::call_once(once, [] {
        AddVectoredExceptionHandler(1, guard_handler);
    });
}

// 在 VEH 兜底下执行库调用；访问冲突返回 false（不杀进程）。
template <typename Fn>
bool guarded(Fn&& fn) {
    ensure_guard_handler();
    if (setjmp(g_guard_jmp) == 0) {
        g_guard_active = 1;
        fn();
        g_guard_active = 0;
        return true;
    }
    return false;
}

// ---------- 可读性检查（复用 reader 的 VirtualQuery 思路） ----------

struct RegionCache {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
};
thread_local RegionCache g_region;

bool readable_region_end(std::uint64_t address, std::uint64_t& end) {
    if (address >= g_region.begin && address < g_region.end) {
        end = g_region.end;
        return true;
    }
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(
                         static_cast<std::uintptr_t>(address)),
                     &info, sizeof info) == 0) {
        return false;
    }
    if (info.State != MEM_COMMIT ||
        (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) {
        return false;
    }
    const std::uint64_t base = static_cast<std::uint64_t>(
        reinterpret_cast<std::uintptr_t>(info.BaseAddress));
    const std::uint64_t region_end =
        base + static_cast<std::uint64_t>(info.RegionSize);
    if (region_end <= address) return false;
    g_region.begin = base;
    g_region.end = region_end;
    end = region_end;
    return true;
}

bool is_readable_range(std::uint32_t address, std::uint64_t bytes) {
    if (bytes == 0) return true;
    if (address == 0) return false;
    if (bytes > 0x7FFFFFFFull) return false;
    std::uint64_t current = address;
    if (current + bytes > 0x100000000ull) return false;
    std::uint64_t remaining = bytes;
    while (remaining > 0) {
        std::uint64_t end = 0;
        if (!readable_region_end(current, end)) return false;
        std::uint64_t step = end - current;
        if (step > remaining) step = remaining;
        current += step;
        remaining -= step;
    }
    return true;
}

template <typename T>
bool read_struct(std::uint32_t address, T& out) {
    if (!is_readable_range(address, sizeof(T))) return false;
    std::memcpy(&out,
                reinterpret_cast<const void*>(static_cast<std::uintptr_t>(address)),
                sizeof(T));
    return true;
}

// 读取有上限的 NUL 结尾原始字节串；不可读或找不到 NUL 时返回已读部分。
bool read_cstring(std::uint32_t address, std::size_t cap, std::string& out) {
    out.clear();
    if (address == 0 || cap == 0) return false;
    std::uint64_t current = address;
    std::size_t remaining = cap;
    while (remaining > 0) {
        std::uint64_t end = 0;
        if (!readable_region_end(current, end)) return false;
        std::size_t available = static_cast<std::size_t>(end - current);
        if (available > remaining) available = remaining;
        const char* start =
            reinterpret_cast<const char*>(static_cast<std::uintptr_t>(current));
        const void* found = std::memchr(start, 0, available);
        if (found != nullptr) {
            out.append(start,
                       static_cast<std::size_t>(
                           static_cast<const char*>(found) - start));
            return true;
        }
        out.append(start, available);
        current += available;
        remaining -= available;
    }
    return false;
}

std::string decode_gbk(std::string_view bytes) {
    if (bytes.empty()) return {};
    return common::gbk_to_utf8_lossy(bytes);
}

std::uint32_t read_u32(const std::uint8_t* p) {
    std::uint32_t value = 0;
    std::memcpy(&value, p, sizeof(value));
    return value;
}

std::int32_t read_i32(const std::uint8_t* p) {
    std::int32_t value = 0;
    std::memcpy(&value, p, sizeof(value));
    return value;
}

void write_u32(std::uint8_t* p, std::uint32_t value) {
    std::memcpy(p, &value, sizeof(value));
}

void write_i32(std::uint8_t* p, std::int32_t value) {
    std::memcpy(p, &value, sizeof(value));
}

// ---------- SDK 原始结构（与 reader.cpp 一致） ----------

#pragma pack(push, 4)
struct NativeDataTypeInfo {
    std::uint32_t name;
    std::uint32_t eg_name;
    std::uint32_t explain;
    std::int32_t cmd_count;
    std::uint32_t cmd_indices;
    std::uint32_t state;
    std::uint32_t unit_bmp_id;
    std::int32_t event_count;
    std::uint32_t events;
    std::int32_t property_count;
    std::uint32_t properties;
    std::uint32_t get_interface;
    std::int32_t element_count;
    std::uint32_t elements;
};
static_assert(sizeof(NativeDataTypeInfo) == 56, "LIB_DATA_TYPE_INFO=56B");
static_assert(offsetof(NativeDataTypeInfo, event_count) == 28,
              "type.event_count offset");
static_assert(offsetof(NativeDataTypeInfo, events) == 32,
              "type.events offset");
static_assert(offsetof(NativeDataTypeInfo, property_count) == 36,
              "type.property_count offset");
static_assert(offsetof(NativeDataTypeInfo, properties) == 40,
              "type.properties offset");
static_assert(offsetof(NativeDataTypeInfo, get_interface) == 44,
              "type.get_interface offset");

struct NativePropertyInfo {
    std::uint32_t name;
    std::uint32_t eg_name;
    std::uint32_t explain;
    std::int16_t type;
    std::uint16_t state;
    std::uint32_t pick;
};
static_assert(sizeof(NativePropertyInfo) == 20, "LIB_PROPERTY_INFO=20B");
static_assert(offsetof(NativePropertyInfo, type) == 12,
              "property.type offset");

struct NativeLibInfo {
    std::uint32_t format_version;
    std::uint32_t guid;
    std::int32_t major_version;
    std::int32_t minor_version;
    std::int32_t build_number;
    std::int32_t req_sys_major;
    std::int32_t req_sys_minor;
    std::int32_t req_krnl_major;
    std::int32_t req_krnl_minor;
    std::uint32_t name;
    std::int32_t language;
    std::uint32_t explain;
    std::uint32_t state;
    std::uint32_t author;
    std::uint32_t zip_code;
    std::uint32_t address;
    std::uint32_t photo;
    std::uint32_t fax;
    std::uint32_t email;
    std::uint32_t homepage;
    std::uint32_t other;
    std::int32_t datatype_count;
    std::uint32_t datatypes;
    std::int32_t category_count;
    std::uint32_t categories;
    std::int32_t cmd_count;
    std::uint32_t cmd_infos;
    std::uint32_t cmd_funcs;
    std::uint32_t run_addin_fn;
    std::uint32_t addin_info;
    std::uint32_t notify;
    std::uint32_t super_template;
    std::uint32_t super_template_info;
    std::int32_t const_count;
    std::uint32_t constants;
    std::uint32_t depend_files;
};
static_assert(sizeof(NativeLibInfo) == 0x90, "LIB_INFO=144B");
#pragma pack(pop)

// ---------- 接口函数类型（e.pas） ----------

using PfnCreateUnit = std::uint32_t(WINAPI*)(
    std::uint8_t* p_all_property_data, std::int32_t all_property_data_size,
    std::uint32_t dw_style, std::uint32_t h_parent_wnd, std::uint32_t u_id,
    std::uint32_t h_menu, std::int32_t x, std::int32_t y, std::int32_t cx,
    std::int32_t cy, std::uint32_t win_form_id, std::uint32_t unit_id,
    std::uint32_t h_design_wnd, std::int32_t in_design_mode);
using PfnGetAllPropertyData = std::uint32_t(WINAPI*)(std::uint32_t h_unit);
using PfnGetPropertyData = std::int32_t(WINAPI*)(std::uint32_t h_unit,
                                                 std::int32_t property_index,
                                                 void* property_value);
using PfnNotifyPropertyChanged = std::int32_t(WINAPI*)(
    std::uint32_t h_unit, std::int32_t property_index, void* property_value,
    void** tip_text);
using PfnGetInterface = void*(WINAPI*)(std::int32_t interface_no);
using PfnGetNewInf = const NativeLibInfo*(WINAPI*)();

// ---------- 类型缓存 ----------

struct LoadedType {
    HMODULE module = nullptr;
    NativeDataTypeInfo info{};
    std::vector<NativePropertyInfo> properties;
    std::uint32_t type_index = 0;
};

std::mutex g_probe_mutex;  // 串行化单元创建/读写/销毁；保护 g_cache
std::unordered_map<std::string, LoadedType> g_type_cache;
// 短名|type_index → 已加载类型（命中时跳过 locate_library 目录扫描）。
// 指向 g_type_cache 元素；unordered_map rehash 不失效元素指针。
std::unordered_map<std::string, const LoadedType*> g_type_lookup;

std::string ascii_lower_copy(std::string_view text) {
    std::string out(text);
    for (char& ch : out) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return out;
}

// 调用一次 GetNewInf，返回并缓存原始 LIB_DATA_TYPE_INFO 的拷贝与属性表。
common::Result<const LoadedType*> load_type_locked(
    std::string_view lib_short_name, std::uint32_t type_code) {
    const std::uint32_t ordinal = type_code & 0xFFFFu;
    if (ordinal == 0) {
        return Status::failure("类型码无效: 0x" +
                               common::format_hex_u32(type_code, 8) +
                               "（低 16 位为 0，无法得到类型序号）");
    }
    const std::uint32_t type_index = ordinal - 1u;

    const std::string lookup_key =
        ascii_lower_copy(lib_short_name) + "|" + std::to_string(type_index);
    const auto lookup_hit = g_type_lookup.find(lookup_key);
    if (lookup_hit != g_type_lookup.end()) return lookup_hit->second;

    auto located = libmeta::locate_library(lib_short_name);
    if (!located.ok()) return located.status();
    const std::string path = located.take();

    const std::string key =
        ascii_lower_copy(path) + "|" + std::to_string(type_index);
    const auto found = g_type_cache.find(key);
    if (found != g_type_cache.end()) {
        g_type_lookup.emplace(lookup_key, &found->second);
        return &found->second;
    }

    auto wide = common::utf8_to_wide(path);
    if (!wide.ok()) {
        return Status::failure("支持库路径不是合法 UTF-8: " + path);
    }
    HMODULE module = LoadLibraryExW(wide.value().c_str(), nullptr,
                                    LOAD_WITH_ALTERED_SEARCH_PATH);
    if (module == nullptr) {
        const DWORD error = GetLastError();
        if (error == ERROR_DLL_INIT_FAILED || error >= 0xC0000000ul) {
            g_loader_exit_unsafe.store(true, std::memory_order_relaxed);
        }
        return Status::failure("加载支持库失败: " + path + "（error " +
                               std::to_string(static_cast<unsigned long>(error)) +
                               "）");
    }
    FARPROC proc = GetProcAddress(module, "GetNewInf");
    if (proc == nullptr) {
        FreeLibrary(module);
        return Status::failure("支持库没有导出 GetNewInf: " + path);
    }
    PfnGetNewInf get_new_inf = nullptr;
    static_assert(sizeof(get_new_inf) == sizeof(proc),
                  "function pointer size mismatch");
    std::memcpy(&get_new_inf, &proc, sizeof(get_new_inf));
    const NativeLibInfo* raw_info = nullptr;
    if (!guarded([&] { raw_info = get_new_inf(); }) || raw_info == nullptr) {
        FreeLibrary(module);
        return Status::failure("GetNewInf 返回空指针或异常: " + path);
    }
    const std::uint32_t info_addr = static_cast<std::uint32_t>(
        reinterpret_cast<std::uintptr_t>(raw_info));
    NativeLibInfo native{};
    if (!read_struct(info_addr, native)) {
        FreeLibrary(module);
        return Status::failure("LIB_INFO 不可读: " + path);
    }
    if (native.datatype_count < 0 || native.datatype_count > kMaxTypeCount) {
        FreeLibrary(module);
        return Status::failure("类型数异常: " +
                               std::to_string(native.datatype_count) + "（" +
                               path + "）");
    }
    if (static_cast<std::int32_t>(type_index) >= native.datatype_count) {
        FreeLibrary(module);
        return Status::failure(
            "类型序号 " + std::to_string(type_index) + " 超出 " + path +
            " 的类型数 " + std::to_string(native.datatype_count));
    }
    const std::uint32_t type_addr =
        static_cast<std::uint32_t>(native.datatypes) +
        type_index * static_cast<std::uint32_t>(sizeof(NativeDataTypeInfo));
    NativeDataTypeInfo type_native{};
    if (!read_struct(type_addr, type_native)) {
        FreeLibrary(module);
        return Status::failure("LIB_DATA_TYPE_INFO 不可读: " + path);
    }
    if ((type_native.state & kLdtWinUnit) == 0) {
        FreeLibrary(module);
        return Status::failure("类型序号 " + std::to_string(type_index) +
                               " 不是窗口单元（无 LDT_WIN_UNIT）: " + path);
    }
    if (type_native.get_interface == 0) {
        FreeLibrary(module);
        return Status::failure("类型序号 " + std::to_string(type_index) +
                               " 的 m_pfnGetInterface 为空: " + path);
    }
    if (type_native.property_count < 0 ||
        type_native.property_count > kMaxPropertyCount) {
        FreeLibrary(module);
        return Status::failure("属性数异常: " +
                               std::to_string(type_native.property_count) +
                               "（" + path + "）");
    }
    LoadedType entry;
    entry.module = module;
    entry.info = type_native;
    entry.type_index = type_index;
    if (type_native.property_count > 0) {
        if (!is_readable_range(
                type_native.properties,
                static_cast<std::uint64_t>(type_native.property_count) *
                    sizeof(NativePropertyInfo))) {
            FreeLibrary(module);
            return Status::failure("属性表不可读: " + path);
        }
        entry.properties.resize(
            static_cast<std::size_t>(type_native.property_count));
        std::memcpy(entry.properties.data(),
                    reinterpret_cast<const void*>(
                        static_cast<std::uintptr_t>(type_native.properties)),
                    entry.properties.size() * sizeof(NativePropertyInfo));
    }
    // 模块永不卸载：缓存的原始指针在进程内始终有效（与 reader 一致）。
    const auto inserted = g_type_cache.emplace(key, std::move(entry));
    const LoadedType* cached = &inserted.first->second;
    g_type_lookup.emplace(lookup_key, cached);
    return cached;
}

// ---------- 宿主窗口 ----------

LRESULT CALLBACK host_proc(HWND hwnd, UINT message, WPARAM wparam,
                           LPARAM lparam) {
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

HWND host_window() {
    static HWND hwnd = nullptr;
    if (hwnd != nullptr && IsWindow(hwnd)) return hwnd;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = host_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"ecxx_winprop_host";
    RegisterClassExW(&wc);  // 已注册时返回失败，忽略。
    hwnd = CreateWindowExW(0, L"ecxx_winprop_host", L"ecxx_winprop", WS_POPUP, 0,
                           0, 400, 300, nullptr, nullptr,
                           GetModuleHandleW(nullptr), nullptr);
    return hwnd;
}

void drain_messages() {
    MSG msg;
    for (int i = 0; i < 64; ++i) {
        if (!PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) break;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

// 单元句柄 == CreateUnit 返回的 HWND（krnln/第三方实测均为子窗口）。
// 若无显式销毁接口，用 DestroyWindow 触发库的清理路径并排水消息。
void destroy_unit(std::uint32_t unit) {
    if (unit == 0) return;
    HWND hwnd = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(unit));
    if (IsWindow(hwnd)) {
        guarded([&] { DestroyWindow(hwnd); });
        drain_messages();
    }
}

struct UnitHandle {
    std::uint32_t unit = 0;
    ~UnitHandle() { destroy_unit(unit); }
    UnitHandle(const UnitHandle&) = delete;
    UnitHandle& operator=(const UnitHandle&) = delete;
    UnitHandle() = default;
};

// 取 4 个接口；缺少读写需要的接口时报错。
struct Interfaces {
    PfnCreateUnit create_unit = nullptr;
    PfnNotifyPropertyChanged notify = nullptr;
    PfnGetAllPropertyData get_all = nullptr;
    PfnGetPropertyData get_prop = nullptr;
};

common::Result<Interfaces> fetch_interfaces(const LoadedType& type) {
    PfnGetInterface getif = nullptr;
    static_assert(sizeof(getif) == sizeof(type.info.get_interface),
                  "interface pointer size mismatch");
    std::memcpy(&getif, &type.info.get_interface, sizeof(getif));
    if (getif == nullptr) {
        return Status::failure("m_pfnGetInterface 为空");
    }
    Interfaces iface;
    bool ok = guarded([&] {
        iface.create_unit = reinterpret_cast<PfnCreateUnit>(getif(1));
        iface.notify = reinterpret_cast<PfnNotifyPropertyChanged>(getif(4));
        iface.get_all = reinterpret_cast<PfnGetAllPropertyData>(getif(5));
        iface.get_prop = reinterpret_cast<PfnGetPropertyData>(getif(6));
    });
    if (!ok) return Status::failure("调用 m_pfnGetInterface 访问冲突");
    return iface;
}

// ---------- 建单元 / 取块 ----------

common::Result<std::uint32_t> create_unit(
    const Interfaces& iface, std::span<const std::uint8_t> block) {
    HWND host = host_window();
    if (host == nullptr) {
        return Status::failure("创建隐藏宿主窗口失败（error " +
                               std::to_string(
                                   static_cast<unsigned long>(GetLastError())) +
                               "）");
    }
    if (block.size() > static_cast<std::size_t>(
                          std::numeric_limits<std::int32_t>::max())) {
        return Status::failure("属性块过大: " + std::to_string(block.size()));
    }
    std::uint8_t* data = block.empty()
                             ? nullptr
                             : const_cast<std::uint8_t*>(block.data());
    const std::int32_t size = static_cast<std::int32_t>(block.size());
    std::uint32_t unit = 0;
    const bool ok = guarded([&] {
        unit = iface.create_unit(
            data, size, WS_CHILD,
            static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(host)),
            101, 0, 10, 10, 100, 30, 1, 101,
            static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(host)),
            1 /*ETrue: blInDesignMode*/);
    });
    if (!ok) return Status::failure("CreateUnit 访问冲突");
    if (unit == 0) return Status::failure("CreateUnit 返回 0（失败）");
    drain_messages();
    return unit;
}

common::Result<std::vector<std::uint8_t>> get_all_property_data(
    const Interfaces& iface, std::uint32_t unit) {
    if (iface.get_all == nullptr) {
        return Status::failure("类型没有 ITF_GET_ALL_PROPERTY_DATA(5)");
    }
    std::uint32_t handle = 0;
    const bool ok = guarded([&] { handle = iface.get_all(unit); });
    if (!ok) return Status::failure("GetAllPropertyData 访问冲突");
    if (handle == 0) return Status::failure("GetAllPropertyData 返回 0");
    HGLOBAL global = reinterpret_cast<HGLOBAL>(
        static_cast<std::uintptr_t>(handle));
    void* locked = GlobalLock(global);
    if (locked == nullptr) return Status::failure("GlobalLock 失败（属性块）");
    const SIZE_T size = GlobalSize(global);
    std::vector<std::uint8_t> out;
    if (size > 0) {
        out.assign(static_cast<const std::uint8_t*>(locked),
                   static_cast<const std::uint8_t*>(locked) + size);
    }
    GlobalUnlock(global);
    GlobalFree(global);  // 所有权归调用方
    return out;
}

// ---------- 按 UD 解释 / 编码属性值 ----------

common::Status interpret_value(int ud, const std::uint8_t* raw,
                               ProbedValue& out) {
    out = ProbedValue{};
    out.ud = static_cast<std::uint32_t>(ud);
    std::memcpy(out.raw8.data(), raw, out.raw8.size());
    switch (ud) {
        case ud_pick_spec_int:
        case ud_int:
        case ud_pick_int:
        case ud_cursor:
            out.kind = ProbedKind::kInt32;
            out.i32 = read_i32(raw);
            out.u32 = static_cast<std::uint32_t>(out.i32);
            return {};
        case ud_color:
        case ud_color_trans:
        case ud_color_back:
            out.kind = ProbedKind::kUInt32;
            out.u32 = read_u32(raw);
            out.i32 = static_cast<std::int32_t>(out.u32);
            return {};
        case ud_bool:
            out.kind = ProbedKind::kBool;
            out.boolean = read_i32(raw) != 0;
            out.i32 = out.boolean ? 1 : 0;
            return {};
        case ud_double: {
            // 双精度：f64 作解释值，raw8 保留精确位模式。
            out.kind = ProbedKind::kDouble;
            double value = 0.0;
            std::memcpy(&value, raw, sizeof(value));
            out.f64 = value;
            return {};
        }
        case ud_date_time:
            // 日期：两个 u32（低 4B 在前），只保留原始位模式（raw8）。
            out.kind = ProbedKind::kDate;
            return {};
        case ud_text:
        case ud_pick_text:
        case ud_edit_pick_text:
        case ud_file_name:
        case ud_text_extra_1018:
        case ud_text_extra_1019:
        case ud_text_extra_1020:
        case ud_odbc_connect_str:
        case ud_odbc_select_str: {
            out.kind = ProbedKind::kText;
            const std::uint32_t pointer = read_u32(raw);
            if (pointer != 0) {
                std::string bytes;
                (void)read_cstring(pointer, kMaxStringBytes, bytes);
                out.text = decode_gbk(bytes);
            }
            return {};
        }
        case ud_pic:
        case ud_icon:
        case ud_music:
        case ud_font:
        case ud_image_list:
        case ud_customize: {
            out.kind = ProbedKind::kBytes;
            const std::uint32_t pointer = read_u32(raw);
            const std::int32_t size = read_i32(raw + 4);
            if (pointer != 0 && size > 0 && size <= kMaxDataBytes &&
                is_readable_range(pointer, static_cast<std::uint64_t>(size))) {
                out.bytes.assign(
                    reinterpret_cast<const std::uint8_t*>(
                        static_cast<std::uintptr_t>(pointer)),
                    reinterpret_cast<const std::uint8_t*>(
                        static_cast<std::uintptr_t>(pointer)) +
                        size);
            }
            return {};
        }
        default:
            return Status::failure("不支持的 UD 类型 " + std::to_string(ud) +
                                   "（未定义 UNIT_PROPERTY_VALUE 解释）");
    }
}

// 把更新值编码进 16 字节 UNIT_PROPERTY_VALUE；临时缓冲由调用方保活。
common::Status encode_update(const PropertyUpdate& update, std::uint8_t* value,
                             std::string& gbk_store,
                             std::vector<std::uint8_t>& bytes_store) {
    switch (update.kind) {
        case PropertyUpdateKind::kInt32:
            write_i32(value, update.i32);
            return {};
        case PropertyUpdateKind::kUInt32:
            write_u32(value, update.u32);
            return {};
        case PropertyUpdateKind::kDouble:
        case PropertyUpdateKind::kDate:
            std::memcpy(value, update.raw8.data(), update.raw8.size());
            return {};
        case PropertyUpdateKind::kBool:
            write_i32(value, update.boolean ? 1 : 0);
            return {};
        case PropertyUpdateKind::kText: {
            auto gbk = common::utf8_to_gbk(update.text);
            if (!gbk.ok()) {
                return Status::failure("文本转 GBK 失败: " + gbk.status().to_string());
            }
            gbk_store = gbk.take();
            write_u32(value,
                      static_cast<std::uint32_t>(
                          reinterpret_cast<std::uintptr_t>(gbk_store.c_str())));
            return {};
        }
        case PropertyUpdateKind::kBytes: {
            bytes_store = update.bytes;
            write_u32(value,
                      static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(
                          bytes_store.empty() ? nullptr : bytes_store.data())));
            write_i32(value + 4, static_cast<std::int32_t>(bytes_store.size()));
            return {};
        }
    }
    return Status::failure("未知的属性更新种类");
}

// 读回校验：失败返回错误（明确写入未生效）。
common::Status verify_update(const PropertyUpdate& update,
                             const std::uint8_t* readback) {
    switch (update.kind) {
        case PropertyUpdateKind::kInt32:
            if (read_i32(readback) != update.i32) {
                return Status::failure("读回值不匹配（int32）");
            }
            return {};
        case PropertyUpdateKind::kUInt32:
            if (read_u32(readback) != update.u32) {
                return Status::failure("读回值不匹配（uint32）");
            }
            return {};
        case PropertyUpdateKind::kBool:
            if ((read_i32(readback) != 0) != update.boolean) {
                return Status::failure("读回值不匹配（bool）");
            }
            return {};
        case PropertyUpdateKind::kDouble:
        case PropertyUpdateKind::kDate:
            if (std::memcmp(readback, update.raw8.data(),
                            update.raw8.size()) != 0) {
                return Status::failure("读回值不匹配（8 字节）");
            }
            return {};
        case PropertyUpdateKind::kText: {
            const std::uint32_t pointer = read_u32(readback);
            std::string bytes;
            if (pointer != 0) {
                (void)read_cstring(pointer, kMaxStringBytes, bytes);
            }
            if (decode_gbk(bytes) != update.text) {
                return Status::failure("读回文本不匹配");
            }
            return {};
        }
        case PropertyUpdateKind::kBytes:
            // 复合值某些库会归一化，只要求 GetPropertyData 成功。
            return {};
    }
    return Status::failure("未知的属性更新种类");
}

}  // namespace

namespace {
using TraceClock = std::chrono::steady_clock;
double trace_ms(TraceClock::time_point from, TraceClock::time_point to) {
    return std::chrono::duration<double, std::milli>(to - from).count();
}
}  // namespace

common::Result<std::vector<ProbedProperty>> probe_read(
    std::string_view lib_short_name, std::uint32_t type_code,
    std::span<const std::uint8_t> block, ProbeTiming* timing,
    ProbeReadBlock* block_out) {
    const auto t_start = TraceClock::now();
    if (timing != nullptr) *timing = ProbeTiming{};
    std::lock_guard<std::mutex> lock(g_probe_mutex);
    auto loaded = load_type_locked(lib_short_name, type_code);
    if (timing != nullptr) {
        timing->load_type_ms = trace_ms(t_start, TraceClock::now());
    }
    if (!loaded.ok()) return loaded.status();
    const LoadedType& type = *loaded.value();
    const auto t_after_load = TraceClock::now();

    auto iface_result = fetch_interfaces(type);
    if (!iface_result.ok()) return iface_result.status();
    Interfaces& iface = iface_result.value();
    if (iface.create_unit == nullptr || iface.get_prop == nullptr) {
        return Status::failure(
            "类型缺少 ITF_CREATE_UNIT(1) 或 ITF_GET_PROPERTY_DATA(6)");
    }

    auto created = create_unit(iface, block);
    if (timing != nullptr) {
        timing->create_unit_ms = trace_ms(t_after_load, TraceClock::now());
    }
    if (!created.ok()) return created.status();
    UnitHandle handle;
    handle.unit = created.take();

    std::int32_t type_specific = type.info.property_count - 8;
    if (type_specific < 0) type_specific = 0;
    if (type_specific > type.info.property_count) type_specific = 0;
    if (static_cast<std::size_t>(type_specific) >
        type.properties.size()) {
        type_specific = static_cast<std::int32_t>(type.properties.size() - 8);
        if (type_specific < 0) type_specific = 0;
    }

    const auto t_props_start = TraceClock::now();
    std::vector<ProbedProperty> result;
    result.reserve(static_cast<std::size_t>(type_specific));
    for (std::int32_t index = 0; index < type_specific; ++index) {
        const NativePropertyInfo& prop =
            type.properties[static_cast<std::size_t>(index) + 8];
        // UD=0 是占位属性（libmeta 空名项，如 iext3 PageControl 的类型专属
        // 7/8/9…）。库对它们不写值，也没有可解释语义；若交给
        // interpret_value 会因“不支持的 UD 类型 0”导致整块探测失败。
        // 直接跳过，且不改变 index：后续 ProbedProperty.index 仍是真实的
        // 类型专属下标（libmeta 全表下标 = index + 8）。
        // 证据：docs/reference/window-probe-timeout-ud0.md。
        if (prop.type == 0) continue;
        alignas(8) std::uint8_t value[16] = {};
        std::int32_t ret = 0;
        const bool ok = guarded([&] { ret = iface.get_prop(handle.unit, index,
                                                           value); });
        if (!ok) {
            return Status::failure("GetPropertyData 访问冲突（属性 " +
                                   std::to_string(index) + "）");
        }
        if (ret == 0) {
            return Status::failure("GetPropertyData 失败（属性 " +
                                   std::to_string(index) + "，UD " +
                                   std::to_string(prop.type) + "）");
        }
        ProbedValue interpreted;
        const common::Status status =
            interpret_value(prop.type, value, interpreted);
        if (!status.ok()) {
            return Status::failure(
                status.message() + "（属性 " + std::to_string(index) + "）");
        }
        result.push_back(ProbedProperty{
            static_cast<std::uint32_t>(index), std::move(interpreted)});
    }
    if (timing != nullptr) {
        timing->props_ms = trace_ms(t_props_start, TraceClock::now());
    }
    if (block_out != nullptr) {
        const auto t_block_start = TraceClock::now();
        *block_out = ProbeReadBlock{};
        if (iface.get_all != nullptr) {
            auto block_result = get_all_property_data(iface, handle.unit);
            if (block_result.ok()) {
                block_out->ok = true;
                block_out->bytes = block_result.take();
            }
        }
        if (timing != nullptr) {
            timing->get_all_ms = trace_ms(t_block_start, TraceClock::now());
        }
    }
    {
        const auto t_destroy_start = TraceClock::now();
        destroy_unit(handle.unit);
        handle.unit = 0;
        if (timing != nullptr) {
            timing->destroy_ms =
                trace_ms(t_destroy_start, TraceClock::now());
        }
    }
    if (timing != nullptr) {
        timing->total_ms = trace_ms(t_start, TraceClock::now());
    }
    return result;
}

common::Result<std::vector<std::uint8_t>> probe_write(
    std::string_view lib_short_name, std::uint32_t type_code,
    std::span<const std::uint8_t> base_block,
    std::span<const PropertyUpdate> updates, ProbeTiming* timing) {
    const auto t_start = TraceClock::now();
    if (timing != nullptr) *timing = ProbeTiming{};
    std::lock_guard<std::mutex> lock(g_probe_mutex);
    auto loaded = load_type_locked(lib_short_name, type_code);
    if (timing != nullptr) {
        timing->load_type_ms = trace_ms(t_start, TraceClock::now());
    }
    if (!loaded.ok()) return loaded.status();
    const LoadedType& type = *loaded.value();
    const auto t_after_load = TraceClock::now();

    auto iface_result = fetch_interfaces(type);
    if (!iface_result.ok()) return iface_result.status();
    Interfaces& iface = iface_result.value();
    if (iface.create_unit == nullptr || iface.get_prop == nullptr ||
        iface.get_all == nullptr) {
        return Status::failure(
            "类型缺少 ITF_CREATE_UNIT(1)/ITF_GET_ALL_PROPERTY_DATA(5)/"
            "ITF_GET_PROPERTY_DATA(6)");
    }

    auto created = create_unit(iface, base_block);
    if (timing != nullptr) {
        timing->create_unit_ms = trace_ms(t_after_load, TraceClock::now());
    }
    if (!created.ok()) return created.status();
    UnitHandle handle;
    handle.unit = created.take();

    std::int32_t type_specific = type.info.property_count - 8;
    if (type_specific < 0) type_specific = 0;
    if (static_cast<std::size_t>(type_specific) >
        type.properties.size()) {
        type_specific = static_cast<std::int32_t>(type.properties.size() - 8);
        if (type_specific < 0) type_specific = 0;
    }

    const auto t_updates_start = TraceClock::now();
    if (!updates.empty() && iface.notify == nullptr) {
        return Status::failure("类型缺少 ITF_NOTIFY_PROPERTY_CHANGED(4)");
    }
    for (const PropertyUpdate& update : updates) {
        if (update.property_index >= static_cast<std::uint32_t>(type_specific)) {
            return Status::failure(
                "属性下标 " + std::to_string(update.property_index) +
                " 越界（类型专属属性数 " + std::to_string(type_specific) +
                "）");
        }
        alignas(8) std::uint8_t value[16] = {};
        std::string gbk_store;
        std::vector<std::uint8_t> bytes_store;
        const common::Status encoded =
            encode_update(update, value, gbk_store, bytes_store);
        if (!encoded.ok()) return encoded;
        // NotifyPropertyChanged 返回值恒为 0，不作失败标志。
        const bool called = guarded([&] {
            (void)iface.notify(handle.unit,
                               static_cast<std::int32_t>(update.property_index),
                               value, nullptr);
        });
        if (!called) {
            return Status::failure("NotifyPropertyChanged 访问冲突（属性 " +
                                   std::to_string(update.property_index) +
                                   "）");
        }
        alignas(8) std::uint8_t readback[16] = {};
        std::int32_t ret = 0;
        const bool verified = guarded([&] {
            ret = iface.get_prop(handle.unit,
                                 static_cast<std::int32_t>(update.property_index),
                                 readback);
        });
        if (!verified) {
            return Status::failure("GetPropertyData 读回访问冲突（属性 " +
                                   std::to_string(update.property_index) +
                                   "）");
        }
        if (ret == 0) {
            return Status::failure("GetPropertyData 读回失败（属性 " +
                                   std::to_string(update.property_index) +
                                   "）");
        }
        const common::Status matched = verify_update(update, readback);
        if (!matched.ok()) {
            return Status::failure(matched.message() + "（属性 " +
                                   std::to_string(update.property_index) +
                                   "）");
        }
    }
    if (timing != nullptr) {
        timing->props_ms = trace_ms(t_updates_start, TraceClock::now());
    }
    const auto t_get_all_start = TraceClock::now();
    auto result = get_all_property_data(iface, handle.unit);
    if (timing != nullptr) {
        timing->get_all_ms = trace_ms(t_get_all_start, TraceClock::now());
    }
    {
        const auto t_destroy_start = TraceClock::now();
        destroy_unit(handle.unit);
        handle.unit = 0;
        if (timing != nullptr) {
            timing->destroy_ms =
                trace_ms(t_destroy_start, TraceClock::now());
        }
    }
    if (timing != nullptr) {
        timing->total_ms = trace_ms(t_start, TraceClock::now());
    }
    return result;
}

bool probe_loader_exit_unsafe() noexcept {
    return g_loader_exit_unsafe.load(std::memory_order_relaxed);
}

#endif  // _WIN64

}  // namespace ecxx::window
