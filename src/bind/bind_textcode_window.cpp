// ecxx — B101：TextCode 展开语句的窗口接收者预绑定
//
// `.e` 的 flags=0x40 文本行被展开成普通 AST 语句后，接受者名（窗口对象/
// 控件/菜单）只是未绑定的变量引用；Symbols 不含窗口组件。这里在
// run_binder_for_statements 之前，只遍历展开语句子树，把 ECL 名称连接
// 能直接确定的接收者写进 AST（证据见 docs/reference/b101-textcode-window.md）：
//
//   1. 窗口对象名（工程级可见）→ RefKind::Window；TAG 留给 resolve_window。
//   2. 裸控件/菜单名（仅该方法的窗口程序集）→ Variable + 单元 TAG + bound。
//   3. `窗口X.控件` 内层 Member → 控件 RefExpr（扁平化；工程级可见）。
//   4. 窗口属性 `窗口X.属性` → Member.tag = 属性表下标 + 1；程序集成员同名
//      时不绑定，交给 resolve_member_access 的“窗口.程序集成员”分支。
//
// 控件属性/成员命令本身不在此绑定：控件接收者绑定后，binder 的 expr_type
// 经 BindOptions::control_types 得到控件类型，再按 libmeta 属性/命令表解析。
//
// 保守规则（ECL 未取证处）：任一局部/参数/程序集成员/全局同名 → 不预绑定，
// 保持原有诊断；同窗口重名控件（tag==0）→ 跳过。只处理 bound==0 且
// kind==Variable 的新引用，已绑定 `.e`/导入模块 AST 不受影响。
#include "bind/bind_internal.h"

namespace ecxx::bind {
namespace bind_detail {
namespace {

class TextCodeWindowPrebinder : public ast::RecursiveVisitor {
public:
    TextCodeWindowPrebinder(ast::Program& program, const Symbols& symbols,
                            const BindOptions& options)
        : ast::RecursiveVisitor(program),
          program_(program),
          symbols_(symbols),
          options_(options) {}

    void run(const std::vector<std::pair<ast::StmtId, std::uint32_t>>&
                 statements) {
        for (const auto& [stmt, method_index] : statements) {
            if (method_index >= program_.methods.size()) continue;
            current_method_ = method_index;
            current_owner_ = program_.methods[method_index].owner;
            reset();
            visit_stmt(stmt);
        }
    }

protected:
    void leave_expr(ast::ExprId id, const ast::Expr& expr) override {
        if (expr.kind == ast::ExprKind::RefExpr) {
            bind_component_ref(id);
        } else if (expr.kind == ast::ExprKind::Member) {
            flatten_or_bind_member(id);
        }
    }

private:
    ast::Ref* ref_of(std::uint32_t ref_id) {
        if (ref_id == 0 || ref_id > program_.arena.refs.size()) return nullptr;
        return &program_.arena.refs[ref_id - 1];
    }

    bool name_shadowed(std::string_view name) const {
        if (name.empty()) return true;
        const std::string key(name);
        const auto hit = [&key](const auto& table) {
            return table.find(key) != table.end();
        };
        if (current_method_ < symbols_.locals_by_method.size() &&
            hit(symbols_.locals_by_method[current_method_])) {
            return true;
        }
        if (current_method_ < symbols_.params_by_method.size() &&
            hit(symbols_.params_by_method[current_method_])) {
            return true;
        }
        const auto assembly = symbols_.assembly_by_tag.find(current_owner_);
        if (assembly != symbols_.assembly_by_tag.end() &&
            assembly->second < symbols_.assembly_members.size() &&
            hit(symbols_.assembly_members[assembly->second])) {
            return true;
        }
        return hit(symbols_.global_names);
    }

    // 1/2：裸 RefExpr。窗口对象名优先（工程级），其次当前窗口程序集的组件。
    void bind_component_ref(ast::ExprId id) {
        ast::Expr& node = program_.arena.exprs[id - 1];
        ast::Ref* ref = ref_of(node.ref);
        if (ref == nullptr || ref->bound != 0 ||
            ref->kind != ast::RefKind::Variable || ref->tag != 0) {
            return;
        }
        const std::string name = text_of(program_, ref->name);
        if (name_shadowed(name)) return;
        if (options_.window_objects.find(name) !=
            options_.window_objects.end()) {
            ref->kind = ast::RefKind::Window;
            ref->lib = 0;
            return;
        }
        const auto components = options_.window_components.find(current_owner_);
        if (components == options_.window_components.end()) return;
        const auto component = components->second.find(name);
        if (component == components->second.end() ||
            component->second.tag == 0) {
            return;
        }
        ref->kind = ast::RefKind::Variable;
        ref->tag = component->second.tag;
        ref->lib = 0;
        ref->bound = 1;
    }

    // 窗口当前程序集 TAG：优先调用方给的 0x400 模型，回退 Symbols 的
    // 窗口名/自身 TAG → 程序集映射（模块/重绑定产物也有一致映射）。
    std::uint32_t window_asm_tag(const std::string& window_name,
                                 std::uint32_t model_asm_tag) const {
        if (model_asm_tag != 0) return model_asm_tag;
        const auto windows = symbols_.window_names.find(window_name);
        if (windows == symbols_.window_names.end() ||
            windows->second.size() != 1) {
            return 0;
        }
        const ast::Window& window = program_.windows[windows->second.front()];
        if (window.asm_tag != 0) return window.asm_tag;
        const auto mapped = symbols_.window_asm_by_self_tag.find(
            window.self_tag);
        return mapped == symbols_.window_asm_by_self_tag.end()
                   ? 0
                   : mapped->second;
    }

