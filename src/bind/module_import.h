// ecxx — .ec 易模块导入（W6b）
//
// 把 `.ec`（与 .e 同容器）解析成 AST 后，按 docs/modules.md 的公开标志筛选
// 符号，克隆进消费者 Program 的 arena：
//   - 方法（含类/窗口程序集方法体）完整克隆；无实现体的声明桩按空实现
//     导入并显式告警；
//   - IDE 0x0C 消费者（attr&0x80 声明桩 + 记录空间 TAG）：按名/记录区间
//     就地填充消费者声明桩（默认开启；ECXX_MODULE_FILL=0 回退到旧的
//     TAG 交集裁剪，见 .cpp）；
//   - 公开类型 flag & 0x1；公开 DLL flag & 0x2；
//   - 有名常量/全局即公开；私有符号保留但改成不可见内部名，供模块自身调用。
//
// 所有模块符号分配确定性 TAG（低 24 位从 0xE00000 起），并登记 old→new
// 映射；消费者 .e 里 Ref{lib=0xFFFE, tag=原模块 TAG} 由 remap_module_refs
// 改为合并后的方法 TAG。模块内部引用在克隆时同步重映射。
#pragma once

#include "ast/ast.h"
#include "common/result.h"
#include "model/window_model.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <unordered_set>
#include <vector>

