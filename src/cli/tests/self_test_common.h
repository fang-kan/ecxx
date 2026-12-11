// ecxx — 自测公共定义：注册表 / 统计 / 共享 helper
#pragma once

#include "cli/self_test.h"

#include "ast/ast.h"
#include "bind/bind.h"
#include "cli/cli.h"
#include "codec/emit_e.h"
#include "codec/parse_e.h"
#include "codegen/coff.h"
#include "codegen/dynamic_libs.h"
#include "codegen/method_codegen.h"
#include "codegen/program_object.h"
#include "codegen/templates.h"
#include "codegen/x86_emitter.h"
#include "common/bytes.h"
#include "common/encoding.h"
#include "common/file_io.h"
#include "common/hash.h"
#include "common/json.h"
#include "common/result.h"
#include "container/container.h"
#include "libmeta/reader.h"
#include "link/link.h"
#include "model/module_segment.h"
#include "model/program_segment.h"
#include "model/resource_segment.h"
#include "text/emit_txt.h"
#include "libmeta/view.h"
#include "text/parse_txt.h"
#include "text/symbol_names.h"
#include "model/window_model.h"
#include "model/window_object.h"
#include "text/form_json.h"
#include "writer/container_writer.h"
#include "writer/program_writer.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <iterator>
#include <optional>
#include <ostream>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecxx::cli {
namespace detail {

using common::Status;
using BenchClock = std::chrono::steady_clock;

// 批 86（C86-1）：默认/`--dynamic`/`--independent` 非 DLL exe 走
// LinkImage + loader，不再打印 `link_exit=0 unresolved=0`（该行只属于
// `--static` 的 COFF 链接）。测试统一用本判据表示“exe 构建成功”。
inline bool exe_build_ok(std::string_view out) {
    return out.find("link_exit=0") != std::string_view::npos ||
           out.find("exe: default image=") != std::string_view::npos ||
           out.find("exe: independent image=") != std::string_view::npos ||
           out.find("exe: dll=") != std::string_view::npos;
}

enum class TestGroup : std::size_t {
    kBytes = 0,
    kEncoding = 1,
    kHash = 2,
    kFile = 3,
    kCli = 4,
    kContainer = 5,
    kModel = 6,
    kCodegen = 7,
    kAst = 8,
    kEmit = 9,
    kLibmeta = 10,
};

struct TestCase {
    std::string_view name;
    TestGroup group;
    Status (*function)();
    // true = 仅 --self-test --full 运行（链接/运行 exe、动态库、ECL 对拍、
    // 性能基准与窗口工程等重用例）。
    bool full_only = false;
};

inline constexpr std::size_t kGroupCount = 11;

struct W2Stats {
    std::size_t segments_parsed = 0;
    std::size_t synth_containers = 0;
    std::size_t errors_checked = 0;
};

struct W3Stats {
    std::size_t roundtrips = 0;  // 逐字节相同的写回对比次数
    std::size_t rebuilds = 0;    // 校验重算修正验证次数
};

struct W4Stats {
    std::size_t programs_parsed = 0;
    std::size_t errors_checked = 0;
    std::size_t cli_infos = 0;
};

struct W5aStats {
    std::size_t resources_parsed = 0;
    std::size_t errors_checked = 0;
    std::size_t cli_calls = 0;
};

struct W5bStats {
    std::size_t windows = 0;
    std::size_t controls = 0;
    std::size_t menus = 0;
    std::size_t aligned = 0;
    std::size_t samples = 0;
    std::size_t errors_checked = 0;
};

struct W5cStats {
    std::size_t samples = 0;
    std::size_t objects = 0;
    std::size_t bound = 0;
    std::size_t events = 0;
    std::size_t missing = 0;
    std::size_t negative_checked = 0;
};

struct W9Stats {
    std::size_t invalid_checked = 0;
    std::size_t synthetic_methods = 0;
    std::size_t recovery_diagnostics = 0;

