# ecxx 使用入口（给 AI/自动化）

这是 ecxx：C++ 实现的易语言编译器。输入 `.e` 工程或 ecxx 文本工程，输出 PE32 exe；
同时提供 e2t/t2e 文本互转。不要逆向本目录的 ecxx.exe，先读帮助。

## 先看
- ecxx --help            # 总览（stdout 为 UTF-8，无 BOM）
- ecxx help language     # 文本工程结构、语法、如何查支持库命令
- ecxx help workflow     # 典型工作流
- ecxx help ai           # JSON、超时、安全注意
- ecxx <命令> --help      # 单命令完整参数与示例

## 最短流程（先测后发）
ecxx new proj --type console
ecxx test proj
ecxx exe proj out/proj.exe

## 入口规则
控制台/DLL/`ec`/`epk`：唯一 `_启动子程序`（`启动子程序` 不算入口）。
窗口 exe：`_启动子程序` 或 `_启动窗口` 二选一，并存报错。
非 debug `exe` 拒绝程序类型 1000；`--debug-build` 对 0/1/2/1000 统一出 exe。

## 写代码前查命令（不要猜）
ecxx env --libs
ecxx lib-info <短名> --commands --search <词>
ecxx lib-info <短名> --command <名>

## 调试（写代码时优先）
`ecxx test proj`：先严格 check（失败不运行），通过后一键调试编译+运行，
默认 8s 超时、kill 进程树、捕获 stdout/stderr 并 GBK→UTF-8。
`--out`/`--timeout`/`--json`/`-- 参数`。先测后发：check（可选）→ test → exe。
源码加 `输出调试文本 (“...”)`；临时验证放 `_临时子程序`，并在 `_启动子程序` 显式调用。
只编译：`ecxx exe --debug-build proj out.exe`  # 输出形如 `* ...`，运行错误不弹框
spec `调试输出 (“TXT”, 123, {1,2,3})` 也可用，保留全角引号 / ` | ` / 字节集原生格式。
`--debug-build` 对控制台/窗口/DLL/易模块统一生成 CUI exe；DLL 不产出 DLL。
`ec`/`epk --debug-build <out.ec|.epk>` 也只写 `<out>.exe`（不写 .ec/.epk）。
`--static` 与 `--debug-build` 互斥（rc=2 STATIC_DEBUG_UNSUPPORTED）；静态调试已移除。
发布编译会删除调试命令并清空 `_临时子程序`。
运行报 `tag, offset` 时用 `ecxx debug-lookup <exe> <tag> <offset>` 定位源码。

## 安全
不要裸跑生成的 exe；用 `ecxx test proj`，或同目录
run-exe-timeout.ps1 -TimeoutSec 8 -OutputEncoding auto（临时目录在脚本旁 tmp/probe-run）。

## 编码
ecxx 自身 stdout/stderr/JSON 均为 UTF-8 无 BOM。生成程序的 `标准输出` 是
系统 ANSI（中文 Windows 为 GBK）；`ecxx test` 已自动转 UTF-8。中文 Windows
上用 Python 中继时设 PYTHONIOENCODING=utf-8，或直接执行 ecxx。
