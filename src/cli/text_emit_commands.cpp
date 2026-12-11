#include "cli/cli_internal.h"

#include "cli/tests/dump_display_names.h"

namespace ecxx::cli {


// ---------- emit-e：AST → 六段，原地写回 0x300（W12） ----------

int emit_e_command(CommandContext& context) {
    if (context.args.size() != 2) {
        context.err << "用法: " << kProgramName << " emit-e <in.e> <out.e>\n";
        return 2;
    }
    const std::string_view input_path = context.args[0];
    const std::string_view output_path = context.args[1];

    const auto total_start = std::chrono::steady_clock::now();
    container::Container parsed;
    const common::Status container_status = parsed.parse_file(input_path);
    if (!container_status.ok()) {
        context.err << kProgramName << ": emit-e: "
                    << container_status.to_string() << "\n";
        return 3;
    }
    const std::size_t program_index =
        find_segment(parsed, model::kProgramSegmentTypeTag);
    if (program_index == parsed.segment_count()) {
        context.err << kProgramName << ": emit-e: 找不到程序段 0x300\n";
        return 3;
    }
    auto program_result = model::ProgramSegment::parse(parsed.data(program_index));
    if (!program_result.ok()) {
        context.err << kProgramName << ": emit-e: 程序段解析失败: "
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
            context.err << kProgramName << ": emit-e: 资源段解析失败: "
                        << resource_result.status().to_string() << "\n";
            return 3;
        }
        resource_model = resource_result.take();
        resource_ptr = &resource_model;
    }

    const auto parse_start = std::chrono::steady_clock::now();
    codec::set_default_source_path(input_path);
    const model::ModuleInfo module_info = model::parse_module_info(parsed);
    const model::ModuleInfoScope module_scope(&module_info);
    auto ast_result = codec::parse_e(program_model, resource_ptr);
    const double parse_ms =
        elapsed_ms(parse_start, std::chrono::steady_clock::now());
    if (!ast_result.ok()) {
        context.err << kProgramName << ": emit-e: "
                    << ast_result.status().to_string() << "\n";
        return 3;
    }
    const ast::Program& program = ast_result.value();

    std::unordered_map<std::uint32_t, std::size_t> model_by_tag;
    model_by_tag.reserve(program_model.methods.size() * 2 + 1);
    for (std::size_t i = 0; i < program_model.methods.size(); ++i) {
        const auto inserted =
            model_by_tag.emplace(program_model.methods[i].tag, i);
        if (!inserted.second) {
            context.err << kProgramName << ": emit-e: 方法 TAG 重复: "
                        << hex_u32(program_model.methods[i].tag) << "\n";
            return 3;
        }
    }

