#include "cli/cli_internal.h"

#include "cli/cli_json.h"
#include "common/stage_trace.h"

#include <cstdio>

namespace ecxx::cli {


// ---------- e2t：.e → 文本工程（W13） ----------

namespace {

int e2t_command_impl(CommandContext& context) {
    const auto start = std::chrono::steady_clock::now();
    // ECXX_STAGE_TRACE 阶段计时：默认关闭，只写 stderr，不影响产物/退出码。
    const bool stage_trace = common::stage_trace_enabled();
    auto stage_clock = start;
    const auto stage_mark = [&](const char* name) {
        if (!stage_trace) return;
        const auto now = std::chrono::steady_clock::now();
        std::fprintf(stderr, "e2t.%s=%.3fms\n", name,
                     common::stage_ms(stage_clock, now));
        stage_clock = now;
    };
    constexpr std::string_view kUsage =
        "e2t <in.e> <out_dir> [--strict] [--clean] [--quiet] [--json]"
        " [--module-dir <dir>]...";
    bool strict = false;
    // --clean：写文件前清空输出目录（GUI 默认走干净目录，避免旧文件残留
    // 导致后续编译绑定到过期源码）。安全校验见 clean 分支。
    bool clean = false;
    bool quiet = false;
    bool want_module_dir = false;
    std::vector<std::string> module_dirs;
    std::vector<std::string> positional;
    positional.reserve(context.args.size());
    for (const std::string_view argument : context.args) {
        const ModuleDirParse module_dir = parse_module_dir_argument(
            argument, want_module_dir, module_dirs, context.err, "e2t", kUsage);
        if (module_dir == ModuleDirParse::kError) return 2;
        if (module_dir == ModuleDirParse::kConsumed) continue;
        if (argument == "--strict") {
            // 严格回环（S1）：额外写 `_e2t模式:"0xE"`、支持库对象、
            // 程序段头、`保真` 原段与 工程.tagmap.json。
            strict = true;
        } else if (argument == "--clean") {
            clean = true;
        } else if (argument == "--quiet") {
            quiet = true;
        } else if (!argument.empty() && argument.front() == '-') {
            return report_unknown_option(context.err, "e2t", argument, kUsage);
        } else {
            positional.emplace_back(argument);
        }
    }
    if (want_module_dir) {
        return report_missing_module_dir_value(context.err, "e2t", kUsage);
    }
    if (positional.size() != 2) {
        const std::string_view names[] = {"<in.e>", "<out_dir>"};
        return report_positional_count(context.err, "e2t", kUsage, positional,
                                       names);
    }
    const std::string input_path = positional[0];
    const std::string output_directory = positional[1];
    // --clean 安全校验：不允许清空空/相对占位路径、盘符根，或输入 .e 的
    // 父目录/祖先目录（否则会先删掉源码）。默认不带 --clean 时不做任何
    // 检查，行为完全不变。
    if (clean) {
        const auto reject_clean = [&](const std::string& reason) {
            context.err << kProgramName << ": e2t: --clean 拒绝清空目录 “"
                        << output_directory << "”：" << reason << "\n";
            return 2;
        };
        std::string trimmed = output_directory;
        while (trimmed.size() > 1 &&
               (trimmed.back() == '/' || trimmed.back() == '\\')) {
            // 保留盘符根（"C:\"）与单独的 "/"。
            if (trimmed.size() == 3 && trimmed[1] == ':') break;
            trimmed.pop_back();
        }
        if (trimmed.empty() || trimmed == "/" || trimmed == "\\") {
            return reject_clean("路径为空或为文件系统根");
        }
        if (trimmed == "." || trimmed == "..") {
            return reject_clean("不能是 “.” 或 “..”");
        }
        const std::filesystem::path raw = utf8_native_path(trimmed);
        const std::filesystem::path normalized = raw.lexically_normal();
        if (normalized == "." || normalized == "..") {
            return reject_clean("规范化后是 “.” 或 “..”");
        }
        if (raw.has_root_name() && !raw.has_root_directory()) {
            return reject_clean("盘符相对路径（如 “C:”）不安全");
        }
        const std::filesystem::path out_abs =
            utf8_native_path(absolute_path(trimmed));
        if (!out_abs.has_root_path() || out_abs == out_abs.root_path()) {
            return reject_clean("不能是盘符根");
        }
        const std::filesystem::path in_abs =
            utf8_native_path(absolute_path(input_path));
        // 解析 symlink/junction，避免经链接绕过“祖先目录”检查。
        std::error_code canonical_error;
        std::filesystem::path out_canonical =
            std::filesystem::weakly_canonical(out_abs, canonical_error);
        if (canonical_error) out_canonical = out_abs;
        canonical_error.clear();
        std::filesystem::path in_canonical =
            std::filesystem::weakly_canonical(in_abs, canonical_error);
        if (canonical_error) in_canonical = in_abs;
        std::string out_key =
            common::ascii_lower_copy(utf8_native_string(out_canonical));
        std::string in_key =
            common::ascii_lower_copy(utf8_native_string(in_canonical));
        while (out_key.size() > 3 &&
               (out_key.back() == '\\' || out_key.back() == '/')) {
            out_key.pop_back();
        }
        const bool input_inside =
            in_key == out_key ||
            (in_key.size() > out_key.size() &&
             in_key.compare(0, out_key.size(), out_key) == 0 &&
             (in_key[out_key.size()] == '\\' ||
              in_key[out_key.size()] == '/'));
        if (input_inside) {
            return reject_clean("它是输入 .e 的父目录/祖先目录（会删除源码）");
        }
    }
    stage_mark("args");
    container::Container parsed;
    const common::Status container_status = parsed.parse_file(input_path);
    if (!container_status.ok()) {
        context.err << kProgramName << ": e2t: " << container_status.to_string()
                    << "\n";
        return 3;
    }
    stage_mark("container");
    const std::size_t program_index =
        find_segment(parsed, model::kProgramSegmentTypeTag);
    if (program_index == parsed.segment_count()) {
        context.err << kProgramName << ": e2t: 找不到程序段 0x300\n";
        return 3;
    }
    auto program_result = model::ProgramSegment::parse(parsed.data(program_index));
    if (!program_result.ok()) {
        context.err << kProgramName << ": e2t: 程序段解析失败: "
                    << program_result.status().to_string() << "\n";
        return 3;
    }
    const model::ProgramSegment& program_model = program_result.value();
    stage_mark("program_seg");

    model::ResourceSegment resource_model;
    const std::size_t resource_index =
        find_segment(parsed, model::kResourceSegmentTypeTag);
    if (resource_index != parsed.segment_count()) {
        auto resource_result =
            model::ResourceSegment::parse(parsed.data(resource_index));
        if (!resource_result.ok()) {
            context.err << kProgramName << ": e2t: 资源段解析失败: "
                        << resource_result.status().to_string() << "\n";
            return 3;
        }
        resource_model = resource_result.take();
    }
    stage_mark("resource_seg");

    // 窗口模型（W26a）：form.json 需要控件/菜单树与原始扩展字节。
    model::WindowSet window_set;
    std::string window_parse_warning;
    if (resource_index != parsed.segment_count()) {
        auto window_result = model::WindowSet::from_resource(
            resource_model, parsed.data(resource_index));
        if (window_result.ok()) {
            window_set = window_result.take();
        } else {
            window_parse_warning =
                "窗口模型解析失败，已跳过 form 输出: " +
                window_result.status().to_string();
        }
    }

    stage_mark("windows");

    const model::ModuleInfo module_info = model::parse_module_info(parsed);
    const model::ModuleInfoScope module_scope(&module_info);
    stage_mark("module_info");

    codec::set_default_source_path(input_path);
    auto ast_result = codec::parse_e(program_model, &resource_model);
    if (!ast_result.ok()) {
        context.err << kProgramName << ": e2t: " << ast_result.status().to_string()
                    << "\n";
        return 3;
    }
    const ast::Program& program = ast_result.value();
    stage_mark("parse_e");

    // 0x500 符号名/0x0E 分组/0x0B 公开动作统一来自 model 层。
    const std::unordered_map<std::uint32_t, std::string>& symbol_names =
        module_info.symbols.by_tag;
    // 0x0E 组名是单级目录名，层级由 parent 链表达；这里把链解析成完整
    // 相对路径（`a\b`）交给 emit_txt 的 group_names（原有“组名可含分隔符”
    // 的目录选择逻辑不变）。兼容旧产物：parent=0 且组名自带 `\` 时视为
    // 完整路径。缺失父组/环/超深时降级为已收集部分，绝不崩溃。
    std::unordered_map<std::uint32_t, const model::GroupRecord*> group_by_id;
    group_by_id.reserve(module_info.groups.groups.size());
    for (const model::GroupRecord& group : module_info.groups.groups) {
        group_by_id.emplace(group.id, &group);
    }
    const auto resolve_group_path =
        [&group_by_id](const model::GroupRecord& group) {
            if (group.parent == 0 &&
                group.name.find_first_of("\\/") != std::string::npos) {
                return group.name;  // 旧产物：组名即完整路径。
            }
            std::vector<std::string> components;  // 叶 → 根
            std::unordered_set<std::uint32_t> seen;
            const model::GroupRecord* current = &group;
            while (current != nullptr && components.size() < 64) {
                if (!seen.insert(current->id).second) break;  // 环
                if (!current->name.empty()) {
                    components.push_back(current->name);
                }
                if (current->parent == 0) break;
                const auto parent = group_by_id.find(current->parent);
                if (parent == group_by_id.end()) break;  // 缺失父组降级
                current = parent->second;
            }
            std::string path;
            for (auto it = components.rbegin(); it != components.rend(); ++it) {
                if (!path.empty()) path += '\\';
                path += *it;
            }
            return path;
        };
    std::unordered_map<std::uint32_t, std::string> group_names;
    for (const model::GroupRecord& group : module_info.groups.groups) {
        const std::string path = resolve_group_path(group);
        for (const std::uint32_t tag : group.tags) {
            group_names.emplace(tag, path);
        }
    }
    std::unordered_set<std::uint32_t> public_tags;
    for (const model::PublicAction& action : module_info.public_actions) {
        public_tags.insert(action.tag);
    }
    std::unordered_map<std::uint32_t, std::string> window_names;
    for (const model::WindowHeader& window : resource_model.windows) {
        if (!window.name.empty()) {
            window_names.emplace(window.self_tag, window.name);
            window_names.emplace(window.asm_tag, window.name);
        }
    }
    // 表达式里的窗口对象引用使用 0x52 空间的窗口对象 TAG（window_tags）。
    for (std::size_t i = 0;
         i < resource_model.window_tags.size() &&
         i < resource_model.windows.size();
         ++i) {
        if (!resource_model.windows[i].name.empty()) {
            window_names.emplace(resource_model.window_tags[i],
                                 resource_model.windows[i].name);
        }
    }

    text::EmitTxtOptions options;
    // .e 所在目录作为支持库搜索目录之一（其余为 ET_LIB_DIR 与本机库目录）。
    options.project_dir = project_directory(input_path);
    options.meta = text::read_project_meta(parsed);
    // 非严格 e2t：0x0C 模块记录的空间区间用于从工程源码中剔除模块声明桩
    // （程序集/方法/常量/全局变量/DLL/类型）。严格回环仍导出全部，
    // emit_txt 在 strict 下忽略该列表。过滤 count==0 与伪造空间
    // （低 24 位为 0，判据同 bind::build_module_decl_ranges）。
    for (const model::ModuleRecord& record : module_info.modules.modules) {
        for (const model::ModuleSpace& space : record.spaces) {
            if (space.count == 0) continue;
            if ((space.tag & 0x00FFFF00u) == 0) continue;
            options.module_spaces.push_back({space.tag, space.count});
        }
    }
    if (!strict) {
        // 非严格 e2t 输出必须与既有 golden 一致：model 层新读出的名称/
        // stat/区间/SHA 只在 `--strict` 写进配置；这里清掉。
        for (text::ModuleSpec& spec : options.meta.modules) {
            spec.name.clear();
            spec.file_size = 0;
            spec.file_time = 0;
            // `标志` 保留：非严格 t2e 需要 bit0 之外的 flags 才能原样
            // 写回 0x0C（N4-4 §6）。其余 stat/区间/SHA 仍只在严格模式写。
            spec.has_ranges = false;
            spec.ranges.clear();
            spec.sha256.clear();
        }
    }
    options.symbol_names = &symbol_names;
    options.window_names = &window_names;
    options.group_names = &group_names;
    options.public_tags = &public_tags;
    options.windows = &window_set;
    options.events = &module_info.events;
    options.source_size = parsed.file_data().size();
    if (strict) {
        options.strict = true;
        const auto segment_data = [&parsed](std::uint32_t type_tag) {
            const std::size_t index = find_segment(parsed, type_tag);
            if (index == parsed.segment_count()) {
                return std::span<const std::uint8_t>();
            }
            return parsed.data(index);
        };
        options.symbol_segment = segment_data(0x05007319u);
        options.edit_segment = segment_data(0x09007319u);
        options.public_actions_segment = segment_data(0x0B007319u);
        options.group_segment = segment_data(0x0E007319u);
        // 0x0E 段头原文：历史段名（“编辑过滤器信息段”）与 header_check
        // 都按原字节回写，否则 t2e 按规范名“分组”重算会导致严格回环
        // 在段头 20B 上失配。
        for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
            const container::SegmentHeader& header = parsed.segments()[i];
            if (header.type_tag != 0x0E007319u) continue;
            options.group_header_check =
                static_cast<std::uint32_t>(header.raw_header[4]) |
                (static_cast<std::uint32_t>(header.raw_header[5]) << 8) |
                (static_cast<std::uint32_t>(header.raw_header[6]) << 16) |
                (static_cast<std::uint32_t>(header.raw_header[7]) << 24);
            std::memcpy(options.group_name.data(),
                        header.raw_header.data() + 12,
                        options.group_name.size());
            options.has_group_header = true;
            break;
        }
        options.epkg_segment = segment_data(0x0D007319u);
        options.event_segment = segment_data(0x0A007319u);
        options.program_tail = std::span<const std::uint8_t>(
            program_model.trailing.data(), program_model.trailing.size());
        options.library_tail = program_model.library_tail;
        options.extension = std::span<const std::uint8_t>(
            program_model.extension.data(), program_model.extension.size());
        // 0x100 用户段：三个长度串（名称/描述/作者）之后的原始尾部。
        {
            const std::span<const std::uint8_t> user =
                segment_data(0x01007319u);
            std::size_t pos = 0;
            bool ok = true;
            for (int i = 0; i < 10 && ok; ++i) {
                if (pos + 4 > user.size()) {
                    ok = false;
                    break;
                }
                const std::size_t length =
                    static_cast<std::size_t>(user[pos]) |
                    (static_cast<std::size_t>(user[pos + 1]) << 8) |
                    (static_cast<std::size_t>(user[pos + 2]) << 16) |
                    (static_cast<std::size_t>(user[pos + 3]) << 24);
                pos += 4;
                if (length > user.size() - pos) {
                    ok = false;
                    break;
                }
                pos += length;
            }
            if (ok && pos < user.size()) options.user_tail = user.subspan(pos);
        }
        {
            const std::span<const std::uint8_t> system_segment =
                segment_data(0x02007319u);
            if (system_segment.size() > 28) {
                options.system_rest = system_segment.subspan(28);
            }
        }
        // 程序表 TAG 顺序/第二列/记录长度（0x300 offset 列原样回环）。
        const auto fill_table = [](text::EmitTxtTableFidelity& out,
                                   const auto& records,
                                   const std::vector<std::uint32_t>& offsets) {
            out.tags.reserve(records.size());
            out.lengths.reserve(records.size());
            for (const auto& record : records) {
                out.tags.push_back(record.tag);
                out.lengths.push_back(
                    static_cast<std::uint32_t>(record.raw_size));
            }
            out.offsets = offsets;
        };
        fill_table(options.program_tables.assemblies,
                   program_model.assemblies, program_model.assembly_offsets);
        // 程序集记录内的方法 TAG 表顺序（IDE 可能与全局方法表不同）。
        options.program_tables.assemblies.child_tags.reserve(
            program_model.assemblies.size());
        for (const model::Assembly& assembly : program_model.assemblies) {
            options.program_tables.assemblies.child_tags.push_back(
                assembly.method_tags);
        }
        fill_table(options.program_tables.methods, program_model.methods,
                   program_model.method_offsets);
        fill_table(options.program_tables.types, program_model.types,
                   program_model.type_offsets);
        fill_table(options.program_tables.dlls, program_model.dlls,
                   program_model.dll_offsets);
        // 严格模式导出完整性：表计数必须与 AST 一致，否则无法逐字节回环。
        if (program_model.assemblies.size() != program.assemblies.size() ||
            program_model.methods.size() != program.methods.size() ||
            program_model.types.size() != program.types.size() ||
            program_model.dlls.size() != program.dlls.size()) {
            context.err << kProgramName
                        << ": e2t: 严格回环：程序段表计数与 AST 不一致"
                           "（assembly/method/type/dll）\n";
            return 3;
        }
        // 0x0C 记录字段（名称/size/FILETIME/完整 flags/区间）只在严格模式
        // 写进配置；非严格 e2t 输出保持既有 golden。
        if (options.meta.modules.size() ==
            module_info.modules.modules.size()) {
            for (std::size_t i = 0; i < options.meta.modules.size(); ++i) {
                const model::ModuleRecord& record =
                    module_info.modules.modules[i];
                text::ModuleSpec& spec = options.meta.modules[i];
                spec.name = record.name;
                spec.file_size = record.file_size;
                spec.file_time = record.file_time;
                spec.flags = record.flags;
                spec.has_ranges = true;
                spec.ranges.clear();
                spec.ranges.reserve(record.spaces.size());
                for (const model::ModuleSpace& space : record.spaces) {
                    spec.ranges.push_back({space.tag, space.count});
                }
            }
        }
        // 模块 `.ec` 身份：解析路径并记录 SHA256，t2e 严格模式据此拒绝
        // 已重建的模块（§4.3 E1、§7.1）。无法解析/读取即失败。
        options.module_sha256.reserve(options.meta.modules.size());
        for (const text::ModuleSpec& spec : options.meta.modules) {
            // R30-R4 T2：--module-dir 参与模块搜索；缺失/多候选内容不同
            // 直接失败（严格回环不得静默选版本）。
            const bind::ModuleFileResolution module_resolution =
                bind::resolve_module_candidates(
                    spec.import_path(), options.project_dir, module_dirs,
                    spec.file_size, spec.file_time);
            if (module_resolution.ambiguous) {
                context.err << kProgramName << ": e2t: "
                            << module_resolution.error << "\n";
                return 3;
            }
            const std::string& module_path = module_resolution.path;
            if (module_path.empty()) {
                context.err << kProgramName << ": e2t: "
                            << (module_resolution.error.empty()
                                    ? "严格回环：找不到模块文件 " +
                                          std::string(spec.import_path()) +
                                          "（无法记录 SHA256）"
                                    : module_resolution.error)
                            << "\n";
                return 3;
            }
            auto module_bytes = common::read_all(module_path);
            if (!module_bytes.ok()) {
                context.err << kProgramName << ": e2t: 严格回环：模块读取失败 "
                            << module_path << ": "
                            << module_bytes.status().to_string() << "\n";
                return 3;
            }
            options.module_sha256.push_back(
                common::sha256_upper_hex(module_bytes.value()));
        }
    }

