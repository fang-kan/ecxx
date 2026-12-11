# tricky2-module：模块返回/继承/数组形参

三个消费者的 `配置.config.json` 用**绝对路径**引用各自目录下的 `mod.ec`：difftest 会把
工程复制到临时目录，而 ECL 只在 `.e` 同目录 / `D:\e\ecom` 找 `.ec`，不会查工程目录。
换仓库路径后必须同步修改三个配置里的绝对路径（当前为
`C:/Users/fang/Desktop/code/etc/tests/difftest/cases/tricky2-module/...`，
2026-11-22 迁移后更新）。

`mod.ec` 由 `ecxx ec` 从各用例的 `modsrc/` 生成：

```powershell
build\ecxx.exe ec tests\difftest\cases\tricky2-module\m01_returns\modsrc `
    tests\difftest\cases\tricky2-module\m01_returns\mod.ec
build\ecxx.exe ec tests\difftest\cases\tricky2-module\m02_class_inherit\modsrc `
    tests\difftest\cases\tricky2-module\m02_class_inherit\mod.ec
build\ecxx.exe ec tests\difftest\cases\tricky2-module\m03_array_param\modsrc `
    tests\difftest\cases\tricky2-module\m03_array_param\mod.ec
```

覆盖：模块公开方法返回文本/字节集/公开类对象；模块公开类继承与覆盖；模块数组形参写回。
文本工程无法表达“子程序返回数组”（`.子程序` 没有维数字段），数组返回以形参写回覆盖。
