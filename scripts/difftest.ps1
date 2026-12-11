<#
.SYNOPSIS
    W29 差异测试驱动：同一输入分别用 ecxx 与官方 ECL 编译，运行并比较 stdout/退出码。

.DESCRIPTION
    每个样本（txt 工程目录或 .e 文件）执行：
      1. txt 工程：用 ecxx t2e 转成 .e（ECL 只接受 .e）；
      2. ecxx exe 编译：txt 工程直接编译目录，.e 直接编译文件；
      3. ECL make 编译（成功码通常为 1）；
      4. 依次运行两个产物，超时强杀，比较 stdout 原始字节与退出码。
    目录中若存在 expect.json 且 result=compile_error，则要求 ecxx 与 ECL 都编译失败
    （无产物且非 0 退出），并可按 ecxx_contains/ecl_contains 等断言诊断子串；
    双方一致拒绝时该样本判 PASS。用于错误路径对照。
    expect.json 另支持 ecl_defect=true（ECL 已确认缺陷豁免）：只断言 ecxx 的
    stdout 字节（expected_stdout，按 GBK 编码）与退出码（expected_exit，默认 0），
    不运行 ECL 产物；汇总中该样本 ECL 列显示 defect。
    编译阶段按 -Jobs 并发；运行阶段串行，避免窗口/弹窗互相干扰。

    所有输出写入 -OutDir（默认 <repo>/tmp/difftest/run-<时间戳>-j<N>/），
    外部样本只读：txt 工程与 .e 都会先复制到运行目录再编译。

.PARAMETER Samples
    一个或多个 txt 工程目录 / .e 文件路径（相对路径按当前目录、再按仓库根解析）。
    也接受“探针父目录”（自身无 配置.config.json 且无 代码/）：自动展开为其直接子目录，
    例如 -Samples tests/difftest/cases/w30。
    省略时使用 tools/harvest/probes 下的全部目录（可用 -Filter 过滤）。
.PARAMETER Jobs
    并发编译的样本数，默认 4。每个样本仍按 t2e → ecxx → ECL 串行。
.PARAMETER OutDir
    输出根目录，默认 <repo>/tmp/difftest。
.PARAMETER Keep
    保留每个样本的源工程副本与临时目录。默认删除 project/ 与 tmp/，保留
    .e、两个 exe、日志与 summary.json。
.PARAMETER Ecxx
    ecxx.exe 路径，默认 <repo>/build/ecxx.exe。
.PARAMETER Ecl
    ECL 路径，默认 D:\e\ecl\ecl.exe。
.PARAMETER Epath
    ECL 的 -epath 参数，默认 D:\e\e59pj.exe。
.PARAMETER EclLib
    ECL -lib 参数中的支持库短名列表，默认 @('InlineAssembler')。
    传空数组（-EclLib @()）可关闭。是否启用会记录在 summary.json。
.PARAMETER CompileTimeoutSec
    单个编译步骤（t2e / ecxx / ECL）超时秒数，默认 300。
.PARAMETER RunTimeoutSec
    单个产物运行超时秒数，默认 15；超时后 taskkill /T /F 清理。
.PARAMETER GuiMode
    txt 工程配置 程序类型=0（窗口程序）时的处理：Skip（默认跳过）或 Close
    （运行后自动关闭窗口，仍参与比较）。.e 输入无配置，运行超时且检测到
    窗口时按 SKIP 处理。
