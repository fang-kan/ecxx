// ecxx — 模块导入：t2e 实现裁剪（prune）
#include "bind/module_import_internal.h"

namespace ecxx::bind {
namespace module_import_detail {


// ---------- R15-5/M0：模块方法活性过滤 ----------
// 调用时机：merge_one_module 已完成全部方法 TAG 分配（tag_map/method_tag_map
// 覆盖模块 method 表），因此丢弃任意 MergedMethod 都不会让引用重映射失败；
// 后续 codegen 只发射 LinkPlan keep 的方法。这里只裁剪“会被克隆进
// Program.methods 并参与后续扫描/codegen 表的死方法”。
//
// 保守规则（拿不准一律保留）：
//   1. 消费者声明桩填充/别名/虚覆盖方法（fill_existing）——唯一入口；
//   2. 类程序集（0x49）方法整类保留 + 基类链（vtable 槽序、生命周期）；
//   3. 窗口程序集（0x19）方法、事件方法（attr 0x4 / `_` 前缀）、0x0A
//      事件目标保留（运行期事件表按方法 TAG 绑定）；
//   4. 消费者 TAG 集合（含 lib=0xFFFE 引用/成员/类型码）命中的方法保留；
//   5. 从上述根沿模块内方法调用边（lib=0xFFFE 的 Method/SubPtr）求闭包；
//      活方法签名/局部/成员接收者里出现的类/结构类型码同样入活
//      （类 → 整类方法；结构 → 成员类型递归）。
// 过滤只影响 `methods` 列表（及其参数/局部 TAG 分配、发射、统计），
// 不改变 tag_map/method_tag_map，也不改变保留方法之间的相对顺序。
std::size_t prune_dead_module_methods(
    const ast::Program& module, std::vector<MergedMethod>& methods,
    const std::vector<MergedAssembly>& assemblies,
    const std::unordered_map<std::uint32_t, std::size_t>& assembly_by_old,
    const std::vector<std::uint32_t>& event_old_tags,
    const std::vector<std::uint32_t>& event_new_tags,
    const std::unordered_map<std::uint32_t, ModuleUiMethodKind>& ui_kinds,
    const std::unordered_set<std::uint32_t>& consumer_tags,
    const std::unordered_set<std::uint32_t>& consumer_symbol_tags,
    const std::unordered_set<std::string>& consumer_names,
    bool collect_declarations, ModuleLiveDeclarations* live_decls,
    std::size_t module_index, std::uint32_t module_startup_tag) {
    const std::size_t before = methods.size();
    if (before == 0) return 0;
    std::unordered_map<std::uint32_t, std::vector<std::size_t>> by_tag;
    by_tag.reserve(before * 2 + 1);
    std::unordered_map<std::uint32_t, std::vector<std::size_t>> by_new_tag;
    by_new_tag.reserve(before * 2 + 1);
    std::unordered_map<std::uint32_t, std::vector<std::size_t>> by_owner;
    by_owner.reserve(assemblies.size() * 2 + 1);
    for (std::size_t i = 0; i < before; ++i) {
        const ast::Method* source = methods[i].source;
        if (source == nullptr) continue;
        by_tag[source->tag].push_back(i);
        by_new_tag[methods[i].tag].push_back(i);
        by_owner[source->owner].push_back(i);
    }
    // 程序集空间：0x49 类（整类保留）、0x19 窗口（方法全保留）。
    std::unordered_map<std::uint32_t, std::uint32_t> owner_space;
    owner_space.reserve(assemblies.size() * 2 + 1);
    std::unordered_set<std::uint32_t> class_tags;
    class_tags.reserve(assemblies.size());
    for (const MergedAssembly& assembly : assemblies) {
        const std::uint32_t space = assembly.source->tag >> 24;
        owner_space.emplace(assembly.source->tag, space);
        if (space == 0x49u && !assembly.skip) {
            class_tags.insert(assembly.source->tag);
        }
    }
    // 0x41 用户类型：成员里可能含类类型码，需要递归展开。
    std::unordered_map<std::uint32_t, const ast::TypeDecl*> type_by_tag;
    type_by_tag.reserve(module.types.size() * 2 + 1);
    for (const ast::TypeDecl& type : module.types) {
        if (type.tag != 0) type_by_tag.emplace(type.tag, &type);
    }
    // D1：活方法实际引用的声明（按 TAG / 0x500 名字）。只有显式开启声明
    // 裁剪时才建立；eager 回退档传 nullptr。
    const bool want_decls = collect_declarations && live_decls != nullptr;
    std::unordered_map<std::uint32_t, const ast::DllDecl*> dll_by_tag;
    std::unordered_map<std::uint32_t, const ast::VarDecl*> var_by_tag;
    if (want_decls) {
        dll_by_tag.reserve(module.dlls.size() * 2 + 1);
        for (const ast::DllDecl& dll : module.dlls) {
            if (dll.tag != 0) dll_by_tag.emplace(dll.tag, &dll);
        }
        var_by_tag.reserve(module.vars.size() * 2 + 1);
        for (const ast::VarDecl& var : module.vars) {
            if (var.tag != 0) var_by_tag.emplace(var.tag, &var);
        }
    }
    std::vector<unsigned char> live(before, 0);
    std::vector<std::size_t> queue;
    queue.reserve(before / 4 + 16);
    std::unordered_set<std::uint32_t> live_classes;
    std::unordered_set<std::uint32_t> seen_types;
    const auto add_index = [&live, &queue](std::size_t index) {
        if (live[index]) return;
        live[index] = 1;
        queue.push_back(index);
    };
    const auto add_method_tag = [&by_tag, &add_index](std::uint32_t tag) {
        const auto found = by_tag.find(tag);
        if (found == by_tag.end()) return;
        for (const std::size_t index : found->second) add_index(index);
    };
    std::function<void(std::uint32_t)> note_type;
    std::function<void(std::uint32_t)> live_class;
    live_class = [&](std::uint32_t old_tag) {
        if (old_tag == 0 || class_tags.find(old_tag) == class_tags.end()) {
            return;
        }
        if (!live_classes.insert(old_tag).second) return;
        const auto owned = by_owner.find(old_tag);
        if (owned != by_owner.end()) {
            for (const std::size_t index : owned->second) add_index(index);
        }
        const auto found = assembly_by_old.find(old_tag);
        if (found == assembly_by_old.end()) return;
        const MergedAssembly& assembly = assemblies[found->second];
        // 成员类型：类数组成员/嵌套类同样需要对象块布局与生命周期方法。
        for (std::uint32_t i = 0; i < assembly.source->members.count; ++i) {
            const std::size_t index = assembly.source->members.begin + i;
            if (index < module.vars.size()) {
                note_type(module.vars[index].type);
            }
        }
        // 基类链：派生类的 vtable/生命周期依赖基类方法。
        const std::uint32_t base = assembly.source->base;
        if (base != 0 && base != 0xFFFFFFFFu) live_class(base);
    };
    note_type = [&](std::uint32_t code) {
        const std::uint32_t bare = code & ~kTypeArrayFlag;
        if (bare == 0) return;
        const std::uint32_t space = bare >> 24;
        if (space == 0x49u) {
            live_class(bare);
            return;
        }
        // 只有 0x41 用户类型需要成员递归；库对象/标量类型码直接跳过，
        // 避免每个表达式都做一次哈希查找。
        if (space != 0x41u) return;
        const auto type = type_by_tag.find(bare);
        if (type == type_by_tag.end()) return;
        if (want_decls) live_decls->types.insert(bare);
        if (!seen_types.insert(bare).second) return;
        const ast::TypeDecl& decl = *type->second;
        for (std::uint32_t i = 0; i < decl.members.count; ++i) {
            const std::size_t index = decl.members.begin + i;
            if (index < module.vars.size()) {
                note_type(module.vars[index].type);
            }
        }
    };
    // 活方法体扫描：内部方法调用边 + 类型/类类型码（签名与表达式）。
    std::function<void(ast::ExprId, int)> walk_expr;
    std::function<void(ast::StmtId, int)> walk_stmt;
    const auto note_ref = [&](const ast::Ref* ref) {
        if (ref == nullptr) return;
        if (want_decls && ref->name != 0 &&
            (ref->tag == 0 || ref->symbol_named != 0)) {
            // 0x500 符号名回绑可能按名字命中同名声明（旧常量/成员），
            // 名字命中的声明必须保留。
            const std::string_view name = ast::string_at(module, ref->name);
            if (!name.empty()) live_decls->names.emplace(name);
        }
        if (ref->tag == 0) return;
        if (want_decls) {
            switch (ref->kind) {
                case ast::RefKind::Constant:
                    live_decls->consts.insert(ref->tag);
                    break;
                case ast::RefKind::Dll:
                    live_decls->dlls.insert(ref->tag);
                    break;
                case ast::RefKind::Variable:
                case ast::RefKind::Member:
                    live_decls->vars.insert(ref->tag);
                    break;
                default:
                    break;
            }
        }
        if (ref->kind == ast::RefKind::Type) {
            note_type(ref->tag);
            return;
        }
        if (ref->lib == kLibUser &&
            (ref->kind == ast::RefKind::Method ||
             ref->kind == ast::RefKind::SubPtr)) {
            add_method_tag(ref->tag);
        }
    };
    walk_expr = [&](ast::ExprId id, int depth) {
        if (id == 0 || depth > 512) return;
        const ast::Expr* expr = ast::expr_at(module, id);
        if (expr == nullptr) return;
        note_ref(ast::ref_at(module, expr->ref));
        if (expr->u32a != 0) note_type(expr->u32a);
        if (expr->u32c != 0) note_type(expr->u32c);
        if (expr->expr_a != 0) walk_expr(expr->expr_a, depth + 1);
        if (expr->expr_b != 0) walk_expr(expr->expr_b, depth + 1);
        ast::for_each_expr_child_node(
            module, *expr, [&](ast::ChildNodeKind, std::uint32_t child) {
                walk_expr(child, depth + 1);
            });
    };
    walk_stmt = [&](ast::StmtId id, int depth) {
        if (id == 0 || depth > 512) return;
        const ast::Stmt* stmt = ast::stmt_at(module, id);
        if (stmt == nullptr) return;
        note_ref(ast::ref_at(module, stmt->ref));
        ast::for_each_stmt_expr_child(*stmt, [&](ast::ExprId child) {
            walk_expr(child, depth + 1);
        });
        ast::for_each_stmt_child_node(
            module, *stmt, [&](ast::ChildNodeKind kind, std::uint32_t child) {
                if (kind == ast::ChildNodeKind::Stmt) {
                    walk_stmt(child, depth + 1);
                } else {
                    walk_expr(child, depth + 1);
                }
            });
    };
    // 初始活集：声明桩填充 + 类整类 + 窗口方法 + 事件/公开/命名事件 +
    // 消费者 TAG 命中的模块方法 + 0x0A 事件目标。
    for (std::size_t i = 0; i < before; ++i) {
        const MergedMethod& merged = methods[i];
        if (merged.source == nullptr) continue;
        const ast::Method& source = *merged.source;
        if (merged.fill_existing) {
            add_index(i);
            continue;
        }
        // C18-7：模块初始化方法（真实 `.ec` name 为空，由 tail[1] 标识）
        // 必须作为活根保留，启动桩才能调用。
        if (module_startup_tag != 0 && source.tag == module_startup_tag) {
            add_index(i);
            continue;
        }
        const auto owner = owner_space.find(source.owner);
        const std::uint32_t space =
            owner == owner_space.end() ? 0u : owner->second;
        if (space == 0x49u) {
            live_class(source.owner);
        }
        if (space == 0x19u) {
            add_index(i);
            continue;
        }
        const std::string_view name = ast::string_at(module, source.name);
        if ((source.attr & 0x4u) != 0 ||
            (!name.empty() && name.front() == '_')) {
            add_index(i);
            continue;
        }
        // LinkPlan 普通模式把所有 `attr&8` 方法当作显式导出根（模块克隆
        // 方法保留源 attr），因此公开位方法必须始终保留，否则根方法会
        // 在导入阶段被裁掉。
        if (merged.is_public || model::method_is_public(source.attr)) {
            add_index(i);
            continue;
        }
        // UI 方法（含 `0x52` 仅作 `载入` 第一实参的 SafeLoadOnly）：静态
        // `载入` 引用决定 exe 的 eform 嵌入窗口集合与运行期窗口事件绑定，
        // 即使方法本身不可达也必须保留其窗口引用，否则嵌入集合会缩小
        // （窗口事件根/0x400 记录随可达分析改变）。
        const auto ui = ui_kinds.find(source.tag);
        if (ui != ui_kinds.end() && ui->second != ModuleUiMethodKind::NotUi) {
            add_index(i);
            continue;
        }
        if (!consumer_tags.empty() &&
            consumer_tags.find(source.tag) != consumer_tags.end()) {
            add_index(i);
        }
    }
    for (const std::uint32_t tag : event_old_tags) add_method_tag(tag);
    // result.events 的方法 TAG 已重映射到消费者空间（本模块新 TAG）。
    for (const std::uint32_t tag : event_new_tags) {
        const auto found = by_new_tag.find(tag);
        if (found == by_new_tag.end()) continue;
        for (const std::size_t index : found->second) add_index(index);
    }
    // 调用图 / 类型闭包 BFS；D1 的声明签名类型可能再把类/类型入活，
    // 因此扫描与声明扩展交替进行到不再新增方法为止。
    //
    // R15-10 说明：body 闭包会为“可能活”的 8.8k 方法记录边，而 M0 只
    // 从 merge 后的 3k 活根出发；实测复用记录边（按 D1 声明的逐方法集合
    // 还会把死声明的引用并进来）比直接遍历 M0 活方法体更慢，因此这里
    // 保留窄口径 AST 遍历。共享的部分是索引/私有类闭包（见 graph）。
    std::size_t scanned = 0;
    for (;;) {
        for (; scanned < queue.size(); ++scanned) {
            const ast::Method* source = methods[queue[scanned]].source;
            if (source == nullptr) continue;
            note_type(source->ret_type);
            for (std::uint32_t i = 0; i < source->params.count; ++i) {
                const std::size_t var_index = source->params.begin + i;
                if (var_index < module.vars.size()) {
                    note_type(module.vars[var_index].type);
                }
            }
            for (std::uint32_t i = 0; i < source->locals.count; ++i) {
                const std::size_t var_index = source->locals.begin + i;
                if (var_index < module.vars.size()) {
                    note_type(module.vars[var_index].type);
                }
            }
            walk_stmt(source->body, 0);
        }
        if (!want_decls) break;
        // 活 DLL/变量的签名类型也要活（LinkPlan 的 keep_dll/keep_data_var
        // 会沿返回/参数/变量类型继续展开）。
        for (const std::uint32_t tag : live_decls->dlls) {
            const auto dll = dll_by_tag.find(tag);
            if (dll == dll_by_tag.end()) continue;
            note_type(dll->second->ret_type);
            if (dll->second->params.begin + dll->second->params.count <=
                module.vars.size()) {
                for (std::uint32_t i = 0; i < dll->second->params.count; ++i) {
                    note_type(
                        module.vars[dll->second->params.begin + i].type);
                }
            }
        }
        for (const std::uint32_t tag : live_decls->vars) {
            const auto var = var_by_tag.find(tag);
            if (var == var_by_tag.end()) continue;
            note_type(var->second->type);
        }
        if (scanned >= queue.size()) break;
    }
    const std::size_t kept = queue.size();
    if (kept >= before) return 0;
    if (stage_trace_enabled()) {
        std::fprintf(stderr,
                     "stage-trace: module#%zu lazy-methods %zu -> %zu "
                     "(classes=%zu types=%zu)\n",
                     module_index, before, kept, live_classes.size(),
                     seen_types.size());
    }
    const bool debug_drop = std::getenv("ECXX_LAZY_DEBUG_DROP") != nullptr;
    std::vector<MergedMethod> filtered;
    filtered.reserve(kept);
    for (std::size_t i = 0; i < before; ++i) {
        if (live[i]) {
            filtered.push_back(std::move(methods[i]));
            continue;
        }
        if (debug_drop) {
            const ast::Method& source = *methods[i].source;
            std::fprintf(stderr,
                         "lazy-drop: module=%zu tag=0x%08X owner=0x%08X "
                         "attr=0x%02X name=\"%s\"\n",
                         module_index, source.tag, source.owner,
                         static_cast<unsigned>(source.attr),
                         std::string(ast::string_at(module, source.name))
                             .c_str());
        }
    }
    methods = std::move(filtered);
    return before - kept;
}


}  // namespace module_import_detail
using namespace module_import_detail;

namespace {

// 变量 TAG 的空间是否属于“模块参数/局部/成员/全局”。模块方法 TAG 的
// 0x04 等空间不在此列。
bool is_module_variable_space(std::uint32_t tag) {
    switch (tag >> 24) {
        case 0x05u:  // 全局
        case 0x15u:  // 类成员
        case 0x25u:  // 参数/局部
        case 0x35u:  // 类型成员
            return true;
        default:
            return false;
    }
}

// 19B 声明桩体：Block 包一条 Empty（6A 00 00000000 FFFF 0000 00000000
// 3601），emit_e 按 FromTxt 生成标准声明体（与 merge_module_declarations
// 同一形态）。
void install_declaration_stub(ast::Program& program, ast::Method& method) {
    ast::Stmt empty;
    empty.kind = ast::StmtKind::Empty;
    empty.kids = {0, 0};
    empty.offset = 0;
    program.arena.stmts.push_back(empty);
    const ast::StmtId empty_id =
        static_cast<ast::StmtId>(program.arena.stmts.size());
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    block.offset = 0;
    block.kids.begin =
        static_cast<std::uint32_t>(program.arena.stmt_children.size());
    block.kids.count = 1;
    program.arena.stmt_children.push_back(empty_id);
    program.arena.stmts.push_back(block);
    method.body = static_cast<ast::StmtId>(program.arena.stmts.size());
}

}  // namespace

ModulePruneStats prune_module_implementations(
    ast::Program& program, const ModuleImportResult& result) {
    ModulePruneStats stats;
    if (result.module_declarations.empty()) return stats;
    stats.variables_before = program.vars.size();

    const auto preserved =
        std::unordered_set<std::uint32_t>(result.preserved_tags.begin(),
                                          result.preserved_tags.end());
    std::unordered_set<std::uint32_t> declared_methods;
    std::unordered_set<std::uint32_t> declared_classes;
    std::unordered_set<std::uint32_t> declared_windows;
    std::unordered_set<std::uint32_t> declared_types;
    std::unordered_set<std::uint32_t> declared_consts;
    std::unordered_set<std::uint32_t> declared_dlls;
    std::unordered_set<std::uint32_t> declared_globals;
    std::unordered_set<std::uint32_t> declared_flat;
    for (const ModuleDeclarationSymbols& symbols :
         result.module_declarations) {
        declared_methods.insert(symbols.methods.begin(),
                                symbols.methods.end());
        declared_classes.insert(symbols.classes.begin(),
                                symbols.classes.end());
        declared_windows.insert(symbols.windows.begin(),
                                symbols.windows.end());
        declared_types.insert(symbols.types.begin(), symbols.types.end());
        declared_consts.insert(symbols.consts.begin(), symbols.consts.end());
        declared_dlls.insert(symbols.dlls.begin(), symbols.dlls.end());
        declared_globals.insert(symbols.globals.begin(),
                                symbols.globals.end());
        if (symbols.flat_assembly != 0) {
            declared_flat.insert(symbols.flat_assembly);
        }
    }
    if (declared_methods.empty() && declared_classes.empty() &&
        declared_windows.empty() && declared_types.empty() &&
        declared_consts.empty() && declared_dlls.empty() &&
        declared_globals.empty()) {
        return stats;  // 模块没有可保留的公开声明：不动工程 AST。
    }

    // ---- 隐藏类/窗口程序集的公开方法重新归属 ----
    // `.ec` 程序段没有保存模块内部类名，导入器把没有类名的 0x49 类标成
    // `__ecmod*` 隐藏名；模块窗口程序集（0x19）也不进入 ECL 消费者 `.e`。
    // 这些程序集里的公开方法仍可能被工程源码按 TAG 引用，不能直接删除。
    // 这里按“目标类/平坦程序集 + 同名不重复”把它们重新归属：方法 TAG/
    // 名字/签名不变，只换 owner；隐藏程序集随后整体删除。
    {
        std::unordered_map<std::uint32_t, std::size_t> assembly_index;
        assembly_index.reserve(program.assemblies.size() * 2 + 1);
        for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
            assembly_index.emplace(program.assemblies[i].tag, i);
        }
        // 平坦程序集按“模块”各自保留：declared_flat 是每个模块自己的 0x09
        // 程序集全集。不能像旧实现那样只挑一个全局 flat_tag 当重归属容器，
        // 否则所有模块的公开平坦函数会被塞进第一个具名类，裸名调用按类
        // 方法不可见（ECL_10002）。
        std::vector<std::uint32_t> targets;
        targets.reserve(declared_classes.size());
        for (const ast::Assembly& assembly : program.assemblies) {
            if (declared_classes.find(assembly.tag) != declared_classes.end()) {
                targets.push_back(assembly.tag);
            }
        }
        if (targets.empty()) {
            // 极端模块：没有具名公开类。平坦程序集不是重归属目标，此时
            // 隐藏类方法没有安全的目标类，保留隐藏类外壳（宁可体积大，
            // 也不能让工程引用的方法 TAG 悬空）。
            for (const ast::Method& method : program.methods) {
                if (declared_methods.find(method.tag) ==
                    declared_methods.end()) {
                    continue;
                }
                if (method.owner == 0) continue;
                if (preserved.find(method.owner) == preserved.end()) continue;
                if ((method.owner >> 24) != 0x49u) continue;
                declared_classes.insert(method.owner);
            }
        }
        if (!targets.empty()) {
            std::unordered_map<std::uint32_t,
                               std::unordered_set<std::string>>
                used_names;
            const auto is_retained_owner = [&](std::uint32_t owner) {
                if (owner == 0) return true;
                if (declared_classes.find(owner) != declared_classes.end()) {
                    return true;
                }
                if (declared_windows.find(owner) != declared_windows.end()) {
                    return true;
                }
                // 每个模块自己的平坦程序集都是保留 owner：模块公开平坦
                // 方法保持 0x09 owner，裸名调用才能绑定（ECL_10002 修复）。
                return declared_flat.find(owner) != declared_flat.end();
            };
            for (const ast::Method& method : program.methods) {
                if (declared_methods.find(method.tag) ==
                    declared_methods.end()) {
                    continue;
                }
                if (!is_retained_owner(method.owner)) continue;
                used_names[method.owner].insert(
                    std::string(ast::string_at(program, method.name)));
            }
            for (ast::Method& method : program.methods) {
                if (declared_methods.find(method.tag) ==
                    declared_methods.end()) {
                    continue;
                }
                if (is_retained_owner(method.owner)) continue;
                const auto owner = assembly_index.find(method.owner);
                const bool module_owner =
                    owner != assembly_index.end() &&
                    preserved.find(owner->first) != preserved.end();
                if (!module_owner) continue;  // 工程自身程序集：保持原归属
                const std::string name(
                    ast::string_at(program, method.name));
                for (const std::uint32_t target : targets) {
                    if (used_names[target].insert(name).second) {
                        method.owner = target;
                        break;
                    }
                }
            }
        }
    }

