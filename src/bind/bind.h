// ecxx — 严格绑定（整理）阶段：文本态 AST → 绑定态 AST；绑定态 TAG/引用校验
//
// 依据 docs/architecture.md「绑定（整理）阶段：严格报错」：
//   - 0 个候选 → BIND_NOT_FOUND；≥2 个候选 → BIND_AMBIGUOUS；
//   - 禁止隐式优先级/模糊匹配，用户方法不优先于支持库命令；
//   - TAG 重复/种类错误/越界 → 错误；
//   - t2e/e2t 不调用本模块（它们继续容错）。
//
// 支持库元数据按需从本机 .fne/.fnr 读取（libmeta reader），不依赖
// tools/libmeta/*.json。
#pragma once

#include "ast/ast.h"
#include "bind/module_import.h"
#include "common/result.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ecxx::bind {

enum class Severity : std::uint8_t { Warning = 0, Error = 1 };

// 一个绑定候选；歧义诊断必须列出全部候选。
struct Candidate {
    std::string kind;   // 变量/参数/程序集成员/子程序/支持库命令/DLL命令/常量
    std::string name;
    std::uint32_t tag = 0;
    std::uint16_t lib = 0;
    // 属性/元素成员的值类型码（0 = 未知）。只由 libmeta 的 UD→类型码
    // 映射填充（当前仅 UD_FONT → 0x00010004），无证据的 UD 保持 0。
    std::uint32_t value_type = 0;
    std::string owner;   // 程序集名、支持库短名、全局、DLL 名
    std::string detail;  // 命令序号/类别/参数数/reserved/返回类型等
};

struct BindDiagnostic {
    std::string code;  // BIND_NOT_FOUND / BIND_AMBIGUOUS / ...
    std::string name;
    std::string message;
    std::string reason;  // BIND_RECEIVER_UNKNOWN 等的原因
    ast::RefKind ref_kind = ast::RefKind::Variable;
    // 位置：parse_e/parse_txt 填充；未知时为 0/空。
    std::string file;
    // 结构化子位置（form.json 键路径、TextCode 等）；无则为空。
    std::string path;
    std::uint32_t line = 0;
    std::uint32_t column = 0;
    std::uint32_t method_index = 0;  // Program.methods 下标
    std::uint32_t method_tag = 0;
    std::uint32_t code_offset = 0;   // 方法内代码偏移（.e）或 0
    Severity severity = Severity::Error;
    // 编译硬错误：`check` 与 `exe` 同码 rc=3（如 B99 的数值专用运算符
    // 操作数 10044）。其它 10044 诊断沿用既有 check rc=1，不在此列。
    bool hard_error = false;
    std::vector<Candidate> candidates;
};