    std::vector<std::uint8_t> program_data(parsed.data(program_index).begin(),
                                           parsed.data(program_index).end());
    const auto emit_start = std::chrono::steady_clock::now();
    std::size_t methods = 0;
    for (const ast::Method& method : program.methods) {
        const auto found = model_by_tag.find(method.tag);
        if (found == model_by_tag.end()) {
            context.err << kProgramName << ": emit-e: 方法 "
                        << hex_u32(method.tag) << " 在程序段模型中不存在\n";
            return 3;
        }
        const model::Method& source = program_model.methods[found->second];
        auto emitted = codec::emit_method_code(program, method);
        if (!emitted.ok()) {
            context.err << kProgramName << ": emit-e: "
                        << emitted.status().to_string() << "\n";
            return 3;
        }
        const codec::MethodCodeBytes& bytes = emitted.value();
        for (std::size_t segment = 0; segment < 6; ++segment) {
            const std::size_t old_length = source.sections.length(segment);
            const std::size_t new_length = bytes.segment_size(segment);
            if (old_length != new_length) {
                context.err << kProgramName << ": emit-e: 方法 "
                            << hex_u32(method.tag) << " seg" << segment
                            << " 长度变化 " << old_length << " -> "
                            << new_length << "（完整重排留 W27）\n";
                return 6;
            }
        }
        for (std::size_t segment = 0; segment < 6; ++segment) {
            const std::size_t target = source.sections.data_offset[segment];
            const std::size_t length = bytes.segment_size(segment);
            const std::uint8_t* data = nullptr;
            switch (segment) {
                case 0: data = bytes.seg0.data(); break;
                case 1: data = bytes.seg1.data(); break;
                case 2: data = bytes.seg2.data(); break;
                case 3: data = bytes.seg3.data(); break;
                case 4: data = bytes.seg4.data(); break;
                default: data = bytes.seg5.data(); break;
            }
            if (target > program_data.size() ||
                length > program_data.size() - target) {
                context.err << kProgramName << ": emit-e: 方法 "
                            << hex_u32(method.tag) << " seg" << segment
                            << " 写回越界\n";
                return 3;
            }
            if (length != 0) {
                std::memcpy(program_data.data() + target, data, length);
            }
        }
        ++methods;
    }
    const double emit_ms =
        elapsed_ms(emit_start, std::chrono::steady_clock::now());
    if (methods != program_model.methods.size()) {
        context.err << kProgramName << ": emit-e: 方法数不一致: AST="
                    << methods << " 模型=" << program_model.methods.size()
                    << "\n";
        return 3;
    }

    container::Container output = parsed;
    if (auto status =
            output.set_segment_data(program_index, std::move(program_data));
        !status.ok()) {
        context.err << kProgramName << ": emit-e: 替换 0x300 失败: "
                    << status.to_string() << "\n";
        return 3;
    }
    auto serialized = output.serialize();
    if (!serialized.ok()) {
        context.err << kProgramName << ": emit-e: 序列化失败: "
                    << serialized.status().to_string() << "\n";
        return 3;
    }
    const auto write_status =
        common::write_all(output_path, serialized.value());
    if (!write_status.ok()) {
        context.err << kProgramName << ": emit-e: 写入失败: "
                    << write_status.to_string() << "\n";
        return 3;
    }

    const std::span<const std::uint8_t> original(parsed.file_data());
    const std::span<const std::uint8_t> rebuilt(serialized.value());
    const std::size_t difference = first_difference(original, rebuilt);
    const bool identical = difference == kNoDifference;

    const double total_ms =
        elapsed_ms(total_start, std::chrono::steady_clock::now());
    context.out << "emit-e: methods=" << methods
                << " identical=" << (identical ? "yes" : "no")
                << " first_diff="
                << (identical ? std::string("none")
                              : std::to_string(difference))
                << "\n";
    context.out << "emit-e: timing parse=" << std::fixed
                << std::setprecision(3)
                << (parse_ms + emit_ms) << "ms emit=" << emit_ms
                << "ms total=" << total_ms << "ms\n";
    if (!identical) {
        context.err << "emit-e: first difference at offset " << difference
                    << " (input size=" << original.size()
                    << ", output size=" << rebuilt.size() << ")\n";
        return 4;
    }
    return 0;
}


// ---------- write-program：AST → 0x300 程序段字节（W27c2） ----------

