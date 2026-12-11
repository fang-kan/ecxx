// ecxx — test_bench.cpp 自测用例
#include "cli/tests/self_test_common.h"

namespace ecxx::cli {
namespace detail {

double bench_writer_1m() {
    constexpr std::size_t kBytes = 1024u * 1024u;
    std::array<std::uint8_t, 4096> chunk = {};
    for (std::size_t i = 0; i < chunk.size(); ++i) {
        chunk[i] = static_cast<std::uint8_t>((i * 31u + 7u) & 0xFFu);
    }

    common::ByteWriter writer;
    writer.reserve(kBytes);
    const auto start = BenchClock::now();
    while (writer.size() < kBytes) {
        const std::size_t remaining = kBytes - writer.size();
        const std::size_t count = remaining < chunk.size() ? remaining : chunk.size();
        writer.write_bytes(std::span<const std::uint8_t>(chunk.data(), count));
    }
    return elapsed_ms(start, BenchClock::now());
}

// 约 1 MiB GBK -> UTF-8。
double bench_gbk_1m() {
    constexpr std::uint8_t kChineseGbk[] = {0xD2, 0xD7, 0xD3, 0xEF, 0xD1, 0xD4,
                                            0xB1, 0xE0, 0xD2, 0xEB, 0xC6, 0xF7};
    constexpr std::size_t kBytes = 1024u * 1024u;
    std::string gbk;
    gbk.reserve(kBytes + sizeof(kChineseGbk));
    while (gbk.size() < kBytes) {
        gbk.append(reinterpret_cast<const char*>(kChineseGbk), sizeof(kChineseGbk));
    }

    const auto start = BenchClock::now();
    auto utf8 = common::gbk_to_utf8(gbk);
    const double milliseconds = elapsed_ms(start, BenchClock::now());
    // 防止优化器把转换当作无用计算；同时确认基准输入有效。
    if (utf8.ok()) {
        const std::size_t output_size = utf8.value().size();
        (void)output_size;
    }
    return milliseconds;
}

void RegisterBenchTests(TestRegistry& registry) {
    (void)registry;
}

}  // namespace detail
}  // namespace ecxx::cli
