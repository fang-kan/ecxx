param(
    [switch]$Clean,
    [ValidateSet('Debug', 'Release')]
    [string]$Config = 'Release',
    # 默认 x86：支持库 .fne/.fnr 是 PE32，本体必须 32 位才能进程内 GetNewInf。
    [ValidateSet('x86', 'x64')]
    [string]$Arch = 'x86',
    # 并行编译任务数；0 = 处理器核数。
    [int]$Jobs = 0,
    # 发布瘦身构建（plan G5）：排除 src/cli/tests/*、定义 ECXX_NO_SELF_TEST、
    # 函数/数据分段 + --gc-sections，链接 strip；输出 build/ecxx-slim.exe。
    # 默认关闭，开发构建保留完整 --self-test。
    [switch]$Slim,
    [string[]]$ExtraFlags = @()
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$srcDir = Join-Path $root 'src'
$outDir = Join-Path $root 'build'
$outExe = Join-Path $outDir $(if ($Slim) { 'ecxx-slim.exe' } else { 'ecxx.exe' })
$outExeRel = if ($Slim) { 'build/ecxx-slim.exe' } else { 'build/ecxx.exe' }
$objDirRel = if ($Slim) { 'build/obj-slim' } else { 'build/obj' }
$objDir = Join-Path $root $objDirRel
$makefileName = if ($Slim) { 'Makefile.slim.gen' } else { 'Makefile.gen' }
$stampName = if ($Slim) { '.flags-slim.sha256' } else { '.flags.sha256' }

$gxx = $env:ECXX_GXX
if (-not $gxx) {
    # 默认优先本机 i686 工具链；w64devkit 为 x64，不能链接 PE32，只作候选。
    foreach ($candidate in @('D:\soft\mingw32\bin\g++.exe',
                             'D:\soft\w64devkit\bin\g++.exe')) {
        if (Test-Path $candidate) { $gxx = $candidate; break }
    }
}
if (-not $gxx) {
    $cmd = Get-Command g++.exe -ErrorAction SilentlyContinue
    if ($cmd) { $gxx = $cmd.Source }
}
if (-not $gxx -or -not (Test-Path $gxx)) {
    throw "g++ not found: $gxx (set ECXX_GXX; 推荐 D:\soft\mingw32\bin\g++.exe)"
}
$gxxDir = Split-Path -Parent $gxx
$make = Join-Path $gxxDir 'make.exe'
if (-not (Test-Path $make)) { $make = Join-Path $gxxDir 'mingw32-make.exe' }
if (-not (Test-Path $make)) {
    $cmd = Get-Command make.exe -ErrorAction SilentlyContinue
    if ($cmd) { $make = $cmd.Source }
}
if (-not (Test-Path $make)) {
    throw "make not found next to g++ ($gxxDir) and not on PATH"
}

if ($Jobs -le 0) { $Jobs = [Environment]::ProcessorCount }

if ($Clean -and (Test-Path $outDir)) {
    Remove-Item -Recurse -Force $outDir
}
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
New-Item -ItemType Directory -Force -Path $objDir | Out-Null

$sources = @(Get-ChildItem -Path $srcDir -Recurse -Filter '*.cpp' | Sort-Object FullName)
if ($Slim) {
    # 发布版不编入自测用例（src/cli/tests/*）；cli/self_test.cpp 在
    # ECXX_NO_SELF_TEST 下只保留 rc=2 的拒绝入口。
    $testsPrefix = (Join-Path $srcDir 'cli\tests') + [System.IO.Path]::DirectorySeparatorChar
    $sources = @($sources | Where-Object {
        -not $_.FullName.StartsWith($testsPrefix,
            [System.StringComparison]::OrdinalIgnoreCase)
    })
}
if ($sources.Count -eq 0) { throw "no sources under $srcDir" }

$flags = @('-std=c++20', '-Wall', '-Wextra', '-Wno-unused-parameter', '-Isrc')
if ($Arch -eq 'x86') {
    # 守卫：w64devkit 是 x86_64 工具链，编译 -m32 能过但链接缺 32 位运行库。
    # 提前报错，避免浪费一整轮全量编译（见 memory/env-toolchain.md）。
    $machine = (& $gxx -dumpmachine 2>$null | Out-String).Trim()
    if ($LASTEXITCODE -ne 0 -or $machine -notmatch '^i[3-6]86') {
        throw "-Arch x86 requires an i686 toolchain; '$gxx' targets '$machine'. Set ECXX_GXX=D:\soft\mingw32\bin\g++.exe and add D:\soft\mingw32\bin to PATH."
    }
    $flags += '-m32'
    # 32 位本体仍要读取 32 位 .fne，但在 64 位 Windows 上启用 4GB 用户
    # 地址空间；--no-prune 全量发射 client（约 250MB ecode / 700 万条
    # 重定位）时 2GB 用户空间不足，会在 COFF 序列化处 bad_alloc。
    $flags += '-Wl,--large-address-aware'
} else {
    $machine = (& $gxx -dumpmachine 2>$null | Out-String).Trim()
    if ($LASTEXITCODE -ne 0 -or $machine -notmatch 'x86_64') {
        throw "-Arch x64 requires a 64-bit toolchain; '$machine' cannot build x64. Set ECXX_GXX to x86_64-w64-mingw32-g++ (or a 64-bit w64devkit)."
    }
    $flags += '-m64'
}
if ($Config -eq 'Debug') {
    $flags += @('-O0', '-g')
} else {
    # R15-10：Release 用 -O3（R15-5 C3；2026-11-15 自测/difftest/真实工程
    # 验证通过，client 内部约 −60ms）。
    $flags += @('-O3', '-DNDEBUG')
}
# R13-5 / N1-P1：32 位 MinGW-w64 默认使用 SJLJ 异常模型，每个带清理/析构
# 的宿主函数都会 `_Unwind_SjLj_Register`（pthread_once/spin lock/TLS），
# 实测占编译内部时间 16–21%。本仓库约定不用异常控制流程（`src/` 无
# throw/try/catch），故全量关闭异常与栈展开表，去掉这笔税。
# 注意：1) 不得加 `-fno-rtti`（窗口后端 dynamic_cast 需要 RTTI）；
#       2) `.at()`/`stoul` 越界从抛异常变为 abort，生产路径的 `.at()`
#          已改为显式检查（coff/epk/link_image）。
$flags += @('-fno-exceptions', '-fno-unwind-tables',
            '-fno-asynchronous-unwind-tables')
$flags += @('-static', '-static-libgcc', '-static-libstdc++')
$flags += $ExtraFlags
# plan G5：函数/数据分段 + 死段回收只用于 slim。开发构建测试全可达，
# --gc-sections 零收益，逐函数节对齐反而净增约 1MB，故默认参数保持不变。
# slim 追加 ECXX_NO_SELF_TEST 与链接 strip（-s 只传给链接器，避免编译期
# 无用参数；见下方 LDFLAGS）。
if ($Slim) {
    $flags += @('-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections')
    $flags += '-DECXX_NO_SELF_TEST'
}
# gdi32：自测的窗口图标运行期断言用 GetObjectW 读取 HICON 位图尺寸
# （W25 window_icon_runtime）；MinGW 默认链接列表不含 gdi32。
$linkFlags = @('-lgdi32')
if ($Slim) { $linkFlags += '-s' }

# N1-UB：增量判断必须跟踪编译 flags。旧逻辑只看源/头 mtime，切换
# -ExtraFlags（如实验矩阵里的 -fno-exceptions）会复用上一次的 .o，
# 导致变体混入旧对象。把完整 flags 的 SHA-256 写入 stamp；变化时
# 所有对象强制重编。
# B105-T3：依赖文件机制版本也进 key（mmd-v1 = -MMD -MP + .d include）。
# 首次切换到精确头依赖时旧 .o 旁没有 .d，必须全量重编一次，否则会漏编
# 头文件变更；以后改依赖机制（如换 -MD/改 .d 位置）也要 bump 此版本。
$depMechanism = 'mmd-v1'
$flagsKey = ($Config + '|' + $Arch + '|' + ($(if ($Slim) { 'slim' } else { 'dev' })) +
             '|' + ($flags -join ' ') + '|' + ($linkFlags -join ' ') +
             '|' + $depMechanism)
$sha256 = [System.Security.Cryptography.SHA256]::Create()
try {
    $flagsHash = [System.BitConverter]::ToString(
        $sha256.ComputeHash([System.Text.Encoding]::UTF8.GetBytes($flagsKey))
    ).Replace('-', '')
} finally {
    $sha256.Dispose()
}
$stampPath = Join-Path $outDir $stampName
$flagsChanged = $true
if (Test-Path $stampPath) {
    $savedHash = (Get-Content -Raw $stampPath).Trim()
    $flagsChanged = ($savedHash -ne $flagsHash)
}
if ($flagsChanged) {
    [System.IO.File]::WriteAllText($stampPath, $flagsHash)
    Write-Host "flags changed; rebuilding all objects"
}

# 相对路径（make 在仓库根运行）。
function Get-RelPath([string]$path) {
    return $path.Substring($root.Length + 1).Replace('\', '/')
}

$objList = New-Object System.Collections.Generic.List[string]
$depList = New-Object System.Collections.Generic.List[string]
$rules = New-Object System.Collections.Generic.List[string]
foreach ($source in $sources) {
    $relSrc = Get-RelPath $source.FullName
    $relObj = $objDirRel + '/' + $relSrc.Substring(4).Replace('.cpp', '.o')
    $relDep = $relObj.Substring(0, $relObj.Length - 2) + '.d'
    $objList.Add($relObj)
    $depList.Add($relDep)

    $objPath = Join-Path $root $relObj
    $objParent = Split-Path -Parent $objPath
    New-Item -ItemType Directory -Force -Path $objParent | Out-Null

    # B105-T3：头依赖由 GCC 生成的 .d 精确表达（-MMD 与 -o 同目录，
    # 即 build/obj/.../<name>.d），make 末尾 -include 读入。-MP 为每个
    # 头生成 phony 目标，删除头文件不会让 make 因“无规则可建”报错。
    # 这里不再做任何基于头 mtime 的粗粒度 .o 删除。
    # N1-AB 的“按 TU 关闭异常”特例已由上面的全量 flags 取代（R13-5/P1）；
    # 早先的全仓崩溃根因是 `加入成员` push/pop 顺序缺陷，已修复。
    $rules.Add(
        ($relObj + ': ' + $relSrc + "`n`t" +
         '$(CXX) $(CXXFLAGS) $(DEPFLAGS) -c "' + $relSrc + '" -o "' +
         $relObj + '"'))
}

# flags 变化（含依赖机制版本切换）时无法由 make 感知 $(CXXFLAGS) 变化，
# 显式删掉所有 .o 强制全量重编一次；.d 随后由 -MMD 重新生成。
if ($flagsChanged) {
    foreach ($relObj in $objList) {
        $objPath = Join-Path $root $relObj
        if (Test-Path $objPath) { Remove-Item -Force $objPath }
    }
}

$cxxForMake = $gxx.Replace('\', '/')
$flagLine = $flags -join ' '
$linkFlagLine = $linkFlags -join ' '
$objLine = $objList -join ' '
$makefile = Join-Path $outDir $makefileName
$lines = New-Object System.Collections.Generic.List[string]
$lines.Add('CXX := ' + $cxxForMake)
$lines.Add('CXXFLAGS := ' + $flagLine)
# DEPFLAGS 只进 -c 编译规则，绝不出现在链接命令里。
$lines.Add('DEPFLAGS := -MMD -MP')
$lines.Add('LDFLAGS := ' + $linkFlagLine)
$lines.Add('')
$lines.Add('all: ' + $outExeRel)
$lines.Add('')
$lines.Add($outExeRel + ': ' + $objLine)
# LDFLAGS 放在目标文件之后：-lgdi32 等系统库按从左到右解析符号，
# 放在对象前会让后续对象的引用找不到库（W25 icon 探针）。
$lines.Add("`t" + '$(CXX) $(CXXFLAGS) -o "$@" ' + $objLine + ' $(LDFLAGS)')
$lines.Add('')
foreach ($rule in $rules) { $lines.Add($rule) }
$lines.Add('')
# B105-T3：-include 缺失的 .d 不报错（首次构建 / 新增 TU 时尚未生成）；
# 路径为相对仓库根的 build/obj/... 形式，脚本在 $root 下执行 make。
$lines.Add('-include ' + ($depList -join ' '))
$lines.Add('')
[System.IO.File]::WriteAllLines($makefile, $lines, [System.Text.Encoding]::ASCII)

$variant = if ($Slim) { 'slim' } else { 'dev' }
Write-Host "ecxx build ($Config, $Arch, $variant): $($sources.Count) file(s), jobs=$Jobs"
$sw = [System.Diagnostics.Stopwatch]::StartNew()
Push-Location $root
try {
    & $make -f ('build/' + $makefileName) -j $Jobs
    if ($LASTEXITCODE -ne 0) { throw "make failed with exit code $LASTEXITCODE" }
} finally {
    Pop-Location
}
$sw.Stop()
if (-not (Test-Path $outExe)) { throw "build finished but $outExe missing" }
$size = (Get-Item $outExe).Length
Write-Host ("OK  {0}  {1:N0} bytes  {2:N2}s" -f $outExe, $size, $sw.Elapsed.TotalSeconds)

# 入口说明与 exe 放一起（build/ 被 gitignore；模板 scripts/agent-entry.md
# 是唯一入库来源）。AGENTS.md / CLAUDE.md 内容相同，方便不同 AI 工具发现。
$agentEntry = Join-Path $PSScriptRoot 'agent-entry.md'
if (Test-Path -LiteralPath $agentEntry) {
    foreach ($entryName in @('AGENTS.md', 'CLAUDE.md')) {
        Copy-Item -LiteralPath $agentEntry `
            -Destination (Join-Path $outDir $entryName) -Force
    }
}

# 项目说明与 exe 同目录（用户要求）；-Clean 重建后仍生成。
$readme = Join-Path $root 'README.md'
if (-not (Test-Path -LiteralPath $readme)) {
    throw "build: missing README.md at repo root"
}
Copy-Item -LiteralPath $readme -Destination (Join-Path $outDir 'README.md') -Force

# 超时包装与 exe 同目录（help ai / AGENTS.md 直接引用文件名）；
# 发布包另由 package.ps1 复制。
$timeoutWrapper = Join-Path $PSScriptRoot 'run-exe-timeout.ps1'
if (-not (Test-Path -LiteralPath $timeoutWrapper)) {
    throw "build: missing scripts\run-exe-timeout.ps1"
}
Copy-Item -LiteralPath $timeoutWrapper `
    -Destination (Join-Path $outDir 'run-exe-timeout.ps1') -Force
