// ecxx — COFF32 写出器实现
#include "codegen/coff.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <string>
#include <unordered_map>
#include <utility>

namespace ecxx::codegen {
namespace {

// PE/COFF 规范：节重定位数 > 0xFFFF 时必须使用 NRELOC_OVFL 溢出表示。
inline constexpr std::uint32_t kCoffSectionRelocOverflow = 0x01000000u;

bool section_relocation_overflow(const CoffSection& section) {
    return section.relocations.size() >
           std::numeric_limits<std::uint16_t>::max();
}

void put_u16(std::vector<std::uint8_t>& out, std::uint16_t value) {
    // 一次 insert 代替两次 push_back（大工程重定位/符号表有上千万次）。
    const std::uint8_t bytes[2] = {
        static_cast<std::uint8_t>(value & 0xFF),
        static_cast<std::uint8_t>((value >> 8) & 0xFF)};
    out.insert(out.end(), bytes, bytes + 2);
}

void put_u32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    const std::uint8_t bytes[4] = {
        static_cast<std::uint8_t>(value & 0xFF),
        static_cast<std::uint8_t>((value >> 8) & 0xFF),
        static_cast<std::uint8_t>((value >> 16) & 0xFF),
        static_cast<std::uint8_t>((value >> 24) & 0xFF)};
    out.insert(out.end(), bytes, bytes + 4);
}

// 一条 10B 重定位记录：一次 insert，避免 2×put_u32 + put_u16 的 3 次
// size 更新（client 约 265 万条）。
void put_relocation(std::vector<std::uint8_t>& out,
                    const CoffRelocation& relocation) {
    std::uint8_t bytes[10];
    for (int i = 0; i < 4; ++i) {
        bytes[i] =
            static_cast<std::uint8_t>((relocation.offset >> (8 * i)) & 0xFF);
    }
    for (int i = 0; i < 4; ++i) {
        bytes[4 + i] = static_cast<std::uint8_t>(
            (relocation.symbol_index >> (8 * i)) & 0xFF);
    }
    bytes[8] = static_cast<std::uint8_t>(relocation.type & 0xFF);
    bytes[9] = static_cast<std::uint8_t>((relocation.type >> 8) & 0xFF);
    out.insert(out.end(), bytes, bytes + 10);
}

void put_i16(std::vector<std::uint8_t>& out, std::int16_t value) {
    put_u16(out, static_cast<std::uint16_t>(value));
}

// -fno-exceptions（R13-5/P1）：不再用 `.at()` 抛异常；长名偏移必然由
// serialize() 前面的 intern 预登记，查不到说明调用方状态不一致，返回
// false 由 serialize() 转成 Status::failure，而不是 abort。
using LongNameOffsets =
    std::unordered_map<std::string, std::uint32_t, CoffStringHash,
                       CoffStringEqual>;

bool put_name8(std::vector<std::uint8_t>& out, std::string_view name,
               const LongNameOffsets& long_offsets) {
    if (name.size() <= 8) {
        out.insert(out.end(), name.begin(), name.end());
        out.resize(out.size() + (8 - name.size()), 0);
        return true;
    }
    const auto found = long_offsets.find(name);
    if (found == long_offsets.end()) return false;
    put_u32(out, 0);
    put_u32(out, found->second);
    return true;
}

bool put_section_name8(std::vector<std::uint8_t>& out, std::string_view name,
                       const LongNameOffsets& long_offsets) {
    if (name.size() <= 8) {
        out.insert(out.end(), name.begin(), name.end());
        out.resize(out.size() + (8 - name.size()), 0);
        return true;
    }
    const auto found = long_offsets.find(name);
    if (found == long_offsets.end()) return false;
    // COFF 对象节长名的约定：'/' + string table 偏移（十进制 ASCII）。
    const std::string text = "/" + std::to_string(found->second);
    if (text.size() > 8) return false;
    out.insert(out.end(), text.begin(), text.end());
    out.resize(out.size() + (8 - text.size()), 0);
    return true;
}

}  // namespace

