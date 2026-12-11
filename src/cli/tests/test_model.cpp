// ecxx — test_model.cpp 自测用例
#include "cli/tests/self_test_common.h"

namespace ecxx::cli {
namespace detail {

W4Stats g_w4_stats;

Status write_gbk_lenstr(common::ByteWriter& writer, std::string_view utf8) {
    auto gbk = common::utf8_to_gbk(utf8);
    if (!gbk.ok()) return gbk.status();
    writer.write_u32(static_cast<std::uint32_t>(gbk.value().size()));
    writer.write_bytes(gbk.value().data(), gbk.value().size());
    return {};
}

struct SynthVar {
    std::uint32_t tag = 0;
    std::uint32_t type_code = 0;
    std::uint16_t flags = 0;
    std::uint8_t dims = 0;
    std::uint32_t dim_length = 0;
    std::string_view name;
    std::string_view remark;
};

// 变量表：[n][size][TAG×n][记录起点偏移×n][记录区]。
Status write_synth_var_table(common::ByteWriter& writer,
                             std::span<const SynthVar> vars) {
    std::vector<std::vector<std::uint8_t>> records;
    std::vector<std::uint32_t> record_offsets;
    records.reserve(vars.size());
    record_offsets.reserve(vars.size());

    std::uint64_t records_size = 0;
    for (const SynthVar& var : vars) {
        auto name = common::utf8_to_gbk(var.name);
        if (!name.ok()) return name.status();
        auto remark = common::utf8_to_gbk(var.remark);
        if (!remark.ok()) return remark.status();

        const std::uint64_t step = 4u + 2u + 1u + 4u * var.dims +
                                   name.value().size() + 1u +
                                   remark.value().size() + 1u;
        if (step > 0xFFFFFFFFu) return fail("synthetic variable step too large");
        if (records_size + 4 + step > 0xFFFFFFFFu) {
            return fail("synthetic variable table too large");
        }
        record_offsets.push_back(static_cast<std::uint32_t>(records_size));

        common::ByteWriter record;
        record.write_u32(static_cast<std::uint32_t>(step));
        record.write_u32(var.type_code);
        record.write_u16(var.flags);
        record.write_u8(var.dims);
        for (std::uint8_t i = 0; i < var.dims; ++i) {
            record.write_u32(var.dim_length);
        }
        record.write_cstr(name.value());
        record.write_cstr(remark.value());
        if (record.size() != 4 + step) {
            return fail("synthetic variable step mismatch");
        }
        records_size += 4u + step;
        records.push_back(record.take());
    }

    const std::uint64_t size =
        static_cast<std::uint64_t>(vars.size()) * 8u + records_size;
    if (size > 0xFFFFFFFFu) return fail("synthetic variable table size overflow");
    writer.write_u32(static_cast<std::uint32_t>(vars.size()));
    writer.write_u32(static_cast<std::uint32_t>(size));
    for (const SynthVar& var : vars) writer.write_u32(var.tag);
    for (const std::uint32_t offset : record_offsets) writer.write_u32(offset);
    for (const auto& record : records) writer.write_bytes(record);
    return {};
}

// R22-R4：单条记录 step 比真实体长多 4B，offset 表仍指向真实下一条
// 记录起点（其他杂项模块.e zlibwapi_unzip 参数表的 ECL 导出形态）。
// invalid_next=true 时再破坏下一条记录的 step，验证容错不会吞掉其它异常；
// inflate_last=true 时改为膨胀最后一条记录，验证最后一条仍以 table_end
// 为准（不得用 offset 表放宽表尾）。
Status write_synth_var_table_inflated_first(common::ByteWriter& writer,
                                            std::span<const SynthVar> vars,
                                            bool invalid_next,
                                            bool inflate_last) {
    if (vars.empty()) {
        return fail("inflated variable table requires at least one record");
    }
    common::ByteWriter table;
    if (auto status = write_synth_var_table(table, vars); !status.ok()) {
        return status;
    }
    std::vector<std::uint8_t> bytes = table.take();
    const std::size_t records_start = 8 + 8u * vars.size();
    if (records_start + 4 > bytes.size()) {
        return fail("inflated variable table truncated");
    }
    const auto read_step = [&bytes](std::size_t at) {
        return static_cast<std::uint32_t>(bytes[at]) |
               (static_cast<std::uint32_t>(bytes[at + 1]) << 8) |
               (static_cast<std::uint32_t>(bytes[at + 2]) << 16) |
               (static_cast<std::uint32_t>(bytes[at + 3]) << 24);
    };
    std::size_t target = records_start;
    if (inflate_last) {
        if (vars.size() < 2) {
            return fail("inflated last record requires two records");
        }
        target = records_start + 4 + read_step(records_start);
    }
    if (target + 4 > bytes.size()) {
        return fail("inflated variable table target missing");
    }
    const std::uint32_t step = read_step(target);
    if (invalid_next && !inflate_last && vars.size() >= 2) {
        const std::size_t next_start = records_start + 4 + step;
        if (next_start + 4 > bytes.size()) {
            return fail("inflated variable table next record missing");
        }
        put_u32(bytes, next_start, 0);  // 非法 step：容错不得采用该偏移
    }
    put_u32(bytes, target, step + 4);
    writer.write_bytes(bytes);
    return {};
}

struct SynthProgramOffsets {
    std::size_t library_string_length = 0;
    std::size_t assembly_count = 0;
    std::size_t method_count = 0;
    std::size_t section0_length = 0;
    std::size_t first_local_record = 0;
    std::size_t magic = 4;
};

// 最小支持库 + 1 程序集 + 1 方法（含成员/局部/参数变量表与六段）。
// extra_local/inflate_first_local_step 供 R22-R4 变量表容错用例使用；
// 默认行为（1 个局部、正常 step）保持不变。
Status build_synthetic_program(std::vector<std::uint8_t>& out,
                               SynthProgramOffsets& offsets,
                               bool extra_local = false,
                               bool inflate_first_local_step = false,
                               bool invalid_next_step = false,
                               bool inflate_last_local_step = false) {
    common::ByteWriter writer;
    writer.write_u32(0x0001002Bu);  // head0
    writer.write_u32(model::kProgramSegmentMagic);
    writer.write_u32(4);  // [u32 4n]
    writer.write_u32(201);  // 命令数上限
    writer.write_u32(2);  // [u32 2n]
    writer.write_u16(1);  // 对象引用上限
    writer.write_u32(2);  // [u32 2n]
    writer.write_u16(1);  // 常量引用上限
    writer.write_u16(1);  // [u16 n]

    offsets.library_string_length = writer.size();
    if (auto status = write_gbk_lenstr(
            writer,
            "krnln\rd09f2340818511d396f6aaf844c7e325\r5\r7\r系统核心支持库");
        !status.ok()) {
        return status;
    }
    writer.write_u32(0);  // 支持库区尾字段 1
    writer.write_u32(0);  // 支持库区尾字段 2
    writer.write_u32(0);  // 图标长度
    writer.write_u32(0);  // 扩展长度

    offsets.assembly_count = writer.size();
    writer.write_u32(8);  // [u32 8*na]
    writer.write_u32(0x09010001u);
    writer.write_u32(0);  // 4*na 保留
    // 程序集记录
    writer.write_u32(0);  // attr
    writer.write_u32(0);  // base
    if (auto status = write_gbk_lenstr(writer, "程序集1"); !status.ok()) {
        return status;
    }
    if (auto status = write_gbk_lenstr(writer, ""); !status.ok()) return status;
    writer.write_u32(4);  // [u32 4*M]
    writer.write_u32(0x04010001u);
    const SynthVar members[] = {
        {0x35010001u, 0x80000301u, 0, 0, 0, "成员1", ""},
    };
    if (auto status = write_synth_var_table(writer, members); !status.ok()) {
        return status;
    }

    offsets.method_count = writer.size();
    writer.write_u32(8);  // [u32 8*nm]
    writer.write_u32(0x04010001u);
    writer.write_u32(0);  // 4*nm 保留
    // 方法记录
    writer.write_u32(0x09010001u);  // owner
    writer.write_u32(0);            // attr
    writer.write_u32(0x80000301u);  // return type
    if (auto status = write_gbk_lenstr(writer, "测试方法"); !status.ok()) {
        return status;
    }
    if (auto status = write_gbk_lenstr(writer, "备注"); !status.ok()) {
        return status;
    }
    const SynthVar locals[] = {
        {0x25010001u, 0x80000301u, 0, 0, 0, "局部1", "局部备注"},
        {0x25010003u, 0x80000301u, 0, 0, 0, "局部2", ""},
    };
    const std::span<const SynthVar> local_decls =
        std::span<const SynthVar>(locals).first(extra_local ? 2u : 1u);
    // 变量表布局：[n][size][TAG×n][记录起点×n][记录区]，第一条记录在
    // 表头之后 8 + 8n 字节。
    offsets.first_local_record = writer.size() + 8 + 8u * local_decls.size();
    const SynthVar params[] = {
        {0x25010002u, 0x00010030u, 2, 0, 0, "参数1", ""},
    };
    if (inflate_first_local_step || inflate_last_local_step) {
        if (auto status = write_synth_var_table_inflated_first(
                writer, local_decls, invalid_next_step, inflate_last_local_step);
            !status.ok()) {
            return status;
        }
    } else if (auto status = write_synth_var_table(writer, local_decls);
               !status.ok()) {
        return status;
    }
    if (auto status = write_synth_var_table(writer, params); !status.ok()) {
        return status;
    }

    offsets.section0_length = writer.size();
    writer.write_u32(4);
    const std::uint8_t section0[] = {1, 2, 3, 4};
    writer.write_bytes(section0, sizeof(section0));
    writer.write_u32(0);  // seg1
    writer.write_u32(0);  // seg2
    writer.write_u32(0);  // seg3
    writer.write_u32(0);  // seg4
    writer.write_u32(3);  // seg5
    const std::uint8_t section5[] = {'a', 'b', 'c'};
    writer.write_bytes(section5, sizeof(section5));

    writer.write_u32(0);  // 全局变量表 n
    writer.write_u32(0);  // 全局变量表 size
    writer.write_u32(0);  // 用户类型表字节数
    writer.write_u32(0);  // DLL 表字节数
    for (std::size_t i = 0; i < model::kProgramTrailingSize; ++i) {
        writer.write_u8(0);
    }
    out = writer.take();
    return {};
}

Status test_w4_synthetic_program() {
    std::vector<std::uint8_t> payload;
    SynthProgramOffsets offsets;
    if (auto status = build_synthetic_program(payload, offsets); !status.ok()) {
        return status;
    }

    auto parsed = model::ProgramSegment::parse(payload);
    if (!parsed.ok()) return parsed.status();
    ++g_w4_stats.programs_parsed;
    const model::ProgramSegment& program = parsed.value();

    if (auto status = expect_u64(program.head0, 0x0001002Bu, "w4 head0");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(program.magic, model::kProgramSegmentMagic,
                                 "w4 magic");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(program.support_libs.size(), 1, "w4 lib count");
        !status.ok()) {
        return status;
    }
    const model::SupportLib& library = program.support_libs[0];
    if (auto status = expect_str(library.short_name, "krnln", "w4 lib short_name");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(library.guid,
                                 "d09f2340818511d396f6aaf844c7e325",
                                 "w4 lib guid");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(library.major, "5", "w4 lib major"); !status.ok()) {
        return status;
    }
    if (auto status = expect_str(library.minor, "7", "w4 lib minor"); !status.ok()) {
        return status;
    }
    if (auto status = expect_str(library.display_name, "系统核心支持库",
                                 "w4 lib display name");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(library.command_count_limit, 201,
                                 "w4 lib command limit");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(library.object_ref_limit, 1,
                                 "w4 lib object limit");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(library.constant_ref_limit, 1,
                                 "w4 lib constant limit");
        !status.ok()) {
        return status;
    }

    if (auto status = expect_u64(program.assemblies.size(), 1, "w4 asm count");
        !status.ok()) {
        return status;
    }
    const model::Assembly& assembly = program.assemblies[0];
    if (auto status = expect_u64(assembly.tag, 0x09010001u, "w4 asm tag");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(assembly.name, "程序集1", "w4 asm name");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(assembly.method_tags.size(), 1,
                                 "w4 asm method count");
        !status.ok()) {
        return status;
    }
    if (auto status =
            expect_u64(assembly.method_tags[0], 0x04010001u, "w4 asm method tag");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(assembly.members.vars.size(), 1,
                                 "w4 asm member count");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(assembly.members.vars[0].name, "成员1",
                                 "w4 asm member name");
        !status.ok()) {
        return status;
    }

    if (auto status = expect_u64(program.methods.size(), 1, "w4 method count");
        !status.ok()) {
        return status;
    }
    const model::Method& method = program.methods[0];
    if (auto status = expect_u64(method.tag, 0x04010001u, "w4 method tag");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(method.owner, 0x09010001u, "w4 method owner");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(method.return_type, 0x80000301u,
                                 "w4 method return type");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(method.name, "测试方法", "w4 method name");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(method.remark, "备注", "w4 method remark");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(method.locals.vars.size(), 1, "w4 locals");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(method.params.vars.size(), 1, "w4 params");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(method.params.vars[0].flags, 2,
                                 "w4 param flags");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(method.params.vars[0].name, "参数1",
                                 "w4 param name");
        !status.ok()) {
        return status;
    }

    const std::size_t expected_lengths[6] = {4, 0, 0, 0, 0, 3};
    for (std::size_t i = 0; i < 6; ++i) {
        if (auto status = expect_u64(method.sections.length(i), expected_lengths[i],
                                     "w4 section length");
            !status.ok()) {
            return status;
        }
    }
    if (method.sections.data[0].size() != 4 ||
        method.sections.data[0][0] != 1 ||
        method.sections.data[0][3] != 4) {
        return fail("w4 section0 content mismatch");
    }
    if (method.sections.data[5].size() != 3 ||
        method.sections.data[5][0] != 'a' ||
        method.sections.data[5][2] != 'c') {
        return fail("w4 section5 content mismatch");
    }
    if (method.sections.data_offset[5] <= method.sections.data_offset[0]) {
        return fail("w4 section offsets not increasing");
    }
    if (method.raw_size == 0 || assembly.raw_size == 0) {
        return fail("w4 record raw ranges are empty");
    }

    if (auto status = expect_u64(program.types.size(), 0, "w4 type count");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(program.dlls.size(), 0, "w4 dll count");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(program.globals.size(), 0, "w4 global count");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(program.variable_count(), 3, "w4 variable count");
        !status.ok()) {
        return status;
    }
    if (auto status =
            expect_u64(program.trailing.size(), model::kProgramTrailingSize,
                       "w4 trailing size");
        !status.ok()) {
        return status;
    }
    for (const std::uint8_t byte : program.trailing) {
        if (byte != 0) return fail("w4 trailing bytes are not zero");
    }
    if (auto status = expect_u64(program.raw_size, payload.size(), "w4 raw size");
        !status.ok()) {
        return status;
    }
    return {};
}

// R22-R4：单条记录 step 与 offset 表不一致时按 offset 表恢复记录边界；
// 最后一条仍以 table_end 为准，且下一条记录自身非法时不采用偏移。
Status test_w4_variable_step_tolerance() {
    std::vector<std::uint8_t> payload;
    SynthProgramOffsets offsets;
    if (auto status = build_synthetic_program(payload, offsets, true, true);
        !status.ok()) {
        return status;
    }
    auto parsed = model::ProgramSegment::parse(payload);
    if (!parsed.ok()) {
        return fail("w4 variable tolerance: " + parsed.status().to_string());
    }
    const model::Method& method = parsed.value().methods.at(0);
    if (method.locals.vars.size() != 2) {
        return fail("w4 variable tolerance: local count " +
                    std::to_string(method.locals.vars.size()));
    }
    const model::Variable& first = method.locals.vars[0];
    const model::Variable& second = method.locals.vars[1];
    if (first.name != "局部1" || first.remark != "局部备注" ||
        second.name != "局部2") {
        return fail("w4 variable tolerance: names/remarks corrupted");
    }
    // 记录 0：step 字段 26（实际体长 22），offset 表边界 26。
    if (first.step != 26 || first.raw_size != 26) {
        return fail("w4 variable tolerance: first step/raw_size " +
                    std::to_string(first.step) + "/" +
                    std::to_string(first.raw_size));
    }
    if (second.raw_size != 18) {
        return fail("w4 variable tolerance: second raw_size " +
                    std::to_string(second.raw_size));
    }

    // 负例：下一条记录 step 非法（0）时不得采用 offset 表边界。
    std::vector<std::uint8_t> corrupt;
    SynthProgramOffsets corrupt_offsets;
    if (auto status =
            build_synthetic_program(corrupt, corrupt_offsets, true, true, true);
        !status.ok()) {
        return status;
    }
    auto rejected = model::ProgramSegment::parse(corrupt);
    if (rejected.ok()) {
        return fail("w4 variable tolerance: invalid next step was accepted");
    }
    if (!rejected.status().offset().has_value()) {
        return fail("w4 variable tolerance: negative error has no offset");
    }

    // 负例：最后一条记录 step 越过表尾时，不得借 offset 表放宽 table_end。
    std::vector<std::uint8_t> last_payload;
    SynthProgramOffsets last_offsets;
    if (auto status = build_synthetic_program(last_payload, last_offsets, true,
                                              false, false, true);
        !status.ok()) {
        return status;
    }
    auto last_rejected = model::ProgramSegment::parse(last_payload);
    if (last_rejected.ok()) {
        return fail("w4 variable tolerance: inflated last step was accepted");
    }
    if (!last_rejected.status().offset().has_value()) {
        return fail("w4 variable tolerance: last-record error has no offset");
    }
    return {};
}

Status expect_w4_parse_error(const std::vector<std::uint8_t>& bytes,
                             std::string_view what) {
    auto result = model::ProgramSegment::parse(bytes);
    if (result.ok()) {
        return fail(std::string(what) + ": parse unexpectedly succeeded");
    }
    ++g_w4_stats.errors_checked;
    if (!result.status().offset().has_value()) {
        return fail(std::string(what) + ": error has no offset");
    }
    return {};
}

Status test_w4_parse_errors() {
    std::vector<std::uint8_t> payload;
    SynthProgramOffsets offsets;
    if (auto status = build_synthetic_program(payload, offsets); !status.ok()) {
        return status;
    }

    // 截断在支持库区中间。
    std::vector<std::uint8_t> truncated(payload.begin(), payload.begin() + 20);
    if (auto status = expect_w4_parse_error(truncated, "w4 truncated");
        !status.ok()) {
        return status;
    }

    // 程序段标识错误。
    std::vector<std::uint8_t> bad_magic = payload;
    put_u32(bad_magic, offsets.magic, 0);
    if (auto status = expect_w4_parse_error(bad_magic, "w4 bad magic");
        !status.ok()) {
        return status;
    }

    // 支持库字符串长度越界。
    std::vector<std::uint8_t> bad_string = payload;
    put_u32(bad_string, offsets.library_string_length, 0xFFFFFFFFu);
    if (auto status = expect_w4_parse_error(bad_string, "w4 string oob");
        !status.ok()) {
        return status;
    }

    // 程序集计数超界。
    std::vector<std::uint8_t> bad_assembly_count = payload;
    put_u32(bad_assembly_count, offsets.assembly_count, 0xFFFFFFF8u);
    if (auto status =
            expect_w4_parse_error(bad_assembly_count, "w4 assembly count oob");
        !status.ok()) {
        return status;
    }

    // 方法计数超界。
    std::vector<std::uint8_t> bad_method_count = payload;
    put_u32(bad_method_count, offsets.method_count, 0xFFFFFFF8u);
    if (auto status =
            expect_w4_parse_error(bad_method_count, "w4 method count oob");
        !status.ok()) {
        return status;
    }

    // 方法段长度越界。
    std::vector<std::uint8_t> bad_section = payload;
    put_u32(bad_section, offsets.section0_length, 0xFFFFFFF0u);
    return expect_w4_parse_error(bad_section, "w4 section oob");
}

// W8：变量记录 step 为 u32 极大值时，32 位 record_start+4+step 会回绕，
// 必须按 u64 判界并返回带记录起点偏移的诊断（不得构造越界 span 或让
// raw_size 下溢）。
Status test_w4_variable_step_wrap() {
    std::vector<std::uint8_t> payload;
    SynthProgramOffsets offsets;
    if (auto status = build_synthetic_program(payload, offsets); !status.ok()) {
        return status;
    }
    if (offsets.first_local_record == 0 ||
        offsets.first_local_record + 4 > payload.size()) {
        return fail("w4 step wrap: synthetic offset missing");
    }
    put_u32(payload, offsets.first_local_record, 0xFFFFFFF0u);

    auto result = model::ProgramSegment::parse(payload);
    if (result.ok()) {
        return fail("w4 step wrap: huge step unexpectedly accepted");
    }
    ++g_w4_stats.errors_checked;
    return expect_offset(result.status(), offsets.first_local_record,
                         "w4 step wrap offset");
}

Status test_w4_cli_info() {
    std::vector<std::uint8_t> payload;
    SynthProgramOffsets offsets;
    if (auto status = build_synthetic_program(payload, offsets); !status.ok()) {
        return status;
    }

    std::vector<SynthSegment> segments;
    segments.push_back({model::kProgramSegmentTypeTag, "程序", 1, 0,
                        std::move(payload)});
    std::vector<std::uint8_t> file_bytes;
    if (auto status = build_synthetic_container(segments, file_bytes);
        !status.ok()) {
        return status;
    }

    TempFileGuard input(unique_temp_file("ecxx_w4_info_"));
    if (auto status = common::write_all(input.path(), file_bytes); !status.ok()) {
        return status;
    }

    auto result = run_cli({"info", input.path()});
    if (result.code != 0) {
        return fail("w4 info exit code " + std::to_string(result.code) + ": " +
                    result.err);
    }
    ++g_w4_stats.cli_infos;
    if (result.out.find(
            "info: libs=1 assemblies=1 methods=1 variables=3 types=0 dlls=0 "
            "globals=0 trailing=40") == std::string::npos) {
        return fail("w4 info summary mismatch: " + result.out);
    }
    if (result.out.find("lib\t0\tkrnln\td09f2340818511d396f6aaf844c7e325\t5\t7"
                        "\t系统核心支持库\t201\t1\t1") == std::string::npos) {
        return fail("w4 info lib line mismatch: " + result.out);
    }
    if (result.out.find("assembly\t0\t0x09010001\t程序集1\t1\t1") ==
        std::string::npos) {
        return fail("w4 info assembly line mismatch: " + result.out);
    }

    auto verbose = run_cli({"info", "--verbose", input.path()});
    if (verbose.code != 0) {
        return fail("w4 info --verbose exit code is not 0");
    }
    ++g_w4_stats.cli_infos;
    if (verbose.out.find(
            "method\t0\t0x04010001\t0x09010001\t测试方法\t1\t1\t4\t0\t0\t0\t0\t3") ==
        std::string::npos) {
        return fail("w4 info verbose method line mismatch: " + verbose.out);
    }

    auto missing_args = run_cli({"info"});
    if (missing_args.code != 2) {
        return fail("w4 info missing args exit code is not 2");
    }
    auto missing_file = run_cli({"info", input.path() + ".missing"});
    if (missing_file.code != 3) {
        return fail("w4 info missing file exit code is not 3");
    }

    // 没有程序段的容器：info 必须报错退出 3。
    std::vector<SynthSegment> no_program = {
        {0x07007319u, "空段", 1, 0, {}},
    };
    std::vector<std::uint8_t> no_program_bytes;
    if (auto status = build_synthetic_container(no_program, no_program_bytes);
        !status.ok()) {
        return status;
    }
    TempFileGuard no_program_file(unique_temp_file("ecxx_w4_info_noprog_"));
    if (auto status =
            common::write_all(no_program_file.path(), no_program_bytes);
        !status.ok()) {
        return status;
    }
    auto no_program_result = run_cli({"info", no_program_file.path()});
    if (no_program_result.code != 3) {
        return fail("w4 info no-program exit code is not 3");
    }
    return {};
}

// ---------- W5a 资源段 0x400：顶层 / 窗口头 / 常量表 ----------

W5aStats g_w5a_stats;
double g_w5a_parse_ms = 0.0;

enum class SynthConstKind { kNumber, kBool, kDate, kText, kResource, kUnknown };

struct SynthConstant {
    std::uint32_t tag = 0;
    std::uint16_t flags = 0;
    std::string_view name;
    std::string_view remark;
    SynthConstKind kind = SynthConstKind::kNumber;
    double number = 0.0;
    bool boolean = false;
    std::string_view text;
    std::vector<std::uint8_t> payload;
};

struct SynthWindow {
    std::uint32_t asm_tag = 0;
    std::uint32_t self_tag = 0;
    std::string_view name;
    std::string_view remark;
    std::vector<std::uint32_t> control_tags;
    std::size_t self_entry_length = 40;
    std::size_t control_entry_length = 20;
};

Status write_synth_constant_block(common::ByteWriter& out,
                                  const SynthConstant& constant) {
    common::ByteWriter body;
    body.write_u16(constant.flags);
    auto name = common::utf8_to_gbk(constant.name);
    if (!name.ok()) return name.status();
    body.write_bytes(name.value().data(), name.value().size());
    body.write_u8(0);
    auto remark = common::utf8_to_gbk(constant.remark);
    if (!remark.ok()) return remark.status();
    body.write_bytes(remark.value().data(), remark.value().size());
    body.write_u8(0);

    switch (constant.kind) {
        case SynthConstKind::kNumber:
            body.write_u8(0x17);
            body.write_f64(constant.number);
            break;
        case SynthConstKind::kBool:
            body.write_u8(0x18);
            body.write_u16(constant.boolean ? 0xFFFF : 0);
            break;
        case SynthConstKind::kDate:
            body.write_u8(0x19);
            body.write_f64(constant.number);
            break;
        case SynthConstKind::kText: {
            auto gbk = common::utf8_to_gbk(constant.text);
            if (!gbk.ok()) return gbk.status();
            body.write_u8(0x1A);
            body.write_u32(static_cast<std::uint32_t>(gbk.value().size() + 1));
            body.write_bytes(gbk.value().data(), gbk.value().size());
            body.write_u8(0);
            break;
        }
        case SynthConstKind::kResource: {
            body.write_u32(static_cast<std::uint32_t>(constant.payload.size()));
            body.write_bytes(constant.payload.data(), constant.payload.size());
            break;
        }
        case SynthConstKind::kUnknown:
            body.write_bytes(constant.payload.data(), constant.payload.size());
            break;
    }

    out.write_u32(static_cast<std::uint32_t>(body.size()));
    out.write_bytes(body.span());
    return {};
}

// 构造资源段：[8N][TAG×N][地址槽×(N+1)]（N>0）[窗口…][常量表][u32 0]。
Status build_synthetic_resource(std::span<const SynthWindow> windows,
                                std::span<const SynthConstant> constants,
                                std::vector<std::uint8_t>& out) {
    common::ByteWriter writer;
    const std::uint32_t window_count =
        static_cast<std::uint32_t>(windows.size());
    writer.write_u32(8u * window_count);
    for (std::uint32_t i = 0; i < window_count; ++i) {
        writer.write_u32(0x52010000u + i);  // 窗口对象 TAG
    }
    if (window_count != 0) {
        for (std::uint32_t i = 0; i < window_count + 1u; ++i) {
            writer.write_u32(0);  // 地址槽
        }
    }

    for (std::size_t wi = 0; wi < windows.size(); ++wi) {
        const SynthWindow& window = windows[wi];
        const std::uint32_t control_count =
            static_cast<std::uint32_t>(window.control_tags.size());
        const std::uint32_t n = control_count + 1;
        auto name = common::utf8_to_gbk(window.name);
        if (!name.ok()) return name.status();
        auto remark = common::utf8_to_gbk(window.remark);
        if (!remark.ok()) return remark.status();

        const std::size_t tail = n > 1 ? 4u : 0u;
        std::size_t entry_area = window.self_entry_length + tail +
                                 window.control_entry_length * control_count;
        if (entry_area > 0xFFFFFFFFu) return fail("synthetic window too large");
        const std::uint32_t total =
            static_cast<std::uint32_t>(8u * n + 4u + entry_area);

        writer.write_u32(window.asm_tag);
        writer.write_u32(static_cast<std::uint32_t>(name.value().size()));
        writer.write_bytes(name.value().data(), name.value().size());
        writer.write_u32(static_cast<std::uint32_t>(remark.value().size()));
        writer.write_bytes(remark.value().data(), remark.value().size());
        writer.write_u32(n);
        writer.write_u32(total);
        writer.write_u32(window.self_tag);
        for (const std::uint32_t tag : window.control_tags) {
            writer.write_u32(tag);
        }
        writer.write_u32(0);  // 保留槽
        for (std::uint32_t i = 0; i + 1 < n; ++i) {
            const std::size_t offset =
                window.self_entry_length + tail +
                window.control_entry_length * i;
            writer.write_u32(static_cast<std::uint32_t>(offset));
        }
        writer.write_u32(
            static_cast<std::uint32_t>(window.self_entry_length));

        // 自身条目
        for (std::size_t i = 0; i < window.self_entry_length; ++i) {
            writer.write_u8(0xA0);
        }
        if (n > 1) writer.write_u32(0);  // 首控件前 4B tail
        for (std::uint32_t i = 0; i < control_count; ++i) {
            for (std::size_t b = 0; b < window.control_entry_length; ++b) {
                writer.write_u8(static_cast<std::uint8_t>(0xB0 + i));
            }
        }
        if (wi + 1 < windows.size()) {
            writer.write_u32(0);  // 相邻窗口之间的独立槽位
        }
    }

    const std::uint32_t constant_count =
        static_cast<std::uint32_t>(constants.size());
    if (constant_count == 0) {
        writer.write_u32(0);
        writer.write_u32(0);
    } else {
        common::ByteWriter blocks;
        std::vector<std::uint32_t> block_offsets;
        block_offsets.reserve(constant_count > 0 ? constant_count - 1 : 0);
        std::uint64_t blocks_size = 0;
        for (std::size_t i = 0; i < constants.size(); ++i) {
            if (i > 0) {
                block_offsets.push_back(static_cast<std::uint32_t>(blocks_size));
            }
            common::ByteWriter block;
            if (auto status =
                    write_synth_constant_block(block, constants[i]);
                !status.ok()) {
                return status;
            }
            blocks.write_bytes(block.span());
            blocks_size += block.size();
        }
        const std::uint64_t body_size = 8ull * constant_count + blocks_size;
        if (body_size > 0xFFFFFFFFu) return fail("synthetic constants too large");
        writer.write_u32(constant_count);
        writer.write_u32(static_cast<std::uint32_t>(body_size));
        for (const SynthConstant& constant : constants) {
            writer.write_u32(constant.tag);
        }
        writer.write_u32(0);
        for (const std::uint32_t offset : block_offsets) {
            writer.write_u32(offset);
        }
        writer.write_bytes(blocks.span());
    }
    writer.write_u32(0);  // 段尾
    out = writer.take();
    return {};
}

Status expect_w5a_parse_error(const std::vector<std::uint8_t>& bytes,
                              std::string_view what,
                              std::optional<std::uint64_t> offset = std::nullopt) {
    auto result = model::ResourceSegment::parse(bytes);
    if (result.ok()) {
        return fail(std::string(what) + ": parse unexpectedly succeeded");
    }
    ++g_w5a_stats.errors_checked;
    if (!result.status().offset().has_value()) {
        return fail(std::string(what) + ": error has no offset");
    }
    if (offset.has_value()) {
        return expect_offset(result.status(), *offset, what);
    }
    return {};
}

Status test_w5a_synthetic_no_windows() {
    const std::vector<std::uint8_t> payload = {1, 2, 3, 4, 5, 6};
    const SynthConstant constants[] = {
        {0x18010001u, 0, "数值1", "", SynthConstKind::kNumber, 123.0, false, "", {}},
        {0x18010002u, 0, "文本1", "文本备注", SynthConstKind::kText, 0, false,
         "易语言abc", {}},
        {0x28010003u, 0, "资源1", "", SynthConstKind::kResource, 0, false, "",
         payload},
    };
    std::vector<std::uint8_t> bytes;
    if (auto status =
            build_synthetic_resource({}, constants, bytes);
        !status.ok()) {
        return status;
    }

    auto result = model::ResourceSegment::parse(bytes);
    if (!result.ok()) return result.status();
    ++g_w5a_stats.resources_parsed;
    const model::ResourceSegment& resource = result.value();

    if (auto status = expect_u64(resource.window_tags.size(), 0,
                                 "w5a no-window tags");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(resource.window_address_slots.size(), 0,
                                 "w5a no-window slots");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(resource.windows.size(), 0, "w5a no-window");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(resource.constants.size(), 3,
                                 "w5a constant count");
        !status.ok()) {
        return status;
    }
    if (auto status =
            expect_u64(resource.constants_offset, 4, "w5a constants offset");
        !status.ok()) {
        return status;
    }

    const model::Constant& number = resource.constants[0];
    if (number.kind != model::ConstantKind::Number) {
        return fail("w5a number kind mismatch");
    }
    if (number.double_value != 123.0) return fail("w5a number value mismatch");
    if (auto status = expect_str(number.name, "数值1", "w5a number name");
        !status.ok()) {
        return status;
    }

    const model::Constant& text = resource.constants[1];
    if (text.kind != model::ConstantKind::Text) {
        return fail("w5a text kind mismatch");
    }
    if (auto status = expect_str(text.text_utf8, "易语言abc", "w5a text value");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(text.remark, "文本备注", "w5a text remark");
        !status.ok()) {
        return status;
    }

    const model::Constant& res = resource.constants[2];
    if (res.kind != model::ConstantKind::Resource) {
        return fail("w5a resource kind mismatch");
    }
    if (res.bytes != payload) return fail("w5a resource bytes mismatch");
    if (res.raw_block.size() < 4 + res.bytes.size()) {
        return fail("w5a resource raw block too small");
    }
    if (res.raw_offset + res.raw_block.size() > bytes.size()) {
        return fail("w5a resource raw range out of bounds");
    }

    if (auto status = expect_u64(resource.trailing.size(), 4,
                                 "w5a trailing size");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(resource.trailing_offset, bytes.size() - 4,
                                 "w5a trailing offset");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(resource.raw_size, bytes.size(), "w5a raw size");
        !status.ok()) {
        return status;
    }
    return {};
}

Status test_w5a_synthetic_windows() {
    const SynthWindow windows[] = {
        {0x1901000Eu, 0x06010009u, "窗口1", "", {0x16010021u, 0x16010022u},
         40, 20},
        {0x1901000Fu, 0x0601000Au, "窗口2", "备注2", {}, 30, 20},
    };
    const SynthConstant constants[] = {
        {0x18010001u, 0, "数值1", "", SynthConstKind::kNumber, 3.5, false, "", {}},
        {0x18010002u, 4, "", "", SynthConstKind::kBool, 0, true, "", {}},
    };
    std::vector<std::uint8_t> bytes;
    if (auto status = build_synthetic_resource(windows, constants, bytes);
        !status.ok()) {
        return status;
    }

    auto result = model::ResourceSegment::parse(bytes);
    if (!result.ok()) return result.status();
    ++g_w5a_stats.resources_parsed;
    const model::ResourceSegment& resource = result.value();

    if (auto status = expect_u64(resource.window_tags.size(), 2,
                                 "w5a window tag count");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(resource.window_address_slots.size(), 3,
                                 "w5a window slot count");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(resource.windows.size(), 2, "w5a window count");
        !status.ok()) {
        return status;
    }

    const model::WindowHeader& first = resource.windows[0];
    if (auto status = expect_u64(first.asm_tag, 0x1901000Eu, "w5a asm tag");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(first.self_tag, 0x06010009u, "w5a self tag");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(first.name, "窗口1", "w5a window name");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(first.control_tags.size(), 2,
                                 "w5a control count");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(first.control_tags[1], 0x16010022u,
                                 "w5a control tag");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(first.record_count, 3, "w5a record count");
        !status.ok()) {
        return status;
    }
    // total = 8n + 4 + 自身 40 + tail 4 + 控件 2×20 = 112。
    if (auto status = expect_u64(first.total, 112, "w5a window total");
        !status.ok()) {
        return status;
    }
    // 记录长 = 20 + 名长 + 备注长 + total；名字 GBK 5 字节。
    if (auto status = expect_u64(first.raw_length, 20 + 5 + 112,
                                 "w5a window raw length");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(first.entry_area_size, 112 - 8 * 3 - 4,
                                 "w5a entry area");
        !status.ok()) {
        return status;
    }
    const model::WindowHeader& second = resource.windows[1];
    if (auto status =
            expect_u64(second.raw_offset, first.raw_offset + first.raw_length + 4,
                       "w5a inter-window slot");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(second.remark, "备注2", "w5a window remark");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(second.record_count, 1,
                                 "w5a second record count");
        !status.ok()) {
        return status;
    }

    if (auto status = expect_u64(resource.constants.size(), 2,
                                 "w5a window constants");
        !status.ok()) {
        return status;
    }
    if (resource.constants[0].double_value != 3.5) {
        return fail("w5a window number mismatch");
    }
    if (resource.constants[1].kind != model::ConstantKind::Bool ||
        !resource.constants[1].bool_value) {
        return fail("w5a window bool mismatch");
    }
    return {};
}

Status test_w5a_value_kinds() {
    const std::vector<std::uint8_t> resource_payload = {0xDE, 0xAD, 0xBE, 0xEF};
    const std::vector<std::uint8_t> unknown_value = {0x16};
    const SynthConstant constants[] = {
        {0x18010001u, 0, "数", "", SynthConstKind::kNumber, -2.25, false, "", {}},
        {0x18010002u, 0, "真", "", SynthConstKind::kBool, 0, true, "", {}},
        {0x18010003u, 0, "假", "", SynthConstKind::kBool, 0, false, "", {}},
        {0x18010004u, 0, "日", "", SynthConstKind::kDate, 45000.5, false, "", {}},
        {0x18010005u, 0, "文", "", SynthConstKind::kText, 0, false, "值", {}},
        {0x28010006u, 0, "资", "", SynthConstKind::kResource, 0, false, "",
         resource_payload},
        {0x18010007u, 0, "", "", SynthConstKind::kUnknown, 0, false, "",
         unknown_value},
    };
    std::vector<std::uint8_t> bytes;
    if (auto status = build_synthetic_resource({}, constants, bytes);
        !status.ok()) {
        return status;
    }

    auto result = model::ResourceSegment::parse(bytes);
    if (!result.ok()) return result.status();
    ++g_w5a_stats.resources_parsed;
    const auto& parsed = result.value().constants;
    if (parsed.size() != 7) return fail("w5a value kinds count mismatch");
    if (parsed[0].kind != model::ConstantKind::Number ||
        parsed[0].double_value != -2.25) {
        return fail("w5a number -2.25 mismatch");
    }
    if (parsed[1].kind != model::ConstantKind::Bool ||
        !parsed[1].bool_value) {
        return fail("w5a bool true mismatch");
    }
    if (parsed[2].kind != model::ConstantKind::Bool || parsed[2].bool_value) {
        return fail("w5a bool false mismatch");
    }
    if (parsed[3].kind != model::ConstantKind::Date ||
        parsed[3].double_value != 45000.5) {
        return fail("w5a date mismatch");
    }
    if (parsed[4].kind != model::ConstantKind::Text ||
        parsed[4].text_utf8 != "值") {
        return fail("w5a text mismatch");
    }
    if (parsed[5].kind != model::ConstantKind::Resource ||
        parsed[5].bytes != resource_payload) {
        return fail("w5a resource mismatch");
    }
    if (parsed[6].kind != model::ConstantKind::Unknown ||
        parsed[6].bytes != unknown_value) {
        return fail("w5a unknown value not preserved");
    }
    // 未知值必须保留完整原始块。
    if (parsed[6].raw_block.size() != 4 + 5) {
        return fail("w5a unknown raw block size mismatch");
    }
    return {};
}

Status test_w5a_parse_errors() {
    const SynthConstant constants[] = {
        {0x18010001u, 0, "数", "", SynthConstKind::kNumber, 1.0, false, "", {}},
        {0x18010002u, 0, "文", "", SynthConstKind::kText, 0, false, "x", {}},
        {0x18010003u, 0, "资", "", SynthConstKind::kResource, 0, false, "",
         {1, 2, 3}},
    };
    std::vector<std::uint8_t> base;
    if (auto status = build_synthetic_resource({}, constants, base);
        !status.ok()) {
        return status;
    }

    // 截断在窗口表头中间。
    std::vector<std::uint8_t> truncated(base.begin(), base.begin() + 3);
    if (auto status = expect_w5a_parse_error(truncated, "w5a truncated", 0);
        !status.ok()) {
        return status;
    }

    std::vector<std::uint8_t> bad_count = base;
    put_u32(bad_count, 0, 7);  // 8N 不是 8 的倍数
    if (auto status = expect_w5a_parse_error(bad_count, "w5a bad 8N", 0);
        !status.ok()) {
        return status;
    }

    // 常量 3 个：块区起点 = 4(表头) + 8 + 8*3 = 36。
    std::vector<std::uint8_t> bad_block = base;
    put_u32(bad_block, 36, 0xFFFFFFu);
    if (auto status =
            expect_w5a_parse_error(bad_block, "w5a block length oob", 36);
        !status.ok()) {
        return status;
    }

    std::vector<std::uint8_t> bad_offset = base;
    put_u32(bad_offset, 28, 999);  // 第一个块偏移（相对块区）被改坏
    if (auto status = expect_w5a_parse_error(bad_offset, "w5a offset mismatch");
        !status.ok()) {
        return status;
    }

    std::vector<std::uint8_t> bad_body = base;
    put_u32(bad_body, 8, 0xFFFFFFu);
    if (auto status = expect_w5a_parse_error(bad_body, "w5a body oob", 4);
        !status.ok()) {
        return status;
    }

    // 0 窗口资源段的 body 必须为 0。
    std::vector<std::uint8_t> zero_windows(16, 0);
    put_u32(zero_windows, 4, 0);    // n=0
    put_u32(zero_windows, 8, 8);    // body 非 0
    if (auto status =
            expect_w5a_parse_error(zero_windows, "w5a zero body", 8);
        !status.ok()) {
        return status;
    }
    return {};
}

// W8：窗口 total 为 u32 极大值时，header_length + total 在 32 位会回绕，
// 修正后必须在窗口记录起点给出“越过资源段尾”的诊断。
Status test_w5a_window_total_overflow() {
    const SynthWindow windows[] = {
        {0x1901000Eu, 0x06010009u, "窗", "", {}, 40, 20},
    };
    std::vector<std::uint8_t> bytes;
    if (auto status = build_synthetic_resource(windows, {}, bytes); !status.ok()) {
        return status;
    }
    // 布局：4(8N) + 4(TAG) + 8(地址槽×2) + 4(asm_tag) + 4(名长) + 2(名)
    //       + 4(备注长) + 0(备注) + 4(记录数) -> total 在 34。
    constexpr std::size_t kTotalOffset = 34;
    if (kTotalOffset + 4 > bytes.size()) {
        return fail("w5a total overflow: synthetic layout mismatch");
    }
    put_u32(bytes, kTotalOffset, 0xFFFFFFFFu);
    return expect_w5a_parse_error(bytes, "w5a window total overflow", 16);
}

// W8：常量表体长度极大时，constants_offset + 8 + body 在 32 位会回绕成
// 一个小于当前位置的“合法”表尾；按 u64 判界后应在表头偏移报错。
Status test_w5a_constant_body_wrap() {
    const SynthConstant constants[] = {
        {0x18010001u, 0, "数", "", SynthConstKind::kNumber, 1.0, false, "", {}},
        {0x18010002u, 0, "文", "", SynthConstKind::kText, 0, false, "x", {}},
        {0x18010003u, 0, "资", "", SynthConstKind::kResource, 0, false, "",
         {1, 2, 3}},
    };
    std::vector<std::uint8_t> bytes;
    if (auto status = build_synthetic_resource({}, constants, bytes);
        !status.ok()) {
        return status;
    }
    constexpr std::size_t kConstantsOffset = 4;
    constexpr std::size_t kBodyOffset = kConstantsOffset + 4;
    if (kBodyOffset + 4 > bytes.size()) {
        return fail("w5a body wrap: synthetic layout mismatch");
    }
    put_u32(bytes, kBodyOffset, 0xFFFFFFF8u);
    return expect_w5a_parse_error(bytes, "w5a constant body wrap",
                                  kConstantsOffset);
}

Status test_w5a_cli_constants_info() {
    std::vector<std::uint8_t> program_payload;
    SynthProgramOffsets program_offsets;
    if (auto status =
            build_synthetic_program(program_payload, program_offsets);
        !status.ok()) {
        return status;
    }

    const SynthWindow windows[] = {
        {0x1901000Eu, 0x06010009u, "窗口1", "", {}, 40, 20},
        {0x1901000Fu, 0x0601000Au, "窗口2", "", {}, 30, 20},
    };
    std::vector<std::uint8_t> resource_payload(20);
    for (std::size_t i = 0; i < resource_payload.size(); ++i) {
        resource_payload[i] = static_cast<std::uint8_t>(i);
    }
    const SynthConstant constants[] = {
        {0x18010001u, 0, "数值1", "", SynthConstKind::kNumber, 123.0, false, "", {}},
        {0x18010002u, 0, "文本1", "", SynthConstKind::kText, 0, false, "abc", {}},
        {0x28010003u, 0, "资源1", "", SynthConstKind::kResource, 0, false, "",
         resource_payload},
    };
    std::vector<std::uint8_t> resource_payload_bytes;
    if (auto status = build_synthetic_resource(windows, constants,
                                               resource_payload_bytes);
        !status.ok()) {
        return status;
    }

    std::vector<SynthSegment> segments;
    segments.push_back({model::kProgramSegmentTypeTag, "程序", 1, 0,
                        std::move(program_payload)});
    segments.push_back({model::kResourceSegmentTypeTag, "资源", 2, 0,
                        std::move(resource_payload_bytes)});
    std::vector<std::uint8_t> file_bytes;
    if (auto status = build_synthetic_container(segments, file_bytes);
        !status.ok()) {
        return status;
    }

    TempFileGuard input(unique_temp_file("ecxx_w5a_cli_"));
    if (auto status = common::write_all(input.path(), file_bytes); !status.ok()) {
        return status;
    }

    auto result = run_cli({"constants", input.path()});
    if (result.code != 0) {
        return fail("w5a constants exit code " + std::to_string(result.code) +
                    ": " + result.err);
    }
    ++g_w5a_stats.cli_calls;
    if (result.out.find("0\t0x18010001\tnumber\t0\t数值1\t123") ==
        std::string::npos) {
        return fail("w5a constants number line mismatch: " + result.out);
    }
    if (result.out.find("1\t0x18010002\ttext\t0\t文本1\tabc") ==
        std::string::npos) {
        return fail("w5a constants text line mismatch: " + result.out);
    }
    if (result.out.find(
            "2\t0x28010003\tresource\t0\t资源1\tlen=20 hex="
            "000102030405060708090A0B0C0D0E0F") == std::string::npos) {
        return fail("w5a constants resource prefix mismatch: " + result.out);
    }

    auto verbose = run_cli({"constants", "--verbose", input.path()});
    if (verbose.code != 0) {
        return fail("w5a constants --verbose exit code is not 0");
    }
    ++g_w5a_stats.cli_calls;
    if (verbose.out.find("hex=000102030405060708090A0B0C0D0E0F10111213") ==
        std::string::npos) {
        return fail("w5a constants verbose resource hex mismatch: " + verbose.out);
    }

    auto info = run_cli({"info", input.path()});
    if (info.code != 0) {
        return fail("w5a info exit code " + std::to_string(info.code) + ": " +
                    info.err);
    }
    ++g_w5a_stats.cli_calls;
    if (info.out.find("windows=2 window_objects=") == std::string::npos ||
        info.out.find(" constants=3") == std::string::npos) {
        return fail("w5a info windows/constants summary mismatch: " + info.out);
    }

    auto missing_args = run_cli({"constants"});
    if (missing_args.code != 2) {
        return fail("w5a constants missing args exit code is not 2");
    }
    auto unknown_option = run_cli({"constants", "--bogus"});
    if (unknown_option.code != 2) {
        return fail("w5a constants unknown option exit code is not 2");
    }
    auto missing_file = run_cli({"constants", input.path() + ".missing"});
    if (missing_file.code != 3) {
        return fail("w5a constants missing file exit code is not 3");
    }
    return {};
}

// 约 500 KiB 合成常量表：验证线性解析（禁止 O(n²)）。
double bench_w5a_resource_500k() {
    constexpr std::size_t kCount = 20000;
    std::vector<SynthConstant> constants;
    constants.reserve(kCount);
    for (std::size_t i = 0; i < kCount; ++i) {
        constants.push_back({0x18000000u + static_cast<std::uint32_t>(i), 0,
                             "常量", "", SynthConstKind::kNumber,
                             static_cast<double>(i), false, "", {}});
    }
    std::vector<std::uint8_t> bytes;
    if (!build_synthetic_resource({}, constants, bytes).ok()) return 0.0;

    const auto start = BenchClock::now();
    auto parsed = model::ResourceSegment::parse(bytes);
    const double milliseconds = elapsed_ms(start, BenchClock::now());
    if (!parsed.ok() || parsed.value().constants.size() != kCount) return -1.0;
    ++g_w5a_stats.resources_parsed;
    return milliseconds;
}

// ---------- W5b 资源段 0x400：窗口/控件/菜单独立模型 ----------
constexpr TestCase kW4Tests[] = {
    {"synthetic", TestGroup::kModel, &test_w4_synthetic_program},
    {"variable_step_tolerance", TestGroup::kModel,
     &test_w4_variable_step_tolerance},
    {"parse_errors", TestGroup::kModel, &test_w4_parse_errors},
    {"variable_step_wrap", TestGroup::kModel, &test_w4_variable_step_wrap},
    {"cli_info", TestGroup::kModel, &test_w4_cli_info},
};

// txt→0x400→WindowSet 往返：属性来源标记必须按 TAG 恢复，不能按 vector
// 下标（form.json controls 是声明顺序，from_resource 是条目物理顺序）。
Status test_w5b_extension_flags_by_tag() {
    model::WindowSet source;
    model::WindowSet target;
    source.windows.resize(1);
    target.windows.resize(1);
    source.windows[0].self_entry.extension_is_property = true;
    target.windows[0].self_entry.extension_is_property = false;

    model::Control page_control;
    page_control.tag = 0x16000010;
    page_control.extension_is_property = true;
    page_control.extension_tail_is_property = true;
    model::Control plain_control;
    plain_control.tag = 0x16000011;
    plain_control.extension_is_property = false;
    plain_control.extension_tail_is_property = false;

    // 源模型：解析/声明顺序（高级选择夹在前）。
    source.windows[0].controls.push_back(page_control);
    source.windows[0].controls.push_back(plain_control);
    // 往返后：条目物理顺序相反，且 from_resource 未把大属性块判为属性。
    target.windows[0].controls.push_back(plain_control);
    target.windows[0].controls.push_back(page_control);

    model::restore_extension_source_flags(source, target);

    if (!target.windows[0].self_entry.extension_is_property) {
        return fail("w5b self extension flag not restored");
    }
    const model::Control& dst_plain = target.windows[0].controls[0];
    if (dst_plain.extension_is_property ||
        dst_plain.extension_tail_is_property) {
        return fail("w5b plain control flags wrongly set (index pairing)");
    }
    const model::Control& dst_page = target.windows[0].controls[1];
    if (!dst_page.extension_is_property ||
        !dst_page.extension_tail_is_property) {
        return fail("w5b PageControl extension flag lost (tag pairing)");
    }
    return {};
}

constexpr TestCase kW5aTests[] = {
    {"no_windows", TestGroup::kModel, &test_w5a_synthetic_no_windows},
    {"windows", TestGroup::kModel, &test_w5a_synthetic_windows},
    {"value_kinds", TestGroup::kModel, &test_w5a_value_kinds},
    {"parse_errors", TestGroup::kModel, &test_w5a_parse_errors},
    {"window_total_overflow", TestGroup::kModel,
     &test_w5a_window_total_overflow},
    {"constant_body_wrap", TestGroup::kModel, &test_w5a_constant_body_wrap},
    {"cli_constants", TestGroup::kModel, &test_w5a_cli_constants_info},
};
constexpr TestCase kW5bTests[] = {
    {"extension_flags_by_tag", TestGroup::kModel,
     &test_w5b_extension_flags_by_tag},
};

void RegisterModelTests(TestRegistry& registry) {
    registry.add("W4", kW4Tests);
    registry.add("W5a", kW5aTests);
    registry.add("W5b", kW5bTests);
}

}  // namespace detail
}  // namespace ecxx::cli
