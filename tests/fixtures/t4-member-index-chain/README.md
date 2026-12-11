# t4-member-index-chain：下标接收者 `a.b [3].方法1 ().文本`

来源：用户 2026-11-27 在上一夹具基础上把 `数据类型1.成员 b` 改为类数组
`.成员 b, 类1, , "3"`（`tmp/t4b-src/`），官方 `测试` seg5 固化。

- 源码（`project/代码/程序集1.static.e.txt`）：

  ```
  .子程序 测试, 文本型
  .局部变量 a, 数据类型1
      返回 (a.b [3].方法1 ().文本)
  ```

- golden：`golden/seg5.bin`，75 字节，sha256
  `996a1b0506f2d30433a65390301e50063e513fa278ed841cbafd6b0766a1dc34`。
- 官方形态：与 t4-member-call-chain 相同，仅接收者链多出常量下标
  `3A 3B 03 00 00 00`：

  ```
  1D 38 FE FF 00 05 3A 21 <方法1> …
  38 <a> 39 <b> <类型> 3A 3B 03 00 00 00 37 01
  39 <文本> <类型> 37 01
  ```

- 说明：此形态 ECL 对无提升的嵌套 `21` 也能编译成功，但 IDE 保存时仍写
  链形态；t2e 以官方链形态为规范输出。

测试口径同 `t4-member-call-chain`（等长 + 差异只允许落在 TAG 低字节）。

golden 提取命令：

```
ecxx dump-methods <官方样本.e> <out_dir>   # out_dir/程序集1__测试__seg5.bin
```
