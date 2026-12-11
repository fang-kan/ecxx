# difftest 用例（W30-lite 与负向对照）

本目录是 `scripts/difftest.ps1` 的样本源，全部为 UTF-8 文本工程
（`配置.config.json` + `代码/*.txt`，无 BOM），由 `ecxx t2e` 生成 `.e` 后
分别交给 ecxx 与官方 ECL 编译/运行，逐字节比较 stdout 与退出码。

黄金标准仍是 `D:\e\ecl\ecl.exe`（`-epath D:\e\e59pj.exe`）。同一输入双方
行为不同即判 DIFF/ERROR；编译错误探针则要求双方一致拒绝。

## 背景：原 65 个 W30 探针不可恢复

原 `tests/difftest/cases/w30` 的 65 个探针（文档记录 53 运行 + 12 编译错误）
无本机残留、无 git 历史，仅留下 `w30_e05_arg_too_few` 一个名字与统计数字，
**确认不可恢复**。本目录的 15 个探针是 W30-lite 重建集，作为现行门禁；
不要声称恢复了原 65 个。

## 运行方式

```powershell
# 只跑 W30-lite：15 个样本，预期 15 PASS / 0 DIFF / 0 ERROR，exit 0
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/difftest.ps1 `
    -Samples tests/difftest/cases/w30 -Jobs 4

# 现行 -Difftest 门禁：基础 10 + W30-lite 15 + B109 30 = 55 个样本，exit 0
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/difftest.ps1 `
    -Samples tools/harvest/probes,tests/difftest/cases/w30,tests/difftest/cases/b109 -Jobs 4
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test.ps1 -Difftest -SkipBuild

# 负向对照：预期 DIFF、exit 1；不要放进快速子集
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/difftest.ps1 `
    -Samples tests/difftest/cases/01_execname_diff -Jobs 1
```

`test.ps1 -Full` 的快速 difftest 仍只跑 `tools/harvest/probes` 的 10 个基础探针。

### 边界集全量门禁（101 个探针）

`tests/difftest/cases/` 下除 `01_execname_diff`（负对照）外的 23 个批次目录
（`b101c`、`b109`、`tricky-*`、`tricky2-*`、`w30`）共 100 个探针，加上负对照
`01_execname_diff` 共 101 个。运行方式是把这 24 个目录一并交给 `-Samples`
（批次目录会被自动展开为其直接子探针）：

```powershell
# 边界集全量：预期 PASS 100 / DIFF 1（01_execname_diff 负对照）/ ERROR 0
# 退出码 1 是负对照 DIFF 造成的，属预期
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/difftest.ps1 -Jobs 4 `
    -Samples tests/difftest/cases/b101c,tests/difftest/cases/b109,tests/difftest/cases/tricky-array,tests/difftest/cases/tricky-bytes,tests/difftest/cases/tricky-class,tests/difftest/cases/tricky-dll,tests/difftest/cases/tricky-err,tests/difftest/cases/tricky-flow,tests/difftest/cases/tricky-module,tests/difftest/cases/tricky-num,tests/difftest/cases/tricky-obj,tests/difftest/cases/tricky-sub,tests/difftest/cases/tricky-text,tests/difftest/cases/tricky2-arr,tests/difftest/cases/tricky2-class,tests/difftest/cases/tricky2-dll,tests/difftest/cases/tricky2-enc,tests/difftest/cases/tricky2-err,tests/difftest/cases/tricky2-module,tests/difftest/cases/tricky2-obj,tests/difftest/cases/tricky2-opt,tests/difftest/cases/tricky2-ref,tests/difftest/cases/w30,tests/difftest/cases/01_execname_diff
```

严格可见性（同工程/跨程序集类成员只能经公开方法访问，见 `CLAUDE.md` 验收口径）
落地后，原从类外直读写类成员的 4 个探针已改为公开访问方法：
`tricky-array/a04_member_array`、`tricky-class/c03_member_array`、
`tricky2-class/c02_return_member_array`、`w30/w30_p08_module_local_class`。

## 比较机制

1. 文本工程先 `ecxx t2e` 生成 `.e`（t2e 容错，rc=0；解析告警不等于编译通过）。
2. `ecxx exe` 与 `ECL make` 分别编译；成功后各运行一次，比较 stdout 原始字节
   与退出码。
3. 目录内有 `expect.json` 且 `result=compile_error` 时，要求 **ecxx 与 ECL
   都编译失败**（无产物、非成功退出码），并按 `ecxx_contains` /
   `ecl_contains` 断言诊断子串。双方一致拒绝才 PASS。

实测：编译错误样本 ecxx 编译退出码为 3，ECL 为 -5（两者都无产物）；
ECL 成功编译的退出码为 0 或 1。`scripts/difftest.ps1` 的既有逻辑已支持上述
两种路径，本目录未修改脚本行为。

## 探针清单

### 编译错误（7 个，均带 `expect.json`）