    stage_mark("options");
    auto project_result =
        text::emit_txt(program, program_model, resource_model, options);
    if (!project_result.ok()) {
        context.err << kProgramName << ": e2t: "
                    << project_result.status().to_string() << "\n";
        return 3;
    }
    stage_mark("emit_txt");
    text::TextProject project = project_result.take();
    if (!project.warning.empty()) {
        context.err << "e2t: warning: " << project.warning << "\n";
    }
    if (!window_parse_warning.empty()) {
        context.err << "e2t: warning: " << window_parse_warning << "\n";
    }

    // --clean：输出目录在写文件前整体清空并重建（已经过上方安全校验）。
    if (clean) {
        const std::filesystem::path out_native =
            utf8_native_path(output_directory);
        std::error_code remove_error;
        std::filesystem::remove_all(out_native, remove_error);
        if (remove_error) {
            context.err << kProgramName << ": e2t: --clean 清空目录失败 "
                        << output_directory << ": " << remove_error.message()
                        << "\n";
            return 3;
        }
        std::error_code create_error;
        std::filesystem::create_directories(out_native, create_error);
        if (create_error) {
            context.err << kProgramName << ": e2t: --clean 重建目录失败 "
                        << output_directory << ": " << create_error.message()
                        << "\n";
            return 3;
        }
        if (!quiet) context.out << "e2t: clean " << output_directory << "\n";
    }

