// ecxx — test_common.cpp 自测用例
#include "cli/tests/self_test_common.h"

namespace ecxx::cli {
namespace detail {

Status test_bytes_read_integers() {
    common::ByteWriter writer;
    writer.write_u8(0x12);
    writer.write_u16(0x3456);
    writer.write_u32(0x89ABCDEFu);
    writer.write_u64(0x0123456789ABCDEFull);
    writer.write_f32(1.5f);
    writer.write_f64(-2.25);

    std::vector<std::uint8_t> data = writer.take();
    common::ByteReader reader(data);

    auto u8 = reader.read_u8();
    if (!u8.ok()) return u8.status();
    if (auto status = expect_u64(u8.value(), 0x12, "u8"); !status.ok()) return status;

    auto u16 = reader.read_u16();
    if (!u16.ok()) return u16.status();
    if (auto status = expect_u64(u16.value(), 0x3456, "u16"); !status.ok()) {
        return status;
    }

    auto u32 = reader.read_u32();
    if (!u32.ok()) return u32.status();
    if (auto status = expect_u64(u32.value(), 0x89ABCDEFu, "u32"); !status.ok()) {
        return status;
    }

    auto u64 = reader.read_u64();
    if (!u64.ok()) return u64.status();
    if (auto status = expect_u64(u64.value(), 0x0123456789ABCDEFull, "u64");
        !status.ok()) {
        return status;
    }

    auto f32 = reader.read_f32();
    if (!f32.ok()) return f32.status();
    if (f32.value() != 1.5f) return fail("f32 mismatch");

    auto f64 = reader.read_f64();
    if (!f64.ok()) return f64.status();
    if (f64.value() != -2.25) return fail("f64 mismatch");

    if (!reader.eof()) return fail("reader should be at end after reading all fields");
    return {};
}

Status test_bytes_little_endian() {
    common::ByteWriter writer;
    writer.write_u16(0x1234);
    writer.write_u32(0x11223344);
    const std::vector<std::uint8_t> expected = {0x34, 0x12, 0x44, 0x33, 0x22, 0x11};
    if (writer.data() != expected) return fail("written bytes are not little-endian");

    common::ByteReader reader(writer.data());
    auto u16 = reader.read_u16();
    if (!u16.ok()) return u16.status();
    if (auto status = expect_u64(u16.value(), 0x1234, "u16"); !status.ok()) {
        return status;
    }
    auto u32 = reader.read_u32();
    if (!u32.ok()) return u32.status();
    return expect_u64(u32.value(), 0x11223344, "u32");
}

Status test_bytes_read_cstr() {
    const std::vector<std::uint8_t> data = {'A', 'B', 'C', 0, 'D', 0, 0};
    common::ByteReader reader(data);

    auto first = reader.read_cstr();
    if (!first.ok()) return first.status();
    if (auto status = expect_str(first.value(), "ABC", "first cstr"); !status.ok()) {
        return status;
    }

    auto second = reader.read_cstr();
    if (!second.ok()) return second.status();
    if (auto status = expect_str(second.value(), "D", "second cstr"); !status.ok()) {
        return status;
    }

    auto third = reader.read_cstr();
    if (!third.ok()) return third.status();
    if (auto status = expect_str(third.value(), "", "empty cstr"); !status.ok()) {
        return status;
    }

    return expect_u64(reader.position(), 7, "cstr position");
}

Status test_bytes_out_of_bounds() {
    common::ByteWriter writer;
    writer.write_u32(0xAABBCCDDu);
    std::vector<std::uint8_t> data = writer.take();
    common::ByteReader reader(data);

    auto whole = reader.read_u32();
    if (!whole.ok()) return whole.status();
    if (auto status = expect_u64(whole.value(), 0xAABBCCDDu, "u32"); !status.ok()) {
        return status;
    }

    auto past_end = reader.read_u8();
    if (past_end.ok()) return fail("read_u8 past end unexpectedly succeeded");
    if (auto status = expect_offset(past_end.status(), 4, "read_u8 past end");
        !status.ok()) {
        return status;
    }

    if (auto status = reader.seek(3); !status.ok()) return status;
    auto truncated = reader.read_u32();
    if (truncated.ok()) return fail("truncated read_u32 unexpectedly succeeded");
    if (auto status = expect_offset(truncated.status(), 3, "truncated read_u32");
        !status.ok()) {
        return status;
    }

    if (auto status = reader.seek(0); !status.ok()) return status;
    auto short_buffer = reader.read_bytes(5);
    if (short_buffer.ok()) return fail("read_bytes beyond end unexpectedly succeeded");
    if (auto status = expect_offset(short_buffer.status(), 0, "read_bytes beyond end");
        !status.ok()) {
        return status;
    }

    auto no_nul = reader.read_cstr();
    if (no_nul.ok()) return fail("read_cstr without NUL unexpectedly succeeded");
    if (auto status = expect_offset(no_nul.status(), 0, "read_cstr without NUL");
        !status.ok()) {
        return status;
    }
    if (reader.position() != 0) return fail("failed read_cstr must not advance position");

    auto bad_seek = reader.seek(5);
    if (bad_seek.ok()) return fail("seek past end unexpectedly succeeded");
    return expect_offset(bad_seek, 5, "seek past end");
}

Status test_bytes_writer_grow() {
    common::ByteWriter writer;
    writer.reserve(64);
    constexpr int kCount = 10000;
    for (int i = 0; i < kCount; ++i) {
        writer.write_u8(static_cast<std::uint8_t>(i & 0xFF));
    }
    if (auto status = expect_u64(writer.size(), kCount, "writer size after growth");
        !status.ok()) {
        return status;
    }
    if (writer.data()[0] != 0 || writer.data()[255] != 255 ||
        writer.data()[256] != 0 || writer.data()[kCount - 1] != 0x0F) {
        return fail("writer content corrupted during growth");
    }

    std::vector<std::uint8_t> data = writer.take();
    if (auto status = expect_u64(data.size(), kCount, "taken vector size");
        !status.ok()) {
        return status;
    }
    return expect_u64(writer.size(), 0, "writer size after take");
}

Status test_bytes_writer_patch_align() {
    common::ByteWriter writer;
    writer.write_u8(0xAA);
    writer.align(8);
    if (auto status = expect_u64(writer.size(), 8, "size after align(8)");
        !status.ok()) {
        return status;
    }
    for (std::size_t i = 1; i < 8; ++i) {
        if (writer.data()[i] != 0) return fail("align(8) did not pad with zero");
    }

    writer.write_u32(0xDEADBEEFu);
    if (auto status = writer.patch_u32(8, 0xCAFEBABEu); !status.ok()) return status;

    writer.align(16, 0xEE);
    if (auto status = expect_u64(writer.size(), 16, "size after align(16)");
        !status.ok()) {
        return status;
    }
    for (std::size_t i = 12; i < 16; ++i) {
        if (writer.data()[i] != 0xEE) return fail("align(16) fill byte mismatch");
    }

    auto bad_patch = writer.patch_u32(14, 1);
    if (bad_patch.ok()) return fail("patch_u32 beyond end unexpectedly succeeded");
    if (auto status = expect_offset(bad_patch, 14, "patch_u32 beyond end");
        !status.ok()) {
        return status;
    }
    auto far_patch = writer.patch_u32(17, 1);
    if (far_patch.ok()) return fail("patch_u32 far beyond end unexpectedly succeeded");
    if (auto status = expect_offset(far_patch, 17, "patch_u32 far beyond end");
        !status.ok()) {
        return status;
    }

    common::ByteReader reader(writer.data());
    if (auto status = reader.seek(8); !status.ok()) return status;
    auto patched = reader.read_u32();
    if (!patched.ok()) return patched.status();
    return expect_u64(patched.value(), 0xCAFEBABEu, "patched u32");
}

// ---------- encoding ----------

constexpr std::string_view kChineseText = "易语言编译器";
constexpr std::string_view kMixedText = "abc易语言123编译器xyz";

Status test_encoding_gbk_roundtrip() {
    auto gbk = common::utf8_to_gbk(kChineseText);
    if (!gbk.ok()) return gbk.status();
    if (auto status = expect_u64(gbk.value().size(), 12, "GBK byte count");
        !status.ok()) {
        return status;
    }
    auto utf8 = common::gbk_to_utf8(gbk.value());
    if (!utf8.ok()) return utf8.status();
    return expect_str(utf8.value(), kChineseText, "GBK round-trip");
}

Status test_encoding_mixed_text() {
    auto gbk = common::utf8_to_gbk(kMixedText);
    if (!gbk.ok()) return gbk.status();
    auto utf8 = common::gbk_to_utf8(gbk.value());
    if (!utf8.ok()) return utf8.status();
    return expect_str(utf8.value(), kMixedText, "mixed ASCII/Chinese round-trip");
}

Status test_encoding_empty() {
    auto to_gbk = common::utf8_to_gbk("");
    if (!to_gbk.ok()) return to_gbk.status();
    if (!to_gbk.value().empty()) return fail("empty UTF-8 should produce empty GBK");

    auto to_utf8 = common::gbk_to_utf8("");
    if (!to_utf8.ok()) return to_utf8.status();
    if (!to_utf8.value().empty()) return fail("empty GBK should produce empty UTF-8");
    return {};
}

Status test_encoding_invalid_utf8() {
    std::string bad;
    bad.push_back(static_cast<char>(0xFF));
    auto result = common::utf8_to_gbk(bad);
    if (result.ok()) return fail("invalid UTF-8 byte 0xFF was accepted");

    std::string truncated = "\xE6\x98";  // “易”的前两个字节
    auto truncated_result = common::utf8_to_gbk(truncated);
    if (truncated_result.ok()) return fail("truncated UTF-8 sequence was accepted");
    return {};
}

Status test_encoding_invalid_gbk() {
    std::string dangling_lead;
    dangling_lead.push_back(static_cast<char>(0x81));
    auto result = common::gbk_to_utf8(dangling_lead);
    if (result.ok()) return fail("dangling GBK lead byte was accepted");

    std::string invalid;
    invalid.push_back(static_cast<char>(0xFF));
    auto invalid_result = common::gbk_to_utf8(invalid);
    if (invalid_result.ok()) return fail("invalid GBK byte 0xFF was accepted");
    return {};
}

Status test_encoding_acp() {
    auto ascii = common::acp_to_utf8("abc");
    if (!ascii.ok()) return ascii.status();
    if (auto status = expect_str(ascii.value(), "abc", "ACP ASCII"); !status.ok()) {
        return status;
    }

    // 系统 ANSI 代码页为 936 时验证中文；其他区域设置只验证 ASCII 路径。
    if (common::system_ansi_code_page() == 936) {
        constexpr std::string_view text = "易语言";
        auto gbk = common::utf8_to_gbk(text);
        if (!gbk.ok()) return gbk.status();
        auto utf8 = common::acp_to_utf8(gbk.value());
        if (!utf8.ok()) return utf8.status();
        if (auto status = expect_str(utf8.value(), text, "ACP Chinese"); !status.ok()) {
            return status;
        }
    }
    return {};
}

// GBK 流式边界：双字节字符的 trail 可以落在 0x81–0xFE（与 lead 重叠），
// 因此不能只看最后一个字节；分两次喂入同一字符时必须整体保留。
Status test_encoding_gbk_complete_prefix() {
    auto gbk = common::utf8_to_gbk("易语");
    if (!gbk.ok()) return gbk.status();
    const std::string& bytes = gbk.value();
    if (auto status = expect_u64(bytes.size(), 4, "GBK 易语 bytes");
        !status.ok()) {
        return status;
    }
    // “易” = D2 D7，尾字节 D7 处于 lead 区间，仍应视为完整。
    if (auto status =
            expect_u64(common::gbk_complete_prefix(bytes), 4, "complete");
        !status.ok()) {
        return status;
    }
    // 分两次喂入同一字符：第一段只有 lead byte。
    const std::string first = bytes.substr(0, 1);
    if (auto status =
            expect_u64(common::gbk_complete_prefix(first), 0, "dangling lead");
        !status.ok()) {
        return status;
    }
    std::string pending = first;
    pending.append(bytes.substr(1));
    if (auto status =
            expect_u64(common::gbk_complete_prefix(pending), 4, "second feed");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(common::gbk_to_utf8_lossy(pending), "易语",
                                 "stream conversion");
        !status.ok()) {
        return status;
    }
    // ASCII 原样前进；ASCII 之后的悬挂 lead 不计入前缀。
    if (auto status =
            expect_u64(common::gbk_complete_prefix("abc"), 3, "ascii");
        !status.ok()) {
        return status;
    }
    std::string mixed = "abc";
    mixed.append(first);
    if (auto status = expect_u64(common::gbk_complete_prefix(mixed), 3,
                                 "ascii before dangling lead");
        !status.ok()) {
        return status;
    }
    return {};
}

// UTF-8 流式边界：回退到最后一个 lead，按 2/3/4 字节判定。
Status test_encoding_utf8_complete_prefix() {
    constexpr std::string_view kThree = "易";  // E6 98 93
    if (auto status = expect_u64(
            common::utf8_complete_prefix(kThree), kThree.size(), "3-byte");
        !status.ok()) {
        return status;
    }
    const std::string partial(kThree.substr(0, 2));
    if (auto status =
            expect_u64(common::utf8_complete_prefix(partial), 0,
                       "truncated 3-byte");
        !status.ok()) {
        return status;
    }
    std::string pending = partial;
    pending.append(kThree.substr(2));
    if (auto status = expect_u64(common::utf8_complete_prefix(pending),
                                 kThree.size(), "second feed");
        !status.ok()) {
        return status;
    }
    const std::string four = "\xF0\x9D\x91\x80";  // U+1D40
    if (auto status =
            expect_u64(common::utf8_complete_prefix(four), 4, "4-byte");
        !status.ok()) {
        return status;
    }
    const std::string four_partial = four.substr(0, 3);
    if (auto status = expect_u64(common::utf8_complete_prefix(four_partial),
                                 0, "truncated 4-byte");
        !status.ok()) {
        return status;
    }
    const std::string two = "\xC3\xA9";  // é
    if (auto status =
            expect_u64(common::utf8_complete_prefix(two), 2, "2-byte");
        !status.ok()) {
        return status;
    }
    if (auto status =
            expect_u64(common::utf8_complete_prefix("abc"), 3, "ascii");
        !status.ok()) {
        return status;
    }
    // 畸形连续字节（无 lead）原样放行。
    std::string stray;
    stray.push_back(static_cast<char>(0x80));
    stray.push_back(static_cast<char>(0x80));
    if (auto status =
            expect_u64(common::utf8_complete_prefix(stray), 2, "stray");
        !status.ok()) {
        return status;
    }
    return {};
}

// ---------- hash ----------

Status test_hash_fnv1a32_empty() {
    return expect_u64(common::fnv1a32(std::string_view{}), 0x811C9DC5u,
                      "fnv1a32 empty");
}

Status test_hash_fnv1a32_a() {
    return expect_u64(common::fnv1a32(std::string_view("a")), 0xE40C292Cu,
                      "fnv1a32(\"a\")");
}

Status test_hash_fnv1a32_hello() {
    return expect_u64(common::fnv1a32(std::string_view("hello")), 0x4F9F2CABu,
                      "fnv1a32(\"hello\")");
}

Status test_hash_fnv1a64_empty() {
    return expect_u64(common::fnv1a64(std::string_view{}), 0xCBF29CE484222325ull,
                      "fnv1a64 empty");
}

Status test_hash_fnv1a64_a() {
    return expect_u64(common::fnv1a64(std::string_view("a")), 0xAF63DC4C8601EC8Cull,
                      "fnv1a64(\"a\")");
}

Status test_hash_bytes_match_string() {
    constexpr std::string_view text = "ecxx";
    const std::vector<std::uint8_t> bytes(text.begin(), text.end());
    const std::span<const std::uint8_t> view(bytes);
    if (auto status = expect_u64(common::fnv1a32(view), common::fnv1a32(text),
                                 "fnv1a32 bytes/string");
        !status.ok()) {
        return status;
    }
    return expect_u64(common::fnv1a64(view), common::fnv1a64(text),
                      "fnv1a64 bytes/string");
}

// ---------- W22a1：fne-only 打包/分类 ----------

Status test_file_chinese_path_roundtrip() {
    TempFileGuard file(unique_temp_file("ecxx_selftest_易语言_"));
    (void)common::remove_file(file.path());  // 清理可能残留

    const std::vector<std::uint8_t> payload = {
        0x00, 0x01, 0x7F, 0x80, 0xFF, 'e', 'c', 'x', 'x', 0xE6, 0x98, 0x93,
    };
    if (auto status = common::write_all(file.path(), payload); !status.ok()) {
        return status;
    }
    if (!common::path_exists(file.path())) {
        return fail("file does not exist after write");
    }

    auto read = common::read_all(file.path());
    if (!read.ok()) return read.status();
    if (read.value() != payload) return fail("file bytes mismatch after round-trip");

    if (auto status = common::remove_file(file.path()); !status.ok()) return status;
    file.dismiss();
    if (common::path_exists(file.path())) {
        return fail("file still exists after delete");
    }
    auto missing = common::read_all(file.path());
    if (missing.ok()) return fail("read after delete unexpectedly succeeded");
    return {};
}

Status test_file_read_missing() {
    const std::string path = unique_temp_file("ecxx_selftest_missing_");
    auto result = common::read_all(path);
    if (result.ok()) return fail("reading a missing file unexpectedly succeeded");
    if (result.status().message().empty()) return fail("missing-file error has no message");
    return {};
}

Status test_file_write_invalid() {
    const std::string path =
        common::path_join(unique_temp_file("ecxx_selftest_dir_"), "sub.bin");
    const std::vector<std::uint8_t> payload = {1, 2, 3};
    auto result = common::write_all(path, payload);
    if (result.ok()) {
        (void)common::remove_file(path);
        return fail("writing into a missing directory unexpectedly succeeded");
    }

    auto empty_read = common::read_all("");
    if (empty_read.ok()) return fail("reading an empty path unexpectedly succeeded");
    auto empty_write = common::write_all("", std::span<const std::uint8_t>());
    if (empty_write.ok()) return fail("writing an empty path unexpectedly succeeded");
    return {};
}

Status test_file_path_tools() {
    if (auto status = expect_str(common::path_join("C:\\a", "b.txt"),
                                 "C:\\a\\b.txt", "path_join");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(common::path_join("C:\\a\\", "b.txt"),
                                 "C:\\a\\b.txt", "path_join trailing separator");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(common::path_join("C:\\a", ""), "C:\\a",
                                 "path_join empty child");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(common::path_join("C:\\目录", "文件.txt"),
                                 "C:\\目录\\文件.txt", "path_join Chinese");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(common::parent_path("C:\\a\\b.txt"), "C:\\a",
                                 "parent_path");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(common::parent_path("b.txt"), "", "parent_path none");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(common::file_name("C:\\a\\b.txt"), "b.txt",
                                 "file_name");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(common::extension("C:\\a\\b.tar.gz"), ".gz",
                                 "extension");
        !status.ok()) {
        return status;
    }
    return expect_str(common::stem("C:\\a\\b.tar.gz"), "b.tar", "stem");
}

Status test_cli_help() {
    auto result = run_cli({"--help"});
    if (result.code != 0) return fail("--help exit code is not 0");
    if (result.out.find("ecxx help commands") == std::string::npos) {
        return fail("--help does not point to `ecxx help commands`");
    }
    if (result.out.find("--version") == std::string::npos) {
        return fail("--help does not list --version");
    }
    if (result.out.find("--self-test") == std::string::npos) {
        return fail("--help does not list --self-test");
    }

    auto short_help = run_cli({"-h"});
    if (short_help.code != 0) return fail("-h exit code is not 0");

    // --help-full 保留完整选项（精简 --help 不再展开这些）。
    auto full_help = run_cli({"--help-full"});
    if (full_help.code != 0) return fail("--help-full exit code is not 0");
    if (full_help.out.find("--recover-constants") == std::string::npos) {
        return fail("--help-full does not list --recover-constants");
    }
    if (full_help.out.size() <= result.out.size()) {
        return fail("--help-full is not larger than --help");
    }
    // 默认帮助不放详细规则（10019 等属于 --help-full/docs/cli.md）。
    if (result.out.find("ECL_10019") != std::string::npos) {
        return fail("--help should not include detailed 10019 rules");
    }

    // 所有交付命令的单命令帮助（`<命令> --help` 与 `help <命令>` 等价）：
    // rc=0、stdout、含用法/完整参数/示例，不再把 --help 当文件名或未知选项。
    for (const std::string command :
         {"segments", "seg-rebuild", "rebuild-e", "info", "lib-info",
          "ec-info", "env", "constants", "windows", "ast", "parse-txt",
          "check", "new", "emit-e", "write-program", "emit-methods",
          "dump-methods", "link-probe", "exe", "link-image", "linux", "epk",
          "loader-exe", "ec", "t2e", "e2t"}) {
        const auto command_help = run_cli({command, "--help"});
        if (command_help.code != 0 || command_help.out.empty()) {
            return fail(command + " --help failed code=" +
                        std::to_string(command_help.code) +
                        " err=" + command_help.err);
        }
        for (const std::string_view needle :
             {"用法:", "完整参数:", "示例:", "下一步:"}) {
            if (command_help.out.find(needle) == std::string::npos) {
                return fail(command + " --help 缺少 " + std::string(needle));
            }
        }
        const auto help_alias = run_cli({"help", command});
        if (help_alias.code != 0 ||
            help_alias.out != command_help.out) {
            return fail("help " + command + " 与 " + command +
                        " --help 不一致");
        }
    }
    // info --help 曾把 --help 当输入文件（rc=3）。
    const auto info_help = run_cli({"info", "--help"});
    if (info_help.code != 0 ||
        info_help.out.find("ecxx info") == std::string::npos) {
        return fail("info --help 未返回单命令帮助");
    }
    return {};
}

// CLI 帮助分层：L0 --help ≤30 行/2.5KB；ecxx help <主题> 可读。
Status test_cli_help_layered() {
    const auto help = run_cli({"--help"});
    if (help.code != 0) return fail("--help exit code is not 0");
    const std::size_t lines =
        static_cast<std::size_t>(std::count(help.out.begin(), help.out.end(),
                                            '\n'));
    if (lines > 30) {
        return fail("--help 行数超过 30: " + std::to_string(lines));
    }
    if (help.out.size() > 2500) {
        return fail("--help 字节数超过 2500: " +
                    std::to_string(help.out.size()));
    }
    if (help.out.find("ecxx help commands") == std::string::npos) {
        return fail("--help 缺少 `ecxx help commands` 指路");
    }
    if (help.out.find("--help-full") == std::string::npos) {
        return fail("--help 缺少 --help-full 指路");
    }
    if (help.out.find("help language") == std::string::npos) {
        return fail("--help 缺少 `ecxx help language` 指路");
    }
    if (help.out.find("UTF-8") == std::string::npos) {
        return fail("--help 缺少 UTF-8 编码说明");
    }
    if (help.out.find("文本工程") == std::string::npos ||
        help.out.find("编译产物") == std::string::npos ||
        help.out.find("信息诊断") == std::string::npos ||
        help.out.find("开发工具") == std::string::npos) {
        return fail("--help 缺少 4 组命令分类名");
    }

    const auto no_topic = run_cli({"help"});
    if (no_topic.code != 0) return fail("ecxx help rc!=0");
    for (const std::string_view needle :
         {"commands", "workflow", "form", "exit-codes"}) {
        if (no_topic.out.find(needle) == std::string::npos) {
            return fail("ecxx help 主题表缺少 " + std::string(needle));
        }
    }

    const auto commands = run_cli({"help", "commands"});
    if (commands.code != 0 ||
        commands.out.find("e2t") == std::string::npos ||
        commands.out.find("segments") == std::string::npos) {
        return fail("help commands 缺少 e2t/segments");
    }
    const auto build = run_cli({"help", "build"});
    if (build.code != 0 ||
        build.out.find("--static") == std::string::npos) {
        return fail("help build 缺少 --static");
    }
    const auto ai = run_cli({"help", "ai"});
    if (ai.code != 0 ||
        ai.out.find("run-exe-timeout") == std::string::npos) {
        return fail("help ai 缺少 run-exe-timeout");
    }
    if (ai.out.find("UTF-8") == std::string::npos ||
        ai.out.find("PYTHONIOENCODING") == std::string::npos) {
        return fail("help ai 缺少 UTF-8/PYTHONIOENCODING 编码说明");
    }
    if (ai.out.find("--debug-build") == std::string::npos ||
        ai.out.find("_临时子程序") == std::string::npos) {
        return fail("help ai 缺少 --debug-build/_临时子程序 调试说明");
    }
    const auto language = run_cli({"help", "language"});
    if (language.code != 0) {
        return fail("help language rc=" +
                    std::to_string(language.code));
    }
    if (language.out.find("--debug-build") == std::string::npos ||
        language.out.find("_临时子程序") == std::string::npos) {
        return fail("help language 缺少 --debug-build/_临时子程序 调试说明");
    }
    for (const std::string_view needle :
         {"文本工程", "lib-info", "UTF-8", "ecxx check"}) {
        if (language.out.find(needle) == std::string::npos) {
            return fail("help language 缺少 " + std::string(needle));
        }
    }
    const auto language_alias = run_cli({"help", "txt"});
    if (language_alias.code != 0 ||
        language_alias.out != language.out) {
        return fail("help txt 与 help language 不一致");
    }
    const auto exit_codes = run_cli({"help", "exit-codes"});
    if (exit_codes.code != 0 ||
        exit_codes.out.find("124") == std::string::npos) {
        return fail("help exit-codes 缺少 124");
    }
    const auto workflow = run_cli({"help", "workflow"});
    if (workflow.code != 0 ||
        workflow.out.find("--type image") == std::string::npos) {
        return fail("help workflow 缺少 --type image");
    }
    const auto form = run_cli({"help", "form"});
    if (form.code != 0 ||
        form.out.find("@img_") == std::string::npos ||
        form.out.find("列表项目") == std::string::npos ||
        form.out.find("子夹索引") == std::string::npos ||
        form.out.find("表头") == std::string::npos ||
        form.out.find("分组框") == std::string::npos ||
        form.out.find("属性默认") == std::string::npos) {
        return fail("help form 缺少 @img_/列表项目/子夹索引/表头/分组框/"
                    "属性默认");
    }
    const auto all = run_cli({"help", "all"});
    if (all.code != 0 ||
        all.out.find("--help-full") == std::string::npos ||
        all.out.find("--recover-constants") == std::string::npos) {
        return fail("help all 未等同 --help-full");
    }
    const auto unknown = run_cli({"help", "no-such-topic"});
    if (unknown.code != 2) {
        return fail("help 未知主题应 rc=2，实际 " +
                    std::to_string(unknown.code));
    }
    return {};
}

// 用法错误必须指名：未知选项含 token 与命令；缺位置参数说明缺什么。
Status test_cli_usage_errors() {
    const auto exe_unknown = run_cli({"exe", "--bogus"});
    if (exe_unknown.code != 2) {
        return fail("exe --bogus 应 rc=2，实际 " +
                    std::to_string(exe_unknown.code));
    }
    if (exe_unknown.err.find("--bogus") == std::string::npos ||
        exe_unknown.err.find("exe") == std::string::npos ||
        exe_unknown.err.find("未知选项") == std::string::npos) {
        return fail("exe --bogus stderr 未指名选项: " + exe_unknown.err);
    }
    const auto e2t_missing = run_cli({"e2t", "only.e"});
    if (e2t_missing.code != 2) {
        return fail("e2t 缺参数应 rc=2，实际 " +
                    std::to_string(e2t_missing.code));
    }
    if (e2t_missing.err.find("缺少") == std::string::npos ||
        e2t_missing.err.find("out_dir") == std::string::npos) {
        return fail("e2t 缺参数 stderr 未说明缺什么: " + e2t_missing.err);
    }
    const auto check_unknown = run_cli({"check", "--bogus"});
    if (check_unknown.code != 2 ||
        check_unknown.err.find("--bogus") == std::string::npos) {
        return fail("check --bogus 未指名: " + check_unknown.err);
    }
    return {};
}

// 文本编译期诊断必须带 文件:行:列（check 与 exe 同口径）。form.json 的
// 行号缺口属 backlog P1-2，不在本断言范围。
Status test_txt_diag_source_location() {
    const std::string directory =
        common::path_join(temp_directory(), "b_txt_diag_loc");
    remove_directory_tree(directory);
    const CliResult created = run_cli({"new", directory, "--type", "console"});
    if (created.code != 0) {
        return fail("txt_diag_source_location: new rc=" +
                    std::to_string(created.code) + " err=" + created.err);
    }
    const std::string source =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 x, 整数型\n"
        "    x ＝ 不存在的变量\n"
        "    返回 (0)\n";
    const auto bytes = std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(source.data()),
        source.size());
    const std::string source_path = common::path_join(
        common::path_join(directory, "代码"), "main.static.e.txt");
    if (auto status = common::write_all(source_path, bytes); !status.ok()) {
        remove_directory_tree(directory);
        return fail("txt_diag_source_location: 写源码失败: " +
                    status.to_string());
    }
    const std::string needle = "代码/main.static.e.txt:8:";
    const CliResult check = run_cli({"check", directory});
    if (check.code == 0 ||
        (check.out + check.err).find(needle) == std::string::npos) {
        remove_directory_tree(directory);
        return fail("check 文本诊断缺少 文件:行:列 " + needle +
                    " rc=" + std::to_string(check.code) +
                    " out=" + check.out + " err=" + check.err);
    }
    const CliResult exe = run_cli(
        {"exe", "--debug-build", directory,
         common::path_join(directory, "out.exe")});
    if (exe.code == 0 ||
        (exe.out + exe.err).find(needle) == std::string::npos) {
        remove_directory_tree(directory);
        return fail("exe 文本诊断缺少 文件:行:列 " + needle +
                    " rc=" + std::to_string(exe.code) +
                    " out=" + exe.out + " err=" + exe.err);
    }
    remove_directory_tree(directory);
    return {};
}

Status test_cli_version() {
    auto result = run_cli({"--version"});
    if (result.code != 0) return fail("--version exit code is not 0");
    return expect_str(result.out, "ecxx 0.1.14\n", "--version output");
}

Status test_cli_unknown_command() {
    auto result = run_cli({"bogus"});
    if (result.code != 2) return fail("unknown command exit code is not 2");
    if (result.err.find("unknown command") == std::string::npos) {
        return fail("unknown command message missing");
    }
    if (result.err.find("用法") == std::string::npos) {
        return fail("unknown command did not print usage");
    }
    return {};
}

Status test_cli_stub_commands() {
    // exe 已在 W16 实现；缺参数时仍应打印用法并退出 2。
    auto result = run_cli({"exe"});
    if (result.code != 2) return fail("exe usage exit code is not 2");
    if (result.err.find("用法") == std::string::npos) {
        return fail("exe without arguments did not print usage");
    }
    return {};
}

Status test_cli_no_args() {
    auto result = run_cli({});
    if (result.code != 2) return fail("no-args exit code is not 2");
    if (result.err.find("missing command") == std::string::npos) {
        return fail("no-args message missing");
    }
    return {};
}

// ---------- R30-C30-3a：exe --json / --quiet、check --json .e stats ----------

// 只读外部样本 test2/；本机不存在时调用方返回空 → 用例 SKIP。
std::string r30_test2_sample(std::string_view name) {
    std::vector<std::string> roots;
    const std::string desktop = w9_desktop_root();
    if (!desktop.empty()) roots.push_back(desktop);
    roots.emplace_back("..");
    roots.emplace_back(".");
    for (const std::string& root : roots) {
        const std::string candidate = common::path_join(
            root, common::path_join("test2", std::string(name)));
        if (common::path_exists(candidate)) return candidate;
    }
    return {};
}

std::string r30_empty_probe() {
    const std::string root = w16_repo_root();
    if (root.empty()) return {};
    const std::string probe = common::path_join(
        root, common::path_join(
                  "tools", common::path_join(
                               "harvest", common::path_join("probes",
                                                            "01_empty_a"))));
    return common::path_exists(probe) ? probe : std::string();
}

Status test_cli_exe_json_success() {
    const std::string probe = r30_empty_probe();
    if (probe.empty()) return {};  // 样本不在本机：SKIP。
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r30 exe json: cannot create temp dir");
    const std::string exe_path = common::path_join(directory, "empty_json.exe");

    auto result = run_cli({"exe", "--json", probe, exe_path});
    const std::string out = result.out;
    const std::string err = result.err;
    const int code = result.code;
    const bool exists = common::path_exists(exe_path);
    remove_directory_tree(directory);
    if (code != 0) {
        return fail("r30 exe --json success code=" + std::to_string(code) +
                    " out=" + out + " err=" + err);
    }
    auto parsed = common::json::parse(out);
    if (!parsed.ok()) {
        return fail("r30 exe --json stdout is not a single JSON object: " +
                    out + " err=" + err);
    }
    const common::json::Value& root = parsed.value();
    const auto* schema = root.find("schema");
    const auto* ok = root.find("ok");
    const auto* command = root.find("command");
    const auto* outputs = root.find("outputs");
    if (schema == nullptr || schema->as_string() != "ecxx-cli/1") {
        return fail("r30 exe --json schema mismatch");
    }
    if (ok == nullptr || !ok->as_bool()) {
        return fail("r30 exe --json ok is not true");
    }
    if (command == nullptr || command->as_string() != "exe") {
        return fail("r30 exe --json command mismatch");
    }
    if (outputs == nullptr || !outputs->is_array() || outputs->items().empty()) {
        return fail("r30 exe --json outputs is empty");
    }
    if (!exists) return fail("r30 exe --json produced no exe");
    if (out.find("exe:") != std::string::npos) {
        return fail("r30 exe --json stdout leaked progress text");
    }
    return {};
}

Status test_cli_exe_json_failure() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r30 exe json fail: cannot create dir");
    const std::string missing =
        common::path_join(directory, "r30_missing_input.e");
    const std::string exe_path = common::path_join(directory, "out.exe");
    auto result = run_cli({"exe", "--json", missing, exe_path});
    const std::string out = result.out;
    const std::string err = result.err;
    const int code = result.code;
    remove_directory_tree(directory);
    if (code == 0) return fail("r30 exe --json failure returned 0");
    auto parsed = common::json::parse(out);
    if (!parsed.ok()) {
        return fail("r30 exe --json failure stdout is not JSON: " + out +
                    " err=" + err);
    }
    const common::json::Value& root = parsed.value();
    const auto* ok = root.find("ok");
    const auto* exit_code = root.find("exit_code");
    const auto* diagnostics = root.find("diagnostics");
    if (ok == nullptr || ok->as_bool()) {
        return fail("r30 exe --json failure ok is not false");
    }
    if (exit_code == nullptr ||
        exit_code->as_int64() != static_cast<std::int64_t>(code)) {
        return fail("r30 exe --json failure exit_code mismatch");
    }
    if (diagnostics == nullptr || !diagnostics->is_array() ||
        diagnostics->items().empty()) {
        return fail("r30 exe --json failure diagnostics is empty");
    }
    return {};
}

