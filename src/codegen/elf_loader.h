// ecxx — Linux 最小 ELF32 产物组装（LINUX-MIN）
//
// ECL Linux 产物 = 固定 loader 模板 [0x0000, 0x1078) + 末尾原样追加
// LinkImage 映像。模板只随映像长度 L 变化 3 个 u32：
//   0x0a4 PH3.p_filesz = 0x794 + L
//   0x0a8 PH3.p_memsz  = 0x794 + L
//   0xfec .bss.sh_size = 0x66c + L
// 映像文件偏移恒 0x1078，vaddr 恒 0x0804a078；无对齐、无重定位。
//
// 依据：docs/reference/linux-elf-format.md（5/5 变体逐字节重建）。
// 本模块只做机械组装，不发射/修改任何机器码。
#pragma once

#include "common/result.h"

#include <cstdint>
#include <span>
#include <vector>

namespace ecxx::codegen {

// 固定 loader 模板长度/映像起始文件偏移。
inline constexpr std::uint32_t kLinuxElfTemplateSize = 0x1078;
// 映像在 ELF 中的文件偏移与虚拟地址。
inline constexpr std::uint32_t kLinuxElfImageOffset = 0x1078;
inline constexpr std::uint32_t kLinuxElfImageVaddr = 0x0804a078u;
// 参数化字段基值（见上）。
inline constexpr std::uint32_t kLinuxElfPh3SizeBase = 0x794;
inline constexpr std::uint32_t kLinuxElfBssSizeBase = 0x66c;
// 需要 patch 的文件偏移。
inline constexpr std::uint32_t kLinuxElfPh3FileszOffset = 0x0a4;
inline constexpr std::uint32_t kLinuxElfPh3MemszOffset = 0x0a8;
inline constexpr std::uint32_t kLinuxElfBssSizeOffset = 0x0fec;

struct LinuxElfInfo {
    std::uint32_t image_size = 0;   // L
    std::uint32_t file_size = 0;    // 0x1078 + L
    std::uint32_t ph3_filesz = 0;   // 0x794 + L
    std::uint32_t bss_size = 0;     // 0x66c + L
};

// 用内嵌模板 + LinkImage 组装 ELF32。成功时 out 为完整 ELF 字节。
common::Result<LinuxElfInfo> assemble_linux_elf(
    std::span<const std::uint8_t> link_image, std::vector<std::uint8_t>& out);

// 固定模板只读视图（自测校验用；长度 kLinuxElfTemplateSize）。
std::span<const std::uint8_t> linux_elf_template() noexcept;

}  // namespace ecxx::codegen
