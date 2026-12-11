/* 由 ecxx 生成：DBWIN 调试输出转发（--debug-build 专用）。
 *
 * 被两个运行期桩共用：
 *   - scripts/stub/debug_runtime_stub.c（COFF 静态路径，link.exe 链接）
 *   - scripts/stub/loader_dbwin_stub.c（LinkImage loader 路径，随 loader
 *     .text/.rdata 合并）
 *
 * 背景：krnln 197 `输出调试文本` 与 spec `调试输出` 最终都走
 * OutputDebugStringA（ODS）。窗口/控制台只有 stderr 可见时看不到 ODS，
 * 因此本桩按 Windows 的 DBWIN 协议创建共享内存与两个事件，并起一个低
 * 优先级线程把本进程的 ODS 文本转发到 stdout：
 *
 *   mapping "DBWIN_BUFFER"               4096B，[0]=PID，[4..]=文本
 *   event   "DBWIN_BUFFER_READY"         手动重置，初始有信号（写者可写）
 *   event   "DBWIN_DATA_READY"           自动重置，初始无信号（数据就绪）
 *
 * 写者（ODS）：等 BUFFER_READY → 写 PID+文本 → SetEvent(DATA_READY)。
 * 监听者：等 DATA_READY → 读取 → SetEvent(BUFFER_READY)。
 *
 * 约定：
 *   * 第一个成功创建 mapping 的进程才是监听者。若 mapping 已存在
 *     （DebugView/IDE 或另一个 debug 产物占用），本进程不抢监听，写一行
 *     stderr 提示后降级（不阻塞启动）。
 *   * 只转发 PID == 本进程的消息，避免接收同会话其它进程的 ODS。
 *   * 全部状态放在调用方提供的 ECXX_DBWIN_CONTEXT 中，不使用静态变量，
 *     以便 loader 的 COFF 合并器接受（.data/.bss 必须为空）。
 *   * 不依赖 CRT：只用 kernel32。
 */
#ifndef ECXX_DBWIN_FORWARD_INC
#define ECXX_DBWIN_FORWARD_INC

#define ECXX_DBWIN_BUFFER_SIZE 4096u
#define ECXX_DBWIN_MAPPING_NAME "DBWIN_BUFFER"
#define ECXX_DBWIN_READY_NAME "DBWIN_BUFFER_READY"
#define ECXX_DBWIN_DATA_NAME "DBWIN_DATA_READY"

typedef struct {
    HANDLE mapping;
    HANDLE buffer_ready;
    HANDLE data_ready;
    void* buffer;
    HANDLE output;
    unsigned process_id;
    unsigned reserved;
    /* 启动握手：线程进入等待循环后置位，避免等待循环尚未就绪时
       连续 ODS 覆盖共享缓冲（`* A` 被下一条消息踩成 `* \xA1`）。 */
    HANDLE started;
} ECXX_DBWIN_CONTEXT;

/* 本文件生成的全部代码只依赖调用方传入的 ctx；loader 侧预留
   sizeof(ECXX_DBWIN_CONTEXT) 字节（当前 28B；loader 预留 64B 更宽松）。 */

static void ecxx_dbwin_close(HANDLE* handle) {
    if (*handle != 0 && *handle != INVALID_HANDLE_VALUE) {
        CloseHandle(*handle);
    }
    *handle = 0;
}

/* 占用/失败提示：stderr 一行 ASCII（GBK/UTF-8 下均为合法子集）。 */
static void ecxx_dbwin_note(const char* text) {
    HANDLE err = GetStdHandle((unsigned long)-12);
    DWORD written = 0;
    unsigned length = 0;
    if (err == 0 || err == INVALID_HANDLE_VALUE || text == 0) return;
    while (text[length] != 0) ++length;
    if (length != 0) WriteFile(err, text, length, &written, 0);
}

static DWORD WINAPI ecxx_dbwin_thread(void* parameter) {
    ECXX_DBWIN_CONTEXT* ctx = (ECXX_DBWIN_CONTEXT*)parameter;
    if (ctx->started != 0) SetEvent(ctx->started);
    for (;;) {
        const char* text;
        unsigned length = 0;
        unsigned pid;
        DWORD written = 0;
        if (WaitForSingleObject(ctx->data_ready, 0xFFFFFFFFu) !=
            WAIT_OBJECT_0) {
            break;
        }
        pid = *(volatile unsigned*)ctx->buffer;
        text = (const char*)ctx->buffer + 4;
        while (length + 1 < ECXX_DBWIN_BUFFER_SIZE && text[length] != 0) {
            ++length;
        }
        if (pid == ctx->process_id && length != 0 &&
            ctx->output != 0 && ctx->output != INVALID_HANDLE_VALUE) {
            WriteFile(ctx->output, text, length, &written, 0);
            if (text[length - 1] != '\n') {
                static const char kCrlf[3] = {'\r', '\n', 0};
                WriteFile(ctx->output, kCrlf, 2, &written, 0);
            }
        }
        SetEvent(ctx->buffer_ready);
    }
    return 0;
}

