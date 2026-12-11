# ecxx performance baseline (G2b).
# Measures wall time / internal stage time / peak working set for typical commands.
# Every measurement runs an independent ecxx process. Outputs JSON + CSV + a summary table.
#
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts/bench.ps1 -Samples 3
#   powershell ... -Samples 3 -SkipExe
#   powershell ... -Samples 3 -SkipFullBuild
#
# Notes:
# - PeakWorkingSet64 is polled every 2 ms while the process is alive; link.exe runs as
#   a child of ecxx and its memory is NOT included.
# - "startup" wall time includes Windows process creation/loader; the internal startup
#   value comes from the self-test W1:BENCH line and is the value checked against budget.
# - Effective input size = main .e size + the sizes of all module .ec files declared in
#   the 0x0C/0x0F module table (parsed from `ecxx info --verbose`). This is the input the
#   compiler actually consumes; memory ratios must use it rather than the main .e alone.
# - Full clean build runs at the end by default (-SkipFullBuild to disable). It is only
#   recorded; if it exceeds 5 minutes it is marked as such.

param(
    [ValidateRange(1, 20)]
    [int]$Samples = 3,
    [string]$OutDir = 'tmp/g2b',
    [switch]$SkipExe,
    [switch]$SkipFullBuild,
    [switch]$SkipSelfTest
)

$ErrorActionPreference = 'Stop'

$root = $PSScriptRoot
if (-not $root) { $root = Split-Path -Parent $MyInvocation.MyCommand.Path }
$root = Split-Path -Parent $root
$desktop = Split-Path -Parent $root
$exe = Join-Path $root 'build\ecxx.exe'
$buildScript = Join-Path $root 'scripts\build.ps1'
$psExe = (Get-Process -Id $PID).Path

if (-not (Test-Path $exe)) { throw "ecxx.exe not found: $exe (run scripts/build.ps1 first)" }
if (-not (Test-Path $buildScript)) { throw "build.ps1 not found: $buildScript" }