Status test_cli_exe_quiet_success() {
    const std::string probe = r30_empty_probe();
    if (probe.empty()) return {};  // 样本不在本机：SKIP。
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r30 exe quiet: cannot create temp dir");
    const std::string exe_path = common::path_join(directory, "empty_quiet.exe");
    auto result = run_cli({"exe", "--quiet", probe, exe_path});
    const std::string out = result.out;
    const std::string err = result.err;
    const int code = result.code;
    remove_directory_tree(directory);
    if (code != 0) {
        return fail("r30 exe --quiet code=" + std::to_string(code) +
                    " err=" + err);
    }
    if (!out.empty()) {
        return fail("r30 exe --quiet stdout is not empty: " + out);
    }
    return {};
}

Status test_cli_check_json_e_stats() {
    const std::string sample = r30_test2_sample("test1.e");
    if (sample.empty()) return {};  // 外部样本不在本机：SKIP。
    auto result = run_cli({"check", sample, "--json"});
    if (result.out.empty()) {
        return fail("r30 check --json .e produced no JSON: code=" +
                    std::to_string(result.code) + " err=" + result.err);
    }
    auto parsed = common::json::parse(result.out);
    if (!parsed.ok()) {
        return fail("r30 check --json .e stdout is not JSON: " + result.out);
    }
    const common::json::Value& root = parsed.value();
    const auto* stats = root.find("stats");
    if (stats == nullptr) return fail("r30 check --json .e stats missing");
    const auto* assemblies = stats->find("assemblies");
    const auto* methods = stats->find("methods");
    const auto* refs = stats->find("refs");
    if (assemblies == nullptr || assemblies->as_int64() <= 0) {
        return fail("r30 check --json .e assemblies is 0");
    }
    if (methods == nullptr || methods->as_int64() <= 0) {
        return fail("r30 check --json .e methods is 0");
    }
    if (refs == nullptr || refs->as_int64() <= 0) {
        return fail("r30 check --json .e refs is 0");
    }
    return {};
}

