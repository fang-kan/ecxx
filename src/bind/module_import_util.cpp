// ecxx — 模块导入：路径/段/时钟/TAG 分配/程序集与库判定、开关
#include "bind/module_import_internal.h"

#include "common/library_env.h"
#include "common/text_util.h"

namespace ecxx::bind {
namespace module_import_detail {


bool is_constant_space(std::uint32_t space) noexcept {
    return space == 0x18u || space == 0x28u;
}


double split_merge_sum(const ImportSplitTimings& split) {
    return split.merge_methods_ms + split.merge_windows_ms +
           split.merge_consts_ms + split.merge_clone_ms +
           split.merge_other_ms;
}


// 批 49（P7）：把 parse_e/模块合并按估算预留、实际用不到的容量还给堆。
// AST 内部全部用 id/下标引用（没有跨容器指针），因此在“本阶段写入结束、
// 后续只读”的时机移动容器是安全的；字符串 interner 不动（模块导入期间
// SameNamePairingIndex 持有其 string_view）。
template <typename T>
void shrink_vector_slack(std::vector<T>& values) {
    // 只在空隙 >12.5% 且 >=16 个元素时重分配，避免无收益的整块拷贝。
    if (values.capacity() <= values.size() + values.size() / 8 + 16) return;
    // 本仓库以 -fno-exceptions 构建；该配置下 libstdc++ 的
    // `vector::shrink_to_fit()` 是空操作（其实现经 try/catch 辅助模板，
    // 关闭异常后不执行重分配，实测 37460/170417 保持不变）。用等长拷贝 +
    // swap 实现同样的“容量归还堆”。
    std::vector<T> compact(values.begin(), values.end());
    values.swap(compact);
}


void shrink_program_slack(ast::Program& program) {
    shrink_vector_slack(program.assemblies);
    shrink_vector_slack(program.methods);
    shrink_vector_slack(program.vars);
    shrink_vector_slack(program.types);
    shrink_vector_slack(program.consts);
    shrink_vector_slack(program.dlls);
    shrink_vector_slack(program.windows);
    shrink_vector_slack(program.libraries);
    shrink_vector_slack(program.module_libraries);
    shrink_vector_slack(program.diagnostics);
    shrink_vector_slack(program.type_code_aliases);
    shrink_vector_slack(program.class_method_order);
    shrink_vector_slack(program.hidden_method_original_names);
    shrink_vector_slack(program.method_model_indices);
    ast::AstArena& arena = program.arena;
    shrink_vector_slack(arena.stmts);
    shrink_vector_slack(arena.exprs);
    shrink_vector_slack(arena.refs);
    shrink_vector_slack(arena.ref_locs);
    shrink_vector_slack(arena.stmt_children);
    shrink_vector_slack(arena.expr_children);
    shrink_vector_slack(arena.extras);
    shrink_vector_slack(arena.cases);
    shrink_vector_slack(arena.dim_lens);
    shrink_vector_slack(arena.seg_offsets);
    shrink_vector_slack(arena.seg1_records);
    shrink_vector_slack(arena.seg0_extra_offsets);
    shrink_vector_slack(arena.blobs);
}


std::string hex8(std::uint32_t value) {
    return common::format_hex_u32(value, 8);
}


std::string file_name_of(std::string_view path) {
    const std::size_t slash = path.find_last_of("/\\");
    return std::string(slash == std::string_view::npos
                           ? path
                           : path.substr(slash + 1));
}


std::string stem_of(std::string_view path) {
    std::string name = file_name_of(path);
    const std::size_t dot = name.find_last_of('.');
    if (dot != std::string::npos) name.resize(dot);
    return name;
}


bool is_absolute_path(std::string_view path) {
    if (path.size() >= 2 && path[1] == ':') return true;
    return path.size() >= 2 &&
           ((path[0] == '\\' && path[1] == '\\') ||
            (path[0] == '/' && path[1] == '/'));
}


std::vector<std::string> split_paths(std::string_view text) {
    std::vector<std::string> parts;
    std::size_t begin = 0;
    while (begin <= text.size()) {
        std::size_t end = text.find(';', begin);
        if (end == std::string_view::npos) end = text.size();
        if (end > begin) parts.emplace_back(text.substr(begin, end - begin));
        if (end == text.size()) break;
        begin = end + 1;
    }
    return parts;
}


// 候选路径按 canonical 路径去重（Windows 下大小写不敏感）。
std::string canonical_module_key(std::string_view path) {
    std::string key(path);
    std::replace(key.begin(), key.end(), '/', '\\');
    auto wide = common::utf8_to_wide(key);
    if (wide.ok()) {
        std::error_code error;
        const auto canonical =
            std::filesystem::weakly_canonical(wide.value(), error);
        if (!error) {
            auto utf8 = common::wide_to_utf8(canonical.wstring());
            if (utf8.ok()) key = utf8.value();
        }
    }
    return common::ascii_lower_copy(std::move(key));
}


std::string candidate_list_text(const ModuleFileResolution& resolution,
                                std::size_t begin) {
    std::string text;
    for (std::size_t i = begin; i < resolution.candidates.size(); ++i) {
        const ModuleFileCandidate& candidate = resolution.candidates[i];
        text += "  ";
        text += std::to_string(i + 1);
        text += ") ";
        text += candidate.path;
        text += "（来源=";
        text += module_source_label(candidate.source);
        text += "，";
        text += std::to_string(candidate.size);
        text += " B，FILETIME ";
        text += std::to_string(candidate.file_time);
        text += "）\n";
    }
    return text;
}


std::vector<std::string> module_env_directories() {
    std::vector<std::string> directories;
    if (const char* env = std::getenv("ET_ECOM_DIR");
        env != nullptr && *env != '\0') {
        for (std::string& part : split_paths(env)) {
            directories.push_back(std::move(part));
        }
    }
    return directories;
}


// R30-R4 T2 核心：按 §4.1 顺序收集候选、去重、多候选裁决。
ModuleFileResolution resolve_module_impl(
    std::string_view spec, std::string_view project_dir,
    const std::vector<std::string>* search_dirs,
    std::uint32_t record_file_size, std::uint64_t record_file_time) {
    ModuleFileResolution resolution;
    std::string raw(spec);
    if (!raw.empty() && raw.front() == '$') raw.erase(raw.begin());
    if (raw.empty()) {
        resolution.missing = true;
        resolution.error = "模块缺失: 0x0C 记录路径为空（ECL -15 缺乏模块）";
        return resolution;
    }
    const bool absolute = is_absolute_path(raw);
    std::string absolute_raw = raw;
    // §4.4：Windows 绝对路径的正斜杠先规范化再查存在性（避免 `C:/...`
    // 在回退时失效）；诊断仍保留原文。
    if (absolute) {
        std::replace(absolute_raw.begin(), absolute_raw.end(), '/', '\\');
    }
    if (absolute && common::path_exists(absolute_raw)) {
        ModuleFileCandidate candidate;
        candidate.path = absolute_raw;
        candidate.source = ModuleSource::kAbsolute;
        if (auto size = common::file_size(absolute_raw); size.ok()) {
            candidate.size = size.value();
        }
        if (auto time = common::file_time(absolute_raw); time.ok()) {
            candidate.file_time = time.value();
        }
        resolution.path = candidate.path;
        resolution.source = candidate.source;
        resolution.candidates.push_back(std::move(candidate));
        return resolution;
    }
    const std::string name = file_name_of(raw);
    if (name.empty()) {
        resolution.missing = true;
        resolution.error = "模块缺失: \"" + raw +
                           "\" 不是有效文件名（ECL -15 缺乏模块）";
        return resolution;
    }
    if (absolute) resolution.original_path = raw;

    const std::vector<std::string> env_directories = module_env_directories();
    std::vector<SearchLocation> locations;
    const auto add_module_dirs = [&] {
        if (search_dirs == nullptr) return;
        for (const std::string& directory : *search_dirs) {
            if (directory.empty()) continue;
            locations.push_back(
                {directory,
                 absolute ? ModuleSource::kAbsoluteFallbackModuleDir
                          : ModuleSource::kModuleDir,
                 false});
        }
    };
    const auto add_project = [&] {
        if (project_dir.empty()) return;
        locations.push_back(
            {std::string(project_dir),
             absolute ? ModuleSource::kAbsoluteFallbackProject
                      : ModuleSource::kProjectDir,
             false});
    };
    const auto add_env = [&] {
        for (const std::string& directory : env_directories) {
            if (directory.empty()) continue;
            locations.push_back(
                {directory,
                 absolute ? ModuleSource::kAbsoluteFallbackEnv
                          : ModuleSource::kEnvDir,
                 false});
        }
    };
    // 统一降级层（--e-home/ECXX_E_HOME → 注册表 → ecxx.exe 目录）派生出的
    // `<root>\ecom`，插在 ET_ECOM_DIR 之后、旧硬编码之前。
    const auto add_auto_install = [&] {
        for (const std::string& directory : common::module_install_dirs()) {
            if (directory.empty()) continue;
            locations.push_back(
                {directory,
                 absolute ? ModuleSource::kAbsoluteFallbackAutoInstall
                          : ModuleSource::kAutoInstall,
                 false});
        }
    };
    const auto add_install = [&] {
        for (const char* directory :
             {"D:\\e\\ecom", "C:\\e\\ecom", "D:\\e\\ec", "C:\\e\\ec"}) {
            locations.push_back(
                {directory,
                 absolute ? ModuleSource::kAbsoluteFallbackInstall
                          : ModuleSource::kFallback,
                 true});
        }
    };
    // §4.1：绝对路径缺失时 --module-dir 优先（显式用户意图）；相对路径
    // 保持工程目录优先，--module-dir 位于工程目录之后、ET_ECOM_DIR 之前。
    // 不查 CWD，不查工程父/祖父目录（ECL 也不查，见 §2.3/§4.1）。
    if (absolute) {
        add_module_dirs();
        add_project();
        add_env();
        add_auto_install();
        add_install();
    } else {
        add_project();
        add_module_dirs();
        add_env();
        add_auto_install();
        add_install();
    }

    std::unordered_set<std::string> seen;
    for (const SearchLocation& location : locations) {
        std::vector<std::string> attempts;
        if (!location.name_only && !absolute) {
            attempts.push_back(common::path_join(location.directory, raw));
            if (name != raw) {
                attempts.push_back(common::path_join(location.directory, name));
            }
        } else {
            attempts.push_back(common::path_join(location.directory, name));
        }
        for (const std::string& candidate_path : attempts) {
            if (candidate_path.empty()) continue;
            if (!common::path_exists(candidate_path)) continue;
            if (!seen.insert(canonical_module_key(candidate_path)).second) {
                continue;
            }
            ModuleFileCandidate candidate;
            candidate.path = candidate_path;
            candidate.source = location.source;
            if (auto size = common::file_size(candidate_path); size.ok()) {
                candidate.size = size.value();
            }
            if (auto time = common::file_time(candidate_path); time.ok()) {
                candidate.file_time = time.value();
            }
            resolution.candidates.push_back(std::move(candidate));
        }
    }

    if (resolution.candidates.empty()) {
        resolution.missing = true;
        std::string tried;
        for (const SearchLocation& location : locations) {
            if (!tried.empty()) tried += "、";
            tried += location.directory;
        }
        if (tried.empty()) tried = "（无可用搜索目录）";
        // 硬错误契约要求文案含解析后的绝对路径（r31-ec-s3.md §5.3）。
        std::string resolved_hint;
        if (!project_dir.empty()) {
            const std::string candidate =
                common::path_join(project_dir, name);
            auto wide = common::utf8_to_wide(candidate);
            if (wide.ok()) {
                std::error_code error;
                const auto absolute = std::filesystem::absolute(
                    std::filesystem::path(wide.value()), error);
                if (!error) {
                    auto utf8 = common::wide_to_utf8(absolute.wstring());
                    if (utf8.ok()) {
                        resolved_hint =
                            "；解析后绝对路径: " + utf8.value();
                    }
                }
            }
        }
        resolution.error =
            "模块缺失: \"" + name + "\"（0x0C 路径 " + raw +
            "；ECL -15 缺乏模块）；已尝试: " + tried + resolved_hint +
            "。提示: 将 " + name +
            " 放到工程目录，或使用 --module-dir <目录>，或使用 --e-home "
            "<目录> / ECXX_E_HOME 指定易语言安装根，或在 IDE 中重存工程。";
        return resolution;
    }

    if (resolution.candidates.size() > 1) {
        // 多候选：先比较内容（SHA256），再按 0x0C 记录大小/时间裁决。
        bool sha_available = true;
        for (ModuleFileCandidate& candidate : resolution.candidates) {
            auto bytes = common::read_all(candidate.path);
            if (!bytes.ok()) {
                sha_available = false;
                continue;
            }
            candidate.sha256 = common::sha256_upper_hex(bytes.value());
        }
        bool same_content = sha_available;
        if (same_content) {
            const std::string& first = resolution.candidates.front().sha256;
            for (const ModuleFileCandidate& candidate : resolution.candidates) {
                if (common::ascii_lower_copy(candidate.sha256) != common::ascii_lower_copy(first)) {
                    same_content = false;
                    break;
                }
            }
        }
        if (same_content) {
            resolution.identical_duplicates = true;
        } else {
            std::size_t match_index = 0;
            std::size_t matches = 0;
            if (record_file_size != 0 || record_file_time != 0) {
                for (std::size_t i = 0; i < resolution.candidates.size(); ++i) {
                    const ModuleFileCandidate& candidate =
                        resolution.candidates[i];
                    if (record_file_size != 0 &&
                        candidate.size != record_file_size) {
                        continue;
                    }
                    if (record_file_time != 0 &&
                        candidate.file_time != record_file_time) {
                        continue;
                    }
                    ++matches;
                    match_index = i;
                }
            }
            if (matches == 1) {
                // 0x0C 记录唯一匹配：用它，并列出被跳过的候选。
                resolution.selected_by_record = true;
                if (match_index != 0) {
                    std::swap(resolution.candidates[0],
                              resolution.candidates[match_index]);
                }
                resolution.error =
                    "0x0C 记录大小/时间唯一匹配候选 " +
                    resolution.candidates.front().path +
                    "（记录 " + std::to_string(record_file_size) +
                    " B/FILETIME " + std::to_string(record_file_time) +
                    "）；已跳过:\n" +
                    candidate_list_text(resolution, 1);
            } else {
                resolution.ambiguous = true;
            }
        }
    }

    resolution.path = resolution.candidates.front().path;
    resolution.source = resolution.candidates.front().source;
    if (resolution.ambiguous) {
        resolution.error =
            "模块 \"" + name + "\" 有多个同名候选且内容不同:\n" +
            candidate_list_text(resolution, 0) +
            "请用 --module-dir 指定唯一目录，或删除多余副本。";
    }
    return resolution;
}


std::string resolve_module_path(
    std::string_view spec, std::string_view project_dir,
    const std::vector<std::string>* search_dirs) {
    return resolve_module_impl(spec, project_dir, search_dirs, 0, 0).path;
}



std::size_t find_segment(const container::Container& container,
                         std::uint32_t type_tag) {
    for (std::size_t i = 0; i < container.segment_count(); ++i) {
        if (container.segments()[i].type_tag == type_tag) return i;
    }
    return container.segment_count();
}


// 方法循环的 owner 类/窗口判定改用 merge_one_module 预建的 owner_kinds 表
// （见该函数注释）；这里保留单方法路径使用的窗口判定。
bool assembly_is_window(const ast::Program& program, std::uint32_t owner) {
    if (owner == 0) return false;
    for (const ast::Assembly& assembly : program.assemblies) {
        if (assembly.tag != owner) continue;
        return (assembly.tag >> 24) == 0x19u;
    }
    return false;
}


// 方法是否含真实实现体。ECL 声明桩（`__HIDDEN_TEMP_MOD__`/EPK）的六段固定
// 为 [4B 0][0][0][0][0][19B]，parse_e 把 19B 解析成“Block 包一个 Empty”：
// 只看 body 指针非 0 会把声明桩误判为有体，使“声明式模块”诊断静默丢失。
bool method_has_implementation(const ast::Program& program,
                               const ast::Method& method) {
    // parse_e 对 19B 空桩的表示：code_len=19、seg1..4 为空；seg0 在
    // 官方 .ec 中为 0 条记录，t2e/文本通路可能留 1 条零记录，两种都认。
    const bool declaration_stub =
        method.extra.code_len == 19 && method.extra.seg0.count <= 1 &&
        method.extra.seg1.count == 0 && method.extra.seg2.count == 0 &&
        method.extra.seg3.count == 0 && method.extra.seg4.count == 0;
    const ast::Stmt* body = ast::stmt_at(program, method.body);
    if (body == nullptr) {
        // R15-9：惰性 body parse 尚未解析。header 解析按原始六段填入
        // code_len/段条数；未解析时无法区分“0 条记录”和“1 条零记录”，
        // 因此对 seg1 也放宽到 <=1（真实 19B 方法体不会带段 1 记录）。
        const bool header_stub =
            method.extra.code_len == 19 && method.extra.seg0.count <= 1 &&
            method.extra.seg1.count <= 1 && method.extra.seg2.count == 0 &&
            method.extra.seg3.count == 0 && method.extra.seg4.count == 0;
        return !header_stub;
    }
    if (body->kind != ast::StmtKind::Block) return false;
    return !declaration_stub;
}


bool ref_is_load_call(const ast::Program& program, ast::RefId id) {
    const ast::Ref* ref = ast::ref_at(program, id);
    return ref != nullptr && ref->kind == ast::RefKind::Core &&
           ref->tag == kLoadWindowCoreTag;
}


ModuleUiMethodKind classify_module_ui_method_impl(
    const ast::Program& program, const ast::Method& method,
    const ModuleUiScanInfo* info) {
    if (assembly_is_window(program, method.owner)) {
        return ModuleUiMethodKind::WindowAssembly;
    }
    bool has_window_ref = false;
    bool unsafe_window_ref = false;
    bool control_ref = false;
    bool unresolved_const = false;
    bool struct_choose = false;
    const auto note_ref = [&](const ast::Ref* ref, bool allow_window) {
        if (ref == nullptr || ref->tag == 0) return;
        if (info != nullptr && info->constants != nullptr &&
            ref->kind == ast::RefKind::Constant &&
            info->constants->find(ref->tag) == info->constants->end()) {
            unresolved_const = true;
        }
        const std::uint32_t space = ref->tag >> 24;
        if (space == 0x52u) {
            has_window_ref = true;
            if (!allow_window) unsafe_window_ref = true;
        } else if (space == 0x16u || space == 0x26u) {
            // 控件/菜单单元 TAG：属性读写仍是 window-runtime P5 缺口。
            // 0x15（类成员/窗口程序集变量）由成员克隆与 0x400 合并路径
            // 重映射，不属于本规则的不安全集合。
            control_ref = true;
        }
    };
    // 选择(201)/多项选择(202) 的结构分支：ecxx 的 emit_struct_assign 只
    // 支持 202 的 1 基索引选择，201 的真/假分支与结构返回值尚未实现。
    // 命中时填充必然以 struct assignment type mismatch 降级，保持桩。
    const auto note_choose = [&](const ast::Expr& expr) {
        if (info == nullptr || info->var_types == nullptr) return;
        if (expr.kind != ast::ExprKind::CallExpr) return;
        const ast::Ref* ref = ast::ref_at(program, expr.ref);
        if (ref == nullptr || ref->kind != ast::RefKind::Core) return;
        if (ref->tag != 201u && ref->tag != 202u) return;
        if (expr.kids.count < 2) return;
        for (std::uint32_t i = 1; i < expr.kids.count; ++i) {
            const std::size_t index = expr.kids.begin + i;
            if (index >= program.arena.expr_children.size()) break;
            const ast::Expr* branch =
                ast::expr_at(program, program.arena.expr_children[index]);
            if (branch == nullptr || branch->kind != ast::ExprKind::RefExpr) {
                continue;
            }
            const ast::Ref* branch_ref = ast::ref_at(program, branch->ref);
            if (branch_ref == nullptr ||
                branch_ref->kind != ast::RefKind::Variable) {
                continue;
            }
            const auto found = info->var_types->find(branch_ref->tag);
            if (found == info->var_types->end()) continue;
            const std::uint32_t bare = found->second & ~0x20000000u;
            const std::uint32_t space = bare >> 24;
            if (space == 0x41u || space == 0x49u) {
                struct_choose = true;
            }
        }
    };
    std::function<void(ast::ExprId, int, bool)> walk_expr;
    std::function<void(ast::StmtId, int)> walk_stmt;
    // allow_window = 当前表达式是 `载入` 的第 1 实参（窗口对象 TAG 合法）。
    walk_expr = [&](ast::ExprId id, int depth, bool allow_window) {
        if (id == 0 || depth > 512) return;
        const ast::Expr* expr = ast::expr_at(program, id);
        if (expr == nullptr) return;
        note_ref(ast::ref_at(program, expr->ref), allow_window);
        note_choose(*expr);
        // 标量操作数（Member/Index 基址、CallExpr 接收者）不是载入实参。
        if (expr->expr_a != 0) walk_expr(expr->expr_a, depth + 1, false);
        if (expr->expr_b != 0) walk_expr(expr->expr_b, depth + 1, false);
        const bool load_call =
            expr->kind == ast::ExprKind::CallExpr &&
            ref_is_load_call(program, expr->ref);
        ast::for_each_expr_child_list(
            *expr, [&](const ast::Range& range, ast::ChildList list) {
                if (list != ast::ChildList::Expr) return;
                for (std::uint32_t i = 0; i < range.count; ++i) {
                    const std::size_t index = range.begin + i;
                    if (index >= program.arena.expr_children.size()) continue;
                    const bool first_load_arg = load_call && i == 0;
                    walk_expr(program.arena.expr_children[index], depth + 1,
                              first_load_arg);
                }
            });
    };
    walk_stmt = [&](ast::StmtId id, int depth) {
        if (id == 0 || depth > 512) return;
        const ast::Stmt* stmt = ast::stmt_at(program, id);
        if (stmt == nullptr) return;
        note_ref(ast::ref_at(program, stmt->ref), false);
        ast::for_each_stmt_expr_child(*stmt, [&](ast::ExprId child) {
            walk_expr(child, depth + 1, false);
        });
        const bool load_call =
            stmt->kind == ast::StmtKind::CallStmt &&
            ref_is_load_call(program, stmt->ref);
        // load_call 只可能是 CallStmt，其唯一的 Range 是 kids 表达式区间，
        // 因此按“首个 Expr 子节点”等价复现原来的 i == 0。
        bool first_expr = true;
        ast::for_each_stmt_child_node(
            program, *stmt, [&](ast::ChildNodeKind kind, std::uint32_t child) {
                if (kind == ast::ChildNodeKind::Stmt) {
                    walk_stmt(child, depth + 1);
                    return;
                }
                const bool first_load_arg = load_call && first_expr;
                first_expr = false;
                walk_expr(child, depth + 1, first_load_arg);
            });
    };
    walk_stmt(method.body, 0);
    // 只有引用 0x52 窗口对象的方法才是“UI 方法”。普通方法里出现
    // 0x15/0x16/0x26（如控件句柄值）沿用既有填充路径，不受本规则影响；
    // 附加护栏也只对 UI 方法生效。
    if (!has_window_ref) return ModuleUiMethodKind::NotUi;
    if (control_ref) return ModuleUiMethodKind::UnsafeControlRef;
    if (unresolved_const) return ModuleUiMethodKind::UnsafeUnresolvedConst;
    if (struct_choose) return ModuleUiMethodKind::UnsafeStructChoose;
    if (unsafe_window_ref) return ModuleUiMethodKind::UnsafeWindowRef;
    return ModuleUiMethodKind::SafeLoadOnly;
}


// 模块类型/程序集成员表里是否包含全部访问过的成员 TAG。
bool module_type_has_members(const ast::Program& module,
                             std::uint32_t owner,
                             const std::vector<std::uint32_t>& member_tags) {
    if (owner == 0 || member_tags.empty()) return false;
    const ast::Range* members = nullptr;
    for (const ast::TypeDecl& type : module.types) {
        if (type.tag == owner) {
            members = &type.members;
            break;
        }
    }
    if (members == nullptr) {
        for (const ast::Assembly& assembly : module.assemblies) {
            if (assembly.tag == owner) {
                members = &assembly.members;
                break;
            }
        }
    }
    if (members == nullptr) return false;
    if (members->begin > module.vars.size() ||
        members->count > module.vars.size() - members->begin) {
        return false;
    }
    for (const std::uint32_t wanted : member_tags) {
        bool found = false;
        for (std::uint32_t i = 0; i < members->count; ++i) {
            if (module.vars[members->begin + i].tag == wanted) {
                found = true;
                break;
            }
        }
        if (!found) return false;
    }
    return true;
}


// 为“无实现体/外部桩”的降级方法补一个默认返回值语句：这些方法声明了
// 返回类型但实现不可得（EPK 19B 声明桩、模块引用了方法表外 TAG）。不补
// 会让返回值检查报 ECL_10022（声明返回但无返回数据），阻断整个工程；
// 补默认值后按“返回零值”降级，并在导入告警中显式记录。
// 自定义类型无法构造默认值，退化为无返回类型（调用点若把结果当数据使用
// 会由后续检查单独报告）。
//
// keep_ret：0x0D 外部易包方法（EPK 19B 声明桩）的签名就是运行期派发键
// 的来源，消费者声明的返回类型必须原样保留（否则结构返回值在调用点被
// 当成无类型，`emit_struct_assign` 报 type mismatch，0x0444701B）。此
// 类方法不执行本地体，补 `Return Empty`（推断类型 unknown，放行返回
// 完备性检查）即可；其余无实现体方法保持“自定义 ret 清零”的既有降级。
//
// C10-1：合成的 `Return` 打 ast::kStmtSyntheticReturn 内部标记，让
// return_check 区分“声明桩占位返回值”与用户显式 `返回 ()`（后者结构/
// 类返回仍报 10044）。标记不序列化；t2e/rebuild-e 写回后的 `.e` 由
// return_check 按“声明桩唯一语句”形态识别。
void append_default_return(ast::Program& program, ast::Method& method,
                           bool keep_ret) {
    if (method.ret_type == 0) return;
    const std::uint32_t code = method.ret_type & ~0x20000000u;
    ast::Expr literal;
    literal.kind = ast::ExprKind::Literal;
    switch (code) {
        case 0x80000000u:  // 通用型：整数 0 可赋给通用型
        case 0x80000101u:  // 字节
        case 0x80000201u:  // 短整数
        case 0x80000301u:  // 整数
        case 0x80000401u:  // 长整数
            literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
            literal.value = 0;
            break;
        case 0x80000501u:  // 小数
        case 0x80000601u:  // 双精度
            literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Double);
            literal.value = 0;
            break;
        case 0x80000002u:  // 逻辑
            literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Bool);
            literal.value = 0;
            break;
        case 0x80000003u:  // 日期时间
            literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Date);
            literal.value = 0;
            break;
        case 0x80000004u:  // 文本
            literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Text);
            literal.text = program.arena.strings.intern(std::string_view{});
            break;
        case 0x80000005u:  // 字节集
            literal.lit_kind =
                static_cast<std::uint8_t>(ast::LitKind::ByteSet);
            literal.value = 0;
            break;
        case 0x80000006u:  // 子程序指针
            literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::SubPtr);
            literal.value = 0;
            break;
        default:
            // 自定义结构/类/库类型：外部易包声明桩保留声明返回类型；
            // 其余（真缺实现体）沿用清零降级。
            if (!keep_ret) {
                method.ret_type = 0;
                return;
            }
            literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Empty);
            break;
    }
    program.arena.exprs.push_back(literal);
    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    // 内部标记：这是 bind 合成的默认返回，不是用户书写的 `返回 ()`。
    // return_check 对“合成 Empty + 结构/类/库返回类型”放行；用户显式
    // `返回 ()` 无该标记，仍按 10044 拒绝。不参与任何序列化。
    ret.u8a = ast::kStmtSyntheticReturn;
    ret.expr_a = static_cast<ast::ExprId>(program.arena.exprs.size());
    program.arena.stmts.push_back(ret);
    const ast::StmtId ret_id =
        static_cast<ast::StmtId>(program.arena.stmts.size());
    ast::Stmt* root = ast::stmt_at(program, method.body);
    if (root == nullptr || root->kind != ast::StmtKind::Block) {
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        program.arena.stmts.push_back(block);
        method.body = static_cast<ast::StmtId>(program.arena.stmts.size());
        root = ast::stmt_at(program, method.body);
    }
    if (root == nullptr) return;
    std::vector<ast::StmtId> ids;
    ids.reserve(root->kids.count + 1);
    for (std::uint32_t i = 0; i < root->kids.count; ++i) {
        const std::size_t index = root->kids.begin + i;
        if (index < program.arena.stmt_children.size()) {
            ids.push_back(program.arena.stmt_children[index]);
        }
    }
    ids.push_back(ret_id);
    const std::uint32_t begin =
        static_cast<std::uint32_t>(program.arena.stmt_children.size());
    program.arena.stmt_children.insert(program.arena.stmt_children.end(),
                                       ids.begin(), ids.end());
    root->kids = {begin, static_cast<std::uint32_t>(ids.size())};
}