struct BindOptions {
    // 工程目录：支持库搜索路径之一（.fne/.fnr）。
    std::string project_dir;
    // 是否按需读取支持库元数据（解析命令/常量/类型名）。
    bool load_library_metadata = true;
    // .e 输入文件名，用于诊断定位；文本 AST 暂不填。
    std::string source_name;
    // t2e 容错：解析失败只记警告，stats.errors 归零；未绑定的语句
    // 由 rewrite_unbound_as_text 转成 flags=0x40 文本代码行。
    bool tolerant = false;
    // W6b：已导入模块声明的新 TAG。assign_tags 必须原样保留，不能重新分配。
    std::vector<std::uint32_t> preserved_tags;
    // B101：本次导入的模块在消费者 TAG 空间中分配的空间区间，按模块导入
    // 顺序（0x0C 记录顺序）排列；与 ModuleImportResult::module_spaces 同源。
    // 跨模块同名同签名方法/常量的 ECL 选择规则依赖它：同一模块内取第一个，
    // 跨模块取**最后一个模块**的实现（docs/reference/
    // b101-consumer-diag-probes.md §2.3/§3）。为空表示未导入模块，保持
    // 既有的“全部候选 owner 相同才取第一个”口径。
    std::vector<std::vector<ModuleTagSpace>> imported_module_spaces;
    // B101：窗口程序集 TAG → 该窗口的控件/菜单/窗口对象名（调用方从
    // 0x400 WindowSet 收集）。ECL 名称连接先解析窗口组件再查成员，未知
    // 成员报 `错误(34)`；ecxx 的 Symbols 不含窗口组件，bind_expanded_text_code
    // 用它把“变量未找到(30) + 接收者未知”合并为 ECL_34。按方法 owner
    // （窗口程序集 TAG）限定，避免同名控件跨窗口误判。为空表示调用方未
    // 提供（保持 ECL_30）。只读诊断提示，不改变符号表。
    std::unordered_map<std::uint32_t, std::vector<std::string>>
        window_component_names;
    // B101（TextCode 窗口接收者预绑定）：窗口程序集 TAG → 组件名 → 单元
    // TAG/类型码。调用方从 0x400 WindowSet 收集（控件 0x16 + 菜单 0x26）。
    // 裸组件名只在**所属窗口程序集**可见（ECL 实测：非窗口程序集裸
    // `按钮1.标题` → 错误(30)）。`tag==0` 表示同窗口同名重复，预绑定跳过
    // 该名（宁可报错也不错绑）。
    struct WindowComponentRef {
        std::uint32_t tag = 0;        // 0x16/0x26 单元 TAG
        std::uint32_t type_code = 0;  // 如按钮 0x0001000B
        bool is_menu = false;
    };
    std::unordered_map<std::uint32_t,
                       std::unordered_map<std::string, WindowComponentRef>>
        window_components;
    // 窗口对象名 → 自身/对象/程序集 TAG。窗口对象名工程级可见（ECL 实测：
    // 非窗口程序集里的 `窗口1.标题` / `窗口1.按钮1.标题` 均接受）。
    struct WindowObjectRef {
        std::uint32_t self_tag = 0;    // 0x06/0x52 窗口自身/对象 TAG
        std::uint32_t object_tag = 0;  // 资源段窗口对象 TAG（0x52）
        std::uint32_t asm_tag = 0;     // 窗口程序集 TAG（0x19）
    };
    std::unordered_map<std::string, WindowObjectRef> window_objects;
    // 用户决策（2026-11-21）：窗口/控件同名一律在编译期报错。
    // `window_components` 是“程序集 TAG → 名字 → 单元”的快速索引（重名时
    // tag=0）；判重需要保留窗口边界与名字出现次数，故另存逐窗口分组。
    // 调用方从 0x400 WindowSet / form JSON 的 WindowModel 填充；为空表示
    // 调用方未提供（不做窗口同名检查，t2e/e2t 容错通路不受影响）。
    struct WindowComponentName {
        std::string name;
        bool is_menu = false;
    };
    struct WindowComponentGroup {
        std::string window_name;
        std::string source_file;  // txt 通路：窗口 form 文件；`.e` 留空
        std::uint32_t asm_tag = 0;
        std::uint32_t object_tag = 0;
        std::vector<WindowComponentName> components;  // 控件 + 菜单
    };
    std::vector<WindowComponentGroup> window_component_groups;
    // 严格 t2e（`_e2t模式:"0xE"`，C9-6a S1）：parse_txt 已按
    // `工程.tagmap.json` 回填的固定声明 TAG。assign_tags 优先保留它们，
    // 但**不**触发导入符号降级（与 preserved_tags 语义分离）。
    std::vector<std::uint32_t> fixed_tags;
    // 严格 t2e 原 TAG 裁决（R14-6）。tagmap 方法条目 `引用` 给出源 `.e`
    // 的真实引用 TAG；只在该方法按名解析**产生歧义**时用于裁决，且要求
    // 目标 TAG 必须是当前歧义候选之一（不跨名、不跨种类误绑）。
    struct StrictRefTag {
        std::string name;
        ast::RefKind kind = ast::RefKind::Variable;
        std::uint32_t tag = 0;
    };
    // 方法 TAG → 该方法体内来自 tagmap 的源引用条目（保留出现顺序）。
    std::unordered_map<std::uint32_t, std::vector<StrictRefTag>>
        strict_ref_tags;
    // 非严格 t2e、`.e` 载入、check 保持 false。
    bool trust_tag_refs = false;
    // W6b：模块私有符号原名。按名引用时给出“私有符号不可见”诊断。
    std::vector<std::string> hidden_module_symbols;
    // 模块导入克隆的类成员 TAG（ModuleImportResult::cloned_member_tags，
    // 调用方排序后传入）。模块类程序集变量对消费者按名不可见：ECL 只按
    // 消费者 `.e` 中该 0x49 类的直接成员表做名称连接，因此消费者引用即使
    // 已被 remap 到这些克隆成员 TAG，也要报 ECL_10008（b26 §3/§4 P1）。
    std::vector<std::uint32_t> module_member_tags;
    // 本次完整导入的模块方法 TAG（ModuleImportResult::merged_method_tags）。
    // 模块方法体来自第三方预编译 `.ec`，解析器尚未覆盖的字节码会留下
    // TextCode/RawStmt；这些缺口不是消费者源码错误，绑定阶段只统计，
    // 不报 PARSE_DISGUISED_CODE（与 `.e` 路径 check_e_parse_strict 的
    // “导入方法排除”口径一致）。
    std::vector<std::uint32_t> imported_method_tags;
    // T16：本次导入的模块类程序集 TAG（消费者空间 0x49，升序）。只有
    // owner 落在这里的方法体才按“导入模块类”的消费者名称连接规则扫描
    // 10006/10008。覆盖链克隆后挂到消费者源码类 owner 的模块方法行为
    // ECL 未取证，保持跳过（避免把 R24-C4 刻意规避的形态重新误报）。
    std::vector<std::uint32_t> imported_class_tags;
    // B125：导入声明桩就地填充时，实现体可能声明在模块的祖先类中
    // （IDE 把继承方法写成派生类声明桩）。ECL 名称连接按方法实际声明类
    // 的直接成员表解析裸名；这里提供 消费者方法 TAG → 实际声明类的
    // 消费者类 TAG，scan_inherited_members 用它替代声明桩 owner。
    std::unordered_map<std::uint32_t, std::uint32_t>
        imported_method_resolution_owners;
    // ModuleImportResult::imported_ref_begin：本次模块导入追加的 arena.refs
    // 起始下标（0 基）。check 跳过该下标之后的全部引用——模块克隆的 AST
    // 包含未被任何导入方法体引用的孤儿节点，不能当作消费者源码诊断。
    std::size_t imported_ref_begin = static_cast<std::size_t>(-1);
    // ModuleImportResult::imported_stmt_begin/imported_expr_begin：本次
    // 模块导入追加的 arena.stmts/exprs 起始下标（0 基）。导入区的语句/
    // 表达式不是消费者源码，check 按区间跳过（SIZE_MAX = 未记录）。
    std::size_t imported_stmt_begin = static_cast<std::size_t>(-1);
    std::size_t imported_expr_begin = static_cast<std::size_t>(-1);
    // 本次 `.e` 工程是否实际填充了模块声明桩（按名/记录区间匹配成功）。
    // 填充路径合成的签名/类继承映射不完整，CallChecker 的实参检查会把
    // ECL 能编译的工程误报为 10041/10044；调用方据此跳过 CallChecker
    // （返回值检查仍执行）。没有模块填充的工程必须照常检查，不能因为
    // “默认开启按名填充”把通用调用检查关掉。
    bool module_declarations_filled = false;
    // 模块重建模式（t2e --module-decls）：所有符号的低 24 位从同一全局
    // 序号分配（官方模块源 `.e` 的低 24 位全局唯一）。普通工程保持
    // “按空间各自 0x010001 起”的 et 基准分配，避免字节级回环回归。
    bool global_tag_low = false;
    // 控件 TAG（0x16）→ 控件类型码：文本工程由 prebind 从窗口模型填充。
    // `[成员:<控件TAG>]`、控件属性/成员命令的接收者静态类型由它确定。
    // check `.e` 路径同时登记菜单 TAG（0x26），成员 TAG 校验据此放行
    // 资源段实有的控件/菜单对象。
    std::unordered_map<std::uint32_t, std::uint32_t> control_types;
    // B16-7：PARSE_DISGUISED_CODE 可达性门控。仅 check 通路默认打开
    // （check --strict-all 关闭）：绑定完成后按可达方法报 error，不可达
    // 方法（prune/未引用）只报 warning。exe/t2e 不设置，语义不变。
    bool disguised_reachable_only = false;
    // B101f：工程程序类型为 2（DLL）。DLL 的公开导出方法即使没有任何
    // 调用点，也是 ECL 的编译根——其方法体必须参与赋值/返回/实参检查
    // （返回值检查的可达根追加导出方法）。只有 exe/check 通路按容器 0x6C
    // 程序类型设置；t2e/EPK 等工具通路保持 false，不受影响。
    bool dll_project = false;
    // B101 D5：工程程序类型为 1000（易模块）。ECL 模块编译期检查公开
    // 方法体：数组命令实参错误（10050/10051/10052）即使方法未被调用也
    // 致命（k1 实测）。ecxx 对模块 `.e` 的依赖签名/解析恢复不完整，把
    // 公开方法全部并入常规检查根会产生大量 ECL 不存在的 10044 误报
    // （zyjson.e 实测 471 条）。因此模块工程只对公开方法做**窄口径**
    // CallChecker（仅保留 10050/10051/10052），不改变其它诊断口径。
    bool module_project = false;
    // B100 R6 Q1：窗口事件方法根查询。参数是可达方法中静态
    // `载入 (窗口X)` 第 1 实参的窗口引用（TAG 优先、名字回退），返回该
    // 窗口 0x0A/form 事件表绑定的方法 TAG。ECL 只检查被**可达载入**
    // 引用的窗口的事件方法；缺省（空回调）= 不加入窗口事件根。
    std::function<std::vector<std::uint32_t>(std::uint32_t tag,
                                             std::string_view name)>
        window_event_methods;
    // B123：事件方法 TAG 判定（窗口/控件/菜单 0x0A / form 事件表绑定）。
    // 事件方法的空白 `返回 ()` ECL 接受（返回类型来自事件签名，不是源码
    // 声明）；ReturnCheckOptions::event_method_tags 直接转发本回调。
    std::function<bool(std::uint32_t)> event_method_tags;
};

