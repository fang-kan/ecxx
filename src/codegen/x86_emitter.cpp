// ecxx — x86-32 指令发射器（W15）实现
#include "codegen/x86_emitter.h"

#include <algorithm>
#include <iomanip>
#include <sstream>
#include <string>
#include <utility>

// 指令文本只在记录开关开启时构造；关闭时连字符串表达式都不求值。
// 所有调用点都在 X86Emitter 成员函数内，可直接访问 record_text()。
#define ECXX_RECORD_INSTRUCTION(text_expr) \
    do {                                   \
        if (record_text()) begin_instruction((text_expr)); \
    } while (false)

namespace ecxx::codegen {
namespace {

std::string reg_name(Reg reg) {
    static const char* const kNames[] = {"eax", "ecx", "edx", "ebx",
                                         "esp", "ebp", "esi", "edi"};
    return kNames[static_cast<std::uint8_t>(reg) & 7u];
}

std::string reg8_name(Reg8 reg) {
    static const char* const kNames[] = {"al", "cl", "dl", "bl",
                                         "ah", "ch", "dh", "bh"};
    return kNames[static_cast<std::uint8_t>(reg) & 7u];
}

std::string reg16_name(Reg16 reg) {
    static const char* const kNames[] = {"ax", "cx", "dx", "bx",
                                         "sp", "bp", "si", "di"};
    return kNames[static_cast<std::uint8_t>(reg) & 7u];
}

std::string condition_name(Condition condition) {
    static const char* const kNames[] = {"o",  "no", "b",  "ae", "e",  "ne",
                                         "be", "a",  "s",  "ns", "p",  "np",
                                         "l",  "ge", "le", "g"};
    return kNames[static_cast<std::uint8_t>(condition) & 0x0Fu];
}

std::string imm_hex(std::uint32_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << value;
    return out.str();
}

std::string mem_text(const Mem& operand) {
    std::ostringstream out;
    out << '[';
    bool wrote = false;
    if (operand.has_base) {
        out << reg_name(operand.base);
        wrote = true;
    }
    if (operand.has_index) {
        if (wrote) out << '+';
        out << reg_name(operand.index) << '*'
            << static_cast<unsigned>(operand.scale);
        wrote = true;
    }
    if (!wrote) {
        out << "0x" << std::hex << static_cast<std::uint32_t>(operand.disp);
    } else if (operand.disp != 0) {
        const std::int64_t disp = operand.disp;
        if (disp < 0) {
            out << "-0x"
                << std::hex
                << static_cast<std::uint32_t>(-disp);
        } else {
            out << "+0x" << std::hex << static_cast<std::uint32_t>(disp);
        }
    }
    out << ']';
    return out.str();
}

std::string hex_byte(std::uint8_t value) {
    static const char kDigits[] = "0123456789ABCDEF";
    std::string text(2, '0');
    text[0] = kDigits[(value >> 4) & 0x0Fu];
    text[1] = kDigits[value & 0x0Fu];
    return text;
}

bool fits_int8(std::int32_t value) { return value >= -128 && value <= 127; }

std::uint8_t scale_bits(std::uint8_t scale) {
    switch (scale) {
        case 1: return 0;
        case 2: return 1;
        case 4: return 2;
        case 8: return 3;
        default: return 0;  // 非法 scale 退化为 1；调用方保证 1/2/4/8。
    }
}

}  // namespace

Mem mem(Reg base) {
    Mem operand;
    operand.has_base = true;
    operand.base = base;
    return operand;
}

Mem mem(Reg base, std::int32_t disp) {
    Mem operand;
    operand.has_base = true;
    operand.base = base;
    operand.disp = disp;
    return operand;
}

Mem mem(Reg base, Reg index, std::uint8_t scale, std::int32_t disp) {
    Mem operand;
    operand.has_base = true;
    operand.base = base;
    operand.has_index = true;
    operand.index = index;
    operand.scale = scale;
    operand.disp = disp;
    return operand;
}

Mem mem_abs(std::uint32_t address) {
    Mem operand;
    operand.disp = static_cast<std::int32_t>(address);
    return operand;
}

// ---------- 输出 ----------

std::vector<std::uint8_t> X86Emitter::take() {
    std::vector<std::uint8_t> result = std::move(bytes_);
    bytes_.clear();
    marks_.clear();
    label_offsets_.clear();
    pending_rel32_.clear();
    return result;
}

void X86Emitter::clear() {
    bytes_.clear();
    marks_.clear();
    label_offsets_.clear();
    pending_rel32_.clear();
}

std::string X86Emitter::dump() const {
    std::ostringstream out;
    for (std::size_t i = 0; i < marks_.size(); ++i) {
        const std::size_t start = marks_[i].offset;
        const std::size_t end =
            (i + 1 < marks_.size()) ? marks_[i + 1].offset : bytes_.size();
        out << std::hex << std::setw(8) << std::setfill('0') << start
            << "  ";
        std::size_t column = 0;
        for (std::size_t j = start; j < end && j < bytes_.size(); ++j) {
            out << hex_byte(bytes_[j]) << ' ';
            column += 3;
        }
        while (column < 24) {
            out << ' ';
            ++column;
        }
        out << marks_[i].text << '\n';
    }
    return out.str();
}

// ---------- 底层字节 ----------

void X86Emitter::emit_raw_bytes(std::span<const std::uint8_t> bytes) {
    if (bytes.empty()) return;
    std::string text = "db ";
    const std::size_t shown = std::min<std::size_t>(bytes.size(), 16);
    for (std::size_t i = 0; i < shown; ++i) {
        if (i != 0) text += ' ';
        text += hex_byte(bytes[i]);
    }
    if (bytes.size() > shown) text += " ...";
    ECXX_RECORD_INSTRUCTION(std::move(text));
    bytes_.insert(bytes_.end(), bytes.begin(), bytes.end());
}

void X86Emitter::emit_u8(std::uint8_t value) { bytes_.push_back(value); }

void X86Emitter::emit_u16(std::uint16_t value) {
    bytes_.push_back(static_cast<std::uint8_t>(value & 0xFFu));
    bytes_.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFFu));
}