if (-not [System.IO.Path]::IsPathRooted($OutDir)) {
    $OutDir = Join-Path $root $OutDir
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$artifactRoot = Join-Path $OutDir 'g2b-artifacts'
if (Test-Path $artifactRoot) { Remove-Item -Recurse -Force $artifactRoot }
New-Item -ItemType Directory -Force -Path $artifactRoot | Out-Null

# ---------------------------------------------------------------- samples
$test2 = Join-Path $desktop 'test2'
$test1Dir = Join-Path $desktop 'test'
$test3Dir = Join-Path $desktop 'test3'

$sampleList = [System.Collections.Generic.List[object]]::new()

# Sum the declared module .ec sizes from the 0x0C/0x0F module table. `info --verbose`
# prints one tab-separated line per module:
#   module <idx> <name> <path> <size> <tag map...>
# The size column is the compile-time module payload; it is available even when the
# external .ec file is not installed next to the sample.
function Get-ModuleBytes([string]$path) {
    $sum = [int64]0
    # Decode the child process output as UTF-8 explicitly. Pipe capture (`& $exe ...`)
    # uses the console code page (GBK on zh-CN): illegal UTF-8 byte sequences are
    # replaced together with the following tab, which silently drops the size column
    # for module names/paths containing such characters (W29/A6: 27/31 modules counted).
    try {
        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = $exe
        $psi.Arguments = 'info --verbose "{0}"' -f $path
        $psi.UseShellExecute = $false
        $psi.RedirectStandardOutput = $true
        $psi.RedirectStandardError = $true
        $psi.StandardOutputEncoding = [System.Text.Encoding]::UTF8
        $psi.StandardErrorEncoding = [System.Text.Encoding]::UTF8
        $psi.CreateNoWindow = $true
        $proc = [System.Diagnostics.Process]::Start($psi)
        $out = $proc.StandardOutput.ReadToEnd()
        $null = $proc.StandardError.ReadToEnd()
        $proc.WaitForExit()
        if ($proc.ExitCode -ne 0) {
            Write-Warning ("info --verbose failed for {0} (exit {1}); module bytes counted as 0" -f $path, $proc.ExitCode)
            return [int64]0
        }
    } catch {
        Write-Warning ("module input size unavailable for {0}: {1}" -f $path, $_.Exception.Message)
        return [int64]0
    }
    foreach ($line in ($out -split "`r?`n")) {
        if ($line -notmatch '^module\t') { continue }
        $fields = $line -split "`t"
        if ($fields.Count -lt 5) { continue }
        $value = [int64]0
        if ([int64]::TryParse($fields[4], [ref]$value)) {
            $sum += $value
        } else {
            Write-Warning ("module size column not parsed for {0}: [{1}]" -f $path, $fields[4])
        }
    }
    return $sum
}

function Add-Sample([string]$name, [string]$path) {
    if (-not (Test-Path $path)) { throw "sample not found: $path" }
    $item = Get-Item $path
    $moduleBytes = Get-ModuleBytes $item.FullName
    $sampleList.Add([pscustomobject]@{
        Name        = $name
        Path        = $item.FullName
        MainBytes   = $item.Length
        ModuleBytes = $moduleBytes
        Bytes       = $item.Length + $moduleBytes
    })
}
Add-Sample 'console' (Join-Path $test2 'console.e')
Add-Sample 'test1'   (Join-Path $test2 'test1.e')
# Desktop/test/edge.e 在新环境可能不存在；回退到 Desktop/test2/edge.e。
$edgeSample = $null
foreach ($candidate in @((Join-Path $test1Dir 'edge.e'),
                         (Join-Path $test2 'edge.e'),
                         (Join-Path $root 'tmp/n4-1/edge_back_final.e'))) {
    if (Test-Path $candidate) { $edgeSample = $candidate; break }
}
if ($edgeSample) { Add-Sample 'edge' $edgeSample }
# Desktop/test3 在新环境可能不存在；回退到仓库样本（r30-r4 为当前有效输入样本）。
$test3Sample = $null
foreach ($candidate in @((Join-Path $test3Dir 'test3.e'),
                         (Join-Path $root 'tmp/r30-r4/test3/test3.e'),
                         (Join-Path $root 'tmp/w12/test3.e'))) {
    if (Test-Path $candidate) { $test3Sample = $candidate; break }
}
if ($test3Sample) { Add-Sample 'test3' $test3Sample }

# 大工程优先用 Desktop/test3 下的样本；缺失时回退到两个真实工程。
$bigFiles = @()
if (Test-Path $test3Dir) {
    $bigFiles = @(Get-ChildItem -Path $test3Dir -Filter '*.e' | Sort-Object Length -Descending)
}
if ($bigFiles.Count -lt 2) {
    $bigFiles = @()
    $fallback = @(
        'D:\源码\整理文件\f1_client_pre_input\客户端自用版本 - 关检融合版.e',
        (Join-Path $root 'tmp/f1core-wt/接单系统 - 报文版 - 模块化.e'),
        'D:\源码\整理文件\F1_core_client\接单系统 - 报文版 - 模块化.e',
        # 自造 IDE 规范化大样本（ECL 输出，rG-samples）。
        (Join-Path $root 'tmp/rG-samples/out/S2_ide.e'),
        (Join-Path $root 'tmp/rG-samples/out/S1_ide.e')
    )
    foreach ($candidate in $fallback) {
        if (Test-Path $candidate) { $bigFiles += Get-Item $candidate }
    }
}
# client/jiedan 样本缺失时跳过对应行（不整体失败）；预算判定只对实际
# 存在的样本生效（下面按 summary 行是否为 null 判断）。
if ($bigFiles.Count -ge 1) { Add-Sample 'client' $bigFiles[0].FullName }
if ($bigFiles.Count -ge 2) { Add-Sample 'jiedan' $bigFiles[1].FullName }
if ($bigFiles.Count -lt 2) {
    Write-Warning ("only {0} big sample(s) found; missing client/jiedan rows are skipped" -f $bigFiles.Count)
}

# ---------------------------------------------------------------- helpers
function Quote-Arg([string]$value) {
    return '"' + ($value -replace '"', '\"') + '"'
}

function Invoke-Process {
    param(
        [string]$FileName,
        [string[]]$ArgList,
        [int]$PollMs = 2,
        [int]$TimeoutMs = 0
    )
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $FileName
    $psi.Arguments = (($ArgList | ForEach-Object { Quote-Arg $_ }) -join ' ')
    $psi.WorkingDirectory = $root
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.CreateNoWindow = $true
    try {
        $psi.StandardOutputEncoding = [System.Text.Encoding]::UTF8
        $psi.StandardErrorEncoding = [System.Text.Encoding]::UTF8
    } catch { }

    $p = New-Object System.Diagnostics.Process
    $p.StartInfo = $psi
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    if (-not $p.Start()) { throw "failed to start: $FileName" }
    $outTask = $p.StandardOutput.ReadToEndAsync()
    $errTask = $p.StandardError.ReadToEndAsync()

    $peak = [int64]0
    $timedOut = $false
    try {
        $p.Refresh()
        if ($p.PeakWorkingSet64 -gt $peak) { $peak = $p.PeakWorkingSet64 }
    } catch { }

    while (-not $p.HasExited) {
        if ($TimeoutMs -gt 0 -and $sw.Elapsed.TotalMilliseconds -gt $TimeoutMs) {
            $timedOut = $true
            try { & taskkill.exe /PID $p.Id /T /F 2>$null | Out-Null } catch { }
            break
        }
        try {
            $p.Refresh()
            $v = $p.PeakWorkingSet64
            if ($v -gt $peak) { $peak = $v }
        } catch { }
        Start-Sleep -Milliseconds $PollMs
    }

    if ($timedOut) {
        $null = $p.WaitForExit(10000)
    } else {
        $p.WaitForExit()
    }
    $sw.Stop()

    $stdout = ''
    $stderr = ''
    try { $stdout = $outTask.Result } catch { }
    try { $stderr = $errTask.Result } catch { }

    # Fallback: if the process was too short for the poll loop, PeakWorkingSet64 is often
    # already cached by the first Refresh above. Otherwise keep 0 and report "n/a".
    if ($peak -le 0) {
        try { $p.Refresh(); $peak = $p.PeakWorkingSet64 } catch { }
    }

    $exit = -1
    if (-not $timedOut) {
        try { $exit = $p.ExitCode } catch { }
    }

    [pscustomobject]@{
        ElapsedMs = $sw.Elapsed.TotalMilliseconds
        PeakBytes = $peak
        Exit      = $exit
        TimedOut  = $timedOut
        Stdout    = $stdout
        Stderr    = $stderr
    }
}

function Get-Stats([double[]]$values) {
    $clean = @($values | Where-Object { $_ -ne $null })
    if ($clean.Count -eq 0) {
        return [pscustomobject]@{ N = 0; Min = $null; Median = $null; Max = $null }
    }
    $sorted = @($clean | Sort-Object)
    $n = $sorted.Count
    if (($n % 2) -eq 1) {
        $median = $sorted[[int](($n - 1) / 2)]
    } else {
        $median = ($sorted[$n / 2 - 1] + $sorted[$n / 2]) / 2.0
    }
    [pscustomobject]@{
        N      = $n
        Min    = $sorted[0]
        Median = $median
        Max    = $sorted[$n - 1]
    }
}

function Round3($value) {
    if ($null -eq $value) { return $null }
    return [math]::Round([double]$value, 3)
}

function Parse-Stage {
    param([string]$Command, [string]$Stdout)
    $internal = $null
    $link = $null
    $note = ''
    switch ($Command) {
        'ast' {
            if ($Stdout -match 'parse_e=([0-9.]+)ms') { $internal = [double]$Matches[1] }
        }
        'emit-e' {
            if ($Stdout -match 'emit-e: timing .*total=([0-9.]+)ms') { $internal = [double]$Matches[1] }
        }
        'check' {
            if ($Stdout -match 'check: total=([0-9.]+)ms') { $internal = [double]$Matches[1] }
        }
        'e2t' {
            if ($Stdout -match 'e2t: .*elapsed=([0-9.]+)ms') { $internal = [double]$Matches[1] }
        }
        'exe' {
            if ($Stdout -match 'link_exit=.*elapsed=([0-9.]+)ms') { $link = [double]$Matches[1] }
            if ($Stdout -match 'exe: total=([0-9.]+)ms') {
                $total = [double]$Matches[1]
                if ($null -ne $link) { $internal = $total - $link }
            }
            if ($Stdout -match 'linker=(vc6|vc2010)') { $note = 'linker=' + $Matches[1] }
        }
        'link-probe' {
            if ($Stdout -match 'link-probe: link_exit=.*elapsed=([0-9.]+)ms') { $link = [double]$Matches[1] }
        }
    }
    [pscustomobject]@{ InternalMs = $internal; LinkMs = $link; Note = $note }
}

$raw = [System.Collections.Generic.List[object]]::new()
function Add-Raw {
    param(
        [string]$Command,
        [string]$Sample,
        [int]$Run,
        $ElapsedMs,
        $InternalMs,
        $LinkMs,
        $PeakBytes,
        $Exit,
        $InputBytes,
        [string]$Note
    )
    $raw.Add([pscustomobject]@{
        Command     = $Command
        Sample      = $Sample
        Run         = $Run
        WallMs      = Round3 $ElapsedMs
        InternalMs  = Round3 $InternalMs
        LinkMs      = Round3 $LinkMs
        PeakMB      = if ($null -ne $PeakBytes -and $PeakBytes -gt 0) { [math]::Round($PeakBytes / 1MB, 3) } else { $null }
        Exit        = $Exit
        InputBytes  = $InputBytes
        Note        = $Note
    })
}

function Run-One {
    param(
        [string]$Command,
        [string]$Sample,
        [int]$Run,
        [string[]]$ArgList,
        [int64]$InputBytes,
        [string]$ExtraNote = ''
    )
    $r = Invoke-Process -FileName $exe -ArgList $ArgList -PollMs 2
    $parsed = Parse-Stage -Command $Command -Stdout $r.Stdout
    $noteParts = @()
    if ($parsed.Note) { $noteParts += $parsed.Note }
    if ($ExtraNote) { $noteParts += $ExtraNote }
    if ($r.Exit -ne 0) { $noteParts += ("exit=" + $r.Exit) }
    if ($r.TimedOut) { $noteParts += 'timeout' }
    Add-Raw -Command $Command -Sample $Sample -Run $Run -ElapsedMs $r.ElapsedMs `
        -InternalMs $parsed.InternalMs -LinkMs $parsed.LinkMs -PeakBytes $r.PeakBytes `
        -Exit $r.Exit -InputBytes $InputBytes -Note ($noteParts -join '; ')
    return $r
}

# ---------------------------------------------------------------- environment
Write-Host '== environment =='
$os = Get-CimInstance Win32_OperatingSystem
$cs = Get-CimInstance Win32_ComputerSystem
$cpu = Get-CimInstance Win32_Processor | Select-Object -First 1
$envInfo = [ordered]@{
    os               = ($os.Caption + ' ' + $os.Version)
    cpu              = $cpu.Name.Trim()
    logical_cores    = [Environment]::ProcessorCount
    memory_gb        = [math]::Round($cs.TotalPhysicalMemory / 1GB, 1)
    powershell       = $PSVersionTable.PSVersion.ToString()
    project_root     = $root
    generated_local  = (Get-Date).ToString('yyyy-MM-dd HH:mm:ss')
}
foreach ($key in $envInfo.Keys) { Write-Host ("{0,-16} {1}" -f $key, $envInfo[$key]) }

# ---------------------------------------------------------------- build: incremental
Write-Host ''
Write-Host '== build: incremental (no source changes) =='
$incArgs = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $buildScript)
$inc = Invoke-Process -FileName $psExe -ArgList $incArgs -PollMs 20
$incOk = ($inc.Exit -eq 0)
Write-Host ("incremental build: exit={0} wall={1:N3}s" -f $inc.Exit, ($inc.ElapsedMs / 1000.0))
if (-not $incOk) {
    Write-Host $inc.Stdout
    Write-Host $inc.Stderr
    throw "incremental build failed with exit $($inc.Exit)"
}