// 支持库 GUID 规范化（去分隔符、小写）：`.e` 库表与 libmeta 两种来源统一
// 比较口径。定义在 ConsumerLibrarySet 之前，供登记去重复用。
std::string normalize_library_guid(std::string_view guid) {
    return common::normalize_guid(guid, /*strip_tab=*/false);
}


// 模块 `.ec` 引用、消费者库表未声明的库：登记到 Program::module_libraries
// （内部表，不进入 .e/t2e 的消费者库表）。返回内部表下标；空名返回
// kNoModuleLibrary。按短名大小写不敏感、且按 GUID 去重，同一库被多个
// 模块引用只登记一次。消费者表里已有的同名库永远不会走到这里（lib_map
// 会直接映射）。
std::uint16_t register_module_library(ast::Program& consumer,
                                      std::string_view short_name,
                                      std::string_view guid) {
    if (short_name.empty()) return ast::kNoModuleLibrary;
    const std::string wanted = common::ascii_lower_copy(std::string(short_name));
    for (std::size_t i = 0; i < consumer.libraries.size(); ++i) {
        const std::string name(
            ast::string_at(consumer, consumer.libraries[i]));
        if (common::ascii_lower_copy(name) == wanted) {
            // 竞态兜底：调用方应先按 lib_map 命中消费者表；若走到这里，
            // 返回 kNoModuleLibrary 让调用方按原下标处理。
            return ast::kNoModuleLibrary;
        }
    }
    for (std::size_t i = 0; i < consumer.module_libraries.size(); ++i) {
        const std::string name(
            ast::string_at(consumer, consumer.module_libraries[i]));
        if (common::ascii_lower_copy(name) == wanted) {
            return static_cast<std::uint16_t>(i);
        }
    }
    // C22-5：同一 GUID 换短名（shell/PBShell）只登记一次。libmeta 进程内
    // 缓存，开销只在“消费者库表未命中”的兜底路径发生。
    const std::string wanted_guid = normalize_library_guid(guid);
    if (!wanted_guid.empty()) {
        for (std::size_t i = 0; i < consumer.module_libraries.size(); ++i) {
            const std::string name(
                ast::string_at(consumer, consumer.module_libraries[i]));
            if (name.empty()) continue;
            auto loaded = libmeta::load_library(name);
            if (!loaded.ok()) continue;
            if (normalize_library_guid(loaded.value()->guid) == wanted_guid) {
                return static_cast<std::uint16_t>(i);
            }
        }
    }
    const std::uint16_t index =
        static_cast<std::uint16_t>(consumer.module_libraries.size());
    consumer.module_libraries.push_back(consumer.arena.strings.intern(
        std::string(short_name)));
    return index;
}



