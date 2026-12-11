// ecxx — 模块导入：消费者声明索引、声明桩匹配、EPK 方法扫描
#include "bind/module_import_internal.h"

namespace ecxx::bind {
namespace module_import_detail {


InlineSymbolIndex build_inline_index(const ast::Program& program) {
    InlineSymbolIndex index;
    index.methods.reserve(program.methods.size());
    for (std::uint32_t i = 0; i < program.methods.size(); ++i) {
        const std::string_view name =
            ast::string_at(program, program.methods[i].name);
        if (!name.empty()) index.methods[index.store(name)].push_back(i);
    }
    for (const ast::TypeDecl& type : program.types) {
        const std::string_view name = ast::string_at(program, type.name);
        if (!name.empty()) index.types.emplace(index.store(name), type.tag);
    }
    for (const ast::ConstDecl& constant : program.consts) {
        const std::string_view name = ast::string_at(program, constant.name);
        if (!name.empty()) {
            index.consts.emplace(index.store(name), constant.tag);
        }
    }
    for (std::uint32_t i = 0; i < program.globals.count; ++i) {
        const ast::VarDecl& var = program.vars[program.globals.begin + i];
        const std::string_view name = ast::string_at(program, var.name);
        if (!name.empty()) index.globals.emplace(index.store(name), var.tag);
    }
    for (const ast::DllDecl& dll : program.dlls) {
        const std::string_view name = ast::string_at(program, dll.name);
        if (!name.empty()) index.dlls.emplace(index.store(name), dll.tag);
    }
    for (const ast::Assembly& assembly : program.assemblies) {
        if ((assembly.tag >> 24) != 0x49u) continue;
        const std::string_view name = ast::string_at(program, assembly.name);
        if (!name.empty()) {
            index.assemblies.emplace(index.store(name), assembly.tag);
        }
    }
    return index;
}


ConsumerDeclarations build_consumer_declarations(const ast::Program& consumer,
                                                 std::size_t method_count) {
    ConsumerDeclarations out;
    std::unordered_map<std::uint32_t, std::string> assembly_owner_names;
    for (const ast::Assembly& assembly : consumer.assemblies) {
        assembly_owner_names.emplace(
            assembly.tag,
            normalized_name(ast::string_at(consumer, assembly.name)));
    }
    // 类型码 → 原名（自定义类型 + 类/窗口程序集），用于 v1 形参类型诊断
    // 的按名比较（模块/消费者类型码空间不同，不能只比数值）。
    std::unordered_map<std::uint32_t, std::string> consumer_type_names;
    for (const ast::TypeDecl& type : consumer.types) {
        const std::string name(ast::string_at(consumer, type.name));
        if (!name.empty()) consumer_type_names.emplace(type.tag, name);
    }
    for (const ast::Assembly& assembly : consumer.assemblies) {
        const std::string name(ast::string_at(consumer, assembly.name));
        if (!name.empty()) {
            consumer_type_names.emplace(assembly.tag, name);
        }
    }
    // 消费者声明 TAG 全集（所有格式）。只含导入前的消费者声明：调用方
    // 传入导入前方法数，类型/常量/DLL/全局/程序集同样是导入前快照。
    const auto declare_tag = [&out](std::uint32_t tag) {
        if (tag != 0) out.declared_tags.insert(tag);
    };
    for (std::size_t i = 0; i < method_count && i < consumer.methods.size();
         ++i) {
        declare_tag(consumer.methods[i].tag);
    }
    for (std::size_t i = 0; i < method_count && i < consumer.methods.size();
         ++i) {
        const ast::Method& method = consumer.methods[i];
        if ((method.attr & 0x80u) == 0 || method.tag == 0) continue;
        out.ide_format = true;
        const std::string name(ast::string_at(consumer, method.name));
        out.stub_methods.emplace(method.tag, i);
        out.stub_method_names.emplace(method.tag, name);
        out.stub_tags.emplace(i, method.tag);
        out.stub_param_counts.emplace(i, method.params.count);
        if (method.params.begin <= consumer.vars.size() &&
            method.params.count <= consumer.vars.size() - method.params.begin) {
            std::vector<std::uint32_t> types;
            std::vector<std::string> type_names;
            types.reserve(method.params.count);
            type_names.reserve(method.params.count);
            for (std::uint32_t p = 0; p < method.params.count; ++p) {
                const ast::VarDecl& param =
                    consumer.vars[method.params.begin + p];
                types.push_back(param.type);
                const auto found = consumer_type_names.find(param.type);
                type_names.push_back(found == consumer_type_names.end()
                                         ? std::string()
                                         : found->second);
            }
            out.stub_param_types.emplace(i, std::move(types));
            out.stub_param_type_names.emplace(i, std::move(type_names));
        }
        const auto owner = assembly_owner_names.find(method.owner);
        out.stub_owner_names.emplace(
            i, owner == assembly_owner_names.end() ? std::string()
                                                   : owner->second);
        if (!name.empty()) out.stub_methods_by_name[name].push_back(i);
    }
    for (const ast::TypeDecl& type : consumer.types) {
        declare_tag(type.tag);
        const std::string name(ast::string_at(consumer, type.name));
        if (const std::string key = hidden_stub_key(name, 't'); !key.empty()) {
            out.hidden_stubs[key].push_back(type.tag);
        }
        if (name.empty()) continue;
        out.types.emplace(type.tag, name);
        out.types_by_name[name].push_back(type.tag);
        auto& members = out.type_member_tags[type.tag];
        for (std::uint32_t i = 0; i < type.members.count; ++i) {
            const std::size_t index = type.members.begin + i;
            if (index >= consumer.vars.size()) break;
            const ast::VarDecl& member = consumer.vars[index];
            declare_tag(member.tag);
            const std::string member_name(ast::string_at(consumer, member.name));
            if (!member_name.empty()) {
                members.emplace(member_name, member.tag);
            }
        }
    }
    for (const ast::Assembly& assembly : consumer.assemblies) {
        declare_tag(assembly.tag);
        const std::string name(ast::string_at(consumer, assembly.name));
        if (name.empty()) continue;
        const std::string norm = normalized_name(name);
        const std::uint32_t space = assembly.tag >> 24;
        if (space == 0x49u) {
            out.class_assemblies.emplace(assembly.tag, name);
            out.class_assemblies_by_name[norm].push_back(assembly.tag);
            auto& members = out.class_member_tags[assembly.tag];
            for (std::uint32_t i = 0; i < assembly.members.count; ++i) {
                const std::size_t index = assembly.members.begin + i;
                if (index >= consumer.vars.size()) break;
                const ast::VarDecl& member = consumer.vars[index];
                declare_tag(member.tag);
                const std::string member_name(
                    ast::string_at(consumer, member.name));
                if (!member_name.empty()) {
                    members.emplace(member_name, member.tag);
                }
            }
        } else if (space == 0x19u) {
            out.window_assemblies.emplace(assembly.tag, name);
            out.window_assemblies_by_name[norm].push_back(assembly.tag);
            // 窗口程序集成员（0x15）是消费者自己声明的变量。t2e 默认按
            // 空间从 0x010001 分配时，窗口成员 TAG 可能与模块 .ec 内部
            // 成员 TAG 逐值相撞；add_public_mapping 的 declared_tags 门控
            // 必须能识别这些 TAG，否则模块 Member old→new 映射会改写
            // 消费者窗口成员引用（ECL_10008/10044）。
            for (std::uint32_t i = 0; i < assembly.members.count; ++i) {
                const std::size_t index = assembly.members.begin + i;
                if (index >= consumer.vars.size()) break;
                declare_tag(consumer.vars[index].tag);
            }
        }
    }
    for (const ast::ConstDecl& constant : consumer.consts) {
        declare_tag(constant.tag);
        out.const_flags.emplace(constant.tag, constant.flags);
        const std::string name(ast::string_at(consumer, constant.name));
        if (const std::string key = hidden_stub_key(name, 'c'); !key.empty()) {
            out.hidden_stubs[key].push_back(constant.tag);
        }
        if (name.empty()) continue;
        out.consts.emplace(constant.tag, name);
        out.consts_by_name[name].push_back(constant.tag);
    }
    for (const ast::DllDecl& dll : consumer.dlls) {
        declare_tag(dll.tag);
        out.dll_flags.emplace(
            dll.tag, static_cast<std::uint16_t>(dll.flag & 0xFFFFu));
        const std::string name(ast::string_at(consumer, dll.name));
        if (const std::string key = hidden_stub_key(name, 'd'); !key.empty()) {
            out.hidden_stubs[key].push_back(dll.tag);
        }
        if (name.empty()) continue;
        out.dlls.emplace(dll.tag, name);
        out.dlls_by_name[name].push_back(dll.tag);
    }
    for (std::uint32_t i = 0; i < consumer.globals.count; ++i) {
        const std::size_t index = consumer.globals.begin + i;
        if (index >= consumer.vars.size()) break;
        const ast::VarDecl& var = consumer.vars[index];
        declare_tag(var.tag);
        out.global_flags.emplace(
            var.tag, static_cast<std::uint16_t>(var.flags & 0xFFFFu));
        const std::string name(ast::string_at(consumer, var.name));
        if (const std::string key = hidden_stub_key(name, 'g'); !key.empty()) {
            out.hidden_stubs[key].push_back(var.tag);
        }
        if (name.empty()) continue;
        out.globals.emplace(var.tag, name);
        out.globals_by_name[name].push_back(var.tag);
    }
    return out;
}


bool in_tag_ranges(const TagRanges& ranges, std::uint32_t tag) {
    for (const auto& [first, count] : ranges) {
        if (module_range_contains(first, count, tag)) return true;
    }
    return false;
}


ModuleDeclRanges build_module_decl_ranges(const model::ModuleRecord& record) {
    ModuleDeclRanges ranges;
    for (const model::ModuleSpace& space : record.spaces) {
        if (space.count == 0) continue;
        // 手工构造的样本只写空间字节（低 24 位为 0），不是真实首 TAG，
        // 不能当作区间使用（与 module_tag_ranges 的判据一致）。
        if ((space.tag & 0x00FFFF00u) == 0) continue;
        const std::uint32_t kind = space.tag >> 24;
        TagRanges* target = nullptr;
        switch (kind) {
            case 0x04u: target = &ranges.methods; break;
            case 0x49u: target = &ranges.classes; break;
            case 0x19u: target = &ranges.windows; break;
            case 0x41u: target = &ranges.types; break;
            case 0x18u:
            case 0x28u: target = &ranges.consts; break;
            case 0x0Au: target = &ranges.dlls; break;
            case 0x05u: target = &ranges.globals; break;
            case 0x09u: target = &ranges.assemblies; break;
            default: break;
        }
        if (target == nullptr) continue;
        target->emplace_back(space.tag, space.count);
        ranges.any = true;
    }
    return ranges;
}


// 消费者 0x0C 记录里与模块文件对应的记录（模块路径/名字匹配口径与
// consumer_has_module_record 相同）。返回 nullptr 表示没有 0x0C 记录。
const model::ModuleRecord* find_consumer_module_record(
    std::string_view module_path, std::string_view module_name) {
    const model::ModuleInfo* info = model::active_module_info();
    if (info == nullptr) return nullptr;
    const std::string base =
        common::ascii_lower_copy(file_name_of(strip_dollar(module_path)));
    if (base.empty()) return nullptr;
    const std::string stem = common::ascii_lower_copy(stem_of(base));
    const std::string wanted_name = common::ascii_lower_copy(std::string(module_name));
    for (const model::ModuleRecord& record : info->modules.modules) {
        const std::string record_base =
            common::ascii_lower_copy(file_name_of(strip_dollar(record.path)));
        if (!record_base.empty() && record_base == base) return &record;
        const std::string record_name = common::ascii_lower_copy(record.name);
        if (!wanted_name.empty() && record_name == wanted_name) return &record;
        if (!stem.empty() && record_name == stem) return &record;
    }
    return nullptr;
}


// 模块同名导出实现分组（保持 module.methods 即方法表顺序）。
SameNamePairingIndex build_same_name_pairing_index(
    const ast::Program& module) {
    SameNamePairingIndex index;
    std::unordered_map<std::string_view, std::vector<const ast::Method*>>
        by_name;
    by_name.reserve(module.methods.size() * 2 + 1);
    for (const ast::Method& method : module.methods) {
        // 导出口径：owner 高字节 0x09 的平坦公开方法，且必须有真实实现体
        // （排除模块内部/子模块的 19B 声明桩与私有同名方法）。
        if ((method.owner >> 24) != 0x09u) continue;
        if (!model::method_is_public(method.attr)) continue;
        if (!method_has_implementation(module, method)) continue;
        const std::string_view name = ast::string_at(module, method.name);
        if (name.empty()) continue;
        by_name[name].push_back(&method);
    }
    if (by_name.empty()) return index;
    index.groups.reserve(by_name.size());
    for (const auto& [name, methods] : by_name) {
        SameNameGroup group;
        group.implementations.reserve(methods.size());
        for (const ast::Method* method : methods) {
            SameNameImplementation implementation;
            implementation.method_tag = method->tag;
            implementation.owner = method->owner;
            implementation.param_count = method->params.count;
            group.implementations.push_back(implementation);
        }
        index.groups.emplace(name, std::move(group));
    }
    return index;
}


// 声明桩方法匹配：优先精确 TAG（合成样本/txt 路径 TAG 相等），否则按
// 名字在“本模块 0x0C 区间”内查找未占用的声明桩；同名多候选时用 owner
// 类名（归一化前导 `_`）消歧。仍不唯一则置 ambiguous=true，绝不静默选第一个。
std::size_t match_stub_method(
    const ConsumerDeclarations& declarations, const ModuleDeclRanges& ranges,
    const ClaimedDeclarations& claimed, std::uint32_t module_tag,
    std::uint32_t module_param_count, std::string_view name,
    std::string_view owner_norm, bool owner_qualifiable, bool* ambiguous,
    const StubPairing* pairing,
    std::vector<StubSignatureMismatch>* signature_mismatches,
    ModuleParamTypes* module_param_types,
    const std::unordered_map<std::uint32_t, std::string_view>*
        module_type_names,
    std::vector<StubSignatureMismatch>* type_mismatches,
    std::vector<StubPairingFailure>* pairing_failures) {
    if (ambiguous != nullptr) *ambiguous = false;
    // v1 仅诊断：形参个数一致但类型不同。0 视为未知/通配。只有类型码
    // 确实落在可比较空间时才判定：自定义类型 0x41 / 类程序集 0x49 /
    // 内建标量 0x80。支持库类型码 0x00LLxxxx 的高 16 位是库下标，模块与
    // 消费者库表顺序不同，直接比数值会大量假不匹配，故一律跳过。
    const auto comparable_type = [](std::uint32_t code) {
        const std::uint32_t space = code & 0xFF000000u;
        return space == 0x41000000u || space == 0x49000000u ||
               space == 0x80000000u;
    };
    const auto note_type_mismatch = [&](std::size_t stub_index) {
        if (type_mismatches == nullptr || module_param_types == nullptr) return;
        const auto stub = declarations.stub_param_types.find(stub_index);
        if (stub == declarations.stub_param_types.end()) return;
        const std::vector<std::uint32_t>& param_types =
            module_param_types->get();
        if (stub->second.size() != param_types.size()) {
            return;
        }
        const auto stub_names =
            declarations.stub_param_type_names.find(stub_index);
        for (std::size_t p = 0; p < stub->second.size(); ++p) {
            const std::uint32_t stub_type =
                stub->second[p] & ~0x20000000u;
            const std::uint32_t module_type =
                param_types[p] & ~0x20000000u;
            if (stub_type == 0 || module_type == 0 ||
                stub_type == module_type) {
                continue;
            }
            if (!comparable_type(stub_type) ||
                !comparable_type(module_type)) {
                continue;
            }
            if (stub_names != declarations.stub_param_type_names.end() &&
                p < stub_names->second.size() &&
                module_type_names != nullptr) {
                const std::string& stub_name = stub_names->second[p];
                const auto module_name = module_type_names->find(module_type);
                if (!stub_name.empty() &&
                    module_name != module_type_names->end() &&
                    !module_name->second.empty() &&
                    stub_name == module_name->second) {
                    continue;
                }
            }
            if (type_mismatches->size() >= 32) return;
            const auto tag = declarations.stub_tags.find(stub_index);
            if (tag == declarations.stub_tags.end()) return;
            StubSignatureMismatch entry;
            entry.stub_tag = tag->second;
            entry.stub_index = stub_index;
            entry.name = std::string(name);
            entry.stub_params = static_cast<std::uint32_t>(stub->second.size());
            entry.module_params = static_cast<std::uint32_t>(param_types.size());
            entry.type_mismatch = true;
            entry.param_index = static_cast<std::uint32_t>(p);
            entry.stub_type = stub->second[p];
            entry.module_type = param_types[p];
            type_mismatches->push_back(std::move(entry));
            return;  // 每桩只记第一条
        }
    };
    // 声明桩与模块实现必须形参数一致：消费者 `.e` 的调用点是按声明桩
    // 签名编译的；模块 `.ec` 升级新增必填参数时不能把实现塞进旧签名桩，
    // 否则旧调用点会被参数检查降级（实测 jiedan 模块 #54：桩 2 参 vs
    // 实现 3 参）。零参声明桩（合成/旧格式样本）不携带接口签名，仍按
    // 名字填充（W6b 契约）。
    const auto param_count_matches = [&declarations](
                                         std::size_t stub_index,
                                         std::uint32_t module_params) {
        const auto found = declarations.stub_param_counts.find(stub_index);
        if (found == declarations.stub_param_counts.end()) return true;
        return found->second == 0 || found->second == module_params;
    };
    // 1) 精确 TAG：模块内部 TAG 与消费者声明 TAG 相等（合成/旧格式样本）。
    const auto exact = declarations.stub_methods.find(module_tag);
    if (exact != declarations.stub_methods.end() &&
        claimed.methods.find(exact->second) == claimed.methods.end() &&
        param_count_matches(exact->second, module_param_count)) {
        const auto declared_name =
            declarations.stub_method_names.find(module_tag);
        if (declared_name != declarations.stub_method_names.end() &&
            declared_name->second == name) {
            note_type_mismatch(exact->second);
            return exact->second;
        }
    }
    // 2) 名字 + 记录空间区间（真实 IDE 工程 TAG 不相等）。
    if (name.empty()) return kNoInlineIndex;
    const auto found = declarations.stub_methods_by_name.find(name);
    if (found == declarations.stub_methods_by_name.end()) return kNoInlineIndex;
    std::vector<std::size_t> candidates;
    candidates.reserve(found->second.size());
    // 同一名字在模块记录区间内的全部声明桩（按消费者声明顺序），用于
    // “N == M 时第 i 桩对第 i 实现”的配对；不受已被占用/形参过滤影响。
    std::vector<std::size_t> declared_order;
    declared_order.reserve(found->second.size());
    for (const std::size_t index : found->second) {
        const auto tag = declarations.stub_tags.find(index);
        if (tag == declarations.stub_tags.end()) continue;
        // 真实 IDE 0x0C 记录提供区间；手工/无记录样本没有区间时退化为
        // 全局名字匹配（单模块场景安全，多模块同名由 candidates 歧义诊断）。
        if (!ranges.methods.empty() &&
            !in_tag_ranges(ranges.methods, tag->second)) {
            continue;
        }
        declared_order.push_back(index);
        if (claimed.methods.find(index) != claimed.methods.end()) continue;
        if (!param_count_matches(index, module_param_count)) {
            // 同名、未被占用但形参数不符：模块 `.ec` 与消费者声明桩来自
            // 不同版本/接口的确定性证据。按上限记录（汇总再去重/只列前 3
            // 个示例），避免逐方法刷屏。
            if (signature_mismatches != nullptr &&
                signature_mismatches->size() < 32) {
                const auto counts =
                    declarations.stub_param_counts.find(index);
                if (counts != declarations.stub_param_counts.end()) {
                    StubSignatureMismatch mismatch;
                    mismatch.stub_tag = tag->second;
                    mismatch.stub_index = index;
                    mismatch.name = std::string(name);
                    mismatch.stub_params = counts->second;
                    mismatch.module_params = module_param_count;
                    signature_mismatches->push_back(std::move(mismatch));
                }
            }
            continue;
        }
        candidates.push_back(index);
    }
    if (candidates.empty()) return kNoInlineIndex;
    // 同名多候选失败诊断：模块实现 TAG/owner ↔ 消费者桩 TAG、N/M、原因。
    // 同一名字在多实现/多路径下会重复调用本函数，由调用方按名字去重。
    const auto record_pairing_failure = [&](const char* reason) {
        if (pairing_failures == nullptr || pairing_failures->size() >= 64) {
            return;
        }
        const SameNameGroup* group =
            pairing != nullptr ? pairing->group : nullptr;
        if (declared_order.size() < 2 &&
            (group == nullptr || group->implementations.size() < 2)) {
            return;
        }
        StubPairingFailure failure;
        failure.name = std::string(name);
        failure.reason = reason;
        failure.module_tag = module_tag;
        failure.module_owner =
            pairing != nullptr ? pairing->module_owner : 0;
        failure.stub_count = declared_order.size();
        for (std::size_t i = 0;
             i < declared_order.size() && i < 4; ++i) {
            const auto tag = declarations.stub_tags.find(declared_order[i]);
            if (tag != declarations.stub_tags.end()) {
                failure.stub_tags.push_back(tag->second);
            }
        }
        if (group != nullptr) {
            failure.implementation_count = group->implementations.size();
            for (std::size_t i = 0;
                 i < group->implementations.size() && i < 4; ++i) {
                failure.implementation_tags.push_back(
                    group->implementations[i].method_tag);
                failure.implementation_owners.push_back(
                    group->implementations[i].owner);
            }
        } else if (module_tag != 0) {
            failure.implementation_count = 1;
            failure.implementation_tags.push_back(module_tag);
            failure.implementation_owners.push_back(failure.module_owner);
        }
        pairing_failures->push_back(std::move(failure));
    };
    const bool owner_resolved = owner_qualifiable && !owner_norm.empty();
    if (candidates.size() > 1 && owner_resolved) {
        std::vector<std::size_t> same_owner;
        for (const std::size_t index : candidates) {
            const auto owner = declarations.stub_owner_names.find(index);
            if (owner != declarations.stub_owner_names.end() &&
                owner->second == owner_norm) {
                same_owner.push_back(index);
            }
        }
        if (same_owner.size() == 1) {
            note_type_mismatch(same_owner.front());
            return same_owner.front();
        }
        if (same_owner.size() > 1) candidates = std::move(same_owner);
    }
    if (candidates.size() == 1) {
        note_type_mismatch(candidates.front());
        return candidates.front();
    }
    // 同名桩数 N > 1 且模块同名导出实现数 M == N、签名（形参数）一致时，
    // 按 0x0C 记录/声明顺序一一配对（第一桩对第一实现，与 ECL 一致；
    // 实现体内容不参与判定）。签名不一致时保留多候选并给出精确诊断。
    // owner 消歧成功的类方法不走该规则，避免影响模块 #7 的 owner 链判定。
    const SameNameGroup* group = pairing != nullptr ? pairing->group : nullptr;
    const std::size_t implementation_count =
        group != nullptr ? group->implementations.size() : 0;
    if (!owner_resolved && candidates.size() > 1 && pairing != nullptr &&
        group != nullptr && implementation_count > 1 &&
        implementation_count == declared_order.size() &&
        pairing->implementation_ordinal < declared_order.size()) {
        bool consistent = true;
        for (std::size_t i = 0; i < declared_order.size(); ++i) {
            if (!param_count_matches(declared_order[i],
                                     group->implementations[i].param_count)) {
                consistent = false;
                break;
            }
        }
        if (!consistent) {
            record_pairing_failure("形参签名不一致");
        } else {
            // B100-R8 Q4：ECL 消费者导入含重复子程序（同一模块内同名同
            // 签名多实现）的 `.ec` 时 rc=1 接受，调用按模块顺序命中第一个
            // 实现（探针 q4_call_dup_method：两个 `同名()` 分别返回 1/2，
            // ECL 运行输出 1）。此处不再要求实现体语义等价：N==M 且签名
            // 一致时按 0x0C/方法表顺序一一配对，与 ECL 的选择一致；实现体
            // 不等价本身不是“禁止猜”的证据，反而会让两个声明桩都保留空
            // 实现（调用点误报 PARSE_DISGUISED_CODE）。

            const std::size_t paired =
                declared_order[pairing->implementation_ordinal];
            if (claimed.methods.find(paired) == claimed.methods.end() &&
                param_count_matches(paired, module_param_count)) {
                note_type_mismatch(paired);
                return paired;
            }
            record_pairing_failure("按顺序配对的桩已被其它模块占用");
        }
    } else if (candidates.size() > 1) {
        record_pairing_failure(
            group != nullptr && implementation_count != declared_order.size()
                ? "同名实现数与声明桩数不一致"
                : "同名多候选");
    }
    if (ambiguous != nullptr) *ambiguous = true;
    return kNoInlineIndex;
}



// 同名多候选告警的精确诊断：每个名字一条，最多 3 个示例。包含模块实现
// TAG/owner ↔ 消费者桩 TAG、N（桩数）/M（导出实现数）与失败原因。
std::string format_pairing_failures(
    const std::vector<StubPairingFailure>& failures) {
    std::unordered_set<std::string> seen;
    std::string text;
    std::size_t emitted = 0;
    for (const StubPairingFailure& failure : failures) {
        if (!seen.insert(failure.name).second) continue;
        if (emitted >= 3) break;
        ++emitted;
        text += "；";
        text += failure.name;
        text += "（模块 ";
        if (failure.implementation_tags.empty()) {
            text += "0x" + hex8(failure.module_tag) + " owner 0x" +
                    hex8(failure.module_owner);
        } else {
            for (std::size_t i = 0;
                 i < failure.implementation_tags.size(); ++i) {
                if (i != 0) text += "、";
                text += "0x" + hex8(failure.implementation_tags[i]);
                if (i < failure.implementation_owners.size()) {
                    text += " owner 0x" +
                            hex8(failure.implementation_owners[i]);
                }
            }
        }
        text += " ↔ 桩 ";
        if (failure.stub_tags.empty()) {
            text += "?";
        } else {
            for (std::size_t i = 0; i < failure.stub_tags.size(); ++i) {
                if (i != 0) text += "、";
                text += "0x" + hex8(failure.stub_tags[i]);
            }
        }
        text += "；N=" + std::to_string(failure.stub_count) +
                " M=" + std::to_string(failure.implementation_count) +
                "；";
        text += failure.reason != nullptr ? failure.reason : "同名多候选";
        text += "）";
    }
    return text;
}


// ---------- 0x0D 易包信息段1 ----------
// 格式（真实 .ec 实测，逐字节恰好消费完整段）：按程序段方法表顺序，每个
// 方法一个 u32 n；n=0 表示本模块本地方法；n>0 表示实现位于外部易包，
// 随后紧跟 n 字节 GBK 易包名。段长 = 4×方法数 + Σ名字长度。
// 任何截断/越界/尾部多余字节都必须显式失败，不能当成“全 0”放行。
common::Status parse_epk_method_map(
    std::span<const std::uint8_t> data,
    const std::vector<std::uint32_t>& method_tags,
    std::unordered_map<std::uint32_t, std::string>& out,
    const std::string& path) {
    const auto failure = [&path](std::string message) {
        return common::Status::failure("模块 " + path +
                                       ": 0x0D 易包信息段格式不合法: " +
                                       std::move(message));
    };
    std::size_t position = 0;
    for (const std::uint32_t tag : method_tags) {
        if (data.size() - position < 4) {
            return failure("方法表在段中途耗尽");
        }
        std::uint32_t length = 0;
        for (int shift = 0; shift < 32; shift += 8) {
            length |= static_cast<std::uint32_t>(
                          data[position + static_cast<std::size_t>(shift / 8)])
                      << shift;
        }
        position += 4;
        if (length == 0) continue;
        if (length > data.size() - position) {
            return failure("易包名长度越过段尾");
        }
        const std::string_view raw(
            reinterpret_cast<const char*>(data.data() + position), length);
        auto utf8 = common::gbk_to_utf8(raw);
        if (!utf8.ok()) {
            return failure("易包名 GBK 解码失败: " +
                           utf8.status().message());
        }
        out[tag] = utf8.take();
        position += length;
    }
    if (position != data.size()) {
        return failure("尾部有多余字节 " +
                       std::to_string(data.size() - position));
    }
    return {};
}


// 模块 .ec 的程序集显示名。类程序集直接用 name；普通程序集在 0x300 里
// name 为空，显示名放在 remark 的 `_-@M<` 前缀之后并以 `>` 结尾
//（ECL 10148 文案使用该显示名，例如“程序集_接单系统辅助”）。
std::string module_assembly_display_name(const ast::Program& program,
                                         std::uint32_t owner) {
    constexpr std::string_view kPrefix = "_-@M<";
    for (const ast::Assembly& assembly : program.assemblies) {
        if (assembly.tag != owner) continue;
        std::string name(ast::string_at(program, assembly.name));
        if (!name.empty()) return name;
        std::string remark(ast::string_at(program, assembly.remark));
        if (remark.size() > kPrefix.size() &&
            remark.compare(0, kPrefix.size(), kPrefix) == 0) {
            if (remark.back() == '>') remark.pop_back();
            return remark.substr(kPrefix.size());
        }
        return {};
    }
    return {};
}


void collect_external_epk_calls(
    const ast::Program& module, std::size_t module_index,
    const std::string& module_name,
    const std::unordered_map<std::uint32_t, std::string>& epk_methods,
    const ConsumerDeclarations& declarations,
    const ModuleDeclRanges& decl_ranges, ModuleImportResult& result,
    const ModuleLiveGraph* graph,
    const ReleaseTrimLookup* release_trim,
    const SameNamePairingIndex* same_name_index) {
    if (epk_methods.empty()) return;
    // R15-10：body 闭包扫描已记录每个活方法的 RefKind::Method 边，直接复用
    // （原先这里对全部活方法体再做一次 RecursiveVisitor）。未记录的方法
    // （未解析/解析失败回退）仍走扫描器。
    const bool shared_edges = graph != nullptr && graph->active();
    std::unordered_map<std::uint32_t, const ast::Method*> by_tag;
    if (!shared_edges) {
        by_tag.reserve(module.methods.size() * 2 + 1);
        for (const ast::Method& method : module.methods) {
            by_tag.emplace(method.tag, &method);
        }
    }
    const auto callee_name = [&](std::uint32_t tag) -> std::string_view {
        if (shared_edges) {
            const auto found = graph->by_tag.find(tag);
            if (found == graph->by_tag.end() || found->second.empty()) {
                return {};
            }
            return ast::string_at(
                module, module.methods[found->second.front()].name);
        }
        const auto found = by_tag.find(tag);
        if (found == by_tag.end()) return {};
        return ast::string_at(module, found->second->name);
    };
    // 程序集显示名缓存：原先每个有调用的方法都线性扫描全部程序集
    //（client 模块 #1 14.5k 方法 × 787 程序集）。
    std::unordered_map<std::uint32_t, std::string> owner_display;
    const auto display_name = [&](std::uint32_t owner) -> const std::string& {
        const auto found = owner_display.find(owner);
        if (found != owner_display.end()) return found->second;
        return owner_display
            .emplace(owner, module_assembly_display_name(module, owner))
            .first->second;
    };
    std::unordered_set<std::uint64_t> seen;
    // 只做定位，不实际占用声明桩（真实填充在 merge_one_module 里）。
    const ClaimedDeclarations no_claims;
    ModuleEpkReachability reach;
    reach.module_index = module_index;
    reach.method_tags.reserve(module.methods.size());
    reach.callees.reserve(module.methods.size());
    // 整个模块只构造一次 RecursiveVisitor（其构造会按 arena 大小分配去重
    // 表）；逐方法 reset() 复用。每方法新建会让 client 的 14512 方法退化为
    // O(方法数 × arena)。out 指向每次的临时向量。
    MethodCallScanner scanner(module, release_trim);
    std::vector<std::uint32_t> callees;
    // 同名多候选配对：按方法 TAG 定位当前导出实现在同名组中的序号。
    for (std::size_t method_index = 0;
         method_index < module.methods.size(); ++method_index) {
        const ast::Method& method = module.methods[method_index];
        callees.clear();
        if (shared_edges && graph->has_method_refs(method_index)) {
            const auto refs = graph->method_refs(method_index);
            callees.assign(refs.first, refs.second);
        } else {
            scanner.set_output(callees);
            scanner.reset();
            scanner.visit_stmt(method.body);
        }
        std::sort(callees.begin(), callees.end());
        callees.erase(std::unique(callees.begin(), callees.end()),
                      callees.end());
        reach.method_tags.push_back(method.tag);
        reach.callees.push_back(callees);

        const std::string caller_name(ast::string_at(module, method.name));
        StubPairing pairing;
        pairing.module_owner = method.owner;
        if (same_name_index != nullptr) {
            const SameNameGroup* group =
                same_name_index->find(caller_name);
            if (group != nullptr &&
                SameNamePairingIndex::ordinal_of(
                    *group, method.tag, &pairing.implementation_ordinal)) {
                pairing.group = group;
            }
        }
        std::uint32_t consumer_tag = 0;
        bool ambiguous = false;
        const std::size_t stub_index = match_stub_method(
            declarations, decl_ranges, no_claims, method.tag,
            method.params.count, caller_name, {}, false, &ambiguous,
            &pairing);
        if (stub_index != kNoInlineIndex) {
            const auto tag = declarations.stub_tags.find(stub_index);
            if (tag != declarations.stub_tags.end()) {
                consumer_tag = tag->second;
                reach.entries.emplace_back(consumer_tag, method.tag);
            }
        }
        if (callees.empty()) continue;
        const std::string& caller_assembly = display_name(method.owner);
        for (const std::uint32_t callee_tag : callees) {
            const auto epk = epk_methods.find(callee_tag);
            if (epk == epk_methods.end()) continue;
            const std::uint64_t key =
                (static_cast<std::uint64_t>(method.tag) << 32) | callee_tag;
            if (!seen.insert(key).second) continue;
            ExternalEpkCall call;
            call.module_index = module_index;
            call.module_name = module_name;
            call.caller_assembly = caller_assembly;
            call.caller_method = caller_name;
            call.caller_method_tag = method.tag;
            call.callee_method_tag = callee_tag;
            call.epk_name = epk->second;
            call.callee_method = callee_name(callee_tag);
            call.consumer_caller_tag = consumer_tag;
            result.external_epk_calls.push_back(std::move(call));
        }
    }
    if (!reach.method_tags.empty()) {
        result.epk_reachability.push_back(std::move(reach));
    }
}



// 类型/类/常量/DLL/全局的按名匹配：区间过滤 + 未占用 + 唯一。
std::uint32_t match_declared_tag(
    const std::unordered_map<std::string, std::vector<std::uint32_t>>& by_name,
    const TagRanges& ranges, const std::unordered_set<std::uint32_t>& claimed,
    std::string_view name, bool* ambiguous) {
    if (ambiguous != nullptr) *ambiguous = false;
    if (ranges.empty() || name.empty()) return 0;
    const auto found = by_name.find(std::string(name));
    if (found == by_name.end()) return 0;
    std::uint32_t match = 0;
    for (const std::uint32_t tag : found->second) {
        if (claimed.find(tag) != claimed.end()) continue;
        if (!in_tag_ranges(ranges, tag)) continue;
        if (match != 0) {
            if (ambiguous != nullptr) *ambiguous = true;
            return 0;
        }
        match = tag;
    }
    return match;
}


// R20/A5：非 IDE（t2e 生成）消费者的“本模块声明桩”匹配。
// t2e 会在消费者 `.e` 里为模块公开符号写下声明桩：本模块 0x0C 区间内的
// TAG、`hidden_name(序号,kind,旧TAG)` 隐藏名、或带导入标记（常量 flags&4、
// 全局 flags&0x200、DLL flag&4）。导入模块时若不复用这些桩，就会为同一
// 符号再克隆一份同名声明，`check` 报 DECL_DUPLICATE。
// 只接受正向证据：候选名必须等于克隆名（或整串隐藏名），再要求
// TAG ∈ 本模块区间 / 隐藏名格式 / 导入标记三者之一。多个候选 → ambiguous，
// 不复用（保持严格报错）；消费者自身的同名声明不满足任一证据，仍然报错。
std::uint32_t match_module_decl_stub(
    const std::unordered_map<std::string, std::vector<std::uint32_t>>& by_name,
    const std::unordered_map<std::string, std::vector<std::uint32_t>>&
        hidden_by_key,
    const TagRanges& ranges, const std::unordered_set<std::uint32_t>& claimed,
    std::string_view clone_name, std::string_view hidden_key,
    const std::unordered_map<std::uint32_t, std::uint16_t>* flags,
    std::uint16_t marker, bool* ambiguous) {
    if (ambiguous != nullptr) *ambiguous = false;
    std::vector<std::uint32_t> candidates;
    const auto consider = [&](std::uint32_t tag, bool hidden_evidence) {
        if (tag == 0) return;
        if (claimed.find(tag) != claimed.end()) return;
        bool evidence = hidden_evidence || in_tag_ranges(ranges, tag);
        if (!evidence && flags != nullptr && marker != 0) {
            const auto found = flags->find(tag);
            if (found != flags->end() && (found->second & marker) != 0) {
                evidence = true;
            }
        }
        if (!evidence) return;
        for (const std::uint32_t existing : candidates) {
            if (existing == tag) return;
        }
        candidates.push_back(tag);
    };
    if (!clone_name.empty()) {
        const auto found = by_name.find(std::string(clone_name));
        if (found != by_name.end()) {
            for (const std::uint32_t tag : found->second) {
                consider(tag, false);
            }
        }
    }
    if (!hidden_key.empty()) {
        const auto found = hidden_by_key.find(std::string(hidden_key));
        if (found != hidden_by_key.end()) {
            for (const std::uint32_t tag : found->second) {
                consider(tag, true);
            }
        }
    }
    if (candidates.size() == 1) return candidates[0];
    if (candidates.size() > 1 && ambiguous != nullptr) *ambiguous = true;
    return 0;
}


// 在消费者自身的声明里找同名、有真实实现体、且不是此前导入副本的方法。
// 0x80 是 ECL 模块声明的“实现不在本 .e”标志：带该位的同名方法是外部声明，
// 不能据此认定模块已内联。ranges 非空时还要求方法 TAG 落在 0x0C 记录的
// 模块 TAG 区间内（IDE 格式的精确判据）。
std::uint32_t find_inline_method(
    const ast::Program& consumer, const InlineSymbolIndex& index,
    const ImportedTags& imported, const TagRanges* ranges,
    std::string_view name) {
    const auto found = index.methods.find(name);
    if (found == index.methods.end()) return kNoInlineIndex;
    std::uint32_t match = kNoInlineIndex;
    for (const std::uint32_t i : found->second) {
        const ast::Method& method = consumer.methods[i];
        if ((method.attr & 0x80u) != 0) continue;
        if (method.body == 0) continue;
        if (imported.contains(method.tag)) continue;
        if (ranges != nullptr && !in_tag_ranges(*ranges, method.tag)) continue;
        if (match != kNoInlineIndex) return kNoInlineIndex;  // 同名多份：不判定
        match = i;
    }
    return match;
}


// 0x0C 记录中可用的模块 TAG 区间（手工构造的样本可能只写空间字节，
// 低 24 位为 0，此时不可用，退回按名字判定）。
TagRanges module_tag_ranges() {
    TagRanges ranges;
    const model::ModuleInfo* info = model::active_module_info();
    if (info == nullptr) return ranges;
    for (const model::ModuleRecord& record : info->modules.modules) {
        for (const model::ModuleSpace& space : record.spaces) {
            if (space.count == 0) continue;
            // 手工构造的样本只写空间字节（0x04/0x41/0x49…），不是真实首
            // TAG；真实 IDE 记录的首 TAG 低 16 位非 0（序数从 0x010001 起）。
            if ((space.tag & 0x00FFFF00u) == 0) continue;
            ranges.emplace_back(space.tag, space.count);
        }
    }
    return ranges;
}


// 模块 `.ec` 自身 0x0C 记录里的全部 TAG 区间（= 它内联的被导入子模块声明
// 所占区间）。被合并模块的自身方法/类型不落在这些区间内，因此可用它精确
// 判定“这是一个子模块声明”，再做跨模块按名复用/回绑。
TagRanges build_submodule_tag_ranges(const model::ModuleInfo& info) {
    TagRanges ranges;
    for (const model::ModuleRecord& record : info.modules.modules) {
        for (const model::ModuleSpace& space : record.spaces) {
            if (space.count == 0) continue;
            if ((space.tag & 0x00FFFF00u) == 0) continue;
            ranges.emplace_back(space.tag, space.count);
        }
    }
    return ranges;
}


void add_module_mapping(ModuleImportResult& result, std::uint32_t old_tag,
                        std::uint32_t new_tag, ast::RefKind kind,
                        bool apply_to_consumer) {
    ModuleTagMapping mapping;
    mapping.old_tag = old_tag;
    mapping.new_tag = new_tag;
    mapping.kind = kind;
    mapping.apply_to_consumer = apply_to_consumer;
    result.tag_map.push_back(mapping);
}



// 消费者 .e 已把某模块的符号内联（self_mod.e：0x0C 记录 + 完整实现体）时，
// 再次 import 会产生同名/双份方法（codegen: ambiguous user method tag）。
// 判定依据：存在匹配的 0x0C 记录，且该模块的多数公开方法与消费者已有实现
// 同名；判定成立则跳过合并，只登记 old→内联 TAG 映射供引用重映射。
bool skip_inlined_module(
    ast::Program& consumer, const ast::Program& module,
    const std::string& path, const std::string& name,
    std::size_t module_index, const InlineSymbolIndex& index,
    const ImportedTags& imported,
    const std::unordered_map<std::uint32_t, std::string>& epk_methods,
    std::uint32_t module_startup_tag, ModuleImportResult& result) {
    if (!consumer_has_module_record(path, name)) return false;
    TagRanges ranges = module_tag_ranges();
    const TagRanges* range_filter = ranges.empty() ? nullptr : &ranges;

    // P5：一次扫描同时记录“可参与映射”的方法下标（非空名），后续映射
    // 复用该列表，不再重复遍历模块方法表；名字改用 string_view，避免为
    // 44k 个模块方法各构造一份临时 std::string。
    // R14-7/P2：第一遍已算出的内联命中下标随方法下标一起保存，映射遍
    // 直接复用，模块被跳过时不再重复哈希查找。
    struct NamedMethod {
        std::uint32_t index = 0;
        std::uint32_t inline_at = kNoInlineIndex;
    };
    std::vector<NamedMethod> named_methods;
    named_methods.reserve(module.methods.size());
    std::size_t exported = 0;
    std::size_t matched = 0;
    for (std::size_t method_index = 0; method_index < module.methods.size();
         ++method_index) {
        const ast::Method& method = module.methods[method_index];
        const std::string_view method_name =
            ast::string_at(module, method.name);
        if (method_name.empty()) continue;
        const std::uint32_t at = find_inline_method(
            consumer, index, imported, range_filter, method_name);
        named_methods.push_back(
            NamedMethod{static_cast<std::uint32_t>(method_index), at});
        if (!model::method_is_public(method.attr)) continue;
        // 模块窗口程序集方法（0x19）作为窗口资源随消费者 `.e` 带出，
        // 不能据此判定整份模块实现已内联（否则平坦/类公开方法桩会失去
        // 实现填充）。
        if ((method.owner >> 24) == 0x19u) continue;
        ++exported;
        if (at != kNoInlineIndex) ++matched;
    }
    if (exported == 0 || matched == 0 || matched * 2 < exported) {
        return false;
    }

    // 引用可能仍按模块旧 TAG（lib=0xFFFE）书写：按名字映射到内联副本。
    // A（B16-3）：这些映射只供模块侧解析（0x0D EPK 调用者 TAG），不得
    // 应用到消费者 AST——消费者的同名 TAG 与模块旧 TAG 数值相同但是另一个
    // 符号（modclsB4：消费者 `测试` 0x04010002 = 模块 `加法` 0x04010002），
    // 按裸 TAG 改写会把消费者自己的调用改成模块方法（ECL_10002）。
    constexpr bool kModuleSideOnly = false;
    const auto find_type = [&index](std::string_view n) {
        const auto found = index.types.find(n);
        return found == index.types.end() ? 0u : found->second;
    };
    for (const NamedMethod& named : named_methods) {
        const ast::Method& method = module.methods[named.index];
        if (named.inline_at == kNoInlineIndex) continue;
        const std::string_view method_name =
            ast::string_at(module, method.name);
        const bool ctor_dtor =
            method_name == "_初始化" || method_name == "_销毁";
        if (!model::method_is_public(method.attr) && !ctor_dtor) continue;
        add_module_mapping(result, method.tag,
                           consumer.methods[named.inline_at].tag,
                           ast::RefKind::Method, kModuleSideOnly);
    }
    // G2：模块整体跳过合并时，0x0D 标记的外部易包方法仍必须登记为
    // ExternalEpkMethod（module_tag/consumer_tag/EPK 名/方法名）。否则
    // `.e + 0x0C` 的 IDE 消费者（内联 19B 空桩）会静默走本地空桩，
    // 无法派发到 EPK 实现（docs/reference/epk-runtime-signature-mismatch.md §5.2）。
    if (!epk_methods.empty()) {
        for (const ast::Method& method : module.methods) {
            const auto epk = epk_methods.find(method.tag);
            if (epk == epk_methods.end()) continue;
            const std::string method_name(
                ast::string_at(module, method.name));
            if (method_name.empty()) continue;
            const std::uint32_t at = find_inline_method(
                consumer, index, imported, range_filter, method_name);
            if (at == kNoInlineIndex) continue;
            ExternalEpkMethod record;
            record.module_index = module_index;
            record.module_tag = method.tag;
            record.consumer_tag = consumer.methods[at].tag;
            record.consumer_index = at;
            record.epk_name = epk->second;
            record.method_name = method_name;
            result.external_epk_methods.push_back(std::move(record));
        }
    }
    for (const ast::TypeDecl& type : module.types) {
        const std::string_view type_name = ast::string_at(module, type.name);
        if (type_name.empty() || !model::type_is_public(type.flag)) continue;
        const std::uint32_t at = find_type(type_name);
        if (at != 0) {
            add_module_mapping(result, type.tag, at, ast::RefKind::Type,
                               kModuleSideOnly);
        }
    }
    for (const ast::ConstDecl& constant : module.consts) {
        const std::string_view const_name =
            ast::string_at(module, constant.name);
        if (const_name.empty()) continue;
        const auto found = index.consts.find(const_name);
        if (found == index.consts.end()) continue;
        add_module_mapping(result, constant.tag, found->second,
                           ast::RefKind::Constant, kModuleSideOnly);
    }
    for (const ast::DllDecl& dll : module.dlls) {
        const std::string_view dll_name = ast::string_at(module, dll.name);
        if (dll_name.empty() || !model::dll_is_public(dll.flag)) continue;
        const auto found = index.dlls.find(dll_name);
        if (found == index.dlls.end()) continue;
        add_module_mapping(result, dll.tag, found->second, ast::RefKind::Dll,
                           kModuleSideOnly);
    }
    for (std::uint32_t i = 0; i < module.globals.count; ++i) {
        const ast::VarDecl& var = module.vars[module.globals.begin + i];
        const std::string_view var_name = ast::string_at(module, var.name);
        if (var_name.empty()) continue;
        const auto found = index.globals.find(var_name);
        if (found == index.globals.end()) continue;
        add_module_mapping(result, var.tag, found->second,
                           ast::RefKind::Variable, kModuleSideOnly);
    }
    for (const ast::Assembly& assembly : module.assemblies) {
        if ((assembly.tag >> 24) != 0x49u) continue;
        const std::string_view assembly_name =
            ast::string_at(module, assembly.name);
        if (assembly_name.empty()) continue;
        const auto found = index.assemblies.find(assembly_name);
        if (found == index.assemblies.end()) continue;
        add_module_mapping(result, assembly.tag, found->second,
                           ast::RefKind::Type, kModuleSideOnly);
    }

    // C19-3：整份模块已内联时，模块 `_启动子程序` 的实现体也在消费者
    // AST 里，但不会经过 merge_one_module 的启动 TAG 记录（那条路径只处理
    // 真正合并的模块）。EPK/LinkImage 启动桩仍需按 0x0C 顺序调用它，
    // 否则嵌套模块（A5→B5）只执行消费者启动方法。
    //
    // 只在能确定消费者确有非声明体实现时记录，任何一步不成立就跳过：
    //   1) 模块侧启动方法：library_tail[1] TAG，缺失时按原名/备注 `_-@S<…>`
    //      回退；实现体必须存在，多个候选视为歧义；
    //   2) 消费者 0x0C 记录里“方法数 == 模块方法数”的 0x04 空间，按
    //      `space.tag + 方法序号` 映射；
    //   3) 映射失败时用隐藏名 `__ecmod<N>_m_<模块旧 TAG>` 兜底；
    //   4) 最终 TAG 在消费者方法表中必须是有实现体的方法。
    {
        std::size_t startup_index = module.methods.size();
        bool ambiguous = false;
        for (std::size_t i = 0; i < module.methods.size(); ++i) {
            const ast::Method& method = module.methods[i];
            if (!method_has_implementation(module, method)) continue;
            bool is_startup = false;
            if (module_startup_tag != 0) {
                is_startup = method.tag == module_startup_tag;
            } else {
                const std::string_view method_name =
                    ast::string_at(module, method.name);
                if (method_name == "_启动子程序" ||
                    method_name == "启动子程序") {
                    is_startup = true;
                } else if (method_name.empty()) {
                    const std::string_view remark =
                        ast::string_at(module, method.remark);
                    is_startup = remark == "_-@S<_启动子程序>" ||
                                 remark == "_-@S<启动子程序>";
                }
            }
            if (!is_startup) continue;
            if (startup_index != module.methods.size()) {
                ambiguous = true;  // 多个候选：不猜
                break;
            }
            startup_index = i;
        }
        if (!ambiguous && startup_index < module.methods.size()) {
            std::uint32_t mapped = 0;
            const model::ModuleRecord* record =
                find_consumer_module_record(path, name);
            if (record != nullptr) {
                const std::uint32_t ordinal =
                    static_cast<std::uint32_t>(startup_index);
                for (const model::ModuleSpace& space : record->spaces) {
                    if ((space.tag >> 24) != 0x04u) continue;
                    // 手工构造样本只写空间字节，无法做区间映射。
                    if ((space.tag & 0x00FFFF00u) == 0) continue;
                    if (space.count != module.methods.size()) continue;
                    if (ordinal >= space.count) continue;
                    const std::uint32_t candidate = space.tag + ordinal;
                    bool implemented = false;
                    for (const ast::Method& method : consumer.methods) {
                        if (method.tag != candidate) continue;
                        if (!method_has_implementation(consumer, method)) {
                            continue;
                        }
                        implemented = true;
                        break;
                    }
                    if (implemented) {
                        mapped = candidate;
                        break;
                    }
                }
            }
            if (mapped == 0) {
                const std::string wanted = hidden_name(
                    module_index, "m", module.methods[startup_index].tag);
                for (const ast::Method& method : consumer.methods) {
                    if (ast::string_at(consumer, method.name) != wanted) {
                        continue;
                    }
                    if (!method_has_implementation(consumer, method)) continue;
                    mapped = method.tag;
                    break;
                }
            }
            if (mapped != 0) result.module_startup_tags.push_back(mapped);
        }
    }

    result.warnings.push_back(
        "模块 #" + std::to_string(module_index) + "「" + name +
        "」的符号已内联在输入 .e 中（0x0C 记录 + 同名实现），跳过重复导入: " +
        path);
    return true;
}


// 消费者存在“无 TAG、仅按名字”指向模块符号的引用时，不能仅凭 TAG 无交集
// 判定模块不可达（名字绑定可能命中模块符号）。
bool has_name_only_module_refs(const ast::Program& consumer) {
    for (const ast::Ref& ref : consumer.arena.refs) {
        if (ref.bound == 0) continue;
        if (ref.lib != 0xFFFEu && ref.kind != ast::RefKind::Module &&
            ref.kind != ast::RefKind::Member) {
            continue;
        }
        if (ref.tag == 0 && ref.name != 0) return true;
    }
    return false;
}


bool module_shares_consumer_tags(
    const ast::Program& module,
    const std::unordered_set<std::uint32_t>& consumer_tags) {
    const auto hit = [&consumer_tags](std::uint32_t tag) {
        return tag != 0 && consumer_tags.find(tag) != consumer_tags.end();
    };
    for (const ast::Method& method : module.methods) {
        if (hit(method.tag)) return true;
    }
    for (const ast::VarDecl& var : module.vars) {
        if (hit(var.tag)) return true;
    }
    for (const ast::TypeDecl& type : module.types) {
        if (hit(type.tag)) return true;
    }
    for (const ast::ConstDecl& constant : module.consts) {
        if (hit(constant.tag)) return true;
    }
    for (const ast::DllDecl& dll : module.dlls) {
        if (hit(dll.tag)) return true;
    }
    for (const ast::Assembly& assembly : module.assemblies) {
        if (hit(assembly.tag) || hit(assembly.base) || hit(assembly.attr)) {
            return true;
        }
    }
    for (const ast::Window& window : module.windows) {
        if (hit(window.asm_tag) || hit(window.self_tag)) return true;
    }
    return false;
}


// 修正后的裁剪判据（默认填充路径）：消费者声明的符号 TAG（方法声明桩
// `attr&0x80`、类型、类程序集、窗口程序集、常量、DLL、全局）落在本模块
// 0x0C 记录的对应区间内，即“本模块至少有一个符号被消费者声明/使用”。
// 真实 IDE 工程里模块内部 TAG（`.ec` 的 0x0401....）与消费者 TAG
//（0x04C6....）永不相等，只有记录区间能把两个空间对应起来——这与
// match_stub_method 的按名/区间匹配、collect_external_epk_calls 的
// 声明桩定位是同一口径。方法声明桩是主要判据（填充实现体），其余符号
// 保证类型/常量等复用声明不被错误裁剪。没有 0x0C 记录时返回 false，
// 由调用方退回旧的 TAG 交集判据（合成样本/TAG 相等的旧格式）。
bool module_declares_consumer_symbols(
    const ConsumerDeclarations& declarations, const ModuleDeclRanges& ranges) {
    if (!ranges.any) return false;
    for (const auto& entry : declarations.stub_tags) {
        if (in_tag_ranges(ranges.methods, entry.second)) return true;
    }
    for (const auto& entry : declarations.types) {
        if (in_tag_ranges(ranges.types, entry.first)) return true;
    }
    for (const auto& entry : declarations.class_assemblies) {
        if (in_tag_ranges(ranges.classes, entry.first)) return true;
    }
    for (const auto& entry : declarations.window_assemblies) {
        if (in_tag_ranges(ranges.windows, entry.first)) return true;
    }
    for (const auto& entry : declarations.consts) {
        if (in_tag_ranges(ranges.consts, entry.first)) return true;
    }
    for (const auto& entry : declarations.dlls) {
        if (in_tag_ranges(ranges.dlls, entry.first)) return true;
    }
    for (const auto& entry : declarations.globals) {
        if (in_tag_ranges(ranges.globals, entry.first)) return true;
    }
    return false;
}

}  // namespace module_import_detail
}  // namespace ecxx::bind