    for (const text::TextFile& file : project.files) {
        const std::string path =
            common::path_join(output_directory, file.path);
        std::string parent;
        if (auto status = ensure_parent_directory(path, parent); !status.ok()) {
            context.err << kProgramName << ": e2t: " << status.to_string()
                        << "\n";
            return 3;
        }
        if (auto status = common::write_all(path, file.bytes); !status.ok()) {
            context.err << kProgramName << ": e2t: 写入失败 " << path << ": "
                        << status.to_string() << "\n";
            return 3;
        }
    }

    stage_mark("write_files");

    // e2t 总是创建 代码/窗口/资源 三个目录（窗口渲染未支持时 窗口 为空）。
    for (const std::string_view name : {"代码", "窗口", "资源"}) {
        std::string ignored;
        (void)ensure_parent_directory(
            common::path_join(output_directory,
                              common::path_join(name, "_")),
            ignored);
    }
    stage_mark("ensure_dirs");

    const double elapsed =
        elapsed_ms(start, std::chrono::steady_clock::now());
    if (!quiet) {
        context.out << "e2t: files=" << project.file_count()
                    << " bytes=" << project.total_bytes() << " elapsed="
                    << std::fixed << std::setprecision(3) << elapsed << "ms\n";
    }
    return 0;
}

}  // namespace

