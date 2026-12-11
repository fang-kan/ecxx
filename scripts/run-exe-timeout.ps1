# Run a generated/ECL exe with a hard timeout and kill the whole tree.
# Use this for probes/tests instead of calling the exe directly: a missing
# EPK/module or an ECL runtime error can open a modal dialog and block forever.
#
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\run-exe-timeout.ps1 `
#       -Exe tmp\probe.exe -TimeoutSec 8 [-- args...]
#   ... -Exe tmp\probe.exe -Arguments @('a','b')
#
# Exit codes: child exit code; 124 on timeout (process tree killed);
# 125 if the child exit code cannot be determined; 126 on start failure;
# 127 if the exe path is missing.
#
# NOTE: keep this file ASCII-only (no BOM). PowerShell 5.1 reads BOM-less
# files as ANSI/GBK; non-ASCII comments can swallow following lines.
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [int]$TimeoutSec = 8,
    # Keep $null (not @()) as the default: with `-File` and no -Arguments,
    # an empty-array default can bind as a single null element and fail the
    # start path (backlog batch 57). The argument list below filters nulls.
    [string[]]$Arguments = $null,
    [string]$StdOut = "",
    [string]$StdErr = "",
    # Child stdout/stderr encoding: auto = system ANSI (GBK on zh-CN),
    # or explicit utf8/gbk. Files are written as UTF-8.
    [ValidateSet('auto', 'utf8', 'gbk')][string]$OutputEncoding = 'auto'
)

$ErrorActionPreference = "Stop"
# Emit UTF-8 to a redirected/piped stdout (PowerShell 5.1 otherwise uses the
# console code page, which shows GBK mojibake in bash pipelines).
[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding($false)
# Do not assign $OutputEncoding here: it shadows the -OutputEncoding parameter.
$root = Split-Path -Parent $PSScriptRoot
if (-not [System.IO.Path]::IsPathRooted($Exe)) {
    $Exe = Join-Path (Get-Location).Path $Exe
}
if (-not (Test-Path -LiteralPath $Exe)) {
    Write-Host "run-exe-timeout: missing exe: $Exe"
    exit 127
}

# Temp dir lives next to this script, not in the parent Desktop\tmp.
$work = Join-Path $PSScriptRoot "tmp\probe-run"
New-Item -ItemType Directory -Force -Path $work | Out-Null
if (-not $StdOut) { $StdOut = Join-Path $work ("out-" + [guid]::NewGuid().ToString("N") + ".txt") }
if (-not $StdErr) { $StdErr = Join-Path $work ("err-" + [guid]::NewGuid().ToString("N") + ".txt") }

# Build a Windows command line from an argument array (CreateProcess rules).
# Start-Process -PassThru leaves ExitCode $null under PS 5.1, so use .NET
# Process directly and quote arguments ourselves.
function ConvertTo-ArgString([string]$value) {
    if ($null -eq $value) { return '""' }
    if ($value.Length -eq 0) { return '""' }
    if ($value -notmatch '[\s"]') { return $value }
    $sb = New-Object System.Text.StringBuilder
    [void]$sb.Append('"')
    $backslashes = 0
    foreach ($ch in $value.ToCharArray()) {
        if ($ch -eq '\') {
            $backslashes++
            [void]$sb.Append($ch)
        } elseif ($ch -eq '"') {
            [void]$sb.Append('\', ($backslashes * 2 + 1))
            [void]$sb.Append('"')
            $backslashes = 0
        } else {
            if ($backslashes -gt 0) {
                [void]$sb.Append('\', $backslashes)
                $backslashes = 0
            }
            [void]$sb.Append($ch)
        }
    }
    if ($backslashes -gt 0) { [void]$sb.Append('\', ($backslashes * 2)) }
    [void]$sb.Append('"')
    return $sb.ToString()
}

$argList = @($Arguments | Where-Object { $null -ne $_ })
$psi = New-Object System.Diagnostics.ProcessStartInfo
$psi.FileName = $Exe
$psi.UseShellExecute = $false
$psi.CreateNoWindow = $true
# 自动化调试默认隐藏窗口：控制台不弹黑窗；GUI 程序尽量 SW_HIDE 启动。
$psi.WindowStyle = [System.Diagnostics.ProcessWindowStyle]::Hidden
$psi.RedirectStandardOutput = $true
$psi.RedirectStandardError = $true
$encodingName = $OutputEncoding
if ($encodingName -eq 'auto') {
    # .NET Framework 的 Encoding.Default 即系统 ANSI 代码页（中文为 936）。
    $codePage = [System.Text.Encoding]::Default.CodePage
    $encodingName = if ($codePage -eq 65001) { 'utf8' } else { 'gbk' }
}
if ($encodingName -eq 'gbk') {
    $childEncoding = [System.Text.Encoding]::GetEncoding(936)
} else {
    $childEncoding = New-Object System.Text.UTF8Encoding($false)
}
$psi.StandardOutputEncoding = $childEncoding
$psi.StandardErrorEncoding = $childEncoding
if ($argList.Count -gt 0) {
    $psi.Arguments = (($argList | ForEach-Object { ConvertTo-ArgString $_ }) -join ' ')
}
$process = New-Object System.Diagnostics.Process
$process.StartInfo = $psi
try {
    $null = $process.Start()
} catch {
    Write-Host ("run-exe-timeout: start failed: " + $_.Exception.Message)
    exit 126
}
$stdoutTask = $process.StandardOutput.ReadToEndAsync()
$stderrTask = $process.StandardError.ReadToEndAsync()

$milliseconds = [Math]::Max(1, $TimeoutSec) * 1000
if (-not $process.WaitForExit($milliseconds)) {
    # Modal error boxes keep the process alive; kill the whole tree.
    # A kill failure must still report 124; never let an exception mask it.
    try {
        $taskkill = Join-Path $env:SystemRoot "System32\taskkill.exe"
        if (Test-Path -LiteralPath $taskkill) {
            & $taskkill /PID $process.Id /T /F 2>$null | Out-Null
        } else {
            Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue
        }
    } catch {
        try { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue } catch {}
    }
    try { $null = $process.WaitForExit(2000) } catch {}
    try { $null = $stdoutTask.Wait(2000) } catch {}
    try { $null = $stderrTask.Wait(2000) } catch {}
    $outText = if ($stdoutTask.IsCompleted) { $stdoutTask.Result } else { "" }
    $errText = if ($stderrTask.IsCompleted) { $stderrTask.Result } else { "" }
    [System.IO.File]::WriteAllText($StdOut, $outText, (New-Object System.Text.UTF8Encoding($false)))
    [System.IO.File]::WriteAllText($StdErr, $errText, (New-Object System.Text.UTF8Encoding($false)))
    Write-Host ("TIMEOUT after {0}s: {1}" -f $TimeoutSec, $Exe)
    if (Test-Path -LiteralPath $StdOut) { Get-Content -LiteralPath $StdOut -Raw -Encoding UTF8 }
    if (Test-Path -LiteralPath $StdErr) { Get-Content -LiteralPath $StdErr -Raw -Encoding UTF8 }
    exit 124
}

$null = $stdoutTask.Wait(5000)
$null = $stderrTask.Wait(5000)
$outText = if ($stdoutTask.IsCompleted) { $stdoutTask.Result } else { "" }
$errText = if ($stderrTask.IsCompleted) { $stderrTask.Result } else { "" }
[System.IO.File]::WriteAllText($StdOut, $outText, (New-Object System.Text.UTF8Encoding($false)))
[System.IO.File]::WriteAllText($StdErr, $errText, (New-Object System.Text.UTF8Encoding($false)))
$code = $process.ExitCode
if ($null -eq $code) {
    Write-Host "run-exe-timeout: exit code unavailable"
    exit 125
}
Write-Host ("EXIT {0}: {1}" -f $code, $Exe)
if (Test-Path -LiteralPath $StdOut) { Get-Content -LiteralPath $StdOut -Raw -Encoding UTF8 }
if (Test-Path -LiteralPath $StdErr) { Get-Content -LiteralPath $StdErr -Raw -Encoding UTF8 }
exit $code
