/* 由 ecxx 生成：--epk-dispatch 运行期 EPK 加载/派发桩（G2）。
 *
 * 构建期以 i686 gcc 编译为 32 位 COFF，字节内嵌在 ecxx.exe 中；编译用户
 * 工程时直接写出该 OBJ 并与 app.obj 一起交给 VC2010 link.exe。
 *
 * 运行期模型（docs/reference/epk-dispatch-plan.md §2/§4）：
 *   - 把 EPK 裸 LinkImage 复制到可执行内存；
 *   - help 向量 = krnln_static.lib 的 13 个 _krnl_* helper（第 14 槽未用）；
 *   - 应用 code fixup kind0..3（help/const/var/code 基址）与 export 入口；
 *   - 维护 “EPK 名 → (name@GUID → 入口 VA)” 注册表；
 *   - `__ecxx_epk_dispatch` 查找导出入口，把形参帧整体下移 12B 后尾跳转，
 *     目标方法按 ECL 用户方法 ABI `ret N` 返回原调用方。
 *
 * 约定：不使用 CRT（-ffreestanding/-fno-builtin），仅用 kernel32/user32。
 * 错误路径写 stderr 后 ExitProcess(3)，不静默返回 0。
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define ECXX_EPK_MAX_IMAGES 32
#define ECXX_EPK_MAX_NAME 128
/* 惰性按名加载复用匿名映像时补登记的别名（R18-R4）：匿名 `""` 注册本身
   保持不变，避免后续 `载入(..., )` 的 ECL 语义被改写。 */
#define ECXX_EPK_MAX_ALIASES 4
#define ECXX_EPK_MAX_EXPORTS 65536
#define ECXX_EPK_ERR_CAP 1024
#define ECXX_EPK_MAX_LIBS 32
#define ECXX_EPK_MAX_IMPORTS 4096
#define ECXX_EPK_MAX_PATH 1024

typedef struct {
    const char* key;  /* EPK 内 `name@GUID\0`（GBK） */
    void* entry;      /* 已重定位的入口 VA */
} ECXX_EPK_EXPORT;

/* EPK 库描述串（GBK：短名\rGUID\r主版本\r次版本\r显示名）。 */
typedef struct {
    char short_name[32];
    char guid[40];
    int major;
    int minor;
} ECXX_EPK_LIBDESC;

typedef struct {
    unsigned used;
    char name[ECXX_EPK_MAX_NAME];
    /* R18-R4：惰性文件加载的内容去重指纹（只在 ecxx_epk_lazy_load 使用；
       显式 A+B 双实例必须保留，不能放进 ecxx_apply_image 做全局去重）。 */
    unsigned source_size;
    unsigned source_hash;
    /* C39-3：ECL 惰性派发只复用“同名源文件”的匿名映像（R18 dupmod：
       不同目录但同名 mod.epk 复用；r38 cons_regex：同内容但文件名
       mod3.epk vs ecl_mod3.epk 不复用，各跑一次启动桩）。载入易包数据
       无路径 → 保持内容指纹兜底。 */
    char source_path[ECXX_EPK_MAX_PATH];
    unsigned alias_count;
    char aliases[ECXX_EPK_MAX_ALIASES][ECXX_EPK_MAX_NAME];
    unsigned char* image;
    unsigned size;
    unsigned char* var;
    unsigned var_size;
    void* entry;          /* 启动桩 VA（映像基址 + 头 0x3C 偏移） */
    int startup_done;
    ECXX_EPK_EXPORT* exports;
    unsigned export_count;
    unsigned* table;      /* 开放寻址索引，存 export_index+1，0=空 */
    unsigned table_cap;   /* 2 的幂 */
    /* @reloc1 表 2：外部调用索引操作数的 code 偏移（delta>0 时改写）。 */
    const unsigned* reloc2;
    unsigned reloc2_count;
    /* @reloc1 表 3：MCallLibCmd `mov eax,<库下标>` 立即数偏移。载入时
       已按进程级运行期库下标改写；reloc3_count>0 表示 lib 参数走全局下标。 */
    const unsigned* reloc3;
    unsigned reloc3_count;
    /* G3：库描述表与导入表。 */
    ECXX_EPK_LIBDESC* libs;
    unsigned lib_count;
    unsigned* lib_ids;    /* 进程级库注册下标；0xFFFFFFFF=未加载 */
    unsigned import_count;
    const char** import_dll;   /* 指向 const 数据内的 GBK 串 */
    const char** import_func;
    void** import_ptrs;        /* 惰性解析缓存 */
    unsigned char* import_state; /* 0=未解析 1=成功 2=失败 */
} ECXX_EPK_IMAGE;

static ECXX_EPK_IMAGE g_images[ECXX_EPK_MAX_IMAGES];
static unsigned g_image_count;
static char g_last_error[ECXX_EPK_ERR_CAP];

/* 当前派发/启动中的 EPK 映像（help+0x04/0x08 解析用）。 */
static ECXX_EPK_IMAGE* g_current_image;

/* krnln 运行期命令表（由 ecxx 编译 --epk-dispatch 消费者时生成）。 */
extern unsigned __ecxx_krnln_cmd_table[];
extern unsigned __ecxx_krnln_cmd_count;
extern unsigned __ecxx_krnln_major;
extern unsigned __ecxx_krnln_minor;
extern const char __ecxx_krnln_guid[];
/* 1 = `--debug-build`：派发错误走 stderr/ODS 通道，不弹消息框。 */
extern unsigned __ecxx_epk_debug_build;

/* LIB_INFO 的 32 位紧凑布局（与 dynamic_runtime_stub.c 一致）。 */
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
} ECXX_EPK_LIB_INFO;

typedef struct {
    unsigned used;
    char short_name[32];
    char guid[40];
    int major;
    int minor;
    HMODULE module;
    ECXX_EPK_LIB_INFO* info;
} ECXX_EPK_LIB;

static ECXX_EPK_LIB g_libs[ECXX_EPK_MAX_LIBS];
static unsigned g_lib_count;

/* krnln_static.lib 的 13 个 M* helper（ehelpfn 顺序）。EPK 方法码的
 * `FF 25 [help+off]` thunk 由 fixup kind0 指向本向量。第 14 槽静态库
 * 无对应符号，保持 0（若 EPK 用到会崩溃，属已知缺口）。 */
extern void krnl_MReportError(void);
extern void krnl_MCallDllCmd(void);
extern void krnl_MCallLibCmd(void);
extern void krnl_MCallKrnlLibCmd(void);
extern void krnl_MReadProperty(void);
extern void krnl_MWriteProperty(void);
/* 与静态 krnln 的堆同一分配器：库 notify 2024/2025/2026 必须走这三个
   helper，EPK 方法内的 MFree（help+0x20）才能正确释放库返回的文本/块。 */
extern void* __cdecl krnl_MMalloc(unsigned int size);
extern void* __cdecl krnl_MRealloc(void* pointer, unsigned int size);
extern void __cdecl krnl_MFree(void* pointer);
extern void krnl_MExitProcess(void);
extern void krnl_MMessageLoop(void);
extern void krnl_MLoadBeginWin(void);
extern void krnl_MOtherHelp(void);

/* C39-3（方案 A）：`取对象类型`（GetObjectType）EPK 上下文包装的依赖。
   静态实现 cdecl：`int fn(void* ret, int argc, void* argv)`，dt 位于
   `((unsigned*)argv)[2]`（argv+8）。返回文本用 krnl_MMalloc 克隆（与
   CloneTextData 同一分配器/所有权；C++ 装饰符号在 COFF 汇编里无法直接
   用 asm label 引用，故等价手写）。 */
extern int __cdecl krnln_fnGetObjectType(void* ret, int argc, void* argv);

/* G3：help+0x04/0x0c 需要把 EPK 的 ABI 索引解析成静态 helper 期望的
   函数地址（0x08 直接解析为 arm 描述表下标的库函数地址）。 */
__attribute__((naked)) void ecxx_help_0x04(void);
__attribute__((naked)) void ecxx_help_0x08(void);
__attribute__((naked)) void ecxx_help_0x0c(void);
__attribute__((naked)) void ecxx_help_0x20(void);
/* R17-5b：help+0x28（MMessageLoop）包装；启动桩执行期间跳过（见实现）。 */
static void __cdecl ecxx_help_0x28(void);
void __cdecl ecxx_epk_trace_ptr(unsigned slot, unsigned pointer);

/* ---------- EPK 指针所有权 ---------- */

/* 无 CRT 基础工具定义在下方（按文件原顺序），这里先声明。 */
static unsigned ecxx_strlen(const char* text);
static unsigned ecxx_read_u32(const unsigned char* data);
static void ecxx_write_u32(unsigned char* data, unsigned value);
static void ecxx_mem_copy(unsigned char* dest, const unsigned char* src,
                          unsigned count);

/* 返回 1 表示 pointer 是宿主可释放的堆块（不在任何已加载 EPK 的
   映像/var 段内；NULL 也算可安全交给 MFree）；返回 0 表示它是 EPK
   常驻指针（const/var 内数据），宿主不得释放。 */
int __cdecl ecxx_epk_pointer_owned(void* pointer) {
    const unsigned value = (unsigned)(UINT_PTR)pointer;
    unsigned i;
    if (pointer == 0) return 1; /* NULL 交给 MFree 是安全的空操作 */
    for (i = 0; i < g_image_count; ++i) {
        const ECXX_EPK_IMAGE* image = &g_images[i];
        unsigned base;
        if (!image->used || image->image == 0) continue;
        base = (unsigned)(UINT_PTR)image->image;
        if (value >= base && value - base < image->size) return 0;
        if (image->var != 0) {
            const unsigned var_base = (unsigned)(UINT_PTR)image->var;
            if (value >= var_base && value - var_base < image->var_size) {
                return 0;
            }
        }
    }
    return 1;
}

/* R17-6：进程堆所有权门控。DLL 可以把文本数组元素槽改成自己的静态串/
   外部内存；ECL 的 HeapFree 对非本堆指针失败但不崩溃，本桩的 MFree 也
   必须同样安全。HeapValidate 只对当前进程堆的有效块返回非 0（已释放、
   栈/映像常量、外部堆都返回 0），失败即跳过 MFree。
   与 COFF 的 `_ecxx_safe_text_free`（HeapValidate(GetProcessHeap(),0,p)）
   语义一致；代价是每次释放多一次校验，只在真正释放的路径上付出。
   （消费者 exe 恒链接 profile.system_libs 的 kernel32.lib，导入已具备。） */
static int ecxx_epk_heap_owned(void* pointer) {
    if (pointer == 0) return 0;
    return HeapValidate(GetProcessHeap(), 0, pointer) != 0;
}

/* 释放指针：EPK 常驻指针跳过，宿主堆块走静态 krnln MFree。
   即使调用方还没改用本入口，help+0x20 与消费端 release 都可安全共用。
   R17-6：`ecxx_epk_mfree`（help+0x20 目标）经由本函数复用同一门控。 */
void __cdecl ecxx_epk_free(void* pointer) {
    if (pointer == 0) return;
    if (!ecxx_epk_pointer_owned(pointer)) return;
    if (!ecxx_epk_heap_owned(pointer)) return;
    krnl_MFree(pointer);
}

/* 文本返回值所有权：EPK 方法返回 const 文本（映像内）时深拷贝到宿主堆，
   堆块原样返回。结果总可交给 ecxx_epk_free/_krnl_MFree。 */
void* __cdecl ecxx_epk_own_text(void* pointer) {
    unsigned length;
    char* copy;
    if (pointer == 0 || ecxx_epk_pointer_owned(pointer)) return pointer;
    length = ecxx_strlen((const char*)pointer) + 1;
    copy = (char*)krnl_MMalloc(length);
    if (copy == 0) return pointer; /* 分配失败：退回借用（释放入口仍有守卫） */
    ecxx_mem_copy((unsigned char*)copy, (const unsigned char*)pointer,
                  length);
    return copy;
}

/* 字节集返回值所有权：块布局 [u32 ref][u32 size][data...]。 */
void* __cdecl ecxx_epk_own_bin(void* pointer) {
    unsigned size;
    unsigned char* copy;
    if (pointer == 0 || ecxx_epk_pointer_owned(pointer)) return pointer;
    size = ecxx_read_u32((const unsigned char*)pointer + 4);
    if (size > 0x7FFFFFFFu) return pointer; /* 非法头：退回借用 */
    copy = (unsigned char*)krnl_MMalloc(8 + size);
    if (copy == 0) return pointer;
    ecxx_write_u32(copy, 1);
    ecxx_write_u32(copy + 4, size);
    ecxx_mem_copy(copy + 8, (const unsigned char*)pointer + 8, size);
    return copy;
}

