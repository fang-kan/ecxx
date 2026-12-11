// ecxx — 窗口 exe 资源（图标 / 清单 / 版本）发射（W25）
//
// ECL 窗口 exe 的工程图标/清单/版本布局随编译模式不同：
//   - 静态编译（`-s`，链接 krnln_static.lib）：RT_GROUP_ICON 名称
//     "DEFAULT_ICON"（lang 0），RT_ICON id 3..N+2（lang 0，krnln_static.res
//     固定占用 1/2），RT_MANIFEST id 1 lang 0；
//   - 动态/独立（LinkImage + 官方 krnln.fnr）：RT_GROUP_ICON 数字 id 129
//     （lang 2052），RT_ICON id 1..N（lang 2052），RT_MANIFEST id 1
//     lang 2052。krnln.fnr 的默认图标链硬编码
//     `LoadImage(GetModuleHandle(NULL), MAKEINTRESOURCE(129), ...)`，缺 129
//     号组时窗口拿不到默认图标（见 docs/reference/client-window-icon.md）。
// 两种模式都由调用方经 GroupIconLayout 指定，本文件不硬编码。
//   - 工程图标来自 0x300 程序段 icon 字段（标准 .ico）；无工程图标时用
//     三张默认图（16/32/48，16 色，见 default_icon_data.inc）；
//   - RT_MANIFEST 内容与 ECL 1.2.5.7 一致（461B）；
//   - RT_VERSION id 1（lang 2052）：VS_VERSIONINFO，内容随工程
//     名称/描述/作者变化（见 docs/reference/selfhost-s6a-rt-version-design.md）。
//     ECL `make` 的默认文件版本恒为 1.0.0.0；.e 的 0x200 系统信息段
//     +12/+14（工程版本 1.7）不参与 RT_VERSION，`-ver` 才覆盖它。
//     ecxx 的 `exe -ver A.B.C.D` 与 ECL 对齐。
//
// 实现方式与动态库内嵌相同：链接成功后用 BeginUpdateResourceW /
// UpdateResourceW 写入 PE 资源节，不依赖外部 .res 文件或 rc.exe。
// ECL 还会把静态库自带的位图/对话框/字符串/光标等资源写进 .res：
//   - Phase 1（已实现）：`--static` 把 krnln_static.res 作为普通 link 输入；
//   - Phase 2（本文件下方 API）：多个库的 `.res` 合并 + RT_CURSOR 重排，
//     供 CLI 在 link 前生成单个 `<target>.res`。
// 工程图标/清单/版本仍由本文件的 embed_window_resources 在链接后写入。
#pragma once

#include "common/result.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::window {

// RT_VERSION 的字段。ECL 用工程元数据生成（见
// docs/reference/selfhost-s6a-rt-version-design.md）：
//   - ProductName   = 工程 `名称`，空回退 `易语言程序`；
//   - FileDescription = 工程 `描述`，空回退 `易语言程序`；
//   - 作者非空时 CompanyName = 作者、LegalCopyright = 作者 + " 版权所有"，
//     作者为空时不写 CompanyName、LegalCopyright 用固定串；
//   - dwFileType EXE=1 / DLL=2；`-ver` 仅覆盖 4 段版本号。
struct WindowVersion {
    std::uint16_t major = 1;
    std::uint16_t minor = 0;
    std::uint16_t build = 0;
    std::uint16_t revision = 0;
    std::string file_description;  // 工程描述（空回退 易语言程序）
    std::string product_name;      // 工程名称（空回退 易语言程序）
    std::string company_name;      // 工程作者（空则不写 CompanyName）
    std::uint16_t file_type = 1;   // VFT_APP=1 / VFT_DLL=2
};

struct WindowResourceStats {
    std::uint32_t icon_count = 0;   // RT_ICON 数量
    std::uint32_t icon_bytes = 0;   // 所有 RT_ICON 数据字节数
    bool used_default_icon = false; // 工程无图标，使用 ECL 默认三张图
    bool manifest = false;          // 已写 RT_MANIFEST
    bool version = false;           // 已写 RT_VERSION
    std::uint32_t version_bytes = 0; // RT_VERSION 数据字节数
};

// RT_GROUP_ICON / RT_ICON / RT_MANIFEST 的资源布局。
// 默认值 = 静态 COFF 布局（与 ECL `-s` 及 krnln_static.lib 的
// `CKrnlApp::GetDefaultIcon` 名称 "DEFAULT_ICON" 对齐）。
struct GroupIconLayout {
    // false：RT_GROUP_ICON 用字符串名 "DEFAULT_ICON"（静态）；
    // true：用数字 id（LinkImage 的 129）。
    bool numeric_group_name = false;
    std::uint16_t group_id = 0;        // numeric_group_name=true 时使用
    std::uint16_t group_language = 0;
    // 工程图标第一张 RT_ICON 的 id。静态默认 3（krnln 资源占用 1/2）；
    // Phase 2 合并的库资源若已含 RT_ICON，静态调用方必须传
    // `max(库 RT_ICON id) + 1`，否则会覆盖库图标。LinkImage 用 1。
    std::uint16_t icon_id_base = 3;
    std::uint16_t icon_language = 0;
    std::uint16_t manifest_language = 0;