    // ---- 方法：公开声明改 19B 空桩，其余模块方法删除 ----
    std::unordered_set<std::uint32_t> module_methods;
    module_methods.reserve(result.merged_method_tags.size() * 2 + 1);
    for (const std::uint32_t tag : result.merged_method_tags) {
        module_methods.insert(tag);
    }
    // 悬空 TAG 的显式空实现不在 merged_method_tags，但同样是模块来源。
    for (const std::uint32_t tag : preserved) {
        if ((tag >> 24) == 0x04u) module_methods.insert(tag);
    }
    std::vector<ast::Method> methods;
    methods.reserve(program.methods.size());
    for (ast::Method& method : program.methods) {
        if (module_methods.find(method.tag) == module_methods.end()) {
            methods.push_back(std::move(method));
            continue;
        }
        // 模块窗口程序集方法（含窗口事件处理与公开 `弹出`）属于窗口资源：
        // 保留原实现体与 locals，不做 19B 空桩裁剪（窗口事件运行期直接
        // 执行这些方法；exe 重新导入时按 TAG 复用，不重复克隆）。
        if (declared_windows.find(method.owner) != declared_windows.end()) {
            ++stats.methods_kept;
            methods.push_back(std::move(method));
            continue;
        }
        if (declared_methods.find(method.tag) == declared_methods.end()) {
            ++stats.methods_dropped;
            continue;
        }
        method.attr = (method.attr & 0x8u) | 0x80u;
        method.locals = {0, 0};
        method.loc = {};
        method.extra = {};
        method.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
        method.extra.code_len = 0;
        install_declaration_stub(program, method);
        ++stats.methods_kept;
        methods.push_back(std::move(method));
    }
    program.methods = std::move(methods);