ConsumerLibrarySet build_consumer_library_set(const ast::Program& consumer,
                                              std::string_view project_dir) {
    ConsumerLibrarySet set;
    set.project_dir = std::string(project_dir);
    set.names.reserve(consumer.libraries.size());
    for (std::size_t i = 0; i < consumer.libraries.size(); ++i) {
        const std::string name(
            ast::string_at(consumer, consumer.libraries[i]));
        set.names.push_back(name);
        set.add(name, {}, i);
    }
    // `.e` 0x300 库表带 GUID（无 I/O）；缺失项按需走 libmeta 兜底。
    for (const ast::SupportLibDeclaration& declaration :
         consumer.library_declarations) {
        if (declaration.index >= consumer.libraries.size()) continue;
        const std::string guid(
            ast::string_at(consumer, declaration.guid));
        if (guid.empty()) continue;
        const std::string name =
            declaration.short_name != 0
                ? std::string(ast::string_at(consumer,
                                             declaration.short_name))
                : set.names[declaration.index];
        set.add(name, guid, declaration.index);
    }
    return set;
}


// 模块 `.ec` 库表条目 GUID：优先 0x300 库表声明（`.e`/`.ec` 均带），
// 缺失时按短名读本机 .fne（libmeta 进程内缓存）。只在短名未命中时调用。
std::string module_library_guid(const ast::Program& module,
                                std::size_t index) {
    for (const ast::SupportLibDeclaration& declaration :
         module.library_declarations) {
        if (declaration.index != index || declaration.guid == 0) continue;
        const std::string guid(
            ast::string_at(module, declaration.guid));
        if (!guid.empty()) return guid;
    }
    if (index < module.libraries.size()) {
        const std::string name(
            ast::string_at(module, module.libraries[index]));
        if (!name.empty()) {
            auto loaded = libmeta::load_library(name);
            if (loaded.ok()) return loaded.value()->guid;
        }
    }
    return {};
}


