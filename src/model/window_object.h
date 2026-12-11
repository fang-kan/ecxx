// ecxx — 全局窗口对象表 / 窗口↔程序集绑定 / 0x0A 事件映射（W5c）
//
// 窗口模型（W5b 的 WindowModel）只描述资源段 0x400 的窗口记录；本层把
// 每条窗口记录实例化为一个**全局窗口对象**，并按 TAG（不按名字猜）绑定到
// 0x300 程序集。0x0A 事件表 16B/条：
//
//   (窗口 TAG, 目标 TAG, 事件号, 方法 TAG)
//
// 窗口 TAG 是资源段窗口头的对象 TAG（0x52xxxxxx）；目标 TAG 可以是窗口自身
// TAG 或控件/菜单 TAG（原样保留关系）；方法 TAG 必须在窗口绑定的程序集或其
// 基类程序集中存在。窗口对象名进入全局命名空间：项目内唯一，且不得与
// 全局变量/程序集/常量/数据类型/DLL 命令等顶层名字冲突。
//
// 本层不做窗口属性/方法 codegen（W23–W25），只建立对象表、绑定表与事件表。
#pragma once

#include "ast/ast.h"
#include "common/result.h"
#include "model/module_segment.h"
#include "model/program_segment.h"
#include "model/window_model.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ecxx::model {

inline constexpr std::uint32_t kNoWindowIndex = 0xFFFFFFFFu;

// 一条 0x0A 事件记录及其解析结果。
struct WindowEventBinding {
    std::uint32_t window_tag = 0;  // 0x52xxxxxx 窗口对象 TAG
    std::uint32_t target_tag = 0;  // 窗口自身 TAG 或控件/菜单 TAG
    std::uint32_t event_id = 0;    // 事件号（库事件表下标）
    std::uint32_t method_tag = 0;  // 方法 TAG

    // 归组/解析结果；kNoWindowIndex 表示未归组/未解析。
    std::uint32_t window_object_index = kNoWindowIndex;
    std::uint32_t method_index = kNoWindowIndex;  // 源程序 methods 下标
    bool method_found = false;
    bool target_is_control = false;  // 目标为控件/菜单（非窗口自身）
    std::string method_name;
    std::string method_assembly_name;  // 定义该方法的程序集（含基类）
};

// 全局窗口对象（单例）。tag 来自资源段窗口头对象 TAG。
struct WindowObject {
    std::uint32_t tag = 0;
    std::string name;
    std::uint32_t asm_tag = 0;
    std::string asm_name;
    std::uint32_t window_model_index = 0;  // WindowSet.windows 下标
    std::vector<WindowEventBinding> events;
};

struct WindowDiagnostic {
    std::string code;
    std::uint32_t window_object_index = kNoWindowIndex;
    std::uint32_t event_index = kNoWindowIndex;  // WindowObjectSet.events 下标
    std::uint32_t tag = 0;                        // 相关窗口/方法/目标 TAG
    std::string message;
};

struct WindowObjectSet {
    std::vector<WindowObject> objects;
    // 窗口绑定的程序集 TAG（首次出现顺序、去重），供后续隐式接收者使用。
    std::vector<std::uint32_t> window_assembly_tags;
    // 全部 0x0A 事件（原始顺序），包含未归组事件。
    std::vector<WindowEventBinding> events;
    std::vector<WindowDiagnostic> diagnostics;

    std::uint32_t bound_objects = 0;        // 成功绑定程序集的窗口对象数
    std::uint32_t missing_events = 0;        // 方法/窗口解析失败的事件数
    std::uint32_t unknown_targets = 0;       // 目标 TAG 不在窗口内的记录数
    std::uint32_t assembly_missing = 0;      // 程序集绑定失败窗口数
    std::uint32_t assembly_ambiguous = 0;    // 程序集 TAG 多候选窗口数
    std::uint32_t name_conflicts = 0;        // 窗口对象名冲突数
    std::uint32_t object_tag_duplicates = 0; // 窗口对象 TAG 重复数
    std::uint32_t errors = 0;                // 诊断中的错误总数

    bool ok() const noexcept { return errors == 0; }
    std::size_t event_count() const noexcept { return events.size(); }
};

// 由 0x300 程序段模型建立窗口对象/事件映射。events 来自 ModuleInfo 的
// 0x0A 事件表解析结果（可含模块窗口事件）。
common::Result<WindowObjectSet> build_window_objects(
    const WindowSet& windows, const ProgramSegment& program,
    const ModuleInfo& modules);

// 由 AST 程序集/方法建立同一模型。TAG/名称与 ProgramSegment 版本一致。
common::Result<WindowObjectSet> build_window_objects(
    const WindowSet& windows, const ast::Program& program,
    const ModuleInfo& modules);

// 诊断码。
const char* window_diagnostic_code_assembly_missing() noexcept;
const char* window_diagnostic_code_assembly_ambiguous() noexcept;
const char* window_diagnostic_code_name_duplicate() noexcept;
const char* window_diagnostic_code_object_tag_duplicate() noexcept;
const char* window_diagnostic_code_event_window_unknown() noexcept;
const char* window_diagnostic_code_event_target_unknown() noexcept;
const char* window_diagnostic_code_event_target_missing() noexcept;

}  // namespace ecxx::model
