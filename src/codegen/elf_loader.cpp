// ecxx — Linux 最小 ELF32 产物组装（LINUX-MIN）
//
// 模板来源与校验：src/codegen/templates/linux_elf_template.inc
// 仅 patch 3 个 u32 后追加 LinkImage；其他字节原样照抄 ECL loader。
#include "codegen/elf_loader.h"

#include "codegen/templates/linux_elf_template.inc"

#include <algorithm>
#include <cstring>

namespace ecxx::codegen {
namespace {

void store_u32(std::uint8_t* p, std::uint32_t value) noexcept {
    p[0] = static_cast<std::uint8_t>(value & 0xffu);
    p[1] = static_cast<std::uint8_t>((value >> 8) & 0xffu);
    p[2] = static_cast<std::uint8_t>((value >> 16) & 0xffu);
    p[3] = static_cast<std::uint8_t>((value >> 24) & 0xffu);
}

}  // namespace

std::span<const std::uint8_t> linux_elf_template() noexcept {
    return std::span<const std::uint8_t>(kLinuxElfTemplate,
                                         sizeof(kLinuxElfTemplate));
}

common::Result<LinuxElfInfo> assemble_linux_elf(
    std::span<const std::uint8_t> link_image, std::vector<std::uint8_t>& out) {
    if (link_image.empty()) {
        return common::Status::failure("Linux ELF: LinkImage 为空");
    }
    // 长度必须能用 u32 表示，且各段大小不得溢出。
    if (link_image.size() >
        static_cast<std::size_t>(0xffffffffu - kLinuxElfPh3SizeBase)) {
        return common::Status::failure("Linux ELF: LinkImage 过大");
    }
    const std::uint32_t image_size =
        static_cast<std::uint32_t>(link_image.size());

    LinuxElfInfo info;
    info.image_size = image_size;
    info.file_size = kLinuxElfTemplateSize + image_size;
    info.ph3_filesz = kLinuxElfPh3SizeBase + image_size;
    info.bss_size = kLinuxElfBssSizeBase + image_size;

    // 一次预留、单遍写出：模板 → 3 个 patch → 映像。
    out.clear();
    out.reserve(info.file_size);
    out.insert(out.end(), std::begin(kLinuxElfTemplate),
               std::end(kLinuxElfTemplate));
    store_u32(out.data() + kLinuxElfPh3FileszOffset, info.ph3_filesz);
    store_u32(out.data() + kLinuxElfPh3MemszOffset, info.ph3_filesz);
    store_u32(out.data() + kLinuxElfBssSizeOffset, info.bss_size);
    out.insert(out.end(), link_image.begin(), link_image.end());
    return info;
}

}  // namespace ecxx::codegen
