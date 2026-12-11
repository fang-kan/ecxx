/* 由 ecxx 生成：调试版（--debug-build）运行期桩（W37-P1/P2）。
 *
 * 构建期以 i686 gcc 编译为 32 位 COFF，字节内嵌在 ecxx.exe 中；编译调试版
 * 用户工程时直接写出该 OBJ，与 app.obj 一起交给 VC2010 link.exe。
 *
 * 提供：
 *   _ecxx_debug_output_text  krnln 197 `输出调试文本`（每实参一行 `* ` 前缀）
 *   _ecxx_debug_pause        krnln 198 `暂停`
 *   _ecxx_debug_assert       krnln 199 `检查`
 *   _ecxx_debug_view         krnln 607 `查看`（成员命令，调试版不弹框）
 *   _ecxx_debug_startup      _EStartup 钩子（错误管理器 + UEF）
 *   _ecxx_debug_error_manager krnln 错误管理回调（__stdcall / ret 8）
 *
 * W37-P3：spec `调试输出`（Trace）不再改道——其格式化/输出由 spec 库自身
 * 实现，ecxx 按普通支持库命令发射（静态走 `_spec_fn_Global_Trace`）。
 *
 * 约定：不使用 CRT（-ffreestanding/-fno-builtin），只使用 kernel32/user32；
 * 字符串/整数/浮点格式化全部自行实现，不调用 printf/sprintf。
 * 输出通道：始终 OutputDebugStringA；stderr 句柄有效时写 stderr（GBK 字节）；
 * ECXX_DEBUG_LOG=<path> 非空时追加写文件。GUI 工程不 AllocConsole。
 *
 * 与静态库命令同 ABI：`push args; push argc; push pRet; call; add esp,12`。
 * MDATA = 12B {lo, hi, dt}。
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/* DBWIN 转发：把本进程 ODS（krnln 197 / spec 调试输出）写到 stdout。
   仅调试版链接本桩；DLL 调试版不启动（宿主控制台语义，见 startup）。 */
#include "dbwin_forward.inc"

#define ECXX_DEBUG_LINE_CAP 8192
#define ECXX_DEBUG_PATH_CAP 1024
/* 字节集最多显示多少字节（防止损坏的块头导致超长循环）。 */
#define ECXX_DEBUG_BIN_DISPLAY_MAX 4096

typedef struct {
    unsigned lo;
    unsigned hi;
    unsigned dt;
} ECXX_DEBUG_MDATA;

typedef struct {
    char* data;
    unsigned len;
    unsigned cap;
} ECXX_DEBUG_BUF;

/* ---------- 基础格式化（无 CRT） ---------- */

static unsigned ecxx_dbg_strlen(const char* text) {
    unsigned length = 0;
    if (text == 0) return 0;
    while (text[length] != 0) ++length;
    return length;
}

static void ecxx_dbg_buf_init(ECXX_DEBUG_BUF* buf, char* storage,
                              unsigned cap) {
    buf->data = storage;
    buf->len = 0;
    buf->cap = cap;
    if (cap != 0) storage[0] = 0;
}

static void ecxx_dbg_buf_bytes(ECXX_DEBUG_BUF* buf, const char* bytes,
                               unsigned count) {
    unsigned i;
    if (buf->cap == 0) return;
    for (i = 0; i < count; ++i) {
        if (buf->len + 1 >= buf->cap) break;
        buf->data[buf->len++] = bytes[i];
    }
    buf->data[buf->len] = 0;
}

static void ecxx_dbg_buf_text(ECXX_DEBUG_BUF* buf, const char* text) {
    ecxx_dbg_buf_bytes(buf, text, ecxx_dbg_strlen(text));
}

static void ecxx_dbg_buf_char(ECXX_DEBUG_BUF* buf, char ch) {
    ecxx_dbg_buf_bytes(buf, &ch, 1);
}

/* 64 位无符号除以 10（避免 i386 libgcc __udivdi3）。 */
static unsigned long long ecxx_dbg_u64_div10(unsigned long long value,
                                             unsigned* remainder) {
    unsigned long long quotient = 0;
    unsigned rest = 0;
    int bit;
    for (bit = 63; bit >= 0; --bit) {
        rest = (rest << 1) | (unsigned)((value >> bit) & 1u);
        quotient <<= 1;
        if (rest >= 10u) {
            rest -= 10u;
            quotient |= 1u;
        }
    }
    if (remainder != 0) *remainder = rest;
    return quotient;
}

