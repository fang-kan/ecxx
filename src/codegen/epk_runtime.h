// ecxx — `--epk-dispatch` 运行期 EPK 加载/派发桩（G2）
//
// 预编译 COFF（scripts/stub/epk_runtime_stub.c，由 scripts/gen_epk_stub.ps1
// 生成字节数组）与用户 app.obj 一起交给 VC2010 link.exe。桩提供：
//   ecxx_epk_after_load / ecxx_epk_after_load_data（挂接 658/659）
//   __ecxx_epk_dispatch（声明式模块方法派发，尾跳转 EPK 导出入口）
// 默认关闭；只有 CLI `--epk-dispatch` 才把本 OBJ 加入链接。
#pragma once

#include "common/result.h"

#include <string>
#include <string_view>

namespace ecxx::codegen {

// 把内嵌的运行期桩写入 obj_path；不调用外部编译器。
common::Result<std::string> compile_epk_runtime(std::string_view obj_path);

// G3：生成 krnln 运行期命令表 OBJ（`--epk-dispatch` 消费者链接时使用）。
// 表下标 = krnln 命令 index，表项 = `_krnln_fn*` 静态入口；不可调用的
// 命令填 0。同节还写入 krnln GUID/主次版本（运行期校验 EPK 库描述）与
// 表长。`debug_build` 写入 `__ecxx_epk_debug_build`（1=派发错误不弹窗、
// stderr + exit 3）。元数据从本机 krnln.fne 按需读取，不使用预生成 JSON。
common::Result<std::string> compile_epk_krnln_table(
    std::string_view obj_path, bool debug_build = false);

}  // namespace ecxx::codegen
