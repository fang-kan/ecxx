#include "cli/cli_internal.h"

#include <cstdlib>

namespace ecxx::cli {


int segments_command(CommandContext& context) {
    if (context.args.size() != 1) {
        context.err << "用法: " << kProgramName << " segments <file.e>\n";
        return 2;
    }

    container::Container parsed;
    const common::Status status = parsed.parse_file(context.args.front());
    if (!status.ok()) {
        context.err << kProgramName << ": segments: " << status.to_string() << "\n";
        return 3;
    }

    const auto& segments = parsed.segments();
    context.out << "idx\ttype\ttype_name\tname\tordinal\tflags\tdata_length"
                   "\theader_check\tdata_check\tdata_offset\n";
    for (std::size_t i = 0; i < segments.size(); ++i) {
        const container::SegmentHeader& segment = segments[i];
        const std::string_view type_name =
            container::segment_type_name(segment.type_tag);
        context.out << i << '\t' << hex_u32(segment.type_tag) << '\t'
                    << (type_name.empty() ? std::string_view("unknown") : type_name)
                    << '\t' << tsv_field(segment.name) << '\t' << segment.ordinal
                    << '\t' << segment.flags << '\t' << segment.data_length << '\t'
                    << (segment.header_check_ok ? "ok" : "bad") << '\t'
                    << (segment.data_check_ok ? "ok" : "bad") << '\t'
                    << segment.data_offset << '\n';
    }
    context.out << "summary\tsegments=" << segments.size()
                << "\ttotal_bytes=" << parsed.file_data().size() << '\n';
    return 0;
}


std::string format_number(double value) {
    std::ostringstream stream;
    if (std::isfinite(value) && value == std::floor(value) &&
        std::fabs(value) < 1e15) {
        stream << std::fixed << std::setprecision(0) << value;
    } else {
        stream << std::setprecision(17) << value;
    }
    return stream.str();
}


std::string hex_bytes(std::span<const std::uint8_t> bytes, std::size_t limit) {
    return common::format_hex_bytes(bytes, limit);
}


std::string_view constant_kind_name(model::ConstantKind kind) {
    switch (kind) {
        case model::ConstantKind::Number: return "number";
        case model::ConstantKind::Bool: return "bool";
        case model::ConstantKind::Date: return "date";
        case model::ConstantKind::Text: return "text";
        case model::ConstantKind::Resource: return "resource";
        case model::ConstantKind::Unknown: return "unknown";
    }
    return "unknown";
}


// 资源/未知值默认只输出长度与前 16 字节 hex；--verbose 输出完整 hex。
std::string constant_value_text(const model::Constant& constant, bool verbose) {
    switch (constant.kind) {
        case model::ConstantKind::Number:
        case model::ConstantKind::Date:
            return format_number(constant.double_value);
        case model::ConstantKind::Bool:
            return constant.bool_value ? "true" : "false";
        case model::ConstantKind::Text:
            return tsv_field(constant.text_utf8);
        case model::ConstantKind::Resource:
        case model::ConstantKind::Unknown: {
            constexpr std::size_t kPrefixBytes = 16;
            std::string text = "len=";
            text += std::to_string(constant.bytes.size());
            text += " hex=";
            text += hex_bytes(constant.bytes,
                              verbose ? constant.bytes.size() : kPrefixBytes);
            return text;
        }
    }
    return {};
}


int constants_command(CommandContext& context) {
    bool verbose = false;
    std::string_view path;
    for (const std::string_view argument : context.args) {
        if (argument == "--verbose") {
            verbose = true;
        } else if (!argument.empty() && argument.front() == '-') {
            context.err << kProgramName << ": constants: 未知选项: " << argument
                        << "\n用法: " << kProgramName
                        << " constants [--verbose] <file.e>\n";
            return 2;
        } else if (path.empty()) {
            path = argument;
        } else {
            context.err << "用法: " << kProgramName
                        << " constants [--verbose] <file.e>\n";
            return 2;
        }
    }
    if (path.empty()) {
        context.err << "用法: " << kProgramName
                    << " constants [--verbose] <file.e>\n";
        return 2;
    }

    container::Container parsed;
    const common::Status container_status = parsed.parse_file(path);
    if (!container_status.ok()) {
        context.err << kProgramName << ": constants: "
                    << container_status.to_string() << "\n";
        return 3;
    }

    std::size_t resource_index = parsed.segment_count();
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag == model::kResourceSegmentTypeTag) {
            resource_index = i;
            break;
        }
    }
    if (resource_index == parsed.segment_count()) {
        context.err << kProgramName << ": constants: 找不到资源段 0x400\n";
        return 3;
    }

    auto resource_result = model::ResourceSegment::parse(parsed.data(resource_index));
    if (!resource_result.ok()) {
        context.err << kProgramName << ": constants: 资源段解析失败: "
                    << resource_result.status().to_string() << "\n";
        return 3;
    }
    const model::ResourceSegment& resource = resource_result.value();

    for (std::size_t i = 0; i < resource.constants.size(); ++i) {
        const model::Constant& constant = resource.constants[i];
        context.out << i << '\t' << hex_u32(constant.tag) << '\t'
                    << constant_kind_name(constant.kind) << '\t'
                    << constant.flags << '\t' << tsv_field(constant.name) << '\t'
                    << constant_value_text(constant, verbose) << '\n';
    }
    return 0;
}


// `.e` 文件偏移 132 的 program_type（1000 = 模块工程）。缺失返回 false。
std::uint32_t file_program_type(std::span<const std::uint8_t> data,
                                bool* has_value) {
    if (data.size() < 136) {
        if (has_value != nullptr) *has_value = false;
        return 0;
    }
    const std::uint8_t* bytes = data.data() + 132;
    if (has_value != nullptr) *has_value = true;
    return static_cast<std::uint32_t>(bytes[0]) |
           (static_cast<std::uint32_t>(bytes[1]) << 8) |
           (static_cast<std::uint32_t>(bytes[2]) << 16) |
           (static_cast<std::uint32_t>(bytes[3]) << 24);
}


// 模块输入判定：扩展名 `.ec`，或 `.e` 的程序类型为 1000（模块工程）。
// 模块输入的窗口/内部实现不对外公开（batch37 §1.6–1.7）。
bool path_is_module_input(std::string_view path,
                          std::span<const std::uint8_t> data) {
    std::string extension = common::extension(path);
    for (char& ch : extension) {
        ch = static_cast<char>(
            std::tolower(static_cast<unsigned char>(ch)));
    }
    if (extension == ".ec") return true;
    bool has_program_type = false;
    const std::uint32_t program_type = file_program_type(data, &has_program_type);
    return has_program_type && program_type == 1000;
}


int windows_command(CommandContext& context) {
    bool verbose = false;
    bool objects = false;
    std::string_view path;
    constexpr std::string_view kUsage =
        "用法: ecxx windows [--verbose] [--objects] <file.e>\n";
    for (const std::string_view argument : context.args) {
        if (argument == "--verbose") {
            verbose = true;
        } else if (argument == "--objects") {
            objects = true;
        } else if (!argument.empty() && argument.front() == '-') {
            context.err << kProgramName << ": windows: 未知选项: " << argument
                        << "\n" << kUsage;
            return 2;
        } else if (path.empty()) {
            path = argument;
        } else {
            context.err << kUsage;
            return 2;
        }
    }
    if (path.empty()) {
        context.err << kUsage;
        return 2;
    }

    container::Container parsed;
    const common::Status container_status = parsed.parse_file(path);
    if (!container_status.ok()) {
        context.err << kProgramName << ": windows: "
                    << container_status.to_string() << "\n";
        return 3;
    }

    // EC 模块的窗口/控件/菜单是私有资源，外部 CLI 不展示（batch37 §1.6）。
    if (path_is_module_input(path, parsed.file_data())) {
        context.err << kProgramName
                    << ": windows: EC 模块不公开窗口资源；请在模块工程内部查看\n";
        return 3;
    }

    std::size_t resource_index = parsed.segment_count();
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag == model::kResourceSegmentTypeTag) {
            resource_index = i;
            break;
        }
    }
    if (resource_index == parsed.segment_count()) {
        context.err << kProgramName << ": windows: 找不到资源段 0x400\n";
        return 3;
    }

    const std::span<const std::uint8_t> resource_data =
        parsed.data(resource_index);
    auto resource_result = model::ResourceSegment::parse(resource_data);
    if (!resource_result.ok()) {
        context.err << kProgramName << ": windows: 资源段解析失败: "
                    << resource_result.status().to_string() << "\n";
        return 3;
    }
    auto windows_result =
        model::WindowSet::from_resource(resource_result.value(), resource_data);
    if (!windows_result.ok()) {
        context.err << kProgramName << ": windows: 窗口解析失败: "
                    << windows_result.status().to_string() << "\n";
        return 3;
    }
    const model::WindowSet& windows = windows_result.value();

    if (objects) {
        std::size_t program_index = parsed.segment_count();
        for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
            if (parsed.segments()[i].type_tag ==
                model::kProgramSegmentTypeTag) {
                program_index = i;
                break;
            }
        }
        if (program_index == parsed.segment_count()) {
            context.err << kProgramName
                        << ": windows: --objects 需要程序段 0x300\n";
            return 3;
        }
        auto program_result =
            model::ProgramSegment::parse(parsed.data(program_index));
        if (!program_result.ok()) {
            context.err << kProgramName << ": windows: 程序段解析失败: "
                        << program_result.status().to_string() << "\n";
            return 3;
        }
        const model::ModuleInfo module_info = model::parse_module_info(parsed);
        auto built = model::build_window_objects(
            windows, program_result.value(), module_info);
        if (!built.ok()) {
            context.err << kProgramName << ": windows: 窗口对象构建失败: "
                        << built.status().to_string() << "\n";
            return 3;
        }
        const model::WindowObjectSet& object_set = built.value();

        for (std::size_t wi = 0; wi < object_set.objects.size(); ++wi) {
            const model::WindowObject& object = object_set.objects[wi];
            context.out << "object\t" << wi << '\t' << hex_u32(object.tag)
                        << '\t' << tsv_field(object.name) << '\t'
                        << hex_u32(object.asm_tag) << '\t'
                        << tsv_field(object.asm_name)
                        << "\tevents=" << object.events.size() << '\n';
            if (!verbose) continue;
            std::size_t event_number = 0;
            for (const model::WindowEventBinding& event : object.events) {
                context.out
                    << "event\t" << wi << '\t' << event_number++ << '\t'
                    << hex_u32(event.target_tag)
                    << "\tevent=" << event.event_id << '\t'
                    << hex_u32(event.method_tag) << '\t'
                    << (event.method_name.empty() ? "-"
                                                  : tsv_field(event.method_name))
                    << "\tcontrol=" << (event.target_is_control ? "yes" : "no")
                    << "\tresolved=" << (event.method_found ? "yes" : "no")
                    << '\n';
            }
        }
        for (const model::WindowDiagnostic& diagnostic :
             object_set.diagnostics) {
            context.err << "window_diag\t" << diagnostic.code
                        << "\twindow=" << diagnostic.window_object_index
                        << "\tevent=" << diagnostic.event_index << "\ttag="
                        << hex_u32(diagnostic.tag) << '\t'
                        << tsv_field(diagnostic.message) << "\n";
        }
        context.out << "windows: window_objects="
                    << object_set.objects.size()
                    << " bound=" << object_set.bound_objects
                    << " events=" << object_set.events.size()
                    << " missing=" << object_set.missing_events
                    << " window_assemblies="
                    << object_set.window_assembly_tags.size()
                    << " unknown_targets=" << object_set.unknown_targets
                    << " name_conflicts=" << object_set.name_conflicts
                    << " assembly_missing=" << object_set.assembly_missing
                    << " ok=" << (object_set.ok() ? "yes" : "no") << '\n';
        return object_set.ok() ? 0 : 1;
    }

    for (std::size_t wi = 0; wi < windows.windows.size(); ++wi) {
        const model::WindowModel& window = windows.windows[wi];
        context.out << "window\t" << wi << '\t' << hex_u32(window.asm_tag)
                    << '\t' << tsv_field(window.name) << '\t'
                    << hex_u32(window.self_tag)
                    << "\tcontrols=" << window.controls.size()
                    << "\tmenus=" << window.menus.size()
                    << "\ttotal=" << window.total << '\n';
        if (!verbose) continue;
        for (std::size_t ci = 0; ci < window.controls.size(); ++ci) {
            const model::Control& control = window.controls[ci];
            context.out << "control\t" << wi << '\t' << ci << '\t'
                        << hex_u32(control.tag) << '\t'
                        << hex_u32(control.type_code) << '\t'
                        << tsv_field(control.name) << "\tx=" << control.x
                        << "\ty=" << control.y << "\tw=" << control.w
                        << "\th=" << control.h << "\tparent="
                        << hex_u32(control.parent_tag) << "\tstate="
                        << hex_u32(control.state) << '\n';
        }
        for (std::size_t mi = 0; mi < window.menus.size(); ++mi) {
            const model::Menu& menu = window.menus[mi];
            context.out << "menu\t" << wi << '\t' << mi << '\t'
                        << hex_u32(menu.tag) << '\t'
                        << hex_u32(menu.type_code) << '\t'
                        << tsv_field(menu.name) << "\ttext="
                        << tsv_field(menu.text) << "\tlevel=" << menu.level
                        << "\tflags=" << hex_u32(menu.flags) << '\n';
        }
    }
    context.out << "windows: windows=" << windows.windows.size()
                << " controls=" << windows.control_count()
                << " menus=" << windows.menu_count()
                << " aligned=" << windows.aligned_count() << '\n';
    return 0;
}


int seg_rebuild_command(CommandContext& context) {
    if (context.args.size() != 2) {
        context.err << "用法: " << kProgramName << " seg-rebuild <in.e> <out.e>\n";
        return 2;
    }

    container::Container parsed;
    const auto parse_start = std::chrono::steady_clock::now();
    const common::Status parse_status = parsed.parse_file(context.args[0]);
    const double parse_ms =
        elapsed_ms(parse_start, std::chrono::steady_clock::now());
    if (!parse_status.ok()) {
        context.err << kProgramName << ": seg-rebuild: "
                    << parse_status.to_string() << "\n";
        return 3;
    }

    const auto serialize_start = std::chrono::steady_clock::now();
    auto serialized = parsed.serialize();
    const double serialize_ms =
        elapsed_ms(serialize_start, std::chrono::steady_clock::now());
    if (!serialized.ok()) {
        context.err << kProgramName << ": seg-rebuild: "
                    << serialized.status().to_string() << "\n";
        return 3;
    }

    const std::span<const std::uint8_t> rebuilt(serialized.value());
    const std::span<const std::uint8_t> original(parsed.file_data());
    const std::size_t difference = first_difference(original, rebuilt);
    const bool identical = difference == kNoDifference;

    const common::Status write_status = common::write_all(context.args[1], rebuilt);
    if (!write_status.ok()) {
        context.err << kProgramName << ": seg-rebuild: 写入失败: "
                    << write_status.to_string() << "\n";
        return 3;
    }

    context.out << "seg-rebuild: segments=" << parsed.segment_count()
                << " bytes=" << rebuilt.size()
                << " identical=" << (identical ? "yes" : "no") << "\n";
    context.out << "seg-rebuild: timing parse=" << std::fixed
                << std::setprecision(3) << parse_ms << "ms serialize="
                << serialize_ms << "ms\n";

    if (!identical) {
        context.err << "seg-rebuild: first difference at offset " << difference
                    << " (original size=" << original.size()
                    << ", rebuilt size=" << rebuilt.size() << ")\n";
        return 4;
    }
    return 0;
}


int rebuild_e_command(CommandContext& context) {
    if (context.args.size() != 2) {
        context.err << "用法: " << kProgramName << " rebuild-e <in.e> <out.e>\n";
        return 2;
    }

    container::Container parsed;
    const common::Status parse_status = parsed.parse_file(context.args[0]);
    if (!parse_status.ok()) {
        context.err << kProgramName << ": rebuild-e: "
                    << parse_status.to_string() << "\n";
        return 3;
    }

    auto rebuilt = writer::rebuild_container(parsed);
    if (!rebuilt.ok()) {
        context.err << kProgramName << ": rebuild-e: "
                    << rebuilt.status().to_string() << "\n";
        return 3;
    }
    const writer::ContainerRebuildResult& result = rebuilt.value();

    std::string output_directory;
    if (auto status =
            ensure_parent_directory(context.args[1], output_directory);
        !status.ok()) {
        context.err << kProgramName << ": rebuild-e: " << status.to_string()
                    << "\n";
        return 3;
    }
    if (auto status = common::write_all(context.args[1], result.bytes);
        !status.ok()) {
        context.err << kProgramName << ": rebuild-e: 写入失败: "
                    << status.to_string() << "\n";
        return 3;
    }

    const std::span<const std::uint8_t> original(parsed.file_data());
    const std::span<const std::uint8_t> output(result.bytes);
    const std::size_t difference = first_difference(original, output);
    const bool identical = difference == kNoDifference;

    context.out << "rebuild-e: segments=" << result.stats.segments
                << " bytes=" << result.bytes.size()
                << " identical=" << (identical ? "yes" : "no")
                << " first_diff="
                << (identical ? std::string("none")
                              : std::to_string(difference))
                << "\n";
    if (!identical) {
        context.err << "rebuild-e: first difference at offset " << difference
                    << " (input size=" << original.size()
                    << ", output size=" << output.size() << ")\n";
        return 4;
    }
    return 0;
}


int info_command(CommandContext& context) {
    bool verbose = false;
    std::string_view path;
    for (const std::string_view argument : context.args) {
        if (argument == "--verbose") {
            verbose = true;
        } else if (path.empty()) {
            path = argument;
        } else {
            context.err << "用法: " << kProgramName << " info [--verbose] <file.e>\n";
            return 2;
        }
    }
    if (path.empty()) {
        context.err << "用法: " << kProgramName << " info [--verbose] <file.e>\n";
        return 2;
    }

    container::Container parsed;
    const common::Status container_status = parsed.parse_file(path);
    if (!container_status.ok()) {
        context.err << kProgramName << ": info: " << container_status.to_string()
                    << "\n";
        return 3;
    }
    const bool module_input = path_is_module_input(path, parsed.file_data());

    std::size_t program_index = parsed.segment_count();
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag == model::kProgramSegmentTypeTag) {
            program_index = i;
            break;
        }
    }
    if (program_index == parsed.segment_count()) {
        context.err << kProgramName << ": info: 找不到程序段 0x300\n";
        return 3;
    }

    auto program_result = model::ProgramSegment::parse(parsed.data(program_index));
    if (!program_result.ok()) {
        context.err << kProgramName << ": info: 程序段解析失败: "
                    << program_result.status().to_string() << "\n";
        return 3;
    }
    const model::ProgramSegment& program = program_result.value();
    const model::ModuleInfo module_info = model::parse_module_info(parsed);

    bool trailing_zero = true;
    for (const std::uint8_t byte : program.trailing) {
        if (byte != 0) {
            trailing_zero = false;
            break;
        }
    }

    // 资源段 0x400：窗口/常量计数。没有资源段时按 0 计（既有极简容器兼容）。
    std::size_t window_count = 0;
    std::size_t constant_count = 0;
    std::size_t window_object_count = 0;
    std::size_t resource_index = parsed.segment_count();
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag == model::kResourceSegmentTypeTag) {
            resource_index = i;
            break;
        }
    }
    if (resource_index != parsed.segment_count()) {
        auto resource_result =
            model::ResourceSegment::parse(parsed.data(resource_index));
        if (!resource_result.ok()) {
            context.err << kProgramName << ": info: 资源段解析失败: "
                        << resource_result.status().to_string() << "\n";
            return 3;
        }
        window_count = resource_result.value().windows.size();
        constant_count = resource_result.value().constants.size();
        // 可选摘要：窗口对象表（绑定失败仍计入对象数）。
        auto window_set = model::WindowSet::from_resource(
            resource_result.value(), parsed.data(resource_index));
        if (window_set.ok()) {
            auto object_set = model::build_window_objects(
                window_set.value(), program, module_info);
            if (object_set.ok()) {
                window_object_count = object_set.value().objects.size();
            }
        }
    }

    context.out << "info: libs=" << program.support_libs.size()
                << " assemblies=" << program.assemblies.size()
                << " methods=" << program.methods.size()
                << " variables=" << program.variable_count()
                << " types=" << program.types.size()
                << " dlls=" << program.dlls.size()
                << " globals=" << program.globals.size()
                << " trailing=" << program.trailing.size()
                << " trailing_offset=" << program.trailing_offset
                << " trailing_zero=" << (trailing_zero ? "yes" : "no");
    if (module_input) {
        context.out << " windows=private window_objects=private";
    } else {
        context.out << " windows=" << window_count
                    << " window_objects=" << window_object_count;
    }
    context.out << " constants=" << constant_count
                << " modules=" << module_info.modules.modules.size()
                << " modules2=" << module_info.modules2.modules.size()
                << " groups=" << module_info.groups.groups.size()
                << " symbols=" << module_info.symbols.entries.size()
                << " symbols_named=" << module_info.symbols.named_count()
                << " events=" << module_info.events.size()
                << " public_actions=" << module_info.public_actions.size()
                << " module_issues=" << module_info.issue_count() << "\n";

    for (std::size_t i = 0; i < module_info.modules.modules.size(); ++i) {
        const model::ModuleRecord& module = module_info.modules.modules[i];
        context.out << "module\t" << i << '\t' << tsv_field(module.name)
                    << '\t' << tsv_field(module.path) << '\t'
                    << module.file_size;
        for (const model::ModuleSpace& space : module.spaces) {
            context.out << '\t' << hex_u32(space.tag) << ':' << space.count;
        }
        context.out << '\n';
    }

    for (std::size_t i = 0; i < program.support_libs.size(); ++i) {
        const model::SupportLib& library = program.support_libs[i];
        context.out << "lib\t" << i << '\t' << tsv_field(library.short_name) << '\t'
                    << tsv_field(library.guid) << '\t' << tsv_field(library.major)
                    << '\t' << tsv_field(library.minor) << '\t'
                    << tsv_field(library.display_name) << '\t'
                    << library.command_count_limit << '\t'
                    << library.object_ref_limit << '\t'
                    << library.constant_ref_limit << '\n';
    }

    for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
        const model::Assembly& assembly = program.assemblies[i];
        context.out << "assembly\t" << i << '\t' << hex_u32(assembly.tag) << '\t'
                    << tsv_field(assembly.name) << '\t'
                    << assembly.method_tags.size() << '\t'
                    << assembly.members.vars.size() << '\n';
    }

    if (verbose) {
        for (std::size_t i = 0; i < program.methods.size(); ++i) {
            const model::Method& method = program.methods[i];
            context.out << "method\t" << i << '\t' << hex_u32(method.tag) << '\t'
                        << hex_u32(method.owner) << '\t' << tsv_field(method.name)
                        << '\t' << method.params.vars.size() << '\t'
                        << method.locals.vars.size();
            for (std::size_t section = 0; section < 6; ++section) {
                context.out << '\t' << method.sections.length(section);
            }
            context.out << '\n';
        }
        for (const model::SymbolName& symbol : module_info.symbols.entries) {
            context.out << "symbol\t" << hex_u32(symbol.tag) << '\t'
                        << tsv_field(symbol.name) << '\t'
                        << hex_u32(symbol.hash) << '\t'
                        << symbol.name_offset << '\n';
        }
        for (const model::GroupRecord& group : module_info.groups.groups) {
            context.out << "group\t" << group.id << '\t'
                        << tsv_field(group.name) << '\t' << group.tags.size();
            // 诊断：组内程序集 TAG 与组尾字段（0x0E 取证/生成校对）。
            context.out << '\t';
            for (std::size_t i = 0; i < group.tags.size(); ++i) {
                if (i != 0) context.out << ',';
                context.out << hex_u32(group.tags[i]);
            }
            context.out << '\t' << (group.has_trailer ? group.trailer : 0u)
                        << '\n';
        }
        for (const model::SegmentIssue& issue : module_info.issues) {
            context.out << "module_issue\t" << tsv_field(issue.segment) << '\t'
                        << issue.offset << '\t' << tsv_field(issue.message)
                        << '\n';
        }
    }
    return 0;
}


common::json::Value json_int(std::int32_t value) {
    return common::json::Value::integer(static_cast<std::int64_t>(value));
}


common::json::Value json_size(std::size_t value) {
    return common::json::Value::integer(static_cast<std::int64_t>(value));
}


// C38-4：type_hex/ret_type_hex 契约固定 8 位小写（与通用 hex_u32 大写区分）。
std::string hex_u32_lower(std::uint32_t value) {
    return common::format_hex_u32(value, 8, "0x", common::HexCase::kLower);
}


struct LibInfoFilter {
    std::string command;
    std::string type;
    std::string constant;
    std::string category;
    std::string search;
};


// 过滤器里的纯十进制数字按 index 解释；其余按精确名字匹配。
bool lib_filter_index(std::string_view text, std::uint32_t& index) {
    if (text.empty()) return false;
    std::uint64_t value = 0;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') return false;
        value = value * 10 + static_cast<unsigned>(ch - '0');
        if (value > 0xFFFFFFFFull) return false;
    }
    index = static_cast<std::uint32_t>(value);
    return true;
}


const libmeta::CommandInfo* find_filtered_command(
    const libmeta::LibraryInfo& info, const std::string& query) {
    std::uint32_t index = 0;
    const bool numeric = lib_filter_index(query, index);
    for (const libmeta::CommandInfo& command : info.commands) {
        if (numeric) {
            if (command.index == index) return &command;
        } else if (command.name == query || command.eg_name == query) {
            return &command;
        }
    }
    return nullptr;
}


const libmeta::DataTypeInfo* find_filtered_type(
    const libmeta::LibraryInfo& info, const std::string& query) {
    std::uint32_t index = 0;
    const bool numeric = lib_filter_index(query, index);
    for (const libmeta::DataTypeInfo& type : info.types) {
        if (numeric) {
            if (type.index == index) return &type;
        } else if (type.name == query) {
            return &type;
        }
    }
    return nullptr;
}


const libmeta::ConstInfo* find_filtered_constant(
    const libmeta::LibraryInfo& info, const std::string& query) {
    std::uint32_t index = 0;
    const bool numeric = lib_filter_index(query, index);
    for (const libmeta::ConstInfo& constant : info.constants) {
        if (numeric) {
            if (constant.index == index) return &constant;
        } else if (constant.name == query || constant.eg_name == query) {
            return &constant;
        }
    }
    return nullptr;
}


const libmeta::CategoryInfo* find_filtered_category(
    const libmeta::LibraryInfo& info, const std::string& query) {
    std::uint32_t index = 0;
    const bool numeric = lib_filter_index(query, index);
    for (const libmeta::CategoryInfo& category : info.categories) {
        if (numeric) {
            if (static_cast<std::uint32_t>(category.index) == index) {
                return &category;
            }
        } else if (category.name == query || category.raw == query) {
            return &category;
        }
    }
    return nullptr;
}


bool lib_text_contains_ci(std::string_view text, std::string_view needle) {
    if (needle.empty()) return true;
    if (needle.size() > text.size()) return false;
    const auto lower_ascii = [](char ch) {
        return (ch >= 'A' && ch <= 'Z')
                   ? static_cast<char>(ch - 'A' + 'a')
                   : ch;
    };
    for (std::size_t start = 0; start + needle.size() <= text.size(); ++start) {
        bool matched = true;
        for (std::size_t offset = 0; offset < needle.size(); ++offset) {
            if (lower_ascii(text[start + offset]) !=
                lower_ascii(needle[offset])) {
                matched = false;
                break;
            }
        }
        if (matched) return true;
    }
    return false;
}


// 静态命令符号：通知 14 返回的权威名优先；否则按 codegen 的
// `_<短名>_fn<egName>` 规则推导（ASCII 小写，静态库按小写匹配）。
std::string libmeta_static_symbol(const libmeta::LibraryInfo& info,
                                  const libmeta::CommandInfo& command,
                                  bool naming_available) {
    if (!naming_available || command.eg_name.empty()) return {};
    if (info.static_notify_ok &&
        command.index < info.static_command_function_names.size()) {
        const std::string& name =
            info.static_command_function_names[command.index];
        if (!name.empty()) {
            // codegen 以 `_` + notify 14 名查找 COFF 符号（MSVC C 命名），
            // 公开视图给出同一最终符号。
            return name.front() == '_' ? name : "_" + name;
        }
    }
    std::string symbol = "_";
    for (const char ch : info.short_name) {
        symbol.push_back(static_cast<char>(
            std::tolower(static_cast<unsigned char>(ch))));
    }
    symbol += "_fn";
    for (const char ch : command.eg_name) {
        symbol.push_back(static_cast<char>(
            std::tolower(static_cast<unsigned char>(ch))));
    }
    return symbol;
}