| 探针 | 场景 | ecxx 诊断 | ECL 诊断 |
|---|---|---|---|
| `w30_e05_arg_too_few` | 必填 3 参只传 2 参 | `ECL_10042` | `错误(10042)` |
| `w30_e06_arg_type_mismatch` | 文本实参传给整数形参 | `ECL_10044` | `错误(10044)` |
| `w30_e07_arg_array_scalar` | 标量实参传给数组形参 | `ECL_10044` | `错误(10044)` |
| `w30_e09_undefined_method` | 调用未定义子程序 | `BIND_NOT_FOUND` | `错误(37)` |
| `w30_e10_undefined_variable` | 引用未定义变量 | `BIND_NOT_FOUND` | `错误(30)` |
| `w30_e11_dup_decl` | 同程序集重复声明同名子程序 | `ECL_10128` | `错误(10128)` |
| `w30_e12_module_missing` | 未声明模块且类类型未定义 | `BIND_RECEIVER_UNKNOWN` | `错误(33)` |

说明：

- `w30_e11_dup_decl`：C40-1 已把重复子程序映射到 `ECL_10128`（ECL 实测
  10128/10134；DLL 命令 10131）；其余无 ECL 证据的重复声明仍用
  `DECL_DUPLICATE`。
- `w30_e12_module_missing`：t2e 对缺失模块/未解析类型保持容错（rc=0），
  只有 `check`/`exe` 才拒绝；这正体现“t2e 容错不等于编译容错”。

### 正向运行（8 个）

| 探针 | 场景 | 双方 stdout（逐字节相同） |
|---|---|---|
| `w30_p01_arith` | 整数/双精度算术、优先级、整除、取模、取绝对值 | `9\|3\|1\|11\|9\r\n` |
| `w30_p02_control` | 判断循环 + 如果/否则 + 计次循环 | `9\|6\r\n` |
| `w30_p03_text` | 文本连接、取文本长度、取文本中间 | `ecxx-w30\|8\|bcd\r\n` |
| `w30_p04_array` | 定长数组、动态数组加入成员、取数组成员数 | `30\|4\|7\r\n` |
| `w30_p05_subroutine` | 两整数形参的用户子程序调用 | `42\r\n` |
| `w30_p06_ref_non_lvalue` | 参考参数传非左值（`加十 (5)`） | `15\r\n` |
| `w30_p07_ref_lvalue` | 参考参数传左值并写回（`v = 7` → 17） | `17\r\n` |
| `w30_p08_module_local_class` | 未声明任何模块，但类在本工程内定义 | `42\r\n` |

重要事实：**ECL 接受标量参考参数传非左值**（自行分配临时槽），因此
`w30_p06_ref_non_lvalue` 是正向探针而不是错误探针；ecxx 行为与 ECL 一致。
`w30_p08_module_local_class` 是“模块声明缺失”的正例：配置 `"模块": []`，
类由工程内 `计数器.class.e.txt` 定义，双方均编译并运行；
`w30_e12_module_missing` 是同一主题的负例。类成员 `值` 按严格可见性经公开方法
`置_值` 写入、`取数` 读取，不再从类外直写 `c.值`。

### B109 高频构造集（30 个，2026-11-30）

`b109/` 下 30 个探针覆盖：日期/长整数/小数/双精度；位运算与逻辑短路；
字节集与文本命令；数组（含多维、结构元素、类元素）；结构嵌套/结构形参；
类继承/构造析构/类数组；模块常量·全局·公开类；DLL 返回与结构参考；
参考参数与可空形参；变体型元素命令/整体赋值/连续赋值。含 2 个编译错误负例。
逐探针场景、期望输出与未取证项见 `b109/README.md`。

本批修复了 `到文本 (DLL逻辑型返回)` 的静态类型（ecxx 曾输出 `0`，ECL 为
`假`），见 `b109/README.md` 的 B109-1。

## 负向对照 `01_execname_diff`

单工程输出 `取执行文件名 ()`。两个产物文件名分别为
`01_execname_diff.ecxx.exe` 与 `01_execname_diff.ecl.exe`，stdout 必然不同：

```text
01_execname_diff  DIFF  stdout 不同 @19 (ecxx=27B ecl=26B)
ecxx stdout: 01_execname_diff.ecxx.exe\r\n
ecl  stdout: 01_execname_diff.ecl.exe\r\n
exit 1   # 符合预期
```

它只用于证明 difftest 能发现真实差异，不进入 `-Full` 快速子集或
`test.ps1 -Difftest` 的样本集。

## 新增探针约定

- 每个探针一个目录，必须含 `配置.config.json`（`程序类型` 为 1）与
  `代码/*.txt`；不要提交生成的 `.e`/`.exe`/`.etags.json`。
- 编译错误探针加 `expect.json`：
  `{"result":"compile_error","ecxx_contains":["..."],"ecl_contains":["..."]}`。
- 先手工确认 ECL 的真实行为（`ecl.exe make ...`，记录 rc/stdout），再写期望；
  不得把猜测或 ecxx 的内部码当作 ECL 黄金。
- 单点改动只跑目标探针；批次/里程碑再跑 55 个 `-Difftest` 门禁与 101 个边界集全量门禁
  （见“运行方式”）。
- 类成员按严格可见性只能经**公开方法**访问；新增/修改探针时不得从类外
  直接读写类成员（结构体/自定义类型的成员访问不受限）。
