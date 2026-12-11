// ecxx — LinkImage/EPK 编译期诊断开关（默认关闭）
//
// 环境变量 `ECXX_DIAG_LINKIMAGE` 非空且不为 "0" 时，在 LinkImage 代码生成
// 阶段把每条库命令调用、EPK 派发、控件/窗口属性读写的发射点打印到 stderr：
//
//   diag-linkimage: libcmd method=<名> lib=<短名> libidx=<n> cmd=<索引>
//                   name=<命令名> argc=<n> code=+<偏移> via=<krnln|lib>
//   diag-linkimage: epkcall method=<名> key=<导入键> index=<n> code=+<偏移>
//   diag-linkimage: epkarg  method=<名> arg=<i> window=0x.. unit=0x..
//                           control=<名>
//   diag-linkimage: prop-read  method=<名> control=<名> window=0x.. unit=0x..
//                              prop=<索引> name=<属性名> sub=<n> component=<0|1>
//   diag-linkimage: prop-write ...
//
// 关闭时没有任何输出，也不改变产物字节（仅读环境变量，不发射诊断代码）。
// 用于现场问题定位（如 NULL 库描述符 / unit=0 属性写），不是发布特性。
#pragma once

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ecxx::codegen::detail {

// -1 = 未读取环境变量；0/1 = 缓存结果。编译是大批量发射，缓存避免对每条
// 库命令重复扫描环境块；测试用 reset 钩子在进程内切换。
inline int& linkimage_diag_state() {
    static int state = -1;
    return state;
}

inline bool linkimage_diag_enabled() {
    int& state = linkimage_diag_state();
    if (state < 0) {
        const char* value = std::getenv("ECXX_DIAG_LINKIMAGE");
        state = (value != nullptr && value[0] != '\0' &&
                 std::strcmp(value, "0") != 0)
                    ? 1
                    : 0;
    }
    return state != 0;
}

// 仅自测使用：清空缓存后按当前环境变量重新求值。
inline void linkimage_diag_reset_cache_for_test() {
    linkimage_diag_state() = -1;
}

// 自测可替换 sink，避免诊断输出污染测试 stderr；默认写 stderr。
using LinkImageDiagSink = void (*)(const char*);
inline LinkImageDiagSink& linkimage_diag_sink() {
    static LinkImageDiagSink sink = nullptr;
    return sink;
}
inline void linkimage_diag_set_sink_for_test(LinkImageDiagSink sink) {
    linkimage_diag_sink() = sink;
}

inline void linkimage_diag(const char* format, ...) {
    char buffer[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    if (linkimage_diag_sink() != nullptr) {
        linkimage_diag_sink()(buffer);
        return;
    }
    std::fprintf(stderr, "diag-linkimage: %s\n", buffer);
}

}  // namespace ecxx::codegen::detail
