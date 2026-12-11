// ecxx — 支持库 typeinfos 类型表构建（C28-2）
//
// ECL 只为“实际用到的支持库类型”填 56B typeinfos 条目与 typeinfos_extra；
// krnln 运行期 `取对象类型`(#651) 走 Notify(1002) → 查表返回条目，再取
// 条目 +0x00 的类型名。本模块把“类型码 → 条目/名字/egName/属性表/接口
// 重定位”的通用规则集中在一处，窗口工程（窗口/控件/菜单条目已由窗口后端
// 填好）与非窗口工程（只有数据型库类型）走同一个 builder。
#pragma once

#include "codegen/static_libs.h"
#include "common/result.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ecxx::codegen {

inline constexpr std::uint32_t kTypeInfoEntrySize = 56;

// 新填条目的重定位需求（index = typeinfos 条目下标）。
// +0x00/+0x04 恒指向 typeinfos_extra；+0x28 仅 property_count>0；
// +0x2c 仅 has_interface。
struct TypeInfoRelocation {
    std::uint32_t index = 0;
    bool relocate_property = false;
    bool relocate_interface = false;
    std::string interface_symbol;
};

struct TypeInfoTable {
    std::vector<std::uint8_t> typeinfos;
    std::vector<std::uint8_t> typeinfos_extra;
};

// 与 templates.cpp / make_window_typeinfos 相同的总条目口径：
// Σ 各库 type_count；全为 0 时回退 krnln 的 51 项。
std::uint32_t type_table_total_types(
    const std::vector<StaticLibraryInfo>& libraries);

// 按 used_type_codes 追加数据型库类型条目。
//   - table 可预含窗口/控件/菜单条目（窗口工程），新条目追加到既有
//     typeinfos_extra 之后，已填条目（+0x00 或 +0x04 非 0）不覆盖；
//   - used 按全局下标升序处理，保证 typeinfos_extra 顺序与 ECL 一致；
//   - 解析规则：high = code>>16，lib = high<=1 ? 0 : high-1，local = low-1，
//     越界/缺元数据跳过并给出警告；
//   - 无窗口且没有任何可解析类型时保持 table 原样（可两者皆空，templates
//     会填全 0，不改变原有产物字节）。
common::Result<TypeInfoTable> build_used_type_table(
    const std::vector<StaticLibraryInfo>& libraries,
    std::span<const std::uint32_t> used_type_codes, TypeInfoTable table,
    std::vector<TypeInfoRelocation>* relocations,
    std::vector<std::string>* warnings);

// C39-3（S–M）：`--epk-dispatch` 下对**所有已声明库的全部类型**做“仅名字”
// 注册：只写 56B 条目的 +0x00 名字、+0x04 egName、+0x14 state，跳过
// +0x24 属性数 / +0x28 属性表 / +0x2C GetInterface（不产生未引用的
// GetInterface 重定位，也不改变条目尺寸）。已填条目（+0/+4 非 0）保持。
// 这样 EPK 模块的 `取对象类型`（高字 ≤1 回退静态实现）能查到 krnln 的
// `变体型`/`对象` 等名字。普通 exe 不调用。
// relocations：每个新填条目记录 +0x00/+0x04 的 DIR32 重定位需求（与
// build_used_type_table 相同机制；不填属性/接口）。缺少重定位会把
// typeinfos_extra 的字节偏移当作指针 → 运行期崩溃。
common::Result<TypeInfoTable> build_names_only_type_table(
    const std::vector<StaticLibraryInfo>& libraries, TypeInfoTable table,
    std::vector<TypeInfoRelocation>* relocations,
    std::vector<std::string>* warnings);

}  // namespace ecxx::codegen
