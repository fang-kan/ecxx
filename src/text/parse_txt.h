// ecxx — 文本工程 → 未绑定态 AST（t2e 前半，W13b）
//
// 依据 docs/reference/text-project.md（R8）与真实 etecmd e2t 产物：
//   - 读 `配置.config.json`、根声明文件、`代码/**/*.e.txt`、`窗口/*.form.json`、
//     `资源/`；
//   - 声明与方法体全部转成 ast::Program（Ref.bound=false，TAG 不伪造）；
//   - 找不到目标的名字只记警告并生成 Ref{bound=false,name}，不失败；
//   - 无法解析的行生成 RawStmt（保留原文），不静默丢弃。
//
// 本任务不做绑定、不生成 .e（W10b/W27）。窗口只保留名称/类名/原始 JSON，
// 控件 AST 留给 W5b。
#pragma once

#include "ast/ast.h"
#include "common/result.h"
#include "model/window_model.h"
#include "text/form_json.h"
#include "text/project_meta.h"
#include "text/resource_manifest.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ecxx::model {
struct ProgramSegment;  // 仅为 emit_txt 兼容投影，定义见 make_program_segment
}

namespace ecxx::text {

struct ParseTxtOptions {
    // 支持库元数据从工程目录及本机库目录按需读取（W7a2）。
    // 找不到库只在 warnings 中提示，不失败。
    // T12（t2e 字节保真）：声明参数未提供时按声明个数补空实参（16）。
    // 只由 t2e 启用；check/exe 的文本编译保留“参数太少”语义。
    bool fill_declared_args = false;
    // R10-5 A1-A3：扫描 `模块/**`，把模块文本解析成声明节点
    // （`--module-decls`）。默认关闭，普通 t2e/check 产物不变。
    bool module_declarations = false;
    // R12：在 `resolve_pending()` 之前完整导入配置 `模块` 里的 `.ec`，
    // 让模块公开方法/类/类型/常量/DLL/全局作为普通声明参与名字解析。
    // 由 CLI 注入（text 层不依赖 bind）。strict（`_e2t模式:"0xE"`）与
    // `--module-decls` 模式不调用；CLI 需保留自己的后置导入分支。
    // 参数：消费者 Program / 配置模块规格 / 工程目录。
    using ModulePreloadHook = std::function<common::Status(
        ast::Program&, const std::vector<ModuleSpec>&, std::string_view)>;
    ModulePreloadHook preload_modules;
    // R30-R4 T2：`--module-dir` 显式模块搜索目录（命令行顺序）。用于
    // `resolve_module_ec`（零常量模块公开常量名）与 CLI 预载透传。
    std::vector<std::string> module_search_dirs;
    // 资源清单/文件缺失的过渡开关：默认缺文件是硬错误（rc=3）；打开后
    // 回到旧行为（warning + 常量保留文本字面量）。CLI 用
    // `--tolerate-missing-resource` 透传。
    bool tolerate_missing_resource = false;
    // check/exe 文本编译：拒绝显式 `[TAG:XXXXXXXX]` / `[成员:...]` /
    // `[DLL:...]` 引用（这些是 e2t 无名称时的兜底，文本代码应使用
    // 窗口/控件/声明名称）。t2e 保持 false，旧文本仍可回环。
    bool reject_explicit_tags = false;
};

// `模块/**/*.desc.json` 发现的一个模块根（R10-5 §1.1/§3.1）。
// 只有 ParseTxtOptions::module_declarations 打开时才填充。
struct ParseTxtModuleDecl {
    std::string relative_root;    // 相对 `模块/`，`/` 分隔
    std::string project_dir;      // 模块根绝对路径（UTF-8）
    std::string config_path;      // 配置 `模块` 路径字面量（0x0C path）
    std::string source_literal;   // desc.Source（缺省回退 config_path）
    std::string record_name;      // 0x0C 模块名（默认 relative_root）
    bool continue_public = false; // 配置 `继续公开` → 0x0C flags bit0
    bool has_desc = false;
    bool text_declared = false;   // 模块根下存在声明文件
    bool ec_fallback = false;     // 无文本，沿用 `.ec` 声明导入
    // 声明文件相对路径（`模块/<root>/...`），用于诊断/测试。
    std::vector<std::string> files;
};

// 一条诊断/警告。名字类警告（unresolved）带名字、文件与行号。
struct ParseTxtWarning {
    std::string name;
    std::string file;   // 相对工程根，`/` 分隔
    std::uint32_t line = 0;
    std::string message;
    bool unresolved = false;
    // C19-1：该警告对应的源引用（1 基 RefId；0=无）。只有名字解析告警
    // 在 resolve_pending 未命中时填写；bind 成功后若该引用已 bound，
    // 调用方可回收这条 parse 期噪音（产物已由 bind/模块导入修正）。
    ast::RefId ref = 0;
    // C19-1：true=类型名解析告警（`未定义的数据类型`）。模块导入后
    // resolve_consumer_module_type_names 可能已按声明源行补回类型码；
    // 只有非 `模块/` 文件且程序里存在同名类型/程序集时才可回收。
    bool type_resolution = false;
};

struct ParseTxtWindow {
    std::string name;
    std::string class_name;
    std::string relative_path;  // 如 `窗口/窗口_主.form.json`
    std::string json;           // 原始文本（已去 BOM、LF 统一）
};

struct ParseTxtResourceFile {
    std::string relative_path;
    std::uint64_t size = 0;
};

// 严格 t2e（R14-6）：tagmap 方法条目 `引用` 的一条源 `.e` 引用 TAG。
// parse_txt 只做侧表，不改 AST；bind 仅在按名歧义时用它裁决，且要求
// 目标 TAG 属于当前歧义候选。
struct ParseTxtRefTag {
    std::string name;
    ast::RefKind kind = ast::RefKind::Variable;
    std::uint32_t tag = 0;
};

struct ParseTxtProject {
    ast::Program program;

