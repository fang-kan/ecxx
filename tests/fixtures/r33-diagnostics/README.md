# `r33-diagnostics`：check/exe 消费者诊断口径（C33-2）

二进制黄金夹具：消费者 `.e` + 声明模块 `r33_mod.ec`。模块路径写的是
basename（`r33_mod.ec`），由 `exe`/`check` 按 `.e` 同目录解析，不含
外部绝对路径。`src/` 是可复现的文本工程；二进制用 `generate.ps1` 重生成。

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tests\fixtures\r33-diagnostics\generate.ps1
```

## ECL 黄金摘要

黄金标准 `D:\e\ecl\ecl.exe` 1.2.5.7（`-epath D:\e\e59pj.exe`）。
ECL 在“检查重复名称 / 名称连接”阶段只报**第一个**错误，所以下表的 ECL
列是首错码，不是计数；ecxx 按全量诊断逐条报告，check/exe 必须同码同量。

| 夹具 | 场景 | ECL | check | exe |
|---|---|---|---|---|
| `consd.e` | 局部 `b, 基`（模块类）+ 悬空 `[成员:15AAAAAA]`（写+读） | 10008 | rc=1，2×`ECL_10008` | rc=3，2×`ECL_10008` |
| `consm.e` | 本地派生 `子2 继承 基` + 悬空 `[成员:15E00001]`（写+读） | 10008 | rc=1，2×`ECL_10008` | rc=3，2×`ECL_10008` |
| `cons_bare.e` | 派生类方法内裸名 `n`（模块类程序集变量） | 10006 | rc=1，1×`ECL_10006` | rc=3，1×`ECL_10006` |
| `cons_orig.e` | `[成员:15010001]`（模块 `.ec` 原始成员 TAG） | 10008 | rc=1，2×`ECL_10008` | rc=3，2×`ECL_10008` |
| `dup.e` | 两个同名 `.子程序 同名` | 10128 | rc=1，1×`ECL_10128` | rc=3，1×`ECL_10128` |
| `dupg.e` | 两个同名 `.全局变量 g` | 10134 | rc=1，1×`ECL_10134` | rc=3，1×`ECL_10134` |

说明：

- 悬空成员 TAG 的 P2 判定：成员 TAG 属 `0x15/0x35` 空间、未在任何声明表
  登记，且接收者类型码解析到 `0x49` 类程序集 → ECL 10008（引号内空名）。
  `ExprKind::Member.u32a == 0` 的老产物、导入模块方法/引用仍保守跳过。
- 重复声明按 C40-1 细分已取证的 ECL 码：子程序/方法 → `ECL_10128`、
  全局变量 → `ECL_10134`、DLL 命令 → `ECL_10131`（b18 §缺陷 4）；参数/局部、
  类型、常量、程序集、跨作用域同名等没有 ECL 码证据，保持
  `DECL_DUPLICATE`（CLAUDE.md 第 0 条）。
- 回归门禁：`tests/fixtures/r19-tag-collision/*.e` check/exe 5/5 rc=0；
  C25-4 协变/模块方法负例保持 0 error；`test2/*.e` check 13/13 rc=0。
