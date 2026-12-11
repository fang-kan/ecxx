# ecxx — R31-S3 fixture 再生成脚本（路径相对仓库根；不修改外部样本）
#
# 依赖 `.ec` 是 ECL 生成后提交的固定样本（p/dep*/dep*.ec，1.3–2.0KB），本脚本
# 不重新生成它们；它从 src/* 文本工程重新生成 c/*.e（ECL 消费者形态）。
#
# 用法（仓库根或任意目录）：
#   powershell -NoProfile -ExecutionPolicy Bypass -File tests/fixtures/r31-s3/generate.ps1
#
# 前置：build/ecxx.exe 已构建；本机 D:\e\lib 有 krnln/eDB/eGrid/spec/BmpOperate/
# const 支持库元数据（t2e 需要按名解析命令/类型）。

$ErrorActionPreference = 'Stop'
$Here = Split-Path -Parent $MyInvocation.MyCommand.Path
$Repo = Resolve-Path (Join-Path $Here '..\..\..')
$Ecxx = Join-Path $Repo 'build\ecxx.exe'
if (-not (Test-Path $Ecxx)) { throw "缺少 $Ecxx（先运行 scripts/build.ps1）" }

function Invoke-T2e([string]$Source, [string]$Output) {
    if (-not (Test-Path $Source)) { throw "缺少文本工程: $Source" }
    & $Ecxx t2e $Source $Output
    if ($LASTEXITCODE -ne 0) { throw "t2e 失败 rc=${LASTEXITCODE}: $Source" }
}

function Get-Checksum([byte[]]$Data, [int]$Start, [int]$Length) {
    [uint32]$a0 = 0; [uint32]$a1 = 0; [uint32]$a2 = 0; [uint32]$a3 = 0
    for ($i = 0; $i -lt $Length; ++$i) {
        [byte]$b = $Data[$Start + $i]
        switch ($i -band 3) {
            0 { $a0 = $a0 -bxor $b }
            1 { $a1 = $a1 -bxor $b }
            2 { $a2 = $a2 -bxor $b }
            default { $a3 = $a3 -bxor $b }
        }
    }
    return ([uint32]($a0 -bor ($a1 -shl 8) -bor ($a2 -shl 16) -bor ($a3 -shl 24)))
}

# 把 0x02 系统信息段 +24 的 program type 改为 1000（ECL 消费者/模块工程），
# 并重算段头/段体校验（与 tmp/r31-r1/patch_e_type.js 同口径）。
function Set-ProgramType([string]$Path, [uint32]$Type) {
    [byte[]]$bytes = [IO.File]::ReadAllBytes($Path)
    $out = New-Object IO.MemoryStream
    $out.Write($bytes, 0, 8)
    $off = 8
    $patched = 0
    while ($off + 100 -le $bytes.Length) {
        [byte[]]$header = New-Object byte[] 100
        [Array]::Copy($bytes, $off, $header, 0, 100)
        [uint32]$length = [BitConverter]::ToUInt32($header, 56)
        if ($off + 100 + $length -gt $bytes.Length) { throw "段长度越界: $Path" }
        [byte[]]$data = New-Object byte[] $length
        [Array]::Copy($bytes, $off + 100, $data, 0, $length)
        [uint32]$tag = [BitConverter]::ToUInt32($header, 8)
        if ($tag -eq [uint32]0x02007319) {
            [Array]::Copy([BitConverter]::GetBytes($Type), 0, $data, 24, 4)
            ++$patched
        }
        [uint32]$dataChecksum = Get-Checksum $data 0 $length
        [Array]::Copy([BitConverter]::GetBytes([uint32]$length), 0, $header, 56, 4)
        [Array]::Copy([BitConverter]::GetBytes($dataChecksum), 0, $header, 52, 4)
        [uint32]$headerChecksum = Get-Checksum $header 8 92
        [Array]::Copy([BitConverter]::GetBytes($headerChecksum), 0, $header, 4, 4)
        $out.Write($header, 0, 100)
        $out.Write($data, 0, $length)
        $off += 100 + $length
    }
    if ($patched -eq 0) { throw "没有 0x02 段: $Path" }
    [IO.File]::WriteAllBytes($Path, $out.ToArray())
}

function Replace-Bytes([string]$Path, [string]$From, [string]$To) {
    if ($From.Length -ne $To.Length) { throw "替换串长度必须相同" }
    [byte[]]$bytes = [IO.File]::ReadAllBytes($Path)
    [byte[]]$from = [Text.Encoding]::ASCII.GetBytes($From)
    [byte[]]$to = [Text.Encoding]::ASCII.GetBytes($To)
    $found = $false
    for ($i = 0; $i + $from.Length -le $bytes.Length; ++$i) {
        $match = $true
        for ($j = 0; $j -lt $from.Length; ++$j) {
            if ($bytes[$i + $j] -ne $from[$j]) { $match = $false; break }
        }
        if ($match) {
            [Array]::Copy($to, 0, $bytes, $i, $to.Length)
            $found = $true
            break
        }
    }
    if (-not $found) { throw "找不到待替换字节串: $From" }
    [IO.File]::WriteAllBytes($Path, $bytes)
}

$C = Join-Path $Here 'c'
New-Item -ItemType Directory -Force -Path $C | Out-Null

# T1 hid：1000 型工程，t2e 内嵌模块实现（非声明桩）。
Invoke-T2e (Join-Path $Here 'src\hid') (Join-Path $C 'hid\hid.e')

# T5 w_WBS：1000 型工程 + 3 个模块（窗口/位图/spec）。
Invoke-T2e (Join-Path $Here 'src\w_WBS') (Join-Path $C 'w_WBS\w_WBS.e')

# T2/T3/T6：文本工程是普通消费者（程序类型 0/1），t2e 后按 ECL 形态改成 1000。
$patched = @(
    @('midzstub', 'midzstub'),
    @('eDBx', 'eDBx'),
    @('winown', 'winown')
)
foreach ($item in $patched) {
    $name = $item[0]
    $out = Join-Path $C "$name\$name.e"
    Invoke-T2e (Join-Path $Here "src\$name") $out
    Set-ProgramType $out 1000
}

# T7：hid.e 的 depy 路径改成不存在的同长度路径（缺依赖硬错误）。
$t7Dir = Join-Path $C 't7-missing'
New-Item -ItemType Directory -Force -Path $t7Dir | Out-Null
$t7 = Join-Path $t7Dir 'missing.e'
Copy-Item (Join-Path $C 'hid\hid.e') $t7 -Force
Replace-Bytes $t7 '../../p/depy/depy.ec' '../../p/nope/nope.ec'

Write-Host "r31-s3 fixtures regenerated under $C"
