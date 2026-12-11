// ecxx — 工程支持库静态表描述（W24a1）
//
// 从 libmeta 的 LIB_INFO 读取工程实际声明的支持库，生成：
//   - 全局 typeinfos 的库切片（krnln 固定 51 项，其余按实际类型数追加）；
//   - 每个库的 144B libinfo 记录字段（GUID/版本/类型数/notify 符号）；
//   - 静态库 `<短名>_static.lib` 的定位结果；
//   - GetInterface/命令符号前缀（小写短名）。
//
// 约束：不读取 tools/libmeta/*.json；元数据来自本机 .fne/.fnr。
#pragma once

#include "libmeta/static_library.h"
#include "link/target_profile.h"
#include "common/result.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::codegen {

// G 批次 10：纯数据 struct 已下移到 libmeta/static_library.h（window/krnln
// 共用，避免 window→codegen 目录依赖）。别名保持 codegen:: 旧名源码兼容。
using libmeta::StaticLibraryInfo;
using libmeta::StaticSymbolAlias;
using libmeta::StaticTypeInfo;

struct StaticLibrarySet {
    std::vector<StaticLibraryInfo> libraries;
    std::vector<std::string> warnings;
    std::uint32_t total_types = 0;  // Σ type_count
    // 所有静态库的 notify 16 依赖并集（已去重、已排除系统库，
    // 顺序稳定：按库顺序 + 库内声明顺序）。CLI 直接追加到 link 命令行。
    std::vector<std::string> dependent_libraries;
};

// 工程 `.e` 库表的编译期声明（GUID/版本/声明命令数上限）。只用于加载
// 校验，不参与任何序列化；`major`/`minor` 为 -1 表示工程未声明。
// txt 工程没有该信息，传空表即可。
struct SupportLibDeclaration {
    std::string short_name;
    std::string guid;
    std::int32_t major = -1;
    std::int32_t minor = -1;
    std::uint32_t command_count_limit = 0;  // 0 = 无上限
};

// 读取工程支持库（顺序必须与 AST program.libraries 一致；空时补 krnln）。
// W31b：按 TargetProfile 的 static_lib_dirs（顺序搜索）定位
// `<短名>_static.lib`，按 support_lib_search_dirs 定位 `.fne/.fnr`
// （工程目录与 ET_LIB_DIR 仍优先）。
// krnln 记录不要求存在静态库路径（核心库由链接模板固定加入）。
// allow_dynamic=false（--static）：缺静态库立即返回 STATIC_LIB_MISSING，
// 绝不回退到 .fne；allow_dynamic=true（默认/--dynamic/--independent）：
// 缺静态库时定位 .fne 并标记为动态库。
// declarations 非空时，按短名把 .e 声明值交给 libmeta 校验；缺库/GUID/
// 版本/声明命令数不符在所有模式下都是硬错误（返回 Status），不再降级为
// warning。声明表只含消费者 `.e` 库表；模块私有库没有声明。
common::Result<StaticLibrarySet> load_static_libraries(
    const std::vector<std::string>& short_names,
    std::string_view project_dir,
    const link::TargetProfile& profile,
    bool allow_dynamic = false,
    std::span<const SupportLibDeclaration> declarations = {});

// 旧入口：单一静态库目录（等价于只含一个 static_lib_dirs 的 profile，
// 支持库搜索沿用 libmeta 默认规则）。保留给自测/调试调用。
common::Result<StaticLibrarySet> load_static_libraries(
    const std::vector<std::string>& short_names,
    std::string_view project_dir,
    std::string_view static_lib_dir,
    bool allow_dynamic = false,
    std::span<const SupportLibDeclaration> declarations = {});

// 无元数据的 krnln 默认描述（仅用于模板自测/兜底；type_count=51）。
StaticLibraryInfo default_krnln_library();

// 小写短名（GetInterface/notify 前缀规则）。
std::string lowercase_short_name(std::string_view name);

// `foo_static.lib` → 同目录 `foo_static.res`（Windows 大小写不敏感）。
// 仅当静态库本身存在且配套 `.res` 也存在时返回完整路径；否则返回空。
// 用于静态编译把库资源作为 link 的普通 `.res` 输入（ECL 行为）。
std::string static_resource_path(std::string_view static_lib_path);

// 从链接器未解析符号列表里挑出有静态别名映射的项（大小写不敏感去重）。
// 未命中的符号原样忽略，由调用方按普通链接失败处理。
std::vector<StaticSymbolAlias> match_static_symbol_aliases(
    const StaticLibrarySet& libraries,
    const std::vector<std::string>& unresolved_symbols);

// 为给定别名生成 COFF32 thunk 对象：每个 symbol 处放
// `FF 25 <abs32 target>`（x86 jmp [target]），DIR32 重定位到 target。
// 只用于兼容历史改名命令，不改变 codegen 的符号命名。
common::Result<std::vector<std::uint8_t>> build_static_symbol_alias_object(
    const std::vector<StaticSymbolAlias>& aliases);

// 手册 §3 的静态库符号前缀：
//   - 文件名全小写；
//   - 数字开头前加 `_`（如 "7zip" → "_7zip"）；
//   - 含非 ASCII（汉字）文件名返回错误——当前静态编译版本不支持。
common::Result<std::string> static_library_prefix(std::string_view short_name);

}  // namespace ecxx::codegen
