# Compile an E-language text project with --debug-build, run the produced exe,
# and capture `调试输出` (spec Trace) messages written through
# OutputDebugStringA / the DBWIN shared-memory protocol. No DebugView needed.
#
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\e2e-debug-run.ps1 `
#       -Project examples\e-language\json -TimeoutSec 60
#
#   -Project <dir|file.e>   required; project directory or a single .e file
#   -OutExe  <path>         default tmp\e2e-debug\<project-name>.exe
#   -TimeoutSec <int>       target run timeout, default 30; rc=124 on timeout
#   -Ecxx    <path>         default <repo>\build\ecxx.exe
#   -Arguments <string[]>   optional arguments passed to the target exe
#   -Keep                   keep intermediate files (they are kept by default)
#
# Exit code: the target exe rc; 124 on timeout; compile rc when compilation
# fails; 126 when the target cannot be started; 2/127 on bad inputs.
#
# The DBWIN listener is an in-process C# P/Invoke helper run on a background
# runspace. It waits for DBWIN_BUFFER_READY / DBWIN_DATA_READY, appends
# `u32 pid + u32 len + bytes` records to an in-memory buffer, and writes the
# raw log once on shutdown (never flushes per message).
#
# NOTE: keep this file ASCII-only (no BOM). PowerShell 5.1 reads BOM-less
# files as ANSI/GBK; non-ASCII comments can swallow following lines.

param(
    [Parameter(Mandatory = $true)][string]$Project,
    [string]$OutExe = "",
    [int]$TimeoutSec = 30,
    [string]$Ecxx = "",
    [switch]$Keep,
    # Keep $null (not @()) as the default: an empty-array default can bind as
    # a single null element with `-File`. Nulls are filtered below.
    [string[]]$Arguments = $null
)

$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $PSScriptRoot
$cwd = (Get-Location).Path

function Resolve-FromCwd([string]$path) {
    if ([System.IO.Path]::IsPathRooted($path)) {
        return [System.IO.Path]::GetFullPath($path)
    }
    return [System.IO.Path]::GetFullPath((Join-Path $cwd $path))
}

function ConvertTo-ArgString([string]$value) {
    if ($null -eq $value -or $value.Length -eq 0) { return '""' }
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

# ---------------------------------------------------------------- inputs ----
$ProjectPath = Resolve-FromCwd $Project
if (-not (Test-Path -LiteralPath $ProjectPath)) {
    [Console]::Error.WriteLine("e2e-debug-run: project not found: $ProjectPath")
    exit 2
}
$projectItem = Get-Item -LiteralPath $ProjectPath
if ($projectItem.PSIsContainer) {
    $projectName = $projectItem.Name
} else {
    $projectName = [System.IO.Path]::GetFileNameWithoutExtension($projectItem.Name)
}
if (-not $projectName) { $projectName = "project" }

if (-not $Ecxx) {
    $EcxxPath = Join-Path $root "build\ecxx.exe"
} else {
    $EcxxPath = Resolve-FromCwd $Ecxx
}
if (-not (Test-Path -LiteralPath $EcxxPath)) {
    [Console]::Error.WriteLine("e2e-debug-run: ecxx not found: $EcxxPath (run scripts\build.ps1)")
    exit 127
}

if ($OutExe) {
    $OutExePath = Resolve-FromCwd $OutExe
} else {
    $OutExePath = [System.IO.Path]::GetFullPath((Join-Path $root ("tmp\e2e-debug\" + $projectName + ".exe")))
}
$outDir = Split-Path -Parent $OutExePath
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

# An exe name that collides with a directory would break Remove-Item below.
if (Test-Path -LiteralPath $OutExePath -PathType Container) {
    [Console]::Error.WriteLine("e2e-debug-run: output exe path is a directory: $OutExePath")
    exit 2
}

$rawLog     = Join-Path $outDir "debug.raw"
$readyFlag  = Join-Path $outDir "listener.ready"
$stopFlag   = Join-Path $outDir "listener.stop"
$stdoutPath = Join-Path $outDir "target.stdout"
$stderrPath = Join-Path $outDir "target.stderr"
$compileOut = Join-Path $outDir "compile.stdout"
$compileErr = Join-Path $outDir "compile.stderr"
$textLog    = Join-Path $outDir "debug.text.txt"

foreach ($stale in @($OutExePath, $rawLog, $readyFlag, $stopFlag, $stdoutPath,
                     $stderrPath, $compileOut, $compileErr, $textLog)) {
    if (Test-Path -LiteralPath $stale) {
        Remove-Item -LiteralPath $stale -Force -ErrorAction SilentlyContinue
    }
}

# --------------------------------------------------------------- compile ----
Write-Host ("[e2e] compile: {0} -> {1}" -f $ProjectPath, $OutExePath)
$compileArgs = @('exe', '--debug-build', $ProjectPath, $OutExePath)
$compileArgString = (($compileArgs | ForEach-Object { ConvertTo-ArgString $_ }) -join ' ')
$compileProc = Start-Process -FilePath $EcxxPath -ArgumentList $compileArgString `
    -WindowStyle Hidden -Wait -PassThru `
    -RedirectStandardOutput $compileOut -RedirectStandardError $compileErr
$compileRc = 0
try { $compileRc = [int]$compileProc.ExitCode } catch {
    [Console]::Error.WriteLine("e2e-debug-run: cannot read ecxx exit code")
    $compileRc = 1
}
if ($compileRc -ne 0 -or -not (Test-Path -LiteralPath $OutExePath)) {
    if (Test-Path -LiteralPath $compileOut) {
        [Console]::Out.Write([System.IO.File]::ReadAllText($compileOut, [System.Text.Encoding]::UTF8))
    }
    if (Test-Path -LiteralPath $compileErr) {
        [Console]::Error.Write([System.IO.File]::ReadAllText($compileErr, [System.Text.Encoding]::UTF8))
    }
    if ($compileRc -eq 0) { $compileRc = 1 }
    Write-Host ("[e2e] compile failed rc={0}" -f $compileRc)
    exit $compileRc
}
Write-Host "[e2e] compile ok"

# ------------------------------------------------------- DBWIN listener -----
# C# 5 compatible (PS 5.1 CodeDom). Reads records as:
#   u32 pid; u32 length; byte[length] (payload, ANSI/GBK bytes)
$dbwinSource = @'
using System;
using System.IO;
using System.Runtime.InteropServices;

public static class EcxxDbwinListener
{
    private const uint PAGE_READWRITE = 0x04;
    private const uint FILE_MAP_READ = 0x0004;
    private const uint WAIT_OBJECT_0 = 0;

    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Ansi)]
    private static extern IntPtr CreateEvent(IntPtr attrs, bool manualReset, bool initialState, string name);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetEvent(IntPtr handle);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern uint WaitForSingleObject(IntPtr handle, uint milliseconds);

    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Ansi)]
    private static extern IntPtr CreateFileMapping(IntPtr file, IntPtr attrs, uint protect, uint maxHigh, uint maxLow, string name);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern IntPtr MapViewOfFile(IntPtr mapping, uint access, uint offsetHigh, uint offsetLow, UIntPtr bytes);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool UnmapViewOfFile(IntPtr address);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool CloseHandle(IntPtr handle);

    private static void CopyRecord(IntPtr view, BinaryWriter writer)
    {
        int pid = Marshal.ReadInt32(view);
        int length = 0;
        while (length < 4092)
        {
            if (Marshal.ReadByte(view, 4 + length) == 0) break;
            length++;
        }
        byte[] bytes = new byte[length];
        if (length > 0) Marshal.Copy(new IntPtr(view.ToInt64() + 4), bytes, 0, length);
        writer.Write((uint)pid);
        writer.Write((uint)length);
        writer.Write(bytes);
    }

    public static int Run(string rawPath, string readyPath, string stopPath, int pollMs)
    {
        IntPtr ready = IntPtr.Zero;
        IntPtr data = IntPtr.Zero;
        IntPtr mapping = IntPtr.Zero;
        IntPtr view = IntPtr.Zero;
        MemoryStream buffer = new MemoryStream(65536);
        try
        {
            ready = CreateEvent(IntPtr.Zero, false, false, "DBWIN_BUFFER_READY");
            data = CreateEvent(IntPtr.Zero, false, false, "DBWIN_DATA_READY");
            mapping = CreateFileMapping(new IntPtr(-1), IntPtr.Zero, PAGE_READWRITE, 0, 4096, "DBWIN_BUFFER");
            if (ready == IntPtr.Zero || data == IntPtr.Zero || mapping == IntPtr.Zero) return 3;
            view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, new UIntPtr(4096));
            if (view == IntPtr.Zero) return 4;

            BinaryWriter writer = new BinaryWriter(buffer);
            File.WriteAllText(readyPath, "ready");
            while (true)
            {
                if (File.Exists(stopPath))
                {
                    // Drain records already signalled before shutting down: the
                    // target can exit right after its last OutputDebugString.
                    for (int i = 0; i < 4; i++)
                    {
                        SetEvent(ready);
                        if (WaitForSingleObject(data, 25) != WAIT_OBJECT_0) break;
                        CopyRecord(view, writer);
                    }
                    break;
                }
                SetEvent(ready);
                if (WaitForSingleObject(data, (uint)pollMs) == WAIT_OBJECT_0)
                {
                    CopyRecord(view, writer);
                }
            }
            writer.Flush();
            File.WriteAllBytes(rawPath, buffer.ToArray());
            return 0;
        }
        catch (Exception)
        {
            return 5;
        }
        finally
        {
            if (view != IntPtr.Zero) UnmapViewOfFile(view);
            if (mapping != IntPtr.Zero) CloseHandle(mapping);
            if (data != IntPtr.Zero) CloseHandle(data);
            if (ready != IntPtr.Zero) CloseHandle(ready);
        }
    }
}
'@

$listenerReady = $false
$listenerPs = $null
$listenerAsync = $null
$listenerRunspace = $null
try {
    Add-Type -TypeDefinition $dbwinSource -Language CSharp -ErrorAction Stop
} catch {
    Write-Warning ("e2e-debug-run: DBWIN listener type failed to load: " + $_.Exception.Message)
}

$listenerType = $null
try { $listenerType = [EcxxDbwinListener] } catch { $listenerType = $null }

if ($null -ne $listenerType) {
    $listenerScript = @'
param($rawPath, $readyPath, $stopPath)
try { [EcxxDbwinListener]::Run($rawPath, $readyPath, $stopPath, 200) }
catch { 6 }
'@
    $listenerRunspace = [System.Management.Automation.Runspaces.RunspaceFactory]::CreateRunspace()
    $listenerRunspace.Open()
    $listenerPs = [System.Management.Automation.PowerShell]::Create()
    $listenerPs.Runspace = $listenerRunspace
    [void]$listenerPs.AddScript($listenerScript)
    [void]$listenerPs.AddArgument($rawLog)
    [void]$listenerPs.AddArgument($readyFlag)
    [void]$listenerPs.AddArgument($stopFlag)
    $listenerAsync = $listenerPs.BeginInvoke()

    $deadline = [DateTime]::UtcNow.AddSeconds(5)
    while ([DateTime]::UtcNow -lt $deadline) {
        if (Test-Path -LiteralPath $readyFlag) { $listenerReady = $true; break }
        if ($listenerAsync.IsCompleted) { break }
        Start-Sleep -Milliseconds 50
    }
    if (-not $listenerReady) {
        Write-Warning "e2e-debug-run: DBWIN listener did not become ready; debug output will not be captured"
    }
}

# ------------------------------------------------------------ run target ----
function Stop-Tree([int]$processId) {
    try {
        $taskkill = Join-Path $env:SystemRoot "System32\taskkill.exe"
        if (Test-Path -LiteralPath $taskkill) {
            & $taskkill /PID $processId /T /F 2>$null | Out-Null
        } else {
            Stop-Process -Id $processId -Force -ErrorAction SilentlyContinue
        }
    } catch {
        try { Stop-Process -Id $processId -Force -ErrorAction SilentlyContinue } catch {}
    }
}

$argList = @($Arguments | Where-Object { $null -ne $_ })
$argString = ""
if ($argList.Count -gt 0) {
    $argString = (($argList | ForEach-Object { ConvertTo-ArgString $_ }) -join ' ')
}

$spArgs = @{
    FilePath               = $OutExePath
    PassThru               = $true
    WindowStyle            = 'Hidden'
    RedirectStandardOutput = $stdoutPath
    RedirectStandardError  = $stderrPath
    WorkingDirectory       = $outDir
}
if ($argString.Length -gt 0) { $spArgs.ArgumentList = $argString }

$targetRc = 0
$timedOut = $false
$targetProc = $null
try {
    $targetProc = Start-Process @spArgs
} catch {
    [Console]::Error.WriteLine("e2e-debug-run: failed to start target: " + $_.Exception.Message)
    $targetRc = 126
}

if ($null -ne $targetProc) {
    $timeoutMs = [Math]::Max(1, $TimeoutSec) * 1000
    $exited = $false
    try { $exited = $targetProc.WaitForExit($timeoutMs) } catch { $exited = $false }
    if (-not $exited) {
        $timedOut = $true
        $targetRc = 124
        Stop-Tree $targetProc.Id
        try { $null = $targetProc.WaitForExit(3000) } catch {}
        Write-Host ("[e2e] TIMEOUT after {0}s; process tree killed" -f $TimeoutSec)
    } else {
        try {
            $targetProc.Refresh()
            $targetRc = [int]$targetProc.ExitCode
        } catch {
            [Console]::Error.WriteLine("e2e-debug-run: target exit code unavailable")
            $targetRc = 125
        }
    }
}

# Give the listener one poll cycle to consume the final record, then stop it.
Start-Sleep -Milliseconds 250
[System.IO.File]::WriteAllText($stopFlag, "stop")

if ($null -ne $listenerAsync) {
    try {
        if (-not $listenerAsync.AsyncWaitHandle.WaitOne(5000)) {
            Write-Warning "e2e-debug-run: DBWIN listener did not stop in 5s"
            try { $listenerPs.Stop() } catch {}
        }
    } catch {}
    try { $null = $listenerPs.EndInvoke($listenerAsync) } catch {}
}
if ($null -ne $listenerPs) { try { $listenerPs.Dispose() } catch {} }
if ($null -ne $listenerRunspace) {
    try { $listenerRunspace.Close() } catch {}
    try { $listenerRunspace.Dispose() } catch {}
}

# ---------------------------------------------------------- parse output ----
$messageCount = 0
$gbk = [System.Text.Encoding]::GetEncoding(936)
$textLines = New-Object System.Collections.Generic.List[string]
if (Test-Path -LiteralPath $rawLog) {
    $rawBytes = [System.IO.File]::ReadAllBytes($rawLog)
    $offset = 0
    while ($offset + 8 -le $rawBytes.Length) {
        $pidValue = [System.BitConverter]::ToUInt32($rawBytes, $offset); $offset += 4
        $length = [System.BitConverter]::ToUInt32($rawBytes, $offset); $offset += 4
        if ($offset + $length -gt $rawBytes.Length) {
            Write-Warning "e2e-debug-run: truncated DBWIN record at offset $offset"
            break
        }
        $text = $gbk.GetString($rawBytes, $offset, [int]$length)
        $offset += [int]$length
        $messageCount++
        $textLines.Add($text)
        # Emit through the pipeline so the host applies the same output
        # encoding as the rest of the script (Console.Out can stay on the
        # legacy ANSI code page when stdout is redirected).
        Write-Output $text
    }
    if ($textLines.Count -gt 0) {
        [System.IO.File]::WriteAllText($textLog, (($textLines -join "`n") + "`n"),
            (New-Object System.Text.UTF8Encoding($false)))
    }
} elseif ($listenerReady) {
    Write-Warning "e2e-debug-run: listener produced no raw log"
}

$stdoutBytes = 0
$stderrBytes = 0
if (Test-Path -LiteralPath $stdoutPath) { $stdoutBytes = (Get-Item -LiteralPath $stdoutPath).Length }
if (Test-Path -LiteralPath $stderrPath) { $stderrBytes = (Get-Item -LiteralPath $stderrPath).Length }

if (-not $listenerReady) {
    Write-Warning "e2e-debug-run: debug capture unavailable (listener not ready)"
}
Write-Host ("debug_messages={0} stdout={1} stderr={2} rc={3}" -f `
    $messageCount, $stdoutBytes, $stderrBytes, $targetRc)

exit $targetRc
