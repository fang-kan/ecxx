# 自测夹具（tests/fixtures）

本目录是 `ecxx --self-test` 的输入。**除明确标注“二进制黄金”的少量文件外，
其余都是 UTF-8 文本工程**（`配置.config.json` + `代码/*.txt` + `窗口/*.form.json`），
测试自己调用 `t2e` / `e2t` / `ec` / `epk`，不要提交这些工程的中间 `.e`。

- 修改夹具等同于修改回归基线：先确认对应测试的断言，再改内容。
- **请勿删除本目录下任何夹具**；缺失会让默认自测在首个缺件处直接 FAIL
  （`self_test` 是 stop-on-first）。
- 不要硬编码外部样本路径（如 `C:\Users\danlu\...`）；所有生成命令都相对仓库根。

## 文本工程夹具

| 目录 | 覆盖用例（默认档） | 用途 |
|---|---|---|
| `r17/minmod` | `emit.e_to_ec` | 最小模块工程：公开方法 `加法`，无启动方法；验证 `.e → .ec` 段布局。 |
| `r17/console` | `emit.reject_non_module` | 程序类型 1；`ecxx ec` 必须以 rc=3 报“需要易模块工程”。 |
| `r19-e2t-font` | `emit.r19_e2t_font_element_name` | 字体元素成员 6/7 → `f.字体大小` / `f.字体名称`，且 e2t→t2e 字节回环。 |
| `r19-font-bad` | `cli.r19_font_member_not_found` | 负例：`f.字体尺寸` 必须 `BIND_NOT_FOUND`、`not_found=1`。 |
| `r19-wfont` | `cli.r19_wfont_property_chain_check`（`--full` 另含运行） | `按钮1.字体.字体大小/字体名称` 属性链；运行输出 GBK `12\|宋体`。 |
| `r21-menu` | `emit.r21_e2t_menu_property_name` | 菜单属性 TAG 1..4 → `菜单1.标题/选中/禁止/可视`；严格回环 cmp 0。 |
| `r21-menu-nameless` | `emit.r21_e2t_menu_property_negative` | 菜单名为空：e2t 必须保留 `[成员:00000004]`，不得输出 `.可视`。 |
| `r21-menu-dup` | `emit.r21_e2t_menu_property_negative`、`emit.r21_e2t_menu_dup_roundtrip` | 两个同名菜单：接收者输出 `[TAG:26010001]`，四个成员 TAG 回填 `type=0x00010003`。 |
| `linux-min/base` | `codegen.linux_elf_min`、`linux_elf_scope_reject`、`linux_elf_mode_reject` | 程序类型 10000 的最小 Linux ELF32；模板 sha 黄金。 |
| `linux-min/window` | `codegen.linux_elf_scope_reject` | 含窗口资源；Linux 目标必须报“不支持窗口”。 |
| `linux-min/extra-lib` | `codegen.linux_elf_scope_reject` | 支持库含 `eDB`；Linux 目标必须报“额外支持库”。 |
| `t2e-module-record` | `emit.t2e_module_records`（`--full` 另含运行） | 0x0C/0x0F 模块记录字段；声明 `.ec` 由测试临时生成并放入工程。 |
| `r19-t2e-warn` | `emit.r19_t2e_module_warning_suppressed` | 导入模块类后 t2e 的三条解析期噪音必须回收。 |
| `r19-t2e-warn-nomod` | `emit.r19_t2e_module_warning_negative` | 同一代码不导入模块：告警与 `BIND_RECEIVER_UNKNOWN` 必须保留。 |
| `b26-copy-epk-const` | `codegen.r26_copy_epk_const_date`（`--full`） | 日期字面量 `复制易包常量`；运行 stdout 必须精确 `-2147483645\r\n2020\r\n3\r\n`。 |
| `w26b2/test1` | `emit.windows_t2e`（`--full`） | 外部 `test1.e` 经 `e2t` 生成的文本工程：1 窗口 1 控件；ECL 静态编译须成功。 |
| `w26b2/test5` | `emit.windows_t2e`、`codegen.w24a2_*`、`codegen.win_strict_event_hard_error`（`--full`） | 最小窗口工程：1 窗口 0 控件、`_窗口1_创建完毕`。启动方法放在 `程序集9`，使测试追加的 `程序集6` 启动方法（按文件名排序在前）成为 codegen 根；ECL 静态编译须成功。 |
| `r15-window-no-startup` | `codegen.r15_window_close_exit0{,_independent,_debug}` | 无显式 `_启动子程序` 的窗口工程；必须合成启动并关闭 exit 0。 |
| `r15-window-globals` | `codegen.r15_synthetic_startup_globals`、`codegen.r15_window_globals_debug_close` | 全局类对象/类元素数组 + 定长/动态数组；标记序列必须 `CCCW3,0,2DDD`。 |
| `r17/messagebox` | `codegen.r15_message_box_close` | 无窗口、程序类型 0；启动弹信息框，PE 子系统必须为 WINDOWS(2)。 |
| `class-visibility/priv` | `cli.class_visibility_10123` | 类程序集私有方法 `取值` 被外部程序集 `c.取值()` 调用：文本 check / `.e` check 必须 `ECL_10123` 且文案完整，`exe` 失败无产物。 |
| `class-visibility/ok` | `cli.class_visibility_10123` | 同类内部调用私有方法 + 外部调用 `公开` 方法：不得误报 10123。 |
| `class-visibility/norecv` | `cli.class_visibility_10123` | 跨程序集**无接收者**调用私有类方法：ECL 报 10002（不是 10123），ecxx 必须一致。 |
| `b106-module-dup` | `emit.b106_*`（含 `b106_imported_dup_dll_10131`）、`codegen.b106_imported_dup_method_first`（`--full`） | 模块导入重复声明独立门禁。含二进制 `.ec`：由 `generate.ps1` 从 `src/` 合法模块生成后再对第二个声明名等长 patch（ECL/ecxx 都拒绝直接写重复模块）；重建会重算容器段校验和。`mod_dup_dll.ec` 为两个同名公开 `.DLL命令`。 |
| `b106-prune-libs` | `codegen.b106_independent_eager_module_libs`（`--full`） | 独立编译必须 eager 导入模块方法体：私有死方法 `dead()` 引用 `rocket_support`，消费者只调 `pub()`，产物 RT_RCDATA 仍须含该库；对照模块不含。含二进制 `.ec`，见该目录 `README.md` 与 `generate.ps1`。 |
| `b107-member-position` | `emit.b107_member_position_const_lt_one` | `插入成员`/`删除成员` 常量位置 <1 在 bind/check 即报 ECL 10088/10089（`ins_pos0`/`del_pos0`/`ins_expr`），`check` rc=1、`exe` rc=3 且无产物。 |

