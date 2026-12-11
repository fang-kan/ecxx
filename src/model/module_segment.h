// ecxx — 模块/符号/分组/辅助段模型（W6a）
//
// 覆盖 .e 容器中的模块相关段：
//   0x0C 模块记录：模块数、名称/路径、flags、TAG 表与计数（空间顺序）
//   0x0F 模块记录2：[u32 模块数][每模块 8B]
//   0x500 符号名：路径、N、块长、TAG/哈希/名字偏移/名字
//   0x0E 分组：组数、组号、名、TAG 列表
//   0x0A 事件：16B/条（窗口TAG、目标TAG、事件号、方法TAG）
//   0x0B 公开动作：8B/条（TAG、动作）
//
// 解析只做结构视图，不解释模块语义；任何越界都记录为 SegmentIssue
// （段名 + 段内偏移），坏样本返回已解析部分而不抛异常/崩溃。
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace ecxx::container {
class Container;
}

namespace ecxx::model {

inline constexpr std::uint32_t kSymbolSegmentTag = 0x0500'7319u;
inline constexpr std::uint32_t kModuleSegmentTag = 0x0C00'7319u;
inline constexpr std::uint32_t kModule2SegmentTag = 0x0F00'7319u;
inline constexpr std::uint32_t kGroupSegmentTag = 0x0E00'7319u;
inline constexpr std::uint32_t kEventSegmentTag = 0x0A00'7319u;
inline constexpr std::uint32_t kPublicActionSegmentTag = 0x0B00'7319u;

// 段内诊断：offset 相对该段数据起点。
struct SegmentIssue {
    std::string segment;
    std::size_t offset = 0;
    std::string message;
};

struct SymbolName {
    std::uint32_t tag = 0;
    std::uint32_t hash = 0;
    std::uint32_t name_offset = 0;
    std::string name;
};

struct SymbolNameTable {
    bool present = false;
    std::string path;              // 原样 UTF-8；IDE 样本为输出 exe 路径
    std::uint32_t path_length = 0; // 路径字节数（不含长度字段）
    std::uint32_t declared_count = 0;
    std::uint32_t block_length = 0;
    std::vector<SymbolName> entries;
    std::unordered_map<std::uint32_t, std::string> by_tag;

    const std::string* find(std::uint32_t tag) const {
        const auto found = by_tag.find(tag);
        return found == by_tag.end() ? nullptr : &found->second;
    }
    std::size_t named_count() const {
        std::size_t total = 0;
        for (const SymbolName& entry : entries) {
            if (!entry.name.empty()) ++total;
        }
        return total;
    }
};

// 0x0C 程序集空间：TAG（如 0x41）与模块内数量。
struct ModuleSpace {
    std::uint32_t tag = 0;
    std::uint32_t count = 0;
};

struct ModuleRecord {
    std::uint32_t marker = 0;     // 真实样本恒 2
    std::uint32_t file_size = 0;  // .ec 文件大小
    std::uint64_t file_time = 0;  // FILETIME
    // 记录 +16 的 u32；bit0 = `继续公开`，其他位含义未知，完整保留。
    std::uint32_t flags = 0;
    std::string name;
    std::string path;
    std::vector<ModuleSpace> spaces;  // 按记录内空间顺序
    std::size_t raw_offset = 0;       // 段内偏移
    std::size_t raw_size = 0;
};

struct ModuleTable {
    bool present = false;
    std::uint32_t declared_count = 0;
    std::vector<ModuleRecord> modules;
};

struct ModuleRecord2 {
    std::uint32_t value0 = 0;
    std::uint32_t value1 = 0;
};

struct ModuleTable2 {
    bool present = false;
    std::uint32_t declared_count = 0;
    std::vector<ModuleRecord2> modules;
};

struct GroupRecord {
    std::uint32_t id = 0;
    // 父组 id（0 = 顶层）。组名是**单级目录名**，层级由 parent 链表达。
    std::uint32_t parent = 0;
    std::string name;
    std::vector<std::uint32_t> tags;
    std::uint32_t trailer = 0;
    bool has_trailer = false;
    std::size_t raw_offset = 0;
};

struct GroupTable {
    bool present = false;
    std::uint32_t declared_count = 0;
    std::vector<GroupRecord> groups;
};

struct EventRecord {
    std::uint32_t window_tag = 0;
    std::uint32_t target_tag = 0;
    std::uint32_t event_id = 0;
    std::uint32_t method_tag = 0;
    std::size_t raw_offset = 0;
};

struct PublicAction {
    std::uint32_t tag = 0;
    std::uint32_t action = 0;
    std::size_t raw_offset = 0;
};

struct ModuleInfo {
    SymbolNameTable symbols;
    ModuleTable modules;
    ModuleTable2 modules2;
    GroupTable groups;
    std::vector<EventRecord> events;
    std::vector<PublicAction> public_actions;
    std::vector<SegmentIssue> issues;

    bool has_events = false;
    bool has_public_actions = false;

    std::size_t issue_count() const { return issues.size(); }
};

// 解析容器内全部模块相关段。段缺失按 0 计；段存在但有坏字节时保留已解析
// 部分并把边界/偏移诊断写入 issues。绝不因坏样本崩溃。
ModuleInfo parse_module_info(const container::Container& container);

// parse_e（以及 .e 校验）在调用期间读取当前模块信息。CLI 单线程顺序调用，
// 作用域对象保证退出后恢复上一层，避免跨命令残留。
const ModuleInfo* active_module_info() noexcept;

class ModuleInfoScope {
public:
    explicit ModuleInfoScope(const ModuleInfo* info) noexcept;
    ~ModuleInfoScope();
    ModuleInfoScope(const ModuleInfoScope&) = delete;
    ModuleInfoScope& operator=(const ModuleInfoScope&) = delete;

private:
    const ModuleInfo* previous_;
};

}  // namespace ecxx::model
