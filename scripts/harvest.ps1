<#
.SYNOPSIS
    ecxx 批量采集器（W15b）：最小 txt 工程 → etecmd t2e → .e → ECL → exe + OBJ。

.DESCRIPTION
    阶段 A：把 tools/harvest/probes/<probe>/ 复制到本次运行目录，每任务独立 project/。
    阶段 B：并发调用 etecmd t2e，记录退出码、耗时、stdout/stderr。
    阶段 C：并发调用 ecl.exe make ... -s -nologo -utf8
            -e_retain_intermediate_files yes，每任务独立 build/ 目录与输出名。
    阶段 D：生成 manifest.json（命令、退出码、产物路径、尺寸、sha256）。
    单个任务失败不会中断整体采集；失败原因写入 manifest。

    OBJ 保留使用命令行覆盖项 "-e_retain_intermediate_files yes"（参数之间用空格），
    不修改 D:\e\tools\link.ini。注意写成 "-e_retain_intermediate_files=yes" 会被
    ECL 当作无效参数忽略。

.PARAMETER Jobs
    并发度，默认 4。ECL 并发已实测 4 路无交叉污染；更高并发请先复验。
.PARAMETER OutDir
    输出根目录，默认 <repo>/tmp/h1/harvest。每次运行创建 run-<时间戳>-j<N>/。
.PARAMETER EteCmd
    参考实现 et 的 etecmd.exe 路径；本机无 et，必须显式传入或设置
    ECXX_ETECMD/ETECMD（找不到时脚本直接报错，不会用失效的旧机器路径）。
.PARAMETER Ecl
    ecl.exe 路径，默认 D:\e\ecl\ecl.exe。
.PARAMETER Epath
    ECL 的 -epath 参数，默认 D:\e\e59pj.exe（ecl.ini 默认值已失效）。
.PARAMETER Filter
    探针名通配符，默认 *。
.PARAMETER T2eTimeoutSec
    单个 t2e 超时秒数，默认 120。
.PARAMETER EclTimeoutSec
    单个 ECL 超时秒数，默认 300。
.PARAMETER Keep
    保留每个任务的 project/ 源工程副本。默认只保留 .e/.exe/.obj/.res 与日志，
    成功任务的 project/ 在写 manifest 后删除；失败任务始终保留以便排查。

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File scripts/harvest.ps1 -Jobs 4

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File scripts/harvest.ps1 `
        -Jobs 1 -OutDir "C:\tmp\采集 目录" -Keep
#>
[CmdletBinding()]
param(
    [ValidateRange(1, 64)]
    [int]$Jobs = 4,
    [string]$OutDir,
    [string]$EteCmd,
    [string]$Ecl,
    [string]$Epath = 'D:\e\e59pj.exe',
    [string]$Filter = '*',
    [ValidateRange(1, 3600)]
    [int]$T2eTimeoutSec = 120,
    [ValidateRange(1, 3600)]
    [int]$EclTimeoutSec = 300,
    [switch]$Keep
)

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'

# ---------------------------------------------------------------- 基础路径与工具
$repoRoot = Split-Path -Parent $PSScriptRoot
$probesDirDefault = Join-Path $repoRoot 'tools\harvest\probes'
if (-not $PSBoundParameters.ContainsKey('OutDir')) {
    $OutDir = Join-Path $repoRoot 'tmp\h1\harvest'
}
if (-not $PSBoundParameters.ContainsKey('EteCmd')) {
    $EteCmd = $env:ECXX_ETECMD
    if (-not $EteCmd) { $EteCmd = $env:ETECMD }
}
if (-not $PSBoundParameters.ContainsKey('Ecl')) {
    $Ecl = 'D:\e\ecl\ecl.exe'
}

$ProbesDir = $probesDirDefault
$LinkIni = 'D:\e\tools\link.ini'
$EclOptionRetain = @('-e_retain_intermediate_files', 'yes')
# -e_show_command_line 让 ECL 把真实链接命令行写到每任务独立的 -e_output_file。
$EclCommonArgs = @('-epath', $Epath, '-s', '-nologo', '-utf8') + $EclOptionRetain + @('-e_show_command_line', 'yes')
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$gbk = [System.Text.Encoding]::GetEncoding(936)

# ---------------------------------------------------------------- 通用工具函数
function ConvertTo-ArgString {
    # Windows CommandLineToArgvW 兼容的引号算法：所有参数一律加双引号。
    param([AllowEmptyString()][string]$Arg)
    if ($null -eq $Arg -or $Arg.Length -eq 0) { return '""' }
    $sb = New-Object System.Text.StringBuilder
    [void]$sb.Append('"')
    $backslashes = 0
    foreach ($ch in $Arg.ToCharArray()) {
        if ($ch -eq '\') {
            $backslashes++
            continue
        }
        if ($ch -eq '"') {
            [void]$sb.Append(('\' * (2 * $backslashes + 1)))
            [void]$sb.Append('"')
            $backslashes = 0
        }
        else {
            if ($backslashes -gt 0) {
                [void]$sb.Append(('\' * $backslashes))
                $backslashes = 0
            }
            [void]$sb.Append($ch)
        }
    }
    if ($backslashes -gt 0) {
        [void]$sb.Append(('\' * (2 * $backslashes)))
    }
    [void]$sb.Append('"')
    return $sb.ToString()
}

function Format-CommandLine {
    param([string]$FilePath, [string[]]$ArgList)
    $parts = @((ConvertTo-ArgString $FilePath))
    foreach ($a in $ArgList) { $parts += (ConvertTo-ArgString $a) }
    return ($parts -join ' ')
}

function Read-TextFile {
    param([string]$Path, [int]$CodePage = 65001)
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return '' }
    try {
        $bytes = [System.IO.File]::ReadAllBytes($Path)
        if ($CodePage -eq 65001) { return [System.Text.Encoding]::UTF8.GetString($bytes) }
        return [System.Text.Encoding]::GetEncoding($CodePage).GetString($bytes)
    }
    catch { return '' }
}

function Limit-Text {
    param([string]$Text, [int]$Max = 8000)
    if ($null -eq $Text) { return '' }
    if ($Text.Length -le $Max) { return $Text }
    return $Text.Substring(0, $Max) + "`n...[truncated]"
}

