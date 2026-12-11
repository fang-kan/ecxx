#include "model/window_object.h"

#include "common/hex.h"
#include "common/result.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecxx::model {
namespace {

using common::Result;
using common::Status;

const char* const kAssemblyMissing = "WINDOW_ASSEMBLY_MISSING";
const char* const kAssemblyAmbiguous = "WINDOW_ASSEMBLY_AMBIGUOUS";
const char* const kNameDuplicate = "WINDOW_OBJECT_NAME_DUPLICATE";
const char* const kObjectTagDuplicate = "WINDOW_OBJECT_TAG_DUPLICATE";
const char* const kEventWindowUnknown = "WINDOW_EVENT_WINDOW_UNKNOWN";
const char* const kEventTargetUnknown = "WINDOW_EVENT_TARGET_UNKNOWN";
const char* const kEventTargetMissing = "WINDOW_EVENT_TARGET_MISSING";

struct AsmMethod {
    std::uint32_t tag = 0;
    std::uint32_t method_index = 0;  // 源程序 methods 下标
    std::string name;
};

struct AsmEntry {
    std::uint32_t tag = 0;
    std::uint32_t base = 0;
    std::string name;
    std::vector<AsmMethod> methods;
};

// 从 ProgramSegment / AST 收敛出的只读索引。
struct BuildIndex {
    std::vector<AsmEntry> assemblies;
    std::unordered_map<std::uint32_t, std::vector<std::size_t>> by_tag;
    // 顶层名字 -> 种类（如“程序集”“全局变量”），用于窗口对象名唯一性。
    std::unordered_map<std::string, std::string> top_names;

    void add_top_name(std::string_view name, std::string_view kind) {
        if (name.empty()) return;
        std::string& kinds = top_names[std::string(name)];
        if (kinds.find(kind) != std::string::npos) return;
        if (!kinds.empty()) kinds += '/';
        kinds += kind;
    }

    void add_assembly(AsmEntry entry) {
        const std::size_t index = assemblies.size();
        by_tag[entry.tag].push_back(index);
        assemblies.push_back(std::move(entry));
    }
};

std::string hex_tag(std::uint32_t tag) {
    return common::format_hex_u32(tag, 8, "0x");
}

void add_diagnostic(WindowObjectSet& out, std::string code,
                    std::uint32_t window_object_index,
                    std::uint32_t event_index, std::uint32_t tag,
                    std::string message) {
    WindowDiagnostic diagnostic;
    diagnostic.code = std::move(code);
    diagnostic.window_object_index = window_object_index;
    diagnostic.event_index = event_index;
    diagnostic.tag = tag;
    diagnostic.message = std::move(message);
    out.diagnostics.push_back(std::move(diagnostic));
    ++out.errors;
}

BuildIndex index_from_program(const ProgramSegment& program) {
    BuildIndex index;
    index.assemblies.reserve(program.assemblies.size());
    for (const Assembly& assembly : program.assemblies) {
        AsmEntry entry;
        entry.tag = assembly.tag;
        entry.base = assembly.base;
        entry.name = assembly.name;
        index.add_assembly(std::move(entry));
        index.add_top_name(assembly.name, "程序集");
    }
    for (const GlobalVar& global : program.globals) {
        index.add_top_name(global.name, "全局变量");
    }
    for (const TypeDecl& type : program.types) {
        index.add_top_name(type.name, "数据类型");
    }
    for (const DllCommand& dll : program.dlls) {
        index.add_top_name(dll.name, "DLL命令");
    }

    // 方法按 owner TAG 归入程序集；owner 未命中时忽略（异常样本兜底）。
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        const Method& method = program.methods[i];
        const auto found = index.by_tag.find(method.owner);
        if (found == index.by_tag.end()) continue;
        AsmMethod item;
        item.tag = method.tag;
        item.method_index = static_cast<std::uint32_t>(i);
        item.name = method.name;
        for (const std::size_t assembly_index : found->second) {
            index.assemblies[assembly_index].methods.push_back(item);
        }
    }
    return index;
}