    // 配置（emit_txt 的 ProjectMeta 输入）。
    ProjectMeta meta;
    std::vector<std::string> support_libs;  // 0 基；[0] 恒为 krnln
    std::vector<std::string> window_order;

    std::vector<ParseTxtWindow> windows;
    // `窗口/*.form.json` 的控件树/菜单视图（W5b 模型）；顺序与 windows 一致。
    model::WindowSet window_set;
    // form.json 解析诊断（文件/JSON 路径/消息/严重度）。t2e 继续用
    // warnings 的 “form JSON” 判定硬错误；check 直接并入这些诊断，
    // 属性类 warning 与结构类 error 都进入 errors/warnings 计数。
    std::vector<FormJsonDiagnostic> form_diagnostics;
    // 与 program.consts 平行：`.常量 ... ' @TAG:XXXXXXXX` / `@SENTINEL:` 的
    // 显式 TAG（无则 0）。bind 会重新分配 TAG，t2e 在绑定后据此恢复。
    std::vector<std::uint32_t> const_explicit_tags;
    // `代码/**/*.class.e.txt` 中 `.程序集` 的本工程类程序集 TAG（0x49 空间）。
    // parse_txt 已把类名当类型码使用；调用方 bind 时需保留这些 TAG，避免
    // 程序集被重新分配到 0x09 空间后与类变量类型码/继承关系脱节。
    std::vector<std::uint32_t> class_assembly_tags;
    // `.程序集 名, 公开` 的程序集名（源 `.e` 0x0B 公开动作的文本表示）。
    // 严格 tagmap 会用 `属性` 覆盖 assembly.attr，公开位可能丢失，因此
    // 单独记录名字，t2e 写 `.e` 时据此重建 0x0B（t2e-strict-roundtrip §5.3）。
    std::vector<std::string> public_action_assemblies;
    std::vector<ParseTxtResourceFile> resources;
    std::string resource_desc_json;  // `资源/资源.desc.json` 原文；缺省为空
    // 解析后的资源清单：名字 → file/kind/type/size/sha256/encoding/public/remark。
    // 旧工程（无清单或旧 map）present=true 但 structured=false，条目无 file。
    ResourceManifest resource_manifest;
    // `图标.ico`（E5；缺失时回退 `资源/default.ico`）原始字节。
    std::vector<std::uint8_t> icon;
    // `_e2t模式:"0xE"` 的严格模式：应用 `工程.tagmap.json` 固定 TAG。
    bool strict = false;
    // 严格模式从 tagmap 回填的固定 TAG：交给 bind::assign_tags 原样保留，
    // 不进入 preserved_tags（不触发导入符号降级）。
    std::vector<std::uint32_t> fixed_tags;
    // 严格模式原样携带的 seg3/seg2 偏移登记（方法 TAG → 原始 4B 序列）。
    // 只有 IDE 登记顺序非升序、t2e 现算无法复现时才出现；t2e 写 `.e` 时替换。
    // seg2 是用户/DLL 调用登记表（含子程序指针），其顺序在 ECL 侧没有可
    // 由字节重算的规则（见 batch10 C10-2 报告），只能原样携带。
    std::unordered_map<std::uint32_t, std::vector<std::uint8_t>> fixed_seg3;
    std::unordered_map<std::uint32_t, std::vector<std::uint8_t>> fixed_seg2;
    // R14-6：严格 tagmap `引用`（方法 TAG → 源引用 TAG 条目）。仅严格
    // t2e 填充，交 bind 在按名歧义时裁决；非严格为空。
    std::unordered_map<std::uint32_t, std::vector<ParseTxtRefTag>>
        method_ref_tags;
    // 控件 TAG → 控件类型码（prebind 从 window_set 填充）。bind 的
    // expr_type 用它识别 `[成员:<0x16 控件TAG>]` 接收者的静态类型。
    std::unordered_map<std::uint32_t, std::uint32_t> control_types;

