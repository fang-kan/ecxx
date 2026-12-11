#include "model/module_public.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace ecxx::model {
namespace {

constexpr std::uint32_t kNoBase = 0xFFFFFFFFu;

std::uint32_t space_of(std::uint32_t tag) noexcept { return tag >> 24; }

bool is_constant_space(std::uint32_t space) noexcept {
    return space == 0x18u || space == 0x28u;
}

bool in_imported_ranges(const ModuleInfo* module_info, std::uint32_t tag) {
    if (module_info == nullptr) return false;
    for (const ModuleRecord& record : module_info->modules.modules) {
        for (const ModuleSpace& entry : record.spaces) {
            if (module_range_contains(entry.tag, entry.count, tag)) {
                return true;
            }
        }
    }
    return false;
}

bool symbol_excluded(const ModuleInfo* module_info,
                     const ModulePublicOptions& options, std::uint32_t tag) {
    return options.exclude_imported_ranges &&
           in_imported_ranges(module_info, tag);
}

PublicParam make_param(const Variable& variable) {
    PublicParam param;
    param.name = variable.name;
    param.type_code = variable.type_code;
    param.flags = variable.flags;
    return param;
}

std::vector<PublicParam> make_params(const VariableTable& table) {
    std::vector<PublicParam> params;
    params.reserve(table.vars.size());
    for (const Variable& variable : table.vars) {
        params.push_back(make_param(variable));
    }
    return params;
}

std::string constant_summary(const Constant& constant) {
    switch (constant.kind) {
        case ConstantKind::Number:
        case ConstantKind::Date: {
            std::ostringstream stream;
            if (std::isfinite(constant.double_value) &&
                constant.double_value == std::floor(constant.double_value) &&
                std::fabs(constant.double_value) < 1e15) {
                stream << std::fixed << std::setprecision(0)
                       << constant.double_value;
            } else {
                stream << std::setprecision(17) << constant.double_value;
            }
            return stream.str();
        }
        case ConstantKind::Bool:
            return constant.bool_value ? "true" : "false";
        case ConstantKind::Text:
            return constant.text_utf8;
        case ConstantKind::Resource:
        case ConstantKind::Unknown:
            return "len=" + std::to_string(constant.bytes.size());
    }
    return {};
}

std::unordered_map<std::uint32_t, const Assembly*> assembly_index(
    const ProgramSegment& program) {
    std::unordered_map<std::uint32_t, const Assembly*> index;
    index.reserve(program.assemblies.size());
    for (const Assembly& assembly : program.assemblies) {
        index.emplace(assembly.tag, &assembly);
    }
    return index;
}

std::string owner_name_for(
    const std::unordered_map<std::uint32_t, const Assembly*>& assemblies,
    std::uint32_t owner) {
    const auto found = assemblies.find(owner);
    return found == assemblies.end() ? std::string()
                                     : found->second->name;
}

PublicMethod make_method(
    const Method& method,
    const std::unordered_map<std::uint32_t, const Assembly*>& assemblies) {
    PublicMethod out;
    out.tag = method.tag;
    out.owner = method.owner;
    out.attr = method.attr;
    out.return_type = method.return_type;
    out.name = method.name;
    out.owner_name = owner_name_for(assemblies, method.owner);
    out.params = make_params(method.params);
    return out;
}

}  // namespace

ModulePublicOptions ModulePublicOptions::legacy_import() {
    ModulePublicOptions options;
    options.use_public_actions = false;
    options.fallback_class_flag = true;
    options.include_inherited_methods = false;
    options.exclude_imported_ranges = false;
    options.legacy_name_public = true;
    options.include_private_class_methods = true;
    options.include_windows = true;
    return options;
}

bool module_range_contains(std::uint32_t first, std::uint32_t count,
                           std::uint32_t tag) noexcept {
    const std::uint32_t first_space = space_of(first);
    const std::uint32_t tag_space = space_of(tag);
    if (first_space != tag_space &&
        !(is_constant_space(first_space) && is_constant_space(tag_space))) {
        return false;
    }
    const std::uint64_t first_low = first & 0xFFFFFFu;
    const std::uint64_t tag_low = tag & 0xFFFFFFu;
    return tag_low >= first_low && tag_low - first_low < count;
}

PublicSurface collect_public_surface(const ProgramSegment& program,
                                     const ModuleInfo* module_info,
                                     const ModulePublicOptions& options) {
    return collect_public_surface(program, module_info, nullptr, options);
}