function Get-FileSizeOrZero {
    param([string]$Path)
    if (Test-Path -LiteralPath $Path -PathType Leaf) { return [int64](Get-Item -LiteralPath $Path).Length }
    return [int64]0
}

function Get-Sha256 {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return $null }
    try { return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant() }
    catch { return $null }
}

function Get-NormalizedSha256 {
    # 归一时间戳后哈希，便于跨运行比较：
    #   COFF/OBJ：文件头 +4 的 TimeDateStamp（4 字节）。
    #   PE/EXE ：e_lfanew + 8 的 TimeDateStamp（4 字节）。
    param([string]$Path, [ValidateSet('obj', 'exe')][string]$Kind)
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return $null }
    try {
        $bytes = [System.IO.File]::ReadAllBytes($Path)
        if ($Kind -eq 'obj' -and $bytes.Length -ge 20) {
            [Array]::Clear($bytes, 4, 4)
        }
        elseif ($Kind -eq 'exe' -and $bytes.Length -ge 0x40) {
            $peOff = [BitConverter]::ToInt32($bytes, 0x3C)
            $sigOk = ($peOff -gt 0) -and (($peOff + 12) -le $bytes.Length) -and
                     ($bytes[$peOff] -eq 0x50) -and ($bytes[$peOff + 1] -eq 0x45)
            if ($sigOk) { [Array]::Clear($bytes, $peOff + 8, 4) }
        }
        $sha = [System.Security.Cryptography.SHA256]::Create()
        try { $hash = $sha.ComputeHash($bytes) }
        finally { $sha.Dispose() }
        return ([BitConverter]::ToString($hash) -replace '-', '').ToLowerInvariant()
    }
    catch { return $null }
}

function Stop-ProcessTree {
    param([int]$ProcessId)
    if ($ProcessId -le 0) { return }
    try { & taskkill.exe /T /F /PID $ProcessId 2>$null | Out-Null } catch { }
}

function Write-Utf8File {
    param([string]$Path, [string]$Text)
    if ($null -eq $Text) { $Text = '' }
    [System.IO.File]::WriteAllText($Path, $Text, $utf8NoBom)
}

