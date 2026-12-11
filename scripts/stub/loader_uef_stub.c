/* 由 ecxx 生成：LinkImage `--debug-build` 启动期的 UEF 接管桩。
 *
 * 构建期以 i686 gcc 编译为 32 位 COFF，字节内嵌在 ecxx.exe 中；编译
 * `--debug-build` 的 LinkImage 产物（默认/独立 exe、默认/独立 DLL）时，
 * 由 loader 机器码在进入 krnln / LinkImage 之前合并其 .text/.rdata 并
 * `call ecxx_loader_install_uef`。
 *
 * 行为对齐 COFF `_ecxx_debug_startup`（scripts/stub/debug_runtime_stub.c）：
 *   - SetUnhandledExceptionFilter 接管未处理硬件异常；
 *   - stderr/OutputDebugString/ECXX_DEBUG_LOG 输出
 *     `ecxx-debug: unhandled exception 0x<code> at 0x<addr>`；
 *   - ExitProcess(ECXX_DEBUG_ERROR_EXIT)，缺省 4。
 * 发布版不合并本桩、也不安装 UEF（loader 字节不变）。
 *
 * 约定：不使用 CRT（-ffreestanding/-fno-builtin），只使用 kernel32；
 * 字符串/整数格式化自行实现，不调用 printf/wsprintf。
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define ECXX_UEF_LINE_CAP 128

static unsigned ecxx_uef_exit_code(void) {
    char text[32];
    DWORD length = GetEnvironmentVariableA("ECXX_DEBUG_ERROR_EXIT", text,
                                           sizeof(text));
    unsigned parsed = 0;
    unsigned i = 0;
    int any = 0;
    if (length == 0 || length >= sizeof(text)) return 4;
    while (text[i] >= '0' && text[i] <= '9') {
        parsed = parsed * 10u + (unsigned)(text[i] - '0');
        any = 1;
        ++i;
    }
    return (any && text[i] == 0) ? parsed : 4;
}

/* 与 COFF debug 桩相同的输出通道：ODS + stderr + 可选日志文件。
   过滤器只会走到 ExitProcess，因此不需要静态缓存（保持 .data/.bss 为空，
   便于 loader 的 COFF 合并器直接接受本桩）。 */
