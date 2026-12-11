// ecxx — 支持库元数据按需读取（W7a1）
#include "libmeta/reader.h"

#include "libmeta/native_info.h"

#include "common/encoding.h"
#include "common/file_io.h"
#include "common/library_env.h"
#include "common/text_util.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <cctype>
#include <cstddef>
#include <csetjmp>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ecxx::libmeta {
namespace {

using common::Result;
using common::Status;
using native::NativeDataTypeInfo;
using native::NativeLibInfo;
using native::NativePropertyInfo;

constexpr std::size_t kMaxStringBytes = 65536;
constexpr std::int32_t kMaxCommandCount = 1000000;
constexpr std::int32_t kMaxTypeCount = 100000;
constexpr std::int32_t kMaxConstantCount = 1000000;
constexpr std::int32_t kMaxArgCount = 4096;
constexpr std::int32_t kMaxCmdIndices = 100000;
constexpr std::int32_t kMaxCategoryCount = 65536;
constexpr std::int32_t kMaxElementCount = 65536;
constexpr std::int32_t kMaxEventCount = 4096;
constexpr std::int32_t kMaxPropertyCount = 65536;
constexpr std::uint32_t kDataTypeText = 0x80000004u;

// ---------- 路径与文件系统 ----------

bool ends_with_ci(std::string_view text, std::string_view suffix) {
    if (text.size() < suffix.size()) return false;
    return common::ascii_lower_copy(text.substr(text.size() - suffix.size())) ==
           common::ascii_lower_copy(suffix);
}

std::string trim_ascii(std::string_view text) {
    return common::trim_ascii_copy(text, common::TrimAscii::kControlOrQuote);
}

std::string win32_error_text(DWORD error) {
    LPWSTR buffer = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
            FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, error, 0, reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    std::string text;
    if (length > 0 && buffer != nullptr) {
        auto converted = common::wide_to_utf8(std::wstring_view(buffer, length));
        if (converted.ok()) text = converted.take();
        LocalFree(buffer);
    }
    while (!text.empty()) {
        const char last = text.back();
        if (last != '\r' && last != '\n' && last != ' ' && last != '\t') break;
        text.pop_back();
    }
    if (text.empty()) {
        text = "Windows error ";
        text += std::to_string(static_cast<unsigned long>(error));
    }
    return text;
}

struct FileStamp {
    bool ok = false;
    std::uint64_t size = 0;
    std::uint64_t mtime = 0;
};

FileStamp file_stamp(std::string_view utf8_path) {
    FileStamp stamp;
    auto wide = common::utf8_to_wide(utf8_path);
    if (!wide.ok()) return stamp;
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (GetFileAttributesExW(wide.value().c_str(), GetFileExInfoStandard,
                             &data) == 0) {
        return stamp;
    }
    if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) return stamp;
    stamp.size = (static_cast<std::uint64_t>(data.nFileSizeHigh) << 32) |
                 static_cast<std::uint64_t>(data.nFileSizeLow);
    stamp.mtime = (static_cast<std::uint64_t>(data.ftLastWriteTime.dwHighDateTime)
                   << 32) |
                  static_cast<std::uint64_t>(data.ftLastWriteTime.dwLowDateTime);
    stamp.ok = true;
    return stamp;
}

Result<std::string> absolute_path(std::string_view utf8_path) {
    auto wide = common::utf8_to_wide(utf8_path);
    if (!wide.ok()) {
        return Status::failure("路径不是合法 UTF-8: " + std::string(utf8_path));
    }
    const DWORD required =
        GetFullPathNameW(wide.value().c_str(), 0, nullptr, nullptr);
    if (required == 0) {
        return Status::failure("GetFullPathNameW 失败: " + std::string(utf8_path));
    }
    std::wstring buffer(required, L'\0');
    const DWORD written = GetFullPathNameW(wide.value().c_str(), required,
                                           buffer.data(), nullptr);
    if (written == 0 || written >= required) {
        return Status::failure("GetFullPathNameW 失败: " + std::string(utf8_path));
    }
    buffer.resize(written);
    auto utf8 = common::wide_to_utf8(buffer);
    if (!utf8.ok()) {
        return Status::failure("规范化路径失败: " + std::string(utf8_path));
    }
    return utf8.take();
}

std::string strip_library_extension(std::string_view name) {
    if (ends_with_ci(name, ".fne") || ends_with_ci(name, ".fnr")) {
        return std::string(name.substr(0, name.size() - 4));
    }
    return std::string(name);
}

}  // namespace

Result<std::string> locate_library(std::string_view name_or_path,
                                   std::string_view project_dir) {
    const std::string text = trim_ascii(name_or_path);
    if (text.empty()) {
        return Status::failure("支持库名为空");
    }

    // 1) 已存在的文件（绝对/相对路径均可）。
    if (file_stamp(text).ok) return absolute_path(text);

    // 2) 明显是路径：只按该路径（及其 .fne/.fnr 变体）查找，不搜索库目录。
    const bool path_like = text.find_first_of("\\/") != std::string::npos ||
                           (text.size() >= 2 && text[1] == ':');
    if (path_like) {
        std::vector<std::string> candidates;
        candidates.push_back(text);
        if (ends_with_ci(text, ".fne") || ends_with_ci(text, ".fnr")) {
            candidates.push_back(
                text.substr(0, text.size() - 4) +
                (ends_with_ci(text, ".fne") ? ".fnr" : ".fne"));
        } else {
            candidates.push_back(text + ".fne");
            candidates.push_back(text + ".fnr");
        }
        for (const std::string& candidate : candidates) {
            if (file_stamp(candidate).ok) return absolute_path(candidate);
        }
        return Status::failure("找不到支持库文件: " + text +
                               "（直接路径及其 .fne/.fnr 均不存在）");
    }

    // 3) 短名：ET_LIB_DIR → 工程配置目录 → E 根派生（--e-home/
    //    ECXX_E_HOME → 注册表 → ecxx.exe 目录）→ D:\e\lib → C:\e\lib。
    const std::string short_name = strip_library_extension(text);
    if (short_name.empty()) {
        return Status::failure("支持库短名为空: " + text);
    }
    const std::vector<std::string> dirs =
        common::support_library_dirs(project_dir);

    std::string searched;
    for (const std::string& dir : dirs) {
        if (!searched.empty()) searched += "; ";
        searched += dir;
        for (const char* extension : {".fne", ".fnr"}) {
            const std::string candidate =
                common::path_join(dir, short_name + extension);
            if (file_stamp(candidate).ok) return absolute_path(candidate);
        }
    }
    return Status::failure(
        "找不到支持库 \"" + short_name +
        "\"（优先 .fne，其次 .fnr）。已搜索: " + searched +
        "；可用 ET_LIB_DIR 环境变量追加目录，或使用 --e-home <目录> / "
        "ECXX_E_HOME 指定易语言安装根");
}

