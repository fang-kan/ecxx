#include "codegen/method_codegen_internal.h"

#include "codegen/linkimage_diag.h"

namespace ecxx::codegen {
namespace detail {
namespace {
void emit_call_symbol(Context& ctx, std::string_view symbol);
common::Status emit_push_component_obj_unit(
    Context& ctx, const ControlPropertyAccess& access);
Condition integer_condition(std::uint16_t op);
Condition double_condition(std::uint16_t op);
void emit_int_binary(Context& ctx, std::uint16_t op, ast::ExprId left,
                     ast::ExprId right);
void emit_long_compare(Context& ctx, std::uint16_t op, ast::ExprId left,
                       ast::ExprId right);
void emit_long_bit(Context& ctx, std::uint16_t op, ast::ExprId left,
                   ast::ExprId right);
void emit_double_compare_epsilon(Context& ctx, std::uint16_t op);
void emit_double_binary(Context& ctx, std::uint16_t op, ast::ExprId left,
                        ast::ExprId right, ValueType left_type,
                        ValueType right_type);
common::Status emit_krnln_double_binary(Context& ctx, const char* symbol,
                                        std::uint32_t command_index,
                                        ast::ExprId left, ast::ExprId right);
common::Status emit_logical(Context& ctx, std::uint16_t op, ast::ExprId left,
                            ast::ExprId right, ValueType left_type,
                            ValueType right_type);
common::Status emit_component_compare_expr(Context& ctx, std::uint16_t op,
                                           ast::ExprId left,
                                           ast::ExprId right);
void ensure_text_copy_helper(Context& ctx);
void ensure_bin_cmp_helper(Context& ctx);
common::Status emit_bin_concat_expr(Context& ctx, ast::ExprId left,
                                    ast::ExprId right);
common::Status emit_bin_compare_expr(Context& ctx, std::uint16_t op,
                                     ast::ExprId left, ast::ExprId right);
common::Status emit_text_concat(Context& ctx, ast::ExprId left,
                                ast::ExprId right);
void ensure_text_cmp_helper(Context& ctx);
void ensure_text_prefix_helper(Context& ctx);
common::Status emit_text_compare(Context& ctx, std::uint16_t op,
                                 ast::ExprId left, ast::ExprId right);
void emit_call_symbol(Context& ctx, std::string_view symbol) {
    const std::size_t start = ctx.emitter.size();
    ctx.emitter.call_rel32(0);
    if (ctx.options.call_abi == CallAbi::kLinkImage) {
        if (const auto help = help_offset_for_symbol(symbol);
            help.has_value()) {
            ctx.fixups.push_back(ctx.fixup(
                static_cast<std::uint32_t>(start + 1),
                help_symbol_for_offset(*help), kRelRel32));
            return;
        }
    }
    ctx.fixups.push_back(
        ctx.fixup(static_cast<std::uint32_t>(start + 1), symbol, kRelRel32));
}

common::Status emit_push_component_obj_unit(
    Context& ctx, const ControlPropertyAccess& access) {
    X86Emitter& e = ctx.emitter;
    if (access.component_data != nullptr) {
        emit_load_data_dword(ctx, *access.component_data, 4, Reg::ecx);
        e.push_r32(Reg::ecx);
        emit_load_data_dword(ctx, *access.component_data, 0, Reg::ecx);
        e.push_r32(Reg::ecx);
        return {};
    }
    if (access.component_addr_expr != 0) {
        if (auto status = emit_storage_address(
                ctx, access.component_addr_expr, Reg::edx, 0);
            !status.ok()) {
            return status;
        }
        e.mov_r32_mem(Reg::ecx, mem(Reg::edx, 4));
        e.push_r32(Reg::ecx);
        e.mov_r32_mem(Reg::ecx, mem(Reg::edx));
        e.push_r32(Reg::ecx);
        return {};
    }
    e.mov_r32_mem(Reg::ecx, mem(Reg::ebp, access.component_disp + 4));
    e.push_r32(Reg::ecx);
    e.mov_r32_mem(Reg::ecx, mem(Reg::ebp, access.component_disp));
    e.push_r32(Reg::ecx);
    return {};
}

Condition integer_condition(std::uint16_t op) {
    switch (op) {
        case kOpEq: return Condition::e;
        case kOpNe: return Condition::ne;
        case kOpLt: return Condition::l;
        case kOpGt: return Condition::g;
        case kOpLe: return Condition::le;
        case kOpGe: return Condition::ge;
        case kOpApprox: return Condition::e;  // 首版按精确相等处理
        default: return Condition::e;
    }
}

Condition double_condition(std::uint16_t op) {
    switch (op) {
        case kOpEq: return Condition::e;
        case kOpNe: return Condition::ne;
        case kOpLt: return Condition::b;
        case kOpGt: return Condition::a;
        case kOpLe: return Condition::be;
        case kOpGe: return Condition::ae;
        case kOpApprox: return Condition::e;
        default: return Condition::e;
    }
}

// 左操作数已压栈（栈顶），右操作数在 eax；结果写回 eax。
void emit_int_binary(Context& ctx, std::uint16_t op, ast::ExprId left,
                     ast::ExprId right) {
    emit_expr(ctx, left, 0);
    // C9-5：通用型（ALL）操作数按运行期 dt 分派（ECL p12 OBJ）。
    if (ctx.expr_all_valid) emit_all_to_scalar(ctx, ValueType::Int);
    ctx.emitter.push_r32(Reg::eax);
    emit_expr(ctx, right, 0);
    if (ctx.expr_all_valid) emit_all_to_scalar(ctx, ValueType::Int);
    emit_int_binary_top(ctx, op);
}

// 批 3d：64 位整数比较（EDX:EAX 表达式约定）。与 ECL OBJ 一致：先比较
// 有符号高 dword，相等时再按无符号比较低 dword（peek 用 jb/ja）。
void emit_long_compare(Context& ctx, std::uint16_t op, ast::ExprId left,
                       ast::ExprId right) {
    emit_expr(ctx, left, 0);
    if (ctx.expr_all_valid) emit_all_to_scalar(ctx, ValueType::Long);
    emit_value_to_long(ctx, type_of(ctx, left));
    ctx.emitter.push_r32(Reg::edx);  // 左 hi
    ctx.emitter.push_r32(Reg::eax);  // 左 lo（[esp]）
    emit_expr(ctx, right, 0);
    if (ctx.expr_all_valid) emit_all_to_scalar(ctx, ValueType::Long);
    emit_value_to_long(ctx, type_of(ctx, right));
    const LabelId lt = ctx.emitter.create_label();
    const LabelId gt = ctx.emitter.create_label();
    const LabelId eq = ctx.emitter.create_label();
    const LabelId done = ctx.emitter.create_label();
    ctx.emitter.cmp_r32_mem(Reg::edx, mem(Reg::esp, 4));  // right_hi vs left_hi
    // cmp 的方向：edx - [esp+4]。jl → right<left，即 left>right。
    ctx.emitter.jcc_label(Condition::l, gt);
    ctx.emitter.jcc_label(Condition::g, lt);
    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
    ctx.emitter.cmp_r32_r32(Reg::ecx, Reg::eax);  // left_lo vs right_lo
    ctx.emitter.jcc_label(Condition::b, lt);
    ctx.emitter.jcc_label(Condition::a, gt);
    ctx.emitter.jmp_label(eq);
    const auto emit_bool = [&ctx](bool value) {
        ctx.emitter.mov_r32_imm32(Reg::eax, value ? 1u : 0u);
    };
    ctx.emitter.bind_label(lt);
    emit_bool(op == kOpLt || op == kOpLe || op == kOpNe);
    ctx.emitter.jmp_label(done);
    ctx.emitter.bind_label(gt);
    emit_bool(op == kOpGt || op == kOpGe || op == kOpNe);
    ctx.emitter.jmp_label(done);
    ctx.emitter.bind_label(eq);
    emit_bool(op == kOpEq || op == kOpLe || op == kOpGe ||
              op == kOpApprox);
    ctx.emitter.bind_label(done);
    ctx.emitter.add_r32_imm32(Reg::esp, 8);
}

// 批 3d：64 位按位与/或/异或（两个 dword 各做一次）。
void emit_long_bit(Context& ctx, std::uint16_t op, ast::ExprId left,
                   ast::ExprId right) {
    emit_expr(ctx, left, 0);
    if (ctx.expr_all_valid) emit_all_to_scalar(ctx, ValueType::Long);
    emit_value_to_long(ctx, type_of(ctx, left));
    ctx.emitter.push_r32(Reg::edx);
    ctx.emitter.push_r32(Reg::eax);
    emit_expr(ctx, right, 0);
    if (ctx.expr_all_valid) emit_all_to_scalar(ctx, ValueType::Long);
    emit_value_to_long(ctx, type_of(ctx, right));
    // 结果写回左操作数槽：lo/ hi 分别与 right 的 eax/edx 运算。
    const auto apply = [&ctx, op](const Mem& dst, Reg src) {
        if (op == kOpBitAnd) ctx.emitter.and_mem_r32(dst, src);
        else if (op == kOpBitOr) ctx.emitter.or_mem_r32(dst, src);
        else ctx.emitter.xor_mem_r32(dst, src);
    };
    apply(mem(Reg::esp), Reg::eax);
    apply(mem(Reg::esp, 4), Reg::edx);
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
    ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));
    ctx.emitter.add_r32_imm32(Reg::esp, 8);
}

// ECL 浮点比较容差：double 1e-7（ECL 反汇编常量字节
// 48 AF BC 9A F2 D7 7A 3E，即 0x3E7AD7F29ABCAF48）。
//   =  : |a-b| <= eps      <> : |a-b| >  eps
//   <  : a-b  < -eps       >  : a-b  >  eps
//   <= : a-b <=  eps       >= : a-b >= -eps
void emit_double_compare_epsilon(Context& ctx, std::uint16_t op) {
    // st0 = a - b，存回右操作数槽。
    ctx.emitter.fld_mem64(mem(Reg::esp, 8));
    ctx.emitter.fsub_mem64(mem(Reg::esp));
    ctx.emitter.fstp_mem64(mem(Reg::esp));
    // = / <> 需要 |d|：直接清零 double 高 dword 的符号位
    //（x87 无 fabs 发射接口；存回内存不影响比较语义）。
    const bool use_abs = (op == kOpEq || op == kOpNe);
    if (use_abs) {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        ctx.emitter.and_r32_imm32(Reg::eax, 0x7FFFFFFFu);
        ctx.emitter.mov_mem_r32(mem(Reg::esp, 4), Reg::eax);
    }
    // 阈值 ±1e-7 压栈（高 dword 先压），d 仍在 [esp+8]。
    const bool negative_threshold = (op == kOpLt || op == kOpGe);
    std::uint32_t high = kFloatCompareEpsHigh;
    if (negative_threshold) high |= 0x80000000u;
    ctx.emitter.push_imm32(high);
    ctx.emitter.push_imm32(kFloatCompareEpsLow);
    ctx.emitter.fld_mem64(mem(Reg::esp, 8));  // d
    ctx.emitter.fcomp_mem64(mem(Reg::esp));   // 与阈值比较并弹出
    ctx.emitter.add_r32_imm32(Reg::esp, 8);   // 阈值
    ctx.emitter.add_r32_imm32(Reg::esp, 16);  // 参数槽
    ctx.emitter.fnstsw_ax();
    ctx.emitter.sahf();
    Condition condition = Condition::e;
    if (use_abs) {
        condition = (op == kOpEq) ? Condition::be : Condition::a;
    } else {
        switch (op) {
            case kOpLt: condition = Condition::b; break;   // d < -eps
            case kOpGt: condition = Condition::a; break;   // d > +eps
            case kOpLe: condition = Condition::be; break;  // d <= +eps
            case kOpGe: condition = Condition::ae; break;  // d >= -eps
            default: break;
        }
    }
    emit_bool_from_condition(ctx, condition);
}

// 左操作数在 [esp+8]、右操作数在 [esp]（均为 8B double）；清理 16B，
// 结果按表达式约定留在 st0（比较为 eax 0/1）。
void emit_double_binary(Context& ctx, std::uint16_t op, ast::ExprId left,
                        ast::ExprId right, ValueType left_type,
                        ValueType right_type) {
    emit_operand_as_double(ctx, left, left_type);
    emit_operand_as_double(ctx, right, right_type);
    emit_double_binary_top(ctx, op);
}

// 批 3i：`＼`（命令 17 IDiv）/ `％`（命令 18 Mod）走 krnln 实现。
// ECL OBJ（tmp/r-i64var/out5/probe-math.ecl.obj、crt/fnIDiv.dis）：
// `_krnln_fnIDiv(pRet, argc, args)` 的 args[0] = 左操作数（被除数）、
// args[1] = 右操作数（除数），两者都是 {lo, hi, dt=0x80000601} 的 double；
// 结果为 double（静态 pRet / LinkImage EAX:EDX），按约定留在 st0。
// ECL 生成代码先算右值再算左值；栈顶（args[0]）最终是左值。
common::Status emit_krnln_double_binary(Context& ctx, const char* symbol,
                                        std::uint32_t command_index,
                                        ast::ExprId left, ast::ExprId right) {
    X86Emitter& e = ctx.emitter;
    if (auto status = emit_expr(ctx, right, 0); !status.ok()) {
        return status;
    }
    emit_value_to_double(ctx, type_of(ctx, right));
    e.sub_r32_imm32(Reg::esp, 8);
    e.fstp_mem64(mem(Reg::esp));  // [esp] = 右操作数（除数）
    if (auto status = emit_expr(ctx, left, 0); !status.ok()) {
        return status;
    }
    emit_value_to_double(ctx, type_of(ctx, left));
    e.sub_r32_imm32(Reg::esp, 8);
    e.fstp_mem64(mem(Reg::esp));  // [esp] = 左（被除数），[esp+8] = 右
    if (ctx.options.call_abi == CallAbi::kLinkImage) {
        e.sub_r32_imm32(Reg::esp, 24);  // args[0]/args[1]
        // 栈：+24 = 左（args[0]），+32 = 右（args[1]）。
        e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 24));
        e.mov_mem_r32(mem(Reg::esp, 0), Reg::ecx);
        e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 28));
        e.mov_mem_r32(mem(Reg::esp, 4), Reg::ecx);
        e.mov_mem_imm32(mem(Reg::esp, 8), kDtDouble);
        e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 32));
        e.mov_mem_r32(mem(Reg::esp, 12), Reg::ecx);
        e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 36));
        e.mov_mem_r32(mem(Reg::esp, 16), Reg::ecx);
        e.mov_mem_imm32(mem(Reg::esp, 20), kDtDouble);
        e.push_imm32(2);  // argc
        e.mov_r32_imm32(Reg::ebx, command_index * 4u);
        emit_extern_call(ctx, "_krnl_MCallKrnlLibCmd");
        e.add_r32_imm32(Reg::esp, 4 + 24);
        // EAX:EDX = double 位；按表达式约定留在 st0。
        e.push_r32(Reg::edx);
        e.push_r32(Reg::eax);
        e.fld_mem64(mem(Reg::esp));
        e.add_r32_imm32(Reg::esp, 8);
        e.add_r32_imm32(Reg::esp, 16);  // 右/左 double 暂存
        return {};
    }
    e.sub_r32_imm32(Reg::esp, 36);  // pRet 12B + args[0..1] 24B
    e.mov_mem_imm32(mem(Reg::esp, 0), 0);
    e.mov_mem_imm32(mem(Reg::esp, 4), 0);
    e.mov_mem_imm32(mem(Reg::esp, 8), 0);
    // 栈：+36 = 左（args[0]），+44 = 右（args[1]）。
    e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 36));
    e.mov_mem_r32(mem(Reg::esp, 12), Reg::ecx);
    e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 40));
    e.mov_mem_r32(mem(Reg::esp, 16), Reg::ecx);
    e.mov_mem_imm32(mem(Reg::esp, 20), kDtDouble);
    e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 44));
    e.mov_mem_r32(mem(Reg::esp, 24), Reg::ecx);
    e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 48));
    e.mov_mem_r32(mem(Reg::esp, 28), Reg::ecx);
    e.mov_mem_imm32(mem(Reg::esp, 32), kDtDouble);
    e.lea_r32_mem(Reg::eax, mem(Reg::esp, 12));
    e.push_r32(Reg::eax);  // args
    e.push_imm32(2);       // argc
    e.lea_r32_mem(Reg::eax, mem(Reg::esp, 8));
    e.push_r32(Reg::eax);  // pRet
    emit_call_symbol(ctx, symbol);
    e.add_r32_imm32(Reg::esp, 12);
    e.fld_mem64(mem(Reg::esp));  // pRet = double
    e.add_r32_imm32(Reg::esp, 36);
    e.add_r32_imm32(Reg::esp, 16);  // 右/左 double 暂存
    return {};
}

common::Status emit_logical(Context& ctx, std::uint16_t op, ast::ExprId left,
                            ast::ExprId right, ValueType left_type,
                            ValueType right_type) {
    if (auto status = emit_expr(ctx, left, 0); !status.ok()) {
        return status;
    }
    emit_normalize_bool(ctx, left_type);
    // 短路右操作数的 codegen 失败必须向上传播：历史上这里忽略
    // emit_expr 的 Status，把 `module_call_error` 等错误静默吞掉，只按
    // 左操作数发射（zyJson2.6 `_Array_ShellSort` 的 `且` 右操作数）。
    if (op == kOpAnd) {
        const LabelId short_circuit = ctx.emitter.create_label();
        const LabelId done = ctx.emitter.create_label();
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, short_circuit);
        if (auto status = emit_expr(ctx, right, 0); !status.ok()) {
            return status;
        }
        emit_normalize_bool(ctx, right_type);
        ctx.emitter.jmp_label(done);
        ctx.emitter.bind_label(short_circuit);
        ctx.emitter.mov_r32_imm32(Reg::eax, 0);
        ctx.emitter.bind_label(done);
        return {};
    }
    const LabelId short_circuit = ctx.emitter.create_label();
    const LabelId done = ctx.emitter.create_label();
    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.jcc_label(Condition::ne, short_circuit);
    if (auto status = emit_expr(ctx, right, 0); !status.ok()) {
        return status;
    }
    emit_normalize_bool(ctx, right_type);
    ctx.emitter.jmp_label(done);
    ctx.emitter.bind_label(short_circuit);
    ctx.emitter.mov_r32_imm32(Reg::eax, 1);
    ctx.emitter.bind_label(done);
    return {};
}

// 组件引用相等/不等：8B `{obj,unit}` 逐 dword 比较，结果 0/1 在 eax
// （ECL p_compeq/p_compeq3 OBJ：obj 与 unit 都相等才为真；≠ 取反）。
common::Status emit_component_compare_expr(Context& ctx, std::uint16_t op,
                                           ast::ExprId left,
                                           ast::ExprId right) {
    X86Emitter& e = ctx.emitter;
    // 操作数：组件变量/字段/数组元素取 8B 槽；静态 `窗口.控件`/裸控件
    // 对象引用在编译期就是常量 {obj,unit}，不能走 emit_storage_address。
    const auto push_pair = [&ctx, &e](ast::ExprId id) -> common::Status {
        const ast::Expr* expr = ast::expr_at(ctx.program, id);
        if (expr != nullptr &&
            (expr->kind == ast::ExprKind::Member ||
             expr->kind == ast::ExprKind::RefExpr)) {
            auto object = resolve_object_ref_expr(ctx, *expr, 0);
            if (object.ok() && object.value().window_tag != 0 &&
                object.value().unit_tag != 0) {
                e.push_imm32(object.value().unit_tag);
                e.push_imm32(object.value().window_tag);  // [esp]=obj
                return {};
            }
        }
        if (auto status = emit_storage_address(ctx, id, Reg::eax, 0);
            !status.ok()) {
            return status;
        }
        // 与静态对象引用同序：先压 unit、再压 obj → [esp]=obj、[esp+4]=unit。
        e.mov_r32_mem(Reg::ecx, mem(Reg::eax, 4));
        e.push_r32(Reg::ecx);  // unit
        e.mov_r32_mem(Reg::ecx, mem(Reg::eax));
        e.push_r32(Reg::ecx);  // obj
        return {};
    };
    if (auto status = push_pair(left); !status.ok()) return status;
    if (auto status = push_pair(right); !status.ok()) return status;
    // 栈：+0 右 obj、+4 右 unit、+8 左 obj、+12 左 unit。
    const LabelId different = e.create_label();
    const LabelId done = e.create_label();
    e.mov_r32_mem(Reg::eax, mem(Reg::esp));      // 右 obj
    e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 8));   // 左 obj
    e.cmp_r32_r32(Reg::ecx, Reg::eax);
    e.jcc_label(Condition::ne, different);
    e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));   // 右 unit
    e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 12));  // 左 unit
    e.cmp_r32_r32(Reg::ecx, Reg::eax);
    e.jcc_label(Condition::ne, different);
    e.mov_r32_imm32(Reg::eax, 1);
    e.jmp_label(done);
    e.bind_label(different);
    e.xor_r32_r32(Reg::eax, Reg::eax);
    e.bind_label(done);
    e.add_r32_imm32(Reg::esp, 16);
    if (op == kOpNe) e.xor_r32_imm32(Reg::eax, 1);
    return {};
}

void ensure_text_copy_helper(Context& ctx) {
    if (!ctx.text_copy_needed) {
        ctx.text_copy_needed = true;
        ctx.text_copy_helper = ctx.emitter.create_label();
    }
}

// 深拷贝 eax 中的借用文本（NULL 原样返回），结果仍在 eax。
void ensure_bin_cmp_helper(Context& ctx) {
    if (!ctx.bin_cmp_needed) {
        ctx.bin_cmp_needed = true;
        ctx.bin_cmp_helper = ctx.emitter.create_label();
    }
}

// `void* __cdecl concat(void* a, void* b)`：新块 8+len(a)+len(b)，
// ref=1、size=总长，逐字节复制；NULL 视为空块。
common::Status emit_bin_concat_expr(Context& ctx, ast::ExprId left,
                                    ast::ExprId right) {
    ensure_bin_concat_helper(ctx);
    if (auto status = emit_binary_operand(ctx, left); !status.ok())
        return status;
    const BinOwner left_owner = ctx.expr_bin_owner;
    ctx.emitter.push_r32(Reg::eax);
    if (auto status = emit_binary_operand(ctx, right); !status.ok())
        return status;
    const BinOwner right_owner = ctx.expr_bin_owner;
    ctx.emitter.mov_r32_r32(Reg::ecx, Reg::eax);
    ctx.emitter.pop_r32(Reg::edx);
    // 保留两侧指针用于调用后释放 owned 临时块。
    ctx.emitter.push_r32(Reg::edx);  // left
    ctx.emitter.push_r32(Reg::ecx);  // right
    ctx.emitter.push_r32(Reg::ecx);  // 参数 2（右）
    ctx.emitter.push_r32(Reg::edx);  // 参数 1（左）
    ctx.emitter.call_label(ctx.bin_concat_helper);
    ctx.emitter.add_r32_imm32(Reg::esp, 8);
    ctx.emitter.push_r32(Reg::eax);  // [esp]=结果
    if (right_owner == BinOwner::Owned) {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        emit_bin_free_eax(ctx);
    }
    if (left_owner == BinOwner::Owned) {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 8));
        emit_bin_free_eax(ctx);
    }
    ctx.emitter.pop_r32(Reg::eax);
    ctx.emitter.add_r32_imm32(Reg::esp, 8);
    ctx.expr_bin_owner = BinOwner::Owned;
    ctx.expr_owner = TextOwner::None;
    ctx.expr_all_valid = false;
    ctx.expr_all_owned = false;
    return {};
}

