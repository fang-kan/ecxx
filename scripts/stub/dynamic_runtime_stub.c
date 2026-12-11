// 由 ecxx 生成：fne-only 动态支持库运行期桩（W22a1）。
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#ifndef RT_RCDATA
#define RT_RCDATA MAKEINTRESOURCEW(10)
#endif

#define ECXX_MAX_PATH 1024
#define ECXX_MAX_LIBS 128

typedef struct { unsigned int lo, hi, dt; } ECXX_MDATA;

/* LIB_INFO 的 32 位紧凑布局（与 krnln-abi.md / R9 host.c 一致）。
   前 5 个字段用于校验；cmdCount/cmdfuncs 用于命令 thunk；pfnNotify
   用于安装宿主 notify。 */
typedef struct {
    unsigned int format;
    const char* guid;
    int major;
    int minor;
    int build;
    int req_sys_major;
    int req_sys_minor;
    int req_krnl_major;
    int req_krnl_minor;
    const char* name;
    int language;
    const char* explain;
    unsigned int state;
    const char* author;
    const char* zip;
    const char* address;
    const char* photo;
    const char* fax;
    const char* email;
    const char* homepage;
    const char* other;
    int type_count;
    void* types;
    int category_count;
    const char* categories;
    int cmd_count;
    void* cmds;
    void** cmdfuncs;
    void* run_addin_fn;
    void* addin;
    int (__stdcall *pfn_notify)(int, DWORD, DWORD);
} ECXX_LIB_INFO;

/* 定长描述记录：由 ecxx 构建期写入 .edesc 节，运行期直接按记录读取，
   避免每次编译用户工程都现场调用 C 编译器。字段布局必须与
   src/codegen/dynamic_libs.cpp 的 kDynamicDescRecordSize / 写入器一致。 */
#if defined(ECXX_INDEPENDENT_STUB)
/* 批 81（C81-1a）：独立编译桩。记录只多一个 extract_only 标志（krnln
   资产只解包、不由本桩加载：C81-1a 仍静态链接 krnln）。描述表头部新增
   解包目录名与 flags（bit0 = --debug-build，失败走 stderr 而非模态框）。 */
typedef struct {
    char short_name[32];
    char guid[40];
    wchar_t file_name[64];
    char file_name_utf8[64];
    wchar_t resource_name[96];
    int major;
    int minor;
    int build;
    unsigned char sha[32];
    unsigned int command_count;
    int allow_embedded;
    int extract_only;
} ECXX_DYN_DESC;

_Static_assert(sizeof(ECXX_DYN_DESC) == 512, "ECXX_DYN_DESC layout changed");

typedef struct {
    unsigned int count;
    unsigned int flags;          /* bit0 = debug build */
    wchar_t outlib_dir[260];
} ECXX_DESC_HEADER;

_Static_assert(sizeof(ECXX_DESC_HEADER) == 528,
               "ECXX_DESC_HEADER layout changed");
#else
typedef struct {
    char short_name[32];
    char guid[40];
    wchar_t file_name[64];
    char file_name_utf8[64];
    wchar_t resource_name[96];
    int major;
    int minor;
    int build;
    unsigned char sha[32];
    unsigned int command_count;
    int allow_embedded;
} ECXX_DYN_DESC;

/* 与 dynamic_libs.cpp 的 kDynamicDescRecordBytes 同步；生成脚本会检查。 */
_Static_assert(sizeof(ECXX_DYN_DESC) == 508, "ECXX_DYN_DESC layout changed");
#endif

/* .edesc 节：+0 u32 记录数（独立桩后随 8B flags/头与 260 字符目录名），
   随后 count 个 ECXX_DYN_DESC。
   预编译桩里该节只有 4B 占位（0 条记录）；ecxx 链接前把该节原始数据
   替换为本工程的实际描述表（见 dynamic_libs.cpp）。
   这里用汇编定义符号，让编译器的数组边界检查无法假定 4B 大小。 */
extern volatile unsigned char ecxx_desc_blob[];
__asm__(
    ".section .edesc,\"aw\"\n"
    ".globl _ecxx_desc_blob\n"
    ".align 4\n"
    "_ecxx_desc_blob:\n"
    ".byte 0,0,0,0\n"
    ".text\n");
static unsigned int ecxx_lib_count;
static int ecxx_desc_loaded;

static unsigned int ecxx_desc_count(void) {
    return (unsigned int)ecxx_desc_blob[0] |
           ((unsigned int)ecxx_desc_blob[1] << 8) |
           ((unsigned int)ecxx_desc_blob[2] << 16) |
           ((unsigned int)ecxx_desc_blob[3] << 24);
}

#if defined(ECXX_INDEPENDENT_STUB)
static const ECXX_DESC_HEADER* ecxx_desc_header(void) {
    return (const ECXX_DESC_HEADER*)(const void*)ecxx_desc_blob;
}

static int ecxx_debug_build(void) {
    return (ecxx_desc_header()->flags & 1u) != 0;
}

static const ECXX_DYN_DESC* ecxx_desc(unsigned int index) {
    return (const ECXX_DYN_DESC*)((const unsigned char*)ecxx_desc_blob +
                                  sizeof(ECXX_DESC_HEADER)) +
           index;
}
#else
static const ECXX_DYN_DESC* ecxx_desc(unsigned int index) {
    return (const ECXX_DYN_DESC*)((const unsigned char*)ecxx_desc_blob + 4) +
           index;
}
#endif

static int ecxx_desc_load(void) {
    unsigned int count;
    if (ecxx_desc_loaded) return 1;
    count = ecxx_desc_count();
    if (count > ECXX_MAX_LIBS) return 0;
    ecxx_lib_count = count;
    ecxx_desc_loaded = 1;
    return 1;
}

typedef struct {
    HMODULE module;
    ECXX_LIB_INFO* info;
    int mode;  /* 0=未加载 1=external 2=embedded */
    void** funcs;          /* m_pCmdsFunc 缓存（HeapAlloc） */
    unsigned int func_count;
    int first_call;        /* 首次 thunk 解析已完成（性能诊断） */
} ECXX_DYN_STATE;

static ECXX_DYN_STATE ecxx_states[ECXX_MAX_LIBS];
static char ecxx_error[512];

static unsigned int ecxx_strlen(const char* text) {
    unsigned int n = 0;
    if (text) while (text[n]) ++n;
    return n;
}

static void ecxx_strcpy(char* dst, const char* src) {
    while (*src) *dst++ = *src++;
    *dst = 0;
}

static void ecxx_strcat(char* dst, const char* src) {
    while (*dst) ++dst;
    while (*src) *dst++ = *src++;
    *dst = 0;
}

#if !defined(ECXX_INDEPENDENT_STUB)
static void ecxx_memzero(void* data, unsigned int size) {
    unsigned char* p = (unsigned char*)data;
    unsigned int i;
    for (i = 0; i < size; ++i) p[i] = 0;
}
#endif