// 见 reader.h：DLL 初始化失败后进程不能再走正常退出路径。
namespace {
std::atomic<bool> g_loader_exit_unsafe{false};
}  // namespace

bool loader_exit_unsafe() noexcept {
    return g_loader_exit_unsafe.load(std::memory_order_relaxed);
}

#if defined(_WIN64)

// 64 位构建无法在进程内加载 PE32 支持库。
Result<std::shared_ptr<const LibraryInfo>> load_library(
    std::string_view name_or_path, const LoadOptions& options) {
    (void)name_or_path;
    (void)options;
    return Status::failure(
        "ecxx 当前为 64 位构建（sizeof(void*)=" +
        std::to_string(sizeof(void*)) +
        "），无法在进程内加载 32 位 .fne/.fnr；请使用 "
        "scripts/build.ps1 -Arch x86 重新构建");
}

CacheStats cache_stats() { return {}; }

// 64 位构建不能读取 32 位库映像内的 m_szzPickStr；保持空结果，
// 其余元数据字段（已经过进程内解析/缓存）不受影响。
const std::vector<std::string>& property_pick_texts(
    const DataTypePropertyInfo& property) {
    (void)property;
    static const std::vector<std::string> kEmpty;
    return kEmpty;
}

#else  // 32 位：完整读取实现

namespace {

static_assert(sizeof(void*) == 4, "libmeta reader requires a 32-bit build");

// ---- SDK 结构（D:\e\sdk\cpp\elib\lib2.h；指针按 32 位整数读取） ----

struct NativeArgInfo {
    std::uint32_t name;
    std::uint32_t explain;
    std::int16_t bitmap_index;
    std::int16_t bitmap_count;
    std::uint32_t type;
    std::int32_t default_value;
    std::uint32_t state;
};
static_assert(sizeof(NativeArgInfo) == 24, "ARG_INFO must be 24 bytes");
static_assert(offsetof(NativeArgInfo, type) == 12, "ARG_INFO.type offset");
static_assert(offsetof(NativeArgInfo, state) == 20, "ARG_INFO.state offset");

struct NativeCmdInfo {
    std::uint32_t name;
    std::uint32_t eg_name;
    std::uint32_t explain;
    std::int16_t category;
    std::uint16_t state;
    std::uint32_t ret_type;
    std::uint16_t reserved;
    std::int16_t user_level;
    std::int16_t bitmap_index;
    std::int16_t bitmap_count;
    std::int32_t arg_count;
    std::uint32_t args;
};
static_assert(sizeof(NativeCmdInfo) == 36, "CMD_INFO must be 36 bytes");
static_assert(offsetof(NativeCmdInfo, state) == 14, "CMD_INFO.state offset");
static_assert(offsetof(NativeCmdInfo, reserved) == 20, "CMD_INFO.reserved offset");
static_assert(offsetof(NativeCmdInfo, arg_count) == 28, "CMD_INFO.arg_count offset");

// LIB_DATA_TYPE_ELEMENT（lib2.h，28B）：元素型对象的数据成员。
struct NativeDataTypeElementInfo {
    std::uint32_t type;
    std::uint32_t ary_spec;
    std::uint32_t name;
    std::uint32_t eg_name;
    std::uint32_t explain;
    std::uint32_t state;
    std::int32_t default_value;
};
static_assert(sizeof(NativeDataTypeElementInfo) == 28,
              "LIB_DATA_TYPE_ELEMENT must be 28 bytes");
static_assert(offsetof(NativeDataTypeElementInfo, state) == 20,
              "element.state offset");
static_assert(offsetof(NativeDataTypeElementInfo, default_value) == 24,
              "element.default_value offset");

// EVENT_INFO（lib2.h，20B，3.2 之前）与 EVENT_INFO2（24B，末尾多
// m_dtRetDataType）。LIB_DATA_TYPE_INFO::m_pEventBegin 声明为
// PEVENT_INFO2，但本机 krnln 5.7 实际给的仍是 EVENT_INFO（state 无
// EV_IS_VER2 位）；必须按 state bit31 动态判长，否则事件名错位。
struct NativeEventInfo {
    std::uint32_t name;
    std::uint32_t explain;
    std::uint32_t state;
    std::int32_t arg_count;
    std::uint32_t arg_info;
};
static_assert(sizeof(NativeEventInfo) == 20,
              "EVENT_INFO must be 20 bytes");
static_assert(offsetof(NativeEventInfo, state) == 8,
              "event.state offset");
static_assert(offsetof(NativeEventInfo, arg_count) == 12,
              "event.arg_count offset");

struct NativeEventInfo2 {
    std::uint32_t name;
    std::uint32_t explain;
    std::uint32_t state;
    std::int32_t arg_count;
    std::uint32_t arg_info;
    std::uint32_t ret_type;
};
static_assert(sizeof(NativeEventInfo2) == 24,
              "EVENT_INFO2 must be 24 bytes");

constexpr std::uint32_t kEventIsVersion2 = 1u << 31;

struct NativeConstInfo {
    std::uint32_t name;
    std::uint32_t eg_name;
    std::uint32_t explain;
    std::int16_t layout;
    std::int16_t type;
    std::uint32_t text;
    std::uint32_t padding;
    double value;
};
static_assert(sizeof(NativeConstInfo) == 32, "LIB_CONST_INFO must be 32 bytes");
static_assert(offsetof(NativeConstInfo, layout) == 12, "const.layout offset");
static_assert(offsetof(NativeConstInfo, value) == 24, "const.value offset");

// ---- 安全读取 ----

bool region_readable(const MEMORY_BASIC_INFORMATION& info) {
    return info.State == MEM_COMMIT &&
           (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) == 0;
}

// 支持库的字符串/数组集中在模块的几个区域里；缓存最近一次可读区域，
// 避免每个串都调用 VirtualQuery（首次加载性能预算 <20ms）。
struct ReadableRegionCache {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
};

thread_local ReadableRegionCache g_region_cache;

bool readable_region_end(std::uint64_t address, std::uint64_t& end) {
    if (address >= g_region_cache.begin && address < g_region_cache.end) {
        end = g_region_cache.end;
        return true;
    }
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(
            reinterpret_cast<LPCVOID>(static_cast<std::uintptr_t>(address)),
            &info, sizeof info) == 0) {
        return false;
    }
    if (!region_readable(info)) return false;
    const std::uint64_t base = static_cast<std::uint64_t>(
        reinterpret_cast<std::uintptr_t>(info.BaseAddress));
    const std::uint64_t region_end =
        base + static_cast<std::uint64_t>(info.RegionSize);
    if (region_end <= address) return false;
    g_region_cache.begin = base;
    g_region_cache.end = region_end;
    end = region_end;
    return true;
}