    std::size_t probe_files = 0;
    std::size_t probe_methods = 0;
    std::size_t probe_nodes = 0;
    std::size_t probe_r6_nodes = 0;
    std::size_t probe_refs = 0;
    std::size_t probe_unknown = 0;
    std::size_t probe_entries = 0;
    std::size_t probe_consumed = 0;
    std::size_t probe_arena = 0;
    std::size_t probe_bytes = 0;
    double probe_parse_ms = 0.0;

    std::size_t bench_methods = 0;
    std::size_t bench_nodes = 0;
    std::size_t bench_r6_nodes = 0;
    std::size_t bench_refs = 0;
    std::size_t bench_unknown = 0;
    std::size_t bench_entries = 0;
    std::size_t bench_consumed = 0;
    std::size_t bench_bytes = 0;
    std::size_t bench_arena = 0;
    double bench_ms = 0.0;
};

struct W16aStats {
    std::size_t coff_checks = 0;
    std::size_t template_checks = 0;
    int link_exit = -1;
    int run_exit = -1;
};

struct W12Stats {
    std::size_t synthetic_methods = 0;
    std::size_t synthetic_identical = 0;
    std::size_t probe_files = 0;
    std::size_t probe_methods = 0;
    std::size_t probe_identical = 0;
    std::size_t mutated = 0;
    std::size_t rejected = 0;
    double probe_ms = 0.0;
    std::size_t probe_bytes = 0;
};

struct W27c1Stats {
    std::uint32_t methods = 0;
    std::uint32_t identical = 0;
    std::uint32_t normalized = 0;
    std::uint32_t diff = 0;
};

struct W15Stats {
    std::size_t instructions = 0;
    std::size_t links = 0;
    std::string a_actual;
    std::string a_expected;
    std::string b_actual;
    std::string b_expected;
    std::string c_actual;
    std::string c_expected;
};

struct W16Stats {
    std::size_t ecode_bytes = 0;
    int empty_run = -1;
    int console_run = -1;
    bool ecl_seen = false;
    bool ecl_identical = false;
    bool reject_ok = false;
    std::size_t links = 0;
};

struct W17Stats {
    int expr_cases = 0;
    int local_cases = 0;
    int global_cases = 0;
    std::size_t methods = 0;
    int arithmetic_result = 0;
    int locals_result = 0;
    double double_result = 0.0;
    int global_result = 0;
    double bench_ms = 0.0;
};

struct W18Stats {
    std::size_t calls = 0;
    std::size_t texts = 0;
    std::size_t links = 0;
    std::size_t outputs = 0;
    double max_total_ms = 0.0;
    std::string console_stdout;
    std::string text_stdout;
    std::string arith_stdout;
};

struct W22A2Stats {
    std::size_t dynamic_calls = 0;
    std::size_t text_calls = 0;
    std::size_t notify_alloc = 0;
    std::size_t notify_free = 0;
    std::size_t cases = 0;
    std::size_t ecl_compared = 0;
    double max_startup_ms = 0.0;
    std::size_t max_first_call_us = 0;
    std::string int_stdout;
    std::string text_stdout;
    std::string notify_stdout;
};

struct W19Stats {
    std::size_t outputs = 0;
    double gen_ms = 0.0;
    std::size_t gen_methods = 0;
    std::string ctrl_a;
    std::string ctrl_b;
    std::string judge_loops;
};

struct W20AStats {
    std::size_t arrays = 0;
    std::size_t counts = 0;
    std::size_t outputs = 0;
    std::size_t gen_methods = 0;
    double gen_ms = 0.0;
    std::string arrtext_a;
    std::string arrtext_b;
    std::string synth;
};

struct W20B1Stats {
    std::size_t outputs = 0;
    std::size_t gen_methods = 0;
    std::size_t heap_allocs = 0;
    std::size_t heap_frees = 0;
    double gen_ms = 0.0;
    std::string redef;
    std::string clear;
    std::string copy;
};

struct W20C1Stats {
    std::size_t layouts = 0;
    std::size_t members = 0;
    std::size_t copies = 0;
    std::size_t outputs = 0;
    std::size_t gen_methods = 0;
    double gen_ms = 0.0;
    std::string point;
    std::string value;
    std::string nested;
};

struct W20DStats {
    std::size_t methods = 0;
    std::size_t calls = 0;
    std::size_t recursive = 0;
    std::size_t outputs = 0;
    std::size_t gen_methods = 0;
    double gen_ms = 0.0;
    std::string add;
    std::string factorial;
    std::string chain;
};

struct W20C2AStats {
    std::size_t classes = 0;
    std::size_t methods = 0;
    std::size_t ctors = 0;
    std::size_t dtors = 0;
    std::size_t outputs = 0;
    std::string counter;
    std::string params;
    std::string destroy_order;
};

struct W20C2BStats {
    std::size_t classes = 0;
    std::size_t methods = 0;
    std::size_t outputs = 0;
    std::string override_out;
    std::string virtual_out;
    std::string ctor_dtor_out;
};

struct W20C3AStats {
    std::size_t statics = 0;
    std::size_t refs = 0;
    std::size_t outputs = 0;
    std::size_t gen_methods = 0;
    double gen_ms = 0.0;
    std::string static_out;
    std::string swap_out;
    std::string more_out;
};

struct W20C3BStats {
    std::size_t array_params = 0;
    std::size_t mutate = 0;
    std::size_t globals = 0;
    std::size_t outputs = 0;
    std::size_t gen_methods = 0;
    double gen_ms = 0.0;
    std::string sum_out;
    std::string mutate_out;
    std::string global_out;
};

struct W20C4Stats {
    std::size_t bytes = 0;
    std::size_t len = 0;
    std::string text;
    std::size_t outputs = 0;
    std::size_t gen_methods = 0;
    double gen_ms = 0.0;
    std::string len_out;
    std::string text_out;
    std::string copy_out;
};

struct W27C2Stats {
    bool console_seen = false;
    bool console_ok = false;
    bool test1_seen = false;
    bool test1_ok = false;
    bool test5_seen = false;
    bool test5_ok = false;
    bool synth_ok = false;
    bool bench_seen = false;
    double bench_ms = 0.0;
    std::size_t bench_bytes = 0;
};

struct W27D1Stats {
    bool console_seen = false;
    bool console_ok = false;
    bool test1_seen = false;
    bool test1_ok = false;
    bool test5_seen = false;
    bool test5_ok = false;
    bool minimal_seen = false;
    bool minimal_ok = false;
    bool synth_ok = false;
    double console_ms = 0.0;
    double test1_ms = 0.0;
    bool bench_seen = false;
    bool bench_ok = false;
    double bench_build_ms = 0.0;
    std::size_t bench_bytes = 0;
};

struct W34Stats {
    std::size_t methods = 0;
    std::size_t methods_kept = 0;
    std::size_t globals = 0;
    std::size_t globals_kept = 0;
    std::size_t consts = 0;
    std::size_t consts_kept = 0;
    std::size_t types = 0;
    std::size_t types_kept = 0;
    std::size_t bytes_kept = 0;
    std::size_t bytes_total = 0;
    bool compile_seen = false;
    std::size_t default_methods = 0;
    std::size_t noprune_methods = 0;
    std::size_t default_ecode = 0;
    std::size_t noprune_ecode = 0;
    std::size_t default_exe_bytes = 0;
    std::size_t noprune_exe_bytes = 0;
    bool h1_seen = false;
    std::size_t h1_ok = 0;
    std::size_t h1_total = 0;
    bool perf_seen = false;
    double plan_ms = 0.0;
};

struct W27D2Stats {
    std::size_t probes = 0;
    std::size_t identical = 0;
    std::size_t ecl = 0;
    std::size_t etags = 0;
    double bench_total_ms = 0.0;
    double bench_single_ms = 0.0;
    bool bench_ok = false;
};

struct W27C1BStats {
    std::size_t index_read = 0;
    std::size_t index_write = 0;
    std::size_t index_nested = 0;
    std::size_t identical = 0;
    std::size_t e2t = 0;
    std::string sha;
};

struct W13Stats {
    std::size_t files = 0;
    std::size_t bytes = 0;
    std::size_t json = 0;
    std::size_t render = 0;
};

struct W26AStats {
    std::size_t windows = 0;
    std::size_t forms = 0;
};

struct W26B1Stats {
    std::size_t windows = 0;
    std::size_t controls = 0;
    std::size_t menus = 0;
    std::size_t roundtrip = 0;
    std::size_t files = 0;
    double client_ms = 0.0;
    bool client_seen = false;
};

struct W26B2Stats {
    std::size_t t2e = 0;
    std::size_t ecl = 0;
    std::size_t children = 0;
    std::size_t sha_matches = 0;
    std::size_t sha_total = 0;
    double test1_ms = 0.0;
    bool test1_seen = false;
};

// B16-1：`ecxx ec` 模块生成/ECL 消费者统计。
struct B16EcStats {
    std::size_t generated = 0;   // 成功生成的 .ec 数
    std::size_t ecl_ok = 0;      // ECL 消费者编译成功且运行输出 5
    std::size_t ecl_skipped = 0;  // ECL 环境不可用/超时（-17）导致的跳过
    std::size_t selfread = 0;    // ecxx 自读回运行输出 5
    std::size_t golden = 0;      // Desktop/code/test2/ec.e 黄金样本结构对拍通过
    double e_path_ms = 0.0;      // `.e` 直读生成耗时
    bool e_path_seen = false;
};

struct W6AStats {
    std::size_t modules = 0;
    std::size_t symbols = 0;
    std::size_t groups = 0;
    std::size_t events = 0;
    std::size_t module_symbols = 0;
    double parse_ms = 0.0;
    bool big_seen = false;
    bool e2t_seen = false;
    bool console_seen = false;
};

struct W13BStats {
    std::size_t projects = 0;
    std::size_t methods = 0;
    std::size_t vars = 0;
    std::size_t unresolved = 0;
    std::size_t roundtrip_files = 0;
    std::size_t roundtrip_diffs = 0;
    // 外部参考 etecmd 不存在时跳过 emit.roundtrip（环境相关，不算失败）。
    bool roundtrip_skipped = false;
    double minimal_ms = 0.0;
    double probes_ms = 0.0;
    std::string diff_report;
};

struct W10BStats {
    std::size_t projects = 0;
    std::size_t bound = 0;
    std::size_t tags = 0;
    std::size_t notfound = 0;
    std::size_t ambiguous = 0;
    std::size_t tag_errors = 0;
    std::size_t e_samples = 0;
    double probes_ms = 0.0;
    double bind_ms = 0.0;
    std::string report;
};

struct W10DStats {
    std::size_t valid = 0;
    std::size_t too_few = 0;
    std::size_t too_many = 0;
    std::size_t ref_required = 0;
    std::size_t array_required = 0;
};

struct W7A1Stats {
    std::size_t krnln_commands = 0;
    std::size_t krnln_types = 0;
    std::size_t krnln_constants = 0;
    std::size_t krnln_varargs = 0;
    std::size_t spec_commands = 0;
    std::size_t spec_types = 0;
    std::size_t spec_constants = 0;
    bool spec_present = false;
    double first_ms = 0.0;
    double second_ms = 0.0;
    std::uint64_t cache_hits = 0;
    std::uint64_t cache_loads = 0;
    std::size_t cli_checks = 0;
};

struct W7A2Stats {
    std::size_t libs = 0;
    std::size_t commands = 0;
    std::size_t fallback = 0;
    std::size_t cli_checks = 0;
};

struct W6BStats {
    std::size_t modules = 0;
    std::size_t methods = 0;
    std::size_t tagmap = 0;
    std::size_t outputs = 0;
    double compile_ms = 0.0;
};

extern W2Stats g_w2_stats;
extern double g_w2_parse_1m_ms;
extern W3Stats g_w3_stats;
extern W4Stats g_w4_stats;
extern W5aStats g_w5a_stats;
extern double g_w5a_parse_ms;
extern W5bStats g_w5b_stats;
extern double g_w5b_client_ms;
extern bool g_w5b_client_seen;
extern W5cStats g_w5c_stats;
extern double g_w5c_client_build_ms;
extern bool g_w5c_client_seen;
extern W9Stats g_w9_stats;
extern W16aStats g_w16a_stats;
extern std::string g_w16a_diff_report;
extern W12Stats g_w12_stats;
extern W27c1Stats g_w27c1_stats;
extern W15Stats g_w15_stats;
extern W16Stats g_w16_stats;
extern W17Stats g_w17_stats;
extern W18Stats g_w18_stats;
extern W22A2Stats g_w22a2_stats;
extern W34Stats g_w34_stats;
extern W19Stats g_w19_stats;
extern W20AStats g_w20a_stats;
extern W20B1Stats g_w20b1_stats;
extern W20C1Stats g_w20c1_stats;
extern W20DStats g_w20d_stats;
extern W20C2AStats g_w20c2a_stats;
extern W20C2BStats g_w20c2b_stats;
extern W20C3AStats g_w20c3a_stats;
extern W20C3BStats g_w20c3b_stats;
extern W20C4Stats g_w20c4_stats;
extern W27C2Stats g_w27c2_stats;
extern W27D1Stats g_w27d1_stats;
extern W27D2Stats g_w27d2_stats;
extern W27C1BStats g_w27c1b_stats;
extern W13Stats g_w13_stats;
extern W26AStats g_w26a_stats;
extern W26B1Stats g_w26b1_stats;
extern W26B2Stats g_w26b2_stats;
extern B16EcStats g_b16_ec_stats;
extern W6AStats g_w6a_stats;
extern W13BStats g_w13b_stats;
extern W10BStats g_w10b_stats;
extern W10DStats g_w10d_stats;
extern W7A1Stats g_w7a1_stats;
extern W7A2Stats g_w7a2_stats;
extern W6BStats g_w6b_stats;
extern bool g_selftest_full;

class TempFileGuard {
public:
    explicit TempFileGuard(std::string path) : path_(std::move(path)) {}
    ~TempFileGuard() {
        if (!path_.empty()) (void)common::remove_file(path_);
    }
    TempFileGuard(const TempFileGuard&) = delete;
    TempFileGuard& operator=(const TempFileGuard&) = delete;

