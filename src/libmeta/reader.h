// ecxx — 支持库元数据按需读取（W7a1）
//
// 运行时直接定位本机已安装的 `<短名>.fne`（优先）或 `.fnr`，通过
// `LoadLibraryExW` + `GetProcAddress("GetNewInf")` 读取 `LIB_INFO`，
// 解析命令/参数/类型/常量。**不读取 tools/libmeta/*.json。**
//
// 约束：
// - 支持库是 PE32，因此调用方必须是 32 位构建；64 位构建返回明确错误。
// - 所有计数/指针都做边界检查；坏库产生 Status，不会崩溃。
// - 字符串从 GBK 转为 UTF-8；空指针得到空串。
// - 进程内按“规范化路径 + mtime + size”缓存，库句柄永不卸载
//   （`GetNewInf` 返回的指针生命周期与模块一致）。
#pragma once

#include "common/result.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::libmeta {

// LIB_INFO::m_dwLibFormatVer 的期望值（本机 5.x 支持库实测）。
inline constexpr std::uint32_t kLibFormatVersion = 20000101u;

struct ArgInfo {
    std::string name;
    std::string explain;
    std::int16_t bitmap_index = 0;
    std::int16_t bitmap_count = 0;
    std::uint32_t type = 0;
    std::int32_t default_value = 0;
    std::uint32_t state = 0;
    // 仅当 state bit0（HAS_DEFAULT）且类型为文本时才有值。
    std::string default_text;

    bool has_default() const noexcept { return (state & 1u) != 0; }
};

// CMD_INFO::m_wState 的发布期裁剪位（docs/reference/debug-commands.md §4.1
// 实测：krnln 197/198/199/607、spec 4 均带此位）。正常打包时该类命令
// **整条删除**：不发射调用、不打包符号、不执行实参副作用。
inline constexpr std::uint16_t kCommandStateDisabledInRelease = 0x0010u;

struct CommandInfo {
    std::uint32_t index = 0;
    std::string name;
    std::string eg_name;
    std::string explain;
    std::int16_t category = 0;
    std::uint16_t state = 0;
    std::uint32_t ret_type = 0;
    std::uint16_t reserved = 0;
    std::int16_t user_level = 0;
    std::int16_t bitmap_index = 0;
    std::int16_t bitmap_count = 0;
    std::int32_t arg_count = 0;
    // m_pCmdsFunc[i] != NULL；reserved 1..56 等内联命令为 false。
    bool has_impl = false;
    std::vector<ArgInfo> args;

    bool varargs() const noexcept { return (state & 0x20u) != 0; }
    bool is_member() const noexcept { return category == -1; }
    // state bit4：CT_DISABLED_IN_RELEASE。state 已在 parse_library 中按
    // CMD_INFO 原始偏移（+14）读入（reader.cpp），这里只提供命名判定。
    bool disabled_in_release() const noexcept {
        return (state & kCommandStateDisabledInRelease) != 0;
    }
};

// LIB_DATA_TYPE_ELEMENT（lib2.h）：元素型支持库对象的数据成员。
struct DataTypeElementInfo {
    std::uint32_t index = 0;
    std::string name;
    std::string eg_name;
    std::string explain;
    std::uint32_t type = 0;        // m_dtType
    bool is_array = false;         // m_pArySpec != NULL
    std::uint32_t state = 0;       // LES_*
    std::int32_t default_value = 0;  // m_nDefault
    // 文本元素且 state bit0 时，m_nDefault 指向 GBK 默认串。
    std::string default_text;

    bool has_default() const noexcept { return (state & 1u) != 0; }
};

// EVENT_INFO2（lib2.h）：窗口单元类型的事件描述。事件号 = 表下标（0 基），
// 与 .e 0x0A 事件记录的 event_id 一致。
struct EventInfo {
    std::uint32_t index = 0;
    std::string name;
    std::string explain;
    std::uint32_t state = 0;
    std::int32_t arg_count = 0;
    std::uint32_t ret_type = 0;
};

