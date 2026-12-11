// ecxx — x86-32 指令发射器（W15）
//
// 只做 32 位指令编码：Intel 语法 API，输出 std::vector<uint8_t>。
// 不接 AST、不依赖 COFF；W17–W20 的 emit_obj 用本类拼方法体。
//
// 约定：
//   - 寄存器与内存操作数分离重载，调用形态如 mov_r32_imm32(Reg::eax, 1)；
//   - 内存操作数 [base + index*scale + disp32]，scale ∈ {1,2,4,8}；
//   - 绝对地址用 mem_abs(0x12345678)（32 位模式 ModRM mod=00 rm=101）；
//   - 立即数一律按小端写入；小立即数自动选 83 /r ib（符号扩展）或 6A；
//   - 标签支持前向/后向回填；patch_rel32 的偏移指 disp32 字段起点，
//     位移相对“该 disp32 之后”的指令末尾计算；
//   - 非法标签/越界回填不崩溃，保持原字节（调用方负责 create_label）。
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ecxx::codegen {

// 32 位通用寄存器；编号即 ModRM/SIB 的 3 位编码。
enum class Reg : std::uint8_t {
    eax = 0,
    ecx = 1,
    edx = 2,
    ebx = 3,
    esp = 4,
    ebp = 5,
    esi = 6,
    edi = 7,
};

// 8 位寄存器；注意 ah/ch/dh/bh 的编号是 4..7。
enum class Reg8 : std::uint8_t {
    al = 0,
    cl = 1,
    dl = 2,
    bl = 3,
    ah = 4,
    ch = 5,
    dh = 6,
    bh = 7,
};

// 16 位寄存器。
enum class Reg16 : std::uint8_t {
    ax = 0,
    cx = 1,
    dx = 2,
    bx = 3,
    sp = 4,
    bp = 5,
    si = 6,
    di = 7,
};

// jcc 条件码；值即 0F 8x 的低 4 位。
enum class Condition : std::uint8_t {
    o = 0,   // jo
    no = 1,  // jno
    b = 2,   // jb / jc / jnae
    ae = 3,  // jae / jnb / jnc
    e = 4,   // je / jz
    ne = 5,  // jne / jnz
    be = 6,  // jbe / jna
    a = 7,   // ja / jnbe
    s = 8,   // js
    ns = 9,  // jns
    p = 10,  // jp / jpe
    np = 11, // jnp / jpo
    l = 12,  // jl / jnge
    ge = 13, // jge / jnl
    le = 14, // jle / jng
    g = 15,  // jg / jnle
};

// 内存操作数：[base + index*scale + disp32]；has_base/has_index 为 false 表示缺省。
// 只有 index（无 base）编码为 SIB base=101 + disp32；两者都无即绝对地址。
struct Mem {
    bool has_base = false;
    bool has_index = false;
    Reg base = Reg::eax;
    Reg index = Reg::eax;
    std::uint8_t scale = 1;
    std::int32_t disp = 0;
};

// [base]
Mem mem(Reg base);
// [base + disp]
Mem mem(Reg base, std::int32_t disp);
// [base + index*scale + disp]；index 不得为 esp。
Mem mem(Reg base, Reg index, std::uint8_t scale, std::int32_t disp = 0);
// [disp32] 绝对地址。
Mem mem_abs(std::uint32_t address);

using LabelId = std::uint32_t;

class X86Emitter {
public:
    // ---------- 输出 ----------
    std::size_t size() const { return bytes_.size(); }
    // 原样嵌入一段机器码字节（`置入代码`）。不做任何编码/重定位；调用方
    // 保证字节序列来自编译期常量。空序列不产生 mark。
    void emit_raw_bytes(std::span<const std::uint8_t> bytes);
    bool empty() const { return bytes_.empty(); }
    const std::vector<std::uint8_t>& bytes() const { return bytes_; }
    // 移出字节并清空（标签表保留？不：一并清空，便于复用）。
    std::vector<std::uint8_t> take();
    // 预留字节缓冲；逐方法调用可避免数十次翻倍拷贝。
    void reserve(std::size_t bytes) { bytes_.reserve(bytes); }
    void clear();
    std::size_t instruction_count() const { return marks_.size(); }
    // 诊断文本记录开关。为每条指令构造反汇编文本（多次 string 分配 +
    // ostringstream/locale）只服务 dump()；生产编译必须关闭，否则
    // codegen 每发射一条指令都要付出格式化成本。默认开启以兼容自测。
    void set_record_text(bool enabled) { record_text_ = enabled; }
    bool record_text() const { return record_text_; }
    // 反汇编式文本：偏移 + 十六进制字节 + 助记符。
    std::string dump() const;

    // ---------- 标签与回填 ----------
    LabelId create_label();
    void bind_label(LabelId id);
    bool label_bound(LabelId id) const;
    // 返回标签的字节偏移；未绑定返回 -1。
    std::int64_t label_offset(LabelId id) const;
    std::size_t unbound_label_count() const;
    void jmp_label(LabelId id);                 // E9 rel32
    void jcc_label(Condition condition, LabelId id);  // 0F 8x rel32
    void call_label(LabelId id);                // E8 rel32
    // 在 disp32 字段起点 disp_offset 处回填 rel32；addend 为额外加数。
    void patch_rel32(std::size_t disp_offset, LabelId id,
                     std::int32_t addend = 0);
    // 在 offset 处直接写入一个 32 位小端立即数（B98 方案 B 闭包 code
    // 地址的 `add eax,imm32` 回填）。越界静默忽略，与 patch_rel32 一致。
    void patch_u32(std::size_t offset, std::uint32_t value);

    // ---------- mov / lea ----------
    void mov_r32_imm32(Reg dst, std::uint32_t imm);
    void mov_r32_r32(Reg dst, Reg src);
    void mov_r32_mem(Reg dst, const Mem& src);
    void mov_mem_r32(const Mem& dst, Reg src);
    void mov_mem_imm32(const Mem& dst, std::uint32_t imm);
    // 8 位存储（W18 文本连接 helper 逐字节拷贝用）。
    void mov_m8_r8(const Mem& dst, Reg8 src);      // 88 /r
    void mov_m8_imm8(const Mem& dst, std::uint8_t imm);  // C6 /0 ib
    // 16 位存储（W20c1 短整数型成员）。
    void mov_m16_r16(const Mem& dst, Reg16 src);   // 66 89 /r
    // 64 位立即数分两半写入两个 32 位寄存器（低 32 位在前）。
    void mov_r32_imm64(Reg dst_lo, Reg dst_hi, std::uint64_t imm);
    void lea_r32_mem(Reg dst, const Mem& src);

    // ---------- 算术 / 逻辑 ----------
    void add_r32_r32(Reg dst, Reg src);
    void add_r32_mem(Reg dst, const Mem& src);
    void add_r32_imm32(Reg dst, std::uint32_t imm);
    void add_mem_imm32(const Mem& dst, std::uint32_t imm);
    // 自赋值 ± int32 常量：高 dword 的 adc/sbb 立即数（C88）。
    void adc_r32_imm32(Reg dst, std::uint32_t imm);  // 81 /2 id
    void sbb_r32_imm32(Reg dst, std::uint32_t imm);  // 81 /3 id

    void sub_r32_r32(Reg dst, Reg src);
    void sub_r32_mem(Reg dst, const Mem& src);
    void sub_r32_imm32(Reg dst, std::uint32_t imm);
    void sub_mem_imm32(const Mem& dst, std::uint32_t imm);

    void and_r32_r32(Reg dst, Reg src);
    void and_mem_r32(const Mem& dst, Reg src);
    void and_r32_imm32(Reg dst, std::uint32_t imm);

    void or_r32_r32(Reg dst, Reg src);
    void or_mem_r32(const Mem& dst, Reg src);
    void or_r32_imm32(Reg dst, std::uint32_t imm);

    void xor_r32_r32(Reg dst, Reg src);
    void xor_mem_r32(const Mem& dst, Reg src);
    void xor_r32_imm32(Reg dst, std::uint32_t imm);

    void cmp_r32_r32(Reg lhs, Reg rhs);
    void cmp_r32_mem(Reg lhs, const Mem& rhs);
    void cmp_mem_r32(const Mem& lhs, Reg rhs);
    void cmp_r32_imm32(Reg lhs, std::uint32_t imm);
    void cmp_mem_imm32(const Mem& lhs, std::uint32_t imm);

    void test_r32_r32(Reg lhs, Reg rhs);
    void test_r32_imm32(Reg lhs, std::uint32_t imm);
    void test_mem_imm32(const Mem& lhs, std::uint32_t imm);

    void inc_r32(Reg dst);
    void inc_mem(const Mem& dst);
    void dec_r32(Reg dst);
    void dec_mem(const Mem& dst);
    void neg_r32(Reg dst);
    void neg_mem(const Mem& dst);
    void not_mem(const Mem& dst);

    // ---------- 乘除 ----------
    void imul_r32_r32(Reg dst, Reg src);            // 0F AF /r
    void imul_r32_mem(Reg dst, const Mem& src);
    void imul_r32_r32_imm32(Reg dst, Reg src, std::uint32_t imm);  // 69 /r
    void idiv_r32(Reg divisor);                     // F7 /7
    void idiv_mem(const Mem& divisor);
    void div_mem(const Mem& divisor);
    void cdq();                                     // 99

    // ---------- 移位 ----------
    void shl_r32_imm8(Reg dst, std::uint8_t count);  // C1 /4
    void sar_r32_imm8(Reg dst, std::uint8_t count);  // C1 /7
    void sar_mem_imm8(const Mem& dst, std::uint8_t count);
    void shl_mem_cl(const Mem& dst);
    void shr_r32_cl(Reg dst);                        // D3 /5
    void shr_mem_cl(const Mem& dst);
    void sar_mem_cl(const Mem& dst);

    // ---------- 栈 ----------
    void push_r32(Reg src);        // 50+r
    void push_mem(const Mem& src); // FF /6
    void push_imm32(std::uint32_t imm);  // 68 id
    void push_imm8(std::uint8_t imm);    // 6A ib
    void pop_r32(Reg dst);         // 58+r

    // ---------- 调用 / 跳转 / 返回 ----------
    void call_rel32(std::int32_t displacement);  // E8
    void call_r32(Reg target);                   // FF /2
    void call_mem(const Mem& target);
    void jmp_rel32(std::int32_t displacement);   // E9
    void jmp_r32(Reg target);                    // FF /4
    void jmp_mem(const Mem& target);
    void jcc_rel32(Condition condition, std::int32_t displacement);  // 0F 8x
    void ret();                                  // C3
    void ret_imm16(std::uint16_t bytes_to_pop);  // C2 iw

    // ---------- 扩展传送 ----------
    void movzx_r32_r8(Reg dst, Reg8 src);   // 0F B6 /r
    void movzx_r32_m8(Reg dst, const Mem& src);
    void movzx_r32_r16(Reg dst, Reg16 src); // 0F B7 /r
    void movzx_r32_m16(Reg dst, const Mem& src);
    void movsx_r32_r8(Reg dst, Reg8 src);   // 0F BE /r
    void movsx_r32_r16(Reg dst, Reg16 src); // 0F BF /r
    void movsx_r32_m16(Reg dst, const Mem& src);

    // ---------- x87 浮点 ----------
    void fld_mem32(const Mem& src);   // D9 /0
    void fld_mem64(const Mem& src);   // DD /0
    void fstp_mem32(const Mem& dst);  // D9 /3
    void fstp_mem64(const Mem& dst);  // DD /3
    void fild_mem32(const Mem& src);  // DB /0
    void fild_mem64(const Mem& src);  // DF /5
    void fistp_mem64(const Mem& dst); // DF /7
    void fld_st(std::uint8_t st_index);   // D9 C0+i
    void fstp_st(std::uint8_t st_index);  // DD D8+i
    void fldz();                          // D9 EE
    void fchs();                          // D9 E0
    void fcomp_mem64(const Mem& src);     // DC /3（比较后弹出 st0）
    void fprem();                         // D9 F8（st0 = st0 mod st1，向零截断）
    void fnstcw_mem16(const Mem& dst);    // D9 /7（保存 x87 控制字）
    void fldcw_mem16(const Mem& src);     // D9 /5（加载 x87 控制字）
    void fnstsw_ax();                     // DF E0
    void sahf();                          // 9E

    void fadd_mem64(const Mem& src);  // DC /0
    void fsub_mem32(const Mem& src);  // D8 /4
    void fsub_mem64(const Mem& src);  // DC /4
    void fmul_mem64(const Mem& src);  // DC /1
    void fdiv_mem32(const Mem& src);  // D8 /6
    void fdiv_mem64(const Mem& src);  // DC /6
    // st(0) 与 st(i) 的寄存器形态（D8 组）。
    void fadd_st0_sti(std::uint8_t st_index);  // D8 C0+i
    void fsub_st0_sti(std::uint8_t st_index);  // D8 E0+i
    void fmul_st0_sti(std::uint8_t st_index);  // D8 C8+i
    void fdiv_st0_sti(std::uint8_t st_index);  // D8 F0+i
    // st(i) 与 st(0) 的寄存器形态（DC 组）。
    void fadd_sti_st0(std::uint8_t st_index);  // DC C0+i

private:
    struct Mark {
        std::size_t offset = 0;
        std::string text;
    };
    struct PendingRel32 {
        std::size_t disp_offset = 0;
        LabelId label = 0;
        std::int32_t addend = 0;
    };

    void emit_u8(std::uint8_t value);
    void emit_u16(std::uint16_t value);
    void emit_u32(std::uint32_t value);
    void write_u32_at(std::size_t offset, std::uint32_t value);
    void begin_instruction(std::string text);
    void emit_modrm_reg(std::uint8_t reg_field, std::uint8_t rm_field);
    void emit_modrm_mem(std::uint8_t reg_field, const Mem& operand);
    void resolve_rel32(std::size_t disp_offset, std::int64_t target,
                       std::int32_t addend);
    void emit_r32_imm_group(std::uint8_t group, Reg dst, std::uint32_t imm);
    void emit_mem_imm_group(std::uint8_t group, const Mem& dst,
                            std::uint32_t imm);
    void emit_alu_r32_r32(std::uint8_t opcode_rm_reg, Reg dst, Reg src);
    void emit_alu_r32_mem(std::uint8_t opcode_reg_rm, Reg dst,
                          const Mem& src);
    void emit_alu_mem_r32(std::uint8_t opcode_rm_reg, const Mem& dst,
                          Reg src);
    void emit_unary_r32(std::uint8_t group, Reg dst);
    void emit_unary_mem(std::uint8_t group, const Mem& dst);

    std::vector<std::uint8_t> bytes_;
    std::vector<Mark> marks_;
    bool record_text_ = true;
    std::vector<std::int64_t> label_offsets_;
    std::vector<PendingRel32> pending_rel32_;
};

}  // namespace ecxx::codegen
