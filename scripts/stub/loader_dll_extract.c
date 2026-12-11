/* ecxx — 独立编译 DLL loader 的内嵌资产解包桩（批 81 C81-2）。
 *
 * 与 dynamic_runtime_stub.c 的独立 exe 桩同源语义（ECL `-d` 解包）：
 *   %TEMP%\<outlibdir>\<资产文件名>，每次 CREATE_ALWAYS 重写；
 *   然后 LoadLibraryW(<temp>\<krnln.fnr|fne>)。
 *
 * 差别：本桩被 scripts/gen_dynamic_stub.ps1 -LoaderDllExtract 编译成
 * COFF，由 src/codegen/loader.cpp 合并进 loader DLL 的 .text/.rdata，
 * 资源查找必须使用 **DLL 自身 HMODULE**（DllMain attach 保存的 hInstance），
 * 禁止 GetModuleHandleW(NULL)。
 *
 * 描述表（全部为相对描述表基址的字节偏移，无指针 → 无需描述表重定位）：
 *   u32 asset_count
 *   u32 flags            bit0 = debug（stderr + 非 0；发布版 MessageBoxA）
 *   u32 outlib_offset    wchar_t[] 解包目录名（E_N60005 / --outlibdir）
 *   u32 kernel_index     内核资产在资产表中的下标
 *   u32 kernel_offset    wchar_t[] 内核资产文件名（krnln.fnr / krnln.fne）
 *   u32 table[asset_count * 2]  { resource_offset, file_offset }
 *   ... 4 字节对齐的 UTF-16 字符串
 *
 * 失败文案取 docs/reference/b81-independent-modes.md §2.8 的 ECL 英文。
 * 只导入 kernel32/user32，不依赖 CRT。
 */

#if !defined(_WIN32)
#error "loader_dll_extract.c is Windows-only"
#endif

#include <stddef.h>

/* 批 98（T18-B）：长路径。`--outlibdir` 最长 259 字符，与 %TEMP% 前缀
 * 相加可超过 Win32 MAX_PATH(260)。解包目录统一加 `\\?\`（UNC 用
 * `\\?\UNC\`）前缀，CreateDirectoryW / CreateFileW / LoadLibraryW 共用
 * 同一个前缀路径。缓冲区 1024，GetTempPathW 预留 300 个 wchar 给
 * 前缀 + outlibdir + 文件名；留不够时按“临时目录取不到”硬失败，
 * 不静默越界。 */
#define ECXX_MAX_PATH 1024
#define ECXX_MAX_TEMP_PATH (ECXX_MAX_PATH - 300)
#define ECXX_MAX_PATH_LIMIT 260

typedef unsigned int ecxx_u32;

__declspec(dllimport) ecxx_u32 __stdcall GetTempPathW(
    ecxx_u32 nBufferLength, wchar_t* lpBuffer);
__declspec(dllimport) int __stdcall CreateDirectoryW(
    const wchar_t* lpPathName, void* lpSecurityAttributes);
__declspec(dllimport) void* __stdcall FindResourceW(
    void* hModule, const wchar_t* lpName, const wchar_t* lpType);
__declspec(dllimport) ecxx_u32 __stdcall SizeofResource(
    void* hModule, void* hResInfo);
__declspec(dllimport) void* __stdcall LoadResource(
    void* hModule, void* hResInfo);
__declspec(dllimport) void* __stdcall LockResource(void* hResData);
__declspec(dllimport) void* __stdcall CreateFileW(
    const wchar_t* lpFileName, ecxx_u32 dwDesiredAccess,
    ecxx_u32 dwShareMode, void* lpSecurityAttributes,
    ecxx_u32 dwCreationDisposition, ecxx_u32 dwFlagsAndAttributes,
    void* hTemplateFile);
__declspec(dllimport) int __stdcall WriteFile(
    void* hFile, const void* lpBuffer, ecxx_u32 nNumberOfBytesToWrite,
    ecxx_u32* lpNumberOfBytesWritten, void* lpOverlapped);
#if defined(ECXX_LOADER_VERIFY_WRITES)
__declspec(dllimport) int __stdcall ReadFile(
    void* hFile, void* lpBuffer, ecxx_u32 nNumberOfBytesToRead,
    ecxx_u32* lpNumberOfBytesRead, void* lpOverlapped);
#endif
__declspec(dllimport) int __stdcall CloseHandle(void* hObject);
__declspec(dllimport) void* __stdcall LoadLibraryW(
    const wchar_t* lpLibFileName);
__declspec(dllimport) ecxx_u32 __stdcall GetShortPathNameW(
    const wchar_t* lpszLongPath, wchar_t* lpszShortPath,
    ecxx_u32 cchBuffer);