BuildIndex index_from_ast(const ast::Program& program) {
    BuildIndex index;
    index.assemblies.reserve(program.assemblies.size());
    for (const ast::Assembly& assembly : program.assemblies) {
        AsmEntry entry;
        entry.tag = assembly.tag;
        entry.base = assembly.base;
        entry.name = std::string(ast::string_at(program, assembly.name));
        index.add_top_name(entry.name, "程序集");
        index.add_assembly(std::move(entry));
    }
    for (std::uint32_t i = 0; i < program.globals.count; ++i) {
        const ast::VarDecl& global = program.vars[program.globals.begin + i];
        index.add_top_name(ast::string_at(program, global.name), "全局变量");
    }
    for (const ast::ConstDecl& constant : program.consts) {
        index.add_top_name(ast::string_at(program, constant.name), "常量");
    }
    for (const ast::TypeDecl& type : program.types) {
        index.add_top_name(ast::string_at(program, type.name), "数据类型");
    }
    for (const ast::DllDecl& dll : program.dlls) {
        index.add_top_name(ast::string_at(program, dll.name), "DLL命令");
    }

    for (const ast::Assembly& assembly : program.assemblies) {
        const auto found = index.by_tag.find(assembly.tag);
        if (found == index.by_tag.end()) continue;
        for (std::uint32_t offset = 0; offset < assembly.methods.count; ++offset) {
            const std::uint32_t method_index = assembly.methods.begin + offset;
            if (method_index >= program.methods.size()) continue;
            const ast::Method& method = program.methods[method_index];
            AsmMethod item;
            item.tag = method.tag;
            item.method_index = method_index;
            item.name = std::string(ast::string_at(program, method.name));
            for (const std::size_t assembly_index : found->second) {
                index.assemblies[assembly_index].methods.push_back(item);
            }
        }
    }
    return index;
}

// 窗口内可作为事件目标的控件/菜单 TAG 集合。
struct WindowTargets {
    std::uint32_t self_tag = 0;
    // 0x0A 事件表里“窗口自身事件”的目标 TAG。ECL 用
    // `0x06 空间 | (窗口对象 TAG - 1)`（窗口加载器 object = self + 1 口径），
    // 而不是窗口头「自身 TAG」字段。IDE `.e` 里两者不一定相等（关检大样本
    // 16 个窗口有 15 个不等，ECL 仍接受），因此以对象 TAG 反推，二者都认。
    std::uint32_t object_self_tag = 0;
    std::unordered_set<std::uint32_t> entries;
};

WindowTargets collect_targets(const WindowModel& window) {
    WindowTargets targets;
    targets.self_tag = window.self_tag;
    if ((window.object_tag >> 24) == 0x52u && window.object_tag != 0) {
        targets.object_self_tag =
            0x06000000u | ((window.object_tag - 1u) & 0x00FFFFFFu);
    }
    targets.entries.reserve(window.controls.size() + window.menus.size());
    for (const Control& control : window.controls) {
        targets.entries.insert(control.tag);
    }
    for (const Menu& menu : window.menus) {
        targets.entries.insert(menu.tag);
    }
    return targets;
}

// 在程序集继承链中查找方法；返回定义该方法的程序集下标。
std::size_t find_method(const BuildIndex& index, std::size_t assembly_index,
                        std::uint32_t method_tag, std::uint32_t& method_index,
                        std::string& method_name,
                        std::uint32_t& method_assembly_tag) {
    std::unordered_set<std::uint32_t> visited;
    std::size_t current = assembly_index;
    for (std::size_t depth = 0; depth <= index.assemblies.size(); ++depth) {
        const AsmEntry& assembly = index.assemblies[current];
        if (!visited.insert(assembly.tag).second) break;
        for (const AsmMethod& method : assembly.methods) {
            if (method.tag == method_tag) {
                method_index = method.method_index;
                method_name = method.name;
                method_assembly_tag = assembly.tag;
                return current;
            }
        }
        const auto parent = index.by_tag.find(assembly.base);
        if (assembly.base == 0 || parent == index.by_tag.end() ||
            parent->second.size() != 1) {
            break;
        }
        current = parent->second.front();
    }
    return kNoWindowIndex;
}