common::json::Value json_hex_u32_lower(std::uint32_t value) {
    return common::json::Value::string(hex_u32_lower(value));
}


common::json::Value libmeta_filter_json(const LibInfoFilter& filter) {
    using common::json::Value;
    Value item = Value::object();
    if (!filter.command.empty()) {
        item.set("command", Value::string(filter.command));
    }
    if (!filter.type.empty()) {
        item.set("type", Value::string(filter.type));
    }
    if (!filter.constant.empty()) {
        item.set("constant", Value::string(filter.constant));
    }
    if (!filter.category.empty()) {
        item.set("category", Value::string(filter.category));
    }
    if (!filter.search.empty()) {
        item.set("search", Value::string(filter.search));
    }
    return item;
}


bool libmeta_filter_empty(const LibInfoFilter& filter) {
    return filter.command.empty() && filter.type.empty() &&
           filter.constant.empty() && filter.category.empty() &&
           filter.search.empty();
}


common::json::Value libmeta_filter_error_json(const LibInfoFilter& filter,
                                              std::string message,
                                              bool internal_view) {
    using common::json::Value;
    Value root = Value::object();
    root.set("schema", Value::string("ecxx-libmeta/1"));
    root.set("ok", Value::boolean(false));
    root.set("command", Value::string("lib-info"));
    root.set("visibility",
             Value::string(internal_view ? "internal" : "public"));
    root.set("filter", libmeta_filter_json(filter));
    Value diagnostics = Value::array();
    Value item = Value::object();
    item.set("code", Value::string("FILTER_NOT_FOUND"));
    item.set("message", Value::string(std::move(message)));
    diagnostics.push(std::move(item));
    root.set("diagnostics", std::move(diagnostics));
    return root;
}


common::json::Value libmeta_load_error_json(std::string message,
                                            bool internal_view) {
    using common::json::Value;
    Value root = Value::object();
    root.set("schema", Value::string("ecxx-libmeta/1"));
    root.set("ok", Value::boolean(false));
    root.set("command", Value::string("lib-info"));
    root.set("visibility",
             Value::string(internal_view ? "internal" : "public"));
    Value diagnostics = Value::array();
    Value item = Value::object();
    item.set("code", Value::string("LOAD_ERROR"));
    item.set("message", Value::string(std::move(message)));
    diagnostics.push(std::move(item));
    root.set("diagnostics", std::move(diagnostics));
    return root;
}


common::json::Value libmeta_to_json(const libmeta::LibraryInfo& info) {
    using common::json::Value;

    Value root = Value::object();
    root.set("schema", Value::string("ecxx-libmeta/1"));
    root.set("reader", Value::string("ecxx::libmeta"));

    Value source = Value::object();
    source.set("path", Value::string(info.path));
    source.set("short_name", Value::string(info.short_name));
    root.set("source", std::move(source));

    Value lib = Value::object();
    lib.set("name", Value::string(info.name));
    lib.set("guid", Value::string(info.guid));
    lib.set("explain", Value::string(info.explain));
    lib.set("format_version", json_uint(info.format_version));
    lib.set("major_version", json_int(info.major_version));
    lib.set("minor_version", json_int(info.minor_version));
    lib.set("build_number", json_int(info.build_number));
    lib.set("version", Value::string(std::to_string(info.major_version) + "." +
                                     std::to_string(info.minor_version) + "." +
                                     std::to_string(info.build_number)));
    lib.set("req_sys_major", json_int(info.req_sys_major));
    lib.set("req_sys_minor", json_int(info.req_sys_minor));
    lib.set("req_krnl_major", json_int(info.req_krnl_major));
    lib.set("req_krnl_minor", json_int(info.req_krnl_minor));
    lib.set("language", json_int(info.language));
    lib.set("state", json_uint(info.state));
    lib.set("author", Value::string(info.author));
    lib.set("zip_code", Value::string(info.zip_code));
    lib.set("address", Value::string(info.address));
    lib.set("photo", Value::string(info.photo));
    lib.set("fax", Value::string(info.fax));
    lib.set("email", Value::string(info.email));
    lib.set("homepage", Value::string(info.homepage));
    lib.set("other", Value::string(info.other));
    lib.set("depend_files", Value::string(info.depend_files));
    lib.set("category_count", json_size(info.categories.size()));
    lib.set("cmd_count", json_size(info.commands.size()));
    lib.set("datatype_count", json_size(info.types.size()));
    lib.set("const_count", json_size(info.constants.size()));
    lib.set("varargs", json_size(info.vararg_count()));
    lib.set("static_symbol_naming",
            Value::boolean(info.has_static_symbol_naming()));
    lib.set("command_names_available",
            Value::boolean(info.command_names_available()));
    lib.set("note", info.note.empty() ? Value::null()
                                      : Value::string(info.note));
    root.set("lib", std::move(lib));

    Value categories = Value::array();
    categories.items().reserve(info.categories.size());
    for (const libmeta::CategoryInfo& category : info.categories) {
        Value item = Value::object();
        item.set("index", json_int(category.index));
        item.set("display_order", json_int(category.display_order));
        item.set("name", Value::string(category.name));
        item.set("raw", Value::string(category.raw));
        categories.push(std::move(item));
    }
    root.set("categories", std::move(categories));

    Value types = Value::array();
    types.items().reserve(info.types.size());
    for (const libmeta::DataTypeInfo& type : info.types) {
        Value item = Value::object();
        item.set("index", json_uint(type.index));
        item.set("name", Value::string(type.name));
        item.set("eg_name", Value::string(type.eg_name));
        item.set("explain", Value::string(type.explain));
        item.set("cmd_count", json_int(type.cmd_count));
        Value indices = Value::array();
        indices.items().reserve(type.cmd_indices.size());
        for (const std::uint32_t index : type.cmd_indices) {
            indices.push(json_uint(index));
        }
        item.set("cmd_indices", std::move(indices));
        item.set("state", json_uint(type.state));
        item.set("unit_bmp_id", json_uint(type.unit_bmp_id));
        item.set("event_count", json_int(type.event_count));
        item.set("property_count", json_int(type.property_count));
        item.set("has_interface", Value::boolean(type.has_interface));
        item.set("element_count", json_int(type.element_count));
        types.push(std::move(item));
    }
    root.set("types", std::move(types));

    Value commands = Value::array();
    commands.items().reserve(info.commands.size());
    for (const libmeta::CommandInfo& command : info.commands) {
        Value item = Value::object();
        item.set("index", json_uint(command.index));
        item.set("name", Value::string(command.name));
        item.set("eg_name", Value::string(command.eg_name));
        item.set("explain", Value::string(command.explain));
        item.set("category", json_int(command.category));
        item.set("state", json_uint(command.state));
        item.set("ret_type", json_uint(command.ret_type));
        item.set("reserved", json_uint(command.reserved));
        item.set("user_level", json_int(command.user_level));
        item.set("bitmap_index", json_int(command.bitmap_index));
        item.set("bitmap_count", json_int(command.bitmap_count));
        item.set("arg_count", json_int(command.arg_count));
        item.set("has_impl", Value::boolean(command.has_impl));
        item.set("varargs", Value::boolean(command.varargs()));
        item.set("is_member", Value::boolean(command.is_member()));
        Value args = Value::array();
        args.items().reserve(command.args.size());
        for (const libmeta::ArgInfo& arg : command.args) {
            Value arg_item = Value::object();
            arg_item.set("name", Value::string(arg.name));
            arg_item.set("explain", Value::string(arg.explain));
            arg_item.set("bitmap_index", json_int(arg.bitmap_index));
            arg_item.set("bitmap_count", json_int(arg.bitmap_count));
            arg_item.set("type", json_uint(arg.type));
            arg_item.set("default", json_int(arg.default_value));
            arg_item.set("state", json_uint(arg.state));
            arg_item.set("has_default", Value::boolean(arg.has_default()));
            arg_item.set("default_text",
                         arg.default_text.empty()
                             ? Value::null()
                             : Value::string(arg.default_text));
            args.push(std::move(arg_item));
        }
        item.set("args", std::move(args));
        commands.push(std::move(item));
    }
    root.set("commands", std::move(commands));

    Value constants = Value::array();
    constants.items().reserve(info.constants.size());
    for (const libmeta::ConstInfo& constant : info.constants) {
        Value item = Value::object();
        item.set("index", json_uint(constant.index));
        item.set("name", Value::string(constant.name));
        item.set("eg_name", Value::string(constant.eg_name));
        item.set("explain", Value::string(constant.explain));
        item.set("layout", json_int(constant.layout));
        item.set("type", json_int(constant.type));
        item.set("text", constant.text.empty()
                             ? Value::null()
                             : Value::string(constant.text));
        item.set("value", std::isfinite(constant.value)
                              ? common::json::Value::number(constant.value)
                              : Value::null());
        constants.push(std::move(item));
    }
    root.set("constants", std::move(constants));
    return root;
}


// ---------- C38-4：public / internal 两套视图 ----------

common::json::Value libmeta_arg_json(const libmeta::ArgInfo& arg,
                                     bool internal_view) {
    using common::json::Value;
    Value item = Value::object();
    item.set("name", Value::string(arg.name));
    item.set("explain", Value::string(arg.explain));
    item.set("type", json_uint(arg.type));
    item.set("type_hex", json_hex_u32_lower(arg.type));
    item.set("has_default", Value::boolean(arg.has_default()));
    item.set("default", json_int(arg.default_value));
    item.set("default_text", arg.default_text.empty()
                                 ? Value::null()
                                 : Value::string(arg.default_text));
    if (internal_view) {
        item.set("bitmap_index", json_int(arg.bitmap_index));
        item.set("bitmap_count", json_int(arg.bitmap_count));
        item.set("state", json_uint(arg.state));
    }
    return item;
}


common::json::Value libmeta_element_json(
    const libmeta::DataTypeElementInfo& element, bool internal_view) {
    using common::json::Value;
    Value item = Value::object();
    item.set("index", json_uint(element.index));
    item.set("name", Value::string(element.name));
    item.set("type", json_uint(element.type));
    item.set("type_hex", json_hex_u32_lower(element.type));
    item.set("is_array", Value::boolean(element.is_array));
    item.set("default", json_int(element.default_value));
    if (internal_view) {
        item.set("eg_name", Value::string(element.eg_name));
        item.set("explain", Value::string(element.explain));
        item.set("state", json_uint(element.state));
        item.set("default_value", json_int(element.default_value));
        item.set("default_text", element.default_text.empty()
                                    ? Value::null()
                                    : Value::string(element.default_text));
    }
    return item;
}


common::json::Value libmeta_event_json(const libmeta::EventInfo& event,
                                       bool internal_view) {
    using common::json::Value;
    Value item = Value::object();
    item.set("index", json_uint(event.index));
    item.set("name", Value::string(event.name));
    item.set("arg_count", json_int(event.arg_count));
    item.set("ret_type", json_uint(event.ret_type));
    if (internal_view) {
        item.set("explain", Value::string(event.explain));
        item.set("state", json_uint(event.state));
    }
    return item;
}


common::json::Value libmeta_property_json(
    const libmeta::DataTypePropertyInfo& property, bool internal_view) {
    using common::json::Value;
    Value item = Value::object();
    item.set("index", json_uint(property.index));
    item.set("name", Value::string(property.name));
    item.set("eg_name", Value::string(property.eg_name));
    item.set("ud_type", json_uint(property.ud_type));
    item.set("pick", json_uint(property.pick));
    // form.json 落点：前 8 个基本属性用中文顶层键；专属属性写入 `属性`
    // 对象。调用方据此纠正“把标题写在顶层”等误用。
    item.set("form_key",
             Value::string(libmeta::unit_property_form_key(property.index)));
    // 公开视图只暴露只读语义（state bit2），原始 state 留在 internal。
    item.set("readonly", Value::boolean((property.state & 4u) != 0));
    // m_szzPickStr 候选文本按需读取（仅 --type/--all 进入本函数）；
    // 空数组不输出以省体积。UD_PICK_SPEC_INT(1000) 是 值/说明 成对结构，
    // 用 pick_choices 表达，避免调用方再猜交替顺序。
    const std::vector<std::string>& pick_texts =
        libmeta::property_pick_texts(property);
    if (property.pick_spec_int()) {
        if (!pick_texts.empty()) {
            Value choices = Value::array();
            choices.items().reserve((pick_texts.size() + 1) / 2);
            for (std::size_t i = 0; i < pick_texts.size(); i += 2) {
                Value choice = Value::object();
                choice.set("value", Value::string(pick_texts[i]));
                choice.set("text",
                           Value::string(i + 1 < pick_texts.size()
                                             ? pick_texts[i + 1]
                                             : std::string()));
                choices.push(std::move(choice));
            }
            item.set("pick_choices", std::move(choices));
        }
    } else if (!pick_texts.empty()) {
        Value texts = Value::array();
        texts.items().reserve(pick_texts.size());
        for (const std::string& text : pick_texts) {
            texts.push(Value::string(text));
        }
        item.set("pick_texts", std::move(texts));
    }
    if (internal_view) {
        item.set("explain", Value::string(property.explain));
        item.set("state", json_uint(property.state));
    }
    return item;
}


common::json::Value libmeta_command_json(const libmeta::LibraryInfo& info,
                                         const libmeta::CommandInfo& command,
                                         bool naming_available,
                                         bool internal_view) {
    using common::json::Value;
    Value item = Value::object();
    item.set("index", json_uint(command.index));
    item.set("name", Value::string(command.name));
    item.set("eg_name", Value::string(command.eg_name));
    item.set("explain", Value::string(command.explain));
    item.set("category", json_int(command.category));
    item.set("ret_type", json_uint(command.ret_type));
    item.set("ret_type_hex", json_hex_u32_lower(command.ret_type));
    item.set("arg_count", json_int(command.arg_count));
    Value args = Value::array();
    args.items().reserve(command.args.size());
    for (const libmeta::ArgInfo& arg : command.args) {
        args.push(libmeta_arg_json(arg, internal_view));
    }
    item.set("args", std::move(args));
    item.set("varargs", Value::boolean(command.varargs()));
    item.set("is_member", Value::boolean(command.is_member()));
    item.set("disabled_in_release",
             Value::boolean(command.disabled_in_release()));
    item.set("has_impl", Value::boolean(command.has_impl));
    const std::string symbol =
        libmeta_static_symbol(info, command, naming_available);
    item.set("static_symbol", symbol.empty() ? Value::null()
                                             : Value::string(symbol));
    if (internal_view) {
        item.set("state", json_uint(command.state));
        item.set("reserved", json_uint(command.reserved));
        item.set("user_level", json_int(command.user_level));
        item.set("bitmap_index", json_int(command.bitmap_index));
        item.set("bitmap_count", json_int(command.bitmap_count));
    }
    return item;
}


void libmeta_type_state_flags(common::json::Value& item,
                              std::uint32_t state);


common::json::Value libmeta_type_json(const libmeta::DataTypeInfo& type,
                                      bool internal_view) {
    using common::json::Value;
    Value item = Value::object();
    item.set("index", json_uint(type.index));
    item.set("name", Value::string(type.name));
    item.set("eg_name", Value::string(type.eg_name));
    item.set("explain", Value::string(type.explain));
    // 派生布尔位；公开视图不输出原始 type.state，但语义位可用。
    libmeta_type_state_flags(item, type.state);
    item.set("cmd_count", json_int(type.cmd_count));
    Value indices = Value::array();
    indices.items().reserve(type.cmd_indices.size());
    for (const std::uint32_t index : type.cmd_indices) {
        indices.push(json_uint(index));
    }
    item.set("cmd_indices", std::move(indices));
    Value elements = Value::array();
    elements.items().reserve(type.elements.size());
    for (const libmeta::DataTypeElementInfo& element : type.elements) {
        elements.push(libmeta_element_json(element, internal_view));
    }
    item.set("elements", std::move(elements));
    Value events = Value::array();
    events.items().reserve(type.events.size());
    for (const libmeta::EventInfo& event : type.events) {
        events.push(libmeta_event_json(event, internal_view));
    }
    item.set("events", std::move(events));
    Value properties = Value::array();
    properties.items().reserve(type.properties.size());
    for (const libmeta::DataTypePropertyInfo& property : type.properties) {
        properties.push(libmeta_property_json(property, internal_view));
    }
    item.set("properties", std::move(properties));
    if (internal_view) {
        item.set("state", json_uint(type.state));
        item.set("unit_bmp_id", json_uint(type.unit_bmp_id));
        item.set("has_interface", Value::boolean(type.has_interface));
        item.set("event_count", json_int(type.event_count));
        item.set("property_count", json_int(type.property_count));
        item.set("element_count", json_int(type.element_count));
    }
    return item;
}


common::json::Value libmeta_category_json(const libmeta::CategoryInfo& category,
                                          bool internal_view) {
    using common::json::Value;
    Value item = Value::object();
    item.set("index", json_int(category.index));
    item.set("display_order", json_int(category.display_order));
    item.set("name", Value::string(category.name));
    if (internal_view) {
        item.set("raw", Value::string(category.raw));
    }
    return item;
}


common::json::Value libmeta_public_lib_json(const libmeta::LibraryInfo& info) {
    using common::json::Value;
    Value lib = Value::object();
    lib.set("name", Value::string(info.name));
    lib.set("short_name", Value::string(info.short_name));
    lib.set("guid", Value::string(info.guid));
    lib.set("explain", Value::string(info.explain));
    lib.set("version", Value::string(std::to_string(info.major_version) + "." +
                                     std::to_string(info.minor_version) + "." +
                                     std::to_string(info.build_number)));
    lib.set("format_version", json_uint(info.format_version));
    lib.set("language", json_int(info.language));
    lib.set("static_symbol_naming",
            Value::boolean(info.has_static_symbol_naming()));
    lib.set("command_names_available",
            Value::boolean(info.command_names_available()));
    lib.set("category_count", json_size(info.categories.size()));
    lib.set("cmd_count", json_size(info.commands.size()));
    lib.set("datatype_count", json_size(info.types.size()));
    lib.set("const_count", json_size(info.constants.size()));
    lib.set("varargs", json_size(info.vararg_count()));
    return lib;
}


common::json::Value libmeta_public_json(
    const libmeta::LibraryInfo& info,
    const std::vector<const libmeta::CommandInfo*>& commands,
    const std::vector<const libmeta::DataTypeInfo*>& types,
    const LibInfoFilter& filter) {
    using common::json::Value;
    Value root = Value::object();
    root.set("schema", Value::string("ecxx-libmeta/1"));
    root.set("ok", Value::boolean(true));
    root.set("command", Value::string("lib-info"));
    root.set("visibility", Value::string("public"));
    root.set("reader", Value::string("ecxx::libmeta"));

    Value source = Value::object();
    source.set("path", Value::string(info.path));
    source.set("short_name", Value::string(info.short_name));
    root.set("source", std::move(source));
    root.set("lib", libmeta_public_lib_json(info));
    if (!filter.command.empty() || !filter.type.empty()) {
        root.set("filter", libmeta_filter_json(filter));
    }

    Value categories = Value::array();
    categories.items().reserve(info.categories.size());
    for (const libmeta::CategoryInfo& category : info.categories) {
        categories.push(libmeta_category_json(category, false));
    }
    root.set("categories", std::move(categories));

    const bool naming_available = info.has_static_symbol_naming();
    Value types_json = Value::array();
    types_json.items().reserve(types.size());
    for (const libmeta::DataTypeInfo* type : types) {
        types_json.push(libmeta_type_json(*type, false));
    }
    root.set("types", std::move(types_json));

    Value commands_json = Value::array();
    commands_json.items().reserve(commands.size());
    for (const libmeta::CommandInfo* command : commands) {
        commands_json.push(
            libmeta_command_json(info, *command, naming_available, false));
    }
    root.set("commands", std::move(commands_json));

    Value constants = Value::array();
    constants.items().reserve(info.constants.size());
    for (const libmeta::ConstInfo& constant : info.constants) {
        Value item = Value::object();
        item.set("index", json_uint(constant.index));
        item.set("name", Value::string(constant.name));
        item.set("eg_name", Value::string(constant.eg_name));
        item.set("explain", Value::string(constant.explain));
        item.set("layout", json_int(constant.layout));
        item.set("type", json_int(constant.type));
        item.set("text", constant.text.empty()
                             ? Value::null()
                             : Value::string(constant.text));
        item.set("value", std::isfinite(constant.value)
                              ? common::json::Value::number(constant.value)
                              : Value::null());
        constants.push(std::move(item));
    }
    root.set("constants", std::move(constants));
    return root;
}


common::json::Value libmeta_internal_json(
    const libmeta::LibraryInfo& info,
    const std::vector<const libmeta::CommandInfo*>& commands,
    const std::vector<const libmeta::DataTypeInfo*>& types,
    const LibInfoFilter& filter) {
    using common::json::Value;
    // 内部视图保留旧 `libmeta_to_json` 的全部字段，再补充原始位/静态通知。
    Value legacy = libmeta_to_json(info);

    if (Value* lib = legacy.find("lib"); lib != nullptr) {
        lib->set("static_notify_probed",
                 Value::boolean(info.static_notify_probed));
        lib->set("static_notify_ok", Value::boolean(info.static_notify_ok));
        lib->set("static_notify_error",
                 info.static_notify_error.empty()
                     ? Value::null()
                     : Value::string(info.static_notify_error));
        Value names = Value::array();
        names.items().reserve(info.static_command_function_names.size());
        for (const std::string& name : info.static_command_function_names) {
            names.push(name.empty() ? Value::null() : Value::string(name));
        }
        lib->set("static_command_function_names", std::move(names));
        lib->set("static_notify_function_name",
                 info.static_notify_function_name.empty()
                     ? Value::null()
                     : Value::string(info.static_notify_function_name));
        Value dependent = Value::array();
        dependent.items().reserve(info.static_dependent_libs.size());
        for (const std::string& name : info.static_dependent_libs) {
            dependent.push(Value::string(name));
        }
        lib->set("static_dependent_libs", std::move(dependent));
    }

    const bool naming_available = info.has_static_symbol_naming();
    Value commands_json = Value::array();
    commands_json.items().reserve(commands.size());
    for (const libmeta::CommandInfo* command : commands) {
        commands_json.push(
            libmeta_command_json(info, *command, naming_available, true));
    }
    legacy.set("commands", std::move(commands_json));

    Value types_json = Value::array();
    types_json.items().reserve(types.size());
    for (const libmeta::DataTypeInfo* type : types) {
        types_json.push(libmeta_type_json(*type, true));
    }
    legacy.set("types", std::move(types_json));

    // 统一根字段顺序：schema/ok/command/visibility 在前。
    Value root = Value::object();
    root.set("schema", Value::string("ecxx-libmeta/1"));
    root.set("ok", Value::boolean(true));
    root.set("command", Value::string("lib-info"));
    root.set("visibility", Value::string("internal"));
    for (auto& member : legacy.members()) {
        if (member.first == "schema") continue;
        root.set(member.first, std::move(member.second));
    }
    if (!filter.command.empty() || !filter.type.empty()) {
        root.set("filter", libmeta_filter_json(filter));
    }
    return root;
}


// ---------- B104：分级视图（默认概要 → 目录 → 详情；--all 全量） ----------

enum class LibInfoView {
    kSummary,
    kTypes,
    kType,
    kCommands,
    kCommand,
    kConstants,
    kConstant,
    kAll,
};


const char* lib_info_view_name(LibInfoView view) {
    switch (view) {
        case LibInfoView::kSummary: return "summary";
        case LibInfoView::kTypes: return "types";
        case LibInfoView::kType: return "type";
        case LibInfoView::kCommands: return "commands";
        case LibInfoView::kCommand: return "command";
        case LibInfoView::kConstants: return "constants";
        case LibInfoView::kConstant: return "constant";
        case LibInfoView::kAll: return "all";
    }
    return "summary";
}


// 内部视图沿用旧 lib 对象（含 state/联系方式/静态通知探测结果）。
common::json::Value libmeta_lib_view_json(const libmeta::LibraryInfo& info,
                                          bool internal_view) {
    using common::json::Value;
    if (!internal_view) return libmeta_public_lib_json(info);
    Value legacy = libmeta_to_json(info);
    Value* lib = legacy.find("lib");
    if (lib == nullptr) return Value::object();
    lib->set("static_notify_probed",
             Value::boolean(info.static_notify_probed));
    lib->set("static_notify_ok", Value::boolean(info.static_notify_ok));
    lib->set("static_notify_error",
             info.static_notify_error.empty()
                 ? Value::null()
                 : Value::string(info.static_notify_error));
    Value names = Value::array();
    names.items().reserve(info.static_command_function_names.size());
    for (const std::string& name : info.static_command_function_names) {
        names.push(name.empty() ? Value::null() : Value::string(name));
    }
    lib->set("static_command_function_names", std::move(names));
    lib->set("static_notify_function_name",
             info.static_notify_function_name.empty()
                 ? Value::null()
                 : Value::string(info.static_notify_function_name));
    Value dependent = Value::array();
    dependent.items().reserve(info.static_dependent_libs.size());
    for (const std::string& name : info.static_dependent_libs) {
        dependent.push(Value::string(name));
    }
    lib->set("static_dependent_libs", std::move(dependent));
    return std::move(*lib);
}


common::json::Value libmeta_view_root(const libmeta::LibraryInfo& info,
                                      bool internal_view,
                                      LibInfoView view) {
    using common::json::Value;
    Value root = Value::object();
    root.set("schema", Value::string("ecxx-libmeta/1"));
    root.set("ok", Value::boolean(true));
    root.set("command", Value::string("lib-info"));
    root.set("visibility",
             Value::string(internal_view ? "internal" : "public"));
    root.set("view", Value::string(lib_info_view_name(view)));
    root.set("reader", Value::string("ecxx::libmeta"));

    Value source = Value::object();
    source.set("path", Value::string(info.path));
    source.set("short_name", Value::string(info.short_name));
    root.set("source", std::move(source));
    root.set("lib", libmeta_lib_view_json(info, internal_view));

    Value categories = Value::array();
    categories.items().reserve(info.categories.size());
    for (const libmeta::CategoryInfo& category : info.categories) {
        categories.push(libmeta_category_json(category, internal_view));
    }
    root.set("categories", std::move(categories));
    return root;
}


// 类型 state 的语义布尔位（lib2.h LDT_*）。保留原始 `state`，同时给出
// 调用方无需记住位定义即可判断的派生字段。
void libmeta_type_state_flags(common::json::Value& item,
                              std::uint32_t state) {
    item.set("is_hidden", common::json::Value::boolean((state & 0x0001u) != 0));
    item.set("is_error", common::json::Value::boolean((state & 0x0002u) != 0));
    item.set("is_window_unit",
             common::json::Value::boolean((state & 0x0040u) != 0));
    item.set("is_container",
             common::json::Value::boolean((state & 0x0080u) != 0));
    item.set("is_function_provider",
             common::json::Value::boolean((state & 0x8000u) != 0));
}


common::json::Value libmeta_type_summary_json(
    const libmeta::DataTypeInfo& type) {
    using common::json::Value;
    Value item = Value::object();
    item.set("index", json_uint(type.index));
    item.set("name", Value::string(type.name));
    item.set("eg_name", Value::string(type.eg_name));
    item.set("state", json_uint(type.state));
    libmeta_type_state_flags(item, type.state);
    item.set("cmd_count", json_int(type.cmd_count));
    item.set("event_count", json_int(type.event_count));
    item.set("property_count", json_int(type.property_count));
    item.set("element_count", json_int(type.element_count));
    return item;
}


common::json::Value libmeta_command_summary_json(
    const libmeta::CommandInfo& command) {
    using common::json::Value;
    Value item = Value::object();
    item.set("index", json_uint(command.index));
    item.set("name", Value::string(command.name));
    item.set("eg_name", Value::string(command.eg_name));
    item.set("category", json_int(command.category));
    item.set("ret_type", json_uint(command.ret_type));
    item.set("ret_type_hex", json_hex_u32_lower(command.ret_type));
    item.set("arg_count", json_int(command.arg_count));
    item.set("state", json_uint(command.state));
    return item;
}


common::json::Value libmeta_constant_json(const libmeta::ConstInfo& constant,
                                          bool detail) {
    using common::json::Value;
    Value item = Value::object();
    item.set("index", json_uint(constant.index));
    item.set("name", Value::string(constant.name));
    item.set("eg_name", Value::string(constant.eg_name));
    if (detail) {
        item.set("explain", Value::string(constant.explain));
        item.set("layout", json_int(constant.layout));
    }
    item.set("type", json_int(constant.type));
    item.set("text", constant.text.empty() ? Value::null()
                                           : Value::string(constant.text));
    item.set("value", std::isfinite(constant.value)
                          ? common::json::Value::number(constant.value)
                          : Value::null());
    return item;
}


