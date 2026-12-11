// ecxx — test_codegen_coff.cpp COFF/模板/W15-W17 JIT 核心
// 批 51：自 src/cli/tests/test_codegen.cpp 纯移动拆分；测试名/注册顺序/full_only 不变。
#include "cli/tests/test_internal.h"

namespace ecxx::cli {
namespace detail {

W16aStats g_w16a_stats;
std::string g_w16a_diff_report;


Status count_str(std::size_t& count, std::string_view actual,
                 std::string_view expected, std::string_view what) {
    Status status = expect_str(actual, expected, what);
    if (status.ok()) ++count;
    return status;
}











Status test_w16a_coff_writer() {
    codegen::CoffWriter writer;
    const std::uint8_t text_data[] = {0x90, 0x90, 0x90, 0x90,
                                      0x90, 0x90, 0x90, 0xC3};
    const std::uint8_t long_data[] = {1, 2, 3, 4};
    const std::uint8_t rdata[] = {0xAA, 0xBB, 0xCC, 0xDD};
    const std::uint32_t sec_text = writer.add_section(
        ".text", codegen::kCoffSectionText, text_data);
    const std::uint32_t sec_long = writer.add_section(
        ".a_very_long_section", codegen::kCoffSectionRData, long_data);
    const std::uint32_t sec_rdata = writer.add_section(
        ".rdata", codegen::kCoffSectionRData, rdata);

    const std::uint32_t sym_undefined = writer.add_symbol(
        "undefined_external_symbol", 0, 0, codegen::kCoffTypeFunction,
        codegen::kCoffStorageExternal);
    const std::uint32_t sym_startup = writer.add_symbol(
        "_EStartup", static_cast<std::int32_t>(sec_long), 2,
        codegen::kCoffTypeFunction, codegen::kCoffStorageExternal);
    (void)writer.add_symbol("s1", static_cast<std::int32_t>(sec_text), 0,
                            codegen::kCoffTypeNone,
                            codegen::kCoffStorageStatic);
    (void)writer.add_symbol("short", static_cast<std::int32_t>(sec_rdata), 0,
                            codegen::kCoffTypeNone,
                            codegen::kCoffStorageStatic);

    if (auto status = writer.add_relocation(sec_text, 0, sym_undefined,
                                            codegen::kCoffRelDir32);
        !status.ok()) {
        return status;
    }
    if (auto status = writer.add_relocation(sec_text, 4, sym_startup,
                                            codegen::kCoffRelRel32);
        !status.ok()) {
        return status;
    }
    if (auto status = writer.add_relocation(sec_rdata, 0, sym_startup,
                                            codegen::kCoffRelDir32);
        !status.ok()) {
        return status;
    }
    if (writer.add_relocation(sec_text, 7, sym_startup,
                              codegen::kCoffRelDir32)
            .ok()) {
        return fail("w16a coff: out-of-range relocation accepted");
    }
    if (writer.add_relocation(9, 0, sym_startup, codegen::kCoffRelDir32).ok()) {
        return fail("w16a coff: invalid section index accepted");
    }
    const std::uint32_t bad_symbol = 99;
    if (writer.add_relocation(sec_text, 0, bad_symbol,
                              codegen::kCoffRelDir32)
            .ok()) {
        return fail("w16a coff: invalid symbol index accepted");
    }

    auto serialized = writer.serialize();
    if (!serialized.ok()) return serialized.status();
    auto parsed_result = parse_coff_object(serialized.value());
    if (!parsed_result.ok()) return parsed_result.status();
    const ParsedCoff& parsed = parsed_result.value();
    std::size_t& checks = g_w16a_stats.coff_checks;

    if (auto status = count_u64(checks, parsed.machine,
                                codegen::kCoffMachineI386, "coff machine");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.section_count, 3, "coff sections");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.timestamp, 0, "coff timestamp");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.symbol_table_pointer, 140,
                                "coff symbol table pointer");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.symbol_count, 4, "coff symbol count");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.optional_header_size, 0,
                                "coff optional header");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.characteristics, 0,
                                "coff characteristics");
        !status.ok()) {
        return status;
    }

    if (auto status = count_str(checks, parsed.sections[0].name, ".text",
                                "coff sec0 name");
        !status.ok()) {
        return status;
    }
    if (auto status = count_str(checks, parsed.sections[1].name,
                                ".a_very_long_section", "coff long section name");
        !status.ok()) {
        return status;
    }
    if (auto status = count_str(checks, parsed.sections[2].name, ".rdata",
                                "coff sec2 name");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.sections[1].characteristics,
                                codegen::kCoffSectionRData, "coff long flags");
        !status.ok()) {
        return status;
    }
    if (auto status = count_bytes(checks, parsed.sections[0].data, text_data,
                                  "coff sec0 data");
        !status.ok()) {
        return status;
    }
    if (auto status = count_bytes(checks, parsed.sections[1].data, long_data,
                                  "coff long data");
        !status.ok()) {
        return status;
    }
    if (auto status = count_bytes(checks, parsed.sections[2].data, rdata,
                                  "coff sec2 data");
        !status.ok()) {
        return status;
    }

    if (auto status =
            count_u64(checks, parsed.sections[0].relocations.size(), 2,
                      "coff sec0 reloc count");
        !status.ok()) {
        return status;
    }
    if (auto status =
            count_str(checks,
                      relocation_target_name(parsed,
                                             parsed.sections[0].relocations[0]),
                      "undefined_external_symbol", "coff reloc0 target");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks,
                                parsed.sections[0].relocations[0].type,
                                codegen::kCoffRelDir32, "coff reloc0 type");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks,
                                parsed.sections[0].relocations[1].offset, 4,
                                "coff reloc1 offset");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks,
                                parsed.sections[0].relocations[1].type,
                                codegen::kCoffRelRel32, "coff reloc1 type");
        !status.ok()) {
        return status;
    }

    if (auto status = count_str(checks, parsed.symbols[0].name,
                                "undefined_external_symbol", "coff sym0 name");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.symbols[0].section_number, 0,
                                "coff sym0 section");
        !status.ok()) {
        return status;
    }
    if (auto status = count_str(checks, parsed.symbols[1].name, "_EStartup",
                                "coff sym1 name");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.symbols[1].section_number, 2,
                                "coff sym1 section");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.symbols[1].value, 2,
                                "coff sym1 value");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.symbols[1].storage_class,
                                codegen::kCoffStorageExternal,
                                "coff sym1 storage");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.symbols[2].storage_class,
                                codegen::kCoffStorageStatic,
                                "coff sym2 storage");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.string_table_size >= 4 ? 1 : 0, 1,
                                "coff string table size");
        !status.ok()) {
        return status;
    }

    auto again = writer.serialize();
    if (!again.ok()) return again.status();
    if (auto status = count_bytes(checks, again.value(), serialized.value(),
                                  "coff deterministic");
        !status.ok()) {
        return status;
    }
    const std::uint64_t expected_size =
        20ull + 3ull * 40ull + 4ull * 18ull + parsed.string_table_size + 3ull * 10ull +
        8ull + 4ull + 4ull;
    if (auto status = count_u64(checks, serialized.value().size(), expected_size,
                                "coff total size");
        !status.ok()) {
        return status;
    }
    return {};
}

constexpr std::string_view kKrnlHelperNames[13] = {
    "_krnl_MReportError",    "_krnl_MCallDllCmd",   "_krnl_MCallLibCmd",
    "_krnl_MCallKrnlLibCmd", "_krnl_MReadProperty", "_krnl_MWriteProperty",
    "_krnl_MMalloc",         "_krnl_MRealloc",      "_krnl_MFree",
    "_krnl_MExitProcess",    "_krnl_MMessageLoop",  "_krnl_MLoadBeginWin",
    "_krnl_MOtherHelp",
};

Status test_w16a_templates() {
    auto generated = codegen::emit_minimal_object();
    if (!generated.ok()) return generated.status();
    const codegen::MinimalObject& object = generated.value();
    auto parsed_result = parse_coff_object(object.object);
    if (!parsed_result.ok()) return parsed_result.status();
    const ParsedCoff& parsed = parsed_result.value();
    std::size_t& checks = g_w16a_stats.template_checks;

    if (auto status = count_u64(checks, object.info.ecode_from_ecl, 1,
                                "w16a ecode from ECL");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, object.info.ecode_user_size, 17,
                                "w16a ecode user size");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, object.info.ecode_region_size, 19,
                                "w16a ecode region size");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, object.info.startup_offset, 19,
                                "w16a startup offset");
        !status.ok()) {
        return status;
    }

    const std::size_t expected_sizes[10] = {20, 52, 148, 48, 2856, 0, 52, 4, 80, 4};
    if (auto status = count_u64(checks, parsed.sections.size(), 10,
                                "w16a template section count");
        !status.ok()) {
        return status;
    }
    for (std::size_t i = 0; i < 10; ++i) {
        if (auto status =
                count_u64(checks, parsed.sections[i].data.size(),
                          expected_sizes[i], "w16a template section size");
            !status.ok()) {
            return status;
        }
    }
    if (auto status = count_str(checks, parsed.sections[0].name, ".drectve",
                                "w16a T1 name");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.sections[0].characteristics,
                                codegen::kCoffSectionDrectve, "w16a T1 flags");
        !status.ok()) {
        return status;
    }

    // T1 .drectve：20B 固定。
    const std::uint8_t t1[] = {0x2D, 0x64, 0x65, 0x66, 0x61, 0x75, 0x6C, 0x74,
                               0x6C, 0x69, 0x62, 0x3A, 0x4F, 0x4C, 0x44, 0x4E,
                               0x41, 0x4D, 0x45, 0x53};
    if (auto status =
            count_bytes(checks, parsed.sections[0].data, t1, "w16a T1 bytes");
        !status.ok()) {
        return status;
    }

    // T5 typeinfos：2856B 全零。
    bool typeinfos_zero = true;
    for (const std::uint8_t byte : parsed.sections[4].data) {
        if (byte != 0) {
            typeinfos_zero = false;
            break;
        }
    }
    if (auto status = count_u64(checks, typeinfos_zero ? 1 : 0, 1,
                                "w16a T5 zero");
        !status.ok()) {
        return status;
    }

    // T7 loader 桩：4B 固定。
    const std::uint8_t t7[] = {0x33, 0xC0, 0xC3, 0x90};
    if (auto status =
            count_bytes(checks, parsed.sections[7].data, t7, "w16a T7 bytes");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.sections[7].relocations.size(), 0,
                                "w16a T7 no relocs");
        !status.ok()) {
        return status;
    }

    // T6 ehelpfn：13 个 DIR32，顺序固定。
    if (auto status =
            count_u64(checks, parsed.sections[6].relocations.size(), 13,
                      "w16a T6 reloc count");
        !status.ok()) {
        return status;
    }
    for (std::size_t i = 0; i < 13; ++i) {
        if (auto status =
                count_str(checks,
                          relocation_target_name(
                              parsed, parsed.sections[6].relocations[i]),
                          kKrnlHelperNames[i], "w16a T6 target order");
            !status.ok()) {
            return status;
        }
        if (auto status = count_u64(
                checks, parsed.sections[6].relocations[i].offset, i * 4,
                "w16a T6 relocation offset");
            !status.ok()) {
            return status;
        }
    }

    // T2 eapp_info 固定字段与重定位。
    if (auto status = count_u64(checks, parsed.sections[1].data[0x00], 3,
                                "w16a T2 version");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.sections[1].data[0x1c], 4,
                                "w16a T2 eform length");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.sections[1].data[0x20], 1,
                                "w16a T2 lib count");
        !status.ok()) {
        return status;
    }
    if (auto status =
            count_u64(checks, parsed.sections[1].relocations.size(), 3,
                      "w16a T2 reloc count");
        !status.ok()) {
        return status;
    }

    // T3 libinfos 骨架。
    const std::uint32_t libinfos_date = static_cast<std::uint32_t>(
        parsed.sections[2].data[0x04]) |
        (static_cast<std::uint32_t>(parsed.sections[2].data[0x05]) << 8) |
        (static_cast<std::uint32_t>(parsed.sections[2].data[0x06]) << 16) |
        (static_cast<std::uint32_t>(parsed.sections[2].data[0x07]) << 24);
    if (auto status = count_u64(checks, libinfos_date, 20000101,
                                "w16a T3 date");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.sections[2].data[0x58], 51,
                                "w16a T3 type count");
        !status.ok()) {
        return status;
    }
    if (auto status =
            count_u64(checks, parsed.sections[2].relocations.size(), 5,
                      "w16a T3 reloc count");
        !status.ok()) {
        return status;
    }

    // T4 libinfos_ext：GUID + GBK 名，无 cmdfuncs。
    const std::string guid(reinterpret_cast<const char*>(
                               parsed.sections[3].data.data()),
                           32);
    if (auto status =
            count_str(checks, guid, "d09f2340818511d396f6aaf844c7e325",
                      "w16a T4 guid");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.sections[3].data[0x20], 0,
                                "w16a T4 guid terminator");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, parsed.sections[3].relocations.size(), 0,
                                "w16a T4 no cmdfuncs reloc");
        !status.ok()) {
        return status;
    }

    // T10 eform：4B 零。
    bool eform_zero = true;
    for (const std::uint8_t byte : parsed.sections[9].data) {
        if (byte != 0) eform_zero = false;
    }
    if (auto status =
            count_u64(checks, eform_zero ? 1 : 0, 1, "w16a T10 zero");
        !status.ok()) {
        return status;
    }

    // T8b/T8c：_EStartup 49B 骨架与槽位。
    const std::size_t startup_index = coff_find_symbol(parsed, "_EStartup");
    if (startup_index == static_cast<std::size_t>(-1)) {
        return fail("w16a T8b: _EStartup symbol missing");
    }
    if (auto status = count_u64(checks, parsed.symbols[startup_index].value, 19,
                                "w16a T8b symbol value");
        !status.ok()) {
        return status;
    }
    const auto section_index =
        static_cast<std::size_t>(parsed.symbols[startup_index].section_number - 1);
    const auto& code_section = parsed.sections[section_index];
    const std::uint32_t startup_offset = parsed.symbols[startup_index].value;
    if (startup_offset + 49 > code_section.data.size()) {
        return fail("w16a T8b: startup out of section");
    }
    const std::span<const std::uint8_t> startup(
        code_section.data.data() + startup_offset, 49);
    const std::uint8_t startup_head[] = {0xB8, 0x06, 0x00, 0x00, 0x00, 0xE8};
    if (auto status = count_bytes(checks, startup.first(6), startup_head,
                                  "w16a T8b head");
        !status.ok()) {
        return status;
    }
    const std::uint8_t startup_fixed[] = {0x68, 0x12, 0x00, 0x00, 0x00};
    if (auto status = count_bytes(checks, startup.subspan(18, 5), startup_fixed,
                                  "w16a T8b push slot");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, startup[10], 0xFC, "w16a T8b cld");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, startup[48], 0xC3, "w16a T8b ret");
        !status.ok()) {
        return status;
    }
    const std::uint8_t thunk_loop[] = {0xFF, 0x25, 0x28, 0x00, 0x00, 0x00};
    const std::uint8_t thunk_other[] = {0xFF, 0x25, 0x30, 0x00, 0x00, 0x00};
    if (auto status = count_bytes(
            checks,
            std::span<const std::uint8_t>(code_section.data.data() +
                                              startup_offset + 49,
                                          6),
            thunk_loop, "w16a T8c thunk loop");
        !status.ok()) {
        return status;
    }
    if (auto status = count_bytes(
            checks,
            std::span<const std::uint8_t>(code_section.data.data() +
                                              startup_offset + 55,
                                          6),
            thunk_other, "w16a T8c thunk other");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, code_section.relocations.size(), 3,
                                "w16a T8 reloc count");
        !status.ok()) {
        return status;
    }
    if (auto status = count_str(
            checks,
            relocation_target_name(parsed, code_section.relocations[0]),
            "ecode", "w16a T8 reloc0");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, code_section.relocations[0].offset,
                                0x26, "w16a T8 reloc0 offset");
        !status.ok()) {
        return status;
    }
    if (auto status = count_str(
            checks,
            relocation_target_name(parsed, code_section.relocations[1]),
            "ehelpfn", "w16a T8 reloc1");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, code_section.relocations[1].offset,
                                0x46, "w16a T8 reloc1 offset");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, code_section.relocations[2].offset,
                                0x4C, "w16a T8 reloc2 offset");
        !status.ok()) {
        return status;
    }
    return {};
}

std::string find_ecl_empty_object() {
    constexpr std::string_view kRelative =
        "tmp/r5/run-20261107-194057-j4/01_empty_a/build/01_empty_a.obj";
    if (common::path_exists(kRelative)) return std::string(kRelative);
    wchar_t buffer[32768] = {};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, 32768);
    if (length != 0 && length < 32768) {
        auto utf8 =
            common::wide_to_utf8(std::wstring_view(buffer, length));
        if (utf8.ok()) {
            const std::string root = common::parent_path(
                common::parent_path(utf8.value()));
            const std::string candidate = common::path_join(root, kRelative);
            if (common::path_exists(candidate)) return candidate;
        }
    }
    std::wstring env(32768, L'\0');
    const DWORD env_length = GetEnvironmentVariableW(
        L"ECXX_ECL_EMPTY_OBJ", env.data(), static_cast<DWORD>(env.size()));
    if (env_length > 0 && env_length < env.size()) {
        auto utf8 =
            common::wide_to_utf8(std::wstring_view(env.data(), env_length));
        if (utf8.ok() && common::path_exists(utf8.value())) return utf8.take();
    }
    return {};
}

struct RelocationKey {
    std::uint32_t offset = 0;
    std::string target;
    std::uint16_t type = 0;

    bool operator<(const RelocationKey& other) const {
        if (offset != other.offset) return offset < other.offset;
        if (target != other.target) return target < other.target;
        return type < other.type;
    }
    bool operator==(const RelocationKey& other) const {
        return offset == other.offset && target == other.target &&
               type == other.type;
    }
};

std::vector<RelocationKey> sorted_relocations(const ParsedCoff& coff,
                                              std::size_t section_index) {
    std::vector<RelocationKey> result;
    for (const ParsedCoffRelocation& relocation :
         coff.sections[section_index].relocations) {
        result.push_back({relocation.offset,
                          relocation_target_name(coff, relocation),
                          relocation.type});
    }
    std::sort(result.begin(), result.end());
    return result;
}

std::string section_role_comparison(const ParsedCoff& ecl,
                                    const ParsedCoff& ours,
                                    std::string_view symbol_name,
                                    std::string_view label) {
    const std::size_t ecl_symbol = coff_find_symbol(ecl, symbol_name);
    const std::size_t our_symbol = coff_find_symbol(ours, symbol_name);
    if (ecl_symbol == static_cast<std::size_t>(-1) ||
        our_symbol == static_cast<std::size_t>(-1)) {
        return std::string(label) + "=missing-symbol";
    }
    const auto ecl_section =
        static_cast<std::size_t>(ecl.symbols[ecl_symbol].section_number - 1);
    const auto our_section =
        static_cast<std::size_t>(ours.symbols[our_symbol].section_number - 1);
    return std::string(label) +
           (ecl.sections[ecl_section].data == ours.sections[our_section].data
                ? "=identical"
                : "=diff");
}

