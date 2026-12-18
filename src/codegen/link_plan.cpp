// ecxx — 可达性裁剪计划 LinkPlan（W34）实现
//
// 阶段 1 只做 keep/skip：不重编号 TAG/符号，不做 TAG 重写。图上节点按
// AST 的既有身份（方法下标 + TAG 集合）表示；所有语句/表达式遍历都走
// ast::RecursiveVisitor，避免第二份 kind 分派。
#include "codegen/link_plan.h"

#include "ast/visit.h"
#include "codegen/data_layout.h"
#include "common/hex.h"
#include "codegen/program_object.h"
#include "codegen/release_trim.h"
#include "model/module_public.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecxx::codegen {
namespace {

constexpr std::uint32_t kAssemblyClassSpace = 0x49u;
// krnln `置入代码`（reserved=45）。模块内联汇编可能直接按下标读 vtable。
constexpr std::uint32_t kInlineAsmCommandTag = 656u;

bool class_prune_diag_enabled() {
    static const bool enabled = [] {
        const char* raw = std::getenv("ECXX_PRUNE_CLASS_DIAG");
        return raw != nullptr && raw[0] != '\0' &&
               std::strcmp(raw, "0") != 0;
    }();
    return enabled;
}

// 动态类方法取址 helper 的识别（用户方法，不是库命令）：
//   * `取类方法地址` / `JBEC_类_取类方法地址` / `_类取方法地址`
//   * `类_取内部方法地址` / `基础_类_取内部方法地址`
//   * `L_函数_构造类方法地址`（运行期生成按方法序号取槽的跳板）
//   * `调用类方法`（内部再调 取类方法地址）
// `L_函数_释放类方法地址`（释放）不读方法表，必须排除。
bool is_dynamic_class_method_helper(std::string_view name) {
    if (name.find("调用类方法") != std::string_view::npos) return true;
    if (name.find("方法地址") == std::string_view::npos) return false;
    return name.find("取") != std::string_view::npos ||
           name.find("构造") != std::string_view::npos;
}

// ECXX_SYMBOL_REBIND=0 回退旧行为（不沿 0x500 别名解析类型依赖）。
bool symbol_migration_enabled() {
    static const bool enabled = [] {
        const char* raw = std::getenv("ECXX_SYMBOL_REBIND");
        return raw == nullptr || raw[0] == '\0' ||
               std::strcmp(raw, "0") != 0;
    }();
    return enabled;
}

std::string hex_tag(std::uint32_t tag) {
    return common::format_hex_u32(tag, 8, "0x");
}

std::string method_name(const ast::Program& program,
                        const ast::Method& method) {
    return std::string(ast::string_at(program, method.name));
}

// R15-11：是否存在显式 `_启动子程序`/`启动子程序`。窗口工程没有它时
// 使用合成空启动，不能把第一个方法（常见是事件方法）当作启动根。
bool has_explicit_startup_method(const ast::Program& program) {
    for (const ast::Method& method : program.methods) {
        const std::string_view name = ast::string_at(program, method.name);
        if (name == "_启动子程序" || name == "启动子程序") return true;
    }
    return false;
}

bool is_window_synthetic_startup(const ast::Program& program,
                                 const LinkPlanOptions& options) {
    return options.mode == LinkPlanMode::Normal &&
           options.window_image != nullptr && options.startup_tag == 0 &&
           !has_explicit_startup_method(program);
}

bool is_class_assembly_tag(const ast::Program& program,
                           std::uint32_t tag) {
    for (const ast::Assembly& assembly : program.assemblies) {
        if (assembly.tag == tag &&
            (assembly.tag >> 24) == kAssemblyClassSpace) {
            return true;
        }
    }
    return false;
}

// 模块导入生成的“接收者悬空 stub 承载类”（`__ecmodN_xasm_*`）不是 ECL
// 真实类：它只是把带 receiver 的未声明方法 TAG 挂到 0x49 空间，让 codegen
// 能按类方法发射空实现。LinkPlan 的“类被用到 ⇒ 整类方法保留”规则不适用
// 于它，否则任意一个 stub 可达都会把该模块数百个无关 stub 一起保留，
// 方法数/产物无谓膨胀。
//
// R20/D-9：判定改用 `Assembly::internal_stub` 显式标志（只由
// `bind::import_modules` 合成该程序集时置位），不再按程序集名字前缀
// `__ecmod` + 子串 `_xasm_` 猜测——用户类同名时不会被误判。
// 实现放在匿名命名空间之外（link_plan.h 声明），自测可直接断言。

// C25-1：按 lib/module_lib 下标预解析的发布期裁剪索引（与 CLI 的
// ReleaseTrimTable / bind 的 ReleaseTrimLookup 同口径，命令集合由
// codegen/release_trim.h 的共享函数生成）。库元数据缺失时保守返回
// “不裁剪”（disabled=false / debug_status=-1）。
class ReleaseTrimIndex {
public:
    void build(const ast::Program& program, bool debug_build) {
        debug_build_ = debug_build;
        const std::size_t total = program.libraries.size() +
                                  program.module_libraries.size();
        disabled_sets_.reserve(total);
        debug_sets_.reserve(total);
        disabled_by_lib_.reserve(program.libraries.size());
        debug_by_lib_.reserve(program.libraries.size());
        for (const ast::StringId id : program.libraries) {
            add_library(program, id);
            disabled_by_lib_.push_back(&disabled_sets_.back());
            debug_by_lib_.push_back(&debug_sets_.back());
        }
        disabled_by_module_lib_.reserve(program.module_libraries.size());
        debug_by_module_lib_.reserve(program.module_libraries.size());
        for (const ast::StringId id : program.module_libraries) {
            add_library(program, id);
            disabled_by_module_lib_.push_back(&disabled_sets_.back());
            debug_by_module_lib_.push_back(&debug_sets_.back());
        }
    }

    // ref 指向发布版删除命令：整棵子树不求值、不参与依赖收集。
    bool disabled(const ast::Ref& ref) const noexcept {
        return contains(commands_for(ref, disabled_by_lib_,
                                     disabled_by_module_lib_),
                        ref.tag);
    }

    // `是否为调试版`：-1=不是，0=发布版常量假，1=调试版常量真。
    int debug_version_status(const ast::Ref& ref) const noexcept {
        if (ref.kind != ast::RefKind::Core && ref.kind != ast::RefKind::Lib) {
            return -1;
        }
        if (!contains(commands_for(ref, debug_by_lib_,
                                   debug_by_module_lib_),
                      ref.tag)) {
            return -1;
        }
        return debug_build_ ? 1 : 0;
    }

private:
    using CommandSets =
        std::vector<const std::vector<std::uint32_t>*>;

    void add_library(const ast::Program& program, ast::StringId id) {
        const std::string_view name = ast::string_at(program, id);
        if (!name.empty()) {
            auto loaded = libmeta::load_library(std::string(name));
            if (loaded.ok()) {
                ReleaseTrimCommandSets sets =
                    release_trim_commands(*loaded.value(), debug_build_);
                disabled_sets_.push_back(std::move(sets.disabled));
                debug_sets_.push_back(std::move(sets.debug_version));
                return;
            }
        }
        disabled_sets_.emplace_back();
        debug_sets_.emplace_back();
    }

    static bool contains(const std::vector<std::uint32_t>* commands,
                         std::uint32_t tag) noexcept {
        if (commands == nullptr || commands->empty()) return false;
        return std::binary_search(commands->begin(), commands->end(), tag);
    }

    static const std::vector<std::uint32_t>* commands_for(
        const ast::Ref& ref, const CommandSets& by_lib,
        const CommandSets& by_module_lib) noexcept {
        if (ref.kind != ast::RefKind::Core && ref.kind != ast::RefKind::Lib) {
            return nullptr;
        }
        if (ref.module_lib != ast::kNoModuleLibrary) {
            return ref.module_lib < by_module_lib.size()
                       ? by_module_lib[ref.module_lib]
                       : nullptr;
        }
        return ref.lib < by_lib.size() ? by_lib[ref.lib] : nullptr;
    }

    bool debug_build_ = false;
    // reserve 后只 push，元素地址稳定；索引保存指向元素内部向量的指针。
    std::vector<std::vector<std::uint32_t>> disabled_sets_;
    std::vector<std::vector<std::uint32_t>> debug_sets_;
    CommandSets disabled_by_lib_;
    CommandSets disabled_by_module_lib_;
    CommandSets debug_by_lib_;
    CommandSets debug_by_module_lib_;
};

// 方法/表达式里的引用收集器。只把“目标身份”交给 LinkPlan 构建器；
// 遍历本身完全复用 RecursiveVisitor。
class DependencyCollector : public ast::RecursiveVisitor {
public:
    explicit DependencyCollector(const ast::Program& program)
        : ast::RecursiveVisitor(program) {}

    // 0x19 窗口程序集成员 TAG 集合（LinkPlanBuilder::build_indexes 预建）。
    // `窗口.程序集变量` 在 bind 阶段已归一化为 Variable；这里仍对残留的
    // RefKind::Member 做防御性 keep，避免只被该形态引用的变量被裁掉。
    void set_window_assembly_members(
        const std::unordered_set<std::uint32_t>* members) {
        window_assembly_members_ = members;
    }

    void clear_dependencies() {
        method_tags_.clear();
        var_tags_.clear();
        const_tags_.clear();
        type_tags_.clear();
        dll_tags_.clear();
        libs_.clear();
        subptr_tags_.clear();
        calls_.clear();
    }

    const std::vector<std::uint32_t>& method_tags() const noexcept {
        return method_tags_;
    }
    const std::vector<std::uint32_t>& var_tags() const noexcept {
        return var_tags_;
    }
    const std::vector<std::uint32_t>& const_tags() const noexcept {
        return const_tags_;
    }
    const std::vector<std::uint32_t>& type_tags() const noexcept {
        return type_tags_;
    }
    const std::vector<std::uint32_t>& dll_tags() const noexcept {
        return dll_tags_;
    }
    const std::vector<std::uint16_t>& libs() const noexcept { return libs_; }
    // R15-8：类方法 SubPtr（&类方法）目标 TAG，用于“动态取址 ⇒ 整类”。
    const std::vector<std::uint32_t>& subptr_tags() const noexcept {
        return subptr_tags_;
    }
    // R15-8：可达方法体内的用户方法调用点（callee TAG + 实参区间）。
    // 只在 class pruning 且存在动态取址 helper 时采集。
    struct CallSite {
        std::uint32_t callee_tag = 0;
        ast::Range args;  // arena.expr_children 下标区间（不含 receiver）
    };
    const std::vector<CallSite>& calls() const noexcept { return calls_; }
    void set_collect_calls(bool value) noexcept { collect_calls_ = value; }
    // R15-8：只采集调用点（用于 BFS 前扫描内联汇编），不收集依赖。
    void set_calls_only(bool value) noexcept { calls_only_ = value; }

protected:
    void enter_stmt(ast::StmtId id, const ast::Stmt& stmt) override {
        (void)id;
        if (stmt.ref != 0) {
            if (calls_only_) {
                if (collect_calls_ && stmt.kind == ast::StmtKind::CallStmt) {
                    record_call(stmt.ref, stmt.kids);
                }
                return;
            }
            add_ref_id(stmt.ref);
            if (collect_calls_ && stmt.kind == ast::StmtKind::CallStmt) {
                record_call(stmt.ref, stmt.kids);
            }
        }
    }

