// ecxx — C++ 易语言编译器入口
// 只负责：控制台 UTF-8 设置、ANSI argv -> UTF-8、交给 cli。
#include "cli/cli.h"
#include "common/encoding.h"
#include "libmeta/reader.h"

#include <chrono>
#include <cstddef>
#include <iostream>
#include <string>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace {

// 控制台直接输出 UTF-8；重定向到文件/管道时保持原样（字节仍是 UTF-8）。
void enable_utf8_console() {
    DWORD mode = 0;
    const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (output != INVALID_HANDLE_VALUE && GetConsoleMode(output, &mode) != 0) {
        (void)SetConsoleOutputCP(CP_UTF8);
    }
}

}  // namespace

int main(int argc, char** argv) {
    const auto startup = std::chrono::steady_clock::now();
    enable_utf8_console();

    std::vector<std::string> args;
    if (argc > 1) args.reserve(static_cast<std::size_t>(argc - 1));
    for (int i = 1; i < argc; ++i) {
        auto converted = ecxx::common::acp_to_utf8(argv[i]);
        if (converted.ok()) {
            args.push_back(converted.take());
        } else {
            // 理论上 acp_to_utf8 使用替换模式后不会失败；保守回退到原始字节。
            args.emplace_back(argv[i]);
        }
    }

    const int rc = ecxx::cli::run(args, std::cout, std::cerr, startup);

    // 有支持库 DllMain 初始化失败（error 1114）时，加载器/CRT 在本线程残留了
    // 指向已卸载模块的退出回调；正常 return 或 ExitProcess 都会在退出清理阶段
    // 回调已卸载代码而崩溃（实测 eFrame.fne → 0xC0000005）。这里先刷新输出，
    // 再直接终止进程以跳过退出清理，退出码保持不变。
    std::cout.flush();
    std::cerr.flush();
    if (ecxx::libmeta::loader_exit_unsafe()) {
        ::TerminateProcess(::GetCurrentProcess(), static_cast<UINT>(rc));
    }
    return rc;
}