// LIB_PROPERTY_INFO（lib2.h）：窗口单元类型的属性描述。属性号从 0 基
// 表下标 +1 编码（与 codegen / .e 的 Member.tag 一致）。
struct DataTypePropertyInfo {
    std::uint32_t index = 0;
    std::string name;
    std::string eg_name;
    std::string explain;
    std::uint16_t ud_type = 0;  // UNIT_PROPERTY::m_shtType（UD_*）
    std::uint16_t state = 0;    // UNIT_PROPERTY::m_wState（bit2 = 只读）
    std::uint32_t pick = 0;
    // UNIT_PROPERTY::m_szzPickStr 的候选文本（UTF-8）。**按需**由
    // property_pick_texts() 读取并缓存在这里；默认（概要/目录视图）不读。
    // 标准格式是候选文本列表（双 NUL 结尾）；UD_PICK_SPEC_INT(1000) 是
    // `值文本\0说明文本\0` 交替的两条目结构。
    mutable std::vector<std::string> pick_texts;
    mutable bool pick_texts_loaded = false;
    // 是否 UD_PICK_SPEC_INT（1000）：候选为 值/说明 成对出现。
    bool pick_spec_int() const noexcept { return ud_type == 1000u; }
};

// 全表下标（含前 8 个基本属性）→ form.json 顶层键名。
// 前 8 个基本属性不在属性块内，只能写在窗口/控件条目的顶层字段
// （left→左边 … MousePointer→鼠标指针）；专属属性（>=8）写在 `属性`
// 对象里，因此返回 “属性”。单一来源：form_json 诊断与 lib-info
// `form_key` 共用，避免两处各写一份映射。
inline const char* unit_property_form_key(std::uint32_t index) noexcept {
    static constexpr const char* kBasic[8] = {
        "左边", "顶边", "宽度", "高度", "标记", "可视", "禁止", "鼠标指针"};
    return index < 8 ? kBasic[index] : "属性";
}

// 读取属性的 m_szzPickStr 候选文本（UTF-8），结果缓存在
// property.pick_texts。约束：pick==0、内存不可读、缺少双 NUL 结尾或
// 64 位构建（无法加载 PE32 支持库）时返回空。单项上限 4096B、总上限
// 64KB，防止越界。
//
// 线程：CLI 单线程使用；缓存字段为 mutable，不支持同一 LibraryInfo 的
// 并发首次读取。
const std::vector<std::string>& property_pick_texts(
    const DataTypePropertyInfo& property);

// UNIT_PROPERTY::m_shtType 的 UD_*（lib2.h）。只登记有 ABI/OBJ 证据、
// 能继续按成员访问的类型；其它 UD 没有证据，调用方不得外推。
inline constexpr std::uint32_t kUdFont = 1013;
inline constexpr std::uint32_t kUdCursor = 1011;     // 鼠标指针（字节集）
inline constexpr std::uint32_t kUdImageList = 1023;  // 图片组（字节集）
// krnln `字体` 元素型块：类型码 = (库序号+1)<<16 | (类型序号+1) = 0x00010004，
// 7×4B 元素（font-element-layout-evidence.md §1）。
inline constexpr std::uint32_t kFontElementTypeCode = 0x00010004u;

// UD_* 的语义类别（ECL 语言类型身份）。**单一来源**：codegen 的
// property_value_type/property_data_type_code 与 bind 的属性值类型都
// 以此表为准，避免两处各写一份。ECL 实测（tmp/wp-runtime，2026-12-01）：
//   - 1011 鼠标指针、1023 图片组是字节集；
//   - 1018 数据源/1019 数据提供者/1020 数据列/1021 连接文本/1022 查询SQL
//     是文本型（整数赋值报 10044）；
//   - 未登记的 UD（含 1001/1006/1014/1015/1017 与第三方 0/4/1000）按整数。
enum class UnitPropertyKind : std::uint8_t {
    Integer,
    Boolean,
    Number,  // 双精度小数型
    Date,    // 日期时间型
    Text,
    Binary,
    Font,
};

