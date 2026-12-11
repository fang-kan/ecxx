// ecxx — 绑定（整理）：符号表构建/查询、TAG 分配、继承成员扫描
#include "bind/bind_internal.h"

namespace ecxx::bind {
namespace bind_detail {

std::string text_of(const ast::Program& program, ast::StringId id) {
    return std::string(ast::string_at(program, id));
}

// 只有当前 0x500 段确实登记了该 TAG 才按模块符号归类；合成 AST/文本 AST
// 的任意名字不能据此绕过 BIND_NOT_FOUND。
bool is_module_symbol(std::uint32_t tag) {
    const model::ModuleInfo* info = model::active_module_info();
    return info != nullptr && info->symbols.find(tag) != nullptr;
}

bool ascii_iequal(std::string_view left, std::string_view right) {
    return common::ascii_iequal(left, right);
}

std::string hex_tag(std::uint32_t tag) {
    return common::format_hex_u32(tag, 8, "0x");
}

// ---------- TAG 分配 ----------

void remap_type_code(std::uint32_t& code,
                     const std::unordered_map<std::uint32_t, std::uint32_t>& map) {
    if (code == 0) return;
    const auto found = map.find(code);
    if (found != map.end()) code = found->second;
}

void assign_tags(ast::Program& program, BindStats& stats,
                 const std::vector<std::uint32_t>& preserved_tags,
                 std::unordered_map<std::uint32_t, std::uint32_t>* aliases,
                 bool global_tag_low,
                 const std::vector<std::uint32_t>& fixed_tags) {
    std::unordered_set<std::uint32_t> preserved(preserved_tags.begin(),
                                                preserved_tags.end());
    // 固定 TAG（严格 tagmap）：保留但不进入 preserved（不降级导入符号）。
    std::unordered_set<std::uint32_t> fixed(fixed_tags.begin(),
                                            fixed_tags.end());
    std::unordered_set<std::uint32_t> used(preserved.begin(), preserved.end());
    used.insert(fixed.begin(), fixed.end());
    // 默认（普通工程）：按空间各自从 0x010001 起分配，保持 et t2e 的
    // 字节级基准（`_启动子程序` = 0x04010001）。
    // 模块重建模式（--module-decls）：ECL 的 TAG 命名空间是“高字节=种类 +
    // 低 24 位全局唯一序号”，官方模块源 `.e` 的 3583 个符号低 24 位无一
    // 重复；若按空间各自起分配，ECL 名称连接阶段会静默中止（不写 .ec）。
    std::unordered_map<std::uint32_t, std::uint32_t> next_ordinal;
    std::unordered_set<std::uint32_t> used_low;
    used_low.reserve(preserved.size() * 2 + 64);
    std::uint32_t next_low = 0x010001u;
    for (const std::uint32_t tag : preserved) {
        const std::uint32_t low = tag & 0xFFFFFFu;
        if (low == 0) continue;
        used_low.insert(low);
        if (low >= next_low && low < 0xE00000u) next_low = low + 1;
    }
    for (const std::uint32_t tag : fixed) {
        const std::uint32_t low = tag & 0xFFFFFFu;
        if (low == 0) continue;
        used_low.insert(low);
        if (low >= next_low && low < 0xE00000u) next_low = low + 1;
    }
    const auto allocate = [&](std::uint32_t space) {
        if (!global_tag_low) {
            std::uint32_t& ordinal = next_ordinal[space];
            if (ordinal == 0) ordinal = 0x010001u;
            std::uint32_t tag = (space << 24) | (ordinal & 0xFFFFFFu);
            while (used.find(tag) != used.end()) {
                ++ordinal;
                tag = (space << 24) | (ordinal & 0xFFFFFFu);
            }
            ++ordinal;
            used.insert(tag);
            ++stats.tags_assigned;
            return tag;
        }
        for (;;) {
            const std::uint32_t low = next_low++;
            if (low & 0xFF000000u) continue;  // 24 位序号耗尽
            const std::uint32_t tag = (space << 24) | low;
            if (used_low.find(low) != used_low.end()) continue;
            if (used.find(tag) != used.end()) continue;
            used_low.insert(low);
            used.insert(tag);
            ++stats.tags_assigned;
            return tag;
        }
    };
    const auto keep = [&preserved, &fixed](std::uint32_t tag) {
        return tag != 0 && (preserved.find(tag) != preserved.end() ||
                            fixed.find(tag) != fixed.end());
    };

    // 捕获旧 TAG：parse_txt 的占位 TAG 供类型码/owner/base 重映射。
    std::vector<std::uint32_t> old_type_tags(program.types.size());
    for (std::size_t i = 0; i < program.types.size(); ++i) {
        old_type_tags[i] = program.types[i].tag;
    }
    std::vector<std::uint32_t> old_assembly_tags(program.assemblies.size());
    for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
        old_assembly_tags[i] = program.assemblies[i].tag;
    }

