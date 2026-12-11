#include "codegen/method_codegen_internal.h"

namespace ecxx::codegen {
namespace detail {

// CLASS-MODEL 2b-1：对象块 `+0` 的运行期类身份判定。
// 非 vtable 模式保持 2a 的 runtime_id 立即数比较；vtable 模式下 `+0` 是
// 数据节中的表指针，用 DIR32 重定位引用 `__ecxx_vt_<typecode>`。
void emit_class_identity_cmp(Context& ctx, Reg reg, const ClassLayout& cls) {
    if (!ctx.options.class_model_vtable) {
        ctx.emitter.cmp_r32_imm32(reg, cls.runtime_id);
        return;
    }
    // 必须发 6B `81 /7 id`（imm32=0）：DIR32 重定位是 S + A，A 必须为 0。
    // cmp_r32_imm32 对 0 会选 3B imm8 短形式且无 imm32 字段，故手工编码。
    const std::uint8_t bytes[] = {
        0x81, static_cast<std::uint8_t>(0xF8u | static_cast<std::uint8_t>(reg)),
        0, 0, 0, 0};
    ctx.emitter.emit_raw_bytes(bytes);
    const std::size_t at = ctx.emitter.size();
    ctx.fixups.push_back(ctx.fixup(
        static_cast<std::uint32_t>(at - 4),
        class_vtable_symbol(cls.type_code), kRelDir32));
}

namespace {
void emit_global_fixed_array_initializer(Context& ctx,
                                         const DataVariable& data);
common::Status emit_global_array_cleanup(
    Context& ctx, const DataVariable* only = nullptr);
common::Status emit_destroy_indirect_array_block(
    Context& ctx, const StructLayout* element_struct,
    const ClassLayout* element_class, Reg block_reg);
common::Status emit_clone_indirect_array_block_eax(
    Context& ctx, const StructLayout* element_struct,
    const ClassLayout* element_class);
common::Status emit_class_field_destroy(
    Context& ctx, const ClassLayout& static_cls, std::int32_t slot_offset,
    std::vector<std::uint32_t>& class_path);
common::Status emit_class_field_clone(
    Context& ctx, const ClassLayout& static_cls, std::int32_t slot_offset,
    std::vector<std::uint32_t>& class_path);
common::Status emit_class_field_construct(Context& ctx,
                                          const ClassLayout& cls,
                                          std::int32_t slot_offset);
common::Status emit_class_element_construct_fields(
    Context& ctx, const ClassLayout& element);
common::Status emit_global_struct_cleanup(
    Context& ctx, const DataVariable* only = nullptr);
common::Status emit_global_class_cleanup(
    Context& ctx, const DataVariable* only = nullptr);
common::Status emit_append_one(Context& ctx, const ArrayRef& array,
                               ast::ExprId value_id);
void emit_global_fixed_array_initializer(Context& ctx,
                                         const DataVariable& data) {
    const LabelId skip = ctx.emitter.create_label();
    emit_load_data_dword(ctx, data, 0, Reg::ecx);
    ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
    ctx.emitter.jcc_label(Condition::ne, skip);
    emit_data_address(ctx, data, data.array_block_offset, Reg::eax);
    emit_store_data_reg(ctx, data, 0, Reg::eax);
    ctx.emitter.mov_mem_imm32(
        mem(Reg::eax, 0),
        static_cast<std::uint32_t>(data.array_dim_lens.size()));
    for (std::size_t d = 0; d < data.array_dim_lens.size(); ++d) {
        ctx.emitter.mov_mem_imm32(
            mem(Reg::eax, static_cast<std::int32_t>(4 + 4 * d)),
            data.array_dim_lens[d]);
    }
    // krnln Variant 定长数组：每个元素槽是 4B 指针，指向独立 16B
    // VARIANT 块（MMalloc + 清零 + vt=VT_I4(3)，ECL p_vararr3 OBJ）。
    const std::uint32_t fixed_element_code =
        data.type_code & ~0x20000000u;
    if (fixed_element_code == 0x00010031u) {
        for (std::uint32_t i = 0; i < data.array_element_count; ++i) {
            emit_variant_init_eax(ctx);
            emit_load_data_dword(ctx, data, 0, Reg::ecx);
            ctx.emitter.mov_mem_r32(
                mem(Reg::ecx, static_cast<std::int32_t>(
                                  data.array_data_offset + 4u * i)),
                Reg::eax);
        }
    }
    // 内建 `对象` 定长数组：每元素 4B 槽 → 独立 8B 清零块。ECL 启动
    // 序言实测（tmp/objprobe/global/ecl.dis 0x1a7 循环）。
    if (is_com_object_type_code(fixed_element_code)) {
        for (std::uint32_t i = 0; i < data.array_element_count; ++i) {
            emit_object_init_eax(ctx);
            emit_load_data_dword(ctx, data, 0, Reg::ecx);
            ctx.emitter.mov_mem_r32(
                mem(Reg::ecx, static_cast<std::int32_t>(
                                  data.array_data_offset + 4u * i)),
                Reg::eax);
        }
    }
    // W30：全局/程序集结构元素数组：启动时为每个元素分配独立块。
    // W20c3：类元素数组同理（元素对象块 + 构造链）。
    const std::uint32_t element_code = data.type_code & ~0x20000000u;
    if (const StructLayout* element =
            ctx.data_layout.find_struct(element_code);
        element != nullptr) {
        if (auto status = emit_construct_indirect_array_elements(
                ctx, element, nullptr, data.array_element_count,
                data.array_data_offset);
            !status.ok()) {
            return;
        }
    } else if (const ClassLayout* element_class =
                   ctx.data_layout.find_class(element_code);
               element_class != nullptr) {
        if (auto status = emit_construct_indirect_array_elements(
                ctx, nullptr, element_class, data.array_element_count,
                data.array_data_offset);
            !status.ok()) {
            return;
        }
    }
    ctx.emitter.bind_label(skip);
}

// C90-2：模块全局/程序集动态数组的空块头。
// ECL 启动桩对每个顶层动态数组 `MAlloc(4+4*nDims)` 并复制空维头
// （b90-module-init.md §2.2：gdyn/集动态均为 `MAlloc(8)` + 2 dword 头）。
// ecxx 的数组块格式为 [u32 nDims][u32 dims…][元素]；声明维长写回后
// 元素数为 0，与 ECL 空数组语义一致。块归本进程所有，置 owned=1，
// 供清理片段 `_krnl_MFree`。
void emit_global_dynamic_array_initializer(Context& ctx,
                                           const DataVariable& data) {
    const LabelId skip = ctx.emitter.create_label();
    emit_load_data_dword(ctx, data, 0, Reg::ecx);
    ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
    ctx.emitter.jcc_label(Condition::ne, skip);
    const std::uint32_t dims =
        static_cast<std::uint32_t>(data.array_dim_lens.size());
    ctx.emitter.push_imm32(4u + 4u * dims);
    emit_heap_call(ctx, "_krnl_MMalloc");
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
    ctx.emitter.mov_mem_imm32(mem(Reg::eax, 0), dims);
    for (std::size_t d = 0; d < data.array_dim_lens.size(); ++d) {
        ctx.emitter.mov_mem_imm32(
            mem(Reg::eax, static_cast<std::int32_t>(4 + 4 * d)),
            data.array_dim_lens[d]);
    }
    emit_store_data_reg(ctx, data, 0, Reg::eax);
    emit_data_address(ctx, data, data.array_owned_offset, Reg::ecx);
    ctx.emitter.mov_mem_imm32(mem(Reg::ecx), 1);
    ctx.emitter.bind_label(skip);
}

// W20c3：启动方法尾声的进程级数组析构（ECL 在进程退出前销毁全局/程序集
// 元素对象并释放动态块）。仅启动方法调用；局部变量已先按声明顺序析构。
// 定长标量/文本数组保持原行为（静默泄漏到进程结束），类/结构元素数组与
// 动态数组在此完成可观察的 `_销毁` 调用与堆块释放。
common::Status emit_global_array_cleanup(Context& ctx, const DataVariable* only) {
    for (const DataVariable& data : ctx.data_layout.variables) {
        if (only != nullptr && &data != only) continue;
        if (data.suppress_lifecycle) continue;  // C25-1：死分支静态局部
        if (!data.is_array) continue;
        const std::uint32_t element_code = data.type_code & ~0x20000000u;
        const StructLayout* element_struct =
            ctx.data_layout.find_struct(element_code);
        const ClassLayout* element_class =
            ctx.data_layout.find_class(element_code);
        const bool indirect =
            element_struct != nullptr || element_class != nullptr;
        // W20c2/B2：定长文本/字节集数组也可能被 AS_RECEIVE_VAR_ARRAY 在
        // 运行期换成堆块（owned=1）；owned=0 时 with_elements 仍逐元素
        // 释放（块在 .data，不 MFree）。`交换变量` 也可能让定长标量
        // 数组槽持有堆克隆块（owned=1），因此所有数组都走 owned 判断。
        ArrayRef array;
        array.is_global = true;
        array.data = &data;
        array.is_dynamic = data.is_dynamic;
        array.element_type = data.element_type;
        array.element_type_code = data.type_code;
        array.element_size = scalar_type_size(element_code);
        if (element_struct != nullptr) {
            array.element_is_struct = true;
            array.element_struct = element_struct;
            array.element_type = ValueType::Struct;
            array.element_size = 4;
        } else if (element_class != nullptr) {
            array.element_is_class = true;
            array.element_class = element_class;
            array.element_type = ValueType::Int;
            array.element_size = 4;
        }
        if (data.is_dynamic || !indirect) {
            if (auto status = emit_release_owned_with_elements(ctx, array);
                !status.ok()) {
                return status;
            }
            continue;
        }
        // 定长间接元素数组：元素块独立分配；块本身在 .data，除非运行期
        // 被重定义/整赋值改成堆块（owned=1，由 emit_release_owned 释放）。
        emit_array_block(ctx, array, Reg::eax);
        ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
        if (auto status = emit_destroy_indirect_array_elements_from(
                ctx, element_struct, element_class, Reg::eax, Reg::edx);
            !status.ok()) {
            return status;
        }
        if (auto status = emit_release_owned(ctx, array); !status.ok()) {
            return status;
        }
    }
    return {};
}

// ---------- 阶段 2：D25 结构元素数组（元素块独立） ----------

// 释放 block_reg 中的数组块及其全部结构元素块（块可为 0）。
//   1) 按运行期维头求元素总数；
//   2) 逐个元素：非 0 → 递归析构拥有型字段 → _krnl_MFree 元素块；
//   3) _krnl_MFree 数组块。
// 保留 ebx/esi/edi；调用方负责把容器槽清 0。
common::Status emit_destroy_indirect_array_block(
    Context& ctx, const StructLayout* element_struct,
    const ClassLayout* element_class, Reg block_reg) {
    X86Emitter& e = ctx.emitter;
    const LabelId done = e.create_label();
    const LabelId count_loop = e.create_label();
    const LabelId count_done = e.create_label();
    const LabelId elem_loop = e.create_label();
    const LabelId elem_done = e.create_label();
    const LabelId skip_elem = e.create_label();
    e.push_r32(Reg::ebx);
    e.push_r32(Reg::esi);
    e.push_r32(Reg::edi);
    e.mov_r32_r32(Reg::ebx, block_reg);
    e.test_r32_r32(Reg::ebx, Reg::ebx);
    e.jcc_label(Condition::e, done);
    // edi = 元素总数；esi = nDims。
    e.mov_r32_mem(Reg::esi, mem(Reg::ebx));
    e.mov_r32_imm32(Reg::edi, 1);
    e.xor_r32_r32(Reg::eax, Reg::eax);
    e.bind_label(count_loop);
    e.cmp_r32_r32(Reg::eax, Reg::esi);
    e.jcc_label(Condition::ae, count_done);
    e.imul_r32_mem(Reg::edi, mem(Reg::ebx, Reg::eax, 4, 4));
    e.inc_r32(Reg::eax);
    e.jmp_label(count_loop);
    e.bind_label(count_done);
    // nDims == 0 的畸形块没有元素区，直接释放数组块。
    e.test_r32_r32(Reg::esi, Reg::esi);
    e.jcc_label(Condition::e, elem_done);
    e.lea_r32_mem(Reg::esi, mem(Reg::ebx, Reg::esi, 4, 4));
    e.xor_r32_r32(Reg::ecx, Reg::ecx);
    e.bind_label(elem_loop);
    e.cmp_r32_r32(Reg::ecx, Reg::edi);
    e.jcc_label(Condition::ae, elem_done);
    e.mov_r32_mem(Reg::eax, mem(Reg::esi, Reg::ecx, 4, 0));
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, skip_elem);
    // B101：`强制交换变量` 可把元素槽写成整数/异型指针；非本进程堆块
    // 跳过析构/释放，避免解引用或堆损坏（ECL 对结构元素被写整数仍 rc0）。
    if (ctx.force_xchg_var_used) {
        emit_heap_valid_gate_eax(ctx, skip_elem);
    }
    e.push_r32(Reg::ecx);
    if (element_class != nullptr) {
        if (auto status = emit_destroy_class_element_block(
                ctx, *element_class, Reg::eax);
            !status.ok()) {
            return status;
        }
    } else {
        if (auto status = emit_destroy_struct_element_block(
                ctx, *element_struct, Reg::eax);
            !status.ok()) {
            return status;
        }
    }
    e.pop_r32(Reg::ecx);
    e.bind_label(skip_elem);
    e.inc_r32(Reg::ecx);
    e.jmp_label(elem_loop);
    e.bind_label(elem_done);
    e.push_r32(Reg::ebx);
    emit_heap_call(ctx, "_krnl_MFree");
    e.add_r32_imm32(Reg::esp, 4);
    e.bind_label(done);
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebx);
    return {};
}

// 释放结构数组块内从 from_reg 起的元素块（重定义数组 keep 截断尾部），
// 不释放数组块本身。block_reg 可为 0；保留 ebx/esi/edi。
common::Status emit_clone_indirect_array_block_eax(
    Context& ctx, const StructLayout* element_struct,
    const ClassLayout* element_class) {
    X86Emitter& e = ctx.emitter;
    const LabelId empty = e.create_label();
    const LabelId count_loop = e.create_label();
    const LabelId count_done = e.create_label();
    const LabelId elem_loop = e.create_label();
    const LabelId elem_done = e.create_label();
    const LabelId null_elem = e.create_label();
    const LabelId next_elem = e.create_label();
    const LabelId finish = e.create_label();
    e.push_r32(Reg::ebx);
    e.push_r32(Reg::esi);
    e.push_r32(Reg::edi);
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, empty);
    e.push_r32(Reg::eax);  // 源块
    e.mov_r32_r32(Reg::ebx, Reg::eax);
    e.mov_r32_mem(Reg::esi, mem(Reg::ebx));  // nDims
    e.mov_r32_imm32(Reg::edi, 1);
    e.xor_r32_r32(Reg::eax, Reg::eax);
    e.bind_label(count_loop);
    e.cmp_r32_r32(Reg::eax, Reg::esi);
    e.jcc_label(Condition::ae, count_done);
    e.imul_r32_mem(Reg::edi, mem(Reg::ebx, Reg::eax, 4, 4));
    e.inc_r32(Reg::eax);
    e.jmp_label(count_loop);
    e.bind_label(count_done);
    // 新块大小 = align4(4 + 4*nDims + count*4)。
    e.mov_r32_r32(Reg::eax, Reg::edi);
    e.imul_r32_r32_imm32(Reg::eax, Reg::eax, 4);
    e.lea_r32_mem(Reg::eax, mem(Reg::eax, Reg::esi, 4, 4));
    e.add_r32_imm32(Reg::eax, 3);
    e.and_r32_imm32(Reg::eax, 0xFFFFFFFCu);
    e.push_r32(Reg::eax);
    emit_heap_call(ctx, "_krnl_MMalloc");
    e.add_r32_imm32(Reg::esp, 4);
    e.push_r32(Reg::eax);  // [esp]=新块，+4=源块
    // 复制块头与维长（4 + 4*nDims 字节）。
    e.mov_r32_mem(Reg::ebx, mem(Reg::esp, 4));  // 源块
    e.mov_r32_r32(Reg::edx, Reg::eax);          // 目标游标
    e.mov_r32_r32(Reg::ecx, Reg::esi);
    e.imul_r32_r32_imm32(Reg::ecx, Reg::ecx, 4);
    e.add_r32_imm32(Reg::ecx, 4);
    {
        const LabelId header_loop = e.create_label();
        const LabelId header_done = e.create_label();
        e.bind_label(header_loop);
        e.test_r32_r32(Reg::ecx, Reg::ecx);
        e.jcc_label(Condition::e, header_done);
        e.movzx_r32_m8(Reg::eax, mem(Reg::ebx));
        e.mov_m8_r8(mem(Reg::edx), Reg8::al);
        e.inc_r32(Reg::ebx);
        e.inc_r32(Reg::edx);
        e.dec_r32(Reg::ecx);
        e.jmp_label(header_loop);
        e.bind_label(header_done);
    }
    // 栈：[esp]=新块，+4=源块；再压 nDims/count 与两个元素区。
    e.push_r32(Reg::edi);  // count
    e.push_r32(Reg::esi);  // nDims
    // 源元素区 = 源块 + 4 + 4*nDims；新元素区 = 新块 + 4 + 4*nDims。
    e.mov_r32_mem(Reg::ebx, mem(Reg::esp, 12));  // 源块
    e.mov_r32_r32(Reg::eax, Reg::esi);
    e.lea_r32_mem(Reg::ebx, mem(Reg::ebx, Reg::eax, 4, 4));
    e.push_r32(Reg::ebx);  // 源元素区
    // 栈：[esp]=源元素区，+4=nDims，+8=count，+12=新块，+16=源块。
    e.mov_r32_mem(Reg::edx, mem(Reg::esp, 12));  // 新块
    e.lea_r32_mem(Reg::edx, mem(Reg::edx, Reg::eax, 4, 4));
    e.push_r32(Reg::edx);  // 新元素区
    // 栈：[esp]=新元素区，+4=源元素区，+8=nDims，+12=count，
    //     +16=新块，+20=源块。
    e.xor_r32_r32(Reg::ecx, Reg::ecx);
    e.bind_label(elem_loop);
    e.cmp_r32_mem(Reg::ecx, mem(Reg::esp, 12));
    e.jcc_label(Condition::ae, elem_done);
    e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));  // 源元素区
    e.mov_r32_mem(Reg::eax, mem(Reg::eax, Reg::ecx, 4, 0));
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, null_elem);
    e.push_r32(Reg::ecx);
    e.push_r32(Reg::eax);
    if (element_class != nullptr) {
        if (auto status =
                emit_clone_class_element_eax(ctx, *element_class);
            !status.ok()) {
            return status;
        }
    } else {
        if (auto status = emit_clone_struct_element_eax(ctx, *element_struct);
            !status.ok()) {
            return status;
        }
    }
    e.add_r32_imm32(Reg::esp, 4);  // 丢弃源元素
    e.pop_r32(Reg::ecx);
    e.mov_r32_mem(Reg::edx, mem(Reg::esp));  // 新元素区
    e.mov_mem_r32(mem(Reg::edx, Reg::ecx, 4, 0), Reg::eax);
    e.jmp_label(next_elem);
    e.bind_label(null_elem);
    e.mov_r32_mem(Reg::edx, mem(Reg::esp));  // 新元素区
    e.mov_mem_imm32(mem(Reg::edx, Reg::ecx, 4, 0), 0);
    e.bind_label(next_elem);
    e.inc_r32(Reg::ecx);
    e.jmp_label(elem_loop);
    e.bind_label(elem_done);
    e.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));  // 新块
    e.add_r32_imm32(Reg::esp, 24);  // 新元素区/源元素区/nDims/count/新块/源块
    e.jmp_label(finish);
    e.bind_label(empty);
    e.xor_r32_r32(Reg::eax, Reg::eax);
    e.bind_label(finish);
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebx);
    return {};
}

