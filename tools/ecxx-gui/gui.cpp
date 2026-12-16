// ecxx-gui — 原生 Win32 拖放界面。
//
// 布局固定像素（96DPI 可接受）：
//   ① e2t 拖放区 / ② t2e 拖放区 / ③ 编译拖放区（含 EXE/DLL/EC/EPK 单选）
//   / ④ 测试拖放区 / 日志 / 状态栏。
// 所有任务经工作线程调用 ecxx.exe，UI 线程用 PeekMessage 泵消息，
// 完成时通过 WM_APP 消息回到 UI 线程追加日志。
#include "gui.h"

#include "command.h"
#include "process.h"

#include <shellapi.h>

#include <cwchar>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace ecxxgui {
namespace {

constexpr wchar_t kWindowClass[] = L"EcxxGuiDropWindow";
constexpr wchar_t kWindowTitle[] = L"ecxx 拖放工具";
constexpr UINT kMsgRunDone = WM_APP + 1;
constexpr UINT kMsgRunOutput = WM_APP + 2;

// 固定像素布局，窗口大小不可调整：去掉可调边框与最大化按钮，
// 只保留标题栏/最小化/关闭（等价 WS_OVERLAPPEDWINDOW 去掉
// WS_THICKFRAME 与 WS_MAXIMIZEBOX）。
constexpr DWORD kWindowStyle =
    WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
constexpr int kClientWidth = 800;
constexpr int kClientHeight = 796;

constexpr int kIdRadioExe = 1001;
constexpr int kIdRadioDll = 1002;
constexpr int kIdRadioEc = 1003;
constexpr int kIdRadioEpk = 1004;
constexpr int kIdModeNormal = 1005;
constexpr int kIdModeIndependent = 1006;
constexpr int kIdModeStatic = 1007;
constexpr int kIdClearLog = 1010;
constexpr int kIdLog = 1011;
constexpr int kIdStatus = 1012;

// 拖放区域索引。
constexpr int kZoneE2t = 0;
constexpr int kZoneT2e = 1;
constexpr int kZoneCompile = 2;
constexpr int kZoneTest = 3;
constexpr int kZoneCount = 4;

struct AppState {
    HINSTANCE instance = nullptr;
    HWND hwnd = nullptr;
    HWND log = nullptr;
    HWND status = nullptr;
    HWND clear_button = nullptr;
    HWND radios[4] = {nullptr, nullptr, nullptr, nullptr};
    HWND mode_radios[3] = {nullptr, nullptr, nullptr};
    RECT zones[kZoneCount]{};
    int compile_header_y = 0;
    int selected_kind = 0;  // 0=EXE 1=DLL 2=EC 3=EPK
    int selected_mode = 0;  // 0=普通 1=独立 2=静态
    bool busy = false;
    HFONT font = nullptr;
    std::wstring ecxx_path;
    std::shared_ptr<ProcessRunner> runner;
    std::thread worker;
};

AppState* state_of(HWND hwnd) {
    return reinterpret_cast<AppState*>(
        GetWindowLongPtrW(hwnd, GWLP_USERDATA));
}

CompileKind compile_kind_of(int index) {
    switch (index) {
        case 1: return CompileKind::Dll;
        case 2: return CompileKind::Ec;
        case 3: return CompileKind::Epk;
        default: return CompileKind::Exe;
    }
}

const wchar_t* compile_kind_name(int index) {
    switch (index) {
        case 1: return L"DLL";
        case 2: return L"EC";
        case 3: return L"EPK";
        default: return L"EXE";
    }
}

CompileMode compile_mode_of(int index) {
    switch (index) {
        case 1: return CompileMode::Independent;
        case 2: return CompileMode::Static;
        default: return CompileMode::Normal;
    }
}

// 目录名（目录输入）或文件词干（.e 输入）是否以 .txt 结尾。
// 与 compile_output_path 的产物命名规则保持一致。
bool is_text_project_input(const std::wstring& path) {
    const TargetInfo target = classify_target(path);
    const std::wstring& name = target.kind == TargetKind::Directory
                                   ? target.name
                                   : target.stem;
    constexpr std::size_t kTxtLength = 4;  // L".txt"
    return name.size() > kTxtLength &&
           _wcsicmp(name.c_str() + name.size() - kTxtLength, L".txt") == 0;
}

// 编译区状态栏：编译方式仅 EXE/DLL 可用。
std::wstring compile_status_text(const AppState& state) {
    std::wstring text = std::wstring(L"编译类型：") +
                        compile_kind_name(state.selected_kind);
    if (state.selected_kind <= 1) {
        text += L"，";
        text += compile_mode_name(compile_mode_of(state.selected_mode));
    }
    if (state.selected_kind == 2 || state.selected_kind == 3) {
        text += L"；仅 EXE/DLL 支持编译方式";
    }
    return text;
}

// 由客户区尺寸换算固定窗口的外框尺寸（含标题栏/边框）。
void fixed_window_size(LONG* width, LONG* height) {
    RECT rect{0, 0, kClientWidth, kClientHeight};
    AdjustWindowRectEx(&rect, kWindowStyle, FALSE, 0);
    *width = rect.right - rect.left;
    *height = rect.bottom - rect.top;
}

std::wstring environment_variable(const wchar_t* name) {
    const DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) return std::wstring();
    std::wstring value(needed, L'\0');
    const DWORD written =
        GetEnvironmentVariableW(name, value.data(), needed);
    if (written == 0 || written >= needed) return std::wstring();
    value.resize(written);
    return value;
}

