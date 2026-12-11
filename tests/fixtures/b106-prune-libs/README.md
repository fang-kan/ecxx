# b106-prune-libs

锁住 `--independent ⇒ eager 模块导入` 约束的夹具。来源与取证见
`docs/reference/b106-module-prune-libs.md`（探针 `tmp/b106-prune/mod`、
`mod2`、`cons`、`cons2`，2026-11-29 验收）。

## 结构

```text
b106-prune-libs/
  src/mod/          模块源码：pub() 调 spec.延迟；私有 dead() 调
                    火箭_系统_取版本 (rocket_support)
  src/mod_ctrl/     对照模块：pub() 同上；dead() 只返回 ""
  prunelib.ec       src/mod 生成的模块（二进制黄金，已提交）
  prunectrl.ec      src/mod_ctrl 生成的模块（二进制黄金，已提交）
  cons/             消费者文本工程：只调 pub()，模块 = prunelib.ec
  cons_ctrl/        对照消费者：只调 pub()，模块 = prunectrl.ec
  generate.ps1      重新生成两份 .ec
```

消费者用 `--module-dir tests/fixtures/b106-prune-libs` 定位 `.ec`。

## 断言

测试 `b106_independent_eager_module_libs`（`--full`）先 `t2e` 消费者文本
工程到临时 `.e`，再 `exe --independent <cons.e>`（必须走 `.e` 通路；文本工程
直编固定 eager，观察不到 `dynamic_mode != kIndependent` 约束）：

1. `cons.e`：产物 RT_RCDATA 必须含
   `ecxx_fne_rocket_support_<sha8>` 与 `ecxx_fne_spec_<sha8>`。
2. `cons_ctrl.e`：含 spec，但不得含 rocket_support。

理由：独立编译必须 eager 解析模块方法体，`dead()` 即使从未被调用也要进入
消费者 arena 参与资产扫描（ECL `-d` 同样打包）。若误开惰性导入，
`prune_dead_module_methods` 会先裁掉死方法，导致其引用的库漏打包。

本机缺 `D:\e\lib\{rocket_support.fne,spec.fne,krnln.fnr}` 时用例跳过。

## 重生成

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File generate.ps1
```

需要本机 `D:\e\lib` 的支持库元数据；换 ecxx 版本、改 `src/` 或升级
`rocket_support`/`spec`（GUID/版本变化）后整体重生成。
原探针的 `RegEx`“仅声明、无引用”观察项已移除：`ec` 会丢弃这类库，保留它
既不影响产物也无法取证。
