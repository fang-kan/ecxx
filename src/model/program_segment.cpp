#include "model/program_segment.h"

#include "common/bytes.h"
#include "common/encoding.h"

#include <string_view>
#include <utility>

namespace ecxx::model {
namespace {

using common::ByteReader;
using common::Result;
using common::Status;

Status error_at(std::string message, std::size_t offset) {
    return Status::failure(std::move(message), offset);
}

Result<std::uint16_t> read_u16(ByteReader& reader, const char* what) {
    auto value = reader.read_u16();
    if (!value.ok()) {
        return Status::failure(std::string(what) + ": " + value.status().message(),
                               value.status().offset());
    }
    return value.value();
}

Result<std::uint32_t> read_u32(ByteReader& reader, const char* what) {
    auto value = reader.read_u32();
    if (!value.ok()) {
        return Status::failure(std::string(what) + ": " + value.status().message(),
                               value.status().offset());
    }
    return value.value();
}

Result<std::uint8_t> read_u8(ByteReader& reader, const char* what) {
    auto value = reader.read_u8();
    if (!value.ok()) {
        return Status::failure(std::string(what) + ": " + value.status().message(),
                               value.status().offset());
    }
    return value.value();
}

// [u32 字节数][GBK 无 NUL]；空串长度 0。
Result<std::string> read_lenstr(ByteReader& reader, const char* what) {
    auto length = read_u32(reader, what);
    if (!length.ok()) return length.status();
    auto bytes = reader.read_bytes(length.value());
    if (!bytes.ok()) {
        return Status::failure(std::string(what) + " 字符串体: " +
                                   bytes.status().message(),
                               bytes.status().offset());
    }
    const std::size_t string_offset = reader.position() - length.value();
    const auto view = bytes.value();
    auto utf8 = common::gbk_to_utf8(std::string_view(
        reinterpret_cast<const char*>(view.data()), view.size()));
    if (!utf8.ok()) {
        return Status::failure(std::string(what) + ": GBK 解码失败: " +
                                   utf8.status().message(),
                               string_offset);
    }
    return utf8.take();
}

// 限定在 [position, limit) 内的 NUL 结尾 GBK 串；越界或非法 GBK 报错。
Result<std::string> read_cstr_bounded(ByteReader& reader, std::size_t limit,
                                      const char* what) {
    const std::size_t start = reader.position();
    if (limit < start || limit > reader.size()) {
        return error_at(std::string(what) + ": 字符串边界非法", start);
    }
    auto bytes = reader.read_bytes(limit - start);
    if (!bytes.ok()) {
        return Status::failure(std::string(what) + ": " + bytes.status().message(),
                               bytes.status().offset());
    }
    const auto view = bytes.value();
    std::size_t nul = 0;
    while (nul < view.size() && view[nul] != 0) ++nul;
    if (nul == view.size()) {
        (void)reader.seek(start);
        return error_at(std::string(what) + ": 缺少 NUL 结尾", start);
    }
    auto utf8 = common::gbk_to_utf8(std::string_view(
        reinterpret_cast<const char*>(view.data()), nul));
    if (!utf8.ok()) {
        (void)reader.seek(start);
        return Status::failure(std::string(what) + ": GBK 解码失败: " +
                                   utf8.status().message(),
                               start);
    }
    (void)reader.seek(start + nul + 1);
    return utf8.take();
}

std::vector<std::string> split_cr(std::string_view text) {
    std::vector<std::string> parts;
    std::size_t begin = 0;
    while (begin <= text.size()) {
        const std::size_t end = text.find('\r', begin);
        if (end == std::string_view::npos) {
            parts.emplace_back(text.substr(begin));
            break;
        }
        parts.emplace_back(text.substr(begin, end - begin));
        begin = end + 1;
    }
    return parts;
}

// 变量表：[u32 n][u32 size][TAG×n][记录起点偏移×n][记录区]
// size 从 TAG 表起算，表总长 = 8 + size。
Result<VariableTable> parse_variable_table(ByteReader& reader, const char* what) {
    VariableTable table;
    table.raw_offset = reader.position();

    auto count = read_u32(reader, what);
    if (!count.ok()) return count.status();
    auto size = read_u32(reader, what);
    if (!size.ok()) return size.status();
    table.size_field = size.value();

    const std::size_t tag_offset = reader.position();
    if (size.value() > reader.remaining()) {
        return error_at(std::string(what) + ": size 越过段尾", tag_offset);
    }
    const std::size_t table_end = tag_offset + size.value();

    const std::uint32_t n = count.value();
    if (n == 0) {
        if (size.value() != 0) {
            return error_at(std::string(what) + ": n=0 但 size 非 0", tag_offset);
        }
        table.raw_size = table_end - table.raw_offset;
        return table;
    }
    if (static_cast<std::uint64_t>(n) * 8u > size.value()) {
        return error_at(std::string(what) + ": TAG/偏移区超过 size", tag_offset);
    }

    std::vector<std::uint32_t> tags;
    tags.reserve(n);
    for (std::uint32_t i = 0; i < n; ++i) {
        auto tag = read_u32(reader, what);
        if (!tag.ok()) return tag.status();
        tags.push_back(tag.value());
    }
    std::vector<std::uint32_t> record_offsets;
    record_offsets.reserve(n);
    for (std::uint32_t i = 0; i < n; ++i) {
        auto offset = read_u32(reader, what);
        if (!offset.ok()) return offset.status();
        record_offsets.push_back(offset.value());
    }

    // R13-5/P5：变量记录数已知，直接按 n 预留，避免大模块（client 单模块
    // 7.7 万变量）反复扩容搬移。
    table.vars.reserve(n);
    const std::size_t records_start = reader.position();
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::size_t record_start = reader.position();
        if (record_start + 4 > table_end) {
            return error_at(std::string(what) + ": 记录头越过变量表尾",
                            record_start);
        }
        auto step = read_u32(reader, what);
        if (!step.ok()) return step.status();
        if (step.value() < 9) {
            return error_at(std::string(what) + ": 步长小于最小定义体",
                            record_start);
        }
        // 用 64 位计算记录边界：step 是 u32，32 位 size_t 下
        // record_start + 4 + step 可能回绕成一个“看起来合法”的小值，
        // 后续 raw_size = record_end - record_start 也会下溢。所有边界
        // 比较都在 u64 上做，确认 <= table_end 后再转 size_t。
        std::uint64_t record_end =
            static_cast<std::uint64_t>(record_start) + 4u + step.value();
        // R22-R4：ECL 导出的个别记录把 step 写多 4B（其他杂项模块.e
        // zlibwapi_unzip 的参数记录），但下一条 offset 表项与记录 1 自身
        // 的 step 双重一致。step 与 offset 表冲突、且 offset 表指向的下一条
        // 记录本身是合法起点时，以 offset 表为记录边界；最后一条仍以
        // table_end 为准。只在 i+1<n 时触发，不吞掉其它异常记录。
        if (i + 1 < n) {
            const std::uint64_t next_start =
                static_cast<std::uint64_t>(records_start) + record_offsets[i + 1];
            constexpr std::uint64_t kMinRecordBytes = 4 + 4 + 2 + 1 + 1 + 1;
            if (next_start <= table_end &&
                record_end != next_start &&
                next_start >= static_cast<std::uint64_t>(record_start) +
                                   kMinRecordBytes &&
                next_start + 4 <= table_end) {
                const std::size_t saved = reader.position();
                std::uint32_t next_step = 0;
                bool next_ok = false;
                if (reader.seek(static_cast<std::size_t>(next_start)).ok()) {
                    auto peek = reader.read_u32();
                    next_ok = peek.ok();
                    if (next_ok) next_step = peek.value();
                    (void)reader.seek(saved);
                }
                // 先做减法上界，避免 next_start+4+step 溢出后误把损坏记录
                // 当成合法起点。
                if (next_ok && next_step >= 9 &&
                    next_step <= table_end - next_start - 4) {
                    record_end = next_start;
                }
            }
        }
        if (record_end > table_end) {
            return error_at(std::string(what) + ": 记录越过变量表尾", record_start);
        }

        auto type_code = read_u32(reader, what);
        if (!type_code.ok()) return type_code.status();
        auto flags = read_u16(reader, what);
        if (!flags.ok()) return flags.status();
        auto dims = read_u8(reader, what);
        if (!dims.ok()) return dims.status();

        Variable variable;
        variable.tag = tags[i];
        variable.type_code = type_code.value();
        variable.flags = flags.value();
        variable.dims = dims.value();
        variable.step = step.value();
        variable.raw_offset = record_start;
        variable.raw_size = static_cast<std::size_t>(record_end - record_start);
        variable.dim_lengths.reserve(variable.dims);
        for (std::uint8_t k = 0; k < variable.dims; ++k) {
            auto dim_length = read_u32(reader, what);
            if (!dim_length.ok()) return dim_length.status();
            variable.dim_lengths.push_back(dim_length.value());
        }
        auto name = read_cstr_bounded(reader, record_end, "变量名");
        if (!name.ok()) return name.status();
        variable.name = name.take();
        auto remark = read_cstr_bounded(reader, record_end, "变量备注");
        if (!remark.ok()) return remark.status();
        variable.remark = remark.take();

        if (reader.position() != record_end) {
            // 真实样本 test3 的 7 条“指针”参数在备注后带 4 字节 0；
            // 步长是权威边界，剩余字节按原样保留。
            auto extra =
                reader.read_bytes_copy(record_end - reader.position());
            if (!extra.ok()) {
                return Status::failure("变量记录扩展: " +
                                           extra.status().message(),
                                       extra.status().offset());
            }
            variable.extra = extra.take();
        }
        if (record_offsets[i] != record_start - records_start) {
            return error_at(std::string(what) + ": 记录起点偏移表不一致",
                            record_start);
        }
        table.vars.push_back(std::move(variable));
    }

