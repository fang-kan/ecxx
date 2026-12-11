# 重新生成 tests/fixtures/r32-clone-module/golden 的 ECL 黄金产物。
#
# 依赖（可用环境变量覆盖）：
#   ECXX_EXE    ecxx 产物（默认 <repo>/build/ecxx.exe）
#   ECL_EXE     ECL 编译器（默认 D:\e\ecl\ecl.exe）
#   ECL_EPATH   ECL 运行库（默认 D:\e\e59pj.exe）
#   EL_EXE      易语言运行器（默认 D:\e\el.exe）
#
# 流程：fixture 文本工程 --ecxx t2e--> .e --ECL make -p--> .epk/.ec
#       --el.exe--> stdout（CRLF 原样，作为运行黄金）。
# 所有路径都相对本脚本/仓库根定位；临时 .e/.epk 落在 <repo>/tmp/r32-clone-module-golden。

$ErrorActionPreference = 'Stop'

$fixture = $PSScriptRoot
$repo = (Resolve-Path (Join-Path $fixture '..\..\..')).Path
$ecxx = if ($env:ECXX_EXE) { $env:ECXX_EXE } else { Join-Path $repo 'build\ecxx.exe' }
$ecl = if ($env:ECL_EXE) { $env:ECL_EXE } else { 'D:\e\ecl\ecl.exe' }
$epath = if ($env:ECL_EPATH) { $env:ECL_EPATH } else { 'D:\e\e59pj.exe' }
$el = if ($env:EL_EXE) { $env:EL_EXE } else { 'D:\e\el.exe' }

foreach ($tool in @($ecxx, $ecl, $el)) {
    if (-not (Test-Path -LiteralPath $tool)) { throw "缺少工具: $tool" }
}

$work = Join-Path $repo 'tmp\r32-clone-module-golden'
$goldenDir = Join-Path $fixture 'golden'
New-Item -ItemType Directory -Force -Path $work | Out-Null
New-Item -ItemType Directory -Force -Path $goldenDir | Out-Null

foreach ($name in @('p2', 'p3', 'p4', 'p5', 'p6', 'p13', 'p14', 'p18')) {
    $project = Join-Path $fixture $name
    $e = Join-Path $work "$name.e"
    & $ecxx t2e $project $e
    if ($LASTEXITCODE -ne 0) { throw "ecxx t2e 失败: $name (rc=$LASTEXITCODE)" }

    $out = Join-Path $work "${name}_ecl"
    & $ecl make $e $out -epath $epath -p -nologo -utf8
    if ($LASTEXITCODE -ne 0) { throw "ECL make 失败: $name (rc=$LASTEXITCODE)" }

    Copy-Item -LiteralPath "$out.ec" -Destination (Join-Path $goldenDir "$name.ecl.ec") -Force
    Copy-Item -LiteralPath "$out.epk" -Destination (Join-Path $goldenDir "$name.ecl.epk") -Force

    $runOut = Join-Path $goldenDir "$name.run.out"
    $errOut = Join-Path $work "$name.run.err"
    $process = Start-Process -FilePath $el -ArgumentList @("`"$out.epk`"") -NoNewWindow -PassThru -Wait `
        -RedirectStandardOutput $runOut -RedirectStandardError $errOut
    if ($process.ExitCode -ne 0) { throw "el.exe 运行失败: $name (rc=$($process.ExitCode))" }
    Write-Host "golden: $name"
}

Write-Host "完成：$goldenDir"
