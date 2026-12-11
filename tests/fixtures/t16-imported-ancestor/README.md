# `t16-imported-ancestor`：消费者导入坏 `.ec` 的 10006/10008

ECL 在导入模块时对**模块方法体**做名称连接：`派生` 类方法引用 `基` 的程序集
变量（裸名或显式成员）会让消费者在“正在进行名称连接...”阶段失败，即使消费者
从不调用该方法。ecxx 的消费者（`check`/`exe`）必须同样拒绝（T16）。

黄金标准 `D:\e\ecl\ecl.exe` 1.2.5.7（`-epath D:\e\e59pj.exe`）；证据见
`docs/reference/b100r7-ec-inherited-member.md` 与 `tmp/b100r7/evidence/`。

| 夹具 | 模块内容 | ECL 消费者 | check | exe |
|---|---|---|---|---|
| `cons_bare_ancestor.e` + `r7_mod.ec` | `派生.读祖` 裸名 `n`（`基` 的程序集变量） | rc=-5，`错误(10006)` | rc=1，1×`ECL_10006` | rc=3，无产物 |
| `cons_explicit_ancestor.e` + `m5.ec` | `派生.读祖` 显式成员 `d.n`（`d, 派生`） | rc=-5，`错误(10008)` | rc=1，1×`ECL_10008` | rc=3，无产物 |
| `cons_legal.e` + `ecxx_v3_call_inherited_method.ec` | `派生.读祖` 调用继承方法 `读n ()` | rc=1（接受） | rc=0 | rc=0 |

二进制由 T14/R7 的 `tmp/b100r7/` 产物原样复制（`.ec` 与消费者 `.e` 同批生成，
0x0C 记录中的大小一致；文件时间不同只会触发“修改时间与记录不符”的提示）。
`cons_bare_ancestor.e` / `cons_explicit_ancestor.e` 只用 `_启动子程序 返回 (0)`，
不调用坏方法，用来证明 ECL 在导入阶段就报错。