std::uint32_t CoffWriter::add_section(std::string name,
                                      std::uint32_t characteristics) {
    CoffSection section;
    section.name = std::move(name);
    section.characteristics = characteristics;
    sections_.push_back(std::move(section));
    return static_cast<std::uint32_t>(sections_.size());
}

std::uint32_t CoffWriter::add_section(std::string name,
                                      std::uint32_t characteristics,
                                      std::span<const std::uint8_t> data) {
    const std::uint32_t index = add_section(std::move(name), characteristics);
    sections_.back().data.assign(data.begin(), data.end());
    return index;
}

std::uint32_t CoffWriter::add_section(std::string name,
                                      std::uint32_t characteristics,
                                      std::vector<std::uint8_t>&& data) {
    const std::uint32_t index = add_section(std::move(name), characteristics);
    sections_.back().data = std::move(data);
    return index;
}

void CoffWriter::reserve_relocations(std::uint32_t section_index,
                                     std::size_t count) {
    if (section_index == 0 || section_index > sections_.size()) return;
    sections_[section_index - 1].relocations.reserve(count);
}

common::Status CoffWriter::append_data(std::uint32_t section_index,
                                       std::span<const std::uint8_t> data) {
    if (section_index == 0 || section_index > sections_.size()) {
        return common::Status::failure("COFF section index out of range");
    }
    auto& target = sections_[section_index - 1].data;
    target.insert(target.end(), data.begin(), data.end());
    return {};
}

std::uint32_t CoffWriter::add_symbol(std::string name,
                                     std::int32_t section_number,
                                     std::uint32_t value, std::uint16_t type,
                                     std::uint8_t storage_class) {
    CoffSymbol symbol;
    symbol.name = std::move(name);
    symbol.section_number = section_number;
    symbol.value = value;
    symbol.type = type;
    symbol.storage_class = storage_class;
    symbols_.push_back(std::move(symbol));
    const std::uint32_t index =
        static_cast<std::uint32_t>(symbols_.size() - 1);
    // emplace 保留首次出现（与旧线性查找一致）；重复名只记录首个下标。
    symbol_index_.emplace(symbols_.back().name, index);
    return index;
}

std::uint32_t CoffWriter::find_symbol(std::string_view name) const {
    const auto found = symbol_index_.find(name);
    return found == symbol_index_.end() ? kCoffInvalidIndex : found->second;
}

common::Status CoffWriter::add_relocation(std::uint32_t section_index,
                                          std::uint32_t offset,
                                          std::uint32_t symbol_index,
                                          std::uint16_t type) {
    if (section_index == 0 || section_index > sections_.size()) {
        return common::Status::failure("COFF relocation section out of range");
    }
    if (symbol_index >= symbols_.size()) {
        return common::Status::failure("COFF relocation symbol out of range");
    }
    if (type != kCoffRelDir32 && type != kCoffRelRel32) {
        return common::Status::failure("unsupported COFF relocation type");
    }
    const auto& data = sections_[section_index - 1].data;
    if (static_cast<std::uint64_t>(offset) + 4 > data.size()) {
        return common::Status::failure("COFF relocation offset out of range");
    }
    sections_[section_index - 1].relocations.push_back({offset, symbol_index, type});
    return {};
}

common::Status CoffWriter::append_relocations(
    std::uint32_t section_index,
    const std::vector<CoffRelocation>& relocations) {
    if (section_index == 0 || section_index > sections_.size()) {
        return common::Status::failure("COFF relocation section out of range");
    }
    CoffSection& section = sections_[section_index - 1];
    const std::size_t data_size = section.data.size();
    for (const CoffRelocation& relocation : relocations) {
        if (relocation.symbol_index >= symbols_.size()) {
            return common::Status::failure(
                "COFF relocation symbol out of range");
        }
        if (relocation.type != kCoffRelDir32 &&
            relocation.type != kCoffRelRel32) {
            return common::Status::failure(
                "unsupported COFF relocation type");
        }
        if (static_cast<std::uint64_t>(relocation.offset) + 4 > data_size) {
            return common::Status::failure(
                "COFF relocation offset out of range");
        }
    }
    section.relocations.insert(section.relocations.end(),
                               relocations.begin(), relocations.end());
    return {};
}

