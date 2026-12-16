// ecxx-gui — 纯逻辑：拖放目标判定、默认输出路径、命令行拼装、ecxx 定位。
//
// 本模块不创建窗口、不启动子进程，便于 --self-test 直接覆盖。
// 路径一律使用 wchar_t（UTF-16），支持中文与空格。
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ecxxgui {

// 拖入目标类型。
enum class TargetKind {
    Missing,    // 路径不存在
    EFile,      // 存在的 .e 文件（扩展名大小写不敏感）
    EcFile,     // 存在的 .ec 文件（EPK 输入）
    Directory,  // 存在的目录
    OtherFile,  // 存在但不是 .e/.ec 的普通文件
};

struct TargetInfo {
    TargetKind kind = TargetKind::Missing;
    std::wstring path;    // 绝对路径（GetFullPathNameW 规范化）
    std::wstring name;    // 文件名或目录名
    std::wstring stem;    // 文件词干；目录时等于 name
    std::wstring parent;  // 父目录（文件/目录通用）
};

// ---- 基础路径工具（全部纯函数，不访问文件系统） ----

// 转为绝对路径；已存在与否都可解析（GetFullPathNameW）。
std::wstring make_absolute(const std::wstring& path);
// 拼接目录与相对名；自动补一个反斜杠。
std::wstring path_join(const std::wstring& directory,
                       const std::wstring& name);
// 父目录；"C:\a\b.e" -> "C:\a"；"C:\a" -> "C:\"；"a.e" -> "."。
std::wstring parent_directory(const std::wstring& path);
// 最后一段（去掉尾部斜杠）；根路径返回空串。
std::wstring file_name(const std::wstring& path);
// 文件词干（去掉最后一个扩展名）；目录名按文件名处理。
std::wstring file_stem(const std::wstring& path);
// 扩展名是否大小写不敏感地等于 .e / .ec。
bool is_e_file_name(const std::wstring& path);
bool is_ec_file_name(const std::wstring& path);

// 纯判定：调用方提供 exists/is_directory（便于自测模拟）。
TargetKind classify_kind(const std::wstring& path, bool exists,
                         bool is_directory);
// 纯构造：填充绝对路径/名字/词干/父目录，不访问文件系统。
TargetInfo make_target_info(const std::wstring& path, TargetKind kind);
// 实际文件系统判定。
TargetInfo classify_target(const std::wstring& path);

bool path_exists(const std::wstring& path);
bool is_directory_path(const std::wstring& path);

// ---- 默认输出 ----

std::wstring default_e2t_output(const std::wstring& e_path);
std::wstring default_t2e_output(const std::wstring& project_dir);

// ---- 文本工程配置（配置.config.json） ----

// 易模块程序类型：默认 t2e 会把依赖模块的私有实现全部内联进 `.e`，超大
// 产物会让易语言加载卡死；易模块工程应改用 `--module-decls`（IDE 可打开）。
inline constexpr int kProgramTypeModule = 1000;
inline constexpr wchar_t kProjectConfigFileName[] = L"配置.config.json";

// 从配置文本（已解码为宽字符）扫描顶层 `"程序类型"` 数值；找不到、字段
// 缺失或值不是整数时返回 std::nullopt。纯函数，自测直接覆盖。
std::optional<int> parse_program_type(const std::wstring& config_text);
// 读取 `<project_dir>\配置.config.json` 的程序类型；文件缺失/不可读/无
// 字段时返回 std::nullopt（调用方退回默认 t2e 行为，不追加参数）。
std::optional<int> read_project_program_type(const std::wstring& project_dir);

// t2e 输出不覆盖已有文件：base 存在时依次尝试 base(1)、base(2)……。
// max_suffix 为上限（含）；全部存在时 path 为空且 limit_hit=true。
inline constexpr unsigned kT2eMaxSuffix = 1000;
struct T2eOutputChoice {
    std::wstring path;    // 实际可用路径；空 = 达到上限或 base 为空
    bool limit_hit = false;
    unsigned suffix = 0;  // 0=原名；n=副本序号
};

T2eOutputChoice choose_t2e_output(
    const std::wstring& base_path,
    const std::function<bool(const std::wstring&)>& exists,
    unsigned max_suffix = kT2eMaxSuffix);

enum class CompileKind { Exe, Dll, Ec, Epk };

// 编译方式仅对 EXE/DLL（exe 子命令）生效；EC/EPK 忽略。
enum class CompileMode { Normal, Independent, Static };

const wchar_t* compile_extension(CompileKind kind);
const wchar_t* compile_mode_name(CompileMode mode);
// Normal 返回空串；Independent/Static 返回 --independent/--static。
const wchar_t* compile_mode_flag(CompileMode mode);

// input_is_directory 由调用方给出（GUI 用真实属性，自测可直接指定）。
// 目录输入与 t2e 一致输出到工程目录的上一层（<目录名>.<扩展>）；文件输入
// 输出到文件同目录（<词干>.<扩展>）。
// 文本工程产物名会去掉 `.txt` 后缀：`<目录>.txt` / `<名>.txt.e` 都输出
// `<目录>.exe`，避免应用按 exe 名拒绝启动；与同名非 `.txt` 产物同名时覆盖。
std::wstring compile_output_path(const std::wstring& input,
                                 bool input_is_directory,
                                 CompileKind kind);

// ---- 命令行拼装 ----

// Windows CommandLineToArgvW 规则：必要时加引号，正确处理内部引号与
// 尾部反斜杠。
std::wstring quote_argument(const std::wstring& argument);
std::wstring build_command_line(const std::wstring& application,
                                const std::vector<std::wstring>& args);
// 按 ';' 拆分 PATH；忽略空项（Windows 语义下空项为当前目录，这里不采用）。
std::vector<std::wstring> split_path_list(const std::wstring& path_env);

// ---- 任务计划 ----

struct CommandPlan {
    bool ok = false;
    std::wstring ecxx_path;
    std::vector<std::wstring> args;  // 不含程序名的参数
    std::wstring command_line;       // 完整可显示/可执行命令行
    std::wstring output_path;
    std::wstring working_dir;
    std::wstring error;  // ok=false 时的中文原因
};

// 使用已判定的目标构造计划（纯逻辑，自测可直接调用）。
CommandPlan make_e2t_plan(const std::wstring& ecxx, const TargetInfo& target);
// output_path 为空时使用 default_t2e_output；GUI 传入已选好的不覆盖路径。
// program_type 为文本工程 `配置.config.json` 的“程序类型”；等于
// kProgramTypeModule(1000) 时自动追加 `--module-decls`（避免依赖模块私有
// 实现全部内联、易语言加载卡死），其它值/缺失保持原命令行不变。
CommandPlan make_t2e_plan(const std::wstring& ecxx, const TargetInfo& target,
                          const std::wstring& output_path = std::wstring(),
                          std::optional<int> program_type = std::nullopt);
// debug_build 对 EXE/DLL/EC/EPK 全部生效（--debug-build）。
// mode 仅对 EXE/DLL 生效；EC/EPK 忽略。
CommandPlan make_compile_plan(const std::wstring& ecxx,
                              const TargetInfo& target, CompileKind kind,
                              bool debug_build = false,
                              CompileMode mode = CompileMode::Normal);

// ④ 测试：GUI 默认“运行到程序退出”。窗口程序要登录/连服务器/加载主界面，
// 固定短超时会提前杀进程；CLI `--timeout` 上限 86400 秒（24h），作为不自动
// 结束的等价值。关闭 GUI 时仍会终止整棵进程树。
constexpr unsigned kTestRunUntilExitSeconds = 86400;

// 测试计划：``ecxx test --timeout <秒> --out <调试exe> <输入>``，语义与 CLI
// `ecxx test` 一致（先严格 check，有错误只报错不运行；通过后 debug 编译并
// 运行）。仅接受 .e 文件或文本工程目录；工作目录为目标父目录。
CommandPlan make_test_plan(
    const std::wstring& ecxx, const TargetInfo& target,
    unsigned timeout_seconds = kTestRunUntilExitSeconds);

// 便捷入口：先访问文件系统判定目标类型。
CommandPlan plan_e2t(const std::wstring& ecxx, const std::wstring& path);
CommandPlan plan_t2e(const std::wstring& ecxx, const std::wstring& path);
CommandPlan plan_compile(const std::wstring& ecxx, const std::wstring& path,
                         CompileKind kind, bool debug_build = false,
                         CompileMode mode = CompileMode::Normal);
CommandPlan plan_test(const std::wstring& ecxx, const std::wstring& path);

// ---- ecxx.exe 定位 ----

// 定位顺序：
//   1. <exe_dir>\ecxx.exe
//   2. <exe_dir>\..\..\build\ecxx.exe（开发树；tools/ecxx-gui 布局）
//   3. PATH 各项下的 ecxx.exe
// 返回绝对路径；找不到返回空串。
std::wstring locate_ecxx(const std::wstring& exe_dir,
                         const std::wstring& path_env);

// 可注入存在性判定的版本（自测用）；exists 接收候选绝对路径。
std::wstring locate_ecxx_with(
    const std::wstring& exe_dir, const std::wstring& path_env,
    const std::function<bool(const std::wstring&)>& exists);

}  // namespace ecxxgui