// [address, address+bytes) 是否全部可读；跨越区域时逐段 VirtualQuery。
bool is_readable_range(std::uint32_t address, std::uint64_t bytes) {
    if (bytes == 0) return true;
    if (address == 0) return false;
    if (bytes > 0x7FFFFFFFull) return false;
    std::uint64_t current = address;
    const std::uint64_t limit = 0x100000000ull;
    if (current + bytes > limit) return false;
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

// 读取有上限的 NUL 结尾 C 串；找不到 NUL 或不可读时返回已读部分。
bool read_cstring_bytes(std::uint32_t address, std::size_t cap,
                        std::string& out) {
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
    auto strict = common::gbk_to_utf8(bytes);
    if (strict.ok()) return strict.take();
    // 第三方库可能带非法 GBK 字节：退回系统替换模式，避免整个库解析失败。
    const int length = static_cast<int>(bytes.size());
    const int wide_length =
        MultiByteToWideChar(936, 0, bytes.data(), length, nullptr, 0);
    if (wide_length <= 0) return {};
    std::wstring wide(static_cast<std::size_t>(wide_length), L'\0');
    if (MultiByteToWideChar(936, 0, bytes.data(), length, wide.data(),
                            wide_length) != wide_length) {
        return {};
    }
    auto utf8 = common::wide_to_utf8(wide);
    return utf8.ok() ? utf8.take() : std::string();
}

// 读取原始 GBK 字节；整个库的字符串稍后一次性 GBK→UTF-8（见
// decode_library_strings），避免每个串四次 Win32 转换调用。
std::string read_native_string(std::uint32_t address,
                               std::size_t cap = kMaxStringBytes) {
    if (address == 0) return {};
    std::string bytes;
    (void)read_cstring_bytes(address, cap, bytes);
    return bytes;
}

Status check_count(std::int32_t count, std::int32_t limit, const char* what) {
    if (count < 0) {
        return Status::failure(std::string(what) + "为负数: " +
                               std::to_string(count));
    }
    if (count > limit) {
        return Status::failure(std::string(what) + "异常大: " +
                               std::to_string(count));
    }
    return {};
}

bool array_readable(std::uint32_t address, std::int32_t count,
                    std::size_t element_size) {
    return is_readable_range(
        address, static_cast<std::uint64_t>(count) * element_size);
}

Status parse_categories(const NativeLibInfo& raw, LibraryInfo& out) {
    if (auto status = check_count(raw.category_count, kMaxCategoryCount, "类别数");
        !status.ok()) {
        return status;
    }
    if (raw.category_count == 0) return {};
    if (!is_readable_range(raw.categories, 1)) {
        return Status::failure("类别表指针不可读");
    }
    std::uint64_t offset = 0;
    for (std::int32_t i = 0; i < raw.category_count; ++i) {
        const std::uint64_t address = static_cast<std::uint64_t>(raw.categories) + offset;
        if (address > 0xFFFFFFFFull) {
            return Status::failure("类别表偏移溢出（index " +
                                   std::to_string(i) + "）");
        }
        std::string bytes;
        if (!read_cstring_bytes(static_cast<std::uint32_t>(address),
                                kMaxStringBytes, bytes)) {
            return Status::failure("类别名 #" + std::to_string(i) +
                                   " 不可读或缺少结尾 NUL");
        }
        offset += bytes.size() + 1;
        CategoryInfo category;
        category.index = i + 1;
        category.raw = std::move(bytes);  // 原始 GBK，稍后统一转换
        bool digits = category.raw.size() >= 4;
        std::int32_t order = 0;
        for (std::size_t d = 0; digits && d < 4; ++d) {
            const char ch = category.raw[d];
            if (ch < '0' || ch > '9') {
                digits = false;
                break;
            }
            order = order * 10 + (ch - '0');
        }
        if (digits) {
            category.display_order = order;
            category.name = category.raw.substr(4);
        } else {
            category.display_order = category.index;
            category.name = category.raw;
        }
        out.categories.push_back(std::move(category));
    }
    return {};
}

Status parse_types(const NativeLibInfo& raw, LibraryInfo& out) {
    if (auto status = check_count(raw.datatype_count, kMaxTypeCount, "类型数");
        !status.ok()) {
        return status;
    }
    if (raw.datatype_count == 0) return {};
    if (!array_readable(raw.datatypes, raw.datatype_count,
                        sizeof(NativeDataTypeInfo))) {
        return Status::failure("类型表不可读（count=" +
                               std::to_string(raw.datatype_count) + "）");
    }
    std::vector<NativeDataTypeInfo> natives(
        static_cast<std::size_t>(raw.datatype_count));
    std::memcpy(natives.data(),
                reinterpret_cast<const void*>(
                    static_cast<std::uintptr_t>(raw.datatypes)),
                natives.size() * sizeof(NativeDataTypeInfo));
    out.types.reserve(natives.size());
    for (std::int32_t i = 0; i < raw.datatype_count; ++i) {
        const NativeDataTypeInfo& native = natives[static_cast<std::size_t>(i)];
        if (auto status = check_count(native.cmd_count, kMaxCmdIndices,
                                      "类型成员命令数");
            !status.ok()) {
            return status;
        }
        DataTypeInfo type;
        type.index = static_cast<std::uint32_t>(i);
        type.name = read_native_string(native.name);
        type.eg_name = read_native_string(native.eg_name);
        type.explain = read_native_string(native.explain);
        type.cmd_count = native.cmd_count;
        type.state = native.state;
        type.unit_bmp_id = native.unit_bmp_id;
        type.event_count = native.event_count;
        type.property_count = native.property_count;
        type.has_interface = native.get_interface != 0;
        type.element_count = native.element_count;
        if (native.cmd_count > 0) {
            if (!array_readable(native.cmd_indices, native.cmd_count,
                                sizeof(std::uint32_t))) {
                return Status::failure("类型 #" + std::to_string(i) +
                                       " 的成员命令下标表不可读");
            }
            type.cmd_indices.resize(
                static_cast<std::size_t>(native.cmd_count));
            std::memcpy(type.cmd_indices.data(),
                        reinterpret_cast<const void*>(
                            static_cast<std::uintptr_t>(native.cmd_indices)),
                        static_cast<std::size_t>(native.cmd_count) *
                            sizeof(std::uint32_t));
        }
        if (auto status = check_count(native.element_count, kMaxElementCount,
                                      "类型元素数");
            !status.ok()) {
            return status;
        }
        if (native.element_count > 0) {
            if (!array_readable(native.elements, native.element_count,
                                sizeof(NativeDataTypeElementInfo))) {
                return Status::failure(
                    "类型 #" + std::to_string(i) + " 的元素表不可读");
            }
            std::vector<NativeDataTypeElementInfo> elements(
                static_cast<std::size_t>(native.element_count));
            std::memcpy(
                elements.data(),
                reinterpret_cast<const void*>(
                    static_cast<std::uintptr_t>(native.elements)),
                elements.size() * sizeof(NativeDataTypeElementInfo));
            type.elements.reserve(elements.size());
            for (std::size_t e = 0; e < elements.size(); ++e) {
                const NativeDataTypeElementInfo& native_element = elements[e];
                DataTypeElementInfo element;
                element.index = static_cast<std::uint32_t>(e);
                element.name = read_native_string(native_element.name);
                element.eg_name = read_native_string(native_element.eg_name);
                element.explain = read_native_string(native_element.explain);
                element.type = native_element.type;
                element.is_array = native_element.ary_spec != 0;
                element.state = native_element.state;
                element.default_value = native_element.default_value;
                if (element.type == kDataTypeText &&
                    element.has_default() &&
                    native_element.default_value != 0) {
                    element.default_text = read_native_string(
                        static_cast<std::uint32_t>(
                            native_element.default_value));
                }
                type.elements.push_back(std::move(element));
            }
        }
        if (auto status = check_count(native.property_count, kMaxPropertyCount,
                                      "类型属性数");
            !status.ok()) {
            return status;
        }
        if (native.property_count > 0) {
            if (!array_readable(native.properties, native.property_count,
                                sizeof(NativePropertyInfo))) {
                return Status::failure(
                    "类型 #" + std::to_string(i) + " 的属性表不可读");
            }
            std::vector<NativePropertyInfo> properties(
                static_cast<std::size_t>(native.property_count));
            std::memcpy(
                properties.data(),
                reinterpret_cast<const void*>(
                    static_cast<std::uintptr_t>(native.properties)),
                properties.size() * sizeof(NativePropertyInfo));
            type.properties.reserve(properties.size());
            for (std::size_t p = 0; p < properties.size(); ++p) {
                const NativePropertyInfo& native_property = properties[p];
                DataTypePropertyInfo property;
                property.index = static_cast<std::uint32_t>(p);
                property.name = read_native_string(native_property.name);
                property.eg_name =
                    read_native_string(native_property.eg_name);
                property.explain =
                    read_native_string(native_property.explain);
                property.ud_type = static_cast<std::uint16_t>(
                    native_property.type);
                property.state = native_property.state;
                property.pick = native_property.pick;
                type.properties.push_back(std::move(property));
            }
        }
        if (auto status = check_count(native.event_count, kMaxEventCount,
                                      "类型事件数");
            !status.ok()) {
            return status;
        }
        if (native.event_count > 0) {
            if (!array_readable(native.events, 1,
                                sizeof(NativeEventInfo))) {
                return Status::failure(
                    "类型 #" + std::to_string(i) + " 的事件表不可读");
            }
            NativeEventInfo first{};
            std::memcpy(&first,
                        reinterpret_cast<const void*>(
                            static_cast<std::uintptr_t>(native.events)),
                        sizeof(first));
            const bool version2 = (first.state & kEventIsVersion2) != 0;
            const std::size_t stride = version2 ? sizeof(NativeEventInfo2)
                                                : sizeof(NativeEventInfo);
            if (!array_readable(native.events, native.event_count, stride)) {
                return Status::failure(
                    "类型 #" + std::to_string(i) + " 的事件表不可读");
            }
            std::vector<std::uint8_t> raw(
                static_cast<std::size_t>(native.event_count) * stride);
            std::memcpy(raw.data(),
                        reinterpret_cast<const void*>(
                            static_cast<std::uintptr_t>(native.events)),
                        raw.size());
            type.events.reserve(
                static_cast<std::size_t>(native.event_count));
            for (std::int32_t e = 0; e < native.event_count; ++e) {
                NativeEventInfo native_event{};
                std::memcpy(&native_event,
                            raw.data() + static_cast<std::size_t>(e) * stride,
                            sizeof(native_event));
                EventInfo event;
                event.index = static_cast<std::uint32_t>(e);
                event.name = read_native_string(native_event.name);
                event.explain = read_native_string(native_event.explain);
                event.state = native_event.state;
                event.arg_count = native_event.arg_count;
                if (version2) {
                    NativeEventInfo2 extended{};
                    std::memcpy(
                        &extended,
                        raw.data() + static_cast<std::size_t>(e) * stride,
                        sizeof(extended));
                    event.ret_type = extended.ret_type;
                }
                type.events.push_back(std::move(event));
            }
        }
        out.types.push_back(std::move(type));
    }
    return {};
}

Status parse_commands(const NativeLibInfo& raw, LibraryInfo& out) {
    if (auto status = check_count(raw.cmd_count, kMaxCommandCount, "命令数");
        !status.ok()) {
        return status;
    }
    if (raw.cmd_count == 0) return {};
    if (!array_readable(raw.cmd_infos, raw.cmd_count, sizeof(NativeCmdInfo))) {
        return Status::failure("命令表不可读（count=" +
                               std::to_string(raw.cmd_count) + "）");
    }
    std::vector<std::uint32_t> funcs;
    if (raw.cmd_funcs != 0) {
        if (!array_readable(raw.cmd_funcs, raw.cmd_count,
                            sizeof(std::uint32_t))) {
            return Status::failure("命令函数表不可读（count=" +
                                   std::to_string(raw.cmd_count) + "）");
        }
        funcs.resize(static_cast<std::size_t>(raw.cmd_count));
        std::memcpy(funcs.data(),
                    reinterpret_cast<const void*>(
                        static_cast<std::uintptr_t>(raw.cmd_funcs)),
                    static_cast<std::size_t>(raw.cmd_count) *
                        sizeof(std::uint32_t));
    }
    std::vector<NativeCmdInfo> natives(
        static_cast<std::size_t>(raw.cmd_count));
    std::memcpy(natives.data(),
                reinterpret_cast<const void*>(
                    static_cast<std::uintptr_t>(raw.cmd_infos)),
                natives.size() * sizeof(NativeCmdInfo));
    out.commands.reserve(natives.size());
    for (std::int32_t i = 0; i < raw.cmd_count; ++i) {
        const NativeCmdInfo& native = natives[static_cast<std::size_t>(i)];
        if (auto status = check_count(native.arg_count, kMaxArgCount, "参数数");
            !status.ok()) {
            return Status::failure("命令 #" + std::to_string(i) + ": " +
                                   status.to_string());
        }
        CommandInfo command;
        command.index = static_cast<std::uint32_t>(i);
        command.name = read_native_string(native.name);
        command.eg_name = read_native_string(native.eg_name);
        command.explain = read_native_string(native.explain);
        command.category = native.category;
        command.state = native.state;
        command.ret_type = native.ret_type;
        command.reserved = native.reserved;
        command.user_level = native.user_level;
        command.bitmap_index = native.bitmap_index;
        command.bitmap_count = native.bitmap_count;
        command.arg_count = native.arg_count;
        command.has_impl =
            static_cast<std::size_t>(i) < funcs.size() && funcs[i] != 0;
        if (native.arg_count > 0) {
            if (!array_readable(native.args, native.arg_count,
                                sizeof(NativeArgInfo))) {
                return Status::failure("命令 #" + std::to_string(i) +
                                       " 的参数表不可读");
            }
            std::vector<NativeArgInfo> arg_natives(
                static_cast<std::size_t>(native.arg_count));
            std::memcpy(arg_natives.data(),
                        reinterpret_cast<const void*>(
                            static_cast<std::uintptr_t>(native.args)),
                        arg_natives.size() * sizeof(NativeArgInfo));
            command.args.reserve(arg_natives.size());
            for (std::int32_t j = 0; j < native.arg_count; ++j) {
                const NativeArgInfo& arg_native =
                    arg_natives[static_cast<std::size_t>(j)];
                ArgInfo arg;
                arg.name = read_native_string(arg_native.name);
                arg.explain = read_native_string(arg_native.explain);
                arg.bitmap_index = arg_native.bitmap_index;
                arg.bitmap_count = arg_native.bitmap_count;
                arg.type = arg_native.type;
                arg.default_value = arg_native.default_value;
                arg.state = arg_native.state;
                if ((arg_native.state & 1u) != 0 &&
                    (arg_native.type & 0x0FFFFFFFu) == 4u &&
                    arg_native.default_value != 0) {
                    arg.default_text = read_native_string(
                        static_cast<std::uint32_t>(arg_native.default_value));
                }
                command.args.push_back(std::move(arg));
            }
        }
        out.commands.push_back(std::move(command));
    }
    return {};
}

Status parse_constants(const NativeLibInfo& raw, LibraryInfo& out) {
    if (auto status =
            check_count(raw.const_count, kMaxConstantCount, "常量数");
        !status.ok()) {
        return status;
    }
    if (raw.const_count == 0) return {};
    if (!array_readable(raw.constants, raw.const_count,
                        sizeof(NativeConstInfo))) {
        return Status::failure("常量表不可读（count=" +
                               std::to_string(raw.const_count) + "）");
    }
    std::vector<NativeConstInfo> natives(
        static_cast<std::size_t>(raw.const_count));
    std::memcpy(natives.data(),
                reinterpret_cast<const void*>(
                    static_cast<std::uintptr_t>(raw.constants)),
                natives.size() * sizeof(NativeConstInfo));
    out.constants.reserve(natives.size());
    for (std::int32_t i = 0; i < raw.const_count; ++i) {
        const NativeConstInfo& native = natives[static_cast<std::size_t>(i)];
        ConstInfo constant;
        constant.index = static_cast<std::uint32_t>(i);
        constant.name = read_native_string(native.name);
        constant.eg_name = read_native_string(native.eg_name);
        constant.explain = read_native_string(native.explain);
        constant.layout = native.layout;
        constant.type = native.type;
        constant.text = read_native_string(native.text);
        constant.value = native.value;
        out.constants.push_back(std::move(constant));
    }
    return {};
}

void collect_native_strings(LibraryInfo& info,
                            std::vector<std::string*>& fields) {
    const auto add = [&fields](std::string& text) { fields.push_back(&text); };
    add(info.name);
    add(info.guid);
    add(info.explain);
    add(info.author);
    add(info.zip_code);
    add(info.address);
    add(info.photo);
    add(info.fax);
    add(info.email);
    add(info.homepage);
    add(info.other);
    add(info.depend_files);
    for (CategoryInfo& category : info.categories) {
        add(category.raw);
        add(category.name);
    }
    for (DataTypeInfo& type : info.types) {
        add(type.name);
        add(type.eg_name);
        add(type.explain);
        for (DataTypeElementInfo& element : type.elements) {
            add(element.name);
            add(element.eg_name);
            add(element.explain);
            add(element.default_text);
        }
        for (DataTypePropertyInfo& property : type.properties) {
            add(property.name);
            add(property.eg_name);
            add(property.explain);
        }
        for (EventInfo& event : type.events) {
            add(event.name);
            add(event.explain);
        }
    }
    for (CommandInfo& command : info.commands) {
        add(command.name);
        add(command.eg_name);
        add(command.explain);
        for (ArgInfo& arg : command.args) {
            add(arg.name);
            add(arg.explain);
            add(arg.default_text);
        }
    }
    for (ConstInfo& constant : info.constants) {
        add(constant.name);
        add(constant.eg_name);
        add(constant.explain);
        add(constant.text);
    }
}

// 所有字段先保存原始 GBK；这里拼成一个 NUL 分隔的块，一次
// MultiByteToWideChar(936) + 一次 WideCharToMultiByte(CP_UTF8) 完成转换。
// GBK 无状态，NUL 不是任何双字节字符的尾字节，因此拼接是安全的。
void decode_library_strings(LibraryInfo& info) {
    std::vector<std::string*> fields;
    collect_native_strings(info, fields);
    std::size_t total = 0;
    for (const std::string* field : fields) total += field->size() + 1;
    if (total == 0) return;
    if (total > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        for (std::string* field : fields) *field = decode_gbk(*field);
        return;
    }
    std::string blob;
    blob.reserve(total);
    for (const std::string* field : fields) {
        blob.append(*field);
        blob.push_back('\0');
    }
    const int length = static_cast<int>(blob.size());
    const int wide_length =
        MultiByteToWideChar(936, 0, blob.data(), length, nullptr, 0);
    if (wide_length <= 0) {
        for (std::string* field : fields) *field = decode_gbk(*field);
        return;
    }
    std::wstring wide(static_cast<std::size_t>(wide_length), L'\0');
    if (MultiByteToWideChar(936, 0, blob.data(), length, wide.data(),
                            wide_length) != wide_length) {
        for (std::string* field : fields) *field = decode_gbk(*field);
        return;
    }
    const int utf8_length =
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), wide_length, nullptr, 0,
                            nullptr, nullptr);
    if (utf8_length <= 0) {
        for (std::string* field : fields) *field = decode_gbk(*field);
        return;
    }
    std::string utf8(static_cast<std::size_t>(utf8_length), '\0');
    if (WideCharToMultiByte(CP_UTF8, 0, wide.data(), wide_length, utf8.data(),
                            utf8_length, nullptr, nullptr) != utf8_length) {
        for (std::string* field : fields) *field = decode_gbk(*field);
        return;
    }
    std::size_t position = 0;
    for (std::string* field : fields) {
        const std::size_t end = utf8.find('\0', position);
        if (end == std::string::npos) break;
        field->assign(utf8, position, end - position);
        position = end + 1;
    }
}