void lib_info_print_summary(std::ostream& out,
                            const libmeta::LibraryInfo& info,
                            bool internal_view) {
    out << "lib-info: visibility="
        << (internal_view ? "internal" : "public")
        << " name=" << info.name
        << " short=" << info.short_name << " guid=" << info.guid
        << " version=" << info.major_version << '.'
        << info.minor_version << '.' << info.build_number
        << " format=" << info.format_version
        << " language=" << info.language << "\n";
    out << "lib-info: commands=" << info.command_count()
        << " types=" << info.type_count()
        << " constants=" << info.constant_count()
        << " categories=" << info.categories.size()
        << " varargs=" << info.vararg_count()
        << " static_names="
        << (info.has_static_symbol_naming() ? "yes" : "no")
        << " command_names="
        << (info.command_names_available() ? "yes" : "no") << "\n";
    out << "lib-info: path=" << info.path << "\n";
    if (!info.note.empty()) {
        out << "lib-info: note=" << info.note << "\n";
    }
}


void lib_info_print_type_detail(std::ostream& out,
                                const libmeta::DataTypeInfo& type) {
    out << "type " << type.index << " name=" << type.name
        << " eg_name=" << type.eg_name << " state=" << type.state
        << " cmds=" << type.cmd_count << " events=" << type.event_count
        << " properties=" << type.property_count
        << " elements=" << type.element_count << "\n";
    if (!type.explain.empty()) out << "explain: " << type.explain << "\n";
    for (const libmeta::DataTypeElementInfo& element : type.elements) {
        out << "  element " << element.index << " name=" << element.name
            << " type=" << hex_u32_lower(element.type)
            << " array=" << (element.is_array ? 1 : 0)
            << " default=" << element.default_value << "\n";
    }
    for (const libmeta::EventInfo& event : type.events) {
        out << "  event " << event.index << " name=" << event.name
            << " args=" << event.arg_count
            << " ret=" << hex_u32_lower(event.ret_type) << "\n";
    }
    for (const libmeta::DataTypePropertyInfo& property : type.properties) {
        out << "  property " << property.index << " name=" << property.name
            << " eg_name=" << property.eg_name
            << " ud=" << hex_u32_lower(property.ud_type)
            << " pick=" << property.pick
            << " readonly=" << ((property.state & 4u) != 0 ? 1 : 0) << "\n";
        const std::vector<std::string>& pick_texts =
            libmeta::property_pick_texts(property);
        if (pick_texts.empty()) continue;
        if (property.pick_spec_int()) {
            for (std::size_t i = 0; i < pick_texts.size(); i += 2) {
                out << "    pick_choice value=" << pick_texts[i]
                    << " text="
                    << (i + 1 < pick_texts.size() ? pick_texts[i + 1]
                                                  : std::string())
                    << "\n";
            }
        } else {
            for (const std::string& text : pick_texts) {
                out << "    pick_text=" << text << "\n";
            }
        }
    }
}


void lib_info_print_command_detail(std::ostream& out,
                                   const libmeta::CommandInfo& command) {
    out << "command " << command.index << " name=" << command.name
        << " eg_name=" << command.eg_name
        << " category=" << command.category
        << " ret=" << hex_u32_lower(command.ret_type)
        << " args=" << command.arg_count
        << " varargs=" << (command.varargs() ? 1 : 0)
        << " is_member=" << (command.is_member() ? 1 : 0)
        << " has_impl=" << (command.has_impl ? 1 : 0) << "\n";
    if (!command.explain.empty()) out << "explain: " << command.explain << "\n";
    for (const libmeta::ArgInfo& arg : command.args) {
        out << "  arg name=" << arg.name
            << " type=" << hex_u32_lower(arg.type)
            << " default=" << arg.has_default()
            << " value=" << arg.default_value;
        if (!arg.default_text.empty()) out << " text=" << arg.default_text;
        out << "\n";
        if (!arg.explain.empty()) out << "    " << arg.explain << "\n";
    }
}


void lib_info_print_constant_detail(std::ostream& out,
                                    const libmeta::ConstInfo& constant) {
    out << "constant " << constant.index << " name=" << constant.name
        << " eg_name=" << constant.eg_name << " type=" << constant.type
        << " layout=" << constant.layout;
    if (!constant.text.empty()) out << " text=" << constant.text;
    if (std::isfinite(constant.value)) out << " value=" << constant.value;
    out << "\n";
    if (!constant.explain.empty()) out << "explain: " << constant.explain << "\n";
}


int lib_info_command(CommandContext& context) {
    constexpr std::string_view kUsage =
        "用法: ecxx lib-info <短名|路径> [--json] [--internal]\n"
        "      默认只输出概要；按需展开：\n"
        "        --types | --type <name|index>\n"
        "        --commands [--category <name|index>] [--search <子串>]\n"
        "        --command <name|eg_name|index>\n"
        "        --constants | --constant <name|index>\n"
        "        --all（全量，体积大，AI 慎用）\n";
    bool json_output = false;
    bool internal_view = false;
    LibInfoView view = LibInfoView::kSummary;
    bool view_explicit = false;
    LibInfoFilter filter;
    std::string target;

    const auto set_view = [&](LibInfoView selected,
                              std::string_view option) -> bool {
        if (view_explicit) {
            context.err << kProgramName << ": lib-info: 选项冲突: " << option
                        << "（一次只能选择一种视图）\n"
                        << kUsage;
            return false;
        }
        view = selected;
        view_explicit = true;
        return true;
    };

    for (std::size_t i = 0; i < context.args.size(); ++i) {
        const std::string_view argument = context.args[i];
        if (argument == "--help" || argument == "-h") {
            context.out << kUsage;
            return 0;
        }
        if (argument == "--json") {
            json_output = true;
        } else if (argument == "--internal") {
            internal_view = true;
        } else if (argument == "--all") {
            if (!set_view(LibInfoView::kAll, argument)) return 2;
        } else if (argument == "--types") {
            if (!set_view(LibInfoView::kTypes, argument)) return 2;
        } else if (argument == "--commands") {
            if (!set_view(LibInfoView::kCommands, argument)) return 2;
        } else if (argument == "--constants") {
            if (!set_view(LibInfoView::kConstants, argument)) return 2;
        } else if (argument == "--command" || argument == "--type" ||
                   argument == "--constant" || argument == "--category" ||
                   argument == "--search") {
            if (i + 1 >= context.args.size()) {
                context.err << kProgramName << ": lib-info: " << argument
                            << " 缺少取值\n" << kUsage;
                return 2;
            }
            const std::string value(context.args[++i]);
            if (argument == "--command") {
                filter.command = value;
                if (!set_view(LibInfoView::kCommand, argument)) return 2;
            } else if (argument == "--type") {
                filter.type = value;
                if (!set_view(LibInfoView::kType, argument)) return 2;
            } else if (argument == "--constant") {
                filter.constant = value;
                if (!set_view(LibInfoView::kConstant, argument)) return 2;
            } else if (argument == "--category") {
                filter.category = value;
            } else {
                filter.search = value;
            }
        } else if (!argument.empty() && argument.front() == '-') {
            context.err << kProgramName << ": lib-info: 未知选项: " << argument
                        << "\n" << kUsage;
            return 2;
        } else if (target.empty()) {
            target = std::string(argument);
        } else {
            context.err << kUsage;
            return 2;
        }
    }
    if (target.empty()) {
        context.err << kUsage;
        return 2;
    }
    if (!view_explicit) {
        view = internal_view ? LibInfoView::kAll : LibInfoView::kSummary;
    }
    if ((!filter.category.empty() || !filter.search.empty()) &&
        view != LibInfoView::kCommands) {
        context.err << kProgramName
                    << ": lib-info: --category/--search 只能与 --commands "
                       "一起使用\n"
                    << kUsage;
        return 2;
    }

    auto loaded = libmeta::load_library(target);
    if (!loaded.ok()) {
        const std::string message = loaded.status().to_string();
        if (json_output) {
            context.out << common::json::serialize(
                               libmeta_load_error_json(message, internal_view),
                               2)
                        << "\n";
        } else {
            context.err << kProgramName << ": lib-info: " << message << "\n";
        }
        return 3;
    }
    const libmeta::LibraryInfo& info = *loaded.value();

    const auto emit_json = [&](const common::json::Value& root) {
        context.out << common::json::serialize(root, 2) << "\n";
    };
    const auto emit_filter_error = [&](std::string message) {
        if (json_output) {
            emit_json(
                libmeta_filter_error_json(filter, message, internal_view));
        } else {
            context.err << kProgramName << ": lib-info: " << message << "\n";
        }
        return 3;
    };

    const auto print_type_line = [](std::ostream& out,
                                    const libmeta::DataTypeInfo& type) {
        out << "type " << type.index << " name=" << type.name
            << " eg_name=" << type.eg_name << " state=" << type.state
            << " cmds=" << type.cmd_count << " events=" << type.event_count
            << " properties=" << type.property_count
            << " elements=" << type.element_count << "\n";
    };
    const auto print_command_line = [](std::ostream& out,
                                       const libmeta::CommandInfo& command) {
        out << "cmd " << command.index << " name=" << command.name
            << " eg_name=" << command.eg_name
            << " category=" << command.category
            << " ret=" << hex_u32_lower(command.ret_type)
            << " args=" << command.arg_count << " state=" << command.state
            << "\n";
    };
    const auto print_constant_line = [](std::ostream& out,
                                        const libmeta::ConstInfo& constant) {
        out << "const " << constant.index << " name=" << constant.name
            << " eg_name=" << constant.eg_name << " type=" << constant.type;
        if (!constant.text.empty()) out << " text=" << constant.text;
        if (std::isfinite(constant.value)) {
            out << " value=" << constant.value;
        }
        out << "\n";
    };

    if (view == LibInfoView::kSummary) {
        if (json_output) {
            emit_json(libmeta_view_root(info, internal_view, view));
        } else {
            lib_info_print_summary(context.out, info, internal_view);
        }
        return 0;
    }

    if (view == LibInfoView::kTypes) {
        if (json_output) {
            common::json::Value root =
                libmeta_view_root(info, internal_view, view);
            common::json::Value types = common::json::Value::array();
            types.items().reserve(info.types.size());
            for (const libmeta::DataTypeInfo& type : info.types) {
                types.push(libmeta_type_summary_json(type));
            }
            root.set("types", std::move(types));
            emit_json(root);
        } else {
            context.out << "lib-info: types=" << info.types.size() << "\n";
            for (const libmeta::DataTypeInfo& type : info.types) {
                print_type_line(context.out, type);
            }
        }
        return 0;
    }

    if (view == LibInfoView::kType) {
        const libmeta::DataTypeInfo* type =
            find_filtered_type(info, filter.type);
        if (type == nullptr) {
            return emit_filter_error(
                "找不到类型 \"" + filter.type +
                "\"（按 name/index 精确匹配；共 " +
                std::to_string(info.types.size()) + " 个类型）");
        }
        if (json_output) {
            common::json::Value root =
                libmeta_view_root(info, internal_view, view);
            root.set("filter", libmeta_filter_json(filter));
            common::json::Value types = common::json::Value::array();
            types.push(libmeta_type_json(*type, internal_view));
            root.set("types", std::move(types));
            emit_json(root);
        } else {
            lib_info_print_type_detail(context.out, *type);
        }
        return 0;
    }

    if (view == LibInfoView::kCommands) {
        const libmeta::CategoryInfo* category = nullptr;
        if (!filter.category.empty()) {
            category = find_filtered_category(info, filter.category);
            if (category == nullptr) {
                return emit_filter_error(
                    "找不到类别 \"" + filter.category +
                    "\"（按 name/raw/index 精确匹配；共 " +
                    std::to_string(info.categories.size()) + " 个类别）");
            }
        }
        std::vector<const libmeta::CommandInfo*> commands;
        commands.reserve(info.commands.size());
        for (const libmeta::CommandInfo& command : info.commands) {
            if (category != nullptr && command.category != category->index) {
                continue;
            }
            if (!filter.search.empty() &&
                !lib_text_contains_ci(command.name, filter.search) &&
                !lib_text_contains_ci(command.eg_name, filter.search)) {
                continue;
            }
            commands.push_back(&command);
        }
        if (json_output) {
            common::json::Value root =
                libmeta_view_root(info, internal_view, view);
            if (!libmeta_filter_empty(filter)) {
                root.set("filter", libmeta_filter_json(filter));
            }
            common::json::Value items = common::json::Value::array();
            items.items().reserve(commands.size());
            for (const libmeta::CommandInfo* command : commands) {
                items.push(libmeta_command_summary_json(*command));
            }
            root.set("commands", std::move(items));
            emit_json(root);
        } else {
            context.out << "lib-info: commands=" << commands.size();
            if (category != nullptr) {
                context.out << " category=" << category->name;
            }
            if (!filter.search.empty()) {
                context.out << " search=" << filter.search;
            }
            context.out << "\n";
            for (const libmeta::CommandInfo* command : commands) {
                print_command_line(context.out, *command);
            }
        }
        return 0;
    }

    if (view == LibInfoView::kCommand) {
        const libmeta::CommandInfo* command =
            find_filtered_command(info, filter.command);
        if (command == nullptr) {
            return emit_filter_error(
                "找不到命令 \"" + filter.command +
                "\"（按 name/eg_name/index 精确匹配；共 " +
                std::to_string(info.commands.size()) + " 条命令）");
        }
        if (json_output) {
            common::json::Value root =
                libmeta_view_root(info, internal_view, view);
            root.set("filter", libmeta_filter_json(filter));
            common::json::Value commands = common::json::Value::array();
            commands.push(libmeta_command_json(
                info, *command, info.has_static_symbol_naming(),
                internal_view));
            root.set("commands", std::move(commands));
            emit_json(root);
        } else {
            lib_info_print_command_detail(context.out, *command);
        }
        return 0;
    }

    if (view == LibInfoView::kConstants) {
        if (json_output) {
            common::json::Value root =
                libmeta_view_root(info, internal_view, view);
            common::json::Value constants = common::json::Value::array();
            constants.items().reserve(info.constants.size());
            for (const libmeta::ConstInfo& constant : info.constants) {
                constants.push(libmeta_constant_json(constant, false));
            }
            root.set("constants", std::move(constants));
            emit_json(root);
        } else {
            context.out << "lib-info: constants=" << info.constants.size()
                        << "\n";
            for (const libmeta::ConstInfo& constant : info.constants) {
                print_constant_line(context.out, constant);
            }
        }
        return 0;
    }

    if (view == LibInfoView::kConstant) {
        const libmeta::ConstInfo* constant =
            find_filtered_constant(info, filter.constant);
        if (constant == nullptr) {
            return emit_filter_error(
                "找不到常量 \"" + filter.constant +
                "\"（按 name/eg_name/index 精确匹配；共 " +
                std::to_string(info.constants.size()) + " 条常量）");
        }
        if (json_output) {
            common::json::Value root =
                libmeta_view_root(info, internal_view, view);
            root.set("filter", libmeta_filter_json(filter));
            common::json::Value constants = common::json::Value::array();
            constants.push(libmeta_constant_json(*constant, true));
            root.set("constants", std::move(constants));
            emit_json(root);
        } else {
            lib_info_print_constant_detail(context.out, *constant);
        }
        return 0;
    }

    // LibInfoView::kAll：显式 --all / 裸 --internal 的旧全量视图。
    if (json_output) {
        std::vector<const libmeta::CommandInfo*> commands;
        commands.reserve(info.commands.size());
        for (const libmeta::CommandInfo& command : info.commands) {
            commands.push_back(&command);
        }
        std::vector<const libmeta::DataTypeInfo*> types;
        types.reserve(info.types.size());
        for (const libmeta::DataTypeInfo& type : info.types) {
            types.push_back(&type);
        }
        common::json::Value root =
            internal_view
                ? libmeta_internal_json(info, commands, types, filter)
                : libmeta_public_json(info, commands, types, filter);
        root.set("view", common::json::Value::string("all"));
        emit_json(root);
    } else {
        lib_info_print_summary(context.out, info, internal_view);
        context.out << "lib-info: types=" << info.types.size() << "\n";
        for (const libmeta::DataTypeInfo& type : info.types) {
            print_type_line(context.out, type);
        }
        context.out << "lib-info: commands=" << info.commands.size() << "\n";
        for (const libmeta::CommandInfo& command : info.commands) {
            print_command_line(context.out, command);
        }
        context.out << "lib-info: constants=" << info.constants.size()
                    << "\n";
        for (const libmeta::ConstInfo& constant : info.constants) {
            print_constant_line(context.out, constant);
        }
    }
    return 0;
}


// ---------- ec-info：.ec/.e 模块信息（C38-1） ----------

common::json::Value ec_info_error_json(
    std::string code, std::string message, std::string_view view_label = {},
    const common::json::Value* candidates = nullptr) {
    using common::json::Value;
    Value root = Value::object();
    root.set("schema", Value::string("ecxx-ec-info/1"));
    root.set("ok", Value::boolean(false));
    root.set("command", Value::string("ec-info"));
    if (!view_label.empty()) {
        root.set("view", Value::string(std::string(view_label)));
    }
    Value diagnostics = Value::array();
    Value item = Value::object();
    item.set("code", Value::string(std::move(code)));
    item.set("message", Value::string(std::move(message)));
    if (candidates != nullptr) {
        item.set("candidates", *candidates);
    }
    diagnostics.push(std::move(item));
    root.set("diagnostics", std::move(diagnostics));
    return root;
}


common::json::Value public_param_json(const model::PublicParam& param) {
    using common::json::Value;
    Value item = Value::object();
    item.set("name", Value::string(param.name));
    item.set("type", json_uint(param.type_code));
    item.set("type_hex", Value::string(hex_u32(param.type_code)));
    return item;
}


common::json::Value public_params_json(
    std::span<const model::PublicParam> params) {
    using common::json::Value;
    Value array = Value::array();
    array.items().reserve(params.size());
    for (const model::PublicParam& param : params) {
        array.push(public_param_json(param));
    }
    return array;
}


common::json::Value public_method_json(const model::PublicMethod& method) {
    using common::json::Value;
    Value item = Value::object();
    item.set("tag", json_uint(method.tag));
    item.set("name", Value::string(method.name));
    item.set("owner", json_uint(method.owner));
    item.set("owner_name", Value::string(method.owner_name));
    item.set("attr", json_uint(method.attr));
    item.set("return_type", json_uint(method.return_type));
    item.set("return_type_hex", Value::string(hex_u32(method.return_type)));
    item.set("params", public_params_json(method.params));
    item.set("inherited", Value::boolean(method.inherited));
    if (method.inherited) {
        item.set("inherited_from", json_uint(method.inherited_from));
    }
    return item;
}


// 模块公开面 JSON（batch37 §1.7）：只给可调用声明，不含支持库/依赖/窗口计数。
common::json::Value public_surface_to_json(const model::PublicSurface& surface) {
    using common::json::Value;
    Value root = Value::object();

    Value classes = Value::array();
    classes.items().reserve(surface.classes.size());
    for (const model::PublicClass& cls : surface.classes) {
        Value item = Value::object();
        item.set("tag", json_uint(cls.tag));
        item.set("name", Value::string(cls.name));
        item.set("attr", json_uint(cls.attr));
        item.set("base", json_uint(cls.base));
        item.set("base_hex", Value::string(hex_u32(cls.base)));
        Value methods = Value::array();
        methods.items().reserve(cls.methods.size());
        for (const model::PublicMethod& method : cls.methods) {
            methods.push(public_method_json(method));
        }
        item.set("methods", std::move(methods));
        classes.push(std::move(item));
    }
    root.set("classes", std::move(classes));

    Value methods = Value::array();
    methods.items().reserve(surface.methods.size());
    for (const model::PublicMethod& method : surface.methods) {
        methods.push(public_method_json(method));
    }
    root.set("methods", std::move(methods));

    Value constants = Value::array();
    constants.items().reserve(surface.constants.size());
    for (const model::PublicConstant& constant : surface.constants) {
        Value item = Value::object();
        item.set("tag", json_uint(constant.tag));
        item.set("name", Value::string(constant.name));
        item.set("flags", json_uint(constant.flags));
        item.set("kind",
                 Value::string(std::string(constant_kind_name(constant.kind))));
        item.set("value", Value::string(constant.value_summary));
        constants.push(std::move(item));
    }
    root.set("constants", std::move(constants));

    Value resources = Value::array();
    resources.items().reserve(surface.resources.size());
    for (const model::PublicResource& resource : surface.resources) {
        Value item = Value::object();
        item.set("tag", json_uint(resource.tag));
        item.set("name", Value::string(resource.name));
        item.set("flags", json_uint(resource.flags));
        item.set("bytes", json_size(resource.bytes));
        resources.push(std::move(item));
    }
    root.set("resources", std::move(resources));

    Value globals = Value::array();
    globals.items().reserve(surface.globals.size());
    for (const model::PublicGlobal& global : surface.globals) {
        Value item = Value::object();
        item.set("tag", json_uint(global.tag));
        item.set("name", Value::string(global.name));
        item.set("type", json_uint(global.type_code));
        item.set("type_hex", Value::string(hex_u32(global.type_code)));
        item.set("flags", json_uint(global.flags));
        globals.push(std::move(item));
    }
    root.set("globals", std::move(globals));

    Value dlls = Value::array();
    dlls.items().reserve(surface.dlls.size());
    for (const model::PublicDll& dll : surface.dlls) {
        Value item = Value::object();
        item.set("tag", json_uint(dll.tag));
        item.set("name", Value::string(dll.name));
        item.set("dll", Value::string(dll.dll_name));
        item.set("function", Value::string(dll.function_name));
        item.set("flag", json_uint(dll.flag));
        item.set("return_type", json_uint(dll.return_type));
        item.set("return_type_hex", Value::string(hex_u32(dll.return_type)));
        item.set("params", public_params_json(dll.params));
        dlls.push(std::move(item));
    }
    root.set("dlls", std::move(dlls));

    Value types = Value::array();
    types.items().reserve(surface.types.size());
    for (const model::PublicType& type : surface.types) {
        Value item = Value::object();
        item.set("tag", json_uint(type.tag));
        item.set("name", Value::string(type.name));
        item.set("flag", json_uint(type.flag));
        item.set("members", public_params_json(type.members));
        types.push(std::move(item));
    }
    root.set("types", std::move(types));

    Value windows = Value::object();
    windows.set("exposed", Value::boolean(surface.windows_exposed));
    windows.set("reason", Value::string(surface.windows_reason));
    root.set("windows", std::move(windows));
    return root;
}


void write_public_surface_text(std::ostream& out,
                               const model::PublicSurface& surface) {
    for (std::size_t i = 0; i < surface.classes.size(); ++i) {
        const model::PublicClass& cls = surface.classes[i];
        out << "class\t" << i << '\t' << hex_u32(cls.tag) << '\t'
            << tsv_field(cls.name) << '\t' << hex_u32(cls.attr) << '\t'
            << hex_u32(cls.base) << '\t' << cls.methods.size() << '\n';
        for (const model::PublicMethod& method : cls.methods) {
            out << "class_method\t" << hex_u32(cls.tag) << '\t'
                << hex_u32(method.tag) << '\t' << hex_u32(method.attr) << '\t'
                << hex_u32(method.return_type) << '\t'
                << tsv_field(method.name) << '\t' << method.params.size()
                << '\t' << hex_u32(method.inherited_from) << '\n';
        }
    }
    for (std::size_t i = 0; i < surface.methods.size(); ++i) {
        const model::PublicMethod& method = surface.methods[i];
        out << "method\t" << i << '\t' << hex_u32(method.tag) << '\t'
            << hex_u32(method.owner) << '\t' << hex_u32(method.attr) << '\t'
            << hex_u32(method.return_type) << '\t'
            << tsv_field(method.name) << '\t' << method.params.size() << '\n';
    }
    for (std::size_t i = 0; i < surface.constants.size(); ++i) {
        const model::PublicConstant& constant = surface.constants[i];
        out << "constant\t" << i << '\t' << hex_u32(constant.tag) << '\t'
            << tsv_field(constant.name) << '\t' << hex_u32(constant.flags)
            << '\t' << constant_kind_name(constant.kind) << '\t'
            << tsv_field(constant.value_summary) << '\n';
    }
    for (std::size_t i = 0; i < surface.resources.size(); ++i) {
        const model::PublicResource& resource = surface.resources[i];
        out << "resource\t" << i << '\t' << hex_u32(resource.tag) << '\t'
            << tsv_field(resource.name) << '\t' << hex_u32(resource.flags)
            << '\t' << resource.bytes << '\n';
    }
    for (std::size_t i = 0; i < surface.globals.size(); ++i) {
        const model::PublicGlobal& global = surface.globals[i];
        out << "global\t" << i << '\t' << hex_u32(global.tag) << '\t'
            << tsv_field(global.name) << '\t'
            << hex_u32(global.type_code) << '\t' << hex_u32(global.flags)
            << '\n';
    }
    for (std::size_t i = 0; i < surface.dlls.size(); ++i) {
        const model::PublicDll& dll = surface.dlls[i];
        out << "dll\t" << i << '\t' << hex_u32(dll.tag) << '\t'
            << tsv_field(dll.name) << '\t' << hex_u32(dll.flag) << '\t'
            << hex_u32(dll.return_type) << '\t' << dll.params.size() << '\t'
            << tsv_field(dll.dll_name) << '\t'
            << tsv_field(dll.function_name) << '\n';
    }
    for (std::size_t i = 0; i < surface.types.size(); ++i) {
        const model::PublicType& type = surface.types[i];
        out << "type\t" << i << '\t' << hex_u32(type.tag) << '\t'
            << tsv_field(type.name) << '\t' << hex_u32(type.flag) << '\t'
            << type.members.size() << '\n';
    }
}


// ---------- B104：ec-info 分级视图（默认概要 → 目录 → 详情；--all 全量） ----------

enum class EcInfoView {
    kSummary,
    kClasses,
    kClass,
    kAssemblies,
    kAssembly,
    kMethods,
    kMethod,
    kTypes,
    kType,
    kConstants,
    kConstant,
    kDlls,
    kDll,
    kGlobals,
    kGlobal,
    kWindows,
    kWindow,
    kAll,
};


const char* ec_info_view_name(EcInfoView view) {
    switch (view) {
        case EcInfoView::kSummary: return "summary";
        case EcInfoView::kClasses: return "classes";
        case EcInfoView::kClass: return "class";
        case EcInfoView::kAssemblies: return "assemblies";
        case EcInfoView::kAssembly: return "assembly";
        case EcInfoView::kMethods: return "methods";
        case EcInfoView::kMethod: return "method";
        case EcInfoView::kTypes: return "types";
        case EcInfoView::kType: return "type";
        case EcInfoView::kConstants: return "constants";
        case EcInfoView::kConstant: return "constant";
        case EcInfoView::kDlls: return "dlls";
        case EcInfoView::kDll: return "dll";
        case EcInfoView::kGlobals: return "globals";
        case EcInfoView::kGlobal: return "global";
        case EcInfoView::kWindows: return "windows";
        case EcInfoView::kWindow: return "window";
        case EcInfoView::kAll: return "all";
    }
    return "summary";
}


bool ec_info_is_directory(EcInfoView view) {
    switch (view) {
        case EcInfoView::kClasses:
        case EcInfoView::kAssemblies:
        case EcInfoView::kMethods:
        case EcInfoView::kTypes:
        case EcInfoView::kConstants:
        case EcInfoView::kDlls:
        case EcInfoView::kGlobals:
        case EcInfoView::kWindows:
            return true;
        default:
            return false;
    }
}


struct EcInfoFilter {
    std::string owner;
    std::string search;
    std::string cls;
    std::string assembly;
    std::string method;
    std::string type;
    std::string constant;
    std::string dll;
    std::string global;
    std::string window;
};


bool ec_info_filter_empty(const EcInfoFilter& filter) {
    return filter.owner.empty() && filter.search.empty() && filter.cls.empty() &&
           filter.assembly.empty() && filter.method.empty() &&
           filter.type.empty() && filter.constant.empty() &&
           filter.dll.empty() && filter.global.empty() &&
           filter.window.empty();
}


constexpr std::size_t kEcInfoNoLimit = static_cast<std::size_t>(-1);
constexpr std::size_t kEcInfoDefaultLimit = 20;
constexpr std::size_t kEcInfoSummaryListCap = 100;
constexpr std::size_t kEcInfoDiagnosticCap = 20;


struct EcInfoInputs {
    std::string path;
    container::Container parsed;
    model::ProgramSegment program;
    model::ModuleInfo module_info;
    bool resource_present = false;
    std::optional<model::ResourceSegment> resource;
    bool windows_valid = true;
    bool window_counts_known = false;
    std::size_t window_count = 0;
    std::size_t control_count = 0;
    std::size_t menu_count = 0;
    std::optional<model::WindowSet> window_set;
    model::PublicSurface surface;
    bool public_view = false;
    bool internal_view = false;
    bool verbose = false;
    bool has_program_type = false;
    std::uint32_t program_type = 0;
    std::vector<std::pair<std::string, std::string>> diagnostics;
    std::vector<std::pair<std::uint32_t, std::size_t>> action_distribution;
    std::unordered_map<std::uint32_t, std::string> assembly_names;
};