__declspec(dllimport) void* __stdcall GetStdHandle(ecxx_u32 nStdHandle);
__declspec(dllimport) int __stdcall MessageBoxA(
    void* hWnd, const char* lpText, const char* lpCaption, ecxx_u32 uType);

#define ECXX_INVALID_HANDLE ((void*)0xFFFFFFFFu)
#define ECXX_STD_ERROR_HANDLE 0xFFFFFFF4u
#define ECXX_RT_RCDATA 10

static void ecxx_copy_w(wchar_t* dst, const wchar_t* src) {
    while (*src != 0) {
        *dst++ = *src++;
    }
    *dst = 0;
}

static void ecxx_append_w(wchar_t* dst, const wchar_t* src) {
    while (*dst != 0) {
        ++dst;
    }
    ecxx_copy_w(dst, src);
}

/* 把绝对路径 src 写成带 `\\?\` 前缀的长路径（`\\server\share` 用
 * `\\?\UNC\server\share`）。已带前缀的原样复制。 */
static void ecxx_copy_long_prefix(wchar_t* dst, const wchar_t* src) {
    if (src[0] == L'\\' && src[1] == L'\\' && src[2] == L'?' &&
        src[3] == L'\\') {
        ecxx_copy_w(dst, src);
        return;
    }
    if (src[0] == L'\\' && src[1] == L'\\') {
        dst[0] = L'\\';
        dst[1] = L'\\';
        dst[2] = L'?';
        dst[3] = L'\\';
        dst[4] = L'U';
        dst[5] = L'N';
        dst[6] = L'C';
        dst[7] = L'\\';
        dst[8] = 0;
        ecxx_append_w(dst, src + 2);
        return;
    }
    dst[0] = L'\\';
    dst[1] = L'\\';
    dst[2] = L'?';
    dst[3] = L'\\';
    dst[4] = 0;
    ecxx_append_w(dst, src);
}

static ecxx_u32 ecxx_wlen(const wchar_t* text) {
    ecxx_u32 length = 0;
    while (text[length] != 0) {
        ++length;
    }
    return length;
}

static void ecxx_write_stderr(const char* text) {
    void* handle = GetStdHandle(ECXX_STD_ERROR_HANDLE);
    ecxx_u32 written = 0;
    ecxx_u32 length = 0;
    if (handle == 0 || handle == ECXX_INVALID_HANDLE) return;
    while (text[length] != 0) {
        ++length;
    }
    WriteFile(handle, text, length, &written, 0);
    WriteFile(handle, "\n", 1, &written, 0);
}

/* 失败文案：发布版 MessageBoxA("Error")，--debug-build stderr（不弹模态）。 */
void __cdecl ecxx_loader_message(const void* descriptor, const char* text) {
    const ecxx_u32* header = (const ecxx_u32*)descriptor;
    if ((header[1] & 1u) != 0) {
        ecxx_write_stderr("ecxx: ");
        ecxx_write_stderr(text);
        return;
    }
    MessageBoxA(0, text, "Error", 0x10u);
}

#if defined(ECXX_LOADER_VERIFY_WRITES)
/* 写失败时回退：目标文件内容与资产逐字节相同则视为有效（C81-1a 语义：
 * 替换失败但现有文件正确则直接使用）。读取失败/内容不符返回 0。 */
static int ecxx_file_matches(const wchar_t* path, const void* data,
                             ecxx_u32 size) {
    unsigned char buffer[256];
    void* handle = CreateFileW(path, 0x80000000u /* GENERIC_READ */, 1, 0,
                               3 /* OPEN_EXISTING */, 0x80u, 0);
    ecxx_u32 offset = 0;
    int ok = 1;
    if (handle == ECXX_INVALID_HANDLE || handle == 0) return 0;
    for (;;) {
        ecxx_u32 got = 0;
        ecxx_u32 i;
        if (ReadFile(handle, buffer, sizeof(buffer), &got, 0) == 0) {
            ok = 0;
            break;
        }
        if (got == 0) break;
        if (offset + got > size) {
            ok = 0;
            break;
        }
        for (i = 0; i < got; ++i) {
            if (buffer[i] != ((const unsigned char*)data)[offset + i]) {
                ok = 0;
                break;
            }
        }
        if (!ok) break;
        offset += got;
    }
    CloseHandle(handle);
    return ok && offset == size;
}
#endif

