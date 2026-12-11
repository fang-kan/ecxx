// ecxx — 窗口/控件/菜单/程序集 TAG 桥接（W26b2）
//
// 输入是绑定态 AST（bind 已分配方法/变量/常量等 TAG）与 form.json 解析出的
// W5b WindowSet。本层把窗口资源需要的四类对象 TAG 统一为规范空间：
//
//   窗口对象 0x52xxxxxx、窗口自身条目 0x06xxxxxx、
//   控件 0x16xxxxxx、菜单 0x26xxxxxx。
//
// 序号从 0x010001 起，窗口对象/自身按窗口记录顺序（配置 `窗口顺序` 优先），
// 控件/菜单在全部窗口内分别单调递增。窗口程序集改为 0x19xxxxxx（非窗口
// 程序集保持 bind 结果），`attr` 写所属窗口对象 TAG，方法 owner 同步重映射。
//
// W26a 的 form.json 不携带 TAG，因此无法从 `结构保留`/名称恢复原 TAG；
// 这里总是按规范重新分配。窗口对象 TAG 变更会同步改写 AST 中引用窗口的 Ref。
#pragma once

#include "ast/ast.h"
#include "common/result.h"
#include "model/window_model.h"

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace ecxx::text {

struct WindowTagStats {
    std::size_t windows = 0;
    std::size_t controls = 0;
    std::size_t menus = 0;
    std::size_t window_assemblies = 0;
    std::size_t unresolved_classes = 0;
    std::size_t refs_remapped = 0;
    std::vector<std::string> warnings;
};

// class_names 与 windows.windows 一一对应（来自 ParseTxtProject.windows 的
// `类名`，可空；为空时按 `_<窗口名>_` 方法前缀推断）。
// 成功返回时 WindowSet 的 asm/object/self/控件/菜单 TAG 与 AST 程序集已就绪，
// 可直接交给 writer 写 0x300/0x400/0x500。
common::Result<WindowTagStats> assign_window_tags(
    ast::Program& program, std::span<const std::string> class_names,
    model::WindowSet& windows);

}  // namespace ecxx::text
