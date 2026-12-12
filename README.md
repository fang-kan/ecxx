# ecxx — C++ 易语言编译器

用 C++20 从零实现的易语言编译器：读取 `.e` 工程或 ecxx 文本工程，输出
32 位 Windows PE 可执行文件（PE32 / i386）。同时提供 `.e ⇄ 文本工程`
的 **e2t / t2e** 工具链。

- **语义黄金标准是官方 ECL**：同一输入 ECL 报错而 ecxx 放行的场景视为缺陷。
- 静态编译链接官方 `krnln_static.lib`，默认使用 VC6 链接器（与 ECL 官方
  `默认Link.ini` 一致）。
- 内部字符串统一 UTF-8，只在读写易语言数据的边界转换 GBK。
- 编译器本体可用 64 位构建，但读取 `.fne/.fnr` 支持库元数据需要 32 位
  进程；发布产物均为 PE32。

当前版本：`ecxx 0.1.1`（`ecxx --version`）。

## 下载

`bin/` 目录内是已编译好的 Windows 程序（PE32，需 32 位运行环境）：

| 文件 | 说明 |
|---|---|
| `bin/ecxx.exe` | 完整版，含 `--self-test` 自测 |
| `bin/ecxx-slim.exe` | 发布瘦身版，不含自测用例，体积更小 |
| `bin/ecxx-gui.exe` | 拖放式图形小工具（e2t / t2e / 编译 / 测试） |

`ecxx-gui.exe` 需要与 `ecxx.exe`（或 `ecxx-slim.exe` 改名）放在同一目录，
或让 `ecxx.exe` 位于 `PATH` 中。详见 `tools/ecxx-gui/README.md`。

也可直接从 [Releases](https://github.com/fang-kan/ecxx/releases) 下载
`ecxx-0.1.1-win32.zip`（三个 exe + `README.md` + `LICENSE`）。

> 运行生成的程序前，请先阅读本文「自动化与安全」一节。

## 快速开始

需要本机已安装易语言（默认 `D:\e`，含 `lib/`、`ecom/`、
`static_lib/`）。安装位置不确定时先运行：

```text
ecxx env
```

新建并编译一个控制台程序：

```text
ecxx new hello --type console
ecxx check hello              # 只做编译期检查（可选）
ecxx test hello               # 检查 + 调试运行（推荐先做）
ecxx exe hello out/hello.exe  # 测试通过后再发布
```

`ecxx test` 是 AI 最短调试路径：先严格 `check`（失败 rc=1、不运行），
通过后固定 `--debug-build` 统一生成 CUI exe，默认输出
`<project>/out/<名称>_debug.exe`，运行子进程并捕获 stdout/stderr；
默认 8s 超时 kill 进程树（rc=124），系统 ANSI（中文 GBK）自动转 UTF-8。

## 命令总览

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
| `lib-info` | 库短名 | 查支持库命令/类型/常量 |
| `ec-info` | `.ec` / `.e` | 查模块公开 API |

完整命令（含开发调试命令）：`ecxx help commands`。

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

最小控制台程序（UTF-8 无 BOM、LF）：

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
  窗口自动启动；两者同时存在视为“多个入口”，直接报错。
- **`exe` 拒绝程序类型 1000**（易模块）：模块工程请用 `ec` 或 `epk`。
- **`epk`**：任何程序类型只要存在 `_启动子程序` 都能打包。
- 入口错误带 `ENTRY_NOT_FOUND` / `ENTRY_AMBIGUOUS` 稳定 code 与
  “修复：”最小示例；`--json` 的 `diagnostics[].code` 同值。

## 编译模式（`exe`）

| 模式 | 行为 |
|---|---|
| 默认 / `--dynamic` | 运行期从安装目录加载 `.fne`，不打包 |
| `--independent` | 编译期内嵌 `.fne`，启动时原子释放再加载 |
| `--static` | 静态链接；每个声明库必须有 `<短名>_static.lib` |

- 缺库、GUID/版本/SHA 不符、静态库缺失都会直接报错，不会警告后继续或
  自动回退到动态编译。
- `--debug-build`：统一出可运行 CUI exe，错误接管、不弹模态框。
- `--json`：stdout 只输出一个 JSON 对象（`exe` 为 `ecxx-cli/1`，
  `check` 为 `ecxx-check/1`），先判断 `ok` / `exit_code`。

## 从源码构建

仅 Windows；编译器本体用 i686 MinGW-w64 g++ 14.2（C++20）。默认探测
`D:\soft\mingw32\bin\g++.exe`，也可通过 `ECXX_GXX` 指定：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build-release.ps1   # 瘦身发布版
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build-ecxx-gui.ps1  # 拖放 GUI
```

- `build.ps1 -Clean` 清理重建；`-Slim` 生成不含自测的发布瘦身版。
- 自测：`ecxx --self-test`（默认快速集）与 `--self-test --full`（全量）。
- 性能基线：`scripts/bench.ps1`。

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
| -1 | 调试运行错误（显示 `EXIT -1`/`0xFFFFFFFF`） |

机器调用请结合 stderr 的 `code`（如 `STATIC_LIB_MISSING`、
`MODULE_NOT_FOUND`、`LNK1104`）或 `--json` 的 `diagnostics[].code` 区分。

## 自动化与安全

- **不要裸跑生成的 exe/EPK 产物**：缺模块或运行期错误可能弹模态框并永久
  阻塞。优先 `ecxx test proj`。
- 已有 exe 用发布包内的 `run-exe-timeout.ps1`：

  ```powershell
  powershell -File run-exe-timeout.ps1 -Exe out.exe -TimeoutSec 8 -OutputEncoding auto
  ```

  或编译 `ecxx exe --debug-build`（错误接管、不弹窗）。
- **输出编码**：stdout/stderr 均为 UTF-8（无 BOM）。中文 Windows 上不要
  按 GBK 解码；用 Python/PowerShell 中继时设 `PYTHONIOENCODING=utf-8`。

## 目录结构

```text
src/          编译器源码（common/container/model/ast/codec/text/window/writer/codegen/link/libmeta/cli）
scripts/      构建、自测、基准、发布脚本
tools/
  ecxx-gui/   拖放式图形小工具源码
tests/        自测与差异测试用例
bin/          已编译好的 Windows 程序
```

## 许可证

[MIT](LICENSE)