Status parse_library(const NativeLibInfo& raw, LibraryInfo& out) {
    out.format_version = raw.format_version;
    if (out.format_version != kLibFormatVersion) {
        return Status::failure(
            "LIB_INFO format 不匹配: " + std::to_string(out.format_version) +
            "（期望 " + std::to_string(kLibFormatVersion) + "）");
    }
    out.guid = read_native_string(raw.guid, 256);
    out.major_version = raw.major_version;
    out.minor_version = raw.minor_version;
    out.build_number = raw.build_number;
    out.req_sys_major = raw.req_sys_major;
    out.req_sys_minor = raw.req_sys_minor;
    out.req_krnl_major = raw.req_krnl_major;
    out.req_krnl_minor = raw.req_krnl_minor;
    out.name = read_native_string(raw.name);
    out.language = raw.language;
    out.explain = read_native_string(raw.explain);
    out.state = raw.state;
    out.author = read_native_string(raw.author);
    out.zip_code = read_native_string(raw.zip_code);
    out.address = read_native_string(raw.address);
    out.photo = read_native_string(raw.photo);
    out.fax = read_native_string(raw.fax);
    out.email = read_native_string(raw.email);
    out.homepage = read_native_string(raw.homepage);
    out.other = read_native_string(raw.other);
    out.depend_files = read_native_string(raw.depend_files);

    if (auto status = parse_categories(raw, out); !status.ok()) return status;
    if (auto status = parse_types(raw, out); !status.ok()) return status;
    if (auto status = parse_commands(raw, out); !status.ok()) return status;
    if (auto status = parse_constants(raw, out); !status.ok()) return status;

    decode_library_strings(out);

    if (out.commands.empty()) {
        out.note =
            "该支持库没有命令表（cmd_count=0）：命令/参数名字需从同名 .fne 读取";
    }
    return {};
}