common::Status emit_bin_compare_expr(Context& ctx, std::uint16_t op,
                                     ast::ExprId left, ast::ExprId right) {
    ensure_bin_cmp_helper(ctx);
    if (auto status = emit_binary_operand(ctx, left); !status.ok())
        return status;
    const BinOwner left_owner = ctx.expr_bin_owner;
    ctx.emitter.push_r32(Reg::eax);
    if (auto status = emit_binary_operand(ctx, right); !status.ok())
        return status;
    const BinOwner right_owner = ctx.expr_bin_owner;
    ctx.emitter.mov_r32_r32(Reg::ecx, Reg::eax);
    ctx.emitter.pop_r32(Reg::edx);
    ctx.emitter.push_r32(Reg::edx);  // left
    ctx.emitter.push_r32(Reg::ecx);  // right
    ctx.emitter.push_r32(Reg::ecx);  // 参数 2（右）
    ctx.emitter.push_r32(Reg::edx);  // 参数 1（左）
    ctx.emitter.call_label(ctx.bin_cmp_helper);
    ctx.emitter.add_r32_imm32(Reg::esp, 8);
    // 保存顺序为 左、右；弹掉 helper 实参后 [esp]=右串、[esp+4]=左串，
    // 再压 cmp 结果 → [esp+4]=右串、[esp+8]=左串。
    ctx.emitter.push_r32(Reg::eax);  // cmp 结果
    if (right_owner == BinOwner::Owned) {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        emit_bin_free_eax(ctx);
    }
    if (left_owner == BinOwner::Owned) {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 8));
        emit_bin_free_eax(ctx);
    }
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
    ctx.emitter.add_r32_imm32(Reg::esp, 12);
    Condition condition = Condition::e;
    switch (op) {
        case kOpEq: condition = Condition::e; break;
        case kOpNe: condition = Condition::ne; break;
        case kOpLt: condition = Condition::l; break;
        case kOpGt: condition = Condition::g; break;
        case kOpLe: condition = Condition::le; break;
        case kOpGe: condition = Condition::ge; break;
        case kOpApprox: condition = Condition::e; break;
        default: break;
    }
    const LabelId yes = ctx.emitter.create_label();
    const LabelId done = ctx.emitter.create_label();
    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.jcc_label(condition, yes);
    ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.jmp_label(done);
    ctx.emitter.bind_label(yes);
    ctx.emitter.mov_r32_imm32(Reg::eax, 1u);
    ctx.emitter.bind_label(done);
    ctx.expr_bin_owner = BinOwner::None;
    ctx.expr_owner = TextOwner::None;
    ctx.expr_all_valid = false;
    ctx.expr_all_owned = false;
    return {};
}

common::Status emit_text_concat(Context& ctx, ast::ExprId left,
                                ast::ExprId right) {
    ensure_text_helper(ctx);
    if (auto status = emit_expr(ctx, left, 0); !status.ok()) return status;
    // C9-5：通用型操作数在文本拼接点按 ECL 校验 ECX==0x80000004；
    // 非法 dt 走错误路径并以空文本继续（不再把整数当指针 → SIGSEGV）。
    TextOwner left_owner = text_operand_owner(ctx);
    if (ctx.expr_all_valid) {
        const bool owned = ctx.expr_all_owned;
        emit_all_check_text(ctx);
        left_owner = owned ? TextOwner::Owned : TextOwner::Borrowed;
    }
    ctx.emitter.push_r32(Reg::eax);  // 保存左串
    if (auto status = emit_expr(ctx, right, 0); !status.ok()) return status;
    TextOwner right_owner = text_operand_owner(ctx);
    if (ctx.expr_all_valid) {
        const bool owned = ctx.expr_all_owned;
        emit_all_check_text(ctx);
        right_owner = owned ? TextOwner::Owned : TextOwner::Borrowed;
    }
    ctx.emitter.mov_r32_r32(Reg::ecx, Reg::eax);
    ctx.emitter.pop_r32(Reg::edx);   // 左串
    // cdecl：先压 flags，再右串、左串。只有 owned 临时串由 helper 释放。
    std::uint32_t flags = 0;
    if (left_owner == TextOwner::Owned) flags |= 1u;
    if (right_owner == TextOwner::Owned) flags |= 2u;
    ctx.emitter.push_imm32(flags);
    ctx.emitter.push_r32(Reg::ecx);  // 第二个参数（右串）
    ctx.emitter.push_r32(Reg::edx);  // 第一个参数（左串）
    ctx.emitter.call_label(ctx.text_helper);
    ctx.emitter.add_r32_imm32(Reg::esp, 12);
    ctx.expr_owner = TextOwner::Owned;  // 新堆串，所有权归调用方
    // 结果是普通文本，不再是 {lo,hi,dt} 三元组（清掉操作数遗留标记，
    // 否则外层赋值会拿 helper 的 ECX 当 dt 再做一次运行期检查）。
    ctx.expr_all_valid = false;
    ctx.expr_all_owned = false;
    return {};
}

// ---------- W30：文本比较 ----------

void ensure_text_cmp_helper(Context& ctx) {
    if (!ctx.text_cmp_needed) {
        ctx.text_cmp_needed = true;
        ctx.text_cmp_helper = ctx.emitter.create_label();
    }
}

void ensure_text_prefix_helper(Context& ctx) {
    if (!ctx.text_prefix_needed) {
        ctx.text_prefix_needed = true;
        ctx.text_prefix_helper = ctx.emitter.create_label();
    }
}

// `int __cdecl cmp(const char* a, const char* b)`：
//   按**无符号**字节逐位比较（ECL 实测：GBK 首字节 D6 > 'z'），
//   NULL 视为空串；返回 <0 / 0 / >0。
common::Status emit_text_compare(Context& ctx, std::uint16_t op,
                                 ast::ExprId left, ast::ExprId right) {
    const bool prefix = op == kOpApprox;
    if (prefix) {
        ensure_text_prefix_helper(ctx);
    } else {
        ensure_text_cmp_helper(ctx);
    }
    if (auto status = emit_expr(ctx, left, 0); !status.ok()) return status;
    TextOwner left_owner = ctx.expr_owner;
    if (ctx.expr_all_valid) {
        const bool owned = ctx.expr_all_owned;
        emit_all_check_text(ctx);
        left_owner = owned ? TextOwner::Owned : TextOwner::Borrowed;
    }
    ctx.emitter.push_r32(Reg::eax);  // 左串
    if (auto status = emit_expr(ctx, right, 0); !status.ok()) return status;
    TextOwner right_owner = ctx.expr_owner;
    if (ctx.expr_all_valid) {
        const bool owned = ctx.expr_all_owned;
        emit_all_check_text(ctx);
        right_owner = owned ? TextOwner::Owned : TextOwner::Borrowed;
    }
    ctx.emitter.mov_r32_r32(Reg::ecx, Reg::eax);  // 右串
    ctx.emitter.pop_r32(Reg::edx);                // 左串
    // 再保存一份指针用于比较后释放 owned 临时串；随后压 helper 实参。
    // 保存顺序为 右、左；cdecl 实参再压 右、左（arg1 在最顶）。
    ctx.emitter.push_r32(Reg::ecx);  // 保存右串
    ctx.emitter.push_r32(Reg::edx);  // 保存左串
    ctx.emitter.push_r32(Reg::ecx);  // 参数 2（右）
    ctx.emitter.push_r32(Reg::edx);  // 参数 1（左）
    ctx.emitter.call_label(prefix ? ctx.text_prefix_helper
                                  : ctx.text_cmp_helper);
    ctx.emitter.add_r32_imm32(Reg::esp, 8);
    // 弹掉 helper 实参后 [esp]=左串（后压）、[esp+4]=右串（先压）；
    // 再压比较结果 → [esp]=结果、[esp+4]=左串、[esp+8]=右串。
    // 只释放 owned 临时串：借用变量/常量传 Borrowed/Const，绝不 MFree
    // （左右槽位不能颠倒，否则会把借用变量当临时串释放 → use-after-free）。
    ctx.emitter.push_r32(Reg::eax);
    if (left_owner == TextOwner::Owned) {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        emit_text_free_eax(ctx);
    }
    if (right_owner == TextOwner::Owned) {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 8));
        emit_text_free_eax(ctx);
    }
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
    ctx.emitter.add_r32_imm32(Reg::esp, 12);
    if (!prefix) {
        // cmp 结果（-1/0/1）→ 逻辑 0/1。
        Condition condition = Condition::e;
        switch (op) {
            case kOpEq: condition = Condition::e; break;
            case kOpNe: condition = Condition::ne; break;
            case kOpLt: condition = Condition::l; break;
            case kOpGt: condition = Condition::g; break;
            case kOpLe: condition = Condition::le; break;
            case kOpGe: condition = Condition::ge; break;
            default: break;
        }
        const LabelId yes = ctx.emitter.create_label();
        const LabelId done = ctx.emitter.create_label();
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(condition, yes);
        ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jmp_label(done);
        ctx.emitter.bind_label(yes);
        ctx.emitter.mov_r32_imm32(Reg::eax, 1u);
        ctx.emitter.bind_label(done);
    }
    ctx.expr_owner = TextOwner::None;
    ctx.expr_all_valid = false;
    ctx.expr_all_owned = false;
    return {};
}

}  // namespace
void emit_extern_call(Context& ctx, const char* symbol) {
    emit_call_symbol(ctx, symbol);
}

// ---------- 支持库元素对象生命周期 / Variant 16B 块生命周期 ----------
// ECL 证据（docs/reference/support-object-lifecycle-plan.md §2/§5、
// int64-variant-libconst-plan.md §2）：
//   元素对象槽 = 4B 块指针；块 MMalloc(size) → 清零 → 构造命令（argc=1，
//     args[0]={lo=块,hi=0,dt=类型码}）；析构 = 析构命令 → MFree(块)。
//   Variant 槽/元素 = 4B 指针 → 独立 16B VARIANT 块；初始化清零后 vt=3
//     （VT_I4）；复制用 krnln 命令 608（VariantCopy），释放用 609
//     （VariantClear）后再 MFree。

std::uint32_t runtime_type_code(Context& ctx, std::uint32_t type_code) {
    const std::uint32_t clean = type_code & ~0x20000000u;
    const std::uint32_t high = (clean >> 16) & 0xFFFFu;
    if (high < kModuleLibTypeBase || high >= 0x8000u) return type_code;
    const std::size_t at = high - kModuleLibTypeBase;
    if (at >= ctx.program.module_libraries.size()) return type_code;
    // 运行期库顺序 = 消费者非空库名（program_library_names）+ 模块库表；
    // dt 高 16 位 = 运行期库序号 + 1。
    std::uint32_t consumer = 0;
    for (const ast::StringId id : ctx.program.libraries) {
        if (!ast::string_at(ctx.program, id).empty()) ++consumer;
    }
    const std::uint32_t runtime_high =
        consumer + static_cast<std::uint32_t>(at) + 1u;
    return (type_code & 0x20000000u) | (runtime_high << 16) |
           (clean & 0xFFFFu);
}

namespace {
// 把支持库元素对象类型码 + 命令下标填成库命令 Ref（与普通库调用共用
// resolve_library_command；模块库类型码走 0xFFFF 模块下标）。
void support_element_command_ref(const StructLayout& layout,
                                 std::uint32_t index, ast::Ref& ref) {
    const std::uint32_t code = layout.type_code & ~0x20000000u;
    const std::uint32_t high = (code >> 16) & 0xFFFFu;
    ref = ast::Ref{};
    ref.kind = ast::RefKind::Lib;
    ref.tag = index;
    if (high >= kModuleLibTypeBase && high < 0x8000u) {
        ref.lib = 0xFFFFu;
        ref.module_lib =
            static_cast<std::uint16_t>(high - kModuleLibTypeBase);
    } else {
        ref.lib = high == 0 ? 0 : static_cast<std::uint16_t>(high - 1u);
        ref.module_lib = ast::kNoModuleLibrary;
    }
}

// LinkImage：把 ref 所属支持库解析为 `MCallLibCmd` 的运行期库下标（库描述
// 表内下标）。krnln 命令走 `MCallKrnlnLibCmd`，不调用本函数。缺库时返回
// 明确诊断，调用点不得回退到 COFF `_ecxx_dyn_call`（独立 exe 无法解析）。
common::Result<std::uint32_t> link_image_library_index(Context& ctx,
                                                       const ast::Ref& ref,
                                                       const char* what) {
    const std::string short_name = library_short_name(ctx, ref);
    if (ctx.options.link_image_libraries != nullptr) {
        const std::vector<std::string>& libraries =
            *ctx.options.link_image_libraries;
        for (std::size_t i = 0; i < libraries.size(); ++i) {
            if (libraries[i] == short_name) {
                return static_cast<std::uint32_t>(i);
            }
        }
    }
    return common::Status::failure(
        std::string("codegen: LinkImage 库描述表缺少支持库 \"") +
        short_name + "\"（" + what + "）；不能生成 MCallLibCmd");
}
}  // namespace

bool support_element_lifecycle(Context& ctx, const StructLayout& layout,
                               bool construct, ast::Ref& ref) {
    (void)ctx;
    if (!layout.from_support_element) return false;
    const std::uint32_t index = construct ? layout.lifecycle_ctor
                                          : layout.lifecycle_dtor;
    if (index == kNoLifecycleCommand) return false;
    support_element_command_ref(layout, index, ref);
    return true;
}

common::Result<bool> support_element_clone_plan(const StructLayout& layout) {
    if (!layout.from_support_element) return false;
    if (layout.lifecycle_copy != kNoLifecycleCommand) return true;
    if (layout.lifecycle_ctor != kNoLifecycleCommand ||
        layout.lifecycle_dtor != kNoLifecycleCommand) {
        return common::Status::failure(
            "codegen: 元素型支持库对象 0x" + tag_hex(layout.type_code) +
            " 含构造/析构命令但缺少复制命令(CMD_INFO.state bit7)，"
            "不支持按值克隆/整体赋值（禁止原始块拷贝）");
    }
    return false;
}

common::Status emit_support_copy_call(Context& ctx, const StructLayout& layout,
                                      Reg dst_block, Reg src_block) {
    if (!layout.from_support_element ||
        layout.lifecycle_copy == kNoLifecycleCommand) {
        return {};
    }
    ast::Ref ref;
    support_element_command_ref(layout, layout.lifecycle_copy, ref);
    auto resolved = resolve_library_command(ctx, ref);
    if (!resolved.ok()) return resolved.status();
    X86Emitter& e = ctx.emitter;
    const std::uint32_t dt = runtime_type_code(ctx, layout.type_code);
    // LinkImage/EPK：动态库元素复制同样走 `MCallLibCmd`（运行期按库描述表
    // 加载 `.fne`），不能发 COFF `_ecxx_dyn_call`（独立 exe 无法解析该符号）。
    // 与 emit_library_call 同构：args[0]=dst、args[1]=src；
    //   push argc; mov ebx,命令*4; [mov eax,库下标;] call MCallLibCmd
    // 返回 eax/edx/ecx（复制命令无返回值，此处丢弃）。ebx 是库调用输入，
    // 必须保存/恢复调用方值。
    if (ctx.options.call_abi == CallAbi::kLinkImage) {
        const bool krnln = library_short_name(ctx, ref) == "krnln";
        std::uint32_t library_index = 0;
        if (!krnln) {
            auto index =
                link_image_library_index(ctx, ref, "元素复制命令");
            if (!index.ok()) return index.status();
            library_index = index.value();
        }
        e.push_r32(Reg::ebx);           // 保存调用方 ebx
        e.sub_r32_imm32(Reg::esp, 24);  // args[0]=dst、args[1]=src
        e.mov_mem_r32(mem(Reg::esp, 0), dst_block);
        e.mov_mem_imm32(mem(Reg::esp, 4), 0);
        e.mov_mem_imm32(mem(Reg::esp, 8), dt);
        e.mov_mem_r32(mem(Reg::esp, 12), src_block);
        e.mov_mem_imm32(mem(Reg::esp, 16), 0);
        e.mov_mem_imm32(mem(Reg::esp, 20), dt);
        e.push_imm8(2);  // argc
        e.mov_r32_imm32(Reg::ebx, ref.tag * 4u);
        if (!krnln) {
            const std::size_t lib_index_operand = e.size() + 1;  // B8 id
            e.mov_r32_imm32(Reg::eax, library_index);
            ctx.fixups.push_back(ctx.fixup(
                static_cast<std::uint32_t>(lib_index_operand),
                kLinkImageReloc1LibIndexSymbol, kRelDir32));
            emit_extern_call(ctx, "_krnl_MCallLibCmd");
        } else {
            emit_extern_call(ctx, "_krnl_MCallKrnlnLibCmd");
        }
        e.add_r32_imm32(Reg::esp, 4 + 24);  // argc + args
        e.pop_r32(Reg::ebx);
        return {};
    }
    // 保存 dst/src（12B pRet + 2×12B args 的栈帧计算要用 eax），再压
    // [pRet 12B][args[0] 12B][args[1] 12B]。先压 src 后压 dst：减 36B 后
    // [esp+36] = 最后压入的 dst、[esp+40] = src。
    e.push_r32(src_block);
    e.push_r32(dst_block);
    e.sub_r32_imm32(Reg::esp, 36);
    e.mov_mem_imm32(mem(Reg::esp, 0), 0);
    e.mov_mem_imm32(mem(Reg::esp, 4), 0);
    e.mov_mem_imm32(mem(Reg::esp, 8), 0);
    e.mov_r32_mem(Reg::eax, mem(Reg::esp, 36));
    e.mov_mem_r32(mem(Reg::esp, 12), Reg::eax);  // args[0].lo = dst
    e.mov_mem_imm32(mem(Reg::esp, 16), 0);       // args[0].hi
    e.mov_mem_imm32(mem(Reg::esp, 20), dt);      // args[0].dt
    e.mov_r32_mem(Reg::eax, mem(Reg::esp, 40));
    e.mov_mem_r32(mem(Reg::esp, 24), Reg::eax);  // args[1].lo = src
    e.mov_mem_imm32(mem(Reg::esp, 28), 0);       // args[1].hi
    e.mov_mem_imm32(mem(Reg::esp, 32), dt);      // args[1].dt
    e.lea_r32_mem(Reg::eax, mem(Reg::esp, 12));
    e.push_r32(Reg::eax);  // args
    e.push_imm32(2);       // argc（声明 0 参数 + 接收者 + 源对象）
    e.lea_r32_mem(Reg::eax, mem(Reg::esp, 8));
    e.push_r32(Reg::eax);  // pRet
    if (resolved.value().dynamic) {
        e.push_imm32(ref.tag);
        e.push_imm32(resolved.value().dynamic_lib_id);
        const std::size_t call_start = e.size();
        e.call_rel32(0);
        ctx.fixups.push_back(ctx.fixup(
            static_cast<std::uint32_t>(call_start + 1), "_ecxx_dyn_call",
            kRelRel32));
        e.add_r32_imm32(Reg::esp, 5 * 4);
        ++ctx.dynamic_calls;
    } else {
        emit_call_symbol(ctx, resolved.value().symbol);
        e.add_r32_imm32(Reg::esp, 12);
    }
    e.add_r32_imm32(Reg::esp, 36);
    e.add_r32_imm32(Reg::esp, 8);
    return {};
}

common::Status emit_support_lifecycle_call(Context& ctx,
                                           const StructLayout& layout,
                                           Reg block, bool construct) {
    ast::Ref ref;
    if (!support_element_lifecycle(ctx, layout, construct, ref)) return {};
    auto resolved = resolve_library_command(ctx, ref);
    if (!resolved.ok()) return resolved.status();
    X86Emitter& e = ctx.emitter;
    // LinkImage/EPK：动态库元素构造/析构同样走 `MCallLibCmd`，不能发 COFF
    // `_ecxx_dyn_call`。与 emit_library_call 同构：args[0]=块；
    //   push argc; mov ebx,命令*4; [mov eax,库下标;] call MCallLibCmd
    // 返回 eax/edx/ecx（构造/析构无返回值，此处丢弃）。ebx 必须保存/恢复。
    if (ctx.options.call_abi == CallAbi::kLinkImage) {
        const bool krnln = library_short_name(ctx, ref) == "krnln";
        std::uint32_t library_index = 0;
        if (!krnln) {
            auto index =
                link_image_library_index(ctx, ref, "元素生命周期命令");
            if (!index.ok()) return index.status();
            library_index = index.value();
        }
        e.push_r32(Reg::ebx);           // 保存调用方 ebx
        e.sub_r32_imm32(Reg::esp, 12);  // args[0]=块
        e.mov_mem_r32(mem(Reg::esp, 0), block);
        e.mov_mem_imm32(mem(Reg::esp, 4), 0);
        e.mov_mem_imm32(mem(Reg::esp, 8),
                        runtime_type_code(ctx, layout.type_code));
        e.push_imm8(1);  // argc
        e.mov_r32_imm32(Reg::ebx, ref.tag * 4u);
        if (!krnln) {
            const std::size_t lib_index_operand = e.size() + 1;  // B8 id
            e.mov_r32_imm32(Reg::eax, library_index);
            ctx.fixups.push_back(ctx.fixup(
                static_cast<std::uint32_t>(lib_index_operand),
                kLinkImageReloc1LibIndexSymbol, kRelDir32));
            emit_extern_call(ctx, "_krnl_MCallLibCmd");
        } else {
            emit_extern_call(ctx, "_krnl_MCallKrnlLibCmd");
        }
        e.add_r32_imm32(Reg::esp, 4 + 12);  // argc + args
        e.pop_r32(Reg::ebx);
        return {};
    }
    // 保存块指针（MFree/MCall 前使用）；pRet 12B + args[0] 12B。
    e.push_r32(block);
    e.sub_r32_imm32(Reg::esp, 24);
    e.mov_mem_imm32(mem(Reg::esp, 0), 0);
    e.mov_mem_imm32(mem(Reg::esp, 4), 0);
    e.mov_mem_imm32(mem(Reg::esp, 8), 0);
    e.mov_r32_mem(Reg::eax, mem(Reg::esp, 24));
    e.mov_mem_r32(mem(Reg::esp, 12), Reg::eax);  // args[0].lo = 块
    e.mov_mem_imm32(mem(Reg::esp, 16), 0);
    e.mov_mem_imm32(mem(Reg::esp, 20),
                    runtime_type_code(ctx, layout.type_code));
    e.lea_r32_mem(Reg::eax, mem(Reg::esp, 12));
    e.push_r32(Reg::eax);  // args
    e.push_imm32(1);       // argc（声明参数 0 + 接收者）
    e.lea_r32_mem(Reg::eax, mem(Reg::esp, 8));
    e.push_r32(Reg::eax);  // pRet
    if (resolved.value().dynamic) {
        e.push_imm32(ref.tag);
        e.push_imm32(resolved.value().dynamic_lib_id);
        const std::size_t call_start = e.size();
        e.call_rel32(0);
        ctx.fixups.push_back(ctx.fixup(
            static_cast<std::uint32_t>(call_start + 1), "_ecxx_dyn_call",
            kRelRel32));
        e.add_r32_imm32(Reg::esp, 5 * 4);
        ++ctx.dynamic_calls;
    } else {
        emit_call_symbol(ctx, resolved.value().symbol);
        e.add_r32_imm32(Reg::esp, 12);
    }
    e.add_r32_imm32(Reg::esp, 24);
    e.add_r32_imm32(Reg::esp, 4);
    return {};
}

bool support_element_owns_fields(const StructLayout& layout) {
    return layout.from_support_element &&
           layout.lifecycle_dtor != kNoLifecycleCommand;
}

common::Status validate_support_element_owned_fields(
    const StructLayout& layout) {
    if (!support_element_owns_fields(layout)) return {};
    for (const StructField& field : layout.fields) {
        // 合成布局保留元素类型码（数组元素也保留），Variant/Object
        // 两种内建元素块由 ecxx 构造，库析构命令不保证认识。
        const std::uint32_t code = field.type_code & ~0x20000000u;
        if (field.type == ValueType::Variant ||
            field.type == ValueType::Object || code == 0x00010030u ||
            code == 0x00010031u) {
            return common::Status::failure(
                "codegen: 元素型支持库对象 0x" + tag_hex(layout.type_code) +
                " 含 Variant/对象(0x00010030/0x00010031) 元素字段且带库"
                "析构命令；这些字段由 ecxx 分配，库析构命令不能安全接管"
                "所有权（N7 方案 A 守卫）");
        }
    }
    return {};
}