/* 返回值：1=已启动转发；0=创建失败（写 stderr 提示后降级）；
   -1=DBWIN 已被其它监听者占用（已写 stderr 提示，降级）。 */
static int ecxx_dbwin_start(ECXX_DBWIN_CONTEXT* ctx, HANDLE output) {
    unsigned char* raw = (unsigned char*)ctx;
    unsigned index;
    DWORD thread_id = 0;
    HANDLE thread;
    if (ctx == 0) return 0;
    for (index = 0; index < sizeof(ECXX_DBWIN_CONTEXT); ++index) {
        raw[index] = 0;
    }
    ctx->output = output;
    ctx->process_id = GetCurrentProcessId();
    ctx->mapping = CreateFileMappingA(
        INVALID_HANDLE_VALUE, 0, PAGE_READWRITE, 0, ECXX_DBWIN_BUFFER_SIZE,
        ECXX_DBWIN_MAPPING_NAME);
    if (ctx->mapping == 0) {
        ecxx_dbwin_note(
            "ecxx-debug: DBWIN forwarding unavailable; debug output stays "
            "on stderr/ODS.\r\n");
        return 0;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        ecxx_dbwin_close(&ctx->mapping);
        ecxx_dbwin_note(
            "ecxx-debug: DBWIN_BUFFER is in use; debug output is not "
            "forwarded to this console.\r\n");
        return -1;
    }
    ctx->buffer_ready = CreateEventA(
        0, 1, 1, ECXX_DBWIN_READY_NAME);
    ctx->data_ready = CreateEventA(
        0, 0, 0, ECXX_DBWIN_DATA_NAME);
    if (ctx->buffer_ready == 0 || ctx->data_ready == 0) {
        ecxx_dbwin_close(&ctx->buffer_ready);
        ecxx_dbwin_close(&ctx->data_ready);
        ecxx_dbwin_close(&ctx->mapping);
        ecxx_dbwin_note(
            "ecxx-debug: DBWIN forwarding unavailable; debug output stays "
            "on stderr/ODS.\r\n");
        return 0;
    }
    ctx->buffer = MapViewOfFile(
        ctx->mapping, FILE_MAP_ALL_ACCESS, 0, 0, ECXX_DBWIN_BUFFER_SIZE);
    if (ctx->buffer == 0) {
        ecxx_dbwin_close(&ctx->buffer_ready);
        ecxx_dbwin_close(&ctx->data_ready);
        ecxx_dbwin_close(&ctx->mapping);
        ecxx_dbwin_note(
            "ecxx-debug: DBWIN forwarding unavailable; debug output stays "
            "on stderr/ODS.\r\n");
        return 0;
    }
    ctx->started = CreateEventA(0, 1, 0, 0);
    thread = CreateThread(0, 0, ecxx_dbwin_thread, ctx, 0, &thread_id);
    if (thread == 0) {
        ecxx_dbwin_close(&ctx->started);
        ecxx_dbwin_close(&ctx->buffer_ready);
        ecxx_dbwin_close(&ctx->data_ready);
        ecxx_dbwin_close(&ctx->mapping);
        ctx->buffer = 0;
        ecxx_dbwin_note(
            "ecxx-debug: DBWIN forwarding unavailable; debug output stays "
            "on stderr/ODS.\r\n");
        return 0;
    }
    /* 等监听线程真正进入等待循环再返回，避免紧接的 ODS 与启动竞争。
       事件置位会临时提升等待线程优先级；线程本身用普通优先级。 */
    if (ctx->started != 0) {
        (void)WaitForSingleObject(ctx->started, 5000);
        ecxx_dbwin_close(&ctx->started);
    }
    SetThreadPriority(thread, THREAD_PRIORITY_NORMAL);
    ecxx_dbwin_close(&thread);
    return 1;
}

#endif /* ECXX_DBWIN_FORWARD_INC */
