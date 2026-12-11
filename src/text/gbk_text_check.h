// ecxx — 文本工程 GBK 可表示性校验（t2e / check / exe 共用）
//
// 文本工程最终要写进 `.e`/PE 的字段以 GBK(CP936) 落盘。这里集中遍历与
// t2e 写 `.e` 相同的文本来源（声明名/备注、字符串字面量、块备注、窗口/
// 控件/菜单名、form.json 文本属性、工程名/描述/作者、模块记录名/路径），
// 给出统一的定位诊断。默认严格：发现不可表示字符即失败；`--lossy-gbk`
// 时由调用方开启 common::GbkLossyScope 做 '?' 替换并输出警告。
#pragma once

#include "ast/ast.h"
#include "common/encoding.h"
#include "model/window_model.h"
#include "text/project_meta.h"

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <string>
#include <vector>

namespace ecxx::text {

struct ParseTxtWindow;

// 一个文本字段中的 GBK 不可表示问题（每个字段一条，count 为字符数）。
struct GbkTextIssue {
    std::string file;        // 工程相对路径（空=未知）
    std::uint32_t line = 0;  // 1 基；0=未知
    std::string subject;     // 如 `方法「反向并更新」`
    std::string field;       // 如 `备注`
    std::string message;     // common::format_gbk_unencodable 的完整文案
    std::size_t count = 0;   // 该字段不可表示字符数
    std::vector<common::GbkUnencodable> bad;  // 去重后的前几个码点
};

struct GbkTextScan {
    std::vector<GbkTextIssue> issues;
    std::size_t total_characters = 0;

    bool empty() const noexcept { return issues.empty(); }
};

// 扫描与 t2e 落盘相同的文本来源。windows/meta/txt_windows 可空。
// 只读，不改变 AST/窗口模型。
GbkTextScan scan_gbk_text(const ast::Program& program,
                          const model::WindowSet* windows = nullptr,
                          const ProjectMeta* meta = nullptr,
                          const std::vector<ParseTxtWindow>* txt_windows =
                              nullptr);

// `文件:行: 方法「x」备注 ...`；无位置时省略前缀。
std::string format_gbk_issue_line(const GbkTextIssue& issue);

// `--lossy-gbk` 警告：默认最多列前 limit 条，末尾汇总替换字符数。
// 行文本含 `warning:`，`--json` 包装层会归入 warning diagnostics。
void print_gbk_lossy_warnings(std::ostream& err, std::string_view label,
                              const GbkTextScan& scan, bool verbose = false,
                              std::size_t limit = 50);

}  // namespace ecxx::text