    // 分配顺序按 docs/reference/text-project.md §3.6：
    // 类型 → 全局 → 类型成员 → DLL → DLL 参数 → 常量 → 程序集 →
    // 程序集成员 → 窗口 → 方法 → 方法参数/局部变量。
    for (ast::TypeDecl& type : program.types) {
        if (!keep(type.tag)) type.tag = allocate(0x41);
    }
    for (std::uint32_t i = 0; i < program.globals.count; ++i) {
        ast::VarDecl& var = program.vars[program.globals.begin + i];
        if (!keep(var.tag)) var.tag = allocate(0x05);
    }
    for (const ast::TypeDecl& type : program.types) {
        for (std::uint32_t i = 0; i < type.members.count; ++i) {
            ast::VarDecl& var = program.vars[type.members.begin + i];
            if (!keep(var.tag)) var.tag = allocate(0x35);
        }
    }
    for (ast::DllDecl& dll : program.dlls) {
        if (!keep(dll.tag)) dll.tag = allocate(0x0A);
        for (std::uint32_t i = 0; i < dll.params.count; ++i) {
            ast::VarDecl& var = program.vars[dll.params.begin + i];
            if (!keep(var.tag)) var.tag = allocate(0x25);
        }
    }
    for (ast::ConstDecl& constant : program.consts) {
        // 资源常量用 0x28（含 0 字节资源：`LitKind::Const` 即资源载荷）；
        // 普通常量 0x18。
        if (!keep(constant.tag)) {
            constant.tag = allocate(
                constant.bytes.count != 0 || constant.kind == ast::LitKind::Const
                    ? 0x28
                    : 0x18);
        }
    }
    for (ast::Assembly& assembly : program.assemblies) {
        if (!keep(assembly.tag)) assembly.tag = allocate(0x09);
    }
    for (const ast::Assembly& assembly : program.assemblies) {
        for (std::uint32_t i = 0; i < assembly.members.count; ++i) {
            ast::VarDecl& var = program.vars[assembly.members.begin + i];
            if (!keep(var.tag)) var.tag = allocate(0x15);
        }
    }
    for (ast::Window& window : program.windows) {
        if (!keep(window.self_tag)) window.self_tag = allocate(0x52);
    }
    for (ast::Method& method : program.methods) {
        if (!keep(method.tag)) method.tag = allocate(0x04);
    }
    for (const ast::Method& method : program.methods) {
        for (std::uint32_t i = 0; i < method.params.count; ++i) {
            ast::VarDecl& var = program.vars[method.params.begin + i];
            if (!keep(var.tag)) var.tag = allocate(0x25);
        }
        for (std::uint32_t i = 0; i < method.locals.count; ++i) {
            ast::VarDecl& var = program.vars[method.locals.begin + i];
            if (!keep(var.tag)) var.tag = allocate(0x25);
        }
    }

    // 未被任何声明区间覆盖的变量（parse_txt 的成员占位等）也分配唯一 TAG，
    // 避免与后续 TAG 空间冲突。
    std::vector<std::uint8_t> assigned(program.vars.size(), 0);
    const auto mark = [&assigned](ast::Range range) {
        for (std::uint32_t i = 0; i < range.count; ++i) {
            if (range.begin + i < assigned.size()) assigned[range.begin + i] = 1;
        }
    };
    mark(program.globals);
    for (const ast::TypeDecl& type : program.types) mark(type.members);
    for (const ast::DllDecl& dll : program.dlls) mark(dll.params);
    for (const ast::Assembly& assembly : program.assemblies) {
        mark(assembly.members);
    }
    for (const ast::Method& method : program.methods) {
        mark(method.params);
        mark(method.locals);
    }
    for (std::uint32_t i = 0; i < program.vars.size(); ++i) {
        if (assigned[i] == 0 && !keep(program.vars[i].tag)) {
            program.vars[i].tag = allocate(0x25);
        }
    }

    // 旧 TAG → 新 TAG。
    std::unordered_map<std::uint32_t, std::uint32_t> type_map;
    for (std::size_t i = 0; i < program.types.size(); ++i) {
        if (old_type_tags[i] != 0) type_map[old_type_tags[i]] = program.types[i].tag;
    }
    std::unordered_map<std::uint32_t, std::uint32_t> assembly_map;
    for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
        if (old_assembly_tags[i] != 0) {
            assembly_map[old_assembly_tags[i]] = program.assemblies[i].tag;
            if (aliases != nullptr) {
                (*aliases)[old_assembly_tags[i]] = program.assemblies[i].tag;
            }
        }
    }
    for (ast::Method& method : program.methods) {
        if (method.owner != 0) {
            const auto found = assembly_map.find(method.owner);
            if (found != assembly_map.end()) method.owner = found->second;
        }
        remap_type_code(method.ret_type, type_map);
    }
    for (ast::Assembly& assembly : program.assemblies) {
        if (assembly.base != 0) {
            const auto found = assembly_map.find(assembly.base);
            if (found != assembly_map.end()) assembly.base = found->second;
        }
    }
    for (ast::DllDecl& dll : program.dlls) {
        remap_type_code(dll.ret_type, type_map);
    }
    for (ast::VarDecl& var : program.vars) {
        remap_type_code(var.type, type_map);
    }
}

// B124：见 bind_internal.h。`aliases` 中已有的键（assign_tags 的 TXT 类
// 程序集重排）优先，不被 Program::type_code_aliases 覆盖。
void merge_type_code_aliases(
    const ast::Program& program,
    std::unordered_map<std::uint32_t, std::uint32_t>& aliases) {
    if (program.type_code_aliases.empty()) return;
    aliases.reserve(aliases.size() + program.type_code_aliases.size() * 2 + 1);
    for (const auto& [alias_code, target_code] : program.type_code_aliases) {
        if (alias_code == 0 || target_code == 0 ||
            alias_code == target_code) {
            continue;
        }
        aliases.emplace(alias_code, target_code);
    }
}

