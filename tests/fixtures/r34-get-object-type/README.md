# `r34-get-object-type`：数据型属性项 flags + 模块私有 0x05 全局（C34-1）

黄金标准：`D:\e\ecl\ecl.exe` 1.2.5.7(beta)，静态编译 + 保留 OBJ。
`src/` 是可复现的文本工程；`.e`/`modd.ec`/`golden/` 是已提交的黄金输入/输出。
`.e` 与 `modd.ec` 由 `generate.ps1` 重生成（模块记录含 .ec 大小/时间，必须同批生成）。

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tests\fixtures\r34-get-object-type\generate.ps1
```

## 探针

| 目录/文件 | 内容 |
|---|---|
| `src/p1-normal` | 局部 `v, 变体型` / `o, 对象`：`取对象类型` 两行（无属性类型回归）。 |
| `src/p2-props` | `.支持库 eDB`，局部 `数据库连接` / `记录集`：`取对象类型` 两行。 |
| `src/mod` | 模块工程：私有 `全局变量 gv, 变体型` + 公开 `取全局类型()`。 |
| `src/consd` | 消费者：声明模块 `modd.ec`，`_启动子程序` 打印模块启动与公开方法结果。 |

## ECL 黄金命令

```bash
D:/e/ecl/ecl.exe make <abs>.e <abs>.exe -epath "D:/e/e59pj.exe" \
    -s -nologo -utf8 -e_retain_intermediate_files yes
```

ECL `make` 成功退出码为 1（失败为负数）。
`golden/*.run.out` 为 ECL 产物 stdout 原文（CRLF，`xxd` 对齐）：

| 文件 | 内容 |
|---|---|
| `golden/p1-normal.run.out` | `变体型\r\n对象\r\n` |
| `golden/p2-props.run.out` | `数据库连接\r\n记录集\r\n` |
| `golden/consd.run.out` | `变体型\r\n变体型\r\n` |

## OBJ 摘要（ECL）

`golden/p2-props.ecl.typeinfos.bin`（2968B = 53×56）与
`golden/p2-props.ecl.typeinfos_extra.bin`（581B）是从 ECL 保留 OBJ 的
`.rdata` 节原样截取的，ecxx 的 `app.obj` 必须逐字节相同。

- p2-props：`typeinfos_extra` 重定位 `0xB28/0xB2C`（条目 51 名字/egName）、
  `0xB50`（条目 51 `+0x28` 属性表）、`0xB60/0xB64`（条目 52）、`0xB88`
  （条目 52 `+0x28`）。每个 20B 属性项的 `+0x0C` =
  `ud_type | (state<<16)`（如 `0x000003E9`、`0x000403ED`）。
- consd.e：`typeinfos` 51×56；`typeinfos_extra` 15B（`变体型\0Variant\0`）；
  重定位 `0xA80/0xA84`（条目 48 的 `+0/+4` → `typeinfos_extra`），证明
  模块私有 `0x05` 全局已入消费者类型表。

## 门禁

- p1/p2 运行 stdout 与 ECL `cmp 0`；consd 输出 `变体型`×2。
- p2 `typeinfos` / `typeinfos_extra` 与 ECL 逐字节相同。
- 不回归：`tests/fixtures/r19-tag-collision` 5/5、`test2` 13/13。
