#include "text/gbk_text_check.h"

#include "common/json.h"
#include "text/parse_txt.h"

#include <algorithm>
#include <ostream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace ecxx::text {
namespace {

using ast::Program;
using common::GbkUnencodable;

bool has_non_ascii(std::string_view text) {
    for (const char ch : text) {
        if (static_cast<unsigned char>(ch) >= 0x80) return true;
    }
    return false;
}

std::string string_of(const Program& program, ast::StringId id) {
    return std::string(ast::string_at(program, id));
}

std::string quoted_subject(const char* kind, std::string_view name) {
    std::string subject(kind);
    if (!name.empty()) {
        subject += "「";
        subject += name;
        subject += "」";
    }
    return subject;
}

void add_issue(GbkTextScan& scan, std::string_view text, std::string file,
               std::uint32_t line, std::string subject, std::string field) {
    if (text.empty() || !has_non_ascii(text)) return;
    // 快速路径：整串严格转换（不受 --lossy-gbk 线程开关影响）。常见的
    // 中文文本一次 Windows API 调用即可判定，无需逐码点。
    if (common::utf8_to_gbk_strict(text).ok()) return;
    std::size_t replaced = 0;
    std::vector<common::GbkLossyReplacement> replacements;
    auto lossy = common::utf8_to_gbk_lossy(text, &replaced, &replacements);
    if (lossy.ok() && replaced == 0) return;
    GbkTextIssue issue;
    issue.file = std::move(file);
    issue.line = line;
    issue.subject = std::move(subject);
    issue.field = std::move(field);
    if (!lossy.ok()) {
        issue.message = "文本不是合法 UTF-8（" + lossy.status().message() + "）";
        issue.count = 1;
    } else {
        issue.message = common::format_gbk_unencodable(text);
        if (issue.message.empty()) {
            issue.message = "文本含 GBK 无法表示的字符";
        }
        issue.count = replaced == 0 ? 1 : replaced;
        std::unordered_set<char32_t> seen;
        for (const common::GbkLossyReplacement& replacement : replacements) {
            if (!seen.insert(replacement.code_point).second) continue;
            issue.bad.push_back(GbkUnencodable{replacement.code_point,
                                              replacement.byte_offset,
                                              replacement.char_index});
            if (issue.bad.size() >= 8) break;
        }
        if (issue.bad.empty()) {
            if (const auto first = common::find_gbk_unencodable(text)) {
                issue.bad.push_back(*first);
            }
        }
    }
    scan.total_characters += issue.count;
    scan.issues.push_back(std::move(issue));
}

void scan_source_loc(const Program& program, ast::SourceLoc loc,
                     std::string_view text, std::string subject,
                     std::string field, GbkTextScan& scan) {
    const std::string file =
        loc.file_id != 0 ? string_of(program, loc.file_id) : std::string();
    add_issue(scan, text, file, loc.line, std::move(subject), std::move(field));
}

bool stmt_range_in(const ast::Range& range, std::size_t size) {
    return range.begin <= size && range.count <= size - range.begin;
}

bool expr_range_in(const ast::Range& range, std::size_t size) {
    return range.begin <= size && range.count <= size - range.begin;
}

void scan_expr_tree(const ast::Program& program, ast::ExprId id,
                    const std::string& subject, GbkTextScan& scan,
                    int depth);
void scan_stmt_tree(const ast::Program& program, ast::StmtId id,
                    const std::string& subject, GbkTextScan& scan,
                    int depth);

void scan_stmt_child_range(const ast::Program& program, ast::Range range,
                           const std::string& subject, GbkTextScan& scan,
                           int depth) {
    if (!stmt_range_in(range, program.arena.stmt_children.size())) return;
    for (std::uint32_t i = 0; i < range.count; ++i) {
        const ast::StmtId child = program.arena.stmt_children[range.begin + i];
        if (depth >= 512) return;
        scan_stmt_tree(program, child, subject, scan, depth + 1);
    }
}

void scan_expr_child_range(const ast::Program& program, ast::Range range,
                           const std::string& subject, GbkTextScan& scan,
                           int depth) {
    if (!expr_range_in(range, program.arena.expr_children.size())) return;
    for (std::uint32_t i = 0; i < range.count; ++i) {
        scan_expr_tree(program, program.arena.expr_children[range.begin + i],
                       subject, scan, depth + 1);
    }
}

void scan_expr_tree(const ast::Program& program, ast::ExprId id,
                    const std::string& subject, GbkTextScan& scan,
                    int depth) {
    if (id == 0 || depth >= 512) return;
    const ast::Expr* expr = ast::expr_at(program, id);
    if (expr == nullptr) return;
    if (expr->kind == ast::ExprKind::Literal &&
        expr->lit_kind == static_cast<std::uint8_t>(ast::LitKind::Text) &&
        expr->text != 0 && expr->kids.count == 0) {
        scan_source_loc(program, expr->loc, string_of(program, expr->text),
                        subject, "文本常量", scan);
    }
    scan_expr_child_range(program, expr->kids, subject, scan, depth);
    scan_expr_tree(program, expr->expr_a, subject, scan, depth + 1);
    scan_expr_tree(program, expr->expr_b, subject, scan, depth + 1);
}

void scan_stmt_tree(const ast::Program& program, ast::StmtId id,
                    const std::string& subject, GbkTextScan& scan,
                    int depth) {
    if (id == 0 || depth >= 512) return;
    const ast::Stmt* stmt = ast::stmt_at(program, id);
    if (stmt == nullptr) return;
    const bool raw = stmt->kind == ast::StmtKind::RawStmt ||
                     stmt->kind == ast::StmtKind::TextCode;
    if (!raw && stmt->text != 0) {
        scan_source_loc(program, stmt->loc, string_of(program, stmt->text),
                        subject, "备注", scan);
    }
    switch (stmt->kind) {
        case ast::StmtKind::Block:
            scan_stmt_child_range(program, stmt->kids, subject, scan, depth);
            break;
        case ast::StmtKind::If:
        case ast::StmtKind::IfTrue:
        case ast::StmtKind::Loop: {
            scan_expr_child_range(program, stmt->kids, subject, scan, depth);
            scan_stmt_child_range(program, stmt->kids2, subject, scan, depth);
            if (stmt->kind == ast::StmtKind::Loop) {
                scan_expr_child_range(program, stmt->kids3, subject, scan,
                                      depth);
            } else {
                scan_stmt_child_range(program, stmt->kids3, subject, scan,
                                      depth);
            }
            break;
        }
        case ast::StmtKind::Judge: {
            scan_expr_child_range(program, stmt->kids, subject, scan, depth);
            scan_stmt_child_range(program, stmt->kids3, subject, scan, depth);
            if (stmt_range_in(stmt->kids2, program.arena.cases.size())) {
                for (std::uint32_t i = 0; i < stmt->kids2.count; ++i) {
                    const ast::Case& item =
                        program.arena.cases[stmt->kids2.begin + i];
                    if (item.text != 0) {
                        scan_source_loc(program, ast::SourceLoc{},
                                        string_of(program, item.text), subject,
                                        "分支备注", scan);
                    }
                    scan_expr_child_range(program, item.cond, subject, scan,
                                          depth);
                    scan_stmt_child_range(program, item.body, subject, scan,
                                          depth);
                }
            }
            break;
        }
        default:
            scan_expr_child_range(program, stmt->kids, subject, scan, depth);
            break;
    }
    scan_expr_tree(program, stmt->expr_a, subject, scan, depth + 1);
    scan_expr_tree(program, stmt->expr_b, subject, scan, depth + 1);
}

void scan_window_models(const model::WindowSet* windows,
                        const std::vector<ParseTxtWindow>* txt_windows,
                        GbkTextScan& scan) {
    if (windows == nullptr) return;
    for (std::size_t i = 0; i < windows->windows.size(); ++i) {
        const model::WindowModel& window = windows->windows[i];
        const std::string file =
            txt_windows != nullptr && i < txt_windows->size()
                ? (*txt_windows)[i].relative_path
                : std::string();
        const std::string window_subject = quoted_subject("窗口", window.name);
        add_issue(scan, window.name, file, 0, window_subject, "名称");
        add_issue(scan, window.remark, file, 0, window_subject, "备注");
        for (const model::Control& control : window.controls) {
            const std::string subject = quoted_subject("控件", control.name);
            add_issue(scan, control.name, file, 0, subject, "名称");
            add_issue(scan, control.marker, file, 0, subject, "标记");
        }
        for (const model::Menu& menu : window.menus) {
            const std::string subject = quoted_subject("菜单", menu.name);
            add_issue(scan, menu.name, file, 0, subject, "名称");
            add_issue(scan, menu.text, file, 0, subject, "文本");
        }
    }
}

// form.json 的文本属性（标题/列表项目/字体名等）最终也会以 GBK 编码。
// 只扫字符串值；名称/标记/扩展数据/原始标识/事件已由模型/AST 覆盖。
bool skip_json_key(std::string_view key) {
    static const char* const kSkip[] = {
        "名称", "标记", "扩展数据", "原始标识", "事件", "条目序号",
        "索引", "地址", "类型", "短名",  // 标识/数值类
    };
    for (const char* item : kSkip) {
        if (key == item) return true;
    }
    return false;
}

void scan_json_value(const common::json::Value& value, std::string_view key,
                     std::string_view file, GbkTextScan& scan) {
    if (value.is_string()) {
        if (skip_json_key(key)) return;
        std::string field = key.empty() ? "form.json 文本" : std::string(key);
        add_issue(scan, value.as_string(), std::string(file), 0,
                  "窗口文件「" + std::string(file) + "」", std::move(field));
        return;
    }
    if (value.is_array()) {
        for (const common::json::Value& item : value.items()) {
            scan_json_value(item, key, file, scan);
        }
        return;
    }
    if (value.is_object()) {
        for (const auto& member : value.members()) {
            scan_json_value(member.second, member.first, file, scan);
        }
    }
}

void scan_txt_windows(const std::vector<ParseTxtWindow>* txt_windows,
                      GbkTextScan& scan) {
    if (txt_windows == nullptr) return;
    for (const ParseTxtWindow& window : *txt_windows) {
        auto parsed = common::json::parse(window.json);
        if (!parsed.ok() || !parsed.value().is_object()) continue;
        for (const auto& member : parsed.value().members()) {
            scan_json_value(member.second, member.first, window.relative_path,
                            scan);
        }
    }
}

}  // namespace