// 释放 block_reg 中的单个结构元素块（0 安全跳过）：递归析构字段 + MFree。
common::Status emit_class_field_destroy(
    Context& ctx, const ClassLayout& static_cls, std::int32_t slot_offset,
    std::vector<std::uint32_t>& class_path) {
    if (class_path_contains(class_path, static_cls.type_code)) {
        // 循环类字段：不再递归（无法用有限代码表达环上的深析构），
        // 保持指针原样，泄漏记入 backlog。
        return {};
    }
    X86Emitter& e = ctx.emitter;
    struct Branch {
        const ClassLayout* cls = nullptr;
        LabelId label = 0;
    };
    std::vector<Branch> branches;
    branches.push_back(Branch{&static_cls, e.create_label()});
    for (const ClassLayout& candidate : ctx.data_layout.classes) {
        if (candidate.type_code == static_cls.type_code) continue;
        if (!candidate.derived_from(static_cls.type_code)) continue;
        if (!class_hierarchy_has_owned_fields(ctx, candidate) &&
            !class_hierarchy_has_dtor(ctx, candidate)) {
            continue;
        }
        branches.push_back(Branch{&candidate, e.create_label()});
    }
    const LabelId all_done = e.create_label();
    const LabelId exit = e.create_label();
    e.lea_r32_mem(Reg::edx, mem(Reg::ebx, slot_offset));
    e.mov_r32_mem(Reg::eax, mem(Reg::edx));
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, all_done);
    e.push_r32(Reg::edx);  // 槽地址
    e.push_r32(Reg::eax);  // 对象块指针
    e.push_r32(Reg::ebx);  // 外层容器基址
    // 栈：[esp]=ebx_old，[esp+4]=对象，[esp+8]=槽地址。
    e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 4));
    e.mov_r32_mem(Reg::ecx, mem(Reg::ecx));
    for (std::size_t i = 1; i < branches.size(); ++i) {
        emit_class_identity_cmp(ctx, Reg::ecx, *branches[i].cls);
        e.jcc_label(Condition::e, branches[i].label);
    }
    // 未命中（基类型/未知运行期编号）：按静态类兜底。
    e.jmp_label(branches[0].label);
    class_path.push_back(static_cls.type_code);
    for (const Branch& branch : branches) {
        e.bind_label(branch.label);
        for (const ClassLayout* item :
             class_dtor_lineage(ctx, *branch.cls)) {
            if (item->dtor_tag == 0) continue;
            e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
            if (auto status = emit_class_lifecycle_call_ptr(
                    ctx, item->dtor_tag, Reg::eax, false);
                !status.ok()) {
                class_path.pop_back();
                return status;
            }
        }
        e.mov_r32_mem(Reg::ebx, mem(Reg::esp, 4));
        if (auto status = emit_owned_fields_destroy_fields(
                ctx, branch.cls->fields, 0, class_path);
            !status.ok()) {
            class_path.pop_back();
            return status;
        }
        e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        e.push_r32(Reg::eax);
        emit_heap_call(ctx, "_krnl_MFree");
        e.add_r32_imm32(Reg::esp, 4);
        e.mov_r32_mem(Reg::eax, mem(Reg::esp, 8));
        e.mov_mem_imm32(mem(Reg::eax), 0);
        e.jmp_label(exit);
    }
    class_path.pop_back();
    e.bind_label(exit);
    e.pop_r32(Reg::ebx);
    e.add_r32_imm32(Reg::esp, 8);
    e.bind_label(all_done);
    return {};
}

// 深拷贝类字段（对象块指针）。按源对象 +0 运行期类编号分派：为实际类
// 分配 MMalloc(cls->size)，整块复制后递归克隆该类的拥有型字段。
// 假定 ebx = 目标外层容器基址，esi = 源外层容器基址。
common::Status emit_class_field_clone(
    Context& ctx, const ClassLayout& static_cls, std::int32_t slot_offset,
    std::vector<std::uint32_t>& class_path) {
    if (class_path_contains(class_path, static_cls.type_code)) {
        return {};  // 循环类字段：保留整块拷贝得到的裸指针。
    }
    X86Emitter& e = ctx.emitter;
    struct Branch {
        const ClassLayout* cls = nullptr;
        LabelId label = 0;
    };
    std::vector<Branch> branches;
    branches.push_back(Branch{&static_cls, e.create_label()});
    for (const ClassLayout& candidate : ctx.data_layout.classes) {
        if (candidate.type_code == static_cls.type_code) continue;
        if (!candidate.derived_from(static_cls.type_code)) continue;
        branches.push_back(Branch{&candidate, e.create_label()});
    }
    const LabelId all_done = e.create_label();
    const LabelId exit = e.create_label();
    e.mov_r32_mem(Reg::eax, mem(Reg::esi, slot_offset));
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, all_done);
    e.push_r32(Reg::eax);  // 源对象
    e.push_r32(Reg::ebx);  // 目标外层容器
    e.push_r32(Reg::esi);  // 源外层容器
    e.push_r32(Reg::edi);  // 占位对齐/保持可预期栈形
    // 栈：[esp]=edi_old，[esp+4]=esi_old，[esp+8]=ebx_old，[esp+12]=源对象。
    e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 12));
    e.mov_r32_mem(Reg::ecx, mem(Reg::ecx));
    for (std::size_t i = 1; i < branches.size(); ++i) {
        emit_class_identity_cmp(ctx, Reg::ecx, *branches[i].cls);
        e.jcc_label(Condition::e, branches[i].label);
    }
    e.jmp_label(branches[0].label);
    class_path.push_back(static_cls.type_code);
    for (const Branch& branch : branches) {
        e.bind_label(branch.label);
        e.push_imm32(branch.cls->size);
        emit_heap_call(ctx, "_krnl_MMalloc");
        e.add_r32_imm32(Reg::esp, 4);
        e.push_r32(Reg::eax);  // 新对象
        // 栈：[esp]=新对象，+4=edi_old，+8=esi_old，+12=ebx_old，+16=源对象。
        e.mov_r32_r32(Reg::edx, Reg::eax);
        e.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));
        emit_struct_copy(ctx, branch.cls->size);
        e.mov_r32_mem(Reg::ebx, mem(Reg::esp));       // 新对象
        e.mov_r32_mem(Reg::esi, mem(Reg::esp, 16));   // 源对象
        if (auto status = emit_owned_fields_clone_fields(
                ctx, branch.cls->fields, 0, class_path);
            !status.ok()) {
            class_path.pop_back();
            return status;
        }
        e.mov_r32_mem(Reg::edx, mem(Reg::esp, 12));  // 目标外层容器
        e.mov_r32_mem(Reg::eax, mem(Reg::esp));      // 新对象
        e.mov_mem_r32(mem(Reg::edx, slot_offset), Reg::eax);
        e.add_r32_imm32(Reg::esp, 4);  // 丢弃新对象槽
        e.jmp_label(exit);
    }
    class_path.pop_back();
    e.bind_label(exit);
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebx);
    e.add_r32_imm32(Reg::esp, 4);  // 源对象
    e.bind_label(all_done);
    return {};
}

// 递归释放容器块内的拥有型字段（ECL §4）：文本/字节集标量先 MFree，
// 成员数组先释放文本/字节集元素再释放块；嵌套结构递归；类字段按运行期
// 类编号分派。假定容器块基址在 ebx；offset 为编译期字节偏移。槽清 0 可
// 防止重复析构（MFree 本身也跳过 NULL/const）。
common::Status emit_class_field_construct(Context& ctx,
                                          const ClassLayout& cls,
                                          std::int32_t slot_offset) {
    for (const std::uint32_t item : ctx.class_construct_path) {
        if (item == cls.type_code) return {};
    }
    const std::uint32_t block_size =
        cls.storage_size != 0 ? cls.storage_size : cls.size;
    ctx.emitter.push_imm32(block_size);
    emit_heap_call(ctx, "_krnl_MMalloc");
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
    ctx.emitter.mov_mem_r32(mem(Reg::ebx, slot_offset), Reg::eax);
    // 清零新对象块（块大小恒为 4B 的倍数）。
    {
        const LabelId zero_loop = ctx.emitter.create_label();
        const LabelId zero_done = ctx.emitter.create_label();
        ctx.emitter.xor_r32_r32(Reg::ecx, Reg::ecx);
        ctx.emitter.bind_label(zero_loop);
        ctx.emitter.cmp_r32_imm32(Reg::ecx, block_size);
        ctx.emitter.jcc_label(Condition::ae, zero_done);
        ctx.emitter.mov_mem_imm32(mem(Reg::eax, Reg::ecx, 1, 0), 0);
        ctx.emitter.add_r32_imm32(Reg::ecx, 4);
        ctx.emitter.jmp_label(zero_loop);
        ctx.emitter.bind_label(zero_done);
    }
    ctx.emitter.push_r32(Reg::ebx);
    ctx.emitter.mov_r32_r32(Reg::ebx, Reg::eax);
    ctx.class_construct_path.push_back(cls.type_code);
    auto status = emit_class_element_construct_fields(ctx, cls);
    ctx.class_construct_path.pop_back();
    ctx.emitter.pop_r32(Reg::ebx);
    return status;
}

// 以寄存器中的容器块基址（ebx）构造全部堆字段：
//   - 嵌套结构成员：MMalloc(struct_size) → 槽写指针 → 清零 → 递归构造；
//   - 定长成员数组：MMalloc 块 → 槽写指针 → 清零 → 写维头；
//   - 动态成员数组/标量/文本/字节集：无需动作（父块已清零）。
// 元素区清零（ECL 实测：类成员数组在 _初始化 前元素为 0）。
// 元素类型暂不支持的成员数组保持槽 0，真正访问时仍按原诊断报错（避免
// 只用声明、不访问的真实样本因构造期报错而无法编译）。
// 仅使用 eax/ecx/edx 与栈；ebx 由调用方保存。
common::Status emit_class_element_construct_fields(
    Context& ctx, const ClassLayout& element) {
    // CLASS-MODEL 2b-1：`+0` 永为对象身份。COFF/exe vtable 模式写表指针
    // （DIR32 → `__ecxx_vt_<typecode>`）；其余模式保持 2a 的 runtime_id。
    if (ctx.options.class_model_vtable) {
        ctx.emitter.mov_mem_imm32(mem(Reg::ebx), 0);
        const std::size_t at = ctx.emitter.size();
        ctx.fixups.push_back(ctx.fixup(
            static_cast<std::uint32_t>(at - 4),
            class_vtable_symbol(element.type_code), kRelDir32));
    } else {
        ctx.emitter.mov_mem_imm32(mem(Reg::ebx), element.runtime_id);
    }
    if (struct_fields_have_owned_fields(ctx, element.fields)) {
        if (auto status = emit_container_construct_fields(ctx, element.fields);
            !status.ok()) {
            return status;
        }
    }
    // class-model 2a：`_初始化` 收 `&槽`，且 ECL/ecxx 类方法不保存 EBX。
    // 对象指针放栈上，每次构造前从栈重载，避免多级继承 ctor 返回后
    // EBX 已被改写。
    ctx.emitter.push_r32(Reg::ebx);
    for (const ClassLayout* item : class_ctor_lineage(ctx, element)) {
        if (item->ctor_tag == 0) continue;
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
        if (auto status = emit_class_lifecycle_call_ptr(
                ctx, item->ctor_tag, Reg::eax, true);
            !status.ok()) {
            return status;
        }
    }
    ctx.emitter.pop_r32(Reg::ebx);
    return {};
}

// 容器构造入口：base_disp 是内联容器块（类对象块）首相对 ebp 的偏移。
common::Status emit_global_struct_cleanup(Context& ctx, const DataVariable* only) {
    for (const DataVariable& data : ctx.data_layout.variables) {
        if (only != nullptr && &data != only) continue;
        if (data.suppress_lifecycle) continue;  // C25-1：死分支静态局部
        if (!data.is_struct) continue;
        const StructLayout* structure =
            ctx.data_layout.find_struct(data.type_code);
        if (structure == nullptr) continue;
        const LabelId skip = ctx.emitter.create_label();
        emit_load_data_dword(ctx, data, 0, Reg::ecx);
        ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
        ctx.emitter.jcc_label(Condition::e, skip);
        ctx.emitter.push_r32(Reg::ebx);  // 调用方 ebx 必须保持
        ctx.emitter.mov_r32_r32(Reg::ebx, Reg::ecx);
        auto status = emit_struct_destroy_for_layout(
            ctx, *structure, Reg::ebx, false);
        if (status.ok()) {
            ast::Ref lifecycle_ref;
            if (support_element_lifecycle(ctx, *structure, false,
                                          lifecycle_ref)) {
                status = emit_support_lifecycle_call(
                    ctx, *structure, Reg::ebx, false);
            }
        }
        if (status.ok()) {
            emit_load_data_dword(ctx, data, 0, Reg::eax);
            ctx.emitter.push_r32(Reg::eax);
            emit_heap_call(ctx, "_krnl_MFree");
            ctx.emitter.add_r32_imm32(Reg::esp, 4);
            emit_store_data_imm32(ctx, data, 0, 0);
        }
        ctx.emitter.pop_r32(Reg::ebx);
        if (!status.ok()) return status;
        ctx.emitter.bind_label(skip);
    }
    return {};
}

// 调用 `_销毁` 链、递归释放拥有型字段，再 MFree 对象块并清槽。
// 复用类字段析构：把 .data 槽地址当作 ebx = 容器基址、slot_offset = 0。
common::Status emit_global_class_cleanup(Context& ctx, const DataVariable* only) {
    for (const DataVariable& data : ctx.data_layout.variables) {
        if (only != nullptr && &data != only) continue;
        if (data.suppress_lifecycle) continue;  // C25-1：死分支静态局部
        if (!data.is_class) continue;
        const ClassLayout* klass =
            ctx.data_layout.find_class(data.class_type);
        if (klass == nullptr) continue;
        ctx.emitter.push_r32(Reg::ebx);  // 调用方 ebx 必须保持
        emit_data_address(ctx, data, 0, Reg::ebx);
        std::vector<std::uint32_t> class_path;
        auto status =
            emit_class_field_destroy(ctx, *klass, 0, class_path);
        ctx.emitter.pop_r32(Reg::ebx);
        if (!status.ok()) return status;
    }
    return {};
}