Status test_w16a_ecl_compare() {
    const std::string ecl_path = find_ecl_empty_object();
    if (ecl_path.empty()) {
        g_w16a_diff_report =
            "W16A:DIFF skipped=missing-ecl-obj (tmp/r5/.../01_empty_a.obj)";
        return {};
    }
    auto ecl_file = common::read_all(ecl_path);
    if (!ecl_file.ok()) return ecl_file.status();
    auto ecl_parsed = parse_coff_object(ecl_file.value());
    if (!ecl_parsed.ok()) return ecl_parsed.status();
    auto generated = codegen::emit_minimal_object();
    if (!generated.ok()) return generated.status();
    auto our_parsed = parse_coff_object(generated.value().object);
    if (!our_parsed.ok()) return our_parsed.status();

    const ParsedCoff& ecl = ecl_parsed.value();
    const ParsedCoff& ours = our_parsed.value();
    std::size_t& checks = g_w16a_stats.template_checks;

    if (ecl.sections.size() != 10 || ours.sections.size() != 10) {
        return fail("w16a diff: expected 10 sections in both objects");
    }

    std::size_t data_identical = 0;
    std::size_t reloc_sets_equal = 0;
    std::string details;
    for (std::size_t i = 0; i < 10; ++i) {
        if (ecl.sections[i].data == ours.sections[i].data) {
            ++data_identical;
        } else {
            details += " section" + std::to_string(i) + "=data-diff";
        }
        if (sorted_relocations(ecl, i) == sorted_relocations(ours, i)) {
            ++reloc_sets_equal;
        } else {
            details += " section" + std::to_string(i) + "=reloc-diff";
        }
    }

    // T1 .drectve、T5 typeinfos、T7 loader 逐字节相同。
    if (auto status = count_bytes(checks, ours.sections[0].data,
                                  ecl.sections[0].data, "w16a diff T1");
        !status.ok()) {
        return status;
    }
    const std::size_t ecl_typeinfos = coff_find_symbol(ecl, "typeinfos");
    const std::size_t our_typeinfos = coff_find_symbol(ours, "typeinfos");
    if (ecl_typeinfos == static_cast<std::size_t>(-1) ||
        our_typeinfos == static_cast<std::size_t>(-1)) {
        return fail("w16a diff: typeinfos symbol missing");
    }
    const auto ecl_t5 = static_cast<std::size_t>(
        ecl.symbols[ecl_typeinfos].section_number - 1);
    const auto our_t5 = static_cast<std::size_t>(
        ours.symbols[our_typeinfos].section_number - 1);
    if (auto status = count_bytes(checks, ours.sections[our_t5].data,
                                  ecl.sections[ecl_t5].data, "w16a diff T5");
        !status.ok()) {
        return status;
    }
    const std::size_t ecl_loader = coff_find_symbol(ecl, "_com_LoadLibrary");
    const std::size_t our_loader = coff_find_symbol(ours, "_com_LoadLibrary");
    if (ecl_loader == static_cast<std::size_t>(-1) ||
        our_loader == static_cast<std::size_t>(-1)) {
        return fail("w16a diff: loader symbol missing");
    }
    const auto ecl_t7 = static_cast<std::size_t>(
        ecl.symbols[ecl_loader].section_number - 1);
    const auto our_t7 = static_cast<std::size_t>(
        ours.symbols[our_loader].section_number - 1);
    if (auto status = count_bytes(checks, ours.sections[our_t7].data,
                                  ecl.sections[ecl_t7].data, "w16a diff T7");
        !status.ok()) {
        return status;
    }

    // T6 ehelpfn：重定位目标与顺序一致。
    const std::size_t ecl_ehelp = coff_find_symbol(ecl, "ehelpfn");
    const std::size_t our_ehelp = coff_find_symbol(ours, "ehelpfn");
    if (ecl_ehelp == static_cast<std::size_t>(-1) ||
        our_ehelp == static_cast<std::size_t>(-1)) {
        return fail("w16a diff: ehelpfn symbol missing");
    }
    const auto ecl_t6 = static_cast<std::size_t>(
        ecl.symbols[ecl_ehelp].section_number - 1);
    const auto our_t6 = static_cast<std::size_t>(
        ours.symbols[our_ehelp].section_number - 1);
    if (ecl.sections[ecl_t6].relocations.size() != 13 ||
        ours.sections[our_t6].relocations.size() != 13) {
        return fail("w16a diff: ehelpfn relocation count is not 13");
    }
    for (std::size_t i = 0; i < 13; ++i) {
        const std::string expected = relocation_target_name(
            ecl, ecl.sections[ecl_t6].relocations[i]);
        const std::string actual = relocation_target_name(
            ours, ours.sections[our_t6].relocations[i]);
        if (auto status = count_str(checks, actual, expected,
                                    "w16a diff T6 target");
            !status.ok()) {
            return status;
        }
        if (auto status = count_u64(
                checks, ours.sections[our_t6].relocations[i].offset,
                ecl.sections[ecl_t6].relocations[i].offset,
                "w16a diff T6 offset");
            !status.ok()) {
            return status;
        }
    }

    // T8b _EStartup：49B 骨架一致。
    const std::size_t ecl_startup = coff_find_symbol(ecl, "_EStartup");
    const std::size_t our_startup = coff_find_symbol(ours, "_EStartup");
    if (ecl_startup == static_cast<std::size_t>(-1) ||
        our_startup == static_cast<std::size_t>(-1)) {
        return fail("w16a diff: _EStartup symbol missing");
    }
    const auto ecl_text = static_cast<std::size_t>(
        ecl.symbols[ecl_startup].section_number - 1);
    const auto our_text = static_cast<std::size_t>(
        ours.symbols[our_startup].section_number - 1);
    const std::uint32_t ecl_offset = ecl.symbols[ecl_startup].value;
    const std::uint32_t our_offset = ours.symbols[our_startup].value;
    if (ecl_offset + 49 > ecl.sections[ecl_text].data.size() ||
        our_offset + 49 > ours.sections[our_text].data.size()) {
        return fail("w16a diff: startup slice out of range");
    }
    const std::span<const std::uint8_t> ecl_startup_bytes(
        ecl.sections[ecl_text].data.data() + ecl_offset, 49);
    const std::span<const std::uint8_t> our_startup_bytes(
        ours.sections[our_text].data.data() + our_offset, 49);
    if (auto status = count_bytes(checks, our_startup_bytes, ecl_startup_bytes,
                                  "w16a diff T8b");
        !status.ok()) {
        return status;
    }

    g_w16a_diff_report = "W16A:DIFF sections=10 data_identical=" +
                         std::to_string(data_identical) +
                         " reloc_sets_equal=" +
                         std::to_string(reloc_sets_equal) + " T1=identical T5=" +
                         section_role_comparison(ecl, ours, "typeinfos", "")
                             .substr(1) +
                         " T7=" +
                         section_role_comparison(ecl, ours, "_com_LoadLibrary",
                                                 "")
                             .substr(1) +
                         " T6=identical T8b=identical" + details;
    return {};
}

Status test_w16a_end_to_end() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w16a e2e: cannot create temp directory");
    const std::string exe_path = common::path_join(directory, "w16a_min.exe");

    auto result = run_cli({"link-probe", exe_path});
    const bool linked = result.code == 0 &&
                        exe_build_ok(result.out);
    if (!linked) {
        (void)common::remove_file(exe_path);
        auto wide = common::utf8_to_wide(directory);
        if (wide.ok()) (void)RemoveDirectoryW(wide.value().c_str());
        return fail("w16a e2e: link-probe failed code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    g_w16a_stats.link_exit = 0;

    int exit_code = -1;
    const Status run_status = run_executable_checked(exe_path, exit_code);
    (void)common::remove_file(exe_path);
    auto wide = common::utf8_to_wide(directory);
    if (wide.ok()) (void)RemoveDirectoryW(wide.value().c_str());
    if (!run_status.ok()) return run_status;
    g_w16a_stats.run_exit = exit_code;
    if (exit_code != 0) {
        return fail("w16a e2e: generated exe exit code " +
                    std::to_string(exit_code));
    }
    ++g_w16a_stats.template_checks;
    return {};
}

// 审计回归：输出父目录不存在时必须自动创建，且产物可运行。
Status test_w16a_nested_output() {
    const std::string root = unique_w16a_directory();
    if (root.empty()) {
        return fail("w16a nested: cannot create temp directory");
    }
    const std::string nested_directory = common::path_join(
        common::path_join(root, "a"), common::path_join("b", "c"));
    const std::string exe_path = common::path_join(nested_directory,
                                                   "nested.exe");

    auto result = run_cli({"link-probe", exe_path});
    const bool linked = result.code == 0 &&
                        exe_build_ok(result.out);
    if (!linked) {
        remove_directory_tree(root);
        return fail("w16a nested: link-probe failed code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    if (!common::path_exists(exe_path)) {
        remove_directory_tree(root);
        return fail("w16a nested: exe was not created: " + exe_path);
    }

    int exit_code = -1;
    const Status run_status = run_executable_checked(exe_path, exit_code);
    remove_directory_tree(root);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail("w16a nested: generated exe exit code " +
                    std::to_string(exit_code));
    }
    ++g_w16a_stats.template_checks;
    return {};
}

// ---------- W15：x86-32 指令发射器 ----------

W15Stats g_w15_stats;

std::string w15_hex(std::span<const std::uint8_t> bytes) {
    static const char kDigits[] = "0123456789ABCDEF";
    std::string text;
    text.reserve(bytes.size() * 3);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (i != 0) text.push_back(' ');
        const std::uint8_t value = bytes[i];
        text.push_back(kDigits[(value >> 4) & 0x0Fu]);
        text.push_back(kDigits[value & 0x0Fu]);
    }
    return text;
}

Status w15_expect_bytes(std::span<const std::uint8_t> actual,
                        std::span<const std::uint8_t> expected,
                        std::string_view what, std::string* actual_text,
                        std::string* expected_text) {
    const std::string actual_hex = w15_hex(actual);
    const std::string expected_hex = w15_hex(expected);
    if (actual_text) *actual_text = actual_hex;
    if (expected_text) *expected_text = expected_hex;
    if (actual.size() != expected.size()) {
        return fail(std::string(what) + ": size " +
                    std::to_string(actual.size()) + ", expected " +
                    std::to_string(expected.size()) + "; actual=" +
                    actual_hex + " expected=" + expected_hex);
    }
    if (!actual.empty() &&
        std::memcmp(actual.data(), expected.data(), actual.size()) != 0) {
        return fail(std::string(what) + ": actual=" + actual_hex +
                    " expected=" + expected_hex);
    }
    return {};
}

// a) mov eax,1; add eax,2; ret
Status test_w15_mov_add_ret() {
    codegen::X86Emitter emitter;
    emitter.mov_r32_imm32(codegen::Reg::eax, 1);
    emitter.add_r32_imm32(codegen::Reg::eax, 2);
    emitter.ret();
    const std::vector<std::uint8_t> expected = {
        0xB8, 0x01, 0x00, 0x00, 0x00,  // mov eax, 1
        0x83, 0xC0, 0x02,              // add eax, 2（83 /0 ib）
        0xC3,                          // ret
    };
    g_w15_stats.instructions += emitter.instruction_count();
    return w15_expect_bytes(emitter.bytes(), expected, "w15a mov/add/ret",
                            &g_w15_stats.a_actual,
                            &g_w15_stats.a_expected);
}

// b) 内存 / lea / SIB / 绝对地址
Status test_w15_mem_lea_sib() {
    codegen::X86Emitter emitter;
    emitter.mov_mem_r32(codegen::mem(codegen::Reg::ebp, -8),
                        codegen::Reg::eax);
    emitter.lea_r32_mem(
        codegen::Reg::eax,
        codegen::mem(codegen::Reg::ebx, codegen::Reg::ecx, 4, 16));
    emitter.mov_r32_mem(codegen::Reg::eax, codegen::mem_abs(0x12345678));
    emitter.mov_mem_r32(codegen::mem(codegen::Reg::esp, 4),
                        codegen::Reg::eax);
    const std::vector<std::uint8_t> expected = {
        0x89, 0x45, 0xF8,              // mov [ebp-8], eax
        0x8D, 0x44, 0x8B, 0x10,        // lea eax, [ebx+ecx*4+16]
        0x8B, 0x05, 0x78, 0x56, 0x34, 0x12,  // mov eax, [0x12345678]
        0x89, 0x44, 0x24, 0x04,        // mov [esp+4], eax（SIB）
    };
    g_w15_stats.instructions += emitter.instruction_count();
    return w15_expect_bytes(emitter.bytes(), expected, "w15b mem/lea/sib",
                            &g_w15_stats.b_actual,
                            &g_w15_stats.b_expected);
}

// c) 条件跳转（前向/后向）+ 标签回填 + call rel32 / call label
Status test_w15_labels_call() {
    codegen::X86Emitter emitter;
    const codegen::LabelId loop = emitter.create_label();
    const codegen::LabelId done = emitter.create_label();
    emitter.bind_label(loop);
    emitter.add_r32_imm32(codegen::Reg::eax, 1);
    emitter.cmp_r32_imm32(codegen::Reg::eax, 10);
    emitter.jcc_label(codegen::Condition::l, loop);
    emitter.jcc_label(codegen::Condition::e, done);
    emitter.call_rel32(0);
    emitter.call_label(done);
    emitter.bind_label(done);
    emitter.ret();
    const std::vector<std::uint8_t> expected = {
        0x83, 0xC0, 0x01,              // add eax, 1
        0x83, 0xF8, 0x0A,              // cmp eax, 10
        0x0F, 0x8C, 0xF4, 0xFF, 0xFF, 0xFF,  // jl loop（后向 -12）
        0x0F, 0x84, 0x0A, 0x00, 0x00, 0x00,  // je done（前向 +10）
        0xE8, 0x00, 0x00, 0x00, 0x00,  // call rel32 0
        0xE8, 0x00, 0x00, 0x00, 0x00,  // call done（前向 +0）
        0xC3,                          // ret
    };
    g_w15_stats.instructions += emitter.instruction_count();
    return w15_expect_bytes(emitter.bytes(), expected, "w15c labels/call",
                            &g_w15_stats.c_actual,
                            &g_w15_stats.c_expected);
}

// 其余指令：编码表 + 抽样（不做矩阵）。
Status test_w15_encoding_samples() {
    using codegen::Condition;
    using codegen::Reg;

    codegen::X86Emitter emitter;
    emitter.push_r32(Reg::ebp);                                  // 55
    emitter.mov_r32_r32(Reg::ebp, Reg::esp);                     // 8B EC
    emitter.mov_r32_imm32(Reg::eax, 0);                          // B8 00000000
    emitter.mov_r32_r32(Reg::esi, Reg::edi);                     // 8B F7
    emitter.mov_r32_imm64(Reg::eax, Reg::edx,
                          0x1122334455667788ull);                // B8/BA 两半
    emitter.add_r32_r32(Reg::eax, Reg::ebx);                     // 01 D8
    emitter.sub_r32_mem(Reg::ecx, codegen::mem(Reg::ebp, -4));   // 2B 4D FC
    emitter.and_r32_imm32(Reg::edx, 0xFF);                       // 81 E2 FF..
    emitter.or_mem_r32(codegen::mem(Reg::eax), Reg::ebx);        // 09 18
    emitter.xor_r32_r32(Reg::edi, Reg::edi);                     // 31 FF
    emitter.cmp_mem_r32(codegen::mem(Reg::esp, 8), Reg::eax);    // 39 44 24 08
    emitter.test_r32_r32(Reg::eax, Reg::eax);                    // 85 C0
    emitter.test_mem_imm32(codegen::mem(Reg::ebp, -4), 1);       // F7 45 FC 01..
    emitter.inc_r32(Reg::eax);                                   // FF C0
    emitter.dec_mem(codegen::mem(Reg::ebx));                     // FF 0B
    emitter.neg_r32(Reg::ecx);                                   // F7 D9
    emitter.not_mem(codegen::mem(Reg::esi));                     // F7 16
    emitter.imul_r32_r32(Reg::eax, Reg::ebx);                    // 0F AF C3
    emitter.imul_r32_r32_imm32(Reg::eax, Reg::ecx, 5);           // 69 C1 05..
    emitter.idiv_r32(Reg::ecx);                                  // F7 F9
    emitter.div_mem(codegen::mem(Reg::ebp, -8));                 // F7 75 F8
    emitter.cdq();                                               // 99
    emitter.shl_r32_imm8(Reg::eax, 3);                           // C1 E0 03
    emitter.shr_r32_cl(Reg::ebx);                                // D3 EB
    emitter.sar_mem_imm8(codegen::mem(Reg::ebp, -3), 1);         // C1 7D FD 01
    emitter.movzx_r32_r8(Reg::eax, codegen::Reg8::cl);           // 0F B6 C1
    emitter.movsx_r32_m16(Reg::eax, codegen::mem(Reg::ebp, -8)); // 0F BF 45 F8
    emitter.movzx_r32_r16(Reg::edx, codegen::Reg16::si);         // 0F B7 D6
    emitter.movsx_r32_r8(Reg::eax, codegen::Reg8::ah);           // 0F BE C4
    emitter.movzx_r32_m16(Reg::ebx, codegen::mem(Reg::eax));     // 0F B7 18
    emitter.fld_mem64(codegen::mem(Reg::ebp, -8));               // DD 45 F8
    emitter.fstp_mem32(codegen::mem(Reg::ebp, -8));              // D9 5D F8
    emitter.fild_mem32(codegen::mem(Reg::ebp, -4));              // DB 45 FC
    emitter.fistp_mem64(codegen::mem(Reg::ebp, -16));            // DF 7D F0
    emitter.fadd_mem64(codegen::mem(Reg::ebp, -8));              // DC 45 F8
    emitter.fsub_mem32(codegen::mem(Reg::esi));                  // D8 26
    emitter.fmul_mem64(codegen::mem(Reg::edi));                  // DC 0F
    emitter.fdiv_mem32(codegen::mem(Reg::eax));                  // D8 30
    emitter.fld_st(1);                                           // D9 C1
    emitter.fstp_st(2);                                          // DD DA
    emitter.fadd_st0_sti(1);                                     // D8 C1
    emitter.fsub_st0_sti(1);                                     // D8 E1
    emitter.fmul_st0_sti(1);                                     // D8 C9
    emitter.fdiv_st0_sti(1);                                     // D8 F1
    emitter.fadd_sti_st0(1);                                     // DC C1
    emitter.push_imm8(1);                                        // 6A 01
    emitter.push_imm32(0x12345678);                              // 68 78 56 34 12
    emitter.pop_r32(Reg::ebp);                                   // 5D
    emitter.call_rel32(0x10);                                    // E8 10 00 00 00
    emitter.call_r32(Reg::ecx);                                  // FF D1
    emitter.call_mem(codegen::mem(Reg::eax));                    // FF 10
    emitter.jmp_rel32(-5);                                       // E9 FB FF FF FF
    emitter.jmp_r32(Reg::ecx);                                   // FF E1
    emitter.jmp_mem(codegen::mem(Reg::ebx));                     // FF 23
    emitter.ret_imm16(8);                                        // C2 08 00
    emitter.ret();                                               // C3
    emitter.lea_r32_mem(
        Reg::eax, codegen::mem(Reg::ebx, Reg::esi, 8, 4));       // 8D 44 F3 04
    emitter.mov_mem_imm32(codegen::mem(Reg::esp, 4),
                          0x11223344);                           // C7 44 24 04 ..

    const std::vector<std::uint8_t> expected = {
        0x55, 0x8B, 0xEC, 0xB8, 0x00, 0x00, 0x00, 0x00,
        0x8B, 0xF7, 0xB8, 0x88, 0x77, 0x66, 0x55, 0xBA,
        0x44, 0x33, 0x22, 0x11, 0x01, 0xD8, 0x2B, 0x4D,
        0xFC, 0x81, 0xE2, 0xFF, 0x00, 0x00, 0x00, 0x09,
        0x18, 0x31, 0xFF, 0x39, 0x44, 0x24, 0x08, 0x85,
        0xC0, 0xF7, 0x45, 0xFC, 0x01, 0x00, 0x00, 0x00,
        0xFF, 0xC0, 0xFF, 0x0B, 0xF7, 0xD9, 0xF7, 0x16,
        0x0F, 0xAF, 0xC3, 0x69, 0xC1, 0x05, 0x00, 0x00,
        0x00, 0xF7, 0xF9, 0xF7, 0x75, 0xF8, 0x99, 0xC1,
        0xE0, 0x03, 0xD3, 0xEB, 0xC1, 0x7D, 0xFD, 0x01,
        0x0F, 0xB6, 0xC1, 0x0F, 0xBF, 0x45, 0xF8, 0x0F,
        0xB7, 0xD6, 0x0F, 0xBE, 0xC4, 0x0F, 0xB7, 0x18,
        0xDD, 0x45, 0xF8, 0xD9, 0x5D, 0xF8, 0xDB, 0x45,
        0xFC, 0xDF, 0x7D, 0xF0, 0xDC, 0x45, 0xF8, 0xD8,
        0x26, 0xDC, 0x0F, 0xD8, 0x30, 0xD9, 0xC1, 0xDD,
        0xDA, 0xD8, 0xC1, 0xD8, 0xE1, 0xD8, 0xC9, 0xD8,
        0xF1, 0xDC, 0xC1, 0x6A, 0x01, 0x68, 0x78, 0x56,
        0x34, 0x12, 0x5D, 0xE8, 0x10, 0x00, 0x00, 0x00,
        0xFF, 0xD1, 0xFF, 0x10, 0xE9, 0xFB, 0xFF, 0xFF,
        0xFF, 0xFF, 0xE1, 0xFF, 0x23, 0xC2, 0x08, 0x00,
        0xC3, 0x8D, 0x44, 0xF3, 0x04, 0xC7, 0x44, 0x24,
        0x04, 0x44, 0x33, 0x22, 0x11,
    };
    g_w15_stats.instructions += emitter.instruction_count();
    if (auto status = w15_expect_bytes(emitter.bytes(), expected,
                                       "w15 encoding samples", nullptr,
                                       nullptr);
        !status.ok()) {
        return status;
    }

    const std::string dump = emitter.dump();
    if (dump.find("push ebp") == std::string::npos ||
        dump.find("mov eax, 0x0") == std::string::npos ||
        dump.find("ret\n") == std::string::npos) {
        return fail("w15 dump: missing mnemonic text");
    }

    // 全部 16 个条件码的 0F 8x 编码。
    codegen::X86Emitter jcc;
    std::vector<std::uint8_t> jcc_expected;
    jcc_expected.reserve(16 * 6);
    for (std::uint8_t code = 0; code < 16; ++code) {
        jcc.jcc_rel32(static_cast<Condition>(code), 0);
        jcc_expected.push_back(0x0F);
        jcc_expected.push_back(static_cast<std::uint8_t>(0x80u + code));
        jcc_expected.insert(jcc_expected.end(), 4, 0x00);
    }
    g_w15_stats.instructions += jcc.instruction_count();
    return w15_expect_bytes(jcc.bytes(), jcc_expected, "w15 jcc table",
                            nullptr, nullptr);
}

// 可选冒烟：emitter 生成极简函数 → COFF 模板 → link.exe → 运行退出 0。
Status test_w15_coff_link_smoke() {
    codegen::X86Emitter emitter;
    emitter.push_r32(codegen::Reg::ebp);
    emitter.mov_r32_r32(codegen::Reg::ebp, codegen::Reg::esp);
    emitter.mov_r32_imm32(codegen::Reg::eax, 0);
    emitter.mov_r32_r32(codegen::Reg::esp, codegen::Reg::ebp);
    emitter.pop_r32(codegen::Reg::ebp);
    emitter.ret();

    codegen::MinimalTemplateOptions options;
    options.user_code = emitter.take();
    options.use_ecl_empty_code = false;
    auto generated = codegen::emit_minimal_object(options);
    if (!generated.ok()) return generated.status();

    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w15 smoke: cannot create temp directory");
    }
    const std::string object_path = common::path_join(directory, "w15.obj");
    const std::string exe_path = common::path_join(directory, "w15.exe");
    const std::string log_path = common::path_join(directory, "link.log");
    if (auto status =
            common::write_all(object_path, generated.value().object);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }

    link::LinkRequest request;
    request.object_path = object_path;
    request.output_path = exe_path;
    request.log_path = log_path;
    const link::LinkResult result = link::link_object(request);
    if (!result.started || result.exit_code != 0 ||
        result.unresolved_symbols != 0) {
        remove_directory_tree(directory);
        return fail("w15 smoke: link started=" +
                    std::to_string(result.started ? 1 : 0) + " exit=" +
                    std::to_string(result.exit_code) + " unresolved=" +
                    std::to_string(result.unresolved_symbols));
    }

    int exit_code = -1;
    const Status run_status = run_executable_checked(exe_path, exit_code);
    remove_directory_tree(directory);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail("w15 smoke: generated exe exit code " +
                    std::to_string(exit_code));
    }
    ++g_w15_stats.links;
    return {};
}

// W9：link.exe 调用超时。默认 300s；ECXX_LINK_TIMEOUT_SEC（整秒）覆盖，
// 空/非法/0 回退默认值，超大值截断到 DWORD 范围。
Status test_link_timeout_parse() {
    using link::parse_link_timeout_ms;
    if (parse_link_timeout_ms("") != 300000u) {
        return fail("link_timeout_parse: 默认值不是 300s（" +
                    std::to_string(parse_link_timeout_ms("")) + "ms）");
    }
    if (parse_link_timeout_ms(" 600 ") != 600000u) {
        return fail("link_timeout_parse: ` 600 ` 未解析为 600s");
    }
    if (parse_link_timeout_ms("1") != 1000u) {
        return fail("link_timeout_parse: `1` 未解析为 1s");
    }
    if (parse_link_timeout_ms("0") != 300000u ||
        parse_link_timeout_ms("abc") != 300000u ||
        parse_link_timeout_ms("-5") != 300000u) {
        return fail("link_timeout_parse: 空/非法/非正未回退默认值");
    }
    const std::uint32_t huge =
        parse_link_timeout_ms("999999999999999999999");
    if (huge == 0 || huge == 300000u) {
        return fail("link_timeout_parse: 超大值未截断到 DWORD 范围");
    }
    return {};
}