// t2e 写出前的导入符号降级：模块/工程只导出自身声明，不能把依赖模块的
// 公开符号重新导出（否则消费者同时引用 A、B 时 甲 出现两个公开候选）。
// 只在 tolerant（t2e 最终绑定）后执行：此时全部名字解析已完成；再次导入
// 该 .e/.ec 时，这些符号因“公开位已清除”而不进入名字空间（见
// Symbols::build_names），但其 TAG 仍可被本工程内部引用。
void demote_imported_symbols(ast::Program& program,
                             const std::vector<std::uint32_t>& preserved_tags) {
    if (preserved_tags.empty()) return;
    const std::unordered_set<std::uint32_t> imported(preserved_tags.begin(),
                                                     preserved_tags.end());
    const auto is_imported = [&imported](std::uint32_t tag) {
        return imported.find(tag) != imported.end();
    };
    for (ast::Method& method : program.methods) {
        if (is_imported(method.tag)) method.attr &= ~0x8u;
    }
    for (ast::TypeDecl& type : program.types) {
        if (is_imported(type.tag)) type.flag &= ~0x1u;
    }
    for (ast::ConstDecl& constant : program.consts) {
        if (is_imported(constant.tag)) constant.flags &= ~0x2u;
    }
    for (ast::DllDecl& dll : program.dlls) {
        if (is_imported(dll.tag)) dll.flag &= ~0x2u;
    }
    for (std::uint32_t i = 0; i < program.globals.count; ++i) {
        ast::VarDecl& var = program.vars[program.globals.begin + i];
        if (is_imported(var.tag)) var.flags &= ~0x100u;
    }
    // 0x49 类程序集：公开位 attr&1；窗口程序集 0x19 的 attr 是窗口对象
    // TAG，不能按位清除。
    for (ast::Assembly& assembly : program.assemblies) {
        if ((assembly.tag >> 24) != 0x49u) continue;
        if (is_imported(assembly.tag)) assembly.attr &= ~0x1u;
    }
}

// ---------- 祖先程序集成员规则（10008/10006）共用自由函数 ----------

bool is_hidden_module_symbol_name(const BindOptions& options,
                                  const std::string& name) {
    return std::find(options.hidden_module_symbols.begin(),
                     options.hidden_module_symbols.end(),
                     name) != options.hidden_module_symbols.end();
}

// 模块导入的内部声明名格式 `__ecmod<序号>_<kind>_<HEX8>`（与
// module_import 的 hidden_stub_key 同口径，仅用于排除隐藏内部程序集）。
bool is_hidden_internal_name(std::string_view name) {
    static constexpr std::string_view kPrefix = "__ecmod";
    if (name.size() < kPrefix.size() + 12) return false;
    if (name.substr(0, kPrefix.size()) != kPrefix) return false;
    std::size_t pos = kPrefix.size();
    const std::size_t digits_begin = pos;
    while (pos < name.size() && name[pos] >= '0' && name[pos] <= '9') {
        ++pos;
    }
    if (pos == digits_begin || pos >= name.size() || name[pos] != '_') {
        return false;
    }
    // kind(1) + '_'(1) + HEX8(8)。
    return name.size() >= pos + 1 + 1 + 1 + 8;
}

// R24-C4：只对工程源码类生效。模块导入克隆体/隐藏内部程序集不套用
// 祖先成员规则（模块类成员可见性是另一条规则，见 b24 §1.4 后置项），
// 避免覆盖链克隆 owner 误报。
bool is_project_source_class(const ast::Program& program,
                             const BindOptions& options,
                             const Symbols& symbols,
                             std::uint32_t assembly_index) {
    if (assembly_index == UINT32_MAX ||
        assembly_index >= program.assemblies.size()) {
        return false;
    }
    (void)symbols;
    const ast::Assembly& assembly = program.assemblies[assembly_index];
    if (assembly.internal_stub) return false;
    const std::string name = text_of(program, assembly.name);
    if (name.empty() || is_hidden_internal_name(name)) return false;
    return !is_hidden_module_symbol_name(options, name);
}

// 接收者静态类型码 → 类程序集下标，与 collect_type_members 同口径
// （类 TAG 优先，其次窗口对象 TAG）。无法解析返回 UINT32_MAX。
std::uint32_t receiver_assembly_index(const Symbols& symbols,
                                      std::uint32_t type_code) {
    const auto found = symbols.assembly_by_tag.find(type_code);
    if (found != symbols.assembly_by_tag.end()) return found->second;
    const auto window = symbols.window_asm_by_self_tag.find(type_code);
    if (window != symbols.window_asm_by_self_tag.end()) return window->second;
    return UINT32_MAX;
}

// 程序集直接成员表（不含继承链）是否声明该变量 TAG。
bool assembly_declares_member(const ast::Program& program,
                              std::uint32_t assembly_index,
                              std::uint32_t tag) {
    if (assembly_index >= program.assemblies.size()) return false;
    const ast::Assembly& assembly = program.assemblies[assembly_index];
    for (std::uint32_t i = 0; i < assembly.members.count; ++i) {
        if (program.vars[assembly.members.begin + i].tag == tag) {
            return true;
        }
    }
    return false;
}

// 继承链上声明该成员的程序集下标；不在链内返回 UINT32_MAX。
std::uint32_t declaring_assembly_of_member(const ast::Program& program,
                                           const Symbols& symbols,
                                           std::uint32_t assembly_index,
                                           std::uint32_t tag) {
    if (assembly_index == UINT32_MAX) return UINT32_MAX;
    bool cycle = false;
    for (const std::uint32_t level :
         symbols.assembly_chain(assembly_index, cycle)) {
        if (assembly_declares_member(program, level, tag)) return level;
    }
    return UINT32_MAX;
}