// ---------- B112：调试/工具命令统一 JSON 包络（ecxx-tool/1） ----------

// 校验 schema/ok/command/stats/diagnostics 与失败时的 error；stdout 必须是
// 单个 JSON 对象（不含残留人类摘要）。
Status check_tool_json_envelope(const CliResult& result,
                                std::string_view command, bool expect_ok,
                                int expect_code) {
    if (result.code != expect_code) {
        return fail(std::string("tool json ") + std::string(command) +
                    ": exit=" + std::to_string(result.code) + " 期望 " +
                    std::to_string(expect_code) + " out=" + result.out +
                    " err=" + result.err);
    }
    auto parsed = common::json::parse(result.out);
    if (!parsed.ok()) {
        return fail(std::string("tool json ") + std::string(command) +
                    ": stdout 不是单个 JSON 对象: " + result.out);
    }
    const common::json::Value& root = parsed.value();
    const auto* schema = root.find("schema");
    if (schema == nullptr || schema->as_string() != "ecxx-tool/1") {
        return fail(std::string("tool json ") + std::string(command) +
                    ": schema 匹配失败");
    }
    const auto* ok = root.find("ok");
    if (ok == nullptr || ok->as_bool() != expect_ok) {
        return fail(std::string("tool json ") + std::string(command) +
                    ": ok 匹配失败");
    }
    const auto* name = root.find("command");
    if (name == nullptr || name->as_string() != command) {
        return fail(std::string("tool json ") + std::string(command) +
                    ": command 匹配失败");
    }
    const auto* stats = root.find("stats");
    if (stats == nullptr || !stats->is_object()) {
        return fail(std::string("tool json ") + std::string(command) +
                    ": stats 缺失/不是对象");
    }
    const auto* diagnostics = root.find("diagnostics");
    if (diagnostics == nullptr || !diagnostics->is_array()) {
        return fail(std::string("tool json ") + std::string(command) +
                    ": diagnostics 缺失/不是数组");
    }
    if (!expect_ok) {
        const auto* error = root.find("error");
        if (error == nullptr || !error->is_string() ||
            error->as_string().empty()) {
            return fail(std::string("tool json ") + std::string(command) +
                        ": 失败时缺少 error.message");
        }
    }
    return {};
}