常规检查（示例）：

```powershell
build\ecxx.exe t2e tests\fixtures\r19-wfont tmp\wfont.e
build\ecxx.exe check tests\fixtures\r21-menu --json
```

## 二进制黄金夹具

以下文件必须提交二进制，因为测试直接 `check` / `exe` 该 `.e`；同目录同时保留
可复现的 `src/` 文本工程。

### `r19-tag-collision/`（二进制黄金，含生成脚本）

5 个消费者 `.e` + 5 个声明 `.ec`，覆盖非 IDE 全符号 TAG 碰撞：

| `.e` | 期望 stdout | 说明 |
|---|---|---|
| `const_collision.e` | `57` | 模块启动打印 5，消费者打印自己的常量 7。 |
| `type_collision.e` | `597` | 模块类型成员 5/9，消费者 `消费者类型` 打印 7。 |
| `global_collision.e` | `50` | 消费者程序集变量初值 0，模块打印 5。 |
| `dll_collision.e` | `PID\|tick` | 模块 `GetCurrentProcessId` 与消费者 `GetTickCount` 同 TAG，两值必须不同。 |
| `method_collision.e` | `10` | 消费者 `测试()` 返回 10；模块同 TAG 方法返回 99。 |

`coll_const.ec` 还被 `codegen.r20_check_consumer_duplicate_kept` 直接复制使用。
`.e` 的 0x0C 模块记录含声明 `.ec` 的文件大小/时间，**`.ec` 与 `.e` 必须同批生成**；
换 ecxx 版本后整体重生成，不要只替换其中一个。生成脚本：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tests\fixtures\r19-tag-collision\generate.ps1
```

脚本只使用仓库内 `src/` 与 `build\ecxx.exe`，临时文件写到 `tmp\r30-fixtures-tag-collision`，
不依赖外部样本。

### `r9-component/p4_chain.e`（二进制黄金）

固化了 `f_local().关闭()` 链式接收者形态；`check` 必须 rc=1 且输出
`ECL_CHAIN_RECEIVER` / `链式接收者`，且不得误报 `ECL_10029`。源文本在
`r9-component/src/p4_chain/`。重生成：

```powershell
build\ecxx.exe t2e tests\fixtures\r9-component\src\p4_chain tests\fixtures\r9-component\p4_chain.e
```

### `t2e-self-chain/`（t2e 隐式 self 链回归）

自由子程序返回值作成员调用接收者（`造节点 (节点).取文本 ()`）必须按 ECL
提升为隐式 self 链 `38 FE FF 00 05 3A 21 … 01 37`。`project/` 是文本工程，
`golden/1.e` 是官方 IDE 重建的黄金（只读快照）。测试 `t2e_free_sub_self_chain`
比对 t2e 产物 `测链` 的 seg5：与黄金等长，且所有差异只落在 4 字节 TAG 的
低字节（去掉 TAG 后结构一致）。

### `t2e-group-tree/golden/sample4.e`（二进制黄金）

官方只读样本 `样本4.e`（1870B）的副本：0x0E 两级分组 `a`(id=1,parent=0) /
`b`(id=2,parent=1)，即 `a/b`。测试 `t50_group_tree_roundtrip`：`e2t` 必须
输出 `代码/a/程序集1.static.e.txt` 与 `代码/a/b/程序集2.static.e.txt`
（不得平铺到 `代码/b`），再 `t2e` 读回单级组名 `a`/`b`、`b.parent=a.id`、
根程序集不分组。仅作为输入读取，不修改。

### `epk-e0c/consumer.e`（二进制黄金）

IDE 消费者 `.e`，0x0C 记录用相对路径 `c9fix.ec`；测试编译时复制本 `.e`，
并在工作目录放入测试生成的 `c9fix.ec` / `c9fix.epk`，用
`exe --epk-dispatch` 运行，期望 stdout 字节 `D5 E6 7C 35`（`真|5`）。
源文本在 `epk-e0c/src/{mod,cons}/`。重生成：

```powershell
build\ecxx.exe epk tests\fixtures\epk-e0c\src\mod tmp\c9fix.epk
# 上面同时生成 tmp\c9fix.ec；复制 cons 源工程并把 c9fix.ec 放进工程目录后：
build\ecxx.exe t2e tmp\cons tests\fixtures\epk-e0c\consumer.e
```

## 故障排查

- 自测若报 `CreateProcessW failed: 225`，是 Windows Defender 把临时生成的
  exe 误报隔离（`Get-MpThreatDetection` 可见 `Program:Win32/Contebrew.A!ml`），
  与夹具无关；需要在本机把仓库/临时目录加入 Defender 排除项，或临时用
  `ECXX_SELFTEST_FILTER='!<用例名>'` 验证其余用例。
- 文本工程中出现 `*.e.txt`、`*.form.json` 是正常的工程输入；不应出现 `*.e`、
  `*.ec`、`*.etags.json` 等生成物（二进制黄金目录除外）。
