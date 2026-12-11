# 生成预编译动态支持库运行期桩（W22a1）。
#
# 仅开发期使用：把 scripts/stub/dynamic_runtime_stub.c 用 i686 gcc 编译成
# 32 位 COFF，再把字节数组写入 scripts/stub/dynamic_runtime_stub_inc.h。
# ecxx.exe 编译用户工程时直接使用内嵌的预编译桩，不再调用外部 gcc。
#
# 离线/无 i686 gcc 的机器：生成物已随仓库提供，构建 ecxx 无需本脚本。
# 只有修改 dynamic_runtime_stub.c 后才需要重新运行本脚本。
# 批 81（C81-1a）：-Independent 用同一源文件编译独立编译桩（解包根
# %TEMP%\<outlibdir>、每次重写、ECL 失败文案）。默认（不加开关）继续
# 生成 --dynamic 外部定位桩；预编译产物随仓库提供，构建 ecxx 不需要本脚本。
# 批 81（C81-2）：-LoaderDllExtract 编译独立 DLL loader 解包桩
# （scripts/stub/loader_dll_extract.c），由 src/codegen/loader.cpp 合并进
# loader DLL；默认（不加开关）继续生成 --dynamic 外部定位桩。
param(
    [string]$Compiler = '',
    [switch]$Independent,
    [switch]$LoaderDllExtract,
    [switch]$LoaderExeExtract,
    [switch]$LoaderUef,
    [switch]$LoaderDbwin
)

$ErrorActionPreference = 'Stop'
$stubDir = Join-Path $PSScriptRoot 'stub'

if ($LoaderDllExtract -and $LoaderExeExtract) {
    throw '-LoaderDllExtract 与 -LoaderExeExtract 不能同时使用'
}
if ($LoaderDbwin) {
    # LinkImage `--debug-build` DBWIN 转发桩：只在调试 exe loader 中合并；
    # 发布版不引用，字节不变。
    $source = Join-Path $stubDir 'loader_dbwin_stub.c'
    $object = Join-Path $stubDir 'loader_dbwin_stub.obj'
    $header = Join-Path $stubDir 'loader_dbwin_stub_inc.h'
    $symbolName = 'kLoaderDbwinStub'
} elseif ($LoaderUef) {
    # LinkImage `--debug-build` 启动期 UEF 桩（T4b）：只在调试 loader 中
    # 合并；发布版不引用，字节不变。
    $source = Join-Path $stubDir 'loader_uef_stub.c'
    $object = Join-Path $stubDir 'loader_uef_stub.obj'
    $header = Join-Path $stubDir 'loader_uef_stub_inc.h'
    $symbolName = 'kLoaderUefStub'
} elseif ($LoaderExeExtract) {
    # 批 81（C81-1b）：独立 exe loader 变体。写失败验证（debug 非模态）
    # 只在 exe 变体启用，DLL 变体字节/行为保持不变。
    $source = Join-Path $stubDir 'loader_dll_extract.c'
    $object = Join-Path $stubDir 'loader_exe_extract.obj'
    $header = Join-Path $stubDir 'loader_exe_extract_inc.h'
    $symbolName = 'kLoaderExeExtractStub'
} elseif ($LoaderDllExtract) {
    $source = Join-Path $stubDir 'loader_dll_extract.c'
    $object = Join-Path $stubDir 'loader_dll_extract.obj'
    $header = Join-Path $stubDir 'loader_dll_extract_inc.h'
    $symbolName = 'kLoaderDllExtractStub'
} else {
    $source = Join-Path $stubDir 'dynamic_runtime_stub.c'
    $suffix = if ($Independent) { '_independent' } else { '' }
    $object = Join-Path $stubDir ("dynamic_runtime_stub{0}.obj" -f $suffix)
    $header = Join-Path $stubDir ("dynamic_runtime_stub{0}_inc.h" -f $suffix)
    $symbolName = if ($Independent) {
        'kDynamicRuntimeStubIndependent'
    } else {
        'kDynamicRuntimeStub'
    }
}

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
    '-m32', '-O2', '-Wall', '-Wextra',
    '-ffreestanding', '-fno-builtin',
    '-fno-stack-protector', '-mno-stack-arg-probe',
    '-fno-asynchronous-unwind-tables',
    '-fno-tree-loop-distribute-patterns'
)
if ($Independent) { $flags += '-DECXX_INDEPENDENT_STUB=1' }
if ($LoaderExeExtract) { $flags += '-DECXX_LOADER_VERIFY_WRITES=1' }
& $Compiler @flags -c $source -o $object
if ($LASTEXITCODE -ne 0) {
    throw "stub compile failed with exit code $LASTEXITCODE"
}

$bytes = [System.IO.File]::ReadAllBytes($object)
$text = New-Object System.Text.StringBuilder
[void]$text.Append("// 由 scripts/gen_dynamic_stub.ps1 生成，请勿手改。`n")
[void]$text.Append(
    ("// 源: scripts/stub/{0}`n" -f (Split-Path $source -Leaf)))
[void]$text.Append("#pragma once`n")
[void]$text.Append("`n#include <cstddef>`n`n")
[void]$text.Append("namespace ecxx::codegen::detail {`n`n")
[void]$text.Append(
    ("inline constexpr unsigned char {0}[] = {{`n" -f $symbolName))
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
[void]$text.Append(
    ("inline constexpr std::size_t {0}Size =`n" -f $symbolName))
[void]$text.Append(("    sizeof({0});`n`n" -f $symbolName))
[void]$text.Append("}  // namespace ecxx::codegen::detail`n")

[System.IO.File]::WriteAllText(
    $header, $text.ToString(), (New-Object System.Text.UTF8Encoding($false)))
Write-Host ("OK  {0}  {1:N0} bytes -> {2}" -f $object, $bytes.Length, $header)