common::Status emit_struct_destroy_for_layout(Context& ctx,
                                              const StructLayout& layout,
                                              Reg base_reg,
                                              bool skip_support_lifecycle) {
    if (!skip_support_lifecycle && support_element_owns_fields(layout)) {
        if (auto status = validate_support_element_owned_fields(layout);
            !status.ok()) {
            return status;
        }
        return {};
    }
    X86Emitter& e = ctx.emitter;
    e.push_r32(Reg::ebx);
    e.mov_r32_r32(Reg::ebx, base_reg);
    std::vector<std::uint32_t> class_path;
    auto status = emit_owned_fields_destroy_fields(
        ctx, layout.fields, 0, class_path, skip_support_lifecycle);
    e.pop_r32(Reg::ebx);
    return status;
}

void emit_variant_init_eax(Context& ctx) {
    X86Emitter& e = ctx.emitter;
    e.push_imm32(16);
    emit_heap_call(ctx, "_krnl_MMalloc");
    e.add_r32_imm32(Reg::esp, 4);
    e.mov_mem_imm32(mem(Reg::eax, 0), 0);
    e.mov_mem_imm32(mem(Reg::eax, 4), 0);
    e.mov_mem_imm32(mem(Reg::eax, 8), 0);
    e.mov_mem_imm32(mem(Reg::eax, 12), 0);
    e.mov_mem_imm32(mem(Reg::eax, 0), 3);  // vt = VT_I4（易语言默认整型）
}

// eax = 新 16B VARIANT 块，内容为 src 的深拷贝（src 为 0 时建成空 VT_I4）。
void emit_variant_copy_new_from(Context& ctx, Reg src) {
    X86Emitter& e = ctx.emitter;
    const bool link_image = ctx.options.call_abi == CallAbi::kLinkImage;
    const LabelId empty = e.create_label();
    const LabelId done = e.create_label();
    e.push_r32(src);
    e.test_r32_r32(src, src);
    e.jcc_label(Condition::e, empty);
    e.push_imm32(16);
    emit_heap_call(ctx, "_krnl_MMalloc");
    e.add_r32_imm32(Reg::esp, 4);
    e.push_r32(Reg::eax);  // 新块
    if (link_image) {
        e.push_r32(Reg::ebx);  // 保存调用方 ebx
        e.sub_r32_imm32(Reg::esp, 24);  // args[0], args[1]
        // 栈：+28 = 新块，+32 = 源块。
        e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 28));
        e.mov_mem_r32(mem(Reg::esp, 0), Reg::ecx);
        e.mov_mem_imm32(mem(Reg::esp, 4), 0);
        e.mov_mem_imm32(mem(Reg::esp, 8), kDtVariant);
        e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 32));
        e.mov_mem_r32(mem(Reg::esp, 12), Reg::ecx);
        e.mov_mem_imm32(mem(Reg::esp, 16), 0);
        e.mov_mem_imm32(mem(Reg::esp, 20), kDtVariant);
        e.push_imm32(2);  // argc
        e.mov_r32_imm32(Reg::ebx, kKrnlnVariantCopy * 4u);
        emit_extern_call(ctx, "_krnl_MCallKrnlLibCmd");
        e.add_r32_imm32(Reg::esp, 4 + 24);
        e.pop_r32(Reg::ebx);
    } else {
        e.push_r32(Reg::ebx);  // 保存调用方 ebx
        e.sub_r32_imm32(Reg::esp, 36);  // pRet 12B + args[0]/args[1]
        e.mov_mem_imm32(mem(Reg::esp, 0), 0);
        e.mov_mem_imm32(mem(Reg::esp, 4), 0);
        e.mov_mem_imm32(mem(Reg::esp, 8), 0);
        // 栈：+40 = 新块，+44 = 源块。
        e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 40));
        e.mov_mem_r32(mem(Reg::esp, 12), Reg::ecx);
        e.mov_mem_imm32(mem(Reg::esp, 16), 0);
        e.mov_mem_imm32(mem(Reg::esp, 20), kDtVariant);
        e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 44));
        e.mov_mem_r32(mem(Reg::esp, 24), Reg::ecx);
        e.mov_mem_imm32(mem(Reg::esp, 28), 0);
        e.mov_mem_imm32(mem(Reg::esp, 32), kDtVariant);
        e.lea_r32_mem(Reg::eax, mem(Reg::esp, 12));
        e.push_r32(Reg::eax);  // args
        e.push_imm32(2);       // argc
        e.lea_r32_mem(Reg::eax, mem(Reg::esp, 8));
        e.push_r32(Reg::eax);  // pRet
        emit_extern_call(ctx, "_krnln_fnVariantCopy");
        e.add_r32_imm32(Reg::esp, 12);
        e.add_r32_imm32(Reg::esp, 36);
        e.pop_r32(Reg::ebx);
    }
    e.mov_r32_mem(Reg::eax, mem(Reg::esp));  // 新块
    e.add_r32_imm32(Reg::esp, 8);            // 新块 + 源块
    e.jmp_label(done);
    e.bind_label(empty);
    emit_variant_init_eax(ctx);
    e.add_r32_imm32(Reg::esp, 4);  // 源块
    e.bind_label(done);
}

// VariantClear(block) 后 MFree(block)；block 为 0 安全跳过。
void emit_variant_clear_free(Context& ctx, Reg block) {
    X86Emitter& e = ctx.emitter;
    const bool link_image = ctx.options.call_abi == CallAbi::kLinkImage;
    const LabelId done = e.create_label();
    e.test_r32_r32(block, block);
    e.jcc_label(Condition::e, done);
    e.push_r32(Reg::ebx);   // 保存调用方 ebx
    e.push_r32(block);      // 保存待释放块
    if (link_image) {
        e.sub_r32_imm32(Reg::esp, 12);
        e.mov_r32_mem(Reg::eax, mem(Reg::esp, 12));
        e.mov_mem_r32(mem(Reg::esp, 0), Reg::eax);
        e.mov_mem_imm32(mem(Reg::esp, 4), 0);
        e.mov_mem_imm32(mem(Reg::esp, 8), kDtVariant);
        e.push_imm32(1);  // argc
        e.mov_r32_imm32(Reg::ebx, kKrnlnVariantClear * 4u);
        emit_extern_call(ctx, "_krnl_MCallKrnlLibCmd");
        e.add_r32_imm32(Reg::esp, 4 + 12);
    } else {
        e.sub_r32_imm32(Reg::esp, 24);  // pRet 12B + args[0]
        e.mov_mem_imm32(mem(Reg::esp, 0), 0);
        e.mov_mem_imm32(mem(Reg::esp, 4), 0);
        e.mov_mem_imm32(mem(Reg::esp, 8), 0);
        e.mov_r32_mem(Reg::eax, mem(Reg::esp, 24));
        e.mov_mem_r32(mem(Reg::esp, 12), Reg::eax);
        e.mov_mem_imm32(mem(Reg::esp, 16), 0);
        e.mov_mem_imm32(mem(Reg::esp, 20), kDtVariant);
        e.lea_r32_mem(Reg::eax, mem(Reg::esp, 12));
        e.push_r32(Reg::eax);  // args
        e.push_imm32(1);       // argc
        e.lea_r32_mem(Reg::eax, mem(Reg::esp, 8));
        e.push_r32(Reg::eax);  // pRet
        emit_extern_call(ctx, "_krnln_fnVariantClear");
        e.add_r32_imm32(Reg::esp, 12);
        e.add_r32_imm32(Reg::esp, 24);
    }
    e.mov_r32_mem(Reg::eax, mem(Reg::esp));  // 块
    e.push_r32(Reg::eax);
    emit_heap_call(ctx, "_krnl_MFree");
    e.add_r32_imm32(Reg::esp, 4);
    e.add_r32_imm32(Reg::esp, 4);  // 保存块
    e.pop_r32(Reg::ebx);
    e.bind_label(done);
}

// ---------- 内建 `对象`（0x00010030）：4B 槽 → 独立 8B 块 ----------
//
// ECL OBJ 证据（tmp/r-unblocked/varrret/ecl.dis 入口/退出、
// tmp/objprobe/assign/ecl.dis 赋值、tmp/objprobe/global/ecl.dis 全局/数组）：
//   - 对象变量槽是 4B，槽内是 MMalloc(8) 出来的块指针；空对象 = 清零 8B
//     块（不是 NULL）。
//   - 块内容是 {IUnknown*, 附加 dword}；库符号 `_krnln_fnObjClear`
//     （ObjClear(块)）释放 COM 引用，`_krnln_fnObjCopy`（ObjCopy(新,源)）
//     清零新块并 AddRef 源块后复制引用。
//   - 赋值协议与 Variant 相同：new=MMalloc(8)+ObjCopy(new,src) →
//     ObjClear(old)+MFree(old) → install new。
// 这两个符号不在命令表内（无 MCallKrnlLibCmd 下标），只能直接调用静态库
// 实体；LinkImage/EPK 产物若使用对象局部/赋值，需要运行期提供同名符号。
void emit_object_init_eax(Context& ctx) {
    X86Emitter& e = ctx.emitter;
    e.push_imm32(8);
    emit_heap_call(ctx, "_krnl_MMalloc");
    e.add_r32_imm32(Reg::esp, 4);
    e.mov_mem_imm32(mem(Reg::eax, 0), 0);
    e.mov_mem_imm32(mem(Reg::eax, 4), 0);
}

// eax = 新 8B 块，内容为 src 的 ObjCopy（AddRef）。src=0 时建空块。
void emit_object_copy_new_from(Context& ctx, Reg src) {
    X86Emitter& e = ctx.emitter;
    const bool link_image = ctx.options.call_abi == CallAbi::kLinkImage;
    const LabelId empty = e.create_label();
    const LabelId done = e.create_label();
    e.push_r32(src);
    e.test_r32_r32(src, src);
    e.jcc_label(Condition::e, empty);
    e.push_imm32(8);
    emit_heap_call(ctx, "_krnl_MMalloc");
    e.add_r32_imm32(Reg::esp, 4);
    e.push_r32(Reg::eax);  // 新块
    e.push_r32(Reg::ebx);
    if (link_image) {
        // LinkImage/EPK 没有 `_krnln_fnObjCopy` 实体：镜像 Variant 走
        // MCallKrnlLibCmd(582 复制)。args[0]=新块、args[1]=源块。
        e.sub_r32_imm32(Reg::esp, 24);  // args[0]/args[1]
        // 栈：+24 = ebx_old，+28 = 新块，+32 = 源块。
        e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 28));
        e.mov_mem_r32(mem(Reg::esp, 0), Reg::ecx);
        e.mov_mem_imm32(mem(Reg::esp, 4), 0);
        e.mov_mem_imm32(mem(Reg::esp, 8), kDtComObject);
        e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 32));
        e.mov_mem_r32(mem(Reg::esp, 12), Reg::ecx);
        e.mov_mem_imm32(mem(Reg::esp, 16), 0);
        e.mov_mem_imm32(mem(Reg::esp, 20), kDtComObject);
        e.push_imm32(2);  // argc
        e.mov_r32_imm32(Reg::ebx, kKrnlnObjCopy * 4u);
        emit_extern_call(ctx, "_krnl_MCallKrnlLibCmd");
        e.add_r32_imm32(Reg::esp, 4 + 24);
    } else {
        e.sub_r32_imm32(Reg::esp, 36);  // pRet 12B + args[0]/args[1]
        e.mov_mem_imm32(mem(Reg::esp, 0), 0);
        e.mov_mem_imm32(mem(Reg::esp, 4), 0);
        e.mov_mem_imm32(mem(Reg::esp, 8), 0);
        // 栈：+36 = ebx_old，+40 = 新块，+44 = 源块。
        e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 40));
        e.mov_mem_r32(mem(Reg::esp, 12), Reg::ecx);
        e.mov_mem_imm32(mem(Reg::esp, 16), 0);
        e.mov_mem_imm32(mem(Reg::esp, 20), kDtComObject);
        e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 44));
        e.mov_mem_r32(mem(Reg::esp, 24), Reg::ecx);
        e.mov_mem_imm32(mem(Reg::esp, 28), 0);
        e.mov_mem_imm32(mem(Reg::esp, 32), kDtComObject);
        e.lea_r32_mem(Reg::eax, mem(Reg::esp, 12));
        e.push_r32(Reg::eax);  // args
        e.push_imm32(2);       // argc
        e.lea_r32_mem(Reg::eax, mem(Reg::esp, 8));
        e.push_r32(Reg::eax);  // pRet
        emit_extern_call(ctx, "_krnln_fnObjCopy");
        e.add_r32_imm32(Reg::esp, 12);
        e.add_r32_imm32(Reg::esp, 36);
    }
    e.pop_r32(Reg::ebx);
    e.mov_r32_mem(Reg::eax, mem(Reg::esp));  // 新块
    e.add_r32_imm32(Reg::esp, 8);            // 新块 + 源块
    e.jmp_label(done);
    e.bind_label(empty);
    emit_object_init_eax(ctx);
    e.add_r32_imm32(Reg::esp, 4);  // 源块
    e.bind_label(done);
}

// ObjClear(block) 后 MFree(block)；block 为 0 安全跳过。
void emit_object_clear_free(Context& ctx, Reg block) {
    X86Emitter& e = ctx.emitter;
    const bool link_image = ctx.options.call_abi == CallAbi::kLinkImage;
    const LabelId done = e.create_label();
    e.test_r32_r32(block, block);
    e.jcc_label(Condition::e, done);
    e.push_r32(Reg::ebx);
    e.push_r32(block);
    if (link_image) {
        // LinkImage/EPK 没有 `_krnln_fnObjClear` 实体：镜像 Variant 走
        // MCallKrnlLibCmd(585 清除)。args[0]=块。
        e.sub_r32_imm32(Reg::esp, 12);
        e.mov_r32_mem(Reg::eax, mem(Reg::esp, 12));
        e.mov_mem_r32(mem(Reg::esp, 0), Reg::eax);
        e.mov_mem_imm32(mem(Reg::esp, 4), 0);
        e.mov_mem_imm32(mem(Reg::esp, 8), kDtComObject);
        e.push_imm32(1);  // argc
        e.mov_r32_imm32(Reg::ebx, kKrnlnObjClear * 4u);
        emit_extern_call(ctx, "_krnl_MCallKrnlLibCmd");
        e.add_r32_imm32(Reg::esp, 4 + 12);
    } else {
        e.sub_r32_imm32(Reg::esp, 24);  // pRet 12B + args[0]
        e.mov_mem_imm32(mem(Reg::esp, 0), 0);
        e.mov_mem_imm32(mem(Reg::esp, 4), 0);
        e.mov_mem_imm32(mem(Reg::esp, 8), 0);
        e.mov_r32_mem(Reg::eax, mem(Reg::esp, 24));
        e.mov_mem_r32(mem(Reg::esp, 12), Reg::eax);
        e.mov_mem_imm32(mem(Reg::esp, 16), 0);
        e.mov_mem_imm32(mem(Reg::esp, 20), kDtComObject);
        e.lea_r32_mem(Reg::eax, mem(Reg::esp, 12));
        e.push_r32(Reg::eax);  // args
        e.push_imm32(1);       // argc
        e.lea_r32_mem(Reg::eax, mem(Reg::esp, 8));
        e.push_r32(Reg::eax);  // pRet
        emit_extern_call(ctx, "_krnln_fnObjClear");
        e.add_r32_imm32(Reg::esp, 12);
        e.add_r32_imm32(Reg::esp, 24);
    }
    e.mov_r32_mem(Reg::eax, mem(Reg::esp));  // 块
    e.push_r32(Reg::eax);
    emit_heap_call(ctx, "_krnl_MFree");
    e.add_r32_imm32(Reg::esp, 4);
    e.add_r32_imm32(Reg::esp, 4);  // 保存块
    e.pop_r32(Reg::ebx);
    e.bind_label(done);
}

// 对象赋值（ECL tmp/objprobe/assign/ecl.dis + backlog-ecl-repro4 §1.3）：
//   源为 Owned（库返回临时块）：**转移** —— ObjClear(old)+MFree(old) →
//       直接安装源块（不再 ObjCopy）。
//   源非 Owned（对象变量/成员/数组元素）：clone-new —— MMalloc(8)+
//       ObjCopy(new, src) → ObjClear(old)+MFree(old) → install new。
// 自赋值也安全（非 Owned 路径新块独立；Owned 路径源是全新临时块，旧目标
// 必然与之不同，仍加相等守卫防 double-free）。
common::Status emit_object_assign(Context& ctx, ast::ExprId target_id,
                                  ast::ExprId value_id) {
    // B27-R3：662 透明解包后所有权/类型判定按实参本身。
    value_id = transparent_clone_const_arg(ctx, value_id);
    X86Emitter& e = ctx.emitter;
    if (auto status = emit_expr(ctx, value_id, 0); !status.ok()) {
        return status;
    }
    if (type_of(ctx, value_id) != ValueType::Object) {
        return common::Status::failure(
            "codegen: 对象赋值需要对象值（ECL 10044）");
    }
    const bool source_owned = ctx.expr_object_owner == ObjectOwner::Owned;
    auto target = resolve_lvalue(ctx, target_id);
    if (!target.ok()) return target.status();
    if (target.value().type != ValueType::Object) {
        return common::Status::failure(
            "codegen: 对象赋值目标不是对象");
    }
    e.push_r32(Reg::eax);  // [esp] = 源块
    if (source_owned) {
        // ECL：库返回的临时对象块赋给对象左值 = 转移块指针。先 Clear/Free
        // 旧目标（等于源块时跳过），再安装源块。
        if (auto status = emit_lvalue_storage(ctx, target.value(), Reg::edx);
            !status.ok()) {
            return status;
        }
        e.push_r32(Reg::edx);  // [esp] = 目标地址，+4 源块
        e.mov_r32_mem(Reg::ecx, mem(Reg::edx));  // 旧块
        const LabelId skip_free = e.create_label();
        e.cmp_r32_mem(Reg::ecx, mem(Reg::esp, 4));
        e.jcc_label(Condition::e, skip_free);
        emit_object_clear_free(ctx, Reg::ecx);
        e.bind_label(skip_free);
        e.pop_r32(Reg::edx);
        e.mov_r32_mem(Reg::eax, mem(Reg::esp));  // 源块
        e.mov_mem_r32(mem(Reg::edx), Reg::eax);  // 转移 install
        e.add_r32_imm32(Reg::esp, 4);            // 丢弃源块槽
        return {};
    }
    emit_object_copy_new_from(ctx, Reg::eax);  // eax = 新块
    e.push_r32(Reg::eax);
    if (auto status = emit_lvalue_storage(ctx, target.value(), Reg::edx);
        !status.ok()) {
        return status;
    }
    e.push_r32(Reg::edx);  // [esp] = 目标地址，+4 新块，+8 源块
    e.mov_r32_mem(Reg::ecx, mem(Reg::edx));  // 旧块
    emit_object_clear_free(ctx, Reg::ecx);
    e.pop_r32(Reg::edx);
    e.pop_r32(Reg::eax);  // 新块
    e.mov_mem_r32(mem(Reg::edx), Reg::eax);  // install
    e.add_r32_imm32(Reg::esp, 4);  // 丢弃源块槽
    return {};
}

// 从 from_reg 起的对象数组元素：逐元素 ObjClear + MFree。
// block_reg 可为 0；from_reg 被压栈保存，保留 ebx/esi/edi。
void emit_object_array_elements_from(Context& ctx, Reg block_reg,
                                     Reg from_reg) {
    X86Emitter& e = ctx.emitter;
    const LabelId done = e.create_label();
    const LabelId count_loop = e.create_label();
    const LabelId count_done = e.create_label();
    const LabelId elem_loop = e.create_label();
    const LabelId elem_done = e.create_label();
    const LabelId skip = e.create_label();
    e.push_r32(Reg::ebx);
    e.push_r32(Reg::esi);
    e.push_r32(Reg::edi);
    e.push_r32(from_reg);
    e.mov_r32_r32(Reg::ebx, block_reg);
    e.test_r32_r32(Reg::ebx, Reg::ebx);
    e.jcc_label(Condition::e, done);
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
    e.test_r32_r32(Reg::edx, Reg::edx);
    e.jcc_label(Condition::e, done);
    e.lea_r32_mem(Reg::esi, mem(Reg::ebx, Reg::edx, 4, 4));
    e.bind_label(elem_loop);
    e.mov_r32_mem(Reg::eax, mem(Reg::esp));
    e.cmp_r32_r32(Reg::eax, Reg::edi);
    e.jcc_label(Condition::ae, elem_done);
    e.mov_r32_mem(Reg::ecx, mem(Reg::esi, Reg::eax, 4, 0));
    e.test_r32_r32(Reg::ecx, Reg::ecx);
    e.jcc_label(Condition::e, skip);
    emit_object_clear_free(ctx, Reg::ecx);
    e.bind_label(skip);
    e.inc_mem(mem(Reg::esp));
    e.jmp_label(elem_loop);
    e.bind_label(elem_done);
    e.bind_label(done);
    e.add_r32_imm32(Reg::esp, 4);
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebx);
}

// 从 from_reg 起的对象数组元素槽逐个初始化：MMalloc(8)+清零并写入槽。
// block_reg 可为 0；from_reg 被压栈保存，保留 ebx/esi/edi。
// ECL objarr_redim OBJ：重定义数组新增的元素槽各得一个独立 8B 清零块
// （旧槽保留的块原样转移，不 clone、不重复分配）。
void emit_object_init_array_elements_from(Context& ctx, Reg block_reg,
                                          Reg from_reg) {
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
    e.test_r32_r32(Reg::ebx, Reg::ebx);
    e.jcc_label(Condition::e, done);
    // edi = 元素总数（各维相乘）；edx = nDims。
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
    // esi = 元素区首地址（块 + 4 + 4*nDims）。
    e.lea_r32_mem(Reg::esi, mem(Reg::ebx, Reg::edx, 4, 4));
    e.bind_label(elem_loop);
    e.mov_r32_mem(Reg::ecx, mem(Reg::esp));
    e.cmp_r32_r32(Reg::ecx, Reg::edi);
    e.jcc_label(Condition::ae, elem_done);
    e.push_r32(Reg::ecx);
    emit_object_init_eax(ctx);  // eax = 新 8B 清零块
    e.pop_r32(Reg::ecx);
    e.mov_mem_r32(mem(Reg::esi, Reg::ecx, 4, 0), Reg::eax);
    e.inc_mem(mem(Reg::esp));
    e.jmp_label(elem_loop);
    e.bind_label(elem_done);
    e.bind_label(done);
    e.add_r32_imm32(Reg::esp, 4);
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebx);
}

