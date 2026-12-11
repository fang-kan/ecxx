// ecxx — 编码转换（UTF-8 / GBK(CP936) / 系统 ANSI 代码页）
//
// 约定：
// - 空输入返回空输出，成功。
// - UTF-8/GBK 转换是严格且无损的：非法字节序列、GBK 无法表示的字符
//   都返回错误，不做替换、不做 best-fit 近似。
// - acp_to_utf8 用于命令行参数；非法 ANSI 字节替换为 U+FFFD，保证
//   命令行处理不会因局部坏字节而中断。
#pragma once

#include "common/result.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::common {

// UTF-8 -> GBK(CP936)，严格模式。
Result<std::string> utf8_to_gbk(std::string_view utf8);

// 忽略线程级 `--lossy-gbk` 开关的严格转换；用于诊断/可表示性扫描。
Result<std::string> utf8_to_gbk_strict(std::string_view utf8);

// 严格 UTF-8 合法性（拒绝过长编码/代理项/越界码点）。
bool is_valid_utf8(std::string_view utf8) noexcept;

// 首个无法用 CP936/GBK 表示的字符。只在严格转换失败后的错误路径调用
// （O(n)）；非法 UTF-8 返回 nullopt（调用方需另行判断）。
struct GbkUnencodable {
    char32_t code_point = 0;
    std::size_t byte_offset = 0;  // 该字符在 UTF-8 输入中的字节偏移
    std::size_t char_index = 0;   // 该字符的码点序号（0 基）
};
std::optional<GbkUnencodable> find_gbk_unencodable(std::string_view utf8);

// UTF-8 -> GBK(CP936)，有损模式：GBK 可表示的字符与严格转换逐字节一致；
// 不可表示的字符替换为 ASCII '?'(0x3F) 并通过 replaced 计数，
// 替换明细写入 replacements（可空）。非法 UTF-8 仍返回错误，不静默。
struct GbkLossyReplacement {
    char32_t code_point = 0;
    std::size_t byte_offset = 0;  // 原字符在 UTF-8 输入中的字节偏移
    std::size_t char_index = 0;
};
Result<std::string> utf8_to_gbk_lossy(
    std::string_view utf8, std::size_t* replaced = nullptr,
    std::vector<GbkLossyReplacement>* replacements = nullptr);

// 错误文案：`字符 U+1D40 无法表示为 GBK（UTF-8 字节偏移 34）；文本="…"`。
// 片段截断到约 72 个码点，坏字符以 `\uXXXX` 形式显示（终端 GBK 安全）；
// 非法 UTF-8 返回 `文本不是合法 UTF-8`。
std::string format_gbk_unencodable(std::string_view utf8);

// 线程级有损 GBK 开关（RAII）：命令显式开启 `--lossy-gbk` 后，所有
// `utf8_to_gbk` 在遇到不可表示字符时按有损模式返回 `?`；默认关闭，
// 严格行为与旧版完全一致。仅限当前线程/当前命令作用域。
class GbkLossyScope {
public:
    explicit GbkLossyScope(bool enable);
    ~GbkLossyScope();
    GbkLossyScope(const GbkLossyScope&) = delete;
    GbkLossyScope& operator=(const GbkLossyScope&) = delete;

private:
    bool previous_ = false;
};
bool gbk_lossy_enabled() noexcept;

// GBK(CP936) -> UTF-8，严格模式。
Result<std::string> gbk_to_utf8(std::string_view gbk);

// GBK(CP936) -> UTF-8，有损模式：严格转换失败时逐字节回退，
// 无法解码的 2 字节对/孤立尾字节替换为 U+FFFD；ASCII 原样保留。
// 用于解析坏样本/模块名，保证输出始终是合法 UTF-8。
std::string gbk_to_utf8_lossy(std::string_view gbk);
std::string gbk_to_utf8_lossy(std::span<const std::uint8_t> bytes);

// 流式读取边界：返回可安全转换的完整前缀长度，末尾不完整的字符留到
// 下一次拼接。GBK 按与 gbk_to_utf8_lossy 相同的分组（ASCII 1 字节、
// 其余 2 字节）前进，末尾悬挂的双字节 lead 不计入前缀。注意 GBK 的
// trail 字节范围（0x80–0xFE）与 lead 重叠，不能只看最后一个字节。
std::size_t gbk_complete_prefix(std::string_view bytes);

// UTF-8：从尾部回退到最后一个 lead byte，按 lead 判定需要 2/3/4 字节；
// 不足则返回该 lead 位置。畸形连续字节（无 lead）返回 size（原样放行）。
std::size_t utf8_complete_prefix(std::string_view bytes);

// UTF-8 <-> UTF-16；非法序列/孤立代理项返回错误。
Result<std::wstring> utf8_to_wide(std::string_view utf8);
Result<std::string> wide_to_utf8(std::wstring_view wide);

// 系统 ANSI 代码页（CP_ACP）-> UTF-8。用于 argv；非法字节替换为 U+FFFD。
Result<std::string> acp_to_utf8(std::string_view acp);

// GetACP() 的值。self-test 用来判断当前系统代码页是否为 936。
unsigned int system_ansi_code_page();

}  // namespace ecxx::common
