# b109_t04_text_edit

场景：文本：子文本替换（次数/大小写）、文本替换、到大写/小写、删首尾空/删全部空、文本比较。

期望 stdout（ecxx 与 ECL 逐字节相同；`
` 为换行）：

```text
A|HeLlo World|HeLLo World
B|Hello There|HELLO WORLD|abc
C|a b|ab|0|-1
```

子文本替换第 5 参为次数、第 6 参是否区分大小写；文本替换按位置/长度替换 “World” 为 “There”；文本比较相等返回 0，不同返回 -1。