    if (reader.position() != table_end) {
        return error_at(std::string(what) + ": 变量表未恰好结束",
                        reader.position());
    }
    table.raw_size = table_end - table.raw_offset;
    return table;
}

Result<std::vector<std::uint32_t>> read_u32_array(ByteReader& reader,
                                                  std::uint32_t count,
                                                  const char* what) {
    std::vector<std::uint32_t> values;
    values.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        auto value = read_u32(reader, what);
        if (!value.ok()) return value.status();
        values.push_back(value.value());
    }
    return values;
}

Result<std::vector<std::uint8_t>> read_bytes_copy(ByteReader& reader,
                                                  std::size_t count,
                                                  const char* what) {
    auto bytes = reader.read_bytes_copy(count);
    if (!bytes.ok()) {
        return Status::failure(std::string(what) + ": " + bytes.status().message(),
                               bytes.status().offset());
    }
    return bytes.take();
}

}  // namespace

std::size_t ProgramSegment::variable_count() const {
    std::size_t count = globals.size();
    for (const Assembly& assembly : assemblies) {
        count += assembly.members.vars.size();
    }
    for (const Method& method : methods) {
        count += method.locals.vars.size();
        count += method.params.vars.size();
    }
    for (const TypeDecl& type : types) {
        count += type.members.vars.size();
    }
    for (const DllCommand& dll : dlls) {
        count += dll.params.vars.size();
    }
    return count;
}