std::wstring module_path() {
    std::vector<wchar_t> buffer(MAX_PATH);
    for (int attempt = 0; attempt < 8; ++attempt) {
        const DWORD length = GetModuleFileNameW(
            nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) return std::wstring();
        if (length < buffer.size()) {
            return std::wstring(buffer.data(), length);
        }
        buffer.resize(buffer.size() * 2);
    }
    return std::wstring();
}

std::wstring multibyte_to_wide(UINT code_page, DWORD flags,
                               const char* data, int size) {
    if (size <= 0) return std::wstring();
    const int needed = MultiByteToWideChar(code_page, flags, data, size,
                                           nullptr, 0);
    if (needed <= 0) return std::wstring();
    std::wstring result(static_cast<std::size_t>(needed), L'\0');
    const int written = MultiByteToWideChar(code_page, flags, data, size,
                                            result.data(), needed);
    if (written <= 0) return std::wstring();
    result.resize(static_cast<std::size_t>(written));
    return result;
}

// 逐行解码：ecxx 输出 UTF-8，链接器等子进程可能混入 ANSI 代码页。
std::wstring decode_process_output(const std::string& raw) {
    std::wstring result;
    std::size_t start = 0;
    while (start < raw.size()) {
        std::size_t newline = raw.find('\n', start);
        if (newline == std::string::npos) newline = raw.size();
        const std::size_t length = newline - start;
        std::wstring line = multibyte_to_wide(
            CP_UTF8, MB_ERR_INVALID_CHARS, raw.data() + start,
            static_cast<int>(length));
        if (line.empty() && length > 0) {
            line = multibyte_to_wide(CP_ACP, 0, raw.data() + start,
                                     static_cast<int>(length));
        }
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        result += line;
        result += L"\r\n";
        if (newline == raw.size()) break;
        start = newline + 1;
    }
    return result;
}

void append_log(AppState& state, const std::wstring& text) {
    if (state.log == nullptr) return;
    const int length = GetWindowTextLengthW(state.log);
    SendMessageW(state.log, EM_SETREADONLY, FALSE, 0);
    SendMessageW(state.log, EM_SETSEL, static_cast<WPARAM>(length),
                 static_cast<LPARAM>(length));
    SendMessageW(state.log, EM_REPLACESEL, FALSE,
                 reinterpret_cast<LPARAM>(text.c_str()));
    SendMessageW(state.log, EM_SETREADONLY, TRUE, 0);
    SendMessageW(state.log, EM_SCROLLCARET, 0, 0);
}

void set_status(AppState& state, const std::wstring& text) {
    if (state.status != nullptr) {
        SetWindowTextW(state.status, text.c_str());
    }
}

void update_mode_enabled(AppState& state) {
    // 编译方式仅 EXE/DLL 可用；EC/EPK 禁用。
    const BOOL enabled =
        (!state.busy && state.selected_kind <= 1) ? TRUE : FALSE;
    for (HWND radio : state.mode_radios) {
        if (radio != nullptr) EnableWindow(radio, enabled);
    }
}