GbkTextScan scan_gbk_text(const ast::Program& program,
                          const model::WindowSet* windows,
                          const ProjectMeta* meta,
                          const std::vector<ParseTxtWindow>* txt_windows) {
    GbkTextScan scan;
    for (const ast::Assembly& assembly : program.assemblies) {
        const std::string name = string_of(program, assembly.name);
        const std::string subject = quoted_subject("程序集", name);
        scan_source_loc(program, assembly.loc, name, subject, "名称", scan);
        scan_source_loc(program, assembly.loc,
                        string_of(program, assembly.remark), subject, "备注",
                        scan);
    }
    for (const ast::Method& method : program.methods) {
        const std::string name = string_of(program, method.name);
        const std::string subject = quoted_subject("方法", name);
        scan_source_loc(program, method.loc, name, subject, "名称", scan);
        scan_source_loc(program, method.loc,
                        string_of(program, method.remark), subject, "备注",
                        scan);
    }
    for (const ast::VarDecl& var : program.vars) {
        const std::string name = string_of(program, var.name);
        const std::string subject = quoted_subject("变量", name);
        scan_source_loc(program, var.loc, name, subject, "名称", scan);
        scan_source_loc(program, var.loc, string_of(program, var.remark),
                        subject, "备注", scan);
    }
    for (const ast::ConstDecl& constant : program.consts) {
        const std::string name = string_of(program, constant.name);
        const std::string subject = quoted_subject("常量", name);
        scan_source_loc(program, constant.loc, name, subject, "名称", scan);
        scan_source_loc(program, constant.loc,
                        string_of(program, constant.remark), subject, "备注",
                        scan);
        scan_source_loc(program, constant.loc,
                        string_of(program, constant.text), subject, "文本",
                        scan);
    }
    for (const ast::TypeDecl& type : program.types) {
        const std::string name = string_of(program, type.name);
        const std::string subject = quoted_subject("数据类型", name);
        scan_source_loc(program, type.loc, name, subject, "名称", scan);
        scan_source_loc(program, type.loc, string_of(program, type.remark),
                        subject, "备注", scan);
    }
    for (const ast::DllDecl& dll : program.dlls) {
        const std::string name = string_of(program, dll.name);
        const std::string subject = quoted_subject("DLL", name);
        scan_source_loc(program, dll.loc, name, subject, "名称", scan);
        scan_source_loc(program, dll.loc, string_of(program, dll.remark),
                        subject, "备注", scan);
        scan_source_loc(program, dll.loc, string_of(program, dll.dll_name),
                        subject, "动态库文件名", scan);
        scan_source_loc(program, dll.loc, string_of(program, dll.func_name),
                        subject, "函数名", scan);
    }
    for (const ast::Window& window : program.windows) {
        const std::string name = string_of(program, window.name);
        const std::string subject = quoted_subject("窗口", name);
        scan_source_loc(program, ast::SourceLoc{}, name, subject, "名称",
                        scan);
        scan_source_loc(program, ast::SourceLoc{},
                        string_of(program, window.remark), subject, "备注",
                        scan);
    }
    for (const ast::StringId id : program.libraries) {
        const std::string name = string_of(program, id);
        add_issue(scan, name, {}, 0, quoted_subject("支持库", name), "名称");
    }
    for (const ast::StringId id : program.module_libraries) {
        const std::string name = string_of(program, id);
        add_issue(scan, name, {}, 0, quoted_subject("支持库", name), "名称");
    }

    // 字符串字面量与块/注释备注（Emitter 走 utf8_to_gbk 的同一批字段）。
    // 按方法体遍历，让诊断带方法名（mini_llm 的注释块归属 反向并更新）。
    for (const ast::Method& method : program.methods) {
        const ast::Stmt* body = ast::stmt_at(program, method.body);
        if (body == nullptr || body->kind != ast::StmtKind::Block) continue;
        const std::string subject =
            quoted_subject("方法", string_of(program, method.name));
        scan_stmt_child_range(program, body->kids, subject, scan, 0);
    }

    scan_window_models(windows, txt_windows, scan);
    scan_txt_windows(txt_windows, scan);

    if (meta != nullptr) {
        add_issue(scan, meta->name, {}, 0, "工程", "名称");
        add_issue(scan, meta->description, {}, 0, "工程", "描述");
        add_issue(scan, meta->author, {}, 0, "工程", "作者");
        for (const ModuleSpec& module : meta->modules) {
            const std::string subject = quoted_subject("模块", module.name);
            add_issue(scan, module.name, {}, 0, subject, "名称");
            add_issue(scan, module.path, {}, 0, subject, "路径");
        }
    }
    return scan;
}

