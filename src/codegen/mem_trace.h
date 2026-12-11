// ecxx — 调试用进程内存采样（仅在 ECXX_MEM_TRACE 环境变量下输出到 stderr）
//
// 不参与正常编译输出；用于确认 codegen/容器阶段的 PeakWorkingSet 来源。
#pragma once

#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>

namespace ecxx::codegen {

// 读取当前进程的当前/峰值工作集（含共享页）。PeakWorkingSet 单调不减，
// 因此在阶段边界读取即可定位“峰值出现在哪个阶段”。
inline void trace_peak_memory(const char* stage) {
    static const bool enabled = std::getenv("ECXX_MEM_TRACE") != nullptr;
    if (!enabled) return;
    using GetProcessMemoryInfoFn =
        BOOL(WINAPI*)(HANDLE, PPROCESS_MEMORY_COUNTERS, DWORD);
    static GetProcessMemoryInfoFn query = [] {
        const HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
        if (kernel == nullptr) return static_cast<GetProcessMemoryInfoFn>(
            nullptr);
        const FARPROC proc =
            GetProcAddress(kernel, "K32GetProcessMemoryInfo");
        // FARPROC 与目标函数指针类型不同；按位拷贝避免 -Wcast-function-type。
        GetProcessMemoryInfoFn result = nullptr;
        static_assert(sizeof(result) == sizeof(proc));
        std::memcpy(&result, &proc, sizeof(result));
        return result;
    }();
    if (query == nullptr) return;
    PROCESS_MEMORY_COUNTERS counters{};
    if (!query(GetCurrentProcess(), &counters, sizeof(counters))) return;
    constexpr double kBytesToMb = 1.0 / (1024.0 * 1024.0);
    std::fprintf(stderr, "mem-trace: %-28s ws=%.2fMB peak=%.2fMB\n", stage,
                 static_cast<double>(counters.WorkingSetSize) * kBytesToMb,
                 static_cast<double>(counters.PeakWorkingSetSize) *
                     kBytesToMb);
}

}  // namespace ecxx::codegen