// W20c2：启动方法退出前按**声明顺序**析构全部全局/程序集变量。
// ECL 实测（混合 结构/类/类元素数组）：析构顺序与构造顺序同为声明顺序。
common::Status emit_append_one(Context& ctx, const ArrayRef& array,
                               ast::ExprId value_id) {
    // W20c2（本批）：类元素数组追加。ECL 实测：为新元素分配独立对象块并
    // 深拷贝源对象字段，不调用元素 `_初始化`；源对象之后修改不影响新元素。
    if (array.element_is_class) {
        if (array.element_class == nullptr) {
            return common::Status::failure(
                "codegen: 类元素数组缺少元素布局");
        }
        auto source_code = expression_type_code(ctx, value_id, 0);
        const ClassLayout* source_class =
            source_code.ok()
                ? ctx.data_layout.find_class(source_code.value())
                : nullptr;
        // ECL 允许把派生类对象加入基类元素数组（继承协变）：元素槽仍按
        // 目标元素类 T 的 4B 指针宽度，克隆按源运行期类布局/类编号。
        if (source_class == nullptr ||
            !source_class->derived_from(array.element_class->type_code)) {
            return common::Status::failure(
                "codegen: 类元素数组的 加入成员 需要同类型或派生类对象值"
                "（目标 \"" +
                std::string(
                    ast::string_at(ctx.program, array.element_class->name)) +
                "\"）");
        }
    }
    const std::uint32_t element_size = array.element_size;
    const bool eight_byte_value = element_size == 8;

    // 字节集元素 + 字面量数组：按字节集字面量发射（econst，数值截断），
    // 与单元素赋值一致，避免按 .rdata 数组块解释。
    const ast::Expr* append_value_expr =
        ast::expr_at(ctx.program, value_id);
    const bool binary_literal =
        array.element_type == ValueType::Binary &&
        append_value_expr != nullptr &&
        append_value_expr->kind == ast::ExprKind::Array;
    ValueType value_type = ValueType::Int;
    bool deep_copy_value = false;
    bool value_was_owned = false;
    // C22-3-B：类/结构 Owned 临时源在克隆进新元素后须**完整析构**源块
    //（ECL p_owned_class_append / p_owned_struct_append 多一次 `[D41]`；
    // 不能只 MFree，类要调 `_销毁`、结构要析构拥有型字段）。
    bool class_source_owned = false;
    bool struct_source_owned = false;
    std::uint32_t value_bytes = 4;
    if (array.element_is_component) {
        // 组件型对象元素：源 8B {obj,unit} 直接浅拷贝；先压栈暂存，
        // 避免源与本数组别名时扩容移动块（ECL 实测）。
        if (auto status = emit_component_source_pair(
                ctx, value_id, array.element_type_code);
            !status.ok()) {
            return status;
        }
        value_bytes = 8;
    } else {
        if (binary_literal) {
            if (auto status = emit_byteset_literal(ctx, *append_value_expr);
                !status.ok()) {
                return status;
            }
        } else {
            if (auto status = emit_expr(ctx, value_id, 0); !status.ok()) {
                return status;
            }
        }
        // 捕获源所有权（紧随 emit_expr，避免后续发射改写 owner 标志）。
        class_source_owned =
            array.element_is_class &&
            ctx.expr_class_owner == ClassOwner::Owned;
        struct_source_owned =
            array.element_is_struct &&
            ctx.expr_struct_owner == StructOwner::Owned;
        value_type =
            binary_literal ? ValueType::Binary : type_of(ctx, value_id);
        // 文本/字节集元素：新元素永远深拷贝；实参若为本表达式新分配的
        // Owned 临时，则在拷贝完成后释放（ECL A3 实测序列）。
        deep_copy_value =
            (array.element_type == ValueType::Text &&
             value_type == ValueType::Text) ||
            (array.element_type == ValueType::Binary &&
             value_type == ValueType::Binary);
        // 本批（§2）：对象元素同样支持 Owned 临时源（库返回），克隆后释放。
        value_was_owned = false;
        if (array.element_type == ValueType::Text) {
            value_was_owned = ctx.expr_owner == TextOwner::Owned;
        } else if (array.element_type == ValueType::Binary) {
            value_was_owned = ctx.expr_bin_owner == BinOwner::Owned;
        } else if (array.element_type == ValueType::Object) {
            value_was_owned = ctx.expr_object_owner == ObjectOwner::Owned;
        }
        if (array.element_type == ValueType::Statement) {
            // C90-1a：语句型元素是纯值 8B，按 EDX:EAX 压栈（栈内即
            // {lo@+0, hi@+4}），不做 x87 转换。
            if (ctx.expr_all_valid) {
                return common::Status::failure(
                    "codegen: 语句型数组不能追加通用型值（ECL 1.2.5.7 "
                    "语句型↔通用型 ABI 有缺陷，不复刻）");
            }
            if (auto status = emit_value_to_statement(ctx, value_type);
                !status.ok()) {
                return status;
            }
            ctx.emitter.push_r32(Reg::edx);
            ctx.emitter.push_r32(Reg::eax);
            value_bytes = 8;
        } else if (eight_byte_value) {
            emit_value_to_double(ctx, value_type);
            ctx.emitter.sub_r32_imm32(Reg::esp, 8);
            ctx.emitter.fstp_mem64(mem(Reg::esp));
            value_bytes = 8;
        } else if (array.element_type == ValueType::Float) {
            // 小数元素：4B float32 原始位写入新元素槽
            //（ECL `加入成员(fa,4.4)`）。
            emit_value_to_float(ctx, value_type);
            ctx.emitter.push_r32(Reg::eax);
        } else {
            if (value_type == ValueType::Double ||
                value_type == ValueType::Float) {
                emit_value_to_int(ctx, value_type);
            }
            ctx.emitter.push_r32(Reg::eax);
        }
    }
    ctx.emitter.push_r32(Reg::ebx);
    ctx.emitter.push_r32(Reg::esi);
    ctx.emitter.push_r32(Reg::edi);

    // ---- COW：数组块落在 econst 常量区间时先克隆整块到堆（ECL §3.2） ----
    // 守卫在 krnln 内部完成（MOtherHelp(2) → MACopyConstAry：仅当块指针在
    // 常量区间时才 MMalloc+memcpy 并回写槽）。非 const 块（已 owned 的堆块/
    // 定长栈块/调用方块）不受影响，因此可无条件调用。
    const LabelId append_use_malloc = ctx.emitter.create_label();
    const LabelId append_common_tail = ctx.emitter.create_label();
    const LabelId append_finish = ctx.emitter.create_label();
    emit_array_block(ctx, array, Reg::esi);  // COW 前的块指针（可为 0）
    emit_array_slot_address(ctx, array, Reg::eax);
    ctx.emitter.push_r32(Reg::eax);
    ctx.emitter.push_imm32(element_size);  // ECL 传元素宽（文本/字节集 4）
    ctx.emitter.mov_r32_imm32(Reg::eax, 2);
    emit_extern_call(ctx, "_krnl_MOtherHelp");
    ctx.emitter.add_r32_imm32(Reg::esp, 8);
    emit_array_block(ctx, array, Reg::ebx);  // COW 后的块指针（可能已克隆）

    // 扩容策略：owned 堆块（含 COW 刚克隆出的块）走 _krnl_MRealloc 精确
    // 扩容（与 ECL 同路径），避免每次 append 的 MMalloc+整块拷贝+MFree
    // （O(n²)）；空数组/定长栈块/全局定长块/调用方块仍走 MMalloc+拷贝。
    emit_array_owned_load(ctx, array, Reg::ecx);
    ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
    {
        const LabelId append_owned_ready = ctx.emitter.create_label();
        ctx.emitter.jcc_label(Condition::ne, append_owned_ready);
        // 非 owned：COW 若克隆出新块（ebx != esi），新块归本程序所有，
        // 必须登记 owned 才能走 MRealloc，也保证后续清除能释放它。
        ctx.emitter.cmp_r32_r32(Reg::ebx, Reg::esi);
        ctx.emitter.jcc_label(Condition::e, append_owned_ready);
        emit_array_owned_set(ctx, array, 1);
        ctx.emitter.mov_r32_imm32(Reg::ecx, 1);
        ctx.emitter.bind_label(append_owned_ready);
    }
    ctx.emitter.push_r32(Reg::ecx);  // [esp]=owned（跨外部调用保存）

    // 旧块元素总数（空块为 0），按 COW 后的块头现算。
    const LabelId old_done = ctx.emitter.create_label();
    const LabelId old_loop_done = ctx.emitter.create_label();
    const LabelId old_loop = ctx.emitter.create_label();
    ctx.emitter.xor_r32_r32(Reg::edi, Reg::edi);
    ctx.emitter.test_r32_r32(Reg::ebx, Reg::ebx);
    ctx.emitter.jcc_label(Condition::e, old_done);
    ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::ebx));
    ctx.emitter.mov_r32_imm32(Reg::ecx, 1);
    ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.bind_label(old_loop);
    ctx.emitter.cmp_r32_r32(Reg::eax, Reg::edx);
    ctx.emitter.jcc_label(Condition::ae, old_loop_done);
    ctx.emitter.imul_r32_mem(
        Reg::ecx, mem(Reg::ebx, Reg::eax, 4, 4));
    ctx.emitter.inc_r32(Reg::eax);
    ctx.emitter.jmp_label(old_loop);
    ctx.emitter.bind_label(old_loop_done);
    ctx.emitter.mov_r32_r32(Reg::edi, Reg::ecx);
    ctx.emitter.bind_label(old_done);
    // 两条路径共用 esi = 旧块。
    ctx.emitter.mov_r32_r32(Reg::esi, Reg::ebx);

    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));  // owned
    ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
    ctx.emitter.jcc_label(Condition::e, append_use_malloc);
    ctx.emitter.test_r32_r32(Reg::esi, Reg::esi);  // owned=1 但块为空
    ctx.emitter.jcc_label(Condition::e, append_use_malloc);

    // ---- owned 堆块：按精确新大小 _krnl_MRealloc（与 ECL 同路径） ----
    // 新精确大小 = 8 + (old+1)*元素宽，4B 对齐。
    ctx.emitter.mov_r32_r32(Reg::eax, Reg::edi);
    ctx.emitter.inc_r32(Reg::eax);
    ctx.emitter.imul_r32_r32_imm32(Reg::eax, Reg::eax, element_size);
    ctx.emitter.add_r32_imm32(Reg::eax, 8);
    ctx.emitter.add_r32_imm32(Reg::eax, 3);
    ctx.emitter.and_r32_imm32(Reg::eax, 0xFFFFFFFCu);
    // 阶段 2c：多维前移的源元素区（4+4*nDims 起）可能位于“新大小”之外
    // （窄元素时新块会缩容，例如 2 维字节数组缩 3 字节）。直接缩容
    // realloc 会丢失源字节，故按 max(新大小, 旧块大小) 复用；旧块大小 =
    // align4(4 + 4*nDims + old*元素宽)。
    ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esi));  // 旧 nDims
    ctx.emitter.mov_r32_r32(Reg::ecx, Reg::edx);
    ctx.emitter.imul_r32_r32_imm32(Reg::ecx, Reg::ecx, 4);
    ctx.emitter.add_r32_imm32(Reg::ecx, 4);
    ctx.emitter.mov_r32_r32(Reg::edx, Reg::edi);
    ctx.emitter.imul_r32_r32_imm32(Reg::edx, Reg::edx, element_size);
    ctx.emitter.add_r32_r32(Reg::ecx, Reg::edx);
    ctx.emitter.add_r32_imm32(Reg::ecx, 3);
    ctx.emitter.and_r32_imm32(Reg::ecx, 0xFFFFFFFCu);
    const LabelId append_size_ready = ctx.emitter.create_label();
    ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
    ctx.emitter.jcc_label(Condition::ae, append_size_ready);
    ctx.emitter.mov_r32_r32(Reg::eax, Reg::ecx);
    ctx.emitter.bind_label(append_size_ready);
    ctx.emitter.push_r32(Reg::eax);
    ctx.emitter.push_r32(Reg::esi);
    emit_heap_call(ctx, "_krnl_MRealloc");
    ctx.emitter.add_r32_imm32(Reg::esp, 8);
    ctx.emitter.mov_r32_r32(Reg::ebx, Reg::eax);
    // 失败安全：MRealloc 返回 NULL 时旧块（头/元素）完全未改动，保留槽与
    // owned，不写新元素、不释放旧块（无 double-free）。
    ctx.emitter.test_r32_r32(Reg::ebx, Reg::ebx);
    ctx.emitter.jcc_label(Condition::e, append_finish);

    // 成功后才写块头（nDims=1, dim[0]=old+1）；旧维数从新块读出。
    ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::ebx));  // 旧维数
    ctx.emitter.mov_mem_imm32(mem(Reg::ebx), 1);
    ctx.emitter.mov_r32_r32(Reg::eax, Reg::edi);
    ctx.emitter.inc_r32(Reg::eax);
    ctx.emitter.mov_mem_r32(mem(Reg::ebx, 4), Reg::eax);
    {
        // 多维：旧元素区起点 = 4+4*nDims，前移到 +8。源偏移 > 目的，
        // 正向复制安全。阶段 2c：按**字节**逐字节前移，字节数组奇数长度
        // 不得按 4B 单位读写（会越界/下溢）。
        const LabelId append_no_move = ctx.emitter.create_label();
        const LabelId append_move_loop = ctx.emitter.create_label();
        ctx.emitter.cmp_r32_imm32(Reg::edx, 1);
        ctx.emitter.jcc_label(Condition::be, append_no_move);
        ctx.emitter.imul_r32_r32_imm32(Reg::esi, Reg::edi, element_size);
        ctx.emitter.test_r32_r32(Reg::esi, Reg::esi);
        ctx.emitter.jcc_label(Condition::e, append_no_move);
        ctx.emitter.lea_r32_mem(Reg::ecx, mem(Reg::ebx, Reg::edx, 4, 4));
        ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, 8));
        ctx.emitter.bind_label(append_move_loop);
        ctx.emitter.movzx_r32_m8(Reg::eax, mem(Reg::ecx));
        ctx.emitter.mov_m8_r8(mem(Reg::edx), Reg8::al);
        ctx.emitter.inc_r32(Reg::ecx);
        ctx.emitter.inc_r32(Reg::edx);
        ctx.emitter.dec_r32(Reg::esi);
        ctx.emitter.jcc_label(Condition::ne, append_move_loop);
        ctx.emitter.bind_label(append_no_move);
    }
    // edi = 旧元素数（= 已写入的 dim[0] - 1），供公共尾部定位块尾。
    ctx.emitter.mov_r32_mem(Reg::edi, mem(Reg::ebx, 4));
    ctx.emitter.dec_r32(Reg::edi);
    ctx.emitter.jmp_label(append_common_tail);

    // ---- 非 owned（空/定长/全局/数组参数）：MMalloc + 拷贝 ----
    ctx.emitter.bind_label(append_use_malloc);
    ctx.emitter.mov_r32_r32(Reg::eax, Reg::edi);
    ctx.emitter.inc_r32(Reg::eax);
    ctx.emitter.imul_r32_r32_imm32(Reg::eax, Reg::eax, element_size);
    ctx.emitter.add_r32_imm32(Reg::eax, 8);
    ctx.emitter.add_r32_imm32(Reg::eax, 3);
    ctx.emitter.and_r32_imm32(Reg::eax, 0xFFFFFFFCu);
    ctx.emitter.push_r32(Reg::eax);
    emit_heap_call(ctx, "_krnl_MMalloc");
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
    ctx.emitter.mov_r32_r32(Reg::ebx, Reg::eax);

    ctx.emitter.mov_mem_imm32(mem(Reg::ebx), 1);
    ctx.emitter.mov_r32_r32(Reg::eax, Reg::edi);
    ctx.emitter.inc_r32(Reg::eax);
    ctx.emitter.mov_mem_r32(mem(Reg::ebx, 4), Reg::eax);

    // 拷贝旧元素数据。
    const LabelId append_copy_done = ctx.emitter.create_label();
    const LabelId append_copy_loop = ctx.emitter.create_label();
    const LabelId append_no_copy = ctx.emitter.create_label();
    ctx.emitter.test_r32_r32(Reg::esi, Reg::esi);
    ctx.emitter.jcc_label(Condition::e, append_no_copy);
    ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esi));
    ctx.emitter.lea_r32_mem(Reg::esi, mem(Reg::esi, Reg::edx, 4, 4));
    ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, 8));
    ctx.emitter.mov_r32_r32(Reg::ecx, Reg::edi);
    ctx.emitter.imul_r32_r32_imm32(Reg::ecx, Reg::ecx, element_size);
    ctx.emitter.bind_label(append_copy_loop);
    ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
    ctx.emitter.jcc_label(Condition::e, append_copy_done);
    ctx.emitter.movzx_r32_m8(Reg::eax, mem(Reg::esi));
    ctx.emitter.mov_m8_r8(mem(Reg::edx), Reg8::al);
    ctx.emitter.inc_r32(Reg::esi);
    ctx.emitter.inc_r32(Reg::edx);
    ctx.emitter.dec_r32(Reg::ecx);
    ctx.emitter.jmp_label(append_copy_loop);
    ctx.emitter.bind_label(append_copy_done);
    ctx.emitter.bind_label(append_no_copy);

    if (auto status = emit_release_owned(ctx, array); !status.ok()) {
        return status;
    }
    // fallthrough -> append_common_tail（仅 malloc 路径释放旧块）

    // 两条路径汇合：把新元素写到块尾，回写槽指针与 owned。
    ctx.emitter.bind_label(append_common_tail);
    ctx.emitter.mov_r32_r32(Reg::eax, Reg::edi);
    ctx.emitter.imul_r32_r32_imm32(Reg::eax, Reg::eax, element_size);
    ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, 8));
    ctx.emitter.add_r32_r32(Reg::edx, Reg::eax);
    // 栈：value 在 +16（owned、edi、esi、ebx 各 4B）。
    if (array.element_is_class) {
        // W20c2（本批）：新元素对象块独立分配并深拷贝（不调用 `_初始化`）。
        ctx.emitter.push_r32(Reg::edx);  // 元素槽（value 移到 +20）
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 20));
        if (auto status =
                emit_clone_class_element_eax(ctx, *array.element_class);
            !status.ok()) {
            return status;
        }
        ctx.emitter.pop_r32(Reg::edx);
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    } else if (array.element_is_struct) {
        // D25：新元素块独立分配并深拷贝（ECL 实测：加入成员(struct) 后改
        // 源不影响新元素）。
        if (array.element_struct == nullptr) {
            return common::Status::failure(
                "codegen: 结构元素数组缺少元素布局");
        }
        ctx.emitter.push_r32(Reg::edx);  // 元素槽（value 移到 +20）
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 20));
        if (auto status =
                emit_clone_struct_element_eax(ctx, *array.element_struct);
            !status.ok()) {
            return status;
        }
        ctx.emitter.pop_r32(Reg::edx);
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    } else if (array.element_type == ValueType::Variant) {
        // Variant 元素：新元素是独立 16B 块，VariantCopy 深拷贝源值，
        // 元素槽只存 4B 指针（ECL p_vararr3 OBJ）。
        ctx.emitter.push_r32(Reg::edx);  // 元素槽（value 移到 +20）
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 20));
        emit_variant_copy_new_from(ctx, Reg::eax);
        ctx.emitter.pop_r32(Reg::edx);
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    } else if (array.element_type == ValueType::Object) {
        // 本批（§2）：对象新元素是独立 8B 块 ← ObjCopy(源)（AddRef），
        // 绝不浅存源块指针（ECL objarr_append OBJ）。
        ctx.emitter.push_r32(Reg::edx);  // 元素槽（value 移到 +20）
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 20));
        emit_object_copy_new_from(ctx, Reg::eax);
        ctx.emitter.pop_r32(Reg::edx);
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    } else if (deep_copy_value) {
        // ECL §3.2：新元素**永远深拷贝**（即使实参是 Owned 临时串/块）。
        ctx.emitter.push_r32(Reg::edx);  // 元素地址（value 移到 +20）
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 20));
        const LabelId append_null = ctx.emitter.create_label();
        const LabelId append_copied = ctx.emitter.create_label();
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, append_null);
        if (array.element_type == ValueType::Text) {
            emit_text_deep_copy_eax(ctx);
        } else {
            emit_bin_deep_copy_eax(ctx);
        }
        ctx.emitter.jmp_label(append_copied);
        ctx.emitter.bind_label(append_null);
        ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.bind_label(append_copied);
        ctx.emitter.pop_r32(Reg::edx);  // 元素地址
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    } else if (array.element_is_component) {
        // 8B 浅拷贝 {obj@+0, unit@+4}；不深拷贝、不释放元素对象。
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 20));
        ctx.emitter.mov_mem_r32(mem(Reg::edx, 4), Reg::eax);
    } else if (array.element_type == ValueType::Statement) {
        // C90-1a：8B 值直写 {lo@+0, hi@+4}。
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 20));
        ctx.emitter.mov_mem_r32(mem(Reg::edx, 4), Reg::eax);
    } else if (eight_byte_value) {
        ctx.emitter.fld_mem64(mem(Reg::esp, 16));
        ctx.emitter.fstp_mem64(mem(Reg::edx));
    } else {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));
        // 阶段 2c：窄元素只写低 8/16 位（ECL 追加同样截断）。
        if (element_size == 1) {
            ctx.emitter.mov_m8_r8(mem(Reg::edx), Reg8::al);
        } else if (element_size == 2) {
            ctx.emitter.mov_m16_r16(mem(Reg::edx), Reg16::ax);
        } else {
            ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
        }
    }

    emit_array_store_block(ctx, array, Reg::ebx);
    emit_array_owned_set(ctx, array, 1);

    ctx.emitter.bind_label(append_finish);
    // C22-3-B：Owned 类/结构临时源克隆完成后完整析构源块（ECL 实测多一次
    // `_销毁`/字段析构）。MRealloc 失败提前跳到这里时源块同样归本表达式，
    // 一并析构；源块与新元素块无别名（克隆另行分配）。
    if (class_source_owned) {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));
        if (auto status = emit_destroy_class_element_block(
                ctx, *array.element_class, Reg::eax);
            !status.ok()) {
            return status;
        }
    } else if (struct_source_owned) {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));
        if (auto status = emit_destroy_struct_element_block(
                ctx, *array.element_struct, Reg::eax);
            !status.ok()) {
            return status;
        }
    }
    // ECL A3：Owned 实参（连接/库返回等临时串/块）在深拷贝后被释放。
    if (deep_copy_value && value_was_owned) {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));
        if (array.element_type == ValueType::Text) {
            emit_text_free_eax(ctx);
        } else {
            emit_bin_free_eax(ctx);
        }
    } else if (array.element_type == ValueType::Object && value_was_owned) {
        // 本批（§2）：Owned 对象临时源克隆进新元素后释放（ObjClear+MFree）。
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));
        emit_object_clear_free(ctx, Reg::eax);
    }
    // owned 在 ebx/esi/edi 保存**之后**入栈（栈顶），必须在 pop 之前
    // 丢弃，否则三次 pop 会错位（EDI←owned、ESI←旧 EDI、EBX←旧 ESI），
    // 破坏 callee-saved 寄存器。ECL 同样先释放 owned 临时值再收尾。
    ctx.emitter.add_r32_imm32(Reg::esp, 4);  // owned
    ctx.emitter.pop_r32(Reg::edi);
    ctx.emitter.pop_r32(Reg::esi);
    ctx.emitter.pop_r32(Reg::ebx);
    ctx.emitter.add_r32_imm32(Reg::esp, value_bytes);
    return {};
}

// 清除数组(array)：逐元素释放文本/字节集元素后释放堆块（若有），
// 变量槽重置为 econst 常量空数组头 {1,0}（ECL §3.3）。
}  // namespace