std::string_view ec_info_visibility_name(const EcInfoInputs& in) {
    if (in.public_view) return "public";
    return in.internal_view ? "internal" : "project";
}


std::string_view ec_info_owner_name(const EcInfoInputs& in,
                                    std::uint32_t owner) {
    const auto found = in.assembly_names.find(owner);
    return found == in.assembly_names.end() ? std::string_view()
                                            : std::string_view(found->second);
}


bool ec_info_load(const std::string& path, bool internal_view, bool verbose,
                  EcInfoInputs& in, std::string& error) {
    in.path = path;
    in.internal_view = internal_view;
    in.verbose = verbose;

    const common::Status container_status = in.parsed.parse_file(path);
    if (!container_status.ok()) {
        error = container_status.to_string();
        return false;
    }

    for (std::size_t i = 0; i < in.parsed.segment_count(); ++i) {
        const container::SegmentHeader& segment = in.parsed.segments()[i];
        if (segment.header_check_ok && segment.data_check_ok) continue;
        std::string message = path;
        message += " 段 ";
        message += segment.name.empty() ? std::string("(未命名)")
                                        : segment.name;
        message += " #";
        message += std::to_string(i);
        message += " 类型 ";
        message += hex_u32(segment.type_tag);
        message += " 头偏移 ";
        message += std::to_string(segment.header_offset);
        message += segment.header_check_ok ? " 头校验通过" : " 头校验失败";
        message += segment.data_check_ok ? " 数据校验通过" : " 数据校验失败";
        in.diagnostics.emplace_back("SEGMENT_CHECK", std::move(message));
    }

    std::size_t program_index = in.parsed.segment_count();
    for (std::size_t i = 0; i < in.parsed.segment_count(); ++i) {
        if (in.parsed.segments()[i].type_tag == model::kProgramSegmentTypeTag) {
            program_index = i;
            break;
        }
    }
    if (program_index == in.parsed.segment_count()) {
        error = path + ": 找不到程序段 0x300";
        return false;
    }
    auto program_result =
        model::ProgramSegment::parse(in.parsed.data(program_index));
    if (!program_result.ok()) {
        error = path + ": 程序段 0x300 解析失败: " +
                program_result.status().to_string();
        return false;
    }
    in.program = std::move(program_result.value());
    in.module_info = model::parse_module_info(in.parsed);
    for (const model::SegmentIssue& issue : in.module_info.issues) {
        std::string message = path;
        message += " 段 ";
        message += issue.segment;
        message += " 偏移 ";
        message += std::to_string(issue.offset);
        message += ": ";
        message += issue.message;
        in.diagnostics.emplace_back("MODULE_SEGMENT", std::move(message));
    }

    std::size_t resource_index = in.parsed.segment_count();
    for (std::size_t i = 0; i < in.parsed.segment_count(); ++i) {
        if (in.parsed.segments()[i].type_tag ==
            model::kResourceSegmentTypeTag) {
            resource_index = i;
            break;
        }
    }
    in.resource_present = resource_index != in.parsed.segment_count();
    in.window_counts_known = !in.resource_present;
    if (in.resource_present) {
        auto resource_result =
            model::ResourceSegment::parse(in.parsed.data(resource_index));
        if (!resource_result.ok()) {
            in.diagnostics.emplace_back(
                "RESOURCE_PARSE",
                path + " 段 0x400 资源段解析失败: " +
                    resource_result.status().to_string());
            in.windows_valid = false;
        } else {
            in.resource = std::move(resource_result.value());
            auto window_set = model::WindowSet::from_resource(
                *in.resource, in.parsed.data(resource_index));
            if (!window_set.ok()) {
                in.diagnostics.emplace_back(
                    "WINDOW_PARSE",
                    path + " 段 0x400 窗口解析失败: " +
                        window_set.status().to_string());
                in.windows_valid = false;
            } else {
                in.window_counts_known = true;
                in.window_set = std::move(window_set.value());
                in.window_count = in.window_set->windows.size();
                in.control_count = in.window_set->control_count();
                in.menu_count = in.window_set->menu_count();
            }
        }
    }

    const auto& file_data = in.parsed.file_data();
    in.program_type = file_program_type(file_data, &in.has_program_type);
    const bool module_input = path_is_module_input(path, file_data);
    in.public_view = module_input && !internal_view;

    for (const model::PublicAction& action : in.module_info.public_actions) {
        bool found = false;
        for (auto& entry : in.action_distribution) {
            if (entry.first == action.action) {
                ++entry.second;
                found = true;
                break;
            }
        }
        if (!found) in.action_distribution.emplace_back(action.action, 1);
    }

    if (in.public_view) {
        const model::ModulePublicOptions options;
        in.surface = model::collect_public_surface(
            in.program, &in.module_info,
            in.resource ? &*in.resource : nullptr, options);
    }

    in.assembly_names.reserve(in.program.assemblies.size());
    for (const model::Assembly& assembly : in.program.assemblies) {
        in.assembly_names.emplace(assembly.tag, assembly.name);
    }
    return true;
}


// ---------- JSON 基础构件 ----------

common::json::Value ec_info_file_json(const EcInfoInputs& in) {
    using common::json::Value;
    Value file = Value::object();
    file.set("path", Value::string(in.path));
    file.set("bytes", json_size(in.parsed.file_data().size()));
    file.set("head0", json_uint(in.program.head0));
    file.set("program_type", in.has_program_type ? json_uint(in.program_type)
                                                 : Value::null());
    return file;
}


common::json::Value ec_info_diagnostics_json(
    const std::vector<std::pair<std::string, std::string>>& diagnostics,
    std::size_t cap, std::size_t* total, bool* truncated) {
    using common::json::Value;
    const std::size_t count =
        cap == 0 || cap >= diagnostics.size() ? diagnostics.size() : cap;
    Value array = Value::array();
    array.items().reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        Value item = Value::object();
        item.set("code", Value::string(diagnostics[i].first));
        item.set("message", Value::string(diagnostics[i].second));
        array.push(std::move(item));
    }
    if (total != nullptr) *total = diagnostics.size();
    if (truncated != nullptr) *truncated = count < diagnostics.size();
    return array;
}


void ec_info_add_diagnostics(common::json::Value& root,
                             const EcInfoInputs& in, std::size_t cap) {
    std::size_t total = 0;
    bool truncated = false;
    root.set("diagnostics",
             ec_info_diagnostics_json(in.diagnostics, cap, &total, &truncated));
    if (truncated) {
        root.set("diagnostic_count", json_size(total));
    }
}


common::json::Value ec_info_counts_json(const EcInfoInputs& in) {
    using common::json::Value;
    Value counts = Value::object();
    if (in.public_view) {
        std::size_t class_methods = 0;
        for (const model::PublicClass& cls : in.surface.classes) {
            class_methods += cls.methods.size();
        }
        counts.set("classes", json_size(in.surface.classes.size()));
        counts.set("methods", json_size(in.surface.methods.size()));
        counts.set("class_methods", json_size(class_methods));
        counts.set("callables",
                   json_size(in.surface.methods.size() + class_methods));
        counts.set("constants", json_size(in.surface.constants.size()));
        counts.set("resources", json_size(in.surface.resources.size()));
        counts.set("globals", json_size(in.surface.globals.size()));
        counts.set("dlls", json_size(in.surface.dlls.size()));
        counts.set("types", json_size(in.surface.types.size()));
        return counts;
    }

    counts.set("libraries", json_size(in.program.support_libs.size()));
    counts.set("assemblies", json_size(in.program.assemblies.size()));
    counts.set("methods", json_size(in.program.methods.size()));
    counts.set("types", json_size(in.program.types.size()));
    counts.set("dlls", json_size(in.program.dlls.size()));
    counts.set("globals", json_size(in.program.globals.size()));
    counts.set("constants",
               json_size(in.resource ? in.resource->constants.size() : 0));
    counts.set("modules", json_size(in.module_info.modules.modules.size()));
    counts.set("modules2", json_size(in.module_info.modules2.modules.size()));
    counts.set("public_actions",
               json_size(in.module_info.public_actions.size()));
    if (in.windows_valid) {
        counts.set("windows", json_size(in.window_count));
        counts.set("controls", json_size(in.control_count));
        counts.set("menus", json_size(in.menu_count));
    }
    return counts;
}


common::json::Value ec_info_windows_state_json(const EcInfoInputs& in) {
    using common::json::Value;
    if (in.public_view) {
        Value windows = Value::object();
        windows.set("exposed", Value::boolean(false));
        windows.set("reason", Value::string("EC module windows are private"));
        return windows;
    }
    if (!in.windows_valid) return Value::null();
    Value windows = Value::object();
    windows.set("exposed", Value::boolean(true));
    windows.set("present",
                Value::boolean(in.window_counts_known && in.resource_present));
    windows.set("windows", json_size(in.window_count));
    windows.set("controls", json_size(in.control_count));
    windows.set("menus", json_size(in.menu_count));
    return windows;
}


common::json::Value ec_info_view_root(const EcInfoInputs& in,
                                      EcInfoView view) {
    using common::json::Value;
    Value root = Value::object();
    root.set("schema", Value::string("ecxx-ec-info/1"));
    root.set("ok", Value::boolean(true));
    root.set("command", Value::string("ec-info"));
    root.set("visibility",
             Value::string(std::string(ec_info_visibility_name(in))));
    root.set("view", Value::string(ec_info_view_name(view)));
    root.set("file", ec_info_file_json(in));
    root.set("counts", ec_info_counts_json(in));
    return root;
}


common::json::Value ec_info_summary_json(const EcInfoInputs& in) {
    using common::json::Value;
    Value root = Value::object();
    root.set("schema", Value::string("ecxx-ec-info/1"));
    root.set("ok", Value::boolean(true));
    root.set("command", Value::string("ec-info"));
    root.set("visibility",
             Value::string(std::string(ec_info_visibility_name(in))));
    root.set("view", Value::string("summary"));
    root.set("file", ec_info_file_json(in));
    root.set("counts", ec_info_counts_json(in));

    if (in.public_view) {
        const std::size_t total = in.surface.classes.size();
        const std::size_t count = std::min(total, kEcInfoSummaryListCap);
        Value classes = Value::array();
        classes.items().reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            const model::PublicClass& cls = in.surface.classes[i];
            Value item = Value::object();
            item.set("tag", json_uint(cls.tag));
            item.set("name", Value::string(cls.name));
            item.set("methods", json_size(cls.methods.size()));
            classes.push(std::move(item));
        }
        root.set("classes", std::move(classes));
        if (total > count) {
            root.set("hint",
                     Value::string("还有 " + std::to_string(total - count) +
                                   " 个类；用 --classes 查看"));
        }
        root.set("windows", ec_info_windows_state_json(in));
    } else {
        Value libraries = Value::array();
        libraries.items().reserve(in.program.support_libs.size());
        for (const model::SupportLib& library : in.program.support_libs) {
            Value item = Value::object();
            item.set("short_name", Value::string(library.short_name));
            item.set("guid", Value::string(library.guid));
            item.set("major", Value::string(library.major));
            item.set("minor", Value::string(library.minor));
            item.set("display_name", Value::string(library.display_name));
            libraries.push(std::move(item));
        }
        root.set("libraries", std::move(libraries));

        std::size_t named_total = 0;
        for (const model::Assembly& assembly : in.program.assemblies) {
            if (!assembly.name.empty()) ++named_total;
        }
        const std::size_t count =
            std::min(named_total, kEcInfoSummaryListCap);
        Value assemblies = Value::array();
        assemblies.items().reserve(count);
        for (const model::Assembly& assembly : in.program.assemblies) {
            if (assemblies.items().size() >= count) break;
            if (assembly.name.empty()) continue;
            Value item = Value::object();
            item.set("tag", json_uint(assembly.tag));
            item.set("name", Value::string(assembly.name));
            item.set("method_count", json_size(assembly.method_tags.size()));
            assemblies.push(std::move(item));
        }
        root.set("assemblies", std::move(assemblies));
        if (named_total > count) {
            root.set("hint",
                     Value::string("还有 " + std::to_string(named_total - count) +
                                   " 个命名程序集；用 --assemblies 查看"));
        }
        root.set("windows", ec_info_windows_state_json(in));
    }

    ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
    return root;
}


// ---------- 旧全量输出（--all / --legacy-full / --verbose / --internal） ----------

common::json::Value ec_info_all_json(const EcInfoInputs& in, bool add_view) {
    using common::json::Value;
    if (in.public_view) {
        Value root = Value::object();
        root.set("schema", Value::string("ecxx-ec-info/1"));
        root.set("ok", Value::boolean(true));
        root.set("command", Value::string("ec-info"));
        root.set("file", ec_info_file_json(in));
        root.set("visibility", Value::string("public"));
        if (add_view) root.set("view", Value::string("all"));

        const Value surface_json = public_surface_to_json(in.surface);
        for (const auto& entry : surface_json.members()) {
            root.set(entry.first, entry.second);
        }

        std::size_t total = 0;
        root.set("diagnostics",
                 ec_info_diagnostics_json(in.diagnostics, 0, &total, nullptr));
        return root;
    }

    Value root = Value::object();
    root.set("schema", Value::string("ecxx-ec-info/1"));
    root.set("ok", Value::boolean(true));
    root.set("command", Value::string("ec-info"));
    root.set("file", ec_info_file_json(in));
    root.set("visibility",
             Value::string(in.internal_view ? "internal" : "project"));
    if (add_view) root.set("view", Value::string("all"));

    Value libraries = Value::array();
    libraries.items().reserve(in.program.support_libs.size());
    for (const model::SupportLib& library : in.program.support_libs) {
        Value item = Value::object();
        item.set("short_name", Value::string(library.short_name));
        item.set("guid", Value::string(library.guid));
        item.set("major", Value::string(library.major));
        item.set("minor", Value::string(library.minor));
        item.set("command_limit", json_uint(library.command_count_limit));
        item.set("object_limit", json_uint(library.object_ref_limit));
        item.set("constant_limit", json_uint(library.constant_ref_limit));
        item.set("display_name", Value::string(library.display_name));
        libraries.push(std::move(item));
    }
    root.set("libraries", std::move(libraries));

    Value assemblies = Value::array();
    assemblies.items().reserve(in.program.assemblies.size());
    for (const model::Assembly& assembly : in.program.assemblies) {
        Value item = Value::object();
        item.set("tag", json_uint(assembly.tag));
        item.set("name", Value::string(assembly.name));
        item.set("attr", json_uint(assembly.attr));
        item.set("base", json_uint(assembly.base));
        item.set("member_count", json_size(assembly.members.vars.size()));
        Value method_tags = Value::array();
        method_tags.items().reserve(assembly.method_tags.size());
        for (const std::uint32_t tag : assembly.method_tags) {
            method_tags.push(json_uint(tag));
        }
        item.set("method_tags", std::move(method_tags));
        assemblies.push(std::move(item));
    }
    root.set("assemblies", std::move(assemblies));

    Value methods = Value::array();
    methods.items().reserve(in.program.methods.size());
    for (const model::Method& method : in.program.methods) {
        Value item = Value::object();
        item.set("tag", json_uint(method.tag));
        item.set("owner", json_uint(method.owner));
        item.set("attr", json_uint(method.attr));
        item.set("return_type", json_uint(method.return_type));
        item.set("name", Value::string(method.name));
        item.set("param_count", json_size(method.params.vars.size()));
        item.set("local_count", json_size(method.locals.vars.size()));
        if (in.verbose) {
            Value lengths = Value::array();
            lengths.items().reserve(6);
            for (std::size_t section = 0; section < 6; ++section) {
                lengths.push(json_size(method.sections.length(section)));
            }
            item.set("section_lengths", std::move(lengths));
        }
        methods.push(std::move(item));
    }
    root.set("methods", std::move(methods));

    Value types = Value::array();
    types.items().reserve(in.program.types.size());
    for (const model::TypeDecl& type : in.program.types) {
        Value item = Value::object();
        item.set("tag", json_uint(type.tag));
        item.set("name", Value::string(type.name));
        item.set("flag", json_uint(type.flag));
        item.set("member_count", json_size(type.members.vars.size()));
        types.push(std::move(item));
    }
    root.set("types", std::move(types));

    Value dlls = Value::array();
    dlls.items().reserve(in.program.dlls.size());
    for (const model::DllCommand& dll : in.program.dlls) {
        Value item = Value::object();
        item.set("tag", json_uint(dll.tag));
        item.set("name", Value::string(dll.name));
        item.set("flag", json_uint(dll.flag));
        item.set("return_type", json_uint(dll.return_type));
        item.set("param_count", json_size(dll.params.vars.size()));
        dlls.push(std::move(item));
    }
    root.set("dlls", std::move(dlls));

    Value globals = Value::array();
    globals.items().reserve(in.program.globals.size());
    for (const model::GlobalVar& global : in.program.globals) {
        Value item = Value::object();
        item.set("tag", json_uint(global.tag));
        item.set("name", Value::string(global.name));
        item.set("type_code", json_uint(global.type_code));
        item.set("flags", json_uint(global.flags));
        globals.push(std::move(item));
    }
    root.set("globals", std::move(globals));

    Value constants = Value::array();
    if (in.resource.has_value()) {
        constants.items().reserve(in.resource->constants.size());
        for (const model::Constant& constant : in.resource->constants) {
            Value item = Value::object();
            item.set("tag", json_uint(constant.tag));
            item.set("name", Value::string(constant.name));
            item.set("flags", json_uint(constant.flags));
            item.set("kind",
                     Value::string(std::string(
                         constant_kind_name(constant.kind))));
            constants.push(std::move(item));
        }
    }
    root.set("constants", std::move(constants));

    Value modules = Value::object();
    modules.set("present", Value::boolean(in.module_info.modules.present));
    modules.set("declared_count",
                json_uint(in.module_info.modules.declared_count));
    Value records = Value::array();
    records.items().reserve(in.module_info.modules.modules.size());
    for (const model::ModuleRecord& record : in.module_info.modules.modules) {
        Value item = Value::object();
        item.set("name", Value::string(record.name));
        item.set("path", Value::string(record.path));
        item.set("file_size", json_uint(record.file_size));
        item.set("file_time", json_size(
                                 static_cast<std::size_t>(record.file_time)));
        item.set("flags", json_uint(record.flags));
        Value spaces = Value::array();
        spaces.items().reserve(record.spaces.size());
        for (const model::ModuleSpace& space : record.spaces) {
            Value space_item = Value::object();
            space_item.set("tag", json_uint(space.tag));
            space_item.set("count", json_uint(space.count));
            spaces.push(std::move(space_item));
        }
        item.set("spaces", std::move(spaces));
        records.push(std::move(item));
    }
    modules.set("records", std::move(records));
    modules.set("modules2_present",
                Value::boolean(in.module_info.modules2.present));
    modules.set("modules2_count",
                json_size(in.module_info.modules2.modules.size()));
    root.set("modules", std::move(modules));

    Value public_actions = Value::object();
    public_actions.set("present",
                       Value::boolean(in.module_info.has_public_actions));
    public_actions.set("count", json_size(in.module_info.public_actions.size()));
    Value distribution = Value::array();
    distribution.items().reserve(in.action_distribution.size());
    for (const auto& entry : in.action_distribution) {
        Value item = Value::object();
        item.set("action", json_uint(entry.first));
        item.set("count", json_size(entry.second));
        distribution.push(std::move(item));
    }
    public_actions.set("by_action", std::move(distribution));
    root.set("public_actions", std::move(public_actions));

    if (!in.windows_valid) {
        root.set("windows", Value::null());
    } else {
        Value windows = Value::object();
        windows.set("present", Value::boolean(in.window_counts_known &&
                                              in.resource_present));
        windows.set("windows", json_size(in.window_count));
        windows.set("controls", json_size(in.control_count));
        windows.set("menus", json_size(in.menu_count));
        root.set("windows", std::move(windows));
    }

    std::size_t total = 0;
    root.set("diagnostics",
             ec_info_diagnostics_json(in.diagnostics, 0, &total, nullptr));
    return root;
}


void ec_info_all_text(std::ostream& out, const EcInfoInputs& in) {
    const auto& file_data = in.parsed.file_data();
    out << "ec-info: file=" << in.path << " bytes=" << file_data.size()
        << " head0=" << hex_u32(in.program.head0) << " program_type=";
    if (in.has_program_type) {
        out << in.program_type;
    } else {
        out << "null";
    }
    out << "\n";
    if (in.public_view) {
        out << "ec-info: visibility=public classes="
            << in.surface.classes.size()
            << " methods=" << in.surface.methods.size()
            << " constants=" << in.surface.constants.size()
            << " resources=" << in.surface.resources.size()
            << " globals=" << in.surface.globals.size()
            << " dlls=" << in.surface.dlls.size()
            << " types=" << in.surface.types.size()
            << " windows=private diagnostics=" << in.diagnostics.size()
            << "\n";
        write_public_surface_text(out, in.surface);
        return;
    }
    out << "ec-info: visibility="
        << (in.internal_view ? "internal" : "project")
        << " libraries=" << in.program.support_libs.size()
        << " assemblies=" << in.program.assemblies.size()
        << " methods=" << in.program.methods.size()
        << " types=" << in.program.types.size()
        << " dlls=" << in.program.dlls.size()
        << " globals=" << in.program.globals.size()
        << " constants="
        << (in.resource.has_value() ? in.resource->constants.size() : 0)
        << " modules=" << in.module_info.modules.modules.size()
        << " modules2=" << in.module_info.modules2.modules.size()
        << " public_actions=" << in.module_info.public_actions.size()
        << " windows=" << in.window_count
        << " controls=" << in.control_count
        << " menus=" << in.menu_count
        << " diagnostics=" << in.diagnostics.size() << "\n";

    for (std::size_t i = 0; i < in.program.support_libs.size(); ++i) {
        const model::SupportLib& library = in.program.support_libs[i];
        out << "lib\t" << i << '\t' << tsv_field(library.short_name)
            << '\t' << tsv_field(library.guid) << '\t'
            << tsv_field(library.major) << '\t' << tsv_field(library.minor)
            << '\t' << library.command_count_limit << '\t'
            << library.object_ref_limit << '\t'
            << library.constant_ref_limit << '\n';
    }
    for (std::size_t i = 0; i < in.program.assemblies.size(); ++i) {
        const model::Assembly& assembly = in.program.assemblies[i];
        out << "assembly\t" << i << '\t' << hex_u32(assembly.tag) << '\t'
            << tsv_field(assembly.name) << '\t' << hex_u32(assembly.attr)
            << '\t' << hex_u32(assembly.base) << '\t'
            << assembly.members.vars.size() << '\t'
            << assembly.method_tags.size() << '\n';
    }
    for (std::size_t i = 0; i < in.program.methods.size(); ++i) {
        const model::Method& method = in.program.methods[i];
        out << "method\t" << i << '\t' << hex_u32(method.tag) << '\t'
            << hex_u32(method.owner) << '\t' << hex_u32(method.attr) << '\t'
            << hex_u32(method.return_type) << '\t'
            << tsv_field(method.name) << '\t'
            << method.params.vars.size() << '\t'
            << method.locals.vars.size();
        if (in.verbose) {
            for (std::size_t section = 0; section < 6; ++section) {
                out << '\t' << method.sections.length(section);
            }
        }
        out << '\n';
    }
    for (std::size_t i = 0; i < in.program.types.size(); ++i) {
        const model::TypeDecl& type = in.program.types[i];
        out << "type\t" << i << '\t' << hex_u32(type.tag) << '\t'
            << tsv_field(type.name) << '\t' << hex_u32(type.flag) << '\t'
            << type.members.vars.size() << '\n';
    }
    for (std::size_t i = 0; i < in.program.dlls.size(); ++i) {
        const model::DllCommand& dll = in.program.dlls[i];
        out << "dll\t" << i << '\t' << hex_u32(dll.tag) << '\t'
            << tsv_field(dll.name) << '\t' << hex_u32(dll.flag) << '\t'
            << hex_u32(dll.return_type) << '\t' << dll.params.vars.size()
            << '\n';
    }
    for (std::size_t i = 0; i < in.program.globals.size(); ++i) {
        const model::GlobalVar& global = in.program.globals[i];
        out << "global\t" << i << '\t' << hex_u32(global.tag) << '\t'
            << tsv_field(global.name) << '\t'
            << hex_u32(global.type_code) << '\t'
            << hex_u32(global.flags) << '\n';
    }
    if (in.resource.has_value()) {
        for (std::size_t i = 0; i < in.resource->constants.size(); ++i) {
            const model::Constant& constant = in.resource->constants[i];
            out << "constant\t" << i << '\t' << hex_u32(constant.tag) << '\t'
                << tsv_field(constant.name) << '\t'
                << hex_u32(constant.flags) << '\t'
                << constant_kind_name(constant.kind) << '\n';
        }
    }
    for (std::size_t i = 0; i < in.module_info.modules.modules.size(); ++i) {
        const model::ModuleRecord& module = in.module_info.modules.modules[i];
        out << "module\t" << i << '\t' << tsv_field(module.name) << '\t'
            << tsv_field(module.path) << '\t' << module.file_size << '\t'
            << module.file_time;
        for (const model::ModuleSpace& space : module.spaces) {
            out << '\t' << hex_u32(space.tag) << ':' << space.count;
        }
        out << '\n';
    }
    for (const auto& entry : in.action_distribution) {
        out << "public_action\t" << hex_u32(entry.first) << '\t'
            << entry.second << '\n';
    }
}


// ---------- 分级视图的公共构件 ----------

struct EcInfoPageState {
    std::size_t total = 0;
    std::size_t offset = 0;
    std::size_t limit = kEcInfoDefaultLimit;
    std::size_t returned = 0;
    bool truncated = false;
    std::size_t next_offset = 0;
};


EcInfoPageState ec_info_page(std::size_t total, std::size_t offset,
                             std::size_t limit) {
    EcInfoPageState page;
    page.total = total;
    page.offset = offset > total ? total : offset;
    if (limit == kEcInfoNoLimit) {
        page.limit = total;
        page.returned = total - page.offset;
    } else {
        page.limit = limit;
        page.returned = std::min(limit, total - page.offset);
    }
    page.truncated = page.offset + page.returned < total;
    page.next_offset = page.offset + page.returned;
    return page;
}


common::json::Value ec_info_page_json(const EcInfoPageState& page) {
    using common::json::Value;
    Value item = Value::object();
    item.set("total", json_size(page.total));
    item.set("offset", json_size(page.offset));
    item.set("limit", json_size(page.limit));
    item.set("returned", json_size(page.returned));
    item.set("truncated", Value::boolean(page.truncated));
    item.set("next_offset", json_size(page.next_offset));
    return item;
}


std::string ec_info_page_hint(const EcInfoPageState& page) {
    const std::size_t remaining =
        page.total - (page.offset + page.returned);
    return "还有 " + std::to_string(remaining) +
           " 项；用 --limit 或 --search 收窄";
}


common::json::Value ec_info_filter_json(const EcInfoFilter& filter) {
    using common::json::Value;
    Value item = Value::object();
    if (!filter.owner.empty()) item.set("owner", Value::string(filter.owner));
    if (!filter.search.empty()) item.set("search", Value::string(filter.search));
    if (!filter.cls.empty()) item.set("class", Value::string(filter.cls));
    if (!filter.assembly.empty())
        item.set("assembly", Value::string(filter.assembly));
    if (!filter.method.empty())
        item.set("method", Value::string(filter.method));
    if (!filter.type.empty()) item.set("type", Value::string(filter.type));
    if (!filter.constant.empty())
        item.set("constant", Value::string(filter.constant));
    if (!filter.dll.empty()) item.set("dll", Value::string(filter.dll));
    if (!filter.global.empty())
        item.set("global", Value::string(filter.global));
    if (!filter.window.empty())
        item.set("window", Value::string(filter.window));
    return item;
}


void ec_info_add_filter(common::json::Value& root,
                        const EcInfoFilter& filter) {
    if (!ec_info_filter_empty(filter)) {
        root.set("filter", ec_info_filter_json(filter));
    }
}


common::json::Value ec_info_directory_root(const EcInfoInputs& in,
                                           EcInfoView view,
                                           const EcInfoFilter& filter,
                                           const EcInfoPageState& page) {
    common::json::Value root = ec_info_view_root(in, view);
    ec_info_add_filter(root, filter);
    root.set("page", ec_info_page_json(page));
    if (page.truncated) {
        root.set("hint", common::json::Value::string(ec_info_page_hint(page)));
    }
    return root;
}


common::json::Value ec_info_detail_root(const EcInfoInputs& in,
                                        EcInfoView view,
                                        const EcInfoFilter& filter) {
    common::json::Value root = ec_info_view_root(in, view);
    ec_info_add_filter(root, filter);
    return root;
}