.PARAMETER Filter
    未指定 -Samples 时，对 tools/harvest/probes 下目录名做通配过滤，默认 *。

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File scripts/difftest.ps1 `
        -Samples tools/harvest/probes/03_text_a,tools/harvest/probes/07_ctrl_a

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File scripts/difftest.ps1 -Jobs 4 -Keep

.NOTES
    退出码：
      0  全部 PASS（SKIP 不算失败）
      1  至少一个 DIFF（stdout 或退出码不同）
      2  至少一个 ERROR（编译失败/产物缺失/运行超时/参数与环境错误）
#>
[CmdletBinding()]
param(
    [string[]]$Samples,
    [ValidateRange(1, 64)]
    [int]$Jobs = 4,
    [string]$OutDir,
    [switch]$Keep,
    [string]$Ecxx,
    [string]$Ecl,
    [string]$Epath = 'D:\e\e59pj.exe',
    [string[]]$EclLib = @('InlineAssembler'),
    [ValidateRange(1, 3600)]
    [int]$CompileTimeoutSec = 300,
    [ValidateRange(1, 3600)]
    [int]$RunTimeoutSec = 15,
    [ValidateSet('Skip', 'Close')]
    [string]$GuiMode = 'Skip',
    [string]$Filter = '*'
)

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
if (-not $PSBoundParameters.ContainsKey('OutDir')) {
    $OutDir = Join-Path $repoRoot 'tmp\difftest'
}
if (-not $PSBoundParameters.ContainsKey('Ecxx')) {
    $Ecxx = Join-Path $repoRoot 'build\ecxx.exe'
}
if (-not $PSBoundParameters.ContainsKey('Ecl')) {
    $Ecl = 'D:\e\ecl\ecl.exe'
}

$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$gbk = [System.Text.Encoding]::GetEncoding(936)
$probesDir = Join-Path $repoRoot 'tools\harvest\probes'
if ($null -eq $EclLib) { $EclLib = @() }

# ---------------------------------------------------------------- 基础工具函数
function Write-Utf8File {
    param([string]$Path, [string]$Text)
    if ($null -eq $Text) { $Text = '' }
    [System.IO.File]::WriteAllText($Path, $Text, $utf8NoBom)
}

function Write-BytesFile {
    param([string]$Path, [byte[]]$Bytes)
    if ($null -eq $Bytes) { $Bytes = [byte[]]@() }
    [System.IO.File]::WriteAllBytes($Path, $Bytes)
}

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

function Stop-ProcessTree {
    param([int]$ProcessId)
    if ($ProcessId -le 0) { return }
    try { & taskkill.exe /T /F /PID $ProcessId 2>$null | Out-Null } catch { }
}

function Stop-ProductProcesses {
    # 强制清理仍以该产物运行的进程（含带窗口标题的测试进程）。
    # 只按产物文件名匹配，避免误杀同名无关进程之外的程序。
    param([string]$ProductPath)
    if (-not $ProductPath) { return }
    $leaf = [System.IO.Path]::GetFileNameWithoutExtension($ProductPath)
    if (-not $leaf) { return }
    try {
        # 不用 Get-Process -Name：它按通配符匹配，样本名含 [ 等字符时会误匹配。
        $procs = @(Get-Process -ErrorAction SilentlyContinue |
            Where-Object { $_.ProcessName -eq $leaf })
    }
    catch { return }
    foreach ($proc in $procs) {
        try { [void]$proc.CloseMainWindow() } catch { }
    }
    if ($procs.Count -gt 0) { Start-Sleep -Milliseconds 150 }
    foreach ($proc in $procs) {
        try { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue } catch { }
    }
}

function Test-BytesEqual {
    param([byte[]]$Left, [byte[]]$Right)
    if ($null -eq $Left) { $Left = [byte[]]@() }
    if ($null -eq $Right) { $Right = [byte[]]@() }
    if ($Left.Length -ne $Right.Length) { return $false }
    for ($i = 0; $i -lt $Left.Length; $i++) {
        if ($Left[$i] -ne $Right[$i]) { return $false }
    }
    return $true
}

function Get-FirstDiffOffset {
    param([byte[]]$Left, [byte[]]$Right)
    $n = [Math]::Min($Left.Length, $Right.Length)
    for ($i = 0; $i -lt $n; $i++) {
        if ($Left[$i] -ne $Right[$i]) { return $i }
    }
    if ($Left.Length -ne $Right.Length) { return $n }
    return -1
}

function Format-BytesPreview {
    param([byte[]]$Bytes, [int]$Max = 160)
    if ($null -eq $Bytes) { return '<null>' }
    $sb = New-Object System.Text.StringBuilder
    $n = [Math]::Min($Bytes.Length, $Max)
    for ($i = 0; $i -lt $n; $i++) {
        $b = $Bytes[$i]
        if ($b -eq 13) { [void]$sb.Append('\r') }
        elseif ($b -eq 10) { [void]$sb.Append('\n') }
        elseif ($b -eq 9) { [void]$sb.Append('\t') }
        elseif ($b -ge 32 -and $b -lt 127) { [void]$sb.Append([char]$b) }
        else { [void]$sb.Append(('\x{0:x2}' -f $b)) }
    }
    if ($Bytes.Length -gt $Max) { [void]$sb.Append('...') }
    return $sb.ToString()
}

function Get-TextPreview {
    # 诊断预览保留 Unicode，只转义换行/制表符，便于人读。
    param([string]$Text, [int]$Max = 240)
    if ($null -eq $Text) { return '' }
    $t = $Text.Replace("`r", '\r').Replace("`n", '\n').Replace("`t", '\t')
    if ($t.Length -gt $Max) { $t = $t.Substring(0, $Max) + '...' }
    return $t
}

function Get-BytesSha256 {
    param([byte[]]$Bytes)
    if ($null -eq $Bytes) { return $null }
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try { $hash = $sha.ComputeHash($Bytes) }
    finally { $sha.Dispose() }
    return ([BitConverter]::ToString($hash) -replace '-', '').ToLowerInvariant()
}

function Get-FileSizeOrZero {
    param([string]$Path)
    if ($Path -and (Test-Path -LiteralPath $Path -PathType Leaf)) {
        return [int64](Get-Item -LiteralPath $Path).Length
    }
    return [int64]0
}

function Get-SafeText {
    # 易语言控制台输出通常是 GBK；编辑器/编译器日志为 UTF-8。
    # 先按 UTF-8 严格解码，失败再回退 GBK。
    param([byte[]]$Bytes)
    if ($null -eq $Bytes -or $Bytes.Length -eq 0) { return '' }
    try {
        $strict = New-Object System.Text.UTF8Encoding($false, $true)
        return $strict.GetString($Bytes)
    }
    catch {
        return $gbk.GetString($Bytes)
    }
}

