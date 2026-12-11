#include "model/resource_segment.h"

#include "common/bytes.h"
#include "common/encoding.h"

#include <cstring>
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

// ASCII 是 GBK 子集：纯 ASCII 串直接构造，避免每条名字都进 Win32 转换。
bool is_ascii(std::span<const std::uint8_t> bytes) {
    for (const std::uint8_t byte : bytes) {
        if (byte >= 0x80) return false;
    }
    return true;
}

// [定长 GBK 字节][不做 NUL 处理] → UTF-8。
Result<std::string> read_gbk_fixed(ByteReader& reader, std::size_t length,
                                   const char* what) {
    const std::size_t start = reader.position();
    auto bytes = reader.read_bytes(length);
    if (!bytes.ok()) {
        return Status::failure(std::string(what) + ": " + bytes.status().message(),
                               bytes.status().offset());
    }
    const auto view = bytes.value();
    if (is_ascii(view)) {
        return std::string(reinterpret_cast<const char*>(view.data()), view.size());
    }
    auto utf8 = common::gbk_to_utf8(std::string_view(
        reinterpret_cast<const char*>(view.data()), view.size()));
    if (!utf8.ok()) {
        return Status::failure(std::string(what) + ": GBK 解码失败: " +
                                   utf8.status().message(),
                               start);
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
    if (is_ascii(view.first(nul))) {
        std::string text(reinterpret_cast<const char*>(view.data()), nul);
        (void)reader.seek(start + nul + 1);
        return text;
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

// 常量值解码：value 是块内“值”字段的只读视图；value_offset 是它在段内的起点。
// 结构无法解释时保留原始字节并标记 Unknown，不丢弃。
void decode_value(std::span<const std::uint8_t> value,
                  std::size_t value_offset, Constant& constant) {
    constant.kind = ConstantKind::Unknown;
    constant.bytes.assign(value.begin(), value.end());
    if (value.empty()) return;

    const std::uint8_t marker = value.front();
    switch (marker) {
        case 0x17: {  // f64 数值
            if (value.size() != 1 + sizeof(double)) return;
            double number = 0.0;
            std::memcpy(&number, value.data() + 1, sizeof(number));
            constant.kind = ConstantKind::Number;
            constant.double_value = number;
            constant.bytes.clear();
            return;
        }
        case 0x18: {  // u16 逻辑：0xFFFF 真 / 0 假
            if (value.size() < 3) return;
            const std::uint16_t raw = static_cast<std::uint16_t>(
                value[1] | (static_cast<std::uint16_t>(value[2]) << 8));
            constant.kind = ConstantKind::Bool;
            constant.bool_value = raw != 0;
            constant.bytes.clear();
            return;
        }
        case 0x19: {  // f64 OLE 日期（1899-12-30 起的天数）
            if (value.size() != 1 + sizeof(double)) return;
            double days = 0.0;
            std::memcpy(&days, value.data() + 1, sizeof(days));
            constant.kind = ConstantKind::Date;
            constant.double_value = days;
            constant.bytes.clear();
            return;
        }
        case 0x1A: {  // [u32 长度含 NUL][GBK][NUL]
            if (value.size() < 5) return;
            const std::uint32_t length = static_cast<std::uint32_t>(
                value[1] | (static_cast<std::uint32_t>(value[2]) << 8) |
                (static_cast<std::uint32_t>(value[3]) << 16) |
                (static_cast<std::uint32_t>(value[4]) << 24));
            if (length == 0 || static_cast<std::size_t>(length) + 5 != value.size()) {
                return;
            }
            if (value.back() != 0) return;
            auto utf8 = common::gbk_to_utf8(std::string_view(
                reinterpret_cast<const char*>(value.data() + 5), length - 1));
            if (!utf8.ok()) return;  // 值体非法：保留原始字节，标记 Unknown
            constant.kind = ConstantKind::Text;
            constant.text_utf8 = utf8.take();
            constant.bytes.clear();
            return;
        }
        default: {  // 其他资源：[u32 n][n 字节]
            if (value.size() < 4) return;
            const std::uint32_t length = static_cast<std::uint32_t>(
                value[0] | (static_cast<std::uint32_t>(value[1]) << 8) |
                (static_cast<std::uint32_t>(value[2]) << 16) |
                (static_cast<std::uint32_t>(value[3]) << 24));
            if (static_cast<std::size_t>(length) + 4 != value.size()) return;
            constant.kind = ConstantKind::Resource;
            constant.bytes.assign(value.begin() + 4, value.end());
            return;
        }
    }
}

Result<WindowHeader> parse_window(ByteReader& reader) {
    WindowHeader window;
    window.raw_offset = reader.position();
    const std::size_t record_start = window.raw_offset;

    auto asm_tag = read_u32(reader, "窗口程序集 TAG");
    if (!asm_tag.ok()) return asm_tag.status();
    window.asm_tag = asm_tag.value();

    auto name_length = read_u32(reader, "窗口名长度");
    if (!name_length.ok()) return name_length.status();
    constexpr std::uint32_t kMaxWindowName = 4096;
    if (name_length.value() > kMaxWindowName) {
        return error_at("窗口名长度超界", reader.position() - 4);
    }
    window.name_length = name_length.value();
    auto name = read_gbk_fixed(reader, name_length.value(), "窗口名");
    if (!name.ok()) return name.status();
    window.name = name.take();

    auto remark_length = read_u32(reader, "窗口备注长度");
    if (!remark_length.ok()) return remark_length.status();
    constexpr std::uint32_t kMaxWindowRemark = 1u << 20;
    if (remark_length.value() > kMaxWindowRemark) {
        return error_at("窗口备注长度超界", reader.position() - 4);
    }
    window.remark_length = remark_length.value();
    auto remark = read_gbk_fixed(reader, remark_length.value(), "窗口备注");
    if (!remark.ok()) return remark.status();
    window.remark = remark.take();

    const std::size_t count_offset = reader.position();
    auto count = read_u32(reader, "窗口记录条目数");
    if (!count.ok()) return count.status();
    window.record_count = count.value();
    constexpr std::uint32_t kMaxWindowEntries = 200000;
    if (window.record_count == 0 || window.record_count > kMaxWindowEntries) {
        return error_at("窗口记录条目数非法", count_offset);
    }

    const std::size_t total_offset = reader.position();
    auto total = read_u32(reader, "窗口记录 total");
    if (!total.ok()) return total.status();
    window.total = total.value();
    if (window.total < 8u * window.record_count + 4u) {
        return error_at("窗口记录 total 小于头部开销", total_offset);
    }

    auto self_tag = read_u32(reader, "窗口自身 TAG");
    if (!self_tag.ok()) return self_tag.status();
    window.self_tag = self_tag.value();

    const std::uint32_t control_count = window.record_count - 1;
    window.control_tags.reserve(control_count);
    for (std::uint32_t i = 0; i < control_count; ++i) {
        auto tag = read_u32(reader, "窗口控件/菜单 TAG");
        if (!tag.ok()) return tag.status();
        window.control_tags.push_back(tag.value());
    }

    // [u32 0] 保留槽；真实样本恒 0，保留原值供窗口模型使用。
    auto reserved = read_u32(reader, "窗口记录保留槽");
    if (!reserved.ok()) return reserved.status();
    window.reserved = reserved.value();

    std::vector<std::uint32_t> offsets;
    offsets.reserve(window.record_count);
    const std::size_t offsets_offset = reader.position();
    window.offsets_offset = offsets_offset;
    for (std::uint32_t i = 0; i < window.record_count; ++i) {
        auto offset = read_u32(reader, "窗口条目偏移");
        if (!offset.ok()) return offset.status();
        offsets.push_back(offset.value());
    }

    // header_length + total 两个 u32 相加可能在 32 位 size_t 下回绕，
    // 使后面的边界检查误判为“记录很短”。统一用 u64 计算并一次性校验。
    const std::uint64_t header_length =
        20ull + name_length.value() + remark_length.value();
    const std::uint64_t raw_length = header_length + window.total;
    if (raw_length > reader.size() - record_start) {
        return error_at("窗口记录越过资源段尾", record_start);
    }
    window.raw_length = static_cast<std::size_t>(raw_length);
    window.entry_offset = reader.position();
    window.entry_area_size =
        static_cast<std::size_t>(window.total) - 8u * window.record_count - 4u;
    if (window.entry_area_size > reader.size() - window.entry_offset) {
        return error_at("窗口条目区越过资源段尾", window.entry_offset);
    }

    // 偏移表：前 n-1 项是控件/菜单条目起点，末项是自身条目长度；
    // 全部相对条目区起点。只做单调性与边界校验，条目内容留给 W5b。
    // 最后一项是自身条目长度，比控件条目起点小，不参与递增校验。
    for (std::size_t i = 0; i < offsets.size(); ++i) {
        if (offsets[i] > window.entry_area_size) {
            return error_at("窗口条目偏移越过条目区", offsets_offset + 4 * i);
        }
        if (i + 2 < offsets.size() && offsets[i] >= offsets[i + 1]) {
            return error_at("窗口条目偏移未递增", offsets_offset + 4 * i);
        }
    }

    window.entry_offsets = std::move(offsets);
    const std::size_t record_end = record_start + window.raw_length;
    if (auto status = reader.seek(record_end); !status.ok()) return status;
    return window;
}

Result<Constant> parse_constant(ByteReader& reader,
                                std::span<const std::uint8_t> segment,
                                std::uint32_t tag, std::size_t table_end) {
    Constant constant;
    constant.tag = tag;
    constant.raw_offset = reader.position();
    const std::size_t block_start = constant.raw_offset;

    auto block_length = read_u32(reader, "常量块长");
    if (!block_length.ok()) return block_length.status();
    if (block_length.value() < 4) {
        return error_at("常量块长小于 4", block_start);
    }
    const std::uint64_t block_end_64 =
        static_cast<std::uint64_t>(block_start) + 4u + block_length.value();
    if (block_end_64 > table_end) {
        return error_at("常量块越过常量表尾", block_start);
    }
    const std::size_t block_end = static_cast<std::size_t>(block_end_64);

    auto flags = read_u16(reader, "常量标志");
    if (!flags.ok()) return flags.status();
    constant.flags = flags.value();

    auto name = read_cstr_bounded(reader, block_end, "常量名");
    if (!name.ok()) return name.status();
    constant.name = name.take();
    auto remark = read_cstr_bounded(reader, block_end, "常量备注");
    if (!remark.ok()) return remark.status();
    constant.remark = remark.take();

    const std::size_t value_offset = reader.position();
    auto value = reader.read_bytes(block_end - value_offset);
    if (!value.ok()) return value.status();
    decode_value(value.value(), value_offset, constant);

    constant.raw_block.assign(segment.begin() + block_start,
                              segment.begin() + block_end);
    if (auto status = reader.seek(block_end); !status.ok()) return status;
    return constant;
}

}  // namespace

Result<ResourceSegment> ResourceSegment::parse(
    std::span<const std::uint8_t> data) {
    ResourceSegment out;
    out.raw_size = data.size();
    ByteReader reader(data);

    // 顶层：[u32 8N][窗口对象 TAG×N][地址槽×(N+1)]。
    const std::size_t table_bytes_offset = reader.position();
    auto table_bytes = read_u32(reader, "窗口对象表字节数");
    if (!table_bytes.ok()) return table_bytes.status();
    if (table_bytes.value() % 8 != 0) {
        return error_at("窗口对象表字节数不是 8 的倍数", table_bytes_offset);
    }
    const std::uint32_t window_count = table_bytes.value() / 8;
    constexpr std::uint32_t kMaxWindows = 100000;
    if (window_count > kMaxWindows) {
        return error_at("窗口数超界", table_bytes_offset);
    }
    if (static_cast<std::uint64_t>(window_count) * 4u > reader.remaining()) {
        return error_at("窗口对象 TAG 表越过段尾", table_bytes_offset);
    }

    out.window_tags.reserve(window_count);
    for (std::uint32_t i = 0; i < window_count; ++i) {
        auto tag = read_u32(reader, "窗口对象 TAG");
        if (!tag.ok()) return tag.status();
        out.window_tags.push_back(tag.value());
    }
    // N=0 时不存在地址槽（真实无窗口样本为 [0][常量表][尾部]）。
    if (window_count != 0) {
        const std::size_t slots_offset = reader.position();
        if (static_cast<std::uint64_t>(window_count + 1u) * 4u >
            reader.remaining()) {
            return error_at("窗口地址槽越过段尾", slots_offset);
        }
        out.window_address_slots.reserve(window_count + 1u);
        for (std::uint32_t i = 0; i < window_count + 1u; ++i) {
            auto slot = read_u32(reader, "窗口地址槽");
            if (!slot.ok()) return slot.status();
            out.window_address_slots.push_back(slot.value());
        }
    }

    // 窗口区：记录按顶层 TAG 顺序排列；相邻记录之间有独立 4 字节槽位。
    out.windows.reserve(window_count);
    for (std::uint32_t i = 0; i < window_count; ++i) {
        auto window = parse_window(reader);
        if (!window.ok()) return window.status();
        out.windows.push_back(window.take());
        if (i + 1 < window_count) {
            const std::size_t slot_offset = reader.position();
            auto slot = read_u32(reader, "窗口间槽位");
            if (!slot.ok()) return slot.status();
            (void)slot_offset;
        }
    }

    // 常量表。
    out.constants_offset = reader.position();
    auto count = read_u32(reader, "常量数");
    if (!count.ok()) return count.status();
    auto body = read_u32(reader, "常量表体长度");
    if (!body.ok()) return body.status();

    const std::uint32_t constant_count = count.value();
    constexpr std::uint32_t kMaxConstants = 2000000;
    if (constant_count > kMaxConstants) {
        return error_at("常量数超界", out.constants_offset);
    }
    if (constant_count == 0) {
        if (body.value() != 0) {
            return error_at("常量数为 0 但表体长度非 0", out.constants_offset + 4);
        }
        out.trailing_offset = reader.position();
        auto trailing = reader.read_bytes_copy(reader.remaining());
        if (!trailing.ok()) return trailing.status();
        out.trailing = trailing.take();
        return out;
    }
    if (body.value() < 8u * constant_count) {
        return error_at("常量表体长度不足以容纳 TAG/偏移表",
                        out.constants_offset + 4);
    }
    const std::uint64_t table_end_64 =
        static_cast<std::uint64_t>(out.constants_offset) + 8u + body.value();
    if (table_end_64 > data.size()) {
        return error_at("常量表越过资源段尾", out.constants_offset);
    }
    const std::size_t table_end = static_cast<std::size_t>(table_end_64);

    std::vector<std::uint32_t> tags;
    tags.reserve(constant_count);
    for (std::uint32_t i = 0; i < constant_count; ++i) {
        auto tag = read_u32(reader, "常量 TAG");
        if (!tag.ok()) return tag.status();
        tags.push_back(tag.value());
    }
    auto reserved = read_u32(reader, "常量表保留槽");
    if (!reserved.ok()) return reserved.status();

    const std::size_t blocks_base =
        out.constants_offset + 8u + 8u * constant_count;
    std::vector<std::uint32_t> offsets;
    if (constant_count > 1) {
        offsets.reserve(constant_count - 1);
        for (std::uint32_t i = 1; i < constant_count; ++i) {
            auto offset = read_u32(reader, "常量块偏移");
            if (!offset.ok()) return offset.status();
            offsets.push_back(offset.value());
        }
    }
    if (reader.position() != blocks_base) {
        return error_at("常量表头未恰好结束", reader.position());
    }

    out.constants.reserve(constant_count);
    for (std::uint32_t i = 0; i < constant_count; ++i) {
        const std::size_t block_start = reader.position();
        if (block_start >= table_end) {
            return error_at("常量块起点越过常量表尾", block_start);
        }
        if (i > 0) {
            const std::size_t relative = block_start - blocks_base;
            if (offsets[i - 1] != relative) {
                return error_at("常量块偏移表不一致", blocks_base + offsets[i - 1]);
            }
        }
        auto constant = parse_constant(reader, data, tags[i], table_end);
        if (!constant.ok()) return constant.status();
        out.constants.push_back(constant.take());
    }
    if (reader.position() != table_end) {
        return error_at("常量块未恰好结束", reader.position());
    }

    out.trailing_offset = table_end;
    auto trailing = reader.read_bytes_copy(reader.remaining());
    if (!trailing.ok()) return trailing.status();
    out.trailing = trailing.take();
    return out;
}

}  // namespace ecxx::model