static void ecxx_uef_emit(const char* text, unsigned length) {
    HANDLE log_handle = INVALID_HANDLE_VALUE;
    HANDLE stderr_handle;
    DWORD written = 0;
    if (length == 0) return;
    OutputDebugStringA(text);
    stderr_handle = GetStdHandle(STD_ERROR_HANDLE);
    if (stderr_handle != 0 && stderr_handle != INVALID_HANDLE_VALUE) {
        (void)WriteFile(stderr_handle, text, length, &written, 0);
    }
    {
        char path[1024];
        DWORD path_length;
        path[0] = 0;
        path_length = GetEnvironmentVariableA("ECXX_DEBUG_LOG", path,
                                              sizeof(path));
        if (path_length != 0 && path_length < sizeof(path) && path[0] != 0) {
            log_handle = CreateFileA(path, FILE_APPEND_DATA,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE, 0,
                                     OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
        }
    }
    if (log_handle != 0 && log_handle != INVALID_HANDLE_VALUE) {
        written = 0;
        (void)WriteFile(log_handle, text, length, &written, 0);
    }
}

static unsigned ecxx_uef_hex32(char* out, unsigned value) {
    static const char kDigits[] = "0123456789ABCDEF";
    unsigned i;
    out[0] = '0';
    out[1] = 'x';
    for (i = 0; i < 8; ++i) {
        out[2 + i] = kDigits[(value >> (28 - i * 4)) & 0xFu];
    }
    return 10;
}

static LONG __stdcall ecxx_uef_filter(EXCEPTION_POINTERS* info) {
    char line[ECXX_UEF_LINE_CAP];
    unsigned at = 0;
    unsigned i = 0;
    static const char kPrefix[] = "ecxx-debug: unhandled exception ";
    static const char kAt[] = " at ";
    static const char kCrlf[] = "\r\n";
    unsigned code = 0;
    unsigned address = 0;
    if (info != 0 && info->ExceptionRecord != 0) {
        code = (unsigned)info->ExceptionRecord->ExceptionCode;
        address = (unsigned)(UINT_PTR)info->ExceptionRecord->ExceptionAddress;
    }
    while (kPrefix[i] != 0 && at + 1 < sizeof(line)) line[at++] = kPrefix[i++];
    at += ecxx_uef_hex32(line + at, code);
    i = 0;
    while (kAt[i] != 0 && at + 1 < sizeof(line)) line[at++] = kAt[i++];
    at += ecxx_uef_hex32(line + at, address);
    i = 0;
    while (kCrlf[i] != 0 && at + 1 < sizeof(line)) line[at++] = kCrlf[i++];
    line[at] = 0;
    ecxx_uef_emit(line, at);
    ExitProcess(ecxx_uef_exit_code());
    return EXCEPTION_EXECUTE_HANDLER;
}

void __cdecl ecxx_loader_install_uef(void) {
    SetUnhandledExceptionFilter(ecxx_uef_filter);
}

/* 默认/独立 LinkImage `--debug-build`：初始化 spec 的 `g_GlobalDatas`。
 *
 * spec 的 `调试输出`（Trace）先按 spec 规则格式化参数，再经内部
 * `_CallKrnlnFunc(0)` → `g_GlobalDatas[0]` → krnln `输出调试文本`(197)。
 * 该表只由 spec.fne 的 `GetNewInf` 填充；LinkImage loader 默认只调
 * krnln 的 `GetNewSock`，不调 spec 的 `GetNewInf`，所以表中为 0，
 * 调试输出没有可见结果。
 *
 * 这里在 krnln 已加载、执行 `GetNewSock(1000)` 之前，按 krnln 模块目录
 * 加载同一份 spec.fne（或 spec.fnr），调一次 `GetNewInf`。实测无副作用：
 * 只清零并重新登记 spec 的函数表，随后 `调试输出` 走 krnln 197 原生格式。
 * 发布版不合并本桩、不调用。
 *
 * 约定：不使用 CRT/静态变量；`krnln_module` 由 loader 机器码传入。 */
/* krnln 197 `输出调试文本` 内部调用 `OutputDebugStringA`。LinkImage 只
   有 ODS 通道时，控制台需要 DBWIN 监听线程异步转发；连续两条调试输出
   会在监听者读取前覆盖共享缓冲（实测 `* A` 被踩成 `* \xA1`）。这里把
   已加载 krnln 的 ODS import 槽改成同步写 stdout 的 sink，保证 197 /
   spec `调试输出` 的输出完整、有序、进程退出前已写完。 */
static void __stdcall ecxx_loader_debug_sink(const char* text) {
    HANDLE output;
    DWORD written = 0;
    unsigned length = 0;
    if (text == 0) return;
    while (text[length] != 0) ++length;
    if (length == 0) return;
    output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (output == 0 || output == INVALID_HANDLE_VALUE) return;
    (void)WriteFile(output, text, length, &written, 0);
    if (text[length - 1] != '\n') {
        static const char kCrlf[] = "\r\n";
        (void)WriteFile(output, kCrlf, 2, &written, 0);
    }
}

static unsigned ecxx_ldr_u32(const unsigned char* p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) |
           ((unsigned)p[3] << 24);
}

static void ecxx_ldr_u32_put(unsigned char* p, unsigned value) {
    p[0] = (unsigned char)(value & 0xFF);
    p[1] = (unsigned char)((value >> 8) & 0xFF);
    p[2] = (unsigned char)((value >> 16) & 0xFF);
    p[3] = (unsigned char)((value >> 24) & 0xFF);
}

/* 把模块内所有等于 `&OutputDebugStringA` 的 IAT 槽替换为
   ecxx_loader_debug_sink。加载后 IAT 已是解析后的 kernel32/kernelbase
   地址；按值扫描比解析导入表小得多（独立 loader 的 .text 只有 4KB）。 */
static unsigned ecxx_loader_ods_address(const char* dll) {
    HMODULE module = GetModuleHandleA(dll);
    if (module == 0) return 0;
    return (unsigned)(UINT_PTR)GetProcAddress(module, "OutputDebugStringA");
}

