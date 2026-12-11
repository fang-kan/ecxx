#include "cli/cli_json.h"

namespace ecxx::cli {
namespace {

bool is_space(char ch) {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

bool is_ident_char(char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
           (ch >= '0' && ch <= '9') || ch == '_';
}

int hex_digit(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

std::string_view trim_view(std::string_view text) {
    while (!text.empty() && is_space(text.front())) text.remove_prefix(1);
    while (!text.empty() && is_space(text.back())) text.remove_suffix(1);
    return text;
}

std::string trim_copy(std::string_view text) {
    return std::string(trim_view(text));
}

// 只解析整数（十进制，或 0x 前缀十六进制）；小数（如 elapsed=1.234ms）、
// 路径（declaration=C:\...) 等一律跳过，避免污染 stats。
bool parse_integer_token(std::string_view text, std::int64_t& out) {
    if (text.empty()) return false;
    bool negative = false;
    std::size_t index = 0;
    if (text[0] == '-') {
        negative = true;
        index = 1;
    }
    if (index >= text.size()) return false;
    std::int64_t value = 0;
    if (index + 1 < text.size() && text[index] == '0' &&
        (text[index + 1] == 'x' || text[index + 1] == 'X')) {
        index += 2;
        if (index >= text.size()) return false;
        for (; index < text.size(); ++index) {
            const int digit = hex_digit(text[index]);
            if (digit < 0) return false;
            value = value * 16 + digit;
        }
    } else {
        for (; index < text.size(); ++index) {
            const char ch = text[index];
            if (ch < '0' || ch > '9') return false;
            value = value * 10 + (ch - '0');
        }
    }
    out = negative ? -value : value;
    return true;
}

// 第一行非空 stdout：四个命令的摘要行都先于可选 --dump 输出。
std::string_view first_non_empty_line(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size()) {
        std::size_t end = text.find('\n', begin);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view line =
            trim_view(text.substr(begin, end - begin));
        if (!line.empty()) return line;
        begin = end + 1;
    }
    return {};
}

// 解析摘要行里的整数 `key=value` 片段（如 `files=2 bytes=534`）。
void parse_stats_line(std::string_view line, common::json::Value& stats) {
    std::size_t index = 0;
    while (index < line.size()) {
        while (index < line.size() && is_space(line[index])) ++index;
        const std::size_t start = index;
        while (index < line.size() && !is_space(line[index])) ++index;
        const std::string_view token = line.substr(start, index - start);
        const std::size_t equals = token.find('=');
        if (equals == std::string_view::npos || equals == 0 ||
            equals + 1 >= token.size()) {
            continue;
        }
        const std::string_view key = token.substr(0, equals);
        const std::string_view value = token.substr(equals + 1);
        bool key_ok = !key.empty();
        for (const char ch : key) {
            if (!is_ident_char(ch)) {
                key_ok = false;
                break;
            }
        }
        if (!key_ok) continue;
        std::int64_t number = 0;
        if (!parse_integer_token(value, number)) continue;
        if (stats.find(key) != nullptr) continue;  // 保留首个同名键
        stats.set(std::string(key), common::json::Value::integer(number));
    }
}

// `warning:` 形态（注意不能只匹配 "warning"，否则 `--verbose-warnings`
// 这类选项文案会被误判为告警）；中文 `警告` 同理。
bool is_warning_line(std::string_view line) {
    return line.find("warning:") != std::string_view::npos ||
           line.find("警告") != std::string_view::npos;
}

// 从 `error[CODE]:` 中抽取稳定代码。
std::string error_code_from_line(std::string_view line) {
    const std::size_t open = line.find("error[");
    if (open != std::string_view::npos) {
        const std::size_t close = line.find(']', open + 6);
        if (close != std::string_view::npos && close > open + 6) {
            return std::string(line.substr(open + 6, close - open - 6));
        }
    }
    // 结构化入口诊断：`错误 ENTRY_NOT_FOUND: ...`。
    const std::size_t marker = line.find("错误 ");
    if (marker != std::string_view::npos) {
        std::size_t position = marker + 7;  // "错误 " UTF-8
        const std::size_t begin = position;
        while (position < line.size()) {
            const char ch = line[position];
            const bool code_char =
                (ch >= 'A' && ch <= 'Z') || ch == '_' ||
                (ch >= '0' && ch <= '9');
            if (!code_char) break;
            ++position;
        }
        if (position > begin && position < line.size() &&
            line[position] == ':') {
            return std::string(line.substr(begin, position - begin));
        }
    }
    return {};
}

void append_diagnostics(std::string_view text, bool success,
                        common::json::Value& diagnostics) {
    std::size_t begin = 0;
    while (begin <= text.size()) {
        std::size_t end = text.find('\n', begin);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view line = trim_view(text.substr(begin, end - begin));
        if (!line.empty()) {
            std::string code = error_code_from_line(line);
            std::string severity;
            if (!code.empty()) {
                severity = "error";
            } else if (is_warning_line(line)) {
                severity = "warning";
                code = "WARNING";
            } else if (success) {
                // 成功时 stderr 上的非告警行是信息（groups=/阶段耗时等），
                // 不能误报为 error。
                severity = "info";
                code = "INFO";
            } else {
                severity = "error";
                code = "ERROR";
            }
            common::json::Value item = common::json::Value::object();
            item.set("severity", common::json::Value::string(severity));
            item.set("code", common::json::Value::string(std::move(code)));
            item.set("message", common::json::Value::string(std::string(line)));
            diagnostics.push(std::move(item));
        }
        if (end == text.size()) break;
        begin = end + 1;
    }
}

std::string first_error_line(std::string_view text, int exit_code) {
    std::size_t begin = 0;
    while (begin < text.size()) {
        std::size_t end = text.find('\n', begin);
        if (end == std::string_view::npos) end = text.size();
        const std::string line = trim_copy(text.substr(begin, end - begin));
        if (!line.empty()) return line;
        begin = end + 1;
    }
    return "命令失败（exit_code=" + std::to_string(exit_code) + "）";
}

}  // namespace

bool has_json_flag(std::span<const std::string_view> args) {
    for (const std::string_view argument : args) {
        if (argument == "--json") return true;
    }
    return false;
}

void strip_json_flag(std::span<const std::string_view> args,
                     std::vector<std::string_view>& forwarded) {
    forwarded.clear();
    forwarded.reserve(args.size());
    for (const std::string_view argument : args) {
        if (argument == "--json") continue;
        forwarded.push_back(argument);
    }
}

std::vector<std::string> tool_json_positionals(
    std::span<const std::string_view> args,
    std::span<const std::string_view> value_options) {
    std::vector<std::string> positional;
    positional.reserve(args.size());
    bool expect_value = false;
    bool after_terminator = false;
    for (const std::string_view argument : args) {
        if (expect_value) {
            expect_value = false;
            continue;
        }
        if (!after_terminator && argument == "--") {
            after_terminator = true;
            continue;
        }
        if (!after_terminator && !argument.empty() && argument.front() == '-') {
            bool takes_value = false;
            for (const std::string_view option : value_options) {
                if (argument == option) {
                    takes_value = true;
                    break;
                }
            }
            if (takes_value) expect_value = true;
            continue;  // `--opt=value` 已自吞；其它选项无值。
        }
        positional.emplace_back(argument);
    }
    return positional;
}

int run_tool_json(CommandContext& context,
                  std::span<const std::string_view> forwarded_args,
                  int (*impl)(CommandContext&), ToolJsonRequest request) {
    std::ostringstream captured_out;
    std::ostringstream captured_err;
    CommandContext inner{context.name, forwarded_args, captured_out,
                         captured_err};
    const int exit_code = impl(inner);
    const std::string out_text = captured_out.str();
    const std::string err_text = captured_err.str();

    using common::json::Value;
    const bool ok = exit_code == 0;
    Value root = Value::object();
    root.set("schema", Value::string("ecxx-tool/1"));
    root.set("ok", Value::boolean(ok));
    root.set("command", Value::string(std::string(request.command)));
    root.set("input", Value::string(request.input.empty()
                                        ? std::string()
                                        : absolute_path(request.input)));
    if (request.output.empty()) {
        root.set("output", Value::null());
    } else {
        root.set("output", Value::string(absolute_path(request.output)));
    }

    Value outputs = Value::array();
    if (ok) {
        const auto add_output = [&outputs](const std::string& path) {
            if (path.empty()) return;
            const std::string absolute = absolute_path(path);
            if (common::path_exists(absolute)) {
                outputs.push(Value::string(absolute));
            }
        };
        add_output(request.output);
        for (const std::string& extra : request.extra_outputs) {
            add_output(extra);
        }
    }
    root.set("outputs", std::move(outputs));

    Value stats = Value::object();
    parse_stats_line(first_non_empty_line(out_text), stats);
    root.set("stats", std::move(stats));

    Value diagnostics = Value::array();
    append_diagnostics(err_text, ok, diagnostics);
    root.set("diagnostics", std::move(diagnostics));

    if (!ok) {
        root.set("error",
                 Value::string(first_error_line(err_text, exit_code)));
    }

    context.out << common::json::serialize(root, 2) << "\n";
    return exit_code;
}

}  // namespace ecxx::cli
