// ecxx — 命令行入口（参数解析、命令表、分发）
#pragma once

#include "ast/ast.h"

#include <chrono>
#include <iosfwd>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::cli {

inline constexpr std::string_view kProgramName = "ecxx";
inline constexpr std::string_view kVersion = "0.1.13";

// args 为不含程序名的 UTF-8 参数。
// startup 用于 --self-test 的启动耗时基准；默认从调用时刻算起。
int run(const std::vector<std::string>& args, std::ostream& out, std::ostream& err,
        std::chrono::steady_clock::time_point startup =
            std::chrono::steady_clock::now());

// 窗口嵌入分析用的静态 `载入(窗口X)` 收集（含表达式位置的 CallExpr 形态）。
// 暴露给自测与诊断；运行期路径由 StartupWindowScan 内部使用同一实现。
std::vector<ast::Ref> collect_static_window_load_refs(
    const ast::Program& program, ast::StmtId body);

}  // namespace ecxx::cli