void X86Emitter::emit_u32(std::uint32_t value) {
    bytes_.push_back(static_cast<std::uint8_t>(value & 0xFFu));
    bytes_.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFFu));
    bytes_.push_back(static_cast<std::uint8_t>((value >> 16) & 0xFFu));
    bytes_.push_back(static_cast<std::uint8_t>((value >> 24) & 0xFFu));
}

void X86Emitter::write_u32_at(std::size_t offset, std::uint32_t value) {
    if (offset + 4 > bytes_.size()) return;
    bytes_[offset] = static_cast<std::uint8_t>(value & 0xFFu);
    bytes_[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
    bytes_[offset + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFFu);
    bytes_[offset + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFFu);
}

void X86Emitter::begin_instruction(std::string text) {
    marks_.push_back(Mark{bytes_.size(), std::move(text)});
}

void X86Emitter::emit_modrm_reg(std::uint8_t reg_field,
                                std::uint8_t rm_field) {
    emit_u8(static_cast<std::uint8_t>(0xC0u | ((reg_field & 7u) << 3) |
                                      (rm_field & 7u)));
}

// ModRM / SIB / disp 编码。
//   - 无 base/index：mod=00 rm=101 + disp32（绝对地址）
//   - 有 index 或 base=esp：带 SIB；无 base 时 SIB base=101 + disp32
//   - 仅 base：mod=00/01/10；base=ebp 且 disp=0 必须用 mod=01 disp8=0
void X86Emitter::emit_modrm_mem(std::uint8_t reg_field,
                                const Mem& operand) {
    const bool has_base = operand.has_base;
    const bool index_ok = operand.has_index && operand.index != Reg::esp;
    const bool need_sib =
        index_ok || (has_base && operand.base == Reg::esp) || !has_base;

    if (!has_base && !index_ok) {
        emit_u8(static_cast<std::uint8_t>(((reg_field & 7u) << 3) | 5u));
        emit_u32(static_cast<std::uint32_t>(operand.disp));
        return;
    }

    std::uint8_t mod = 0;
    if (has_base) {
        if (operand.disp == 0 && operand.base != Reg::ebp) {
            mod = 0;
        } else if (fits_int8(operand.disp)) {
            mod = 1;
        } else {
            mod = 2;
        }
    }

    const std::uint8_t rm = need_sib ? 4u : static_cast<std::uint8_t>(
                                                 operand.base);
    emit_u8(static_cast<std::uint8_t>((mod << 6) | ((reg_field & 7u) << 3) |
                                      rm));

    if (need_sib) {
        const std::uint8_t index_field =
            index_ok ? static_cast<std::uint8_t>(operand.index) : 4u;
        const std::uint8_t base_field =
            has_base ? static_cast<std::uint8_t>(operand.base) : 5u;
        emit_u8(static_cast<std::uint8_t>(
            (scale_bits(operand.scale) << 6) | (index_field << 3) |
            base_field));
    }

    if (mod == 1) {
        emit_u8(static_cast<std::uint8_t>(static_cast<std::int8_t>(
            operand.disp)));
    } else if (mod == 2 || !has_base) {
        emit_u32(static_cast<std::uint32_t>(operand.disp));
    }
}

void X86Emitter::emit_r32_imm_group(std::uint8_t group, Reg dst,
                                    std::uint32_t imm) {
    if (fits_int8(static_cast<std::int32_t>(imm))) {
        emit_u8(0x83);
        emit_modrm_reg(group, static_cast<std::uint8_t>(dst));
        emit_u8(static_cast<std::uint8_t>(imm));
    } else {
        emit_u8(0x81);
        emit_modrm_reg(group, static_cast<std::uint8_t>(dst));
        emit_u32(imm);
    }
}

void X86Emitter::emit_mem_imm_group(std::uint8_t group, const Mem& dst,
                                    std::uint32_t imm) {
    if (fits_int8(static_cast<std::int32_t>(imm))) {
        emit_u8(0x83);
        emit_modrm_mem(group, dst);
        emit_u8(static_cast<std::uint8_t>(imm));
    } else {
        emit_u8(0x81);
        emit_modrm_mem(group, dst);
        emit_u32(imm);
    }
}

void X86Emitter::emit_alu_r32_r32(std::uint8_t opcode_rm_reg, Reg dst,
                                  Reg src) {
    emit_u8(opcode_rm_reg);
    emit_modrm_reg(static_cast<std::uint8_t>(src),
                   static_cast<std::uint8_t>(dst));
}

void X86Emitter::emit_alu_r32_mem(std::uint8_t opcode_reg_rm, Reg dst,
                                  const Mem& src) {
    emit_u8(opcode_reg_rm);
    emit_modrm_mem(static_cast<std::uint8_t>(dst), src);
}

void X86Emitter::emit_alu_mem_r32(std::uint8_t opcode_rm_reg,
                                  const Mem& dst, Reg src) {
    emit_u8(opcode_rm_reg);
    emit_modrm_mem(static_cast<std::uint8_t>(src), dst);
}

void X86Emitter::emit_unary_r32(std::uint8_t group, Reg dst) {
    emit_u8(0xFF);
    emit_modrm_reg(group, static_cast<std::uint8_t>(dst));
}

void X86Emitter::emit_unary_mem(std::uint8_t group, const Mem& dst) {
    emit_u8(0xFF);
    emit_modrm_mem(group, dst);
}

// ---------- 标签 ----------

LabelId X86Emitter::create_label() {
    label_offsets_.push_back(-1);
    return static_cast<LabelId>(label_offsets_.size() - 1);
}

void X86Emitter::bind_label(LabelId id) {
    if (id >= label_offsets_.size()) return;
    label_offsets_[id] = static_cast<std::int64_t>(bytes_.size());
    if (pending_rel32_.empty()) return;
    // 单遍回填并压缩：原先先扫描回填、再 remove_if 扫描删除，标签密集的
    // 方法里是 O(标签数 × 未决跳转数) 的两倍扫描。
    std::size_t kept = 0;
    for (std::size_t i = 0; i < pending_rel32_.size(); ++i) {
        const PendingRel32 pending = pending_rel32_[i];
        if (pending.label == id) {
            resolve_rel32(pending.disp_offset, label_offsets_[id],
                          pending.addend);
        } else {
            pending_rel32_[kept++] = pending;
        }
    }
    pending_rel32_.resize(kept);
}

bool X86Emitter::label_bound(LabelId id) const {
    return id < label_offsets_.size() && label_offsets_[id] >= 0;
}

std::int64_t X86Emitter::label_offset(LabelId id) const {
    if (id >= label_offsets_.size()) return -1;
    return label_offsets_[id];
}

std::size_t X86Emitter::unbound_label_count() const {
    return static_cast<std::size_t>(std::count_if(
        label_offsets_.begin(), label_offsets_.end(),
        [](std::int64_t offset) { return offset < 0; }));
}

void X86Emitter::resolve_rel32(std::size_t disp_offset, std::int64_t target,
                               std::int32_t addend) {
    const std::int64_t next = static_cast<std::int64_t>(disp_offset) + 4;
    const std::int64_t rel = target - next + addend;
    write_u32_at(disp_offset,
                 static_cast<std::uint32_t>(static_cast<std::int32_t>(rel)));
}

void X86Emitter::patch_rel32(std::size_t disp_offset, LabelId id,
                             std::int32_t addend) {
    if (disp_offset + 4 > bytes_.size()) return;
    if (id >= label_offsets_.size()) return;
    if (label_offsets_[id] >= 0) {
        resolve_rel32(disp_offset, label_offsets_[id], addend);
    } else {
        pending_rel32_.push_back(PendingRel32{disp_offset, id, addend});
    }
}

void X86Emitter::patch_u32(std::size_t offset, std::uint32_t value) {
    write_u32_at(offset, value);
}

void X86Emitter::jmp_label(LabelId id) {
    ECXX_RECORD_INSTRUCTION("jmp .L" + std::to_string(id));
    emit_u8(0xE9);
    const std::size_t disp_offset = bytes_.size();
    emit_u32(0);
    patch_rel32(disp_offset, id);
}

void X86Emitter::jcc_label(Condition condition, LabelId id) {
    ECXX_RECORD_INSTRUCTION("j" + condition_name(condition) + " .L" +
                      std::to_string(id));
    emit_u8(0x0F);
    emit_u8(static_cast<std::uint8_t>(
        0x80u | (static_cast<std::uint8_t>(condition) & 0x0Fu)));
    const std::size_t disp_offset = bytes_.size();
    emit_u32(0);
    patch_rel32(disp_offset, id);
}

void X86Emitter::call_label(LabelId id) {
    ECXX_RECORD_INSTRUCTION("call .L" + std::to_string(id));
    emit_u8(0xE8);
    const std::size_t disp_offset = bytes_.size();
    emit_u32(0);
    patch_rel32(disp_offset, id);
}

// ---------- mov / lea ----------

void X86Emitter::mov_r32_imm32(Reg dst, std::uint32_t imm) {
    ECXX_RECORD_INSTRUCTION("mov " + reg_name(dst) + ", " + imm_hex(imm));
    emit_u8(static_cast<std::uint8_t>(
        0xB8u + (static_cast<std::uint8_t>(dst) & 7u)));
    emit_u32(imm);
}

void X86Emitter::mov_r32_r32(Reg dst, Reg src) {
    ECXX_RECORD_INSTRUCTION("mov " + reg_name(dst) + ", " + reg_name(src));
    emit_u8(0x8B);
    emit_modrm_reg(static_cast<std::uint8_t>(dst),
                   static_cast<std::uint8_t>(src));
}

void X86Emitter::mov_r32_mem(Reg dst, const Mem& src) {
    ECXX_RECORD_INSTRUCTION("mov " + reg_name(dst) + ", " + mem_text(src));
    emit_u8(0x8B);
    emit_modrm_mem(static_cast<std::uint8_t>(dst), src);
}

void X86Emitter::mov_mem_r32(const Mem& dst, Reg src) {
    ECXX_RECORD_INSTRUCTION("mov " + mem_text(dst) + ", " + reg_name(src));
    emit_u8(0x89);
    emit_modrm_mem(static_cast<std::uint8_t>(src), dst);
}

void X86Emitter::mov_mem_imm32(const Mem& dst, std::uint32_t imm) {
    ECXX_RECORD_INSTRUCTION("mov dword " + mem_text(dst) + ", " + imm_hex(imm));
    emit_u8(0xC7);
    emit_modrm_mem(0, dst);
    emit_u32(imm);
}

void X86Emitter::mov_m8_r8(const Mem& dst, Reg8 src) {
    ECXX_RECORD_INSTRUCTION("mov byte " + mem_text(dst) + ", " +
                      reg8_name(src));
    emit_u8(0x88);
    emit_modrm_mem(static_cast<std::uint8_t>(src) & 7u, dst);
}

void X86Emitter::mov_m8_imm8(const Mem& dst, std::uint8_t imm) {
    ECXX_RECORD_INSTRUCTION("mov byte " + mem_text(dst) + ", " +
                      std::to_string(imm));
    emit_u8(0xC6);
    emit_modrm_mem(0, dst);
    emit_u8(imm);
}

void X86Emitter::mov_m16_r16(const Mem& dst, Reg16 src) {
    ECXX_RECORD_INSTRUCTION("mov word " + mem_text(dst) + ", " +
                      reg16_name(src));
    emit_u8(0x66);
    emit_u8(0x89);
    emit_modrm_mem(static_cast<std::uint8_t>(src), dst);
}

void X86Emitter::mov_r32_imm64(Reg dst_lo, Reg dst_hi, std::uint64_t imm) {
    mov_r32_imm32(dst_lo, static_cast<std::uint32_t>(imm & 0xFFFFFFFFull));
    mov_r32_imm32(dst_hi, static_cast<std::uint32_t>(imm >> 32));
}

void X86Emitter::lea_r32_mem(Reg dst, const Mem& src) {
    ECXX_RECORD_INSTRUCTION("lea " + reg_name(dst) + ", " + mem_text(src));
    emit_u8(0x8D);
    emit_modrm_mem(static_cast<std::uint8_t>(dst), src);
}

// ---------- 算术 / 逻辑 ----------

void X86Emitter::add_r32_r32(Reg dst, Reg src) {
    ECXX_RECORD_INSTRUCTION("add " + reg_name(dst) + ", " + reg_name(src));
    emit_alu_r32_r32(0x01, dst, src);
}

void X86Emitter::add_r32_mem(Reg dst, const Mem& src) {
    ECXX_RECORD_INSTRUCTION("add " + reg_name(dst) + ", " + mem_text(src));
    emit_alu_r32_mem(0x03, dst, src);
}

void X86Emitter::add_r32_imm32(Reg dst, std::uint32_t imm) {
    ECXX_RECORD_INSTRUCTION("add " + reg_name(dst) + ", " + imm_hex(imm));
    emit_r32_imm_group(0, dst, imm);
}

void X86Emitter::adc_r32_imm32(Reg dst, std::uint32_t imm) {
    ECXX_RECORD_INSTRUCTION("adc " + reg_name(dst) + ", " + imm_hex(imm));
    emit_r32_imm_group(2, dst, imm);
}

void X86Emitter::sbb_r32_imm32(Reg dst, std::uint32_t imm) {
    ECXX_RECORD_INSTRUCTION("sbb " + reg_name(dst) + ", " + imm_hex(imm));
    emit_r32_imm_group(3, dst, imm);
}

void X86Emitter::add_mem_imm32(const Mem& dst, std::uint32_t imm) {
    ECXX_RECORD_INSTRUCTION("add dword " + mem_text(dst) + ", " + imm_hex(imm));
    emit_mem_imm_group(0, dst, imm);
}

void X86Emitter::sub_r32_r32(Reg dst, Reg src) {
    ECXX_RECORD_INSTRUCTION("sub " + reg_name(dst) + ", " + reg_name(src));
    emit_alu_r32_r32(0x29, dst, src);
}

void X86Emitter::sub_r32_mem(Reg dst, const Mem& src) {
    ECXX_RECORD_INSTRUCTION("sub " + reg_name(dst) + ", " + mem_text(src));
    emit_alu_r32_mem(0x2B, dst, src);
}

void X86Emitter::sub_r32_imm32(Reg dst, std::uint32_t imm) {
    ECXX_RECORD_INSTRUCTION("sub " + reg_name(dst) + ", " + imm_hex(imm));
    emit_r32_imm_group(5, dst, imm);
}

void X86Emitter::sub_mem_imm32(const Mem& dst, std::uint32_t imm) {
    ECXX_RECORD_INSTRUCTION("sub dword " + mem_text(dst) + ", " + imm_hex(imm));
    emit_mem_imm_group(5, dst, imm);
}

void X86Emitter::and_r32_r32(Reg dst, Reg src) {
    ECXX_RECORD_INSTRUCTION("and " + reg_name(dst) + ", " + reg_name(src));
    emit_alu_r32_r32(0x21, dst, src);
}

void X86Emitter::and_mem_r32(const Mem& dst, Reg src) {
    ECXX_RECORD_INSTRUCTION("and " + mem_text(dst) + ", " + reg_name(src));
    emit_alu_mem_r32(0x21, dst, src);
}

void X86Emitter::and_r32_imm32(Reg dst, std::uint32_t imm) {
    ECXX_RECORD_INSTRUCTION("and " + reg_name(dst) + ", " + imm_hex(imm));
    emit_r32_imm_group(4, dst, imm);
}

void X86Emitter::or_r32_r32(Reg dst, Reg src) {
    ECXX_RECORD_INSTRUCTION("or " + reg_name(dst) + ", " + reg_name(src));
    emit_alu_r32_r32(0x09, dst, src);
}

void X86Emitter::or_mem_r32(const Mem& dst, Reg src) {
    ECXX_RECORD_INSTRUCTION("or " + mem_text(dst) + ", " + reg_name(src));
    emit_alu_mem_r32(0x09, dst, src);
}

void X86Emitter::or_r32_imm32(Reg dst, std::uint32_t imm) {
    ECXX_RECORD_INSTRUCTION("or " + reg_name(dst) + ", " + imm_hex(imm));
    emit_r32_imm_group(1, dst, imm);
}

void X86Emitter::xor_r32_r32(Reg dst, Reg src) {
    ECXX_RECORD_INSTRUCTION("xor " + reg_name(dst) + ", " + reg_name(src));
    emit_alu_r32_r32(0x31, dst, src);
}

void X86Emitter::xor_mem_r32(const Mem& dst, Reg src) {
    ECXX_RECORD_INSTRUCTION("xor " + mem_text(dst) + ", " + reg_name(src));
    emit_alu_mem_r32(0x31, dst, src);
}

void X86Emitter::xor_r32_imm32(Reg dst, std::uint32_t imm) {
    ECXX_RECORD_INSTRUCTION("xor " + reg_name(dst) + ", " + imm_hex(imm));
    emit_r32_imm_group(6, dst, imm);
}

void X86Emitter::cmp_r32_r32(Reg lhs, Reg rhs) {
    ECXX_RECORD_INSTRUCTION("cmp " + reg_name(lhs) + ", " + reg_name(rhs));
    emit_alu_r32_r32(0x39, lhs, rhs);
}

void X86Emitter::cmp_r32_mem(Reg lhs, const Mem& rhs) {
    ECXX_RECORD_INSTRUCTION("cmp " + reg_name(lhs) + ", " + mem_text(rhs));
    emit_alu_r32_mem(0x3B, lhs, rhs);
}

void X86Emitter::cmp_mem_r32(const Mem& lhs, Reg rhs) {
    ECXX_RECORD_INSTRUCTION("cmp " + mem_text(lhs) + ", " + reg_name(rhs));
    emit_alu_mem_r32(0x39, lhs, rhs);
}

void X86Emitter::cmp_r32_imm32(Reg lhs, std::uint32_t imm) {
    ECXX_RECORD_INSTRUCTION("cmp " + reg_name(lhs) + ", " + imm_hex(imm));
    emit_r32_imm_group(7, lhs, imm);
}

void X86Emitter::cmp_mem_imm32(const Mem& lhs, std::uint32_t imm) {
    ECXX_RECORD_INSTRUCTION("cmp dword " + mem_text(lhs) + ", " + imm_hex(imm));
    emit_mem_imm_group(7, lhs, imm);
}

void X86Emitter::test_r32_r32(Reg lhs, Reg rhs) {
    ECXX_RECORD_INSTRUCTION("test " + reg_name(lhs) + ", " + reg_name(rhs));
    emit_u8(0x85);
    emit_modrm_reg(static_cast<std::uint8_t>(rhs),
                   static_cast<std::uint8_t>(lhs));
}

void X86Emitter::test_r32_imm32(Reg lhs, std::uint32_t imm) {
    ECXX_RECORD_INSTRUCTION("test " + reg_name(lhs) + ", " + imm_hex(imm));
    emit_u8(0xF7);
    emit_modrm_reg(0, static_cast<std::uint8_t>(lhs));
    emit_u32(imm);
}

void X86Emitter::test_mem_imm32(const Mem& lhs, std::uint32_t imm) {
    ECXX_RECORD_INSTRUCTION("test dword " + mem_text(lhs) + ", " + imm_hex(imm));
    emit_u8(0xF7);
    emit_modrm_mem(0, lhs);
    emit_u32(imm);
}

void X86Emitter::inc_r32(Reg dst) {
    ECXX_RECORD_INSTRUCTION("inc " + reg_name(dst));
    emit_unary_r32(0, dst);
}

void X86Emitter::inc_mem(const Mem& dst) {
    ECXX_RECORD_INSTRUCTION("inc dword " + mem_text(dst));
    emit_unary_mem(0, dst);
}

void X86Emitter::dec_r32(Reg dst) {
    ECXX_RECORD_INSTRUCTION("dec " + reg_name(dst));
    emit_unary_r32(1, dst);
}

void X86Emitter::dec_mem(const Mem& dst) {
    ECXX_RECORD_INSTRUCTION("dec dword " + mem_text(dst));
    emit_unary_mem(1, dst);
}

void X86Emitter::neg_r32(Reg dst) {
    ECXX_RECORD_INSTRUCTION("neg " + reg_name(dst));
    emit_u8(0xF7);
    emit_modrm_reg(3, static_cast<std::uint8_t>(dst));
}

void X86Emitter::neg_mem(const Mem& dst) {
    ECXX_RECORD_INSTRUCTION("neg dword " + mem_text(dst));
    emit_u8(0xF7);
    emit_modrm_mem(3, dst);
}

void X86Emitter::not_mem(const Mem& dst) {
    ECXX_RECORD_INSTRUCTION("not dword " + mem_text(dst));
    emit_u8(0xF7);
    emit_modrm_mem(2, dst);
}

// ---------- 乘除 ----------

void X86Emitter::imul_r32_r32(Reg dst, Reg src) {
    ECXX_RECORD_INSTRUCTION("imul " + reg_name(dst) + ", " + reg_name(src));
    emit_u8(0x0F);
    emit_u8(0xAF);
    emit_modrm_reg(static_cast<std::uint8_t>(dst),
                   static_cast<std::uint8_t>(src));
}

void X86Emitter::imul_r32_mem(Reg dst, const Mem& src) {
    ECXX_RECORD_INSTRUCTION("imul " + reg_name(dst) + ", " + mem_text(src));
    emit_u8(0x0F);
    emit_u8(0xAF);
    emit_modrm_mem(static_cast<std::uint8_t>(dst), src);
}

void X86Emitter::imul_r32_r32_imm32(Reg dst, Reg src, std::uint32_t imm) {
    ECXX_RECORD_INSTRUCTION("imul " + reg_name(dst) + ", " + reg_name(src) + ", " +
                      imm_hex(imm));
    emit_u8(0x69);
    emit_modrm_reg(static_cast<std::uint8_t>(dst),
                   static_cast<std::uint8_t>(src));
    emit_u32(imm);
}

void X86Emitter::idiv_r32(Reg divisor) {
    ECXX_RECORD_INSTRUCTION("idiv " + reg_name(divisor));
    emit_u8(0xF7);
    emit_modrm_reg(7, static_cast<std::uint8_t>(divisor));
}

void X86Emitter::idiv_mem(const Mem& divisor) {
    ECXX_RECORD_INSTRUCTION("idiv dword " + mem_text(divisor));
    emit_u8(0xF7);
    emit_modrm_mem(7, divisor);
}

void X86Emitter::div_mem(const Mem& divisor) {
    ECXX_RECORD_INSTRUCTION("div dword " + mem_text(divisor));
    emit_u8(0xF7);
    emit_modrm_mem(6, divisor);
}

void X86Emitter::cdq() {
    ECXX_RECORD_INSTRUCTION("cdq");
    emit_u8(0x99);
}

// ---------- 移位 ----------

void X86Emitter::shl_r32_imm8(Reg dst, std::uint8_t count) {
    ECXX_RECORD_INSTRUCTION("shl " + reg_name(dst) + ", " +
                      std::to_string(static_cast<unsigned>(count)));
    emit_u8(0xC1);
    emit_modrm_reg(4, static_cast<std::uint8_t>(dst));
    emit_u8(count);
}

void X86Emitter::sar_r32_imm8(Reg dst, std::uint8_t count) {
    ECXX_RECORD_INSTRUCTION("sar " + reg_name(dst) + ", " +
                      std::to_string(static_cast<unsigned>(count)));
    emit_u8(0xC1);
    emit_modrm_reg(7, static_cast<std::uint8_t>(dst));
    emit_u8(count);
}

void X86Emitter::sar_mem_imm8(const Mem& dst, std::uint8_t count) {
    ECXX_RECORD_INSTRUCTION("sar dword " + mem_text(dst) + ", " +
                      std::to_string(static_cast<unsigned>(count)));
    emit_u8(0xC1);
    emit_modrm_mem(7, dst);
    emit_u8(count);
}

void X86Emitter::shl_mem_cl(const Mem& dst) {
    ECXX_RECORD_INSTRUCTION("shl dword " + mem_text(dst) + ", cl");
    emit_u8(0xD3);
    emit_modrm_mem(4, dst);
}

void X86Emitter::shr_r32_cl(Reg dst) {
    ECXX_RECORD_INSTRUCTION("shr " + reg_name(dst) + ", cl");
    emit_u8(0xD3);
    emit_modrm_reg(5, static_cast<std::uint8_t>(dst));
}

void X86Emitter::shr_mem_cl(const Mem& dst) {
    ECXX_RECORD_INSTRUCTION("shr dword " + mem_text(dst) + ", cl");
    emit_u8(0xD3);
    emit_modrm_mem(5, dst);
}

void X86Emitter::sar_mem_cl(const Mem& dst) {
    ECXX_RECORD_INSTRUCTION("sar dword " + mem_text(dst) + ", cl");
    emit_u8(0xD3);
    emit_modrm_mem(7, dst);
}

// ---------- 栈 ----------

void X86Emitter::push_r32(Reg src) {
    ECXX_RECORD_INSTRUCTION("push " + reg_name(src));
    emit_u8(static_cast<std::uint8_t>(
        0x50u + (static_cast<std::uint8_t>(src) & 7u)));
}

void X86Emitter::push_mem(const Mem& src) {
    ECXX_RECORD_INSTRUCTION("push dword " + mem_text(src));
    emit_unary_mem(6, src);
}

void X86Emitter::push_imm32(std::uint32_t imm) {
    ECXX_RECORD_INSTRUCTION("push " + imm_hex(imm));
    emit_u8(0x68);
    emit_u32(imm);
}

void X86Emitter::push_imm8(std::uint8_t imm) {
    ECXX_RECORD_INSTRUCTION("push " +
                      std::to_string(static_cast<std::int8_t>(imm)));
    emit_u8(0x6A);
    emit_u8(imm);
}

void X86Emitter::pop_r32(Reg dst) {
    ECXX_RECORD_INSTRUCTION("pop " + reg_name(dst));
    emit_u8(static_cast<std::uint8_t>(
        0x58u + (static_cast<std::uint8_t>(dst) & 7u)));
}

// ---------- 调用 / 跳转 / 返回 ----------

void X86Emitter::call_rel32(std::int32_t displacement) {
    ECXX_RECORD_INSTRUCTION("call " + imm_hex(static_cast<std::uint32_t>(
                                      displacement)));
    emit_u8(0xE8);
    emit_u32(static_cast<std::uint32_t>(displacement));
}

void X86Emitter::call_r32(Reg target) {
    ECXX_RECORD_INSTRUCTION("call " + reg_name(target));
    emit_u8(0xFF);
    emit_modrm_reg(2, static_cast<std::uint8_t>(target));
}

void X86Emitter::call_mem(const Mem& target) {
    ECXX_RECORD_INSTRUCTION("call dword " + mem_text(target));
    emit_u8(0xFF);
    emit_modrm_mem(2, target);
}

void X86Emitter::jmp_rel32(std::int32_t displacement) {
    ECXX_RECORD_INSTRUCTION("jmp " + imm_hex(static_cast<std::uint32_t>(
                                     displacement)));
    emit_u8(0xE9);
    emit_u32(static_cast<std::uint32_t>(displacement));
}

void X86Emitter::jmp_r32(Reg target) {
    ECXX_RECORD_INSTRUCTION("jmp " + reg_name(target));
    emit_u8(0xFF);
    emit_modrm_reg(4, static_cast<std::uint8_t>(target));
}

void X86Emitter::jmp_mem(const Mem& target) {
    ECXX_RECORD_INSTRUCTION("jmp dword " + mem_text(target));
    emit_u8(0xFF);
    emit_modrm_mem(4, target);
}

void X86Emitter::jcc_rel32(Condition condition, std::int32_t displacement) {
    ECXX_RECORD_INSTRUCTION("j" + condition_name(condition) + " " +
                      imm_hex(static_cast<std::uint32_t>(displacement)));
    emit_u8(0x0F);
    emit_u8(static_cast<std::uint8_t>(
        0x80u | (static_cast<std::uint8_t>(condition) & 0x0Fu)));
    emit_u32(static_cast<std::uint32_t>(displacement));
}

void X86Emitter::ret() {
    ECXX_RECORD_INSTRUCTION("ret");
    emit_u8(0xC3);
}

void X86Emitter::ret_imm16(std::uint16_t bytes_to_pop) {
    ECXX_RECORD_INSTRUCTION("ret " +
                      std::to_string(static_cast<unsigned>(bytes_to_pop)));
    emit_u8(0xC2);
    emit_u16(bytes_to_pop);
}

// ---------- 扩展传送 ----------

void X86Emitter::movzx_r32_r8(Reg dst, Reg8 src) {
    ECXX_RECORD_INSTRUCTION("movzx " + reg_name(dst) + ", " + reg8_name(src));
    emit_u8(0x0F);
    emit_u8(0xB6);
    emit_modrm_reg(static_cast<std::uint8_t>(dst),
                   static_cast<std::uint8_t>(src));
}

void X86Emitter::movzx_r32_m8(Reg dst, const Mem& src) {
    ECXX_RECORD_INSTRUCTION("movzx " + reg_name(dst) + ", byte " + mem_text(src));
    emit_u8(0x0F);
    emit_u8(0xB6);
    emit_modrm_mem(static_cast<std::uint8_t>(dst), src);
}

void X86Emitter::movzx_r32_r16(Reg dst, Reg16 src) {
    ECXX_RECORD_INSTRUCTION("movzx " + reg_name(dst) + ", " + reg16_name(src));
    emit_u8(0x0F);
    emit_u8(0xB7);
    emit_modrm_reg(static_cast<std::uint8_t>(dst),
                   static_cast<std::uint8_t>(src));
}

void X86Emitter::movzx_r32_m16(Reg dst, const Mem& src) {
    ECXX_RECORD_INSTRUCTION("movzx " + reg_name(dst) + ", word " + mem_text(src));
    emit_u8(0x0F);
    emit_u8(0xB7);
    emit_modrm_mem(static_cast<std::uint8_t>(dst), src);
}

void X86Emitter::movsx_r32_r8(Reg dst, Reg8 src) {
    ECXX_RECORD_INSTRUCTION("movsx " + reg_name(dst) + ", " + reg8_name(src));
    emit_u8(0x0F);
    emit_u8(0xBE);
    emit_modrm_reg(static_cast<std::uint8_t>(dst),
                   static_cast<std::uint8_t>(src));
}

void X86Emitter::movsx_r32_r16(Reg dst, Reg16 src) {
    ECXX_RECORD_INSTRUCTION("movsx " + reg_name(dst) + ", " + reg16_name(src));
    emit_u8(0x0F);
    emit_u8(0xBF);
    emit_modrm_reg(static_cast<std::uint8_t>(dst),
                   static_cast<std::uint8_t>(src));
}

void X86Emitter::movsx_r32_m16(Reg dst, const Mem& src) {
    ECXX_RECORD_INSTRUCTION("movsx " + reg_name(dst) + ", word " + mem_text(src));
    emit_u8(0x0F);
    emit_u8(0xBF);
    emit_modrm_mem(static_cast<std::uint8_t>(dst), src);
}

// ---------- x87 ----------

void X86Emitter::fld_mem32(const Mem& src) {
    ECXX_RECORD_INSTRUCTION("fld dword " + mem_text(src));
    emit_u8(0xD9);
    emit_modrm_mem(0, src);
}

void X86Emitter::fld_mem64(const Mem& src) {
    ECXX_RECORD_INSTRUCTION("fld qword " + mem_text(src));
    emit_u8(0xDD);
    emit_modrm_mem(0, src);
}

void X86Emitter::fstp_mem32(const Mem& dst) {
    ECXX_RECORD_INSTRUCTION("fstp dword " + mem_text(dst));
    emit_u8(0xD9);
    emit_modrm_mem(3, dst);
}

void X86Emitter::fstp_mem64(const Mem& dst) {
    ECXX_RECORD_INSTRUCTION("fstp qword " + mem_text(dst));
    emit_u8(0xDD);
    emit_modrm_mem(3, dst);
}

void X86Emitter::fild_mem32(const Mem& src) {
    ECXX_RECORD_INSTRUCTION("fild dword " + mem_text(src));
    emit_u8(0xDB);
    emit_modrm_mem(0, src);
}

void X86Emitter::fild_mem64(const Mem& src) {
    ECXX_RECORD_INSTRUCTION("fild qword " + mem_text(src));
    emit_u8(0xDF);
    emit_modrm_mem(5, src);
}

void X86Emitter::fistp_mem64(const Mem& dst) {
    ECXX_RECORD_INSTRUCTION("fistp qword " + mem_text(dst));
    emit_u8(0xDF);
    emit_modrm_mem(7, dst);
}

void X86Emitter::fld_st(std::uint8_t st_index) {
    ECXX_RECORD_INSTRUCTION("fld st(" +
                      std::to_string(static_cast<unsigned>(st_index & 7u)) +
                      ")");
    emit_u8(0xD9);
    emit_u8(static_cast<std::uint8_t>(0xC0u | (st_index & 7u)));
}

void X86Emitter::fstp_st(std::uint8_t st_index) {
    ECXX_RECORD_INSTRUCTION("fstp st(" +
                      std::to_string(static_cast<unsigned>(st_index & 7u)) +
                      ")");
    emit_u8(0xDD);
    emit_u8(static_cast<std::uint8_t>(0xD8u | (st_index & 7u)));
}

void X86Emitter::fldz() {
    ECXX_RECORD_INSTRUCTION("fldz");
    emit_u8(0xD9);
    emit_u8(0xEE);
}

void X86Emitter::fchs() {
    ECXX_RECORD_INSTRUCTION("fchs");
    emit_u8(0xD9);
    emit_u8(0xE0);
}

void X86Emitter::fcomp_mem64(const Mem& src) {
    ECXX_RECORD_INSTRUCTION("fcomp qword " + mem_text(src));
    emit_u8(0xDC);
    emit_modrm_mem(3, src);
}

void X86Emitter::fprem() {
    ECXX_RECORD_INSTRUCTION("fprem");
    emit_u8(0xD9);
    emit_u8(0xF8);
}

void X86Emitter::fnstcw_mem16(const Mem& dst) {
    ECXX_RECORD_INSTRUCTION("fnstcw word " + mem_text(dst));
    emit_u8(0xD9);
    emit_modrm_mem(7, dst);
}

void X86Emitter::fldcw_mem16(const Mem& src) {
    ECXX_RECORD_INSTRUCTION("fldcw word " + mem_text(src));
    emit_u8(0xD9);
    emit_modrm_mem(5, src);
}

void X86Emitter::fnstsw_ax() {
    ECXX_RECORD_INSTRUCTION("fnstsw ax");
    emit_u8(0xDF);
    emit_u8(0xE0);
}

void X86Emitter::sahf() {
    ECXX_RECORD_INSTRUCTION("sahf");
    emit_u8(0x9E);
}

void X86Emitter::fadd_mem64(const Mem& src) {
    ECXX_RECORD_INSTRUCTION("fadd qword " + mem_text(src));
    emit_u8(0xDC);
    emit_modrm_mem(0, src);
}

void X86Emitter::fsub_mem32(const Mem& src) {
    ECXX_RECORD_INSTRUCTION("fsub dword " + mem_text(src));
    emit_u8(0xD8);
    emit_modrm_mem(4, src);
}

void X86Emitter::fsub_mem64(const Mem& src) {
    ECXX_RECORD_INSTRUCTION("fsub qword " + mem_text(src));
    emit_u8(0xDC);
    emit_modrm_mem(4, src);
}

void X86Emitter::fmul_mem64(const Mem& src) {
    ECXX_RECORD_INSTRUCTION("fmul qword " + mem_text(src));
    emit_u8(0xDC);
    emit_modrm_mem(1, src);
}

void X86Emitter::fdiv_mem32(const Mem& src) {
    ECXX_RECORD_INSTRUCTION("fdiv dword " + mem_text(src));
    emit_u8(0xD8);
    emit_modrm_mem(6, src);
}

void X86Emitter::fdiv_mem64(const Mem& src) {
    ECXX_RECORD_INSTRUCTION("fdiv qword " + mem_text(src));
    emit_u8(0xDC);
    emit_modrm_mem(6, src);
}

void X86Emitter::fadd_st0_sti(std::uint8_t st_index) {
    ECXX_RECORD_INSTRUCTION("fadd st(0), st(" +
                      std::to_string(static_cast<unsigned>(st_index & 7u)) +
                      ")");
    emit_u8(0xD8);
    emit_u8(static_cast<std::uint8_t>(0xC0u | (st_index & 7u)));
}

void X86Emitter::fsub_st0_sti(std::uint8_t st_index) {
    ECXX_RECORD_INSTRUCTION("fsub st(0), st(" +
                      std::to_string(static_cast<unsigned>(st_index & 7u)) +
                      ")");
    emit_u8(0xD8);
    emit_u8(static_cast<std::uint8_t>(0xE0u | (st_index & 7u)));
}

void X86Emitter::fmul_st0_sti(std::uint8_t st_index) {
    ECXX_RECORD_INSTRUCTION("fmul st(0), st(" +
                      std::to_string(static_cast<unsigned>(st_index & 7u)) +
                      ")");
    emit_u8(0xD8);
    emit_u8(static_cast<std::uint8_t>(0xC8u | (st_index & 7u)));
}

void X86Emitter::fdiv_st0_sti(std::uint8_t st_index) {
    ECXX_RECORD_INSTRUCTION("fdiv st(0), st(" +
                      std::to_string(static_cast<unsigned>(st_index & 7u)) +
                      ")");
    emit_u8(0xD8);
    emit_u8(static_cast<std::uint8_t>(0xF0u | (st_index & 7u)));
}

void X86Emitter::fadd_sti_st0(std::uint8_t st_index) {
    ECXX_RECORD_INSTRUCTION("fadd st(" +
                      std::to_string(static_cast<unsigned>(st_index & 7u)) +
                      "), st(0)");
    emit_u8(0xDC);
    emit_u8(static_cast<std::uint8_t>(0xC0u | (st_index & 7u)));
}

}  // namespace ecxx::codegen