void ec_info_print_page_header(std::ostream& out, EcInfoView view,
                               const EcInfoPageState& page, bool limit_all) {
    out << "ec-info: view=" << ec_info_view_name(view)
        << " total=" << page.total << " offset=" << page.offset
        << " limit="
        << (limit_all ? std::string("all") : std::to_string(page.limit))
        << " returned=" << page.returned
        << " truncated=" << (page.truncated ? "true" : "false") << "\n";
}


void ec_info_print_page_hint(std::ostream& out, const EcInfoPageState& page) {
    if (!page.truncated) return;
    out << "ec-info: hint=" << ec_info_page_hint(page) << "\n";
}


int ec_info_fail(bool json, std::ostream& out, std::ostream& err, int rc,
                 std::string code, std::string message,
                 std::string_view view_label = {},
                 const common::json::Value* candidates = nullptr) {
    if (json) {
        out << common::json::serialize(
                   ec_info_error_json(std::move(code), std::move(message),
                                      view_label, candidates),
                   2)
            << "\n";
    } else {
        err << kProgramName << ": ec-info: " << message << "\n";
    }
    return rc;
}


// 过滤条件命中多个候选：统一输出 AMBIGUOUS_MATCH（前 20 个候选）。
template <typename Item>
int ec_info_fail_ambiguous(bool json, std::ostream& out, std::ostream& err,
                           std::string message, std::string_view view,
                           const std::vector<std::size_t>& matches,
                           const std::vector<const Item*>& items) {
    common::json::Value candidates = common::json::Value::array();
    for (std::size_t i = 0; i < matches.size() && i < 20; ++i) {
        common::json::Value item = common::json::Value::object();
        item.set("tag", json_uint(items[matches[i]]->tag));
        item.set("name",
                 common::json::Value::string(items[matches[i]]->name));
        candidates.push(std::move(item));
    }
    return ec_info_fail(json, out, err, 3, "AMBIGUOUS_MATCH",
                        std::move(message), view, &candidates);
}


// 查询匹配：0x.. 按 TAG；纯十进制先按 TAG 精确、未命中再按 0 基 index；
// 其余按名字精确相等。
enum class EcQueryKind { kTag, kDecimal, kName };

struct EcQuery {
    EcQueryKind kind = EcQueryKind::kName;
    std::uint32_t value = 0;
    std::string text;
};


EcQuery ec_parse_query(std::string_view text) {
    EcQuery query;
    query.text = std::string(text);
    if (text.size() > 2 && text[0] == '0' &&
        (text[1] == 'x' || text[1] == 'X')) {
        std::uint64_t value = 0;
        bool ok = true;
        for (std::size_t i = 2; i < text.size(); ++i) {
            const char ch = text[i];
            int digit = -1;
            if (ch >= '0' && ch <= '9') {
                digit = ch - '0';
            } else if (ch >= 'a' && ch <= 'f') {
                digit = ch - 'a' + 10;
            } else if (ch >= 'A' && ch <= 'F') {
                digit = ch - 'A' + 10;
            } else {
                ok = false;
                break;
            }
            value = value * 16 + static_cast<unsigned>(digit);
            if (value > 0xFFFFFFFFull) {
                ok = false;
                break;
            }
        }
        if (ok) {
            query.kind = EcQueryKind::kTag;
            query.value = static_cast<std::uint32_t>(value);
            return query;
        }
    }

    bool digits = !text.empty();
    std::uint64_t value = 0;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') {
            digits = false;
            break;
        }
        value = value * 10 + static_cast<unsigned>(ch - '0');
        if (value > 0xFFFFFFFFull) {
            digits = false;
            break;
        }
    }
    if (digits) {
        query.kind = EcQueryKind::kDecimal;
        query.value = static_cast<std::uint32_t>(value);
    }
    return query;
}


template <typename TagFn, typename NameFn>
std::vector<std::size_t> ec_match_indices(const EcQuery& query,
                                          std::size_t count, TagFn tag_at,
                                          NameFn name_at) {
    std::vector<std::size_t> result;
    if (query.kind == EcQueryKind::kName) {
        for (std::size_t i = 0; i < count; ++i) {
            if (name_at(i) == query.text) result.push_back(i);
        }
        return result;
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (tag_at(i) == query.value) result.push_back(i);
    }
    if (query.kind == EcQueryKind::kDecimal && result.empty() &&
        query.value < count) {
        result.push_back(query.value);
    }
    return result;
}


std::vector<const model::PublicClass*> ec_info_sorted_classes(
    const EcInfoInputs& in) {
    std::vector<const model::PublicClass*> items;
    items.reserve(in.surface.classes.size());
    for (const model::PublicClass& cls : in.surface.classes) {
        items.push_back(&cls);
    }
    std::stable_sort(items.begin(), items.end(),
                     [](const auto* a, const auto* b) {
                         return a->tag < b->tag;
                     });
    return items;
}


std::vector<const model::Assembly*> ec_info_sorted_assemblies(
    const EcInfoInputs& in) {
    std::vector<const model::Assembly*> items;
    items.reserve(in.program.assemblies.size());
    for (const model::Assembly& assembly : in.program.assemblies) {
        items.push_back(&assembly);
    }
    std::stable_sort(items.begin(), items.end(),
                     [](const auto* a, const auto* b) {
                         return a->tag < b->tag;
                     });
    return items;
}


common::json::Value ec_info_public_param_detail_json(
    const model::PublicParam& param) {
    using common::json::Value;
    Value item = Value::object();
    item.set("name", Value::string(param.name));
    item.set("type", json_uint(param.type_code));
    item.set("type_hex", Value::string(hex_u32(param.type_code)));
    item.set("flags", json_uint(param.flags));
    item.set("by_ref", Value::boolean((param.flags & 2u) != 0));
    item.set("optional", Value::boolean((param.flags & 4u) != 0));
    item.set("array",
             Value::boolean((param.type_code & 0x20000000u) != 0));
    return item;
}


common::json::Value ec_info_variable_json(const model::Variable& variable,
                                          bool with_tag) {
    using common::json::Value;
    Value item = Value::object();
    if (with_tag) {
        item.set("tag", json_uint(variable.tag));
        item.set("tag_hex", Value::string(hex_u32(variable.tag)));
    }
    item.set("name", Value::string(variable.name));
    item.set("type", json_uint(variable.type_code));
    item.set("type_hex", Value::string(hex_u32(variable.type_code)));
    item.set("flags", json_uint(variable.flags));
    item.set("by_ref", Value::boolean((variable.flags & 2u) != 0));
    item.set("optional", Value::boolean((variable.flags & 4u) != 0));
    item.set("array",
             Value::boolean((variable.type_code & 0x20000000u) != 0));
    item.set("dims", json_uint(variable.dims));
    if (!variable.dim_lengths.empty()) {
        Value lengths = Value::array();
        lengths.items().reserve(variable.dim_lengths.size());
        for (const std::uint32_t length : variable.dim_lengths) {
            lengths.push(json_uint(length));
        }
        item.set("dim_lengths", std::move(lengths));
    }
    if (!variable.remark.empty()) {
        item.set("remark", Value::string(variable.remark));
    }
    return item;
}


struct EcCallableRef {
    const model::PublicMethod* pub = nullptr;
    const model::Method* meth = nullptr;
    std::uint32_t tag = 0;
    std::uint32_t owner = 0;
    std::string_view owner_name;
};


std::vector<EcCallableRef> ec_info_callables(const EcInfoInputs& in) {
    std::vector<EcCallableRef> callables;
    if (in.public_view) {
        std::size_t count = in.surface.methods.size();
        for (const model::PublicClass& cls : in.surface.classes) {
            count += cls.methods.size();
        }
        callables.reserve(count);
        for (const model::PublicMethod& method : in.surface.methods) {
            callables.push_back(EcCallableRef{&method, nullptr, method.tag,
                                              method.owner,
                                              method.owner_name});
        }
        for (const model::PublicClass& cls : in.surface.classes) {
            for (const model::PublicMethod& method : cls.methods) {
                callables.push_back(EcCallableRef{&method, nullptr, method.tag,
                                                  method.owner,
                                                  method.owner_name});
            }
        }
    } else {
        callables.reserve(in.program.methods.size());
        for (const model::Method& method : in.program.methods) {
            callables.push_back(EcCallableRef{
                nullptr, &method, method.tag, method.owner,
                ec_info_owner_name(in, method.owner)});
        }
    }
    std::stable_sort(
        callables.begin(), callables.end(),
        [](const EcCallableRef& a, const EcCallableRef& b) {
            if (a.owner != b.owner) return a.owner < b.owner;
            return a.tag < b.tag;
        });
    return callables;
}


std::string_view ec_info_callable_name(const EcCallableRef& callable) {
    return callable.pub != nullptr ? std::string_view(callable.pub->name)
                                   : std::string_view(callable.meth->name);
}


common::json::Value ec_info_callable_summary_json(
    const EcCallableRef& callable) {
    using common::json::Value;
    Value item = Value::object();
    item.set("tag", json_uint(callable.tag));
    item.set("tag_hex", Value::string(hex_u32(callable.tag)));
    item.set("name", Value::string(std::string(ec_info_callable_name(callable))));
    item.set("owner", json_uint(callable.owner));
    item.set("owner_hex", Value::string(hex_u32(callable.owner)));
    item.set("owner_name", Value::string(std::string(callable.owner_name)));
    if (callable.pub != nullptr) {
        const model::PublicMethod& method = *callable.pub;
        item.set("attr", json_uint(method.attr));
        item.set("return_type", json_uint(method.return_type));
        item.set("return_type_hex", Value::string(hex_u32(method.return_type)));
        item.set("param_count", json_size(method.params.size()));
        item.set("local_count", json_size(0));
        item.set("inherited", Value::boolean(method.inherited));
        if (method.inherited) {
            item.set("inherited_from", json_uint(method.inherited_from));
        }
    } else {
        const model::Method& method = *callable.meth;
        item.set("attr", json_uint(method.attr));
        item.set("return_type", json_uint(method.return_type));
        item.set("return_type_hex", Value::string(hex_u32(method.return_type)));
        item.set("param_count", json_size(method.params.vars.size()));
        item.set("local_count", json_size(method.locals.vars.size()));
        item.set("inherited", Value::boolean(false));
    }
    return item;
}


common::json::Value ec_info_callable_detail_json(
    const EcCallableRef& callable) {
    using common::json::Value;
    Value item = ec_info_callable_summary_json(callable);
    Value params = Value::array();
    if (callable.pub != nullptr) {
        params.items().reserve(callable.pub->params.size());
        for (const model::PublicParam& param : callable.pub->params) {
            params.push(ec_info_public_param_detail_json(param));
        }
        item.set("params", std::move(params));
        return item;
    }
    const model::Method& method = *callable.meth;
    params.items().reserve(method.params.vars.size());
    for (const model::Variable& param : method.params.vars) {
        params.push(ec_info_variable_json(param, true));
    }
    item.set("params", std::move(params));

    Value locals = Value::array();
    locals.items().reserve(method.locals.vars.size());
    for (const model::Variable& local : method.locals.vars) {
        locals.push(ec_info_variable_json(local, true));
    }
    item.set("locals", std::move(locals));

    Value lengths = Value::array();
    lengths.items().reserve(6);
    for (std::size_t section = 0; section < 6; ++section) {
        lengths.push(json_size(method.sections.length(section)));
    }
    item.set("section_lengths", std::move(lengths));
    item.set("raw_offset", json_size(method.raw_offset));
    item.set("raw_size", json_size(method.raw_size));
    if (!method.remark.empty()) {
        item.set("remark", Value::string(method.remark));
    }
    return item;
}


void ec_info_print_method_detail_text(std::ostream& out,
                                      const EcCallableRef& callable) {
    const std::string name(ec_info_callable_name(callable));
    out << "method tag=" << hex_u32(callable.tag) << " name="
        << tsv_field(name) << " owner=" << hex_u32(callable.owner)
        << " owner_name=" << tsv_field(callable.owner_name);
    if (callable.pub != nullptr) {
        out << " attr=" << hex_u32(callable.pub->attr)
            << " return=" << hex_u32(callable.pub->return_type)
            << " params=" << callable.pub->params.size()
            << " inherited=" << (callable.pub->inherited ? 1 : 0) << "\n";
        for (const model::PublicParam& param : callable.pub->params) {
            out << "  param name=" << tsv_field(param.name)
                << " type=" << hex_u32(param.type_code)
                << " flags=" << param.flags
                << " by_ref=" << ((param.flags & 2u) != 0 ? 1 : 0)
                << " optional=" << ((param.flags & 4u) != 0 ? 1 : 0)
                << " array="
                << ((param.type_code & 0x20000000u) != 0 ? 1 : 0) << "\n";
        }
        return;
    }
    const model::Method& method = *callable.meth;
    out << " attr=" << hex_u32(method.attr)
        << " return=" << hex_u32(method.return_type)
        << " params=" << method.params.vars.size()
        << " locals=" << method.locals.vars.size() << "\n";
    for (const model::Variable& param : method.params.vars) {
        out << "  param name=" << tsv_field(param.name)
            << " type=" << hex_u32(param.type_code)
            << " flags=" << param.flags
            << " by_ref=" << ((param.flags & 2u) != 0 ? 1 : 0)
            << " optional=" << ((param.flags & 4u) != 0 ? 1 : 0) << "\n";
    }
    for (const model::Variable& local : method.locals.vars) {
        out << "  local name=" << tsv_field(local.name)
            << " type=" << hex_u32(local.type_code)
            << " flags=" << local.flags << "\n";
    }
    out << "  section_lengths=";
    for (std::size_t section = 0; section < 6; ++section) {
        if (section != 0) out << ',';
        out << method.sections.length(section);
    }
    out << " raw_offset=" << method.raw_offset
        << " raw_size=" << method.raw_size << "\n";
    if (!method.remark.empty()) {
        out << "  remark=" << tsv_field(method.remark) << "\n";
    }
}


common::json::Value ec_info_public_method_summary_json(
    const model::PublicMethod& method) {
    using common::json::Value;
    Value item = Value::object();
    item.set("tag", json_uint(method.tag));
    item.set("name", Value::string(method.name));
    item.set("return_type", json_uint(method.return_type));
    item.set("param_count", json_size(method.params.size()));
    item.set("inherited", Value::boolean(method.inherited));
    if (method.inherited) {
        item.set("inherited_from", json_uint(method.inherited_from));
    }
    return item;
}


common::json::Value ec_info_program_method_summary_json(
    const EcInfoInputs& in, const model::Method& method) {
    using common::json::Value;
    (void)in;
    Value item = Value::object();
    item.set("tag", json_uint(method.tag));
    item.set("name", Value::string(method.name));
    item.set("return_type", json_uint(method.return_type));
    item.set("param_count", json_size(method.params.vars.size()));
    item.set("local_count", json_size(method.locals.vars.size()));
    return item;
}


common::json::Value ec_info_event_json(const model::EntryEvent& event) {
    using common::json::Value;
    Value item = Value::object();
    item.set("event_id", json_uint(event.event_id));
    item.set("method_tag", json_uint(event.method_tag));
    item.set("method_tag_hex", Value::string(hex_u32(event.method_tag)));
    item.set("method_name", Value::string(event.method_name));
    if (!event.json_path.empty()) {
        item.set("json_path", Value::string(event.json_path));
    }
    return item;
}


common::json::Value ec_info_events_json(
    const std::vector<model::EntryEvent>& events) {
    using common::json::Value;
    Value array = Value::array();
    array.items().reserve(events.size());
    for (const model::EntryEvent& event : events) {
        array.push(ec_info_event_json(event));
    }
    return array;
}


common::json::Value ec_info_control_json(const model::Control& control) {
    using common::json::Value;
    Value item = Value::object();
    item.set("tag", json_uint(control.tag));
    item.set("tag_hex", Value::string(hex_u32(control.tag)));
    item.set("type_code", json_uint(control.type_code));
    item.set("type_code_hex", Value::string(hex_u32(control.type_code)));
    item.set("name", Value::string(control.name));
    item.set("x", Value::integer(control.x));
    item.set("y", Value::integer(control.y));
    item.set("w", Value::integer(control.w));
    item.set("h", Value::integer(control.h));
    item.set("parent_tag", json_uint(control.parent_tag));
    item.set("state", json_uint(control.state));
    item.set("events", ec_info_events_json(control.events));
    return item;
}


common::json::Value ec_info_menu_json(const model::Menu& menu) {
    using common::json::Value;
    Value item = Value::object();
    item.set("tag", json_uint(menu.tag));
    item.set("tag_hex", Value::string(hex_u32(menu.tag)));
    item.set("type_code", json_uint(menu.type_code));
    item.set("type_code_hex", Value::string(hex_u32(menu.type_code)));
    item.set("name", Value::string(menu.name));
    item.set("text", Value::string(menu.text));
    item.set("level", json_uint(menu.level));
    item.set("flags", json_uint(menu.flags));
    item.set("events", ec_info_events_json(menu.events));
    return item;
}


common::json::Value ec_info_window_summary_json(
    const model::WindowModel& window, std::size_t index) {
    using common::json::Value;
    Value item = Value::object();
    item.set("index", json_size(index));
    item.set("tag", json_uint(window.self_tag));
    item.set("tag_hex", Value::string(hex_u32(window.self_tag)));
    item.set("asm_tag", json_uint(window.asm_tag));
    item.set("asm_tag_hex", Value::string(hex_u32(window.asm_tag)));
    item.set("name", Value::string(window.name));
    item.set("controls", json_size(window.controls.size()));
    item.set("menus", json_size(window.menus.size()));
    item.set("total", json_uint(window.total));
    return item;
}


common::json::Value ec_info_window_detail_json(
    const model::WindowModel& window, std::size_t index) {
    using common::json::Value;
    Value item = ec_info_window_summary_json(window, index);
    item.set("object_tag", json_uint(window.object_tag));
    item.set("object_tag_hex", Value::string(hex_u32(window.object_tag)));
    item.set("remark", Value::string(window.remark));
    item.set("control_count", json_size(window.controls.size()));
    item.set("menu_count", json_size(window.menus.size()));
    item.set("events", ec_info_events_json(window.events));
    Value controls = Value::array();
    controls.items().reserve(window.controls.size());
    for (const model::Control& control : window.controls) {
        controls.push(ec_info_control_json(control));
    }
    item.set("controls", std::move(controls));
    Value menus = Value::array();
    menus.items().reserve(window.menus.size());
    for (const model::Menu& menu : window.menus) {
        menus.push(ec_info_menu_json(menu));
    }
    item.set("menus", std::move(menus));
    return item;
}


// ---------- 目录/详情视图 ----------

int ec_info_classes_view(const EcInfoInputs& in, const EcInfoFilter& filter,
                         std::size_t limit, std::size_t offset, bool json,
                         std::ostream& out, std::ostream& err) {
    if (!in.public_view) {
        return ec_info_fail(json, out, err, 3, "UNSUPPORTED_VIEW",
                            "内部/工程视图没有类目录；请用 --assemblies",
                            "classes");
    }
    const auto items = ec_info_sorted_classes(in);
    const EcInfoPageState page = ec_info_page(items.size(), offset, limit);
    if (json) {
        common::json::Value root =
            ec_info_directory_root(in, EcInfoView::kClasses, filter, page);
        common::json::Value array = common::json::Value::array();
        array.items().reserve(page.returned);
        for (std::size_t i = page.offset; i < page.offset + page.returned;
             ++i) {
            const model::PublicClass& cls = *items[i];
            common::json::Value item = common::json::Value::object();
            item.set("tag", json_uint(cls.tag));
            item.set("tag_hex",
                     common::json::Value::string(hex_u32(cls.tag)));
            item.set("name", common::json::Value::string(cls.name));
            item.set("base", json_uint(cls.base));
            item.set("base_hex",
                     common::json::Value::string(hex_u32(cls.base)));
            item.set("attr", json_uint(cls.attr));
            item.set("method_count", json_size(cls.methods.size()));
            array.push(std::move(item));
        }
        root.set("classes", std::move(array));
        ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
        out << common::json::serialize(root, 2) << "\n";
        return 0;
    }
    ec_info_print_page_header(out, EcInfoView::kClasses, page,
                              limit == kEcInfoNoLimit);
    for (std::size_t i = page.offset; i < page.offset + page.returned; ++i) {
        const model::PublicClass& cls = *items[i];
        out << "class\t" << i << '\t' << hex_u32(cls.tag) << '\t'
            << tsv_field(cls.name) << '\t' << hex_u32(cls.base) << '\t'
            << hex_u32(cls.attr) << '\t' << cls.methods.size() << '\n';
    }
    ec_info_print_page_hint(out, page);
    return 0;
}


int ec_info_class_view(const EcInfoInputs& in, const EcInfoFilter& filter,
                       bool json, std::ostream& out, std::ostream& err) {
    if (!in.public_view) {
        return ec_info_fail(json, out, err, 3, "UNSUPPORTED_VIEW",
                            "内部/工程视图没有类详情；请用 --assembly",
                            "class");
    }
    const auto items = ec_info_sorted_classes(in);
    const EcQuery query = ec_parse_query(filter.cls);
    std::vector<std::size_t> matches = ec_match_indices(
        query, items.size(), [&](std::size_t i) { return items[i]->tag; },
        [&](std::size_t i) { return std::string_view(items[i]->name); });
    if (matches.empty()) {
        return ec_info_fail(
            json, out, err, 3, "FILTER_NOT_FOUND",
            "找不到类 \"" + filter.cls + "\"（按 name/tag/0x../index 精确匹配；共 " +
                std::to_string(items.size()) + " 个类）",
            "class");
    }
    if (matches.size() > 1) {
        return ec_info_fail_ambiguous(
            json, out, err,
            "类 \"" + filter.cls + "\" 匹配到 " + std::to_string(matches.size()) +
                " 个候选；请用 TAG 收窄",
            "class", matches, items);
    }
    const model::PublicClass& cls = *items[matches.front()];
    if (json) {
        common::json::Value root =
            ec_info_detail_root(in, EcInfoView::kClass, filter);
        common::json::Value item = common::json::Value::object();
        item.set("tag", json_uint(cls.tag));
        item.set("tag_hex", common::json::Value::string(hex_u32(cls.tag)));
        item.set("name", common::json::Value::string(cls.name));
        item.set("base", json_uint(cls.base));
        item.set("base_hex", common::json::Value::string(hex_u32(cls.base)));
        item.set("attr", json_uint(cls.attr));
        item.set("method_count", json_size(cls.methods.size()));
        common::json::Value methods = common::json::Value::array();
        methods.items().reserve(cls.methods.size());
        for (const model::PublicMethod& method : cls.methods) {
            methods.push(ec_info_public_method_summary_json(method));
        }
        item.set("methods", std::move(methods));
        common::json::Value array = common::json::Value::array();
        array.push(std::move(item));
        root.set("classes", std::move(array));
        ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
        out << common::json::serialize(root, 2) << "\n";
        return 0;
    }
    out << "ec-info: view=class tag=" << hex_u32(cls.tag)
        << " name=" << tsv_field(cls.name) << " base=" << hex_u32(cls.base)
        << " attr=" << hex_u32(cls.attr) << " methods="
        << cls.methods.size() << "\n";
    for (const model::PublicMethod& method : cls.methods) {
        out << "  method\t" << hex_u32(method.tag) << '\t'
            << tsv_field(method.name) << '\t' << hex_u32(method.return_type)
            << "\tparams=" << method.params.size()
            << "\tinherited=" << (method.inherited ? 1 : 0) << '\n';
    }
    return 0;
}


int ec_info_assemblies_view(const EcInfoInputs& in,
                            const EcInfoFilter& filter, std::size_t limit,
                            std::size_t offset, bool json, std::ostream& out,
                            std::ostream& err) {
    if (in.public_view) {
        return ec_info_fail(json, out, err, 3, "UNSUPPORTED_VIEW",
                            "公开模块视图没有程序集维度；请用 --classes 或 --internal",
                            "assemblies");
    }
    const auto items = ec_info_sorted_assemblies(in);
    const EcInfoPageState page = ec_info_page(items.size(), offset, limit);
    if (json) {
        common::json::Value root =
            ec_info_directory_root(in, EcInfoView::kAssemblies, filter, page);
        common::json::Value array = common::json::Value::array();
        array.items().reserve(page.returned);
        for (std::size_t i = page.offset; i < page.offset + page.returned;
             ++i) {
            const model::Assembly& assembly = *items[i];
            common::json::Value item = common::json::Value::object();
            item.set("tag", json_uint(assembly.tag));
            item.set("tag_hex",
                     common::json::Value::string(hex_u32(assembly.tag)));
            item.set("name", common::json::Value::string(assembly.name));
            item.set("attr", json_uint(assembly.attr));
            item.set("base", json_uint(assembly.base));
            item.set("base_hex",
                     common::json::Value::string(hex_u32(assembly.base)));
            item.set("member_count",
                     json_size(assembly.members.vars.size()));
            item.set("method_count",
                     json_size(assembly.method_tags.size()));
            array.push(std::move(item));
        }
        root.set("assemblies", std::move(array));
        ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
        out << common::json::serialize(root, 2) << "\n";
        return 0;
    }
    ec_info_print_page_header(out, EcInfoView::kAssemblies, page,
                              limit == kEcInfoNoLimit);
    for (std::size_t i = page.offset; i < page.offset + page.returned; ++i) {
        const model::Assembly& assembly = *items[i];
        out << "assembly\t" << i << '\t' << hex_u32(assembly.tag) << '\t'
            << tsv_field(assembly.name) << '\t' << hex_u32(assembly.attr)
            << '\t' << hex_u32(assembly.base) << '\t'
            << assembly.members.vars.size() << '\t'
            << assembly.method_tags.size() << '\n';
    }
    ec_info_print_page_hint(out, page);
    return 0;
}


int ec_info_assembly_view(const EcInfoInputs& in, const EcInfoFilter& filter,
                          bool json, std::ostream& out, std::ostream& err) {
    if (in.public_view) {
        return ec_info_fail(json, out, err, 3, "UNSUPPORTED_VIEW",
                            "公开模块视图没有程序集详情；请用 --class 或 --internal",
                            "assembly");
    }
    const auto items = ec_info_sorted_assemblies(in);
    const EcQuery query = ec_parse_query(filter.assembly);
    std::vector<std::size_t> matches = ec_match_indices(
        query, items.size(), [&](std::size_t i) { return items[i]->tag; },
        [&](std::size_t i) { return std::string_view(items[i]->name); });
    if (matches.empty()) {
        return ec_info_fail(
            json, out, err, 3, "FILTER_NOT_FOUND",
            "找不到程序集 \"" + filter.assembly +
                "\"（按 name/tag/0x../index 精确匹配；共 " +
                std::to_string(items.size()) + " 个程序集）",
            "assembly");
    }
    if (matches.size() > 1) {
        return ec_info_fail_ambiguous(
            json, out, err,
            "程序集 \"" + filter.assembly + "\" 匹配到 " +
                std::to_string(matches.size()) + " 个候选；请用 TAG 收窄",
            "assembly", matches, items);
    }
    const model::Assembly& assembly = *items[matches.front()];
    std::vector<const model::Method*> methods;
    for (const model::Method& method : in.program.methods) {
        if (method.owner == assembly.tag) methods.push_back(&method);
    }
    std::stable_sort(methods.begin(), methods.end(),
                     [](const auto* a, const auto* b) {
                         return a->tag < b->tag;
                     });
    if (json) {
        common::json::Value root =
            ec_info_detail_root(in, EcInfoView::kAssembly, filter);
        common::json::Value item = common::json::Value::object();
        item.set("tag", json_uint(assembly.tag));
        item.set("tag_hex",
                 common::json::Value::string(hex_u32(assembly.tag)));
        item.set("name", common::json::Value::string(assembly.name));
        item.set("attr", json_uint(assembly.attr));
        item.set("base", json_uint(assembly.base));
        item.set("base_hex",
                 common::json::Value::string(hex_u32(assembly.base)));
        item.set("member_count", json_size(assembly.members.vars.size()));
        item.set("method_count", json_size(assembly.method_tags.size()));
        common::json::Value members = common::json::Value::array();
        members.items().reserve(assembly.members.vars.size());
        for (const model::Variable& member : assembly.members.vars) {
            members.push(ec_info_variable_json(member, true));
        }
        item.set("members", std::move(members));
        common::json::Value method_array = common::json::Value::array();
        method_array.items().reserve(methods.size());
        for (const model::Method* method : methods) {
            method_array.push(
                ec_info_program_method_summary_json(in, *method));
        }
        item.set("methods", std::move(method_array));
        common::json::Value array = common::json::Value::array();
        array.push(std::move(item));
        root.set("assemblies", std::move(array));
        ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
        out << common::json::serialize(root, 2) << "\n";
        return 0;
    }
    out << "ec-info: view=assembly tag=" << hex_u32(assembly.tag)
        << " name=" << tsv_field(assembly.name)
        << " attr=" << hex_u32(assembly.attr)
        << " base=" << hex_u32(assembly.base)
        << " members=" << assembly.members.vars.size()
        << " methods=" << assembly.method_tags.size() << "\n";
    for (const model::Variable& member : assembly.members.vars) {
        out << "  member\t" << hex_u32(member.tag) << '\t'
            << tsv_field(member.name) << '\t'
            << hex_u32(member.type_code) << '\t' << member.flags << '\n';
    }
    for (const model::Method* method : methods) {
        out << "  method\t" << hex_u32(method->tag) << '\t'
            << tsv_field(method->name) << '\t'
            << hex_u32(method->return_type)
            << "\tparams=" << method->params.vars.size() << '\n';
    }
    return 0;
}


