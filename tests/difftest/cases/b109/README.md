# b109：ECL 对拍扩充（30 个高频构造探针）

2026-11-30。黄金标准：`D:\e\ecl\ecl.exe` 1.2.5.7
（`make <in> -epath D:\e\e59pj.exe -nologo`）。全部为 UTF-8 无 BOM 文本工程，
`ecxx t2e` → `.e` 后分别交给 ecxx 与 ECL 编译/运行，逐字节比较 stdout 与退出码。

## 运行

```powershell
# 本批：30 个探针，预期 PASS 30 / DIFF 0 / ERROR 0，exit 0
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/difftest.ps1 `
    -Samples tests/difftest/cases/b109 -Jobs 4

# 并入现行门禁（基础 10 + W30-lite 15 + b109 30 = 55）
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test.ps1 -Difftest -SkipBuild
```

单点修改时只跑目标探针；批次结束再跑全量。

## 结果（2026-11-30 实测）

`PASS 30 / DIFF 0 / ERROR 0`（28 个运行探针 + 2 个编译错误探针）。

| 类别 | 探针 | 结果 |
|---|---|---|
| 日期/数值 | `n01_date`、`n02_longint`、`n03_decimal`、`n04_double` | PASS |
| 位/逻辑 | `n05_bitwise`、`n06_logic` | PASS |
| 字节集 | `t01_bytes_data`、`t02_bytes_convert` | PASS |
| 文本 | `t03_text_len_mid`、`t04_text_edit` | PASS |
| 数组 | `a01_array_ops`、`a02_array_multidim`、`a03_array_struct_class` | PASS |
| 结构 | `s01_struct_nested`、`s02_struct_byval_return` | PASS |
| 类 | `k01_inherit_override`、`k02_ctor_dtor_order`、`k03_class_array` | PASS |
| 模块 | `m01_module_export` | PASS |
| DLL | `d01_dll_returns`、`d02_dll_struct_ref` | PASS |
| 参考/可空 | `r01_ref_all`、`r02_nullable_param` | PASS |
| 变体型 | `v01_variant_array`、`v02_variant_param`、`v03_variant_copy`、`v05_chain_assign`、`v07_variant_types` | PASS |
| 编译错误 | `v04_variant_bad_assign`、`v06_chain_operator_neg` | PASS（双方拒绝） |

每个探针目录的 `notes.md` 记录期望 stdout 与语义说明。

## 发现并修复的差异

### B109-1 `到文本 (DLL 逻辑型返回)` 输出 “0” 而非 “假”

- 现象：`.DLL命令 关闭句柄, 逻辑型, "kernel32.dll", "CloseHandle"` 时，
  `到文本 (关闭句柄 (1 ＝ 1))` ecxx 输出 `0`，ECL 输出 `假`；先把返回值赋给
  `逻辑型` 局部再 `到文本` 则双方都是 `假`。
- 根因：DLL 逻辑型（`0x80000002`）在 `DllReturnKind` 中与整数共用 `Int`，
  codegen 表达式静态类型被置为 `ValueType::Int`，`到文本` 按整数格式化。
- 修复：
  - `src/codegen/method_codegen_expr.cpp:1993`：DLL 表达式类型为
    `DllReturnKind::Int` 且 `decl->ret_type == 0x80000002` 时改用
    `ValueType::Bool`。
  - `src/codegen/method_codegen_calls.cpp:2163`：`emit_dll_call` 的
    `result_type` 出参同样按 `dll->ret_type` 返回 `Bool`（ABI 不变，仍 4B）。
- 回归：`b109_d01_dll_returns`（ECL 实测 `B|假|假`）。修复前该探针 DIFF。
- 附带事实：DLL 文本返回不要以 owned 临时（`取空白文本(n)`）作缓冲；
  ECL 在调用后释放临时再深拷贝返回值，会输出已释放内存内容（本批实测
  `A|936|A|936|`）。探针改用局部文本缓冲，双方一致。

## 已确认的 ECL 语义（不是缺陷）

- `且`/`或` **短路**（`n06_logic`：左侧定值时右侧 `标()` 不执行）。
- 普通（非 `参考`）**结构形参的写入会回写调用方**（`s02`：`改参(p)` 后
  `p.x = 200`）；与 C 的按值直觉不同，ecxx 与 ECL 一致。
- `变体型` 不能整体赋整数/文本（`v04`，10044）；连续赋值运算符
  `a ＝ b ＝ 5` 被解析成比较并报 10044（`v06`）；连续赋值只支持命令形式
  `连续赋值 (值, 变量…)`（`v05`）。
- `变体型.复制` 在 ECL 中按成员命令名解析为“找不到指定的对象成员命令名称
  ‘复制’”（错误 36），ecxx 同码；本批未把该写法作为正向覆盖。
- 省略“可空”形参取类型默认值（整数 0、文本空、双精度 0.0），`r02`。
- 模块公开常量、全局变量、公开类经 `.ec` 导入后的消费路径（`m01`）。

## 未取证 / 限制

- **[未取证] DLL 返回 小数型/双精度小数型**：
  - 系统 stdcall 浮点返回函数稀缺；唯一可用的 `oleaut32.VarR8Round`
    （双精度返回）在 ECL 静态产物与 ecxx 产物中**同样运行期崩溃**
    （0xC0000005，无 stdout），无法作为可比较探针。
  - `msvcrt @sqrt/@sin` 路线在 ECL 静态链接阶段与 `nafxcw/libcmt`
    冲突（LNK2005 operator new/delete/_exit 等），ECL 无法产出 exe。
  - 结论：本机无稳定可对拍的 DLL 浮点返回样本；ecxx 对
    `DllReturnKind::Double/Float` 的发射代码未由本批覆盖，保留原风险。
- **[ECL 缺陷]** 双精度返回 DLL 命令的 ECL 静态运行期崩溃见上，未复刻。
- 模块探针的 `.ec` 是二进制，由 `ecxx ec` 从 `modsrc/` 生成；修改
  `modsrc` 后必须重新生成（命令见下）。消费者配置用绝对路径，迁移仓库
  路径后需同步更新。
- 结构“按值传参”的实际语义是参考写回（见上），探针名称沿用任务书
  用词，但断言以 ECL 实测为准。

## 模块 `.ec` 重建

```powershell
build\ecxx.exe ec tests\difftest\cases\b109\b109_m01_module_export\modsrc `
    tests\difftest\cases\b109\b109_m01_module_export\mod.ec
```

生成时会输出一条“公开程序集无法解析类 TAG”告警（既有模块探针同样如此），
不影响 ECL/ecxx 消费。