struct BindStats {
    std::uint32_t assemblies = 0;
    std::uint32_t methods = 0;
    std::uint32_t variables = 0;
    std::uint32_t constants = 0;
    std::uint32_t types = 0;
    std::uint32_t dlls = 0;
    std::uint32_t libraries = 0;
    std::uint32_t library_commands = 0;
    std::uint32_t library_constants = 0;
    std::uint32_t refs = 0;
    std::uint32_t bound = 0;       // 成功写入 TAG 的引用数
    std::uint32_t tags_assigned = 0;
    std::uint32_t errors = 0;
    std::uint32_t warnings = 0;
    // 导入模块方法体内的 TextCode/RawStmt 缺口：只统计，不报错。
    std::uint32_t imported_parse_gaps = 0;
    double elapsed_ms = 0.0;
};

struct BindResult {
    BindStats stats;
    std::vector<BindDiagnostic> diagnostics;
    // 绑定期程序集旧 TAG → 新 TAG。txt 路径的类程序集可能从 0x49 占位
    // 空间改分配到 0x09 空间，而变量/参数/返回类型码仍保留旧值；类型名
    // 与类继承解析需要借助该映射把旧类码映射回程序集。
    std::unordered_map<std::uint32_t, std::uint32_t> assembly_tag_aliases;