// class-model 2a：暴露给 method_codegen 的类对象构造入口（局部类堆块）。
// 语义同内部 emit_class_element_construct_fields：ebx = 已清零对象块。
common::Status emit_class_object_construct_fields(Context& ctx,
                                                  const ClassLayout& element) {
    return emit_class_element_construct_fields(ctx, element);
}
common::Status emit_destroy_indirect_array_elements_from(
    Context& ctx, const StructLayout* element_struct,
    const ClassLayout* element_class, Reg block_reg, Reg from_reg) {
    X86Emitter& e = ctx.emitter;
    const LabelId done = e.create_label();
    const LabelId count_loop = e.create_label();
    const LabelId count_done = e.create_label();
    const LabelId elem_loop = e.create_label();
    const LabelId elem_done = e.create_label();
    const LabelId skip_elem = e.create_label();
    e.push_r32(Reg::ebx);
    e.push_r32(Reg::esi);
    e.push_r32(Reg::edi);
    e.push_r32(from_reg);  // [esp] = 起始下标
    e.mov_r32_r32(Reg::ebx, block_reg);
    e.test_r32_r32(Reg::ebx, Reg::ebx);
    e.jcc_label(Condition::e, done);
    // edi = 元素总数；edx = nDims。
    e.mov_r32_mem(Reg::edx, mem(Reg::ebx));
    e.mov_r32_imm32(Reg::edi, 1);
    e.xor_r32_r32(Reg::eax, Reg::eax);
    e.bind_label(count_loop);
    e.cmp_r32_r32(Reg::eax, Reg::edx);
    e.jcc_label(Condition::ae, count_done);
    e.imul_r32_mem(Reg::edi, mem(Reg::ebx, Reg::eax, 4, 4));
    e.inc_r32(Reg::eax);
    e.jmp_label(count_loop);
    e.bind_label(count_done);
    e.test_r32_r32(Reg::edx, Reg::edx);
    e.jcc_label(Condition::e, done);
    e.lea_r32_mem(Reg::esi, mem(Reg::ebx, Reg::edx, 4, 4));
    e.bind_label(elem_loop);
    e.mov_r32_mem(Reg::ecx, mem(Reg::esp));
    e.cmp_r32_r32(Reg::ecx, Reg::edi);
    e.jcc_label(Condition::ae, elem_done);
    e.mov_r32_mem(Reg::eax, mem(Reg::esi, Reg::ecx, 4, 0));
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, skip_elem);
    // B101：元素槽可能已被 `强制交换变量` 写成整数/异型指针；只析构本进程
    // 堆块，其余跳过（ECL 对结构/类元素被写整数不产生堆损坏）。
    if (ctx.force_xchg_var_used) {
        emit_heap_valid_gate_eax(ctx, skip_elem);
    }
    if (element_class != nullptr) {
        if (auto status = emit_destroy_class_element_block(
                ctx, *element_class, Reg::eax);
            !status.ok()) {
            return status;
        }
    } else {
        if (auto status = emit_destroy_struct_element_block(
                ctx, *element_struct, Reg::eax);
            !status.ok()) {
            return status;
        }
    }
    e.bind_label(skip_elem);
    e.inc_mem(mem(Reg::esp));
    e.jmp_label(elem_loop);
    e.bind_label(elem_done);
    e.bind_label(done);
    e.add_r32_imm32(Reg::esp, 4);
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebx);
    return {};
}

// 克隆 eax 中的**单个**结构元素块（可为 0）到新块；eax = 新块（源 0 → 0）。
// 先整块复制，再递归克隆拥有型字段（文本/字节集/嵌套/成员数组）。
// 元素型支持库对象（from_support_element，docs/reference/
// clone-ownership-probe.md §4.1）：ECL 不复制原始元素块，而是 MMalloc 新
// 元素块 + 清零 + 库 bit7 复制命令（CopyConstructor(new, src)）；此处按
// 同一语义发射，禁止原始块拷贝（否则内部句柄被两块共享、析构两次）。
common::Status emit_clone_struct_element_eax(Context& ctx,
                                             const StructLayout& element) {
    X86Emitter& e = ctx.emitter;
    const LabelId empty = e.create_label();
    const LabelId done = e.create_label();
    auto plan = support_element_clone_plan(element);
    if (!plan.ok()) return plan.status();
    if (plan.value()) {
        e.test_r32_r32(Reg::eax, Reg::eax);
        e.jcc_label(Condition::e, empty);
        e.push_r32(Reg::eax);  // 源块
        e.push_imm32(element.size);
        emit_heap_call(ctx, "_krnl_MMalloc");
        e.add_r32_imm32(Reg::esp, 4);
        e.push_r32(Reg::eax);  // [esp]=新块，+4=源块
        emit_clear_block(ctx, Reg::eax, element.size);
        e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 4));  // 源块
        if (auto status =
                emit_support_copy_call(ctx, element, Reg::eax, Reg::ecx);
            !status.ok()) {
            return status;
        }
        e.mov_r32_mem(Reg::eax, mem(Reg::esp));  // 新块
        e.add_r32_imm32(Reg::esp, 8);
        e.jmp_label(done);
        e.bind_label(empty);
        e.xor_r32_r32(Reg::eax, Reg::eax);
        e.bind_label(done);
        return {};
    }
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, empty);
    e.push_r32(Reg::eax);  // 源块
    e.push_imm32(element.size);
    emit_heap_call(ctx, "_krnl_MMalloc");
    e.add_r32_imm32(Reg::esp, 4);
    e.push_r32(Reg::eax);  // 新块
    e.mov_r32_r32(Reg::edx, Reg::eax);
    e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));  // 源块
    emit_struct_copy(ctx, element.size);
    e.push_r32(Reg::ebx);
    e.push_r32(Reg::esi);
    // 栈：[esp]=esi_old，+4=ebx_old，+8=新块，+12=源块。
    e.mov_r32_mem(Reg::ebx, mem(Reg::esp, 8));
    e.mov_r32_mem(Reg::esi, mem(Reg::esp, 12));
    {
        std::vector<std::uint32_t> class_path;
        if (auto status = emit_owned_fields_clone_fields(
                ctx, element.fields, 0, class_path);
            !status.ok()) {
            return status;
        }
    }
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebx);
    e.mov_r32_mem(Reg::eax, mem(Reg::esp));
    e.add_r32_imm32(Reg::esp, 8);
    e.jmp_label(done);
    e.bind_label(empty);
    e.xor_r32_r32(Reg::eax, Reg::eax);
    e.bind_label(done);
    return {};
}

// W20c2c：克隆 eax 中的类元素对象块（可为 0）到新块；eax = 新块（源 0 →
// 0）。ECL 实测类整体赋值深拷贝元素对象但不重新调用 `_初始化`，因此这里
// 只整块复制（含 +0 运行期类编号）并递归克隆拥有型字段。
// 继承协变：静态元素类是基类 T 时，源对象可能是派生类 S；按源块 +0
// 运行期类编号分派，按 S 的布局/大小复制并克隆 S 的拥有型字段，元素槽
// 仍按 T 的 4B 指针宽度存放（与 ECL 实测一致）。
common::Status emit_clone_class_element_eax(Context& ctx,
                                            const ClassLayout& element) {
    X86Emitter& e = ctx.emitter;
    struct Branch {
        const ClassLayout* cls = nullptr;
        LabelId label = 0;
    };
    std::vector<Branch> branches;
    branches.push_back(Branch{&element, e.create_label()});
    for (const ClassLayout& candidate : ctx.data_layout.classes) {
        if (candidate.type_code == element.type_code) continue;
        if (!candidate.derived_from(element.type_code)) continue;
        branches.push_back(Branch{&candidate, e.create_label()});
    }
    const LabelId empty = e.create_label();
    const LabelId done = e.create_label();
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, empty);
    e.mov_r32_mem(Reg::ecx, mem(Reg::eax));  // +0 运行期类编号
    for (std::size_t i = 1; i < branches.size(); ++i) {
        emit_class_identity_cmp(ctx, Reg::ecx, *branches[i].cls);
        e.jcc_label(Condition::e, branches[i].label);
    }
    e.jmp_label(branches[0].label);
    for (const Branch& branch : branches) {
        e.bind_label(branch.label);
        e.push_r32(Reg::eax);  // 源对象块
        e.push_imm32(branch.cls->size);
        emit_heap_call(ctx, "_krnl_MMalloc");
        e.add_r32_imm32(Reg::esp, 4);
        e.push_r32(Reg::eax);  // 新对象块
        e.mov_r32_r32(Reg::edx, Reg::eax);
        e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));  // 源对象块
        emit_struct_copy(ctx, branch.cls->size);
        e.push_r32(Reg::ebx);
        e.push_r32(Reg::esi);
        // 栈：[esp]=esi_old，+4=ebx_old，+8=新块，+12=源块。
        e.mov_r32_mem(Reg::ebx, mem(Reg::esp, 8));
        e.mov_r32_mem(Reg::esi, mem(Reg::esp, 12));
        std::vector<std::uint32_t> class_path;
        if (auto status = emit_owned_fields_clone_fields(
                ctx, branch.cls->fields, 0, class_path);
            !status.ok()) {
            return status;
        }
        e.pop_r32(Reg::esi);
        e.pop_r32(Reg::ebx);
        e.mov_r32_mem(Reg::eax, mem(Reg::esp));
        e.add_r32_imm32(Reg::esp, 8);
        e.jmp_label(done);
    }
    e.bind_label(empty);
    e.xor_r32_r32(Reg::eax, Reg::eax);
    e.bind_label(done);
    return {};
}

// 克隆 eax 中的间接元素数组块（结构/类元素，可为 0）到新块；eax = 新块
//（源 0 → 0）。新块头沿用源块的运行期 nDims/dims；逐元素 allocate + clone。
common::Status emit_destroy_struct_element_block(Context& ctx,
                                                 const StructLayout& element,
                                                 Reg block_reg) {
    X86Emitter& e = ctx.emitter;
    const LabelId done = e.create_label();
    e.push_r32(Reg::ebx);
    e.test_r32_r32(block_reg, block_reg);
    e.jcc_label(Condition::e, done);
    e.push_r32(block_reg);  // [esp] = 元素块
    e.push_r32(Reg::ebx);
    e.mov_r32_r32(Reg::ebx, block_reg);
    if (auto status = emit_struct_destroy_for_layout(
            ctx, element, Reg::ebx, false);
        !status.ok()) {
        return status;
    }
    ast::Ref lifecycle_ref;
    if (support_element_lifecycle(ctx, element, false, lifecycle_ref)) {
        if (auto status = emit_support_lifecycle_call(
                ctx, element, Reg::ebx, false);
            !status.ok()) {
            return status;
        }
    }
    e.pop_r32(Reg::ebx);
    e.mov_r32_mem(Reg::eax, mem(Reg::esp));
    e.push_r32(Reg::eax);
    emit_heap_call(ctx, "_krnl_MFree");
    e.add_r32_imm32(Reg::esp, 4);
    e.add_r32_imm32(Reg::esp, 4);  // 元素块
    e.bind_label(done);
    e.pop_r32(Reg::ebx);
    return {};
}

// W20c2c：释放 block_reg 中的单个类元素对象块（0 安全跳过）。ECL 实测
// 元素析构顺序：元素 `_销毁`（派生 → 基）→ 释放拥有型字段 → MFree。
common::Status emit_destroy_class_element_block(Context& ctx,
                                                const ClassLayout& element,
                                                Reg block_reg) {
    X86Emitter& e = ctx.emitter;
    // 继承协变：基类元素数组可能持有派生对象。按块 +0 运行期类编号分派，
    // 调用实际类的 `_销毁` 链并释放实际类字段（ECL 实测：基数组持子对象
    // 退出时输出“子销毁/基销毁”，不是只调用静态基类析构）。
    struct Branch {
        const ClassLayout* cls = nullptr;
        LabelId label = 0;
    };
    std::vector<Branch> branches;
    branches.push_back(Branch{&element, e.create_label()});
    for (const ClassLayout& candidate : ctx.data_layout.classes) {
        if (candidate.type_code == element.type_code) continue;
        if (!candidate.derived_from(element.type_code)) continue;
        branches.push_back(Branch{&candidate, e.create_label()});
    }
    const LabelId done = e.create_label();
    const LabelId free_block = e.create_label();
    e.push_r32(Reg::ebx);
    e.test_r32_r32(block_reg, block_reg);
    e.jcc_label(Condition::e, done);
    e.push_r32(block_reg);  // [esp] = 元素对象块
    e.push_r32(Reg::ebx);   // [esp]=ebx_old、+4=元素块
    e.mov_r32_r32(Reg::eax, block_reg);
    e.mov_r32_mem(Reg::ecx, mem(Reg::eax));
    for (std::size_t i = 1; i < branches.size(); ++i) {
        emit_class_identity_cmp(ctx, Reg::ecx, *branches[i].cls);
        e.jcc_label(Condition::e, branches[i].label);
    }
    e.jmp_label(branches[0].label);
    for (const Branch& branch : branches) {
        e.bind_label(branch.label);
        e.mov_r32_mem(Reg::ebx, mem(Reg::esp, 4));  // 元素对象块
        for (const ClassLayout* item :
             class_dtor_lineage(ctx, *branch.cls)) {
            if (item->dtor_tag == 0) continue;
            // class-model 2a：`_销毁` 不保存 EBX，每次调用前从栈重载。
            e.mov_r32_mem(Reg::ebx, mem(Reg::esp, 4));
            if (auto status = emit_class_lifecycle_call_ptr(
                    ctx, item->dtor_tag, Reg::ebx, false);
                !status.ok()) {
                return status;
            }
        }
        // 拥有型字段析构同样假定 ebx = 元素对象块；最后一次 dtor 已改 EBX。
        e.mov_r32_mem(Reg::ebx, mem(Reg::esp, 4));
        std::vector<std::uint32_t> class_path;
        if (auto status = emit_owned_fields_destroy_fields(
                ctx, branch.cls->fields, 0, class_path);
            !status.ok()) {
            return status;
        }
        e.jmp_label(free_block);
    }
    e.bind_label(free_block);
    e.pop_r32(Reg::ebx);
    e.mov_r32_mem(Reg::eax, mem(Reg::esp));
    e.push_r32(Reg::eax);
    emit_heap_call(ctx, "_krnl_MFree");
    e.add_r32_imm32(Reg::esp, 4);
    e.add_r32_imm32(Reg::esp, 4);  // 元素对象块
    e.bind_label(done);
    e.pop_r32(Reg::ebx);
    return {};
}

// ---------- 支持库元素型对象生命周期 / Variant 16B 块 ----------
// 定义见 Variant/生命周期辅助小节；数组构造/析构与局部变量序言/尾声使用。
common::Status emit_release_temp_struct_roots(Context& ctx, std::size_t keep, std::uint32_t extra_slots) {
    const std::size_t count = ctx.temp_struct_roots.size() - keep;
    for (std::size_t i = count; i-- > 0;) {
        const std::size_t slot = extra_slots + (count - 1 - i);
        ctx.emitter.mov_r32_mem(
            Reg::eax, mem(Reg::esp, static_cast<std::int32_t>(slot * 4)));
        const StructLayout* layout = ctx.temp_struct_roots[keep + i].layout;
        if (auto status =
                emit_destroy_struct_element_block(ctx, *layout, Reg::eax);
            !status.ok()) {
            return status;
        }
    }
    // extra_slots 非 0 时栈顶是被保护的结果值（位于根之上），调用方
    // 负责在取回结果后一次性调整 esp，这里不能动栈。
    if (extra_slots == 0 && count != 0) {
        ctx.emitter.add_r32_imm32(
            Reg::esp, static_cast<std::uint32_t>(count * 4));
    }
    ctx.temp_struct_roots.resize(keep);
    return {};
}

// 克隆 eax 中的数组块（可为 0）到新的堆块；结果仍在 eax（源为 0 时 0）。
// 新块头沿用源块的**运行期**头（维数/维长可与声明不同，满足整赋值改变
// 目标维数）；文本元素逐元素深拷贝，其余元素整块字节拷贝。
// element_struct / element_class 非空（D25 结构/类元素）时逐元素分配
// 独立块并递归克隆。保留 ebx/esi/edi；调用方拥有返回的新堆块。
common::Status emit_clone_array_block_eax(
    Context& ctx, std::uint32_t element_size, ValueType element_type,
    const StructLayout* element_struct, const ClassLayout* element_class) {
    if (element_struct != nullptr || element_class != nullptr) {
        return emit_clone_indirect_array_block_eax(ctx, element_struct,
                                                   element_class);
    }
    X86Emitter& e = ctx.emitter;
    const LabelId empty = e.create_label();
    const LabelId count_loop = e.create_label();
    const LabelId count_done = e.create_label();
    const LabelId header_loop = e.create_label();
    const LabelId header_done = e.create_label();
    const LabelId done = e.create_label();

    e.push_r32(Reg::ebx);
    e.push_r32(Reg::esi);
    e.push_r32(Reg::edi);
    e.push_r32(Reg::eax);  // [esp] = 源块
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, empty);

    // esi = nDims；edi = 元素总数（各维相乘）。
    e.mov_r32_r32(Reg::ebx, Reg::eax);
    e.mov_r32_mem(Reg::esi, mem(Reg::ebx));
    e.mov_r32_imm32(Reg::edi, 1);
    e.xor_r32_r32(Reg::eax, Reg::eax);
    e.bind_label(count_loop);
    e.cmp_r32_r32(Reg::eax, Reg::esi);
    e.jcc_label(Condition::ae, count_done);
    e.imul_r32_mem(Reg::edi, mem(Reg::ebx, Reg::eax, 4, 4));
    e.inc_r32(Reg::eax);
    e.jmp_label(count_loop);
    e.bind_label(count_done);

    // 新块大小 = 4 + 4*nDims + 元素数*元素宽，4B 对齐。
    e.mov_r32_r32(Reg::eax, Reg::edi);
    e.imul_r32_r32_imm32(Reg::eax, Reg::eax, element_size);
    e.lea_r32_mem(Reg::eax, mem(Reg::eax, Reg::esi, 4, 4));
    e.add_r32_imm32(Reg::eax, 3);
    e.and_r32_imm32(Reg::eax, 0xFFFFFFFCu);
    e.push_r32(Reg::eax);
    emit_heap_call(ctx, "_krnl_MMalloc");
    e.add_r32_imm32(Reg::esp, 4);
    e.push_r32(Reg::eax);  // [esp] = 新块基址，[esp+4] = 源块

    // 先复制块头与维长（4 + 4*nDims 字节），再按元素类型处理元素区。
    e.mov_r32_r32(Reg::ecx, Reg::esi);
    e.imul_r32_r32_imm32(Reg::ecx, Reg::ecx, 4);
    e.add_r32_imm32(Reg::ecx, 4);
    e.mov_r32_r32(Reg::edx, Reg::eax);          // 目标游标
    e.mov_r32_mem(Reg::ebx, mem(Reg::esp, 4));  // 源游标
    e.bind_label(header_loop);
    e.test_r32_r32(Reg::ecx, Reg::ecx);
    e.jcc_label(Condition::e, header_done);
    e.movzx_r32_m8(Reg::eax, mem(Reg::ebx));
    e.mov_m8_r8(mem(Reg::edx), Reg8::al);
    e.inc_r32(Reg::ebx);
    e.inc_r32(Reg::edx);
    e.dec_r32(Reg::ecx);
    e.jmp_label(header_loop);
    e.bind_label(header_done);

    if (element_type == ValueType::Object) {
        // 内建 `对象` 元素：每个元素是独立 8B 块，逐元素 ObjCopy 克隆
        //（AddRef 源引用后写入目标元素槽）。
        const LabelId obj_loop = e.create_label();
        const LabelId obj_done = e.create_label();
        e.xor_r32_r32(Reg::ecx, Reg::ecx);
        e.bind_label(obj_loop);
        e.cmp_r32_r32(Reg::ecx, Reg::edi);
        e.jcc_label(Condition::ae, obj_done);
        e.mov_r32_mem(Reg::eax, mem(Reg::ebx, Reg::ecx, 4, 0));
        e.push_r32(Reg::ecx);
        emit_object_copy_new_from(ctx, Reg::eax);
        e.pop_r32(Reg::ecx);
        e.mov_r32_mem(Reg::edx, mem(Reg::esp));  // 新块基址
        e.lea_r32_mem(Reg::edx, mem(Reg::edx, Reg::esi, 4, 4));
        e.mov_mem_r32(mem(Reg::edx, Reg::ecx, 4, 0), Reg::eax);
        e.inc_r32(Reg::ecx);
        e.jmp_label(obj_loop);
        e.bind_label(obj_done);
    } else if (element_type == ValueType::Variant) {
        // Variant 元素：每个元素是独立 16B 块，逐元素 VariantCopy 克隆。
        const LabelId var_loop = e.create_label();
        const LabelId var_done = e.create_label();
        e.xor_r32_r32(Reg::ecx, Reg::ecx);
        e.bind_label(var_loop);
        e.cmp_r32_r32(Reg::ecx, Reg::edi);
        e.jcc_label(Condition::ae, var_done);
        e.mov_r32_mem(Reg::eax, mem(Reg::ebx, Reg::ecx, 4, 0));
        e.push_r32(Reg::ecx);
        emit_variant_copy_new_from(ctx, Reg::eax);
        e.pop_r32(Reg::ecx);
        e.mov_r32_mem(Reg::edx, mem(Reg::esp));  // 新块基址
        e.lea_r32_mem(Reg::edx, mem(Reg::edx, Reg::esi, 4, 4));
        e.mov_mem_r32(mem(Reg::edx, Reg::ecx, 4, 0), Reg::eax);
        e.inc_r32(Reg::ecx);
        e.jmp_label(var_loop);
        e.bind_label(var_done);
    } else if (element_type == ValueType::Text ||
        element_type == ValueType::Binary) {
        // 文本/字节集元素：eax = 源元素指针，深拷贝后写目标元素槽
        // （元素恒归数组块独占，复制数组必须逐元素深拷贝）。
        const LabelId text_loop = e.create_label();
        const LabelId text_done = e.create_label();
        e.xor_r32_r32(Reg::ecx, Reg::ecx);
        e.bind_label(text_loop);
        e.cmp_r32_r32(Reg::ecx, Reg::edi);
        e.jcc_label(Condition::ae, text_done);
        e.mov_r32_mem(Reg::eax, mem(Reg::ebx, Reg::ecx, 4, 0));
        e.push_r32(Reg::ecx);
        if (element_type == ValueType::Text) {
            emit_text_deep_copy_eax(ctx);
        } else {
            emit_bin_deep_copy_eax(ctx);
        }
        e.pop_r32(Reg::ecx);
        e.mov_r32_mem(Reg::edx, mem(Reg::esp));  // 新块基址
        e.lea_r32_mem(Reg::edx, mem(Reg::edx, Reg::esi, 4, 4));
        e.mov_mem_r32(mem(Reg::edx, Reg::ecx, 4, 0), Reg::eax);
        e.inc_r32(Reg::ecx);
        e.jmp_label(text_loop);
        e.bind_label(text_done);
    } else {
        // 其余元素：整块字节拷贝（元素区已从游标处开始）。
        const LabelId copy_loop = e.create_label();
        const LabelId copy_done = e.create_label();
        e.mov_r32_r32(Reg::ecx, Reg::edi);
        e.imul_r32_r32_imm32(Reg::ecx, Reg::ecx, element_size);
        e.bind_label(copy_loop);
        e.test_r32_r32(Reg::ecx, Reg::ecx);
        e.jcc_label(Condition::e, copy_done);
        e.movzx_r32_m8(Reg::eax, mem(Reg::ebx));
        e.mov_m8_r8(mem(Reg::edx), Reg8::al);
        e.inc_r32(Reg::ebx);
        e.inc_r32(Reg::edx);
        e.dec_r32(Reg::ecx);
        e.jmp_label(copy_loop);
        e.bind_label(copy_done);
    }

    e.mov_r32_mem(Reg::eax, mem(Reg::esp));
    e.add_r32_imm32(Reg::esp, 4);  // 丢弃新块槽
    e.jmp_label(done);
    e.bind_label(empty);
    e.xor_r32_r32(Reg::eax, Reg::eax);
    e.bind_label(done);
    e.add_r32_imm32(Reg::esp, 4);  // 丢弃源块槽
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebx);
    return {};
}

