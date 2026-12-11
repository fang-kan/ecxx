// ecxx — `ecxx ec` 模块编译三上限重算（C25-5）
//
// 依据 docs/reference/b25-ec-limits.md §2.1–§2.5、§4：
//   command  = 库内被引用命令的最大 0 基序号 + 1（含 返回/赋值/连续赋值，
//              排除整个 `_临时子程序` 方法）；
//   object   = 声明表中库类型码低 16 位（清数组位后）的最大值（1 基）；
//   constant = 库常量 0 基下标最大值 + 1。
//
// 纯 AST、O(节点数) 单次扫描；依赖 `.ec` 只读取 0x300 ProgramSegment 头，
// 不读 libmeta/JSON。依赖行按 GUID 优先、短名兜底归并到库索引空间；
// 库索引空间未提供的行不新增（S4 完整库表重写不在本任务范围）。
//
// S3（C31-1）：`.e`/txt 的“模块内联代码”使用扩展库索引空间 U
// （声明库表 + 按 0x0C 模块顺序追加的依赖 `.ec` 新增库）。调用方通过
// `library_space` 传入 U 的短名/GUID；为空时回退到 `program.libraries`
// （旧行为）。返回的 `libraries` 与 U 同序，因此 U 中声明表之外的行的
// 类型码/命令/常量引用也会按正确行号累计。
// `own_libraries` 只含消费者自身引用（模块方法按 0x0C 0x04 区间排除），
// 是 S3 删除声明行的唯一依据；依赖 `.ec` 头只并入 `libraries`。
#pragma once

#include "ast/ast.h"
#include "model/program_segment.h"
#include "model/support_limits.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ecxx::codegen {

// G6：两个纯数据 struct 已下移到 model/support_limits.h（writer 共用，
// 避免 writer→codegen 目录依赖）。别名保持 codegen:: 旧名源码兼容。
using model::ModuleEcTagSpace;
using model::SupportLibraryLimits;

// 库索引空间 U 的一行身份：按 GUID 优先、短名兜底匹配依赖 `.ec` 行。
struct ModuleEcLibraryIdentity {
    std::string short_name;
    std::string guid;  // 可空（空 GUID 只按短名匹配）
};

struct ModuleEcLimitResult {
    // 与库索引空间 U 同序；= own_libraries 再与依赖 `.ec` 头逐字段 max。
    std::vector<SupportLibraryLimits> libraries;
    // 与 U 同序：只含**消费者自身**引用（声明表类型码、消费者自有方法体、
    // 消费者自有 0x400 组件类型码）。S3 声明行删除只看这一份。
    std::vector<SupportLibraryLimits> own_libraries;
    // 坏输入（常量下标 + 1 超过 u16 等）；非空时调用方必须报错而不是截断。
    std::vector<std::string> errors;

    bool ok() const noexcept { return errors.empty(); }
};

// original_model：`.e` 通路的 0x300 模型，用 `program.method_model_indices`
// 回退到原始方法名（识别 `_临时子程序`）；txt 通路可传 nullptr，此时使用
// AST 名与 `hidden_method_original_names`。
// dependencies：依赖 `.ec` 的 0x300 模型（顺序无关；缺失的依赖由调用方
// 决定 warning/报错，本函数不读文件）。
// library_space：库索引空间 U（声明表前缀 + 依赖独占库）；为空时使用
// `program.libraries`（旧行为）。
// module_method_spaces：0x0C 模块记录的 TAG 区间；`tag >> 24 == 0x04` 的
// 区间内方法（按方法 TAG 判定，另含 owner 落在 0x09 区间的兜底）整棵方法
// （返回/参数/局部/方法体）不计入 own。
// window_type_codes：消费者自有 0x400 窗口/控件/菜单条目的类型码；计入
// object 上限（S3 证据 winown）。
// debug_build：`ec --debug-build` 保留 `_临时子程序` 方法体时，其命令/
// 对象/常量引用也必须计入三上限（发布版仍整棵排除，R1/p45）。
ModuleEcLimitResult scan_module_ec_limits(
    const ast::Program& program,
    const model::ProgramSegment* original_model = nullptr,
    std::span<const model::ProgramSegment> dependencies = {},
    std::span<const ModuleEcLibraryIdentity> library_space = {},
    std::span<const ModuleEcTagSpace> module_method_spaces = {},
    std::span<const std::uint32_t> window_type_codes = {},
    bool debug_build = false);

}  // namespace ecxx::codegen
