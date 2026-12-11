/* 由 ecxx 生成：LinkImage `--debug-build` 的 DBWIN 调试输出转发桩。
 *
 * 构建期以 i686 gcc 编译为 32 位 COFF，字节内嵌在 ecxx.exe 中；编译
 * `--debug-build` 的 LinkImage exe（默认/独立）时，由 loader 机器码在进入
 * krnln/LinkImage 之前合并其 .text/.rdata 并调用：
 *
 *   ecxx_loader_start_dbwin(ctx, handle)
 *     ctx    = loader .data 中预留的 sizeof(ECXX_DBWIN_CONTEXT) 字节
 *     handle = GetStdHandle(STD_OUTPUT_HANDLE)
 *
 * 这样 krnln 197 `输出调试文本` 与 spec `调试输出` 只写 ODS 的路径也能在
 * 控制台看到。发布版不合并本桩，loader 字节不变。
 *
 * 约定：不使用 CRT（-ffreestanding/-fno-builtin），只使用 kernel32；
 * 不使用静态变量（loader 合并器要求 .data/.bss 为空），状态全部在 ctx。
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "dbwin_forward.inc"

int __cdecl ecxx_loader_start_dbwin(ECXX_DBWIN_CONTEXT* ctx, HANDLE output) {
    return ecxx_dbwin_start(ctx, output);
}