$beforeHash = (Get-FileHash -Algorithm SHA256 $exe).Hash.ToLower()
$beforeSize = (Get-Item $exe).Length
Write-Host ("ecxx.exe: sha256={0} size={1}" -f $beforeHash, $beforeSize)

# ---------------------------------------------------------------- self-test BENCH
$selfTest = [ordered]@{
    ran = $false; exit = $null; fail_lines = $null
    startup_ms = $null; parse_1m_ms = $null
    parse_3_86m_ms = $null; parse_3_86m_input_mb = $null; parse_3_86m_arena_mb = $null
    parse_emit_3_86m_ms = $null; write_3_86m_ms = $null; build_3_86m_ms = $null
}
if (-not $SkipSelfTest) {
    Write-Host ''
    Write-Host '== self-test (one run, parse BENCH lines) =='
    $st = Invoke-Process -FileName $exe -ArgList @('--self-test') -PollMs 20
    $selfTest.ran = $true
    $selfTest.exit = $st.Exit
    $selfTest.fail_lines = ([regex]::Matches($st.Stdout, ':FAIL')).Count
    if ($st.Stdout -match 'startup=([0-9.]+)') { $selfTest.startup_ms = [double]$Matches[1] }
    if ($st.Stdout -match 'W2:BENCH parse_1m=([0-9.]+)ms') { $selfTest.parse_1m_ms = [double]$Matches[1] }
    if ($st.Stdout -match 'W9:BENCH parse_3_86m=([0-9.]+)ms input=([0-9.]+)MB arena=([0-9.]+)MB') {
        $selfTest.parse_3_86m_ms = [double]$Matches[1]
        $selfTest.parse_3_86m_input_mb = [double]$Matches[2]
        $selfTest.parse_3_86m_arena_mb = [double]$Matches[3]
    }
    if ($st.Stdout -match 'W12:BENCH parse\+emit_3_86m=([0-9.]+)ms') { $selfTest.parse_emit_3_86m_ms = [double]$Matches[1] }
    if ($st.Stdout -match 'W27C2:BENCH write_3_86m=([0-9.]+)ms') { $selfTest.write_3_86m_ms = [double]$Matches[1] }
    if ($st.Stdout -match 'W27D1:BENCH .*build_3_86m=([0-9.]+)ms') { $selfTest.build_3_86m_ms = [double]$Matches[1] }
    Write-Host ("self-test: exit={0} fail_lines={1} startup={2}ms parse_1m={3}ms parse_3_86m={4}ms arena={5}MB" -f `
        $selfTest.exit, $selfTest.fail_lines, $selfTest.startup_ms, `
        $selfTest.parse_1m_ms, $selfTest.parse_3_86m_ms, $selfTest.parse_3_86m_arena_mb)
}