ModuleLibraryDeps analyze_module_library_deps(
    const ast::Program& program, const ConsumerLibrarySet* consumer_libs) {
    ModuleLibraryDeps deps;
    deps.foreign.assign(program.methods.size(), 0);
    deps.callees.resize(program.methods.size());
    // 模块库下标 → GUID（仅短名不匹配、需要 GUID 兜底时读取；libmeta
    // 进程内缓存，重复模块不会反复 LoadLibrary）。
    std::unordered_map<std::uint16_t, std::string> lib_guid_cache;
    const auto library_guid = [&](std::uint16_t lib) -> std::string {
        const auto cached = lib_guid_cache.find(lib);
        if (cached != lib_guid_cache.end()) return cached->second;
        std::string guid;
        if (lib < program.libraries.size()) {
            const std::string name(ast::string_at(program, program.libraries[lib]));
            if (!name.empty()) {
                auto loaded = libmeta::load_library(name);
                if (loaded.ok()) guid = loaded.value()->guid;
            }
        }
        lib_guid_cache.emplace(lib, guid);
        return guid;
    };
    for (std::size_t mi = 0; mi < program.methods.size(); ++mi) {
        const ast::Method& method = program.methods[mi];
        bool foreign = false;
        std::vector<std::uint32_t>& callees = deps.callees[mi];
        const auto note_ref = [&](ast::RefId id) {
            const ast::Ref* ref = ast::ref_at(program, id);
            if (ref == nullptr) return;
            if (ref->lib == kLibUser) {
                if (ref->kind == ast::RefKind::Method && ref->tag != 0) {
                    callees.push_back(ref->tag);
                }
                return;
            }
            if (ref->lib == 0) return;  // krnln
            if (consumer_libs != nullptr &&
                ref->lib < program.libraries.size()) {
                const std::string name(
                    ast::string_at(program, program.libraries[ref->lib]));
                if (consumer_libs->contains(name, library_guid(ref->lib))) {
                    return;  // 消费者已声明该库：可填充
                }
            }
            foreign = true;
        };
        std::function<void(ast::StmtId, int)> ws;
        std::function<void(ast::ExprId, int)> we;
        we = [&](ast::ExprId id, int d) {
            if (id == 0 || d > 512) return;
            const ast::Expr* e = ast::expr_at(program, id);
            if (e == nullptr) return;
            note_ref(e->ref);
            if (e->expr_a) we(e->expr_a, d + 1);
            if (e->expr_b) we(e->expr_b, d + 1);
            ast::for_each_expr_child_list(*e, [&](const ast::Range& r,
                                                  ast::ChildList list) {
                if (list != ast::ChildList::Expr) return;
                for (std::uint32_t i = 0; i < r.count; ++i) {
                    we(program.arena.expr_children[r.begin + i], d + 1);
                }
            });
        };
        ws = [&](ast::StmtId id, int d) {
            if (id == 0 || d > 512) return;
            const ast::Stmt* st = ast::stmt_at(program, id);
            if (st == nullptr) return;
            note_ref(st->ref);
            ast::for_each_stmt_expr_child(
                *st, [&](ast::ExprId child) { we(child, d + 1); });
            ast::for_each_stmt_child_list(*st, [&](const ast::Range& r,
                                                   ast::ChildList list) {
                for (std::uint32_t i = 0; i < r.count; ++i) {
                    const std::size_t index = r.begin + i;
                    if (list == ast::ChildList::Stmt &&
                        index < program.arena.stmt_children.size()) {
                        ws(program.arena.stmt_children[index], d + 1);
                    } else if (list == ast::ChildList::Expr &&
                               index < program.arena.expr_children.size()) {
                        we(program.arena.expr_children[index], d + 1);
                    } else if (list == ast::ChildList::Case &&
                               index < program.arena.cases.size()) {
                        const ast::Case& item = program.arena.cases[index];
                        for (std::uint32_t j = 0; j < item.cond.count; ++j) {
                            we(program.arena.expr_children[item.cond.begin + j],
                               d + 1);
                        }
                        for (std::uint32_t j = 0; j < item.body.count; ++j) {
                            ws(program.arena.stmt_children[item.body.begin + j],
                               d + 1);
                        }
                    }
                }
            });
        };
        ws(method.body, 0);
        deps.foreign[mi] = foreign ? 1 : 0;
    }
    std::unordered_map<std::uint32_t, std::size_t> by_tag;
    by_tag.reserve(program.methods.size() * 2 + 1);
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        by_tag.emplace(program.methods[i].tag, i);
    }
    // 固定点传播（迭代到稳定；边数为方法引用数，非 O(n²)）。
    bool changed = true;
    while (changed) {
        changed = false;
        for (std::size_t i = 0; i < program.methods.size(); ++i) {
            if (deps.foreign[i]) continue;
            for (const std::uint32_t tag : deps.callees[i]) {
                const auto found = by_tag.find(tag);
                if (found != by_tag.end() && deps.foreign[found->second]) {
                    deps.foreign[i] = 1;
                    changed = true;
                    break;
                }
            }
        }
    }
    return deps;
}


