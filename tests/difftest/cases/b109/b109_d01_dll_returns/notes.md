# b109_d01_dll_returns

场景：DLL 返回：整数/文本/短整数/逻辑/无返回值，文本缓冲与逻辑返回作为表达式。

期望 stdout（ecxx 与 ECL 逐字节相同；`
` 为换行）：

```text
A|936|HELLO|真
B|假|假
C|真
```

GetACP=936；lstrcpynA 写局部文本缓冲返回 “HELLO”（不要用 owned 临时作缓冲，ECL 会读到已释放串）；GetSystemDefaultLangID 返回短整数 >0；CloseHandle 逻辑返回直接用于 到文本 输出 “假”，本批修复了 ecxx 此前输出 “0” 的差异。Sleep 无返回。