// 批 3i：`变体型 ＝ 变体型` 赋值协议（ECL probe-varassign OBJ）：
//   new = MMalloc(16) + VariantCopy(src)
//   VariantClear(old) → MFree(old) → install new
// 与结构/类整体赋值同一 clone-new → free-old → install 模式；自赋值也安全。
// 例外（ECL 实测）：源是本表达式拥有的临时 16B 块（库返回）时**转移**
// 指针 —— 先 Clear/MFree 旧目标，再直接安装源块，不做 MMalloc/VariantCopy。
common::Status emit_variant_assign(Context& ctx, ast::ExprId target_id,
                                   ast::ExprId value_id) {
    // B27-R3：662 透明解包后 type_of/owned 判定按实参本身。
    value_id = transparent_clone_const_arg(ctx, value_id);
    X86Emitter& e = ctx.emitter;
    if (auto status = emit_expr(ctx, value_id, 0); !status.ok()) {
        return status;
    }
    if (type_of(ctx, value_id) != ValueType::Variant) {
        return common::Status::failure(
            "codegen: 变体型赋值需要变体型值（ECL 10044）");
    }
    const bool source_owned = ctx.expr_variant_owned;
    auto target = resolve_lvalue(ctx, target_id);
    if (!target.ok()) return target.status();
    if (target.value().type != ValueType::Variant) {
        return common::Status::failure(
            "codegen: 变体型赋值目标不是变体型");
    }
    if (source_owned) {
        // ECL：库返回的临时 Variant 赋给 Variant 左值 = **转移块指针**，
        // 不 clone（tmp/r-unblocked/varrret/ecl.dis 0x7e–0x118）：
        //   保存源块 → VariantClear/MFree 旧目标 → 安装源块。
        // 防御：旧目标恰好等于源块时跳过释放，避免 double-free。
        e.push_r32(Reg::eax);  // [esp] = 源块
        if (auto status = emit_lvalue_storage(ctx, target.value(), Reg::edx);
            !status.ok()) {
            return status;
        }
        e.push_r32(Reg::edx);  // [esp] = 目标地址，+4 源块
        e.mov_r32_mem(Reg::ecx, mem(Reg::edx));  // 旧块
        const LabelId skip_free = e.create_label();
        e.cmp_r32_mem(Reg::ecx, mem(Reg::esp, 4));
        e.jcc_label(Condition::e, skip_free);
        emit_variant_clear_free(ctx, Reg::ecx);
        e.bind_label(skip_free);
        e.pop_r32(Reg::edx);
        e.mov_r32_mem(Reg::eax, mem(Reg::esp));  // 源块
        e.mov_mem_r32(mem(Reg::edx), Reg::eax);  // 转移 install
        e.add_r32_imm32(Reg::esp, 4);            // 丢弃源块槽
        return {};
    }
    e.push_r32(Reg::eax);  // 源块
    emit_variant_copy_new_from(ctx, Reg::eax);  // eax = 新 16B 块
    e.push_r32(Reg::eax);  // [esp] = 新块，[esp+4] = 源块
    if (auto status = emit_lvalue_storage(ctx, target.value(), Reg::edx);
        !status.ok()) {
        return status;
    }
    e.push_r32(Reg::edx);  // [esp] = 目标地址，+4 新块，+8 源块
    e.mov_r32_mem(Reg::ecx, mem(Reg::edx));  // 旧块
    emit_variant_clear_free(ctx, Reg::ecx);
    e.pop_r32(Reg::edx);
    e.pop_r32(Reg::eax);  // 新块
    e.mov_mem_r32(mem(Reg::edx), Reg::eax);  // install
    e.add_r32_imm32(Reg::esp, 4);  // 丢弃源块槽
    return {};
}

// 从 from_reg 起的 Variant 数组元素：逐元素 VariantClear + MFree。
// block_reg 可为 0；from_reg 被压栈保存，保留 ebx/esi/edi。
void emit_variant_array_elements_from(Context& ctx, Reg block_reg,
                                      Reg from_reg) {
    X86Emitter& e = ctx.emitter;
    const LabelId done = e.create_label();
    const LabelId count_loop = e.create_label();
    const LabelId count_done = e.create_label();
    const LabelId elem_loop = e.create_label();
    const LabelId elem_done = e.create_label();
    const LabelId skip = e.create_label();
    e.push_r32(Reg::ebx);
    e.push_r32(Reg::esi);
    e.push_r32(Reg::edi);
    e.push_r32(from_reg);
    e.mov_r32_r32(Reg::ebx, block_reg);
    e.test_r32_r32(Reg::ebx, Reg::ebx);
    e.jcc_label(Condition::e, done);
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
    e.test_r32_r32(Reg::edx, Reg::edx);
    e.jcc_label(Condition::e, done);
    e.lea_r32_mem(Reg::esi, mem(Reg::ebx, Reg::edx, 4, 4));
    e.bind_label(elem_loop);
    e.mov_r32_mem(Reg::eax, mem(Reg::esp));
    e.cmp_r32_r32(Reg::eax, Reg::edi);
    e.jcc_label(Condition::ae, elem_done);
    e.mov_r32_mem(Reg::ecx, mem(Reg::esi, Reg::eax, 4, 0));
    e.test_r32_r32(Reg::ecx, Reg::ecx);
    e.jcc_label(Condition::e, skip);
    emit_variant_clear_free(ctx, Reg::ecx);
    e.bind_label(skip);
    e.inc_mem(mem(Reg::esp));
    e.jmp_label(elem_loop);
    e.bind_label(elem_done);
    e.bind_label(done);
    e.add_r32_imm32(Reg::esp, 4);
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebx);
}

// 从 from_reg 起的 Variant 数组元素槽逐个初始化：MMalloc(16)+清零+vt=VT_I4
// 并写入槽。block_reg 可为 0；from_reg 被压栈保存，保留 ebx/esi/edi。
// ECL pA2_redefine OBJ 实测：`重定义数组(va, 真, 5)` 新增元素槽指向有效
// 16B VARIANT 块（`mov [ebx],3`），而非 NULL；后续取数值读 0。
void emit_variant_init_array_elements_from(Context& ctx, Reg block_reg,
                                           Reg from_reg) {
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
    e.test_r32_r32(Reg::ebx, Reg::ebx);
    e.jcc_label(Condition::e, done);
    // edi = 元素总数（各维相乘）；edx = nDims。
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
    // esi = 元素区首地址（块 + 4 + 4*nDims）。
    e.lea_r32_mem(Reg::esi, mem(Reg::ebx, Reg::edx, 4, 4));
    e.bind_label(elem_loop);
    e.mov_r32_mem(Reg::ecx, mem(Reg::esp));
    e.cmp_r32_r32(Reg::ecx, Reg::edi);
    e.jcc_label(Condition::ae, elem_done);
    e.push_r32(Reg::ecx);
    emit_variant_init_eax(ctx);  // eax = 新 16B VARIANT 块（vt=3）
    e.pop_r32(Reg::ecx);
    e.mov_mem_r32(mem(Reg::esi, Reg::ecx, 4, 0), Reg::eax);
    e.inc_mem(mem(Reg::esp));
    e.jmp_label(elem_loop);
    e.bind_label(elem_done);
    e.bind_label(done);
    e.add_r32_imm32(Reg::esp, 4);
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebx);
}

// ---------- W24/P5：控件/窗口/菜单属性运行期读写 ----------
//
// ECL 1.2.5.7 实测（静态 lib，反汇编 ECL OBJ 的 ecode）：
//   MReadProperty (window_tag, unit_tag, propIdx, -1)
//       cdecl 4 参数；文本/整数/逻辑结果在 eax（文本为借用指针）。
//   MWriteProperty(window_tag, unit_tag, propIdx, -1, value_lo, value_hi)
//       cdecl 6 参数；文本=GBK 串指针，整数/逻辑=32 位值，double/日期
//       按 64 位 lo/hi 传递。
// propIdx 是支持库类型属性表内的 **0 基**下标（.e 的 Member TAG 是 1 基）。
// 压入组件型对象的运行期两半：先 unit、再 obj（ECL ABI）。obj/unit
// 可能来自局部 8B 栈槽、全局/程序集 8B 槽，或结构/类字段/数组元素的
// 8B 槽（发射期按成员路径求址）。
common::Status emit_control_property_read(
    Context& ctx, const ControlPropertyAccess& access,
    std::int32_t sub_index) {
    auto type = property_value_type(*access.property);
    if (!type.ok()) {
        return common::Status::failure(
            "codegen: 控件/窗口 \"" + access.control_name + "\" 的属性 \"" +
            access.property->name + "\"：" + type.status().to_string());
    }
    if (detail::linkimage_diag_enabled()) {
        detail::linkimage_diag(
            "prop-read method=%s control=%s window=0x%08X unit=0x%08X "
            "prop=%u name=%s sub=%d component=%d%s",
            std::string(ast::string_at(ctx.program, ctx.method.name)).c_str(),
            access.control_name.c_str(), access.window_tag, access.unit_tag,
            access.property_index, access.property->name.c_str(), sub_index,
            access.is_component ? 1 : 0,
            (!access.is_component &&
             (access.window_tag == 0 || access.unit_tag == 0))
                ? " NULL_TAG"
                : "");
    }
    X86Emitter& e = ctx.emitter;
    e.push_imm32(static_cast<std::uint32_t>(sub_index));
    e.push_imm32(access.property_index);
    if (access.is_component) {
        // ECL ABI：push unit; push obj（obj/unit 取自 8B 槽的运行期值）。
        if (auto status = emit_push_component_obj_unit(ctx, access);
            !status.ok()) {
            return status;
        }
    } else {
        e.push_imm32(access.unit_tag);
        e.push_imm32(access.window_tag);
    }
    emit_extern_call(ctx, "_krnl_MReadProperty");
    e.add_r32_imm32(Reg::esp, 16);
    if (type.value() == ValueType::Text) {
        // 运行期返回支持库内部/临时文本指针；接手方按借用处理（需要持久化
        // 时由赋值路径深拷贝）。
        ctx.expr_owner = TextOwner::Borrowed;
    } else if (type.value() == ValueType::Binary) {
        // ECL OBJ：UD_CUSTOMIZE(1024) / UD_MUSIC(1012) 的 MReadProperty
        // 返回**调用方拥有的新块**（读后释放目标旧块并接管返回值，方法
        // 尾声释放）。其它 Binary 属性（UD_PIC 1009/UD_ICON 1010、以及本
        // 批修正为字节集的 UD_CURSOR 1011/UD_IMAGE_LIST 1023）未取得 ECL
        // OBJ 所有权证据 [未取证]，保持借用，不能无条件外推。
        const std::uint32_t ud_type = access.property->ud_type;
        ctx.expr_bin_owner = (ud_type == 1012u || ud_type == 1024u)
                                 ? BinOwner::Owned
                                 : BinOwner::Borrowed;
    } else if (type.value() == ValueType::Struct) {
        // ECL OBJ（p_winfont）：整体 `g = 控件.字体` 的 MReadProperty(-1)
        // 返回新 28B 块，调用方拥有；赋给字体变量时直接接管。sub_index>=0
        // 是读取子元素值，不产生新块，不能按 owned 结构处理。
        if (sub_index < 0) ctx.expr_struct_owner = StructOwner::Owned;
    } else if (type.value() == ValueType::Double) {
        // _krnl_MReadProperty 声明为 __int64（EDX:EAX，Krnl.obj 符号
        // `?ReadProperty@CKrnlApp@@QAE_JKKHH@Z`）。UD_DOUBLE /
        // UD_DATE_TIME 的 64 位值就是值的位模式，转成表达式约定的 ST0。
        e.sub_r32_imm32(Reg::esp, 8);
        e.mov_mem_r32(mem(Reg::esp), Reg::eax);
        e.mov_mem_r32(mem(Reg::esp, 4), Reg::edx);
        e.fld_mem64(mem(Reg::esp));
        e.add_r32_imm32(Reg::esp, 8);
    }
    ++ctx.property_reads;
    return {};
}

// 值已求值：文本/整数/逻辑在 eax，double 在 st0。连续赋值（AssignChain）
// 只求值一次，逐个目标复用本函数；普通赋值先 emit_expr 再调用。
namespace {
// 属性/表达式类型码 → ECL 10044 文案中的类型名。
std::string property_type_label(ValueType type) {
    switch (type) {
        case ValueType::Int: return "整数型";
        case ValueType::Bool: return "逻辑型";
        case ValueType::Double: return "双精度小数型";
        case ValueType::Text: return "文本型";
        case ValueType::Binary: return "字节集";
        case ValueType::Float: return "小数型";
        case ValueType::Long: return "长整数型";
        case ValueType::Statement: return "语句型";
        case ValueType::Variant: return "变体型";
        case ValueType::Object: return "对象";
        case ValueType::Struct: return "自定义数据类型";
    }
    return "未知类型";
}

// P5：ECL 1.2.5.7 对属性赋值的类型不匹配统一报 10044。源类型优先按
// 表达式静态类型码区分日期（ValueType::Double 同时承载日期/双精度）。
std::string property_conversion_message(ValueType source, ValueType target,
                                        std::uint32_t source_type_code) {
    const std::uint32_t normalized_source =
        source_type_code & ~0x20000000u;
    const std::string source_label =
        normalized_source == kDtDate
            ? std::string("日期时间型")
            : std::string(property_type_label(source));
    return "错误(10044): 不能将“" + source_label + "”数据转换到“" +
           property_type_label(target) + "”数据。";
}

std::string property_conversion_error(ValueType source, ValueType target,
                                      std::uint32_t source_type_code) {
    return "codegen: ECL_10044: " +
           property_conversion_message(source, target, source_type_code);
}

// P3：目标字节集属性可接受的“纯数值字面量数组”。只认 emit_byteset_literal
// 能发射的元素（整数/小数/数值常量）；逻辑/文本/其它表达式返回 false，
// 交给普通数组路径按 ECL 10044 拒绝。
bool property_value_is_numeric_byteset_literal(const Context& ctx,
                                               ast::ExprId id) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr || expr->kind != ast::ExprKind::Array) return false;
    if (expr->u8b == static_cast<std::uint8_t>(ast::ArrayHint::ByteSet)) {
        return true;
    }
    if (expr->kids.begin + expr->kids.count >
        ctx.program.arena.expr_children.size()) {
        return false;
    }
    for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
        const ast::Expr* element = ast::expr_at(
            ctx.program,
            ctx.program.arena.expr_children[expr->kids.begin + i]);
        if (element == nullptr) return false;
        const ast::ConstDecl* decl = nullptr;
        if (element->kind == ast::ExprKind::Literal &&
            static_cast<ast::LitKind>(element->lit_kind) ==
                ast::LitKind::Const) {
            const ast::Ref* ref = ast::ref_at(ctx.program, element->ref);
            decl = ref != nullptr ? find_const_decl(ctx.program, ref->tag)
                                  : nullptr;
        } else if (element->kind == ast::ExprKind::RefExpr) {
            const ast::Ref* ref = ast::ref_at(ctx.program, element->ref);
            if (ref != nullptr && ref->kind == ast::RefKind::Constant) {
                decl = find_const_decl(ctx.program, ref->tag);
            }
        }
        if (decl != nullptr) {
            if (decl->kind != ast::LitKind::Int &&
                decl->kind != ast::LitKind::Double) {
                return false;
            }
            continue;
        }
        if (element->kind != ast::ExprKind::Literal) return false;
        const auto kind = static_cast<ast::LitKind>(element->lit_kind);
        if (kind != ast::LitKind::Int && kind != ast::LitKind::Double) {
            return false;
        }
    }
    return true;
}
}  // namespace

common::Status emit_control_property_write_prepared(Context& ctx, const ControlPropertyAccess& access, ValueType source, TextOwner source_owner, bool source_is_all, std::uint32_t source_type_code) {
    auto target_type = property_value_type(*access.property);
    if (!target_type.ok()) {
        return common::Status::failure(
            "codegen: 控件/窗口 \"" + access.control_name + "\" 的属性 \"" +
            access.property->name + "\"：" + target_type.status().to_string());
    }
    if ((access.property->state & 4u) != 0) {
        // ECL 1.2.5.7 实测：写只读属性（state bit2）报
        // `错误(10090): “<类型>”的“<属性>”属性为只读属性，不能写入数据。`
        return common::Status::failure(
            "codegen: ECL_10090: 错误(10090): “" + access.type_name + "”的“" +
            access.property->name +
            "”属性为只读属性，不能写入数据。");
    }
    // ECL 1.2.5.7 实测（tmp/r-rest/date_typecheck）：日期时间型属性只接受
    // 日期时间型数据；与整数/双精度等互转报 10044。日期在内部是 8B 存槽，
    // 但编译期类型身份必须单独判定。
    const std::uint32_t normalized_source = source_type_code & ~0x20000000u;
    const bool source_date = normalized_source == kDtDate;
    const bool source_known =
        source_type_code != 0 && normalized_source != kDtAll;
    const bool target_date = access.property->ud_type == 1004;  // UD_DATE_TIME
    if (!source_is_all && source_known &&
        (target_date != source_date)) {
        const std::string source_label =
            source_date ? std::string("日期时间型")
                        : property_type_label(source);
        const std::string target_label =
            target_date ? std::string("日期时间型")
                        : property_type_label(target_type.value());
        return common::Status::failure(
            "codegen: ECL_10044: 错误(10044): 不能将“" + source_label +
            "”数据转换到“" + target_label + "”数据。");
    }
    if (detail::linkimage_diag_enabled()) {
        detail::linkimage_diag(
            "prop-write method=%s control=%s window=0x%08X unit=0x%08X "
            "prop=%u name=%s source=%s component=%d%s",
            std::string(ast::string_at(ctx.program, ctx.method.name)).c_str(),
            access.control_name.c_str(), access.window_tag, access.unit_tag,
            access.property_index, access.property->name.c_str(),
            property_type_label(source).c_str(), access.is_component ? 1 : 0,
            (!access.is_component &&
             (access.window_tag == 0 || access.unit_tag == 0))
                ? " NULL_TAG"
                : "");
    }
    X86Emitter& e = ctx.emitter;
    bool temporary_bytes = false;  // 栈上额外保存的值字节（double 为 8B）
    if (target_type.value() == ValueType::Text) {
        // 通用型（0x80000000）右值：ECL 运行期校验 ECX==0x80000004 后按
        // 指针使用（probe-wild5 OBJ `MWriteProperty(..., value_lo=文本
        // 指针, value_hi=0)`）。C9-5 接入运行期检查；非法 dt 报错误码 5
        // 后写空文本，绝不把整数当指针。
        if (source_is_all && ctx.expr_all_valid) {
            emit_all_check_text(ctx);
        }
        if (!value_type_accepts(ValueType::Text, source, source_is_all)) {
            return common::Status::failure(property_conversion_error(
                source, ValueType::Text, source_type_code));
        }
        e.push_r32(Reg::eax);       // 暂存文本指针
        e.push_imm32(0);            // value_hi
        e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        e.push_r32(Reg::eax);       // value_lo = GBK 指针
    } else if (target_type.value() == ValueType::Binary) {
        // UD_CUSTOMIZE(1024)：值按字节集块指针传递（iext `表项` ECL OBJ：
        // push value_hi=0、value_lo=块指针）。
        if (!value_type_accepts(ValueType::Binary, source, source_is_all)) {
            return common::Status::failure(property_conversion_error(
                source, ValueType::Binary, source_type_code));
        }
        e.push_r32(Reg::eax);       // 暂存块指针
        e.push_imm32(0);            // value_hi
        e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        e.push_r32(Reg::eax);       // value_lo = 块指针
    } else if (target_type.value() == ValueType::Struct) {
        // ECL OBJ（tmp/evid-font/p_winfont：`编辑框_测试.字体 = f`）：
        // MWriteProperty(obj,unit,propIdx=12,subIdx=-1, value_lo=f 块指针,
        // value_hi=0)；支持库只复制内容，**不转移** f 的所有权（OBJ 之后
        // 仍析构 f）。这里同样只传指针，不接管源块。
        if (!value_type_accepts(ValueType::Struct, source, source_is_all)) {
            return common::Status::failure(property_conversion_error(
                source, ValueType::Struct, source_type_code));
        }
        e.push_r32(Reg::eax);       // 暂存块指针
        e.push_imm32(0);            // value_hi
        e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        e.push_r32(Reg::eax);       // value_lo = 块指针
    } else if (target_type.value() == ValueType::Double) {
        if (source == ValueType::Text || source == ValueType::Binary ||
            source == ValueType::Struct) {
            return common::Status::failure(property_conversion_error(
                source, target_type.value(), source_type_code));
        }
        emit_value_to_double(ctx, source);
        e.sub_r32_imm32(Reg::esp, 8);
        e.fstp_mem64(mem(Reg::esp));
        e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        e.push_r32(Reg::eax);       // value_hi
        e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        e.push_r32(Reg::eax);       // value_lo
        temporary_bytes = true;
    } else {
        if (source == ValueType::Text || source == ValueType::Binary ||
            source == ValueType::Struct) {
            return common::Status::failure(property_conversion_error(
                source, target_type.value(), source_type_code));
        }
        emit_value_to_int(ctx, source);
        e.push_r32(Reg::eax);       // 暂存整数
        e.push_imm32(0);            // value_hi
        e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        e.push_r32(Reg::eax);       // value_lo
    }
    e.push_imm32(0xFFFFFFFFu);      // -1
    e.push_imm32(access.property_index);
    if (access.is_component) {
        // ECL ABI：push unit; push obj（运行期 8B 槽的两半）。
        if (auto status = emit_push_component_obj_unit(ctx, access);
            !status.ok()) {
            return status;
        }
    } else {
        e.push_imm32(access.unit_tag);
        e.push_imm32(access.window_tag);
    }
    emit_extern_call(ctx, "_krnl_MWriteProperty");
    e.add_r32_imm32(Reg::esp, 24);  // 6 个参数
    if (target_type.value() == ValueType::Text && !source_is_all &&
        source_owner == TextOwner::Owned) {
        // 本次赋值产生的临时文本由本方法释放（支持库只拷贝内容）。
        // 通用型右值按借用处理：取数据/哈希表取值等返回的是支持库内部
        // 指针的可能性未确证，释放可能破坏来源对象。
        e.mov_r32_mem(Reg::eax, mem(Reg::esp));
        emit_text_free_eax(ctx);
    }
    if (target_type.value() == ValueType::Struct && !source_is_all &&
        ctx.expr_struct_owner == StructOwner::Owned) {
        // [推断] 源是整体字体读取返回的新块（本方法拥有）；属性写只复制
        // 内容，随后按元素型对象析构该临时块：文本字段 MFree + 父块 MFree。
        const StructLayout* layout = ctx.data_layout.find_struct(
            property_data_type_code(*access.property));
        e.mov_r32_mem(Reg::eax, mem(Reg::esp));
        if (layout != nullptr) {
            if (auto status = emit_owned_fields_destroy_ptr(
                    ctx, layout->fields, Reg::eax);
                !status.ok()) {
                return status;
            }
            e.mov_r32_mem(Reg::eax, mem(Reg::esp));
        }
        e.push_r32(Reg::eax);
        emit_heap_call(ctx, "_krnl_MFree");
        e.add_r32_imm32(Reg::esp, 4);
    }
    e.add_r32_imm32(Reg::esp, temporary_bytes ? 8 : 4);
    ++ctx.property_writes;
    return {};
}

common::Status emit_control_property_write(
    Context& ctx, const ControlPropertyAccess& access,
    ast::ExprId value_id) {
    // P3（方案 B）：文本工程的 `图片框1.图片 = {1,2,3}`、`控件.图片 = {…}`
    // 字面量数组直接按字节集发射。parse 期的 ArrayHint 只识别已声明变量
    // 目标，不认识控件属性；这里在发射期按目标 UD 字节集类 + 源为纯数值
    // 字面量数组补齐（同时覆盖 .e 手写 AST）。非纯数值字面量（文本/逻辑/
    // 非字面量元素）仍走普通数组路径，由类型检查报 ECL 10044。
    const ast::Expr* value_expr = ast::expr_at(ctx.program, value_id);
    const bool binary_target =
        libmeta::unit_property_kind(access.property->ud_type) ==
        libmeta::UnitPropertyKind::Binary;
    const bool byteset_literal =
        binary_target && value_expr != nullptr &&
        property_value_is_numeric_byteset_literal(ctx, value_id);
    if (byteset_literal) {
        if (auto status = emit_byteset_literal(ctx, *value_expr);
            !status.ok()) {
            return status;
        }
        return emit_control_property_write_prepared(
            ctx, access, ValueType::Binary, TextOwner::None,
            /*source_is_all=*/false, kDtBin);
    }
    if (auto status = emit_expr(ctx, value_id, 0); !status.ok()) {
        return status;
    }
    std::uint32_t source_type_code = 0;
    if (auto code = expression_type_code(ctx, value_id, 0); code.ok()) {
        source_type_code = code.value();
    }
    return emit_control_property_write_prepared(
        ctx, access, type_of(ctx, value_id), ctx.expr_owner,
        expr_is_all_type(ctx, value_id), source_type_code);
}

