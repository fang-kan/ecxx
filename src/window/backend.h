// ecxx — 窗口后端接口（窗口后端隔离，G1b）
//
// 目标：核心 ast/codec/codegen/link 只依赖本头或平台无关的
// `model/*`，不得直接 include `window/krnln/*`。窗口工程由 CLI
// 选择具体后端（当前只有 krnln），program_object 只通过本接口调用。
//
// 无窗口工程不创建任何 WindowBackend 实例。
#pragma once

#include "common/result.h"
#include "model/window_model.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ecxx::libmeta {
struct StaticLibraryInfo;
}  // namespace ecxx::libmeta

namespace ecxx::window {

// 方法码里窗口对象引用的解析信息（用于载入窗口命令的隐式参数）。
// 平台无关：只描述 TAG/名称，不绑定具体支持库。
struct WindowVariableRef {
    std::uint32_t tag = 0;         // 符号表/代码中的窗口变量 TAG（可含）
    std::uint32_t object_tag = 0;  // 资源段窗口对象 TAG（0x52xxxxxx）
    std::uint32_t self_tag = 0;    // 窗口自身条目 TAG（0x06xxxxxx）
    // 控件/菜单条目的支持库类型码（如按钮 0x0001000B）；窗口/自身留 0。
    // 裸控件名（RefExpr 直接绑到控件 TAG）没有变量声明/属性访问可反查
    // 类型码，库命令实参 MDATA 的 dt 依赖该字段（§4.4）。
    std::uint32_t type_code = 0;
    // 控件/菜单所属窗口的对象 TAG（0x52xxxxxx）；窗口自身引用为 0。
    // 平铺程序集（非窗口程序集）方法里 `控件.属性` / `控件.命令()` 无法
    // 由方法 owner 反查窗口，按控件 TAG 全局唯一匹配到所属窗口（B130）。
    std::uint32_t owner_object_tag = 0;
    std::string name;              // UTF-8 窗口名（TAG 不匹配时按名回退）
};

// 0x0A 事件输入（按 .e 记录顺序）。target_tag 是窗口自身或控件/菜单 TAG。
struct WindowEventInput {
    std::uint32_t target_tag = 0;
    std::uint32_t event_id = 0;
    std::uint32_t method_tag = 0;
};

// 窗口镜像中待回填的方法偏移位置：offset 指向事件对的 u32 methodOffset
// 字段（相对 ecode 的偏移在链接前未知）。
struct WindowEventPatch {
    std::size_t offset = 0;
    std::uint32_t method_tag = 0;
};

// 类型表条目重定位需求：index 是类型表条目下标，interface_symbol 是
// GetInterface_<Type> 符号（如 `_krnln_GetInterface_Button@4`）。
struct WindowTypeInfoRelocation {
    std::uint32_t index = 0;
    std::string interface_symbol;
    // C28-2：+0x28（属性表）/ +0x2c（GetInterface）是否发重定位。窗口与
    // 控件条目沿用旧行为（两者都发）；数据型条目由 builder 按
    // property_count/has_interface 置位，Variant/Object 两者均为 false。
    bool relocate_property = true;
    bool relocate_interface = true;
};

// 后端生成的窗口运行期镜像：
//   eform            窗口单元表（窗口自身/控件/菜单/事件）
//   typeinfos        工程支持库类型表
//   typeinfos_extra  窗口/控件类型固定 blob
//   variables        方法码使用的窗口变量表（全部窗口）
struct WindowImage {
    bool has_window = false;
    std::uint32_t object_tag = 0;
    std::uint32_t self_tag = 0;
    std::string name;
    std::vector<std::uint8_t> eform;
    // 事件方法未能发射时的兜底版本（事件数全 0，保留控件/菜单）。
    std::vector<std::uint8_t> eform_no_events;
    std::vector<WindowEventPatch> event_patches;
    std::vector<std::uint32_t> event_method_tags;  // 去重、按首次出现顺序
    std::vector<WindowVariableRef> variables;
    std::size_t control_count = 0;
    std::size_t menu_count = 0;
    std::size_t event_count = 0;
    std::size_t skipped_events = 0;  // 目标/方法未解析，未写入 eform
    std::vector<WindowTypeInfoRelocation> typeinfo_relocations;
    std::vector<std::uint8_t> typeinfos;
    std::vector<std::uint8_t> typeinfos_extra;
    std::vector<std::string> warnings;  // 未解析控件类型/缺元数据等
};

// build_image 的输入选项（由 CLI 的窗口对象/事件解析结果构造）。
struct WindowBuildOptions {
    std::size_t index = 0;  // 取第 index 个窗口作为启动窗口
    std::vector<WindowEventInput> events;
    const std::vector<std::uint32_t>* address_slots = nullptr;
    const std::vector<libmeta::StaticLibraryInfo>* libraries = nullptr;
    // 类型码高字对应的**完整**库短名表（= program_library_names 顺序，
    // 含动态库与内部模块库）。libraries 可能因动态库不写 typeinfos 而
    // 被过滤，下标与类型码不一致；有本表时按短名解析再定位 libraries。
    const std::vector<std::string>* library_names = nullptr;
};

// 后端生成的启动钩子（仅合成启动，对齐 ECL `_EStartup`）：非模态载入
// 第一个窗口并泵消息循环。
struct WindowStartupHooks {
    std::vector<std::uint8_t> code;
    // 指向 `_krnl_MLoadBeginWin(对象 TAG)` 调用的 rel32 操作数。
    std::uint32_t loadwin_rel32_offset = 0;
    // R15-13：合成启动包装内紧随 LoadBeginWin 的 `_krnl_MMessageLoop()`
    // 调用点（ecode 内 rel32）。0xFFFFFFFF 表示未生成。
    std::uint32_t message_loop_rel32_offset = 0xFFFFFFFFu;
    // R15-12：合成启动（无显式 `_启动子程序`）的全局容器片段调用点。
    // init 在窗口载入之前执行；cleanup 在消息循环返回之后、`xor
    // eax,eax` 之前执行。0xFFFFFFFF 表示未生成对应调用。
    std::uint32_t lifecycle_init_call_rel32_offset = 0xFFFFFFFFu;
    std::uint32_t lifecycle_cleanup_call_rel32_offset = 0xFFFFFFFFu;
};

// 发射上下文（最小占位）。image 为输入；
// startup_hooks / typeinfos / typeinfos_extra / typeinfo_relocations
// 为可选输出指针，后端按需填写，nullptr 表示不输出该项。
struct EmitContext {
    // image 可为 nullptr（非窗口工程）：此时后端只按 libraries +
    // used_type_codes 构建数据型 typeinfos（C28-2）。
    const WindowImage* image = nullptr;
    // R15-12：合成启动需要包一层全局容器生命周期调用（init 在 LoadWin
    // 前、cleanup 在 LoadWin 返回后）。
    bool synthetic_lifecycle = false;
    WindowStartupHooks* startup_hooks = nullptr;
    std::vector<std::uint8_t>* typeinfos = nullptr;
    std::vector<std::uint8_t>* typeinfos_extra = nullptr;
    std::vector<WindowTypeInfoRelocation>* typeinfo_relocations = nullptr;
    // G 批次 10：数据型库类型条目（C28-2）由 codegen 在 backend 返回窗口
    // 条目后统一追加；EmitContext 不再向窗口后端传入 libmeta/类型码。
};

// 窗口后端。当前实现：krnln（eform/typeinfos/MLoadBeginWin）。
class WindowBackend {
public:
    virtual ~WindowBackend() = default;

    // 平台无关的窗口模型 → 后端运行期镜像（eform/类型表等）。
    virtual common::Status build_image(const model::WindowSet& windows,
                                       const WindowBuildOptions& options,
                                       WindowImage& out) const = 0;

    // 合成启动钩子（MLoadBeginWin + MMessageLoop；仅合成启动调用）。
    virtual common::Status emit_startup_hooks(EmitContext& context) const = 0;

    // 类型/接口表发射。
    virtual common::Status emit_type_tables(EmitContext& context) const = 0;

    virtual const char* name() const = 0;  // "krnln"
};

}  // namespace ecxx::window
