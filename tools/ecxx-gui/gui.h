#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace ecxxgui {

// 创建并运行主窗口；返回进程退出码。
int run_gui(HINSTANCE instance, int show_command);

}  // namespace ecxxgui