int write_program_command(CommandContext& context) {
    if (context.args.size() != 2) {
        context.err << "用法: " << kProgramName
                    << " write-program <in.e> <out.bin>\n";
        return 2;
    }
    const std::string_view input_path = context.args[0];
    const std::string_view output_path = context.args[1];

    const auto total_start = std::chrono::steady_clock::now();
    container::Container parsed;
    const common::Status container_status = parsed.parse_file(input_path);
    if (!container_status.ok()) {
        context.err << kProgramName << ": write-program: "
                    << container_status.to_string() << "\n";
        return 3;
    }
    const std::size_t program_index =
        find_segment(parsed, model::kProgramSegmentTypeTag);
    if (program_index == parsed.segment_count()) {
        context.err << kProgramName << ": write-program: 找不到程序段 0x300\n";
        return 3;
    }
    auto program_result = model::ProgramSegment::parse(parsed.data(program_index));
    if (!program_result.ok()) {
        context.err << kProgramName << ": write-program: 程序段解析失败: "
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
            context.err << kProgramName << ": write-program: 资源段解析失败: "
                        << resource_result.status().to_string() << "\n";
            return 3;
        }
        resource_model = resource_result.take();
        resource_ptr = &resource_model;
    }

    codec::set_default_source_path(input_path);
    const model::ModuleInfo module_info = model::parse_module_info(parsed);
    const model::ModuleInfoScope module_scope(&module_info);
    auto ast_result = codec::parse_e(program_model, resource_ptr);
    if (!ast_result.ok()) {
        context.err << kProgramName << ": write-program: "
                    << ast_result.status().to_string() << "\n";
        return 3;
    }
    const ast::Program& program = ast_result.value();

    std::vector<codec::MethodCodeBytes> sections;
    sections.reserve(program.methods.size());
    for (const ast::Method& method : program.methods) {
        auto emitted = codec::emit_method_code(program, method);
        if (!emitted.ok()) {
            context.err << kProgramName << ": write-program: 方法 "
                        << hex_u32(method.tag) << " 六段现算失败: "
                        << emitted.status().to_string() << "\n";
            return 3;
        }
        sections.push_back(emitted.take());
    }

    writer::ProgramWriteRequest request;
    request.program = &program;
    request.method_sections = sections;
    request.original = &program_model;
    request.original_bytes = parsed.data(program_index);
    const auto write_start = std::chrono::steady_clock::now();
    auto written = writer::write_program_segment(request);
    const double write_ms =
        elapsed_ms(write_start, std::chrono::steady_clock::now());
    if (!written.ok()) {
        context.err << kProgramName << ": write-program: "
                    << written.status().to_string() << "\n";
        return 3;
    }
    if (auto status = common::write_all(output_path, written.value());
        !status.ok()) {
        context.err << kProgramName << ": write-program: 写入失败 "
                    << output_path << ": " << status.to_string() << "\n";
        return 3;
    }

    const std::span<const std::uint8_t> original =
        parsed.data(program_index);
    const std::size_t difference =
        first_difference(original, written.value());
    const bool identical = difference == kNoDifference;
    const double total_ms =
        elapsed_ms(total_start, std::chrono::steady_clock::now());
    context.out << "write-program: methods=" << program.methods.size()
                << " bytes=" << written.value().size()
                << " identical=" << (identical ? "yes" : "no")
                << " first_diff="
                << (identical ? std::string("none")
                              : std::to_string(difference))
                << "\n";
    context.out << "write-program: timing write=" << std::fixed
                << std::setprecision(3) << write_ms << "ms total=" << total_ms
                << "ms\n";
    if (!identical) {
        context.err << "write-program: first difference at offset "
                    << difference << " (input size=" << original.size()
                    << ", output size=" << written.value().size() << ")\n";
        return 4;
    }
    return 0;
}


// ---------- emit-methods / dump-methods：方法六段对拍（W27c1） ----------

bool is_missing_name(std::string_view name) {
    if (name.empty()) return true;
    // U+FFFD（UTF-8 EF BF BD）：GBK 名被错误转换后的替换字符，视为缺名。
    if (name.find("\xEF\xBF\xBD") != std::string_view::npos) return true;
    for (const char ch : name) {
        if (!std::isspace(static_cast<unsigned char>(ch))) return false;
    }
    return true;
}