# ---------------------------------------------------------------- startup wall time
Write-Host ''
Write-Host '== startup (--version) =='
for ($run = 1; $run -le $Samples; $run++) {
    $null = Run-One -Command 'startup' -Sample '-' -Run $run -ArgList @('--version') -InputBytes 0
}

# ---------------------------------------------------------------- per-sample commands
$commands = @('segments', 'info', 'ast', 'check', 'emit-e', 'rebuild-e', 'e2t')
foreach ($sample in $sampleList) {
    Write-Host ''
    Write-Host ("== sample {0} (main {1:N3} MB + modules {2:N3} MB = {3:N3} MB effective) ==" -f `
        $sample.Name, ($sample.MainBytes / 1MB), ($sample.ModuleBytes / 1MB), ($sample.Bytes / 1MB))
    $sampleDir = Join-Path $artifactRoot $sample.Name
    New-Item -ItemType Directory -Force -Path $sampleDir | Out-Null
    $emitOut = Join-Path $sampleDir ($sample.Name + '_emit.e')
    $rebuildOut = Join-Path $sampleDir ($sample.Name + '_rebuild.e')
    $e2tOut = Join-Path $sampleDir ($sample.Name + '_e2t')

    for ($run = 1; $run -le $Samples; $run++) {
        Run-One 'segments' $sample.Name $run @('segments', $sample.Path) $sample.Bytes | Out-Null
        Run-One 'info' $sample.Name $run @('info', $sample.Path) $sample.Bytes | Out-Null
        Run-One 'ast' $sample.Name $run @('ast', $sample.Path, '--stats') $sample.Bytes | Out-Null
        $check = Run-One 'check' $sample.Name $run @('check', $sample.Path) $sample.Bytes
        Run-One 'emit-e' $sample.Name $run @('emit-e', $sample.Path, $emitOut) $sample.Bytes | Out-Null
        Run-One 'rebuild-e' $sample.Name $run @('rebuild-e', $sample.Path, $rebuildOut) $sample.Bytes | Out-Null

        if (Test-Path $e2tOut) { Remove-Item -Recurse -Force $e2tOut }
        Run-One 'e2t' $sample.Name $run @('e2t', $sample.Path, $e2tOut) $sample.Bytes | Out-Null
    }
}

# ---------------------------------------------------------------- t2e: H1 10 probes, batch
$probeRoot = Join-Path $root 'tools\harvest\probes'
$probes = @(Get-ChildItem -Path $probeRoot -Directory | Sort-Object Name)
if ($probes.Count -eq 0) { throw "no H1 probes under $probeRoot" }
Write-Host ''
Write-Host ("== t2e: H1 probes ({0} projects, batch) ==" -f $probes.Count)
$t2eRoot = Join-Path $artifactRoot 't2e'
New-Item -ItemType Directory -Force -Path $t2eRoot | Out-Null

for ($run = 1; $run -le $Samples; $run++) {
    $runDir = Join-Path $t2eRoot ("run" + $run)
    if (Test-Path $runDir) { Remove-Item -Recurse -Force $runDir }
    New-Item -ItemType Directory -Force -Path $runDir | Out-Null

    $batchWall = 0.0
    $batchPeak = [int64]0
    $single = [System.Collections.Generic.List[double]]::new()
    $maxProbe = ''
    $maxProbeMs = -1.0
    foreach ($probe in $probes) {
        $outE = Join-Path $runDir ($probe.Name + '.e')
        $r = Invoke-Process -FileName $exe -ArgList @('t2e', $probe.FullName, $outE) -PollMs 2
        $ms = $r.ElapsedMs
        $batchWall += $ms
        $single.Add($ms)
        if ($r.PeakBytes -gt $batchPeak) { $batchPeak = $r.PeakBytes }
        if ($ms -gt $maxProbeMs) { $maxProbeMs = $ms; $maxProbe = $probe.Name }
        Add-Raw -Command 't2e-probe' -Sample $probe.Name -Run $run -ElapsedMs $ms `
            -InternalMs $null -LinkMs $null -PeakBytes $r.PeakBytes -Exit $r.Exit `
            -InputBytes 0 -Note ''
    }
    Add-Raw -Command 't2e' -Sample 'H1x10' -Run $run -ElapsedMs $batchWall `
        -InternalMs $null -LinkMs $null -PeakBytes $batchPeak -Exit 0 `
        -InputBytes 0 -Note ("probes={0}; max_single={1}={2:N3}ms" -f $probes.Count, $maxProbe, $maxProbeMs)
}

# ---------------------------------------------------------------- exe + link-probe
if (-not $SkipExe) {
    Write-Host ''
    Write-Host '== exe (internal = total - link) =='
    foreach ($sample in $sampleList) {
        $sampleDir = Join-Path $artifactRoot $sample.Name
        $exeOut = Join-Path $sampleDir ($sample.Name + '.exe')
        for ($run = 1; $run -le $Samples; $run++) {
            Run-One 'exe' $sample.Name $run @('exe', $sample.Path, $exeOut) $sample.Bytes | Out-Null
        }
    }

    Write-Host ''
    Write-Host '== link-probe (template OBJ + link) =='
    $probeOut = Join-Path $artifactRoot 'link-probe.exe'
    for ($run = 1; $run -le $Samples; $run++) {
        Run-One 'link-probe' 'template' $run @('link-probe', $probeOut) 0 | Out-Null
    }
}

# ---------------------------------------------------------------- full clean build
$fullBuild = [ordered]@{ ran = $false; exit = $null; seconds = $null; timed_out = $false; over_5min = $false }
if (-not $SkipFullBuild) {
    Write-Host ''
    Write-Host '== build: full clean (scripts/build.ps1 -Clean) =='
    $fullArgs = $incArgs + @('-Clean')
    $full = Invoke-Process -FileName $psExe -ArgList $fullArgs -PollMs 50 -TimeoutMs 600000
    $fullBuild.ran = $true
    $fullBuild.exit = $full.Exit
    $fullBuild.seconds = [math]::Round($full.ElapsedMs / 1000.0, 3)
    $fullBuild.timed_out = $full.TimedOut
    $fullBuild.over_5min = ($full.ElapsedMs -gt 300000)
    Write-Host ("full build: exit={0} wall={1:N3}s timed_out={2} over_5min={3}" -f `
        $full.Exit, ($full.ElapsedMs / 1000.0), $full.TimedOut, $fullBuild.over_5min)
    if ($full.Exit -ne 0) {
        Write-Host $full.Stdout
        Write-Host $full.Stderr
    }
} else {
    Write-Host ''
    Write-Host '== build: full clean skipped (-SkipFullBuild) =='
    $fullBuild.ran = $false
}