// 嵌套属性成员（`编辑框.字体.字号`）。ECL OBJ（tmp/evid-font/p_winfont）：
// 直接发 MReadProperty(obj, unit, propIdx, subIdx)，subIdx = 元素 0 基下标
// （字体大小=5、字体名称=6）；**不**先读整块再按偏移访问。
common::Status emit_nested_property_field_read(
    Context& ctx, const NestedPropertyField& nested) {
    const StructField& field = *nested.field;
    const std::int32_t sub_index =
        static_cast<std::int32_t>(field.tag) - 1;
    if (auto status =
            emit_control_property_read(ctx, nested.property, sub_index);
        !status.ok()) {
        return status;
    }
    X86Emitter& e = ctx.emitter;
    // MReadProperty(subIdx) 直接返回子元素值：整数在 eax，文本/字节集是
    // 指针（借用），长整数在 edx:eax，8B 浮点是 edx:eax 的位模式。
    if (field.type == ValueType::Double || field.type == ValueType::Long) {
        if (field.type == ValueType::Double) {
            e.sub_r32_imm32(Reg::esp, 8);
            e.mov_mem_r32(mem(Reg::esp), Reg::eax);
            e.mov_mem_r32(mem(Reg::esp, 4), Reg::edx);
            e.fld_mem64(mem(Reg::esp));
            e.add_r32_imm32(Reg::esp, 8);
        }
        // Long 保持 EDX:EAX。
    } else if (field.type == ValueType::Text) {
        // 嵌套文本读返回借用指针；赋给文本变量时由赋值路径深拷贝。
        ctx.expr_owner = TextOwner::Borrowed;
    } else if (field.type == ValueType::Binary) {
        ctx.expr_bin_owner = BinOwner::Borrowed;
    }
    return {};
}

// 嵌套属性成员写：ECL OBJ 直接发
// MWriteProperty(obj, unit, propIdx, subIdx, value_lo, value_hi)（一次调用
// 完成，不先读、不整体写回）。value_hi=0，整数/指针在 value_lo。
common::Status emit_nested_property_field_write(
    Context& ctx, const NestedPropertyField& nested, ast::ExprId value_id) {
    const StructField& field = *nested.field;
    const std::int32_t sub_index =
        static_cast<std::int32_t>(field.tag) - 1;
    // 这里必须用 infer_expr 取真实类型：type_of 在推断未就绪时回退 Int，
    // 会把 `取字体名(...)`（文本返回）误判成非文本。
    auto inferred = infer_expr(ctx, value_id, 0);
    if (!inferred.ok()) return inferred.status();
    const ValueType source = inferred.value();
    const bool source_is_all =
        source == ValueType::Int && expr_is_all_type(ctx, value_id);
    if (field.type == ValueType::Text ||
        field.type == ValueType::Binary) {
        if (!value_type_accepts(field.type, source, source_is_all)) {
            return common::Status::failure(
                "codegen: 控件/窗口 \"" + nested.property.control_name +
                "\" 的子对象属性字段拒绝非" +
                (field.type == ValueType::Text ? "文本" : "字节集") +
                "赋值");
        }
    } else if (source == ValueType::Text ||
               source == ValueType::Binary ||
               source == ValueType::Struct) {
        return common::Status::failure(
            "codegen: 控件/窗口 \"" + nested.property.control_name +
            "\" 的子对象属性字段拒绝非数值赋值");
    }
    if (auto status = emit_expr(ctx, value_id, 0); !status.ok()) {
        return status;
    }
    X86Emitter& e = ctx.emitter;
    bool temporary_bytes = false;
    const TextOwner source_owner = ctx.expr_owner;
    if (field.type == ValueType::Double) {
        emit_value_to_double(ctx, source);
        e.sub_r32_imm32(Reg::esp, 8);
        e.fstp_mem64(mem(Reg::esp));       // [esp]=lo,[esp+4]=hi
        e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        e.push_r32(Reg::eax);              // value_hi
        e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        e.push_r32(Reg::eax);              // value_lo
        temporary_bytes = true;
    } else if (field.type == ValueType::Long) {
        emit_value_to_long(ctx, source);
        e.push_r32(Reg::eax);              // 暂存 lo
        e.push_r32(Reg::edx);              // value_hi
        e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        e.push_r32(Reg::eax);              // value_lo
    } else {
        if (field.type != ValueType::Text &&
            field.type != ValueType::Binary) {
            emit_value_to_int(ctx, source);
        }
        e.push_r32(Reg::eax);              // 暂存值
        e.push_imm32(0);                   // value_hi
        e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        e.push_r32(Reg::eax);              // value_lo
    }
    e.push_imm32(static_cast<std::uint32_t>(sub_index));
    e.push_imm32(nested.property.property_index);
    if (nested.property.is_component) {
        if (auto status =
                emit_push_component_obj_unit(ctx, nested.property);
            !status.ok()) {
            return status;
        }
    } else {
        e.push_imm32(nested.property.unit_tag);
        e.push_imm32(nested.property.window_tag);
    }
    emit_extern_call(ctx, "_krnl_MWriteProperty");
    e.add_r32_imm32(Reg::esp, 24);
    if (field.type == ValueType::Text && !source_is_all &&
        source_owner == TextOwner::Owned) {
        // 支持库只复制内容；本次赋值产生的临时文本由本方法释放。
        e.mov_r32_mem(Reg::eax, mem(Reg::esp));
        emit_text_free_eax(ctx);
    }
    e.add_r32_imm32(Reg::esp, temporary_bytes ? 8 : 4);
    ++ctx.property_writes;
    return {};
}

// W20b2 阶段 2b：空块下标访问的运行期错误。ECL 实测空成员数组（声明
// "0"）在未分配时取数组成员数/取数组下标均为 0；下标访问则报
// “数组成员引用下标超出定义范围”（MReportError code 1，弹窗阻塞）。
// 这里按同一错误码报告，返回后终止进程，避免空指针崩溃。
void emit_empty_array_access_error(Context& ctx) {
    X86Emitter& e = ctx.emitter;
    // p3 = 方法内字节偏移（ECL 同口径，便于定位出错的下标访问）。
    e.push_imm32(static_cast<std::uint32_t>(ctx.emitter.size()));
    e.push_imm32(ctx.method.tag);                // p2 = 方法 TAG
    e.push_imm32(1);                             // code 1
    emit_extern_call(ctx, "_krnl_MReportError");
    e.add_r32_imm32(Reg::esp, 12);
    e.push_imm32(1);
    emit_extern_call(ctx, "_krnl_MExitProcess");
    e.add_r32_imm32(Reg::esp, 4);
}

// W18：`结束 ()`（krnln 命令下标 14 / reserved 15）。
// ECL 1.2.5.7 实测（txt 探针，OBJ 反汇编）：
//   6A 00                push 0
//   FF 15 24 00 00 00    call [ehelpfn+0x24]   ; _krnl_MExitProcess
// 结束无参数、无返回值；进程立即退出，OBJ 中其后的语句仍照常发射
// （运行期不可达，与 ECL 一致）。`结束 (0)` 被 ECL 以错误(10045)拒绝
// （参数过多），这里同样在 codegen 报错。
common::Status emit_end_statement(Context& ctx, const ast::Range& args) {
    if (!args.empty()) {
        return common::Status::failure(
            "codegen: 结束 takes no arguments (ECL error 10045)");
    }
    ctx.emitter.push_imm32(0);
    emit_extern_call(ctx, "_krnl_MExitProcess");
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
    return {};
}

void emit_heap_call(Context& ctx, const char* symbol) {
    emit_extern_call(ctx, symbol);
    if (std::strcmp(symbol, "_krnl_MMalloc") == 0) {
        ++ctx.array_heap_allocs;
    } else if (std::strcmp(symbol, "_krnl_MFree") == 0) {
        ++ctx.array_heap_frees;
    } else if (std::strcmp(symbol, "_krnl_MRealloc") == 0) {
        // W20b1：MRealloc = 释放旧块 + 分配新块；计入 alloc/free 两侧，
        // 保持既有 W20b1 堆统计（alloc/free 平衡）口径不变。
        ++ctx.array_heap_allocs;
        ++ctx.array_heap_frees;
    }
}

// G3-D：--epk-dispatch 下文本/字节集释放统一走运行期守卫
// `ecxx_epk_free`：EPK 映像/var 内 const 指针直接跳过，宿主堆块再交给
// 静态 krnln MFree。默认（无开关）路径仍直接调用 _krnl_MFree。
void emit_text_free_eax(Context& ctx) {
    ctx.emitter.push_r32(Reg::eax);
    emit_extern_call(ctx, epk_aware_free_symbol(ctx));
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
}

// R15-1：安全文本释放。`_ecxx_safe_text_free(ptr)` =
//   if (ptr && HeapValidate(GetProcessHeap(), 0, ptr)) _krnl_MFree(ptr);
// 用于曾传给 DLL 的文本数组元素：DLL 可把槽改成静态/外部/进程堆块；
// ECL 的 HeapFree 对非本堆指针失败但不崩溃，ecxx 必须同样不崩
// （dll-nested-array-evidence §4.3）。helper 只在 COFF/exe 生成；LinkImage/
// EPK 在 emit_safe_text_free_eax 里退回宿主 `ecxx_epk_free`（同一门控）。
void ensure_safe_text_free_helper(Context& ctx) {
    if (!ctx.safe_text_free_needed) {
        ctx.safe_text_free_needed = true;
        ctx.safe_text_free_helper = ctx.emitter.create_label();
    }
}

void emit_safe_text_free_eax(Context& ctx) {
    if (ctx.options.call_abi == CallAbi::kLinkImage) {
        emit_text_free_eax(ctx);
        return;
    }
    ensure_safe_text_free_helper(ctx);
    ctx.emitter.push_r32(Reg::eax);
    ctx.emitter.call_label(ctx.safe_text_free_helper);
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
}

// B100-R8 Q1：字节集局部槽的安全释放。`强制交换变量` 可把整数/类指针等
// 非堆值写进字节集槽，普通 `_krnl_MFree` 会触发堆损坏；与文本复用同一
// HeapValidate 门控 helper（只释放本进程堆块）。LinkImage 同样退回宿主
// free（`ecxx_epk_free`/help+0x20 已有门控，实测动态编译不崩）。
void emit_safe_bin_free_eax(Context& ctx) {
    if (ctx.options.call_abi == CallAbi::kLinkImage) {
        emit_bin_free_eax(ctx);
        return;
    }
    ensure_safe_text_free_helper(ctx);
    ctx.emitter.push_r32(Reg::eax);
    ctx.emitter.call_label(ctx.safe_text_free_helper);
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
}

// B101：结构/类数组元素析构前的进程堆门控。`强制交换变量` 按 4B/8B 原样
// 互换元素槽，槽内可能不再是元素块指针（例如整数 42）；直接递归析构会
// 读 [42+off] 触发 AV 或把非堆指针交给 MFree 造成堆损坏。门控语义：
//   if (!HeapValidate(GetProcessHeap(), 0, eax)) goto invalid_label;
// 只跳过无效槽（ECL 对 arr_struct_elem_int / arr_text_elem_int 均 rc0）。
// LinkImage 的 help 向量无 HeapValidate（测试也要求它不引用该符号），退回
// 不门控，保持旧行为。
void emit_heap_valid_gate_eax(Context& ctx, LabelId invalid_label) {
    if (ctx.options.call_abi == CallAbi::kLinkImage) return;
    X86Emitter& e = ctx.emitter;
    const LabelId valid = e.create_label();
    const LabelId invalid = e.create_label();
    // 保存循环寄存器与指针；HeapValidate 是 stdcall（callee 清理 12B 参数）。
    e.push_r32(Reg::ecx);
    e.push_r32(Reg::edx);
    e.push_r32(Reg::eax);
    emit_extern_call(ctx, "_GetProcessHeap@0");
    e.mov_r32_mem(Reg::ecx, mem(Reg::esp));  // ecx = 保存的原指针
    e.push_r32(Reg::ecx);                    // lpMem
    e.push_imm32(0);
    e.push_r32(Reg::eax);
    emit_extern_call(ctx, "_HeapValidate@12");
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, invalid);
    e.mov_r32_mem(Reg::eax, mem(Reg::esp));  // 恢复元素指针
    e.add_r32_imm32(Reg::esp, 4);
    e.pop_r32(Reg::edx);
    e.pop_r32(Reg::ecx);
    e.jmp_label(valid);
    e.bind_label(invalid);
    e.add_r32_imm32(Reg::esp, 4);
    e.pop_r32(Reg::edx);
    e.pop_r32(Reg::ecx);
    e.jmp_label(invalid_label);
    e.bind_label(valid);
}

void emit_safe_text_free_helper_body(Context& ctx) {
    X86Emitter& e = ctx.emitter;
    e.bind_label(ctx.safe_text_free_helper);
    e.push_r32(Reg::ebx);
    e.mov_r32_mem(Reg::ebx, mem(Reg::esp, 8));  // ptr
    const LabelId done = e.create_label();
    e.test_r32_r32(Reg::ebx, Reg::ebx);
    e.jcc_label(Condition::e, done);
    emit_extern_call(ctx, "_GetProcessHeap@0");
    e.push_r32(Reg::ebx);
    e.push_imm32(0);
    e.push_r32(Reg::eax);
    emit_extern_call(ctx, "_HeapValidate@12");
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, done);
    e.push_r32(Reg::ebx);
    emit_extern_call(ctx, "_krnl_MFree");
    e.add_r32_imm32(Reg::esp, 4);
    e.bind_label(done);
    e.pop_r32(Reg::ebx);
    e.ret();
}

// ---------- C9-5：通用型（ALL）运行期类型码 ----------
//
// 证据：docs/reference/generic-runtime-type-plan.md §2–§4（ECL 1.2.5.7 OBJ）。
// ALL 值 = {lo=EAX, hi=EDX, dt=ECX}；下面的 helper 假定该三寄存器约定。

std::uint32_t all_dt_for_type_code(std::uint32_t type_code) {
    switch (type_code & ~0x20000000u) {
        case kDtAll: return 0;  // 表达式本身是 ALL：原样转发，不综合
        case kDtText: return kDtText;
        case kDtBin: return kDtBin;
        case kDtByte: return kDtByte;
        case kDtShort: return kDtShort;
        case kDtInt: return kDtInt;
        case kDtInt64: return kDtInt64;
        case kDtFloat: return kDtFloat;
        case kDtDouble: return kDtDouble;
        case kDtBool: return kDtBool;
        case kDtDate: return kDtDate;
        case kDtSubPtr: return kDtSubPtr;
        case kDtVariant: return kDtVariant;
        case kDtComObject: return kDtComObject;
        default: return type_code & ~0x20000000u;
    }
}

void emit_all_report_error(Context& ctx, std::uint32_t error_code) {
    // ECL OBJ：push <ecode offset>; push <方法 TAG>; push <错误码>;
    //           call [ehelpfn+0] (MReportError); add esp,12
    ctx.emitter.push_imm32(static_cast<std::uint32_t>(ctx.emitter.size()));
    ctx.emitter.push_imm32(ctx.method.tag);
    ctx.emitter.push_imm32(error_code);
    emit_extern_call(ctx, "_krnl_MReportError");
    ctx.emitter.add_r32_imm32(Reg::esp, 12);
}

void emit_all_check_text(Context& ctx) {
    // ECL：`mov ecx,[dt]; cmp ecx,0x80000004; je ok; MReportError(5,…)`。
    // T41：删除批 101b 对 <0x10000 低地址指针的额外拒绝（按 ECL 只校验 dt；
    // 残留/错位由程序编写者规避，不替用户兜底）。
    const LabelId ok = ctx.emitter.create_label();
    ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtText);
    ctx.emitter.jcc_label(Condition::e, ok);
    emit_all_report_error(ctx, kErrorUnitTypeMismatch);  // 5
    // 错误路径不能用非法值当文本指针（p15 的 SIGSEGV）：替换为空文本。
    // emit_empty_text_pointer 只改写 EAX（EDX=hi 保留）。
    if (auto status = emit_empty_text_pointer(ctx); !status.ok()) {
        // 空文本 econst 发射失败时保守使用 NULL（文本消费点按空串处理）。
        ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
    }
    ctx.emitter.bind_label(ok);
}

void emit_all_check_bin(Context& ctx) {
    // ECL p29 OBJ（字节集赋值消费点）：
    //   mov ecx,[dt]; cmp ecx,0x80000005; je ok;
    //   push <ecode offset>; push <method tag>; push 5; call MReportError;
    //   add esp,12; ok:
    // 错误码与文本消费点相同（5，通用型实际类型与目标不符）。
    const LabelId ok = ctx.emitter.create_label();
    ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtBin);
    ctx.emitter.jcc_label(Condition::e, ok);
    // T41：删除批 101b 的低地址块指针守卫（按 ECL 只校验 dt）。
    emit_all_report_error(ctx, kErrorUnitTypeMismatch);  // 5
    // 错误路径：把非法 lo 换为空字节集 econst 块（{ref=1,size=0}），
    // 后续按块指针消费/深拷贝安全；MFree 常量守卫跳过该块，不会双重释放。
    if (auto status = emit_empty_bin_pointer(ctx); !status.ok()) {
        ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);  // 保守 NULL
    }
    ctx.emitter.bind_label(ok);
}

void emit_all_check_bool(Context& ctx) {
    // ECL p12 OBJ：`cmp ecx,0x80000002; je ok; ... MReportError(5)`，随后
    // 直接使用 EAX（Bool 0/1），不做数值分派。
    const LabelId ok = ctx.emitter.create_label();
    ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtBool);
    ctx.emitter.jcc_label(Condition::e, ok);
    emit_all_report_error(ctx, kErrorUnitTypeMismatch);  // 5
    ctx.emitter.bind_label(ok);
}

void emit_all_check_date(Context& ctx) {
    // ECL p13 OBJ（`选择` 的 Date 混合分支）：`cmp ecx,0x80000003; je ok;
    // push off; push tag; push 5; MReportError`。错误后继续使用 EDX:EAX
    // 8B 位模式（日期内部就是 OLE 双精度），不做数值转换/替换。
    const LabelId ok = ctx.emitter.create_label();
    ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtDate);
    ctx.emitter.jcc_label(Condition::e, ok);
    emit_all_report_error(ctx, kErrorUnitTypeMismatch);  // 5
    ctx.emitter.bind_label(ok);
}

void emit_all_as_byteset(Context& ctx) {
    const bool owned = ctx.expr_all_owned;
    emit_all_check_bin(ctx);
    ctx.expr_bin_owner = owned ? BinOwner::Owned : BinOwner::Borrowed;
    ctx.expr_owner = TextOwner::None;
    ctx.expr_all_valid = false;
    ctx.expr_all_owned = false;
}

void emit_all_release_if_owned(Context& ctx) {
    // ECL p3：cmp ecx,4 / cmp ecx,5；EAX≠0 时 MFree。_krnl_MFree 内部跳过
    // NULL/econst，因此常量与空值安全。
    const LabelId done = ctx.emitter.create_label();
    const LabelId is_text = ctx.emitter.create_label();
    ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtText);
    ctx.emitter.jcc_label(Condition::e, is_text);
    ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtBin);
    ctx.emitter.jcc_label(Condition::ne, done);
    ctx.emitter.bind_label(is_text);
    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.jcc_label(Condition::e, done);
    // T41：删除批 101b 的 <0x10000 低地址守卫（按 ECL 只按 dt 判定）。
    ctx.emitter.push_r32(Reg::eax);
    emit_extern_call(ctx, epk_aware_free_symbol(ctx));
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
    ctx.emitter.bind_label(done);
}

void emit_all_to_scalar(Context& ctx, ValueType target) {
    // 入参：EAX=lo、EDX=hi、ECX=dt。分派依据 ECL p12 OBJ（§4.2）。
    // 每个分支都以 `cmp ecx,<dt>; jne 下一个` 串行判断；未知/不兼容 dt
    // 落到错误码 2。
    const LabelId done = ctx.emitter.create_label();
    const LabelId byte_ok = ctx.emitter.create_label();
    const LabelId short_ok = ctx.emitter.create_label();
    const LabelId int_ok = ctx.emitter.create_label();
    const LabelId long_ok = ctx.emitter.create_label();
    const LabelId float_ok = ctx.emitter.create_label();
    const LabelId double_ok = ctx.emitter.create_label();
    const LabelId date_ok = ctx.emitter.create_label();
    const LabelId bool_ok = ctx.emitter.create_label();

    // 文本/字节集等复合值没有数值语义：直接错误码 2。
    ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtByte);
    ctx.emitter.jcc_label(Condition::e, byte_ok);
    ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtShort);
    ctx.emitter.jcc_label(Condition::e, short_ok);
    ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtInt);
    ctx.emitter.jcc_label(Condition::e, int_ok);
    ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtInt64);
    ctx.emitter.jcc_label(Condition::e, long_ok);
    ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtFloat);
    ctx.emitter.jcc_label(Condition::e, float_ok);
    ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtDouble);
    ctx.emitter.jcc_label(Condition::e, double_ok);
    ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtDate);
    ctx.emitter.jcc_label(Condition::e, date_ok);
    ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtBool);
    ctx.emitter.jcc_label(Condition::e, bool_ok);
    // 未知 dt（含文本/字节集）：MReportError(2)，零值继续。
    emit_all_report_error(ctx, 2);
    switch (target) {
        case ValueType::Double:
            ctx.emitter.fldz();
            break;
        case ValueType::Long:
            ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
            ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
            break;
        default:
            ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
            break;
    }
    ctx.emitter.jmp_label(done);

    ctx.emitter.bind_label(byte_ok);
    ctx.emitter.and_r32_imm32(Reg::eax, 0xFFu);
    ctx.emitter.jmp_label(int_ok);
    ctx.emitter.bind_label(short_ok);
    ctx.emitter.movsx_r32_r16(Reg::eax, Reg16::ax);
    ctx.emitter.jmp_label(int_ok);
    ctx.emitter.bind_label(bool_ok);
    // 逻辑型：0/1 已在 EAX。
    ctx.emitter.bind_label(int_ok);
    if (target == ValueType::Double) {
        emit_int_to_double(ctx);
    } else if (target == ValueType::Float) {
        emit_int_to_float(ctx);
    } else if (target == ValueType::Long) {
        ctx.emitter.cdq();
    }
    ctx.emitter.jmp_label(done);

    ctx.emitter.bind_label(long_ok);
    if (target == ValueType::Long) {
        ctx.emitter.jmp_label(done);  // EDX:EAX 已是长整数
    } else if (target == ValueType::Double || target == ValueType::Float) {
        ctx.emitter.push_r32(Reg::edx);
        ctx.emitter.push_r32(Reg::eax);
        ctx.emitter.fild_mem64(mem(Reg::esp));
        ctx.emitter.add_r32_imm32(Reg::esp, 8);
        if (target == ValueType::Float) emit_double_to_float(ctx);
    } else {
        ctx.emitter.push_r32(Reg::edx);
        ctx.emitter.push_r32(Reg::eax);
        ctx.emitter.fild_mem64(mem(Reg::esp));
        ctx.emitter.add_r32_imm32(Reg::esp, 8);
        emit_double_to_int(ctx);
    }
    ctx.emitter.jmp_label(done);

    ctx.emitter.bind_label(float_ok);
    if (target == ValueType::Float) {
        ctx.emitter.jmp_label(done);
    } else if (target == ValueType::Double) {
        emit_float_to_double(ctx);  // EAX 仍是 4B float 位
    } else if (target == ValueType::Long) {
        emit_value_to_long(ctx, ValueType::Float);
    } else {
        emit_float_to_int(ctx);
    }
    ctx.emitter.jmp_label(done);

    ctx.emitter.bind_label(double_ok);
    ctx.emitter.bind_label(date_ok);
    ctx.emitter.push_r32(Reg::edx);
    ctx.emitter.push_r32(Reg::eax);
    ctx.emitter.fld_mem64(mem(Reg::esp));
    ctx.emitter.add_r32_imm32(Reg::esp, 8);  // ST0 = 双精度值
    if (target == ValueType::Double) {
        // 值已就位
    } else if (target == ValueType::Float) {
        emit_double_to_float(ctx);
    } else if (target == ValueType::Long) {
        emit_value_to_long(ctx, ValueType::Double);
    } else {
        emit_double_to_int(ctx);
    }
    ctx.emitter.bind_label(done);
    ctx.expr_all_valid = false;
}