std::string hidden_name(std::size_t module_index, const char* kind,
                        std::uint32_t old_tag) {
    return "__ecmod" + std::to_string(module_index) + "_" + kind + "_" +
           hex8(old_tag);
}


// R20/A5：`__ecmod<序号>_<kind>_<HEX8(old_tag)>` 隐藏名的“kind_HEX8”键。
// 只接受 t2e 的整串隐藏名格式（序号为至少一位数字、kind 单字符、8 位大写
// 十六进制），不做前缀匹配，避免把用户自定义的 `__ecmod...` 符号当声明桩。
// 返回空串表示不是该格式。
std::string hidden_stub_key(std::string_view name, char kind) {
    static constexpr std::string_view kPrefix = "__ecmod";
    if (name.size() < kPrefix.size() + 1 + 1 + 1 + 8) return {};
    if (name.substr(0, kPrefix.size()) != kPrefix) return {};
    std::size_t pos = kPrefix.size();
    const std::size_t digits_begin = pos;
    while (pos < name.size() && name[pos] >= '0' && name[pos] <= '9') ++pos;
    if (pos == digits_begin) return {};
    if (pos >= name.size() || name[pos] != '_') return {};
    ++pos;
    if (pos >= name.size() || name[pos] != kind) return {};
    ++pos;
    if (pos >= name.size() || name[pos] != '_') return {};
    ++pos;
    if (name.size() - pos != 8) return {};
    for (std::size_t i = pos; i < name.size(); ++i) {
        const char c = name[i];
        const bool hex = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F');
        if (!hex) return {};
    }
    return std::string(1, kind) + "_" + std::string(name.substr(pos));
}