$afterHash = $null
$afterSize = $null
if (Test-Path $exe) {
    $afterHash = (Get-FileHash -Algorithm SHA256 $exe).Hash.ToLower()
    $afterSize = (Get-Item $exe).Length
}

# ---------------------------------------------------------------- summary
$summary = [System.Collections.Generic.List[object]]::new()
$groups = $raw | Group-Object { $_.Command + '|' + $_.Sample }
foreach ($group in $groups) {
    $rows = @($group.Group)
    $walls = @($rows | ForEach-Object { [double]$_.WallMs })
    $internalValues = @($rows | ForEach-Object { $_.InternalMs } | Where-Object { $null -ne $_ })
    $linkValues = @($rows | ForEach-Object { $_.LinkMs } | Where-Object { $null -ne $_ })
    $peaks = @($rows | ForEach-Object { $_.PeakMB } | Where-Object { $null -ne $_ })
    $wallStats = Get-Stats $walls
    $internalStats = Get-Stats $internalValues
    $linkStats = Get-Stats $linkValues
    $peakMax = if ($peaks.Count -gt 0) { ($peaks | Measure-Object -Maximum).Maximum } else { $null }
    $exitCodes = @($rows | ForEach-Object { $_.Exit } | Sort-Object -Unique)
    $notes = @($rows | ForEach-Object { $_.Note } | Where-Object { $_ } | Sort-Object -Unique)
    $summary.Add([pscustomobject]@{
        Command       = $rows[0].Command
        Sample        = $rows[0].Sample
        N             = $wallStats.N
        WallMinMs     = Round3 $wallStats.Min
        WallMedianMs  = Round3 $wallStats.Median
        WallMaxMs     = Round3 $wallStats.Max
        InternalMedMs = Round3 $internalStats.Median
        LinkMedMs     = Round3 $linkStats.Median
        PeakMB        = Round3 $peakMax
        ExitCodes     = ($exitCodes -join ',')
        InputBytes    = $rows[0].InputBytes
        Note          = ($notes -join '; ')
    })
}
$summary = @($summary | Sort-Object Command, Sample)