// W9（full-only）：真实超时路径 —— 用一个只 Sleep 的 fake linker，把
// ECXX_LINK_TIMEOUT_SEC 设为 1s，断言 link_object 在数秒内返回
// timed_out/exit=124 且诊断明确，不会挂 300s。
Status test_link_timeout_kills_process_tree() {
    std::string gxx;
    if (const char* env = std::getenv("ECXX_GXX");
        env != nullptr && *env != '\0' && common::path_exists(env)) {
        gxx = env;
    }
    if (gxx.empty() &&
        common::path_exists("D:\\soft\\mingw32\\bin\\g++.exe")) {
        gxx = "D:\\soft\\mingw32\\bin\\g++.exe";
    }
    if (gxx.empty()) return {};  // 无编译器：跳过（与 B79 同口径）

    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("link_timeout_kill: cannot create temp directory");
    }
    auto cleanup = [&]() { remove_directory_tree(directory); };
    const std::string source = common::path_join(directory, "hang.c");
    const std::string fake_linker = common::path_join(directory, "hang.exe");
    if (auto status = w19_write_file(
            source,
            "#include <windows.h>\n"
            "int main(void) { Sleep(30000); return 0; }\n");
        !status.ok()) {
        cleanup();
        return status;
    }
    int compile_code = -1;
    std::string compile_out;
    if (auto status = run_process_capture(
            gxx,
            {"-m32", "-O2", "-static", "-static-libgcc", "-o", fake_linker,
             source},
            compile_code, compile_out);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (compile_code != 0) {
        cleanup();
        return fail("link_timeout_kill: fake linker 编译失败: " +
                    compile_out);
    }

    // 保存/恢复环境变量（避免污染其余用例）。
    const char* const kEnv = "ECXX_LINK_TIMEOUT_SEC";
    std::string saved_env;
    const bool had_env = std::getenv(kEnv) != nullptr;
    if (had_env) saved_env = std::getenv(kEnv);
    _putenv("ECXX_LINK_TIMEOUT_SEC=1");

    link::LinkRequest request;
    request.object_path = common::path_join(directory, "no.obj");
    request.output_path = common::path_join(directory, "no.exe");
    request.log_path = common::path_join(directory, "link.log");
    request.paths.linker = fake_linker;
    const auto begin = std::chrono::steady_clock::now();
    const link::LinkResult result = link::link_object(request);
    const double elapsed_ms =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - begin)
            .count();

    if (had_env) {
        _putenv((std::string(kEnv) + "=" + saved_env).c_str());
    } else {
        _putenv((std::string(kEnv) + "=").c_str());
    }

    Status status;
    if (!result.started) {
        status = fail("link_timeout_kill: started=false");
    } else if (!result.timed_out) {
        status = fail("link_timeout_kill: timed_out=false");
    } else if (result.exit_code != 124) {
        status = fail("link_timeout_kill: exit_code=" +
                      std::to_string(result.exit_code) + "（期望 124）");
    } else if (result.output.find("超时") == std::string::npos ||
               result.output.find("ECXX_LINK_TIMEOUT_SEC") ==
                   std::string::npos) {
        status = fail("link_timeout_kill: 诊断不明确: " + result.output);
    } else if (elapsed_ms > 15000.0) {
        status = fail("link_timeout_kill: 超时未生效（elapsed=" +
                      std::to_string(elapsed_ms) + "ms）");
    }
    cleanup();
    return status;
}

// ---------- W16：真实 AST → 方法机器码 → 最小 exe ----------

W16Stats g_w16_stats;

bool w16_read_ecl_empty_ecode(std::vector<std::uint8_t>& bytes) {
    const std::string path = find_ecl_empty_object();
    if (path.empty()) return false;
    auto data = common::read_all(path);
    if (!data.ok()) return false;
    auto parsed = parse_coff_object(data.value());
    if (!parsed.ok()) return false;
    const std::size_t symbol = coff_find_symbol(parsed.value(), "ecode");
    if (symbol == static_cast<std::size_t>(-1)) return false;
    const std::int16_t section =
        parsed.value().symbols[symbol].section_number;
    if (section <= 0 ||
        static_cast<std::size_t>(section) > parsed.value().sections.size()) {
        return false;
    }
    const std::vector<std::uint8_t>& code =
        parsed.value().sections[static_cast<std::size_t>(section) - 1].data;
    if (code.size() < 17) return false;
    bytes.assign(code.begin(), code.begin() + 17);
    return true;
}

Status test_w16_ecode_bytes() {
    const std::string root = w16_repo_root();
    if (root.empty()) return fail("w16: repo root not found");
    const std::string probe = common::path_join(
        root, common::path_join(
                  "tools", common::path_join(
                               "harvest", common::path_join("probes",
                                                            "01_empty_a"))));
    ast::Program program;
    if (auto status = w16_load_txt_probe(probe, program); !status.ok()) {
        return status;
    }
    auto selected = codegen::find_startup_method(program);
    if (!selected.ok()) return selected.status();
    auto code = codegen::generate_method(
        program, program.methods[selected.value()], codegen::MethodLayout{});
    if (!code.ok()) return code.status();
    g_w16_stats.ecode_bytes = code.value().size();

    const std::span<const std::uint8_t> expected = codegen::ecl_empty_ecode();
    if (auto status = expect_bytes_equal(code.value(), expected,
                                         "w16 empty ecode bytes");
        !status.ok()) {
        return status;
    }

    std::vector<std::uint8_t> ecl;
    if (w16_read_ecl_empty_ecode(ecl)) {
        g_w16_stats.ecl_seen = true;
        g_w16_stats.ecl_identical =
            ecl.size() == code.value().size() &&
            std::memcmp(ecl.data(), code.value().data(), ecl.size()) == 0;
        if (!g_w16_stats.ecl_identical) {
            return fail("w16 ecode differs from ECL 01_empty_a.obj");
        }
    }
    return {};
}

Status test_w16_cli_empty() {
    const std::string root = w16_repo_root();
    if (root.empty()) return fail("w16: repo root not found");
    const std::string probe = common::path_join(
        root, common::path_join(
                  "tools", common::path_join(
                               "harvest", common::path_join("probes",
                                                            "01_empty_a"))));
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w16: cannot create temp directory");
    const std::string exe_path = common::path_join(directory, "empty.exe");

    auto result = run_cli({"exe", probe, exe_path});
    if (result.code != 0 ||
        !exe_build_ok(result.out)) {
        remove_directory_tree(directory);
        return fail("w16 exe empty failed code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    int exit_code = -1;
    const Status run_status = run_executable_checked(exe_path, exit_code);
    remove_directory_tree(directory);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail("w16 empty exe exit code " + std::to_string(exit_code));
    }
    g_w16_stats.empty_run = exit_code;
    ++g_w16_stats.links;
    return {};
}

Status test_w16_cli_console() {
    const std::string path = w16_console_path();
    if (path.empty()) return {};  // 样本不在本机：跳过，不误报失败。
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w16: cannot create temp directory");
    const std::string exe_path = common::path_join(directory, "console.exe");

    auto result = run_cli({"exe", path, exe_path});
    if (result.code != 0 ||
        !exe_build_ok(result.out)) {
        remove_directory_tree(directory);
        return fail("w16 exe console failed code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    int exit_code = -1;
    const Status run_status = run_executable_checked(exe_path, exit_code);
    remove_directory_tree(directory);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail("w16 console exe exit code " +
                    std::to_string(exit_code));
    }
    g_w16_stats.console_run = exit_code;
    ++g_w16_stats.links;
    return {};
}

Status test_w16_unsupported_statement() {
    // W19 起控制流已实现；改用仍未实现的 RawStmt 验证明确错误
    // （CLI 映射为退出码 6）。
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    ast::Stmt branch;
    branch.kind = ast::StmtKind::RawStmt;
    const ast::StmtId branch_id = builder.add_stmt(branch);
    const ast::StmtId branch_children[] = {branch_id};
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    block.kids = builder.add_stmt_children(branch_children);
    const ast::StmtId block_id = builder.add_stmt(block);
    ast::Method method;
    method.body = block_id;
    program.methods.push_back(method);

    auto code = codegen::generate_method(program, program.methods[0],
                                         codegen::MethodLayout{});
    if (code.ok()) return fail("w16 RawStmt was not rejected");
    if (code.status().message().find(
            "codegen not implemented for statement RawStmt") ==
        std::string::npos) {
        return fail("w16 RawStmt message: " + code.status().to_string());
    }

    // CallStmt：默认拒绝；显式 skip_call_statements 时跳过并生成 17B 空方法。
    ast::Program call_program;
    ast::AstBuilder call_builder(call_program.arena);
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    const ast::StmtId call_id = call_builder.add_stmt(call);
    const ast::StmtId call_children[] = {call_id};
    ast::Stmt call_block;
    call_block.kind = ast::StmtKind::Block;
    call_block.kids = call_builder.add_stmt_children(call_children);
    const ast::StmtId call_block_id = call_builder.add_stmt(call_block);
    ast::Method call_method;
    call_method.body = call_block_id;
    call_program.methods.push_back(call_method);

    auto rejected = codegen::generate_method(
        call_program, call_program.methods[0], codegen::MethodLayout{});
    if (rejected.ok()) return fail("w16 CallStmt was not rejected by default");

    codegen::MethodCodegenOptions options;
    options.skip_call_statements = true;
    auto skipped = codegen::generate_method(call_program,
                                            call_program.methods[0],
                                            codegen::MethodLayout{}, options,
                                            nullptr);
    if (!skipped.ok()) return skipped.status();
    if (auto status = expect_bytes_equal(
            skipped.value(), codegen::ecl_empty_ecode(),
            "w16 skipped CallStmt ecode");
        !status.ok()) {
        return status;
    }
    g_w16_stats.reject_ok = true;
    return {};
}

// ---------- W17：表达式/变量/全局变量真实执行 ----------







ast::ExprId w17_unary(ast::AstBuilder& builder, std::uint16_t op,
                      ast::ExprId operand) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::Unary;
    expr.u16a = op;
    const ast::ExprId kids[] = {operand};
    expr.kids = builder.add_expr_children(kids);
    return builder.add_expr(expr);
}







// R14-3：JIT 调用包装。ecxx/ECL 生成的方法**不保存** callee-saved 的
// ebx/esi/edi（ECL OBJ 同样只把这三个寄存器当草稿；见 n1ub 探针用例）。
// 测试进程的 GNU C++ 调用方按 i386 Windows ABI 假定被调函数保存它们，
// 可能在寄存器里放活值；直接 `call <memory.code>` 会被生成码破坏，随后
// 在 W17JitMemory 析构等位置出现 this/栈槽损坏的 SIGSEGV（R14-3 施工中
// 实测：ecx=3 调析构）。包装器保存/恢复 ebx/esi/edi，并按 cdecl 原样
// 转发实参（与 crt 的 `int (*)()` 直接调用 ABI 相同，仅多保存三个寄存器）。
// R14-5：slot1 克隆 helper 按 ECL ABI 以 EAX 传入源对象、EAX 返回新块。
extern "C" double ecxx_jit_invoke_d(void* fn);
// C24-7：按 `push a; push b; push c; call fn` 调用 `ret 12` 的槽桩，
// 验证槽桩确实清理 12B 形参并返回 0（栈不平衡会破坏 callee-saved）。


// JIT 用的 krnln 堆函数替身：_krnl_MMalloc/_krnl_MFree 是 cdecl，
// 阶段 3 的顶层结构变量在序言/尾声调用它们。
// R14-5：记录最近一次释放的指针，供 vtable 外部探针确认释放的是文本成员
// 而不是对象块本身（对象块由调用方释放）。



// 数组命令替身：重定义/清除只用 MMalloc/MFree；加入成员额外用
// MOtherHelp(COW，非 const 块 no-op) 与 MRealloc(old, size)。EAX 里的
// op 是 ecxx 私有调用约定，替身忽略即可。


// Variant 命令替身（cdecl，krnln 命令 fn(pRet, argc, args) ABI）：
// 608 Copy 的 args[0].lo=目标 16B、args[1].lo=源；609 Clear 的 args[0].lo。

// N1-UB 寄存器不变式探针：以哨兵值装载 EBX/ESI/EDI，调用生成方法后把
// 调用后的值写入 out[3..5]（out[0..2] 为调用前哨兵），随后恢复宿主原值。
// 生成代码若破坏 callee-saved 寄存器，前后两组值不同。
extern "C" int ecxx_n1ub_call_probe(int (*fn)(), std::uint32_t* out);
#if defined(__i386__)
asm(
    ".text\n"
    ".globl _ecxx_n1ub_call_probe\n"
    "_ecxx_n1ub_call_probe:\n"
    "\tpushl %ebp\n"
    "\tmovl %esp, %ebp\n"
    "\tpushl 12(%ebp)\n"          // out
    "\tpushl %ebx\n"
    "\tpushl %esi\n"
    "\tpushl %edi\n"              // [esp]=edi_old,+4=esi_old,+8=ebx_old,+12=out
    "\tmovl 8(%ebp), %ecx\n"      // fn
    "\tmovl $0x11111111, %ebx\n"
    "\tmovl $0x22222222, %esi\n"
    "\tmovl $0x33333333, %edi\n"
    "\tmovl 12(%esp), %edx\n"
    "\tmovl %ebx, 0(%edx)\n"
    "\tmovl %esi, 4(%edx)\n"
    "\tmovl %edi, 8(%edx)\n"
    "\tcall *%ecx\n"
    "\tmovl 12(%esp), %edx\n"
    "\tmovl %ebx, 12(%edx)\n"
    "\tmovl %esi, 16(%edx)\n"
    "\tmovl %edi, 20(%edx)\n"
    "\tpopl %edi\n"
    "\tpopl %esi\n"
    "\tpopl %ebx\n"
    "\taddl $4, %esp\n"
    "\tpopl %ebp\n"
    "\tret\n");
#else
extern "C" int ecxx_n1ub_call_probe(int (*fn)(), std::uint32_t* out) {
    (void)fn;
    if (out != nullptr) std::memset(out, 0, 6 * sizeof(std::uint32_t));
    return 0;
}
#endif

// `到文本`（krnln 命令 90，_krnln_fnStr）JIT 替身：返回一个新分配的
// 文本串（NUL 结尾；调用方按 Owned 深拷贝后 MFree）。





// 批 3i：ECL 的 `＼`/`％` 运算符实现（krnln 命令 17/18）。
// fn(pRet, argc, args) cdecl；args[0]=被除数，args[1]=除数，double MDATA。


// `读属性`（命令 593）替身：返回一个 16B、vt=VT_I4(0) 的 VARIANT 块，
// 指针写入 pRet.lo —— 与 krnln com.obj RunCom 的返回协议一致。

// 空数组/越界访问的运行期错误路径（正常用例不应触发）。



// R21-C1：`_krnl_MCallDllCmd`（krnln ehelpfn+0x04）是 stdcall；
// 调用点先压 Win32 实参，再 `mov eax,index; call`，索引在 eax。
// 该替身只覆盖 r21 DLL 数组探针（单个 array 实参），记录首实参指针。


// 批 3（R）：库命令 receive-var 的 JIT 替身（krnln 171 读入数据，第二参
// state bit4 = AS_RECEIVE_VAR_OR_ARRAY）。记录 MDATA {lo,hi,dt}；第一次
// 调用（标量接收槽）向 lo 写 marker，供方法返回验证写回。


// 批 3（G）：窗口程序集目标方法的 JIT 替身。调用方平坦调用（无 receiver /
// 无实参），返回值即 marker。

// 组件型支持库对象返回值 ABI（EDX:EAX = {obj,unit}）的 JIT 替身。
// i386 下 64 位整数返回就是 EDX:EAX（EAX=低 dword=obj、EDX=高=unit）。





// 按值组件形参记录替身：调用方先压 unit 后压 obj，故 obj 在 [esp]、
// unit 在 [esp+4]（cdecl 参数从左到右即 obj、unit）。

// C9-2 项 1：组件 `参考` 形参的 JIT 替身。ecxx 内部 ABI 传 4B 地址，
// 指向调用方 8B 组件槽；被调方解引用一次取 {obj,unit}，再按 i386 的
// 64 位返回约定回传 EDX:EAX（验证调用方物化的帧临时内容正确）。
// N6-A：额外记录收到的地址与两个 dword，用于断言“省略实参传的是指向
// 清零 8B 临时的地址（非 NULL）”。


// C9-2 项 3：eDB `记录集.取连接`(13) 的 JIT 替身。ECL 实测库只写 pRet
// 的 lo/hi，dt 保持 0，不分配块、调用方不释放（借用句柄）。


// 库命令替身（静态 cdecl fn(pRet, argc, args)）：记录 MDATA 数组。


// R21-R3 Fix B：eDB `记录集.关闭()` 成员命令替身（cdecl ECL ABI）。
// 记录 {lo,hi,dt} 与 argc，用于断言组件字段接收者的 MDATA 来自 8B 槽。


// 组件型支持库对象属性读写的 JIT 替身（cdecl，ECL ABI）。
// MReadProperty(obj, unit, propIdx, -1)；MWriteProperty(obj, unit,
// propIdx, -1, value_lo, value_hi)。







Status w17_run_double(ast::Program& program, double& result) {
    codegen::GeneratedMethod generated;
    codegen::ProgramDataLayout layout;
    if (auto status = w17_generate(program, generated, layout); !status.ok()) {
        return status;
    }
    W17JitMemory memory;
    if (auto status = w17_prepare(generated, layout, memory);
        !status.ok()) {
        return status;
    }
    result = ecxx_jit_invoke_d(memory.code);
    return {};
}

// 长整数返回值在 EDX:EAX（ECL id64 ABI）。

// 1) 返回 (1 + 2 * 3) → 7
Status test_w17_constant_expression() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const ast::ExprId one = w17_int_literal(builder, 1);
    const ast::ExprId two = w17_int_literal(builder, 2);
    const ast::ExprId three = w17_int_literal(builder, 3);
    const ast::ExprId product = w17_binary(builder, 15, two, three);
    const ast::ExprId sum = w17_binary(builder, 19, one, product);
    const ast::StmtId ret = w17_return(builder, sum);
    const ast::StmtId body = w17_block(builder, {ret});
    ast::Method method;
    method.name = builder.intern("main");
    method.tag = 0x01000001u;
    method.ret_type = 0x80000301u;  // 整数型
    method.body = body;
    program.methods.push_back(method);

    int result = -1;
    if (auto status = w17_run_int(program, result); !status.ok()) {
        return status;
    }
    if (result != 7) {
        return fail("w17 expr: expected 7, got " + std::to_string(result));
    }
    g_w17_stats.arithmetic_result = result;
    ++g_w17_stats.expr_cases;
    return {};
}

// 2) a ＝ 10; a ＝ a * 2 + 1; 返回 (a) → 21
Status test_w17_locals() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const std::uint32_t tag = 0x02000001u;
    program.vars.push_back(w17_var_decl(builder, tag, 0x80000301u, "a"));

    const ast::ExprId a = w17_variable(builder, tag);
    const ast::StmtId first = w17_assign(builder, a, w17_int_literal(builder, 10));
    const ast::ExprId twice = w17_binary(builder, 15, a, w17_int_literal(builder, 2));
    const ast::ExprId plus_one = w17_binary(builder, 19, twice,
                                            w17_int_literal(builder, 1));
    const ast::StmtId second = w17_assign(builder, a, plus_one);
    const ast::StmtId ret = w17_return(builder, a);
    const ast::StmtId body = w17_block(builder, {first, second, ret});

    ast::Method method;
    method.name = builder.intern("main");
    method.tag = 0x01000001u;
    method.ret_type = 0x80000301u;
    method.body = body;
    method.locals = ast::Range{0, 1};
    program.methods.push_back(method);

    int result = -1;
    if (auto status = w17_run_int(program, result); !status.ok()) {
        return status;
    }
    if (result != 21) {
        return fail("w17 locals: expected 21, got " + std::to_string(result));
    }
    g_w17_stats.locals_result = result;
    ++g_w17_stats.expr_cases;
    ++g_w17_stats.local_cases;
    return {};
}

// 2b) 参数：返回 (x * 3 + 1)，以 x=10 调用 → 31
Status test_w17_params() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const std::uint32_t tag = 0x02000003u;
    program.vars.push_back(w17_var_decl(builder, tag, 0x80000301u, "x"));
    const ast::ExprId x = w17_variable(builder, tag);
    const ast::ExprId product = w17_binary(builder, 15, x,
                                           w17_int_literal(builder, 3));
    const ast::ExprId sum = w17_binary(builder, 19, product,
                                       w17_int_literal(builder, 1));
    const ast::StmtId ret = w17_return(builder, sum);
    const ast::StmtId body = w17_block(builder, {ret});
    ast::Method method;
    method.name = builder.intern("main");
    method.tag = 0x01000001u;
    method.ret_type = 0x80000301u;
    method.body = body;
    method.params = ast::Range{0, 1};
    program.methods.push_back(method);

    int result = -1;
    if (auto status = w17_run_int_arg(program, 10, result); !status.ok()) {
        return status;
    }
    if (result != 31) {
        return fail("w17 params: expected 31, got " + std::to_string(result));
    }
    ++g_w17_stats.expr_cases;
    return {};
}

// 3) 双精度局部变量：d ＝ 1 + 2.5; d ＝ d + 0.5; 返回 (d) → 4.0
Status test_w17_double_mixed() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const std::uint32_t tag = 0x02000002u;
    program.vars.push_back(w17_var_decl(builder, tag, 0x80000601u, "d"));
    const ast::ExprId d = w17_variable(builder, tag);
    const ast::ExprId first_sum = w17_binary(builder, 19,
                                             w17_int_literal(builder, 1),
                                             w17_double_literal(builder, 2.5));
    const ast::StmtId first = w17_assign(builder, d, first_sum);
    const ast::ExprId second_sum = w17_binary(
        builder, 19, d, w17_double_literal(builder, 0.5));
    const ast::StmtId second = w17_assign(builder, d, second_sum);
    const ast::StmtId ret = w17_return(builder, d);
    const ast::StmtId body = w17_block(builder, {first, second, ret});
    ast::Method method;
    method.name = builder.intern("main");
    method.tag = 0x01000001u;
    method.ret_type = 0x80000601u;  // 双精度小数型
    method.body = body;
    method.locals = ast::Range{0, 1};
    program.methods.push_back(method);

    double result = 0.0;
    if (auto status = w17_run_double(program, result); !status.ok()) {
        return status;
    }
    if (std::fabs(result - 4.0) > 1e-9) {
        return fail("w17 double: expected 4.0, got " +
                    std::to_string(result));
    }
    g_w17_stats.double_result = result;
    ++g_w17_stats.expr_cases;
    ++g_w17_stats.local_cases;
    return {};
}