WindowObjectSet build_from_index(const WindowSet& windows,
                                 const BuildIndex& index,
                                 const ModuleInfo& modules) {
    WindowObjectSet out;
    out.objects.reserve(windows.windows.size());
    out.events.reserve(modules.events.size());
    out.window_assembly_tags.reserve(windows.windows.size());

    std::vector<WindowTargets> targets;
    targets.reserve(windows.windows.size());
    std::unordered_map<std::uint32_t, std::uint32_t> object_by_tag;
    object_by_tag.reserve(windows.windows.size() * 2 + 1);
    std::unordered_map<std::string, std::uint32_t> window_names;
    window_names.reserve(windows.windows.size() * 2 + 1);
    std::unordered_set<std::uint32_t> seen_assembly_tags;
    seen_assembly_tags.reserve(windows.windows.size() * 2 + 1);

    for (std::size_t wi = 0; wi < windows.windows.size(); ++wi) {
        const WindowModel& source = windows.windows[wi];
        WindowObject object;
        object.tag = source.object_tag;
        object.name = source.name;
        object.asm_tag = source.asm_tag;
        object.window_model_index = static_cast<std::uint32_t>(wi);
        targets.push_back(collect_targets(source));

        // 窗口对象名：项目内唯一，且不得与顶层名字冲突。
        if (!object.name.empty()) {
            const auto inserted = window_names.emplace(
                object.name, static_cast<std::uint32_t>(wi));
            if (!inserted.second) {
                ++out.name_conflicts;
                add_diagnostic(out, kNameDuplicate, static_cast<std::uint32_t>(wi),
                               kNoWindowIndex, object.tag,
                               "窗口对象名重复: " + object.name +
                                   "（与窗口 " +
                                   std::to_string(inserted.first->second) +
                                   " 同名）");
            }
            const auto top = index.top_names.find(object.name);
            if (top != index.top_names.end()) {
                ++out.name_conflicts;
                add_diagnostic(out, kNameDuplicate, static_cast<std::uint32_t>(wi),
                               kNoWindowIndex, object.tag,
                               "窗口对象名与已有顶层名字冲突: " + object.name +
                                   "（" + top->second + "）");
            }
        }

        // 窗口对象 TAG 唯一性。
        const auto tag_inserted = object_by_tag.emplace(
            object.tag, static_cast<std::uint32_t>(wi));
        if (!tag_inserted.second) {
            ++out.object_tag_duplicates;
            add_diagnostic(out, kObjectTagDuplicate,
                           static_cast<std::uint32_t>(wi), kNoWindowIndex,
                           object.tag,
                           "窗口对象 TAG 重复: " + hex_tag(object.tag));
        }

        // 按 TAG 绑定程序集；不按名字猜。
        const auto assembly = index.by_tag.find(source.asm_tag);
        if (assembly == index.by_tag.end()) {
            ++out.assembly_missing;
            add_diagnostic(out, kAssemblyMissing, static_cast<std::uint32_t>(wi),
                           kNoWindowIndex, source.asm_tag,
                           "窗口「" + object.name + "」找不到绑定程序集 TAG " +
                               hex_tag(source.asm_tag));
        } else if (assembly->second.size() > 1) {
            ++out.assembly_ambiguous;
            add_diagnostic(out, kAssemblyAmbiguous,
                           static_cast<std::uint32_t>(wi), kNoWindowIndex,
                           source.asm_tag,
                           "窗口「" + object.name + "」绑定程序集 TAG " +
                               hex_tag(source.asm_tag) + " 有多 " +
                               std::to_string(assembly->second.size()) +
                               " 个候选");
        } else {
            const AsmEntry& bound = index.assemblies[assembly->second.front()];
            object.asm_name = bound.name;
            ++out.bound_objects;
            if (seen_assembly_tags.insert(source.asm_tag).second) {
                out.window_assembly_tags.push_back(source.asm_tag);
            }
        }

        out.objects.push_back(std::move(object));
    }

    for (std::size_t ei = 0; ei < modules.events.size(); ++ei) {
        const EventRecord& record = modules.events[ei];
        WindowEventBinding binding;
        binding.window_tag = record.window_tag;
        binding.target_tag = record.target_tag;
        binding.event_id = record.event_id;
        binding.method_tag = record.method_tag;
        const std::uint32_t event_index = static_cast<std::uint32_t>(ei);

        const auto object = object_by_tag.find(record.window_tag);
        if (object == object_by_tag.end()) {
            ++out.missing_events;
            add_diagnostic(out, kEventWindowUnknown, kNoWindowIndex, event_index,
                           record.window_tag,
                           "事件窗口 TAG " + hex_tag(record.window_tag) +
                               " 不属于任何已知窗口");
            out.events.push_back(std::move(binding));
            continue;
        }

        const std::uint32_t object_index = object->second;
        binding.window_object_index = object_index;
        const WindowTargets& window_targets = targets[object_index];
        if (record.target_tag != window_targets.self_tag &&
            record.target_tag != window_targets.object_self_tag) {
            binding.target_is_control =
                window_targets.entries.count(record.target_tag) != 0;
            if (!binding.target_is_control) {
                ++out.unknown_targets;
                add_diagnostic(out, kEventTargetUnknown, object_index,
                               event_index, record.target_tag,
                               "事件目标 TAG " + hex_tag(record.target_tag) +
                                   " 不在窗口「" +
                                   out.objects[object_index].name + "」内");
            }
        }

        // 方法必须在窗口绑定程序集（或基类）中存在；控件事件同样按事件表解析。
        const auto assembly = index.by_tag.find(out.objects[object_index].asm_tag);
        if (assembly != index.by_tag.end() && assembly->second.size() == 1) {
            std::uint32_t method_assembly_tag = 0;
            if (find_method(index, assembly->second.front(), record.method_tag,
                            binding.method_index, binding.method_name,
                            method_assembly_tag) != kNoWindowIndex) {
                binding.method_found = true;
                // 方法所属程序集名用于诊断/输出。
                const auto found_assembly = index.by_tag.find(method_assembly_tag);
                if (found_assembly != index.by_tag.end() &&
                    found_assembly->second.size() == 1) {
                    binding.method_assembly_name =
                        index.assemblies[found_assembly->second.front()].name;
                }
            }
        }
        if (!binding.method_found) {
            ++out.missing_events;
            add_diagnostic(out, kEventTargetMissing, object_index, event_index,
                           record.method_tag,
                           "事件方法 TAG " + hex_tag(record.method_tag) +
                               " 在窗口「" +
                               out.objects[object_index].name +
                               "」绑定程序集及其基类中不存在");
        }

        out.objects[object_index].events.push_back(binding);
        out.events.push_back(std::move(binding));
    }

    return out;
}

}  // namespace

common::Result<WindowObjectSet> build_window_objects(
    const WindowSet& windows, const ProgramSegment& program,
    const ModuleInfo& modules) {
    return build_from_index(windows, index_from_program(program), modules);
}

common::Result<WindowObjectSet> build_window_objects(
    const WindowSet& windows, const ast::Program& program,
    const ModuleInfo& modules) {
    return build_from_index(windows, index_from_ast(program), modules);
}

const char* window_diagnostic_code_assembly_missing() noexcept {
    return kAssemblyMissing;
}
const char* window_diagnostic_code_assembly_ambiguous() noexcept {
    return kAssemblyAmbiguous;
}
const char* window_diagnostic_code_name_duplicate() noexcept {
    return kNameDuplicate;
}
const char* window_diagnostic_code_object_tag_duplicate() noexcept {
    return kObjectTagDuplicate;
}
const char* window_diagnostic_code_event_window_unknown() noexcept {
    return kEventWindowUnknown;
}
const char* window_diagnostic_code_event_target_unknown() noexcept {
    return kEventTargetUnknown;
}
const char* window_diagnostic_code_event_target_missing() noexcept {
    return kEventTargetMissing;
}

}  // namespace ecxx::model