// 0x0C 模块记录里的 0x49（类程序集）区间：消费者 `.e` 中这些 TAG 属于
// 导入模块的类声明桩（公开/复用的模块类），不是消费者源码类。判定与
// `dll_tag_in_module_records`/`build_module_decl_ranges` 同口径：空间高字节
// 0x49，低 24 位为 0 的手工样本不算真实首 TAG。
struct ModuleClassRange {
    std::uint32_t first = 0;
    std::uint32_t count = 0;
};

void collect_module_class_ranges(std::vector<ModuleClassRange>& out) {
    out.clear();
    const model::ModuleInfo* info = model::active_module_info();
    if (info == nullptr) return;
    for (const model::ModuleRecord& record : info->modules.modules) {
        for (const model::ModuleSpace& space : record.spaces) {
            if (space.count == 0 || (space.tag >> 24) != 0x49u) continue;
            if ((space.tag & 0x00FFFF00u) == 0) continue;
            out.push_back(ModuleClassRange{space.tag, space.count});
        }
    }
}

bool module_class_tag_in_ranges(const std::vector<ModuleClassRange>& ranges,
                                std::uint32_t tag) {
    if (tag == 0) return false;
    for (const ModuleClassRange& range : ranges) {
        if (tag >= range.first &&
            static_cast<std::uint64_t>(tag) <
                static_cast<std::uint64_t>(range.first) + range.count) {
            return true;
        }
    }
    return false;
}

// 类成员 TAG 空间：0x15（类程序集成员）/0x35（自定义类型成员）。
bool is_class_member_tag_space(std::uint32_t tag) {
    const std::uint32_t space = tag >> 24;
    return space == 0x15u || space == 0x35u;
}

// 悬空成员 TAG：成员 TAG 属 0x15/0x35 空间、未在任何声明表登记，且接收者
// 类型码解析到 0x49 类程序集。ECL 名称连接只认消费者 `.e` 的类直接成员
// 表 → 10008（引号内空名），不是通用 BIND_NOT_FOUND。check 的通用引用
// 校验（Checker::check_ref）与 check/exe 共用的祖先/模块成员扫描
// （scan_inherited_members）都调用本判定，保证两条通路同码。
// 调用方负责跳过 `ExprKind::Member.u32a == 0` 的老产物（无接收者类型码）。
bool is_dangling_class_member(const ast::Program& program,
                              const Symbols& symbols, std::uint32_t tag,
                              std::uint32_t receiver_type_code) {
    if (tag == 0 || symbols.member_tags.count(tag) != 0) return false;
    if (!is_class_member_tag_space(tag)) return false;
    const std::uint32_t receiver_type = receiver_type_code & ~0x20000000u;
    const auto receiver = symbols.assembly_by_tag.find(receiver_type);
    return receiver != symbols.assembly_by_tag.end() &&
           receiver->second < program.assemblies.size() &&
           (program.assemblies[receiver->second].tag >> 24) == 0x49u;
}

// 每个程序集的直接成员 TAG 集合 + “祖先有成员”门控。
// 只对 `is_project_source_class` 成立且确有源码祖先的程序集建表：模块导入
// 类/隐藏临时程序集/0x49 复用桩不参与 10008/10006 门控（它们的成员可见性
// 是另一条规则），避免被模块类的继承链把全工程门控误置为真。
struct InheritedMemberTables {
    std::vector<std::unordered_set<std::uint32_t>> own_members;
    std::vector<std::uint8_t> source_class;
    std::vector<std::uint8_t> has_ancestor_members;
    // 源码类的 base 链上出现 0x0C 模块记录里的 0x49 类（导入模块类）：
    // 该类的裸名引用若落进类成员 TAG 空间且无源码声明层，ECL 报 10006
    // （b26 §3/§4 P4）。消费者 `.e` 的模块类记录恒为 0 个成员，所以
    // “祖先有成员”门控不会命中，必须单独建表。
    std::vector<std::uint8_t> module_class_ancestor;
    bool any_ancestor_members = false;
    bool any_module_class_ancestor = false;
};

InheritedMemberTables build_inherited_member_tables(
    const ast::Program& program, const BindOptions& options,
    const Symbols& symbols) {
    InheritedMemberTables tables;
    const std::size_t count = program.assemblies.size();
    tables.own_members.resize(count);
    tables.source_class.assign(count, 0);
    tables.has_ancestor_members.assign(count, 0);
    tables.module_class_ancestor.assign(count, 0);
    for (std::size_t i = 0; i < count; ++i) {
        if (!is_project_source_class(program, options, symbols,
                                     static_cast<std::uint32_t>(i))) {
            continue;  // 模块导入/隐藏类：不建成员表、不参与门控
        }
        tables.source_class[i] = 1;
        const ast::Assembly& assembly = program.assemblies[i];
        for (std::uint32_t k = 0; k < assembly.members.count; ++k) {
            const std::uint32_t tag =
                program.vars[assembly.members.begin + k].tag;
            if (tag != 0) tables.own_members[i].insert(tag);
        }
    }
    // 只沿源码类的 base 链上溯。链上出现 0x0C 模块记录的 0x49 类时记
    // module_class_ancestor（模块类成员不可见，裸名按 10006 诊断）；
    // 源码祖先有直接成员时记 has_ancestor_members（C25-4 的 10008/10006）。
    // 每层直接取 base，避免为每个程序集分配一条 assembly_chain。
    std::vector<ModuleClassRange> module_class_ranges;
    collect_module_class_ranges(module_class_ranges);
    for (std::size_t i = 0; i < count; ++i) {
        if (tables.source_class[i] == 0) continue;
        std::uint32_t base = program.assemblies[i].base;
        std::size_t guard = 0;
        while (base != 0 && guard++ <= count) {
            const auto found = symbols.assembly_by_tag.find(base);
            if (found == symbols.assembly_by_tag.end()) break;
            const std::uint32_t level = found->second;
            if (level >= count) break;
            // 模块记录里的 0x49 类是导入模块类，也是源码类链的终点。
            if (module_class_tag_in_ranges(module_class_ranges,
                                           program.assemblies[level].tag)) {
                tables.module_class_ancestor[i] = 1;
                tables.any_module_class_ancestor = true;
                break;
            }
            if (tables.source_class[level] == 0) break;
            if (!tables.own_members[level].empty()) {
                tables.has_ancestor_members[i] = 1;
                tables.any_ancestor_members = true;
            }
            base = program.assemblies[level].base;
        }
    }
    return tables;
}

