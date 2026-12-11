// ecxx — `.e` 完整容器组装（W27d1，FromE 路径）
//
// 布局依据 docs/reference/container-writer.md §1..§7（R10 实测规格）。
// 段数据来自已解析的 model/AST；0x300 复用 W27c2 write_program_segment，
// 其余段按 R10 从零写出（FromE 的原样保留段直接复制原始字节）。
#pragma once

#include "ast/ast.h"
#include "codec/emit_e.h"
#include "common/result.h"
#include "container/container.h"
#include "model/program_segment.h"
#include "model/resource_segment.h"
#include "model/support_limits.h"
#include "model/window_model.h"
#include "writer/program_writer.h"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ecxx::writer {

// FromTxt 严格回环的原始段（`配置.config.json` 的 `保真`）。
// 字段为空时保持既有默认行为（重建/默认 28B/不写段）。
// docs/reference/t2e-strict-roundtrip-plan.md §4.2 / §4.4 T4。
struct FromTxtFaithful {
    std::vector<std::uint8_t> symbol_names;     // 0x05 符号名段
    std::vector<std::uint8_t> edit_info;        // 0x09 编辑信息段
    std::vector<std::uint8_t> public_actions;   // 0x0B 公开动作段
    std::vector<std::uint8_t> groups;           // 0x0E 分组段
    std::vector<std::uint8_t> epkg_info;        // 0x0D 易包信息段
    std::vector<std::uint8_t> events;           // 0x0A 事件段
    std::vector<std::uint8_t> program_tail;     // 0x300 段尾 40B 原始字节
    // 0x0E 段头（严格回环）：IDE 保存的段名可能是历史名
    // （如 “编辑过滤器信息段”），与规范名 “分组” 不同；段头校验和
    // 也按原段名计算。携带 header_check(4B) + 原文 32B 名称字段。
    std::array<std::uint8_t, 32> group_name{};
    std::uint32_t group_header_check = 0;
    bool has_group_header = false;
    // `保真.程序集顺序`：parse_txt 已据此重排 代码/ 文件（AST 程序集表
    // 顺序即写出顺序）；这里保留字段以便 T4 契约完整。
    std::vector<std::string> assembly_order;
};

// FromTxt 工程元数据：0x200/0x100/0x300 配置字段与支持库表。
// 用户段尾 48B 为空时写默认 `01 00×47`。
struct FromTxtMeta {
    int program_type = 0;
    int language = 1;
    int inner_type = 1;
    int system_major = 5;
    int system_minor = 6;
    int project_major = 0;
    int project_minor = 0;
    std::string name;
    std::string description;
    std::string author;
    std::vector<std::uint8_t> user_tail;
    std::uint32_t program_head0 = 0;
    std::vector<SupportLibraryDescriptor> support_libraries;
    // E5：`图标.ico`（0x300 `[u32 iconLen][icon]`）。
    std::vector<std::uint8_t> icon;
    // 严格模式原样携带的段；默认全空 = 保持既有行为。
    FromTxtFaithful faithful;
    // 严格回环（`_e2t模式:"0xE"`）：程序表顺序/第二列/记录长度。
    bool strict = false;
    ProgramTableSet tables;
    // 支持库名串后的 2×u32 与 extension 区原始字节。
    std::array<std::uint32_t, 2> library_tail{};
    std::vector<std::uint8_t> extension;
    // 0x02 系统信息段 +28 之后的 32B（含 IDE 计数/大小字段；严格原样写）。
    std::span<const std::uint8_t> system_rest;
};

// FromTxt 0x0A 事件：窗口 TAG、目标 TAG、事件号、方法 TAG（16B/条）。
struct FromTxtEvent {
    std::uint32_t window_tag = 0;
    std::uint32_t target_tag = 0;
    std::uint32_t event_id = 0;
    std::uint32_t method_tag = 0;
};

// FromTxt 0x0C 模块记录的一个 TAG 空间区间（首 TAG + 符号数）。
struct FromTxtModuleSpace {
    std::uint32_t tag = 0;
    std::uint32_t count = 0;
};

// FromTxt 0x0C 模块记录：声明 `.ec` 的 stat 与导入时分配的 TAG 空间。
// path 由 t2e 按「工程内相对路径优先，否则绝对路径」写入；0x0F 只按
// modules.size() 写 8B 0/模块。
struct FromTxtModule {
    std::string name;   // .ec 0x200 工程名（空则文件名干）
    std::string path;   // 模块 .ec 路径（GBK 落盘）
    std::uint32_t file_size = 0;
    std::uint64_t file_time = 0;  // Windows FILETIME
    // 0x0C 记录 +16 的 u32；bit0 = `继续公开`，其他位原样写出。
    std::uint32_t flags = 0;
    std::vector<FromTxtModuleSpace> spaces;
};