// 释放 block_reg 中的数组块（0 安全跳过）。文本/字节集元素按运行期维数
// 求元素总数并逐个 _krnl_MFree（econst 元素由 MFree 常量守卫跳过），最后
// 释放块本身；调用方负责清零槽。
// element_struct / element_class 非空（D25 结构/类元素）时逐元素递归
// 析构 + MFree 元素块。保留 ebx/esi/edi；不要求 block_reg 在调用后有效。
common::Status emit_free_array_block(Context& ctx, Reg block_reg,
                                     ValueType element_type,
                                     std::uint32_t element_size,
                                     const StructLayout* element_struct,
                                     const ClassLayout* element_class,
                                     bool safe_elements) {
    if (element_struct != nullptr || element_class != nullptr) {
        return emit_destroy_indirect_array_block(ctx, element_struct,
                                                 element_class, block_reg);
    }
    // B101：含 `强制交换变量` 的方法里，文本/字节集元素槽可能已是整数或
    // 异型指针（ECL 编译/运行均成功）；元素释放统一走 HeapValidate 门控。
    safe_elements = safe_elements || ctx.force_xchg_var_used;
    (void)element_size;  // 块释放不依赖元素宽；指针元素步长恒为 4B。
    X86Emitter& e = ctx.emitter;
    const LabelId done = e.create_label();
    e.push_r32(Reg::ebx);
    e.push_r32(Reg::esi);
    e.push_r32(Reg::edi);
    e.mov_r32_r32(Reg::ebx, block_reg);
    e.test_r32_r32(Reg::ebx, Reg::ebx);
    e.jcc_label(Condition::e, done);

    if (element_type == ValueType::Text ||
        element_type == ValueType::Binary) {
        const LabelId count_loop = e.create_label();
        const LabelId count_done = e.create_label();
        const LabelId elem_loop = e.create_label();
        const LabelId elem_done = e.create_label();
        const LabelId free_block = e.create_label();
        // edi = 元素总数（各维相乘）。
        e.mov_r32_mem(Reg::esi, mem(Reg::ebx));  // nDims
        e.mov_r32_imm32(Reg::edi, 1);
        e.xor_r32_r32(Reg::eax, Reg::eax);
        e.bind_label(count_loop);
        e.cmp_r32_r32(Reg::eax, Reg::esi);
        e.jcc_label(Condition::ae, count_done);
        e.imul_r32_mem(Reg::edi, mem(Reg::ebx, Reg::eax, 4, 4));
        e.inc_r32(Reg::eax);
        e.jmp_label(count_loop);
        e.bind_label(count_done);
        // nDims == 0 的畸形块没有元素区，直接释放块。
        e.test_r32_r32(Reg::esi, Reg::esi);
        e.jcc_label(Condition::e, free_block);
        // 元素基址 = 块 + 4 + 4*nDims；压栈保存（MFree 会改写寄存器）。
        e.lea_r32_mem(Reg::eax, mem(Reg::ebx, Reg::esi, 4, 4));
        e.push_r32(Reg::eax);
        e.xor_r32_r32(Reg::ecx, Reg::ecx);
        e.bind_label(elem_loop);
        e.cmp_r32_r32(Reg::ecx, Reg::edi);
        e.jcc_label(Condition::ae, elem_done);
        e.mov_r32_mem(Reg::eax, mem(Reg::esp));
        e.mov_r32_mem(Reg::eax, mem(Reg::eax, Reg::ecx, 4, 0));
        e.push_r32(Reg::ecx);
        if ((element_type == ValueType::Text ||
             element_type == ValueType::Binary) &&
            safe_elements) {
            // 文本/字节集元素块的释放口径相同：helper 只释放本进程堆块。
            emit_safe_text_free_eax(ctx);
        } else {
            e.push_r32(Reg::eax);
            emit_heap_call(ctx, "_krnl_MFree");
            e.add_r32_imm32(Reg::esp, 4);
        }
        e.pop_r32(Reg::ecx);
        e.inc_r32(Reg::ecx);
        e.jmp_label(elem_loop);
        e.bind_label(elem_done);
        e.add_r32_imm32(Reg::esp, 4);  // 丢弃元素基址
        e.bind_label(free_block);
    }

    if (element_type == ValueType::Variant) {
        // Variant 数组元素是 4B 指针 → 独立 16B VARIANT 块；逐元素
        // VariantClear + MFree（ECL 0x16c35 循环，support-object-lifecycle
        // §5.2）。
        e.xor_r32_r32(Reg::edx, Reg::edx);
        emit_variant_array_elements_from(ctx, Reg::ebx, Reg::edx);
    }
    if (element_type == ValueType::Object) {
        // 内建 `对象` 数组元素是 4B 指针 → 独立 8B 块；逐元素
        // ObjClear + MFree（ECL tmp/objprobe/global/ecl.dis 0x1f8 循环）。
        e.xor_r32_r32(Reg::edx, Reg::edx);
        emit_object_array_elements_from(ctx, Reg::ebx, Reg::edx);
    }

    e.push_r32(Reg::ebx);
    emit_heap_call(ctx, "_krnl_MFree");
    e.add_r32_imm32(Reg::esp, 4);
    e.bind_label(done);
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebx);
    return {};
}

// R15-1/R17-6：该数组是否“曾作为文本数组实参传给 DLL”（DLL 可改写
// 元素槽）。LinkImage/EPK 同样登记（R17-6 取消门控）：其 safe-free 由
// 宿主 `ecxx_epk_free`/`ecxx_epk_mfree`（help+0x20）做进程堆门控。
bool dll_text_array_needs_safe_free(const Context& ctx,
                                    const ArrayRef& array) {
    if (array.element_type != ValueType::Text) return false;
    if (array.is_member) {
        return array.member_tag != 0 &&
               ctx.dll_text_array_tags.find(array.member_tag) !=
                   ctx.dll_text_array_tags.end();
    }
    return array.slot.tag != 0 &&
           ctx.dll_text_array_tags.find(array.slot.tag) !=
               ctx.dll_text_array_tags.end();
}

// W20b1：释放数组块内从下标 from_reg 起的文本/字节集元素（ECL §3.4/§3.5
// 的“逐元素 MFree 被截断尾部”）。block_reg 可为 0（空块直接返回）。
// 元素总数按 block_reg 的运行期维头现算。保留 ebx/esi/edi；改写 eax/ecx/edx。
// R15-1：safe_text 为真时文本元素走 `_ecxx_safe_text_free`（HeapValidate
// 门控，跳过 DLL 静态/外部指针）。B101：含 `强制交换变量` 的方法无条件
// 启用同一门控（元素槽可能被写成整数/异型指针），字节集元素复用同一 helper。
void emit_free_array_elements_from(Context& ctx, Reg block_reg, Reg from_reg,
                                   bool safe_text) {
    X86Emitter& e = ctx.emitter;
    const LabelId done = e.create_label();
    const LabelId count_loop = e.create_label();
    const LabelId count_done = e.create_label();
    const LabelId elem_loop = e.create_label();
    const LabelId elem_done = e.create_label();
    e.push_r32(Reg::ebx);
    e.push_r32(Reg::esi);
    e.push_r32(Reg::edi);
    e.push_r32(from_reg);  // [esp] = 起始下标（MFree 会改写 eax/ecx/edx）
    e.mov_r32_r32(Reg::ebx, block_reg);
    e.test_r32_r32(Reg::ebx, Reg::ebx);
    e.jcc_label(Condition::e, done);
    // edi = 元素总数（各维相乘）。
    e.mov_r32_mem(Reg::edx, mem(Reg::ebx));  // nDims
    e.mov_r32_imm32(Reg::edi, 1);
    e.xor_r32_r32(Reg::eax, Reg::eax);
    e.bind_label(count_loop);
    e.cmp_r32_r32(Reg::eax, Reg::edx);
    e.jcc_label(Condition::ae, count_done);
    e.imul_r32_mem(Reg::edi, mem(Reg::ebx, Reg::eax, 4, 4));
    e.inc_r32(Reg::eax);
    e.jmp_label(count_loop);
    e.bind_label(count_done);
    // nDims == 0 的畸形块没有元素区。
    e.test_r32_r32(Reg::edx, Reg::edx);
    e.jcc_label(Condition::e, done);
    // esi = 元素基址 = 块 + 4 + 4*nDims。
    e.lea_r32_mem(Reg::esi, mem(Reg::ebx, Reg::edx, 4, 4));
    e.bind_label(elem_loop);
    e.mov_r32_mem(Reg::eax, mem(Reg::esp));
    e.cmp_r32_r32(Reg::eax, Reg::edi);
    e.jcc_label(Condition::ae, elem_done);
    if (safe_text || ctx.force_xchg_var_used) {
        e.mov_r32_mem(Reg::eax, mem(Reg::esi, Reg::eax, 4, 0));
        emit_safe_text_free_eax(ctx);
    } else {
        e.mov_r32_mem(Reg::ecx, mem(Reg::esi, Reg::eax, 4, 0));
        e.push_r32(Reg::ecx);
        emit_heap_call(ctx, "_krnl_MFree");
        e.add_r32_imm32(Reg::esp, 4);
    }
    e.inc_mem(mem(Reg::esp));
    e.jmp_label(elem_loop);
    e.bind_label(elem_done);
    e.bind_label(done);
    e.add_r32_imm32(Reg::esp, 4);  // 丢弃起始下标
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebx);
}

// W20b1/B2：清除/重定义/方法尾声释放数组元素与“本程序拥有的”堆块。
// 元素恒归数组块独占，逐元素释放不受 owned 限制（ECL OBJ 实测定长局部
// 数组在清除与尾声都会逐元素 _krnl_MFree）；块本身只在 owned != 0 时
// 释放 —— 定长局部数组块在栈帧内、数组字面量实参的块在调用方栈帧内，
// 绝不能 MFree。调用方在元素已转移到新块时必须改用 emit_release_owned
// 只释放块。
common::Status emit_release_owned_with_elements(Context& ctx,
                                                const ArrayRef& array) {
    if (array.is_member) {
        return emit_member_array_free_block(ctx, array, true);
    }
    // W20c3b（结构/类元素数组参数）：元素块恒归数组块独占，与“块本身是否
    // 本程序分配”无关。定长栈块/调用方块 owned=0 时也必须逐元素析构并
    // 释放元素块（ECL 实测：清除/复制/重定义会调用元素 `_销毁`），块本身
    // 仍只在 owned 非 0 时 `_krnl_MFree`。
    if (array.element_struct != nullptr || array.element_class != nullptr) {
        const LabelId no_free = ctx.emitter.create_label();
        const LabelId clear_owned = ctx.emitter.create_label();
        emit_array_block(ctx, array, Reg::eax);
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, clear_owned);
        ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
        if (auto status = emit_destroy_indirect_array_elements_from(
                ctx, array.element_struct, array.element_class, Reg::eax,
                Reg::edx);
            !status.ok()) {
            return status;
        }
        emit_array_owned_load(ctx, array, Reg::ecx);
        ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
        ctx.emitter.jcc_label(Condition::e, no_free);
        emit_array_block(ctx, array, Reg::eax);
        ctx.emitter.push_r32(Reg::eax);
        emit_heap_call(ctx, "_krnl_MFree");
        ctx.emitter.add_r32_imm32(Reg::esp, 4);
        ctx.emitter.bind_label(no_free);
        ctx.emitter.bind_label(clear_owned);
        emit_array_owned_set(ctx, array, 0);
        return {};
    }
    // B2：元素恒归数组块独占，释放不受 owned 限制。定长局部数组的块在
    // 栈帧内、数组字面量实参的块在调用方栈帧内，块本身绝不能 MFree；
    // 只有真实堆块（owned != 0）才释放块。owned 由调用方标志传播，
    // 数组参数指向调用方堆块时该标志为 1。
    const LabelId skip = ctx.emitter.create_label();
    emit_array_block(ctx, array, Reg::eax);
    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.jcc_label(Condition::e, skip);
    // R14-3/R15-1/R17-6：文本元素数组作为 DLL 实参时，ECL 直接传内部 char*
    // 数据区，DLL 可把元素槽改成自己的静态串/任意指针。凡登记为“曾传给
    // DLL”的文本数组（含 LinkImage/EPK 的局部/全局/成员数组）元素释放都走
    // safe-free：COFF 下是 `_ecxx_safe_text_free`（HeapValidate 门控）；
    // LinkImage 下退回 epk-aware free（宿主 `ecxx_epk_free` / `help+0x20`
    // 同样做进程堆门控）。未登记数组仍直接 MFree。块本身按 owned 正常释放。
    const bool safe_text = dll_text_array_needs_safe_free(ctx, array);
    if (array.element_type == ValueType::Text) {
        ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
        emit_free_array_elements_from(ctx, Reg::eax, Reg::edx, safe_text);
    } else if (array.element_type == ValueType::Binary) {
        ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
        emit_free_array_elements_from(ctx, Reg::eax, Reg::edx, false);
    } else if (array.element_type == ValueType::Variant) {
        // Variant 元素：逐元素 VariantClear + MFree 16B 块。
        ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
        emit_variant_array_elements_from(ctx, Reg::eax, Reg::edx);
    } else if (array.element_type == ValueType::Object) {
        // 内建 `对象` 元素：逐元素 ObjClear + MFree 8B 块。
        ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
        emit_object_array_elements_from(ctx, Reg::eax, Reg::edx);
    }
    emit_array_owned_load(ctx, array, Reg::ecx);
    ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
    ctx.emitter.jcc_label(Condition::e, skip);
    emit_array_block(ctx, array, Reg::eax);
    ctx.emitter.push_r32(Reg::eax);
    emit_heap_call(ctx, "_krnl_MFree");
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
    emit_array_owned_set(ctx, array, 0);
    ctx.emitter.bind_label(skip);
    return {};
}

// W20b2 阶段 2b：释放成员数组槽里的堆块并清零槽（槽为 0 时安全跳过）。
// 成员数组的块恒由本程序分配（构造期/重定义/整赋值克隆），非空即 owned。
// free_elements 为真时先按运行期维头释放文本元素；调用方在“元素已转移
// 到新块”（重定义保留、加入成员整块拷贝）时必须传 false，否则会释放
// 新块仍引用的文本指针。保留 ebx/esi/edi；改写 eax/ecx/edx。
common::Status emit_member_array_free_block(Context& ctx,
                                            const ArrayRef& array,
                                            bool free_elements) {
    const LabelId skip = ctx.emitter.create_label();
    emit_member_array_slot_address(ctx, array, Reg::edx);
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.jcc_label(Condition::e, skip);
    if (free_elements) {
        if (auto status = emit_free_array_block(
                ctx, Reg::eax, array.element_type, array.element_size,
                array.element_struct, array.element_class,
                dll_text_array_needs_safe_free(ctx, array));
            !status.ok()) {
            return status;
        }
    } else {
        ctx.emitter.push_r32(Reg::eax);
        emit_heap_call(ctx, "_krnl_MFree");
        ctx.emitter.add_r32_imm32(Reg::esp, 4);
    }
    emit_member_array_slot_address(ctx, array, Reg::ecx);
    ctx.emitter.mov_mem_imm32(mem(Reg::ecx), 0);
    ctx.emitter.bind_label(skip);
    return {};
}

// W20c：容器内是否存在需要所有权管理的字段。文本/字节集标量、成员数组、
// 嵌套结构（阶段 1 起本身即独立堆块，恒需构造/析构/克隆）、类字段
// （非空即归容器独占）都算。
bool struct_fields_have_owned_fields(const Context& ctx,
                                     const std::vector<StructField>& fields) {
    for (const StructField& field : fields) {
        if (field.is_class) {
            if (ctx.data_layout.find_class(field.type_code) != nullptr) {
                return true;
            }
            continue;
        }
        if (field.is_struct) {
            // 阶段 1：嵌套结构成员是独立堆块，无论内部字段如何都需要
            // 构造（MMalloc）、析构（MFree）与克隆（新块）。
            if (ctx.data_layout.find_struct(field.type_code) != nullptr) {
                return true;
            }
            continue;
        }
        if (field.is_array) {
            if (!field.array_unsupported) return true;
            continue;
        }
        // 本批（§3）：标量 `变体型` 字段是独立 16B VARIANT 块（4B 槽存
        // 指针），构造/析构/克隆都必须走拥有型生命周期（ECL structvar OBJ）。
        // 变体型**成员数组**已在上面的 is_array 分支返回 true。
        if (field.type == ValueType::Text ||
            field.type == ValueType::Binary ||
            field.type == ValueType::Object ||
            field.type == ValueType::Variant) {
            return true;
        }
    }
    return false;
}

// 静态类及其派生类树中是否存在需要所有权管理的字段
// （运行期对象可能是派生类，必须按整条继承树判断）。
bool class_hierarchy_has_owned_fields(const Context& ctx,
                                      const ClassLayout& cls) {
    if (struct_fields_have_owned_fields(ctx, cls.fields)) return true;
    for (const ClassLayout& candidate : ctx.data_layout.classes) {
        if (candidate.type_code == cls.type_code) continue;
        if (!candidate.derived_from(cls.type_code)) continue;
        if (struct_fields_have_owned_fields(ctx, candidate.fields)) return true;
    }
    return false;
}