/* MFree：EPK 方法可能把映像内常量（文本/块）当普通堆指针释放。
   ECL 宿主通过 theApp 的“常量指针”区间识别并跳过；本桩没有该区间，
   改用已加载 EPK 映像范围判断（映像/var 地址一律不释放）。 */
void __cdecl ecxx_epk_mfree(void* pointer);
__attribute__((naked)) void ecxx_help_0x20(void) {
    __asm__ __volatile__(
        "pushl 4(%esp)\n\t"
        "calll _ecxx_epk_mfree\n\t"
        "addl $4, %esp\n\t"
        "ret\n\t");
}

static void* const g_help[14] = {
    (void*)&krnl_MReportError,   (void*)&ecxx_help_0x04,
    (void*)&ecxx_help_0x08,      (void*)&ecxx_help_0x0c,
    (void*)&krnl_MReadProperty,  (void*)&krnl_MWriteProperty,
    (void*)&krnl_MMalloc,        (void*)&krnl_MRealloc,
    (void*)&ecxx_help_0x20,      (void*)&krnl_MExitProcess,
    /* R17-5b：启动桩自带一次 MMessageLoop，宿主在窗口创建事件里同步
       调用启动入口时会与宿主消息循环互相阻塞（主窗口永不显示）。该槽
       改为包装：仅启动桩执行期间跳过，其余调用保持原语义。 */
    (void*)&ecxx_help_0x28,      (void*)&krnl_MLoadBeginWin,
    (void*)&krnl_MOtherHelp,     0,
};

/* ---------- 无 CRT 的基础工具 ---------- */

static unsigned ecxx_strlen(const char* text) {
    unsigned length = 0;
    if (text == 0) return 0;
    while (text[length] != 0) ++length;
    return length;
}

static int ecxx_streq(const char* left, const char* right) {
    unsigned i = 0;
    if (left == 0 || right == 0) return left == right;
    while (left[i] != 0 && right[i] != 0) {
        if (left[i] != right[i]) return 0;
        ++i;
    }
    return left[i] == right[i];
}

/* ASCII 大小写不敏感比较（EPK 注册名；ECL `c8_case`/`C8_CASE` 等价）。
   导出键必须用上面的精确比较，不能共用。 */
static int ecxx_streq_i(const char* left, const char* right) {
    unsigned i = 0;
    if (left == 0 || right == 0) return left == right;
    for (;;) {
        unsigned char a = (unsigned char)left[i];
        unsigned char b = (unsigned char)right[i];
        if (a >= 'A' && a <= 'Z') a = (unsigned char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (unsigned char)(b - 'A' + 'a');
        if (a != b) return 0;
        if (a == 0) return 1;
        ++i;
    }
}

static void ecxx_copy_string(char* out, unsigned cap, const char* text) {
    unsigned i = 0;
    if (cap == 0) return;
    if (text != 0) {
        while (text[i] != 0 && i + 1 < cap) {
            out[i] = text[i];
            ++i;
        }
    }
    out[i] = 0;
}

static unsigned ecxx_hash(const char* text) {
    unsigned value = 2166136261u; /* FNV-1a 32 */
    while (text != 0 && *text != 0) {
        value ^= (unsigned char)*text++;
        value *= 16777619u;
    }
    return value;
}

/* R18-R4：EPK 字节内容指纹（FNV-1a 32）。惰性加载复用匿名映像时按
   `(source_size, source_hash)` 配对；显式名字加载不走该去重。 */
static unsigned ecxx_content_hash(const unsigned char* data, unsigned size) {
    unsigned value = 2166136261u;
    unsigned i;
    for (i = 0; i < size; ++i) {
        value ^= data[i];
        value *= 16777619u;
    }
    return value;
}

static unsigned ecxx_read_u32(const unsigned char* data) {
    return (unsigned)data[0] | ((unsigned)data[1] << 8) |
           ((unsigned)data[2] << 16) | ((unsigned)data[3] << 24);
}

static void ecxx_write_u32(unsigned char* data, unsigned value) {
    data[0] = (unsigned char)value;
    data[1] = (unsigned char)(value >> 8);
    data[2] = (unsigned char)(value >> 16);
    data[3] = (unsigned char)(value >> 24);
}

static void ecxx_mem_copy(unsigned char* dest, const unsigned char* src,
                          unsigned count) {
    unsigned i;
    for (i = 0; i < count; ++i) dest[i] = src[i];
}

static void ecxx_error_reset(void) { g_last_error[0] = 0; }

static void ecxx_error_append(const char* text) {
    unsigned length = ecxx_strlen(g_last_error);
    unsigned i = 0;
    while (text != 0 && text[i] != 0 && length + 1 < ECXX_EPK_ERR_CAP) {
        g_last_error[length++] = text[i++];
    }
    g_last_error[length] = 0;
}

static void ecxx_error_append_hex(unsigned value) {
    static const char digits[] = "0123456789ABCDEF";
    char text[11];
    int i;
    text[0] = '0';
    text[1] = 'x';
    for (i = 0; i < 8; ++i) {
        text[2 + i] = digits[(value >> ((7 - i) * 4)) & 0xFu];
    }
    text[10] = 0;
    ecxx_error_append(text);
}

static void ecxx_write_stderr(const char* text) {
    HANDLE handle = GetStdHandle(STD_ERROR_HANDLE);
    DWORD written = 0;
    unsigned length = ecxx_strlen(text);
    if (handle == INVALID_HANDLE_VALUE || handle == 0 || length == 0) return;
    (void)WriteFile(handle, text, length, &written, 0);
}

/* ---------- 运行期错误报告（ECL 对齐） ----------
 * 普通编译：ECL 首次派发失败时弹 `错误` 消息框（MB_ICONERROR），点确定后
 * ExitProcess(-1)；`--debug-build` 不弹窗，保持 stderr + ExitProcess(3)。
 * 弹窗正文按 ECL 观测量逐字节构造（GBK）：g_last_error 为 UTF-8，这里只
 * 转换错误信息片段；固定前后缀直接用 GBK 字节，避免运行时编码漂移。 */
extern int __cdecl _flushall(void);

static void ecxx_flush_stdout(void) {
    /* 应用 stdout 由 msvcrt 缓冲；ExitProcess 不经过 CRT 退出流程，
       必须先 flush，否则错配前已打印的行（如 LOAD=真）会丢失。 */
    (void)_flushall();
}

static void ecxx_utf8_to_gbk(const char* text, char* out, unsigned cap) {
    static wchar_t wide[2048];
    int wide_len;
    int bytes;
    if (cap == 0) return;
    out[0] = 0;
    if (text == 0) return;
    wide_len = MultiByteToWideChar(CP_UTF8, 0, text, -1, wide,
                                   (int)(sizeof(wide) / sizeof(wide[0])));
    if (wide_len <= 0) {
        ecxx_copy_string(out, cap, text);
        return;
    }
    bytes = WideCharToMultiByte(CP_ACP, 0, wide, -1, out, (int)cap, 0, 0);
    if (bytes <= 0) ecxx_copy_string(out, cap, text);
}

static void ecxx_show_error_dialog(void) {
    /* GBK：运行时出错!\r\n\r\n错误信息： */
    static const char prefix[] =
        "\xD4\xCB\xD0\xD0\xCA\xB1\xB3\xF6\xB4\xED\x21"
        "\x0D\x0A\x0D\x0A"
        "\xB4\xED\xCE\xF3\xD0\xC5\xCF\xA2\xA3\xBA";
    /* GBK：错误 */
    static const char title[] = "\xB4\xED\xCE\xF3";
    static char text[2048];
    char detail[ECXX_EPK_ERR_CAP];
    unsigned pos = 0;
    unsigned i;
    ecxx_utf8_to_gbk(g_last_error, detail, sizeof(detail));
    for (i = 0; prefix[i] != 0 && pos + 1 < sizeof(text); ++i) {
        text[pos++] = prefix[i];
    }
    for (i = 0; detail[i] != 0 && pos + 1 < sizeof(text); ++i) {
        text[pos++] = detail[i];
    }
    /* ASCII：\r\n\r\n0, 0\r\n */
    {
        static const char suffix[] = "\x0D\x0A\x0D\x0A" "0, 0" "\x0D\x0A";
        for (i = 0; suffix[i] != 0 && pos + 1 < sizeof(text); ++i) {
            text[pos++] = suffix[i];
        }
    }
    text[pos] = 0;
    (void)MessageBoxA(0, text, title, 0x10u /* MB_ICONERROR | MB_OK */);
}

static void ecxx_report_and_exit(void) {
    if (__ecxx_epk_debug_build != 0) {
        ecxx_flush_stdout();
        ecxx_write_stderr("ecxx: EPK 派发错误: ");
        ecxx_write_stderr(g_last_error);
        ecxx_write_stderr("\n");
        ExitProcess(3);
    }
    ecxx_flush_stdout();
    ecxx_show_error_dialog();
    ExitProcess((unsigned)-1);
}

/* 诊断：ECXX_EPK_TRACE=1 时输出派发/命令解析轨迹（默认关闭）。 */
static int ecxx_epk_trace_on(void) {
    static int cached = -1;
    if (cached < 0) {
        char value[8];
        DWORD n = GetEnvironmentVariableA("ECXX_EPK_TRACE", value,
                                          sizeof(value));
        cached = (n != 0 && value[0] != '0') ? 1 : 0;
    }
    return cached;
}

static void ecxx_epk_trace(const char* text) {
    if (!ecxx_epk_trace_on()) return;
    ecxx_write_stderr("ECXX_EPK_TRACE: ");
    ecxx_write_stderr(text);
    ecxx_write_stderr("\n");
}

static void ecxx_epk_trace_hex(const char* label, unsigned value);

void __cdecl ecxx_epk_trace_ptr(unsigned slot, unsigned pointer) {
    ecxx_epk_trace_hex("help_slot", slot);
    ecxx_epk_trace_hex("free_ptr", pointer);
}

void __cdecl ecxx_epk_mfree(void* pointer) {
    ecxx_epk_trace_ptr(0x20u, (unsigned)(UINT_PTR)pointer);
    ecxx_epk_free(pointer);
}

static void ecxx_epk_trace_hex(const char* label, unsigned value) {
    char line[96];
    unsigned length;
    if (!ecxx_epk_trace_on()) return;
    ecxx_copy_string(line, sizeof(line), "ECXX_EPK_TRACE: ");
    length = ecxx_strlen(line);
    ecxx_copy_string(line + length, sizeof(line) - length, label);
    length = ecxx_strlen(line);
    ecxx_copy_string(line + length, sizeof(line) - length, "=0x");
    length = ecxx_strlen(line);
    {
        static const char digits[] = "0123456789ABCDEF";
        int i;
        if (length + 11 < sizeof(line)) {
            for (i = 0; i < 8; ++i) {
                line[length++] = digits[(value >> ((7 - i) * 4)) & 0xFu];
            }
            line[length] = 0;
        }
    }
    ecxx_write_stderr(line);
    ecxx_write_stderr("\n");
}

static void ecxx_epk_trace_string(const char* label, const char* value) {
    char line[512];
    unsigned length;
    if (!ecxx_epk_trace_on()) return;
    ecxx_copy_string(line, sizeof(line), "ECXX_EPK_TRACE: ");
    length = ecxx_strlen(line);
    ecxx_copy_string(line + length, sizeof(line) - length, label);
    length = ecxx_strlen(line);
    ecxx_copy_string(line + length, sizeof(line) - length, "=");
    length = ecxx_strlen(line);
    ecxx_copy_string(line + length, sizeof(line) - length, value);
    ecxx_write_stderr(line);
    ecxx_write_stderr("\n");
}

static void ecxx_error_append_uint(unsigned value) {
    char digits[16];
    unsigned n = 0;
    if (value == 0) {
        ecxx_error_append("0");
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
        ecxx_error_append(one);
    }
}

static int ecxx_ascii_equal_i(const char* left, const char* right) {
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

/* ---------- 宿主 notify（文本/字节集分配与释放） ---------- */

static char g_notify_exe[ECXX_EPK_MAX_PATH];
static char g_notify_dir[ECXX_EPK_MAX_PATH];
static char g_notify_cmdline[8192];
static int g_notify_ready;

static void ecxx_notify_init(void) {
    DWORD n;
    unsigned i;
    if (g_notify_ready) return;
    n = GetModuleFileNameA(0, g_notify_exe, ECXX_EPK_MAX_PATH - 1);
    if (n == 0 || n >= ECXX_EPK_MAX_PATH - 1) {
        g_notify_exe[0] = 0;
        n = 0;
    }
    g_notify_exe[n] = 0;
    if (n != 0) {
        for (i = n; i != 0; --i) {
            if (g_notify_exe[i - 1] == '\\' || g_notify_exe[i - 1] == '/') {
                ecxx_copy_string(g_notify_dir, sizeof(g_notify_dir),
                                 g_notify_exe);
                g_notify_dir[i - 1] = 0;
                break;
            }
        }
    }
    {
        const char* command_line = GetCommandLineA();
        if (command_line != 0) {
            ecxx_copy_string(g_notify_cmdline, sizeof(g_notify_cmdline),
                             command_line);
        }
    }
    g_notify_ready = 1;
}

static int __stdcall ecxx_host_notify(int msg, DWORD p1, DWORD p2) {
    switch (msg) {
    case 2024:
        return (int)(INT_PTR)krnl_MMalloc(p1 ? (unsigned)p1 : 1u);
    case 2025:
        krnl_MFree((void*)(UINT_PTR)p1);
        return 0;
    case 2026:
        return (int)(INT_PTR)krnl_MRealloc((void*)(UINT_PTR)p1,
                                           p2 ? (unsigned)p2 : 1u);
    case 2002:
        ecxx_notify_init();
        return (int)(INT_PTR)g_notify_cmdline;
    case 2003:
        ecxx_notify_init();
        return (int)(INT_PTR)g_notify_dir;
    case 2004:
        ecxx_notify_init();
        return (int)(INT_PTR)g_notify_exe;
    case 2030:
        return 3;  /* Release */
    case 2027:
    case 2028:
        return 0;
    default:
        return -1;
    }
}

/* ---------- 支持库定位/加载 ---------- */

static int ecxx_epk_exe_dir(char* out, unsigned cap) {
    DWORD n = GetModuleFileNameA(0, out, cap - 1);
    if (n == 0 || n >= cap - 1) {
        ecxx_copy_string(out, cap, ".");
        return 0;
    }
    out[n] = 0;
    while (n != 0) {
        --n;
        if (out[n] == '\\' || out[n] == '/') {
            out[n] = 0;
            return n != 0;
        }
    }
    ecxx_copy_string(out, cap, ".");
    return 0;
}

static void ecxx_epk_join(char* out, unsigned cap, const char* dir,
                          const char* name) {
    unsigned pos = 0;
    unsigned i;
    for (i = 0; dir != 0 && dir[i] != 0 && pos + 1 < cap; ++i) {
        out[pos++] = dir[i];
    }
    if (pos != 0 && out[pos - 1] != '\\' && out[pos - 1] != '/') {
        if (pos + 1 < cap) out[pos++] = '\\';
    }
    for (i = 0; name != 0 && name[i] != 0 && pos + 1 < cap; ++i) {
        out[pos++] = name[i];
    }
    out[pos] = 0;
}

static int ecxx_epk_install_dir(char* out, unsigned cap) {
    HKEY key;
    DWORD type = 0;
    DWORD size = cap;
    out[0] = 0;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\FlySky\\E\\Install", 0,
                      KEY_READ, &key) != ERROR_SUCCESS) {
        return 0;
    }
    if (RegQueryValueExA(key, "Path", 0, &type, (LPBYTE)out, &size) !=
            ERROR_SUCCESS ||
        type != REG_SZ) {
        RegCloseKey(key);
        out[0] = 0;
        return 0;
    }
    RegCloseKey(key);
    out[cap - 1] = 0;
    return out[0] != 0;
}