    const std::string& path() const { return path_; }
    void dismiss() { path_.clear(); }

private:
    std::string path_;
};

struct CliResult {
    int code = 0;
    std::string out;
    std::string err;
};


double elapsed_ms(BenchClock::time_point from, BenchClock::time_point to);
Status fail(std::string message);
Status expect_u64(std::uint64_t actual, std::uint64_t expected,
                  std::string_view what);
Status expect_str(std::string_view actual, std::string_view expected,
                  std::string_view what);
Status expect_offset(const Status& status, std::uint64_t expected,
                     std::string_view what);
Status expect_bytes_equal(std::span<const std::uint8_t> actual,
                          std::span<const std::uint8_t> expected,
                          std::string_view what);
// 自测临时目录根（不带尾部分隔符）：ECXX_SELFTEST_TMP > 仓库 tmp/selftest >
// GetTempPathW；失败返回空。见 memory/antivirus-temp.md。
std::string self_test_tmp_root();
std::string temp_directory();
std::string unique_temp_file(std::string_view prefix);
CliResult run_cli(const std::vector<std::string>& args);
std::string w9_desktop_root();
std::string unique_w16a_directory();
Status wait_child_exit(HANDLE process, DWORD timeout_ms,
                       std::string_view label, DWORD& exit_code);
Status run_executable_checked(std::string_view path, int& exit_code);
Status run_executable_capture(std::string_view path, int& exit_code,
                              std::string& stdout_bytes);
void remove_directory_tree(std::string_view directory);
std::string w12_hex(std::uint32_t value);
std::string w16_repo_root();
std::string w16_console_path();
Status w16_load_txt_probe(const std::string& probe, ast::Program& program);
std::size_t w18_field(std::string_view text, std::string_view key);
double w18_total_ms(std::string_view text);
std::string w18_escape(std::string_view bytes);
std::string w13b_repo_root();
std::string w13b_probe_path(const std::string& root, const char* name);
std::string w13b_make_directory();
std::string w13b_etecmd_path();
// 可选外部客户端大样本（ECXX_TEST3_CLIENT_E）；未设置时返回空，用例跳过。
std::string test3_client_sample_path();
// 外部 test2 样本（ECXX_TEST2_DIR，例如 C:\Users\fang\Desktop\code\test2）；
// 未设置时返回空，用例跳过。
std::string test2_external_sample_path(const char* name);
std::string w13b_absolute(std::string_view path);
Status w13b_run_process(const std::string& executable,
                        const std::vector<std::string>& arguments,
                        int& exit_code);
// 运行进程并把 stdout+stderr 重定向到临时文件后读回（ECL 输出判定用）。
Status run_process_capture(const std::string& executable,
                           const std::vector<std::string>& arguments,
                           int& exit_code, std::string& output_bytes);
Status w13b_write_project(
    const std::string& directory,
    const std::vector<std::pair<std::string, std::string>>& files);
std::string w13b_normalize(std::string_view text);
std::string w13b_relative_to(const std::string& directory,
                             const std::filesystem::path& path);
extern const char* const kW13BProbes[10];
std::uint64_t w9_double_bits(double value);
std::string w27d2_ecl_path();
std::string w27d2_epath();
Status w9_parse_path(const std::string& path, ast::Program& program,
                     double& parse_ms, std::size_t& file_size,
                     std::vector<std::size_t>* assembly_members);
ast::RefId w13_add_ref(ast::AstBuilder& builder, ast::RefKind kind,
                       std::uint32_t tag, std::string_view name,
                       std::uint16_t lib, bool bound);
ast::StmtId w13_call(ast::AstBuilder& builder, ast::RefId callee,
                     std::span<const ast::ExprId> args,
                     ast::MemberStyle style, ast::ExprId receiver);
ast::StmtId w13_root_block(ast::AstBuilder& builder,
                           std::span<const ast::StmtId> stmts);
const text::TextFile* w13_find_file(const text::TextProject& project,
                                    std::string_view path);
std::string_view w13_file_text(const text::TextFile& file);

void put_u32(std::vector<std::uint8_t>& bytes, std::size_t offset,
             std::uint32_t value);

struct SynthSegment {
    std::uint32_t type_tag = 0;
    std::string_view name;
    std::uint32_t ordinal = 0;
    std::uint32_t flags = 0;
    std::vector<std::uint8_t> data;
};

Status build_synthetic_container(std::span<const SynthSegment> segments,
                                 std::vector<std::uint8_t>& out);
Status write_gbk_lenstr(common::ByteWriter& writer, std::string_view utf8);
double bench_writer_1m();
double bench_gbk_1m();
double bench_w5a_resource_500k();
std::string_view group_name(TestGroup group);
bool selftest_runs(const TestCase& test);

struct TestRegistry {
    // 同名 tag 允许多次注册（不同测试文件各自注册同一批 tag），
    // add 会把它们追加到同一个按 tag 的条目中；section 返回合并后的
    // span。这样后注册的用例不会被先注册的遮蔽。
    void add(std::string_view tag, std::span<const TestCase> tests);
    std::span<const TestCase> section(std::string_view tag) const;

private:
    struct Entry {
        std::string tag;
        std::vector<TestCase> tests;
    };
    std::vector<Entry> entries_;
};

}  // namespace detail
}  // namespace ecxx::cli
