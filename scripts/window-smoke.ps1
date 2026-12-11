# GUI smoke probe for generated window executables (S6a-W2).
#
# Launches a window exe, waits for its top-level WTWindow, records the title,
# sends WM_CLOSE, and reports the process exit code. The process tree is
# always killed in `finally`, so a modal error dialog cannot block the test.
#
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\window-smoke.ps1 `
#       -Exe tmp\probe.exe [-TimeoutSec 8] [-Class WTWindow] [-ExpectTitle "x"] `
#       [-ChildClass Button -ChildTitle "y"]
#
# S6a-W5 click probe: add `-ClickChild -DialogClass "#32770" -ExpectDialogText "hello"`.
# The child is clicked with a posted BM_CLICK (0xF5) so a modal message box
# inside the handler cannot block the probe; the dialog's Static child titles
# are read via `winctl window-find --class Static --children --json`, compared
# with -ExpectDialogText, then the dialog and main window are closed.
#
# Output: one JSON object (found/title/rc/hwnd plus child_found/child_title
# when -ChildClass is given, and dialog_found/dialog_hwnd/dialog_text when
# -ClickChild is used). Exit code:
#   0   window found and closed (and title matched when -ExpectTitle given)
#   124 window/child/dialog not found, close wait timed out, or title/text mismatch
#   126 start failure
#   127 missing exe
#
# NOTE: ASCII-only (PowerShell 5.1 treats BOM-less files as ANSI/GBK).
# winctl window-find emits UTF-8 JSON; we capture it with a Latin-1 decoder so
# byte sequences survive the .NET string round-trip, and compare titles against
# a Latin-1 view of the UTF-8 bytes of -ExpectTitle/-ChildTitle.

param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [int]$TimeoutSec = 8,
    [string]$Class = "WTWindow",
    [string]$ExpectTitle = "",
    [string]$ChildClass = "",
    [string]$ChildTitle = "",
    # S6a-W5: post BM_CLICK (0xF5) to the ChildClass child, wait for a modal
    # dialog of -DialogClass (e.g. #32770), and require its Static child text
    # to equal -ExpectDialogText before closing the dialog and the main window.
    [switch]$ClickChild,
    [string]$DialogClass = "",
    [string]$ExpectDialogText = "",
    [int]$DialogTimeoutSec = 5,
    # Let the modal LoadWin/event dispatch settle before WM_CLOSE. Closing in
    # the same tick as the first Find can race the modal loop and produce a
    # different exit code; 300ms is enough on the current samples.
    [int]$SettleMs = 300,
    [switch]$NoClose
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$winctl = Join-Path $root "build\winctl.exe"
if (-not [System.IO.Path]::IsPathRooted($Exe)) {
    $Exe = Join-Path (Get-Location).Path $Exe
}
if (-not (Test-Path -LiteralPath $Exe)) {
    Write-Host ("window-smoke: missing exe: " + $Exe)
    exit 127
}
if (-not (Test-Path -LiteralPath $winctl)) {
    Write-Host ("window-smoke: missing winctl tool: " + $winctl)
    exit 127
}

$latin1 = [System.Text.Encoding]::GetEncoding(28591)

function ConvertTo-TitleBytes([string]$value) {
    return $latin1.GetString([System.Text.Encoding]::UTF8.GetBytes($value))
}

function Invoke-WinctlRaw([string[]]$CliArgs) {
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $winctl
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.StandardOutputEncoding = $latin1
    $psi.StandardErrorEncoding = $latin1
    $quoted = @()
    foreach ($a in $CliArgs) {
        if ($a -match '[ \t"]') {
            $quoted += ('"' + $a.Replace('"', '\"') + '"')
        } else {
            $quoted += $a
        }
    }
    $psi.Arguments = ($quoted -join ' ')
    $p = New-Object System.Diagnostics.Process
    $p.StartInfo = $psi
    [void]$p.Start()
    $out = $p.StandardOutput.ReadToEnd()
    [void]$p.StandardError.ReadToEnd()
    $p.WaitForExit()
    return $out
}

function Find-Window([int]$pidValue, [string]$className, [switch]$Children) {
    $cli = @('window-find', '--pid', [string]$pidValue, '--class', $className, '--json')
    if ($Children) { $cli += '--children' }
    $text = Invoke-WinctlRaw $cli
    if ($text -match '"hwnd"\s*:\s*(\d+)') {
        $hwnd = [int64]$Matches[1]
        $title = ""
        if ($text -match '"title"\s*:\s*"([^"]*)"') { $title = $Matches[1] }
        return [pscustomobject]@{ Found = $true; Hwnd = $hwnd; Title = $title }
    }
    return [pscustomobject]@{ Found = $false; Hwnd = 0; Title = "" }
}

function Kill-Tree([int]$pidValue) {
    try {
        $taskkill = Join-Path $env:SystemRoot "System32\taskkill.exe"
        if (Test-Path -LiteralPath $taskkill) {
            & $taskkill /PID $pidValue /T /F 2>$null | Out-Null
        } else {
            Stop-Process -Id $pidValue -Force -ErrorAction SilentlyContinue
        }
    } catch {
        try { Stop-Process -Id $pidValue -Force -ErrorAction SilentlyContinue } catch {}
    }
}

