// ecxx — AST → 文本工程（e2t，W13）
//
// 依据 docs/reference/text-project.md（R8）与真实 etecmd e2t 产物。
// 支持绑定态（parse_e）与未绑定态（parse_txt，后续 W13b）AST：
// 引用优先用 Ref.name；缺失时用 TAG 表 / 0x500 符号表 / 窗口名回填。
//
// 输出：
//   配置.config.json、全局变量.e.txt、常量.e.txt、自定义类型.e.txt、
//   DLL.e.txt、代码/<程序集>.<kind>.e.txt、资源/资源.desc.json（及资源文件）。
// 所有文件 UTF-8 BOM；文本文件 CRLF；JSON 末尾无换行。
#pragma once

#include "ast/ast.h"
#include "common/result.h"
#include "model/program_segment.h"
#include "model/resource_segment.h"
#include "text/project_meta.h"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ecxx::model {
struct EventRecord;
struct WindowSet;
}  // namespace ecxx::model

namespace ecxx::text {

struct TextFile {
    std::string path;                  // 相对工程根，`\` 分隔
    std::vector<std::uint8_t> bytes;   // 已含 BOM
};

struct TextProject {
    std::vector<TextFile> files;
    std::string warning;  // 非致命问题（缺元数据、跳过窗口等）

    std::size_t file_count() const noexcept { return files.size(); }
    std::size_t total_bytes() const noexcept;
};

// 严格回环：程序段 0x300 各声明表的 TAG 顺序、第二列原值与记录原始长度。
// 长度用于 t2e 校验“记录布局未变化”，否则不得静默写回旧第二列。
struct EmitTxtTableFidelity {
    std::vector<std::uint32_t> tags;
    std::vector<std::uint32_t> offsets;
    std::vector<std::uint32_t> lengths;
    // 仅程序集表：每条程序集记录内的方法 TAG 表原顺序。
    std::vector<std::vector<std::uint32_t>> child_tags;

    bool empty() const noexcept { return tags.empty(); }
};

struct EmitTxtProgramTables {
    EmitTxtTableFidelity assemblies;
    EmitTxtTableFidelity methods;
    EmitTxtTableFidelity types;
    EmitTxtTableFidelity dlls;

    bool empty() const noexcept {
        return assemblies.empty() && methods.empty() && types.empty() &&
               dlls.empty();
    }
};

// 0x0C 模块记录中的一个符号空间：首 TAG + 符号数（对应 ModuleSpace）。
// 仅非严格 e2t 用于把模块声明桩从工程源码中剔除；严格回环必须完整导出。
struct ModuleTagSpace {
    std::uint32_t first = 0;
    std::uint32_t count = 0;
};

struct EmitTxtOptions {
    // 可选工程目录：支持库短名优先在此目录下找 .fne/.fnr；
    // 找不到时仍会搜索 ET_LIB_DIR、D:\e\lib、C:\e\lib。
    // 元数据缺失只回退 `短名:索引` 并写入 warning，不失败。
    std::string project_dir;
    ProjectMeta meta;
    // 0x500 符号名（TAG → 名字）；可空。
    const std::unordered_map<std::uint32_t, std::string>* symbol_names = nullptr;
    // 窗口对象/自身 TAG → 窗口名；可空。
    const std::unordered_map<std::uint32_t, std::string>* window_names = nullptr;
    // 程序集 TAG → 0x0E 分组名；可空。
    const std::unordered_map<std::uint32_t, std::string>* group_names = nullptr;
    // 0x0B 公开动作 TAG 集合（程序集公开标志）。
    const std::unordered_set<std::uint32_t>* public_tags = nullptr;
    // 资源段 0x400 的窗口模型（W26a）；为 nullptr 时不输出 窗口/*.form.json。
    const model::WindowSet* windows = nullptr;
    // 0x0A 事件表（模块相关段）；用于在 form.json 中保留 事件 列表。可空。
    const std::vector<model::EventRecord>* events = nullptr;
    // 源 .e 文件大小：用于判断条目尾 4B 是“文件内偏移”(可推算) 还是运行期指针
    // (写入 结构保留.尾)。0 表示未知，任何非零尾都保留。
    std::uint64_t source_size = 0;
    // 是否导出资源常量文件（资源/…）；desc.json 总是生成。
    bool emit_resources = true;
    // 严格回环（S1，`_e2t模式:"0xE"`）：额外写出 `程序段头`、支持库对象
    // （GUID/版本/名称/三上限）、`保真` 原始段与 `工程.tagmap.json`。
    // 默认 false：既有 e2t 输出逐字节不变。
    bool strict = false;
    // 0x0C 模块记录的符号空间。非严格 e2t 据此跳过模块声明桩（程序集/
    // 方法/常量/全局变量/DLL/类型），只提取工程自身源码；严格模式忽略。
    std::vector<ModuleTagSpace> module_spaces;
    // 严格模式原样携带的段数据（0x05/0x09/0x0B/0x0D/0x0E 与程序段尾）。
    std::span<const std::uint8_t> symbol_segment;
    std::span<const std::uint8_t> edit_segment;
    std::span<const std::uint8_t> public_actions_segment;
    std::span<const std::uint8_t> group_segment;
    // 0x0E 段头原文（严格回环）：header_check(4B) + 32B 名称字段。
    std::array<std::uint8_t, 32> group_name{};
    std::uint32_t group_header_check = 0;
    bool has_group_header = false;
    std::span<const std::uint8_t> epkg_segment;
    std::span<const std::uint8_t> program_tail;
    // 0x0A 事件段原样字节（严格回环；S2）。
    std::span<const std::uint8_t> event_segment;
    // 支持库名串后的 2×u32 与 extension 区原始字节（S2）。
    std::array<std::uint32_t, 2> library_tail{};
    std::span<const std::uint8_t> extension;
    // 程序集/方法/类型/DLL 表的 TAG 顺序、第二列与记录长度（S2）。
    EmitTxtProgramTables program_tables;
    // 严格回环：与 meta.modules 平行的模块 `.ec` SHA256（大写十六进制）。
    // 由调用方解析模块路径并计算；空串表示未解析（配置中省略该键）。
    std::vector<std::string> module_sha256;
    // 0x100 用户信息段三个长度串之后的原始尾部（真实样本 48B）。
    std::span<const std::uint8_t> user_tail;
    // 0x02 系统信息段 +28 之后的 32B（IDE 计数/大小字段）。
    std::span<const std::uint8_t> system_rest;
};

// 生成整个文本工程（内存中）。失败只可能来自元数据读取等内部错误。
common::Result<TextProject> emit_txt(
    const ast::Program& program, const model::ProgramSegment& program_model,
    const model::ResourceSegment& resource_model,
    const EmitTxtOptions& options = {});

}  // namespace ecxx::text