common::Status emit_owned_fields_destroy_fields(
    Context& ctx, const std::vector<StructField>& fields,
    std::int32_t offset, std::vector<std::uint32_t>& class_path,
    bool skip_support_lifecycle) {
    for (const StructField& field : fields) {
        const std::int32_t slot_offset =
            offset + static_cast<std::int32_t>(field.offset);
        if (field.is_struct) {
            const StructLayout* nested =
                ctx.data_layout.find_struct(field.type_code);
            if (nested == nullptr) continue;
            // 阶段 1：嵌套结构成员的槽内是指向独立块的指针；递归析构后
            // MFree 该块并把槽清 0（空槽跳过）。
            const LabelId skip = ctx.emitter.create_label();
            ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, slot_offset));
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
            ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
            ctx.emitter.jcc_label(Condition::e, skip);
            ctx.emitter.push_r32(Reg::eax);  // 嵌套块
            ctx.emitter.push_r32(Reg::ebx);
            ctx.emitter.mov_r32_r32(Reg::ebx, Reg::eax);
            // N7：嵌套的元素型支持库对象带库 dtor 时字段由库独占，
            // 只 dtor → MFree，不再递归释放字段（与 ECL OBJ 一致）。
            if (!skip_support_lifecycle &&
                support_element_owns_fields(*nested)) {
                if (auto status =
                        validate_support_element_owned_fields(*nested);
                    !status.ok()) {
                    return status;
                }
            } else if (auto status = emit_owned_fields_destroy_fields(
                           ctx, nested->fields, 0, class_path,
                           skip_support_lifecycle);
                       !status.ok()) {
                return status;
            }
            ast::Ref lifecycle_ref;
            if (!skip_support_lifecycle &&
                support_element_lifecycle(ctx, *nested, false,
                                          lifecycle_ref)) {
                if (auto status = emit_support_lifecycle_call(
                        ctx, *nested, Reg::ebx, false);
                    !status.ok()) {
                    return status;
                }
            }
            ctx.emitter.pop_r32(Reg::ebx);
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            ctx.emitter.push_r32(Reg::eax);
            emit_heap_call(ctx, "_krnl_MFree");
            ctx.emitter.add_r32_imm32(Reg::esp, 4);
            ctx.emitter.add_r32_imm32(Reg::esp, 4);  // 丢弃嵌套块
            ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, slot_offset));
            ctx.emitter.mov_mem_imm32(mem(Reg::edx), 0);
            ctx.emitter.bind_label(skip);
            continue;
        }
        if (field.is_class) {
            // C9-3：EPK 返回块的类字段由 EPK 侧类实现析构；语句丢弃路径
            // 跳过本地副本的 `_销毁`（泄漏但不会跨实例释放）。
            if (skip_support_lifecycle) continue;
            const ClassLayout* cls =
                ctx.data_layout.find_class(field.type_code);
            if (cls != nullptr) {
                if (auto status = emit_class_field_destroy(
                        ctx, *cls, slot_offset, class_path);
                    !status.ok()) {
                    return status;
                }
            }
            continue;
        }
        if (field.is_array) {
            if (field.array_unsupported) continue;
            // 元素为结构/类时释放会调用其析构；EPK 丢弃路径只释放宿主
            // 堆数组块，元素对象留给 EPK 侧（避免跨实例析构）。
            const StructLayout* element_struct =
                (!skip_support_lifecycle && field.array_element_is_struct)
                    ? ctx.data_layout.find_struct(field.type_code)
                    : nullptr;
            const ClassLayout* element_class =
                (!skip_support_lifecycle && field.array_element_is_class)
                    ? ctx.data_layout.find_class(field.type_code)
                    : nullptr;
            ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, slot_offset));
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
            // R15-1/R17-6：容器析构里的文本成员数组若曾传给 DLL（DLL 可
            // 改写元素槽），元素释放必须走安全释放；LinkImage/EPK 同样适用
            // （宿主侧 ecxx_epk_free 做进程堆门控）。
            const bool safe_member_text =
                field.type == ValueType::Text &&
                ctx.dll_text_array_tags.find(field.tag) !=
                    ctx.dll_text_array_tags.end();
            if (auto status = emit_free_array_block(
                    ctx, Reg::eax, field.type, field.array_element_size,
                    element_struct, element_class, safe_member_text);
                !status.ok()) {
                return status;
            }
            ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, slot_offset));
            ctx.emitter.mov_mem_imm32(mem(Reg::edx), 0);
            continue;
        }
        if (field.type == ValueType::Object) {
            // 内建 `对象` 字段：4B 槽 → 独立 8B 块；ObjClear + MFree 后清槽。
            ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, slot_offset));
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
            emit_object_clear_free(ctx, Reg::eax);
            ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, slot_offset));
            ctx.emitter.mov_mem_imm32(mem(Reg::edx), 0);
            continue;
        }
        if (field.type == ValueType::Variant) {
            // 本批（§3）：标量 `变体型` 字段析构 = VariantClear + MFree
            // 16B 块后清槽（ECL structvar2 方法退出 OBJ）。
            ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, slot_offset));
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
            emit_variant_clear_free(ctx, Reg::eax);
            ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, slot_offset));
            ctx.emitter.mov_mem_imm32(mem(Reg::edx), 0);
            continue;
        }
        if (field.type != ValueType::Text &&
            field.type != ValueType::Binary) {
            continue;
        }
        ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, slot_offset));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
        if (field.type == ValueType::Text) {
            emit_text_free_eax(ctx);
        } else {
            emit_bin_free_eax(ctx);
        }
        ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, slot_offset));
        ctx.emitter.mov_mem_imm32(mem(Reg::edx), 0);
    }
    return {};
}

// 递归深拷贝容器内的拥有型字段（整体赋值 clone-new 阶段）：ebx = 目标
// 块基址，esi = 源块基址。标量已由整块复制搬入，这里只把文本/字节集/
// 成员数组/类字段替换为源不共享的新副本。
common::Status emit_owned_fields_clone_fields(
    Context& ctx, const std::vector<StructField>& fields,
    std::int32_t offset, std::vector<std::uint32_t>& class_path) {
    for (const StructField& field : fields) {
        const std::int32_t slot_offset =
            offset + static_cast<std::int32_t>(field.offset);
        if (field.is_struct) {
            const StructLayout* nested =
                ctx.data_layout.find_struct(field.type_code);
            if (nested == nullptr) continue;
            // 阶段 1：为嵌套结构分配新块、整块复制后递归克隆其拥有型字段，
            // 目标槽写入新块指针（源块为 0 时保持整块复制得到的 0）。
            const std::uint32_t nested_size =
                field.struct_size != 0 ? field.struct_size : nested->size;
            auto plan = support_element_clone_plan(*nested);
            if (!plan.ok()) return plan.status();
            if (plan.value()) {
                // 元素型支持库对象字段：MMalloc 新元素块 + 清零 + 库 bit7
                // 复制命令（ECL P1/P2 OBJ：bmp 字段 MMalloc(8)+
                // CopyConstructor(new,src)），不整块复制、不递归克隆库内部
                // 元素（复制命令负责内部深拷贝）。
                const LabelId skip = ctx.emitter.create_label();
                ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::esi, slot_offset));
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
                ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
                ctx.emitter.jcc_label(Condition::e, skip);
                ctx.emitter.push_r32(Reg::eax);  // 源块
                ctx.emitter.push_imm32(nested_size);
                emit_heap_call(ctx, "_krnl_MMalloc");
                ctx.emitter.add_r32_imm32(Reg::esp, 4);
                ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, slot_offset));
                ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
                emit_clear_block(ctx, Reg::eax, nested_size);
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));  // 源块
                if (auto status = emit_support_copy_call(
                        ctx, *nested, Reg::eax, Reg::ecx);
                    !status.ok()) {
                    return status;
                }
                ctx.emitter.add_r32_imm32(Reg::esp, 4);  // 丢弃源块
                ctx.emitter.bind_label(skip);
                continue;
            }
            const LabelId skip = ctx.emitter.create_label();
            ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::esi, slot_offset));
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
            ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
            ctx.emitter.jcc_label(Condition::e, skip);
            ctx.emitter.push_r32(Reg::eax);  // 源嵌套块
            ctx.emitter.push_imm32(nested_size);
            emit_heap_call(ctx, "_krnl_MMalloc");
            ctx.emitter.add_r32_imm32(Reg::esp, 4);
            ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, slot_offset));
            ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
            ctx.emitter.push_r32(Reg::eax);  // 新嵌套块
            ctx.emitter.mov_r32_r32(Reg::edx, Reg::eax);
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));  // 源块
            emit_struct_copy(ctx, nested_size);
            // ebx = 新块，esi = 源块；递归克隆嵌套字段。
            ctx.emitter.push_r32(Reg::ebx);
            ctx.emitter.push_r32(Reg::esi);
            ctx.emitter.mov_r32_mem(Reg::ebx, mem(Reg::esp, 8));
            ctx.emitter.mov_r32_mem(Reg::esi, mem(Reg::esp, 12));
            if (auto status = emit_owned_fields_clone_fields(
                    ctx, nested->fields, 0, class_path);
                !status.ok()) {
                return status;
            }
            ctx.emitter.pop_r32(Reg::esi);
            ctx.emitter.pop_r32(Reg::ebx);
            ctx.emitter.add_r32_imm32(Reg::esp, 8);  // 丢弃新块/源块
            ctx.emitter.bind_label(skip);
            continue;
        }
        if (field.is_class) {
            const ClassLayout* cls =
                ctx.data_layout.find_class(field.type_code);
            if (cls != nullptr) {
                if (auto status = emit_class_field_clone(
                        ctx, *cls, slot_offset, class_path);
                    !status.ok()) {
                    return status;
                }
            }
            continue;
        }
        if (field.is_array) {
            if (field.array_unsupported) continue;
            const StructLayout* element_struct =
                field.array_element_is_struct
                    ? ctx.data_layout.find_struct(field.type_code)
                    : nullptr;
            const ClassLayout* element_class =
                field.array_element_is_class
                    ? ctx.data_layout.find_class(field.type_code)
                    : nullptr;
            ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::esi, slot_offset));
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
            if (auto status = emit_clone_array_block_eax(
                    ctx, field.array_element_size, field.type,
                    element_struct, element_class);
                !status.ok()) {
                return status;
            }
            ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, slot_offset));
            ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
            continue;
        }
        if (field.type == ValueType::Object) {
            // 内建 `对象` 字段：源 8B 块 → 新块 ObjCopy（AddRef），目标槽
            // 安装新块。整块复制搬入的是源块裸指针，这里直接覆盖，不能
            // 对复制来的指针 ObjClear（源仍拥有该引用）。
            ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::esi, slot_offset));
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
            emit_object_copy_new_from(ctx, Reg::eax);
            ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, slot_offset));
            ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
            continue;
        }
        if (field.type == ValueType::Variant) {
            // 本批（§3）：标量 `变体型` 字段整体赋值/克隆 = 源字段 16B 块
            // 深拷贝到新块（VariantCopy），目标槽安装新块；父块整块复制
            // 带入的是源指针，这里直接覆盖（不能 Clear 源）。
            ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::esi, slot_offset));
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
            emit_variant_copy_new_from(ctx, Reg::eax);
            ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, slot_offset));
            ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
            continue;
        }
        if (field.type != ValueType::Text &&
            field.type != ValueType::Binary) {
            continue;
        }
        ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::esi, slot_offset));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
        if (field.type == ValueType::Text) {
            emit_text_deep_copy_eax(ctx);
        } else {
            emit_bin_deep_copy_eax(ctx);
        }
        ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, slot_offset));
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    }
    return {};
}

// 以栈帧中的 4B 指针槽定位容器块（阶段 3：顶层结构局部）。
// 空槽直接跳过；释放后槽由调用方清 0。
common::Status emit_owned_fields_destroy(
    Context& ctx, const StructLayout& layout, std::int32_t slot_disp) {
    const LabelId done = ctx.emitter.create_label();
    ctx.emitter.push_r32(Reg::ebx);
    ctx.emitter.mov_r32_mem(Reg::ebx, mem(Reg::ebp, slot_disp));
    ctx.emitter.test_r32_r32(Reg::ebx, Reg::ebx);
    ctx.emitter.jcc_label(Condition::e, done);
    // N7：元素型支持库对象带库 dtor 时字段由库独占；包装器内部判断。
    auto status =
        emit_struct_destroy_for_layout(ctx, layout, Reg::ebx, false);
    ctx.emitter.bind_label(done);
    ctx.emitter.pop_r32(Reg::ebx);
    return status;
}

// 以寄存器中的容器块指针定位（类整体赋值/运行期分派）。
common::Status emit_owned_fields_destroy_ptr(
    Context& ctx, const std::vector<StructField>& fields, Reg base_reg,
    bool skip_support_lifecycle) {
    ctx.emitter.push_r32(Reg::ebx);
    ctx.emitter.mov_r32_r32(Reg::ebx, base_reg);
    std::vector<std::uint32_t> class_path;
    auto status = emit_owned_fields_destroy_fields(
        ctx, fields, 0, class_path, skip_support_lifecycle);
    ctx.emitter.pop_r32(Reg::ebx);
    return status;
}

// 按运行期类编号分派释放类对象块（槽内指针）的拥有型字段：命中派生类
// 用派生字段（含继承字段），否则按静态类字段兜底。
common::Status emit_class_owned_fields_destroy(
    Context& ctx, const ClassLayout& static_cls, const VariableSlot& slot) {
    if (!class_hierarchy_has_owned_fields(ctx, static_cls)) return {};
    struct Branch {
        const ClassLayout* cls = nullptr;
        LabelId label = 0;
    };
    std::vector<Branch> branches;
    for (const ClassLayout& candidate : ctx.data_layout.classes) {
        if (candidate.type_code == static_cls.type_code) continue;
        if (!candidate.derived_from(static_cls.type_code)) continue;
        if (!class_hierarchy_has_owned_fields(ctx, candidate)) continue;
        branches.push_back(Branch{&candidate, ctx.emitter.create_label()});
    }
    X86Emitter& e = ctx.emitter;
    const LabelId done = e.create_label();
    e.mov_r32_mem(Reg::eax, mem(Reg::ebp, slot.disp));
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, done);
    if (branches.empty()) {
        auto status = emit_owned_fields_destroy_ptr(
            ctx, static_cls.fields, Reg::eax);
        e.bind_label(done);
        return status;
    }
    e.mov_r32_mem(Reg::ecx, mem(Reg::eax));  // 运行期类编号
    for (const Branch& branch : branches) {
        emit_class_identity_cmp(ctx, Reg::ecx, *branch.cls);
        e.jcc_label(Condition::e, branch.label);
    }
    // 未命中：按静态类字段（基类型/未知运行期编号安全兜底）。
    if (auto status = emit_owned_fields_destroy_ptr(
            ctx, static_cls.fields, Reg::eax);
        !status.ok()) {
        return status;
    }
    e.jmp_label(done);
    for (const Branch& branch : branches) {
        e.bind_label(branch.label);
        e.mov_r32_mem(Reg::eax, mem(Reg::ebp, slot.disp));
        if (auto status = emit_owned_fields_destroy_ptr(
                ctx, branch.cls->fields, Reg::eax);
            !status.ok()) {
            return status;
        }
        e.jmp_label(done);
    }
    e.bind_label(done);
    return {};
}

// 整体赋值前的数组可拷贝性校验：只拦截不支持的字节集/结构/类元素
// （动态成员数组已支持：块为 0 时克隆结果也是 0）。
common::Status validate_member_arrays_copy(
    Context& ctx, const std::vector<StructField>& fields) {
    for (const StructField& field : fields) {
        if (field.is_struct) {
            const StructLayout* nested =
                ctx.data_layout.find_struct(field.type_code);
            if (nested != nullptr) {
                if (auto status = validate_member_arrays_copy(
                        ctx, nested->fields);
                    !status.ok()) {
                    return status;
                }
            }
            continue;
        }
        if (!field.is_array) continue;
        if (field.array_unsupported) {
            return common::Status::failure(
                member_array_unsupported_message(ctx.program, field) +
                "；无法整体拷贝");
        }
    }
    return {};
}