# ---------------------------------------------------------------- 进程执行
function Start-CapturedProcess {
    param(
        [string]$FilePath,
        [string[]]$ArgList,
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
    foreach ($k in $EnvOverrides.Keys) {
        $psi.EnvironmentVariables[[string]$k] = [string]$EnvOverrides[$k]
    }
    $p = New-Object System.Diagnostics.Process
    $p.StartInfo = $psi
    [void]$p.Start()
    $outMs = New-Object System.IO.MemoryStream
    $errMs = New-Object System.IO.MemoryStream
    # 直接读 BaseStream，避免文本编码转换，保证 stdout 字节级比较。
    $outTask = $p.StandardOutput.BaseStream.CopyToAsync($outMs)
    $errTask = $p.StandardError.BaseStream.CopyToAsync($errMs)
    return [pscustomobject]@{
        Proc       = $p
        OutMs      = $outMs
        ErrMs      = $errMs
        OutTask    = $outTask
        ErrTask    = $errTask
        StartedAt  = Get-Date
        CommandLine = (Format-CommandLine $FilePath $ArgList)
        TimedOut   = $false
        SawWindow  = $false
        WindowTitle = ''
    }
}

function Complete-CapturedProcess {
    param($Handle, [int]$ExtraWaitMs = 5000)
    $p = $Handle.Proc
    $outBytes = [byte[]]@()
    $errBytes = [byte[]]@()
    try { [void]$p.WaitForExit($ExtraWaitMs) } catch { }
    try { [void]$Handle.OutTask.Wait(3000) } catch { }
    try { [void]$Handle.ErrTask.Wait(3000) } catch { }
    try { $outBytes = $Handle.OutMs.ToArray() } catch { }
    try { $errBytes = $Handle.ErrMs.ToArray() } catch { }
    try { $Handle.OutMs.Dispose() } catch { }
    try { $Handle.ErrMs.Dispose() } catch { }
    $exitCode = $null
    try { $exitCode = $p.ExitCode } catch { }
    $elapsedMs = [int]((Get-Date) - $Handle.StartedAt).TotalMilliseconds
    return [pscustomobject]@{
        ExitCode   = $exitCode
        TimedOut   = [bool]$Handle.TimedOut
        SawWindow  = [bool]$Handle.SawWindow
        WindowTitle = $Handle.WindowTitle
        DurationMs = $elapsedMs
        Stdout     = $outBytes
        Stderr     = $errBytes
        CommandLine = $Handle.CommandLine
    }
}

# ---------------------------------------------------------------- 样本解析
function Resolve-InputPath {
    param([string]$Path)
    if (Test-Path -LiteralPath $Path) { return (Resolve-Path -LiteralPath $Path).Path }
    $fromRepo = Join-Path $repoRoot $Path
    if (Test-Path -LiteralPath $fromRepo) { return (Resolve-Path -LiteralPath $fromRepo).Path }
    return $null
}

function Get-SampleInputs {
    param([string[]]$Explicit, [bool]$HasExplicit)
    if ($HasExplicit -and $null -ne $Explicit -and $Explicit.Count -gt 0) {
        $raw = @()
        foreach ($s in $Explicit) {
            foreach ($piece in ([string]$s).Split(',')) {
                $trimmed = $piece.Trim()
                if ($trimmed) { $raw += $trimmed }
            }
        }
        # 允许把“探针父目录”作为样本：目录本身不是 txt 工程（无配置、无 代码/）
        # 时，展开为直接子目录。便于按批次跑 tests/difftest/cases/<批次>。
        $expanded = @()
        foreach ($item in $raw) {
            $resolvedItem = Resolve-InputPath $item
            if ($null -ne $resolvedItem -and
                (Test-Path -LiteralPath $resolvedItem -PathType Container) -and
                -not (Test-Path -LiteralPath (Join-Path $resolvedItem '配置.config.json')) -and
                -not (Test-Path -LiteralPath (Join-Path $resolvedItem '代码'))) {
                $expanded += @(Get-ChildItem -LiteralPath $resolvedItem -Directory |
                    Sort-Object Name |
                    ForEach-Object { $_.FullName })
            }
            else {
                $expanded += $item
            }
        }
        return $expanded
    }
    if (-not (Test-Path -LiteralPath $probesDir -PathType Container)) {
        throw "探针目录不存在: $probesDir"
    }
    return @(Get-ChildItem -LiteralPath $probesDir -Directory |
        Where-Object { $_.Name -like $Filter } |
        Sort-Object Name |
        ForEach-Object { $_.FullName })
}

# ---------------------------------------------------------------- 准备任务
function New-SampleTask {
    param(
        [int]$Index,
        [string]$Resolved,
        [string]$RunDir
    )
    $isDir = Test-Path -LiteralPath $Resolved -PathType Container
    if (-not $isDir -and [System.IO.Path]::GetExtension($Resolved).ToLowerInvariant() -ne '.e') {
        throw "样本既不是目录也不是 .e 文件: $Resolved"
    }
    $leaf = if ($isDir) {
        Split-Path -Leaf $Resolved
    }
    else {
        [System.IO.Path]::GetFileNameWithoutExtension($Resolved)
    }
    if (-not $leaf) { $leaf = "sample$Index" }
    $id = $leaf
    $suffix = 1
    while (Test-Path -LiteralPath (Join-Path $RunDir $id)) {
        $id = "$leaf-$suffix"
        $suffix++
    }

    $workDir = Join-Path $RunDir $id
    $projectDir = Join-Path $workDir 'project'
    $tempDir = Join-Path $workDir 'tmp'
    New-Item -ItemType Directory -Path $workDir -Force | Out-Null
    New-Item -ItemType Directory -Path $tempDir -Force | Out-Null

    $kind = if ($isDir) { 'txt' } else { 'e' }
    $efile = Join-Path $workDir "$id.e"
    $exeInput = $efile
    $programType = $null
    $configPath = $null
    $warnings = @()

    if ($kind -eq 'txt') {
        New-Item -ItemType Directory -Path $projectDir -Force | Out-Null
        Get-ChildItem -LiteralPath $Resolved -Force |
            Copy-Item -Destination $projectDir -Recurse -Force
        $exeInput = $projectDir
        $configPath = Join-Path $projectDir '配置.config.json'
        if (-not (Test-Path -LiteralPath $configPath -PathType Leaf)) {
            $warnings += 'missing_config_json'
        }
        else {
            try {
                $cfg = Get-Content -LiteralPath $configPath -Raw -Encoding UTF8 | ConvertFrom-Json
                $prop = $cfg.PSObject.Properties['程序类型']
                if ($null -ne $prop -and $null -ne $prop.Value) {
                    $programType = [int]$prop.Value
                }
            }
            catch {
                $warnings += ('config_parse_failed: ' + $_.Exception.Message)
            }
        }
    }
    else {
        Copy-Item -LiteralPath $Resolved -Destination $efile -Force
        $exeInput = $efile
    }

    # 可选 expect.json：声明该样本“预期双方都编译失败”，用于错误路径对照。
    # schema: { "result": "compile_error",
    #           "ecxx_contains": ["诊断子串"], "ecl_contains": ["诊断子串"],
    #           "ecxx_not_contains": [...], "ecl_not_contains": [...] }
    $expect = $null
    $expectPath = Join-Path $Resolved 'expect.json'
    if ($isDir -and (Test-Path -LiteralPath $expectPath -PathType Leaf)) {
        try {
            $expect = Get-Content -LiteralPath $expectPath -Raw -Encoding UTF8 | ConvertFrom-Json
        }
        catch {
            $warnings += ('expect_parse_failed: ' + $_.Exception.Message)
        }
    }
    $expectedCompileError = ($null -ne $expect -and
        $null -ne $expect.PSObject.Properties['result'] -and
        [string]$expect.result -eq 'compile_error')
    # 可选 expect.json：{ "ecl_defect": true, "expected_stdout": "...",
    #                     "expected_exit": 0, "reason": "..." }
    # 该模式只断言 ecxx 产物（stdout 字节 + 退出码），不与 ECL 对拍：
    # 用于 ECL 1.2.5.7 已确认的缺陷样本（如通用型实参不装箱）。
    $eclDefect = ($null -ne $expect -and
        $null -ne $expect.PSObject.Properties['ecl_defect'] -and
        [bool]$expect.ecl_defect)
    $expectedStdoutBytes = $null
    $expectedExit = 0
    $eclDefectReason = ''
    if ($eclDefect) {
        if ($null -eq $expect.PSObject.Properties['expected_stdout']) {
            $warnings += 'ecl_defect_missing_expected_stdout'
        }
        else {
            $expectedStdoutBytes =
                $gbk.GetBytes([string]$expect.expected_stdout)
        }
        if ($null -ne $expect.PSObject.Properties['expected_exit']) {
            $expectedExit = [int]$expect.expected_exit
        }
        if ($null -ne $expect.PSObject.Properties['reason']) {
            $eclDefectReason = [string]$expect.reason
        }
    }

    return [pscustomobject]@{
        Index          = $Index
        Id             = $id
        Source         = $Resolved
        Kind           = $kind
        WorkDir        = $workDir
        ProjectDir     = $projectDir
        TempDir        = $tempDir
        EFile          = $efile
        ExeInput       = $exeInput
        EcxxExe        = (Join-Path $workDir "$id.ecxx.exe")
        EclExe         = (Join-Path $workDir "$id.ecl.exe")
        ConfigPath     = $configPath
        ProgramType    = $programType
        Warnings       = $warnings

        Status         = 'pending'
        Phase          = ''
        Error          = ''
        Note           = ''
        DiffDetail     = ''
        DiffOffset     = -1

        T2eDone        = $false
        EcxxDone       = $false
        EclDone        = $false
        CompileOk      = $false
        CompileMs      = [int64]0

        ExpectedCompileError = $expectedCompileError
        Expect         = $expect
        EclDefect      = $eclDefect
        ExpectedStdoutBytes = $expectedStdoutBytes
        ExpectedExit   = $expectedExit
        EclDefectReason = $eclDefectReason
        EcxxFailed     = $false
        EclFailed      = $false
        EcxxExitCode   = $null
        EclExitCode    = $null
        EcxxDiagnostic = ''
        EclDiagnostic  = ''

        EcxxDurationMs = [int64]0
        EclDurationMs  = [int64]0
        EclCommand     = ''
        InlineAssembler = [bool]($EclLib.Count -gt 0)

        EcxxRun        = $null
        EclRun         = $null
        RunMs          = [int64]0
        StdoutEqual    = $null
        ExitEqual      = $null
        SawWindow      = $false
    }
}

# ---------------------------------------------------------------- 编译调度
function Get-NextCompileStep {
    param($Task)
    if ($Task.Kind -eq 'txt' -and -not $Task.T2eDone) { return 't2e' }
    if (-not $Task.EcxxDone) { return 'ecxx' }
    if (-not $Task.EclDone) { return 'ecl' }
    return $null
}

function Start-CompileStep {
    param($Task, [string]$Step)
    $file = $Ecxx
    $argList = @()
    $envOverrides = @{}
    switch ($Step) {
        't2e' {
            $file = $Ecxx
            $argList = @('t2e', $Task.ProjectDir, $Task.EFile)
        }
        'ecxx' {
            $file = $Ecxx
            $argList = @('exe', $Task.ExeInput, $Task.EcxxExe)
        }
        'ecl' {
            $file = $Ecl
            $argList = @('make', $Task.EFile, $Task.EclExe, '-epath', $Epath, '-s', '-nologo', '-utf8')
            if ($EclLib.Count -gt 0) {
                $argList += @('-lib', ($EclLib -join ';'))
            }
            $Task.EclCommand = Format-CommandLine $file $argList
            # ECL 的 link.exe/CVTRES 使用固定名 %TEMP%\lnk4，并发必须隔离 TMP/TEMP。
            $envOverrides = @{ TMP = $Task.TempDir; TEMP = $Task.TempDir }
        }
        default { throw "未知编译步骤: $Step" }
    }
    $h = Start-CapturedProcess -FilePath $file -ArgList $argList -WorkDir $Task.WorkDir -EnvOverrides $envOverrides
    $h | Add-Member -NotePropertyName Task -NotePropertyValue $Task
    $h | Add-Member -NotePropertyName Step -NotePropertyValue $Step
    return $h
}

function Save-CompileLog {
    param($Task, [string]$Step, $Result)
    $prefix = Join-Path $Task.WorkDir ("compile-$Step")
    Write-Utf8File "$prefix.stdout.log" (Get-SafeText $Result.Stdout)
    Write-Utf8File "$prefix.stderr.log" (Get-SafeText $Result.Stderr)
}

function Complete-CompileStep {
    param($Task, $Handle, $Result)
    Save-CompileLog -Task $Task -Step $Handle.Step -Result $Result
    if ($Result.TimedOut) {
        $Task.Status = 'ERROR'
        $Task.Phase = $Handle.Step
        $Task.Error = "$($Handle.Step) 超时 (${CompileTimeoutSec}s)"
        return $false
    }
    switch ($Handle.Step) {
        't2e' {
            if ($Result.ExitCode -eq 0 -and (Get-FileSizeOrZero $Task.EFile) -gt 0) {
                $Task.T2eDone = $true
                return $true
            }
            $Task.Status = 'ERROR'
            $Task.Phase = 't2e'
            $Task.Error = "t2e 失败: exit=$($Result.ExitCode), e_size=$(Get-FileSizeOrZero $Task.EFile)"
            return $false
        }
        'ecxx' {
            $Task.EcxxDurationMs = $Result.DurationMs
            $Task.EcxxExitCode = $Result.ExitCode
            $Task.EcxxDiagnostic = ((Get-SafeText $Result.Stdout) + "`n" + (Get-SafeText $Result.Stderr))
            $compiled = ($Result.ExitCode -eq 0 -and (Get-FileSizeOrZero $Task.EcxxExe) -gt 0)
            if ($compiled) {
                $Task.EcxxDone = $true
                return $true
            }
            # 预期编译失败的样本：记录失败后继续跑 ECL，以便对照双方诊断/退出码。
            if ($Task.ExpectedCompileError) {
                $Task.EcxxFailed = $true
                $Task.EcxxDone = $true
                return $true
            }
            $Task.Status = 'ERROR'
            $Task.Phase = 'ecxx'
            $Task.Error = "ecxx 编译失败: exit=$($Result.ExitCode), exe_size=$(Get-FileSizeOrZero $Task.EcxxExe)"
            return $false
        }
        'ecl' {
            $Task.EclDurationMs = $Result.DurationMs
            $Task.EclExitCode = $Result.ExitCode
            $text = Get-SafeText $Result.Stdout
            $errText = Get-SafeText $Result.Stderr
            $Task.EclDiagnostic = ($text + "`n" + $errText)
            if ($text -match '忽略无效参数') { $Task.Warnings += 'ecl_warned_ignored_argument' }
            if ($text -match '内联汇编插件') { $Task.Warnings += 'inline_assembler_active' }
            # ECL 成功码实测为 1（正版敬告）；判据同时要求产物存在且非空。
            $codeOk = ($Result.ExitCode -eq 0 -or $Result.ExitCode -eq 1)
            if ($codeOk -and (Get-FileSizeOrZero $Task.EclExe) -gt 0) {
                $Task.EclDone = $true
                return $true
            }
            if ($Task.ExpectedCompileError) {
                $Task.EclFailed = $true
                $Task.EclDone = $true
                return $true
            }
            $Task.Status = 'ERROR'
            $Task.Phase = 'ecl'
            $Task.Error = "ECL 编译失败: exit=$($Result.ExitCode), exe_size=$(Get-FileSizeOrZero $Task.EclExe)"
            return $false
        }
    }
    return $false
}

function Complete-ExpectedCompileError {
    # 预期编译失败样本：ecxx 与 ECL 必须都拒绝（无产物），并按 expect.json
    # 的可选子串约束核对诊断。只有双方一致失败才算 PASS。
    param($Task)
    if ($Task.Status -eq 'ERROR') { return }
    $problems = @()
    if (-not $Task.EcxxFailed) { $problems += 'ecxx 编译成功（预期失败）' }
    if (-not $Task.EclFailed) { $problems += 'ECL 编译成功（预期失败）' }
    if ($null -ne $Task.Expect) {
        foreach ($pair in @(
                @{ key = 'ecxx_contains'; text = $Task.EcxxDiagnostic; side = 'ecxx' },
                @{ key = 'ecl_contains'; text = $Task.EclDiagnostic; side = 'ECL' },
                @{ key = 'ecxx_not_contains'; text = $Task.EcxxDiagnostic; side = 'ecxx'; negate = $true },
                @{ key = 'ecl_not_contains'; text = $Task.EclDiagnostic; side = 'ECL'; negate = $true })) {
            $prop = $Task.Expect.PSObject.Properties[$pair.key]
            if ($null -eq $prop -or $null -eq $prop.Value) { continue }
            foreach ($needle in @($prop.Value)) {
                if ($null -eq $needle -or [string]$needle -eq '') { continue }
                $found = $pair.text.Contains([string]$needle)
                $negate = $pair.ContainsKey('negate') -and [bool]$pair.negate
                if ($negate -and $found) {
                    $problems += "$($pair.side) 诊断不应包含 '$needle'"
                }
                elseif (-not $negate -and -not $found) {
                    $problems += "$($pair.side) 诊断缺少 '$needle'"
                }
            }
        }
    }
    if ($problems.Count -gt 0) {
        $Task.Status = 'ERROR'
        $Task.Phase = 'expected-error'
        $Task.Error = ($problems -join '; ')
        return
    }
    $Task.Status = 'PASS'
    $Task.Phase = 'compile-error'
    $Task.Note = 'expected compile error: ecxx/ECL 均拒绝，诊断符合预期'
    $Task.StdoutEqual = $true
    $Task.ExitEqual = $true
}

function Invoke-CompilePhase {
    param([object[]]$Tasks)
    $queue = New-Object System.Collections.Queue
    foreach ($t in $Tasks) { $queue.Enqueue($t) }
    $running = @()

    while ($queue.Count -gt 0 -or $running.Count -gt 0) {
        while ($running.Count -lt $Jobs -and $queue.Count -gt 0) {
            $t = $queue.Dequeue()
            if ($t.Status -eq 'ERROR') { continue }
            $step = Get-NextCompileStep $t
            if ($null -eq $step) {
                if ($t.ExpectedCompileError) {
                    Complete-ExpectedCompileError $t
                }
                else {
                    $t.CompileOk = $true
                    $t.Status = 'compiled'
                }
                continue
            }
            try {
                $h = Start-CompileStep -Task $t -Step $step
                $running += $h
            }
            catch {
                $t.Status = 'ERROR'
                $t.Phase = $step
                $t.Error = "$step 启动失败: $($_.Exception.Message)"
            }
        }
        if ($running.Count -eq 0) { break }
        Start-Sleep -Milliseconds 30
        $remaining = @()
        foreach ($h in $running) {
            $exited = $false
            try { $exited = $h.Proc.HasExited } catch { $exited = $true }
            $elapsed = [int]((Get-Date) - $h.StartedAt).TotalMilliseconds
            if (-not $exited -and $elapsed -gt ($CompileTimeoutSec * 1000)) {
                $h.TimedOut = $true
                Stop-ProcessTree $h.Proc.Id
                Start-Sleep -Milliseconds 200
                $exited = $true
            }
            if (-not $exited) {
                $remaining += $h
                continue
            }
            $result = Complete-CapturedProcess -Handle $h
            $t = $h.Task
            $t.CompileMs += $result.DurationMs
            $ok = Complete-CompileStep -Task $t -Handle $h -Result $result
            if ($ok -and $t.Status -ne 'ERROR') {
                $next = Get-NextCompileStep $t
                if ($null -eq $next) {
                    if ($t.ExpectedCompileError) {
                        Complete-ExpectedCompileError $t
                    }
                    else {
                        $t.CompileOk = $true
                        $t.Status = 'compiled'
                    }
                }
                else {
                    try {
                        $remaining += (Start-CompileStep -Task $t -Step $next)
                    }
                    catch {
                        $t.Status = 'ERROR'
                        $t.Phase = $next
                        $t.Error = "$next 启动失败: $($_.Exception.Message)"
                    }
                }
            }
        }
        $running = $remaining
    }
}

# ---------------------------------------------------------------- 运行与比较
function Invoke-ProductRun {
    param([string]$Path, [string]$WorkDir, [string]$Side, [int]$TimeoutSec)
    $prefix = Join-Path $WorkDir "run-$Side"
    $h = Start-CapturedProcess -FilePath $Path -ArgList @() -WorkDir $WorkDir
    $timeoutMs = $TimeoutSec * 1000
    while ($true) {
        $exited = $false
        try { $exited = $h.Proc.HasExited } catch { $exited = $true }
        if ($exited) { break }
        try {
            if ($h.Proc.MainWindowHandle -ne [IntPtr]::Zero) {
                $h.SawWindow = $true
                try { $h.WindowTitle = $h.Proc.MainWindowTitle } catch { }
            }
        } catch { }
        $elapsed = [int]((Get-Date) - $h.StartedAt).TotalMilliseconds
        if ($elapsed -gt $timeoutMs) {
            $h.TimedOut = $true
            Stop-ProductProcesses $Path
            Stop-ProcessTree $h.Proc.Id
            Start-Sleep -Milliseconds 200
            break
        }
        Start-Sleep -Milliseconds 40
    }
    $result = Complete-CapturedProcess -Handle $h
    # 无论正常退出与否，都清理可能残留的同名进程与窗口。
    Stop-ProductProcesses $Path
    Write-BytesFile "$prefix.stdout.bin" $result.Stdout
    Write-BytesFile "$prefix.stderr.bin" $result.Stderr
    Write-Utf8File "$prefix.stdout.log" (Get-SafeText $result.Stdout)
    Write-Utf8File "$prefix.stderr.log" (Get-SafeText $result.Stderr)
    return $result
}

function Invoke-RunPhase {
    param([object[]]$Tasks)
    foreach ($t in $Tasks) {
        if ($t.Status -ne 'compiled') { continue }
        if ($null -ne $t.ProgramType -and $t.ProgramType -eq 0 -and $GuiMode -eq 'Skip') {
            $t.Status = 'SKIP'
            $t.Phase = 'run'
            $t.Error = 'GUI 工程（程序类型=0），按 -GuiMode Skip 跳过'
            continue
        }
        $runStart = Get-Date
        if ($t.EclDefect) {
            # ECL-DEFECT：只运行/断言 ecxx（ECL 已确认的缺陷不复刻）。
            $ecxxRun = $null
            try {
                $ecxxRun = Invoke-ProductRun -Path $t.EcxxExe `
                    -WorkDir $t.WorkDir -Side 'ecxx' -TimeoutSec $RunTimeoutSec
            }
            catch {
                $t.Status = 'ERROR'
                $t.Phase = 'run'
                $t.Error = '运行失败: ' + $_.Exception.Message
                continue
            }
            $t.RunMs = [int64]((Get-Date) - $runStart).TotalMilliseconds
            $t.EcxxRun = $ecxxRun
            if ($ecxxRun.TimedOut) {
                $t.Status = 'ERROR'
                $t.Phase = 'run'
                $t.Error = "运行超时 (${RunTimeoutSec}s)，已强制结束"
                continue
            }
            if ($null -eq $ecxxRun.ExitCode) {
                $t.Status = 'ERROR'
                $t.Phase = 'run'
                $t.Error = '无法读取运行退出码'
                continue
            }
            $problems = @()
            if ($ecxxRun.ExitCode -ne $t.ExpectedExit) {
                $problems += "exit ecxx=$($ecxxRun.ExitCode) 期望=$($t.ExpectedExit)"
            }
            if ($null -eq $t.ExpectedStdoutBytes) {
                $problems += 'expect.json 缺少 expected_stdout'
            }
            elseif (-not (Test-BytesEqual $ecxxRun.Stdout $t.ExpectedStdoutBytes)) {
                $t.DiffOffset = Get-FirstDiffOffset $ecxxRun.Stdout $t.ExpectedStdoutBytes
                $problems += "stdout 不同 @$($t.DiffOffset) (ecxx=$($ecxxRun.Stdout.Length)B 期望=$($t.ExpectedStdoutBytes.Length)B)"
            }
            if ($problems.Count -gt 0) {
                $t.Status = 'DIFF'
                $t.DiffDetail = $problems -join '; '
            }
            else {
                $t.Status = 'PASS'
                $t.Note = 'ECL-DEFECT: 只断言 ecxx（' +
                    $(if ($t.EclDefectReason) { $t.EclDefectReason } else { 'ECL 缺陷豁免' }) + '）'
                $t.StdoutEqual = $true
                $t.ExitEqual = $true
            }
            continue
        }
        try {
            $ecxxRun = Invoke-ProductRun -Path $t.EcxxExe -WorkDir $t.WorkDir `
                -Side 'ecxx' -TimeoutSec $RunTimeoutSec
            $eclRun = Invoke-ProductRun -Path $t.EclExe -WorkDir $t.WorkDir `
                -Side 'ecl' -TimeoutSec $RunTimeoutSec
        }
        catch {
            $t.Status = 'ERROR'
            $t.Phase = 'run'
            $t.Error = '运行失败: ' + $_.Exception.Message
            continue
        }
        $t.RunMs = [int64]((Get-Date) - $runStart).TotalMilliseconds
        $t.EcxxRun = $ecxxRun
        $t.EclRun = $eclRun

        # 运行超时：.e 输入无法预知 GUI，检测到窗口按 SKIP；否则 ERROR。
        if ($ecxxRun.TimedOut -or $eclRun.TimedOut) {
            $windowSeen = $ecxxRun.SawWindow -or $eclRun.SawWindow
            if ($null -eq $t.ProgramType -and $windowSeen) {
                $t.Status = 'SKIP'
                $t.Phase = 'run'
                $t.Error = '运行超时且检测到窗口（疑似 GUI），已强制结束并按 SKIP 处理'
            }
            else {
                $t.Status = 'ERROR'
                $t.Phase = 'run'
                $t.Error = "运行超时 (${RunTimeoutSec}s)，已强制结束"
                $t.SawWindow = $windowSeen
            }
            continue
        }
        if ($null -eq $ecxxRun.ExitCode -or $null -eq $eclRun.ExitCode) {
            $t.Status = 'ERROR'
            $t.Phase = 'run'
            $t.Error = '无法读取运行退出码'
            continue
        }

        $t.StdoutEqual = Test-BytesEqual $ecxxRun.Stdout $eclRun.Stdout
        $t.ExitEqual = ($ecxxRun.ExitCode -eq $eclRun.ExitCode)
        if ($t.StdoutEqual -and $t.ExitEqual) {
            $t.Status = 'PASS'
            continue
        }
        $t.Status = 'DIFF'
        $reasons = @()
        if (-not $t.ExitEqual) {
            $reasons += "exit ecxx=$($ecxxRun.ExitCode) ecl=$($eclRun.ExitCode)"
        }
        if (-not $t.StdoutEqual) {
            $t.DiffOffset = Get-FirstDiffOffset $ecxxRun.Stdout $eclRun.Stdout
            $reasons += "stdout 不同 @$($t.DiffOffset) (ecxx=$($ecxxRun.Stdout.Length)B ecl=$($eclRun.Stdout.Length)B)"
        }
        $t.DiffDetail = $reasons -join '; '
    }
}

# ---------------------------------------------------------------- 主流程
$startAll = Get-Date

foreach ($tool in @($Ecxx, $Ecl)) {
    if (-not (Test-Path -LiteralPath $tool -PathType Leaf)) {
        Write-Host "difftest: 工具不存在: $tool" -ForegroundColor Red
        exit 2
    }
}
if ($EclLib.Count -gt 0 -and -not (Test-Path -LiteralPath $Epath -PathType Leaf)) {
    Write-Host "difftest: ECL -epath 不存在: $Epath" -ForegroundColor Red
    exit 2
}

try {
    $hasExplicitSamples = ($PSBoundParameters.ContainsKey('Samples') -and
        $null -ne $Samples -and $Samples.Count -gt 0)
    $inputs = @(Get-SampleInputs -Explicit $Samples -HasExplicit $hasExplicitSamples)
}
catch {
    Write-Host ("difftest: " + $_.Exception.Message) -ForegroundColor Red
    exit 2
}
if ($inputs.Count -eq 0) {
    Write-Host "difftest: 没有匹配的样本" -ForegroundColor Red
    exit 2
}

$resolvedInputs = @()
foreach ($input in $inputs) {
    $resolved = Resolve-InputPath $input
    if ($null -eq $resolved) {
        Write-Host "difftest: 样本不存在: $input" -ForegroundColor Red
        exit 2
    }
    $resolvedInputs += $resolved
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

Write-Host "[difftest] 运行目录: $runDir"
Write-Host ("[difftest] 样本 {0} 个；并发 {1}；InlineAssembler={2}" -f `
    $resolvedInputs.Count, $Jobs, [bool]($EclLib.Count -gt 0))

$tasks = @()
$idx = 0
foreach ($resolved in $resolvedInputs) {
    try {
        $tasks += (New-SampleTask -Index $idx -Resolved $resolved -RunDir $runDir)
    }
    catch {
        Write-Host ("difftest: 准备样本失败 {0}: {1}" -f $resolved, $_.Exception.Message) -ForegroundColor Red
        exit 2
    }
    $idx++
}

# 编译阶段（并发）
Invoke-CompilePhase -Tasks $tasks
# 运行阶段（串行）
Invoke-RunPhase -Tasks $tasks

# ---------------------------------------------------------------- 汇总
$passCount = @($tasks | Where-Object { $_.Status -eq 'PASS' }).Count
$diffCount = @($tasks | Where-Object { $_.Status -eq 'DIFF' }).Count
$errorCount = @($tasks | Where-Object { $_.Status -eq 'ERROR' }).Count
$skipCount = @($tasks | Where-Object { $_.Status -eq 'SKIP' }).Count
$totalMs = [int64]((Get-Date) - $startAll).TotalMilliseconds

$entries = @()
foreach ($t in $tasks) {
    $ecxxRun = $t.EcxxRun
    $eclRun = $t.EclRun
    $entry = [ordered]@{
        id               = $t.Id
        source           = $t.Source
        kind             = $t.Kind
        status           = $t.Status
        phase            = $t.Phase
        error            = $t.Error
        note             = $t.Note
        expected_compile_error = [bool]$t.ExpectedCompileError
        ecl_defect       = [bool]$t.EclDefect
        diff             = $t.DiffDetail
        diff_offset      = $t.DiffOffset
        program_type     = $t.ProgramType
        warnings         = @($t.Warnings)
        inline_assembler = $t.InlineAssembler
        ecl_lib          = @($EclLib)
        compile_ms       = $t.CompileMs
        run_ms           = $t.RunMs
        ecxx             = [ordered]@{
            duration_ms = $t.EcxxDurationMs
            compile_exit = $t.EcxxExitCode
            compile_failed = [bool]$t.EcxxFailed
            diagnostic_preview = (Get-TextPreview ([string]$t.EcxxDiagnostic) 240)
            exit_code   = if ($null -ne $ecxxRun) { $ecxxRun.ExitCode } else { $null }
            timed_out   = if ($null -ne $ecxxRun) { [bool]$ecxxRun.TimedOut } else { $false }
            stdout_size = if ($null -ne $ecxxRun) { $ecxxRun.Stdout.Length } else { $null }
            stdout_sha256 = if ($null -ne $ecxxRun) { Get-BytesSha256 $ecxxRun.Stdout } else { $null }
            stdout_preview = if ($null -ne $ecxxRun) { Format-BytesPreview $ecxxRun.Stdout } else { '' }
        }
        ecl              = [ordered]@{
            duration_ms = $t.EclDurationMs
            compile_exit = $t.EclExitCode
            compile_failed = [bool]$t.EclFailed
            diagnostic_preview = (Get-TextPreview ([string]$t.EclDiagnostic) 240)
            exit_code   = if ($null -ne $eclRun) { $eclRun.ExitCode } else { $null }
            timed_out   = if ($null -ne $eclRun) { [bool]$eclRun.TimedOut } else { $false }
            stdout_size = if ($null -ne $eclRun) { $eclRun.Stdout.Length } else { $null }
            stdout_sha256 = if ($null -ne $eclRun) { Get-BytesSha256 $eclRun.Stdout } else { $null }
            stdout_preview = if ($null -ne $eclRun) { Format-BytesPreview $eclRun.Stdout } else { '' }
        }
        paths            = [ordered]@{
            work        = $t.WorkDir
            e           = $t.EFile
            ecxx_exe    = $t.EcxxExe
            ecl_exe     = $t.EclExe
            ecxx_stdout = (Join-Path $t.WorkDir 'run-ecxx.stdout.log')
            ecl_stdout  = (Join-Path $t.WorkDir 'run-ecl.stdout.log')
        }
    }
    $entries += $entry
}

$summary = [ordered]@{
    schema        = 'ecxx-difftest/1'
    generated_at  = (Get-Date).ToString('o')
    run_dir       = $runDir
    jobs          = $Jobs
    keep          = [bool]$Keep
    gui_mode      = $GuiMode
    ecxx          = $Ecxx
    ecl           = $Ecl
    epath         = $Epath
    ecl_lib       = @($EclLib)
    inline_assembler = [bool]($EclLib.Count -gt 0)
    samples       = @($resolvedInputs)
    totals        = [ordered]@{
        elapsed_ms = $totalMs
        total      = $tasks.Count
        pass       = $passCount
        diff       = $diffCount
        error      = $errorCount
        skip       = $skipCount
        expected_compile_error_pass = @($tasks |
            Where-Object { $_.ExpectedCompileError -and $_.Status -eq 'PASS' }).Count
        ecl_defect_pass = @($tasks |
            Where-Object { $_.EclDefect -and $_.Status -eq 'PASS' }).Count
    }
    results       = @($entries)
}
$summaryPath = Join-Path $runDir 'summary.json'
[System.IO.File]::WriteAllText($summaryPath, ($summary | ConvertTo-Json -Depth 12), $utf8NoBom)

Write-Host ''
Write-Host ("{0,-18} {1,-6} {2,6} {3,6} {4,8} {5,9} {6}" -f `
    'sample', 'status', 'ecxx', 'ecl', 'stdout', 'compile', 'note')
foreach ($e in $entries) {
    $stdoutCell = '-'
    if ($null -ne $e.ecxx.stdout_size -and $null -ne $e.ecl.stdout_size) {
        if ($e.ecxx.stdout_sha256 -eq $e.ecl.stdout_sha256) {
            $stdoutCell = 'same'
        }
        elseif ($e.diff_offset -ge 0) {
            $stdoutCell = "@$($e.diff_offset)"
        }
        else {
            $stdoutCell = 'DIFF'
        }
    }
    $note = if ($e.note) { $e.note } elseif ($e.error) { $e.error } elseif ($e.diff) { $e.diff } else { '' }
    if ($note.Length -gt 70) { $note = $note.Substring(0, 70) + '...' }
    $ecxxCell = if ($null -ne $e.ecxx.exit_code) { $e.ecxx.exit_code }
        elseif ($null -ne $e.ecxx.compile_exit) { 'c' + $e.ecxx.compile_exit }
        else { '-' }
    $eclCell = if ($e.ecl_defect) { 'defect' }
        elseif ($null -ne $e.ecl.exit_code) { $e.ecl.exit_code }
        elseif ($null -ne $e.ecl.compile_exit) { 'c' + $e.ecl.compile_exit }
        else { '-' }
    Write-Host ("{0,-18} {1,-6} {2,6} {3,6} {4,8} {5,9} {6}" -f `
        $e.id, $e.status, $ecxxCell, $eclCell,
        $stdoutCell, ($e.compile_ms.ToString() + 'ms'), $note)
}

foreach ($e in $entries) {
    if ($e.status -eq 'PASS' -or $e.status -eq 'SKIP') { continue }
    Write-Host ''
    Write-Host ("[{0}] {1}" -f $e.status, $e.id) -ForegroundColor $(if ($e.status -eq 'DIFF') { 'Yellow' } else { 'Red' })
    if ($e.error) { Write-Host ("  错误: " + $e.error) }
    if ($e.diff) { Write-Host ("  差异: " + $e.diff) }
    if ($e.status -eq 'DIFF') {
        if ($e.diff_offset -ge 0) { Write-Host ("  stdout 首个差异偏移: " + $e.diff_offset) }
        Write-Host ("  ecxx stdout: " + $e.ecxx.stdout_preview)
        Write-Host ("  ecl  stdout: " + $e.ecl.stdout_preview)
    }
    Write-Host ("  工作目录: " + $e.paths.work)
}

Write-Host ''
Write-Host ("[difftest] summary: {0}" -f $summaryPath)
Write-Host ("[difftest] 总耗时 {0} ms；PASS {1}，DIFF {2}，ERROR {3}，SKIP {4}" -f `
    $totalMs, $passCount, $diffCount, $errorCount, $skipCount)

# 默认删除源工程副本与临时目录；-Keep 全保留。
if (-not $Keep) {
    foreach ($t in $tasks) {
        if (Test-Path -LiteralPath $t.ProjectDir) {
            try { Remove-Item -LiteralPath $t.ProjectDir -Recurse -Force -ErrorAction SilentlyContinue } catch { }
        }
        if (Test-Path -LiteralPath $t.TempDir) {
            try { Remove-Item -LiteralPath $t.TempDir -Recurse -Force -ErrorAction SilentlyContinue } catch { }
        }
    }
}

# 最终兜底：清理所有产物进程。
foreach ($t in $tasks) {
    Stop-ProductProcesses $t.EcxxExe
    Stop-ProductProcesses $t.EclExe
}

if ($errorCount -gt 0) { exit 2 }
if ($diffCount -gt 0) { exit 1 }
exit 0