// ---- 缓存 ----

std::mutex g_cache_mutex;
std::unordered_map<std::string, std::shared_ptr<LibraryInfo>> g_cache;
std::mutex g_module_mutex;
std::vector<HMODULE> g_modules;  // 永不卸载：GetNewInf 指针与模块同生命周期
CacheStats g_stats;

std::string cache_key(std::string_view path, const FileStamp& stamp) {
    std::string key = common::ascii_lower_copy(path);
    key += '|';
    key += std::to_string(stamp.mtime);
    key += '|';
    key += std::to_string(stamp.size);
    return key;
}

// GUID 文本形态不一（`.e` 库表历史样本有带 `{}`/`-` 的，本机 `.fne`
// 两种都有）；按 32 位十六进制内容比较，忽略大小写与分隔符。
Status validate_expectations(const LibraryInfo& info,
                             const LoadOptions& options) {
    if (!options.expected_guid.empty()) {
        const std::string expected = common::normalize_guid(options.expected_guid, /*strip_tab=*/true);
        if (!expected.empty() && expected != common::normalize_guid(info.guid, /*strip_tab=*/true)) {
            return Status::failure("GUID 不匹配: 期望 " +
                                   options.expected_guid + "，实际 " +
                                   info.guid);
        }
    }
    // 命令数上限先于版本号校验：`.e` 声明 2.9/625、本机 1.36.5/624 时
    // 真正的失败原因是声明引用了第 625 条命令（ECL 同样按此拒绝），
    // 诊断必须同时给出声明值与实际值（docs/reference/latest-projects-env.md
    // §0.2）。
    if (options.expected_command_count_limit != 0 &&
        static_cast<std::size_t>(options.expected_command_count_limit) >
            info.commands.size()) {
        const auto number = [](std::int32_t value) {
            return value < 0 ? std::string("*") : std::to_string(value);
        };
        const std::string declared_major = number(options.expected_major);
        const std::string declared_minor = number(options.expected_minor);
        const std::string actual_version =
            std::to_string(info.major_version) + "." +
            std::to_string(info.minor_version) + "." +
            std::to_string(info.build_number);
        const std::string count = std::to_string(info.commands.size());
        return Status::failure(
            "声明 " + declared_major + "." + declared_minor + "/" +
            std::to_string(options.expected_command_count_limit) + "，实际 " +
            actual_version + "/" + count + "（命令数 " + count + "）");
    }
    // 版本比较只拒绝“声明版本高于安装版本”（声明引用了尚未提供的接口）；
    // 声明旧版本按向后兼容放行。ECL 1.2.5.7 实测连 2.9/0 对 1.36.5 也能加载
    // （latest-projects-env.md §0.2），且大量历史 `.e` 声明旧版 krnln；
    // 若要求完全相等会把合法旧工程全部拒绝。真正的接口不兼容由上面的
    // 命令数上限兜底。
    const bool check_version = options.expected_major >= 0 ||
                               options.expected_minor >= 0 ||
                               options.expected_build >= 0;
    if (check_version) {
        const auto newer = [](std::int32_t expected, std::int32_t actual) {
            return expected >= 0 && expected > actual;
        };
        bool too_new = newer(options.expected_major, info.major_version);
        if (!too_new && (options.expected_major < 0 ||
                         options.expected_major == info.major_version)) {
            too_new = newer(options.expected_minor, info.minor_version);
        }
        if (!too_new && (options.expected_major < 0 ||
                         options.expected_major == info.major_version) &&
            (options.expected_minor < 0 ||
             options.expected_minor == info.minor_version)) {
            too_new = newer(options.expected_build, info.build_number);
        }
        if (too_new) {
            std::string expected =
                (options.expected_major < 0
                     ? std::string("*")
                     : std::to_string(options.expected_major)) +
                "." +
                (options.expected_minor < 0
                     ? std::string("*")
                     : std::to_string(options.expected_minor)) +
                "." +
                (options.expected_build < 0
                     ? std::string("*")
                     : std::to_string(options.expected_build));
            std::string actual = std::to_string(info.major_version) + "." +
                                 std::to_string(info.minor_version) + "." +
                                 std::to_string(info.build_number);
            return Status::failure(
                "版本不匹配（声明版本高于安装版本）: 期望 " + expected +
                "，实际 " + actual);
        }
    }
    return {};
}