    // ECL 静态编译布局（`-s`）：DEFAULT_ICON / id 3 起 / lang 0。
    static GroupIconLayout static_coff() { return GroupIconLayout{}; }
    // ECL 动态/独立布局（默认与 `-d`）：数字组 129 / id 1 起 / lang 2052。
    static GroupIconLayout link_image() {
        GroupIconLayout layout;
        layout.numeric_group_name = true;
        layout.group_id = 129;
        layout.group_language = 2052;
        layout.icon_id_base = 1;
        layout.icon_language = 2052;
        layout.manifest_language = 2052;
        return layout;
    }
};

// 把图标、清单与版本资源写入已链接的窗口 exe。ico 是 0x300 程序段 icon
// 字段原文（标准 .ico；空表示使用 ECL 默认图标）。exe_path 为 UTF-8。
common::Result<WindowResourceStats> embed_window_resources(
    std::string_view exe_path, std::span<const std::uint8_t> ico,
    const WindowVersion& version = WindowVersion{},
    const GroupIconLayout& layout = GroupIconLayout{});

// 把 RT_VERSION id 1（lang 2052）写入已生成的 DLL 产物。ECL 默认/独立
// DLL 的 `.rsrc` 只有 RT_STRING(6) id 1 与 RT_VERSION(16) id 1，无
// icon/manifest（docs/reference/dll-modes.md、b85-dll-window.md 实测）。
// 本函数只写 RT_VERSION：RT_STRING 内容本机没有 ECL 黄金样本，暂不写入
// （见 docs/backlog.md）。可在已有的 RT_RCDATA（独立 DLL 内嵌库资产）之后
// 再次调用；BeginUpdateResourceW(FALSE) 只增改自身条目，不清空其它资源。
common::Result<WindowResourceStats> embed_dll_resources(
    std::string_view exe_path,
    const WindowVersion& version = WindowVersion{});

// ---------------------------------------------------------------------------
// 支持库配套 `.res` 合并（资源 Phase 2）
//
// ECL 静态编译会把每个实际链接静态库同目录的同名 `.res` 合并成一个
// `<target>.res` 交给 link.exe（实测：krnln → 声明库 → notify 16 依赖，
// 每个库内部条目顺序保持不变）。多个库的 RT_CURSOR id 天然重叠
// （krnln 3–6、Figures 1–7、eOALib 1–21…），ECL 会在合并时把
// **全部 RT_CURSOR 按输入顺序从 1 连续重排**，并同步改写
// RT_GROUP_CURSOR 数据里的引用 id（跨语言也连续；实测 krnln 3–6→1–4、
// iext2 1–2→5–6、iext3 1–3→7–9，见 docs/reference/static-lib-resources.md）。
//
// 其它资源（类型/名字/语言）原样保留；重复 `(TYPE,NAME,LANG)` 的处理：
// 实测 ECL 对重复项是“先到先得、后者丢弃”：krnln + iext6 的
// RT_DIALOG 30721 完全相同，ECL 只保留一份并链接成功；krnln +
// PhoneCortrol 的 RT_GROUP_CURSOR 30977 被丢弃后，PhoneCortrol 的
// RT_CURSOR 1/2 未参与重排，与 krnln 重排后的 1/2 冲突，ECL 自己也会在
// CVTRES 阶段 `CVT1100: duplicate resource -- type:CURSOR, name:1` 失败。
// 本实现的策略：完全相同的重复条目跳过（与 ECL 一致）；同名但内容不同
// 视为不可自动消解的冲突，直接报错，避免把注定失败的 .res 交给 link.exe。
// 本函数只合并库资源，不追加工程图标/manifest（仍由 W25 链接后写入）。
// ---------------------------------------------------------------------------

struct LibraryResourceMergeStats {
    std::uint32_t input_files = 0;      // 实际读取的 .res 文件数（去重后）
    std::uint32_t entry_count = 0;      // 合并后的条目数
    std::uint32_t cursor_count = 0;     // 输入中的 RT_CURSOR 条目数
    std::uint32_t group_cursor_count = 0;  // RT_GROUP_CURSOR 条目数
    std::uint32_t renumbered_cursors = 0;  // 重排后 id 发生变化的光标数
    std::uint32_t duplicate_skipped = 0;   // 完全相同而跳过的重复条目
    std::uint32_t max_icon_id = 0;      // 输入中最大的 RT_ICON id（0=无）
    std::vector<std::string> warnings;  // 非致命问题（无法重排的引用等）
};

struct MergedLibraryResources {
    std::vector<std::uint8_t> bytes;  // 合并后的完整 VC .res
    LibraryResourceMergeStats stats;
};

// 合并支持库 `.res`。res_paths 顺序即 ECL 的库链接顺序（krnln 在前）。
// 空路径跳过；同一路径（大小写不敏感）只处理一次。
common::Result<MergedLibraryResources> merge_library_resource_files(
    const std::vector<std::string>& res_paths);

// 同上，并把结果写到 output_path（调用方负责临时目录与清理）。
common::Result<LibraryResourceMergeStats>
merge_library_resource_files_to_file(
    const std::vector<std::string>& res_paths, std::string_view output_path);

}  // namespace ecxx::window