function Get-SummaryRow([string]$command, [string]$sample) {
    return $summary | Where-Object { $_.Command -eq $command -and $_.Sample -eq $sample } | Select-Object -First 1
}

# ---------------------------------------------------------------- budget check
$budget = [System.Collections.Generic.List[object]]::new()
function Add-Budget([string]$name, [string]$metric, $value, $limit, [string]$unit, [string]$status, [string]$evidence) {
    $budget.Add([pscustomobject]@{
        Name = $name; Metric = $metric; Value = if ($null -eq $value) { $null } else { Round3 $value }
        Limit = $limit; Unit = $unit; Status = $status; Evidence = $evidence
    })
}

if ($selfTest.ran -and $null -ne $selfTest.startup_ms) {
    $status = if ($selfTest.startup_ms -lt 30) { 'PASS' } else { 'FAIL' }
    Add-Budget 'startup (internal)' 'main-startup' $selfTest.startup_ms 30 'ms' $status 'self-test W1:BENCH startup='
} else {
    Add-Budget 'startup (internal)' 'main-startup' $null 30 'ms' 'NA' 'self-test not run'
}
$startupSummary = Get-SummaryRow 'startup' '-'
Add-Budget 'startup (external wall, reference)' 'process-wall' `
    $(if ($startupSummary) { $startupSummary.WallMedianMs } else { $null }) 30 'ms' 'INFO' `
    'includes Windows process creation/loader; not used for PASS/FAIL'