$process = $null
$result = [ordered]@{ found = $false; title = ""; rc = 124; hwnd = 0; child_found = $false; child_title = ""; dialog_found = $false; dialog_hwnd = 0; dialog_text = "" }
$exitCode = 124
$childTitleMismatch = $false
$dialogMismatch = $false
try {
    $process = Start-Process -FilePath $Exe -PassThru
    $deadline = [DateTime]::UtcNow.AddSeconds([Math]::Max(1, $TimeoutSec))
    $window = $null
    while ([DateTime]::UtcNow -lt $deadline) {
        $window = Find-Window $process.Id $Class
        if ($window.Found) { break }
        if ($process.HasExited) { break }
        Start-Sleep -Milliseconds 100
    }
    if ($null -ne $window -and $window.Found) {
        $result.found = $true
        $result.title = $window.Title
        $result.hwnd = $window.Hwnd
        $child = $null
        if ($ChildClass.Length -gt 0) {
            $child = Find-Window $process.Id $ChildClass -Children
            if ($child.Found) {
                $result.child_found = $true
                $result.child_title = $child.Title
            } else {
                $exitCode = 124
            }
            if ($ChildTitle.Length -gt 0 -and $result.child_title -ne (ConvertTo-TitleBytes $ChildTitle)) {
                $childTitleMismatch = $true
                $exitCode = 124
            }
        }
        if ($ClickChild) {
            if ($null -eq $child -or -not $child.Found) {
                $dialogMismatch = $true
                $exitCode = 124
            } else {
                # Post BM_CLICK so a modal message box inside the handler
                # cannot block this probe (SendMessage would not return).
                & $winctl window-send $child.Hwnd --message 0xF5 --post 2>$null | Out-Null
                if ($DialogClass.Length -gt 0) {
                    $dialog = $null
                    $dialogDeadline = [DateTime]::UtcNow.AddSeconds([Math]::Max(1, $DialogTimeoutSec))
                    while ([DateTime]::UtcNow -lt $dialogDeadline) {
                        $dialog = Find-Window $process.Id $DialogClass
                        if ($dialog.Found) { break }
                        if ($process.HasExited) { break }
                        Start-Sleep -Milliseconds 100
                    }
                    if ($null -ne $dialog -and $dialog.Found) {
                        $result.dialog_found = $true
                        $result.dialog_hwnd = $dialog.Hwnd
                        # window-info does not expand descendants; window-find
                        # --children returns each Static node with its parent.
                        $infoText = Invoke-WinctlRaw @('window-find', '--pid', [string]$process.Id, '--class', 'Static', '--children', '--json')
                        $texts = @()
                        foreach ($m in [regex]::Matches($infoText, '"title"\s*:\s*"([^"]*)"\s*,\s*"class"\s*:\s*"Static"[\s\S]*?"parent"\s*:\s*(\d+)')) {
                            if ([int64]$m.Groups[2].Value -eq [int64]$dialog.Hwnd) {
                                $texts += $m.Groups[1].Value
                            }
                        }
                        $result.dialog_text = ($texts -join '|')
                        if ($ExpectDialogText.Length -gt 0 -and $result.dialog_text -ne (ConvertTo-TitleBytes $ExpectDialogText)) {
                            $dialogMismatch = $true
                            $exitCode = 124
                        }
                        if ($SettleMs -gt 0) { Start-Sleep -Milliseconds $SettleMs }
                        & $winctl window-send $dialog.Hwnd --message WM_CLOSE 2>$null | Out-Null
                        Start-Sleep -Milliseconds $SettleMs
                    } else {
                        $dialogMismatch = $true
                        $exitCode = 124
                    }
                }
            }
        }
        if (-not $NoClose) {
            if ($SettleMs -gt 0) { Start-Sleep -Milliseconds $SettleMs }
            & $winctl window-send $window.Hwnd --message WM_CLOSE 2>$null | Out-Null
        }
        if ($process.WaitForExit(5000)) {
            $result.rc = $process.ExitCode
            if (-not $dialogMismatch) { $exitCode = 0 }
        } else {
            $result.rc = 124
            $exitCode = 124
        }
        if ($ExpectTitle.Length -gt 0 -and $result.title -ne (ConvertTo-TitleBytes $ExpectTitle)) {
            $exitCode = 124
        }
        if ($ChildClass.Length -gt 0 -and -not $result.child_found) {
            $exitCode = 124
        }
        if ($childTitleMismatch) {
            $exitCode = 124
        }
        if ($dialogMismatch) {
            $exitCode = 124
        }
    } else {
        if ($process.HasExited) { $result.rc = $process.ExitCode }
        $exitCode = 124
    }
} finally {
    if ($null -ne $process -and -not $process.HasExited) {
        Kill-Tree $process.Id
        try { $null = $process.WaitForExit(2000) } catch {}
    }
}
$result | ConvertTo-Json -Compress
exit $exitCode