    // ---- 程序集：模块只保留有公开方法的类；平坦程序集改名 ----
    std::vector<ast::Assembly> project_assemblies;
    std::vector<ast::Assembly> class_assemblies;
    std::vector<ast::Assembly> window_assemblies;
    std::vector<ast::Assembly> flat_assemblies;
    for (ast::Assembly& assembly : program.assemblies) {
        const std::uint32_t space = assembly.tag >> 24;
        const bool module_origin =
            preserved.find(assembly.tag) != preserved.end() &&
            (space == 0x49u || space == 0x19u || space == 0x09u);
        if (!module_origin) {
            project_assemblies.push_back(std::move(assembly));
            continue;
        }
        if (space == 0x19u &&
            declared_windows.find(assembly.tag) != declared_windows.end()) {
            // 模块窗口程序集/成员表原样保留（窗口对象、控件 evar、事件
            // 方法都依赖它）。
            window_assemblies.push_back(std::move(assembly));
            ++stats.assemblies_kept;
            continue;
        }
        if (space == 0x49u &&
            declared_classes.find(assembly.tag) != declared_classes.end()) {
            assembly.members = {0, 0};
            class_assemblies.push_back(std::move(assembly));
            ++stats.assemblies_kept;
            continue;
        }
        if (space == 0x09u &&
            declared_flat.find(assembly.tag) != declared_flat.end()) {
            assembly.members = {0, 0};
            assembly.name =
                program.arena.strings.intern("__HIDDEN_TEMP_MOD__");
            flat_assemblies.push_back(std::move(assembly));
            ++stats.assemblies_kept;
            continue;
        }
        ++stats.assemblies_dropped;  // 私有类 / 模块窗口 / 悬空桩程序集
    }
    // 基类指向被删除的模块私有类时清成“无基类”，避免悬空 TAG。
    std::unordered_set<std::uint32_t> kept_class_tags;
    kept_class_tags.reserve(class_assemblies.size() * 2 + 1);
    for (const ast::Assembly& assembly : class_assemblies) {
        kept_class_tags.insert(assembly.tag);
    }
    for (ast::Assembly& assembly : class_assemblies) {
        if (assembly.base == 0 || assembly.base == 0xFFFFFFFFu) continue;
        if (kept_class_tags.find(assembly.base) == kept_class_tags.end()) {
            assembly.base = 0xFFFFFFFFu;
        }
    }
    program.assemblies.clear();
    program.assemblies.reserve(project_assemblies.size() +
                               class_assemblies.size() +
                               window_assemblies.size() +
                               flat_assemblies.size());
    for (ast::Assembly& assembly : project_assemblies) {
        program.assemblies.push_back(std::move(assembly));
    }
    for (ast::Assembly& assembly : class_assemblies) {
        program.assemblies.push_back(std::move(assembly));
    }
    for (ast::Assembly& assembly : window_assemblies) {
        program.assemblies.push_back(std::move(assembly));
    }
    for (ast::Assembly& assembly : flat_assemblies) {
        program.assemblies.push_back(std::move(assembly));
    }