// ---- 静态编译通知探测（官方手册 §2：14/15/16） ----

using NotifyLibFn = INT(WINAPI*)(INT message, DWORD param1, DWORD param2);

#if defined(_MSC_VER)
#define ECXX_THREAD_LOCAL __declspec(thread)
#else
#define ECXX_THREAD_LOCAL thread_local
#endif

ECXX_THREAD_LOCAL std::jmp_buf g_notify_jmp;
ECXX_THREAD_LOCAL volatile int g_notify_guard = 0;

LONG CALLBACK notify_vectored_handler(EXCEPTION_POINTERS*) {
    if (g_notify_guard != 0) {
        g_notify_guard = 0;
        std::longjmp(g_notify_jmp, 1);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

// 第三方 fne 可能在缺少宿主初始化时崩溃；探测通知时用 VEH 兜底，
// 把访问冲突变成“通知不可用”，不让编译器进程崩溃。
bool call_notify_safely(NotifyLibFn fn, INT message, DWORD param1,
                        DWORD param2, INT& result) {
    PVOID handler = AddVectoredExceptionHandler(1, notify_vectored_handler);
    bool ok = false;
    if (setjmp(g_notify_jmp) == 0) {
        g_notify_guard = 1;
        result = fn(message, param1, param2);
        g_notify_guard = 0;
        ok = true;
    } else {
        result = 0;
    }
    if (handler != nullptr) RemoveVectoredExceptionHandler(handler);
    return ok;
}

// 读取通知 16 的 `\0` 分隔、双 `\0` 结尾的依赖库列表。
void read_dependent_libs(std::uint32_t address,
                         std::vector<std::string>& out) {
    constexpr std::size_t kMaxItems = 256;
    constexpr std::size_t kMaxBytes = 64 * 1024;
    out.clear();
    if (address == 0) return;
    std::uint64_t cursor = address;
    std::uint64_t consumed = 0;
    while (out.size() < kMaxItems && consumed < kMaxBytes) {
        std::string item;
        if (!read_cstring_bytes(static_cast<std::uint32_t>(cursor), 4096,
                                item)) {
            return;
        }
        if (item.empty()) return;  // 双 NUL：结束
        out.push_back(std::move(item));
        consumed += out.back().size() + 1;
        cursor += out.back().size() + 1;
    }
}

void probe_static_notify(const NativeLibInfo& raw, LibraryInfo& out) {
    out.static_notify_probed = true;
    out.static_notify_ok = false;
    out.static_command_function_names.clear();
    out.static_notify_function_name.clear();
    out.static_dependent_libs.clear();
    if (raw.notify == 0) {
        out.static_notify_error = "LIB_INFO 未提供 notify 函数";
        return;
    }
    NotifyLibFn notify = nullptr;
    static_assert(sizeof(notify) == sizeof(raw.notify),
                  "notify pointer size mismatch");
    std::memcpy(&notify, &raw.notify, sizeof(notify));

    // 通知 14：命令实现函数名数组，与命令定义一一对应。
    // 手册 §2：14/15/16 是三条独立查询；旧库可能只应答其中一部分
    // （实测 const/ExuiKrnln 不应答 14，但 15/16 仍可能有效），因此
    // 14 失败只记录诊断，继续探测 15/16。
    INT result = 0;
    if (!call_notify_safely(notify, 14, 0, 0, result)) {
        // 通知调用本身异常：库与宿主 ABI 不兼容，不再尝试其余通知。
        out.static_notify_error = "NL_GET_CMD_FUNC_NAMES(14) 调用异常";
        return;
    }
    if (result <= 0) {
        out.static_notify_error =
            "NL_GET_CMD_FUNC_NAMES(14) 返回 " + std::to_string(result) +
            "（该库未提供静态编译命令名）";
    } else {
        const std::uint32_t address = static_cast<std::uint32_t>(result);
        const std::size_t count = out.commands.size();
        if (count == 0) {
            out.static_notify_ok = true;
        } else if (!array_readable(address, static_cast<std::int32_t>(count),
                                   4)) {
            out.static_notify_error =
                "NL_GET_CMD_FUNC_NAMES(14) 返回的数组不可读";
        } else {
            out.static_command_function_names.assign(count, std::string());
            bool any_name = false;
            for (std::size_t i = 0; i < count; ++i) {
                std::uint32_t pointer = 0;
                if (!read_struct(address + static_cast<std::uint32_t>(i * 4),
                                 pointer) ||
                    pointer == 0) {
                    continue;
                }
                std::string name;
                if (read_cstring_bytes(pointer, 512, name) && !name.empty()) {
                    out.static_command_function_names[i] = std::move(name);
                    any_name = true;
                }
            }
            if (any_name) {
                out.static_notify_ok = true;
            } else {
                out.static_notify_error =
                    "NL_GET_CMD_FUNC_NAMES(14) 返回的函数名数组全为空";
            }
        }
    }

    // 通知 15：处理系统通知的函数名（缺省时由调用方使用常规命名）。
    if (call_notify_safely(notify, 15, 0, 0, result) && result > 0) {
        std::string name;
        if (read_cstring_bytes(static_cast<std::uint32_t>(result), 512,
                               name)) {
            out.static_notify_function_name = std::move(name);
        }
    }
    // 通知 16：依赖的第三方静态库（系统库不列入）。
    if (call_notify_safely(notify, 16, 0, 0, result) && result > 0) {
        read_dependent_libs(static_cast<std::uint32_t>(result),
                            out.static_dependent_libs);
    }
}

using GetNewInfFn = const NativeLibInfo*(WINAPI*)(void);

Result<LibraryInfo> load_and_parse(const std::string& path) {
    auto wide = common::utf8_to_wide(path);
    if (!wide.ok()) {
        return Status::failure("支持库路径不是合法 UTF-8: " + path);
    }
    HMODULE module = LoadLibraryExW(wide.value().c_str(), nullptr,
                                    LOAD_WITH_ALTERED_SEARCH_PATH);
    if (module == nullptr) {
        const DWORD error = GetLastError();
        // ERROR_DLL_INIT_FAILED（1114）表示某个 DllMain 返回了 FALSE：
        // 加载器已跑了 DETACH 并卸载该模块，但该线程的 TLS/FLS 退出回调仍
        // 指着它；若后面正常退出，ntdll 会回调已卸载代码而崩溃（实测
        // eFrame.fne）。NTSTATUS 形态的异常码同理，一并置位。
        if (error == ERROR_DLL_INIT_FAILED ||
            error >= 0xC0000000ul) {
            g_loader_exit_unsafe.store(true, std::memory_order_relaxed);
        }
        return Status::failure("加载支持库失败: " + path + "（" +
                               win32_error_text(error) + "，error " +
                               std::to_string(static_cast<unsigned long>(error)) +
                               "）");
    }
    FARPROC proc = GetProcAddress(module, "GetNewInf");
    if (proc == nullptr) {
        FreeLibrary(module);
        return Status::failure("支持库没有导出 GetNewInf: " + path);
    }
    GetNewInfFn get_new_inf = nullptr;
    static_assert(sizeof(get_new_inf) == sizeof(proc),
                  "function pointer size must match FARPROC");
    std::memcpy(&get_new_inf, &proc, sizeof(get_new_inf));

    const NativeLibInfo* raw_info = get_new_inf();
    if (raw_info == nullptr) {
        FreeLibrary(module);
        return Status::failure("GetNewInf 返回空指针: " + path);
    }
    const std::uint32_t address = static_cast<std::uint32_t>(
        reinterpret_cast<std::uintptr_t>(raw_info));
    NativeLibInfo native{};
    if (!read_struct(address, native)) {
        FreeLibrary(module);
        return Status::failure("LIB_INFO 不可读（GetNewInf=" +
                               std::to_string(address) + "）: " + path);
    }

    LibraryInfo info;
    info.path = path;
    info.short_name = common::stem(common::file_name(path));
    const Status parsed = parse_library(native, info);
    if (!parsed.ok()) {
        FreeLibrary(module);
        return Status::failure(parsed.to_string() + "（" + path + "）");
    }
    // 静态编译通知（14/15/16）是可选信息；探测失败只记录诊断，
    // 不影响普通命令/类型/常量读取。
    probe_static_notify(native, info);

    {
        std::lock_guard<std::mutex> lock(g_module_mutex);
        g_modules.push_back(module);
    }
    return info;
}

}  // namespace

Result<std::shared_ptr<const LibraryInfo>> load_library(
    std::string_view name_or_path, const LoadOptions& options) {
    auto located = locate_library(name_or_path, options.project_dir);
    if (!located.ok()) return located.status();
    const std::string path = located.take();

    const FileStamp stamp = file_stamp(path);
    if (!stamp.ok) {
        return Status::failure("无法读取支持库文件属性: " + path);
    }
    const std::string key = cache_key(path, stamp);

    std::shared_ptr<LibraryInfo> info;
    {
        std::lock_guard<std::mutex> lock(g_cache_mutex);
        const auto found = g_cache.find(key);
        if (found != g_cache.end()) {
            ++g_stats.hits;
            info = found->second;
        } else {
            ++g_stats.misses;
        }
    }

    if (!info) {
        auto parsed = load_and_parse(path);
        if (!parsed.ok()) return parsed.status();
        auto candidate = std::make_shared<LibraryInfo>(parsed.take());
        {
            std::lock_guard<std::mutex> lock(g_cache_mutex);
            const auto inserted = g_cache.emplace(key, candidate);
            if (!inserted.second) {
                info = inserted.first->second;
            } else {
                info = std::move(candidate);
                ++g_stats.loads;
            }
        }
    }

    if (auto status = validate_expectations(*info, options); !status.ok()) {
        return status;
    }
    return std::shared_ptr<const LibraryInfo>(std::move(info));
}

CacheStats cache_stats() {
    std::lock_guard<std::mutex> lock(g_cache_mutex);
    return g_stats;
}

// UNIT_PROPERTY::m_szzPickStr 候选文本。pick 是支持库映像内的真实 VA
// （GetNewInf 返回的结构体同进程可读），按 UTF-8 输出。
//
// 格式（D:\e\sdk\delphi\e.pas 注释）：
//   - 标准：`候选1\0候选2\0...\0`，最后一项后跟空串（双 NUL）结束；
//   - UD_PICK_SPEC_INT(1000)：`值文本\0说明文本\0...\0` 成对出现。
// 防御：单项截断上限 4KB、总量上限 64KB、最多 4096 项；必须看到双 NUL
// 结尾才接受，避免把相邻可读数据误当候选。
const std::vector<std::string>& property_pick_texts(
    const DataTypePropertyInfo& property) {
    DataTypePropertyInfo& target = const_cast<DataTypePropertyInfo&>(property);
    if (target.pick_texts_loaded) return target.pick_texts;
    target.pick_texts_loaded = true;
    target.pick_texts.clear();
    if (target.pick == 0) return target.pick_texts;

    constexpr std::size_t kMaxItemBytes = 4096;
    constexpr std::size_t kMaxTotalBytes = 64 * 1024;
    constexpr std::size_t kMaxItems = 4096;
    std::vector<std::string> raw;
    std::uint64_t cursor = target.pick;
    std::uint64_t consumed = 0;
    bool terminated = false;
    while (raw.size() < kMaxItems && consumed < kMaxTotalBytes) {
        std::string item;
        if (!read_cstring_bytes(static_cast<std::uint32_t>(cursor),
                                kMaxItemBytes, item)) {
            break;
        }
        if (item.empty()) {  // 双 NUL：列表结束
            terminated = true;
            break;
        }
        const std::uint64_t next = consumed + item.size() + 1;
        if (next > kMaxTotalBytes) break;
        consumed = next;
        cursor += item.size() + 1;
        if (cursor > 0xFFFFFFFFull) break;  // 防 32 位地址回绕
        raw.push_back(std::move(item));
    }
    if (!terminated || raw.empty()) return target.pick_texts;

    target.pick_texts.reserve(raw.size());
    for (const std::string& item : raw) {
        target.pick_texts.push_back(decode_gbk(item));
    }
    return target.pick_texts;
}

#endif  // _WIN64

std::size_t LibraryInfo::vararg_count() const noexcept {
    std::size_t count = 0;
    for (const CommandInfo& command : commands) {
        if (command.varargs()) ++count;
    }
    return count;
}

bool LibraryInfo::has_static_symbol_naming() const noexcept {
    bool any = false;
    for (const CommandInfo& command : commands) {
        if (!command.has_impl) continue;
        if (command.eg_name.empty()) return false;
        any = true;
    }
    return any;
}

}  // namespace ecxx::libmeta
