// ecxx — 编译入口规则与结构化诊断（check/exe/ec/epk 共用）。
#include "cli/cli_internal.h"

namespace ecxx::cli {
namespace {


std::string entry_hex_tag(std::uint32_t tag) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "0x%08X", tag);
    return buffer;
}

EntryMethodCandidate method_candidate(const ast::Program& program,
                                      const ast::Method& method) {
    EntryMethodCandidate candidate;
    candidate.name = std::string(ast::string_at(program, method.name));
    candidate.file = std::string(ast::string_at(program, method.loc.file_id));
    candidate.line = method.loc.line;
    candidate.column = method.loc.column;
    candidate.tag = method.tag;
    candidate.plain_startup = candidate.name == "启动子程序";
    return candidate;
}

std::string method_location(const EntryMethodCandidate& candidate) {
    if (!candidate.file.empty() && candidate.line != 0) {
        std::string location = candidate.file;
        location += ':';
        location += std::to_string(candidate.line);
        location += ':';
        location += std::to_string(candidate.column);
        return location;
    }
    return "方法 \"" + candidate.name + "\" (TAG " +
           entry_hex_tag(candidate.tag) + ")";
}

std::string window_location(const EntryWindowCandidate& window, bool is_txt) {
    if (is_txt) {
        return "窗口/" + window.name + ".form.json:1";
    }
    return "窗口 \"" + window.name + "\" (TAG " + entry_hex_tag(window.tag) +
           ")";
}

void collect_startup_methods(const ast::Program& program,
                             std::vector<EntryMethodCandidate>& out) {
    for (const ast::Method& method : program.methods) {
        if (ast::string_at(program, method.name) != "_启动子程序") continue;
        out.push_back(method_candidate(program, method));
    }
}

void collect_windows(const model::WindowSet* windows, const char* name,
                     std::vector<EntryWindowCandidate>& out) {
    if (windows == nullptr) return;
    for (const model::WindowModel& window : windows->windows) {
        if (window.name != name) continue;
        out.push_back(EntryWindowCandidate{window.name, window.object_tag});
    }
}

std::size_t count_windows(const model::WindowSet* windows,
                          std::string_view name) {
    if (windows == nullptr) return 0;
    std::size_t count = 0;
    for (const model::WindowModel& window : windows->windows) {
        if (window.name == name) ++count;
    }
    return count;
}

std::string missing_startup_fix() {
    return "新增\n"
           "    .子程序 _启动子程序, 整数型\n"
           "        返回 (0)";
}

}  // namespace

EntryValidation validate_entry(const ast::Program& program, bool window_exe,
                               bool is_txt, const model::WindowSet* windows,
                               bool epk_hint) {
    EntryValidation result;
    result.is_txt = is_txt;
    const std::size_t startup_count =
        count_named_methods(program, "_启动子程序");
    const std::size_t startup_window_count =
        count_windows(windows, "_启动窗口");

    if (window_exe) {
        if (startup_count > 1) {
            result.ok = false;
            result.code = "ENTRY_AMBIGUOUS";
            result.summary = "找到多个入口";
            result.lines.push_back("`_启动子程序` 出现 " +
                                   std::to_string(startup_count) + " 次：");
            collect_startup_methods(program, result.methods);
            result.fix = "只保留一个 `_启动子程序`（删除其余同名方法）。";
            return result;
        }
        if (startup_window_count > 1) {
            result.ok = false;
            result.code = "ENTRY_AMBIGUOUS";
            result.summary = "找到多个入口";
            result.lines.push_back("`_启动窗口` 有 " +
                                   std::to_string(startup_window_count) +
                                   " 个：");
            collect_windows(windows, "_启动窗口", result.windows);
            result.fix = "只保留一个名为 `_启动窗口` 的窗口。";
            return result;
        }
        if (startup_count == 1 && startup_window_count == 1) {
            result.ok = false;
            result.code = "ENTRY_AMBIGUOUS";
            result.summary = "找到多个入口";
            result.lines.push_back(
                "`_启动子程序` 与 `_启动窗口` 只能保留一个：");
            collect_startup_methods(program, result.methods);
            collect_windows(windows, "_启动窗口", result.windows);
            result.fix =
                "二选一——删掉 `_启动子程序`（靠 `_启动窗口` 自动启动），"
                "或把该窗口改名后再用 `_启动子程序` 手动载入。";
            return result;
        }
        if (startup_count == 0 && startup_window_count == 0) {
            result.ok = false;
            result.code = "ENTRY_NOT_FOUND";
            result.summary = "找不到入口";
            result.lines.push_back(
                "窗口程序需要 `_启动子程序` 或 `_启动窗口`（二选一）；"
                "当前未找到。");
            // ENTRY_NOT_FOUND 不列候选方法/窗口（噪音）；仅提示无下划线的
            // `启动子程序` 这种常见误写。
            if (count_named_methods(program, "启动子程序") != 0) {
                result.lines.push_back(
                    "发现 `启动子程序`（无下划线），它不是入口；请改名为 "
                    "`_启动子程序`");
            }
            result.lines.push_back(
                "把主窗口命名为 `_启动窗口`，或新增 `_启动子程序`。");
            result.fix =
                "新增\n"
                "    .子程序 _启动子程序, 整数型\n"
                "        返回 (0)";
            return result;
        }
        return result;
    }

    // 控制台 / DLL / ec / epk：唯一 `_启动子程序`。
    if (startup_count == 0) {
        result.ok = false;
        result.code = "ENTRY_NOT_FOUND";
        result.summary = "找不到入口";
        result.lines.push_back(
            "需要且只能有一个 `_启动子程序`（整数型）；当前未找到。");
        if (epk_hint && startup_window_count != 0) {
            result.lines.push_back(
                "EPK 需要 `_启动子程序` 作为包入口，只有 `_启动窗口` "
                "不能直接打包。");
        }
        // ENTRY_NOT_FOUND 不列候选方法/窗口；只提示无下划线误写。
        if (count_named_methods(program, "启动子程序") != 0) {
            result.lines.push_back(
                "发现 `启动子程序`（无下划线），它不是入口；请改名为 "
                "`_启动子程序`");
        }
        result.fix = missing_startup_fix();
        return result;
    }
    if (startup_count > 1) {
        result.ok = false;
        result.code = "ENTRY_AMBIGUOUS";
        result.summary = "找到多个入口";
        result.lines.push_back("`_启动子程序` 出现 " +
                               std::to_string(startup_count) + " 次：");
        collect_startup_methods(program, result.methods);
        result.fix = "只保留一个 `_启动子程序`（删除其余同名方法）。";
        return result;
    }
    return result;
}