    // ---- 类型 / 常量 / DLL：删除模块私有声明 ----
    const auto module_tag = [&preserved](std::uint32_t tag,
                                         std::initializer_list<std::uint32_t>
                                             spaces) {
        if (preserved.find(tag) == preserved.end()) return false;
        const std::uint32_t space = tag >> 24;
        for (const std::uint32_t wanted : spaces) {
            if (space == wanted) return true;
        }
        return false;
    };
    std::vector<ast::TypeDecl> types;
    types.reserve(program.types.size());
    for (ast::TypeDecl& type : program.types) {
        if (module_tag(type.tag, {0x41u}) &&
            declared_types.find(type.tag) == declared_types.end()) {
            ++stats.types_dropped;
            continue;
        }
        if (module_tag(type.tag, {0x41u})) ++stats.types_kept;
        types.push_back(std::move(type));
    }
    program.types = std::move(types);
    std::vector<ast::ConstDecl> consts;
    consts.reserve(program.consts.size());
    for (ast::ConstDecl& constant : program.consts) {
        if (module_tag(constant.tag, {0x18u, 0x28u}) &&
            declared_consts.find(constant.tag) == declared_consts.end()) {
            ++stats.consts_dropped;
            continue;
        }
        consts.push_back(std::move(constant));
    }
    program.consts = std::move(consts);
    std::vector<ast::DllDecl> dlls;
    dlls.reserve(program.dlls.size());
    for (ast::DllDecl& dll : program.dlls) {
        if (module_tag(dll.tag, {0x0Au}) &&
            declared_dlls.find(dll.tag) == declared_dlls.end()) {
            ++stats.dlls_dropped;
            continue;
        }
        if (module_tag(dll.tag, {0x0Au})) ++stats.dlls_kept;
        dlls.push_back(std::move(dll));
    }
    program.dlls = std::move(dlls);

