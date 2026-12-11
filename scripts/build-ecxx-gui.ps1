param(
    [ValidateSet('Debug', 'Release')]
    [string]$Config = 'Release',
    # GUI 小工具与主工具链保持一致：默认 i686/PE32。
    [ValidateSet('x86', 'x64')]
    [string]$Arch = 'x86',
    [string[]]$ExtraFlags = @()
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$guiDir = Join-Path $root 'tools\ecxx-gui'
$outDir = Join-Path $root 'build'
$outExe = Join-Path $outDir 'ecxx-gui.exe'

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
           '-DUNICODE', '-D_UNICODE', '-Itools/ecxx-gui')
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
# GUI 子系统：WinMain 入口（内部一律用宽字符 API/GetCommandLineW）。
# 除 -mwindows 外再显式指定 --subsystem,windows，避免工具链默认回落到 CUI。
$flags += @('-mwindows', '-Wl,--subsystem,windows', '-fno-exceptions')
$flags += @('-static', '-static-libgcc', '-static-libstdc++')
$flags += $ExtraFlags

$sources = @(Get-ChildItem -Path $guiDir -Recurse -Filter '*.cpp' |
             Sort-Object FullName |
             ForEach-Object { $_.FullName })
if ($sources.Count -eq 0) { throw "no sources under $guiDir" }
if (-not (Test-Path $outDir)) {
    New-Item -ItemType Directory -Force -Path $outDir | Out-Null
}

$libs = @('-lshell32', '-lgdi32', '-lcomdlg32', '-luser32', '-lkernel32')
Write-Host "ecxx-gui build ($Config, $Arch): $($sources.Count) file(s)"
$sw = [System.Diagnostics.Stopwatch]::StartNew()
Push-Location $root
try {
    & $gxx @flags -o $outExe @sources @libs
    if ($LASTEXITCODE -ne 0) { throw "g++ failed with exit code $LASTEXITCODE" }
} finally {
    Pop-Location
}
$sw.Stop()
if (-not (Test-Path $outExe)) { throw "build finished but $outExe missing" }
$size = (Get-Item $outExe).Length
Write-Host ("OK  {0}  {1:N0} bytes  {2:N2}s" -f $outExe, $size, $sw.Elapsed.TotalSeconds)
