#include "text/window_tags.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecxx::text {
namespace {

using common::Result;
using common::Status;

constexpr std::uint32_t kFirstOrdinal = 0x010001u;
constexpr std::uint32_t kTagWindowObject = 0x52u;
constexpr std::uint32_t kTagWindowSelf = 0x06u;
constexpr std::uint32_t kTagControl = 0x16u;
constexpr std::uint32_t kTagMenu = 0x26u;
constexpr std::uint32_t kTagWindowAssembly = 0x19u;
constexpr std::size_t kNoIndex = static_cast<std::size_t>(-1);

std::uint32_t make_tag(std::uint32_t space, std::uint32_t ordinal) {
    return (space << 24) | (ordinal & 0xFFFFFFu);
}

std::string text_of(const ast::Program& program, ast::StringId id) {
    return std::string(ast::string_at(program, id));
}

bool has_prefix(std::string_view text, std::string_view prefix) {
    return text.size() >= prefix.size() &&
           text.substr(0, prefix.size()) == prefix;
}

}  // namespace

common::Result<WindowTagStats> assign_window_tags(
    ast::Program& program, std::span<const std::string> class_names,
    model::WindowSet& windows) {
    WindowTagStats stats;
    if (class_names.size() != windows.windows.size()) {
        return Status::failure(
            "窗口 TAG 分配: 类名数量与窗口模型不一致 (" +
            std::to_string(class_names.size()) + " != " +
            std::to_string(windows.windows.size()) + ")");
    }

    // 程序集名 → 下标；窗口类名可能为空。
    std::unordered_map<std::string, std::size_t> assembly_by_name;
    assembly_by_name.reserve(program.assemblies.size() * 2 + 1);
    for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
        assembly_by_name.emplace(text_of(program, program.assemblies[i].name),
                                 i);
    }

    std::vector<std::size_t> window_assembly(windows.windows.size(), kNoIndex);
    std::unordered_set<std::size_t> window_assembly_set;
    for (std::size_t wi = 0; wi < windows.windows.size(); ++wi) {
        const std::string& class_name = class_names[wi];
        std::size_t index = kNoIndex;
        if (!class_name.empty()) {
            const auto found = assembly_by_name.find(class_name);
            if (found != assembly_by_name.end()) index = found->second;
        }
        if (index == kNoIndex) {
            // 回退：类名缺失时按 `_<窗口名>_` 方法前缀推断。
            const std::string prefix = "_" + windows.windows[wi].name + "_";
            for (std::size_t ai = 0; ai < program.assemblies.size(); ++ai) {
                bool found = false;
                for (const ast::Method& method : program.methods) {
                    if (method.owner != program.assemblies[ai].tag) continue;
                    if (has_prefix(text_of(program, method.name), prefix)) {
                        found = true;
                        break;
                    }
                }
                if (found) {
                    index = ai;
                    break;
                }
            }
        }
        if (index == kNoIndex) {
            ++stats.unresolved_classes;
            stats.warnings.push_back(
                "窗口「" + windows.windows[wi].name +
                "」找不到类名对应的程序集" +
                (class_name.empty() ? std::string("（类名为空）")
                                    : "：" + class_name));
            continue;
        }
        window_assembly[wi] = index;
        window_assembly_set.insert(index);
    }

    // 与 bind::assign_tags 同口径：低 24 位全局唯一（官方 `.e` 不出现
    // 跨空间重复的低 24 位），窗口程序集/对象/自身/控件/菜单共用一个
    // 序号源，并从现有工程 TAG 的最大低 24 位之后继续。
    std::unordered_set<std::uint32_t> used_low;
    const auto note_tag = [&used_low](std::uint32_t tag) {
        if (tag != 0) used_low.insert(tag & 0xFFFFFFu);
    };
    for (const ast::Method& method : program.methods) note_tag(method.tag);
    for (const ast::Assembly& assembly : program.assemblies) {
        note_tag(assembly.tag);
    }
    for (const ast::TypeDecl& type : program.types) note_tag(type.tag);
    for (const ast::ConstDecl& constant : program.consts) {
        note_tag(constant.tag);
    }
    for (const ast::DllDecl& dll : program.dlls) note_tag(dll.tag);
    for (const ast::VarDecl& var : program.vars) note_tag(var.tag);
    for (const ast::Window& window : program.windows) {
        note_tag(window.self_tag);
        note_tag(window.asm_tag);
    }
    // 严格回环 T3：form.json `原始标识` 携带的窗口对象/自身/程序集/控件/
    // 菜单 TAG 必须参与 used_low 并原样保留；缺失的才分配。
    for (const model::WindowModel& window : windows.windows) {
        note_tag(window.object_tag);
        note_tag(window.self_tag);
        note_tag(window.asm_tag);
        for (const model::Control& control : window.controls) {
            note_tag(control.tag);
            note_tag(control.parent_tag);
            for (const std::uint32_t child : control.child_tags) {
                note_tag(child);
            }
        }
        for (const model::Menu& menu : window.menus) note_tag(menu.tag);
    }
    std::uint32_t next_low = kFirstOrdinal;
    for (const std::uint32_t low : used_low) {
        if (low >= next_low && low < 0xFFFFFFu) next_low = low + 1;
    }
    const auto allocate_low = [&used_low, &next_low](
                                  std::uint32_t space) {
        for (;;) {
            const std::uint32_t low = next_low++;
            if (low >= 0x1000000u) return make_tag(space, low);
            if (!used_low.insert(low).second) continue;
            return make_tag(space, low);
        }
    };

    // 窗口程序集改为 0x19 空间，并同步方法 owner/base。TAG 在窗口对象/
    // 自身之后分配（官方 `.e` 的窗口块顺序：self < object < 程序集），
    // 以保证窗口块内 TAG 单调。
    std::unordered_map<std::uint32_t, std::uint32_t> assembly_remap;
    std::vector<std::uint8_t> assembly_tagged(program.assemblies.size(), 0);
    // preferred != 0：form.json `原始标识.程序集TAG` 原样保留（T3）；
    // 0：沿用既有行为，规范分配 0x19 空间。
    const auto retag_window_assembly = [&](std::size_t ai,
                                           std::uint32_t preferred) {
        if (assembly_tagged[ai] != 0) return;
        ast::Assembly& assembly = program.assemblies[ai];
        const std::uint32_t old_tag = assembly.tag;
        const std::uint32_t new_tag =
            preferred != 0 ? preferred : allocate_low(kTagWindowAssembly);
        assembly_tagged[ai] = 1;
        if (old_tag == new_tag) return;
        assembly_remap.emplace(old_tag, new_tag);
        assembly.tag = new_tag;
        for (ast::Method& method : program.methods) {
            if (method.owner == old_tag) method.owner = new_tag;
        }
        for (ast::Assembly& other : program.assemblies) {
            if (other.base == old_tag) other.base = new_tag;
        }
        ++stats.window_assemblies;
    };

    // 先把 AST 窗口按名字索引，便于最后同步 TAG。
    std::unordered_map<std::string, std::size_t> ast_window_by_name;
    ast_window_by_name.reserve(program.windows.size() * 2 + 1);
    for (std::size_t i = 0; i < program.windows.size(); ++i) {
        ast_window_by_name.emplace(text_of(program, program.windows[i].name),
                                   i);
    }
    std::unordered_map<std::uint32_t, std::uint32_t> object_remap;
    // 控件/菜单旧 TAG → 新 TAG（跨窗口汇总）。方法体里对控件的引用
    // （如 `标签1.调用反馈事件` 的接收者）由 prebind 按旧 TAG 绑定，
    // 必须同步改写；否则 `.e` 里引用 TAG 与资源段控件 TAG 不一致，
    // ECL 名称连接阶段会静默中止且不写 `.ec`。
    std::unordered_map<std::uint32_t, std::uint32_t> entry_remap_all;

    windows.window_object_tags.clear();
    windows.window_object_tags.reserve(windows.windows.size());
    // form JSON 携带的资源头地址槽必须保留（无损回环）；旧 JSON/无槽时清零。
    if (windows.window_address_slots.size() != windows.windows.size() + 1) {
        windows.window_address_slots.assign(windows.windows.size() + 1, 0);
    }

    for (std::size_t wi = 0; wi < windows.windows.size(); ++wi) {
        model::WindowModel& window = windows.windows[wi];
        const std::uint32_t old_object = window.object_tag;
        // 官方 `.e` 的窗口对象/自身 TAG 相邻且 object = self + 1：先分自身
        // 再分对象（窗口加载器按该关系定位窗口对象）。
        // 严格回环：form.json `原始标识` 已有值时原样保留，缺失才分配。
        const std::uint32_t self_tag =
            window.self_tag != 0 ? window.self_tag
                                 : allocate_low(kTagWindowSelf);
        const std::uint32_t object_tag =
            window.object_tag != 0 ? window.object_tag
                                   : allocate_low(kTagWindowObject);
        if (window_assembly[wi] != kNoIndex) {
            retag_window_assembly(window_assembly[wi], window.asm_tag);
        }
        const std::uint32_t assembly_tag =
            window_assembly[wi] == kNoIndex
                ? 0
                : program.assemblies[window_assembly[wi]].tag;
        window.asm_tag = assembly_tag;
        window.object_tag = object_tag;
        window.self_tag = self_tag;
        window.self_entry.tag = self_tag;
        windows.window_object_tags.push_back(object_tag);

        if (old_object != 0 && old_object != object_tag) {
            object_remap.emplace(old_object, object_tag);
        }

        // 窗口程序集 attr = 窗口对象 TAG（et t2e 规则；共享程序集取首个窗口）。
        if (window_assembly[wi] != kNoIndex) {
            ast::Assembly& assembly = program.assemblies[window_assembly[wi]];
            if (assembly.attr == 0) assembly.attr = object_tag;
        }

        // 同步 AST 窗口对象 TAG（bind 的 self_tag 语义是窗口对象）。
        const auto ast_window = ast_window_by_name.find(window.name);
        if (ast_window != ast_window_by_name.end()) {
            ast::Window& decl = program.windows[ast_window->second];
            const std::uint32_t old_ast_tag = decl.self_tag;
            decl.asm_tag = assembly_tag;
            decl.self_tag = object_tag;
            if (old_ast_tag != 0 && old_ast_tag != object_tag) {
                object_remap.emplace(old_ast_tag, object_tag);
            }
        }

        // 控件/菜单 TAG 全工程分别单调；引用同步重映射。
        std::unordered_map<std::uint32_t, std::uint32_t> entry_remap;
        for (model::Control& control : window.controls) {
            const std::uint32_t old_tag = control.tag;
            // 严格回环：form.json `原始标识.TAG` 原样保留。
            const std::uint32_t new_tag =
                old_tag != 0 ? old_tag : allocate_low(kTagControl);
            control.tag = new_tag;
            if (old_tag != 0 && old_tag != new_tag) {
                entry_remap.emplace(old_tag, new_tag);
                entry_remap_all.emplace(old_tag, new_tag);
            }
            ++stats.controls;
        }
        for (model::Menu& menu : window.menus) {
            const std::uint32_t old_tag = menu.tag;
            const std::uint32_t new_tag =
                old_tag != 0 ? old_tag : allocate_low(kTagMenu);
            menu.tag = new_tag;
            if (old_tag != 0 && old_tag != new_tag) {
                entry_remap.emplace(old_tag, new_tag);
                entry_remap_all.emplace(old_tag, new_tag);
            }
            ++stats.menus;
        }
        const auto remap_entry = [&entry_remap](std::uint32_t tag) {
            if (tag == 0) return std::uint32_t{0};
            const auto found = entry_remap.find(tag);
            return found == entry_remap.end() ? tag : found->second;
        };
        for (model::Control& control : window.controls) {
            control.parent_tag = remap_entry(control.parent_tag);
            for (std::uint32_t& child : control.child_tags) {
                child = remap_entry(child);
            }
        }

        window.record_count = static_cast<std::uint32_t>(
            1 + window.controls.size() + window.menus.size());
        // 物理顺序按 `条目序号` 保留（TAG 重编号不改变条目顺序）。
        model::rebuild_control_tags(window);
        window.entry_offsets.clear();
        window.aligned = true;
        ++stats.windows;
    }

    // 引用窗口对象/控件/菜单的 Ref 同步到新 TAG。
    if (!object_remap.empty() || !entry_remap_all.empty()) {
        const auto remap_tag = [&](std::uint32_t tag) {
            if (tag == 0) return std::uint32_t{0};
            const auto object = object_remap.find(tag);
            if (object != object_remap.end()) return object->second;
            const auto entry = entry_remap_all.find(tag);
            return entry == entry_remap_all.end() ? tag : entry->second;
        };
        for (ast::Ref& ref : program.arena.refs) {
            const std::uint32_t mapped = remap_tag(ref.tag);
            if (mapped != ref.tag) {
                ref.tag = mapped;
                ++stats.refs_remapped;
            }
        }
        // `39 <成员TAG> <接收者类型码>`：bind 在窗口 TAG 规范化之前用
        // `program.windows[].self_tag` 写类型码，这里同步重映射，否则
        // IDE 的 `39 … 52xx` 与 t2e 产物不一致（edge 尺寸事件实测）。
        for (ast::Expr& expr : program.arena.exprs) {
            if (expr.kind != ast::ExprKind::Member) continue;
            const std::uint32_t mapped = remap_tag(expr.u32a);
            if (mapped != expr.u32a) expr.u32a = mapped;
        }
    }
    return stats;
}

}  // namespace ecxx::text
