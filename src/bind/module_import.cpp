// ecxx — .ec 易模块导入实现（W6b）
//
// 批 55 结构拆分：本 TU 保留 import_modules / merge_module_file /
// merge_one_module / 后处理与公开 API；helper 见 module_import_internal.h。
#include "bind/module_import_internal.h"

namespace ecxx::bind {
namespace module_import_detail {


common::Status merge_one_module(
    ast::Program& consumer, ast::Program& module,
    const model::WindowSet& module_window_set,
    const std::vector<model::WindowHeader>& module_windows,
    const std::vector<model::EventRecord>& module_events,
    std::size_t module_index, std::string_view module_name,
    TagAllocator& allocator, const ConsumerDeclarations& declarations,
    const ModuleDeclRanges& decl_ranges,
    const TagRanges& submodule_tag_ranges,
    const ConsumerLibrarySet& consumer_libs, ClaimedDeclarations& claimed,
    const std::unordered_map<std::uint32_t, std::string>* epk_methods,
    std::unordered_set<std::string>& hidden_seen, bool continue_public,
    const std::unordered_set<std::uint32_t>& consumer_tags,
    const std::unordered_set<std::uint32_t>& consumer_symbol_tags,
    const std::unordered_set<std::string>& consumer_names, bool lazy_allowed,
    bool lazy_body_gate, const ModuleLiveGraph* live_graph,
    const SameNamePairingIndex* same_name_index, ModuleImportResult& result,
    std::uint32_t module_startup_tag,
    ImportSplitTimings* split_timings) {
    // 本模块的全部 TAG 分配按空间汇总，成功合并后写入 module_spaces
    // （与 module_paths/names 平行），供 t2e 生成 0x0C 模块记录。
    allocator.begin_module_tracking();
    // B101：本模块新增的对外映射起点（用于区分“消费者侧导入扫描覆盖”
    // 的类，见克隆结束处的名称连接复核）。
    const std::size_t tag_map_begin = result.tag_map.size();
    const auto merge_clock = StageClock::now();
    double mark_methods = 0, mark_method_loop = 0;
    double mark_undeclared = 0, mark_prune = 0, mark_decls = 0;
    double mark_windows = 0;
    double mark_clone = 0;
    const auto merge_mark = [&merge_clock](double& slot) {
        slot = stage_ms(merge_clock, StageClock::now());
    };
    // 所有合并符号（含私有）都要保留 TAG；只有公开符号进入对外的
    // old→new 映射，消费者按 TAG 引用私有符号时仍会解析失败。
    const auto preserve_tag = [&result](std::uint32_t new_tag) {
        result.preserved_tags.push_back(new_tag);
    };
    const auto add_public_mapping = [&result, &declarations](
                                        std::uint32_t old_tag,
                                        std::uint32_t new_tag,
                                        ast::RefKind kind) {
        // C（B16-3）：非 IDE 消费者的类/成员 TAG 与模块内部 TAG 是两套
        // 独立编号，数值相同不代表同一符号。消费者已声明 TAG 优先：不得
        // 导出 consumer-facing Type/Member 映射把消费者自己的类/成员改指
        // 到模块克隆（module-internal tag_map/type_map 仍保留，供克隆体
        // 内部引用重映射）。
        // R19：Method 同理。非 IDE 公开方法映射若按裸 TAG 导出，会把消费
        // 者自己的 `方法 ()` 调用（lib=0xFFFE）改指到模块同名 TAG 的克隆
        // 方法（collB4_method：静默 99 而非 10）。模块内部
        // `tag_map[method.tag] = merged.tag` 不经此门控，克隆体引用不受
        // 影响；IDE 填充/别名路径（stub_tags）也照旧登记。
        // B126/A：IDE 消费者同理——模块公开类型/类的成员 TAG 也只是模块
        // 内部编号，可能与消费者**另一类型/类**的成员 TAG 数值撞号。若按
        // 裸 TAG 导出 Member 映射，消费者自己的成员引用会被改指到模块克隆
        // 成员（reproA：x.s→模块类型成员；关检融合：distinatePort→
        // OPENFILENAME.标志）。Member 的 declared_tags 门控扩展到 IDE；
        // Type/Method 仍维持原判定（IDE 有独立的同名/区间匹配与填充逻辑）。
        const bool gate_applies =
            !declarations.ide_format || kind == ast::RefKind::Member;
        if (gate_applies && old_tag != new_tag &&
            (kind == ast::RefKind::Type || kind == ast::RefKind::Member ||
             kind == ast::RefKind::Method) &&
            declarations.declared_tags.find(old_tag) !=
                declarations.declared_tags.end()) {
            return;
        }
        ModuleTagMapping mapping;
        mapping.old_tag = old_tag;
        mapping.new_tag = new_tag;
        mapping.kind = kind;
        mapping.apply_to_consumer = true;
        result.tag_map.push_back(mapping);
    };
    // 大型模块的私有符号很多；用集合去重，避免逐个线性扫描（O(n²)）。
    // R14-7/P2：集合由 import 全程复用（调用方持有），不再每个模块都把已
    // 累积的 hidden_symbols 整体复制一遍。
    const auto add_hidden = [&result, &hidden_seen](std::string_view name) {
        if (name.empty()) return;
        if (hidden_seen.emplace(name).second) {
            result.hidden_symbols.emplace_back(name);
        }
    };

    // R14-7/P2：跨模块累积的结果向量按本模块符号规模预留，避免逐次扩容
    // 复制（模块可达数万符号，31 个模块反复扩容在 import 中可观测）。
    {
        const std::size_t symbol_bound =
            module.methods.size() + module.vars.size() +
            module.types.size() + module.consts.size() +
            module.dlls.size() + module.assemblies.size() + 16;
        result.preserved_tags.reserve(result.preserved_tags.size() +
                                      symbol_bound);
        result.tag_map.reserve(result.tag_map.size() + symbol_bound);
        result.hidden_symbols.reserve(result.hidden_symbols.size() +
                                      module.methods.size() + 16);
    }

    std::unordered_map<std::uint32_t, std::uint32_t> tag_map;
    std::unordered_map<std::uint32_t, std::uint32_t> type_map;
    std::unordered_map<std::uint32_t, std::uint32_t> var_tag_map;
    // 按模块规模预留：大模块有数万方法/变量，逐次 rehash 在 import 中
    // 可观测（旧方案 P2.2）。
    tag_map.reserve(module.methods.size() * 2 + module.assemblies.size() +
                    module.types.size() + module.consts.size() + 16);
    type_map.reserve(module.types.size() * 2 + module.assemblies.size() + 16);
    var_tag_map.reserve(module.vars.size() * 2 + 16);
    // 复用消费者类时，消费者声明里没有同名成员的模块成员需要克隆并分配
    // 新 TAG。它们必须在 clone_arena 之前就登记 old→new，否则方法体里的
    // 成员引用会保留模块旧 TAG（codegen: unknown variable tag）。
    std::unordered_set<std::uint32_t> cloned_reused_class_members;
    // 仅方法 TAG：窗口条目字节的事件绑定重定位只认方法 TAG。
    std::unordered_map<std::uint32_t, std::uint32_t> method_tag_map;
    method_tag_map.reserve(module.methods.size() * 2 + 16);
    // 声明匹配诊断（按模块汇总，避免逐符号刷屏）。
    std::size_t ambiguous_assemblies = 0;
    std::string ambiguous_assembly_names;
    std::size_t unmatched_class_members = 0;
    std::size_t unmatched_type_members = 0;
    std::size_t filled_methods = 0;
    std::size_t ambiguous_methods = 0;
    std::string ambiguous_method_names;
    std::size_t foreign_library_methods = 0;

    // ---------- 类/窗口程序集 ----------
    // 程序集 TAG 同时是类实例变量的“类型码”，必须随方法一起重映射。
    // 先把程序集 TAG 定下来，方法的 owner 与成员类型才能指向新 TAG。
    std::vector<MergedAssembly> stub_assemblies;
    std::unordered_map<std::uint32_t, std::size_t> stub_assembly_by_old;
    // 模块 `.ec` 会把被导入子模块的类声明一并内联（类下所有方法都是 19B
    // 声明桩，实现由子模块自己的 `.ec` 导入）。这些声明通常不在本模块
    // 0x0C 记录区间内，按“本模块区间”做类名匹配会失败，导致模块体里以
    // 旧类 TAG 书写的接收者类型无法解析。先标出模块内确有实现的 owner：
    // 只有“无实现体”的类才允许跨模块按名复用消费者声明，避免把模块自身
    // 有实现的私有类错误并入同名公开类。
    std::unordered_set<std::uint32_t> module_impl_owners;
    if (declarations.ide_format) {
        module_impl_owners.reserve(module.assemblies.size());
        for (const ast::Method& module_method : module.methods) {
            if (module_method.owner == 0) continue;
            if (method_has_implementation(module, module_method)) {
                module_impl_owners.insert(module_method.owner);
            }
        }
    }
    for (const ast::Assembly& assembly : module.assemblies) {
        const std::uint32_t space = assembly.tag >> 24;
        if (space != 0x49u && space != 0x19u) continue;
        MergedAssembly merged;
        merged.source = &assembly;
        merged.tag = assembly.tag;
        merged.base = 0;
        merged.name = std::string(ast::string_at(module, assembly.name));
        const bool named = !merged.name.empty();
        // IDE 格式：消费者 `.e` 已声明类/窗口程序集（方法体是 19B 声明
        // 桩）。复用该程序集，方法只填体不克隆，保证类布局/类型码仍指向
        // 消费者自己的完整声明。合成样本 TAG 相等；真实 IDE 工程的消费者
        // 类 TAG（0x49C6....）与模块内部 TAG（0x4901....）不同，按归一化
        // 类名在本模块 0x49 声明区间内匹配（IDE 可能加 `_` 前缀）。
        std::uint32_t declared_tag = 0;
        // C（B16-3）：裸 TAG 复用只属于 IDE 0x0C 声明格式。非 IDE（txt /
        // 已内联 .e）的消费者类/窗口程序集 TAG 与模块内部 TAG 是两套独立
        // 编号，数值相同不代表同一符号（文本工程第一个类与模块第一个类
        // 都是 0x49010001）；按裸 TAG 复用会把模块类方法并进消费者类、
        // 丢失模块类与 base 链接。非 IDE 一律按名字走独立克隆。
        // W15 同口径：裸 TAG 复用必须同时命中消费者**同名**程序集。类名
        // 归一化与下方按名匹配一致（IDE 可能加 `_` 前缀），但不同名的同
        // TAG 程序集属于两套独立符号，不能合并。
        if (declarations.ide_format && named) {
            const auto same_name = [&merged](const std::string& name) {
                return normalized_name(name) ==
                       normalized_name(merged.name);
            };
            if (space == 0x49u) {
                const auto found =
                    declarations.class_assemblies.find(assembly.tag);
                if (found != declarations.class_assemblies.end() &&
                    same_name(found->second)) {
                    declared_tag = assembly.tag;
                }
            } else {
                const auto found =
                    declarations.window_assemblies.find(assembly.tag);
                if (found != declarations.window_assemblies.end() &&
                    same_name(found->second)) {
                    declared_tag = assembly.tag;
                }
            }
        }
        if (declared_tag == 0 && declarations.ide_format &&
            space == 0x49u && named) {
            bool ambiguous = false;
            declared_tag = match_declared_tag(
                declarations.class_assemblies_by_name, decl_ranges.classes,
                claimed.classes, normalized_name(merged.name), &ambiguous);
            if (ambiguous) {
                ++ambiguous_assemblies;
                if (ambiguous_assembly_names.size() < 256) {
                    ambiguous_assembly_names +=
                        (ambiguous_assembly_names.empty() ? "" : "、") +
                        merged.name;
                }
            }
        }
        // 模块窗口程序集（0x19）：消费者 `.e` 已带出窗口资源时按归一化名
        // 在本模块 0x19 记录区间内复用它，避免再追加同名程序集
        // （DECL_DUPLICATE）。未命名窗口程序集使用导入器分配的隐藏名
        // `__ecmod<索引>_w_<旧TAG>` 匹配。
        if (declared_tag == 0 && declarations.ide_format &&
            space == 0x19u) {
            const std::string match_name =
                named ? merged.name
                      : hidden_name(module_index, "w", assembly.tag);
            bool ambiguous = false;
            declared_tag = match_declared_tag(
                declarations.window_assemblies_by_name, decl_ranges.windows,
                claimed.windows, normalized_name(match_name), &ambiguous);
            if (ambiguous) {
                ++ambiguous_assemblies;
                if (ambiguous_assembly_names.size() < 256) {
                    ambiguous_assembly_names +=
                        (ambiguous_assembly_names.empty() ? "" : "、") +
                        match_name;
                }
            }
        }
        // 内联子模块类声明：本模块记录区间外的同名类只做类型码别名，
        // 不导入方法（实现由子模块自己的 0x0C 记录/.ec 负责）。模块体内
        // 以旧类 TAG 书写的变量类型/返回类型/接收者类型因此能解析到消费者
        // 已声明的类，ModuleSymbolRebinder 可继续按接收者类消歧方法。
        if (declared_tag == 0 && declarations.ide_format && space == 0x49u &&
            named && !submodule_tag_ranges.empty() &&
            in_tag_ranges(submodule_tag_ranges, assembly.tag) &&
            module_impl_owners.find(assembly.tag) == module_impl_owners.end()) {
            const auto by_name = declarations.class_assemblies_by_name.find(
                normalized_name(merged.name));
            if (by_name != declarations.class_assemblies_by_name.end()) {
                std::uint32_t cross_tag = 0;
                std::size_t cross_count = 0;
                for (const std::uint32_t tag : by_name->second) {
                    if (declarations.class_assemblies.find(tag) ==
                        declarations.class_assemblies.end()) {
                        continue;
                    }
                    if (claimed.classes.find(tag) != claimed.classes.end()) {
                        continue;
                    }
                    cross_tag = tag;
                    ++cross_count;
                }
                if (cross_count == 1 && cross_tag != 0) {
                    type_map[assembly.tag] = cross_tag;
                    consumer.type_code_aliases.emplace_back(assembly.tag,
                                                            cross_tag);
                    if (std::getenv("ECXX_DEBUG_MODULE_TYPES") != nullptr) {
                        std::fprintf(
                            stderr,
                            "debug-cross-module-class: module=%zu old=0x%08X "
                            "new=0x%08X name=\"%s\"\n",
                            module_index, assembly.tag, cross_tag,
                            merged.name.c_str());
                    }
                }
            }
        }
        if (declared_tag != 0) {
            merged.reuse_consumer = true;
            if (space == 0x49u) {
                claimed.classes.insert(declared_tag);
            } else {
                claimed.windows.insert(declared_tag);
            }
        }
        // IDE 格式下消费者未声明的类（模块私有类）不进入消费者编译单元：
        // 其方法引用按悬空 TAG 降级为空实现。非 IDE（txt/t2e）保持全量克隆。
        if (declarations.ide_format && !merged.reuse_consumer &&
            space == 0x49u) {
            merged.skip = true;
        }
        // ECXX_MODULE_FILL=0 的旧回退档：IDE 消费者不内联模块窗口程序集
        // （0x19）。默认填充路径按 ECL 行为内联模块窗口/UI，窗口程序集
        // 必须一并进入消费者（0x400 窗口记录的 asm_tag 指向它）；窗口
        // 事件方法本身仍按安全规则保持空桩。
        if (!module_fill_enabled() && declarations.ide_format &&
            space == 0x19u && !merged.reuse_consumer) {
            merged.skip = true;
        }
        if (!named) {
            merged.name = hidden_name(module_index,
                                      space == 0x49u ? "c" : "w",
                                      assembly.tag);
        }
        stub_assembly_by_old.emplace(assembly.tag, stub_assemblies.size());
        stub_assemblies.push_back(std::move(merged));
        MergedAssembly& stored = stub_assemblies.back();
        if (stored.reuse_consumer) {
            // 复用消费者程序集：stored.tag 必须是消费者 TAG（基类解析、
            // 方法 owner、类型码都依赖它），模块内部旧 TAG 重映射到它。
            stored.tag = declared_tag;
            tag_map[assembly.tag] = declared_tag;
            type_map[assembly.tag] = declared_tag;
            // 消费者侧类型码可能仍按模块内部类 TAG 书写；导出 old→声明
            // TAG 供 remap_consumer_type_codes 统一重映射。
            if (assembly.tag != declared_tag && space == 0x49u) {
                add_public_mapping(assembly.tag, declared_tag,
                                   ast::RefKind::Type);
            }
            if (space == 0x19u) {
                stored.window_object_tag = assembly.attr;
                if (assembly.attr != 0) tag_map[assembly.attr] = assembly.attr;
            }
            // 类成员按名映射到消费者类成员 TAG（对象块布局由消费者类
            // 声明决定；模块体里的成员引用必须指同一块内存）。
            if (space == 0x49u) {
                const auto members =
                    declarations.class_member_tags.find(declared_tag);
                if (members != declarations.class_member_tags.end()) {
                    for (std::uint32_t i = 0; i < assembly.members.count; ++i) {
                        const std::size_t index = assembly.members.begin + i;
                        if (index >= module.vars.size()) break;
                        const ast::VarDecl& member = module.vars[index];
                        const std::string member_name(
                            ast::string_at(module, member.name));
                        if (member_name.empty()) continue;
                        const auto found = members->second.find(member_name);
                        if (found == members->second.end()) {
                            ++unmatched_class_members;
                            continue;
                        }
                        const std::uint32_t mapped = found->second;
                        var_tag_map[member.tag] = mapped;
                        tag_map[member.tag] = mapped;
                        // 消费者 .e 的 Member 引用（lib=0、空间 0x15）也按
                        // 模块旧 TAG 书写；必须导出映射给 remap_module_refs。
                        add_public_mapping(member.tag, mapped,
                                           ast::RefKind::Member);
                    }
                }
            }
            continue;
        }
        if (stored.skip) continue;  // 私有类：不映射，引用降级为外部桩
        stored.tag = allocator.allocate(space);
        preserve_tag(stored.tag);
        // 只做模块内部重映射：消费者 .e 自带的类程序集副本必须继续指向
        // 自己的布局/方法，不能因 old TAG 相同被改指到导入的空壳类。
        tag_map[assembly.tag] = stored.tag;
        type_map[assembly.tag] = stored.tag;
        // 类程序集 TAG 同时是类变量的类型码：公开类需要进入对外映射，
        // 消费者的 VarDecl.type / Method.ret_type / Expr.u32a 才能重映射。
        // 窗口程序集（0x19）不是类型码，不登记。
        if (space == 0x49u && named) {
            add_public_mapping(assembly.tag, stored.tag, ast::RefKind::Type);
        }
        if (space == 0x19u) {
            // 窗口对象 TAG 与 0x0A 事件的 window_tag 同值，必须整体迁移；
            // 保留旧值供模块内部（窗口/事件）引用重映射。
            stored.window_object_tag = allocator.allocate(0x52u);
            preserve_tag(stored.window_object_tag);
            const std::uint32_t old_object = assembly.attr;
            if (old_object != 0) {
                tag_map[old_object] = stored.window_object_tag;
                add_public_mapping(old_object, stored.window_object_tag,
                                   ast::RefKind::Window);
            }
        }
    }
    for (MergedAssembly& assembly : stub_assemblies) {
        if (assembly.skip) continue;
        const std::uint32_t old_base = assembly.source->base;
        if (old_base == 0 || old_base == 0xFFFFFFFFu) {
            // 官方类程序集无基类时写 0xFFFFFFFF（不是 0）。
            assembly.base = 0xFFFFFFFFu;
            continue;
        }
        const auto found = stub_assembly_by_old.find(old_base);
        if (found != stub_assembly_by_old.end()) {
            assembly.base = stub_assemblies[found->second].tag;
        } else {
            assembly.base = 0xFFFFFFFFu;
        }
    }

    // ---------- 方法 ----------
    // 按名填充（默认开启；ECXX_MODULE_FILL=0 关闭）分两档：
    //   - 普通方法：填充；
    //   - 方法体引用非 krnln 静态库命令：默认也填充（与 ECL 一致：ECL
    //     编译期把 0x0C 模块的 `.ec` 全部编译，不区分引用哪个支持库；
    //     旧 VC6 静态库 CRT 由链接层 G2c 兼容重试补齐）。
    //     `ECXX_MODULE_FILL_FOREIGN=0` 保留旧的保守降级（不填充）。
    const bool fill_foreign_library_methods = module_fill_foreign_enabled();
    // 填充路径需要跳过模块 UI 方法（0x52 窗口对象/窗口程序集）：IDE 0x0C
    // 消费者不内联模块窗口表，强行合并会产生没有窗口对象的悬空引用。
    // ECXX_MODULE_FILL=0 时不开填充，模块走旧的“按 TAG 交集裁剪”路径。
    const bool fill_module_ui_skip = module_fill_enabled();
    std::size_t skipped_ui_methods = 0;
    std::size_t skipped_ui_window_assembly = 0;
    std::size_t skipped_ui_window_refs = 0;
    std::size_t skipped_ui_control_refs = 0;
    std::size_t skipped_ui_unresolved_consts = 0;
    std::size_t skipped_ui_struct_choices = 0;
    // 安全 UI 方法的附加可编译性护栏（见 ModuleUiScanInfo 注释）。
    ModuleUiScanInfo ui_scan;
    std::unordered_set<std::uint32_t> module_const_tags;
    std::unordered_map<std::uint32_t, std::uint32_t> module_var_types;
    if (fill_module_ui_skip) {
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
    // UI 分类按方法 TAG 记忆化：主循环与私有类闭包会对同一方法重复调用
    // 并整棵 AST 递归。两处的 ui_scan 都由 module_fill_enabled() 决定且
    // 内容一致（闭包只在 FILL 开启时运行），因此可共享结果。
    std::unordered_map<std::uint32_t, ModuleUiMethodKind> ui_kind_cache;
    const auto classify_ui = [&module, &ui_scan, &ui_kind_cache](
                                 const ast::Method& method) {
        if (method.tag != 0) {
            const auto cached = ui_kind_cache.find(method.tag);
            if (cached != ui_kind_cache.end()) return cached->second;
        }
        const ModuleUiMethodKind kind =
            classify_module_ui_method_impl(module, method, &ui_scan);
        if (method.tag != 0) ui_kind_cache.emplace(method.tag, kind);
        return kind;
    };
    std::vector<MergedMethod> methods;
    methods.reserve(module.methods.size());
    std::uint32_t method_assembly_tag = 0;
    std::size_t class_method_count = 0;
    // R14-7/P2：导出名集合/配对序号的键改为模块 arena 的 string_view。
    std::unordered_set<std::string_view> module_export_names;
    // IDE 私有类（消费者未声明的 0x49 程序集）方法：第一遍不分配 TAG，
    // 只登记；闭包确定后用第二遍按需克隆（见 compute_private_class_closure）。
    std::vector<const ast::Method*> deferred_private;
    // 方法级 TAG 别名记录（第二遍分配克隆 TAG 后写入 result.tag_map）。
    std::vector<PrivateStubAlias> alias_records;
    std::unordered_set<std::uint32_t> forced_alias_methods;
    // 默认路径（`ECXX_MODULE_FILL_FOREIGN` 未关闭）会填充这些方法，库依赖
    // 结果只在下面的 `!fill_foreign_library_methods` 分支被读取；跳过整棵
    // AST 的扫描 + 调用图固定点传播（client 31 模块 44,608 方法）。关闭
    // 该开关时仍按旧行为完整分析。
    const ModuleLibraryDeps library_deps =
        declarations.ide_format && !fill_foreign_library_methods
            ? analyze_module_library_deps(module, &consumer_libs)
            : ModuleLibraryDeps{};
    // ---------- 声明桩按继承链解析（消费者类 → 模块类 → 基类链） ----------
    // 逐桩解析：桩所属消费者类按名字定位本模块类 M，从 M 沿 base 链最近
    // 优先找同名实现（派生覆盖基类）；同一类内同名多候选才报歧义。
    // 不相关类的同名方法不再参与候选（模块 #7 的 7 条同名多候选因此归零）。
    // 结果按模块方法 TAG 索引，方法循环里查表；桩全部预先 claim，避免
    // 后续普通按名匹配重复占用。
    std::unordered_map<std::uint32_t, std::vector<StubTarget>>
        stub_targets_by_method;
    // 方法级别名关闭时整体回到批 3h 之前的“全模块按名填充”行为：链式
    // 解析预 claim 的桩会改变填充集合（client 2356 vs 旧 2349），使该
    // 回退档无法复现旧产物；因此两个开关联动，两者都开才启用链式解析。
    const bool stub_chain_active = declarations.ide_format &&
                                   module_stub_chain_enabled() &&
                                   module_method_alias_enabled();
    if (stub_chain_active && !declarations.stub_methods.empty()) {
        std::unordered_map<std::uint32_t, std::uint32_t> chain_parent;
        // R14-7/P2：键改为 string_view，不再为每个类/方法名复制 std::string。
        // 方法名直接引用模块 arena（module 在合并期间只读，interner 不再
        // 追加）；类名归一化（去前导 `_`）的结果保存在 deque 中，push_back
        // 不移动既有元素，view 在本作用域内稳定。
        std::deque<std::string> chain_name_storage;
        const auto store_chain_name =
            [&chain_name_storage](std::string text) -> std::string_view {
            chain_name_storage.push_back(std::move(text));
            return chain_name_storage.back();
        };
        std::unordered_map<std::string_view, std::vector<std::uint32_t>>
            chain_class_by_name;
        std::unordered_map<
            std::uint32_t,
            std::unordered_map<std::string_view,
                               std::vector<const ast::Method*>>>
            chain_methods;
        std::unordered_set<std::uint32_t> private_resolved_methods;
        chain_parent.reserve(stub_assemblies.size());
        chain_class_by_name.reserve(stub_assemblies.size());
        chain_methods.reserve(stub_assemblies.size());
        for (const MergedAssembly& assembly : stub_assemblies) {
            if ((assembly.source->tag >> 24) != 0x49u) continue;
            const std::uint32_t old_tag = assembly.source->tag;
            const std::uint32_t base = assembly.source->base;
            chain_parent[old_tag] =
                (base == 0 || base == 0xFFFFFFFFu) ? 0u : base;
            const std::string_view declared =
                ast::string_at(module, assembly.source->name);
            if (!declared.empty()) {
                chain_class_by_name[store_chain_name(
                                        normalized_name(declared))]
                    .push_back(old_tag);
            }
        }
        for (const ast::Method& method : module.methods) {
            if ((method.owner >> 24) != 0x49u) continue;
            if (stub_assembly_by_old.find(method.owner) ==
                stub_assembly_by_old.end()) {
                continue;
            }
            const std::string_view name =
                ast::string_at(module, method.name);
            if (name.empty()) continue;
            chain_methods[method.owner][name].push_back(&method);
        }
        for (const auto& [stub_tag, stub_index] :
             declarations.stub_methods) {
            if (claimed.methods.find(stub_index) != claimed.methods.end()) {
                continue;
            }
            if (!decl_ranges.methods.empty() &&
                !in_tag_ranges(decl_ranges.methods, stub_tag)) {
                continue;
            }
            const auto declared_name =
                declarations.stub_method_names.find(stub_tag);
            if (declared_name == declarations.stub_method_names.end() ||
                declared_name->second.empty()) {
                continue;
            }
            const auto owner =
                declarations.stub_owner_names.find(stub_index);
            if (owner == declarations.stub_owner_names.end() ||
                owner->second.empty()) {
                continue;
            }
            const auto class_name =
                chain_class_by_name.find(owner->second);
            if (class_name == chain_class_by_name.end() ||
                class_name->second.size() != 1) {
                continue;  // 桩 owner 不是本模块类 / 类名有歧义
            }
            const std::size_t stub_params =
                stub_index < consumer.methods.size()
                    ? consumer.methods[stub_index].params.count
                    : 0;
            const ast::Method* hit = nullptr;
            bool ambiguous = false;
            std::uint32_t current = class_name->second.front();
            for (int depth = 0;
                 current != 0 && depth < 64; ++depth) {
                const auto by_class = chain_methods.find(current);
                std::vector<const ast::Method*> candidates;
                if (by_class != chain_methods.end()) {
                    const auto by_name =
                        by_class->second.find(declared_name->second);
                    if (by_name != by_class->second.end()) {
                        candidates.reserve(by_name->second.size());
                        for (const ast::Method* candidate :
                             by_name->second) {
                            // R15-9：惰性 body parse 下未解析的真实方法体不
                            // 可能是活实现（活根闭包已覆盖所有消费者引用桩），
                            // 不能被当作声明桩候选填入空实现；19B 声明桩本身
                            // 无实现体，仍按原规则排除。
                            if (lazy_body_gate && candidate->body == 0 &&
                                method_has_implementation(module,
                                                          *candidate)) {
                                continue;
                            }
                            if (!method_has_implementation(module,
                                                           *candidate)) {
                                continue;
                            }
                            if (candidate->params.count != stub_params) {
                                continue;
                            }
                            candidates.push_back(candidate);
                        }
                    }
                }
                if (candidates.size() == 1) {
                    hit = candidates.front();
                    break;
                }
                if (candidates.size() > 1) {
                    ambiguous = true;  // 同一类内同名多候选
                    break;
                }
                const auto parent = chain_parent.find(current);
                current = parent == chain_parent.end() ? 0u
                                                       : parent->second;
            }
            if (hit != nullptr) {
                stub_targets_by_method[hit->tag].push_back(
                    StubTarget{stub_tag, stub_index});
                const auto hit_assembly =
                    stub_assembly_by_old.find(hit->owner);
                if (hit_assembly != stub_assembly_by_old.end() &&
                    stub_assemblies[hit_assembly->second].skip) {
                    private_resolved_methods.insert(hit->tag);
                }
                claimed.methods.insert(stub_index);
            } else if (ambiguous) {
                ++ambiguous_methods;
                ++result.stats.ambiguous_declaration_methods;
                if (ambiguous_method_names.size() < 256) {
                    ambiguous_method_names +=
                        (ambiguous_method_names.empty() ? "" : "、") +
                        declared_name->second;
                }
            }
        }
        if (stage_trace_enabled()) {
            // 类链核对日志：复用消费者类的模块侧继承链（旧 TAG），以及
            // 本次解析出的私有类可别名方法数。
            std::size_t aliasable_methods = private_resolved_methods.size();
            std::size_t aliasable_stubs = 0;
            for (const std::uint32_t method_tag :
                 private_resolved_methods) {
                const auto found = stub_targets_by_method.find(method_tag);
                if (found != stub_targets_by_method.end()) {
                    aliasable_stubs += found->second.size();
                }
            }
            for (const MergedAssembly& assembly : stub_assemblies) {
                if (!assembly.reuse_consumer) continue;
                if ((assembly.source->tag >> 24) != 0x49u) continue;
                std::string chain = assembly.name + "(" +
                                    hex8(assembly.tag) + ")";
                std::uint32_t current = assembly.source->base;
                std::size_t depth = 0;
                bool private_ancestor = false;
                while (current != 0 && current != 0xFFFFFFFFu &&
                       depth < 64) {
                    chain += " -> ";
                    chain += hex8(current);
                    const auto parent = stub_assembly_by_old.find(current);
                    if (parent != stub_assembly_by_old.end() &&
                        stub_assemblies[parent->second].skip) {
                        private_ancestor = true;
                    }
                    const auto next = chain_parent.find(current);
                    current = next == chain_parent.end() ? 0u
                                                         : next->second;
                    ++depth;
                }
                if (!private_ancestor) continue;
                std::fprintf(stderr,
                             "stage-trace: module#%zu stub-chain %s "
                             "aliasable methods=%zu stubs=%zu\n",
                             module_index, chain.c_str(), aliasable_methods,
                             aliasable_stubs);
            }
        }
    }
    std::size_t method_index = 0;
    // 同名声明桩形参数与模块实现不符的诊断（模块版本漂移）。只记录，
    // 不改变绑定：旧签名桩仍保持空实现，模块方法按隐藏名内部化。
    std::vector<StubSignatureMismatch> signature_mismatches;
    // 同名多候选配对关闭/失败的精确诊断（按名字去重后汇总）。
    std::vector<StubPairingFailure> pairing_failures;
    // owner 程序集类型表：模块程序集可达数百个，逐方法调用
    // assembly_is_class/window 会做 O(方法数×程序集数) 线性扫描（模块 #1
    // 14,516 方法 × 787 程序集）。预建一次，语义与原线性查找一致：
    // 仅当同 TAG 程序集存在且位于 0x49/0x19 空间时命中。
    struct OwnerKind {
        bool is_class = false;
        bool is_window = false;
    };
    std::unordered_map<std::uint32_t, OwnerKind> owner_kinds;
    owner_kinds.reserve(module.assemblies.size() * 2 + 1);
    for (const ast::Assembly& assembly : module.assemblies) {
        const std::uint32_t space = assembly.tag >> 24;
        if (space != 0x49u && space != 0x19u) continue;
        OwnerKind& kind = owner_kinds[assembly.tag];
        kind.is_class = space == 0x49u;
        kind.is_window = space == 0x19u;
    }
    // R14-7/P2：类方法逐条 normalized_name() 会构造临时 std::string；
    // 程序集数量远小于方法数，按旧程序集 TAG 预计算一次。
    std::unordered_map<std::uint32_t, std::string> owner_norm_by_old;
    owner_norm_by_old.reserve(stub_assembly_by_old.size());
    for (const auto& [old_tag, assembly_index] : stub_assembly_by_old) {
        owner_norm_by_old.emplace(
            old_tag, normalized_name(stub_assemblies[assembly_index].name));
    }
    // v1 形参类型诊断（仅提示）：模块类型码 → 原名，用于跨模块/消费者
    // 类型码空间的按名比较（自定义类型与类/窗口程序集）。
    std::unordered_map<std::uint32_t, std::string_view> module_type_names;
    module_type_names.reserve(module.types.size() + module.assemblies.size());
    for (const ast::TypeDecl& type : module.types) {
        const std::string_view type_name = ast::string_at(module, type.name);
        if (!type_name.empty()) module_type_names.emplace(type.tag, type_name);
    }
    for (const ast::Assembly& assembly : module.assemblies) {
        const std::string_view assembly_name =
            ast::string_at(module, assembly.name);
        if (!assembly_name.empty()) {
            module_type_names.emplace(assembly.tag, assembly_name);
        }
    }
    std::vector<StubSignatureMismatch> type_mismatches;
    // P3：窗口方法复用消费者窗口程序集时，按 owner 建一次方法下标索引，
    // 替换每个模块窗口方法的 O(消费者方法数) 线性扫描。仅在首次进入该
    // 路径时构建（大多数样本没有模块窗口方法）。
    std::unordered_map<std::uint32_t, std::vector<std::size_t>>
        consumer_methods_by_owner;
    bool consumer_methods_by_owner_ready = false;
    // B106：同一模块内同名同签名的重复公开子程序。ECL 导入这类 `.ec`
    // 时按名重绑模块方法体内的调用，命中第一个实现（fixture
    // b106-module-dup：两个 dupA 返回 1/2，callB 体内调用第二个，ECL
    // 运行输出 1；ecxx 此前按模块 TAG 调用第二个输出 2）。这里把后续
    // 同签名方法的方法级引用映射到第一个 TAG，方法本体仍按唯一 TAG
    // 克隆（消费者声明不重复，DCE 可裁剪）。
    std::unordered_map<std::string, std::uint32_t> first_imported_method_tag;
    const auto duplicate_method_key = [&module](const ast::Method& m) {
        // owner + 名 + 形参类型/数组维数/参考位。只在公开方法上构造，
        // 避免给大模块的私有方法增加 O(参数) 开销。
        std::string key;
        key.reserve(24 + m.params.count * 12);
        key.append(std::to_string(m.owner));
        key.push_back('|');
        key.append(ast::string_at(module, m.name));
        key.push_back('|');
        for (std::uint32_t p = 0; p < m.params.count; ++p) {
            const ast::VarDecl& param = module.vars[m.params.begin + p];
            key.append(std::to_string(param.type));
            key.push_back(',');
            key.append(std::to_string(param.dims));
            key.push_back(',');
            key.append(std::to_string(param.flags & 0x2u));
            key.push_back(';');
        }
        return key;
    };
    for (const ast::Method& method : module.methods) {
        const std::size_t current_method = method_index++;
        const auto owner_kind = owner_kinds.find(method.owner);
        const bool window_method =
            owner_kind != owner_kinds.end() && owner_kind->second.is_window;
        const bool class_method =
            owner_kind != owner_kinds.end() &&
            (owner_kind->second.is_window || owner_kind->second.is_class);
        MergedMethod merged;
        merged.source = &method;
        const std::string_view original =
            ast::string_at(module, method.name);
        if (model::method_is_public(method.attr) && !original.empty()) {
            module_export_names.insert(original);
        }
        // v1 形参类型诊断用（原始模块类型码；比较时按名/库空间处理）。
        // P3：延迟到 note_type_mismatch 真正需要时再取值。
        ModuleParamTypes module_param_types{module, method.params, {}, false};
        StubPairing pairing;
        pairing.module_owner = method.owner;
        if (same_name_index != nullptr) {
            const SameNameGroup* group = same_name_index->find(original);
            if (group != nullptr &&
                SameNamePairingIndex::ordinal_of(
                    *group, method.tag, &pairing.implementation_ordinal)) {
                pairing.group = group;
            }
        }
        // R15-9：惰性 body parse 下未解析的方法必然不在活根闭包内；不进
        // MergedMethod（不分配 TAG/隐藏名/克隆），等价于提前 prune，省掉
        // 死方法在 merge 阶段的全部工作。同名配对序号已在上方递增，故
        // 活方法的 `implementation_ordinal` 与全量遍历完全一致。
        if (lazy_body_gate && method.body == 0 &&
            method_has_implementation(module, method)) {
            continue;
        }
        // IDE 声明桩：消费者已声明该公开方法（tag 可能不同）。就地填充
        // 真实方法体，不再追加副本（避免重复方法/变量与类布局类型码漂移）。
        // 真实 IDE 工程按名字（优先）在模块记录区间内匹配；合成样本 TAG
        // 相等时同一路径直接命中。TAG/owner/名字/位置保持消费者侧。
        std::string_view owner_norm;
        if (class_method) {
            const auto owner = owner_norm_by_old.find(method.owner);
            if (owner != owner_norm_by_old.end()) {
                owner_norm = owner->second;
            }
        }
        // 模块窗口程序集已复用消费者 `.e` 中带完整实现体的窗口方法（t2e
        // 写出的模块窗口资源）：同名方法不再克隆/填充，只登记 old→new
        // TAG，供 0x0A 事件重定位与消费者调用引用使用。
        if (window_method && declarations.ide_format) {
            const auto owner = stub_assembly_by_old.find(method.owner);
            if (owner != stub_assembly_by_old.end() &&
                stub_assemblies[owner->second].reuse_consumer) {
                const std::uint32_t consumer_owner =
                    stub_assemblies[owner->second].tag;
                // 未命名/私有窗口方法在导入时使用隐藏名，消费者 `.e`
                // 保存的就是同一隐藏名，按它匹配。
                const std::string window_name =
                    original.empty()
                        ? hidden_name(module_index, "m", method.tag)
                        : std::string(original);
                std::uint32_t matched_tag = 0;
                std::size_t matches = 0;
                if (!consumer_methods_by_owner_ready) {
                    consumer_methods_by_owner.reserve(
                        consumer.assemblies.size() * 2 + 1);
                    for (std::size_t i = 0; i < consumer.methods.size();
                         ++i) {
                        consumer_methods_by_owner[consumer.methods[i].owner]
                            .push_back(i);
                    }
                    consumer_methods_by_owner_ready = true;
                }
                const auto owned_methods =
                    consumer_methods_by_owner.find(consumer_owner);
                if (owned_methods != consumer_methods_by_owner.end()) {
                    for (const std::size_t candidate_index :
                         owned_methods->second) {
                        const ast::Method& candidate =
                            consumer.methods[candidate_index];
                        if ((candidate.attr & 0x80u) != 0) continue;
                        if (candidate.body == 0) continue;
                        if (ast::string_at(consumer, candidate.name) !=
                            window_name) {
                            continue;
                        }
                        matched_tag = candidate.tag;
                        ++matches;
                    }
                }
                if (matches == 1) {
                    tag_map[method.tag] = matched_tag;
                    method_tag_map[method.tag] = matched_tag;
                    if (model::method_is_public(method.attr)) {
                        add_public_mapping(method.tag, matched_tag,
                                           ast::RefKind::Method);
                    }
                    continue;
                }
            }
        }
        bool ambiguous_match = false;
        // B126/C：模块 UI/外库方法被跳过填充时，消费者声明桩保留 `.e` 里
        // 的 `type=0` 形参（实测真实 IDE 的 0x35/0x31 声明桩全部 type=0）。
        // 绑定/检查按桩签名检查调用会把文本/数组当整数（10044）、把可空
        // 形参当必填（10042/10043）。ECL 加载模块后按模块 `.ec` 的真实签名
        // 检查调用，不使用桩；这里只把签名元数据回填进桩，不注入方法体。
        // 形参数一致才回填（match_stub 已按此过滤），桩仍保持空声明/空体。
        const auto backfill_skipped_stub_signature = [&](std::size_t stub_index) {
            if (stub_index >= consumer.methods.size()) return;
            backfill_stub_signature(consumer, module,
                                    consumer.methods[stub_index], method,
                                    type_map);
        };
        // 模块 UI 方法按安全规则填充（对齐 ECL：模块窗口/UI 方法内联进
        // 消费者）。只有窗口程序集方法（事件桩保持原样）与不安全的 UI
        // 方法（0x52 不是 `载入` 第 1 实参，或引用 0x15/0x16/0x26 控件/
        // 菜单 TAG）继续跳过；安全方法（0x52 仅 `载入` 第 1 实参、无控件
        // TAG）正常填充，其窗口对象 TAG 由 0x400 合并路径重映射。
        if (fill_module_ui_skip && declarations.ide_format &&
            method_has_implementation(module, method)) {
            // 窗口程序集方法必然被 classify 首条规则判为 WindowAssembly，
            // 无需再遍历方法体；同时写入缓存供闭包复用。
            ModuleUiMethodKind ui = ModuleUiMethodKind::WindowAssembly;
            if (window_method) {
                if (method.tag != 0) ui_kind_cache.emplace(method.tag, ui);
            } else {
                ui = classify_ui(method);
            }
            if (ui != ModuleUiMethodKind::NotUi &&
                ui != ModuleUiMethodKind::SafeLoadOnly) {
                switch (ui) {
                    case ModuleUiMethodKind::WindowAssembly:
                        ++skipped_ui_window_assembly;
                        break;
                    case ModuleUiMethodKind::UnsafeWindowRef:
                        ++skipped_ui_window_refs;
                        break;
                    case ModuleUiMethodKind::UnsafeControlRef:
                        ++skipped_ui_control_refs;
                        break;
                    case ModuleUiMethodKind::UnsafeUnresolvedConst:
                        ++skipped_ui_unresolved_consts;
                        break;
                    case ModuleUiMethodKind::UnsafeStructChoose:
                        ++skipped_ui_struct_choices;
                        break;
                    default:
                        break;
                }
                ++skipped_ui_methods;
                ++result.stats.skipped_module_ui_methods;
                // 跳过填充：把模块真实签名回填到消费者声明桩（见上）。
                {
                    bool stub_ambiguous = false;
                    const std::size_t stub_index = match_stub_method(
                        declarations, decl_ranges, claimed, method.tag,
                        method.params.count, original, owner_norm,
                        class_method && !owner_norm.empty(), &stub_ambiguous,
                        &pairing, nullptr, nullptr, &module_type_names, nullptr,
                        nullptr);
                    if (stub_index != kNoInlineIndex) {
                        backfill_skipped_stub_signature(stub_index);
                    }
                }
                continue;
            }
        }
        // IDE 消费者：方法体引用非 krnln 支持库命令时不填充（链接兼容性，
        // 见 analyze_module_library_deps 注释）；其余按名/记录空间填充。
        const bool foreign_library =
            !fill_foreign_library_methods && declarations.ide_format &&
            current_method < library_deps.foreign.size() &&
            library_deps.foreign[current_method] != 0;
        if (foreign_library) ++foreign_library_methods;
        const bool ctor_dtor_method =
            original == "_初始化" || original == "_销毁";
        const bool private_class_owner =
            class_method && module_private_class_enabled() &&
            (method.owner >> 24) == 0x49u &&
            stub_assembly_by_old.find(method.owner) !=
                stub_assembly_by_old.end() &&
            stub_assemblies[stub_assembly_by_old.find(method.owner)->second]
                .skip;
        const std::vector<StubTarget>* chain_targets = nullptr;
        if (stub_chain_active) {
            const auto resolved = stub_targets_by_method.find(method.tag);
            if (resolved != stub_targets_by_method.end()) {
                chain_targets = &resolved->second;
            }
        }
        const auto fill_declaration_stub =
            [&](const StubTarget& target) {
                merged.fill_existing = true;
                merged.consumer_index = target.stub_index;
                merged.tag = target.stub_tag;
                merged.name = original;
                merged.is_public = false;
                // 填充路径保留消费者 owner；owner=0 让平坦方法发射循环
                // 负责替换实现体（类区间保持不变）。
                merged.owner = 0;
                ++filled_methods;
                ++result.stats.filled_declaration_methods;
                tag_map[method.tag] = merged.tag;
                method_tag_map[method.tag] = merged.tag;
                preserve_tag(merged.tag);
                // B125：按继承链解析到祖先类的实现体时，名称连接必须按
                // 实现体的实际声明类做裸名解析（ECL 只查方法所属类的直接
                // 成员表，B100-R7）。派生声明桩的 owner 与实现体声明类
                // 不同时记录下来，扫描 10006/10008 时改用声明类。
                const auto lexical =
                    stub_assembly_by_old.find(method.owner);
                if (lexical != stub_assembly_by_old.end() &&
                    target.stub_index < consumer.methods.size()) {
                    const std::uint32_t lexical_tag =
                        stub_assemblies[lexical->second].tag;
                    if (lexical_tag !=
                        consumer.methods[target.stub_index].owner) {
                        result.imported_method_resolution_owners.emplace(
                            target.stub_tag, lexical_tag);
                    }
                }
            };
        // 模块内联的子模块声明桩方法（19B，无实现；TAG 落在模块自身 0x0C
        // 记录声明的子模块区间内）：本模块不提供实现，消费者同名声明桩由
        // 子模块自己的 0x0C 记录/.ec 负责填充。这里只登记 old→消费者桩
        // TAG，不填充/克隆——否则 19B 空桩会覆盖子模块真实实现，结构返回
        // 类型也会退化为 0，模块体里的结构赋值随之失配；私有类路径还会把
        // 它当成“无接收者的类方法”使 codegen 失败。
        // 按 名字 + 形参数（类方法另加 owner 类名）唯一匹配；候选不能落在
        // 本模块自己的声明区间（那是本模块导出的 API，不是子模块声明），
        // 不唯一则不绑。
        if (!merged.fill_existing && !original.empty() &&
            declarations.ide_format && !submodule_tag_ranges.empty() &&
            in_tag_ranges(submodule_tag_ranges, method.tag) &&
            !method_has_implementation(module, method)) {
            std::uint32_t matched_tag = 0;
            std::size_t matched_count = 0;
            const auto candidates =
                declarations.stub_methods_by_name.find(original);
            if (candidates != declarations.stub_methods_by_name.end()) {
                for (const std::size_t index : candidates->second) {
                    if (index >= consumer.methods.size()) continue;
                    const auto params =
                        declarations.stub_param_counts.find(index);
                    if (params == declarations.stub_param_counts.end() ||
                        params->second != method.params.count) {
                        continue;
                    }
                    if (class_method && !owner_norm.empty()) {
                        const auto owner =
                            declarations.stub_owner_names.find(index);
                        if (owner == declarations.stub_owner_names.end() ||
                            owner->second != owner_norm) {
                            continue;
                        }
                    }
                    const auto stub_tag = declarations.stub_tags.find(index);
                    if (stub_tag == declarations.stub_tags.end()) continue;
                    if (!decl_ranges.methods.empty() &&
                        in_tag_ranges(decl_ranges.methods, stub_tag->second)) {
                        continue;  // 本模块自己的导出声明
                    }
                    matched_tag = stub_tag->second;
                    ++matched_count;
                }
            }
            if (matched_count == 1 && matched_tag != 0) {
                tag_map[method.tag] = matched_tag;
                method_tag_map[method.tag] = matched_tag;
                add_public_mapping(method.tag, matched_tag,
                                   ast::RefKind::Method);
                if (std::getenv("ECXX_DEBUG_MODULE_TYPES") != nullptr) {
                    std::fprintf(
                        stderr,
                        "debug-cross-module-method: module=%zu old=0x%08X "
                        "new=0x%08X name=\"%s\"\n",
                        module_index, method.tag, matched_tag,
                        std::string(original).c_str());
                }
                continue;
            }
        }
        // IDE 私有类方法：链式解析命中的声明桩不再就地填充，而是把实现
        // 克隆到私有类并由 result.tag_map 把桩 TAG 别名到克隆 TAG
        // （方案 C）。克隆失败时第二遍回退为旧的就地填充。
        if (private_class_owner) {
            if (chain_targets != nullptr && !chain_targets->empty()) {
                if (module_method_alias_enabled()) {
                    for (const StubTarget& target : *chain_targets) {
                        PrivateStubAlias alias;
                        alias.source = &method;
                        alias.stub_tag = target.stub_tag;
                        alias.stub_index = target.stub_index;
                        alias.module_tag = method.tag;
                        alias.owner_old = method.owner;
                        alias.ctor_dtor = ctor_dtor_method;
                        alias.name = original;
                        alias_records.push_back(std::move(alias));
                        forced_alias_methods.insert(method.tag);
                    }
                    deferred_private.push_back(&method);
                    continue;
                }
                // 别名回退档：回到旧的就地填充（只填第一个桩）。
                fill_declaration_stub(chain_targets->front());
                methods.push_back(std::move(merged));
                continue;
            }
            // 链式解析未命中：不允许再按名字跨类挑一个同名方法（这正是
            // 模块 #7 同名多候选的根因）。只进入第二遍按需克隆。
            if (!stub_chain_active && !foreign_library) {
                std::size_t private_stub = match_stub_method(
                    declarations, decl_ranges, claimed, method.tag,
                    method.params.count, original, owner_norm,
                    class_method && !owner_norm.empty(), &ambiguous_match,
                    &pairing, &signature_mismatches, &module_param_types,
                    &module_type_names, &type_mismatches, &pairing_failures);
                if (private_stub != kNoInlineIndex) {
                    const auto stub_tag =
                        declarations.stub_tags.find(private_stub);
                    if (stub_tag != declarations.stub_tags.end()) {
                        fill_declaration_stub(
                            StubTarget{stub_tag->second, private_stub});
                        claimed.methods.insert(private_stub);
                        methods.push_back(std::move(merged));
                        continue;
                    }
                } else if (ambiguous_match) {
                    ++ambiguous_methods;
                    ++result.stats.ambiguous_declaration_methods;
                    if (ambiguous_method_names.size() < 256) {
                        ambiguous_method_names +=
                            (ambiguous_method_names.empty() ? "" : "、") +
                            std::string(original);
                    }
                }
            }
            deferred_private.push_back(&method);
            continue;
        }
        // 公开/复用类的链式命中：就地填充第一个桩；同一实现对应的其余
        // 消费者桩（多派生类）别名到该实现 TAG，保持空声明不参与虚分派。
        if (chain_targets != nullptr && !chain_targets->empty()) {
            fill_declaration_stub(chain_targets->front());
            for (std::size_t i = 1; i < chain_targets->size(); ++i) {
                const StubTarget& extra = (*chain_targets)[i];
                add_public_mapping(extra.stub_tag, merged.tag,
                                   ast::RefKind::Method);
                if (extra.stub_index < consumer.methods.size()) {
                    consumer.methods[extra.stub_index].attr |= 0x40u;
                }
                ++result.stats.aliased_private_methods;
            }
            methods.push_back(std::move(merged));
            continue;
        }
        const std::size_t stub_index =
            foreign_library
                ? kNoInlineIndex
                : match_stub_method(declarations, decl_ranges, claimed,
                                    method.tag, method.params.count, original,
                                    owner_norm,
                                    class_method && !owner_norm.empty(),
                                    &ambiguous_match, &pairing,
                                    &signature_mismatches, &module_param_types,
                                    &module_type_names, &type_mismatches,
                                    &pairing_failures);
        if (stub_index != kNoInlineIndex) {
            const auto stub_tag = declarations.stub_tags.find(stub_index);
            if (stub_tag != declarations.stub_tags.end()) {
                merged.fill_existing = true;
                merged.consumer_index = stub_index;
                merged.tag = stub_tag->second;
                merged.name = original;
                merged.is_public = false;  // 与追加路径一致：模块体内部化
                claimed.methods.insert(stub_index);
                ++filled_methods;
                ++result.stats.filled_declaration_methods;
                // B125：与链式填充同口径——实现体声明类与声明桩 owner
                // 不同时交给名称连接扫描按声明类解析。
                const auto lexical =
                    stub_assembly_by_old.find(method.owner);
                if (lexical != stub_assembly_by_old.end() &&
                    stub_index < consumer.methods.size()) {
                    const std::uint32_t lexical_tag =
                        stub_assemblies[lexical->second].tag;
                    if (lexical_tag != consumer.methods[stub_index].owner) {
                        result.imported_method_resolution_owners.emplace(
                            stub_tag->second, lexical_tag);
                    }
                }
            }
        } else if (ambiguous_match) {
            ++ambiguous_methods;
            ++result.stats.ambiguous_declaration_methods;
            if (ambiguous_method_names.size() < 256) {
                ambiguous_method_names +=
                    (ambiguous_method_names.empty() ? "" : "、") +
                    std::string(original);
            }
        }
        if (!merged.fill_existing) {
            merged.tag = allocator.allocate(0x04u);
            // IDE 0x0C 消费者只按声明桩暴露模块符号；模块中未被声明的
            // 导出方法（如模块内部类/未导出 API）必须内部化，不能以原名/
            // 公开位进入消费者命名空间，否则与本地方法同名会产生歧义。
            merged.is_public =
                model::method_is_public(method.attr) &&
                !declarations.ide_format;
        }
        if (class_method) {
            const auto owner = stub_assembly_by_old.find(method.owner);
            if (owner != stub_assembly_by_old.end() &&
                stub_assemblies[owner->second].skip) {
                // 私有类方法不导入；调用点按悬空 TAG 生成显式空实现。
                continue;
            }
            if (owner == stub_assembly_by_old.end()) {
                return common::Status::failure(
                    "模块 #" + std::to_string(module_index) +
                    " 方法「" +
                    std::string(ast::string_at(module, method.name)) +
                    "」的 owner 程序集未导入: tag=" +
                    std::to_string(method.owner));
            }
            merged.owner = stub_assemblies[owner->second].tag;
            ++class_method_count;
        }
        // 类布局按名字查构造/析构（data_layout.cpp），`_初始化`/`_销毁`
        // 即使标记为私有也必须保留原名；其余私有方法继续改内部名。
        const bool ctor_dtor = original == "_初始化" || original == "_销毁";
        // 窗口程序集方法：ECL 事件方法（attr bit 0x4）与 `_<窗口/控件>_<事件>`
        // 命名的方法必须保留原名，否则事件表按名字找不到方法；改名后事件
        // 绑定（t2e 事件重建 / 运行期 eform 事件对）全部失效。
        const bool event_named =
            window_method &&
            ((method.attr & 0x4u) != 0 ||
             (!original.empty() && original.front() == '_'));
        if (!merged.fill_existing) {
            const bool visible =
                !original.empty() &&
                (merged.is_public || (class_method && ctor_dtor) ||
                 event_named);
            if (visible) {
                merged.name = original;
                if (merged.is_public) ++result.stats.public_methods;
                // 事件方法通常不公开：保留名字但继续登记为私有符号，消费者
                // 按名引用时仍得到“模块私有方法不可见”诊断。
                if (!merged.is_public) add_hidden(original);
            } else {
                merged.name = hidden_name(module_index, "m", method.tag);
                add_hidden(original);
                // R15-8：保留原始名供 LinkPlan 识别动态类方法取址
                // helper（`取类方法地址` 等通常是非公开方法，导入后名字
                // 会被 `__ecmod*_m_<旧TAG>` 替换）。
                if (!original.empty()) {
                    consumer.hidden_method_original_names.emplace_back(
                        merged.tag,
                        consumer.arena.strings.intern(original));
                }
            }
        }
        // C18-7：记录直接引入模块的初始化方法（平铺程序集；不递归
        // 内联依赖）。真实 `.ec` 的私有方法 name 为空，启动方法由支持库
        // 尾 tail[1]（模块初始化 TAG）标识；tail[1] 缺失时回退原名或
        // `_-@S<名>` 备注。只接受有实现体的方法，声明桩模块跳过。
        if (!class_method && method_has_implementation(module, method)) {
            bool is_startup = module_startup_tag != 0
                                  ? method.tag == module_startup_tag
                                  : original == "_启动子程序" ||
                                        original == "启动子程序";
            if (!is_startup && module_startup_tag == 0 && original.empty()) {
                const std::string_view remark =
                    ast::string_at(module, method.remark);
                is_startup = remark == "_-@S<_启动子程序>" ||
                             remark == "_-@S<启动子程序>";
            }
            if (is_startup) {
                result.module_startup_tags.push_back(merged.tag);
            }
        }
        // B106：模块方法体内的引用按 ECL 规则指向第一个同名同签名实现。
        std::uint32_t method_ref_target = merged.tag;
        // `fill_existing`（IDE/t2e 声明桩就地填充）同样要按名收敛：调用方
        // 声明的两个同名桩分别填充模块两个实现，方法体里的第二个引用必须
        // 改指第一个桩，否则 `.e` 通路运行值与 ECL 不一致。
        if (model::method_is_public(method.attr) && !original.empty()) {
            const auto [slot, inserted] = first_imported_method_tag.emplace(
                duplicate_method_key(method), merged.tag);
            if (!inserted) method_ref_target = slot->second;
        }
        tag_map[method.tag] = method_ref_target;
        method_tag_map[method.tag] = method_ref_target;
        preserve_tag(merged.tag);
        // 公开方法按名可见；窗口事件方法（attr 0x4 / `_窗口_事件` 命名）
        // 即使不公开也要登记 TAG 映射：0x0A 事件表用方法 TAG 引用它们，
        // 消费者重映射事件时依赖该映射。不公开不改变名字可见性。
        if (!merged.fill_existing && (merged.is_public || event_named) &&
            !original.empty()) {
            add_public_mapping(method.tag, method_ref_target,
                               ast::RefKind::Method);
        }
        methods.push_back(std::move(merged));
    }
    merge_mark(mark_method_loop);
    // ---------- 模块窗口程序集方法（提前导入） ----------
    // 0x19 窗口程序集方法在第一遍被 UI 策略整体跳过。这里先判定哪些窗口
    // 会实际合并（与下方窗口合并同口径），把它们的真实方法导入；这样
    // 私有类闭包能把窗口事件方法体里的调用边一并纳入，不会因导入顺序
    // 把窗口事件调用的私有类留成空桩。窗口/控件 TAG 到窗口合并阶段才
    // 分配；方法体克隆在 clone_arena 时进行，届时 tag_map 已完整。
    const auto window_present = [&consumer](std::string_view window_name,
                                            std::string_view asm_name) {
        // bind 按名字解析窗口（window_names）与窗口程序集；同名会出现歧义，
        // 因此消费者已声明同名窗口/程序集时不再合并（视为已内联）。
        if (window_name.empty()) return false;
        for (const ast::Window& window : consumer.windows) {
            if (ast::string_at(consumer, window.name) == window_name) {
                return true;
            }
        }
        if (asm_name.empty()) return false;
        for (const ast::Assembly& assembly : consumer.assemblies) {
            if (ast::string_at(consumer, assembly.name) == asm_name) {
                return true;
            }
        }
        return false;
    };
    std::unordered_set<std::uint32_t> merged_window_asm_old;
    {
        const auto consider_window = [&](std::uint32_t asm_tag,
                                         std::string_view window_name) {
            const auto found = stub_assembly_by_old.find(asm_tag);
            if (found == stub_assembly_by_old.end()) return;
            MergedAssembly& assembly = stub_assemblies[found->second];
            if ((assembly.source->tag >> 24) != 0x19u) return;
            if (assembly.skip || assembly.reuse_consumer) return;
            if (window_present(window_name, assembly.name)) return;
            merged_window_asm_old.insert(asm_tag);
        };
        if (!module_window_set.windows.empty()) {
            for (const model::WindowModel& window : module_window_set.windows) {
                consider_window(window.asm_tag, window.name);
            }
        } else {
            for (const model::WindowHeader& header : module_windows) {
                consider_window(header.asm_tag, header.name);
            }
        }
    }
    std::size_t imported_window_methods = 0;
    if (!merged_window_asm_old.empty()) {
        for (MergedAssembly& assembly : stub_assemblies) {
            if ((assembly.source->tag >> 24) != 0x19u) continue;
            if (assembly.skip || assembly.reuse_consumer) continue;
            if (merged_window_asm_old.find(assembly.source->tag) ==
                merged_window_asm_old.end()) {
                continue;
            }
            for (const ast::Method& method : module.methods) {
                if (method.owner != assembly.source->tag) continue;
                if (tag_map.find(method.tag) != tag_map.end()) continue;
                if (!method_has_implementation(module, method)) continue;
                const std::string_view original =
                    ast::string_at(module, method.name);
                const bool event_named =
                    (method.attr & 0x4u) != 0 ||
                    (!original.empty() && original.front() == '_');
                MergedMethod merged;
                merged.source = &method;
                merged.tag = allocator.allocate(0x04u);
                merged.owner = assembly.tag;
                merged.is_public = false;
                if (!original.empty()) {
                    merged.name = std::string(original);
                    add_hidden(original);
                    if (event_named) {
                        add_public_mapping(method.tag, merged.tag,
                                           ast::RefKind::Method);
                    }
                } else {
                    merged.name = hidden_name(module_index, "m", method.tag);
                }
                tag_map[method.tag] = merged.tag;
                method_tag_map[method.tag] = merged.tag;
                preserve_tag(merged.tag);
                // 第一遍已把这些方法计入 UI 跳过；随后导入后回退计数。
                const auto ui = ui_kind_cache.find(method.tag);
                if (ui != ui_kind_cache.end() &&
                    ui->second == ModuleUiMethodKind::WindowAssembly) {
                    if (skipped_ui_window_assembly != 0) {
                        --skipped_ui_window_assembly;
                    }
                    if (skipped_ui_methods != 0) --skipped_ui_methods;
                    if (result.stats.skipped_module_ui_methods != 0) {
                        --result.stats.skipped_module_ui_methods;
                    }
                }
                methods.push_back(std::move(merged));
                ++imported_window_methods;
            }
        }
    }
    // ---------- 模块私有类：按需克隆（第二遍） ----------
    // 第一遍只登记了 IDE 私有 0x49 类的方法；这里从消费者声明桩填充根
    // 出发做调用图闭包，只克隆真正可达的私有类/方法。未被引用的私有类
    // 保持 skip，其悬空 TAG 仍走原有显式空实现路径。
    if (!deferred_private.empty()) {
        std::unordered_set<std::uint32_t> imported_methods;
        std::unordered_set<std::uint32_t> closure_roots;
        imported_methods.reserve(methods.size() * 2 + 1);
        closure_roots.reserve(methods.size() / 4 + 1);
        for (const MergedMethod& method : methods) {
            if (method.source == nullptr) continue;
            imported_methods.insert(method.source->tag);
            if (method.fill_existing ||
                merged_window_asm_old.find(method.source->owner) !=
                    merged_window_asm_old.end()) {
                // 窗口事件方法是运行期绑定根：其调用边（私有类/结构）
                // 必须纳入闭包，否则事件触发后调用到空桩。
                closure_roots.insert(method.source->tag);
            }
        }
        std::size_t override_added = 0;
        std::unordered_set<std::uint32_t> virtual_named_methods;
        const PrivateClassClosure closure = compute_private_class_closure(
            module, imported_methods, closure_roots, forced_alias_methods,
            module_method_alias_enabled(), module_override_chain_enabled(),
            &override_added, &virtual_named_methods, stub_assembly_by_old,
            stub_assemblies, &ui_kind_cache,
            lazy_body_gate ? live_graph : nullptr);
        result.stats.override_chain_methods += override_added;
        // 1) 类程序集：先全部分配 TAG，再解析基类（基类可能排在后面）。
        for (MergedAssembly& assembly : stub_assemblies) {
            if ((assembly.source->tag >> 24) != 0x49u) continue;
            if (closure.classes.find(assembly.source->tag) ==
                closure.classes.end()) {
                continue;
            }
            if (!assembly.skip) continue;
            assembly.skip = false;
            assembly.private_class = true;
            assembly.tag = allocator.allocate(0x49u);
            preserve_tag(assembly.tag);
            tag_map[assembly.source->tag] = assembly.tag;
            type_map[assembly.source->tag] = assembly.tag;
            // 私有类不进入消费者命名空间：名字一律内部化，避免与消费者
            // 本地类同名造成 bind 歧义。
            assembly.name =
                hidden_name(module_index, "c", assembly.source->tag);
        }
        for (MergedAssembly& assembly : stub_assemblies) {
            if (closure.classes.find(assembly.source->tag) ==
                closure.classes.end()) {
                continue;
            }
            const std::uint32_t old_base = assembly.source->base;
            if (old_base == 0 || old_base == 0xFFFFFFFFu) {
                assembly.base = 0xFFFFFFFFu;
                continue;
            }
            const auto base = stub_assembly_by_old.find(old_base);
            if (base != stub_assembly_by_old.end() &&
                !stub_assemblies[base->second].skip) {
                assembly.base = stub_assemblies[base->second].tag;
            } else {
                assembly.base = 0xFFFFFFFFu;
            }
        }
        if (stage_trace_enabled()) {
            // 合并后类链（消费者 TAG → 克隆 TAG），用于核对方案 C 的
            // 继承方向：EDGE(0x49C6373C) -> 0x49E00007 -> 0x49E00002。
            for (const MergedAssembly& assembly : stub_assemblies) {
                if (!assembly.reuse_consumer) continue;
                if ((assembly.source->tag >> 24) != 0x49u) continue;
                std::string chain = assembly.name + "(" +
                                    hex8(assembly.tag) + ")";
                std::uint32_t current = assembly.source->base;
                std::size_t depth = 0;
                bool private_ancestor = false;
                while (current != 0 && current != 0xFFFFFFFFu &&
                       depth < 64) {
                    const auto mapped = tag_map.find(current);
                    const std::uint32_t merged =
                        mapped == tag_map.end() ? current : mapped->second;
                    chain += " -> ";
                    chain += hex8(merged);
                    const auto source =
                        stub_assembly_by_old.find(current);
                    if (source != stub_assembly_by_old.end()) {
                        if (stub_assemblies[source->second].private_class) {
                            private_ancestor = true;
                        }
                        current = stub_assemblies[source->second]
                                      .source->base;
                    } else {
                        current = 0;
                    }
                    ++depth;
                }
                if (!private_ancestor) continue;
                std::fprintf(stderr,
                             "stage-trace: module#%zu merged-chain %s\n",
                             module_index, chain.c_str());
            }
        }
        // 2) 方法：分配 TAG 并入队；构造/析构保留原名（data_layout 按名
        // 查找），其余方法内部化，避免进入消费者可见集。
        std::unordered_map<std::uint32_t, std::uint32_t> private_clone_tags;
        private_clone_tags.reserve(closure.methods.size());
        for (const ast::Method* source : deferred_private) {
            if (closure.methods.find(source->tag) ==
                closure.methods.end()) {
                continue;
            }
            const auto owner = stub_assembly_by_old.find(source->owner);
            if (owner == stub_assembly_by_old.end() ||
                stub_assemblies[owner->second].skip) {
                continue;
            }
            MergedMethod merged;
            merged.source = source;
            merged.tag = allocator.allocate(0x04u);
            merged.owner = stub_assemblies[owner->second].tag;
            merged.is_public = false;
            const std::string original(ast::string_at(module, source->name));
            const bool ctor_dtor =
                original == "_初始化" || original == "_销毁";
            if ((ctor_dtor || virtual_named_methods.find(source->tag) !=
                                  virtual_named_methods.end()) &&
                !original.empty()) {
                merged.name = original;
                if (!ctor_dtor) add_hidden(original);
            } else {
                merged.name = hidden_name(module_index, "m", source->tag);
                add_hidden(original);
                // R15-8：私有类方法的原始名同上（动态取址 helper 识别）。
                if (!original.empty()) {
                    consumer.hidden_method_original_names.emplace_back(
                        merged.tag,
                        consumer.arena.strings.intern(original));
                }
            }
            tag_map[source->tag] = merged.tag;
            method_tag_map[source->tag] = merged.tag;
            private_clone_tags.emplace(source->tag, merged.tag);
            preserve_tag(merged.tag);
            if (std::getenv("ECXX_DUMP_CLASS_METHODS") != nullptr) {
                std::fprintf(stderr,
                             "class-method: module#%zu class=\"%s\" "
                             "old=0x%08X new=0x%08X name=\"%s\"\n",
                             module_index,
                             stub_assemblies[owner->second].name.c_str(),
                             source->tag, merged.tag, original.c_str());
            }
            ++class_method_count;
            methods.push_back(std::move(merged));
        }
        // 3) 方法级 TAG 别名：把消费者声明桩 TAG 重定向到私有类克隆
        // TAG，桩保留 19B 空声明并标内部位 0x40（不参与虚分派）。
        // 克隆失败（cloneable 拒绝）时回退到旧的就地填充，避免声明桩
        // 变成空实现而丢了模块实现。
        std::size_t alias_failed = 0;
        std::size_t module_aliases = 0;
        for (const PrivateStubAlias& alias : alias_records) {
            const auto clone = private_clone_tags.find(alias.module_tag);
            if (clone != private_clone_tags.end()) {
                add_public_mapping(alias.stub_tag, clone->second,
                                   ast::RefKind::Method);
                if (alias.stub_index < consumer.methods.size()) {
                    consumer.methods[alias.stub_index].attr |= 0x40u;
                }
                ++result.stats.aliased_private_methods;
                ++module_aliases;
                continue;
            }
            ++alias_failed;
            MergedMethod fallback;
            fallback.source = alias.source;
            fallback.fill_existing = true;
            fallback.consumer_index = alias.stub_index;
            fallback.tag = alias.stub_tag;
            fallback.owner = 0;
            fallback.name = alias.name;
            fallback.is_public = false;
            tag_map[alias.module_tag] = alias.stub_tag;
            method_tag_map[alias.module_tag] = alias.stub_tag;
            preserve_tag(alias.stub_tag);
            ++filled_methods;
            ++result.stats.filled_declaration_methods;
            methods.push_back(std::move(fallback));
        }
        if (module_aliases != 0 || alias_failed != 0 ||
            override_added != 0) {
            result.warnings.push_back(
                "模块 #" + std::to_string(module_index) + " 方法级 TAG 别名 " +
                std::to_string(module_aliases) +
                " 个消费者声明桩到模块私有类克隆（" +
                std::to_string(alias_failed) +
                " 个克隆失败已回退填充；虚方法覆盖链补入 " +
                std::to_string(override_added) + " 个方法）");
        }
        if (stage_trace_enabled() &&
            (!closure.classes.empty() || !alias_records.empty())) {
            std::fprintf(stderr,
                         "stage-trace: module#%zu private-class cache=%zu "
                         "methods=%zu aliases=%zu alias_failed=%zu "
                         "override=%zu\n",
                         module_index, closure.classes.size(),
                         closure.methods.size(), module_aliases, alias_failed,
                         override_added);
        }
    }
    // 复用消费者类：消费者声明只有类壳/公开方法，基类可能是模块私有
    // 类。模块实现方法里的隐式 self 调用依赖这条继承边，必须把消费者
    // 程序集的 base 改到合并后的（可能是克隆的）基类 TAG。
    // R23-R1：该回填不依赖私有类闭包是否非空（模块 #6 无延迟私有类时
    // 也要回填），因此放在 `deferred_private` 分支外无条件执行；仅在
    // reuse_consumer 且模块 base 能映射到消费者/合并后的类时才设置。
    for (const MergedAssembly& assembly : stub_assemblies) {
        if (!assembly.reuse_consumer) continue;
        if ((assembly.source->tag >> 24) != 0x49u) continue;
        const std::uint32_t old_base = assembly.source->base;
        if (old_base == 0 || old_base == 0xFFFFFFFFu) continue;
        std::uint32_t new_base = 0;
        const auto mapped = tag_map.find(old_base);
        if (mapped != tag_map.end()) {
            new_base = mapped->second;
        } else {
            const auto base = stub_assembly_by_old.find(old_base);
            if (base != stub_assembly_by_old.end() &&
                !stub_assemblies[base->second].skip) {
                new_base = stub_assemblies[base->second].tag;
            }
        }
        if (new_base == 0 || new_base == 0xFFFFFFFFu) continue;
        for (ast::Assembly& candidate : consumer.assemblies) {
            if (candidate.tag != assembly.tag) continue;
            candidate.base = new_base;
            break;
        }
    }
    // G2：记录消费者直接调用的 0x0D 外部易包方法。调用引用保留模块侧
    // TAG（RefKind::Module），因此运行期派发以 module_tag 为键；签名取
    // 合并后的消费者声明桩（fill_existing）或模块克隆方法。
    if (epk_methods != nullptr) {
        for (const MergedMethod& method : methods) {
            if (method.source == nullptr) continue;
            const auto epk = epk_methods->find(method.source->tag);
            if (epk == epk_methods->end()) continue;
            ExternalEpkMethod record;
            record.module_index = module_index;
            record.module_tag = method.source->tag;
            record.consumer_tag = method.tag;
            record.consumer_index = method.fill_existing
                                        ? method.consumer_index
                                        : 0xFFFFFFFFu;
            record.epk_name = epk->second;
            record.method_name =
                std::string(ast::string_at(module, method.source->name));
            // 直达边：消费者声明桩（0x0C 声明、attr&0x80）直接调用一个被
            // 0x0D 标记为外部易包的方法。ECL 静态编译同样禁止该形态；
            // 该桩被 LinkPlan 保留即视为可达（cli 的 10148 判定）。
            if (method.fill_existing &&
                method.consumer_index < consumer.methods.size()) {
                const ast::Method& stub =
                    consumer.methods[method.consumer_index];
                ExternalEpkCall direct;
                direct.module_index = module_index;
                direct.module_name = std::string(module_name);
                direct.caller_assembly = module_assembly_display_name(
                    consumer, stub.owner);
                direct.caller_method = ast::string_at(consumer, stub.name);
                direct.caller_method_tag = method.source->tag;
                direct.callee_method = record.method_name;
                direct.callee_method_tag = method.source->tag;
                direct.epk_name = record.epk_name;
                direct.consumer_caller_tag = method.tag;
                direct.declared_direct = true;
                result.external_epk_calls.push_back(std::move(direct));
            }
            result.external_epk_methods.push_back(std::move(record));
        }
    }
    if (!methods.empty()) {
        method_assembly_tag = allocator.allocate(0x09u);
        result.preserved_tags.push_back(method_assembly_tag);
    }
    result.stats.skipped_class_methods += class_method_count;

    // 消费者声明桩中仍未被填充、且模块也没有同名导出方法的部分：明确
    // 记录（可能是模块版本不一致/IDE 改名），禁止静默错配。
    std::size_t unmatched_stubs = 0;
    std::string unmatched_stub_names;
    if (declarations.ide_format && !decl_ranges.methods.empty()) {
        for (const auto& [stub_tag, stub_index] : declarations.stub_methods) {
            if (!in_tag_ranges(decl_ranges.methods, stub_tag)) continue;
            if (claimed.methods.find(stub_index) != claimed.methods.end()) {
                continue;
            }
            const auto declared_name =
                declarations.stub_method_names.find(stub_tag);
            if (declared_name != declarations.stub_method_names.end() &&
                module_export_names.find(declared_name->second) !=
                    module_export_names.end()) {
                continue;  // 同名多候选：已计入 ambiguous，不重复报告
            }
            ++unmatched_stubs;
            if (unmatched_stub_names.size() < 256 &&
                declared_name != declarations.stub_method_names.end()) {
                unmatched_stub_names +=
                    (unmatched_stub_names.empty() ? "" : "、") +
                    declared_name->second;
            }
        }
    }
    result.stats.unmatched_declaration_stubs += unmatched_stubs;

    merge_mark(mark_methods);
    // 模块 0x19 窗口程序集只有绑定到窗口对象后才有意义。窗口对象 TAG
    // （0x52）、窗口自身 TAG（0x06）、控件/菜单 TAG（0x16/0x26）全部
    // 重新分配到消费者 TAG 空间，并登记 old→new 供 0x0A 事件重映射。
    // 窗口/控件/菜单条目本体随模型一起复制，writer 直接写出 0x400；
    // 条目字节内的事件方法 TAG 就地重定位（真实模块 0x0A 常为空）。
    // 消费者 `.e` 已内联同名窗口（IDE 格式）时跳过，避免 TAG/名字重复
    // （window_present 已在方法导入前的“窗口程序集方法提前导入”段定义）。
    // 窗口条目解析失败时仍沿用旧路径：只同步窗口头 TAG/名称（无条目数据）。
    std::vector<model::WindowModel> fallback_windows;
    const std::vector<model::WindowModel>* window_models =
        &module_window_set.windows;
    const bool have_entry_data = !module_window_set.windows.empty();
    if (!have_entry_data && !module_windows.empty()) {
        fallback_windows.reserve(module_windows.size());
        for (const model::WindowHeader& header : module_windows) {
            model::WindowModel model;
            model.asm_tag = header.asm_tag;
            model.self_tag = header.self_tag;
            model.name = header.name;
            model.remark = header.remark;
            model.control_tags = header.control_tags;
            model.record_count = header.record_count;
            fallback_windows.push_back(std::move(model));
        }
        window_models = &fallback_windows;
    }

    // 条目扩展数据中解析出的窗口/控件事件（TAG 已是导入后的新值）。
    struct PendingEntryEvent {
        std::uint32_t window_tag = 0;
        std::uint32_t target_tag = 0;
        std::uint32_t event_id = 0;
        std::uint32_t method_tag = 0;
    };
    std::vector<PendingEntryEvent> extension_events;
    std::size_t extension_event_malformed = 0;
    // 菜单条目 mid_raw 首 u32 的事件方法 TAG 无法解析的条目数。
    std::size_t menu_event_malformed = 0;

    std::size_t merged_windows = 0;
    std::size_t skipped_windows = 0;
    std::size_t relocated_entry_tags = 0;
    std::unordered_set<std::uint32_t> used_window_objects;
    // result.windows 跨模块累积；本模块的重定位/事件解析只处理本次新增段。
    const std::size_t window_record_begin = result.windows.size();
    consumer.windows.reserve(consumer.windows.size() + window_models->size());
    for (const model::WindowModel& source_window : *window_models) {
        // 来源身份先于合并/去重记录：t2e 消费者已把模块窗口写进 0x400 并
        // 复用同名 0x19 程序集（reuse_consumer），此时不会产生
        // ModuleWindowRecord；CLI 仍需知道这些资源段窗口不是工程自有窗口
        // （否则启动窗口判定会把模块窗口当启动窗口，GUI 程序挂起）。
        ModuleWindowIdentity identity;
        identity.name = source_window.name;
        const auto identity_asm =
            stub_assembly_by_old.find(source_window.asm_tag);
        identity.asm_tag =
            identity_asm == stub_assembly_by_old.end()
                ? source_window.asm_tag
                : stub_assemblies[identity_asm->second].tag;
        if (identity.asm_tag == 0) identity.asm_tag = source_window.asm_tag;
        result.window_identities.push_back(std::move(identity));
        const auto found = stub_assembly_by_old.find(source_window.asm_tag);
        if (found == stub_assembly_by_old.end() ||
            (stub_assemblies[found->second].source->tag >> 24) != 0x19u) {
            ++skipped_windows;
            continue;
        }
        MergedAssembly& assembly = stub_assemblies[found->second];
        if (window_present(source_window.name, assembly.name)) {
            ++skipped_windows;
            continue;
        }
        model::WindowModel window = source_window;
        // 模块窗口的类型码对应模块自己的库表；保留短名表供 typeinfos 按
        // 名字解析（不改单元条目字节，运行期行为保持原样）。
        window.source_library_names.reserve(module.libraries.size());
        for (const ast::StringId id : module.libraries) {
            window.source_library_names.emplace_back(ast::string_at(module, id));
        }
        // 窗口对象 TAG：优先沿用模块已有的 old→new 映射（程序集 attr 的
        // 对象 TAG 通常与窗口表首项相同），一个程序集挂多个窗口时另分配。
        std::uint32_t object_tag = 0;
        if (source_window.object_tag != 0) {
            const auto mapped = tag_map.find(source_window.object_tag);
            if (mapped != tag_map.end()) object_tag = mapped->second;
        }
        if (object_tag == 0) object_tag = assembly.window_object_tag;
        if (object_tag == 0 || !used_window_objects.insert(object_tag).second) {
            object_tag = allocator.allocate(0x52u);
            preserve_tag(object_tag);
            used_window_objects.insert(object_tag);
        }
        if (source_window.object_tag != 0 &&
            tag_map.find(source_window.object_tag) == tag_map.end()) {
            tag_map[source_window.object_tag] = object_tag;
            add_public_mapping(source_window.object_tag, object_tag,
                               ast::RefKind::Window);
        }
        if (source_window.asm_tag != 0) {
            tag_map[source_window.asm_tag] = assembly.tag;
        }
        window.asm_tag = assembly.tag;
        window.object_tag = object_tag;
        window.self_tag = allocator.allocate(0x06u);
        preserve_tag(window.self_tag);
        if (source_window.self_tag != 0) {
            tag_map[source_window.self_tag] = window.self_tag;
            // 0x0A 事件的 target_tag 可以是窗口自身（0x06）或控件/菜单
            // （0x16/0x26）：事件表重映射依赖这些 TAG，登记到对外映射。
            add_public_mapping(source_window.self_tag, window.self_tag,
                               ast::RefKind::Window);
        }
        window.self_entry.tag = window.self_tag;

        std::unordered_map<std::uint32_t, std::uint32_t> entry_tag_map;
        if (source_window.self_tag != 0) {
            entry_tag_map.emplace(source_window.self_tag, window.self_tag);
        }
        const auto ensure_entry_tag =
            [&](std::uint32_t old_tag) -> std::uint32_t {
            if (old_tag == 0) {
                const std::uint32_t fresh = allocator.allocate(0x16u);
                preserve_tag(fresh);
                return fresh;
            }
            const auto existing = entry_tag_map.find(old_tag);
            if (existing != entry_tag_map.end()) return existing->second;
            const auto mapped = tag_map.find(old_tag);
            if (mapped != tag_map.end()) {
                entry_tag_map.emplace(old_tag, mapped->second);
                return mapped->second;
            }
            const std::uint32_t space =
                (old_tag >> 24) == 0x26u ? 0x26u : 0x16u;
            const std::uint32_t new_tag = allocator.allocate(space);
            preserve_tag(new_tag);
            tag_map[old_tag] = new_tag;
            entry_tag_map.emplace(old_tag, new_tag);
            add_public_mapping(old_tag, new_tag, ast::RefKind::Window);
            return new_tag;
        };
        for (const std::uint32_t control_tag : source_window.control_tags) {
            if (control_tag != 0) (void)ensure_entry_tag(control_tag);
        }
        const auto remap_entry_ref = [&entry_tag_map](std::uint32_t old_tag) {
            if (old_tag == 0) return std::uint32_t{0};
            const auto found = entry_tag_map.find(old_tag);
            return found == entry_tag_map.end() ? old_tag : found->second;
        };
        window.self_entry.parent_tag = remap_entry_ref(
            window.self_entry.parent_tag);
        for (std::uint32_t& child : window.self_entry.child_tags) {
            child = remap_entry_ref(child);
        }
        for (model::Control& control : window.controls) {
            control.tag = ensure_entry_tag(control.tag);
            control.parent_tag = remap_entry_ref(control.parent_tag);
            for (std::uint32_t& child : control.child_tags) {
                child = remap_entry_ref(child);
            }
        }
        for (model::Menu& menu : window.menus) {
            menu.tag = ensure_entry_tag(menu.tag);
        }
        // 物理顺序沿用模块窗口原始偏移顺序（控件/菜单可交错）。
        model::rebuild_control_tags(window);

        // 条目字节内的事件方法 TAG 不在此处重定位：窗口程序集方法已在
        // 窗口合并前导入，但窗口/对象/控件 TAG 要到本循环才全部分配；
        // 重定位与事件解析统一放在循环之后，使用完整的 method_tag_map。

        ast::Window ast_window;
        ast_window.asm_tag = assembly.tag;
        ast_window.self_tag = window.self_tag;
        ast_window.name = consumer.arena.strings.intern(source_window.name);
        ast_window.remark =
            consumer.arena.strings.intern(source_window.remark);
        consumer.windows.push_back(ast_window);

        ModuleWindowRecord record;
        record.old_asm_tag = source_window.asm_tag;
        record.old_object_tag = source_window.object_tag;
        record.old_self_tag = source_window.self_tag;
        record.model = std::move(window);
        result.windows.push_back(std::move(record));
        ++merged_windows;
    }

    // 条目扩展数据里的事件方法 TAG 已就地重定位为下列新 TAG；解析事件区
    // 时只接受这个集合，避免把未导入/悬空的方法 TAG 带进运行期事件表。
    // 必须在窗口方法导入之后重建，否则事件 TAG 会被判为“不在导入方法中”。
    std::unordered_set<std::uint32_t> merged_method_tags;
    merged_method_tags.reserve(methods.size() * 2 + 1);
    for (const MergedMethod& method : methods) {
        merged_method_tags.insert(method.tag);
    }

    // 条目原始字节里的方法 TAG（事件绑定）按新 TAG 原地重定位，并解析
    // 自身条目/控件/菜单的事件对。真实模块的窗口事件写在条目扩展数据里
    // （0x0A 常为空）；解析结果稍后与 0x0A 记录去重后并入 result.events。
    if (have_entry_data) {
        const auto collect_entry_events =
            [&](const model::Control& entry, std::uint32_t window_object,
                std::uint32_t target_tag) {
                bool malformed = false;
                const auto pairs = parse_entry_event_table(
                    entry, merged_method_tags, malformed);
                if (malformed) ++extension_event_malformed;
                for (const EntryEventPair& pair : pairs) {
                    PendingEntryEvent pending;
                    pending.window_tag = window_object;
                    pending.target_tag = target_tag;
                    pending.event_id = pair.event_id;
                    pending.method_tag = pair.method_tag;
                    extension_events.push_back(pending);
                }
            };
        for (std::size_t wi = window_record_begin; wi < result.windows.size();
             ++wi) {
            ModuleWindowRecord& record = result.windows[wi];
            model::WindowModel& window = record.model;
            std::size_t relocated = 0;
            relocated += relocate_method_tags(window.self_entry.unknown28,
                                              method_tag_map);
            relocated += relocate_method_tags(window.self_entry.extension_raw,
                                              method_tag_map);
            relocated += relocate_method_tags(window.self_entry.tail_raw,
                                              method_tag_map);
            relocated += relocate_method_tags(window.self_entry.header_raw,
                                              method_tag_map);
            for (model::Control& control : window.controls) {
                relocated += relocate_method_tags(control.unknown28,
                                                  method_tag_map);
                relocated += relocate_method_tags(control.extension_raw,
                                                  method_tag_map);
                relocated += relocate_method_tags(control.tail_raw,
                                                  method_tag_map);
                relocated += relocate_method_tags(control.header_raw,
                                                  method_tag_map);
            }
            for (model::Menu& menu : window.menus) {
                relocated += relocate_method_tags(menu.mid_raw,
                                                  method_tag_map);
                relocated += relocate_method_tags(menu.header_raw,
                                                  method_tag_map);
            }
            record.relocated_method_tags = relocated;
            relocated_entry_tags += relocated;
            collect_entry_events(window.self_entry, window.object_tag,
                                 window.self_tag);
            for (const model::Control& control : window.controls) {
                collect_entry_events(control, window.object_tag, control.tag);
            }
            // 菜单事件不在 unknown28/扩展数据里，而在 mid_raw 首 u32
            // （见 parse_menu_event_table 的布局说明）。事件号固定为 0。
            for (const model::Menu& menu : window.menus) {
                bool malformed = false;
                const auto events =
                    parse_menu_event_table(menu, merged_method_tags, malformed);
                if (malformed) ++menu_event_malformed;
                for (const MenuEventTag& event : events) {
                    PendingEntryEvent pending;
                    pending.window_tag = window.object_tag;
                    pending.target_tag = menu.tag;
                    pending.event_id = 0;
                    pending.method_tag = event.method_tag;
                    extension_events.push_back(pending);
                }
            }
        }
    }

    result.stats.module_windows += merged_windows;
    result.stats.merged_methods += methods.size();
    result.stats.relocated_entry_tags += relocated_entry_tags;
    if (std::getenv("ECXX_DUMP_WIN_EVENTS") != nullptr) {
        std::fprintf(stderr,
                     "win-events-summary: module#%zu merged_windows=%zu "
                     "window_methods=%zu relocated=%zu extension=%zu "
                     "malformed=%zu menu_malformed=%zu\n",
                     module_index, merged_windows, imported_window_methods,
                     relocated_entry_tags, extension_events.size(),
                     extension_event_malformed, menu_event_malformed);
    } else if (imported_window_methods != 0 && stage_trace_enabled()) {
        std::fprintf(stderr,
                     "stage-trace: module#%zu window-methods imported=%zu\n",
                     module_index, imported_window_methods);
    }
    if (skipped_ui_methods != 0) {
        // 记录（模块名/方法数）；import_modules 汇总为单条 warning。
        ModuleUiSkip record;
        record.module_index = module_index;
        record.module_name = std::string(module_name);
        record.methods = skipped_ui_methods;
        record.window_assembly = skipped_ui_window_assembly;
        record.unsafe_window_refs = skipped_ui_window_refs;
        record.unsafe_control_refs = skipped_ui_control_refs;
        record.unsafe_unresolved_consts = skipped_ui_unresolved_consts;
        record.unsafe_struct_choices = skipped_ui_struct_choices;
        result.module_ui_skips.push_back(std::move(record));
    }
    if (skipped_windows != 0) {
        result.warnings.push_back(
            "模块 #" + std::to_string(module_index) + " 有 " +
            std::to_string(skipped_windows) +
            " 个窗口记录缺少可绑定的 0x19 程序集或与消费者窗口同名，已跳过"
            "（已合并 " + std::to_string(merged_windows) + " 个）");
    }

    // ---------- 模块 0x0A 事件表 ----------
    // 事件的 window_tag / target_tag / method_tag 全部按 tag_map 重映射；
    // 记录存入 ModuleImportResult，由 t2e 写进消费者 `.e` 的 0x0A 段。
    std::size_t event_total = 0;
    std::size_t event_mapped = 0;
    std::size_t event_unresolved = 0;
    const auto remap_event_tag = [&tag_map](std::uint32_t tag,
                                            std::uint32_t& out) {
        if (tag == 0) {
            out = 0;
            return true;
        }
        const auto found = tag_map.find(tag);
        if (found == tag_map.end()) return false;
        out = found->second;
        return true;
    };
    for (const model::EventRecord& event : module_events) {
        ++event_total;
        ModuleEventRecord record;
        record.old_window_tag = event.window_tag;
        record.old_target_tag = event.target_tag;
        record.old_method_tag = event.method_tag;
        record.event_id = event.event_id;
        const bool ok = remap_event_tag(event.window_tag, record.window_tag) &&
                        remap_event_tag(event.target_tag, record.target_tag) &&
                        remap_event_tag(event.method_tag, record.method_tag);
        record.remapped = ok;
        if (ok) {
            ++event_mapped;
        } else {
            ++event_unresolved;
        }
        result.events.push_back(record);
    }
    result.stats.module_window_events += event_mapped;
    if (event_unresolved != 0) {
        result.warnings.push_back(
            "模块 #" + std::to_string(module_index) + " 的 0x0A 事件有 " +
            std::to_string(event_unresolved) + "/" +
            std::to_string(event_total) +
            " 条引用了未导入的窗口/控件/方法 TAG（其余 " +
            std::to_string(event_mapped) + " 条已重映射），无法还原的事件已跳过");
    }

    // ---------- 条目扩展数据事件（等价 0x0A 记录） ----------
    // 真实模块把窗口/控件事件直接写在 0x400 条目里（0x0A 为空）。这些
    // 记录与 0x0A 路径产出的记录格式完全相同：window_tag/target_tag 是
    // 导入后窗口/自身/控件的 TAG，method_tag 是导入后的方法 TAG。按四元组
    // 与已有 0x0A 记录去重（0x0A 路径保持不变），再追加到 result.events。
    std::size_t extension_added = 0;
    {
        std::set<std::array<std::uint32_t, 4>> seen;
        for (const ModuleEventRecord& record : result.events) {
            seen.insert({record.window_tag, record.target_tag, record.event_id,
                         record.method_tag});
        }
        for (const PendingEntryEvent& pending : extension_events) {
            const std::array<std::uint32_t, 4> key{
                pending.window_tag, pending.target_tag, pending.event_id,
                pending.method_tag};
            if (!seen.insert(key).second) continue;
            ModuleEventRecord record;
            record.window_tag = pending.window_tag;
            record.target_tag = pending.target_tag;
            record.event_id = pending.event_id;
            record.method_tag = pending.method_tag;
            record.old_window_tag = pending.window_tag;
            record.old_target_tag = pending.target_tag;
            record.old_method_tag = pending.method_tag;
            record.remapped = true;
            result.events.push_back(record);
            ++extension_added;
        }
        result.stats.module_window_events += extension_added;
    }
    if (extension_event_malformed != 0) {
        result.warnings.push_back(
            "模块 #" + std::to_string(module_index) +
            " 的窗口条目事件区有 " +
            std::to_string(extension_event_malformed) +
            " 个方法 TAG 不在本次导入的方法中，已跳过");
    }
    if (menu_event_malformed != 0) {
        result.warnings.push_back(
            "模块 #" + std::to_string(module_index) + " 的菜单条目有 " +
            std::to_string(menu_event_malformed) +
            " 个事件方法 TAG 不在本次导入的方法中，已跳过");
    }
    if (relocated_entry_tags != 0 && module_events.empty()) {
        if (extension_added != 0) {
            result.warnings.push_back(
                "模块 #" + std::to_string(module_index) +
                " 的 0x0A 事件段为空；已从窗口条目扩展数据还原 " +
                std::to_string(extension_added) +
                " 条事件绑定（等价 0x0A 记录，已重定位 " +
                std::to_string(relocated_entry_tags) + " 个方法 TAG）");
        } else {
            result.warnings.push_back(
                "模块 #" + std::to_string(module_index) +
                " 的 0x0A 事件段为空；已在窗口条目字节中重定位 " +
                std::to_string(relocated_entry_tags) +
                " 个事件方法 TAG（运行期绑定保留在条目扩展数据，"
                "无法还原独立事件表）");
        }
    }

    // 批 49：window/事件/扩展数据合并结束；之后的裁剪+声明合并归入
    // merge.consts 桶（含类型/常量/全局/DLL/私有类裁剪）。
    merge_mark(mark_windows);
    // ---------- R15-5/M0/D1：只合并/发射活方法、只克隆活声明 ----------
    // 时机：方法 TAG 全部分配（tag_map/method_tag_map 完整）、窗口条目事件
    // 已按 method_tag_map 解析（merged_method_tags）之后，声明/参数/局部
    // 克隆之前。这样既保持引用/事件可解析，又省掉死方法与死声明的成本。
    ModuleLiveDeclarations live_decls;
    bool decl_gate = false;
    // 惰性路径只用于默认填充的 IDE 0x0C 消费者：`ECXX_MODULE_FILL=0` 的旧
    // 回退档没有 UI 分类缓存与填充根，直接保持 eager 以避免交互差异。
    const bool lazy_merge_active = lazy_allowed && lazy_methods_enabled() &&
                                   declarations.ide_format &&
                                   module_fill_enabled();
    if (lazy_merge_active && !methods.empty()) {
        // 窗口事件方法（0x0A + 条目扩展数据）是运行期绑定根，必须保留。
        std::vector<std::uint32_t> event_old_tags;
        event_old_tags.reserve(module_events.size());
        for (const model::EventRecord& event : module_events) {
            event_old_tags.push_back(event.method_tag);
        }
        std::vector<std::uint32_t> event_new_tags;
        event_new_tags.reserve(result.events.size());
        for (const ModuleEventRecord& event : result.events) {
            if (event.method_tag != 0) {
                event_new_tags.push_back(event.method_tag);
            }
        }
        decl_gate = lazy_declarations_enabled();
        prune_dead_module_methods(
            module, methods, stub_assemblies, stub_assembly_by_old,
            event_old_tags, event_new_tags, ui_kind_cache, consumer_tags,
            consumer_symbol_tags, consumer_names, decl_gate,
            decl_gate ? &live_decls : nullptr, module_index,
            module_startup_tag);
    }

    merge_mark(mark_prune);
    // ---------- 类型 ----------
    std::vector<MergedType> types;
    types.reserve(module.types.size());
    for (const ast::TypeDecl& type : module.types) {
        MergedType merged;
        merged.source = &type;
        const std::string original(ast::string_at(module, type.name));
        // 消费者已声明类型：合成样本按 TAG 相等，真实 IDE 工程按名字在
        // 本模块 0x41 记录区间内匹配。复用消费者类型 TAG，模块内部类型码
        // 全部重映射到它，避免重复类型/布局错位。
        std::uint32_t declared_tag = 0;
        // R19：裸 TAG 复用只属于 IDE 0x0C 声明格式（与 0x49/0x19 同形）。
        // 非 IDE 的类型 TAG 与模块内部 TAG 是两套独立编号，数值相同不代表
        // 同一类型；否则模块类型被消费者同名数值 TAG 吞并，未匹配成员被
        // 丢弃（coll_type_con：exe rc=3）。非 IDE 一律克隆新 TAG，由模块
        // 内 tag_map 重映射模块体引用。
        // W15 同口径：同 TAG 数值在 IDE 消费者与模块内部声明间并不保证
        // 是同一符号（合成/混合工程的 TAG 空间可能重叠）。裸 TAG 复用必须
        // 同时命中消费者**同名**声明；不同名的同 TAG 声明按名匹配或克隆
        // 新 TAG，避免模块私有类型被消费者无关类型吞并。
        if (declarations.ide_format) {
            const auto same_tag = declarations.types.find(type.tag);
            if (same_tag != declarations.types.end() &&
                !original.empty() && same_tag->second == original) {
                declared_tag = type.tag;
            }
        }
        if (declared_tag == 0 && declarations.ide_format &&
            !original.empty()) {
            bool ambiguous = false;
            declared_tag = match_declared_tag(
                declarations.types_by_name, decl_ranges.types, claimed.types,
                original, &ambiguous);
            if (ambiguous) {
                merged.reuse_consumer = false;
                merged.tag = allocator.allocate(0x41u);
                merged.is_public = false;
                merged.name = hidden_name(module_index, "t", type.tag);
                type_map[type.tag] = merged.tag;
                tag_map[type.tag] = merged.tag;
                preserve_tag(merged.tag);
                types.push_back(std::move(merged));
                ++ambiguous_assemblies;
                if (ambiguous_assembly_names.size() < 256) {
                    ambiguous_assembly_names +=
                        (ambiguous_assembly_names.empty() ? "" : "、") +
                        original;
                }
                continue;
            }
        }
        // 内联子模块类型声明：本模块 0x0C 记录区间外的同名类型，按唯一
        // 类型名跨模块复用消费者已声明的类型（布局/成员由子模块自己的
        // 0x0C 记录负责）。否则会为同一结构生成第二份布局，模块体里
        // “结构赋值”两端类型码不同而报 struct assignment type mismatch。
        bool cross_module_reuse = false;
        if (declared_tag == 0 && declarations.ide_format && !original.empty() &&
            !submodule_tag_ranges.empty() &&
            in_tag_ranges(submodule_tag_ranges, type.tag)) {
            const auto by_name = declarations.types_by_name.find(original);
            if (by_name != declarations.types_by_name.end()) {
                std::uint32_t cross_tag = 0;
                std::size_t cross_count = 0;
                for (const std::uint32_t tag : by_name->second) {
                    if (declarations.types.find(tag) == declarations.types.end()) {
                        continue;
                    }
                    if (claimed.types.find(tag) != claimed.types.end()) continue;
                    cross_tag = tag;
                    ++cross_count;
                }
                if (cross_count == 1 && cross_tag != 0) {
                    declared_tag = cross_tag;
                    cross_module_reuse = true;
                }
            }
        }
        // B126/B：IDE `.e` 里消费者同名类型就是模块**公开**类型的声明。
        // 真实 IDE 工程把消费者类型声明分配在消费者空间（如 0x4102xxxx），
        // 而模块 0x0C 记录区间指向别处（如 0x413D0000），区间匹配落空；
        // ECL 的名称连接按名把这个唯一同名消费者声明当作模块公开类型的
        // 声明。这里补“唯一同名消费者声明”回退，并严格门控：
        //   - 模块类型必须**公开**（私有类型仍克隆新隐藏名，按模块内部类型
        //     参与检查，reproB 私有形态保持 10044）；
        //   - 消费者同名声明必须**恰好一条**（t2e 写出桩+本地两份时不得
        //     收口合并，保持 ECL 的 10129 重复声明口径，reproB 公开形态）；
        //   - 该声明未被其它模块占用、且确为命名类型。
        // 文本工程（`!ide_format`）没有 0x0C 声明桩，模块公开类型若再克隆
        // 一份就会与消费者同名本地类型形成“两条声明”（127×10129 + 10044）。
        // 同名唯一本地声明同样按 ECL 名称连接复用（b104 §4 本地优先），
        // 因此本回退不限于 IDE 格式；真正两条同名声明的负例仍由下面的
        // size==1 门控排除，保持 10129。
        if (declared_tag == 0 && model::type_is_public(type.flag) &&
            !original.empty()) {
            const auto by_name = declarations.types_by_name.find(original);
            if (by_name != declarations.types_by_name.end() &&
                by_name->second.size() == 1) {
                const std::uint32_t candidate = by_name->second.front();
                if (candidate != 0 &&
                    declarations.types.find(candidate) !=
                        declarations.types.end() &&
                    claimed.types.find(candidate) == claimed.types.end()) {
                    declared_tag = candidate;
                }
            }
        }
        // R20/A5：非 IDE 消费者已写好本模块类型的声明桩（0x0C 区间/隐藏名），
        // 复用它而不是再克隆一份同名类型（DECL_DUPLICATE）。严格门控
        // `!ide_format`：IDE 消费者与接单工程维持原判重口径。
        if (declared_tag == 0 && !declarations.ide_format) {
            const std::string clone_name =
                model::type_is_public(type.flag) && !original.empty()
                    ? original
                    : hidden_name(module_index, "t", type.tag);
            bool ambiguous = false;
            declared_tag = match_module_decl_stub(
                declarations.types_by_name, declarations.hidden_stubs,
                decl_ranges.types, claimed.types, clone_name,
                std::string("t_") + hex8(type.tag), nullptr, 0, &ambiguous);
            if (ambiguous) declared_tag = 0;
        }
        if (declared_tag != 0) {
            merged.reuse_consumer = true;
            merged.tag = declared_tag;
            merged.name = original;
            merged.is_public = true;
            type_map[type.tag] = declared_tag;
            tag_map[type.tag] = declared_tag;
            // 同复用类：消费者侧 VarDecl.type / Expr.u32a 可能仍按模块内部
            // 类型 TAG 书写，导出映射供 remap_consumer_type_codes 使用。
            // B126/B：模块内部旧类型 TAG 可能与消费者**另一个**类型的 TAG
            // 数值相同（真实 IDE 工程：模块类型 0x4102005D 与消费者无关
            // 类型 0x4102005D 撞号）。此时导出 consumer-facing Type 映射
            // 会把消费者自己的类型码改指到错误类型（成员找不到）。只在该
            // 旧 TAG 不是“消费者已声明的异名类型”时才导出。
            const auto self_decl = declarations.types.find(type.tag);
            const bool tag_collides_with_consumer_type =
                self_decl != declarations.types.end() &&
                self_decl->second != original;
            if (type.tag != declared_tag &&
                !tag_collides_with_consumer_type) {
                add_public_mapping(type.tag, declared_tag,
                                   ast::RefKind::Type);
                // B124：模块内部旧类型 TAG → 消费者声明 TAG 也是检查期的
                // 类型别名（返回/赋值/实参 10044 比较沿别名归一）。与
                // parse_e 的 0x500 符号名别名同方向：旧/克隆 → 声明。
                consumer.type_code_aliases.emplace_back(type.tag,
                                                        declared_tag);
            }
            // 跨模块复用只是类型码别名，不能占用消费者声明：真正的所属
            // 模块稍后导入时仍需按本模块记录区间命中并填充同一类型。
            if (!cross_module_reuse) claimed.types.insert(declared_tag);
            // 类型成员按名映射到消费者类型成员 TAG。
            const auto members = declarations.type_member_tags.find(declared_tag);
            if (members != declarations.type_member_tags.end()) {
                for (std::uint32_t i = 0; i < type.members.count; ++i) {
                    const std::size_t index = type.members.begin + i;
                    if (index >= module.vars.size()) break;
                    const ast::VarDecl& member = module.vars[index];
                    const std::string member_name(
                        ast::string_at(module, member.name));
                    if (member_name.empty()) continue;
                    const auto found = members->second.find(member_name);
                    if (found == members->second.end()) {
                        // R19：类型复用分支不克隆未匹配成员（与类成员
                        // 不同，见 6618 的 cloned_reused_class_members），
                        // 单独计数，告警必须与实际行为一致。
                        ++unmatched_type_members;
                        continue;
                    }
                    const std::uint32_t mapped = found->second;
                    var_tag_map[member.tag] = mapped;
                    tag_map[member.tag] = mapped;
                    // 消费者 .e 里的 Member 引用按模块旧成员 TAG 书写，
                    // 导出 old→消费者成员映射（remap_module_refs 使用）。
                    add_public_mapping(member.tag, mapped,
                                       ast::RefKind::Member);
                }
            }
            types.push_back(std::move(merged));
            continue;
        }
        // D1：未被活代码/消费者引用的模块私有类型不再克隆（成员 TAG 与
        // 布局随之一并省掉）。消费者已声明的类型走上面的复用分支。
        if (decl_gate &&
            live_decls.types.find(type.tag) == live_decls.types.end() &&
            consumer_symbol_tags.find(type.tag) ==
                consumer_symbol_tags.end()) {
            continue;
        }
        merged.tag = allocator.allocate(0x41u);
        merged.is_public =
            model::type_is_public(type.flag) && !declarations.ide_format;
        const bool visible = merged.is_public && !original.empty();
        if (visible) {
            merged.name = original;
            ++result.stats.public_types;
        } else {
            merged.name = hidden_name(module_index, "t", type.tag);
            add_hidden(original);
        }
        type_map[type.tag] = merged.tag;
        tag_map[type.tag] = merged.tag;
        preserve_tag(merged.tag);
        if (visible) {
            add_public_mapping(type.tag, merged.tag, ast::RefKind::Type);
        }
        types.push_back(std::move(merged));
    }

    // ---------- B126/B：复用消费者类型声明的成员布局补齐 ----------
    // 真实 IDE `.e` 里模块公开类型的消费者声明桩只保留成员名/基本类型，
    // 常丢失数组维数（模块 `.ec` 是 `文本型, "1"` 数组，桩里却是标量
    // `文本型`）。ECL 消费方按模块 `.ec` 的真实类型定义编译，不使用桩的
    // 不完整布局；ecxx 复用桩 TAG 时必须把模块成员的类型/flags/dims 回填
    // 到桩成员，否则 `清除数组(x.value_list)`/`加入成员(x.value_list,…)`
    // 会按标量报 10050，标量实参传给数组形参报 10044。
    // 只对消费者声明桩（flags bit1=0x2；实测真实 IDE 的 127 个模块类型
    // 全是 3）生效，普通本地同名类型保持“本地优先”（b104 §4），不覆盖。
    for (const MergedType& type : types) {
        if (!type.reuse_consumer) continue;
        ast::TypeDecl* consumer_type = nullptr;
        for (ast::TypeDecl& candidate : consumer.types) {
            if (candidate.tag == type.tag) {
                consumer_type = &candidate;
                break;
            }
        }
        if (consumer_type == nullptr || (consumer_type->flag & 0x2u) == 0) {
            continue;
        }
        std::unordered_map<std::string, std::uint32_t> member_index;
        member_index.reserve(consumer_type->members.count);
        for (std::uint32_t i = 0; i < consumer_type->members.count; ++i) {
            const std::size_t index = consumer_type->members.begin + i;
            if (index >= consumer.vars.size()) break;
            const std::string name(
                ast::string_at(consumer, consumer.vars[index].name));
            if (!name.empty()) {
                member_index.emplace(name, static_cast<std::uint32_t>(index));
            }
        }
        for (std::uint32_t i = 0; i < type.source->members.count; ++i) {
            const std::size_t index = type.source->members.begin + i;
            if (index >= module.vars.size()) break;
            const ast::VarDecl& module_member = module.vars[index];
            const std::string name(
                ast::string_at(module, module_member.name));
            const auto found = member_index.find(name);
            if (found == member_index.end()) continue;
            ast::VarDecl& member = consumer.vars[found->second];
            member.type = module_member.type;
            remap_type_code(member.type, type_map);
            member.dims = module_member.dims;
            member.flags = module_member.flags;
            if (module_member.dim_lens.count != 0) {
                const std::uint32_t begin = static_cast<std::uint32_t>(
                    consumer.arena.dim_lens.size());
                for (std::uint32_t d = 0; d < module_member.dim_lens.count;
                     ++d) {
                    const std::size_t di = module_member.dim_lens.begin + d;
                    if (di < module.arena.dim_lens.size()) {
                        consumer.arena.dim_lens.push_back(
                            module.arena.dim_lens[di]);
                    }
                }
                member.dim_lens = {
                    begin,
                    static_cast<std::uint32_t>(
                        consumer.arena.dim_lens.size()) -
                        begin};
            } else {
                member.dim_lens = {0, 0};
            }
        }
    }

    // ---------- 常量 ----------
    std::vector<MergedConst> consts;
    consts.reserve(module.consts.size());
    for (const ast::ConstDecl& constant : module.consts) {
        MergedConst merged;
        merged.source = &constant;
        const std::string original(ast::string_at(module, constant.name));
        std::uint32_t declared_tag = 0;
        // R19：同类型分支，裸 TAG 复用仅限 IDE 0x0C 声明格式。
        // W15 同口径：必须同时命中消费者同名常量声明。
        if (declarations.ide_format) {
            const auto same_tag = declarations.consts.find(constant.tag);
            if (same_tag != declarations.consts.end() &&
                !original.empty() && same_tag->second == original) {
                declared_tag = constant.tag;
            }
        }
        if (declared_tag == 0 && declarations.ide_format &&
            !original.empty()) {
            bool ambiguous = false;
            declared_tag = match_declared_tag(
                declarations.consts_by_name, decl_ranges.consts, claimed.consts,
                original, &ambiguous);
            if (ambiguous) declared_tag = 0;
        }
        // R20/A5：非 IDE 消费者的本模块常量声明桩复用（同类型分支）。
        if (declared_tag == 0 && !declarations.ide_format) {
            const std::string clone_name =
                !original.empty()
                    ? original
                    : hidden_name(module_index, "c", constant.tag);
            bool ambiguous = false;
            declared_tag = match_module_decl_stub(
                declarations.consts_by_name, declarations.hidden_stubs,
                decl_ranges.consts, claimed.consts, clone_name,
                std::string("c_") + hex8(constant.tag),
                &declarations.const_flags, 4u, &ambiguous);
            if (ambiguous) declared_tag = 0;
        }
        // `继续公开`（0x0C flags bit0）：被引入模块的公开常量按源 `.ec`
        // 的公开 flags（2/18）再导出。ECL 实测：本工程 `.e` 里仍是
        // flags=4 的导入常量，只有模块 `.ec` 才把它们写成 2/18。
        const bool reexport =
            continue_public && !original.empty() &&
            model::constant_is_public(constant.flags);
        if (declared_tag != 0) {
            merged.reuse_consumer = true;
            merged.tag = declared_tag;
            merged.name = original;
            merged.is_public = true;
            merged.reexport = reexport;
            merged.source_flags = constant.flags;
            tag_map[constant.tag] = declared_tag;
            claimed.consts.insert(declared_tag);
            consts.push_back(std::move(merged));
            continue;
        }
        // D1：未被活代码/消费者引用（含 0x500 同名回绑）的模块常量不再
        // 克隆。`继续公开` 常量是导出符号，必须保留。
        if (decl_gate) {
            bool live =
                live_decls.consts.find(constant.tag) !=
                    live_decls.consts.end() ||
                consumer_symbol_tags.find(constant.tag) !=
                    consumer_symbol_tags.end() ||
                reexport;
            if (!live && !original.empty()) {
                live = live_decls.names.find(original) !=
                           live_decls.names.end() ||
                       consumer_names.find(original) != consumer_names.end();
            }
            if (!live) continue;
        }
        const std::uint32_t space =
            (constant.tag >> 24) == 0x28u ? 0x28u : 0x18u;
        merged.tag = allocator.allocate(space);
        // C41-2：模块常量公开面按源 `.ec` flags 判定（ECL 实测：私有常量
        // 不进入模块公开接口；消费者按名引用报 BIND_NOT_FOUND）。IDE 消费者
        // 仍沿用上面的声明桩匹配结果，不走此分支。
        merged.is_public = model::constant_is_public(constant.flags) &&
                           !original.empty() && !declarations.ide_format;
        merged.reexport = reexport;
        merged.source_flags = constant.flags;
        if (merged.is_public) {
            merged.name = original;
            ++result.stats.public_constants;
        } else {
            merged.name = hidden_name(module_index, "c", constant.tag);
            add_hidden(original);
        }
        tag_map[constant.tag] = merged.tag;
        preserve_tag(merged.tag);
        if (merged.is_public) {
            add_public_mapping(constant.tag, merged.tag,
                               ast::RefKind::Constant);
        }
        consts.push_back(std::move(merged));
    }

    // ---------- 全局 ----------
    std::vector<MergedGlobal> globals;
    // 批 3e 收尾：模块体中悬空 0x25 引用对应的合成隐藏全局存储。必须与
    // globals 同寿命（MergedGlobal.source 指向这里），且在 clone 前不失效。
    std::vector<ast::VarDecl> synthetic_global_storage;
    globals.reserve(module.globals.count);
    for (std::uint32_t i = 0; i < module.globals.count; ++i) {
        const ast::VarDecl& var = module.vars[module.globals.begin + i];
        MergedGlobal merged;
        merged.source = &var;
        const std::string original(ast::string_at(module, var.name));
        std::uint32_t declared_tag = 0;
        // R19：同类型分支，裸 TAG 复用仅限 IDE 0x0C 声明格式，且必须
        // 同时命中消费者同名声明。模块私有全局与消费者自有全局处在同一
        // 0x05 TAG 数值空间：真实 13 模块工程中模块 12 私有类全局
        // 0x05010011 与消费者 `窗口` 全局同 TAG，只按 TAG 复用会把模块
        // 方法体改指消费者的零初始化组件槽（类变量被当组件），模块启动期
        // 间接访问空槽 → 0xC0000005。`declarations.globals` 只收录有名
        // 消费者全局，故名字一致即为该模块公开全局的声明桩。
        if (declarations.ide_format) {
            const auto same_tag = declarations.globals.find(var.tag);
            if (same_tag != declarations.globals.end() &&
                !original.empty() && same_tag->second == original) {
                declared_tag = var.tag;
            }
        }
        if (declared_tag == 0 && declarations.ide_format &&
            !original.empty()) {
            bool ambiguous = false;
            declared_tag = match_declared_tag(
                declarations.globals_by_name, decl_ranges.globals,
                claimed.globals, original, &ambiguous);
            if (ambiguous) declared_tag = 0;
        }
        // R20/A5：非 IDE 消费者的本模块全局声明桩复用（同类型分支）。
        if (declared_tag == 0 && !declarations.ide_format) {
            const std::string clone_name =
                !original.empty()
                    ? original
                    : hidden_name(module_index, "g", var.tag);
            bool ambiguous = false;
            declared_tag = match_module_decl_stub(
                declarations.globals_by_name, declarations.hidden_stubs,
                decl_ranges.globals, claimed.globals, clone_name,
                std::string("g_") + hex8(var.tag),
                &declarations.global_flags, 0x200u, &ambiguous);
            if (ambiguous) declared_tag = 0;
        }
        if (declared_tag != 0) {
            merged.reuse_consumer = true;
            merged.tag = declared_tag;
            merged.name = original;
            merged.is_public = true;
            var_tag_map[var.tag] = declared_tag;
            tag_map[var.tag] = declared_tag;
            claimed.globals.insert(declared_tag);
            // B104/T6：复用消费者声明桩（`.e` 中 flags&0x200 的模块全局
            // 声明）同样属于模块侧全局，记录用于合成启动生命周期根裁剪。
            result.imported_global_tags.push_back(declared_tag);
            globals.push_back(std::move(merged));
            continue;
        }
        // D1：未被活代码/消费者引用的模块全局不再克隆（数据区由 LinkPlan
        // 可达分析决定，死全局本来也会被裁剪）。
        if (decl_gate) {
            bool live = live_decls.vars.find(var.tag) !=
                            live_decls.vars.end() ||
                        consumer_symbol_tags.find(var.tag) !=
                            consumer_symbol_tags.end();
            if (!live && !original.empty()) {
                live = live_decls.names.find(original) !=
                           live_decls.names.end() ||
                       consumer_names.find(original) != consumer_names.end();
            }
            if (!live) continue;
        }
        merged.tag = allocator.allocate(0x05u);
        merged.is_public =
            !original.empty() && !declarations.ide_format;
        if (merged.is_public) {
            merged.name = original;
            ++result.stats.public_globals;
        } else {
            merged.name = hidden_name(module_index, "g", var.tag);
            add_hidden(original);
        }
        var_tag_map[var.tag] = merged.tag;
        tag_map[var.tag] = merged.tag;
        preserve_tag(merged.tag);
        if (merged.is_public) {
            add_public_mapping(var.tag, merged.tag, ast::RefKind::Variable);
        }
        // B104/T6：记录克隆进消费者空间的模块全局 TAG（合成启动裁剪用）。
        result.imported_global_tags.push_back(merged.tag);
        if (std::getenv("ECXX_DEBUG_MODULE_TYPES") != nullptr) {
            std::fprintf(stderr,
                         "debug-global: module=%zu old=0x%08X new=0x%08X "
                         "type=0x%08X dims=%u name=\"%s\"\n",
                         module_index, var.tag, merged.tag, var.type, var.dims,
                         original.c_str());
        }
        globals.push_back(std::move(merged));
    }

    // 批 3e 收尾：模块 .ec 自身可能引用未声明的 0x25 局部 TAG（ECL 默认
    // 不编译声明式/EPK 模块的残缺实现体）。静态合并按“模块级静态占位”
    // 处理：分配隐藏 Int 全局，零初始化，并把方法体引用重映射过去。
    merge_mark(mark_undeclared);
    {
        std::unordered_set<std::uint32_t> known_vars;
        known_vars.reserve(module.vars.size() * 2 + 1);
        for (const ast::VarDecl& var : module.vars) {
            known_vars.insert(var.tag);
        }
        std::unordered_map<std::uint32_t, UndeclaredLocalUsage> usage;
        // 只扫活方法体：死方法体在 M1 下不克隆，其未声明局部不再需要
        // 合成隐藏全局（保留原 TAG 的归属节点不可达）。
        if (lazy_merge_active) {
            std::vector<const ast::Method*> live_methods;
            live_methods.reserve(methods.size());
            for (const MergedMethod& method : methods) {
                if (method.source != nullptr) {
                    live_methods.push_back(method.source);
                }
            }
            collect_undeclared_local_usage(module, known_vars, live_methods,
                                           usage);
        } else {
            collect_undeclared_local_usage(module, known_vars, usage);
        }
        std::set<std::uint32_t> undeclared;
        for (const auto& entry : usage) undeclared.insert(entry.first);
        if (!undeclared.empty()) {
            synthetic_global_storage.reserve(undeclared.size());
            for (const std::uint32_t old_tag : undeclared) {
                ast::VarDecl placeholder;
                placeholder.tag = old_tag;
                placeholder.type = 0x80000301u;  // 整数型，零初始化
                placeholder.flags = 0;
                const auto found = usage.find(old_tag);
                if (found != usage.end()) {
                    const UndeclaredLocalUsage& u = found->second;
                    const bool array_only = u.used_as_array && !u.has_member_base;
                    const bool struct_ok =
                        !u.used_as_array && u.has_member_base &&
                        !u.member_owner_conflict && u.member_owner != 0 &&
                        module_type_has_members(module, u.member_owner,
                                                u.member_tags);
                    if (array_only) {
                        // 动态数组占位：data_layout 按 dims==0/flags&8 分配
                        // 空块，取数组成员数对空块返回 0。
                        placeholder.flags |= 8u;
                    } else if (struct_ok) {
                        placeholder.type = u.member_owner;
                    }
                    if (std::getenv("ECXX_DEBUG_MODULE_TYPES") != nullptr) {
                        std::fprintf(
                            stderr,
                            "debug-undeclared: module=%zu old=0x%08X "
                            "array=%d member_base=%d owner=0x%08X "
                            "struct=%d\n",
                            module_index, old_tag, array_only ? 1 : 0,
                            u.has_member_base ? 1 : 0, u.member_owner,
                            struct_ok ? 1 : 0);
                    }
                }
                synthetic_global_storage.push_back(placeholder);
                const std::uint32_t new_tag = allocator.allocate(0x05u);
                var_tag_map[old_tag] = new_tag;
                tag_map[old_tag] = new_tag;
                preserve_tag(new_tag);
                // B104/T6：未声明局部合成的模块级占位同样是模块侧全局。
                result.imported_global_tags.push_back(new_tag);
                MergedGlobal merged;
                merged.source = &synthetic_global_storage.back();
                merged.tag = new_tag;
                merged.name = hidden_name(module_index, "u", old_tag);
                merged.is_public = false;
                globals.push_back(std::move(merged));
            }
        }
    }

    // ---------- DLL ----------
    // R22-R3/C22-5：模块 DLL 声明被消费者声明桩复用时，复用分支不克隆
    // 签名变量，消费者形参/返回类型码可能仍指向旧版本模块的 0x41 私有
    // 类型（悬空 TAG）。这里在 type_map 完整后：
    //   1) 按需补克隆悬空签名类型（含成员递归），保证 TypeDecl 存在；
    //   2) 仅当消费者当前类型不可解析时写回映射后的模块类型，保留
    //      0x20000000 数组位；消费者已有显式类型一律不覆盖。
    const bool debug_module_types =
        std::getenv("ECXX_DEBUG_MODULE_TYPES") != nullptr;
    std::unordered_map<std::uint32_t, const ast::TypeDecl*> module_type_index;
    std::unordered_set<std::uint32_t> ensuring_types;
    std::function<void(std::uint32_t)> ensure_module_type;
    ensure_module_type = [&](std::uint32_t raw_code) {
        const std::uint32_t bare = raw_code & ~kTypeArrayFlag;
        if (bare == 0 || (bare >> 24) != 0x41u) return;
        if (type_map.find(bare) != type_map.end()) return;
        if (module_type_index.empty()) {
            module_type_index.reserve(module.types.size() * 2 + 1);
            for (const ast::TypeDecl& type : module.types) {
                if (type.tag != 0) module_type_index.emplace(type.tag, &type);
            }
        }
        const auto found = module_type_index.find(bare);
        if (found == module_type_index.end()) return;
        // 成员递归里的自引用/环：本 TAG 已在补克隆中。
        if (!ensuring_types.insert(bare).second) return;
        const ast::TypeDecl& source = *found->second;
        MergedType merged;
        merged.source = &source;
        merged.tag = allocator.allocate(0x41u);
        merged.is_public =
            model::type_is_public(source.flag) && !declarations.ide_format;
        const std::string original(ast::string_at(module, source.name));
        const bool visible = merged.is_public && !original.empty();
        if (visible) {
            merged.name = original;
            ++result.stats.public_types;
        } else {
            merged.name = hidden_name(module_index, "t", bare);
            add_hidden(original);
        }
        type_map[bare] = merged.tag;
        tag_map[bare] = merged.tag;
        preserve_tag(merged.tag);
        if (visible) {
            add_public_mapping(bare, merged.tag, ast::RefKind::Type);
        }
        // B124：悬空旧类型 TAG 补克隆后，旧 TAG 与克隆 TAG 表示同一数据
        // 类型；检查期比较需沿别名归一（签名类型码仍可能用旧值）。
        consumer.type_code_aliases.emplace_back(bare, merged.tag);
        types.push_back(std::move(merged));
        for (std::uint32_t i = 0; i < source.members.count; ++i) {
            const std::size_t index = source.members.begin + i;
            if (index < module.vars.size()) {
                ensure_module_type(module.vars[index].type);
            }
        }
        ensuring_types.erase(bare);
    };
    std::unordered_set<std::uint32_t> consumer_type_tags;
    bool consumer_type_tags_ready = false;
    const auto find_consumer_dll_index = [&consumer](std::uint32_t tag) {
        for (std::size_t i = 0; i < consumer.dlls.size(); ++i) {
            if (consumer.dlls[i].tag == tag) return i;
        }
        return static_cast<std::size_t>(-1);
    };
    std::vector<MergedDll> dlls;
    dlls.reserve(module.dlls.size());
    for (const ast::DllDecl& dll : module.dlls) {
        MergedDll merged;
        merged.source = &dll;
        const std::string original(ast::string_at(module, dll.name));
        std::uint32_t declared_tag = 0;
        // R19：同类型分支，裸 TAG 复用仅限 IDE 0x0C 声明格式。
        // W15 同口径：必须同时命中消费者同名 DLL 命令声明。
        if (declarations.ide_format) {
            const auto same_tag = declarations.dlls.find(dll.tag);
            if (same_tag != declarations.dlls.end() &&
                !original.empty() && same_tag->second == original) {
                declared_tag = dll.tag;
            }
        }
        if (declared_tag == 0 && declarations.ide_format &&
            !original.empty()) {
            bool ambiguous = false;
            declared_tag = match_declared_tag(
                declarations.dlls_by_name, decl_ranges.dlls, claimed.dlls,
                original, &ambiguous);
            if (ambiguous) declared_tag = 0;
        }
        // R20/A5：非 IDE 消费者的本模块 DLL 声明桩复用（同类型分支）。
        if (declared_tag == 0 && !declarations.ide_format) {
            const std::string clone_name =
                model::dll_is_public(dll.flag) && !original.empty()
                    ? original
                    : hidden_name(module_index, "d", dll.tag);
            bool ambiguous = false;
            declared_tag = match_module_decl_stub(
                declarations.dlls_by_name, declarations.hidden_stubs,
                decl_ranges.dlls, claimed.dlls, clone_name,
                std::string("d_") + hex8(dll.tag),
                &declarations.dll_flags, 4u, &ambiguous);
            if (ambiguous) declared_tag = 0;
        }
        if (declared_tag != 0) {
            merged.reuse_consumer = true;
            merged.tag = declared_tag;
            merged.name = original;
            merged.is_public = true;
            tag_map[dll.tag] = declared_tag;
            claimed.dlls.insert(declared_tag);
            merged.consumer_index = find_consumer_dll_index(declared_tag);
            if (merged.consumer_index < consumer.dlls.size()) {
                ast::DllDecl& consumer_dll =
                    consumer.dlls[merged.consumer_index];
                if (!consumer_type_tags_ready) {
                    consumer_type_tags_ready = true;
                    consumer_type_tags.reserve(consumer.types.size() * 2 + 1);
                    for (const ast::TypeDecl& type : consumer.types) {
                        consumer_type_tags.insert(type.tag);
                    }
                }
                const auto consumer_type_dangling =
                    [&declarations, &consumer_type_tags](std::uint32_t code) {
                        const std::uint32_t bare = code & ~kTypeArrayFlag;
                        if (bare == 0 || (bare >> 24) != 0x41u) return false;
                        if (declarations.types.find(bare) !=
                            declarations.types.end()) {
                            return false;
                        }
                        return consumer_type_tags.find(bare) ==
                               consumer_type_tags.end();
                    };
                const auto remap_signature =
                    [&](std::uint32_t module_code,
                        std::uint32_t& consumer_code, const char* what,
                        std::uint32_t slot) {
                        const std::uint32_t bare =
                            module_code & ~kTypeArrayFlag;
                        if (bare == 0 || (bare >> 24) != 0x41u) return;
                        ensure_module_type(module_code);
                        const auto mapped = type_map.find(bare);
                        if (mapped == type_map.end()) return;
                        if (!consumer_type_dangling(consumer_code)) return;
                        const std::uint32_t next =
                            (module_code & kTypeArrayFlag) |
                            (mapped->second & ~kTypeArrayFlag);
                        if (consumer_code == next) return;
                        if (debug_module_types) {
                            std::fprintf(
                                stderr,
                                "debug-dll-type: module=%zu dll=0x%08X "
                                "consumer=0x%08X %s[%u] old=0x%08X "
                                "new=0x%08X\n",
                                module_index, dll.tag, declared_tag, what,
                                slot, consumer_code, next);
                        }
                        consumer_code = next;
                    };
                remap_signature(dll.ret_type, consumer_dll.ret_type, "ret", 0);
                const std::uint32_t param_count =
                    dll.params.count < consumer_dll.params.count
                        ? dll.params.count
                        : consumer_dll.params.count;
                for (std::uint32_t p = 0; p < param_count; ++p) {
                    const std::size_t module_var = dll.params.begin + p;
                    const std::size_t consumer_var =
                        consumer_dll.params.begin + p;
                    if (module_var >= module.vars.size() ||
                        consumer_var >= consumer.vars.size()) {
                        break;
                    }
                    remap_signature(module.vars[module_var].type,
                                    consumer.vars[consumer_var].type,
                                    "param", p);
                }
            }
            dlls.push_back(std::move(merged));
            continue;
        }
        // D1：未被活代码/消费者引用的模块私有 DLL 声明不再克隆（其参数
        // 变量 TAG 与签名类型一并省掉）。
        if (decl_gate &&
            live_decls.dlls.find(dll.tag) == live_decls.dlls.end() &&
            consumer_symbol_tags.find(dll.tag) ==
                consumer_symbol_tags.end()) {
            continue;
        }
        merged.tag = allocator.allocate(0x0Au);
        merged.is_public =
            model::dll_is_public(dll.flag) && !declarations.ide_format;
        const bool visible = merged.is_public && !original.empty();
        if (visible) {
            merged.name = original;
            ++result.stats.public_dlls;
        } else {
            merged.name = hidden_name(module_index, "d", dll.tag);
            add_hidden(original);
        }
        tag_map[dll.tag] = merged.tag;
        preserve_tag(merged.tag);
        if (visible) {
            add_public_mapping(dll.tag, merged.tag, ast::RefKind::Dll);
        }
        dlls.push_back(std::move(merged));
    }

    merge_mark(mark_decls);
    // ---------- 参数/局部/成员/全局变量 TAG ----------
    const auto preserve_var = [&allocator, &result,
                               &var_tag_map](const ast::VarDecl& var,
                                             std::uint32_t space) {
        const auto found = var_tag_map.find(var.tag);
        if (found != var_tag_map.end()) return;
        const std::uint32_t tag = allocator.allocate(space);
        var_tag_map[var.tag] = tag;
        result.preserved_tags.push_back(tag);
    };
    for (MergedMethod& method : methods) {
        const ast::Method& source = *method.source;
        for (std::uint32_t i = 0; i < source.params.count; ++i) {
            preserve_var(module.vars[source.params.begin + i], 0x25u);
        }
        for (std::uint32_t i = 0; i < source.locals.count; ++i) {
            preserve_var(module.vars[source.locals.begin + i], 0x25u);
        }
    }
    for (MergedType& type : types) {
        if (debug_module_types) {
            std::fprintf(stderr,
                         "debug-type: module=%zu old=0x%08X new=0x%08X "
                         "reuse=%d name=\"%s\" members=%u\n",
                         module_index, type.source->tag, type.tag,
                         type.reuse_consumer ? 1 : 0,
                         std::string(ast::string_at(module,
                                                    type.source->name))
                             .c_str(),
                         type.source->members.count);
        }
        if (type.reuse_consumer) continue;
        for (std::uint32_t i = 0; i < type.source->members.count; ++i) {
            const ast::VarDecl& member =
                module.vars[type.source->members.begin + i];
            preserve_var(member, 0x35u);
            if (debug_module_types) {
                const auto mapped = var_tag_map.find(member.tag);
                std::fprintf(
                    stderr, "  member old=0x%08X -> new=0x%08X name=\"%s\"\n",
                    member.tag,
                    mapped == var_tag_map.end() ? 0u : mapped->second,
                    std::string(ast::string_at(module, member.name)).c_str());
            }
        }
    }
    for (MergedDll& dll : dlls) {
        if (dll.reuse_consumer) continue;
        for (std::uint32_t i = 0; i < dll.source->params.count; ++i) {
            preserve_var(module.vars[dll.source->params.begin + i], 0x25u);
        }
    }
    // 模块平坦程序集（0x09）的程序集变量：所有模块平坦方法会合并进同一个
    // 新平坦程序集，其成员必须一起克隆并重映射（否则方法体里的程序集变量
    // 引用保持模块旧 TAG，codegen 报 unknown variable tag）。
    for (const ast::Assembly& assembly : module.assemblies) {
        if ((assembly.tag >> 24) != 0x09u) continue;
        for (std::uint32_t i = 0; i < assembly.members.count; ++i) {
            preserve_var(module.vars[assembly.members.begin + i], 0x15u);
        }
    }
    // 模块窗口程序集（0x19）的程序集变量：ECL 把模块窗口连同 evar 槽一起
    // 内联（remaining-codegen-abi.md §2.3）；安全 UI 方法体里的 0x15 引用
    // 必须在这里先分配消费者 TAG，clone_arena 才能重映射。窗口程序集本身
    // 在成员发射阶段挂到消费者 program.assemblies 上。
    for (MergedAssembly& assembly : stub_assemblies) {
        if ((assembly.source->tag >> 24) != 0x19u) continue;
        if (assembly.reuse_consumer || assembly.skip) continue;
        for (std::uint32_t i = 0; i < assembly.source->members.count; ++i) {
            const ast::VarDecl& member =
                module.vars[assembly.source->members.begin + i];
            if (var_tag_map.find(member.tag) != var_tag_map.end()) continue;
            const std::uint32_t tag = allocator.allocate(0x15u);
            var_tag_map[member.tag] = tag;
            tag_map[member.tag] = tag;
            result.preserved_tags.push_back(tag);
        }
    }
    // 类成员仍需保留，以便 data_layout 能按对象块布局接收者（成员类型
    // 同步重映射）；公开类/类型的成员额外登记对外映射，让消费者 .e 的
    // Member 引用（lib=0，空间 0x15/0x35）也能重映射到合并后的成员 TAG。
    for (MergedAssembly& assembly : stub_assemblies) {
        if ((assembly.source->tag >> 24) != 0x49u) continue;
        if (assembly.reuse_consumer || assembly.skip) continue;
        const bool named = !assembly.private_class &&
                           !ast::string_at(module, assembly.source->name).empty();
        for (std::uint32_t i = 0; i < assembly.source->members.count; ++i) {
            const ast::VarDecl& member =
                module.vars[assembly.source->members.begin + i];
            // 类成员 TAG 空间是 0x15（类型成员才是 0x35，见 ECL 模块样本）。
            // preserve_var 在已按名映射到消费者成员时直接返回；只有真正
            // 新分配的克隆成员进入 cloned_member_tags（10008 判定用）。
            const bool already_mapped =
                var_tag_map.find(member.tag) != var_tag_map.end();
            preserve_var(member, 0x15u);
            if (!already_mapped) {
                result.cloned_member_tags.push_back(var_tag_map[member.tag]);
            }
            if (named) {
                add_public_mapping(member.tag, var_tag_map[member.tag],
                                   ast::RefKind::Member);
            }
        }
    }
    // 复用消费者类的成员：按名命中的成员已在前面映射到消费者成员 TAG；
    // 未命中的模块私有成员必须在此（clone_arena 之前）分配新 TAG 并登记
    // var_tag_map/tag_map，克隆时只跳过“已映射到消费者”的那部分。
    for (MergedAssembly& assembly : stub_assemblies) {
        if ((assembly.source->tag >> 24) != 0x49u) continue;
        if (!assembly.reuse_consumer || assembly.skip) continue;
        for (std::uint32_t i = 0; i < assembly.source->members.count; ++i) {
            const ast::VarDecl& member =
                module.vars[assembly.source->members.begin + i];
            if (var_tag_map.find(member.tag) != var_tag_map.end()) continue;
            const std::uint32_t tag = allocator.allocate(0x15u);
            var_tag_map[member.tag] = tag;
            tag_map[member.tag] = tag;
            cloned_reused_class_members.insert(member.tag);
            result.preserved_tags.push_back(tag);
            result.cloned_member_tags.push_back(tag);
            add_public_mapping(member.tag, tag, ast::RefKind::Member);
        }
    }
    for (MergedType& type : types) {
        if (type.reuse_consumer) continue;
        // B126/A：IDE `.e` 里消费者 Member 引用（lib=0，空间 0x35）用的是
        // 消费者自己的类型成员 TAG；模块**非复用**公开类型（消费者未声明、
        // 被克隆成隐藏类型）的成员 TAG 只是模块内部编号，数值可能与消费者
        // 无关类型的成员 TAG 撞号。若按裸 TAG 导出 consumer-facing Member
        // 映射，消费者自己的成员引用会被改指到模块克隆成员（reproA：
        // distinatePort→OPENFILENAME.标志）。IDE 形态下不导出；模块体内部
        // 引用仍由下方 tag_map/var_tag_map 重映射，不受影响。非 IDE（t2e）
        // 消费者靠声明桩复用类型，此路径的成员映射由 declared_tags 门控。
        if (declarations.ide_format) continue;
        const bool visible = model::type_is_public(type.source->flag) &&
                             !ast::string_at(module, type.source->name).empty();
        if (!visible) continue;
        for (std::uint32_t i = 0; i < type.source->members.count; ++i) {
            const ast::VarDecl& member =
                module.vars[type.source->members.begin + i];
            add_public_mapping(member.tag, var_tag_map[member.tag],
                               ast::RefKind::Member);
        }
    }
    for (const auto& [old_tag, new_tag] : var_tag_map) {
        tag_map[old_tag] = new_tag;
    }

    // ---------- 未声明的方法 TAG（外部/死代码残留） ----------
    // 极少数历史模块的方法体会引用方法表里已不存在的 TAG。不能静默留在
    // 原地（codegen 会以 unknown user method 硬失败），按调用点形状生成
    // 显式空实现并警告；带 receiver 的调用使用一个空类程序集承载。
    std::unordered_set<std::uint32_t> dangling_tags;
    for (const ast::Ref& ref : module.arena.refs) {
        if (ref.kind != ast::RefKind::Method) continue;
        if (ref.lib != kLibUser) continue;
        if (ref.tag == 0) continue;
        if (tag_map.find(ref.tag) != tag_map.end()) continue;
        dangling_tags.insert(ref.tag);
    }
    // P2：区分“总数”与“活引用”。模块 arena 含已跳过/未导入方法体里的
    // 引用，只有调用方方法本身被导入时才可能进入产物。这里遍历已导入
    // 方法体（methods，含填充/窗口/私有类克隆），统计真正落到 stub 的
    // TAG 与调用点；其余只是死调用方噪声。
    std::unordered_set<std::uint32_t> live_dangling_tags;
    std::size_t live_dangling_calls = 0;
    if (!dangling_tags.empty()) {
        for (const MergedMethod& imported : methods) {
            if (imported.source == nullptr) continue;
            std::vector<std::uint32_t> refs;
            collect_method_refs(module, imported.source->body, refs);
            for (const std::uint32_t tag : refs) {
                if (dangling_tags.find(tag) == dangling_tags.end()) continue;
                ++live_dangling_calls;
                live_dangling_tags.insert(tag);
            }
        }
        if (std::getenv("ECXX_DUMP_DANGLING") != nullptr) {
            std::fprintf(stderr,
                         "dangling-summary: module#%zu total=%zu live=%zu "
                         "live_calls=%zu\n",
                         module_index, dangling_tags.size(),
                         live_dangling_tags.size(), live_dangling_calls);
            for (const std::uint32_t tag : live_dangling_tags) {
                std::fprintf(stderr, "dangling-live: module#%zu tag=0x%08X\n",
                             module_index, tag);
            }
        }
    }
    std::vector<MergedExternalStub> externals;
    std::uint32_t external_class_assembly_tag = 0;
    if (!dangling_tags.empty()) {
        std::unordered_map<std::uint32_t, ExternalCallShape> shapes;
        std::unordered_map<std::uint32_t, std::vector<std::uint32_t>>
            receiverless_owners;
        collect_external_calls(module, dangling_tags, shapes,
                               receiverless_owners);
        bool plain_external = false;
        bool receiver_external = false;
        // 无接收者调用点所属类（old→new）必须唯一且不是被跳过的私有类；
        // 多候选时退回独立空类，避免把 stub 错挂到无关类。
        const auto preferred_owner_of =
            [&receiverless_owners, &stub_assembly_by_old, &stub_assemblies,
             method_assembly_tag](std::uint32_t old_tag) -> std::uint32_t {
            const auto found = receiverless_owners.find(old_tag);
            if (found == receiverless_owners.end()) return 0;
            // 类 owner 优先于平坦程序集：同一个悬空 TAG 既有类方法内的
            // 隐式 self 调用、又有平坦方法内调用时，挂到平坦程序集会让
            // 所有带接收者的调用点在 codegen 报 “not a class method”。
            // 只有全部无接收者调用点都在平坦方法里时才退回平坦 owner。
            std::uint32_t class_owner = 0;
            bool class_conflict = false;
            std::uint32_t flat_owner = 0;
            bool flat_conflict = false;
            for (const std::uint32_t old_owner : found->second) {
                if (old_owner == 0) continue;
                // 平坦程序集：所有模块平坦方法合并到同一个 0x09 程序集，
                // stub 挂上去后 target 不是类，无接收者调用按普通方法发射。
                if ((old_owner >> 24) == 0x09u) {
                    if (method_assembly_tag == 0) continue;
                    if (flat_owner != 0 && flat_owner != method_assembly_tag) {
                        flat_conflict = true;
                    }
                    flat_owner = method_assembly_tag;
                    continue;
                }
                const auto assembly = stub_assembly_by_old.find(old_owner);
                if (assembly == stub_assembly_by_old.end()) continue;
                const MergedAssembly& merged =
                    stub_assemblies[assembly->second];
                // 被跳过的私有类方法不会被发射，其调用点不会进入 codegen；
                // 只按真正导入的调用方类决定 stub 归属。
                if (merged.skip) continue;
                if (class_owner != 0 && class_owner != merged.tag) {
                    class_conflict = true;
                }
                class_owner = merged.tag;
            }
            if (class_owner != 0) {
                // 多个类候选时无法确定归属：交给独立空类承载，不猜。
                return class_conflict ? 0u : class_owner;
            }
            return flat_conflict ? 0u : flat_owner;
        };
        for (const std::uint32_t old_tag : dangling_tags) {
            MergedExternalStub stub;
            stub.old_tag = old_tag;
            stub.tag = allocator.allocate(0x04u);
            stub.shape = shapes[old_tag];
            stub.preferred_owner = preferred_owner_of(old_tag);
            stub.name = hidden_name(module_index, "x", old_tag);
            tag_map[old_tag] = stub.tag;
            preserve_tag(stub.tag);
            if (stub.shape.receiver) {
                // 接收者形态的 stub 必须挂在类程序集上（codegen 以
                // target_class 决定是否发射接收者）；平坦 owner 只能承载
                // 无接收者调用，不能作为接收者 stub 的归属。
                const bool class_owner =
                    (stub.preferred_owner >> 24) == 0x49u;
                if (!class_owner) receiver_external = true;
            } else {
                plain_external = true;
            }
            externals.push_back(std::move(stub));
        }
        if (receiver_external) {
            external_class_assembly_tag = allocator.allocate(0x49u);
            preserve_tag(external_class_assembly_tag);
        }
        if (plain_external && method_assembly_tag == 0) {
            method_assembly_tag = allocator.allocate(0x09u);
            result.preserved_tags.push_back(method_assembly_tag);
        }
        for (MergedExternalStub& stub : externals) {
            if (!stub.shape.receiver) {
                stub.owner = method_assembly_tag;
            } else if ((stub.preferred_owner >> 24) == 0x49u) {
                // 隐式 self 调用：挂回调用方类，codegen 才能以
                // current_class 解析；方法区间由末尾的
                // normalize_assembly_method_ranges 补齐。
                stub.owner = stub.preferred_owner;
            } else {
                stub.owner = external_class_assembly_tag;
            }
        }
        // 大型工程一次可能有上千个跨模块/死代码 TAG。警告只列“调用方
        // 已被导入”的活引用 TAG（按 TAG 排序，稳定可读），并同时给出
        // 总数/活引用数；死调用方噪声不再冒充运行风险。
        std::string live_tags;
        constexpr std::size_t kMaxTags = 8;
        std::vector<std::uint32_t> sorted_live(live_dangling_tags.begin(),
                                               live_dangling_tags.end());
        std::sort(sorted_live.begin(), sorted_live.end());
        for (std::size_t i = 0; i < sorted_live.size() && i < kMaxTags; ++i) {
            if (!live_tags.empty()) live_tags += ", ";
            live_tags += "0x" + hex8(sorted_live[i]);
        }
        if (sorted_live.size() > kMaxTags) {
            live_tags += ", …";
        }
        std::string warning =
            "模块 #" + std::to_string(module_index) +
            " 引用了未声明的方法 TAG " + std::to_string(dangling_tags.size()) +
            " 个（其中来自已导入方法的活引用 " +
            std::to_string(live_dangling_tags.size()) + " 个 TAG / " +
            std::to_string(live_dangling_calls) + " 个调用点；其余来自" +
            "未导入/已跳过方法）";
        if (!live_tags.empty()) {
            warning += "：" + live_tags;
        }
        warning += "，已降级为显式空实现（stub）";
        result.warnings.push_back(std::move(warning));
    }

    // ---------- arena ----------
    // 预先按模块规模扩容，避免合并时反复扩容（旧+新缓冲同时存在会放大峰值）。
    reserve_arena_growth(consumer.arena.stmts,
                         consumer.arena.stmts.size() +
                             module.arena.stmts.size());
    reserve_arena_growth(consumer.arena.exprs,
                         consumer.arena.exprs.size() +
                             module.arena.exprs.size());
    reserve_arena_growth(consumer.arena.refs,
                         consumer.arena.refs.size() +
                             module.arena.refs.size());
    reserve_arena_growth(consumer.arena.ref_locs,
                         consumer.arena.ref_locs.size() +
                             module.arena.refs.size());
    reserve_arena_growth(consumer.arena.stmt_children,
                         consumer.arena.stmt_children.size() +
                             module.arena.stmt_children.size());
    reserve_arena_growth(consumer.arena.expr_children,
                         consumer.arena.expr_children.size() +
                             module.arena.expr_children.size());
    reserve_arena_growth(consumer.arena.extras,
                         consumer.arena.extras.size() +
                             module.arena.extras.size());
    reserve_arena_growth(consumer.arena.cases,
                         consumer.arena.cases.size() +
                             module.arena.cases.size());
    reserve_arena_growth(consumer.arena.dim_lens,
                         consumer.arena.dim_lens.size() +
                             module.arena.dim_lens.size());
    reserve_arena_growth(consumer.arena.seg_offsets,
                         consumer.arena.seg_offsets.size() +
                             module.arena.seg_offsets.size());
    reserve_arena_growth(consumer.arena.seg1_records,
                         consumer.arena.seg1_records.size() +
                             module.arena.seg1_records.size());
    reserve_arena_growth(consumer.arena.seg0_extra_offsets,
                         consumer.arena.seg0_extra_offsets.size() +
                             module.arena.seg0_extra_offsets.size());
    reserve_arena_growth(consumer.arena.blobs,
                         consumer.arena.blobs.size() +
                             module.arena.blobs.size());
    reserve_arena_growth(consumer.vars,
                         consumer.vars.size() + module.vars.size());
    reserve_arena_growth(consumer.methods, consumer.methods.size() +
                                               methods.size() +
                                               externals.size());
    reserve_arena_growth(consumer.types,
                         consumer.types.size() + types.size());
    reserve_arena_growth(consumer.consts,
                         consumer.consts.size() + consts.size());
    reserve_arena_growth(consumer.dlls,
                         consumer.dlls.size() + dlls.size());
    reserve_arena_growth(consumer.assemblies, consumer.assemblies.size() +
                                                  stub_assemblies.size() + 2);
    ArenaBases bases;
    bases.stmts = consumer.arena.stmts.size();
    bases.exprs = consumer.arena.exprs.size();
    bases.refs = consumer.arena.refs.size();
    bases.stmt_children = consumer.arena.stmt_children.size();
    bases.expr_children = consumer.arena.expr_children.size();
    bases.extras = consumer.arena.extras.size();
    bases.cases = consumer.arena.cases.size();
    bases.dim_lens = consumer.arena.dim_lens.size();
    bases.seg_offsets = consumer.arena.seg_offsets.size();
    bases.seg1_records = consumer.arena.seg1_records.size();
    bases.seg0_extra = consumer.arena.seg0_extra_offsets.size();
    bases.blobs = consumer.arena.blobs.size();
    const std::vector<StringId> string_map =
        build_string_map(consumer, module);
    // 支持库表：模块内部按自己的下标引用库命令，导入后必须按短名映射到
    // 消费者库表（否则 const 库的下标会落到 iext 等错误库上）。
    std::vector<std::uint16_t> lib_map(module.libraries.size(), 0);
    // 消费者库表外的模块私有库：ref.lib 保持 0xFFFF 哨兵，改由
    // Ref.module_lib 指向 Program::module_libraries（不改变 .e 输出库表）。
    std::vector<std::uint16_t> module_lib_map(module.libraries.size(),
                                             ast::kNoModuleLibrary);
    std::vector<std::string> module_private_libs;
    std::vector<std::string> module_lib_guids(module.libraries.size());
    std::vector<char> module_lib_guid_loaded(module.libraries.size(), 0);
    const auto library_guid_for = [&](std::size_t i) -> const std::string& {
        if (!module_lib_guid_loaded[i]) {
            module_lib_guid_loaded[i] = 1;
            module_lib_guids[i] = module_library_guid(module, i);
        }
        return module_lib_guids[i];
    };
    for (std::size_t i = 0; i < module.libraries.size(); ++i) {
        const StringId name = map_string(string_map, module.libraries[i]);
        const std::string lib_name(
            ast::string_at(module, module.libraries[i]));
        // 1) 短名精确；2) 短名大小写不敏感（消费者库表快照索引）。
        std::size_t at = consumer_libs.lookup_index(lib_name, {});
        if (at == ConsumerLibrarySet::kNoIndex) {
            // 导入过程中非 IDE 兜底追加的库不在快照里，逐项扫描兜底。
            at = consumer.libraries.size();
            for (std::size_t j = 0; j < consumer.libraries.size(); ++j) {
                if (consumer.libraries[j] == name) {
                    at = j;
                    break;
                }
            }
            if (at == consumer.libraries.size()) {
                const std::string wanted = common::ascii_lower_copy(lib_name);
                for (std::size_t j = 0; j < consumer.libraries.size(); ++j) {
                    if (common::ascii_lower_copy(std::string(ast::string_at(
                            consumer, consumer.libraries[j]))) == wanted) {
                        at = j;
                        break;
                    }
                }
            }
        }
        // 3) GUID：同 GUID 换短名（shell/PBShell）归并到消费者下标，
        //    不再登记模块私有库，也不重复加入链接计划。
        if (at == consumer.libraries.size()) {
            std::string ambiguity;
            const std::size_t by_guid =
                consumer_libs.lookup_guid(library_guid_for(i), &ambiguity);
            if (!ambiguity.empty()) result.warnings.push_back(ambiguity);
            if (by_guid != ConsumerLibrarySet::kNoIndex) at = by_guid;
        }
        if (at == consumer.libraries.size()) {
            if (declarations.ide_format) {
                // IDE 消费者 `.e` 的支持库表不扩展（保持 .e/t2e 语义）。
                // 模块命令仍可用：登记到内部模块库表，codegen/链接按同一套
                // 元数据驱动逻辑从本机 .fne 解析；缺库时在静态/动态库加载
                // 阶段给出明确诊断，不再静默按越界下标降级。
                const std::uint16_t module_lib = register_module_library(
                    consumer, lib_name, library_guid_for(i));
                if (module_lib != ast::kNoModuleLibrary) {
                    module_lib_map[i] = module_lib;
                    lib_map[i] = 0xFFFFu;
                    if (!lib_name.empty()) {
                        module_private_libs.push_back(lib_name);
                    }
                    continue;
                }
                lib_map[i] = 0xFFFFu;
                continue;
            }
            consumer.libraries.push_back(name);
        }
        lib_map[i] = static_cast<std::uint16_t>(
            at < 0xFFFEu ? at : 0xFFFEu);
    }
    if (!module_private_libs.empty()) {
        std::string names;
        for (const std::string& lib : module_private_libs) {
            if (!names.empty()) names += ", ";
            names += lib;
        }
        result.warnings.push_back(
            "模块 #" + std::to_string(module_index) +
            " 引用了消费者支持库表外的库 " + names +
            "（IDE 0x0C 消费者不扩展输出库表；已加入内部模块库表，"
            "按本机 .fne 元数据解析）");
    }
    // ---------- 模块窗口类型码重编号到合并库表 ----------
    // 控件/菜单类型码高 16 位 = 窗口所属库表下标 + 1；模块窗口用模块自己的
    // 库表顺序，合并后运行期 LinkImage 库表与 typeinfos 都是
    // program_library_names（消费者非空库 + 模块私有库）顺序，必须按
    // lib_map/module_lib_map 重编号（ECL 对模块窗口同样重编号，见
    // docs/reference/window-typeinfo-lib-namespace.md）。类型码同时出现在
    // 模型字段和条目原始字节首 4B（eform 控件直接复制 raw 前缀）。
    {
        std::uint32_t consumer_nonempty = 0;
        for (const ast::StringId id : consumer.libraries) {
            if (!ast::string_at(consumer, id).empty()) ++consumer_nonempty;
        }
        constexpr std::uint32_t kUnmapped = 0xFFFFFFFFu;
        std::vector<std::uint32_t> runtime_lib(module.libraries.size(),
                                               kUnmapped);
        bool all_mapped = true;
        for (std::size_t i = 0; i < module.libraries.size(); ++i) {
            if (lib_map[i] != 0xFFFFu) {
                const std::size_t at = lib_map[i];
                std::uint32_t index = 0;
                for (std::size_t j = 0;
                     j < at && j < consumer.libraries.size(); ++j) {
                    if (!ast::string_at(consumer, consumer.libraries[j])
                             .empty()) {
                        ++index;
                    }
                }
                runtime_lib[i] = index;
            } else if (module_lib_map[i] != ast::kNoModuleLibrary) {
                runtime_lib[i] = consumer_nonempty + module_lib_map[i];
            } else {
                all_mapped = false;
            }
        }
        if (all_mapped) {
            const auto retype =
                [&](std::uint32_t& type_code,
                    std::vector<std::uint8_t>& raw) {
                    const std::uint32_t high = (type_code >> 16) & 0xFFFFu;
                    if (high == 0 || high > module.libraries.size()) return;
                    const std::uint32_t mapped = runtime_lib[high - 1];
                    if (mapped == kUnmapped) return;
                    type_code = (type_code & 0x0000FFFFu) |
                                ((mapped + 1u) << 16);
                    if (raw.size() >= 4) {
                        raw[0] = static_cast<std::uint8_t>(type_code & 0xFF);
                        raw[1] = static_cast<std::uint8_t>(
                            (type_code >> 8) & 0xFF);
                        raw[2] = static_cast<std::uint8_t>(
                            (type_code >> 16) & 0xFF);
                        raw[3] = static_cast<std::uint8_t>(
                            (type_code >> 24) & 0xFF);
                    }
                };
            for (std::size_t wi = window_record_begin;
                 wi < result.windows.size(); ++wi) {
                model::WindowModel& window = result.windows[wi].model;
                for (model::Control& control : window.controls) {
                    retype(control.type_code, control.raw_span.bytes);
                }
                for (model::Menu& menu : window.menus) {
                    retype(menu.type_code, menu.raw_span.bytes);
                }
                // 已经重编号到合并表，typeinfos 直接用 program_library_names，
                // 不再按模块自身库表短名解析。
                window.source_library_names.clear();
            }
        }
    }

    // M1：只克隆活方法体子图（死方法体不进入消费者 arena）。开关关闭时
    // 回到整棵 arena 克隆（字节/节点序与旧行为一致）。
    const bool selective_clone = lazy_bodies_enabled() && lazy_merge_active;
    std::vector<ast::StmtId> live_body_map(
        module.arena.stmts.size() + 1, 0);
    if (selective_clone) {
        clone_arena_live(consumer, module, methods, string_map, tag_map,
                         type_map, lib_map, module_lib_map, bases,
                         live_body_map);
    } else {
        clone_arena(consumer, module, string_map, tag_map, type_map, lib_map,
                    module_lib_map, bases);
    }

    // 模块 .ec 的接收者调用把接收者同时放在 expr_a 与 kids[0]（parse_e 的
    // FromE 形态）。官方 t2e/ECL 要求接收者只在 expr_a，实参表不含它，
    // 否则 ECL 报“传递了过多的参数”(10041)。这里只对本次克隆的节点去掉
    // kids 首位的接收者，保持 expr_a 与 call_kind 不变。
    const auto range_ok = [](Range range, std::size_t size) {
        return range.begin <= size && range.count <= size - range.begin;
    };
    for (std::size_t i = bases.stmts; i < consumer.arena.stmts.size(); ++i) {
        ast::Stmt& stmt = consumer.arena.stmts[i];
        if (stmt.kind != ast::StmtKind::CallStmt || stmt.expr_a == 0 ||
            stmt.kids.count == 0 ||
            !range_ok(stmt.kids, consumer.arena.stmt_children.size())) {
            continue;
        }
        if (consumer.arena.stmt_children[stmt.kids.begin] != stmt.expr_a) {
            continue;
        }
        ++stmt.kids.begin;
        --stmt.kids.count;
    }
    for (std::size_t i = bases.exprs; i < consumer.arena.exprs.size(); ++i) {
        ast::Expr& expr = consumer.arena.exprs[i];
        if (expr.kind != ast::ExprKind::CallExpr || expr.expr_a == 0 ||
            expr.kids.count == 0 ||
            !range_ok(expr.kids, consumer.arena.expr_children.size())) {
            continue;
        }
        if (consumer.arena.expr_children[expr.kids.begin] != expr.expr_a) {
            continue;
        }
        ++expr.kids.begin;
        --expr.kids.count;
    }

    merge_mark(mark_clone);
    codegen::trace_peak_memory("module.clone_done");
    if (std::getenv("ECXX_MEM_TRACE") != nullptr) {
        std::fprintf(stderr,
                     "mem-trace: module#%zu clone_done consumer_arena=%.2fMB "
                     "module_arena=%.2fMB tag_map=%zu preserved=%zu "
                     "hidden=%zu merged_methods=%zu "
                     "module_extras=%zu module_cases=%zu "
                     "consumer_extras=%zu consumer_cases=%zu\n",
                     module_index,
                     static_cast<double>(consumer.arena.memory_bytes()) /
                         (1024.0 * 1024.0),
                     static_cast<double>(module.arena.memory_bytes()) /
                         (1024.0 * 1024.0),
                     result.tag_map.size(), result.preserved_tags.size(),
                     result.hidden_symbols.size(),
                     result.merged_method_tags.size(),
                     module.arena.extras.size(), module.arena.cases.size(),
                     consumer.arena.extras.size(),
                     consumer.arena.cases.size());
    }
    // B101：模块自身（含未并入消费者的非公开/私有类）方法体的名称连接
    // 复核必须在 module arena 释放前完成（克隆不再需要方法体）。ECL 消费者
    // 导入阶段对模块全部方法体做名称连接：已并入消费者、且 owner 类在
    // imported_class_tags 内的类由消费者侧扫描覆盖，这里跳过以免重复；
    // 其余类（IDE 私有类、非公开类）只能在这里扫描。
    {
        std::unordered_set<std::uint32_t> covered_classes;
        for (std::size_t i = tag_map_begin; i < result.tag_map.size(); ++i) {
            const ModuleTagMapping& mapping = result.tag_map[i];
            if (!mapping.apply_to_consumer) continue;
            if (mapping.kind != ast::RefKind::Type) continue;
            if ((mapping.new_tag >> 24) != 0x49u) continue;
            covered_classes.insert(mapping.old_tag);
        }
        std::vector<std::uint32_t> skip_class_tags;
        for (const ast::Assembly& assembly : module.assemblies) {
            if ((assembly.tag >> 24) != 0x49u) continue;
            if (covered_classes.count(assembly.tag) == 0) continue;
            skip_class_tags.push_back(assembly.tag);
        }
        for (ModuleNameLinkDiagnostic& diagnostic :
             check_module_name_link(module, skip_class_tags)) {
            result.name_link_diagnostics.push_back(std::move(diagnostic));
        }
    }
    // 批 49（P7）：克隆完成后模块 arena 只有以下数组仍被后续合并使用：
    //   stmts       — method_has_implementation 读取 body->kind；
    //   dim_lens    — 变量块维长；
    //   blobs       — 变量/常量原始字节；
    //   strings     — 程序集/方法/类型/常量名。
    // exprs/refs/ref_locs/extras/cases/children/seg 表不再被读取，立即
    // 归还堆，避免与后续消费者声明/方法发射的分配叠加。AST 全部用 id/
    // 下标引用，被移除容器没有存活引用。
    std::vector<ast::Expr>().swap(module.arena.exprs);
    std::vector<ast::Ref>().swap(module.arena.refs);
    std::vector<ast::SourceLoc>().swap(module.arena.ref_locs);
    std::vector<ast::NodeExtra>().swap(module.arena.extras);
    std::vector<ast::Case>().swap(module.arena.cases);
    std::vector<ast::StmtId>().swap(module.arena.stmt_children);
    std::vector<ast::ExprId>().swap(module.arena.expr_children);
    std::vector<std::uint32_t>().swap(module.arena.seg_offsets);
    std::vector<ast::Seg1Rec>().swap(module.arena.seg1_records);
    std::vector<std::uint32_t>().swap(module.arena.seg0_extra_offsets);
    // ---------- 变量块 ----------
    const auto clone_var = [&](const ast::VarDecl& var,
                               std::uint32_t space) -> ast::VarDecl {
        ast::VarDecl copy = var;
        const auto tag = var_tag_map.find(var.tag);
        copy.tag = tag == var_tag_map.end() ? allocator.allocate(space)
                                            : tag->second;
        copy.name = map_string(string_map, var.name);
        copy.remark = map_string(string_map, var.remark);
        remap_type_code(copy.type, type_map);
        remap_type_library(copy.type, lib_map, module_lib_map);
        remap_loc(copy.loc, string_map);
        // dim_lens
        if (copy.dim_lens.count != 0) {
            const std::uint32_t begin = static_cast<std::uint32_t>(
                consumer.arena.dim_lens.size());
            for (std::uint32_t i = 0; i < copy.dim_lens.count; ++i) {
                const std::size_t index = copy.dim_lens.begin + i;
                if (index < module.arena.dim_lens.size()) {
                    consumer.arena.dim_lens.push_back(
                        module.arena.dim_lens[index]);
                }
            }
            copy.dim_lens = {begin,
                             static_cast<std::uint32_t>(
                                 consumer.arena.dim_lens.size()) -
                                 begin};
        }
        // extra_bytes
        if (copy.extra_bytes.count != 0) {
            const std::uint32_t begin =
                static_cast<std::uint32_t>(consumer.arena.blobs.size());
            const std::size_t index = copy.extra_bytes.begin;
            const std::size_t count = copy.extra_bytes.count;
            if (index <= module.arena.blobs.size() &&
                count <= module.arena.blobs.size() - index) {
                consumer.arena.blobs.insert(
                    consumer.arena.blobs.end(),
                    module.arena.blobs.begin() + index,
                    module.arena.blobs.begin() + index + count);
            }
            copy.extra_bytes = {begin,
                                static_cast<std::uint32_t>(
                                    consumer.arena.blobs.size()) -
                                    begin};
        }
        return copy;
    };

    // 模块类型/类中的“动态数组”成员（dims 长度 0）。用户 2026-12-02 明确：
    // 10019 只作用于**自定义数据类型**（TypeDecl）成员；类程序集变量、
    // 普通/窗口程序集变量数组维长 0 都是合法动态数组（ECL 实测类成员
    // 数组 "0" 编译成功）。默认路径因此不钳制、不报错，类成员按原长度
    // 写出、布局按既有动态数组处理；TypeDecl 成员由导入后的
    // check_type_member_arrays 统一报 ECL_10019。
    // `ECXX_DYNAMIC_MEMBER_CLAMP=1` 仍恢复旧的“钳制为 1 + warning”回退。
    const std::unordered_set<std::uint32_t> struct_tags =
        [&consumer, &types] {
            std::unordered_set<std::uint32_t> tags;
            tags.reserve((consumer.types.size() + types.size()) * 2 + 1);
            for (const ast::TypeDecl& type : consumer.types) {
                tags.insert(type.tag);
            }
            // 本模块待导入类型尚未写入 consumer.types，必须一并登记。
            for (const MergedType& type : types) tags.insert(type.tag);
            return tags;
        }();
    std::size_t clamped_dynamic_members = 0;
    const bool debug_dynamic_members =
        std::getenv("ECXX_DEBUG_DYNAMIC_MEMBERS") != nullptr;
    // 开发期回退：ECXX_DYNAMIC_MEMBER_CLAMP=1 恢复旧的“钳制为 1 + warning”
    // 行为；默认保持原始维长（类/普通/窗口程序集动态数组合法）。
    const bool dynamic_member_clamp_fallback = [] {
        const char* env = std::getenv("ECXX_DYNAMIC_MEMBER_CLAMP");
        return env != nullptr && std::string_view(env) == "1";
    }();
    const auto clamp_dynamic_struct_member =
        [&consumer, &struct_tags, &clamped_dynamic_members,
         &module_index, &module_name, debug_dynamic_members,
         dynamic_member_clamp_fallback](
            ast::VarDecl& var, std::string_view owner_name,
            std::string_view owner_kind) {
        const std::uint32_t element = var.type & ~0x20000000u;
        if (element == 0 || struct_tags.find(element) == struct_tags.end()) {
            return;
        }
        // 只有数组成员参与布局（dims>0 或 flags&8）。
        if (var.dims == 0 && (var.flags & 8u) == 0) return;
        bool has_zero = var.dims == 0;
        std::string dims_text;
        for (std::uint32_t d = 0; d < var.dims; ++d) {
            const std::size_t index = var.dim_lens.begin + d;
            const std::uint32_t value =
                index < consumer.arena.dim_lens.size()
                    ? consumer.arena.dim_lens[index]
                    : 0xFFFFFFFFu;
            if (!dims_text.empty()) dims_text += ",";
            dims_text += std::to_string(value);
            if (value == 0) has_zero = true;
        }
        if (debug_dynamic_members) {
            const std::string_view member_name =
                ast::string_at(consumer, var.name);
            std::fprintf(
                stderr,
                "dynamic-member: module#%zu(%s) kind=%s owner=\"%s\" "
                "member=\"%s\" dims=%u flags=0x%X dim_lens=[%s] "
                "element=TAG 0x%08X has_zero=%d\n",
                module_index, std::string(module_name).c_str(),
                std::string(owner_kind).c_str(),
                std::string(owner_name).c_str(),
                std::string(member_name).c_str(), var.dims, var.flags,
                dims_text.c_str(), element, has_zero ? 1 : 0);
        }
        if (!has_zero) return;
        if (dynamic_member_clamp_fallback) {
            if (var.dims == 0) {
                const std::uint32_t begin = static_cast<std::uint32_t>(
                    consumer.arena.dim_lens.size());
                consumer.arena.dim_lens.push_back(1);
                var.dims = 1;
                var.dim_lens = {begin, 1};
            } else {
                for (std::uint32_t d = 0; d < var.dims; ++d) {
                    const std::size_t index = var.dim_lens.begin + d;
                    if (index < consumer.arena.dim_lens.size() &&
                        consumer.arena.dim_lens[index] == 0) {
                        consumer.arena.dim_lens[index] = 1;
                    }
                }
            }
            ++clamped_dynamic_members;
            return;
        }
        // 默认不钳制、不报错：类程序集成员（class/class-reuse）、普通
        // 程序集变量（flat-asm）与窗口程序集变量（window-asm）的动态数组
        // 初始维长 0 合法。TypeDecl 成员（owner_kind == "type"）由模块
        // 导入后的 check_type_member_arrays 统一覆盖，诊断带用户可见的
        // `类型名.成员名`，这里不重复报。
    };

    // 全局变量块。Program.globals 只有一个连续区间，工程已有全局时把
    // 模块全局插到现有全局区之后（并平移其后的参数/局部/成员区间），
    // 保持“全局区连续”。ECL 同样把模块全局并入工程全局数据区。
    if (!globals.empty()) {
        std::vector<ast::VarDecl> cloned_globals;
        cloned_globals.reserve(globals.size());
        for (const MergedGlobal& global : globals) {
            if (global.reuse_consumer) continue;
            cloned_globals.push_back(clone_var(*global.source, 0x05u));
        }
        // 全部全局都复用消费者已有声明时不插入、不平移区间。
        if (!cloned_globals.empty()) {
        const std::size_t insert_at =
            consumer.globals.count != 0
                ? static_cast<std::size_t>(consumer.globals.begin) +
                      consumer.globals.count
                : consumer.vars.size();
        const std::size_t added = cloned_globals.size();
        if (insert_at < consumer.vars.size()) {
            const auto shift = [insert_at, added](ast::Range& range) {
                if (range.count != 0 && range.begin >= insert_at) {
                    range.begin += static_cast<std::uint32_t>(added);
                }
            };
            for (ast::Method& method : consumer.methods) {
                shift(method.params);
                shift(method.locals);
            }
            for (ast::TypeDecl& type : consumer.types) shift(type.members);
            for (ast::DllDecl& dll : consumer.dlls) shift(dll.params);
            for (ast::Assembly& assembly : consumer.assemblies) {
                shift(assembly.members);
            }
        }
        consumer.vars.insert(consumer.vars.begin() +
                                 static_cast<std::ptrdiff_t>(insert_at),
                             std::make_move_iterator(cloned_globals.begin()),
                             std::make_move_iterator(cloned_globals.end()));
        if (consumer.globals.count == 0) {
            consumer.globals = {static_cast<std::uint32_t>(insert_at),
                                static_cast<std::uint32_t>(added)};
        } else {
            consumer.globals.count += static_cast<std::uint32_t>(added);
        }
        }
    }

    // 方法参数/局部。
    for (MergedMethod& method : methods) {
        const ast::Method& source = *method.source;
        method.params.begin = static_cast<std::uint32_t>(consumer.vars.size());
        method.params.count = source.params.count;
        for (std::uint32_t i = 0; i < source.params.count; ++i) {
            consumer.vars.push_back(
                clone_var(module.vars[source.params.begin + i], 0x25u));
        }
        method.locals.begin = static_cast<std::uint32_t>(consumer.vars.size());
        method.locals.count = source.locals.count;
        for (std::uint32_t i = 0; i < source.locals.count; ++i) {
            consumer.vars.push_back(
                clone_var(module.vars[source.locals.begin + i], 0x25u));
        }
    }

    // 类型成员。
    for (MergedType& type : types) {
        if (type.reuse_consumer) continue;
        const ast::TypeDecl& source = *type.source;
        type.members.begin = static_cast<std::uint32_t>(consumer.vars.size());
        type.members.count = source.members.count;
        for (std::uint32_t i = 0; i < source.members.count; ++i) {
            ast::VarDecl clone =
                clone_var(module.vars[source.members.begin + i], 0x35u);
            clamp_dynamic_struct_member(clone, type.name, "type");
            consumer.vars.push_back(std::move(clone));
        }
    }

    // DLL 参数。
    for (MergedDll& dll : dlls) {
        if (dll.reuse_consumer) continue;
        const ast::DllDecl& source = *dll.source;
        dll.params.begin = static_cast<std::uint32_t>(consumer.vars.size());
        dll.params.count = source.params.count;
        for (std::uint32_t i = 0; i < source.params.count; ++i) {
            consumer.vars.push_back(
                clone_var(module.vars[source.params.begin + i], 0x25u));
        }
    }

    // 外部/悬空 TAG 的 stub 参数（按调用点最大实参数生成占位参数）。
    // 同一悬空 TAG 的各调用点实参数可能不同，占位参数必须全部可空，
    // 否则实参较少的调用点会被 codegen 以“too few arguments”整方法降级；
    // stub 本身无实现体，省略参数没有运行期语义。
    for (MergedExternalStub& stub : externals) {
        stub.params.begin = static_cast<std::uint32_t>(consumer.vars.size());
        stub.params.count = stub.shape.max_args;
        for (std::uint32_t i = 0; i < stub.shape.max_args; ++i) {
            ast::VarDecl param;
            param.tag = allocator.allocate(0x25u);
            preserve_tag(param.tag);
            param.type = 0x80000000u;  // 通用型：4B，仅用于接受实参
            param.flags = 4u;          // 可空：允许实参少于最大调用形状
            consumer.vars.push_back(param);
        }
    }

    // 类/窗口程序集成员（对象块布局 / 窗口程序集变量 evar 槽）。
    for (MergedAssembly& assembly : stub_assemblies) {
        const std::uint32_t source_space = assembly.source->tag >> 24;
        if (source_space == 0x19u) {
            // 模块窗口程序集：ECL 把窗口程序集变量并入消费者 evar。
            // 消费者已声明同名窗口程序集（reuse）时按现状留空成员。
            if (assembly.skip || assembly.reuse_consumer ||
                assembly.source->members.count == 0) {
                assembly.members = {0, 0};
                continue;
            }
            const ast::Assembly& source = *assembly.source;
            assembly.members.begin =
                static_cast<std::uint32_t>(consumer.vars.size());
            assembly.members.count = source.members.count;
            for (std::uint32_t i = 0; i < source.members.count; ++i) {
                ast::VarDecl clone =
                    clone_var(module.vars[source.members.begin + i], 0x15u);
                clamp_dynamic_struct_member(clone, assembly.name,
                                            "window-asm");
                consumer.vars.push_back(std::move(clone));
            }
            continue;
        }
        if (source_space != 0x49u) {
            assembly.members = {0, 0};
            continue;
        }
        if (assembly.skip) {
            assembly.members = {0, 0};
            continue;
        }
        if (assembly.reuse_consumer) {
            // IDE 消费者只声明模块类外壳（类 TAG + 公开方法），成员是模块
            // 私有实现，消费者 `.e` 里通常没有（实测 client 所有模块类
            // members=0）。布局必须来自模块类：把消费者已有成员与模块
            // 成员合并成连续区间挂到复用的类程序集上；未在消费者声明中
            // 出现的模块成员已在 clone_arena 之前预分配新 TAG 并登记
            // var_tag_map/tag_map（见“参数/局部/成员/全局变量 TAG”段），
            // 这里只需克隆。
            ast::Assembly* target = nullptr;
            for (ast::Assembly& candidate : consumer.assemblies) {
                if (candidate.tag == assembly.tag) {
                    target = &candidate;
                    break;
                }
            }
            if (target == nullptr) {
                assembly.members = {0, 0};
                continue;
            }
            std::vector<ast::VarDecl> built;
            built.reserve(target->members.count +
                          assembly.source->members.count);
            // 模块类成员按名索引：IDE `.e` 复用的模块类里，消费者成员声明
            // 可能保留模块库序的类型码（如 eDB=0x0003xxxx，消费者库表里却
            // 是 eGrid）或丢失数组维数；模块 `.ec` 的成员才是类布局真值。
            // 按名命中时用模块成员（重映射到消费者库序）的 type/dims/
            // dim_lens 覆盖消费者成员，保留消费者成员 TAG 与名称。
            std::unordered_map<std::string, const ast::VarDecl*>
                module_members_by_name;
            module_members_by_name.reserve(
                assembly.source->members.count * 2 + 1);
            for (std::uint32_t i = 0; i < assembly.source->members.count;
                 ++i) {
                const ast::VarDecl& member =
                    module.vars[assembly.source->members.begin + i];
                std::string name(ast::string_at(module, member.name));
                if (!name.empty()) {
                    module_members_by_name.emplace(std::move(name), &member);
                }
            }
            for (std::uint32_t i = 0; i < target->members.count; ++i) {
                const std::size_t index = target->members.begin + i;
                if (index >= consumer.vars.size()) break;
                ast::VarDecl copy = consumer.vars[index];
                const std::string consumer_name(
                    ast::string_at(consumer, copy.name));
                const auto module_member =
                    module_members_by_name.find(consumer_name);
                if (module_member != module_members_by_name.end()) {
                    // 复用类成员布局以模块声明为准；clone_var 已按
                    // var_tag_map 把 TAG 定为消费者成员 TAG，这里保留消费者
                    // 名/备注，覆盖 type/dims/dim_lens/extra_bytes。
                    ast::VarDecl fixed = clone_var(*module_member->second, 0x15u);
                    fixed.tag = copy.tag;
                    fixed.name = copy.name;
                    fixed.remark = copy.remark;
                    clamp_dynamic_struct_member(fixed, assembly.name,
                                                "class-reuse");
                    built.push_back(std::move(fixed));
                } else {
                    built.push_back(std::move(copy));
                }
                // B126/G：消费者原成员 VarDecl 已被复制到新区间并挂到
                // `target->members`；旧条目仍留在 `p.vars`，同 TAG 两份会
                // 让 Symbols::build 报 BIND_TAG_DUPLICATE（220 = 66 个复用
                // 消费者类成员总数）。把旧条目 TAG 清 0 退休：成员引用/
                // 数据布局都经新区间（副本 TAG 不变），旧条目不再参与
                // var_by_tag 去重。类布局/成员 TAG 保持原值不变。
                consumer.vars[index].tag = 0;
            }
            for (std::uint32_t i = 0; i < assembly.source->members.count;
                 ++i) {
                const ast::VarDecl& member =
                    module.vars[assembly.source->members.begin + i];
                if (cloned_reused_class_members.find(member.tag) ==
                    cloned_reused_class_members.end()) {
                    continue;  // 已按名映射到消费者成员
                }
                ast::VarDecl clone = clone_var(member, 0x15u);
                clamp_dynamic_struct_member(clone, assembly.name,
                                            "class-reuse");
                built.push_back(std::move(clone));
            }
            const std::uint32_t begin =
                static_cast<std::uint32_t>(consumer.vars.size());
            consumer.vars.insert(consumer.vars.end(),
                                 std::make_move_iterator(built.begin()),
                                 std::make_move_iterator(built.end()));
            target->members = {
                begin, static_cast<std::uint32_t>(consumer.vars.size()) -
                           begin};
            assembly.members = target->members;
            continue;
        }
        const ast::Assembly& source = *assembly.source;
        assembly.members.begin =
            static_cast<std::uint32_t>(consumer.vars.size());
        assembly.members.count = source.members.count;
        for (std::uint32_t i = 0; i < source.members.count; ++i) {
            ast::VarDecl clone =
                clone_var(module.vars[source.members.begin + i], 0x15u);
            clamp_dynamic_struct_member(clone, assembly.name, "class");
            consumer.vars.push_back(std::move(clone));
        }
    }

    // 模块平坦程序集（0x09）的成员变量：克隆到消费者变量区并挂到合并后的
    // 平坦程序集上（布局按 TAG 查找，方法体引用已在 clone_arena 前重映射）。
    std::vector<ast::VarDecl> flat_members;
    for (const ast::Assembly& source_assembly : module.assemblies) {
        if ((source_assembly.tag >> 24) != 0x09u) continue;
        for (std::uint32_t i = 0; i < source_assembly.members.count; ++i) {
            ast::VarDecl clone = clone_var(
                module.vars[source_assembly.members.begin + i], 0x15u);
            clamp_dynamic_struct_member(
                clone, ast::string_at(module, source_assembly.name),
                "flat-asm");
            flat_members.push_back(std::move(clone));
        }
    }

    // ---------- 程序集（每模块一个平坦程序集） ----------
    std::uint32_t plain_external_count = 0;
    for (const MergedExternalStub& stub : externals) {
        if (!stub.shape.receiver) ++plain_external_count;
    }
    std::size_t flat_method_count = 0;
    for (const MergedMethod& method : methods) {
        if (method.owner == 0 && !method.fill_existing) ++flat_method_count;
    }
    if (flat_method_count != 0 || plain_external_count != 0 ||
        !flat_members.empty()) {
        if (method_assembly_tag == 0) {
            method_assembly_tag = allocator.allocate(0x09u);
            result.preserved_tags.push_back(method_assembly_tag);
        }
        ast::Assembly assembly;
        assembly.tag = method_assembly_tag;
        assembly.attr = 0;
        assembly.base = 0;
        const std::string asm_name =
            hidden_name(module_index, "asm", method_assembly_tag);
        assembly.name = consumer.arena.strings.intern(asm_name);
        assembly.methods.begin =
            static_cast<std::uint32_t>(consumer.methods.size());
        assembly.methods.count =
            static_cast<std::uint32_t>(flat_method_count) +
            plain_external_count;
        if (!flat_members.empty()) {
            const std::uint32_t begin =
                static_cast<std::uint32_t>(consumer.vars.size());
            consumer.vars.insert(consumer.vars.end(),
                                 std::make_move_iterator(flat_members.begin()),
                                 std::make_move_iterator(flat_members.end()));
            assembly.members = {
                begin, static_cast<std::uint32_t>(consumer.vars.size()) -
                           begin};
        }
        consumer.assemblies.push_back(assembly);
    }

    // 克隆模块方法（含类/窗口方法体）：TAG 已在 tag_map 中重映射，
    // body/locals/params/seg0..4 随 arena 一起平移。
    const auto emit_module_method = [&](MergedMethod& method) -> ast::Method& {
        const ast::Method& source = *method.source;
        ast::Method copy = source;
        copy.tag = method.tag;
        copy.owner = method.owner != 0 ? method.owner : method_assembly_tag;
        copy.name = consumer.arena.strings.intern(method.name);
        copy.remark = map_string(string_map, source.remark);
        copy.params = method.params;
        copy.locals = method.locals;
        remap_type_code(copy.ret_type, type_map);
        remap_type_library(copy.ret_type, lib_map, module_lib_map);
        if (copy.body != 0) {
            if (selective_clone) {
                copy.body = source.body < live_body_map.size()
                                ? live_body_map[source.body]
                                : 0;
            } else {
                copy.body += static_cast<ast::StmtId>(bases.stmts);
            }
        }
        shift_range(copy.extra.seg0, bases.seg_offsets);
        shift_range(copy.extra.seg1, bases.seg_offsets);
        shift_range(copy.extra.seg2, bases.seg_offsets);
        shift_range(copy.extra.seg3, bases.seg_offsets);
        shift_range(copy.extra.seg4, bases.seg_offsets);
        shift_range(copy.extra.seg0_extra, bases.seg0_extra);
        remap_loc(copy.loc, string_map);
        if (method.fill_existing) {
            // 就地填充消费者声明桩：保留原 TAG/owner/名字/位置（调用方按
            // 原 TAG 引用），只替换实现。清 0x80 声明位与 0x8 公开位：
            // 模块体与追加导入路径一致地内部化，由消费者调用图决定可达性。
            ast::Method& target = consumer.methods[method.consumer_index];
            result.merged_method_tags.push_back(target.tag);
            const std::uint32_t keep_tag = target.tag;
            const std::uint32_t keep_owner = target.owner;
            const StringId keep_name = target.name;
            const StringId keep_remark = target.remark;
            const ast::SourceLoc keep_loc = target.loc;
            target = copy;
            target.tag = keep_tag;
            target.owner = keep_owner;
            target.name = keep_name;
            target.remark = keep_remark;
            target.loc = keep_loc;
            target.attr = source.attr & ~0x88u;
            return target;
        }
        consumer.methods.push_back(copy);
        result.merged_method_tags.push_back(copy.tag);
        return consumer.methods.back();
    };

    // ---------- 平坦方法 ----------
    // 声明式模块（EPK/手写 `.ec`）的平坦方法也可能是 19B 声明桩：与类/窗口
    // 方法一致，补一个空 Block 保证 t2e/codegen 不因 body=0 失败，并汇总
    // 成显式诊断（不允许静默降级）。
    std::size_t bodyless_methods = 0;
    std::string bodyless_names;
    const auto note_bodyless = [&](const ast::Method& source,
                                   const ast::Stmt* /*body*/) {
        if (method_has_implementation(module, source)) {
            return false;
        }
        if (bodyless_methods < 3) {
            if (!bodyless_names.empty()) bodyless_names += ", ";
            bodyless_names += "「";
            bodyless_names +=
                std::string(ast::string_at(module, source.name));
            bodyless_names += "」";
        }
        ++bodyless_methods;
        return true;
    };
    // 0x0D 外部易包方法：签名即运行期派发键，必须保留消费者声明返回类型。
    const auto is_epk_method = [&](const ast::Method& source) {
        return epk_methods != nullptr &&
               epk_methods->find(source.tag) != epk_methods->end();
    };
    // R12-10c：公开方法只有 19B 声明桩且未标记为外部易包 → 记录消费者
    // TAG，CLI 在 LinkPlan 后按可达性报编译期错误（绝不静默空实现）。
    const auto note_unimplemented = [&](const ast::Method& source,
                                        std::uint32_t consumer_tag) {
        if (!model::method_is_public(source.attr)) return;
        if (method_has_implementation(module, source)) return;
        if (is_epk_method(source)) return;
        const std::string method_name(
            ast::string_at(module, source.name));
        if (method_name.empty()) return;
        UnimplementedModuleMethod record;
        record.module_index = module_index;
        record.module_tag = source.tag;
        record.consumer_tag = consumer_tag;
        record.module_name = std::string(module_name);
        record.method_name = method_name;
        result.unimplemented_method_tags.push_back(std::move(record));
    };
    for (MergedMethod& method : methods) {
        if (method.owner != 0) continue;
        const ast::Stmt* body = ast::stmt_at(module, method.source->body);
        const bool bodyless = note_bodyless(*method.source, body);
        ast::Method& copy = emit_module_method(method);
        if (bodyless) {
            ast::Stmt block;
            block.kind = ast::StmtKind::Block;
            block.loc = copy.loc;
            consumer.arena.stmts.push_back(block);
            copy.body =
                static_cast<ast::StmtId>(consumer.arena.stmts.size());
            copy.extra.seg1 = {0, 0};
            append_default_return(consumer, copy,
                                  is_epk_method(*method.source));
            note_unimplemented(*method.source, copy.tag);
        }
    }

    // ---------- 外部/悬空 TAG：显式空实现 ----------
    const auto emit_external_stub = [&](const MergedExternalStub& stub) {
        ast::Method copy;
        copy.tag = stub.tag;
        copy.owner = stub.owner;
        copy.name = consumer.arena.strings.intern(stub.name);
        copy.attr = 0;
        copy.ret_type = stub.shape.as_expression ? 0x80000000u : 0u;
        copy.params = stub.params;
        copy.locals = {0, 0};
        copy.body = 0;
        copy.extra = {};
        // 表达式位置的悬空调用需要一个可返回的默认值，否则返回值检查
        // 以 ECL_10022 阻断整个工程（见 append_default_return）。
        append_default_return(consumer, copy);
        consumer.methods.push_back(copy);
    };
    for (const MergedExternalStub& stub : externals) {
        // 平坦 stub 与“挂回调用方类”的隐式 self stub 都直接发射：后者
        // 的 owner 是已有类程序集，方法区间由 normalize 补齐。
        if (!stub.shape.receiver || stub.preferred_owner != 0) {
            emit_external_stub(stub);
        }
    }
    if (external_class_assembly_tag != 0) {
        ast::Assembly assembly;
        assembly.tag = external_class_assembly_tag;
        assembly.attr = 0;
        assembly.base = 0;
        assembly.name = consumer.arena.strings.intern(
            hidden_name(module_index, "xasm", external_class_assembly_tag));
        assembly.members = {0, 0};
        // R20/D-9：内部 stub 承载类用显式标志标记，LinkPlan 不再按名字前缀
        // 识别（用户类同名不会被误判）。
        assembly.internal_stub = true;
        assembly.methods.begin =
            static_cast<std::uint32_t>(consumer.methods.size());
        assembly.methods.count = 0;
        for (const MergedExternalStub& stub : externals) {
            if (!stub.shape.receiver || stub.preferred_owner != 0) continue;
            emit_external_stub(stub);
            ++assembly.methods.count;
        }
        consumer.assemblies.push_back(assembly);
    }

    // ---------- 类/窗口程序集 + 方法体 ----------
    for (MergedAssembly& merged : stub_assemblies) {
        if (merged.skip) continue;
        ast::Assembly assembly;
        assembly.tag = merged.tag;
        // 0x19 窗口程序集的 attr 是窗口对象 TAG：已重映射到消费者空间；
        // 类程序集（0x49）的 attr 是标志位，原样保留。
        assembly.attr = (merged.source->tag >> 24) == 0x19u
                            ? merged.window_object_tag
                            : merged.source->attr;
        assembly.base = merged.base;
        assembly.name = consumer.arena.strings.intern(merged.name);
        assembly.members = merged.members;
        assembly.methods.begin =
            static_cast<std::uint32_t>(consumer.methods.size());
        assembly.methods.count = 0;
        for (MergedMethod& method : methods) {
            if (method.owner != merged.tag) continue;
            const ast::Stmt* body =
                ast::stmt_at(module, method.source->body);
            const bool bodyless = note_bodyless(*method.source, body);
            ast::Method& copy = emit_module_method(method);
            if (bodyless) {
                // 声明式模块（EPK/19B 空桩）没有真实方法体：补一个空
                // Block，保证 t2e/codegen 不因 body=0 失败。
                ast::Stmt block;
                block.kind = ast::StmtKind::Block;
                block.loc = copy.loc;
                consumer.arena.stmts.push_back(block);
                copy.body =
                    static_cast<ast::StmtId>(consumer.arena.stmts.size());
                copy.extra.seg1 = {0, 0};
                append_default_return(consumer, copy,
                                      is_epk_method(*method.source));
                note_unimplemented(*method.source, copy.tag);
            }
            // 复用消费者程序集时不改其方法区间：填充的方法已在原区间内，
            // 追加的私有方法按 TAG 由 LinkPlan/UserMethodTable 直接可见。
            if (!merged.reuse_consumer && !method.fill_existing) {
                ++assembly.methods.count;
            }
        }
        if (!merged.reuse_consumer) {
            consumer.assemblies.push_back(assembly);
        }
    }

    // ---------- CLASS-MODEL 2b-1：类方法声明序侧表 ----------
    // 合并后的类（含 reuse_consumer 与私有类）按模块源码声明序记录本类
    // 自身方法；`method_tag_map` 给出合并后 TAG，未导入/跳过的方法 tag=0
    // 仍占槽位（后续槽号不前移）。data_layout 用它构造 ECL 槽序 vtable。
    if (class_model_vtable_enabled()) {
        std::unordered_map<std::uint32_t, std::vector<const ast::Method*>>
            module_methods_by_owner;
        module_methods_by_owner.reserve(module.assemblies.size() * 2 + 1);
        for (const ast::Method& method : module.methods) {
            module_methods_by_owner[method.owner].push_back(&method);
        }
        for (const MergedAssembly& merged : stub_assemblies) {
            if (merged.skip) continue;
            if ((merged.source->tag >> 24) != 0x49u) continue;
            const auto owned =
                module_methods_by_owner.find(merged.source->tag);
            if (owned == module_methods_by_owner.end() ||
                owned->second.empty()) {
                continue;
            }
            std::vector<ast::ClassMethodOrderEntry> order;
            order.reserve(owned->second.size());
            // ECL 类 vtable 槽序 = 类方法**声明序**，来源是程序集方法表
            // `method_decl_tags`；模块 .ec 的方法记录物理顺序会按编译
            // 分组重排（例如 zyHashTable `查询接口/AddRef/Release` 被挪到
            // 公开方法之后），不能按物理扫描序建槽，否则模块用
            // `vtable+8` 伪造 COM 接口对象时 Release 槽会落到别的方法。
            std::unordered_map<std::uint32_t, const ast::Method*> by_tag;
            by_tag.reserve(owned->second.size());
            for (const ast::Method* method : owned->second) {
                by_tag.emplace(method->tag, method);
            }
            std::unordered_set<std::uint32_t> emitted_tags;
            emitted_tags.reserve(owned->second.size());
            for (const std::uint32_t decl_tag :
                 merged.source->method_decl_tags) {
                const auto found = by_tag.find(decl_tag);
                if (found == by_tag.end()) continue;
                const ast::Method* method = found->second;
                emitted_tags.insert(method->tag);
                ast::ClassMethodOrderEntry entry;
                entry.name = consumer.arena.strings.intern(
                    ast::string_at(module, method->name));
                const auto mapped = method_tag_map.find(method->tag);
                entry.tag = mapped == method_tag_map.end() ? 0
                                                           : mapped->second;
                order.push_back(entry);
            }
            // 声明表未列出的方法（防御/旧格式）：按物理序补到末尾。
            for (std::size_t i = 0; i < owned->second.size(); ++i) {
                const ast::Method* method = owned->second[i];
                if (emitted_tags.find(method->tag) != emitted_tags.end()) {
                    continue;
                }
                ast::ClassMethodOrderEntry entry;
                entry.name = consumer.arena.strings.intern(
                    ast::string_at(module, method->name));
                const auto mapped = method_tag_map.find(method->tag);
                entry.tag = mapped == method_tag_map.end() ? 0
                                                           : mapped->second;
                order.push_back(entry);
            }
            consumer.class_method_order.emplace_back(merged.tag,
                                                     std::move(order));
        }
    }
    // 声明式模块/EPK 后置的 19B 声明桩属正常形态（用户 2026-12-02 确认），
    // 默认不计入 result.warnings，避免普通编译时 stderr/JSON 逐模块刷屏。
    // 仅排查该形态时设置 ECXX_MODULE_WARNINGS=1 恢复这条汇总警告；其它模块
    // 警告（文件大小/修改时间/未声明 TAG/库表外库等）不受影响。
    static const bool module_warnings_enabled = [] {
        const char* raw = std::getenv("ECXX_MODULE_WARNINGS");
        if (raw == nullptr) return false;
        std::string value(raw);
        for (char& ch : value) {
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        }
        return !value.empty() && value != "0" && value != "no" &&
               value != "false" && value != "off";
    }();
    if (bodyless_methods != 0 && module_warnings_enabled) {
        result.warnings.push_back(
            "模块 #" + std::to_string(module_index) + " 的 " +
            std::to_string(bodyless_methods) +
            " 个方法无实现体（19B 声明桩；声明式模块/EPK 后置）" +
            (bodyless_names.empty() ? std::string()
                                    : "：" + bodyless_names) +
            "，按空实现导入");
    }
    if (foreign_library_methods != 0) {
        result.warnings.push_back(
            "模块 #" + std::to_string(module_index) + " 有 " +
            std::to_string(foreign_library_methods) +
            " 个声明桩方法体引用了非 krnln 支持库命令，未填充（避免旧静态库"
            "的 CRT 依赖打断整工程链接；实现仍由 0x0C 模块在 ECL 侧提供）");
    }
    if (ambiguous_methods != 0) {
        result.warnings.push_back(
            "模块 #" + std::to_string(module_index) + " 有 " +
            std::to_string(ambiguous_methods) +
            " 个方法存在同名多候选声明桩（0x0C 记录区间内无法唯一定位），"
            "已跳过填充并保留原声明桩" +
            (ambiguous_method_names.empty() ? std::string()
                                            : "：" + ambiguous_method_names) +
            format_pairing_failures(pairing_failures));
    }
    if (ambiguous_assemblies != 0) {
        result.warnings.push_back(
            "模块 #" + std::to_string(module_index) + " 有 " +
            std::to_string(ambiguous_assemblies) +
            " 个类在消费者声明中有多个同名候选，未复用消费者程序集" +
            (ambiguous_assembly_names.empty()
                 ? std::string()
                 : "：" + ambiguous_assembly_names));
    }
    if (unmatched_stubs != 0) {
        result.warnings.push_back(
            "模块 #" + std::to_string(module_index) + " 有 " +
            std::to_string(unmatched_stubs) +
            " 个消费者声明桩在模块 .ec 中找不到同名公开方法（版本不一致/"
            "顺序不符），未填充" +
            (unmatched_stub_names.empty()
                 ? std::string()
                 : "：" + unmatched_stub_names));
    }
    if (!signature_mismatches.empty()) {
        // 同一桩可能被多个同名模块方法重复命中（类方法/平坦方法），按
        // 桩 TAG 去重；示例最多 3 个，避免逐方法刷屏。
        std::unordered_set<std::uint32_t> seen_stub_tags;
        std::size_t mismatch_stubs = 0;
        std::string mismatch_detail;
        for (const StubSignatureMismatch& mismatch : signature_mismatches) {
            if (!seen_stub_tags.insert(mismatch.stub_tag).second) continue;
            // 该桩已被本模块另一个同形参方法填充/占用时不报（否则会把
            // “另一个同名重载形参不符”误报成整桩未填充）。
            if (claimed.methods.find(mismatch.stub_index) !=
                claimed.methods.end()) {
                continue;
            }
            ++mismatch_stubs;
            if (mismatch_stubs > 3) continue;
            if (!mismatch_detail.empty()) mismatch_detail += "、";
            mismatch_detail += "「" + mismatch.name + "」声明 " +
                               std::to_string(mismatch.stub_params) +
                               " 参 vs 实现 " +
                               std::to_string(mismatch.module_params) +
                               " 参（桩 TAG 0x" + hex8(mismatch.stub_tag) +
                               "）";
        }
        if (mismatch_stubs != 0) {
            result.warnings.push_back(
                "模块 #" + std::to_string(module_index) + " 有 " +
                std::to_string(mismatch_stubs) +
                " 个消费者声明桩命中同名模块方法但形参个数不符（模块 .ec "
                "版本/接口不一致），未填充：" +
                mismatch_detail + (mismatch_stubs > 3 ? " 等" : ""));
        }
    }
    if (!type_mismatches.empty()) {
        // v1 仅诊断：形参个数一致但类型不同（模块升级类型漂移）。填充
        // 结果不变；示例最多 3 个，避免逐方法刷屏。
        std::unordered_set<std::uint32_t> seen_stub_tags;
        std::size_t mismatch_stubs = 0;
        std::string detail;
        for (const StubSignatureMismatch& mismatch : type_mismatches) {
            if (!mismatch.type_mismatch) continue;
            if (!seen_stub_tags.insert(mismatch.stub_tag).second) continue;
            ++mismatch_stubs;
            if (mismatch_stubs > 3) continue;
            if (!detail.empty()) detail += "、";
            detail += "「" + mismatch.name + "」第 " +
                      std::to_string(mismatch.param_index + 1) +
                      " 形参：声明 0x" + hex8(mismatch.stub_type) +
                      " vs 实现 0x" + hex8(mismatch.module_type) +
                      "（桩 TAG 0x" + hex8(mismatch.stub_tag) + "）";
        }
        if (mismatch_stubs != 0) {
            result.warnings.push_back(
                "模块 #" + std::to_string(module_index) + " 有 " +
                std::to_string(mismatch_stubs) +
                " 个消费者声明桩与同名模块方法形参个数一致但类型不同（仅"
                "提示，未改变填充）：" +
                detail + (mismatch_stubs > 3 ? " 等" : ""));
        }
    }
    if (clamped_dynamic_members != 0) {
        result.warnings.push_back(
            "模块 #" + std::to_string(module_index) + " 有 " +
            std::to_string(clamped_dynamic_members) +
            " 个类/类型成员是“动态结构数组”（维长 0，ECL 10019 拒绝重编译"
            "布局），已按长度 1 钳制以保证静态编译；运行期动态扩容行为不保证"
            "（ECXX_DYNAMIC_MEMBER_CLAMP=1 开发期回退）");
    }
    if (unmatched_class_members != 0) {
        result.warnings.push_back(
            "模块 #" + std::to_string(module_index) + " 复用的消费者类中有 " +
            std::to_string(unmatched_class_members) +
            " 个模块成员不在消费者类声明中，已按模块布局克隆并重映射成员"
            "引用 TAG");
    }
    if (unmatched_type_members != 0) {
        // R19：类型复用分支只按名映射已有成员，不克隆未匹配成员（与类
        // 分支不同）。文案必须说明“已忽略”，不能声称已克隆。
        result.warnings.push_back(
            "模块 #" + std::to_string(module_index) + " 复用的消费者类型中有 " +
            std::to_string(unmatched_type_members) +
            " 个模块成员不在消费者类型声明中，已忽略（未克隆成员与布局）");
    }

    // ---------- 类型 ----------
    for (const MergedType& type : types) {
        if (type.reuse_consumer) continue;
        ast::TypeDecl copy = *type.source;
        copy.tag = type.tag;
        copy.name = consumer.arena.strings.intern(type.name);
        copy.remark = map_string(string_map, type.source->remark);
        copy.members = type.members;
        remap_loc(copy.loc, string_map);
        consumer.types.push_back(copy);
    }

    // ---------- 常量 ----------
    for (const MergedConst& constant : consts) {
        // `继续公开`：记录消费者空间中的同名常量（复用的 @TAG 声明或新
        // 分配的 TAG），供 EPK/声明 `.ec` 按源 flags（2/18）再导出。
        if (constant.reexport) {
            result.reexport_const_tags.push_back(constant.tag);
            result.reexport_const_flags.push_back(constant.source_flags);
        }
        if (constant.reuse_consumer) continue;
        ast::ConstDecl copy = *constant.source;
        copy.tag = constant.tag;
        copy.name = consumer.arena.strings.intern(constant.name);
        copy.remark = map_string(string_map, constant.source->remark);
        copy.text = map_string(string_map, constant.source->text);
        // ECL 消费者 `.e`：从模块导入的有名常量统一 flags=4（导入标记），
        // 不再是源 `.ec` 的公开位 2/16（mod29src.e 1797 条全部=4）。
        // 隐藏名（模块内部化常量）保留源 flags，不标记为导入。
        if (constant.is_public) copy.flags = 4u;
        if (copy.bytes.count != 0) {
            const std::uint32_t begin =
                static_cast<std::uint32_t>(consumer.arena.blobs.size());
            const std::size_t index = copy.bytes.begin;
            const std::size_t count = copy.bytes.count;
            if (index <= module.arena.blobs.size() &&
                count <= module.arena.blobs.size() - index) {
                consumer.arena.blobs.insert(
                    consumer.arena.blobs.end(),
                    module.arena.blobs.begin() + index,
                    module.arena.blobs.begin() + index + count);
            }
            copy.bytes = {begin,
                          static_cast<std::uint32_t>(
                              consumer.arena.blobs.size()) -
                              begin};
        }
        if (copy.raw.count != 0) {
            const std::uint32_t begin =
                static_cast<std::uint32_t>(consumer.arena.blobs.size());
            const std::size_t index = copy.raw.begin;
            const std::size_t count = copy.raw.count;
            if (index <= module.arena.blobs.size() &&
                count <= module.arena.blobs.size() - index) {
                consumer.arena.blobs.insert(
                    consumer.arena.blobs.end(),
                    module.arena.blobs.begin() + index,
                    module.arena.blobs.begin() + index + count);
            }
            copy.raw = {begin,
                        static_cast<std::uint32_t>(
                            consumer.arena.blobs.size()) -
                            begin};
            // 原始常量块自带源 `.ec` 的 flags（公开位 2/16）；消费者 `.e`
            // 的导入常量必须是 flags=4，因此原位改写块头 `[u32 块长]
            // [u16 flags]` 的 flags（其余字节/值编码保持原样）。
            if (constant.is_public && copy.raw.count >= 6) {
                consumer.arena.blobs[begin + 4] = 4;
                consumer.arena.blobs[begin + 5] = 0;
            }
        }
        remap_loc(copy.loc, string_map);
        consumer.consts.push_back(copy);
    }

    // ---------- DLL ----------
    for (const MergedDll& dll : dlls) {
        if (dll.reuse_consumer) continue;
        ast::DllDecl copy = *dll.source;
        copy.tag = dll.tag;
        copy.name = consumer.arena.strings.intern(dll.name);
        copy.remark = map_string(string_map, dll.source->remark);
        copy.dll_name = map_string(string_map, dll.source->dll_name);
        copy.func_name = map_string(string_map, dll.source->func_name);
        copy.params = dll.params;
        remap_type_code(copy.ret_type, type_map);
        remap_type_library(copy.ret_type, lib_map, module_lib_map);
        remap_loc(copy.loc, string_map);
        consumer.dlls.push_back(copy);
    }

    // 公开声明符号（t2e 非严格裁剪用）：只记录会进入 ECL 消费者 `.e`
    // 的接口符号。私有方法/类/类型/常量/DLL/全局、模块窗口程序集与
    // 20B 声明桩之外的实现都不登记。
    {
        ModuleDeclarationSymbols declarations;
        std::unordered_set<std::uint32_t> public_owners;
        public_owners.reserve(stub_assemblies.size() * 2 + 1);
        for (const MergedMethod& method : methods) {
            if (!method.is_public || method.fill_existing) continue;
            if (method.source == nullptr) continue;
            if (ast::string_at(module, method.source->name).empty()) continue;
            declarations.methods.push_back(method.tag);
            if (method.owner != 0) {
                public_owners.insert(method.owner);
            } else {
                declarations.flat_assembly = method_assembly_tag;
            }
        }
        std::unordered_set<std::uint32_t> window_assemblies;
        for (const MergedAssembly& assembly : stub_assemblies) {
            if (assembly.skip || assembly.reuse_consumer) continue;
            const std::uint32_t space = assembly.source->tag >> 24;
            if (space == 0x19u) {
                // 模块窗口程序集属于公开资源：窗口/控件/事件方法必须随
                // 消费者 `.e` 保留（不做方法声明桩裁剪）。
                declarations.windows.push_back(assembly.tag);
                window_assemblies.insert(assembly.tag);
                continue;
            }
            if (space != 0x49u) continue;
            if (public_owners.find(assembly.tag) == public_owners.end()) {
                continue;
            }
            // 模块内部类（`.ec` 程序段未存类名，导入时被赋 `__ecmod*` 隐藏
            // 名）不是公开接口；其公开方法在 prune_module_implementations
            // 中按目标类/平坦程序集重新归属，不保留隐藏类程序集。
            if (ast::string_at(module, assembly.source->name).empty()) {
                continue;
            }
            declarations.classes.push_back(assembly.tag);
        }
        // 窗口事件方法（通常不是 attr&8 公开方法）也要写进 0x0C 方法区间，
        // 否则消费者 `.e` 重新导入时无法按记录定位/复用窗口方法。
        for (const MergedMethod& method : methods) {
            if (method.fill_existing || method.source == nullptr) continue;
            if (window_assemblies.find(method.owner) ==
                window_assemblies.end()) {
                continue;
            }
            // 窗口私有/未命名方法也保留（隐藏名），TAG 必须进入方法区间，
            // 否则 check/exe 重新导入时无法跳过/复用其实现体。
            declarations.methods.push_back(method.tag);
        }
        std::sort(declarations.methods.begin(), declarations.methods.end());
        declarations.methods.erase(
            std::unique(declarations.methods.begin(),
                        declarations.methods.end()),
            declarations.methods.end());
        for (const MergedType& type : types) {
            if (!type.is_public || type.reuse_consumer) continue;
            if (type.name.empty()) continue;
            declarations.types.push_back(type.tag);
        }
        for (const MergedConst& constant : consts) {
            if (!constant.is_public || constant.reuse_consumer) continue;
            declarations.consts.push_back(constant.tag);
        }
        for (const MergedDll& dll : dlls) {
            if (!dll.is_public || dll.reuse_consumer) continue;
            if (dll.name.empty()) continue;
            declarations.dlls.push_back(dll.tag);
        }
        for (const MergedGlobal& global : globals) {
            if (!global.is_public || global.reuse_consumer) continue;
            if (global.name.empty()) continue;
            declarations.globals.push_back(global.tag);
        }
        result.module_declarations.push_back(std::move(declarations));
    }

    // 成功合并：记录本模块的 TAG 空间区间。若中途失败，调用方会丢弃整个
    // ModuleImportResult，因此这里只在成功路径 push 即可保持与
    // module_paths/names 的平行关系（它们在进入本函数前已追加）。
    std::vector<ModuleTagSpace> spaces = allocator.take_module_spaces();
    result.module_spaces.push_back(std::move(spaces));
    const double merge_total_ms = stage_ms(merge_clock, StageClock::now());
    if (split_timings != nullptr) {
        split_timings->merge_methods_ms += mark_methods;
        split_timings->merge_windows_ms += mark_windows - mark_methods;
        split_timings->merge_consts_ms += mark_decls - mark_windows;
        split_timings->merge_clone_ms += mark_clone - mark_decls;
        split_timings->merge_other_ms += merge_total_ms - mark_clone;
    }
    if (stage_trace_enabled()) {
        std::fprintf(stderr,
                     "stage-trace: module#%zu merge-split "
                     "methods=%.1f[loop=%.1f private=%.1f] "
                     "windows=%.1f prune=%.1f "
                     "consts=%.1f "
                     "clone=%.1f[vartags=%.1f body=%.1f] "
                     "emit=%.1f total=%.1f\n",
                     module_index, mark_methods, mark_method_loop,
                     mark_methods - mark_method_loop,
                     mark_windows - mark_methods, mark_prune - mark_windows,
                     mark_decls - mark_windows,
                     mark_clone - mark_decls, mark_undeclared - mark_decls,
                     mark_clone - mark_undeclared, merge_total_ms - mark_clone,
                     merge_total_ms);
    }
    return {};
}



// 消费者在本次导入前实际持有的全部 TAG（方法/变量/类型/常量/DLL/程序集/
// 窗口 + 引用）。导入模块的旧 TAG 与它没有任何交集时，模块合并后的方法
// 既不会被消费者按 TAG 引用，也不会成为可达根（导入 TAG 会被清 0x8），
// 因此整份模块 AST 克隆/合并都可以安全跳过：不改变产物语义，只避免把
// 数万条不可达模块方法体灌进消费者 arena（client 工程正是这种情况，
// 30 个 0x0C 模块的 TAG 空间与 `.ec` 内部 TAG 完全不重叠）。
std::unordered_set<std::uint32_t> collect_consumer_tags(
    const ast::Program& consumer) {
    std::unordered_set<std::uint32_t> tags;
    tags.reserve(consumer.arena.refs.size() + consumer.methods.size() * 2 +
                 consumer.vars.size());
    const auto add = [&tags](std::uint32_t tag) {
        // 0xFFFFFFFF 是类程序集“无基类”哨兵，不是真实符号 TAG。
        if (tag != 0 && tag != 0xFFFFFFFFu) tags.insert(tag);
    };
    // 只收集“可能指向模块符号”的 TAG：lib=0xFFFE/Module 引用、成员引用，
    // 以及可能保存模块类/类型 TAG 的类型码。消费者自身方法/变量的 TAG
    // 不参与（不同模块复用同一数字区间是正常的，不能据此判定相关）。
    for (const ast::Ref& ref : consumer.arena.refs) {
        if (ref.lib != 0xFFFEu && ref.kind != ast::RefKind::Module &&
            ref.kind != ast::RefKind::Member) {
            continue;
        }
        add(ref.tag);
    }
    for (const ast::Method& method : consumer.methods) {
        add(method.ret_type & ~0x20000000u);
    }
    for (const ast::VarDecl& var : consumer.vars) {
        add(var.type & ~0x20000000u);
    }
    for (const ast::DllDecl& dll : consumer.dlls) {
        add(dll.ret_type & ~0x20000000u);
    }
    for (const ast::Expr& expr : consumer.arena.exprs) add(expr.u32a);
    for (const ast::Assembly& assembly : consumer.assemblies) {
        add(assembly.base);
    }
    return tags;
}


// R15-5/D1：消费者可能引用模块声明的全部 TAG/名字（不限 lib=0xFFFE）。
// 声明裁剪在 import 阶段丢弃未被活代码引用的模块常量/类型/DLL/全局时，
// 这里是消费者侧的保守闭包：任何消费者引用/类型码/声明类型都算引用。
std::unordered_set<std::uint32_t> collect_consumer_symbol_tags(
    const ast::Program& consumer) {
    std::unordered_set<std::uint32_t> tags;
    tags.reserve(consumer.arena.refs.size() + consumer.arena.exprs.size() +
                 consumer.vars.size() * 2 + 64);
    const auto add = [&tags](std::uint32_t tag) {
        if (tag != 0 && tag != 0xFFFFFFFFu) tags.insert(tag);
    };
    for (const ast::Ref& ref : consumer.arena.refs) add(ref.tag);
    for (const ast::Expr& expr : consumer.arena.exprs) {
        add(expr.u32a);
        add(expr.u32c);
    }
    for (const ast::VarDecl& var : consumer.vars) {
        add(var.type & ~0x20000000u);
    }
    for (const ast::Method& method : consumer.methods) {
        add(method.ret_type & ~0x20000000u);
    }
    for (const ast::DllDecl& dll : consumer.dlls) {
        add(dll.ret_type & ~0x20000000u);
    }
    for (const ast::Assembly& assembly : consumer.assemblies) {
        add(assembly.base);
    }
    return tags;
}


std::unordered_set<std::string> collect_consumer_symbol_names(
    const ast::Program& consumer) {
    std::unordered_set<std::string> names;
    for (const ast::Ref& ref : consumer.arena.refs) {
        if (ref.name == 0) continue;
        if (ref.tag != 0 && ref.symbol_named == 0) continue;
        const std::string_view name = ast::string_at(consumer, ref.name);
        if (!name.empty()) names.emplace(name);
    }
    return names;
}


common::Status merge_module_declarations(
    ast::Program& consumer, const ast::Program& module,
    std::size_t module_index, TagAllocator& allocator,
    std::unordered_map<std::string, std::uint32_t>& consumer_const_by_name,
    std::unordered_map<std::string, std::uint32_t>& consumer_type_by_name,
    std::unordered_map<std::string, std::uint32_t>& consumer_dll_by_name,
    const ConsumerLibrarySet& consumer_libs, bool continue_public,
    const std::unordered_set<std::uint32_t>& public_class_tags,
    const std::vector<model::ModuleSpace>& module_imported_ranges,
    ModuleImportResult& result) {
    allocator.begin_module_tracking();
    const auto preserve_tag = [&result](std::uint32_t tag) {
        if (tag != 0) result.preserved_tags.push_back(tag);
    };
    const auto map_old = [&result](std::uint32_t old_tag,
                                   std::uint32_t new_tag,
                                   ast::RefKind kind) {
        if (old_tag != 0) add_module_mapping(result, old_tag, new_tag, kind);
    };
    // `.ec` 自身的 0x0C 依赖区间：落在这些区间里的符号属于模块内部导入
    // 的嵌套依赖，不是本模块导出的公开接口（ec-info 默认口径同样排除）。
    // 不过滤会把嵌套依赖的公开方法当成模块接口重复写出（例如
    // `自定义信息框模块.ec`：117 个平坦公开方法里只有 7 个是本模块导出）。
    const auto is_imported_range = [&module_imported_ranges](
                                       std::uint32_t tag) {
        for (const model::ModuleSpace& space : module_imported_ranges) {
            if (model::module_range_contains(space.tag, space.count, tag)) {
                return true;
            }
        }
        return false;
    };

    // 字符串/库表映射（与完整导入同口径）。
    std::vector<StringId> string_map(module.arena.strings.size() + 1, 0);
    const auto intern = [&consumer, &module, &string_map](StringId id) {
        if (id == 0 || id >= string_map.size()) return StringId{0};
        if (string_map[id] == 0) {
            string_map[id] =
                consumer.arena.strings.intern(ast::string_at(module, id));
        }
        return string_map[id];
    };
    std::vector<std::uint16_t> lib_map(module.libraries.size(), 0);
    const std::vector<std::uint16_t> module_lib_map(
        module.libraries.size(), ast::kNoModuleLibrary);
    for (std::size_t i = 0; i < module.libraries.size(); ++i) {
        const StringId mapped = intern(module.libraries[i]);
        const std::string lib_name(
            ast::string_at(module, module.libraries[i]));
        // 短名（快照索引）→ GUID（同 GUID 换短名）→ 逐项扫描兜底/追加。
        std::size_t at = consumer_libs.lookup_index(lib_name, {});
        if (at == ConsumerLibrarySet::kNoIndex) {
            at = consumer.libraries.size();
            for (std::size_t j = 0; j < consumer.libraries.size(); ++j) {
                if (consumer.libraries[j] == mapped) {
                    at = j;
                    break;
                }
            }
        }
        if (at == consumer.libraries.size()) {
            std::string ambiguity;
            const std::size_t by_guid = consumer_libs.lookup_guid(
                module_library_guid(module, i), &ambiguity);
            if (!ambiguity.empty()) result.warnings.push_back(ambiguity);
            if (by_guid != ConsumerLibrarySet::kNoIndex) at = by_guid;
        }
        if (at == consumer.libraries.size() && mapped != 0) {
            consumer.libraries.push_back(mapped);
        }
        lib_map[i] = at < 0xFFFEu ? static_cast<std::uint16_t>(at)
                                  : static_cast<std::uint16_t>(0xFFFEu);
    }

    // ---- 类程序集 / 类型 TAG 先定型（签名类型码依赖） ----
    // 只导入模块真正导出的公开类（`.ec` 的 0x0B action=1 记录）。模块内部
    // 私有类（含其公开方法）不属于 `.ec` 公开接口，ECL 消费者/模块源 `.e`
    // 不会为它们写声明桩；导入会让 t2e 产物方法数翻倍并让 IDE 工程树膨胀。
    std::unordered_map<std::uint32_t, std::uint32_t> type_map;
    std::vector<DeclClassAssembly> classes;
    classes.reserve(module.assemblies.size());
    for (const ast::Assembly& assembly : module.assemblies) {
        if ((assembly.tag >> 24) != 0x49u) continue;
        // 只导入 0x0B action=1 明确导出的公开类；模块无 0x0B 或没有公开
        // 类时只保留平坦公开方法（与 ECL 模块源 `.e` 的 0x0C 区间一致）。
        if (public_class_tags.find(assembly.tag) ==
            public_class_tags.end()) {
            continue;
        }
        if (is_imported_range(assembly.tag)) continue;
        DeclClassAssembly entry;
        entry.source = &assembly;
        entry.tag = allocator.allocate(0x49u);
        entry.base_source = assembly.base;
        preserve_tag(entry.tag);
        type_map[assembly.tag] = entry.tag;
        map_old(assembly.tag, entry.tag, ast::RefKind::Type);
        classes.push_back(entry);
    }
    for (DeclClassAssembly& entry : classes) {
        if (entry.base_source == 0 ||
            entry.base_source == 0xFFFFFFFFu) {
            entry.base = 0xFFFFFFFFu;
            continue;
        }
        const auto found = type_map.find(entry.base_source);
        entry.base = found == type_map.end() ? 0xFFFFFFFFu : found->second;
    }
    std::vector<DeclType> types;
    types.reserve(module.types.size());
    for (const ast::TypeDecl& type : module.types) {
        // 只导入公开数据类型（`.ec` 导出接口）。模块私有类型不在 ECL
        // 消费者/模块源 `.e` 的 0x0C 区间里，写出去会让 t2e 产物类型数
        // 膨胀（原始 main_fix.e：117 个导入类型，全部为公开类型）。
        if (!model::type_is_public(type.flag)) continue;
        if (is_imported_range(type.tag)) continue;
        DeclType entry;
        entry.source = &type;
        const std::string name(ast::string_at(module, type.name));
        const auto existing = name.empty()
                                  ? consumer_type_by_name.end()
                                  : consumer_type_by_name.find(name);
        if (existing != consumer_type_by_name.end()) {
            // 工程/先前模块已有同名类型：签名类型码统一指向已有声明，
            // 不再追加（ECL 的 DECL_DUPLICATE 与布局歧义都来自重复声明）。
            entry.tag = existing->second;
            entry.reuse_consumer = true;
            type_map[type.tag] = entry.tag;
            map_old(type.tag, entry.tag, ast::RefKind::Type);
            // B124：同一类型被消费者已有声明复用时，模块旧 TAG 与声明
            // TAG 在检查期必须视为同一数据类型（沿别名归一）。
            if (type.tag != entry.tag) {
                consumer.type_code_aliases.emplace_back(type.tag, entry.tag);
            }
            types.push_back(entry);
            continue;
        }
        entry.tag = allocator.allocate(0x41u);
        entry.visible = model::type_is_public(type.flag) && !name.empty();
        preserve_tag(entry.tag);
        type_map[type.tag] = entry.tag;
        map_old(type.tag, entry.tag, ast::RefKind::Type);
        if (!name.empty()) consumer_type_by_name.emplace(name, entry.tag);
        if (entry.visible) ++result.stats.public_types;
        types.push_back(entry);
    }

    // 变量克隆（成员/参数/全局/DLL 参数共用）。类型码在 type_map 定型后
    // 才能正确重映射；调用点保证本函数只在 TAG 分配完类/类型后使用。
    const auto clone_decl_var = [&](const ast::VarDecl& source,
                                    std::uint32_t space) {
        ast::VarDecl copy = source;
        copy.tag = allocator.allocate(space);
        preserve_tag(copy.tag);
        copy.name = intern(source.name);
        copy.remark = intern(source.remark);
        remap_type_code(copy.type, type_map);
        remap_type_library(copy.type, lib_map, module_lib_map);
        if (copy.dim_lens.count != 0) {
            const std::uint32_t begin = static_cast<std::uint32_t>(
                consumer.arena.dim_lens.size());
            for (std::uint32_t i = 0; i < copy.dim_lens.count; ++i) {
                const std::size_t index = source.dim_lens.begin + i;
                if (index < module.arena.dim_lens.size()) {
                    consumer.arena.dim_lens.push_back(
                        module.arena.dim_lens[index]);
                }
            }
            copy.dim_lens = {begin, static_cast<std::uint32_t>(
                                        consumer.arena.dim_lens.size()) -
                                        begin};
        }
        if (copy.extra_bytes.count != 0) {
            const std::size_t index = source.extra_bytes.begin;
            const std::size_t count = source.extra_bytes.count;
            const std::uint32_t begin =
                static_cast<std::uint32_t>(consumer.arena.blobs.size());
            if (index <= module.arena.blobs.size() &&
                count <= module.arena.blobs.size() - index) {
                consumer.arena.blobs.insert(
                    consumer.arena.blobs.end(),
                    module.arena.blobs.begin() + index,
                    module.arena.blobs.begin() + index + count);
            }
            copy.extra_bytes = {begin, static_cast<std::uint32_t>(
                                           consumer.arena.blobs.size()) -
                                           begin};
        }
        // 声明来自依赖模块，不把模块源文件名写进本工程 `.e`。
        copy.loc = {};
        consumer.vars.push_back(copy);
        return copy.tag;
    };

    // ---- 类成员 / 类型成员 ----
    for (DeclClassAssembly& entry : classes) {
        const ast::Assembly& source = *entry.source;
        entry.member_begin = consumer.vars.size();
        entry.member_count = source.members.count;
        for (std::uint32_t i = 0; i < source.members.count; ++i) {
            const std::size_t index = source.members.begin + i;
            if (index >= module.vars.size()) break;
            const ast::VarDecl& member = module.vars[index];
            const std::uint32_t tag = clone_decl_var(member, 0x15u);
            map_old(member.tag, tag, ast::RefKind::Member);
        }
        entry.member_count = static_cast<std::uint32_t>(
            consumer.vars.size() - entry.member_begin);
    }
    for (DeclType& entry : types) {
        if (entry.reuse_consumer) continue;
        const ast::TypeDecl& source = *entry.source;
        entry.member_begin = consumer.vars.size();
        for (std::uint32_t i = 0; i < source.members.count; ++i) {
            const std::size_t index = source.members.begin + i;
            if (index >= module.vars.size()) break;
            const ast::VarDecl& member = module.vars[index];
            const std::uint32_t tag = clone_decl_var(member, 0x35u);
            map_old(member.tag, tag, ast::RefKind::Member);
        }
        entry.member_count = static_cast<std::uint32_t>(
            consumer.vars.size() - entry.member_begin);
    }

    // ---- 方法声明桩 ----
    // 只写公开方法（attr&0x8）。类/窗口程序集的私有方法、事件方法、构造/
    // 析构均不写入：ECL 模块源 `.e` 的 0x0C 区间同样只覆盖导出命令。
    std::unordered_map<std::uint32_t, std::vector<const ast::Method*>>
        class_methods;
    class_methods.reserve(classes.size());
    // 类方法按 attr&0x8 视为公开：安装 `.ec` 的类方法 0x38 = 公开位，
    // 0x30 = 私有/构造析构。模块私有类的方法也一并声明（ECL 模块源的
    // 0x0C 区间只记导出符号，但本工程源码引用的类方法必须先能按名绑定；
    // 声明桩不携带实现体，体积/耗时可控）。
    std::vector<const ast::Method*> flat_methods;
    // 公开类的继承闭包：ECL 把基类的公开方法按名（子类覆盖）重新归属到
    // 派生类，并在 `.e` 里为派生类写全部（含继承）公开方法桩。只写
    // 物理 owner 会让 `派生类.继承方法` 在 ECL 名称连接报错误(36)。
    std::unordered_map<std::uint32_t, const ast::Assembly*> assembly_by_tag;
    assembly_by_tag.reserve(module.assemblies.size() * 2 + 1);
    for (const ast::Assembly& assembly : module.assemblies) {
        assembly_by_tag.emplace(assembly.tag, &assembly);
    }
    std::unordered_map<std::uint32_t, std::vector<const ast::Method*>>
        methods_by_owner;
    methods_by_owner.reserve(classes.size() * 2 + 1);
    for (const ast::Method& method : module.methods) {
        if (!model::method_is_public(method.attr)) continue;
        // 嵌套依赖（`.ec` 自身 0x0C 区间）的公开方法不是本模块导出接口。
        if (is_imported_range(method.tag)) continue;
        const std::uint32_t space = method.owner >> 24;
        if (space == 0x49u) {
            methods_by_owner[method.owner].push_back(&method);
        } else if (space == 0x19u) {
            continue;  // 模块窗口/事件方法不进入声明接口
        } else {
            flat_methods.push_back(&method);
        }
    }
    for (const DeclClassAssembly& entry : classes) {
        std::unordered_set<std::uint32_t> visited;
        std::unordered_set<std::string> seen_names;
        std::uint32_t current = entry.source->tag;
        auto& target = class_methods[entry.source->tag];
        while (current != 0 && current != 0xFFFFFFFFu &&
               visited.insert(current).second) {
            const auto found = methods_by_owner.find(current);
            if (found != methods_by_owner.end()) {
                for (const ast::Method* method : found->second) {
                    const std::string name(
                        ast::string_at(module, method->name));
                    // 子类同名方法覆盖祖先方法（不重复声明）。
                    if (!name.empty() && !seen_names.insert(name).second) {
                        continue;
                    }
                    target.push_back(method);
                }
            }
            const auto assembly = assembly_by_tag.find(current);
            if (assembly == assembly_by_tag.end()) break;
            current = assembly->second->base;
        }
    }
    const auto emit_decl_method = [&](const ast::Method& source,
                                      std::uint32_t owner) {
        ast::Method copy;
        copy.tag = allocator.allocate(0x04u);
        preserve_tag(copy.tag);
        copy.owner = owner;
        copy.name = intern(source.name);
        copy.remark = intern(source.remark);
        copy.attr = (source.attr & 0x8u) | 0x80u;
        copy.ret_type = source.ret_type;
        remap_type_code(copy.ret_type, type_map);
        remap_type_library(copy.ret_type, lib_map, module_lib_map);
        copy.params.begin = static_cast<std::uint32_t>(consumer.vars.size());
        copy.params.count = source.params.count;
        for (std::uint32_t i = 0; i < source.params.count; ++i) {
            const std::size_t index = source.params.begin + i;
            if (index >= module.vars.size()) break;
            clone_decl_var(module.vars[index], 0x25u);
        }
        copy.params.count = static_cast<std::uint32_t>(
            consumer.vars.size() - copy.params.begin);
        copy.locals = {static_cast<std::uint32_t>(consumer.vars.size()), 0};
        copy.loc = {};
        copy.extra = {};
        copy.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
        // 19B 空桩：Block 包一条 Empty（6A 00 00000000 FFFF 0000
        // 00000000 36 01），emit_e 按 FromTxt 生成标准声明体。
        ast::Stmt empty;
        empty.kind = ast::StmtKind::Empty;
        empty.kids = {0, 0};
        empty.offset = 0;
        consumer.arena.stmts.push_back(empty);
        const ast::StmtId empty_id =
            static_cast<ast::StmtId>(consumer.arena.stmts.size());
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        block.offset = 0;
        block.kids.begin =
            static_cast<std::uint32_t>(consumer.arena.stmt_children.size());
        block.kids.count = 1;
        consumer.arena.stmt_children.push_back(empty_id);
        consumer.arena.stmts.push_back(block);
        copy.body = static_cast<ast::StmtId>(consumer.arena.stmts.size());
        consumer.methods.push_back(copy);
        result.merged_method_tags.push_back(copy.tag);
        ++result.stats.public_methods;
        return copy.tag;
    };

    std::size_t declared_methods = 0;
    for (const DeclClassAssembly& entry : classes) {
        const auto found = class_methods.find(entry.source->tag);
        if (found == class_methods.end()) continue;
        const std::uint32_t begin =
            static_cast<std::uint32_t>(consumer.methods.size());
        for (const ast::Method* method : found->second) {
            const std::uint32_t tag = emit_decl_method(*method, entry.tag);
            map_old(method->tag, tag, ast::RefKind::Method);
            ++declared_methods;
        }
        ast::Assembly assembly;
        assembly.tag = entry.tag;
        assembly.attr = entry.source->attr;
        assembly.base = entry.base;
        assembly.name = intern(entry.source->name);
        assembly.remark = intern(entry.source->remark);
        assembly.members = {static_cast<std::uint32_t>(entry.member_begin),
                            entry.member_count};
        assembly.methods = {
            begin, static_cast<std::uint32_t>(consumer.methods.size()) - begin};
        assembly.loc = {};
        consumer.assemblies.push_back(assembly);
    }
    if (!flat_methods.empty()) {
        const std::uint32_t assembly_tag = allocator.allocate(0x09u);
        preserve_tag(assembly_tag);
        const std::uint32_t begin =
            static_cast<std::uint32_t>(consumer.methods.size());
        for (const ast::Method* method : flat_methods) {
            const std::uint32_t tag =
                emit_decl_method(*method, assembly_tag);
            map_old(method->tag, tag, ast::RefKind::Method);
            ++declared_methods;
        }
        ast::Assembly assembly;
        assembly.tag = assembly_tag;
        assembly.attr = 0;
        assembly.base = 0;
        assembly.name = consumer.arena.strings.intern(
            hidden_name(module_index, "asm", assembly_tag));
        assembly.members = {0, 0};
        assembly.methods = {
            begin, static_cast<std::uint32_t>(consumer.methods.size()) - begin};
        consumer.assemblies.push_back(assembly);
    }
    result.stats.merged_methods += declared_methods;
    result.stats.declaration_methods += declared_methods;

    // ---- 类型声明 ----
    for (const DeclType& entry : types) {
        if (entry.reuse_consumer) continue;
        ast::TypeDecl copy = *entry.source;
        copy.tag = entry.tag;
        copy.name = entry.visible
                        ? intern(entry.source->name)
                        : consumer.arena.strings.intern(
                              hidden_name(module_index, "t",
                                          entry.source->tag));
        copy.remark = intern(entry.source->remark);
        copy.members = {static_cast<std::uint32_t>(entry.member_begin),
                        entry.member_count};
        copy.loc = {};
        consumer.types.push_back(copy);
    }

    // ---- 常量（按名去重） ----
    for (const ast::ConstDecl& source : module.consts) {
        const std::string name(ast::string_at(module, source.name));
        if (name.empty()) continue;  // 匿名常量不是模块接口
        // 只导入公开常量（`.ec` 导出接口）。模块私有常量不以具名形式
        // 进入消费者 `.e`（原始 main_fix.e 的 0x18 区间只覆盖公开常量）。
        if (!model::constant_is_public(source.flags)) continue;
        if (is_imported_range(source.tag)) continue;
        // `继续公开`：公开常量在模块 `.ec` 中按源 flags（2/18）再导出；
        // 消费者 `.e` 里仍写 flags=4（导入标记）。
        const bool reexport =
            continue_public && model::constant_is_public(source.flags);
        const auto existing = consumer_const_by_name.find(name);
        if (existing != consumer_const_by_name.end()) {
            // 工程内已有同名常量：复用它的 TAG，不再追加声明（消除
            // DECL_DUPLICATE；模块内部引用/消费者按名引用都指向同一符号）。
            map_old(source.tag, existing->second, ast::RefKind::Constant);
            if (reexport) {
                result.reexport_const_tags.push_back(existing->second);
                result.reexport_const_flags.push_back(source.flags);
            }
            continue;
        }
        const std::uint32_t space =
            (source.tag >> 24) == 0x28u ? 0x28u : 0x18u;
        ast::ConstDecl copy = source;
        copy.tag = allocator.allocate(space);
        preserve_tag(copy.tag);
        copy.name = intern(source.name);
        copy.remark = intern(source.remark);
        copy.text = intern(source.text);
        copy.flags = 4u;  // 消费者 `.e`：导入常量标记（非公开导出）
        if (reexport) {
            result.reexport_const_tags.push_back(copy.tag);
            result.reexport_const_flags.push_back(source.flags);
        }
        if (copy.bytes.count != 0) {
            const std::size_t index = source.bytes.begin;
            const std::size_t count = source.bytes.count;
            const std::uint32_t begin =
                static_cast<std::uint32_t>(consumer.arena.blobs.size());
            if (index <= module.arena.blobs.size() &&
                count <= module.arena.blobs.size() - index) {
                consumer.arena.blobs.insert(
                    consumer.arena.blobs.end(),
                    module.arena.blobs.begin() + index,
                    module.arena.blobs.begin() + index + count);
            }
            copy.bytes = {begin, static_cast<std::uint32_t>(
                                      consumer.arena.blobs.size()) -
                                      begin};
        }
        copy.raw = {0, 0};
        copy.loc = {};
        consumer.consts.push_back(copy);
        consumer_const_by_name.emplace(name, copy.tag);
        map_old(source.tag, copy.tag, ast::RefKind::Constant);
        ++result.stats.public_constants;
    }

    // ---- 全局变量 ----
    // 只导入公开全局（`.ec` 导出接口）。Program.globals 是单一连续区间：
    // 插到消费者已有全局区之后，并平移其后所有参数/局部/成员区间（与完整
    // 导入同一口径）。此处的 consumer.methods/types/dlls/assemblies 已含
    // 本模块刚写出的声明桩，平移必须覆盖它们。
    {
        // 工程/先前模块已有同名全局：复用其 TAG（消除 ECL 10134 重复全局
        // 名称），模块内部引用与消费者按名引用都指向同一符号。
        std::unordered_map<std::string, std::uint32_t> consumer_global_by_name;
        consumer_global_by_name.reserve(consumer.globals.count * 2 + 1);
        for (std::uint32_t i = 0; i < consumer.globals.count; ++i) {
            const ast::VarDecl& existing =
                consumer.vars[consumer.globals.begin + i];
            const std::string existing_name(
                ast::string_at(consumer, existing.name));
            if (!existing_name.empty()) {
                consumer_global_by_name.emplace(existing_name, existing.tag);
            }
        }
        std::vector<const ast::VarDecl*> public_globals;
        // 模块内同名重复全局（`.ec` 自身非法但 t2e 容错）：保留首个，
        // 其余的旧 TAG 映射到首个的新 TAG，写出后不产生 ECL 10134。
        std::unordered_map<std::string, std::uint32_t> module_global_first;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> duplicate_globals;
        for (std::uint32_t i = 0; i < module.globals.count; ++i) {
            const std::size_t index = module.globals.begin + i;
            if (index >= module.vars.size()) break;
            const ast::VarDecl& source = module.vars[index];
            if (!model::global_is_public(source.flags)) continue;
            if (is_imported_range(source.tag)) continue;
            const std::string name(ast::string_at(module, source.name));
            if (name.empty()) continue;
            if (const auto existing = consumer_global_by_name.find(name);
                existing != consumer_global_by_name.end()) {
                map_old(source.tag, existing->second, ast::RefKind::Variable);
                continue;
            }
            const auto [first, inserted] =
                module_global_first.emplace(name, source.tag);
            if (!inserted) {
                duplicate_globals.emplace_back(source.tag, first->second);
                continue;
            }
            public_globals.push_back(&source);
        }
        if (!public_globals.empty()) {
            const std::size_t insert_at =
                consumer.globals.count != 0
                    ? static_cast<std::size_t>(consumer.globals.begin) +
                          consumer.globals.count
                    : consumer.vars.size();
            const std::size_t added = public_globals.size();
            const auto shift = [insert_at, added](ast::Range& range) {
                if (range.count != 0 && range.begin >= insert_at) {
                    range.begin += static_cast<std::uint32_t>(added);
                }
            };
            for (ast::Method& method : consumer.methods) {
                shift(method.params);
                shift(method.locals);
            }
            for (ast::TypeDecl& type : consumer.types) shift(type.members);
            for (ast::DllDecl& dll : consumer.dlls) shift(dll.params);
            for (ast::Assembly& assembly : consumer.assemblies) {
                shift(assembly.members);
            }
            // 全局类型码需要 type_map 已定型（types 循环已运行）。
            std::vector<ast::VarDecl> cloned_globals;
            cloned_globals.reserve(added);
            std::unordered_map<std::uint32_t, std::uint32_t> global_old_to_new;
            global_old_to_new.reserve(added * 2 + 1);
            for (const ast::VarDecl* source : public_globals) {
                ast::VarDecl copy = *source;
                copy.tag = allocator.allocate(0x05u);
                preserve_tag(copy.tag);
                copy.name = intern(source->name);
                copy.remark = intern(source->remark);
                remap_type_code(copy.type, type_map);
                remap_type_library(copy.type, lib_map, module_lib_map);
                copy.loc = {};
                map_old(source->tag, copy.tag, ast::RefKind::Variable);
                global_old_to_new.emplace(source->tag, copy.tag);
                ++result.stats.public_globals;
                cloned_globals.push_back(std::move(copy));
            }
            for (const auto& [duplicate_tag, first_tag] : duplicate_globals) {
                if (const auto found = global_old_to_new.find(first_tag);
                    found != global_old_to_new.end()) {
                    map_old(duplicate_tag, found->second,
                            ast::RefKind::Variable);
                }
            }
            consumer.vars.insert(
                consumer.vars.begin() +
                    static_cast<std::ptrdiff_t>(insert_at),
                std::make_move_iterator(cloned_globals.begin()),
                std::make_move_iterator(cloned_globals.end()));
            if (consumer.globals.count == 0) {
                consumer.globals = {static_cast<std::uint32_t>(insert_at),
                                    static_cast<std::uint32_t>(added)};
            } else {
                consumer.globals.count += static_cast<std::uint32_t>(added);
            }
        }
    }

    // ---- DLL 命令 ----
    for (const ast::DllDecl& source : module.dlls) {
        if (!model::dll_is_public(source.flag)) continue;
        if (is_imported_range(source.tag)) continue;
        const std::string name(ast::string_at(module, source.name));
        if (name.empty()) continue;
        const auto existing = consumer_dll_by_name.find(name);
        if (existing != consumer_dll_by_name.end()) {
            map_old(source.tag, existing->second, ast::RefKind::Dll);
            continue;
        }
        ast::DllDecl copy = source;
        copy.tag = allocator.allocate(0x0Au);
        preserve_tag(copy.tag);
        copy.name = intern(source.name);
        copy.remark = intern(source.remark);
        copy.dll_name = intern(source.dll_name);
        copy.func_name = intern(source.func_name);
        remap_type_code(copy.ret_type, type_map);
        remap_type_library(copy.ret_type, lib_map, module_lib_map);
        copy.params.begin = static_cast<std::uint32_t>(consumer.vars.size());
        for (std::uint32_t i = 0; i < source.params.count; ++i) {
            const std::size_t index = source.params.begin + i;
            if (index >= module.vars.size()) break;
            clone_decl_var(module.vars[index], 0x25u);
        }
        copy.params.count = static_cast<std::uint32_t>(
            consumer.vars.size() - copy.params.begin);
        copy.loc = {};
        consumer.dlls.push_back(copy);
        consumer_dll_by_name.emplace(name, copy.tag);
        map_old(source.tag, copy.tag, ast::RefKind::Dll);
        ++result.stats.public_dlls;
    }

    // 保留命名空间唯一性：模块公开方法名与消费者已有声明重名时由 bind 的
    // DECL_DUPLICATE 报告（与 ECL 一致），这里不做隐式去重。
    // 声明模式本身已是“声明桩”产物，t2e 不需要再裁剪；追加空记录保持
    // module_declarations 与 module_paths/names 平行。
    result.module_declarations.emplace_back();
    result.module_spaces.push_back(allocator.take_module_spaces());
    return {};
}


common::Status merge_module_file(ast::Program& consumer,
                                 const std::string& path,
                                 std::size_t module_index,
                                 TagAllocator& allocator,
                                 const ConsumerDeclarations& declarations,
                                 const ModuleDeclRanges& decl_ranges,
                                 const ConsumerLibrarySet& consumer_libs,
                                 ClaimedDeclarations& claimed,
                                 const InlineSymbolIndex& inline_index,
                                 const ImportedTags& imported_tags,
                                 const std::unordered_set<std::uint32_t>&
                                     consumer_tags,
                                 const std::unordered_set<std::uint32_t>&
                                     consumer_symbol_tags,
                                 const std::unordered_set<std::string>&
                                     consumer_names,
                                 bool prune_disjoint_modules,
                                 bool declaration_only,
                                 std::unordered_map<std::string,
                                                    std::uint32_t>&
                                     consumer_const_by_name,
                                 std::unordered_map<std::string,
                                                    std::uint32_t>&
                                     consumer_type_by_name,
                                 std::unordered_map<std::string,
                                                    std::uint32_t>&
                                     consumer_dll_by_name,
                                 std::unordered_set<std::string>& hidden_seen,
                                 bool continue_public, bool* skipped_merge,
                                 bool lazy_allowed,
                                 ModuleImportResult& result,
                                 const ReleaseTrimTable* release_trim
,
                                 ImportSplitTimings* split_timings,
                                 bool shrink_allowed) {
    // 批 49：本模块全部耗时的归集（preload 为扣除已计量子阶段的残差）。
    ModuleSplitScope split_scope(split_timings);
    ast::Program module_ast;
    // R17-5b：发布版删除命令索引（module_ast 解析后填充）。
    ReleaseTrimLookup trim_lookup;
    std::vector<model::WindowHeader> module_windows;
    std::vector<model::EventRecord> module_events;
    model::WindowSet module_window_set;
    std::string name;
    // C18-7：模块初始化方法 TAG（0x300 支持库尾 tail[1]）。真实 `.ec`
    // 的 `_启动子程序` 名为空，只能由该字段识别（ECL 模块编译写入）。
    std::uint32_t module_startup_tag = 0;
    // 同名导出实现分组（`.ec` 程序段模型在块内释放，索引只保留标量
    // 元数据，不持有模型指针）。
    SameNamePairingIndex same_name_index;
    // 0x0D 外部易包方法映射（tag → EPK 名）；必须在容器释放前解析。
    std::unordered_map<std::uint32_t, std::string> epk_methods;
    // 模块真正导出的公开类（`.ec` 0x0B action=1）；声明模式只导入这些类。
    std::unordered_set<std::uint32_t> public_class_tags;
    // `.ec` 自身的 0x0C 依赖区间（嵌套导入），声明模式据此排除内部依赖。
    std::vector<model::ModuleSpace> module_imported_ranges;
    const bool trace = stage_trace_enabled();
    const auto trace_start = StageClock::now();
    double trace_container_ms = 0;
    double trace_model_ms = 0;
    double trace_parse_ms = 0;
    double trace_window_ms = 0;
    double trace_meta_ms = 0;
    // R15-9：本模块是否走惰性 body parse（决定 merge 循环是否跳过未解析
    // 方法、以及声明桩候选是否要求已解析）。
    bool lazy_body_active = false;
    // R15-10：body 闭包扫描产生的活性图，供 merge 的 M0/D1 复用。
    ModuleLiveGraph live_graph;
    ModuleLiveGraph* live_graph_ptr =
        lazy_graph_enabled() ? &live_graph : nullptr;
    // 本模块 `.ec` 自身 0x0C 记录声明的子模块 TAG 区间（内联声明）。
    TagRanges submodule_tag_ranges;
    {
        container::Container parsed;
        if (auto status = parsed.parse_file(path); !status.ok()) {
            return common::Status::failure(
                "error[EC_MODULE_INVALID]: 模块 " + path + ": " +
                status.to_string());
        }
        const auto trace_model_start = StageClock::now();
        trace_container_ms = stage_ms(trace_start, trace_model_start);
        const std::size_t program_index =
            find_segment(parsed, model::kProgramSegmentTypeTag);
        if (program_index == parsed.segment_count()) {
            return common::Status::failure(
                "error[EC_MODULE_INVALID]: 模块 " + path +
                " 缺少程序段 0x300");
        }
        auto program_model =
            model::ProgramSegment::parse(parsed.data(program_index));
        if (!program_model.ok()) {
            return common::Status::failure(
                "error[EC_MODULE_INVALID]: 模块 " + path + ": " +
                program_model.status().to_string());
        }
        module_startup_tag = program_model.value().library_tail[1];
        // 0x0D 易包信息段1：按程序段方法表顺序标记外部易包方法。静态编译
        // 下可达调用必须报 ECL 10148；格式不合法直接失败（不得当全 0）。
        const std::size_t epkg_index =
            find_segment(parsed, kEpkgSegmentTypeTag);
        if (epkg_index != parsed.segment_count()) {
            std::vector<std::uint32_t> method_tags;
            method_tags.reserve(program_model.value().methods.size());
            for (const model::Method& method : program_model.value().methods) {
                method_tags.push_back(method.tag);
            }
            if (auto status = parse_epk_method_map(
                    parsed.data(epkg_index), method_tags, epk_methods, path);
                !status.ok()) {
                return status;
            }
        }
        model::ResourceSegment resource_model;
        const model::ResourceSegment* resource = nullptr;
        const std::size_t resource_index =
            find_segment(parsed, model::kResourceSegmentTypeTag);
        if (resource_index != parsed.segment_count()) {
            auto resource_result =
                model::ResourceSegment::parse(parsed.data(resource_index));
            if (!resource_result.ok()) {
                return common::Status::failure(
                    "error[EC_MODULE_INVALID]: 模块 " + path +
                    ": 资源段解析失败: " +
                    resource_result.status().to_string());
            }
            resource_model = resource_result.take();
            resource = &resource_model;
        }
        const model::ModuleInfo module_info = model::parse_module_info(parsed);
        submodule_tag_ranges = build_submodule_tag_ranges(module_info);
        trace_model_ms = stage_ms(trace_model_start, StageClock::now());
        const auto trace_parse_start = StageClock::now();
        model::ModuleInfoScope scope(&module_info);
        // R15-5/P0：模块诊断从不被读取（模块解析缺口按 AST 的
        // TextCode/RawStmt 统计，见下方 module_parse_gaps），关闭诊断收集
        // 可省掉数万条 Diagnostic 构造。`ECXX_MODULE_DIAG=1` 恢复收集以便
        // 逐字对比诊断（不影响产物/退出码）。
        codec::ParseEOptions module_parse_options;
        module_parse_options.collect_diagnostics =
            std::getenv("ECXX_MODULE_DIAG") != nullptr;
        // R15-9：先只解析声明/方法头，再按活性闭包增量解析 body。
        lazy_body_active = lazy_allowed && lazy_body_parse_enabled() &&
                           declarations.ide_format &&
                           module_fill_enabled() && !declaration_only;
        module_parse_options.parse_bodies = !lazy_body_active;
        auto ast =
            codec::parse_e(program_model.value(), resource,
                           module_parse_options);
        if (!ast.ok()) {
            return common::Status::failure("模块 " + path + ": " +
                                           ast.status().to_string());
        }
        module_ast = ast.take();
        codegen::trace_peak_memory("module.parse_e");
        // R17-5b：发布版删除命令索引（debug/check/t2e 为 nullptr → 不裁剪，
        // 与 codegen 的 classify_release_trim 同口径）。lookup 存活到
        // collect_external_epk_calls，惰性图中的调用边已按 trim 后的树记录。
        trim_lookup = ReleaseTrimLookup(module_ast, release_trim);
        if (lazy_body_active &&
            !(prune_disjoint_modules &&
              !module_shares_consumer_tags(module_ast, consumer_tags))) {
            parse_lazy_module_bodies(
                module_ast, program_model.value(), resource, declarations,
                consumer_tags, consumer_symbol_tags, consumer_names,
                module_info.events, module_index, live_graph_ptr,
                release_trim != nullptr ? &trim_lookup : nullptr,
                module_startup_tag, split_timings);
        } else if (lazy_body_active) {
            // 整份模块将被跳过：body 不参与任何绑定/发射，无需解析。
            codec::parse_e_finish_bodies(module_ast);
        }
        // 同名多候选顺序配对：只统计导出实现（按方法表顺序）。声明模式
        // 不填充。
        if (!declaration_only) {
            same_name_index = build_same_name_pairing_index(module_ast);
        }
        codegen::trace_peak_memory("module.bodies");
        trace_parse_ms = stage_ms(trace_parse_start, StageClock::now());
        const auto trace_window_start = StageClock::now();
        // 窗口/控件/菜单条目本体（含扩展数据原始字节）随模型复制；
        // 解析失败时退回只合并窗口头（条目不写）。必须在移走窗口头之前
        // 完成 from_resource（它读取 resource_model.windows）。
        if (resource != nullptr && !resource_model.windows.empty()) {
            auto window_set = model::WindowSet::from_resource(
                resource_model, parsed.data(resource_index));
            if (window_set.ok()) {
                module_window_set = window_set.take();
            } else {
                result.warnings.push_back(
                    "模块 " + path + " 的窗口条目解析失败，仅合并窗口头: " +
                    window_set.status().to_string());
            }
        }
        // 窗口记录/事件表只保留轻量结构，容器与资源段本体随后释放。
        module_windows = std::move(resource_model.windows);
        module_events = module_info.events;
        // 模块真正导出的公开类 = `.ec` 0x0B 的 action=1 记录。
        public_class_tags.reserve(module_info.public_actions.size());
        for (const model::PublicAction& action : module_info.public_actions) {
            if (model::public_action_is_export(action.action)) {
                public_class_tags.insert(action.tag);
            }
        }
        module_imported_ranges.clear();
        for (const model::ModuleRecord& record :
             module_info.modules.modules) {
            module_imported_ranges.insert(module_imported_ranges.end(),
                                          record.spaces.begin(),
                                          record.spaces.end());
        }
        trace_window_ms = stage_ms(trace_window_start, StageClock::now());
        const auto trace_meta_start = StageClock::now();
        text::ProjectMeta meta = text::read_project_meta(parsed);
        name = meta.name;
        trace_meta_ms = stage_ms(trace_meta_start, StageClock::now());
    }
    // 批 49（P7）：模块容器/程序段模型已释放，body 解析不再写入；在 clone
    // 之前把 arena/声明向量的预估预留容量还给堆，避免“模块 AST 空隙 +
    // 消费者克隆”同时抬高导入期峰值。string_views（same_name_index）只
    // 指向字符串 interner，后者不参与 shrink。
    if (shrink_allowed) shrink_program_slack(module_ast);
    codegen::trace_peak_memory("module.shrink");
    if (stage_trace_enabled()) {
        // P7 证据：模块 arena 实际占用（仅 ECXX_MEM_TRACE 下输出，便于
        // 对照 shrink 前后的峰值构成）。
        if (std::getenv("ECXX_MEM_TRACE") != nullptr) {
            std::fprintf(stderr,
                         "mem-trace: module#%zu arena bytes=%.2fMB "
                         "stmts=%zu/%zu exprs=%zu/%zu refs=%zu/%zu "
                         "stmtc=%zu/%zu exprc=%zu/%zu blob=%zu/%zu\n",
                         module_index,
                         static_cast<double>(module_ast.arena.memory_bytes()) /
                             (1024.0 * 1024.0),
                         module_ast.arena.stmts.size(),
                         module_ast.arena.stmts.capacity(),
                         module_ast.arena.exprs.size(),
                         module_ast.arena.exprs.capacity(),
                         module_ast.arena.refs.size(),
                         module_ast.arena.refs.capacity(),
                         module_ast.arena.stmt_children.size(),
                         module_ast.arena.stmt_children.capacity(),
                         module_ast.arena.expr_children.size(),
                         module_ast.arena.expr_children.capacity(),
                         module_ast.arena.blobs.size(),
                         module_ast.arena.blobs.capacity());
        }
    }
    const auto trace_dump = [&](const char* outcome) {
        if (!trace) return;
        std::fprintf(
            stderr,
            "stage-trace: module#%zu %-7s parse=%.1fms model=%.1fms "
            "container=%.1fms window=%.1fms meta=%.1fms methods=%zu\n",
            module_index, outcome, trace_parse_ms, trace_model_ms,
            trace_container_ms, trace_window_ms, trace_meta_ms,
            module_ast.methods.size());
    };
    // 声明模式：不展开方法体/私有方法/模块窗口，只写公开声明桩。
    if (declaration_only) {
        result.module_names.push_back(name.empty() ? stem_of(path) : name);
        result.module_paths.push_back(path);
        // `module_spec_indices` 由 import_modules 外层循环按 module_paths
        // 增长统一追加（声明路径同样适用），这里不要重复 push。
        ++result.stats.modules;
        const auto status = merge_module_declarations(
            consumer, module_ast, module_index, allocator,
            consumer_const_by_name, consumer_type_by_name,
            consumer_dll_by_name, consumer_libs, continue_public,
            public_class_tags, module_imported_ranges, result);
        trace_dump(status.ok() ? "decl" : "failed");
        return status;
    }
    // 0x0D 外部易包调用边必须在默认裁剪之前扫描：client 默认配置会把
    // 电子口岸开放平台类整份跳过，若只在合并后的 AST 里查就永远看不到
    // “可达方法调用 EPK 方法”这条边。
    if (!epk_methods.empty()) {
        collect_external_epk_calls(module_ast, module_index,
                                   name.empty() ? stem_of(path) : name,
                                   epk_methods, declarations, decl_ranges,
                                   result,
                                   live_graph.active() ? &live_graph : nullptr,
                                   release_trim != nullptr ? &trim_lookup
                                                           : nullptr,
                                   &same_name_index);
    }
    // IDE 声明消费者：模块 TAG 与消费者持有的 TAG 完全无交集、且调用方已
    // 按 0x0C 记录区间判定“本模块没有任何消费者声明符号”时，合并结果必然
    // 不可达（见 collect_consumer_tags / module_declares_consumer_symbols
    // 注释），跳过整份 AST 克隆。真实 IDE 工程的模块 TAG 与消费者声明 TAG
    // 永不相等，但声明桩按名对应真实方法体，被声明区间覆盖的模块必须展开
    // （否则启动链仍是 19B 空桩）；这里只兜底“无声明且无 TAG 交集”的模块。
    if (prune_disjoint_modules &&
        !module_shares_consumer_tags(module_ast, consumer_tags)) {
        if (skipped_merge != nullptr) *skipped_merge = true;
        // 模块整体不可达，但其中的解析缺口（TextCode/RawStmt）仍要汇总，
        // 不能让“跳过合并”把不可达缺口报告静默吞掉。
        for (const ast::Stmt& stmt : module_ast.arena.stmts) {
            if (stmt.kind == ast::StmtKind::TextCode ||
                stmt.kind == ast::StmtKind::RawStmt) {
                ++result.skipped_parse_gaps;
            }
        }
        // B101：整份模块虽不合并，ECL 仍会在导入阶段做名称连接；模块
        // 类方法体的 10006/10008 仍必须上报（消费者致命）。
        for (ModuleNameLinkDiagnostic& diagnostic :
             check_module_name_link(module_ast)) {
            result.name_link_diagnostics.push_back(std::move(diagnostic));
        }
        trace_dump("pruned");
        return {};
    }
    // ECL 把模块窗口/控件/事件内联进消费者（OBJ 证据：eform 含模块窗口
    // 对象、typeinfos 带 GetInterface_window，见 remaining-codegen-abi.md
    // §2.3）。安全 UI 方法的 `载入(模块窗口)` 依赖这些窗口对象 TAG 的
    // old→new 映射，因此默认填充路径不再清空模块窗口表，统一走下面已有的
    // 0x400/0x0A 合并代码。ECXX_MODULE_FILL=0 的旧回退档保持不内联。
    if (!module_fill_enabled() && declarations.ide_format &&
        (!module_windows.empty() || !module_window_set.windows.empty() ||
         !module_events.empty())) {
        result.warnings.push_back(
            "模块 #" + std::to_string(module_index) + " 的 " +
            std::to_string(module_windows.size()) + " 个窗口 / " +
            std::to_string(module_events.size()) +
            " 个事件未合并（IDE 0x0C 消费者不内联模块 UI；需要模块窗口请"
            "改用 EPK/运行期加载）");
        module_windows.clear();
        module_window_set.windows.clear();
        module_events.clear();
    }
    // 容器/段模型已释放，再做 AST 合并以降低峰值内存。
    if (name.empty()) name = stem_of(path);
    // 消费者 .e 已内联该模块（0x0C 记录 + 完整实现体）时不得重复并入。
    if (skip_inlined_module(consumer, module_ast, path, name, module_index,
                            inline_index, imported_tags, epk_methods,
                            module_startup_tag, result)) {
        trace_dump("inlined");
        return {};
    }
    result.module_names.push_back(name);
    result.module_paths.push_back(path);
    ++result.stats.modules;

    // 已合并模块的解析缺口按模块汇总（不能被“绑定阶段只统计”掩盖）。
    // 口径与 skipped_parse_gaps 一致：整份模块 AST 里的 TextCode/RawStmt。
    {
        std::size_t parse_gaps = 0;
        for (const ast::Stmt& stmt : module_ast.arena.stmts) {
            if (stmt.kind == ast::StmtKind::TextCode ||
                stmt.kind == ast::StmtKind::RawStmt) {
                ++parse_gaps;
            }
        }
        if (parse_gaps != 0) {
            result.module_parse_gaps.push_back({name, parse_gaps});
        }
    }

    codegen::trace_peak_memory("module.merge_begin");
    const auto merge_status =
        merge_one_module(consumer, module_ast, module_window_set,
                         module_windows, module_events, module_index, name,
                         allocator, declarations, decl_ranges,
                         submodule_tag_ranges, consumer_libs, claimed,
                         epk_methods.empty() ? nullptr : &epk_methods,
                         hidden_seen, continue_public, consumer_tags,
                         consumer_symbol_tags, consumer_names, lazy_allowed,
                         lazy_body_active,
                         live_graph.active() ? &live_graph : nullptr,
                         &same_name_index, result, module_startup_tag,
                         split_timings);
    codegen::trace_peak_memory("module.merge_done");
    trace_dump(merge_status.ok() ? "merged" : "failed");
    return merge_status;
}



// 消费者声明里的类型码（类程序集 0x49 / 用户类型 0x41）指向模块旧 TAG 时，
// 统一重映射到合并后的 TAG。`Method.ret_type` / `DllDecl.ret_type` /
// `VarDecl.type`（含参数、局部、类型成员、固定数组成员）都在这张表里；
// 数组元素类型位 0x20000000 单独保留。`.e` 通路随后还会调用
// remap_module_refs，重复调用幂等；txt 通路只靠这里。
void remap_consumer_type_codes(ast::Program& consumer,
                               const ModuleImportResult& result) {
    std::unordered_map<std::uint32_t, std::uint32_t> type_tag_map;
    for (const ModuleTagMapping& mapping : result.tag_map) {
        if (mapping.old_tag == 0) continue;
        // A（B16-3）：跳过内联模块的映射不得改写消费者自己的类型码。
        if (!mapping.apply_to_consumer) continue;
        if (mapping.kind == ast::RefKind::Type ||
            (mapping.old_tag >> 24) == 0x41u ||
            (mapping.old_tag >> 24) == 0x49u) {
            type_tag_map[mapping.old_tag] = mapping.new_tag;
        }
    }
    if (type_tag_map.empty()) return;
    const auto remap_code = [&type_tag_map](std::uint32_t& code) {
        if (code == 0) return;
        const bool array = (code & 0x20000000u) != 0;
        const std::uint32_t bare = code & ~0x20000000u;
        if (bare == 0) return;
        const auto found = type_tag_map.find(bare);
        if (found == type_tag_map.end()) return;
        code = (found->second & ~0x20000000u) |
               (array ? 0x20000000u : 0u);
    };
    for (ast::VarDecl& var : consumer.vars) remap_code(var.type);
    for (ast::Method& method : consumer.methods) remap_code(method.ret_type);
    for (ast::DllDecl& dll : consumer.dlls) remap_code(dll.ret_type);
    for (ast::Assembly& assembly : consumer.assemblies) {
        remap_code(assembly.base);
    }
    // Expr.u32a 只在 Member 节点表示接收者类型码（Index 时是常量下标）。
    for (ast::Expr& expr : consumer.arena.exprs) {
        if (expr.kind == ast::ExprKind::Member) remap_code(expr.u32a);
    }
}


// 文本工程声明行 `指令 名, 类型, ...` 的第二个字段（类型名）。
std::string declared_type_name(std::string_view line) {
    const std::size_t first = line.find(',');
    if (first == std::string_view::npos) return {};
    std::size_t begin = first + 1;
    std::size_t end = line.find(',', begin);
    if (end == std::string_view::npos) end = line.size();
    std::string name = trim_ascii(line.substr(begin, end - begin));
    if (name.size() >= 2 && name.front() == '"' && name.back() == '"') {
        name = name.substr(1, name.size() - 2);
    }
    return name;
}


// 只处理导入前已有的消费者声明（导入的模块声明在克隆时已带新 TAG）。
// 类型/类名可能由多个模块同时公开：只有唯一候选才恢复；多候选保持 0
// 并汇总一条诊断，不按导入顺序静默取第一个。
void resolve_consumer_module_type_names(
    ast::Program& consumer, ModuleImportResult& result,
    std::size_t var_count, std::size_t method_count, std::size_t dll_count,
    std::string_view project_dir) {
    if (result.preserved_tags.empty()) return;
    const std::unordered_set<std::uint32_t> imported(
        result.preserved_tags.begin(), result.preserved_tags.end());
    std::unordered_map<std::string, std::vector<std::uint32_t>> by_name;
    for (const ast::TypeDecl& type : consumer.types) {
        if (imported.find(type.tag) == imported.end()) continue;
        std::string name(ast::string_at(consumer, type.name));
        if (!name.empty()) by_name[std::move(name)].push_back(type.tag);
    }
    for (const ast::Assembly& assembly : consumer.assemblies) {
        if ((assembly.tag >> 24) != 0x49u) continue;
        if (imported.find(assembly.tag) == imported.end()) continue;
        std::string name(ast::string_at(consumer, assembly.name));
        if (!name.empty()) by_name[std::move(name)].push_back(assembly.tag);
    }
    if (by_name.empty()) return;
    ProjectSourceLines lines(consumer, project_dir);
    std::size_t ambiguous = 0;
    std::string ambiguous_names;
    const auto recover = [&by_name, &lines, &ambiguous,
                          &ambiguous_names](std::uint32_t& type,
                                            const ast::SourceLoc& loc) {
        if (type != 0) return;
        const std::string line = lines.line(loc);
        if (line.empty()) return;
        const std::string name = declared_type_name(line);
        if (name.empty()) return;
        const auto found = by_name.find(name);
        if (found == by_name.end()) return;
        if (found->second.size() != 1) {
            ++ambiguous;
            if (ambiguous <= 8) {
                if (!ambiguous_names.empty()) ambiguous_names += "、";
                ambiguous_names += name;
            }
            return;
        }
        type = found->second.front();
    };
    const std::size_t vars = std::min(var_count, consumer.vars.size());
    for (std::size_t i = 0; i < vars; ++i) {
        recover(consumer.vars[i].type, consumer.vars[i].loc);
    }
    const std::size_t methods =
        std::min(method_count, consumer.methods.size());
    for (std::size_t i = 0; i < methods; ++i) {
        recover(consumer.methods[i].ret_type, consumer.methods[i].loc);
    }
    const std::size_t dlls = std::min(dll_count, consumer.dlls.size());
    for (std::size_t i = 0; i < dlls; ++i) {
        recover(consumer.dlls[i].ret_type, consumer.dlls[i].loc);
    }
    if (ambiguous != 0) {
        result.warnings.push_back(
            "模块类型名歧义：" + std::to_string(ambiguous) +
            " 处声明无法恢复类型码（多个模块类型/类同名" +
            (ambiguous_names.empty() ? "" : "：" + ambiguous_names) + "）");
    }
}


// 仅当方法区间与实际 owner 归属不一致时才需要重排（模块导入把方法追加到
// 已有程序集、或把隐式 self stub 挂回调用方类）。一致时保持原顺序，避免
// 文本工程/t2e 的既有方法顺序发生变化。
bool needs_assembly_method_normalization(const ast::Program& consumer) {
    if (consumer.methods.empty() || consumer.assemblies.empty()) return false;
    std::unordered_map<std::uint32_t, std::uint32_t> owned;
    owned.reserve(consumer.assemblies.size() * 2 + 1);
    for (const ast::Method& method : consumer.methods) {
        if (method.owner != 0) ++owned[method.owner];
    }
    std::unordered_set<std::uint32_t> seen_tags;
    seen_tags.reserve(consumer.assemblies.size() * 2 + 1);
    for (const ast::Assembly& assembly : consumer.assemblies) {
        // 重复程序集 TAG 是异常样本：不重排，保持原区间语义。
        if (!seen_tags.insert(assembly.tag).second) return false;
        const auto found = owned.find(assembly.tag);
        const std::uint32_t count =
            found == owned.end() ? 0u : found->second;
        if (count != assembly.methods.count) return true;
        // 区间内混入其他 owner 的方法同样需要重排。
        const std::uint64_t end =
            static_cast<std::uint64_t>(assembly.methods.begin) +
            assembly.methods.count;
        if (end > consumer.methods.size()) return true;
        for (std::uint32_t i = 0; i < assembly.methods.count; ++i) {
            if (consumer.methods[assembly.methods.begin + i].owner !=
                assembly.tag) {
                return true;
            }
        }
    }
    return false;
}


// `f().m(args)` 链式调用在 `.e` 字节码里的接收者是复合表达式（调用结果/
// 下标结果）时，ECL 把接收者放在实参表首位，expr_a 写 0x0500FFFE 占位变量。
// cli 的 normalize_chain_receiver_calls 只处理“目标是用户类方法”的情况；
// 模块方法体里的链式调用常以支持库成员命令为目标（或目标 TAG 悬空），
// 占位变量会原样进入 codegen，报 `unknown variable tag 0x0500FFFE`。
// 导入后对真正包含模块实现体的方法做同样提升：
//   - 链式成员调用（3A 21）的占位 base 表示隐式 self，直接清 0；
//   - 普通点号调用把首位实参提升为接收者（与 cli 归一化一致）。
// 结构变换只处理占位 TAG（expr_a/kids 指向 expr_children），不影响其他形状。
void promote_self_placeholder_receivers(
    ast::Program& program,
    const std::unordered_set<std::uint32_t>& imported_tags) {
    if (imported_tags.empty() || program.methods.empty()) return;
    const auto promote = [&program](ast::ExprId& receiver, Range& kids,
                                    std::uint32_t extra_index,
                                    std::uint32_t ref_index) {
        if (receiver == 0) return;
        const ast::Expr* receive = ast::expr_at(program, receiver);
        if (receive == nullptr ||
            receive->kind != ast::ExprKind::RefExpr) {
            return;
        }
        const ast::Ref* ref = ast::ref_at(program, receive->ref);
        if (ref == nullptr || ref->kind != ast::RefKind::Variable ||
            ref->tag != 0x0500FFFEu) {
            return;
        }
        // 链式成员调用（3A 21）的 base 就是接收者；占位 base 表示隐式
        // self（`get_X()` / `self.方法(args)`），kids 是真实实参，不能把
        // kids[0] 当接收者（会吞掉第一个实参）。零实参的 `f()` 同样要
        // 清掉占位，否则 codegen 报 unknown variable tag 0x0500FFFE。
        const ast::NodeExtra* extra = ast::extra_at(program, extra_index);
        const ast::Ref* call_ref = ast::ref_at(program, ref_index);
        const bool chain_member =
            extra != nullptr &&
            static_cast<ast::CallKind>(extra->call_kind) ==
                ast::CallKind::ChainMember;
        // 只有用户类方法的链式调用把占位 base 当隐式 self；支持库成员
        // 命令的链式调用保留原有“首位实参提升”行为，避免改变运行期
        // ABI（client FILL=0 启动链回归）。
        const bool user_method =
            call_ref != nullptr && call_ref->kind == ast::RefKind::Method;
        if (chain_member && user_method) {
            receiver = 0;
            return;
        }
        if (kids.count == 0) return;
        if (kids.begin >= program.arena.expr_children.size()) return;
        receiver = program.arena.expr_children[kids.begin];
        ++kids.begin;
        --kids.count;
    };
    std::function<void(ast::ExprId, int)> walk_expr;
    std::function<void(ast::StmtId, int)> walk_stmt;
    walk_expr = [&](ast::ExprId id, int depth) {
        if (id == 0 || depth > 512) return;
        ast::Expr* expr = ast::expr_at(program, id);
        if (expr == nullptr) return;
        if (expr->kind == ast::ExprKind::CallExpr) {
            promote(expr->expr_a, expr->kids, expr->extra, expr->ref);
        }
        if (expr->expr_a != 0) walk_expr(expr->expr_a, depth + 1);
        if (expr->expr_b != 0) walk_expr(expr->expr_b, depth + 1);
        ast::for_each_expr_child_node(
            program, *expr, [&](ast::ChildNodeKind, std::uint32_t child) {
                walk_expr(child, depth + 1);
            });
    };
    walk_stmt = [&](ast::StmtId id, int depth) {
        if (id == 0 || depth > 512) return;
        ast::Stmt* stmt = ast::stmt_at(program, id);
        if (stmt == nullptr) return;
        if (stmt->kind == ast::StmtKind::CallStmt) {
            promote(stmt->expr_a, stmt->kids, stmt->extra, stmt->ref);
        }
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
    for (ast::Method& method : program.methods) {
        if (imported_tags.find(method.tag) == imported_tags.end()) continue;
        walk_stmt(method.body, 0);
    }
}


// codegen 的类布局（data_layout.cpp build_class_layouts）与 bind 的类成员
// 解析都只迭代 `assembly.methods` 的**连续区间**：`_初始化`/`_销毁` 按名字
// 发现在该区间内，成员调用按名字解析也在该区间内。IDE 0x0C 消费者复用
// 消费者已声明的类程序集时，模块的私有方法与隐式 self 悬空 stub 追加在
// program.methods 末尾，原区间覆盖不到这些方法（类布局因此找不到 ctor/
// dtor，调用点也无法按名解析）。这里按 owner 重新聚合方法并重算全部
// 区间，保证每个程序集的方法连续。方法引用一律按 TAG（不是下标），
// 重排不改变语义。
void normalize_assembly_method_ranges(ast::Program& consumer) {
    if (consumer.methods.empty() || consumer.assemblies.empty()) return;
    std::unordered_map<std::uint32_t, std::size_t> asm_index;
    asm_index.reserve(consumer.assemblies.size() * 2 + 1);
    for (std::size_t i = 0; i < consumer.assemblies.size(); ++i) {
        const std::uint32_t tag = consumer.assemblies[i].tag;
        if (tag != 0) asm_index.emplace(tag, i);  // 重复 TAG 取首个
    }
    std::vector<std::vector<ast::Method>> buckets(consumer.assemblies.size());
    std::vector<ast::Method> unowned;
    unowned.reserve(16);
    for (ast::Method& method : consumer.methods) {
        const auto found = method.owner == 0
                               ? asm_index.end()
                               : asm_index.find(method.owner);
        if (found == asm_index.end()) {
            unowned.push_back(std::move(method));
        } else {
            buckets[found->second].push_back(std::move(method));
        }
    }
    std::vector<ast::Method> ordered;
    ordered.reserve(consumer.methods.size());
    for (std::size_t i = 0; i < consumer.assemblies.size(); ++i) {
        ast::Assembly& assembly = consumer.assemblies[i];
        assembly.methods.begin = static_cast<std::uint32_t>(ordered.size());
        assembly.methods.count =
            static_cast<std::uint32_t>(buckets[i].size());
        for (ast::Method& method : buckets[i]) {
            ordered.push_back(std::move(method));
        }
    }
    consumer.unowned_methods.begin = static_cast<std::uint32_t>(ordered.size());
    consumer.unowned_methods.count =
        static_cast<std::uint32_t>(unowned.size());
    for (ast::Method& method : unowned) {
        ordered.push_back(std::move(method));
    }
    consumer.methods = std::move(ordered);
}

}  // namespace module_import_detail
using namespace module_import_detail;

// 对外（自测/诊断）分类：不含模块常量/类型表的附加可编译性护栏。
ModuleUiMethodKind classify_module_ui_method(const ast::Program& program,
                                             const ast::Method& method) {
    return classify_module_ui_method_impl(program, method, nullptr);
}

bool module_range_contains(std::uint32_t first, std::uint32_t count,
                           std::uint32_t tag) {
    if (count == 0) return false;
    const std::uint32_t first_space = first >> 24;
    const std::uint32_t tag_space = tag >> 24;
    if (first_space != tag_space &&
        !(is_constant_space(first_space) && is_constant_space(tag_space))) {
        return false;
    }
    const std::uint32_t first_seq = first & 0xFFFFFFu;
    const std::uint32_t tag_seq = tag & 0xFFFFFFu;
    if (tag_seq < first_seq) return false;
    return static_cast<std::uint64_t>(tag_seq - first_seq) < count;
}

std::size_t relocate_method_tag_bytes(
    std::vector<std::uint8_t>& bytes,
    const std::unordered_map<std::uint32_t, std::uint32_t>& method_map) {
    return relocate_method_tags(bytes, method_map);
}

std::string_view module_source_label(ModuleSource source) {
    switch (source) {
        case ModuleSource::kAbsolute:
            return "绝对路径";
        case ModuleSource::kProjectDir:
            return "工程目录";
        case ModuleSource::kModuleDir:
            return "--module-dir";
        case ModuleSource::kEnvDir:
            return "ET_ECOM_DIR";
        case ModuleSource::kAutoInstall:
            return "E 安装目录";
        case ModuleSource::kFallback:
            return "安装目录";
        case ModuleSource::kAbsoluteFallbackModuleDir:
            return "--module-dir";
        case ModuleSource::kAbsoluteFallbackProject:
            return "工程目录";
        case ModuleSource::kAbsoluteFallbackEnv:
            return "ET_ECOM_DIR";
        case ModuleSource::kAbsoluteFallbackAutoInstall:
            return "E 安装目录";
        case ModuleSource::kAbsoluteFallbackInstall:
            return "安装目录";
        default:
            return "未知";
    }
}

ModuleFileResolution resolve_module_candidates(
    std::string_view spec, std::string_view project_dir,
    const std::vector<std::string>& search_dirs, std::uint32_t record_file_size,
    std::uint64_t record_file_time) {
    return resolve_module_impl(spec, project_dir, &search_dirs,
                               record_file_size, record_file_time);
}

std::string resolve_module_file(std::string_view spec,
                                std::string_view project_dir,
                                const std::vector<std::string>* search_dirs) {
    return resolve_module_path(spec, project_dir, search_dirs);
}

common::Status verify_module_identities(
    const std::vector<ModuleSpec>& specs, std::string_view project_dir,
    const std::vector<std::string>* search_dirs) {
    for (const ModuleSpec& spec : specs) {
        const std::string_view raw = spec.import_path();
        if (raw.empty()) continue;
        const std::string path =
            resolve_module_path(raw, project_dir, search_dirs);
        if (path.empty()) {
            return common::Status::failure(
                "严格回环：找不到模块文件 " + std::string(raw) +
                "（无法校验 .ec 身份）");
        }
        auto bytes = common::read_all(path);
        if (!bytes.ok()) {
            return common::Status::failure(
                "严格回环：模块文件读取失败 " + path + ": " +
                bytes.status().to_string());
        }
        const std::string actual =
            common::sha256_upper_hex(bytes.value());
        if (spec.sha256.empty()) {
            return common::Status::failure(
                "严格回环：模块 " + std::string(raw) +
                " 缺少配置 SHA256（e2t --strict 未记录，无法确认 .ec 未重建）");
        }
        if (common::ascii_lower_copy(actual) != common::ascii_lower_copy(spec.sha256)) {
            return common::Status::failure(
                "严格回环：模块 .ec SHA256 不符 " + path + "：配置=" +
                spec.sha256 + " 实际=" + actual +
                "（模块已被重建，拒绝按记录区间静默重写）");
        }
        // 携带的 0x0C 区间必须自洽：同空间 low24 区间不得重叠，count 非 0。
        // 严格模式按原值写回；坏区间说明配置被手工改错，直接拒绝。
        for (std::size_t i = 0; i < spec.preferred_ranges.size(); ++i) {
            const ModuleTagSpace& a = spec.preferred_ranges[i];
            if (a.count == 0) {
                return common::Status::failure(
                    "严格回环：模块 " + std::string(raw) +
                    " 的 0x0C 区间包含 0 个符号（首 TAG=" + hex8(a.tag) +
                    "）");
            }
            for (std::size_t j = i + 1; j < spec.preferred_ranges.size();
                 ++j) {
                const ModuleTagSpace& b = spec.preferred_ranges[j];
                const bool constant_pair =
                    is_constant_space(a.tag >> 24) &&
                    is_constant_space(b.tag >> 24);
                if ((a.tag >> 24) != (b.tag >> 24) && !constant_pair) {
                    continue;
                }
                const std::uint64_t a_begin = a.tag & 0xFFFFFFu;
                const std::uint64_t b_begin = b.tag & 0xFFFFFFu;
                if (a_begin < b_begin + b.count &&
                    b_begin < a_begin + a.count) {
                    return common::Status::failure(
                        "严格回环：模块 " + std::string(raw) +
                        " 的 0x0C 区间重叠（" + hex8(a.tag) + ":" +
                        std::to_string(a.count) + " 与 " + hex8(b.tag) +
                        ":" + std::to_string(b.count) + "）");
                }
            }
        }
    }
    return {};
}

void collect_undeclared_local_usage(
    const ast::Program& program,
    const std::unordered_set<std::uint32_t>& known_vars,
    std::unordered_map<std::uint32_t, UndeclaredLocalUsage>& out) {
    UndeclaredLocalUsageCollector collector(program, known_vars, out);
    for (const ast::Method& method : program.methods) {
        collector.reset();
        collector.visit_stmt(method.body);
    }
}

void collect_undeclared_local_usage(
    const ast::Program& program,
    const std::unordered_set<std::uint32_t>& known_vars,
    const std::vector<const ast::Method*>& methods,
    std::unordered_map<std::uint32_t, UndeclaredLocalUsage>& out) {
    UndeclaredLocalUsageCollector collector(program, known_vars, out);
    for (const ast::Method* method : methods) {
        if (method == nullptr) continue;
        collector.reset();
        collector.visit_stmt(method->body);
    }
}

common::Result<ModuleImportResult> import_modules(
    ast::Program& consumer, const std::vector<ModuleSpec>& module_specs,
    std::string_view project_dir, bool lazy_allowed,
    const ModuleImportOptions* options) {
    const auto start = std::chrono::steady_clock::now();
    ModuleImportResult result;
    // 导入追加的 arena.refs/stmts/exprs 从这些下标开始；check 用它们将
    // 模块克隆节点（含未被任何方法体引用的孤儿节点）与消费者源码分开。
    // 文本行展开在导入之前完成，因此导入节点从该值起连续追加。
    result.imported_ref_begin = consumer.arena.refs.size();
    result.imported_stmt_begin = consumer.arena.stmts.size();
    result.imported_expr_begin = consumer.arena.exprs.size();
    TagAllocator allocator;
    // 导入前已有的消费者声明数量：类型名回填/类型码重映射只针对这些条目，
    // 模块克隆进来的声明在克隆时已经带上新 TAG。
    const std::size_t consumer_var_count = consumer.vars.size();
    const std::size_t consumer_method_count = consumer.methods.size();
    const std::size_t consumer_dll_count = consumer.dlls.size();
    // 把消费者已有 TAG 预先占用：窗口对象/自身/控件/菜单与方法/程序集共用
    // TagAllocator，必须保证与消费者自身声明不冲突（bind 随后按
    // preserved_tags 原样保留导入 TAG）。
    {
        const auto seed = [&allocator](std::uint32_t tag) {
            if (tag != 0) allocator.used.insert(tag);
        };
        for (const ast::Assembly& assembly : consumer.assemblies) {
            seed(assembly.tag);
        }
        for (const ast::Method& method : consumer.methods) seed(method.tag);
        for (const ast::TypeDecl& type : consumer.types) seed(type.tag);
        for (const ast::ConstDecl& constant : consumer.consts) {
            seed(constant.tag);
        }
        for (const ast::DllDecl& dll : consumer.dlls) seed(dll.tag);
        for (const ast::VarDecl& var : consumer.vars) seed(var.tag);
        for (const ast::Window& window : consumer.windows) {
            seed(window.asm_tag);
            seed(window.self_tag);
        }
    }
    // IDE 声明桩索引必须在任何模块合并前建立（只含消费者原有声明）。
    const ConsumerDeclarations declarations =
        build_consumer_declarations(consumer, consumer_method_count);
    // “模块是否已内联”索引只依赖消费者原有声明，一次建立即可；逐模块
    // 重建会随导入量增长成 O(模块数 × 消费者规模)。
    const InlineSymbolIndex inline_index = build_inline_index(consumer);
    // R14-7/P2：preserved_tags 的集合跨模块复用（增量插入），避免每个
    // 模块都整体重建一次。
    ImportedTags imported_tags(result.preserved_tags);
    // IDE 声明消费者：模块与消费者 TAG 无交集时无需展开（见
    // collect_consumer_tags）。TAG 集合同样只依赖导入前消费者。
    const std::unordered_set<std::uint32_t> consumer_tags =
        declarations.ide_format ? collect_consumer_tags(consumer)
                                : std::unordered_set<std::uint32_t>{};
    // R15-5/D1：声明裁剪的消费者保守闭包（所有引用 TAG/类型码/符号名）。
    const std::unordered_set<std::uint32_t> consumer_symbol_tags =
        declarations.ide_format ? collect_consumer_symbol_tags(consumer)
                                : std::unordered_set<std::uint32_t>{};
    const std::unordered_set<std::string> consumer_names =
        declarations.ide_format ? collect_consumer_symbol_names(consumer)
                                : std::unordered_set<std::string>{};
    // 仅在 IDE 声明格式、且消费者没有“仅按名字”引用模块符号时启用跳过的
    // 判定（名字绑定路径无法用 TAG 交集/记录区间证明不可达）。
    // 默认填充（ECXX_MODULE_FILL 未设置/为真）：用 0x0C 记录区间与消费者
    // 声明符号求交——被声明的模块必须展开（否则启动链仍是 19B 空桩）；
    // 没有任何声明符号的模块才按旧 TAG 交集退化为“不可达”裁剪。
    // 显式关闭（ECXX_MODULE_FILL=0）：保持旧行为（TAG 交集裁剪），便于
    // 对比/回退。
    const bool fill_enabled = module_fill_enabled();
    const bool may_prune_modules =
        declarations.ide_format && !has_name_only_module_refs(consumer);
    std::size_t skipped_merge_modules = 0;
    // 消费者支持库表：模块方法体引用“消费者已声明库”时不按 foreign 降级
    // （ECL 编译模块不区分消费者库表；短名/GUID 匹配，GUID 表按需加载）。
    const ConsumerLibrarySet consumer_libs =
        build_consumer_library_set(consumer, project_dir);
    // 声明桩跨模块占用：两个模块的同名符号不得填充同一个消费者声明。
    ClaimedDeclarations claimed;
    // 同一模块在配置里重复声明时只展开一次（TagAllocator 也只需分配一份）。
    std::unordered_set<std::string> merged_paths;
    // 声明模式常量按名去重：工程已有常量优先，模块间同名常量也复用同一
    // TAG（键为 UTF-8 常量名，值为消费者常量 TAG）。
    std::unordered_map<std::string, std::uint32_t> consumer_const_by_name;
    for (const ast::ConstDecl& constant : consumer.consts) {
        const std::string name(ast::string_at(consumer, constant.name));
        if (!name.empty()) consumer_const_by_name.emplace(name, constant.tag);
    }
    std::unordered_map<std::string, std::uint32_t> consumer_type_by_name;
    for (const ast::TypeDecl& type : consumer.types) {
        const std::string name(ast::string_at(consumer, type.name));
        if (!name.empty()) consumer_type_by_name.emplace(name, type.tag);
    }
    std::unordered_map<std::string, std::uint32_t> consumer_dll_by_name;
    for (const ast::DllDecl& dll : consumer.dlls) {
        const std::string name(ast::string_at(consumer, dll.name));
        if (!name.empty()) consumer_dll_by_name.emplace(name, dll.tag);
    }
    // R14-7/P2：私有符号去重集合跨模块复用，避免每个模块重建。
    std::unordered_set<std::string> hidden_seen;
    // 批 49：模块导入拆分计时（仅 ECXX_STAGE_TRACE 时生效）。
    const bool split_trace = stage_trace_enabled();
    ImportSplitTimings split;
    for (std::size_t i = 0; i < module_specs.size(); ++i) {
        const auto iter_clock = StageClock::now();
        const std::string_view spec_path = module_specs[i].import_path();
        // R30-R4 T2：0x0C 记录的 size/FILETIME 仅用于多个同名候选（内容
        // 不同）时的唯一匹配裁决，不作为版本校验/告警依据（用户决策
        // 2026-12-03）；exe/ec 的缺失/多候选硬错误由 options 控制。
        const std::vector<std::string>* search_dirs =
            options == nullptr ? nullptr : &options->search_dirs;
        const ModuleFileResolution resolution = resolve_module_impl(
            spec_path, project_dir, search_dirs, module_specs[i].file_size,
            module_specs[i].file_time);
        const std::string& path = resolution.path;
        const auto module_label = [&]() -> std::string {
            return module_specs[i].name.empty() ? std::string(spec_path)
                                                : module_specs[i].name;
        };
        if (resolution.missing) {
            if (options != nullptr && options->missing_is_error) {
                // S3 缺依赖硬错误契约（r31-ec-s3.md §5.3）：rc=3 + 稳定 code。
                return common::Status::failure(
                    "error[EC_MODULE_MISSING]: " + resolution.error);
            }
            result.warnings.push_back("找不到模块文件: " +
                                      std::string(spec_path));
            if (!resolution.error.empty()) {
                result.warnings.push_back(resolution.error);
            }
            continue;
        }
        if (resolution.ambiguous) {
            // 硬错误（exe/ec）在导入阶段失败；check/非严格 t2e 告警后
            // 仍按优先级选择（path 已指向最高优先级候选）。
            if (options != nullptr && options->ambiguous_is_error) {
                return common::Status::failure(
                    "error[EC_MODULE_INVALID]: " + resolution.error);
            }
            result.warnings.push_back(resolution.error);
        }
        if (resolution.selected_by_record && !resolution.error.empty()) {
            result.warnings.push_back("模块 #" + std::to_string(i) + " " +
                                      module_label() + ": " +
                                      resolution.error);
        }
        if (resolution.identical_duplicates &&
            resolution.candidates.size() > 1) {
            result.warnings.push_back(
                "模块 #" + std::to_string(i) + " " + module_label() + ": 有 " +
                std::to_string(resolution.candidates.size()) +
                " 个同名候选但内容相同（SHA256），按优先级选用 " + path);
        }
        if (!merged_paths.insert(common::ascii_lower_copy(path)).second) {
            result.warnings.push_back(
                "模块重复声明，已跳过重复导入: " + std::string(spec_path));
            continue;
        }
        // R30-R4 T1：0x0C 绝对路径在本机不存在、按文件名回退命中时明确
        // 告知实际来源；纯提示，不改变装入/绑定/rc。
        const bool absolute_fallback =
            resolution.source == ModuleSource::kAbsoluteFallbackModuleDir ||
            resolution.source == ModuleSource::kAbsoluteFallbackProject ||
            resolution.source == ModuleSource::kAbsoluteFallbackEnv ||
            resolution.source == ModuleSource::kAbsoluteFallbackAutoInstall ||
            resolution.source == ModuleSource::kAbsoluteFallbackInstall;
        if (absolute_fallback) {
            const std::string label = module_label();
            std::string recorded_size = "记录大小未知";
            if (module_specs[i].file_size != 0) {
                recorded_size = "记录大小 " +
                                std::to_string(module_specs[i].file_size) +
                                " B";
            }
            std::uint64_t actual_size = 0;
            if (auto size = common::file_size(path); size.ok()) {
                actual_size = size.value();
            }
            result.warnings.push_back(
                "模块 #" + std::to_string(i) + " \"" + label +
                "\": 0x0C 绝对路径不存在（" + resolution.original_path +
                "），已按文件名回退到 " + path + "（来源=" +
                std::string(module_source_label(resolution.source)) + "；" +
                recorded_size + "，实际 " + std::to_string(actual_size) +
                " B）");
        }
        // B16-7 遮蔽提示：工程目录优先命中、且 ET_ECOM_DIR 有同名候选时
        // 明确告知（路径优先级/rc 不变）。仅比较元数据；大小与时间都相同
        // 时不提示，避免内容相同的本地副本刷屏。
        if (resolution.source == ModuleSource::kProjectDir) {
            const ModuleFileCandidate* shadow = nullptr;
            for (const ModuleFileCandidate& candidate :
                 resolution.candidates) {
                if (candidate.source == ModuleSource::kEnvDir) {
                    shadow = &candidate;
                    break;
                }
            }
            if (shadow != nullptr) {
                const std::uint64_t chosen_size =
                    resolution.candidates.front().size;
                const std::uint64_t chosen_time =
                    resolution.candidates.front().file_time;
                const bool same_metadata =
                    chosen_size != 0 && chosen_size == shadow->size &&
                    chosen_time != 0 && chosen_time == shadow->file_time;
                if (!same_metadata) {
                    result.warnings.push_back(
                        "模块 #" + std::to_string(i) + " " + module_label() +
                        ": 工程目录 .ec 遮蔽 ET_ECOM_DIR 候选：选用 " + path +
                        "（" + std::to_string(chosen_size) + " B，FILETIME " +
                        std::to_string(chosen_time) + "），被遮蔽 " +
                        shadow->path + "（" + std::to_string(shadow->size) +
                        " B，FILETIME " + std::to_string(shadow->file_time) +
                        "）（路径优先级不变；如需确认版本请用严格回环 "
                        "--strict）");
                }
            }
        }
        // 0x0C 记录的 file_size/file_time 只作元数据记录，不参与校验或
        // 告警（用户决策 2026-12-03）：模块始终使用解析路径上的实际 `.ec`；
        // IDE 重新保存/复制/更新 `.ec` 都会使 size/FILETIME 漂移，与版本或
        // 内容是否一致无关。缺库、多候选内容不同、GUID/版本/SHA 不符、
        // 路径不存在等硬错误仍按各自路径报错。
        // 本模块在消费者 0x0C 记录中的符号区间（真实 IDE 工程按区间把
        // 重名声明归属到模块）。记录缺失时退化为空区间（仅精确 TAG 匹配）。
        const model::ModuleRecord* record =
            find_consumer_module_record(path, std::string_view());
        const ModuleDeclRanges decl_ranges =
            record == nullptr ? ModuleDeclRanges{}
                              : build_module_decl_ranges(*record);
        // 默认填充：0x0C 记录存在时按“记录区间 ←→ 消费者声明符号”判可达；
        // 记录缺失（txt/旧格式/合成样本）时保持合并，按名匹配。
        const bool declared_by_consumer =
            module_declares_consumer_symbols(declarations, decl_ranges);
        const bool prune_disjoint_modules =
            may_prune_modules &&
            (!fill_enabled || (decl_ranges.any && !declared_by_consumer));
        bool skipped_merge = false;
        const std::size_t merged_before = result.module_paths.size();
        const auto file_entry_clock = StageClock::now();
        if (auto status = merge_module_file(
                consumer, path, i, allocator, declarations, decl_ranges,
                consumer_libs, claimed, inline_index, imported_tags,
                consumer_tags, consumer_symbol_tags, consumer_names,
                prune_disjoint_modules, module_specs[i].declaration_only,
                consumer_const_by_name, consumer_type_by_name,
                consumer_dll_by_name, hidden_seen,
                module_specs[i].continue_public, &skipped_merge,
                lazy_allowed, result,
                options == nullptr ? nullptr : options->release_trim,
                split_trace ? &split : nullptr,
                options == nullptr || !options->skip_shrink);
            !status.ok()) {
            return status;
        }
        if (split_trace) {
            // 模块解析/裁决（候选收集、大小/时间校验、0x0C 区间）计入 preload。
            const double resolve_ms = stage_ms(iter_clock, file_entry_clock);
            if (resolve_ms > 0) split.preload_ms += resolve_ms;
        }
        if (skipped_merge) ++skipped_merge_modules;
        // module_paths/names 只在真正成功合并时各追加一项；用长度变化对齐
        // 当前 spec，避免被跳过/重复/内联的模块造成请求序号错位。
        if (result.module_paths.size() != merged_before) {
            // 保留 0x0C 记录的完整 flags（严格回环携带的 `标志`），
            // `继续公开` 只保证 bit0。
            std::uint32_t flags = module_specs[i].flags;
            if (module_specs[i].continue_public) flags |= 1u;
            result.module_flags.push_back(flags);
            // 批 98：保持与 module_paths/names 平行，供 LinkImage +0x34
            // 映射回 0x0C 记录（space 计数 / 记录 size+time）。
            result.module_spec_indices.push_back(i);
        }
    }
    const auto post_start_clock = StageClock::now();
    // 已合并模块的解析缺口只输出一条汇总 warning（含模块名/数量）。
    // 这些方法体来自预编译模块，不是消费者源码错误；绑定阶段排除后仍要
    // 让缺口可见，不能静默。
    if (!result.module_parse_gaps.empty()) {
        std::size_t total = 0;
        std::string summary = "预编译模块解析缺口：";
        for (std::size_t i = 0; i < result.module_parse_gaps.size(); ++i) {
            const ModuleParseGap& gap = result.module_parse_gaps[i];
            total += gap.count;
            if (i != 0) summary += "；";
            summary += gap.module_name + " " + std::to_string(gap.count) + " 条";
        }
        summary += "（共 " + std::to_string(total) +
                   " 条 TextCode/RawStmt；属导入模块方法体，不作为消费者"
                   "源码错误；可达时 codegen 可能降级）";
        result.warnings.push_back(std::move(summary));
    }
    // `继续公开` 常量按 TAG 去重：同一消费者常量被多个模块命中时只导出
    // 一份（同名按 `@TAG` 合并，不产生第二份）。
    if (!result.reexport_const_tags.empty()) {
        std::vector<std::uint32_t> tags;
        std::vector<std::uint32_t> flags;
        tags.reserve(result.reexport_const_tags.size());
        std::unordered_map<std::uint32_t, std::size_t> seen;
        for (std::size_t i = 0; i < result.reexport_const_tags.size(); ++i) {
            const std::uint32_t tag = result.reexport_const_tags[i];
            const std::uint32_t flag =
                i < result.reexport_const_flags.size()
                    ? result.reexport_const_flags[i]
                    : 2u;
            const auto inserted = seen.emplace(tag, tags.size());
            if (inserted.second) {
                tags.push_back(tag);
                flags.push_back(flag);
            } else {
                flags[inserted.first->second] |= flag;
            }
        }
        result.reexport_const_tags = std::move(tags);
        result.reexport_const_flags = std::move(flags);
    }
    // txt/已合并模块的调用方：声明桩匹配不到时，用 tag_map 的 old→new
    // 映射补出消费者侧方法 TAG（模块被整体裁剪时不会出现在这里，仍按
    // 0x0C 声明桩名字匹配）。
    if (!result.external_epk_calls.empty()) {
        std::unordered_map<std::uint32_t, std::uint32_t> epk_tag_map;
        epk_tag_map.reserve(result.tag_map.size() * 2 + 1);
        for (const ModuleTagMapping& mapping : result.tag_map) {
            if (mapping.old_tag != 0) {
                epk_tag_map.emplace(mapping.old_tag, mapping.new_tag);
            }
        }
        for (ExternalEpkCall& call : result.external_epk_calls) {
            if (call.consumer_caller_tag != 0) continue;
            const auto found = epk_tag_map.find(call.caller_method_tag);
            if (found != epk_tag_map.end()) {
                call.consumer_caller_tag = found->second;
            }
        }
    }
    if (skipped_merge_modules != 0) {
        result.warnings.push_back(
            std::to_string(skipped_merge_modules) +
            " 个模块的符号 TAG 与消费者声明无交集且无同名声明桩，已跳过"
            "静态合并（不可达，不进入产物）");
    }
    if (result.stats.skipped_module_ui_methods != 0) {
        // 单条汇总（模块名/方法数），替代逐方法 unknown variable tag。
        std::string list;
        constexpr std::size_t kMaxModules = 8;
        for (std::size_t i = 0;
             i < result.module_ui_skips.size() && i < kMaxModules; ++i) {
            const ModuleUiSkip& entry = result.module_ui_skips[i];
            if (!list.empty()) list += "、";
            list += "#" + std::to_string(entry.module_index);
            if (!entry.module_name.empty()) {
                list += "(" + entry.module_name + ")";
            }
            list += ":" + std::to_string(entry.methods);
        }
        if (result.module_ui_skips.size() > kMaxModules) {
            list += "、…（共 " +
                    std::to_string(result.module_ui_skips.size()) + " 个模块）";
        }
        std::size_t reasons_window_assembly = 0;
        std::size_t reasons_window_refs = 0;
        std::size_t reasons_control_refs = 0;
        std::size_t reasons_consts = 0;
        std::size_t reasons_choices = 0;
        for (const ModuleUiSkip& entry : result.module_ui_skips) {
            reasons_window_assembly += entry.window_assembly;
            reasons_window_refs += entry.unsafe_window_refs;
            reasons_control_refs += entry.unsafe_control_refs;
            reasons_consts += entry.unsafe_unresolved_consts;
            reasons_choices += entry.unsafe_struct_choices;
        }
        result.warnings.push_back(
            "模块UI方法未内联：" +
            std::to_string(result.stats.skipped_module_ui_methods) +
            " 个方法（" + list +
            "）：窗口程序集方法 " + std::to_string(reasons_window_assembly) +
            " 个、0x52 非载入用法 " + std::to_string(reasons_window_refs) +
            " 个、控件/菜单 TAG " + std::to_string(reasons_control_refs) +
            " 个、常量不可解析 " + std::to_string(reasons_consts) +
            " 个、结构选择未实现 " + std::to_string(reasons_choices) +
            " 个，已跳过填充（安全 UI 方法按 ECL 内联；跳过项保留消费者"
            "声明桩）");
    }
    if (result.stats.filled_declaration_methods != 0) {
        result.warnings.push_back(
            "按名/记录空间匹配填充了 " +
            std::to_string(result.stats.filled_declaration_methods) +
            " 个消费者声明桩方法（TAG/owner/名字保持消费者侧，模块内部"
            "引用已重映射到消费者 TAG 空间）");
    }
    // ECL（IDE）的模块声明坑：消费者 `.e` 用 `__HIDDEN_TEMP_MOD__` 程序集
    // + `attr&0x80` + 19B 空体表示“实现不在本文件”，真实方法体在 0x0C
    // 记录的 `.ec` 里。这些声明桩本身不是可执行实现；导入后由合并的
    // `.ec` 方法替代（调用引用按 TAG 重映射）。这里统计并显式记录，
    // 避免把空桩误当成“模块已内联”或静默降级。
    {
        std::size_t declaration_stubs = 0;
        const std::size_t declared =
            std::min(consumer_method_count, consumer.methods.size());
        for (std::size_t i = 0; i < declared; ++i) {
            const ast::Method& method = consumer.methods[i];
            if ((method.attr & 0x80u) == 0) continue;
            if (method_has_implementation(consumer, method)) continue;
            ++declaration_stubs;
        }
        if (declaration_stubs != 0) {
            result.warnings.push_back(
                "消费者 .e 含 " + std::to_string(declaration_stubs) +
                " 个模块方法声明桩（ECL 隐藏临时模块 __HIDDEN_TEMP_MOD__，"
                "attr=0x80，19B 空体）；实现来自 0x0C 模块 .ec 导入");
        }
    }
    // 消费者自身的模块类型码重映射（txt 通路不调用 remap_module_refs）。
    remap_consumer_type_codes(consumer, result);
    // txt 消费者：parse_txt 早于模块导入，模块类型名当时解析失败（type=0），
    // 这里按声明行补回模块公开类/类型的 TAG，否则 bind 会报
    // BIND_RECEIVER_UNKNOWN（变量未声明类型）。
    resolve_consumer_module_type_names(consumer, result, consumer_var_count,
                                       consumer_method_count,
                                       consumer_dll_count, project_dir);
    // 模块导入会向已有类程序集追加私有方法（IDE 0x0C 复用类时的
    // _初始化/_销毁）或把隐式 self 悬空 stub 挂回调用方类；这些方法与
    // 原区间不连续，类布局/成员解析会看不到。按 owner 重新聚合，保证
    // 每个程序集的 methods 区间连续。必须在所有按“导入前下标”的逻辑
    // （声明桩统计/类型名回填）之后执行。
    if (result.stats.modules != 0 &&
        needs_assembly_method_normalization(consumer)) {
        normalize_assembly_method_ranges(consumer);
    }
    if (result.stats.modules != 0) {
        promote_self_placeholder_receivers(
            consumer, std::unordered_set<std::uint32_t>(
                          result.preserved_tags.begin(),
                          result.preserved_tags.end()));
        // B122：不再在导入尾部对消费者 arena 做“等长拷贝 + swap”缩容。
        // 旧 P7 逻辑每导入一个模块都用几何增长预留（见 reserve_arena_growth），
        // 收尾时再 shrink 一次把空隙还给堆；但实测（client 工程，1.38M exprs /
        // 1.01M refs）这一步约 80–100ms，且拷贝期间新旧两个缓冲同时存在，
        // 峰值反而更高（check PeakWorkingSet 448MB→414MB，exe 196MB→180MB）。
        // shrink 只改 capacity、不改变任何元素/字节，产物逐字节不变；去掉后
        // 更省时也更省峰值。per-module 的 shrink_program_slack(module_ast)
        // （预解析后、merge 前）仍保留，用于压低 merge 期峰值。
        // （如未来需要回收常驻工作集，应以不重分配的方式实现；此处不再拷贝。）
    }
    if (split_trace) {
        split.post_ms = stage_ms(post_start_clock, StageClock::now());
    }
    result.stats.tag_entries = result.tag_map.size();
    result.stats.elapsed_ms =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start)
            .count();
    if (stage_trace_enabled()) {
        // 模块私有库类型码内部编码（0x4000+内部下标）统计：验证重映射确实
        // 覆盖到 VarDecl/Method.ret_type/DllDecl.ret_type，且没有泄漏成
        // 越界消费者库下标。
        std::size_t module_type_codes = 0;
        const auto note = [&module_type_codes](std::uint32_t code) {
            const std::uint32_t high =
                ((code & ~kTypeArrayFlag) >> 16) & 0xFFFFu;
            if (high >= kModuleLibTypeBase && high < 0x8000u) {
                ++module_type_codes;
            }
        };
        for (const ast::VarDecl& var : consumer.vars) note(var.type);
        for (const ast::Method& method : consumer.methods) {
            note(method.ret_type);
        }
        for (const ast::DllDecl& dll : consumer.dlls) note(dll.ret_type);
        std::fprintf(stderr,
                     "stage-trace: import total=%.1fms modules=%zu merged=%zu "
                     "skipped=%zu module_type_codes=%zu\n",
                     result.stats.elapsed_ms, result.stats.modules,
                     result.stats.merged_methods, skipped_merge_modules,
                     module_type_codes);
        // 批 49：拆分汇总。各项之和 == import total（残差 other 为循环尾/
        // 统计/告警等未单独计量部分，正常应 <1ms）。
        const double split_sum = split.preload_ms + split.body_parse_ms +
                                 split.bfs_scan_ms +
                                 split_merge_sum(split) + split.post_ms;
        const double other_ms = result.stats.elapsed_ms - split_sum;
        std::fprintf(stderr,
                     "stage-trace: import split preload=%.1f body-parse=%.1f "
                     "bfs-scan=%.1f merge.methods=%.1f merge.windows=%.1f "
                     "merge.consts=%.1f merge.clone=%.1f merge.other=%.1f "
                     "post=%.1f other=%.1f total=%.1f\n",
                     split.preload_ms, split.body_parse_ms,
                     split.bfs_scan_ms, split.merge_methods_ms,
                     split.merge_windows_ms, split.merge_consts_ms,
                     split.merge_clone_ms, split.merge_other_ms,
                     split.post_ms, other_ms, result.stats.elapsed_ms);
    }
    return result;
}

common::Status remap_module_refs(ast::Program& consumer,
                                 const ModuleImportResult& result) {
    // 本函数保持纯 AST 变换，不再直接写 std::cerr：诊断必须由调用方写入
    // 命令的 err 流（自测 run_cli 在进程内捕获该流；std::cerr 会绕过捕获，
    // 导致 `.e → exe` 通路缺失模块声明桩等诊断）。调用方负责输出
    // result.warnings。
    std::unordered_map<std::uint32_t, ModuleTagMapping> map;
    for (const ModuleTagMapping& mapping : result.tag_map) {
        if (mapping.old_tag == 0) continue;
        // A（B16-3）：已内联模块的 old→inline 映射只供模块侧解析，不能
        // 按裸 TAG 改写消费者引用（消费者同名 TAG 是另一个符号）。
        if (!mapping.apply_to_consumer) continue;
        map.emplace(mapping.old_tag, mapping);
    }
    for (ast::Ref& ref : consumer.arena.refs) {
        if (ref.bound == 0) continue;
        // 方法/常量/全局/DLL 用 lib=0xFFFE 标记“模块符号”；
        // Member（lib=0，空间 0x15/0x35）只在 TAG 命中模块成员映射时重映射。
        if (ref.lib != kLibUser && ref.kind != ast::RefKind::Module &&
            ref.kind != ast::RefKind::Member) {
            continue;
        }
        const auto found = map.find(ref.tag);
        if (found == map.end()) continue;
        ref.tag = found->second.new_tag;
        ref.kind = found->second.kind;
        if (ref.kind == ast::RefKind::Method) ref.lib = kLibUser;
        else ref.lib = 0;
    }
    // 消费者 `.e` 中的类型码（类/用户类型 TAG）也必须跟着模块符号重映射，
    // 否则 VarDecl.type 仍指向模块旧 TAG，data_layout 找不到类布局。
    // import_modules 结束时已经做过一次（txt 通路唯一入口），这里再调用
    // 保证直接调用本函数、自行构造 ModuleImportResult 的路径同样生效。
    remap_consumer_type_codes(consumer, result);
    // .e 直连 exe 通路没有完整的名称绑定阶段（本函数只在该通路调用），
    // 这里把导入方法降级为内部：否则 LinkPlan 会把模块的全部公开方法
    // 当作导出根而编译其方法体；ECL 对消费方 exe 按调用图 DCE，不展开
    // 未使用的模块方法。txt 通路的名字解析已完成，由 bind 阶段降级。
    {
        const std::unordered_set<std::uint32_t> imported(
            result.preserved_tags.begin(), result.preserved_tags.end());
        for (ast::Method& method : consumer.methods) {
            if (imported.find(method.tag) != imported.end()) {
                method.attr &= ~0x8u;
            }
        }
    }
    // 未被导入方法填充的模块声明桩（attr&0x80、19B 空体）不是本 exe 的
    // 导出实现：清掉公开位，避免 LinkPlan 把 2435 个空桩都当成导出根逐条
    // 发射（client 工程 codegen 时间的主要来源）。引用仍按原 TAG 解析。
    for (ast::Method& method : consumer.methods) {
        if ((method.attr & 0x80u) == 0) continue;
        if (method_has_implementation(consumer, method)) continue;
        method.attr &= ~0x8u;
    }
    return {};
}

std::vector<ModuleNameLinkDiagnostic> check_module_name_link(
    const ast::Program& module,
    const std::vector<std::uint32_t>& skip_class_tags) {
    std::vector<ModuleNameLinkDiagnostic> out;
    const std::size_t count = module.assemblies.size();
    if (count == 0 || module.methods.empty()) return out;

    std::unordered_map<std::uint32_t, std::uint32_t> index_by_tag;
    index_by_tag.reserve(count * 2 + 1);
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint32_t tag = module.assemblies[i].tag;
        if (tag != 0) index_by_tag.emplace(tag, static_cast<std::uint32_t>(i));
    }
    // 祖先链（沿直接 base 上溯，走到本 AST 外/无 base 为止）。
    const auto ancestor_chain = [&](std::uint32_t owner_index,
                                    std::vector<std::uint32_t>& chain) {
        chain.clear();
        if (owner_index >= count) return;
        std::uint32_t base = module.assemblies[owner_index].base;
        std::size_t guard = 0;
        while (base != 0 && base != 0xFFFFFFFFu && guard++ <= count) {
            const auto found = index_by_tag.find(base);
            if (found == index_by_tag.end()) break;
            chain.push_back(found->second);
            base = module.assemblies[found->second].base;
        }
    };
    // 只有类程序集自身及其祖先链上的程序集需要直接成员表：模块的平坦
    // （0x09）/类型（0x41）/窗口（0x19）程序集不参与类名称连接，避免为
    // 大模块复制全部变量声明。
    std::vector<std::uint8_t> needs_members(count, 0);
    std::vector<std::uint32_t> chain;
    for (std::size_t i = 0; i < count; ++i) {
        if ((module.assemblies[i].tag >> 24) != 0x49u) continue;
        needs_members[i] = 1;
        ancestor_chain(static_cast<std::uint32_t>(i), chain);
        for (const std::uint32_t level : chain) needs_members[level] = 1;
    }
    std::vector<std::unordered_set<std::uint32_t>> own_members(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (needs_members[i] == 0) continue;
        const ast::Assembly& assembly = module.assemblies[i];
        const std::size_t begin = assembly.members.begin;
        const std::size_t end = begin + assembly.members.count;
        if (begin > module.vars.size() || end > module.vars.size()) continue;
        own_members[i].reserve(assembly.members.count * 2 + 1);
        for (std::size_t k = begin; k < end; ++k) {
            const std::uint32_t tag = module.vars[k].tag;
            if (tag != 0) own_members[i].insert(tag);
        }
    }
    std::unordered_set<std::uint32_t> skip(skip_class_tags.begin(),
                                           skip_class_tags.end());
    std::vector<std::uint8_t> scan_class(count, 0);
    bool any = false;
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint32_t tag = module.assemblies[i].tag;
        if ((tag >> 24) != 0x49u) continue;
        if (skip.count(tag) != 0) continue;  // 消费者侧导入扫描已覆盖
        ancestor_chain(static_cast<std::uint32_t>(i), chain);
        for (const std::uint32_t level : chain) {
            if (!own_members[level].empty()) {
                scan_class[i] = 1;
                any = true;
                break;
            }
        }
    }
    if (!any) return out;

    // 祖先链上声明该成员的程序集下标；不在链内返回 UINT32_MAX。
    const auto declaring_in_chain = [&](std::uint32_t owner_index,
                                        std::uint32_t member_tag) {
        std::vector<std::uint32_t> levels;
        ancestor_chain(owner_index, levels);
        for (const std::uint32_t level : levels) {
            if (own_members[level].count(member_tag) != 0) return level;
        }
        return static_cast<std::uint32_t>(UINT32_MAX);
    };
    const auto class_index_of = [&](std::uint32_t type_code) {
        const std::uint32_t bare = type_code & ~0x20000000u;
        const auto found = index_by_tag.find(bare);
        if (found == index_by_tag.end()) return static_cast<std::uint32_t>(UINT32_MAX);
        if ((module.assemblies[found->second].tag >> 24) != 0x49u) {
            return static_cast<std::uint32_t>(UINT32_MAX);
        }
        return found->second;
    };

    class NameLinkScan final : public ast::RecursiveVisitor {
    public:
        NameLinkScan(const ast::Program& program,
                     const std::vector<std::unordered_set<std::uint32_t>>&
                         own_members,
                     const std::function<std::uint32_t(std::uint32_t,
                                                       std::uint32_t)>&
                         declaring_in_chain,
                     const std::function<std::uint32_t(std::uint32_t)>&
                         class_index_of,
                     std::vector<ModuleNameLinkDiagnostic>& out)
            : ast::RecursiveVisitor(program),
              program_(program),
              own_members_(own_members),
              declaring_in_chain_(declaring_in_chain),
              class_index_of_(class_index_of),
              out_(out) {}

        // 复用同一个 visitor 逐方法扫描：RecursiveVisitor 的 seen 表按
        // arena 规模分配，逐方法构造会放大到 O(方法数 × arena)。
        void prepare(std::uint32_t owner, std::uint32_t method_tag) {
            owner_ = owner;
            method_tag_ = method_tag;
            reset();
        }

        void enter_stmt(ast::StmtId /*id*/, const ast::Stmt& stmt) override {
            if (stmt.ref != 0) check_variable(stmt.ref, stmt.offset, &stmt.loc);
        }

        void enter_expr(ast::ExprId /*id*/, const ast::Expr& expr) override {
            if (expr.kind == ast::ExprKind::Member && expr.ref != 0) {
                check_member(expr);
            }
            if (expr.ref != 0) {
                check_variable(expr.ref, expr.offset, &expr.loc);
            }
        }

    private:
        void report(const char* code, const ast::Ref& ref,
                    const ast::SourceLoc& loc, std::uint32_t offset,
                    const char* reason) {
            ModuleNameLinkDiagnostic diagnostic;
            diagnostic.code = code;
            diagnostic.name = std::string(ast::string_at(program_, ref.name));
            diagnostic.ref_kind = ref.kind;
            diagnostic.file = loc.file_id != 0
                                  ? std::string(
                                        ast::string_at(program_, loc.file_id))
                                  : std::string();
            diagnostic.line = loc.line;
            diagnostic.column = loc.column;
            diagnostic.method_tag = method_tag_;
            diagnostic.code_offset = offset;
            diagnostic.reason = reason;
            diagnostic.message = code == std::string("ECL_10008")
                                     ? "指定的成员名称“”未找到。"
                                     : "指定变量名称“”未找到。";
            out_.push_back(std::move(diagnostic));
        }

        void check_variable(std::uint32_t ref_id, std::uint32_t offset,
                            const ast::SourceLoc* node_loc) {
            if (!diagnosed_.insert(ref_id).second) return;
            const ast::Ref* ref = ast::ref_at(program_, ref_id);
            if (ref == nullptr || ref->bound == 0 || ref->tag == 0 ||
                ref->kind != ast::RefKind::Variable) {
                return;
            }
            if (owner_ == UINT32_MAX) return;
            if (own_members_[owner_].count(ref->tag) != 0) return;
            const std::uint32_t declaring =
                declaring_in_chain_(owner_, ref->tag);
            if (declaring == UINT32_MAX || declaring == owner_) return;
            ast::SourceLoc loc = ast::ref_loc_at(program_, ref_id);
            if (!loc.known() && node_loc != nullptr) loc = *node_loc;
            report("ECL_10006", *ref, loc, offset, "祖先程序集变量");
        }

        void check_member(const ast::Expr& expr) {
            if (expr.u32a == 0) return;  // 无接收者类型码：保守跳过
            if (!diagnosed_.insert(expr.ref).second) return;
            const ast::Ref* ref = ast::ref_at(program_, expr.ref);
            if (ref == nullptr || ref->bound == 0 || ref->tag == 0 ||
                ref->kind != ast::RefKind::Member) {
                return;
            }
            const std::uint32_t receiver = class_index_of_(expr.u32a);
            if (receiver == UINT32_MAX) return;
            if (own_members_[receiver].count(ref->tag) != 0) return;
            const std::uint32_t declaring =
                declaring_in_chain_(receiver, ref->tag);
            if (declaring == UINT32_MAX || declaring == receiver) return;
            report("ECL_10008", *ref, expr.loc, expr.offset,
                   "祖先程序集成员");
        }

        const ast::Program& program_;
        const std::vector<std::unordered_set<std::uint32_t>>& own_members_;
        const std::function<std::uint32_t(std::uint32_t, std::uint32_t)>&
            declaring_in_chain_;
        const std::function<std::uint32_t(std::uint32_t)>& class_index_of_;
        std::uint32_t owner_;
        std::uint32_t method_tag_;
        std::vector<ModuleNameLinkDiagnostic>& out_;
        std::unordered_set<std::uint32_t> diagnosed_;
    };

    NameLinkScan scan(module, own_members, declaring_in_chain, class_index_of,
                      out);
    for (const ast::Method& method : module.methods) {
        const auto found = index_by_tag.find(method.owner);
        if (found == index_by_tag.end()) continue;
        const std::uint32_t owner = found->second;
        if (owner >= count || scan_class[owner] == 0) continue;
        scan.prepare(owner, method.tag);
        scan.visit_stmt(method.body);
    }
    return out;
}

std::vector<std::uint32_t> imported_module_class_tags(
    const ModuleImportResult& result) {
    std::vector<std::uint32_t> tags;
    for (const ModuleTagMapping& mapping : result.tag_map) {
        if (!mapping.apply_to_consumer) continue;
        // 类程序集在消费者空间恒为 0x49（类型/类名映射）。窗口程序集
        // 0x19 的方法不走本扫描，排除以免误把窗口方法当类方法。
        if ((mapping.new_tag >> 24) != 0x49u) continue;
        if ((mapping.old_tag >> 24) != 0x49u &&
            mapping.kind != ast::RefKind::Type) {
            continue;
        }
        tags.push_back(mapping.new_tag);
    }
    std::sort(tags.begin(), tags.end());
    tags.erase(std::unique(tags.begin(), tags.end()), tags.end());
    return tags;
}

}  // namespace ecxx::bind
