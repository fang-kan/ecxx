# ecxx — C++ 易语言编译器

用 C++20 从零实现的易语言编译器：读取 `.e` 工程或 ecxx 文本工程，输出
32 位 Windows PE 可执行文件（PE32 / i386）。同时提供 `.e ⇄ 文本工程`
的 e2t / t2e 工具链。

- **语义黄金标准是官方 ECL**（`D:\e\ecl\ecl.exe`）：同一输入 ECL 报错而
  ecxx 放行的场景视为缺陷。
- 静态编译链接官方 `krnln_static.lib`，默认 VC6 链接器（与 ECL 官方
  `默认Link.ini` 一致）。
- 内部字符串统一 UTF-8，只在读写易语言数据的边界转换 GBK。

当前版本见 `ecxx --version`（0.1.19）。

## 快速开始

需要本机已安装易语言（默认 `D:\e`，含 `lib/`、`ecom/`、`static_lib/`）。
安装位置不确定时先运行：

```text
ecxx env
```

新建并编译一个控制台程序：

```text
ecxx new hello --type console
ecxx check hello          # 只做编译期检查（可选）
ecxx test hello           # 检查 + 调试运行（推荐先做）
ecxx exe hello out/hello.exe  # 测试通过后再发布
```

`ecxx test` 是 AI 最短调试路径：先严格 check（失败 rc=1、不运行），通过后
固定 `--debug-build` 统一生成 CUI exe，默认输出
`<project>/out/<名称>_debug.exe`（`.e` 为同目录 `<stem>_debug.exe`），
运行子进程并捕获 stdout/stderr；默认 8s 超时 kill 进程树（rc=124），
系统 ANSI（中文 GBK）自动转 UTF-8。选项：`--out <exe>`、
`--timeout <秒>`、`--json`（`ecxx-test/1`）、
`--encoding utf8|gbk|auto`、`-- 程序参数...`。

运行生成的程序前，请先读本文「自动化与安全」一节。

## 命令与输入输出

所有命令都支持 `ecxx <命令> --help`（完整参数、示例、下一步）。

| 命令 | 输入 | 输出 / 作用 |
|---|---|---|
| `new` | 目标目录 | 文本工程脚手架：`console`/`window`/`dll`/`module`/`example`/`image` |
| `check` | 文本工程 / `.e` | 严格绑定、TAG、参数与类型诊断，不产出 |
| `test` | 文本工程 / `.e` | 检查 + 调试 exe + 运行（超时/捕获，`ecxx-test/1`） |
| `exe` | 文本工程 / `.e` | PE32 exe；普通/独立/静态三种模式 |
| `e2t` | `.e` | 文本工程 |
| `t2e` | 文本工程 | `.e` + `<out>.etags.json` |
| `ec` | 模块工程 | 带实现 `.ec` |
| `epk` | 模块工程 | `.epk` + 声明 `.ec` |
| `linux` | 文本工程 / `.e` | 最小 ELF32（仅 krnln，不支持窗口） |
| `env` | — | 探测易语言安装根、支持库与模块 |
| `lib-info` | 库短名 | 查支持库命令/类型/常量（默认概要，`--search` 收窄） |
| `ec-info` | `.ec` / `.e` | 查模块公开 API（默认概要） |

`ecxx help commands` 列出全部命令（含开发调试命令）。

## 文本工程结构

`ecxx new` 生成的最小工程：

```text
proj/
  配置.config.json          # 程序类型：0 窗口 / 1 控制台 / 2 DLL / 1000 易模块
  代码/main.static.e.txt    # 普通程序集
  代码/类名.class.e.txt     # 类程序集
  窗口/*.form.json          # 窗口与控件（见 ecxx help form）
  常量.e.txt
  全局变量.e.txt
  自定义类型.e.txt
  资源/资源.desc.json       # 资源清单；载荷文件放 资源/
  资源/窗口资源/<id>.*      # 窗口声明资源（form.json 用 @img_<hash> 引用）
  README.md
```

资源规则：有 `资源.desc.json` 时清单即白名单，只收录登记条目；无清单时
`资源/` 下文件（递归）自动成为二进制资源常量，`资源/窗口资源/`、
`资源/default.ico` 与清单自身除外。

源文件是 UTF-8（无 BOM）、LF。最小控制台程序：

```text
.版本 2
.支持库 krnln

.程序集 main

.子程序 _启动子程序, 整数型
    标准输出 (, “你好，ecxx” ＋ 字符 (10))
    返回 (0)
```

写代码前先查支持库命令，不要猜：

