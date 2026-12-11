// ecxx — 支持库静态表描述（纯数据，G 批次 10 自 codegen 下移）
//
// 原先定义在 codegen/static_libs.h；window/krnln 生成窗口 typeinfos 时只需要
// 这些数据结构，不应因此 include codegen（破坏 window→codegen 目录依赖）。
// 现下移到 libmeta 且字段/布局完全不变；codegen/static_libs.h 通过 using
// 别名继续提供 `codegen::StaticLibraryInfo` 等旧名字，源码兼容。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ecxx::libmeta {

// 单个数据类型的静态表信息（只保留 typeinfos 需要的字段）。
struct StaticTypeInfo {
    std::string name;      // UTF-8 中文名
    std::string eg_name;   // ASCII egName
    std::uint32_t state = 0;
    std::uint32_t property_count = 0;
    // typeinfos_extra 每个 20B 属性项的 +0x0C 标志：
    // ud_type | (state << 16)。长度与 property_count 对齐，缺失项补 0。
    std::vector<std::uint32_t> property_flags;
    bool has_interface = false;
};

// 静态命令符号别名：codegen 默认推导的符号（symbol）在静态库中不存在，
// 但 notify 14 应答的真实函数名（target）存在。链接前可按需生成
// `jmp target` 的 COFF thunk，避免为历史改名命令改 codegen 命名规则。
struct StaticSymbolAlias {
    std::string symbol;  // 引用方符号，如 "_krnln_fnGetHexText"
    std::string target;  // 静态库实际导出符号，如 "_krnln_fnHex"
};

// 单个支持库的静态表描述。
struct StaticLibraryInfo {
    std::string short_name;
    std::string guid;
    std::string display_name;  // UTF-8
    std::string notify_symbol;  // 如 _krnl_ProcessNotifyLib@12
    std::string interface_prefix;  // GetInterface 前缀，如 "krnln"/"iext"
    // 手册 §3：静态库符号前缀（小写文件名；数字开头前加 `_`）。
    // 汉字文件名不支持静态编译（static_library_prefix 返回错误）。
    std::string static_prefix;
    std::string static_lib_path;   // 为空表示未找到静态库
    // 与 `<短名>_static.lib` 同目录同名的裸 VC `.res`（库资源）。
    // 静态编译时由 CLI 作为 link 输入（Phase 1 只使用 krnln 的）。
    // 不存在时为空；90% 的静态库没有配套 `.res`，属于正常情况。
    std::string static_res_path;
    bool is_krnln = false;
    bool metadata_loaded = false;

    // 手册 §2 的静态编译通知结果（由 libmeta 读取）。
    bool static_notify_ok = false;       // notify 14 应答了命令函数名
    std::string static_notify_error;     // notify 14 的失败诊断
    std::string notify_function_name;    // notify 15（不含 COFF 前缀）
    // 手册 §2 notify 16：静态库依赖的其它静态库文件名（原始字节，通常
    // 形如 "SqliteLib325.lib" 或 "EVectorAFrame\\ECoolGui.lib"）。
    std::vector<std::string> dependent_static_libs;
    // 解析后的链接参数：static_lib_dirs 内命中的依赖为完整路径；
    // VC/MFC 库目录内命中的系统库保留 Bare 名称（由 -LIBPATH 解析）。
    std::vector<std::string> dependent_libraries;
    bool static_symbols_checked = false;  // --static 下已校验归档/notify 符号

    // W22a1：无静态库但找到 .fne 时走动态后端。
    bool dynamic = false;
    std::string dynamic_path;       // 构建期 .fne 路径
    std::string dynamic_file_name;  // 如 "eTools.fne"
    std::string dynamic_sha256;     // 小写十六进制
    std::string dynamic_sha8;       // 前 8 字符
    std::string dynamic_resource;   // ecxx_fne_<短名>_<sha8>
    std::uint32_t dynamic_command_count = 0;

    std::uint32_t format_version = 20000101u;
    std::int32_t major = 0;
    std::int32_t minor = 0;
    std::int32_t build = 0;
    std::int32_t req_sys_major = 0;
    std::int32_t req_sys_minor = 0;
    std::int32_t req_krnl_major = 0;
    std::int32_t req_krnl_minor = 0;
    std::int32_t language = 1;
    std::uint32_t state = 0xC0000001u;

    // 类型总数（= types.size()），静态 libinfo +0x54。
    std::uint32_t type_count = 0;
    std::vector<StaticTypeInfo> types;

    // 本库实际使用到的命令符号（按首次调用顺序；目前 codegen 只发 krnln）。
    std::vector<std::string> command_symbols;

    // notify 14 与 codegen 默认命名不一致、且静态库确实导出真实符号的
    // 历史改名命令。仅在链接报告对应 symbol 未解析时才生成 thunk。
    std::vector<StaticSymbolAlias> symbol_aliases;

    // 本库在全局 typeinfos 中的起始下标（由 load_static_libraries 计算）。
    std::uint32_t typeinfo_base = 0;
};

}  // namespace ecxx::libmeta
