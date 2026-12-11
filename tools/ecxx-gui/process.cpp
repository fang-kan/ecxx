#include "process.h"

#include <string>
#include <vector>

namespace ecxxgui {
namespace {

std::wstring format_win32_error(DWORD code) {
    LPWSTR buffer = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
            FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    std::wstring message;
    if (length != 0 && buffer != nullptr) {
        message.assign(buffer, length);
        while (!message.empty() &&
               (message.back() == L'\r' || message.back() == L'\n')) {
            message.pop_back();
        }
        LocalFree(buffer);
    }
    if (message.empty()) {
        message = L"错误码 " + std::to_wstring(code);
    }
    return message;
}

void close_handle(HANDLE& handle) {
    if (handle != nullptr && handle != INVALID_HANDLE_VALUE) {
        CloseHandle(handle);
    }
    handle = nullptr;
}

}  // namespace

ProcessRunner::~ProcessRunner() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        // 若进程仍存活，关闭作业对象会按 KILL_ON_JOB_CLOSE 杀死它。
        close_handle(job_);
        close_handle(process_);
    }
    close_handle(read_pipe_);
}

bool ProcessRunner::start(const std::wstring& application,
                          const std::wstring& command_line,
                          const std::wstring& working_dir,
                          std::wstring& error) {
    if (process_ != nullptr) {
        error = L"进程已经在运行。";
        return false;
    }

    SECURITY_ATTRIBUTES security{};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;

    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (CreatePipe(&read_pipe, &write_pipe, &security, 0) == 0) {
        error = L"创建管道失败：" +
                format_win32_error(GetLastError());
        return false;
    }
    if (SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0) == 0) {
        error = L"配置管道失败：" + format_win32_error(GetLastError());
        close_handle(read_pipe);
        close_handle(write_pipe);
        return false;
    }

    // stdin 指向 NUL，避免子进程继承本进程的（可能无效的）标准输入。
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ,
                             FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
                             OPEN_EXISTING, 0, nullptr);
    if (nul == INVALID_HANDLE_VALUE) {
        error = L"打开 NUL 设备失败：" +
                format_win32_error(GetLastError());
        close_handle(read_pipe);
        close_handle(write_pipe);
        return false;
    }

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    startup.hStdInput = nul;
    startup.hStdOutput = write_pipe;
    startup.hStdError = write_pipe;

    std::vector<wchar_t> mutable_command(command_line.begin(),
                                         command_line.end());
    mutable_command.push_back(L'\0');

    PROCESS_INFORMATION process_info{};
    const BOOL created = CreateProcessW(
        application.c_str(), mutable_command.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT,
        nullptr, working_dir.empty() ? nullptr : working_dir.c_str(),
        &startup, &process_info);
    const DWORD create_error = GetLastError();

    // 父进程必须关闭写端，否则读端永远等不到 EOF。
    close_handle(write_pipe);
    close_handle(nul);

    if (created == 0) {
        error = L"启动 ecxx.exe 失败：" +
                format_win32_error(create_error);
        close_handle(read_pipe);
        return false;
    }

    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job != nullptr) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags =
            JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation,
                                &limits, sizeof(limits));
        if (AssignProcessToJobObject(job, process_info.hProcess) == 0) {
            // 某些宿主环境不允许加入作业；仍可用 TerminateProcess。
            close_handle(job);
        }
    }

    if (ResumeThread(process_info.hThread) == static_cast<DWORD>(-1)) {
        error = L"恢复子进程失败：" +
                format_win32_error(GetLastError());
        TerminateProcess(process_info.hProcess, 1);
        if (job != nullptr) TerminateJobObject(job, 1);
        close_handle(job);
        close_handle(process_info.hProcess);
        close_handle(process_info.hThread);
        close_handle(read_pipe);
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        process_ = process_info.hProcess;
        job_ = job;
    }
    close_handle(process_info.hThread);
    read_pipe_ = read_pipe;
    return true;
}

ProcessOutcome ProcessRunner::wait(const OutputCallback& on_output) {
    ProcessOutcome outcome;
    if (process_ == nullptr) {
        outcome.error = L"进程未启动。";
        return outcome;
    }
    outcome.started = true;

    char buffer[4096];
    DWORD read_count = 0;
    while (ReadFile(read_pipe_, buffer, sizeof(buffer), &read_count,
                    nullptr) != 0 &&
           read_count > 0) {
        outcome.output.append(buffer, read_count);
        if (on_output) on_output(buffer, read_count);
    }

    if (WaitForSingleObject(process_, INFINITE) == WAIT_FAILED) {
        outcome.error = L"等待子进程失败：" +
                        format_win32_error(GetLastError());
    }
    DWORD exit_code = 0;
    if (GetExitCodeProcess(process_, &exit_code) != 0) {
        outcome.exit_code = exit_code;
        outcome.exit_code_known = true;
    } else {
        outcome.error = L"读取退出码失败：" +
                        format_win32_error(GetLastError());
    }
    return outcome;
}

void ProcessRunner::terminate() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (job_ != nullptr) {
        TerminateJobObject(job_, 1);
    } else if (process_ != nullptr) {
        TerminateProcess(process_, 1);
    }
}

bool ProcessRunner::started() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return process_ != nullptr;
}

}  // namespace ecxxgui