function Start-NativeProcess {
    # 不用 Start-Process：本机 PowerShell 5.1 的 -PassThru 对象取不到 ExitCode。
    # 改用 System.Diagnostics.Process；stdout/stderr 异步读取避免管道阻塞。
    param(
        [string]$FilePath,
        [string[]]$ArgList,
        [int]$CodePage,
        [string]$WorkDir,
        [hashtable]$EnvOverrides = @{}
    )
    $argLine = ($ArgList | ForEach-Object { ConvertTo-ArgString $_ }) -join ' '
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $FilePath
    $psi.Arguments = $argLine
    $psi.WorkingDirectory = $WorkDir
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    if ($CodePage -eq 65001) {
        $psi.StandardOutputEncoding = [System.Text.Encoding]::UTF8
        $psi.StandardErrorEncoding = [System.Text.Encoding]::UTF8
    }
    else {
        $enc = [System.Text.Encoding]::GetEncoding($CodePage)
        $psi.StandardOutputEncoding = $enc
        $psi.StandardErrorEncoding = $enc
    }
    foreach ($k in $EnvOverrides.Keys) {
        $psi.EnvironmentVariables[[string]$k] = [string]$EnvOverrides[$k]
    }
    $p = New-Object System.Diagnostics.Process
    $p.StartInfo = $psi
    [void]$p.Start()
    $outTask = $p.StandardOutput.ReadToEndAsync()
    $errTask = $p.StandardError.ReadToEndAsync()
    return [pscustomobject]@{
        Process   = $p
        ArgLine   = $argLine
        StartedAt = Get-Date
        OutTask   = $outTask
        ErrTask   = $errTask
    }
}

# ---------------------------------------------------------------- 阶段 0：准备
if (-not (Test-Path -LiteralPath $ProbesDir -PathType Container)) {
    throw "探针目录不存在: $ProbesDir"
}
if ([string]::IsNullOrWhiteSpace($EteCmd) -or
    -not (Test-Path -LiteralPath $EteCmd -PathType Leaf)) {
    throw "etecmd.exe 不存在: '$EteCmd'。本机无参考实现 et，请用 -EteCmd 或 ECXX_ETECMD 指定。"
}
foreach ($tool in @($Ecl, $Epath)) {
    if (-not (Test-Path -LiteralPath $tool -PathType Leaf)) {
        throw "工具不存在: $tool"
    }
}

$runStamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$runDir = Join-Path $OutDir ("run-$runStamp-j$Jobs")
$suffix = 1
while (Test-Path -LiteralPath $runDir) {
    $runDir = Join-Path $OutDir ("run-$runStamp-j$Jobs-$suffix")
    $suffix++
}
New-Item -ItemType Directory -Path $runDir -Force | Out-Null
$OutDir = [System.IO.Path]::GetFullPath($OutDir)
$runDir = [System.IO.Path]::GetFullPath($runDir)

$linkIniShaBefore = Get-Sha256 $LinkIni
$startAll = Get-Date

Write-Host "[harvest] 运行目录: $runDir"
Write-Host "[harvest] 并发度: $Jobs；探针过滤: $Filter"

$probeDirs = @(Get-ChildItem -LiteralPath $ProbesDir -Directory |
    Where-Object { $_.Name -like $Filter } | Sort-Object Name)
if ($probeDirs.Count -eq 0) { throw "没有匹配 '$Filter' 的探针" }

