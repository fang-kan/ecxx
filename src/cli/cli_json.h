// ecxx — 调试/工具命令统一 JSON 包络（schema=ecxx-tool/1）
//
// e2t / t2e / link-image / epk 在 `--json` 下只向 stdout 写一个 JSON 对象
// （诊断进入 diagnostics，不再重复写 stderr）；默认人类可读输出与退出码
// 完全不变。实现方式：剥掉 `--json` 后用捕获流调用原命令实现，再包一层
// 统一对象，避免每个命令各写一份 JSON 拼装代码。
#pragma once

#include "cli/cli_internal.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::cli {

// 统一包络请求：input/output 为位置参数原值（可为空）；extra_outputs 是
// 主输出之外的产物（如 epk 写出的声明 `.ec`），仅在成功时报告已存在文件。
struct ToolJsonRequest {
    std::string_view command;
    std::string input;
    std::string output;
    std::vector<std::string> extra_outputs;
};

// `--json` 是否存在（不改变 args）。
bool has_json_flag(std::span<const std::string_view> args);

// 把 args 原样拷入 forwarded，去掉所有 `--json`（其它顺序/选项不变）。
void strip_json_flag(std::span<const std::string_view> args,
                     std::vector<std::string_view>& forwarded);

// 从（已剥掉 --json 的）参数中提取位置参数。value_options 里的选项会吞掉
// 紧随其后的一项（`--opt <value>`）；`--opt=value` 视为自吞。仅用于决定
// JSON 的 input/output 字段，提取失败时返回已收集到的部分，不影响退出码。
std::vector<std::string> tool_json_positionals(
    std::span<const std::string_view> args,
    std::span<const std::string_view> value_options);

// 用捕获流运行 impl（impl 看不到 --json），只向 context.out 写一个
// `ecxx-tool/1` JSON 对象；退出码 = impl 返回码（命令语义不变）。
//
// 包络字段：
//   schema:"ecxx-tool/1" / ok / command / input / output(或 null) /
//   outputs[]（成功时真实存在的产物绝对路径） /
//   stats{}（摘要行里的整数 `key=value`，如 files/bytes/methods/...） /
//   diagnostics[]（{severity, code, message}，可空）；
//   失败时追加 error（首条 stderr 诊断文本，stderr 为空时给出兜底文案）。
int run_tool_json(CommandContext& context,
                  std::span<const std::string_view> forwarded_args,
                  int (*impl)(CommandContext&), ToolJsonRequest request);

}  // namespace ecxx::cli
