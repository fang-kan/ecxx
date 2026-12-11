// ecxx — CLI 内部共享声明（批 52 CLI 命令拆分）
//
// 本头只放跨 TU 可见的命令入口、共享 helper 声明与少数跨 TU 类型；
// 定义仍各自只有一份（cli_common.cpp 或对应命令 TU）。原 cli.cpp 的
// 匿名 namespace helper 拆分后保持同名、同签名、同语义。
#pragma once

#include "cli/cli.h"

#include "ast/ast.h"
#include "ast/visit.h"
#include "bind/bind.h"
#include "bind/module_import.h"
#include "bind/return_check.h"
#include "cli/self_test.h"
#include "codec/emit_e.h"
#include "codec/parse_e.h"
#include "codegen/debug_runtime.h"
#include "codegen/dynamic_libs.h"
#include "codegen/elf_loader.h"
#include "codegen/epk_runtime.h"
#include "codegen/link_image.h"
#include "codegen/link_plan.h"
#include "codegen/loader.h"
#include "codegen/mem_trace.h"
#include "codegen/module_ec_library.h"
#include "codegen/module_ec_limits.h"
#include "codegen/program_object.h"
#include "codegen/release_trim.h"
#include "codegen/static_libs.h"
#include "link/target_profile.h"
#include "codegen/templates.h"
#include "common/encoding.h"
#include "common/file_io.h"
#include "common/hash.h"
#include "common/hex.h"
#include "common/json.h"
#include "common/text_util.h"
#include "container/container.h"
#include "libmeta/reader.h"
#include "link/link.h"
#include "model/module_public.h"
#include "model/module_segment.h"
#include "model/program_segment.h"
#include "model/resource_segment.h"
#include "libmeta/view.h"
#include "text/emit_txt.h"
#include "text/parse_txt.h"
#include "text/project_meta.h"
#include "window/backend.h"
#include "window/krnln/control_properties.h"
#include "window/krnln/krnln_backend.h"
#include "model/window_model.h"
#include "model/window_object.h"
#include "window/resources.h"
#include "text/window_tags.h"
#include "writer/container_writer.h"
#include "writer/epk_decl.h"
#include "writer/program_writer.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <memory>
#include <optional>
#include <ostream>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecxx::codec {
// W9d：parse_e 的源文件路径（定义在 parse_e.cpp；未公开到头文件）。
void set_default_source_path(std::string_view path);
}

