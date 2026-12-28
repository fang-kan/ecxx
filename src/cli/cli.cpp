#include "cli/cli_internal.h"

#include "common/library_env.h"

namespace ecxx::cli {

// 完整自测入口（定义在 self_test.cpp；为不扩大公开头文件而在此声明）。
int run_self_test_full(std::ostream& out,
                       std::chrono::steady_clock::time_point startup);

struct CommandSpec {
    std::string_view name;
    std::string_view arguments;  // --help-full：完整参数
    std::string_view usage;      // --help：必选参数 + [选项]（完整见 --help-full）
    std::string_view summary;
    CommandHandler handler;
    // 内部命令：可分发但不出现在 --help（如 `__winprop`，供父进程隔离子进程用）。
    bool hidden = false;
};


// 命令表是 --help 与分发的唯一来源。
constexpr CommandSpec kCommands[] = {
    {"segments", "<file.e>", "<file.e>", "段表检查", &segments_command},
    {"seg-rebuild", "<in.e> <out.e>", "<in.e> <out.e>", "重算校验并写回 .e",
     &seg_rebuild_command},
    {"rebuild-e", "<in.e> <out.e>", "<in.e> <out.e>",
     "解析 → 从零组装完整 .e", &rebuild_e_command},
    {"info", "[--verbose] <file.e>", "<file.e> [选项]", "工程模型摘要",
     &info_command},
    {"lib-info",
     "<短名|路径> [--json] [--internal] [--types|--type <name|index>] "
     "[--commands [--category <name|index>] [--search <子串>] | "
     "--command <name|eg_name|index>] "
     "[--constants|--constant <name|index>] [--all]",
     "<短名|路径> [选项]",
     "支持库元数据分级视图（默认概要）", &lib_info_command},
    {"ec-info",
     "<file.ec|file.e> [--json] [--internal] [--summary|--all] "
     "[--classes|--class <name|tag|index>] "
     "[--assemblies|--assembly <name|tag|index>] "
     "[--methods [--owner <name|tag|index>] [--search <子串>] "
     "[--limit <n|all>] [--offset <n>] | --method <name|tag|index>] "
     "[--types|--type <name|tag|index>] "
     "[--constants|--constant <name|tag|index>] "
     "[--dlls|--dll <name|tag|index>] "
     "[--globals|--global <name|tag|index>] "
     "[--windows|--window <name|index>] [--verbose] [--legacy-full]",
     "<file.ec|file.e> [选项]",
     ".ec/.e 模块信息分级视图（默认概要）", &ec_info_command},
    {"env",
     "[--json] [--libs] [--modules] [--search <子串>] [--limit <n|all>]",
     "[选项]", "易语言安装根/支持库/模块环境探测", &env_command},
    {"constants", "[--verbose] <file.e>", "<file.e> [选项]", "资源段常量表",
     &constants_command},
    {"windows", "[--verbose] [--objects] <file.e>", "<file.e> [选项]",
     "窗口/控件/菜单（--objects 事件）", &windows_command},
    {"ast", "<file.e> [--stats] [--format=tree|dot|json] [--tag 0x..] "
            "[--assembly NAME --method NAME] | --emit=e|txt|obj --output PATH",
     "<file.e> [选项]",
     "段5+六段 → AST；--emit 发射调试", &ast_command},
    {"parse-txt", "<project_dir> [--stats] [--format=tree|json] "
                  "[--assembly NAME --method NAME]",
     "<project_dir> [选项]", "文本工程 → 未绑定 AST", &parse_txt_command},
    {"check", "<输入目录|文件.e> [--json] [--module-decls] [--strict-all] "
              "[--tolerate-missing-resource] [--lossy-gbk] "
              "[--module-dir <dir>]...",
     "<目录|file.e> [选项]", "严格绑定/TAG 校验并汇总诊断", &check_command},
    {"new", "<目录> [--type console|window|dll|module|example|image] "
            "[--name <名>] [--force] [--no-doc] [--json]",
     "<目录> [选项]", "创建最小文本工程脚手架", &new_command},
    {"emit-e", "<in.e> <out.e>", "<in.e> <out.e>",
     "AST → 六段并写回 0x300", &emit_e_command},
    {"write-program", "<in.e> <out.bin>", "<in.e> <out.bin>",
     "AST → 0x300 程序段字节", &write_program_command},
    {"emit-methods", "<project_dir> <out_dir>", "<project_dir> <out_dir>",
     "txt 绑定 AST → 方法六段", &emit_methods_command},
    {"dump-methods", "<in.e> <out_dir>", "<in.e> <out_dir>",
     "导出 .e 方法六段（对拍）", &dump_methods_command},
    {"link-probe", "<out.exe> [--keep-temp]", "<out.exe> [选项]",
     "模板 OBJ 链接为 exe", &link_probe_command},
    {"test",
     "[--out <exe>] [--timeout <秒>] [--json] [--quiet] "
     "[--encoding utf8|gbk|auto] <file.e|project_dir> [-- 程序参数...]",
     "<file.e|project_dir> [选项] [-- 程序参数...]",
     "严格检查 + 调试运行（先测后发；失败不运行）", &test_command},
    {"exe", "[--static|--dynamic|--independent|--no-prune] [--strict-all] "
            "[--tolerate-missing-resource] [--lossy-gbk] "
            "[--debug-build] [--quiet] [--json] [--strict-all-return] "
            "[--target-profile=<json>] "
            "[--recover-constants=<ref.e>[;ref2.e]] [-ver A.B.C.D] "
            "[--module-dir <dir>]... "
            "<file.e|project_dir> <out.exe>",
     "<file.e|project_dir> <out.exe> [选项]",
     "真实 AST → 裁剪 → 机器码 → exe", &exe_command},
    {"link-image", "[--dump] [--module] [--strict-all-return] [--json] "
                   "<file.e|project_dir> <out.bin>",
     "<输入> <out.bin> [选项]",
     "AST → LinkImage 裸映像（调试）", &link_image_command},
    {"linux", "[--dynamic] [--strict-all-return] "
              "<file.e|project_dir> <out>",
     "<输入> <out> [选项]", "Linux 最小 ELF32（仅 krnln）", &linux_command},
    {"epk", "[--dump] [--force] [--strict-all-return] [--debug-build] "
            "[--json] <module.ec|project_dir> <out.epk>",
     "<module.ec|project_dir> <out.epk> [选项]",
     "模块 → EPK + 声明 .ec（debug 写 out.exe）", &epk_command},
    {"loader-exe", "[--dump] [--strict-all-return] "
                   "<file.e|project_dir> <out.exe>",
     "<输入> <out.exe> [选项]",
     "LinkImage → 最小 PE32 loader exe", &loader_exe_command},
    {"ec", "<module.e|project_dir> <out.ec> [--debug-build] [--force] "
           "[--module-dir <dir>]...",
     "<module.e|project_dir> <out.ec> [选项]",
     "模块工程 → .ec 易模块容器（debug 写 out.exe）", &ec_command},
    {"t2e", "<project_dir> <out.e> [--json] [--lossy-gbk] "
            "[--module-dir <dir>]... [--tolerate-missing-resource]",
     "<project_dir> <out.e> [选项]",
     "文本工程 → .e + .etags.json（--module-decls 声明）", &t2e_command},
    {"e2t", "<in.e> <out_dir> [--strict] [--json] "
            "[--module-dir <dir>]...",
     "<in.e> <out_dir> [选项]", ".e → 文本工程", &e2t_command},
    {"debug-lookup", "<exe|map> <tag> <offset> [--json]",
     "<exe|map> <tag> <offset> [选项]",
     "调试运行 tag,offset → 源码位置/语句", &debug_lookup_command},
    // 内部隐藏命令：由父进程用 Job Object + 超时隔离危险支持库的
    // CreateUnit。不写进 --help；请求/响应 JSON 见 property_probe.h。
    {"__winprop", "read|write <request.json> <response.json>", "",
     "内部：支持库窗口单元属性动态读/写（不公开）", &winprop_command, true},
};


// 单命令帮助的补充信息（集中维护，不改命令表）：两行最小示例 + 建议的
// 下一层帮助主题。未列出的命令使用 usage 模板兜底。
struct CommandHelpExtra {
    std::string_view name;
    std::string_view examples;
    std::string_view next;
};

constexpr CommandHelpExtra kCommandHelpExtras[] = {
    {"new",
     "  ecxx new proj --type console\n  ecxx new proj --type image",
     "workflow"},
    {"check",
     "  ecxx check proj --json\n  ecxx check proj --module-decls",
     "options"},
    {"test",
     "  ecxx test proj\n  ecxx test proj --timeout 5 --json -- 参数",
     "ai"},
    {"exe",
     "  ecxx exe --dynamic proj out.exe\n  ecxx exe --static proj out.exe",
     "build"},
    {"e2t", "  ecxx e2t in.e txt\n  ecxx e2t --clean in.e txt", "workflow"},
    {"t2e", "  ecxx t2e txt out.e\n  ecxx t2e --json txt out.e", "workflow"},
    {"info", "  ecxx info file.e\n  ecxx info --verbose file.e", "commands"},
    {"ec-info",
     "  ecxx ec-info mod.ec\n"
     "  ecxx ec-info mod.ec --methods --search 创建 --limit 5",
     "ai"},
    {"lib-info",
     "  ecxx lib-info krnln\n  ecxx lib-info krnln --type 图片框", "ai"},
    {"env", "  ecxx env\n  ecxx env --json --libs --search krnln", "ai"},
    {"debug-lookup",
     "  ecxx debug-lookup out.exe 0x04010001 292\n"
     "  ecxx debug-lookup out.exe.ecxxmap.json 67174401 292 --json",
     "ai"},
    {"windows", "  ecxx windows file.e\n  ecxx windows file.e --objects",
     "commands"},
    {"constants", "  ecxx constants file.e\n  ecxx constants --verbose file.e",
     "commands"},
    {"ast",
     "  ecxx ast file.e --format=json\n"
     "  ecxx ast file.e --emit=txt --output out.txt",
     "commands"},
    {"parse-txt", "  ecxx parse-txt proj --stats\n  ecxx parse-txt proj --format=json",
     "commands"},
};

const CommandHelpExtra* find_command_help_extra(std::string_view name) {
    for (const CommandHelpExtra& extra : kCommandHelpExtras) {
        if (extra.name == name) return &extra;
    }
    return nullptr;
}

const CommandSpec* find_command_spec(std::string_view name) {
    for (const CommandSpec& command : kCommands) {
        if (command.name == name) return &command;
    }
    return nullptr;
}

// `ecxx <命令> --help` / `ecxx help <命令>`：rc=0、stdout、不加载重型资源。
void print_command_help(std::ostream& out, const CommandSpec& command) {
    const CommandHelpExtra* extra = find_command_help_extra(command.name);
    out << kProgramName << ' ' << command.name << " — " << command.summary
        << "\n\n"
        << "用法:\n  " << kProgramName << ' ' << command.name;
    if (!command.usage.empty()) out << ' ' << command.usage;
    out << "\n\n完整参数:\n  " << kProgramName << ' ' << command.name;
    if (!command.arguments.empty()) out << ' ' << command.arguments;
    out << "\n\n示例:\n";
    if (extra != nullptr && !extra->examples.empty()) {
        out << extra->examples << "\n";
    } else {
        out << "  " << kProgramName << ' ' << command.name;
        if (!command.usage.empty()) out << ' ' << command.usage;
        out << "\n  " << kProgramName << " help commands\n";
    }
    out << "\n下一步:\n  " << kProgramName << " help "
        << (extra != nullptr ? extra->next : std::string_view("commands"))
        << "\n  " << kProgramName << " --help-full\n";
}

// 命令名之后的 `--help`/`-h`（`--` 终止符之后不算）。
bool command_args_want_help(std::span<const std::string_view> args) {
    for (const std::string_view argument : args) {
        if (argument == "--") return false;
        if (argument == "--help" || argument == "-h") return true;
    }
    return false;
}


// 帮助表格按显示列（UTF-8 码点；非 ASCII 按 2 列）对齐，而不是字节数。
std::size_t help_display_width(std::string_view text) {
    std::size_t width = 0;
    for (std::size_t i = 0; i < text.size();) {
        const unsigned char lead = static_cast<unsigned char>(text[i]);
        if (lead < 0x80) {
            ++width;
            ++i;
            continue;
        }
        std::size_t length = 1;
        if ((lead & 0xE0) == 0xC0) {
            length = 2;
        } else if ((lead & 0xF0) == 0xE0) {
            length = 3;
        } else if ((lead & 0xF8) == 0xF0) {
            length = 4;
        }
        i += length;
        width += 2;
    }
    return width;
}

// 默认 --help（L0）：≤30 行 / 2.5KB，只给快速面；详细内容用
// `ecxx help <主题>` 或 `--help-full`。
void print_usage(std::ostream& out) {
    out << kProgramName << " — C++ 易语言编译器 " << kVersion
        << "（输出 UTF-8，无 BOM）\n"
        << "\n"
        << "用法:\n"
        << "  " << kProgramName << " <command> [参数] [--e-home <目录>]\n"
        << "  " << kProgramName
        << " --help | --help-full | --version | --self-test [--full]\n"
        << "\n"
        << "快速开始:\n"
        << "  ecxx new proj --type console -> ecxx test proj -> ecxx exe proj out.exe\n"
        << "  ecxx new proj --type image    窗口图片外置示例（资源/窗口资源/ + @img_）\n"
        << "  ecxx new proj --type example  语法示例（全局变量/常量/内存/汇编/类）\n"
        << "\n"
        << "命令分类:\n"
        << "  文本工程  new e2t t2e\n"
        << "  编译产物  exe ec epk linux；测试 test（先测后发）\n"
        << "  信息诊断  check info constants windows lib-info ec-info env\n"
        << "  开发工具  segments ast parse-txt emit-e dump-methods link-probe 等\n"
        << "\n"
        << "更多:\n"
        << "  ecxx help commands        完整命令表（用法与说明）\n"
        << "  ecxx help build           编译模式与 exe/ec/epk 关键选项\n"
        << "  ecxx help options         全局选项与常用选项\n"
        << "  ecxx help workflow        典型工作流（含 --type image 示例）\n"
        << "  ecxx help language        文本工程结构/语法/查支持库命令（别名 txt）\n"
        << "  ecxx help form            窗口 form.json 字段特例（图片/组合框/表头）\n"
        << "  ecxx help ai              AI/自动化注意、test/调试、JSON schema\n"
        << "  ecxx help exit-codes      退出码\n"
        << "  ecxx <命令> --help        单命令帮助（全部命令；也可 help <命令>）\n"
        << "  ecxx --help-full          完整帮助（全部选项与规则）\n";
}

// `ecxx help commands`：完整命令表（name + usage + summary，hidden 不显示）。
void print_help_commands(std::ostream& out) {
    out << "命令（完整参数见 `ecxx <命令> --help` 或 `--help-full`）:\n";
    for (const CommandSpec& command : kCommands) {
        if (command.hidden) continue;
        std::string line = "  ";
        line += command.name;
        if (!command.usage.empty()) {
            line += ' ';
            line += command.usage;
        }
        out << line;
        constexpr std::size_t kSummaryColumn = 38;
        const std::size_t width = help_display_width(line);
        if (width < kSummaryColumn) {
            out << std::string(kSummaryColumn - width, ' ');
        } else {
            out << ' ';
        }
        out << command.summary << "\n";
    }
}

void print_help_build(std::ostream& out) {
    out << "编译模式（exe；默认与 --dynamic 等价）:\n"
        << "  默认/--dynamic  运行期从安装目录加载 .fne（不打包）\n"
        << "  --static        静态链接；缺 <短名>_static.lib 直接报错\n"
        << "  --independent   编译期内嵌 .fne，启动时原子释放再加载\n"
        << "  --debug-build   统一生成可运行 CUI exe（控制台/窗口/DLL/易模块\n"
        << "                  均按 exe 发射，入口 `_启动子程序`），亦可用\n"
        << "                  ECXX_DEBUG_BUILD=1。`ec`/`epk --debug-build` 也写\n"
        << "                  exe（输出扩展名替换为 .exe），不写 .ec/.epk。\n"
        << "                  `--static` 与 `--debug-build` 互斥（rc=2）：静态库\n"
        << "                  普遍没有调试版，改用默认/--independent 调试。\n"
        << "                  默认调试下 `输出调试文本` 与 spec `调试输出` 都写\n"
        << "                  stdout（后者保留全角引号/` | `/字节集原生格式）。\n"
        << "\n"
        << "exe 关键选项:\n"
        << "  --outlibdir <名>        仅 --independent：运行期释放目录名\n"
        << "  --no-prune              关闭可达性裁剪\n"
        << "  --quiet / --json        成功静默 / stdout 只输出 ecxx-cli/1 JSON\n"
        << "  --strict-all-return     恢复正确 ABI（通用型返回具体类型）\n"
        << "  --target-profile=<json> 目标 profile（默认 Windows x86）\n"
        << "  --recover-constants=<ref.e>[;ref2.e]  补缺失旧常量\n"
        << "  -ver A.B.C.D            RT_VERSION 文件版本（默认 1.0.0.0）\n"
        << "  --module-dir <dir>      追加 .ec 搜索目录（可重复；不查 CWD）\n"
        << "\n"
        << "ec / epk:\n"
        << "  ec  <module.e|project_dir> <out.ec>   模块 → .ec（带实现）\n"
        << "  epk <module.ec|project_dir> <out.epk> 模块 → EPK + 声明 .ec\n"
        << "  --force 跳过同名覆盖保护；--debug-build 保留调试命令与临时子程序\n"
        << "  --dump 仅 epk：额外输出诊断（仍写出 EPK/声明）\n"
        << "\n"
        << "linux:\n"
        << "  linux [--dynamic] <input> <out>  最小 ELF32（仅 krnln，不支持窗口）\n";
}

void print_help_options(std::ostream& out) {
    out << "全局选项:\n"
        << "  -h, --help      本命令（L0 精简）；详情用 ecxx help <主题>\n"
        << "  --help-full     完整帮助（全部选项与规则）\n"
        << "  --version       版本\n"
        << "  --self-test [--full]  内置自测（--full 含链接/运行/动态库/基准）\n"
        << "  --e-home <目录>  易语言安装根；全局、可重复。顺序 --e-home >\n"
        << "                  ECXX_E_HOME > 注册表 > ecxx.exe 目录（也可指向\n"
        << "                  lib 目录）；ECXX_E_HOME 用 `;` 分隔多个根。\n"
        << "\n"
        << "常用选项:\n"
        << "  --quiet / --json         成功静默 / stdout 只输出 JSON 结果对象\n"
        << "  --module-dir <dir>       追加 .ec 搜索目录（check/exe/ec/e2t/t2e）\n"
        << "  --tolerate-missing-resource  资源常量缺文件降级为告警（默认 rc=3）\n"
        << "  --lossy-gbk              文本工程 GBK 不可表示字符替换为 '?' 并告警\n"
        << "                           （check/exe/t2e；默认严格 rc=3）\n"
        << "  --verbose-warnings       t2e 输出全部警告（默认最多 50 条）\n"
        << "  --debug-build            调试版语义（不弹窗，错误走 stderr）\n"
        << "  --target-profile=<json>  目标 profile（默认 Windows x86）\n"
        << "  --strict-all-return      恢复正确 ABI（通用型返回具体类型）\n"
        << "  -ver A.B.C.D             RT_VERSION 文件版本\n";
}

void print_help_workflow(std::ostream& out) {
    out << "典型工作流:\n"
        << "\n"
        << "1) 新建并发布控制台工程（先测后发）:\n"
        << "   ecxx new proj --type console\n"
        << "   ecxx test proj            # 严格检查 + 调试运行\n"
        << "   ecxx exe proj out/proj.exe\n"
        << "\n"
        << "2) 窗口图片外置示例（--type image）:\n"
        << "   ecxx new proj --type image\n"
        << "   # 图片在 proj/资源/窗口资源/<id>.png；form.json 写 \"图片\": \"@<id>\"\n"
        << "   # 图片不要写 资源.desc.json 条目或 .常量；缺文件/非法 id 直接 rc=3\n"
        << "   ecxx test proj\n"
        << "\n"
        << "3) .e 编辑回环:\n"
        << "   ecxx e2t in.e txt        # .e → 文本工程\n"
        << "   # 编辑 代码/*.e.txt、窗口/*.form.json\n"
        << "   ecxx t2e txt out.e       # 文本工程 → .e\n"
        << "   ecxx test out.e\n"
        << "   ecxx exe out.e out.exe\n"
        << "\n"
        << "4) 模块 / EPK:\n"
        << "   ecxx ec proj out_src.ec  # 带实现源码模块\n"
        << "   ecxx epk proj out.epk    # 同时写同名声明 out.ec（无实现）\n"
        << "   # ec 输出不要与 epk 声明同名，否则声明桩会覆盖实现\n"
        << "\n"
        << "5) 资源定位:\n"
        << "   ecxx env                 # E 根/目录/关键文件\n"
        << "   ecxx lib-info krnln      # 支持库命令/类型/常量\n"
        << "   ecxx ec-info mod.ec      # 模块公开 API（默认概要）\n";
}

void print_help_language(std::ostream& out) {
    out << "易语言文本工程（ecxx language；别名 txt）:\n"
        << "\n"
        << "目录结构（文件名固定；源文件统一 UTF-8 无 BOM、LF）:\n"
        << "  配置.config.json        工程配置（程序类型/名称/版本/支持库/模块）\n"
        << "  代码/*.static.e.txt     普通程序集源码（.程序集 + .子程序 ...）\n"
        << "  代码/*.class.e.txt      类程序集源码（类名可作类型码）\n"
        << "  窗口/*.form.json        窗口/控件/菜单设计（见 ecxx help form）\n"
        << "  常量.e.txt              工程常量（.常量 名, \"值\"）\n"
        << "  全局变量.e.txt          工程全局变量（.全局变量 名, 类型）\n"
        << "  自定义类型.e.txt        .数据类型 + .成员 结构体声明\n"
        << "  资源/资源.desc.json     资源清单（schema ecxx-resources/1）\n"
        << "  资源/说明.txt           ecxx new 生成的文本资源示例\n"
        << "  资源/<其它文件>          无清单时自动合成为二进制资源常量\n"
        << "  资源/窗口资源/<id>.*    窗口声明资源外置（form 写 @img_<hash16>）\n"
        << "资源规则: 有清单时清单即白名单（只收录登记条目，未登记文件忽略）；\n"
        << "  无清单时 资源/ 下文件（递归，.txt 也按二进制）自动合成常量，\n"
        << "  按文件名去最后一个扩展名命名；图片目录/default.ico/清单自身除外。\n"
        << "程序类型: 0=窗口 1=控制台 2=DLL 1000=易模块；支持库至少 krnln。\n"
        << "入口规则:\n"
        << "  控制台/DLL/ec/epk 只能有一个 `_启动子程序`；`启动子程序`（无下划线）不算。\n"
        << "  窗口 exe 二选一：`_启动子程序` 或 `_启动窗口`；两者并存报错。\n"
        << "  `exe` 拒绝程序类型 1000（易模块）；请用 ec 或 epk。\n"
        << "\n"
        << "最小可编译源码（代码/main.static.e.txt）:\n"
        << "  .版本 2\n"
        << "  .支持库 krnln\n"
        << "  .程序集 main\n"
        << "  .子程序 _启动子程序, 整数型\n"
        << "  .局部变量 问候, 文本型\n"
        << "      问候 ＝ “你好，ecxx！”\n"
        << "      标准输出 (, 问候 ＋ 字符 (10))\n"
        << "      返回 (0)\n"
        << "  ' 配置用 ecxx new 生成；只编辑源码即可（声明文件见上）。\n"
        << "\n"
        << "写代码前先查支持库命令，不要猜:\n"
        << "  ecxx env --libs\n"
        << "  ecxx lib-info <短名>\n"
        << "  ecxx lib-info <短名> --commands --search <词>\n"
        << "  ecxx lib-info <短名> --command <名>\n"
        << "  ecxx lib-info <短名> --types\n"
        << "  ecxx ec-info <file.ec> --methods --search <词>\n"
        << "\n"
        << "校验/编译/回环:\n"
        << "  ecxx check <proj>            # 严格绑定/TAG 校验；--json 供自动化\n"
        << "  ecxx exe <proj> out.exe      # 默认普通编译（见 ecxx help build）\n"
        << "  ecxx t2e <proj> out.e        # 文本工程 → .e\n"
        << "  ecxx e2t in.e txt_dir        # .e → 文本工程\n"
        << "  ecxx new proj --type example # 读 proj/README.md 与源码注释\n"
        << "\n"
        << "调试（写代码时优先）:\n"
        << "  AI 最短流程（先测后发）:\n"
        << "    ecxx test proj         检查 + 调试运行（推荐先做）\n"
        << "    ecxx check proj        只做编译期检查（可选）\n"
        << "    ecxx exe proj out.exe  测试通过后再发布\n"
        << "  `test` 固定 debug 编译、8s 超时 kill 进程树、捕获 stdout/stderr\n"
        << "  并把生成程序的 GBK 输出自动转 UTF-8。\n"
        << "  `输出调试文本 (“...”)` 以 `* ...` 输出；spec `调试输出` 保留\n"
        << "  ` | ` / 全角引号格式。临时验证放 `_临时子程序`，并在\n"
        << "  `_启动子程序` 显式调用（不会自动执行）。\n"
        << "  只编译: ecxx exe --debug-build proj out.exe；发布编译会删除\n"
        << "  调试命令并清空 `_临时子程序`。\n"
        << "  定长数组: `.局部变量 数, 整数型, , \"5\"`（下标 1 起；多维平坦\n"
        << "  单下标按总元素数）。数组越界是运行期诊断，check 不报；用\n"
        << "  `ecxx test` 触发，输出直接带 `ecxx-debug: at file:line:col`。\n"
        << "  方法 TAG 与变量 TAG 不同：错误行第一个数是方法 TAG。\n"
        << "  `test` 运行错误 rc 在 bash 可能显示 127（实际 -1/0xFFFFFFFF）。\n"
        << "  类程序集最小写法: `ecxx new proj --type example` 的\n"
        << "  `代码/计数器类.class.e.txt`（控制台脚手架不含类文件）。\n"
        << "\n"
        << "窗口字段特例: ecxx help form；完整工作流: ecxx help workflow。\n";
}

void print_help_form(std::ostream& out) {
    out << "窗口 form.json 字段特例（AI 优先；本帮助即权威表）:\n"
        << "  通用：基本属性在条目顶层，专属属性在 `属性` 对象；默认值省略；\n"
        << "  值类型由支持库决定。下列结构化写法与旧 hex 并存、可混用。\n"
        << "\n"
        << "  分组框（容器）——子控件嵌套在容器的 `子控件`，坐标相对父控件：\n"
        << "    { \"组件类型\": \"分组框\", \"名称\": \"分组框1\",\n"
        << "      \"属性\": { \"标题\": \"筛查范围\" },\n"
        << "      \"子控件\": [ { \"组件类型\": \"组合框\", ... } ] }\n"
        << "    # 全默认分组框可写 \"属性默认\": true（不写 属性/扩展数据）\n"
        << "\n"
        << "  组合框（krnln）——列表项目/项目数值 可写数组（也接受旧 hex）：\n"
        << "    \"属性\": { \"列表项目\": [\"全部\",\"出口\",\"进口\"],\n"
        << "              \"项目数值\": [20,50,100], \"现行选中项\": 0 }\n"
        << "    # 列表项目 = GBK CStringArray；项目数值 = u32 数组；个数不必相等\n"
        << "    # 事件 `列表项被选择` 在条目 `事件` 对象里填方法名\n"
        << "\n"
        << "  属性默认：条目的属性全部等于支持库默认值时，e2t 写\n"
        << "    \"属性默认\": true  # 代替 属性/扩展数据；t2e 以空 base 写回\n"
        << "    # 默认块；旧 hex 兼容，非默认块不标记。\n"
        << "\n"
        << "  图片（UD1009/UD1010/UD1023）：\"图片\": \"@img_<sha256前16>\"\n"
        << "    # 文件放 资源/窗口资源/<id>.png|.gif|.jpg|.bmp|.ico；未知或图片组\n"
        << "    # 用 .bin；图片不写 资源.desc.json 条目、不生成 .常量；缺文件/非法\n"
        << "    # id/同 id 多扩展名 → t2e/check/exe rc=3（不静默丢图）。\n"
        << "\n"
        << "  高级选择夹（需 iext3，仅片段）——页边界：\n"
        << "    \"子夹数\": 26                        # 容器条目\n"
        << "    \"子控件\": [ { \"子夹索引\": 0, ... } ] # 每个直接子控件，0 基\n"
        << "\n"
        << "  高级表格（需 eGrid，仅表头列，无设计期单元格数据）：\n"
        << "    \"属性\": { \"列数\": 1, \"表头\": { \"版本\": 1, \"列\": [\n"
        << "      {\"标题\":\"序号\",\"宽度\":60,\"类型\":0,\"对齐\":1,"
           "\"标记\":2} ] } }\n"
        << "    # 列数 应与 列 数量一致（不一致给 warning，不改写）。\n"
        << "\n"
        << "  超级列表框（需 iext）——报表列可写列对象数组（也接受旧 hex）：\n"
        << "    \"属性\": { \"报表列\": [ { \"标题\": \"序号\", \"宽度\": 50,\n"
        << "      \"对齐\": 0, \"图片索引\": -1, \"图片居右\": false } ] }\n"
        << "    # 对齐 0=左 1=中 2=右；坏 GBK/尾随字节/标记非 0/1 回退 hex\n"
        << "\n"
        << "  字体：默认不写 `名称原始`；e2t --strict 保留整块 `扩展数据`。\n"
        << "\n"
        << "  回退：默认值省略；旧 hex 兼容；解析失败/旧版本/危险库仍写\n"
        << "  `扩展数据`（原始 hex）；`--strict` 总是原始 `扩展数据`。\n"
        << "\n"
        << "  可运行范例：ecxx new proj --type image\n";
}

void print_help_ai(std::ostream& out) {
    out << "AI/自动化注意:\n"
        << "  不要裸跑生成的 exe/EPK 产物（缺模块或运行错误会弹模态框并阻塞）。\n"
        << "  AI 最短流程（先测后发）:\n"
        << "    ecxx test proj        检查 + 调试运行（推荐先做；失败不运行）\n"
        << "    ecxx check proj       只做编译期检查（可选）\n"
        << "    ecxx exe proj out.exe 测试通过后再发布\n"
        << "  `test` 固定 debug 编译、统一出 CUI debug exe、超时/错误接管、\n"
        << "  捕获 stdout/stderr 并 GBK→UTF-8；默认 8s 超时 kill 进程树。\n"
        << "  `--timeout N`、`--json`、`--encoding utf8|gbk|auto`、`-- 参数`。\n"
        << "  已有 exe 用超时包装（超时 kill 进程树，rc=124）：\n"
        << "    powershell -File run-exe-timeout.ps1 -Exe <exe> `\n"
        << "      -Arguments @(...) -TimeoutSec 8 -OutputEncoding auto\n"
        << "  临时文件在脚本同目录 `tmp/probe-run`；auto=系统 ANSI（中文 GBK）。\n"
        << "  GUI 程序 rc=124 通常表示已成功启动并存活。\n"
        << "  调试版错误可能显示 EXIT -1 / 0xFFFFFFFF，bash 可能映射为 127。\n"
        << "\n"
        << "  入口规则: 控制台/DLL/ec/epk 唯一 `_启动子程序`；窗口 exe 在\n"
        << "  `_启动子程序` 与 `_启动窗口` 中二选一；`启动子程序`（无下划线）\n"
        << "  不是入口；**非 debug** `exe` 拒绝程序类型 1000；\n"
        << "  `--debug-build` 对 0/1/2/1000 统一生成 CUI exe。\n"
        << "\n"
        << "  JSON schema:\n"
        << "    check=ecxx-check/1        exe=ecxx-cli/1\n"
        << "    lib-info=ecxx-libmeta/1   ec-info=ecxx-ec-info/1\n"
        << "    env=ecxx-env/1            new=ecxx-new/1\n"
        << "    e2t/t2e/link-image/epk=ecxx-tool/1   test=ecxx-test/1\n"
        << "  `--json` 时 stdout 只输出一个 JSON 对象；先判断 ok/exit_code。\n"
        << "\n"
        << "  也可只编译: --debug-build（或 ECXX_DEBUG_BUILD=1）统一\n"
        << "  生成可运行 CUI exe：控制台/窗口/DLL/易模块都按 exe 发射，入口\n"
        << "  `_启动子程序`；DLL 不要求导出、模块公开方法保根；运行错误走\n"
        << "  stderr、不弹模态框。`ec`/`epk --debug-build` 同样只写 exe（输出\n"
        << "  `.ec`/`.epk` 扩展名替换为 `.exe`），不写 `.ec`/`.epk`。源码用\n"
        << "  `输出调试文本 (“...”)`，运行时以 `* ` 前缀输出到 stdout。\n"
        << "  spec `调试输出` 同样可用，保留全角引号、` | `、字节集/数组\n"
        << "  原生格式。`--static` 与 `--debug-build` 互斥（rc=2）；静态库\n"
        << "  普遍没有调试版，改用默认/--independent。临时验证放\n"
        << "  `_临时子程序`，必须在 `_启动子程序` 显式调用（不会自动执行）；\n"
        << "  发布编译会删除调试命令并清空 `_临时子程序`。\n"
        << "  运行报 `tag, offset` 时用 `ecxx debug-lookup <exe> <tag> <offset>`\n"
        << "  定位源码/语句（map 为 `<out.exe>.ecxxmap.json`）。\n"
        << "\n"
        << "  输出编码: ecxx 自身 stdout/stderr/JSON 均为 UTF-8（无 BOM）。\n"
        << "  生成程序的 `标准输出` 是系统 ANSI（中文 Windows 为 GBK）；\n"
        << "  `ecxx test` 已自动转 UTF-8。Python 中继请设 PYTHONIOENCODING=utf-8。\n"
        << "\n"
        << "  资源定位: env（E 根/目录/关键文件）→ lib-info <短名>（支持库）\n"
        << "            → ec-info <file.ec>（模块默认概要；--methods --search\n"
        << "            再 --method <tag>）。避免默认 --all（体积大）。\n"
        << "  大输出先收窄: --search <子串> / --limit <n|all>。\n"
        << "  单命令帮助: ecxx <命令> --help 或 ecxx help <命令>（全部命令）。\n"
        << "  t2e 默认最多 50 条警告；下游依赖完整 stderr 时加 --verbose-warnings。\n";
}

void print_help_exit_codes(std::ostream& out) {
    out << "退出码:\n"
        << "  0    成功\n"
        << "  1    有 error 诊断（check/windows --objects/emit-methods 绑定失败）\n"
        << "  2    用法/选项错误、参数个数不符、未知选项、互斥选项、profile/-ver 非法\n"
        << "  3    输入/容器/段/模型/AST/绑定前置失败、模块解析失败、缺支持库/\n"
        << "       GUID/版本、STATIC_LIB_MISSING、codegen 前置失败\n"
        << "  4    字节回环不一致，或 --debug-build 运行错误\n"
        << "  5    外部 link.exe 未启动/非 0，或产物写出失败\n"
        << "  6    codegen 明确 not implemented，或 emit 六段长度变化\n"
        << "  124  test / run-exe-timeout 超时（进程树已 kill）\n"
        << "  126/127  启动失败/路径不存在；调试错误 -1/0xFFFFFFFF 在 bash\n"
        << "       可能映射为 127（`ecxx test --json` 的 exit_code 如实为 -1）\n"
        << "\n"
        << "rc=3 是“万用失败码”；机器调用应结合 stderr 的 code（如\n"
        << "STATIC_LIB_MISSING、MODULE_NOT_FOUND、BIND_NOT_FOUND、LNK1104）\n"
        << "或 --json 的 diagnostics[].code 区分。\n";
}

void print_help_topics(std::ostream& out) {
    out << "ecxx help [主题]\n"
        << "\n"
        << "可用主题:\n"
        << "  commands    完整命令表（用法与说明）\n"
        << "  build       编译模式与 exe/ec/epk 关键选项\n"
        << "  options     全局选项与常用选项\n"
        << "  workflow    典型工作流（含 --type image 示例）\n"
        << "  language    文本工程结构/语法/查支持库命令（别名 txt）\n"
        << "  form        窗口 form.json 字段特例（图片/组合框/子夹/表头）\n"
        << "  ai          AI/自动化注意、test/调试、JSON schema\n"
        << "  exit-codes  退出码\n"
        << "  all         等同 ecxx --help-full（完整帮助）\n"
        << "\n"
        << "另有: ecxx --help（精简）、ecxx <命令> --help / ecxx help <命令>\n"
        << "（全部命令的单命令帮助：用法、完整参数、示例、下一步）。\n";
}

// --help-full：原有完整帮助（保留全部选项/分级/规则说明，避免信息丢失）。
void print_usage_full(std::ostream& out) {
    out << kProgramName << " — C++ 易语言编译器 " << kVersion << "\n"
        << "\n"
        << "用法:\n"
        << "  " << kProgramName << " <command> [参数]\n"
        << "  " << kProgramName
        << " --help | --help-full | --version | --self-test\n"
        << "分层主题: ecxx help commands|build|options|workflow|language|form|ai|exit-codes\n"
        << "          （ecxx help all 等同本帮助）\n"
        << "\n"
        << "命令:\n";
    for (const CommandSpec& command : kCommands) {
        if (command.hidden) continue;
        std::string line = "  ";
        line += command.name;
        if (!command.arguments.empty()) {
            line += ' ';
            line += command.arguments;
        }
        out << line;
        constexpr std::size_t kSummaryColumn = 36;
        const std::size_t width = help_display_width(line);
        if (width < kSummaryColumn) {
            out << std::string(kSummaryColumn - width, ' ');
        } else {
            out << ' ';
        }
        out << command.summary << "\n";
    }
    out << "\n"
        << "选项:\n"
        << "  -h, --help      显示精简帮助\n"
        << "  --help-full     显示本完整帮助\n"
        << "  --version       显示版本\n"
        << "  --self-test [--full]\n"
#ifdef ECXX_NO_SELF_TEST
        << "                 此构建不含自测（-Slim）；请使用开发构建\n"
#else
        << "                 运行内置自测（默认快速；--full 含链接/运行/动态库/基准）\n"
#endif
        << "  --e-home <目录>  指定易语言安装根（含 lib/ecom/static_lib），\n"
        << "                  全局选项、可重复；优先级 --e-home >\n"
        << "                  ECXX_E_HOME > 注册表 > ecxx.exe 目录 > 旧默认目录。\n"
        << "                  也可指向 lib 目录本身（容错）。环境变量\n"
        << "                  ECXX_E_HOME 可用 `;` 分隔多个根。\n"
        << "\n"
        << "exe 选项:\n"
        << "  编译模式: 默认/--dynamic 运行期加载外部 .fne（不打包）；\n"
        << "            --static 强制静态链接（缺 <短名>_static.lib 直接报错）；\n"
        << "            --independent 编译期内嵌 .fne 并原子释放再加载\n"
        << "  --quiet 成功时不打印进度；--json stdout 只输出 ecxx-cli/1\n"
        << "          结果对象（隐含 --quiet）\n"
        << "  --debug-build 统一生成可运行 CUI exe（控制台/窗口/DLL/易模块\n"
        << "          均按 exe 发射，入口 `_启动子程序`）；DLL debug 不产出\n"
        << "          DLL、模块 debug 保留公开方法根。`输出调试文本`/spec\n"
        << "          `调试输出` 同步写 stdout；后者保留全角引号/` | `/\n"
        << "          字节集原生格式。`--static` 与 `--debug-build` 互斥\n"
        << "          （rc=2 STATIC_DEBUG_UNSUPPORTED）\n"
        << "  通用型方法返回具体类型默认：4B 值只写 EAX，Double/日期/\n"
        << "          长整数写 EDX:EAX，不写 ECX(dt)\n"
        << "  --strict-all-return 恢复正确 ABI（同时写 EDX/ECX）\n"
        << "  --target-profile=<json> 或 ECXX_TARGET_PROFILE 加载目标\n"
        << "          profile（默认 Windows x86）\n"
        << "  --recover-constants=<ref.e>[;ref2.e] 普通编译时从参考 .e\n"
        << "          补当前工程缺失的旧常量（TAG+名+值类型一致；默认关闭，\n"
        << "          不覆盖已有常量）\n"
        << "  -ver A.B.C.D  RT_VERSION 文件版本（默认 1.0.0.0）\n"
        << "  --module-dir <dir> 追加 .ec 模块搜索目录（可重复；\n"
        << "          check/exe/ec/e2t/t2e）。顺序：绝对路径存在→用它；\n"
        << "          绝对缺失→--module-dir→工程目录→ET_ECOM_DIR→\n"
        << "          D:\\e\\ecom 等；相对→工程目录→--module-dir→\n"
        << "          ET_ECOM_DIR→安装目录。不查 CWD。\n"
        << "\n"
        << "ec/epk 选项:\n"
        << "  --debug-build 统一生成可运行 CUI exe，不写 .ec/.epk；输出路径\n"
        << "          的 `.ec`/`.epk` 扩展名替换为 `.exe`（无扩展名追加\n"
        << "          `.exe`）并打印实际 exe 路径。任何有 `_启动子程序` 的\n"
        << "          工程都可 debug（`ec` 绕过“必须程序类型 1000”检查）\n"
        << "\n"
        << "规则:\n"
        << "  自定义数据类型成员数组维长 0 报 ECL_10019（exe/ec/epk 不产出、\n"
        << "  check ok=false）；类程序集成员数组与普通局部/全局/程序集/\n"
        << "  窗口程序集变量数组长度 0/1/2 合法。排查可设\n"
        << "  ECXX_DYNAMIC_MEMBER_CLAMP=1 临时钳制为 1（仅模块导入）。\n"
        << "\n"
        << "运行期窗口工具:\n"
        << "  源码仓库可选工具（发布包不含）: tools/winctl → build/winctl.exe；\n"
        << "  仅开发树使用，输出 schema 仍为 ecxx-window/1。\n"
        << "\n"
        << "典型工作流:\n"
        << "  ecxx new proj --type console -> ecxx check proj -> ecxx exe proj out.exe\n"
        << "  ecxx new proj --type example -> 语法示例（全局变量/常量/内存/汇编/类）\n"
        << "  .e 编辑: e2t in.e txt -> 改文本 -> t2e txt out.e -> exe out.e out.exe\n"
        << "  模块:   ecxx ec proj out.ec（epk 生成的声明桩不含实现）\n"
        << "\n"
        << "退出码:\n"
        << "  0 成功；1 诊断错误（如 check）；2 用法错误；3 编译/绑定致命\n"
        << "  （无产物）；4 --debug-build 运行错误；6 codegen 未实现；\n"
        << "  124 运行超时（test/run-exe-timeout）；126/127 启动失败/路径不存在。\n"
        << "  调试运行错误常显示 EXIT -1 / 0xFFFFFFFF，bash 可能映射为 127；\n"
        << "  `ecxx test --json` 的 exit_code 如实给 -1。\n"
        << "\n"
        << "AI/自动化要点:\n"
        << "  不要裸跑生成的 exe/EPK 产物（缺模块会弹模态框并阻塞）。\n"
        << "  最短路径 `ecxx test proj`：检查+调试运行+超时+捕获。\n"
        << "  已有 exe 用：powershell -File run-exe-timeout.ps1 `\n"
        << "    -Exe <exe> -Arguments @(...) -TimeoutSec 8 -OutputEncoding auto\n"
        << "  GUI 程序 rc=124 通常表示已成功启动并存活。\n"
        << "  JSON: check=ecxx-check/1  exe=ecxx-cli/1  lib-info=ecxx-libmeta/1\n"
        << "        ec-info=ecxx-ec-info/1  env=ecxx-env/1  test=ecxx-test/1\n"
        << "        e2t/t2e/link-image/epk=ecxx-tool/1\n"
        << "  env 环境探测（不猜路径；默认摘要 <5KB）：\n"
        << "    ecxx env                 E 根及来源（--e-home/ECXX_E_HOME/注册表/\n"
        << "                             ecxx 目录）+ lib/ecom/static_lib/linker\n"
        << "                             + krnln.fne/.fnr/krnln_static.lib/link.exe\n"
        << "    ecxx env --json          roots/dirs/files/status（status=not_found\n"
        << "                             时仍 rc=0，并给 --e-home/ECXX_E_HOME 提示）\n"
        << "    ecxx env --libs [--search 子串] [--limit n|all]\n"
        << "                             支持库目录（短名/版本/是否 static.lib）\n"
        << "    ecxx env --modules ...  ecom 模块目录（名称/大小/修改时间）\n"
        << "    只给 --search 时同时展开 libs+modules；默认各 50 条，截断给\n"
        << "    “还有 N 项”提示。支持库语义版本用 lib-info <短名>。\n"
        << "  lib-info 分级（默认最小，按需展开，避免默认 ~1MB）：\n"
        << "    默认 / --json        概要（lib+计数+categories，<5KB）\n"
        << "    --types / --type X   类型目录 / 单类型详情\n"
        << "    --commands [--category X] [--search 子串]\n"
        << "                         命令目录（摘要；无 args/explain）\n"
        << "    --command X          单命令详情（args/explain/type_hex）\n"
        << "    --constants / --constant X  常量目录 / 详情\n"
        << "    --all                全量（约 1MB，慎用）；--internal 内部视图\n"
        << "    属性候选：--type/--all 的属性对象含 pick_texts（UTF-8 候选\n"
        << "      文本，如按钮类型 通常/默认）；ud_type=1000 用\n"
        << "      pick_choices[{value,text}]；无候选时省略。\n"
        << "    建议：概要 → --commands --search → --command 读参数\n"
        << "  ec-info 分级（默认最小 <10KB，避免裸读全量 2MB+）：\n"
        << "    默认 / --json        概要（counts + 类/命名程序集名 + 库，\n"
        << "                         不含 methods/constants/dlls 全量数组）\n"
        << "    --classes / --class X       类目录 / 单类方法摘要\n"
        << "    --assemblies / --assembly X 内部/工程程序集目录 / 详情\n"
        << "    --methods [--owner X] [--search 子串] [--limit n|all]\n"
        << "              [--offset n]      可调用项目录（默认 20 条，TAG 排序）\n"
        << "    --method X          单方法详情（params；内部另含 locals/段长）\n"
        << "    --types/--constants/--dlls/--globals 目录与单条详情\n"
        << "    --windows/--window X        仅内部/工程视图\n"
        << "    --all               旧全量（v11 约 2.26MB，慎用）\n"
        << "    --verbose/--internal 单独使用保持旧全量；内部概要用\n"
        << "                        --summary --internal\n"
        << "    --legacy-full 或 ECXX_EC_INFO_LEGACY=1 逐字节旧行为\n"
        << "    建议：概要 → --methods --search → --method <tag>\n";
}


// `ecxx help [主题]`：分层帮助入口。无主题列出主题；未知主题 rc=2。
int run_help_command(std::span<const std::string_view> args, std::ostream& out,
                     std::ostream& err) {
    if (args.size() > 1) {
        err << kProgramName << ": help 只接受一个主题\n\n";
        print_help_topics(err);
        return 2;
    }
    const std::string_view topic = args.empty() ? std::string_view{} : args[0];
    if (topic.empty() || topic == "--help" || topic == "-h" || topic == "help") {
        print_help_topics(out);
        return 0;
    }
    if (topic == "commands") {
        print_help_commands(out);
        return 0;
    }
    if (topic == "build") {
        print_help_build(out);
        return 0;
    }
    if (topic == "options") {
        print_help_options(out);
        return 0;
    }
    if (topic == "workflow") {
        print_help_workflow(out);
        return 0;
    }
    if (topic == "language" || topic == "txt") {
        print_help_language(out);
        return 0;
    }
    if (topic == "form") {
        print_help_form(out);
        return 0;
    }
    if (topic == "ai") {
        print_help_ai(out);
        return 0;
    }
    if (topic == "exit-codes") {
        print_help_exit_codes(out);
        return 0;
    }
    if (topic == "all") {
        print_usage_full(out);
        return 0;
    }
    // `ecxx help <命令名>` = `ecxx <命令> --help`（hidden 命令不公开）。
    if (const CommandSpec* command = find_command_spec(topic);
        command != nullptr && !command->hidden) {
        print_command_help(out, *command);
        return 0;
    }
    err << kProgramName << ": help: 未知主题「" << topic << "」\n"
        << "可用主题: commands build options workflow language form ai "
           "exit-codes all\n"
        << "（ecxx help 不带主题可查看说明）\n";
    return 2;
}

namespace {

// 命令执行期间把统一搜索环境的初始化 warning（ECXX_E_HOME 非法条目）
// 写入命令的 err 流；--help/--version/--self-test 不构造本 guard。
struct LibraryEnvWarningStream {
    explicit LibraryEnvWarningStream(std::ostream& err) {
        common::set_library_env_warning_stream(&err);
    }
    ~LibraryEnvWarningStream() {
        common::set_library_env_warning_stream(nullptr);
    }
    LibraryEnvWarningStream(const LibraryEnvWarningStream&) = delete;
    LibraryEnvWarningStream& operator=(const LibraryEnvWarningStream&) = delete;
};

void print_e_home_usage(std::ostream& err) {
    err << "用法: " << kProgramName
        << " <command> [参数] --e-home <目录>\n";
}

}  // namespace

int dispatch(std::span<const std::string_view> args, std::ostream& out,
             std::ostream& err, std::chrono::steady_clock::time_point startup) {
    if (args.empty()) {
        err << kProgramName << ": missing command\n\n";
        print_usage(err);
        return 2;
    }

    // 全局 `--e-home <dir>` / `--e-home=<dir>`：前置扫描并剔除，其余参数
    // 原样交给命令。可重复（按命令行顺序）；缺值/不存在/非目录 → rc=2。
    // `--` 终止符之后不再扫描（避免误吞命令自身的同名位置参数）。
    std::vector<std::string_view> filtered;
    filtered.reserve(args.size());
    std::vector<std::string> e_homes;
    bool want_e_home_value = false;
    bool after_terminator = false;
    for (const std::string_view argument : args) {
        if (after_terminator) {
            filtered.push_back(argument);
            continue;
        }
        if (argument == "--") {
            after_terminator = true;
            filtered.push_back(argument);
            continue;
        }
        if (want_e_home_value) {
            want_e_home_value = false;
            if (argument.empty() || !common::directory_exists(argument)) {
                err << kProgramName
                    << ": --e-home 需要已存在的目录: " << argument << "\n";
                print_e_home_usage(err);
                return 2;
            }
            e_homes.emplace_back(argument);
            continue;
        }
        if (argument == "--e-home") {
            want_e_home_value = true;
            continue;
        }
        constexpr std::string_view kAssign = "--e-home=";
        if (argument.rfind(kAssign, 0) == 0) {
            const std::string_view value = argument.substr(kAssign.size());
            if (value.empty() || !common::directory_exists(value)) {
                err << kProgramName
                    << ": --e-home 需要已存在的目录: " << value << "\n";
                print_e_home_usage(err);
                return 2;
            }
            e_homes.emplace_back(value);
            continue;
        }
        filtered.push_back(argument);
    }
    if (want_e_home_value) {
        err << kProgramName << ": --e-home 需要目录参数\n";
        print_e_home_usage(err);
        return 2;
    }
    // 注入 CLI 值（仅保存/规范化，不触发注册表或目录探测）。
    common::set_cli_e_homes(std::move(e_homes));

    const std::span<const std::string_view> effective(filtered);
    if (effective.empty()) {
        err << kProgramName << ": missing command\n\n";
        print_usage(err);
        return 2;
    }

    const std::string_view first = effective.front();
    if (first == "--help" || first == "-h") {
        print_usage(out);
        return 0;
    }
    if (first == "--help-full") {
        // 完整帮助（信息与旧版 --help 相同）；--help 只保留精简常用面。
        print_usage_full(out);
        return 0;
    }
    if (first == "--version") {
        out << kProgramName << ' ' << kVersion << '\n';
        return 0;
    }
    if (first == "--self-test") {
        // --help/--version/--self-test 不读取任何文件、不加载工程资源。
        const bool full = effective.size() >= 2 && effective[1] == "--full";
        return full ? run_self_test_full(out, startup)
                    : run_self_test(out, startup);
    }
    if (first == "help") {
        // 分层帮助：不加载工程/支持库。
        return run_help_command(effective.subspan(1), out, err);
    }

    // 统一的单命令帮助：`ecxx <命令> --help` / `-h`。在命令分发前拦截，
    // 不构造 LibraryEnvWarningStream，也不进入各命令的参数解析。
    if (command_args_want_help(effective.subspan(1))) {
        if (const CommandSpec* command = find_command_spec(first);
            command != nullptr && !command->hidden) {
            print_command_help(out, *command);
            return 0;
        }
    }

    LibraryEnvWarningStream warning_stream(err);
    for (const CommandSpec& command : kCommands) {
        if (command.name == first) {
            CommandContext context{command.name, effective.subspan(1), out,
                                   err};
            return command.handler(context);
        }
    }

    if (!first.empty() && first.front() == '-') {
        err << kProgramName << ": unknown option: " << first << "\n\n";
    } else {
        err << kProgramName << ": unknown command: " << first << "\n\n";
    }
    print_usage(err);
    return 2;
}

int run(const std::vector<std::string>& args, std::ostream& out, std::ostream& err,
        std::chrono::steady_clock::time_point startup) {
    std::vector<std::string_view> views;
    views.reserve(args.size());
    for (const std::string& argument : args) views.emplace_back(argument);
    std::span<const std::string_view> all(views);
    return dispatch(all, out, err, startup);
}
}  // namespace ecxx::cli