struct ContainerWriteRequest {
    // 必填：绑定态 AST。
    const ast::Program* program = nullptr;
    // 可选：FromE 原始容器；提供时保留可选段/0x05/0x09 原始字节与段 flags。
    const container::Container* original = nullptr;
    // 可选：FromE 原始程序段模型与资源段模型。
    const model::ProgramSegment* program_model = nullptr;
    const model::ResourceSegment* resource_model = nullptr;
    // 可选：与 program->methods 一一对应的六段。为空且提供 program_model 时，
    // 从原始方法模型复制；两者都缺时按 AST 现算。
    std::span<const codec::MethodCodeBytes> method_sections{};
    // 非空：FromTxt 路径。0x400 常量由 AST 生成，0x500 由声明 TAG 生成。
    const FromTxtMeta* from_txt = nullptr;
    // 可选：FromTxt 窗口模型（TAG 已由 text::assign_window_tags 分配）。
    // 非空且含窗口时 0x400 写窗口记录，0x500 追加窗口对象/控件/菜单符号。
    const model::WindowSet* windows = nullptr;
    // 可选：FromTxt 0x0A 事件；非空时写出事件段。
    std::span<const FromTxtEvent> events{};
    // 可选：FromTxt 0x0C/0x0F 模块记录；非空时写出两个段（IDE 顺序：
    // 0x0C 后 0x0F）。为空时保留 FromE 原段/不写空段，维持 9 段产物。
    std::vector<FromTxtModule> modules;
    // `.ec` 真实模块公开面提升（C41-3b）：0x0B 记录（tag, action）。
    // 非空时覆盖源/保真 0x0B 的 action==1 过滤结果。
    std::vector<std::pair<std::uint32_t, std::uint32_t>>
        module_ec_public_actions;
    // `.ec` 真实模块 0x08 依赖模块名（u16 count + [u32 len][GBK name]）。
    // 非空时覆盖复制的源 0x08；为空保持现有复制/6B 0 行为。
    std::vector<std::string> module_ec_initial_modules;
    // IDE 样本 0x08 名字列表后的尾部字节（语义 [待验证]，按依赖数实测值）。
    std::vector<std::uint8_t> module_ec_initial_tail;
    // 真实模块 0x300 head0（IDE 实测 = 依赖模块 assemblies+methods+vars+
    // types+dlls+constants 计数之和；无提升时保持原值）。
    std::uint32_t module_ec_head0 = 0;
    // `.ec` 易模块容器（B16-1，docs/reference/ec-command-plan.md §3.1）：
    // 0x200 强制 +16=3、+24=1000；省略 0x05/0x09/0x0A/0x0E/0x0C/0x0F；
    // 0x0D/0x08 优先复制源段（缺失写 4×方法数 个 0 / 6B 0）；
    // 0x0B 只保留 action==1，为空时按公开类程序集重建，仍为空则省略。
    bool module_ec = false;
    // 调试版（`ec --debug-build`）：module_ec 时不清空 `_临时子程序`
    // 方法体；发布版行为不变。透传给 ProgramWriteRequest::debug_build。
    bool debug_build = false;
    // `.ec` 模块编译的 0x0D 外部易包映射（B18 C18-4）：与
    // `program->methods` 同序，空串表示本地方法，非空表示该方法的实现
    // 位于易包。非空时按 `[u32 len][GBK 名]` 逐方法写出（覆盖复制源段）。
    std::span<const std::string> epk_method_names{};
    // `.ec` 模块编译三上限（C25-5）：与 program_model->support_libs 同序；
    // 非空时覆盖对应支持库行的 command/object/constant limit。
    std::span<const model::SupportLibraryLimits> module_ec_limits{};
    // `.ec` 模块编译整表覆盖（C26-3 S1/S2）：行数可少于 program_model->
    // support_libs（只删末尾全 0 行）；提供时忽略 module_ec_limits。
    std::vector<SupportLibraryDescriptor> module_ec_libraries;
    bool module_ec_libraries_override = false;
    // S3/S4：`.e` 通路资源段条目首 4B（类型码）定点改写。offset 相对
    // 资源段起点；仅 FromE（resource_model）通路有效。
    struct ResourceTypePatch {
        std::size_t offset = 0;
        std::uint32_t type_code = 0;
    };
    std::vector<ResourceTypePatch> resource_type_patches;
    // 文本工程 `--lossy-gbk`：FromTxt 路径所有 UTF-8 → GBK 字段
    // （工程名/备注、窗口/控件/菜单、模块名/路径、支持库名等）遇到 GBK
    // 不可表示字符时替换为 '?'。默认严格，旧调用/产物不变。
    bool lossy_gbk = false;
};

// 按 R10 §1 的固定顺序从零组装完整 `.e`（含文件签名与 100B 段头）。
common::Result<std::vector<std::uint8_t>> write_container(
    const ContainerWriteRequest& request);

// FromTxt 窗口模型 → 0x400 资源段字节（窗口区 + 空常量表）。TAG 必须已
// 由 text::assign_window_tags 分配。供 txt→exe 通路把 form 模型渲染成带
// 原始条目字节的资源段，再由 WindowSet::from_resource 解析回窗口镜像；
// 与 t2e 写 `.e` 的窗口区渲染完全同源。
common::Result<std::vector<std::uint8_t>> render_txt_resource_windows(
    const model::WindowSet& windows);

struct ContainerRebuildStats {
    std::size_t segments = 0;
    double parse_ms = 0.0;  // 容器已装载后的 model + AST 解析耗时
    double build_ms = 0.0;  // 从零组装耗时
};

struct ContainerRebuildResult {
    std::vector<std::uint8_t> bytes;
    ContainerRebuildStats stats;
};

// FromE 回环：解析容器中的 0x300/0x400 与 AST，再从零组装整个容器。
common::Result<ContainerRebuildResult> rebuild_container(
    const container::Container& original);

}  // namespace ecxx::writer