// 模块类名与消费者 0x0C 声明可能差一个前导 `_`：IDE 在消费者 `.e` 里给
// 与本地符号/其他模块同名的类加下划线前缀（实测 client 模块 4 的
// `正则表达式类` 在消费者侧为 `_正则表达式类`）。匹配前统一剥掉。
std::string normalized_name(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size() && text[begin] == '_') ++begin;
    return std::string(text.substr(begin));
}


// 模块记录里的路径可能带 `$` 前缀（`$mod.ec`），比较时统一去掉。
std::string strip_dollar(std::string_view path) {
    std::size_t begin = 0;
    while (begin < path.size() && path[begin] == '$') ++begin;
    return std::string(path.substr(begin));
}


// 消费者 .e 是否已有对应模块的 0x0C 记录（IDE 声明格式或已内联格式）。
// 只有存在记录时才尝试“已内联”判定，避免 txt 工程/普通 .e 误判。
bool consumer_has_module_record(std::string_view module_path,
                                std::string_view module_name) {
    return find_consumer_module_record(module_path, module_name) != nullptr;
}


// 环境开关取值：`1|yes|true|on` 为真，`0|no|false|off`/空串为假。
// 未设置由调用方决定默认值（ECL 对齐的路径默认开启）。
bool env_flag_value(const char* raw) {
    if (raw == nullptr) return false;
    std::string value(raw);
    for (char& ch : value) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return !value.empty() && value != "0" && value != "no" &&
           value != "false" && value != "off";
}


