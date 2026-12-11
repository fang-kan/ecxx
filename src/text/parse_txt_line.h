// ecxx — 单行文本代码（TextCode）解析：ECL 在编译期把 `.e` 的
// flags=0x40 文本行当源码语句解析（docs/reference/
// b101-consumer-diag-probes.md §4.1）。这里复用 parse_txt 的语句解析器，
// 把一行 UTF-8 文本解析成目标 Program arena 中的一条语句，供签绑定前
// 展开（bind::expand_text_code_syntax）。不参与 t2e/e2t 的输出。
#pragma once

#include "ast/ast.h"

#include <string_view>

namespace ecxx::text {

struct TextCodeLineResult {
    bool parsed = false;   // true = 语法上是一条合法语句
    ast::StmtId stmt = 0;  // 已复制进目标 Program 的语句
};

// 把 `line` 作为一条易语言源码语句解析到 `target` 的 arena（追加节点）。
// 语法失败返回 parsed=false，且不向 target 追加任何节点。
// `loc` 用于回填新节点的源位置（`.e` 文本行通常只有方法内偏移）。
TextCodeLineResult parse_text_code_line(ast::Program& target,
                                        std::string_view line,
                                        const ast::SourceLoc& loc);

}  // namespace ecxx::text