std::vector<DumpDisplayNames> compute_dump_display_names(
    const std::vector<model::Method>& methods) {
    std::vector<DumpDisplayNames> result;
    result.reserve(methods.size());
    // 每程序集的回退序号：只对非公开且缺名的方法递增。
    std::unordered_map<std::uint32_t, std::size_t> synthetic_by_owner;
    synthetic_by_owner.reserve(methods.size() + 1);
    for (const model::Method& method : methods) {
        DumpDisplayNames names;
        if (is_missing_name(method.name) &&
            !model::method_is_public(method.attr)) {
            std::size_t& ordinal = synthetic_by_owner[method.owner];
            ++ordinal;
            names.method = "子程序" + std::to_string(ordinal);
        } else {
            names.method = method.name;
        }
        names.params.reserve(method.params.vars.size());
        for (std::size_t i = 0; i < method.params.vars.size(); ++i) {
            const std::string& param = method.params.vars[i].name;
            names.params.push_back(
                is_missing_name(param) ? "参数" + std::to_string(i + 1)
                                       : param);
        }
        names.locals.reserve(method.locals.vars.size());
        for (std::size_t i = 0; i < method.locals.vars.size(); ++i) {
            const std::string& local = method.locals.vars[i].name;
            names.locals.push_back(
                is_missing_name(local) ? "局部变量" + std::to_string(i + 1)
                                       : local);
        }
        result.push_back(std::move(names));
    }
    return result;
}


std::string safe_file_component(std::string_view text) {
    std::string result(text);
    if (result.empty()) return "unnamed";
    for (char& ch : result) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte < 0x20 || ch == '<' || ch == '>' || ch == ':' || ch == '"' ||
            ch == '/' || ch == '\\' || ch == '|' || ch == '?' || ch == '*') {
            ch = '_';
        }
    }
    return result;
}


std::string method_file_prefix(std::string_view assembly,
                               std::string_view method) {
    return safe_file_component(assembly) + "__" +
           safe_file_component(method);
}


struct MethodSegments {
    std::string assembly;
    std::string name;
    std::uint32_t tag = 0;
    std::uint32_t owner = 0;
    std::array<std::size_t, 6> lengths{};
    // dump-methods 专用（emit-methods 不写这些字段）：显示名派生结果。
    bool is_public = false;
    std::vector<std::string> params;
    std::vector<std::string> locals;
};


common::Status write_method_segment_files(
    std::string_view out_dir, const MethodSegments& identity,
    const std::array<std::vector<std::uint8_t>, 6>& segments) {
    std::string directory;
    if (auto status = ensure_parent_directory(
            common::path_join(out_dir, "_"), directory);
        !status.ok()) {
        return status;
    }
    const std::string prefix =
        method_file_prefix(identity.assembly, identity.name);
    for (std::size_t segment = 0; segment < 6; ++segment) {
        const std::string path = common::path_join(
            out_dir, prefix + "__seg" + std::to_string(segment) + ".bin");
        if (auto status = common::write_all(path, segments[segment]);
            !status.ok()) {
            return status;
        }
    }
    return {};
}


std::string method_manifest_json(std::string_view schema,
                                 std::string_view source,
                                 const std::vector<MethodSegments>& methods,
                                 bool include_display_names = false) {
    using common::json::Value;
    Value root = Value::object();
    root.set("schema", Value::string(std::string(schema)));
    root.set("source", Value::string(std::string(source)));
    Value items = Value::array();
    items.items().reserve(methods.size());
    for (const MethodSegments& method : methods) {
        Value item = Value::object();
        item.set("assembly", Value::string(method.assembly));
        item.set("method", Value::string(method.name));
        item.set("tag", json_uint(method.tag));
        item.set("owner", json_uint(method.owner));
        Value lengths = Value::array();
        lengths.items().reserve(6);
        for (const std::size_t length : method.lengths) {
            lengths.push(json_uint(static_cast<std::uint32_t>(length)));
        }
        item.set("segments", std::move(lengths));
        if (include_display_names) {
            // additive：保留既有字段与顺序，只在末尾追加显示名派生结果。
            item.set("public", Value::boolean(method.is_public));
            Value params = Value::array();
            params.items().reserve(method.params.size());
            for (const std::string& name : method.params) {
                params.push(Value::string(name));
            }
            item.set("params", std::move(params));
            Value locals = Value::array();
            locals.items().reserve(method.locals.size());
            for (const std::string& name : method.locals) {
                locals.push(Value::string(name));
            }
            item.set("locals", std::move(locals));
        }
        items.push(std::move(item));
    }
    root.set("methods", std::move(items));
    return common::json::serialize(root, 2);
}