BindDiagnostic make_inherited_diagnostic(const ast::Program& program,
                                         const BindOptions& options,
                                         const char* code,
                                         const ast::Ref& ref,
                                         const ast::SourceLoc& loc,
                                         std::uint32_t method_index,
                                         std::uint32_t method_tag,
                                         std::uint32_t offset) {
    BindDiagnostic diagnostic;
    diagnostic.code = code;
    diagnostic.name = text_of(program, ref.name);
    diagnostic.ref_kind = ref.kind;
    diagnostic.file = loc.file_id != 0 ? text_of(program, loc.file_id)
                                       : options.source_name;
    diagnostic.line = loc.line;
    diagnostic.column = loc.column;
    diagnostic.method_index = method_index;
    diagnostic.method_tag = method_tag;
    diagnostic.code_offset = offset != 0 ? offset : loc.byte_offset;
    return diagnostic;
}

// 仅模块类成员（无源码祖先成员）时的快路径：单次遍历表达式数组，不做
// 语句树/方法体递归。client 3610 方法规模下递归扫描约 800ms，按 expr
// 数组一遍只需数毫秒；诊断码/文案/位置/offset 与递归路径一致（方法归属
// 不填，只是诊断附加信息）。t1_tag/t2_tag 正是这种“无源码类继承、只有
// 模块类成员引用”的形态。
void report_module_member_exprs(
    const ast::Program& program, const Symbols& symbols,
    const BindOptions& options,
    const std::unordered_set<std::uint32_t>& imported_refs, BindResult& result,
    std::unordered_set<std::uint32_t>* diagnosed_refs) {
    const auto skip_ref = [&](std::uint32_t ref_id) {
        if (imported_refs.count(ref_id) != 0) return true;
        return options.imported_ref_begin != static_cast<std::size_t>(-1) &&
               static_cast<std::size_t>(ref_id - 1) >=
                   options.imported_ref_begin;
    };
    for (const ast::Expr& expr : program.arena.exprs) {
        if (expr.kind != ast::ExprKind::Member || expr.ref == 0) continue;
        // 与递归路径 check_member 同口径：老产物无接收者类型码保守跳过。
        if (expr.u32a == 0) continue;
        if (skip_ref(expr.ref)) continue;
        const ast::Ref* ref = ast::ref_at(program, expr.ref);
        if (ref == nullptr || ref->bound == 0 ||
            ref->kind != ast::RefKind::Member) {
            continue;
        }
        const bool module_member =
            !options.module_member_tags.empty() &&
            std::binary_search(options.module_member_tags.begin(),
                               options.module_member_tags.end(), ref->tag);
        // 模块克隆成员与悬空类成员 TAG 都按 10008（空名）报告；后者是
        // 接收者解析到 0x49 类程序集但成员 TAG 未声明（check_ref P2 同码）。
        if (!module_member &&
            !is_dangling_class_member(program, symbols, ref->tag, expr.u32a)) {
            continue;
        }
        BindDiagnostic diagnostic = make_inherited_diagnostic(
            program, options, kInheritedMemberNotFound, *ref, expr.loc, 0, 0,
            expr.offset);
        diagnostic.reason = "模块类程序集变量";
        diagnostic.message = "指定的成员名称“”未找到。";
        ++result.stats.errors;
        result.diagnostics.push_back(std::move(diagnostic));
        if (diagnosed_refs != nullptr) diagnosed_refs->insert(expr.ref);
    }
}

