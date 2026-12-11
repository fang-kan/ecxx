# t4-member-indexexpr-chain：下标为任意表达式 `a.b [3 － 子程序2 ()].方法1 ().文本`

来源：用户 2026-11-27 再次修改样本（`tmp/t4c-src/`）。官方样本
`.e` 固化为 `golden/1.e`（2,605 字节，sha256
`71056b3d23613d97eb22e486541778563611dd82359399cf61e19b0acccbfbd5`）。

- 源码（`project/代码/程序集1.static.e.txt`）：

  ```
  .子程序 测试, 文本型
  .局部变量 a, 数据类型1
      返回 (a.b [3 － 子程序2 ()].方法1 ().文本)

  .子程序 子程序2, 整数型
      返回 (2)
  ```

- golden seg5：`golden/seg5.bin`，117 字节，sha256
  `491d7a4cc519ea13b4eda3e33e9b489c26602fc68cdd1a02b0f89cf390be0bb9`。
- 官方形态：接收者链的下标是二元运算 + 嵌套调用

  ```
  1D 38 FE FF 00 05 3A 21 <方法1> …
  38 <a> 39 <b> <类型>
  3A 21 <减> 36 <3.0> 21 <子程序2> 36 01 01 37 01
  39 <文本> <类型> 37 01
  ```

测试口径同 `t4-member-call-chain`（等长 + 差异只允许落在 TAG 低字节）。

golden 提取命令：

```
ecxx dump-methods golden/1.e <out_dir>     # out_dir/程序集1__测试__seg5.bin
```

另：`golden/1.e` 的 `ecxx emit-e` 回环必须 `identical=yes`；
`e2t golden/1.e` → `t2e` 的 `测试` seg5 也必须与 `golden/seg5.bin` 同构。
