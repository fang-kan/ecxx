param(
    [ValidateSet('Debug', 'Release')]
    [string]$Config = 'Release',
    # 运行期窗口工具同样读 32 位窗口消息/句柄；默认与 ecxx 一致为 x86。
    [ValidateSet('x86', 'x64')]
    [string]$Arch = 'x86',
    [string[]]$ExtraFlags = @()
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$winctlDir = Join-Path $root 'tools\winctl'
$commonDir = Join-Path $root 'src\common'
$outDir = Join-Path $root 'build'
$outExe = Join-Path $outDir 'winctl.exe'

$gxx = $env:ECXX_GXX
if (-not $gxx) {
    foreach ($candidate in @('D:\soft\mingw32\bin\g++.exe',
                             'D:\soft\w64devkit\bin\g++.exe')) {
        if (Test-Path $candidate) { $gxx = $candidate; break }
    }
}
if (-not $gxx) {
    $cmd = Get-Command g++.exe -ErrorAction SilentlyContinue
    if ($cmd) { $gxx = $cmd.Source }
}
if (-not $gxx -or -not (Test-Path $gxx)) {
    throw "g++ not found: $gxx (set ECXX_GXX; 推荐 D:\soft\mingw32\bin\g++.exe)"
}

$flags = @('-std=c++20', '-Wall', '-Wextra', '-Wno-unused-parameter',
           '-Isrc', '-Itools/winctl')
if ($Arch -eq 'x86') {
    $machine = (& $gxx -dumpmachine 2>$null | Out-String).Trim()
    if ($LASTEXITCODE -ne 0 -or $machine -notmatch '^i[3-6]86') {
        throw "-Arch x86 requires an i686 toolchain; '$gxx' targets '$machine'. Set ECXX_GXX=D:\soft\mingw32\bin\g++.exe."
    }
    $flags += '-m32'
    $flags += '-Wl,--large-address-aware'
} else {
    $machine = (& $gxx -dumpmachine 2>$null | Out-String).Trim()
    if ($LASTEXITCODE -ne 0 -or $machine -notmatch 'x86_64') {
        throw "-Arch x64 requires a 64-bit toolchain; '$gxx' targets '$machine'."
    }
    $flags += '-m64'
}
if ($Config -eq 'Debug') {
    $flags += @('-O0', '-g')
} else {
    $flags += @('-O3', '-DNDEBUG')
}
# 与 ecxx 本体一致：不使用异常控制流程。
$flags += @('-fno-exceptions', '-fno-unwind-tables',
            '-fno-asynchronous-unwind-tables')
$flags += @('-static', '-static-libgcc', '-static-libstdc++')
$flags += $ExtraFlags

# winctl 只依赖自身源码 + common/json + common/encoding；不链接 ast/model/
# codegen/cli 等 ecxx 重模块。
$sources = @(Get-ChildItem -Path $winctlDir -Recurse -Filter '*.cpp' |
             Sort-Object FullName |
             ForEach-Object { $_.FullName })
$sources += @((Join-Path $commonDir 'json.cpp'),
              (Join-Path $commonDir 'encoding.cpp'))
if (-not (Test-Path $outDir)) {
    New-Item -ItemType Directory -Force -Path $outDir | Out-Null
}

Write-Host "winctl build ($Config, $Arch): $($sources.Count) file(s)"
$sw = [System.Diagnostics.Stopwatch]::StartNew()
Push-Location $root
try {
    & $gxx @flags -o $outExe @sources
    if ($LASTEXITCODE -ne 0) { throw "g++ failed with exit code $LASTEXITCODE" }
} finally {
    Pop-Location
}
$sw.Stop()
if (-not (Test-Path $outExe)) { throw "build finished but $outExe missing" }
$size = (Get-Item $outExe).Length
Write-Host ("OK  {0}  {1:N0} bytes  {2:N2}s" -f $outExe, $size, $sw.Elapsed.TotalSeconds)