static void ecxx_dbg_buf_u64(ECXX_DEBUG_BUF* buf, unsigned long long value) {
    char digits[24];
    unsigned count = 0;
    if (value == 0) {
        ecxx_dbg_buf_char(buf, '0');
        return;
    }
    while (value != 0 && count < sizeof(digits)) {
        unsigned remainder = 0;
        value = ecxx_dbg_u64_div10(value, &remainder);
        digits[count++] = (char)('0' + remainder);
    }
    while (count != 0) ecxx_dbg_buf_char(buf, digits[--count]);
}

static void ecxx_dbg_buf_uint(ECXX_DEBUG_BUF* buf, unsigned value) {
    ecxx_dbg_buf_u64(buf, (unsigned long long)value);
}

static void ecxx_dbg_buf_int(ECXX_DEBUG_BUF* buf, int value) {
    unsigned magnitude;
    if (value < 0) {
        ecxx_dbg_buf_char(buf, '-');
        magnitude = 0u - (unsigned)value;
    } else {
        magnitude = (unsigned)value;
    }
    ecxx_dbg_buf_uint(buf, magnitude);
}

static void ecxx_dbg_buf_hex32(ECXX_DEBUG_BUF* buf, unsigned value) {
    static const char kDigits[] = "0123456789ABCDEF";
    int shift;
    ecxx_dbg_buf_text(buf, "0x");
    for (shift = 28; shift >= 0; shift -= 4) {
        ecxx_dbg_buf_char(buf, kDigits[(value >> shift) & 0xFu]);
    }
}

/* 固定 6 位小数；不依赖 printf。整数部分用十进制逐位提取，避免
   64 位/无符号浮点转换引入 libgcc 依赖。 */
static void ecxx_dbg_buf_fixed6(ECXX_DEBUG_BUF* buf, double value) {
    double scale = 1.0;
    int digits = 0;
    int i;
    if (value != value) { /* NaN */
        ecxx_dbg_buf_text(buf, "nan");
        return;
    }
    if (value < 0.0) {
        ecxx_dbg_buf_char(buf, '-');
        value = -value;
    }
    /* 四舍五入到 6 位（先加半个最小单位）。 */
    value += 0.0000005;
    while (digits < 18 && scale * 10.0 <= value) {
        scale *= 10.0;
        ++digits;
    }
    for (;;) {
        int digit = (int)(value / scale);
        if (digit < 0) digit = 0;
        if (digit > 9) digit = 9;
        ecxx_dbg_buf_char(buf, (char)('0' + digit));
        value -= (double)digit * scale;
        if (scale <= 1.0) break;
        scale /= 10.0;
    }
    ecxx_dbg_buf_char(buf, '.');
    for (i = 0; i < 6; ++i) {
        int digit;
        value *= 10.0;
        digit = (int)value;
        if (digit < 0) digit = 0;
        if (digit > 9) digit = 9;
        ecxx_dbg_buf_char(buf, (char)('0' + digit));
        value -= (double)digit;
    }
}

/* ---------- MDATA 值格式化 ---------- */

static unsigned ecxx_dbg_read_u32(const unsigned char* data) {
    return (unsigned)data[0] | ((unsigned)data[1] << 8) |
           ((unsigned)data[2] << 16) | ((unsigned)data[3] << 24);
}

static void ecxx_dbg_buf_binary(ECXX_DEBUG_BUF* buf,
                                const ECXX_DEBUG_MDATA* mdata) {
    const unsigned char* block =
        (const unsigned char*)(UINT_PTR)mdata->lo;
    unsigned size = 0;
    unsigned limit;
    unsigned i;
    /* 字节集块布局：[u32 ref][u32 size][data...]。 */
    if (block != 0) size = ecxx_dbg_read_u32(block + 4);
    limit = size > ECXX_DEBUG_BIN_DISPLAY_MAX ? ECXX_DEBUG_BIN_DISPLAY_MAX
                                              : size;
    /* GBK "字节集" */
    ecxx_dbg_buf_bytes(buf, "\xD7\xD6\xBD\xDA\xBC\xAF", 6);
    ecxx_dbg_buf_char(buf, ':');
    ecxx_dbg_buf_uint(buf, size);
    ecxx_dbg_buf_char(buf, '{');
    for (i = 0; i < limit; ++i) {
        if (i != 0) ecxx_dbg_buf_char(buf, ',');
        ecxx_dbg_buf_uint(buf, block[8 + i]);
    }
    if (limit < size) ecxx_dbg_buf_text(buf, ",...");
    ecxx_dbg_buf_char(buf, '}');
}

