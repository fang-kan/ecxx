// ecxx — 支持库控件类型属性描述（W24/P5）
//
// ECL 的 typeinfos_extra 中每个类型带一段 `property_count × 20B` 的属性表。
// 每项 20B 的实测布局（ECL OBJ vs 本机 .fne LIB_INFO 对照）：
//   +0x00  u32 = 0（原 LIB_PROPERTY_INFO 的三个指针字段被清零）
//   +0x04  u32 = 0
//   +0x08  u32 = 0
//   +0x0C  u32 = LIB_PROPERTY_INFO 第 4 个 dword（属性 id + 标志位，
//                 如 0xE00003E9 = id 1001；0x800003EB = 不可见属性）
//   +0x10  u32 = 0（第 5 个 dword 在 ECL 产物中恒为 0）
//
// 本模块按需从已安装的 `<短名>.fne/.fnr` 调用 GetNewInf 读取该表，
// 不依赖 tools/libmeta/*.json。64 位构建无法加载 32 位支持库，返回空表
// （调用方保持零填充，与旧行为一致）。
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::window::krnln {

// 单个属性描述（W25）：名字/egName + typeinfos_extra 中的 id/标志 dword。
struct ControlPropertyInfo {
    std::string name;     // UTF-8（LIB_PROPERTY_INFO.m_szName）
    std::string eg_name;  // ASCII/UTF-8（m_szEgName）
    std::uint32_t flags = 0;  // type | state<<16，与 typeinfos_extra 一致
};

// 返回 type_index（库内 0 基类型下标）的完整属性表。不可用/读取失败时
// 返回空表。结果按 `<短名>|type_index` 进程内缓存。
// 本函数按需从已安装 `<短名>.fne/.fnr` 的 GetNewInf 读取，不依赖
// tools/libmeta/*.json。
std::vector<ControlPropertyInfo> load_control_properties(
    std::string_view short_name, std::uint32_t type_index);

// 返回 type_index 的属性项第 4 dword（flags/id）。property_count 是该类型的
// 属性数；不可用/读取失败时返回空表。保留旧接口供 typeinfos 生成使用。
std::vector<std::uint32_t> load_control_property_flags(
    std::string_view short_name, std::uint32_t type_index,
    std::uint32_t property_count);

}  // namespace ecxx::window::krnln