int ec_info_methods_view(const EcInfoInputs& in, const EcInfoFilter& filter,
                         std::size_t limit, std::size_t offset, bool json,
                         std::ostream& out, std::ostream& err) {
    auto callables = ec_info_callables(in);

    bool has_owner = false;
    std::uint32_t owner_tag = 0;
    if (!filter.owner.empty()) {
        const EcQuery query = ec_parse_query(filter.owner);
        std::vector<std::size_t> matches;
        if (in.public_view) {
            const auto classes = ec_info_sorted_classes(in);
            matches = ec_match_indices(
                query, classes.size(),
                [&](std::size_t i) { return classes[i]->tag; },
                [&](std::size_t i) {
                    return std::string_view(classes[i]->name);
                });
            if (matches.empty()) {
                return ec_info_fail(
                    json, out, err, 3, "FILTER_NOT_FOUND",
                    "找不到 owner \"" + filter.owner +
                        "\"（按类 name/tag/0x../index 精确匹配；共 " +
                        std::to_string(classes.size()) + " 个类）",
                    "methods");
            }
            if (matches.size() > 1) {
                return ec_info_fail_ambiguous(
                    json, out, err,
                    "owner \"" + filter.owner + "\" 匹配到 " +
                        std::to_string(matches.size()) +
                        " 个候选；请用 TAG 收窄",
                    "methods", matches, classes);
            }
            owner_tag = classes[matches.front()]->tag;
        } else {
            const auto assemblies = ec_info_sorted_assemblies(in);
            matches = ec_match_indices(
                query, assemblies.size(),
                [&](std::size_t i) { return assemblies[i]->tag; },
                [&](std::size_t i) {
                    return std::string_view(assemblies[i]->name);
                });
            if (matches.empty()) {
                return ec_info_fail(
                    json, out, err, 3, "FILTER_NOT_FOUND",
                    "找不到 owner \"" + filter.owner +
                        "\"（按程序集 name/tag/0x../index 精确匹配；共 " +
                        std::to_string(assemblies.size()) + " 个程序集）",
                    "methods");
            }
            if (matches.size() > 1) {
                return ec_info_fail_ambiguous(
                    json, out, err,
                    "owner \"" + filter.owner + "\" 匹配到 " +
                        std::to_string(matches.size()) +
                        " 个候选；请用 TAG 收窄",
                    "methods", matches, assemblies);
            }
            owner_tag = assemblies[matches.front()]->tag;
        }
        has_owner = true;
    }

    std::vector<std::size_t> selected;
    selected.reserve(callables.size());
    for (std::size_t i = 0; i < callables.size(); ++i) {
        if (has_owner && callables[i].owner != owner_tag) continue;
        if (!filter.search.empty() &&
            !lib_text_contains_ci(ec_info_callable_name(callables[i]),
                                  filter.search)) {
            continue;
        }
        selected.push_back(i);
    }

    const EcInfoPageState page =
        ec_info_page(selected.size(), offset, limit);
    if (json) {
        common::json::Value root =
            ec_info_directory_root(in, EcInfoView::kMethods, filter, page);
        common::json::Value array = common::json::Value::array();
        array.items().reserve(page.returned);
        for (std::size_t i = page.offset; i < page.offset + page.returned;
             ++i) {
            array.push(ec_info_callable_summary_json(
                callables[selected[i]]));
        }
        root.set("methods", std::move(array));
        ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
        out << common::json::serialize(root, 2) << "\n";
        return 0;
    }
    ec_info_print_page_header(out, EcInfoView::kMethods, page,
                              limit == kEcInfoNoLimit);
    for (std::size_t i = page.offset; i < page.offset + page.returned; ++i) {
        const EcCallableRef& callable = callables[selected[i]];
        const std::string name(ec_info_callable_name(callable));
        const std::uint32_t attr = callable.pub != nullptr
                                       ? callable.pub->attr
                                       : callable.meth->attr;
        const std::uint32_t return_type =
            callable.pub != nullptr ? callable.pub->return_type
                                    : callable.meth->return_type;
        const std::size_t param_count =
            callable.pub != nullptr ? callable.pub->params.size()
                                    : callable.meth->params.vars.size();
        const std::size_t local_count =
            callable.pub != nullptr ? 0 : callable.meth->locals.vars.size();
        const bool inherited =
            callable.pub != nullptr && callable.pub->inherited;
        out << "method\t" << selected[i] << '\t'
            << hex_u32(callable.tag) << '\t' << hex_u32(callable.owner)
            << '\t' << tsv_field(callable.owner_name) << '\t'
            << hex_u32(attr) << '\t' << hex_u32(return_type) << '\t'
            << tsv_field(name) << '\t' << param_count << '\t'
            << local_count << '\t' << (inherited ? 1 : 0) << '\n';
    }
    ec_info_print_page_hint(out, page);
    return 0;
}


int ec_info_method_view(const EcInfoInputs& in, const EcInfoFilter& filter,
                        bool json, std::ostream& out, std::ostream& err) {
    auto callables = ec_info_callables(in);
    const EcQuery query = ec_parse_query(filter.method);
    std::vector<std::size_t> matches = ec_match_indices(
        query, callables.size(),
        [&](std::size_t i) { return callables[i].tag; },
        [&](std::size_t i) {
            return ec_info_callable_name(callables[i]);
        });
    // 继承副本共享同一 TAG；按 TAG 去重，避免误报歧义。
    std::vector<std::size_t> unique;
    std::unordered_set<std::uint32_t> seen;
    for (const std::size_t index : matches) {
        if (seen.insert(callables[index].tag).second) unique.push_back(index);
    }
    matches = std::move(unique);
    if (matches.empty()) {
        return ec_info_fail(
            json, out, err, 3, "FILTER_NOT_FOUND",
            "找不到方法 \"" + filter.method +
                "\"（按 name/tag/0x../index 精确匹配；共 " +
                std::to_string(callables.size()) + " 个可调用项）",
            "method");
    }
    if (matches.size() > 1) {
        common::json::Value candidates = common::json::Value::array();
        for (std::size_t i = 0; i < matches.size() && i < 20; ++i) {
            const EcCallableRef& callable = callables[matches[i]];
            common::json::Value item = common::json::Value::object();
            item.set("tag", json_uint(callable.tag));
            item.set("tag_hex",
                     common::json::Value::string(hex_u32(callable.tag)));
            item.set("name", common::json::Value::string(
                                 std::string(ec_info_callable_name(callable))));
            item.set("owner", json_uint(callable.owner));
            item.set("owner_name", common::json::Value::string(
                                       std::string(callable.owner_name)));
            item.set("param_count",
                     json_size(callable.pub != nullptr
                                   ? callable.pub->params.size()
                                   : callable.meth->params.vars.size()));
            candidates.push(std::move(item));
        }
        return ec_info_fail(
            json, out, err, 3, "AMBIGUOUS_MATCH",
            "方法 \"" + filter.method + "\" 匹配到 " +
                std::to_string(matches.size()) +
                " 个候选（不同 owner）；请用 TAG 或 --owner 收窄",
            "method", &candidates);
    }
    const EcCallableRef& callable = callables[matches.front()];
    if (json) {
        common::json::Value root =
            ec_info_detail_root(in, EcInfoView::kMethod, filter);
        common::json::Value array = common::json::Value::array();
        array.push(ec_info_callable_detail_json(callable));
        root.set("methods", std::move(array));
        ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
        out << common::json::serialize(root, 2) << "\n";
        return 0;
    }
    out << "ec-info: view=method\n";
    ec_info_print_method_detail_text(out, callable);
    return 0;
}


int ec_info_types_view(const EcInfoInputs& in, const EcInfoFilter& filter,
                       std::size_t limit, std::size_t offset, bool json,
                       std::ostream& out, std::ostream& err) {
    if (in.public_view) {
        std::vector<const model::PublicType*> items;
        items.reserve(in.surface.types.size());
        for (const model::PublicType& type : in.surface.types) {
            items.push_back(&type);
        }
        std::stable_sort(items.begin(), items.end(),
                         [](const auto* a, const auto* b) {
                             return a->tag < b->tag;
                         });
        const EcInfoPageState page = ec_info_page(items.size(), offset, limit);
        if (json) {
            common::json::Value root =
                ec_info_directory_root(in, EcInfoView::kTypes, filter, page);
            common::json::Value array = common::json::Value::array();
            array.items().reserve(page.returned);
            for (std::size_t i = page.offset; i < page.offset + page.returned;
                 ++i) {
                const model::PublicType& type = *items[i];
                common::json::Value item = common::json::Value::object();
                item.set("tag", json_uint(type.tag));
                item.set("tag_hex",
                         common::json::Value::string(hex_u32(type.tag)));
                item.set("name", common::json::Value::string(type.name));
                item.set("flag", json_uint(type.flag));
                item.set("member_count", json_size(type.members.size()));
                array.push(std::move(item));
            }
            root.set("types", std::move(array));
            ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
            out << common::json::serialize(root, 2) << "\n";
            return 0;
        }
        ec_info_print_page_header(out, EcInfoView::kTypes, page,
                                  limit == kEcInfoNoLimit);
        for (std::size_t i = page.offset; i < page.offset + page.returned;
             ++i) {
            const model::PublicType& type = *items[i];
            out << "type\t" << i << '\t' << hex_u32(type.tag) << '\t'
                << tsv_field(type.name) << '\t' << hex_u32(type.flag) << '\t'
                << type.members.size() << '\n';
        }
        ec_info_print_page_hint(out, page);
        return 0;
    }

    std::vector<const model::TypeDecl*> items;
    items.reserve(in.program.types.size());
    for (const model::TypeDecl& type : in.program.types) {
        items.push_back(&type);
    }
    std::stable_sort(items.begin(), items.end(),
                     [](const auto* a, const auto* b) {
                         return a->tag < b->tag;
                     });
    const EcInfoPageState page = ec_info_page(items.size(), offset, limit);
    if (json) {
        common::json::Value root =
            ec_info_directory_root(in, EcInfoView::kTypes, filter, page);
        common::json::Value array = common::json::Value::array();
        array.items().reserve(page.returned);
        for (std::size_t i = page.offset; i < page.offset + page.returned;
             ++i) {
            const model::TypeDecl& type = *items[i];
            common::json::Value item = common::json::Value::object();
            item.set("tag", json_uint(type.tag));
            item.set("tag_hex",
                     common::json::Value::string(hex_u32(type.tag)));
            item.set("name", common::json::Value::string(type.name));
            item.set("flag", json_uint(type.flag));
            item.set("member_count", json_size(type.members.vars.size()));
            array.push(std::move(item));
        }
        root.set("types", std::move(array));
        ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
        out << common::json::serialize(root, 2) << "\n";
        return 0;
    }
    ec_info_print_page_header(out, EcInfoView::kTypes, page,
                              limit == kEcInfoNoLimit);
    for (std::size_t i = page.offset; i < page.offset + page.returned; ++i) {
        const model::TypeDecl& type = *items[i];
        out << "type\t" << i << '\t' << hex_u32(type.tag) << '\t'
            << tsv_field(type.name) << '\t' << hex_u32(type.flag) << '\t'
            << type.members.vars.size() << '\n';
    }
    ec_info_print_page_hint(out, page);
    return 0;
}


int ec_info_type_view(const EcInfoInputs& in, const EcInfoFilter& filter,
                      bool json, std::ostream& out, std::ostream& err) {
    if (in.public_view) {
        std::vector<const model::PublicType*> items;
        items.reserve(in.surface.types.size());
        for (const model::PublicType& type : in.surface.types) {
            items.push_back(&type);
        }
        std::stable_sort(items.begin(), items.end(),
                         [](const auto* a, const auto* b) {
                             return a->tag < b->tag;
                         });
        const EcQuery query = ec_parse_query(filter.type);
        std::vector<std::size_t> matches = ec_match_indices(
            query, items.size(), [&](std::size_t i) { return items[i]->tag; },
            [&](std::size_t i) { return std::string_view(items[i]->name); });
        if (matches.empty()) {
            return ec_info_fail(
                json, out, err, 3, "FILTER_NOT_FOUND",
                "找不到类型 \"" + filter.type +
                    "\"（按 name/tag/0x../index 精确匹配；共 " +
                    std::to_string(items.size()) + " 个类型）",
                "type");
        }
        if (matches.size() > 1) {
            return ec_info_fail_ambiguous(
                json, out, err,
                "类型 \"" + filter.type + "\" 匹配到 " +
                    std::to_string(matches.size()) + " 个候选；请用 TAG 收窄",
                "type", matches, items);
        }
        const model::PublicType& type = *items[matches.front()];
        if (json) {
            common::json::Value root =
                ec_info_detail_root(in, EcInfoView::kType, filter);
            common::json::Value item = common::json::Value::object();
            item.set("tag", json_uint(type.tag));
            item.set("tag_hex",
                     common::json::Value::string(hex_u32(type.tag)));
            item.set("name", common::json::Value::string(type.name));
            item.set("flag", json_uint(type.flag));
            item.set("member_count", json_size(type.members.size()));
            common::json::Value members = common::json::Value::array();
            members.items().reserve(type.members.size());
            for (const model::PublicParam& member : type.members) {
                members.push(ec_info_public_param_detail_json(member));
            }
            item.set("members", std::move(members));
            common::json::Value array = common::json::Value::array();
            array.push(std::move(item));
            root.set("types", std::move(array));
            ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
            out << common::json::serialize(root, 2) << "\n";
            return 0;
        }
        out << "ec-info: view=type tag=" << hex_u32(type.tag)
            << " name=" << tsv_field(type.name)
            << " flag=" << hex_u32(type.flag)
            << " members=" << type.members.size() << "\n";
        for (const model::PublicParam& member : type.members) {
            out << "  member\t" << tsv_field(member.name) << '\t'
                << hex_u32(member.type_code) << '\t' << member.flags << '\n';
        }
        return 0;
    }

    std::vector<const model::TypeDecl*> items;
    items.reserve(in.program.types.size());
    for (const model::TypeDecl& type : in.program.types) {
        items.push_back(&type);
    }
    std::stable_sort(items.begin(), items.end(),
                     [](const auto* a, const auto* b) {
                         return a->tag < b->tag;
                     });
    const EcQuery query = ec_parse_query(filter.type);
    std::vector<std::size_t> matches = ec_match_indices(
        query, items.size(), [&](std::size_t i) { return items[i]->tag; },
        [&](std::size_t i) { return std::string_view(items[i]->name); });
    if (matches.empty()) {
        return ec_info_fail(
            json, out, err, 3, "FILTER_NOT_FOUND",
            "找不到类型 \"" + filter.type +
                "\"（按 name/tag/0x../index 精确匹配；共 " +
                std::to_string(items.size()) + " 个类型）",
            "type");
    }
    if (matches.size() > 1) {
        return ec_info_fail_ambiguous(
            json, out, err,
            "类型 \"" + filter.type + "\" 匹配到 " +
                std::to_string(matches.size()) + " 个候选；请用 TAG 收窄",
            "type", matches, items);
    }
    const model::TypeDecl& type = *items[matches.front()];
    if (json) {
        common::json::Value root =
            ec_info_detail_root(in, EcInfoView::kType, filter);
        common::json::Value item = common::json::Value::object();
        item.set("tag", json_uint(type.tag));
        item.set("tag_hex", common::json::Value::string(hex_u32(type.tag)));
        item.set("name", common::json::Value::string(type.name));
        item.set("flag", json_uint(type.flag));
        item.set("member_count", json_size(type.members.vars.size()));
        common::json::Value members = common::json::Value::array();
        members.items().reserve(type.members.vars.size());
        for (const model::Variable& member : type.members.vars) {
            members.push(ec_info_variable_json(member, true));
        }
        item.set("members", std::move(members));
        common::json::Value array = common::json::Value::array();
        array.push(std::move(item));
        root.set("types", std::move(array));
        ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
        out << common::json::serialize(root, 2) << "\n";
        return 0;
    }
    out << "ec-info: view=type tag=" << hex_u32(type.tag)
        << " name=" << tsv_field(type.name)
        << " flag=" << hex_u32(type.flag)
        << " members=" << type.members.vars.size() << "\n";
    for (const model::Variable& member : type.members.vars) {
        out << "  member\t" << hex_u32(member.tag) << '\t'
            << tsv_field(member.name) << '\t'
            << hex_u32(member.type_code) << '\t' << member.flags << '\n';
    }
    return 0;
}


int ec_info_constants_view(const EcInfoInputs& in, const EcInfoFilter& filter,
                           std::size_t limit, std::size_t offset, bool json,
                           std::ostream& out, std::ostream& err) {
    if (in.public_view) {
        std::vector<const model::PublicConstant*> items;
        items.reserve(in.surface.constants.size());
        for (const model::PublicConstant& constant : in.surface.constants) {
            items.push_back(&constant);
        }
        std::stable_sort(items.begin(), items.end(),
                         [](const auto* a, const auto* b) {
                             return a->tag < b->tag;
                         });
        const EcInfoPageState page = ec_info_page(items.size(), offset, limit);
        if (json) {
            common::json::Value root = ec_info_directory_root(
                in, EcInfoView::kConstants, filter, page);
            common::json::Value array = common::json::Value::array();
            array.items().reserve(page.returned);
            for (std::size_t i = page.offset; i < page.offset + page.returned;
                 ++i) {
                const model::PublicConstant& constant = *items[i];
                common::json::Value item = common::json::Value::object();
                item.set("tag", json_uint(constant.tag));
                item.set("tag_hex", common::json::Value::string(
                                        hex_u32(constant.tag)));
                item.set("name", common::json::Value::string(constant.name));
                item.set("flags", json_uint(constant.flags));
                item.set("kind", common::json::Value::string(std::string(
                                     constant_kind_name(constant.kind))));
                array.push(std::move(item));
            }
            root.set("constants", std::move(array));
            ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
            out << common::json::serialize(root, 2) << "\n";
            return 0;
        }
        ec_info_print_page_header(out, EcInfoView::kConstants, page,
                                  limit == kEcInfoNoLimit);
        for (std::size_t i = page.offset; i < page.offset + page.returned;
             ++i) {
            const model::PublicConstant& constant = *items[i];
            out << "constant\t" << i << '\t' << hex_u32(constant.tag) << '\t'
                << tsv_field(constant.name) << '\t'
                << hex_u32(constant.flags) << '\t'
                << constant_kind_name(constant.kind) << '\n';
        }
        ec_info_print_page_hint(out, page);
        return 0;
    }

    std::vector<const model::Constant*> items;
    if (in.resource.has_value()) {
        items.reserve(in.resource->constants.size());
        for (const model::Constant& constant : in.resource->constants) {
            items.push_back(&constant);
        }
    }
    std::stable_sort(items.begin(), items.end(),
                     [](const auto* a, const auto* b) {
                         return a->tag < b->tag;
                     });
    const EcInfoPageState page = ec_info_page(items.size(), offset, limit);
    if (json) {
        common::json::Value root =
            ec_info_directory_root(in, EcInfoView::kConstants, filter, page);
        common::json::Value array = common::json::Value::array();
        array.items().reserve(page.returned);
        for (std::size_t i = page.offset; i < page.offset + page.returned;
             ++i) {
            const model::Constant& constant = *items[i];
            common::json::Value item = common::json::Value::object();
            item.set("tag", json_uint(constant.tag));
            item.set("tag_hex",
                     common::json::Value::string(hex_u32(constant.tag)));
            item.set("name", common::json::Value::string(constant.name));
            item.set("flags", json_uint(constant.flags));
            item.set("kind", common::json::Value::string(std::string(
                                 constant_kind_name(constant.kind))));
            array.push(std::move(item));
        }
        root.set("constants", std::move(array));
        ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
        out << common::json::serialize(root, 2) << "\n";
        return 0;
    }
    ec_info_print_page_header(out, EcInfoView::kConstants, page,
                              limit == kEcInfoNoLimit);
    for (std::size_t i = page.offset; i < page.offset + page.returned; ++i) {
        const model::Constant& constant = *items[i];
        out << "constant\t" << i << '\t' << hex_u32(constant.tag) << '\t'
            << tsv_field(constant.name) << '\t'
            << hex_u32(constant.flags) << '\t'
            << constant_kind_name(constant.kind) << '\n';
    }
    ec_info_print_page_hint(out, page);
    return 0;
}


int ec_info_constant_view(const EcInfoInputs& in, const EcInfoFilter& filter,
                          bool json, std::ostream& out, std::ostream& err) {
    if (in.public_view) {
        std::vector<const model::PublicConstant*> items;
        items.reserve(in.surface.constants.size());
        for (const model::PublicConstant& constant : in.surface.constants) {
            items.push_back(&constant);
        }
        std::stable_sort(items.begin(), items.end(),
                         [](const auto* a, const auto* b) {
                             return a->tag < b->tag;
                         });
        const EcQuery query = ec_parse_query(filter.constant);
        std::vector<std::size_t> matches = ec_match_indices(
            query, items.size(), [&](std::size_t i) { return items[i]->tag; },
            [&](std::size_t i) { return std::string_view(items[i]->name); });
        if (matches.empty()) {
            return ec_info_fail(
                json, out, err, 3, "FILTER_NOT_FOUND",
                "找不到常量 \"" + filter.constant +
                    "\"（按 name/tag/0x../index 精确匹配；共 " +
                    std::to_string(items.size()) + " 条常量）",
                "constant");
        }
        if (matches.size() > 1) {
            return ec_info_fail_ambiguous(
                json, out, err,
                "常量 \"" + filter.constant + "\" 匹配到 " +
                    std::to_string(matches.size()) + " 个候选；请用 TAG 收窄",
                "constant", matches, items);
        }
        const model::PublicConstant& constant = *items[matches.front()];
        if (json) {
            common::json::Value root =
                ec_info_detail_root(in, EcInfoView::kConstant, filter);
            common::json::Value item = common::json::Value::object();
            item.set("tag", json_uint(constant.tag));
            item.set("tag_hex",
                     common::json::Value::string(hex_u32(constant.tag)));
            item.set("name", common::json::Value::string(constant.name));
            item.set("flags", json_uint(constant.flags));
            item.set("kind", common::json::Value::string(std::string(
                                 constant_kind_name(constant.kind))));
            item.set("value", common::json::Value::string(
                                  constant.value_summary));
            common::json::Value array = common::json::Value::array();
            array.push(std::move(item));
            root.set("constants", std::move(array));
            ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
            out << common::json::serialize(root, 2) << "\n";
            return 0;
        }
        out << "ec-info: view=constant tag=" << hex_u32(constant.tag)
            << " name=" << tsv_field(constant.name)
            << " flags=" << hex_u32(constant.flags)
            << " kind=" << constant_kind_name(constant.kind)
            << " value=" << tsv_field(constant.value_summary) << "\n";
        return 0;
    }

    std::vector<const model::Constant*> items;
    if (in.resource.has_value()) {
        items.reserve(in.resource->constants.size());
        for (const model::Constant& constant : in.resource->constants) {
            items.push_back(&constant);
        }
    }
    std::stable_sort(items.begin(), items.end(),
                     [](const auto* a, const auto* b) {
                         return a->tag < b->tag;
                     });
    const EcQuery query = ec_parse_query(filter.constant);
    std::vector<std::size_t> matches = ec_match_indices(
        query, items.size(), [&](std::size_t i) { return items[i]->tag; },
        [&](std::size_t i) { return std::string_view(items[i]->name); });
    if (matches.empty()) {
        return ec_info_fail(
            json, out, err, 3, "FILTER_NOT_FOUND",
            "找不到常量 \"" + filter.constant +
                "\"（按 name/tag/0x../index 精确匹配；共 " +
                std::to_string(items.size()) + " 条常量）",
            "constant");
    }
    if (matches.size() > 1) {
        return ec_info_fail_ambiguous(
            json, out, err,
            "常量 \"" + filter.constant + "\" 匹配到 " +
                std::to_string(matches.size()) + " 个候选；请用 TAG 收窄",
            "constant", matches, items);
    }
    const model::Constant& constant = *items[matches.front()];
    const std::string value = constant_value_text(constant, false);
    if (json) {
        common::json::Value root =
            ec_info_detail_root(in, EcInfoView::kConstant, filter);
        common::json::Value item = common::json::Value::object();
        item.set("tag", json_uint(constant.tag));
        item.set("tag_hex",
                 common::json::Value::string(hex_u32(constant.tag)));
        item.set("name", common::json::Value::string(constant.name));
        item.set("flags", json_uint(constant.flags));
        item.set("kind", common::json::Value::string(std::string(
                             constant_kind_name(constant.kind))));
        item.set("value", common::json::Value::string(value));
        if (!constant.remark.empty()) {
            item.set("remark", common::json::Value::string(constant.remark));
        }
        common::json::Value array = common::json::Value::array();
        array.push(std::move(item));
        root.set("constants", std::move(array));
        ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
        out << common::json::serialize(root, 2) << "\n";
        return 0;
    }
    out << "ec-info: view=constant tag=" << hex_u32(constant.tag)
        << " name=" << tsv_field(constant.name)
        << " flags=" << hex_u32(constant.flags)
        << " kind=" << constant_kind_name(constant.kind)
        << " value=" << tsv_field(value) << "\n";
    if (!constant.remark.empty()) {
        out << "  remark=" << tsv_field(constant.remark) << "\n";
    }
    return 0;
}


int ec_info_dlls_view(const EcInfoInputs& in, const EcInfoFilter& filter,
                      std::size_t limit, std::size_t offset, bool json,
                      std::ostream& out, std::ostream& err) {
    if (in.public_view) {
        std::vector<const model::PublicDll*> items;
        items.reserve(in.surface.dlls.size());
        for (const model::PublicDll& dll : in.surface.dlls) {
            items.push_back(&dll);
        }
        std::stable_sort(items.begin(), items.end(),
                         [](const auto* a, const auto* b) {
                             return a->tag < b->tag;
                         });
        const EcInfoPageState page = ec_info_page(items.size(), offset, limit);
        if (json) {
            common::json::Value root =
                ec_info_directory_root(in, EcInfoView::kDlls, filter, page);
            common::json::Value array = common::json::Value::array();
            array.items().reserve(page.returned);
            for (std::size_t i = page.offset; i < page.offset + page.returned;
                 ++i) {
                const model::PublicDll& dll = *items[i];
                common::json::Value item = common::json::Value::object();
                item.set("tag", json_uint(dll.tag));
                item.set("tag_hex",
                         common::json::Value::string(hex_u32(dll.tag)));
                item.set("name", common::json::Value::string(dll.name));
                item.set("dll", common::json::Value::string(dll.dll_name));
                item.set("function",
                         common::json::Value::string(dll.function_name));
                item.set("param_count", json_size(dll.params.size()));
                array.push(std::move(item));
            }
            root.set("dlls", std::move(array));
            ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
            out << common::json::serialize(root, 2) << "\n";
            return 0;
        }
        ec_info_print_page_header(out, EcInfoView::kDlls, page,
                                  limit == kEcInfoNoLimit);
        for (std::size_t i = page.offset; i < page.offset + page.returned;
             ++i) {
            const model::PublicDll& dll = *items[i];
            out << "dll\t" << i << '\t' << hex_u32(dll.tag) << '\t'
                << tsv_field(dll.name) << '\t' << hex_u32(dll.flag) << '\t'
                << hex_u32(dll.return_type) << '\t' << dll.params.size()
                << '\t' << tsv_field(dll.dll_name) << '\t'
                << tsv_field(dll.function_name) << '\n';
        }
        ec_info_print_page_hint(out, page);
        return 0;
    }

    std::vector<const model::DllCommand*> items;
    items.reserve(in.program.dlls.size());
    for (const model::DllCommand& dll : in.program.dlls) {
        items.push_back(&dll);
    }
    std::stable_sort(items.begin(), items.end(),
                     [](const auto* a, const auto* b) {
                         return a->tag < b->tag;
                     });
    const EcInfoPageState page = ec_info_page(items.size(), offset, limit);
    if (json) {
        common::json::Value root =
            ec_info_directory_root(in, EcInfoView::kDlls, filter, page);
        common::json::Value array = common::json::Value::array();
        array.items().reserve(page.returned);
        for (std::size_t i = page.offset; i < page.offset + page.returned;
             ++i) {
            const model::DllCommand& dll = *items[i];
            common::json::Value item = common::json::Value::object();
            item.set("tag", json_uint(dll.tag));
            item.set("tag_hex",
                     common::json::Value::string(hex_u32(dll.tag)));
            item.set("name", common::json::Value::string(dll.name));
            item.set("dll", common::json::Value::string(dll.dll_name));
            item.set("function",
                     common::json::Value::string(dll.function_name));
            item.set("param_count", json_size(dll.params.vars.size()));
            array.push(std::move(item));
        }
        root.set("dlls", std::move(array));
        ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
        out << common::json::serialize(root, 2) << "\n";
        return 0;
    }
    ec_info_print_page_header(out, EcInfoView::kDlls, page,
                              limit == kEcInfoNoLimit);
    for (std::size_t i = page.offset; i < page.offset + page.returned; ++i) {
        const model::DllCommand& dll = *items[i];
        out << "dll\t" << i << '\t' << hex_u32(dll.tag) << '\t'
            << tsv_field(dll.name) << '\t' << hex_u32(dll.flag) << '\t'
            << hex_u32(dll.return_type) << '\t' << dll.params.vars.size()
            << '\t' << tsv_field(dll.dll_name) << '\t'
            << tsv_field(dll.function_name) << '\n';
    }
    ec_info_print_page_hint(out, page);
    return 0;
}


