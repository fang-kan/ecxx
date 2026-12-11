# b109_d02_dll_struct_ref

场景：DLL 结构参考参数：GetLocalTime 写入 SYSTEMTIME，短整数/整数返回。

期望 stdout（ecxx 与 ECL 逐字节相同；`
` 为换行）：

```text
D|真|真|真|真
L|真|真
```

读取固定字段范围，不比较具体时间；GetSystemDefaultLangID 短整数 >0、GetACP 整数 >0。