    void enter_expr(ast::ExprId id, const ast::Expr& expr) override {
        (void)id;
        if (expr.ref != 0) {
            if (calls_only_) {
                if (collect_calls_ && expr.kind == ast::ExprKind::CallExpr) {
                    record_call(expr.ref, expr.kids);
                }
                return;
            }
            add_ref_id(expr.ref);
            if (collect_calls_ && expr.kind == ast::ExprKind::CallExpr) {
                record_call(expr.ref, expr.kids);
            }
        }
        // W20c1：成员访问的接收者类型码；只有落在已声明类型表里才保留。
        if (expr.kind == ast::ExprKind::Member && expr.u32a != 0) {
            type_tags_.push_back(expr.u32a);
        }
    }

private:
    void record_call(ast::RefId id, ast::Range args) {
        const ast::Ref* ref = ast::ref_at(program(), id);
        if (ref == nullptr || ref->bound == 0) return;
        if (ref->kind == ast::RefKind::Method) {
            if (ref->tag != 0) calls_.push_back({ref->tag, args});
            return;
        }
        // 置入代码（krnln 656）：模块内联汇编可能直接读 vtable。
        if (ref->kind == ast::RefKind::Core && ref->tag == kInlineAsmCommandTag) {
            calls_.push_back({kInlineAsmCommandTag, args});
        }
    }

    void add_ref_id(ast::RefId id) {
        const ast::Ref* ref = ast::ref_at(program(), id);
        if (ref == nullptr || ref->bound == 0) return;
        switch (ref->kind) {
            case ast::RefKind::Method:
                if (ref->tag != 0) method_tags_.push_back(ref->tag);
                break;
            case ast::RefKind::SubPtr:
                if (ref->tag != 0) {
                    method_tags_.push_back(ref->tag);
                    subptr_tags_.push_back(ref->tag);
                }
                break;
            case ast::RefKind::Variable:
                if (ref->tag != 0) var_tags_.push_back(ref->tag);
                break;
            case ast::RefKind::Constant:
                if (ref->tag != 0) const_tags_.push_back(ref->tag);
                break;
            case ast::RefKind::Type:
                if (ref->tag != 0) type_tags_.push_back(ref->tag);
                break;
            case ast::RefKind::Dll:
                if (ref->tag != 0) dll_tags_.push_back(ref->tag);
                break;
            case ast::RefKind::Core:
            case ast::RefKind::Lib:
            case ast::RefKind::LibConst:
            case ast::RefKind::TypeEnum:
                if (ref->lib != 0xFFFEu && ref->lib != 0xFFFDu) {
                    libs_.push_back(ref->lib);
                }
                break;
            case ast::RefKind::Module:
                // 外部模块符号：不是本地节点；由构建器计入 external。
                break;
            case ast::RefKind::Window:
                break;
            case ast::RefKind::Member:
                // 窗口程序集成员访问：与直接变量引用同语义（进程级数据槽）。
                if (ref->tag != 0 && window_assembly_members_ != nullptr &&
                    window_assembly_members_->find(ref->tag) !=
                        window_assembly_members_->end()) {
                    var_tags_.push_back(ref->tag);
                }
                break;
        }
    }

    std::vector<std::uint32_t> method_tags_;
    std::vector<std::uint32_t> var_tags_;
    std::vector<std::uint32_t> const_tags_;
    std::vector<std::uint32_t> type_tags_;
    std::vector<std::uint32_t> dll_tags_;
    std::vector<std::uint16_t> libs_;
    std::vector<std::uint32_t> subptr_tags_;
    std::vector<CallSite> calls_;
    bool collect_calls_ = false;
    bool calls_only_ = false;
    const std::unordered_set<std::uint32_t>* window_assembly_members_ =
        nullptr;
};

// C25-1：发布期裁剪感知的变量引用扫描（只收集 RefKind::Variable）。
//
// 与 DependencyCollector 分开的原因：死分支/调试实参里的**方法/常量/类型**
// 依赖仍必须保留（死分支代码照常发射，符号必须可解析），但静态局部的
// 构造/清理必须按 ECL 裁剪。这里只回答“该静态局部是否在活跃位置被引用”：
//   * state bit4 命令整棵子树不收集（codegen 整条删除，无符号引用）；
//   * `如果/如果真` 常量条件只算条件 + 活跃分支；死分支内的引用记入
//     `dead_tags()`（数据槽仍放，构造/清理跳过）。
// 口径与 method_codegen 的 scan_local_use 一致；只在该方法声明了静态局部
// 时运行，避免给无静态局部的方法增加遍历开销。
class ReleaseTrimVarScanner : public ast::RecursiveVisitor {
public:
    ReleaseTrimVarScanner(const ast::Program& program,
                          const ReleaseTrimIndex* trim)
        : ast::RecursiveVisitor(program), program_(program), trim_(trim) {}

    void scan(std::uint32_t body) {
        live_tags_.clear();
        dead_tags_.clear();
        dead_ = false;
        reset();
        visit_stmt(body);
    }

    const std::vector<std::uint32_t>& live_tags() const noexcept {
        return live_tags_;
    }
    const std::vector<std::uint32_t>& dead_tags() const noexcept {
        return dead_tags_;
    }

protected:
    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        if (trimmed(stmt.ref)) {
            skip_children();
            return;
        }
        // 死分支内部不再做常量裁剪（与 scan_local_use 同口径：外层已证明
        // 不执行，无需继续折叠）。
        if (!dead_ && (stmt.kind == ast::StmtKind::If ||
                       stmt.kind == ast::StmtKind::IfTrue)) {
            const int value = ast::constant_bool_condition(
                program_, stmt.kids, [this](ast::RefId id) {
                    return debug_status(id);
                });
            if (value >= 0) {
                const auto& exprs = program_.arena.expr_children;
                for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
                    const std::size_t index = stmt.kids.begin + i;
                    if (index < exprs.size()) visit_expr(exprs[index]);
                }
                const ast::Range& active =
                    value != 0 ? stmt.kids2 : stmt.kids3;
                const ast::Range& inactive =
                    value != 0 ? stmt.kids3 : stmt.kids2;
                visit_stmt_range(active);
                const bool saved_dead = dead_;
                dead_ = true;
                visit_stmt_range(inactive);
                dead_ = saved_dead;
                skip_children();
            }
        }
    }

    void enter_expr(ast::ExprId, const ast::Expr& expr) override {
        if (trimmed(expr.ref)) {
            skip_children();
            return;
        }
        if (expr.ref == 0) return;
        const ast::Ref* ref = ast::ref_at(program_, expr.ref);
        if (ref == nullptr || ref->kind != ast::RefKind::Variable ||
            ref->tag == 0) {
            return;
        }
        (dead_ ? dead_tags_ : live_tags_).push_back(ref->tag);
    }

private:
    bool trimmed(ast::RefId id) const {
        if (trim_ == nullptr || id == 0) return false;
        const ast::Ref* ref = ast::ref_at(program_, id);
        return ref != nullptr && trim_->disabled(*ref);
    }

    int debug_status(ast::RefId id) const {
        if (trim_ == nullptr || id == 0) return -1;
        const ast::Ref* ref = ast::ref_at(program_, id);
        return ref != nullptr ? trim_->debug_version_status(*ref) : -1;
    }

    void visit_stmt_range(const ast::Range& range) {
        const auto& stmts = program_.arena.stmt_children;
        for (std::uint32_t i = 0; i < range.count; ++i) {
            const std::size_t index = range.begin + i;
            if (index < stmts.size()) visit_stmt(stmts[index]);
        }
    }

    const ast::Program& program_;
    const ReleaseTrimIndex* trim_ = nullptr;
    bool dead_ = false;
    std::vector<std::uint32_t> live_tags_;
    std::vector<std::uint32_t> dead_tags_;
};

class LinkPlanBuilder {
public:
    LinkPlanBuilder(const ast::Program& program, LinkPlanOptions options)
        : program_(program), options_(std::move(options)) {
        plan_.mode = options_.mode;
        // R15-8：普通编译启用类方法裁剪；C24-7：Module/EPK 模式由显式
        // 开关启用（默认保持整类保留，不影响既有 EPK/LinkImage 产物）。
        const bool normal_pruning = options_.mode == LinkPlanMode::Normal &&
                                    options_.prune_class_methods;
        const bool module_pruning = options_.mode == LinkPlanMode::Module &&
                                    options_.prune_module_class_methods;
        class_pruning_ = normal_pruning || module_pruning;
        plan_.prune_class_methods = class_pruning_;
        // C24-7：公开/导出类必须整类保留（消费者按 prune 前声明的完整
        // vtable 调用）。集合已在 CLI 按声明 `.ec` 同口径算好；这里复制并
        // 剔除模块导入合成内部 stub 类（它们不是 ECL 真实公开类）。
        if (class_pruning_ && options_.exported_class_tags != nullptr) {
            exported_classes_ = *options_.exported_class_tags;
            for (const ast::Assembly& assembly : program_.assemblies) {
                if (!assembly.internal_stub) continue;
                exported_classes_.erase(assembly.tag);
            }
        }
        // R15-12：无显式 `_启动子程序` 的窗口工程使用合成启动。合成启动
        // 的 init/cleanup 片段会按 ECL 语义构造/析构全部全局/程序集容器，
        // 因此全局数据槽与其生命周期链必须作为根保留（AST 调用图里没有
        // 这些边）。
        synthetic_startup_ = is_window_synthetic_startup(program_, options_);
        // P4：roots 全部打印且数量通常在数百条（client 695），预留一次
        // 容量避免反复扩容；removals 只存前 20 条。
        plan_.roots.reserve(1024);
        plan_.removals.reserve(LinkPlan::kStoredRemovals);
        plan_.method_keep.assign(program_.methods.size(), 0);
        build_indexes();
        // C25-1：静态局部的发布期裁剪口径。库元数据按需读取（libmeta
        // 进程内缓存）；缺失时保守不裁剪。
        trim_index_.build(program_, options_.debug_build);
        collector_ = std::make_unique<DependencyCollector>(program_);
        collector_->set_window_assembly_members(&window_assembly_members_);
        if (has_class_assemblies_) {
            auto layout = build_program_data_layout(program_);
            if (layout.ok()) {
                layout_ = std::make_unique<ProgramDataLayout>(layout.take());
            } else {
                plan_.warnings.push_back(
                    "LinkPlan: 无法建立类布局，类构造/析构与虚覆盖边已跳过: " +
                    layout.status().to_string());
            }
        }
        index_object_vtable_classes();
        // R15-8：模块非公开方法名在导入时被 `__ecmod*_m_<旧TAG>` 替换，
        // 无法按名字识别 `取类方法地址`。BFS 前扫描全部方法的内联汇编，
        // 把“按 `[[obj]]+8+4*(i-1)` 读 vtable”的 helper 预先登记，保证
        // 任意扫描顺序下其调用点都能解析目标类。
        if (class_pruning_) prescan_inline_asm_helpers();
    }