if ($selfTest.ran -and $null -ne $selfTest.parse_1m_ms) {
    $status = if ($selfTest.parse_1m_ms -lt 100) { 'PASS' } else { 'FAIL' }
    Add-Budget '1MB .e -> AST (self-test)' 'parse_1m' $selfTest.parse_1m_ms 100 'ms' $status 'W2:BENCH parse_1m='
} else {
    Add-Budget '1MB .e -> AST (self-test)' 'parse_1m' $null 100 'ms' 'NA' 'self-test not run'
}
$s1 = Get-SummaryRow 'ast' 'test3'
if ($s1 -and $null -ne $s1.InternalMedMs) {
    $status = if ($s1.InternalMedMs -lt 100) { 'PASS' } else { 'FAIL' }
    Add-Budget '1.15MB .e -> AST (CLI ast)' 'parse_e' $s1.InternalMedMs 100 'ms' $status 'sample test3 (test2/test3.e), ast --stats parse_e'
}

if ($selfTest.ran -and $null -ne $selfTest.parse_3_86m_ms) {
    $status = if ($selfTest.parse_3_86m_ms -lt 500) { 'PASS' } else { 'FAIL' }
    Add-Budget '4MB .e -> AST (self-test)' 'parse_3_86m' $selfTest.parse_3_86m_ms 500 'ms' $status 'W9:BENCH parse_3_86m='
}
foreach ($name in @('client', 'jiedan')) {
    $row = Get-SummaryRow 'ast' $name
    if ($row -and $null -ne $row.InternalMedMs) {
        $status = if ($row.InternalMedMs -lt 500) { 'PASS' } else { 'FAIL' }
        Add-Budget ("4MB .e -> AST (CLI {0})" -f $name) 'parse_e' $row.InternalMedMs 500 'ms' $status `
            ("sample {0}, ast --stats parse_e" -f $name)
    }
}

foreach ($name in @('client', 'jiedan')) {
    $row = Get-SummaryRow 'exe' $name
    if ($row -and $null -ne $row.InternalMedMs) {
        $status = if ($row.InternalMedMs -lt 1000) { 'PASS' } else { 'FAIL' }
        Add-Budget ("4MB internal flow (exe {0})" -f $name) 'total-link' $row.InternalMedMs 1000 'ms' $status `
            ("exe total - link elapsed; link_med={0}ms" -f $row.LinkMedMs)
    } else {
        Add-Budget ("4MB internal flow (exe {0})" -f $name) 'total-link' $null 1000 'ms' 'NA' 'exe not run'
    }
}

if ($selfTest.ran -and $null -ne $selfTest.parse_3_86m_arena_mb -and $selfTest.parse_3_86m_input_mb -gt 0) {
    $ratio = $selfTest.parse_3_86m_arena_mb / $selfTest.parse_3_86m_input_mb
    $status = if ($ratio -lt 20) { 'PASS' } else { 'FAIL' }
    Add-Budget 'peak AST memory (self-test)' 'arena/input' $ratio 20 'x' $status `
        ("arena={0}MB input={1}MB" -f $selfTest.parse_3_86m_arena_mb, $selfTest.parse_3_86m_input_mb)
}
foreach ($name in @('test3', 'client', 'jiedan')) {
    $row = Get-SummaryRow 'exe' $name
    $meta = $sampleList | Where-Object { $_.Name -eq $name } | Select-Object -First 1
    if ($row -and $null -ne $row.PeakMB -and $row.InputBytes -gt 0) {
        $ratio = ($row.PeakMB * 1MB) / $row.InputBytes
        $status = if ($ratio -lt 20) { 'PASS' } else { 'FAIL' }
        $inputEvidence = if ($meta) {
            "peak={0}MB effective_input={1:N3}MB (main {2:N3}+modules {3:N3})" -f `
                $row.PeakMB, ($row.InputBytes / 1MB), ($meta.MainBytes / 1MB), ($meta.ModuleBytes / 1MB)
        } else {
            "peak={0}MB effective_input={1:N3}MB" -f $row.PeakMB, ($row.InputBytes / 1MB)
        }
        Add-Budget ("peak process memory (exe {0})" -f $name) 'peakWS/effective-input' $ratio 20 'x' $status $inputEvidence
    }
}

