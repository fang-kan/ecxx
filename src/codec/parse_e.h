// ecxx — .e → AST（段 5 字节码 + 六段 → 绑定态 AST）
//
// 依据 docs/reference/bytecode.md 与 docs/reference/ast-design.md §9。
// 单遍递归下降；未知字节生成本地 RawStmt/RawExpr 并继续，不丢方法；
// 每条语句/表达式写方法内偏移；段 0/1/2/3/4 逐条消费并校验。
#pragma once

#include <memory>

#include "ast/ast.h"
#include "common/result.h"
#include "model/program_segment.h"
#include "model/resource_segment.h"

namespace ecxx::codec {

struct ParseEOptions {
    // 是否解析方法体（false 只建声明，便于调试）。
    bool parse_bodies = true;
    // 是否按方法/变量/常量/支持库表回填 Ref.name。
    bool fill_names = true;
    // 是否收集诊断（CLI 默认打开；批量统计可关闭）。
    bool collect_diagnostics = true;
};

// 把程序段/资源段模型转换成绑定态 AST。
// 方法内部的字节码错误写入 Program.diagnostics 并保留部分树；
// 只有 Program/Resource 模型本身不可用时才返回 Status 失败。
common::Result<ast::Program> parse_e(
    const model::ProgramSegment& program,
    const model::ResourceSegment* resource = nullptr,
    const ParseEOptions& options = {});

// R15-9：增量/惰性方法体解析。
// `parse_e(..., options.parse_bodies=false)` 只建声明与方法头，随后按需用
// 本函数解析指定下标（`Program.methods` 下标）的方法体。方法体解析可分批
// 调用；`parse_e` 已在 `Program::method_model_indices` 记录模型映射。
// `method_indices` 中已解析（`body != 0`）的方法会被跳过，因此可安全重复
// 传入。调用方在全部批次结束后必须调用一次 `parse_e_finish_bodies` 补
// SourceLoc（每次 body 批量解析后调用也可以，但会更慢）。
common::Status parse_e_bodies(
    const model::ProgramSegment& program, ast::Program& result,
    const std::vector<std::uint32_t>& method_indices,
    const ParseEOptions& options = {});

// 分批解析的复用上下文：名称表只按 header AST 建一次（大模块数万变量时
// 每批重建会明显拖慢调用图闭包）。生命周期内 `result` 与 `program` 必须
// 保持有效且 `result` 不再新增声明。
class ParseEBodySession {
public:
    ParseEBodySession(const model::ProgramSegment& program,
                      ast::Program& result, const ParseEOptions& options = {});
    ~ParseEBodySession();
    ParseEBodySession(ParseEBodySession&&) noexcept;
    ParseEBodySession& operator=(ParseEBodySession&&) noexcept;
    ParseEBodySession(const ParseEBodySession&) = delete;
    ParseEBodySession& operator=(const ParseEBodySession&) = delete;

    // 解析 `result.methods` 中尚未解析（body==0）的指定下标。
    common::Status parse(const std::vector<std::uint32_t>& method_indices);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// 增量 body 解析收尾：为所有语句/表达式/Ref 补 `.e` 文件与字节偏移。
void parse_e_finish_bodies(ast::Program& result);

}  // namespace ecxx::codec