    common::Result<LinkPlan> build() {
        if (program_.methods.empty()) {
            if (options_.mode == LinkPlanMode::Module ||
                is_window_synthetic_startup(program_, options_)) {
                plan_.startup_tag = 0;
                plan_.startup_index = 0;
            } else {
                return common::Status::failure(
                    "link: program has no methods to emit");
            }
        } else {
            if (auto status = select_startup(); !status.ok()) {
                return status;
            }
        }

        if (options_.mode == LinkPlanMode::Normal) {
            add_normal_roots();
            if (synthetic_startup_) add_synthetic_lifecycle_roots();
        } else {
            add_module_roots();
        }

        // 库 0（krnln）始终保留：模板/libinfos 的基础。
        keep_lib(0);

        // 方法工作列表与类型队列互相追加：类型被使用时会把整类方法加入
        // 方法列表（W34 整类保留），新方法又可能引入新的类型依赖。必须
        // 交替排空两个队列，不能先跑完方法再单独处理类型。
        //
        // R15-8：动态取址 helper 的类解析可能与调用方扫描顺序有关
        // （helper 先被当作根/先从其它路径入队），因此排空后再做
        // pending 解析/保守兜底，命中新类时重新排空直到不动点。
        bool fallback_phase = false;
        for (;;) {
            while (method_cursor_ < method_worklist_.size() ||
                   type_cursor_ < type_queue_.size()) {
                if (method_cursor_ < method_worklist_.size()) {
                    const std::size_t index =
                        method_worklist_[method_cursor_++];
                    if (index >= program_.methods.size()) continue;
                    scan_method(index);
                } else {
                    process_type_queue();
                }
            }
            if (!class_pruning_) break;
            if (process_pending_helper_calls(fallback_phase)) continue;
            if (!fallback_phase && !pending_helper_calls_.empty()) {
                fallback_phase = true;
                continue;
            }
            break;
        }

        if (class_pruning_) {
            plan_.dynamic_class_count = dynamic_classes_.size();
            plan_.dynamic_helper_sites = dynamic_helper_sites_;
        }
        if (class_prune_diag_enabled() && class_pruning_) {
            std::fprintf(
                stderr,
                "prune-class: dynamic_classes=%zu helper_sites=%zu "
                "pending_left=%zu dynamic_all=%d\n",
                dynamic_classes_.size(), dynamic_helper_sites_,
                pending_helper_calls_.size(),
                dynamic_all_ ? 1 : 0);
            for (const std::uint32_t tag : dynamic_classes_) {
                const auto found = class_by_tag_.find(tag);
                if (found == class_by_tag_.end()) continue;
                std::fprintf(stderr, "prune-class:   dynamic class \"%s\"\n",
                             std::string(ast::string_at(
                                 program_,
                                 program_.assemblies[found->second].name))
                                 .c_str());
            }
        }

        add_removals_and_counts();
        return plan_;
    }

private:
    // 只扫 `置入代码` 序列识别 vtable 读 helper（模块方法名常被隐藏名
    // 替换，名称识别不可靠）。扫描全部方法体，但只采调用点、不建依赖。
    void prescan_inline_asm_helpers() {
        collector_->set_collect_calls(true);
        collector_->set_calls_only(true);
        for (std::size_t i = 0; i < program_.methods.size(); ++i) {
            const ast::Method& method = program_.methods[i];
            if (method.body == 0) continue;
            collector_->clear_dependencies();
            collector_->reset();
            collector_->visit_stmt(method.body);
            std::vector<std::uint8_t> bytes;
            for (const DependencyCollector::CallSite& call :
                 collector_->calls()) {
                if (call.callee_tag != kInlineAsmCommandTag) continue;
                append_inline_asm(call, bytes);
            }
            if (bytes.empty() || !inline_asm_reads_vtable(bytes)) continue;
            dynamic_helper_tags_.insert(method.tag);
            // helper 自己显式持有的类（owner / 类类型参数/局部）也保守
            // 整类保留；其余目标类由其调用点解析。
            std::vector<std::uint32_t> own_classes;
            fallback_method_classes(method, own_classes);
            for (const std::uint32_t tag : own_classes) {
                mark_dynamic_class(tag);
            }
            if (class_prune_diag_enabled()) {
                std::string_view name =
                    ast::string_at(program_, method.name);
                const auto original = hidden_original_name_.find(method.tag);
                if (original != hidden_original_name_.end()) {
                    name = ast::string_at(program_, original->second);
                }
                std::fprintf(stderr,
                             "prune-class: inline-asm helper \"%s\" tag=%s\n",
                             std::string(name).c_str(),
                             hex_tag(method.tag).c_str());
            }
        }
        collector_->set_calls_only(false);
        collector_->set_collect_calls(false);
        collector_->clear_dependencies();
    }

    void build_indexes() {
        // B104/D2：0x0C 模块导入方法 TAG 集合。这些不是本工程的公开接口，
        // 即使 owner 是类程序集也不得因“类可达 ⇒ 公开方法保活”被重新入根。
        if (options_.excluded_method_tags != nullptr) {
            excluded_method_tags_.insert(
                options_.excluded_method_tags->begin(),
                options_.excluded_method_tags->end());
        }
        // R15-8：模块导入内部化方法的原始名（动态取址 helper 识别）。
        for (const auto& [tag, name] :
             program_.hidden_method_original_names) {
            if (tag != 0 && name != 0) {
                hidden_original_name_.emplace(tag, name);
            }
        }
        for (std::size_t i = 0; i < program_.methods.size(); ++i) {
            const ast::Method& method = program_.methods[i];
            methods_by_tag_[method.tag].push_back(i);
            // W34 整类保留：owner（类程序集 TAG）→ 方法下标，一次建表。
            if (method.owner != 0) {
                methods_by_owner_[method.owner].push_back(i);
            }
            if (class_pruning_) {
                std::string_view effective_name =
                    ast::string_at(program_, method.name);
                if (!is_dynamic_class_method_helper(effective_name)) {
                    const auto original = hidden_original_name_.find(
                        method.tag);
                    if (original != hidden_original_name_.end()) {
                        effective_name =
                            ast::string_at(program_, original->second);
                    }
                }
                if (is_dynamic_class_method_helper(effective_name)) {
                    dynamic_helper_tags_.insert(method.tag);
                    if (class_prune_diag_enabled()) {
                        std::fprintf(
                            stderr,
                            "prune-class: dynamic helper \"%s\" tag=%s\n",
                            std::string(effective_name).c_str(),
                            hex_tag(method.tag).c_str());
                    }
                }
            }
        }
        for (std::size_t i = 0; i < program_.types.size(); ++i) {
            type_index_by_tag_.emplace(program_.types[i].tag, i);
        }
        for (std::size_t i = 0; i < program_.assemblies.size(); ++i) {
            const ast::Assembly& assembly = program_.assemblies[i];
            if ((assembly.tag >> 24) == kAssemblyClassSpace) {
                has_class_assemblies_ = true;
                class_by_tag_.emplace(assembly.tag, i);
            }
        }
        for (std::uint32_t i = 0; i < program_.globals.count; ++i) {
            const std::uint32_t index = program_.globals.begin + i;
            if (index < program_.vars.size() && program_.vars[index].tag != 0) {
                global_tags_.insert(program_.vars[index].tag);
            }
        }
        for (std::size_t i = 0; i < program_.vars.size(); ++i) {
            var_index_by_tag_.emplace(program_.vars[i].tag, i);
        }
        // 0x19 窗口程序集成员：`窗口.程序集变量` 的进程级数据槽依赖。
        // bind 归一化后通常已是 RefKind::Variable；集合供 DependencyCollector
        // 对残留 Member 形态补 keep（P1b）。
        for (const ast::Assembly& assembly : program_.assemblies) {
            if ((assembly.tag >> 24) != 0x19u) continue;
            if (assembly.members.begin > program_.vars.size() ||
                assembly.members.count >
                    program_.vars.size() - assembly.members.begin) {
                continue;
            }
            for (std::uint32_t m = 0; m < assembly.members.count; ++m) {
                const ast::VarDecl& member =
                    program_.vars[assembly.members.begin + m];
                if (member.tag != 0) {
                    window_assembly_members_.insert(member.tag);
                }
            }
        }
        for (std::size_t i = 0; i < program_.consts.size(); ++i) {
            const_index_by_tag_.emplace(program_.consts[i].tag, i);
        }
        for (std::size_t i = 0; i < program_.dlls.size(); ++i) {
            dll_index_by_tag_.emplace(program_.dlls[i].tag, i);
        }
        // 0x500 符号名类型别名：变量/参数/成员 owner 可能用旧导入 TAG
        // （如 0x4171F458）书写，真实类型由别名目标（0x41722D06）声明。
        // 依赖收集必须先沿别名解析，否则真实类型会被当作不可达裁掉。
        if (symbol_migration_enabled()) {
            for (const auto& [alias, target] : program_.type_code_aliases) {
                if (alias != 0 && target != 0) {
                    type_alias_target_.emplace(alias, target);
                }
            }
        }
    }

    // 沿 0x500 别名链解析类型码。只在旧码不是已声明类型时调用；链深上限
    // 防止畸形别名环。返回 0 表示无法解析。
    std::uint32_t resolve_type_alias(std::uint32_t code) const {
        std::uint32_t current = code;
        for (int depth = 0; depth < 16 && current != 0; ++depth) {
            const auto found = type_alias_target_.find(current);
            if (found == type_alias_target_.end()) return 0;
            current = found->second;
            if (current == 0 || current == code) return 0;
            if (type_index_by_tag_.find(current) != type_index_by_tag_.end() ||
                class_by_tag_.find(current) != class_by_tag_.end()) {
                return current;
            }
        }
        return 0;
    }

    common::Status select_startup() {
        std::size_t index = 0;
        if (options_.startup_tag != 0) {
            const auto found = methods_by_tag_.find(options_.startup_tag);
            if (found == methods_by_tag_.end() || found->second.empty()) {
                return common::Status::failure(
                    "link: startup method tag not found");
            }
            index = found->second.front();
        } else if (is_window_synthetic_startup(program_, options_)) {
            // R15-11：窗口工程无显式启动方法 → 合成空启动 + 模态
            // LoadWin 包装；不把任意用户方法当作启动根（其闭包仍可由
            // 窗口事件根保留）。
            plan_.startup_index = 0;
            plan_.startup_tag = 0;
            plan_.roots.push_back("合成 _启动子程序（无显式启动方法）");
            return common::Status{};
        } else {
            auto selected = find_startup_method(program_);
            if (!selected.ok()) return selected.status();
            index = selected.value();
        }
        if (index >= program_.methods.size()) {
            return common::Status::failure(
                "link: startup method index out of range");
        }
        plan_.startup_index = static_cast<std::uint32_t>(index);
        plan_.startup_tag = program_.methods[index].tag;
        keep_method_index(index);
        plan_.roots.push_back(
            "启动方法 " + method_name(program_, program_.methods[index]) +
            " (tag=" + hex_tag(plan_.startup_tag) + ")");
        return common::Status{};
    }

    void add_normal_roots() {
        if (options_.window_image != nullptr) {
            for (const std::uint32_t tag :
                 options_.window_image->event_method_tags) {
                keep_method_tag(tag);
                plan_.roots.push_back("窗口事件方法 (tag=" + hex_tag(tag) +
                                      ")");
            }
        }
        for (const std::uint32_t tag : options_.explicit_exports) {
            keep_method_tag(tag);
            plan_.roots.push_back("显式导出方法 (tag=" + hex_tag(tag) + ")");
        }
        // D1（2026-12-01）：ECL 普通 exe/DLL 不把 `attr&8` 的公开普通子程序
        // 当作链接根。未被可达代码引用的公开子程序被裁掉（证据：
        // docs/reference/dce-exploration.md §1.2 b_dead_pub / w_dead_pub /
        // mk_m1：ECL `.text` 与无该方法基线逐字节相同）。
        // 需要保留的公开方法一律由调用方经 `explicit_exports` 提供：
        // DLL 导出表（静态/动态/独立）、模块启动方法、EPK 派发补根、
        // 调试版 `_临时子程序`。
        //
        // D2（2026-12-01）：0x49 类程序集公开方法也不再无条件入根。ECL 对
        // 完全不可达的类整类裁（含公开方法/类型/vtable，f_dead_class），对
        // 可达类保留其公开方法、裁未调用私有方法（j1/j2/j3）。类的公开
        // 方法由 `process_type_queue()` 在类被 `keep_types` 命中时补保
        // （`keep_public_class_methods`）；动态取址/EPK 导出类仍整类保留。
    }