/* `输出调试文本` 直接输出文本（spec `调试输出` 的加引号格式由库实现）。 */
static void ecxx_dbg_buf_value(ECXX_DEBUG_BUF* buf,
                               const ECXX_DEBUG_MDATA* mdata) {
    typedef union {
        unsigned bits;
        float value;
    } ECXX_DEBUG_F32;
    typedef union {
        struct {
            unsigned lo;
            unsigned hi;
        } parts;
        double value;
    } ECXX_DEBUG_F64;
    switch (mdata->dt) {
    case 0x80000004u: { /* Text */
        const char* text = (const char*)(UINT_PTR)mdata->lo;
        if (text != 0) ecxx_dbg_buf_text(buf, text);
        break;
    }
    case 0x80000002u: /* Bool */
        if (mdata->lo != 0) {
            ecxx_dbg_buf_bytes(buf, "\xD5\xE6", 2); /* 真 */
        } else {
            ecxx_dbg_buf_bytes(buf, "\xBC\xD9", 2); /* 假 */
        }
        break;
    case 0x80000101u: /* Byte */
        ecxx_dbg_buf_uint(buf, mdata->lo & 0xFFu);
        break;
    case 0x80000201u: /* Short */
        ecxx_dbg_buf_int(buf, (int)(short)(mdata->lo & 0xFFFFu));
        break;
    case 0x80000301u: /* Int */
        ecxx_dbg_buf_int(buf, (int)mdata->lo);
        break;
    case 0x80000401u: { /* Long (int64) */
        unsigned long long bits =
            (unsigned long long)mdata->lo |
            ((unsigned long long)mdata->hi << 32);
        if ((bits >> 63) != 0) {
            ecxx_dbg_buf_char(buf, '-');
            ecxx_dbg_buf_u64(buf, 0ULL - bits);
        } else {
            ecxx_dbg_buf_u64(buf, bits);
        }
        break;
    }
    case 0x80000501u: { /* Float */
        ECXX_DEBUG_F32 value;
        value.bits = mdata->lo;
        ecxx_dbg_buf_fixed6(buf, (double)value.value);
        break;
    }
    case 0x80000601u: { /* Double */
        ECXX_DEBUG_F64 value;
        value.parts.lo = mdata->lo;
        value.parts.hi = mdata->hi;
        ecxx_dbg_buf_fixed6(buf, value.value);
        break;
    }
    case 0x80000005u: /* Binary */
        ecxx_dbg_buf_binary(buf, mdata);
        break;
    default:
        /* Date / Array / 自定义结构等：P3 再补齐精确格式。 */
        ecxx_dbg_buf_text(buf, "(?)");
        break;
    }
}

/* ---------- 输出通道 ---------- */