std::string assembly_name_for_owner(const ast::Program& program,
                                    std::uint32_t owner) {
    for (const ast::Assembly& assembly : program.assemblies) {
        if (assembly.tag == owner) {
            return std::string(ast::string_at(program, assembly.name));
        }
    }
    return hex_u32(owner);
}


int emit_methods_command(CommandContext& context) {
    const auto start = std::chrono::steady_clock::now();
    if (context.args.size() != 2) {
        context.err << "用法: " << kProgramName
                    << " emit-methods <project_dir> <out_dir>\n";
        return 2;
    }
    const std::string project_dir(context.args[0]);
    const std::string out_dir(context.args[1]);

    text::ParseTxtOptions parse_options;
    auto parsed = text::parse_txt(project_dir, parse_options);
    if (!parsed.ok()) {
        context.err << kProgramName << ": emit-methods: "
                    << parsed.status().to_string() << "\n";
        return 3;
    }
    text::ParseTxtProject& project = parsed.value();
    ast::Program& program = project.program;

    bind::BindOptions bind_options;
    bind_options.project_dir = project_dir;
    auto bound = bind::bind_program(program, bind_options);
    if (!bound.ok()) {
        context.err << kProgramName << ": emit-methods: "
                    << bound.status().to_string() << "\n";
        return 3;
    }
    if (!bound.value().ok()) {
        print_bind_diagnostics(bound.value(), context.err);
        return 1;
    }

    // parse_txt 产物没有 .e 原始六段布局；绑定完成后显式标记 FromTxt，
    // emit_e 才能走现算路径。
    for (ast::Method& method : program.methods) {
        method.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
        method.extra.code_len = 0;
    }

    std::vector<MethodSegments> manifest;
    manifest.reserve(program.methods.size());
    std::size_t total_bytes = 0;
    for (const ast::Method& method : program.methods) {
        auto emitted = codec::emit_method_code(program, method);
        if (!emitted.ok()) {
            context.err << kProgramName << ": emit-methods: method "
                        << hex_u32(method.tag) << " ("
                        << ast::string_at(program, method.name) << "): "
                        << emitted.status().to_string() << "\n";
            return 3;
        }
        const codec::MethodCodeBytes& bytes = emitted.value();
        std::array<std::vector<std::uint8_t>, 6> segments = {
            bytes.seg0, bytes.seg1, bytes.seg2,
            bytes.seg3, bytes.seg4, bytes.seg5};
        MethodSegments identity;
        identity.assembly = assembly_name_for_owner(program, method.owner);
        identity.name = std::string(ast::string_at(program, method.name));
        identity.tag = method.tag;
        identity.owner = method.owner;
        for (std::size_t segment = 0; segment < 6; ++segment) {
            identity.lengths[segment] = segments[segment].size();
            total_bytes += segments[segment].size();
        }
        if (auto status =
                write_method_segment_files(out_dir, identity, segments);
            !status.ok()) {
            context.err << kProgramName << ": emit-methods: "
                        << status.to_string() << "\n";
            return 3;
        }
        manifest.push_back(std::move(identity));
    }

    const std::string manifest_path =
        common::path_join(out_dir, "manifest.json");
    const std::string manifest_text =
        method_manifest_json("ecxx-emit-methods/1", project_dir, manifest);
    if (auto status = common::write_all(
            manifest_path,
            std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(manifest_text.data()),
                manifest_text.size()));
        !status.ok()) {
        context.err << kProgramName << ": emit-methods: "
                    << status.to_string() << "\n";
        return 3;
    }

    const double elapsed =
        elapsed_ms(start, std::chrono::steady_clock::now());
    context.out << "emit-methods: project=" << project_dir
                << " methods=" << manifest.size() << " bytes=" << total_bytes
                << " elapsed=" << std::fixed << std::setprecision(3) << elapsed
                << "ms\n";
    return 0;
}