    // R15-12：合成启动的全局容器根。ECL 在进程启动时按声明顺序构造全部
    // 全局/程序集容器、进程退出前析构。这里保留每个全局/程序集成员的数据
    // 槽；keep_data_var 会同时把其类型（含数组元素类型）的生命周期链
    // （类 `_初始化`/`_销毁`、继承层）加入 keep，与 codegen 片段一致。
    void add_synthetic_lifecycle_roots() {
        const auto keep_var = [this](const ast::VarDecl& decl) {
            if (decl.tag == 0) return;
            keep_data_var(decl.tag);
        };
        // B104/T6：模块侧全局不因“声明存在”就无条件进入生命周期根。
        // ECL test3/C4 的 var 记录只有 16B，不初始化导入模块的 48 个全局。
        // 被可达方法/导出/事件引用的模块全局仍会在 scan_method 中经
        // keep_data_var 保留（含类型生命周期链），因此引用语义不变。
        const bool prune_imported_globals =
            options_.imported_global_tags != nullptr &&
            !options_.imported_global_tags->empty();
        const auto is_imported_global = [this](std::uint32_t tag) {
            return options_.imported_global_tags != nullptr &&
                   options_.imported_global_tags->find(tag) !=
                       options_.imported_global_tags->end();
        };
        std::size_t module_globals_skipped = 0;
        if (program_.globals.begin + program_.globals.count <=
            program_.vars.size()) {
            for (std::uint32_t i = 0; i < program_.globals.count; ++i) {
                const ast::VarDecl& decl =
                    program_.vars[program_.globals.begin + i];
                if (prune_imported_globals && decl.tag != 0 &&
                    is_imported_global(decl.tag)) {
                    ++module_globals_skipped;
                    continue;
                }
                keep_var(decl);
            }
        }
        for (const ast::Assembly& assembly : program_.assemblies) {
            if (assembly.members.begin + assembly.members.count >
                program_.vars.size()) {
                continue;
            }
            for (std::uint32_t i = 0; i < assembly.members.count; ++i) {
                keep_var(program_.vars[assembly.members.begin + i]);
            }
        }
        plan_.roots.push_back("合成启动全局容器构造/析构");
        if (module_globals_skipped != 0) {
            plan_.roots.push_back(
                "合成启动按可达性保留模块全局（不无条件保根 " +
                std::to_string(module_globals_skipped) + " 个）");
        }
    }

    void add_module_roots() {
        if (!program_.methods.empty()) {
            plan_.roots.push_back(
                "模块入口 " +
                method_name(program_, program_.methods[plan_.startup_index]) +
                " (tag=" + hex_tag(plan_.startup_tag) + ")");
        }
        // EPK 模块窗口：嵌入 form 的事件方法不是模块公开接口，但运行期由
        // krnln 按 form 直接调用，必须与 ProgramObject 的可达根一致保留。
        if (options_.window_image != nullptr) {
            for (const std::uint32_t tag :
                 options_.window_image->event_method_tags) {
                keep_method_tag(tag);
                plan_.roots.push_back("窗口事件方法 (tag=" + hex_tag(tag) +
                                      ")");
            }
        }
        // C19-3：直接引入模块的启动方法（0x0C 顺序）由 EPK/LinkImage 启动桩
        // 调用，不是本工程公开接口/可达代码；与 Normal 模式一样作为显式根，
        // 否则会被模块模式的可达性裁剪掉，启动桩无从调用。
        for (const std::uint32_t tag : options_.explicit_exports) {
            keep_method_tag(tag);
            plan_.roots.push_back("显式导出方法 (tag=" + hex_tag(tag) + ")");
        }
        std::unordered_set<std::uint32_t> excluded_tags;
        if (options_.excluded_method_tags != nullptr) {
            excluded_tags.insert(options_.excluded_method_tags->begin(),
                                 options_.excluded_method_tags->end());
        }
        const auto excluded = [&excluded_tags](std::uint32_t tag) {
            return excluded_tags.find(tag) != excluded_tags.end();
        };
        for (std::size_t i = 0; i < program_.methods.size(); ++i) {
            const ast::Method& method = program_.methods[i];
            if (!model::method_is_public(method.attr)) continue;
            if (excluded(method.tag)) {
                // 0x0C 模块导入的公开声明桩/克隆方法不属于本工程接口。
                continue;
            }
            if (is_class_assembly_tag(program_, method.owner)) {
                // EPK 不导出类方法；只能被内部可达代码保留。
                continue;
            }
            keep_method_index(i);
            plan_.roots.push_back(
                "公开方法 " + method_name(program_, method) + " (tag=" +
                hex_tag(method.tag) + ")");
        }
        for (const ast::TypeDecl& decl : program_.types) {
            if (!model::type_is_public(decl.flag)) continue;
            add_type_dep(decl.tag);
            plan_.roots.push_back(
                "公开类型 " + std::string(ast::string_at(program_, decl.name)) +
                " (tag=" + hex_tag(decl.tag) + ")");
        }
        for (const ast::ConstDecl& decl : program_.consts) {
            if (!model::constant_is_public(decl.flags)) continue;
            keep_const(decl.tag);
            plan_.roots.push_back(
                "公开常量 " +
                std::string(ast::string_at(program_, decl.name)) + " (tag=" +
                hex_tag(decl.tag) + ")");
        }
        for (const ast::DllDecl& decl : program_.dlls) {
            if (!model::dll_is_public(decl.flag)) continue;
            keep_dll(decl.tag);
            plan_.roots.push_back(
                "公开 DLL 命令 " +
                std::string(ast::string_at(program_, decl.name)) + " (tag=" +
                hex_tag(decl.tag) + ")");
        }
        // EPK/易模块不导出全局变量（ECL 产物 var 段为 0B），因此公开全局
        // 不是根；只有被可达代码引用的全局才进入数据区。
        // R11：EPK 不导出类；公开类静默丢弃是 ECL 行为，ecxx 必须诊断。
        for (const ast::Assembly& assembly : program_.assemblies) {
            if (!model::is_class_assembly(assembly.tag)) continue;
            if (!model::class_attr_is_public(assembly.attr)) continue;
            plan_.warnings.push_back(
                "EPK: 公开类 " +
                std::string(ast::string_at(program_, assembly.name)) +
                " 不导出（公开类不是根）");
        }
    }

    void keep_method_tag(std::uint32_t tag) {
        const auto found = methods_by_tag_.find(tag);
        if (found == methods_by_tag_.end() || found->second.empty()) {
            if (unresolved_method_tags_.insert(tag).second) {
                ++plan_.external_method_refs;
            }
            return;
        }
        for (const std::size_t index : found->second) {
            keep_method_index(index);
        }
    }

    void keep_method_index(std::size_t index) {
        if (index >= plan_.method_keep.size()) return;
        if (plan_.method_keep[index] != 0) return;
        plan_.method_keep[index] = 1;
        plan_.keep_methods.insert(program_.methods[index].tag);
        method_worklist_.push_back(index);
    }

    void keep_data_var(std::uint32_t tag) {
        if (tag == 0) return;
        if (global_tags_.find(tag) != global_tags_.end()) {
            plan_.keep_globals.insert(tag);
        }
        if (!plan_.keep_data_vars.insert(tag).second) return;
        const auto found = var_index_by_tag_.find(tag);
        if (found != var_index_by_tag_.end()) {
            const std::uint32_t type = program_.vars[found->second].type;
            add_type_dep(type);
            // R15-8：全局/程序集/静态局部类变量即使没有整类保留，也必须
            // 保留其（及派生类的）构造/析构链——运行期容器初始化会调用。
            if (layout_ != nullptr) collect_lifecycle_type(type);
        }
    }

    void keep_const(std::uint32_t tag) {
        if (tag == 0) return;
        plan_.keep_consts.insert(tag);
    }

    void keep_dll(std::uint32_t tag) {
        if (tag == 0) return;
        plan_.keep_dlls.insert(tag);
        const auto found = dll_index_by_tag_.find(tag);
        if (found == dll_index_by_tag_.end()) return;
        const ast::DllDecl& decl = program_.dlls[found->second];
        add_type_dep(decl.ret_type);
        if (decl.params.begin + decl.params.count > program_.vars.size()) {
            return;
        }
        for (std::uint32_t i = 0; i < decl.params.count; ++i) {
            add_type_dep(program_.vars[decl.params.begin + i].type);
        }
    }

    void keep_lib(std::uint16_t lib) {
        if (lib == 0xFFFEu || lib == 0xFFFDu) return;
        if (lib != 0 && lib >= program_.libraries.size()) return;
        plan_.keep_libs.insert(lib);
    }

    void add_type_dep(std::uint32_t tag) {
        // 数组声明用 type_code | 0x20000000 表示元素类型；依赖按元素类型
        // 展开（与 collect_lifecycle_type 一致）。
        tag &= ~0x20000000u;
        if (tag == 0) return;
        const bool known = type_index_by_tag_.find(tag) !=
                               type_index_by_tag_.end() ||
                           class_by_tag_.find(tag) != class_by_tag_.end();
        if (!known) {
            // 旧导入 TAG：沿 Program::type_code_aliases 解析到真实类型，
            // 保证别名目标的声明/布局进入可达集。不解析会在 prune 阶段把
            // 真实类型删掉，随后 register_type_code_aliases 失败。
            tag = resolve_type_alias(tag);
            if (tag == 0) return;
        }
        if (!queued_types_.insert(tag).second) return;
        type_queue_.push_back(tag);
    }

    // B104/vtable：类 vtable 可能被外部 COM 消费者读取的“暴露类”。
    //
    // ECL 类可把自身 `+0` 方法表指针（vtable+8）写进一个 `对象` 变量的
    // COM 接口槽，伪造 IUnknown；krnln `对象.清除` 随后按 COM ABI
    // `call [iface[0]+8]` 调 Release 等槽（zyHashTable.哈希表类zy、
    // tmp/vt-release-repro 同形）。这些槽方法（QueryInterface/AddRef/
    // Release 常为私有）不在本工程调用图里，D2 的可达性裁剪会把它们
    // 换成共享空桩，导致 Release 不执行、hHash 与 12B interface 泄漏。
    //
    // 因此判据取“伪造 IUnknown”的完整签名，而不是只要 `对象` 成员：
    //   1) 类持有 `对象`（COM 对象）成员；且
    //   2) vtable 前三个用户槽（`vtable+8` 起的 +0/+4/+8）按声明序为
    //      QueryInterface / AddRef / Release。
    // 只判 `对象` 成员会误伤 zyJsonValue 等大量持有对象字段的普通模块类
    // （接单样本 A/B：+2.4MB、方法 5752→9323）；加上 IUnknown 槽名后只命中
    // 真正伪造接口的类，整类方法保留（含私有 vtable 槽）。普通类仍按 D2
    // 裁剪，保持与 ECL f_dead_class/j1-j3 一致。
    bool slot_name_is(ast::StringId name, const char* expected) const {
        const std::string_view actual = ast::string_at(program_, name);
        const std::size_t size = std::strlen(expected);
        if (actual.size() != size) return false;
        for (std::size_t i = 0; i < size; ++i) {
            const char lower = actual[i] >= 'A' && actual[i] <= 'Z'
                                   ? static_cast<char>(actual[i] - 'A' + 'a')
                                   : actual[i];
            if (lower != expected[i]) return false;
        }
        return true;
    }
    void index_object_vtable_classes() {
        // A/B：`ECXX_OBJECT_VTABLE_KEEP=0` 回退 D2 裁剪（复现空桩泄漏）。
        {
            const char* raw = std::getenv("ECXX_OBJECT_VTABLE_KEEP");
            if (raw != nullptr && std::strcmp(raw, "0") == 0) return;
        }
        if (layout_ == nullptr) return;
        for (const ClassLayout& cls : layout_->classes) {
            bool has_object_field = false;
            for (const StructField& field : cls.fields) {
                if (field.type == ValueType::Object) {
                    has_object_field = true;
                    break;
                }
            }
            if (!has_object_field || cls.vtable_methods.size() < 3) continue;
            if (!slot_name_is(cls.vtable_methods[0].name, "queryinterface")) {
                continue;
            }
            if (!slot_name_is(cls.vtable_methods[1].name, "addref")) continue;
            if (!slot_name_is(cls.vtable_methods[2].name, "release")) continue;
            object_vtable_classes_.insert(cls.type_code);
        }
    }

    // W34 用户规则（2026-11-09）整类保留；R15-8（2026-11-15）改为**仅
    // 动态方法取址的类**适用：类被用到且存在 `取类方法地址`/`调用类方法`/
    // 类方法 SubPtr 等动态取址用途时，该类里的**全部方法**都要保留（继承
    // 链祖先同样保留，派生类由 mark_dynamic_class 一并展开）。无动态取址
    // 时只保留调用图/覆盖链/生命周期可达的方法。
    //
    // 每个类只展开一次（class_methods_visited_）；方法→owner 索引在
    // build_indexes 中一次建立，整体 O(方法数 + 类数)。
    void keep_class_methods(std::uint32_t class_tag) {
        if (class_tag == 0) return;
        if (!class_methods_visited_.insert(class_tag).second) return;
        const auto methods = methods_by_owner_.find(class_tag);
        if (methods != methods_by_owner_.end()) {
            for (const std::size_t index : methods->second) {
                keep_method_index(index);
            }
        }
        const auto klass = class_by_tag_.find(class_tag);
        if (klass == class_by_tag_.end()) return;
        const ast::Assembly& assembly = program_.assemblies[klass->second];
        if (assembly.base != 0 && assembly.base != 0xFFFFFFFFu) {
            keep_class_methods(assembly.base);
        }
    }

