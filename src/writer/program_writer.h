// ecxx — 绑定态 AST → 0x300 程序段字节（W27c2）
//
// 布局依据 docs/reference/container-writer.md §4 与 program-segment.md。
// 语义字段（程序集/方法/变量/全局/类型/DLL）来自绑定态 AST；FromE 回环时
// 表后保留 u32、支持库名串原文、图标/扩展与段尾由原始 model/原始字节保留，
// 从而与真实样本逐字节相同。FromTxt 路径缺少原始值时写规范零值。
#pragma once

#include "ast/ast.h"
#include "codec/emit_e.h"
#include "common/result.h"
#include "model/program_segment.h"
#include "model/support_limits.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace ecxx::writer {

// FromTxt 支持库条目：t2e 新产物写 `短名\rGUID\r主版本\r次版本\r显示名`。
// FromE 路径不使用本结构（原样保留库名串）。
struct SupportLibraryDescriptor {
    std::string short_name;
    std::string guid;
    std::string major;
    std::string minor;
    std::string display_name;
    std::uint32_t command_count_limit = 0;
    std::uint16_t object_ref_limit = 0;
    std::uint16_t constant_ref_limit = 0;
};

// 严格回环（S2）：程序表 0x300 的 TAG 顺序、第二列原值与记录原始长度。
// tags 为源 `.e` 的表顺序；t2e 按此顺序编码并校验每条记录长度未变，
// 只有校验通过才写回 offsets（旧第二列），避免静默写错。
struct ProgramTableFidelity {
    std::vector<std::uint32_t> tags;
    std::vector<std::uint32_t> offsets;
    std::vector<std::uint32_t> lengths;
    // 仅程序集表：每条程序集记录内的方法 TAG 表原顺序（IDE 可能与
    // 全局方法表顺序不同）。
    std::vector<std::vector<std::uint32_t>> child_tags;

    bool empty() const noexcept { return tags.empty(); }
};

struct ProgramTableSet {
    ProgramTableFidelity assemblies;
    ProgramTableFidelity methods;
    ProgramTableFidelity types;
    ProgramTableFidelity dlls;

    bool empty() const noexcept {
        return assemblies.empty() && methods.empty() && types.empty() &&
               dlls.empty();
    }
};

struct ProgramWriteRequest {
    // 必填：绑定态 AST。
    const ast::Program* program = nullptr;
    // 可选：与 program->methods 一一对应的六段字节。
    // 为空时对每个方法调用 codec::emit_method_code 现算。
    std::span<const codec::MethodCodeBytes> method_sections{};
    // 可选：FromE 原始程序段模型；提供时保留支持库元数据/顺序/保留字段。
    const model::ProgramSegment* original = nullptr;
    // 可选：原始 0x300 段数据（FromE 时用于原样保留表后保留 u32 与库名串）。
    std::span<const std::uint8_t> original_bytes{};
    // FromTxt：支持库元数据；非空时按此写出完整库名串与四个上限。
    std::span<const SupportLibraryDescriptor> support_libraries{};
    // `.ec` 模块编译（C25-5）：按 AST 重算的三上限。与支持库行同序；非空时
    // 覆盖对应行的三 limit，其余字段/行数保持原样（R5 库表重写不在本任务）。
    std::span<const model::SupportLibraryLimits> module_ec_limits{};
    // `.ec` 模块编译整表覆盖（C26-3 S1/S2）：提供时按这些行写出完整库表
    // ——行数可少于原始表（只删末尾全 0 行，不重映射旧下标），每行名称串按
    // `短名\rGUID\r主版本\r次版本\r显示名` 重编码（元数据来自本机库）。
    // 尾字段/图标/扩展区仍取 original。
    std::span<const SupportLibraryDescriptor> module_ec_libraries{};
    // 明确表示 module_ec_libraries 已提供（允许 0 行）；span 为空不足以区分。
    bool module_ec_libraries_override = false;
    // FromTxt：0x300 支持库区头 u32（配置 `程序段头`）。
    std::uint32_t head0 = 0;
    // FromTxt：工程图标（`[u32 iconLen][icon]`；空时写 0，与旧行为一致）。
    std::vector<std::uint8_t> icon;
    // FromTxt：程序段尾原始字节（严格 `保真.程序段尾`；空时写 40B 0）。
    std::vector<std::uint8_t> trailing;
    // FromTxt（严格回环）：程序表顺序/第二列/记录长度；为空走既有行为。
    const ProgramTableSet* tables = nullptr;
    // 是否 FromTxt 路径（决定支持库尾/扩展区等 FromTxt 专属字段写出）。
    bool from_txt = false;
    // FromTxt：支持库名串后的 2×u32 与 extension 区原始字节。
    std::array<std::uint32_t, 2> library_tail{};
    std::vector<std::uint8_t> extension;
    // `.ec` 易模块编译（B18 C18-4）：按 ECL 模块编译规则规范化名称与六段
    // ——非公开程序集 name 清空、备注迁移 `_-@M<原名>`；非公开普通方法
    // name 清空、备注迁移 `_-@S<原名>`；类私有方法备注清空；seg0/seg1
    // 清零；发布版把 `_临时子程序` 清空并写 19B 空桩（debug_build 时保留
    // 其原始方法体）。
    bool module_ec = false;
    // 调试版（`ec --debug-build`）：`module_ec` 时不把 `_临时子程序` 替换
    // 为 19B 空桩，保留 AST/原始六段中的方法体。发布版行为不变。
    bool debug_build = false;
    // 公共程序集 TAG 集合（0x0B action==1 优先，回退 AST 公开类）。
    // `module_ec` 时集合内程序集原样保留 name/remark。
    std::span<const std::uint32_t> public_assembly_tags{};
    // 文本工程 `--lossy-gbk`：GBK 不可表示字符替换为 '?'（含方法备注/
    // 文本常量/声明名）。默认严格，旧调用不变。
    bool lossy_gbk = false;
};

common::Result<std::vector<std::uint8_t>> write_program_segment(
    const ProgramWriteRequest& request);

// 便捷入口：按需用 emit_e 现算六段。
common::Result<std::vector<std::uint8_t>> write_program_segment(
    const ast::Program& program,
    const model::ProgramSegment* original = nullptr,
    std::span<const std::uint8_t> original_bytes = {});

}  // namespace ecxx::writer
