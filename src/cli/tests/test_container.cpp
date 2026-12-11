// ecxx — test_container.cpp 自测用例
#include "cli/tests/self_test_common.h"

namespace ecxx::cli {
namespace detail {

W2Stats g_w2_stats;
double g_w2_parse_1m_ms = 0.0;

void put_u32(std::vector<std::uint8_t>& bytes, std::size_t offset,
             std::uint32_t value) {
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

// 测试用最小容器构造器：文件头 + 每段 100B 头（含名称 XOR/两项校验）+ 数据。
Status build_synthetic_container(std::span<const SynthSegment> segments,
                                 std::vector<std::uint8_t>& out) {
    out.clear();
    out.insert(out.end(), container::kFileSignature,
               container::kFileSignature + container::kFileSignatureSize);
    for (const SynthSegment& segment : segments) {
        const std::size_t header_offset = out.size();
        out.resize(header_offset + container::kSegmentHeaderSize, 0);
        put_u32(out, header_offset, container::kSegmentMagic);
        put_u32(out, header_offset + 8, segment.type_tag);

        auto gbk = common::utf8_to_gbk(segment.name);
        if (!gbk.ok()) return gbk.status();
        const std::string& name = gbk.value();
        for (std::size_t i = 0; i < 32; ++i) {
            const std::uint8_t raw =
                i < name.size() ? static_cast<std::uint8_t>(name[i]) : 0;
            const std::uint8_t key = static_cast<std::uint8_t>(
                segment.type_tag >> (8 * ((i + 1) & 3)));
            out[header_offset + 12 + i] = static_cast<std::uint8_t>(raw ^ key);
        }

        put_u32(out, header_offset + 44, segment.ordinal);
        put_u32(out, header_offset + 48, segment.flags);
        put_u32(out, header_offset + 52,
                container::segment_checksum(segment.data));
        put_u32(out, header_offset + 56,
                static_cast<std::uint32_t>(segment.data.size()));
        out.insert(out.end(), segment.data.begin(), segment.data.end());

        const std::uint32_t header_check = container::segment_checksum(
            std::span<const std::uint8_t>(out.data() + header_offset + 8, 92));
        put_u32(out, header_offset + 4, header_check);
    }
    return {};
}

Status test_container_synthetic() {
    std::vector<SynthSegment> segments = {
        {0x03007319u, "程序", 1, 0, {1, 2, 3, 4, 5}},
        {0x07007319u, "空段", 2, 1, {}},
    };
    std::vector<std::uint8_t> bytes;
    if (auto status = build_synthetic_container(segments, bytes); !status.ok()) {
        return status;
    }

    container::Container parsed;
    if (auto status = parsed.parse_buffer(std::move(bytes)); !status.ok()) {
        return status;
    }
    ++g_w2_stats.synth_containers;
    g_w2_stats.segments_parsed += 2;

    if (auto status = expect_u64(parsed.segment_count(), 2, "segment count");
        !status.ok()) {
        return status;
    }
    const auto& headers = parsed.segments();

    if (auto status = expect_u64(headers[0].header_offset, 8, "seg0 header_offset");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(headers[0].data_offset, 108, "seg0 data_offset");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(headers[1].header_offset, 113, "seg1 header_offset");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(headers[1].data_offset, 213, "seg1 data_offset");
        !status.ok()) {
        return status;
    }

    if (auto status = expect_str(headers[0].name, "程序", "seg0 name"); !status.ok()) {
        return status;
    }
    if (auto status = expect_str(headers[1].name, "空段", "seg1 name"); !status.ok()) {
        return status;
    }
    if (auto status = expect_str(
            container::segment_type_name(headers[0].type_tag), "程序", "seg0 type name");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(headers[0].ordinal, 1, "seg0 ordinal"); !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(headers[0].flags, 0, "seg0 flags"); !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(headers[1].flags, 1, "seg1 flags"); !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(headers[0].data_length, 5, "seg0 data_length");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(headers[1].data_length, 0, "seg1 data_length");
        !status.ok()) {
        return status;
    }
    if (!headers[0].header_check_ok || !headers[0].data_check_ok) {
        return fail("seg0 checksum was not marked ok");
    }
    if (!headers[1].header_check_ok || !headers[1].data_check_ok) {
        return fail("empty seg1 checksum was not marked ok");
    }

    const auto view = parsed.data(0);
    if (view.size() != 5 || view[0] != 1 || view[4] != 5) {
        return fail("seg0 data view content mismatch");
    }
    if (view.data() != parsed.file_data().data() + headers[0].data_offset) {
        return fail("seg0 data view does not alias the file buffer");
    }
    if (!parsed.data(1).empty()) return fail("seg1 data view should be empty");
    return {};
}

Status test_container_data_check_bad() {
    std::vector<SynthSegment> segments = {
        {0x03007319u, "坏校验", 1, 0, {9, 8, 7}},
    };
    std::vector<std::uint8_t> bytes;
    if (auto status = build_synthetic_container(segments, bytes); !status.ok()) {
        return status;
    }
    bytes[108] ^= 0xFF;  // 数据首字节；头校验不覆盖数据，仍应可解析

    container::Container parsed;
    if (auto status = parsed.parse_buffer(std::move(bytes)); !status.ok()) {
        return status;
    }
    ++g_w2_stats.synth_containers;
    ++g_w2_stats.segments_parsed;

    const auto& header = parsed.segments()[0];
    if (!header.header_check_ok) return fail("header check should still be ok");
    if (header.data_check_ok) return fail("data check should be marked bad");
    return {};
}

Status test_container_unknown_type() {
    std::vector<SynthSegment> segments = {
        {0x7B007319u, "未知", 7, 0, {}},
    };
    std::vector<std::uint8_t> bytes;
    if (auto status = build_synthetic_container(segments, bytes); !status.ok()) {
        return status;
    }

    container::Container parsed;
    if (auto status = parsed.parse_buffer(std::move(bytes)); !status.ok()) {
        return status;
    }
    ++g_w2_stats.synth_containers;
    ++g_w2_stats.segments_parsed;

    if (parsed.segment_count() != 1) return fail("unknown-type segment not parsed");
    if (!container::segment_type_name(parsed.segments()[0].type_tag).empty()) {
        return fail("unknown type should not have a known name");
    }
    return expect_u64(parsed.segments()[0].type_tag, 0x7B007319u,
                      "unknown type tag");
}

Status expect_parse_error(std::vector<std::uint8_t> bytes,
                          std::uint64_t expected_offset, std::string_view what) {
    container::Container parsed;
    auto status = parsed.parse_buffer(std::move(bytes));
    if (status.ok()) {
        return fail(std::string(what) + ": parse unexpectedly succeeded");
    }
    ++g_w2_stats.errors_checked;
    return expect_offset(status, expected_offset, what);
}

Status test_container_errors() {
    std::vector<SynthSegment> segments = {
        {0x03007319u, "程序", 1, 0, {1, 2, 3, 4, 5}},
    };
    std::vector<std::uint8_t> base;
    if (auto status = build_synthetic_container(segments, base); !status.ok()) {
        return status;
    }

    // 截断段头：文件只有 58 字节（8B 前缀 + 50B 段头）。
    std::vector<std::uint8_t> truncated(base.begin(), base.begin() + 58);
    if (auto status = expect_parse_error(std::move(truncated), 8, "truncated header");
        !status.ok()) {
        return status;
    }
    ++g_w2_stats.synth_containers;

    std::vector<std::uint8_t> bad_magic = base;
    bad_magic[8] ^= 0xFF;
    if (auto status = expect_parse_error(std::move(bad_magic), 8, "bad magic");
        !status.ok()) {
        return status;
    }
    ++g_w2_stats.synth_containers;

    std::vector<std::uint8_t> bad_header_check = base;
    bad_header_check[12] ^= 0xFF;  // +4 头校验字段
    if (auto status =
            expect_parse_error(std::move(bad_header_check), 12, "bad header check");
        !status.ok()) {
        return status;
    }
    ++g_w2_stats.synth_containers;

    // 数据少 1 字节，但 +56 仍声明 5 字节。
    std::vector<std::uint8_t> data_oob = base;
    data_oob.pop_back();
    if (auto status =
            expect_parse_error(std::move(data_oob), 64, "data out of bounds");
        !status.ok()) {
        return status;
    }
    ++g_w2_stats.synth_containers;
    return {};
}

Status test_container_large_buffer() {
    constexpr std::size_t kDataSize = 1024u * 1024u;
    SynthSegment segment;
    segment.type_tag = 0x03007319u;
    segment.name = "大程序";
    segment.ordinal = 1;
    segment.flags = 0;
    segment.data.resize(kDataSize);
    for (std::size_t i = 0; i < segment.data.size(); ++i) {
        segment.data[i] = static_cast<std::uint8_t>((i * 31u + 7u) & 0xFFu);
    }

    std::vector<SynthSegment> segments = {std::move(segment)};
    std::vector<std::uint8_t> bytes;
    if (auto status = build_synthetic_container(segments, bytes); !status.ok()) {
        return status;
    }

    container::Container parsed;
    const auto start = BenchClock::now();
    auto status = parsed.parse_buffer(std::move(bytes));
    g_w2_parse_1m_ms = elapsed_ms(start, BenchClock::now());
    if (!status.ok()) return status;
    ++g_w2_stats.synth_containers;
    ++g_w2_stats.segments_parsed;

    const auto& header = parsed.segments()[0];
    if (header.data_length != kDataSize) return fail("large data_length mismatch");
    if (!header.header_check_ok || !header.data_check_ok) {
        return fail("large segment checksum mismatch");
    }
    const auto view = parsed.data(0);
    if (view.size() != kDataSize) return fail("large data view size mismatch");
    if (view.data() != parsed.file_data().data() + header.data_offset) {
        return fail("large data view does not alias the file buffer");
    }
    return {};
}

// ---------- W3 容器写回 ----------

W3Stats g_w3_stats;

// +4 头校验覆盖 +8..+99；手工改过段头内任何字节后必须刷新它才能重新解析。
void refresh_header_check(std::vector<std::uint8_t>& bytes,
                          std::size_t header_offset) {
    const std::uint32_t check = container::segment_checksum(
        std::span<const std::uint8_t>(bytes.data() + header_offset + 8,
                                      container::kSegmentHeaderSize - 8));
    put_u32(bytes, header_offset + 4, check);
}

// 合成容器 → 解析 → 写回逐字节相同，且写回结果再解析再写回稳定。
Status test_w3_synthetic_roundtrip() {
    std::vector<std::uint8_t> payload(256);
    for (std::size_t i = 0; i < payload.size(); ++i) {
        payload[i] = static_cast<std::uint8_t>(i);
    }
    std::vector<SynthSegment> segments = {
        {0x03007319u, "程序", 1, 0, {1, 2, 3, 4, 5}},
        {0x04007319u, "资源", 2, 3, payload},
        {0x07007319u, "空段", 3, 0, {}},
    };
    std::vector<std::uint8_t> original;
    if (auto status = build_synthetic_container(segments, original); !status.ok()) {
        return status;
    }

    container::Container parsed;
    if (auto status = parsed.parse_buffer(original); !status.ok()) return status;
    if (auto status = expect_u64(parsed.segment_count(), 3, "w3 segment count");
        !status.ok()) {
        return status;
    }

    auto serialized = parsed.serialize();
    if (!serialized.ok()) return serialized.status();
    if (auto status = expect_bytes_equal(serialized.value(), original,
                                         "w3 synthetic roundtrip");
        !status.ok()) {
        return status;
    }
    ++g_w3_stats.roundtrips;

    container::Container second;
    if (auto status = second.parse_buffer(serialized.take()); !status.ok()) {
        return status;
    }
    auto stable = second.serialize();
    if (!stable.ok()) return stable.status();
    if (auto status =
            expect_bytes_equal(stable.value(), original, "w3 stable roundtrip");
        !status.ok()) {
        return status;
    }
    ++g_w3_stats.roundtrips;
    return {};
}

// +52 数据校验被改坏（+4 同步修正以便解析）后，写回必须重算为正确值。
Status test_w3_data_check_rebuild() {
    std::vector<SynthSegment> segments = {
        {0x03007319u, "程序", 1, 0, {9, 8, 7, 6, 5, 4, 3}},
    };
    std::vector<std::uint8_t> good;
    if (auto status = build_synthetic_container(segments, good); !status.ok()) {
        return status;
    }

    std::vector<std::uint8_t> corrupted = good;
    put_u32(corrupted, 8 + 52, 0xDEADBEEFu);
    refresh_header_check(corrupted, 8);

    container::Container parsed;
    if (auto status = parsed.parse_buffer(corrupted); !status.ok()) return status;
    if (parsed.segments()[0].data_check_ok) {
        return fail("w3 rebuild: corrupted data check should be marked bad");
    }
    if (auto status =
            expect_u64(parsed.segments()[0].data_check, 0xDEADBEEFu,
                       "w3 rebuild loaded data check");
        !status.ok()) {
        return status;
    }

    auto serialized = parsed.serialize();
    if (!serialized.ok()) return serialized.status();
    if (auto status = expect_bytes_equal(serialized.value(), good,
                                         "w3 rebuild repaired output");
        !status.ok()) {
        return status;
    }
    ++g_w3_stats.roundtrips;
    ++g_w3_stats.rebuilds;

    // 写回结果应可再次解析且数据校验恢复为 ok，再写回仍相同。
    container::Container repaired;
    if (auto status = repaired.parse_buffer(serialized.take()); !status.ok()) {
        return status;
    }
    if (!repaired.segments()[0].data_check_ok) {
        return fail("w3 rebuild: data check still bad after write-back");
    }
    auto again = repaired.serialize();
    if (!again.ok()) return again.status();
    if (auto status =
            expect_bytes_equal(again.value(), good, "w3 rebuild stable output");
        !status.ok()) {
        return status;
    }
    ++g_w3_stats.roundtrips;
    return {};
}

// 段名含非法 GBK 字节、60..99 未知区被填充：写回必须逐字节保留。
Status test_w3_invalid_name_and_reserved() {
    std::vector<SynthSegment> segments = {
        {0x03007319u, "程序", 1, 0, {5, 6, 7}},
    };
    std::vector<std::uint8_t> bytes;
    if (auto status = build_synthetic_container(segments, bytes); !status.ok()) {
        return status;
    }

    // 构造解码后的名称字节：FF FE 81 'A'（非法 GBK），其后为 NUL。
    constexpr std::array<std::uint8_t, 4> kDecodedName = {0xFF, 0xFE, 0x81, 'A'};
    for (std::size_t i = 0; i < 32; ++i) {
        const std::uint8_t decoded = i < kDecodedName.size() ? kDecodedName[i] : 0;
        const std::uint8_t key = static_cast<std::uint8_t>(
            segments[0].type_tag >> (8 * ((i + 1) & 3)));
        bytes[8 + 12 + i] = static_cast<std::uint8_t>(decoded ^ key);
    }
    // 60..99 未知区填 0xA5。
    std::memset(bytes.data() + 8 + 60, 0xA5, 40);
    refresh_header_check(bytes, 8);

    container::Container parsed;
    if (auto status = parsed.parse_buffer(bytes); !status.ok()) return status;
    if (auto status = expect_str(parsed.segments()[0].name, "\\xFF\\xFE\\x81A",
                                 "w3 invalid GBK name decoding");
        !status.ok()) {
        return status;
    }

    auto serialized = parsed.serialize();
    if (!serialized.ok()) return serialized.status();
    if (auto status = expect_bytes_equal(serialized.value(), bytes,
                                         "w3 invalid name preserved");
        !status.ok()) {
        return status;
    }
    ++g_w3_stats.roundtrips;

    container::Container second;
    if (auto status = second.parse_buffer(serialized.take()); !status.ok()) {
        return status;
    }
    auto stable = second.serialize();
    if (!stable.ok()) return stable.status();
    if (auto status = expect_bytes_equal(stable.value(), bytes,
                                         "w3 invalid name stable");
        !status.ok()) {
        return status;
    }
    ++g_w3_stats.roundtrips;
    return {};
}

// 空段容器与 0 段容器都要能稳定写回。
Status test_w3_empty_containers() {
    std::vector<SynthSegment> segments = {
        {0x07007319u, "", 0, 0, {}},
    };
    std::vector<std::uint8_t> empty_segment;
    if (auto status = build_synthetic_container(segments, empty_segment);
        !status.ok()) {
        return status;
    }

    container::Container parsed;
    if (auto status = parsed.parse_buffer(empty_segment); !status.ok()) return status;
    auto serialized = parsed.serialize();
    if (!serialized.ok()) return serialized.status();
    if (auto status = expect_bytes_equal(serialized.value(), empty_segment,
                                         "w3 empty segment roundtrip");
        !status.ok()) {
        return status;
    }
    ++g_w3_stats.roundtrips;

    container::Container again;
    if (auto status = again.parse_buffer(serialized.take()); !status.ok()) {
        return status;
    }
    auto stable = again.serialize();
    if (!stable.ok()) return stable.status();
    if (auto status = expect_bytes_equal(stable.value(), empty_segment,
                                         "w3 empty segment stable");
        !status.ok()) {
        return status;
    }
    ++g_w3_stats.roundtrips;

    const std::vector<std::uint8_t> signature_only(
        container::kFileSignature,
        container::kFileSignature + container::kFileSignatureSize);
    container::Container zero;
    if (auto status = zero.parse_buffer(signature_only); !status.ok()) return status;
    if (auto status = expect_u64(zero.segment_count(), 0, "w3 zero segment count");
        !status.ok()) {
        return status;
    }
    auto zero_bytes = zero.serialize();
    if (!zero_bytes.ok()) return zero_bytes.status();
    if (auto status = expect_bytes_equal(zero_bytes.value(), signature_only,
                                         "w3 zero segment roundtrip");
        !status.ok()) {
        return status;
    }
    ++g_w3_stats.roundtrips;

    container::Container zero_again;
    if (auto status = zero_again.parse_buffer(zero_bytes.take()); !status.ok()) {
        return status;
    }
    auto zero_stable = zero_again.serialize();
    if (!zero_stable.ok()) return zero_stable.status();
    if (auto status = expect_bytes_equal(zero_stable.value(), signature_only,
                                         "w3 zero segment stable");
        !status.ok()) {
        return status;
    }
    ++g_w3_stats.roundtrips;
    return {};
}

// 预留的可修改入口：改段头字段/替换段数据后写回，长度与校验随之更新。
Status test_w3_mutable_entry() {
    std::vector<SynthSegment> segments = {
        {0x03007319u, "程序", 1, 0, {1, 2, 3}},
    };
    std::vector<std::uint8_t> bytes;
    if (auto status = build_synthetic_container(segments, bytes); !status.ok()) {
        return status;
    }

    container::Container parsed;
    if (auto status = parsed.parse_buffer(bytes); !status.ok()) return status;

    container::SegmentHeader* header = parsed.segment_mut(0);
    if (header == nullptr) return fail("w3 mutable: segment_mut(0) is null");
    header->flags = 0x12345678u;
    const std::vector<std::uint8_t> replacement = {7, 7, 7, 7};
    if (auto status = parsed.set_segment_data(0, replacement); !status.ok()) {
        return status;
    }
    if (parsed.segment_mut(1) != nullptr) {
        return fail("w3 mutable: segment_mut out-of-range should be null");
    }

    auto serialized = parsed.serialize();
    if (!serialized.ok()) return serialized.status();

    container::Container reparsed;
    if (auto status = reparsed.parse_buffer(serialized.take()); !status.ok()) {
        return status;
    }
    const container::SegmentHeader& rebuilt = reparsed.segments()[0];
    if (auto status = expect_u64(rebuilt.flags, 0x12345678u, "w3 mutable flags");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(rebuilt.data_length, 4, "w3 mutable data length");
        !status.ok()) {
        return status;
    }
    if (!rebuilt.header_check_ok || !rebuilt.data_check_ok) {
        return fail("w3 mutable: checksum not ok after write-back");
    }
    if (auto status = expect_str(rebuilt.name, "程序", "w3 mutable name preserved");
        !status.ok()) {
        return status;
    }
    const auto view = reparsed.data(0);
    if (view.size() != replacement.size() ||
        !std::equal(replacement.begin(), replacement.end(), view.begin())) {
        return fail("w3 mutable: replaced data mismatch");
    }
    ++g_w3_stats.roundtrips;
    return {};
}

// seg-rebuild：成功退出 0 且产物逐字节相同；参数缺失退出 2；差异退出 4。
Status test_w3_cli_rebuild() {
    std::vector<SynthSegment> segments = {
        {0x03007319u, "程序", 1, 0, {1, 2, 3}},
    };
    std::vector<std::uint8_t> bytes;
    if (auto status = build_synthetic_container(segments, bytes); !status.ok()) {
        return status;
    }

    TempFileGuard input(unique_temp_file("ecxx_w3_rebuild_in_"));
    TempFileGuard output(unique_temp_file("ecxx_w3_rebuild_out_"));
    if (auto status = common::write_all(input.path(), bytes); !status.ok()) {
        return status;
    }

    auto result = run_cli({"seg-rebuild", input.path(), output.path()});
    if (result.code != 0) {
        return fail("w3 cli rebuild exit code " + std::to_string(result.code) +
                    ": " + result.err);
    }
    if (result.out.find("seg-rebuild: segments=1 bytes=") == std::string::npos ||
        result.out.find("identical=yes") == std::string::npos) {
        return fail("w3 cli rebuild output missing summary: " + result.out);
    }
    auto written = common::read_all(output.path());
    if (!written.ok()) return written.status();
    if (auto status = expect_bytes_equal(written.value(), bytes,
                                         "w3 cli rebuild output file");
        !status.ok()) {
        return status;
    }
    ++g_w3_stats.roundtrips;

    auto missing = run_cli({"seg-rebuild", input.path()});
    if (missing.code != 2) {
        return fail("w3 cli rebuild missing args exit code is not 2");
    }

    std::vector<std::uint8_t> corrupted = bytes;
    put_u32(corrupted, 8 + 52, 0x11223344u);
    refresh_header_check(corrupted, 8);
    if (auto status = common::write_all(input.path(), corrupted); !status.ok()) {
        return status;
    }
    auto mismatch = run_cli({"seg-rebuild", input.path(), output.path()});
    if (mismatch.code != 4) {
        return fail("w3 cli rebuild mismatch exit code is not 4");
    }
    if (mismatch.out.find("identical=no") == std::string::npos) {
        return fail("w3 cli rebuild mismatch missing identical=no: " + mismatch.out);
    }
    if (mismatch.err.find("first difference at offset ") == std::string::npos) {
        return fail("w3 cli rebuild mismatch missing diff offset: " + mismatch.err);
    }
    return {};
}

// W8：段数据长度字段为 u32 极大值 / 为 0 时，解析必须返回带偏移的错误，
// 且 CLI `segments` 以 rc=3 + 明确诊断退出（不崩溃、不越界读）。
Status test_container_huge_length_cli() {
    std::vector<SynthSegment> segments = {
        {0x03007319u, "程序", 1, 0, {1, 2, 3, 4, 5}},
    };
    std::vector<std::uint8_t> base;
    if (auto status = build_synthetic_container(segments, base); !status.ok()) {
        return status;
    }

    // 数据长度 0xFFFFFFFF，头部校验同步刷新，避免先被校验拦住。
    std::vector<std::uint8_t> huge = base;
    put_u32(huge, 8 + 56, 0xFFFFFFFFu);
    refresh_header_check(huge, 8);
    {
        container::Container parsed;
        auto status = parsed.parse_buffer(huge);
        if (status.ok()) {
            return fail("w8 huge data_length unexpectedly parsed");
        }
        ++g_w2_stats.errors_checked;
        if (auto check = expect_offset(status, 8 + 56,
                                       "w8 huge data_length offset");
            !check.ok()) {
            return check;
        }
    }

    // 0 长度：剩余 5 字节被当成下一个段头，应报截断并给出该段头偏移。
    std::vector<std::uint8_t> zero = base;
    put_u32(zero, 8 + 56, 0);
    refresh_header_check(zero, 8);
    {
        container::Container parsed;
        auto status = parsed.parse_buffer(zero);
        if (status.ok()) {
            return fail("w8 zero data_length unexpectedly parsed");
        }
        ++g_w2_stats.errors_checked;
        if (auto check = expect_offset(status, 8 + container::kSegmentHeaderSize,
                                       "w8 zero data_length offset");
            !check.ok()) {
            return check;
        }
    }

    TempFileGuard input(unique_temp_file("ecxx_w8_huge_"));
    if (auto status = common::write_all(input.path(), huge); !status.ok()) {
        return status;
    }
    auto result = run_cli({"segments", input.path()});
    if (result.code != 3) {
        return fail("w8 segments huge rc " + std::to_string(result.code) +
                    " (expected 3)");
    }
    if (result.err.find("at offset 64") == std::string::npos) {
        return fail("w8 segments huge missing diagnostic offset: " + result.err);
    }
    return {};
}

// ---------- W4 程序段 0x300 模型 ----------
constexpr TestCase kW2Tests[] = {
    {"synthetic", TestGroup::kContainer, &test_container_synthetic},
    {"data_check_bad", TestGroup::kContainer, &test_container_data_check_bad},
    {"unknown_type", TestGroup::kContainer, &test_container_unknown_type},
    {"errors", TestGroup::kContainer, &test_container_errors},
    {"huge_length", TestGroup::kContainer, &test_container_huge_length_cli},
    {"large_buffer", TestGroup::kContainer, &test_container_large_buffer},
};

constexpr TestCase kW3Tests[] = {
    {"roundtrip", TestGroup::kContainer, &test_w3_synthetic_roundtrip},
    {"data_check_rebuild", TestGroup::kContainer, &test_w3_data_check_rebuild},
    {"invalid_name", TestGroup::kContainer, &test_w3_invalid_name_and_reserved},
    {"empty", TestGroup::kContainer, &test_w3_empty_containers},
    {"mutable_entry", TestGroup::kContainer, &test_w3_mutable_entry},
    {"cli_rebuild", TestGroup::kContainer, &test_w3_cli_rebuild},
};
void RegisterContainerTests(TestRegistry& registry) {
    registry.add("W2", kW2Tests);
    registry.add("W3", kW3Tests);
}

}  // namespace detail
}  // namespace ecxx::cli