/* 尝试一个候选 DLL/库文件：加载、GetNewInf、校验 GUID/版本。
    成功返回 HMODULE 并填 info；失败返回 0 并在 error 中留下原因。 */
typedef ECXX_EPK_LIB_INFO* (__stdcall* ECXX_EPK_GETNEWINF)(void);

static HMODULE ecxx_epk_open_library_file(const char* path,
                                          const ECXX_EPK_LIBDESC* desc,
                                          ECXX_EPK_LIB_INFO** out_info,
                                          char* error, unsigned cap) {
    HMODULE module;
    ECXX_EPK_GETNEWINF get_new_inf;
    ECXX_EPK_LIB_INFO* info;
    error[0] = 0;
    module = LoadLibraryExA(path, 0, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (module == 0) {
        ecxx_copy_string(error, cap, "LoadLibraryEx 失败");
        return 0;
    }
    get_new_inf = (ECXX_EPK_GETNEWINF)(void*)GetProcAddress(module,
                                                            "GetNewInf");
    if (get_new_inf == 0) {
        ecxx_copy_string(error, cap, "缺少 GetNewInf 导出");
        FreeLibrary(module);
        return 0;
    }
    info = get_new_inf();
    if (info == 0) {
        ecxx_copy_string(error, cap, "GetNewInf 返回空指针");
        FreeLibrary(module);
        return 0;
    }
    if (info->format != 20000101u) {
        ecxx_copy_string(error, cap, "LIB_INFO format 不符");
        FreeLibrary(module);
        return 0;
    }
    if (!ecxx_ascii_equal_i(info->guid, desc->guid)) {
        ecxx_copy_string(error, cap, "GUID 不符");
        FreeLibrary(module);
        return 0;
    }
    /* ECL 1.2.5.7 实测（docs/reference/r38-epk-cross-package-types.md
       §3.3）：描述串主/次版本被篡改仍正常加载并输出类型，类型取自
       GetNewInf 的 LIB_INFO；只有 GUID 不符才是硬错误。这里保留
       desc->major/minor 的解析（登记/诊断用），版本不参与拒绝。 */
    if (info->pfn_notify != 0) {
        (void)info->pfn_notify(1, (DWORD)(DWORD_PTR)ecxx_host_notify, 0);
    }
    *out_info = info;
    return module;
}

static int ecxx_epk_open_library(const ECXX_EPK_LIBDESC* desc,
                                 ECXX_EPK_LIB* lib) {
    char dir[ECXX_EPK_MAX_PATH];
    char candidate[ECXX_EPK_MAX_PATH + 64];
    char file_name[64];
    char error[128];
    char last_error[256];
    unsigned i;
    unsigned ext;
    HMODULE module;
    ECXX_EPK_LIB_INFO* info = 0;
    last_error[0] = 0;

    /* 候选顺序：exe 目录 → ECXX_LIB_DIR → 安装目录/安装目录\lib →
       当前目录。每个目录先 .fne 后 .fnr。 */
    for (i = 0; i < 5; ++i) {
        int have_dir = 0;
        if (i == 0) {
            have_dir = ecxx_epk_exe_dir(dir, sizeof(dir));
            if (!have_dir) ecxx_copy_string(dir, sizeof(dir), ".");
        } else if (i == 1) {
            DWORD n = GetEnvironmentVariableA("ECXX_LIB_DIR", dir,
                                              sizeof(dir));
            have_dir = n != 0 && n < sizeof(dir);
        } else if (i == 2) {
            have_dir = ecxx_epk_install_dir(dir, sizeof(dir));
        } else if (i == 3) {
            char base[ECXX_EPK_MAX_PATH];
            if (ecxx_epk_install_dir(base, sizeof(base))) {
                ecxx_epk_join(dir, sizeof(dir), base, "lib");
                have_dir = 1;
            }
        } else {
            ecxx_copy_string(dir, sizeof(dir), ".");
            have_dir = 1;
        }
        if (!have_dir) continue;

        for (ext = 0; ext < 2; ++ext) {
            unsigned k = 0;
            for (k = 0; desc->short_name[k] != 0 && k + 1 < sizeof(file_name);
                 ++k) {
                file_name[k] = desc->short_name[k];
            }
            file_name[k++] = '.';
            file_name[k++] = 'f';
            file_name[k++] = ext == 0 ? 'n' : 'n';
            file_name[k++] = ext == 0 ? 'e' : 'r';
            file_name[k] = 0;
            ecxx_epk_join(candidate, sizeof(candidate), dir, file_name);
            module = ecxx_epk_open_library_file(candidate, desc, &info, error,
                                               sizeof(error));
            if (module != 0) {
                lib->module = module;
                lib->info = info;
                return 1;
            }
            ecxx_copy_string(last_error, sizeof(last_error), candidate);
            ecxx_copy_string(last_error + ecxx_strlen(last_error),
                             sizeof(last_error) - ecxx_strlen(last_error),
                             ": ");
            ecxx_copy_string(last_error + ecxx_strlen(last_error),
                             sizeof(last_error) - ecxx_strlen(last_error),
                             error);
        }
    }
    ecxx_error_append("支持库 \"");
    ecxx_error_append(desc->short_name);
    ecxx_error_append("\" 未找到或校验失败（");
    ecxx_error_append(last_error[0] != 0 ? last_error : "无候选文件");
    ecxx_error_append("）");
    return 0;
}

static unsigned ecxx_epk_find_lib(const ECXX_EPK_LIBDESC* desc) {
    unsigned i;
    for (i = 0; i < g_lib_count; ++i) {
        if (g_libs[i].used &&
            ecxx_ascii_equal_i(g_libs[i].short_name, desc->short_name) &&
            ecxx_ascii_equal_i(g_libs[i].guid, desc->guid) &&
            g_libs[i].major == desc->major &&
            g_libs[i].minor == desc->minor) {
            return i;
        }
    }
    return 0xFFFFFFFFu;
}

static unsigned ecxx_epk_register_lib(ECXX_EPK_IMAGE* image,
                                      unsigned lib_index) {
    const ECXX_EPK_LIBDESC* desc;
    ECXX_EPK_LIB* lib;
    unsigned found;
    if (image == 0 || lib_index >= image->lib_count) return 0xFFFFFFFFu;
    if (image->lib_ids[lib_index] != 0xFFFFFFFFu) {
        return image->lib_ids[lib_index];
    }
    desc = &image->libs[lib_index];
    found = ecxx_epk_find_lib(desc);
    if (found == 0xFFFFFFFFu) {
        if (g_lib_count >= ECXX_EPK_MAX_LIBS) {
            ecxx_error_append("已加载支持库数量超过上限");
            return 0xFFFFFFFFu;
        }
        lib = &g_libs[g_lib_count];
        ecxx_copy_string(lib->short_name, sizeof(lib->short_name),
                         desc->short_name);
        ecxx_copy_string(lib->guid, sizeof(lib->guid), desc->guid);
        lib->major = desc->major;
        lib->minor = desc->minor;
        lib->module = 0;
        lib->info = 0;
        lib->used = 1;
        /* krnln 始终走静态命令表，不加载 krnln.fne；这里只登记运行期
           下标占位（表 3 改写可能需要）。 */
        if (!ecxx_ascii_equal_i(desc->short_name, "krnln") &&
            !ecxx_epk_open_library(desc, lib)) {
            lib->used = 0;
            return 0xFFFFFFFFu;
        }
        found = g_lib_count;
        ++g_lib_count;
        ecxx_epk_trace_string("lib_register", g_libs[found].short_name);
    }
    image->lib_ids[lib_index] = found;
    return found;
}

/* ---------- C39-3：取对象类型（GetObjectType）上下文包装 ---------- */

/* ECL 的 dt 高 16 位是“当前 EPK 的模块局部库序号”。本包装在派发/启动
   上下文（g_current_image 非空）按该映像的库描述表注册并解析：
     high <= 1 或没有 EPK 上下文 → 回退静态 `_krnln_fnGetObjectType`
       （消费者 typeinfos；`--epk-dispatch` 下已做全类型名字注册）；
     high > image->lib_count → 空文本；
     否则 global = ecxx_epk_register_lib(image, high-1)（LoadLibrary+
       GetNewInf+GUID/版本校验），从 LIB_INFO->types[(low-1)] 的 +0 取
       名字；types 为空时回退 pfn_notify(8, low-1, 0)。
   返回文本用 CloneTextData 克隆，所有权与静态实现完全一致。 */
static char* ecxx_epk_clone_text(const char* text) {
    unsigned len = 0;
    unsigned i;
    char* out;
    if (text != 0) {
        while (text[len] != 0) ++len;
    }
    out = (char*)krnl_MMalloc(len + 1u);
    if (out == 0) return 0;
    for (i = 0; i < len; ++i) out[i] = text[i];
    out[len] = 0;
    return out;
}

int __cdecl ecxx_epk_get_object_type(void* ret, int argc, void* argv) {
    unsigned dt = 0;
    unsigned high;
    ECXX_EPK_IMAGE* image;
    const char* name = 0;

    if (argv != 0) dt = ((unsigned*)argv)[2];
    high = dt >> 16;
    image = g_current_image;
    ecxx_epk_trace_hex("get_object_type_dt", dt);
    if (high <= 1 || image == 0) {
        int result;
        ecxx_epk_trace("get_object_type_fallback");
        result = krnln_fnGetObjectType(ret, argc, argv);
        ecxx_epk_trace("get_object_type_fallback_done");
        return result;
    }
    if (image->lib_count != 0 && high - 1 < image->lib_count) {
        unsigned global = ecxx_epk_register_lib(image, high - 1);
        if (global != 0xFFFFFFFFu) {
            ECXX_EPK_LIB_INFO* info = g_libs[global].info;
            unsigned low = dt & 0xFFFFu;
            if (info != 0 && low != 0) {
                if ((int)low <= info->type_count && info->types != 0) {
                    const unsigned char* entry =
                        (const unsigned char*)info->types +
                        (low - 1) * 56u;
                    name = *(const char**)entry;
                } else if (info->pfn_notify != 0) {
                    const unsigned char* entry =
                        (const unsigned char*)(UINT_PTR)info->pfn_notify(
                            8, (DWORD)(low - 1), 0);
                    if (entry != 0) name = *(const char**)entry;
                }
            }
        }
    }
    if (ret != 0) *(void**)ret = ecxx_epk_clone_text(name);
    return 0;
}

/* ---------- help wrapper 解析函数 ---------- */

void __cdecl ecxx_epk_report_not_found(void);

void* ecxx_epk_krnln_cmd(unsigned byte_offset) {
    unsigned index;
    unsigned fn;
    if ((byte_offset & 3u) != 0) {
        ecxx_error_reset();
        ecxx_error_append("MCallKrnlLibCmd 索引未按 4 字节对齐: ");
        ecxx_error_append_hex(byte_offset);
        return 0;
    }
    index = byte_offset >> 2;
    if (index >= __ecxx_krnln_cmd_count) {
        ecxx_error_reset();
        ecxx_error_append("核心库命令下标越界: ");
        ecxx_error_append_uint(index);
        ecxx_error_append("（表长 ");
        ecxx_error_append_uint(__ecxx_krnln_cmd_count);
        ecxx_error_append("）");
        return 0;
    }
    fn = __ecxx_krnln_cmd_table[index];
    ecxx_epk_trace_hex("krnln_cmd", index);
    ecxx_epk_trace_hex("krnln_fn", fn);
    if (fn == 0) {
        ecxx_error_reset();
        ecxx_error_append("核心库命令下标 ");
        ecxx_error_append_uint(index);
        ecxx_error_append(" 无静态实现（不可调用/保留命令）");
        return 0;
    }
    return (void*)(UINT_PTR)fn;
}

void* ecxx_epk_lib_cmd(unsigned lib_index, unsigned byte_offset) {
    ECXX_EPK_IMAGE* image = g_current_image;
    unsigned global;
    ECXX_EPK_LIB* lib;
    unsigned command;
    void* fn;
    ecxx_error_reset();
    if ((byte_offset & 3u) != 0) {
        ecxx_error_append("MCallLibCmd 命令索引未按 4 字节对齐: ");
        ecxx_error_append_hex(byte_offset);
        return 0;
    }
    if (image != 0 && image->reloc3_count != 0) {
        /* @reloc1 表 3 已在载入时把 eax 改写为进程级运行期库下标。 */
        if (lib_index >= g_lib_count || !g_libs[lib_index].used) {
            ecxx_error_append("MCallLibCmd 运行期库下标越界/未注册: ");
            ecxx_error_append_uint(lib_index);
            ecxx_error_append("（已注册 ");
            ecxx_error_append_uint(g_lib_count);
            ecxx_error_append(" 项）");
            return 0;
        }
        lib = &g_libs[lib_index];
        /* krnln 始终走静态命令表（不加载 krnln.fne）。 */
        if (ecxx_ascii_equal_i(lib->short_name, "krnln")) {
            return ecxx_epk_krnln_cmd(byte_offset);
        }
    } else {
        if (image == 0) {
            ecxx_error_append("MCallLibCmd 没有当前 EPK 映像");
            return 0;
        }
        if (lib_index >= image->lib_count) {
            ecxx_error_append("MCallLibCmd 库下标越界: ");
            ecxx_error_append_uint(lib_index);
            ecxx_error_append("（EPK 库表 ");
            ecxx_error_append_uint(image->lib_count);
            ecxx_error_append(" 项）");
            return 0;
        }
        /* 旧 EPK（无表 3）：eax 是 EPK 库描述表下标，现场注册。 */
        if (image->libs[lib_index].short_name[0] != 0 &&
            ecxx_ascii_equal_i(image->libs[lib_index].short_name, "krnln")) {
            return ecxx_epk_krnln_cmd(byte_offset);
        }
        global = ecxx_epk_register_lib(image, lib_index);
        if (global == 0xFFFFFFFFu) return 0;
        lib = &g_libs[global];
    }
    command = byte_offset >> 2;
    if (lib->info == 0 ||
        (int)command >= lib->info->cmd_count) {
        ecxx_error_reset();
        ecxx_error_append("支持库 \"");
        ecxx_error_append(lib->short_name);
        ecxx_error_append("\" 命令下标越界: ");
        ecxx_error_append_uint(command);
        ecxx_error_append("（库命令数 ");
        ecxx_error_append_uint(lib->info != 0
                                   ? (unsigned)lib->info->cmd_count
                                   : 0u);
        ecxx_error_append("）");
        return 0;
    }
    if (lib->info->cmdfuncs == 0) {
        ecxx_error_reset();
        ecxx_error_append("支持库 \"");
        ecxx_error_append(lib->short_name);
        ecxx_error_append("\" 未提供命令函数表（m_pCmdsFunc 为空）");
        return 0;
    }
    fn = lib->info->cmdfuncs[command];
    ecxx_epk_trace_hex("lib_index", lib_index);
    ecxx_epk_trace_hex("lib_cmd", command);
    ecxx_epk_trace_hex("lib_fn", (unsigned)(UINT_PTR)fn);
    if (fn == 0) {
        ecxx_error_reset();
        ecxx_error_append("支持库 \"");
        ecxx_error_append(lib->short_name);
        ecxx_error_append("\" 命令 ");
        ecxx_error_append_uint(command);
        ecxx_error_append(" 无实现");
        return 0;
    }
    return fn;
}

void* ecxx_epk_import_cmd(unsigned import_index) {
    ECXX_EPK_IMAGE* image = g_current_image;
    HMODULE module = 0;
    const char* dll;
    const char* name;
    void* fn = 0;
    ecxx_error_reset();
    if (image == 0) {
        ecxx_error_append("MCallDllCmd 没有当前 EPK 映像");
        return 0;
    }
    if (import_index >= image->import_count) {
        ecxx_error_append("MCallDllCmd 导入下标越界: ");
        ecxx_error_append_uint(import_index);
        ecxx_error_append("（EPK 导入表 ");
        ecxx_error_append_uint(image->import_count);
        ecxx_error_append(" 项）");
        return 0;
    }
    if (image->import_state[import_index] == 1) {
        return image->import_ptrs[import_index];
    }
    if (image->import_state[import_index] == 2) {
        ecxx_error_append("EPK 导入项 ");
        ecxx_error_append_uint(import_index);
        ecxx_error_append(" 之前解析失败");
        return 0;
    }
    dll = image->import_dll[import_index];
    name = image->import_func[import_index];
    if (name == 0 || name[0] == 0) {
        ecxx_error_append("EPK 导入项 ");
        ecxx_error_append_uint(import_index);
        ecxx_error_append(" 的函数名为空");
        image->import_state[import_index] = 2;
        return 0;
    }
    if (dll != 0 && dll[0] != 0) {
        module = GetModuleHandleA(dll);
        if (module == 0) module = LoadLibraryA(dll);
        if (module != 0) fn = (void*)GetProcAddress(module, name);
    } else {
        /* EPK 允许省略 DLL 名：按宿主默认模块顺序尝试。 */
        static const char* const kModules[] = {
            "kernel32.dll", "user32.dll", "shell32.dll", "ole32.dll",
            "msvcrt.dll",
        };
        unsigned i;
        for (i = 0; i < sizeof(kModules) / sizeof(kModules[0]); ++i) {
            module = GetModuleHandleA(kModules[i]);
            if (module == 0) module = LoadLibraryA(kModules[i]);
            if (module == 0) continue;
            fn = (void*)GetProcAddress(module, name);
            if (fn != 0) break;
        }
    }
    if (fn == 0) {
        ecxx_error_append("EPK 导入项 ");
        ecxx_error_append_uint(import_index);
        ecxx_error_append(" 解析失败: ");
        ecxx_error_append(dll != 0 && dll[0] != 0 ? dll : "<默认模块>");
        ecxx_error_append("!");
        ecxx_error_append(name);
        image->import_state[import_index] = 2;
        return 0;
    }
    image->import_ptrs[import_index] = fn;
    image->import_state[import_index] = 1;
    ecxx_epk_trace_hex("import_index", import_index);
    ecxx_epk_trace_hex("import_fn", (unsigned)(UINT_PTR)fn);
    return fn;
}

/* ---------- help thunk 入口（尾跳转到静态 helper） ---------- */

__attribute__((naked)) void ecxx_help_0x04(void) {
    __asm__ __volatile__(
        "pushl %eax\n\t"
        "calll _ecxx_epk_import_cmd\n\t"
        "addl $4, %esp\n\t"
        "testl %eax, %eax\n\t"
        "je 1f\n\t"
        "jmp *%eax\n\t"
        "1:\n\t"
        "calll _ecxx_epk_report_not_found\n\t"
        "int3\n\t");
}

__attribute__((naked)) void ecxx_help_0x08(void) {
    __asm__ __volatile__(
        "pushl %ebx\n\t"
        "pushl %eax\n\t"
        "calll _ecxx_epk_lib_cmd\n\t"
        "addl $8, %esp\n\t"
        "testl %eax, %eax\n\t"
        "je 1f\n\t"
        "movl %eax, %ebx\n\t"
        "jmp _krnl_MCallLibCmd\n\t"
        "1:\n\t"
        "calll _ecxx_epk_report_not_found\n\t"
        "int3\n\t");
}

__attribute__((naked)) void ecxx_help_0x0c(void) {
    __asm__ __volatile__(
        "pushl %ebx\n\t"
        "calll _ecxx_epk_krnln_cmd\n\t"
        "addl $4, %esp\n\t"
        "testl %eax, %eax\n\t"
        "je 1f\n\t"
        "movl %eax, %ebx\n\t"
        "jmp _krnl_MCallKrnlLibCmd\n\t"
        "1:\n\t"
        "calll _ecxx_epk_report_not_found\n\t"
        "int3\n\t");
}

/* ---------- 启动桩 ---------- */

static int ecxx_epk_skip_startup(void) {
    static int cached = -1;
    if (cached < 0) {
        char value[8];
        DWORD n = GetEnvironmentVariableA("ECXX_EPK_SKIP_STARTUP", value,
                                          sizeof(value));
        cached = (n != 0 && value[0] != '0') ? 1 : 0;
    }
    return cached;
}

/* R17-5b：启动桩自带一次嵌套 MMessageLoop（help+0x28）。ECL 生成的
   模块启动入口在初始化尾部调用它；宿主若在窗口创建事件里同步执行启动
   桩，主线程会停在该循环的 GetMessage 上，尚未 ShowWindow 的主窗口永远
   等不到消息（gdb 实测栈：NtUserGetMessage ← EPK 映像 0x21E 返回地址）。
   启动桩执行期间把该调用变成空操作；宿主/模态载入的循环随后照常分发。
   模块前置初始化（MOtherHelp 等）仍执行，自测的启动类对象语义不变。
   ECXX_EPK_STARTUP_LOOP=1 恢复旧行为（取证/回归用）。 */
static int ecxx_epk_startup_loop_enabled(void) {
    static int cached = -1;
    if (cached < 0) {
        char value[8];
        DWORD n = GetEnvironmentVariableA("ECXX_EPK_STARTUP_LOOP", value,
                                          sizeof(value));
        cached = (n != 0 && value[0] != '0') ? 1 : 0;
    }
    return cached;
}

static int g_in_epk_startup;

static void __cdecl ecxx_help_0x28(void) {
    if (g_in_epk_startup && !ecxx_epk_startup_loop_enabled()) return;
    krnl_MMessageLoop();
}

/* 启动初始化遇到未支持的类对象/虚调用时，把崩溃变成明确诊断 + exit 3，
   而不是静默段错误。只在启动桩调用期间安装。
   注意用“未处理异常过滤器”而不是 VEH：库代码/SEH 会正常消费首轮
   访问违例（探测式代码），VEH 会把可恢复的首轮异常误报成致命错误。 */
static LONG __stdcall ecxx_epk_startup_exception(EXCEPTION_POINTERS* info) {
    unsigned code = info != 0 && info->ExceptionRecord != 0
                        ? (unsigned)info->ExceptionRecord->ExceptionCode
                        : 0u;
    ecxx_error_reset();
    ecxx_error_append("EPK 启动初始化异常（异常码 ");
    ecxx_error_append_hex(code);
    if (info != 0 && info->ExceptionRecord != 0) {
        ecxx_error_append("；地址 ");
        ecxx_error_append_hex((unsigned)(UINT_PTR)
                                  info->ExceptionRecord->ExceptionAddress);
        if (info->ContextRecord != 0) {
            ecxx_error_append("；EAX=");
            ecxx_error_append_hex((unsigned)
                                      info->ContextRecord->Eax);
            ecxx_error_append(" EBX=");
            ecxx_error_append_hex((unsigned)
                                      info->ContextRecord->Ebx);
            ecxx_error_append(" ECX=");
            ecxx_error_append_hex((unsigned)
                                      info->ContextRecord->Ecx);
            ecxx_error_append(" EDX=");
            ecxx_error_append_hex((unsigned)
                                      info->ContextRecord->Edx);
            ecxx_error_append(" ESP=");
            ecxx_error_append_hex((unsigned)
                                      info->ContextRecord->Esp);
            ecxx_error_append(" EBP=");
            ecxx_error_append_hex((unsigned)
                                      info->ContextRecord->Ebp);
        }
        if (g_current_image != 0) {
            const unsigned base =
                (unsigned)(UINT_PTR)g_current_image->image;
            const unsigned address = (unsigned)(UINT_PTR)
                info->ExceptionRecord->ExceptionAddress;
            if (address >= base && address - base < g_current_image->size) {
                ecxx_error_append(" = 映像+");
                ecxx_error_append_hex(address - base);
            }
        }
    }
    ecxx_error_append("；模块启动方法可能使用了尚未支持的类对象/虚调用，"
                      "可设置 ECXX_EPK_SKIP_STARTUP=1 跳过初始化）");
    ecxx_report_and_exit();
    return EXCEPTION_EXECUTE_HANDLER;
}

static void ecxx_epk_run_startup(ECXX_EPK_IMAGE* image) {
    ECXX_EPK_IMAGE* previous;
    LPTOP_LEVEL_EXCEPTION_FILTER filter;
    int previous_startup;
    if (image == 0 || image->entry == 0 || image->startup_done) return;
    image->startup_done = 1;
    if (ecxx_epk_skip_startup()) return;
    previous = g_current_image;
    g_current_image = image;
    ecxx_epk_trace_hex("startup_entry", (unsigned)(UINT_PTR)image->entry);
    filter = SetUnhandledExceptionFilter(ecxx_epk_startup_exception);
    /* R17-5b：启动桩内的嵌套 MMessageLoop 不阻塞宿主（见 ecxx_help_0x28）。
       保存/恢复前值，支持 EPK 启动期间再触发另一个 EPK 启动的嵌套场景。 */
    previous_startup = g_in_epk_startup;
    g_in_epk_startup = 1;
    ((void(__cdecl*)(void))image->entry)();
    g_in_epk_startup = previous_startup;
    SetUnhandledExceptionFilter(filter);
    g_current_image = previous;
}

/* ---------- 文件/路径 ---------- */

static unsigned char* ecxx_read_file(const char* path, unsigned* out_size) {
    HANDLE handle;
    DWORD size = 0;
    DWORD read = 0;
    unsigned char* buffer = 0;
    *out_size = 0;
    if (path == 0 || path[0] == 0) return 0;
    handle = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, 0);
    if (handle == INVALID_HANDLE_VALUE) return 0;
    size = GetFileSize(handle, 0);
    if (size == INVALID_FILE_SIZE || size < 0x58) {
        CloseHandle(handle);
        return 0;
    }
    buffer = (unsigned char*)VirtualAlloc(0, size, MEM_COMMIT | MEM_RESERVE,
                                          PAGE_READWRITE);
    if (buffer == 0) {
        CloseHandle(handle);
        return 0;
    }
    if (!ReadFile(handle, buffer, size, &read, 0) || read != size) {
        VirtualFree(buffer, 0, MEM_RELEASE);
        CloseHandle(handle);
        return 0;
    }
    CloseHandle(handle);
    *out_size = (unsigned)size;
    return buffer;
}