```text
ecxx env --libs
ecxx lib-info krnln --commands --search 线程
ecxx lib-info krnln --command 创建线程
ecxx lib-info krnln --types
```

更完整的语法与库命令说明：`ecxx help language`。

## 编译入口规则

- **控制台 exe / DLL exe / `ec` / `epk`**：必须有且只有一个
  `_启动子程序`（整数型）。
- **窗口 exe**：入口二选一——`_启动子程序`，或名为 `_启动窗口` 的
  窗口自动启动；两者同时存在视为“多个入口”，直接报错。初始化逻辑放
  `_启动窗口_创建完毕`。
- **`exe` 拒绝程序类型 1000**（易模块）：模块工程请用 `ec` 或 `epk`。
- **`epk`**：任何程序类型只要存在 `_启动子程序` 都能打包；只有
  `_启动窗口` 没有 `_启动子程序` 时报错。
- `check` / `exe` 的入口错误带 `ENTRY_NOT_FOUND` / `ENTRY_AMBIGUOUS`
  稳定 code 与“修复：”最小示例；`ENTRY_NOT_FOUND` 不再罗列无关候选，
  `ENTRY_AMBIGUOUS` 只列冲突入口；`--json` 的 `diagnostics[].code` 同值。

## 编译模式（`exe`）

| 模式 | 行为 |
|---|---|
| 默认 / `--dynamic` | 运行期从安装目录加载 `.fne`，不打包 |
| `--independent` | 编译期内嵌 `.fne`，启动时原子释放再加载 |
| `--static` | 静态链接；每个声明库必须有 `<短名>_static.lib` |

- 缺库、GUID/版本/SHA 不符、静态库缺失都会直接报错，不会警告后继续或
  自动回退到动态编译。
- `--debug-build`：统一出可运行 CUI exe，见下节「调试模式」。
- `--json`：stdout 只输出一个 JSON 对象（`exe` 为 `ecxx-cli/1`，
  `check` 为 `ecxx-check/1`），先判断 `ok` / `exit_code`。

## 调试模式（`--debug-build`）

写代码时优先用 `ecxx test proj`（见「快速开始」，避免裸跑生成的 exe）。
源码里的 `输出调试文本 (“...”)` 在运行时以 `* ...` 输出；spec 的
`调试输出` 同样可用，并按 spec 原生格式输出一行
（文本带全角引号、参数用 ` | ` 分隔、字节集 `字节集:n{...}`）。临时验证
代码放到 `_临时子程序`：

```text
.子程序 _启动子程序, 整数型
    输出调试文本 (“MAIN-DBG”)
    _临时子程序 ()
    返回 (0)

.子程序 _临时子程序
    输出调试文本 (“TEMP-DBG”)
```

```text
ecxx exe --debug-build proj out.exe
```

- `_临时子程序` **不会自动执行**：必须在 `_启动子程序` 等入口显式调用。
- 不带 `--debug-build` 的发布编译会删除调试命令并清空 `_临时子程序`。
- **debug 统一出 exe**：程序类型 0/1/2/1000 都允许。类型 2（DLL）不再
  产出 DLL；类型 1000（易模块）不再报 `EXE_MODULE_PROJECT`，公开方法
  作为根保留，确保模块 API 完整可调。非 debug 行为不变。
- `ec`/`epk --debug-build` 同样只写 exe：`<out>.ec`/`<out>.epk` →
  `<out>.exe`（无扩展名追加 `.exe`），并打印实际 exe 路径；不写
  `.ec`/`.epk`。`ec` 在 debug 下绕过“必须程序类型 1000”检查。
- 静态编译不支持调试模式：`--static --debug-build` 直接报
  `STATIC_DEBUG_UNSUPPORTED`（rc=2，不产出）；改用默认或
  `--independent` 调试编译。
- LinkImage 调试 loader 在进入 krnln 前把 197 的 `OutputDebugStringA`
  同步接到 stdout，并（工程声明 spec 时）调一次 spec `GetNewInf` 初始化
  `调试输出` 的函数表，因此两条命令都有完整、有序的控制台输出。
- `--independent --debug-build` 的资产集同时包含 `krnln.fnr`（运行期内核）
  与 extract-only 的 `krnln.fne`（供 spec `GetNewInf`）；解包目录两文件
  都有，`调试输出` 可见。缺少 `krnln.fne` 时直接 rc=3，不静默降级。