# ---------------------------------------------------------------- 阶段 A：复制探针
Write-Host "[A] 生成每任务独立工程目录 ..."
$tasks = @()
foreach ($probeDir in $probeDirs) {
    $id = $probeDir.Name
    $taskDir = Join-Path $runDir $id
    $projectDir = Join-Path $taskDir 'project'
    $buildDir = Join-Path $taskDir 'build'
    New-Item -ItemType Directory -Path $projectDir -Force | Out-Null
    New-Item -ItemType Directory -Path $buildDir -Force | Out-Null
    New-Item -ItemType Directory -Path (Join-Path $taskDir 'tmp') -Force | Out-Null

    $t = [pscustomobject]@{
        Id              = $id
        ProbeDir        = $probeDir.FullName
        Dir             = $taskDir
        ProjectDir      = $projectDir
        BuildDir        = $buildDir
        TempDir         = (Join-Path $taskDir 'tmp')
        EFile           = (Join-Path $buildDir "$id.e")
        ExeFile         = (Join-Path $buildDir "$id.exe")
        ObjFile         = (Join-Path $buildDir "$id.obj")
        ResFile         = (Join-Path $buildDir "$id.res")
        T2eOutLog       = (Join-Path $taskDir 't2e.stdout.log')
        T2eErrLog       = (Join-Path $taskDir 't2e.stderr.log')
        EclOutLog       = (Join-Path $taskDir 'ecl.stdout.log')
        EclErrLog       = (Join-Path $taskDir 'ecl.stderr.log')
        LinkOutputFile  = (Join-Path $buildDir 'link_output.txt')
        T2eCommand      = ''
        T2eExit         = $null
        T2eMs           = $null
        T2eTimedOut     = $false
        T2eStdout       = ''
        T2eStderr       = ''
        T2eOk           = $false
        EclCommand      = ''
        EclExit         = $null
        EclMs           = $null
        EclTimedOut     = $false
        EclStdout       = ''
        EclStderr       = ''
        EclOk           = $false
        StageAOk        = $false
        Status          = 'pending'
        FailureReason   = $null
        Warnings        = @()
    }

    try {
        # projectDir 已存在；复制其子项，避免把探针目录本身再套一层。
        Get-ChildItem -LiteralPath $probeDir.FullName -Force |
            Copy-Item -Destination $projectDir -Recurse -Force
        $config = Join-Path $projectDir '配置.config.json'
        $mainTxt = Join-Path $projectDir '代码\main.static.e.txt'
        $missing = @()
        if (-not (Test-Path -LiteralPath $config -PathType Leaf)) { $missing += '配置.config.json' }
        if (-not (Test-Path -LiteralPath $mainTxt -PathType Leaf)) { $missing += '代码\main.static.e.txt' }
        if ($missing.Count -gt 0) {
            $t.Status = 'probe_invalid'
            $t.FailureReason = '缺少必需文件: ' + ($missing -join ', ')
        }
        else {
            $t.StageAOk = $true
            $t.Status = 'ready'
        }
    }
    catch {
        $t.Status = 'probe_invalid'
        $t.FailureReason = '复制探针失败: ' + $_.Exception.Message
    }
    $tasks += $t
}
Write-Host ("[A] 完成：{0} 个任务，{1} 个工程有效" -f $tasks.Count, @($tasks | Where-Object { $_.StageAOk }).Count)

# ---------------------------------------------------------------- 阶段 B：并发 t2e
Write-Host "[B] 并发 t2e ..."
$queue = New-Object System.Collections.Queue
foreach ($t in $tasks) { if ($t.StageAOk) { $queue.Enqueue($t) } }
$running = @()

