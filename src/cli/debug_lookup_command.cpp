// ecxx — `debug-lookup <exe|map> <tag> <offset> [--json]`
//
// 读取 `exe --debug-build` 写出的 `<out>.ecxxmap.json`，把运行期错误
// `tag, offset` 还原为源码位置与语句/变量。rc: 0 找到；1 无匹配；
// 3 映射缺失/不可读；2 用法错误。
#include "cli/cli_internal.h"

#include <cstdlib>

namespace ecxx::cli {
namespace {

constexpr std::string_view kDebugLookupUsage =
    "debug-lookup <exe|map> <tag> <offset> [--json]";

bool parse_debug_u32(std::string_view text, std::uint32_t& value) {
    if (text.empty()) return false;
    int base = 10;
    std::size_t position = 0;
    if (text.size() > 2 && text[0] == '0' &&
        (text[1] == 'x' || text[1] == 'X')) {
        base = 16;
        position = 2;
    }
    if (position >= text.size()) return false;
    std::uint64_t parsed = 0;
    for (; position < text.size(); ++position) {
        const char ch = text[position];
        std::uint32_t digit = 0;
        if (ch >= '0' && ch <= '9') {
            digit = static_cast<std::uint32_t>(ch - '0');
        } else if (base == 16 && ch >= 'a' && ch <= 'f') {
            digit = static_cast<std::uint32_t>(ch - 'a' + 10);
        } else if (base == 16 && ch >= 'A' && ch <= 'F') {
            digit = static_cast<std::uint32_t>(ch - 'A' + 10);
        } else {
            return false;
        }
        parsed = parsed * static_cast<std::uint64_t>(base) + digit;
        if (parsed > 0xFFFFFFFFull) return false;
    }
    value = static_cast<std::uint32_t>(parsed);
    return true;
}

std::string hex_tag(std::uint32_t tag) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "0x%08X", tag);
    return buffer;
}

bool ends_with_json(std::string_view path) {
    return path.size() >= 5 &&
           common::ascii_lower_copy(path.substr(path.size() - 5)) == ".json";
}

std::string map_path_for(std::string_view target) {
    if (ends_with_json(target)) return std::string(target);
    return std::string(target) + ".ecxxmap.json";
}

struct LookupMethod {
    std::uint32_t tag = 0;
    std::string name;
    std::string file;
    std::int64_t line = 0;
    std::int64_t column = 0;
    std::int64_t code_start = 0;
    std::int64_t code_end = 0;
};

struct LookupStatement {
    std::uint32_t method_tag = 0;
    std::int64_t start = 0;
    std::int64_t end = 0;
    std::string file;
    std::int64_t line = 0;
    std::int64_t column = 0;
    std::string kind;
    std::uint32_t ref_tag = 0;
    std::string ref_name;
    std::string text;
};

std::int64_t json_int(const common::json::Value& object,
                      std::string_view key) {
    const common::json::Value* value = object.find(key);
    return value != nullptr && value->is_number() ? value->as_int64() : 0;
}

std::string json_string(const common::json::Value& object,
                        std::string_view key) {
    const common::json::Value* value = object.find(key);
    return value != nullptr && value->is_string() ? value->as_string()
                                                  : std::string();
}

bool parse_tag_field(const common::json::Value& object, std::string_view key,
                     std::uint32_t& out) {
    const std::string text = json_string(object, key);
    return parse_debug_u32(text, out);
}