int dump_methods_command(CommandContext& context) {
    if (context.args.size() != 2) {
        context.err << "用法: " << kProgramName
                    << " dump-methods <in.e> <out_dir>\n";
        return 2;
    }
    const std::string input_path(context.args[0]);
    const std::string out_dir(context.args[1]);

    container::Container parsed;
    if (auto status = parsed.parse_file(input_path); !status.ok()) {
        context.err << kProgramName << ": dump-methods: "
                    << status.to_string() << "\n";
        return 3;
    }
    const std::size_t program_index =
        find_segment(parsed, model::kProgramSegmentTypeTag);
    if (program_index == parsed.segment_count()) {
        context.err << kProgramName << ": dump-methods: 找不到程序段 0x300\n";
        return 3;
    }
    auto program_result = model::ProgramSegment::parse(parsed.data(program_index));
    if (!program_result.ok()) {
        context.err << kProgramName << ": dump-methods: 程序段解析失败: "
                    << program_result.status().to_string() << "\n";
        return 3;
    }
    const model::ProgramSegment& model = program_result.value();
    std::unordered_map<std::uint32_t, std::string> assembly_by_tag;
    assembly_by_tag.reserve(model.assemblies.size() * 2 + 1);
    for (const model::Assembly& assembly : model.assemblies) {
        assembly_by_tag.emplace(assembly.tag, assembly.name);
    }

    const std::vector<DumpDisplayNames> display_names =
        compute_dump_display_names(model.methods);
    std::size_t synthetic = 0;
    std::vector<MethodSegments> manifest;
    manifest.reserve(model.methods.size());
    for (std::size_t index = 0; index < model.methods.size(); ++index) {
        const model::Method& method = model.methods[index];
        const DumpDisplayNames& display = display_names[index];
        MethodSegments identity;
        const auto found = assembly_by_tag.find(method.owner);
        identity.assembly = found != assembly_by_tag.end()
                                ? found->second
                                : hex_u32(method.owner);
        identity.name = display.method;
        identity.tag = method.tag;
        identity.owner = method.owner;
        identity.is_public = model::method_is_public(method.attr);
        identity.params = display.params;
        identity.locals = display.locals;
        if (is_missing_name(method.name) && !identity.is_public) {
            ++synthetic;
        }
        std::array<std::vector<std::uint8_t>, 6> segments = {
            method.sections.data[0], method.sections.data[1],
            method.sections.data[2], method.sections.data[3],
            method.sections.data[4], method.sections.data[5]};
        for (std::size_t segment = 0; segment < 6; ++segment) {
            identity.lengths[segment] = segments[segment].size();
        }
        if (auto status =
                write_method_segment_files(out_dir, identity, segments);
            !status.ok()) {
            context.err << kProgramName << ": dump-methods: "
                        << status.to_string() << "\n";
            return 3;
        }
        manifest.push_back(std::move(identity));
    }

    const std::string manifest_path =
        common::path_join(out_dir, "manifest.json");
    const std::string manifest_text = method_manifest_json(
        "ecxx-dump-methods/1", input_path, manifest,
        /*include_display_names=*/true);
    if (auto status = common::write_all(
            manifest_path,
            std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(manifest_text.data()),
                manifest_text.size()));
        !status.ok()) {
        context.err << kProgramName << ": dump-methods: "
                    << status.to_string() << "\n";
        return 3;
    }
    context.out << "dump-methods: file=" << input_path
                << " methods=" << manifest.size() << " synthetic=" << synthetic
                << "\n";
    return 0;
}

}  // namespace ecxx::cli