    // D2（2026-12-01）：类被使用（类型/实例引用 ⇒ keep_types 命中）时，
    // ECL 保留其**公开**方法（即使未被调用），裁掉未调用的私有方法；
    // 完全不可达的类整类裁（docs/reference/dce-exploration.md §1.2
    // f_dead_class / j1 / j2 / j3）。这里只补本类自身的 attr&8 方法：
    // 基类由 process_type_queue 对 `assembly.base` 的 add_type_dep 继续
    // 入队后同样处理；被 keep 方法在 scan_method 中经
    // collect_virtual_overrides 补齐派生覆盖链（保持 vtable 槽序）。
    // 动态取址/EPK 导出类走 keep_class_methods 整类保留，不经过这里。
    void keep_public_class_methods(std::uint32_t class_tag) {
        if (class_tag == 0) return;
        // 0x0C 模块导入合成的内部 stub 类不是真实公开类。
        if (is_internal_stub_class(program_, class_tag)) return;
        if (!public_class_methods_visited_.insert(class_tag).second) return;
        const auto methods = methods_by_owner_.find(class_tag);
        if (methods == methods_by_owner_.end()) return;
        for (const std::size_t index : methods->second) {
            const ast::Method& method = program_.methods[index];
            if (!model::method_is_public(method.attr)) continue;
            // 模块导入方法保留原 TAG 解析，不能被当作类公开接口入根。
            if (excluded_method_tags_.find(method.tag) !=
                excluded_method_tags_.end()) {
                continue;
            }
            keep_method_index(index);
        }
    }

    void process_type_queue() {
        while (type_cursor_ < type_queue_.size()) {
            const std::uint32_t tag = type_queue_[type_cursor_++];
            const auto structure = type_index_by_tag_.find(tag);
            if (structure != type_index_by_tag_.end()) {
                plan_.keep_types.insert(tag);
                const ast::TypeDecl& decl = program_.types[structure->second];
                if (decl.members.begin + decl.members.count >
                    program_.vars.size()) {
                    continue;
                }
                for (std::uint32_t i = 0; i < decl.members.count; ++i) {
                    add_type_dep(program_.vars[decl.members.begin + i].type);
                }
                continue;
            }
            const auto klass = class_by_tag_.find(tag);
            if (klass == class_by_tag_.end()) continue;
            plan_.keep_types.insert(tag);
            // R15-8：仅当该类有动态方法取址用途（或兜底 dynamic_all_）
            // 时整类保留（含继承链祖先）；C24-7：Module 模式另对声明 `.ec`
            // 公开类整类保留（消费者按完整 vtable 调用）。否则只保留调用
            // 图/覆盖链/生命周期可达的方法；D2 再补该类的公开方法。
            const bool exported_class =
                !exported_classes_.empty() &&
                exported_classes_.find(tag) != exported_classes_.end();
            // B104/vtable：持有 `对象` 存储的类可能把自身 vtable 写进 COM
            // 接口（zyHashTable 同形），私有 vtable 槽（QueryInterface/
            // AddRef/Release）必须保留真实实现，否则被裁成共享空桩后
            // Release 不执行、COM 句柄/interface 泄漏。
            const bool object_vtable_class =
                object_vtable_classes_.find(tag) !=
                object_vtable_classes_.end();
            if (!class_pruning_ || dynamic_all_ || exported_class ||
                object_vtable_class ||
                dynamic_classes_.find(tag) != dynamic_classes_.end()) {
                if (object_vtable_class && !exported_class &&
                    dynamic_classes_.find(tag) == dynamic_classes_.end()) {
                    plan_.roots.push_back(
                        "类伪造 IUnknown（对象成员 + vtable 前三槽），"
                        "整类保留 (tag=" + hex_tag(tag) + ")");
                }
                keep_class_methods(tag);
            } else {
                keep_public_class_methods(tag);
            }
            const ast::Assembly& assembly = program_.assemblies[klass->second];
            if (assembly.base != 0 && assembly.base != 0xFFFFFFFFu) {
                add_type_dep(assembly.base);
            }
            if (assembly.members.begin + assembly.members.count >
                program_.vars.size()) {
                continue;
            }
            for (std::uint32_t i = 0; i < assembly.members.count; ++i) {
                add_type_dep(program_.vars[assembly.members.begin + i].type);
            }
        }
    }

    // 发布版 `_临时子程序` 方法体不编译（codegen 发射 7 字节空桩）。其
    // 方法体引用不能贡献任何依赖——尤其静态局部不应放进 keep/数据区
    // （method_codegen.cpp 的同名判定）。
    bool is_release_temporary_method(const ast::Method& method) const {
        return !options_.debug_build &&
               ast::string_at(program_, method.name) ==
                   kTemporarySubprogramName;
    }

    void scan_method(std::size_t index) {
        const ast::Method& method = program_.methods[index];
        add_type_dep(method.ret_type);
        // C25-1：本方法的静态局部 TAG 集合。这些变量的引用面由
        // ReleaseTrimVarScanner 按发布期裁剪口径重建，不再直接采用
        // DependencyCollector 的全量 var_tags（它把调试实参/死分支也算
        // 引用）。
        std::unordered_set<std::uint32_t> static_local_tags;
        const auto scan_vars = [this, &static_local_tags](ast::Range range,
                                                          bool locals) {
            if (range.begin + range.count > program_.vars.size()) return;
            for (std::uint32_t i = 0; i < range.count; ++i) {
                const ast::VarDecl& decl = program_.vars[range.begin + i];
                add_type_dep(decl.type);
                // C24-6（R24-R1 A2-2）：静态局部只在引用集合命中时
                // keep_data_var（下方）。未被引用/仅在发布期删除命令或
                // 死分支引用的静态局部不放数据槽，启动构造/退出清理
                // 一起消失（ECL 同形）。
                if (locals && (decl.flags & 1u) != 0 && decl.tag != 0) {
                    static_local_tags.insert(decl.tag);
                }
            }
        };
        scan_vars(method.params, false);
        scan_vars(method.locals, true);
        if (is_class_assembly_tag(program_, method.owner) &&
            !is_internal_stub_class(program_, method.owner)) {
            add_type_dep(method.owner);
        }

        if (layout_ != nullptr) {
            collect_class_deps(method);
            collect_virtual_overrides(method);
        }

        const bool release_temporary = is_release_temporary_method(method);
        collector_->clear_dependencies();
        // 发布版 `_临时子程序` 方法体不编译，但其**非变量**依赖仍要收集：
        // codegen 会把调用点替换成空桩，可其它方法/常量/类型/DLL 声明可能
        // 只经由该 body 被引用（例如 j2p 的 DLL 声明），裁掉会导致后续
        // 惰性解析的方法体找不到 DLL 命令。变量引用（尤其静态局部）由
        // 下方 `release_temporary` 分支排除，不进入 keep_data_var。
        collector_->set_collect_calls(class_pruning_);
        collector_->reset();
        collector_->visit_stmt(method.body);
        for (const std::uint32_t tag : collector_->method_tags()) {
            keep_method_tag(tag);
        }
        if (class_pruning_) process_dynamic_uses(index, method);

        // C25-1：静态局部按发布期裁剪感知的引用面保留。
        std::unordered_set<std::uint32_t> dead_static_tags;
        if (!release_temporary && !static_local_tags.empty()) {
            ReleaseTrimVarScanner scanner(program_, &trim_index_);
            scanner.scan(method.body);
            std::unordered_set<std::uint32_t> live;
            for (const std::uint32_t tag : scanner.live_tags()) {
                if (static_local_tags.find(tag) == static_local_tags.end()) {
                    continue;
                }
                if (live.insert(tag).second) keep_data_var(tag);
            }
            for (const std::uint32_t tag : scanner.dead_tags()) {
                if (static_local_tags.find(tag) == static_local_tags.end() ||
                    live.find(tag) != live.end()) {
                    continue;
                }
                // 死分支引用的静态局部：数据槽照放（死分支代码会引用
                // 符号），但启动构造/退出清理跳过。
                if (dead_static_tags.insert(tag).second) {
                    keep_data_var(tag);
                    plan_.suppress_lifecycle_data_vars.insert(tag);
                }
            }
        }
        if (!release_temporary) {
            for (const std::uint32_t tag : collector_->var_tags()) {
                // 静态局部已由上面的裁剪扫描处理；其余（全局/程序集成员/
                // 普通局部）保持既有全量语义。
                if (static_local_tags.find(tag) != static_local_tags.end()) {
                    continue;
                }
                keep_data_var(tag);
            }
        }
        for (const std::uint32_t tag : collector_->const_tags()) {
            keep_const(tag);
        }
        for (const std::uint32_t tag : collector_->type_tags()) {
            add_type_dep(tag);
        }
        for (const std::uint32_t tag : collector_->dll_tags()) {
            keep_dll(tag);
        }
        for (const std::uint16_t lib : collector_->libs()) {
            keep_lib(lib);
        }
    }

    // 与 W20d 同语义：可达方法里声明了类局部变量时，把该类及所有派生类
    // 的构造/析构链加入图（codegen 在序言/尾声自动调用）。
    //
    // W20c2c：局部变量的类型还可能是“携带生命周期方法”的容器——
    //   * 类元素数组的元素类型（数组标志 0x20000000 剥离后即元素类型）；
    //   * 结构内嵌的结构/类字段、结构内的类元素数组；
    //   * 类字段的类类型、类/结构成员数组的元素类型。
    // codegen 会为这些对象递归发出 `_初始化`/`_销毁` 调用，因此必须递归
    // 收集类型依赖；只扫“非数组类局部变量”会把这些方法裁掉。
    void collect_class_deps(const ast::Method& method) {
        // W34：返回类型与参数类型同样携带类/结构生命周期，不能只扫局部：
        //   * 结构返回值的临时块在调用方按字段递归构造/析构（含类元素数组、
        //     嵌套结构/类字段），返回类型被裁剪会导致返回路径缺方法；
        //   * 结构/类参数（含参考、数组）的字段与元素语义同局部变量。
        // collect_lifecycle_type 内部剥离 0x20000000 数组位并按元素类型展开。
        collect_lifecycle_type(method.ret_type);
        const auto scan_vars = [this](ast::Range range) {
            if (range.begin + range.count > program_.vars.size()) return;
            for (std::uint32_t i = 0; i < range.count; ++i) {
                collect_lifecycle_type(program_.vars[range.begin + i].type);
            }
        };
        scan_vars(method.params);
        scan_vars(method.locals);
    }

    // 递归收集 type_code（或其数组元素类型）下所有需要生命周期方法的类，
    // 把类自身与派生树的整条继承链加入 kept；类/结构的字段与成员数组
    // 元素继续递归。lifecycle_types_visited_ 保证每个类型只展开一次。
    void collect_lifecycle_type(std::uint32_t type_code) {
        type_code &= ~0x20000000u;  // 数组标志：按元素类型展开
        if (type_code == 0) return;
        if (!lifecycle_types_visited_.insert(type_code).second) return;
        const ClassLayout* cls = layout_->find_class(type_code);
        if (cls != nullptr) {
            for (const ClassLayout& candidate : layout_->classes) {
                if (!candidate.derived_from(cls->type_code)) continue;
                for (const std::uint32_t ancestor : candidate.chain) {
                    const ClassLayout* layer =
                        layout_->find_class(ancestor);
                    if (layer == nullptr) continue;
                    if (layer->ctor_tag != 0) {
                        keep_method_tag(layer->ctor_tag);
                    }
                    if (layer->dtor_tag != 0) {
                        keep_method_tag(layer->dtor_tag);
                    }
                }
                collect_lifecycle_fields(candidate.fields);
            }
            return;
        }
        if (const StructLayout* structure = layout_->find_struct(type_code);
            structure != nullptr) {
            collect_lifecycle_fields(structure->fields);
        }
    }

