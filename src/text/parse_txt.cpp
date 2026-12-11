// ecxx — 文本工程 → 未绑定态 AST（批 53 按职责拆分的入口 TU）。
//
// 词法/表达式/声明/语句/名字解析/TAG 回填分别位于 parse_txt_lexer.cpp、
// parse_txt_expr.cpp、parse_txt_decl.cpp、parse_txt_stmt.cpp、
// parse_txt_resolve.cpp、tagmap_apply.cpp、array_hint_apply.cpp。
#include "text/parse_txt.h"

#include "text/array_hint_apply.h"
#include "text/parse_txt_internal.h"
#include "text/tagmap_apply.h"

namespace ecxx::text {

// W11：字面量数组 hint 判定拆到 ArrayHintApplier（规则/顺序不变）。
void ProjectParser::apply_array_hints() {
    ArrayHintApplier applier(result_.program, library_names_, libmeta_set_);
    applier.run();
}

// 严格回环 tagmap 回填拆到 TagmapApplier（回填顺序/匹配规则不变）。
void ProjectParser::apply_tagmap() {
    TagmapApplier applier(result_, builder_, project_dir_, strict_,
                          assembly_file_order_, type_ids_, module_type_ids_,
                          class_assembly_tags_);
    applier.run();
}

// CLASS-MODEL 2b：文本方法出现顺序即类方法声明序。`parse_e`/模块导入
// 已填充的 `method_decl_tags`（.e/.ec 程序集方法表原始顺序）保持不动；
// 仅对文本工程的程序集按 `assembly.methods` 区间（文本中出现顺序）生成。
// 这样 t2e 与直接编译 txt 走同一份 AST 顺序，vtable 槽序一致。
void ProjectParser::record_text_method_decl_order() {
    for (ast::Assembly& assembly : result_.program.assemblies) {
        if (!assembly.method_decl_tags.empty()) continue;
        const std::uint32_t begin = assembly.methods.begin;
        const std::uint32_t count = assembly.methods.count;
        if (count == 0) continue;
        if (begin > result_.program.methods.size() ||
            count > result_.program.methods.size() - begin) {
            continue;  // 区间越界由既有绑定/校验报错，这里不静默修正。
        }
        assembly.method_decl_tags.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            assembly.method_decl_tags.push_back(
                result_.program.methods[begin + i].tag);
        }
    }
}

