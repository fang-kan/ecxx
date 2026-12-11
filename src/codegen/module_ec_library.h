// ecxx — `ecxx ec` 库表 S1/S2：元数据刷新与末尾零行删除（C26-3）
//
// 依据 docs/reference/b26-ec-library-rewrite.md §3 R5.1/R5.4、§5 S1/S2：
//   S1：保留行的 GUID/主版本/次版本/显示名刷新为**本机已安装库**（按短名
//       定位，GUID 严格匹配；版本只拒绝“声明高于安装”）。缺库/不符报错，
//       不静默保留源 `.e`/依赖 `.ec` 的旧串。
//   S2：只允许删除**末尾连续**三上限全 0 的行（不移动任何旧下标）；
//       有窗口/资源（windows>0）时禁止删除，只告警。
// S3（C31-1）：按 r31-ec-s3.md §3.3 构造 U→F——own 全 0 的声明行删除，
// 依赖模块行按 0x0C 正序追加/合并，三上限逐字段 max；返回 U→F map 供方法
// 码/类型码/0x400 重映射。S2 的“只裁末尾”保留为独立纯函数。
// 本模块不写容器；writer 通过“整表覆盖”通道接收结果。
#pragma once

#include "codegen/module_ec_limits.h"
#include "common/result.h"
#include "model/program_segment.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::codegen {

// 一行最终库表（三上限已由 scan_module_ec_limits 合并依赖后确定）。
struct ModuleEcLibraryRow {
    std::string short_name;
    std::string guid;
    std::string major;
    std::string minor;
    std::string display_name;
    SupportLibraryLimits limits;
};

// S3-lite（C28-3）：库索引空间 U 的一行来源。
//   - `declared=true`：消费者声明库表行，刷新元数据时沿用 S1 的版本校验；
//   - `declared=false`：由 0x0C 模块依赖 `.ec` 首次引入的追加行，只校验
//     GUID（版本串来自依赖 `.ec`，不用于拒绝本机安装）。
struct ModuleEcLibrarySource {
    std::string short_name;
    std::string guid;
    std::string major;
    std::string minor;
    bool declared = false;
};

// 构造库索引空间 U：声明行**原样、按顺序**在前（不去重、不删行），
// 再按 `module_tables` 顺序（0x0C 模块顺序，每项是该依赖 `.ec` 的库表
// 顺序）追加“短名/GUID 尚不存在”的行。短名大小写不敏感、GUID 去
// `{}`/`-`/空格后比较；GUID 命中优先。
std::vector<ModuleEcLibrarySource> build_module_ec_library_space(
    std::span<const model::SupportLib> declared,
    std::span<const std::vector<model::SupportLib>> module_tables);

// 末尾连续三上限全 0 的行数（不修改输入）。
std::size_t module_ec_zero_tail(std::span<const SupportLibraryLimits> limits);

struct ModuleEcTrimPlan {
    std::size_t keep = 0;     // 应保留的行数
    std::size_t zero_tail = 0;  // 末尾连续全 0 行数
    bool removed = false;     // 确实删除（无窗口且 zero_tail>0）
    bool blocked_by_windows = false;  // 有窗口：保留并应由调用方告警
};

// S2 计划：has_windows 时只报告 blocked_by_windows，不删除。
ModuleEcTrimPlan plan_module_ec_trailing_trim(
    std::span<const SupportLibraryLimits> limits, bool has_windows);

// S1：按 `model.support_libs` 的顺序与短名读取本机库，返回刷新后的行。
// `limits` 与 model.support_libs 同序（可短于它：缺项按 0 处理）。
// 缺库、GUID 不符、声明版本高于安装 → 失败（调用方报错并中止）。
common::Result<std::vector<ModuleEcLibraryRow>>
refresh_module_ec_libraries(const model::ProgramSegment& model,
                            std::span<const SupportLibraryLimits> limits,
                            std::string_view project_dir);

// S3-lite：按库索引空间 U 刷新整表（声明行 + 依赖独占追加行）。
// `limits` 与 `space` 同序（可短于它：缺项按 0 处理）。缺库/GUID 不符
// 一律失败；声明行仍拒绝“声明版本高于安装”，追加行只校验 GUID。
common::Result<std::vector<ModuleEcLibraryRow>>
refresh_module_ec_libraries(std::span<const ModuleEcLibrarySource> space,
                            std::span<const SupportLibraryLimits> limits,
                            std::string_view project_dir);

// S3 最终库表 F 的一行（来源 = 存活声明行或依赖模块行）。
struct ModuleEcFinalRow {
    std::string short_name;
    std::string guid;
    std::string major;
    std::string minor;
    bool declared = false;  // true 时刷新元数据沿用 S1 的版本校验
    SupportLibraryLimits limits;
};

// S3：U → F 计划。`rows` 即最终写出的库表顺序；`map` 与 U 同序，
// 值为 F 行下标（-1 = 该 U 行在 F 中没有任何同身份行）。
struct ModuleEcFinalPlan {
    std::vector<ModuleEcFinalRow> rows;
    std::vector<std::int32_t> map;
    std::size_t removed = 0;
};

// 依据 docs/reference/r31-ec-s3.md §3.3：
//   1. 声明行 own == {0,0,0} 删除；其余按源顺序进入 F；
//   2. 模块表按 0x0C 正序、每表库表正序追加；身份命中存活行则三上限
//      逐字段 max 到该行，否则追加为模块行（被删声明行的同身份模块行
//      也追加，hidstub/depx 证据）；
//   3. 身份 = normalize_guid，空 GUID 回退 lower(short_name)；
//   4. map 按身份反查 F（被删声明行若同身份模块行存在，仍映射到该行，
//      保证方法码 lib 下标可解析）。
common::Result<ModuleEcFinalPlan> plan_module_ec_final(
    std::span<const ModuleEcLibrarySource> space,
    std::span<const SupportLibraryLimits> own_limits,
    std::span<const std::vector<model::SupportLib>> module_tables);

}  // namespace ecxx::codegen