// W20c2d：构造容器内的类字段（非数组）。对象块按静态类尺寸（整条派生树
// 的最大尺寸）MMalloc，清零后写入 +0 运行期类编号，递归构造其成员/嵌套
// 类字段，最后按 root → self 调用 `_初始化` 链（与类局部/类元素一致）。
// 假定 ebx = 外层容器块基址。环上的类字段（A 含 A）保持槽 0，避免无限
// 静态展开；与析构/克隆的循环处理一致。
common::Status emit_container_construct_fields(
    Context& ctx, const std::vector<StructField>& fields) {
    for (const StructField& field : fields) {
        const std::int32_t slot_offset =
            static_cast<std::int32_t>(field.offset);
        if (field.is_struct) {
            const StructLayout* nested =
                ctx.data_layout.find_struct(field.type_code);
            if (nested == nullptr) continue;
            const std::uint32_t nested_size =
                field.struct_size != 0 ? field.struct_size : nested->size;
            ctx.emitter.push_imm32(nested_size);
            emit_heap_call(ctx, "_krnl_MMalloc");
            ctx.emitter.add_r32_imm32(Reg::esp, 4);
            ctx.emitter.mov_mem_r32(mem(Reg::ebx, slot_offset), Reg::eax);
            const LabelId zero_loop = ctx.emitter.create_label();
            const LabelId zero_done = ctx.emitter.create_label();
            ctx.emitter.xor_r32_r32(Reg::ecx, Reg::ecx);
            ctx.emitter.bind_label(zero_loop);
            ctx.emitter.cmp_r32_imm32(Reg::ecx, nested_size);
            ctx.emitter.jcc_label(Condition::ae, zero_done);
            ctx.emitter.mov_mem_imm32(mem(Reg::eax, Reg::ecx, 1, 0), 0);
            ctx.emitter.add_r32_imm32(Reg::ecx, 4);
            ctx.emitter.jmp_label(zero_loop);
            ctx.emitter.bind_label(zero_done);
            if (auto status = emit_struct_defaults(ctx, *nested, Reg::eax);
                !status.ok()) {
                return status;
            }
            ctx.emitter.push_r32(Reg::ebx);
            ctx.emitter.mov_r32_r32(Reg::ebx, Reg::eax);
            if (auto status =
                    emit_container_construct_fields(ctx, nested->fields);
                !status.ok()) {
                return status;
            }
            ast::Ref lifecycle_ref;
            if (support_element_lifecycle(ctx, *nested, true,
                                          lifecycle_ref)) {
                if (auto status = emit_support_lifecycle_call(
                        ctx, *nested, Reg::ebx, true);
                    !status.ok()) {
                    return status;
                }
            }
            ctx.emitter.pop_r32(Reg::ebx);
            continue;
        }
        if (field.is_class) {
            // W20c2d：类字段按声明顺序在容器 `_初始化` 之前构造。
            const ClassLayout* cls =
                ctx.data_layout.find_class(field.type_code);
            if (cls != nullptr) {
                if (auto status = emit_class_field_construct(
                        ctx, *cls, slot_offset);
                    !status.ok()) {
                    return status;
                }
            }
            continue;
        }
        if (field.type == ValueType::Object && !field.is_array) {
            // 内建 `对象` 字段：MMalloc(8) + 清零，槽写块指针。
            emit_object_init_eax(ctx);
            ctx.emitter.mov_mem_r32(mem(Reg::ebx, slot_offset), Reg::eax);
            continue;
        }
        if (field.type == ValueType::Variant && !field.is_array) {
            // 本批（§3）：标量 `变体型` 字段构造 = 独立 16B 块 + 清零 +
            // vt=VT_I4（ECL structvar2/classvar OBJ）。成员数组走下方分支。
            emit_variant_init_eax(ctx);
            ctx.emitter.mov_mem_r32(mem(Reg::ebx, slot_offset), Reg::eax);
            continue;
        }
        if (!field.is_array || field.is_dynamic) continue;
        if (field.array_unsupported) continue;
        const std::uint32_t block_size =
            align4(field.array_data_offset +
                   field.array_element_count * field.array_element_size);
        ctx.emitter.push_imm32(block_size);
        emit_heap_call(ctx, "_krnl_MMalloc");
        ctx.emitter.add_r32_imm32(Reg::esp, 4);
        ctx.emitter.mov_mem_r32(mem(Reg::ebx, slot_offset), Reg::eax);
        // 清零整块（块大小 4B 对齐）。
        const LabelId zero_loop = ctx.emitter.create_label();
        const LabelId zero_done = ctx.emitter.create_label();
        ctx.emitter.xor_r32_r32(Reg::ecx, Reg::ecx);
        ctx.emitter.bind_label(zero_loop);
        ctx.emitter.cmp_r32_imm32(Reg::ecx, block_size);
        ctx.emitter.jcc_label(Condition::ae, zero_done);
        ctx.emitter.mov_mem_imm32(mem(Reg::eax, Reg::ecx, 1, 0), 0);
        ctx.emitter.add_r32_imm32(Reg::ecx, 4);
        ctx.emitter.jmp_label(zero_loop);
        ctx.emitter.bind_label(zero_done);
        // 块头 [u32 nDims][u32 dims…]。
        ctx.emitter.mov_mem_imm32(
            mem(Reg::eax),
            static_cast<std::uint32_t>(field.array_dim_lens.size()));
        for (std::size_t d = 0; d < field.array_dim_lens.size(); ++d) {
            ctx.emitter.mov_mem_imm32(
                mem(Reg::eax, static_cast<std::int32_t>(4 + 4 * d)),
                field.array_dim_lens[d]);
        }
        // krnln Variant 定长成员数组：每元素独立 16B VARIANT 块
        // （MMalloc + 清零 + vt=VT_I4）。元素槽只存 4B 指针。
        if (field.type == ValueType::Variant) {
            for (std::uint32_t i = 0; i < field.array_element_count; ++i) {
                emit_variant_init_eax(ctx);
                ctx.emitter.mov_r32_mem(
                    Reg::ecx, mem(Reg::ebx, slot_offset));
                ctx.emitter.mov_mem_r32(
                    mem(Reg::ecx, static_cast<std::int32_t>(
                                      field.array_data_offset + 4u * i)),
                    Reg::eax);
            }
        }
        if (field.type == ValueType::Object) {
            // 内建 `对象` 定长成员数组：每个元素一个 8B 清零块。
            for (std::uint32_t i = 0; i < field.array_element_count; ++i) {
                emit_object_init_eax(ctx);
                ctx.emitter.mov_r32_mem(
                    Reg::ecx, mem(Reg::ebx, slot_offset));
                ctx.emitter.mov_mem_r32(
                    mem(Reg::ecx, static_cast<std::int32_t>(
                                      field.array_data_offset + 4u * i)),
                    Reg::eax);
            }
        }
        // D25：结构/类元素数组在容器构造期分配每个元素块并递归构造。
        if (field.array_element_is_struct || field.array_element_is_class) {
            const StructLayout* element = field.array_element_is_struct
                ? ctx.data_layout.find_struct(field.type_code)
                : nullptr;
            const ClassLayout* element_class = field.array_element_is_class
                ? ctx.data_layout.find_class(field.type_code)
                : nullptr;
            if (element == nullptr && element_class == nullptr) {
                return common::Status::failure(
                    "codegen: 结构/类元素数组 \"" +
                    std::string(ast::string_at(ctx.program, field.name)) +
                    "\" 的元素布局缺失");
            }
            if (auto status = emit_construct_indirect_array_elements(
                    ctx, element, element_class, field.array_element_count,
                    field.array_data_offset);
                !status.ok()) {
                return status;
            }
        }
    }
    return {};
}

// D25：为间接元素数组块（eax = 数组块）逐个元素分配独立结构/类对象块、
// 清零并递归构造。块头已写好；元素槽地址 = 块 + data_offset + 4*i。
common::Status emit_construct_indirect_array_elements(
    Context& ctx, const StructLayout* element_struct,
    const ClassLayout* element_class, std::uint32_t count,
    std::uint32_t data_offset) {
    if (count == 0) return {};
    const std::uint32_t element_size =
        element_class != nullptr ? element_class->size : element_struct->size;
    X86Emitter& e = ctx.emitter;
    const LabelId loop = e.create_label();
    const LabelId done = e.create_label();
    e.push_r32(Reg::eax);   // [esp] = 数组块
    e.push_imm32(0);        // [esp] = 元素下标
    e.bind_label(loop);
    e.mov_r32_mem(Reg::edx, mem(Reg::esp));
    e.cmp_r32_imm32(Reg::edx, count);
    e.jcc_label(Condition::ae, done);
    e.push_imm32(element_size);
    emit_heap_call(ctx, "_krnl_MMalloc");
    e.add_r32_imm32(Reg::esp, 4);
    // 元素块清零（结构槽宽总和恒为 4B 的倍数）。
    {
        const LabelId zero_loop = e.create_label();
        const LabelId zero_done = e.create_label();
        e.xor_r32_r32(Reg::ecx, Reg::ecx);
        e.bind_label(zero_loop);
        e.cmp_r32_imm32(Reg::ecx, element_size);
        e.jcc_label(Condition::ae, zero_done);
        e.mov_mem_imm32(mem(Reg::eax, Reg::ecx, 1, 0), 0);
        e.add_r32_imm32(Reg::ecx, 4);
        e.jmp_label(zero_loop);
        e.bind_label(zero_done);
    }
    if (element_struct != nullptr) {
        if (auto status = emit_struct_defaults(ctx, *element_struct, Reg::eax);
            !status.ok()) {
            return status;
        }
        ast::Ref lifecycle_ref;
        if (support_element_lifecycle(ctx, *element_struct, true,
                                      lifecycle_ref)) {
            e.push_r32(Reg::eax);
            auto status = emit_support_lifecycle_call(
                ctx, *element_struct, Reg::eax, true);
            e.pop_r32(Reg::eax);
            if (!status.ok()) return status;
        }
    }
    // 元素槽写入新块指针。
    e.mov_r32_mem(Reg::edx, mem(Reg::esp));      // 下标
    e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 4));   // 数组块
    e.mov_mem_r32(
        mem(Reg::ecx, Reg::edx, 4, static_cast<std::int32_t>(data_offset)),
        Reg::eax);
    // 递归构造元素字段（类元素同时写运行期类编号并调用构造链）。
    e.push_r32(Reg::ebx);
    e.mov_r32_r32(Reg::ebx, Reg::eax);
    if (element_class != nullptr) {
        if (auto status = emit_class_element_construct_fields(
                ctx, *element_class);
            !status.ok()) {
            return status;
        }
    } else if (auto status =
                   emit_container_construct_fields(ctx, element_struct->fields);
               !status.ok()) {
        return status;
    }
    e.pop_r32(Reg::ebx);
    e.inc_mem(mem(Reg::esp));
    e.jmp_label(loop);
    e.bind_label(done);
    e.add_r32_imm32(Reg::esp, 8);
    return {};
}

// D25：重定义数组后为“新元素”分配独立结构/类对象块并递归构造。
// block_reg = 新数组块（头已写入）；from_reg = 起始下标（保留元素数）。
// 元素总数按块头运行期维数现算。
common::Status emit_construct_indirect_array_elements_from(
    Context& ctx, const StructLayout* element_struct,
    const ClassLayout* element_class, Reg block_reg, Reg from_reg) {
    const std::uint32_t element_size =
        element_class != nullptr ? element_class->size : element_struct->size;
    X86Emitter& e = ctx.emitter;
    const LabelId done = e.create_label();
    const LabelId count_loop = e.create_label();
    const LabelId count_done = e.create_label();
    const LabelId elem_loop = e.create_label();
    const LabelId elem_done = e.create_label();
    e.push_r32(Reg::ebx);
    e.push_r32(Reg::esi);
    e.push_r32(Reg::edi);
    e.push_r32(from_reg);  // [esp] = 起始下标
    e.mov_r32_r32(Reg::ebx, block_reg);
    // edi = 元素总数；edx = nDims。
    e.mov_r32_mem(Reg::edx, mem(Reg::ebx));
    e.mov_r32_imm32(Reg::edi, 1);
    e.xor_r32_r32(Reg::eax, Reg::eax);
    e.bind_label(count_loop);
    e.cmp_r32_r32(Reg::eax, Reg::edx);
    e.jcc_label(Condition::ae, count_done);
    e.imul_r32_mem(Reg::edi, mem(Reg::ebx, Reg::eax, 4, 4));
    e.inc_r32(Reg::eax);
    e.jmp_label(count_loop);
    e.bind_label(count_done);
    e.test_r32_r32(Reg::edx, Reg::edx);
    e.jcc_label(Condition::e, done);
    // esi = 元素区首地址。
    e.lea_r32_mem(Reg::esi, mem(Reg::ebx, Reg::edx, 4, 4));
    e.bind_label(elem_loop);
    e.mov_r32_mem(Reg::ecx, mem(Reg::esp));
    e.cmp_r32_r32(Reg::ecx, Reg::edi);
    e.jcc_label(Condition::ae, elem_done);
    e.push_r32(Reg::ecx);
    e.push_imm32(element_size);
    emit_heap_call(ctx, "_krnl_MMalloc");
    e.add_r32_imm32(Reg::esp, 4);
    {
        const LabelId zero_loop = e.create_label();
        const LabelId zero_done = e.create_label();
        e.xor_r32_r32(Reg::ecx, Reg::ecx);
        e.bind_label(zero_loop);
        e.cmp_r32_imm32(Reg::ecx, element_size);
        e.jcc_label(Condition::ae, zero_done);
        e.mov_mem_imm32(mem(Reg::eax, Reg::ecx, 1, 0), 0);
        e.add_r32_imm32(Reg::ecx, 4);
        e.jmp_label(zero_loop);
        e.bind_label(zero_done);
    }
    e.pop_r32(Reg::ecx);
    e.mov_mem_r32(mem(Reg::esi, Reg::ecx, 4, 0), Reg::eax);
    e.push_r32(Reg::ecx);
    e.push_r32(Reg::ebx);
    e.mov_r32_r32(Reg::ebx, Reg::eax);
    if (element_class != nullptr) {
        if (auto status = emit_class_element_construct_fields(
                ctx, *element_class);
            !status.ok()) {
            return status;
        }
    } else if (auto status =
                   emit_container_construct_fields(ctx, element_struct->fields);
               !status.ok()) {
        return status;
    }
    if (element_struct != nullptr) {
        ast::Ref lifecycle_ref;
        if (support_element_lifecycle(ctx, *element_struct, true,
                                      lifecycle_ref)) {
            if (auto status = emit_support_lifecycle_call(
                    ctx, *element_struct, Reg::ebx, true);
                !status.ok()) {
                return status;
            }
        }
    }
    e.pop_r32(Reg::ebx);
    e.pop_r32(Reg::ecx);
    e.inc_mem(mem(Reg::esp));
    e.jmp_label(elem_loop);
    e.bind_label(elem_done);
    e.bind_label(done);
    e.add_r32_imm32(Reg::esp, 4);  // 丢弃起始下标
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebx);
    return {};
}

// 把 base 指向的 size 字节块清零（4B 步长 + 尾字节；结构槽宽恒为 4 的
// 倍数，尾字节分支只作防御）。只用 base/eax/ecx。
void emit_clear_block(Context& ctx, Reg base, std::uint32_t size) {
    X86Emitter& e = ctx.emitter;
    const LabelId loop = e.create_label();
    const LabelId done = e.create_label();
    e.xor_r32_r32(Reg::ecx, Reg::ecx);
    e.bind_label(loop);
    e.cmp_r32_imm32(Reg::ecx, size);
    e.jcc_label(Condition::ae, done);
    e.mov_mem_imm32(mem(base, Reg::ecx, 1, 0), 0);
    e.add_r32_imm32(Reg::ecx, 4);
    e.jmp_label(loop);
    e.bind_label(done);
}

// 元素型支持库对象合成布局的非零默认值（ECL 序言：_krnl_MMalloc 后清零，
// 再按元素 m_nDefault 写 4B 值；eGridButton 实测 +16/-1/+24）以及文本元素
// 默认值（ECL OBJ：字体 FontName 在初始化时 `MMalloc(5)` 并复制 "宋体"，
// 不是引用支持库常量；析构随文本字段 MFree）。
common::Status emit_struct_defaults(Context& ctx, const StructLayout& layout,
                                    Reg base) {
    for (const StructDefault& item : layout.defaults) {
        ctx.emitter.mov_mem_imm32(
            mem(base, static_cast<std::int32_t>(item.offset)), item.value);
        if (item.size == 8) {
            // m_nDefault 是 32 位；8B 槽的高 4B 取符号扩展。
            const std::uint32_t high =
                (static_cast<std::int32_t>(item.value) < 0) ? 0xFFFFFFFFu : 0u;
            ctx.emitter.mov_mem_imm32(
                mem(base, static_cast<std::int32_t>(item.offset) + 4), high);
        }
    }
    for (const StructTextDefault& item : layout.text_defaults) {
        // 基址寄存器统一保存到栈上：文本常量发射与深拷贝 helper 会改写
        // eax/ecx/edx（调用点目前都传 Reg::eax）。
        ctx.emitter.push_r32(base);
        // 元数据是 UTF-8，发射为 GBK NUL 结尾常量。
        if (auto status = emit_gbk_text_constant(ctx, item.text);
            !status.ok()) {
            return status;
        }
        // 复制到独立堆块（len+1 字节），与 ECL 的 MMalloc+rep movsb 一致。
        emit_text_deep_copy_eax(ctx);
        ctx.emitter.pop_r32(Reg::ecx);
        ctx.emitter.mov_mem_r32(
            mem(Reg::ecx, static_cast<std::int32_t>(item.offset)), Reg::eax);
    }
    return {};
}

// W20c2c：构造一个类元素对象块（ebx = 已清零的对象块）。先写 +0 运行期
// 类编号，再构造成员（含嵌套结构/成员数组），最后按 root → self 调用
// `_初始化` 链。ECL 实测：元素对象先于外层容器 `_初始化` 构造。
common::Status emit_member_arrays_construct(
    Context& ctx, const std::vector<StructField>& fields,
    std::int32_t base_disp) {
    ctx.emitter.push_r32(Reg::ebx);
    ctx.emitter.lea_r32_mem(Reg::ebx, mem(Reg::ebp, base_disp));
    auto status = emit_container_construct_fields(ctx, fields);
    ctx.emitter.pop_r32(Reg::ebx);
    return status;
}

// 全局/程序集结构或类变量：.data 中的槽是 4B 指针，启动方法序言幂等
// 分配对象/结构块（槽为 0 才分配）、清零并递归构造嵌套结构/类字段/
// 成员数组，最后调用 `_初始化` 链。ECL 在 _启动子程序 前按声明顺序完成
// 全部全局容器构造；纯标量结构同样分配父块（地址语义）。
common::Status emit_global_struct_initializers(Context& ctx, const DataVariable* only) {
    for (const DataVariable& data : ctx.data_layout.variables) {
        if (only != nullptr && &data != only) continue;
        if (data.suppress_lifecycle) continue;  // C25-1：死分支静态局部
        if (!data.is_struct && !data.is_class) continue;
        const StructLayout* structure =
            data.is_struct ? ctx.data_layout.find_struct(data.type_code)
                           : nullptr;
        const ClassLayout* klass =
            data.is_class ? ctx.data_layout.find_class(data.class_type)
                          : nullptr;
        if (structure == nullptr && klass == nullptr) continue;
        std::uint32_t block_size = 0;
        if (structure != nullptr) {
            block_size =
                data.struct_size != 0 ? data.struct_size : structure->size;
        } else {
            block_size = data.class_block_size != 0
                             ? data.class_block_size
                             : klass->size;
        }
        const LabelId skip = ctx.emitter.create_label();
        emit_load_data_dword(ctx, data, 0, Reg::ecx);
        ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
        ctx.emitter.jcc_label(Condition::ne, skip);
        ctx.emitter.push_imm32(block_size);
        emit_heap_call(ctx, "_krnl_MMalloc");
        ctx.emitter.add_r32_imm32(Reg::esp, 4);
        emit_store_data_reg(ctx, data, 0, Reg::eax);
        emit_clear_block(ctx, Reg::eax, block_size);
        if (structure != nullptr) {
            if (auto status = emit_struct_defaults(ctx, *structure, Reg::eax);
                !status.ok()) {
                return status;
            }
        }
        ctx.emitter.push_r32(Reg::ebx);
        ctx.emitter.mov_r32_r32(Reg::ebx, Reg::eax);
        common::Status status;
        if (structure != nullptr) {
            if (struct_fields_have_owned_fields(ctx, structure->fields)) {
                status = emit_container_construct_fields(
                    ctx, structure->fields);
            }
        } else {
            ctx.class_construct_path.push_back(klass->type_code);
            status = emit_class_element_construct_fields(ctx, *klass);
            ctx.class_construct_path.pop_back();
        }
        if (status.ok() && structure != nullptr) {
            ast::Ref lifecycle_ref;
            if (support_element_lifecycle(ctx, *structure, true,
                                          lifecycle_ref)) {
                status = emit_support_lifecycle_call(
                    ctx, *structure, Reg::ebx, true);
            }
        }
        ctx.emitter.pop_r32(Reg::ebx);
        if (!status.ok()) return status;
        ctx.emitter.bind_label(skip);
    }
    return {};
}

// W20c2：启动序言按**声明顺序**构造全部全局/程序集容器（数组元素、
// 结构、类）。ECL 实测：全局变量按声明顺序构造/析构（混合结构、类与
// 数组时也不分组）。旧实现先数组后结构/类，marker 顺序与 ECL 不同。
common::Status emit_global_initializers_in_order(Context& ctx) {
    for (const DataVariable& data : ctx.data_layout.variables) {
        if (data.suppress_lifecycle) continue;  // C25-1：死分支静态局部
        if (data.is_array) {
            if (!data.is_dynamic) {
                emit_global_fixed_array_initializer(ctx, data);
            } else if (ctx.options.allocate_dynamic_array_heads) {
                emit_global_dynamic_array_initializer(ctx, data);
            }
            continue;
        }
        if (data.is_library_box) {
            // 第三方支持库盒式对象全局/成员：ECL 启动序言
            // `MMalloc(4) → *块=0 → 写槽 → 构造命令(接收者=块)`
            // （jd-ecl.exe 0x8944e1，e2ee 原子操作对象）。槽已非空时跳过。
            const LabelId skip = ctx.emitter.create_label();
            emit_load_data_dword(ctx, data, 0, Reg::eax);
            ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
            ctx.emitter.jcc_label(Condition::ne, skip);
            ctx.emitter.push_imm32(4);
            emit_heap_call(ctx, "_krnl_MMalloc");
            ctx.emitter.add_r32_imm32(Reg::esp, 4);
            ctx.emitter.mov_mem_imm32(mem(Reg::eax, 0), 0);
            emit_store_data_reg(ctx, data, 0, Reg::eax);
            StructLayout lifecycle;
            lifecycle.type_code = data.box_type_code;
            lifecycle.from_support_element = true;
            lifecycle.lifecycle_ctor = data.box_ctor;
            if (auto status = emit_support_lifecycle_call(
                    ctx, lifecycle, Reg::eax, true);
                !status.ok()) {
                return status;
            }
            ctx.emitter.bind_label(skip);
            continue;
        }
        if (data.type == ValueType::Object) {
            // 全局/静态局部 `对象`：启动序言 MMalloc(8)+清零并写槽
            // （ECL tmp/objprobe/global/ecl.dis 0x162；槽为 0 时幂等）。
            const LabelId skip = ctx.emitter.create_label();
            emit_load_data_dword(ctx, data, 0, Reg::eax);
            ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
            ctx.emitter.jcc_label(Condition::ne, skip);
            emit_object_init_eax(ctx);
            emit_store_data_reg(ctx, data, 0, Reg::eax);
            ctx.emitter.bind_label(skip);
            continue;
        }
        if (data.type == ValueType::Variant) {
            // 全局/静态局部 `变体型`：ECL 启动序言 MMalloc(16)+清零+vt=3
            // 并写 4B 槽（tmp/r-unblocked/varrret/ecl.dis 0x21e/0x254）。
            const LabelId skip = ctx.emitter.create_label();
            emit_load_data_dword(ctx, data, 0, Reg::eax);
            ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
            ctx.emitter.jcc_label(Condition::ne, skip);
            emit_variant_init_eax(ctx);
            emit_store_data_reg(ctx, data, 0, Reg::eax);
            ctx.emitter.bind_label(skip);
            continue;
        }
        if (!data.is_struct && !data.is_class) continue;
        if (auto status = emit_global_struct_initializers(ctx, &data);
            !status.ok()) {
            return status;
        }
    }
    return {};
}