common::Result<ParseTxtProject> ProjectParser::run() {
    std::error_code error;
    const std::filesystem::path root = path_from_utf8(project_dir_);
    if (!std::filesystem::exists(root, error)) {
        return common::Status::failure("工程目录不存在: " + project_dir_);
    }
    if (!std::filesystem::is_directory(root, error)) {
        return common::Status::failure("不是目录: " + project_dir_);
    }
    const bool trace = std::getenv("ECXX_TXT_TRACE") != nullptr;
    auto last = std::chrono::steady_clock::now();
    const auto mark = [trace, &last](const char* name) {
        if (!trace) return;
        const auto now = std::chrono::steady_clock::now();
        std::fprintf(stderr, "txt-trace: %s=%.3fms\n", name,
                     std::chrono::duration<double, std::milli>(now - last)
                         .count());
        last = now;
    };
    if (auto status = load_config(); !status.ok()) return status;
    mark("load_config");
    if (auto status = load_root_files(); !status.ok()) return status;
    mark("load_root_files");
    if (auto status = load_code_files(); !status.ok()) return status;
    mark("load_code_files");
    if (auto status = load_windows_and_resources(); !status.ok()) return status;
    mark("load_windows_and_resources");
    if (options_.module_declarations) {
        if (auto status = load_module_declarations(); !status.ok()) {
            return status;
        }
        mark("load_module_declarations");
    }

    std::size_t estimated_lines = 0;
    for (const SourceFile& file : code_files_) estimated_lines += file.lines.size();
    for (const SourceFile& file : mixed_root_files_) {
        estimated_lines += file.lines.size();
    }
    estimated_lines += globals_file_.lines.size() + consts_file_.lines.size() +
                       types_file_.lines.size() + dlls_file_.lines.size();
    for (const ModuleText& module : module_texts_) {
        estimated_lines += module.globals_file.lines.size() +
                           module.consts_file.lines.size() +
                           module.types_file.lines.size() +
                           module.dlls_file.lines.size();
        for (const SourceFile& file : module.code_files) {
            estimated_lines += file.lines.size();
        }
    }
    result_.program.arena.reserve(estimated_lines * 2 + 64,
                                  estimated_lines * 3 + 64,
                                  estimated_lines + 64);

    prescan_types();
    mark("prescan_types");
    parse_global_file(globals_file_);
    parse_const_file(consts_file_);
    parse_type_file(types_file_);
    parse_dll_file(dlls_file_);
    // 工程根目录的混写文件排在标准声明文件之后、代码文件之前。
    for (const SourceFile& file : mixed_root_files_) parse_mixed_file(file);
    mark("parse_decl_files");
    for (const SourceFile& file : code_files_) {
        if (needs_mixed_parse(file)) {
            parse_mixed_file(file);
        } else {
            parse_code_file(file);
        }
    }
    apply_assembly_file_fidelity();
    // 资源合成须在常量模块归属固化之前完成，保证 program.consts、
    // const_explicit_tags 与 const_module 平行。
    finalize_project_resources();
    record_new_module_nodes(0);
    mark("parse_code_files");
    if (options_.module_declarations) {
        parse_module_declarations();
        finalize_module_constants();
        mark("parse_module_decls");
    }

    // check/exe：文本代码不允许显式 TAG 引用（控件/菜单/方法/常量应写
    // 名称；e2t 的 `[TAG:...]` 兜底只用于 t2e 回环）。诊断带文件/行号。
    if (options_.reject_explicit_tags && !result_.explicit_tag_refs.empty()) {
        constexpr std::size_t kMaxReported = 50;
        const std::size_t total = result_.explicit_tag_refs.size();
        std::string message =
            "显式 TAG 引用不允许（" + std::to_string(total) + " 处）";
        const std::size_t reported = std::min(total, kMaxReported);
        for (std::size_t i = 0; i < reported; ++i) {
            const ParseTxtWarning& item = result_.explicit_tag_refs[i];
            message += "\n  ";
            if (!item.file.empty()) {
                message += item.file;
                message += ':';
                message += std::to_string(item.line);
                message += ": ";
            }
            message += item.message;
        }
        if (total > reported) {
            message += "\n  其余 " + std::to_string(total - reported) +
                       " 处省略";
        }
        return common::Status::failure(std::move(message));
    }

    // 资源清单/文件校验：缺文件默认硬错误（rc=3）；孤立文件汇总 warning。
    report_resource_orphans();
    if (!resource_errors_.empty()) {
        std::string message = "资源校验失败（" +
                              std::to_string(resource_errors_.size()) + " 项）";
        for (const std::string& error : resource_errors_) {
            message += "\n  " + error;
        }
        return common::Status::failure(std::move(message));
    }

    // R12：先把项目 globals/libraries 固化、窗口/form 就绪，再完整导入
    // 配置模块，最后才解析源码名字。语法解析本身不依赖名字，因此模块
    // 公开符号能作为普通声明参与 `resolve_pending()`。
    normalize_libraries();
    parse_window_forms();
    mark("parse_window_forms");
    // 窗口图片外置引用失败（非法 id/缺文件/歧义）一律硬错误：rc=3。
    if (!image_errors_.empty()) {
        std::string message = "窗口图片引用失败（" +
                              std::to_string(image_errors_.size()) + " 项）";
        for (const std::string& error : image_errors_) {
            message += "\n  " + error;
        }
        return common::Status::failure(std::move(message));
    }
    finish_program();
    mark("finish_program");
    if (!strict_ && !options_.module_declarations &&
        options_.preload_modules) {
        ImportedBoundaries before;
        before.methods = result_.program.methods.size();
        before.types = result_.program.types.size();
        before.consts = result_.program.consts.size();
        before.dlls = result_.program.dlls.size();
        before.assemblies = result_.program.assemblies.size();
        before.globals_begin = result_.program.globals.begin;
        before.globals_count = result_.program.globals.count;
        auto status = options_.preload_modules(
            result_.program, result_.meta.modules, project_dir_);
        if (!status.ok()) return status;
        seed_imported_names(before);
        mark("preload_modules");
    }
    resolve_pending();
    mark("resolve_pending");
    // finish_program 已先固化 globals/libraries；resolve_pending 会继续产生
    // 未解析计数，这里刷新统计到最终值。
    result_.unresolved = unresolved_;
    result_.declared_vars = declared_vars_;
    result_.raw_lines = raw_lines_;
    apply_tagmap();
    record_text_method_decl_order();
    mark("apply_tagmap");
    // 批 45：非成员点式调用还原为“点号标记 + 普通首实参”，保证 e2t→t2e
    // 与 ECL `.e` 的 `36 1D ...` 字节形态一致（见函数注释）。
    demote_non_member_dot_calls();
    mark("demote_dot_calls");
    if (options_.fill_declared_args) {
        pad_declared_arguments();
        mark("pad_args");
    }
    apply_array_hints();
    mark("apply_array_hints");
    result_.class_assembly_tags = class_assembly_tags_;
    return std::move(result_);
}