void set_busy(AppState& state, bool busy) {
    state.busy = busy;
    for (HWND radio : state.radios) {
        if (radio != nullptr) EnableWindow(radio, busy ? FALSE : TRUE);
    }
    if (state.clear_button != nullptr) {
        EnableWindow(state.clear_button, busy ? FALSE : TRUE);
    }
    update_mode_enabled(state);
    if (state.hwnd != nullptr) {
        DragAcceptFiles(state.hwnd, busy ? FALSE : TRUE);
        InvalidateRect(state.hwnd, nullptr, TRUE);
    }
}

void join_worker(AppState& state) {
    if (state.worker.joinable()) state.worker.join();
}

std::wstring compile_zone_detail(const AppState& state) {
    // .e 文件输入：输出同目录 <词干>.<ext>；文本工程目录：与 t2e 一致
    // 输出到工程目录的上一层 <目录名>.<ext>。
    switch (state.selected_kind) {
        case 1:
            return L"拖入 .e 文件或文本工程目录；.e 输出同目录 <词干>.dll，"
                   L"目录输出上层 <目录名>.dll（DLL 由工程类型决定）";
        case 2:
            return L"拖入模块 .e 文件或工程目录；调用 ecxx ec，"
                   L".e 输出同目录 <词干>.ec，目录输出上层 <目录名>.ec";
        case 3:
            return L"拖入模块 .e 文件、模块工程目录或 .ec 文件；"
                   L"调用 ecxx epk，输出同目录/上层 <名>.epk，"
                   L"并写出声明 .ec";
        default:
            return L"拖入 .e 文件或文本工程目录；.e 输出同目录 <词干>.exe，"
                   L"目录输出上层 <目录名>.exe";
    }
}

void draw_zone(HDC dc, const RECT& rect, const std::wstring& title,
               const std::wstring& detail) {
    FillRect(dc, &rect, GetSysColorBrush(COLOR_WINDOW));
    FrameRect(dc, &rect, GetSysColorBrush(COLOR_3DSHADOW));

    RECT text_rect = rect;
    InflateRect(&text_rect, -10, -8);

    RECT title_rect = text_rect;
    SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    DrawTextW(dc, title.c_str(), -1, &title_rect,
              DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);

    RECT title_size = text_rect;
    DrawTextW(dc, title.c_str(), -1, &title_size,
              DT_LEFT | DT_TOP | DT_SINGLELINE | DT_CALCRECT | DT_NOPREFIX);

    RECT detail_rect = text_rect;
    detail_rect.top = title_size.bottom + 3;
    SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));
    DrawTextW(dc, detail.c_str(), -1, &detail_rect,
              DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
}

void layout(AppState& state) {
    if (state.hwnd == nullptr) return;
    RECT client{};
    GetClientRect(state.hwnd, &client);
    const int width = client.right;
    const int height = client.bottom;
    const int margin = 12;
    const int gap = 8;
    const int zone_height = 64;
    const int header_height = 56;  // 两行：编译输出类型 / 编译方式

    int cursor = margin;
    state.zones[kZoneE2t] = {margin, cursor, width - margin,
                             cursor + zone_height};
    cursor += zone_height + gap;
    state.zones[kZoneT2e] = {margin, cursor, width - margin,
                             cursor + zone_height};
    cursor += zone_height + gap;

    state.compile_header_y = cursor;
    state.zones[kZoneCompile] = {margin, cursor + header_height,
                                 width - margin,
                                 cursor + header_height + zone_height};
    cursor += header_height + zone_height + gap;

    state.zones[kZoneTest] = {margin, cursor, width - margin,
                              cursor + zone_height};
    cursor += zone_height + gap;

    const int log_label_height = 22;
    const int log_top = cursor + log_label_height;
    const int status_height = 24;
    const int button_height = 26;
    const int button_width = 96;
    const int bottom = height - margin;
    int log_bottom = bottom - status_height - gap - button_height - gap;
    if (log_bottom < log_top + 60) log_bottom = log_top + 60;

    if (state.log != nullptr) {
        MoveWindow(state.log, margin, log_top, width - 2 * margin,
                   log_bottom - log_top, TRUE);
    }
    if (state.clear_button != nullptr) {
        MoveWindow(state.clear_button, width - margin - button_width,
                   log_bottom + gap, button_width, button_height, TRUE);
    }
    if (state.status != nullptr) {
        MoveWindow(state.status, margin, height - margin - status_height,
                   width - 2 * margin, status_height, TRUE);
    }

    const int type_row_y = state.compile_header_y + 3;
    int radio_x = margin + 112;
    const int widths[4] = {58, 58, 48, 58};
    for (int index = 0; index < 4; ++index) {
        if (state.radios[index] != nullptr) {
            MoveWindow(state.radios[index], radio_x, type_row_y,
                       widths[index], 22, TRUE);
        }
        radio_x += widths[index];
    }

    const int mode_row_y = state.compile_header_y + 30;
    int mode_x = margin + 112;
    const int mode_widths[3] = {72, 72, 72};
    for (int index = 0; index < 3; ++index) {
        if (state.mode_radios[index] != nullptr) {
            MoveWindow(state.mode_radios[index], mode_x, mode_row_y,
                       mode_widths[index], 22, TRUE);
        }
        mode_x += mode_widths[index];
    }
}