// 3b) 单条运算符冒烟：负/取反/位与/比较/且或/整除/求余。
Status test_w17_operators() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const ast::ExprId neg = w17_unary(builder, 21, w17_int_literal(builder, 5));
    const ast::ExprId bit_and = w17_core_call(
        builder, 49,
        {w17_int_literal(builder, 6), w17_int_literal(builder, 3)});
    const ast::ExprId left = w17_binary(builder, 19, neg, bit_and);  // -3
    const ast::ExprId less = w17_binary(builder, 40,
                                        w17_int_literal(builder, 1),
                                        w17_int_literal(builder, 2));
    const ast::ExprId equal = w17_binary(builder, 38,
                                         w17_int_literal(builder, 0),
                                         w17_int_literal(builder, 0));
    const ast::ExprId both = w17_binary(builder, 45, less, equal);
    const ast::ExprId either = w17_binary(builder, 46, both,
                                          w17_int_literal(builder, 0));
    const ast::ExprId product = w17_binary(builder, 15, left, either);
    const ast::ExprId remainder = w17_binary(builder, 18,
                                             w17_int_literal(builder, 7),
                                             w17_int_literal(builder, 4));
    const ast::ExprId not_one = w17_core_call(
        builder, 47, {w17_int_literal(builder, 1)});
    const ast::ExprId first_sum = w17_binary(builder, 19, product,
                                             remainder);
    const ast::ExprId second_sum = w17_binary(builder, 19, first_sum,
                                              not_one);
    const ast::ExprId double_less = w17_binary(
        builder, 40, w17_double_literal(builder, 1.5),
        w17_double_literal(builder, 2.0));
    const ast::ExprId result = w17_binary(builder, 19, second_sum,
                                          double_less);
    const ast::StmtId ret = w17_return(builder, result);
    const ast::StmtId body = w17_block(builder, {ret});
    ast::Method method;
    method.name = builder.intern("main");
    method.tag = 0x01000001u;
    method.ret_type = 0x80000301u;
    method.body = body;
    program.methods.push_back(method);

    int value = -1;
    if (auto status = w17_run_int(program, value); !status.ok()) {
        return status;
    }
    if (value != 1) {
        return fail("w17 operators: expected 1, got " +
                    std::to_string(value));
    }
    ++g_w17_stats.expr_cases;
    return {};
}

// 4)（可选）全局变量：g ＝ 5; g ＝ g + 2; 返回 (g) → 7
Status test_w17_globals() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const std::uint32_t tag = 0x03000001u;
    program.vars.push_back(w17_var_decl(builder, tag, 0x80000301u, "g"));
    program.globals = ast::Range{0, 1};

    const ast::ExprId g = w17_variable(builder, tag);
    const ast::StmtId first = w17_assign(builder, g, w17_int_literal(builder, 5));
    const ast::ExprId plus_two = w17_binary(builder, 19, g,
                                            w17_int_literal(builder, 2));
    const ast::StmtId second = w17_assign(builder, g, plus_two);
    const ast::StmtId ret = w17_return(builder, g);
    const ast::StmtId body = w17_block(builder, {first, second, ret});

    ast::Method method;
    method.name = builder.intern("main");
    method.tag = 0x01000001u;
    method.ret_type = 0x80000301u;
    method.body = body;
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    if (layout.value().variables.size() != 1) {
        return fail("w17 globals: data layout variable count != 1");
    }

    int result = -1;
    if (auto status = w17_run_int(program, result); !status.ok()) {
        return status;
    }
    if (result != 7) {
        return fail("w17 globals: expected 7, got " + std::to_string(result));
    }
    g_w17_stats.global_result = result;
    ++g_w17_stats.expr_cases;
    ++g_w17_stats.global_cases;
    return {};
}

// 性能：生成 <10ms/方法（含类型推断与机器码发射）。
Status test_w17_bench() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const std::uint32_t tag = 0x02000001u;
    program.vars.push_back(w17_var_decl(builder, tag, 0x80000301u, "a"));
    const ast::ExprId a = w17_variable(builder, tag);
    const ast::StmtId first = w17_assign(builder, a, w17_int_literal(builder, 10));
    const ast::ExprId twice = w17_binary(builder, 15, a, w17_int_literal(builder, 2));
    const ast::ExprId plus_one = w17_binary(builder, 19, twice,
                                            w17_int_literal(builder, 1));
    const ast::StmtId second = w17_assign(builder, a, plus_one);
    const ast::StmtId body = w17_block(builder, {first, second, w17_return(builder, a)});
    ast::Method method;
    method.name = builder.intern("main");
    method.tag = 0x01000001u;
    method.ret_type = 0x80000301u;
    method.body = body;
    method.locals = ast::Range{0, 1};
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    constexpr int kIterations = 200;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < kIterations; ++i) {
        auto generated = codegen::generate_method_ex(
            program, program.methods[0], layout.value());
        if (!generated.ok()) return generated.status();
    }
    const double elapsed = std::chrono::duration<double, std::milli>(
                               std::chrono::steady_clock::now() - start)
                               .count();
    g_w17_stats.bench_ms = elapsed / kIterations;
    if (g_w17_stats.bench_ms >= 10.0) {
        return fail("w17 bench: " +
                    std::to_string(g_w17_stats.bench_ms) + "ms/method");
    }
    return {};
}

// ---------- W22：支持库对象成员（元素型/组件型） ----------

// 生成启动方法（init_global_arrays=true）：验证全局元素型对象的
// MMalloc/清零/默认值与退出前析构释放。


// 元素型对象（eGrid 表格按钮 = 0x00020003）：
//   - 合成 28B 全 4B 块布局（7 个元素，成员 TAG=元素下标+1）；
//   - 局部序言 MMalloc/清零/m_nDefault，尾声 MFree；
//   - `对象.成员` 直接内存读写（ECL 实测，无 MRead/MWriteProperty）。
// JIT 验证 按钮ID/宽度 写入与默认颜色读取（不依赖运行期 .fne）。
Status test_w22_support_object_member_element() {
    if (auto loaded = libmeta::load_library("eGrid"); !loaded.ok()) {
        return {};  // 本机缺少 eGrid.fne：跳过（其他用例已覆盖 skip 口径）。
    }
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kButtonType = 0x00020003u;  // eGrid 表格按钮
    constexpr std::uint32_t kGlobalTag = 0x03000101u;
    constexpr std::uint32_t kButtonTag = 0x03000102u;
    constexpr std::uint32_t kValueTag = 0x03000103u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eGrid"));
    program.vars.push_back(
        w17_var_decl(builder, kGlobalTag, kButtonType, "gbtn"));
    program.vars.push_back(
        w17_var_decl(builder, kButtonTag, kButtonType, "btn"));
    program.vars.push_back(w17_var_decl(builder, kValueTag, kInt, "x"));
    program.globals = ast::Range{0, 1};

    const auto layout_result = codegen::build_program_data_layout(program);
    if (!layout_result.ok()) return layout_result.status();
    const codegen::ProgramDataLayout& layout = layout_result.value();

    const codegen::StructLayout* structure =
        layout.find_struct(kButtonType);
    if (structure == nullptr) {
        return fail("w22_support_object_member: 合成元素布局缺失");
    }
    if (structure->size != 28 || structure->fields.size() != 7 ||
        !structure->from_support_element) {
        return fail("w22_support_object_member: 布局 size=" +
                    std::to_string(structure->size) + " fields=" +
                    std::to_string(structure->fields.size()));
    }
    const struct {
        std::uint32_t tag;
        std::uint32_t offset;
    } kFields[] = {{1, 0}, {2, 4}, {4, 12}, {7, 24}};
    for (const auto& expected : kFields) {
        const codegen::StructField* field =
            structure->field_by_tag(expected.tag);
        if (field == nullptr || field->offset != expected.offset ||
            field->size != 4) {
            return fail("w22_support_object_member: 元素 tag " +
                        std::to_string(expected.tag) + " 偏移错误");
        }
    }
    if (structure->defaults.size() != 3 ||
        structure->defaults[0].offset != 16 ||
        structure->defaults[0].value != 0xFF000000u ||
        structure->defaults[1].offset != 20 ||
        structure->defaults[1].value != 0xFFFFFFFFu ||
        structure->defaults[2].offset != 24 ||
        structure->defaults[2].value != 0xFF000000u) {
        return fail("w22_support_object_member: 元素默认值不符合 ECL");
    }
    const codegen::DataVariable* global = layout.find(kGlobalTag);
    if (global == nullptr || !global->is_struct || global->size != 4 ||
        global->struct_size != 28) {
        return fail("w22_support_object_member: 全局元素对象槽布局错误");
    }

    const ast::ExprId btn = w17_variable(builder, kButtonTag);
    const ast::ExprId value = w17_variable(builder, kValueTag);
    const ast::ExprId id = w22_member(builder, kButtonTag, 2);      // 按钮ID
    const ast::ExprId width = w22_member(builder, kButtonTag, 4);   // 宽度
    const ast::ExprId text_color = w22_member(builder, kButtonTag, 5);
    // 全局元素型对象（启动序言构造）：背景颜色默认值 -1。
    const ast::ExprId global_back = w22_member(builder, kGlobalTag, 6);
    const ast::ExprId border_color = w22_member(builder, kButtonTag, 7);
    const ast::StmtId write_id =
        w17_assign(builder, id, w17_int_literal(builder, 5));
    const ast::StmtId write_width =
        w17_assign(builder, width, w17_int_literal(builder, 66));
    const ast::StmtId read_id = w17_assign(builder, value, id);
    // x + 宽度 + (文本颜色+16777216) + (背景颜色+1) + (边框颜色+16777216)
    // 默认值按下 ECL：-16777216 / -1 / -16777216，后三项均为 0。
    const ast::ExprId sum1 =
        w17_binary(builder, 19, value, width);
    const ast::ExprId tc_fix = w17_binary(
        builder, 19, text_color, w17_int_literal(builder, 16777216));
    const ast::ExprId bc_fix = w17_binary(
        builder, 19, global_back, w17_int_literal(builder, 1));
    const ast::ExprId ec_fix = w17_binary(
        builder, 19, border_color, w17_int_literal(builder, 16777216));
    const ast::ExprId sum2 = w17_binary(builder, 19, sum1, tc_fix);
    const ast::ExprId sum3 = w17_binary(builder, 19, sum2, bc_fix);
    const ast::ExprId sum4 = w17_binary(builder, 19, sum3, ec_fix);
    const ast::StmtId ret = w17_return(builder, sum4);
    const ast::StmtId body =
        w17_block(builder, {write_id, write_width, read_id, ret});

    ast::Method method;
    method.name = builder.intern("main");
    method.tag = 0x01000001u;
    method.ret_type = kInt;
    method.body = body;
    method.locals = ast::Range{1, 2};
    program.methods.push_back(method);
    (void)btn;

    int result = -1;
    if (auto status = w22_run_int_with_globals(program, result);
        !status.ok()) {
        return status;
    }
    if (result != 71) {
        return fail("w22_support_object_member: 期望 71，实际 " +
                    std::to_string(result) +
                    "（成员读写或默认值错误）");
    }
    return {};
}

// 组件型对象（eDB 记录集 = 0x00020002）：8B 槽 {obj,unit}；属性读写走
// MReadProperty(obj,unit,tag-1,-1) / MWriteProperty(...)。JIT 用替身记录
// 实参，断言 ABI 序列（ECL 实测 proj_edb2/proj_edb4）。
Status test_w22_support_object_member_component() {
    if (auto loaded = libmeta::load_library("eDB"); !loaded.ok()) {
        return {};  // 本机缺少 eDB.fne：跳过。
    }
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kRecordSetType = 0x00020002u;  // eDB 记录集
    constexpr std::uint32_t kGlobalTag = 0x03000201u;
    constexpr std::uint32_t kRecordSetTag = 0x03000202u;
    constexpr std::uint32_t kValueTag = 0x03000203u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));
    program.vars.push_back(
        w17_var_decl(builder, kGlobalTag, kRecordSetType, "grs"));
    program.vars.push_back(
        w17_var_decl(builder, kRecordSetTag, kRecordSetType, "rs"));
    program.vars.push_back(w17_var_decl(builder, kValueTag, kInt, "n"));
    program.globals = ast::Range{0, 1};

    const auto layout_result = codegen::build_program_data_layout(program);
    if (!layout_result.ok()) return layout_result.status();
    const codegen::DataVariable* global =
        layout_result.value().find(kGlobalTag);
    if (global == nullptr || !global->is_component || global->size != 8) {
        return fail(
            "w22_support_object_member_component: 组件对象全局槽不是 8B");
    }

    g_w22_prop_read_count = 0;
    g_w22_prop_write_count = 0;
    const ast::ExprId rs = w17_variable(builder, kRecordSetTag);
    const ast::ExprId value = w17_variable(builder, kValueTag);
    const ast::ExprId count = w22_member(builder, kRecordSetTag, 0x0B);
    const ast::ExprId left = w22_member(builder, kRecordSetTag, 1);
    const ast::StmtId read_count = w17_assign(builder, value, count);
    const ast::StmtId write_left =
        w17_assign(builder, left, w17_int_literal(builder, 4));
    const ast::StmtId ret = w17_return(builder, value);
    const ast::StmtId body =
        w17_block(builder, {read_count, write_left, ret});

    ast::Method method;
    method.name = builder.intern("main");
    method.tag = 0x01000001u;
    method.ret_type = kInt;
    method.body = body;
    method.locals = ast::Range{1, 2};
    program.methods.push_back(method);
    (void)rs;

    int result = -1;
    if (auto status = w17_run_int(program, result); !status.ok()) {
        return status;
    }
    if (result != 42) {
        return fail("w22_support_object_member_component: 属性读结果 " +
                    std::to_string(result) + " != 42");
    }
    if (g_w22_prop_read_count != 1 || g_w22_prop_read_obj != 0 ||
        g_w22_prop_read_unit != 0 || g_w22_prop_read_index != 10 ||
        g_w22_prop_read_flag != -1) {
        return fail(
            "w22_support_object_member_component: MReadProperty 实参不符 "
            "(obj=" + std::to_string(g_w22_prop_read_obj) + " unit=" +
            std::to_string(g_w22_prop_read_unit) + " prop=" +
            std::to_string(g_w22_prop_read_index) + " flag=" +
            std::to_string(g_w22_prop_read_flag) + ")");
    }
    if (g_w22_prop_write_count != 1 || g_w22_prop_write_obj != 0 ||
        g_w22_prop_write_unit != 0 || g_w22_prop_write_index != 0 ||
        g_w22_prop_write_flag != -1 || g_w22_prop_write_lo != 4 ||
        g_w22_prop_write_hi != 0) {
        return fail(
            "w22_support_object_member_component: MWriteProperty 实参不符 "
            "(obj=" + std::to_string(g_w22_prop_write_obj) + " unit=" +
            std::to_string(g_w22_prop_write_unit) + " prop=" +
            std::to_string(g_w22_prop_write_index) + " flag=" +
            std::to_string(g_w22_prop_write_flag) + " lo=" +
            std::to_string(g_w22_prop_write_lo) + " hi=" +
            std::to_string(g_w22_prop_write_hi) + ")");
    }
    return {};
}

// ---------- W20c1：ECL 结构/类成员槽宽（4B/8B） ----------




// 任意基址表达式的成员访问（组件字段属性链 p.记录成员.左边）。

// 数组常量下标 arr[i]（1 基）。

// 核心命令语句（无接收者），如 重定义数组/加入成员/清除数组。
ast::StmtId w22_core_stmt(ast::AstBuilder& builder, std::uint32_t op,
                          const std::vector<ast::ExprId>& args) {
    ast::Ref ref;
    ref.kind = ast::RefKind::Core;
    ref.tag = op;
    ref.name = builder.intern("core#" + std::to_string(op));
    ref.bound = 1;
    ast::Stmt stmt;
    stmt.kind = ast::StmtKind::CallStmt;
    stmt.ref = builder.add_ref(ref);
    stmt.kids = builder.add_expr_children(args);
    return builder.add_stmt(stmt);
}

// 组件型支持库对象作为结构/类字段/成员数组元素：
//   ECL 1.2.5.7 反汇编实测（docs/reference/support-object-field-layout.md）：
//   结构成员 8B {obj,unit} 紧凑 4B 对齐；类实例 +0 有 4B 头、组件成员 8B；
//   组件元素成员数组槽仍 4B、元素步长 8B、整块零初始化且不析构元素。
Status test_w22_component_field_layout() {
    if (auto loaded = libmeta::load_library("eDB"); !loaded.ok()) {
        return {};  // 本机缺少 eDB.fne：跳过。
    }
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kRecordSetType = 0x00020002u;  // eDB 记录集
    constexpr std::uint32_t kStructTag = 0x04000101u;
    constexpr std::uint32_t kClassTag = 0x49000101u;
    constexpr std::uint32_t kA = 0x03000101u;
    constexpr std::uint32_t kComp = 0x03000102u;
    constexpr std::uint32_t kB = 0x03000103u;
    constexpr std::uint32_t kArr = 0x03000104u;
    constexpr std::uint32_t kC = 0x03000105u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));
    w20c1_add_type(program, builder, kStructTag, "探针",
                   {{kA, kInt, "甲"},
                    {kComp, kRecordSetType, "记录成员"},
                    {kB, kInt, "乙"},
                    {kArr, kRecordSetType, "记录数组"},
                    {kC, kInt, "丙"}});
    // 成员数组：dims=1、长度 3（组件型元素步长应为 8B）。
    for (ast::VarDecl& decl : program.vars) {
        if (decl.tag == kArr) {
            decl.dims = 1;
            const std::uint32_t lengths[] = {3};
            decl.dim_lens = builder.add_dim_lens(lengths);
        }
    }
    // 类程序集：实例 +0 运行期头，组件成员同样 8B。
    const std::uint32_t class_begin =
        static_cast<std::uint32_t>(program.vars.size());
    constexpr std::uint32_t kCA = 0x03000201u;
    constexpr std::uint32_t kCComp = 0x03000202u;
    constexpr std::uint32_t kCB = 0x03000203u;
    constexpr std::uint32_t kCArr = 0x03000204u;
    program.vars.push_back(w17_var_decl(builder, kCA, kInt, "甲"));
    program.vars.push_back(
        w17_var_decl(builder, kCComp, kRecordSetType, "记录成员"));
    program.vars.push_back(w17_var_decl(builder, kCB, kInt, "乙"));
    program.vars.push_back(
        w17_var_decl(builder, kCArr, kRecordSetType, "记录数组"));
    for (ast::VarDecl& decl : program.vars) {
        if (decl.tag == kCArr) {
            decl.dims = 1;
            const std::uint32_t lengths[] = {2};
            decl.dim_lens = builder.add_dim_lens(lengths);
        }
    }
    ast::Assembly assembly;
    assembly.name = builder.intern("探针类");
    assembly.tag = kClassTag;
    assembly.members = ast::Range{class_begin, 4};
    program.assemblies.push_back(assembly);

    const auto layout_result = codegen::build_program_data_layout(program);
    if (!layout_result.ok()) return layout_result.status();
    const codegen::ProgramDataLayout& layout = layout_result.value();
    if (!layout.warnings.empty()) {
        return fail("w22_component_field_layout: 不应再有布局警告");
    }
    const codegen::StructLayout* structure = layout.find_struct(kStructTag);
    if (structure == nullptr) {
        return fail("w22_component_field_layout: 结构布局缺失");
    }
    const struct {
        std::uint32_t tag;
        std::uint32_t offset;
        std::uint32_t size;
    } kExpected[] = {{kA, 0, 4}, {kComp, 4, 8}, {kB, 12, 4},
                     {kArr, 16, 4}, {kC, 20, 4}};
    for (const auto& item : kExpected) {
        const codegen::StructField* field =
            structure->field_by_tag(item.tag);
        if (field == nullptr || field->offset != item.offset ||
            field->size != item.size) {
            return fail("w22_component_field_layout: 结构成员偏移/槽宽错误 "
                        "tag=" + std::to_string(item.tag));
        }
    }
    const codegen::StructField* component =
        structure->field_by_tag(kComp);
    if (component == nullptr || !component->is_component) {
        return fail("w22_component_field_layout: 组件字段缺少 is_component");
    }
    const codegen::StructField* array = structure->field_by_tag(kArr);
    if (array == nullptr || !array->array_element_is_component ||
        array->array_element_size != 8 || array->array_element_count != 3) {
        return fail("w22_component_field_layout: 组件数组元素步长/数量错误");
    }
    if (structure->size != 24) {
        return fail("w22_component_field_layout: 结构块大小 " +
                    std::to_string(structure->size) + " != 24");
    }

    const codegen::ClassLayout* klass = layout.find_class(kClassTag);
    if (klass == nullptr) {
        return fail("w22_component_field_layout: 类布局缺失");
    }
    const codegen::StructField* ca = klass->field_by_tag(kCA);
    const codegen::StructField* cc = klass->field_by_tag(kCComp);
    const codegen::StructField* cb = klass->field_by_tag(kCB);
    const codegen::StructField* carr = klass->field_by_tag(kCArr);
    if (ca == nullptr || cc == nullptr || cb == nullptr || carr == nullptr ||
        ca->offset != 4 || cc->offset != 8 || cc->size != 8 ||
        !cc->is_component || cb->offset != 16 || carr->offset != 20 ||
        !carr->array_element_is_component ||
        carr->array_element_size != 8 || klass->size != 24) {
        return fail("w22_component_field_layout: 类组件字段布局错误 "
                    "(size=" + std::to_string(klass->size) + ")");
    }
    return {};
}