EntryValidation entry_error_module_project(std::string_view project) {
    EntryValidation result;
    result.ok = false;
    result.code = "EXE_MODULE_PROJECT";
    result.summary = "模块工程不能编译为 exe";
    result.lines.push_back(
        "程序类型 1000（易模块）不能用 exe 编译；请用 ec 或 epk。");
    result.fix = "改用：\n    ecxx ec " + std::string(project) +
                 " out.ec\n    ecxx epk " + std::string(project) +
                 " out.epk";
    return result;
}

void print_entry_validation(std::ostream& err, std::string_view command,
                            const EntryValidation& validation) {
    if (validation.ok) return;
    err << kProgramName << ": " << command << ": 错误 " << validation.code
        << ": " << validation.summary << "\n";
    for (const std::string& line : validation.lines) {
        err << "  " << line << "\n";
    }
    if (!validation.methods.empty()) {
        err << "  候选方法：\n";
        for (const EntryMethodCandidate& candidate : validation.methods) {
            err << "    " << method_location(candidate) << "  "
                << candidate.name;
            if (candidate.plain_startup) {
                err << "   ← 不是入口（缺少下划线）";
            }
            err << "\n";
        }
    }
    if (!validation.windows.empty()) {
        err << "  候选窗口：\n";
        for (const EntryWindowCandidate& window : validation.windows) {
            err << "    " << window_location(window, validation.is_txt)
                << "  窗口 `" << window.name << "`\n";
        }
    }
    if (!validation.fix.empty()) {
        err << "  修复：" << validation.fix << "\n";
    }
}

bind::BindDiagnostic entry_validation_diagnostic(
    const EntryValidation& validation) {
    bind::BindDiagnostic diagnostic;
    diagnostic.code = validation.code;
    diagnostic.severity = bind::Severity::Error;
    diagnostic.name = validation.summary;
    std::string message = validation.summary;
    for (const std::string& line : validation.lines) {
        message += "\n";
        message += line;
    }
    if (!validation.methods.empty()) {
        message += "\n候选方法：";
        for (const EntryMethodCandidate& candidate : validation.methods) {
            message += "\n  ";
            message += method_location(candidate);
            message += "  ";
            message += candidate.name;
            if (candidate.plain_startup) {
                message += "   ← 不是入口（缺少下划线）";
            }
        }
    }
    if (!validation.windows.empty()) {
        message += "\n候选窗口：";
        for (const EntryWindowCandidate& window : validation.windows) {
            message += "\n  窗口 ";
            message += window.name;
        }
    }
    if (!validation.fix.empty()) {
        message += "\n修复：";
        message += validation.fix;
    }
    diagnostic.message = std::move(message);
    if (!validation.methods.empty()) {
        const EntryMethodCandidate& first = validation.methods.front();
        diagnostic.file = first.file;
        diagnostic.line = first.line;
        diagnostic.column = first.column;
        diagnostic.method_tag = first.tag;
    } else if (!validation.windows.empty()) {
        diagnostic.file = "窗口/" + validation.windows.front().name +
                          ".form.json";
        diagnostic.line = 1;
    }
    for (const EntryMethodCandidate& candidate : validation.methods) {
        bind::Candidate item;
        item.kind = "方法";
        item.name = candidate.name;
        item.tag = candidate.tag;
        item.detail = method_location(candidate);
        diagnostic.candidates.push_back(std::move(item));
    }
    for (const EntryWindowCandidate& window : validation.windows) {
        bind::Candidate item;
        item.kind = "窗口";
        item.name = window.name;
        item.tag = window.tag;
        item.detail = "窗口 `" + window.name + "`";
        diagnostic.candidates.push_back(std::move(item));
    }
    return diagnostic;
}

}  // namespace ecxx::cli