namespace ecxx::bind {

// 按值扫描条目原始字节，把其中的旧方法 TAG 原位替换为新 TAG。
// module_import 与 t2e（form JSON 事件重建）共用；命中后跳过 4 字节，
// 其余字节原样保留。返回替换个数。
std::size_t relocate_method_tag_bytes(
    std::vector<std::uint8_t>& bytes,
    const std::unordered_map<std::uint32_t, std::uint32_t>& method_map);

// 模块 `.ec` 实现体中未声明 0x25 局部 TAG 的使用形态（W50k）。
// 声明缺失时按用法定型隐藏占位，避免把数组/结构基址一律当 Int。
struct UndeclaredLocalUsage {
    bool used_as_array = false;      // 取数组成员数(56)/下标基址
    bool has_member_base = false;    // 作为 Member.expr_a
    bool member_owner_conflict = false;  // 多个不同 owner 类型
    std::uint32_t member_owner = 0;  // Member.u32a（接收者类型码）
    std::vector<std::uint32_t> member_tags;  // 访问过的成员 TAG
};

struct ModuleTagMapping {
    std::uint32_t old_tag = 0;
    std::uint32_t new_tag = 0;
    ast::RefKind kind = ast::RefKind::Variable;
    // 该映射是否可应用到消费者自身的引用/类型码。模块已内联、只登记
    // “旧模块 TAG → 内联副本 TAG”的跳过路径置 false：这些映射用于模块侧
    // 解析（0x0D EPK 调用者 TAG 等），但消费者自己的同名 TAG 是**另一个
    // 符号**，按裸 TAG 应用会改写消费者引用（B16-3 ECL_10002 根因）。
    bool apply_to_consumer = true;
};

// 一个模块在消费者 TAG 空间中分配的连续区间：首 TAG + 符号数。
// 对应 0x0C 模块记录的 (tags[i], counts[i]) 并行表项；同一空间内
// TagAllocator 顺序分配，因此 [tag, tag+count) 即该模块的符号区间。
struct ModuleTagSpace {
    std::uint32_t tag = 0;
    std::uint32_t count = 0;
};

// 判断 tag 是否落在模块 0x0C 记录的 (first, count) 空间区间内。
// 真实 IDE 工程的序号计数器跨空间共享（JBec 记录 `0x283BA61E:1096`
// 实际覆盖 2×0x28 + 1094×0x18），因此按低 24 位序号比较：
//   - 空间相同：直接比较；
//   - 空间不同：仅当两边都属于常量空间 {0x18, 0x28} 时允许；
//   - 其他跨空间组合一律不匹配（避免不同空间同 low24 误判）。
// 调用方保证区间来自同一模块记录。
bool module_range_contains(std::uint32_t first, std::uint32_t count,
                           std::uint32_t tag);

struct ModuleImportStats {
    std::size_t modules = 0;
    std::size_t merged_methods = 0;
    std::size_t public_methods = 0;
    std::size_t public_constants = 0;
    std::size_t public_globals = 0;
    std::size_t public_types = 0;
    std::size_t public_dlls = 0;
    std::size_t tag_entries = 0;
    std::size_t skipped_class_methods = 0;
    // 声明模式（t2e --module-decls）生成的公开声明桩方法数；与方法体克隆
    // 路径互斥，不为 0 时 merged_methods 只含声明桩。
    std::size_t declaration_methods = 0;
    // IDE 0x0C 消费者：按名/记录空间匹配并就地填充的声明桩方法数。
    // TAG/owner/名字保持消费者侧，只替换实现体（fill_existing 路径）。
    std::size_t filled_declaration_methods = 0;
    // 同名多候选、无法唯一定位的声明桩方法数（未填充，已输出诊断）。
    std::size_t ambiguous_declaration_methods = 0;
    // 方法级 TAG 别名：消费者声明桩重定向到模块私有类克隆方法（声明桩
    // 本身保留 19B 空体，不再就地填充）。
    std::size_t aliased_private_methods = 0;
    // 虚方法覆盖链补入的私有类方法数（基类同名覆盖、模块 #29 OnConnect 等）。
    std::size_t override_chain_methods = 0;
    // 消费者声明桩在模块 .ec 中找不到同名/同序号公开方法的数量。
    std::size_t unmatched_declaration_stubs = 0;
    // IDE 0x0C 消费者不内联模块窗口：填充路径上引用 0x52 窗口对象 TAG
    // 或属于窗口程序集的模块 UI 方法。这些方法不填充/不克隆（按 ECL
    // 行为保留消费者声明桩），由单条汇总告警记录。
    std::size_t skipped_module_ui_methods = 0;
    std::size_t module_windows = 0;
    // 0x0A 事件 + 窗口条目扩展数据中还原的事件总数。
    std::size_t module_window_events = 0;
    // 窗口条目字节中按映射重定位的方法 TAG 数（0x0A 为空时的真实模块绑定）。
    std::size_t relocated_entry_tags = 0;
    double elapsed_ms = 0.0;
};

// 模块窗口记录：model 内的全部 TAG（程序集/对象/自身/控件/菜单）已按
// tag_map 重映射，可直接并入消费者 model::WindowSet 由 writer 写出。
// 条目原始字节（unknown28/扩展数据/tail/菜单中段）原样保留，其中引用的
// 方法 TAG 已按新 TAG 重定位。
struct ModuleWindowRecord {
    model::WindowModel model;
    std::uint32_t old_asm_tag = 0;
    std::uint32_t old_object_tag = 0;
    std::uint32_t old_self_tag = 0;
    // 条目字节中重定位的方法 TAG 数；>0 且模块 0x0A 为空时由调用方告警。
    std::size_t relocated_method_tags = 0;
};

// 模块窗口来源身份（消费者 TAG 空间）：用于区分 `.e` 资源段里的窗口是
// 工程自有还是模块窗口。t2e 会把模块窗口写进消费者 0x400，重新导入时
// 按同名 0x19 程序集复用（reuse_consumer），不会产生 ModuleWindowRecord，
// 因此必须单独记录“这些都是模块窗口”的标识别（程序集 TAG + 窗口名）。
struct ModuleWindowIdentity {
    // 消费者空间的 0x19 窗口程序集 TAG（无法定位时为模块原 TAG）。
    std::uint32_t asm_tag = 0;
    // 窗口名（UTF-8）。模块无名窗口为空串；与 asm_tag 一起匹配资源段窗口。
    std::string name;
};

// 模块窗口事件记录（等价 0x0A 记录）：old_* 为模块原值（条目扩展数据路径
// 直接写重映射后的值），window_tag/target_tag/method_tag 为重映射后的值；
// remapped=false 表示存在无法映射的 TAG（已计入 warning）。
// 来源可能是 0x0A 段，也可能是窗口条目扩展数据（真实模块 0x0A 常为空）；
// 两条路径按四元组去重，由 t2e/运行期统一消费。
struct ModuleEventRecord {
    std::uint32_t window_tag = 0;
    std::uint32_t target_tag = 0;
    std::uint32_t event_id = 0;
    std::uint32_t method_tag = 0;
    std::uint32_t old_window_tag = 0;
    std::uint32_t old_target_tag = 0;
    std::uint32_t old_method_tag = 0;
    bool remapped = true;
};

// IDE 0x0C 填充路径按模块跳过的 UI 方法数（窗口程序集方法 / 不安全的
// 0x52 用法 / 控件菜单 TAG）。import_modules 把它们汇总成单条告警，
// 避免逐方法刷屏。
struct ModuleUiSkip {
    std::size_t module_index = 0;
    std::string module_name;
    std::size_t methods = 0;
    std::size_t window_assembly = 0;     // 0x19 窗口程序集方法/事件
    std::size_t unsafe_window_refs = 0;  // 0x52 非 `载入` 第 1 实参
    std::size_t unsafe_control_refs = 0; // 0x16/0x26 控件/菜单引用
    std::size_t unsafe_unresolved_consts = 0;  // 模块常量表之外
    std::size_t unsafe_struct_choices = 0;     // 结构型 选择/多项选择
};

// 模块 UI 方法的可填充性分类（对齐 ECL：模块窗口/UI 方法内联进消费者）。
// ECL OBJ 证据见 docs/reference/remaining-codegen-abi.md §2.3。
enum class ModuleUiMethodKind : std::uint8_t {
    NotUi = 0,          // 方法体不引用 0x52 窗口对象
    WindowAssembly,     // 属于 0x19 窗口程序集（窗口事件方法保持空桩）
    SafeLoadOnly,       // 0x52 仅作 krnln#200 `载入` 的第 1 实参；
                        // 且无 0x16/0x26 控件/菜单引用 → 可安全填充
    UnsafeWindowRef,    // 0x52 出现在其它位置（不能内联，保持声明桩）
    UnsafeControlRef,   // 引用 0x16/0x26 控件/菜单单元 TAG
    // 以下两项是“安全 UI 方法”的附加可编译性护栏：命中的方法填充后
    // codegen 必然失败（会新增降级），因此本批继续保留消费者声明桩，
    // 等对应 codegen/常量批次补齐后放开。
    UnsafeUnresolvedConst,  // 引用模块常量表之外的 0x18/0x28 常量
    UnsafeStructChoose,     // 选择/多项选择 的结构分支（codegen 未实现）
};

// 按 TAG 空间（不按名字）判定模块方法能否在消费者中填充实现体。
ModuleUiMethodKind classify_module_ui_method(const ast::Program& program,
                                             const ast::Method& method);

// `.ec` 0x0D（易包信息段1）按程序段方法表顺序记录的“外部易包方法”。
// 静态编译下，可达代码调用这些方法时 ECL 报 10148；动态/独立编译允许，
// 运行期需要对应 EPK。记录 caller 与 callee 两侧信息，供 CLI 按调用方
// 定位错误（ECL 的错误位置是调用方，而不是 EPK 方法）。
struct ExternalEpkCall {
    std::size_t module_index = 0;
    std::string module_name;      // 0x0C/工程元数据里的模块名
    std::string caller_assembly;  // 模块 .ec 内的程序集显示名
    std::string caller_method;    // 调用方子程序名
    std::uint32_t caller_method_tag = 0;  // 模块 .ec 内部 TAG
    std::string callee_method;    // 被调 EPK 方法名（可能为空）
    std::uint32_t callee_method_tag = 0;
    std::string epk_name;         // 0x0D 中的易包名（GBK 已转 UTF-8）
    // 消费者侧对应的方法 TAG：优先 0x0C 声明桩按名/序号匹配，其次模块
    // tag_map 的 old→new 映射。0 表示本次导入无法定位到消费者方法，
    // CLI 不能据此证明可达（不会报 10148，避免误伤）。
    std::uint32_t consumer_caller_tag = 0;
    // true 表示“消费者声明桩 → 0x0D 外部易包方法”的直达边（消费者直接
    // 调用被 0x0D 标记的方法）。普通/独立编译模式的汇总告警只统计模块
    // 内部调用边，保持既有输出不变；静态 10148 判定两类边都参与。
    bool declared_direct = false;
};

// 消费者直接调用声明式模块（0x0D 外部易包）公开方法的映射：
// 消费者 `.e` 的调用引用使用模块侧 TAG（RefKind::Module，lib=0xFFFE），
// 而合并后的消费者声明桩使用消费者 TAG。G2 派发需要按模块侧 TAG 找到
// 方法签名（消费者声明桩）与 EPK 名。
struct ExternalEpkMethod {
    std::size_t module_index = 0;
    std::uint32_t module_tag = 0;    // 消费者引用中的 lib=0xFFFE TAG
    std::uint32_t consumer_tag = 0;  // 合并后的消费者声明桩/克隆 TAG
    std::uint32_t consumer_index = 0;  // Program.methods 下标（如可得）
    std::string epk_name;            // 0x0D 中的易包名（UTF-8）
    std::string method_name;         // 模块方法名（UTF-8）
};

// 模块公开方法在模块 `.ec` 里只有 19B 声明桩（无实现体），且其 0x0D
// 为空（不是外部易包方法）。这类方法合并成消费者空实现后，可达调用会
// 静默返回 0；CLI 在 LinkPlan 后按 TAG/名字命中即编译期报错。
struct UnimplementedModuleMethod {
    std::size_t module_index = 0;
    std::uint32_t module_tag = 0;    // 模块 `.ec` 内 TAG
    std::uint32_t consumer_tag = 0;  // 合并后消费者 TAG
    std::string module_name;
    std::string method_name;
};

// 含 0x0D 外部易包方法的模块的内部调用图：静态 10148 判定需要把消费者
// 可达声明桩映射回模块方法，再沿模块内部调用边求可达的 EPK 调用方。
// 只为“0x0D 非空”的模块建立（client 仅 1 个），不承担普通模块的图开销。
struct ModuleEpkReachability {
    std::size_t module_index = 0;
    std::vector<std::uint32_t> method_tags;               // 与 callees 同序
    std::vector<std::vector<std::uint32_t>> callees;      // 模块内部方法 TAG
    // 消费者声明桩 TAG → 模块方法 TAG（按名字/记录区间匹配）。
    std::vector<std::pair<std::uint32_t, std::uint32_t>> entries;
};

// 一个待导入模块的声明规格（对应文本配置 `模块` 项）。字符串项只填 path；
// continue_public 目前仅记录，供后续实现“继续公开”重导出语义。
struct ModuleSpec {
    std::string path;
    std::string name;
    bool continue_public = false;
    // 严格回环（`_e2t模式:"0xE"`）从配置 0x0C 记录携带的完整字段：
    // 大小/FILETIME/完整 flags/SHA256 与记录区间。记录区间即消费者低 24
    // 位符号区间；严格消费者桩模式按原值写回（不重算），因此这里主要用于
    // 身份校验（t2e-strict-roundtrip-plan.md §4.6/§4.7 T6/T9）。
    std::uint32_t file_size = 0;
    std::uint64_t file_time = 0;
    std::uint32_t flags = 0;
    bool has_preferred_ranges = false;
    std::vector<ModuleTagSpace> preferred_ranges;
    std::string sha256;
    // 声明模式（t2e --module-decls）：只导入模块的公开方法/常量/类型/DLL
    // 签名并生成 19B 声明桩（attr|0x80），不克隆任何模块方法体/私有方法/
    // 模块窗口；常量按名与工程已有常量合并。用于从依赖模块重建模块 `.e`
    // 时对齐 ECL 消费者（0x0C 记录 + 声明），避免把数万条方法体灌入产物。
    bool declaration_only = false;

