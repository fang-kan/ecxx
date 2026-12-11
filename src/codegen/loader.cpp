// ecxx — 最小 PE32 loader 实现（W34）
//
// 反汇编依据：docs/reference/loader-plan.md §2.2。ECL 默认 loader 的调用序列
// 等价于：
//
//   push 0x3e8            ; GetNewSock(1000)
//   call GetProcAddress   ; eax = entry
//   push LinkImageBase    ; 以映像基址作为唯一参数
//   call eax              ; krnln 加载 LinkImage 并跳到其启动桩
//   push 0 / call ExitProcess
//
// 本实现直接生成 PE32（不经过 link.exe），结构尽量贴近 ECL 8 KB 样本：
// .text/.rdata/.data 三节，LinkImage 位于 .data 首、RVA 0x3000，
// 入口 0x401000，导入 USER32/KERNEL32/ADVAPI32 共 11 个 API。
#include "codegen/loader.h"

#include "codegen/coff.h"
#include "common/encoding.h"
#include "common/result.h"

#include "../../scripts/stub/loader_dll_extract_inc.h"
#include "../../scripts/stub/loader_dbwin_stub_inc.h"
#include "../../scripts/stub/loader_exe_extract_inc.h"
#include "../../scripts/stub/loader_uef_stub_inc.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::codegen {
namespace {

constexpr std::uint32_t kFileAlignment = 0x200;
constexpr std::uint32_t kSectionAlignment = 0x1000;
constexpr std::uint32_t kHeadersSize = 0x400;
constexpr std::uint32_t kTextRva = 0x1000;
constexpr std::uint32_t kRdataRva = 0x2000;
constexpr std::uint32_t kTextRawPtr = 0x400;
// ECL 样本 .text raw size 为 0x400（虚拟大小 0x224），使 .rdata/.data 的
// 文件偏移与 ECL 8 KB loader 相同（0x800/0xA00）。
constexpr std::uint32_t kTextRawSize = 0x400;
constexpr std::uint32_t kRdataRawPtr = 0x800;
constexpr std::uint32_t kMaxTextSize = kTextRawSize;
constexpr std::uint32_t kNoOffset = 0xFFFFFFFFu;

// 导入表项在当前 IAT 布局中的偏移（见 build_rdata）。
constexpr std::uint32_t kIatGetModuleFileNameA = 0x00;
constexpr std::uint32_t kIatLoadLibraryA = 0x04;
constexpr std::uint32_t kIatGetProcAddress = 0x08;
constexpr std::uint32_t kIatExitProcess = 0x0C;
constexpr std::uint32_t kIatLstrcatA = 0x10;
constexpr std::uint32_t kIatLstrlenA = 0x14;
constexpr std::uint32_t kIatFreeLibrary = 0x18;
constexpr std::uint32_t kIatMessageBoxA = 0x20;
constexpr std::uint32_t kIatRegOpenKeyExA = 0x28;
constexpr std::uint32_t kIatRegQueryValueExA = 0x2C;
constexpr std::uint32_t kIatRegCloseKey = 0x30;

constexpr char kKernelLibraryName[] = "kernel32.dll";
constexpr char kUserLibraryName[] = "user32.dll";
constexpr char kAdvapiLibraryName[] = "advapi32.dll";
constexpr char kErrorTitle[] = "Error";
constexpr char kErrorMessage[] =
    "Not found the kernel library or the kernel library is invalid!";
// 批 81（C81-2）：ECL `-d` exe 的失败文案（研究 §2.8）。
constexpr char kKernelInvalidMessage[] =
    "The kernel library is invalid!";
constexpr char kKernelIfaceMessage[] =
    "The interface of kernel library is invalid!";
constexpr char kKernelCompressed[] = "krnln.fnr";
constexpr char kKernelImage[] = "krnln.fne";
constexpr char kGetNewSock[] = "GetNewSock";
constexpr char kRegPathValue[] = "Path";
constexpr char kRegInstallKey[] = "Software\\FlySky\\E\\Install";

std::uint32_t align_up(std::uint32_t value, std::uint32_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

void put_u16(std::vector<std::uint8_t>& bytes, std::size_t offset,
             std::uint16_t value) {
    bytes[offset] = static_cast<std::uint8_t>(value & 0xFF);
    bytes[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
}

void put_u32(std::vector<std::uint8_t>& bytes, std::size_t offset,
             std::uint32_t value) {
    bytes[offset] = static_cast<std::uint8_t>(value & 0xFF);
    bytes[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    bytes[offset + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    bytes[offset + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
}

std::uint16_t read_u16(std::span<const std::uint8_t> bytes,
                       std::size_t offset) {
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(bytes[offset]) |
        (static_cast<std::uint16_t>(bytes[offset + 1]) << 8));
}

std::uint32_t read_u32(std::span<const std::uint8_t> bytes,
                       std::size_t offset) {
    return static_cast<std::uint32_t>(bytes[offset]) |
           (static_cast<std::uint32_t>(bytes[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(bytes[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
}

struct ImportLibrary {
    const char* dll = "";
    std::vector<const char*> functions;
};

const std::vector<ImportLibrary>& loader_imports() {
    static const std::vector<ImportLibrary> imports = {
        {kKernelLibraryName,
         {"GetModuleFileNameA", "LoadLibraryA", "GetProcAddress",
          "ExitProcess", "lstrcatA", "lstrlenA", "FreeLibrary"}},
        {kUserLibraryName, {"MessageBoxA"}},
        {kAdvapiLibraryName,
         {"RegOpenKeyExA", "RegQueryValueExA", "RegCloseKey"}},
    };
    return imports;
}

// 批 86（C86-0b）：默认 loader 的 debug 变体。失败路径改走
// stderr（GetStdHandle/WriteFile）+ ExitProcess(-1)，不再弹模态框。
// 新导入以“追加库描述符”的形式加入：前三个库的 thunk 布局与 kIat*
// 常量完全不变，发布版导入集合/字节也不变（debug 才追加）。
std::vector<ImportLibrary> loader_imports_for(bool debug_build) {
    std::vector<ImportLibrary> imports = loader_imports();
    if (debug_build) {
        // 批 86 + T4b：一个追加的 kernel32 描述符承载调试失败路径
        // （GetStdHandle/WriteFile）与 LinkImage UEF 桩
        // （scripts/stub/loader_uef_stub.c）。只在调试版追加，发布版
        // 导入集合/字节不变；描述符数量保持 release+1。
        imports.push_back(
            {kKernelLibraryName,
             {"GetStdHandle", "WriteFile", "OutputDebugStringA",
              "GetEnvironmentVariableA", "CreateFileA",
              "SetUnhandledExceptionFilter",
              // DBWIN 转发（scripts/stub/loader_dbwin_stub.c）。
              "CreateFileMappingA", "MapViewOfFile", "CreateEventA",
              "CreateThread", "SetThreadPriority", "WaitForSingleObject",
              "SetEvent", "CloseHandle", "GetCurrentProcessId",
              "GetLastError", "VirtualProtect", "GetModuleHandleA"}});
    }
    return imports;
}

// 批 81（C81-2）：独立 DLL loader 的导入集合。内核库从
// `%TEMP%\<outlibdir>` 加载（LoadLibraryW），不再查宿主目录/注册表；
// 解包由合并进 .text 的 C 桩完成（见 loader_dll_extract.c）。
std::vector<ImportLibrary> independent_loader_imports(bool debug_build) {
    std::vector<ImportLibrary> imports = {
        {kKernelLibraryName,
         {"GetProcAddress", "ExitProcess", "FreeLibrary", "GetTempPathW",
          "CreateDirectoryW", "FindResourceW", "SizeofResource",
          "LoadResource", "LockResource", "CreateFileW", "WriteFile",
          "CloseHandle", "LoadLibraryW", "GetStdHandle",
          // 批 98（T18-B）：MAX_PATH 边界取 8.3 短路径后 LoadLibrary。
          "GetShortPathNameW"}},
        {kUserLibraryName, {"MessageBoxA"}},
    };
    if (debug_build) {
        // T4b：UEF 桩只合并进调试 loader；发布版导入集合不变。
        imports.push_back(
            {kKernelLibraryName,
             {"OutputDebugStringA", "GetEnvironmentVariableA", "CreateFileA",
              "SetUnhandledExceptionFilter", "VirtualProtect",
              "GetModuleHandleA", "GetModuleFileNameA", "LoadLibraryA"}});
    }
    return imports;
}

// 批 81（C81-1b）：独立 exe loader 的导入集合。与 DLL 的差别：
//   * 用 GetModuleHandleW(NULL) 取得宿主 EXE 的 HMODULE 作为资源句柄；
//   * 不需要 FreeLibrary（exe 成功后 ExitProcess，失败直接退出）。
// 其余解包/错误文案依赖与 DLL 相同（共用 loader_dll_extract.c）。
std::vector<ImportLibrary> independent_exe_loader_imports(bool debug_build) {
    std::vector<ImportLibrary> imports = {
        {kKernelLibraryName,
         {"GetModuleHandleW", "GetProcAddress", "ExitProcess", "GetTempPathW",
          "CreateDirectoryW", "FindResourceW", "SizeofResource",
          "LoadResource", "LockResource", "CreateFileW", "WriteFile",
          "ReadFile", "CloseHandle", "LoadLibraryW", "GetStdHandle",
          "GetShortPathNameW"}},
        {kUserLibraryName, {"MessageBoxA"}},
    };
    if (debug_build) {
        // T4b + DBWIN：UEF/DBWIN 转发桩只合并进调试 loader；发布版导入
        // 集合不变。
        imports.push_back(
            {kKernelLibraryName,
             {"OutputDebugStringA", "GetEnvironmentVariableA", "CreateFileA",
              "SetUnhandledExceptionFilter",
              // DBWIN 转发（scripts/stub/loader_dbwin_stub.c）。
              "CreateFileMappingA", "MapViewOfFile", "CreateEventA",
              "CreateThread", "SetThreadPriority", "WaitForSingleObject",
              "SetEvent", "GetCurrentProcessId", "GetLastError",
              "VirtualProtect", "GetModuleHandleA",
              "GetModuleFileNameA", "LoadLibraryA"}});
    }
    return imports;
}

struct ImportLayout {
    struct Library {
        std::uint32_t thunk_rva = 0;
        std::uint32_t dll_name_rva = 0;
        std::vector<std::uint32_t> function_name_rvas;
    };
    std::vector<Library> libraries;
    std::uint32_t descriptor_rva = 0;
    std::uint32_t descriptor_size = 0;  // 含结尾全 0 描述符
    std::uint32_t iat_size = 0;
    std::vector<std::uint8_t> bytes;
    // 批 81（C81-2）：函数名 → IAT thunk RVA（独立 loader 合并 C 桩时
    // 解析 `__imp__Name@N` 外部符号）。
    std::vector<std::pair<std::string, std::uint32_t>> slots;
};

// 在 .rdata 内布局 IAT/thunk、导入描述符、hint/name、DLL 名。
ImportLayout build_rdata(const std::vector<ImportLibrary>& imports) {
    ImportLayout layout;
    layout.libraries.resize(imports.size());

    std::uint32_t cursor = kRdataRva;
    for (std::size_t i = 0; i < imports.size(); ++i) {
        layout.libraries[i].thunk_rva = cursor;
        cursor += static_cast<std::uint32_t>(imports[i].functions.size() + 1) *
                  4;
    }
    layout.iat_size = cursor - kRdataRva;
    layout.descriptor_rva = cursor;
    layout.descriptor_size =
        static_cast<std::uint32_t>(imports.size() + 1) * 20;
    cursor += layout.descriptor_size;

    for (std::size_t i = 0; i < imports.size(); ++i) {
        for (std::size_t f = 0; f < imports[i].functions.size(); ++f) {
            const char* function = imports[i].functions[f];
            layout.libraries[i].function_name_rvas.push_back(cursor);
            layout.slots.emplace_back(
                function,
                layout.libraries[i].thunk_rva +
                    static_cast<std::uint32_t>(f) * 4);
            cursor += 2 + static_cast<std::uint32_t>(
                             std::strlen(function)) + 1;
            cursor = align_up(cursor, 2);
        }
    }
    for (std::size_t i = 0; i < imports.size(); ++i) {
        layout.libraries[i].dll_name_rva = cursor;
        cursor += static_cast<std::uint32_t>(
                      std::strlen(imports[i].dll)) + 1;
    }

    layout.bytes.assign(cursor - kRdataRva, 0);
    std::vector<std::uint8_t>& data = layout.bytes;
    const auto offset_of = [](std::uint32_t rva) {
        return static_cast<std::size_t>(rva - kRdataRva);
    };
    for (std::size_t i = 0; i < imports.size(); ++i) {
        std::size_t thunk = offset_of(layout.libraries[i].thunk_rva);
        for (std::size_t f = 0; f < imports[i].functions.size(); ++f) {
            put_u32(data, thunk, layout.libraries[i].function_name_rvas[f]);
            thunk += 4;
        }
        for (std::size_t f = 0; f < imports[i].functions.size(); ++f) {
            const std::uint32_t name_rva =
                layout.libraries[i].function_name_rvas[f];
            std::size_t name = offset_of(name_rva);
            put_u16(data, name, 0);  // hint
            std::memcpy(data.data() + name + 2, imports[i].functions[f],
                        std::strlen(imports[i].functions[f]) + 1);
        }
        std::memcpy(data.data() + offset_of(layout.libraries[i].dll_name_rva),
                    imports[i].dll, std::strlen(imports[i].dll) + 1);
    }
    for (std::size_t i = 0; i < imports.size(); ++i) {
        const std::size_t at =
            offset_of(layout.descriptor_rva) + i * 20;
        put_u32(data, at, layout.libraries[i].thunk_rva);  // OriginalFirstThunk
        put_u32(data, at + 4, 0);                          // TimeDateStamp
        put_u32(data, at + 8, 0);                          // ForwarderChain
        put_u32(data, at + 12, layout.libraries[i].dll_name_rva);
        put_u32(data, at + 16, layout.libraries[i].thunk_rva);  // FirstThunk
    }
    return layout;
}

struct DataLayout {
    std::vector<std::uint8_t> bytes;
    std::uint32_t fnr_rva = 0;
    std::uint32_t fne_rva = 0;
    std::uint32_t getnewsock_rva = 0;
    std::uint32_t error_rva = 0;
    std::uint32_t message_rva = 0;
    std::uint32_t path_rva = 0;
    std::uint32_t regkey_rva = 0;
    // 批 81（C81-1b）：独立 exe 的解包描述表在 .data 内的偏移（相对
    // image_rva）；0xFFFFFFFF 表示不存在。
    std::uint32_t descriptor_offset = kNoOffset;
    std::uint32_t message_invalid_rva = 0;
    std::uint32_t message_iface_rva = 0;
    // --debug-build：DBWIN 转发状态块在 .data 内的 RVA（0=不存在）。
    // 必须可写；loader 机器码把它作为 ctx 传给 ecxx_loader_start_dbwin。
    std::uint32_t dbwin_ctx_rva = 0;
};

// ECXX_DBWIN_CONTEXT 当前 28B；预留 64B 留余量（双方无需共享头文件）。
constexpr std::uint32_t kDbwinContextReserve = 64;

std::uint32_t append_string(std::vector<std::uint8_t>& data,
                            std::string_view text, std::uint32_t data_rva) {
    const std::uint32_t rva =
        data_rva + static_cast<std::uint32_t>(data.size());
    data.insert(data.end(), text.begin(), text.end());
    data.push_back(0);
    return rva;
}

DataLayout build_data(std::span<const std::uint8_t> link_image,
                      std::uint32_t data_rva, bool debug_build) {
    DataLayout layout;
    layout.bytes.assign(link_image.begin(), link_image.end());
    while (layout.bytes.size() % 8 != 0) layout.bytes.push_back(0);
    layout.fnr_rva = append_string(layout.bytes, kKernelCompressed, data_rva);
    layout.fne_rva = append_string(layout.bytes, kKernelImage, data_rva);
    layout.getnewsock_rva = append_string(layout.bytes, kGetNewSock, data_rva);
    layout.error_rva = append_string(layout.bytes, kErrorTitle, data_rva);
    layout.message_rva = append_string(layout.bytes, kErrorMessage, data_rva);
    layout.path_rva = append_string(layout.bytes, kRegPathValue, data_rva);
    layout.regkey_rva = append_string(layout.bytes, kRegInstallKey, data_rva);
    if (debug_build) {
        // DBWIN 状态块（可写 .data）。发布版不追加，字节不变。
        while (layout.bytes.size() % 8 != 0) layout.bytes.push_back(0);
        layout.dbwin_ctx_rva =
            data_rva + static_cast<std::uint32_t>(layout.bytes.size());
        layout.bytes.resize(layout.bytes.size() + kDbwinContextReserve, 0);
    }
    return layout;
}

// 批 81（C81-1b）：独立 exe 的 .data 布局：
//   LinkImage（固定 image_rva）| 4B 对齐 | 解包描述表 | 失败文案字符串
// LinkImage 固定在节首（ECL `-d` 为 0x409000）；描述表/字符串在其后，
// 描述表内的偏移全部相对描述表基址，与 DLL 独立模式同格式。
DataLayout build_independent_exe_data(
    std::span<const std::uint8_t> link_image, std::uint32_t data_rva,
    std::span<const std::uint8_t> descriptor, bool debug_build) {
    DataLayout layout;
    layout.bytes.assign(link_image.begin(), link_image.end());
    while (layout.bytes.size() % 4 != 0) layout.bytes.push_back(0);
    layout.descriptor_offset = static_cast<std::uint32_t>(layout.bytes.size());
    layout.bytes.insert(layout.bytes.end(), descriptor.begin(),
                        descriptor.end());
    layout.getnewsock_rva = append_string(layout.bytes, kGetNewSock, data_rva);
    layout.message_invalid_rva =
        append_string(layout.bytes, kKernelInvalidMessage, data_rva);
    layout.message_iface_rva =
        append_string(layout.bytes, kKernelIfaceMessage, data_rva);
    while (layout.bytes.size() % 8 != 0) layout.bytes.push_back(0);
    if (debug_build) {
        layout.dbwin_ctx_rva =
            data_rva + static_cast<std::uint32_t>(layout.bytes.size());
        layout.bytes.resize(layout.bytes.size() + kDbwinContextReserve, 0);
    }
    return layout;
}

// 直写机器码的小工具：只服务本文件的固定 loader 模板。
class CodeBuilder {
public:
    std::size_t position() const { return code_.size(); }

    void byte(std::uint8_t value) { code_.push_back(value); }

    void u32(std::uint32_t value) {
        code_.push_back(static_cast<std::uint8_t>(value & 0xFF));
        code_.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
        code_.push_back(static_cast<std::uint8_t>((value >> 16) & 0xFF));
        code_.push_back(static_cast<std::uint8_t>((value >> 24) & 0xFF));
    }

    // 批 80：DLL loader 需要 .reloc。启用后，凡写入“绝对地址立即数/操作数”
    // 的辅助函数都会记录操作数在本 buffer 内的偏移（相对 .text 起始）。
    void enable_relocations(std::vector<std::uint32_t>* relocations) {
        relocations_ = relocations;
    }

    void track_absolute_operand(std::size_t operand) {
        if (relocations_ != nullptr) {
            relocations_->push_back(static_cast<std::uint32_t>(operand));
        }
    }

    void push_imm(std::uint32_t value) {
        byte(0x68);
        u32(value);
    }

    // 绝对地址 `push imm32`（记重定位）。
    void push_imm_abs(std::uint32_t value) {
        byte(0x68);
        track_absolute_operand(code_.size());
        u32(value);
    }

    // mov eax,[abs]
    void mov_eax_abs(std::uint32_t address) {
        byte(0xA1);
        track_absolute_operand(code_.size());
        u32(address);
    }

    // mov [abs],eax
    void mov_abs_eax(std::uint32_t address) {
        byte(0xA3);
        track_absolute_operand(code_.size());
        u32(address);
    }

    // mov [abs],esi
    void mov_abs_esi(std::uint32_t address) {
        byte(0x89);
        byte(0x35);
        track_absolute_operand(code_.size());
        u32(address);
    }

    // mov [abs],edx
    void mov_abs_edx(std::uint32_t address) {
        byte(0x89);
        byte(0x15);
        track_absolute_operand(code_.size());
        u32(address);
    }

    // B0：`mov ebx, imm32`（绝对地址状态块，记重定位）。
    // ECL 默认动态 DLL loader 在 `GetNewSock(1003)` 之前用它把本映像的
    // 状态块地址交给 krnln（dll_default.dll 0x10001234 `bb 00 30 00 10`）。
    void mov_ebx_imm_abs(std::uint32_t value) {
        byte(0xBB);
        track_absolute_operand(code_.size());
        u32(value);
    }

    // mov [abs],imm32
    void mov_abs_imm32(std::uint32_t address, std::uint32_t value) {
        byte(0xC7);
        byte(0x05);
        track_absolute_operand(code_.size());
        u32(address);
        u32(value);
    }

    // cmp dword [abs],imm8
    void cmp_mem_abs_imm8(std::uint32_t address, std::uint8_t value) {
        byte(0x83);
        byte(0x3D);
        track_absolute_operand(code_.size());
        u32(address);
        byte(value);
    }

    // add eax,[abs]
    void add_eax_mem_abs(std::uint32_t address) {
        byte(0x03);
        byte(0x05);
        track_absolute_operand(code_.size());
        u32(address);
    }

    // push dword [abs]
    void push_mem_abs(std::uint32_t address) {
        byte(0xFF);
        byte(0x35);
        track_absolute_operand(code_.size());
        u32(address);
    }

    void sub_esp_imm32(std::uint32_t value) {
        byte(0x81);
        byte(0xEC);
        u32(value);
    }

    // ECL loader 的 entry 调用技巧：
    //   call $+5; add dword [esp],imm32（把“返回地址”改成 LinkImage 基址，
    //   作为随后 call entry 的唯一参数）；之后 sub esp,4; pop 读取该值。
    void call_next() {
        byte(0xE8);
        u32(0);
    }

    void add_dword_esp_imm32(std::uint32_t value) {
        byte(0x81);
        byte(0x04);
        byte(0x24);
        u32(value);
    }

    void pop_abs(std::uint32_t address) {
        byte(0x8F);
        byte(0x05);
        track_absolute_operand(code_.size());
        u32(address);
    }

    void add_esp_imm32(std::uint32_t value) {
        byte(0x81);
        byte(0xC4);
        u32(value);
    }

    void mov_byte_ptr_ebx_imm8(std::uint8_t value) {
        byte(0xC6);
        byte(0x03);
        byte(value);
    }

    void mov_byte_ptr_ebx_disp8_imm8(std::uint8_t disp,
                                     std::uint8_t value) {
        byte(0xC6);
        byte(0x43);
        byte(disp);
        byte(value);
    }

    void cmp_byte_ptr_ebx_imm8(std::uint8_t value) {
        byte(0x80);
        byte(0x3B);
        byte(value);
    }

    void mov_word_ptr_ebx_imm16(std::uint16_t value) {
        byte(0x66);
        byte(0xC7);
        byte(0x03);
        byte(static_cast<std::uint8_t>(value & 0xFF));
        byte(static_cast<std::uint8_t>((value >> 8) & 0xFF));
    }

    void mov_word_ptr_ebx_disp8_imm16(std::uint8_t disp,
                                      std::uint16_t value) {
        byte(0x66);
        byte(0xC7);
        byte(0x43);  // mod=01, reg=/0, rm=ebx
        byte(disp);
        byte(static_cast<std::uint8_t>(value & 0xFF));
        byte(static_cast<std::uint8_t>((value >> 8) & 0xFF));
    }

    void mov_esi_eax() {
        byte(0x8B);
        byte(0xF0);
    }

    // mov eax,[ebp+disp8]
    void mov_eax_ebp_disp8(std::uint8_t displacement) {
        byte(0x8B);
        byte(0x45);
        byte(displacement);
    }

    // 记录 E9 rel32 的 disp32 位置（返回操作数偏移）。
    std::size_t jmp32_placeholder() {
        byte(0xE9);
        const std::size_t operand = code_.size();
        u32(0);
        return operand;
    }

    void push_eax() { byte(0x50); }
    void pop_eax() { byte(0x58); }
    void push_esi() { byte(0x56); }
    void call_eax() { byte(0xFF); byte(0xD0); }
    void call_esi() { byte(0xFF); byte(0xD6); }
    void jmp_eax() { byte(0xFF); byte(0xE0); }
    void test_eax_eax() { byte(0x85); byte(0xC0); }
    void leave() { byte(0xC9); }
    void ret() { byte(0xC3); }
    void ret_imm16(std::uint16_t value) {
        byte(0xC2);
        byte(static_cast<std::uint8_t>(value & 0xFF));
        byte(static_cast<std::uint8_t>((value >> 8) & 0xFF));
    }

    void lea_eax_ebp(std::int32_t displacement) {
        byte(0x8D);
        byte(0x85);
        u32(static_cast<std::uint32_t>(displacement));
    }

    void lea_ebx_ebp(std::int32_t displacement) {
        byte(0x8D);
        byte(0x9D);
        u32(static_cast<std::uint32_t>(displacement));
    }

    void push_ebp_slot(std::int32_t displacement) {
        byte(0xFF);
        byte(0xB5);
        u32(static_cast<std::uint32_t>(displacement));
    }

    void call_iat(std::uint32_t iat_address) {
        byte(0xFF);
        byte(0x15);
        track_absolute_operand(code_.size());
        u32(iat_address);
    }

    // 记录 0F 8x rel32 的 disp32 位置（返回操作数偏移）。
    std::size_t jcc32_placeholder(std::uint8_t condition) {
        byte(0x0F);
        byte(condition);
        const std::size_t operand = code_.size();
        u32(0);
        return operand;
    }

    void patch_rel32(std::size_t operand, std::size_t target) {
        const std::int32_t displacement = static_cast<std::int32_t>(
            static_cast<std::int64_t>(target) -
            static_cast<std::int64_t>(operand + 4));
        code_[operand] = static_cast<std::uint8_t>(
            static_cast<std::uint32_t>(displacement) & 0xFF);
        code_[operand + 1] = static_cast<std::uint8_t>(
            (static_cast<std::uint32_t>(displacement) >> 8) & 0xFF);
        code_[operand + 2] = static_cast<std::uint8_t>(
            (static_cast<std::uint32_t>(displacement) >> 16) & 0xFF);
        code_[operand + 3] = static_cast<std::uint8_t>(
            (static_cast<std::uint32_t>(displacement) >> 24) & 0xFF);
    }

    // 短跳转：target 是本 buffer 内的绝对下标。
    void jcc8(std::uint8_t condition, std::size_t target) {
        byte(condition);
        const std::int64_t displacement =
            static_cast<std::int64_t>(target) -
            static_cast<std::int64_t>(code_.size() + 1);
        code_.push_back(static_cast<std::uint8_t>(displacement & 0xFF));
    }

    std::vector<std::uint8_t> take() { return std::move(code_); }

private:
    std::vector<std::uint8_t> code_;
    std::vector<std::uint32_t>* relocations_ = nullptr;
};

// 前向声明：build_loader_code 的 debug 失败路径需要解析导入槽。
std::uint32_t import_slot_rva(const ImportLayout& imports,
                              std::string_view name);

std::vector<std::uint8_t> build_loader_code(
    const LoaderExeOptions& options, const DataLayout& data,
    const ImportLayout& imports, std::uint32_t* uef_call_operand,
    std::uint32_t* dbwin_call_operand,
    std::uint32_t* spec_init_call_operand) {
    const std::uint32_t iat_base = options.image_base + kRdataRva;
    const std::uint32_t image_va = options.image_base + options.image_rva;
    // build_data 里的字符串偏移已是相对映像基址的 RVA（含 data_rva）。
    const std::uint32_t string_base = options.image_base;

    CodeBuilder c;
    c.byte(0x55);              // push ebp
    c.byte(0x8B); c.byte(0xEC);  // mov ebp,esp
    c.byte(0x81); c.byte(0xEC);  // sub esp,0x120
    c.u32(0x120);
    if (options.debug_build && uef_call_operand != nullptr) {
        // T4b：进入 krnln 前安装 UEF（LinkImage AV 非模态）。
        *uef_call_operand = static_cast<std::uint32_t>(c.position() + 1);
        c.byte(0xE8);
        c.u32(0);
    }
    if (options.debug_build && options.dbwin_forward &&
        dbwin_call_operand != nullptr && data.dbwin_ctx_rva != 0) {
        // debug：进入 krnln 前启动 DBWIN 转发（krnln 197 / spec 调试输出
        // 只写 ODS，控制台需要此监听）。cdecl 调用：
        //   out = GetStdHandle(STD_OUTPUT_HANDLE)
        //   ecxx_loader_start_dbwin(ctx, out)
        c.push_imm(0xFFFFFFF5u);  // STD_OUTPUT_HANDLE = -11
        c.call_iat(options.image_base +
                   import_slot_rva(imports, "GetStdHandle"));
        c.push_eax();                                // arg2: out
        c.push_imm(string_base + data.dbwin_ctx_rva);  // arg1: ctx
        *dbwin_call_operand = static_cast<std::uint32_t>(c.position() + 1);
        c.byte(0xE8);
        c.u32(0);
        c.add_esp_imm32(8);
    }

    // GetModuleFileNameA(NULL, dir, sizeof(dir))
    c.push_imm(0x104);
    c.lea_eax_ebp(-0x104);
    c.byte(0x50);
    c.byte(0x6A); c.byte(0x00);
    c.call_iat(iat_base + kIatGetModuleFileNameA);

    // 截断到最后一个 '\'
    c.lea_eax_ebp(-0x104);
    c.byte(0x50);
    c.call_iat(iat_base + kIatLstrlenA);
    c.lea_ebx_ebp(-0x104);
    c.byte(0x03); c.byte(0xD8);  // add ebx,eax
    const std::size_t scan = c.position();
    c.byte(0x4B);                // dec ebx
    c.byte(0x80); c.byte(0x3B); c.byte(0x5C);  // cmp byte [ebx],'\'
    c.jcc8(0x75, scan);          // jne scan
    c.byte(0xC6); c.byte(0x43); c.byte(0x01); c.byte(0x00);  // [ebx+1]=0

    // lstrcatA(dir, "krnln.fnr"); LoadLibraryA(dir)
    c.push_imm(string_base + data.fnr_rva);
    c.lea_eax_ebp(-0x104);
    c.byte(0x50);
    c.call_iat(iat_base + kIatLstrcatA);
    c.byte(0x50);
    c.call_iat(iat_base + kIatLoadLibraryA);
    c.byte(0x85); c.byte(0xC0);  // test eax,eax
    const std::size_t jump_loaded = c.jcc32_placeholder(0x85);
    // ECL loader 同目录顺序：.fnr 失败后把末字节 'r'→'e' 再试 .fne。
    std::size_t jump_exe_fne_loaded = 0;
    {
        c.lea_eax_ebp(-0x104);
        c.byte(0x50);
        c.call_iat(iat_base + kIatLstrlenA);
        c.lea_ebx_ebp(-0x104);
        c.byte(0x03); c.byte(0xD8);           // add ebx,eax
        c.byte(0xC6); c.byte(0x43); c.byte(0xFF); c.byte(0x65);  // [ebx-1]='e'
        c.lea_eax_ebp(-0x104);
        c.byte(0x50);
        c.call_iat(iat_base + kIatLoadLibraryA);
        c.byte(0x85); c.byte(0xC0);           // test eax,eax
        jump_exe_fne_loaded = c.jcc32_placeholder(0x85);
    }

    std::size_t jump_fail_open = 0;
    std::size_t jump_fail_query = 0;
    std::size_t jump_fail_fne = 0;
    std::size_t jump_has_slash = 0;
    std::size_t jump_fnr_loaded = 0;
    if (options.registry_fallback) {
        // RegOpenKeyExA(HKCU, key, 0, KEY_READ, &key)
        c.lea_eax_ebp(-0x108);
        c.byte(0x50);
        c.push_imm(0x20019);
        c.byte(0x6A); c.byte(0x00);
        c.push_imm(string_base + data.regkey_rva);
        c.push_imm(0x80000001);
        c.call_iat(iat_base + kIatRegOpenKeyExA);
        c.byte(0x85); c.byte(0xC0);
        jump_fail_open = c.jcc32_placeholder(0x85);

        // RegQueryValueExA(key, "Path", 0, 0, dir, &size)
        c.byte(0xC7); c.byte(0x85);  // mov dword [ebp-0x10c],0x103
        c.u32(0xFFFFFEF4u);         // -0x10c
        c.u32(0x103);
        c.lea_eax_ebp(-0x10C);
        c.byte(0x50);
        c.lea_eax_ebp(-0x104);
        c.byte(0x50);
        c.byte(0x6A); c.byte(0x00);
        c.byte(0x6A); c.byte(0x00);
        c.push_imm(string_base + data.path_rva);
        c.push_ebp_slot(-0x108);
        c.call_iat(iat_base + kIatRegQueryValueExA);
        c.byte(0x50);  // push eax (保存返回值)
        c.push_ebp_slot(-0x108);
        c.call_iat(iat_base + kIatRegCloseKey);
        c.byte(0x58);  // pop eax
        c.byte(0x85); c.byte(0xC0);
        jump_fail_query = c.jcc32_placeholder(0x85);

        // 规范化结尾 '\'
        c.lea_eax_ebp(-0x104);
        c.byte(0x50);
        c.call_iat(iat_base + kIatLstrlenA);
        c.lea_ebx_ebp(-0x104);
        c.byte(0x03); c.byte(0xD8);
        c.byte(0x4B);                // dec ebx
        c.byte(0x80); c.byte(0x3B); c.byte(0x5C);
        jump_has_slash = c.jcc32_placeholder(0x84);  // je has_slash
        c.byte(0xC6); c.byte(0x03); c.byte(0x5C);
        c.byte(0xC6); c.byte(0x43); c.byte(0x01); c.byte(0x00);
        const std::size_t has_slash = c.position();
        c.patch_rel32(jump_has_slash, has_slash);

        // 与 ECL loader 同序：注册表目录先试 krnln.fnr，再试 krnln.fne
        // （ECL 1.2.5.7 loader `_ecl_dbg.exe` 0x4013a5/0x4013bc 实测：
        //  路径串 "krnln.fnr" 在前、失败后同长度改名 "krnln.fne"
        //  再 LoadLibrary）。旧实现只试 .fne，导致本机（E 安装目录两者
        // 都有）ecxx 产物加载不同构建的 .fne，而 ECL 参考加载 .fnr。
        // lstrcatA(dir, "krnln.fnr"); LoadLibraryA(dir)
        c.push_imm(string_base + data.fnr_rva);
        c.lea_eax_ebp(-0x104);
        c.byte(0x50);
        c.call_iat(iat_base + kIatLstrcatA);
        c.byte(0x50);
        c.call_iat(iat_base + kIatLoadLibraryA);
        c.byte(0x85); c.byte(0xC0);
        jump_fnr_loaded = c.jcc32_placeholder(0x85);  // jne loaded
        // 长度同为 9，末字节 'r'(0x72) → 'e'(0x65) 即 "krnln.fne"。
        c.lea_eax_ebp(-0x104);
        c.byte(0x50);
        c.call_iat(iat_base + kIatLstrlenA);
        c.lea_ebx_ebp(-0x104);
        c.byte(0x03); c.byte(0xD8);           // add ebx,eax
        c.byte(0xC6); c.byte(0x43); c.byte(0xFF); c.byte(0x65);  // [ebx-1]='e'
        c.lea_eax_ebp(-0x104);
        c.byte(0x50);
        c.call_iat(iat_base + kIatLoadLibraryA);
        c.byte(0x85); c.byte(0xC0);
        jump_fail_fne = c.jcc32_placeholder(0x84);  // je fail
    }

    const std::size_t loaded = c.position();
    c.patch_rel32(jump_loaded, loaded);
    c.patch_rel32(jump_exe_fne_loaded, loaded);
    if (jump_fnr_loaded != 0) c.patch_rel32(jump_fnr_loaded, loaded);

    // esi = hModule; GetProcAddress(h, "GetNewSock")
    c.byte(0x8B); c.byte(0xF0);  // mov esi,eax
    c.push_imm(string_base + data.getnewsock_rva);
    c.byte(0x56);                // push esi
    c.call_iat(iat_base + kIatGetProcAddress);
    c.byte(0x85); c.byte(0xC0);
    const std::size_t jump_fail_no_proc = c.jcc32_placeholder(0x84);

    if (options.debug_build && spec_init_call_operand != nullptr) {
        // 调试初始化（cdecl）：patch krnln 的 ODS → 同步 stdout；工程声明
        // spec 时再调 spec GetNewInf 初始化 `调试输出` 函数表。
        // ecxx_loader_init_spec(hKrnln, want_spec)。保存 GetNewSock(eax)。
        c.push_eax();
        c.push_imm(options.init_spec ? 1u : 0u);  // want_spec
        c.push_esi();                              // hKrnln
        *spec_init_call_operand = static_cast<std::uint32_t>(c.position() + 1);
        c.byte(0xE8);
        c.u32(0);
        c.add_esp_imm32(8);
        c.pop_eax();
    }

    // entry = GetNewSock(1000)。该导出以普通 ret 返回，参数留在栈上
    // （与 ECL loader 一致，不影响后续调用）。
    c.push_imm(1000);
    c.byte(0xFF); c.byte(0xD0);  // call eax
    c.byte(0x85); c.byte(0xC0);
    const std::size_t jump_fail_no_entry = c.jcc32_placeholder(0x84);

    // entry(LinkImageBase)：krnln 复制映像、应用 fixup 并执行启动桩。
    c.push_imm(image_va);
    c.byte(0xFF); c.byte(0xD0);  // call eax
    c.push_imm(0);
    c.call_iat(iat_base + kIatExitProcess);

    const std::size_t fail_free = c.position();
    c.byte(0x56);
    c.call_iat(iat_base + kIatFreeLibrary);

    const std::size_t fail = c.position();
    if (options.debug_build) {
        // 批 86（C86-0b）：调试版失败路径 = stderr 一行错误文案 +
        // ExitProcess(-1)，不弹 MessageBox。发布版保持 ECL 原文/模态。
        // WriteFile(hStdErr, message, strlen(message), &written, NULL)
        const std::uint32_t iat_stderr =
            options.image_base + import_slot_rva(imports, "GetStdHandle");
        const std::uint32_t iat_write =
            options.image_base + import_slot_rva(imports, "WriteFile");
        c.push_imm(0xFFFFFFF4u);  // STD_ERROR_HANDLE = -12
        c.call_iat(iat_stderr);
        c.push_imm(0);            // lpOverlapped = NULL
        c.lea_ebx_ebp(-0x110);    // &written（栈内暂存）
        c.byte(0x53);             // push ebx
        c.push_imm(static_cast<std::uint32_t>(sizeof(kErrorMessage) - 1));
        c.push_imm_abs(string_base + data.message_rva);  // lpBuffer
        c.byte(0x50);             // push eax（hStdErr）
        c.call_iat(iat_write);
        c.push_imm(0xFFFFFFFFu);  // ExitProcess(-1)
        c.call_iat(iat_base + kIatExitProcess);
    } else {
        c.push_imm(0x10);            // MB_ICONERROR
        c.push_imm(string_base + data.error_rva);
        c.push_imm(string_base + data.message_rva);
        c.byte(0x6A); c.byte(0x00);
        c.call_iat(iat_base + kIatMessageBoxA);
        c.byte(0x6A); c.byte(0xFF);  // ExitProcess(-1)
        c.call_iat(iat_base + kIatExitProcess);
    }

    c.patch_rel32(jump_fail_no_proc, fail_free);
    c.patch_rel32(jump_fail_no_entry, fail_free);
    if (options.registry_fallback) {
        c.patch_rel32(jump_fail_open, fail);
        c.patch_rel32(jump_fail_query, fail);
        c.patch_rel32(jump_fail_fne, fail);
    }
    return c.take();
}

std::uint32_t link_image_size(std::span<const std::uint8_t> image) {
    if (image.size() < 0x58) return 0;
    const std::uint32_t first = read_u32(image, 0x24);
    if (first < 0x58 || first >= image.size()) return 0;
    std::uint32_t end = first;
    std::uint32_t offset = first;
    std::size_t guard = 0;
    while (offset != kNoOffset) {
        if (++guard > 64) return 0;
        if (static_cast<std::uint64_t>(offset) + 0x38 > image.size()) return 0;
        const std::uint32_t next = read_u32(image, offset + 4);
        const std::uint32_t size = read_u32(image, offset + 0x24);
        const std::uint32_t data_offset = read_u32(image, offset + 0x2C);
        end = std::max(end, offset + 0x38);
        if (data_offset != kNoOffset) {
            if (static_cast<std::uint64_t>(data_offset) + size >
                image.size()) {
                return 0;
            }
            end = std::max(end, data_offset + size);
        }
        offset = next;
    }
    return end;
}

struct SectionInfo {
    std::string name;
    std::uint32_t virtual_size = 0;
    std::uint32_t rva = 0;
    std::uint32_t raw_size = 0;
    std::uint32_t raw_pointer = 0;
};

bool rva_to_offset(const std::vector<SectionInfo>& sections,
                   std::uint32_t rva, std::size_t& offset) {
    for (const SectionInfo& section : sections) {
        if (rva >= section.rva &&
            static_cast<std::uint64_t>(rva) <
                static_cast<std::uint64_t>(section.rva) +
                    std::max(section.virtual_size, section.raw_size)) {
            const std::uint64_t delta = rva - section.rva;
            if (delta >= section.raw_size) return false;
            offset = section.raw_pointer + static_cast<std::size_t>(delta);
            return true;
        }
    }
    return false;
}

std::string read_c_string(std::span<const std::uint8_t> bytes,
                          std::size_t offset, std::size_t limit) {
    std::string text;
    while (offset < bytes.size() && offset < limit &&
           bytes[offset] != 0) {
        text.push_back(static_cast<char>(bytes[offset]));
        ++offset;
    }
    return text;
}

// ---- 批 81（C81-2）：独立 DLL loader 的预编译解包桩 ----
//
// scripts/stub/loader_dll_extract.c 由 scripts/gen_dynamic_stub.ps1
// -LoaderDllExtract 编译为 i686 COFF，随 ecxx.exe 内嵌。加载器机器码
// 通过合并后的 .text 调用 ecxx_loader_extract / ecxx_loader_message，
// 因此这里实现一个只覆盖该桩所需子集的最小 COFF 读取/重定位合并：
//   * 节：.text（必需）、.rdata（必需可选）；.data/.bss 必须为空；
//   * 重定位：IMAGE_REL_I386_DIR32（0x06）/ REL32（0x14）；
//   * 外部符号：`__imp__Name@N` → 本 loader 的 IAT 槽。

struct StubReloc {
    std::uint32_t offset = 0;
    std::uint32_t symbol_index = 0;
    std::uint16_t type = 0;
};

struct StubSectionData {
    std::string name;
    std::uint32_t virtual_size = 0;
    std::vector<std::uint8_t> data;
    std::vector<StubReloc> relocs;
};

struct StubSymbolData {
    std::string name;
    std::uint32_t value = 0;
    std::int32_t section = 0;  // 0=未定义，>0=节号
};

struct StubObjectData {
    std::vector<StubSectionData> sections;  // 下标 i 对应节号 i+1
    std::vector<StubSymbolData> symbols;    // 原始符号表下标（aux 为空项）
};

bool read_stub_object(std::span<const std::uint8_t> bytes,
                      StubObjectData& out, std::string& error) {
    const auto get_u16 = [&](std::size_t at) -> std::uint16_t {
        return static_cast<std::uint16_t>(
            static_cast<std::uint16_t>(bytes[at]) |
            (static_cast<std::uint16_t>(bytes[at + 1]) << 8));
    };
    const auto get_u32 = [&](std::size_t at) -> std::uint32_t {
        return static_cast<std::uint32_t>(bytes[at]) |
               (static_cast<std::uint32_t>(bytes[at + 1]) << 8) |
               (static_cast<std::uint32_t>(bytes[at + 2]) << 16) |
               (static_cast<std::uint32_t>(bytes[at + 3]) << 24);
    };
    if (bytes.size() < 20 || get_u16(0) != kCoffMachineI386) {
        error = "loader-dll: 解包桩不是 i386 COFF";
        return false;
    }
    const std::uint16_t section_count = get_u16(2);
    const std::uint32_t symbol_pointer = get_u32(8);
    const std::uint32_t symbol_count = get_u32(12);
    const std::uint16_t optional_size = get_u16(16);
    const std::size_t section_table =
        20u + static_cast<std::size_t>(optional_size);
    if (section_table + static_cast<std::size_t>(section_count) * 40u >
        bytes.size()) {
        error = "loader-dll: 解包桩节表越界";
        return false;
    }
    out.sections.resize(section_count);
    for (std::uint16_t i = 0; i < section_count; ++i) {
        const std::size_t entry = section_table + i * 40u;
        std::string name;
        for (std::size_t k = 0; k < 8 && bytes[entry + k] != 0; ++k) {
            name.push_back(static_cast<char>(bytes[entry + k]));
        }
        const std::uint32_t virtual_size = get_u32(entry + 8);
        const std::uint32_t raw_size = get_u32(entry + 16);
        const std::uint32_t raw_pointer = get_u32(entry + 20);
        const std::uint32_t reloc_pointer = get_u32(entry + 24);
        const std::uint16_t reloc_count = get_u16(entry + 32);
        StubSectionData& section = out.sections[i];
        section.name = name;
        section.virtual_size = virtual_size;
        if (raw_size != 0) {
            if (static_cast<std::uint64_t>(raw_pointer) + raw_size >
                bytes.size()) {
                error = "loader-dll: 解包桩节数据越界: " + name;
                return false;
            }
            section.data.assign(bytes.begin() + raw_pointer,
                                bytes.begin() + raw_pointer + raw_size);
        }
        if (reloc_count != 0) {
            if (static_cast<std::uint64_t>(reloc_pointer) +
                    static_cast<std::uint64_t>(reloc_count) * 10u >
                bytes.size()) {
                error = "loader-dll: 解包桩重定位表越界: " + name;
                return false;
            }
            section.relocs.reserve(reloc_count);
            for (std::uint16_t r = 0; r < reloc_count; ++r) {
                const std::size_t at = reloc_pointer + r * 10u;
                StubReloc reloc;
                reloc.offset = get_u32(at);
                reloc.symbol_index = get_u32(at + 4);
                reloc.type = get_u16(at + 8);
                section.relocs.push_back(reloc);
            }
        }
    }
    if (symbol_count == 0 ||
        static_cast<std::uint64_t>(symbol_pointer) +
                static_cast<std::uint64_t>(symbol_count) * 18u >
            bytes.size()) {
        error = "loader-dll: 解包桩符号表越界";
        return false;
    }
    const std::size_t string_table =
        symbol_pointer + static_cast<std::size_t>(symbol_count) * 18u;
    out.symbols.resize(symbol_count);
    for (std::uint32_t i = 0; i < symbol_count; ++i) {
        const std::size_t entry = symbol_pointer + i * 18u;
        StubSymbolData& symbol = out.symbols[i];
        if (get_u32(entry) == 0) {
            const std::uint32_t offset = get_u32(entry + 4);
            const std::size_t at = string_table + offset;
            if (at < bytes.size()) {
                for (std::size_t k = at; k < bytes.size() && bytes[k] != 0;
                     ++k) {
                    symbol.name.push_back(static_cast<char>(bytes[k]));
                }
            }
        } else {
            for (std::size_t k = 0; k < 8 && bytes[entry + k] != 0; ++k) {
                symbol.name.push_back(static_cast<char>(bytes[entry + k]));
            }
        }
        symbol.value = get_u32(entry + 8);
        // SectionNumber 是有符号 16 位（0=未定义，-2=调试）。
        symbol.section = static_cast<std::int16_t>(get_u16(entry + 12));
        i += bytes[entry + 17];  // aux 记录
    }
    return true;
}

std::uint32_t import_slot_rva(const ImportLayout& imports,
                              std::string_view name) {
    for (const auto& [slot_name, rva] : imports.slots) {
        if (slot_name == name) return rva;
    }
    return 0;
}

std::string undecorate_import_symbol(std::string_view symbol) {
    constexpr std::string_view kPrefix = "__imp__";
    if (symbol.size() <= kPrefix.size() ||
        symbol.substr(0, kPrefix.size()) != kPrefix) {
        return {};
    }
    symbol.remove_prefix(kPrefix.size());
    const std::size_t at = symbol.rfind('@');
    if (at != std::string_view::npos) symbol = symbol.substr(0, at);
    return std::string(symbol);
}

void put_u32_at(std::vector<std::uint8_t>& bytes, std::size_t at,
                std::uint32_t value) {
    bytes[at] = static_cast<std::uint8_t>(value & 0xFF);
    bytes[at + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    bytes[at + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    bytes[at + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
}

std::uint32_t get_u32_at(std::span<const std::uint8_t> bytes,
                         std::size_t at) {
    return static_cast<std::uint32_t>(bytes[at]) |
           (static_cast<std::uint32_t>(bytes[at + 1]) << 8) |
           (static_cast<std::uint32_t>(bytes[at + 2]) << 16) |
           (static_cast<std::uint32_t>(bytes[at + 3]) << 24);
}

// ---- T4b / debug-build：LinkImage 启动期调试桩合并 ----
//
// 两个桩由 gen_dynamic_stub.ps1 编译为 i686 COFF 并内嵌：
//   - loader_uef_stub.c  -LoaderUef ：`ecxx_loader_install_uef`（UEF 接管）
//   - loader_dbwin_stub.c -LoaderDbwin：`ecxx_loader_start_dbwin`（ODS →
//     stdout 转发，见 dbwin_forward.inc）
// debug loader 在进入 krnln/LinkImage 前分别 call 两者；发布版不读取。
struct DebugStubData {
    StubObjectData object;
    std::size_t text_index = static_cast<std::size_t>(-1);
    std::size_t rdata_index = static_cast<std::size_t>(-1);
    std::uint32_t entry_value = 0;
    // 同一桩内的第二个入口（UEF 桩：spec 初始化）。
    std::uint32_t entry_value2 = 0;
};

common::Status read_debug_stub(std::span<const std::uint8_t> bytes,
                               const char* symbol_name, const char* what,
                               DebugStubData& out,
                               const char* symbol_name2 = nullptr) {
    std::string error;
    if (!read_stub_object(bytes, out.object, error)) {
        return common::Status::failure(error);
    }
    bool found = false;
    for (std::size_t i = 0; i < out.object.sections.size(); ++i) {
        const StubSectionData& section = out.object.sections[i];
        if (section.name == ".text") {
            out.text_index = i;
        } else if (section.name == ".rdata") {
            out.rdata_index = i;
        } else if ((section.name == ".data" || section.name == ".bss") &&
                   (section.virtual_size != 0 || !section.data.empty())) {
            return common::Status::failure(std::string("loader: ") + what +
                                           "桩不支持非空 " + section.name +
                                           " 节");
        }
    }
    if (out.text_index == static_cast<std::size_t>(-1)) {
        return common::Status::failure(std::string("loader: ") + what +
                                       "桩缺少 .text 节");
    }
    const std::int32_t text_section =
        static_cast<std::int32_t>(out.text_index) + 1;
    bool found2 = symbol_name2 == nullptr;
    for (const StubSymbolData& symbol : out.object.symbols) {
        if (symbol.section != text_section) continue;
        if (symbol.name == symbol_name) {
            out.entry_value = symbol.value;
            found = true;
        } else if (symbol_name2 != nullptr && symbol.name == symbol_name2) {
            out.entry_value2 = symbol.value;
            found2 = true;
        }
    }
    if (!found) {
        return common::Status::failure(std::string("loader: ") + what +
                                       "桩缺少 " + symbol_name + " 符号");
    }
    if (!found2) {
        return common::Status::failure(std::string("loader: ") + what +
                                       "桩缺少 " + symbol_name2 + " 符号");
    }
    return {};
}

common::Status read_uef_stub(DebugStubData& out) {
    return read_debug_stub(
        std::span<const std::uint8_t>(detail::kLoaderUefStub,
                                      detail::kLoaderUefStubSize),
        "_ecxx_loader_install_uef", "UEF", out, "_ecxx_loader_init_spec");
}

common::Status read_dbwin_stub(DebugStubData& out) {
    return read_debug_stub(
        std::span<const std::uint8_t>(detail::kLoaderDbwinStub,
                                      detail::kLoaderDbwinStubSize),
        "_ecxx_loader_start_dbwin", "DBWIN", out);
}

// 把桩的 .rdata 追加到 loader 导入区（4 字节对齐），返回其偏移。
// rdata 布局（state/映像 RVA）在追加后计算，因此先单独调用。
std::uint32_t append_stub_rdata(const DebugStubData& stub,
                                std::vector<std::uint8_t>& rdata) {
    if (stub.rdata_index == static_cast<std::size_t>(-1)) return 0;
    const std::uint32_t rdata_offset =
        align_up(static_cast<std::uint32_t>(rdata.size()), 4u);
    rdata.resize(rdata_offset, 0);
    const StubSectionData& stub_rdata =
        stub.object.sections[stub.rdata_index];
    rdata.insert(rdata.end(), stub_rdata.data.begin(),
                 stub_rdata.data.end());
    return rdata_offset;
}

// 把桩 .text 追加到 text 并应用 COFF 重定位，最后回填 loader 机器码中
// 的 rel32 调用操作数。rdata_offset 由 append_stub_rdata 给出。
// absolute_rvas 非空时（DLL）记录 DIR32 源 RVA。
common::Status merge_debug_stub(const DebugStubData& stub,
                                std::uint32_t image_base,
                                std::uint32_t text_rva,
                                std::uint32_t rdata_rva,
                                std::uint32_t rdata_offset,
                                const ImportLayout& imports,
                                std::vector<std::uint8_t>& text,
                                std::vector<std::uint8_t>& rdata,
                                std::vector<std::uint32_t>* absolute_rvas,
                                std::uint32_t call_operand, const char* what,
                                std::uint32_t& text_offset,
                                std::uint32_t second_call_operand = kNoOffset,
                                std::uint32_t second_entry_value = 0) {
    if (call_operand == kNoOffset) {
        return common::Status::failure(std::string("loader: ") + what +
                                       "桩缺少调用点");
    }
    text_offset = align_up(static_cast<std::uint32_t>(text.size()), 16u);
    text.resize(text_offset, 0);
    const StubSectionData& stub_text = stub.object.sections[stub.text_index];
    text.insert(text.end(), stub_text.data.begin(), stub_text.data.end());
    const auto resolve = [&](const StubSymbolData& symbol,
                             std::uint32_t& value) -> bool {
        if (symbol.section ==
            static_cast<std::int32_t>(stub.text_index) + 1) {
            value = image_base + text_rva + text_offset + symbol.value;
            return true;
        }
        if (stub.rdata_index != static_cast<std::size_t>(-1) &&
            symbol.section ==
                static_cast<std::int32_t>(stub.rdata_index) + 1) {
            value = image_base + rdata_rva + rdata_offset + symbol.value;
            return true;
        }
        if (symbol.section == 0) {
            const std::string name =
                undecorate_import_symbol(symbol.name);
            const std::uint32_t slot =
                name.empty() ? 0 : import_slot_rva(imports, name);
            if (slot == 0) return false;
            value = image_base + slot;
            return true;
        }
        return false;
    };
    const auto apply = [&](const StubSectionData& section,
                           std::vector<std::uint8_t>& buffer,
                           std::uint32_t base_offset,
                           std::uint32_t section_rva) -> bool {
        for (const StubReloc& reloc : section.relocs) {
            if (reloc.symbol_index >= stub.object.symbols.size()) {
                return false;
            }
            const std::uint32_t source = base_offset + reloc.offset;
            if (static_cast<std::uint64_t>(source) + 4u > buffer.size()) {
                return false;
            }
            std::uint32_t target = 0;
            if (!resolve(stub.object.symbols[reloc.symbol_index], target)) {
                return false;
            }
            const std::uint32_t addend = get_u32_at(buffer, source);
            const std::uint32_t place_va =
                image_base + section_rva + source;
            if (reloc.type == kCoffRelDir32) {
                put_u32_at(buffer, source, target + addend);
                if (absolute_rvas != nullptr) {
                    absolute_rvas->push_back(section_rva + source);
                }
            } else if (reloc.type == kCoffRelRel32) {
                const std::int32_t displacement = static_cast<std::int32_t>(
                    static_cast<std::int64_t>(target) + addend -
                    static_cast<std::int64_t>(place_va + 4));
                put_u32_at(buffer, source,
                           static_cast<std::uint32_t>(displacement));
            } else {
                return false;
            }
        }
        return true;
    };
    if (!apply(stub_text, text, text_offset, text_rva)) {
        return common::Status::failure(std::string("loader: ") + what +
                                       "桩 .text 重定位失败");
    }
    if (stub.rdata_index != static_cast<std::size_t>(-1) &&
        !apply(stub.object.sections[stub.rdata_index], rdata, rdata_offset,
               rdata_rva)) {
        return common::Status::failure(std::string("loader: ") + what +
                                       "桩 .rdata 重定位失败");
    }
    const std::uint32_t target_va =
        image_base + text_rva + text_offset + stub.entry_value;
    const std::uint32_t operand_va =
        image_base + text_rva + call_operand;
    const std::int32_t displacement = static_cast<std::int32_t>(
        static_cast<std::int64_t>(target_va) -
        static_cast<std::int64_t>(operand_va + 4));
    put_u32_at(text, call_operand, static_cast<std::uint32_t>(displacement));
    if (second_call_operand != kNoOffset) {
        const std::uint32_t target2_va =
            image_base + text_rva + text_offset + second_entry_value;
        const std::uint32_t operand2_va =
            image_base + text_rva + second_call_operand;
        const std::int32_t displacement2 = static_cast<std::int32_t>(
            static_cast<std::int64_t>(target2_va) -
            static_cast<std::int64_t>(operand2_va + 4));
        put_u32_at(text, second_call_operand,
                   static_cast<std::uint32_t>(displacement2));
    }
    return {};
}

// 批 81（C81-1b）：独立 exe loader 机器码。
//   hself = GetModuleHandleW(NULL)
//   hKrnln = ecxx_loader_extract(hself, descriptor)
//   fn = GetProcAddress(hKrnln, "GetNewSock")
//   entry = fn(1000)
//   entry(LinkImageBase)
//   ExitProcess(0)
// 失败：文案由 C 桩输出（发布版 MessageBoxA / debug stderr），这里退出 1。
// 与 ECL `-d` loader 的调用序列一致（研究 §3.2 步骤 12–15）。
struct IndependentExeCode {
    std::vector<std::uint8_t> code;
    std::uint32_t stub_extract_call = kNoOffset;  // rel32 操作数（code 内）
    std::uint32_t stub_message_invalid_call = kNoOffset;
    std::uint32_t stub_message_iface_call = kNoOffset;
    std::uint32_t stub_uef_call = kNoOffset;  // T4b（仅 --debug-build）
    std::uint32_t stub_dbwin_call = kNoOffset;  // DBWIN 转发（仅 debug）
    std::uint32_t stub_spec_call = kNoOffset;  // spec GetNewInf（仅 debug）
};

IndependentExeCode build_independent_exe_code(
    const LoaderExeOptions& options, const DataLayout& data,
    const ImportLayout& imports) {
    const std::uint32_t image_va = options.image_base + options.image_rva;
    const std::uint32_t descriptor_va =
        options.image_base + options.image_rva + data.descriptor_offset;
    const std::uint32_t string_base = options.image_base;

    const auto slot = [&](std::string_view name) {
        return options.image_base + import_slot_rva(imports, name);
    };
    const std::uint32_t iat_get_module = slot("GetModuleHandleW");
    const std::uint32_t iat_get_proc = slot("GetProcAddress");
    const std::uint32_t iat_exit = slot("ExitProcess");

    IndependentExeCode result;
    CodeBuilder c;
    c.byte(0x55);                // push ebp
    c.byte(0x8B); c.byte(0xEC);  // mov ebp,esp
    if (options.debug_build) {
        // T4b：进入解包/krnln 之前安装 UEF。
        result.stub_uef_call = static_cast<std::uint32_t>(c.position() + 1);
        c.byte(0xE8);
        c.u32(0);
    }
    if (options.debug_build && options.dbwin_forward &&
        data.dbwin_ctx_rva != 0) {
        // DBWIN 转发：out=GetStdHandle(STD_OUTPUT_HANDLE)，ctx 在 .data。
        c.push_imm(0xFFFFFFF5u);  // STD_OUTPUT_HANDLE = -11
        c.call_iat(slot("GetStdHandle"));
        c.push_eax();
        c.push_imm_abs(options.image_base + data.dbwin_ctx_rva);
        result.stub_dbwin_call =
            static_cast<std::uint32_t>(c.position() + 1);
        c.byte(0xE8);
        c.u32(0);
        c.add_esp_imm32(8);
    }

    // hself = GetModuleHandleW(NULL)
    c.push_imm(0);
    c.call_iat(iat_get_module);

    // ecxx_loader_extract(hself, descriptor)
    c.push_imm_abs(descriptor_va);
    c.push_eax();
    {
        const std::size_t operand = c.position() + 1;
        c.byte(0xE8);
        c.u32(0);
        result.stub_extract_call = static_cast<std::uint32_t>(operand);
    }
    c.add_esp_imm32(8);
    c.test_eax_eax();
    const std::size_t jfail_extract = c.jcc32_placeholder(0x84);

    // esi = hKrnln; fn = GetProcAddress(hKrnln, "GetNewSock")
    c.mov_esi_eax();
    c.push_imm_abs(string_base + data.getnewsock_rva);
    c.push_esi();
    c.call_iat(iat_get_proc);
    c.test_eax_eax();
    const std::size_t jfail_proc = c.jcc32_placeholder(0x84);

    if (options.debug_build) {
        // 调试版：在 fn(1000) 前 patch ODS（同步 stdout），声明 spec 时
        // 再初始化其函数表。保存 GetNewSock 指针于 eax。
        c.push_eax();
        c.push_imm(options.init_spec ? 1u : 0u);  // want_spec
        c.push_esi();                              // hKrnln
        result.stub_spec_call =
            static_cast<std::uint32_t>(c.position() + 1);
        c.byte(0xE8);
        c.u32(0);
        c.add_esp_imm32(8);
        c.pop_eax();
    }

    // entry = fn(1000)
    c.push_imm(1000);
    c.byte(0xFF); c.byte(0xD0);  // call eax
    c.test_eax_eax();
    const std::size_t jfail_entry = c.jcc32_placeholder(0x84);

    // entry(LinkImageBase)；成功后退出 0。
    c.push_imm(image_va);
    c.byte(0xFF); c.byte(0xD0);  // call eax
    c.push_imm(0);
    c.call_iat(iat_exit);
    c.leave();
    c.ret();

    // 失败文案：ecxx_loader_message(descriptor, text)；随后 ExitProcess(1)。
    const auto emit_message = [&](std::uint32_t text_rva,
                                  std::uint32_t& operand_out) {
        c.push_imm_abs(string_base + text_rva);
        c.push_imm_abs(descriptor_va);
        const std::size_t operand = c.position() + 1;
        c.byte(0xE8);
        c.u32(0);
        operand_out = static_cast<std::uint32_t>(operand);
        c.add_esp_imm32(8);
        c.push_imm(1);
        c.call_iat(iat_exit);
        c.leave();
        c.ret();
    };
    const std::size_t fail_iface = c.position();
    emit_message(data.message_iface_rva, result.stub_message_iface_call);
    const std::size_t fail_proc = c.position();
    emit_message(data.message_invalid_rva, result.stub_message_invalid_call);
    const std::size_t fail_extract = c.position();
    c.push_imm(1);
    c.call_iat(iat_exit);
    c.leave();
    c.ret();

    c.patch_rel32(jfail_entry, fail_iface);
    c.patch_rel32(jfail_proc, fail_proc);
    c.patch_rel32(jfail_extract, fail_extract);
    result.code = c.take();
    return result;
}

// ---- 批 80：动态 DLL loader 机器码 ----

struct DllStringLayout {
    std::uint32_t fnr_rva = 0;
    std::uint32_t fne_rva = 0;
    std::uint32_t getnewsock_rva = 0;
    std::uint32_t error_rva = 0;
    std::uint32_t message_rva = 0;
    std::uint32_t path_rva = 0;
    std::uint32_t regkey_rva = 0;
    // 批 81（C81-2）：独立 loader 的失败文案（ECL -d exe §2.8）。
    std::uint32_t message_invalid_rva = 0;
    std::uint32_t message_iface_rva = 0;
};

// 批 81（C81-2）：独立 DLL loader 参数。非空时 loader 走“C 桩解包 +
// %TEMP% 加载 krnln”分支，imports 使用 independent_loader_imports()。
struct LoaderDllIndepParams {
    std::uint32_t descriptor_va = 0;
    std::uint32_t iat_get_proc_address = 0;
    std::uint32_t iat_exit_process = 0;
    std::uint32_t iat_free_library = 0;
    // 批 99-B：--debug-build 的 GetNewSock 失败块写 stderr 用的 IAT 槽。
    // 独立模式导入集合（independent_loader_imports）与默认模式布局不同，
    // 必须按 import_slot_rva 解析后填入，不能套 iat_base + kIat*。
    std::uint32_t iat_get_std_handle = 0;
    std::uint32_t iat_write_file = 0;
};

struct LoaderDllCode {
    std::vector<std::uint8_t> code;
    std::vector<std::uint32_t> relocations;
    std::uint32_t dllmain_offset = 0;
    std::uint32_t loader_offset = 0;
    std::uint32_t trampoline_offset = 0;
    // T4b：调试版 loader 入口的 UEF 安装调用（rel32 操作数，code 内）。
    std::uint32_t stub_uef_call = kNoOffset;
    // 需回填到合并后 .text 中 C 桩函数偏移的 rel32 call 操作数
    // （相对 code 缓冲；独立模式专用，kNoOffset 表示未使用）。
    std::uint32_t stub_extract_call = kNoOffset;
    std::uint32_t stub_message_call = kNoOffset;
};

LoaderDllCode build_loader_dll_code(
    std::uint32_t image_base, std::uint32_t image_rva,
    std::uint32_t state_rva, const DllStringLayout& strings,
    bool registry_fallback, bool debug_build,
    std::uint32_t iat_get_std_handle, std::uint32_t iat_write_file,
    const LoaderDllIndepParams* indep) {
    const std::uint32_t iat_base = image_base + kRdataRva;
    const std::uint32_t state = image_base + state_rva;
    const std::uint32_t string_base = image_base;

    LoaderDllCode result;
    CodeBuilder c;
    c.enable_relocations(&result.relocations);

    // ---- DllMain ----
    result.dllmain_offset = static_cast<std::uint32_t>(c.position());
    c.byte(0x55);                    // push ebp
    c.byte(0x8B); c.byte(0xEC);      // mov ebp,esp
    if (indep != nullptr) {
        // 独立模式：attach/detach 都要知道本 DLL 的 HMODULE（资源查找必须
        // 用 DLL 自身句柄，禁止 GetModuleHandleW(NULL)）。DllMain 的
        // 第一个参数即 hInstance，保存到 state+0x14。
        c.mov_eax_ebp_disp8(0x08);
        c.mov_abs_eax(state + 0x14);
    }
    c.byte(0x83); c.byte(0x7D); c.byte(0x0C); c.byte(0x01);
    const std::size_t jnot_attach = c.jcc32_placeholder(0x85);
    c.byte(0xB8); c.u32(1);          // mov eax,1（attach 恒 TRUE）
    c.leave();
    c.ret_imm16(0x0C);
    const std::size_t not_attach = c.position();
    c.patch_rel32(jnot_attach, not_attach);
    c.byte(0x83); c.byte(0x7D); c.byte(0x0C); c.byte(0x00);
    const std::size_t jnot_detach = c.jcc32_placeholder(0x85);
    // detach：cleanup()（仅在非进程终止时）。DllMain 的 lpReserved
    // [ebp+0x10] 非 0 表示进程正在退出：此时 krnln 的运行期/堆已进入
    // 退出清理（实测调用帮助向量 MFree 会 AV），直接跳过；OS 会回收
    // 整个地址空间。FreeLibrary（lpReserved == 0）仍执行槽清理。
    c.byte(0x83); c.byte(0x7D); c.byte(0x10); c.byte(0x00);  // cmp [ebp+0x10],0
    const std::size_t jskip_cleanup_terminating =
        c.jcc32_placeholder(0x85);
    c.mov_eax_abs(state + 4);
    c.test_eax_eax();
    const std::size_t jskip_cleanup = c.jcc32_placeholder(0x84);
    c.call_eax();
    const std::size_t skip_cleanup = c.position();
    c.patch_rel32(jskip_cleanup, skip_cleanup);
    c.patch_rel32(jskip_cleanup_terminating, skip_cleanup);
    // detach：notify(GetNewSock)
    c.mov_eax_abs(state + 8);
    c.test_eax_eax();
    const std::size_t jskip_notify = c.jcc32_placeholder(0x84);
    c.push_mem_abs(state + 0);
    c.call_eax();
    const std::size_t skip_notify = c.position();
    c.patch_rel32(jskip_notify, skip_notify);
    // detach：FreeLibrary(krnln)
    c.mov_eax_abs(state + 0x0C);
    c.test_eax_eax();
    const std::size_t jskip_free = c.jcc32_placeholder(0x84);
    c.push_eax();
    c.call_iat(indep != nullptr ? indep->iat_free_library
                                : iat_base + kIatFreeLibrary);
    const std::size_t skip_free = c.position();
    c.patch_rel32(jskip_free, skip_free);
    const std::size_t done = c.position();
    c.patch_rel32(jnot_detach, done);
    c.leave();
    c.ret_imm16(0x0C);

    // ---- loader ----
    result.loader_offset = static_cast<std::uint32_t>(c.position());
    if (indep != nullptr) {
        // 独立编译（C81-2）：首次导出调用才解包并加载 krnln。
        //   ecxx_loader_extract(hInstance, descriptor)
        //   GetNewSock(1002/1003) → entry(LinkImageBase)
        c.byte(0x55);                // push ebp
        c.byte(0x8B); c.byte(0xEC);  // mov ebp,esp
        if (debug_build) {
            // T4b：首次导出调用进入解包/krnln 前安装 UEF。
            result.stub_uef_call =
                static_cast<std::uint32_t>(c.position() + 1);
            c.byte(0xE8);
            c.u32(0);
        }
        c.push_imm_abs(indep->descriptor_va);
        c.push_mem_abs(state + 0x14);  // DllMain attach 保存的 hInstance
        {
            const std::size_t operand = c.position() + 1;
            c.byte(0xE8);
            c.u32(0);
            result.stub_extract_call = static_cast<std::uint32_t>(operand);
        }
        c.add_esp_imm32(8);
        c.test_eax_eax();
        const std::size_t jfail_extract = c.jcc32_placeholder(0x84);
        c.mov_abs_eax(state + 0x0C);  // hKrnln
        c.mov_esi_eax();
        c.push_imm_abs(string_base + strings.getnewsock_rva);
        c.push_esi();
        c.call_iat(indep->iat_get_proc_address);
        c.test_eax_eax();
        const std::size_t jfail_proc = c.jcc32_placeholder(0x84);
        c.mov_esi_eax();              // esi = fn
        c.push_imm(1002);             // notify
        c.call_esi();
        c.test_eax_eax();
        const std::size_t jfail_notify = c.jcc32_placeholder(0x84);
        c.mov_abs_eax(state + 8);
        // ECL 默认动态 DLL loader 实测（dll_default.dll 0x1000122F-0x10001239）：
        //   push 1003; mov ebx,<state>; call fn
        // 即 `GetNewSock(1003)` 要求 EBX = 本映像的状态块（[0x10003000]）。
        // krnln 把它记入内部“退出回调”表，MExitProcess/ExitProcess 时按
        // `state[1]` 调 cleanup。缺这一步时 EBX 是宿主栈值，退出链会把
        // 栈地址当状态块并 `call [栈垃圾]`（0xC0000005，B101d）。
        c.push_imm(1003);             // entry
        c.mov_ebx_imm_abs(state);
        c.call_esi();
        c.test_eax_eax();
        const std::size_t jfail_entry = c.jcc32_placeholder(0x84);
        c.mov_abs_edx(state + 0);     // fn(1003) 后 EDX（ECL 实测）
        c.call_next();
        {
            const std::uint32_t return_after =
                static_cast<std::uint32_t>(c.position());
            const std::int32_t delta = static_cast<std::int32_t>(
                static_cast<std::int64_t>(image_rva) -
                static_cast<std::int64_t>(kTextRva + return_after));
            c.add_dword_esp_imm32(static_cast<std::uint32_t>(delta));
        }
        c.call_eax();                 // entry(LinkImageBase)
        c.mov_abs_eax(state + 4);     // cleanup 回调 = entry 返回值
        c.sub_esp_imm32(4);
        c.pop_abs(state + 0x10);
        c.leave();
        c.ret();

        // 失败：解包失败由 C 桩按发布版/debug 输出；GetNewSock(1002/1003)
        // 失败在发布版走 C 桩 MessageBoxA，--debug-build 直接在 loader
        // 机器码里写 stderr（不弹模态），随后 ExitProcess(1)。
        // 独立模式的 IAT 基址/布局由 indep 参数给出（不能用 iat_base +
        // kIat*，那是默认 loader 的布局）。
        const auto emit_debug_failure =
            [&](std::uint32_t text_rva, std::uint32_t text_size) {
                // 独立 loader 不预留栈帧：在失败块内临时下移 esp，借用
                // [ebp-0x10C] 存放 WriteFile 的 lpNumberOfBytesWritten。
                c.sub_esp_imm32(0x10C);
                c.push_imm(0xFFFFFFF4u);      // STD_ERROR_HANDLE = -12
                c.call_iat(indep->iat_get_std_handle);
                c.push_imm(0);                // lpOverlapped = NULL
                c.lea_ebx_ebp(-0x10C);        // &written
                c.byte(0x53);                 // push ebx
                c.push_imm(text_size);
                c.push_imm_abs(string_base + text_rva);  // lpBuffer
                c.byte(0x50);                 // push eax（hStdErr）
                c.call_iat(indep->iat_write_file);
                c.push_imm(1);                // ExitProcess(1)
                c.call_iat(indep->iat_exit_process);
                c.leave();
                c.ret();
            };
        if (debug_build) {
            const std::size_t fail_iface = c.position();
            emit_debug_failure(
                strings.message_iface_rva,
                static_cast<std::uint32_t>(sizeof(kKernelIfaceMessage) - 1));
            const std::size_t fail_proc = c.position();
            emit_debug_failure(
                strings.message_invalid_rva,
                static_cast<std::uint32_t>(sizeof(kKernelInvalidMessage) - 1));
            const std::size_t fail_extract = c.position();
            // 解包/加载失败文案已由 C 桩写出，这里只终止进程。
            c.push_imm(1);
            c.call_iat(indep->iat_exit_process);
            c.leave();
            c.ret();
            c.patch_rel32(jfail_entry, fail_iface);
            c.patch_rel32(jfail_notify, fail_proc);
            c.patch_rel32(jfail_proc, fail_proc);
            c.patch_rel32(jfail_extract, fail_extract);
        } else {
            // 发布版：保持 ECL 原生路径（C 桩 MessageBoxA + ExitProcess(1)）。
            const std::size_t fail_iface = c.position();
            c.push_imm_abs(string_base + strings.message_iface_rva);
            const std::size_t jmp_message = c.jmp32_placeholder();
            const std::size_t fail_proc = c.position();
            c.push_imm_abs(string_base + strings.message_invalid_rva);
            const std::size_t call_message = c.position();
            c.push_imm_abs(indep->descriptor_va);
            {
                const std::size_t operand = c.position() + 1;
                c.byte(0xE8);
                c.u32(0);
                result.stub_message_call =
                    static_cast<std::uint32_t>(operand);
            }
            c.add_esp_imm32(8);
            c.push_imm(1);
            c.call_iat(indep->iat_exit_process);
            c.leave();
            c.ret();
            const std::size_t fail_extract = c.position();
            c.push_imm(1);
            c.call_iat(indep->iat_exit_process);
            c.leave();
            c.ret();
            c.patch_rel32(jmp_message, call_message);
            c.patch_rel32(jfail_entry, fail_iface);
            c.patch_rel32(jfail_notify, fail_proc);
            c.patch_rel32(jfail_proc, fail_proc);
            c.patch_rel32(jfail_extract, fail_extract);
        }

        // ---- 共享跳板 ----
        result.trampoline_offset =
            static_cast<std::uint32_t>(c.position());
        c.cmp_mem_abs_imm8(state + 0x10, 0x00);
        const std::size_t jready = c.jcc32_placeholder(0x85);
        c.byte(0x60);                 // pusha
        const std::size_t call_op = c.position();
        c.byte(0xE8);
        c.u32(0);
        c.patch_rel32(call_op + 1, result.loader_offset);
        c.byte(0x61);                 // popa
        const std::size_t ready = c.position();
        c.patch_rel32(jready, ready);
        c.add_eax_mem_abs(state + 0x10);
        c.jmp_eax();
        result.code = c.take();
        return result;
    }
    c.byte(0x55);                    // push ebp
    c.byte(0x8B); c.byte(0xEC);      // mov ebp,esp
    c.sub_esp_imm32(0x10C);          // ECL: add esp,0xfffffef4
    if (debug_build) {
        // T4b：首次导出调用进入 krnln 前安装 UEF。
        result.stub_uef_call =
            static_cast<std::uint32_t>(c.position() + 1);
        c.byte(0xE8);
        c.u32(0);
    }
    // GetModuleFileNameA(NULL, dir, 0x104)
    c.push_imm(0x104);
    c.lea_eax_ebp(-0x104);
    c.push_eax();
    c.byte(0x6A); c.byte(0x00);
    c.call_iat(iat_base + kIatGetModuleFileNameA);
    // 截断到最后一个 '\'
    c.lea_eax_ebp(-0x104);
    c.push_eax();
    c.call_iat(iat_base + kIatLstrlenA);
    c.lea_ebx_ebp(-0x104);
    c.byte(0x03); c.byte(0xD8);      // add ebx,eax
    const std::size_t scan = c.position();
    c.byte(0x4B);                    // dec ebx
    c.cmp_byte_ptr_ebx_imm8(0x5C);   // cmp byte [ebx],'\'
    c.jcc8(0x75, scan);              // jne scan
    c.mov_byte_ptr_ebx_disp8_imm8(1, 0);
    // lstrcatA(dir,"krnln.fnr"); LoadLibraryA(dir)
    c.push_imm_abs(string_base + strings.fnr_rva);
    c.lea_eax_ebp(-0x104);
    c.push_eax();
    c.call_iat(iat_base + kIatLstrcatA);
    c.push_eax();
    c.call_iat(iat_base + kIatLoadLibraryA);
    c.test_eax_eax();
    const std::size_t jloaded = c.jcc32_placeholder(0x85);
    std::size_t jfail_open = 0;
    std::size_t jfail_query = 0;
    std::size_t jfail_fne = 0;
    std::size_t jhas_slash = 0;
    if (registry_fallback) {
        // RegOpenKeyExA(HKCU, key, 0, KEY_READ, &key)
        c.lea_eax_ebp(-0x108);
        c.push_eax();
        c.push_imm(0x20019);
        c.byte(0x6A); c.byte(0x00);
        c.push_imm_abs(string_base + strings.regkey_rva);
        c.push_imm(0x80000001);
        c.call_iat(iat_base + kIatRegOpenKeyExA);
        c.test_eax_eax();
        jfail_open = c.jcc32_placeholder(0x85);
        // RegQueryValueExA(key,"Path",0,0,dir,&size)
        c.byte(0xC7); c.byte(0x85);
        c.u32(0xFFFFFEF4u);          // [ebp-0x10C]
        c.u32(0x103);
        c.lea_eax_ebp(-0x10C);
        c.push_eax();
        c.lea_eax_ebp(-0x104);
        c.push_eax();
        c.byte(0x6A); c.byte(0x00);
        c.byte(0x6A); c.byte(0x00);
        c.push_imm_abs(string_base + strings.path_rva);
        c.push_ebp_slot(-0x108);
        c.call_iat(iat_base + kIatRegQueryValueExA);
        c.push_eax();                // 保存返回值
        c.push_ebp_slot(-0x108);
        c.call_iat(iat_base + kIatRegCloseKey);
        c.pop_eax();
        c.test_eax_eax();
        jfail_query = c.jcc32_placeholder(0x85);
        // 规范化结尾 '\'
        c.lea_eax_ebp(-0x104);
        c.push_eax();
        c.call_iat(iat_base + kIatLstrlenA);
        c.lea_ebx_ebp(-0x104);
        c.byte(0x03); c.byte(0xD8);
        c.byte(0x4B);
        c.cmp_byte_ptr_ebx_imm8(0x5C);
        jhas_slash = c.jcc32_placeholder(0x84);  // je has_slash
        c.mov_byte_ptr_ebx_imm8(0x5C);
        c.mov_byte_ptr_ebx_disp8_imm8(1, 0);
        const std::size_t has_slash = c.position();
        c.patch_rel32(jhas_slash, has_slash);
        // lstrcatA(dir,"krnln.fne"); LoadLibraryA(dir)
        c.push_imm_abs(string_base + strings.fne_rva);
        c.lea_eax_ebp(-0x104);
        c.push_eax();
        c.call_iat(iat_base + kIatLstrcatA);
        c.push_eax();
        c.call_iat(iat_base + kIatLoadLibraryA);
        c.test_eax_eax();
        jfail_fne = c.jcc32_placeholder(0x84);  // je fail
    }
    const std::size_t loaded = c.position();
    c.patch_rel32(jloaded, loaded);
    c.mov_abs_eax(state + 0x0C);      // hKrnln
    c.mov_esi_eax();
    // GetProcAddress(h,"GetNewSock")
    c.push_imm_abs(string_base + strings.getnewsock_rva);
    c.push_esi();
    c.call_iat(iat_base + kIatGetProcAddress);
    c.test_eax_eax();
    const std::size_t jfail_proc = c.jcc32_placeholder(0x84);
    c.mov_esi_eax();                  // esi = fn
    // fn(1002) → notify 回调
    c.push_imm(1002);
    c.call_esi();
    c.test_eax_eax();
    const std::size_t jfail_notify = c.jcc32_placeholder(0x84);
    c.mov_abs_eax(state + 8);
    // fn(1003) → entry
    // ECL 实测（dll_default.dll 0x1000122F-0x10001239）：
    //   push 0x3eb; mov ebx,0x10003000; call edx
    // EBX = 本映像状态块，krnln 记入退出回调表；缺这一步退出链会把宿主
    // 栈值当状态块 `call [state+4]` → AV（B101d）。
    c.push_imm(1003);
    c.mov_ebx_imm_abs(state);
    c.call_esi();
    c.test_eax_eax();
    const std::size_t jfail_entry = c.jcc32_placeholder(0x84);
    // ECL 实测：detach notify 的实参是 fn(1003) 调用后 EDX 的值（样本为 1），
    // 不是 GetNewSock 指针。传错会让 krnln 在卸载时崩（CreateWin 路径）。
    c.mov_abs_edx(state + 0);
    // ECL 实测技巧（dll_default.dll 0x10001245-0x1000125B）：
    //   call $+5; add dword [esp], (image_rva - 返回地址 RVA)
    //   call entry          ; 栈顶值即唯一实参 LinkImageBase
    //   mov [cleanup],eax
    //   sub esp,4; pop [image_base]（读 [esp]，不改 esp）
    c.call_next();
    {
        const std::uint32_t return_after =
            static_cast<std::uint32_t>(c.position());
        const std::int32_t delta = static_cast<std::int32_t>(
            static_cast<std::int64_t>(image_rva) -
            static_cast<std::int64_t>(kTextRva + return_after));
        c.add_dword_esp_imm32(static_cast<std::uint32_t>(delta));
    }
    c.call_eax();                     // entry(LinkImageBase)
    c.mov_abs_eax(state + 4);         // cleanup 回调 = entry 返回值
    c.sub_esp_imm32(4);
    c.pop_abs(state + 0x10);          // [state+0x10] = LinkImage 基址
    c.leave();
    c.ret();

    // 失败：先卸载已加载的 krnln，再 MessageBoxA + ExitProcess(-1)。
    const std::size_t fail_free = c.position();
    c.mov_eax_abs(state + 0x0C);
    c.test_eax_eax();
    const std::size_t jfail_msg = c.jcc32_placeholder(0x84);
    c.push_eax();
    c.call_iat(iat_base + kIatFreeLibrary);
    c.mov_abs_imm32(state + 0x0C, 0);
    c.mov_abs_imm32(state + 0x10, 0);
    c.mov_abs_imm32(state + 4, 0);
    c.mov_abs_imm32(state + 8, 0);
    c.mov_abs_imm32(state + 0, 0xFFFFFFFFu);
    const std::size_t fail = c.position();
    c.patch_rel32(jfail_msg, fail);
    if (debug_build) {
        // 批 86（C86-0b）同口径：调试版失败路径写 stderr + ExitProcess(-1)，
        // 不弹 MessageBox。发布版保持 ECL 原文/模态，字节不变。
        // WriteFile(hStdErr, message, strlen(message), &written, NULL)
        c.push_imm(0xFFFFFFF4u);      // STD_ERROR_HANDLE = -12
        c.call_iat(iat_get_std_handle);
        c.push_imm(0);                // lpOverlapped = NULL
        c.lea_ebx_ebp(-0x10C);        // &written（栈帧内暂存）
        c.byte(0x53);                 // push ebx
        c.push_imm(static_cast<std::uint32_t>(sizeof(kErrorMessage) - 1));
        c.push_imm_abs(string_base + strings.message_rva);  // lpBuffer
        c.byte(0x50);                 // push eax（hStdErr）
        c.call_iat(iat_write_file);
        c.push_imm(0xFFFFFFFFu);      // ExitProcess(-1)
        c.call_iat(iat_base + kIatExitProcess);
    } else {
        c.push_imm(0x10);             // MB_ICONERROR
        c.push_imm_abs(string_base + strings.error_rva);
        c.push_imm_abs(string_base + strings.message_rva);
        c.byte(0x6A); c.byte(0x00);
        c.call_iat(iat_base + kIatMessageBoxA);
        c.push_imm(0xFFFFFFFFu);
        c.call_iat(iat_base + kIatExitProcess);
    }
    c.leave();
    c.ret();

    c.patch_rel32(jfail_proc, fail_free);
    c.patch_rel32(jfail_notify, fail_free);
    c.patch_rel32(jfail_entry, fail_free);
    if (registry_fallback) {
        c.patch_rel32(jfail_open, fail);
        c.patch_rel32(jfail_query, fail);
        c.patch_rel32(jfail_fne, fail);
    }

    // ---- 共享跳板 ----
    result.trampoline_offset = static_cast<std::uint32_t>(c.position());
    c.cmp_mem_abs_imm8(state + 0x10, 0x00);
    const std::size_t jready = c.jcc32_placeholder(0x85);  // jne ready
    c.byte(0x60);                     // pusha
    const std::size_t call_op = c.position();
    c.byte(0xE8);
    c.u32(0);
    c.patch_rel32(call_op + 1, result.loader_offset);
    c.byte(0x61);                     // popa
    const std::size_t ready = c.position();
    c.patch_rel32(jready, ready);
    c.add_eax_mem_abs(state + 0x10);
    c.jmp_eax();

    result.code = c.take();
    return result;
}

// 批 81（C81-1b）：独立 exe 解包描述表（与 DLL 独立模式同格式）。
//   u32 asset_count / flags / outlib_offset / kernel_index / kernel_offset；
//   { resource_offset, file_offset }×count；随后 4B 对齐 UTF-16 字符串。
common::Result<std::vector<std::uint8_t>> build_independent_exe_descriptor(
    const LoaderExeOptions& options) {
    const std::uint32_t asset_count =
        static_cast<std::uint32_t>(options.assets.size());
    std::vector<std::uint8_t> descriptor(5 * 4 + asset_count * 8u, 0);
    std::string error;
    const auto append_wide = [&](std::string_view utf8,
                                 std::uint32_t& offset) -> bool {
        auto wide = common::utf8_to_wide(utf8);
        if (!wide.ok()) {
            error = "loader: 资产字符串转换失败";
            return false;
        }
        offset = align_up(static_cast<std::uint32_t>(descriptor.size()), 4u);
        descriptor.resize(offset, 0);
        for (const wchar_t ch : wide.value()) {
            const std::uint16_t unit = static_cast<std::uint16_t>(ch);
            descriptor.push_back(static_cast<std::uint8_t>(unit & 0xFF));
            descriptor.push_back(
                static_cast<std::uint8_t>((unit >> 8) & 0xFF));
        }
        descriptor.push_back(0);
        descriptor.push_back(0);
        return true;
    };
    std::uint32_t outlib_offset = 0;
    std::uint32_t kernel_offset = 0;
    if (!append_wide(options.outlib_dir, outlib_offset)) {
        return common::Status::failure(error);
    }
    const std::string& kernel_name =
        options.kernel_file_name.empty() ? options.assets.front().file_name
                                         : options.kernel_file_name;
    if (!append_wide(kernel_name, kernel_offset)) {
        return common::Status::failure(error);
    }
    put_u32_at(descriptor, 0, asset_count);
    put_u32_at(descriptor, 4, options.debug_build ? 1u : 0u);
    put_u32_at(descriptor, 8, outlib_offset);
    put_u32_at(descriptor, 12, 0);  // 内核资产恒为第 0 项
    put_u32_at(descriptor, 16, kernel_offset);
    for (std::uint32_t i = 0; i < asset_count; ++i) {
        std::uint32_t resource_offset = 0;
        std::uint32_t file_offset = 0;
        if (!append_wide(options.assets[i].resource_name, resource_offset) ||
            !append_wide(options.assets[i].file_name, file_offset)) {
            return common::Status::failure(error);
        }
        put_u32_at(descriptor, 20 + i * 8u, resource_offset);
        put_u32_at(descriptor, 24 + i * 8u, file_offset);
    }
    return descriptor;
}

std::uint32_t align_rva(std::uint32_t value, std::uint32_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

}  // namespace

common::Result<LoaderExe> emit_loader_exe(
    std::span<const std::uint8_t> link_image,
    const LoaderExeOptions& options) {
    if (link_image.size() < 0x58) {
        return common::Status::failure(
            "loader: LinkImage 小于 0x58 字节，拒绝封装");
    }
    if (options.image_rva < 0x1000 ||
        (options.image_rva & (kSectionAlignment - 1)) != 0) {
        return common::Status::failure(
            "loader: image_rva 必须按 0x1000 对齐");
    }

    // ---- 批 81（C81-1b）：独立编译 exe（LinkImage + 内嵌资产 loader）----
    if (options.independent) {
        if (options.assets.empty()) {
            return common::Status::failure(
                "loader: 独立编译缺少内嵌资产表");
        }
        ImportLayout imports =
            build_rdata(independent_exe_loader_imports(options.debug_build));
        for (const char* required :
             {"GetModuleHandleW", "GetProcAddress", "ExitProcess"}) {
            if (import_slot_rva(imports, required) == 0) {
                return common::Status::failure(
                    std::string("loader: 独立 exe 缺少必要导入 ") + required);
            }
        }

        // 读取预编译解包桩（与 C81-2 DLL 同一份 C 源）。
        StubObjectData stub;
        std::size_t stub_text_index = static_cast<std::size_t>(-1);
        std::size_t stub_rdata_index = static_cast<std::size_t>(-1);
        std::uint32_t stub_extract_value = 0;
        std::uint32_t stub_message_value = 0;
        {
            std::string error;
            // 独立 exe 变体：额外验证写失败（debug 非模态），DLL 变体不变。
            const std::span<const std::uint8_t> stub_bytes(
                detail::kLoaderExeExtractStub,
                detail::kLoaderExeExtractStubSize);
            if (!read_stub_object(stub_bytes, stub, error)) {
                return common::Status::failure(error);
            }
            bool found_extract = false;
            bool found_message = false;
            for (std::size_t i = 0; i < stub.sections.size(); ++i) {
                const StubSectionData& section = stub.sections[i];
                if (section.name == ".text") {
                    stub_text_index = i;
                } else if (section.name == ".rdata") {
                    stub_rdata_index = i;
                } else if ((section.name == ".data" ||
                            section.name == ".bss") &&
                           (section.virtual_size != 0 ||
                            !section.data.empty())) {
                    return common::Status::failure(
                        "loader: 解包桩不支持非空 " + section.name + " 节");
                }
            }
            if (stub_text_index == static_cast<std::size_t>(-1)) {
                return common::Status::failure(
                    "loader: 解包桩缺少 .text 节");
            }
            const std::int32_t text_section =
                static_cast<std::int32_t>(stub_text_index) + 1;
            for (const StubSymbolData& symbol : stub.symbols) {
                if (symbol.section != text_section) continue;
                if (symbol.name == "_ecxx_loader_extract") {
                    stub_extract_value = symbol.value;
                    found_extract = true;
                } else if (symbol.name == "_ecxx_loader_message") {
                    stub_message_value = symbol.value;
                    found_message = true;
                }
            }
            if (!found_extract || !found_message) {
                return common::Status::failure(
                    "loader: 解包桩缺少 ecxx_loader_extract/"
                    "ecxx_loader_message 符号");
            }
        }
        // 追加解包桩 .rdata（4 字节对齐；C 桩字符串常量）。
        const std::uint32_t stub_rdata_offset = align_up(
            static_cast<std::uint32_t>(imports.bytes.size()), 4u);
        imports.bytes.resize(stub_rdata_offset, 0);
        if (stub_rdata_index != static_cast<std::size_t>(-1)) {
            imports.bytes.insert(
                imports.bytes.end(),
                stub.sections[stub_rdata_index].data.begin(),
                stub.sections[stub_rdata_index].data.end());
        }

        // 描述表 + .data 布局（LinkImage 在节首，固定 VA）。
        auto descriptor = build_independent_exe_descriptor(options);
        if (!descriptor.ok()) {
            return descriptor.status();
        }
        DataLayout data = build_independent_exe_data(
            link_image, options.image_rva, descriptor.value(),
            options.debug_build);
        IndependentExeCode generated =
            build_independent_exe_code(options, data, imports);

        // 合并 loader 机器码 + 解包桩 .text，回填桩函数调用。
        std::vector<std::uint8_t> text = std::move(generated.code);
        const std::uint32_t stub_text_offset = align_up(
            static_cast<std::uint32_t>(text.size()), 16u);
        text.resize(stub_text_offset, 0);
        text.insert(text.end(), stub.sections[stub_text_index].data.begin(),
                    stub.sections[stub_text_index].data.end());
        const auto patch_stub_call = [&](std::uint32_t operand,
                                         std::uint32_t target_offset) {
            if (operand == kNoOffset) return;
            const std::int32_t displacement = static_cast<std::int32_t>(
                static_cast<std::int64_t>(target_offset) -
                static_cast<std::int64_t>(operand + 4));
            put_u32_at(text, operand,
                       static_cast<std::uint32_t>(displacement));
        };
        patch_stub_call(generated.stub_extract_call,
                        stub_text_offset + stub_extract_value);
        patch_stub_call(generated.stub_message_invalid_call,
                        stub_text_offset + stub_message_value);
        patch_stub_call(generated.stub_message_iface_call,
                        stub_text_offset + stub_message_value);

        const auto resolve_stub_symbol =
            [&](const StubSymbolData& symbol, std::uint32_t& value,
                std::string& error) -> bool {
            if (symbol.section ==
                static_cast<std::int32_t>(stub_text_index) + 1) {
                value = options.image_base + kTextRva + stub_text_offset +
                        symbol.value;
                return true;
            }
            if (stub_rdata_index != static_cast<std::size_t>(-1) &&
                symbol.section ==
                    static_cast<std::int32_t>(stub_rdata_index) + 1) {
                value = options.image_base + kRdataRva + stub_rdata_offset +
                        symbol.value;
                return true;
            }
            if (symbol.section == 0) {
                const std::string name =
                    undecorate_import_symbol(symbol.name);
                const std::uint32_t slot =
                    name.empty() ? 0 : import_slot_rva(imports, name);
                if (slot == 0) {
                    error = "loader: 解包桩引用未知导入 " + symbol.name;
                    return false;
                }
                value = options.image_base + slot;
                return true;
            }
            error = "loader: 解包桩引用不支持的符号 " + symbol.name;
            return false;
        };
        const auto apply_stub_relocations =
            [&](const StubSectionData& section,
                std::vector<std::uint8_t>& buffer, std::uint32_t base_offset,
                std::uint32_t section_rva) -> common::Status {
            for (const StubReloc& reloc : section.relocs) {
                if (reloc.symbol_index >= stub.symbols.size()) {
                    return common::Status::failure(
                        "loader: 解包桩重定位符号下标越界");
                }
                const std::uint32_t source = base_offset + reloc.offset;
                if (static_cast<std::uint64_t>(source) + 4u >
                    buffer.size()) {
                    return common::Status::failure(
                        "loader: 解包桩重定位目标越界");
                }
                std::uint32_t target = 0;
                std::string error;
                if (!resolve_stub_symbol(
                        stub.symbols[reloc.symbol_index], target, error)) {
                    return common::Status::failure(error);
                }
                const std::uint32_t addend = get_u32_at(buffer, source);
                const std::uint32_t place_va =
                    options.image_base + section_rva + source;
                if (reloc.type == kCoffRelDir32) {
                    put_u32_at(buffer, source, target + addend);
                } else if (reloc.type == kCoffRelRel32) {
                    const std::int32_t displacement =
                        static_cast<std::int32_t>(
                            static_cast<std::int64_t>(target) + addend -
                            static_cast<std::int64_t>(place_va + 4));
                    put_u32_at(buffer, source,
                               static_cast<std::uint32_t>(displacement));
                } else {
                    return common::Status::failure(
                        "loader: 解包桩重定位类型不支持");
                }
            }
            return {};
        };
        if (auto status = apply_stub_relocations(
                stub.sections[stub_text_index], text, stub_text_offset,
                kTextRva);
            !status.ok()) {
            return status;
        }
        if (stub_rdata_index != static_cast<std::size_t>(-1)) {
            if (auto status = apply_stub_relocations(
                    stub.sections[stub_rdata_index], imports.bytes,
                    stub_rdata_offset, kRdataRva);
                !status.ok()) {
                return status;
            }
        }
        if (options.debug_build) {
            // T4b：调试版追加 UEF 桩（发布版不合并，字节不变）。
            DebugStubData uef;
            if (auto status = read_uef_stub(uef); !status.ok()) {
                return status;
            }
            const std::uint32_t uef_rdata_offset =
                append_stub_rdata(uef, imports.bytes);
            std::uint32_t uef_text_offset = 0;
            if (auto status = merge_debug_stub(
                    uef, options.image_base, kTextRva, kRdataRva,
                    uef_rdata_offset, imports, text, imports.bytes, nullptr,
                    generated.stub_uef_call, "UEF", uef_text_offset,
                    generated.stub_spec_call, uef.entry_value2);
                !status.ok()) {
                return status;
            }
            if (options.dbwin_forward) {
                // DBWIN 转发桩：第三方库直接 ODS 时仍转发到 stdout。
                DebugStubData dbwin;
                if (auto status = read_dbwin_stub(dbwin); !status.ok()) {
                    return status;
                }
                const std::uint32_t dbwin_rdata_offset =
                    append_stub_rdata(dbwin, imports.bytes);
                std::uint32_t dbwin_text_offset = 0;
                if (auto status = merge_debug_stub(
                        dbwin, options.image_base, kTextRva, kRdataRva,
                        dbwin_rdata_offset, imports, text, imports.bytes,
                        nullptr, generated.stub_dbwin_call, "DBWIN",
                        dbwin_text_offset);
                    !status.ok()) {
                    return status;
                }
            }
        }

        // ---- 节布局 ----
        const std::uint32_t text_vsize =
            static_cast<std::uint32_t>(text.size());
        if (text_vsize > kSectionAlignment) {
            return common::Status::failure(
                "loader: 独立 loader .text 超出 4KB 节（" +
                std::to_string(text_vsize) + " > 4096）");
        }
        const std::uint32_t text_raw_size =
            std::max(kTextRawSize, align_up(text_vsize, kFileAlignment));
        const std::uint32_t rdata_raw_size =
            align_up(static_cast<std::uint32_t>(imports.bytes.size()),
                     kFileAlignment);
        const std::uint32_t data_raw_size =
            align_up(static_cast<std::uint32_t>(data.bytes.size()),
                     kFileAlignment);
        const std::uint32_t text_raw_ptr = kHeadersSize;
        const std::uint32_t rdata_raw_ptr = text_raw_ptr + text_raw_size;
        const std::uint32_t data_raw_ptr = rdata_raw_ptr + rdata_raw_size;
        const std::uint32_t size_of_image = align_up(
            options.image_rva +
                static_cast<std::uint32_t>(data.bytes.size()),
            kSectionAlignment);

        LoaderExe result;
        std::vector<std::uint8_t> file(kHeadersSize, 0);
        file[0] = 'M';
        file[1] = 'Z';
        put_u32(file, 0x3C, 0x80);
        file[0x80] = 'P';
        file[0x81] = 'E';
        file[0x82] = 0;
        file[0x83] = 0;
        // COFF：3 节；特性同 ECL loader（0x010F，重定位剥离）。
        put_u16(file, 0x84, 0x014C);
        put_u16(file, 0x86, 3);
        put_u32(file, 0x88, 0);
        put_u32(file, 0x8C, 0);
        put_u32(file, 0x90, 0);
        put_u16(file, 0x94, 0x00E0);
        put_u16(file, 0x96, 0x010F);

        const std::size_t opt = 0x98;
        put_u16(file, opt, 0x010B);  // PE32
        file[opt + 2] = 5;
        file[opt + 3] = 6;
        put_u32(file, opt + 4, text_raw_size);
        put_u32(file, opt + 8, rdata_raw_size + data_raw_size);
        put_u32(file, opt + 12, 0);
        put_u32(file, opt + 16, kTextRva);   // AddressOfEntryPoint
        put_u32(file, opt + 20, kTextRva);   // BaseOfCode
        put_u32(file, opt + 24, kRdataRva);  // BaseOfData
        put_u32(file, opt + 28, options.image_base);
        put_u32(file, opt + 32, kSectionAlignment);
        put_u32(file, opt + 36, kFileAlignment);
        put_u16(file, opt + 40, 4);
        put_u16(file, opt + 42, 0);
        put_u16(file, opt + 44, 1);
        put_u16(file, opt + 46, 0);
        put_u16(file, opt + 48, 4);
        put_u16(file, opt + 50, 0);
        put_u32(file, opt + 52, 0);
        put_u32(file, opt + 56, size_of_image);
        put_u32(file, opt + 60, kHeadersSize);
        put_u32(file, opt + 64, 0);
        put_u16(file, opt + 68, options.subsystem);
        put_u16(file, opt + 70, 0);  // DllCharacteristics：无 ASLR
        put_u32(file, opt + 72, 0x100000);
        put_u32(file, opt + 76, 0x1000);
        put_u32(file, opt + 80, 0x100000);
        put_u32(file, opt + 84, 0x1000);
        put_u32(file, opt + 88, 0);
        put_u32(file, opt + 92, 16);
        const std::size_t dirs = opt + 96;
        put_u32(file, dirs + 1 * 8, imports.descriptor_rva);
        put_u32(file, dirs + 1 * 8 + 4, imports.descriptor_size);
        put_u32(file, dirs + 12 * 8, kRdataRva);
        put_u32(file, dirs + 12 * 8 + 4, imports.iat_size);

        const auto write_section =
            [&file](std::size_t at, std::string_view name,
                    std::uint32_t virtual_size, std::uint32_t rva,
                    std::uint32_t raw_size, std::uint32_t raw_pointer,
                    std::uint32_t characteristics) {
                std::memcpy(file.data() + at, name.data(),
                            std::min<std::size_t>(name.size(), 8));
                put_u32(file, at + 8, virtual_size);
                put_u32(file, at + 12, rva);
                put_u32(file, at + 16, raw_size);
                put_u32(file, at + 20, raw_pointer);
                put_u32(file, at + 24, 0);
                put_u32(file, at + 28, 0);
                put_u16(file, at + 32, 0);
                put_u16(file, at + 34, 0);
                put_u32(file, at + 36, characteristics);
            };
        const std::size_t section_table = 0x178;
        write_section(section_table, ".text", text_vsize, kTextRva,
                      text_raw_size, text_raw_ptr, 0x60000020u);
        // Windows PE loader 要求 RVA 空间连续覆盖：独立编译的 LinkImage
        // 固定在 0x9000（ECL `-d` = 0x409000），.rdata 到 .data 之间不能留
        // 未映射空洞。用 .rdata 的 VirtualSize 补零覆盖（raw 大小不变）。
        const std::uint32_t rdata_vsize =
            options.image_rva > kRdataRva
                ? std::max<std::uint32_t>(
                      static_cast<std::uint32_t>(imports.bytes.size()),
                      options.image_rva - kRdataRva)
                : static_cast<std::uint32_t>(imports.bytes.size());
        write_section(section_table + 40, ".rdata", rdata_vsize,
                      kRdataRva, rdata_raw_size, rdata_raw_ptr,
                      0x40000040u);
        write_section(section_table + 80, ".data",
                      static_cast<std::uint32_t>(data.bytes.size()),
                      options.image_rva, data_raw_size, data_raw_ptr,
                      0xC0000040u);

        file.resize(data_raw_ptr + data_raw_size, 0);
        std::memcpy(file.data() + text_raw_ptr, text.data(), text.size());
        std::memcpy(file.data() + rdata_raw_ptr, imports.bytes.data(),
                    imports.bytes.size());
        std::memcpy(file.data() + data_raw_ptr, data.bytes.data(),
                    data.bytes.size());

        result.bytes = std::move(file);
        result.info.image_base = options.image_base;
        result.info.entry_rva = kTextRva;
        result.info.image_rva = options.image_rva;
        result.info.image_size = link_image_size(link_image);
        result.info.image_offset = data_raw_ptr;
        result.info.subsystem = options.subsystem;
        result.info.machine = 0x014C;
        for (const ImportLibrary& library :
             independent_exe_loader_imports(options.debug_build)) {
            result.info.import_dlls.emplace_back(library.dll);
            for (const char* function : library.functions) {
                result.info.import_functions.emplace_back(function);
            }
        }
        return result;
    }

    // 批 86（C86-0b）：debug 变体追加 GetStdHandle/WriteFile 导入；
    // 发布版导入集合/字节不变。
    const std::vector<ImportLibrary> import_list =
        loader_imports_for(options.debug_build);
    ImportLayout imports = build_rdata(import_list);
    if (options.debug_build &&
        (import_slot_rva(imports, "GetStdHandle") == 0 ||
         import_slot_rva(imports, "WriteFile") == 0)) {
        return common::Status::failure(
            "loader: debug 失败路径缺少 GetStdHandle/WriteFile 导入");
    }
    // strings 紧跟 LinkImage；data_rva 与 image_rva 相同（ECL：image 在
    // 数据节首，字符串在其后）。
    const DataLayout data =
        build_data(link_image, options.image_rva, options.debug_build);
    std::uint32_t uef_call_operand = kNoOffset;
    std::uint32_t dbwin_call_operand = kNoOffset;
    std::uint32_t spec_call_operand = kNoOffset;
    std::vector<std::uint8_t> code = build_loader_code(
        options, data, imports, &uef_call_operand, &dbwin_call_operand,
        &spec_call_operand);
    if (options.debug_build) {
        // T4b/debug：UEF + DBWIN 桩只合并进调试版 loader（发布版字节不变）。
        DebugStubData stub;
        if (auto status = read_uef_stub(stub); !status.ok()) {
            return status;
        }
        const std::uint32_t uef_rdata_offset =
            append_stub_rdata(stub, imports.bytes);
        std::uint32_t uef_text_offset = 0;
        if (auto status = merge_debug_stub(
                stub, options.image_base, kTextRva, kRdataRva,
                uef_rdata_offset, imports, code, imports.bytes, nullptr,
                uef_call_operand, "UEF", uef_text_offset, spec_call_operand,
                stub.entry_value2);
            !status.ok()) {
            return status;
        }
        DebugStubData dbwin;
        if (auto status = read_dbwin_stub(dbwin); !status.ok()) {
            return status;
        }
        const std::uint32_t dbwin_rdata_offset =
            append_stub_rdata(dbwin, imports.bytes);
        std::uint32_t dbwin_text_offset = 0;
        if (auto status = merge_debug_stub(
                dbwin, options.image_base, kTextRva, kRdataRva,
                dbwin_rdata_offset, imports, code, imports.bytes, nullptr,
                dbwin_call_operand, "DBWIN", dbwin_text_offset);
            !status.ok()) {
            return status;
        }
    } else if (code.size() > kMaxTextSize) {
        return common::Status::failure(
            "loader: loader 机器码超出 .text 槽位（" +
            std::to_string(code.size()) + " > " +
            std::to_string(kMaxTextSize) + "）");
    }

    const std::uint32_t rdata_raw_size =
        align_up(static_cast<std::uint32_t>(imports.bytes.size()),
                 kFileAlignment);
    const std::uint32_t data_raw_size =
        align_up(static_cast<std::uint32_t>(data.bytes.size()),
                 kFileAlignment);
    // .rdata/.data 的文件偏移按 raw 大小顺延；rdata=0x200 时 .data 为
    // 0xA00，与 ECL 8 KB loader 一致。调试版合并 UEF 桩后 .text 可能
    // 超过 0x400，此时按 0x200 文件对齐顺延（发布版保持固定 0x400）。
    const std::uint32_t text_raw_size =
        options.debug_build
            ? std::max(kTextRawSize,
                       align_up(static_cast<std::uint32_t>(code.size()),
                                kFileAlignment))
            : kTextRawSize;
    const std::uint32_t text_raw_pointer = kTextRawPtr;
    const std::uint32_t rdata_raw_pointer =
        text_raw_pointer + text_raw_size;
    const std::uint32_t data_raw_pointer =
        rdata_raw_pointer + rdata_raw_size;
    const std::uint32_t size_of_image = align_up(
        options.image_rva + static_cast<std::uint32_t>(data.bytes.size()),
        kSectionAlignment);

    LoaderExe result;
    std::vector<std::uint8_t> file(kHeadersSize, 0);
    file[0] = 'M';
    file[1] = 'Z';
    put_u32(file, 0x3C, 0x80);
    file[0x80] = 'P';
    file[0x81] = 'E';
    file[0x82] = 0;
    file[0x83] = 0;
    // COFF header：3 节、无符号表、PE32 可选头 0xE0、特性同 ECL（0x010F）。
    put_u16(file, 0x84, 0x014C);  // IMAGE_FILE_MACHINE_I386
    put_u16(file, 0x86, 3);
    put_u32(file, 0x88, 0);      // TimeDateStamp：确定性输出
    put_u32(file, 0x8C, 0);
    put_u32(file, 0x90, 0);
    put_u16(file, 0x94, 0x00E0);
    put_u16(file, 0x96, 0x010F);

    const std::size_t opt = 0x98;
    put_u16(file, opt, 0x010B);  // PE32
    file[opt + 2] = 5;           // MajorLinkerVersion
    file[opt + 3] = 6;
    put_u32(file, opt + 4, text_raw_size);
    put_u32(file, opt + 8, rdata_raw_size + data_raw_size);
    put_u32(file, opt + 12, 0);
    put_u32(file, opt + 16, kTextRva);    // AddressOfEntryPoint
    put_u32(file, opt + 20, kTextRva);    // BaseOfCode
    put_u32(file, opt + 24, kRdataRva);   // BaseOfData
    put_u32(file, opt + 28, options.image_base);
    put_u32(file, opt + 32, kSectionAlignment);
    put_u32(file, opt + 36, kFileAlignment);
    put_u16(file, opt + 40, 4);  // OS
    put_u16(file, opt + 42, 0);
    put_u16(file, opt + 44, 1);  // Image
    put_u16(file, opt + 46, 0);
    put_u16(file, opt + 48, 4);  // Subsystem version
    put_u16(file, opt + 50, 0);
    put_u32(file, opt + 52, 0);
    put_u32(file, opt + 56, size_of_image);
    put_u32(file, opt + 60, kHeadersSize);
    put_u32(file, opt + 64, 0);   // CheckSum
    // 批 86（C86-1）：默认 loader 按程序类型选子系统（ECL 同构）：
    // 窗口/GUI 工程 2=WINDOWS，其余 3=CONSOLE。
    put_u16(file, opt + 68, options.subsystem);
    put_u16(file, opt + 70, 0);   // DllCharacteristics：无 ASLR
    put_u32(file, opt + 72, 0x100000);  // SizeOfStackReserve
    put_u32(file, opt + 76, 0x1000);    // SizeOfStackCommit
    put_u32(file, opt + 80, 0x100000);  // SizeOfHeapReserve
    put_u32(file, opt + 84, 0x1000);    // SizeOfHeapCommit
    put_u32(file, opt + 88, 0);         // LoaderFlags
    put_u32(file, opt + 92, 16);        // NumberOfRvaAndSizes
    const std::size_t dirs = opt + 96;
    put_u32(file, dirs + 1 * 8, imports.descriptor_rva);
    put_u32(file, dirs + 1 * 8 + 4, imports.descriptor_size);
    put_u32(file, dirs + 12 * 8, kRdataRva);
    put_u32(file, dirs + 12 * 8 + 4, imports.iat_size);

    const auto write_section = [&file](std::size_t at, std::string_view name,
                                       std::uint32_t virtual_size,
                                       std::uint32_t rva,
                                       std::uint32_t raw_size,
                                       std::uint32_t raw_pointer,
                                       std::uint32_t characteristics) {
        std::memcpy(file.data() + at, name.data(),
                    std::min<std::size_t>(name.size(), 8));
        put_u32(file, at + 8, virtual_size);
        put_u32(file, at + 12, rva);
        put_u32(file, at + 16, raw_size);
        put_u32(file, at + 20, raw_pointer);
        put_u32(file, at + 24, 0);
        put_u32(file, at + 28, 0);
        put_u16(file, at + 32, 0);
        put_u16(file, at + 34, 0);
        put_u32(file, at + 36, characteristics);
    };
    const std::size_t section_table = 0x178;
    write_section(section_table, ".text",
                  static_cast<std::uint32_t>(code.size()), kTextRva,
                  text_raw_size, text_raw_pointer, 0x60000020u);
    write_section(section_table + 40, ".rdata",
                  static_cast<std::uint32_t>(imports.bytes.size()),
                  kRdataRva, rdata_raw_size, rdata_raw_pointer, 0x40000040u);
    write_section(section_table + 80, ".data",
                  static_cast<std::uint32_t>(data.bytes.size()),
                  options.image_rva, data_raw_size, data_raw_pointer,
                  0xC0000040u);

    file.resize(kHeadersSize + text_raw_size + rdata_raw_size +
                    data_raw_size,
                0);
    std::memcpy(file.data() + text_raw_pointer, code.data(), code.size());
    std::memcpy(file.data() + rdata_raw_pointer, imports.bytes.data(),
                imports.bytes.size());
    std::memcpy(file.data() + data_raw_pointer, data.bytes.data(),
                data.bytes.size());

    result.bytes = std::move(file);
    result.info.image_base = options.image_base;
    result.info.entry_rva = kTextRva;
    result.info.image_rva = options.image_rva;
    result.info.image_size = link_image_size(link_image);
    result.info.image_offset = data_raw_pointer;
    result.info.subsystem = options.subsystem;
    result.info.machine = 0x014C;
    for (const ImportLibrary& library : import_list) {
        result.info.import_dlls.emplace_back(library.dll);
        for (const char* function : library.functions) {
            result.info.import_functions.emplace_back(function);
        }
    }
    return result;
}

common::Result<LoaderDll> emit_loader_dll(
    std::span<const std::uint8_t> link_image,
    const LoaderDllOptions& options) {
    if (link_image.size() < 0x58) {
        return common::Status::failure(
            "loader-dll: LinkImage 小于 0x58 字节，拒绝封装");
    }

    const bool independent = options.independent;
    if (independent && options.assets.empty()) {
        return common::Status::failure(
            "loader-dll: 独立编译缺少内嵌资产表");
    }

    // ---- .rdata：导入表 + 字符串 ----
    // 批 86/99-B：默认（动态）DLL loader 的 debug 变体追加
    // GetStdHandle/WriteFile；独立 DLL 的导入集合本来就含这两个 API。
    // 两种模式的 debug 失败块都写 stderr；发布版导入集合/字节不变。
    ImportLayout imports = build_rdata(
        independent ? independent_loader_imports(options.debug_build)
                    : loader_imports_for(options.debug_build));
    std::uint32_t iat_get_std_handle = 0;
    std::uint32_t iat_write_file = 0;
    if (!independent && options.debug_build) {
        const std::uint32_t slot_std =
            import_slot_rva(imports, "GetStdHandle");
        const std::uint32_t slot_write =
            import_slot_rva(imports, "WriteFile");
        if (slot_std == 0 || slot_write == 0) {
            return common::Status::failure(
                "loader-dll: debug 失败路径缺少 GetStdHandle/WriteFile 导入");
        }
        iat_get_std_handle = options.image_base + slot_std;
        iat_write_file = options.image_base + slot_write;
    }
    const std::uint32_t rdata_rva = kRdataRva;
    DllStringLayout strings;
    const auto append_rdata_string = [&](std::string_view text) {
        const std::uint32_t rva =
            rdata_rva + static_cast<std::uint32_t>(imports.bytes.size());
        imports.bytes.insert(imports.bytes.end(), text.begin(), text.end());
        imports.bytes.push_back(0);
        return rva;
    };
    if (independent) {
        strings.getnewsock_rva = append_rdata_string(kGetNewSock);
        strings.message_invalid_rva =
            append_rdata_string(kKernelInvalidMessage);
        strings.message_iface_rva =
            append_rdata_string(kKernelIfaceMessage);
    } else {
        strings.fnr_rva = append_rdata_string(kKernelCompressed);
        strings.fne_rva = append_rdata_string(kKernelImage);
        strings.getnewsock_rva = append_rdata_string(kGetNewSock);
        strings.error_rva = append_rdata_string(kErrorTitle);
        strings.message_rva = append_rdata_string(kErrorMessage);
        strings.path_rva = append_rdata_string(kRegPathValue);
        strings.regkey_rva = append_rdata_string(kRegInstallKey);
    }

    // ---- 批 81（C81-2）：读取预编译解包桩并追加其 .rdata ----
    StubObjectData stub;
    std::size_t stub_text_index = static_cast<std::size_t>(-1);
    std::size_t stub_rdata_index = static_cast<std::size_t>(-1);
    std::uint32_t stub_text_value_extract = 0;
    std::uint32_t stub_text_value_message = 0;
    std::uint32_t stub_rdata_offset = 0;
    if (independent) {
        std::string error;
        const std::span<const std::uint8_t> stub_bytes(
            detail::kLoaderDllExtractStub, detail::kLoaderDllExtractStubSize);
        if (!read_stub_object(stub_bytes, stub, error)) {
            return common::Status::failure(error);
        }
        bool found_extract = false;
        bool found_message = false;
        for (std::size_t i = 0; i < stub.sections.size(); ++i) {
            const StubSectionData& section = stub.sections[i];
            if (section.name == ".text") {
                stub_text_index = i;
            } else if (section.name == ".rdata") {
                stub_rdata_index = i;
            } else if ((section.name == ".data" || section.name == ".bss") &&
                       (section.virtual_size != 0 ||
                        !section.data.empty())) {
                return common::Status::failure(
                    "loader-dll: 解包桩不支持非空 " + section.name +
                    " 节");
            }
        }
        if (stub_text_index == static_cast<std::size_t>(-1)) {
            return common::Status::failure(
                "loader-dll: 解包桩缺少 .text 节");
        }
        const std::int32_t text_section =
            static_cast<std::int32_t>(stub_text_index) + 1;
        for (const StubSymbolData& symbol : stub.symbols) {
            if (symbol.section != text_section) continue;
            if (symbol.name == "_ecxx_loader_extract") {
                stub_text_value_extract = symbol.value;
                found_extract = true;
            } else if (symbol.name == "_ecxx_loader_message") {
                stub_text_value_message = symbol.value;
                found_message = true;
            }
        }
        if (!found_extract || !found_message) {
            return common::Status::failure(
                "loader-dll: 解包桩缺少 ecxx_loader_extract/"
                "ecxx_loader_message 符号");
        }
        // 追加 .rdata（4 字节对齐；C 桩的字符串常量）。
        stub_rdata_offset =
            align_up(static_cast<std::uint32_t>(imports.bytes.size()), 4u);
        imports.bytes.resize(stub_rdata_offset, 0);
        if (stub_rdata_index != static_cast<std::size_t>(-1)) {
            imports.bytes.insert(
                imports.bytes.end(),
                stub.sections[stub_rdata_index].data.begin(),
                stub.sections[stub_rdata_index].data.end());
        }
    }

    // ---- 独立编译描述表（相对偏移，无指针）----
    //   u32 asset_count / flags / outlib_offset / kernel_index /
    //   kernel_offset；随后 { resource_offset, file_offset }×count；
    //   然后 4 字节对齐的 UTF-16 字符串。
    std::vector<std::uint8_t> descriptor_bytes;
    constexpr std::uint32_t kIndepStateSize = 0x18;  // 6 × u32
    if (independent) {
        const std::uint32_t asset_count =
            static_cast<std::uint32_t>(options.assets.size());
        descriptor_bytes.resize(5 * 4 + asset_count * 8, 0);
        std::string error;
        const auto append_wide = [&](std::string_view utf8,
                                     std::uint32_t& offset) -> bool {
            auto wide = common::utf8_to_wide(utf8);
            if (!wide.ok()) {
                error = "loader-dll: 资产字符串转换失败";
                return false;
            }
            offset = align_up(
                static_cast<std::uint32_t>(descriptor_bytes.size()), 4u);
            descriptor_bytes.resize(offset, 0);
            for (const wchar_t ch : wide.value()) {
                const std::uint16_t unit = static_cast<std::uint16_t>(ch);
                descriptor_bytes.push_back(
                    static_cast<std::uint8_t>(unit & 0xFF));
                descriptor_bytes.push_back(
                    static_cast<std::uint8_t>((unit >> 8) & 0xFF));
            }
            descriptor_bytes.push_back(0);
            descriptor_bytes.push_back(0);
            return true;
        };
        std::uint32_t outlib_offset = 0;
        std::uint32_t kernel_offset = 0;
        if (!append_wide(options.outlib_dir, outlib_offset)) {
            return common::Status::failure(error);
        }
        const std::string& kernel_name =
            options.kernel_file_name.empty()
                ? options.assets.front().file_name
                : options.kernel_file_name;
        if (!append_wide(kernel_name, kernel_offset)) {
            return common::Status::failure(error);
        }
        put_u32_at(descriptor_bytes, 0, asset_count);
        put_u32_at(descriptor_bytes, 4, options.debug_build ? 1u : 0u);
        put_u32_at(descriptor_bytes, 8, outlib_offset);
        put_u32_at(descriptor_bytes, 12, 0);  // 内核资产恒为第 0 项
        put_u32_at(descriptor_bytes, 16, kernel_offset);
        for (std::uint32_t i = 0; i < asset_count; ++i) {
            std::uint32_t resource_offset = 0;
            std::uint32_t file_offset = 0;
            if (!append_wide(options.assets[i].resource_name,
                             resource_offset) ||
                !append_wide(options.assets[i].file_name, file_offset)) {
                return common::Status::failure(error);
            }
            put_u32_at(descriptor_bytes, 20 + i * 8u, resource_offset);
            put_u32_at(descriptor_bytes, 24 + i * 8u, file_offset);
        }
    }
    const std::uint32_t state_vsize =
        independent
            ? kIndepStateSize +
                  static_cast<std::uint32_t>(descriptor_bytes.size())
            : 0x14;  // 5 × u32（批 80 默认 loader 不变）

    // ---- RVA 布局 + loader 机器码 ----
    const std::uint32_t text_rva = kTextRva;
    // T4b：UEF 桩 .rdata 必须先于 state/image RVA 计算追加，避免 RVA
    // 空间重叠。发布版不读取/不追加。
    DebugStubData uef_stub;
    std::uint32_t uef_rdata_offset = 0;
    if (options.debug_build) {
        if (auto status = read_uef_stub(uef_stub); !status.ok()) {
            return status;
        }
        uef_rdata_offset = append_stub_rdata(uef_stub, imports.bytes);
    }
    const std::uint32_t rdata_vsize =
        static_cast<std::uint32_t>(imports.bytes.size());
    const std::uint32_t state_rva =
        align_rva(rdata_rva + rdata_vsize, kSectionAlignment);
    const std::uint32_t state_span = align_rva(state_vsize, kSectionAlignment);
    const std::uint32_t image_rva = align_rva(
        std::max(options.image_rva, state_rva + state_span),
        kSectionAlignment);

    LoaderDllIndepParams indep_params;
    if (independent) {
        const std::uint32_t get_proc = import_slot_rva(imports, "GetProcAddress");
        const std::uint32_t exit_process = import_slot_rva(imports, "ExitProcess");
        const std::uint32_t free_library = import_slot_rva(imports, "FreeLibrary");
        if (get_proc == 0 || exit_process == 0 || free_library == 0) {
            return common::Status::failure(
                "loader-dll: 独立 loader 缺少必要导入槽");
        }
        indep_params.descriptor_va =
            options.image_base + state_rva + kIndepStateSize;
        indep_params.iat_get_proc_address = options.image_base + get_proc;
        indep_params.iat_exit_process = options.image_base + exit_process;
        indep_params.iat_free_library = options.image_base + free_library;
        if (options.debug_build) {
            // 批 99-B：独立 loader 的 debug 失败块写 stderr。导入槽必须
            // 按 independent_loader_imports 的实际布局解析。
            const std::uint32_t std_handle =
                import_slot_rva(imports, "GetStdHandle");
            const std::uint32_t write_file =
                import_slot_rva(imports, "WriteFile");
            if (std_handle == 0 || write_file == 0) {
                return common::Status::failure(
                    "loader-dll: 独立 debug 失败路径缺少 "
                    "GetStdHandle/WriteFile 导入");
            }
            indep_params.iat_get_std_handle =
                options.image_base + std_handle;
            indep_params.iat_write_file = options.image_base + write_file;
        }
    }
    LoaderDllCode code = build_loader_dll_code(
        options.image_base, image_rva, state_rva, strings,
        independent ? false : options.registry_fallback, options.debug_build,
        iat_get_std_handle, iat_write_file,
        independent ? &indep_params : nullptr);

    // ---- 合并解包桩（独立模式）并解析其重定位 ----
    std::vector<std::uint8_t> text = std::move(code.code);
    const std::uint32_t loader_code_size =
        static_cast<std::uint32_t>(text.size());
    std::vector<std::uint32_t> absolute_rvas;
    absolute_rvas.reserve(code.relocations.size() + 96);
    for (const std::uint32_t operand : code.relocations) {
        absolute_rvas.push_back(text_rva + operand);
    }
    if (independent) {
        const std::uint32_t stub_text_offset = align_up(
            static_cast<std::uint32_t>(text.size()), 16u);
        text.resize(stub_text_offset, 0);
        const StubSectionData& stub_text = stub.sections[stub_text_index];
        text.insert(text.end(), stub_text.data.begin(), stub_text.data.end());
        const auto patch_stub_call = [&](std::uint32_t operand,
                                         std::uint32_t target_offset) {
            const std::int32_t displacement = static_cast<std::int32_t>(
                static_cast<std::int64_t>(target_offset) -
                static_cast<std::int64_t>(operand + 4));
            put_u32_at(text, operand,
                       static_cast<std::uint32_t>(displacement));
        };
        if (code.stub_extract_call != kNoOffset) {
            patch_stub_call(code.stub_extract_call,
                            stub_text_offset + stub_text_value_extract);
        }
        if (code.stub_message_call != kNoOffset) {
            patch_stub_call(code.stub_message_call,
                            stub_text_offset + stub_text_value_message);
        }
        const auto resolve_stub_symbol =
            [&](const StubSymbolData& symbol, std::uint32_t& value,
                std::string& error) -> bool {
            if (symbol.section ==
                static_cast<std::int32_t>(stub_text_index) + 1) {
                value = options.image_base + text_rva + stub_text_offset +
                        symbol.value;
                return true;
            }
            if (stub_rdata_index != static_cast<std::size_t>(-1) &&
                symbol.section ==
                    static_cast<std::int32_t>(stub_rdata_index) + 1) {
                value = options.image_base + rdata_rva + stub_rdata_offset +
                        symbol.value;
                return true;
            }
            if (symbol.section == 0) {
                const std::string name =
                    undecorate_import_symbol(symbol.name);
                const std::uint32_t slot =
                    name.empty() ? 0 : import_slot_rva(imports, name);
                if (slot == 0) {
                    error = "loader-dll: 解包桩引用未知导入 " + symbol.name;
                    return false;
                }
                value = options.image_base + slot;
                return true;
            }
            error = "loader-dll: 解包桩引用不支持的符号 " + symbol.name;
            return false;
        };
        const auto apply_stub_relocations =
            [&](const StubSectionData& section,
                std::vector<std::uint8_t>& buffer, std::uint32_t base_offset,
                std::uint32_t section_rva) -> common::Status {
            for (const StubReloc& reloc : section.relocs) {
                if (reloc.symbol_index >= stub.symbols.size()) {
                    return common::Status::failure(
                        "loader-dll: 解包桩重定位符号下标越界");
                }
                const std::uint32_t source = base_offset + reloc.offset;
                if (static_cast<std::uint64_t>(source) + 4u >
                    buffer.size()) {
                    return common::Status::failure(
                        "loader-dll: 解包桩重定位目标越界");
                }
                std::uint32_t target = 0;
                std::string error;
                if (!resolve_stub_symbol(
                        stub.symbols[reloc.symbol_index], target, error)) {
                    return common::Status::failure(error);
                }
                const std::uint32_t addend = get_u32_at(buffer, source);
                const std::uint32_t place_va =
                    options.image_base + section_rva + source;
                if (reloc.type == kCoffRelDir32) {
                    put_u32_at(buffer, source, target + addend);
                    absolute_rvas.push_back(section_rva + source);
                } else if (reloc.type == kCoffRelRel32) {
                    const std::int32_t displacement =
                        static_cast<std::int32_t>(
                            static_cast<std::int64_t>(target) + addend -
                            static_cast<std::int64_t>(place_va + 4));
                    put_u32_at(buffer, source,
                               static_cast<std::uint32_t>(displacement));
                } else {
                    return common::Status::failure(
                        "loader-dll: 解包桩重定位类型不支持");
                }
            }
            return {};
        };
        if (auto status = apply_stub_relocations(
                stub.sections[stub_text_index], text, stub_text_offset,
                text_rva);
            !status.ok()) {
            return status;
        }
        if (stub_rdata_index != static_cast<std::size_t>(-1)) {
            if (auto status = apply_stub_relocations(
                    stub.sections[stub_rdata_index], imports.bytes,
                    stub_rdata_offset, rdata_rva);
                !status.ok()) {
                return status;
            }
        }
    }
    if (options.debug_build) {
        // T4b：调试版合并 UEF 桩 .text（发布版字节不变）。
        std::uint32_t uef_text_offset = 0;
        if (auto status = merge_debug_stub(
                uef_stub, options.image_base, text_rva, rdata_rva,
                uef_rdata_offset, imports, text, imports.bytes,
                &absolute_rvas, code.stub_uef_call, "UEF",
                uef_text_offset);
            !status.ok()) {
            return status;
        }
    }
    const std::uint32_t text_vsize =
        static_cast<std::uint32_t>(text.size());
    const std::uint32_t text_raw_size =
        std::max(kTextRawSize, align_up(text_vsize, kFileAlignment));

    // ---- 导出 shim（追加在 LinkImage 节尾部）----
    const std::uint32_t image_vsize =
        static_cast<std::uint32_t>(link_image.size()) +
        static_cast<std::uint32_t>(options.exports.size()) * 10u;
    std::vector<std::uint8_t> image_section(link_image.begin(),
                                            link_image.end());
    const std::uint32_t trampoline_va =
        options.image_base + text_rva + code.trampoline_offset;
    std::vector<std::uint32_t> shim_rvas;
    shim_rvas.reserve(options.exports.size());
    for (std::size_t i = 0; i < options.exports.size(); ++i) {
        const LoaderDllExport& item = options.exports[i];
        const std::uint32_t shim_rva =
            image_rva + static_cast<std::uint32_t>(link_image.size()) +
            static_cast<std::uint32_t>(i) * 10u;
        shim_rvas.push_back(shim_rva);
        const std::uint32_t next =
            options.image_base + shim_rva + 10u;
        const std::int32_t delta = static_cast<std::int32_t>(
            static_cast<std::int64_t>(trampoline_va) -
            static_cast<std::int64_t>(next));
        image_section.push_back(0xB8);  // mov eax,<code_offset>
        const std::uint32_t offset = item.code_offset;
        image_section.push_back(static_cast<std::uint8_t>(offset & 0xFF));
        image_section.push_back(
            static_cast<std::uint8_t>((offset >> 8) & 0xFF));
        image_section.push_back(
            static_cast<std::uint8_t>((offset >> 16) & 0xFF));
        image_section.push_back(
            static_cast<std::uint8_t>((offset >> 24) & 0xFF));
        image_section.push_back(0xE9);  // jmp trampoline
        const std::uint32_t rel = static_cast<std::uint32_t>(delta);
        image_section.push_back(static_cast<std::uint8_t>(rel & 0xFF));
        image_section.push_back(
            static_cast<std::uint8_t>((rel >> 8) & 0xFF));
        image_section.push_back(
            static_cast<std::uint8_t>((rel >> 16) & 0xFF));
        image_section.push_back(
            static_cast<std::uint8_t>((rel >> 24) & 0xFF));
    }

    // ---- .edata：导出目录（GBK 名、序号升序、Name 为空）----
    const std::uint32_t edata_rva =
        image_rva + align_rva(image_vsize, kSectionAlignment);
    const std::uint32_t count =
        static_cast<std::uint32_t>(options.exports.size());
    const std::uint32_t functions_off = 40u;
    const std::uint32_t names_off = functions_off + count * 4u;
    const std::uint32_t ordinals_off = names_off + count * 4u;
    const std::uint32_t names_text_off = ordinals_off + count * 2u;
    std::vector<std::uint8_t> edata(names_text_off, 0);
    put_u32(edata, 0, 0);                            // Characteristics
    put_u32(edata, 4, 0);                            // TimeDateStamp
    put_u32(edata, 8, 0);                            // Major/Minor
    put_u32(edata, 12, 0);                           // Name（稍后回填）
    put_u32(edata, 16, 1);                           // Base
    put_u32(edata, 20, count);                       // NumberOfFunctions
    put_u32(edata, 24, count);                       // NumberOfNames
    put_u32(edata, 28, edata_rva + functions_off);   // EAT
    put_u32(edata, 32, edata_rva + names_off);       // ENPT
    put_u32(edata, 36, edata_rva + ordinals_off);    // ordinals
    for (std::uint32_t i = 0; i < count; ++i) {
        put_u32(edata, functions_off + i * 4u, shim_rvas[i]);
        put_u16(edata,
                static_cast<std::size_t>(ordinals_off) + i * 2u,
                static_cast<std::uint16_t>(i));
    }
    std::uint32_t name_cursor = names_text_off;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t name_rva = edata_rva + name_cursor;
        put_u32(edata, names_off + i * 4u, name_rva);
        const std::string& name = options.exports[i].name_gbk;
        edata.insert(edata.end(), name.begin(), name.end());
        edata.push_back(0);
        name_cursor += static_cast<std::uint32_t>(name.size()) + 1u;
    }
    // ECL 默认 DLL 导出目录 Name 为空字符串。
    const std::uint32_t empty_name_rva = edata_rva + name_cursor;
    edata.push_back(0);
    put_u32(edata, 12, empty_name_rva);
    const std::uint32_t edata_vsize =
        static_cast<std::uint32_t>(edata.size());

    // ---- .reloc（HIGHLOW）----
    const std::uint32_t reloc_rva =
        edata_rva + align_rva(edata_vsize, kSectionAlignment);
    std::vector<std::uint8_t> reloc;
    {
        std::vector<std::uint32_t> rvas = std::move(absolute_rvas);
        std::sort(rvas.begin(), rvas.end());
        std::size_t begin = 0;
        while (begin < rvas.size()) {
            const std::uint32_t page = rvas[begin] & ~0xFFFu;
            std::size_t end = begin;
            while (end < rvas.size() &&
                   (rvas[end] & ~0xFFFu) == page) {
                ++end;
            }
            const std::uint32_t entries =
                static_cast<std::uint32_t>(end - begin);
            const std::uint32_t block_size = 8u + entries * 2u;
            const std::uint32_t block_at =
                static_cast<std::uint32_t>(reloc.size());
            reloc.resize(reloc.size() + block_size, 0);
            put_u32(reloc, block_at, page);
            put_u32(reloc, block_at + 4, block_size);
            for (std::uint32_t i = 0; i < entries; ++i) {
                const std::uint32_t rva = rvas[begin + i];
                put_u16(reloc,
                        static_cast<std::size_t>(block_at + 8u + i * 2u),
                        static_cast<std::uint16_t>(
                            0x3000u | (rva & 0xFFFu)));  // HIGHLOW
            }
            begin = end;
        }
        // B104/T5：不写目录 size 内的 0 长度尾块。Windows 加载器把
        // `.reloc` 目录 size 内的 {page=0,BlockSize=0} 当作块处理并失败
        // （DONT_RESOLVE 于非首选基址 ERROR_NOACCESS 998，实测）；ECL 的
        // 目录 size 只含真实块。节内 raw 对齐由 align_up 补 0，不计入 size。
    }
    const std::uint32_t reloc_vsize =
        static_cast<std::uint32_t>(reloc.size());

    // ---- 节原始布局 ----
    const std::uint32_t rdata_raw_size =
        align_up(rdata_vsize, kFileAlignment);
    const std::uint32_t state_raw_size =
        align_up(state_vsize, kFileAlignment);
    const std::uint32_t image_raw_size =
        align_up(image_vsize, kFileAlignment);
    const std::uint32_t edata_raw_size =
        align_up(edata_vsize, kFileAlignment);
    const std::uint32_t reloc_raw_size =
        align_up(reloc_vsize, kFileAlignment);
    const std::uint32_t text_raw_ptr = kHeadersSize;
    const std::uint32_t rdata_raw_ptr = text_raw_ptr + text_raw_size;
    const std::uint32_t state_raw_ptr = rdata_raw_ptr + rdata_raw_size;
    const std::uint32_t image_raw_ptr = state_raw_ptr + state_raw_size;
    const std::uint32_t edata_raw_ptr = image_raw_ptr + image_raw_size;
    const std::uint32_t reloc_raw_ptr = edata_raw_ptr + edata_raw_size;

    const std::uint32_t size_of_image =
        align_up(std::max(reloc_rva + reloc_vsize,
                          edata_rva + edata_vsize),
                 kSectionAlignment);

    LoaderDll result;
    std::vector<std::uint8_t> file(kHeadersSize, 0);
    file[0] = 'M';
    file[1] = 'Z';
    put_u32(file, 0x3C, 0x80);
    file[0x80] = 'P';
    file[0x81] = 'E';
    file[0x82] = 0;
    file[0x83] = 0;
    put_u16(file, 0x84, 0x014C);           // IMAGE_FILE_MACHINE_I386
    put_u16(file, 0x86, 6);                // NumberOfSections
    put_u32(file, 0x88, 0);                // TimeDateStamp：确定性输出
    put_u32(file, 0x8C, 0);
    put_u32(file, 0x90, 0);
    put_u16(file, 0x94, 0x00E0);           // SizeOfOptionalHeader
    put_u16(file, 0x96, 0x210E);           // EXEC/32BIT/DLL，无 RELOCS_STRIPPED

    const std::size_t opt = 0x98;
    put_u16(file, opt, 0x010B);            // PE32
    file[opt + 2] = 5;                     // MajorLinkerVersion
    file[opt + 3] = 6;
    put_u32(file, opt + 4, text_raw_size);  // SizeOfCode
    put_u32(file, opt + 8,
            rdata_raw_size + state_raw_size + image_raw_size +
                edata_raw_size);
    put_u32(file, opt + 12, 0);
    put_u32(file, opt + 16, text_rva + code.dllmain_offset);
    put_u32(file, opt + 20, text_rva);      // BaseOfCode
    put_u32(file, opt + 24, rdata_rva);     // BaseOfData
    put_u32(file, opt + 28, options.image_base);
    put_u32(file, opt + 32, kSectionAlignment);
    put_u32(file, opt + 36, kFileAlignment);
    put_u16(file, opt + 40, 4);             // OS
    put_u16(file, opt + 42, 0);
    put_u16(file, opt + 44, 1);             // Image
    put_u16(file, opt + 46, 0);
    put_u16(file, opt + 48, 4);             // Subsystem version
    put_u16(file, opt + 50, 0);
    put_u32(file, opt + 52, 0);
    put_u32(file, opt + 56, size_of_image);
    put_u32(file, opt + 60, kHeadersSize);
    put_u32(file, opt + 64, 0);             // CheckSum
    put_u16(file, opt + 68, 2);             // IMAGE_SUBSYSTEM_WINDOWS_GUI
    put_u16(file, opt + 70, 0);             // DllCharacteristics
    put_u32(file, opt + 72, 0x100000);
    put_u32(file, opt + 76, 0x1000);
    put_u32(file, opt + 80, 0x100000);
    put_u32(file, opt + 84, 0x1000);
    put_u32(file, opt + 88, 0);
    put_u32(file, opt + 92, 16);
    const std::size_t dirs = opt + 96;
    put_u32(file, dirs + 0 * 8, edata_rva);
    put_u32(file, dirs + 0 * 8 + 4, edata_vsize);
    put_u32(file, dirs + 1 * 8, imports.descriptor_rva);
    put_u32(file, dirs + 1 * 8 + 4, imports.descriptor_size);
    put_u32(file, dirs + 5 * 8, reloc_rva);
    put_u32(file, dirs + 5 * 8 + 4, reloc_vsize);
    put_u32(file, dirs + 12 * 8, rdata_rva);
    put_u32(file, dirs + 12 * 8 + 4, imports.iat_size);

    const auto write_section = [&file](std::size_t at, std::string_view name,
                                       std::uint32_t virtual_size,
                                       std::uint32_t rva,
                                       std::uint32_t raw_size,
                                       std::uint32_t raw_pointer,
                                       std::uint32_t characteristics) {
        std::memcpy(file.data() + at, name.data(),
                    std::min<std::size_t>(name.size(), 8));
        put_u32(file, at + 8, virtual_size);
        put_u32(file, at + 12, rva);
        put_u32(file, at + 16, raw_size);
        put_u32(file, at + 20, raw_pointer);
        put_u32(file, at + 24, 0);
        put_u32(file, at + 28, 0);
        put_u16(file, at + 32, 0);
        put_u16(file, at + 34, 0);
        put_u32(file, at + 36, characteristics);
    };
    const std::size_t section_table = 0x178;
    write_section(section_table, ".text",
                  text_vsize, text_rva,
                  text_raw_size, text_raw_ptr, 0x60000020u);
    write_section(section_table + 40, ".rdata",
                  rdata_vsize, rdata_rva, rdata_raw_size, rdata_raw_ptr,
                  0x40000040u);
    write_section(section_table + 80, ".data",
                  state_vsize, state_rva, state_raw_size, state_raw_ptr,
                  0xC0000040u);
    write_section(section_table + 120, ".data",
                  image_vsize, image_rva, image_raw_size, image_raw_ptr,
                  0xE0000040u);
    write_section(section_table + 160, ".edata",
                  edata_vsize, edata_rva, edata_raw_size, edata_raw_ptr,
                  0x40000040u);
    write_section(section_table + 200, ".reloc",
                  reloc_vsize, reloc_rva, reloc_raw_size, reloc_raw_ptr,
                  0x42000040u);

    file.resize(reloc_raw_ptr + reloc_raw_size, 0);
    std::memcpy(file.data() + text_raw_ptr, text.data(), text.size());
    std::memcpy(file.data() + rdata_raw_ptr, imports.bytes.data(),
                imports.bytes.size());
    if (!descriptor_bytes.empty()) {
        std::memcpy(file.data() + state_raw_ptr + kIndepStateSize,
                    descriptor_bytes.data(), descriptor_bytes.size());
    }
    std::memcpy(file.data() + image_raw_ptr, image_section.data(),
                image_section.size());
    std::memcpy(file.data() + edata_raw_ptr, edata.data(), edata.size());
    std::memcpy(file.data() + reloc_raw_ptr, reloc.data(), reloc.size());

    result.bytes = std::move(file);
    result.info.image_base = options.image_base;
    result.info.entry_rva = text_rva + code.dllmain_offset;
    result.info.image_rva = image_rva;
    result.info.image_size = link_image_size(link_image);
    result.info.text_rva = text_rva;
    result.info.reloc_rva = reloc_rva;
    result.info.reloc_size = reloc_vsize;
    result.info.export_rva = edata_rva;
    result.info.machine = 0x014C;
    result.info.subsystem = 2;
    result.info.loader_code_size = loader_code_size;
    for (const auto& [slot_name, slot_rva] : imports.slots) {
        result.info.import_slots.push_back(
            {slot_name, options.image_base + slot_rva});
    }
    for (const ImportLibrary& library :
         independent ? independent_loader_imports(options.debug_build)
                     : loader_imports_for(options.debug_build)) {
        result.info.import_dlls.emplace_back(library.dll);
        for (const char* function : library.functions) {
            result.info.import_functions.emplace_back(function);
        }
    }
    return result;
}

common::Result<LoaderExeInfo> inspect_loader_exe(
    std::span<const std::uint8_t> bytes) {
    if (bytes.size() < 0x40 || bytes[0] != 'M' || bytes[1] != 'Z') {
        return common::Status::failure("loader: 不是 MZ 文件");
    }
    const std::uint32_t pe = read_u32(bytes, 0x3C);
    if (static_cast<std::uint64_t>(pe) + 24 > bytes.size() ||
        bytes[pe] != 'P' || bytes[pe + 1] != 'E' || bytes[pe + 2] != 0 ||
        bytes[pe + 3] != 0) {
        return common::Status::failure("loader: 缺少 PE 签名");
    }
    LoaderExeInfo info;
    info.machine = read_u16(bytes, pe + 4);
    const std::uint16_t section_count = read_u16(bytes, pe + 6);
    const std::uint16_t optional_size = read_u16(bytes, pe + 20);
    const std::size_t opt = pe + 24;
    if (opt + optional_size > bytes.size() || optional_size < 104 ||
        opt + 108 > bytes.size()) {
        return common::Status::failure("loader: 可选头越界");
    }
    if (read_u16(bytes, opt) != 0x010B) {
        return common::Status::failure("loader: 非 PE32 映像");
    }
    info.entry_rva = read_u32(bytes, opt + 16);
    info.image_base = read_u32(bytes, opt + 28);
    info.subsystem = read_u16(bytes, opt + 68);
    const std::uint32_t directory_count = read_u32(bytes, opt + 92);
    const std::size_t section_table = opt + optional_size;
    if (section_table + static_cast<std::size_t>(section_count) * 40 >
        bytes.size()) {
        return common::Status::failure("loader: 节表越界");
    }
    std::vector<SectionInfo> sections;
    sections.reserve(section_count);
    for (std::size_t i = 0; i < section_count; ++i) {
        const std::size_t at = section_table + i * 40;
        SectionInfo section;
        for (std::size_t c = 0; c < 8; ++c) {
            if (bytes[at + c] == 0) break;
            section.name.push_back(static_cast<char>(bytes[at + c]));
        }
        section.virtual_size = read_u32(bytes, at + 8);
        section.rva = read_u32(bytes, at + 12);
        section.raw_size = read_u32(bytes, at + 16);
        section.raw_pointer = read_u32(bytes, at + 20);
        sections.push_back(std::move(section));
    }
    // 生成器把 LinkImage 放在最后（.data）节首。
    if (!sections.empty()) {
        const SectionInfo& last = sections.back();
        info.image_rva = last.rva;
        info.image_offset = last.raw_pointer;
    }

    if (directory_count < 13) {
        return common::Status::failure("loader: 数据目录不足 13 项");
    }
    const std::uint32_t import_rva = read_u32(bytes, opt + 96 + 8);
    if (import_rva == 0) {
        return common::Status::failure("loader: 缺少导入目录");
    }
    std::size_t descriptor = 0;
    if (!rva_to_offset(sections, import_rva, descriptor)) {
        return common::Status::failure("loader: 导入目录 RVA 无法映射");
    }
    while (descriptor + 20 <= bytes.size()) {
        const std::uint32_t original_thunk =
            read_u32(bytes, descriptor);
        const std::uint32_t name_rva = read_u32(bytes, descriptor + 12);
        const std::uint32_t first_thunk =
            read_u32(bytes, descriptor + 16);
        if (name_rva == 0 && original_thunk == 0 && first_thunk == 0) break;
        std::size_t name_offset = 0;
        if (!rva_to_offset(sections, name_rva, name_offset)) {
            return common::Status::failure("loader: 导入 DLL 名越界");
        }
        info.import_dlls.push_back(
            read_c_string(bytes, name_offset, bytes.size()));
        const std::uint32_t thunk_rva =
            original_thunk != 0 ? original_thunk : first_thunk;
        std::size_t thunk = 0;
        if (thunk_rva != 0 && rva_to_offset(sections, thunk_rva, thunk)) {
            while (thunk + 4 <= bytes.size()) {
                const std::uint32_t entry = read_u32(bytes, thunk);
                if (entry == 0) break;
                if ((entry & 0x80000000u) != 0) {
                    info.import_functions.push_back(
                        "ordinal:" + std::to_string(entry & 0xFFFFu));
                } else {
                    std::size_t hint_offset = 0;
                    if (!rva_to_offset(sections, entry, hint_offset)) break;
                    info.import_functions.push_back(
                        read_c_string(bytes, hint_offset + 2, bytes.size()));
                }
                thunk += 4;
            }
        }
        descriptor += 20;
    }

    if (info.image_offset < bytes.size()) {
        const std::span<const std::uint8_t> tail =
            bytes.subspan(info.image_offset);
        info.image_size = link_image_size(tail);
    }
    return info;
}

std::string format_loader_exe_dump(const LoaderExeInfo& info) {
    std::string text;
    text.reserve(512);
    text += "loader: machine=0x14C image_base=0x";
    static constexpr char kHex[] = "0123456789ABCDEF";
    const auto hex = [](std::uint32_t value) {
        std::string out = "0x";
        bool started = false;
        for (int shift = 28; shift >= 0; shift -= 4) {
            const unsigned nibble =
                (value >> static_cast<unsigned>(shift)) & 0xFu;
            if (nibble != 0 || started || shift == 0) {
                out.push_back(kHex[nibble]);
                started = true;
            }
        }
        return out;
    };
    text += hex(info.image_base).substr(2);
    text += " entry=" + hex(info.entry_rva);
    text += " image_rva=" + hex(info.image_rva);
    text += " image_off=" + hex(static_cast<std::uint32_t>(info.image_offset));
    text += " image_size=" + std::to_string(info.image_size);
    text += " subsystem=" + std::to_string(info.subsystem) + "\n";
    for (const std::string& dll : info.import_dlls) {
        text += "  import: " + dll + "\n";
    }
    for (const std::string& function : info.import_functions) {
        text += "  function: " + function + "\n";
    }
    return text;
}

}  // namespace ecxx::codegen
