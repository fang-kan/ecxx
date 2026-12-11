# ecxx — 支持库窗口单元属性动态读/写批量性能基线（一次性 bench）
#
# 依赖 tmp/e2t-client/窗口/*.form.json（由 e2t 转出，约 760 个真实控件块）。
# 以 ECXX_WINPROP_BENCH=1 触发内置 W5e.winprop_client_batch 用例：同一进程、
# 同一隐藏宿主窗口，对每个控件块执行
#   read  = CreateUnit(block) + 逐属性 GetPropertyData
#   write = CreateUnit(block) + GetAllPropertyData（无属性更新，重序列化）
# 只对已实测可安全 CreateUnit 的库（krnln/iext/eGrid/iext3/iext5）探测；
# 其它库控件跳过并计数。
#
# 用法:
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts/bench-winprop.ps1
param([int]$TimeoutSec = 180)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $root 'build\ecxx.exe'
if (-not (Test-Path $exe)) {
    throw "找不到 $exe；请先运行 scripts/build.ps1"
}
$work = Join-Path $root 'tmp\probe-run'
New-Item -ItemType Directory -Force -Path $work | Out-Null
$stdout = Join-Path $work 'winprop-bench-generated.txt'
$stderr = Join-Path $work 'winprop-bench-generated.err.txt'
$env:ECXX_WINPROP_BENCH = '1'
$wrapper = Join-Path $root 'scripts\run-exe-timeout.ps1'
& $wrapper -Exe $exe -Arguments @('--self-test') -TimeoutSec $TimeoutSec `
    -StdOut $stdout -StdErr $stderr | Out-Null
$code = $LASTEXITCODE
if (Test-Path -LiteralPath $stdout) {
    Get-Content -LiteralPath $stdout -Encoding UTF8 |
        Select-String -Pattern 'WINPROP_BATCH|W5E:FAIL|W5E:OK'
}
exit $code
