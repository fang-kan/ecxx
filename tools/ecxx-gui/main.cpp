// ecxx-gui — 独立入口（GUI 子系统，无控制台窗口）。
//
// 用法：
//   ecxx-gui.exe                 打开拖放窗口
//   ecxx-gui.exe --help / -h     用 MessageBox 显示用法后退出（不建主窗口）
//   ecxx-gui.exe --self-test     只跑纯逻辑自测，不创建窗口/不启动子进程
#include "gui.h"
#include "self_test.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <shellapi.h>

#include <cwchar>

namespace {

constexpr wchar_t kHelpText[] =
    L"ecxx 拖放工具\r\n"
    L"\r\n"
    L"窗口大小固定，不支持拖拽调整。\r\n"
    L"\r\n"
    L"① e2t：拖入单个 .e 文件\r\n"
    L"   默认输出：<e 所在目录>\\<词干>.txt\r\n"
    L"   总是先清空该输出目录（--clean）；有手工修改请先备份\r\n"
    L"\r\n"
    L"② t2e：拖入文本工程目录\r\n"
    L"   默认输出：<工程目录的父目录>\\<目录名>.e\r\n"
    L"   目标已存在时不覆盖，自动改用 <目录名>(1).e、(2).e……\r\n"
    L"   （工程目录是驱动器/共享根时写在根目录 project.e）\r\n"
    L"   易模块工程（配置.config.json 程序类型 1000）自动加\r\n"
    L"   --module-decls：只写依赖模块公开声明，易语言可打开\r\n"
    L"\r\n"
    L"③ 编译：拖入 .e 文件或文本工程目录（EPK 也接受模块 .e / .ec）\r\n"
    L"   单选：EXE / DLL / EC / EPK\r\n"
    L"   EXE/DLL -> ecxx exe，输出同目录 <词干>.exe / .dll\r\n"
    L"   文本工程输出去掉 .txt 后缀：<名>.txt / <名>.txt.e -> <名>.exe\r\n"
    L"   （避免应用按 exe 名拒绝启动；同名非 .txt 产物会被覆盖）\r\n"
    L"   编译方式（仅 EXE/DLL）：普通（默认）/ 独立 / 静态\r\n"
    L"     普通 -> 无额外参数，运行期加载 .fne\r\n"
    L"     独立 -> 追加 --independent，编译期内嵌 .fne\r\n"
    L"     静态 -> 追加 --static，每个库需 <短名>_static.lib\r\n"
    L"   EC      -> ecxx ec，输出同目录 <词干>.ec\r\n"
    L"   EPK     -> ecxx epk，接受模块 .e / 工程目录 / .ec，\r\n"
    L"              输出同目录/上层 <词干>.epk\r\n"
    L"              （epk 还会写出同名声明 .ec，GUI 不自动加 --force）\r\n"
    L"\r\n"
    L"④ 测试：拖入 .e 文件或文本工程目录\r\n"
    L"   调用 ecxx test --timeout 86400（秒，24h）--out <调试exe> <输入>\r\n"
    L"   先严格检查，有错误只报错不运行；通过后编译并运行\r\n"
    L"   默认运行到程序退出（窗口程序可登录/进主界面）；关闭 GUI 结束进程树\r\n"
    L"   调试 exe 放源码层（.e 同目录 / 工程目录上一层），该层即运行目录\r\n"
    L"   程序输出（stdout/stderr）显示在日志；退出码 0 为成功\r\n"
    L"\r\n"
    L"ecxx.exe 查找顺序：\r\n"
    L"1. 本程序同目录的 ecxx.exe\r\n"
    L"2. ..\\..\\build\\ecxx.exe（开发树）\r\n"
    L"3. PATH 中的 ecxx.exe\r\n";

}  // namespace

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int show_command) {
    bool self_test = false;
    bool show_help = false;
    int argument_count = 0;
    LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &argument_count);
    if (arguments != nullptr) {
        for (int index = 1; index < argument_count; ++index) {
            if (std::wcscmp(arguments[index], L"--help") == 0 ||
                std::wcscmp(arguments[index], L"-h") == 0) {
                show_help = true;
            } else if (std::wcscmp(arguments[index], L"--self-test") == 0) {
                self_test = true;
            }
        }
        LocalFree(arguments);
    }
    if (show_help) {
        MessageBoxW(nullptr, kHelpText, L"ecxx 拖放工具 — 帮助",
                    MB_OK | MB_ICONINFORMATION);
        return 0;
    }
    if (self_test) return ecxxgui::run_self_test();
    return ecxxgui::run_gui(instance, show_command);
}
