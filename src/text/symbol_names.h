// ecxx — 文本工程辅助段：0x500 符号名 / 0x0C 模块记录（只读，W13）
//
// 0x500 “符号名”段有两种形态（真实样本实测）：
//   1. 符号表：`[u32 0][u32 n][u32 ?][u32 TAG×n][u32 ?×n][u32 nameOff×n][NUL 名字区]`
//      —— test.e / test3.e；TAG 可指向方法表中不存在的方法（模块/未整理代码）。
//   2. 模块路径：首 u32 非 0，本解析器直接忽略（不参与名称回填）。
//
// 0x0C “模块记录”段：`[u32 n]` 之后每条模块：
//   `[u32 marker][u32 ec_size][u64 FILETIME][u32 flags]`
//   `[u32 名长][GBK 名][u32 路径长][GBK 路径][u32 n1][n1 字节][u32 n2][n2 字节]`
//   路径即配置 `模块` 数组元素（`$name.ec` 形式保留 `$`）。
//   flags 低 bit0 = `继续公开`（保留完整 u32，未知位不解释）。
#pragma once

#include "common/result.h"

#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace ecxx::text {

struct SymbolName {
    std::uint32_t tag = 0;
    std::string name;
};

struct SymbolTable {
    std::vector<SymbolName> entries;
    std::unordered_map<std::uint32_t, std::string> by_tag;

    const std::string* find(std::uint32_t tag) const {
        const auto found = by_tag.find(tag);
        return found == by_tag.end() ? nullptr : &found->second;
    }
};

// 解析 0x500 段；不是符号表形态时返回空表（成功）。
common::Result<SymbolTable> parse_symbol_names(
    std::span<const std::uint8_t> data);

struct ModuleRecord {
    std::string name;
    std::string path;
    // 记录 +16 的 u32；bit0 = `继续公开`，其他位原样保留。
    std::uint32_t flags = 0;
};

struct ModuleTable {
    bool has_records = false;
    std::vector<ModuleRecord> modules;
};

// 解析 0x0C 段；格式不符合预期时返回已解析部分（成功），不阻断 e2t。
ModuleTable parse_module_records(std::span<const std::uint8_t> data);

struct GroupRecord {
    std::uint32_t id = 0;
    // 父组 id（0 = 顶层）。组名是单级目录名。
    std::uint32_t parent = 0;
    std::string name;
    std::vector<std::uint32_t> tags;
};

// 解析 0x0E 分组段：[u32 n][u32 当前组 id] 后每条：
//   [u32 id][u32 父组 id][u32 名长][GBK 单级组名][u32 标签字节数][TAG×k][u32 组尾]
// 非末组有组尾；末尾的可选 u32 在最后一条可能不存在。
std::vector<GroupRecord> parse_group_records(
    std::span<const std::uint8_t> data);

// 0x0B 公开动作段：[TAG u32][级别 u32]×n。返回 TAG 集合。
std::vector<std::uint32_t> parse_public_tags(
    std::span<const std::uint8_t> data);

}  // namespace ecxx::text
