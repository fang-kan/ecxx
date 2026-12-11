# Build the small release executable: build\ecxx-slim.exe
#
# Thin wrapper around: scripts\build.ps1 -Slim
# (Release, x86, no --self-test; ~10 MB)
#
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build-release.ps1
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build-release.ps1 -Clean
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build-release.ps1 -Package
#
# -Clean    clean rebuild (-Slim -Clean)
# -Package  also create the dist directory/zip via package.ps1 -Slim
#
# Keep this file ASCII-only (PowerShell 5.1 reads BOM-less files as ANSI/GBK).
param(
    [switch]$Clean,
    [switch]$Package
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $PSScriptRoot 'build.ps1'
$packageScript = Join-Path $PSScriptRoot 'package.ps1'
$exe = Join-Path $root 'build\ecxx-slim.exe'

$buildArgs = @()
if ($Clean) { $buildArgs += '-Clean' }
& $build -Slim @buildArgs
$code = $LASTEXITCODE
if ($code -ne 0) { exit $code }

if (-not (Test-Path -LiteralPath $exe)) {
    Write-Host "build-release: missing $exe"
    exit 1
}
$size = (Get-Item -LiteralPath $exe).Length
Write-Host ("build-release: OK {0} ({1:N0} bytes)" -f $exe, $size)

if ($Package) {
    & $packageScript -Slim
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
exit 0
