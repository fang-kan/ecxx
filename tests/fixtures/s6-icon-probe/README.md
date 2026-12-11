# s6-icon-probe — 文本工程自定义 `图标.ico`

S6a-6e 固定样本。程序类型 1（控制台），仅 krnln，根目录带一个 16×16 32bpp
单图 `图标.ico`（1,150B：ICONDIR + ICONDIRENTRY + BITMAPINFOHEADER + XOR + AND）。

## 期望（stage0 = C++ ecxx，权威黄金）

```text
exe: startup=_启动子程序 ecode=125 region=127 startup_offset=127 methods=1 ...
exe: resources=icons:1 bytes=1128 default=0 manifest=1 version=1 version_bytes=692
```

- 工程 `.ico` → `RT_ICON`（id 从 3 起，lang 0；数据 = `.ico` 内各图原文）
  + `RT_GROUP_ICON`（`DEFAULT_ICON`，条目 id 3）。`default=0`。
- 无 `.ico` 时退回 ECL 默认三图标（`icons:3 bytes=2680 default=1`）。
- `icons:N bytes=` 只统计 RT_ICON 张数/字节和（同 C++）。

## 验收（`scripts/selfhost-difftest.ps1 -TExe`）

- 文本工程直编 与 `t2e → .e` 直编：stage0/stage1 **obj/PE 整体逐字节相同**，
  运行 `icon-ok`、rc=0，两次 stage1 构建确定（`icon-probe` / `e-icon-probe`）。
- `.e` 直编时图标来自 0x300 程序段 icon 区（t2e 写出），装载器复制后嵌入资源。

## 边界

- 多静态库 `.res` 自带 `RT_ICON id >= 3` 时 C++ 会把工程图标基址上移到
  `max(RT_ICON)+1`；stage1 当前固定基址 3（krnln+spec 门禁内 krnln_static.res
  仅用 RT_ICON 1/2）。见 `docs/backlog.md`。
