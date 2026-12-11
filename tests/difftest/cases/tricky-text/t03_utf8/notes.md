期望：文本与 UTF-8 字节集互转。
A “中文” UTF-8 = E4 B8 AD E6 96 87（6 字节）。
C 合法 UTF-8 E4 B8 AD → “中”（GBK 2 字节）。
D 前导 NUL 与非法/不完整序列的处理（docs/reference/b23 结论：遇到非法即停止）。
E 空文本与单字节 ASCII。
