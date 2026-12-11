# t4-member-call-chain：成员调用结果作成员基 `a.b.方法1 ().文本`

来源：用户 2026-11-27 用 ECL IDE 重建的样本（`tmp/t4-src/`，e2t 还原源码），
官方 `测试` seg5 由 `dump-methods` 提取后固化。

- 源码（`project/代码/程序集1.static.e.txt`）：

  ```
  .子程序 测试, 文本型
  .局部变量 a, 数据类型1
      返回 (a.b.方法1 ().文本)
  ```

- golden：`golden/seg5.bin`，69 字节，sha256
  `17a31922cc4b254170d3277edcf73464dd4bcaa521cb70a05328e59eb9110bbc`。
- 官方形态（关键 7 字节）：

  ```
  1D 38 FE FF 00 05 3A   值上下文隐式 self 链基
  21 <方法1> …           内层成员调用（无 36：接收者 a.b 在实参表首位）
  38 <a> 39 <b> <类型> 37 01
  39 <文本> <类型> 37 01
  ```

- 回归价值：修复前 ecxx 发成嵌套 `21`（缺链基），ECL 1.2.5.7 报
  `错误(10040): 未定义错误。`；修复后 ECL 输出“程序代码编译成功”。

测试口径（`test_t2e_member_call_chain`）：t2e 产物的 `测试` seg5 与 golden
等长，差异只允许落在 4 字节 TAG 的低字节（其余 3 字节相同）。

golden 提取命令：

```
ecxx dump-methods <官方样本.e> <out_dir>   # out_dir/程序集1__测试__seg5.bin
```