PublicSurface collect_public_surface(const ProgramSegment& program,
                                     const ModuleInfo* module_info,
                                     const ResourceSegment* resource,
                                     const ModulePublicOptions& options) {
    PublicSurface surface;
    surface.windows_exposed = options.include_windows;
    if (!surface.windows_exposed) {
        surface.windows_reason = "EC module windows are private";
    }

    const auto assemblies = assembly_index(program);

    // 0x0B action=1：模块真正导出的公开类。没有 action=1 时回退 attr&1。
    std::unordered_set<std::uint32_t> public_classes;
    if (options.use_public_actions && module_info != nullptr) {
        for (const PublicAction& action : module_info->public_actions) {
            if (!public_action_is_export(action.action)) continue;
            if (symbol_excluded(module_info, options, action.tag)) continue;
            public_classes.insert(action.tag);
            ++surface.public_action_count;
        }
    }
    if (public_classes.empty() && options.fallback_class_flag) {
        for (const Assembly& assembly : program.assemblies) {
            if (!is_class_assembly(assembly.tag)) continue;
            if (!class_attr_is_public(assembly.attr)) continue;
            if (symbol_excluded(module_info, options, assembly.tag)) continue;
            public_classes.insert(assembly.tag);
        }
    }

    // 目标方法按 owner 分组，避免类 × 方法 × 祖先的重复扫描。
    std::unordered_map<std::uint32_t, std::vector<const Method*>> by_owner;
    by_owner.reserve(program.assemblies.size());
    for (const Method& method : program.methods) {
        by_owner[method.owner].push_back(&method);
    }

    // 公开类：自身公开方法 + 祖先闭包（含私有基类）公开方法。
    for (const Assembly& assembly : program.assemblies) {
        if (!is_class_assembly(assembly.tag)) continue;
        if (public_classes.find(assembly.tag) == public_classes.end()) {
            continue;
        }
        PublicClass cls;
        cls.tag = assembly.tag;
        cls.base = assembly.base;
        cls.attr = assembly.attr;
        cls.name = assembly.name;

        std::unordered_set<std::uint32_t> seen_tags;
        std::unordered_set<std::string> seen_names;
        const auto add_methods_of = [&](std::uint32_t owner, bool inherited,
                                        std::uint32_t inherited_from) {
            const auto found = by_owner.find(owner);
            if (found == by_owner.end()) return;
            for (const Method* method : found->second) {
                if (!method_is_public(method->attr)) continue;
                if (symbol_excluded(module_info, options, method->tag)) {
                    continue;
                }
                if (!seen_tags.insert(method->tag).second) continue;
                // 子类同名方法覆盖祖先方法（不重复展示）；无名方法不去重。
                if (!method->name.empty() &&
                    !seen_names.insert(method->name).second) {
                    continue;
                }
                PublicMethod out = make_method(*method, assemblies);
                out.inherited = inherited;
                out.inherited_from = inherited_from;
                cls.methods.push_back(std::move(out));
            }
        };

        add_methods_of(cls.tag, false, 0);
        if (options.include_inherited_methods) {
            std::unordered_set<std::uint32_t> visited;
            std::uint32_t base = cls.base;
            while (base != 0 && base != kNoBase && visited.insert(base).second) {
                const auto ancestor = assemblies.find(base);
                if (ancestor == assemblies.end()) break;
                add_methods_of(base, true, base);
                base = ancestor->second->base;
            }
        }
        surface.classes.push_back(std::move(cls));
    }

    // 平坦公开子程序：attr&8 且 owner 非 0x49 类空间（含 0x19 窗口程序集，
    // 它们是模块可调用 API；窗口“资源”本身仍不暴露）。
    for (const Method& method : program.methods) {
        if (!method_is_public(method.attr)) continue;
        if (symbol_excluded(module_info, options, method.tag)) continue;
        if (is_class_assembly(method.owner)) {
            // 旧口径：私有类里的公开方法当平坦公开方法。
            if (!options.include_private_class_methods) continue;
            if (public_classes.find(method.owner) != public_classes.end()) {
                continue;  // 已在公开类 methods[] 中
            }
        }
        surface.methods.push_back(make_method(method, assemblies));
    }

    // 常量/资源（资源段 0x400）。
    if (resource != nullptr) {
        for (const Constant& constant : resource->constants) {
            if (symbol_excluded(module_info, options, constant.tag)) continue;
            const bool visible =
                options.legacy_name_public
                    ? !constant.name.empty()
                    : constant_is_public(constant.flags);
            if (!visible) continue;
            if (constant.kind == ConstantKind::Resource) {
                PublicResource entry;
                entry.tag = constant.tag;
                entry.flags = constant.flags;
                entry.name = constant.name;
                entry.bytes = constant.bytes.size();
                surface.resources.push_back(std::move(entry));
            } else {
                PublicConstant entry;
                entry.tag = constant.tag;
                entry.flags = constant.flags;
                entry.name = constant.name;
                entry.kind = constant.kind;
                entry.value_summary = constant_summary(constant);
                surface.constants.push_back(std::move(entry));
            }
        }
    }

    // 全局变量。
    for (const GlobalVar& global : program.globals) {
        if (symbol_excluded(module_info, options, global.tag)) continue;
        const bool visible = options.legacy_name_public
                                 ? !global.name.empty()
                                 : global_is_public(global.flags);
        if (!visible) continue;
        PublicGlobal entry;
        entry.tag = global.tag;
        entry.type_code = global.type_code;
        entry.flags = global.flags;
        entry.name = global.name;
        surface.globals.push_back(std::move(entry));
    }

    // DLL 声明。
    for (const DllCommand& dll : program.dlls) {
        if (!dll_is_public(dll.flag)) continue;
        if (symbol_excluded(module_info, options, dll.tag)) continue;
        PublicDll entry;
        entry.tag = dll.tag;
        entry.flag = dll.flag;
        entry.return_type = dll.return_type;
        entry.name = dll.name;
        entry.dll_name = dll.dll_name;
        entry.function_name = dll.function_name;
        entry.params = make_params(dll.params);
        surface.dlls.push_back(std::move(entry));
    }

    // 用户公开类型（非 0x49 类程序集）。
    for (const TypeDecl& type : program.types) {
        if (!type_is_public(type.flag)) continue;
        if (is_class_assembly(type.tag)) continue;
        if (symbol_excluded(module_info, options, type.tag)) continue;
        PublicType entry;
        entry.tag = type.tag;
        entry.flag = type.flag;
        entry.name = type.name;
        entry.members = make_params(type.members);
        surface.types.push_back(std::move(entry));
    }

    return surface;
}

}  // namespace ecxx::model
