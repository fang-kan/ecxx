# ecxx AI/脚本调用冒烟：验证 --json 契约、退出码与产物。
# 用法：
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\ai-smoke.ps1
#   ... -Exe build\ecxx.exe -OutDir tmp\ai-smoke
# 只使用仓库内文本 fixture，不依赖外部样本；失败以非 0 退出。
param(
    [string]$Exe = "",
    [string]$Winctl = "",
    [string]$OutDir = ""
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $Exe) { $Exe = Join-Path $root 'build\ecxx.exe' }
if (-not $Winctl) { $Winctl = Join-Path $root 'build\winctl.exe' }
if (-not $OutDir) { $OutDir = Join-Path $root 'tmp\ai-smoke' }
if (-not (Test-Path $Exe)) { throw "ecxx.exe not found: $Exe" }

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$project = Join-Path $root 'tests\fixtures\r17\console'
if (-not (Test-Path $project)) { throw "missing fixture: $project" }

$failures = New-Object System.Collections.Generic.List[string]
function Check([bool]$Condition, [string]$Name, [string]$Detail = "") {
    if ($Condition) {
        Write-Host "PASS $Name"
    } else {
        Write-Host "FAIL $Name $Detail"
        $failures.Add($Name)
    }
}

function Invoke-Ecxx([string[]]$Arguments) {
    $stdout = Join-Path $OutDir ("stdout-" + [guid]::NewGuid().ToString("N") + ".txt")
    $stderr = Join-Path $OutDir ("stderr-" + [guid]::NewGuid().ToString("N") + ".txt")
    $process = Start-Process -FilePath $Exe -ArgumentList $Arguments `
        -NoNewWindow -Wait -PassThru `
        -RedirectStandardOutput $stdout -RedirectStandardError $stderr
    $outText = if (Test-Path $stdout) { Get-Content -Raw -Encoding UTF8 $stdout } else { "" }
    $errText = if (Test-Path $stderr) { Get-Content -Raw -Encoding UTF8 $stderr } else { "" }
    return [pscustomobject]@{
        Code = $process.ExitCode
        Out = $outText
        Err = $errText
    }
}

function Invoke-Winctl([string[]]$Arguments) {
    $stdout = Join-Path $OutDir ("stdout-" + [guid]::NewGuid().ToString("N") + ".txt")
    $stderr = Join-Path $OutDir ("stderr-" + [guid]::NewGuid().ToString("N") + ".txt")
    $process = Start-Process -FilePath $Winctl -ArgumentList $Arguments `
        -NoNewWindow -Wait -PassThru `
        -RedirectStandardOutput $stdout -RedirectStandardError $stderr
    $outText = if (Test-Path $stdout) { Get-Content -Raw -Encoding UTF8 $stdout } else { "" }
    $errText = if (Test-Path $stderr) { Get-Content -Raw -Encoding UTF8 $stderr } else { "" }
    return [pscustomobject]@{
        Code = $process.ExitCode
        Out = $outText
        Err = $errText
    }
}

# 1) t2e：文本工程 -> .e
$ePath = Join-Path $OutDir 'console.e'
$r = Invoke-Ecxx @('t2e', $project, $ePath)
Check ($r.Code -eq 0) 't2e rc=0' "rc=$($r.Code) err=$($r.Err)"
Check (Test-Path $ePath) 't2e output exists'

# 2) check --json：stdout 必须是单个 JSON 对象
$r = Invoke-Ecxx @('check', $ePath, '--json')
Check ($r.Code -eq 0) 'check --json rc=0' "rc=$($r.Code)"
$checkJson = $null
try { $checkJson = $r.Out | ConvertFrom-Json -ErrorAction Stop } catch { }
Check ($null -ne $checkJson) 'check --json parses'
if ($null -ne $checkJson) {
    Check ($checkJson.schema -eq 'ecxx-check/1') 'check schema'
    Check ([bool]$checkJson.ok) 'check ok=true'
    Check ([int]$checkJson.stats.methods -ge 1) 'check stats.methods >= 1'
}