static int ecxx_memeq(const unsigned char* a, const unsigned char* b,
                      unsigned int size) {
    unsigned int i;
    for (i = 0; i < size; ++i) if (a[i] != b[i]) return 0;
    return 1;
}

static int ecxx_ascii_equal_i(const char* a, const char* b) {
    if (!a || !b) return a == b;
    while (*a && *b) {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return 0;
    }
    return *a == 0 && *b == 0;
}

static unsigned int ecxx_wstrlen(const wchar_t* text) {
    unsigned int n = 0;
    if (text) while (text[n]) ++n;
    return n;
}

static void ecxx_wstrcpy(wchar_t* dst, const wchar_t* src) {
    while (*src) *dst++ = *src++;
    *dst = 0;
}

static void ecxx_wstrcat(wchar_t* dst, const wchar_t* src) {
    while (*dst) ++dst;
    while (*src) *dst++ = *src++;
    *dst = 0;
}

/* ---------------- SHA-256 ---------------- */

typedef struct {
    unsigned int state[8];
    unsigned int length;
    unsigned char buffer[64];
} ECXX_SHA256;

static const unsigned int ecxx_sha_k[64] = {
    0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,
    0x923f82a4u,0xab1c5ed5u,0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,
    0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,0xe49b69c1u,0xefbe4786u,
    0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
    0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,
    0x06ca6351u,0x14292967u,0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,
    0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,0xa2bfe8a1u,0xa81a664bu,
    0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
    0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,
    0x5b9cca4fu,0x682e6ff3u,0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,
    0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
};

static unsigned int ecxx_rotr(unsigned int v, unsigned int n) {
    return (v >> n) | (v << (32 - n));
}

