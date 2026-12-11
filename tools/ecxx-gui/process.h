// ecxx-gui — 子进程执行：CreateProcessW + 匿名管道捕获 + 等待 + 终止。
//
// 只在工作线程调用 wait()；UI 线程可随时调用 terminate()（关闭窗口时）。
// stdout/stderr 合并到同一管道，按原始字节保存（压缩包输出通常是 UTF-8）。
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <functional>
#include <mutex>
#include <string>

namespace ecxxgui {

struct ProcessOutcome {
    bool started = false;
    bool exit_code_known = false;
    DWORD exit_code = 0;
    std::string output;  // 合并后的 stdout+stderr 原始字节
    std::wstring error;  // 启动/等待失败的中文说明
};

class ProcessRunner {
public:
    ProcessRunner() = default;
    ~ProcessRunner();

    ProcessRunner(const ProcessRunner&) = delete;
    ProcessRunner& operator=(const ProcessRunner&) = delete;
    ProcessRunner(ProcessRunner&&) = delete;
    ProcessRunner& operator=(ProcessRunner&&) = delete;

    // command_line 必须包含 argv[0]（完整加引号后的命令行）。
    bool start(const std::wstring& application,
               const std::wstring& command_line,
               const std::wstring& working_dir, std::wstring& error);

    // 增量输出回调：每读到一块原始字节就调用一次（工作线程内）。
    // 回调仅用于尽快转发；outcome.output 仍累积完整输出作为结束兜底。
    using OutputCallback = std::function<void(const char*, std::size_t)>;

    // 阻塞读管道直到 EOF，再等待进程退出。
    ProcessOutcome wait(const OutputCallback& on_output = {});

    // 终止进程及其作业树；可从其它线程调用。
    void terminate();

    bool started() const;

private:
    HANDLE process_ = nullptr;
    HANDLE job_ = nullptr;
    HANDLE read_pipe_ = nullptr;
    mutable std::mutex mutex_;
};

}  // namespace ecxxgui