// R21-R3 Fix A：krnln high=1 的 LDT_WIN_UNIT（组合框 0x0001000E）在
// 结构/类字段与成员数组中同样占 8B {obj,unit}（ECL OBJ 实测
// tmp/r21-r3/probe3/probe4）。元素型（字体）/内置类型（字节集/日期）
// 不变；菜单 0x00010003 保留 8B 特例。
Status test_w22_component_field_layout_krnln() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过。
    }
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kCombo = 0x0001000Eu;   // 组合框
    constexpr std::uint32_t kFont = 0x00010004u;    // 字体（元素型）
    constexpr std::uint32_t kMenu = 0x00010003u;    // 菜单（无 bit6 特例）
    constexpr std::uint32_t kBinary = 0x80000005u;  // 字节集
    constexpr std::uint32_t kDate = 0x80000003u;    // 日期时间型
    constexpr std::uint32_t kStructTag = 0x04000401u;
    constexpr std::uint32_t kClassTag = 0x49000401u;
    constexpr std::uint32_t kA = 0x03000801u;
    constexpr std::uint32_t kComp = 0x03000802u;
    constexpr std::uint32_t kB = 0x03000803u;
    constexpr std::uint32_t kArr = 0x03000804u;
    constexpr std::uint32_t kFontField = 0x03000805u;
    constexpr std::uint32_t kMenuField = 0x03000806u;
    constexpr std::uint32_t kBinField = 0x03000807u;
    constexpr std::uint32_t kDateField = 0x03000808u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStructTag, "探针",
                   {{kA, kInt, "甲"},
                    {kComp, kCombo, "框成员"},
                    {kB, kInt, "乙"},
                    {kArr, kCombo, "框数组"},
                    {kFontField, kFont, "字体成员"},
                    {kMenuField, kMenu, "菜单成员"},
                    {kBinField, kBinary, "字节集成员"},
                    {kDateField, kDate, "日期成员"}});
    for (ast::VarDecl& decl : program.vars) {
        if (decl.tag == kArr) {
            decl.dims = 1;
            const std::uint32_t lengths[] = {2};
            decl.dim_lens = builder.add_dim_lens(lengths);
        }
    }
    const std::uint32_t class_begin =
        static_cast<std::uint32_t>(program.vars.size());
    constexpr std::uint32_t kCA = 0x03000901u;
    constexpr std::uint32_t kCComp = 0x03000902u;
    constexpr std::uint32_t kCB = 0x03000903u;
    constexpr std::uint32_t kCArr = 0x03000904u;
    constexpr std::uint32_t kCFont = 0x03000905u;
    constexpr std::uint32_t kCMenu = 0x03000906u;
    constexpr std::uint32_t kCBin = 0x03000907u;
    constexpr std::uint32_t kCDate = 0x03000908u;
    program.vars.push_back(w17_var_decl(builder, kCA, kInt, "甲"));
    program.vars.push_back(w17_var_decl(builder, kCComp, kCombo, "框成员"));
    program.vars.push_back(w17_var_decl(builder, kCB, kInt, "乙"));
    program.vars.push_back(w17_var_decl(builder, kCArr, kCombo, "框数组"));
    program.vars.push_back(
        w17_var_decl(builder, kCFont, kFont, "字体成员"));
    program.vars.push_back(
        w17_var_decl(builder, kCMenu, kMenu, "菜单成员"));
    program.vars.push_back(
        w17_var_decl(builder, kCBin, kBinary, "字节集成员"));
    program.vars.push_back(
        w17_var_decl(builder, kCDate, kDate, "日期成员"));
    for (ast::VarDecl& decl : program.vars) {
        if (decl.tag == kCArr) {
            decl.dims = 1;
            const std::uint32_t lengths[] = {2};
            decl.dim_lens = builder.add_dim_lens(lengths);
        }
    }
    ast::Assembly assembly;
    assembly.name = builder.intern("探针类");
    assembly.tag = kClassTag;
    assembly.members = ast::Range{class_begin, 8};
    program.assemblies.push_back(assembly);
    const auto layout_result = codegen::build_program_data_layout(program);
    if (!layout_result.ok()) return layout_result.status();
    const codegen::ProgramDataLayout& layout = layout_result.value();
    if (!layout.warnings.empty()) {
        return fail("w22_component_field_layout_krnln: 不应有布局警告");
    }
    const codegen::StructLayout* structure = layout.find_struct(kStructTag);
    if (structure == nullptr) {
        return fail("w22_component_field_layout_krnln: 结构布局缺失");
    }
    const struct {
        std::uint32_t tag;
        std::uint32_t offset;
        std::uint32_t size;
        bool component;
    } kExpected[] = {
        {kA, 0, 4, false},        {kComp, 4, 8, true},
        {kB, 12, 4, false},       {kArr, 16, 4, false},
        {kFontField, 20, 4, false}, {kMenuField, 24, 8, true},
        {kBinField, 32, 4, false}, {kDateField, 36, 8, false},
    };
    for (const auto& item : kExpected) {
        const codegen::StructField* field =
            structure->field_by_tag(item.tag);
        if (field == nullptr || field->offset != item.offset ||
            field->size != item.size ||
            field->is_component != item.component) {
            return fail(
                "w22_component_field_layout_krnln: 结构成员布局错误 tag=" +
                std::to_string(item.tag));
        }
    }
    const codegen::StructField* array = structure->field_by_tag(kArr);
    if (array == nullptr || !array->array_element_is_component ||
        array->array_element_size != 8 || array->array_element_count != 2 ||
        array->array_unsupported) {
        return fail(
            "w22_component_field_layout_krnln: 结构组件数组元素不是 8B");
    }
    if (structure->size != 44) {
        return fail("w22_component_field_layout_krnln: 结构块大小 " +
                    std::to_string(structure->size) + " != 44");
    }

    const codegen::ClassLayout* klass = layout.find_class(kClassTag);
    if (klass == nullptr) {
        return fail("w22_component_field_layout_krnln: 类布局缺失");
    }
    const struct {
        std::uint32_t tag;
        std::uint32_t offset;
        std::uint32_t size;
        bool component;
    } kClassExpected[] = {
        {kCA, 4, 4, false},        {kCComp, 8, 8, true},
        {kCB, 16, 4, false},       {kCArr, 20, 4, false},
        {kCFont, 24, 4, false},    {kCMenu, 28, 8, true},
        {kCBin, 36, 4, false},     {kCDate, 40, 8, false},
    };
    for (const auto& item : kClassExpected) {
        const codegen::StructField* field = klass->field_by_tag(item.tag);
        if (field == nullptr || field->offset != item.offset ||
            field->size != item.size ||
            field->is_component != item.component) {
            return fail(
                "w22_component_field_layout_krnln: 类成员布局错误 tag=" +
                std::to_string(item.tag));
        }
    }
    const codegen::StructField* carr = klass->field_by_tag(kCArr);
    if (carr == nullptr || !carr->array_element_is_component ||
        carr->array_element_size != 8 || carr->array_unsupported) {
        return fail(
            "w22_component_field_layout_krnln: 类组件数组元素不是 8B");
    }
    if (klass->size != 48) {
        return fail("w22_component_field_layout_krnln: 类块大小 " +
                    std::to_string(klass->size) + " != 48");
    }
    return {};
}

// 结构成员上的组件属性读写：p.记录成员.左边 = 4 / p.记录成员.记录数量。
// JIT 替身断言 MWrite/MReadProperty 的 obj/unit 来自字段 8B 槽（零初始化
// 时均为 0），propIdx 与值正确；路径本身不能再落到普通标量左值。
Status test_w22_component_field_property() {
    if (auto loaded = libmeta::load_library("eDB"); !loaded.ok()) {
        return {};  // 本机缺少 eDB.fne：跳过。
    }
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kRecordSetType = 0x00020002u;
    constexpr std::uint32_t kStructTag = 0x04000201u;
    constexpr std::uint32_t kFieldA = 0x03000301u;
    constexpr std::uint32_t kFieldComp = 0x03000302u;
    constexpr std::uint32_t kFieldB = 0x03000303u;
    constexpr std::uint32_t kLocalTag = 0x03000401u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));
    w20c1_add_type(program, builder, kStructTag, "探针",
                   {{kFieldA, kInt, "甲"},
                    {kFieldComp, kRecordSetType, "记录成员"},
                    {kFieldB, kInt, "乙"}});
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kLocalTag, kStructTag, "p"));

    const ast::ExprId p = w17_variable(builder, kLocalTag);
    const ast::ExprId component_field =
        w22_member_of(builder, p, kFieldComp);
    const ast::ExprId left =
        w22_member_of(builder, component_field, 1);       // 左边 → propIdx 0
    const ast::ExprId count =
        w22_member_of(builder, component_field, 0x0B);    // 记录数量 → 10
    const ast::StmtId write_left =
        w17_assign(builder, left, w17_int_literal(builder, 4));
    const ast::StmtId ret = w17_return(builder, count);
    const ast::StmtId body = w17_block(builder, {write_left, ret});

    ast::Method method;
    method.name = builder.intern("main");
    method.tag = 0x01000001u;
    method.ret_type = kInt;
    method.body = body;
    method.locals = ast::Range{local_index, 1};
    program.methods.push_back(method);

    g_w22_prop_read_count = 0;
    g_w22_prop_write_count = 0;
    int result = -1;
    if (auto status = w17_run_int(program, result); !status.ok()) {
        return status;
    }
    if (result != 42 || g_w22_prop_read_count != 1 ||
        g_w22_prop_write_count != 1) {
        return fail("w22_component_field_property: 读/写调用次数错误 "
                    "(result=" + std::to_string(result) + " read=" +
                    std::to_string(g_w22_prop_read_count) + " write=" +
                    std::to_string(g_w22_prop_write_count) + ")");
    }
    if (g_w22_prop_write_obj != 0 || g_w22_prop_write_unit != 0 ||
        g_w22_prop_write_index != 0 || g_w22_prop_write_flag != -1 ||
        g_w22_prop_write_lo != 4 || g_w22_prop_write_hi != 0) {
        return fail("w22_component_field_property: MWriteProperty 实参不符 "
                    "(obj=" + std::to_string(g_w22_prop_write_obj) +
                    " unit=" + std::to_string(g_w22_prop_write_unit) +
                    " prop=" + std::to_string(g_w22_prop_write_index) +
                    " lo=" + std::to_string(g_w22_prop_write_lo) + ")");
    }
    if (g_w22_prop_read_obj != 0 || g_w22_prop_read_unit != 0 ||
        g_w22_prop_read_index != 10 || g_w22_prop_read_flag != -1) {
        return fail("w22_component_field_property: MReadProperty 实参不符 "
                    "(obj=" + std::to_string(g_w22_prop_read_obj) +
                    " unit=" + std::to_string(g_w22_prop_read_unit) +
                    " prop=" + std::to_string(g_w22_prop_read_index) + ")");
    }
    return {};
}

// R21-R3 Fix B：结构组件字段作为成员命令接收者。
// ECL OBJ（tmp/r21-r3/probe7）：p.记录成员.关闭() 编组
// MDATA{lo=field[0], hi=field[4], dt=0x00020002}，argc=声明参数+1。
// 修复前 Member.u32a（结构基类型码）被当作库类型码，报
// “组件型字段不能作为标量值使用”。
Status test_w22_component_field_member_command() {
    if (sizeof(void*) != 4) return {};
    if (auto loaded = libmeta::load_library("eDB"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kRecordSetType = 0x00020002u;
    constexpr std::uint32_t kStructTag = 0x04000501u;
    constexpr std::uint32_t kFieldTag = 0x03000A01u;
    constexpr std::uint32_t kLocalTag = 0x03000A02u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));
    w20c1_add_type(program, builder, kStructTag, "探针",
                   {{kFieldTag, kRecordSetType, "记录成员"}});
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kLocalTag, kStructTag, "p"));

    const ast::ExprId p = w17_variable(builder, kLocalTag);
    const ast::ExprId field = w22_member_of(builder, p, kFieldTag);
    ast::Ref close_ref;
    close_ref.kind = ast::RefKind::Lib;
    close_ref.tag = 16u;  // eDB 记录集.关闭
    close_ref.lib = 1;
    close_ref.bound = 1;
    close_ref.name = builder.intern("关闭");
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = builder.add_ref(close_ref);
    call.expr_a = field;
    call.kids = builder.add_expr_children({});
    const ast::StmtId call_id = builder.add_stmt(call);

    ast::Method method;
    method.name = builder.intern("main");
    method.tag = 0x01000A01u;
    method.ret_type = kInt;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder, {call_id, w17_return(builder, w17_int_literal(builder, 1))});
    program.methods.push_back(method);

    g_edb_close_argc = -1;
    g_edb_close_mdata[0] = EcxxJitMdata{};
    g_edb_close_mdata[1] = EcxxJitMdata{};
    int result = -1;
    if (auto status = w17_run_int(program, result); !status.ok()) {
        return status;
    }
    if (result != 1 || g_edb_close_argc != 1) {
        return fail("w22_component_field_member_command: argc=" +
                    std::to_string(g_edb_close_argc) + " expected 1");
    }
    const EcxxJitMdata& receiver = g_edb_close_mdata[0];
    if (receiver.dt != kRecordSetType || receiver.lo != 0 ||
        receiver.hi != 0) {
        return fail(
            "w22_component_field_member_command: 接收者 MDATA 错误 dt=0x" +
            std::to_string(receiver.dt) + " lo=0x" +
            std::to_string(receiver.lo) + " hi=0x" +
            std::to_string(receiver.hi));
    }
    return {};
}

// 顶层组件型对象数组布局（docs/reference/support-object-array-layout.md）：
// 全局/程序集/静态定长数组元素 8B，块头 4+4*nDims，无逐元素对象块；
// 动态（维长 0）不预分配块。
Status test_w22_component_array_layout() {
    if (auto loaded = libmeta::load_library("eDB"); !loaded.ok()) {
        return {};  // 本机缺少 eDB.fne：跳过。
    }
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kRecordSetType = 0x00020002u;
    constexpr std::uint32_t kGlobalFixed = 0x03000601u;
    constexpr std::uint32_t kGlobalDynamic = 0x03000602u;
    constexpr std::uint32_t kAssemblyFixed = 0x03000603u;
    constexpr std::uint32_t kStaticFixed = 0x03000604u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));
    program.vars.push_back(
        w17_var_decl(builder, kGlobalFixed, kRecordSetType, "全局定长"));
    program.vars.push_back(
        w17_var_decl(builder, kGlobalDynamic, kRecordSetType, "全局动态"));
    program.vars.push_back(
        w17_var_decl(builder, kAssemblyFixed, kRecordSetType, "集定长"));
    program.vars.push_back(
        w17_var_decl(builder, kStaticFixed, kRecordSetType, "静态定长"));
    auto set_array = [&](std::uint32_t tag, std::uint32_t length) {
        for (ast::VarDecl& decl : program.vars) {
            if (decl.tag != tag) continue;
            decl.dims = 1;
            const std::uint32_t lengths[] = {length};
            decl.dim_lens = builder.add_dim_lens(lengths);
        }
    };
    set_array(kGlobalFixed, 3);
    set_array(kGlobalDynamic, 0);
    set_array(kAssemblyFixed, 2);
    set_array(kStaticFixed, 1);
    program.vars[3].flags |= 1u;  // 静态局部
    program.globals = ast::Range{0, 2};
    ast::Assembly assembly;
    assembly.name = builder.intern("程序集");
    assembly.tag = 0x15000001u;
    assembly.members = ast::Range{2, 1};
    program.assemblies.push_back(assembly);
    ast::Method method;
    method.name = builder.intern("main");
    method.tag = 0x01000001u;
    method.ret_type = kInt;
    method.locals = ast::Range{3, 1};
    const ast::StmtId body = w17_block(builder, {});
    method.body = body;
    program.methods.push_back(method);

    auto layout_result = codegen::build_program_data_layout(program);
    if (!layout_result.ok()) return layout_result.status();
    const codegen::ProgramDataLayout& layout = layout_result.value();
    const struct {
        std::uint32_t tag;
        std::uint32_t count;
        std::uint32_t block_size;
        bool dynamic;
    } kExpected[] = {
        {kGlobalFixed, 3, 8 + 3 * 8, false},
        {kGlobalDynamic, 0, 0, true},
        {kAssemblyFixed, 2, 8 + 2 * 8, false},
        {kStaticFixed, 1, 8 + 1 * 8, false},
    };
    for (const auto& item : kExpected) {
        const codegen::DataVariable* variable = layout.find(item.tag);
        if (variable == nullptr) {
            return fail("w22_component_array_layout: 变量布局缺失 tag=" +
                        std::to_string(item.tag));
        }
        if (!variable->is_array || !variable->array_element_is_component ||
            variable->is_dynamic != item.dynamic ||
            variable->array_element_count != item.count ||
            variable->array_block_size != item.block_size) {
            return fail("w22_component_array_layout: 组件数组布局错误 tag=" +
                        std::to_string(item.tag) +
                        " array=" + std::to_string(variable->is_array) +
                        " comp=" +
                        std::to_string(variable->array_element_is_component) +
                        " dyn=" + std::to_string(variable->is_dynamic) +
                        " count=" +
                        std::to_string(variable->array_element_count) +
                        " block=" +
                        std::to_string(variable->array_block_size));
        }
    }
    return {};
}

// 局部组件型数组：重定义/加入成员/下标属性/清除数组在 JIT 中跑通，
// 并校验属性读写走元素 8B 槽（零初始化 obj/unit=0）。
Status test_w22_component_array_commands() {
    if (auto loaded = libmeta::load_library("eDB"); !loaded.ok()) {
        return {};  // 本机缺少 eDB.fne：跳过。
    }
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kRecordSetType = 0x00020002u;
    constexpr std::uint32_t kArrTag = 0x03000701u;
    constexpr std::uint32_t kOneTag = 0x03000702u;
    constexpr std::uint32_t kResultTag = 0x03000703u;
    constexpr std::uint32_t kRedefineArray = 55;
    constexpr std::uint32_t kAppendElement = 59;
    constexpr std::uint32_t kClearArray = 62;
    constexpr std::uint32_t kLeftProperty = 1;      // propIdx 0
    constexpr std::uint32_t kCountProperty = 0x0B;  // propIdx 10

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));
    const std::uint32_t begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kArrTag, kRecordSetType, "arr"));
    program.vars.push_back(
        w17_var_decl(builder, kOneTag, kRecordSetType, "one"));
    program.vars.push_back(w17_var_decl(builder, kResultTag, kInt, "v"));
    for (ast::VarDecl& decl : program.vars) {
        if (decl.tag == kArrTag) {
            decl.dims = 1;
            const std::uint32_t lengths[] = {0};  // 动态数组
            decl.dim_lens = builder.add_dim_lens(lengths);
        }
    }

    const ast::ExprId arr = w17_variable(builder, kArrTag);
    const ast::ExprId one = w17_variable(builder, kOneTag);
    const ast::ExprId result = w17_variable(builder, kResultTag);
    const ast::ExprId element = w22_index_const(builder, arr, 1);
    const ast::ExprId left = w22_member_of(builder, element, kLeftProperty);
    const ast::ExprId count = w22_member_of(builder, element, kCountProperty);
    const ast::StmtId redefine = w22_core_stmt(
        builder, kRedefineArray,
        {arr, w17_int_literal(builder, 0), w17_int_literal(builder, 2)});
    const ast::StmtId append =
        w22_core_stmt(builder, kAppendElement, {arr, one});
    const ast::StmtId write_left =
        w17_assign(builder, left, w17_int_literal(builder, 4));
    const ast::StmtId read_count = w17_assign(builder, result, count);
    const ast::StmtId clear = w22_core_stmt(builder, kClearArray, {arr});
    const ast::StmtId ret = w17_return(builder, result);
    const ast::StmtId body = w17_block(
        builder, {redefine, append, write_left, read_count, clear, ret});

    ast::Method method;
    method.name = builder.intern("main");
    method.tag = 0x01000001u;
    method.ret_type = kInt;
    method.body = body;
    method.locals = ast::Range{begin, 3};
    program.methods.push_back(method);

    g_w22_prop_read_count = 0;
    g_w22_prop_write_count = 0;
    int value = -1;
    if (auto status = w17_run_int(program, value); !status.ok()) {
        return status;
    }
    if (value != 42 || g_w22_prop_read_count != 1 ||
        g_w22_prop_write_count != 1) {
        return fail("w22_component_array_commands: 属性调用次数/返回值错误 "
                    "(result=" + std::to_string(value) + " read=" +
                    std::to_string(g_w22_prop_read_count) + " write=" +
                    std::to_string(g_w22_prop_write_count) + ")");
    }
    if (g_w22_prop_write_obj != 0 || g_w22_prop_write_unit != 0 ||
        g_w22_prop_write_index != 0 || g_w22_prop_write_lo != 4) {
        return fail("w22_component_array_commands: 元素属性写 ABI 错误 "
                    "(obj=" + std::to_string(g_w22_prop_write_obj) +
                    " unit=" + std::to_string(g_w22_prop_write_unit) +
                    " prop=" + std::to_string(g_w22_prop_write_index) +
                    " lo=" + std::to_string(g_w22_prop_write_lo) + ")");
    }
    if (g_w22_prop_read_obj != 0 || g_w22_prop_read_unit != 0 ||
        g_w22_prop_read_index != 10) {
        return fail("w22_component_array_commands: 元素属性读 ABI 错误 "
                    "(obj=" + std::to_string(g_w22_prop_read_obj) +
                    " unit=" + std::to_string(g_w22_prop_read_unit) +
                    " prop=" + std::to_string(g_w22_prop_read_index) + ")");
    }
    return {};
}

// N1-UB：`加入成员(数组, Owned 文本临时)` 发射不得破坏 callee-saved
// 寄存器（EBX/ESI/EDI）。owned 标志在寄存器保存后入栈，收尾必须先
// `add esp,4` 丢弃 owned 再 pop；否则 EDI←owned、ESI←旧 EDI、EBX←旧 ESI。
Status test_n1ub_append_owned_callee_saved() {
    if (sizeof(void*) != 4) {
        return {};  // 探针仅验证 32 位 JIT。
    }
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过。
    }
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kArrayTag = 0x25600011u;
    constexpr std::uint32_t kMethodTag = 0x04600011u;
    constexpr std::uint32_t kAppendElement = 59;
    constexpr std::uint32_t kToText = 90;
    constexpr std::uint32_t kArrayCount = 56;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::VarDecl array = w17_var_decl(builder, kArrayTag, kText, "arr");
    array.dims = 1;
    std::uint32_t lens[1] = {0};  // 动态数组
    array.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(array);

    const ast::ExprId arr = w17_variable(builder, kArrayTag);
    // Owned 文本临时：到文本(7) 返回新堆串（ctx.expr_owner=Owned）。
    const ast::ExprId owned_text =
        w17_core_call(builder, kToText, {w17_int_literal(builder, 7)});
    const ast::StmtId append =
        w22_core_stmt(builder, kAppendElement, {arr, owned_text});
    const ast::ExprId count = w17_core_call(builder, kArrayCount, {arr});

    ast::Method method;
    method.name = builder.intern("append_owned");
    method.tag = kMethodTag;
    method.ret_type = kInt;
    method.locals = ast::Range{0, 1};
    method.body =
        w17_block(builder, {append, w17_return(builder, count)});
    program.methods.push_back(method);

    codegen::GeneratedMethod generated;
    codegen::ProgramDataLayout layout;
    if (auto status = w17_generate(program, generated, layout);
        !status.ok()) {
        return status;
    }
    W17JitMemory memory;
    if (auto status = w17_prepare(generated, layout, memory);
        !status.ok()) {
        return status;
    }
    g_w17_fn_str_count = 0;
    std::uint32_t regs[6] = {};
    using Function = int (*)();
    const int value = ecxx_n1ub_call_probe(
        reinterpret_cast<Function>(memory.code), regs);
    constexpr std::uint32_t kSentinel[3] = {
        0x11111111u, 0x22222222u, 0x33333333u};
    for (int i = 0; i < 3; ++i) {
        if (regs[i] != kSentinel[i] || regs[i + 3] != kSentinel[i]) {
            return fail("n1ub_append_owned_callee_saved: callee-saved 寄存器"
                        "被破坏 (before=" + std::to_string(regs[0]) + "," +
                        std::to_string(regs[1]) + "," +
                        std::to_string(regs[2]) + " after=" +
                        std::to_string(regs[3]) + "," +
                        std::to_string(regs[4]) + "," +
                        std::to_string(regs[5]) + ")");
        }
    }
    if (value != 1 || g_w17_fn_str_count != 1) {
        return fail("n1ub_append_owned_callee_saved: 加入成员结果错误 "
                    "(count=" + std::to_string(value) + " fnStr=" +
                    std::to_string(g_w17_fn_str_count) + ")");
    }
    return {};
}

