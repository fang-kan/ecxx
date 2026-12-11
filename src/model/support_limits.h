// ecxx — 支持库引用上限 / 模块 TAG 区间（中立模型头，G 批次 6）
//
// 原先定义在 codegen/module_ec_limits.h；writer 的 `.ec` 写库表只需要
// 这两个纯数据 struct，不应因此 include codegen（目录环 codegen↔writer）。
// 现下移到 model 且字段/布局完全不变；codegen/module_ec_limits.h 通过
// using 别名继续提供 `codegen::SupportLibraryLimits` 等旧名字，源码兼容。
#pragma once

#include <cstdint>
#include <string_view>

namespace ecxx::model {

struct SupportLibraryLimits {
    std::uint32_t command = 0;   // 命令数上限（0 = 无引用）
    std::uint16_t object = 0;    // 对象引用上限（类型序号，1 基）
    std::uint16_t constant = 0;  // 常量引用上限（下标 + 1）
};

// 0x0C 模块记录的一个 TAG 区间（对应 model::ModuleSpace / bind::ModuleTagSpace）。
// `tag >> 24 == 0x04` 的区间是模块方法 TAG 区间：这些方法体属于依赖模块，
// 其命令/常量/类型引用不计入消费者自身（own）。
struct ModuleEcTagSpace {
    std::uint32_t tag = 0;
    std::uint32_t count = 0;
};

// 核心支持库 krnln 的固定默认身份（非本机安装版本）。静态链接默认库与
// EPK 声明 `.ec` 的 0x300 库表都使用这组常量；集中一处避免漂移。
struct KrnlnLibraryIdentity {
    std::string_view short_name;
    std::string_view guid;
    std::string_view display_name;
    std::int32_t major;
    std::int32_t minor;
};

inline constexpr KrnlnLibraryIdentity kDefaultKrnlnIdentity{
    "krnln", "d09f2340818511d396f6aaf844c7e325", "系统核心支持库", 5, 7};

}  // namespace ecxx::model
