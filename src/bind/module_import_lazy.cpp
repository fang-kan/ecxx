// ecxx — 模块导入：惰性闭包/活性图/惰性方法体解析
#include "bind/module_import_internal.h"

namespace ecxx::bind {
namespace module_import_detail {


// 方法体里引用到的用户方法/子程序指针 TAG（模块内部 TAG 空间）。调用图
// BFS 只按 TAG 建边：支持库命令是 RefKind::Lib/Core，不计入。
void collect_method_refs(const ast::Program& program, ast::StmtId body,
                         std::vector<std::uint32_t>& out) {
    if (body == 0) return;
    const auto note_ref = [&program, &out](ast::RefId id) {
        const ast::Ref* ref = ast::ref_at(program, id);
        if (ref == nullptr || ref->tag == 0) return;
        if (ref->lib != kLibUser) return;
        if (ref->kind != ast::RefKind::Method &&
            ref->kind != ast::RefKind::SubPtr) {
            return;
        }
        out.push_back(ref->tag);
    };
    std::function<void(ast::StmtId, int)> walk_stmt;
    std::function<void(ast::ExprId, int)> walk_expr;
    walk_expr = [&](ast::ExprId id, int depth) {
        if (id == 0 || depth > 512) return;
        const ast::Expr* expr = ast::expr_at(program, id);
        if (expr == nullptr) return;
        note_ref(expr->ref);
        if (expr->expr_a != 0) walk_expr(expr->expr_a, depth + 1);
        if (expr->expr_b != 0) walk_expr(expr->expr_b, depth + 1);
        ast::for_each_expr_child_node(
            program, *expr, [&](ast::ChildNodeKind, std::uint32_t child) {
                walk_expr(child, depth + 1);
            });
    };
    walk_stmt = [&](ast::StmtId id, int depth) {
        if (id == 0 || depth > 512) return;
        const ast::Stmt* stmt = ast::stmt_at(program, id);
        if (stmt == nullptr) return;
        note_ref(stmt->ref);
        ast::for_each_stmt_expr_child(*stmt, [&](ast::ExprId child) {
            walk_expr(child, depth + 1);
        });
        ast::for_each_stmt_child_node(
            program, *stmt, [&](ast::ChildNodeKind kind, std::uint32_t child) {
                if (kind == ast::ChildNodeKind::Stmt) {
                    walk_stmt(child, depth + 1);
                } else {
                    walk_expr(child, depth + 1);
                }
            });
    };
    walk_stmt(body, 0);
}


PrivateClassClosure compute_private_class_closure(
    const ast::Program& module,
    const std::unordered_set<std::uint32_t>& imported_methods,
    const std::unordered_set<std::uint32_t>& roots,
    const std::unordered_set<std::uint32_t>& forced_methods,
    bool clone_filled_roots, bool override_chain,
    std::size_t* override_added,
    std::unordered_set<std::uint32_t>* virtual_named_methods,
    const std::unordered_map<std::uint32_t, std::size_t>& assembly_by_old,
    const std::vector<MergedAssembly>& assemblies,
    std::unordered_map<std::uint32_t, ModuleUiMethodKind>* ui_kind_cache,
    const ModuleLiveGraph* graph) {
    PrivateClassClosure closure;
    // R15-10：活性图已按模块方法表建立 TAG/owner 索引，直接复用；只有
    // 未开惰性 body parse 时才需要在这里重建（原先每模块都扫全部方法）。
    std::unordered_map<std::uint32_t, const ast::Method*> method_by_tag;
    std::unordered_map<std::uint32_t, std::vector<const ast::Method*>>
        methods_by_owner;
    const bool shared_indexes = graph != nullptr && graph->active() &&
                                !graph->by_tag.empty();
    if (!shared_indexes) {
        method_by_tag.reserve(module.methods.size());
        methods_by_owner.reserve(assemblies.size() * 2 + 1);
        for (const ast::Method& method : module.methods) {
            method_by_tag.emplace(method.tag, &method);
            methods_by_owner[method.owner].push_back(&method);
        }
    }
    const auto find_method = [&](std::uint32_t tag) -> const ast::Method* {
        if (shared_indexes) {
            const auto found = graph->by_tag.find(tag);
            if (found == graph->by_tag.end() || found->second.empty()) {
                return nullptr;
            }
            return &module.methods[found->second.front()];
        }
        const auto found = method_by_tag.find(tag);
        return found == method_by_tag.end() ? nullptr : found->second;
    };
    const auto methods_of_owner =
        [&](std::uint32_t owner) -> std::vector<const ast::Method*> {
        std::vector<const ast::Method*> out;
        if (shared_indexes) {
            const auto found = graph->by_owner.find(owner);
            if (found == graph->by_owner.end()) return out;
            out.reserve(found->second.size());
            for (const std::uint32_t index : found->second) {
                out.push_back(&module.methods[index]);
            }
            return out;
        }
        const auto found = methods_by_owner.find(owner);
        if (found != methods_by_owner.end()) out = found->second;
        return out;
    };
    const auto assembly_at = [&assembly_by_old, &assemblies](
                                 std::uint32_t old_tag)
        -> const MergedAssembly* {
        const auto found = assembly_by_old.find(old_tag);
        if (found == assembly_by_old.end()) return nullptr;
        return &assemblies[found->second];
    };
    const auto is_private_class = [&](std::uint32_t old_tag) {
        const MergedAssembly* assembly = assembly_at(old_tag);
        return assembly != nullptr && assembly->skip &&
               (assembly->source->tag >> 24) == 0x49u;
    };
    // 类成员若是支持库对象类型（高 16 位 = 库下标），其初始化/构造依赖
    // 库对象生命周期命令；模块里的 `_初始化` 常常只是 19B 声明桩，直接
    // 克隆“以该成员为接收者的库命令”（如字典类的 创建）会在运行期对未
    // 构造的对象调用命令，导致堆损坏/访问冲突。这类方法保持悬空 stub，
    // 不进入闭包（ECL 侧这些类多由 EPK/运行期提供完整实现）。
    std::unordered_map<std::uint32_t, std::unordered_set<std::uint32_t>>
        unsafe_members;
    for (const MergedAssembly& assembly : assemblies) {
        if ((assembly.source->tag >> 24) != 0x49u) continue;
        const ast::Assembly& source = *assembly.source;
        for (std::uint32_t i = 0; i < source.members.count; ++i) {
            const std::size_t index = source.members.begin + i;
            if (index >= module.vars.size()) break;
            const ast::VarDecl& member = module.vars[index];
            const std::uint32_t bare = member.type & ~kTypeArrayFlag;
            const std::uint32_t high = (bare >> 16) & 0xFFFFu;
            const std::uint32_t low = bare & 0xFFFFu;
            const bool support_object =
                high >= 1u && high <= 0x100u && low != 0 &&
                !(high == 1u && bare == 0x00010001u);
            if (support_object) {
                unsafe_members[assembly.source->tag].insert(member.tag);
            }
        }
    }
    const auto unsafe_receiver = [&module, &unsafe_members](
                                     std::uint32_t expr_id,
                                     std::uint32_t owner) {
        if (expr_id == 0) return false;
        const auto found = unsafe_members.find(owner);
        if (found == unsafe_members.end()) return false;
        const ast::Expr* expr = ast::expr_at(module, expr_id);
        if (expr == nullptr || expr->kind != ast::ExprKind::RefExpr) {
            return false;
        }
        const ast::Ref* ref = ast::ref_at(module, expr->ref);
        return ref != nullptr && ref->kind == ast::RefKind::Variable &&
               found->second.find(ref->tag) != found->second.end();
    };
    const auto method_uses_unsafe_member = [&](const ast::Method& method,
                                               std::uint32_t owner) {
        if (unsafe_members.find(owner) == unsafe_members.end()) return false;
        bool found = false;
        std::function<void(ast::ExprId, int)> walk_expr;
        std::function<void(ast::StmtId, int)> walk_stmt;
        walk_expr = [&](ast::ExprId id, int depth) {
            if (found || id == 0 || depth > 128) return;
            const ast::Expr* expr = ast::expr_at(module, id);
            if (expr == nullptr) return;
            const ast::Ref* ref = ast::ref_at(module, expr->ref);
            if (ref != nullptr && expr->kind == ast::ExprKind::CallExpr &&
                (ref->kind == ast::RefKind::Lib ||
                 ref->kind == ast::RefKind::Core)) {
                if (unsafe_receiver(expr->expr_a, owner)) found = true;
                if (!found && expr->expr_a == 0 && expr->kids.count > 0 &&
                    expr->extra != 0) {
                    const ast::NodeExtra* extra =
                        ast::extra_at(module, expr->extra);
                    if (extra != nullptr &&
                        static_cast<ast::MemberStyle>(extra->member_style) ==
                            ast::MemberStyle::Dot &&
                        expr->kids.begin <
                            module.arena.expr_children.size()) {
                        found = unsafe_receiver(
                            module.arena.expr_children[expr->kids.begin],
                            owner);
                    }
                }
            }
            if (found) return;
            if (expr->expr_a) walk_expr(expr->expr_a, depth + 1);
            if (expr->expr_b) walk_expr(expr->expr_b, depth + 1);
            ast::for_each_expr_child_node(
                module, *expr, [&](ast::ChildNodeKind, std::uint32_t child) {
                    walk_expr(child, depth + 1);
                });
        };
        walk_stmt = [&](ast::StmtId id, int depth) {
            if (found || id == 0 || depth > 128) return;
            const ast::Stmt* stmt = ast::stmt_at(module, id);
            if (stmt == nullptr) return;
            const ast::Ref* ref = ast::ref_at(module, stmt->ref);
            if (ref != nullptr && stmt->kind == ast::StmtKind::CallStmt &&
                (ref->kind == ast::RefKind::Lib ||
                 ref->kind == ast::RefKind::Core)) {
                found = unsafe_receiver(stmt->expr_a, owner);
            }
            ast::for_each_stmt_expr_child(*stmt, [&](ast::ExprId child) {
                walk_expr(child, depth + 1);
            });
            ast::for_each_stmt_child_node(
                module, *stmt,
                [&](ast::ChildNodeKind kind, std::uint32_t child) {
                    if (kind == ast::ChildNodeKind::Stmt) {
                        walk_stmt(child, depth + 1);
                    } else {
                        walk_expr(child, depth + 1);
                    }
                });
        };
        walk_stmt(method.body, 0);
        return found;
    };
    // 类级构造证明（P1a）：支持库对象成员本身不可怕，危险的是“对尚未
    // 构造的对象调用库命令”。原判据只看方法体是否引用成员，连类的
    // 初始化/创建方法（WinHttpR.__Create、zyJsonValue.创建）也被拒绝。
    // 这里按类判断是否存在可导入的构造路径：
    //   * `_初始化` / `创建` / `__Create` 且有真实实现体；
    //   * 其（传递）调用链中确有以该成员为接收者的库命令/赋值形态。
    // 命中后本类所有方法可克隆（先构造后使用的责任在调用方，与 ECL
    // 一致）；没有构造证明的类（如 `_初始化` 为 19B 且无显式 `创建`）
    // 仍保持原有拒绝。
    const auto method_is_constructor_name = [](std::string_view name) {
        return name == "_初始化" || name == "创建" || name == "__Create";
    };
    std::unordered_map<std::uint32_t, bool> construction_cache;
    const auto class_has_construction = [&](std::uint32_t owner) {
        const auto cached = construction_cache.find(owner);
        if (cached != construction_cache.end()) return cached->second;
        bool result = false;
        std::vector<const ast::Method*> work;
        std::unordered_set<std::uint32_t> visited;
        for (const ast::Method* method : methods_of_owner(owner)) {
            if (method == nullptr || method->tag == 0) continue;
            if (!method_is_constructor_name(
                    ast::string_at(module, method->name))) {
                continue;
            }
            if (!method_has_implementation(module, *method)) continue;
            work.push_back(method);
        }
        for (std::size_t i = 0; i < work.size() && !result; ++i) {
            const ast::Method* method = work[i];
            if (!visited.insert(method->tag).second) continue;
            if (method_uses_unsafe_member(*method, owner)) {
                result = true;
                break;
            }
            std::vector<std::uint32_t> callees;
            collect_method_refs(module, method->body, callees);
            for (const std::uint32_t callee : callees) {
                const ast::Method* found = find_method(callee);
                if (found != nullptr) work.push_back(found);
            }
        }
        construction_cache.emplace(owner, result);
        return result;
    };
    ModuleUiScanInfo ui_scan;
    std::unordered_set<std::uint32_t> module_const_tags;
    std::unordered_map<std::uint32_t, std::uint32_t> module_var_types;
    if (module_fill_enabled()) {
        module_const_tags.reserve(module.consts.size() * 2 + 1);
        for (const ast::ConstDecl& decl : module.consts) {
            if (decl.tag != 0) module_const_tags.insert(decl.tag);
        }
        module_var_types.reserve(module.vars.size() * 2 + 1);
        for (const ast::VarDecl& decl : module.vars) {
            if (decl.tag != 0) module_var_types.emplace(decl.tag, decl.type);
        }
        ui_scan.constants = &module_const_tags;
        ui_scan.var_types = &module_var_types;
    }
    // 分类结果与 merge 主循环共享（ui_scan 内容等价，见调用点注释）；
    // BFS/类闭包/覆盖链会在每轮重复访问同一方法，命中缓存可省掉整棵
    // AST 递归。
    const auto classify_ui = [&module, &ui_scan, ui_kind_cache](
                                 const ast::Method& method) {
        if (ui_kind_cache != nullptr && method.tag != 0) {
            const auto cached = ui_kind_cache->find(method.tag);
            if (cached != ui_kind_cache->end()) return cached->second;
        }
        const ModuleUiMethodKind kind =
            classify_module_ui_method_impl(module, method, &ui_scan);
        if (ui_kind_cache != nullptr && method.tag != 0) {
            ui_kind_cache->emplace(method.tag, kind);
        }
        return kind;
    };
    const auto cloneable = [&module, &method_uses_unsafe_member,
                            &unsafe_members, &class_has_construction,
                            &classify_ui](
                               const ast::Method& method) {
        // EPK/声明式模块的 19B 空桩不能当实现克隆；不安全 UI 方法（窗口
        // 程序集/0x52 非载入用法/控件 TAG/不可解析常量/结构选择）克隆后
        // 同样会降级；以未构造支持库对象成员为接收者的库命令在运行期不
        // 安全。三者都不进入闭包。安全 UI 方法可克隆。
        // 支持库对象成员：类有构造证明（初始化/创建方法真实实现并触及
        // 成员）时放行，否则维持方法级 unsafe-member 拒绝。
        const ModuleUiMethodKind ui = classify_ui(method);
        bool unsafe_member = false;
        if (unsafe_members.find(method.owner) != unsafe_members.end()) {
            unsafe_member = !class_has_construction(method.owner) &&
                            method_uses_unsafe_member(method, method.owner);
        }
        return method_has_implementation(module, method) &&
               ui != ModuleUiMethodKind::WindowAssembly &&
               ui != ModuleUiMethodKind::UnsafeWindowRef &&
               ui != ModuleUiMethodKind::UnsafeControlRef &&
               ui != ModuleUiMethodKind::UnsafeUnresolvedConst &&
               ui != ModuleUiMethodKind::UnsafeStructChoose &&
               !unsafe_member;
    };

    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> edge_cache;
    const auto callees = [&](std::uint32_t tag) -> const std::vector<std::uint32_t>& {
        const auto cached = edge_cache.find(tag);
        if (cached != edge_cache.end()) return cached->second;
        std::vector<std::uint32_t> edges;
        const ast::Method* method = find_method(tag);
        if (method != nullptr) {
            // R15-10：body 闭包已记录该方法的调用边时直接复用，免掉
            // collect_method_refs 的整棵方法体遍历。
            const auto method_index = static_cast<std::size_t>(
                method - module.methods.data());
            const auto recorded = graph != nullptr && graph->active()
                                      ? graph->calls(method_index)
                                      : std::pair<const std::uint32_t*,
                                                  const std::uint32_t*>{nullptr,
                                                                        nullptr};
            if (recorded.first != nullptr) {
                edges.assign(recorded.first, recorded.second);
            } else {
                collect_method_refs(module, method->body, edges);
            }
            std::sort(edges.begin(), edges.end());
            edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
        }
        return edge_cache.emplace(tag, std::move(edges)).first->second;
    };

    std::vector<std::uint32_t> method_queue;
    std::unordered_set<std::uint32_t> visited;
    const auto enqueue_method = [&](std::uint32_t tag) {
        if (visited.insert(tag).second) {
            method_queue.push_back(tag);
            return true;
        }
        return false;
    };
    std::vector<std::uint32_t> class_queue;
    const auto add_class = [&](std::uint32_t old_tag) {
        if (closure.classes.insert(old_tag).second) {
            class_queue.push_back(old_tag);
        }
    };
    // 签名/成员里的私有类类型码（类实例、类数组成员都需要对象块布局）。
    const auto note_type = [&](std::uint32_t code) {
        const std::uint32_t bare = code & ~kTypeArrayFlag;
        if (bare == 0) return;
        if ((bare >> 24) == 0x49u && is_private_class(bare)) {
            add_class(bare);
        }
    };
    const auto note_method_signature_types = [&](const ast::Method& method) {
        note_type(method.ret_type);
        for (std::uint32_t i = 0; i < method.params.count; ++i) {
            const std::size_t index = method.params.begin + i;
            if (index < module.vars.size()) note_type(module.vars[index].type);
        }
        for (std::uint32_t i = 0; i < method.locals.count; ++i) {
            const std::size_t index = method.locals.begin + i;
            if (index < module.vars.size()) note_type(module.vars[index].type);
        }
    };

    for (const std::uint32_t root : roots) {
        if (find_method(root) != nullptr) {
            enqueue_method(root);
        }
    }
    // 方法级别名强制集：消费者声明桩命中的私有类实现即使不是调用图
    // 可达节点也要克隆到私有类（桩引用会重定向到克隆 TAG）。强制集
    // 同样必须过 cloneable：19B/EPK 声明桩与窗口对象方法不能当实现。
    for (const std::uint32_t forced : forced_methods) {
        const ast::Method* found = find_method(forced);
        if (found == nullptr) continue;
        if (!cloneable(*found)) continue;
        if (!is_private_class(found->owner)) continue;
        if (closure.methods.insert(forced).second) {
            note_method_signature_types(*found);
            add_class(found->owner);
            enqueue_method(forced);
        }
    }
    // 复用消费者类（IDE 已声明类名/方法壳）的模块基类：消费者 `.e` 的类
    // 声明不记录模块私有基类，若只克隆派生类方法，类方法里的隐式 self
    // 调用会因 current_class 不 derived_from 目标类而集体降级。基类必须
    // 进入闭包（布局 + 构造/析构 + 被调方法）。
    for (const MergedAssembly& assembly : assemblies) {
        if (!assembly.reuse_consumer) continue;
        if ((assembly.source->tag >> 24) != 0x49u) continue;
        const std::uint32_t base = assembly.source->base;
        if (base != 0 && base != 0xFFFFFFFFu && is_private_class(base)) {
            add_class(base);
        }
    }
    // 虚方法覆盖链分组：(类继承树, 方法名, 签名)。模块类彼此共享同一
    // 0x49 空间；签名用返回类型 + 形参类型/数组标志/维数构造，不含
    // `_初始化/_销毁`（生命周期单独处理）。组内任一方法被克隆或填充时，
    // 组内已进入布局（closure.classes）的私有类方法一并入队，保证
    // most-derived 覆盖与基类虚目标都存在。
    struct OverrideGroup {
        std::vector<const ast::Method*> members;
    };
    std::vector<OverrideGroup> override_groups;
    std::unordered_map<std::string, std::size_t> override_group_index;
    // 类继承关系（模块 old TAG）：覆盖链只在同一继承树内的祖先/派生
    // 之间扩展，避免把不相关类的同名方法误并入。
    std::unordered_map<std::uint32_t, std::uint32_t> class_parent;
    class_parent.reserve(assemblies.size());
    for (const MergedAssembly& assembly : assemblies) {
        if ((assembly.source->tag >> 24) != 0x49u) continue;
        const std::uint32_t base = assembly.source->base;
        class_parent[assembly.source->tag] =
            (base == 0 || base == 0xFFFFFFFFu) ? 0u : base;
    }
    const auto class_ancestor_of = [&class_parent](
                                       std::uint32_t ancestor,
                                       std::uint32_t derived) {
        std::uint32_t current = derived;
        for (int depth = 0; current != 0 && depth < 64; ++depth) {
            if (current == ancestor) return true;
            const auto parent = class_parent.find(current);
            current = parent == class_parent.end() ? 0u : parent->second;
        }
        return false;
    };
    const auto class_related = [&class_ancestor_of](std::uint32_t left,
                                                    std::uint32_t right) {
        return left == right || class_ancestor_of(left, right) ||
               class_ancestor_of(right, left);
    };
    if (override_chain) {
        override_groups.reserve(module.methods.size() / 8 + 1);
        for (const ast::Method& method : module.methods) {
            if ((method.owner >> 24) != 0x49u) continue;
            if (assembly_by_old.find(method.owner) == assembly_by_old.end()) {
                continue;
            }
            const std::string name(ast::string_at(module, method.name));
            if (name.empty() || name == "_初始化" || name == "_销毁") {
                continue;
            }
            // 继承树根 TAG 进入分组键：不同继承树的同名同签名方法不并组。
            std::uint32_t root = method.owner;
            for (int depth = 0; depth < 64; ++depth) {
                const auto parent = class_parent.find(root);
                if (parent == class_parent.end() || parent->second == 0) {
                    break;
                }
                root = parent->second;
            }
            std::string key = std::to_string(root);
            key += '|';
            key += name;
            key += '|';
            key += std::to_string(method.ret_type);
            for (std::uint32_t i = 0; i < method.params.count; ++i) {
                const std::size_t index = method.params.begin + i;
                if (index >= module.vars.size()) break;
                const ast::VarDecl& param = module.vars[index];
                key += '|';
                key += std::to_string(param.type);
                key += ',';
                key += std::to_string(param.dims);
                key += ',';
                key += std::to_string(param.flags);
            }
            const auto inserted = override_group_index.emplace(
                std::move(key), override_groups.size());
            if (inserted.second) override_groups.push_back(OverrideGroup{});
            override_groups[inserted.first->second].members.push_back(&method);
        }
    }

    // CLASS-MODEL 2b-1：进入 vtable 的私有类必须克隆“全部方法声明序”
    // （ECL 基类槽包含消费者未声明/未调用的方法）。每轮闭包收敛后，对
    // closure.classes 中尚未强制展开的私有类补入全部 cloneable 方法，
    // 再跑一轮 BFS；cloneable=false 的方法留占位槽（tag=0）。
    const bool force_vtable_methods = class_model_vtable_enabled();
    std::unordered_set<std::uint32_t> force_expanded;
    for (;;) {
    bool changed = true;
    while (changed) {
        changed = false;
        // 方法 BFS：命中私有类方法才克隆并继续穿透；已导入方法只作为
        // 继续寻找私有类的中间节点，不再重复克隆。
        for (std::size_t qi = 0; qi < method_queue.size(); ++qi) {
            const std::uint32_t tag = method_queue[qi];
            const ast::Method* self = find_method(tag);
            if (self == nullptr) continue;
            // 私有类方法被选中后，方法签名里的类类型也要布局。
            if (closure.methods.find(tag) != closure.methods.end()) {
                note_method_signature_types(*self);
            }
            for (const std::uint32_t callee : callees(tag)) {
                const ast::Method* found = find_method(callee);
                if (found == nullptr) continue;
                if (!cloneable(*found)) continue;
                const std::uint32_t owner = found->owner;
                if (is_private_class(owner)) {
                    // visited 只表示“已遍历”，不等于“已克隆”。填充根在
                    // 入队时已进 visited，被克隆方法再次调用时仍必须登记
                    // 为克隆，否则调用点指向消费者桩而克隆类缺少实现。
                    // 回退档（别名关闭）保持旧语义：填充根不重复克隆。
                    if (!clone_filled_roots &&
                        roots.find(callee) != roots.end()) {
                        continue;
                    }
                    if (closure.methods.insert(callee).second) {
                        note_method_signature_types(*found);
                        add_class(owner);
                        changed = true;
                    }
                    if (enqueue_method(callee)) changed = true;
                } else if (imported_methods.find(callee) !=
                           imported_methods.end()) {
                    if (enqueue_method(callee)) changed = true;
                }
            }
        }
        // 类闭包：基类、构造/析构、成员类型。
        for (std::size_t ci = 0; ci < class_queue.size(); ++ci) {
            const std::uint32_t old_tag = class_queue[ci];
            const MergedAssembly* assembly = assembly_at(old_tag);
            if (assembly == nullptr) continue;
            const ast::Assembly& source = *assembly->source;
            const std::uint32_t base = source.base;
            if (base != 0 && base != 0xFFFFFFFFu && is_private_class(base)) {
                add_class(base);
            }
            for (std::uint32_t i = 0; i < source.members.count; ++i) {
                const std::size_t index = source.members.begin + i;
                if (index < module.vars.size()) {
                    note_type(module.vars[index].type);
                }
            }
            // 构造/析构由 data_layout 按名字在类方法区间内查找。
            const std::vector<const ast::Method*> methods =
                methods_of_owner(old_tag);
            if (!methods.empty()) {
                for (const ast::Method* method : methods) {
                    const std::string name(ast::string_at(module, method->name));
                    if (name != "_初始化" && name != "_销毁") continue;
                    if (!cloneable(*method)) continue;
                    if (!closure.methods.insert(method->tag).second) continue;
                    note_method_signature_types(*method);
                    enqueue_method(method->tag);
                    changed = true;
                }
            }
        }
        // 覆盖链扩展：组内任一方法已被克隆/填充，且组内私有类已进入
        // 布局，则把该私有类方法克隆入队（可再触发一轮 BFS/类闭包）。
        if (override_chain) {
            for (const OverrideGroup& group : override_groups) {
                // 组内被克隆/填充的方法 owner（同继承树内的触发点）。
                std::vector<std::uint32_t> triggered_owners;
                for (const ast::Method* member : group.members) {
                    if (closure.methods.find(member->tag) !=
                            closure.methods.end() ||
                        roots.find(member->tag) != roots.end()) {
                        if (triggered_owners.empty() ||
                            triggered_owners.back() != member->owner) {
                            triggered_owners.push_back(member->owner);
                        }
                    }
                }
                if (triggered_owners.empty()) continue;
                for (const ast::Method* member : group.members) {
                    if (!is_private_class(member->owner)) continue;
                    if (closure.classes.find(member->owner) ==
                        closure.classes.end()) {
                        continue;
                    }
                    bool related = false;
                    for (const std::uint32_t owner : triggered_owners) {
                        if (class_related(owner, member->owner)) {
                            related = true;
                            break;
                        }
                    }
                    if (!related) continue;
                    if (!cloneable(*member)) continue;
                    // 覆盖组方法必须保留原方法名：data_layout 的
                    // virtual_methods 以名字为键，改内部名会让虚分派匹配
                    // 不到派生覆盖。bind 按 TAG 把导入内部方法从名字索引
                    // 排除，保留原名不会进入消费者可见集。
                    if (virtual_named_methods != nullptr) {
                        virtual_named_methods->insert(member->tag);
                    }
                    if (!closure.methods.insert(member->tag).second) {
                        continue;
                    }
                    note_method_signature_types(*member);
                    enqueue_method(member->tag);
                    add_class(member->owner);
                    changed = true;
                    if (override_added != nullptr) ++*override_added;
                }
            }
        }
    }
    if (!force_vtable_methods) break;
    bool forced_any = false;
    const std::vector<std::uint32_t> classes(closure.classes.begin(),
                                             closure.classes.end());
    for (const std::uint32_t old_tag : classes) {
        if (!force_expanded.insert(old_tag).second) continue;
        if (!is_private_class(old_tag)) continue;
        const std::vector<const ast::Method*> owned =
            methods_of_owner(old_tag);
        if (owned.empty()) continue;
        for (const ast::Method* method : owned) {
            if (!cloneable(*method)) continue;
            if (!closure.methods.insert(method->tag).second) continue;
            note_method_signature_types(*method);
            enqueue_method(method->tag);
            add_class(old_tag);
            forced_any = true;
        }
    }
    if (!forced_any) break;
    }
    // C20-6 门禁诊断：闭包选中的方法必须已经解析出 body。惰性解析收窄后
    // 若某“有实现”的私有类方法仍被闭包选中却 body==0，克隆会得到空实现，
    // 属于漏解析（必须视为 A/B 失败并回退开关）。正常应为 0。
    std::size_t closure_unparsed = 0;
    for (const std::uint32_t tag : closure.methods) {
        const ast::Method* method = find_method(tag);
        if (method == nullptr) continue;
        if (method->body == 0 && method_has_implementation(module, *method)) {
            ++closure_unparsed;
        }
    }
    if (closure_unparsed != 0) {
        std::fprintf(stderr,
                     "closure-guard: unparsed=%zu closure_methods=%zu\n",
                     closure_unparsed, closure.methods.size());
    } else if (stage_trace_enabled()) {
        std::fprintf(stderr,
                     "stage-trace: closure-guard unparsed=0 methods=%zu\n",
                     closure.methods.size());
    }
    return closure;
}



// R15-9：按活性闭包惰性解析模块方法体。
//
// 活根（相对模块旧 TAG）：
//   * 消费者**实际引用**的声明桩（stub TAG 出现在消费者引用/类型码里）
//     → 按名字匹配的模块实现；
//   * 模块窗口事件（0x0A / 条目扩展数据里的方法 TAG）；
//   * 窗口程序集（0x19）全部方法（运行期按事件表/名字调用）；
//   * 体里出现模块窗口对象 TAG（0x52 空间、资源段窗口/控件 TAG）的方法：
//     静态 `载入(窗口)` 决定 exe 的 eform 嵌入集合与运行期窗口事件绑定，
//     即使该方法本身不可达也必须保留其窗口引用（与 R15-5 prune 口径一致）；
//   * 消费者按 0x0C 声明过的模块类（按规范化类名匹配）→ 整类方法。
//
// 闭包扩展：活方法体的本地方法调用（lib=kLibUser 的 Method/SubPtr）、
// 签名/表达式类型码里的类（整类）/结构（成员类型递归）、方法 owner 类
// （整类）、基类链、类成员类型。
//
// 保守回退：模块里出现动态类方法取址 helper（`取类方法地址` 等）时，
// 整模块按“可能被动态取址”处理，解析全部 body 并保留全部类。任何解析
// 失败都会退化为解析全部 body，绝不静默丢活方法。
void parse_lazy_module_bodies(
    ast::Program& module, const model::ProgramSegment& program,
    const model::ResourceSegment* resource,
    const ConsumerDeclarations& declarations,
    const std::unordered_set<std::uint32_t>& consumer_tags,
    const std::unordered_set<std::uint32_t>& consumer_symbol_tags,
    const std::unordered_set<std::string>& consumer_names,
    const std::vector<model::EventRecord>& module_events,
    std::size_t module_index, ModuleLiveGraph* graph,
    const ReleaseTrimLookup* release_trim,
    std::uint32_t module_startup_tag,
    ImportSplitTimings* split_timings) {
    const std::size_t count = module.methods.size();
    if (count == 0) return;
    const auto parse_start = std::chrono::steady_clock::now();
    // 批 49：body 解析与 BFS 扫描分开计时（旧 `bfs=` 把两者混在一起）。
    double body_parse_ms = 0;
    const auto t_index_start = parse_start;
    if (graph != nullptr) {
        graph->method_count = count;
        graph->call_begin.assign(count, ModuleLiveGraph::kNoSpan);
        graph->call_end.assign(count, ModuleLiveGraph::kNoSpan);
        graph->method_begin.assign(count, ModuleLiveGraph::kNoSpan);
        graph->method_end.assign(count, ModuleLiveGraph::kNoSpan);
        graph->call_tags.reserve(count / 4 + 16);
        graph->method_tags.reserve(count / 4 + 16);
    }
    std::vector<std::uint8_t> parsed(count, 0);
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> by_tag;
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> by_owner;
    by_tag.reserve(count * 2 + 1);
    by_owner.reserve(module.assemblies.size() * 2 + 1);
    for (std::size_t i = 0; i < count; ++i) {
        const ast::Method& method = module.methods[i];
        if (method.tag != 0) by_tag[method.tag].push_back(
            static_cast<std::uint32_t>(i));
        if (method.owner != 0) by_owner[method.owner].push_back(
            static_cast<std::uint32_t>(i));
    }
    // 0x49 类程序集：基类/成员区间；规范化类名 → 消费者声明匹配。
    struct ClassInfo {
        std::uint32_t base = 0;
        Range members;
    };
    std::unordered_map<std::uint32_t, ClassInfo> classes;
    std::unordered_map<std::string, std::uint32_t> class_by_norm_name;
    for (const ast::Assembly& assembly : module.assemblies) {
        if ((assembly.tag >> 24) != 0x49u) continue;
        classes.emplace(assembly.tag,
                        ClassInfo{assembly.base, assembly.members});
        const std::string norm(
            normalized_name(ast::string_at(module, assembly.name)));
        if (!norm.empty()) class_by_norm_name.emplace(norm, assembly.tag);
    }
    std::unordered_map<std::uint32_t, const ast::TypeDecl*> type_by_tag;
    type_by_tag.reserve(module.types.size() * 2 + 1);
    for (const ast::TypeDecl& type : module.types) {
        if (type.tag != 0) type_by_tag.emplace(type.tag, &type);
    }
    // 模块窗口对象/控件 TAG：用于保守识别“静态载入(窗口X)”方法。
    std::unordered_set<std::uint32_t> window_tags;
    // R15-10：按最高字节分组，用 memchr（SIMD）定位候选再验证 4 字节，
    // 替代逐字节查表（client 31 模块合计约 2,400 万字节）。多最高字节时
    // 退回低 16 位前缀表。
    std::array<std::vector<std::uint32_t>, 256> window_by_high;
    bool window_multi_high = false;
    std::vector<std::uint8_t> window_prefix16;
    if (resource != nullptr) {
        window_tags.reserve(resource->windows.size() * 4 + 16);
        for (const model::WindowHeader& window : resource->windows) {
            if (window.asm_tag != 0) window_tags.insert(window.asm_tag);
            if (window.self_tag != 0) window_tags.insert(window.self_tag);
            for (const std::uint32_t tag : window.control_tags) {
                if (tag != 0) window_tags.insert(tag);
            }
        }
        for (const std::uint32_t tag : window_tags) {
            window_by_high[tag >> 24].push_back(tag);
        }
        std::size_t high_groups = 0;
        for (const auto& group : window_by_high) {
            if (!group.empty()) ++high_groups;
        }
        window_multi_high = high_groups > 1;
        if (window_multi_high) {
            window_prefix16.assign(1u << 16, 0);
            for (const std::uint32_t tag : window_tags) {
                window_prefix16[tag & 0xFFFFu] = 1;
            }
        }
    }
    // 消费者**实际引用**的声明桩（stub TAG 出现在消费者引用/类型码中）。
    // 只按名字播种会误命中大量同名私有类方法（`创建`/`_初始化` 等），
    // 进而把整类拉活；这里同时用形参数与 owner 类名收敛到 match_stub_method
    // 的实际匹配口径（多候选仍全部保留，宁可多解析不可漏）。
    std::unordered_set<std::string_view> consumer_class_norms;
    consumer_class_norms.reserve(declarations.class_assemblies_by_name.size());
    for (const auto& [norm, tags] : declarations.class_assemblies_by_name) {
        (void)tags;
        consumer_class_norms.insert(norm);
    }
    struct LiveStubKey {
        std::string_view name;
        std::uint32_t params = 0;     // 0 = 未记录（不约束）
        std::string_view owner_norm;  // 消费者 owner 规范化名
        // true：消费者 owner 是类程序集（0x49），模块实现必须是同名类方法；
        // false：平坦方法桩，模块实现必须不是类方法。
        bool class_owner = false;
    };
    std::vector<LiveStubKey> live_stubs;
    live_stubs.reserve(declarations.stub_methods.size());
    // R15-10：按名字索引声明桩，避免每个模块方法都对全部桩做线性扫描
    // （模块 #1：14,516 方法 × 数千桩，实测约 90ms）。
    std::unordered_map<std::string_view, std::vector<std::uint32_t>>
        live_stubs_by_name;
    for (const auto& [stub_tag, stub_index] : declarations.stub_methods) {
        if (consumer_symbol_tags.find(stub_tag) ==
            consumer_symbol_tags.end()) {
            continue;
        }
        const auto name = declarations.stub_method_names.find(stub_tag);
        if (name == declarations.stub_method_names.end() ||
            name->second.empty()) {
            continue;
        }
        LiveStubKey key;
        key.name = name->second;
        const auto params = declarations.stub_param_counts.find(stub_index);
        if (params != declarations.stub_param_counts.end()) {
            key.params = params->second;
        }
        const auto owner = declarations.stub_owner_names.find(stub_index);
        if (owner != declarations.stub_owner_names.end()) {
            key.owner_norm = owner->second;
            key.class_owner =
                !owner->second.empty() &&
                consumer_class_norms.find(owner->second) !=
                    consumer_class_norms.end();
        }
        live_stubs_by_name[key.name].push_back(
            static_cast<std::uint32_t>(live_stubs.size()));
        live_stubs.push_back(key);
    }
    // R15-10：消费者名字集合改用 string_view 哈希查找（原先对每个模块
    // 方法线性遍历全部消费者符号名）。string_view 指向 declarations 中
    // 稳定存储的 std::string，导入期只读。
    std::unordered_set<std::string_view> consumer_name_views;
    consumer_name_views.reserve(consumer_names.size() * 2 + 1);
    for (const std::string& name : consumer_names) {
        consumer_name_views.insert(name);
    }
    // 模块类程序集的规范化名（owner 消歧用）。
    std::unordered_map<std::uint32_t, std::string_view> owner_norm_by_tag;
    owner_norm_by_tag.reserve(module.assemblies.size() * 2 + 1);
    for (const ast::Assembly& assembly : module.assemblies) {
        if ((assembly.tag >> 24) != 0x49u) continue;
        const std::string norm(
            normalized_name(ast::string_at(module, assembly.name)));
        const auto inserted = class_by_norm_name.emplace(norm, assembly.tag);
        (void)inserted;
        const auto stored = class_by_norm_name.find(norm);
        if (stored != class_by_norm_name.end()) {
            owner_norm_by_tag.emplace(assembly.tag, stored->first);
        }
    }
    // C19-7/R17-4B：纯同名兜底种子的类门控集合。
    // `expand_always` = 消费者可见（可复用）类 + 其基类链 + 类成员类型 +
    // 方法签名类型里的 0x49 类。这些类要么本身会被整类展开，要么是私有类
    // 闭包（`compute_private_class_closure` 的基类/成员/签名展开 +
    // `force_vtable_methods` 整类克隆）真正需要的祖先/依赖类；若被新的
    // 同名门控挡住，闭包会拿到未解析 body（client 有 3 个私有祖先类 /
    // 30 个方法属这种情况）。命中其中一个方法仍按名入队，随后 BFS 的
    // `live_class` 把它们整类解析，语义与旧宽种子一致。
    //
    // 其余私有类（skip 0x49，类名对消费者不可见）不再因同名入队。
    const bool name_seed_gate = lazy_name_seed_gate_enabled();
    const bool class_stub_fallback_gate =
        lazy_class_stub_fallback_gate_enabled();
    std::unordered_set<std::uint32_t> expand_always;
    if (name_seed_gate || class_stub_fallback_gate) {
        std::vector<std::uint32_t> expand_pending;
        const auto add_expand_class = [&](std::uint32_t tag) {
            if (tag == 0 || tag == 0xFFFFFFFFu) return;
            if ((tag >> 24) != 0x49u) return;
            if (classes.find(tag) == classes.end()) return;
            if (expand_always.insert(tag).second) expand_pending.push_back(tag);
        };
        for (const ast::Assembly& assembly : module.assemblies) {
            if ((assembly.tag >> 24) != 0x49u) continue;
            // 与 merge 的 `declared_tag` / `reuse_consumer` 同口径：IDE
            // 精确 TAG 命中，或规范化类名命中消费者类名表。
            if (declarations.class_assemblies.find(assembly.tag) !=
                declarations.class_assemblies.end()) {
                add_expand_class(assembly.tag);
                continue;
            }
            const auto norm = owner_norm_by_tag.find(assembly.tag);
            if (norm != owner_norm_by_tag.end() && !norm->second.empty() &&
                consumer_class_norms.find(norm->second) !=
                    consumer_class_norms.end()) {
                add_expand_class(assembly.tag);
            }
        }
        // 消费者实际持有的 0x49 符号 TAG（变量/形参/返回类型码）。
        for (const std::uint32_t tag : consumer_symbol_tags) {
            if ((tag >> 24) == 0x49u) add_expand_class(tag);
        }
        // 成员类型 / 签名类型里的类与结构成员递归展开。
        std::unordered_set<std::uint32_t> expand_types;
        std::function<void(std::uint32_t)> add_expand_type =
            [&](std::uint32_t code) {
                const std::uint32_t bare = code & ~kTypeArrayFlag;
                if (bare == 0) return;
                const std::uint32_t space = bare >> 24;
                if (space == 0x49u) {
                    add_expand_class(bare);
                    return;
                }
                if (space != 0x41u) return;
                if (!expand_types.insert(bare).second) return;
                const auto type = type_by_tag.find(bare);
                if (type == type_by_tag.end()) return;
                const ast::TypeDecl& decl = *type->second;
                for (std::uint32_t i = 0; i < decl.members.count; ++i) {
                    const std::size_t index = decl.members.begin + i;
                    if (index < module.vars.size()) {
                        add_expand_type(module.vars[index].type);
                    }
                }
            };
        for (std::size_t i = 0; i < expand_pending.size(); ++i) {
            const std::uint32_t tag = expand_pending[i];
            const ClassInfo& info = classes[tag];
            for (std::uint32_t j = 0; j < info.members.count; ++j) {
                const std::size_t index = info.members.begin + j;
                if (index < module.vars.size()) {
                    add_expand_type(module.vars[index].type);
                }
            }
            if (info.base != 0 && info.base != 0xFFFFFFFFu) {
                add_expand_class(info.base);
            }
            const auto owned = by_owner.find(tag);
            if (owned == by_owner.end()) continue;
            for (const std::uint32_t index : owned->second) {
                const ast::Method& method = module.methods[index];
                add_expand_type(method.ret_type);
                for (std::uint32_t p = 0; p < method.params.count; ++p) {
                    const std::size_t var = method.params.begin + p;
                    if (var < module.vars.size()) {
                        add_expand_type(module.vars[var].type);
                    }
                }
                for (std::uint32_t p = 0; p < method.locals.count; ++p) {
                    const std::size_t var = method.locals.begin + p;
                    if (var < module.vars.size()) {
                        add_expand_type(module.vars[var].type);
                    }
                }
            }
        }
    }
    // 动态类方法取址 helper：整模块回退（该类模块通常很小）。
    bool force_all = false;
    for (const ast::Method& method : module.methods) {
        if (is_dynamic_class_method_helper_name(
                ast::string_at(module, method.name))) {
            force_all = true;
            break;
        }
    }

    const auto t_seed_start = StageClock::now();
    const double index_ms = stage_ms(t_index_start, t_seed_start);
    std::vector<std::uint32_t> queue;
    queue.reserve(count / 2 + 16);
    std::vector<std::uint8_t> queued(count, 0);
    std::unordered_set<std::uint32_t> live_classes;
    std::unordered_set<std::uint32_t> seen_types;
    // R15-10：BFS 扫描单个活方法时记录调用边到 ModuleLiveGraph。
    bool recording = false;
    std::function<void(std::uint32_t)> live_class;
    std::function<void(std::uint32_t)> note_type;
    // 批 48（P2）：已入队但尚未解析的方法（按入队序累积，每轮排序后即为
    // 原实现“升序扫描方法表”的同一 batch；pending 为空 ⇔ 无待解析方法）。
    std::vector<std::uint32_t> pending;
    ModuleBodyWalker walker{module, by_tag, count, queued, queue, pending,
                            note_type, live_class, recording, graph,
                            release_trim};
    const auto add_index = [&walker](std::size_t index) {
        walker.add_index(index);
    };
    const auto add_tag = [&walker](std::uint32_t tag) {
        walker.add_tag(tag);
    };
    std::size_t class_expanded = 0;  // 由整类规则入队的方法数（诊断用）
    live_class = [&](std::uint32_t old_tag) {
        if (old_tag == 0) return;
        if (classes.find(old_tag) == classes.end()) return;
        if (!live_classes.insert(old_tag).second) return;
        // 活类 ⇒ 整类方法解析：vtable 槽序、生命周期与虚覆盖链在类被使用
        // 时都依赖本类全部方法（LinkPlan 的动态取址整类保留同样如此）。
        {
            const auto owned = by_owner.find(old_tag);
            if (owned != by_owner.end()) {
                for (const std::uint32_t index : owned->second) {
                    if (queued[index] == 0) ++class_expanded;
                    add_index(index);
                }
            }
        }
        const ClassInfo& info = classes[old_tag];
        for (std::uint32_t i = 0; i < info.members.count; ++i) {
            const std::size_t index = info.members.begin + i;
            if (index < module.vars.size()) {
                note_type(module.vars[index].type);
            }
        }
        if (info.base != 0 && info.base != 0xFFFFFFFFu) {
            live_class(info.base);
        }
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
        if (!seen_types.insert(bare).second) return;
        const ast::TypeDecl& decl = *type->second;
        for (std::uint32_t i = 0; i < decl.members.count; ++i) {
            const std::size_t index = decl.members.begin + i;
            if (index < module.vars.size()) {
                note_type(module.vars[index].type);
            }
        }
    };

    // R20-R3 A+：expand_always 类整类解析。这些类可能经基类链/成员类型/
    // 方法签名进入私有类闭包，闭包会克隆其全部 cloneable 方法；只把
    // expand_always 当作“同名兜底候选白名单”不足以保证整类 body 已解析。
    if (class_stub_fallback_gate) {
        for (const std::uint32_t tag : expand_always) live_class(tag);
    }
    // B101：模块名称连接复核（ECL_10006/10008）需要派生类全部方法体——
    // 祖先程序集成员引用可能出现在任何方法，且非公开类不进消费者闭包，
    // 惰性活性分析不会解析它们。把“祖先链上有直接成员”的类的所有方法
    // 加入解析队列（只影响这类模块，其余模块仍按闭包解析）。
    {
        for (const auto& [tag, info] : classes) {
            std::uint32_t base = info.base;
            bool has_ancestor_members = false;
            std::size_t guard = 0;
            while (base != 0 && base != 0xFFFFFFFFu &&
                   guard++ <= classes.size()) {
                const auto parent = classes.find(base);
                if (parent == classes.end()) break;
                if (parent->second.members.count != 0) {
                    has_ancestor_members = true;
                    break;
                }
                base = parent->second.base;
            }
            if (!has_ancestor_members) continue;
            const auto owned = by_owner.find(tag);
            if (owned == by_owner.end()) continue;
            for (const std::uint32_t index : owned->second) add_index(index);
        }
    }
    // ---- 活根种子 ----
    std::size_t ui_scan_bytes = 0;
    if (force_all) {
        for (std::size_t i = 0; i < count; ++i) add_index(i);
    }
    // C18-7：模块初始化方法 `_启动子程序` 是 exe 启动桩的调用根，必须
    // 解析其方法体（真实 `.ec` name 为空，由 tail[1] 标识）。
    if (module_startup_tag != 0) {
        add_tag(module_startup_tag);
    } else {
        for (std::size_t i = 0; i < count; ++i) {
            const ast::Method& method = module.methods[i];
            const std::string_view name = ast::string_at(module, method.name);
            if (name == "_启动子程序" || name == "启动子程序") {
                add_index(i);
                continue;
            }
            if (name.empty()) {
                const std::string_view remark =
                    ast::string_at(module, method.remark);
                if (remark == "_-@S<_启动子程序>" ||
                    remark == "_-@S<启动子程序>") {
                    add_index(i);
                }
            }
        }
    }
    std::vector<std::uint8_t> stub_matched(live_stubs.size(), 0);
    for (std::size_t i = 0; i < count; ++i) {
        const ast::Method& method = module.methods[i];
        const std::uint32_t space = method.owner >> 24;
        if (space == 0x19u) {
            add_index(i);  // 窗口程序集整类
            continue;
        }
        const std::string_view name = ast::string_at(module, method.name);
        if ((method.attr & 0x4u) != 0) {
            add_index(i);  // 事件命名方法
            continue;
        }
        if (!name.empty()) {
            bool stub_hit = false;
            std::string_view owner_norm;
            const auto owner = owner_norm_by_tag.find(method.owner);
            if (owner != owner_norm_by_tag.end()) owner_norm = owner->second;
            const auto by_name = live_stubs_by_name.find(name);
            if (by_name != live_stubs_by_name.end()) {
                // 保持原 live_stubs 向量顺序（同名的桩按声明顺序尝试），
                // 命中语义与原线性扫描一致。
                for (const std::uint32_t k : by_name->second) {
                    const LiveStubKey& key = live_stubs[k];
                    if (key.params != 0 &&
                        key.params != method.params.count) {
                        continue;
                    }
                    if (key.class_owner) {
                        // 消费者 owner 是类：模块实现必须是同名类方法。
                        if (owner_norm != key.owner_norm) continue;
                    } else if (space == 0x49u) {
                        // 平坦/窗口声明桩不可能是类方法
                        // （match_stub_method 只按 owner 名消歧，类方法同名
                        // 多实现另走链式匹配）。
                        continue;
                    }
                    stub_matched[k] = 1;
                    stub_hit = true;
                    break;
                }
            }
            // C19-7/R17-4B：纯同名兜底只对 `expand_always` 里的类方法
            // 生效。消费者 0x500 名字是公开 API 名（`创建`/`清除`/`取文本`
            // …），与模块私有类里的同名方法纯属重名，不可能按名指向它们；
            // 私有类由调用边/类型码/基类链等精确种子保留。
            const bool name_seed_allowed =
                !name_seed_gate || space != 0x49u ||
                expand_always.find(method.owner) != expand_always.end();
            if (!stub_hit && name_seed_allowed &&
                consumer_name_views.find(name) != consumer_name_views.end()) {
                stub_hit = true;
            }
            if (stub_hit) {
                add_index(i);
                continue;
            }
        }
        if (consumer_tags.find(method.tag) != consumer_tags.end() ||
            consumer_symbol_tags.find(method.tag) !=
                consumer_symbol_tags.end()) {
            add_index(i);
            continue;
        }
        // UI 静态窗口引用：section 5 字节里出现资源段窗口/控件 TAG。
        if (!window_tags.empty()) {
            const std::uint32_t model_index =
                i < module.method_model_indices.size()
                    ? module.method_model_indices[i]
                    : 0;
            if (model_index < program.methods.size()) {
                const auto& code =
                    program.methods[model_index].sections.data[5];
                ui_scan_bytes += code.size();
                bool hit = false;
                if (!window_multi_high) {
                    // 单一最高字节：memchr 扫候选位置（每 4 字节窗口的高
                    // 字节），命中再做完整 4 字节比较。
                    std::uint32_t high = 0;
                    for (std::size_t h = 0; h < 256; ++h) {
                        if (!window_by_high[h].empty()) {
                            high = static_cast<std::uint32_t>(h);
                            break;
                        }
                    }
                    const std::uint8_t* base = code.data();
                    const std::size_t size = code.size();
                    std::size_t offset = 0;
                    while (offset + 4 <= size) {
                        const void* found = std::memchr(
                            base + offset + 3, static_cast<int>(high),
                            size - offset - 3);
                        if (found == nullptr) break;
                        const std::size_t b =
                            static_cast<const std::uint8_t*>(found) - base - 3;
                        if (b + 4 <= size) {
                            const std::uint32_t value =
                                static_cast<std::uint32_t>(base[b]) |
                                (static_cast<std::uint32_t>(base[b + 1]) << 8) |
                                (static_cast<std::uint32_t>(base[b + 2]) << 16) |
                                (static_cast<std::uint32_t>(base[b + 3])
                                 << 24);
                            if (window_tags.find(value) !=
                                window_tags.end()) {
                                hit = true;
                                break;
                            }
                        }
                        offset = b + 1;
                    }
                } else {
                    // 多个最高字节：退回逐字节低 16 位前缀表（少见）。
                    for (std::size_t b = 0; b + 3 < code.size(); ++b) {
                        const std::uint16_t prefix =
                            static_cast<std::uint16_t>(code[b]) |
                            static_cast<std::uint16_t>(
                                static_cast<std::uint16_t>(code[b + 1])
                                << 8);
                        if (window_prefix16[prefix] == 0) continue;
                        const std::uint32_t value =
                            static_cast<std::uint32_t>(code[b]) |
                            (static_cast<std::uint32_t>(code[b + 1]) << 8) |
                            (static_cast<std::uint32_t>(code[b + 2]) << 16) |
                            (static_cast<std::uint32_t>(code[b + 3]) << 24);
                        if (window_tags.find(value) != window_tags.end()) {
                            hit = true;
                            break;
                        }
                    }
                }
                if (hit) add_index(i);
            }
        }
    }
    const auto t_seed_main = StageClock::now();
    // 类 owner 的消费者桩若未按类名命中（模块类被改名/隐藏，链式匹配由
    // owner 链解析），退回“同名 + 同形参数的类方法全部保留”。多候选只是
    // 多解析，不会漏；平坦桩不会走到这里。
    // R15-10：按方法名索引类方法，避免“未命中类桩 × 全部模块方法”的
    // O(N×M) 扫描（模块 #1 是 seed 阶段剩余大头）。
    std::unordered_map<std::string_view, std::vector<std::uint32_t>>
        class_methods_by_name;
    for (std::size_t i = 0; i < count; ++i) {
        const ast::Method& method = module.methods[i];
        if ((method.owner >> 24) != 0x49u) continue;
        const std::string_view name = ast::string_at(module, method.name);
        if (name.empty()) continue;
        class_methods_by_name[name].push_back(
            static_cast<std::uint32_t>(i));
    }
    std::size_t class_fallback_allowed = 0;
    std::size_t class_fallback_blocked = 0;
    std::string class_fallback_blocked_owners;
    const bool class_fallback_debug =
        std::getenv("ECXX_DEBUG_CLASS_FALLBACK") != nullptr;
    for (std::size_t k = 0; k < live_stubs.size(); ++k) {
        if (stub_matched[k] != 0 || !live_stubs[k].class_owner) continue;
        const LiveStubKey& key = live_stubs[k];
        const auto candidates = class_methods_by_name.find(key.name);
        if (candidates == class_methods_by_name.end()) continue;
        for (const std::uint32_t i : candidates->second) {
            const ast::Method& method = module.methods[i];
            if (key.params != 0 && key.params != method.params.count) {
                continue;
            }
            // R20-R3 A：兜底候选只保留 expand_always 类（可复用类 +
            // 基类链 + 成员/签名类型）。其余私有类对消费者不可见，
            // 兜底同名命中不可能指向它们。
            if (class_stub_fallback_gate &&
                expand_always.find(method.owner) == expand_always.end()) {
                ++class_fallback_blocked;
                if (class_fallback_debug &&
                    class_fallback_blocked_owners.size() < 8192) {
                    class_fallback_blocked_owners += hex8(method.owner);
                    const auto norm = owner_norm_by_tag.find(method.owner);
                    if (norm != owner_norm_by_tag.end() &&
                        !norm->second.empty()) {
                        class_fallback_blocked_owners += ":";
                        class_fallback_blocked_owners += norm->second;
                    }
                    class_fallback_blocked_owners += ",";
                }
                continue;
            }
            ++class_fallback_allowed;
            add_index(i);
        }
    }
    if (stage_trace_enabled()) {
        std::fprintf(stderr,
                     "stage-trace: module#%zu class-fallback allowed=%zu "
                     "blocked=%zu expand_always=%zu\n",
                     module_index, class_fallback_allowed,
                     class_fallback_blocked, expand_always.size());
    }
    if (class_fallback_debug) {
        std::fprintf(stderr,
                     "class-fallback-debug: module#%zu blocked_owners=%s\n",
                     module_index, class_fallback_blocked_owners.c_str());
    }
    const auto t_seed_fallback = StageClock::now();
    for (const std::uint32_t tag : consumer_symbol_tags) {
        if ((tag >> 24) == 0x49u) live_class(tag);
        else if ((tag >> 24) == 0x41u) note_type(tag);
    }
    // R15-10：按 0x0C 声明整类播种是最大的过解析来源（client 模块 #1
    // 211 个类 → 4,854 个类方法，而 M0 最终只保留 32 个类）。默认仍保
    // 守整类播种；`ECXX_LAZY_SEED_CLASSES=0` 只按消费者实际引用/声明桩
    // 命中播种（A/B 与回退用）。
    bool seed_all_classes = true;
    if (const char* raw = std::getenv("ECXX_LAZY_SEED_CLASSES");
        raw != nullptr && *raw != '\0') {
        seed_all_classes = env_flag_value(raw);
    }
    if (seed_all_classes) {
        for (const auto& [norm, tag] : class_by_norm_name) {
            if (consumer_class_norms.find(norm) != consumer_class_norms.end()) {
                live_class(tag);
            }
        }
    }
    const auto t_seed_classes = StageClock::now();
    for (const model::EventRecord& event : module_events) {
        add_tag(event.method_tag);
    }

    // ---- BFS：解析新入队 body → 扫描调用/类型边 → 再入队 ----

    const auto t_session_start = StageClock::now();
    const double seed_ms = stage_ms(t_seed_start, t_session_start);
    codec::ParseEOptions body_options;
    body_options.collect_diagnostics =
        std::getenv("ECXX_MODULE_DIAG") != nullptr;
    codec::ParseEBodySession body_session(program, module, body_options);
    const auto t_bfs_start = StageClock::now();
    const double session_ms = stage_ms(t_session_start, t_bfs_start);
    std::size_t scanned = 0;
    bool parse_failed = false;
    // 批 48（P2）：pending 只保存“已入队未解析”的方法（add_index 追加），
    // 每轮按方法下标升序排序后解析——与原实现按方法表升序收集 batch 的
    // 解析顺序完全一致；不再每轮全表扫描两次。
    std::vector<std::uint32_t> batch;
    batch.reserve(64);
    for (;;) {
        if (!pending.empty()) {
            std::sort(pending.begin(), pending.end());
            batch.swap(pending);
            pending.clear();
            const auto t_body_begin = StageClock::now();
            auto status = body_session.parse(batch);
            body_parse_ms += stage_ms(t_body_begin, StageClock::now());
            if (!status.ok()) {
                parse_failed = true;
                break;
            }
            for (const std::uint32_t index : batch) {
                if (index < count) parsed[index] = 1;
            }
            batch.clear();
        }
        while (scanned < queue.size()) {
            const std::size_t index = queue[scanned];
            if (index >= count || parsed[index] == 0) break;
            const ast::Method& method = module.methods[index];
            // R15-10：本方法扫描期间记录调用边，供 EPK/私有类闭包复用。
            recording = graph != nullptr;
            if (graph != nullptr) {
                graph->call_begin[index] =
                    static_cast<std::uint32_t>(graph->call_tags.size());
                graph->method_begin[index] =
                    static_cast<std::uint32_t>(graph->method_tags.size());
            }
            if ((method.owner >> 24) == 0x49u) live_class(method.owner);
            note_type(method.ret_type);
            for (std::uint32_t i = 0; i < method.params.count; ++i) {
                const std::size_t var = method.params.begin + i;
                if (var < module.vars.size()) {
                    note_type(module.vars[var].type);
                }
            }
            for (std::uint32_t i = 0; i < method.locals.count; ++i) {
                const std::size_t var = method.locals.begin + i;
                if (var < module.vars.size()) {
                    note_type(module.vars[var].type);
                }
            }
            walker.walk_stmt(method.body, 0);
            if (graph != nullptr) {
                graph->call_end[index] =
                    static_cast<std::uint32_t>(graph->call_tags.size());
                graph->method_end[index] =
                    static_cast<std::uint32_t>(graph->method_tags.size());
            }
            recording = false;
            ++scanned;
        }
        if (pending.empty() && scanned >= queue.size()) break;
    }
    if (parse_failed) {
        // 回退：解析失败不可能是正常工程；把剩余全部 body 都解析，保证
        // 不因惰性路径丢活方法（失败诊断由 parse_e_bodies 自身保留）。
        std::vector<std::uint32_t> rest;
        rest.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            if (parsed[i] == 0) rest.push_back(static_cast<std::uint32_t>(i));
        }
        body_session.parse(rest);
    }
    codec::parse_e_finish_bodies(module);
    if (split_timings != nullptr) {
        const double bfs_total = stage_ms(t_bfs_start, StageClock::now());
        split_timings->body_parse_ms += body_parse_ms;
        split_timings->bfs_scan_ms +=
            bfs_total > body_parse_ms ? bfs_total - body_parse_ms : 0.0;
    }
    if (graph != nullptr) {
        graph->by_tag = std::move(by_tag);
        graph->by_owner = std::move(by_owner);
    }
    if (stage_trace_enabled()) {
        std::size_t now_parsed = 0;
        for (std::size_t i = 0; i < count; ++i) {
            if (module.methods[i].body != 0) ++now_parsed;
        }
        const double ms = std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - parse_start)
                              .count();
        std::fprintf(stderr,
                     "stage-trace: module#%zu lazy-bodies parsed=%zu/%zu "
                     "classes=%zu class_methods=%zu types=%zu elapsed=%.1fms "
                     "(index=%.1f seed=%.1f[main=%.1f fallback=%.1f "
                     "types=%.1f scanbytes=%zu] session=%.1f bfs=%.1f "
                     "body=%.1f scan=%.1f)\n",
                     module_index, now_parsed, count, live_classes.size(),
                     class_expanded, seen_types.size(), ms, index_ms, seed_ms,
                     stage_ms(t_seed_start, t_seed_main),
                     stage_ms(t_seed_main, t_seed_fallback),
                     stage_ms(t_seed_fallback, t_seed_classes), ui_scan_bytes,
                     session_ms, stage_ms(t_bfs_start, StageClock::now()),
                     body_parse_ms,
                     stage_ms(t_bfs_start, StageClock::now()) - body_parse_ms);
    }
}


}  // namespace module_import_detail
}  // namespace ecxx::bind