common::Result<ParseTxtProject> parse_txt(std::string_view project_dir,
                                          const ParseTxtOptions& options) {
    ProjectParser parser(std::string(project_dir), options);
    return parser.run();
}

model::ProgramSegment make_program_segment(const ParseTxtProject& project) {
    model::ProgramSegment segment;
    segment.support_libs.reserve(project.support_libs.size());
    for (const std::string& name : project.support_libs) {
        model::SupportLib library;
        library.short_name = name;
        segment.support_libs.push_back(std::move(library));
    }
    const auto to_model_var = [&project](const ast::VarDecl& decl) {
        model::Variable variable;
        variable.tag = decl.tag;
        variable.type_code = decl.type;
        variable.flags = static_cast<std::uint16_t>(decl.flags);
        variable.dims = decl.dims;
        variable.dim_lengths.assign(
            project.program.arena.dim_lens.begin() + decl.dim_lens.begin,
            project.program.arena.dim_lens.begin() + decl.dim_lens.end());
        variable.name = std::string(ast::string_at(project.program, decl.name));
        variable.remark =
            std::string(ast::string_at(project.program, decl.remark));
        return variable;
    };
    segment.types.reserve(project.program.types.size());
    for (const ast::TypeDecl& type : project.program.types) {
        model::TypeDecl item;
        item.tag = type.tag;
        item.flag = type.flag;
        item.name = std::string(ast::string_at(project.program, type.name));
        item.remark = std::string(ast::string_at(project.program, type.remark));
        for (std::uint32_t i = 0; i < type.members.count; ++i) {
            item.members.vars.push_back(
                to_model_var(project.program.vars[type.members.begin + i]));
        }
        segment.types.push_back(std::move(item));
    }
    segment.assemblies.reserve(project.program.assemblies.size());
    for (const ast::Assembly& assembly : project.program.assemblies) {
        model::Assembly item;
        item.tag = assembly.tag;
        item.attr = assembly.attr;
        item.base = assembly.base;
        item.name = std::string(ast::string_at(project.program, assembly.name));
        item.remark =
            std::string(ast::string_at(project.program, assembly.remark));
        for (std::uint32_t i = 0; i < assembly.members.count; ++i) {
            item.members.vars.push_back(to_model_var(
                project.program.vars[assembly.members.begin + i]));
        }
        segment.assemblies.push_back(std::move(item));
    }
    return segment;
}

}  // namespace ecxx::text