    bool ok() const noexcept { return stats.errors == 0; }
    std::uint32_t count(std::string_view code) const noexcept;
};

// 0x500 符号名回绑统计（exe/check 的 .e 合并 AST 预处理，W50k）。
struct SymbolNameRebindStats {
    std::size_t type_aliases = 0;
    std::size_t variable_refs = 0;
    std::size_t module_method_refs = 0;
    std::size_t ambiguous_variable_refs = 0;
    std::size_t ambiguous_module_refs = 0;
    std::size_t unresolved_module_refs = 0;
    // 按名+接收者类唯一命中、但目标方法只有 19B 声明桩（无实现体）：
    // 不静默绑定成 Method（否则 codegen 会发空调用），保留 Module 诊断。
    std::size_t unimplemented_module_refs = 0;
    // 旧成员 TAG 按“owner 别名 → 当前类型 + 成员名唯一”重绑定。
    std::size_t member_refs = 0;
    std::size_t ambiguous_member_refs = 0;
    std::size_t unresolved_member_refs = 0;
    // 旧模块常量 TAG 按“0x500 名 + 当前常量表唯一”重绑定。
    std::size_t constant_refs = 0;
    std::size_t ambiguous_constant_refs = 0;
    std::size_t unresolved_constant_refs = 0;
    // 旧 DLL 命令 TAG（0x500 符号名）按“当前 DLL 声明表同名唯一”回绑。
    std::size_t dll_refs = 0;
    std::size_t ambiguous_dll_refs = 0;
    std::size_t unresolved_dll_refs = 0;
    // owner 收窄（旧块序号 delta 对齐当前模块常量区间）统计。
    std::size_t constant_owner_blocks = 0;
    std::size_t constant_owner_ambiguous_blocks = 0;
    std::size_t constant_owner_unresolved_blocks = 0;
    std::size_t constant_owner_refs = 0;
    std::size_t constant_owner_ambiguous_refs = 0;
    std::size_t constant_owner_unresolved_refs = 0;
    // `窗口.窗口程序集变量` → RefExpr Variable(成员 TAG) 归一化条数
    // （docs/reference/latest-window-props-plan.md §6.1 P1）。
    std::size_t window_assembly_member_refs = 0;
    std::vector<std::string> warnings;
};