// 批 68：把实参表达式装箱成 12B MDATA。ECL 可用行为（batch65 §4.1/§4.2）：
// 具体类型实参必须先装箱再压 12B（ECL 1.2.5.7 不装箱是缺陷，不复刻）。
common::Status emit_box_all_argument(Context& ctx, ast::ExprId id) {
    if (auto status = emit_expr(ctx, id, 0); !status.ok()) return status;
    // 表达式本身已是 ALL 值：三寄存器 {lo,hi,dt} 原样转发（T41：按 ECL，
    // 不做 sanitize；hi/dt 就是读取来源的残留）。
    if (ctx.expr_all_valid) {
        return {};
    }
    auto code = expression_type_code(ctx, id, 0);
    const std::uint32_t raw_code =
        code.ok() ? (code.value() & ~0x20000000u) : 0;
    const ValueType type = type_of(ctx, id);
    // 聚合/支持库对象：ECL 的 MDATA 语义未取证（batch65 §5）。既有实现
    // 把 4B 值直接传给 `通用型` 形参（被调方按 12B 读，hi/dt 为栈残留）。
    // 为不打断既有模块代码（edge 的 ALL 形参接收类对象），这里保持兼容：
    // lo=EAX（对象块/结构块/变体块指针、组件 obj），hi=0，dt=0（未知），
    // 仍不使用 emit_all_to_scalar。真正的语义待取得 ECL OBJ 后补齐。
    const bool aggregate = [&] {
        if (type == ValueType::Variant || type == ValueType::Object ||
            type == ValueType::Struct) {
            return true;
        }
        if (!code.ok()) return false;
        return ctx.data_layout.find_struct(code.value()) != nullptr ||
               ctx.data_layout.find_class(code.value()) != nullptr ||
               support_object_kind(ctx, code.value()) !=
                   SupportObjectKind::None;
    }();
    if (aggregate) {
        ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
        ctx.emitter.xor_r32_r32(Reg::ecx, Reg::ecx);
        return {};
    }
    switch (type) {
        case ValueType::Double: {
            // 双精度/日期：值在 ST0（OLE 双精度位模式）。
            ctx.emitter.sub_r32_imm32(Reg::esp, 8);
            ctx.emitter.fstp_mem64(mem(Reg::esp));
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));
            ctx.emitter.add_r32_imm32(Reg::esp, 8);
            const std::uint32_t dt =
                (raw_code == kDtDate) ? kDtDate : kDtDouble;
            ctx.emitter.mov_r32_imm32(Reg::ecx, dt);
            return {};
        }
        case ValueType::Statement:
            // B103：语句型是内部 8B 句柄（emit_expr 后 EDX:EAX，与语句型
            // 形参同构）；装箱为普通 `通用型` 的 12B MDATA，dt 用条件语句型
            // 类型码 0x80000008（ECL 显示名“条件语句型”，b83 §0）。ECL
            // 1.2.5.7 调用方只压 8B 而被调方 `ret 4`，hi/dt 为栈残留——
            // 这是 ECL 自身的帧失配，不复刻。
            ctx.emitter.mov_r32_imm32(Reg::ecx, kDtStatement);
            return {};
        case ValueType::Long:
            // EDX:EAX 已是 64 位值。
            ctx.emitter.mov_r32_imm32(Reg::ecx, kDtInt64);
            return {};
        case ValueType::Float:
            ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
            ctx.emitter.mov_r32_imm32(Reg::ecx, kDtFloat);
            return {};
        case ValueType::Text:
            ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
            ctx.emitter.mov_r32_imm32(Reg::ecx, kDtText);
            return {};
        case ValueType::Binary:
            ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
            ctx.emitter.mov_r32_imm32(Reg::ecx, kDtBin);
            return {};
        default: {
            // Int/Bool/Byte/Short/子程序指针等 4B 值：高半清零，dt 按静态
            // 类型码区分（R14-2：窄整数/逻辑/子程序指针写入真实类型码）。
            ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
            std::uint32_t dt = code.ok() ? all_dt_for_type_code(code.value())
                                         : kDtInt;
            if (dt == 0 || dt == kDtAll) dt = kDtInt;
            ctx.emitter.mov_r32_imm32(Reg::ecx, dt);
            return {};
        }
    }
}

// W20c4：释放 eax 中的字节集块（块首指针；_krnl_MFree 内部跳过 NULL）。
// 只能用于 Owned 堆块：Const 在 econst 保护区（MFree 会跳过），Borrowed 借用。
void emit_bin_free_eax(Context& ctx) {
    ctx.emitter.push_r32(Reg::eax);
    emit_extern_call(ctx, epk_aware_free_symbol(ctx));
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
}

// 求“释放当前槽的堆块（若 owned 非 0）”。不修改槽指针。
// W20c3b：数组参数经隐藏实参读写调用方的 owned 标志（调用方未提供时退回
// 本次调用私有标志）。调用方的定长栈块/静态块 owned=0，首次扩容不释放；
// 被调方分配新堆块后把 owned 写回 1，后续扩容/清除才释放堆块。
common::Status emit_release_owned(Context& ctx, const ArrayRef& array) {
    if (array.is_member) {
        // 成员数组的块恒归容器所有：只释放块本身（元素指针可能已被
        // 调用方整块转移到新块，不能逐元素释放），并清零槽。
        return emit_member_array_free_block(ctx, array, false);
    }
    const LabelId skip = ctx.emitter.create_label();
    emit_array_owned_load(ctx, array, Reg::eax);
    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.jcc_label(Condition::e, skip);
    emit_array_block(ctx, array, Reg::eax);
    ctx.emitter.push_r32(Reg::eax);
    emit_heap_call(ctx, "_krnl_MFree");
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
    emit_array_owned_set(ctx, array, 0);
    ctx.emitter.bind_label(skip);
    return {};
}

// 重定义数组(array, 保留?, 维长...)。
common::Status emit_redefine_array(Context& ctx, const ast::Range& args) {
    if (args.count < 1 ||
        args.begin + args.count >
            ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: 重定义数组 requires an array argument");
    }
    auto found = array_command_ref(
        ctx, ctx.program.arena.expr_children[args.begin]);
    if (!found.ok()) return found.status();
    const ArrayRef array = found.value();
    const std::uint32_t element_size = array.element_size;

    const std::uint32_t dim_count =
        args.count >= 3 ? args.count - 2 : 0;
    if (dim_count == 0) {
        // 未给维长：等价于清空数组。
        if (array.is_member) {
            // 成员数组：元素区整体丢弃，槽重置为 econst 空数组头（与
            // 清除数组一致；不能留 NULL，见 emit_array_reset_empty 注释）。
            if (auto status = emit_member_array_free_block(ctx, array, true);
                !status.ok()) {
                return status;
            }
            emit_array_reset_empty(ctx, array);
        } else {
            if (auto status = emit_release_owned_with_elements(ctx, array);
                !status.ok()) {
                return status;
            }
            emit_array_reset_empty(ctx, array);
        }
        return {};
    }

    // 运行时栈布局（从栈顶向上）：dim0..dimN-1、keep、ebx、esi、edi。
    // keep 为真时复制 min(旧元素数, 新元素数) 个元素。
    if (args.count >= 2) {
        const ast::ExprId keep_id =
            ctx.program.arena.expr_children[args.begin + 1];
        if (auto status = emit_expr(ctx, keep_id, 0); !status.ok()) {
            return status;
        }
        emit_value_to_int(ctx, type_of(ctx, keep_id));
        ctx.emitter.push_r32(Reg::eax);
    } else {
        ctx.emitter.push_imm8(0);
    }
    for (std::uint32_t i = dim_count; i-- > 0;) {
        if (auto status = emit_expr(
                ctx, ctx.program.arena.expr_children[args.begin + 2 + i],
                0);
            !status.ok()) {
            return status;
        }
        emit_value_to_int(
            ctx,
            type_of(ctx,
                    ctx.program.arena.expr_children[args.begin + 2 + i]));
        ctx.emitter.push_r32(Reg::eax);
    }
    ctx.emitter.push_r32(Reg::ebx);
    ctx.emitter.push_r32(Reg::esi);
    ctx.emitter.push_r32(Reg::edi);

    const auto dim_mem = [](std::uint32_t i) {
        return mem(Reg::esp, static_cast<std::int32_t>(12 + 4 * i));
    };
    const auto keep_mem = [dim_count]() {
        return mem(Reg::esp, static_cast<std::int32_t>(12 + 4 * dim_count));
    };

    // 新元素总数 = dim0 * ...（任一维 <= 0 视为 0 元素）。
    const LabelId count_done = ctx.emitter.create_label();
    const LabelId count_loop = ctx.emitter.create_label();
    ctx.emitter.mov_r32_imm32(Reg::ecx, 1);
    ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.bind_label(count_loop);
    ctx.emitter.cmp_r32_imm32(Reg::eax, dim_count);
    ctx.emitter.jcc_label(Condition::ae, count_done);
    ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, Reg::eax, 4, 12));
    ctx.emitter.test_r32_r32(Reg::edx, Reg::edx);
    const LabelId count_zero = ctx.emitter.create_label();
    ctx.emitter.jcc_label(Condition::le, count_zero);
    ctx.emitter.imul_r32_r32(Reg::ecx, Reg::edx);
    ctx.emitter.inc_r32(Reg::eax);
    ctx.emitter.jmp_label(count_loop);
    ctx.emitter.bind_label(count_zero);
    ctx.emitter.xor_r32_r32(Reg::ecx, Reg::ecx);
    ctx.emitter.bind_label(count_done);

    ctx.emitter.mov_r32_r32(Reg::edi, Reg::ecx);  // 新元素总数
    // 新块大小 = 4 + 4*dim_count + 元素数*元素宽，4B 对齐。
    ctx.emitter.mov_r32_r32(Reg::eax, Reg::edi);
    ctx.emitter.imul_r32_r32_imm32(Reg::eax, Reg::eax, element_size);
    ctx.emitter.add_r32_imm32(Reg::eax, 4 + 4 * dim_count);
    ctx.emitter.add_r32_imm32(Reg::eax, 3);
    ctx.emitter.and_r32_imm32(Reg::eax, 0xFFFFFFFCu);
    ctx.emitter.push_r32(Reg::eax);
    emit_heap_call(ctx, "_krnl_MMalloc");
    ctx.emitter.pop_r32(Reg::ecx);  // 新块字节数（4B 对齐）
    ctx.emitter.mov_r32_r32(Reg::ebx, Reg::eax);  // 新块

    // 清零整块：MMalloc 不保证清零，ECL 对重定义后新增元素给 0
    // （实测 `重定义数组(bd, 真, 6)` 第 5 项为 0）；保留元素随后覆盖。
    {
        const LabelId zero_loop = ctx.emitter.create_label();
        const LabelId zero_done = ctx.emitter.create_label();
        ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
        ctx.emitter.bind_label(zero_loop);
        ctx.emitter.cmp_r32_r32(Reg::edx, Reg::ecx);
        ctx.emitter.jcc_label(Condition::ae, zero_done);
        ctx.emitter.mov_mem_imm32(mem(Reg::ebx, Reg::edx, 1, 0), 0);
        ctx.emitter.add_r32_imm32(Reg::edx, 4);
        ctx.emitter.jmp_label(zero_loop);
        ctx.emitter.bind_label(zero_done);
    }

    // 写块头。
    ctx.emitter.mov_mem_imm32(mem(Reg::ebx), dim_count);
    for (std::uint32_t i = 0; i < dim_count; ++i) {
        ctx.emitter.mov_r32_mem(Reg::eax, dim_mem(i));
        ctx.emitter.mov_mem_r32(
            mem(Reg::ebx, static_cast<std::int32_t>(4 + 4 * i)), Reg::eax);
    }

    // 保留旧数据：copyCount = min(newTotal, oldTotal)。
    const LabelId no_copy = ctx.emitter.create_label();
    const LabelId old_count_done = ctx.emitter.create_label();
    const LabelId old_count_loop = ctx.emitter.create_label();
    const LabelId copy_loop = ctx.emitter.create_label();
    const LabelId copy_done = ctx.emitter.create_label();
    ctx.emitter.mov_r32_mem(Reg::eax, keep_mem());
    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.jcc_label(Condition::e, no_copy);
    emit_array_block(ctx, array, Reg::esi);  // 旧块
    ctx.emitter.test_r32_r32(Reg::esi, Reg::esi);
    ctx.emitter.jcc_label(Condition::e, no_copy);
    ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esi));  // 旧维数
    ctx.emitter.mov_r32_imm32(Reg::ecx, 1);
    ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.bind_label(old_count_loop);
    ctx.emitter.cmp_r32_r32(Reg::eax, Reg::edx);
    ctx.emitter.jcc_label(Condition::ae, old_count_done);
    ctx.emitter.imul_r32_mem(
        Reg::ecx, mem(Reg::esi, Reg::eax, 4, 4));
    ctx.emitter.inc_r32(Reg::eax);
    ctx.emitter.jmp_label(old_count_loop);
    ctx.emitter.bind_label(old_count_done);
    // ecx = 旧元素数，edi = 新元素数；复制个数 = min(旧, 新)。
    // 阶段 2c 修复：原实现取反（实际复制 max），扩容时读旧块之外、
    // 缩容时写新块之外（窄元素缩容尤甚）。
    const LabelId copy_count_use_new = ctx.emitter.create_label();
    const LabelId copy_count_done = ctx.emitter.create_label();
    ctx.emitter.cmp_r32_r32(Reg::edi, Reg::ecx);
    ctx.emitter.jcc_label(Condition::be, copy_count_use_new);  // 新 <= 旧
    ctx.emitter.jmp_label(copy_count_done);  // 新 > 旧：保留 ecx（旧）
    ctx.emitter.bind_label(copy_count_use_new);
    ctx.emitter.mov_r32_r32(Reg::ecx, Reg::edi);
    ctx.emitter.bind_label(copy_count_done);
    ctx.emitter.mov_r32_r32(Reg::edi, Reg::ecx);
    ctx.emitter.imul_r32_r32_imm32(Reg::edi, Reg::edi, element_size);
    ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esi));  // 旧维数
    ctx.emitter.lea_r32_mem(Reg::esi, mem(Reg::esi, Reg::edx, 4, 4));
    ctx.emitter.lea_r32_mem(
        Reg::eax, mem(Reg::ebx, static_cast<std::int32_t>(4 + 4 * dim_count)));
    ctx.emitter.mov_r32_r32(Reg::ecx, Reg::edi);
    ctx.emitter.bind_label(copy_loop);
    ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
    ctx.emitter.jcc_label(Condition::e, copy_done);
    ctx.emitter.movzx_r32_m8(Reg::edx, mem(Reg::esi));
    ctx.emitter.mov_m8_r8(mem(Reg::eax), Reg8::dl);
    ctx.emitter.inc_r32(Reg::esi);
    ctx.emitter.inc_r32(Reg::eax);
    ctx.emitter.dec_r32(Reg::ecx);
    ctx.emitter.jmp_label(copy_loop);
    ctx.emitter.bind_label(copy_done);
    ctx.emitter.bind_label(no_copy);

    // 元素所有权（ECL §3.4/§3.5）：保留的元素指针已浅拷贝进新块（所有权
    // 转移）；keep=真 时逐元素释放被截断的尾部，keep=假 时释放全部旧元素。
    // 旧块本身随后由 emit_release_owned 按 owned 释放（econst/栈块不释放）。
    if (array.element_type == ValueType::Text ||
        array.element_type == ValueType::Binary ||
        array.element_type == ValueType::Variant ||
        array.element_type == ValueType::Object ||
        array.element_is_struct || array.element_is_class) {
        // edx = keep ? min(旧元素数, 新元素数) : 0
        const LabelId keep_ready = ctx.emitter.create_label();
        ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
        ctx.emitter.mov_r32_mem(Reg::eax, keep_mem());
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, keep_ready);
        // 旧元素数 -> edi（旧块为空时为 0）。
        emit_array_block(ctx, array, Reg::esi);
        ctx.emitter.xor_r32_r32(Reg::edi, Reg::edi);
        ctx.emitter.test_r32_r32(Reg::esi, Reg::esi);
        ctx.emitter.jcc_label(Condition::e, keep_ready);
        {
            const LabelId old_done = ctx.emitter.create_label();
            const LabelId old_loop = ctx.emitter.create_label();
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esi));  // nDims
            ctx.emitter.mov_r32_imm32(Reg::edi, 1);
            ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
            ctx.emitter.bind_label(old_loop);
            ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
            ctx.emitter.jcc_label(Condition::ae, old_done);
            ctx.emitter.imul_r32_mem(
                Reg::edi, mem(Reg::esi, Reg::eax, 4, 4));
            ctx.emitter.inc_r32(Reg::eax);
            ctx.emitter.jmp_label(old_loop);
            ctx.emitter.bind_label(old_done);
        }
        // 新元素数 -> eax（新块头各维乘积）。
        {
            const LabelId new_done = ctx.emitter.create_label();
            const LabelId new_loop = ctx.emitter.create_label();
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::ebx));  // nDims
            ctx.emitter.mov_r32_imm32(Reg::eax, 1);
            ctx.emitter.xor_r32_r32(Reg::esi, Reg::esi);
            ctx.emitter.bind_label(new_loop);
            ctx.emitter.cmp_r32_r32(Reg::esi, Reg::ecx);
            ctx.emitter.jcc_label(Condition::ae, new_done);
            ctx.emitter.imul_r32_mem(
                Reg::eax, mem(Reg::ebx, Reg::esi, 4, 4));
            ctx.emitter.inc_r32(Reg::esi);
            ctx.emitter.jmp_label(new_loop);
            ctx.emitter.bind_label(new_done);
        }
        ctx.emitter.mov_r32_r32(Reg::edx, Reg::edi);
        ctx.emitter.cmp_r32_r32(Reg::edx, Reg::eax);
        ctx.emitter.jcc_label(Condition::be, keep_ready);  // 旧 <= 新（已是最小）
        ctx.emitter.mov_r32_r32(Reg::edx, Reg::eax);
        ctx.emitter.bind_label(keep_ready);
        // edx = 保留数（新增元素起始下标）。成员数组的路径计算会改写 edx，
        // 这里保存/恢复，避免新增槽起始下标丢失。
        ctx.emitter.push_r32(Reg::edx);
        emit_array_block(ctx, array, Reg::esi);  // 旧块（重新取，免被上面改写）
        ctx.emitter.pop_r32(Reg::edx);
        if (array.element_is_struct || array.element_is_class) {
            if (array.element_struct == nullptr && array.element_class == nullptr) {
                return common::Status::failure(
                    "codegen: 结构/类元素数组缺少元素布局");
            }
            // 先析构被截断的旧元素，再为新增元素分配独立块并构造。
            ctx.emitter.push_r32(Reg::edx);
            if (auto status = emit_destroy_indirect_array_elements_from(
                    ctx, array.element_struct, array.element_class,
                    Reg::esi, Reg::edx);
                !status.ok()) {
                return status;
            }
            ctx.emitter.pop_r32(Reg::edx);
            if (auto status = emit_construct_indirect_array_elements_from(
                    ctx, array.element_struct, array.element_class,
                    Reg::ebx, Reg::edx);
                !status.ok()) {
                return status;
            }
        } else if (array.element_type == ValueType::Variant) {
            // 先逐元素析构被截断的旧尾部，再为新增槽各分配一个独立 16B
            // VARIANT 块（ECL pA2_redefine OBJ：保留元素指针转移，新槽
            // MMalloc(16)+清零+vt=3，不能留 NULL）。
            ctx.emitter.push_r32(Reg::edx);
            emit_variant_array_elements_from(ctx, Reg::esi, Reg::edx);
            ctx.emitter.pop_r32(Reg::edx);
            emit_variant_init_array_elements_from(ctx, Reg::ebx, Reg::edx);
        } else if (array.element_type == ValueType::Object) {
            // 本批（§2）：保留的元素块原样转移进新块；被截断的旧元素走
            // ObjClear+MFree；新增槽各自分配独立 8B 清零块（ECL
            // objarr_redim/objarr_keep OBJ）。edx = 保留数 = 起始下标。
            ctx.emitter.push_r32(Reg::edx);
            emit_object_array_elements_from(ctx, Reg::esi, Reg::edx);
            ctx.emitter.pop_r32(Reg::edx);
            emit_object_init_array_elements_from(ctx, Reg::ebx, Reg::edx);
        } else {
            // R15-1：曾传给 DLL 的文本数组元素走安全释放（重定义不再对
            // DLL 静态指针 HeapFree → 不再 c0000374/rc=127）。
            emit_free_array_elements_from(
                ctx, Reg::esi, Reg::edx,
                dll_text_array_needs_safe_free(ctx, array));
        }
    }

    // 释放旧块（仅当 owned 非 0），再写回新块。
    if (auto status = emit_release_owned(ctx, array); !status.ok()) {
        return status;
    }
    emit_array_store_block(ctx, array, Reg::ebx);
    emit_array_owned_set(ctx, array, 1);

    ctx.emitter.pop_r32(Reg::edi);
    ctx.emitter.pop_r32(Reg::esi);
    ctx.emitter.pop_r32(Reg::ebx);
    ctx.emitter.add_r32_imm32(Reg::esp, 4 * (dim_count + 1));
    return {};
}

// 定义在成员调用小节；组件源表达式（取标记组件等）在此前向使用。
void emit_operand_as_double(Context& ctx, ast::ExprId id,
                            ValueType type) {
    emit_expr(ctx, id, 0);
    if (ctx.expr_all_valid) {
        // C9-5：通用型操作数按 dt 分派到双精度（ECL p12 OBJ）。
        emit_all_to_scalar(ctx, ValueType::Double);
        ctx.emitter.sub_r32_imm32(Reg::esp, 8);
        ctx.emitter.fstp_mem64(mem(Reg::esp));
        return;
    }
    ctx.emitter.sub_r32_imm32(Reg::esp, 8);
    if (type == ValueType::Double) {
        ctx.emitter.fstp_mem64(mem(Reg::esp));
    } else if (type == ValueType::Float) {
        // Float 在 eax 是 IEEE float 位：按 fld_mem32 读，fild 会把位当整数。
        ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);
        ctx.emitter.fld_mem32(mem(Reg::esp));
        ctx.emitter.fstp_mem64(mem(Reg::esp));
    } else if (type == ValueType::Long) {
        // 长整数 EDX:EAX 先落 8B 槽，再 fild QWORD → double。
        ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);
        ctx.emitter.mov_mem_r32(mem(Reg::esp, 4), Reg::edx);
        ctx.emitter.fild_mem64(mem(Reg::esp));
        ctx.emitter.fstp_mem64(mem(Reg::esp));
    } else {
        ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);
        ctx.emitter.fild_mem32(mem(Reg::esp));
        ctx.emitter.fstp_mem64(mem(Reg::esp));
    }
}

void emit_int_binary_top(Context& ctx, std::uint16_t op) {
    switch (op) {
        case kOpAdd:
            ctx.emitter.pop_r32(Reg::ecx);
            ctx.emitter.add_r32_r32(Reg::eax, Reg::ecx);
            break;
        case kOpSub:
            ctx.emitter.mov_r32_r32(Reg::ecx, Reg::eax);
            ctx.emitter.pop_r32(Reg::eax);
            ctx.emitter.sub_r32_r32(Reg::eax, Reg::ecx);
            break;
        case kOpMul:
            ctx.emitter.pop_r32(Reg::ecx);
            ctx.emitter.imul_r32_r32(Reg::eax, Reg::ecx);
            break;
        case kOpDiv:
        case kOpIntDiv:
            ctx.emitter.mov_r32_r32(Reg::ecx, Reg::eax);
            ctx.emitter.pop_r32(Reg::eax);
            ctx.emitter.cdq();
            ctx.emitter.idiv_r32(Reg::ecx);
            break;
        case kOpMod:
            ctx.emitter.mov_r32_r32(Reg::ecx, Reg::eax);
            ctx.emitter.pop_r32(Reg::eax);
            ctx.emitter.cdq();
            ctx.emitter.idiv_r32(Reg::ecx);
            ctx.emitter.mov_r32_r32(Reg::eax, Reg::edx);
            break;
        case kOpBitAnd:
            ctx.emitter.pop_r32(Reg::ecx);
            ctx.emitter.and_r32_r32(Reg::eax, Reg::ecx);
            break;
        case kOpBitOr:
            ctx.emitter.pop_r32(Reg::ecx);
            ctx.emitter.or_r32_r32(Reg::eax, Reg::ecx);
            break;
        case kOpBitXor:
            ctx.emitter.pop_r32(Reg::ecx);
            ctx.emitter.xor_r32_r32(Reg::eax, Reg::ecx);
            break;
        case kOpEq:
        case kOpNe:
        case kOpLt:
        case kOpGt:
        case kOpLe:
        case kOpGe:
        case kOpApprox:
            ctx.emitter.mov_r32_r32(Reg::ecx, Reg::eax);
            ctx.emitter.pop_r32(Reg::eax);
            ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
            emit_bool_from_condition(ctx, integer_condition(op));
            break;
        default:
            break;
    }
}

