// ecxx — text 命令 TU 内部共享声明（B105-T4 纯移动拆分）
//
// 只放 text_commands_*.cpp 之间真正跨 TU 的 helper 声明。其它跨命令入口
// 与共享 helper 仍在 cli_internal.h；本头不进命令表、不导出符号。
#pragma once

#include "cli/cli_internal.h"

namespace ecxx::cli {

// 文本规格 → bind 规格：严格回环还要携带 0x0C 记录字段（大小/时间/flags/
// 区间/SHA256），供 t2e 写回与身份校验。定义见 text_commands_common.cpp。
std::vector<bind::ModuleSpec> to_bind_module_specs(
    const std::vector<text::ModuleSpec>& specs, bool declaration_only);

}  // namespace ecxx::cli
