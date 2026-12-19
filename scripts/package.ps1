# Build a release directory + zip from build/ecxx.exe.
# Layout: <OutDir>/ecxx-<version>-win32/{ecxx.exe, run-exe-timeout.ps1,
#         AGENTS.md, CLAUDE.md, README.md}
# 详细说明并入 `ecxx --help`；AGENTS.md/CLAUDE.md 是给 AI/自动化的入口
# 说明（同内容，与 exe 同目录），源模板为 scripts/agent-entry.md。
# Usage: powershell -NoProfile -ExecutionPolicy Bypass -File scripts\package.ps1
#        [-OutDir dist] [-Version 0.1.13]
param(
    [string]$OutDir = "dist",
    [string]$Version = "",
    # 发布瘦身版（plan G5）：打包 build\ecxx-slim.exe，目录/zip 名加 -slim。
    [switch]$Slim
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$exeName = if ($Slim) { "ecxx-slim.exe" } else { "ecxx.exe" }
$exe = Join-Path $root ("build\" + $exeName)
if (-not (Test-Path -LiteralPath $exe)) {
    if ($Slim) {
        Write-Host "package: missing build\ecxx-slim.exe (run scripts\build.ps1 -Slim first)"
    } else {
        Write-Host "package: missing build\ecxx.exe (run scripts\build.ps1 first)"
    }
    exit 1
}
if (-not $Version) {
    $raw = (& $exe --version) -join " "
    $Version = ($raw -replace '^\s*ecxx\s+', '').Trim()
}
if (-not $Version) { $Version = "0.1.13" }

$suffix = if ($Slim) { "-slim" } else { "" }
$name = "ecxx-$Version-win32$suffix"
$outDirAbs = Join-Path $root $OutDir
$publishDir = Join-Path $outDirAbs $name
if (Test-Path -LiteralPath $publishDir) {
    Remove-Item -Recurse -Force $publishDir
}
New-Item -ItemType Directory -Force -Path $publishDir | Out-Null

# Program plus the timeout wrapper; usage lives in `ecxx --help`.
Copy-Item -LiteralPath $exe -Destination (Join-Path $publishDir $exeName)
Copy-Item -LiteralPath (Join-Path $root "scripts\run-exe-timeout.ps1") `
    -Destination (Join-Path $publishDir "run-exe-timeout.ps1")

# AI/自动化入口说明：与 exe 同目录，两个文件名内容相同。
$agentEntry = Join-Path $root "scripts\agent-entry.md"
if (-not (Test-Path -LiteralPath $agentEntry)) {
    throw "package: missing scripts\agent-entry.md"
}
foreach ($entryName in @("AGENTS.md", "CLAUDE.md")) {
    Copy-Item -LiteralPath $agentEntry `
        -Destination (Join-Path $publishDir $entryName)
}

# 项目说明（用户要求）：与 exe 同目录。
$readme = Join-Path $root "README.md"
if (-not (Test-Path -LiteralPath $readme)) {
    throw "package: missing README.md at repo root"
}
Copy-Item -LiteralPath $readme -Destination (Join-Path $publishDir "README.md")

# Keep a zip of the same directory for distribution.
$zip = Join-Path $outDirAbs "$name.zip"
if (Test-Path -LiteralPath $zip) { Remove-Item -Force $zip }
Compress-Archive -LiteralPath $publishDir -DestinationPath $zip -CompressionLevel Optimal

$packedVersion = (& (Join-Path $publishDir $exeName) --version) -join " "
$sha = (Get-FileHash -Algorithm SHA256 -LiteralPath $zip).Hash
$size = (Get-Item -LiteralPath $zip).Length
Write-Host "publish: $publishDir"
Write-Host "package: $zip"
Write-Host "version: $packedVersion"
Write-Host "size: $size bytes"
Write-Host "sha256: $sha"
Write-Host "contents:"
Get-ChildItem -LiteralPath $publishDir | ForEach-Object { Write-Host ("  " + $_.Name) }
