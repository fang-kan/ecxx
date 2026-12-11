// ecxx — krnln 窗口运行期启动表（W23a/W23b，G1b 迁入 window/krnln）
//
// 从 model::WindowSet 的 0x400 窗口模型生成三块运行期数据：
//   eform          CWinIDManger::Serialize 反序列化的窗口单元表；
//   typeinfos      工程支持库类型表（krnln 51 项在前，扩展库按元数据追加）；
//   typeinfos_extra 窗口类型固定 blob + 实际用到的控件类型名/属性项。
//
// eform 布局（obj-templates §10、et ecl-static-tables §5）：
//   [u32 8N][窗口对象 TAG × N][槽位 × (N+1)]
//   [窗口块：asm][namelen=0][remarklen=0][n][total][self TAG][TAG 表][0][偏移表]
//   条目区：[自身条目][u32 控件条目长][控件条目]...
//   自身/控件条目 = 0x400 条目前缀（到 state，地址清零）+ 事件 tail
//                   + 属性扩展（extension_raw；控件末 4B tail_raw 仅在
//                     extension_tail_is_property=true 时追加，因为非最后
//                     条目的 4B 是条目间链接）。仅 extension_is_property=true
//                     的 txt `扩展数据` 或 `.e` 属性块追加，事件表/运行期
//                     扩展不重复写入；
//   tail = u32 0, u32 eventCount, u32 0,
//          eventCount × {u32 methodOffset, u32 nextEventId}, 16B 0。
// W23b 支持控件/菜单条目与 0x0A 事件；方法偏移在 generate_program_object
// 内由实际 ecode 偏移回填（event_patches）。
//
// 本文件属于 krnln 后端实现；核心代码不得直接 include。
#pragma once

#include "common/result.h"
#include "window/backend.h"
#include "model/window_model.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ecxx::libmeta {
struct StaticLibraryInfo;
}  // namespace ecxx::libmeta

namespace ecxx::window::krnln {

// 取第 index 个窗口生成启动镜像。无窗口返回 has_window=false。
// 窗口自身条目不足到 state 的前缀时返回失败。
// events 为空时生成 n>1 的控件/菜单条目但不含事件（test5 等）。
// libraries 为工程支持库静态描述（顺序 = AST program.libraries）。为空时
// 使用无元数据的 krnln 默认描述，只能生成窗口类型条目。
common::Result<WindowImage> build_window_launch(
    const model::WindowSet& windows, std::size_t index,
    const std::vector<WindowEventInput>& events,
    const std::vector<std::uint32_t>* address_slots = nullptr,
    const std::vector<libmeta::StaticLibraryInfo>* libraries = nullptr,
    const std::vector<std::string>* library_names = nullptr);

// 多窗口启动镜像：eform 表头为 [u32 8N][窗口对象 TAG × N][地址槽 × (N+1)]，
// 随后按 indices 顺序逐个窗口 unit，相邻 unit 之间写 4B link（0）。
// indices 必须已去重且按资源顺序升序；startup_index 指定 object_tag/
// self_tag/name（启动包装载入的窗口），也必须出现在 indices 中。
// 事件按 target_tag 归组到各窗口；未匹配任何窗口的事件计入 skipped。
common::Result<WindowImage> build_window_launch(
    const model::WindowSet& windows,
    const std::vector<std::size_t>& indices, std::size_t startup_index,
    const std::vector<WindowEventInput>& events,
    const std::vector<std::uint32_t>* address_slots = nullptr,
    const std::vector<libmeta::StaticLibraryInfo>* libraries = nullptr,
    const std::vector<std::string>* library_names = nullptr);

// 由窗口模型建立方法码使用的窗口变量表（全部窗口）。
std::vector<WindowVariableRef> make_window_variable_refs(
    const model::WindowSet& windows);

// 生成窗口启动前缀机器码（仅合成启动：无显式 `_启动子程序`）：
// 先（可选）`call <init 片段>` 构造全局容器，按
// `_krnl_MLoadBeginWin(对象 TAG)` + `_krnl_MMessageLoop()` 非模态载入
// 并泵消息，循环返回后（可选）`call <cleanup 片段>` 析构。
// 显式启动工程不再前置自动载入窗口（C82-3，按 ECL 实测行为）。
common::Result<WindowStartupHooks> make_window_wrapper(
    std::uint32_t object_tag, bool synthetic_lifecycle = false);

}  // namespace ecxx::window::krnln
