// ecxx — `test`：严格 check 通过后，走 run 的 debug 编译 + 运行。
#include "cli/cli_internal.h"

#include "common/json.h"

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::cli {
namespace {

int test_usage_error(std::ostream& err, std::string_view message) {
    err << kProgramName << ": test: " << message << "\n"
        << "用法: " << kProgramName
        << " test <file.e|project_dir> [--out <exe>] [--timeout <秒>] "
           "[--json] [--quiet] [-- 程序参数...]\n";
    return 2;
}

bool parse_run_uint(std::string_view text, unsigned& value) {
    if (text.empty()) return false;
    unsigned parsed = 0;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') return false;
        parsed = parsed * 10u + static_cast<unsigned>(ch - '0');
        if (parsed > 86400u) return false;
    }
    value = parsed;
    return true;
}

std::string render_check_diagnostics(const common::json::Value& root) {
    std::string out;
    const common::json::Value* diagnostics = root.find("diagnostics");
    if (diagnostics == nullptr || !diagnostics->is_array()) return out;
    for (const common::json::Value& item : diagnostics->items()) {
        if (!item.is_object()) continue;
        const common::json::Value* file = item.find("file");
        const common::json::Value* line = item.find("line");
        const common::json::Value* column = item.find("column");
        std::string location;
        if (file != nullptr && file->is_string() &&
            !file->as_string().empty() && line != nullptr &&
            line->as_int64() > 0) {
            location = file->as_string() + ":" +
                       std::to_string(line->as_int64());
            if (column != nullptr && column->as_int64() > 0) {
                location += ":" + std::to_string(column->as_int64());
            }
        }
        if (!location.empty()) out += location + ": ";
        const common::json::Value* severity = item.find("severity");
        out += (severity != nullptr && severity->as_string() == "warning")
                   ? "warning "
                   : "error ";
        const common::json::Value* code = item.find("code");
        if (code != nullptr && code->is_string()) out += code->as_string();
        out += ": ";
        const common::json::Value* message = item.find("message");
        if (message != nullptr && message->is_string()) {
            out += message->as_string();
        }
        out += "\n";
    }
    return out;
}

}  // namespace