void emit_double_binary_top(Context& ctx, std::uint16_t op) {
    if (op >= kOpEq && op <= kOpApprox) {
        if (op != kOpApprox) {
            emit_double_compare_epsilon(ctx, op);
            return;
        }
        // 近似等于：语义保持不变（精确 double 比较）。
        ctx.emitter.fld_mem64(mem(Reg::esp, 8));
        ctx.emitter.fcomp_mem64(mem(Reg::esp));
        ctx.emitter.add_r32_imm32(Reg::esp, 16);
        ctx.emitter.fnstsw_ax();
        ctx.emitter.sahf();
        emit_bool_from_condition(ctx, double_condition(op));
        return;
    }
    if (op == kOpMod) {
        // FPREM 要求 st0=被除数、st1=除数；结果符号随被除数，即 C 的
        // fmod/`％` 语义。C2 置位表示商未完全约简，需循环直到完成。
        ctx.emitter.fld_mem64(mem(Reg::esp));     // 右操作数（除数）
        ctx.emitter.fld_mem64(mem(Reg::esp, 8));  // 左操作数（被除数）
        const LabelId reduce = ctx.emitter.create_label();
        ctx.emitter.bind_label(reduce);
        ctx.emitter.fprem();
        ctx.emitter.fnstsw_ax();
        ctx.emitter.test_r32_imm32(Reg::eax, 0x0400u);  // C2
        ctx.emitter.jcc_label(Condition::ne, reduce);
        ctx.emitter.fstp_st(1);  // 丢弃除数，st0 保留余数
        // 与算术分支一致：结果经 64 位内存舍入（ECL fmod 以 double 返回）。
        ctx.emitter.sub_r32_imm32(Reg::esp, 8);
        ctx.emitter.fstp_mem64(mem(Reg::esp));
        ctx.emitter.fld_mem64(mem(Reg::esp));
        ctx.emitter.add_r32_imm32(Reg::esp, 8);
        ctx.emitter.add_r32_imm32(Reg::esp, 16);
        return;
    }
    ctx.emitter.fld_mem64(mem(Reg::esp, 8));
    switch (op) {
        case kOpAdd: ctx.emitter.fadd_mem64(mem(Reg::esp)); break;
        case kOpSub: ctx.emitter.fsub_mem64(mem(Reg::esp)); break;
        case kOpMul: ctx.emitter.fmul_mem64(mem(Reg::esp)); break;
        case kOpDiv: ctx.emitter.fdiv_mem64(mem(Reg::esp)); break;
        default: break;
    }
    ctx.emitter.add_r32_imm32(Reg::esp, 16);
    // 批 3i：ECL 的每个 double 表达式临时值都落在 64 位内存槽（OBJ 里
    // `fstp QWORD`），而 x87 ST0 是 80 位。这里统一经 8B 内存往返一次，
    // 使 2^53–2^63 区间的 Long×/÷ 等结果与 ECL 逐位一致。
    ctx.emitter.sub_r32_imm32(Reg::esp, 8);
    ctx.emitter.fstp_mem64(mem(Reg::esp));
    ctx.emitter.fld_mem64(mem(Reg::esp));
    ctx.emitter.add_r32_imm32(Reg::esp, 8);
}

namespace {
// B101：数值字面量数组的元素值（`{1, 300}` → {1, 300}）。仅接受未打
// ByteSet 提示、元素全为 Literal（Int/Bool/Double）的数组字面量，与
// `is_plain_numeric_array_literal` 口径一致；空 `{}` 返回空序列。
bool numeric_array_literal_values(const Context& ctx, ast::ExprId id,
                                  std::vector<double>& out) {
    if (!is_plain_numeric_array_literal(ctx, id)) return false;
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) return false;
    out.clear();
    out.reserve(expr->kids.count);
    for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
        const ast::Expr* element = ast::expr_at(
            ctx.program,
            ctx.program.arena.expr_children[expr->kids.begin + i]);
        if (element == nullptr) return false;
        switch (static_cast<ast::LitKind>(element->lit_kind)) {
            case ast::LitKind::Int:
                out.push_back(static_cast<double>(
                    static_cast<std::int64_t>(element->value)));
                break;
            case ast::LitKind::Bool:
                out.push_back(element->value != 0 ? 1.0 : 0.0);
                break;
            case ast::LitKind::Double: {
                double number = 0.0;
                std::memcpy(&number, &element->value, sizeof(number));
                out.push_back(number);
                break;
            }
            default:
                return false;
        }
    }
    return true;
}
}  // namespace

common::Status emit_binary_op(Context& ctx, std::uint16_t op,
                              ast::ExprId left, ast::ExprId right) {
    // 组件引用 `=`/`≠`：ECL 按 8B {obj,unit} 逐 dword 比较，不能按标量
    // 推断（否则只比 4B obj，且组件字段/数组元素会被拒绝）。
    if (op == kOpEq || op == kOpNe) {
        auto left_component = component_ref_type_code(ctx, left);
        auto right_component = component_ref_type_code(ctx, right);
        if (left_component.ok() && right_component.ok()) {
            if (left_component.value() != right_component.value()) {
                return common::Status::failure(
                    "codegen: 组件引用相等比较的类型不一致（左 0x" +
                    tag_hex(left_component.value()) + "，右 0x" +
                    tag_hex(right_component.value()) + "）");
            }
            return emit_component_compare_expr(ctx, op, left, right);
        }
    }
    ValueType left_type = type_of(ctx, left);
    ValueType right_type = type_of(ctx, right);
    // B101：两个数值字面量数组的 `＝/≠` 按“长度相同且逐元素数值相等”
    // 比较（ECL 1.2.5.7 实测 b101-literal-array-probes §7：`{1}＝{1.5}` 假、
    // `{1}＝{1.0}` 真）。这里编译期折叠，避免退化为两个静态块指针比较
    // （同值恒假）。不能提升为字节集比较：`{1}＝{1.5}` 截断后为真，与
    // ECL 不符。
    if (op == kOpEq || op == kOpNe) {
        std::vector<double> left_values;
        std::vector<double> right_values;
        if (numeric_array_literal_values(ctx, left, left_values) &&
            numeric_array_literal_values(ctx, right, right_values)) {
            bool equal = left_values.size() == right_values.size();
            for (std::size_t i = 0; equal && i < left_values.size(); ++i) {
                equal = left_values[i] == right_values[i];
            }
            if (op == kOpNe) equal = !equal;
            ctx.emitter.mov_r32_imm32(Reg::eax, equal ? 1u : 0u);
            return {};
        }
    }
    // B100-R8 Q5/项2：`{1}＋{2}` 等整数字面量数组锚点按字节集常量拼接
    // 发射（字面量节点自身推断是 Int，需要在这里按 `＋` 规则提升）。
    if (op == kOpAdd && literal_array_add_is_byteset(ctx, left, right)) {
        left_type = ValueType::Binary;
        right_type = ValueType::Binary;
    }
    // C90-1a：语句型（不透明 8B）。比较走完整 64 位（hi 优先），不复刻
    // ECL 1.2.5.7 只 test EAX 的缺陷；其它运算符在 infer_binary_type 已
    // 拒绝，这里再兜底，避免任何路径把它按 4B 整数/double 发射。
    if (left_type == ValueType::Statement ||
        right_type == ValueType::Statement) {
        if (op >= kOpEq && op <= kOpApprox) {
            if (left_type != right_type) {
                return common::Status::failure(
                    "codegen: 语句型只能与语句型比较（左=" +
                    std::string(value_type_label(left_type)) + "，右=" +
                    std::string(value_type_label(right_type)) + "）");
            }
            emit_long_compare(ctx, op, left, right);
            return {};
        }
        if (op == kOpAdd || op == kOpSub || op == kOpMul || op == kOpDiv) {
            return common::Status::failure(
                "codegen: 错误(10072): 只能将数值、文本、字节集相加。"
                "（语句型不参与算术运算）");
        }
        return common::Status::failure(
            "codegen: 语句型（条件语句型）不支持该运算符 " +
            std::to_string(op) + "（ECL 1.2.5.7 语义不可依赖，不复刻）");
    }
    // 字节集上下文里的 `{1,2}` 字面量与 `选择(cond,{..},{..})` 按字节集
    // 类型参与（见 is_byteset_context_value）。只在另一侧已是 Binary 时
    // 提升，避免把普通数值数组误判为字节集。
    if (right_type == ValueType::Binary &&
        is_byteset_context_value(ctx, left)) {
        left_type = ValueType::Binary;
    }
    if (left_type == ValueType::Binary &&
        is_byteset_context_value(ctx, right)) {
        right_type = ValueType::Binary;
    }
    // C10-3：通用型操作数在字节集上下文按字节集块指针处理；运行期在
    // emit_binary_operand 里校验 ECX==0x80000005。
    if (right_type == ValueType::Binary && left_type != ValueType::Binary &&
        expr_is_all_type(ctx, left)) {
        left_type = ValueType::Binary;
    }
    if (left_type == ValueType::Binary && right_type != ValueType::Binary &&
        expr_is_all_type(ctx, right)) {
        right_type = ValueType::Binary;
    }
    // 通用型操作数在文本上下文按文本指针处理（见 expr_is_all_type）。
    if (left_type == ValueType::Text && right_type != ValueType::Text &&
        right_type != ValueType::Binary && expr_is_all_type(ctx, right)) {
        right_type = ValueType::Text;
    }
    if (right_type == ValueType::Text && left_type != ValueType::Text &&
        left_type != ValueType::Binary && expr_is_all_type(ctx, left)) {
        left_type = ValueType::Text;
    }
    if (left_type == ValueType::Text || right_type == ValueType::Text) {
        if (op == kOpAdd && left_type == ValueType::Text &&
            right_type == ValueType::Text) {
            return emit_text_concat(ctx, left, right);
        }
        // W30：文本比较。ECL 对 <,>,=,≠,≤,≥ 按无符号字节序比较；
        // 近似等于（44）为“右串是左串的首部前缀”。两侧都必须是文本，
        // 文本/数值混合比较仍走下面的明确未实现诊断（避免把整数当指针）。
        if (op >= kOpEq && op <= kOpApprox &&
            left_type == ValueType::Text &&
            right_type == ValueType::Text) {
            return emit_text_compare(ctx, op, left, right);
        }
        return common::Status::failure(
            "codegen not implemented for text operator " +
            std::to_string(op) + " (left=" +
            value_type_label(left_type) + ", right=" +
            value_type_label(right_type) + ")");
    }
    if (left_type == ValueType::Binary || right_type == ValueType::Binary) {
        if (left_type == ValueType::Binary &&
            right_type == ValueType::Binary) {
            if (op == kOpAdd) {
                return emit_bin_concat_expr(ctx, left, right);
            }
            if (op >= kOpEq && op <= kOpApprox) {
                return emit_bin_compare_expr(ctx, op, left, right);
            }
        }
        return common::Status::failure(
            "codegen not implemented for byteset operator " +
            std::to_string(op));
    }
    // 小数型参与比较/算术时先按 double 拓宽（ECL 实测语义）。
    const bool any_fp = left_type == ValueType::Double ||
                        right_type == ValueType::Double ||
                        left_type == ValueType::Float ||
                        right_type == ValueType::Float;
    const bool any_long = left_type == ValueType::Long ||
                          right_type == ValueType::Long;
    // 批 3d：纯整数上下文里的 Long 比较/位运算按 64 位发射；批 67 起
    // ＋ － × ÷ 无论 Int/Long/混合一律提升为 double（ECL 1.2.5.7，
    // batch62 §2.3）。
    if (any_long && !any_fp) {
        if (op >= kOpEq && op <= kOpApprox) {
            emit_long_compare(ctx, op, left, right);
            return {};
        }
        if (op == kOpBitAnd || op == kOpBitOr || op == kOpBitXor) {
            emit_long_bit(ctx, op, left, right);
            return {};
        }
        if (op == kOpIntDiv) {
            // `＼`：krnln 命令 17（_krnln_fnIDiv），结果 Double。
            return emit_krnln_double_binary(ctx, "_krnln_fnIDiv", 17, left,
                                            right);
        }
        if (op == kOpMod) {
            // `％`：krnln 命令 18（_krnln_fnMod → __CIfmod），结果 Double。
            return emit_krnln_double_binary(ctx, "_krnln_fnMod", 18, left,
                                            right);
        }
        emit_double_binary(ctx, op, left, right, left_type, right_type);
        return {};
    }

    if (op == kOpAnd || op == kOpOr) {
        return emit_logical(ctx, op, left, right, left_type, right_type);
    }
    if (op >= kOpEq && op <= kOpApprox) {
        if (any_fp) {
            emit_double_binary(ctx, op, left, right, left_type, right_type);
        } else {
            emit_int_binary(ctx, op, left, right);
        }
        return {};
    }
    if (op == kOpBitAnd || op == kOpBitOr || op == kOpBitXor) {
        // 位运算：任意数值操作数先向零截断成 32 位整数（ECL 实测语义）。
        emit_expr(ctx, left, 0);
        emit_value_to_int(ctx, left_type);
        ctx.emitter.push_r32(Reg::eax);
        emit_expr(ctx, right, 0);
        emit_value_to_int(ctx, right_type);
        emit_int_binary_top(ctx, op);
        return {};
    }
    if (op == kOpIntDiv) {
        // Int/混合操作数同样走 ECL 的命令 17（结果为截断后的 double）。
        return emit_krnln_double_binary(ctx, "_krnln_fnIDiv", 17, left,
                                        right);
    }
    if (op == kOpMod) {
        // Int/Long/浮点 `％` 统一走命令 18（ECL 的 __CIfmod），结果为
        // double；赋给整数左值时由 emit_store_lvalue 向零截断。
        return emit_krnln_double_binary(ctx, "_krnln_fnMod", 18, left, right);
    }
    // 批 67：＋ － × ÷ 恒为 double（两个 Int 操作数也一样，ECL OBJ
    // `fild/fadd`）。比较/位运算/＼/％ 已在上方返回。
    if (op == kOpAdd || op == kOpSub || op == kOpMul || op == kOpDiv) {
        emit_double_binary(ctx, op, left, right, left_type, right_type);
        return {};
    }
    emit_int_binary(ctx, op, left, right);
    return {};
}

common::Status emit_unary_op(Context& ctx, std::uint16_t op,
                             ast::ExprId operand) {
    if (auto status = emit_expr(ctx, operand, 0); !status.ok()) {
        return status;
    }
    // C9-5：通用型操作数先按 dt 分派（一元负/逻辑非都在整数域求值）。
    if (op == kOpNeg) {
        // 批 67：一元负结果恒为 Double（ECL p_negvar：Int `fild DWORD`、
        // Long `fild QWORD`，然后 `fchs`；batch62 §2.5）。通用型操作数按
        // 运行期 dt 分派到 double。
        if (ctx.expr_all_valid) {
            emit_all_to_scalar(ctx, ValueType::Double);
            ctx.emitter.fchs();
            return {};
        }
        const ValueType operand_type = type_of(ctx, operand);
        if (operand_type == ValueType::Double) {
            ctx.emitter.fchs();
        } else if (operand_type == ValueType::Text ||
                   operand_type == ValueType::Binary ||
                   operand_type == ValueType::Struct ||
                   operand_type == ValueType::Variant ||
                   operand_type == ValueType::Object) {
            // 非数值操作数保持旧行为（类型推断也保留原类型）。
            ctx.emitter.neg_r32(Reg::eax);
        } else {
            // Int/Bool/Long/Float：先转 double 再变号。
            emit_value_to_double(ctx, operand_type);
            ctx.emitter.fchs();
        }
        return {};
    }
    if (op == kOpNot) {
        // C9-5：通用型操作数按运行期 dt 分派到整数域。
        if (ctx.expr_all_valid) emit_all_to_scalar(ctx, ValueType::Int);
        emit_normalize_bool(ctx, type_of(ctx, operand));
        ctx.emitter.xor_r32_imm32(Reg::eax, 1);
        return {};
    }
    return common::Status::failure(
        "codegen: unsupported unary operator " + std::to_string(op));
}

// ---------- W18：文本字面量 / 文本连接 / 库调用 ----------

// 把 UTF-8 文本登记为 econst 常量并发射 `mov eax,<符号>`。
// 返回 eax = GBK NUL 结尾串指针；所有权 Const。
common::Status emit_gbk_text_constant(Context& ctx, std::string_view utf8) {
    auto gbk = common::utf8_to_gbk(utf8);
    if (!gbk.ok()) {
        return common::Status::failure(
            "codegen: text literal is not valid UTF-8");
    }
    TextConstant constant;
    constant.symbol = "__ecxx_txt_" + symbol_scope_id(ctx) + "_" +
                      std::to_string(ctx.text_constants.size());
    constant.bytes.assign(gbk.value().begin(), gbk.value().end());
    constant.bytes.push_back(0);
    const std::size_t start = ctx.emitter.size();
    ctx.emitter.mov_r32_imm32(Reg::eax, 0);
    // 先驻留符号（池内复制）再移动 constant，省掉一份临时 std::string。
    ctx.fixups.push_back(
        ctx.fixup(static_cast<std::uint32_t>(start + 1), constant.symbol,
                  kRelDir32));
    ctx.text_constants.push_back(std::move(constant));
    return {};
}

// 空文本 econst 指针（GBK 1 字节 NUL）；同一方法内复用同一符号。
common::Status emit_empty_text_pointer(Context& ctx) {
    if (ctx.empty_text_symbol.empty()) {
        TextConstant constant;
        constant.symbol = "__ecxx_txt_" + symbol_scope_id(ctx) + "_empty";
        constant.bytes.assign(1, 0);
        ctx.empty_text_symbol = constant.symbol;
        ctx.text_constants.push_back(std::move(constant));
    }
    const std::size_t start = ctx.emitter.size();
    ctx.emitter.mov_r32_imm32(Reg::eax, 0);
    ctx.fixups.push_back(ctx.fixup(
        static_cast<std::uint32_t>(start + 1), ctx.empty_text_symbol,
        kRelDir32));
    return {};
}

// 空字节集 econst 指针（8B 块头 {ref=1, size=0}）；同一方法内复用同一符号。
// ECL 实测（structvar3/classvar3 ecl.dis）：文本→字节集转换对空文本返回
// NULL 时，ECL 用 econst 空字节集块替代；库实参（写到文件等）直接解引用
// 块头取 size，NULL 会访问违例。
common::Status emit_empty_bin_pointer(Context& ctx) {
    if (ctx.empty_array_symbol.empty()) {
        StaticBlock block;
        block.symbol = "__ecxx_bin_empty_array_m" + symbol_scope_id(ctx);
        // R17-6：与数组空块共享同一符号，尺寸统一为 12B（[ref=1][size=0]
        // + 一个 0 槽）。前 8B 仍是合法空字节集头，多出的 4B 只作
        // 空数组元素槽，避免数组空块指向 8B 块尾后越界。
        block.bytes.assign(12, 0);
        block.bytes[0] = 1;  // 字节集块头 ref=1（空块）
        ctx.empty_array_symbol = block.symbol;
        ctx.static_blocks.push_back(std::move(block));
    }
    const std::size_t start = ctx.emitter.size();
    ctx.emitter.mov_r32_imm32(Reg::eax, 0);
    ctx.fixups.push_back(ctx.fixup(
        static_cast<std::uint32_t>(start + 1), ctx.empty_array_symbol,
        kRelDir32));
    return {};
}

common::Status emit_text_literal(Context& ctx, const ast::Expr& expr) {
    return emit_gbk_text_constant(
        ctx, ast::string_at(ctx.program, expr.text));
}

// 数组字面量的文本元素：Text / 文本常量 / Empty。
common::Status emit_text_element_pointer(Context& ctx,
                                         const ast::Expr& expr) {
    // txt 的 `#常量` 是 RefExpr/Constant；`.e` 为 Literal/Const。统一按
    // 常量声明类型走文本标量路径。
    if (expr.kind == ast::ExprKind::RefExpr) {
        const ast::Ref* ref = ast::ref_at(ctx.program, expr.ref);
        if (ref == nullptr || ref->kind != ast::RefKind::Constant) {
            return common::Status::failure(
                "codegen: text array literal element is not a constant");
        }
        const ast::ConstDecl* decl =
            find_const_decl(ctx.program, ref->tag);
        if (decl == nullptr ||
            (decl->kind != ast::LitKind::Text &&
             decl->kind != ast::LitKind::Empty)) {
            return common::Status::failure(
                "codegen: text array literal constant is not text");
        }
        if (decl->kind == ast::LitKind::Empty) {
            ctx.emitter.mov_r32_imm32(Reg::eax, 0);
            return {};
        }
        return emit_gbk_text_constant(
            ctx, ast::string_at(ctx.program, decl->text));
    }
    if (expr.kind != ast::ExprKind::Literal) {
        return common::Status::failure(
            "codegen: text array literal element is not a literal");
    }
    const auto kind = static_cast<ast::LitKind>(expr.lit_kind);
    switch (kind) {
        case ast::LitKind::Text:
            return emit_text_literal(ctx, expr);
        case ast::LitKind::Empty:
            ctx.emitter.mov_r32_imm32(Reg::eax, 0);
            return {};
        case ast::LitKind::Const: {
            const ast::Ref* ref = ast::ref_at(ctx.program, expr.ref);
            const ast::ConstDecl* decl =
                ref != nullptr ? find_const_decl(ctx.program, ref->tag)
                               : nullptr;
            if (decl == nullptr || decl->kind != ast::LitKind::Text) {
                return common::Status::failure(
                    "codegen: text array literal constant is not text");
            }
            return emit_gbk_text_constant(
                ctx, ast::string_at(ctx.program, decl->text));
        }
        default:
            return common::Status::failure(
                "codegen not implemented for text array literal element " +
                std::string(ast::lit_kind_name(kind)));
    }
}

