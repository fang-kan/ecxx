// ecxx — t2e `--text-code`：把“回编会丢上下文”的叶子语句改写为
// flags=0x40 文本代码行（TextCode）。
//
// 背景：t2e 把文本工程编译成 `.e` 段 5 字节码后，某些表达式的语义依赖
// 文本解析期的类型/上下文推断（数组下标 vs 成员调用、接收者形态、
// 同运算符折叠链），`.e` 字节码本身携带的证据不足，回编（parse_e→bind→
// codegen）可能还原成不同 AST。把这些叶子语句按原始源码行写成 TextCode，
// 让 ECL/ecxx 在读取 `.e` 时重新按源码解析，即可恢复正确语义。
//
// 约束：
//  - 只改写叶子语句；块头（.如果/.判断/循环）保持字节码（单行 TextCode
//    无法表达块结构）。
//  - 默认 t2e 不调用；仅 `--text-code` 时启用，默认输出零变化。
#pragma once

#include "ast/ast.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace ecxx::text {

struct TextCodeRewriteStats {
    std::size_t statements = 0;       // 已改写为 TextCode 的叶子语句数
    std::size_t missing_source = 0;   // 命中但取不到源码行（保持原样）
    std::size_t chain_index = 0;      // 下标表达式为调用
    std::size_t complex_receiver = 0; // 接收者/链调用接收者非简单变量
    std::size_t operator_chain = 0;   // 同运算符折叠链（>=3 操作数）
};

// method_modules 与 program.methods 平行：非 0 表示来自导入模块，跳过。
// project_dir 用于按 stmt.loc 读取原始源码行（UTF-8）。
TextCodeRewriteStats rewrite_context_dependent_statements(
    ast::Program& program, std::string_view project_dir,
    std::span<const std::uint16_t> method_modules, bool all = false);

}  // namespace ecxx::text