void paint_window(AppState& state, HDC dc) {
    RECT client{};
    GetClientRect(state.hwnd, &client);
    FillRect(dc, &client, GetSysColorBrush(COLOR_BTNFACE));

    HGDIOBJ old_font = SelectObject(dc, state.font);
    SetBkMode(dc, TRANSPARENT);

    draw_zone(dc, state.zones[kZoneE2t],
              L"① e2t    .e 文件 → 文本工程目录",
              L"拖入单个 .e 文件；默认输出：<所在目录>\\<词干>.txt");
    draw_zone(dc, state.zones[kZoneT2e],
              L"② t2e    文本工程目录 → .e 文件",
              L"拖入文本工程文件夹；默认输出："
              L"<工程目录的父目录>\\<目录名>.e；"
              L"易模块工程（程序类型 1000）自动加 --module-decls");
    draw_zone(dc, state.zones[kZoneCompile],
              L"③ 编译    .e / 文本工程 / 模块 → EXE / DLL / EC / EPK",
              compile_zone_detail(state));
    draw_zone(dc, state.zones[kZoneTest],
              L"④ 测试    .e / 文本工程 → 严格检查 + 调试运行",
              L"拖入 .e 文件或文本工程目录；先严格检查，有错误只报错不运行；"
              L"通过后编译并运行到程序退出（窗口程序可登录/进主界面），"
              L"程序输出显示在日志");

    RECT header{12, state.compile_header_y + 5, 118,
                state.compile_header_y + 25};
    SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    DrawTextW(dc, L"编译输出类型：", -1, &header,
              DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);

    RECT mode_header{12, state.compile_header_y + 32, 118,
                     state.compile_header_y + 52};
    SetTextColor(dc,
                 GetSysColor(state.selected_kind <= 1 ? COLOR_WINDOWTEXT
                                                      : COLOR_GRAYTEXT));
    DrawTextW(dc, L"编译方式：", -1, &mode_header,
              DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);

    RECT log_label{12, state.zones[kZoneTest].bottom + 2, 80,
                   state.zones[kZoneTest].bottom + 20};
    DrawTextW(dc, L"日志", -1, &log_label,
              DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);

    SelectObject(dc, old_font);
}

void start_plan(AppState& state, const CommandPlan& plan,
                const std::wstring& label, bool note_epk) {
    if (!plan.ok) {
        append_log(state, L"[错误] " + plan.error + L"\r\n");
        set_status(state, L"输入类型或环境不符，未执行");
        return;
    }

    if (is_directory_path(plan.output_path)) {
        append_log(state,
                   L"[提示] 输出目录已存在，ecxx 将写入并覆盖同名文件：\r\n  " +
                       plan.output_path + L"\r\n");
    } else if (path_exists(plan.output_path)) {
        append_log(state,
                   L"[提示] 输出文件已存在，将被覆盖（以 ecxx 语义为准）：\r\n  " +
                       plan.output_path + L"\r\n");
    }
    if (note_epk) {
        append_log(state,
                   L"[提示] epk 还会写出同名声明 .ec；GUI 未自动加 --force，"
                   L"目标已存在时由 ecxx 自身保护。\r\n");
    }

    append_log(state, L"> " + plan.command_line + L"\r\n");
    set_status(state, L"正在执行 " + label + L" …");

    state.runner = std::make_shared<ProcessRunner>();
    std::wstring error;
    if (!state.runner->start(plan.ecxx_path, plan.command_line,
                             plan.working_dir, error)) {
        append_log(state, L"[错误] " + error + L"\r\n");
        state.runner.reset();
        set_status(state, L"启动子进程失败");
        return;
    }

    set_busy(state, true);
    HWND hwnd = state.hwnd;
    std::shared_ptr<ProcessRunner> runner = state.runner;
    state.worker = std::thread([hwnd, runner]() {
        // 增量读取：每收到一块字节就按 '\n' 切成完整行，解码后 PostMessage
        // 到 UI 线程；残余不足一行的部分留到 EOF 再发。
        std::string pending;
        auto emit_line = [hwnd](const std::string& line) {
            // 与整体 decode_process_output 保持一致：空行也输出一个换行；
            // 极端不可解码的行退回空行，不丢行数。
            std::wstring text =
                line.empty() ? std::wstring(L"\r\n")
                             : decode_process_output(line);
            if (text.empty()) text = L"\r\n";
            auto* payload = new std::wstring(text);
            if (PostMessageW(hwnd, kMsgRunOutput, 0,
                             reinterpret_cast<LPARAM>(payload)) == 0) {
                delete payload;
            }
        };
        ProcessOutcome outcome = runner->wait(
            [&pending, &emit_line](const char* data, std::size_t size) {
                pending.append(data, size);
                std::size_t start = 0;
                for (;;) {
                    const std::size_t newline = pending.find('\n', start);
                    if (newline == std::string::npos) break;
                    emit_line(pending.substr(start, newline - start));
                    start = newline + 1;
                }
                if (start > 0) pending.erase(0, start);
            });
        if (!pending.empty()) emit_line(pending);
        auto* payload = new ProcessOutcome(std::move(outcome));
        if (PostMessageW(hwnd, kMsgRunDone, 0,
                         reinterpret_cast<LPARAM>(payload)) == 0) {
            delete payload;
        }
    });
}