    ModuleSpec() = default;
    // 允许 `{module_path}` / vector<string> 调用方零改动迁移。
    ModuleSpec(std::string module_path) : path(std::move(module_path)) {}

    // 导入时使用的路径：优先 `路径`，缺省时退回 `名称`。
    std::string_view import_path() const noexcept {
        return path.empty() ? std::string_view(name) : std::string_view(path);
    }
};

// 一个已合并模块方法体里的解析缺口（TextCode/RawStmt）计数。模块来自
// 第三方预编译 `.ec`，解析器尚未覆盖的字节码不当作消费者源码错误；
// import_modules 汇总为一条 warning，绑定阶段也只统计不报错。
struct ModuleParseGap {
    std::string module_name;
    std::size_t count = 0;
};

// B101：模块 `.ec` 自身的名称连接诊断（只含 ECL_10006/10008）。
// 真实 `.ec` 的类名可能被剥离（空名）或内部化，消费者侧的“源码类”判定
// 不适用；这里按模块自身 0x49 类程序集 + 直接成员/继承表只读扫描。
// check/exe/ec 必须按消费者致命码处理（ECL 导入阶段报错）；t2e/e2t 不消费。
struct ModuleNameLinkDiagnostic {
    std::string code;  // ECL_10006 / ECL_10008
    std::string name;
    std::string message;
    std::string reason;  // 祖先程序集变量 / 祖先程序集成员
    ast::RefKind ref_kind = ast::RefKind::Variable;
    std::string file;
    std::uint32_t line = 0;
    std::uint32_t column = 0;
    std::uint32_t method_tag = 0;
    std::uint32_t code_offset = 0;
};

// 扫描模块 AST 全部 0x49 类（含非公开/无名类）的方法体：
//   - 裸名变量引用命中祖先程序集成员 → ECL_10006；
//   - 显式成员访问命中祖先程序集成员 → ECL_10008。
// skip_class_tags 为已并入消费者、由消费者侧导入扫描覆盖的模块类 TAG
// （避免同一错误报两次）。结果按 RefId 去重。
std::vector<ModuleNameLinkDiagnostic> check_module_name_link(
    const ast::Program& module,
    const std::vector<std::uint32_t>& skip_class_tags = {});

// 一个模块在消费者 TAG 空间中的“公开声明”符号（完整导入路径填充）。
// t2e（非严格）用它把预载的模块实现裁剪成 ECL 消费者 `.e` 的形态：
// 公开方法留 19B 声明桩，私有/实现符号删除。declaration_only 路径不填
// （声明模式另行按 module_spaces 写出）。
struct ModuleDeclarationSymbols {
    std::vector<std::uint32_t> methods;    // 公开方法（0x04）
    std::vector<std::uint32_t> classes;    // 有公开方法的类程序集（0x49）
    // 模块窗口程序集（0x19）。窗口/控件/0x0A 事件属于模块公开资源，
    // t2e 必须随消费者 `.e` 写出；其方法与成员不做声明桩裁剪。
    std::vector<std::uint32_t> windows;
    std::uint32_t flat_assembly = 0;       // 平坦程序集（0x09，可空）
    std::vector<std::uint32_t> types;      // 公开类型（0x41）
    std::vector<std::uint32_t> consts;     // 有名常量（0x18/0x28）
    std::vector<std::uint32_t> dlls;       // 公开 DLL（0x0A）
    std::vector<std::uint32_t> globals;    // 有名全局（0x05）
};

// t2e 裁剪统计（只用于汇总诊断）。
struct ModulePruneStats {
    std::size_t methods_kept = 0;
    std::size_t methods_dropped = 0;
    std::size_t assemblies_kept = 0;
    std::size_t assemblies_dropped = 0;
    std::size_t types_kept = 0;
    std::size_t types_dropped = 0;
    std::size_t consts_dropped = 0;
    std::size_t dlls_kept = 0;
    std::size_t dlls_dropped = 0;
    std::size_t globals_kept = 0;
    std::size_t globals_dropped = 0;
    std::size_t variables_before = 0;
    std::size_t variables_after = 0;
};

struct ModuleImportResult {
    ModuleImportStats stats;
    std::vector<std::string> module_paths;
    std::vector<std::string> module_names;
    // 与 module_paths/names 平行：该成功合并模块在调用方 module_specs
    // （即 0x0C 记录顺序，空路径记录已被 e_module_specs 跳过）中的下标。
    // 批 98：LinkImage +0x34 公式据此把实际保留模块映射回 0x0C 记录，
    // 取 Σ space.count 与记录 file_size/file_time。
    std::vector<std::size_t> module_spec_indices;
    // 与 module_paths/names 平行：成功合并模块的 0x0C 记录 flags
    // （当前只写 bit0 = `继续公开`）。被跳过/内联的模块不追加。
    std::vector<std::uint32_t> module_flags;
    // 本次导入前消费者 arena.refs 的数量。导入克隆的模块方法体/未被方法
    // 引用的克隆节点会追加在其后；check/exe 只需跳过这个下标之后的
    // 模块来源引用（工程自身引用永远在它之前）。SIZE_MAX = 未导入模块。
    std::size_t imported_ref_begin = static_cast<std::size_t>(-1);
    // 同 imported_ref_begin：本次导入前消费者 arena.stmts/exprs 的数量。
    // 文本行展开在导入之前完成，导入节点从这两个下标起连续追加；check
    // 直接按区间跳过导入区，无需再收集十万级语句/引用句柄集合。
    // SIZE_MAX = 未记录（维持全量扫描）。
    std::size_t imported_stmt_begin = static_cast<std::size_t>(-1);
    std::size_t imported_expr_begin = static_cast<std::size_t>(-1);
    // 与 module_paths/names 平行：每个成功完整导入模块的公开声明符号。
    // t2e（非严格）据此裁剪 AST 并重算 0x0C 区间；declaration_only 路径
    // 追加空记录以保持平行。
    std::vector<ModuleDeclarationSymbols> module_declarations;
    // 与 module_paths/names 平行：每个成功合并模块在消费者 TAG 空间中
    // 分配到的空间区间（首 TAG + 数量），用于 t2e 写出 0x0C 模块记录。
    // 只含实际合并的模块；被跳过/内联的模块三组向量都不追加。
    std::vector<std::vector<ModuleTagSpace>> module_spaces;
    // 新分配的模块声明 TAG；bind 的 assign_tags 必须原样保留。
    std::vector<std::uint32_t> preserved_tags;
    // 导入器**新分配**的模块类成员 TAG（0x15 空间）。不含按名复用映射到
    // 消费者自有类成员 TAG 的条目——消费者访问自己声明的成员必须保持合法。
    // bind 用它判定“模块类程序集变量对消费者按名不可见”（ECL 10008）：即使
    // 消费者引用已被 remap_module_refs 改写成这些克隆成员 TAG，也不能当作
    // 接收者自有成员放行（b26 §3/§4 P1）。
    std::vector<std::uint32_t> cloned_member_tags;
    // 模块私有符号原名：消费者按名引用时给出“私有不可见”诊断。
    std::vector<std::string> hidden_symbols;
    // 按模块汇总的模块 UI 方法跳过记录（汇总为单条 warning）。
    std::vector<ModuleUiSkip> module_ui_skips;
    // 原模块 TAG → 合并后 TAG（方法/常量/类型/全局/DLL）。
    std::vector<ModuleTagMapping> tag_map;
    // 0x0C 模块导入到消费者空间的所有方法 TAG（就地填充的声明桩、克隆的
    // 模块方法、私有类克隆、方法别名桩）。EPK `-p` 只导出本工程公开方法，
    // 这些 TAG 不能作为导出/声明根（docs/reference/epk-g3-plan.md §3.3）。
    std::vector<std::uint32_t> merged_method_tags;
    // B125：IDE 消费者把继承方法也写成派生类的 19B 声明桩；按继承链填充
    // 时实现体来自模块的祖先类。ECL 名称连接按方法**实际声明类**的直接
    // 成员表解析裸名，而不是派生声明桩的 owner（B100-R7）。记录消费者方法
    // TAG → 实现体真正所属的消费者类 TAG，扫描 10006/10008 时按后者解析；
    // 否则派生桩会把祖先类自身成员误报（银火箭 HPSocket 14 条）。
    std::unordered_map<std::uint32_t, std::uint32_t>
        imported_method_resolution_owners;
    // `继续公开`（0x0C flags bit0）模块的公开常量在消费者空间中的 TAG。
    // ECL 语义（t2e-strict-roundtrip-plan.md §5.2/§5.5）：这些常量不是
    // “导入常量”（.e 里 flags=4、不导出），而要按源 `.ec` 的公开 flags
    // （2/18）再导出到本模块 `.ec`。与 reexport_const_flags 平行。
    // 同名常量按 `@TAG` 合并：这里只记录消费者已物化的那一份 TAG。
    std::vector<std::uint32_t> reexport_const_tags;
    std::vector<std::uint32_t> reexport_const_flags;  // 源 `.ec` flags（2/18）
    // 模块 0x400 窗口记录（TAG 已重映射，可直接写出）与 0x0A 事件。
    std::vector<ModuleWindowRecord> windows;
    std::vector<ModuleEventRecord> events;
    // 模块里出现的全部窗口来源身份（含被消费者同名窗口/程序集去重、
    // 未产生 ModuleWindowRecord 的窗口）。CLI 的 `.e` 资源通路据此判定
    // 资源段窗口是否来自模块，不按 TAG 段猜测。
    std::vector<ModuleWindowIdentity> window_identities;
    // 模块方法体中调用 0x0D 标记为外部易包方法的调用边（裁剪前扫描）。
    std::vector<ExternalEpkCall> external_epk_calls;
    // 消费者直接调用的声明式模块公开方法（模块 TAG → 消费者声明桩/EPK 名）。
    std::vector<ExternalEpkMethod> external_epk_methods;
    // 无 0x0D 且模块内只有 19B 声明桩的公开方法（消费者侧 TAG）。可达
    // 调用必须编译期报错，禁止落成静默空实现（R12-10c）。
    std::vector<UnimplementedModuleMethod> unimplemented_method_tags;
    // 上述模块的内部调用图与消费者声明桩入口（静态 10148 可达性用）。
    std::vector<ModuleEpkReachability> epk_reachability;
    // C18-7：直接引入模块的初始化方法（`_启动子程序`/`启动子程序`）在
    // 消费者空间的 TAG，按 0x0C 模块记录顺序。只记录真正合并、有实现体
    // 的模块启动方法；找不到/被裁剪的模块不追加。exe 启动桩据此在消费者
    // 启动方法之前逐个调用（不递归依赖模块）。
    std::vector<std::uint32_t> module_startup_tags;
    // B104/T6：本次从 0x0C 模块导入/复用（含未声明局部合成占位）的全局
    // 变量在消费者空间的 TAG。exe 合成启动只对“被可达方法/导出/事件引用”
    // 的模块全局保留生命周期根；未被引用的模块全局不构造/不析构
    // （ECL test3 var=16B，且不初始化 48 个模块全局）。被可达代码引用的
    // 全局仍由 LinkPlan 的 keep_data_var 保活，语义不变。
    std::vector<std::uint32_t> imported_global_tags;
    std::vector<std::string> warnings;
    // 被跳过静态合并的模块中 TextCode/RawStmt（解析器未覆盖的字节码）
    // 语句数。这些方法整体不可达，但缺口不能静默丢弃；调用方据此输出
    // “不可达方法解析缺口报告”汇总。
    std::size_t skipped_parse_gaps = 0;
    // 已合并模块的 TextCode/RawStmt 缺口（按模块名汇总）。与
    // skipped_parse_gaps 分开口径：后者是整份模块被跳过合并时的不可达缺口。
    std::vector<ModuleParseGap> module_parse_gaps;
    // B101：模块自身（含未并入消费者的非公开/私有类）方法体的
    // ECL_10006/10008。ECL 在消费者导入的名称连接阶段即拒绝，因此
    // check/exe/ec 必须把它们当致命诊断（rc=1 / rc=3），t2e 忽略。
    std::vector<ModuleNameLinkDiagnostic> name_link_diagnostics;
    // 自定义数据类型（TypeDecl）成员数组维长 0（ECL 10019）的补充诊断。
    // 2026-12-02 边界修正：类程序集成员、普通/窗口程序集变量数组维长 0
    // 合法（动态数组），不再进入本向量（默认也不钳制）；TypeDecl 成员由
    // check_type_member_arrays 统一覆盖。本向量保留给排查回退
    // `ECXX_DYNAMIC_MEMBER_CLAMP=1`（钳制为 1 + warning）之外的扩展。
    std::vector<ModuleNameLinkDiagnostic> type_member_array_errors;
};

// T16：本次导入映射到消费者空间的模块类程序集 TAG（0x49/0x19 类空间），
// 升序去重，供 BindOptions::imported_class_tags 使用。只取 tag_map 中
// apply_to_consumer 的类程序集映射；内联跳过（0x0C 记录 + 同名实现）的
// 模块没有映射，返回空（该形态的 ECL 名称连接行为未取证，保守不扫）。
std::vector<std::uint32_t> imported_module_class_tags(
    const ModuleImportResult& result);

// 收集模块方法体中引用、但不在 known_vars 里的 0x25 TAG，并记录使用形态：
//   - `取数组成员数`(核心命令 56) 实参 / Index 基址 → used_as_array；
//   - Member 基址 → has_member_base + member_owner/member_tags。
// 结果按 tag 去重；调用方据此给隐藏占位设置动态数组位或结构 owner 类型。
// 对外暴露以便自测直接构造最小 AST 验证推断规则。
void collect_undeclared_local_usage(
    const ast::Program& program,
    const std::unordered_set<std::uint32_t>& known_vars,
    std::unordered_map<std::uint32_t, UndeclaredLocalUsage>& out);

// R15-5/M1：只扫描给定的方法体（活方法子集）。选择性命中子图克隆时，
// 死方法体不进入消费者 arena，其未声明 0x25 局部不再需要合成占位。
void collect_undeclared_local_usage(
    const ast::Program& program,
    const std::unordered_set<std::uint32_t>& known_vars,
    const std::vector<const ast::Method*>& methods,
    std::unordered_map<std::uint32_t, UndeclaredLocalUsage>& out);

// R17-5b：发布版删除命令索引（CMD_INFO state bit4，krnln 197/198/199/607
// 等）。codegen 的 classify_release_trim 在发布编译**整条删除**这些命令
// （不发射调用、不执行实参副作用），因此模块方法体的 EPK 调用边扫描 /
// 发布版可达性也必须在 trim 后的 AST 上计算，否则被删语句里的 EPK 方法
// 仍会启用运行期派发。
struct ReleaseTrimTable {
    // 支持库短名 → 命令序号（升序，供二分查找）。
    std::unordered_map<std::string, std::vector<std::uint32_t>> commands;
    // R18-R4：krnln reserved=44 `是否为调试版`（无库实现、编译期常量折叠）
    // 的命令序号。发布版条件为假、调试版为真；扫描器据此只遍历活跃分支。
    // 与 commands 不同，调试版也会填充（debug_build=true 时 commands 为空）。
    std::unordered_map<std::string, std::vector<std::uint32_t>> debug_version;
    // 构建该表的编译模式：决定 debug_version 命中时条件为 1（调试）或 0。
    bool debug_build = false;