// 10008/10006 共用扫描：先按方法体遍历（跳过导入方法），只对“工程源码类”
// 的显式成员访问和裸名访问报错。`imported_refs` 为 check 通路的模块引用
// 句柄集合（exe 通路可传空；导入追加区间由 options.imported_ref_begin 覆盖）。
// `diagnosed_refs` 可选：记录已被本扫描诊断的 RefId（1 基），调用方据此跳过
// 通用引用校验，避免同一裸名再报 BIND_NOT_FOUND。
void scan_inherited_members(const ast::Program& program,
                            const Symbols& symbols,
                            const BindOptions& options,
                            const std::unordered_set<std::uint32_t>&
                                imported_refs,
                            BindResult& result,
                            std::unordered_set<std::uint32_t>* diagnosed_refs,
                            bool imported_only) {
    const InheritedMemberTables tables =
        build_inherited_member_tables(program, options, symbols);
    // 窄口径（txt 导入复核）：只扫导入方法；无任何祖先成员时导入方法也
    // 不可能命中，直接返回（不进入会报告消费者源码引用的 expr 快路径）。
    if (imported_only && !tables.any_ancestor_members &&
        !tables.any_module_class_ancestor) {
        return;
    }
    // 全工程无“派生类 + 祖先成员”、无模块类祖先、也无模块克隆类成员时
    // 走 expr 数组快路径；只有既无模块成员、又不存在任何 0x49 类程序集
    // （悬空成员 P2 的接收者）时才零开销退出。t1_tag/t2_tag 正是“无源码类
    // 继承、只有模块类成员引用”的形态。
    //
    // T16：导入方法体只有在其 owner 类确实带祖先成员时才会产生 10006/
    // 10008；该条件必然使 any_ancestor_members/any_module_class_ancestor
    // 为真，因此无需在快路径前额外判断导入方法。
    if (!tables.any_ancestor_members && !tables.any_module_class_ancestor) {
        bool has_class_assembly = false;
        for (const auto& entry : symbols.assembly_by_tag) {
            if ((entry.first >> 24) == 0x49u) {
                has_class_assembly = true;
                break;
            }
        }
        if (options.module_member_tags.empty() && !has_class_assembly) return;
        // 无源码祖先成员/模块类祖先：模块成员与悬空类成员访问走 expr 数组
        // 快路径（不递归方法体、不报 10006）。有祖先成员时两条规则共用
        // 下方递归路径，同一 RefId 只会被一条路径诊断，天然去重。
        report_module_member_exprs(program, symbols, options, imported_refs,
                                   result, diagnosed_refs);
        return;
    }

    std::unordered_set<std::uint32_t> imported_methods(
        options.imported_method_tags.begin(), options.imported_method_tags.end());

    class InheritedMemberScan final : public ast::RecursiveVisitor {
    public:
        InheritedMemberScan(const ast::Program& program,
                            const Symbols& symbols,
                            const BindOptions& options,
                            const InheritedMemberTables& tables,
                            const std::unordered_set<std::uint32_t>&
                                imported_refs,
                            BindResult& result,
                            std::unordered_set<std::uint32_t>* diagnosed_refs)
            : ast::RecursiveVisitor(program),
              program_(program),
              symbols_(symbols),
              options_(options),
              tables_(tables),
              imported_refs_(imported_refs),
              result_(result),
              diagnosed_refs_(diagnosed_refs) {}

        // 复用同一个 visitor 逐方法扫描：RecursiveVisitor 的 seen 表按
        // arena 规模分配，逐方法构造会放大到 O(方法数 × arena)。
        void begin_method(std::uint32_t method_index, std::uint32_t method_tag,
                          std::uint32_t owner, bool imported_body) {
            method_index_ = method_index;
            method_tag_ = method_tag;
            owner_ = owner;
            imported_body_ = imported_body;
            reset();
        }

        void enter_stmt(ast::StmtId /*id*/, const ast::Stmt& stmt) override {
            if (stmt.ref != 0) {
                check_ref(stmt.ref, stmt.offset, &stmt.loc);
            }
        }

        void enter_expr(ast::ExprId /*id*/, const ast::Expr& expr) override {
            if (expr.kind == ast::ExprKind::Member && expr.ref != 0) {
                check_member(expr);
            }
            if (expr.ref != 0) {
                check_ref(expr.ref, expr.offset, &expr.loc);
            }
        }

    private:
        void report(const char* code, std::uint32_t ref_id,
                    const ast::Ref& ref, const ast::SourceLoc& loc,
                    std::uint32_t offset, const char* reason) {
            BindDiagnostic diagnostic = make_inherited_diagnostic(
                program_, options_, code, ref, loc, method_index_, method_tag_,
                offset);
            diagnostic.reason = reason;
            diagnostic.message = code == kInheritedMemberNotFound
                                     ? "指定的成员名称“”未找到。"
                                     : "指定变量名称“”未找到。";
            if (diagnostic.severity == Severity::Error) {
                ++result_.stats.errors;
            } else {
                ++result_.stats.warnings;
            }
            result_.diagnostics.push_back(std::move(diagnostic));
            if (diagnosed_refs_ != nullptr) diagnosed_refs_->insert(ref_id);
        }

        bool skip_ref(std::uint32_t ref_id) const {
            // T16：导入方法体（模块预编译实现）里的引用即使落在
            // imported_refs/imported_ref_begin 区间内也要检查——ECL 对模块
            // 方法体的名称连接错误在导入阶段就报（b100r7 §0/§1.3）。
            if (imported_body_) return false;
            if (imported_refs_.count(ref_id) != 0) return true;
            return options_.imported_ref_begin !=
                       static_cast<std::size_t>(-1) &&
                   static_cast<std::size_t>(ref_id - 1) >=
                       options_.imported_ref_begin;
        }

        void check_member(const ast::Expr& expr) {
            if (expr.u32a == 0) return;  // 老产物无接收者类型码：保守跳过
            if (skip_ref(expr.ref)) return;
            const ast::Ref* ref = ast::ref_at(program_, expr.ref);
            if (ref == nullptr || ref->bound == 0 ||
                ref->kind != ast::RefKind::Member) {
                return;
            }
            const std::uint32_t receiver = receiver_assembly_index(
                symbols_, expr.u32a & ~0x20000000u);
            // T16：导入方法体里的成员引用是模块内部实现，已被重映射到模块
            // 克隆成员 TAG；ECL 对模块自己的直接成员按模块类表解析，不能
            // 套用“消费者可见的模块类成员”规则（否则模块自读自身成员会
            // 被误报 10008）。这里只保留下面的祖先成员规则。
            if (!imported_body_) {
                // 模块类程序集变量对消费者按名不可见（b26 §3/§4 P1）：消费者
                // 引用即使被 remap_module_refs 改写到导入器克隆的成员 TAG，
                // ECL 也只查消费者 `.e` 里该类的直接成员表 → 10008。该判定
                // 必须在 is_project_source_class(receiver) 早退之前（模块类
                // 不在源码类门控内），且只认 RefKind::Member，不碰协变。
                if (!options_.module_member_tags.empty() &&
                    std::binary_search(options_.module_member_tags.begin(),
                                       options_.module_member_tags.end(),
                                       ref->tag)) {
                    report(kInheritedMemberNotFound, expr.ref, *ref, expr.loc,
                           expr.offset, "模块类程序集变量");
                    return;
                }
                // 悬空成员 TAG（未声明 + 0x15/0x35 + 接收者 0x49 类程序集）
                // 与 Checker::check_ref 的 P2 规则同码（10008 空名）。必须放在
                // is_project_source_class 早退之前：本地派生类与模块类都可能是
                // 0x49 类，而悬空 TAG 的声明层无法解析。
                if (is_dangling_class_member(program_, symbols_, ref->tag,
                                             expr.u32a)) {
                    report(kInheritedMemberNotFound, expr.ref, *ref, expr.loc,
                           expr.offset, "模块类程序集变量");
                    return;
                }
            }
            if (!is_project_source_class(program_, options_, symbols_,
                                         receiver)) {
                return;
            }
            if (tables_.own_members[receiver].count(ref->tag) != 0) return;
            const std::uint32_t declaring = declaring_assembly_of_member(
                program_, symbols_, receiver, ref->tag);
            if (declaring == UINT32_MAX || declaring == receiver) return;
            if (!is_project_source_class(program_, options_, symbols_,
                                         declaring)) {
                return;
            }
            report(kInheritedMemberNotFound, expr.ref, *ref, expr.loc,
                   expr.offset, "祖先程序集成员");
        }

        void check_ref(std::uint32_t ref_id, std::uint32_t offset,
                       const ast::SourceLoc* node_loc) {
            if (skip_ref(ref_id)) return;
            const ast::Ref* ref = ast::ref_at(program_, ref_id);
            if (ref == nullptr || ref->bound == 0 ||
                ref->kind != ast::RefKind::Variable) {
                return;
            }
            if (owner_ == UINT32_MAX) return;
            const bool source_ancestor =
                tables_.has_ancestor_members[owner_] != 0;
            const bool module_ancestor =
                tables_.module_class_ancestor[owner_] != 0;
            if (!source_ancestor && !module_ancestor) return;
            if (tables_.own_members[owner_].count(ref->tag) != 0) return;
            const std::uint32_t declaring = declaring_assembly_of_member(
                program_, symbols_, owner_, ref->tag);
            if (declaring == owner_) return;
            ast::SourceLoc loc = ast::ref_loc_at(program_, ref_id);
            if (!loc.known() && node_loc != nullptr) loc = *node_loc;
            if (declaring != UINT32_MAX) {
                if (is_project_source_class(program_, options_, symbols_,
                                            declaring)) {
                    report(kInheritedVariableNotFound, ref_id, *ref, loc,
                           offset, "祖先程序集变量");
                } else if (module_ancestor) {
                    // 声明层是导入模块类（消费者 `.e` 的 0x49 声明桩）：
                    // 模块类程序集变量对消费者按名不可见（b26 §3）。
                    report(kInheritedVariableNotFound, ref_id, *ref, loc,
                           offset, "模块类程序集变量");
                }
                return;
            }
            if (!module_ancestor) return;
            // 裸名没有名字→成员映射（t2e 产物 name 为空、TAG 为 0x15E0xxxx
            // 悬空占位）：可证子集是“类成员 TAG 空间 + 模块类祖先”。局部/
            // 参数（0x25）、全局（0x05）、窗口/控件对象不在此空间，不会误报；
            // 模块克隆成员的 TAG 也命中同一空间或 module_member_tags。
            if (!is_class_member_tag_space(ref->tag) &&
                !std::binary_search(options_.module_member_tags.begin(),
                                    options_.module_member_tags.end(),
                                    ref->tag)) {
                return;
            }
            report(kInheritedVariableNotFound, ref_id, *ref, loc, offset,
                   "模块类程序集变量");
        }

        const ast::Program& program_;
        const Symbols& symbols_;
        const BindOptions& options_;
        const InheritedMemberTables& tables_;
        const std::unordered_set<std::uint32_t>& imported_refs_;
        std::uint32_t method_index_ = 0;
        std::uint32_t method_tag_ = 0;
        std::uint32_t owner_ = UINT32_MAX;
        bool imported_body_ = false;
        BindResult& result_;
        std::unordered_set<std::uint32_t>* diagnosed_refs_;
    };

    InheritedMemberScan scan(program, symbols, options, tables, imported_refs,
                             result, diagnosed_refs);
    // B125：声明桩按继承链填充的导入方法，实现体实际声明在模块的祖先类
    // 中；名称连接必须按该声明类解析裸名（B100-R7：ECL 只查方法所属类的
    // 直接成员表），否则派生声明桩会把祖先类自身成员误报 10006/10008。
    const std::unordered_map<std::uint32_t, std::uint32_t>*
        resolution_owners = options.imported_method_resolution_owners.empty()
                                ? nullptr
                                : &options.imported_method_resolution_owners;
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        const ast::Method& method = program.methods[i];
        const bool imported = imported_methods.count(method.tag) != 0;
        if (imported_only && !imported) continue;
        std::uint32_t owner = UINT32_MAX;
        const auto found = symbols.assembly_by_tag.find(method.owner);
        if (found != symbols.assembly_by_tag.end()) owner = found->second;
        if (imported && resolution_owners != nullptr) {
            const auto resolution = resolution_owners->find(method.tag);
            if (resolution != resolution_owners->end()) {
                const auto lexical =
                    symbols.assembly_by_tag.find(resolution->second);
                if (lexical != symbols.assembly_by_tag.end()) {
                    owner = lexical->second;
                }
            }
        }
        if (imported) {
            // T16：模块导入方法的实现体也要做 10006/10008 名称连接检查。
            // 只在 owner 是“本次导入的模块类”（imported_class_tags，0x49
            // 类空间）且链上确有祖先成员时扫描。覆盖链克隆后挂到消费者
            // 源码类 owner 的模块方法 ECL 行为未取证，保持跳过；隐藏私有
            // 类/平坦程序集的可见性规则不同，同样跳过以免误报。
            if (owner == UINT32_MAX || tables.source_class[owner] == 0) {
                continue;
            }
            const std::uint32_t owner_tag = program.assemblies[owner].tag;
            if (options.imported_class_tags.empty() ||
                !std::binary_search(options.imported_class_tags.begin(),
                                    options.imported_class_tags.end(),
                                    owner_tag)) {
                continue;
            }
            if (tables.has_ancestor_members[owner] == 0 &&
                tables.module_class_ancestor[owner] == 0) {
                continue;
            }
        } else {
            // 非源码 owner（模块导入类/隐藏临时程序集/0x49 复用桩）的方法体
            // 不是消费者源码，整体跳过；owner=0 的全局方法仍扫描 10008。
            if (owner != UINT32_MAX && tables.source_class[owner] == 0) continue;
        }
        scan.begin_method(static_cast<std::uint32_t>(i), method.tag, owner,
                          imported);
        scan.visit_stmt(method.body);
    }
}