// 一维数组越界必须与 ECL 一样发射 MReportError（此前只在 depth>1 检查，
// 一维 `a[9]`（维长 3）会读到数组块外）。fast 层只看重定位符号。
Status test_array_1d_bounds_check_emit() {
    if (sizeof(void*) != 4) return {};
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kArrayTag = 0x25600021u;
    constexpr std::uint32_t kMethodTag = 0x04600021u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::VarDecl array = w17_var_decl(builder, kArrayTag, kInt, "a");
    array.dims = 1;
    std::uint32_t lens[1] = {3};
    array.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(array);

    const ast::ExprId arr = w17_variable(builder, kArrayTag);
    const ast::ExprId element =
        w50b_index(builder, arr, w17_int_literal(builder, 9));
    ast::Method method;
    method.name = builder.intern("oob1d");
    method.tag = kMethodTag;
    method.ret_type = kInt;
    method.locals = ast::Range{0, 1};
    method.body = w17_block(
        builder,
        {w17_assign(builder, element, w17_int_literal(builder, 1)),
         w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(method);

    codegen::GeneratedMethod generated;
    codegen::ProgramDataLayout layout;
    if (auto status = w17_generate(program, generated, layout);
        !status.ok()) {
        return status;
    }
    if (!w25_has_fixup(generated, "_krnl_MReportError")) {
        return fail("array_1d_bounds_check: 一维越界未发射 MReportError");
    }
    if (!w25_has_fixup(generated, "_krnl_MExitProcess")) {
        return fail("array_1d_bounds_check: 越界后未终止进程");
    }

    // 多维数组的平坦下标（depth==1）按总元素数检查。fixup 只能证明
    // 错误分支存在（空块检查始终发射一条），运行时语义由默认档
    // `array_flat_multidim_run` 覆盖（b[12] 合法、b[13]/a[9] 非模态报错）。
    return {};
}

Status w20c1_expect_field(const codegen::ProgramDataLayout& layout,
                          std::uint32_t type_tag, std::uint32_t member_tag,
                          std::uint32_t offset, std::uint32_t size,
                          std::string_view what) {
    const codegen::StructLayout* structure = layout.find_struct(type_tag);
    if (structure == nullptr) {
        return fail(std::string(what) + ": struct layout missing");
    }
    const codegen::StructField* field = structure->field_by_tag(member_tag);
    if (field == nullptr) {
        return fail(std::string(what) + ": struct field missing");
    }
    if (field->offset != offset || field->size != size) {
        return fail(std::string(what) + ": offset=" +
                    std::to_string(field->offset) + " size=" +
                    std::to_string(field->size) + " expected offset=" +
                    std::to_string(offset) + " size=" +
                    std::to_string(size));
    }
    return {};
}

Status w20c1_expect_class_field(const codegen::ProgramDataLayout& layout,
                                std::uint32_t class_tag,
                                std::uint32_t member_tag,
                                std::uint32_t offset, std::uint32_t size,
                                std::string_view what) {
    const codegen::ClassLayout* cls = layout.find_class(class_tag);
    if (cls == nullptr) {
        return fail(std::string(what) + ": class layout missing");
    }
    const codegen::StructField* field = cls->field_by_tag(member_tag);
    if (field == nullptr) {
        return fail(std::string(what) + ": class field missing");
    }
    if (field->offset != offset || field->size != size) {
        return fail(std::string(what) + ": offset=" +
                    std::to_string(field->offset) + " size=" +
                    std::to_string(field->size) + " expected offset=" +
                    std::to_string(offset) + " size=" +
                    std::to_string(size));
    }
    return {};
}

// 布局单测：断言与 ECL 实测（%TEMP%/struct_slot_audit s2/s3/s4/s9b）一致
// 的结构/类成员偏移与块大小，不依赖 ECL 运行。
Status test_w20c1_struct_slots_layout() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);

    constexpr std::uint32_t kByte = 0x80000101u;
    constexpr std::uint32_t kShort = 0x80000201u;
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kInt64 = 0x80000401u;
    constexpr std::uint32_t kFloat = 0x80000501u;
    constexpr std::uint32_t kDouble = 0x80000601u;
    constexpr std::uint32_t kDate = 0x80000003u;
    constexpr std::uint32_t kBool = 0x80000002u;
    constexpr std::uint32_t kText = 0x80000004u;

    const std::uint32_t all_tag = 0x0A000001u;
    w20c1_add_type(
        program, builder, all_tag, "全标量",
        {{0x0B000001u, kByte, "a"},
         {0x0B000002u, kShort, "b"},
         {0x0B000003u, kInt, "c"},
         {0x0B000004u, kInt64, "d"},
         {0x0B000005u, kFloat, "e"},
         {0x0B000006u, kDouble, "f"},
         {0x0B000007u, kDate, "g"},
         {0x0B000008u, kBool, "h"},
         {0x0B000009u, kText, "i"},
         {0x0B00000Au, kByte, "j"}});

    const std::uint32_t narrow_tag = 0x0A000002u;
    w20c1_add_type(program, builder, narrow_tag, "窄槽",
                   {{0x0B000011u, kByte, "a"},
                    {0x0B000012u, kShort, "b"},
                    {0x0B000013u, kByte, "c"}});

    const std::uint32_t inner_tag = 0x0A000003u;
    w20c1_add_type(program, builder, inner_tag, "内",
                   {{0x0B000021u, kByte, "x"},
                    {0x0B000022u, kInt, "y"},
                    {0x0B000023u, kShort, "z"}});
    const std::uint32_t outer_tag = 0x0A000004u;
    w20c1_add_type(program, builder, outer_tag, "外",
                   {{0x0B000031u, kByte, "p"},
                    {0x0B000032u, inner_tag, "q"},
                    {0x0B000033u, kByte, "r"}});

    const std::uint32_t class_tag = 0x49000001u;
    {
        const std::uint32_t begin =
            static_cast<std::uint32_t>(program.vars.size());
        const W20c1FieldSpec members[] = {
            {0x0B000041u, kByte, "m1"},   {0x0B000042u, kShort, "m2"},
            {0x0B000043u, kInt, "m3"},    {0x0B000044u, kInt64, "m4"},
            {0x0B000045u, kDouble, "m5"}, {0x0B000046u, kText, "m6"},
            {0x0B000047u, kByte, "m7"}};
        for (const W20c1FieldSpec& field : members) {
            program.vars.push_back(
                w17_var_decl(builder, field.tag, field.type, field.name));
        }
        ast::Assembly assembly;
        assembly.tag = class_tag;
        assembly.name = builder.intern("类1");
        assembly.members = ast::Range{
            begin, static_cast<std::uint32_t>(std::size(members))};
        assembly.methods = ast::Range{0, 0};
        program.assemblies.push_back(assembly);
    }
    // 阶段 1：类内嵌结构也必须是 4B 指针槽。
    const std::uint32_t class2_tag = 0x49000002u;
    {
        const std::uint32_t begin =
            static_cast<std::uint32_t>(program.vars.size());
        program.vars.push_back(
            w17_var_decl(builder, 0x0B000051u, kByte, "a"));
        program.vars.push_back(
            w17_var_decl(builder, 0x0B000052u, inner_tag, "q"));
        program.vars.push_back(
            w17_var_decl(builder, 0x0B000053u, kByte, "b"));
        ast::Assembly assembly;
        assembly.tag = class2_tag;
        assembly.name = builder.intern("类2");
        assembly.members = ast::Range{begin, 3};
        assembly.methods = ast::Range{0, 0};
        program.assemblies.push_back(assembly);
    }

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    const codegen::ProgramDataLayout& layout = built.value();

    // 全标量（s2）：字节/短整数/整数 4B 槽，长整数/双精度/日期 8B。
    const struct {
        std::uint32_t tag;
        std::uint32_t offset;
        std::uint32_t size;
    } all_fields[] = {
        {0x0B000001u, 0, 4},  {0x0B000002u, 4, 4},  {0x0B000003u, 8, 4},
        {0x0B000004u, 12, 8}, {0x0B000005u, 20, 4}, {0x0B000006u, 24, 8},
        {0x0B000007u, 32, 8}, {0x0B000008u, 40, 4}, {0x0B000009u, 44, 4},
        {0x0B00000Au, 48, 4}};
    for (const auto& expected : all_fields) {
        if (auto status = w20c1_expect_field(
                layout, all_tag, expected.tag, expected.offset,
                expected.size, "w20c1_struct_slots 全标量");
            !status.ok()) {
            return status;
        }
    }
    if (layout.find_struct(all_tag)->size != 52) {
        return fail("w20c1_struct_slots 全标量: size=" +
                    std::to_string(layout.find_struct(all_tag)->size) +
                    " expected 52");
    }
    // 日期成员按 8B 双精度参与表达式（ECL 内部表示）。
    if (layout.find_struct(all_tag)->field_by_tag(0x0B000007u)->type !=
        codegen::ValueType::Double) {
        return fail("w20c1_struct_slots 全标量: date member is not Double");
    }
    // 小数型成员为 float32：槽宽 4B，类型必须是 Float（不是 Int）。
    if (layout.find_struct(all_tag)->field_by_tag(0x0B000005u)->type !=
        codegen::ValueType::Float) {
        return fail("w20c1_struct_slots 全标量: float member is not Float");
    }

    // 窄槽（s9b）：三个成员各占 4B，块大小 12。
    if (auto status = w20c1_expect_field(layout, narrow_tag, 0x0B000011u, 0,
                                         4, "w20c1_struct_slots 窄槽");
        !status.ok()) {
        return status;
    }
    if (auto status = w20c1_expect_field(layout, narrow_tag, 0x0B000012u, 4,
                                         4, "w20c1_struct_slots 窄槽");
        !status.ok()) {
        return status;
    }
    if (auto status = w20c1_expect_field(layout, narrow_tag, 0x0B000013u, 8,
                                         4, "w20c1_struct_slots 窄槽");
        !status.ok()) {
        return status;
    }
    if (layout.find_struct(narrow_tag)->size != 12) {
        return fail("w20c1_struct_slots 窄槽: size=" +
                    std::to_string(layout.find_struct(narrow_tag)->size) +
                    " expected 12");
    }

    // 内结构（s3）：x/y/z 偏移 0/4/8，大小 12。
    if (auto status = w20c1_expect_field(layout, inner_tag, 0x0B000021u, 0, 4,
                                         "w20c1_struct_slots 内");
        !status.ok()) {
        return status;
    }
    if (auto status = w20c1_expect_field(layout, inner_tag, 0x0B000022u, 4, 4,
                                         "w20c1_struct_slots 内");
        !status.ok()) {
        return status;
    }
    if (auto status = w20c1_expect_field(layout, inner_tag, 0x0B000023u, 8, 4,
                                         "w20c1_struct_slots 内");
        !status.ok()) {
        return status;
    }
    if (layout.find_struct(inner_tag)->size != 12) {
        return fail("w20c1_struct_slots 内: size=" +
                    std::to_string(layout.find_struct(inner_tag)->size) +
                    " expected 12");
    }

    // 阶段 1：嵌套结构成员是 4B 指针槽（ECL 实测）：p@0、q槽@4、r@8，
    // 外层块大小 12；q.struct_size 是独立嵌套块大小 12。
    const codegen::StructField* nested =
        layout.find_struct(outer_tag)->field_by_tag(0x0B000032u);
    if (nested == nullptr || !nested->is_struct || nested->offset != 4 ||
        nested->size != 4 || nested->struct_size != 12) {
        return fail(
            "w20c1_struct_slots 外: nested struct pointer slot expectation "
            "changed");
    }
    if (layout.find_struct(outer_tag)->size != 12) {
        return fail("w20c1_struct_slots 外: size=" +
                    std::to_string(layout.find_struct(outer_tag)->size) +
                    " expected 12 (nested is 4B pointer slot)");
    }
    if (auto status = w20c1_expect_field(layout, outer_tag, 0x0B000033u, 8,
                                         4, "w20c1_struct_slots 外");
        !status.ok()) {
        return status;
    }

    // 类成员（s4）：块头 4B 后按槽宽排列；相对 m1 的偏移与 ECL 一致。
    const struct {
        std::uint32_t tag;
        std::uint32_t offset;
        std::uint32_t size;
    } class_fields[] = {
        {0x0B000041u, 4, 4},   {0x0B000042u, 8, 4},   {0x0B000043u, 12, 4},
        {0x0B000044u, 16, 8},  {0x0B000045u, 24, 8},  {0x0B000046u, 32, 4},
        {0x0B000047u, 36, 4}};
    for (const auto& expected : class_fields) {
        if (auto status = w20c1_expect_class_field(
                layout, class_tag, expected.tag, expected.offset,
                expected.size, "w20c1_struct_slots 类1");
            !status.ok()) {
            return status;
        }
    }
    if (layout.find_class(class_tag)->size != 40) {
        return fail("w20c1_struct_slots 类1: size=" +
                    std::to_string(layout.find_class(class_tag)->size) +
                    " expected 40");
    }

    // 类内嵌结构：头 4B 后 a@4、q槽@8(4B)、b@12，对象块大小 16。
    if (auto status = w20c1_expect_class_field(
            layout, class2_tag, 0x0B000051u, 4, 4,
            "w20c1_struct_slots 类2");
        !status.ok()) {
        return status;
    }
    const codegen::StructField* class_nested =
        layout.find_class(class2_tag)->field_by_tag(0x0B000052u);
    if (class_nested == nullptr || !class_nested->is_struct ||
        class_nested->offset != 8 || class_nested->size != 4 ||
        class_nested->struct_size != 12) {
        return fail(
            "w20c1_struct_slots 类2: nested struct pointer slot expectation "
            "changed");
    }
    if (auto status = w20c1_expect_class_field(
            layout, class2_tag, 0x0B000053u, 12, 4,
            "w20c1_struct_slots 类2");
        !status.ok()) {
        return status;
    }
    if (layout.find_class(class2_tag)->size != 16) {
        return fail("w20c1_struct_slots 类2: size=" +
                    std::to_string(layout.find_class(class2_tag)->size) +
                    " expected 16");
    }
    return {};
}

// 阶段 2（D25）：结构元素成员数组布局。ECL 实测（nested-struct-plan
// p3/p14）：块 [nDims][dims…][4B elemPtr × N]，元素块独立；成员槽宽 4B，
// 元素块大小来自嵌套结构布局。动态结构成员数组 ECL 报错误(10019)。
Status test_w20c1_struct_array_layout() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    constexpr std::uint32_t kInt = 0x80000301u;

    const std::uint32_t point_tag = 0x0A000101u;
    w20c1_add_type(program, builder, point_tag, "点",
                   {{0x0B000101u, kInt, "a"},
                    {0x0B000102u, kInt, "b"}});

    const auto add_struct_array_container = [&](std::uint32_t type_tag,
                                                std::uint32_t base_tag,
                                                std::string_view name,
                                                bool as_class) {
        const std::uint32_t begin =
            static_cast<std::uint32_t>(program.vars.size());
        program.vars.push_back(
            w17_var_decl(builder, base_tag, kInt, "头"));
        ast::VarDecl arr = w17_var_decl(builder, base_tag + 1, point_tag,
                                        "arr");
        arr.dims = 1;
        std::uint32_t lens[1] = {2};
        arr.dim_lens = builder.add_dim_lens(lens);
        program.vars.push_back(arr);
        program.vars.push_back(
            w17_var_decl(builder, base_tag + 2, kInt, "尾"));
        if (as_class) {
            ast::Assembly assembly;
            assembly.tag = type_tag;
            assembly.name = builder.intern(name);
            assembly.members = ast::Range{begin, 3};
            assembly.methods = ast::Range{0, 0};
            program.assemblies.push_back(assembly);
        } else {
            ast::TypeDecl decl;
            decl.tag = type_tag;
            decl.name = builder.intern(name);
            decl.members = ast::Range{begin, 3};
            program.types.push_back(decl);
        }
    };
    const std::uint32_t box_tag = 0x0A000102u;
    add_struct_array_container(box_tag, 0x0B000111u, "容器", false);
    const std::uint32_t class_tag = 0x49000101u;
    add_struct_array_container(class_tag, 0x0B000121u, "类容器", true);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    const codegen::ProgramDataLayout& layout = built.value();

    const codegen::StructLayout* point = layout.find_struct(point_tag);
    if (point == nullptr || point->size != 8) {
        return fail("w20c1_struct_array: 点 size 期望 8");
    }
    const codegen::StructLayout* box = layout.find_struct(box_tag);
    if (box == nullptr) return fail("w20c1_struct_array: 容器布局缺失");
    const codegen::StructField* arr = box->field_by_tag(0x0B000112u);
    if (arr == nullptr || !arr->is_array || !arr->array_element_is_struct ||
        arr->array_unsupported || arr->offset != 4 || arr->size != 4 ||
        arr->array_element_size != 4 || arr->array_element_struct_size != 8 ||
        arr->array_element_count != 2 || arr->array_data_offset != 8 ||
        arr->is_dynamic) {
        return fail("w20c1_struct_array: 容器 arr 的 D25 布局不符");
    }
    if (box->size != 12) {
        return fail("w20c1_struct_array: 容器 size=" +
                    std::to_string(box->size) + " 期望 12");
    }

    const codegen::ClassLayout* cls = layout.find_class(class_tag);
    if (cls == nullptr) return fail("w20c1_struct_array: 类容器布局缺失");
    const codegen::StructField* class_arr = cls->field_by_tag(0x0B000122u);
    if (class_arr == nullptr || !class_arr->is_array ||
        !class_arr->array_element_is_struct ||
        class_arr->offset != 8 || class_arr->size != 4 ||
        class_arr->array_element_struct_size != 8 ||
        class_arr->array_element_count != 2 ||
        class_arr->array_data_offset != 8) {
        return fail("w20c1_struct_array: 类容器 arr 的 D25 布局不符");
    }
    if (cls->size != 16) {
        return fail("w20c1_struct_array: 类容器 size=" +
                    std::to_string(cls->size) + " 期望 16（含 4B 类头）");
    }

    // 动态结构成员数组（维长 0）：ECL 1.2.5.7 报错误(10019)，布局阶段拒绝。
    ast::Program dynamic_program;
    ast::AstBuilder dynamic_builder(dynamic_program.arena);
    w20c1_add_type(dynamic_program, dynamic_builder, 0x0A000201u, "点",
                   {{0x0B000201u, kInt, "a"}});
    const std::uint32_t dynamic_begin =
        static_cast<std::uint32_t>(dynamic_program.vars.size());
    ast::VarDecl dynamic_arr = w17_var_decl(
        dynamic_builder, 0x0B000202u, 0x0A000201u, "arr");
    dynamic_arr.dims = 1;
    std::uint32_t zero_lens[1] = {0};
    dynamic_arr.dim_lens = dynamic_builder.add_dim_lens(zero_lens);
    dynamic_program.vars.push_back(dynamic_arr);
    ast::TypeDecl dynamic_decl;
    dynamic_decl.tag = 0x0A000202u;
    dynamic_decl.name = dynamic_builder.intern("动态容器");
    dynamic_decl.members = ast::Range{dynamic_begin, 1};
    dynamic_program.types.push_back(dynamic_decl);
    auto dynamic_built = codegen::build_program_data_layout(dynamic_program);
    if (dynamic_built.ok()) {
        return fail("w20c1_struct_array: 动态结构成员数组未被拒绝");
    }
    if (dynamic_built.status().to_string().find("10019") ==
        std::string::npos) {
        return fail("w20c1_struct_array: 动态结构成员数组诊断不是 10019: " +
                    dynamic_built.status().to_string());
    }
    return {};
}