int ec_info_dll_view(const EcInfoInputs& in, const EcInfoFilter& filter,
                     bool json, std::ostream& out, std::ostream& err) {
    if (in.public_view) {
        std::vector<const model::PublicDll*> items;
        items.reserve(in.surface.dlls.size());
        for (const model::PublicDll& dll : in.surface.dlls) {
            items.push_back(&dll);
        }
        std::stable_sort(items.begin(), items.end(),
                         [](const auto* a, const auto* b) {
                             return a->tag < b->tag;
                         });
        const EcQuery query = ec_parse_query(filter.dll);
        std::vector<std::size_t> matches = ec_match_indices(
            query, items.size(), [&](std::size_t i) { return items[i]->tag; },
            [&](std::size_t i) { return std::string_view(items[i]->name); });
        if (matches.empty()) {
            return ec_info_fail(
                json, out, err, 3, "FILTER_NOT_FOUND",
                "找不到 DLL 命令 \"" + filter.dll +
                    "\"（按 name/tag/0x../index 精确匹配；共 " +
                    std::to_string(items.size()) + " 条）",
                "dll");
        }
        if (matches.size() > 1) {
            return ec_info_fail_ambiguous(
                json, out, err,
                "DLL 命令 \"" + filter.dll + "\" 匹配到 " +
                    std::to_string(matches.size()) + " 个候选；请用 TAG 收窄",
                "dll", matches, items);
        }
        const model::PublicDll& dll = *items[matches.front()];
        if (json) {
            common::json::Value root =
                ec_info_detail_root(in, EcInfoView::kDll, filter);
            common::json::Value item = common::json::Value::object();
            item.set("tag", json_uint(dll.tag));
            item.set("tag_hex",
                     common::json::Value::string(hex_u32(dll.tag)));
            item.set("name", common::json::Value::string(dll.name));
            item.set("dll", common::json::Value::string(dll.dll_name));
            item.set("function",
                     common::json::Value::string(dll.function_name));
            item.set("flag", json_uint(dll.flag));
            item.set("return_type", json_uint(dll.return_type));
            item.set("return_type_hex",
                     common::json::Value::string(hex_u32(dll.return_type)));
            item.set("param_count", json_size(dll.params.size()));
            common::json::Value params = common::json::Value::array();
            params.items().reserve(dll.params.size());
            for (const model::PublicParam& param : dll.params) {
                params.push(ec_info_public_param_detail_json(param));
            }
            item.set("params", std::move(params));
            common::json::Value array = common::json::Value::array();
            array.push(std::move(item));
            root.set("dlls", std::move(array));
            ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
            out << common::json::serialize(root, 2) << "\n";
            return 0;
        }
        out << "ec-info: view=dll tag=" << hex_u32(dll.tag)
            << " name=" << tsv_field(dll.name)
            << " dll=" << tsv_field(dll.dll_name)
            << " function=" << tsv_field(dll.function_name)
            << " flag=" << hex_u32(dll.flag)
            << " return=" << hex_u32(dll.return_type)
            << " params=" << dll.params.size() << "\n";
        for (const model::PublicParam& param : dll.params) {
            out << "  param name=" << tsv_field(param.name)
                << " type=" << hex_u32(param.type_code)
                << " flags=" << param.flags << "\n";
        }
        return 0;
    }

    std::vector<const model::DllCommand*> items;
    items.reserve(in.program.dlls.size());
    for (const model::DllCommand& dll : in.program.dlls) {
        items.push_back(&dll);
    }
    std::stable_sort(items.begin(), items.end(),
                     [](const auto* a, const auto* b) {
                         return a->tag < b->tag;
                     });
    const EcQuery query = ec_parse_query(filter.dll);
    std::vector<std::size_t> matches = ec_match_indices(
        query, items.size(), [&](std::size_t i) { return items[i]->tag; },
        [&](std::size_t i) { return std::string_view(items[i]->name); });
    if (matches.empty()) {
        return ec_info_fail(
            json, out, err, 3, "FILTER_NOT_FOUND",
            "找不到 DLL 命令 \"" + filter.dll +
                "\"（按 name/tag/0x../index 精确匹配；共 " +
                std::to_string(items.size()) + " 条）",
            "dll");
    }
    if (matches.size() > 1) {
        return ec_info_fail_ambiguous(
            json, out, err,
            "DLL 命令 \"" + filter.dll + "\" 匹配到 " +
                std::to_string(matches.size()) + " 个候选；请用 TAG 收窄",
            "dll", matches, items);
    }
    const model::DllCommand& dll = *items[matches.front()];
    if (json) {
        common::json::Value root =
            ec_info_detail_root(in, EcInfoView::kDll, filter);
        common::json::Value item = common::json::Value::object();
        item.set("tag", json_uint(dll.tag));
        item.set("tag_hex", common::json::Value::string(hex_u32(dll.tag)));
        item.set("name", common::json::Value::string(dll.name));
        item.set("dll", common::json::Value::string(dll.dll_name));
        item.set("function",
                 common::json::Value::string(dll.function_name));
        item.set("flag", json_uint(dll.flag));
        item.set("return_type", json_uint(dll.return_type));
        item.set("return_type_hex",
                 common::json::Value::string(hex_u32(dll.return_type)));
        item.set("param_count", json_size(dll.params.vars.size()));
        common::json::Value params = common::json::Value::array();
        params.items().reserve(dll.params.vars.size());
        for (const model::Variable& param : dll.params.vars) {
            params.push(ec_info_variable_json(param, true));
        }
        item.set("params", std::move(params));
        if (!dll.remark.empty()) {
            item.set("remark", common::json::Value::string(dll.remark));
        }
        common::json::Value array = common::json::Value::array();
        array.push(std::move(item));
        root.set("dlls", std::move(array));
        ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
        out << common::json::serialize(root, 2) << "\n";
        return 0;
    }
    out << "ec-info: view=dll tag=" << hex_u32(dll.tag)
        << " name=" << tsv_field(dll.name)
        << " dll=" << tsv_field(dll.dll_name)
        << " function=" << tsv_field(dll.function_name)
        << " flag=" << hex_u32(dll.flag)
        << " return=" << hex_u32(dll.return_type)
        << " params=" << dll.params.vars.size() << "\n";
    for (const model::Variable& param : dll.params.vars) {
        out << "  param name=" << tsv_field(param.name)
            << " type=" << hex_u32(param.type_code)
            << " flags=" << param.flags << "\n";
    }
    return 0;
}


int ec_info_globals_view(const EcInfoInputs& in, const EcInfoFilter& filter,
                         std::size_t limit, std::size_t offset, bool json,
                         std::ostream& out, std::ostream& err) {
    if (in.public_view) {
        std::vector<const model::PublicGlobal*> items;
        items.reserve(in.surface.globals.size());
        for (const model::PublicGlobal& global : in.surface.globals) {
            items.push_back(&global);
        }
        std::stable_sort(items.begin(), items.end(),
                         [](const auto* a, const auto* b) {
                             return a->tag < b->tag;
                         });
        const EcInfoPageState page = ec_info_page(items.size(), offset, limit);
        if (json) {
            common::json::Value root =
                ec_info_directory_root(in, EcInfoView::kGlobals, filter, page);
            common::json::Value array = common::json::Value::array();
            array.items().reserve(page.returned);
            for (std::size_t i = page.offset; i < page.offset + page.returned;
                 ++i) {
                const model::PublicGlobal& global = *items[i];
                common::json::Value item = common::json::Value::object();
                item.set("tag", json_uint(global.tag));
                item.set("tag_hex",
                         common::json::Value::string(hex_u32(global.tag)));
                item.set("name", common::json::Value::string(global.name));
                item.set("type", json_uint(global.type_code));
                item.set("type_hex",
                         common::json::Value::string(hex_u32(global.type_code)));
                item.set("flags", json_uint(global.flags));
                array.push(std::move(item));
            }
            root.set("globals", std::move(array));
            ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
            out << common::json::serialize(root, 2) << "\n";
            return 0;
        }
        ec_info_print_page_header(out, EcInfoView::kGlobals, page,
                                  limit == kEcInfoNoLimit);
        for (std::size_t i = page.offset; i < page.offset + page.returned;
             ++i) {
            const model::PublicGlobal& global = *items[i];
            out << "global\t" << i << '\t' << hex_u32(global.tag) << '\t'
                << tsv_field(global.name) << '\t'
                << hex_u32(global.type_code) << '\t'
                << hex_u32(global.flags) << '\n';
        }
        ec_info_print_page_hint(out, page);
        return 0;
    }

    std::vector<const model::GlobalVar*> items;
    items.reserve(in.program.globals.size());
    for (const model::GlobalVar& global : in.program.globals) {
        items.push_back(&global);
    }
    std::stable_sort(items.begin(), items.end(),
                     [](const auto* a, const auto* b) {
                         return a->tag < b->tag;
                     });
    const EcInfoPageState page = ec_info_page(items.size(), offset, limit);
    if (json) {
        common::json::Value root =
            ec_info_directory_root(in, EcInfoView::kGlobals, filter, page);
        common::json::Value array = common::json::Value::array();
        array.items().reserve(page.returned);
        for (std::size_t i = page.offset; i < page.offset + page.returned;
             ++i) {
            const model::GlobalVar& global = *items[i];
            common::json::Value item = common::json::Value::object();
            item.set("tag", json_uint(global.tag));
            item.set("tag_hex",
                     common::json::Value::string(hex_u32(global.tag)));
            item.set("name", common::json::Value::string(global.name));
            item.set("type", json_uint(global.type_code));
            item.set("type_hex",
                     common::json::Value::string(hex_u32(global.type_code)));
            item.set("flags", json_uint(global.flags));
            array.push(std::move(item));
        }
        root.set("globals", std::move(array));
        ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
        out << common::json::serialize(root, 2) << "\n";
        return 0;
    }
    ec_info_print_page_header(out, EcInfoView::kGlobals, page,
                              limit == kEcInfoNoLimit);
    for (std::size_t i = page.offset; i < page.offset + page.returned; ++i) {
        const model::GlobalVar& global = *items[i];
        out << "global\t" << i << '\t' << hex_u32(global.tag) << '\t'
            << tsv_field(global.name) << '\t'
            << hex_u32(global.type_code) << '\t'
            << hex_u32(global.flags) << '\n';
    }
    ec_info_print_page_hint(out, page);
    return 0;
}


int ec_info_global_view(const EcInfoInputs& in, const EcInfoFilter& filter,
                        bool json, std::ostream& out, std::ostream& err) {
    if (in.public_view) {
        std::vector<const model::PublicGlobal*> items;
        items.reserve(in.surface.globals.size());
        for (const model::PublicGlobal& global : in.surface.globals) {
            items.push_back(&global);
        }
        std::stable_sort(items.begin(), items.end(),
                         [](const auto* a, const auto* b) {
                             return a->tag < b->tag;
                         });
        const EcQuery query = ec_parse_query(filter.global);
        std::vector<std::size_t> matches = ec_match_indices(
            query, items.size(), [&](std::size_t i) { return items[i]->tag; },
            [&](std::size_t i) { return std::string_view(items[i]->name); });
        if (matches.empty()) {
            return ec_info_fail(
                json, out, err, 3, "FILTER_NOT_FOUND",
                "找不到全局变量 \"" + filter.global +
                    "\"（按 name/tag/0x../index 精确匹配；共 " +
                    std::to_string(items.size()) + " 个）",
                "global");
        }
        if (matches.size() > 1) {
            return ec_info_fail_ambiguous(
                json, out, err,
                "全局变量 \"" + filter.global + "\" 匹配到 " +
                    std::to_string(matches.size()) + " 个候选；请用 TAG 收窄",
                "global", matches, items);
        }
        const model::PublicGlobal& global = *items[matches.front()];
        if (json) {
            common::json::Value root =
                ec_info_detail_root(in, EcInfoView::kGlobal, filter);
            common::json::Value item = common::json::Value::object();
            item.set("tag", json_uint(global.tag));
            item.set("tag_hex",
                     common::json::Value::string(hex_u32(global.tag)));
            item.set("name", common::json::Value::string(global.name));
            item.set("type", json_uint(global.type_code));
            item.set("type_hex",
                     common::json::Value::string(hex_u32(global.type_code)));
            item.set("flags", json_uint(global.flags));
            common::json::Value array = common::json::Value::array();
            array.push(std::move(item));
            root.set("globals", std::move(array));
            ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
            out << common::json::serialize(root, 2) << "\n";
            return 0;
        }
        out << "ec-info: view=global tag=" << hex_u32(global.tag)
            << " name=" << tsv_field(global.name)
            << " type=" << hex_u32(global.type_code)
            << " flags=" << hex_u32(global.flags) << "\n";
        return 0;
    }

    std::vector<const model::GlobalVar*> items;
    items.reserve(in.program.globals.size());
    for (const model::GlobalVar& global : in.program.globals) {
        items.push_back(&global);
    }
    std::stable_sort(items.begin(), items.end(),
                     [](const auto* a, const auto* b) {
                         return a->tag < b->tag;
                     });
    const EcQuery query = ec_parse_query(filter.global);
    std::vector<std::size_t> matches = ec_match_indices(
        query, items.size(), [&](std::size_t i) { return items[i]->tag; },
        [&](std::size_t i) { return std::string_view(items[i]->name); });
    if (matches.empty()) {
        return ec_info_fail(
            json, out, err, 3, "FILTER_NOT_FOUND",
            "找不到全局变量 \"" + filter.global +
                "\"（按 name/tag/0x../index 精确匹配；共 " +
                std::to_string(items.size()) + " 个）",
            "global");
    }
    if (matches.size() > 1) {
        return ec_info_fail_ambiguous(
            json, out, err,
            "全局变量 \"" + filter.global + "\" 匹配到 " +
                std::to_string(matches.size()) + " 个候选；请用 TAG 收窄",
            "global", matches, items);
    }
    const model::GlobalVar& global = *items[matches.front()];
    if (json) {
        common::json::Value root =
            ec_info_detail_root(in, EcInfoView::kGlobal, filter);
        common::json::Value item = common::json::Value::object();
        item.set("tag", json_uint(global.tag));
        item.set("tag_hex", common::json::Value::string(hex_u32(global.tag)));
        item.set("name", common::json::Value::string(global.name));
        item.set("type", json_uint(global.type_code));
        item.set("type_hex",
                 common::json::Value::string(hex_u32(global.type_code)));
        item.set("flags", json_uint(global.flags));
        item.set("dims", json_uint(global.dims));
        if (!global.dim_lengths.empty()) {
            common::json::Value lengths = common::json::Value::array();
            lengths.items().reserve(global.dim_lengths.size());
            for (const std::uint32_t length : global.dim_lengths) {
                lengths.push(json_uint(length));
            }
            item.set("dim_lengths", std::move(lengths));
        }
        if (!global.remark.empty()) {
            item.set("remark", common::json::Value::string(global.remark));
        }
        common::json::Value array = common::json::Value::array();
        array.push(std::move(item));
        root.set("globals", std::move(array));
        ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
        out << common::json::serialize(root, 2) << "\n";
        return 0;
    }
    out << "ec-info: view=global tag=" << hex_u32(global.tag)
        << " name=" << tsv_field(global.name)
        << " type=" << hex_u32(global.type_code)
        << " flags=" << hex_u32(global.flags) << "\n";
    if (!global.remark.empty()) {
        out << "  remark=" << tsv_field(global.remark) << "\n";
    }
    return 0;
}


int ec_info_windows_view(const EcInfoInputs& in, const EcInfoFilter& filter,
                         std::size_t limit, std::size_t offset, bool json,
                         std::ostream& out, std::ostream& err) {
    if (in.public_view) {
        return ec_info_fail(json, out, err, 3, "WINDOWS_PRIVATE",
                            "EC 模块不公开窗口资源；请在模块工程内部查看",
                            "windows");
    }
    if (!in.windows_valid) {
        return ec_info_fail(json, out, err, 3, "FILE_ERROR",
                            in.path + ": 资源段 0x400 窗口解析失败", "windows");
    }
    static const std::vector<model::WindowModel> kEmptyWindows;
    const std::vector<model::WindowModel>& windows =
        in.window_set.has_value() ? in.window_set->windows : kEmptyWindows;
    const EcInfoPageState page = ec_info_page(windows.size(), offset, limit);
    if (json) {
        common::json::Value root =
            ec_info_directory_root(in, EcInfoView::kWindows, filter, page);
        common::json::Value array = common::json::Value::array();
        array.items().reserve(page.returned);
        for (std::size_t i = page.offset; i < page.offset + page.returned;
             ++i) {
            array.push(ec_info_window_summary_json(windows[i], i));
        }
        root.set("windows", std::move(array));
        ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
        out << common::json::serialize(root, 2) << "\n";
        return 0;
    }
    ec_info_print_page_header(out, EcInfoView::kWindows, page,
                              limit == kEcInfoNoLimit);
    for (std::size_t i = page.offset; i < page.offset + page.returned; ++i) {
        const model::WindowModel& window = windows[i];
        out << "window\t" << i << '\t' << hex_u32(window.self_tag) << '\t'
            << tsv_field(window.name) << '\t' << hex_u32(window.asm_tag)
            << "\tcontrols=" << window.controls.size()
            << "\tmenus=" << window.menus.size()
            << "\ttotal=" << window.total << '\n';
    }
    ec_info_print_page_hint(out, page);
    return 0;
}


int ec_info_window_view(const EcInfoInputs& in, const EcInfoFilter& filter,
                        bool json, std::ostream& out, std::ostream& err) {
    if (in.public_view) {
        return ec_info_fail(json, out, err, 3, "WINDOWS_PRIVATE",
                            "EC 模块不公开窗口资源；请在模块工程内部查看",
                            "window");
    }
    if (!in.windows_valid) {
        return ec_info_fail(json, out, err, 3, "FILE_ERROR",
                            in.path + ": 资源段 0x400 窗口解析失败", "window");
    }
    static const std::vector<model::WindowModel> kEmptyWindows;
    const std::vector<model::WindowModel>& windows =
        in.window_set.has_value() ? in.window_set->windows : kEmptyWindows;
    const EcQuery query = ec_parse_query(filter.window);
    std::vector<std::size_t> matches;
    if (query.kind != EcQueryKind::kName) {
        for (std::size_t i = 0; i < windows.size(); ++i) {
            if (windows[i].self_tag == query.value ||
                windows[i].asm_tag == query.value) {
                matches.push_back(i);
            }
        }
        if (matches.empty() && query.kind == EcQueryKind::kDecimal &&
            query.value < windows.size()) {
            matches.push_back(query.value);
        }
    } else {
        for (std::size_t i = 0; i < windows.size(); ++i) {
            if (windows[i].name == query.text) matches.push_back(i);
        }
    }
    if (matches.empty()) {
        return ec_info_fail(
            json, out, err, 3, "FILTER_NOT_FOUND",
            "找不到窗口 \"" + filter.window +
                "\"（按 name/index/tag 精确匹配；共 " +
                std::to_string(windows.size()) + " 个窗口）",
            "window");
    }
    if (matches.size() > 1) {
        common::json::Value candidates = common::json::Value::array();
        for (std::size_t i = 0; i < matches.size() && i < 20; ++i) {
            common::json::Value item = common::json::Value::object();
            item.set("index", json_size(matches[i]));
            item.set("tag", json_uint(windows[matches[i]].self_tag));
            item.set("name",
                     common::json::Value::string(windows[matches[i]].name));
            candidates.push(std::move(item));
        }
        return ec_info_fail(json, out, err, 3, "AMBIGUOUS_MATCH",
                            "窗口 \"" + filter.window + "\" 匹配到 " +
                                std::to_string(matches.size()) +
                                " 个候选；请用 index 收窄",
                            "window", &candidates);
    }
    const std::size_t index = matches.front();
    const model::WindowModel& window = windows[index];
    if (json) {
        common::json::Value root =
            ec_info_detail_root(in, EcInfoView::kWindow, filter);
        common::json::Value array = common::json::Value::array();
        array.push(ec_info_window_detail_json(window, index));
        root.set("windows", std::move(array));
        ec_info_add_diagnostics(root, in, kEcInfoDiagnosticCap);
        out << common::json::serialize(root, 2) << "\n";
        return 0;
    }
    out << "ec-info: view=window index=" << index
        << " tag=" << hex_u32(window.self_tag)
        << " asm_tag=" << hex_u32(window.asm_tag)
        << " name=" << tsv_field(window.name)
        << " controls=" << window.controls.size()
        << " menus=" << window.menus.size()
        << " total=" << window.total << "\n";
    for (const model::EntryEvent& event : window.events) {
        out << "  event\t" << event.event_id << '\t'
            << hex_u32(event.method_tag) << '\t'
            << tsv_field(event.method_name) << '\n';
    }
    for (const model::Control& control : window.controls) {
        out << "  control\t" << hex_u32(control.tag) << '\t'
            << hex_u32(control.type_code) << '\t'
            << tsv_field(control.name) << "\tx=" << control.x
            << "\ty=" << control.y << "\tw=" << control.w
            << "\th=" << control.h << '\n';
        for (const model::EntryEvent& event : control.events) {
            out << "    event\t" << event.event_id << '\t'
                << hex_u32(event.method_tag) << '\t'
                << tsv_field(event.method_name) << '\n';
        }
    }
    for (const model::Menu& menu : window.menus) {
        out << "  menu\t" << hex_u32(menu.tag) << '\t'
            << hex_u32(menu.type_code) << '\t' << tsv_field(menu.name)
            << "\ttext=" << tsv_field(menu.text)
            << "\tlevel=" << menu.level << '\n';
        for (const model::EntryEvent& event : menu.events) {
            out << "    event\t" << event.event_id << '\t'
                << hex_u32(event.method_tag) << '\t'
                << tsv_field(event.method_name) << '\n';
        }
    }
    return 0;
}


void ec_info_print_summary_text(std::ostream& out, const EcInfoInputs& in) {
    const auto& file_data = in.parsed.file_data();
    out << "ec-info: file=" << in.path << " bytes=" << file_data.size()
        << " head0=" << hex_u32(in.program.head0) << " program_type=";
    if (in.has_program_type) {
        out << in.program_type;
    } else {
        out << "null";
    }
    out << "\n";

    if (in.public_view) {
        std::size_t class_methods = 0;
        for (const model::PublicClass& cls : in.surface.classes) {
            class_methods += cls.methods.size();
        }
        out << "ec-info: visibility=public classes="
            << in.surface.classes.size()
            << " methods=" << in.surface.methods.size()
            << " class_methods=" << class_methods
            << " callables=" << in.surface.methods.size() + class_methods
            << " constants=" << in.surface.constants.size()
            << " resources=" << in.surface.resources.size()
            << " globals=" << in.surface.globals.size()
            << " dlls=" << in.surface.dlls.size()
            << " types=" << in.surface.types.size()
            << " windows=private diagnostics=" << in.diagnostics.size()
            << "\n";
        const std::size_t count = std::min(in.surface.classes.size(),
                                           kEcInfoSummaryListCap);
        for (std::size_t i = 0; i < count; ++i) {
            const model::PublicClass& cls = in.surface.classes[i];
            out << "class\t" << hex_u32(cls.tag) << '\t'
                << tsv_field(cls.name) << '\t' << cls.methods.size() << '\n';
        }
        if (in.surface.classes.size() > count) {
            out << "ec-info: hint=还有 "
                << in.surface.classes.size() - count
                << " 个类；用 --classes 查看\n";
        }
        return;
    }

    out << "ec-info: visibility="
        << (in.internal_view ? "internal" : "project")
        << " libraries=" << in.program.support_libs.size()
        << " assemblies=" << in.program.assemblies.size()
        << " methods=" << in.program.methods.size()
        << " types=" << in.program.types.size()
        << " dlls=" << in.program.dlls.size()
        << " globals=" << in.program.globals.size()
        << " constants="
        << (in.resource.has_value() ? in.resource->constants.size() : 0)
        << " modules=" << in.module_info.modules.modules.size()
        << " modules2=" << in.module_info.modules2.modules.size()
        << " public_actions=" << in.module_info.public_actions.size()
        << " windows=" << in.window_count
        << " controls=" << in.control_count
        << " menus=" << in.menu_count
        << " diagnostics=" << in.diagnostics.size() << "\n";
    for (std::size_t i = 0; i < in.program.support_libs.size(); ++i) {
        const model::SupportLib& library = in.program.support_libs[i];
        out << "lib\t" << i << '\t' << tsv_field(library.short_name)
            << '\t' << tsv_field(library.guid) << '\t'
            << tsv_field(library.major) << '\t' << tsv_field(library.minor)
            << '\t' << library.command_count_limit << '\t'
            << library.object_ref_limit << '\t'
            << library.constant_ref_limit << '\n';
    }
    std::size_t named_total = 0;
    for (const model::Assembly& assembly : in.program.assemblies) {
        if (!assembly.name.empty()) ++named_total;
    }
    const std::size_t count =
        std::min(named_total, kEcInfoSummaryListCap);
    std::size_t written = 0;
    for (const model::Assembly& assembly : in.program.assemblies) {
        if (written >= count) break;
        if (assembly.name.empty()) continue;
        out << "assembly\t" << hex_u32(assembly.tag) << '\t'
            << tsv_field(assembly.name) << '\t' << hex_u32(assembly.attr)
            << '\t' << hex_u32(assembly.base) << '\t'
            << assembly.members.vars.size() << '\t'
            << assembly.method_tags.size() << '\n';
        ++written;
    }
    if (named_total > count) {
        out << "ec-info: hint=还有 " << named_total - count
            << " 个命名程序集；用 --assemblies 查看\n";
    }
}


class EcInfoCountingStreambuf : public std::streambuf {
  public:
    explicit EcInfoCountingStreambuf(std::streambuf* target)
        : target_(target) {}

    std::size_t count() const { return count_; }

  protected:
    int_type overflow(int_type ch) override {
        if (traits_type::eq_int_type(ch, traits_type::eof())) {
            return traits_type::not_eof(ch);
        }
        const char byte = traits_type::to_char_type(ch);
        if (target_->sputc(byte) == traits_type::eof()) {
            return traits_type::eof();
        }
        ++count_;
        return ch;
    }

    std::streamsize xsputn(const char* data, std::streamsize size) override {
        const std::streamsize written = target_->sputn(data, size);
        if (written > 0) count_ += static_cast<std::size_t>(written);
        return written;
    }

    int sync() override { return target_->pubsync(); }

  private:
    std::streambuf* target_ = nullptr;
    std::size_t count_ = 0;
};


void ec_info_print_all_hint(std::ostream& err, std::size_t bytes) {
    const std::size_t tokens = bytes / 4;
    err << kProgramName << ": ec-info: --all 输出 " << bytes
        << " 字节（约 " << tokens
        << " tokens，AI 慎用；优先 --methods --search）\n";
}