/* 用 DLL 自身 HMODULE 解包全部资产并加载内核库；成功返回其 HMODULE。 */
void* __cdecl ecxx_loader_extract(void* self, const void* descriptor) {
    const ecxx_u32* header = (const ecxx_u32*)descriptor;
    const char* base = (const char*)descriptor;
    const ecxx_u32 count = header[0];
    const wchar_t* outlib = (const wchar_t*)(base + header[2]);
    const ecxx_u32 kernel_index = header[3];
    const wchar_t* kernel = (const wchar_t*)(base + header[4]);
    const ecxx_u32* table = header + 5;
    wchar_t temp[ECXX_MAX_PATH];
    wchar_t dir[ECXX_MAX_PATH];
    wchar_t path[ECXX_MAX_PATH];
    ecxx_u32 i;
#if defined(ECXX_LOADER_VERIFY_WRITES)
    int write_failed = 0;
#endif

    {
        const ecxx_u32 length =
            GetTempPathW(ECXX_MAX_TEMP_PATH, temp);
        if (length == 0 || length >= ECXX_MAX_TEMP_PATH) {
            ecxx_loader_message(descriptor,
                                "Can't retrieve the temporary directory!");
            return 0;
        }
    }
    /* 长路径前缀 + %TEMP% + <outlibdir>，后续 CreateDirectoryW /
     * CreateFileW / LoadLibraryW 全部复用 dir 的同一前缀。 */
    ecxx_copy_long_prefix(dir, temp);
    ecxx_append_w(dir, outlib);
    CreateDirectoryW(dir, 0); /* ECL 忽略返回值 */
    ecxx_append_w(dir, L"\\");

    for (i = 0; i < count; ++i) {
        const wchar_t* resource = (const wchar_t*)(base + table[i * 2]);
        const wchar_t* file = (const wchar_t*)(base + table[i * 2 + 1]);
        void* info = FindResourceW(self, resource, (const wchar_t*)ECXX_RT_RCDATA);
        ecxx_u32 size;
        const void* data;
        void* handle;
        int wrote = 0;
        if (info == 0) {
            ecxx_loader_message(
                descriptor, i == kernel_index
                                ? "Not found the kernel library!"
                                : "Failed to decompress data!");
            return 0;
        }
        size = SizeofResource(self, info);
        data = LockResource(LoadResource(self, info));
        if (size == 0 || data == 0) {
            ecxx_loader_message(descriptor, "Failed to decompress data!");
            return 0;
        }
        ecxx_copy_w(path, dir);
        ecxx_append_w(path, file);
        /* CREATE_ALWAYS：每次覆盖（ECL 同语义）。写失败静默，错误推迟到
         * LoadLibraryW（与 ECL 一致）。 */
        handle = CreateFileW(path, 0x40000000u, 0, 0, 2, 0x80u, 0);
        if (handle != ECXX_INVALID_HANDLE && handle != 0) {
            ecxx_u32 written = 0;
            WriteFile(handle, data, size, &written, 0);
            CloseHandle(handle);
            wrote = written == size;
        }
#if defined(ECXX_LOADER_VERIFY_WRITES)
        if (!wrote && !ecxx_file_matches(path, data, size)) {
            write_failed = 1;
        }
#else
        (void)wrote;
#endif
    }

#if defined(ECXX_LOADER_VERIFY_WRITES)
    /* 独立 exe（--debug-build）：写失败且现有文件不是正确内容时，krnln
     * 运行期后续加载该库会弹模态错误。自动化要求非模态，提前给出 ECL
     * 文案并退出。发布版保持 ECL 语义（静默写失败、错误推迟）。 */
    if (write_failed && (header[1] & 1u) != 0) {
        ecxx_loader_message(descriptor, "Failed to load kernel library!");
        return 0;
    }
#endif

    ecxx_copy_w(path, dir);
    ecxx_append_w(path, kernel);
    /* krnln 自身 DllMain 使用 MAX_PATH 内部缓冲，从超长 `\\?\` 路径
     * LoadLibrary 会 ERROR_DLL_INIT_FAILED(1114)。路径达到 MAX_PATH 时
     * 取 8.3 短路径（文件此时已解包）再加载；短路径同样覆盖
     * CreateFileW/CreateDirectoryW 的目标文件语义。取不到短路径
     * （卷禁用 8.3）时回退长路径，保持明确失败而不是越界。 */
    if (ecxx_wlen(path) >= ECXX_MAX_PATH_LIMIT) {
        wchar_t short_path[ECXX_MAX_PATH];
        const ecxx_u32 short_length =
            GetShortPathNameW(path, short_path, ECXX_MAX_PATH);
        if (short_length > 0 && short_length < ECXX_MAX_PATH) {
            ecxx_copy_w(path, short_path);
        }
    }
    {
        void* module = LoadLibraryW(path);
        if (module == 0) {
            ecxx_loader_message(descriptor, "Failed to load kernel library!");
            return 0;
        }
        return module;
    }
}