int test_command(CommandContext& context) {
    bool json_output = false;
    bool quiet = false;
    bool after_separator = false;
    unsigned timeout_seconds = 8;
    std::string encoding = "auto";
    std::string output_override;
    std::string input;
    std::vector<std::string> program_args;

    for (std::size_t i = 0; i < context.args.size(); ++i) {
        const std::string_view argument = context.args[i];
        if (after_separator) {
            program_args.emplace_back(argument);
            continue;
        }
        if (argument == "--") {
            after_separator = true;
        } else if (argument == "--json") {
            json_output = true;
        } else if (argument == "--quiet") {
            quiet = true;
        } else if (argument == "--debug-build") {
            // 兼容；test 固定 debug。
        } else if (argument == "--static") {
            return test_usage_error(
                context.err, "--static 不适用于 test（test 固定 --debug-build）");
        } else if (argument == "--out") {
            if (i + 1 >= context.args.size()) {
                return test_usage_error(context.err, "--out 需要路径");
            }
            output_override = std::string(context.args[++i]);
        } else if (argument.rfind("--out=", 0) == 0) {
            output_override = std::string(argument.substr(6));
        } else if (argument == "--timeout") {
            if (i + 1 >= context.args.size() ||
                !parse_run_uint(context.args[++i], timeout_seconds)) {
                return test_usage_error(context.err,
                                        "--timeout 需要非负整数秒");
            }
        } else if (argument.rfind("--timeout=", 0) == 0) {
            if (!parse_run_uint(argument.substr(10), timeout_seconds)) {
                return test_usage_error(context.err,
                                        "--timeout 需要非负整数秒");
            }
        } else if (argument == "--encoding") {
            if (i + 1 >= context.args.size()) {
                return test_usage_error(
                    context.err, "--encoding 需要 utf8|gbk|auto");
            }
            encoding = std::string(context.args[++i]);
            if (encoding != "utf8" && encoding != "gbk" &&
                encoding != "auto") {
                return test_usage_error(
                    context.err, "--encoding 需要 utf8|gbk|auto");
            }
        } else if (argument.rfind("--encoding=", 0) == 0) {
            encoding = std::string(argument.substr(11));
            if (encoding != "utf8" && encoding != "gbk" &&
                encoding != "auto") {
                return test_usage_error(
                    context.err, "--encoding 需要 utf8|gbk|auto");
            }
        } else if (!argument.empty() && argument.front() == '-') {
            std::ostringstream message;
            message << "未知选项 \"" << argument << "\"";
            return test_usage_error(context.err, message.str());
        } else if (input.empty()) {
            input = std::string(argument);
        } else {
            return test_usage_error(
                context.err,
                "多余的位置参数；程序参数请放在 `--` 之后");
        }
    }
    if (input.empty()) return test_usage_error(context.err, "缺少输入");
    if (!common::path_exists(input)) {
        return test_usage_error(context.err, "输入不存在: " + input);
    }

    // 1) 严格检查（与 check 同口径）。调用 `check --json` 并直接复用其
    //    errors/warnings 计数，避免文本行启发式导致 +1/重复计数。
    std::ostringstream check_out;
    std::ostringstream check_err;
    std::vector<std::string> check_args{input, "--json"};
    std::vector<std::string_view> check_views;
    check_views.reserve(check_args.size());
    for (const std::string& argument : check_args) {
        check_views.emplace_back(argument);
    }
    CommandContext check_context{"check", check_views, check_out, check_err};
    const int check_code = check_command(check_context);
    const std::string check_json = check_out.str();
    auto check_parsed = common::json::parse(check_json);
    std::int64_t check_errors = 0;
    std::int64_t check_warnings = 0;
    std::string check_render;
    if (check_parsed.ok() && check_parsed.value().is_object()) {
        const common::json::Value& root = check_parsed.value();
        if (const common::json::Value* errors = root.find("errors");
            errors != nullptr) {
            check_errors = std::max<std::int64_t>(0, errors->as_int64());
        }
        if (const common::json::Value* warnings = root.find("warnings");
            warnings != nullptr) {
            check_warnings = std::max<std::int64_t>(0, warnings->as_int64());
        }
        check_render = render_check_diagnostics(root);
    } else if (check_code != 0) {
        check_errors = 1;
        check_render = check_json + check_err.str();
    }

    if (check_code != 0) {
        if (json_output) {
            using common::json::Value;
            Value root = Value::object();
            root.set("schema", Value::string("ecxx-test/1"));
            root.set("ok", Value::boolean(false));
            Value check = Value::object();
            check.set("errors", Value::integer(check_errors));
            check.set("warnings", Value::integer(check_warnings));
            check.set("stdout", Value::string(check_render));
            check.set("stderr", Value::string(check_err.str()));
            root.set("check", std::move(check));
            root.set("run", Value::object());
            context.out << common::json::serialize(root, 2) << "\n";
        } else {
            context.err << check_render;
        }
        return check_code;
    }

    // 2) check 通过：复用 run（debug 编译 + 运行 + 超时/编码）。
    if (!json_output) {
        // 非 JSON：check 诊断先出，再把同一对 stdout/stderr 直接交给 run，
        // 子进程日志在运行过程中实时显示，不再等进程结束。
        if (!check_render.empty()) context.err << check_render;
        std::vector<std::string> live_args{"--label", "test", "--timeout",
                                           std::to_string(timeout_seconds)};
        if (quiet) live_args.emplace_back("--quiet");
        if (!output_override.empty()) {
            live_args.emplace_back("--out");
            live_args.push_back(output_override);
        }
        if (encoding != "auto") {
            live_args.emplace_back("--encoding");
            live_args.push_back(encoding);
        }
        live_args.push_back(input);
        if (!program_args.empty()) {
            live_args.emplace_back("--");
            for (const std::string& argument : program_args) {
                live_args.push_back(argument);
            }
        }
        std::vector<std::string_view> live_views;
        live_views.reserve(live_args.size());
        for (const std::string& argument : live_args) {
            live_views.emplace_back(argument);
        }
        CommandContext live_context{"test", live_views, context.out,
                                    context.err};
        return run_command(live_context);
    }

    // 3) JSON：保持完整捕获后一次性输出（run.stdout/stderr 字段不变）。
    std::vector<std::string> run_args{"--json", "--timeout",
                                      std::to_string(timeout_seconds)};
    if (!output_override.empty()) {
        run_args.emplace_back("--out");
        run_args.push_back(output_override);
    }
    if (encoding != "auto") {
        run_args.emplace_back("--encoding");
        run_args.push_back(encoding);
    }
    run_args.push_back(input);
    if (!program_args.empty()) {
        run_args.emplace_back("--");
        for (const std::string& argument : program_args) {
            run_args.push_back(argument);
        }
    }
    std::vector<std::string_view> run_views;
    run_views.reserve(run_args.size());
    for (const std::string& argument : run_args) {
        run_views.emplace_back(argument);
    }
    std::ostringstream run_out;
    std::ostringstream run_err;
    CommandContext run_context{"run", run_views, run_out, run_err};
    const int run_code = run_command(run_context);
    const std::string run_json = run_out.str();

    auto parsed = common::json::parse(run_json);
    if (!parsed.ok() || !parsed.value().is_object()) {
        const std::string error = "run 内部结果不是合法 JSON: " + run_json +
                                  run_err.str();
        if (json_output) {
            using common::json::Value;
            Value root = Value::object();
            root.set("schema", Value::string("ecxx-test/1"));
            root.set("ok", Value::boolean(false));
            Value check = Value::object();
            check.set("errors", Value::integer(check_errors));
            check.set("warnings", Value::integer(check_warnings));
            check.set("stdout", Value::string(check_render));
            check.set("stderr", Value::string(check_err.str()));
            root.set("check", std::move(check));
            Value run = Value::object();
            run.set("exe", Value::string(""));
            run.set("exit_code", Value::integer(run_code));
            run.set("timed_out", Value::boolean(false));
            run.set("stdout", Value::string(""));
            run.set("stderr", Value::string(error));
            root.set("run", std::move(run));
            context.out << common::json::serialize(root, 2) << "\n";
        } else {
            context.err << "test: " << error << "\n";
        }
        return run_code;
    }

    const common::json::Value& run_root = parsed.value();
    const common::json::Value* run_ok = run_root.find("ok");
    const common::json::Value* compile = run_root.find("compile");
    const common::json::Value* run_exit = run_root.find("exit_code");
    const common::json::Value* timed_out = run_root.find("timed_out");
    const common::json::Value* run_stdout = run_root.find("stdout");
    const common::json::Value* run_stderr = run_root.find("stderr");
    std::string exe_path;
    if (compile != nullptr && compile->is_object()) {
        if (const common::json::Value* exe = compile->find("exe");
            exe != nullptr && exe->is_string()) {
            exe_path = exe->as_string();
        }
    }
    const bool run_success = run_ok != nullptr && run_ok->as_bool();
    const std::int64_t exit_code =
        run_exit != nullptr ? run_exit->as_int64() : run_code;
    const bool did_timeout = timed_out != nullptr && timed_out->as_bool();
    const std::string child_stdout =
        run_stdout != nullptr && run_stdout->is_string()
            ? run_stdout->as_string()
            : std::string();
    const std::string child_stderr =
        run_stderr != nullptr && run_stderr->is_string()
            ? run_stderr->as_string()
            : std::string();

    if (json_output) {
        using common::json::Value;
        Value root = Value::object();
        root.set("schema", Value::string("ecxx-test/1"));
        root.set("ok", Value::boolean(run_success));
        Value check = Value::object();
        check.set("errors", Value::integer(check_errors));
        check.set("warnings", Value::integer(check_warnings));
        check.set("stdout", Value::string(check_render));
        check.set("stderr", Value::string(check_err.str()));
        root.set("check", std::move(check));
        Value run = Value::object();
        run.set("exe", Value::string(exe_path));
        run.set("exit_code", Value::integer(exit_code));
        run.set("timed_out", Value::boolean(did_timeout));
        run.set("stdout", Value::string(child_stdout));
        run.set("stderr", Value::string(child_stderr));
        root.set("run", std::move(run));
        context.out << common::json::serialize(root, 2) << "\n";
        return static_cast<int>(exit_code);
    }

    return static_cast<int>(exit_code);
}

}  // namespace ecxx::cli