void print_lookup_json(std::ostream& out, const std::string& input,
                       std::uint32_t tag, std::uint32_t offset,
                       const LookupMethod* method,
                       const LookupStatement* statement, int exit_code,
                       const std::string& error) {
    using common::json::Value;
    Value root = Value::object();
    root.set("schema", Value::string("ecxx-debug-lookup/1"));
    const bool found = statement != nullptr;
    root.set("ok", Value::boolean(found));
    root.set("found", Value::boolean(found));
    root.set("input", Value::string(input));
    root.set("tag", Value::string(hex_tag(tag)));
    root.set("offset", Value::integer(offset));
    root.set("exit_code", Value::integer(exit_code));
    if (!error.empty()) root.set("error", Value::string(error));
    if (method != nullptr) {
        Value entry = Value::object();
        entry.set("tag", Value::string(hex_tag(method->tag)));
        entry.set("name", Value::string(method->name));
        if (!method->file.empty()) entry.set("file", Value::string(method->file));
        if (method->line != 0) entry.set("line", Value::integer(method->line));
        if (method->column != 0) {
            entry.set("column", Value::integer(method->column));
        }
        entry.set("code_start", Value::integer(method->code_start));
        entry.set("code_end", Value::integer(method->code_end));
        root.set("method", std::move(entry));
    } else {
        root.set("method", Value::null());
    }
    if (statement != nullptr) {
        Value entry = Value::object();
        entry.set("method_tag", Value::string(hex_tag(statement->method_tag)));
        entry.set("start", Value::integer(statement->start));
        entry.set("end", Value::integer(statement->end));
        if (!statement->file.empty()) {
            entry.set("file", Value::string(statement->file));
        }
        if (statement->line != 0) {
            entry.set("line", Value::integer(statement->line));
        }
        if (statement->column != 0) {
            entry.set("column", Value::integer(statement->column));
        }
        entry.set("kind", Value::string(statement->kind));
        if (statement->ref_tag != 0) {
            entry.set("ref_tag", Value::string(hex_tag(statement->ref_tag)));
        }
        if (!statement->ref_name.empty()) {
            entry.set("ref_name", Value::string(statement->ref_name));
        }
        if (!statement->text.empty()) {
            entry.set("text", Value::string(statement->text));
        }
        root.set("statement", std::move(entry));
    } else {
        root.set("statement", Value::null());
    }
    out << common::json::serialize(root, 2) << "\n";
}

}  // namespace