static void ecxx_loader_patch_ods_value(unsigned char* base,
                                        unsigned image_size,
                                        unsigned target) {
    unsigned char* cursor;
    if (target == 0) return;
    for (cursor = base; cursor + 4 <= base + image_size; cursor += 4) {
        DWORD old = 0;
        if (ecxx_ldr_u32(cursor) != target) continue;
        if (!VirtualProtect(cursor, 4, PAGE_READWRITE, &old)) continue;
        ecxx_ldr_u32_put(cursor, (unsigned)(UINT_PTR)&ecxx_loader_debug_sink);
        (void)VirtualProtect(cursor, 4, old, &old);
    }
}

static void ecxx_loader_patch_ods(HMODULE module) {
    unsigned char* base = (unsigned char*)module;
    unsigned lfanew;
    unsigned image_size;
    unsigned targets[3];
    unsigned i;
    if (base == 0 || base[0] != 'M' || base[1] != 'Z') return;
    lfanew = ecxx_ldr_u32(base + 0x3C);
    if (lfanew < 0x40 || lfanew > 0x1000) return;
    if (ecxx_ldr_u32(base + lfanew) != 0x00004550u) return; /* "PE\0\0" */
    image_size = ecxx_ldr_u32(base + lfanew + 24 + 56);     /* SizeOfImage */
    if (image_size < 0x1000 || image_size > 0x10000000u) return;
    /* kernel32/kernelbase 转发地址可能不同；fne 的 IAT 也未必等于
       loader 自己的导入地址。三种候选都扫一遍。 */
    targets[0] = (unsigned)(UINT_PTR)&OutputDebugStringA;
    targets[1] = ecxx_loader_ods_address("kernel32.dll");
    targets[2] = ecxx_loader_ods_address("kernelbase.dll");
    for (i = 0; i < 3; ++i) {
        ecxx_loader_patch_ods_value(base, image_size, targets[i]);
    }
}

/* Debug LinkImage 启动初始化：
 *   1. 无条件 patch krnln 的 ODS import → 同步 stdout（197 可见且无竞态）；
 *   2. want_spec != 0 时加载同目录 spec 并调 GetNewInf，初始化
 *      `调试输出` 的 `g_GlobalDatas[0]`（spec 会先用 krnln.fne；故预加载
 *      同目录 krnln.fne 并保持引用，因为 fnr 的 GetNewInf 命令表为空）。
 * 发布版不合并本桩、不调用。 */
void __cdecl ecxx_loader_init_spec(void* krnln_module, int want_spec) {
    char path[1024];
    DWORD length;
    DWORD cut;
    HMODULE spec;
    FARPROC proc;
    typedef const void* (__stdcall * ECXX_GETNEWINF)(void);
    union {
        FARPROC raw;
        ECXX_GETNEWINF fn;
    } converted;
    if (krnln_module == 0) return;
    ecxx_loader_patch_ods((HMODULE)krnln_module);
    if (want_spec == 0) return;
    length = GetModuleFileNameA((HMODULE)krnln_module, path,
                                (DWORD)sizeof(path));
    if (length == 0 || length >= (DWORD)sizeof(path)) return;
    cut = length;
    while (cut > 0 && path[cut - 1] != '\\' && path[cut - 1] != '/') --cut;
    if (cut == 0) return;
    /* "spec.fne"：8 字符 + NUL。 */
    if (cut + 9 > sizeof(path)) return;
    {
        static const char kFne[] = "spec.fne";
        DWORD i = 0;
        while (kFne[i] != 0) {
            path[cut + i] = kFne[i];
            ++i;
        }
        path[cut + i] = 0;
    }
    spec = LoadLibraryA(path);
    if (spec == 0) {
        /* 独立编译解包目录可能只有压缩库；试 spec.fnr。 */
        path[cut + 5] = 'r';
        spec = LoadLibraryA(path);
        if (spec == 0) return;
    }
    {
        static const char kKernelFne[] = "krnln.fne";
        HMODULE kernel_full;
        DWORD i = 0;
        while (kKernelFne[i] != 0 && cut + i + 1 < sizeof(path)) {
            path[cut + i] = kKernelFne[i];
            ++i;
        }
        path[cut + i] = 0;
        kernel_full = LoadLibraryA(path); /* 保持加载（spec 的函数表指向它）。 */
        if (kernel_full != 0) ecxx_loader_patch_ods(kernel_full);
    }
    proc = GetProcAddress(spec, "GetNewInf");
    if (proc == 0) return;
    converted.raw = proc;
    (void)converted.fn(); /* 仅初始化函数表；返回值是静态 LIB_INFO。 */
}