// 开关：按名/记录空间把模块实现填入消费者声明桩。ECL 实测确实填充：
// 编译 IDE 0x0C 消费者时逐条输出 `正在编译易模块"…"`（.ec 缺失直接报
// `错误:-15 缺乏模块`；静态编译进入模块方法体后报 10148 等），说明模块
// `.ec` 是编译输入，必须填入真实实现体才能与 ECL 行为一致。
// 旧代码默认关闭的理由（client 填充会在数据布局阶段因模块私有类型含
// 组件成员 exit 3）已被组件字段 8B 批修复；裁剪判据同时改为 0x0C 记录
// 区间与声明桩 TAG 求交（见 module_declares_consumer_symbols），因此默认
// 开启。`ECXX_MODULE_FILL=0|no|false|off` 保留调试回退（回退为旧的
// “按 TAG 交集裁剪不可达模块”路径）；空串/未设置都按默认开启处理。
bool module_fill_enabled() {
    const char* raw = std::getenv("ECXX_MODULE_FILL");
    if (raw == nullptr || *raw == '\0') return true;
    return env_flag_value(raw);
}


// 是否连“方法体引用非 krnln 静态库命令”的声明桩也填充（2394 个 vs 1218
// 个）。默认开启（ECL 不区分方法体引用哪个库，全部编译）；旧 VC6 静态库
// 的 CRT 由链接层 G2c 兼容重试补齐。`ECXX_MODULE_FILL_FOREIGN=0` 可显式
// 关闭，仅保留旧静态库依赖会打断链接时的保守降级。
bool module_fill_foreign_enabled() {
    if (!module_fill_enabled()) return false;
    const char* raw = std::getenv("ECXX_MODULE_FILL_FOREIGN");
    return raw == nullptr ? true : env_flag_value(raw);
}


// 按需克隆 IDE 私有类（消费者 0x0C 未声明的 0x49 程序集）开关。默认开启；
// `ECXX_MODULE_PRIVATE_CLASS=0|no|false|off` 完全回退到旧的 skip + 悬空
// stub 路径（用于对比产物/定位回归）。FILL=0 时也不克隆。
bool module_private_class_enabled() {
    if (!module_fill_enabled()) return false;
    const char* raw = std::getenv("ECXX_MODULE_PRIVATE_CLASS");
    return raw == nullptr ? true : env_flag_value(raw);
}


// 声明桩按“消费者类 → 模块类 → 基类链”最近优先解析。关闭后回到旧的
// 全模块按名匹配（owner 名消歧，仍可能产生同名多候选）。
bool module_stub_chain_enabled() {
    if (!module_private_class_enabled()) return false;
    const char* raw = std::getenv("ECXX_MODULE_STUB_CHAIN");
    return raw == nullptr ? true : env_flag_value(raw);
}


// 方法级 TAG 别名：被消费者声明桩使用的模块私有类方法克隆到私有类，
// 消费者桩保留 19B 空声明并由 result.tag_map 指向克隆。关闭后回到旧的
// 就地填充（私有基类方法填进消费者派生类壳）。
bool module_method_alias_enabled() {
    if (!module_private_class_enabled()) return false;
    const char* raw = std::getenv("ECXX_MODULE_METHOD_ALIAS");
    if (raw == nullptr) return true;
    std::string value(raw);
    for (char& ch : value) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    // `minimal` 也视为开启（当前实现即最小/完整同一套别名；保留取值兼容）。
    if (value == "minimal") return true;
    return env_flag_value(raw);
}