inline UnitPropertyKind unit_property_kind(std::uint32_t ud_type) noexcept {
    switch (ud_type) {
        case 1002:  // UD_DOUBLE
            return UnitPropertyKind::Number;
        case 1003:  // UD_BOOL
            return UnitPropertyKind::Boolean;
        case 1004:  // UD_DATE_TIME
            return UnitPropertyKind::Date;
        case 1005:  // UD_TEXT
        case 1007:  // UD_PICK_TEXT
        case 1008:  // UD_EDIT_PICK_TEXT
        case 1016:  // UD_FILE_NAME
        case 1018:  // UD_DATA_SOURCE
        case 1019:  // UD_DATA_PROVIDER
        case 1020:  // UD_DATA_COLUMN
        case 1021:  // UD_CONNECT_TEXT
        case 1022:  // UD_QUERY_SQL
            return UnitPropertyKind::Text;
        case 1009:  // UD_PIC
        case 1010:  // UD_ICON
        case kUdCursor:
        case 1012:  // UD_MUSIC
        case kUdImageList:
        case 1024:  // UD_CUSTOMIZE
            return UnitPropertyKind::Binary;
        case kUdFont:
            return UnitPropertyKind::Font;
        default:
            return UnitPropertyKind::Integer;
    }
}

// 属性 UD 类型 → 该属性值可继续寻址的类型码；0 表示未知。codegen 的属性
// 类型推断与 bind 的属性值类型必须同源（此表），避免两处各写一份。
inline std::uint32_t unit_property_value_type_code(std::uint32_t ud_type) {
    switch (unit_property_kind(ud_type)) {
        case UnitPropertyKind::Font:
            return kFontElementTypeCode;
        default:
            return 0u;
    }
}

struct DataTypeInfo {
    std::uint32_t index = 0;
    std::string name;
    std::string eg_name;
    std::string explain;
    std::int32_t cmd_count = 0;
    std::vector<std::uint32_t> cmd_indices;
    std::uint32_t state = 0;
    std::uint32_t unit_bmp_id = 0;
    std::int32_t event_count = 0;
    std::int32_t property_count = 0;
    bool has_interface = false;
    std::int32_t element_count = 0;
    // 元素型对象的数据成员（LDT_WIN_UNIT 类型的属性成员不计入这里）。
    std::vector<DataTypeElementInfo> elements;
    // 窗口单元类型的事件表（m_pEventBegin，EVENT_INFO2），顺序与 .fne
    // 一致；下标即 0x0A/IDE 的事件号。按需从本机库读取。
    std::vector<EventInfo> events;
    // 窗口单元类型（state bit6 LDT_WIN_UNIT）的属性表，顺序与 .fne 一致；
    // 属性名/UD 类型/只读位按需从本机库读取，不依赖预生成 JSON。
    std::vector<DataTypePropertyInfo> properties;
};

struct ConstInfo {
    std::uint32_t index = 0;
    std::string name;
    std::string eg_name;
    std::string explain;
    std::int16_t layout = 0;
    std::int16_t type = 0;
    std::string text;
    double value = 0.0;
};

struct CategoryInfo {
    std::int32_t index = 0;          // 1 起
    std::int32_t display_order = 0;  // 原始串的 4 位数字前缀
    std::string raw;                 // 如 "0014算术运算"
    std::string name;                // 去前缀后的类别名
};

