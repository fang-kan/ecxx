// ecxx — 模块公开面共享谓词与提取（C38-3 / R38）
//
// “公开性”在 t2e 声明、exe 模块导入、ec 产物与 ec-info 之间必须只有一套
// 判定。本文件只依赖 model（不依赖 ast/bind/writer），提供：
//   - 真实标志谓词（方法 attr&8、类型 flag&1、常量 flags&2、全局 flags&0x100、
//     DLL flag&2、窗口程序集 0x19、0x0B action=1）；
//   - 0x0C 模块依赖区间判定（排除消费者工程里的模块符号）；
//   - PublicSurface：外部可调用声明视图（供 ec-info 输出）。
//
// 注意：本层只“提取”，不负责写出；writer/prune 的产物行为暂不接入。
#pragma once

#include "model/module_segment.h"
#include "model/program_segment.h"
#include "model/resource_segment.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ecxx::model {

// ---------- 真实公开标志（.ec 产物口径） ----------

inline constexpr std::uint32_t kMethodPublicAttr = 0x8;
inline constexpr std::uint32_t kTypePublicFlag = 0x1;
// IDE 消费者 `.e` 中模块导入类型的标记位：黄金样本 test3.e 的 69 个模块
// 类型全部 flag=0x2（`src/text/tagmap_apply.cpp` 注释：“类型 marker
// 0x1 公开 / 0x2 模块导入”）。t2e 写声明桩时必须带 0x2，否则 IDE 工程树
// 把模块类型误显示为工程自身声明。
inline constexpr std::uint32_t kTypeImportFlag = 0x2;
inline constexpr std::uint16_t kConstantPublicFlag = 0x2;
inline constexpr std::uint32_t kDllPublicFlag = 0x2;
// B137：真实 IDE 消费者 `.e` 的 DLL 声明表中，由模块导入生成的声明桩带
// 0x4 标记（`src/text/tagmap_apply.cpp` 的“DLL flag 0x2 公开 / 0x4 模块
// 导入”）。ECL 判重（10131）只检查不带 0x4 的条目；带 0x4 的视为模块导入
// 符号、不参与重复检查。ecxx 证据：接单系统 22 条声明全 flag=0x4，ECL 编
// 译成功；同目录 `cons2.e`（flag 0）ECL 报 10131，仅把两处 flag 改 0x4 后
// ECL rc=1 产出 exe（docs/reference/b137-client-10131-audit.md）。
inline constexpr std::uint32_t kDllImportFlag = 0x4;
inline constexpr std::uint16_t kGlobalPublicFlag = 0x100;
inline constexpr std::uint16_t kGlobalImportFlag = 0x200;
inline constexpr std::uint32_t kPublicActionExport = 1;
inline constexpr std::uint32_t kClassAssemblySpace = 0x49;
inline constexpr std::uint32_t kWindowAssemblySpace = 0x19;

constexpr bool method_is_public(std::uint32_t attr) noexcept {
    return (attr & kMethodPublicAttr) != 0;
}
constexpr bool type_is_public(std::uint32_t flag) noexcept {
    return (flag & kTypePublicFlag) != 0;
}
constexpr bool constant_is_public(std::uint16_t flags) noexcept {
    return (flags & kConstantPublicFlag) != 0;
}
constexpr bool dll_is_public(std::uint32_t flag) noexcept {
    return (flag & kDllPublicFlag) != 0;
}
constexpr bool global_is_public(std::uint16_t flags) noexcept {
    return (flags & kGlobalPublicFlag) != 0;
}
constexpr bool class_attr_is_public(std::uint32_t attr) noexcept {
    return (attr & kTypePublicFlag) != 0;
}
constexpr bool is_class_assembly(std::uint32_t tag) noexcept {
    return (tag >> 24) == kClassAssemblySpace;
}
constexpr bool public_action_is_export(std::uint32_t action) noexcept {
    return action == kPublicActionExport;
}

// 0x0C 模块记录 (first,count) 是否覆盖 tag。真实 IDE 的序号计数器跨空间
// 共享，因此按低 24 位比较；跨空间只允许常量空间 0x18/0x28 互通。
bool module_range_contains(std::uint32_t first, std::uint32_t count,
                           std::uint32_t tag) noexcept;

