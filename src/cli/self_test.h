// ecxx — 内置自测与基准
#pragma once

#include <chrono>
#include <iosfwd>

namespace ecxx::cli {

// 逐项运行 W1 测试，成功输出 W1:OK 与 W1:BENCH，失败输出 W1:FAIL。
// 返回 0（全部通过）或 1（首个失败）。
int run_self_test(std::ostream& out, std::chrono::steady_clock::time_point startup);

namespace detail {

struct TestRegistry;

// 各领域测试文件向运行器注册用例；self_test.cpp 按原顺序调用。
void RegisterCommonTests(TestRegistry& registry);
void RegisterContainerTests(TestRegistry& registry);
void RegisterModelTests(TestRegistry& registry);
void RegisterWindowTests(TestRegistry& registry);
void RegisterWindowFormTests(TestRegistry& registry);
// 支持库窗口单元属性动态读/写探测（W5e）。
void RegisterWindowPropertyProbeTests(TestRegistry& registry);
// e2t 父进程侧属性探测 IPC 客户端 / form.json 集成（W5f）。
void RegisterWindowPropertyClientTests(TestRegistry& registry);
void RegisterAstCodecTests(TestRegistry& registry);
void RegisterW27Tests(TestRegistry& registry);
void RegisterCodegenTests(TestRegistry& registry);
void RegisterCoffTests(TestRegistry& registry);
void RegisterExecTests(TestRegistry& registry);
// C90-1a：语句型（条件语句型）内部 8B 端到端（full-only）。
void RegisterStatementTests(TestRegistry& registry);
void RegisterDynamicTests(TestRegistry& registry);
void RegisterLibmetaTests(TestRegistry& registry);
// W36：支持库/模块/静态库统一降级搜索与 --e-home/ECXX_E_HOME。
void RegisterLibraryEnvTests(TestRegistry& registry);
void RegisterW22A1Tests(TestRegistry& registry);
void RegisterW34Tests(TestRegistry& registry);
void RegisterBindTests(TestRegistry& registry);
void RegisterModuleTests(TestRegistry& registry);
void RegisterTextTests(TestRegistry& registry);
// B102：`ecxx new` 文本工程脚手架。
void RegisterNewTests(TestRegistry& registry);
void RegisterBenchTests(TestRegistry& registry);

}  // namespace detail

}  // namespace ecxx::cli