    // 容器字段：类字段/嵌套结构字段/成员数组（元素可能是结构或类）都会
    // 触发递归构造/析构。标量类型的 type_code 在 collect_lifecycle_type
    // 内查不到布局，自然跳过。
    void collect_lifecycle_fields(const std::vector<StructField>& fields) {
        for (const StructField& field : fields) {
            if (field.is_class || field.is_struct || field.is_array) {
                collect_lifecycle_type(field.type_code);
            }
        }
    }

    // 与 W20d 同语义：类方法的 most-derived 覆盖必须进入图。
    void collect_virtual_overrides(const ast::Method& method) {
        const std::string_view name = ast::string_at(program_, method.name);
        if (name == "_初始化" || name == "_销毁") return;
        const ClassLayout* owner = layout_->find_class(method.owner);
        if (owner == nullptr) return;
        for (const ClassLayout& candidate : layout_->classes) {
            if (!candidate.derived_from(owner->type_code)) continue;
            const auto effective = candidate.virtual_methods.find(method.name);
            if (effective == candidate.virtual_methods.end()) continue;
            keep_method_tag(effective->second);
        }
    }

    // ---------- R15-8：动态类方法取址 ⇒ 整类保留 ----------

    bool is_class_tag(std::uint32_t tag) const {
        return class_by_tag_.find(tag) != class_by_tag_.end();
    }

    // 把 type_code（可能是数组/别名）解析为已声明类 TAG；非类返回 0。
    std::uint32_t class_code_of(std::uint32_t type_code) const {
        type_code &= ~0x20000000u;
        if (type_code == 0) return 0;
        if (is_class_tag(type_code)) return type_code;
        const std::uint32_t alias = resolve_type_alias(type_code);
        return alias != 0 && is_class_tag(alias) ? alias : 0;
    }

    void add_class_code(std::uint32_t type_code,
                        std::vector<std::uint32_t>& out) const {
        const std::uint32_t tag = class_code_of(type_code);
        if (tag == 0) return;
        if (is_internal_stub_class(program_, tag)) return;
        if (std::find(out.begin(), out.end(), tag) == out.end()) {
            out.push_back(tag);
        }
    }

    // 类被动态取址：该类及其继承链祖先、派生类全部整类保留。
    // 派生类也保留的原因：静态类型为基类的变量可能持有派生对象，
    // `取类方法地址` 的运行期下标可能落在派生类追加槽上。
    bool mark_dynamic_class(std::uint32_t tag) {
        tag = class_code_of(tag);
        if (tag == 0) return false;
        std::vector<std::uint32_t> family;
        family.push_back(tag);
        if (layout_ != nullptr) {
            const ClassLayout* cls = layout_->find_class(tag);
            if (cls != nullptr) {
                for (const std::uint32_t ancestor : cls->chain) {
                    family.push_back(ancestor);
                }
            }
            for (const ClassLayout& candidate : layout_->classes) {
                if (candidate.derived_from(tag)) {
                    family.push_back(candidate.type_code);
                }
            }
        }
        bool changed = false;
        for (const std::uint32_t item : family) {
            if (!is_class_tag(item)) continue;
            if (class_by_tag_.find(item) == class_by_tag_.end()) continue;
            if (is_internal_stub_class(program_, item)) continue;
            if (!dynamic_classes_.insert(item).second) continue;
            keep_class_methods(item);
            changed = true;
        }
        if (changed && class_prune_diag_enabled()) {
            const auto found = class_by_tag_.find(tag);
            std::fprintf(stderr, "prune-class: mark dynamic \"%s\"\n",
                         found == class_by_tag_.end()
                             ? hex_tag(tag).c_str()
                             : std::string(ast::string_at(
                                   program_,
                                   program_.assemblies[found->second].name))
                                   .c_str());
        }
        return changed;
    }

    // 无法定位具体类：回退到“所有被用到（keep_types）的类整类保留”。
    bool set_dynamic_all() {
        if (dynamic_all_) return false;
        dynamic_all_ = true;
        if (class_prune_diag_enabled()) {
            std::fprintf(stderr,
                         "prune-class: unresolved dynamic use => keep all "
                         "used classes whole\n");
        }
        for (const std::uint32_t tag : plan_.keep_types) {
            if (class_by_tag_.find(tag) == class_by_tag_.end()) continue;
            if (is_internal_stub_class(program_, tag)) continue;
            keep_class_methods(tag);
        }
        return true;
    }

    static bool is_self_pointer_helper(std::string_view name) {
        return name == "get_this" || name == "取指针" || name == "取自身" ||
               name == "取对象" || name == "取对象指针" ||
               name == "取变量地址" || name == "取变量数据地址";
    }