bool text_ends_with(std::string_view text, std::string_view suffix) {
    return text.size() >= suffix.size() &&
           text.compare(text.size() - suffix.size(), suffix.size(), suffix) ==
               0;
}

std::uint32_t assembly_index_for_window(const ast::Program& program,
                                        const Symbols& symbols,
                                        std::uint32_t window_index) {
    if (window_index >= program.windows.size()) return kNoAssemblyIndex;
    const ast::Window& window = program.windows[window_index];
    if (window.asm_tag != 0) {
        const auto found = symbols.assembly_by_tag.find(window.asm_tag);
        if (found != symbols.assembly_by_tag.end()) return found->second;
    }
    const std::string window_name = text_of(program, window.name);
    if (window_name.empty()) return kNoAssemblyIndex;
    // 类程序集名约定：与窗口同名，或 `<任意前缀>_<窗口名>`。
    for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
        const std::string name = text_of(program, program.assemblies[i].name);
        if (name == window_name ||
            (name.size() > window_name.size() + 1 &&
             name[name.size() - window_name.size() - 1] == '_' &&
             text_ends_with(name, window_name))) {
            return static_cast<std::uint32_t>(i);
        }
    }
    // 文本工程常见命名：窗口 `_启动窗口`、程序集 `窗口程序集_启动窗口`。
    // 窗口名自带前导 '_'，上面的 `<prefix>_<窗口名>` 不成立；按唯一后缀
    // 回退（多个候选不猜）。
    {
        std::uint32_t match = kNoAssemblyIndex;
        int count = 0;
        for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
            const std::string name =
                text_of(program, program.assemblies[i].name);
            if (name.size() > window_name.size() &&
                text_ends_with(name, window_name)) {
                match = static_cast<std::uint32_t>(i);
                ++count;
            }
        }
        if (count == 1) return match;
    }
    // 回退：该程序集里存在 `_<窗口名>_` 前缀的事件方法（与
    // text::assign_window_tags 的类名缺失回退一致）。窗口名已带前导 '_'
    // 时同时尝试 `<窗口名>_`。
    std::vector<std::string> method_prefixes;
    method_prefixes.push_back("_" + window_name + "_");
    if (!window_name.empty() && window_name.front() == '_') {
        method_prefixes.push_back(window_name + "_");
    }
    for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
        for (const ast::Method& method : program.methods) {
            if (method.owner != program.assemblies[i].tag) continue;
            const std::string method_name = text_of(program, method.name);
            for (const std::string& method_prefix : method_prefixes) {
                if (method_name.rfind(method_prefix, 0) == 0) {
                    return static_cast<std::uint32_t>(i);
                }
            }
        }
    }
    return kNoAssemblyIndex;
}

}  // namespace bind_detail

void append_module_class_range_tags(const ast::Program& program,
                                    std::vector<std::uint32_t>& class_tags) {
    using namespace bind_detail;
    std::vector<ModuleClassRange> ranges;
    collect_module_class_ranges(ranges);
    if (ranges.empty()) return;
    for (const ast::Assembly& assembly : program.assemblies) {
        if ((assembly.tag >> 24) != 0x49u) continue;
        if (!module_class_tag_in_ranges(ranges, assembly.tag)) continue;
        class_tags.push_back(assembly.tag);
    }
    std::sort(class_tags.begin(), class_tags.end());
    class_tags.erase(std::unique(class_tags.begin(), class_tags.end()),
                     class_tags.end());
}

}  // namespace ecxx::bind