    // 3/4：`窗口X.成员`。内层控件扁平化；否则按窗口属性表绑定（程序集
    // 成员同名时留给 binder）。
    void flatten_or_bind_member(ast::ExprId id) {
        ast::Expr& node = program_.arena.exprs[id - 1];
        if (node.expr_a == 0) return;
        ast::Ref* member = ref_of(node.ref);
        if (member == nullptr || member->bound != 0) return;
        const ast::Expr* base = ast::expr_at(program_, node.expr_a);
        if (base == nullptr || base->kind != ast::ExprKind::RefExpr) return;
        const ast::Ref* base_ref = ref_of(base->ref);
        if (base_ref == nullptr || base_ref->kind != ast::RefKind::Window) {
            return;
        }
        const std::string window_name = text_of(program_, base_ref->name);
        if (window_name.empty()) return;

        std::uint32_t model_asm_tag = 0;
        std::uint32_t object_tag = 0;
        const auto window = options_.window_objects.find(window_name);
        if (window != options_.window_objects.end()) {
            model_asm_tag = window->second.asm_tag;
            object_tag = window->second.object_tag;
        }
        const std::uint32_t asm_tag =
            window_asm_tag(window_name, model_asm_tag);
        const std::string member_name = text_of(program_, member->name);

        // 3：`窗口X.控件` 扁平化为控件 RefExpr（ECL 与直接写 `控件` 同类）。
        if (asm_tag != 0) {
            const auto components = options_.window_components.find(asm_tag);
            if (components != options_.window_components.end()) {
                const auto component = components->second.find(member_name);
                if (component != components->second.end() &&
                    component->second.tag != 0) {
                    member->kind = ast::RefKind::Variable;
                    member->tag = component->second.tag;
                    member->lib = 0;
                    member->bound = 1;
                    node.kind = ast::ExprKind::RefExpr;
                    node.expr_a = 0;
                    node.u32a = 0;
                    return;
                }
            }
        }

        // `窗口X.程序集成员`：ECL OBJ 直接访问成员的进程级数据槽，不经
        // MRead/MWriteProperty（docs/reference/latest-window-props-plan.md
        // §4）。`bind_program` 的 normalize_window_assembly_member_access
        // 在 txt 通路做同一扁平化；`.e` 文本行的窄口径绑定不走 bind_program，
        // 必须在这里同样改写为直接变量引用，否则 codegen 当窗口属性处理。
        if (asm_tag != 0) {
            const auto assembly = symbols_.assembly_by_tag.find(asm_tag);
            if (assembly != symbols_.assembly_by_tag.end() &&
                assembly->second < symbols_.assembly_members.size()) {
                const auto& members =
                    symbols_.assembly_members[assembly->second];
                const auto found = members.find(member_name);
                if (found != members.end()) {
                    if (found->second.size() == 1) {
                        member->kind = ast::RefKind::Variable;
                        member->tag = found->second.front();
                        member->lib = 0;
                        member->bound = 1;
                        node.kind = ast::ExprKind::RefExpr;
                        node.expr_a = 0;
                        node.u32a = 0;
                    }
                    // 0/多候选（同名重复声明）：不按窗口属性处理，交给
                    // binder 报歧义。
                    return;
                }
            }
        }
        const LibType* window_type = symbols_.library_type(0, 0);
        if (window_type == nullptr || window_type->meta == nullptr) return;
        const auto& properties = window_type->meta->properties;
        int index = -1;
        for (std::size_t i = 0; i < properties.size(); ++i) {
            if (properties[i].name == member_name) {
                index = static_cast<int>(i);
                break;
            }
        }
        if (index < 0) {
            for (std::size_t i = 0; i < properties.size(); ++i) {
                if (!properties[i].eg_name.empty() &&
                    ascii_iequal(properties[i].eg_name, member_name)) {
                    index = static_cast<int>(i);
                    break;
                }
            }
        }
        if (index < 0) return;
        member->kind = ast::RefKind::Member;
        member->tag = static_cast<std::uint32_t>(index + 1);
        member->lib = 0;
        member->bound = 1;
        node.u32a = object_tag;
    }

    ast::Program& program_;
    const Symbols& symbols_;
    const BindOptions& options_;
    std::uint32_t current_method_ = 0;
    std::uint32_t current_owner_ = 0;
};

}  // namespace

void prebind_text_code_window_refs(
    ast::Program& program, const Symbols& symbols, const BindOptions& options,
    const std::vector<std::pair<ast::StmtId, std::uint32_t>>& statements) {
    if (statements.empty()) return;
    if (options.window_objects.empty() && options.window_components.empty()) {
        return;
    }
    TextCodeWindowPrebinder prebinder(program, symbols, options);
    prebinder.run(statements);
}

}  // namespace bind_detail
}  // namespace ecxx::bind
