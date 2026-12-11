# 生成预编译调试版运行期桩（W37-P1/P2）。
#
# 仅开发期使用：把 scripts/stub/debug_runtime_stub.c 用 i686 gcc 编译成
# 32 位 COFF，再把字节数组写入 scripts/stub/debug_runtime_stub_inc.h。
# ecxx.exe 编译 `--debug-build` 工程时直接使用内嵌的预编译桩，不再调用
# 外部 gcc。
#
# 离线/无 i686 gcc 的机器：生成物已随仓库提供，构建 ecxx 无需本脚本。
# 只有修改 debug_runtime_stub.c 后才需要重新运行本脚本。
param(
    [string]$Compiler = ''
)

$ErrorActionPreference = 'Stop'
$stubDir = Join-Path $PSScriptRoot 'stub'
$source = Join-Path $stubDir 'debug_runtime_stub.c'
$object = Join-Path $stubDir 'debug_runtime_stub.obj'
$header = Join-Path $stubDir 'debug_runtime_stub_inc.h'

if (-not $Compiler) {
    $Compiler = $env:ECXX_CC
    if (-not $Compiler) {
        foreach ($candidate in @('D:\soft\mingw32\bin\i686-w64-mingw32-gcc.exe',
                                 'D:\soft\mingw32\bin\gcc.exe')) {
            if (Test-Path $candidate) { $Compiler = $candidate; break }
        }
    }
}
if (-not (Test-Path $Compiler)) {
    throw "i686 gcc not found: $Compiler (set ECXX_CC or -Compiler)"
}
if (-not (Test-Path $source)) { throw "stub source not found: $source" }

$flags = @(
    '-m32', '-O2', '-Wall', '-Wextra', '-Wno-unused-parameter',
    '-ffreestanding', '-fno-builtin',
    '-fno-stack-protector', '-mno-stack-arg-probe',
    '-fno-asynchronous-unwind-tables',
    '-fno-tree-loop-distribute-patterns'
)
& $Compiler @flags -c $source -o $object
if ($LASTEXITCODE -ne 0) {
    throw "stub compile failed with exit code $LASTEXITCODE"
}

$bytes = [System.IO.File]::ReadAllBytes($object)
$text = New-Object System.Text.StringBuilder
[void]$text.Append("// 由 scripts/gen_debug_stub.ps1 生成，请勿手改。`n")
[void]$text.Append("// 源: scripts/stub/debug_runtime_stub.c`n")
[void]$text.Append("#pragma once`n")
[void]$text.Append("`n#include <cstddef>`n`n")
[void]$text.Append("namespace ecxx::codegen::detail {`n`n")
[void]$text.Append("inline constexpr unsigned char kDebugRuntimeStub[] = {`n")
for ($i = 0; $i -lt $bytes.Length; $i += 16) {
    $line = New-Object System.Text.StringBuilder
    [void]$line.Append('    ')
    $end = [Math]::Min($i + 16, $bytes.Length)
    for ($k = $i; $k -lt $end; ++$k) {
        [void]$line.Append(('0x{0:x2},' -f $bytes[$k]))
        if ($k + 1 -lt $end) { [void]$line.Append(' ') }
    }
    [void]$text.Append($line.ToString() + "`n")
}
[void]$text.Append("};`n`n")
[void]$text.Append("inline constexpr std::size_t kDebugRuntimeStubSize =`n")
[void]$text.Append("    sizeof(kDebugRuntimeStub);`n`n")
[void]$text.Append("}  // namespace ecxx::codegen::detail`n")

[System.IO.File]::WriteAllText(
    $header, $text.ToString(), (New-Object System.Text.UTF8Encoding($false)))
Write-Host ("OK  {0}  {1:N0} bytes -> {2}" -f $object, $bytes.Length, $header)