// ---------- 提取策略 ----------

// 默认 = 外部公开 API（ec-info 口径）：真实标志 + 公开类继承闭包 +
// 排除 .e 的 0x0C 依赖区间。t2e/exe 的旧口径用 legacy_import()。
struct ModulePublicOptions {
    // 类公开性以 0x0B action=1 为准；无任何 action=1 时回退 attr&1 的 0x49。
    bool use_public_actions = true;
    bool fallback_class_flag = true;
    // 公开类保留祖先类（含私有基类）的 attr&8 方法。
    bool include_inherited_methods = true;
    // .e 模块源排除 0x0C 区间覆盖的依赖符号。
    bool exclude_imported_ranges = true;
    // 常量/全局按名字判公开（旧 module_import 口径，仅给后续重构用）。
    bool legacy_name_public = false;
    // 私有类里的 attr&8 方法当平坦公开方法（旧 t2e/prune 口径）。
    bool include_private_class_methods = false;
    // 窗口/资源是否对外暴露；模块外部视图恒 false。
    bool include_windows = false;

    static ModulePublicOptions legacy_import();
};

// ---------- 外部可调用声明视图 ----------

struct PublicParam {
    std::string name;
    std::uint32_t type_code = 0;
    std::uint16_t flags = 0;  // 参数参考位等原始标志
};

struct PublicMethod {
    std::uint32_t tag = 0;
    std::uint32_t owner = 0;
    std::uint32_t attr = 0;
    std::uint32_t return_type = 0;
    std::string name;
    std::string owner_name;
    std::vector<PublicParam> params;
    bool inherited = false;          // 来自公开类的祖先（含私有基类）
    std::uint32_t inherited_from = 0;
};

struct PublicClass {
    std::uint32_t tag = 0;
    std::uint32_t base = 0;
    std::uint32_t attr = 0;
    std::string name;
    // 自身 attr&8 方法 + 祖先 attr&8 方法；inherited 标记来源。
    std::vector<PublicMethod> methods;
};

struct PublicConstant {
    std::uint32_t tag = 0;
    std::uint16_t flags = 0;
    std::string name;
    ConstantKind kind = ConstantKind::Unknown;
    std::string value_summary;
};

struct PublicResource {
    std::uint32_t tag = 0;
    std::uint16_t flags = 0;
    std::string name;
    std::size_t bytes = 0;
};

struct PublicGlobal {
    std::uint32_t tag = 0;
    std::uint32_t type_code = 0;
    std::uint16_t flags = 0;
    std::string name;
};

struct PublicDll {
    std::uint32_t tag = 0;
    std::uint32_t flag = 0;
    std::uint32_t return_type = 0;
    std::string name;
    std::string dll_name;
    std::string function_name;
    std::vector<PublicParam> params;
};

struct PublicType {
    std::uint32_t tag = 0;
    std::uint32_t flag = 0;
    std::string name;
    std::vector<PublicParam> members;
};

struct PublicSurface {
    std::vector<PublicClass> classes;
    std::vector<PublicMethod> methods;  // 平坦公开子程序（owner 非 0x49）
    std::vector<PublicConstant> constants;
    std::vector<PublicResource> resources;
    std::vector<PublicGlobal> globals;
    std::vector<PublicDll> dlls;
    std::vector<PublicType> types;
    std::size_t public_action_count = 0;  // 0x0B action=1 记录数
    bool windows_exposed = false;
    std::string windows_reason = "EC module windows are private";
};

// 只依赖程序段/模块信息；resource 为空时 constants/resources 为空。
PublicSurface collect_public_surface(const ProgramSegment& program,
                                     const ModuleInfo* module_info,
                                     const ResourceSegment* resource,
                                     const ModulePublicOptions& options = {});
PublicSurface collect_public_surface(const ProgramSegment& program,
                                     const ModuleInfo* module_info,
                                     const ModulePublicOptions& options = {});

}  // namespace ecxx::model