int ec_info_command(CommandContext& context) {
    constexpr std::string_view kUsage =
        "用法: ecxx ec-info <file.ec|file.e> [--json] [--internal] [--verbose]\n"
        "      默认概要；按需展开：\n"
        "        --summary | --all（全量，体积大）\n"
        "        --classes | --class <name|tag|index>\n"
        "        --assemblies | --assembly <name|tag|index>\n"
        "        --methods [--owner <name|tag|index>] [--search <子串>]\n"
        "                  [--limit <n|all>] [--offset <n>]\n"
        "        --method <name|tag|index>\n"
        "        --types | --type <name|tag|index>\n"
        "        --constants | --constant <name|tag|index>\n"
        "        --dlls | --dll <name|tag|index>\n"
        "        --globals | --global <name|tag|index>\n"
        "        --windows | --window <name|index>\n"
        "        --legacy-full（或 ECXX_EC_INFO_LEGACY=1）逐字节旧行为\n";

    bool json_output = false;
    for (const std::string_view argument : context.args) {
        if (argument == "--help" || argument == "-h") {
            context.out << kUsage;
            return 0;
        }
        if (argument == "--json") json_output = true;
    }

    const auto fail = [&](int rc, std::string code, std::string message,
                          const common::json::Value* candidates = nullptr)
        -> int {
        return ec_info_fail(json_output, context.out, context.err, rc,
                            std::move(code), std::move(message), {},
                            candidates);
    };

    bool internal_view = false;
    bool verbose = false;
    bool legacy_full = false;
    EcInfoView view = EcInfoView::kSummary;
    bool view_explicit = false;
    EcInfoFilter filter;
    std::size_t limit = kEcInfoDefaultLimit;
    bool limit_set = false;
    std::size_t offset = 0;
    bool offset_set = false;
    std::string path;

    const auto set_view = [&](EcInfoView selected, std::string_view option)
        -> int {
        if (view_explicit) {
            return fail(2, "BAD_ARGUMENTS",
                        "选项冲突: " + std::string(option) +
                            "（一次只能选择一种视图）");
        }
        view = selected;
        view_explicit = true;
        return 0;
    };

    const auto parse_limit = [](std::string_view text,
                                std::size_t& value) -> bool {
        if (text == "all" || text == "0") {
            value = kEcInfoNoLimit;
            return true;
        }
        if (text.empty()) return false;
        std::size_t result = 0;
        for (const char ch : text) {
            if (ch < '0' || ch > '9') return false;
            result = result * 10 + static_cast<unsigned>(ch - '0');
        }
        value = result;
        return true;
    };

    const auto parse_offset = [](std::string_view text,
                                 std::size_t& value) -> bool {
        if (text.empty()) return false;
        std::size_t result = 0;
        for (const char ch : text) {
            if (ch < '0' || ch > '9') return false;
            result = result * 10 + static_cast<unsigned>(ch - '0');
        }
        value = result;
        return true;
    };

    for (std::size_t i = 0; i < context.args.size(); ++i) {
        const std::string_view argument = context.args[i];
        if (argument == "--json") {
            continue;
        }
        if (argument == "--verbose") {
            verbose = true;
        } else if (argument == "--internal") {
            internal_view = true;
        } else if (argument == "--legacy-full") {
            legacy_full = true;
        } else if (argument == "--summary") {
            if (const int rc = set_view(EcInfoView::kSummary, argument); rc) {
                return rc;
            }
        } else if (argument == "--all") {
            if (const int rc = set_view(EcInfoView::kAll, argument); rc) {
                return rc;
            }
        } else if (argument == "--classes") {
            if (const int rc = set_view(EcInfoView::kClasses, argument); rc) {
                return rc;
            }
        } else if (argument == "--assemblies") {
            if (const int rc =
                    set_view(EcInfoView::kAssemblies, argument);
                rc) {
                return rc;
            }
        } else if (argument == "--methods") {
            if (const int rc = set_view(EcInfoView::kMethods, argument); rc) {
                return rc;
            }
        } else if (argument == "--types") {
            if (const int rc = set_view(EcInfoView::kTypes, argument); rc) {
                return rc;
            }
        } else if (argument == "--constants") {
            if (const int rc = set_view(EcInfoView::kConstants, argument);
                rc) {
                return rc;
            }
        } else if (argument == "--dlls") {
            if (const int rc = set_view(EcInfoView::kDlls, argument); rc) {
                return rc;
            }
        } else if (argument == "--globals") {
            if (const int rc = set_view(EcInfoView::kGlobals, argument); rc) {
                return rc;
            }
        } else if (argument == "--windows") {
            if (const int rc = set_view(EcInfoView::kWindows, argument); rc) {
                return rc;
            }
        } else if (argument == "--class" || argument == "--assembly" ||
                   argument == "--method" || argument == "--type" ||
                   argument == "--constant" || argument == "--dll" ||
                   argument == "--global" || argument == "--window" ||
                   argument == "--limit" || argument == "--offset" ||
                   argument == "--search" || argument == "--owner") {
            if (i + 1 >= context.args.size()) {
                return fail(2, "BAD_ARGUMENTS",
                            std::string(argument) + " 缺少取值");
            }
            const std::string value(context.args[++i]);
            if (argument == "--class") {
                filter.cls = value;
                if (const int rc = set_view(EcInfoView::kClass, argument); rc) {
                    return rc;
                }
            } else if (argument == "--assembly") {
                filter.assembly = value;
                if (const int rc =
                        set_view(EcInfoView::kAssembly, argument);
                    rc) {
                    return rc;
                }
            } else if (argument == "--method") {
                filter.method = value;
                if (const int rc = set_view(EcInfoView::kMethod, argument);
                    rc) {
                    return rc;
                }
            } else if (argument == "--type") {
                filter.type = value;
                if (const int rc = set_view(EcInfoView::kType, argument); rc) {
                    return rc;
                }
            } else if (argument == "--constant") {
                filter.constant = value;
                if (const int rc =
                        set_view(EcInfoView::kConstant, argument);
                    rc) {
                    return rc;
                }
            } else if (argument == "--dll") {
                filter.dll = value;
                if (const int rc = set_view(EcInfoView::kDll, argument); rc) {
                    return rc;
                }
            } else if (argument == "--global") {
                filter.global = value;
                if (const int rc = set_view(EcInfoView::kGlobal, argument);
                    rc) {
                    return rc;
                }
            } else if (argument == "--window") {
                filter.window = value;
                if (const int rc = set_view(EcInfoView::kWindow, argument);
                    rc) {
                    return rc;
                }
            } else if (argument == "--limit") {
                if (!parse_limit(value, limit)) {
                    return fail(2, "BAD_ARGUMENTS",
                                "--limit 需要非负整数或 all");
                }
                limit_set = true;
            } else if (argument == "--offset") {
                if (!parse_offset(value, offset)) {
                    return fail(2, "BAD_ARGUMENTS",
                                "--offset 需要非负整数");
                }
                offset_set = true;
            } else if (argument == "--search") {
                filter.search = value;
            } else {
                filter.owner = value;
            }
        } else if (!argument.empty() && argument.front() == '-') {
            return fail(2, "BAD_ARGUMENTS",
                        "未知选项: " + std::string(argument));
        } else if (path.empty()) {
            path = std::string(argument);
        } else {
            return fail(2, "BAD_ARGUMENTS",
                        "多余参数: " + std::string(argument));
        }
    }
    if (path.empty()) {
        return fail(2, "BAD_ARGUMENTS", std::string(kUsage));
    }

    const char* legacy_env = std::getenv("ECXX_EC_INFO_LEGACY");
    const bool legacy_mode =
        legacy_full ||
        (legacy_env != nullptr && *legacy_env != '\0' &&
         std::strcmp(legacy_env, "0") != 0);
    bool compat_full = false;
    if (!legacy_mode && !view_explicit) {
        if (verbose || internal_view) {
            view = EcInfoView::kAll;
            compat_full = true;
        } else {
            view = EcInfoView::kSummary;
        }
    }
    if (legacy_mode) view = EcInfoView::kAll;

    if (!legacy_mode) {
        if ((!filter.owner.empty() || !filter.search.empty()) &&
            view != EcInfoView::kMethods) {
            return fail(2, "BAD_ARGUMENTS",
                        "--owner/--search 只能与 --methods 一起使用");
        }
        if ((limit_set || offset_set) && !ec_info_is_directory(view)) {
            return fail(2, "BAD_ARGUMENTS",
                        "--limit/--offset 只能与目录视图一起使用");
        }
    }

    EcInfoInputs in;
    std::string error;
    if (!ec_info_load(path, internal_view, verbose, in, error)) {
        return fail(3, "FILE_ERROR", std::move(error));
    }

    if (!json_output) {
        const std::size_t cap =
            (legacy_mode || compat_full) ? 0 : kEcInfoDiagnosticCap;
        const std::size_t count =
            cap == 0 || cap >= in.diagnostics.size() ? in.diagnostics.size()
                                                     : cap;
        for (std::size_t i = 0; i < count; ++i) {
            context.err << kProgramName << ": ec-info: "
                        << in.diagnostics[i].first << ": "
                        << in.diagnostics[i].second << "\n";
        }
        if (count < in.diagnostics.size()) {
            context.err << kProgramName << ": ec-info: diagnostic_count="
                        << in.diagnostics.size()
                        << "（完整列表用 --all）\n";
        }
    }

    if (view == EcInfoView::kAll) {
        const bool old_exact = legacy_mode || compat_full;
        if (json_output) {
            const common::json::Value root =
                ec_info_all_json(in, !old_exact);
            const std::string serialized =
                common::json::serialize(root, 2);
            context.out << serialized << "\n";
            if (!old_exact) {
                ec_info_print_all_hint(context.err, serialized.size() + 1);
            }
        } else {
            EcInfoCountingStreambuf counted(context.out.rdbuf());
            std::ostream sink(&counted);
            ec_info_all_text(sink, in);
            sink.flush();
            if (!old_exact) {
                ec_info_print_all_hint(context.err, counted.count());
            }
        }
        return 0;
    }

    switch (view) {
        case EcInfoView::kSummary:
            if (json_output) {
                context.out << common::json::serialize(
                                   ec_info_summary_json(in), 2)
                            << "\n";
            } else {
                ec_info_print_summary_text(context.out, in);
            }
            return 0;
        case EcInfoView::kClasses:
            return ec_info_classes_view(in, filter, limit, offset, json_output,
                                        context.out, context.err);
        case EcInfoView::kClass:
            return ec_info_class_view(in, filter, json_output, context.out,
                                      context.err);
        case EcInfoView::kAssemblies:
            return ec_info_assemblies_view(in, filter, limit, offset,
                                           json_output, context.out,
                                           context.err);
        case EcInfoView::kAssembly:
            return ec_info_assembly_view(in, filter, json_output, context.out,
                                         context.err);
        case EcInfoView::kMethods:
            return ec_info_methods_view(in, filter, limit, offset, json_output,
                                        context.out, context.err);
        case EcInfoView::kMethod:
            return ec_info_method_view(in, filter, json_output, context.out,
                                       context.err);
        case EcInfoView::kTypes:
            return ec_info_types_view(in, filter, limit, offset, json_output,
                                      context.out, context.err);
        case EcInfoView::kType:
            return ec_info_type_view(in, filter, json_output, context.out,
                                     context.err);
        case EcInfoView::kConstants:
            return ec_info_constants_view(in, filter, limit, offset,
                                          json_output, context.out,
                                          context.err);
        case EcInfoView::kConstant:
            return ec_info_constant_view(in, filter, json_output, context.out,
                                         context.err);
        case EcInfoView::kDlls:
            return ec_info_dlls_view(in, filter, limit, offset, json_output,
                                     context.out, context.err);
        case EcInfoView::kDll:
            return ec_info_dll_view(in, filter, json_output, context.out,
                                    context.err);
        case EcInfoView::kGlobals:
            return ec_info_globals_view(in, filter, limit, offset, json_output,
                                        context.out, context.err);
        case EcInfoView::kGlobal:
            return ec_info_global_view(in, filter, json_output, context.out,
                                       context.err);
        case EcInfoView::kWindows:
            return ec_info_windows_view(in, filter, limit, offset, json_output,
                                        context.out, context.err);
        case EcInfoView::kWindow:
            return ec_info_window_view(in, filter, json_output, context.out,
                                       context.err);
        case EcInfoView::kAll:
            break;
    }
    return 0;
}




int link_probe_command(CommandContext& context) {
    bool keep_temp = false;
    std::string_view output;
    for (const std::string_view argument : context.args) {
        if (argument == "--keep-temp") {
            keep_temp = true;
        } else if (!argument.empty() && argument.front() == '-') {
            context.err << kProgramName << ": link-probe: 未知选项: "
                        << argument << "\n用法: " << kProgramName
                        << " link-probe <out.exe> [--keep-temp]\n";
            return 2;
        } else if (output.empty()) {
            output = argument;
        } else {
            context.err << "用法: " << kProgramName
                        << " link-probe <out.exe> [--keep-temp]\n";
            return 2;
        }
    }
    if (output.empty()) {
        context.err << "用法: " << kProgramName
                    << " link-probe <out.exe> [--keep-temp]\n";
        return 2;
    }

    const std::string exe_path = absolute_path(output);
    std::string output_directory;
    if (auto status = ensure_parent_directory(exe_path, output_directory);
        !status.ok()) {
        context.err << kProgramName << ": link-probe: " << status.to_string()
                    << "\n";
        return 5;
    }

    auto generated = codegen::emit_minimal_object();
    if (!generated.ok()) {
        context.err << kProgramName << ": link-probe: 生成 OBJ 失败: "
                    << generated.status().to_string() << "\n";
        return 3;
    }

    const std::string temp = unique_temp_directory();
    if (temp.empty()) {
        context.err << kProgramName << ": link-probe: 无法创建临时目录\n";
        return 3;
    }
    const std::string object_path = common::path_join(temp, "app.obj");
    const std::string log_path = common::path_join(temp, "link.log");

    if (auto status = common::write_all(object_path, generated.value().object);
        !status.ok()) {
        context.err << kProgramName << ": link-probe: 写入 OBJ 失败: "
                    << status.to_string() << "\n";
        (void)common::remove_file(object_path);
        remove_temp_directory(temp);
        return 3;
    }

    link::LinkRequest request;
    request.object_path = object_path;
    request.output_path = exe_path;
    request.log_path = log_path;
    const link::LinkResult result = link::link_object(request);

    context.out << "link-probe: obj=" << object_path << "\n";
    context.out << "link-probe: exe=" << exe_path << "\n";
    context.out << "link-probe: link_exit=" << result.exit_code
                << " unresolved=" << result.unresolved_symbols << " elapsed="
                << std::fixed << std::setprecision(3) << result.elapsed_ms
                << "ms\n";
    context.out << "link-probe: command=" << result.command_line << "\n";
    if (keep_temp) {
        context.out << "link-probe: temp=" << temp << "\n";
    }

    const bool failed = !result.started || result.exit_code != 0;
    if (failed) {
        if (!result.output.empty()) {
            context.err << "link-probe: 最后 20 行链接输出:\n"
                        << last_lines(result.output, 20) << "\n";
        }
    }

    if (!keep_temp) {
        (void)common::remove_file(object_path);
        (void)common::remove_file(log_path);
        remove_temp_directory(temp);
    }
    return failed ? 5 : 0;
}


std::string format_bytes(std::size_t bytes) {
    std::ostringstream stream;
    stream << std::fixed << std::setprecision(1)
           << (static_cast<double>(bytes) / (1024.0 * 1024.0)) << "MB";
    return stream.str();
}


void print_ast_stats(const ast::Program& program, const ast::Stats& stats,
                     std::string_view path, double container_ms, double model_ms,
                     double parse_ms, bool detailed, std::ostream& out) {
    out << "ast: file=" << path << " methods=" << stats.methods
        << " semantic=" << stats.semantic_methods << " nodes=" << stats.nodes
        << " r6_nodes=" << stats.r6_nodes
        << " roots=" << stats.root_blocks
        << " members=" << stats.member_nodes
        << " stmts=" << stats.stmts << " exprs=" << stats.exprs
        << " refs=" << stats.refs << " unbound=" << stats.unbound_refs
        << " unknown=" << stats.unknown << " diagnostics=" << stats.diagnostics
        << " blocks=" << stats.blocks << " code=" << stats.code_bytes << "B"
        << " parse=" << std::fixed << std::setprecision(3) << parse_ms << "ms\n";
    std::string registry;
    for (std::size_t i = 0; i < 5; ++i) {
        if (i != 0) registry += " ";
        registry += "seg" + std::to_string(i) + "=" +
                    std::to_string(stats.seg_consumed[i]) + "/" +
                    std::to_string(stats.seg_entries[i]);
    }
    out << "ast: registry " << registry << "\n";
    if (!detailed) return;
    out << "ast: assemblies=" << stats.assemblies
        << " types=" << program.types.size() << " dlls=" << program.dlls.size()
        << " consts=" << program.consts.size()
        << " windows=" << program.windows.size()
        << " globals=" << program.globals.count
        << " vars=" << program.vars.size() << "\n";
    out << "ast: timing container=" << container_ms << "ms model=" << model_ms
        << "ms parse_e=" << parse_ms << "ms arena=" << format_bytes(stats.arena_bytes)
        << "\n";
    if (!program.diagnostics.empty()) {
        out << "ast: diagnostics (first 20):\n";
        const std::size_t count =
            program.diagnostics.size() < 20 ? program.diagnostics.size() : 20;
        for (std::size_t i = 0; i < count; ++i) {
            const ast::Diagnostic& diagnostic = program.diagnostics[i];
            out << "  seg" << static_cast<unsigned>(diagnostic.segment)
                << " @" << diagnostic.offset << " method=" << diagnostic.method
                << " " << diagnostic.message << "\n";
        }
    }
}


bool parse_tag_argument(std::string_view text, std::uint32_t& value) {
    if (text.empty()) return false;
    const std::string copy(text);
    char* end = nullptr;
    const unsigned long long parsed = std::strtoull(copy.c_str(), &end, 0);
    if (end == copy.c_str() || end == nullptr || *end != '\0') return false;
    if (parsed > 0xFFFFFFFFull) return false;
    value = static_cast<std::uint32_t>(parsed);
    return true;
}


constexpr std::string_view kAstUsage =
    "ecxx ast <file.e> [--stats] [--format=tree|dot|json] [--tag 0x..] "
    "[--assembly NAME --method NAME]\n"
    "       ecxx ast <file.e> --emit=e|txt|obj --output PATH\n";


int ast_command(CommandContext& context) {
    bool stats_flag = false;
    bool has_format = false;
    std::string format = "tree";
    bool has_tag = false;
    std::uint32_t tag = 0;
    std::string assembly_name;
    std::string method_name;
    std::string path;
    std::string emit;
    std::string output_path;

    for (std::size_t i = 0; i < context.args.size(); ++i) {
        const std::string_view argument = context.args[i];
        if (argument == "--stats") {
            stats_flag = true;
        } else if (argument.rfind("--format=", 0) == 0) {
            format = std::string(argument.substr(9));
            has_format = true;
        } else if (argument == "--format") {
            if (i + 1 >= context.args.size()) {
                context.err << "用法: " << kAstUsage;
                return 2;
            }
            format = std::string(context.args[++i]);
            has_format = true;
        } else if (argument.rfind("--emit=", 0) == 0) {
            emit = std::string(argument.substr(7));
        } else if (argument == "--emit") {
            if (i + 1 >= context.args.size()) {
                context.err << "ecxx ast: --emit 需要 e|txt|obj\n";
                return 2;
            }
            emit = std::string(context.args[++i]);
        } else if (argument.rfind("--output=", 0) == 0) {
            output_path = std::string(argument.substr(9));
        } else if (argument == "--output" || argument == "-o") {
            if (i + 1 >= context.args.size()) {
                context.err << "ecxx ast: --output 需要路径\n";
                return 2;
            }
            output_path = std::string(context.args[++i]);
        } else if (argument == "--tag") {
            if (i + 1 >= context.args.size() ||
                !parse_tag_argument(context.args[++i], tag)) {
                context.err << "ecxx ast: --tag 需要 0x 开头的 32 位整数\n";
                return 2;
            }
            has_tag = true;
        } else if (argument == "--assembly") {
            if (i + 1 >= context.args.size()) {
                context.err << "ecxx ast: --assembly 需要名称\n";
                return 2;
            }
            assembly_name = std::string(context.args[++i]);
        } else if (argument == "--method") {
            if (i + 1 >= context.args.size()) {
                context.err << "ecxx ast: --method 需要名称\n";
                return 2;
            }
            method_name = std::string(context.args[++i]);
        } else if (!argument.empty() && argument.front() == '-') {
            context.err << "ecxx ast: 未知选项: " << argument << "\n";
            return 2;
        } else if (path.empty()) {
            path = std::string(argument);
        } else {
            context.err << "用法: " << kAstUsage;
            return 2;
        }
    }
    if (path.empty()) {
        context.err << "用法: " << kAstUsage;
        return 2;
    }
    if (format != "tree" && format != "dot" && format != "json") {
        context.err << "ecxx ast: --format 只支持 tree|dot|json\n";
        return 2;
    }
    if (!emit.empty() && emit != "e" && emit != "txt" && emit != "obj") {
        context.err << "ecxx ast: --emit 只支持 e|txt|obj\n";
        return 2;
    }
    if (!emit.empty() && output_path.empty()) {
        context.err << "ecxx ast: --emit=" << emit
                    << " 需要 --output 指定输出路径\n";
        return 2;
    }
    if (emit.empty() && !output_path.empty()) {
        context.err << "ecxx ast: --output 只能与 --emit 同时使用\n";
        return 2;
    }
    if (!emit.empty() &&
        (has_format || has_tag || !assembly_name.empty() ||
         !method_name.empty())) {
        context.err << "ecxx ast: --emit 不能与 --format/--tag/"
                       "--assembly/--method 同时使用\n";
        return 2;
    }
    if (has_tag && (!assembly_name.empty() || !method_name.empty())) {
        context.err << "ecxx ast: --tag 不能与 --assembly/--method 同时使用\n";
        return 2;
    }
    if (!method_name.empty() && assembly_name.empty()) {
        context.err << "ecxx ast: --method 需要同时指定 --assembly\n";
        return 2;
    }

    container::Container parsed;
    const auto container_start = std::chrono::steady_clock::now();
    const common::Status container_status = parsed.parse_file(path);
    const double container_ms =
        elapsed_ms(container_start, std::chrono::steady_clock::now());
    if (!container_status.ok()) {
        context.err << "ecxx ast: " << path << ": "
                    << container_status.to_string() << "\n";
        return 3;
    }
    const std::size_t program_index =
        find_segment(parsed, model::kProgramSegmentTypeTag);
    if (program_index == parsed.segment_count()) {
        context.err << "ecxx ast: 找不到程序段 0x300\n";
        return 3;
    }
    const auto model_start = std::chrono::steady_clock::now();
    auto program_result = model::ProgramSegment::parse(parsed.data(program_index));
    if (!program_result.ok()) {
        context.err << "ecxx ast: " << path << ": 程序段解析失败: "
                    << program_result.status().to_string() << "\n";
        return 3;
    }
    const model::ProgramSegment& program_model = program_result.value();

    model::ResourceSegment resource_model;
    const model::ResourceSegment* resource_ptr = nullptr;
    const std::size_t resource_index =
        find_segment(parsed, model::kResourceSegmentTypeTag);
    if (resource_index != parsed.segment_count()) {
        auto resource_result =
            model::ResourceSegment::parse(parsed.data(resource_index));
        if (!resource_result.ok()) {
            context.err << "ecxx ast: " << path << ": 资源段解析失败: "
                        << resource_result.status().to_string() << "\n";
            return 3;
        }
        resource_model = resource_result.take();
        resource_ptr = &resource_model;
    }
    const double model_ms =
        elapsed_ms(model_start, std::chrono::steady_clock::now());

    const auto parse_start = std::chrono::steady_clock::now();
    codec::set_default_source_path(path);
    const model::ModuleInfo module_info = model::parse_module_info(parsed);
    const model::ModuleInfoScope module_scope(&module_info);
    auto ast_result = codec::parse_e(program_model, resource_ptr);
    const double parse_ms =
        elapsed_ms(parse_start, std::chrono::steady_clock::now());
    if (!ast_result.ok()) {
        context.err << "ecxx ast: " << path << ": "
                    << ast_result.status().to_string() << "\n";
        return 3;
    }
    const ast::Program& program = ast_result.value();
    const ast::Stats stats = ast::compute_stats(program);
    ast::ValidateOptions validate_options;
    validate_options.require_bound = true;
    validate_options.require_seg1 =
        std::getenv("ECXX_AST_ALLOW_NO_SEG1") == nullptr;
    const common::Status validate_status = ast::validate(program, validate_options);
    if (!validate_status.ok()) {
        context.err << "ecxx ast: " << path << ": AST 校验失败: "
                    << validate_status.to_string() << "\n";
        return 3;
    }

    // W10c：同一 AST 三种调试输出。e/txt 直接复用既有命令的完整链路，
    // obj 走 W16 模板 + 方法机器码写出 COFF32。
    if (!emit.empty()) {
        if (emit == "e" || emit == "txt") {
            std::vector<std::string_view> sub_args;
            sub_args.push_back(std::string_view(path));
            sub_args.push_back(std::string_view(output_path));
            std::ostringstream sub_out;
            std::ostringstream sub_err;
            CommandContext sub{
                context.name, std::span<const std::string_view>(sub_args),
                sub_out, sub_err};
            const int code =
                emit == "e" ? emit_e_command(sub) : e2t_command(sub);
            if (code != 0) {
                context.err << sub_err.str();
                context.err << "ecxx ast: emit=" << emit << " " << path
                            << " -> " << output_path << " 失败 (exit " << code
                            << ")\n";
                return code;
            }
            context.out << "ast: emit=" << emit << " output=" << output_path;
            if (emit == "e") {
                context.out << " identical=yes";
            }
            context.out << "\n";
            return 0;
        }
        // emit == "obj"：空/简单工程可直接链接；窗口后端不在本调试通路内。
        codegen::ProgramObjectOptions options;
        auto generated = codegen::generate_program_object(program, options);
        if (!generated.ok()) {
            context.err << "ecxx ast: emit=obj " << path << ": "
                        << generated.status().to_string() << "\n";
            return status_is_codegen_not_implemented(generated.status()) ? 6
                                                                        : 3;
        }
        std::string output_directory;
        if (auto status =
                ensure_parent_directory(output_path, output_directory);
            !status.ok()) {
            context.err << "ecxx ast: emit=obj: " << status.to_string()
                        << "\n";
            return 3;
        }
        if (auto status =
                common::write_all(output_path, generated.value().object);
            !status.ok()) {
            context.err << "ecxx ast: emit=obj: 写入失败 " << output_path
                        << ": " << status.to_string() << "\n";
            return 3;
        }
        for (const std::string& warning : generated.value().warnings) {
            context.err << "ast: emit=obj warning: " << warning << "\n";
        }
        context.out << "ast: emit=obj output=" << output_path
                    << " bytes=" << generated.value().object.size()
                    << " methods=" << generated.value().method_count
                    << " startup=" << generated.value().startup_method << "\n";
        return 0;
    }

    // 方法选择。
    bool selected = false;
    bool assembly_only = false;
    std::uint32_t selected_method = 0;
    std::uint32_t selected_assembly = 0;
    if (has_tag) {
        for (std::size_t i = 0; i < program.methods.size(); ++i) {
            if (program.methods[i].tag == tag) {
                selected_method = static_cast<std::uint32_t>(i);
                selected = true;
                break;
            }
        }
        if (!selected) {
            context.err << "ecxx ast: 找不到 tag=" << hex_u32(tag) << " 的方法\n";
            return 3;
        }
    } else if (!assembly_name.empty()) {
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
            context.err << "ecxx ast: 找不到程序集: " << assembly_name << "\n";
            return 3;
        }
        if (!assembly_only && !selected) {
            context.err << "ecxx ast: 程序集 " << assembly_name
                        << " 中找不到方法: " << method_name << "\n";
            return 3;
        }
    }

    if (!selected && !assembly_only && !has_format) {
        print_ast_stats(program, stats, path, container_ms, model_ms, parse_ms,
                        stats_flag, context.out);
        return 0;
    }
    if (stats_flag) {
        print_ast_stats(program, stats, path, container_ms, model_ms, parse_ms,
                        true, context.out);
    }
    if (selected) {
        if (format == "tree") {
            ast::print_method_tree(program, selected_method, context.out);
        } else if (format == "dot") {
            ast::print_method_dot(program, selected_method, context.out);
        } else {
            ast::print_method_json(program, selected_method, context.out);
        }
        return 0;
    }
    if (assembly_only) {
        const ast::Assembly& assembly = program.assemblies[selected_assembly];
        if (format == "tree") {
            context.out << "Assembly "
                        << ast::string_at(program, assembly.name) << "\n";
            for (std::uint32_t i = 0; i < assembly.methods.count; ++i) {
                ast::print_method_tree(program, assembly.methods.begin + i,
                                       context.out);
            }
        } else if (format == "dot") {
            ast::print_dot(program, context.out);
        } else {
            ast::print_json(program, context.out);
        }
        return 0;
    }
    if (format == "tree") {
        ast::print_tree(program, context.out);
    } else if (format == "dot") {
        ast::print_dot(program, context.out);
    } else {
        ast::print_json(program, context.out);
    }
    return 0;
}
}  // namespace ecxx::cli
