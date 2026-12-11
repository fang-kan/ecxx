// ecxx — `dump-methods` 显示名派生 helper（text_emit_commands.cpp 定义）
//
// 未公开且缺名字的方法按所属程序集内的序号补 `子程序<k>`；缺名参数/局部
// 变量补 `参数<i>` / `局部变量<i>`。仅用于 dump 显示与文件名，不写回 `.e`、
// 不参与 t2e/编译。声明放在 tests 目录，供自测直接覆盖 helper 行为。
#pragma once

#include "model/program_segment.h"

#include <string>
#include <string_view>
#include <vector>

namespace ecxx::cli {

struct DumpDisplayNames {
    std::string method;
    std::vector<std::string> params;
    std::vector<std::string> locals;
};

// 空、全空白或含 U+FFFD（UTF-8 EF BF BD）视为缺名字。
bool is_missing_name(std::string_view name);

// 按给定方法顺序计算显示名：方法回退只在非公开且缺名时触发，k 在
// 同一 owner 内对触发回退的方法从 1 递增；参数/局部按 1 基下标回退。
std::vector<DumpDisplayNames> compute_dump_display_names(
    const std::vector<model::Method>& methods);

}  // namespace ecxx::cli