// 私有类虚方法覆盖链入队：同一 (类继承树, 方法名, 签名) 组内任一方法被
// 克隆/填充时，组内已进入布局的私有类方法一并克隆，保证虚分派目标存在。
bool module_override_chain_enabled() {
    if (!module_private_class_enabled()) return false;
    const char* raw = std::getenv("ECXX_MODULE_OVERRIDE_CHAIN");
    return raw == nullptr ? true : env_flag_value(raw);
}


// CLASS-MODEL 2b-1：模块类 vtable 槽序所需的完整方法声明序。
// 开启时进入 vtable 的私有类会强制克隆全部 cloneable 方法（含消费者
// 未声明/未调用的基类方法），保证槽号与 ECL 一致。默认开启；
// `ECXX_CLASS_MODEL_VTABLE=0|no|false|off` 回退 2a（仅闭包可达克隆）。
bool class_model_vtable_enabled() {
    const char* raw = std::getenv("ECXX_CLASS_MODEL_VTABLE");
    if (raw == nullptr || *raw == '\0') return true;
    return env_flag_value(raw);
}


// ---------- R15-5：方法级惰性解析/合并开关 ----------
// 总开关 `ECXX_LAZY_MERGE=0` 立即回到 eager（全量合并/克隆/扫描）；各子项
// 另有独立开关便于定位。默认开启。惰性路径只在 IDE 0x0C 声明格式的模块
// 导入中生效，`check`/`t2e`/`e2t`/`obj` 等通路仍由调用方保持 eager。
bool lazy_merge_enabled() {
    const char* raw = std::getenv("ECXX_LAZY_MERGE");
    if (raw == nullptr || *raw == '\0') return true;
    return env_flag_value(raw);
}


// M0：全量 parse 后只 merge/发射活方法（模块内调用图 + 消费者入口边）。
bool lazy_methods_enabled() {
    if (!lazy_merge_enabled()) return false;
    const char* raw = std::getenv("ECXX_LAZY_METHODS");
    if (raw == nullptr || *raw == '\0') return true;
    return env_flag_value(raw);
}


// D1：常量/类型/DLL/全局声明按实际使用裁剪后再克隆。
bool lazy_declarations_enabled() {
    if (!lazy_merge_enabled()) return false;
    const char* raw = std::getenv("ECXX_LAZY_DECLS");
    if (raw == nullptr || *raw == '\0') return true;
    return env_flag_value(raw);
}


// M1：只克隆活方法子图（不再整棵模块 arena 无条件克隆）。
bool lazy_bodies_enabled() {
    if (!lazy_merge_enabled()) return false;
    const char* raw = std::getenv("ECXX_LAZY_BODIES");
    if (raw == nullptr || *raw == '\0') return true;
    return env_flag_value(raw);
}


// R15-9：模块方法体惰性解析。开启后模块先只解析声明/方法头，再按“消费者
// 引用的声明桩 + 窗口事件 + 窗口程序集 + UI 静态窗口引用 + 模块内调用/类型
// 闭包”按需解析 body；未被任何活根触达的方法体保持未解析（必然不可达）。
// `ECXX_LAZY_BODY_PARSE=0` 回退到全量 body parse（R15-5 行为）。
bool lazy_body_parse_enabled() {
    if (!lazy_merge_enabled()) return false;
    const char* raw = std::getenv("ECXX_LAZY_BODY_PARSE");
    if (raw == nullptr || *raw == '\0') return true;
    return env_flag_value(raw);
}


// R15-10：body 闭包扫描时建立活性图（TAG/owner 索引、活类/活类型集合、
// 活方法调用边与 EPK Method 边），供 EPK 边扫描与私有类闭包复用。
// `ECXX_LAZY_GRAPH=0` 回退到各阶段自行遍历（A/B 用）。
bool lazy_graph_enabled() {
    if (!lazy_body_parse_enabled()) return false;
    const char* raw = std::getenv("ECXX_LAZY_GRAPH");
    if (raw == nullptr || *raw == '\0') return true;
    return env_flag_value(raw);
}


// C19-7/R17-4B：`consumer_names`（0x500 符号名）纯同名兜底种子只允许命中
// 消费者可见（可复用）类与闭包必需的私有类（基类链/成员类型/签名类型，
// 见 `expand_always`）。此前“名字相同即入队”会把大量私有类整类拉活
// （client 337 个私有类 / 9,377 个方法 / 5.15MB，占 body parse 约 40%），
// 但私有类对消费者不可见，0x500 名字不可能指向它们。
// 默认开启；`ECXX_LAZY_NAME_SEED=0` 回退旧的宽种子（仅 A/B/定位用）。
bool lazy_name_seed_gate_enabled() {
    if (!lazy_body_parse_enabled()) return false;
    const char* raw = std::getenv("ECXX_LAZY_NAME_SEED");
    if (raw == nullptr || *raw == '\0') return true;
    return env_flag_value(raw);
}


// R20-R3 方案 A（临时副本实验）：类 owner 声明桩的“同名+同形参”兜底
// 只允许命中 `expand_always`（消费者可见/可复用类 + 基类链 + 成员/签名
// 类型里的私有类）。其余私有类不再因兜底整类拉活。
// 默认开启；`ECXX_LAZY_CLASS_STUB_FALLBACK=0` 回退旧的宽兜底（A/B 用）。
bool lazy_class_stub_fallback_gate_enabled() {
    if (!lazy_body_parse_enabled()) return false;
    const char* raw = std::getenv("ECXX_LAZY_CLASS_STUB_FALLBACK");
    if (raw == nullptr || *raw == '\0') return true;
    return env_flag_value(raw);
}


// LinkPlan 动态类方法取址 helper 的识别口径（与 codegen/link_plan.cpp 一致，
// 见 is_dynamic_class_method_helper）。模块内出现这类方法时按“整类可能被
// 动态取址”保守回退：解析该模块全部方法体，避免漏掉运行期按槽号调用的
// 类方法。
bool is_dynamic_class_method_helper_name(std::string_view name) {
    if (name.find("调用类方法") != std::string_view::npos) return true;
    if (name.find("方法地址") == std::string_view::npos) return false;
    return name.find("取") != std::string_view::npos ||
           name.find("构造") != std::string_view::npos;
}


std::string trim_ascii(std::string_view text) {
    return common::trim_ascii_copy(text, common::TrimAscii::kSpaceTabCrLf);
}

}  // namespace module_import_detail
}  // namespace ecxx::bind