std::string format_gbk_issue_line(const GbkTextIssue& issue) {
    std::string line;
    if (!issue.file.empty()) {
        line += issue.file;
        if (issue.line != 0) {
            line += ":";
            line += std::to_string(issue.line);
        }
        line += ": ";
    }
    line += issue.subject;
    line += issue.field;
    line += " ";
    line += issue.message;
    return line;
}

void print_gbk_lossy_warnings(std::ostream& err, std::string_view label,
                              const GbkTextScan& scan, bool verbose,
                              std::size_t limit) {
    std::size_t shown = 0;
    for (const GbkTextIssue& issue : scan.issues) {
        if (!verbose && shown >= limit) break;
        err << label << ": warning: lossy-gbk: " << issue.subject
            << issue.field << " 替换 " << issue.count << " 个字符（";
        if (issue.bad.empty()) {
            err << "不可表示字符";
        } else {
            for (std::size_t i = 0; i < issue.bad.size(); ++i) {
                if (i != 0) err << "/";
                err << "U+";
                static constexpr char kHex[] = "0123456789ABCDEF";
                const char32_t code_point = issue.bad[i].code_point;
                std::string digits;
                for (int shift = 20; shift >= 0; shift -= 4) {
                    digits.push_back(kHex[(code_point >> shift) & 0x0F]);
                }
                std::size_t begin = digits.find_first_not_of('0');
                if (begin == std::string::npos) begin = digits.size() - 1;
                while (digits.size() - begin < 4) --begin;
                err << digits.substr(begin);
            }
        }
        err << " → '?')\n";
        ++shown;
    }
    if (scan.total_characters == 0) return;
    err << label << ": warning: lossy-gbk: 共替换 "
        << scan.total_characters << " 个字符";
    if (shown < scan.issues.size()) {
        err << "（已省略 " << (scan.issues.size() - shown)
            << " 条，--verbose-warnings 查看全部）";
    }
    err << "\n";
}

}  // namespace ecxx::text