int e2t_command(CommandContext& context) {
    if (!has_json_flag(context.args)) return e2t_command_impl(context);
    std::vector<std::string_view> forwarded;
    strip_json_flag(context.args, forwarded);
    constexpr std::string_view kValueOptions[] = {"--module-dir"};
    const std::vector<std::string> positional =
        tool_json_positionals(forwarded, kValueOptions);
    ToolJsonRequest request;
    request.command = "e2t";
    if (!positional.empty()) request.input = positional[0];
    if (positional.size() >= 2) request.output = positional[1];
    return run_tool_json(context, forwarded, &e2t_command_impl,
                         std::move(request));
}


// ---------- parse-txt：文本工程 → 未绑定 AST（W13b） ----------

int parse_txt_command(CommandContext& context) {
    const auto start = std::chrono::steady_clock::now();
    bool stats_flag = false;
    bool has_format = false;
    std::string format = "tree";
    std::string assembly_name;
    std::string method_name;
    std::string project_dir;

    for (std::size_t i = 0; i < context.args.size(); ++i) {
        const std::string_view argument = context.args[i];
        if (argument == "--stats") {
            stats_flag = true;
        } else if (argument.rfind("--format=", 0) == 0) {
            format = std::string(argument.substr(9));
            has_format = true;
        } else if (argument == "--format") {
            if (i + 1 >= context.args.size()) {
                context.err << "用法: ecxx parse-txt <project_dir> [--stats] "
                               "[--format=tree|json] "
                               "[--assembly NAME --method NAME]\n";
                return 2;
            }
            format = std::string(context.args[++i]);
            has_format = true;
        } else if (argument == "--assembly") {
            if (i + 1 >= context.args.size()) {
                context.err << "ecxx parse-txt: --assembly 需要名称\n";
                return 2;
            }
            assembly_name = std::string(context.args[++i]);
        } else if (argument == "--method") {
            if (i + 1 >= context.args.size()) {
                context.err << "ecxx parse-txt: --method 需要名称\n";
                return 2;
            }
            method_name = std::string(context.args[++i]);
        } else if (!argument.empty() && argument.front() == '-') {
            context.err << "ecxx parse-txt: 未知选项: " << argument << "\n";
            return 2;
        } else if (project_dir.empty()) {
            project_dir = std::string(argument);
        } else {
            context.err << "用法: ecxx parse-txt <project_dir> [选项]\n";
            return 2;
        }
    }
    if (project_dir.empty()) {
        context.err << "用法: ecxx parse-txt <project_dir> [--stats] "
                       "[--format=tree|json] [--assembly NAME --method NAME]\n";
        return 2;
    }
    if (format != "tree" && format != "json") {
        context.err << "ecxx parse-txt: --format 只支持 tree|json\n";
        return 2;
    }
    if (!method_name.empty() && assembly_name.empty()) {
        context.err << "ecxx parse-txt: --method 需要同时指定 --assembly\n";
        return 2;
    }

    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(project_dir, options);
    if (!parsed.ok()) {
        context.err << "ecxx parse-txt: " << parsed.status().to_string() << "\n";
        return 3;
    }
    const text::ParseTxtProject& project = parsed.value();
    const ast::Program& program = project.program;

    for (const text::ParseTxtWarning& warning : project.warnings) {
        context.err << "parse-txt: warning: ";
        if (!warning.name.empty()) context.err << warning.name << " ";
        context.err << "(" << warning.file << ":" << warning.line << "): "
                    << warning.message << "\n";
    }

    bool selected = false;
    bool assembly_only = false;
    std::uint32_t selected_method = 0;
    std::uint32_t selected_assembly = 0;
    if (!assembly_name.empty()) {
        bool assembly_found = false;
        for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
            if (ast::string_at(program, program.assemblies[i].name) !=
                assembly_name) {
                continue;
            }
            assembly_found = true;
            selected_assembly = static_cast<std::uint32_t>(i);
            if (method_name.empty()) {
                assembly_only = true;
                break;
            }
            const ast::Range methods = program.assemblies[i].methods;
            for (std::uint32_t j = 0; j < methods.count; ++j) {
                const std::uint32_t index = methods.begin + j;
                if (ast::string_at(program, program.methods[index].name) ==
                    method_name) {
                    selected_method = index;
                    selected = true;
                    break;
                }
            }
            break;
        }
        if (!assembly_found) {
            context.err << "ecxx parse-txt: 找不到程序集: " << assembly_name
                        << "\n";
            return 3;
        }
        if (!assembly_only && !selected) {
            context.err << "ecxx parse-txt: 程序集 " << assembly_name
                        << " 中找不到方法: " << method_name << "\n";
            return 3;
        }
    }

    const double elapsed =
        elapsed_ms(start, std::chrono::steady_clock::now());
    const bool print_stats = stats_flag || (!has_format && !selected &&
                                            !assembly_only);
    if (print_stats) {
        context.out << "parse-txt: project=" << project_dir
                    << " assemblies=" << program.assemblies.size()
                    << " methods=" << program.methods.size()
                    << " vars=" << project.declared_vars
                    << " types=" << program.types.size()
                    << " consts=" << program.consts.size()
                    << " dlls=" << program.dlls.size()
                    << " windows=" << project.windows.size()
                    << " controls=" << project.window_set.control_count()
                    << " menus=" << project.window_set.menu_count()
                    << " unresolved=" << project.unresolved
                    << " warnings=" << project.warnings.size()
                    << " raw=" << project.raw_lines << " elapsed="
                    << std::fixed << std::setprecision(3) << elapsed << "ms\n";
    }
    if (!has_format && !selected && !assembly_only) return 0;

    if (selected) {
        if (format == "json") {
            ast::print_method_json(program, selected_method, context.out);
        } else {
            ast::print_method_tree(program, selected_method, context.out);
        }
        return 0;
    }
    if (assembly_only) {
        const ast::Assembly& assembly = program.assemblies[selected_assembly];
        if (format == "json") {
            ast::print_json(program, context.out);
        } else {
            context.out << "Assembly "
                        << ast::string_at(program, assembly.name) << "\n";
            for (std::uint32_t i = 0; i < assembly.methods.count; ++i) {
                ast::print_method_tree(program, assembly.methods.begin + i,
                                       context.out);
            }
        }
        return 0;
    }
    if (format == "json") {
        ast::print_json(program, context.out);
    } else {
        ast::print_tree(program, context.out);
    }
    return 0;
}


}  // namespace ecxx::cli
