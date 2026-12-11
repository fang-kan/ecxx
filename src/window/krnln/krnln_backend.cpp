// ecxx — krnln 窗口后端实现（G1b）
#include "window/krnln/krnln_backend.h"

#include "window/krnln/window_launch.h"

namespace ecxx::window {

common::Status KrnlnBackend::build_image(const model::WindowSet& windows,
                                         const WindowBuildOptions& options,
                                         WindowImage& out) const {
    auto image = krnln::build_window_launch(
        windows, options.index, options.events, options.address_slots,
        options.libraries, options.library_names);
    if (!image.ok()) return image.status();
    out = image.take();
    out.variables = krnln::make_window_variable_refs(windows);
    return {};
}

common::Status KrnlnBackend::build_image_multi(
    const model::WindowSet& windows, const std::vector<std::size_t>& indices,
    std::size_t startup_index, const WindowBuildOptions& options,
    WindowImage& out) const {
    auto image = krnln::build_window_launch(
        windows, indices, startup_index, options.events, options.address_slots,
        options.libraries, options.library_names);
    if (!image.ok()) return image.status();
    out = image.take();
    out.variables = krnln::make_window_variable_refs(windows);
    return {};
}

common::Status KrnlnBackend::emit_startup_hooks(EmitContext& context) const {
    if (context.image == nullptr || context.startup_hooks == nullptr) {
        return common::Status::failure(
            "krnln window backend: emit_startup_hooks 缺少 image/hooks");
    }
    auto hooks = krnln::make_window_wrapper(context.image->object_tag,
                                            context.synthetic_lifecycle);
    if (!hooks.ok()) return hooks.status();
    *context.startup_hooks = hooks.take();
    return {};
}

common::Status KrnlnBackend::emit_type_tables(EmitContext& context) const {
    // G 批次 10：这里只交出窗口/控件/菜单条目；`用到的数据型库类型`
    // （C28-2）由 codegen 在 backend 返回后统一追加（type_table.cpp），
    // 窗口后端不再依赖 codegen/type_table.h。
    if (context.typeinfos != nullptr) {
        *context.typeinfos =
            context.image != nullptr ? context.image->typeinfos
                                     : std::vector<std::uint8_t>{};
    }
    if (context.typeinfos_extra != nullptr) {
        *context.typeinfos_extra =
            context.image != nullptr ? context.image->typeinfos_extra
                                     : std::vector<std::uint8_t>{};
    }
    if (context.typeinfo_relocations != nullptr) {
        *context.typeinfo_relocations =
            context.image != nullptr
                ? context.image->typeinfo_relocations
                : std::vector<WindowTypeInfoRelocation>{};
    }
    return {};
}

const char* KrnlnBackend::name() const { return "krnln"; }

}  // namespace ecxx::window