    // ---- 方法按程序集重排：工程自身 → 模块类 → 平坦程序集 ----
    // ECL 消费者 `.e` 的程序集/方法表就是这个顺序；同名声明的配对也按
    // 声明顺序进行。
    {
        std::unordered_map<std::uint32_t, std::size_t> assembly_index;
        assembly_index.reserve(program.assemblies.size() * 2 + 1);
        for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
            assembly_index.emplace(program.assemblies[i].tag, i);
        }
        std::vector<std::vector<ast::Method>> grouped(
            program.assemblies.size());
        std::vector<ast::Method> orphans;
        for (ast::Method& method : program.methods) {
            const auto found = assembly_index.find(method.owner);
            if (found == assembly_index.end()) {
                orphans.push_back(std::move(method));
            } else {
                grouped[found->second].push_back(std::move(method));
            }
        }
        std::vector<ast::Method> ordered;
        ordered.reserve(program.methods.size());
        for (std::size_t i = 0; i < grouped.size(); ++i) {
            const std::uint32_t begin =
                static_cast<std::uint32_t>(ordered.size());
            for (ast::Method& method : grouped[i]) {
                ordered.push_back(std::move(method));
            }
            program.assemblies[i].methods = {
                begin, static_cast<std::uint32_t>(ordered.size()) - begin};
        }
        for (ast::Method& method : orphans) {
            ordered.push_back(std::move(method));
        }
        program.methods = std::move(ordered);
    }

    // ---- 变量表：删除模块实现变量，保留声明/工程自身变量 ----
    std::vector<bool> keep(program.vars.size(), true);
    for (std::size_t i = 0; i < program.vars.size(); ++i) {
        const std::uint32_t tag = program.vars[i].tag;
        if (preserved.find(tag) != preserved.end() &&
            is_module_variable_space(tag)) {
            keep[i] = false;
        }
    }
    const auto mark_range = [&keep, &program](ast::Range range) {
        for (std::uint32_t i = 0; i < range.count; ++i) {
            const std::size_t index = range.begin + i;
            if (index < keep.size()) keep[index] = true;
        }
    };
    for (const ast::Method& method : program.methods) {
        mark_range(method.params);
        mark_range(method.locals);
    }
    for (const ast::DllDecl& dll : program.dlls) mark_range(dll.params);
    for (const ast::TypeDecl& type : program.types) mark_range(type.members);
    for (const ast::Assembly& assembly : program.assemblies) {
        mark_range(assembly.members);
    }
    // 全局：工程自身全局全部保留；模块全局只保留公开声明。
    std::uint32_t first_global = 0;
    std::uint32_t global_count = 0;
    for (std::uint32_t i = 0; i < program.globals.count; ++i) {
        const std::size_t index = program.globals.begin + i;
        if (index >= program.vars.size()) break;
        const std::uint32_t tag = program.vars[index].tag;
        const bool module_global =
            preserved.find(tag) != preserved.end() && (tag >> 24) == 0x05u;
        if (!module_global) {
            keep[index] = true;
            ++global_count;
            if (global_count == 1) first_global = static_cast<std::uint32_t>(index);
            continue;
        }
        if (declared_globals.find(tag) != declared_globals.end()) {
            keep[index] = true;
            ++global_count;
            ++stats.globals_kept;
            if (global_count == 1) {
                first_global = static_cast<std::uint32_t>(index);
            }
        } else {
            keep[index] = false;
            ++stats.globals_dropped;
        }
    }
    std::vector<std::uint32_t> var_map(program.vars.size(), 0);
    std::vector<ast::VarDecl> vars;
    vars.reserve(program.vars.size());
    for (std::size_t i = 0; i < program.vars.size(); ++i) {
        if (!keep[i]) continue;
        var_map[i] = static_cast<std::uint32_t>(vars.size());
        vars.push_back(std::move(program.vars[i]));
    }
    program.vars = std::move(vars);
    const auto remap_range = [&var_map, &keep](ast::Range& range) {
        if (range.count == 0) {
            range = {0, 0};  // 空区间也归零，writer 要求 begin 不越过变量表。
            return;
        }
        if (range.begin >= var_map.size()) {
            range = {0, 0};
            return;
        }
        const std::uint32_t old_begin = range.begin;
        const std::uint32_t old_count = range.count;
        // 引用范围在收集 keep 时已整体保留，因此新下标连续；这里只需防御
        // 越界/非法输入。
        for (std::uint32_t i = 0; i < old_count; ++i) {
            const std::size_t index = old_begin + i;
            if (index >= keep.size() || !keep[index]) {
                range = {0, 0};
                return;
            }
        }
        range.begin = var_map[old_begin];
        range.count = old_count;
    };
    for (ast::Method& method : program.methods) {
        remap_range(method.params);
        remap_range(method.locals);
    }
    for (ast::DllDecl& dll : program.dlls) remap_range(dll.params);
    for (ast::TypeDecl& type : program.types) remap_range(type.members);
    for (ast::Assembly& assembly : program.assemblies) {
        remap_range(assembly.members);
    }
    if (first_global < var_map.size() && global_count != 0) {
        program.globals = {var_map[first_global], global_count};
    } else if (global_count == 0) {
        program.globals = {0, 0};
    }
    // 模块公开声明不携带模块源文件位置：ECL 消费者 `.e` 的声明变量 loc
    // 为空，文本/tagmap 不必引用模块源码路径。
    const auto clear_range_locs = [&program](ast::Range range) {
        for (std::uint32_t i = 0; i < range.count; ++i) {
            const std::size_t index = range.begin + i;
            if (index < program.vars.size()) program.vars[index].loc = {};
        }
    };
    for (const ast::Method& method : program.methods) {
        if (declared_methods.find(method.tag) != declared_methods.end()) {
            clear_range_locs(method.params);
        }
    }
    for (const ast::DllDecl& dll : program.dlls) {
        if (declared_dlls.find(dll.tag) != declared_dlls.end()) {
            clear_range_locs(dll.params);
        }
    }
    for (const ast::TypeDecl& type : program.types) {
        if (declared_types.find(type.tag) != declared_types.end()) {
            clear_range_locs(type.members);
        }
    }
    for (std::uint32_t i = 0; i < program.globals.count; ++i) {
        const std::size_t index = program.globals.begin + i;
        if (index >= program.vars.size()) break;
        const std::uint32_t tag = program.vars[index].tag;
        if (declared_globals.find(tag) != declared_globals.end()) {
            program.vars[index].loc = {};
        }
    }
    stats.variables_after = program.vars.size();
    return stats;
}

}  // namespace ecxx::bind
