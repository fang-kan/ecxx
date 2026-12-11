// ecxx — krnln 窗口后端（W23a/W23b，G1b）
//
// 当前支持库窗口方案：eform + typeinfos + MLoadBeginWin 启动钩子。
// 实现 window::WindowBackend；核心代码只经接口使用。
#pragma once

#include "window/backend.h"

namespace ecxx::window {

class KrnlnBackend final : public WindowBackend {
public:
    common::Status build_image(const model::WindowSet& windows,
                               const WindowBuildOptions& options,
                               WindowImage& out) const override;
    // W23：多窗口 eform。indices 为要嵌入的窗口（去重、升序），
    // startup_index 为启动窗口（options.index 的替代）。
    common::Status build_image_multi(
        const model::WindowSet& windows,
        const std::vector<std::size_t>& indices, std::size_t startup_index,
        const WindowBuildOptions& options, WindowImage& out) const;
    common::Status emit_startup_hooks(EmitContext& context) const override;
    common::Status emit_type_tables(EmitContext& context) const override;
    const char* name() const override;
};

}  // namespace ecxx::window