# 3) exe --json：stdout 单 JSON、outputs 存在、产物可执行
$exePath = Join-Path $OutDir 'console.exe'
$r = Invoke-Ecxx @('exe', '--json', $ePath, $exePath)
Check ($r.Code -eq 0) 'exe --json rc=0' "rc=$($r.Code)"
$exeJson = $null
try { $exeJson = $r.Out | ConvertFrom-Json -ErrorAction Stop } catch { }
Check ($null -ne $exeJson) 'exe --json parses'
if ($null -ne $exeJson) {
    Check ($exeJson.schema -eq 'ecxx-cli/1') 'exe schema'
    Check ([bool]$exeJson.ok) 'exe ok=true'
    Check ([int]$exeJson.exit_code -eq 0) 'exe exit_code=0'
    Check ($exeJson.command -eq 'exe') 'exe command field'
    $outputs = @($exeJson.outputs)
    Check ($outputs.Count -ge 1) 'exe outputs non-empty'
    if ($outputs.Count -ge 1) {
        Check (Test-Path $outputs[0]) 'exe output exists' $outputs[0]
    }
}
Check (Test-Path $exePath) 'exe file exists'

# 4) exe --quiet：成功时 stdout 为空
$quietOut = Join-Path $OutDir 'console-quiet.exe'
$r = Invoke-Ecxx @('exe', '--quiet', $ePath, $quietOut)
Check ($r.Code -eq 0) 'exe --quiet rc=0' "rc=$($r.Code)"
Check ([string]::IsNullOrWhiteSpace($r.Out)) 'exe --quiet stdout empty'

# 5) 负例：不存在的输入，--json 仍输出 JSON，ok=false，rc=3
$r = Invoke-Ecxx @('exe', '--json', (Join-Path $OutDir 'no-such.e'), (Join-Path $OutDir 'no.exe'))
$failJson = $null
try { $failJson = $r.Out | ConvertFrom-Json -ErrorAction Stop } catch { }
Check ($r.Code -eq 3) 'exe --json missing input rc=3' "rc=$($r.Code)"
Check ($null -ne $failJson) 'exe --json failure parses'
if ($null -ne $failJson) {
    Check (-not [bool]$failJson.ok) 'exe failure ok=false'
    Check (@($failJson.diagnostics).Count -ge 1) 'exe failure diagnostics non-empty'
}

# 6) e2t 回环：.e -> 文本工程
$txtDir = Join-Path $OutDir 'txt'
$r = Invoke-Ecxx @('e2t', $ePath, $txtDir)
Check ($r.Code -eq 0) 'e2t rc=0' "rc=$($r.Code)"
Check (Test-Path (Join-Path $txtDir '配置.config.json')) 'e2t config exists'

# 7) lib-info：公开声明 JSON（--all 全量；默认仅概要）
$r = Invoke-Ecxx @('lib-info', 'krnln', '--json', '--all')
$libJson = $null
try { $libJson = $r.Out | ConvertFrom-Json -ErrorAction Stop } catch { }
Check ($r.Code -eq 0) 'lib-info rc=0' "rc=$($r.Code)"
Check ($null -ne $libJson) 'lib-info parses'
if ($null -ne $libJson) {
    Check ($libJson.schema -eq 'ecxx-libmeta/1') 'lib-info schema'
    Check (@($libJson.commands).Count -ge 1) 'lib-info commands non-empty'
}

# 8) ec-info：模块公开声明 JSON
$ecFixture = Join-Path $root 'tests\fixtures\r19-tag-collision\coll_const.ec'
$r = Invoke-Ecxx @('ec-info', $ecFixture, '--json')
$ecJson = $null
try { $ecJson = $r.Out | ConvertFrom-Json -ErrorAction Stop } catch { }
Check ($r.Code -eq 0) 'ec-info rc=0' "rc=$($r.Code)"
Check ($null -ne $ecJson) 'ec-info parses'
if ($null -ne $ecJson) {
    Check ($ecJson.schema -eq 'ecxx-ec-info/1') 'ec-info schema'
    Check ($ecJson.visibility -eq 'public') 'ec-info public view'
}

# 9) 窗口树：桌面 JSON（独立工具 build\winctl.exe；无交互桌面时允许失败但必须是 JSON）
if (Test-Path $Winctl) {
    $r = Invoke-Winctl @('window-tree', '--depth', '1', '--json')
    $winJson = $null
    try { $winJson = $r.Out | ConvertFrom-Json -ErrorAction Stop } catch { }
    if ($r.Code -eq 0) {
        Check ($null -ne $winJson) 'window-tree parses'
        if ($null -ne $winJson) {
            Check ($winJson.schema -eq 'ecxx-window/1') 'window-tree schema'
        }
    } else {
        Write-Host "SKIP window-tree (no interactive desktop?) rc=$($r.Code)"
    }
} else {
    Write-Host "SKIP window-tree (winctl.exe not built: $Winctl)"
}

Write-Host ""
if ($failures.Count -eq 0) {
    Write-Host "ai-smoke: PASS"
    exit 0
}
Write-Host ("ai-smoke: FAIL ({0}): {1}" -f $failures.Count, ($failures -join ', '))
exit 1