while ($queue.Count -gt 0 -or $running.Count -gt 0) {
    while ($running.Count -lt $Jobs -and $queue.Count -gt 0) {
        $t = $queue.Dequeue()
        $t.T2eCommand = Format-CommandLine $EteCmd @('t2e', $t.ProjectDir, $t.EFile)
        try {
            $r = Start-NativeProcess -FilePath $EteCmd `
                -ArgList @('t2e', $t.ProjectDir, $t.EFile) `
                -CodePage 936 -WorkDir $t.Dir
            $running += [pscustomobject]@{
                Task = $t; Process = $r.Process; StartedAt = $r.StartedAt
                OutTask = $r.OutTask; ErrTask = $r.ErrTask
            }
        }
        catch {
            $t.Status = 't2e_failed'
            $t.FailureReason = 't2e 启动失败: ' + $_.Exception.Message
        }
    }
    if ($running.Count -eq 0) { break }
    Start-Sleep -Milliseconds 40
    $remaining = @()
    foreach ($item in $running) {
        $t = $item.Task
        $p = $item.Process
        $elapsedMs = [int]((Get-Date) - $item.StartedAt).TotalMilliseconds
        $hasExited = $false
        try { $hasExited = $p.HasExited } catch { $hasExited = $true }

        if ($hasExited) {
            try { $p.WaitForExit() } catch { }
            $exitCode = $null
            try { $exitCode = $p.ExitCode } catch { }
            $t.T2eExit = $exitCode
            $t.T2eMs = $elapsedMs
            $stdout = ''; $stderr = ''
            try { $stdout = $item.OutTask.Result } catch { }
            try { $stderr = $item.ErrTask.Result } catch { }
            $t.T2eStdout = Limit-Text $stdout
            $t.T2eStderr = Limit-Text $stderr
            Write-Utf8File $t.T2eOutLog $stdout
            Write-Utf8File $t.T2eErrLog $stderr
            if ($exitCode -eq 0 -and
                (Test-Path -LiteralPath $t.EFile -PathType Leaf) -and
                (Get-FileSizeOrZero $t.EFile) -gt 0) {
                $t.T2eOk = $true
                $t.Status = 't2e_ok'
            }
            else {
                $t.Status = 't2e_failed'
                $t.FailureReason = "t2e 失败: exit=$exitCode, .e 存在=$((Test-Path -LiteralPath $t.EFile) -and (Get-FileSizeOrZero $t.EFile) -gt 0)"
            }
        }
        elseif ($elapsedMs -gt ($T2eTimeoutSec * 1000)) {
            Stop-ProcessTree $p.Id
            try { $p.WaitForExit(5000) | Out-Null } catch { }
            $t.T2eTimedOut = $true
            $t.T2eMs = $elapsedMs
            $stdout = ''; $stderr = ''
            try { $stdout = $item.OutTask.Result } catch { }
            try { $stderr = $item.ErrTask.Result } catch { }
            $t.T2eStdout = Limit-Text $stdout
            $t.T2eStderr = Limit-Text $stderr
            Write-Utf8File $t.T2eOutLog $stdout
            Write-Utf8File $t.T2eErrLog $stderr
            $t.Status = 't2e_failed'
            $t.FailureReason = "t2e 超时 (${T2eTimeoutSec}s)"
        }
        else {
            $remaining += $item
        }
    }
    $running = $remaining
}
Write-Host ("[B] 完成：{0} 成功，{1} 失败" -f @($tasks | Where-Object { $_.T2eOk }).Count,
    @($tasks | Where-Object { -not $_.T2eOk }).Count)

# ---------------------------------------------------------------- 阶段 C：并发 ECL
Write-Host "[C] 并发 ECL（保留 OBJ）..."
$queue = New-Object System.Collections.Queue
foreach ($t in $tasks) { if ($t.T2eOk) { $queue.Enqueue($t) } }
$running = @()

