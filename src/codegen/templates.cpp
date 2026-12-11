// ecxx — ECL 空工程模板（T1–T10）实现
#include "codegen/templates.h"

#include "codegen/coff.h"
#include "common/encoding.h"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ecxx::codegen {
namespace {

// 支持 string_view 异构查找的字符串哈希/比较（重定位符号名驻留表）。
struct TransparentStringHash {
    using is_transparent = void;
    std::size_t operator()(std::string_view text) const noexcept {
        return std::hash<std::string_view>{}(text);
    }
};
struct TransparentStringEqual {
    using is_transparent = void;
    bool operator()(std::string_view left,
                    std::string_view right) const noexcept {
        return left == right;
    }
};

// T1 .drectve：20B 固定，来源 01_empty_a.obj 节 0 / obj-templates §2。
constexpr std::uint8_t kDrectve[] = {
    0x2D, 0x64, 0x65, 0x66, 0x61, 0x75, 0x6C, 0x74, 0x6C, 0x69,
    0x62, 0x3A, 0x4F, 0x4C, 0x44, 0x4E, 0x41, 0x4D, 0x45, 0x53,
};

// T7 loader 桩：4B 固定 `xor eax,eax; ret; nop`（obj-templates §8）。
constexpr std::uint8_t kLoaderStubs[] = {0x33, 0xC0, 0xC3, 0x90};

// T8a 空 _启动子程序：从 01_empty_a.obj .text 节 0x00..0x10 提取的 17B 用户方法。
// 其后是 2B C3（E-2 ret 桩 / NotifyFreeFunc 回调桩），因此 E = 17 + 2 = 19。
constexpr std::uint8_t kEclEmptyEcode[] = {
    0x55,             // push ebp
    0x8B, 0xEC,       // mov ebp, esp
    0xB8, 0x00, 0x00, 0x00, 0x00,  // mov eax, 0
    0xE9, 0x00, 0x00, 0x00, 0x00,  // jmp $+5
    0x8B, 0xE5,       // mov esp, ebp
    0x5D,             // pop ebp
    0xC3,             // ret
};

// T6 ehelpfn 13 项顺序（obj-templates §7）。
constexpr std::string_view kKrnlHelpers[] = {
    "_krnl_MReportError",   "_krnl_MCallDllCmd",   "_krnl_MCallLibCmd",
    "_krnl_MCallKrnlLibCmd", "_krnl_MReadProperty", "_krnl_MWriteProperty",
    "_krnl_MMalloc",        "_krnl_MRealloc",       "_krnl_MFree",
    "_krnl_MExitProcess",   "_krnl_MMessageLoop",   "_krnl_MLoadBeginWin",
    "_krnl_MOtherHelp",
};

// T7 loader 前缀；LoadLibrary/GetProcAddress 在 +0，FreeLibrary 在 +2。
constexpr std::string_view kLoaderPrefixes[] = {
    "com", "cominf", "ocx", "odbcdb", "mp3",
};

void set_u32(std::vector<std::uint8_t>& data, std::size_t offset,
             std::uint32_t value) {
    data[offset] = static_cast<std::uint8_t>(value & 0xFF);
    data[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    data[offset + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    data[offset + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
}

void append_u32(std::vector<std::uint8_t>& data, std::uint32_t value) {
    data.push_back(static_cast<std::uint8_t>(value & 0xFF));
    data.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
    data.push_back(static_cast<std::uint8_t>((value >> 16) & 0xFF));
    data.push_back(static_cast<std::uint8_t>((value >> 24) & 0xFF));
}

// W35a：模板附加数据节里名为 "econst" 的节长度（0 表示无文本常量）。
std::uint32_t econst_section_size(const MinimalTemplateOptions& options) {
    for (const MinimalDataSection& section : options.extra_data_sections) {
        if (section.name == "econst") {
            return static_cast<std::uint32_t>(section.data.size());
        }
    }
    return 0;
}

// W22：eapp DLL 命令表布局（相对 ___eapp_info 基址）。
//   +0x28 N
//   +0x2c DIR32 dllfiles（N×4B 模块名指针）
//   +0x30 DIR32 dllcmds（N×4B 函数名指针）
//   +0x34 起：dllfiles 数组、dllcmds 数组、模块名串区、函数名串区。
struct DllTableLayout {
    std::uint32_t files_offset = 0;
    std::uint32_t cmds_offset = 0;
    std::vector<std::uint32_t> file_name_offsets;
    std::vector<std::uint32_t> cmd_name_offsets;
};

// T2 ___eapp_info：52B。有文本常量时 +0x10 重定位到 econst 节、
// +0x14 写节长度；_krnl_MFree 靠该区间跳过常量指针。
// W22：N>0 时在 52B 之后追加 DLL 命令表（N=0 保持逐字节不变）。
common::Result<std::vector<std::uint8_t>> make_eapp_info(
    const MinimalTemplateOptions& options, std::uint32_t eform_size,
    std::uint32_t library_count, DllTableLayout* dll_layout) {
    std::vector<std::uint8_t> data(52, 0);
    set_u32(data, 0x00, 3);   // +0 结构版本
    set_u32(data, 0x04, options.dll ? 1 : 0);  // +4 EXE=0 / DLL=1
    set_u32(data, 0x08, options.head0);  // +8 程序段头（console 0）
    // +0x0c DIR32 ecode（重定位）
    // +0x10 DIR32 econst：无 econst 节时保持 0 且不重定位
    set_u32(data, 0x14, econst_section_size(options));  // +0x14 econst 长度
    // +0x18 DIR32 eform（重定位）
    set_u32(data, 0x1c, eform_size);  // +0x1c eform 长度
    set_u32(data, 0x20, library_count);  // +0x20 库数
    // +0x24 DIR32 libinfos（重定位）

    const std::vector<DllCallEntry>& calls = options.dll_calls;
    if (calls.empty()) return data;
    const std::size_t count = calls.size();
    const std::uint32_t files_offset = 52;
    const std::uint32_t cmds_offset =
        files_offset + static_cast<std::uint32_t>(4 * count);
    std::vector<std::uint8_t> strings;
    std::vector<std::uint32_t> file_offsets(count, 0);
    std::vector<std::uint32_t> cmd_offsets(count, 0);
    const std::uint32_t strings_base =
        cmds_offset + static_cast<std::uint32_t>(4 * count);
    // 模块名区（含空模块名的单个 NUL），随后函数名区。
    for (std::size_t i = 0; i < count; ++i) {
        auto name = common::utf8_to_gbk(calls[i].dll_name);
        if (!name.ok()) {
            return common::Status::failure(
                "eapp: DLL 模块名 GBK 编码失败: " + calls[i].dll_name);
        }
        file_offsets[i] =
            strings_base + static_cast<std::uint32_t>(strings.size());
        strings.insert(strings.end(), name.value().begin(), name.value().end());
        strings.push_back(0);
    }
    for (std::size_t i = 0; i < count; ++i) {
        std::string_view func = calls[i].func_name;
        if (!func.empty() && func.front() == '@') func.remove_prefix(1);
        auto name = common::utf8_to_gbk(std::string(func));
        if (!name.ok()) {
            return common::Status::failure(
                "eapp: DLL 函数名 GBK 编码失败: " + calls[i].func_name);
        }
        cmd_offsets[i] =
            strings_base + static_cast<std::uint32_t>(strings.size());
        strings.insert(strings.end(), name.value().begin(), name.value().end());
        strings.push_back(0);
    }
    data.resize(static_cast<std::size_t>(strings_base) + strings.size(), 0);
    set_u32(data, 0x28, static_cast<std::uint32_t>(count));  // +0x28 N
    // +0x2c/+0x30 指针由重定位填写。
    // 字符串区（模块名后接函数名）写入表尾。
    for (std::size_t i = 0; i < strings.size(); ++i) {
        data[strings_base + i] = strings[i];
    }
    if (dll_layout != nullptr) {
        dll_layout->files_offset = files_offset;
        dll_layout->cmds_offset = cmds_offset;
        dll_layout->file_name_offsets = std::move(file_offsets);
        dll_layout->cmd_name_offsets = std::move(cmd_offsets);
    }
    return data;
}

// 确定本轮模板使用的支持库集合：空时用单个 krnln 默认描述（保持 W16a
// 空工程 OBJ 逐字节不变）。
std::vector<StaticLibraryInfo> effective_libraries(
    const MinimalTemplateOptions& options) {
    std::vector<StaticLibraryInfo> libraries = options.libraries;
    if (libraries.empty()) {
        StaticLibraryInfo krnln = default_krnln_library();
        krnln.command_symbols = options.command_symbols;
        libraries.push_back(std::move(krnln));
        return libraries;
    }
    // 命令符号目前全部来自 krnln；首个 krnln 条目为空时并入。
    if (libraries.front().command_symbols.empty() &&
        !options.command_symbols.empty()) {
        libraries.front().command_symbols = options.command_symbols;
    }
    return libraries;
}

// T3 libinfos：N 个指针 + N×144B 记录。记录字段来自工程支持库元数据。
std::vector<std::uint8_t> make_libinfos(
    const std::vector<StaticLibraryInfo>& libraries) {
    const std::size_t count = libraries.size();
    std::vector<std::uint8_t> data(4 * count + 144 * count, 0);
    for (std::size_t i = 0; i < count; ++i) {
        const StaticLibraryInfo& lib = libraries[i];
        const std::size_t base = 4 * count + 144 * i;
        set_u32(data, base + 0x00, lib.format_version);  // 版本日期
        // +0x04 DIR32 lib<i>_guid（重定位）
        set_u32(data, base + 0x08, static_cast<std::uint32_t>(lib.major));
        set_u32(data, base + 0x0c, static_cast<std::uint32_t>(lib.minor));
        set_u32(data, base + 0x10, static_cast<std::uint32_t>(lib.build));
        set_u32(data, base + 0x14,
                static_cast<std::uint32_t>(lib.req_sys_major));
        set_u32(data, base + 0x18,
                static_cast<std::uint32_t>(lib.req_sys_minor));
        set_u32(data, base + 0x1c,
                static_cast<std::uint32_t>(lib.req_krnl_major));
        set_u32(data, base + 0x20,
                static_cast<std::uint32_t>(lib.req_krnl_minor));
        // +0x24 DIR32 lib<i>_name（重定位）
        set_u32(data, base + 0x28,
                static_cast<std::uint32_t>(lib.language));
        set_u32(data, base + 0x2c, 0);
        set_u32(data, base + 0x30, lib.state);
        set_u32(data, base + 0x54, lib.type_count);
        // +0x58 DIR32 typeinfos + 本库切片字节偏移（加数写在数据区）。
        set_u32(data, base + 0x58, lib.typeinfo_base * 56u);
        set_u32(data, base + 0x5c, 0);  // 类别数（静态裁剪）
        set_u32(data, base + 0x60, 0);
        set_u32(data, base + 0x64,
                static_cast<std::uint32_t>(lib.command_symbols.size()));
        set_u32(data, base + 0x68, 0);
        // +0x6c cmdfuncs 指针：命令数 0 时不重定位
        set_u32(data, base + 0x70, 0);
        set_u32(data, base + 0x74, 0);
        // +0x78 DIR32 notify（重定位）
        set_u32(data, base + 0x7c, 0);
        set_u32(data, base + 0x80, 0);
        set_u32(data, base + 0x84, 0);
        set_u32(data, base + 0x88, 0);
        set_u32(data, base + 0x8c, 0);
    }
    return data;
}

// T4 libinfos_ext：每个库 [GUID][NUL][GBK 名][NUL]。
struct LibraryExtLayout {
    std::uint32_t guid_offset = 0;
    std::uint32_t name_offset = 0;
};

common::Result<std::vector<std::uint8_t>> make_libinfos_ext(
    const std::vector<StaticLibraryInfo>& libraries,
    std::vector<LibraryExtLayout>& layout) {
    std::vector<std::uint8_t> data;
    layout.assign(libraries.size(), {});
    for (std::size_t i = 0; i < libraries.size(); ++i) {
        const StaticLibraryInfo& lib = libraries[i];
        layout[i].guid_offset = static_cast<std::uint32_t>(data.size());
        data.insert(data.end(), lib.guid.begin(), lib.guid.end());
        data.push_back(0);
        layout[i].name_offset = static_cast<std::uint32_t>(data.size());
        auto name_gbk = common::utf8_to_gbk(lib.display_name);
        if (!name_gbk.ok()) {
            return common::Status::failure(
                "libinfo: 支持库名 GBK 编码失败: " + lib.short_name);
        }
        data.insert(data.end(), name_gbk.value().begin(),
                    name_gbk.value().end());
        data.push_back(0);
    }
    return data;
}

// T8b _EStartup：49B 固定序列（动态后端启用时在 fninit 后插入 5B
// `call ecxx_dyn_startup`；调试版再插入 5B `call _ecxx_debug_startup`）；
// E = ecode 节内区域长度（用户方法 + 2）。
std::vector<std::uint8_t> make_startup(
    std::uint32_t startup_offset, bool dynamic_loader, bool debug_loader,
    bool skip_message_loop,
    const std::vector<std::uint32_t>& module_startup_offsets,
    std::uint32_t cleanup_callback_offset,
    std::uint32_t init_fragment_offset, bool dll) {
    std::vector<std::uint8_t> code;
    // 每个模块启动方法 5B `call rel32`；插在 `call ecode` 之前，thunk
    // 偏移随之整体后移。
    const std::uint32_t module_shift =
        5u * static_cast<std::uint32_t>(module_startup_offsets.size());
    code.reserve(59 + module_shift);
    const std::uint32_t thunk_shift =
        (dynamic_loader ? 5u : 0u) + (debug_loader ? 5u : 0u);
    auto emit_call = [&](std::uint32_t target_absolute) {
        const std::uint32_t instruction_absolute =
            startup_offset + static_cast<std::uint32_t>(code.size());
        code.push_back(0xE8);
        const std::int64_t displacement =
            static_cast<std::int64_t>(target_absolute) -
            static_cast<std::int64_t>(instruction_absolute + 5);
        append_u32(code, static_cast<std::uint32_t>(displacement));
    };

    code.push_back(0xB8);  // mov eax, 6 (MOtherHelp InitUserProgram)
    append_u32(code, 6);
    emit_call(startup_offset + 55 + thunk_shift + module_shift);  // MOtherHelp
    code.push_back(0xFC);  // cld
    code.push_back(0xDB);  // fninit
    code.push_back(0xE3);
    if (dynamic_loader) {
        // call ecxx_dyn_startup（rel32 由重定位回填；失败时桩内 ExitProcess）。
        code.push_back(0xE8);
        append_u32(code, 0);
    }
    if (debug_loader) {
        // call _ecxx_debug_startup（rel32 由重定位回填；安装错误管理器/UEF）。
        code.push_back(0xE8);
        append_u32(code, 0);
    }
    // B98-R6：ECL 静态 `_EStartup` 在 cld;fninit 后调用 eager 全局初始化
    // 片段（ECL `-s` c_order3 实测 call ecode+0x255）；无片段时保持 E-2
    // ret 桩。两者都是 5B `call rel32`，启动桩长度/后续偏移不变。
    emit_call(init_fragment_offset != 0xFFFFFFFFu ? init_fragment_offset
                                                  : startup_offset - 2);
    code.push_back(0x68);            // push ecode+<cleanup>
    append_u32(code, cleanup_callback_offset == 0xFFFFFFFFu
                         ? startup_offset - 1
                         : cleanup_callback_offset);
    code.push_back(0xB8);            // mov eax, 3
    append_u32(code, 3);
    emit_call(startup_offset + 55 + thunk_shift + module_shift);  // MOtherHelp
    code.push_back(0x83);            // add esp, 4
    code.push_back(0xC4);
    code.push_back(0x04);
    // C18-7：ECL 启动顺序——先按 0x0C 模块记录顺序调用直接引入模块的
    // `_启动子程序`，再调用消费者启动方法。目标为 ecode 节内偏移。
    for (const std::uint32_t target : module_startup_offsets) {
        emit_call(target);
    }
    emit_call(0);                    // call ecode
    if (skip_message_loop) {
        // R15-13：合成启动的 ecode 包装已按 ECL `_EStartup` 顺序调用
        // `_krnl_MLoadBeginWin(tag)` + `_krnl_MMessageLoop()`；此处用 NOP
        // 占位保持启动桩 49B 与 thunk 偏移不变。显式启动方法仍走下面
        // 的 MMessageLoop（ECL 同样在 ecode 返回后调用）。
        code.insert(code.end(), 5, 0x90);
    } else {
        emit_call(startup_offset + 49 + thunk_shift + module_shift);  // MMessageLoop
    }
    // W36b：DLL 的 `_EStartup` 是 MFC `_DllMain@12` 经
    // `CKrnlApp::InitInstance` 的返回值（`krnl2.obj` 末尾
    // `call _EStartup; mov [ebp-4],eax; ...; mov eax,[ebp-4]`），
    // 返回 0 会让 DllMain 返回 FALSE、LoadLibrary 报 1114。ECL 的
    // `_EStartup` 以 `mov eax,1; ret` 结尾；这里用等长 3B
    // `mov al,1; ret` 保持 49B 启动桩布局与 thunk 偏移不变。
    // exe 的 `_EStartup` 返回值不参与 WinMain 结果，保持原 `xor eax,eax`。
    if (dll) {
        code.push_back(0xB0);  // mov al, 1
        code.push_back(0x01);
    } else {
        code.push_back(0x33);  // xor eax, eax
        code.push_back(0xC0);
    }
    code.push_back(0xC3);  // ret
    return code;
}

void append_thunk(std::vector<std::uint8_t>& code, std::uint32_t ehelpfn_offset) {
    code.push_back(0xFF);
    code.push_back(0x25);
    append_u32(code, ehelpfn_offset);
}

}  // namespace

std::span<const std::uint8_t> ecl_empty_ecode() {
    return std::span<const std::uint8_t>(kEclEmptyEcode,
                                         sizeof(kEclEmptyEcode));
}

namespace {

common::Result<MinimalObject> emit_minimal_object_impl(
    MinimalTemplateOptions& options) {
    std::vector<std::uint8_t> user_code;
    bool from_ecl = false;
    if (!options.user_code.empty()) {
        // 全量发射（--no-prune）时 user_code 可达数百 MB；移动而不是复制。
        user_code = std::move(options.user_code);
    } else if (options.use_ecl_empty_code) {
        user_code.assign(std::begin(kEclEmptyEcode), std::end(kEclEmptyEcode));
        from_ecl = true;
    } else {
        user_code.push_back(0xC3);  // 兜底：单字节 ret
    }

    const std::uint32_t ecode_region =
        static_cast<std::uint32_t>(user_code.size() + 2);

    const std::uint32_t module_shift =
        5u * static_cast<std::uint32_t>(
                 options.module_startup_offsets.size());
    const std::size_t user_code_size = user_code.size();
    const std::size_t fragment_bytes =
        options.init_fragment.size() + options.cleanup_fragment.size() +
        options.ecode_tail.size();
    std::vector<std::uint8_t> ecode = std::move(user_code);
    ecode.reserve(ecode_region + fragment_bytes + 49 + 12 + module_shift +
                  (options.dll ? 24u : 0u));
    ecode.push_back(0xC3);  // E-2 ret 桩
    ecode.push_back(0xC3);  // NotifyFreeFunc 回调桩
    // B98-R6：eager 全局 init/cleanup 片段紧随 `C3 C3`（ProgramObject 按
    // 同一布局回填片段内方法 REL32，偏移 = user_code.size()+2）。
    std::uint32_t init_fragment_offset = 0xFFFFFFFFu;
    if (!options.init_fragment.empty()) {
        init_fragment_offset = static_cast<std::uint32_t>(ecode.size());
        ecode.insert(ecode.end(), options.init_fragment.begin(),
                     options.init_fragment.end());
    }
    if (!options.cleanup_fragment.empty()) {
        ecode.insert(ecode.end(), options.cleanup_fragment.begin(),
                     options.cleanup_fragment.end());
    }
    if (!options.ecode_tail.empty()) {
        ecode.insert(ecode.end(), options.ecode_tail.begin(),
                     options.ecode_tail.end());
    }
    const std::uint32_t startup_offset =
        static_cast<std::uint32_t>(ecode.size());
    const std::vector<std::uint8_t> startup = make_startup(
        startup_offset, options.dynamic_loader_entry,
        options.debug_loader_entry, options.skip_message_loop,
        options.module_startup_offsets, options.cleanup_callback_offset,
        init_fragment_offset, options.dll);
    ecode.insert(ecode.end(), startup.begin(), startup.end());
    append_thunk(ecode, 0x28);  // MMessageLoop
    append_thunk(ecode, 0x30);  // MOtherHelp
    // 批 74 / 批 98（B98-2）/ W36b：DLL 入口 `_DllMain@12`。
    // 默认 VC6 静态 DLL（emit_custom_dllmain=false）不生成入口：链接参数带
    // `/INCLUDE:__afxForceUSRDLL`，`nafxcw:dllmodul.obj` 的 `_DllMain@12`
    // 被选中并在 attach 执行 `AfxWinInit→CKrnlApp::InitInstance→_EStartup`、
    // detach 执行 `ExitInstance/AfxWinTerm/AfxTermLocalData`；本 OBJ 再定义
    // 会 LNK2005（vc6-linker-mfc.md §3.4）。
    // legacy VC2010 profile（emit_custom_dllmain=true）保留 B98-2 行为：
    //   PROCESS_ATTACH(1)  → `_EStartup`
    //   PROCESS_DETACH(0)  → 逐槽清理回调（返回槽/&方法槽）
    //   THREAD_*           → 无操作
    // 其余 reason 直接返回 TRUE。
    std::uint32_t dllmain_offset = 0;
    if (options.dll && options.emit_custom_dllmain) {
        dllmain_offset = static_cast<std::uint32_t>(ecode.size());
        const auto emit_local_call = [&](std::uint32_t target_offset) {
            const std::uint32_t instruction =
                static_cast<std::uint32_t>(ecode.size());
            ecode.push_back(0xE8);
            append_u32(ecode, static_cast<std::uint32_t>(
                                  static_cast<std::int32_t>(
                                      target_offset - (instruction + 5))));
        };
        const auto emit_return_true = [&]() {
            ecode.push_back(0xB8);  // mov eax,1
            append_u32(ecode, 1);
            ecode.push_back(0xC2);  // ret 12
            ecode.push_back(0x0C);
            ecode.push_back(0x00);
        };
        ecode.push_back(0x8B);  // mov eax,[esp+8]（reason）
        ecode.push_back(0x44);
        ecode.push_back(0x24);
        ecode.push_back(0x08);
        ecode.push_back(0x83);  // cmp eax,1
        ecode.push_back(0xF8);
        ecode.push_back(0x01);
        const std::size_t attach_jump = ecode.size();
        ecode.push_back(0x74);  // je attach
        ecode.push_back(0x00);
        ecode.push_back(0x85);  // test eax,eax
        ecode.push_back(0xC0);
        const std::size_t detach_jump = ecode.size();
        ecode.push_back(0x74);  // je detach（reason == 0）
        ecode.push_back(0x00);
        emit_return_true();
        const std::size_t attach_at = ecode.size();
        ecode.push_back(0x60);  // pusha
        emit_local_call(startup_offset);  // call _EStartup
        ecode.push_back(0x61);  // popa
        emit_return_true();
        const std::size_t detach_at = ecode.size();
        ecode.push_back(0x60);  // pusha
        // 清理回调（ecode 内偏移；无槽时为 E-1 的 C3 ret 桩，无害）。
        emit_local_call(options.cleanup_callback_offset == 0xFFFFFFFFu
                            ? startup_offset - 1
                            : options.cleanup_callback_offset);
        ecode.push_back(0x61);  // popa
        emit_return_true();
        ecode[attach_jump + 1] = static_cast<std::uint8_t>(
            static_cast<std::int8_t>(static_cast<std::int64_t>(attach_at) -
                                     static_cast<std::int64_t>(
                                         attach_jump + 2)));
        ecode[detach_jump + 1] = static_cast<std::uint8_t>(
            static_cast<std::int8_t>(static_cast<std::int64_t>(detach_at) -
                                     static_cast<std::int64_t>(
                                         detach_jump + 2)));
    }

    CoffWriter writer;
    const std::vector<std::uint8_t> eform =
        options.eform.empty() ? std::vector<std::uint8_t>(4, 0)
                              : options.eform;
    std::vector<StaticLibraryInfo> libraries = effective_libraries(options);
    std::uint32_t total_types = 0;
    std::vector<std::uint32_t> type_bases(libraries.size(), 0);
    for (std::size_t i = 0; i < libraries.size(); ++i) {
        type_bases[i] = total_types;
        total_types += libraries[i].type_count;
    }
    if (total_types == 0) total_types = 51;
    std::vector<std::uint8_t> typeinfos;
    if (options.typeinfos.empty()) {
        typeinfos.assign(static_cast<std::size_t>(total_types) * 56, 0);
    } else {
        if (options.typeinfos.size() !=
            static_cast<std::size_t>(total_types) * 56) {
            return common::Status::failure(
                "typeinfos: 尺寸 " +
                std::to_string(options.typeinfos.size()) +
                " 与支持库类型总数 " + std::to_string(total_types) +
                "×56 不一致");
        }
        typeinfos = options.typeinfos;
    }
    for (std::size_t i = 0; i < libraries.size(); ++i) {
        libraries[i].typeinfo_base = type_bases[i];
    }
    std::vector<LibraryExtLayout> ext_layout;
    auto libext = make_libinfos_ext(libraries, ext_layout);
    if (!libext.ok()) return libext.status();

    const std::uint32_t sec_drectve = writer.add_section(
        ".drectve", kCoffSectionDrectve, kDrectve);
    DllTableLayout dll_layout;
    auto eapp = make_eapp_info(options, static_cast<std::uint32_t>(eform.size()),
                               static_cast<std::uint32_t>(libraries.size()),
                               &dll_layout);
    if (!eapp.ok()) return eapp.status();
    const std::uint32_t sec_eapp = writer.add_section(
        ".rdata", kCoffSectionRData, eapp.value());
    const std::uint32_t sec_libinfos = writer.add_section(
        ".rdata", kCoffSectionRData, make_libinfos(libraries));
    const std::uint32_t sec_libext = writer.add_section(
        ".rdata", kCoffSectionRData, libext.value());
    const std::uint32_t sec_typeinfos = writer.add_section(
        ".rdata", kCoffSectionRData, typeinfos);
    const std::uint32_t sec_typeextra = writer.add_section(
        ".rdata", kCoffSectionRData, options.typeinfos_extra);
    const std::vector<std::uint8_t> ehelpfn(13 * 4, 0);
    const std::uint32_t sec_ehelpfn = writer.add_section(
        ".rdata", kCoffSectionRData, ehelpfn);
    const std::uint32_t sec_loader = writer.add_section(
        ".text", kCoffSectionText, kLoaderStubs);
    const std::uint32_t sec_ecode =
        writer.add_section(".text", kCoffSectionText, std::move(ecode));
    const std::uint32_t sec_eform =
        writer.add_section(".rdata", kCoffSectionRData, eform);
    std::vector<std::uint32_t> cmdfunc_sections(libraries.size(), 0);
    for (std::size_t i = 0; i < libraries.size(); ++i) {
        if (libraries[i].command_symbols.empty()) continue;
        const std::vector<std::uint8_t> cmdfuncs(
            libraries[i].command_symbols.size() * 4, 0);
        cmdfunc_sections[i] = writer.add_section(
            ".rdata", kCoffSectionRData, cmdfuncs);
    }

    // W17：附加数据节及其外部符号（全局/程序集成员变量）。
    std::unordered_map<std::string, std::uint32_t, TransparentStringHash,
                       TransparentStringEqual>
        extra_symbols;
    std::uint32_t econst_symbol = kCoffInvalidIndex;
    struct PendingDataRelocation {
        std::uint32_t section = 0;
        MinimalDataRelocation relocation;
    };
    std::vector<PendingDataRelocation> pending_data_relocations;
    for (MinimalDataSection& extra : options.extra_data_sections) {
        const std::uint32_t section = writer.add_section(
            extra.name, extra.characteristics, std::move(extra.data));
        for (const MinimalDataSymbol& symbol : extra.symbols) {
            const std::uint32_t index = writer.add_symbol(
                symbol.name, static_cast<std::int32_t>(section), symbol.offset,
                kCoffTypeNone, kCoffStorageExternal);
            extra_symbols.emplace(symbol.name, index);
        }
        // CLASS-MODEL 2b-1：vtable 槽重定位的符号（`ecode`）在数据节之后
        // 才注册，先挂起，等节符号齐备后统一解析。
        for (const MinimalDataRelocation& relocation : extra.relocations) {
            pending_data_relocations.push_back(
                PendingDataRelocation{section, relocation});
        }
        if (extra.name == "econst") {
            // W35a：节首符号，供 ___eapp_info +0x10 的 DIR32 重定位使用。
            econst_symbol = writer.add_symbol(
                "econst", static_cast<std::int32_t>(section), 0,
                kCoffTypeNone, kCoffStorageExternal);
            extra_symbols.emplace("econst", econst_symbol);
        }
    }

    // 未定义外部符号：库提供的 notify 入口（每库一个）。
    std::vector<std::uint32_t> notify_symbols(libraries.size(),
                                              kCoffInvalidIndex);
    for (std::size_t i = 0; i < libraries.size(); ++i) {
        notify_symbols[i] = writer.find_symbol(libraries[i].notify_symbol);
        if (notify_symbols[i] == kCoffInvalidIndex) {
            notify_symbols[i] = writer.add_symbol(
                libraries[i].notify_symbol, 0, 0, kCoffTypeFunction,
                kCoffStorageExternal);
        }
    }
    std::uint32_t krnl_symbols[13] = {};
    for (std::size_t i = 0; i < 13; ++i) {
        krnl_symbols[i] = writer.add_symbol(std::string(kKrnlHelpers[i]), 0, 0,
                                            kCoffTypeFunction,
                                            kCoffStorageExternal);
    }

    // 本 OBJ 定义的数据/代码符号。静态符号只服务本对象内重定位。
    const std::uint32_t eapp_symbol = writer.add_symbol(
        "___eapp_info", static_cast<std::int32_t>(sec_eapp), 0, kCoffTypeNone,
        kCoffStorageExternal);
    // W22：___eapp_info 后的 DLL 命令表符号（全部为本 OBJ 静态符号）。
    std::uint32_t dllfiles_symbol = kCoffInvalidIndex;
    std::uint32_t dllcmds_symbol = kCoffInvalidIndex;
    std::vector<std::uint32_t> dllfile_symbols(options.dll_calls.size(),
                                               kCoffInvalidIndex);
    std::vector<std::uint32_t> dllcmd_symbols(options.dll_calls.size(),
                                              kCoffInvalidIndex);
    if (!options.dll_calls.empty()) {
        dllfiles_symbol = writer.add_symbol(
            "dllfiles", static_cast<std::int32_t>(sec_eapp),
            dll_layout.files_offset, kCoffTypeNone, kCoffStorageStatic);
        dllcmds_symbol = writer.add_symbol(
            "dllcmds", static_cast<std::int32_t>(sec_eapp),
            dll_layout.cmds_offset, kCoffTypeNone, kCoffStorageStatic);
        for (std::size_t i = 0; i < options.dll_calls.size(); ++i) {
            dllfile_symbols[i] = writer.add_symbol(
                "dllfile" + std::to_string(i),
                static_cast<std::int32_t>(sec_eapp),
                dll_layout.file_name_offsets[i], kCoffTypeNone,
                kCoffStorageStatic);
            dllcmd_symbols[i] = writer.add_symbol(
                "dllcmd" + std::to_string(i),
                static_cast<std::int32_t>(sec_eapp),
                dll_layout.cmd_name_offsets[i], kCoffTypeNone,
                kCoffStorageStatic);
        }
    }
    const std::uint32_t libinfos_symbol = writer.add_symbol(
        "libinfos", static_cast<std::int32_t>(sec_libinfos), 0, kCoffTypeNone,
        kCoffStorageStatic);
    std::vector<std::uint32_t> libinfo_symbols(libraries.size(),
                                               kCoffInvalidIndex);
    const std::size_t record_base = 4 * libraries.size();
    for (std::size_t i = 0; i < libraries.size(); ++i) {
        libinfo_symbols[i] = writer.add_symbol(
            "libinfo" + std::to_string(i), static_cast<std::int32_t>(sec_libinfos),
            static_cast<std::uint32_t>(record_base + 144 * i), kCoffTypeNone,
            kCoffStorageStatic);
    }
    const std::uint32_t libext_symbol = writer.add_symbol(
        "libinfos_ext", static_cast<std::int32_t>(sec_libext), 0,
        kCoffTypeNone, kCoffStorageStatic);
    std::vector<std::uint32_t> guid_symbols(libraries.size(),
                                            kCoffInvalidIndex);
    std::vector<std::uint32_t> name_symbols(libraries.size(),
                                            kCoffInvalidIndex);
    for (std::size_t i = 0; i < libraries.size(); ++i) {
        guid_symbols[i] = writer.add_symbol(
            "lib" + std::to_string(i) + "_guid",
            static_cast<std::int32_t>(sec_libext), ext_layout[i].guid_offset,
            kCoffTypeNone, kCoffStorageStatic);
        name_symbols[i] = writer.add_symbol(
            "lib" + std::to_string(i) + "_name",
            static_cast<std::int32_t>(sec_libext), ext_layout[i].name_offset,
            kCoffTypeNone, kCoffStorageStatic);
    }
    const std::uint32_t typeinfos_symbol = writer.add_symbol(
        "typeinfos", static_cast<std::int32_t>(sec_typeinfos), 0,
        kCoffTypeNone, kCoffStorageStatic);
    const std::uint32_t typeextra_symbol = writer.add_symbol(
        "typeinfos_extra", static_cast<std::int32_t>(sec_typeextra), 0,
        kCoffTypeNone, kCoffStorageStatic);
    const std::uint32_t ehelpfn_symbol = writer.add_symbol(
        "ehelpfn", static_cast<std::int32_t>(sec_ehelpfn), 0, kCoffTypeNone,
        kCoffStorageStatic);
    std::vector<std::uint32_t> cmdfuncs_symbols(libraries.size(),
                                                kCoffInvalidIndex);
    for (std::size_t i = 0; i < libraries.size(); ++i) {
        if (cmdfunc_sections[i] == 0) continue;
        cmdfuncs_symbols[i] = writer.add_symbol(
            "lib" + std::to_string(i) + "_cmdfuncs",
            static_cast<std::int32_t>(cmdfunc_sections[i]), 0, kCoffTypeNone,
            kCoffStorageStatic);
    }

    // T7 15 个重叠 loader 桩符号。
    for (const std::string_view prefix : kLoaderPrefixes) {
        const std::string base(prefix);
        (void)writer.add_symbol("_" + base + "_LoadLibrary",
                                static_cast<std::int32_t>(sec_loader), 0,
                                kCoffTypeFunction, kCoffStorageExternal);
        (void)writer.add_symbol("_" + base + "_FreeLibrary",
                                static_cast<std::int32_t>(sec_loader), 2,
                                kCoffTypeFunction, kCoffStorageExternal);
        (void)writer.add_symbol("_" + base + "_GetProcAddress",
                                static_cast<std::int32_t>(sec_loader), 0,
                                kCoffTypeFunction, kCoffStorageExternal);
    }

    const std::uint32_t ecode_symbol = writer.add_symbol(
        "ecode", static_cast<std::int32_t>(sec_ecode), 0, kCoffTypeNone,
        kCoffStorageStatic);
    (void)writer.add_symbol(
        "_EStartup", static_cast<std::int32_t>(sec_ecode), startup_offset,
        kCoffTypeFunction, kCoffStorageExternal);
    const std::uint32_t eform_symbol = writer.add_symbol(
        "eform", static_cast<std::int32_t>(sec_eform), 0, kCoffTypeNone,
        kCoffStorageExternal);
    // 批 74 / B98-2 / W36b：DLL 入口与导出 thunk 符号（本 OBJ 定义的外部
    // 符号）。默认 VC6 静态 DLL 的 `_DllMain@12` 由 MFC dllmodul.obj 提供。
    if (options.dll && options.emit_custom_dllmain) {
        (void)writer.add_symbol("_DllMain@12",
                                static_cast<std::int32_t>(sec_ecode),
                                dllmain_offset, kCoffTypeFunction,
                                kCoffStorageExternal);
    }
    for (const MinimalExportSymbol& item : options.dll_exports) {
        (void)writer.add_symbol(item.symbol, static_cast<std::int32_t>(sec_ecode),
                                item.offset, kCoffTypeFunction,
                                kCoffStorageExternal);
    }

    // CLASS-MODEL 2b-1：解析挂起的数据节重定位（addend 已在 data 中）。
    for (const PendingDataRelocation& pending : pending_data_relocations) {
        std::uint32_t symbol_index = kCoffInvalidIndex;
        const auto found = extra_symbols.find(pending.relocation.symbol);
        if (found != extra_symbols.end()) {
            symbol_index = found->second;
        } else {
            symbol_index = writer.find_symbol(pending.relocation.symbol);
            if (symbol_index == kCoffInvalidIndex) {
                symbol_index = writer.add_symbol(
                    pending.relocation.symbol, 0, 0, kCoffTypeNone,
                    kCoffStorageExternal);
                extra_symbols.emplace(pending.relocation.symbol, symbol_index);
            }
        }
        if (auto status = writer.add_relocation(
                pending.section, pending.relocation.offset, symbol_index,
                pending.relocation.type);
            !status.ok()) {
            return status;
        }
    }

    (void)sec_drectve;
    (void)eapp_symbol;
    (void)libext_symbol;

    // T2 eapp_info 重定位（无 econst 节时 +0x10 保持 0）。
    if (auto status = writer.add_relocation(sec_eapp, 0x0c, ecode_symbol,
                                            kCoffRelDir32);
        !status.ok()) {
        return status;
    }
    if (econst_symbol != kCoffInvalidIndex) {
        if (auto status = writer.add_relocation(sec_eapp, 0x10, econst_symbol,
                                                kCoffRelDir32);
            !status.ok()) {
            return status;
        }
    }
    if (auto status = writer.add_relocation(sec_eapp, 0x18, eform_symbol,
                                            kCoffRelDir32);
        !status.ok()) {
        return status;
    }
    if (auto status = writer.add_relocation(sec_eapp, 0x24, libinfos_symbol,
                                            kCoffRelDir32);
        !status.ok()) {
        return status;
    }
    // W22：+0x2c/+0x30 指向 dllfiles/dllcmds 数组；每个数组项指向字符串。
    if (dllfiles_symbol != kCoffInvalidIndex) {
        if (auto status = writer.add_relocation(sec_eapp, 0x2c, dllfiles_symbol,
                                                kCoffRelDir32);
            !status.ok()) {
            return status;
        }
        if (auto status =
                writer.add_relocation(sec_eapp, 0x30, dllcmds_symbol,
                                      kCoffRelDir32);
            !status.ok()) {
            return status;
        }
        for (std::size_t i = 0; i < options.dll_calls.size(); ++i) {
            if (auto status = writer.add_relocation(
                    sec_eapp,
                    dll_layout.files_offset + static_cast<std::uint32_t>(4 * i),
                    dllfile_symbols[i], kCoffRelDir32);
                !status.ok()) {
                return status;
            }
            if (auto status = writer.add_relocation(
                    sec_eapp,
                    dll_layout.cmds_offset + static_cast<std::uint32_t>(4 * i),
                    dllcmd_symbols[i], kCoffRelDir32);
                !status.ok()) {
                return status;
            }
        }
    }

    // T3 libinfos 重定位：指针数组 + 每条 144B 记录。
    for (std::size_t i = 0; i < libraries.size(); ++i) {
        const std::uint32_t base =
            static_cast<std::uint32_t>(record_base + 144 * i);
        const struct {
            std::uint32_t offset;
            std::uint32_t symbol;
        } libinfo_relocations[] = {
            {static_cast<std::uint32_t>(4 * i), libinfo_symbols[i]},
            {base + 0x04, guid_symbols[i]},
            {base + 0x24, name_symbols[i]},
            {base + 0x58, typeinfos_symbol},
            {base + 0x78, notify_symbols[i]},
        };
        for (const auto& relocation : libinfo_relocations) {
            if (auto status = writer.add_relocation(
                    sec_libinfos, relocation.offset, relocation.symbol,
                    kCoffRelDir32);
                !status.ok()) {
                return status;
            }
        }
        if (cmdfuncs_symbols[i] != kCoffInvalidIndex) {
            if (auto status = writer.add_relocation(
                    sec_libinfos, base + 0x6c, cmdfuncs_symbols[i],
                    kCoffRelDir32);
                !status.ok()) {
                return status;
            }
            const std::vector<std::string>& symbols =
                libraries[i].command_symbols;
            for (std::size_t k = 0; k < symbols.size(); ++k) {
                std::uint32_t symbol = writer.find_symbol(symbols[k]);
                if (symbol == kCoffInvalidIndex) {
                    symbol = writer.add_symbol(symbols[k], 0, 0,
                                               kCoffTypeFunction,
                                               kCoffStorageExternal);
                }
                if (auto status = writer.add_relocation(
                        cmdfunc_sections[i], static_cast<std::uint32_t>(k * 4),
                        symbol, kCoffRelDir32);
                    !status.ok()) {
                    return status;
                }
            }
        }
    }

    // W23a：窗口类型 typeinfos 第 0 条的 4 个 DIR32。
    if (options.window_typeinfo) {
        const struct {
            std::uint32_t offset;
            std::uint32_t symbol;
        } window_relocations[] = {
            {0x00, typeextra_symbol},
            {0x04, typeextra_symbol},
            {0x28, typeextra_symbol},
        };
        for (const auto& relocation : window_relocations) {
            if (auto status = writer.add_relocation(
                    sec_typeinfos, relocation.offset, relocation.symbol,
                    kCoffRelDir32);
                !status.ok()) {
                return status;
            }
        }
        std::uint32_t interface_symbol =
            writer.find_symbol("_krnln_GetInterface_window@4");
        if (interface_symbol == kCoffInvalidIndex) {
            interface_symbol = writer.add_symbol(
                "_krnln_GetInterface_window@4", 0, 0, kCoffTypeFunction,
                kCoffStorageExternal);
        }
        if (auto status = writer.add_relocation(sec_typeinfos, 0x2c,
                                                interface_symbol,
                                                kCoffRelDir32);
            !status.ok()) {
            return status;
        }
    }

    // W23b：控件类型的 typeinfos 条目（name/egName/属性表/GetInterface）。
    // C28-2：数据型条目（Variant/Object 等）没有属性表/接口时，+0x28/+0x2c
    // 必须与 ECL 一样保持 0，因此按条目位标发重定位。
    for (const MinimalTypeInfoEntry& entry : options.control_typeinfos) {
        const std::uint32_t base = entry.index * 56;
        if (base + 56 > typeinfos.size()) continue;
        for (const std::uint32_t field : {0u, 4u}) {
            if (auto status = writer.add_relocation(
                    sec_typeinfos, base + field, typeextra_symbol,
                    kCoffRelDir32);
                !status.ok()) {
                return status;
            }
        }
        if (entry.relocate_property) {
            if (auto status = writer.add_relocation(
                    sec_typeinfos, base + 0x28, typeextra_symbol,
                    kCoffRelDir32);
                !status.ok()) {
                return status;
            }
        }
        if (!entry.relocate_interface) continue;
        std::uint32_t interface_symbol =
            writer.find_symbol(entry.interface_symbol);
        if (interface_symbol == kCoffInvalidIndex) {
            interface_symbol = writer.add_symbol(entry.interface_symbol, 0, 0,
                                                 kCoffTypeFunction,
                                                 kCoffStorageExternal);
        }
        if (auto status = writer.add_relocation(
                sec_typeinfos, base + 0x2c, interface_symbol,
                kCoffRelDir32);
            !status.ok()) {
            return status;
        }
    }

    // T6 ehelpfn：13 个 DIR32，顺序固定。
    for (std::size_t i = 0; i < 13; ++i) {
        if (auto status = writer.add_relocation(
                sec_ehelpfn, static_cast<std::uint32_t>(i * 4),
                krnl_symbols[i], kCoffRelDir32);
            !status.ok()) {
            return status;
        }
    }

    // T8b/T8c：push ecode+E-1、两个 thunk 的 ehelpfn 指针。
    // W22a1 动态后端在 fninit 后插入 5B call；W37-P1 调试版再插入 5B
    // `call _ecxx_debug_startup`，后续偏移统一 +5*dynamic + 5*debug。
    const std::uint32_t dynamic_shift =
        options.dynamic_loader_entry ? 5u : 0u;
    const std::uint32_t startup_shift =
        dynamic_shift + (options.debug_loader_entry ? 5u : 0u);
    if (options.dynamic_loader_entry) {
        std::uint32_t dyn_symbol = writer.find_symbol("_ecxx_dyn_startup");
        if (dyn_symbol == kCoffInvalidIndex) {
            dyn_symbol = writer.add_symbol("_ecxx_dyn_startup", 0, 0,
                                           kCoffTypeFunction,
                                           kCoffStorageExternal);
        }
        if (auto status = writer.add_relocation(
                sec_ecode, startup_offset + 13 + 1, dyn_symbol,
                kCoffRelRel32);
            !status.ok()) {
            return status;
        }
    }
    if (options.debug_loader_entry) {
        std::uint32_t debug_symbol =
            writer.find_symbol("_ecxx_debug_startup");
        if (debug_symbol == kCoffInvalidIndex) {
            debug_symbol = writer.add_symbol("_ecxx_debug_startup", 0, 0,
                                             kCoffTypeFunction,
                                             kCoffStorageExternal);
        }
        // 调试调用紧跟在可选动态调用之后：opcode 在 13(+5)，
        // 立即数在 14(+5)。
        if (auto status = writer.add_relocation(
                sec_ecode, startup_offset + 14 + dynamic_shift, debug_symbol,
                kCoffRelRel32);
            !status.ok()) {
            return status;
        }
    }
    if (auto status = writer.add_relocation(
            sec_ecode, startup_offset + 19 + startup_shift, ecode_symbol,
            kCoffRelDir32);
        !status.ok()) {
        return status;
    }
    if (auto status = writer.add_relocation(
            sec_ecode, startup_offset + 49 + 2 + startup_shift + module_shift,
            ehelpfn_symbol, kCoffRelDir32);
        !status.ok()) {
        return status;
    }
    if (auto status = writer.add_relocation(
            sec_ecode, startup_offset + 55 + 2 + startup_shift + module_shift,
            ehelpfn_symbol, kCoffRelDir32);
        !status.ok()) {
        return status;
    }

    // W17/W18：方法码对数据区符号 / 外部命令符号的修正。
    // 一次预留到精确条数，避免循环到 400 万条时再翻倍（32 位地址空间下
    // 全量发射容易因此 bad_alloc）。
    writer.reserve_relocations(
        sec_ecode, options.extra_code_relocations.size() + 64);
    // 每个驻留符号名只解析一次 COFF 符号下标；其余重定位走数组直取。
    std::vector<std::uint32_t> symbol_id_cache(
        options.relocation_symbol_count, kCoffInvalidIndex);
    const auto resolve_relocation_symbol =
        [&](const MinimalCodeRelocation& relocation) -> std::uint32_t {
        if (relocation.symbol_id != kCoffInvalidIndex &&
            relocation.symbol_id < symbol_id_cache.size()) {
            const std::uint32_t cached =
                symbol_id_cache[relocation.symbol_id];
            if (cached != kCoffInvalidIndex) return cached;
        }
        std::uint32_t symbol_index = kCoffInvalidIndex;
        const auto found = extra_symbols.find(relocation.symbol);
        if (found != extra_symbols.end()) {
            symbol_index = found->second;
        } else {
            // 外部符号：`_krnl_*` 已在上方登记；`_krnln_fn*` 命令符号
            // 按首次引用补一个未定义外部符号，由 krnln_static.lib 解析。
            symbol_index = writer.find_symbol(relocation.symbol);
            if (symbol_index == kCoffInvalidIndex) {
                symbol_index = writer.add_symbol(
                    std::string(relocation.symbol), 0, 0, kCoffTypeFunction,
                    kCoffStorageExternal);
            }
            // 记住符号下标，避免后续每条重定位重复按名查找
            //（全量发射有数百万条，O(n²) 会卡死）。
            extra_symbols.emplace(std::string(relocation.symbol),
                                  symbol_index);
        }
        if (relocation.symbol_id != kCoffInvalidIndex &&
            relocation.symbol_id < symbol_id_cache.size()) {
            symbol_id_cache[relocation.symbol_id] = symbol_index;
        }
        return symbol_index;
    };
    std::vector<CoffRelocation> resolved_relocations;
    resolved_relocations.reserve(options.extra_code_relocations.size());
    for (const MinimalCodeRelocation& relocation :
         options.extra_code_relocations) {
        resolved_relocations.push_back(
            {relocation.offset, resolve_relocation_symbol(relocation),
             relocation.type});
    }
    if (auto status =
            writer.append_relocations(sec_ecode, resolved_relocations);
        !status.ok()) {
        return status;
    }
    std::vector<CoffRelocation>().swap(resolved_relocations);
    // 重定位已写入 CoffWriter；释放模板侧的大表（全量发射约百万级），
    // 给 serialize 的输出缓冲腾出地址空间。
    std::vector<MinimalCodeRelocation>().swap(options.extra_code_relocations);

    auto serialized = writer.serialize();
    if (!serialized.ok()) return serialized.status();
    MinimalObject result;
    result.object = serialized.take();
    result.info.ecode_user_size = user_code_size;
    result.info.ecode_region_size = ecode_region;
    result.info.startup_offset = startup_offset;
    result.info.ecode_from_ecl = from_ecl;
    return result;
}

}  // namespace

common::Result<MinimalObject> emit_minimal_object(
    const MinimalTemplateOptions& options) {
    // const 入口（测试/默认空工程）：复制一份后走同一实现；大工程调用方
    // 应使用右值入口以避免 user_code 复制。
    MinimalTemplateOptions copy = options;
    return emit_minimal_object_impl(copy);
}

common::Result<MinimalObject> emit_minimal_object(
    MinimalTemplateOptions&& options) {
    return emit_minimal_object_impl(options);
}


}  // namespace ecxx::codegen