// 全局/程序集类变量的进程级析构（启动方法退出前）：按运行期类编号
// W20c2：全局/程序集结构变量的进程级析构（启动方法退出前）。
// .data 槽是 4B 结构块指针；块由启动序言 MMalloc。递归释放文本/字节集/
// 成员数组/类字段（含类 `_销毁`）后 MFree 父块并清槽。旧实现只清理
// 全局数组与全局类变量，结构变量及其拥有型字段/类元素一直泄漏。
common::Status emit_global_cleanup_in_order(Context& ctx) {
    for (const DataVariable& data : ctx.data_layout.variables) {
        if (data.suppress_lifecycle) continue;  // C25-1：死分支静态局部
        if (data.is_array) {
            if (auto status = emit_global_array_cleanup(ctx, &data);
                !status.ok()) {
                return status;
            }
        } else if (data.is_struct) {
            if (auto status = emit_global_struct_cleanup(ctx, &data);
                !status.ok()) {
                return status;
            }
        } else if (data.is_class) {
            if (auto status = emit_global_class_cleanup(ctx, &data);
                !status.ok()) {
                return status;
            }
        } else if (data.is_library_box) {
            // 盒式对象：非空时调用析构命令（接收者=块），再 MFree 块并
            // 清槽（ECL jd-ecl.exe 0x8966e7：BaseRelease → MFree）。
            const LabelId skip = ctx.emitter.create_label();
            emit_load_data_dword(ctx, data, 0, Reg::eax);
            ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
            ctx.emitter.jcc_label(Condition::e, skip);
            ctx.emitter.push_r32(Reg::eax);  // 保存块指针
            if (data.box_dtor != kNoLifecycleCommand) {
                StructLayout lifecycle;
                lifecycle.type_code = data.box_type_code;
                lifecycle.from_support_element = true;
                lifecycle.lifecycle_dtor = data.box_dtor;
                if (auto status = emit_support_lifecycle_call(
                        ctx, lifecycle, Reg::eax, false);
                    !status.ok()) {
                    return status;
                }
            }
            ctx.emitter.pop_r32(Reg::eax);
            ctx.emitter.push_r32(Reg::eax);
            emit_heap_call(ctx, "_krnl_MFree");
            ctx.emitter.add_r32_imm32(Reg::esp, 4);
            emit_store_data_imm32(ctx, data, 0, 0);
            ctx.emitter.bind_label(skip);
        } else if (data.type == ValueType::Object) {
            // 全局/静态局部 `对象`：进程退出前 ObjClear + MFree 并清槽
            // （ECL tmp/objprobe/global/ecl.dis 0x1d2）。
            const LabelId skip = ctx.emitter.create_label();
            emit_load_data_dword(ctx, data, 0, Reg::eax);
            ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
            ctx.emitter.jcc_label(Condition::e, skip);
            emit_object_clear_free(ctx, Reg::eax);
            emit_store_data_imm32(ctx, data, 0, 0);
            ctx.emitter.bind_label(skip);
        } else if (data.type == ValueType::Variant) {
            // 全局/静态局部 `变体型`：ECL 在程序退出清理例程里对每个
            // 全局/静态 Variant 做 VariantClear + MFree（varrret/ecl.dis
            // 0x28b 起的清理例程）。复用局部退出协议。
            const LabelId skip = ctx.emitter.create_label();
            emit_load_data_dword(ctx, data, 0, Reg::eax);
            ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
            ctx.emitter.jcc_label(Condition::e, skip);
            emit_variant_clear_free(ctx, Reg::eax);
            emit_store_data_imm32(ctx, data, 0, 0);
            ctx.emitter.bind_label(skip);
        }
    }
    return {};
}

// 计算链式下标 a[i][j]…（1 基，行主序）的元素地址，结果写入 target
//（不得为 esp）。统一寻址：
//   地址 = 块 + 4 + 4*[块] + (线性下标 - 1) * element_size
// 不再依赖编译期固定元素偏移：定长/动态/成员数组的块头都可能在运行期
// 被重定义数组/加入成员改写（append 后 nDims 变为 1）。
//
// 链式深度 >1 时必须等于运行期 nDims（ECL 实测：append 后 a[1][3] 报
// 运行期错误）；单下标按平铺语义，不受深度限制（a[7] 在多维数组上合法）。
// 只用 eax/ecx/edx 与栈（序言未保存 ebx/esi/edi）。
common::Status emit_component_source_pair(Context& ctx, ast::ExprId id,
                                          std::uint32_t expected_code) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) {
        return common::Status::failure(
            "codegen: 组件型对象源表达式缺失");
    }
    const std::uint32_t expected = expected_code & ~0x20000000u;
    if (expr->kind == ast::ExprKind::CallExpr) {
        const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
        if (ref != nullptr && is_unit_result_command(ctx, *ref)) {
            ValueType result_type = ValueType::Int;
            if (auto status = emit_library_call(
                    ctx, *ref, expr->kids, true, &result_type, expr->expr_a,
                    expr->extra, true);
                !status.ok()) {
                return status;
            }
            // eax=obj / edx=unit / ecx=typeCode（ECL 运行期类型检查）。
            if (expected != 0) {
                const LabelId ok = ctx.emitter.create_label();
                ctx.emitter.cmp_r32_imm32(Reg::ecx, expected);
                ctx.emitter.jcc_label(Condition::e, ok);
                ctx.emitter.push_imm32(
                    static_cast<std::uint32_t>(ctx.emitter.size()));
                ctx.emitter.push_imm32(ctx.method.tag);
                ctx.emitter.push_imm32(kErrorUnitTypeMismatch);
                emit_extern_call(ctx, "_krnl_MReportError");
                ctx.emitter.add_r32_imm32(Reg::esp, 12);
                ctx.emitter.bind_label(ok);
            }
            ctx.emitter.push_r32(Reg::edx);  // unit
            ctx.emitter.push_r32(Reg::eax);  // obj
            return {};
        }
    }
    // 组件型对象元素赋值的源是普通调用表达式（用户方法/库命令返回组件）：
    // 调用结果 EDX:EAX = {obj,unit}，直接作为元素 8B 值；不 clone、不析构
    // 旧元素（ECL OBJ 实测，component-return-remaining.md §3.2）。
    // 类型检查必须在求值前完成，类型不匹配报 ECL 10044。
    if (expr->kind == ast::ExprKind::CallExpr) {
        auto code = expression_type_code(ctx, id, 0);
        if (!code.ok()) return code.status();
        const std::uint32_t source = code.value() & ~0x20000000u;
        if (support_object_kind(ctx, source) != SupportObjectKind::Component) {
            return common::Status::failure(
                "codegen: ECL_10044: 组件型对象数组元素赋值的源不是组件返回"
                "（源类型码 0x" + std::to_string(source) + "）");
        }
        if (expected != 0 && source != expected) {
            return common::Status::failure(
                "codegen: ECL_10044: 组件型对象数组元素类型不匹配（目标 0x" +
                std::to_string(expected) + "，源 0x" +
                std::to_string(source) + "）");
        }
        if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
            return status;
        }
        ctx.emitter.push_r32(Reg::edx);  // unit
        ctx.emitter.push_r32(Reg::eax);  // obj
        return {};
    }
    if (expr->kind == ast::ExprKind::Member ||
        expr->kind == ast::ExprKind::RefExpr) {
        auto object = resolve_object_ref_expr(ctx, *expr, 0);
        if (object.ok() && object.value().window_tag != 0 &&
            object.value().unit_tag != 0) {
            ctx.emitter.push_imm32(object.value().unit_tag);
            ctx.emitter.push_imm32(object.value().window_tag);
            return {};
        }
    }
    auto code = expression_type_code(ctx, id, 0);
    if (!code.ok()) return code.status();
    const std::uint32_t source = code.value() & ~0x20000000u;
    if (support_object_kind(ctx, source) != SupportObjectKind::Component) {
        return common::Status::failure(
            "codegen: 组件型对象数组的元素赋值/加入成员需要组件型对象源"
            "（实参类型码 0x" + std::to_string(source) + "）");
    }
    if (expected != 0 && source != expected) {
        return common::Status::failure(
            "codegen: 组件型对象数组元素类型不匹配（目标 0x" +
            std::to_string(expected) + "，源 0x" +
            std::to_string(source) + "）");
    }
    if (auto status = emit_storage_address(ctx, id, Reg::edx, 0);
        !status.ok()) {
        return status;
    }
    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::edx, 4));
    ctx.emitter.push_r32(Reg::ecx);  // unit
    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::edx));
    ctx.emitter.push_r32(Reg::ecx);  // obj
    return {};
}

// 加入成员(array, value)：一维追加，重新分配精确大小的块。
// 追加单个元素（emit_append_element 的内核；数组字面量会按元素逐个调用）。
common::Status emit_append_element(Context& ctx, const ast::Range& args) {
    if (args.count != 2 ||
        args.begin + args.count >
            ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: 加入成员 requires array and value");
    }
    auto found = array_command_ref(
        ctx, ctx.program.arena.expr_children[args.begin]);
    if (!found.ok()) return found.status();
    const ArrayRef array = found.value();
    const ast::ExprId value_id =
        ctx.program.arena.expr_children[args.begin + 1];
    const ast::Expr* value = ast::expr_at(ctx.program, value_id);
    // 数组字面量作为“值列表”：ECL `加入成员(a, {1,2})` 逐元素追加，
    // `{#K}` 按常量值追加（实测 a 得到 1 个元素 7）。结构/类/组件/
    // 字节集/变体型元素的字面量不是值列表，仍按单值处理。
    const bool literal_value_list =
        array.element_type != ValueType::Struct &&
        array.element_type != ValueType::Binary &&
        array.element_type != ValueType::Variant &&
        !array.element_is_struct && !array.element_is_class &&
        !array.element_is_component;
    if (value != nullptr && value->kind == ast::ExprKind::Array &&
        literal_value_list &&
        value->kids.begin + value->kids.count <=
            ctx.program.arena.expr_children.size()) {
        for (std::uint32_t i = 0; i < value->kids.count; ++i) {
            const ast::ExprId element_id =
                ctx.program.arena.expr_children[value->kids.begin + i];
            if (auto status = emit_append_one(ctx, array, element_id);
                !status.ok()) {
                return status;
            }
        }
        return {};
    }
    return emit_append_one(ctx, array, value_id);
}

common::Status emit_clear_array(Context& ctx, const ast::Range& args) {
    if (args.count != 1 ||
        args.begin + args.count >
            ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: 清除数组 requires one array argument");
    }
    auto found = array_command_ref(
        ctx, ctx.program.arena.expr_children[args.begin]);
    if (!found.ok()) return found.status();
    if (found.value().is_member) {
        // 成员数组：逐元素释放文本/字节集/结构元素后整块丢弃，槽重置为
        // econst 空数组头（ECL：清除数组后是“单维 0 成员数组”，不是 NULL；
        // 否则结构元素深拷贝会把 NULL 带到宿主的每个元素，ECL 编译的 EPK
        // 数组 helper 解引用即 AV）。
        if (auto status =
                emit_member_array_free_block(ctx, found.value(), true);
            !status.ok()) {
            return status;
        }
        emit_array_reset_empty(ctx, found.value());
        return {};
    }
    // 局部/全局/数组参数：先逐元素释放文本/字节集元素（定长栈块也释放
    // 元素），owned 堆块再释放块本身；随后槽重置为 econst 默认空数组头
    //（ECL §3.3）。
    if (auto status = emit_release_owned_with_elements(ctx, found.value());
        !status.ok()) {
        return status;
    }
    emit_array_reset_empty(ctx, found.value());
    return {};
}

// 复制数组(dst, src)：按 src 块头深拷贝到新的堆块。
common::Status emit_copy_array(Context& ctx, const ast::Range& args) {
    if (args.count != 2 ||
        args.begin + args.count >
            ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: 复制数组 requires destination and source");
    }
    auto found = array_command_ref(
        ctx, ctx.program.arena.expr_children[args.begin]);
    if (!found.ok()) return found.status();
    const ArrayRef array = found.value();
    const std::uint32_t element_size = array.element_size;

    const ast::ExprId src_id =
        ctx.program.arena.expr_children[args.begin + 1];
    const ast::Expr* src_expr = ast::expr_at(ctx.program, src_id);
    if (array.element_is_struct || array.element_is_class) {
        if (src_expr == nullptr ||
            (src_expr->kind != ast::ExprKind::RefExpr &&
             src_expr->kind != ast::ExprKind::Member)) {
            return common::Status::failure(
                "codegen: 复制数组的结构/类数组源必须是数组变量");
        }
        auto source = resolve_array_ref(ctx, *src_expr);
        if (!source.ok()) return source.status();
        const bool both_struct =
            array.element_is_struct && source.value().element_is_struct &&
            array.element_struct != nullptr &&
            source.value().element_struct != nullptr &&
            array.element_struct->type_code ==
                source.value().element_struct->type_code;
        const bool both_class =
            array.element_is_class && source.value().element_is_class &&
            array.element_class != nullptr &&
            source.value().element_class != nullptr &&
            array.element_class->type_code ==
                source.value().element_class->type_code;
        if (!both_struct && !both_class) {
            return common::Status::failure(
                "codegen: 复制数组的结构/类元素类型不匹配");
        }
    }
    if (auto status = emit_expr(ctx, src_id, 0); !status.ok()) {
        return status;
    }
    // W20b2 阶段 2a：复用统一克隆 helper（新块头按源运行期维数；
    // 文本元素逐元素深拷贝，其余元素整块字节拷贝）。
    if (auto status = emit_clone_array_block_eax(
            ctx, element_size, array.element_type, array.element_struct,
            array.element_class);
        !status.ok()) {
        return status;
    }
    ctx.emitter.push_r32(Reg::eax);  // 新块（源为空时 0）
    if (array.is_member) {
        // 目标旧块被整体丢弃（新块已深拷贝，含文本元素），可安全逐元素释放。
        if (auto status = emit_member_array_free_block(ctx, array, true);
            !status.ok()) {
            return status;
        }
    } else {
        // 目标旧元素同样归旧块独占：新块已是深拷贝，逐元素释放（ECL §3.3）。
        if (auto status = emit_release_owned_with_elements(ctx, array);
            !status.ok()) {
            return status;
        }
    }
    ctx.emitter.pop_r32(Reg::eax);
    const LabelId out = ctx.emitter.create_label();
    const LabelId empty = ctx.emitter.create_label();
    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.jcc_label(Condition::e, empty);
    emit_array_store_block(ctx, array, Reg::eax);
    emit_array_owned_set(ctx, array, 1);
    ctx.emitter.jmp_label(out);
    ctx.emitter.bind_label(empty);
    // 源为空：目标也清空（与清除数组一致）。
    emit_array_reset_empty(ctx, array);
    ctx.emitter.bind_label(out);
    return {};
}

// 取数组下标(array[, 维])：返回该维上界；空数组/越界维返回 0。
common::Status emit_array_ubound(Context& ctx, const ast::Range& args) {
    if (args.count < 1 || args.count > 2 ||
        args.begin + args.count >
            ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: 取数组下标 requires array and optional dimension");
    }
    const ast::ExprId array_id =
        ctx.program.arena.expr_children[args.begin];
    {
        const ast::Expr* arg = ast::expr_at(ctx.program, array_id);
        if (arg == nullptr) {
            return common::Status::failure(
                "codegen: 取数组下标 requires an array variable or literal");
        }
        // B100-T9：ECL 对“非数组变量/数值算术表达式”接受并**先求值实参**，
        // 随后固定返回 0（tmp/t9 ECL 静态 OBJ：`取数组下标(i＋1, 1)` 仍
        // 发射 i＋1 的求值序列，结果槽写 0）。左值数组路径保持原样。
        bool array_form = false;
        if (arg->kind == ast::ExprKind::RefExpr ||
            arg->kind == ast::ExprKind::Member) {
            auto is_array = expression_is_array_variable(ctx, *arg);
            if (!is_array.ok()) return is_array.status();
            array_form = is_array.value();
        } else if (arg->kind == ast::ExprKind::Array) {
            array_form = true;
        }
        if (!array_form) {
            if (auto status = emit_expr(ctx, array_id, 0); !status.ok()) {
                return status;
            }
            if (type_of(ctx, array_id) == ValueType::Double) {
                ctx.emitter.fstp_st(0);  // 丢弃临时值，保持 x87 栈平衡
            }
            // ECL 对非数组实参仍求值第二维表达式（tmp/t9/extra3/ubound_dim：
            // `取数组下标(i＋1, 取整(j))` 调用 `_krnln_fnInt` 后丢弃）。
            if (args.count == 2) {
                const ast::ExprId dim_id =
                    ctx.program.arena.expr_children[args.begin + 1];
                if (auto status = emit_expr(ctx, dim_id, 0); !status.ok()) {
                    return status;
                }
                emit_value_to_int(ctx, type_of(ctx, dim_id));
            }
            ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
            return {};
        }
        if (arg->kind == ast::ExprKind::RefExpr ||
            arg->kind == ast::ExprKind::Member) {
            auto resolved = resolve_array_ref(ctx, *arg);
            if (!resolved.ok()) return resolved.status();
        }
    }
    if (args.count == 1) {
        if (auto status = emit_expr(ctx, array_id, 0); !status.ok()) {
            return status;
        }
        ctx.emitter.push_r32(Reg::eax);
        ctx.emitter.mov_r32_imm32(Reg::ecx, 1);
        ctx.emitter.pop_r32(Reg::eax);
    } else {
        const ast::ExprId dim_id =
            ctx.program.arena.expr_children[args.begin + 1];
        if (auto status = emit_expr(ctx, dim_id, 0); !status.ok()) {
            return status;
        }
        emit_value_to_int(ctx, type_of(ctx, dim_id));
        ctx.emitter.push_r32(Reg::eax);
        if (auto status = emit_expr(ctx, array_id, 0); !status.ok()) {
            return status;
        }
        ctx.emitter.pop_r32(Reg::ecx);
    }

    const LabelId zero = ctx.emitter.create_label();
    const LabelId out = ctx.emitter.create_label();
    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.jcc_label(Condition::e, zero);
    ctx.emitter.cmp_r32_imm32(Reg::ecx, 1);
    ctx.emitter.jcc_label(Condition::l, zero);
    ctx.emitter.cmp_r32_mem(Reg::ecx, mem(Reg::eax));
    ctx.emitter.jcc_label(Condition::g, zero);
    ctx.emitter.dec_r32(Reg::ecx);
    ctx.emitter.mov_r32_mem(
        Reg::eax, mem(Reg::eax, Reg::ecx, 4, 4));
    ctx.emitter.jmp_label(out);
    ctx.emitter.bind_label(zero);
    ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.bind_label(out);
    return {};
}

}  // namespace detail
}  // namespace ecxx::codegen