// 读写单测：全局结构成员赋值后检查数据区原始字节（不依赖 ECL 运行）。
Status test_w20c1_struct_slots_raw() {
    if (sizeof(void*) != 4) return {};  // 非 32 位构建跳过 JIT。

    // 1) 窄标量：字节 300 → 44,0,0,0；短整数 -1 → FF,FF,0,0。
    {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        const std::uint32_t type_tag = 0x0A000011u;
        w20c1_add_type(program, builder, type_tag, "窄槽",
                       {{0x0B000101u, 0x80000101u, "a"},
                        {0x0B000102u, 0x80000201u, "b"},
                        {0x0B000103u, 0x80000101u, "c"}});
        const std::uint32_t global_tag = 0x03100001u;
        program.vars.push_back(w17_var_decl(builder, global_tag, type_tag, "g"));
        program.globals = ast::Range{
            static_cast<std::uint32_t>(program.vars.size() - 1), 1};

        const ast::ExprId a =
            w20c1_member(builder, global_tag, 0x0B000101u, "a");
        const ast::ExprId b =
            w20c1_member(builder, global_tag, 0x0B000102u, "b");
        const ast::ExprId c =
            w20c1_member(builder, global_tag, 0x0B000103u, "c");
        const ast::StmtId assign_a =
            w17_assign(builder, a, w17_int_literal(builder, 300));
        const ast::StmtId assign_b =
            w17_assign(builder, b, w17_int_literal(builder, -1));
        const ast::StmtId assign_c =
            w17_assign(builder, c, w17_int_literal(builder, 300));
        const ast::StmtId ret = w17_return(builder, a);
        const ast::StmtId body = w17_block(
            builder, {assign_a, assign_b, assign_c, ret});

        ast::Method method;
        method.name = builder.intern("_启动子程序");
        method.tag = 0x01000011u;
        method.ret_type = 0x80000301u;
        method.body = body;
        program.methods.push_back(method);

        auto built = codegen::build_program_data_layout(program);
        if (!built.ok()) return built.status();
        const codegen::ProgramDataLayout& layout = built.value();
        const codegen::DataVariable* data = layout.find(global_tag);
        // 阶段 3：全局结构变量本身是 4B 指针槽，块大小另存 struct_size。
        if (data == nullptr || data->size != 4 || !data->is_struct ||
            data->struct_size != 12) {
            return fail(
                "w20c1_struct_slots raw: global struct slot != 4B/块 12");
        }
        codegen::MethodCodegenOptions options;
        options.init_global_arrays = true;
        // 检查序言写入的原始数据区字节；关闭退出析构以免槽被清空。
        options.global_cleanup = false;
        auto generated = codegen::generate_method_ex(
            program, program.methods[0], layout, options);
        if (!generated.ok()) return generated.status();
        codegen::GeneratedMethod code = generated.take();
        W17JitMemory memory;
        if (auto status = w17_prepare(code, layout, memory); !status.ok()) {
            return status;
        }
        const int result = ecxx_jit_invoke0(memory.code);
        // 槽内是启动序言 MMalloc 出的堆块指针；原始字节在块内。
        std::uint32_t block = 0;
        std::memcpy(&block,
                    static_cast<const std::uint8_t*>(memory.data) +
                        data->offset,
                    sizeof(block));
        if (block == 0) {
            return fail("w20c1_struct_slots raw: global struct slot is null");
        }
        const auto* raw =
            reinterpret_cast<const std::uint8_t*>(
                static_cast<std::uintptr_t>(block));
        // 十进制：44 = 0x2C（300 的低字节），255,255 = -1 的低 16 位。
        const std::uint8_t expected[12] = {44, 0, 0, 0, 255, 255,
                                           0,  0, 44, 0, 0,   0};
        for (std::size_t i = 0; i < sizeof(expected); ++i) {
            if (raw[i] != expected[i]) {
                return fail("w20c1_struct_slots raw: byte[" +
                            std::to_string(i) + "]=" +
                            std::to_string(raw[i]) + " expected " +
                            std::to_string(expected[i]));
            }
        }
        if (result != 44) {
            return fail("w20c1_struct_slots raw: read a=" +
                        std::to_string(result) + " expected 44");
        }
    }

    // 2) 长整数/日期：8B 槽写满，读取低 4B。
    {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        const std::uint32_t type_tag = 0x0A000012u;
        w20c1_add_type(program, builder, type_tag, "宽槽",
                       {{0x0B000111u, 0x80000401u, "x"},
                        {0x0B000112u, 0x80000003u, "d"}});
        const std::uint32_t global_tag = 0x03100002u;
        program.vars.push_back(w17_var_decl(builder, global_tag, type_tag, "g"));
        program.globals = ast::Range{
            static_cast<std::uint32_t>(program.vars.size() - 1), 1};

        const ast::ExprId x =
            w20c1_member(builder, global_tag, 0x0B000111u, "x");
        const ast::ExprId d =
            w20c1_member(builder, global_tag, 0x0B000112u, "d");
        const ast::StmtId assign_x =
            w17_assign(builder, x, w17_int_literal(builder, 123456789));
        const ast::StmtId assign_d = w17_assign(
            builder, d, w17_double_literal(builder, 46334.82226851852));
        const ast::StmtId ret = w17_return(builder, x);
        const ast::StmtId body =
            w17_block(builder, {assign_x, assign_d, ret});

        ast::Method method;
        method.name = builder.intern("_启动子程序");
        method.tag = 0x01000012u;
        method.ret_type = 0x80000301u;
        method.body = body;
        program.methods.push_back(method);

        auto built = codegen::build_program_data_layout(program);
        if (!built.ok()) return built.status();
        const codegen::ProgramDataLayout& layout = built.value();
        const codegen::DataVariable* data = layout.find(global_tag);
        if (data == nullptr || data->size != 4 || !data->is_struct ||
            data->struct_size != 16) {
            return fail("w20c1_struct_slots raw: wide struct slot != 4B/块 16");
        }
        codegen::MethodCodegenOptions options;
        options.init_global_arrays = true;
        // 检查序言写入的原始数据区字节；关闭退出析构以免槽被清空。
        options.global_cleanup = false;
        auto generated = codegen::generate_method_ex(
            program, program.methods[0], layout, options);
        if (!generated.ok()) return generated.status();
        codegen::GeneratedMethod code = generated.take();
        W17JitMemory memory;
        if (auto status = w17_prepare(code, layout, memory); !status.ok()) {
            return status;
        }
        const int result = ecxx_jit_invoke0(memory.code);
        std::uint32_t block = 0;
        std::memcpy(&block,
                    static_cast<const std::uint8_t*>(memory.data) +
                        data->offset,
                    sizeof(block));
        if (block == 0) {
            return fail("w20c1_struct_slots raw: wide struct slot is null");
        }
        const auto* raw =
            reinterpret_cast<const std::uint8_t*>(
                static_cast<std::uintptr_t>(block));
        const std::uint8_t expected[16] = {
            0x15, 0xCD, 0x5B, 0x07, 0, 0, 0, 0,
            114,  17,   6,    80,   218, 159, 230, 64};
        for (std::size_t i = 0; i < sizeof(expected); ++i) {
            if (raw[i] != expected[i]) {
                return fail("w20c1_struct_slots raw: wide byte[" +
                            std::to_string(i) + "]=" +
                            std::to_string(raw[i]) + " expected " +
                            std::to_string(expected[i]));
            }
        }
        if (result != 123456789) {
            return fail("w20c1_struct_slots raw: read int64=" +
                        std::to_string(result) + " expected 123456789");
        }
    }
    return {};
}

// W20c1 阶段 3：顶层结构变量（局部/全局/程序集成员/参数）都是 4B 指针槽。
// 局部槽 size=4/struct_size=块大小；全局/程序集 DataVariable 同为 4B 槽；
// 方法序言/尾声各发一次 _krnl_MMalloc/_krnl_MFree。
Status test_w20c1_top_struct_slot_layout() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    constexpr std::uint32_t kInt = 0x80000301u;

    const std::uint32_t inner_tag = 0x0A000301u;
    w20c1_add_type(program, builder, inner_tag, "内",
                   {{0x0B000301u, kInt, "x"},
                    {0x0B000302u, kInt, "y"}});
    const std::uint32_t outer_tag = 0x0A000302u;
    w20c1_add_type(program, builder, outer_tag, "外",
                   {{0x0B000311u, kInt, "p"},
                    {0x0B000312u, inner_tag, "q"},
                    {0x0B000313u, kInt, "r"}});

    // 全局结构变量。
    const std::uint32_t global_tag = 0x03100101u;
    program.vars.push_back(
        w17_var_decl(builder, global_tag, outer_tag, "g"));
    program.globals = ast::Range{
        static_cast<std::uint32_t>(program.vars.size() - 1), 1};

    // 程序集成员结构变量（非类程序集）。
    const std::uint32_t member_tag = 0x03100102u;
    {
        const std::uint32_t begin =
            static_cast<std::uint32_t>(program.vars.size());
        program.vars.push_back(
            w17_var_decl(builder, member_tag, outer_tag, "m"));
        ast::Assembly assembly;
        assembly.tag = 0x40000101u;
        assembly.name = builder.intern("集");
        assembly.members = ast::Range{begin, 1};
        assembly.methods = ast::Range{0, 0};
        program.assemblies.push_back(assembly);
    }

    // 局部结构变量 + 结构参数。
    const std::uint32_t local_tag = 0x03100103u;
    const std::uint32_t param_tag = 0x03100104u;
    const std::uint32_t local_begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, param_tag, outer_tag, "a"));
    program.vars.push_back(
        w17_var_decl(builder, local_tag, outer_tag, "o"));

    ast::Method method;
    method.name = builder.intern("main");
    method.tag = 0x01000101u;
    method.owner = 0x40000101u;
    method.ret_type = kInt;
    method.params = ast::Range{local_begin, 1};
    method.locals = ast::Range{local_begin + 1, 1};
    program.methods.push_back(method);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    const codegen::ProgramDataLayout& layout = built.value();

    const codegen::DataVariable* global = layout.find(global_tag);
    if (global == nullptr || !global->is_struct || global->size != 4 ||
        global->struct_size != 12) {
        return fail("w20c1_top_struct_slot: 全局结构槽不是 4B/块 12");
    }
    const codegen::DataVariable* member = layout.find(member_tag);
    if (member == nullptr || !member->is_struct || member->size != 4 ||
        member->struct_size != 12) {
        return fail("w20c1_top_struct_slot: 程序集成员结构槽不是 4B/块 12");
    }

    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout);
    if (!generated.ok()) return generated.status();
    const codegen::GeneratedMethod& code = generated.value();
    const codegen::VariableSlot* local = code.layout.find(local_tag);
    if (local == nullptr || !local->is_struct || local->size != 4 ||
        local->struct_size != 12) {
        return fail("w20c1_top_struct_slot: 局部结构槽不是 4B/块 12");
    }
    const codegen::VariableSlot* param = code.layout.find(param_tag);
    if (param == nullptr || !param->is_struct_param || param->size != 4 ||
        param->struct_size != 12) {
        return fail("w20c1_top_struct_slot: 结构参数槽不是 4B/块 12");
    }
    std::size_t allocs = 0;
    std::size_t frees = 0;
    for (const codegen::GlobalFixup& fixup : code.fixups) {
        if (fixup.symbol == "_krnl_MMalloc") ++allocs;
        if (fixup.symbol == "_krnl_MFree") ++frees;
    }
    if (allocs == 0 || frees == 0) {
        return fail("w20c1_top_struct_slot: 方法序言/尾声缺少堆分配/释放");
    }
    // 窗口工程（options.windows 非空）即使本方法不是启动方法，也必须在
    // 序言幂等构造全局/程序集结构（启动方法可能被降级为空桩）。
    std::vector<window::WindowVariableRef> windows(1);
    codegen::MethodCodegenOptions window_options;
    window_options.windows = &windows;
    auto window_code = codegen::generate_method_ex(
        program, program.methods[0], layout, window_options);
    if (!window_code.ok()) return window_code.status();
    std::size_t window_allocs = 0;
    for (const codegen::GlobalFixup& fixup : window_code.value().fixups) {
        if (fixup.symbol == "_krnl_MMalloc") ++window_allocs;
    }
    if (window_allocs < 2) {
        return fail(
            "w20c1_top_struct_slot: 窗口方法序言未构造全局结构 (allocs=" +
            std::to_string(window_allocs) + ")");
    }
    return {};
}

// W20c1 小数型（float32）原始字节审计：JIT 执行后直接检查数据区。
// ECL 实测：1.5→00 00 C0 3F、1.1→CD CC 8C 3F（就近舍入）、3→00 00 40 40、
// 4.5→00 00 90 40；double 1.1 写 float 槽同样是 CD CC 8C 3F。
Status test_w20c1_float32_raw() {
    if (sizeof(void*) != 4) return {};  // 非 32 位构建跳过 JIT。

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    constexpr std::uint32_t kFloat = 0x80000501u;
    constexpr std::uint32_t kInt = 0x80000301u;

    const std::uint32_t type_tag = 0x0A000021u;
    w20c1_add_type(program, builder, type_tag, "小数结构",
                   {{0x0B000201u, kFloat, "x"},
                    {0x0B000202u, kFloat, "y"},
                    {0x0B000203u, kInt, "z"},
                    {0x0B000204u, kFloat, "w"}});

    const std::uint32_t struct_tag = 0x03100021u;
    program.vars.push_back(
        w17_var_decl(builder, struct_tag, type_tag, "p"));
    const std::uint32_t scalar_tag = 0x03100022u;
    program.vars.push_back(
        w17_var_decl(builder, scalar_tag, kFloat, "g"));
    const std::uint32_t array_tag = 0x03100023u;
    {
        ast::VarDecl decl = w17_var_decl(builder, array_tag, kFloat, "ga");
        decl.dims = 1;
        const std::uint32_t lengths[] = {3};
        decl.dim_lens = builder.add_dim_lens(lengths);
        program.vars.push_back(decl);
    }
    program.globals = ast::Range{
        static_cast<std::uint32_t>(program.vars.size() - 3), 3};

    const ast::ExprId x = w20c1_member(builder, struct_tag, 0x0B000201u, "x");
    const ast::ExprId y = w20c1_member(builder, struct_tag, 0x0B000202u, "y");
    const ast::ExprId z = w20c1_member(builder, struct_tag, 0x0B000203u, "z");
    const ast::ExprId w = w20c1_member(builder, struct_tag, 0x0B000204u, "w");
    const ast::ExprId g = w17_variable(builder, scalar_tag);

    const ast::StmtId assign_x =
        w17_assign(builder, x, w17_double_literal(builder, 1.1));
    const ast::StmtId assign_y =
        w17_assign(builder, y, w17_int_literal(builder, 3));
    const ast::StmtId assign_z =
        w17_assign(builder, z, w17_double_literal(builder, 1.5));
    const ast::StmtId assign_w =
        w17_assign(builder, w, w17_double_literal(builder, 3.25));
    const ast::StmtId assign_g =
        w17_assign(builder, g, w17_double_literal(builder, 1.5));
    const ast::StmtId ret = w17_return(builder, x);
    const ast::StmtId body = w17_block(
        builder, {assign_x, assign_y, assign_z, assign_w, assign_g, ret});

    ast::Method method;
    method.name = builder.intern("_启动子程序");
    method.tag = 0x01000021u;
    method.ret_type = kInt;
    method.body = body;
    program.methods.push_back(method);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    const codegen::ProgramDataLayout& layout = built.value();

    // 结构成员：x/y/w 4B float 槽、z 4B int 槽，块大小 16。
    const codegen::StructLayout* structure = layout.find_struct(type_tag);
    if (structure == nullptr || structure->size != 16) {
        return fail("w20c1_float32 raw: struct layout missing/size != 16");
    }
    const codegen::StructField* fx = structure->field_by_tag(0x0B000201u);
    const codegen::StructField* fy = structure->field_by_tag(0x0B000202u);
    if (fx == nullptr || fx->type != codegen::ValueType::Float ||
        fx->size != 4 || fx->offset != 0 ||
        fy == nullptr || fy->type != codegen::ValueType::Float ||
        fy->size != 4 || fy->offset != 4) {
        return fail("w20c1_float32 raw: float member is not Float/4B");
    }

    const codegen::DataVariable* struct_data = layout.find(struct_tag);
    const codegen::DataVariable* scalar_data = layout.find(scalar_tag);
    const codegen::DataVariable* array_data = layout.find(array_tag);
    // 阶段 3：结构全局变量是 4B 指针槽，块大小为 struct_size。
    if (struct_data == nullptr || struct_data->size != 4 ||
        !struct_data->is_struct || struct_data->struct_size != 16 ||
        scalar_data == nullptr || scalar_data->size != 4 ||
        array_data == nullptr || !array_data->is_array ||
        array_data->array_block_size != 20) {
        return fail("w20c1_float32 raw: data layout mismatch");
    }

    codegen::MethodCodegenOptions options;
    options.init_global_arrays = true;
    // 检查序言写入的原始数据区字节；关闭退出析构以免槽被清空。
    options.global_cleanup = false;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout, options);
    if (!generated.ok()) return generated.status();
    codegen::GeneratedMethod code = generated.take();
    W17JitMemory memory;
    if (auto status = w17_prepare(code, layout, memory); !status.ok()) {
        return status;
    }
    const int result = ecxx_jit_invoke0(memory.code);

    const auto* bytes = static_cast<const std::uint8_t*>(memory.data);
    const std::uint8_t struct_expected[16] = {
        0xCD, 0xCC, 0x8C, 0x3F,  // x = 1.1f（double 1.1 → 就近舍入）
        0x00, 0x00, 0x40, 0x40,  // y = 3.0f（int → float）
        0x01, 0x00, 0x00, 0x00,  // z = (int)1.5 = 1
        0x00, 0x00, 0x50, 0x40}; // w = 3.25f
    std::uint32_t struct_block = 0;
    std::memcpy(&struct_block, bytes + struct_data->offset,
                sizeof(struct_block));
    if (struct_block == 0) {
        return fail("w20c1_float32 raw: struct slot is null");
    }
    const std::uint8_t* struct_raw =
        reinterpret_cast<const std::uint8_t*>(
            static_cast<std::uintptr_t>(struct_block));
    for (std::size_t i = 0; i < sizeof(struct_expected); ++i) {
        if (struct_raw[i] != struct_expected[i]) {
            return fail("w20c1_float32 raw: struct byte[" +
                        std::to_string(i) + "]=" +
                        std::to_string(struct_raw[i]) + " expected " +
                        std::to_string(struct_expected[i]));
        }
    }
    const std::uint8_t scalar_expected[4] = {0x00, 0x00, 0xC0, 0x3F};
    const std::uint8_t* scalar_raw = bytes + scalar_data->offset;
    for (std::size_t i = 0; i < sizeof(scalar_expected); ++i) {
        if (scalar_raw[i] != scalar_expected[i]) {
            return fail("w20c1_float32 raw: scalar byte[" +
                        std::to_string(i) + "]=" +
                        std::to_string(scalar_raw[i]) + " expected " +
                        std::to_string(scalar_expected[i]));
        }
    }
    // 数组元素 4B 宽由块大小断言（3 元素 → 8+3*4=20B）；元素写入/读回
    // 的 float32 语义由 e2e 用例（局部/全局/成员数组、加入成员）覆盖。
    if (result != 1) {
        return fail("w20c1_float32 raw: float->int return " +
                    std::to_string(result) + " expected 1");
    }
    return {};
}

// W9c：字节集字面量/常量静态块必须写入 econst（与文本常量同保护区），
// 数组字面量块仍留 .rdata；符号节归属与块内容都要可验证。
Status test_w9c_bin_econst() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w9c: cannot create temp directory");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w9c_bin_econst\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W9c 字节集 econst\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main, , W9c 字节集 econst\n"
        "\n"
        ".子程序 首元素, 整数型, , 数组首元素\n"
        ".参数 数组参数, 整数型, 数组\n"
        "    返回 (数组参数 [1])\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        "    .局部变量 b, 字节集\n"
        "    b ＝ {1, 2, 3}\n"
        "    标准输出 (1, “hi” ＋ 到文本 (首元素 ({4, 5, 6})))\n"
        "    返回 (0)\n";
    Status status = w13b_write_project(
        directory, {{"配置.config.json", config},
                    {"代码/main.e.txt", body}});
    ast::Program program;
    if (status.ok()) status = w16_load_txt_probe(directory, program);
    codegen::ProgramObjectOptions options;
    auto generated =
        status.ok() ? codegen::generate_program_object(program, options)
                    : common::Result<codegen::ProgramObject>(
                          status);
    remove_directory_tree(directory);
    if (!status.ok()) return status;
    if (!generated.ok()) return generated.status();
    auto parsed = parse_coff_object(generated.value().object);
    if (!parsed.ok()) return parsed.status();
    const ParsedCoff& coff = parsed.value();

    std::size_t econst_index = coff.sections.size();
    std::size_t rdata_index = coff.sections.size();
    for (std::size_t i = 0; i < coff.sections.size(); ++i) {
        if (coff.sections[i].name == "econst") econst_index = i;
        if (coff.sections[i].name == ".rdata") rdata_index = i;
    }
    if (econst_index == coff.sections.size()) {
        return fail("w9c: 字节集字面量未生成 econst 节");
    }
    const std::vector<std::uint8_t>& econst =
        coff.sections[econst_index].data;
    if (econst.empty()) return fail("w9c: econst 节为空");
    if (coff.sections[econst_index].characteristics != 0x40300000u) {
        return fail("w9c: econst 节特性不是 data/read/4B");
    }
    if (rdata_index == coff.sections.size()) {
        return fail("w9c: 未生成 .rdata 节（数组字面量块应在其中）");
    }

    // 文本常量仍在 econst。
    const std::vector<std::uint8_t> text_bytes = {'h', 'i', 0};
    bool text_found = false;
    for (std::size_t i = 0; i + text_bytes.size() <= econst.size(); ++i) {
        if (std::memcmp(econst.data() + i, text_bytes.data(),
                        text_bytes.size()) == 0) {
            text_found = true;
            break;
        }
    }
    if (!text_found) return fail("w9c: econst 未包含文本常量 \"hi\"");

    std::size_t bin_symbols = 0;
    std::size_t arr_symbols = 0;
    for (const ParsedCoffSymbol& symbol : coff.symbols) {
        if (symbol.name.rfind("__ecxx_bin", 0) == 0) {
            ++bin_symbols;
            if (symbol.section_number !=
                static_cast<std::int16_t>(econst_index + 1)) {
                return fail("w9c: 字节集块符号不在 econst: " + symbol.name);
            }
            const std::size_t offset = symbol.value;
            std::uint32_t ref = 0;
            std::uint32_t size = 0;
            if (!read_u32_at(econst, offset, ref) ||
                !read_u32_at(econst, offset + 4, size)) {
                return fail("w9c: 字节集块头越界: " + symbol.name);
            }
            if (ref != 1 || size != 3) {
                return fail("w9c: 字节集块头不符: " + symbol.name);
            }
            if (offset + 8 + 3 > econst.size() ||
                econst[offset + 8] != 1 || econst[offset + 9] != 2 ||
                econst[offset + 10] != 3) {
                return fail("w9c: 字节集块内容不符: " + symbol.name);
            }
        } else if (symbol.name.rfind("__ecxx_arr_", 0) == 0) {
            ++arr_symbols;
            if (symbol.section_number !=
                static_cast<std::int16_t>(rdata_index + 1)) {
                return fail("w9c: 数组字面量块未留在 .rdata: " +
                            symbol.name);
            }
        }
    }
    if (bin_symbols == 0) return fail("w9c: 未找到 __ecxx_bin_ 静态块符号");
    if (arr_symbols == 0) return fail("w9c: 未找到 __ecxx_arr_ 静态块符号");
    return {};
}

// ---------- W25 批次 B：窗口单元局部/成员变量 8B 槽与单元命令 ----------
//
// ECL 1.2.5.7 实测（Libfn.obj 反汇编）：
//   取标记组件(428)/取事件组件(209)/取所找到组件(654) 的静态 ABI 都是
//   fn(pRet, argc, args)，pRet 12B = {obj, unit, typeCode}；调用点按目标
//   声明类型做 `cmp ecx,<type>; je; MReportError(5, methodTag, offset)`。
// 这些测试只检查方法码/布局，不运行外部进程（默认快速自测）。