const CoffSection& CoffWriter::section(std::uint32_t section_index) const {
    return sections_[section_index - 1];
}

common::Result<std::vector<std::uint8_t>> CoffWriter::serialize() const {
    if (sections_.size() > std::numeric_limits<std::uint16_t>::max()) {
        return common::Status::failure("too many COFF sections");
    }
    if (symbols_.size() > std::numeric_limits<std::uint32_t>::max()) {
        return common::Status::failure("too many COFF symbols");
    }

    const std::uint32_t section_count =
        static_cast<std::uint32_t>(sections_.size());
    const std::uint32_t symbol_count =
        static_cast<std::uint32_t>(symbols_.size());
    const std::uint64_t symbol_table_offset = 20ull + 40ull * section_count;
    const std::uint64_t string_table_offset =
        symbol_table_offset + 18ull * symbol_count;
    if (string_table_offset > std::numeric_limits<std::uint32_t>::max()) {
        return common::Status::failure("COFF symbol table too large");
    }

    // string table：首 4 字节为总长（含自身），其后为 NUL 结尾长名。
    std::vector<std::uint8_t> string_table(4, 0);
    LongNameOffsets long_offsets;
    long_offsets.reserve(symbols_.size() + sections_.size());
    auto intern = [&](std::string_view name) {
        auto found = long_offsets.find(name);
        if (found != long_offsets.end()) return found->second;
        if (string_table.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::numeric_limits<std::uint32_t>::max();
        }
        const std::uint32_t offset =
            static_cast<std::uint32_t>(string_table.size());
        string_table.insert(string_table.end(), name.begin(), name.end());
        string_table.push_back(0);
        long_offsets.emplace(std::string(name), offset);
        return offset;
    };

    for (const CoffSection& section : sections_) {
        if (section.name.size() > 8) (void)intern(section.name);
    }
    for (const CoffSymbol& symbol : symbols_) {
        if (symbol.name.size() > 8) (void)intern(symbol.name);
    }
    if (string_table.size() > std::numeric_limits<std::uint32_t>::max()) {
        return common::Status::failure("COFF string table too large");
    }
    const std::uint32_t string_table_size =
        static_cast<std::uint32_t>(string_table.size());
    string_table[0] = static_cast<std::uint8_t>(string_table_size & 0xFF);
    string_table[1] = static_cast<std::uint8_t>((string_table_size >> 8) & 0xFF);
    string_table[2] = static_cast<std::uint8_t>((string_table_size >> 16) & 0xFF);
    string_table[3] = static_cast<std::uint8_t>((string_table_size >> 24) & 0xFF);

    // 布局与 ECL 参考 OBJ 一致：头 → 节表 → 符号表 → string table →
    // 各节重定位 → 各节原始数据（节间不额外对齐）。
    std::vector<std::uint32_t> relocation_offsets(sections_.size(), 0);
    std::vector<std::uint32_t> raw_data_offsets(sections_.size(), 0);
    std::uint64_t cursor = string_table_offset + string_table.size();
    for (std::size_t i = 0; i < sections_.size(); ++i) {
        relocation_offsets[i] = static_cast<std::uint32_t>(cursor);
        // PE/COFF：节重定位数超过 0xFFFF 时置 IMAGE_SCN_LNK_NRELOC_OVFL，
        // NumberOfRelocations 写 0xFFFF，并在重定位区首条写入真实计数
        // （含该首条）。大型工程（如 client）单个 .text 会超过 65535 条。
        const std::size_t extra = section_relocation_overflow(sections_[i])
                                      ? 1u
                                      : 0u;
        cursor += 10ull * (sections_[i].relocations.size() + extra);
    }
    for (std::size_t i = 0; i < sections_.size(); ++i) {
        if (sections_[i].data.empty()) {
            raw_data_offsets[i] = 0;
            continue;
        }
        raw_data_offsets[i] = static_cast<std::uint32_t>(cursor);
        cursor += sections_[i].data.size();
    }
    if (cursor > std::numeric_limits<std::uint32_t>::max()) {
        return common::Status::failure("COFF output exceeds 4 GiB");
    }
    const std::size_t total_size = static_cast<std::size_t>(cursor);

    std::vector<std::uint8_t> out;
    out.reserve(total_size);

    // 文件头 20B。TimeDateStamp=0 保证确定性；无可选头。
    put_u16(out, kCoffMachineI386);
    put_u16(out, static_cast<std::uint16_t>(section_count));
    put_u32(out, 0);
    put_u32(out, static_cast<std::uint32_t>(symbol_table_offset));
    put_u32(out, symbol_count);
    put_u16(out, 0);
    put_u16(out, 0);

    // 节头 40B × N。
    for (std::size_t i = 0; i < sections_.size(); ++i) {
        const CoffSection& section = sections_[i];
        if (section.data.size() > std::numeric_limits<std::uint32_t>::max()) {
            return common::Status::failure("COFF section exceeds format limits");
        }
        if (!put_section_name8(out, section.name, long_offsets)) {
            return common::Status::failure("COFF section name offset too large");
        }
        const bool reloc_overflow = section_relocation_overflow(section);
        put_u32(out, 0);  // VirtualSize
        put_u32(out, 0);  // VirtualAddress
        put_u32(out, static_cast<std::uint32_t>(section.data.size()));
        put_u32(out, raw_data_offsets[i]);
        put_u32(out,
                section.relocations.empty() ? 0 : relocation_offsets[i]);
        put_u32(out, 0);  // PointerToLinenumbers
        put_u16(out, reloc_overflow
                        ? std::numeric_limits<std::uint16_t>::max()
                        : static_cast<std::uint16_t>(
                              section.relocations.size()));
        put_u16(out, 0);  // NumberOfLinenumbers
        put_u32(out, section.characteristics |
                         (reloc_overflow ? kCoffSectionRelocOverflow : 0u));
    }

    // 符号 18B × N（无 aux）。
    for (const CoffSymbol& symbol : symbols_) {
        if (!put_name8(out, symbol.name, long_offsets)) {
            return common::Status::failure("COFF symbol name offset missing");
        }
        put_u32(out, symbol.value);
        put_i16(out, static_cast<std::int16_t>(symbol.section_number));
        put_u16(out, symbol.type);
        out.push_back(symbol.storage_class);
        out.push_back(0);
    }

    out.insert(out.end(), string_table.begin(), string_table.end());

    // 重定位 10B × N（按节顺序）。溢出节先写一条计数项：VirtualAddress
    // = 真实条数 + 1（含自身），SymbolTableIndex/Type 为 0。
    for (const CoffSection& section : sections_) {
        if (section_relocation_overflow(section)) {
            put_u32(out, static_cast<std::uint32_t>(
                             section.relocations.size() + 1));
            put_u32(out, 0);
            put_u16(out, 0);
        }
        for (const CoffRelocation& relocation : section.relocations) {
            put_relocation(out, relocation);
        }
    }

    // 原始数据（按节顺序）。
    for (const CoffSection& section : sections_) {
        out.insert(out.end(), section.data.begin(), section.data.end());
    }

    if (out.size() != total_size) {
        return common::Status::failure("COFF serialized size mismatch");
    }
    return out;
}

}  // namespace ecxx::codegen