int debug_lookup_command(CommandContext& context) {
    bool json_output = false;
    std::vector<std::string> positional;
    positional.reserve(context.args.size());
    for (const std::string_view argument : context.args) {
        if (argument == "--json") {
            json_output = true;
        } else if (!argument.empty() && argument.front() == '-') {
            return report_unknown_option(context.err, "debug-lookup",
                                          argument, kDebugLookupUsage);
        } else {
            positional.emplace_back(argument);
        }
    }
    if (positional.size() != 3) {
        const std::string_view names[] = {"<exe|map>", "<tag>", "<offset>"};
        return report_positional_count(context.err, "debug-lookup",
                                       kDebugLookupUsage, positional, names);
    }
    std::uint32_t tag = 0;
    std::uint32_t offset = 0;
    if (!parse_debug_u32(positional[1], tag)) {
        return report_usage_error(context.err, "debug-lookup",
                                   "tag 需要十进制或 0x 前缀的 32 位整数",
                                   kDebugLookupUsage);
    }
    if (!parse_debug_u32(positional[2], offset)) {
        return report_usage_error(context.err, "debug-lookup",
                                   "offset 需要 32 位整数",
                                   kDebugLookupUsage);
    }

    const std::string map_path = map_path_for(positional[0]);
    auto bytes = common::read_all(map_path);
    if (!bytes.ok()) {
        const std::string error =
            "无法读取调试映射: " + map_path + ": " + bytes.status().to_string();
        if (json_output) {
            print_lookup_json(context.out, map_path, tag, offset, nullptr,
                              nullptr, 3, error);
        } else {
            context.err << kProgramName << ": debug-lookup: " << error
                        << "\n";
        }
        return 3;
    }
    const std::string text(
        reinterpret_cast<const char*>(bytes.value().data()),
        bytes.value().size());
    auto parsed = common::json::parse(text);
    if (!parsed.ok()) {
        const std::string error = "调试映射不是合法 JSON: " + map_path + ": " +
                                  parsed.status().to_string();
        if (json_output) {
            print_lookup_json(context.out, map_path, tag, offset, nullptr,
                              nullptr, 3, error);
        } else {
            context.err << kProgramName << ": debug-lookup: " << error
                        << "\n";
        }
        return 3;
    }

    const common::json::Value& root = parsed.value();
    const common::json::Value* methods = root.find("methods");
    const common::json::Value* statements = root.find("statements");
    LookupMethod method;
    bool method_found = false;
    if (methods != nullptr && methods->is_array()) {
        for (const common::json::Value& entry : methods->items()) {
            std::uint32_t entry_tag = 0;
            if (!parse_tag_field(entry, "tag", entry_tag) ||
                entry_tag != tag) {
                continue;
            }
            method.tag = entry_tag;
            method.name = json_string(entry, "name");
            method.file = json_string(entry, "file");
            method.line = json_int(entry, "line");
            method.column = json_int(entry, "column");
            method.code_start = json_int(entry, "code_start");
            method.code_end = json_int(entry, "code_end");
            method_found = true;
            break;
        }
    }

    LookupStatement statement;
    bool statement_found = false;
    std::int64_t best_size = 0;
    if (method_found && statements != nullptr && statements->is_array()) {
        for (const common::json::Value& entry : statements->items()) {
            std::uint32_t entry_method = 0;
            if (!parse_tag_field(entry, "method_tag", entry_method) ||
                entry_method != tag) {
                continue;
            }
            const std::int64_t start = json_int(entry, "start");
            const std::int64_t end = json_int(entry, "end");
            if (static_cast<std::int64_t>(offset) < start ||
                static_cast<std::int64_t>(offset) >= end) {
                continue;
            }
            const std::int64_t size = end - start;
            // 选包含 offset 的最小范围；同范围取更深的（start 更大）。
            if (statement_found &&
                (size > best_size ||
                 (size == best_size && start <= statement.start))) {
                continue;
            }
            statement.method_tag = entry_method;
            statement.start = start;
            statement.end = end;
            statement.file = json_string(entry, "file");
            statement.line = json_int(entry, "line");
            statement.column = json_int(entry, "column");
            statement.kind = json_string(entry, "kind");
            parse_tag_field(entry, "ref_tag", statement.ref_tag);
            statement.ref_name = json_string(entry, "ref_name");
            statement.text = json_string(entry, "text");
            statement_found = true;
            best_size = size;
        }
    }

    const int exit_code = statement_found ? 0 : 1;
    // 0x25xxxxxx 等通常是变量/引用 TAG；错误行第一个数才是方法 TAG，
    // 且 LinkImage debug 已内联 `ecxx-debug: at file:line:col`。
    std::string tag_hint;
    if (!method_found && (tag >> 24) == 0x25u) {
        tag_hint =
            "0x25... 通常是变量/引用 TAG，不是方法 TAG；请用错误行第一个数"
            "的方法 TAG。内联 `ecxx-debug: at` 已给源码位置";
    }
    if (json_output) {
        print_lookup_json(context.out, map_path, tag, offset,
                          method_found ? &method : nullptr,
                          statement_found ? &statement : nullptr, exit_code,
                          tag_hint);
        return exit_code;
    }

    context.out << "debug-lookup: map=" << map_path << "\n";
    if (!method_found) {
        context.out << "debug-lookup: 未找到方法 " << hex_tag(tag) << "\n";
        if (!tag_hint.empty()) {
            context.out << "debug-lookup: 提示: " << tag_hint << "\n";
        }
        return 1;
    }
    context.out << "debug-lookup: method=" << hex_tag(method.tag) << " \""
                << method.name << "\" range=" << method.code_start << ".."
                << method.code_end;
    if (!method.file.empty()) {
        context.out << " file=" << method.file << ':' << method.line << ':'
                    << method.column;
    }
    context.out << "\n";
    if (!statement_found) {
        context.out << "debug-lookup: offset=" << offset
                    << " 不在任何语句范围（方法范围 " << method.code_start
                    << ".." << method.code_end << "）\n";
        return 1;
    }
    context.out << "debug-lookup: statement=" << statement.start << ".."
                << statement.end << " kind=" << statement.kind;
    if (statement.ref_tag != 0) {
        context.out << " ref=" << hex_tag(statement.ref_tag) << " \""
                    << statement.ref_name << "\"";
    }
    context.out << "\n";
    if (!statement.file.empty()) {
        context.out << "debug-lookup: at " << statement.file << ':'
                    << statement.line << ':' << statement.column << "\n";
    }
    if (!statement.text.empty()) {
        context.out << "debug-lookup: text: " << statement.text << "\n";
    }
    return 0;
}

}  // namespace ecxx::cli
