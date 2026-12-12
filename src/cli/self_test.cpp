// ecxx — 自测注册表与运行器

#include "cli/self_test.h"

#ifdef ECXX_NO_SELF_TEST

namespace ecxx::cli {

// 发布瘦身构建（scripts/build.ps1 -Slim）不编入 src/cli/tests/*，也不引用
// 测试注册表符号。保留命令面，但明确拒绝并返回 rc=2（与参数错误一致）。
int run_self_test(std::ostream& out,
                  std::chrono::steady_clock::time_point /*startup*/) {
    out << "ecxx: 此构建不含自测（-Slim）；请使用开发构建运行 --self-test\n";
    return 2;
}

int run_self_test_full(std::ostream& out,
                       std::chrono::steady_clock::time_point startup) {
    return run_self_test(out, startup);
}

}  // namespace ecxx::cli

#else

#include "cli/tests/self_test_common.h"

namespace ecxx::cli {

using detail::BenchClock;

static int run_self_test_mode(std::ostream& out,
                              detail::BenchClock::time_point startup,
                              bool full) {
    using namespace detail;
    // 逐行刷新：默认自测若在某个用例里崩溃，行缓冲能保留最后执行的用例名
    // （JIT 用例崩溃时避免丢失整块缓冲）。
    out << std::unitbuf;
    g_selftest_full = full;
    TestRegistry registry;
    RegisterCommonTests(registry);
    RegisterBenchTests(registry);
    RegisterContainerTests(registry);
    RegisterModelTests(registry);
    RegisterWindowTests(registry);
    RegisterAstCodecTests(registry);
    RegisterW27Tests(registry);
    RegisterCodegenTests(registry);
    RegisterExecTests(registry);
    RegisterStatementTests(registry);
    RegisterCoffTests(registry);
    RegisterModuleTests(registry);
    RegisterTextTests(registry);
    RegisterNewTests(registry);
    RegisterWindowFormTests(registry);
    RegisterWindowPropertyProbeTests(registry);
    RegisterWindowPropertyClientTests(registry);
    RegisterBindTests(registry);
    RegisterLibmetaTests(registry);
    RegisterLibraryEnvTests(registry);
    RegisterW22A1Tests(registry);
    RegisterW34Tests(registry);
    RegisterDynamicTests(registry);

    // 回归守卫：同名 tag 的多次注册必须合并，不能被第一个注册遮蔽。
    // W5b 同时有 model（extension_flags_by_tag）与 window（31 项 wpp_* 等）
    // 两组；修复前 window 组被遮蔽，默认统计 windows=0 且少跑 31 项。
    // 通过时不输出行，避免影响 PASS 计数口径；失败直接报错退出。
    {
        const auto w5b = registry.section("W5b");
        bool has_model = false;
        bool has_window = false;
        for (const TestCase& test : w5b) {
            if (test.name == "extension_flags_by_tag") has_model = true;
            if (test.name == "wpp_advtab_page_indices") has_window = true;
        }
        if (!has_model || !has_window) {
            out << "FAIL registry.merged_tags: W5b 未合并 model/window 注册"
                << " (size=" << w5b.size() << ", model=" << has_model
                << ", window=" << has_window << ")\n";
            return 1;
        }
    }

    const auto entry = BenchClock::now();
    const double startup_ms = elapsed_ms(startup, entry);

    std::array<std::size_t, kGroupCount> counts = {};
    for (const TestCase& test : registry.section("W1")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W1:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        ++counts[static_cast<std::size_t>(test.group)];
        out << "PASS " << label << "\n";
    }

    out << "W1:OK"
        << " bytes=" << counts[static_cast<std::size_t>(TestGroup::kBytes)]
        << " enc=" << counts[static_cast<std::size_t>(TestGroup::kEncoding)]
        << " hash=" << counts[static_cast<std::size_t>(TestGroup::kHash)]
        << " file=" << counts[static_cast<std::size_t>(TestGroup::kFile)]
        << " cli=" << counts[static_cast<std::size_t>(TestGroup::kCli)] << "\n";

    const double writer_ms = bench_writer_1m();
    const double gbk_ms = bench_gbk_1m();
    out << "W1:BENCH writer_1m=" << std::fixed << std::setprecision(3) << writer_ms
        << " gbk_1m=" << gbk_ms << " startup=" << startup_ms << "\n";

    for (const TestCase& test : registry.section("W2")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W2:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }

    out << "W2:BENCH parse_1m=" << g_w2_parse_1m_ms << "ms\n";
    out << "W2:OK segs=" << g_w2_stats.segments_parsed
        << " synth=" << g_w2_stats.synth_containers
        << " errors=" << g_w2_stats.errors_checked << "\n";

    for (const TestCase& test : registry.section("W3")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W3:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }

    out << "W3:OK roundtrip=" << g_w3_stats.roundtrips
        << " rebuild=" << g_w3_stats.rebuilds << "\n";

    for (const TestCase& test : registry.section("W4")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W4:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }

    out << "W4:OK parsed=" << g_w4_stats.programs_parsed
        << " errors=" << g_w4_stats.errors_checked
        << " info=" << g_w4_stats.cli_infos << "\n";

    for (const TestCase& test : registry.section("W5a")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W5a:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }

    g_w5a_parse_ms = bench_w5a_resource_500k();
    out << "W5a:OK parsed=" << g_w5a_stats.resources_parsed
        << " errors=" << g_w5a_stats.errors_checked
        << " cli=" << g_w5a_stats.cli_calls << "\n";
    out << "W5a:BENCH parse_500k=" << std::fixed << std::setprecision(3)
        << g_w5a_parse_ms << "ms\n";

    for (const TestCase& test : registry.section("W5b")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W5B:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W5B:OK windows=" << g_w5b_stats.windows
        << " controls=" << g_w5b_stats.controls
        << " menus=" << g_w5b_stats.menus
        << " aligned=" << g_w5b_stats.aligned
        << " samples=" << g_w5b_stats.samples
        << " errors=" << g_w5b_stats.errors_checked << "\n";
    out << "W5B:BENCH client_400=" << std::fixed << std::setprecision(3)
        << (g_w5b_client_seen ? g_w5b_client_ms : 0.0) << "ms\n";

    for (const TestCase& test : registry.section("W5c")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W5C:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W5C:OK objects=" << g_w5c_stats.objects
        << " bound=" << g_w5c_stats.bound
        << " events=" << g_w5c_stats.events
        << " missing=" << g_w5c_stats.missing
        << " samples=" << g_w5c_stats.samples
        << " negative=" << g_w5c_stats.negative_checked << "\n";
    out << "W5C:BENCH client_build=" << std::fixed << std::setprecision(3)
        << (g_w5c_client_seen ? g_w5c_client_build_ms : 0.0) << "ms\n";

    std::size_t w5e_cases = 0;
    for (const TestCase& test : registry.section("W5e")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W5E:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        ++w5e_cases;
        out << "PASS " << label << "\n";
    }
    out << "W5E:OK winprop_cases=" << w5e_cases << "\n";

    std::size_t w5f_cases = 0;
    for (const TestCase& test : registry.section("W5f")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W5F:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        ++w5f_cases;
        out << "PASS " << label << "\n";
    }
    out << "W5F:OK winprop_client_cases=" << w5f_cases << "\n";

    for (const TestCase& test : registry.section("W9")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W9:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }

    const bool use_probes = g_w9_stats.probe_files != 0;
    const std::size_t w9_methods =
        use_probes ? g_w9_stats.probe_methods : g_w9_stats.bench_methods;
    const std::size_t w9_nodes =
        use_probes ? g_w9_stats.probe_r6_nodes : g_w9_stats.bench_r6_nodes;
    const std::size_t w9_arena_nodes =
        use_probes ? g_w9_stats.probe_nodes : g_w9_stats.bench_nodes;
    const std::size_t w9_refs =
        use_probes ? g_w9_stats.probe_refs : g_w9_stats.bench_refs;
    const std::size_t w9_unknown =
        use_probes ? g_w9_stats.probe_unknown : g_w9_stats.bench_unknown;
    const std::size_t w9_entries =
        use_probes ? g_w9_stats.probe_entries : g_w9_stats.bench_entries;
    const std::size_t w9_consumed =
        use_probes ? g_w9_stats.probe_consumed : g_w9_stats.bench_consumed;
    out << "W9:OK methods=" << w9_methods << " nodes=" << w9_nodes
        << " refs=" << w9_refs << " unknown=" << w9_unknown << " reg="
        << w9_consumed << "/" << w9_entries
        << " arena_nodes=" << w9_arena_nodes
        << " probes=" << g_w9_stats.probe_files << "/14"
        << " invalid=" << g_w9_stats.invalid_checked
        << " recovery_diags=" << g_w9_stats.recovery_diagnostics << "\n";
    out << "W9:BENCH parse_3_86m=" << std::fixed << std::setprecision(3)
        << g_w9_stats.bench_ms << "ms input="
        << (static_cast<double>(g_w9_stats.bench_bytes) / (1024.0 * 1024.0))
        << "MB arena="
        << (static_cast<double>(g_w9_stats.bench_arena) / (1024.0 * 1024.0))
        << "MB\n";

    for (const TestCase& test : registry.section("W12")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W12:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }

    {
        const bool use_probes = g_w12_stats.probe_files != 0;
        const std::size_t w12_methods =
            use_probes ? g_w12_stats.probe_methods
                       : g_w12_stats.synthetic_methods;
        const std::size_t w12_identical =
            use_probes ? g_w12_stats.probe_identical
                       : g_w12_stats.synthetic_identical;
        out << "W12:OK methods=" << w12_methods
            << " identical=" << w12_identical
            << " mutated=" << g_w12_stats.mutated
            << " rejected=" << g_w12_stats.rejected
            << " probes=" << g_w12_stats.probe_files << "/14\n";
        out << "W12:BENCH parse+emit_3_86m=" << std::fixed
            << std::setprecision(3) << g_w12_stats.probe_ms << "ms input="
            << (static_cast<double>(g_w12_stats.probe_bytes) /
                (1024.0 * 1024.0))
            << "MB\n";
    }

    for (const TestCase& test : registry.section("W27C1")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W27C1:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W27C1:OK methods=" << g_w27c1_stats.methods
        << " identical=" << g_w27c1_stats.identical
        << " normalized=" << g_w27c1_stats.normalized
        << " diff=" << g_w27c1_stats.diff << "\n";

    for (const TestCase& test : registry.section("W27C1B")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W27C1B:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W27C1B:OK index_read=" << g_w27c1b_stats.index_read
        << " index_write=" << g_w27c1b_stats.index_write
        << " nested=" << g_w27c1b_stats.index_nested
        << " identical=" << g_w27c1b_stats.identical
        << " e2t=" << g_w27c1b_stats.e2t
        << " sha=" << g_w27c1b_stats.sha << "\n";

    for (const TestCase& test : registry.section("W27C2")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W27C2:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    const auto w27c2_result = [](bool seen, bool ok) {
        if (!seen) return std::string("skip");
        return ok ? std::string("identical") : std::string("diff");
    };
    out << "W27C2:OK"
        << " console=" << w27c2_result(g_w27c2_stats.console_seen,
                                       g_w27c2_stats.console_ok)
        << " test1=" << w27c2_result(g_w27c2_stats.test1_seen,
                                     g_w27c2_stats.test1_ok)
        << " test5=" << w27c2_result(g_w27c2_stats.test5_seen,
                                     g_w27c2_stats.test5_ok)
        << " synth=" << (g_w27c2_stats.synth_ok ? "identical" : "fail")
        << "\n";
    if (g_w27c2_stats.bench_seen) {
        out << "W27C2:BENCH write_3_86m=" << std::fixed
            << std::setprecision(3) << g_w27c2_stats.bench_ms << "ms bytes="
            << g_w27c2_stats.bench_bytes << "\n";
    }

    for (const TestCase& test : registry.section("W27D1")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W27D1:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    const auto w27d1_result = [](bool seen, bool ok) {
        if (!seen) return std::string("skip");
        return ok ? std::string("identical") : std::string("diff");
    };
    out << "W27D1:OK"
        << " console=" << w27d1_result(g_w27d1_stats.console_seen,
                                       g_w27d1_stats.console_ok)
        << " test1=" << w27d1_result(g_w27d1_stats.test1_seen,
                                     g_w27d1_stats.test1_ok)
        << " test5=" << w27d1_result(g_w27d1_stats.test5_seen,
                                     g_w27d1_stats.test5_ok)
        << " synth=" << (g_w27d1_stats.synth_ok ? "identical" : "fail")
        << "\n";
    if (g_w27d1_stats.minimal_seen) {
        out << "W27D1:MINIMAL "
            << (g_w27d1_stats.minimal_ok ? "identical" : "diff") << "\n";
    }
    if (g_w27d1_stats.bench_seen) {
        out << "W27D1:BENCH console=" << std::fixed << std::setprecision(3)
            << g_w27d1_stats.console_ms << "ms test1="
            << g_w27d1_stats.test1_ms << "ms build_3_86m="
            << g_w27d1_stats.bench_build_ms << "ms bytes="
            << g_w27d1_stats.bench_bytes << "\n";
    }

    for (const TestCase& test : registry.section("W27D2")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W27D2:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W27D2:OK probes=" << g_w27d2_stats.probes
        << " identical=" << g_w27d2_stats.identical
        << " ecl=" << g_w27d2_stats.ecl
        << " etags=" << g_w27d2_stats.etags << "\n";
    if (g_w27d2_stats.bench_ok) {
        out << "W27D2:BENCH probes10=" << std::fixed << std::setprecision(3)
            << g_w27d2_stats.bench_total_ms << "ms single_max="
            << g_w27d2_stats.bench_single_ms << "ms\n";
    }

    for (const TestCase& test : registry.section("W15")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W15:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W15:BYTES a actual=" << g_w15_stats.a_actual
        << " expected=" << g_w15_stats.a_expected << " match=yes\n";
    out << "W15:BYTES b actual=" << g_w15_stats.b_actual
        << " expected=" << g_w15_stats.b_expected << " match=yes\n";
    out << "W15:BYTES c actual=" << g_w15_stats.c_actual
        << " expected=" << g_w15_stats.c_expected << " match=yes\n";
    out << "W15:OK insns=" << g_w15_stats.instructions
        << " link=" << g_w15_stats.links << "\n";

    for (const TestCase& test : registry.section("W16")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W16:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W16:OK ecode=" << g_w16_stats.ecode_bytes
        << " run=" << g_w16_stats.empty_run
        << " ecl="
        << (!g_w16_stats.ecl_seen
                ? "skip"
                : (g_w16_stats.ecl_identical ? "identical" : "diff"))
        << " console=" << g_w16_stats.console_run
        << " reject=" << (g_w16_stats.reject_ok ? "yes" : "no")
        << " links=" << g_w16_stats.links << "\n";

    for (const TestCase& test : registry.section("W17")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W17:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W17:OK expr=" << g_w17_stats.expr_cases
        << " locals=" << g_w17_stats.local_cases
        << " globals=" << g_w17_stats.global_cases << "\n";
    out << "W17:VALUES arithmetic=" << g_w17_stats.arithmetic_result
        << " locals=" << g_w17_stats.locals_result
        << " double=" << std::fixed << std::setprecision(1)
        << g_w17_stats.double_result
        << " global=" << g_w17_stats.global_result << "\n";
    out << "W17:BENCH gen=" << std::fixed << std::setprecision(4)
        << g_w17_stats.bench_ms << "ms/method methods="
        << g_w17_stats.methods << "\n";

    for (const TestCase& test : registry.section("W18")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W18:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W18:OK calls=" << g_w18_stats.calls
        << " stdout=console:" << g_w18_stats.console_stdout
        << ",text:" << g_w18_stats.text_stdout
        << ",arith:" << g_w18_stats.arith_stdout
        << " links=" << g_w18_stats.links << " texts=" << g_w18_stats.texts
        << "\n";
    out << "W18:BENCH max_total=" << std::fixed << std::setprecision(3)
        << g_w18_stats.max_total_ms << "ms exes=" << g_w18_stats.outputs
        << "\n";

    for (const TestCase& test : registry.section("W19")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W19:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W19:OK ctrl=" << w18_escape(g_w19_stats.ctrl_a) << ","
        << w18_escape(g_w19_stats.ctrl_b)
        << " loops=" << w18_escape(g_w19_stats.judge_loops)
        << " judge=default+nested"
        << " outputs=" << g_w19_stats.outputs << "\n";
    out << "W19:BENCH gen=" << std::fixed << std::setprecision(4)
        << g_w19_stats.gen_ms << "ms/method methods="
        << g_w19_stats.gen_methods << "\n";

    for (const TestCase& test : registry.section("W20A")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W20A:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W20A:OK arrays=" << g_w20a_stats.arrays
        << " counts=" << g_w20a_stats.counts
        << " outputs=" << g_w20a_stats.outputs
        << " stdout=" << w18_escape(g_w20a_stats.arrtext_a) << ","
        << w18_escape(g_w20a_stats.arrtext_b) << ","
        << w18_escape(g_w20a_stats.synth) << "\n";
    out << "W20A:BENCH gen=" << std::fixed << std::setprecision(4)
        << g_w20a_stats.gen_ms << "ms/method methods="
        << g_w20a_stats.gen_methods << "\n";

    for (const TestCase& test : registry.section("W20B1")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W20B1:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W20B1:OK redef=" << w18_escape(g_w20b1_stats.redef)
        << " append=" << w18_escape(g_w20b1_stats.copy)
        << " clear=" << w18_escape(g_w20b1_stats.clear)
        << " heap=alloc" << g_w20b1_stats.heap_allocs << "/free"
        << g_w20b1_stats.heap_frees << " outputs="
        << g_w20b1_stats.outputs << "\n";
    out << "W20B1:BENCH gen=" << std::fixed << std::setprecision(4)
        << g_w20b1_stats.gen_ms << "ms/method methods="
        << g_w20b1_stats.gen_methods << "\n";

    for (const TestCase& test : registry.section("W20C1")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W20C1:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W20C1:OK layouts=" << g_w20c1_stats.layouts
        << " members=" << g_w20c1_stats.members
        << " copies=" << g_w20c1_stats.copies
        << " outputs=" << g_w20c1_stats.outputs << "\n";
    out << "W20C1:BENCH gen=" << std::fixed << std::setprecision(4)
        << g_w20c1_stats.gen_ms << "ms/method methods="
        << g_w20c1_stats.gen_methods << "\n";

    for (const TestCase& test : registry.section("W20D")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W20D:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W20D:OK methods=" << g_w20d_stats.methods
        << " calls=" << g_w20d_stats.calls
        << " recurse=" << g_w20d_stats.recursive
        << " outputs=" << g_w20d_stats.outputs
        << " stdout=" << w18_escape(g_w20d_stats.add) << ","
        << w18_escape(g_w20d_stats.factorial) << ","
        << w18_escape(g_w20d_stats.chain) << "\n";
    out << "W20D:BENCH gen=" << std::fixed << std::setprecision(4)
        << g_w20d_stats.gen_ms << "ms/method methods="
        << g_w20d_stats.gen_methods << "\n";

    for (const TestCase& test : registry.section("W20C2A")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W20C2A:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W20C2A:OK classes=" << g_w20c2a_stats.classes
        << " methods=" << g_w20c2a_stats.methods
        << " ctor=" << g_w20c2a_stats.ctors
        << " dtor=" << g_w20c2a_stats.dtors
        << " outputs=" << g_w20c2a_stats.outputs << "\n";

    for (const TestCase& test : registry.section("W20C2B")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W20C2B:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W20C2B:OK override="
        << w18_escape(g_w20c2b_stats.override_out)
        << " virtual=" << w18_escape(g_w20c2b_stats.virtual_out)
        << " ctor_dtor=" << w18_escape(g_w20c2b_stats.ctor_dtor_out)
        << " outputs=" << g_w20c2b_stats.outputs << "\n";

    for (const TestCase& test : registry.section("W20C3A")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W20C3A:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W20C3A:OK statics=" << g_w20c3a_stats.statics
        << " refs=" << g_w20c3a_stats.refs
        << " outputs=" << g_w20c3a_stats.outputs
        << " stdout=" << w18_escape(g_w20c3a_stats.static_out) << ","
        << w18_escape(g_w20c3a_stats.swap_out) << ","
        << w18_escape(g_w20c3a_stats.more_out) << "\n";
    out << "W20C3A:BENCH gen=" << std::fixed << std::setprecision(4)
        << g_w20c3a_stats.gen_ms << "ms/method methods="
        << g_w20c3a_stats.gen_methods << "\n";

    for (const TestCase& test : registry.section("W20C3B")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W20C3B:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W20C3B:OK array_params=" << g_w20c3b_stats.array_params
        << " mutate=" << g_w20c3b_stats.mutate
        << " globals=" << g_w20c3b_stats.globals
        << " outputs=" << g_w20c3b_stats.outputs
        << " stdout=" << w18_escape(g_w20c3b_stats.sum_out) << ","
        << w18_escape(g_w20c3b_stats.mutate_out) << ","
        << w18_escape(g_w20c3b_stats.global_out) << "\n";
    out << "W20C3B:BENCH gen=" << std::fixed << std::setprecision(4)
        << g_w20c3b_stats.gen_ms << "ms/method methods="
        << g_w20c3b_stats.gen_methods << "\n";

    for (const TestCase& test : registry.section("W20C4")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W20C4:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W20C4:OK bytes=" << g_w20c4_stats.bytes
        << " len=" << g_w20c4_stats.len
        << " text=" << g_w20c4_stats.text
        << " outputs=" << g_w20c4_stats.outputs
        << " copy=" << w18_escape(g_w20c4_stats.copy_out) << "\n";
    out << "W20C4:BENCH gen=" << std::fixed << std::setprecision(4)
        << g_w20c4_stats.gen_ms << "ms/method methods="
        << g_w20c4_stats.gen_methods << "\n";

    for (const TestCase& test : registry.section("C10B1")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "C10B1:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "C10B1:OK cases=" << registry.section("C10B1").size() << "\n";

    // B100 R3 Q4：选择/多项选择 静态推断（10085/10084/10044 + 常量折叠）。
    for (const TestCase& test : registry.section("B100Q4")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "B100Q4:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "B100Q4:OK cases=" << registry.section("B100Q4").size() << "\n";

    // B101：字面量数组 `＝/≠` 运行期按长度+逐元素数值比较（编译期折叠）。
    for (const TestCase& test : registry.section("B101")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "B101:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "B101:OK cases=" << registry.section("B101").size() << "\n";

    // B102：`ecxx new` 脚手架（文本工程、无 AST/无编译）。
    for (const TestCase& test : registry.section("B102")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "B102:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "B102:OK cases=" << registry.section("B102").size() << "\n";

    // C22-3：成员数组剩余子集（协变/ Owned 临时值 / 组件插入删除）。
    for (const TestCase& test : registry.section("R22")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "R22:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "R22:OK cases=" << registry.section("R22").size() << "\n";

    // C24-3：Owned 结构临时值作数组单元素赋值（所有权转移）。
    for (const TestCase& test : registry.section("R24")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "R24:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "R24:OK cases=" << registry.section("R24").size() << "\n";

    // C25-1：静态局部发布期裁剪（调试实参/死分支/临时子程序）。
    for (const TestCase& test : registry.section("R25")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "R25:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "R25:OK cases=" << registry.section("R25").size() << "\n";

    // C90-1a：语句型内部 8B（full-only：链接/运行 console e2e）。
    for (const TestCase& test : registry.section("C90")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "C90:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "C90:OK cases=" << registry.section("C90").size() << "\n";

    for (const TestCase& test : registry.section("RB")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "RB:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "RB:OK cases=" << registry.section("RB").size() << "\n";

    for (const TestCase& test : registry.section("T9")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "T9:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "T9:OK cases=" << registry.section("T9").size() << "\n";

    for (const TestCase& test : registry.section("W16a")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W16A:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }

    if (!g_w16a_diff_report.empty()) out << g_w16a_diff_report << "\n";
    out << "W16A:OK coff=" << g_w16a_stats.coff_checks
        << " templates=" << g_w16a_stats.template_checks
        << " link=" << g_w16a_stats.link_exit
        << " run=" << g_w16a_stats.run_exit << "\n";

    for (const TestCase& test : registry.section("W16b")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W16B:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W16B:OK cases=" << registry.section("W16b").size() << "\n";

    for (const TestCase& test : registry.section("C26")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "C26:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }

    for (const TestCase& test : registry.section("C28")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "C28:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }

    for (const TestCase& test : registry.section("C30")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "C30:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }

    for (const TestCase& test : registry.section("C31")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "C31:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }

    for (const TestCase& test : registry.section("C25")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "C25:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }

    for (const TestCase& test : registry.section("W6A")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W6A:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W6A:OK modules=" << g_w6a_stats.modules
        << " symbols=" << g_w6a_stats.symbols
        << " groups=" << g_w6a_stats.groups
        << " events=" << g_w6a_stats.events
        << " module_symbols=" << g_w6a_stats.module_symbols
        << " parse=" << std::fixed << std::setprecision(3)
        << g_w6a_stats.parse_ms << "ms\n";

    for (const TestCase& test : registry.section("W6B")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W6B:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W6B:OK modules=" << g_w6b_stats.modules
        << " methods=" << g_w6b_stats.methods
        << " tagmap=" << g_w6b_stats.tagmap
        << " outputs=" << g_w6b_stats.outputs << "\n";
    out << "W6B:BENCH compile=" << std::fixed << std::setprecision(3)
        << g_w6b_stats.compile_ms << "ms\n";

    std::size_t w39_passed = 0;
    for (const TestCase& test : registry.section("W39")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W39:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
        ++w39_passed;
    }
    out << "W39:OK module_const_cases=" << w39_passed << "\n";

    std::size_t w50_passed = 0;
    for (const TestCase& test : registry.section("W50")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W50:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
        ++w50_passed;
    }
    out << "W50:OK private_class_cases=" << w50_passed << "\n";

    {
        std::size_t w58_passed = 0;
        for (const TestCase& test : registry.section("W58")) {
            if (!selftest_runs(test)) continue;
            Status status = test.function();
            std::string label(group_name(test.group));
            label += '.';
            label += test.name;
            if (!status.ok()) {
                out << "FAIL " << label << ": " << status.to_string()
                    << "\n";
                out << "W58:FAIL " << label << ": " << status.to_string()
                    << "\n";
                return 1;
            }
            out << "PASS " << label << "\n";
            ++w58_passed;
        }
        out << "W58:OK epk_dispatch_cases=" << w58_passed << "\n";
    }

    {
        std::size_t w59_passed = 0;
        for (const TestCase& test : registry.section("W59")) {
            if (!selftest_runs(test)) continue;
            Status status = test.function();
            std::string label(group_name(test.group));
            label += '.';
            label += test.name;
            if (!status.ok()) {
                out << "FAIL " << label << ": " << status.to_string()
                    << "\n";
                out << "W59:FAIL " << label << ": " << status.to_string()
                    << "\n";
                return 1;
            }
            out << "PASS " << label << "\n";
            ++w59_passed;
        }
        out << "W59:OK epk_safety_cases=" << w59_passed << "\n";
    }

    for (const TestCase& test : registry.section("W13")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W13:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W13:OK files=" << g_w13_stats.files
        << " bytes=" << g_w13_stats.bytes << " json=" << g_w13_stats.json
        << " render=" << g_w13_stats.render << "\n";
    out << "W26A:OK windows=" << g_w26a_stats.windows
        << " forms=" << g_w26a_stats.forms << " diff=0\n";

    for (const TestCase& test : registry.section("W13B")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W13B:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    if (!g_w13b_stats.diff_report.empty()) {
        out << g_w13b_stats.diff_report;
    }
    if (g_w13b_stats.roundtrip_skipped) {
        out << "W13B:SKIP emit.roundtrip (etecmd not found; "
               "set ETECMD to enable)\n";
    }
    out << "W13B:OK projects=" << g_w13b_stats.projects
        << " methods=" << g_w13b_stats.methods
        << " vars=" << g_w13b_stats.vars
        << " unresolved=" << g_w13b_stats.unresolved << "\n";
    out << "W13B:BENCH minimal=" << std::fixed << std::setprecision(3)
        << g_w13b_stats.minimal_ms << "ms probes10="
        << g_w13b_stats.probes_ms << "ms roundtrip_files="
        << g_w13b_stats.roundtrip_files << " diffs="
        << g_w13b_stats.roundtrip_diffs << "\n";

    // B16-1：`ecxx ec` 模块工程 → .ec 易模块容器。
    for (const TestCase& test : registry.section("B16")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "B16:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    if (g_b16_ec_stats.ecl_skipped != 0) {
        out << "B16:SKIP ecl_consumer (ECL 环境不可用/启动超时 -17; "
               "见报告)\n";
    }
    out << "B16:OK ec=" << g_b16_ec_stats.generated
        << " golden=" << g_b16_ec_stats.golden
        << " ecl=" << g_b16_ec_stats.ecl_ok
        << " skipped=" << g_b16_ec_stats.ecl_skipped
        << " selfread=" << g_b16_ec_stats.selfread << "\n";
    out << "B16:BENCH e_path=" << std::fixed << std::setprecision(3)
        << (g_b16_ec_stats.e_path_seen ? g_b16_ec_stats.e_path_ms : 0.0)
        << "ms\n";

    // 调试模式：`ec --debug-build` / `epk --debug-build`。
    for (const TestCase& test : registry.section("DEBUG")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "DEBUG:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "DEBUG:OK cases=" << registry.section("DEBUG").size() << "\n";

    for (const TestCase& test : registry.section("W26B1")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W26B1:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W26B1:OK windows=" << g_w26b1_stats.windows
        << " controls=" << g_w26b1_stats.controls
        << " menus=" << g_w26b1_stats.menus
        << " roundtrip=" << g_w26b1_stats.roundtrip
        << " files=" << g_w26b1_stats.files << "\n";
    out << "W26B1:BENCH client_forms=" << std::fixed << std::setprecision(3)
        << (g_w26b1_stats.client_seen ? g_w26b1_stats.client_ms : 0.0)
        << "ms\n";

    for (const TestCase& test : registry.section("W26B2")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W26B2:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W26B2:OK t2e=" << g_w26b2_stats.t2e
        << " ecl=" << g_w26b2_stats.ecl
        << " children=" << g_w26b2_stats.children
        << " sha=" << g_w26b2_stats.sha_matches << "/"
        << g_w26b2_stats.sha_total << "\n";
    out << "W26B2:BENCH test1_t2e=" << std::fixed << std::setprecision(3)
        << (g_w26b2_stats.test1_seen ? g_w26b2_stats.test1_ms : 0.0)
        << "ms\n";

    for (const TestCase& test : registry.section("W10B")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W10B:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W10B:OK bound=" << g_w10b_stats.bound
        << " notfound=" << g_w10b_stats.notfound
        << " ambiguous=" << g_w10b_stats.ambiguous
        << " tags=" << g_w10b_stats.tags << "\n";
    out << "W10B:BENCH probes11=" << std::fixed << std::setprecision(3)
        << g_w10b_stats.probes_ms << "ms bind=" << g_w10b_stats.bind_ms
        << "ms projects=" << g_w10b_stats.projects
        << " e_samples=" << g_w10b_stats.e_samples
        << " tag_errors=" << g_w10b_stats.tag_errors << "\n";

    for (const TestCase& test : registry.section("W10D")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W10D:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W10D:OK valid=" << g_w10d_stats.valid
        << " too_few=" << g_w10d_stats.too_few
        << " too_many=" << g_w10d_stats.too_many
        << " ref_required=" << g_w10d_stats.ref_required
        << " array_required=" << g_w10d_stats.array_required << "\n";

    for (const TestCase& test : registry.section("W7A1")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W7A1:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    const std::string spec_summary =
        g_w7a1_stats.spec_present
            ? std::to_string(g_w7a1_stats.spec_commands) + "/" +
                  std::to_string(g_w7a1_stats.spec_types) + "/" +
                  std::to_string(g_w7a1_stats.spec_constants)
            : std::string("skip");
    out << "W7A1:OK krnln=" << g_w7a1_stats.krnln_commands << "/"
        << g_w7a1_stats.krnln_types << "/" << g_w7a1_stats.krnln_constants
        << " spec=" << spec_summary
        << " varargs=" << g_w7a1_stats.krnln_varargs
        << " cache=hits=" << g_w7a1_stats.cache_hits
        << "/loads=" << g_w7a1_stats.cache_loads
        << " cli=" << g_w7a1_stats.cli_checks
        << " first=" << std::fixed << std::setprecision(3)
        << g_w7a1_stats.first_ms << "ms second=" << g_w7a1_stats.second_ms
        << "ms\n";

    for (const TestCase& test : registry.section("W7A2")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W7A2:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W7A2:OK libs=" << g_w7a2_stats.libs
        << " cmds=" << g_w7a2_stats.commands
        << " fallback=" << g_w7a2_stats.fallback << "\n";

    std::size_t w36_checks = 0;
    for (const TestCase& test : registry.section("W36")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W36:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        ++w36_checks;
        out << "PASS " << label << "\n";
    }
    out << "W36:OK search=project|e_home|env|registry|exe checks="
        << w36_checks << "\n";

    std::size_t w22a1_checks = 0;
    for (const TestCase& test : registry.section("W22A1")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W22A1:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        ++w22a1_checks;
        out << "PASS " << label << "\n";
    }
    out << "W22A1:OK checks=" << w22a1_checks
        << " lib=fne-only mode=external|independent sha=sha256"
        << " console=unchanged\n";

    std::size_t w22a2_checks = 0;
    for (const TestCase& test : registry.section("W22A2")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W22A2:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        ++w22a2_checks;
        out << "PASS " << label << "\n";
    }
    out << "W22A2:OK dyn_calls=" << g_w22a2_stats.dynamic_calls
        << " text=" << g_w22a2_stats.text_calls
        << " notify=" << g_w22a2_stats.notify_alloc << "/"
        << g_w22a2_stats.notify_free
        << " cases=" << g_w22a2_stats.cases
        << " ecl=" << g_w22a2_stats.ecl_compared
        << " first_call_us=" << g_w22a2_stats.max_first_call_us
        << " startup_max=" << std::fixed << std::setprecision(3)
        << g_w22a2_stats.max_startup_ms << "ms\n";

    for (const TestCase& test : registry.section("W34")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "W34:FAIL " << label << ": " << status.to_string() << "\n";
            return 1;
        }
        out << "PASS " << label << "\n";
    }
    out << "W34:OK methods=" << g_w34_stats.methods_kept << "/"
        << g_w34_stats.methods << " globals=" << g_w34_stats.globals_kept
        << "/" << g_w34_stats.globals << " consts="
        << g_w34_stats.consts_kept << "/" << g_w34_stats.consts
        << " types=" << g_w34_stats.types_kept << "/" << g_w34_stats.types
        << " bytes=" << g_w34_stats.bytes_kept << "/"
        << g_w34_stats.bytes_total;
    if (g_w34_stats.compile_seen) {
        out << " default_methods=" << g_w34_stats.default_methods
            << " noprune_methods=" << g_w34_stats.noprune_methods
            << " ecode=" << g_w34_stats.default_ecode << "/"
            << g_w34_stats.noprune_ecode << " exe_bytes="
            << g_w34_stats.default_exe_bytes << "/"
            << g_w34_stats.noprune_exe_bytes;
    }
    if (g_w34_stats.h1_seen) {
        out << " h1_ecl=" << g_w34_stats.h1_ok << "/"
            << g_w34_stats.h1_total;
    }
    if (g_w34_stats.perf_seen) {
        out << " plan_3_86m=" << std::fixed << std::setprecision(3)
            << g_w34_stats.plan_ms << "ms";
    }
    out << "\n";

    std::size_t c38_checks = 0;
    for (const TestCase& test : registry.section("C38")) {
        if (!selftest_runs(test)) continue;
        Status status = test.function();
        std::string label(group_name(test.group));
        label += '.';
        label += test.name;
        if (!status.ok()) {
            out << "FAIL " << label << ": " << status.to_string() << "\n";
            out << "C38:FAIL " << label << ": " << status.to_string()
                << "\n";
            return 1;
        }
        ++c38_checks;
        out << "PASS " << label << "\n";
    }
    out << "C38:OK ec_info=" << c38_checks << "\n";
    return 0;
}

// 默认快速功能集；完整入口由 cli.cpp 的 --full 使用。

int run_self_test(std::ostream& out, BenchClock::time_point startup) {
    return run_self_test_mode(out, startup, false);
}

int run_self_test_full(std::ostream& out, BenchClock::time_point startup) {
    return run_self_test_mode(out, startup, true);
}

}  // namespace ecxx::cli

#endif  // ECXX_NO_SELF_TEST