void finish_run(AppState& state, const ProcessOutcome& outcome) {
    set_busy(state, false);

    if (!outcome.started) {
        append_log(state,
                   L"[错误] " +
                       (outcome.error.empty() ? std::wstring(L"子进程未启动")
                                              : outcome.error) +
                       L"\r\n");
        set_status(state, L"启动失败");
        state.runner.reset();
        return;
    }

    // 子进程输出已由 kMsgRunOutput 实时追加；这里不再重复追加
    // outcome.output（保留其累积仅作结束兜底/兼容）。
    if (!outcome.error.empty()) {
        append_log(state, L"[错误] " + outcome.error + L"\r\n");
    }

    if (outcome.exit_code_known) {
        const std::wstring code = std::to_wstring(outcome.exit_code);
        if (outcome.exit_code == 0) {
            append_log(state, L"[成功] 退出码 0\r\n");
            set_status(state, L"完成（退出码 0）");
        } else {
            append_log(state, L"[失败] 退出码 " + code + L"\r\n");
            set_status(state, L"失败（退出码 " + code + L"）");
        }
    } else {
        set_status(state, L"已结束，但无法读取退出码");
    }
    state.runner.reset();
}

void start_e2t(AppState& state, const std::wstring& path) {
    start_plan(state, plan_e2t(state.ecxx_path, path), L"e2t", false);
}

void start_t2e(AppState& state, const std::wstring& path) {
    const TargetInfo target = classify_target(path);
    if (target.kind == TargetKind::Directory &&
        target.parent == target.path) {
        append_log(state,
                   L"[提示] 工程目录是驱动器/共享根，无法再上一级；"
                   L"输出写在根目录 project.e。\r\n");
    }
    const std::wstring base = default_t2e_output(target.path);
    const CommandPlan plan = plan_t2e(state.ecxx_path, path);
    if (plan.ok && plan.output_path != base) {
        append_log(state,
                   L"[提示] 目标已存在，t2e 不覆盖，改用副本名：\r\n  " +
                       plan.output_path + L"\r\n");
    }
    if (plan.ok && !plan.args.empty() &&
        plan.args.back() == L"--module-decls") {
        append_log(state,
                   L"[提示] 易模块工程（程序类型 1000）：自动使用 "
                   L"--module-decls，只写依赖模块公开声明（IDE 可打开）。\r\n");
    }
    start_plan(state, plan, L"t2e", false);
}