static void ecxx_sha_block(unsigned int state[8], const unsigned char* p) {
    unsigned int w[64];
    unsigned int i, a, b, c, d, e, f, g, h;
    for (i = 0; i < 16; ++i) {
        w[i] = ((unsigned int)p[i * 4] << 24) |
               ((unsigned int)p[i * 4 + 1] << 16) |
               ((unsigned int)p[i * 4 + 2] << 8) |
               (unsigned int)p[i * 4 + 3];
    }
    for (i = 16; i < 64; ++i) {
        unsigned int s0 = ecxx_rotr(w[i-15],7) ^ ecxx_rotr(w[i-15],18) ^
                          (w[i-15] >> 3);
        unsigned int s1 = ecxx_rotr(w[i-2],17) ^ ecxx_rotr(w[i-2],19) ^
                          (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    a = state[0]; b = state[1]; c = state[2]; d = state[3];
    e = state[4]; f = state[5]; g = state[6]; h = state[7];
    for (i = 0; i < 64; ++i) {
        unsigned int s1 = ecxx_rotr(e,6) ^ ecxx_rotr(e,11) ^ ecxx_rotr(e,25);
        unsigned int ch = (e & f) ^ (~e & g);
        unsigned int t1 = h + s1 + ch + ecxx_sha_k[i] + w[i];
        unsigned int s0 = ecxx_rotr(a,2) ^ ecxx_rotr(a,13) ^ ecxx_rotr(a,22);
        unsigned int maj = (a & b) ^ (a & c) ^ (b & c);
        unsigned int t2 = s0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
    state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

static void ecxx_sha_init(ECXX_SHA256* ctx) {
    ctx->state[0]=0x6a09e667u; ctx->state[1]=0xbb67ae85u;
    ctx->state[2]=0x3c6ef372u; ctx->state[3]=0xa54ff53au;
    ctx->state[4]=0x510e527fu; ctx->state[5]=0x9b05688cu;
    ctx->state[6]=0x1f83d9abu; ctx->state[7]=0x5be0cd19u;
    ctx->length = 0;
}

static void ecxx_sha_update(ECXX_SHA256* ctx, const unsigned char* data,
                            unsigned int size) {
    unsigned int i = 0;
    while (i < size) {
        unsigned int used = ctx->length & 63u;
        unsigned int room = 64u - used;
        unsigned int take = size - i < room ? size - i : room;
        unsigned int k;
        for (k = 0; k < take; ++k) ctx->buffer[used + k] = data[i + k];
        ctx->length += take;
        i += take;
        if ((ctx->length & 63u) == 0) {
            ecxx_sha_block(ctx->state, ctx->buffer);
        }
    }
}

static void ecxx_sha_final(ECXX_SHA256* ctx, unsigned char out[32]) {
    unsigned int used = ctx->length & 63u;
    unsigned int bits = ctx->length << 3;
    unsigned int i;
    ctx->buffer[used++] = 0x80;
    if (used > 56) {
        while (used < 64) ctx->buffer[used++] = 0;
        ecxx_sha_block(ctx->state, ctx->buffer);
        used = 0;
    }
    while (used < 56) ctx->buffer[used++] = 0;
    for (i = 0; i < 4; ++i) {
        ctx->buffer[56 + i] = 0;
        ctx->buffer[60 + i] = (unsigned char)(bits >> (24 - i * 8));
    }
    ecxx_sha_block(ctx->state, ctx->buffer);
    for (i = 0; i < 8; ++i) {
        out[i*4] = (unsigned char)(ctx->state[i] >> 24);
        out[i*4+1] = (unsigned char)(ctx->state[i] >> 16);
        out[i*4+2] = (unsigned char)(ctx->state[i] >> 8);
        out[i*4+3] = (unsigned char)(ctx->state[i]);
    }
}

static int ecxx_sha_file(const wchar_t* path, unsigned char out[32]) {
    HANDLE file;
    ECXX_SHA256 ctx;
    static unsigned char buffer[65536];
    DWORD read = 0;
    file = CreateFileW(path, GENERIC_READ,
                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                       NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    ecxx_sha_init(&ctx);
    for (;;) {
        if (!ReadFile(file, buffer, sizeof(buffer), &read, NULL)) {
            CloseHandle(file);
            return 0;
        }
        if (read == 0) break;
        ecxx_sha_update(&ctx, buffer, read);
    }
    CloseHandle(file);
    ecxx_sha_final(&ctx, out);
    return 1;
}

static int ecxx_sha_match(const unsigned char* a, const unsigned char* b) {
    return ecxx_memeq(a, b, 32);
}

/* ---------------- 输出 ---------------- */

static void ecxx_write_stderr(const char* text) {
    HANDLE handle = GetStdHandle(STD_ERROR_HANDLE);
    DWORD written = 0;
    if (handle && handle != INVALID_HANDLE_VALUE) {
        WriteFile(handle, text, (DWORD)ecxx_strlen(text), &written, NULL);
    }
}

static void ecxx_append_uint(char* out, unsigned int value) {
    char digits[16];
    unsigned int n = 0;
    if (value == 0) {
        ecxx_strcat(out, "0");
        return;
    }
    while (value != 0 && n < sizeof(digits)) {
        digits[n++] = (char)('0' + value % 10u);
        value /= 10u;
    }
    while (n != 0) {
        char one[2];
        one[0] = digits[--n];
        one[1] = 0;
        ecxx_strcat(out, one);
    }
}

#if !defined(ECXX_INDEPENDENT_STUB)
static void ecxx_append_hex2(char* out, unsigned int value) {
    static const char* digits = "0123456789abcdef";
    char one[3];
    one[0] = digits[(value >> 4) & 0xFu];
    one[1] = digits[value & 0xFu];
    one[2] = 0;
    ecxx_strcat(out, one);
}
#endif

/* ---------------- 宿主 notify ---------------- */

static char ecxx_notify_exe[ECXX_MAX_PATH];
static char ecxx_notify_dir[ECXX_MAX_PATH];
static char ecxx_notify_cmdline[8192];
static int ecxx_notify_ready = 0;
static int ecxx_trace_state = -1;

static int ecxx_trace_enabled(void) {
    if (ecxx_trace_state < 0) {
        char value[8];
        DWORD n = GetEnvironmentVariableA("ECXX_DYN_TRACE", value,
                                          sizeof(value));
        ecxx_trace_state = n != 0 && value[0] != '0' ? 1 : 0;
    }
    return ecxx_trace_state;
}

static void ecxx_notify_init(void) {
    DWORD n;
    unsigned int i;
    if (ecxx_notify_ready) return;
    ecxx_notify_exe[0] = 0;
    ecxx_notify_dir[0] = 0;
    n = GetModuleFileNameA(NULL, ecxx_notify_exe, ECXX_MAX_PATH - 1);
    if (n == 0 || n >= ECXX_MAX_PATH - 1) {
        ecxx_notify_exe[0] = 0;
        n = 0;
    }
    ecxx_notify_exe[n] = 0;
    if (n != 0) {
        for (i = n; i != 0; --i) {
            if (ecxx_notify_exe[i - 1] == '\\' ||
                ecxx_notify_exe[i - 1] == '/') {
                ecxx_strcpy(ecxx_notify_dir, ecxx_notify_exe);
                ecxx_notify_dir[i - 1] = 0;
                break;
            }
        }
    }
    {
        const char* command_line = GetCommandLineA();
        if (command_line != NULL) {
            ecxx_strcpy(ecxx_notify_cmdline, command_line);
        } else {
            ecxx_notify_cmdline[0] = 0;
        }
    }
    ecxx_notify_ready = 1;
}

static void ecxx_notify_trace(int msg) {
    char line[64];
    if (!ecxx_trace_enabled()) return;
    line[0] = 0;
    ecxx_strcat(line, "W22A2:notify msg=");
    ecxx_append_uint(line + ecxx_strlen(line), (unsigned int)msg);
    ecxx_strcat(line, "\n");
    ecxx_write_stderr(line);
}

static int __stdcall ecxx_host_notify(int msg, DWORD p1, DWORD p2) {
    switch (msg) {
    case 2024: {
        void* p = HeapAlloc(GetProcessHeap(), 0, p1 ? p1 : 1);
        ecxx_notify_trace(msg);
        return (int)(INT_PTR)p;
    }
    case 2025:
        ecxx_notify_trace(msg);
        if (p1) HeapFree(GetProcessHeap(), 0, (void*)(UINT_PTR)p1);
        return 0;
    case 2026: {
        void* p = HeapReAlloc(GetProcessHeap(), 0, (void*)(UINT_PTR)p1,
                              p2 ? p2 : 1);
        ecxx_notify_trace(msg);
        return (int)(INT_PTR)p;
    }
    case 2002:
        ecxx_notify_init();
        ecxx_notify_trace(msg);
        return (int)(INT_PTR)ecxx_notify_cmdline;
    case 2003:
        ecxx_notify_init();
        ecxx_notify_trace(msg);
        return (int)(INT_PTR)ecxx_notify_dir;
    case 2004:
        /* R9：必须返回有效 exe 路径；返回 -1 会让 GetRunFileName 段错误。 */
        ecxx_notify_init();
        ecxx_notify_trace(msg);
        return (int)(INT_PTR)ecxx_notify_exe;
    case 2030:
        ecxx_notify_trace(msg);
        return 3;  /* Release */
    case 2027:
    case 2028:
        ecxx_notify_trace(msg);
        return 0;
    default:
        ecxx_notify_trace(msg);
        return -1;
    }
}

/* ---------------- 路径 ---------------- */

static void ecxx_join(wchar_t* out, const wchar_t* dir, const wchar_t* name) {
    ecxx_wstrcpy(out, dir);
    if (ecxx_wstrlen(out) != 0) {
        wchar_t last = out[ecxx_wstrlen(out) - 1];
        if (last != L'\\' && last != L'/') ecxx_wstrcat(out, L"\\");
    }
    ecxx_wstrcat(out, name);
}

#if !defined(ECXX_INDEPENDENT_STUB)
static int ecxx_exe_dir(wchar_t* out) {
    DWORD n = GetModuleFileNameW(NULL, out, ECXX_MAX_PATH - 1);
    if (n == 0 || n >= ECXX_MAX_PATH - 1) return 0;
    while (n != 0) {
        --n;
        if (out[n] == L'\\' || out[n] == L'/') {
            out[n] = 0;
            return 1;
        }
    }
    return 0;
}

static int ecxx_env(const wchar_t* name, wchar_t* out) {
    DWORD n = GetEnvironmentVariableW(name, out, ECXX_MAX_PATH - 1);
    if (n == 0 || n >= ECXX_MAX_PATH - 1) {
        out[0] = 0;
        return 0;
    }
    return 1;
}

static void ecxx_make_dirs(wchar_t* path) {
    unsigned int i;
    /* path 是缓存的完整文件路径：只创建其父目录链。 */
    for (i = 0; path[i]; ++i) {
        if (path[i] == L'\\' && i >= 2) {
            path[i] = 0;
            CreateDirectoryW(path, NULL);
            path[i] = L'\\';
        }
    }
}

static int ecxx_install_dir(wchar_t* out) {
    HKEY key;
    DWORD type = 0;
    DWORD size = (ECXX_MAX_PATH - 1) * sizeof(wchar_t);
    out[0] = 0;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\FlySky\\E\\Install", 0,
                      KEY_READ, &key) != ERROR_SUCCESS) {
        return 0;
    }
    if (RegQueryValueExW(key, L"Path", NULL, &type, (BYTE*)out, &size) !=
            ERROR_SUCCESS ||
        type != REG_SZ) {
        RegCloseKey(key);
        out[0] = 0;
        return 0;
    }
    RegCloseKey(key);
    out[ECXX_MAX_PATH - 1] = 0;
    return out[0] != 0;
}

static void ecxx_version_tag(const ECXX_DYN_DESC* desc, wchar_t* out) {
    char tag[96];
    unsigned int i;
    ecxx_memzero(tag, sizeof(tag));
    ecxx_append_uint(tag, (unsigned int)desc->major);
    ecxx_strcat(tag, ".");
    ecxx_append_uint(tag, (unsigned int)desc->minor);
    ecxx_strcat(tag, ".");
    ecxx_append_uint(tag, (unsigned int)desc->build);
    ecxx_strcat(tag, "-");
    for (i = 0; i < 4; ++i) ecxx_append_hex2(tag, desc->sha[i]);
    out[0] = 0;
    for (i = 0; tag[i]; ++i) out[i] = (wchar_t)(unsigned char)tag[i];
    out[i] = 0;
}

static int ecxx_cache_file(const ECXX_DYN_DESC* desc, wchar_t* out) {
    wchar_t base[ECXX_MAX_PATH];
    wchar_t tag[96];
    wchar_t guid[64];
    unsigned int i;
    if (!ecxx_env(L"LOCALAPPDATA", base)) {
        if (!ecxx_env(L"TEMP", base)) return 0;
    }
    if (ecxx_strlen(desc->guid) >= 64) return 0;
    for (i = 0; desc->guid[i]; ++i) guid[i] = (wchar_t)desc->guid[i];
    guid[i] = 0;
    ecxx_version_tag(desc, tag);
    ecxx_wstrcpy(out, base);
    ecxx_wstrcat(out, L"\\ecxx\\libs\\");
    ecxx_wstrcat(out, guid);
    ecxx_wstrcat(out, L"\\");
    ecxx_wstrcat(out, tag);
    ecxx_wstrcat(out, L"\\");
    ecxx_wstrcat(out, desc->file_name);
    return 1;
}

#endif /* !ECXX_INDEPENDENT_STUB */

/* ---------------- 外部定位 ---------------- */

static int ecxx_matches_file(const wchar_t* path,
                             const unsigned char* sha) {
    unsigned char actual[32];
    if (!ecxx_sha_file(path, actual)) return 0;
    return ecxx_sha_match(actual, sha);
}

#if !defined(ECXX_INDEPENDENT_STUB)
static int ecxx_locate_external(const ECXX_DYN_DESC* desc, wchar_t* found) {
    wchar_t dir[ECXX_MAX_PATH];
    wchar_t candidate[ECXX_MAX_PATH];
    wchar_t env[ECXX_MAX_PATH];
    unsigned int i, start;
    if (ecxx_exe_dir(dir)) {
        ecxx_join(candidate, dir, desc->file_name);
        if (ecxx_matches_file(candidate, desc->sha)) {
            ecxx_wstrcpy(found, candidate);
            return 1;
        }
    }
    if (ecxx_env(L"ECXX_LIB_DIR", env)) {
        start = 0;
        for (i = 0; ; ++i) {
            if (env[i] == L';' || env[i] == 0) {
                wchar_t one[ECXX_MAX_PATH];
                unsigned int len = i - start;
                unsigned int k;
                if (len != 0 && len < ECXX_MAX_PATH) {
                    for (k = 0; k < len; ++k) one[k] = env[start + k];
                    one[len] = 0;
                    ecxx_join(candidate, one, desc->file_name);
                    if (ecxx_matches_file(candidate, desc->sha)) {
                        ecxx_wstrcpy(found, candidate);
                        return 1;
                    }
                }
                start = i + 1;
                if (env[i] == 0) break;
            }
        }
    }
    if (ecxx_install_dir(dir)) {
        ecxx_join(candidate, dir, desc->file_name);
        if (ecxx_matches_file(candidate, desc->sha)) {
            ecxx_wstrcpy(found, candidate);
            return 1;
        }
    }
    return 0;
}
#endif /* !ECXX_INDEPENDENT_STUB */

/* ---------------- 内嵌解包 ---------------- */

static unsigned int ecxx_read_u32(const unsigned char* p) {
    return ((unsigned int)p[0]) | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static unsigned int ecxx_read_u16(const unsigned char* p) {
    return ((unsigned int)p[0]) | ((unsigned int)p[1] << 8);
}

#if !defined(ECXX_INDEPENDENT_STUB)
static int ecxx_extract_embedded(const ECXX_DYN_DESC* desc, wchar_t* found) {
    HMODULE module = GetModuleHandleW(NULL);
    HRSRC resource = FindResourceW(module, desc->resource_name,
                                   (LPCWSTR)RT_RCDATA);
    DWORD size;
    HGLOBAL global;
    const unsigned char* data;
    unsigned int format, orig_size, name_len, header_size, payload_size;
    unsigned char digest[32];
    wchar_t cache[ECXX_MAX_PATH];
    HANDLE file;
    DWORD written;
    unsigned int offset;
    if (!resource) {
        ecxx_strcpy(ecxx_error, "外部未找到且 exe 内无内嵌资源");
        return 0;
    }
    size = SizeofResource(module, resource);
    global = LoadResource(module, resource);
    if (!global || size < 50) {
        ecxx_strcpy(ecxx_error, "内嵌资源不可读或过短");
        return 0;
    }
    data = (const unsigned char*)LockResource(global);
    if (!data) {
        ecxx_strcpy(ecxx_error, "内嵌资源锁定失败");
        return 0;
    }
    if (!ecxx_memeq(data, (const unsigned char*)"ECXXFNE1", 8)) {
        ecxx_strcpy(ecxx_error, "内嵌资源 magic 不符");
        return 0;
    }
    format = ecxx_read_u32(data + 8);
    orig_size = ecxx_read_u32(data + 12);
    name_len = ecxx_read_u16(data + 48);
    header_size = 50 + name_len;
    if (format != 1u || size < header_size) {
        ecxx_strcpy(ecxx_error, "内嵌资源头部格式不符");
        return 0;
    }
    payload_size = size - header_size;
    if (orig_size != payload_size) {
        ecxx_strcpy(ecxx_error, "内嵌资源长度不符");
        return 0;
    }
    if (name_len != ecxx_strlen(desc->file_name_utf8) ||
        !ecxx_memeq(data + 50,
                    (const unsigned char*)desc->file_name_utf8, name_len)) {
        ecxx_strcpy(ecxx_error, "内嵌资源文件名不符");
        return 0;
    }
    {
        ECXX_SHA256 ctx;
        ecxx_sha_init(&ctx);
        ecxx_sha_update(&ctx, data + header_size, payload_size);
        ecxx_sha_final(&ctx, digest);
    }
    if (!ecxx_sha_match(digest, desc->sha)) {
        ecxx_strcpy(ecxx_error, "内嵌资源 SHA-256 不符");
        return 0;
    }
    if (!ecxx_cache_file(desc, cache)) {
        ecxx_strcpy(ecxx_error, "无法确定缓存目录");
        return 0;
    }
    ecxx_make_dirs(cache);
    {
        wchar_t temp_name[ECXX_MAX_PATH];
        wchar_t pid[32];
        unsigned int n = (unsigned int)GetCurrentProcessId();
        unsigned int k = 0;
        ecxx_wstrcpy(temp_name, cache);
        ecxx_wstrcat(temp_name, L".tmp");
        while (n != 0 && k < 31) {
            pid[k++] = (wchar_t)(L'0' + n % 10u);
            n /= 10u;
        }
        pid[k] = 0;
        /* 反转 pid 数字 */
        {
            unsigned int a = 0, b = k ? k - 1 : 0;
            while (a < b) {
                wchar_t t = pid[a]; pid[a] = pid[b]; pid[b] = t;
                ++a; --b;
            }
        }
        ecxx_wstrcat(temp_name, pid);
        file = CreateFileW(temp_name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
        if (file == INVALID_HANDLE_VALUE) {
            ecxx_strcpy(ecxx_error, "缓存临时文件创建失败");
            return 0;
        }
        offset = 0;
        while (offset < payload_size) {
            DWORD chunk = payload_size - offset > 65536
                              ? 65536
                              : payload_size - offset;
            if (!WriteFile(file, data + header_size + offset, chunk, &written,
                           NULL) ||
                written != chunk) {
                CloseHandle(file);
                DeleteFileW(temp_name);
                ecxx_strcpy(ecxx_error, "缓存写入失败");
                return 0;
            }
            offset += chunk;
        }
        FlushFileBuffers(file);
        CloseHandle(file);
        if (!MoveFileExW(temp_name, cache,
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DeleteFileW(temp_name);
            ecxx_strcpy(ecxx_error, "缓存原子替换失败");
            return 0;
        }
    }
    if (!ecxx_matches_file(cache, desc->sha)) {
        ecxx_strcpy(ecxx_error, "解包后 SHA-256 校验失败");
        return 0;
    }
    ecxx_wstrcpy(found, cache);
    return 1;
}
#endif /* !ECXX_INDEPENDENT_STUB */

#if defined(ECXX_INDEPENDENT_STUB)
/* ---------------- 批 81（C81-1a）：独立编译解包 ---------------- */
/* 解包根 = %TEMP%\<outlibdir>（ECL `-d` 语义）；目录名来自描述表头。
   每次启动重写全部资产；临时名 + MoveFileExW 原子替换，替换失败时若
   目标文件 SHA 正确则直接使用（冷启动并发）。CreateDirectory 失败
   忽略，错误推迟到写文件/加载。 */

static int ecxx_temp_asset_dir(wchar_t* dir_out) {
    wchar_t base[ECXX_MAX_PATH];
    DWORD n = GetTempPathW(ECXX_MAX_PATH, base);
    if (n == 0 || n >= ECXX_MAX_PATH) {
        ecxx_strcpy(ecxx_error, "Can't retrieve the temporary directory!");
        return 0;
    }
    ecxx_join(dir_out, base, ecxx_desc_header()->outlib_dir);
    (void)CreateDirectoryW(dir_out, NULL);
    return 1;
}

static void ecxx_append_pid(wchar_t* out) {
    wchar_t digits[16];
    unsigned int n = (unsigned int)GetCurrentProcessId();
    unsigned int k = 0;
    while (n != 0 && k < 15) {
        digits[k++] = (wchar_t)(L'0' + n % 10u);
        n /= 10u;
    }
    if (k == 0) digits[k++] = L'0';
    while (k != 0) {
        wchar_t one[2];
        one[0] = digits[--k];
        one[1] = 0;
        ecxx_wstrcat(out, one);
    }
}

static int ecxx_extract_asset(const ECXX_DYN_DESC* desc, wchar_t* out_path) {
    HMODULE module = GetModuleHandleW(NULL);
    HRSRC resource = FindResourceW(module, desc->resource_name,
                                   (LPCWSTR)RT_RCDATA);
    DWORD size;
    HGLOBAL global;
    const unsigned char* data;
    unsigned int format, orig_size, name_len, header_size, payload_size;
    unsigned char digest[32];
    wchar_t dir[ECXX_MAX_PATH];
    wchar_t dest[ECXX_MAX_PATH];
    wchar_t temp_name[ECXX_MAX_PATH];
    HANDLE file;
    DWORD written;
    unsigned int offset;
    if (!resource) {
        ecxx_strcpy(ecxx_error, desc->extract_only
                                   ? "Not found the kernel library!"
                                   : "Failed to load kernel library!");
        return 0;
    }
    size = SizeofResource(module, resource);
    global = LoadResource(module, resource);
    if (!global || size < 50) {
        ecxx_strcpy(ecxx_error, "Invalid data in the file!");
        return 0;
    }
    data = (const unsigned char*)LockResource(global);
    if (!data) {
        ecxx_strcpy(ecxx_error, "Failed to decompress data!");
        return 0;
    }
    if (!ecxx_memeq(data, (const unsigned char*)"ECXXFNE1", 8)) {
        ecxx_strcpy(ecxx_error, "Failed to decompress data!");
        return 0;
    }
    format = ecxx_read_u32(data + 8);
    orig_size = ecxx_read_u32(data + 12);
    name_len = ecxx_read_u16(data + 48);
    header_size = 50 + name_len;
    if (format != 1u || size < header_size) {
        ecxx_strcpy(ecxx_error, "Failed to decompress data!");
        return 0;
    }
    payload_size = size - header_size;
    if (orig_size != payload_size) {
        ecxx_strcpy(ecxx_error, "Invalid data in the file!");
        return 0;
    }
    if (name_len != ecxx_strlen(desc->file_name_utf8) ||
        !ecxx_memeq(data + 50,
                    (const unsigned char*)desc->file_name_utf8, name_len)) {
        ecxx_strcpy(ecxx_error, "Invalid data in the file!");
        return 0;
    }
    {
        ECXX_SHA256 ctx;
        ecxx_sha_init(&ctx);
        ecxx_sha_update(&ctx, data + header_size, payload_size);
        ecxx_sha_final(&ctx, digest);
    }
    if (!ecxx_sha_match(digest, desc->sha)) {
        ecxx_strcpy(ecxx_error, "Failed to decompress data!");
        return 0;
    }
    if (!ecxx_temp_asset_dir(dir)) return 0;
    ecxx_join(dest, dir, desc->file_name);
    ecxx_wstrcpy(temp_name, dest);
    ecxx_wstrcat(temp_name, L".tmp");
    ecxx_append_pid(temp_name);
    file = CreateFileW(temp_name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        /* 写失败静默；已有正确文件（如只读）直接使用，否则推迟到加载失败。 */
        if (ecxx_matches_file(dest, desc->sha)) {
            ecxx_wstrcpy(out_path, dest);
            return 1;
        }
        ecxx_strcpy(ecxx_error, "Failed to load kernel library!");
        return 0;
    }
    offset = 0;
    while (offset < payload_size) {
        DWORD chunk = payload_size - offset > 65536
                          ? 65536
                          : payload_size - offset;
        if (!WriteFile(file, data + header_size + offset, chunk, &written,
                       NULL) ||
            written != chunk) {
            CloseHandle(file);
            DeleteFileW(temp_name);
            if (ecxx_matches_file(dest, desc->sha)) {
                ecxx_wstrcpy(out_path, dest);
                return 1;
            }
            ecxx_strcpy(ecxx_error, "Failed to load kernel library!");
            return 0;
        }
        offset += chunk;
    }
    FlushFileBuffers(file);
    CloseHandle(file);
    if (!MoveFileExW(temp_name, dest,
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temp_name);
        if (ecxx_matches_file(dest, desc->sha)) {
            ecxx_wstrcpy(out_path, dest);
            return 1;
        }
        ecxx_strcpy(ecxx_error, "Failed to load kernel library!");
        return 0;
    }
    if (!ecxx_matches_file(dest, desc->sha)) {
        ecxx_strcpy(ecxx_error, "Failed to load kernel library!");
        return 0;
    }
    ecxx_wstrcpy(out_path, dest);
    return 1;
}
#endif /* ECXX_INDEPENDENT_STUB */

/* ---------------- 加载与注册 ---------------- */

static int ecxx_verify_info(const ECXX_DYN_DESC* desc,
                            ECXX_LIB_INFO* info) {
    char expected[64];
    expected[0] = 0;
    if (info->format != 20000101u) {
        ecxx_strcpy(ecxx_error, "GetNewInf format 不符: ");
        ecxx_append_uint(expected, info->format);
        ecxx_strcat(ecxx_error, expected);
        return 0;
    }
    if (!ecxx_ascii_equal_i(info->guid, desc->guid)) {
        ecxx_strcpy(ecxx_error, "GUID 不符: 实际 ");
        ecxx_strcat(ecxx_error, info->guid ? info->guid : "(null)");
        return 0;
    }
    if (info->major != desc->major || info->minor != desc->minor ||
        info->build != desc->build) {
        ecxx_strcpy(ecxx_error, "版本不符: 实际 ");
        ecxx_append_uint(expected, (unsigned int)info->major);
        ecxx_strcat(ecxx_error, expected);
        ecxx_strcat(ecxx_error, ".");
        expected[0] = 0;
        ecxx_append_uint(expected, (unsigned int)info->minor);
        ecxx_strcat(ecxx_error, expected);
        ecxx_strcat(ecxx_error, ".");
        expected[0] = 0;
        ecxx_append_uint(expected, (unsigned int)info->build);
        ecxx_strcat(ecxx_error, expected);
        return 0;
    }
    return 1;
}

int ecxx_dyn_ensure(int lib_id) {
    const ECXX_DYN_DESC* desc;
    ECXX_DYN_STATE* state;
    wchar_t path[ECXX_MAX_PATH];
    HMODULE module;
    typedef ECXX_LIB_INFO* (__stdcall *ECXX_GETNEWINF)(void);
    ECXX_GETNEWINF get_new_inf;
    ECXX_LIB_INFO* info;
    int mode = 1;
    ecxx_error[0] = 0;
    if (!ecxx_desc_load()) {
#if defined(ECXX_INDEPENDENT_STUB)
        ecxx_strcpy(ecxx_error, "Invalid data in the file!");
#else
        ecxx_strcpy(ecxx_error, "动态库描述表无效");
#endif
        return 2;
    }
    if (lib_id < 0 || (unsigned int)lib_id >= ecxx_lib_count) {
#if defined(ECXX_INDEPENDENT_STUB)
        ecxx_strcpy(ecxx_error, "The kernel library is invalid!");
#else
        ecxx_strcpy(ecxx_error, "lib_id 越界");
#endif
        return 1;
    }
    desc = ecxx_desc((unsigned int)lib_id);
    state = &ecxx_states[lib_id];
    if (state->module) return 0;
    if (desc->allow_embedded) {
#if defined(ECXX_INDEPENDENT_STUB)
        /* 独立编译：只从 %TEMP%\<outlibdir> 加载（与 ECL -d 一致），
           同目录/注册表外部库不参与。启动时已解包；缺失时重试一次。 */
        wchar_t dir[ECXX_MAX_PATH];
        mode = 2;
        if (!ecxx_temp_asset_dir(dir)) return 2;
        ecxx_join(path, dir, desc->file_name);
        if (!ecxx_matches_file(path, desc->sha)) {
            if (!ecxx_extract_asset(desc, path)) return 2;
        }
        if (desc->extract_only) {
            /* krnln 资产由 C81-1a 静态链接的 krnln 承担；不重复加载。 */
            ecxx_strcpy(ecxx_error, "The kernel library is invalid!");
            return 2;
        }
#else
        /* 独立编译：只认缓存解包目录（与 ECL -d 一致），外部库不参与。 */
        mode = 2;
        if (!ecxx_cache_file(desc, path) ||
            !ecxx_matches_file(path, desc->sha)) {
            if (!ecxx_extract_embedded(desc, path)) return 2;
        }
        if (!ecxx_cache_file(desc, path)) {
            ecxx_strcpy(ecxx_error, "无法确定缓存目录");
            return 2;
        }
#endif
#if defined(ECXX_INDEPENDENT_STUB)
    } else {
        /* 独立桩只为独立编译生成；外部模式由旧桩承担。 */
        ecxx_strcpy(ecxx_error, "Failed to load kernel library!");
        return 2;
    }
#else
    } else if (!ecxx_locate_external(desc, path)) {
        ecxx_strcpy(ecxx_error,
                    "外部未找到 .fne（--dynamic 模式不嵌入支持库）");
        return 2;
    }
#endif
    module = LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!module) {
#if defined(ECXX_INDEPENDENT_STUB)
        ecxx_strcpy(ecxx_error, "Failed to load kernel library!");
#else
        ecxx_strcpy(ecxx_error, "LoadLibraryExW 失败: ");
        ecxx_append_uint(ecxx_error + ecxx_strlen(ecxx_error),
                         (unsigned int)GetLastError());
#endif
        return 3;
    }
    get_new_inf = (ECXX_GETNEWINF)(void*)GetProcAddress(module, "GetNewInf");
    if (!get_new_inf) {
#if defined(ECXX_INDEPENDENT_STUB)
        ecxx_strcpy(ecxx_error, "The kernel library is invalid!");
#else
        ecxx_strcpy(ecxx_error, "缺少 GetNewInf 导出");
#endif
        return 4;
    }
    info = get_new_inf();
    if (!info) {
#if defined(ECXX_INDEPENDENT_STUB)
        ecxx_strcpy(ecxx_error, "The kernel library is invalid!");
#else
        ecxx_strcpy(ecxx_error, "GetNewInf 返回空指针");
#endif
        return 5;
    }
#if defined(ECXX_INDEPENDENT_STUB)
    if (!ecxx_verify_info(desc, info)) {
        ecxx_strcpy(ecxx_error, "The kernel library is invalid!");
        return 6;
    }
#else
    if (!ecxx_verify_info(desc, info)) return 6;
#endif
    /* W22a2：GetNewInf 之后安装宿主 notify（R9 host.c 同序）。 */
    (void)ecxx_trace_enabled();
    if (info->pfn_notify != NULL) {
        (void)info->pfn_notify(1, (DWORD)(DWORD_PTR)ecxx_host_notify, 0);
    }
    /* 每个库的命令函数指针缓存：首调后不再查表。 */
    state->func_count = desc->command_count;
    if (info->cmd_count > 0 &&
        (unsigned int)info->cmd_count > state->func_count) {
        state->func_count = (unsigned int)info->cmd_count;
    }
    if (state->func_count != 0) {
        state->funcs = (void**)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                                         state->func_count * sizeof(void*));
        if (state->funcs == NULL) {
            ecxx_strcpy(ecxx_error, "命令函数缓存分配失败");
            return 7;
        }
    }
    state->module = module;
    state->info = info;
    state->mode = mode;
    return 0;
}

static void ecxx_dyn_fatal(const char* text) {
#if defined(ECXX_INDEPENDENT_STUB)
    /* 批 81：发布版复刻 ECL loader 的模态失败（标题 Error）；
       --debug-build 走 stderr + 非 0（自动化禁止模态阻塞）。 */
    if (ecxx_debug_build()) {
        char line[768];
        line[0] = 0;
        ecxx_strcat(line, "ecxx: ");
        ecxx_strcat(line, text);
        ecxx_strcat(line, "\n");
        ecxx_write_stderr(line);
        ExitProcess(1);
    }
    (void)MessageBoxA(NULL, text, "Error", MB_ICONERROR);
    ExitProcess(1);
#else
    char line[768];
    line[0] = 0;
    ecxx_strcat(line, "ecxx: 动态命令调用失败: ");
    ecxx_strcat(line, text);
    ecxx_strcat(line, "\n");
    ecxx_write_stderr(line);
    ExitProcess(1);
#endif
}

/* W20c4：krnln_static.lib 的堆分配导出。C 标识符 krnl_MMalloc 在 i386
   MinGW 下产生 COFF 符号 _krnl_MMalloc（与方法码直接引用的符号同名）。 */
void* __cdecl krnl_MMalloc(unsigned int size);

/* 返回文本所有权（W22a2 + 返回值释放修复）：
   - 库返回的 TEXT 指针按“库分配、宿主释放”处理；
   - 副本必须用 krnl_MMalloc 分配，才能与生成代码的 _krnl_MFree 配对；
     HeapAlloc 副本与 _krnl_MFree 释放路径不匹配会泄漏；
   - 若返回值与任一文本实参指针相同（借用输入），仍然复制，但不 notify
     2025 原块（原指针归实参调用方释放），避免 double-free；
   - 分配失败直接 ecxx_dyn_fatal：不能用 HeapAlloc 原块冒充 Owned，
     否则生成代码会按 _krnl_MFree 释放错误分配器的块。
   风险：库内部借用静态/自有缓冲区时无法识别，仍会按约定释放；
   选用的验收命令均返回库分配文本。 */
static void ecxx_take_text_result(ECXX_MDATA* ret, int argc, void* args) {
    unsigned int original;
    const char* source;
    unsigned int length;
    char* copy;
    int i;
    int aliased = 0;
    if (ret == NULL || ret->dt != 0x80000004u || ret->lo == 0) return;
    original = ret->lo;
    for (i = 0; i < argc; ++i) {
        const ECXX_MDATA* arg = ((const ECXX_MDATA*)args) + i;
        if (arg->dt == 0x80000004u && arg->lo == original) {
            aliased = 1;
            break;
        }
    }
    source = (const char*)(UINT_PTR)original;
    length = ecxx_strlen(source);
    copy = (char*)krnl_MMalloc(length + 1);
#if defined(ECXX_INDEPENDENT_STUB)
    if (copy == NULL) ecxx_dyn_fatal("Insufficient memory!");
#else
    if (copy == NULL) ecxx_dyn_fatal("返回文本复制分配失败");
#endif
    {
        unsigned int k;
        for (k = 0; k < length; ++k) copy[k] = source[k];
        copy[length] = 0;
    }
    if (!aliased) (void)ecxx_host_notify(2025, (DWORD)original, 0);
    ret->lo = (unsigned int)(UINT_PTR)copy;
    ret->hi = 0;
}

/* 返回字节集所有权（W20c4）：
   - 动态库返回的 BIN 块按 notify 2024（HeapAlloc）分配，不能交给
     _krnl_MFree；这里复制进 _krnl_MMalloc(8+size) 块，再用 notify 2025
     释放原块；
   - 若返回指针与任一 BIN 实参相同（借用输入），只复制、不释放原块
     （调用方仍持有该实参块）；
   - 复制失败时 ecxx_dyn_fatal（OOM）；不得保留原指针后按 Owned 释放；
   - 返回块布局与字节集一致：[u32 ref=1][u32 size][data]。 */
static void ecxx_take_bin_result(ECXX_MDATA* ret, int argc, void* args) {
    unsigned int original;
    unsigned int size;
    unsigned int i;
    int aliased = 0;
    const unsigned char* source;
    unsigned int* copy;
    unsigned char* dst;
    if (ret == NULL || ret->dt != 0x80000005u || ret->lo == 0) return;
    original = ret->lo;
    for (i = 0; i < (unsigned int)argc; ++i) {
        const ECXX_MDATA* arg = ((const ECXX_MDATA*)args) + i;
        if (arg->dt == 0x80000005u && arg->lo == original) {
            aliased = 1;
            break;
        }
    }
    source = (const unsigned char*)(UINT_PTR)original;
    size = *(const unsigned int*)(UINT_PTR)(original + 4);
    copy = (unsigned int*)krnl_MMalloc(8 + size);
#if defined(ECXX_INDEPENDENT_STUB)
    if (copy == NULL) ecxx_dyn_fatal("Insufficient memory!");
#else
    if (copy == NULL) ecxx_dyn_fatal("返回字节集复制分配失败");
#endif
    copy[0] = 1;
    copy[1] = size;
    dst = (unsigned char*)copy + 8;
    for (i = 0; i < size; ++i) dst[i] = source[8 + i];
    if (!aliased) (void)ecxx_host_notify(2025, (DWORD)original, 0);
    ret->lo = (unsigned int)(UINT_PTR)copy;
    ret->hi = 0;
}

/* W22a2：动态命令 thunk。生成代码按 cdecl 调用：
   ecxx_dyn_call(lib_id, cmd_index, pRet, argc, args)。
   首次从 m_pCmdsFunc[idx] 解析并缓存；后续直接命中缓存。 */
int ecxx_dyn_call(int lib_id, int cmd_index, void* ret, int argc, void* args) {
    ECXX_DYN_STATE* state;
    ECXX_LIB_INFO* info;
    void* fn;
    char line[256];
    LARGE_INTEGER started, finished, frequency;
    int first_call;
    if (!ecxx_desc_load()) {
#if defined(ECXX_INDEPENDENT_STUB)
        ecxx_dyn_fatal("Invalid data in the file!");
#else
        ecxx_dyn_fatal("动态库描述表无效");
#endif
    }
    if (lib_id < 0 || (unsigned int)lib_id >= ecxx_lib_count) {
#if defined(ECXX_INDEPENDENT_STUB)
        ecxx_dyn_fatal("The kernel library is invalid!");
#else
        ecxx_dyn_fatal("lib_id 越界");
#endif
    }
    if (ecxx_dyn_ensure(lib_id) != 0) {
#if defined(ECXX_INDEPENDENT_STUB)
        ecxx_dyn_fatal(ecxx_error[0] ? ecxx_error
                                     : "Failed to load kernel library!");
#else
        ecxx_dyn_fatal(ecxx_error[0] ? ecxx_error : "支持库未加载");
#endif
    }
    state = &ecxx_states[lib_id];
    info = state->info;
    first_call = state->first_call == 0;
    if (first_call) QueryPerformanceCounter(&started);
    if (state->funcs == NULL || cmd_index < 0 ||
        (unsigned int)cmd_index >= state->func_count) {
#if defined(ECXX_INDEPENDENT_STUB)
        ecxx_dyn_fatal("The kernel library is invalid!");
#else
        line[0] = 0;
        ecxx_strcat(line, "命令下标越界: ");
        ecxx_append_uint(line + ecxx_strlen(line), (unsigned int)cmd_index);
        ecxx_dyn_fatal(line);
#endif
    }
    fn = state->funcs[cmd_index];
    if (fn == NULL) {
        if (info == NULL || info->cmdfuncs == NULL) {
#if defined(ECXX_INDEPENDENT_STUB)
            ecxx_dyn_fatal("The kernel library is invalid!");
#else
            ecxx_dyn_fatal("m_pCmdsFunc 为空");
#endif
        }
        fn = info->cmdfuncs[cmd_index];
        if (fn == NULL) {
#if defined(ECXX_INDEPENDENT_STUB)
            ecxx_dyn_fatal("The kernel library is invalid!");
#else
            line[0] = 0;
            ecxx_strcat(line, "命令无实现: ");
            ecxx_append_uint(line + ecxx_strlen(line),
                             (unsigned int)cmd_index);
            ecxx_dyn_fatal(line);
#endif
        }
        state->funcs[cmd_index] = fn;
    }
    if (first_call) {
        state->first_call = 1;
        if (ecxx_trace_enabled() &&
            QueryPerformanceFrequency(&frequency) && frequency.QuadPart != 0) {
            QueryPerformanceCounter(&finished);
            /* 只输出 32 位 ticks/freq，避免 32 位 freestanding 代码引入
               __divdi3；微秒由自测用 double 计算。 */
            line[0] = 0;
            ecxx_strcat(line, "W22A2:first_call_ticks=");
            ecxx_append_uint(
                line + ecxx_strlen(line),
                (unsigned int)(finished.QuadPart - started.QuadPart));
            ecxx_strcat(line, " freq=");
            ecxx_append_uint(line + ecxx_strlen(line),
                             (unsigned int)frequency.QuadPart);
            ecxx_strcat(line, "\n");
            ecxx_write_stderr(line);
        }
    }
    ((void (__cdecl*)(void*, int, void*))fn)(ret, argc, args);
    ecxx_take_text_result((ECXX_MDATA*)ret, argc, args);
    ecxx_take_bin_result((ECXX_MDATA*)ret, argc, args);
    return 0;
}

void ecxx_dyn_startup(void) {
    unsigned int i;
    if (!ecxx_desc_load()) {
#if defined(ECXX_INDEPENDENT_STUB)
        ecxx_dyn_fatal("Invalid data in the file!");
#else
        ecxx_write_stderr("ecxx: 动态库描述表无效\n");
        ExitProcess(1);
#endif
    }
#if defined(ECXX_INDEPENDENT_STUB)
    /* 批 81：启动即按描述表顺序重写全部资产（krnln 第一）。
       动态库本身仍按需在首次调用时 ecxx_dyn_ensure（ECL 由 krnln
       运行期加载，非 loader 急切加载）。 */
    for (i = 0; i < ecxx_lib_count; ++i) {
        const ECXX_DYN_DESC* desc = ecxx_desc(i);
        wchar_t path[ECXX_MAX_PATH];
        if (!desc->allow_embedded) continue;
        if (!ecxx_extract_asset(desc, path)) {
            ecxx_dyn_fatal(ecxx_error[0] ? ecxx_error
                                         : "Failed to load kernel library!");
        }
    }
    return;
#else
    for (i = 0; i < ecxx_lib_count; ++i) {
        char line[768];
        const ECXX_DYN_DESC* desc = ecxx_desc(i);
        int rc = ecxx_dyn_ensure((int)i);
        if (rc != 0) {
            line[0] = 0;
            ecxx_strcat(line, "ecxx: 动态支持库加载失败: ");
            ecxx_strcat(line, desc->short_name);
            ecxx_strcat(line, ": ");
            ecxx_strcat(line, ecxx_error[0] ? ecxx_error : "未知错误");
            ecxx_strcat(line, "\n");
            ecxx_write_stderr(line);
            ExitProcess(1);
        }
        /* 默认不输出，保持 stdout 与 ECL 一致；诊断时置 ECXX_DYN_TRACE=1。 */
        if (!ecxx_trace_enabled()) continue;
        line[0] = 0;
        ecxx_strcat(line, "W22A1:OK lib=");
        ecxx_strcat(line, desc->short_name);
        ecxx_strcat(line, " mode=");
        ecxx_strcat(line, ecxx_states[i].mode == 2 ? "embedded" : "external");
        ecxx_strcat(line, " sha=");
        {
            unsigned int k;
            for (k = 0; k < 4; ++k) ecxx_append_hex2(line + ecxx_strlen(line),
                                                     desc->sha[k]);
        }
        ecxx_strcat(line, " version=");
        ecxx_append_uint(line + ecxx_strlen(line), (unsigned int)desc->major);
        ecxx_strcat(line, ".");
        ecxx_append_uint(line + ecxx_strlen(line), (unsigned int)desc->minor);
        ecxx_strcat(line, ".");
        ecxx_append_uint(line + ecxx_strlen(line), (unsigned int)desc->build);
        ecxx_strcat(line, " guid=");
        ecxx_strcat(line, desc->guid);
        ecxx_strcat(line, " console=dynamic\n");
        ecxx_write_stderr(line);
    }
#endif
}
