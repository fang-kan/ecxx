// ecxx — 发布期命令裁剪的共享判定（C25-1）
//
// method_codegen 的 `classify_release_trim`、LinkPlan 的可达性扫描与 CLI 的
// `ReleaseTrimTable` 都依赖同一套 CMD_INFO 语义：
//   * state bit4（CT_DISABLED_IN_RELEASE）：发布版整条删除、实参不求值；
//   * krnln reserved=44（`是否为调试版`）：发布版常量假、调试版常量真。
// 本头只放“命令元数据 → 裁剪分类”的纯函数，避免三处各写一份漂移逻辑。
// 库元数据的加载/缓存仍由各调用方按需完成（libmeta::load_library 进程内
// 已按路径+mtime+size 缓存）。
#pragma once

#include "libmeta/reader.h"

#include <cstdint>
#include <vector>

namespace ecxx::codegen {

enum class ReleaseTrim : std::uint8_t {
    None = 0,
    // 库命令 state bit4（CT_DISABLED_IN_RELEASE）：整条调用不发射、
    // 实参不求值（ECL 实测 proj_b）。
    DisabledCommand = 1,
    // krnln reserved=44 是否为调试版：发布版内联返回假（ECL 实测 proj_k）。
    DebugVersionFalse = 2,
    // 调试版：是否为调试版内联返回真。
    DebugVersionTrue = 3,
};

// krnln `m_wReserved` 内建语义表 §6：44 = 是否为调试版（命令下标 417）。
inline constexpr std::uint16_t kReservedIsDebugVersion = 44;

// 发布版不编译 `_临时子程序` 方法体（W37；精确名匹配）。
inline constexpr const char* kTemporarySubprogramName = "_临时子程序";

// 一个支持库中需要裁剪的命令序号（升序）。debug_version 在发布/调试两种
// 模式下都参与常量折叠；disabled 只在发布模式收集。
struct ReleaseTrimCommandSets {
    std::vector<std::uint32_t> disabled;
    std::vector<std::uint32_t> debug_version;
};

inline ReleaseTrimCommandSets release_trim_commands(
    const libmeta::LibraryInfo& info, bool debug_build) {
    ReleaseTrimCommandSets sets;
    for (std::size_t i = 0; i < info.commands.size(); ++i) {
        const libmeta::CommandInfo& command = info.commands[i];
        // 发布版删除命令只在发布编译参与 trim；调试版保留。
        if (!debug_build && command.disabled_in_release()) {
            sets.disabled.push_back(static_cast<std::uint32_t>(i));
        }
        // `是否为调试版` 按 build 模式常量折叠（发布假/调试真），两种模式
        // 下都要参与分支裁剪，故无条件收集。
        if (!command.has_impl && command.reserved == kReservedIsDebugVersion) {
            sets.debug_version.push_back(static_cast<std::uint32_t>(i));
        }
    }
    return sets;
}

// 单条命令的裁剪分类。`krnln` 决定 reserved 内建语义是否适用（reserved
// 只对核心库有意义）；其余库只看 state bit4。
inline ReleaseTrim classify_command_release_trim(
    const libmeta::CommandInfo& command, bool krnln, bool debug_build) {
    if (krnln && !command.has_impl &&
        command.reserved == kReservedIsDebugVersion) {
        // W37-P0：调试版内联返回真；发布版内联返回假（ECL 实测）。
        return debug_build ? ReleaseTrim::DebugVersionTrue
                           : ReleaseTrim::DebugVersionFalse;
    }
    // W37-P0：调试版不裁剪 state bit4 命令，进入正常发射路径。
    if (command.disabled_in_release() && !debug_build) {
        return ReleaseTrim::DisabledCommand;
    }
    return ReleaseTrim::None;
}

}  // namespace ecxx::codegen