    // R10-5 A1-A3 模块声明（`--module-decls`）：与 program 各向量平行的
    // 模块归属；0=工程自身，k+1=module_decls[k]。bind 只重排 TAG、不改变
    // 节点顺序，因此这些平行向量在绑定后仍有效，供 t2e 现算 0x0C 区间。
    std::vector<ParseTxtModuleDecl> module_decls;
    std::vector<std::uint16_t> method_module;
    std::vector<std::uint16_t> type_module;
    std::vector<std::uint16_t> const_module;
    std::vector<std::uint16_t> dll_module;
    std::vector<std::uint16_t> assembly_module;
    std::vector<std::uint16_t> global_module;

    std::vector<ParseTxtWarning> warnings;
    // check/exe 打开 `reject_explicit_tags` 时收集的显式 TAG 引用（文件/
    // 行号/原文形式）。非空时 parse_txt 直接失败（rc=3）。
    std::vector<ParseTxtWarning> explicit_tag_refs;
    // 严格回环（`_e2t模式:"0xE"`）的致命错误：tagmap 缺失/名字/顺序不匹配。
    // 非严格时这些情况只告警并继续。
    std::vector<std::string> errors;
    std::uint32_t unresolved = 0;     // 名字未解析引用数
    std::uint32_t declared_vars = 0;  // 真实声明变量（不含成员伪名）
    std::uint32_t raw_lines = 0;      // 因语法无法解析而保留的 RawStmt 数
};

// 读取整个文本工程。失败只来自目录/文件读取或配置 JSON 致命错误。
common::Result<ParseTxtProject> parse_txt(
    std::string_view project_dir, const ParseTxtOptions& options = {});

// emit_txt 需要 ProgramSegment 提供支持库、类型成员与程序集成员；
// 这里从 AST 生成只读投影（方法体仍以 AST 为唯一真值）。
model::ProgramSegment make_program_segment(const ParseTxtProject& project);

}  // namespace ecxx::text
