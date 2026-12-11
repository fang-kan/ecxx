// ecxx — `exe --debug-build` 调试映射（<out>.ecxxmap.json）。
#include "cli/cli_internal.h"

#include <unordered_map>

namespace ecxx::cli {
namespace {

std::string debug_map_hex_tag(std::uint32_t tag) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "0x%08X", tag);
    return buffer;
}

// 按 file_id（工程相对路径）缓存源码行；只读 UTF-8（容忍 BOM/CRLF）。
class DebugSourceCache {
public:
    DebugSourceCache(const ast::Program& /*program*/,
                     std::string_view project_dir)
        : project_dir_(project_dir) {}

    std::string line(std::string_view file, std::uint32_t line_number) {
        if (file.empty() || line_number == 0 || project_dir_.empty()) return {};
        auto found = cache_.find(std::string(file));
        if (found == cache_.end()) {
            found = cache_.emplace(std::string(file), load(file)).first;
        }
        const std::vector<std::string>& lines = found->second;
        if (line_number > lines.size()) return {};
        return common::trim_ascii_copy(lines[line_number - 1],
                                       common::TrimAscii::kSpaceTabCr);
    }

private:
    std::vector<std::string> load(std::string_view file) {
        std::vector<std::string> lines;
        auto bytes = common::read_all(
            common::path_join(project_dir_, std::string(file)));
        if (!bytes.ok()) return lines;
        const std::vector<std::uint8_t>& data = bytes.value();
        std::size_t position = 0;
        if (data.size() >= 3 && data[0] == 0xEF && data[1] == 0xBB &&
            data[2] == 0xBF) {
            position = 3;
        }
        std::string current;
        for (; position < data.size(); ++position) {
            const std::uint8_t byte = data[position];
            if (byte == '\n') {
                lines.push_back(std::move(current));
                current.clear();
            } else if (byte == '\r') {
                if (position + 1 < data.size() && data[position + 1] == '\n') {
                    ++position;
                }
                lines.push_back(std::move(current));
                current.clear();
            } else {
                current.push_back(static_cast<char>(byte));
            }
        }
        if (!current.empty()) lines.push_back(std::move(current));
        return lines;
    }

    std::string project_dir_;
    std::unordered_map<std::string, std::vector<std::string>> cache_;
};

}  // namespace

common::Status write_debug_map(const ast::Program& program,
                               const codegen::ProgramObject& object,
                               std::string_view map_path,
                               std::string_view project_dir) {
    using common::json::Value;
    DebugSourceCache source(program, project_dir);

    Value root = Value::object();
    root.set("schema", Value::string("ecxx-debugmap/1"));

    Value methods = Value::array();
    methods.items().reserve(object.methods.size());
    for (const codegen::ProgramMethodInfo& method : object.methods) {
        Value entry = Value::object();
        entry.set("tag", Value::string(debug_map_hex_tag(method.tag)));
        entry.set("name", Value::string(std::string(method.name)));
        std::string file;
        std::uint32_t line = 0;
        std::uint32_t column = 0;
        if (method.index < program.methods.size()) {
            const ast::SourceLoc& loc = program.methods[method.index].loc;
            file = std::string(ast::string_at(program, loc.file_id));
            line = loc.line;
            column = loc.column;
        }
        if (!file.empty()) entry.set("file", Value::string(file));
        if (line != 0) entry.set("line", Value::integer(line));
        if (column != 0) entry.set("column", Value::integer(column));
        entry.set("code_start", Value::integer(0));
        entry.set("code_end", Value::integer(method.size));
        entry.set("ecode_offset", Value::integer(method.offset));
        methods.push(std::move(entry));
    }
    root.set("methods", std::move(methods));

    std::vector<const codegen::DebugStatementInfo*> ordered;
    ordered.reserve(object.debug_statements.size());
    for (const codegen::DebugStatementInfo& info : object.debug_statements) {
        ordered.push_back(&info);
    }
    std::stable_sort(ordered.begin(), ordered.end(),
                     [](const codegen::DebugStatementInfo* left,
                        const codegen::DebugStatementInfo* right) {
                         if (left->method_tag != right->method_tag) {
                             return left->method_tag < right->method_tag;
                         }
                         if (left->start != right->start) {
                             return left->start < right->start;
                         }
                         return left->end < right->end;
                     });

    Value statements = Value::array();
    statements.items().reserve(ordered.size());
    for (const codegen::DebugStatementInfo* info : ordered) {
        Value entry = Value::object();
        entry.set("method_tag",
                  Value::string(debug_map_hex_tag(info->method_tag)));
        entry.set("start", Value::integer(info->start));
        entry.set("end", Value::integer(info->end));
        if (!info->file.empty()) entry.set("file", Value::string(info->file));
        if (info->line != 0) entry.set("line", Value::integer(info->line));
        if (info->column != 0) {
            entry.set("column", Value::integer(info->column));
        }
        entry.set("kind", Value::string(info->kind));
        if (info->ref_tag != 0) {
            entry.set("ref_tag",
                      Value::string(debug_map_hex_tag(info->ref_tag)));
        }
        if (!info->ref_name.empty()) {
            entry.set("ref_name", Value::string(info->ref_name));
        }
        const std::string text = source.line(info->file, info->line);
        if (!text.empty()) entry.set("text", Value::string(text));
        statements.push(std::move(entry));
    }
    root.set("statements", std::move(statements));

    std::string output_directory;
    if (auto status =
            ensure_parent_directory(std::string(map_path), output_directory);
        !status.ok()) {
        return status;
    }
    const std::string text = common::json::serialize(root, 2) + "\n";
    const auto bytes = std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    return common::write_all(std::string(map_path), bytes);
}

}  // namespace ecxx::cli