void start_compile(AppState& state, const std::wstring& path) {
    const CompileKind kind = compile_kind_of(state.selected_kind);
    // 编译方式仅 EXE/DLL 生效；EC/EPK 按普通方式拼装（并被规划层忽略）。
    const bool mode_applicable = state.selected_kind <= 1;
    const CompileMode mode =
        mode_applicable ? compile_mode_of(state.selected_mode)
                        : CompileMode::Normal;
    std::wstring label =
        std::wstring(compile_kind_name(state.selected_kind)) + L" 编译";
    if (kind == CompileKind::Epk) label = L"EPK 打包";
    if (mode != CompileMode::Normal) {
        label += L"（" + std::wstring(compile_mode_name(mode)) + L"）";
    }
    if ((kind == CompileKind::Exe || kind == CompileKind::Dll) &&
        is_text_project_input(path)) {
        append_log(state,
                   L"[提示] 文本工程编译输出去掉 .txt 后缀"
                   L"（<名>.exe / .dll），避免应用按 exe 名拒绝启动；"
                   L"若同名非 .txt 产物已存在将被覆盖。\r\n");
    }
    start_plan(state,
               plan_compile(state.ecxx_path, path, kind, false, mode), label,
               kind == CompileKind::Epk);
}

void start_test(AppState& state, const std::wstring& path) {
    start_plan(state, plan_test(state.ecxx_path, path), L"测试", false);
}

void handle_drop(AppState& state, int zone, const std::wstring& path) {
    switch (zone) {
        case kZoneE2t: start_e2t(state, path); break;
        case kZoneT2e: start_t2e(state, path); break;
        case kZoneCompile: start_compile(state, path); break;
        case kZoneTest: start_test(state, path); break;
        default: break;
    }
}

void on_drop_files(AppState& state, HDROP drop) {
    POINT point{};
    DragQueryPoint(drop, &point);

    const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
    std::wstring path;
    if (count >= 1) {
        const UINT length = DragQueryFileW(drop, 0, nullptr, 0);
        if (length > 0) {
            std::wstring buffer(static_cast<std::size_t>(length) + 1, L'\0');
            const UINT copied = DragQueryFileW(
                drop, 0, buffer.data(), length + 1);
            buffer.resize(copied);
            path = buffer;
        }
    }
    DragFinish(drop);

    if (state.busy) {
        append_log(state, L"[提示] 正在执行任务，已忽略本次拖放。\r\n");
        return;
    }
    if (count == 0) return;
    if (count > 1) {
        append_log(state, L"[提示] 一次只支持拖入一个文件或文件夹。\r\n");
        set_status(state, L"一次只能拖入一个目标");
        return;
    }

    int zone = -1;
    for (int index = 0; index < kZoneCount; ++index) {
        if (PtInRect(&state.zones[index], point)) {
            zone = index;
            break;
        }
    }
    if (zone < 0) {
        append_log(state,
                   L"[提示] 请把项目拖到 ① e2t / ② t2e / ③ 编译 / ④ 测试 "
                   L"区域内。\r\n");
        set_status(state, L"拖放位置不在任何区域内");
        return;
    }
    handle_drop(state, zone, path);
}

bool create_controls(AppState& state) {
    HINSTANCE instance = state.instance;
    auto create = [&](const wchar_t* class_name, const wchar_t* text,
                      DWORD style, DWORD extended_style, int id) -> HWND {
        return CreateWindowExW(
            extended_style, class_name, text,
            WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, state.hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance,
            nullptr);
    };

    const DWORD radio_style =
        WS_TABSTOP | BS_AUTORADIOBUTTON;
    state.radios[0] = create(L"BUTTON", L"EXE", radio_style | WS_GROUP,
                             0, kIdRadioExe);
    state.radios[1] = create(L"BUTTON", L"DLL", radio_style, 0, kIdRadioDll);
    state.radios[2] = create(L"BUTTON", L"EC", radio_style, 0, kIdRadioEc);
    state.radios[3] = create(L"BUTTON", L"EPK", radio_style, 0, kIdRadioEpk);
    // 第一个编译方式单选必须另起一组（WS_GROUP），否则会和类型单选互斥。
    state.mode_radios[0] = create(L"BUTTON", L"普通编译",
                                  radio_style | WS_GROUP, 0, kIdModeNormal);
    state.mode_radios[1] = create(L"BUTTON", L"独立编译", radio_style, 0,
                                  kIdModeIndependent);
    state.mode_radios[2] = create(L"BUTTON", L"静态编译", radio_style, 0,
                                  kIdModeStatic);
    state.log = create(L"EDIT", L"",
                       WS_TABSTOP | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE |
                           ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL,
                       WS_EX_CLIENTEDGE, kIdLog);
    state.clear_button = create(L"BUTTON", L"清空日志",
                                WS_TABSTOP | BS_PUSHBUTTON, 0, kIdClearLog);
    state.status = create(L"STATIC", L"就绪", SS_LEFT | SS_NOPREFIX, 0,
                          kIdStatus);

    if (state.radios[0] == nullptr || state.radios[1] == nullptr ||
        state.radios[2] == nullptr || state.radios[3] == nullptr ||
        state.mode_radios[0] == nullptr || state.mode_radios[1] == nullptr ||
        state.mode_radios[2] == nullptr || state.log == nullptr ||
        state.clear_button == nullptr || state.status == nullptr) {
        return false;
    }

    state.font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    for (HWND control :
         {state.radios[0], state.radios[1], state.radios[2],
          state.radios[3], state.mode_radios[0], state.mode_radios[1],
          state.mode_radios[2], state.log, state.clear_button, state.status}) {
        SendMessageW(control, WM_SETFONT,
                     reinterpret_cast<WPARAM>(state.font), TRUE);
    }
    SendMessageW(state.log, EM_SETLIMITTEXT,
                 static_cast<WPARAM>(16u * 1024u * 1024u), 0);
    SendMessageW(state.radios[0], BM_SETCHECK, BST_CHECKED, 0);
    SendMessageW(state.mode_radios[0], BM_SETCHECK, BST_CHECKED, 0);
    return true;
}

LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam,
                             LPARAM lparam) {
    switch (message) {
        case WM_CREATE: {
            auto* state = new AppState();
            state->instance =
                reinterpret_cast<CREATESTRUCTW*>(lparam)->hInstance;
            state->hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                              reinterpret_cast<LONG_PTR>(state));
            if (!create_controls(*state)) return -1;
            // 从系统菜单移除「大小」「最大化」，双击标题栏也不能最大化。
            if (HMENU menu = GetSystemMenu(hwnd, FALSE)) {
                DeleteMenu(menu, SC_SIZE, MF_BYCOMMAND);
                DeleteMenu(menu, SC_MAXIMIZE, MF_BYCOMMAND);
            }
            DragAcceptFiles(hwnd, TRUE);
            layout(*state);

            const std::wstring executable = module_path();
            const std::wstring exe_dir = parent_directory(executable);
            state->ecxx_path = locate_ecxx(
                exe_dir, environment_variable(L"PATH"));

            append_log(*state,
                       L"ecxx 拖放工具已启动。\r\n");
            if (state->ecxx_path.empty()) {
                append_log(*state,
                           L"[错误] 未找到 ecxx.exe：请把它放到本程序同目录"
                           L"（或开发树 build 目录 / PATH）。\r\n");
                set_status(*state, L"未找到 ecxx.exe");
            } else {
                append_log(*state,
                           L"ecxx.exe：" + state->ecxx_path + L"\r\n");
                set_status(*state, L"就绪");
            }
            append_log(*state,
                       L"拖放规则：① 仅 .e 文件；② 仅文本工程目录；"
                       L"③ .e 文件 / 工程目录（EPK 也接受模块 .e、.ec）；"
                       L"④ .e 文件 / 文本工程目录。\r\n");
            return 0;
        }
        case WM_SIZE:
            if (state_of(hwnd) != nullptr) layout(*state_of(hwnd));
            return 0;
        case WM_GETMINMAXINFO: {
            // 最小/最大跟踪尺寸都钳到固定窗口尺寸，拖拽边框或系统命令
            // 都无法改变大小。
            auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
            LONG width = 0;
            LONG height = 0;
            fixed_window_size(&width, &height);
            info->ptMinTrackSize.x = width;
            info->ptMinTrackSize.y = height;
            info->ptMaxTrackSize.x = width;
            info->ptMaxTrackSize.y = height;
            return 0;
        }
        case WM_SYSCOMMAND: {
            // 兜底：即使系统菜单/快捷键仍触发，也拒绝调整大小与最大化。
            const WPARAM command = wparam & 0xFFF0;
            if (command == SC_SIZE || command == SC_MAXIMIZE) return 0;
            break;
        }
        case WM_PAINT: {
            AppState* state = state_of(hwnd);
            PAINTSTRUCT paint{};
            HDC dc = BeginPaint(hwnd, &paint);
            if (state != nullptr) paint_window(*state, dc);
            EndPaint(hwnd, &paint);
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            AppState* state = state_of(hwnd);
            HDC dc = reinterpret_cast<HDC>(wparam);
            HWND control = reinterpret_cast<HWND>(lparam);
            if (state != nullptr && control == state->log) {
                SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
                SetBkColor(dc, GetSysColor(COLOR_WINDOW));
                return reinterpret_cast<LRESULT>(
                    GetSysColorBrush(COLOR_WINDOW));
            }
            SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
            SetBkColor(dc, GetSysColor(COLOR_BTNFACE));
            return reinterpret_cast<LRESULT>(
                GetSysColorBrush(COLOR_BTNFACE));
        }
        case WM_DROPFILES: {
            AppState* state = state_of(hwnd);
            if (state != nullptr) {
                on_drop_files(*state, reinterpret_cast<HDROP>(wparam));
            } else {
                DragFinish(reinterpret_cast<HDROP>(wparam));
            }
            return 0;
        }
        case WM_COMMAND: {
            AppState* state = state_of(hwnd);
            if (state == nullptr) break;
            const int id = LOWORD(wparam);
            const int code = HIWORD(wparam);
            if (id >= kIdRadioExe && id <= kIdRadioEpk &&
                code == BN_CLICKED) {
                state->selected_kind = id - kIdRadioExe;
                update_mode_enabled(*state);
                if (!state->busy) {
                    set_status(*state, compile_status_text(*state));
                }
                InvalidateRect(hwnd, nullptr, TRUE);
                return 0;
            }
            if (id >= kIdModeNormal && id <= kIdModeStatic &&
                code == BN_CLICKED) {
                state->selected_mode = id - kIdModeNormal;
                if (!state->busy) {
                    set_status(*state, compile_status_text(*state));
                }
                return 0;
            }
            if (id == kIdClearLog && code == BN_CLICKED) {
                SetWindowTextW(state->log, L"");
                set_status(*state, L"日志已清空");
                return 0;
            }
            break;
        }
        case kMsgRunOutput: {
            AppState* state = state_of(hwnd);
            std::unique_ptr<std::wstring> text(
                reinterpret_cast<std::wstring*>(lparam));
            if (state == nullptr || !text) return 0;
            append_log(*state, *text);
            return 0;
        }
        case kMsgRunDone: {
            AppState* state = state_of(hwnd);
            auto* payload =
                reinterpret_cast<ProcessOutcome*>(lparam);
            std::unique_ptr<ProcessOutcome> outcome(payload);
            if (state == nullptr) return 0;
            join_worker(*state);
            if (outcome) finish_run(*state, *outcome);
            return 0;
        }
        case WM_CLOSE: {
            AppState* state = state_of(hwnd);
            if (state != nullptr && state->busy) {
                append_log(*state,
                           L"[提示] 正在终止子进程并退出…\r\n");
                if (state->runner) state->runner->terminate();
                join_worker(*state);
                MSG pending{};
                while (PeekMessageW(&pending, hwnd, kMsgRunDone,
                                    kMsgRunOutput, PM_REMOVE) != 0) {
                    if (pending.message == kMsgRunOutput) {
                        delete reinterpret_cast<std::wstring*>(
                            pending.lParam);
                    } else {
                        delete reinterpret_cast<ProcessOutcome*>(
                            pending.lParam);
                    }
                }
            }
            DestroyWindow(hwnd);
            return 0;
        }
        case WM_DESTROY: {
            AppState* state = state_of(hwnd);
            DragAcceptFiles(hwnd, FALSE);
            if (state != nullptr) {
                join_worker(*state);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
                delete state;
            }
            PostQuitMessage(0);
            return 0;
        }
        default:
            break;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

}  // namespace

int run_gui(HINSTANCE instance, int show_command) {
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = window_proc;
    window_class.hInstance = instance;
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    window_class.hbrBackground =
        reinterpret_cast<HBRUSH>(static_cast<INT_PTR>(COLOR_BTNFACE) + 1);
    window_class.lpszClassName = kWindowClass;

    if (RegisterClassExW(&window_class) == 0 &&
        GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return 1;
    }

    LONG window_width = 0;
    LONG window_height = 0;
    fixed_window_size(&window_width, &window_height);
    HWND hwnd = CreateWindowExW(
        0, kWindowClass, kWindowTitle, kWindowStyle, CW_USEDEFAULT,
        CW_USEDEFAULT, window_width, window_height, nullptr, nullptr, instance,
        nullptr);
    if (hwnd == nullptr) return 1;

    ShowWindow(hwnd, show_command);
    UpdateWindow(hwnd);

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return static_cast<int>(message.wParam);
}

}  // namespace ecxxgui