static HANDLE ecxx_dbg_log_handle(void) {
    static int initialized = 0;
    static HANDLE handle = INVALID_HANDLE_VALUE;
    if (!initialized) {
        char path[ECXX_DEBUG_PATH_CAP];
        DWORD length;
        initialized = 1;
        path[0] = 0;
        length = GetEnvironmentVariableA("ECXX_DEBUG_LOG", path,
                                         ECXX_DEBUG_PATH_CAP);
        if (length != 0 && length < ECXX_DEBUG_PATH_CAP && path[0] != 0) {
            handle = CreateFileA(path, FILE_APPEND_DATA,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE, 0,
                                 OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
        }
    }
    return handle;
}

/* 写一条已 NUL 结尾的文本到全部通道（长度不含 NUL）。 */
static void ecxx_dbg_emit(const char* text, unsigned length) {
    HANDLE stderr_handle;
    HANDLE log_handle;
    DWORD written = 0;
    if (length == 0) return;
    OutputDebugStringA(text);
    stderr_handle = GetStdHandle(STD_ERROR_HANDLE);
    if (stderr_handle != 0 && stderr_handle != INVALID_HANDLE_VALUE) {
        (void)WriteFile(stderr_handle, text, length, &written, 0);
    }
    log_handle = ecxx_dbg_log_handle();
    if (log_handle != 0 && log_handle != INVALID_HANDLE_VALUE) {
        written = 0;
        (void)WriteFile(log_handle, text, length, &written, 0);
    }
}

/* ---------- 调试输出命令 ---------- */

void __cdecl ecxx_debug_output_text(void* pRet, int argc, void* args) {
    const ECXX_DEBUG_MDATA* mdata = (const ECXX_DEBUG_MDATA*)args;
    char line[ECXX_DEBUG_LINE_CAP];
    int i;
    (void)pRet;
    for (i = 0; i < argc; ++i) {
        ECXX_DEBUG_BUF buf;
        ecxx_dbg_buf_init(&buf, line, sizeof(line));
        ecxx_dbg_buf_text(&buf, "* ");
        ecxx_dbg_buf_value(&buf, &mdata[i]);
        ecxx_dbg_buf_text(&buf, "\r\n");
        ecxx_dbg_emit(line, buf.len);
    }
}

/* ---------- 暂停 / 检查 ---------- */

static int ecxx_dbg_ascii_equal_i(const char* left, const char* right) {
    if (left == 0 || right == 0) return left == right;
    while (*left != 0 && *right != 0) {
        char a = *left++;
        char b = *right++;
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return *left == 0 && *right == 0;
}

static int ecxx_dbg_pause_wait(void) {
    char value[16];
    DWORD length = GetEnvironmentVariableA("ECXX_DEBUG_PAUSE", value,
                                           sizeof(value));
    return length != 0 && length < sizeof(value) &&
           ecxx_dbg_ascii_equal_i(value, "wait");
}

static void ecxx_dbg_wait_stdin_once(void) {
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    char byte = 0;
    DWORD read = 0;
    if (input == 0 || input == INVALID_HANDLE_VALUE) return;
    (void)ReadFile(input, &byte, 1, &read, 0);
}

/* 暂停/检查共用的断点策略：消息已输出后调用。
   有调试器 → DebugBreak 保持断点语义；否则不阻塞（仅可选等待一次输入）。 */
static void ecxx_dbg_pause_action(void) {
    if (IsDebuggerPresent()) {
        DebugBreak();
        return;
    }
    {
        /* GBK "无调试器，已继续" */
        static const char kContinue[] =
            "\xCE\xDE\xB5\xF7\xCA\xD4\xC6\xF7\xA3\xAC\xD2\xD1\xBC\xCC\xD0\xF8"
            "\r\n";
        ecxx_dbg_emit(kContinue, sizeof(kContinue) - 1);
    }
    if (ecxx_dbg_pause_wait()) ecxx_dbg_wait_stdin_once();
}

static void ecxx_dbg_emit_message(const char* text) {
    ecxx_dbg_emit(text, ecxx_dbg_strlen(text));
}

/* 查看（ViewObjInf，成员命令）：调试版不弹对话框，输出一行提示。
   实参含隐式接收者 MDATA，本桩只读忽略。 */
void __cdecl ecxx_debug_view(void* pRet, int argc, void* args) {
    (void)pRet;
    (void)argc;
    (void)args;
    /* GBK "查看（调试版已忽略对象信息）" */
    ecxx_dbg_emit_message(
        "* \xB2\xE9\xBF\xB4\xA3\xA8\xB5\xF7\xCA\xD4\xB0\xE6\xD2\xD1\xBA\xF6"
        "\xC2\xD4\xB6\xD4\xCF\xF3\xD0\xC5\xCF\xA2\xA3\xA9\r\n");
}

void __cdecl ecxx_debug_pause(void* pRet, int argc, void* args) {
    (void)pRet;
    (void)argc;
    (void)args;
    /* GBK "程序执行被“暂停”命令所中断" */
    ecxx_dbg_emit_message(
        "* \xB3\xCC\xD0\xF2\xD6\xB4\xD0\xD0\xB1\xBB\xA1\xB0\xD4\xDD\xCD\xA3"
        "\xA1\xB1\xC3\xFC\xC1\xEE\xCB\xF9\xD6\xD0\xB6\xCF *\r\n");
    ecxx_dbg_pause_action();
}

void __cdecl ecxx_debug_assert(void* pRet, int argc, void* args) {
    const ECXX_DEBUG_MDATA* mdata = (const ECXX_DEBUG_MDATA*)args;
    (void)pRet;
    if (argc > 0 && mdata[0].lo != 0) return;
    /* GBK "执行“检查”命令时不能满足检查条件" */
    ecxx_dbg_emit_message(
        "* \xD6\xB4\xD0\xD0\xA1\xB0\xBC\xEC\xB2\xE9\xA1\xB1\xC3\xFC\xC1\xEE"
        "\xCA\xB1\xB2\xBB\xC4\xDC\xC2\xFA\xD7\xE3\xBC\xEC\xB2\xE9\xCC\xF5\xBC"
        "\xFE *\r\n");
    ecxx_dbg_pause_action();
}

/* ---------- 运行错误接管 ---------- */

static unsigned ecxx_dbg_error_exit_code(void) {
    static int initialized = 0;
    static unsigned value = 4;
    if (!initialized) {
        char text[32];
        DWORD length;
        initialized = 1;
        text[0] = 0;
        length = GetEnvironmentVariableA("ECXX_DEBUG_ERROR_EXIT", text,
                                         sizeof(text));
        if (length != 0 && length < sizeof(text)) {
            unsigned parsed = 0;
            unsigned i = 0;
            int any = 0;
            while (text[i] >= '0' && text[i] <= '9') {
                parsed = parsed * 10u + (unsigned)(text[i] - '0');
                any = 1;
                ++i;
            }
            if (any && text[i] == 0) value = parsed;
        }
    }
    return value;
}

/* 调试只读表（program_object 以符号 `_ecxx_debug_table` 发射）：
   u32 count; record* {u32 tag,start,end,loc_offset}; GBK 串。
   loc_offset 相对 record 起点。运行期只在错误回调里查表。 */
extern const unsigned char ecxx_debug_table[];

/* 从错误文本最后一行解析 `tag, offset`。成功返回 1。 */
static int ecxx_dbg_parse_tag_offset(const char* text, unsigned* tag,
                                     unsigned* offset) {
    const char* line;
    const char* p;
    const char* end;
    unsigned value = 0;
    unsigned digits = 0;
    if (text == 0) return 0;
    /* 取最后一条非空行：文本通常以 \r\n 结尾，末尾空行要跳过。 */
    end = text;
    while (*end != 0) ++end;
    while (end > text && (end[-1] == '\r' || end[-1] == '\n' ||
                          end[-1] == ' ' || end[-1] == '\t')) {
        --end;
    }
    line = end;
    while (line > text && line[-1] != '\n') --line;
    p = line;
    while (*p == ' ' || *p == '\t' || *p == '\r') ++p;
    while (*p >= '0' && *p <= '9') {
        value = value * 10u + (unsigned)(*p - '0');
        ++p;
        ++digits;
    }
    if (digits == 0 || *p != ',') return 0;
    *tag = value;
    ++p;
    while (*p == ' ' || *p == '\t') ++p;
    value = 0;
    digits = 0;
    while (*p >= '0' && *p <= '9') {
        value = value * 10u + (unsigned)(*p - '0');
        ++p;
        ++digits;
    }
    if (digits == 0) return 0;
    *offset = value;
    return 1;
}

static const char* ecxx_dbg_lookup_location(const char* text) {
    unsigned tag = 0;
    unsigned offset = 0;
    unsigned count;
    unsigned i;
    const unsigned char* record;
    const char* best = 0;
    if (!ecxx_dbg_parse_tag_offset(text, &tag, &offset)) return 0;
    count = ecxx_dbg_read_u32(ecxx_debug_table);
    record = ecxx_debug_table + 4;
    for (i = 0; i < count; ++i, record += 16) {
        const unsigned record_tag = ecxx_dbg_read_u32(record);
        const unsigned start = ecxx_dbg_read_u32(record + 4);
        const unsigned end = ecxx_dbg_read_u32(record + 8);
        if (record_tag != tag || offset < start || offset >= end) continue;
        /* 表按 (tag, start asc, end desc) 排序：最后一个匹配 = 最内层。 */
        best = (const char*)(record + ecxx_dbg_read_u32(record + 12));
    }
    return best;
}

static void ecxx_dbg_append_location(ECXX_DEBUG_BUF* buf, const char* text) {
    const char* location;
    if (buf == 0) return;
    location = ecxx_dbg_lookup_location(text);
    if (location == 0 || location[0] == 0) return;
    ecxx_dbg_buf_text(buf, "\r\n");
    ecxx_dbg_buf_text(buf, location);
    ecxx_dbg_buf_text(buf, "\r\n");
}

int __stdcall ecxx_debug_error_manager(int code, const char* text) {
    static int in_error = 0;
    char line[ECXX_DEBUG_LINE_CAP];
    ECXX_DEBUG_BUF buf;
    if (in_error) ExitProcess(ecxx_dbg_error_exit_code());
    in_error = 1;
    ecxx_dbg_buf_init(&buf, line, sizeof(line));
    ecxx_dbg_buf_text(&buf, "ecxx-debug: runtime error code=");
    ecxx_dbg_buf_int(&buf, code);
    ecxx_dbg_buf_text(&buf, ": ");
    if (text != 0) ecxx_dbg_buf_text(&buf, text);
    if (buf.len == 0 || line[buf.len - 1] != '\n') {
        ecxx_dbg_buf_text(&buf, "\r\n");
    }
    ecxx_dbg_append_location(&buf, text);
    ecxx_dbg_emit(line, buf.len);
    ExitProcess(ecxx_dbg_error_exit_code());
    return 1;
}

static LONG __stdcall ecxx_debug_exception_filter(EXCEPTION_POINTERS* info) {
    char line[ECXX_DEBUG_LINE_CAP];
    ECXX_DEBUG_BUF buf;
    unsigned code = 0;
    unsigned address = 0;
    ecxx_dbg_buf_init(&buf, line, sizeof(line));
    if (info != 0 && info->ExceptionRecord != 0) {
        code = (unsigned)info->ExceptionRecord->ExceptionCode;
        address = (unsigned)(UINT_PTR)info->ExceptionRecord->ExceptionAddress;
    }
    ecxx_dbg_buf_text(&buf, "ecxx-debug: unhandled exception ");
    ecxx_dbg_buf_hex32(&buf, code);
    ecxx_dbg_buf_text(&buf, " at ");
    ecxx_dbg_buf_hex32(&buf, address);
    ecxx_dbg_buf_text(&buf, "\r\n");
    ecxx_dbg_append_location(&buf, 0);
    ecxx_dbg_emit(line, buf.len);
    ExitProcess(ecxx_dbg_error_exit_code());
    return EXCEPTION_EXECUTE_HANDLER;
}

/* krnln 静态库的 `置错误提示管理` 命令入口（命令 ABI：pRet/argc/args）。 */
extern void __cdecl krnln_fnSetErrorManger(void* pRet, int argc, void* args);

/* 仅 EXE 启动 DBWIN 转发：DLL 的 DllMain/loader-lock 下起线程有风险，
   且 DLL 无独立控制台（复用宿主通道，见 docs/reference）。
   注意不能用 GetModuleHandleA(NULL)：DLL 里它返回宿主 EXE。用
   VirtualQuery 按本函数地址取所属映像的 AllocationBase，再读 PE 头
   （避免 GetModuleHandleExA 等 XP 后 API 在 VC6 导入库中缺失）。 */
void __cdecl ecxx_debug_startup(void);

static int ecxx_dbg_is_dll_module(void) {
    MEMORY_BASIC_INFORMATION info;
    const unsigned char* base;
    unsigned lfanew;
    unsigned short characteristics;
    if (VirtualQuery((const void*)(UINT_PTR)&ecxx_debug_startup, &info,
                     sizeof(info)) == 0) {
        return 0;
    }
    base = (const unsigned char*)info.AllocationBase;
    if (base == 0 || base[0] != 'M' || base[1] != 'Z') return 0;
    lfanew = *(const unsigned*)(base + 0x3C);
    if (lfanew < 0x40) return 0;
    characteristics = *(const unsigned short*)(base + lfanew + 0x16);
    return (characteristics & 0x2000u) != 0; /* IMAGE_FILE_DLL */
}

static ECXX_DBWIN_CONTEXT ecxx_dbg_dbwin_context;

void __cdecl ecxx_debug_startup(void) {
    ECXX_DEBUG_MDATA manager;
    typedef union {
        int(__stdcall* fn)(int, const char*);
        unsigned value;
    } ECXX_DEBUG_MANAGER_PTR;
    ECXX_DEBUG_MANAGER_PTR converted;
    if (!ecxx_dbg_is_dll_module()) {
        /* stdout 无效时静默（窗口 debug 现在是 console 子系统，正常有效）。 */
        (void)ecxx_dbwin_start(&ecxx_dbg_dbwin_context,
                               GetStdHandle(STD_OUTPUT_HANDLE));
    }
    converted.fn = ecxx_debug_error_manager;
    manager.lo = converted.value;
    manager.hi = 0;
    manager.dt = 0x80000006u; /* 子程序指针 */
    (void)krnln_fnSetErrorManger(0, 1, &manager);
    SetUnhandledExceptionFilter(ecxx_debug_exception_filter);
}