while ($queue.Count -gt 0 -or $running.Count -gt 0) {
    while ($running.Count -lt $Jobs -and $queue.Count -gt 0) {
        $t = $queue.Dequeue()
        $eclArgs = @('make', $t.EFile, $t.ExeFile) + $EclCommonArgs + @('-e_output_file', $t.LinkOutputFile)
        $t.EclCommand = Format-CommandLine $Ecl $eclArgs
        # 每次编译前清掉本任务旧产物，避免误把上次结果当成本次产物。
        foreach ($old in @($t.ExeFile, $t.ObjFile, $t.ResFile, $t.LinkOutputFile)) {
            if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Force }
        }
        try {
            # link.exe/CVTRES 会用固定名 %TEMP%\lnk4；并发时必须给每任务独立 TMP/TEMP，
            # 否则出现 CVT1108 / LNK1123 / ECL -10（已实测）。
            $r = Start-NativeProcess -FilePath $Ecl `
                -ArgList $eclArgs `
                -CodePage 65001 -WorkDir $t.BuildDir `
                -EnvOverrides @{ TMP = $t.TempDir; TEMP = $t.TempDir }
            $running += [pscustomobject]@{
                Task = $t; Process = $r.Process; StartedAt = $r.StartedAt
                OutTask = $r.OutTask; ErrTask = $r.ErrTask
            }
        }
        catch {
            $t.Status = 'ecl_failed'
            $t.FailureReason = 'ECL 启动失败: ' + $_.Exception.Message
        }
    }
    if ($running.Count -eq 0) { break }
    Start-Sleep -Milliseconds 50
    $remaining = @()
    foreach ($item in $running) {
        $t = $item.Task
        $p = $item.Process
        $elapsedMs = [int]((Get-Date) - $item.StartedAt).TotalMilliseconds
        $hasExited = $false
        try { $hasExited = $p.HasExited } catch { $hasExited = $true }

        if ($hasExited) {
            try { $p.WaitForExit() } catch { }
            $exitCode = $null
            try { $exitCode = $p.ExitCode } catch { }
            $t.EclExit = $exitCode
            $t.EclMs = $elapsedMs
            $stdout = ''; $stderr = ''
            try { $stdout = $item.OutTask.Result } catch { }
            try { $stderr = $item.ErrTask.Result } catch { }
            $t.EclStdout = Limit-Text $stdout
            $t.EclStderr = Limit-Text $stderr
            Write-Utf8File $t.EclOutLog $stdout
            Write-Utf8File $t.EclErrLog $stderr
            $exeSize = Get-FileSizeOrZero $t.ExeFile
            # ECL 成功码实测为 1（正版敬告），0 理论可能；判据同时要求产物存在且非空。
            $codeOk = ($exitCode -eq 0 -or $exitCode -eq 1)
            if ($codeOk -and $exeSize -gt 0) {
                $t.EclOk = $true
                $t.Status = 'ok'
                if (-not (Test-Path -LiteralPath $t.ObjFile -PathType Leaf)) {
                    $t.Warnings += 'obj_not_retained'
                }
                if ($t.EclStdout -match '忽略无效参数') {
                    $t.Warnings += 'ecl_warned_ignored_argument'
                }
            }
            else {
                $t.Status = 'ecl_failed'
                $t.FailureReason = "ECL 失败: exit=$exitCode, exe_size=$exeSize"
            }
        }
        elseif ($elapsedMs -gt ($EclTimeoutSec * 1000)) {
            Stop-ProcessTree $p.Id
            try { $p.WaitForExit(5000) | Out-Null } catch { }
            $t.EclTimedOut = $true
            $t.EclMs = $elapsedMs
            $stdout = ''; $stderr = ''
            try { $stdout = $item.OutTask.Result } catch { }
            try { $stderr = $item.ErrTask.Result } catch { }
            $t.EclStdout = Limit-Text $stdout
            $t.EclStderr = Limit-Text $stderr
            Write-Utf8File $t.EclOutLog $stdout
            Write-Utf8File $t.EclErrLog $stderr
            $t.Status = 'ecl_failed'
            $t.FailureReason = "ECL 超时 (${EclTimeoutSec}s)"
        }
        else {
            $remaining += $item
        }
    }
    $running = $remaining
}
Write-Host ("[C] 完成：{0} 成功，{1} 失败" -f @($tasks | Where-Object { $_.EclOk }).Count,
    @($tasks | Where-Object { $_.Status -eq 'ecl_failed' }).Count)

# ---------------------------------------------------------------- 阶段 D：manifest
Write-Host "[D] 生成 manifest.json ..."
$linkIniShaAfter = Get-Sha256 $LinkIni
$globalWarnings = @()
if ($linkIniShaBefore -ne $linkIniShaAfter) {
    $globalWarnings += 'link_ini_changed_during_run'
}

$entries = @()
foreach ($t in $tasks) {
    $eSize = Get-FileSizeOrZero $t.EFile
    $exeSize = Get-FileSizeOrZero $t.ExeFile
    $objSize = Get-FileSizeOrZero $t.ObjFile
    $resSize = Get-FileSizeOrZero $t.ResFile
    $objRetained = (Test-Path -LiteralPath $t.ObjFile -PathType Leaf)

    $entry = [ordered]@{
        probe          = $t.Id
        status         = $t.Status
        failure_reason = $t.FailureReason
        warnings       = @($t.Warnings)
        t2e            = [ordered]@{
            command_line = $t.T2eCommand
            exit_code    = $t.T2eExit
            elapsed_ms   = $t.T2eMs
            timed_out    = [bool]$t.T2eTimedOut
            stdout       = $t.T2eStdout
            stderr       = $t.T2eStderr
        }
        ecl            = [ordered]@{
            command_line = $t.EclCommand
            exit_code    = $t.EclExit
            elapsed_ms   = $t.EclMs
            timed_out    = [bool]$t.EclTimedOut
            stdout       = $t.EclStdout
            stderr       = $t.EclStderr
        }
        paths          = [ordered]@{
            project          = $t.ProjectDir
            project_retained = [bool]($Keep -or $t.Status -ne 'ok')
            e                = $t.EFile
            exe              = $t.ExeFile
            obj              = $t.ObjFile
            res              = $t.ResFile
            link_output      = $t.LinkOutputFile
            t2e_stdout_log   = $t.T2eOutLog
            ecl_stdout_log   = $t.EclOutLog
        }
        sizes          = [ordered]@{
            e   = $eSize
            exe = $exeSize
            obj = $objSize
            res = $resSize
        }
        sha256         = [ordered]@{
            e                    = (Get-Sha256 $t.EFile)
            exe                  = (Get-Sha256 $t.ExeFile)
            obj                  = (Get-Sha256 $t.ObjFile)
            exe_timestamp_zeroed = (Get-NormalizedSha256 $t.ExeFile 'exe')
            obj_timestamp_zeroed = (Get-NormalizedSha256 $t.ObjFile 'obj')
        }
        obj_retained   = $objRetained
        link_command_line = (Limit-Text (Read-TextFile $t.LinkOutputFile 936) 4000)
    }
    $entries += $entry
}

$totalMs = [int]((Get-Date) - $startAll).TotalMilliseconds
$okCount = @($tasks | Where-Object { $_.Status -eq 'ok' }).Count
$failedCount = $tasks.Count - $okCount

$manifest = [ordered]@{
    schema          = 'ecxx-harvest/1'
    generated_at    = (Get-Date).ToString('o')
    run_dir         = $runDir
    jobs            = $Jobs
    filter          = $Filter
    keep            = [bool]$Keep
    probes_source   = $ProbesDir
    tools           = [ordered]@{
        etecmd_sha256 = (Get-Sha256 $EteCmd)
        ecl_sha256    = (Get-Sha256 $Ecl)
        epath_sha256  = (Get-Sha256 $Epath)
        link_ini      = $LinkIni
        link_ini_sha256_before = $linkIniShaBefore
        link_ini_sha256_after  = $linkIniShaAfter
    }
    ecl_common_args = @($EclCommonArgs)
    retain_method   = '-e_retain_intermediate_files yes（命令行覆盖，不改 link.ini）'
    warnings        = @($globalWarnings)
    totals          = [ordered]@{
        elapsed_ms = $totalMs
        total      = $tasks.Count
        ok         = $okCount
        failed     = $failedCount
    }
    probes          = @($entries)
}

$manifestPath = Join-Path $runDir 'manifest.json'
$manifestJson = $manifest | ConvertTo-Json -Depth 12
[System.IO.File]::WriteAllText($manifestPath, $manifestJson, $utf8NoBom)

# 默认删除成功任务的源工程副本（产物与日志保留）；-Keep 或失败任务保留。
if (-not $Keep) {
    foreach ($t in $tasks) {
        if ($t.Status -eq 'ok' -and (Test-Path -LiteralPath $t.ProjectDir)) {
            try { Remove-Item -LiteralPath $t.ProjectDir -Recurse -Force } catch { }
        }
    }
}

# ---------------------------------------------------------------- 控制台汇总
Write-Host ""
Write-Host ("{0,-16} {1,4} {2,5} {3,5} {4,10} {5,10} {6}" -f 'probe', 't2e', 'ecl', 'obj', 'e_sha8', 'obj_sha8', 'status')
foreach ($e in $entries) {
    $eSha = if ($e.sha256.e) { $e.sha256.e.Substring(0, 8) } else { '-' }
    $oSha = if ($e.sha256.obj_timestamp_zeroed) { $e.sha256.obj_timestamp_zeroed.Substring(0, 8) } else { '-' }
    $objMark = if ($e.obj_retained) { 'yes' } else { 'NO' }
    Write-Host ("{0,-16} {1,4} {2,5} {3,5} {4,10} {5,10} {6}" -f `
        $e.probe, $e.t2e.exit_code, $e.ecl.exit_code, $objMark, $eSha, $oSha, $e.status)
}
Write-Host ""
Write-Host ("[D] manifest: {0}" -f $manifestPath)
Write-Host ("[D] 总耗时 {0} ms；成功 {1}/{2}；jobs={3}" -f $totalMs, $okCount, $tasks.Count, $Jobs)
if ($globalWarnings.Count -gt 0) {
    Write-Host ("[警告] " + ($globalWarnings -join '; '))
}

if ($failedCount -gt 0) { exit 1 }
exit 0