// R17-6：统计某个外部符号的引用点数（区分“逐元素释放 + 块释放”与
// 旧 LinkImage“整段跳过元素、只释放块”）。
// 统计代码段中某个 32 位立即数出现次数（N5-1：确认运行期 dt 检查只出现在
// 选中路径，未被未选分支提前发射）。




// 局部窗口单元变量：8B {obj,unit} 槽 + 取标记组件返回值写入 +
// 运行期类型检查 + `ed.内容` 组件属性写（MWriteProperty）。
Status test_w25_unit_local_assign() {
    constexpr std::uint32_t kEditType = 0x00010005u;  // 编辑框
    constexpr std::uint32_t kLocalTag = 0x25000001u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kLocalTag, kEditType, "ed"));

    const ast::ExprId ed = w17_variable(builder, kLocalTag);
    const ast::ExprId get_marker =
        w17_core_call(builder, 428, {w17_int_literal(builder, 1)});
    const ast::StmtId assign_unit = w17_assign(builder, ed, get_marker);
    // ed.内容 = "X"（编辑框属性表 1 基 tag 9 = 内容，文本属性）。
    const ast::ExprId content = w25_member_expr(
        builder, w17_variable(builder, kLocalTag), 9, kEditType);
    const ast::StmtId assign_text =
        w17_assign(builder, content, w25_text_literal(builder, "X"));

    ast::Method method;
    method.name = builder.intern("_窗口1_创建完毕");
    method.tag = 0x04000002u;
    method.owner = 0x19000001u;
    method.ret_type = 0;
    method.body = w17_block(builder, {assign_unit, assign_text});
    method.locals = ast::Range{0, 1};
    program.methods.push_back(method);
    W25WindowFixture fixture = w25_window_fixture(builder, method.owner);
    program.windows.push_back(fixture.window);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::MethodCodegenOptions options;
    options.windows = &fixture.refs;
    auto generated =
        codegen::generate_method_ex(program, program.methods[0],
                                    layout.value(), options);
    if (!generated.ok()) return generated.status();
    const codegen::GeneratedMethod& code = generated.value();
    const codegen::VariableSlot* slot = code.layout.find(kLocalTag);
    if (slot == nullptr || !slot->is_component || slot->size != 8) {
        return fail(
            "w25_unit_local_assign: 局部窗口单元变量不是 8B 组件槽");
    }
    if (!w25_has_fixup(code, "_krnln_fnGetSpecTagUnit")) {
        return fail("w25_unit_local_assign: 缺少 GetSpecTagUnit 调用");
    }
    if (!w25_has_fixup(code, "_krnl_MReportError")) {
        return fail("w25_unit_local_assign: 缺少运行期类型检查");
    }
    if (!w25_has_fixup(code, "_krnl_MWriteProperty")) {
        return fail("w25_unit_local_assign: 缺少组件属性写");
    }
    if (!w25_has_u32(code, kEditType)) {
        return fail("w25_unit_local_assign: 类型检查立即数不是 0x10005");
    }
    return {};
}

// 程序集变量（0x15 空间）声明为 krnln LDT_WIN_UNIT：8B 槽；`List =
// 窗口.控件` 按 {窗口对象 TAG, 控件 TAG} 8B 常量浅拷贝，不走 MWriteProperty。
Status test_w25_window_control_assign() {
    constexpr std::uint32_t kButtonType = 0x0001000Bu;  // 按钮
    constexpr std::uint32_t kListTag = 0x15000001u;
    constexpr std::uint32_t kWindowObjectTag = 0x52000001u;
    constexpr std::uint32_t kButtonTag = 0x16000001u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kListTag, kButtonType, "List"));
    ast::Assembly assembly;
    assembly.tag = 0x19000001u;
    assembly.name = builder.intern("窗口程序集_窗口1");
    assembly.members = ast::Range{0, 1};
    program.assemblies.push_back(assembly);

    const ast::ExprId list = w17_variable(builder, kListTag);
    const ast::ExprId window = w17_variable(builder, kWindowObjectTag);
    const ast::ExprId control =
        w25_member_expr(builder, window, kButtonTag, 0);
    ast::Method method;
    method.name = builder.intern("_窗口1_创建完毕");
    method.tag = 0x04000002u;
    method.owner = assembly.tag;
    method.ret_type = 0;
    method.body = w17_block(builder, {w17_assign(builder, list, control)});
    program.methods.push_back(method);
    W25WindowFixture fixture = w25_window_fixture(builder, method.owner);
    program.windows.push_back(fixture.window);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::DataVariable* data = layout.value().find(kListTag);
    if (data == nullptr || !data->is_component || data->size != 8) {
        return fail(
            "w25_window_control_assign: 窗口单元程序集变量不是 8B 组件槽");
    }
    codegen::MethodCodegenOptions options;
    options.windows = &fixture.refs;
    auto generated =
        codegen::generate_method_ex(program, program.methods[0],
                                    layout.value(), options);
    if (!generated.ok()) return generated.status();
    const codegen::GeneratedMethod& code = generated.value();
    if (!w25_has_u32(code, kWindowObjectTag) ||
        !w25_has_u32(code, kButtonTag)) {
        return fail("w25_window_control_assign: 缺少 {窗口,控件} 常量");
    }
    if (w25_has_fixup(code, "_krnl_MWriteProperty") ||
        w25_has_fixup(code, "_krnl_MReadProperty")) {
        return fail("w25_window_control_assign: 对象成员赋值不应走属性 API");
    }
    return {};
}

// 取事件组件：0 实参，返回 {obj,unit,type}；写入 8B 局部槽并做类型检查。
Status test_w25_event_unit_assign() {
    constexpr std::uint32_t kButtonType = 0x0001000Bu;
    constexpr std::uint32_t kLocalTag = 0x25000002u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kLocalTag, kButtonType, "ev"));
    const ast::ExprId ev = w17_variable(builder, kLocalTag);
    const ast::ExprId get_event = w17_core_call(builder, 209, {});
    ast::Method method;
    method.name = builder.intern("_按钮1_被单击");
    method.tag = 0x04000003u;
    method.owner = 0x19000001u;
    method.ret_type = 0;
    method.body = w17_block(builder, {w17_assign(builder, ev, get_event)});
    method.locals = ast::Range{0, 1};
    program.methods.push_back(method);
    W25WindowFixture fixture = w25_window_fixture(builder, method.owner);
    program.windows.push_back(fixture.window);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::MethodCodegenOptions options;
    options.windows = &fixture.refs;
    auto generated =
        codegen::generate_method_ex(program, program.methods[0],
                                    layout.value(), options);
    if (!generated.ok()) return generated.status();
    const codegen::GeneratedMethod& code = generated.value();
    const codegen::VariableSlot* slot = code.layout.find(kLocalTag);
    if (slot == nullptr || !slot->is_component || slot->size != 8) {
        return fail("w25_event_unit_assign: 局部槽不是 8B 组件槽");
    }
    if (!w25_has_fixup(code, "_krnln_fnGetEventUnit")) {
        return fail("w25_event_unit_assign: 缺少 GetEventUnit 调用");
    }
    if (!w25_has_fixup(code, "_krnl_MReportError") ||
        !w25_has_u32(code, kButtonType)) {
        return fail("w25_event_unit_assign: 缺少运行期类型检查");
    }
    return {};
}

// B130：平铺程序集（owner 不是窗口程序集）方法引用窗口控件属性时，
// 不能按方法 owner 反查所属窗口；必须按控件 TAG 全局唯一匹配到
// WindowVariableRef.owner_object_tag。`编辑框1.内容 = "X"` 的
// MWriteProperty 第 1 参数应为所属窗口对象 TAG，而不是 0 或其它窗口。
Status test_b130_flat_assembly_control_property() {
    constexpr std::uint32_t kEditType = 0x00010005u;  // 编辑框
    constexpr std::uint32_t kFlatAssembly = 0x09000001u;
    constexpr std::uint32_t kWindowObjectTag = 0x52000001u;
    constexpr std::uint32_t kOtherWindowTag = 0x52000002u;
    constexpr std::uint32_t kEditTag = 0x16000001u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    // 编辑框1.内容 = "X"（编辑框属性表 1 基 tag 9 = 内容）。
    const ast::ExprId content = w25_member_expr(
        builder, w17_variable(builder, kEditTag), 9, kEditType);
    const ast::StmtId assign_text =
        w17_assign(builder, content, w25_text_literal(builder, "X"));
    ast::Method method;
    method.name = builder.intern("addHuenLog");
    method.tag = 0x04000001u;
    method.owner = kFlatAssembly;  // 平铺程序集，不绑定任何窗口
    method.ret_type = 0;
    method.body = w17_block(builder, {assign_text});
    program.methods.push_back(method);
    // 两个窗口 → window_object_tag_for_method 无法用“唯一窗口”兜底，
    // 强制走控件 TAG → 所属窗口的反查。
    W25WindowFixture first = w25_window_fixture(builder, 0x19000001u);
    program.windows.push_back(first.window);
    ast::Window second;
    second.asm_tag = 0x19000003u;
    second.self_tag = 0x06000002u;
    second.name = builder.intern("窗口2");
    program.windows.push_back(second);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();

    std::vector<window::WindowVariableRef> refs = first.refs;  // 窗口1
    window::WindowVariableRef other;
    other.tag = kOtherWindowTag;
    other.object_tag = kOtherWindowTag;
    other.self_tag = 0x06000002u;
    other.name = "窗口2";
    refs.push_back(other);
    window::WindowVariableRef edit;
    edit.tag = kEditTag;
    edit.object_tag = kEditTag;
    edit.type_code = kEditType;
    edit.owner_object_tag = kWindowObjectTag;  // 所属窗口1
    edit.name = "编辑框1";
    refs.push_back(edit);

    codegen::MethodCodegenOptions options;
    options.windows = &refs;
    auto generated =
        codegen::generate_method_ex(program, program.methods[0],
                                    layout.value(), options);
    if (!generated.ok()) return generated.status();
    const codegen::GeneratedMethod& code = generated.value();
    if (!w25_has_fixup(code, "_krnl_MWriteProperty")) {
        return fail(
            "b130_flat_assembly_control_property: 缺少 MWriteProperty");
    }
    if (!w25_has_u32(code, kWindowObjectTag) ||
        !w25_has_u32(code, kEditTag)) {
        return fail(
            "b130_flat_assembly_control_property: 未使用所属窗口/控件 TAG");
    }
    if (w25_has_u32(code, kOtherWindowTag)) {
        return fail(
            "b130_flat_assembly_control_property: 使用了错误窗口 TAG");
    }

    // 负例：同一控件 TAG 登记到两个不同窗口（歧义）时不得猜测，必须报错。
    std::vector<window::WindowVariableRef> ambiguous = first.refs;
    ambiguous.push_back(other);
    window::WindowVariableRef edit_a = edit;
    edit_a.owner_object_tag = kWindowObjectTag;
    ambiguous.push_back(edit_a);
    window::WindowVariableRef edit_b = edit;
    edit_b.owner_object_tag = kOtherWindowTag;
    ambiguous.push_back(edit_b);
    codegen::MethodCodegenOptions ambiguous_options;
    ambiguous_options.windows = &ambiguous;
    auto ambiguous_method =
        codegen::generate_method_ex(program, program.methods[0],
                                    layout.value(), ambiguous_options);
    if (ambiguous_method.ok()) {
        return fail(
            "b130_flat_assembly_control_property: 歧义控件 TAG 未报错");
    }
    return {};
}

// 批 74：DLL 模板（___eapp_info+4=1、`_DllMain@12`、导出符号）。
Status test_b74_dll_template() {
    codegen::MinimalTemplateOptions options;
    options.user_code = {0xC3};  // 1B 兜底方法码
    options.use_ecl_empty_code = false;
    options.dll = true;
    options.skip_message_loop = true;
    options.dll_exports.push_back({"ecxx_exp_0", 1});
    auto generated = codegen::emit_minimal_object(options);
    if (!generated.ok()) return generated.status();
    auto parsed_result = parse_coff_object(generated.value().object);
    if (!parsed_result.ok()) return parsed_result.status();
    const ParsedCoff& parsed = parsed_result.value();
    constexpr std::size_t kInvalid = static_cast<std::size_t>(-1);

    // ___eapp_info+4 = 1（DLL）。
    const std::size_t eapp = coff_find_symbol(parsed, "___eapp_info");
    if (eapp == kInvalid) return fail("b74_dll_template: 缺少 ___eapp_info");
    const ParsedCoffSymbol& eapp_symbol = parsed.symbols[eapp];
    if (eapp_symbol.section_number <= 0 ||
        static_cast<std::size_t>(eapp_symbol.section_number) >
            parsed.sections.size()) {
        return fail("b74_dll_template: ___eapp_info 节号非法");
    }
    const std::vector<std::uint8_t>& eapp_data =
        parsed.sections[static_cast<std::size_t>(eapp_symbol.section_number) - 1]
            .data;
    if (eapp_data.size() < 8 || eapp_data[4] != 1 || eapp_data[5] != 0 ||
        eapp_data[6] != 0 || eapp_data[7] != 0) {
        return fail("b74_dll_template: ___eapp_info+4 不是 1");
    }

    // `_DllMain@12` 定义在 ecode，偏移 = 1 + 2 + 49 + 12 = 64。
    const std::size_t dllmain = coff_find_symbol(parsed, "_DllMain@12");
    if (dllmain == kInvalid) return fail("b74_dll_template: 缺少 _DllMain@12");
    const ParsedCoffSymbol& dllmain_symbol = parsed.symbols[dllmain];
    const std::size_t ecode_index =
        static_cast<std::size_t>(parsed.symbols[coff_find_symbol(
            parsed, "ecode")].section_number) - 1;
    if (static_cast<std::size_t>(dllmain_symbol.section_number) - 1 !=
        ecode_index) {
        return fail("b74_dll_template: _DllMain@12 不在 ecode 节");
    }
    if (dllmain_symbol.value != 64) {
        return fail("b74_dll_template: _DllMain@12 偏移 " +
                    std::to_string(dllmain_symbol.value) + " != 64");
    }
    const std::vector<std::uint8_t>& ecode = parsed.sections[ecode_index].data;
    // B98-2：attach 调 `_EStartup`，detach（reason 0）调清理回调（无槽时
    // 为 E-1 的 C3 桩）。call 目标是同节本地偏移，不再产生重定位。
    static constexpr std::uint8_t kDllMainBytes[] = {
        0x8B, 0x44, 0x24, 0x08,              // mov eax,[esp+8]
        0x83, 0xF8, 0x01,                    // cmp eax,1
        0x74, 0x0C,                          // je attach
        0x85, 0xC0,                          // test eax,eax
        0x74, 0x17,                          // je detach
        0xB8, 0x01, 0x00, 0x00, 0x00,        // mov eax,1
        0xC2, 0x0C, 0x00,                    // ret 12
        0x60,                                // attach: pusha
        0xE8, 0xA8, 0xFF, 0xFF, 0xFF,        // call _EStartup（ecode 内）
        0x61,                                // popa
        0xB8, 0x01, 0x00, 0x00, 0x00,        // mov eax,1
        0xC2, 0x0C, 0x00,                    // ret 12
        0x60,                                // detach: pusha
        0xE8, 0x98, 0xFF, 0xFF, 0xFF,        // call E-1 空桩（ecode 内）
        0x61,                                // popa
        0xB8, 0x01, 0x00, 0x00, 0x00,        // mov eax,1
        0xC2, 0x0C, 0x00,                    // ret 12
    };
    if (ecode.size() < dllmain_symbol.value + sizeof(kDllMainBytes)) {
        return fail("b74_dll_template: ecode 长度不足");
    }
    for (std::size_t i = 0; i < sizeof(kDllMainBytes); ++i) {
        if (ecode[dllmain_symbol.value + i] != kDllMainBytes[i]) {
            return fail("b74_dll_template: _DllMain@12 字节不匹配 @" +
                        std::to_string(i));
        }
    }
    // attach 分支 call 的目标 = _EStartup（ecode+3）。
    std::int32_t attach_rel = 0;
    std::memcpy(&attach_rel,
                ecode.data() + dllmain_symbol.value + 23, 4);
    if (static_cast<std::int64_t>(dllmain_symbol.value + 27) + attach_rel !=
        3) {
        return fail("b74_dll_template: attach call 目标不是 _EStartup");
    }

    // 导出符号 >8 字符走 COFF string table，必须能按名找到。
    const std::size_t export_symbol = coff_find_symbol(parsed, "ecxx_exp_0");
    if (export_symbol == kInvalid) {
        return fail("b74_dll_template: 缺少导出符号 ecxx_exp_0");
    }
    if (parsed.symbols[export_symbol].value != 1 ||
        static_cast<std::size_t>(
            parsed.symbols[export_symbol].section_number) - 1 != ecode_index) {
        return fail("b74_dll_template: 导出符号偏移/节号错误");
    }

    // W36b：默认 VC6 静态 DLL 不再生成本 OBJ 的 `_DllMain@12`（由 MFC
    // dllmodul.obj 提供；本 OBJ 再定义会 LNK2005）。导出 thunk 仍然存在。
    options.emit_custom_dllmain = false;
    auto without = codegen::emit_minimal_object(options);
    if (!without.ok()) return without.status();
    auto without_parsed = parse_coff_object(without.value().object);
    if (!without_parsed.ok()) return without_parsed.status();
    if (coff_find_symbol(without_parsed.value(), "_DllMain@12") != kInvalid) {
        return fail("b74_dll_template: emit_custom_dllmain=false 仍定义 "
                    "_DllMain@12");
    }
    if (coff_find_symbol(without_parsed.value(), "ecxx_exp_0") == kInvalid) {
        return fail("b74_dll_template: emit_custom_dllmain=false 丢失导出符号");
    }
    return {};
}

// B139：同一方法内仅被注释/空语句分隔的两段 `置入代码`，ECL 视作一段连续
// 机器码。第二段常是第一段 `call` 到达的内部辅助块（其 `ret M` 只返回调用
// 点），方法真实出口是第一段末尾的 `ret 帧`。修复前扫描按段各取尾部 ret，
// 得到 8/4 冲突并硬失败；修复后按声明形参帧（8）取方法清理字节，普通尾声
// 也发 `ret 8`（callee-clean）。负例：相邻块清理值与形参帧都不符时仍报错。
Status test_b139_raw_ret_internal_helper() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b139: 临时目录失败");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b139_rawret\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B139 raw ret internal helper\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 r, 整数型\n"
        "    r ＝ hh (1, 2)\n"
        "    标准输出 (, 到文本 (r) ＋ 字符 (10))\n"
        "    返回 (0)\n"
        ".子程序 hh, 整数型\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    ' 分隔注释（不产生代码，段仍直线相邻）\n"
        "    置入代码 ({ 184, 42, 0, 0, 0, 201, 194, 8, 0 })\n"
        "    ' }\n"
        "    置入代码 ({ 184, 7, 0, 0, 0, 201, 194, 4, 0 })\n"
        "    返回 (0)\n";
    const std::string negative_body =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 bb, 整数型\n"
        ".参数 a, 整数型\n"
        "    ' 相邻块清理值 8/12 都不等于形参帧 4：真实冲突仍须报错\n"
        "    置入代码 ({ 184, 1, 0, 0, 0, 201, 194, 8, 0 })\n"
        "    ' }\n"
        "    置入代码 ({ 184, 2, 0, 0, 0, 201, 194, 12, 0 })\n"
        "    返回 (0)\n";
    Status status = w13b_write_project(
        directory, {{"配置.config.json", config},
                    {"代码/main.static.e.txt", body}});
    ast::Program program;
    if (status.ok()) status = w16_load_txt_probe(directory, program);
    codegen::ProgramObjectOptions options;
    auto generated =
        status.ok() ? codegen::generate_program_object(program, options)
                    : common::Result<codegen::ProgramObject>(status);
    remove_directory_tree(directory);
    if (!status.ok()) return status;
    if (!generated.ok()) {
        return fail("b139: 相邻内联段（辅助块）应放行，实际报错: " +
                    generated.status().to_string());
    }
    // 方法机器码在 COFF 的 ecode 节（默认路径不保留 ProgramObject::code），
    // 解析 OBJ 后在各节数据里查找。
    auto parsed = parse_coff_object(generated.value().object);
    if (!parsed.ok()) return parsed.status();
    const ParsedCoff& coff = parsed.value();
    const auto contains = [&](std::initializer_list<std::uint8_t> needle) {
        for (const ParsedCoffSection& section : coff.sections) {
            if (needle.size() > section.data.size()) continue;
            for (std::size_t i = 0; i + needle.size() <= section.data.size();
                 ++i) {
                std::size_t k = 0;
                for (; k < needle.size(); ++k) {
                    if (section.data[i + k] != *(needle.begin() + k)) break;
                }
                if (k == needle.size()) return true;
            }
        }
        return false;
    };
    // 段1 真实出口 `leave; ret 8`、段2 辅助块 `leave; ret 4` 都应原样发射。
    if (!contains({0xC9, 0xC2, 0x08, 0x00})) {
        return fail("b139: 缺少段1 真实出口 ret 8");
    }
    if (!contains({0xC9, 0xC2, 0x04, 0x00})) {
        return fail("b139: 缺少段2 辅助块 ret 4");
    }
    // 方法普通尾声必须 callee-clean `mov esp,ebp; pop ebp; ret 8`（帧），
    // 不能误取辅助块的 4。
    if (!contains({0x8B, 0xE5, 0x5D, 0xC2, 0x08, 0x00})) {
        return fail("b139: 普通尾声不是 callee-clean ret 8");
    }
    if (contains({0x8B, 0xE5, 0x5D, 0xC2, 0x04, 0x00})) {
        return fail("b139: 普通尾声误用辅助块清理值 ret 4");
    }

    // 负例：相邻块 8/12 且形参帧 4，三者不一致，仍是真实冲突，必须报错。
    const std::string negative_directory = unique_w16a_directory();
    if (negative_directory.empty()) return fail("b139: 负例临时目录失败");
    status = w13b_write_project(
        negative_directory, {{"配置.config.json", config},
                             {"代码/main.static.e.txt", negative_body}});
    ast::Program negative_program;
    if (status.ok()) {
        status = w16_load_txt_probe(negative_directory, negative_program);
    }
    auto negative =
        status.ok()
            ? codegen::generate_program_object(negative_program, options)
            : common::Result<codegen::ProgramObject>(status);
    remove_directory_tree(negative_directory);
    if (!status.ok()) return status;
    if (negative.ok()) {
        return fail("b139: 相邻块清理值都不等于形参帧仍被放行");
    }
    const std::string message = negative.status().to_string();
    if (message.find("raw ret") == std::string::npos) {
        return fail("b139: 负例诊断缺少 raw ret: " + message);
    }
    return {};
}

}  // namespace detail
}  // namespace ecxx::cli