std::size_t ProgramSegment::assembly_member_count() const {
    std::size_t count = 0;
    for (const Assembly& assembly : assemblies) {
        count += assembly.members.vars.size();
    }
    return count;
}

Result<ProgramSegment> ProgramSegment::parse(
    std::span<const std::uint8_t> data) {
    ProgramSegment out;
    out.raw_size = data.size();
    ByteReader reader(data);

    auto head0 = read_u32(reader, "head0");
    if (!head0.ok()) return head0.status();
    out.head0 = head0.value();

    const std::size_t magic_offset = reader.position();
    auto magic = read_u32(reader, "程序段标识");
    if (!magic.ok()) return magic.status();
    out.magic = magic.value();
    if (out.magic != kProgramSegmentMagic) {
        return error_at("程序段标识不是 0x030BEF3F", magic_offset);
    }

    // 支持库区。
    const std::size_t lib_count_offset = reader.position();
    auto lib_count_value = read_u32(reader, "支持库数×4");
    if (!lib_count_value.ok()) return lib_count_value.status();
    if (lib_count_value.value() % 4 != 0) {
        return error_at("支持库数字段不是 4 的倍数", lib_count_offset);
    }
    const std::uint32_t lib_count = lib_count_value.value() / 4;
    constexpr std::uint32_t kMaxSupportLibs = 1024;
    if (lib_count > kMaxSupportLibs) {
        return error_at("支持库数超界", lib_count_offset);
    }
    if (static_cast<std::uint64_t>(lib_count) * 8u + 2u > reader.remaining()) {
        return error_at("支持库限额区越过段尾", lib_count_offset);
    }

    auto command_limits = read_u32_array(reader, lib_count, "命令数上限");
    if (!command_limits.ok()) return command_limits.status();

    const std::size_t object_marker_offset = reader.position();
    auto object_marker = read_u32(reader, "对象引用区标识");
    if (!object_marker.ok()) return object_marker.status();
    if (object_marker.value() != lib_count * 2u) {
        return error_at("对象引用区标识不是 2n", object_marker_offset);
    }
    std::vector<std::uint16_t> object_limits;
    object_limits.reserve(lib_count);
    for (std::uint32_t i = 0; i < lib_count; ++i) {
        auto value = read_u16(reader, "对象引用上限");
        if (!value.ok()) return value.status();
        object_limits.push_back(value.value());
    }

    const std::size_t constant_marker_offset = reader.position();
    auto constant_marker = read_u32(reader, "常量引用区标识");
    if (!constant_marker.ok()) return constant_marker.status();
    if (constant_marker.value() != lib_count * 2u) {
        return error_at("常量引用区标识不是 2n", constant_marker_offset);
    }
    std::vector<std::uint16_t> constant_limits;
    constant_limits.reserve(lib_count);
    for (std::uint32_t i = 0; i < lib_count; ++i) {
        auto value = read_u16(reader, "常量引用上限");
        if (!value.ok()) return value.status();
        constant_limits.push_back(value.value());
    }

    const std::size_t lib_total_offset = reader.position();
    auto lib_total = read_u16(reader, "库总数");
    if (!lib_total.ok()) return lib_total.status();
    if (lib_total.value() != lib_count) {
        return error_at("库总数与 n 不一致", lib_total_offset);
    }

    out.support_libs.reserve(lib_count);
    for (std::uint32_t i = 0; i < lib_count; ++i) {
        const std::size_t string_offset = reader.position();
        auto whole = read_lenstr(reader, "支持库名串");
        if (!whole.ok()) return whole.status();
        std::vector<std::string> parts = split_cr(whole.value());

        SupportLib library;
        library.short_name = parts.size() > 0 ? parts[0] : std::string();
        library.guid = parts.size() > 1 ? parts[1] : std::string();
        library.major = parts.size() > 2 ? parts[2] : std::string();
        library.minor = parts.size() > 3 ? parts[3] : std::string();
        library.display_name = parts.size() > 4 ? parts[4] : std::string();
        library.command_count_limit = command_limits.value()[i];
        library.object_ref_limit = object_limits[i];
        library.constant_ref_limit = constant_limits[i];
        library.raw_offset = string_offset;
        library.raw_size = reader.position() - string_offset;
        out.support_libs.push_back(std::move(library));
    }

    for (std::size_t i = 0; i < out.library_tail.size(); ++i) {
        auto value = read_u32(reader, "支持库区尾字段");
        if (!value.ok()) return value.status();
        out.library_tail[i] = value.value();
    }

    const std::size_t icon_length_offset = reader.position();
    auto icon_length = read_u32(reader, "图标长度");
    if (!icon_length.ok()) return icon_length.status();
    if (icon_length.value() > reader.remaining()) {
        return error_at("图标长度越过段尾", icon_length_offset);
    }
    auto icon = read_bytes_copy(reader, icon_length.value(), "图标");
    if (!icon.ok()) return icon.status();
    out.icon = icon.take();

    const std::size_t ext_length_offset = reader.position();
    auto ext_length = read_u32(reader, "扩展长度");
    if (!ext_length.ok()) return ext_length.status();
    if (ext_length.value() > reader.remaining()) {
        return error_at("扩展长度越过段尾", ext_length_offset);
    }
    auto extension = read_bytes_copy(reader, ext_length.value(), "扩展");
    if (!extension.ok()) return extension.status();
    out.extension = extension.take();

    // 程序集表：[u32 8*na][TAG×na][4*na 保留]。
    const std::size_t asm_table_offset = reader.position();
    auto asm_table_bytes = read_u32(reader, "程序集表字节数");
    if (!asm_table_bytes.ok()) return asm_table_bytes.status();
    if (asm_table_bytes.value() % 8 != 0) {
        return error_at("程序集表字节数不是 8 的倍数", asm_table_offset);
    }
    const std::uint32_t assembly_count = asm_table_bytes.value() / 8;
    if (static_cast<std::uint64_t>(assembly_count) * 8u > reader.remaining()) {
        return error_at("程序集表越过段尾", asm_table_offset);
    }
    auto assembly_tags =
        read_u32_array(reader, assembly_count, "程序集 TAG");
    if (!assembly_tags.ok()) return assembly_tags.status();
    auto assembly_offsets =
        read_u32_array(reader, assembly_count, "程序集第二列");
    if (!assembly_offsets.ok()) return assembly_offsets.status();
    out.assembly_offsets = assembly_offsets.value();

    out.assemblies.reserve(assembly_count);
    for (std::uint32_t i = 0; i < assembly_count; ++i) {
        Assembly assembly;
        assembly.tag = assembly_tags.value()[i];
        assembly.raw_offset = reader.position();

        auto attr = read_u32(reader, "程序集属性");
        if (!attr.ok()) return attr.status();
        assembly.attr = attr.value();
        auto base = read_u32(reader, "程序集基址");
        if (!base.ok()) return base.status();
        assembly.base = base.value();

        auto name = read_lenstr(reader, "程序集名");
        if (!name.ok()) return name.status();
        assembly.name = name.take();
        auto remark = read_lenstr(reader, "程序集备注");
        if (!remark.ok()) return remark.status();
        assembly.remark = remark.take();

        const std::size_t method_table_offset = reader.position();
        auto method_table_bytes = read_u32(reader, "程序集方法表字节数");
        if (!method_table_bytes.ok()) return method_table_bytes.status();
        if (method_table_bytes.value() % 4 != 0) {
            return error_at("程序集方法表字节数不是 4 的倍数",
                            method_table_offset);
        }
        const std::uint32_t method_count = method_table_bytes.value() / 4;
        if (static_cast<std::uint64_t>(method_count) * 4u > reader.remaining()) {
            return error_at("程序集方法表越过段尾", method_table_offset);
        }
        auto method_tags =
            read_u32_array(reader, method_count, "程序集方法 TAG");
        if (!method_tags.ok()) return method_tags.status();
        assembly.method_tags = method_tags.take();

        auto members = parse_variable_table(reader, "程序集成员变量表");
        if (!members.ok()) return members.status();
        assembly.members = members.take();
        assembly.raw_size = reader.position() - assembly.raw_offset;
        out.assemblies.push_back(std::move(assembly));
    }

    // 方法表：[u32 8*nm][TAG×nm][4*nm 保留]。
    const std::size_t method_table_offset = reader.position();
    auto method_table_bytes = read_u32(reader, "方法表字节数");
    if (!method_table_bytes.ok()) return method_table_bytes.status();
    if (method_table_bytes.value() % 8 != 0) {
        return error_at("方法表字节数不是 8 的倍数", method_table_offset);
    }
    const std::uint32_t method_count = method_table_bytes.value() / 8;
    if (static_cast<std::uint64_t>(method_count) * 8u > reader.remaining()) {
        return error_at("方法表越过段尾", method_table_offset);
    }
    auto method_tags = read_u32_array(reader, method_count, "方法 TAG");
    if (!method_tags.ok()) return method_tags.status();
    auto method_offsets =
        read_u32_array(reader, method_count, "方法第二列");
    if (!method_offsets.ok()) return method_offsets.status();
    out.method_offsets = method_offsets.value();

    out.methods.reserve(method_count);
    for (std::uint32_t i = 0; i < method_count; ++i) {
        Method method;
        method.tag = method_tags.value()[i];
        method.raw_offset = reader.position();

        auto owner = read_u32(reader, "方法所属");
        if (!owner.ok()) return owner.status();
        method.owner = owner.value();
        auto attr = read_u32(reader, "方法属性");
        if (!attr.ok()) return attr.status();
        method.attr = attr.value();
        auto return_type = read_u32(reader, "方法返回类型");
        if (!return_type.ok()) return return_type.status();
        method.return_type = return_type.value();

        auto name = read_lenstr(reader, "方法名");
        if (!name.ok()) return name.status();
        method.name = name.take();
        auto remark = read_lenstr(reader, "方法备注");
        if (!remark.ok()) return remark.status();
        method.remark = remark.take();

        auto locals = parse_variable_table(reader, "方法局部变量表");
        if (!locals.ok()) return locals.status();
        method.locals = locals.take();
        auto params = parse_variable_table(reader, "方法参数表");
        if (!params.ok()) return params.status();
        method.params = params.take();

        // 六段：连续 6 个 [u32 len][len 字节]，顺序 seg0..seg5。
        method.sections.raw_offset = reader.position();
        for (std::size_t section = 0; section < 6; ++section) {
            const std::size_t length_offset = reader.position();
            auto length = read_u32(reader, "方法六段长度");
            if (!length.ok()) return length.status();
            const std::uint32_t section_length = length.value();
            if (section_length > reader.remaining()) {
                return error_at("方法段长度越过段尾", length_offset);
            }
            if ((section == 0 || section == 2 || section == 3 || section == 4) &&
                section_length % 4 != 0) {
                return error_at("段 0/2/3/4 长度不是 4 的倍数", length_offset);
            }
            if (section == 1 && section_length % 9 != 0) {
                return error_at("段 1 长度不是 9 的倍数", length_offset);
            }
            auto bytes = read_bytes_copy(reader, section_length, "方法段数据");
            if (!bytes.ok()) return bytes.status();
            // 数据起点 = 当前读取位置；read_bytes_copy 已推进。
            method.sections.data_offset[section] =
                reader.position() - section_length;
            method.sections.data[section] = bytes.take();
        }
        method.sections.raw_size = reader.position() - method.sections.raw_offset;
        method.raw_size = reader.position() - method.raw_offset;
        out.methods.push_back(std::move(method));
    }

    // 全局变量表（结构同变量表）。
    out.globals_offset = reader.position();
    auto global_table = parse_variable_table(reader, "全局变量表");
    if (!global_table.ok()) return global_table.status();
    out.globals.reserve(global_table.value().vars.size());
    for (Variable& variable : global_table.value().vars) {
        GlobalVar global;
        global.tag = variable.tag;
        global.type_code = variable.type_code;
        global.flags = variable.flags;
        global.dims = variable.dims;
        global.dim_lengths = std::move(variable.dim_lengths);
        global.name = std::move(variable.name);
        global.remark = std::move(variable.remark);
        global.extra = std::move(variable.extra);
        global.step = variable.step;
        global.raw_offset = variable.raw_offset;
        global.raw_size = variable.raw_size;
        out.globals.push_back(std::move(global));
    }

    // 用户类型区：[u32 8n][TAG×n][4n 保留] + 记录。
    out.types_offset = reader.position();
    auto type_table_bytes = read_u32(reader, "用户类型表字节数");
    if (!type_table_bytes.ok()) return type_table_bytes.status();
    if (type_table_bytes.value() % 8 != 0) {
        return error_at("用户类型表字节数不是 8 的倍数", out.types_offset);
    }
    const std::uint32_t type_count = type_table_bytes.value() / 8;
    if (static_cast<std::uint64_t>(type_count) * 8u > reader.remaining()) {
        return error_at("用户类型表越过段尾", out.types_offset);
    }
    auto type_tags = read_u32_array(reader, type_count, "用户类型 TAG");
    if (!type_tags.ok()) return type_tags.status();
    auto type_offsets =
        read_u32_array(reader, type_count, "用户类型第二列");
    if (!type_offsets.ok()) return type_offsets.status();
    out.type_offsets = type_offsets.value();
    out.types.reserve(type_count);
    for (std::uint32_t i = 0; i < type_count; ++i) {
        TypeDecl type;
        type.tag = type_tags.value()[i];
        type.raw_offset = reader.position();

        auto flag = read_u32(reader, "类型标志");
        if (!flag.ok()) return flag.status();
        type.flag = flag.value();
        auto name = read_lenstr(reader, "类型名");
        if (!name.ok()) return name.status();
        type.name = name.take();
        auto remark = read_lenstr(reader, "类型备注");
        if (!remark.ok()) return remark.status();
        type.remark = remark.take();
        auto members = parse_variable_table(reader, "类型成员变量表");
        if (!members.ok()) return members.status();
        type.members = members.take();
        type.raw_size = reader.position() - type.raw_offset;
        out.types.push_back(std::move(type));
    }

    // DLL 命令区：[u32 8n][TAG×n][4n 保留] + 记录。
    out.dlls_offset = reader.position();
    auto dll_table_bytes = read_u32(reader, "DLL 命令表字节数");
    if (!dll_table_bytes.ok()) return dll_table_bytes.status();
    if (dll_table_bytes.value() % 8 != 0) {
        return error_at("DLL 命令表字节数不是 8 的倍数", out.dlls_offset);
    }
    const std::uint32_t dll_count = dll_table_bytes.value() / 8;
    if (static_cast<std::uint64_t>(dll_count) * 8u > reader.remaining()) {
        return error_at("DLL 命令表越过段尾", out.dlls_offset);
    }
    auto dll_tags = read_u32_array(reader, dll_count, "DLL 命令 TAG");
    if (!dll_tags.ok()) return dll_tags.status();
    auto dll_offsets =
        read_u32_array(reader, dll_count, "DLL 命令第二列");
    if (!dll_offsets.ok()) return dll_offsets.status();
    out.dll_offsets = dll_offsets.value();
    out.dlls.reserve(dll_count);
    for (std::uint32_t i = 0; i < dll_count; ++i) {
        DllCommand dll;
        dll.tag = dll_tags.value()[i];
        dll.raw_offset = reader.position();

        auto flag = read_u32(reader, "DLL 标志");
        if (!flag.ok()) return flag.status();
        dll.flag = flag.value();
        auto return_type = read_u32(reader, "DLL 返回类型");
        if (!return_type.ok()) return return_type.status();
        dll.return_type = return_type.value();

        auto name = read_lenstr(reader, "DLL 命令名");
        if (!name.ok()) return name.status();
        dll.name = name.take();
        auto remark = read_lenstr(reader, "DLL 命令备注");
        if (!remark.ok()) return remark.status();
        dll.remark = remark.take();
        auto dll_name = read_lenstr(reader, "DLL 库名");
        if (!dll_name.ok()) return dll_name.status();
        dll.dll_name = dll_name.take();
        auto function_name = read_lenstr(reader, "DLL 函数名");
        if (!function_name.ok()) return function_name.status();
        dll.function_name = function_name.take();

        auto params = parse_variable_table(reader, "DLL 参数表");
        if (!params.ok()) return params.status();
        dll.params = params.take();
        dll.raw_size = reader.position() - dll.raw_offset;
        out.dlls.push_back(std::move(dll));
    }

    // 段尾：记录而未解释的字节（真实样本恒为 40 字节全零）。
    out.trailing_offset = reader.position();
    auto trailing = reader.read_bytes_copy(reader.remaining());
    if (!trailing.ok()) return trailing.status();
    out.trailing = trailing.take();

    return out;
}

}  // namespace ecxx::model