// ---------- 显式常量恢复（exe --recover-constants，默认不启用） ----------
//
// 参考 `.e` 的资源段常量在 cli 层转成该与 arena 无关的平面结构；恢复时只
// 把参考常量复制进当前 Program（StringId/Range 在目标 arena 重新登记）。
struct ReferenceConstant {
    std::uint32_t tag = 0;
    std::uint16_t flags = 0;
    ast::LitKind kind = ast::LitKind::Empty;
    // 参考值首字节不属于已知编码（parse_e 会映射成 Empty）：恢复保守跳过，
    // 避免把未知载荷当 0/空值发射。
    bool unknown_kind = false;
    std::string name;
    std::string remark;
    std::uint64_t value = 0;  // double 位模式 / 逻辑值
    std::string text;
    std::vector<std::uint8_t> bytes;
    std::vector<std::uint8_t> raw_block;  // [u32 块体长][flags][名][备注][值]
    std::uint32_t raw_offset = 0;
};

struct ReferenceConstantSource {
    std::string path;
    std::vector<ReferenceConstant> constants;
};

struct ConstantRecoveryReport {
    std::size_t recovered = 0;
    std::size_t skipped = 0;
    std::vector<std::string> log;       // 成功：constant-recover: tag=... name=...
    std::vector<std::string> warnings;  // 跳过：constant-recover: skip ...
};

// 只补当前 Program 中“被 0x500 符号名引用、但常量表缺失”的 TAG：
//   - 匹配条件：TAG 相同 + 名字相同 + 参考值长度/类型自洽；
//   - 已有常量（同 TAG/同名字）一律不覆盖；
//   - 多参考源/同源多命中视为歧义，跳过并告警；
//   - 必须在 resolve_symbol_name_refs 之前调用，让既有按名回绑消除旧 TAG。
ConstantRecoveryReport recover_missing_constants(
    ast::Program& program, std::span<const ReferenceConstantSource> sources);

// 按 `.e` 0x500 符号名回绑声明表外的 TAG（只处理 parse_e 标记
// Ref::symbol_named 的引用）：
//   1. 变量：方法参数/局部 → 程序集成员 → 全局，按名唯一匹配；
//   2. 模块方法：`RefKind::Module` 按名 + 接收者声明类（沿继承链）消歧，
//      平坦调用先按与裸名名称连接一致的规则过滤（丢弃无关 0x49 类方法、
//      同类优先、本地方法优先于模块导入方法），再要求唯一有实现体；
//      多候选不猜，记歧义告警；
//   3. DLL 命令：`RefKind::Dll` 按 0x500 符号名匹配当前 DLL 声明表，同名
//      唯一则回绑到声明 TAG。
// 只重写 exe/check 的合并 AST，不写回 `.e`/txt。
// skip_method_tags：调用方已知其引用已无 symbol_named（模块导入克隆体），
// 阶段 1 的变量按名回绑对这些方法为空转，可直接跳过（不影响回绑结果）。
// allow_module_stub_rebind：`ec`（易模块输出，程序类型 1000）专用。开启时
// 允许把 0x500 旧 TAG 回绑到“唯一同名 + 签名匹配 + TAG 落在 0x0C 模块记录
// 空间”的 19B 声明桩（目标可确定，`.ec` 只记录引用、由消费者经依赖模块
// 解析）。check/exe 必须保持 false：非模块工程回绑到无实现体桩会发射空调用。
// imported_method_tags：模块导入方法 TAG 集（本地优先判定用；nullptr 时
// 退化到 0x0C 记录区间/隐藏程序集名判据）。module_project 对齐
// BindOptions::module_project：模块工程编译时其源码方法全部视为本地。
SymbolNameRebindStats resolve_symbol_name_refs(
    ast::Program& program,
    const std::unordered_set<std::uint32_t>* skip_method_tags = nullptr,
    bool allow_module_stub_rebind = false,
    const std::unordered_set<std::uint32_t>* imported_method_tags = nullptr,
    bool module_project = false);

