// ecxx — EPK（易包）声明 `.ec` 生成（W35，G6 从 codegen 下移到 writer）
//
// EPK 本体就是裸 LinkImage（见 codegen/link_image.h）；本模块只负责 ECL
// `-p` 同时产出的“声明 `.ec`”：
//
//   段序固定 0x200 / 0x100 / 0x400 / 0x300 / [0x0D] / 0x08 / 0x07
//   * 0x200 改写为 系统 5.6、工程 1.7、+0x10=3；程序类型 1000（模块）
//     改写为 0，其余类型按 ECL 实测原样保留；0x300[0] = 源值 + 1；
//   * 0x100 第 1 个长度串（模块名）改写为输出基名，其余串与尾部原样复制；
//   * 0x400 常量集合 = 本工程公开常量（flags&2）+ `继续公开` 模块再导出
//     （flags 取源 `.ec` 的 2/18）；导入常量（flags=4）不导出；
//   * 0x300 只含公开普通方法（attr&8、非类程序集）、公开结构类型
//     （flag&1）、公开 DLL（flag&2）；全局变量与类一律不写；
//     方法六段固定 19B 空桩 `6A 00 00 00 00 FF FF ... 36 01`；
//   * 0x0D 每个公开方法一个 lenstr(输出模块名)，无公开方法则整段省略；
//   * 0x0B 公开动作：声明 `.ec` 不写（ECL `-p` 实测 public_actions=0；
//     声明不导出 0x49 类程序集，源 0x0B 会成为悬空公开类）。源 0x0B 仍
//     用于 LinkPlan 公开类保活（exported_class_tags）；
//   * 0x08 固定 6B 0，0x07 空段。
//
// 依据：docs/reference/epk-generation-plan.md §3、docs/reference/epk.md §3。
#pragma once

#include "ast/ast.h"
#include "common/result.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace ecxx::writer {

// C24-7（b24-epk-prune §3.2）：声明 `.ec` 会公开的类 TAG 集合。与
// emit_declaration_ec 的 0x0B 公开动作同口径：源容器存在 0x0B 记录时只取
// action=1；无源容器/无公开动作时回退 attr&1 的 0x49 类程序集；模块导入
// 合成的 internal_stub 类不计入。LinkPlan 的 Module 类裁剪用该集合整类
// 保活公开类，避免外部消费者命中槽桩。
std::unordered_set<std::uint32_t> exported_class_tags(
    const ast::Program& program,
    std::span<const std::uint8_t> source_container);

// 由（未裁剪的）模块 AST 生成声明 `.ec` 字节。
//   module_name     输出 EPK 基名（ECL 用作 0x0D 段内容与程序集备注）。
//   source_container 源 `.e/.ec` 原始字节；为空时按无源工程生成。
//   imported_method_tags 0x0C 模块导入的方法 TAG；这些方法不属于本工程
//     公开接口，不写入声明（ECL `-p` 只声明本工程公开方法）。
//   reexport_const_tags/flags `继续公开` 模块的公开常量（消费者 TAG 与源
//     `.ec` flags 2/18）；这些常量按源 flags 再导出，导入常量 flags=4 不导出。
// 注意：本函数会 move `program.arena`（调用方之后不得再使用 program）。
common::Result<std::vector<std::uint8_t>> emit_declaration_ec(
    ast::Program& program, std::string_view module_name,
    std::span<const std::uint8_t> source_container,
    const std::vector<std::uint32_t>* imported_method_tags = nullptr,
    const std::vector<std::uint32_t>& reexport_const_tags = {},
    const std::vector<std::uint32_t>& reexport_const_flags = {});

}  // namespace ecxx::writer
