# tricky-module：易模块导入

本目录的消费者工程通过绝对路径引用 `mymod.ec`（由 `ecxx ec` 从
`m01_module_import/modsrc` 生成），因为 difftest 会把工程复制到临时目录，
而 ECL 只按 `.e` 同目录/`D:\e\ecom` 解析模块相对路径，无法找到工程内副本。

**这是本机路径依赖用例**：换仓库路径后需同步修改两个 `配置.config.json` 的
`模块` 绝对路径。当前值（2026-11-22 迁移后）为
`C:/Users/fang/Desktop/code/etc/tests/difftest/cases/tricky-module/mymod.ec`。
`mymod.ec` 的重建命令：

```powershell
build\ecxx.exe ec tests\difftest\cases\tricky-module\m01_module_import\modsrc `
    tests\difftest\cases\tricky-module\mymod.ec
```

模块内容：公开方法 `模块加法/模块文本/用全局/用常量/用DLL`、公开常量
`模块常量=37`、公开全局 `模块全局`、DLL 命令 `取当前进程`、公开类 `类_模`
（`_初始化` 置 100，`取值/加`）。
