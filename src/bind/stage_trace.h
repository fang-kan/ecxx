// ecxx — 绑定阶段调试计时（ECXX_STAGE_TRACE 门控，默认零输出）
//
// 只写 stderr，不改变产物/退出码。批 49 起 module-import / return-check
// 的精细拆分共用这组小工具，避免每个编译单元重复实现。
#pragma once

#include <chrono>
#include <cstdlib>

namespace ecxx::bind {

inline bool stage_trace_enabled() {
    static const bool enabled = std::getenv("ECXX_STAGE_TRACE") != nullptr;
    return enabled;
}

using StageClock = std::chrono::steady_clock;

inline double stage_ms(StageClock::time_point from,
                       StageClock::time_point to) {
    return std::chrono::duration<double, std::milli>(to - from).count();
}

}  // namespace ecxx::bind