/* ---------- 注册表 ---------- */

static ECXX_EPK_IMAGE* ecxx_find_image(const char* name) {
    unsigned i;
    unsigned k;
    if (name == 0) return 0;
    /* ECL 注册表名比较大小写不敏感（`c8_case` 与 `C8_CASE` 等价）。
       惰性加载复用匿名映像时补登记别名，`name` 仍是 `""`。 */
    for (i = 0; i < g_image_count; ++i) {
        if (!g_images[i].used) continue;
        if (ecxx_streq_i(g_images[i].name, name)) return &g_images[i];
        for (k = 0; k < g_images[i].alias_count; ++k) {
            if (ecxx_streq_i(g_images[i].aliases[k], name)) {
                return &g_images[i];
            }
        }
    }
    return 0;
}

static unsigned ecxx_next_power_of_two(unsigned value) {
    unsigned result = 8;
    while (result < value) result <<= 1;
    return result;
}

static int ecxx_build_export_table(ECXX_EPK_IMAGE* image) {
    unsigned cap = ecxx_next_power_of_two(image->export_count * 2 + 1);
    unsigned* table;
    unsigned i;
    if (image->export_count == 0) {
        image->table = 0;
        image->table_cap = 0;
        return 1;
    }
    if (cap > 0x400000u) return 0;
    table = (unsigned*)VirtualAlloc(0, cap * sizeof(unsigned),
                                    MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (table == 0) return 0;
    for (i = 0; i < image->export_count; ++i) {
        unsigned slot = ecxx_hash(image->exports[i].key) & (cap - 1);
        while (table[slot] != 0) slot = (slot + 1) & (cap - 1);
        table[slot] = i + 1;
    }
    image->table = table;
    image->table_cap = cap;
    return 1;
}

static void* ecxx_lookup_export(const ECXX_EPK_IMAGE* image,
                                const char* key) {
    unsigned slot;
    if (image == 0 || image->table == 0 || key == 0) return 0;
    slot = ecxx_hash(key) & (image->table_cap - 1);
    while (image->table[slot] != 0) {
        const ECXX_EPK_EXPORT* entry =
            &image->exports[image->table[slot] - 1];
        if (ecxx_streq(entry->key, key)) return entry->entry;
        slot = (slot + 1) & (image->table_cap - 1);
    }
    return 0;
}

/* ---------- EPK 加载 ---------- */

/* 源文件路径规范化（C39-3）：记录 658 载入来源，供惰性复用按文件名
   判定（mod3.epk 与 ecl_mod3.epk 同内容不同文件名 → 两份实例）。 */
static void ecxx_canonical_path(const char* path, char* out, unsigned cap) {
    DWORD n;
    out[0] = 0;
    if (path == 0 || path[0] == 0 || cap == 0) return;
    n = GetFullPathNameA(path, cap, out, 0);
    if (n == 0 || n >= cap) {
        ecxx_copy_string(out, cap, path);
    }
}

static const char* ecxx_path_basename(const char* path) {
    const char* base = path;
    unsigned i;
    if (path == 0) return "";
    for (i = 0; path[i] != 0; ++i) {
        if (path[i] == '\\' || path[i] == '/') base = path + i + 1;
    }
    return base;
}

/* ECL 惰性复用按**文件名**判定（R18 dupmod 实测：显式绝对路径
   `…\mod.epk` 与 exe 目录副本 `…\simple\mod.epk` 复用；cons_regex 实测：
   同内容但文件名 mod3.epk vs ecl_mod3.epk 不复用，各跑启动桩）。 */
static int ecxx_path_same_name(const char* left, const char* right) {
    const char* a = ecxx_path_basename(left);
    const char* b = ecxx_path_basename(right);
    unsigned i;
    for (i = 0;; ++i) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb - 'A' + 'a');
        if (ca != cb) return 0;
        if (ca == 0) return 1;
    }
}