// 每个工具命令共用：成功一次 + 非法参数一次。
Status test_cli_tool_json_e2t() {
    const std::string probe = r30_empty_probe();
    if (probe.empty()) return {};  // 仓库探针缺失：SKIP。
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("tool json e2t: 无法创建临时目录");
    const std::string e_path = common::path_join(directory, "tool_json.e");
    const std::string txt_dir = common::path_join(directory, "txt");
    Status status;
    do {
        // e2t 的输入是 .e：先由 t2e 从仓库探针生成，测试自包含。
        const CliResult build = run_cli({"t2e", probe, e_path});
        if (build.code != 0) {
            status = fail("tool json e2t: t2e 预生成失败 exit=" +
                          std::to_string(build.code) + " err=" + build.err);
            break;
        }
        const CliResult result = run_cli({"e2t", e_path, txt_dir, "--json"});
        status = check_tool_json_envelope(result, "e2t", true, 0);
        if (!status.ok()) break;
        auto parsed = common::json::parse(result.out);
        const common::json::Value* files =
            parsed.ok() ? parsed.value().find("stats") : nullptr;
        files = files != nullptr ? files->find("files") : nullptr;
        if (files == nullptr || files->as_int64() <= 0) {
            status = fail("tool json e2t: stats.files 应大于 0");
            break;
        }
        const common::json::Value* outputs =
            parsed.value().find("outputs");
        if (outputs == nullptr || !outputs->is_array() ||
            outputs->items().empty()) {
            status = fail("tool json e2t: outputs 不应为空");
            break;
        }
        status = check_tool_json_envelope(
            run_cli({"e2t", "--json"}), "e2t", false, 2);
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// `e2t --clean`：写文件前清空输出目录，旧文件不残留；默认（不带 --clean）
// 保持旧的“只覆盖同名文件”行为；输出目录是输入 .e 的祖先目录时拒绝。
Status test_cli_e2t_clean_output() {
    const std::string probe = r30_empty_probe();
    if (probe.empty()) return {};  // 仓库探针缺失：SKIP。
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("e2t clean: 无法创建临时目录");
    const std::string e_path = common::path_join(directory, "clean.e");
    const std::string out_dir = common::path_join(directory, "clean_out");
    const std::string stale = common::path_join(out_dir, "stale.txt");
    Status status;
    do {
        const CliResult build = run_cli({"t2e", probe, e_path});
        if (build.code != 0) {
            status = fail("e2t clean: t2e 预生成失败 exit=" +
                          std::to_string(build.code) + " err=" + build.err);
            break;
        }
        // 先用普通 e2t 建出输出目录，再放一个 stale 文件。
        const CliResult first = run_cli({"e2t", e_path, out_dir});
        if (first.code != 0) {
            status = fail("e2t clean: 首次 e2t 失败 exit=" +
                          std::to_string(first.code) + " err=" + first.err);
            break;
        }
        const std::vector<std::uint8_t> stale_bytes = {'s', 't', 'a', 'l',
                                                       'e'};
        if (auto write = common::write_all(stale, stale_bytes); !write.ok()) {
            status = fail("e2t clean: 写入 stale 失败: " + write.to_string());
            break;
        }
        // 默认行为不变：不带 --clean 时 stale 保留。
        const CliResult plain = run_cli({"e2t", e_path, out_dir});
        if (plain.code != 0 || !common::path_exists(stale)) {
            status = fail("e2t clean: 不带 --clean 应保留旧文件 exit=" +
                          std::to_string(plain.code));
            break;
        }
        // --clean：stale 消失 + 工程文件重建 + 进度行。
        const CliResult cleaned =
            run_cli({"e2t", e_path, out_dir, "--clean"});
        if (cleaned.code != 0) {
            status = fail("e2t clean: --clean 失败 exit=" +
                          std::to_string(cleaned.code) + " err=" + cleaned.err);
            break;
        }
        if (common::path_exists(stale)) {
            status = fail("e2t clean: --clean 后 stale 仍存在");
            break;
        }
        if (!common::path_exists(
                common::path_join(out_dir, "配置.config.json"))) {
            status = fail("e2t clean: --clean 后工程文件缺失");
            break;
        }
        if (cleaned.out.find("e2t: clean ") == std::string::npos) {
            status = fail("e2t clean: 缺少 `e2t: clean` 进度行: " +
                          cleaned.out);
            break;
        }
        // 安全校验：输出目录是输入 .e 的父目录 → 拒绝，不删除源码。
        const CliResult unsafe =
            run_cli({"e2t", e_path, directory, "--clean"});
        if (unsafe.code == 0) {
            status = fail("e2t clean: 输入 .e 的父目录应被拒绝");
            break;
        }
        if (!common::path_exists(e_path)) {
            status = fail("e2t clean: 安全拒绝时不应删除输入 .e");
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

Status test_cli_tool_json_t2e() {
    const std::string probe = r30_empty_probe();
    if (probe.empty()) return {};  // SKIP。
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("tool json t2e: 无法创建临时目录");
    const std::string out_e = common::path_join(directory, "tool_json.e");
    Status status;
    do {
        const CliResult result = run_cli({"t2e", probe, out_e, "--json"});
        status = check_tool_json_envelope(result, "t2e", true, 0);
        if (!status.ok()) break;
        auto parsed = common::json::parse(result.out);
        const common::json::Value& root = parsed.value();
        const common::json::Value* methods = root.find("stats");
        methods = methods != nullptr ? methods->find("methods") : nullptr;
        if (methods == nullptr || methods->as_int64() <= 0) {
            status = fail("tool json t2e: stats.methods 应大于 0");
            break;
        }
        const common::json::Value* outputs = root.find("outputs");
        if (outputs == nullptr || outputs->items().size() < 2) {
            status = fail("tool json t2e: outputs 应含 .e 与 .etags.json");
            break;
        }
        status = check_tool_json_envelope(
            run_cli({"t2e", "--json"}), "t2e", false, 2);
    } while (false);
    remove_directory_tree(directory);
    return status;
}

Status test_cli_tool_json_link_image() {
    const std::string probe = r30_empty_probe();
    if (probe.empty()) return {};  // SKIP。
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("tool json link-image: 无法创建临时目录");
    const std::string out_bin = common::path_join(directory, "tool_json.bin");
    Status status;
    do {
        const CliResult result =
            run_cli({"link-image", probe, out_bin, "--json"});
        status = check_tool_json_envelope(result, "link-image", true, 0);
        if (!status.ok()) break;
        auto parsed = common::json::parse(result.out);
        const common::json::Value* stats =
            parsed.ok() ? parsed.value().find("stats") : nullptr;
        const common::json::Value* bytes =
            stats != nullptr ? stats->find("bytes") : nullptr;
        const common::json::Value* records =
            stats != nullptr ? stats->find("records") : nullptr;
        if (bytes == nullptr || bytes->as_int64() <= 0 || records == nullptr ||
            records->as_int64() <= 0) {
            status = fail("tool json link-image: stats.bytes/records 应大于 0");
            break;
        }
        status = check_tool_json_envelope(
            run_cli({"link-image", "--json"}), "link-image", false, 2);
    } while (false);
    remove_directory_tree(directory);
    return status;
}

Status test_cli_tool_json_epk() {
    const std::string probe = r30_empty_probe();
    if (probe.empty()) return {};  // SKIP。
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("tool json epk: 无法创建临时目录");
    const std::string out_epk = common::path_join(directory, "tool_json.epk");
    Status status;
    do {
        const CliResult result = run_cli({"epk", probe, out_epk, "--json"});
        status = check_tool_json_envelope(result, "epk", true, 0);
        if (!status.ok()) break;
        auto parsed = common::json::parse(result.out);
        const common::json::Value& root = parsed.value();
        const common::json::Value* stats = root.find("stats");
        const common::json::Value* declaration_bytes =
            stats != nullptr ? stats->find("declaration_bytes") : nullptr;
        if (declaration_bytes == nullptr ||
            declaration_bytes->as_int64() <= 0) {
            status = fail("tool json epk: stats.declaration_bytes 应大于 0");
            break;
        }
        // outputs 应同时包含 .epk 与声明 .ec。
        const common::json::Value* outputs = root.find("outputs");
        if (outputs == nullptr || outputs->items().size() < 2) {
            status = fail("tool json epk: outputs 应含 .epk 与声明 .ec");
            break;
        }
        status = check_tool_json_envelope(run_cli({"epk", "--json"}), "epk",
                                          false, 2);
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// ---------- W2 container ----------
constexpr TestCase kTests[] = {
    {"read_integers", TestGroup::kBytes, &test_bytes_read_integers},
    {"little_endian", TestGroup::kBytes, &test_bytes_little_endian},
    {"read_cstr", TestGroup::kBytes, &test_bytes_read_cstr},
    {"out_of_bounds", TestGroup::kBytes, &test_bytes_out_of_bounds},
    {"writer_grow", TestGroup::kBytes, &test_bytes_writer_grow},
    {"writer_patch_align", TestGroup::kBytes, &test_bytes_writer_patch_align},
    {"gbk_roundtrip", TestGroup::kEncoding, &test_encoding_gbk_roundtrip},
    {"mixed_text", TestGroup::kEncoding, &test_encoding_mixed_text},
    {"empty", TestGroup::kEncoding, &test_encoding_empty},
    {"invalid_utf8", TestGroup::kEncoding, &test_encoding_invalid_utf8},
    {"invalid_gbk", TestGroup::kEncoding, &test_encoding_invalid_gbk},
    {"acp", TestGroup::kEncoding, &test_encoding_acp},
    {"gbk_complete_prefix", TestGroup::kEncoding,
     &test_encoding_gbk_complete_prefix},
    {"utf8_complete_prefix", TestGroup::kEncoding,
     &test_encoding_utf8_complete_prefix},
    {"fnv1a32_empty", TestGroup::kHash, &test_hash_fnv1a32_empty},
    {"fnv1a32_a", TestGroup::kHash, &test_hash_fnv1a32_a},
    {"fnv1a32_hello", TestGroup::kHash, &test_hash_fnv1a32_hello},
    {"fnv1a64_empty", TestGroup::kHash, &test_hash_fnv1a64_empty},
    {"fnv1a64_a", TestGroup::kHash, &test_hash_fnv1a64_a},
    {"bytes_match_string", TestGroup::kHash, &test_hash_bytes_match_string},
    {"chinese_path_roundtrip", TestGroup::kFile, &test_file_chinese_path_roundtrip},
    {"read_missing", TestGroup::kFile, &test_file_read_missing},
    {"write_invalid", TestGroup::kFile, &test_file_write_invalid},
    {"path_tools", TestGroup::kFile, &test_file_path_tools},
    {"help", TestGroup::kCli, &test_cli_help},
    {"help_layered", TestGroup::kCli, &test_cli_help_layered},
    {"usage_errors", TestGroup::kCli, &test_cli_usage_errors},
    {"txt_diag_source_location", TestGroup::kCli,
     &test_txt_diag_source_location},
    {"version", TestGroup::kCli, &test_cli_version},
    {"unknown_command", TestGroup::kCli, &test_cli_unknown_command},
    {"stub_commands", TestGroup::kCli, &test_cli_stub_commands},
    {"no_args", TestGroup::kCli, &test_cli_no_args},
    {"exe_json_success", TestGroup::kCli, &test_cli_exe_json_success},
    {"exe_json_failure", TestGroup::kCli, &test_cli_exe_json_failure},
    {"exe_quiet_success", TestGroup::kCli, &test_cli_exe_quiet_success},
    {"check_json_e_stats", TestGroup::kCli, &test_cli_check_json_e_stats},
    {"tool_json_e2t", TestGroup::kCli, &test_cli_tool_json_e2t},
    {"e2t_clean_output", TestGroup::kCli, &test_cli_e2t_clean_output},
    {"tool_json_t2e", TestGroup::kCli, &test_cli_tool_json_t2e},
    {"tool_json_link_image", TestGroup::kCli, &test_cli_tool_json_link_image},
    {"tool_json_epk", TestGroup::kCli, &test_cli_tool_json_epk},
};
void RegisterCommonTests(TestRegistry& registry) {
    registry.add("W1", kTests);
}

}  // namespace detail
}  // namespace ecxx::cli