// W35a：文本连接 helper。签名 `void* __cdecl concat(a, b, flags)`；
// flags bit0/bit1 表示 a/b 是本次调用的临时 owned 串，复制完成后由
// helper 释放（借用变量/常量传 0，绝不释放）。返回值为新堆串，所有权
// 转移给调用方。
void emit_text_concat_helper(Context& ctx) {
    X86Emitter& e = ctx.emitter;
    e.bind_label(ctx.text_helper);
    e.push_r32(Reg::ebp);
    e.mov_r32_r32(Reg::ebp, Reg::esp);
    e.push_r32(Reg::esi);
    e.push_r32(Reg::edi);
    e.push_r32(Reg::ebx);

    // ecx = strlen(a)
    const LabelId done_a = e.create_label();
    const LabelId loop_a = e.create_label();
    e.xor_r32_r32(Reg::ecx, Reg::ecx);
    e.mov_r32_mem(Reg::ebx, mem(Reg::ebp, 8));
    e.test_r32_r32(Reg::ebx, Reg::ebx);
    e.jcc_label(Condition::e, done_a);
    e.bind_label(loop_a);
    e.movzx_r32_m8(Reg::eax, mem(Reg::ebx));
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, done_a);
    e.inc_r32(Reg::ebx);
    e.inc_r32(Reg::ecx);
    e.jmp_label(loop_a);
    e.bind_label(done_a);

    // edx = strlen(b)
    const LabelId done_b = e.create_label();
    const LabelId loop_b = e.create_label();
    e.xor_r32_r32(Reg::edx, Reg::edx);
    e.mov_r32_mem(Reg::ebx, mem(Reg::ebp, 12));
    e.test_r32_r32(Reg::ebx, Reg::ebx);
    e.jcc_label(Condition::e, done_b);
    e.bind_label(loop_b);
    e.movzx_r32_m8(Reg::eax, mem(Reg::ebx));
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, done_b);
    e.inc_r32(Reg::ebx);
    e.inc_r32(Reg::edx);
    e.jmp_label(loop_b);
    e.bind_label(done_b);

    // dst = MMalloc(len(a) + len(b) + 1)
    e.mov_r32_r32(Reg::eax, Reg::ecx);
    e.add_r32_r32(Reg::eax, Reg::edx);
    e.inc_r32(Reg::eax);
    e.push_r32(Reg::eax);
    emit_call_symbol(ctx, "_krnl_MMalloc");
    e.add_r32_imm32(Reg::esp, 4);
    e.mov_r32_r32(Reg::edi, Reg::eax);
    e.mov_r32_r32(Reg::ebx, Reg::edi);

    // 拷贝 a（NULL 视为空串）。
    const LabelId after_a = e.create_label();
    const LabelId copy_a = e.create_label();
    e.mov_r32_mem(Reg::esi, mem(Reg::ebp, 8));
    e.test_r32_r32(Reg::esi, Reg::esi);
    e.jcc_label(Condition::e, after_a);
    e.bind_label(copy_a);
    e.movzx_r32_m8(Reg::eax, mem(Reg::esi));
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, after_a);
    e.mov_m8_r8(mem(Reg::ebx), Reg8::al);
    e.inc_r32(Reg::esi);
    e.inc_r32(Reg::ebx);
    e.jmp_label(copy_a);
    e.bind_label(after_a);

    // 拷贝 b。
    const LabelId done = e.create_label();
    const LabelId copy_b = e.create_label();
    e.mov_r32_mem(Reg::esi, mem(Reg::ebp, 12));
    e.test_r32_r32(Reg::esi, Reg::esi);
    e.jcc_label(Condition::e, done);
    e.bind_label(copy_b);
    e.movzx_r32_m8(Reg::eax, mem(Reg::esi));
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, done);
    e.mov_m8_r8(mem(Reg::ebx), Reg8::al);
    e.inc_r32(Reg::esi);
    e.inc_r32(Reg::ebx);
    e.jmp_label(copy_b);
    e.bind_label(done);
    e.mov_m8_imm8(mem(Reg::ebx), 0);

    // flags bit0 → 释放 a；bit1 → 释放 b。结果指针保存在 edi（callee-saved）。
    const LabelId skip_a = e.create_label();
    const LabelId skip_b = e.create_label();
    e.mov_r32_mem(Reg::eax, mem(Reg::ebp, 16));
    e.and_r32_imm32(Reg::eax, 1);
    e.jcc_label(Condition::e, skip_a);
    e.mov_r32_mem(Reg::eax, mem(Reg::ebp, 8));
    e.push_r32(Reg::eax);
    emit_extern_call(ctx, "_krnl_MFree");
    e.add_r32_imm32(Reg::esp, 4);
    e.bind_label(skip_a);
    e.mov_r32_mem(Reg::eax, mem(Reg::ebp, 16));
    e.and_r32_imm32(Reg::eax, 2);
    e.jcc_label(Condition::e, skip_b);
    e.mov_r32_mem(Reg::eax, mem(Reg::ebp, 12));
    e.push_r32(Reg::eax);
    emit_extern_call(ctx, "_krnl_MFree");
    e.add_r32_imm32(Reg::esp, 4);
    e.bind_label(skip_b);

    e.mov_r32_r32(Reg::eax, Reg::edi);
    e.pop_r32(Reg::ebx);
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebp);
    e.ret();
}

// W35a：文本深拷贝 helper。签名 `char* __cdecl textcopy(const char* src)`；
// src 为 0 返回 0，否则 _krnl_MMalloc(len+1) 并复制含 NUL。返回堆串，
// 所有权归调用方。
void emit_text_copy_helper(Context& ctx) {
    X86Emitter& e = ctx.emitter;
    e.bind_label(ctx.text_copy_helper);
    e.push_r32(Reg::ebp);
    e.mov_r32_r32(Reg::ebp, Reg::esp);
    e.push_r32(Reg::esi);
    e.push_r32(Reg::edi);
    e.push_r32(Reg::ebx);

    const LabelId zero = e.create_label();
    const LabelId scan = e.create_label();
    const LabelId have_len = e.create_label();
    const LabelId copy = e.create_label();
    const LabelId copied = e.create_label();
    const LabelId done = e.create_label();

    e.mov_r32_mem(Reg::esi, mem(Reg::ebp, 8));
    e.test_r32_r32(Reg::esi, Reg::esi);
    e.jcc_label(Condition::e, zero);
    // ebx = strlen(src)
    e.xor_r32_r32(Reg::ebx, Reg::ebx);
    e.bind_label(scan);
    e.movzx_r32_m8(Reg::eax, mem(Reg::esi, Reg::ebx, 1, 0));
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, have_len);
    e.inc_r32(Reg::ebx);
    e.jmp_label(scan);
    e.bind_label(have_len);
    e.mov_r32_r32(Reg::eax, Reg::ebx);
    e.inc_r32(Reg::eax);
    e.push_r32(Reg::eax);
    emit_extern_call(ctx, "_krnl_MMalloc");
    e.add_r32_imm32(Reg::esp, 4);
    e.mov_r32_r32(Reg::edi, Reg::eax);
    e.xor_r32_r32(Reg::ecx, Reg::ecx);
    e.bind_label(copy);
    e.cmp_r32_r32(Reg::ecx, Reg::ebx);
    e.jcc_label(Condition::ae, copied);
    e.movzx_r32_m8(Reg::eax, mem(Reg::esi, Reg::ecx, 1, 0));
    e.mov_m8_r8(mem(Reg::edi, Reg::ecx, 1, 0), Reg8::al);
    e.inc_r32(Reg::ecx);
    e.jmp_label(copy);
    e.bind_label(copied);
    e.mov_m8_imm8(mem(Reg::edi, Reg::ebx, 1, 0), 0);
    e.mov_r32_r32(Reg::eax, Reg::edi);
    e.jmp_label(done);
    e.bind_label(zero);
    e.xor_r32_r32(Reg::eax, Reg::eax);
    e.bind_label(done);
    e.pop_r32(Reg::ebx);
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebp);
    e.ret();
}

// W20c4：字节集深拷贝 helper。签名 `void* __cdecl copy(void* src)`；
// src 为 0 返回 0；否则 _krnl_MMalloc(8+size)，写 ref=1/size，复制数据。
// 只负责产生新堆块；源块/目标旧块的释放由调用点按所有权决定。
void emit_bin_copy_helper(Context& ctx) {
    X86Emitter& e = ctx.emitter;
    e.bind_label(ctx.bin_copy_helper);
    e.push_r32(Reg::ebp);
    e.mov_r32_r32(Reg::ebp, Reg::esp);
    e.push_r32(Reg::esi);
    e.push_r32(Reg::edi);
    e.push_r32(Reg::ebx);

    const LabelId zero = e.create_label();
    const LabelId done = e.create_label();
    const LabelId copy = e.create_label();
    const LabelId copied = e.create_label();

    e.mov_r32_mem(Reg::eax, mem(Reg::ebp, 8));
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, zero);
    e.mov_r32_mem(Reg::ebx, mem(Reg::eax, 4));  // size
    e.lea_r32_mem(Reg::esi, mem(Reg::eax, kBinHeaderSize));
    e.mov_r32_r32(Reg::eax, Reg::ebx);
    e.add_r32_imm32(Reg::eax, kBinHeaderSize);
    e.push_r32(Reg::eax);
    emit_heap_call(ctx, "_krnl_MMalloc");
    e.add_r32_imm32(Reg::esp, 4);
    e.mov_r32_r32(Reg::edx, Reg::eax);  // 块首
    e.lea_r32_mem(Reg::edi, mem(Reg::edx, kBinHeaderSize));
    e.mov_mem_imm32(mem(Reg::edx, 0), 1);
    e.mov_mem_r32(mem(Reg::edx, 4), Reg::ebx);
    e.xor_r32_r32(Reg::ecx, Reg::ecx);
    e.bind_label(copy);
    e.cmp_r32_r32(Reg::ecx, Reg::ebx);
    e.jcc_label(Condition::ae, copied);
    e.movzx_r32_m8(Reg::eax, mem(Reg::esi, Reg::ecx, 1, 0));
    e.mov_m8_r8(mem(Reg::edi, Reg::ecx, 1, 0), Reg8::al);
    e.inc_r32(Reg::ecx);
    e.jmp_label(copy);
    e.bind_label(copied);
    e.mov_r32_r32(Reg::eax, Reg::edx);
    e.jmp_label(done);
    e.bind_label(zero);
    e.xor_r32_r32(Reg::eax, Reg::eax);
    e.bind_label(done);
    e.pop_r32(Reg::ebx);
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebp);
    e.ret();
}

void ensure_text_helper(Context& ctx) {
    if (!ctx.text_helper_needed) {
        ctx.text_helper_needed = true;
        ctx.text_helper = ctx.emitter.create_label();
    }
}

void emit_text_deep_copy_eax(Context& ctx) {
    ensure_text_copy_helper(ctx);
    ctx.emitter.push_r32(Reg::eax);
    ctx.emitter.call_label(ctx.text_copy_helper);
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
}

// W20c4：按需附上字节集深拷贝 helper。
void ensure_bin_copy_helper(Context& ctx) {
    if (!ctx.bin_copy_needed) {
        ctx.bin_copy_needed = true;
        ctx.bin_copy_helper = ctx.emitter.create_label();
    }
}

// 深拷贝 eax 中的字节集块（NULL 原样返回，结果在 eax 且为新堆块）。
void emit_bin_deep_copy_eax(Context& ctx) {
    ensure_bin_copy_helper(ctx);
    ctx.emitter.push_r32(Reg::eax);
    ctx.emitter.call_label(ctx.bin_copy_helper);
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
}

// ---------- 内联字节集运算符（ECL 实测） ----------
// `字节集 + 字节集` = 内容拼接，结果为新堆块；`= ≠ < > ≤ ≥` 按块长度与
// 无符号字节序比较内容。两者都是 krnln `相加`(19)/`等于`(38) 等 reserved
// 内联伪命令在字节集类型上的语义，库表无实现（fn==NULL）。

void ensure_bin_concat_helper(Context& ctx) {
    if (!ctx.bin_concat_needed) {
        ctx.bin_concat_needed = true;
        ctx.bin_concat_helper = ctx.emitter.create_label();
    }
}

void emit_bin_concat_helper(Context& ctx) {
    X86Emitter& e = ctx.emitter;
    e.bind_label(ctx.bin_concat_helper);
    e.push_r32(Reg::ebp);
    e.mov_r32_r32(Reg::ebp, Reg::esp);
    e.push_r32(Reg::esi);
    e.push_r32(Reg::edi);
    e.push_r32(Reg::ebx);
    e.sub_r32_imm32(Reg::esp, 8);  // [ebp-4]=lenA, [ebp-8]=lenB

    const LabelId a_done = e.create_label();
    const LabelId b_done = e.create_label();
    const LabelId copy_a = e.create_label();
    const LabelId copy_b = e.create_label();
    const LabelId copy_a_loop = e.create_label();
    const LabelId copy_b_loop = e.create_label();
    const LabelId done = e.create_label();

    e.mov_mem_imm32(mem(Reg::ebp, -4), 0);
    e.mov_mem_imm32(mem(Reg::ebp, -8), 0);
    e.mov_r32_mem(Reg::esi, mem(Reg::ebp, 8));  // a
    e.test_r32_r32(Reg::esi, Reg::esi);
    e.jcc_label(Condition::e, a_done);
    e.mov_r32_mem(Reg::eax, mem(Reg::esi, 4));
    e.mov_mem_r32(mem(Reg::ebp, -4), Reg::eax);
    e.add_r32_imm32(Reg::esi, kBinHeaderSize);
    e.bind_label(a_done);
    e.mov_r32_mem(Reg::edi, mem(Reg::ebp, 12));  // b
    e.test_r32_r32(Reg::edi, Reg::edi);
    e.jcc_label(Condition::e, b_done);
    e.mov_r32_mem(Reg::eax, mem(Reg::edi, 4));
    e.mov_mem_r32(mem(Reg::ebp, -8), Reg::eax);
    e.add_r32_imm32(Reg::edi, kBinHeaderSize);
    e.bind_label(b_done);

    e.mov_r32_mem(Reg::edx, mem(Reg::ebp, -4));
    e.add_r32_mem(Reg::edx, mem(Reg::ebp, -8));  // total
    e.push_r32(Reg::edx);
    e.mov_r32_r32(Reg::eax, Reg::edx);
    e.add_r32_imm32(Reg::eax, kBinHeaderSize);
    e.push_r32(Reg::eax);
    emit_heap_call(ctx, "_krnl_MMalloc");
    e.add_r32_imm32(Reg::esp, 4);
    e.pop_r32(Reg::edx);  // total
    e.mov_r32_r32(Reg::ebx, Reg::eax);  // 块首
    e.mov_mem_imm32(mem(Reg::ebx, 0), 1);
    e.mov_mem_r32(mem(Reg::ebx, 4), Reg::edx);
    e.lea_r32_mem(Reg::edx, mem(Reg::ebx, kBinHeaderSize));  // dst

    e.mov_r32_mem(Reg::ecx, mem(Reg::ebp, -4));
    e.test_r32_r32(Reg::ecx, Reg::ecx);
    e.jcc_label(Condition::e, copy_b);
    e.bind_label(copy_a_loop);
    e.movzx_r32_m8(Reg::eax, mem(Reg::esi));
    e.mov_m8_r8(mem(Reg::edx), Reg8::al);
    e.inc_r32(Reg::esi);
    e.inc_r32(Reg::edx);
    e.dec_r32(Reg::ecx);
    e.jcc_label(Condition::ne, copy_a_loop);
    e.bind_label(copy_a);
    e.bind_label(copy_b);
    e.mov_r32_mem(Reg::ecx, mem(Reg::ebp, -8));
    e.test_r32_r32(Reg::ecx, Reg::ecx);
    e.jcc_label(Condition::e, done);
    e.bind_label(copy_b_loop);
    e.movzx_r32_m8(Reg::eax, mem(Reg::edi));
    e.mov_m8_r8(mem(Reg::edx), Reg8::al);
    e.inc_r32(Reg::edi);
    e.inc_r32(Reg::edx);
    e.dec_r32(Reg::ecx);
    e.jcc_label(Condition::ne, copy_b_loop);
    e.bind_label(done);
    e.mov_r32_r32(Reg::eax, Reg::ebx);
    e.add_r32_imm32(Reg::esp, 8);
    e.pop_r32(Reg::ebx);
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebp);
    e.ret();
}

// `int __cdecl cmp(void* a, void* b)`：先比长度前缀，再按无符号字节比；
// 返回 -1/0/1。NULL 视为空块。
void emit_bin_cmp_helper(Context& ctx) {
    X86Emitter& e = ctx.emitter;
    e.bind_label(ctx.bin_cmp_helper);
    e.push_r32(Reg::ebp);
    e.mov_r32_r32(Reg::ebp, Reg::esp);
    e.push_r32(Reg::esi);
    e.push_r32(Reg::edi);
    e.sub_r32_imm32(Reg::esp, 8);  // [ebp-4]=lenA, [ebp-8]=lenB

    const LabelId a_null = e.create_label();
    const LabelId a_done = e.create_label();
    const LabelId b_null = e.create_label();
    const LabelId b_done = e.create_label();
    const LabelId loop = e.create_label();
    const LabelId after_loop = e.create_label();
    const LabelId diff = e.create_label();
    const LabelId less = e.create_label();
    const LabelId greater = e.create_label();
    const LabelId done = e.create_label();

    e.mov_r32_mem(Reg::esi, mem(Reg::ebp, 8));
    e.test_r32_r32(Reg::esi, Reg::esi);
    e.jcc_label(Condition::e, a_null);
    e.mov_r32_mem(Reg::eax, mem(Reg::esi, 4));
    e.mov_mem_r32(mem(Reg::ebp, -4), Reg::eax);
    e.add_r32_imm32(Reg::esi, kBinHeaderSize);
    e.jmp_label(a_done);
    e.bind_label(a_null);
    e.mov_mem_imm32(mem(Reg::ebp, -4), 0);
    e.xor_r32_r32(Reg::esi, Reg::esi);
    e.bind_label(a_done);
    e.mov_r32_mem(Reg::edi, mem(Reg::ebp, 12));
    e.test_r32_r32(Reg::edi, Reg::edi);
    e.jcc_label(Condition::e, b_null);
    e.mov_r32_mem(Reg::eax, mem(Reg::edi, 4));
    e.mov_mem_r32(mem(Reg::ebp, -8), Reg::eax);
    e.add_r32_imm32(Reg::edi, kBinHeaderSize);
    e.jmp_label(b_done);
    e.bind_label(b_null);
    e.mov_mem_imm32(mem(Reg::ebp, -8), 0);
    e.xor_r32_r32(Reg::edi, Reg::edi);
    e.bind_label(b_done);

    e.xor_r32_r32(Reg::ecx, Reg::ecx);  // i
    e.bind_label(loop);
    e.cmp_r32_mem(Reg::ecx, mem(Reg::ebp, -4));
    e.jcc_label(Condition::ae, after_loop);
    e.cmp_r32_mem(Reg::ecx, mem(Reg::ebp, -8));
    e.jcc_label(Condition::ae, after_loop);
    e.movzx_r32_m8(Reg::eax, mem(Reg::esi, Reg::ecx, 1, 0));
    e.movzx_r32_m8(Reg::edx, mem(Reg::edi, Reg::ecx, 1, 0));
    e.cmp_r32_r32(Reg::eax, Reg::edx);
    e.jcc_label(Condition::ne, diff);
    e.inc_r32(Reg::ecx);
    e.jmp_label(loop);

    e.bind_label(after_loop);
    e.mov_r32_mem(Reg::eax, mem(Reg::ebp, -4));
    e.cmp_r32_mem(Reg::eax, mem(Reg::ebp, -8));
    e.jcc_label(Condition::b, less);
    e.jcc_label(Condition::a, greater);
    e.xor_r32_r32(Reg::eax, Reg::eax);
    e.jmp_label(done);

    e.bind_label(diff);
    e.jcc_label(Condition::b, less);  // eax < edx（无符号）
    e.bind_label(greater);
    e.mov_r32_imm32(Reg::eax, 1u);
    e.jmp_label(done);
    e.bind_label(less);
    e.mov_r32_imm32(Reg::eax, 0xFFFFFFFFu);
    e.bind_label(done);
    e.add_r32_imm32(Reg::esp, 8);
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebp);
    e.ret();
}

// 字节集二元运算的实参：普通表达式走 emit_expr；未打 ByteSet 提示的
// 数值字面量 `{1,2}` 与 `选择(cond,{..},{..})` 在字节集上下文里按字节集
// 块发射（复用 emit_byteset_context_value）。
common::Status emit_binary_operand(Context& ctx, ast::ExprId id) {
    if (is_byteset_context_value(ctx, id)) {
        return emit_byteset_context_value(ctx, id, 0);
    }
    if (auto status = emit_expr(ctx, id, 0); !status.ok()) return status;
    // C10-3：通用型操作数在字节集消费点校验 ECX==0x80000005（错误码 5），
    // 合法时按块指针参与拼接/比较并按所有权释放。
    if (ctx.expr_all_valid) emit_all_as_byteset(ctx);
    return {};
}

void emit_text_cmp_helper(Context& ctx) {
    X86Emitter& e = ctx.emitter;
    const LabelId a_null = e.create_label();
    const LabelId b_null = e.create_label();
    const LabelId loop = e.create_label();
    const LabelId diff = e.create_label();
    const LabelId less = e.create_label();
    const LabelId equal = e.create_label();
    const LabelId done = e.create_label();
    e.bind_label(ctx.text_cmp_helper);
    e.push_r32(Reg::ebp);
    e.mov_r32_r32(Reg::ebp, Reg::esp);
    e.push_r32(Reg::esi);
    e.push_r32(Reg::edi);
    e.mov_r32_mem(Reg::esi, mem(Reg::ebp, 8));   // a
    e.mov_r32_mem(Reg::edi, mem(Reg::ebp, 12));  // b
    e.test_r32_r32(Reg::esi, Reg::esi);
    e.jcc_label(Condition::e, a_null);
    e.test_r32_r32(Reg::edi, Reg::edi);
    e.jcc_label(Condition::e, b_null);
    e.bind_label(loop);
    e.movzx_r32_m8(Reg::eax, mem(Reg::esi));
    e.movzx_r32_m8(Reg::edx, mem(Reg::edi));
    e.cmp_r32_r32(Reg::eax, Reg::edx);
    e.jcc_label(Condition::ne, diff);
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, equal);
    e.inc_r32(Reg::esi);
    e.inc_r32(Reg::edi);
    e.jmp_label(loop);
    e.bind_label(diff);
    e.jcc_label(Condition::b, less);  // 无符号：a < b
    e.mov_r32_imm32(Reg::eax, 1u);
    e.jmp_label(done);
    e.bind_label(less);
    e.mov_r32_imm32(Reg::eax, 0xFFFFFFFFu);
    e.jmp_label(done);
    e.bind_label(a_null);
    e.test_r32_r32(Reg::edi, Reg::edi);
    e.jcc_label(Condition::e, equal);  // 两边都 NULL
    // ECL：NULL 文本等同空串。b 指向 1B NUL 常量（空字面量）时两者相等，
    // 否则 NULL（空串）小于任何非空串。
    e.movzx_r32_m8(Reg::eax, mem(Reg::edi));
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, equal);
    e.mov_r32_imm32(Reg::eax, 0xFFFFFFFFu);
    e.jmp_label(done);
    e.bind_label(b_null);
    // 对称：a 非 NULL，若其首字节为 NUL（空串）则与 NULL 相等，否则更大。
    e.movzx_r32_m8(Reg::eax, mem(Reg::esi));
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, equal);
    e.mov_r32_imm32(Reg::eax, 1u);
    e.jmp_label(done);
    e.bind_label(equal);
    e.xor_r32_r32(Reg::eax, Reg::eax);
    e.bind_label(done);
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebp);
    e.ret();
}

// `int __cdecl prefix(const char* text, const char* prefix)`：
//   返回 1 当且仅当 prefix 是 text 的首部（含空串/NULL）；
//   ECL 实测 `≈`：`"abc" ≈ "ab"` 真、`"ab" ≈ "abc"` 假。
//   ECL 把 NULL 文本等同空串：NULL 与非空前缀比较为假、与 NULL/空前缀
//   比较为真。
void emit_text_prefix_helper(Context& ctx) {
    X86Emitter& e = ctx.emitter;
    const LabelId loop = e.create_label();
    const LabelId yes = e.create_label();
    const LabelId no = e.create_label();
    const LabelId done = e.create_label();
    e.bind_label(ctx.text_prefix_helper);
    e.push_r32(Reg::ebp);
    e.mov_r32_r32(Reg::ebp, Reg::esp);
    e.push_r32(Reg::esi);
    e.push_r32(Reg::edi);
    e.mov_r32_mem(Reg::esi, mem(Reg::ebp, 8));   // text
    e.mov_r32_mem(Reg::edi, mem(Reg::ebp, 12));  // prefix
    e.bind_label(loop);
    e.test_r32_r32(Reg::edi, Reg::edi);
    e.jcc_label(Condition::e, yes);  // NULL 前缀 = 空前缀
    e.movzx_r32_m8(Reg::eax, mem(Reg::edi));
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, yes);  // 空前缀
    // 前缀非空；text 为 NULL/空串时不可能以它开头。
    e.test_r32_r32(Reg::esi, Reg::esi);
    e.jcc_label(Condition::e, no);  // text NULL，按空串处理
    e.movzx_r32_m8(Reg::edx, mem(Reg::esi));
    e.cmp_r32_r32(Reg::eax, Reg::edx);
    e.jcc_label(Condition::ne, no);
    e.inc_r32(Reg::esi);
    e.inc_r32(Reg::edi);
    e.jmp_label(loop);
    e.bind_label(yes);
    e.mov_r32_imm32(Reg::eax, 1u);
    e.jmp_label(done);
    e.bind_label(no);
    e.xor_r32_r32(Reg::eax, Reg::eax);
    e.bind_label(done);
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebp);
    e.ret();
}

}  // namespace detail
}  // namespace ecxx::codegen
