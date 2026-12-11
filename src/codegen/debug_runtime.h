// ecxx — `--debug-build` 调试运行期桩（W37-P1/P2）
//
// 预编译 COFF（scripts/stub/debug_runtime_stub.c，由 scripts/gen_debug_stub.ps1
// 生成字节数组）与用户 app.obj 一起交给 VC2010 link.exe。桩提供：
//   _ecxx_debug_output_text / _ecxx_debug_pause / _ecxx_debug_assert /
//   _ecxx_debug_view（调试命令改道目标，cdecl 3 参命令 ABI）；spec
//   `调试输出` 不改道，走普通支持库命令。
//   _ecxx_debug_startup（_EStartup 钩子：错误管理器 + UEF）
// 发布版不生成/不链接该桩。
#pragma once

#include "common/result.h"

#include <string>
#include <string_view>

namespace ecxx::codegen {

// 把内嵌的调试运行期桩写入 obj_path；不调用外部编译器。
common::Result<std::string> compile_debug_runtime(std::string_view obj_path);

}  // namespace ecxx::codegen