// 文本工程专用：bind 完成后归一化 `窗口X.程序集成员` 为直接变量引用。
// txt 通路 bind 早于 `text::assign_window_tags`（窗口 self_tag 仍是 0），
// `.e` 通路的 `resolve_symbol_name_refs` 内归一化无法按 TAG 命中；文本
// 绑定已由 binder 解析成员 TAG，这里按窗口名补做同一改写。无操作时 O(n)。
void normalize_txt_window_assembly_members(ast::Program& program);

// ---------- B101：`.e` 无 TAG 文本行（TextCode）展开 ----------
//
// ECL 编译 `.e` 时把 flags=0x40 文本行当易语言源码语句解析（合法源码
// 正常编译执行；非法行报错误(14)/(30)/(37) 等）。ecxx 在绑定前把
// StmtKind::TextCode 展开成 AST 语句：
//   1. expand_text_code_syntax：在模块导入**之前**调用（新增引用必须落在
//      导入区间之前，否则会被导入引用过滤当成模块符号）；语法解析并替换
//      语句；语法失败替换为空语句并产生 ECL_14 诊断；注释/空行按空语句
//      处理（ECL 忽略）。0x0C 模块记录空间内的模块实现/声明桩保持原样。
//   2. bind_expanded_text_code：模块导入完成后调用，构建符号表并对展开
//      语句中的新引用做窄口径绑定（只碰新语句子树与 [ref_begin, ref_end]
//      区间），把 BIND_NOT_FOUND 转换成 ECL 语言连接错误码
//      （命令/DLL → 37，变量 → 30）。
// 导入模块方法体（BindOptions::imported_method_tags）与 parse_e 合成的
// “无法还原的紧凑赋值”文本行保持原样。t2e/e2t 不调用这两个入口（AST
// 结构不变时字节输出不变）。
struct TextCodeExpansion {
    struct Statement {
        ast::StmtId stmt = 0;
        std::uint32_t method_index = 0;
    };
    std::vector<Statement> statements;
    std::uint32_t ref_begin = 0;  // 展开新增引用的首 ID（1 基）
    std::uint32_t ref_end = 0;    // 展开新增引用的末 ID（1 基，含）
    std::uint32_t syntax_errors = 0;
    std::uint32_t expanded = 0;
    std::uint32_t skipped = 0;
};

void expand_text_code_syntax(ast::Program& program,
                             const BindOptions& options, BindResult& result,
                             TextCodeExpansion& expansion);

void bind_expanded_text_code(ast::Program& program,
                             const BindOptions& options, BindResult& result,
                             TextCodeExpansion& expansion);

// 文本态 AST → 绑定态 AST：按 TAG 空间重新分配声明 TAG，解析全部可达引用。
// 成功/失败都以诊断表示；只有内部无法建立符号表时才返回 Status 失败。
common::Result<BindResult> bind_program(ast::Program& program,
                                        const BindOptions& options = {});

// 已绑定 AST（.e）的 TAG/引用校验：不重新分配 TAG，只检查
// 缺失/重复/种类错误/越界，以及 lib=0xFFFE 的占位目标。
common::Result<BindResult> check_bound_program(
    const ast::Program& program, const BindOptions& options = {});

// B101：txt 通路（check/exe/ec）在 bind_txt_program 之后的窄口径复核。
// 只对 BindOptions::imported_method_tags / imported_class_tags 覆盖的导入
// 模块方法体报 ECL_10006/10008（binder 对导入方法早退，不会产生该诊断），
// 不引入 check_bound_program 的其它诊断，t2e 容错路径不受影响。
void check_imported_name_link(const ast::Program& program,
                              const BindOptions& options, BindResult& result);

