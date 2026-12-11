// ecxx — COFF32 (i386 对象文件) 写出器
//
// 只负责 COFF 容器：文件头 / 节表 / 符号表 / 重定位 / string table。
// 节内容、符号与重定位由 templates 或后续 emit_obj 通过本 API 填充。
// 格式依据：docs/reference/obj-templates.md、docs/reference/static-link.md，
// 并与 tmp/r5/run-*/01_empty_a/build/01_empty_a.obj 对照。
#pragma once

#include "common/result.h"
#include "common/string_hash.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ecxx::codegen {

// IMAGE_FILE_MACHINE_I386
inline constexpr std::uint16_t kCoffMachineI386 = 0x014C;

// IMAGE_REL_I386_*
inline constexpr std::uint16_t kCoffRelDir32 = 0x0006;
inline constexpr std::uint16_t kCoffRelRel32 = 0x0014;

// IMAGE_SYM_TYPE_FUNCTION / IMAGE_SYM_CLASS_*
inline constexpr std::uint16_t kCoffTypeFunction = 0x0020;
inline constexpr std::uint16_t kCoffTypeNone = 0x0000;
inline constexpr std::uint8_t kCoffStorageExternal = 2;
inline constexpr std::uint8_t kCoffStorageStatic = 3;

// ECL 参考 OBJ 的节特征（01_empty_a.obj）。
inline constexpr std::uint32_t kCoffSectionDrectve = 0x00100A00;  // info + remove
inline constexpr std::uint32_t kCoffSectionRData = 0x40300000;    // data/read/4B
inline constexpr std::uint32_t kCoffSectionText = 0x60300020;     // code/execute/read/4B

inline constexpr std::uint32_t kCoffInvalidIndex = 0xFFFFFFFFu;

struct CoffRelocation {
    std::uint32_t offset = 0;        // 节内偏移
    std::uint32_t symbol_index = 0;  // 符号表下标
    std::uint16_t type = kCoffRelDir32;
};

struct CoffSection {
    std::string name;
    std::uint32_t characteristics = 0;
    std::vector<std::uint8_t> data;
    std::vector<CoffRelocation> relocations;
};

struct CoffSymbol {
    std::string name;
    std::uint32_t value = 0;
    // 1 起为节号；0=未定义；-1=绝对；-2=调试。
    std::int32_t section_number = 0;
    std::uint16_t type = kCoffTypeNone;
    std::uint8_t storage_class = kCoffStorageStatic;
};

// 透明字符串哈希/比较：unordered_map<string> 可用 string_view 查找，
// 避免大工程每查一个符号都构造临时 std::string。
using CoffStringHash = common::TransparentStringHash;
using CoffStringEqual = common::TransparentStringEqual;

// 单遍写出：所有节/符号/重定位在 serialize() 前追加完毕。
// serialize() 只扫描一次并预留总容量，禁止 O(n²)。
class CoffWriter {
public:
    // 节索引从 1 开始（与 COFF SectionNumber 一致）。
    std::uint32_t add_section(std::string name, std::uint32_t characteristics);
    std::uint32_t add_section(std::string name, std::uint32_t characteristics,
                              std::span<const std::uint8_t> data);
    // 移动入口：大节（全量方法码/常量池）避免再复制一份。
    std::uint32_t add_section(std::string name, std::uint32_t characteristics,
                              std::vector<std::uint8_t>&& data);
    // 预留某节的重定位表容量（全量发射时避免循环内反复翻倍）。
    void reserve_relocations(std::uint32_t section_index, std::size_t count);
    common::Status append_data(std::uint32_t section_index,
                               std::span<const std::uint8_t> data);

    // 返回符号表下标（无 aux 记录，即顺序号）。
    std::uint32_t add_symbol(std::string name, std::int32_t section_number,
                             std::uint32_t value, std::uint16_t type,
                             std::uint8_t storage_class);
    std::uint32_t find_symbol(std::string_view name) const;

    common::Status add_relocation(std::uint32_t section_index,
                                  std::uint32_t offset,
                                  std::uint32_t symbol_index,
                                  std::uint16_t type);
    // 批量追加（大工程逐条 add_relocation 的调用/校验开销可观）；只做一次
    // 节下标检查与一遍紧凑校验，然后整块 insert。
    common::Status append_relocations(
        std::uint32_t section_index,
        const std::vector<CoffRelocation>& relocations);

    std::size_t section_count() const { return sections_.size(); }
    const CoffSection& section(std::uint32_t section_index) const;
    const std::vector<CoffSymbol>& symbols() const { return symbols_; }

    common::Result<std::vector<std::uint8_t>> serialize() const;

private:
    std::vector<CoffSection> sections_;
    std::vector<CoffSymbol> symbols_;
    // 符号名 → 首次出现下标（与 find_symbol 的线性语义一致）。大工程
    // 有数万外部命令符号，线性查找在每条重定位上都会退化成 O(n²)。
    std::unordered_map<std::string, std::uint32_t, CoffStringHash,
                       CoffStringEqual>
        symbol_index_;
};

}  // namespace ecxx::codegen
