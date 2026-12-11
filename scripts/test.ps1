# 回归入口。
#   默认（约 3s）：只跑 ecxx --self-test 快速子集，不跑 difftest。
#   -Full        ：--self-test --full + difftest 快速子集
#                  （tools/harvest/probes 的 10 个基础探针，约 11s）。
#   -Difftest    ：显式跑 difftest 全量用例集（基础 10 + tests/difftest/cases/w30
#                  的 15 个 W30-lite 探针 + tests/difftest/cases/b109 的 30 个
#                  B109 高频构造探针）；与 -Full 同用时只跑全量，避免重复。
#   -SkipBuild   ：不重建，直接使用 build\ecxx.exe。
# 任一自测或 difftest 失败（DIFF/ERROR）都会以非 0 退出。
param(
    [switch]$SkipBuild,
    [switch]$Difftest,
    [switch]$Full
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $root 'build\ecxx.exe'

if (-not $SkipBuild) {
    & (Join-Path $PSScriptRoot 'build.ps1')
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
if (-not (Test-Path $exe)) { throw "ecxx.exe not found: $exe" }

Write-Host '== self-test =='
$selfTestArgs = @('--self-test')
if ($Full) { $selfTestArgs += '--full' }
& $exe @selfTestArgs
$selfTest = $LASTEXITCODE

$diffExitCode = 0
if ($Difftest) {
    # 显式 difftest：基础 10 + W30-lite 15 + B109 30，共 55 个探针。
    Write-Host '== difftest (full: 10 base + 15 w30-lite + 30 b109) =='
    & (Join-Path $PSScriptRoot 'difftest.ps1') `
        -Samples @('tools/harvest/probes', 'tests/difftest/cases/w30',
                   'tests/difftest/cases/b109')
    $diffExitCode = $LASTEXITCODE
}
elseif ($Full) {
    # -Full 快速子集：只跑 10 个基础探针，控制全量时长。
    Write-Host '== difftest (fast subset: 10 base probes) =='
    & (Join-Path $PSScriptRoot 'difftest.ps1') `
        -Samples @('tools/harvest/probes') -Jobs 4
    $diffExitCode = $LASTEXITCODE
}

if ($selfTest -ne 0) { exit $selfTest }
exit $diffExitCode
