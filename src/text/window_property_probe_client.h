// ecxx — e2t 父进程侧「支持库窗口单元属性探测」IPC 客户端
//
// 依据：docs/reference/window-property-probe.md。
//
// 父进程（e2t）**绝不**在自身进程内对任意 `.fne` 调 CreateUnit（ExuiKrnln
// 会阻塞/弹窗）。本层把全部待解码条目 (库短名, type_code, 扩展数据块) 批量
// 写入请求 JSON，用 `CreateProcessW(GetModuleFileNameW(nullptr) __winprop
// read <req> <resp>)` 启动自身 exe 的子进程；Job Object
// (JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE) + WaitForSingleObject 硬超时保护。
//
// 除真实块外，本层还会：
//   - 为每个 (库, type_code) 追加一次空块读（默认属性值，供 e2t 省略默认值）；
//   - 通过 `__winprop write`（空 base、无更新）取默认块，用其首 4B 与真实块
//     首 4B 比较；不同即旧版本块，整条标记不可用（调用方回退 `扩展数据`）。
//
// 失败语义：子进程启动失败/超时/响应缺失 → probe() 返回 false，全部条目
// 回退原样 hex；单个请求失败只令该条目不可用，不阻断其余条目。
//
// 安全策略（2026-12-03）：
//   - 默认跳过危险支持库 `wke`/`ExuiKrnln`（CreateUnit 会阻塞/弹错误框）；
//     可用 ECXX_PROBE_SKIP_LIBS（`;` 分隔，空串=不跳过）覆盖。
//   - 批量 read 超时时退化为逐项重试（单项 5s、总预算 60s），只回退失败项；
//     至少一项成功时 probe() 返回 true。
//   详见 docs/reference/window-probe-timeout-ud0.md。
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ecxx::text {

// 与 `window::ProbedKind` 对应的父进程侧值种类（不依赖 window 层）。
enum class ProbeValueKind : std::uint8_t {
    kInt32,
    kUInt32,
    kDouble,
    kDate,
    kBool,
    kText,
    kBytes,
};

// 单个属性的探测值。字段含义与 window::ProbedValue 一致。
struct ProbeProperty {
    std::uint32_t index = 0;  // 类型专属属性 0 基下标（libmeta 全表 = index + 8）
    std::uint32_t ud = 0;     // 原始 UD_*（诊断/字体判定）
    ProbeValueKind kind = ProbeValueKind::kInt32;
    std::int32_t i32 = 0;
    std::uint32_t u32 = 0;
    double f64 = 0.0;
    bool boolean = false;
    std::array<std::uint8_t, 8> raw8{};
    std::string text;                  // UTF-8
    std::vector<std::uint8_t> bytes;   // 原始字节
};

struct ProbeBlock {
    bool ok = false;
    std::vector<ProbeProperty> properties;
};

// 默认值比较：类型与值完全一致才省略（默认值同样来自支持库探测）。
inline bool probe_values_equal(const ProbeProperty& left,
                               const ProbeProperty& right) {
    if (left.kind != right.kind) return false;
    switch (left.kind) {
        case ProbeValueKind::kInt32:
            return left.i32 == right.i32;
        case ProbeValueKind::kUInt32:
            return left.u32 == right.u32;
        case ProbeValueKind::kDouble:
        case ProbeValueKind::kDate:
            return left.raw8 == right.raw8;
        case ProbeValueKind::kBool:
            return left.boolean == right.boolean;
        case ProbeValueKind::kText:
            return left.text == right.text;
        case ProbeValueKind::kBytes:
            return left.bytes == right.bytes;
    }
    return false;
}

// 单条属性更新。index 是类型专属属性的 0 基下标（libmeta 全表下标 - 8）。
// kind 决定 __winprop 子进程如何编码 UNIT_PROPERTY_VALUE。
struct ProbeUpdate {
    std::uint32_t index = 0;
    ProbeValueKind kind = ProbeValueKind::kInt32;
    std::int32_t i32 = 0;
    std::uint32_t u32 = 0;
    double f64 = 0.0;
    bool boolean = false;
    std::array<std::uint8_t, 8> raw8{};
    std::string text;                 // UTF-8
    std::vector<std::uint8_t> bytes;  // 原始字节（字体/图片等）
};

// 一个待写条目：以 base_block（可为空 = 新建默认单元）建单元，应用 updates，
// 再由支持库 GetAllPropertyData 导出新的属性块。
struct ProbeWriteItem {
    std::string lib;  // 支持库短名（如 krnln / iext）
    std::uint32_t type_code = 0;
    std::vector<std::uint8_t> base_block;
    std::vector<ProbeUpdate> updates;
};

struct ProbeWriteBlock {
    bool ok = false;
    std::vector<std::uint8_t> block;
    std::string error;
};

// 一个待探测条目（真实扩展块）。
struct ProbeItem {
    std::string lib;  // 支持库短名（如 krnln / iext）
    std::uint32_t type_code = 0;
    std::vector<std::uint8_t> block;
};

// ---------- 跳过列表 / 超时策略（可单测的纯函数） ----------

// 批量 read 子进程默认硬超时。
inline constexpr std::uint32_t kProbeTimeoutMs = 10000;
// 批量超时后逐项重试的单项超时。
inline constexpr std::uint32_t kProbeSingleItemTimeoutMs = 5000;
// 逐项重试的总时间预算（不含最初那次批量尝试）。
inline constexpr std::uint32_t kProbeRetryBudgetMs = 60000;

// 解析 `;` 分隔的跳过库规格：去掉每个条目的首尾空白，忽略空条目。
// 例：" wke ;ExuiKrnln;; " → {"wke", "ExuiKrnln"}。
std::vector<std::string> parse_probe_skip_libraries(std::string_view spec);

// 当前生效的跳过库列表：设置了 ECXX_PROBE_SKIP_LIBS（即使是空串）时以该
// 环境变量为准（空串 = 不跳过）；未设置时用默认 {wke, ExuiKrnln}。
std::vector<std::string> probe_skip_libraries();

// 是否跳过该库（大小写不敏感）。
bool is_probe_skipped_library(std::string_view lib_short_name);

// 错误文本是否表示子进程超时（含“超时”）。用于决定是否走逐项重试。
bool probe_error_is_timeout(std::string_view error);

// 从剩余预算中分配一个单项超时：min(remaining, per_item)；预算为 0 返回 0。
std::uint32_t probe_retry_timeout_ms(std::uint32_t remaining_budget_ms,
                                     std::uint32_t per_item_ms);

class WindowPropertyProbe {
public:
    WindowPropertyProbe() = default;

    // 批量探测：一次 read 子进程完成全部真实块与默认值，随后一次 write
    // 子进程取默认块首 4B 做版本比较。返回 false 表示 read 子进程失败/
    // 超时/响应缺失（warning 带原因），调用方必须全部回退 `扩展数据`。
    bool probe(const std::vector<ProbeItem>& items, std::string& warning);

    // 真实块结果；不存在或不可用（旧版本/请求失败）返回 nullptr。
    const ProbeBlock* find(std::uint32_t type_code,
                           std::span<const std::uint8_t> block) const;
    // (库, type) 的空块默认值结果；不可用时返回 nullptr。
    const ProbeBlock* find_default(std::uint32_t type_code) const;
    // (库, type) 当前版本的默认属性块原始字节（`__winprop write` 空 base、
    // 无更新的结果）；不可用时返回 nullptr。e2t 用它与真实块逐字节比较，
    // 判断“属性全部等于库默认值”。
    const std::vector<std::uint8_t>* default_block(
        std::uint32_t type_code) const;

    // 批量写：一次 `__winprop write` 子进程完成全部条目。返回 false 表示
    // 子进程启动失败/超时/响应缺失（warning 带原因），此时所有条目按失败
    // 处理；返回 true 时单个条目是否成功看 results[i].ok。
    bool write(const std::vector<ProbeWriteItem>& items,
               std::vector<ProbeWriteBlock>& results, std::string& warning);

private:
    // 键：type_code + ':' + 块 hex（type_code 已含库序号，跨库唯一）。
    std::unordered_map<std::string, ProbeBlock> blocks_;
    std::unordered_map<std::string, ProbeBlock> defaults_;
    // (库, type) 当前版本默认块（仅用首 4B）。
    std::unordered_map<std::string, std::vector<std::uint8_t>> default_blocks_;
};

}  // namespace ecxx::text