static int ecxx_apply_image(const unsigned char* data, unsigned size,
                            const char* name, const char* source_path) {
    ECXX_EPK_IMAGE* image = 0;
    unsigned char* mapped;
    unsigned char* const_ptr = 0;
    unsigned char* code_base = 0;
    unsigned char* var_base = 0;
    unsigned code_size = 0;
    unsigned export_data = 0;
    unsigned export_size = 0;
    unsigned export_count = 0;
    unsigned const_size = 0;
    unsigned reloc_data = 0xFFFFFFFFu;
    unsigned reloc_size = 0;
    unsigned first_record = 0;
    /* 记录表内 fixup：与 code 同格式 `(record_data_off<<3)|kind`，
       base[0..3] = help/const/var/code。ECL 对每个记录的 n 项表都应用，
       不只是 code：const 里的类方法表/字符串指针即由 kind3/kind1 修正。 */
    struct {
        unsigned char* data;   /* 记录数据基址（var 为清零堆块） */
        unsigned table;        /* 记录表在映像内的偏移 */
        unsigned count;
        unsigned size;
        char name[9];
    } records[32];
    unsigned record_count = 0;
    unsigned offset;
    unsigned imports;
    unsigned i;

    ecxx_error_reset();
    if (data == 0 || size < 0x58) {
        ecxx_error_append("EPK 数据长度小于 0x58");
        return 0;
    }
    /* 注册名由调用方决定：658 已在 ecxx_load_path 把省略/空名字推导为
       文件名词干；659 空名直接返回假（不经过这里）。匿名 `""` 仍保留给
       惰性派发复用路径。 */
    if (name == 0) name = "";
    if (ecxx_find_image(name) != 0) return 1; /* 已注册 */
    if (g_image_count >= ECXX_EPK_MAX_IMAGES) {
        ecxx_error_append("已加载 EPK 数量超过上限");
        return 0;
    }
    offset = ecxx_read_u32(data + 0x24);
    if (offset < 0x58 || offset >= size) {
        ecxx_error_append("EPK 首记录偏移越界: ");
        ecxx_error_append_hex(offset);
        return 0;
    }
    first_record = offset;
    if (ecxx_read_u32(data + 0x3C) < 0x58 ||
        ecxx_read_u32(data + 0x3C) >= size) {
        ecxx_error_append("EPK 入口偏移越界");
        return 0;
    }
    imports = ecxx_read_u32(data + 0x38);
    if (imports > ECXX_EPK_MAX_IMPORTS ||
        imports > (size - 0x58) / 8) {
        ecxx_error_append("EPK 导入项数越界: ");
        ecxx_error_append_uint(imports);
        return 0;
    }

    mapped = (unsigned char*)VirtualAlloc(0, size, MEM_COMMIT | MEM_RESERVE,
                                          PAGE_EXECUTE_READWRITE);
    if (mapped == 0) {
        ecxx_error_append("EPK 映像分配失败");
        return 0;
    }
    ecxx_mem_copy(mapped, data, size);

    /* 待注册映像槽（后面解析直接写入；失败时由 fail_image 清理）。 */
    image = &g_images[g_image_count];
    image->used = 0;
    image->name[0] = 0;
    image->source_size = 0;
    image->source_hash = 0;
    image->source_path[0] = 0;
    image->alias_count = 0;
    image->image = mapped;
    image->size = size;
    image->var = 0;
    image->var_size = 0;
    image->entry = 0;
    image->startup_done = 0;
    image->exports = 0;
    image->export_count = 0;
    image->table = 0;
    image->table_cap = 0;
    image->reloc2 = 0;
    image->reloc2_count = 0;
    image->reloc3 = 0;
    image->reloc3_count = 0;
    image->libs = 0;
    image->lib_count = 0;
    image->lib_ids = 0;
    image->import_count = 0;
    image->import_dll = 0;
    image->import_func = 0;
    image->import_ptrs = 0;
    image->import_state = 0;

    /* 记录链（最多 32 条）：const/form/help/code/var/export/@reloc1。 */
    offset = ecxx_read_u32(mapped + 0x24);
    for (i = 0; i < 32 && offset != 0xFFFFFFFFu; ++i) {
        unsigned header;
        unsigned next;
        unsigned record_size;
        unsigned data_offset;
        unsigned count;
        char record_name[9];
        unsigned k;
        if (offset + 0x38 > size) {
            ecxx_error_append("EPK 记录头越界");
            goto fail_image;
        }
        header = ecxx_read_u32(mapped + offset);
        next = ecxx_read_u32(mapped + offset + 4);
        record_size = ecxx_read_u32(mapped + offset + 0x24);
        data_offset = ecxx_read_u32(mapped + offset + 0x2C);
        count = ecxx_read_u32(mapped + offset + 0x30);
        if (header < 0x38 || header > size - offset) {
            ecxx_error_append("EPK 记录头尺寸非法");
            goto fail_image;
        }
        for (k = 0; k < 8; ++k) {
            record_name[k] = (char)mapped[offset + 0x0C + k];
            if (record_name[k] == 0) break;
        }
        record_name[k] = 0;
        if (data_offset != 0xFFFFFFFFu && data_offset + record_size > size) {
            ecxx_error_append("EPK 记录数据越界: ");
            ecxx_error_append(record_name);
            goto fail_image;
        }
        if (ecxx_streq(record_name, "const") && data_offset != 0xFFFFFFFFu) {
            const_ptr = mapped + data_offset;
            const_size = record_size;
        } else if (ecxx_streq(record_name, "code")) {
            code_base = mapped + data_offset;
            code_size = record_size;
        } else if (ecxx_streq(record_name, "var")) {
            if (record_size != 0) {
                var_base = (unsigned char*)VirtualAlloc(
                    0, record_size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
                if (var_base == 0) {
                    ecxx_error_append("EPK var 段分配失败");
                    goto fail_image;
                }
            }
            if (image != 0) image->var_size = record_size;
        } else if (ecxx_streq(record_name, "export")) {
            export_data = data_offset;
            export_size = record_size;
            (void)export_count;
        } else if (ecxx_streq(record_name, "@reloc1")) {
            reloc_data = data_offset;
            reloc_size = record_size;
        }
        if (record_count < sizeof(records) / sizeof(records[0])) {
            unsigned char* record_data = 0;
            if (ecxx_streq(record_name, "var")) {
                record_data = var_base;
            } else if (data_offset != 0xFFFFFFFFu) {
                record_data = mapped + data_offset;
            }
            records[record_count].data = record_data;
            records[record_count].table = offset + 0x38;
            records[record_count].count = count;
            records[record_count].size = record_size;
            ecxx_copy_string(records[record_count].name,
                             sizeof(records[record_count].name),
                             record_name);
            ++record_count;
        }
        offset = next;
    }
    if (code_base == 0) {
        ecxx_error_append("EPK 缺少 code 记录");
        goto fail_image;
    }

    /* 记录表 fixup：v = (record_data_off<<3)|kind；
       *(record_data+off) += base[kind]。base[kind] 与 ECL 一致：
       0=help（本桩用 g_help 外部向量）、1=const、2=var、3=code。
       const 记录内的 vtable/字符串指针（1242+235 项）依赖此步；只处理
       code 会让类对象方法表指向未重定位的偏移而崩溃。 */
    {
        unsigned char* bases[4];
        bases[0] = (unsigned char*)g_help;
        bases[1] = const_ptr;
        bases[2] = var_base;
        bases[3] = code_base;
        for (i = 0; i < record_count; ++i) {
            unsigned r;
            unsigned count = records[i].count;
            if (count == 0) continue;
            if (records[i].data == 0) {
                ecxx_error_append("EPK 记录 fixup 缺少数据基址: ");
                ecxx_error_append(records[i].name);
                goto fail_image;
            }
            if (records[i].table + count * 4 > size) {
                ecxx_error_append("EPK fixup 表越界: ");
                ecxx_error_append(records[i].name);
                goto fail_image;
            }
            for (r = 0; r < count; ++r) {
                unsigned value =
                    ecxx_read_u32(mapped + records[i].table + r * 4);
                const unsigned record_offset = value >> 3;
                const unsigned kind = value & 7u;
                unsigned char* slot;
                unsigned current;
                if (record_offset + 4 > records[i].size || kind > 3) {
                    ecxx_error_append("EPK 非法 fixup: ");
                    ecxx_error_append_hex(value);
                    ecxx_error_append("（记录 ");
                    ecxx_error_append(records[i].name);
                    ecxx_error_append("）");
                    goto fail_image;
                }
                if (bases[kind] == 0) {
                    ecxx_error_append("EPK fixup 引用空基址 kind=");
                    ecxx_error_append_uint(kind);
                    ecxx_error_append("（记录 ");
                    ecxx_error_append(records[i].name);
                    ecxx_error_append("）");
                    goto fail_image;
                }
                slot = records[i].data + record_offset;
                current = ecxx_read_u32(slot);
                ecxx_write_u32(slot, current + (unsigned)bases[kind]);
            }
        }
    }

    /* @reloc1：`[u32 n1][n1×code_off][u32 n2][n2×code_off]`。表 1 记录
       编码常量的 code 偏移（push/mov 立即数位置），加载期 ECL 不改写；
       表 2 是外部调用索引操作数的 code 偏移，delta>0 时 `*(code+off)+=delta`。
       EPK 加载 delta=0，这里只解析/校验并把表 2 存入映像。 */
    if (reloc_data != 0xFFFFFFFFu && reloc_size >= 8) {
        unsigned char* reloc = mapped + reloc_data;
        unsigned n1;
        unsigned n2;
        unsigned position;
        if (reloc_data + reloc_size > size) {
            ecxx_error_append("EPK @reloc1 数据越界");
            goto fail_image;
        }
        n1 = ecxx_read_u32(reloc);
        position = 4 + n1 * 4;
        if (position + 4 > reloc_size) {
            ecxx_error_append("EPK @reloc1 表 1 长度越界: ");
            ecxx_error_append_uint(n1);
            goto fail_image;
        }
        n2 = ecxx_read_u32(reloc + position);
        position += 4;
        if (position + n2 * 4 > reloc_size) {
            ecxx_error_append("EPK @reloc1 表 2 长度越界: ");
            ecxx_error_append_uint(n2);
            goto fail_image;
        }
        for (i = 0; i < n1; ++i) {
            const unsigned code_offset = ecxx_read_u32(reloc + 4 + i * 4);
            if (code_offset + 4 > code_size) {
                ecxx_error_append("EPK @reloc1 表 1 偏移越界: ");
                ecxx_error_append_hex(code_offset);
                goto fail_image;
            }
        }
        for (i = 0; i < n2; ++i) {
            const unsigned code_offset =
                ecxx_read_u32(reloc + position + i * 4);
            if (code_offset + 4 > code_size) {
                ecxx_error_append("EPK @reloc1 表 2 偏移越界: ");
                ecxx_error_append_hex(code_offset);
                goto fail_image;
            }
        }
        image->reloc2 = (const unsigned*)(reloc + position);
        image->reloc2_count = n2;
        position += n2 * 4;
        /* 表 3：`MCallLibCmd` 的 `mov eax,<库下标>` 立即数位置。
           旧 ecxx EPK 只有两表 + 尾槽 0（n3=0）；新 EPK 在表 3 非空时
           不再写尾槽，故 position 可能正好等于 reloc_size。 */
        if (position + 4 <= reloc_size) {
            unsigned n3 = ecxx_read_u32(reloc + position);
            position += 4;
            if (n3 > (reloc_size - position) / 4) {
                ecxx_error_append("EPK @reloc1 表 3 长度越界: ");
                ecxx_error_append_uint(n3);
                goto fail_image;
            }
            for (i = 0; i < n3; ++i) {
                const unsigned code_offset =
                    ecxx_read_u32(reloc + position + i * 4);
                if (code_offset + 4 > code_size) {
                    ecxx_error_append("EPK @reloc1 表 3 偏移越界: ");
                    ecxx_error_append_hex(code_offset);
                    goto fail_image;
                }
            }
            image->reloc3 = (const unsigned*)(reloc + position);
            image->reloc3_count = n3;
            ecxx_epk_trace_hex("reloc1_n3", n3);
        }
        ecxx_epk_trace_hex("reloc1_n1", n1);
        ecxx_epk_trace_hex("reloc1_n2", n2);
    }

    /* 库描述串：0x58 + 8*imports 起，到首记录前；每条
       `短名\rGUID\r主版本\r次版本\r显示名\0`，整体以额外 NUL 收尾。 */
    {
        unsigned position = 0x58 + imports * 8;
        unsigned lib_count = 0;
        ECXX_EPK_LIBDESC* libs;
        if (position > first_record) {
            ecxx_error_append("EPK 导入表长度越过首记录");
            goto fail_image;
        }
        libs = (ECXX_EPK_LIBDESC*)VirtualAlloc(
            0, ECXX_EPK_MAX_LIBS * sizeof(ECXX_EPK_LIBDESC),
            MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (libs == 0) {
            ecxx_error_append("EPK 库描述表分配失败");
            goto fail_image;
        }
        while (position < first_record) {
            unsigned start = position;
            unsigned cursor;
            unsigned field = 0;
            unsigned field_start = start;
            ECXX_EPK_LIBDESC* desc;
            while (position < first_record && mapped[position] != 0) {
                ++position;
            }
            if (position == start) {
                ++position;  /* 整体收尾 NUL */
                continue;
            }
            if (lib_count >= ECXX_EPK_MAX_LIBS) {
                ecxx_error_append("EPK 库描述数量超过上限");
                VirtualFree(libs, 0, MEM_RELEASE);
                goto fail_image;
            }
            desc = &libs[lib_count];
            desc->major = 0;
            desc->minor = 0;
            for (cursor = start; cursor <= position; ++cursor) {
                char ch = cursor < position ? (char)mapped[cursor] : '\r';
                if (ch != '\r') continue;
                if (field == 0) {
                    unsigned n = cursor - field_start;
                    if (n >= sizeof(desc->short_name)) n = sizeof(desc->short_name) - 1;
                    for (i = 0; i < n; ++i) {
                        desc->short_name[i] = (char)mapped[field_start + i];
                    }
                    desc->short_name[n] = 0;
                } else if (field == 1) {
                    unsigned n = cursor - field_start;
                    if (n >= sizeof(desc->guid)) n = sizeof(desc->guid) - 1;
                    for (i = 0; i < n; ++i) {
                        desc->guid[i] = (char)mapped[field_start + i];
                    }
                    desc->guid[n] = 0;
                } else if (field == 2 || field == 3) {
                    int value = 0;
                    unsigned k;
                    for (k = field_start; k < cursor; ++k) {
                        if (mapped[k] >= '0' && mapped[k] <= '9') {
                            value = value * 10 + (int)(mapped[k] - '0');
                        }
                    }
                    if (field == 2) desc->major = value;
                    else desc->minor = value;
                }
                ++field;
                field_start = cursor + 1;
            }
            ++lib_count;
            ++position;  /* 跳过条目 NUL */
        }
        if (lib_count == 0) {
            ecxx_error_append("EPK 缺少库描述表");
            VirtualFree(libs, 0, MEM_RELEASE);
            goto fail_image;
        }
        /* krnln 必须是库 0，且 GUID/主次版本与消费者编译时一致。 */
        if (!ecxx_ascii_equal_i(libs[0].short_name, "krnln")) {
            ecxx_error_append("EPK 库 0 不是 krnln: ");
            ecxx_error_append(libs[0].short_name);
            VirtualFree(libs, 0, MEM_RELEASE);
            goto fail_image;
        }
        if (!ecxx_ascii_equal_i(libs[0].guid, __ecxx_krnln_guid) ||
            (unsigned)libs[0].major != __ecxx_krnln_major ||
            (unsigned)libs[0].minor != __ecxx_krnln_minor) {
            ecxx_error_append("EPK 的 krnln 库版本不符（EPK ");
            ecxx_error_append(libs[0].guid);
            ecxx_error_append(" ");
            ecxx_error_append_uint((unsigned)libs[0].major);
            ecxx_error_append(".");
            ecxx_error_append_uint((unsigned)libs[0].minor);
            ecxx_error_append("；消费者静态 krnln ");
            ecxx_error_append(__ecxx_krnln_guid);
            ecxx_error_append(" ");
            ecxx_error_append_uint(__ecxx_krnln_major);
            ecxx_error_append(".");
            ecxx_error_append_uint(__ecxx_krnln_minor);
            ecxx_error_append("）");
            VirtualFree(libs, 0, MEM_RELEASE);
            goto fail_image;
        }
        image->libs = libs;
        image->lib_count = lib_count;
        image->lib_ids = (unsigned*)VirtualAlloc(
            0, lib_count * sizeof(unsigned), MEM_COMMIT | MEM_RESERVE,
            PAGE_READWRITE);
        if (image->lib_ids == 0) {
            ecxx_error_append("EPK 库映射表分配失败");
            goto fail_image;
        }
        for (i = 0; i < lib_count; ++i) image->lib_ids[i] = 0xFFFFFFFFu;
        /* @reloc1 表 3：把 `mov eax,<编译期库下标>` 改写为进程级运行期
           库下标（与 ECL loader 行为一致）。缺失/损坏库在此明确报错，
           而不是等到命令调用时命中 0 函数指针。 */
        if (image->reloc3_count != 0) {
            const unsigned char* table =
                (const unsigned char*)image->reloc3;
            for (i = 0; i < image->reloc3_count; ++i) {
                const unsigned code_offset = ecxx_read_u32(table + i * 4);
                unsigned local;
                unsigned global;
                if (code_offset + 4 > code_size) {
                    ecxx_error_append("EPK @reloc1 表 3 偏移越界: ");
                    ecxx_error_append_hex(code_offset);
                    goto fail_image;
                }
                local = ecxx_read_u32(code_base + code_offset);
                if (local >= image->lib_count) {
                    ecxx_error_append("EPK @reloc1 表 3 库下标越界: ");
                    ecxx_error_append_uint(local);
                    ecxx_error_append("（EPK 库表 ");
                    ecxx_error_append_uint(image->lib_count);
                    ecxx_error_append(" 项）");
                    goto fail_image;
                }
                global = ecxx_epk_register_lib(image, local);
                if (global == 0xFFFFFFFFu) {
                    ecxx_error_append("EPK @reloc1 表 3 运行期库注册失败: ");
                    ecxx_error_append(image->libs[local].short_name);
                    goto fail_image;
                }
                ecxx_write_u32(code_base + code_offset, global);
                ecxx_epk_trace_hex("reloc1_lib_global", global);
            }
        }
    }

    /* 导入表：0x58 起 n×u32 DLL 名偏移，随后 n×u32 函数名偏移；
       名字是 const 数据内偏移。解析推迟到首次调用（缺失 DLL 不影响
       未使用它的方法），这里只建立名字指针。 */
    image->import_count = imports;
    image->import_dll = 0;
    image->import_func = 0;
    image->import_ptrs = 0;
    image->import_state = 0;
    if (imports != 0) {
        image->import_dll = (const char**)VirtualAlloc(
            0, imports * sizeof(const char*), MEM_COMMIT | MEM_RESERVE,
            PAGE_READWRITE);
        image->import_func = (const char**)VirtualAlloc(
            0, imports * sizeof(const char*), MEM_COMMIT | MEM_RESERVE,
            PAGE_READWRITE);
        image->import_ptrs = (void**)VirtualAlloc(
            0, imports * sizeof(void*), MEM_COMMIT | MEM_RESERVE,
            PAGE_READWRITE);
        image->import_state = (unsigned char*)VirtualAlloc(
            0, imports, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (image->import_dll == 0 || image->import_func == 0 ||
            image->import_ptrs == 0 || image->import_state == 0) {
            ecxx_error_append("EPK 导入表分配失败");
            goto fail_image;
        }
        for (i = 0; i < imports; ++i) {
            unsigned dll_offset = ecxx_read_u32(mapped + 0x58 + i * 4);
            unsigned func_offset =
                ecxx_read_u32(mapped + 0x58 + imports * 4 + i * 4);
            if (dll_offset != 0) {
                if (const_ptr == 0 || dll_offset >= const_size) {
                    ecxx_error_append("EPK 导入 DLL 名偏移越界: ");
                    ecxx_error_append_uint(i);
                    goto fail_image;
                }
                image->import_dll[i] = (const char*)(const_ptr + dll_offset);
            } else {
                image->import_dll[i] = "";
            }
            if (func_offset == 0 || const_ptr == 0 ||
                func_offset >= const_size) {
                ecxx_error_append("EPK 导入函数名偏移越界: ");
                ecxx_error_append_uint(i);
                goto fail_image;
            }
            image->import_func[i] =
                (const char*)(const_ptr + func_offset);
        }
    }

    /* export：name@GUID\0 + u32 入口（入口 += 映像基址）。 */
    if (export_data != 0xFFFFFFFFu && export_size >= 4) {
        unsigned cursor = export_data;
        unsigned end = export_data + export_size;
        while (cursor + 4 <= end && ecxx_read_u32(mapped + cursor) != 0) {
            unsigned start = cursor;
            unsigned entry;
            while (cursor < end && mapped[cursor] != 0) ++cursor;
            if (cursor + 5 > end) break;
            entry = ecxx_read_u32(mapped + cursor + 1);
            if (export_count < ECXX_EPK_MAX_EXPORTS) {
                /* 先计数；分配在下面统一处理。 */
            }
            (void)start;
            (void)entry;
            ++export_count;
            if (export_count > ECXX_EPK_MAX_EXPORTS) {
                ecxx_error_append("EPK export 数量超过上限");
                goto fail_image;
            }
            cursor += 5;
        }
    }
    image = &g_images[g_image_count];
    image->used = 1;
    ecxx_copy_string(image->name, sizeof(image->name), name);
    /* R18-R4：记录源字节指纹，仅供惰性按名加载复用匿名映像。 */
    image->source_size = size;
    image->source_hash = ecxx_content_hash(data, size);
    ecxx_canonical_path(source_path, image->source_path,
                        sizeof(image->source_path));
    image->alias_count = 0;
    image->image = mapped;
    image->size = size;
    image->var = var_base;
    image->exports = 0;
    image->export_count = export_count;
    image->table = 0;
    image->table_cap = 0;
    if (export_count != 0) {
        unsigned cursor = export_data;
        unsigned end = export_data + export_size;
        unsigned index = 0;
        ECXX_EPK_EXPORT* exports =
            (ECXX_EPK_EXPORT*)VirtualAlloc(0,
                                           export_count * sizeof(ECXX_EPK_EXPORT),
                                           MEM_COMMIT | MEM_RESERVE,
                                           PAGE_READWRITE);
        if (exports == 0) {
            ecxx_error_append("EPK export 表分配失败");
            goto fail_image;
        }
        while (cursor + 4 <= end && ecxx_read_u32(mapped + cursor) != 0 &&
               index < export_count) {
            unsigned start = cursor;
            unsigned entry;
            while (cursor < end && mapped[cursor] != 0) ++cursor;
            if (cursor + 5 > end) break;
            entry = ecxx_read_u32(mapped + cursor + 1);
            exports[index].key = (const char*)(mapped + start);
            exports[index].entry = (void*)(mapped + entry);
            ++index;
            cursor += 5;
        }
        image->exports = exports;
        image->export_count = index;
    }
    if (!ecxx_build_export_table(image)) {
        ecxx_error_append("EPK export 哈希表分配失败");
        goto fail_image;
    }
    image->entry = (void*)(mapped + ecxx_read_u32(mapped + 0x3C));
    ecxx_epk_trace_hex("image_base", (unsigned)(UINT_PTR)mapped);
    if (var_base != 0) {
        ecxx_epk_trace_hex("var_base", (unsigned)(UINT_PTR)var_base);
        ecxx_epk_trace_hex("var_size", image->var_size);
    }
    ++g_image_count;
    ecxx_epk_trace_string("register", image->name);
    ecxx_epk_trace_hex("register_exports", image->export_count);
    /* ECL 在 LoadEPKFile 成功后立即执行模块启动桩（初始化方法列表 +
       MMessageLoop）；默认照做，ECXX_EPK_SKIP_STARTUP=1 可关闭。 */
    ecxx_epk_run_startup(image);
    return 1;

fail_image:
    if (image != 0) {
        if (image->libs != 0) VirtualFree(image->libs, 0, MEM_RELEASE);
        if (image->lib_ids != 0) VirtualFree(image->lib_ids, 0, MEM_RELEASE);
        if (image->import_dll != 0)
            VirtualFree(image->import_dll, 0, MEM_RELEASE);
        if (image->import_func != 0)
            VirtualFree(image->import_func, 0, MEM_RELEASE);
        if (image->import_ptrs != 0)
            VirtualFree(image->import_ptrs, 0, MEM_RELEASE);
        if (image->import_state != 0)
            VirtualFree(image->import_state, 0, MEM_RELEASE);
        image->libs = 0;
        image->lib_ids = 0;
        image->import_dll = 0;
        image->import_func = 0;
        image->import_ptrs = 0;
        image->import_state = 0;
        image->used = 0;
    }
    if (var_base != 0) VirtualFree(var_base, 0, MEM_RELEASE);
    VirtualFree(mapped, 0, MEM_RELEASE);
    return 0;
}

/* ECL 1.2.5.7 658 省略/空名字的注册名：文件名词干 = “最后一个反斜杠
   `\`（0x5C）之后、最后一个 `.` 之前”。只认反斜杠：`C:/a/b.epk` 不截
   目录，注册名是 `C:/a/b`（b82-epk-loadwin-runtime §1.2/§2.2）。 */
static void ecxx_epk_file_stem(const char* path, char* out, unsigned cap) {
    unsigned len = 0;
    unsigned start = 0;
    unsigned end;
    unsigned i;
    unsigned n = 0;
    if (cap == 0) return;
    out[0] = 0;
    if (path == 0) return;
    while (path[len] != 0) ++len;
    for (i = 0; i < len; ++i) {
        if (path[i] == '\\') start = i + 1;
    }
    end = len;
    for (i = start; i < len; ++i) {
        if (path[i] == '.') end = i;
    }
    while (start + n < end && n + 1 < cap) {
        out[n] = path[start + n];
        ++n;
    }
    out[n] = 0;
}

/* 从文件加载。ECL 1.2.5.7 658：name 省略（NULL/空串）时注册“文件名词干”
   （去目录、去扩展名，只认反斜杠 `\`），显式名字原样使用。 */
static int ecxx_load_path(const char* path, const char* name) {
    unsigned size = 0;
    unsigned char* data;
    char stem[ECXX_EPK_MAX_NAME];
    int ok;
    if (path == 0 || path[0] == 0) {
        ecxx_error_reset();
        ecxx_error_append("载入易包路径为空");
        return 0;
    }
    data = ecxx_read_file(path, &size);
    if (data == 0) {
        ecxx_error_reset();
        ecxx_error_append("无法读取 EPK 文件: ");
        ecxx_error_append(path);
        return 0;
    }
    /* ECL：显式空文本与省略等价（0x100302e0 对 NULL/首字节 0 都算空）；
       非空显式名字原样注册（比较大小写不敏感）。 */
    if (name == 0 || name[0] == 0) {
        ecxx_epk_file_stem(path, stem, sizeof(stem));
        name = stem;
    }
    ok = ecxx_apply_image(data, size, name, path);
    VirtualFree(data, 0, MEM_RELEASE);
    return ok;
}

/* ---------- 对外 C 入口（COFF 符号带前导下划线） ---------- */

/* 658 `载入易包文件`：返回真表示文件已读取并注册（ECL 语义）；静态
   krnln 的返回值不作为判据。失败（文件缺失/格式非法）返回假，调用点
   等到首次派发时才报“无法找到所输入的子程序”。 */
int __cdecl ecxx_epk_after_load(int ok, const char* path, const char* name) {
    (void)ok;
    if (!ecxx_load_path(path, name)) {
        ecxx_epk_trace_string("load_failed", g_last_error);
        return 0;
    }
    return 1;
}

/* 659 `载入易包数据`：由桩自己注册字节集；返回注册结果。
   ECL 1.2.5.7：名字省略/空 → 直接返回假（0x1002e466 先调 0x100302e0，
   不存在从数据推导名字，b82 §1.3/§8.6）。实参 data 是易语言字节集块
   指针：`[u32 ref][u32 size][data...]`，EPK 映像从 +8 开始；size 由调用
   点从 +4 读取。 */
int __cdecl ecxx_epk_after_load_data(int ok, const char* name,
                                     const void* data, unsigned size) {
    (void)ok;
    ecxx_epk_trace_hex("load_data_size", size);
    if (name == 0 || name[0] == 0) return 0;
    if (data == 0 || size < 0x58) return 0;
    if (!ecxx_apply_image((const unsigned char*)data + 8, size, name, 0)) {
        ecxx_epk_trace_string("load_data_failed", g_last_error);
        return 0;
    }
    return 1;
}

/* 661 `易包是否被载入`：静态桩的注册表与 krnln_static 的模块表不同，
   必须由桩覆盖表达式结果。ECL：空名恒真（主程序以空名登记，b82 §1.4）；
   其余按注册表大小写不敏感查找。 */
int __cdecl ecxx_epk_is_loaded(int krnln_result, const char* name) {
    (void)krnln_result;
    if (name == 0 || name[0] == 0) return 1;
    return ecxx_find_image(name) != 0;
}

/* 消费者 import 键 = `EPK名.method@GUID`（ECL LinkImage import 布局）；
   EPK 内部 export 键仍是 `method@GUID`。查找/诊断前去掉与 epk_name
   匹配的前缀（大小写不敏感）。返回指向 `method@GUID` 的指针。 */
static const char* ecxx_key_without_epk(const char* epk_name, const char* key) {
    unsigned i = 0;
    if (epk_name == 0 || epk_name[0] == 0 || key == 0) return key;
    for (;;) {
        unsigned char a = (unsigned char)epk_name[i];
        unsigned char b = (unsigned char)key[i];
        if (a >= 'A' && a <= 'Z') a = (unsigned char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (unsigned char)(b - 'A' + 'a');
        if (a == 0) break;
        if (a != b) return key;
        ++i;
    }
    if (key[i] != '.') return key;
    return key + i + 1;
}

/* ECL 运行期派发失败文案：`无法找到所输入的子程序"EPK.method@GUID"`。
   EPK 名按 ECL 编译期 import 键习惯转 ASCII 大写。 */
static void ecxx_error_set_not_found(const char* epk_name, const char* key) {
    unsigned i;
    const char* method_key = ecxx_key_without_epk(epk_name, key);
    ecxx_error_reset();
    ecxx_error_append("无法找到所输入的子程序\"");
    if (epk_name != 0) {
        char upper[ECXX_EPK_MAX_NAME];
        unsigned cap = sizeof(upper);
        for (i = 0; i + 1 < cap && epk_name[i] != 0; ++i) {
            char ch = epk_name[i];
            if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
            upper[i] = ch;
        }
        upper[i] = 0;
        ecxx_error_append(upper);
    }
    ecxx_error_append(".");
    if (method_key != 0) ecxx_error_append(method_key);
    ecxx_error_append("\"");
}

/* 文件名最后一个分量是否已带扩展名（惰性加载不重复追加 `.epk`）。 */
static int ecxx_epk_has_extension(const char* name) {
    unsigned i;
    int dot = 0;
    for (i = 0; name != 0 && name[i] != 0; ++i) {
        if (name[i] == '\\' || name[i] == '/') {
            dot = 0;
        } else if (name[i] == '.') {
            dot = 1;
        }
    }
    return dot;
}

/* R18-R4 / C39-3：惰性文件加载专用（ECL 实测：只有已存在**匿名**注册的
   同一源文件才复用；显式 A+B 不同名仍要两份实例；同内容但不同文件名
   （mod3.epk vs ecl_mod3.epk）也不复用，各跑一次启动桩）。读文件后优先
   按规范化路径匹配匿名映像；无路径来源（载入易包数据）退回内容指纹。
   命中则补登记别名并直接返回，不再映射、不再跑启动桩。 */
static ECXX_EPK_IMAGE* ecxx_lazy_load_file(const char* path,
                                           const char* name) {
    unsigned size = 0;
    unsigned hash;
    unsigned i;
    unsigned char* data = ecxx_read_file(path, &size);
    ECXX_EPK_IMAGE* image = 0;
    char canonical[ECXX_EPK_MAX_PATH];
    if (data == 0) return 0;
    hash = ecxx_content_hash(data, size);
    ecxx_canonical_path(path, canonical, sizeof(canonical));
    for (i = 0; i < g_image_count; ++i) {
        ECXX_EPK_IMAGE* candidate = &g_images[i];
        if (!candidate->used || candidate->name[0] != 0) continue;
        if (candidate->source_path[0] != 0) {
            if (!ecxx_path_same_name(candidate->source_path, canonical)) {
                continue;
            }
        } else if (candidate->source_size != size ||
                   candidate->source_hash != hash) {
            continue;
        }
        /* 别名表满时不合并，退回新映像（保持显式/惰性语义安全）。 */
        if (candidate->alias_count >= ECXX_EPK_MAX_ALIASES) continue;
        ecxx_copy_string(candidate->aliases[candidate->alias_count],
                         ECXX_EPK_MAX_NAME, name == 0 ? "" : name);
        ++candidate->alias_count;
        image = candidate;
        ecxx_epk_trace_string("lazy_reuse", name);
        break;
    }
    if (image == 0) {
        if (ecxx_apply_image(data, size, name == 0 ? "" : name, path)) {
            image = ecxx_find_image(name);
        }
    }
    VirtualFree(data, 0, MEM_RELEASE);
    return image;
}

/* R17-5b：派发未命中时的惰性加载兜底（epk-dispatch-plan.md §608-609）。
   658 省略名字现在按 ECL 注册文件名词干；若文件名与 import 键的 EPK 名段
   不同（如隐藏路径 payload.bin），注册表仍按名找不到。ECL 动态实测
   （load=假 仍 ADD=5）证明其派发会按 EPK 名自动定位/加载同名文件。
   这里依次尝试 `<exe目录>\<名>[.epk]`、`.\<名>[.epk]`，用显式名注册后
   重查；同名只尝试一次（含失败），避免派发热路径反复做文件 I/O。 */
static ECXX_EPK_IMAGE* ecxx_epk_lazy_load(const char* epk_name) {
    static char attempted[4][ECXX_EPK_MAX_NAME];
    static unsigned attempted_count;
    char dir[ECXX_EPK_MAX_PATH];
    char file[ECXX_EPK_MAX_NAME];
    char path[ECXX_EPK_MAX_PATH + 64];
    unsigned i;
    if (epk_name == 0 || epk_name[0] == 0) return 0;
    for (i = 0; i < attempted_count; ++i) {
        if (ecxx_streq_i(attempted[i], epk_name)) return 0;
    }
    if (attempted_count < 4) {
        ecxx_copy_string(attempted[attempted_count], ECXX_EPK_MAX_NAME,
                         epk_name);
        ++attempted_count;
    }
    ecxx_copy_string(file, sizeof(file), epk_name);
    if (!ecxx_epk_has_extension(file)) {
        const unsigned length = ecxx_strlen(file);
        if (length + 4 < sizeof(file)) {
            file[length] = '.';
            file[length + 1] = 'e';
            file[length + 2] = 'p';
            file[length + 3] = 'k';
            file[length + 4] = 0;
        }
    }
    /* 与静态 krnln 启动的 SetCurrentDirectory(exe 目录) 一致：先 exe 目录，
       再当前目录（按 EPK 名注册；若命中匿名映像则补别名复用）。
       R18-R4：只有这条惰性文件路径做内容去重；658/659 显式加载保持
       ECL 的“不同名两份实例”语义。 */
    ecxx_epk_exe_dir(dir, sizeof(dir));
    ecxx_epk_join(path, sizeof(path), dir, file);
    if (ecxx_lazy_load_file(path, epk_name) != 0) {
        return ecxx_find_image(epk_name);
    }
    ecxx_epk_join(path, sizeof(path), ".", file);
    if (ecxx_lazy_load_file(path, epk_name) != 0) {
        return ecxx_find_image(epk_name);
    }
    return 0;
}

/* 按 EPK 名查找键。658/659 显式注册优先；未命中时按名惰性加载
 * `<exe目录|当前目录>\<名>[.epk]` 兜底（R17-5b）。仍未命中或键不存在时
 * 统一报告“无法找到所输入的子程序”。 */
void* __cdecl ecxx_epk_lookup(const char* epk_name, const char* key) {
    ECXX_EPK_IMAGE* image;
    void* entry;
    if (epk_name == 0 || epk_name[0] == 0 || key == 0) {
        ecxx_error_set_not_found(epk_name, key);
        return 0;
    }
    ecxx_epk_trace_string("lookup_epk", epk_name);
    ecxx_epk_trace_string("lookup_key", key);
    image = ecxx_find_image(epk_name);
    if (image == 0) {
        image = ecxx_epk_lazy_load(epk_name);
        if (image != 0) ecxx_epk_trace_string("lazy_loaded", epk_name);
    }
    if (image == 0) {
        ecxx_error_set_not_found(epk_name, key);
        return 0;
    }
    entry = ecxx_lookup_export(image, ecxx_key_without_epk(epk_name, key));
    if (entry == 0) {
        ecxx_error_set_not_found(epk_name, key);
        return 0;
    }
    /* help+0x04/0x08 的索引都相对于当前 EPK 映像。尾跳转后不再回来，
       因此这里设置一次即可（跨 EPK 嵌套调用首版只保证单层）。 */
    g_current_image = image;
    ecxx_epk_trace("dispatch");
    ecxx_epk_trace(key);
    ecxx_epk_trace_hex("entry", (unsigned)(UINT_PTR)entry);
    return entry;
}

void __cdecl ecxx_epk_report_not_found(void) {
    ecxx_report_and_exit();
}

/* 供 naked 派发器调用：避免在汇编里直接写 `_ExitProcess@4` 的装饰名。 */
__attribute__((used, noinline)) static void __cdecl ecxx_exit_process(
    unsigned code) {
    ExitProcess(code);
}

/* 派发器：入口栈 [ret][cleanup][key][epk_name][arg1]...
 * 成功：把 arg1.. 下移 12B，恢复寄存器，`jmp` 到导出入口；目标方法
 *       `ret N` 返回原调用方并清理 N 字节形参。
 * 失败：写 stderr 后 ExitProcess(3)（不静默返回 0）。 */
__attribute__((naked)) void __cdecl ecxx_epk_dispatch(
    unsigned cleanup, const char* key, const char* epk_name) {
    __asm__ __volatile__(
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "pushl %esi\n\t"
        "pushl %edi\n\t"
        /* 入口布局：[ebp+8]=epk_name, +12=key, +16=cleanup, +20=arg1 */
        /* ecxx_epk_lookup(epk_name, key) */
        "pushl 12(%ebp)\n\t"
        "pushl 8(%ebp)\n\t"
        "calll _ecxx_epk_lookup\n\t"
        "addl $8, %esp\n\t"
        "testl %eax, %eax\n\t"
        "jne 1f\n\t"
        "calll _ecxx_epk_report_not_found\n\t"
        "pushl $3\n\t"
        "calll _ecxx_exit_process\n\t"
        "1:\n\t"
        "movl %eax, %edx\n\t"
        "cld\n\t"
        "leal 8(%ebp), %edi\n\t"
        "leal 20(%ebp), %esi\n\t"
        "movl 16(%ebp), %ecx\n\t"
        "rep movsb\n\t"
        "movl -4(%ebp), %edi\n\t"
        "movl -8(%ebp), %esi\n\t"
        "movl %ebp, %esp\n\t"
        "popl %ebp\n\t"
        "jmp *%edx\n\t");
}
