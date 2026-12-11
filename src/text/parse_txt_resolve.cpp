// ecxx — parse_txt 名字解析/收尾（批 53 从 parse_txt.cpp 拆出）。
#include "text/parse_txt_internal.h"

namespace ecxx::text {

void ProjectParser::normalize_libraries() {
    std::vector<std::string> normalized;
    normalized.push_back("krnln");
    for (const std::string& name : library_names_) {
        if (name.empty()) continue;
        if (std::find(normalized.begin(), normalized.end(), name) ==
            normalized.end()) {
            normalized.push_back(name);
        }
    }
    library_names_ = std::move(normalized);
}

void ProjectParser::resolve_pending() {
    normalize_libraries();
    build_library_command_catalog();

    std::unordered_set<std::uint32_t> window_assembly_1based;
    std::unordered_set<std::string> window_property_names;
    collect_window_implicit_receivers(window_assembly_1based,
                                      window_property_names);

    // 变量 TAG → 类型码（成员命令按接收者类型精确解析；O(1) 查找）。
    std::unordered_map<std::uint32_t, std::uint32_t> var_type_by_tag;
    var_type_by_tag.reserve(result_.program.vars.size() * 2 + 1);
    for (const VarDecl& variable : result_.program.vars) {
        var_type_by_tag.emplace(variable.tag, variable.type);
    }

    for (const PendingRef& pending : pending_) {
        if (pending.cancelled) continue;
        resolve_pending_ref(pending, var_type_by_tag, window_assembly_1based,
                            window_property_names);
    }
    // 继承 pending 也在此完成。
    resolve_base_pending_list();
}

// 命令目录：名字 → (库下标, 命令序号)。元数据按需从 .fne/.fnr 读取；
// 找不到库只记录警告，未解析名字仍按容错规则处理。
void ProjectParser::build_library_command_catalog() {
    LibMetadataSet& set = libmeta_set_;
    const auto load_library = [&set, this](const std::string& name) {
        if (set.load(name, project_dir_)) return;
        ParseContext ctx;
        warn(name, ctx, "支持库元数据不可用，命令名按索引回退: " + name, false);
    };
    load_library("krnln");
    for (const std::string& name : library_names_) load_library(name);
    libmeta_ok_ = set.find("krnln") != nullptr;

    // `command_lookup_` 是裸名（无接收者）调用目录。ECL 裸名优先命中全局
    // （非成员）库命令：同名成员命令不能遮蔽后加载库的全局命令。典型样本
    // `取文本(...)`：krnln#489 是文本类型成员命令（category=-1），
    // spec#12 才是全局格式化命令；原 `.e` 该调用 REF 为 spec#12。文本
    // 只有名字，若按库顺序 first-wins 会误绑 krnln 成员命令，codegen 在
    // 非窗口程序集报“requires a receiver”。因此非成员条目覆盖先登记的
    // 成员条目，成员只在没有任何同名非成员命令时兜底；显式接收者路径
    // 用的 `member_command_lookup_` 不受影响。
    std::unordered_set<std::string> non_member_command_names;
    const auto add_library = [&set, this, &non_member_command_names](
                                  std::string_view name,
                                  std::uint16_t lib_index) {
        const LibMetadata* metadata = set.find(name);
        if (metadata == nullptr) return;
        if (library_commands_.size() <= lib_index) {
            library_commands_.resize(static_cast<std::size_t>(lib_index) + 1);
            library_member_commands_.resize(
                static_cast<std::size_t>(lib_index) + 1);
        }
        for (std::size_t i = 0; i < metadata->command_count(); ++i) {
            const std::string* command = metadata->command_name(
                static_cast<std::uint32_t>(i));
            if (command == nullptr) continue;
            const auto key =
                std::make_pair(lib_index, static_cast<std::uint32_t>(i));
            const bool member =
                metadata->is_member(static_cast<std::uint32_t>(i));
            if (!member) {
                if (non_member_command_names.insert(*command).second) {
                    // 覆盖此前可能登记的成员命令；同名非成员仍按库顺序取
                    // 第一个（insert().second 为 false 时不覆盖）。
                    command_lookup_[*command] = key;
                }
            } else if (non_member_command_names.count(*command) == 0) {
                command_lookup_.emplace(*command, key);
            }
            library_commands_[lib_index].emplace(
                *command, static_cast<std::uint32_t>(i));
            if (member) {
                member_command_lookup_.emplace(*command, key);
                library_member_commands_[lib_index].emplace(
                    *command, static_cast<std::uint32_t>(i));
            }
        }
        for (std::size_t i = 0; i < metadata->constant_count(); ++i) {
            const std::string* constant = metadata->constant_name(
                static_cast<std::uint32_t>(i));
            if (constant != nullptr) lib_constant_names_.insert(*constant);
        }
        // 元素型类型（如 eGrid `表格常量.文本型`）：`#类型.元素` → 0x23。
        for (const libmeta::DataTypeInfo& type : metadata->info->types) {
            for (const libmeta::DataTypeElementInfo& element :
                 type.elements) {
                const std::uint32_t raw_element = element.index + 1u;
                if (raw_element == 0) continue;
                TypeEnumLookup lookup{lib_index, type.index, raw_element};
                const auto add_key = [&](std::string_view type_name,
                                         std::string_view element_name) {
                    if (type_name.empty() || element_name.empty()) return;
                    std::string key(type_name);
                    key.push_back('.');
                    key.append(element_name);
                    library_element_lookup_.emplace(std::move(key), lookup);
                };
                add_key(type.name, element.name);
                add_key(type.name, element.eg_name);
                add_key(type.eg_name, element.name);
                add_key(type.eg_name, element.eg_name);
            }
        }
    };
    for (std::size_t i = 0; i < library_names_.size(); ++i) {
        add_library(library_names_[i], static_cast<std::uint16_t>(i));
    }
    if (library_names_.empty()) add_library("krnln", 0);
}

// 窗口程序集隐式接收者：裸属性名（`标题 ＝ “X”`）由 bind 改写为
// Member(窗口对象, 属性)，parse 阶段不应报“未找到目标”。关联规则与
// text::assign_window_tags / bind 的隐式接收者一致：类名、`_<窗口名>`
// 后缀、`_<窗口名>_` 方法前缀。属性表来自本机 krnln（类型 0 窗口）。
void ProjectParser::collect_window_implicit_receivers(
    std::unordered_set<std::uint32_t>& window_assembly_1based,
    std::unordered_set<std::string>& window_property_names) {
    LibMetadataSet& set = libmeta_set_;
    if (const LibMetadata* krnln = set.find("krnln");
        krnln != nullptr && krnln->valid() && !krnln->info->types.empty()) {
        for (const libmeta::DataTypePropertyInfo& property :
             krnln->info->types[0].properties) {
            if (!property.name.empty()) {
                window_property_names.insert(property.name);
            }
            if (!property.eg_name.empty()) {
                window_property_names.insert(property.eg_name);
            }
        }
    }
    if (!window_property_names.empty()) {
        const auto string_of = [this](ast::StringId id) {
            return std::string(ast::string_at(result_.program, id));
        };
        const auto assembly_index_by_name =
            [this, &string_of](std::string_view name) -> std::uint32_t {
            for (std::size_t i = 0; i < result_.program.assemblies.size();
                 ++i) {
                if (string_of(result_.program.assemblies[i].name) == name) {
                    return static_cast<std::uint32_t>(i);
                }
            }
            return UINT32_MAX;
        };
        const auto text_ends_with = [](std::string_view text,
                                       std::string_view suffix) {
            return text.size() >= suffix.size() &&
                   text.compare(text.size() - suffix.size(), suffix.size(),
                                suffix) == 0;
        };
        for (const ParseTxtWindow& window : result_.windows) {
            std::uint32_t index = UINT32_MAX;
            if (!window.class_name.empty()) {
                index = assembly_index_by_name(window.class_name);
            }
            if (index == UINT32_MAX) {
                for (std::size_t i = 0;
                     i < result_.program.assemblies.size(); ++i) {
                    const std::string name =
                        string_of(result_.program.assemblies[i].name);
                    if (name == window.name ||
                        (name.size() > window.name.size() + 1 &&
                         name[name.size() - window.name.size() - 1] == '_' &&
                         text_ends_with(name, window.name))) {
                        index = static_cast<std::uint32_t>(i);
                        break;
                    }
                }
            }
            if (index == UINT32_MAX) {
                const std::string prefix = "_" + window.name + "_";
                for (std::size_t i = 0;
                     i < result_.program.assemblies.size() && index == UINT32_MAX;
                     ++i) {
                    for (const Method& method : result_.program.methods) {
                        if (method.owner !=
                            result_.program.assemblies[i].tag) {
                            continue;
                        }
                        if (string_of(method.name).rfind(prefix, 0) == 0) {
                            index = static_cast<std::uint32_t>(i);
                            break;
                        }
                    }
                }
            }
            if (index != UINT32_MAX) {
                window_assembly_1based.insert(index + 1);
            }
        }
    }
}

// pending 接收者表达式 → (库下标, 0 基类型下标)（仅处理裸变量
// `变量.成员命令(...)`）。
std::optional<std::pair<std::uint16_t, std::uint32_t>>
ProjectParser::receiver_library(
    ExprId id, std::uint32_t assembly_1based,
    const std::unordered_map<std::uint32_t, std::uint32_t>& var_type_by_tag) {
    const Expr* expr = ast::expr_at(result_.program, id);
    if (expr == nullptr || expr->kind != ExprKind::RefExpr) {
        return std::nullopt;
    }
    const Ref* ref = ast::ref_at(result_.program, expr->ref);
    if (ref == nullptr || ref->kind != RefKind::Variable) {
        return std::nullopt;
    }
    std::uint32_t tag = ref->tag;
    if (tag == 0 && ref->name != 0) {
        const std::string name(
            ast::string_at(result_.program, ref->name));
        for (const auto& scope : method_scopes_) {
            const auto found = scope.find(name);
            if (found != scope.end()) {
                tag = found->second;
                break;
            }
        }
        if (tag == 0 && assembly_1based != 0 &&
            assembly_1based - 1 < assembly_scopes_.size()) {
            const auto& scope = assembly_scopes_[assembly_1based - 1];
            const auto found = scope.find(name);
            if (found != scope.end()) tag = found->second;
        }
        if (tag == 0) {
            const auto found = global_ids_.find(name);
            if (found != global_ids_.end()) tag = found->second;
        }
    }
    const auto type = var_type_by_tag.find(tag);
    if (type == var_type_by_tag.end()) return std::nullopt;
    constexpr std::uint32_t kArrayFlag = 0x20000000u;
    constexpr std::uint32_t kBasicBase = 0x80000000u;
    const std::uint32_t bare = type->second & ~kArrayFlag;
    if (bare == 0 || (bare & kBasicBase) != 0) return std::nullopt;
    const std::uint32_t high = (bare >> 16) & 0xFFFFu;
    if (high == 0 || high >= 0x4000u) return std::nullopt;
    const std::uint32_t low = bare & 0xFFFFu;
    if (low == 0) return std::nullopt;
    return std::make_pair(static_cast<std::uint16_t>(high - 1u),
                          low - 1u);
}

void ProjectParser::resolve_pending_ref(
    const PendingRef& pending,
    const std::unordered_map<std::uint32_t, std::uint32_t>& var_type_by_tag,
    const std::unordered_set<std::uint32_t>& window_assembly_1based,
    const std::unordered_set<std::string>& window_property_names) {
    Ref* ref = pending.ref != 0 && pending.ref <= result_.program.arena.refs.size()
                   ? &result_.program.arena.refs[pending.ref - 1]
                   : nullptr;
    bool resolved = false;
    switch (pending.kind) {
        case PendingKind::Variable:
            resolve_variable_pending(pending, ref, resolved);
            break;
        case PendingKind::Call:
        case PendingKind::MemberCall:
            resolve_call_pending(pending, ref, resolved, var_type_by_tag);
            break;
        case PendingKind::TypeEnum:
            resolve_type_enum_pending(pending, ref, resolved);
            break;
        case PendingKind::Constant:
            resolve_constant_pending(pending, ref, resolved);
            break;
        case PendingKind::SubPtr:
            resolve_subptr_pending(pending, ref, resolved);
            break;
        case PendingKind::Base:
            resolve_base_pending(pending, ref, resolved);
            break;
    }
    const bool implicit_window_property =
        !resolved && pending.kind == PendingKind::Variable &&
        pending.assembly != 0 &&
        window_assembly_1based.count(pending.assembly) != 0 &&
        window_property_names.count(pending.name) != 0;
    if (!resolved && !implicit_window_property) {
        warn_unresolved_pending(pending);
    }
}

void ProjectParser::resolve_variable_pending(const PendingRef& pending,
                                             Ref* ref, bool& resolved) {
    std::uint32_t tag = 0;
    if (pending.method != 0 &&
        pending.method - 1 < method_scopes_.size()) {
        const auto found =
            method_scopes_[pending.method - 1].find(pending.name);
        if (found != method_scopes_[pending.method - 1].end()) {
            tag = found->second;
            resolved = true;
        }
    }
    if (!resolved && pending.assembly != 0 &&
        pending.assembly - 1 < assembly_scopes_.size()) {
        const auto& scope =
            assembly_scopes_[pending.assembly - 1];
        const auto found = scope.find(pending.name);
        if (found != scope.end()) {
            tag = found->second;
            resolved = true;
        }
    }
    if (!resolved) {
        const auto found = global_ids_.find(pending.name);
        if (found != global_ids_.end()) {
            tag = found->second;
            resolved = true;
        }
    }
    if (!resolved && window_names_.count(pending.name) != 0) {
        // 窗口对象不是普通变量：`.e` 通路里这类引用是
        // RefKind::Window，由 bind 按窗口表写入 self_tag。txt
        // 通路必须在名字解析时就切换种类，否则 bind 走变量
        // 解析并报“局部/参数/程序集成员/全局均无同名变量”。
        if (ref != nullptr) {
            ref->kind = RefKind::Window;
            ref->lib = 0;
        }
        resolved = true;
    }
    if (resolved && ref != nullptr) ref->tag = tag;
}

void ProjectParser::resolve_call_pending(
    const PendingRef& pending, Ref* ref, bool& resolved,
    const std::unordered_map<std::uint32_t, std::uint32_t>& var_type_by_tag) {
    if (ref == nullptr) return;
    // 成员命令：先按接收者变量的库类型查该库命令名。ECL 对
    // `记录集变量.关闭()` 取 eDB#16；全局按名查找会误取 krnln#540
    // （r31 s4o 证据）。
    if (pending.kind == PendingKind::MemberCall) {
        const auto receiver = receiver_library(
            pending.receiver, pending.assembly, var_type_by_tag);
        if (receiver &&
            receiver->first < library_commands_.size()) {
            const std::uint16_t library = receiver->first;
            std::uint32_t command_index = 0;
            bool hit = false;
            // 优先按接收者数据类型的命令表（LIB_DATA_TYPE.cmd_indices）
            // 选同名命令：eDB `记录集.关闭()` = 16，`数据库连接.关闭()` = 3。
            if (library < library_names_.size()) {
                const LibMetadata* metadata =
                    libmeta_set_.find(library_names_[library]);
                if (metadata != nullptr &&
                    receiver->second <
                        metadata->info->types.size()) {
                    const libmeta::DataTypeInfo& type =
                        metadata->info->types[receiver->second];
                    for (const std::uint32_t candidate :
                         type.cmd_indices) {
                        const std::string* name =
                            metadata->command_name(candidate);
                        if (name != nullptr &&
                            *name == pending.name) {
                            command_index = candidate;
                            hit = true;
                            break;
                        }
                    }
                }
            }
            if (!hit) {
                const auto& member_table =
                    library_member_commands_[library];
                const auto member =
                    member_table.find(pending.name);
                if (member != member_table.end()) {
                    command_index = member->second;
                    hit = true;
                } else {
                    const auto& any_table =
                        library_commands_[library];
                    const auto any =
                        any_table.find(pending.name);
                    if (any != any_table.end()) {
                        command_index = any->second;
                        hit = true;
                    }
                }
            }
            if (hit) {
                ref->kind = library == 0 ? RefKind::Core
                                         : RefKind::Lib;
                ref->lib = library;
                ref->tag = command_index;
                resolved = true;
            }
        }
    }
    if (resolved) return;
    const auto method = method_name_ids_.find(pending.name);
    const auto dll = dll_name_ids_.find(pending.name);
    const auto command = command_lookup_.find(pending.name);
    const auto member_command =
        pending.kind == PendingKind::MemberCall
            ? member_command_lookup_.find(pending.name)
            : member_command_lookup_.end();
    if (member_command != member_command_lookup_.end()) {
        ref->kind = member_command->second.first == 0
                        ? RefKind::Core
                        : RefKind::Lib;
        ref->lib = member_command->second.first;
        ref->tag = member_command->second.second;
        resolved = true;
    } else if (command != command_lookup_.end() &&
               pending.kind == PendingKind::MemberCall) {
        ref->kind = command->second.first == 0 ? RefKind::Core
                                               : RefKind::Lib;
        ref->lib = command->second.first;
        ref->tag = command->second.second;
        resolved = true;
    } else if (method != method_name_ids_.end()) {
        ref->kind = RefKind::Method;
        ref->lib = kLibUser;
        ref->tag = method->second;
        resolved = true;
    } else if (dll != dll_name_ids_.end()) {
        ref->kind = RefKind::Dll;
        ref->lib = kLibDll;
        ref->tag = dll->second;
        resolved = true;
    } else if (command != command_lookup_.end()) {
        ref->kind = command->second.first == 0 ? RefKind::Core
                                               : RefKind::Lib;
        ref->lib = command->second.first;
        ref->tag = command->second.second;
        resolved = true;
    } else if (pending.name == "字节集到文本") {
        // ECL 5.7 的 krnln 没有“字节集到文本”命令；t2e 落成同一
        // TAG（681 UTF8到文本），ECL 实际语义是 UTF-8→GBK 转换。
        // ecxx 的 txt/.e 两条通路都按 681 库命令发射（B1），不再
        // 内联 GBK 原样拷贝，保证同一源码在 ECL 下输出一致。
        ref->kind = RefKind::Core;
        ref->lib = 0;
        ref->tag = 681;  // krnln UTF8到文本
        ref->bound = 1;
        resolved = true;
    } else if (!libmeta_ok_) {
        // 没有库元数据时无法区分库命令与外部名字，不刷警告。
        resolved = true;
    }
}

void ProjectParser::resolve_type_enum_pending(const PendingRef& pending,
                                              Ref* ref, bool& resolved) {
    if (ref == nullptr) return;
    // 工程常量优先（与原 `#名` 语义一致）。
    const auto constant = const_name_ids_.find(pending.name);
    if (constant != const_name_ids_.end()) {
        ref->kind = RefKind::Constant;
        ref->tag = constant->second;
        resolved = true;
        return;
    }
    // 支持库元素型类型：`#表格常量.文本型` → 0x23
    // code=(库+1)<<16|(类型+1)，raw_element=元素下标+1。
    const auto element =
        library_element_lookup_.find(pending.name);
    if (element != library_element_lookup_.end() &&
        pending.expr != 0) {
        if (Expr* expr =
                ast::expr_at(result_.program, pending.expr);
            expr != nullptr) {
            const TypeEnumLookup& lookup = element->second;
            ref->kind = RefKind::TypeEnum;
            ref->lib = lookup.library;
            ref->tag =
                (static_cast<std::uint32_t>(lookup.library + 1u)
                 << 16) |
                (lookup.type_index + 1u);
            ref->bound = 1;
            expr->kind = ExprKind::Literal;
            expr->lit_kind = static_cast<std::uint8_t>(
                LitKind::TypeEnum);
            expr->u32b = lookup.type_index;
            expr->u32c = lookup.raw_element;
            resolved = true;
        }
    }
    if (!resolved && lib_constant_names_.count(pending.name) != 0) {
        ref->kind = RefKind::Constant;
        resolved = true;
    }
}

void ProjectParser::resolve_constant_pending(const PendingRef& pending,
                                             Ref* ref, bool& resolved) {
    if (ref == nullptr) return;
    const auto constant = const_name_ids_.find(pending.name);
    if (constant != const_name_ids_.end()) {
        ref->kind = RefKind::Constant;
        ref->tag = constant->second;
        resolved = true;
    } else if (lib_constant_names_.count(pending.name) != 0) {
        ref->kind = RefKind::Constant;
        resolved = true;
    }
}

void ProjectParser::resolve_subptr_pending(const PendingRef& pending,
                                           Ref* ref, bool& resolved) {
    if (ref == nullptr) return;
    const auto method = method_name_ids_.find(pending.name);
    if (method != method_name_ids_.end()) {
        ref->kind = RefKind::SubPtr;
        ref->tag = method->second;
        resolved = true;
    }
}

void ProjectParser::resolve_base_pending(const PendingRef& pending, Ref* ref,
                                         bool& resolved) {
    (void)ref;
    if (pending.assembly == 0 ||
        pending.assembly - 1 >= result_.program.assemblies.size()) {
        return;
    }
    // `.继承` 的目标本来就是类：模块导入的 0x49 公开类只播种在
    // class_type_ids_（seed_imported_names），不在 assembly_name_ids_。
    // 未命中程序集名表时按类名回退，保证 `.继承 模块类` 能落到
    // `.e` 的 base 字段（B16-3 t2e 模块类继承）。
    std::uint32_t base_tag = 0;
    const auto assembly_found =
        assembly_name_ids_.find(pending.name);
    if (assembly_found != assembly_name_ids_.end()) {
        base_tag = assembly_found->second;
    } else {
        const auto class_found = class_type_ids_.find(pending.name);
        if (class_found != class_type_ids_.end()) {
            base_tag = class_found->second;
        }
    }
    if (base_tag != 0) {
        result_.program.assemblies[pending.assembly - 1].base =
            base_tag;
        resolved = true;
    }
}

void ProjectParser::warn_unresolved_pending(const PendingRef& pending) {
    const char* suffix = "";
    switch (pending.kind) {
        case PendingKind::Variable: suffix = "（变量/参数）"; break;
        case PendingKind::Call: suffix = "（子程序）"; break;
        case PendingKind::MemberCall: suffix = "（成员命令）"; break;
        case PendingKind::Constant: suffix = "（常量）"; break;
        case PendingKind::TypeEnum: suffix = "（常量）"; break;
        case PendingKind::SubPtr: suffix = "（子程序指针）"; break;
        case PendingKind::Base: suffix = "（基类）"; break;
    }
    ParseContext ctx;
    ctx.file = pending.file;
    ctx.line = pending.line;
    ctx.method = pending.method;
    ctx.assembly = pending.assembly;
    warn(pending.name, ctx,
         "未找到目标" + std::string(suffix) + ": " + pending.name, true,
         pending.ref);
}

void ProjectParser::resolve_base_pending_list() {
    for (const BasePending& base : base_pending_) {
        if (base.assembly_index >= result_.program.assemblies.size()) continue;
        // 与 PendingKind::Base 同口径：类名表（含导入模块类）作为回退。
        std::uint32_t base_tag = 0;
        const auto found = assembly_name_ids_.find(base.name);
        if (found != assembly_name_ids_.end()) {
            base_tag = found->second;
        } else {
            const auto class_found = class_type_ids_.find(base.name);
            if (class_found != class_type_ids_.end()) {
                base_tag = class_found->second;
            }
        }
        if (base_tag != 0) {
            result_.program.assemblies[base.assembly_index].base = base_tag;
        } else {
            ParseContext ctx;
            ctx.file = base.file;
            ctx.line = base.line;
            warn(base.name, ctx, "未找到基类: " + base.name, true);
        }
    }
}

void ProjectParser::finish_program() {
    // 全局变量统一追加到 vars 末尾，Range 保持连续。
    const std::uint32_t globals_begin =
        static_cast<std::uint32_t>(result_.program.vars.size());
    for (const VarDecl& decl : pending_globals_) {
        result_.program.vars.push_back(decl);
    }
    result_.program.globals.begin = globals_begin;
    result_.program.globals.count = static_cast<std::uint32_t>(
        result_.program.vars.size() - globals_begin);
    result_.global_module = pending_global_modules_;
    result_.global_module.resize(result_.program.globals.count, 0);

    result_.program.libraries.reserve(library_names_.size());
    for (const std::string& name : library_names_) {
        result_.program.libraries.push_back(builder_.intern(name));
    }
    result_.support_libs = library_names_;
    result_.unresolved = unresolved_;
    result_.declared_vars = declared_vars_;
    result_.raw_lines = raw_lines_;
}

// R12：模块完整导入后，把新增公开符号按原名字登记进 parse 名称表。
// 项目声明已经先入表（`emplace` 不覆盖），模块只补缺；同名冲突留给

void ProjectParser::seed_imported_names(const ImportedBoundaries& before) {
    ast::Program& program = result_.program;
    const auto hidden = [](std::string_view name) {
        return name.rfind("__ecmod", 0) == 0;
    };
    const auto visible = [&hidden](std::string_view name) {
        return !name.empty() && !hidden(name);
    };

    // 平坦程序集方法（owner==0 或 0x09 空间）与模块窗口程序集的公开
    // 方法（0x19）播种裸名：ECL 消费者可直接 `弹出 ()` 调用模块公开窗口
    // 方法（W6b 实测）。类（0x49）方法仍不播种：裸调用不得跨类命中，
    // 成员调用由 bind 按接收者解析。
    for (std::size_t i = before.methods; i < program.methods.size(); ++i) {
        const Method& method = program.methods[i];
        if ((method.attr & 0x8u) == 0) continue;
        const std::string name(ast::string_at(program, method.name));
        if (!visible(name)) continue;
        const std::uint32_t space = method.owner >> 24;
        if (method.owner != 0 && space != 0x09u && space != 0x19u) continue;
        method_name_ids_.emplace(name, method.tag);
    }
    for (std::size_t i = before.types; i < program.types.size(); ++i) {
        const TypeDecl& type = program.types[i];
        if ((type.flag & 0x1u) == 0) continue;
        const std::string name(ast::string_at(program, type.name));
        if (!visible(name)) continue;
        type_ids_.emplace(name, type.tag);
    }
    for (std::size_t i = before.assemblies; i < program.assemblies.size();
         ++i) {
        const Assembly& assembly = program.assemblies[i];
        if ((assembly.tag >> 24) != 0x49u) continue;
        const std::string name(ast::string_at(program, assembly.name));
        if (!visible(name)) continue;
        class_type_ids_.emplace(name, assembly.tag);
    }
    for (std::size_t i = before.consts; i < program.consts.size(); ++i) {
        const std::string name(ast::string_at(program, program.consts[i].name));
        if (!visible(name)) continue;
        const_name_ids_.emplace(name, program.consts[i].tag);
    }
    for (std::size_t i = before.dlls; i < program.dlls.size(); ++i) {
        const DllDecl& dll = program.dlls[i];
        if ((dll.flag & 0x2u) == 0) continue;
        const std::string name(ast::string_at(program, dll.name));
        if (!visible(name)) continue;
        dll_name_ids_.emplace(name, dll.tag);
    }
    // 模块全局变量由 import 追加到 `program.globals` 区间末尾；begin 在
    // finish_program 已固化，导入只扩展 count。
    if (program.globals.begin == before.globals_begin) {
        const std::uint64_t start =
            static_cast<std::uint64_t>(program.globals.begin) +
            before.globals_count;
        const std::uint64_t end =
            static_cast<std::uint64_t>(program.globals.begin) +
            program.globals.count;
        for (std::uint64_t i = start;
             i < end && i < program.vars.size(); ++i) {
            const std::string name(
                ast::string_at(program, program.vars[i].name));
            if (!visible(name)) continue;
            global_ids_.emplace(name, program.vars[i].tag);
        }
    }
}

// W11：`{...}` 在 txt 中既可能是数组字面量，也可能是字节集字面量，取决于
// 使用位置的目标类型。此前 codegen 在每个目标点各自兜底识别；这里按
// 赋值目标/返回类型/用户/DLL 形参/库命令形参统一打 ArrayHint，AST 自带
// 上下文信息。只标记**直接**作为值/实参的数组字面量；不改变元素内容，

// 非成员点式调用的字节回环（批 45）。
//
// ECL 的 `.e` 对 `X.[DLL:...](...)` 这类**非成员命令**的点式写法使用
// “普通语句调用 + 段 3 点号标记”：`6A ... 36 1D 38 <X> 37 ... 01`，
// 即首实参是普通变量引用（1D，登记段 3），不是接收者（裸 38、省略 36）。
// 文本形态 `X.命令(...)` 无法从语法上区分“接收者”与“首实参”，必须在
// 名字绑定完成后按目标种类还原：
//   - Dll 命令 → 非成员；
//   - Core/Lib 命令 → libmeta `is_member()`；
//   - 用户方法 → owner 是类程序集（0x49）才是成员；
//   - 其余种类（模块方法等）不改，避免猜错。
// 只还原 `member_style=Dot` 且 receiver 确实位于 kids 首位的调用；
// member 点式调用（receiver_stmt/receiver_expr）保持原样。
void ProjectParser::demote_non_member_dot_calls() {
    ast::Program& program = result_.program;
    std::unordered_set<std::uint32_t> class_tags;
    class_tags.reserve(class_assembly_tags_.size());
    for (const std::uint32_t tag : class_assembly_tags_) class_tags.insert(tag);

    std::unordered_map<std::uint32_t, std::uint32_t> method_owner;
    method_owner.reserve(program.methods.size());
    for (const ast::Method& method : program.methods) {
        method_owner.emplace(method.tag, method.owner);
    }

    std::vector<const LibMetadata*> lib_metadata(library_names_.size(),
                                                 nullptr);
    for (std::size_t i = 0; i < library_names_.size(); ++i) {
        lib_metadata[i] = libmeta_set_.find(library_names_[i]);
    }

    const auto is_member_target = [&](const Ref& ref) -> bool {
        // 未绑定（parse_txt 只登记了名字、留给 bind 按接收者类型消歧）
        // 不能按名字猜成员性：例如 `x.到文本(...)` 可能解析为类方法。
        if (ref.bound == 0) return true;
        switch (ref.kind) {
            case RefKind::Dll:
                return false;
            case RefKind::Core:
            case RefKind::Lib: {
                if (ref.module_lib != ast::kNoModuleLibrary) return true;
                if (ref.lib >= lib_metadata.size()) return true;
                const LibMetadata* metadata = lib_metadata[ref.lib];
                if (metadata == nullptr || metadata->command(ref.tag) == nullptr) {
                    return true;  // 元数据缺失不猜
                }
                return metadata->is_member(ref.tag);
            }
            case RefKind::Method: {
                const auto found = method_owner.find(ref.tag);
                if (found == method_owner.end()) return true;
                return class_tags.count(found->second) != 0 ||
                       (found->second >> 24) == 0x49u;
            }
            default:
                return true;  // 其它种类改不动，保持现状
        }
    };

    const auto should_demote = [&](std::uint32_t ref_id, ExprId receiver,
                                   Range kids) -> bool {
        if (receiver == 0 || kids.count == 0) return false;
        if (kids.begin >= program.arena.expr_children.size()) return false;
        if (program.arena.expr_children[kids.begin] != receiver) return false;
        const Ref* ref = ast::ref_at(program, ref_id);
        return ref != nullptr && !is_member_target(*ref);
    };

    // 语句先处理，并记下被 CallStmt 共享的 extra：语句的 CallStmt 与
    // 解析期临时 CallExpr 共用同一个 NodeExtra，表达式阶段不能再改写它
    // （否则 call_kind 会被覆盖成 Expr）。
    std::unordered_set<std::uint32_t> stmt_extras;
    std::unordered_set<std::uint32_t> demoted_stmt_extras;
    for (ast::Stmt& stmt : program.arena.stmts) {
        if (stmt.kind != ast::StmtKind::CallStmt) continue;
        if (stmt.extra != 0) stmt_extras.insert(stmt.extra);
        if (stmt.extra == 0 || stmt.extra > program.arena.extras.size()) {
            continue;
        }
        ast::NodeExtra& extra = program.arena.extras[stmt.extra - 1];
        const auto kind = static_cast<ast::CallKind>(extra.call_kind);
        if (kind != ast::CallKind::ReceiverExpr &&
            kind != ast::CallKind::ReceiverStmt) {
            continue;
        }
        if (extra.member_style != static_cast<std::uint8_t>(MemberStyle::Dot)) {
            continue;
        }
        if (!should_demote(stmt.ref, stmt.expr_a, stmt.kids)) continue;
        stmt.expr_a = 0;
        extra.call_kind = static_cast<std::uint8_t>(ast::CallKind::Stmt);
        demoted_stmt_extras.insert(stmt.extra);
    }
    for (ast::Expr& expr : program.arena.exprs) {
        if (expr.kind != ExprKind::CallExpr) continue;
        if (expr.extra == 0 || expr.extra > program.arena.extras.size()) {
            continue;
        }
        if (stmt_extras.count(expr.extra) != 0) {
            // 语句的解析期临时 CallExpr：语句已降级时同步清 expr_a，
            // 否则 CLI 的 mark_receiver_source 会把首实参误标成裸 38。
            if (demoted_stmt_extras.count(expr.extra) != 0) expr.expr_a = 0;
            continue;
        }
        ast::NodeExtra& extra = program.arena.extras[expr.extra - 1];
        const auto kind = static_cast<ast::CallKind>(extra.call_kind);
        if (kind != ast::CallKind::ReceiverExpr &&
            kind != ast::CallKind::ReceiverStmt) {
            continue;
        }
        if (extra.member_style != static_cast<std::uint8_t>(MemberStyle::Dot)) {
            continue;
        }
        if (!should_demote(expr.ref, expr.expr_a, expr.kids)) continue;
        expr.expr_a = 0;
        extra.call_kind = static_cast<std::uint8_t>(ast::CallKind::Expr);
    }
}

// T12：声明参数未提供时按声明个数补空实参（ECL IDE 形态）。

void ProjectParser::pad_declared_arguments() {
    ast::Program& program = result_.program;
    std::unordered_map<std::uint32_t, const ast::DllDecl*> dlls;
    dlls.reserve(program.dlls.size() * 2 + 1);
    for (const ast::DllDecl& dll : program.dlls) dlls.emplace(dll.tag, &dll);
    std::vector<const LibMetadata*> lib_metadata(library_names_.size(),
                                                 nullptr);
    for (std::size_t i = 0; i < library_names_.size(); ++i) {
        lib_metadata[i] = libmeta_set_.find(library_names_[i]);
    }

    const auto declared_count = [&](const ast::Ref& ref,
                                    bool& skip) -> std::uint32_t {
        skip = false;
        switch (ref.kind) {
            case ast::RefKind::Method: {
                // IDE 对**用户方法**调用不补声明参数空实参（edge 实测：
                // `集_edge.创建 (取窗口句柄 ())` 声明 4 参、只给 1 参，
                // 原始 `.e` 无任何 `16`；152 处部分实参调用均不补，
                // 零实参的 `edge_检查组件库版本 ()` 也不补）。
                // 只有库命令/成员命令按声明参数补（见下）。
                skip = true;
                return 0;
            }
            case ast::RefKind::Dll: {
                const auto found = dlls.find(ref.tag);
                if (found == dlls.end()) return 0;
                return found->second->params.count;
            }
            case ast::RefKind::Lib:
            case ast::RefKind::Core: {
                if (ref.lib >= lib_metadata.size()) return 0;
                const LibMetadata* meta = lib_metadata[ref.lib];
                if (meta == nullptr) return 0;
                const libmeta::CommandInfo* command = meta->command(ref.tag);
                if (command == nullptr || command->varargs()) return 0;
                return static_cast<std::uint32_t>(command->args.size());
            }
            default:
                skip = true;
                return 0;
        }
    };

    // 补齐空实参打上 `u8c=1` 标记（Expr.u8c 仅此用途）：bind 改绑到
    // 用户方法后需要识别“哪些 16 是 pad 补的”，显式空实参（u8c=0）保持。
    const auto pad_empty = [this, &program]() -> ast::ExprId {
        const ast::ExprId id = make_literal_empty();
        ast::Expr* expr = ast::expr_at(program, id);
        if (expr != nullptr) expr->u8c = 1;
        return id;
    };
    // 成员命令的接收者既写 expr_a 又放在 kids 首位（parse_txt 约定，
    // emit_e 的 call_receiver_in_args 据此识别），补空实参只能补声明参数
    // 之外的部分。
    const auto receiver_in_args = [&program](ast::ExprId receiver,
                                             ast::Range kids) {
        return receiver != 0 && kids.count != 0 &&
               kids.begin < program.arena.expr_children.size() &&
               program.arena.expr_children[kids.begin] == receiver;
    };
    const auto pad = [&](const ast::Ref* ref, ast::ExprId receiver,
                         ast::ExprId expr_id) {
        if (ref == nullptr) return;
        ast::Expr* expr = ast::expr_at(program, expr_id);
        if (expr == nullptr || expr->kind != ExprKind::CallExpr) return;
        bool skip = false;
        const std::uint32_t declared = declared_count(*ref, skip);
        if (skip || declared == 0) return;
        const ast::Range kids = expr->kids;
        const std::uint32_t start = receiver_in_args(receiver, kids) ? 1u : 0u;
        if (kids.count - start >= declared) return;
        std::vector<ast::ExprId> args;
        args.reserve(start + declared);
        for (std::uint32_t i = 0; i < kids.count; ++i) {
            args.push_back(program.arena.expr_children[kids.begin + i]);
        }
        while (args.size() < start + declared) {
            // make_literal_empty 追加 arena.exprs，可能使上面取得的 expr
            // 指针失效；下面按 expr_id 重新获取后再写 kids。
            args.push_back(pad_empty());
        }
        expr = ast::expr_at(program, expr_id);
        if (expr == nullptr) return;
        expr->kids = builder_.add_expr_children(
            std::span<const ast::ExprId>(args.data(), args.size()));
    };

    std::function<void(ast::StmtId, int)> walk_stmt;
    std::function<void(ast::ExprId, int)> walk_expr;
    walk_expr = [&](ast::ExprId id, int depth) {
        if (id == 0 || depth > 256) return;
        ast::Expr* expr = ast::expr_at(program, id);
        if (expr == nullptr) return;
        if (expr->kind == ExprKind::CallExpr) {
            // pad 可能追加 arena.exprs 使 expr 指针失效，参数先取副本。
            const ast::RefId ref_id = expr->ref;
            const ast::ExprId receiver = expr->expr_a;
            pad(ast::ref_at(program, ref_id), receiver, id);
            expr = ast::expr_at(program, id);
            if (expr == nullptr) return;
            walk_expr(receiver, depth + 1);
            // 递归中的补空实参同样会追加 arena.exprs，重新获取。
            expr = ast::expr_at(program, id);
            if (expr == nullptr) return;
        }
        switch (expr->kind) {
            case ExprKind::CallExpr:
            case ExprKind::Array:
            case ExprKind::Binary:
            case ExprKind::Unary: {
                // 孩子区间先取副本：递归补空实参可能使 expr 失效。
                const ast::Range kids = expr->kids;
                for (std::uint32_t i = 0; i < kids.count; ++i) {
                    if (kids.begin + i >=
                        program.arena.expr_children.size()) {
                        break;
                    }
                    const ast::ExprId child =
                        program.arena.expr_children[kids.begin + i];
                    walk_expr(child, depth + 1);
                }
                break;
            }
            case ExprKind::Member:
                walk_expr(expr->expr_a, depth + 1);
                break;
            case ExprKind::Index: {
                // 两次递归之间 expr 可能失效，expr_b 先取副本。
                const ast::ExprId left = expr->expr_a;
                const ast::ExprId right = expr->expr_b;
                walk_expr(left, depth + 1);
                walk_expr(right, depth + 1);
                break;
            }
            default:
                break;
        }
    };
    walk_stmt = [&](ast::StmtId id, int depth) {
        if (id == 0 || depth > 256) return;
        const ast::Stmt* stmt = ast::stmt_at(program, id);
        if (stmt == nullptr) return;
        const auto child_expr = [&](std::uint32_t index) -> ast::ExprId {
            if (stmt->kids.begin + index >=
                program.arena.expr_children.size()) {
                return 0;
            }
            return program.arena.expr_children[stmt->kids.begin + index];
        };
        switch (stmt->kind) {
            case StmtKind::Block:
                for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                    walk_stmt(program.arena.stmt_children[stmt->kids.begin + i],
                              depth + 1);
                }
                break;
            case StmtKind::CallStmt: {
                // 语句调用：receiver 在 expr_a，成员命令的接收者同时是
                // kids[0]（见 receiver_in_args）。
                const ast::Ref* ref = ast::ref_at(program, stmt->ref);
                if (ref != nullptr) {
                    bool skip = false;
                    const std::uint32_t declared = declared_count(*ref, skip);
                    const std::uint32_t start =
                        receiver_in_args(stmt->expr_a, stmt->kids) ? 1u : 0u;
                    if (!skip && declared != 0 &&
                        stmt->kids.count - start < declared) {
                        std::vector<ast::ExprId> args;
                        args.reserve(start + declared);
                        for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                            args.push_back(child_expr(i));
                        }
                        while (args.size() < start + declared) {
                            args.push_back(pad_empty());
                        }
                        ast::Stmt* mutable_stmt =
                            ast::stmt_at(program, id);
                        if (mutable_stmt != nullptr) {
                            mutable_stmt->kids =
                                builder_.add_expr_children(
                                    std::span<const ast::ExprId>(
                                        args.data(), args.size()));
                        }
                        // 补空实参只追加 exprs/expr_children，理论上 stmts
                        // 不重分配；仍按 id 重新获取，避免后续追加改变布局。
                        stmt = ast::stmt_at(program, id);
                        if (stmt == nullptr) break;
                    }
                }
                walk_expr(stmt->expr_a, depth + 1);
                for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                    walk_expr(child_expr(i), depth + 1);
                }
                break;
            }
            case StmtKind::Assign:
                walk_expr(stmt->expr_a, depth + 1);
                walk_expr(stmt->expr_b, depth + 1);
                break;
            case StmtKind::AssignChain:
                walk_expr(stmt->expr_a, depth + 1);
                for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                    walk_expr(child_expr(i), depth + 1);
                }
                break;
            case StmtKind::Return:
                walk_expr(stmt->expr_a, depth + 1);
                for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                    walk_expr(child_expr(i), depth + 1);
                }
                break;
            case StmtKind::If:
            case StmtKind::IfTrue:
                for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                    walk_expr(child_expr(i), depth + 1);
                }
                for (std::uint32_t i = 0; i < stmt->kids2.count; ++i) {
                    walk_stmt(
                        program.arena.stmt_children[stmt->kids2.begin + i],
                        depth + 1);
                }
                for (std::uint32_t i = 0; i < stmt->kids3.count; ++i) {
                    walk_stmt(
                        program.arena.stmt_children[stmt->kids3.begin + i],
                        depth + 1);
                }
                break;
            case StmtKind::Judge:
                for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                    walk_expr(child_expr(i), depth + 1);
                }
                for (std::uint32_t i = 0; i < stmt->kids2.count; ++i) {
                    const std::uint32_t case_index = stmt->kids2.begin + i;
                    if (case_index >= program.arena.cases.size()) break;
                    const ast::Case& item = program.arena.cases[case_index];
                    for (std::uint32_t k = 0; k < item.cond.count; ++k) {
                        walk_expr(
                            program.arena.expr_children[item.cond.begin + k],
                            depth + 1);
                    }
                    for (std::uint32_t k = 0; k < item.body.count; ++k) {
                        walk_stmt(
                            program.arena.stmt_children[item.body.begin + k],
                            depth + 1);
                    }
                }
                break;
            case StmtKind::Loop:
                for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                    walk_expr(child_expr(i), depth + 1);
                }
                for (std::uint32_t i = 0; i < stmt->kids2.count; ++i) {
                    walk_stmt(
                        program.arena.stmt_children[stmt->kids2.begin + i],
                        depth + 1);
                }
                for (std::uint32_t i = 0; i < stmt->kids3.count; ++i) {
                    walk_expr(
                        program.arena.expr_children[stmt->kids3.begin + i],
                        depth + 1);
                }
                break;
            default:
                break;
        }
    };
    for (std::uint32_t i = 0; i < program.methods.size(); ++i) {
        walk_stmt(program.methods[i].body, 0);
    }
}

}  // namespace ecxx::text
