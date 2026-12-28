// ecxx — 通用阶段计时调试（ECXX_STAGE_TRACE 门控，默认零输出）
//
// 只写 stderr，不改变产物/退出码。与 bind/stage_trace.h 同一约定，
// 供 cli/text/window 等不依赖 bind 层的代码使用。
#pragma once

#include <chrono>
#include <cstdlib>

namespace ecxx::common {

inline bool stage_trace_enabled() {
    static const bool enabled = std::getenv("ECXX_STAGE_TRACE") != nullptr;
    return enabled;
}

using StageClock = std::chrono::steady_clock;

inline double stage_ms(StageClock::time_point from,
                       StageClock::time_point to) {
    return std::chrono::duration<double, std::milli>(to - from).count();
}

}  // namespace ecxx::common