    bool empty() const noexcept {
        return commands.empty() && debug_version.empty();
    }
    const std::vector<std::uint32_t>* find(
        std::string_view short_name) const noexcept {
        const auto found = commands.find(std::string(short_name));
        return found == commands.end() ? nullptr : &found->second;
    }
    const std::vector<std::uint32_t>* find_debug_version(
        std::string_view short_name) const noexcept {
        const auto found = debug_version.find(std::string(short_name));
        return found == debug_version.end() ? nullptr : &found->second;
    }
};

struct ModuleImportOptions {
    // 非空：扫描模块方法体时整棵跳过发布版删除命令的子树。只由 exe
    // 发布版通路传入（debug_build / check / t2e / e2t 必须为空）。
    const ReleaseTrimTable* release_trim = nullptr;
    // R30-R4 T2：`--module-dir` 显式模块搜索目录（命令行顺序；绝对路径）。
    // 绝对路径缺失时优先于工程目录，相对路径时位于工程目录之后。
    std::vector<std::string> search_dirs;
    // 缺失模块在导入阶段直接失败（exe/ec；check/非严格 t2e 保持 warning）。
    bool missing_is_error = false;
    // 多候选且内容不同、无法按 0x0C 大小/时间唯一裁决时直接失败
    // （exe/ec；check/非严格 t2e 告警后按优先级选择）。
    bool ambiguous_is_error = false;
    // 跳过 clone 前对模块 arena 的整块紧凑拷贝（check 峰值预算宽松，
    // 省掉一次峰值拷贝；exe/ec 保持默认 shrink）。
    bool skip_shrink = false;
};

// R30-R4 T2：模块搜索来源。用于诊断与多候选列表。
enum class ModuleSource : std::uint8_t {
    kNone,
    kAbsolute,
    kProjectDir,                  // 工程目录/相对路径直接命中
    kModuleDir,                   // --module-dir 命中
    kEnvDir,                      // ET_ECOM_DIR 命中
    kAutoInstall,                 // E 根派生 <root>\ecom（--e-home/注册表等）
    kFallback,                    // D:\e\ecom 等旧硬编码安装目录
    kAbsoluteFallbackModuleDir,   // 绝对路径缺失 → --module-dir
    kAbsoluteFallbackProject,     // 绝对路径缺失 → 工程目录（ECL 口径）
    kAbsoluteFallbackEnv,         // 绝对路径缺失 → ET_ECOM_DIR（ecxx 扩展）
    kAbsoluteFallbackAutoInstall, // 绝对路径缺失 → E 根派生 <root>\ecom
    kAbsoluteFallbackInstall,     // 绝对路径缺失 → 旧硬编码安装目录
};

std::string_view module_source_label(ModuleSource source);

// 一个搜索到的模块候选（已按 canonical 路径去重，按优先级排序）。
struct ModuleFileCandidate {
    std::string path;
    ModuleSource source = ModuleSource::kNone;
    std::uint64_t size = 0;
    std::uint64_t file_time = 0;
    std::string sha256;  // 多候选时才计算（内部比较内容是否相同）
};

// R30-R4 T2：一次模块搜索的完整结果。
struct ModuleFileResolution {
    std::string path;             // 选定路径（缺失时为空）
    std::string original_path;    // 0x0C 记录原文（绝对路径分支填写）
    ModuleSource source = ModuleSource::kNone;
    std::vector<ModuleFileCandidate> candidates;
    bool missing = false;         // 0 个候选
    bool ambiguous = false;       // 多候选内容不同且无法按记录唯一裁决
    bool selected_by_record = false;    // 用 0x0C 大小/时间唯一裁决
    bool identical_duplicates = false;  // 多候选但 SHA256 全部相同
    // 失败/诊断文案（missing/ambiguous/selected_by_record 时非空）。
    std::string error;
};

// 按 §4.1 顺序解析模块：
//   绝对路径存在 → 用它；
//   绝对缺失 → search_dirs（命令行顺序）→ 工程目录 → ET_ECOM_DIR → 安装目录；
//   相对路径 → 工程目录 → search_dirs → ET_ECOM_DIR → 安装目录。
// 不查 CWD、不查工程父/祖父目录。多候选按 canonical 去重后：
//   SHA256 全同 → 最高优先级；
//   0x0C file_size/file_time 恰好匹配一个 → 用它；
//   否则 ambiguous=true（path 仍为最高优先级候选，供容错命令使用）。
ModuleFileResolution resolve_module_candidates(
    std::string_view spec, std::string_view project_dir,
    const std::vector<std::string>& search_dirs = {},
    std::uint32_t record_file_size = 0,
    std::uint64_t record_file_time = 0);

// 解析并合并 module_specs 中的全部 .ec。spec 的路径可为绝对路径、工程
// 相对路径或 `$名字.ec`（按 ET_ECOM_DIR / D:\e\ecom 等目录搜索）。
// lazy_allowed=true 时（仅 `exe` 默认编译路径）启用 R15-5 方法/声明/子图
// 惰性合并；check/t2e/e2t/obj/--no-prune/--strict-all 必须保持 false。
common::Result<ModuleImportResult> import_modules(
    ast::Program& consumer, const std::vector<ModuleSpec>& module_specs,
    std::string_view project_dir, bool lazy_allowed = false,
    const ModuleImportOptions* options = nullptr);

// 把消费者 .e AST 中 lib=0xFFFE 的模块引用按 tag_map 重映射到合并后的
// 符号（txt 消费者按名绑定，不需要此步）。
common::Status remap_module_refs(ast::Program& consumer,
                                 const ModuleImportResult& result);

// t2e（非严格）写出 `.e` 前裁剪依赖模块的实现：只保留
// ModuleImportResult::module_declarations 标记的公开声明符号——
//   - 公开方法体替换为 19B 空实现（attr|0x80），保留参数、删除局部变量；
//   - 类程序集只保留有公开方法的类，成员表清空；平坦程序集改名
//     `__HIDDEN_TEMP_MOD__`；
//   - 删除模块私有/隐藏方法/程序集/类型/常量/DLL/全局与模块窗口程序集；
//   - 变量表按剩余声明/工程自身符号重排，重新计算方法/程序集区间与
//     全局区。
// 工程自身符号不受影响；调用后 module_declarations 对应的公开声明 TAG
// 与 0x0C 区间保持一致，exe/check 可再按 0x0C 记录从 `.ec` 填充实现。
ModulePruneStats prune_module_implementations(ast::Program& program,
                                              const ModuleImportResult& result);

// 按 `.ec` 搜索规则解析模块路径；找不到返回空串。严格回环 e2t 需要它
// 计算 SHA256，t2e 需要它校验。search_dirs 对应 `--module-dir`。
std::string resolve_module_file(
    std::string_view spec, std::string_view project_dir,
    const std::vector<std::string>* search_dirs = nullptr);

// 严格回环的模块身份校验：逐个解析并计算模块 `.ec` 的 SHA256，与配置携带
// 值比较；文件缺失或 SHA 不符返回 failure（调用方必须非 0 退出，不得静默
// 重算/继续）。不解析方法体/不合并符号（消费者桩已由文本携带）。
common::Status verify_module_identities(
    const std::vector<ModuleSpec>& specs, std::string_view project_dir,
    const std::vector<std::string>* search_dirs = nullptr);

}  // namespace ecxx::bind
