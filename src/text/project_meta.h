// ecxx — 从 .e 容器读取 e2t 配置所需的工程元数据（W13）
//
// 来源（真实样本实测）：
//   - 程序类型：文件偏移 +132 的 u32（0 窗口/GUI、1 控制台、2 DLL、1000 易模块）；
//   - 工程版本：系统信息段 0x02007319 数据 +12 的 u16 主版本 / +14 的 u16 次版本；
//   - 名称/描述/作者：用户信息段 0x01007319 数据开头的三个 GBK 长度串；
//   - 模块：0x0C007319 模块记录段的路径长度串。
#pragma once

#include "common/result.h"
#include "container/container.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::text {

// 0x0C 模块记录里的一个 TAG 区间（首 TAG + 符号数）。记录内顺序原样保留；
// 严格回环按原样写回，不重算/不按空间分组（module-constant-export.md §4.2）。
struct ModuleRange {
    std::uint32_t tag = 0;
    std::uint32_t count = 0;
};

// 配置 `模块` 数组的一项。字符串项只填 path；对象项可带 `路径`/`名称`/
// `继续公开`。`继续公开` 与 `.e` 0x0C 模块记录 flags bit0 双向对应。
// 严格回环（`_e2t模式:"0xE"`）额外携带 0x0C 记录的大小/时间/完整 flags/
// 区间与模块 `.ec` 的 SHA256（t2e-strict-roundtrip-plan.md §4.6/§5.7）。
struct ModuleSpec {
    std::string path;
    std::string name;
    bool continue_public = false;
    // 0x0C 记录 +8 的 .ec 大小、+12 的 FILETIME、+20 的完整 flags。
    std::uint32_t file_size = 0;
    std::uint64_t file_time = 0;
    std::uint32_t flags = 0;
    // `区间` 是否显式出现在配置中（区分“空区间”与“未携带”）。
    bool has_ranges = false;
    std::vector<ModuleRange> ranges;
    // e2t --strict 计算；t2e --strict 必须与实际文件一致，否则明确失败。
    std::string sha256;

    // 导入 .ec 时使用的路径：优先 `路径`，缺省时退回 `名称`。
    std::string_view import_path() const noexcept {
        return path.empty() ? std::string_view(name) : std::string_view(path);
    }
};

struct ProjectMeta {
    int program_type = 0;
    int version_major = 0;
    int version_minor = 0;
    std::string name;
    std::string author;
    std::string description;
    std::vector<ModuleSpec> modules;
    bool has_module_records = false;
};

// 读取工程元数据；缺失的段按默认值处理，不失败。
ProjectMeta read_project_meta(const container::Container& container);

// 取一个已知类型段的只读视图；不存在返回空 span。
std::span<const std::uint8_t> find_segment_data(
    const container::Container& container, std::uint32_t type_tag);

}  // namespace ecxx::text
