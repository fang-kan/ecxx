// ecxx — `--epk-dispatch` 运行期 EPK 加载/派发桩实现（G2/G3）
#include "codegen/epk_runtime.h"

#include "../../scripts/stub/epk_runtime_stub_inc.h"
#include "codegen/coff.h"
#include "codegen/method_codegen.h"
#include "common/file_io.h"
#include "libmeta/reader.h"

#include <span>
#include <string>
#include <vector>

namespace ecxx::codegen {
namespace {

void put_u32(std::vector<std::uint8_t>& data, std::size_t offset,
             std::uint32_t value) {
    data[offset] = static_cast<std::uint8_t>(value);
    data[offset + 1] = static_cast<std::uint8_t>(value >> 8);
    data[offset + 2] = static_cast<std::uint8_t>(value >> 16);
    data[offset + 3] = static_cast<std::uint8_t>(value >> 24);
}

}  // namespace

common::Result<std::string> compile_epk_runtime(std::string_view obj_path) {
    if (obj_path.empty()) {
        return common::Status::failure("EPK 运行期桩输出路径为空");
    }
    const std::span<const std::uint8_t> stub(
        detail::kEpkRuntimeStub, detail::kEpkRuntimeStubSize);
    if (auto status = common::write_all(obj_path, stub); !status.ok()) {
        return status;
    }
    return std::string(obj_path);
}

common::Result<std::string> compile_epk_krnln_table(
    std::string_view obj_path, bool debug_build) {
    if (obj_path.empty()) {
        return common::Status::failure("EPK krnln 命令表输出路径为空");
    }
    auto loaded = libmeta::load_library("krnln");
    if (!loaded.ok()) {
        return common::Status::failure(
            "EPK 运行期命令表: 读取 krnln 元数据失败: " +
            loaded.status().to_string());
    }
    const libmeta::LibraryInfo& info = *loaded.value();
    const std::size_t command_count = info.commands.size();
    if (command_count == 0) {
        return common::Status::failure(
            "EPK 运行期命令表: krnln 元数据没有命令表");
    }

    // 布局（同一 .rdata 节）：
    //   +0                 count × u32  命令入口（0 = 不可调用）
    //   +4*count           u32          命令表长度
    //   +4*count+4         u32          主版本
    //   +4*count+8         u32          次版本
    //   +4*count+12        char[]       GUID（NUL 结尾，小写十六进制）
    //   +4*count+12+len+1  u32          调试版标志（1=`--debug-build`）
    const std::size_t table_bytes = command_count * 4;
    const std::size_t count_offset = table_bytes;
    const std::size_t major_offset = table_bytes + 4;
    const std::size_t minor_offset = table_bytes + 8;
    const std::size_t guid_offset = table_bytes + 12;
    const std::size_t debug_offset = guid_offset + info.guid.size() + 1;
    const std::size_t debug_aligned = (debug_offset + 3) & ~std::size_t(3);
    std::vector<std::uint8_t> data(debug_aligned + 4, 0);
    put_u32(data, count_offset, static_cast<std::uint32_t>(command_count));
    put_u32(data, major_offset,
            static_cast<std::uint32_t>(info.major_version));
    put_u32(data, minor_offset,
            static_cast<std::uint32_t>(info.minor_version));
    for (std::size_t i = 0; i < info.guid.size(); ++i) {
        data[guid_offset + i] = static_cast<std::uint8_t>(info.guid[i]);
    }
    put_u32(data, debug_aligned, debug_build ? 1u : 0u);

    CoffWriter writer;
    const std::uint32_t section = writer.add_section(
        ".rdata", kCoffSectionRData, data);
    (void)writer.add_symbol("___ecxx_krnln_cmd_table",
                            static_cast<std::int32_t>(section), 0,
                            kCoffTypeNone, kCoffStorageExternal);
    (void)writer.add_symbol("___ecxx_krnln_cmd_count",
                            static_cast<std::int32_t>(section),
                            static_cast<std::uint32_t>(count_offset),
                            kCoffTypeNone, kCoffStorageExternal);
    (void)writer.add_symbol("___ecxx_krnln_major",
                            static_cast<std::int32_t>(section),
                            static_cast<std::uint32_t>(major_offset),
                            kCoffTypeNone, kCoffStorageExternal);
    (void)writer.add_symbol("___ecxx_krnln_minor",
                            static_cast<std::int32_t>(section),
                            static_cast<std::uint32_t>(minor_offset),
                            kCoffTypeNone, kCoffStorageExternal);
    (void)writer.add_symbol("___ecxx_krnln_guid",
                            static_cast<std::int32_t>(section),
                            static_cast<std::uint32_t>(guid_offset),
                            kCoffTypeNone, kCoffStorageExternal);
    (void)writer.add_symbol("___ecxx_epk_debug_build",
                            static_cast<std::int32_t>(section),
                            static_cast<std::uint32_t>(debug_aligned),
                            kCoffTypeNone, kCoffStorageExternal);

    writer.reserve_relocations(section, command_count);
    for (std::size_t i = 0; i < command_count; ++i) {
        auto symbol = krnln_static_command_symbol(
            info, static_cast<std::uint32_t>(i));
        if (!symbol.ok()) continue;  // 不可调用/无实现 → 表项 0
        // C39-3（方案 A）：`取对象类型` 表项替换为 EPK 上下文感知包装。
        // 按 egName 定位（当前 krnln 元数据为 651），不写死命令下标。
        // 包装内部显式引用静态 `_krnln_fnGetObjectType` 作为高字 ≤1 回退。
        std::string target_symbol = symbol.value();
        if (info.commands[i].eg_name == "GetObjectType") {
            target_symbol = "_ecxx_epk_get_object_type";
        }
        std::uint32_t target = writer.find_symbol(target_symbol);
        if (target == kCoffInvalidIndex) {
            target = writer.add_symbol(target_symbol, 0, 0, kCoffTypeNone,
                                       kCoffStorageExternal);
        }
        const std::uint32_t offset =
            static_cast<std::uint32_t>(i * 4);
        if (auto status = writer.add_relocation(
                section, offset, target, kCoffRelDir32);
            !status.ok()) {
            return status;
        }
    }

    auto bytes = writer.serialize();
    if (!bytes.ok()) return bytes.status();
    if (auto status = common::write_all(obj_path, bytes.value());
        !status.ok()) {
        return status;
    }
    return std::string(obj_path);
}

}  // namespace ecxx::codegen
