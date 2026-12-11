# b109_v06_chain_operator_neg

场景：负例：连续赋值运算符写法 a ＝ b ＝ 5。

期望：ecxx 与 ECL 都编译失败（expect.json 断言）。

- ecxx：`ECL_10044`
- ECL：`错误(10044)`

ECL 把 `a ＝ b ＝ 5` 解析为比较 `b ＝ 5`（逻辑型）再赋给整数 a，报 10044；连续赋值只支持命令形式（见 b109_v05）。
