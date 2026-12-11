# s6-window-binres — S6a-W6 字节集资源常量 + 资源 desc 元数据

窗口工程（单窗口 + 按钮 + 显式 `载入`），演示 S6a-W6 支持的字节集/图片
资源常量 `<资源>`：

- `常量.e.txt`：`.常量 图片, "<资源>", 公开, 图片资源`（二进制资源，
  公开 + 备注）与 `.常量 提示, "<文本长度: 5>", , 提示文本`（文本资源）。
- `资源/图片.bin`：7 字节 `PICDATA`（C++ 以 econst 静态块发射：
  8B 头 `{ref=1,size=7}` + 载荷，符号 `__ecxx_binconst_0x<TAG>`）。
- `资源/提示.txt`：`hello`。
- `资源/资源.desc.json`：`图片`/`提示` 的 `备注`/`公开`。注意：C++
  `parse_txt_decl` 只把它原文保存（`resource_desc_json`），exe 代码生成
  不使用其中内容；生效的 `公开`/`备注` 来自 `常量.e.txt` 第 3/4 字段。
  本探针验证 desc 存在不会改变产物，且与 `常量.e.txt` 的元数据一致。
  `t2e → e2t` 回环（stage0/stage1 目录树逐字节相同）会从 `.e` 资源条目
  重建同样的 `资源.desc.json`（备注/公开），即元数据在
  `常量.e.txt ↔ .e ↔ desc.json` 三段一致。
- `_窗口_主_创建完毕`：`窗口_主.标题 ＝ 到文本 (取字节集长度 (#图片))`
  强制发射字节集常量并让长度在 GUI 可观察（期望标题 `7`）。
- `_按钮_测试_被单击`：`信息框 (#提示, 0, , 窗口_主)`（期望对话框消息
  `hello`）。

期望（S6a-W6 门禁）：stage0/stage1 `exe --static` 的 obj/PE、eform/
typeinfos 侧文件逐字节相同；stdout 除全局 prune/command 与路径/计时行外
逐字节相同；GUI 三方（stage0/stage1/ECL）主窗口标题 `7`、点击后对话框
`hello` 一致。