namespace ecxx::cli {

struct CommandContext {
    std::string_view name;
    std::span<const std::string_view> args;
    std::ostream& out;
    std::ostream& err;
};

using CommandHandler = int (*)(CommandContext& context);

// ---- 命令入口（cli.cpp 命令表使用） ----
// debug 统一生成 exe 时，ec/epk 复用 exe 的 codegen 主路径。
int exe_command_impl(CommandContext& context);
// `run` / `debug`：一键调试编译 + 子进程运行（超时/捕获/GBK→UTF-8）。
int run_command(CommandContext& context);
// `test`：严格 check 通过后走 run（检查 + 调试运行）。
int test_command(CommandContext& context);
// `out.ec`/`out.epk` → `out.exe`；无扩展名追加 `.exe`（2026-12-05 口径）。
std::string debug_exe_output_path(std::string_view path);
int segments_command(CommandContext& context);
int seg_rebuild_command(CommandContext& context);
int rebuild_e_command(CommandContext& context);
int info_command(CommandContext& context);
int lib_info_command(CommandContext& context);
int ec_info_command(CommandContext& context);
int env_command(CommandContext& context);
int constants_command(CommandContext& context);
int windows_command(CommandContext& context);
int ast_command(CommandContext& context);
int parse_txt_command(CommandContext& context);
int check_command(CommandContext& context);
int new_command(CommandContext& context);
int emit_e_command(CommandContext& context);
int write_program_command(CommandContext& context);
int emit_methods_command(CommandContext& context);
int dump_methods_command(CommandContext& context);
int link_probe_command(CommandContext& context);
int exe_command(CommandContext& context);
int link_image_command(CommandContext& context);
int linux_command(CommandContext& context);
int epk_command(CommandContext& context);
int loader_exe_command(CommandContext& context);
int ec_command(CommandContext& context);
int t2e_command(CommandContext& context);
int e2t_command(CommandContext& context);
int debug_lookup_command(CommandContext& context);
// 内部隐藏命令（不写进 --help）：支持库窗口单元属性动态读/写探测。
int winprop_command(CommandContext& context);

// ---- 共享常量/类型 ----
constexpr std::size_t kNoDifference = static_cast<std::size_t>(-1);

enum class ModuleDirParse { kNotOption, kConsumed, kError };

// t2e / ec 共用文本工程前端（B16-1）。函数体 = 原 t2e_command 的完整
// 链路；opts.module_ec 时按 `.ec` 易模块规则裁剪可选段并跳过 etags。
struct TxtBuildOptions {
    std::string_view label = "t2e";  // 诊断前缀（t2e / ec）
    bool stats = false;
    bool verbose_warnings = false;
    bool module_decls = false;
    // `--text-code`：把回编会丢上下文的叶子语句改写为 flags=0x40 文本代码行
    // （混合输出：块结构/TAG 声明保持字节码）。默认关闭，输出零变化。
    bool text_code = false;
    bool text_code_all = false;
    bool module_ec = false;
    // `ec --debug-build`：`.ec` 写出时保留 `_临时子程序` 方法体；发布版
    // 行为不变。仅 module_ec 有意义，透传给 ContainerWriteRequest。
    bool debug_build = false;
    bool force = false;  // ec：跳过目标 `.ec` 同名覆盖检查
    bool write_etags = true;
    // `--tolerate-missing-resource`：资源清单/文件缺失时回到旧告警行
    // （默认硬错误 rc=3）。
    bool tolerate_missing_resource = false;
    // R30-R4 T2：--module-dir 显式模块搜索目录（命令行顺序）。
    std::vector<std::string> module_dirs;
    // `--lossy-gbk`：GBK 无法表示的字符替换为 '?' 并告警；默认严格 rc=3。
    bool lossy_gbk = false;
};

// EPK 模块窗口嵌入分析结果（exe_commands.cpp 定义；tool link-image 复用）。
struct ModuleWindowReach {
    std::vector<std::size_t> indices;  // 嵌入窗口（升序、去重）
    std::size_t dynamic_loads = 0;
    std::vector<std::string> dynamic_methods;
    std::vector<std::uint32_t> unknown_targets;
};

// ---- 共享 helper（cli_common.cpp 定义） ----
std::string hex_u32(std::uint32_t value);
// TSV 字段不能含制表符/换行；控制字节替换为 '?'，其余 UTF-8 原样保留。
std::string tsv_field(std::string_view text);
common::json::Value json_uint(std::uint32_t value);
double elapsed_ms(std::chrono::steady_clock::time_point from,
                  std::chrono::steady_clock::time_point to);
std::size_t first_difference(std::span<const std::uint8_t> original,
                             std::span<const std::uint8_t> rebuilt);
common::Status ensure_parent_directory(std::string_view file_path,
                                       std::string& directory);
std::string absolute_path(std::string_view path);
std::string project_directory(std::string_view path);
std::wstring executable_directory();
bool ensure_directory_w(const std::wstring& path);
std::string unique_temp_directory();
void remove_temp_directory(std::string_view directory);
bool module_dir_is_directory(std::string_view path);
ModuleDirParse parse_module_dir_argument(
    std::string_view argument, bool& want_value,
    std::vector<std::string>& directories, std::ostream& err,
    std::string_view command, std::string_view usage);
int report_missing_module_dir_value(std::ostream& err,
                                    std::string_view command,
                                    std::string_view usage);
// 统一用法错误（rc=2）：一行指名诊断 + 一行 `用法: ecxx <usage>`。
int report_usage_error(std::ostream& err, std::string_view command,
                       std::string_view detail, std::string_view usage);
int report_unknown_option(std::ostream& err, std::string_view command,
                          std::string_view option, std::string_view usage);
// 位置参数个数不符：缺少时列出缺失的名字，多余时列出多余的值。
int report_positional_count(std::ostream& err, std::string_view command,
                            std::string_view usage,
                            std::span<const std::string> positional,
                            std::span<const std::string_view> names);

// `exe --debug-build` 的 `<out>.ecxxmap.json`（schema ecxx-debugmap/1）。
// 方法条目来自 ProgramObject::methods + AST SourceLoc；语句条目来自
// ProgramObject::debug_statements。project_dir 非空时按 file_id 读源码行
// 填 text（取不到省略）。
common::Status write_debug_map(const ast::Program& program,
                               const codegen::ProgramObject& object,
                               std::string_view map_path,
                               std::string_view project_dir);
std::size_t find_segment(const container::Container& parsed,
                         std::uint32_t type_tag);

// B102：`ec`/`epk` 写出同名 `.ec` 前的目标归类（只读一次目标文件）。
// 方法体按 0x300 方法表六段的 seg0..seg4 统计；seg5 是声明桩的 19B 空桩
// 字节码，不能作为“有实现”的依据。
enum class ExistingEcKind {
    kMissing,
    kImplementation,
    kDeclarationStub,
    kUnknown,
};

struct ExistingEcTarget {
    ExistingEcKind kind = ExistingEcKind::kMissing;
    std::string detail;  // kUnknown 时的原因（读失败/容器或程序段解析失败）
};

ExistingEcTarget inspect_existing_ec(std::string_view utf8_path);

// B102：目标 `.ec` 覆盖硬保护。writing_declaration_stub=true 表示命令即将
// 写出 EPK 声明桩（epk）：带实现模块/未知目标拒绝；false 表示即将写出带
// 实现模块（ec）：声明桩/未知目标拒绝。force 跳过检查。返回 0 放行，3 拒绝
// （诊断已写 stderr）。
int guard_ec_target_overwrite(std::ostream& err, std::string_view command,
                              std::string_view target_path,
                              bool writing_declaration_stub, bool force);

bool path_is_directory(std::string_view path);
std::string last_lines(std::string_view text, std::size_t max_lines);
// 入口规则（2026-12-04）：按 UTF-8 方法名精确计数（不再把无下划线的
// `启动子程序` 当别名）。
std::size_t count_named_methods(const ast::Program& program,
                                std::string_view name);

// 结构化入口诊断（check/exe/ec/epk 共用）。
struct EntryMethodCandidate {
    std::string name;
    std::string file;
    std::uint32_t line = 0;
    std::uint32_t column = 0;
    std::uint32_t tag = 0;
    bool plain_startup = false;  // 名称恰为 `启动子程序`（缺下划线）
};
struct EntryWindowCandidate {
    std::string name;
    std::uint32_t tag = 0;
};
struct EntryValidation {
    bool ok = true;
    bool is_txt = false;
    std::string code;     // ENTRY_NOT_FOUND / ENTRY_AMBIGUOUS
    std::string summary;  // 找不到入口 / 找到多个入口
    std::vector<std::string> lines;
    std::vector<EntryMethodCandidate> methods;
    std::vector<EntryWindowCandidate> windows;
    std::string fix;
};
EntryValidation validate_entry(const ast::Program& program, bool window_exe,
                               bool is_txt,
                               const model::WindowSet* windows,
                               bool epk_hint = false);
// 程序类型 1000 的 `exe` 拒绝诊断（EXE_MODULE_PROJECT）。
EntryValidation entry_error_module_project(std::string_view project);
void print_entry_validation(std::ostream& err, std::string_view command,
                            const EntryValidation& validation);
bind::BindDiagnostic entry_validation_diagnostic(
    const EntryValidation& validation);
void print_bind_diagnostics(const bind::BindResult& result,
                            std::ostream& out);
std::vector<const bind::BindDiagnostic*> sorted_diagnostics(
    const bind::BindResult& result);
bool status_is_codegen_not_implemented(const common::Status& status);

// ---- 跨命令 TU 共享的流水线 helper（定义见注释） ----
// 定义在 exe_commands.cpp；事件重建需要支持库短名顺序（类型码高位 - 1）。
std::vector<std::string> program_library_names(const ast::Program& program);

// text_commands.cpp
int build_txt_container(CommandContext& context,
                        std::string_view project_dir_arg,
                        std::string_view output_arg,
                        const TxtBuildOptions& options);
void prebind_txt_window_controls(text::ParseTxtProject& project,
                                 std::string_view project_dir,
                                 std::string_view tool_name,
                                 std::ostream& err);
// B101：把 0x400 WindowSet 的窗口对象/控件/菜单信息填入 BindOptions，供
// `.e` 无 TAG 文本行的窗口接收者预绑定（bind_textcode_window.cpp）使用：
//   - control_types[控件/菜单 TAG] = 类型码；
//   - window_objects[窗口名] = 自身/对象/程序集 TAG（工程级可见）；
//   - window_components[程序集 TAG][组件名] = 单元 TAG/类型码；
//   - window_component_names[程序集 TAG] = 窗口对象/组件名（旧诊断合并用）；
//   - window_component_groups = 逐窗口分组（窗口名 + 控件/菜单，判重用）。
// 同窗口重名组件置 tag=0（预绑定跳过，避免错绑）。定义见 cli_common.cpp。
void fill_window_text_code_bindings(const model::WindowSet& windows,
                                    bind::BindOptions& options);
common::Status import_configured_modules(
    ast::Program& program, const std::vector<text::ModuleSpec>& specs,
    std::string_view project_dir, bind::BindOptions& options,
    bind::ModuleImportResult* imported_out, std::ostream& err,
    bool declaration_only = false,
    const bind::ModuleImportOptions* module_options = nullptr);
// B101：模块 `.ec` 自身（含非公开类）的 ECL_10006/10008 诊断并入消费者
// 绑定结果（计为 error）。定义在 tool_commands.cpp。
void append_module_name_link_diagnostics(
    const bind::ModuleImportResult& imported, bind::BindResult& result);
// 模块导入发现的自定义数据类型（TypeDecl）成员数组维长 0（ECL_10019）
// 并入绑定结果（计为 error）。类/普通/窗口程序集动态数组不在其中；
// ECXX_DYNAMIC_MEMBER_CLAMP=1 时该向量为空。
void append_module_type_member_array_errors(
    const bind::ModuleImportResult& imported, bind::BindResult& result);
void collect_txt_window_events(const ast::Program& program,
                               const model::WindowSet& windows,
                               std::string_view project_dir,
                               std::vector<writer::FromTxtEvent>& events);
void append_form_window_events(const ast::Program& program,
                               const model::WindowSet& windows,
                               std::vector<writer::FromTxtEvent>& events);
// B100 R6 Q1：窗口事件方法根查询。给定 `载入` 第 1 实参的窗口引用
// （TAG 优先、名字回退），返回该窗口在 0x0A/form 事件表中绑定的方法 TAG。
// 结果仅含事件表条目；方法是否真实存在由可达性 BFS 的 TAG 表过滤。
using WindowEventMethodLookup =
    std::function<std::vector<std::uint32_t>(std::uint32_t tag,
                                             std::string_view name)>;
// 由窗口模型 + 0x0A 事件记录（TAG 必须已绑定）构造查询。名字回退按
// 窗口对象名；form JSON 无 `原始标识` 的纯文本工程窗口 TAG 为 0，此时
// 唯一的零 TAG 窗口接收全部零 TAG 事件（多窗口零 TAG 保守不加入）。
WindowEventMethodLookup make_window_event_method_lookup(
    const model::WindowSet& windows,
    std::span<const model::EventRecord> events);
// txt 通路的同一查询：事件表由 form JSON + 方法名扫描延迟构建（方法 TAG
// 在 bind 分配后才能解析；只在首个可达 `载入` 查询时才扫描，无窗口工程
// 的 t2e/check 绑定不受影响）。window_class_names 与 windows.windows 平行
//（parse_txt 的窗口类名），必须比 bind 活得久。
WindowEventMethodLookup make_txt_window_event_method_lookup(
    const ast::Program& program, const model::WindowSet& windows,
    const std::vector<std::string>& window_class_names,
    std::string_view project_dir);
// B123：事件方法 TAG 判定（BindOptions/ReturnCheckOptions::event_method_tags）。
// 事件方法的空白 `返回 ()` ECL 接受；据此区分事件方法（返回类型来自事件
// 签名）与显式声明返回类型的普通方法（空白返回仍 10044）。
//   - 事件记录已就绪（`.e` 0x0A / 已合并模块事件）：直接按 method_tag 集合；
//   - txt 通路：事件表由 lookup 延迟构建（方法 TAG 在 bind 分配后才能解析），
//     谓词首次调用时遍历窗口查询 lookup 并合并结果（bind 之后才被调用）。
std::function<bool(std::uint32_t)> make_event_method_predicate(
    const std::vector<model::EventRecord>& events);
std::function<bool(std::uint32_t)> make_event_method_predicate(
    WindowEventMethodLookup lookup, const model::WindowSet& windows);
std::size_t relocate_form_method_tags(const ast::Program& program,
                                      model::WindowSet& windows,
                                      std::ostream& err);
// form.json `事件` 方法名无法在窗口程序集（或工程方法表）中解析。
// `window_class_names`/`window_files` 与 windows.windows 前 N 项平行（可空）。
struct FormEventMethodIssue {
    std::string file;
    std::string path;
    std::string message;
};
std::vector<FormEventMethodIssue> unresolved_form_event_methods(
    const ast::Program& program, const model::WindowSet& windows,
    const std::vector<std::string>& window_class_names,
    const std::vector<std::string>& window_files);
bool parse_warning_resolved_by_bind(const ast::Program& program,
                                    const text::ParseTxtWarning& warning);

// ec_commands.cpp
std::vector<std::uint32_t> collect_window_type_codes(
    const model::WindowSet& windows, std::size_t limit);
void remap_program_ec_type_codes(
    ast::Program& program,
    std::span<const codegen::ModuleEcLibrarySource> space,
    std::span<const std::int32_t> map);
void remap_program_ec_refs(ast::Program& program,
                           std::span<const codegen::ModuleEcLibrarySource> space,
                           std::span<const std::int32_t> map);
void remap_window_type_codes(
    model::WindowSet& windows, const ast::Program& program,
    std::span<const codegen::ModuleEcLibrarySource> space,
    std::span<const std::int32_t> map);

// exe_commands.cpp
common::Result<bind::BindResult> bind_txt_program(
    text::ParseTxtProject& project, const bind::BindOptions& options);
common::Status build_exe_window_image(
    const ast::Program& program, const model::WindowSet& windows,
    const std::vector<model::EventRecord>& window_events,
    const codegen::StaticLibrarySet* static_libraries,
    window::WindowBackend* window_backend, std::ostream& err,
    window::WindowImage* window_launch,
    std::vector<window::WindowVariableRef>* window_refs,
    const std::vector<std::size_t>* module_embed_indices = nullptr);
common::Result<ast::Program> load_exe_program_e(
    std::string_view path, window::WindowImage* window_launch,
    std::vector<window::WindowVariableRef>* window_refs,
    std::uint32_t* head0, codegen::StaticLibrarySet* static_libraries,
    const link::TargetProfile& target, bool allow_dynamic,
    window::WindowBackend* window_backend, std::ostream& err,
    std::vector<std::uint8_t>* program_icon,
    std::vector<std::uint32_t>* imported_method_tags,
    std::vector<bind::ExternalEpkCall>* external_epk_calls = nullptr,
    std::vector<bind::ModuleEpkReachability>* epk_reachability = nullptr,
    std::vector<bind::ExternalEpkMethod>* external_epk_methods = nullptr,
    std::vector<std::uint32_t>* imported_method_new_tags = nullptr,
    model::WindowSet* window_set_out = nullptr,
    std::vector<model::EventRecord>* window_events_out = nullptr,
    std::span<const bind::ReferenceConstantSource> recover_sources = {},
    std::vector<std::uint32_t>* reexport_const_tags = nullptr,
    std::vector<std::uint32_t>* reexport_const_flags = nullptr,
    std::vector<bind::UnimplementedModuleMethod>* unimplemented_methods =
        nullptr,
    bool lazy_modules_allowed = false,
    int* program_type_out = nullptr,
    bool release_trim = false, bool debug_build = false,
    std::vector<std::uint32_t>* module_startup_tags = nullptr,
    const std::vector<std::string>& module_dirs = {},
    bool strict_module_resolution = false,
    // 批 98：已合并的 0x0C 模块记录（space 计数 + 记录 size/time + 实际
    // 路径），供 LinkImage 头 +0x34 的 ECL 公式使用。
    std::vector<codegen::LinkImageModuleFeature>* link_modules = nullptr,
    // S6a-RT：带出工程元数据（名称/描述/作者/.e 程序类型），供 RT_VERSION
    // 生成。缺失段时字段为空，不失败。
    text::ProjectMeta* project_meta_out = nullptr);
common::Result<ast::Program> load_exe_program_txt(
    std::string_view directory, std::ostream& err,
    std::vector<bind::ExternalEpkMethod>* external_epk_methods = nullptr,
    model::WindowSet* window_set_out = nullptr,
    std::vector<model::EventRecord>* window_events_out = nullptr,
    std::vector<std::uint32_t>* reexport_const_tags = nullptr,
    std::vector<std::uint32_t>* reexport_const_flags = nullptr,
    std::vector<bind::UnimplementedModuleMethod>* unimplemented_methods =
        nullptr,
    std::vector<std::uint8_t>* program_icon = nullptr,
    int* program_type_out = nullptr,
    bool release_trim = false, bool debug_build = false,
    std::vector<std::uint32_t>* module_startup_tags = nullptr,
    const std::vector<std::string>& module_dirs = {},
    bool strict_module_resolution = false,
    // S6a-RT：带出工程元数据（名称/描述/作者），供 RT_VERSION 生成。
    text::ProjectMeta* project_meta_out = nullptr,
    // `--tolerate-missing-resource`：资源清单/文件缺失回到旧告警行为。
    bool tolerate_missing_resource = false);
std::size_t resolve_lib_constants(ast::Program& program, std::ostream& err);
std::filesystem::path utf8_native_path(std::string_view path);
std::string utf8_native_string(const std::filesystem::path& path);

// exe_commands.cpp（link-image 复用）
ModuleWindowReach analyze_module_window_reach(
    const ast::Program& program, const model::WindowSet& windows,
    const std::vector<model::EventRecord>& window_events,
    const std::vector<std::uint32_t>& root_tags);

// tool_commands.cpp（exe 通路复用）
std::vector<bind::ModuleSpec> e_module_specs(
    const model::ModuleInfo& module_info);
common::Status import_e_program_modules(
    ast::Program& program, const model::ModuleInfo& module_info,
    std::string_view path, std::ostream& err, const char* label,
    bind::ModuleImportResult* imported_out, bool lazy_allowed = false,
    const bind::ModuleImportOptions* module_options = nullptr);
std::vector<std::uint32_t> collect_e_module_method_tags(
    const ast::Program& program, const model::ModuleInfo& module_info,
    const bind::ModuleImportResult& imported);
void normalize_chain_receiver_calls(ast::Program& program);

}  // namespace ecxx::cli