# ---------------------------------------------------------------- print summary
Write-Host ''
Write-Host '== ecxx perf baseline summary =='
Write-Host ("ecxx sha256(before)={0}" -f $beforeHash)
if ($afterHash) { Write-Host ("ecxx sha256(after) ={0}" -f $afterHash) }
Write-Host ("build: incremental={0:N3}s full={1} " -f ($inc.ElapsedMs / 1000.0), `
    $(if ($fullBuild.ran) { ("{0:N3}s" -f $fullBuild.seconds) } else { 'skipped' }))
Write-Host ''
$fmt = '{0,-10} {1,-8} {2,3} {3,9} {4,9} {5,9} {6,9} {7,9} {8,9} {9,7}'
Write-Host ($fmt -f 'command', 'sample', 'n', 'wall_min', 'wall_med', 'wall_max', 'int_med', 'link_med', 'peak_MB', 'exit')
foreach ($row in $summary) {
    if ($row.Command -eq 't2e-probe') { continue }
    $fmtRow = '{0,-10} {1,-8} {2,3} {3,9} {4,9} {5,9} {6,9} {7,9} {8,9} {9,7}'
    Write-Host ($fmtRow -f `
        $row.Command, $row.Sample, $row.N, `
        $(if ($null -ne $row.WallMinMs) { '{0:N3}' -f $row.WallMinMs } else { '-' }), `
        $(if ($null -ne $row.WallMedianMs) { '{0:N3}' -f $row.WallMedianMs } else { '-' }), `
        $(if ($null -ne $row.WallMaxMs) { '{0:N3}' -f $row.WallMaxMs } else { '-' }), `
        $(if ($null -ne $row.InternalMedMs) { '{0:N3}' -f $row.InternalMedMs } else { '-' }), `
        $(if ($null -ne $row.LinkMedMs) { '{0:N3}' -f $row.LinkMedMs } else { '-' }), `
        $(if ($null -ne $row.PeakMB) { '{0:N1}' -f $row.PeakMB } else { '-' }), `
        $row.ExitCodes)
}

Write-Host ''
Write-Host '== budget check =='
foreach ($entry in $budget) {
    $valueText = if ($null -ne $entry.Value) {
        if ($entry.Unit -eq 'x') { '{0:N2}x' -f $entry.Value } else { '{0:N3}{1}' -f $entry.Value, $entry.Unit }
    } else { 'n/a' }
    $limitText = if ($entry.Unit -eq 'x') { '{0}x' -f $entry.Limit } else { '{0}{1}' -f $entry.Limit, $entry.Unit }
    Write-Host ("{0,-38} {1,12} <= {2,-10} {3,-5} {4}" -f `
        $entry.Name, $valueText, $limitText, $entry.Status, $entry.Evidence)
}

# ---------------------------------------------------------------- write JSON / CSV
$jsonPath = Join-Path $OutDir 'bench-summary.json'
$csvPath = Join-Path $OutDir 'bench-raw.csv'
$payload = [ordered]@{
    generated   = (Get-Date).ToString('yyyy-MM-dd HH:mm:ss')
    environment = $envInfo
    ecxx        = [ordered]@{
        path        = $exe
        sha256      = $beforeHash
        sha256_after = $afterHash
        size_bytes  = $beforeSize
        size_bytes_after = $afterSize
        build_mode  = 'Release x86 (-O2 -m32, static)'
    }
    build       = [ordered]@{
        incremental_seconds = [math]::Round($inc.ElapsedMs / 1000.0, 3)
        full_seconds        = $fullBuild.seconds
        full_ran            = $fullBuild.ran
        full_exit           = $fullBuild.exit
        full_timed_out      = $fullBuild.timed_out
        full_over_5min      = $fullBuild.over_5min
    }
    samples     = @($sampleList)
    self_test   = $selfTest
    budget      = @($budget)
    summary     = @($summary)
    raw         = @($raw)
}
$payload | ConvertTo-Json -Depth 8 | Set-Content -Path $jsonPath -Encoding UTF8
$raw | Export-Csv -Path $csvPath -NoTypeInformation -Encoding UTF8

Write-Host ''
Write-Host ("JSON: {0}" -f $jsonPath)
Write-Host ("CSV : {0}" -f $csvPath)

if ($selfTest.ran -and $selfTest.exit -ne 0) {
    Write-Warning ("self-test exit={0} fail_lines={1}" -f $selfTest.exit, $selfTest.fail_lines)
}
if ($fullBuild.ran -and $fullBuild.exit -ne 0) {
    Write-Warning ("full build exit={0}" -f $fullBuild.exit)
}