struct LibraryInfo {
    std::string path;        // 规范化绝对路径（UTF-8）
    std::string short_name;  // 文件名去扩展名
    std::string name;
    std::string guid;
    std::string explain;
    std::uint32_t format_version = 0;
    std::int32_t major_version = 0;
    std::int32_t minor_version = 0;
    std::int32_t build_number = 0;
    std::int32_t req_sys_major = 0;
    std::int32_t req_sys_minor = 0;
    std::int32_t req_krnl_major = 0;
    std::int32_t req_krnl_minor = 0;
    std::int32_t language = 0;
    std::uint32_t state = 0;
    std::string author;
    std::string zip_code;
    std::string address;
    std::string photo;
    std::string fax;
    std::string email;
    std::string homepage;
    std::string other;
    std::string depend_files;
    std::vector<CategoryInfo> categories;
    std::vector<DataTypeInfo> types;
    std::vector<CommandInfo> commands;
    std::vector<ConstInfo> constants;
    // 静态编译通知（官方《静态编译技术手册》§2，NL_GET_CMD_FUNC_NAMES
    // =14 / NL_GET_NOTIFY_LIB_FUNC_NAME =15 / NL_GET_DEPENDENT_LIBS =16）。
    // 在 load_library 中通过 LIB_INFO::m_pfnNotify 探测；失败不影响普通
    // 元数据读取，只在需要静态符号时作为诊断依据。
    bool static_notify_probed = false;
    bool static_notify_ok = false;  // 通知 14 返回了有效函数名数组
    std::string static_notify_error;
    // 与 commands 一一对应的命令实现函数名（不含库前缀与 COFF 前导 `_`）。
    std::vector<std::string> static_command_function_names;
    std::string static_notify_function_name;   // 通知 15
    std::vector<std::string> static_dependent_libs;  // 通知 16
    // 诊断说明：例如 .fnr 没有命令表时提示“需 .fne 名字”。
    std::string note;

    std::size_t command_count() const noexcept { return commands.size(); }
    std::size_t type_count() const noexcept { return types.size(); }
    std::size_t constant_count() const noexcept { return constants.size(); }
    std::size_t vararg_count() const noexcept;
    bool command_names_available() const noexcept { return !commands.empty(); }
    // 有实现（fn != NULL）的命令是否全部带 egName；这是静态符号
    // `_<短名>_fn<egName>` 命名规则可用的前提。
    bool has_static_symbol_naming() const noexcept;
};

// 版本/GUID 交叉校验；留空/-1 表示不校验。用于与工程声明比对。
struct LoadOptions {
    std::string project_dir;  // 可选工程配置目录（搜索路径之一）
    std::string expected_guid;
    std::int32_t expected_major = -1;
    std::int32_t expected_minor = -1;
    std::int32_t expected_build = -1;
    // `.e` 库表声明的命令数上限：> 实际命令数时加载失败（0 = 不校验）。
    // 与 GUID/版本一样在缓存命中后按调用方声明重新校验，不会错误复用。
    std::uint32_t expected_command_count_limit = 0;
};

struct CacheStats {
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
    std::uint64_t loads = 0;  // 实际调用 LoadLibrary + 解析的次数
};

// 短名或路径 → 规范化绝对路径。
// 搜索顺序：ET_LIB_DIR（';' 分隔）、project_dir、D:\e\lib、C:\e\lib；
// 每个目录优先 `<短名>.fne`，其次 `<短名>.fnr`。
common::Result<std::string> locate_library(std::string_view name_or_path,
                                           std::string_view project_dir = {});

// 加载并解析；成功时返回进程内缓存对象（重复调用返回同一指针）。
// 64 位构建固定返回“请用 x86 构建”的错误。
common::Result<std::shared_ptr<const LibraryInfo>> load_library(
    std::string_view name_or_path, const LoadOptions& options = {});

CacheStats cache_stats();

// 进程退出安全标记（实测 eFrame.fne，2026-11-29）。
//
// 某个支持库的 DllMain 返回 FALSE 时（LoadLibraryExW 报 error 1114），
// Windows 加载器会先跑一遍 DLL_PROCESS_DETACH、再卸载该模块，但**不会**
// 清理它留在本线程 TLS/FLS 表里的退出回调。于是线程/进程退出时，ntdll 的
// 退出清理（LdrShutdownProcess）会回调指向已卸载模块的代码 → 0xC0000005。
// 这条路在错误处理之后、由 CRT/加载器正常退出触发，因此无法用返回值或
// 析构规避。
//
// 本函数返回 true 时，调用方必须在刷新输出之后用 TerminateProcess 结束进程
// （跳过 CRT/加载器退出清理），否则进程即使已经打印了正确诊断也会崩溃。
// 触发条件仅为“DLL 初始化例程失败”，普通的“找不到模块/找不到导出”不会置位。
bool loader_exit_unsafe() noexcept;

}  // namespace ecxx::libmeta
