# 重新生成 tests/fixtures/r32-clone-module/epk-args/golden 的 ECL 黄金产物。
#
# 依赖（可用环境变量覆盖）：
#   ECXX_EXE    ecxx 产物（默认 <repo>/build/ecxx.exe）
#   ECL_EXE     ECL 编译器（默认 D:\e\ecl\ecl.exe）
#   ECL_EPATH   ECL 运行库（默认 D:\e\e59pj.exe）
#   EL_EXE      易语言运行器（默认 D:\e\el.exe）
#
# 流程：module 文本工程 --ecxx t2e--> .e --ECL make -p--> golden/epk_args.{epk,ec}
#       消费者文本工程 --ecxx t2e--> .e（同目录放 epk_args.ec）
#         --ECL make--> exe --运行（cwd 放 epk_args.epk）--> golden/*.run.out。
# 输出 stdout 为 ECL 的 CRLF 原样字节，作为 ecxx --epk-dispatch 的运行黄金。
# 所有路径相对本脚本/仓库根定位；临时文件落在 <repo>/tmp/r32-epk-args-golden。

$ErrorActionPreference = 'Stop'

$fixture = $PSScriptRoot
$repo = (Resolve-Path (Join-Path $fixture '..\..\..\..')).Path
$ecxx = if ($env:ECXX_EXE) { $env:ECXX_EXE } else { Join-Path $repo 'build\ecxx.exe' }
$ecl = if ($env:ECL_EXE) { $env:ECL_EXE } else { 'D:\e\ecl\ecl.exe' }
$epath = if ($env:ECL_EPATH) { $env:ECL_EPATH } else { 'D:\e\e59pj.exe' }
$el = if ($env:EL_EXE) { $env:EL_EXE } else { 'D:\e\el.exe' }

foreach ($tool in @($ecxx, $ecl, $el)) {
    if (-not (Test-Path -LiteralPath $tool)) { throw "缺少工具: $tool" }
}

$work = Join-Path $repo 'tmp\r32-epk-args-golden'
$goldenDir = Join-Path $fixture 'golden'
Remove-Item -Recurse -Force -LiteralPath $work -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $work | Out-Null
New-Item -ItemType Directory -Force -Path $goldenDir | Out-Null

# 1) 模块：t2e -> ECL -p -> epk_args.epk / epk_args.ec。
$moduleProject = Join-Path $fixture 'module'
$moduleE = Join-Path $work 'epk_args.e'
& $ecxx t2e $moduleProject $moduleE
if ($LASTEXITCODE -ne 0) { throw "ecxx t2e 失败: module (rc=$LASTEXITCODE)" }
$moduleOut = Join-Path $work 'epk_args'
& $ecl make $moduleE $moduleOut -epath $epath -p -nologo -utf8
if ($LASTEXITCODE -ne 0) { throw "ECL make 失败: module (rc=$LASTEXITCODE)" }
Copy-Item -LiteralPath "$moduleOut.ec" -Destination (Join-Path $goldenDir 'epk_args.ec') -Force
Copy-Item -LiteralPath "$moduleOut.epk" -Destination (Join-Path $goldenDir 'epk_args.epk') -Force

# 2) 消费者：t2e -> ECL make -> 运行（cwd 同时有 epk_args.epk 与 epk_args.ec）。
foreach ($name in @('text-array', 'mixed', 'loop', 'writeback')) {
    $consumerDir = Join-Path $work $name
    New-Item -ItemType Directory -Force -Path $consumerDir | Out-Null
    # t2e/ECL 都以工程/.e 所在目录解析模块声明路径（epk_args.ec），
    # 因此模块声明与 EPK 必须在 t2e 之前放进消费者工作目录。
    Copy-Item -LiteralPath (Join-Path $goldenDir 'epk_args.ec') `
        -Destination (Join-Path $consumerDir 'epk_args.ec') -Force
    Copy-Item -LiteralPath (Join-Path $goldenDir 'epk_args.epk') `
        -Destination (Join-Path $consumerDir 'epk_args.epk') -Force
    $consumerE = Join-Path $consumerDir "$name.e"
    & $ecxx t2e --module-dir $goldenDir (Join-Path $fixture $name) $consumerE
    if ($LASTEXITCODE -ne 0) { throw "ecxx t2e 失败: $name (rc=$LASTEXITCODE)" }

    $consumerExe = Join-Path $consumerDir "${name}_ecl.exe"
    & $ecl make $consumerE $consumerExe -epath $epath -nologo -utf8
    # ECL 普通 exe 编译成功码可能是 1（ecl-cli.md 记录）；以产物存在为准。
    if ($LASTEXITCODE -ne 0 -and $LASTEXITCODE -ne 1) {
        throw "ECL make 失败: $name (rc=$LASTEXITCODE)"
    }
    if (-not (Test-Path -LiteralPath $consumerExe)) {
        throw "ECL 未写出消费者 exe: $consumerExe"
    }

    $runOut = Join-Path $goldenDir "$name.run.out"
    $errOut = Join-Path $consumerDir "$name.run.err"
    $process = Start-Process -FilePath $consumerExe -WorkingDirectory $consumerDir `
        -NoNewWindow -PassThru -Wait `
        -RedirectStandardOutput $runOut -RedirectStandardError $errOut
    if ($process.ExitCode -ne 0) {
        throw "ECL 消费者运行失败: $name (rc=$($process.ExitCode))"
    }
    Write-Host "golden: $name"
}

Write-Host "完成：$goldenDir"