    // 只做当前表达式一层：类变量直接实参 / 返回类的方法调用。
    void resolve_expr_direct(ast::ExprId id, const ast::Method& method,
                             std::vector<std::uint32_t>& out) const {
        const ast::Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr) return;
        if (expr->kind == ast::ExprKind::RefExpr ||
            expr->kind == ast::ExprKind::Member) {
            const ast::Ref* ref = ast::ref_at(program_, expr->ref);
            if (ref != nullptr &&
                (ref->kind == ast::RefKind::Variable ||
                 ref->kind == ast::RefKind::Member)) {
                const auto found = var_index_by_tag_.find(ref->tag);
                if (found != var_index_by_tag_.end()) {
                    add_class_code(program_.vars[found->second].type, out);
                }
            }
            return;
        }
        if (expr->kind != ast::ExprKind::CallExpr) return;
        const ast::Ref* ref = ast::ref_at(program_, expr->ref);
        if (ref == nullptr || ref->kind != ast::RefKind::Method) return;
        const auto found = methods_by_tag_.find(ref->tag);
        if (found == methods_by_tag_.end() || found->second.empty()) return;
        const ast::Method& callee = program_.methods[found->second.front()];
        add_class_code(callee.ret_type, out);
        if (is_class_tag(method.owner) &&
            is_self_pointer_helper(ast::string_at(program_, callee.name))) {
            add_class_code(method.owner, out);
        }
    }

    // 递归解析实参里的类类型（取地址/取指针等包装会透传类变量）。
    void resolve_expr_classes(ast::ExprId id, const ast::Method& method,
                              std::vector<std::uint32_t>& out,
                              int depth = 0) const {
        if (id == 0 || depth > 10) return;
        resolve_expr_direct(id, method, out);
        const ast::Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr) return;
        resolve_expr_classes(expr->expr_a, method, out, depth + 1);
        resolve_expr_classes(expr->expr_b, method, out, depth + 1);
        if (expr->kids.begin + expr->kids.count >
            program_.arena.expr_children.size()) {
            return;
        }
        for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
            resolve_expr_classes(program_.arena.expr_children[expr->kids.begin + i],
                                 method, out, depth + 1);
        }
    }

    // 结构/类字段递归收集类类型（成员数组按元素类型展开）。
    void collect_type_classes(std::uint32_t type_code,
                              std::vector<std::uint32_t>& out,
                              int depth = 0) const {
        if (depth > 8) return;
        type_code &= ~0x20000000u;
        if (type_code == 0) return;
        if (is_class_tag(type_code)) {
            add_class_code(type_code, out);
            return;
        }
        const std::uint32_t alias = resolve_type_alias(type_code);
        if (alias != 0) {
            add_class_code(alias, out);
            return;
        }
        if (layout_ == nullptr) return;
        const StructLayout* structure = layout_->find_struct(type_code);
        if (structure == nullptr) return;
        for (const StructField& field : structure->fields) {
            if (field.is_class || field.is_struct || field.is_array) {
                collect_type_classes(field.type_code, out, depth + 1);
            }
        }
    }

    static std::uint64_t param_class_key(std::uint32_t method_tag,
                                         std::uint32_t param_index) {
        return (static_cast<std::uint64_t>(method_tag) << 16) |
               (param_index & 0xFFFFu);
    }

    void add_param_classes(std::uint32_t method_tag, std::uint32_t param_index,
                           const std::vector<std::uint32_t>& classes) {
        if (classes.empty() || param_index > 0xFFFFu) return;
        std::vector<std::uint32_t>& slot =
            param_class_tags_[param_class_key(method_tag, param_index)];
        for (const std::uint32_t tag : classes) {
            if (std::find(slot.begin(), slot.end(), tag) == slot.end()) {
                slot.push_back(tag);
            }
        }
    }

    // 实参对应的形参在调用方记录到的类类型（跨方法透传）。
    void param_classes_in_expr(ast::ExprId id, const ast::Method& method,
                               std::vector<std::uint32_t>& out,
                               int depth = 0) const {
        if (id == 0 || depth > 8) return;
        const ast::Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr) return;
        if (expr->kind == ast::ExprKind::RefExpr) {
            const ast::Ref* ref = ast::ref_at(program_, expr->ref);
            if (ref != nullptr && ref->kind == ast::RefKind::Variable) {
                const auto found = var_index_by_tag_.find(ref->tag);
                if (found != var_index_by_tag_.end()) {
                    const std::size_t index = found->second;
                    if (index >= method.params.begin &&
                        index < method.params.begin + method.params.count) {
                        const std::uint32_t slot =
                            static_cast<std::uint32_t>(index -
                                                       method.params.begin);
                        const auto known = param_class_tags_.find(
                            param_class_key(method.tag, slot));
                        if (known != param_class_tags_.end()) {
                            for (const std::uint32_t tag : known->second) {
                                if (std::find(out.begin(), out.end(), tag) ==
                                    out.end()) {
                                    out.push_back(tag);
                                }
                            }
                        }
                    }
                }
            }
        }
        param_classes_in_expr(expr->expr_a, method, out, depth + 1);
        param_classes_in_expr(expr->expr_b, method, out, depth + 1);
        if (expr->kids.begin + expr->kids.count >
            program_.arena.expr_children.size()) {
            return;
        }
        for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
            param_classes_in_expr(
                program_.arena.expr_children[expr->kids.begin + i], method,
                out, depth + 1);
        }
    }

    // 兜底：方法自身的类 owner、类类型参数/局部（含结构嵌套）以及
    // 调用方传入的类实参类型。
    void fallback_method_classes(const ast::Method& method,
                                 std::vector<std::uint32_t>& out) const {
        if (is_class_tag(method.owner)) {
            add_class_code(method.owner, out);
        }
        const auto scan_vars = [this, &out](ast::Range range) {
            if (range.begin + range.count > program_.vars.size()) return;
            for (std::uint32_t i = 0; i < range.count; ++i) {
                collect_type_classes(program_.vars[range.begin + i].type,
                                     out);
            }
        };
        scan_vars(method.params);
        scan_vars(method.locals);
        for (const auto& [key, tags] : param_class_tags_) {
            if ((key >> 16) != method.tag) continue;
            for (const std::uint32_t tag : tags) add_class_code(tag, out);
        }
    }

    // 取 `置入代码` 的字节序列（数组字面量 / 字节集常量）。
    bool inline_asm_bytes(ast::ExprId id,
                          std::vector<std::uint8_t>& out) const {
        const ast::Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr) return false;
        if (expr->kind == ast::ExprKind::Array) {
            if (expr->kids.begin + expr->kids.count >
                program_.arena.expr_children.size()) {
                return false;
            }
            out.clear();
            for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
                const ast::Expr* element = ast::expr_at(
                    program_,
                    program_.arena.expr_children[expr->kids.begin + i]);
                if (element == nullptr ||
                    element->kind != ast::ExprKind::Literal) {
                    return false;
                }
                const auto kind = static_cast<ast::LitKind>(element->lit_kind);
                if (kind == ast::LitKind::Double) {
                    // 文本工程 `置入代码 ({139, ...})` 的字节元素解析为
                    // Double（与 codegen machine_code_bytes 同口径）。
                    double number = 0.0;
                    std::memcpy(&number, &element->value, sizeof(number));
                    out.push_back(static_cast<std::uint8_t>(
                        static_cast<std::int64_t>(number)));
                    continue;
                }
                if (kind != ast::LitKind::Int && kind != ast::LitKind::Bool) {
                    return false;
                }
                out.push_back(
                    static_cast<std::uint8_t>(element->value & 0xFFu));
            }
            return true;
        }
        if (expr->kind != ast::ExprKind::Literal ||
            static_cast<ast::LitKind>(expr->lit_kind) !=
                ast::LitKind::ByteSet) {
            return false;
        }
        const ast::Ref* ref = ast::ref_at(program_, expr->ref);
        if (ref == nullptr) return false;
        for (const ast::ConstDecl& decl : program_.consts) {
            if (decl.tag != ref->tag) continue;
            if (decl.bytes.count == 0 ||
                decl.bytes.begin + decl.bytes.count >
                    program_.arena.blobs.size()) {
                return false;
            }
            out.assign(program_.arena.blobs.begin() + decl.bytes.begin,
                       program_.arena.blobs.begin() + decl.bytes.begin +
                           decl.bytes.count);
            return true;
        }
        return false;
    }

    // ECL 内联汇编按 `mov r,[r]; mov r,[r]; add r,8` 读 vtable 方法表。
    // ECL 对齐：识别“把对象头当 vtable、按槽间接调用”的置入代码，
    // 形如 L_读写锁.退出写锁 的 `mov ecx,[edx-4]; call [ecx+0xC]`（ECL 下
    // 该槽是真实 Wake 实现）。只认“先从非 ebp/esp 基址取寄存器，再经同一
    // 寄存器 call/jmp [reg+disp]”的紧邻序列，避免把普通 `call [eax]`/数据
    // 误判成 vtable 槽调用而大范围整类保留（ZIP 类会暴露 RawStmt 缺口）。
    static bool inline_asm_vtable_slot_call(
        const std::vector<std::uint8_t>& bytes) {
        const std::size_t n = bytes.size();
        for (std::size_t i = 0; i + 1 < n; ++i) {
            if (bytes[i] != 0x8B) continue;  // mov r32, r/m32
            const std::uint8_t modrm = bytes[i + 1];
            if ((modrm & 0xC0u) == 0xC0u) continue;  // 寄存器→寄存器
            const std::uint8_t rm = static_cast<std::uint8_t>(modrm & 7u);
            if (rm == 4u || rm == 5u) continue;  // SIB / ebp 基址不参与
            const std::uint8_t dst =
                static_cast<std::uint8_t>((modrm >> 3) & 7u);
            const std::size_t end = std::min(n - 1, i + 16);
            for (std::size_t j = i + 2; j < end; ++j) {
                if (bytes[j] != 0xFF) continue;
                const std::uint8_t modrm2 = bytes[j + 1];
                const std::uint8_t reg2 =
                    static_cast<std::uint8_t>((modrm2 >> 3) & 7u);
                if (reg2 != 2u && reg2 != 4u) continue;  // call / jmp r/m32
                if ((modrm2 & 0xC0u) == 0xC0u) continue;
                const std::uint8_t rm2 =
                    static_cast<std::uint8_t>(modrm2 & 7u);
                if (rm2 == 4u || rm2 == 5u) continue;
                if (rm2 != dst) continue;
                return true;
            }
        }
        return false;
    }

    static bool inline_asm_reads_vtable(
        const std::vector<std::uint8_t>& bytes) {
        const std::size_t n = bytes.size();
        for (std::size_t i = 0; i + 1 < n; ++i) {
            if (bytes[i] != 0x8B) continue;  // mov r32, r/m32
            const std::uint8_t modrm = bytes[i + 1];
            const bool self_load =
                modrm == 0x00 || modrm == 0x1B || modrm == 0x09 ||
                modrm == 0x12 || modrm == 0x36 || modrm == 0x3F;
            if (!self_load) continue;
            const std::size_t second_end = std::min(n - 1, i + 14);
            for (std::size_t j = i + 2; j < second_end; ++j) {
                if (bytes[j] != 0x8B || bytes[j + 1] != modrm) continue;
                const std::size_t add_end = std::min(n - 2, j + 10);
                for (std::size_t k = j + 2; k < add_end; ++k) {
                    if (bytes[k] == 0x83 &&
                        (bytes[k + 1] & 0xF8u) == 0xC0u &&
                        bytes[k + 2] == 0x08) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    // `置入代码` 的字节常被拆成多条相邻调用（edge 取类方法地址：3+3+3+2+
    // 2+3+3+3），必须按方法内顺序拼起来再检测 vtable 读序列。
    bool append_inline_asm(const DependencyCollector::CallSite& call,
                           std::vector<std::uint8_t>& out) const {
        if (call.args.count == 0 ||
            call.args.begin >= program_.arena.expr_children.size()) {
            return false;
        }
        std::vector<std::uint8_t> bytes;
        if (!inline_asm_bytes(
                program_.arena.expr_children[call.args.begin], bytes)) {
            return false;
        }
        out.insert(out.end(), bytes.begin(), bytes.end());
        return true;
    }

    void finalize_inline_asm(const ast::Method& method,
                             const std::vector<std::uint8_t>& bytes) {
        if (!inline_asm_reads_vtable(bytes) &&
            !inline_asm_vtable_slot_call(bytes)) {
            return;
        }
        // helper 自身（已按原始名/名字识别）不按内联汇编兜底——它的
        // 目标类由各调用点解析；否则会把所有已用类整类保留。
        if (dynamic_helper_tags_.find(method.tag) !=
            dynamic_helper_tags_.end()) {
            return;
        }
        ++dynamic_helper_sites_;
        std::vector<std::uint32_t> classes;
        fallback_method_classes(method, classes);
        if (classes.empty()) {
            set_dynamic_all();
        } else {
            for (const std::uint32_t tag : classes) mark_dynamic_class(tag);
        }
        if (class_prune_diag_enabled()) {
            std::fprintf(stderr,
                         "prune-class: inline asm vtable read in \"%s\" "
                         "(bytes=%zu classes=%zu)\n",
                         std::string(ast::string_at(program_, method.name))
                             .c_str(),
                         bytes.size(), classes.size());
        }
    }

    void handle_helper_call(std::size_t method_index,
                            const ast::Method& method,
                            const DependencyCollector::CallSite& call) {
        ++dynamic_helper_sites_;
        if (call.args.count == 0 ||
            call.args.begin >= program_.arena.expr_children.size()) {
            pending_helper_calls_.push_back({method_index, 0});
            return;
        }
        const ast::ExprId first =
            program_.arena.expr_children[call.args.begin];
        std::vector<std::uint32_t> classes;
        resolve_expr_classes(first, method, classes);
        if (!classes.empty()) {
            for (const std::uint32_t tag : classes) mark_dynamic_class(tag);
            if (class_prune_diag_enabled()) {
                std::fprintf(stderr,
                             "prune-class: helper call in \"%s\" -> %zu "
                             "class(es)\n",
                             std::string(ast::string_at(program_, method.name))
                                 .c_str(),
                             classes.size());
            }
            return;
        }
        pending_helper_calls_.push_back({method_index, first});
        if (class_prune_diag_enabled()) {
            std::fprintf(stderr,
                         "prune-class: helper call in \"%s\" pending\n",
                         std::string(ast::string_at(program_, method.name))
                             .c_str());
        }
    }

    void process_dynamic_uses(std::size_t method_index,
                              const ast::Method& method) {
        // 1) 类方法 SubPtr（&类方法 / 回调）：整类保留。
        for (const std::uint32_t tag : collector_->subptr_tags()) {
            keep_method_tag(tag);
            // 动态取址 helper 被当作回调（&取类方法地址）时，目标类无法
            // 从调用点静态确定：保守回退到所有已用类整类保留。
            if (dynamic_helper_tags_.find(tag) !=
                dynamic_helper_tags_.end()) {
                set_dynamic_all();
                continue;
            }
            const auto found = methods_by_tag_.find(tag);
            if (found == methods_by_tag_.end()) continue;
            for (const std::size_t index : found->second) {
                const std::uint32_t owner = program_.methods[index].owner;
                if (is_class_tag(owner)) mark_dynamic_class(owner);
            }
        }
        // 2) 调用点：内联汇编 vtable 读取始终检测；helper 解析仅在工程
        // 存在动态取址用户方法时进行（避免为每个调用点做类类型解析）。
        const bool has_helpers = !dynamic_helper_tags_.empty();
        std::vector<std::uint8_t> method_asm;
        for (const DependencyCollector::CallSite& call : collector_->calls()) {
            if (call.callee_tag == kInlineAsmCommandTag) {
                append_inline_asm(call, method_asm);
                continue;
            }
            if (!has_helpers) continue;
            if (methods_by_tag_.find(call.callee_tag) ==
                methods_by_tag_.end()) {
                continue;
            }
            if (call.args.begin + call.args.count <=
                program_.arena.expr_children.size()) {
                for (std::uint32_t i = 0; i < call.args.count; ++i) {
                    const ast::ExprId arg =
                        program_.arena.expr_children[call.args.begin + i];
                    std::vector<std::uint32_t> classes;
                    resolve_expr_direct(arg, method, classes);
                    add_param_classes(call.callee_tag, i, classes);
                }
            }
            if (dynamic_helper_tags_.find(call.callee_tag) ==
                dynamic_helper_tags_.end()) {
                continue;
            }
            handle_helper_call(method_index, method, call);
        }
        if (!method_asm.empty()) finalize_inline_asm(method, method_asm);
    }

    // pending helper 调用点：先用形参透传信息解析，仍失败则保守兜底。
    bool process_pending_helper_calls(bool allow_fallback) {
        if (pending_helper_calls_.empty()) return false;
        bool progressed = false;
        std::vector<PendingHelperCall> remain;
        remain.reserve(pending_helper_calls_.size());
        for (const PendingHelperCall& site : pending_helper_calls_) {
            if (site.method_index >= program_.methods.size()) continue;
            const ast::Method& method =
                program_.methods[site.method_index];
            std::vector<std::uint32_t> classes;
            if (site.arg != 0) {
                resolve_expr_classes(site.arg, method, classes);
                if (classes.empty()) {
                    param_classes_in_expr(site.arg, method, classes);
                }
            }
            if (classes.empty() && allow_fallback) {
                fallback_method_classes(method, classes);
            }
            if (classes.empty()) {
                if (allow_fallback) {
                    if (set_dynamic_all()) progressed = true;
                } else {
                    remain.push_back(site);
                }
                continue;
            }
            for (const std::uint32_t tag : classes) {
                if (mark_dynamic_class(tag)) progressed = true;
            }
        }
        pending_helper_calls_ = std::move(remain);
        return progressed;
    }

    static std::size_t estimate_method_bytes(const ast::Method& method) {
        const std::size_t code = method.extra.code_len;
        return code != 0 ? code : 17;
    }

    static std::size_t estimate_const_bytes(const ast::ConstDecl& decl) {
        if (decl.raw.count != 0) return decl.raw.count;
        if (decl.bytes.count != 0) return 16 + decl.bytes.count;
        return 16;
    }

    // P4：只有前 kStoredRemovals 条需要完整文本（CLI/report 只打印这么多）；
    // 其余仅计数。传入可调用对象，未进入存储窗口时完全不构造字符串。
    template <typename MakeText>
    void add_removal(MakeText&& make_text) {
        if (plan_.removals.size() < LinkPlan::kStoredRemovals) {
            plan_.removals.push_back(make_text());
        }
        ++plan_.removals_total;
    }

    void add_removals_and_counts() {
        LinkPlanCounts& counts = plan_.counts;
        // 方法
        counts.methods = program_.methods.size();
        for (std::size_t i = 0; i < program_.methods.size(); ++i) {
            const ast::Method& method = program_.methods[i];
            const std::size_t bytes = estimate_method_bytes(method);
            const bool class_owned =
                class_by_tag_.find(method.owner) != class_by_tag_.end();
            if (class_owned) ++counts.class_methods;
            if (plan_.method_keep[i] != 0) {
                ++counts.methods_kept;
                if (class_owned) ++counts.class_methods_kept;
                counts.estimated_kept_bytes += bytes;
            } else {
                counts.estimated_removed_bytes += bytes;
                add_removal([&] {
                    return "方法 \"" + method_name(program_, method) +
                           "\" (tag=" + hex_tag(method.tag) + "): 不可达";
                });
            }
        }
        // 全局变量
        const auto add_global = [this, &counts](const ast::VarDecl& decl,
                                                bool kept) {
            ++counts.globals;
            if (kept) {
                ++counts.globals_kept;
                counts.estimated_kept_bytes += 4;
            } else {
                counts.estimated_removed_bytes += 4;
                add_removal([&] {
                    return "全局变量 \"" +
                           std::string(ast::string_at(program_, decl.name)) +
                           "\" (tag=" + hex_tag(decl.tag) +
                           "): 未被可达代码引用";
                });
            }
        };
        if (program_.globals.begin + program_.globals.count <=
            program_.vars.size()) {
            for (std::uint32_t i = 0; i < program_.globals.count; ++i) {
                const ast::VarDecl& decl =
                    program_.vars[program_.globals.begin + i];
                add_global(decl, plan_.keep_globals.find(decl.tag) !=
                                     plan_.keep_globals.end());
            }
        }
        // 常量
        counts.consts = program_.consts.size();
        for (const ast::ConstDecl& decl : program_.consts) {
            const std::size_t bytes = estimate_const_bytes(decl);
            if (plan_.keep_consts.find(decl.tag) != plan_.keep_consts.end()) {
                ++counts.consts_kept;
                counts.estimated_kept_bytes += bytes;
            } else {
                counts.estimated_removed_bytes += bytes;
                add_removal([&] {
                    return "常量 \"" +
                           std::string(ast::string_at(program_, decl.name)) +
                           "\" (tag=" + hex_tag(decl.tag) +
                           "): 未被可达代码引用";
                });
            }
        }
        // 类型（结构 TypeDecl + 类程序集）
        counts.types = program_.types.size() + class_by_tag_.size();
        for (const ast::TypeDecl& decl : program_.types) {
            const std::size_t bytes = 16 + 8 * decl.members.count;
            if (plan_.keep_types.find(decl.tag) != plan_.keep_types.end()) {
                ++counts.types_kept;
                counts.estimated_kept_bytes += bytes;
            } else {
                counts.estimated_removed_bytes += bytes;
                add_removal([&] {
                    return "类型 \"" +
                           std::string(ast::string_at(program_, decl.name)) +
                           "\" (tag=" + hex_tag(decl.tag) +
                           "): 未被可达代码引用";
                });
            }
        }
        for (const auto& [tag, assembly_index] : class_by_tag_) {
            const ast::Assembly& assembly =
                program_.assemblies[assembly_index];
            const std::size_t bytes = 16 + 8 * assembly.members.count;
            if (plan_.keep_types.find(tag) != plan_.keep_types.end()) {
                ++counts.types_kept;
                counts.estimated_kept_bytes += bytes;
            } else {
                counts.estimated_removed_bytes += bytes;
                add_removal([&] {
                    return "类 \"" +
                           std::string(ast::string_at(program_, assembly.name)) +
                           "\" (tag=" + hex_tag(tag) + "): 不可达";
                });
            }
        }
        // DLL 命令
        counts.dlls = program_.dlls.size();
        for (const ast::DllDecl& decl : program_.dlls) {
            const std::size_t bytes = 32 + 8 * decl.params.count;
            if (plan_.keep_dlls.find(decl.tag) != plan_.keep_dlls.end()) {
                ++counts.dlls_kept;
                counts.estimated_kept_bytes += bytes;
            } else {
                counts.estimated_removed_bytes += bytes;
                add_removal([&] {
                    return "DLL 命令 \"" +
                           std::string(ast::string_at(program_, decl.name)) +
                           "\" (tag=" + hex_tag(decl.tag) +
                           "): 未被可达代码引用";
                });
            }
        }
        // 支持库（krnln 恒保留）
        counts.libs = std::max<std::size_t>(program_.libraries.size(), 1);
        if (plan_.keep_libs.find(0) != plan_.keep_libs.end()) {
            ++counts.libs_kept;
            counts.estimated_kept_bytes += 64;
        }
        for (std::size_t i = 1; i < program_.libraries.size(); ++i) {
            const bool kept =
                plan_.keep_libs.find(static_cast<std::uint16_t>(i)) !=
                plan_.keep_libs.end();
            if (kept) {
                ++counts.libs_kept;
                counts.estimated_kept_bytes += 64;
            } else {
                counts.estimated_removed_bytes += 64;
                add_removal([&] {
                    return "支持库 \"" +
                           std::string(ast::string_at(
                               program_, program_.libraries[i])) +
                           "\": 未使用";
                });
            }
        }
    }

    const ast::Program& program_;
    LinkPlanOptions options_;
    LinkPlan plan_;
    std::unordered_map<std::uint32_t, std::vector<std::size_t>>
        methods_by_tag_;
    // W34 整类保留索引：类程序集 TAG → 该类全部方法下标。
    std::unordered_map<std::uint32_t, std::vector<std::size_t>>
        methods_by_owner_;
    std::unordered_map<std::uint32_t, std::size_t> type_index_by_tag_;
    std::unordered_map<std::uint32_t, std::size_t> class_by_tag_;
    // 0x500 符号名别名 → 已声明类型 TAG（Program::type_code_aliases）。
    std::unordered_map<std::uint32_t, std::uint32_t> type_alias_target_;
    std::unordered_map<std::uint32_t, std::size_t> var_index_by_tag_;
    std::unordered_map<std::uint32_t, std::size_t> const_index_by_tag_;
    std::unordered_map<std::uint32_t, std::size_t> dll_index_by_tag_;
    std::unordered_set<std::uint32_t> global_tags_;
    // 0x19 窗口程序集成员 TAG（build_indexes 预建，P1b 防御性 keep）。
    std::unordered_set<std::uint32_t> window_assembly_members_;
    std::unordered_set<std::uint32_t> queued_types_;
    std::unordered_set<std::uint32_t> lifecycle_types_visited_;
    std::unordered_set<std::uint32_t> class_methods_visited_;
    // D2：已补过公开方法的类（每类只展开一次）。
    std::unordered_set<std::uint32_t> public_class_methods_visited_;
    // B104/D2：0x0C 模块导入方法 TAG（不因类可达重新入根）。
    std::unordered_set<std::uint32_t> excluded_method_tags_;
    std::unordered_set<std::uint32_t> unresolved_method_tags_;
    // ---------- R15-8：类方法按可达性裁剪 ----------
    bool class_pruning_ = false;
    // ---------- R15-12：窗口工程合成启动（无显式启动方法） ----------
    bool synthetic_startup_ = false;
    // 模块内部化方法 TAG → 原始方法名（Program::hidden_method_original_names）。
    std::unordered_map<std::uint32_t, ast::StringId> hidden_original_name_;
    std::unordered_set<std::uint32_t> dynamic_helper_tags_;
    std::unordered_set<std::uint32_t> dynamic_classes_;
    // B104/vtable：持有 `对象` 存储（vtable 可被 COM 消费者读取）的类；
    // 这些类整类保留方法，避免 vtable 槽被 D2 裁成共享空桩。
    std::unordered_set<std::uint32_t> object_vtable_classes_;
    // C24-7：声明 `.ec` 公开类（已剔除 internal_stub）。
    std::unordered_set<std::uint32_t> exported_classes_;
    bool dynamic_all_ = false;
    std::size_t dynamic_helper_sites_ = 0;
    struct PendingHelperCall {
        std::size_t method_index = 0;
        ast::ExprId arg = 0;
    };
    std::vector<PendingHelperCall> pending_helper_calls_;
    // key = (被调方法 TAG << 16) | 形参下标 → 调用方传入的类 TAG。
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>>
        param_class_tags_;
    std::vector<std::uint32_t> type_queue_;
    std::size_t type_cursor_ = 0;
    std::vector<std::size_t> method_worklist_;
    std::size_t method_cursor_ = 0;
    bool has_class_assemblies_ = false;
    std::unique_ptr<ProgramDataLayout> layout_;
    ReleaseTrimIndex trim_index_;
    std::unique_ptr<DependencyCollector> collector_;
};

}  // namespace

bool is_internal_stub_class(const ast::Program& program, std::uint32_t tag) {
    for (const ast::Assembly& assembly : program.assemblies) {
        if (assembly.tag != tag) continue;
        if ((assembly.tag >> 24) != kAssemblyClassSpace) return false;
        return assembly.internal_stub;
    }
    return false;
}

std::string LinkPlan::summary() const {
    std::ostringstream out;
    out << "methods=" << counts.methods_kept << "/" << counts.methods
        << " globals=" << counts.globals_kept << "/" << counts.globals
        << " consts=" << counts.consts_kept << "/" << counts.consts
        << " types=" << counts.types_kept << "/" << counts.types
        << " dlls=" << counts.dlls_kept << "/" << counts.dlls
        << " libs=" << counts.libs_kept << "/" << counts.libs
        << " bytes=" << counts.estimated_kept_bytes << "/"
        << counts.estimated_kept_bytes + counts.estimated_removed_bytes;
    return out.str();
}

std::string LinkPlan::report(std::size_t max_items) const {
    std::ostringstream out;
    out << "prune " << (mode == LinkPlanMode::Normal ? "normal" : "module")
        << " " << summary() << "\n";
    out << "roots=" << roots.size() << "\n";
    for (const std::string& root : roots) {
        out << "  " << root << "\n";
    }
    out << "removed=" << removals_total << "\n";
    const std::size_t shown =
        std::min({max_items, removals_total, removals.size()});
    for (std::size_t i = 0; i < shown; ++i) {
        out << "  " << removals[i] << "\n";
    }
    if (removals_total > shown) {
        out << "  ... 其余 " << (removals_total - shown) << " 条\n";
    }
    for (const std::string& warning : warnings) {
        out << "warning: " << warning << "\n";
    }
    return out.str();
}

std::vector<std::uint32_t> module_export_method_tags(
    const ast::Program& program,
    const std::vector<std::uint32_t>* excluded_method_tags) {
    std::unordered_set<std::uint32_t> excluded;
    if (excluded_method_tags != nullptr) {
        excluded.insert(excluded_method_tags->begin(),
                        excluded_method_tags->end());
    }
    std::vector<std::uint32_t> tags;
    for (const ast::Method& method : program.methods) {
        if (!model::method_is_public(method.attr)) continue;
        if (!excluded.empty() &&
            excluded.find(method.tag) != excluded.end()) {
            continue;
        }
        if (is_class_assembly_tag(program, method.owner)) continue;
        tags.push_back(method.tag);
    }
    return tags;
}

common::Result<LinkPlan> build_link_plan(
    const ast::Program& program, const LinkPlanOptions& options) {
    LinkPlanBuilder builder(program, options);
    return builder.build();
}

void prune_program_declarations(ast::Program& program,
                                const LinkPlan& plan) {
    const auto keep = [](const std::unordered_set<std::uint32_t>& set,
                         std::uint32_t tag) {
        return set.find(tag) != set.end();
    };
    program.consts.erase(
        std::remove_if(program.consts.begin(), program.consts.end(),
                       [&plan, &keep](const ast::ConstDecl& decl) {
                           return !keep(plan.keep_consts, decl.tag);
                       }),
        program.consts.end());
    program.types.erase(
        std::remove_if(program.types.begin(), program.types.end(),
                       [&plan, &keep](const ast::TypeDecl& decl) {
                           return !keep(plan.keep_types, decl.tag);
                       }),
        program.types.end());
    program.dlls.erase(
        std::remove_if(program.dlls.begin(), program.dlls.end(),
                       [&plan, &keep](const ast::DllDecl& decl) {
                           return !keep(plan.keep_dlls, decl.tag);
                       }),
        program.dlls.end());
}

}  // namespace ecxx::codegen