- 调试编译下运行错误走 stderr、不弹模态框；`ECXX_DEBUG_BUILD=1` 等价。
- 文本工程调试运行出错时，除 `tag, offset` 外还会直接打印
  `ecxx-debug: at 代码/main.static.e.txt:9:5  赋值 a (TAG 0x25010001)`；
  `.e` 输入只给 tag+offset（与 ECL 一致）。
- `--debug-build` 还会写 `<out.exe>.ecxxmap.json`；离线分析可用
  `ecxx debug-lookup <exe> <tag> <offset>` 还原源码位置/语句。

## 支持库与模块

- 支持库元数据从本机已安装的 `<短名>.fne/.fnr` 按需读取，按 GUID/版本
  校验，不做预生成元数据的运行时依赖。
- 模块（`.ec`）搜索顺序：绝对路径存在 → `--module-dir` → 工程目录 →
  `ET_ECOM_DIR` → 安装目录；不查当前工作目录。
- `--module-dir <目录>` 可重复，适用于 `check` / `exe` / `ec` / `e2t` / `t2e`。

## 退出码

| rc | 含义 |
|---:|---|
| 0 | 成功 |
| 1 | 有 error 诊断（check 等） |
| 2 | 用法/选项/参数个数错误 |
| 3 | 输入/容器/绑定/缺库/静态库/codegen 前置失败（万用失败码） |
| 4 | 字节回环不一致，或 `--debug-build` 运行错误 |
| 5 | 外部 link.exe 失败或产物写出失败 |
| 6 | 明确 not implemented |
| 124 | `test` / `run-exe-timeout.ps1` 超时（进程树已 kill） |
| -1 | 调试运行错误（显示 `EXIT -1`/`0xFFFFFFFF`；bash 可能映射为 127；`test --json` 如实给 -1） |

机器调用请结合 stderr 的 `code`（如 `STATIC_LIB_MISSING`、
`MODULE_NOT_FOUND`、`LNK1104`）或 `--json` 的 `diagnostics[].code` 区分。

## 自动化与安全

- **不要裸跑生成的 exe/EPK 产物**：缺模块或运行期错误可能弹模态框并永久
  阻塞。优先 `ecxx test proj`（见「快速开始」）。
- 已有 exe 用发布包内的 `run-exe-timeout.ps1`：

  ```powershell
  powershell -File run-exe-timeout.ps1 -Exe out.exe -TimeoutSec 8 `
      -OutputEncoding auto
  ```

  `-OutputEncoding auto|utf8|gbk` 默认 `auto`（系统 ANSI；中文 Windows 为
  GBK）。临时文件在脚本同目录 `tmp/probe-run`，不再写上级目录。
  或编译 `ecxx exe --debug-build`（错误接管、不弹窗）。
- **输出编码**：stdout/stderr 均为 UTF-8（无 BOM）。中文 Windows 上不要
  按 GBK 解码；用 Python/PowerShell 中继时设 `PYTHONIOENCODING=utf-8`，
  或直接执行 ecxx，避免二次编码。JSON 同样为 UTF-8。

## 从源码构建

仅 Windows；编译器本体用 i686 MinGW-w64 g++ 14.2（C++20）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/package.ps1
```

- `build.ps1 -Clean` 清理重建；`-Slim` 生成不含自测的发布瘦身版。
- 发布瘦身 exe 可直接用 `scripts/build-release.ps1`（等价 `build.ps1 -Slim`；
  支持 `-Clean` / `-Package`），输出 `build/ecxx-slim.exe`。
- 打包产物与 `ecxx.exe` 同目录，含 `run-exe-timeout.ps1`、`README.md`、
  `AGENTS.md`、`CLAUDE.md`。
- 构建、回归与交付细节见源码仓库的 `docs/delivery.md`（发布目录不含
  `docs/`）。

## GitHub 发布

项目已单独开源到 GitHub（与 codeup 仓库独立）：

- 仓库：https://github.com/fang-kan/ecxx （Public，MIT）
- Release：https://github.com/fang-kan/ecxx/releases （`ecxx.exe`、
  `ecxx-slim.exe`、`ecxx-gui.exe`、`epad.exe` 简易 IDE、`run-exe-timeout.ps1`）
- 发布目录：`C:\Users\fang\Desktop\code\ecxx-github`（独立 git 仓库，
  `bin/` 放构建产物）
- 更新流程见 `docs/delivery.md` §11。

## 更多

- `ecxx --help-full`：完整帮助（全部选项与规则）。
- `ecxx help commands|build|options|workflow|form|language|ai|exit-codes`。
- 源码仓库文档：`docs/`（架构、计划、backlog、格式/ABI 事实、报告）；
  发布目录不含 `docs/`。