// B101：把 0x0C 模块记录 0x49 类区间内、且实际存在于 program 的类 TAG
// 并入 imported_class_tags：IDE 消费者把模块符号内联在 `.e` 中时导入器
// 没有 old→new 映射（tag_map 为空），这些内联类/方法同样必须参与
// 10006/10008 名称连接扫描。调用方负责对最终向量排序去重。
void append_module_class_range_tags(const ast::Program& program,
                                    std::vector<std::uint32_t>& class_tags);

// R7：ECL 模块消费者在“名称连接”阶段必然拒绝的诊断码——祖先程序集变量
// 裸名（ECL_10006）与祖先成员显式访问（ECL_10008）；B101 追加空数据类型
// （ECL_10013，公开 `.数据类型` 无成员变量）。`ec` 在写出 `.ec` 前据此
// 拒绝；其它诊断（ECL 实测接受 10044/伪装代码等）保持既有 warning
// 行为，不得全量提升为错误。
bool is_ec_consumer_name_link_error(std::string_view code) noexcept;

// B101 D5：程序类型 1000 的模块源在 ECL 模块编译期（`make -p`）即致命的
// 诊断码。除消费者名称连接错误（10006/10008/10013）外，数组命令实参错误
// （10050/10051/10052）也会让 ECL 拒绝产出 `.ec`（k1/k2 实测）。`ec`
// 写侧据此 rc=3 不写 `.ec`；10044 等按 backlog R7 的既有结论保持 warning。
bool is_module_source_fatal(std::string_view code) noexcept;

// `.数据类型` 数组成员固定维长为 0 时，ECL 报错误(10019)。2026-12-02：
// 用户要求 ecxx 重编译时导入模块的 TypeDecl 也参与校验，因此 exe/ec/check
// 在模块 `.ec` 导入**之后**调用一次（本地+导入类型统一扫描，避免重复）。
// 边界修正：只有 TypeDecl 成员报 10019；类程序集成员数组与普通/窗口
// 程序集变量数组维长 0 合法（动态数组），不进入本函数。
void check_type_member_arrays(const ast::Program& program,
                              BindResult& result);

// B101：有名 `.数据类型` 无成员变量 → ECL 错误(10013)
// `自定义数据类型“X”无成员变量。`。与 10019 不同，ECL 消费者导入含公开
// 空类型的模块也会在名称连接阶段报该码，因此必须在模块导入**之后**调用
// （本地与导入类型一起覆盖）。模块内部隐藏名类型（`__ecmod*`）不进入
// 消费者名称连接，不报。`check` 结果 rc=1；`ec` 写侧按致命码拒绝。
void check_empty_data_types(const ast::Program& program, BindResult& result);

// t2e 容错后处理：把仍含未绑定 Ref 的语句原地改成 flags=0x40 文本代码行
// （保留源码行原文，GBK + NUL + 零域 + 36 01）。找不到源码行时退化为
// `未解析: <名字>`。不生成占位 TAG，不写非法 TAG。
struct UnboundRewriteStats {
    std::uint32_t statements = 0;  // 已改写语句数
    std::uint32_t refs = 0;        // 未绑定 Ref 总数
};

common::Result<UnboundRewriteStats> rewrite_unbound_as_text(
    ast::Program& program, std::string_view project_dir);

const char* diagnostic_code_not_found() noexcept;
const char* diagnostic_code_ambiguous() noexcept;
const char* diagnostic_code_receiver_unknown() noexcept;
const char* diagnostic_code_decl_duplicate() noexcept;
const char* diagnostic_code_decl_cycle() noexcept;
const char* diagnostic_code_decl_base_not_found() noexcept;
const char* diagnostic_code_tag_duplicate() noexcept;
const char* diagnostic_code_tag_kind() noexcept;
const char* diagnostic_code_tag_invalid() noexcept;
const char* diagnostic_code_tag_range() noexcept;

// W10d：调用参数检查。
const char* diagnostic_code_arg_count_too_few() noexcept;
const char* diagnostic_code_arg_count_too_many() noexcept;
const char* diagnostic_code_arg_ref_required() noexcept;
const char* diagnostic_code_arg_array_required() noexcept;
const char* diagnostic_code_arg_type_mismatch() noexcept;

}  // namespace ecxx::bind
