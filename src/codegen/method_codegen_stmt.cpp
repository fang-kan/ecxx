#include "codegen/method_codegen_internal.h"

#include "model/module_public.h"

namespace ecxx::codegen {
namespace detail {
namespace {
// ECL 1.2.5.7 对 `选择`/`多项选择` 各分支类型不一致的编译期诊断。
inline constexpr const char* kChooseBranchTypeMismatch =
    "错误(10084): “选择”和“多项选择”命令的各备选参数数据类型必须相同或"
    "可以互相转换";
common::Status emit_xchg_var(Context& ctx, const ast::Range& args);
common::Status emit_force_xchg_var(Context& ctx, const ast::Range& args);
common::Status emit_find_file_expr(Context& ctx, const ast::Expr& expr);
common::Status emit_struct_root_address(Context& ctx, ast::ExprId id,
                                        Reg target, std::uint32_t depth);
// `多项选择` 结构/类整体赋值的分支选择 helper：按 1 基运行期索引惰性选出
// 分支的块/对象指针（分支为 RefExpr/Member/Index，借用所有权）。
bool is_choose_call(const Context& ctx, const ast::Expr* expr);
common::Result<const StructLayout*> choose_struct_layout(
    Context& ctx, const ast::Expr& call);
// `选择(cond, s1, s2)` 的结构结果：两分支必须解析到同一结构布局；选中
// 分支是借用源，结构整体赋值走 clone-new 深拷贝。ECL 模块预编译体实测
// （接单 `__ecmod0_m_0444974A`：`结构字段 = 选择(是否为空(x), y, x)`）。
bool is_select_call(const Context& ctx, const ast::Expr* expr);
common::Result<const StructLayout*> select_struct_layout(
    Context& ctx, const ast::Expr& call);
common::Status emit_struct_select_address(Context& ctx,
                                          const ast::Expr& call);
common::Result<const ClassLayout*> choose_class_layout(
    Context& ctx, const ast::Expr& call, const ClassLayout& target);
common::Status emit_choose_branch_address(Context& ctx,
                                          const ast::Expr& call,
                                          Reg target);
common::Status emit_struct_choose_address(Context& ctx,
                                          const ast::Expr& call);
common::Status emit_class_choose_address(Context& ctx,
                                         const ast::Expr& call);
common::Status emit_struct_assign(Context& ctx, ast::ExprId target_id,
                                  ast::ExprId value_id);
common::Status emit_condition(Context& ctx, const ast::Range& cond);
common::Status emit_expr_as_int(Context& ctx, ast::ExprId id);
void emit_load_lvalue_int(Context& ctx, const LValue& target);
void emit_store_eax_as_int(Context& ctx, const LValue& target);
common::Status emit_statements(Context& ctx, ast::Range range,
                               std::uint32_t depth);
common::Status emit_if(Context& ctx, const ast::Stmt& stmt, bool if_true);
common::Status emit_judge(Context& ctx, const ast::Stmt& stmt);
common::Status emit_loop_statement(Context& ctx, ast::StmtId id,
                                   const ast::Stmt& stmt);
common::Status emit_assign_array_element(Context& ctx,
                                         const ast::Expr& target,
                                         ast::ExprId value_id);
common::Status emit_byteset_assign(Context& ctx, ast::ExprId target_id,
                                   ast::ExprId value_id);
common::Status emit_assign_byteset_element(Context& ctx,
                                           const ast::Expr& target,
                                           ast::ExprId value_id);
common::Status emit_class_clone_to(Context& ctx,
                                   const ClassLayout& source_class,
                                   Reg temp_reg, Reg source_reg);
common::Status emit_class_runtime_destroy_ptr(Context& ctx,
                                              const ClassLayout& static_cls,
                                              Reg ptr_reg);
common::Status emit_class_assign_indirect(
    Context& ctx, ast::ExprId target_id, ast::ExprId value_id,
    const ClassLayout& target_class, const ClassLayout& source_class);
common::Status emit_class_assign(Context& ctx, ast::ExprId target_id,
                                 ast::ExprId value_id);
common::Status emit_store_text_eax(Context& ctx, ast::ExprId target_id);
common::Status emit_store_bin_eax(Context& ctx, ast::ExprId target_id,
                                  bool protect_source, bool free_old);
common::Status emit_unit_result_assign(Context& ctx, ast::ExprId target_id,
                                       const ast::Expr& call,
                                       std::uint32_t type_code);
common::Status emit_object_ref_assign(Context& ctx, ast::ExprId target_id,
                                      const ObjectRefInfo& object);
common::Status emit_component_assign(Context& ctx, ast::ExprId target_id,
                                     ast::ExprId value_id,
                                     std::uint32_t type_code);
common::Status emit_assign(Context& ctx, const ast::Stmt& stmt);
common::Status emit_assign_chain(Context& ctx, const ast::Stmt& stmt);
common::Status emit_return(Context& ctx, const ast::Stmt& stmt);
common::Status emit_statement(Context& ctx, ast::StmtId id,
                              std::uint32_t depth);
namespace {

struct SwapOperand {
    ValueType type = ValueType::Int;
    std::uint32_t type_code = 0;
    std::uint32_t width = 4;
    bool is_index = false;
    // 数组变量/成员（非下标元素）。ECL 的 交换变量 按数组值交换，
    // 不要求两侧形状（定长/动态）相同。
    bool is_array = false;
    ArrayRef array;
    ast::ExprId id = 0;
    LValue lvalue;
    bool is_class = false;
    bool is_component = false;
    // B100-T9：数值算术临时表达式（`i＋1` 等）。ECL 把它求值到帧内
    // 8B 双精度槽后把槽地址当作变量参与交换；写回随临时槽丢弃。
    bool is_temp = false;
    std::int32_t temp_off = 0;  // 相对本次交换临时区起点的字节偏移
};

// B104-T12：只有“标量组件槽”有 ECL OBJ 反汇编证据：局部组件变量在栈帧
// 中是 8B `{obj@+0, unit@+4}`，`强制交换变量` 展开为两组 DWORD 原样互换，
// 无库调用、无 AddRef/Release/释放（docs/reference/b104-component-swap-abi.md
// §3/§4）。组件数组元素（is_index）、组件数组变量（is_array）、结构/类内
// 组件字段与 `窗口1.控件` 成员（is_member/is_class_member）、`参考 组件`
// 形参（4B 调用方地址槽）均无 ECL 证据，继续走原拒绝判据。
bool is_scalar_component_slot(const SwapOperand& operand) {
    return operand.is_component && !operand.is_index && !operand.is_array &&
           !operand.is_temp && !operand.lvalue.is_member &&
           !operand.lvalue.is_class_member &&
           !operand.lvalue.slot.is_component_ref_param &&
           operand.lvalue.size == 8;
}

common::Result<SwapOperand> resolve_swap_operand(Context& ctx,
                                                 ast::ExprId id) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) {
        return common::Status::failure(
            "codegen: 交换变量 参数不是有效表达式");
    }
    SwapOperand operand;
    operand.id = id;
    if (expr->kind == ast::ExprKind::Index) {
        auto array = array_ref_for_index(ctx, *expr);
        if (!array.ok()) return array.status();
        operand.is_index = true;
        operand.type = array.value().element_type;
        operand.type_code = array.value().element_type_code;
        operand.is_class = array.value().element_is_class;
        operand.is_component = array.value().element_is_component;
        // B101：ECL 数组元素按**存储槽**宽度交换，不看元素声明宽度：
        // 字节/短整数元素的槽仍是 4B（会覆盖相邻元素，ECL 实测
        // `9,0,0,0,1` / `9,0,3,4,1`），长整数/双精度/日期元素是 8B，
        // 结构/类元素是 4B 指针槽。见 docs/reference/b101-swap-probes.md §4。
        const std::uint32_t element_size = array.value().element_size;
        const std::uint32_t slot_size =
            (element_size == 1 || element_size == 2) ? 4 : element_size;
        operand.width = slot_size != 0 ? slot_size : 4;
        return operand;
    }
    auto is_array_expr = expression_is_array_variable(ctx, *expr);
    if (!is_array_expr.ok()) return is_array_expr.status();
    if (is_array_expr.value()) {
        auto array = resolve_array_ref(ctx, *expr);
        if (!array.ok()) return array.status();
        operand.is_array = true;
        operand.array = array.value();
        operand.type = array.value().element_type;
        operand.type_code = array.value().element_type_code;
        operand.is_class = array.value().element_is_class;
        operand.is_component = array.value().element_is_component;
        return operand;
    }
    auto lvalue = resolve_lvalue(ctx, id);
    if (!lvalue.ok()) {
        // B100-T9：bit16 数值算术临时值（ECL 1.2.5.7 实测：按 8B 双精度
        // 临时槽参与交换，例如 `交换变量(双精度变量, i ＋ 1)`）。左侧/右侧
        // 类型比较由 bind 先行完成，这里只负责物化 8B 槽。
        if (is_temp_lvalue_numeric_expr(ctx, id, nullptr)) {
            operand.is_temp = true;
            operand.type = ValueType::Double;
            operand.type_code = kDtDouble;
            operand.width = 8;
            return operand;
        }
        return lvalue.status();
    }
    operand.lvalue = lvalue.value();
    operand.type = operand.lvalue.type;
    operand.type_code = operand.lvalue.type_code;
    operand.is_class = operand.lvalue.slot.is_class;
    operand.is_component = operand.lvalue.slot.is_component;
    if (operand.type == ValueType::Double || operand.type == ValueType::Long ||
        operand.type == ValueType::Statement) {
        // 双精度/长整数/日期都是 8B 存储槽（B100-R5 Q2）；语句型是
        // {code, env} 8B 槽（C90-1a、B104-R3：语句型↔长整数/双精度/日期
        // ECL 接受，语句型↔4B 类型 10159），强制交换必须按 8B 全宽互换。
        operand.width = 8;
    } else if (operand.is_class) {
        operand.width = 4;  // 类变量槽是对象块指针
    } else if (operand.type == ValueType::Struct &&
               !operand.lvalue.is_class_member) {
        operand.width = operand.lvalue.size != 0 ? operand.lvalue.size : 4;
    } else if (is_scalar_component_slot(operand)) {
        // B104-T12：标量组件槽 8B `{obj, unit}`（ECL OBJ 实测）。
        operand.width = 8;
    } else {
        operand.width = 4;  // 整数/逻辑/文本/字节集/未证组件形态
    }
    return operand;
}

// `pushed_bytes`：调用前已压栈的地址字节数。临时槽位于地址栈之下，
// 压栈会让 [esp+temp_off] 偏移，需要补回已压字节。
common::Status emit_swap_address(Context& ctx, const SwapOperand& operand,
                                 std::int32_t pushed_bytes = 0) {
    if (operand.is_temp) {
        // 值已在 emit_swap_temp_value 中写入临时槽；这里只取槽地址。
        ctx.emitter.lea_r32_mem(
            Reg::eax, mem(Reg::esp, operand.temp_off + pushed_bytes));
        return {};
    }
    if (operand.is_index) {
        const ast::Expr* expr = ast::expr_at(ctx.program, operand.id);
        if (expr == nullptr) {
            return common::Status::failure(
                "codegen: 交换变量 数组元素丢失");
        }
        return emit_array_element_address(ctx, *expr, Reg::eax);
    }
    return emit_lvalue_storage(ctx, operand.lvalue, Reg::eax);
}

// 把 `i＋1` 之类的数值算术表达式求值到 8B 双精度临时槽（ECL 实测：
// 交换变量的表达式临时值固定按 8B Double 存放，见
// docs/reference/b100-t9-temp-lvalue-abi.md）。
common::Status emit_swap_temp_value(Context& ctx,
                                    const SwapOperand& operand) {
    if (!operand.is_temp) return {};
    if (auto status = emit_expr(ctx, operand.id, 0); !status.ok()) {
        return status;
    }
    emit_value_to_double(ctx, type_of(ctx, operand.id));
    ctx.emitter.fstp_mem64(mem(Reg::esp, operand.temp_off));
    return {};
}

// 交换两个地址处 width 字节：只占用 eax/ecx/edx 与栈（方法序言未保存
// ebx/esi/edi）。地址在栈上：[esp]=left, [esp+4]=right。
void emit_swap_bytes(Context& ctx, std::uint32_t width) {
    std::uint32_t offset = 0;
    for (; offset + 4 <= width; offset += 4) {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::eax, offset));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::eax, offset));
        ctx.emitter.mov_mem_r32(mem(Reg::eax, offset), Reg::ecx);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
        ctx.emitter.mov_mem_r32(mem(Reg::eax, offset), Reg::edx);
    }
    for (; offset < width; ++offset) {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
        ctx.emitter.movzx_r32_m8(Reg::ecx, mem(Reg::eax, offset));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        ctx.emitter.movzx_r32_m8(Reg::edx, mem(Reg::eax, offset));
        ctx.emitter.mov_m8_r8(mem(Reg::eax, offset), Reg8::cl);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
        ctx.emitter.mov_m8_r8(mem(Reg::eax, offset), Reg8::dl);
    }
}

// ECL 10157：交换变量两侧的数据类型必须完全一致。数组只比较元素类型
// （定长/动态/维数不同的同元素数组可交换，ECL 实测 1:8|3:1）。
bool swap_types_compatible(const SwapOperand& left,
                           const SwapOperand& right) {
    if (left.is_array != right.is_array) return false;
    if (left.is_array) {
        if (left.type != right.type || left.is_class != right.is_class ||
            left.is_component != right.is_component) {
            return false;
        }
        return left.type_code == 0 || right.type_code == 0 ||
               left.type_code == right.type_code;
    }
    return left.type == right.type && left.is_class == right.is_class &&
           left.is_component == right.is_component &&
           (left.type_code == 0 || right.type_code == 0 ||
            left.type_code == right.type_code);
}

// 数组按值交换：两侧各自克隆为独立堆块后安装，旧块按原所有权释放。
// 直接交换块指针会把定长局部数组的栈块写进 owned 动态数组槽，方法
// 尾声 MFree 栈地址 → 堆损坏（ECL 的定长块在堆上，无此问题）。
// 深拷贝同时让两侧都成为 owned 堆块，形状（维数/长度）按运行期块头保留。
common::Status emit_swap_array_values(Context& ctx, const SwapOperand& left,
                                      const SwapOperand& right) {
    // 克隆参数使用左侧元素布局；类型检查已保证两侧元素类型/宽一致。
    const ArrayRef& layout = left.array;
    const auto clone_block = [&ctx, &layout](const SwapOperand& source)
        -> common::Status {
        emit_array_block(ctx, source.array, Reg::eax);
        return emit_clone_array_block_eax(
            ctx, layout.element_size, layout.element_type,
            layout.element_struct, layout.element_class);
    };
    // 先取两侧块指针：相等即自交换（同一变量/同一块），直接 no-op，
    // 不做任何克隆/释放，避免每次自交换泄漏一个克隆块。
    emit_array_block(ctx, left.array, Reg::eax);
    ctx.emitter.push_r32(Reg::eax);  // leftOld
    emit_array_block(ctx, right.array, Reg::eax);
    ctx.emitter.push_r32(Reg::eax);  // rightOld
    // 栈：[esp]=rightOld、+4=leftOld。
    const LabelId no_op = ctx.emitter.create_label();
    const LabelId done = ctx.emitter.create_label();
    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, 4));
    ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
    ctx.emitter.jcc_label(Condition::e, no_op);
    // 旧块指针必定不同（上方已排除自交换），可安全先克隆再释放。
    if (auto status = clone_block(right); !status.ok()) return status;
    ctx.emitter.push_r32(Reg::eax);  // newLeft
    if (auto status = clone_block(left); !status.ok()) return status;
    ctx.emitter.push_r32(Reg::eax);  // newRight
    // 栈：[esp]=newRight、+4=newLeft、+8=rightOld、+12=leftOld。
    // 旧元素已由克隆深拷贝，可安全逐元素释放旧块（栈块只释放元素）。
    if (auto status = emit_release_owned_with_elements(ctx, left.array);
        !status.ok()) {
        return status;
    }
    if (auto status = emit_release_owned_with_elements(ctx, right.array);
        !status.ok()) {
        return status;
    }
    // 安装克隆块；两侧都归本方法/容器所有（定长数组槽自此持有堆块）。
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
    emit_array_store_block(ctx, left.array, Reg::eax);
    emit_array_owned_set(ctx, left.array, 1);
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
    emit_array_store_block(ctx, right.array, Reg::eax);
    emit_array_owned_set(ctx, right.array, 1);
    ctx.emitter.add_r32_imm32(Reg::esp, 16);
    ctx.emitter.jmp_label(done);
    ctx.emitter.bind_label(no_op);
    ctx.emitter.add_r32_imm32(Reg::esp, 8);
    ctx.emitter.bind_label(done);
    return {};
}

}  // namespace

common::Status emit_xchg_var(Context& ctx, const ast::Range& args) {
    if (args.count != 2 ||
        args.begin + args.count > ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: 交换变量 requires exactly two arguments");
    }
    auto left = resolve_swap_operand(
        ctx, ctx.program.arena.expr_children[args.begin]);
    if (!left.ok()) return left.status();
    auto right = resolve_swap_operand(
        ctx, ctx.program.arena.expr_children[args.begin + 1]);
    if (!right.ok()) return right.status();
    // ECL 10157：两侧数据类型必须完全一致；数组只比较元素类型，
    // 定长/动态/维数不同但元素类型相同的数组允许交换（ECL 实测）。
    if (!swap_types_compatible(left.value(), right.value())) {
        return common::Status::failure(
            "错误(10157): \"交换变量\"命令的两个变量参数的数据类型必须完全一致。");
    }
    if (left.value().is_array) {
        return emit_swap_array_values(ctx, left.value(), right.value());
    }
    // B100-T9：表达式临时值先求值到本次交换的栈临时区（8B/项），随后
    // 只把槽地址当作普通变量地址参与交换；调用后随栈帧回收丢弃。
    SwapOperand l = left.value();
    SwapOperand r = right.value();
    std::uint32_t temp_bytes = 0;
    if (l.is_temp) {
        l.temp_off = static_cast<std::int32_t>(temp_bytes);
        temp_bytes += 8;
    }
    if (r.is_temp) {
        r.temp_off = static_cast<std::int32_t>(temp_bytes);
        temp_bytes += 8;
    }
    if (temp_bytes != 0) {
        ctx.emitter.sub_r32_imm32(Reg::esp, temp_bytes);
    }
    if (auto status = emit_swap_temp_value(ctx, l); !status.ok())
        return status;
    if (auto status = emit_swap_temp_value(ctx, r); !status.ok())
        return status;
    // 左地址先求值（ECL 目标解析顺序），再求右地址；两侧各解析一次。
    if (auto status = emit_swap_address(ctx, l); !status.ok())
        return status;
    ctx.emitter.push_r32(Reg::eax);
    if (auto status = emit_swap_address(ctx, r, 4); !status.ok())
        return status;
    // 同一地址自交换直接 no-op（值本就不变），不再读写两次。
    const LabelId same_address = ctx.emitter.create_label();
    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
    ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
    ctx.emitter.jcc_label(Condition::e, same_address);
    ctx.emitter.push_r32(Reg::eax);
    emit_swap_bytes(ctx, l.width);
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
    ctx.emitter.bind_label(same_address);
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
    if (temp_bytes != 0) {
        ctx.emitter.add_r32_imm32(Reg::esp, temp_bytes);
    }
    return {};
}

// 强制交换变量（krnln reserved 51，命令 670）。
// ECL 只比较两个参数的存储槽宽（4B/8B），同宽即按原始字节互换，不校验也
// 不转换声明类型：实测 `强制交换变量(字节 1, 整数 258)` → `2,1`，异类型并
// 不崩溃（tmp/b100r5 Q2，q2b_force_byte_int_rt）。ecxx 按槽宽发射
// DWORD(4B)/QWORD(8B) 原样互换。B101 起结构局部/结构元素（4B 指针槽）、
// 异型元素、结构元素、类元素也放行（ECL 实测见
// docs/reference/b101-swap-probes.md §2/§4）；B104-T8 起两侧同元素类型的
// 数组按值交换（复用 669 路径，ECL 实测见
// docs/reference/b104-swap-array-probes.md §3）。B104-T12 起标量组件槽按
// 8B 原样互换放行（B104-R6 OBJ 反汇编）；内联结构成员、未证组件形态
// （数组元素/成员/参考形参）、异元素类型数组与数组↔标量仍无 ECL 证据，
// 继续在生成期拒绝。
common::Status emit_force_xchg_var(Context& ctx, const ast::Range& args) {
    if (args.count != 2 ||
        args.begin + args.count > ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: 强制交换变量 requires exactly two arguments");
    }
    auto left = resolve_swap_operand(
        ctx, ctx.program.arena.expr_children[args.begin]);
    if (!left.ok()) return left.status();
    auto right = resolve_swap_operand(
        ctx, ctx.program.arena.expr_children[args.begin + 1]);
    if (!right.ok()) return right.status();
    SwapOperand l = left.value();
    SwapOperand r = right.value();
    // 含本命令的方法退出时，文本/字节集局部改用安全释放（见
    // Context::force_xchg_var_used）。
    ctx.force_xchg_var_used = true;
    // ECL `强制交换变量` 只比较数据尺寸：字节/短整数/逻辑/整数同属 4B
    // 槽，长整数/双精度/表达式临时值（8B Double）同属 8B 槽，同宽即可
    // 原样互换（bind 已按槽宽判定 10159，见 B100-R4 Q1）。
    const bool same_width = l.width != 0 && l.width == r.width && l.width <= 8;
    const bool width_slot = l.width == 4 || l.width == 8;
    // B101：结构局部与结构/类数组元素都是 4B 指针槽，可与整数等 4B 槽
    // 原样互换（ECL 实测 整数↔结构4/结构8 成功、结构元素↔结构输出
    // `5,6,1,2`）；异型元素（整数元素↔文本元素）ECL 也接受。只有“内联在
    // 容器块内的结构成员”仍无 ECL 证据，继续拒绝；组件型（8B/未取证）与
    // 整数组整体交换同样拒绝。见 docs/reference/b101-swap-probes.md §2/§4。
    const bool inline_struct_member =
        (l.type == ValueType::Struct && l.lvalue.is_member) ||
        (r.type == ValueType::Struct && r.lvalue.is_member);
    // B104-T8：ECL 670 对两侧都是数组时按数组值交换（B104-R3 `a2_array_array`
    // 实测 rc0 `A2|7,1`，与 669 语义一致）。仅当元素类型完全一致（与 669 的
    // 10157 同判定）时复用 669 的克隆/释放路径；元素类型不同的数组 ECL
    // 尚未取证，保持 codegen 更严格方向（exe rc=6）。一侧数组一侧标量同样
    // 保持拒绝。
    if (l.is_array && r.is_array && swap_types_compatible(l, r)) {
        return emit_swap_array_values(ctx, l, r);
    }
    // B104-T12：标量组件槽已证为 8B 原样互换，放行；其余未证组件形态
    // （数组元素/数组变量/结构或类内组件字段/`窗口1.控件` 成员/参考形参）
    // 继续拒绝。判据见 is_scalar_component_slot。
    const bool component_unsupported =
        (l.is_component && !is_scalar_component_slot(l)) ||
        (r.is_component && !is_scalar_component_slot(r));
    const bool aggregate = inline_struct_member || component_unsupported ||
                           l.is_array || r.is_array;
    if (aggregate || !same_width || !width_slot) {
        return common::Status::failure(
            "codegen not implemented for 强制交换变量: 仅支持 4B/8B 同宽存储"
            "槽交换；内联结构成员/未证组件形态/整数组暂不支持");
    }
    // B100-T9：表达式临时值按 8B 双精度物化（与交换变量同口径）。
    std::uint32_t temp_bytes = 0;
    if (l.is_temp) {
        l.temp_off = static_cast<std::int32_t>(temp_bytes);
        temp_bytes += 8;
    }
    if (r.is_temp) {
        r.temp_off = static_cast<std::int32_t>(temp_bytes);
        temp_bytes += 8;
    }
    if (temp_bytes != 0) {
        ctx.emitter.sub_r32_imm32(Reg::esp, temp_bytes);
    }
    if (auto status = emit_swap_temp_value(ctx, l); !status.ok()) return status;
    if (auto status = emit_swap_temp_value(ctx, r); !status.ok()) return status;
    if (auto status = emit_swap_address(ctx, l); !status.ok()) return status;
    ctx.emitter.push_r32(Reg::eax);
    if (auto status = emit_swap_address(ctx, r, 4); !status.ok()) return status;
    ctx.emitter.push_r32(Reg::eax);
    emit_swap_bytes(ctx, l.width);
    ctx.emitter.add_r32_imm32(Reg::esp, 8);
    if (temp_bytes != 0) {
        ctx.emitter.add_r32_imm32(Reg::esp, temp_bytes);
    }
    return {};
}

// 寻找文件（krnln 命令 148，reserved 43，fn==NULL → 编译器内联）。
// ECL 静态 OBJ 实测（tmp/b3j/probe-find.ecl/probe-find.obj）：
//   首次：MOtherHelp(0, pattern, attr, 1, &handle)  → eax = 匹配文件名文本
//   继续：MOtherHelp(0, "",     attr, 0, &handle)
//   退出：MOtherHelp(1, &handle)
// handle 是方法内每调用点一个 4B 隐藏槽（序言清零）。返回文本归调用方。
common::Status emit_find_file_expr(Context& ctx, const ast::Expr& expr) {
    if (!ctx.find_file_used) {
        return common::Status::failure(
            "codegen: 寻找文件 缺少预分配的搜索句柄槽");
    }
    const ast::Range args = expr.kids;
    if (args.begin + args.count > ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: 寻找文件 实参下标越界");
    }
    bool first_call = false;
    bool pattern_owned = false;
    if (args.count >= 1) {
        const ast::ExprId pattern_id =
            ctx.program.arena.expr_children[args.begin];
        if (!is_empty_literal(ctx, pattern_id)) {
            if (auto status = emit_expr(ctx, pattern_id, 0); !status.ok()) {
                return status;
            }
            const ValueType pattern_type = type_of(ctx, pattern_id);
            if (pattern_type != ValueType::Text) {
                return common::Status::failure(
                    "codegen: 寻找文件 的文件名参数必须是文本型");
            }
            // 拼接/返回临时串归本调用所有；字面量（econst）/借用变量不释放。
            // ECL OBJ 实测：MOtherHelp(0,...) 返回后立即对临时 pattern 调
            // MFree（docs/reference/backlog-ecl-repro.md §13）。
            pattern_owned = ctx.expr_owner == TextOwner::Owned;
            first_call = true;
        }
    }
    if (!first_call) {
        if (auto status = emit_empty_text_pointer(ctx); !status.ok()) {
            return status;
        }
    }
    ctx.emitter.push_r32(Reg::eax);  // 临时保存 pattern

    bool default_attr = true;
    if (args.count >= 2) {
        const ast::ExprId attr_id =
            ctx.program.arena.expr_children[args.begin + 1];
        if (!is_empty_literal(ctx, attr_id)) {
            default_attr = false;
        }
        if (is_empty_literal(ctx, attr_id)) {
            ctx.emitter.mov_r32_imm32(Reg::eax, 0);
        } else {
            if (auto status = emit_expr(ctx, attr_id, 0); !status.ok()) {
                return status;
            }
            emit_value_to_int(ctx, type_of(ctx, attr_id));
        }
    } else {
        ctx.emitter.mov_r32_imm32(Reg::eax, 0);
    }
    ctx.emitter.push_r32(Reg::eax);  // 临时保存 attr

    // 按 ECL 顺序压栈：&handle, flag, attr, pattern。ECL OBJ 实测：属性
    // 参数省略/为空时 MADir 第 3 实参传 1（默认“所有文件”），显式提供
    // 属性过滤器时传 0（tmp/b3j/probe-find 三次调用：1/1/0）。
    ctx.emitter.lea_r32_mem(Reg::eax, mem(Reg::ebp, ctx.find_file_disp));
    ctx.emitter.push_r32(Reg::eax);
    ctx.emitter.push_imm32(default_attr ? 1u : 0u);
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 8));   // attr
    ctx.emitter.push_r32(Reg::eax);
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));  // pattern
    ctx.emitter.push_r32(Reg::eax);
    ctx.emitter.mov_r32_imm32(Reg::eax, 0);  // MOtherHelp 子命令 0
    emit_extern_call(ctx, "_krnl_MOtherHelp");
    if (pattern_owned) {
        // 调用后释放 owned 的临时 pattern，并清零临时槽。压栈保护返回值
        // 后，pattern 临时槽位于 [esp+24]（4 实参 + 2 临时共 24B，再加
        // 刚压入的返回值）。
        ctx.emitter.push_r32(Reg::eax);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 24));
        emit_text_free_eax(ctx);
        ctx.emitter.mov_r32_imm32(Reg::ecx, 0);
        ctx.emitter.mov_mem_r32(mem(Reg::esp, 24), Reg::ecx);
        ctx.emitter.pop_r32(Reg::eax);
    }
    ctx.emitter.add_r32_imm32(Reg::esp, 24);  // 4 实参 + 2 临时
    // MADir 无更多匹配时返回 NULL。易语言文本语义把 NULL 当空文本；
    // 统一替换为空 econst 指针，避免 NULL 参与 `≠ ""` 比较/拼接。
    const LabelId have_name = ctx.emitter.create_label();
    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.jcc_label(Condition::ne, have_name);
    if (auto status = emit_empty_text_pointer(ctx); !status.ok()) {
        return status;
    }
    ctx.emitter.bind_label(have_name);
    ctx.expr_owner = TextOwner::Owned;
    return {};
}

common::Status emit_struct_root_address(Context& ctx, ast::ExprId id,
                                        Reg target, std::uint32_t depth) {
    if (depth > kMaxDepth) {
        return common::Status::failure(
            "codegen: member chain nesting exceeds 512");
    }
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) {
        return common::Status::failure(
            "codegen: struct address expression is missing");
    }
    if (expr->kind == ast::ExprKind::RefExpr) {
        const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
        if (ref == nullptr || ref->kind != ast::RefKind::Variable) {
            return common::Status::failure(
                "codegen: struct base is not a variable");
        }
        if (const VariableSlot* slot = find_slot(ctx, ref->tag);
            slot != nullptr) {
            if (slot->is_class) {
                // 类对象块地址 = 槽内保存的指针。
                ctx.emitter.mov_r32_mem(target, mem(Reg::ebp, slot->disp));
                if (slot->is_class_param) {
                    // W20c2（本批）：类参数槽内是调用方对象指针槽地址，
                    // 再解引用一次得到对象块。
                    ctx.emitter.mov_r32_mem(target, mem(target));
                }
                return {};
            }
            if (!slot->is_struct) {
                return common::Status::failure(
                    "codegen: member base variable is not a struct/class");
            }
            // W20c1b：结构参数槽存“调用方槽地址”，二次解引用得块首。
            if (emit_struct_param_base(ctx, *slot, target)) return {};
            // 阶段 3：顶层结构局部是 4B 指针槽，块首 = 槽内指针。
            ctx.emitter.mov_r32_mem(target, mem(Reg::ebp, slot->disp));
            return {};
        }
        if (const DataVariable* data = find_data(ctx, ref->tag);
            data != nullptr) {
            if (!data->is_struct && !data->is_class) {
                return common::Status::failure(
                    "codegen: member base variable is not a struct/class");
            }
            // 阶段 3：全局/程序集成员结构槽内是堆块指针；
            // W20c2d：类变量槽内是对象块指针。
            emit_load_data_dword(ctx, *data, 0, target);
            return {};
        }
        // 类方法内未限定成员名（self + 字段偏移）；阶段 1 嵌套结构成员
        // 的槽内是指向内层块的指针，需再解引用一次。
        if (const StructField* field = find_self_field(ctx, ref->tag);
            field != nullptr) {
            if (!field->is_struct && !field->is_class) {
                return common::Status::failure(
                    "codegen: member base variable is not a struct/class");
            }
            // class-model 2a：self 参数是 `&槽`，先解引用到对象块。
            ctx.emitter.mov_r32_mem(target, mem(Reg::ebp, ctx.self_disp));
            ctx.emitter.mov_r32_mem(target, mem(target));
            if (field->offset != 0) {
                ctx.emitter.add_r32_imm32(target, field->offset);
            }
            // 嵌套结构/类字段槽内都是指向内层块的 4B 指针。
            ctx.emitter.mov_r32_mem(target, mem(target));
            return {};
        }
        return common::Status::failure(
            "codegen: struct base variable not in layout");
    }
    if (expr->kind == ast::ExprKind::Member) {
        auto member = resolve_member_info(ctx, *expr, depth);
        if (!member.ok()) return member.status();
        if (auto status =
                emit_member_address(ctx, *expr, target, depth + 1);
            !status.ok()) {
            return status;
        }
        // 目标成员是嵌套结构/类：成员地址是它的 4B 指针槽，块首需解引用。
        if (member.value().field->is_struct ||
            member.value().field->is_class) {
            ctx.emitter.mov_r32_mem(target, mem(target));
        }
        return {};
    }
    if (expr->kind == ast::ExprKind::Index) {
        // `.e` 链式调用（3A 21）的占位基址形态（0x0500FFFE + CallExpr）
        // 并不是数组下标，而是“把调用结果作为链的一环”。`f().成员`
        // 的根是调用返回的结构值，按 CallExpr 分支处理，不能当作数组
        // 下标解析（否则会误报 array variable not in layout）。
        if (chain_index_is_call(ctx, *expr)) {
            return emit_struct_root_address(ctx, expr->expr_b, target,
                                            depth + 1);
        }
        // D25/W20c2c：结构/类数组元素 arr[i] 的块首 = 元素槽内指针。
        auto found = array_ref_for_index(ctx, *expr);
        if (!found.ok()) return found.status();
        if (!found.value().element_is_struct &&
            !found.value().element_is_class) {
            return common::Status::failure(
                "codegen: 数组元素不是结构/类值，不能按结构成员寻址");
        }
        if (auto status = emit_array_element_address(ctx, *expr, target);
            !status.ok()) {
            return status;
        }
        ctx.emitter.mov_r32_mem(target, mem(target));
        return {};
    }
    if (expr->kind == ast::ExprKind::CallExpr) {
        // 批 3c：`f().成员`（f 返回结构值）。ECL 1.2.5.7 源码层不接受该
        // 写法，但 `.e`/模块字节码（client 4 个方法）以 ChainMember 形态
        // 合法存在，ECL 编译整个 client 时接受并在运行期按结构块成员寻址。
        // 这里按临时结构接收者实现：求值返回块后压栈保活，成员读取/整值
        // 赋值结束后由 emit_expr/emit_struct_assign 析构释放。
        auto code = expression_type_code(ctx, id, 0);
        const StructLayout* layout =
            code.ok() ? ctx.data_layout.find_struct(code.value()) : nullptr;
        if (layout == nullptr) {
            return common::Status::failure(
                "codegen: 不能在结构返回值上直接取成员（返回类型不是"
                "已知结构；ECL 源码层拒绝该写法）");
        }
        if (auto status = emit_expr(ctx, id, depth + 1); !status.ok()) {
            return status;
        }
        const bool owned = ctx.expr_struct_owner == StructOwner::Owned;
        if (owned && ctx.temp_root_cleanup_depth > 0) {
            ctx.emitter.push_r32(Reg::eax);
            ctx.temp_struct_roots.push_back({layout});
            ctx.emitter.mov_r32_mem(target, mem(Reg::esp));
        } else {
            // 无清理上下文（struct 形参/取址等直接求址路径）：直接使用块
            // 指针；该路径不在本批目标内，块暂不释放（避免栈增长/悬空）。
            ctx.emitter.mov_r32_r32(target, Reg::eax);
        }
        return {};
    }
    return common::Status::failure(
        std::string("codegen not implemented for struct base ") +
        ast::expr_kind_name(expr->kind));
}

// 整体读取控件元素型属性（`g = 编辑框.字体`）：ECL OBJ（p_winfont_read）
// 的 MReadProperty(...,-1) 返回**调用方拥有的新块**，赋值时直接接管，
// 不走“借用源 → clone-new”路径（否则新块会泄漏）。
bool is_owned_struct_property_value(Context& ctx, const ast::Expr& expr) {
    if (expr.kind != ast::ExprKind::Member) return false;
    ControlPropertyAccess access;
    bool is_property = false;
    if (!resolve_control_property(ctx, expr, access, is_property).ok() ||
        !is_property) {
        return false;
    }
    auto type = property_value_type(*access.property);
    return type.ok() && type.value() == ValueType::Struct;
}

common::Status emit_struct_assign(Context& ctx, ast::ExprId target_id,
                                  ast::ExprId value_id) {
    // B27-R3：`s2 = 复制易包常量(s)` 的 662 是透明节点；先解包，后面的
    // 类型比较/所有权判定/求址都按实参本身（借用→clone-new，右值→转移）。
    value_id = transparent_clone_const_arg(ctx, value_id);
    const std::size_t temp_roots_before = ctx.temp_struct_roots.size();
    auto target_code = expression_type_code(ctx, target_id, 0);
    if (!target_code.ok()) return target_code.status();
    const StructLayout* target_layout =
        ctx.data_layout.find_struct(target_code.value());
    if (target_layout == nullptr) {
        return common::Status::failure(
            "codegen: struct assignment target has no layout");
    }
    const ast::Expr* value_expr = ast::expr_at(ctx.program, value_id);
    const bool choose = is_choose_call(ctx, value_expr);
    // `s ＝ 选择(cond, s1, s2)`：两结构分支同布局，选中分支借用后深拷贝。
    const bool select_struct =
        !choose && is_select_call(ctx, value_expr);
    if (choose) {
        // `s ＝ 多项选择(i, g1, g2)`：分支必须解析到同一结构布局。
        // ECL 的选中分支会被深拷贝，因此源是借用；下方 clone-new 路径
        // （MMalloc + 逐字段深拷贝）正好等价。
        auto layout = choose_struct_layout(ctx, *value_expr);
        if (!layout.ok()) return layout.status();
        if (layout.value() != target_layout) {
            return common::Status::failure(kChooseBranchTypeMismatch);
        }
    } else if (select_struct) {
        auto layout = select_struct_layout(ctx, *value_expr);
        if (!layout.ok()) return layout.status();
        if (layout.value() != target_layout) {
            return common::Status::failure(
                "codegen: struct assignment type mismatch");
        }
    } else {
        auto value_code = expression_type_code(ctx, value_id, 0);
        if (!value_code.ok()) return value_code.status();
        if (value_code.value() != target_code.value()) {
            // 0x500 符号名类型别名：别名码与目标类型共享同一布局，按布局
            // 身份比较，而不是原始类型码。
            const StructLayout* value_layout =
                ctx.data_layout.find_struct(value_code.value());
            if (std::getenv("ECXX_DEBUG_MODULE_TYPES") != nullptr) {
                std::fprintf(
                    stderr,
                    "debug-struct-assign: target=0x%08X layout=%p "
                    "value=0x%08X layout=%p\n",
                    target_code.value(),
                    static_cast<const void*>(target_layout),
                    value_code.value(),
                    static_cast<const void*>(value_layout));
            }
            if (value_layout == nullptr || value_layout != target_layout) {
                return common::Status::failure(
                    "codegen: struct assignment type mismatch");
            }
        }
    }
    // W20c：结构整体赋值（阶段 3：顶层结构变量也是 4B 指针槽）：
    //   1) 先求源块（借用或调用返回的 owned 块），压栈保护；
    //   2) 目标槽地址 = emit_storage_address（变量/成员/参数均为槽地址）；
    //   3) 自赋值（旧块 == 源块）直接跳过；
    //   4) 递归析构目标旧字段 + _krnl_MFree 旧父块，槽清 0；
    //   5) 借用源：MMalloc 新父块、整块复制、递归深拷贝拥有型字段、写槽；
    //      owned 源（结构返回值）：所有权整体转移，直接把源块写入目标槽。
    // ECL 实测：整体赋值后目标块地址改变（重新分配），源/目标互不影响。
    // 全局/程序集结构含成员数组仍报错（阶段 2）。
    if (auto status = validate_member_arrays_copy(
            ctx, target_layout->fields);
        !status.ok()) {
        return status;
    }
    const bool has_owned =
        struct_fields_have_owned_fields(ctx, target_layout->fields);
    // 多项选择的选中分支是借用源；必须走 clone-new 深拷贝路径，不能把
    // 源块直接转移给目标（会污染源全局/局部，文本/嵌套结构尤其明显）。
    const bool borrowed_branch_select = choose || select_struct;
    const bool source_owned =
        !borrowed_branch_select && value_expr != nullptr &&
        (value_expr->kind == ast::ExprKind::CallExpr ||
         is_owned_struct_property_value(ctx, *value_expr));
    // 栈布局（表达式求值完成后）：
    //   [esp]   = 目标 4B 指针槽地址
    //   [esp+4] = 源结构块
    if (source_owned) {
        if (auto status = emit_expr(ctx, value_id, 0); !status.ok()) {
            return status;
        }
        if (ctx.expr_struct_owner != StructOwner::Owned) {
            return common::Status::failure(
                "codegen: 结构调用表达式没有返回 owned 块");
        }
    } else {
        ++ctx.temp_root_cleanup_depth;
        auto status =
            choose ? emit_struct_choose_address(ctx, *value_expr)
            : select_struct
                ? emit_struct_select_address(ctx, *value_expr)
                : emit_struct_address(ctx, value_id, Reg::eax, 0);
        --ctx.temp_root_cleanup_depth;
        if (!status.ok()) return status;
    }
    ctx.emitter.push_r32(Reg::eax);  // 源块
    if (auto status = emit_storage_address(ctx, target_id, Reg::edx, 0);
        !status.ok()) {
        return status;
    }
    ctx.emitter.push_r32(Reg::edx);  // 目标槽地址

    const LabelId done = ctx.emitter.create_label();
    // 释放目标旧父块：以栈上 slot_stack_offset 处的目标槽为基准，先递归
    // 析构拥有型字段，再 _krnl_MFree 旧块并把槽清 0；空槽跳过。
    const auto emit_destroy_target =
        [&](std::int32_t slot_stack_offset) -> common::Status {
        const LabelId no_old = ctx.emitter.create_label();
        ctx.emitter.mov_r32_mem(
            Reg::edx, mem(Reg::esp, slot_stack_offset));
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::edx));
        ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
        ctx.emitter.jcc_label(Condition::e, no_old);
        if (has_owned) {
            // N7：元素型支持库对象带库 dtor 时字段由库独占释放。
            if (auto status = emit_struct_destroy_for_layout(
                    ctx, *target_layout, Reg::ecx, false);
                !status.ok()) {
                return status;
            }
        }
        ctx.emitter.mov_r32_mem(
            Reg::edx, mem(Reg::esp, slot_stack_offset));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));  // 旧父块
        // 元素型支持库对象：先调库析构命令再 MFree（ECL P1 OBJ：旧 bmp
        // dtor + MFree；不能只释放块，否则库内部资源泄漏/句柄失配）。
        {
            ast::Ref lifecycle_ref;
            if (support_element_lifecycle(ctx, *target_layout, false,
                                          lifecycle_ref)) {
                if (auto status = emit_support_lifecycle_call(
                        ctx, *target_layout, Reg::eax, false);
                    !status.ok()) {
                    return status;
                }
                ctx.emitter.mov_r32_mem(
                    Reg::edx, mem(Reg::esp, slot_stack_offset));
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
            }
        }
        ctx.emitter.push_r32(Reg::eax);
        emit_heap_call(ctx, "_krnl_MFree");
        ctx.emitter.add_r32_imm32(Reg::esp, 4);
        ctx.emitter.mov_r32_mem(
            Reg::edx, mem(Reg::esp, slot_stack_offset));
        ctx.emitter.mov_mem_imm32(mem(Reg::edx), 0);
        ctx.emitter.bind_label(no_old);
        return {};
    };

    if (source_owned) {
        // 调用返回的临时块内容所有权整体转移给目标槽，不再克隆/释放。
        // 源块在析构目标旧块之前已求值，地址必然不同。
        if (auto status = emit_destroy_target(0); !status.ok()) {
            return status;
        }
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
        ctx.emitter.add_r32_imm32(Reg::esp, 8);
        ctx.emitter.bind_label(done);
        ++ctx.struct_copies;
        // owned 源块直接安装，不是 clone-new。
        ++ctx.struct_transfers;
        return {};
    }

    // 借用源：先分配新父块并深拷贝（ECL 的 clone-new 阶段），再释放旧块。
    // 旧块在克隆期间仍存活，因此新块地址必然与旧块不同（ECL p2 实测）。
    // 自赋值（旧块 == 源块）在克隆前跳过。
    {
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::edx));
        ctx.emitter.cmp_r32_r32(Reg::ecx, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, done);
    }
    ctx.emitter.push_imm32(target_layout->size);
    emit_heap_call(ctx, "_krnl_MMalloc");
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
    emit_clear_block(ctx, Reg::eax, target_layout->size);
    ctx.emitter.push_r32(Reg::eax);  // [esp]=新块,+4=目标槽,+8=源块
    auto clone_plan = support_element_clone_plan(*target_layout);
    if (!clone_plan.ok()) return clone_plan.status();
    if (clone_plan.value()) {
        // 元素型支持库对象整体赋值：新块已清零，调库 bit7 复制命令
        //（ECL P1 OBJ：bmp 字段 MMalloc(8)+CopyConstructor(new,src)），
        // 不整块复制源块、不递归克隆库内部元素。
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, 8));  // 源块
        if (auto status = emit_support_copy_call(
                ctx, *target_layout, Reg::eax, Reg::ecx);
            !status.ok()) {
            return status;
        }
    } else {
        ctx.emitter.mov_r32_r32(Reg::edx, Reg::eax);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 8));
        emit_struct_copy(ctx, target_layout->size);
        if (has_owned) {
            ctx.emitter.push_r32(Reg::ebx);
            ctx.emitter.push_r32(Reg::esi);
            ctx.emitter.mov_r32_mem(Reg::ebx, mem(Reg::esp, 8));   // 新块
            ctx.emitter.mov_r32_mem(Reg::esi, mem(Reg::esp, 16));  // 源块
            std::vector<std::uint32_t> clone_path;
            if (auto status = emit_owned_fields_clone_fields(
                    ctx, target_layout->fields, 0, clone_path);
                !status.ok()) {
                return status;
            }
            ctx.emitter.pop_r32(Reg::esi);
            ctx.emitter.pop_r32(Reg::ebx);
        }
    }
    // 新块已完整克隆，释放目标旧父块并安装新块。
    if (auto status = emit_destroy_target(4); !status.ok()) {
        return status;
    }
    ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));  // 目标槽
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));     // 新块
    ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    ctx.emitter.add_r32_imm32(Reg::esp, 4);  // 丢弃新块槽

    ctx.emitter.bind_label(done);
    ctx.emitter.add_r32_imm32(Reg::esp, 8);
    if (auto released =
            emit_release_temp_struct_roots(ctx, temp_roots_before);
        !released.ok()) {
        return released;
    }
    ++ctx.struct_copies;
    return {};
}

common::Status emit_condition(Context& ctx, const ast::Range& cond) {
    if (cond.count == 0 || cond.begin >= ctx.program.arena.expr_children.size()) {
        ctx.emitter.mov_r32_imm32(Reg::eax, 0);
        return {};
    }
    const ast::ExprId id = ctx.program.arena.expr_children[cond.begin];
    if (id == 0) {
        ctx.emitter.mov_r32_imm32(Reg::eax, 0);
        return {};
    }
    if (auto status = emit_expr(ctx, id, 0); !status.ok()) return status;
    const ValueType type = type_of(ctx, id);
    // C90-1a：语句型是不透明 8B，不能作为逻辑条件（否则只 test EAX，
    // 与 ECL 1.2.5.7 只测低 dword 的缺陷同型）。
    if (type == ValueType::Statement) {
        return common::Status::failure(
            "codegen: 语句型（条件语句型）不能作为条件表达式"
            "（不复刻 ECL 1.2.5.7 只测 EAX 的缺陷）");
    }
    if (type == ValueType::Double || type == ValueType::Float) {
        emit_normalize_bool(ctx, type);
    }
    return {};
}

// 整数消费点：表达式结果先向零转换到 eax（循环次数/起止步）。
common::Status emit_expr_as_int(Context& ctx, ast::ExprId id) {
    if (id == 0) {
        ctx.emitter.mov_r32_imm32(Reg::eax, 0);
        return {};
    }
    if (auto status = emit_expr(ctx, id, 0); !status.ok()) return status;
    emit_value_to_int(ctx, type_of(ctx, id));
    return {};
}

void emit_load_lvalue_int(Context& ctx, const LValue& target) {
    // W20c1 槽位审计：字节成员零扩展、短整数成员符号扩展读取低值宽度；
    // 长整数成员表达式按低 4B 读取（32 位表达式系统的边界，写满 8B）。
    // 阶段 1：成员左值统一按 MemberPath 求存储地址（含嵌套解引用）。
    if (target.member_expr != 0) {
        if (auto status = emit_lvalue_storage(ctx, target, Reg::edx);
            !status.ok()) {
            return;
        }
        if (target.type == ValueType::Double) {
            ctx.emitter.fld_mem64(mem(Reg::edx));
        } else if (lvalue_byte_member(target)) {
            ctx.emitter.movzx_r32_m8(Reg::eax, mem(Reg::edx));
        } else if (lvalue_short_member(target)) {
            ctx.emitter.movsx_r32_m16(Reg::eax, mem(Reg::edx));
        } else {
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
        }
        emit_value_to_int(ctx, target.type);
        return;
    }
    if (target.is_global) {
        emit_load_data_variable(ctx, *target.data);
    } else {
        emit_load_variable(ctx, target.slot);
    }
    emit_value_to_int(ctx, target.type);
}

// 把 eax 中的整数写入循环控制变量（目标为 Double 时提升）。
void emit_store_eax_as_int(Context& ctx, const LValue& target) {
    // 阶段 1：成员左值统一按 MemberPath 求存储地址（含嵌套解引用）。
    if (target.member_expr != 0) {
        if (target.type == ValueType::Double) {
            emit_int_to_double(ctx);
            if (auto status = emit_lvalue_storage(ctx, target, Reg::edx);
                !status.ok()) {
                return;
            }
            ctx.emitter.fstp_mem64(mem(Reg::edx));
            return;
        }
        if (target.type == ValueType::Float) {
            emit_int_to_float(ctx);
            ctx.emitter.push_r32(Reg::eax);
            if (auto status = emit_lvalue_storage(ctx, target, Reg::edx);
                !status.ok()) {
                return;
            }
            ctx.emitter.pop_r32(Reg::eax);
            ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
            return;
        }
        ctx.emitter.push_r32(Reg::eax);
        if (auto status = emit_lvalue_storage(ctx, target, Reg::edx);
            !status.ok()) {
            return;
        }
        ctx.emitter.pop_r32(Reg::eax);
        emit_store_member_slot(ctx, Reg::edx, 0, target);
        return;
    }
    if (target.slot.is_reference) {
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::ebp, target.slot.disp));
        if (target.type == ValueType::Double) {
            emit_int_to_double(ctx);
            ctx.emitter.fstp_mem64(mem(Reg::edx));
        } else if (target.type == ValueType::Float) {
            emit_int_to_float(ctx);
            ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
        } else {
            // R14-2：参考的窄整数目标按声明类型截断/扩展，并只写声明宽度
            //（引用可能指向打包的 1B/2B 数组元素）。
            emit_normalize_narrow_int(ctx, target.type_code);
            if (is_byte_type_code(target.type_code)) {
                ctx.emitter.mov_m8_r8(mem(Reg::edx), Reg8::al);
            } else if (is_short_type_code(target.type_code)) {
                ctx.emitter.mov_m16_r16(mem(Reg::edx), Reg16::ax);
            } else {
                ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
            }
        }
        return;
    }
    if (target.type == ValueType::Double) {
        emit_int_to_double(ctx);
        if (target.is_global) {
            emit_store_data_double(ctx, *target.data);
        } else {
            ctx.emitter.fstp_mem64(mem(Reg::ebp, target.slot.disp));
        }
        return;
    }
    if (target.type == ValueType::Float) {
        // 循环控制变量是小数型：整数 → float32 位再写 4B 槽。
        emit_int_to_float(ctx);
        if (target.is_global) {
            emit_store_data_int(ctx, *target.data);
        } else {
            ctx.emitter.mov_mem_r32(mem(Reg::ebp, target.slot.disp),
                                    Reg::eax);
        }
        return;
    }
    // R14-2：循环控制变量若是字节/短整数，同样按声明类型截断/扩展。
    emit_normalize_narrow_int(ctx, target.type_code);
    if (target.is_global) {
        emit_store_data_int(ctx, *target.data);
    } else {
        ctx.emitter.mov_mem_r32(mem(Reg::ebp, target.slot.disp), Reg::eax);
    }
}

common::Status emit_statements(Context& ctx, ast::Range range,
                               std::uint32_t depth) {
    for (std::uint32_t i = 0; i < range.count; ++i) {
        if (ctx.terminated) break;
        const std::uint32_t index = range.begin + i;
        if (index >= ctx.program.arena.stmt_children.size()) {
            return common::Status::failure(
                "codegen: statement child index out of range");
        }
        const ast::StmtId child = ctx.program.arena.stmt_children[index];
        if (auto status = emit_statement(ctx, child, depth + 1);
            !status.ok()) {
            return status;
        }
    }
    return {};
}

common::Status emit_if(Context& ctx, const ast::Stmt& stmt, bool if_true) {
    const bool has_else = stmt.kids3.count != 0;
    const LabelId else_label =
        has_else ? ctx.emitter.create_label() : 0;
    const LabelId end_label = ctx.emitter.create_label();

    // `.如果` 与 `.如果真` 都带条件（6C 块首同样有 value* 参数表）；
    // 条件为假时跳过 then。`.如果真` 正常没有 else 分支。
    if (auto status = emit_condition(ctx, stmt.kids); !status.ok()) {
        return status;
    }
    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.jcc_label(Condition::e,
                          has_else ? else_label : end_label);

    ctx.terminated = false;
    if (auto status = emit_statements(ctx, stmt.kids2, 0); !status.ok()) {
        return status;
    }
    const bool then_term = ctx.terminated;

    if (has_else) {
        ctx.emitter.jmp_label(end_label);
        ctx.emitter.bind_label(else_label);
        ctx.terminated = false;
        if (auto status = emit_statements(ctx, stmt.kids3, 0); !status.ok()) {
            return status;
        }
        const bool else_term = ctx.terminated;
        ctx.terminated = then_term && else_term;
    } else {
        // 条件为假时直接落到 end。
        ctx.terminated = false;
    }
    (void)if_true;
    ctx.emitter.bind_label(end_label);
    return {};
}

common::Status emit_judge(Context& ctx, const ast::Stmt& stmt) {
    const LabelId end_label = ctx.emitter.create_label();

    // 按源码顺序：条件为假跳下一个分支；否则执行本分支并跳到 end。
    auto emit_branch = [&ctx, end_label](const ast::Range& cond,
                                         const ast::Range& body) {
        const LabelId next = ctx.emitter.create_label();
        if (cond.count != 0) {
            if (auto status = emit_condition(ctx, cond); !status.ok()) {
                return status;
            }
            ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
            ctx.emitter.jcc_label(Condition::e, next);
        }
        ctx.terminated = false;
        if (auto status = emit_statements(ctx, body, 0); !status.ok()) {
            return status;
        }
        if (!ctx.terminated) ctx.emitter.jmp_label(end_label);
        ctx.terminated = false;
        ctx.emitter.bind_label(next);
        return common::Status{};
    };

    // 首分支（判断开始）。
    if (auto status = emit_branch(stmt.kids, stmt.kids3); !status.ok()) {
        return status;
    }

    if (stmt.kids2.begin + stmt.kids2.count >
        ctx.program.arena.cases.size()) {
        return common::Status::failure(
            "codegen: judge case index out of range");
    }
    // 后续 .判断 分支按源码顺序；.默认 最后作为兜底。
    for (std::uint32_t i = 0; i < stmt.kids2.count; ++i) {
        const ast::Case& item =
            ctx.program.arena.cases[stmt.kids2.begin + i];
        if (item.is_default != 0) continue;
        if (auto status = emit_branch(item.cond, item.body); !status.ok()) {
            return status;
        }
    }
    for (std::uint32_t i = 0; i < stmt.kids2.count; ++i) {
        const ast::Case& item =
            ctx.program.arena.cases[stmt.kids2.begin + i];
        if (item.is_default == 0) continue;
        ctx.terminated = false;
        if (auto status = emit_statements(ctx, item.body, 0); !status.ok()) {
            return status;
        }
        ctx.terminated = false;
        break;
    }
    ctx.emitter.bind_label(end_label);
    ctx.terminated = false;
    return {};
}

// 变量循环步长 0：ECL 1.2.5.7 实测（docs/reference/backlog-ecl-repro.md §7）
// 编译期接受常量步长 0，运行期形成死循环，直到源码 `跳出循环`。因此这里
// 不再做 10064 死循环拒绝，按普通循环原样发射。

common::Status emit_loop_statement(Context& ctx, ast::StmtId id,
                                   const ast::Stmt& stmt) {
    const auto found = ctx.loop_temps.find(id);
    if (found == ctx.loop_temps.end()) {
        return common::Status::failure(
            "codegen: loop temporaries were not planned");
    }
    const Context::LoopTemps& temps = found->second;

    // 判断循环首：头部条件，假则退出。
    if (stmt.u16a == 3) {
        const LabelId head = ctx.emitter.create_label();
        const LabelId end = ctx.emitter.create_label();
        ctx.emitter.bind_label(head);
        if (auto status = emit_condition(ctx, stmt.kids); !status.ok()) {
            return status;
        }
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, end);
        ctx.loops.push_back(LoopScope{end, head});
        ctx.terminated = false;
        auto status = emit_statements(ctx, stmt.kids2, 0);
        ctx.loops.pop_back();
        if (!status.ok()) return status;
        ctx.terminated = false;
        ctx.emitter.jmp_label(head);
        ctx.emitter.bind_label(end);
        return {};
    }

    // 循环判断首：至少执行一次，体后条件为真则继续。
    if (stmt.u16a == 5) {
        const LabelId body_label = ctx.emitter.create_label();
        const LabelId cond_label = ctx.emitter.create_label();
        const LabelId end = ctx.emitter.create_label();
        ctx.emitter.bind_label(body_label);
        ctx.loops.push_back(LoopScope{end, cond_label});
        ctx.terminated = false;
        auto status = emit_statements(ctx, stmt.kids2, 0);
        ctx.loops.pop_back();
        if (!status.ok()) return status;
        ctx.terminated = false;
        ctx.emitter.bind_label(cond_label);
        if (auto cond = emit_condition(ctx, stmt.kids3); !cond.ok()) {
            return cond;
        }
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::ne, body_label);
        ctx.emitter.bind_label(end);
        return {};
    }

    // 计次循环首：次数表达式只求值一次；计数器 1..n，结束后 n+1。
    if (stmt.u16a == 7) {
        // 计次变量省略（txt `.计次循环首 (3, )` 解析出第二实参 0）时按
        // 隐藏临时槽计数（同变量循环 has_variable=false），不要求左值。
        ast::ExprId counter_id = 0;
        if (stmt.kids.count >= 2 &&
            stmt.kids.begin + 1 < ctx.program.arena.expr_children.size()) {
            counter_id = ctx.program.arena.expr_children[stmt.kids.begin + 1];
        }
        const bool has_counter =
            counter_id != 0 && !is_empty_literal(ctx, counter_id);
        LValue counter;
        if (has_counter) {
            auto resolved = resolve_lvalue(ctx, counter_id);
            if (!resolved.ok()) return resolved.status();
            counter = resolved.value();
        }
        const ast::ExprId count_id =
            stmt.kids.count >= 1 &&
                    stmt.kids.begin < ctx.program.arena.expr_children.size()
                ? ctx.program.arena.expr_children[stmt.kids.begin]
                : 0;
        if (auto status = emit_expr_as_int(ctx, count_id); !status.ok()) {
            return status;
        }
        ctx.emitter.mov_mem_r32(mem(Reg::ebp, temps.count_disp), Reg::eax);

        const LabelId head = ctx.emitter.create_label();
        const LabelId step = ctx.emitter.create_label();
        const LabelId finish = ctx.emitter.create_label();
        const LabelId end = ctx.emitter.create_label();
        // ECL 实测：次数 <= 0 时完全不触碰计数器（保持循环前的值）。
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebp, temps.count_disp));
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::le, end);
        // 迭代次数必须用隐藏槽：ECL 允许循环体复用计次变量（例如内部
        // 再用 `.变量循环首 (..., i)`），外层次数不受影响；若把用户变量
        // 当循环计数器，复用后外层会永不结束。
        ctx.emitter.mov_mem_imm32(mem(Reg::ebp, temps.iter_disp), 0);
        ctx.emitter.bind_label(head);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebp, temps.iter_disp));
        ctx.emitter.cmp_r32_mem(Reg::eax, mem(Reg::ebp, temps.count_disp));
        ctx.emitter.jcc_label(Condition::ge, finish);
        if (has_counter) {
            // 每轮把可见计次变量写成 1..n（循环体改写不累积）。
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebp, temps.iter_disp));
            ctx.emitter.add_r32_imm32(Reg::eax, 1);
            emit_store_eax_as_int(ctx, counter);
        }
        ctx.loops.push_back(LoopScope{end, step});
        ctx.terminated = false;
        auto status = emit_statements(ctx, stmt.kids2, 0);
        ctx.loops.pop_back();
        if (!status.ok()) return status;
        ctx.terminated = false;
        ctx.emitter.bind_label(step);
        ctx.emitter.inc_mem(mem(Reg::ebp, temps.iter_disp));
        ctx.emitter.jmp_label(head);
        ctx.emitter.bind_label(finish);
        // 正常结束后可见计次变量 = n+1（ECL 实测）；break 跳 end 不更新。
        if (has_counter) {
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebp, temps.iter_disp));
            ctx.emitter.add_r32_imm32(Reg::eax, 1);
            emit_store_eax_as_int(ctx, counter);
        }
        ctx.emitter.bind_label(end);
        return {};
    }

    // 变量循环首：起/止/步按源码顺序求值一次；步长 <0 时反向比较。
    if (stmt.u16a == 9) {
        // 循环变量实参省略/为空（解析出 0）时用隐藏槽 current 作隐式变量，
        // 与计次循环的空计次变量一致，不要求左值。
        ast::ExprId variable_id = 0;
        if (stmt.kids.count >= 4 &&
            stmt.kids.begin + 3 < ctx.program.arena.expr_children.size()) {
            variable_id =
                ctx.program.arena.expr_children[stmt.kids.begin + 3];
        }
        const bool has_variable =
            variable_id != 0 && !is_empty_literal(ctx, variable_id);
        LValue variable;
        if (has_variable) {
            auto resolved = resolve_lvalue(ctx, variable_id);
            if (!resolved.ok()) return resolved.status();
            variable = resolved.value();
        }
        const auto arg = [&ctx, &stmt](std::uint32_t index) -> ast::ExprId {
            if (index >= stmt.kids.count) return 0;
            const std::uint32_t slot = stmt.kids.begin + index;
            if (slot >= ctx.program.arena.expr_children.size()) return 0;
            return ctx.program.arena.expr_children[slot];
        };
        // 起/止/步按源码顺序求值一次，先存入隐藏槽；起点也放 current，
        // 以便在给循环变量赋值前判断是否会执行（ECL 实测：零次循环时
        // 循环变量保持原值）。
        if (auto status = emit_expr_as_int(ctx, arg(0)); !status.ok()) {
            return status;
        }
        ctx.emitter.mov_mem_r32(mem(Reg::ebp, temps.current_disp), Reg::eax);
        if (auto status = emit_expr_as_int(ctx, arg(1)); !status.ok()) {
            return status;
        }
        ctx.emitter.mov_mem_r32(mem(Reg::ebp, temps.end_disp), Reg::eax);
        if (auto status = emit_expr_as_int(ctx, arg(2)); !status.ok()) {
            return status;
        }
        ctx.emitter.mov_mem_r32(mem(Reg::ebp, temps.step_disp), Reg::eax);

        const LabelId init_negative = ctx.emitter.create_label();
        const LabelId init_done = ctx.emitter.create_label();
        const LabelId body_label = ctx.emitter.create_label();
        const LabelId step_label = ctx.emitter.create_label();
        const LabelId tail_negative = ctx.emitter.create_label();
        const LabelId end = ctx.emitter.create_label();

        auto load_current = [&ctx, &temps, has_variable, &variable]() {
            if (has_variable) {
                emit_load_lvalue_int(ctx, variable);
            } else {
                ctx.emitter.mov_r32_mem(Reg::eax,
                                        mem(Reg::ebp, temps.current_disp));
            }
        };
        auto store_current = [&ctx, &temps, has_variable, &variable]() {
            if (has_variable) {
                emit_store_eax_as_int(ctx, variable);
            } else {
                ctx.emitter.mov_mem_r32(mem(Reg::ebp, temps.current_disp),
                                        Reg::eax);
            }
        };

        // 初始范围检查（用起点/止/步；不触碰循环变量）。
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebp, temps.step_disp));
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::s, init_negative);
        // 步长 >= 0（含 0）：起点 > 止点则零次。
        ctx.emitter.mov_r32_mem(Reg::eax,
                                mem(Reg::ebp, temps.current_disp));
        ctx.emitter.cmp_r32_mem(Reg::eax, mem(Reg::ebp, temps.end_disp));
        ctx.emitter.jcc_label(Condition::g, end);
        ctx.emitter.jmp_label(init_done);
        ctx.emitter.bind_label(init_negative);
        // 步长 < 0：起点 < 止点则零次。
        ctx.emitter.mov_r32_mem(Reg::eax,
                                mem(Reg::ebp, temps.current_disp));
        ctx.emitter.cmp_r32_mem(Reg::eax, mem(Reg::ebp, temps.end_disp));
        ctx.emitter.jcc_label(Condition::l, end);
        ctx.emitter.bind_label(init_done);

        // 至少一次迭代：循环变量从起点开始。
        if (has_variable) {
            ctx.emitter.mov_r32_mem(Reg::eax,
                                    mem(Reg::ebp, temps.current_disp));
            emit_store_eax_as_int(ctx, variable);
        }

        ctx.emitter.bind_label(body_label);
        ctx.loops.push_back(LoopScope{end, step_label});
        ctx.terminated = false;
        auto status = emit_statements(ctx, stmt.kids2, 0);
        ctx.loops.pop_back();
        if (!status.ok()) return status;
        ctx.terminated = false;
        ctx.emitter.bind_label(step_label);
        load_current();
        ctx.emitter.add_r32_mem(Reg::eax, mem(Reg::ebp, temps.step_disp));
        store_current();
        // 迭代尾条件：步长 >=0 时 current <= end 继续；否则 current >= end 继续。
        // 步长 0 且起点 <= 止点在运行期是死循环（ECL 1.2.5.7 同样接受并
        // 按普通循环发射），由源码的 `跳出循环` 退出。
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebp, temps.step_disp));
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::s, tail_negative);
        load_current();
        ctx.emitter.cmp_r32_mem(Reg::eax, mem(Reg::ebp, temps.end_disp));
        ctx.emitter.jcc_label(Condition::le, body_label);
        ctx.emitter.jmp_label(end);
        ctx.emitter.bind_label(tail_negative);
        load_current();
        ctx.emitter.cmp_r32_mem(Reg::eax, mem(Reg::ebp, temps.end_disp));
        ctx.emitter.jcc_label(Condition::ge, body_label);
        ctx.emitter.bind_label(end);
        return {};
    }

    return common::Status::failure(
        "codegen not implemented for loop kind " +
        std::to_string(stmt.u16a));
}

// ---------- 语句发射 ----------

common::Status emit_assign_array_element(Context& ctx,
                                         const ast::Expr& target,
                                         ast::ExprId value_id) {
    auto found = array_ref_for_index(ctx, target);
    if (!found.ok()) return found.status();
    if (auto status = emit_array_element_address(
            ctx, target, Reg::edx);
        !status.ok()) {
        return status;
    }
    ctx.emitter.push_r32(Reg::edx);  // 先存元素地址，避免右侧求值改写
    const ValueType element_type = found.value().element_type;
    const std::uint32_t element_size = found.value().element_size;
    if (found.value().element_is_component) {
        // 组件型对象元素整体赋值：8B 浅拷贝 {obj,unit}（ECL 实测），
        // 不构造/析构目标旧对象，也不深拷贝/释放源。
        if (auto status = emit_component_source_pair(
                ctx, value_id, found.value().element_type_code);
            !status.ok()) {
            return status;
        }
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 8));  // 元素地址
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
        ctx.emitter.mov_mem_r32(mem(Reg::edx, 4), Reg::eax);
        ctx.emitter.add_r32_imm32(Reg::esp, 12);
        return {};
    }
    if (element_type == ValueType::Variant) {
        // B106 缺陷 A：Variant 元素赋值。ECL OBJ（tmp/b106/vleaka）对 owned
        // 临时源**不做 VariantCopy**，而是 Clear/Free 旧元素后直接安装源块
        // （转移）；借用源才 clone-new(VariantCopy) → clear-old → free-old
        // → install。自赋值安全：转移源是全新临时块，与旧元素别名时跳过
        // 释放（防御）。
        if (auto status = emit_expr(ctx, value_id, 0); !status.ok()) {
            return status;
        }
        const bool source_owned = ctx.expr_variant_owned;
        if (!source_owned) {
            emit_variant_copy_new_from(ctx, Reg::eax);  // 借用源：克隆
        }
        ctx.emitter.push_r32(Reg::eax);           // 新块/源块
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));  // 元素地址
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::edx));     // 旧元素块
        if (source_owned) {
            const LabelId same = ctx.emitter.create_label();
            ctx.emitter.cmp_r32_mem(Reg::ecx, mem(Reg::esp));
            ctx.emitter.jcc_label(Condition::e, same);
            emit_variant_clear_free(ctx, Reg::ecx);
            ctx.emitter.bind_label(same);
        } else {
            emit_variant_clear_free(ctx, Reg::ecx);
        }
        ctx.emitter.pop_r32(Reg::eax);            // 新块/源块
        ctx.emitter.pop_r32(Reg::edx);            // 元素地址
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
        return {};
    }
    if (element_type == ValueType::Object) {
        // 内建 `对象` 元素赋值：源为 Owned 库临时块时**转移**（清旧+安装），
        // 否则 ObjCopy 克隆新块（AddRef）再清旧元素块、安装（ECL §1.2）。
        if (auto status = emit_expr(ctx, value_id, 0); !status.ok()) {
            return status;
        }
        const bool source_owned = ctx.expr_object_owner == ObjectOwner::Owned;
        if (!source_owned) {
            emit_object_copy_new_from(ctx, Reg::eax);
        }
        ctx.emitter.push_r32(Reg::eax);                       // 新块/源块
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));  // 元素地址
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::edx));     // 旧元素块
        const LabelId skip_free = ctx.emitter.create_label();
        ctx.emitter.cmp_r32_mem(Reg::ecx, mem(Reg::esp));     // 旧 == 新？
        ctx.emitter.jcc_label(Condition::e, skip_free);
        emit_object_clear_free(ctx, Reg::ecx);
        ctx.emitter.bind_label(skip_free);
        ctx.emitter.pop_r32(Reg::eax);                        // 新块/源块
        ctx.emitter.pop_r32(Reg::edx);                        // 元素地址
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
        return {};
    }
    // 字节集元素 + 字面量数组：必须按字节集字面量发射（econst、元素按
    // 数值截断）。普通 emit_expr 在目标未知时会把 `{1,2}` 发射成 .rdata
    // 的 __ecxx_arr_* 块；两者 1 维布局碰巧相同，但 .rdata 不受 _krnl_MFree
    // 常量保护区覆盖，逐元素释放会破坏堆（实测 STATUS_HEAP_CORRUPTION）。
    const ast::Expr* value_expr = ast::expr_at(ctx.program, value_id);
    const bool binary_literal =
        element_type == ValueType::Binary && value_expr != nullptr &&
        value_expr->kind == ast::ExprKind::Array;
    // 结构数组元素目标 `arr[i] ＝ 多项选择(idx, g1, g2)`：先按索引选出
    // 分支块指针（借用），跳过普通 emit_expr（它把 CallExpr 当未实现）。
    // infer_expr 填充 memo，让下方 value_type 推断为 Struct；随后结构元素
    // 分支按 clone-new → 析构旧元素 → 安装处理。
    const bool struct_choose =
        found.value().element_is_struct && is_choose_call(ctx, value_expr);
    bool value_all = false;  // R13-1：右值是运行期 ALL（三寄存器）
    bool text_all_value = false;  // ALL 右值已按文本消费者处理
    if (struct_choose) {
        auto layout = choose_struct_layout(ctx, *value_expr);
        if (!layout.ok()) return layout.status();
        if (layout.value() != found.value().element_struct) {
            return common::Status::failure(kChooseBranchTypeMismatch);
        }
        if (auto inferred = infer_expr(ctx, value_id, 0); !inferred.ok()) {
            return inferred.status();
        }
        if (auto status = emit_struct_choose_address(ctx, *value_expr);
            !status.ok()) {
            return status;
        }
        ctx.expr_struct_owner = StructOwner::Borrowed;
    } else if (binary_literal) {
        if (auto status = emit_byteset_literal(ctx, *value_expr);
            !status.ok()) {
            return status;
        }
    } else {
        if (auto status = emit_expr(ctx, value_id, 0); !status.ok()) {
            return status;
        }
        // R13-1（R12-N5 §2.2）：通用型右值写入数组元素。文本/字节集元素
        // 只做 dt 检查后直接转移指针（ECL 不深拷贝）；常量/空字面量的
        // econst 指针直接存，借用变量（662 内联的 all_owned=false）才深拷贝。
        // 数值元素在下方按元素宽度做完整 dt 分派。
        value_all = ctx.expr_all_valid;
        if (value_all && element_type == ValueType::Text) {
            const bool owned = ctx.expr_all_owned;
            const TextOwner prior = ctx.expr_owner;
            emit_all_check_text(ctx);
            ctx.expr_owner = owned ? TextOwner::Owned
                                   : (prior != TextOwner::None
                                          ? prior
                                          : TextOwner::Borrowed);
            ctx.expr_bin_owner = BinOwner::None;
            ctx.expr_all_valid = false;
            ctx.expr_all_owned = false;
            text_all_value = true;
        } else if (value_all && element_type == ValueType::Binary) {
            const bool owned = ctx.expr_all_owned;
            const BinOwner prior = ctx.expr_bin_owner;
            emit_all_as_byteset(ctx);
            // 662 常量源（econst 块）直接存指针；借用源则深拷贝。
            if (!owned && prior == BinOwner::Const) {
                ctx.expr_bin_owner = BinOwner::Const;
            }
        }
    }
    const ValueType value_type =
        binary_literal ? ValueType::Binary : type_of(ctx, value_id);
    // W20c2（本批）：类元素数组单元素赋值。ECL 实测语义：先析构目标旧
    // 元素对象（调用其 `_销毁`），再深拷贝源对象字段并按值写入，不重新
    // 调用元素 `_初始化`；源/目标互不影响。自赋值（arr[i] = arr[i]）在
    // 析构前完成克隆，安全。
    if (found.value().element_is_class) {
        const ClassLayout* element = found.value().element_class;
        if (element == nullptr) {
            return common::Status::failure(
                "codegen: 类元素数组缺少元素布局");
        }
        auto source_code = expression_type_code(ctx, value_id, 0);
        const ClassLayout* source_class =
            source_code.ok() ? ctx.data_layout.find_class(source_code.value())
                             : nullptr;
        // C22-3-A：继承协变（与 加入成员 一致）。ECL 接受派生类对象写入
        // 基类元素数组，克隆按源运行期类布局/类编号分派（R22-R1 §2.4）。
        if (source_class == nullptr ||
            !source_class->derived_from(element->type_code)) {
            return common::Status::failure(
                "codegen: 类元素数组元素赋值需要同类型或派生类对象值"
                "（目标 \"" +
                std::string(ast::string_at(ctx.program, element->name)) +
                "\"）");
        }
        // C22-3-C：Owned 类临时源（库/方法返回的新克隆块）**直接转移**到
        // 元素槽，不再克隆源（ECL OBJ 0x17c–0x19e：析构旧元素 → MFree 旧块
        // → 安装临时块）；非 Owned 源保持 clone-new 深拷贝。与
        // emit_class_assign_indirect 的 source_owned 路径一致。
        const bool source_owned =
            ctx.expr_class_owner == ClassOwner::Owned;
        ctx.emitter.push_r32(Reg::eax);  // [esp]=源对象块，+4=元素槽地址
        if (!source_owned) {
            if (auto status = emit_clone_class_element_eax(ctx, *element);
                !status.ok()) {
                return status;
            }
        }
        ctx.emitter.push_r32(Reg::eax);  // [esp]=新块（Owned 时即源块）
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 8));  // 元素槽
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::edx));     // 旧对象块
        ctx.emitter.push_r32(Reg::ecx);
        // 栈：[esp]=旧块，+4=新块，+8=源块，+12=元素槽。
        const LabelId no_old = ctx.emitter.create_label();
        ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
        ctx.emitter.jcc_label(Condition::e, no_old);
        if (source_owned) {
            // 自赋值防御：旧块即源临时块时安装同一块，不得析构。
            ctx.emitter.cmp_r32_mem(Reg::ecx, mem(Reg::esp, 8));
            ctx.emitter.jcc_label(Condition::e, no_old);
        }
        if (auto status = emit_destroy_class_element_block(
                ctx, *element, Reg::ecx);
            !status.ok()) {
            return status;
        }
        ctx.emitter.bind_label(no_old);
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 12));  // 元素槽
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));   // 新块
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
        ctx.emitter.add_r32_imm32(Reg::esp, 16);
        return {};
    }
    // D25：结构数组元素整值赋值 = 深拷贝（ECL 实测：改源不影响目标）。
    // 先克隆源到新元素块，再递归析构目标旧元素块，最后安装新块。
    if (found.value().element_is_struct) {
        if (value_type != ValueType::Struct ||
            found.value().element_struct == nullptr) {
            return common::Status::failure(
                "codegen: 结构数组元素赋值需要同类型结构值");
        }
        const StructLayout& element = *found.value().element_struct;
        const StructOwner source_owner = ctx.expr_struct_owner;
        ctx.emitter.push_r32(Reg::eax);  // [esp]=源块，+4=元素槽
        if (source_owner != StructOwner::Owned) {
            // 借用/常量源必须得到独立副本：clone-new 深拷贝 → 析构旧元素
            // 块 → 安装新块（D25）。
            if (auto status = emit_clone_struct_element_eax(ctx, element);
                !status.ok()) {
                return status;
            }
            ctx.emitter.push_r32(Reg::eax);  // [esp]=新块，+4=源块，+8=槽
            ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 8));
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::edx));
            ctx.emitter.push_r32(Reg::ecx);  // 旧块
            // 栈：[esp]=旧块，+4=新块，+8=源块，+12=元素槽。
            const LabelId no_old = ctx.emitter.create_label();
            ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
            ctx.emitter.jcc_label(Condition::e, no_old);
            if (auto status = emit_destroy_struct_element_block(
                    ctx, element, Reg::ecx);
                !status.ok()) {
                return status;
            }
            ctx.emitter.bind_label(no_old);
            ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 12));  // 槽
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));   // 新块
            ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
            ctx.emitter.add_r32_imm32(Reg::esp, 16);
            return {};
        }
        // C24-3：Owned 临时结构块（用户/库结构返回等）直接转移所有权，
        // 与类元素分支（上方 source_owned）同形，ECL OBJ 0x2C6–0x31D：
        // 析构目标旧元素块 → 安装源块；不克隆源、不析构源字段、不单独
        // MFree 源块。自赋值防御：旧块即源块时跳过析构。
        ctx.emitter.push_r32(Reg::eax);  // [esp]=new(=源),+4=源,+8=元素槽
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 8));
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::edx));  // 旧块
        ctx.emitter.push_r32(Reg::ecx);
        // 栈：[esp]=旧块，+4=new(源)，+8=源块，+12=元素槽。
        const LabelId no_old = ctx.emitter.create_label();
        ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
        ctx.emitter.jcc_label(Condition::e, no_old);
        ctx.emitter.cmp_r32_mem(Reg::ecx, mem(Reg::esp, 8));
        ctx.emitter.jcc_label(Condition::e, no_old);
        if (auto status = emit_destroy_struct_element_block(
                ctx, element, Reg::ecx);
            !status.ok()) {
            return status;
        }
        ctx.emitter.bind_label(no_old);
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 12));  // 元素槽
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));   // 源块
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
        ctx.emitter.add_r32_imm32(Reg::esp, 16);
        ctx.expr_struct_owner = StructOwner::None;
        return {};
    }
    // W35a/W20b1：文本/字节集数组元素按右值所有权写元素槽：
    //   Const 直接存指针、Borrowed 深拷贝、Owned 转移；
    // 覆盖前一律释放元素旧值（ECL §3.6：MFree 自身跳过 NULL/const/econst，
    // 因此定长栈块/动态堆块/econst 空头都无需运行期分支）。
    if (element_type == ValueType::Text) {
        // 662（或 ALL 库返回）的静态占位类型是 Int；text_all_value 标记
        // 该右值已按文本消费者处理，借用源仍需深拷贝。
        if ((value_type == ValueType::Text || text_all_value) &&
            ctx.expr_owner == TextOwner::Borrowed) {
            emit_text_deep_copy_eax(ctx);
        }
        ctx.emitter.push_r32(Reg::eax);  // 新值
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));  // 元素地址
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));     // 旧值
        emit_text_free_eax(ctx);
        ctx.emitter.pop_r32(Reg::eax);   // 新值
        ctx.emitter.pop_r32(Reg::edx);   // 元素地址
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
        return {};
    }
    if (element_type == ValueType::Binary) {
        // 字节集元素必须独占自己的块：Borrowed 深拷贝；Const 不能直接存。
        // 数值字面量数组在目标未知时可能被发射成 .rdata 的 __ecxx_arr_* 块，
        // 该块不在 econst 常量保护区，元素退出逐元素 MFree 时会破坏堆
        //（实测 STATUS_HEAP_CORRUPTION）。因此只有 Owned 才转移，其余深拷贝。
        // C10-3：通用型右值（emit_all_as_byteset 后 owner 已按所有权设定）
        // 与普通字节集值同一规则：Owned 转移，其余深拷贝。R13-1：662
        // 常量源的 econst 块（value_all + Const）按 ECL 直接存指针。
        if (ctx.expr_bin_owner != BinOwner::Owned &&
            !(value_all && ctx.expr_bin_owner == BinOwner::Const)) {
            emit_bin_deep_copy_eax(ctx);
        }
        ctx.emitter.push_r32(Reg::eax);  // 新块
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));  // 元素地址
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));     // 旧块
        emit_bin_free_eax(ctx);
        ctx.emitter.pop_r32(Reg::eax);   // 新块
        ctx.emitter.pop_r32(Reg::edx);   // 元素地址
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
        return {};
    }
    // R13-1（R12-N5 §2.2 A/G）：通用型右值按元素宽度完整 dt 分派——Byte
    // and 0xff、Short cwde、Int 低 32 位、Float fld dword、Double fld
    // qword、Long fild qword。不能把 ALL 的 Int 占位直写。
    //
    // 注意：ALL 三寄存器仍在 EAX/EDX/ECX，元素地址还压在栈顶；**不能**先
    // `pop edx`，否则会毁掉 Double/Long 的 hi。分派完成后才取回地址（此时
    // 用 ECX 暂存，避免覆盖 EDX:EAX 结果）。
    if (value_all) {
        ValueType store_type = ValueType::Int;
        if (element_type == ValueType::Float) {
            emit_all_to_scalar(ctx, ValueType::Float);
            store_type = ValueType::Float;
        } else if (element_type == ValueType::Long) {
            emit_all_to_scalar(ctx, ValueType::Long);
            store_type = ValueType::Long;
        } else if (element_type == ValueType::Double || element_size == 8) {
            emit_all_to_scalar(ctx, ValueType::Double);
            store_type = ValueType::Double;
        } else {
            emit_all_to_scalar(ctx, ValueType::Int);
        }
        ctx.emitter.pop_r32(Reg::ecx);  // 元素地址
        if (element_type == ValueType::Float) {
            emit_value_to_float(ctx, store_type);
            ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
        } else if (element_type == ValueType::Long) {
            emit_value_to_long(ctx, store_type);
            ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
            ctx.emitter.mov_mem_r32(mem(Reg::ecx, 4), Reg::edx);
        } else if (element_size == 8) {
            emit_value_to_double(ctx, store_type);
            ctx.emitter.fld_st(0);
            ctx.emitter.fstp_mem64(mem(Reg::ecx));
            ctx.emitter.fstp_st(0);
        } else {
            emit_value_to_int(ctx, store_type);
            emit_array_element_store_int(ctx, found.value(), Reg::ecx);
        }
        ctx.expr_all_valid = false;
        ctx.expr_all_owned = false;
        return {};
    }
    if (element_type == ValueType::Statement) {
        // C90-1a：语句型数组元素写满 8B（EDX:EAX）。元素地址仍压在栈顶，
        // 用 ecx 接收，避免 pop 到 edx 破坏高 dword。
        if (value_all) {
            return common::Status::failure(
                "codegen: 语句型数组元素不能接收通用型值（ECL 1.2.5.7 "
                "语句型↔通用型 ABI 有缺陷，不复刻）");
        }
        if (auto status = emit_value_to_statement(ctx, value_type);
            !status.ok()) {
            return status;
        }
        ctx.emitter.pop_r32(Reg::ecx);
        ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
        ctx.emitter.mov_mem_r32(mem(Reg::ecx, 4), Reg::edx);
        return {};
    }
    const ValueType store_type = value_type;
    if (element_type == ValueType::Long) {
        // 长整数元素：EDX:EAX 8B 直写。元素地址还压在栈顶，**不能**先
        // pop 到 edx（会毁掉 Long 高半）；转换完成后取回到 ecx 再写。
        emit_value_to_long(ctx, store_type);
        ctx.emitter.pop_r32(Reg::ecx);
        ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
        ctx.emitter.mov_mem_r32(mem(Reg::ecx, 4), Reg::edx);
        return {};
    }
    ctx.emitter.pop_r32(Reg::edx);
    if (element_type == ValueType::Float) {
        // 小数元素：float32 位直写 4B 槽（ECL 4B 元素宽）。
        emit_value_to_float(ctx, store_type);
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    } else if (element_size == 8) {
        // 8B 元素走 x87（双精度/日期；窄元素不会到这里）。
        emit_value_to_double(ctx, store_type);
        ctx.emitter.fld_st(0);
        ctx.emitter.fstp_mem64(mem(Reg::edx));
        ctx.emitter.fstp_st(0);  // 赋值语句丢弃结果
    } else {
        emit_value_to_int(ctx, store_type);
        emit_array_element_store_int(ctx, found.value(), Reg::edx);
    }
    return {};
}

// W20c4：字节集整值赋值（值语义，顺序固定）：
//   求源 → 深拷贝进新堆块 → 释放 owned 源临时 → （可选）释放目标旧块 → 写回。
// 先深拷贝保证 `b ＝ b` 正确；Owned 源释放前与目标旧块做别名比较，避免
// “库把入参块原样返回”时重复释放。
// 目标旧块只在普通变量/参考参数上释放；结构/类字节集成员尚未做整值深拷贝
//（结构整体赋值仍是浅拷贝），保守跳过，泄漏/共享风险记入 backlog。
common::Status emit_byteset_assign(Context& ctx, ast::ExprId target_id,
                                   ast::ExprId value_id) {
    const ast::Expr* value = ast::expr_at(ctx.program, value_id);
    if (value == nullptr) {
        return common::Status::failure(
            "codegen: byteset assignment value is missing");
    }
    if (value->kind == ast::ExprKind::Array) {
        if (auto status = emit_byteset_literal(ctx, *value); !status.ok()) {
            return status;
        }
    } else if (is_byteset_context_value(ctx, value_id)) {
        if (auto status = emit_byteset_context_value(ctx, value_id);
            !status.ok()) {
            return status;
        }
    } else {
        auto type = infer_expr(ctx, value_id, 0);
        if (!type.ok()) return type.status();
        // C10-3：通用型（ALL）右值可赋给字节集左值（ECL 源码级接受；
        // p29 OBJ：`cmp ecx,0x80000005; je ok; MReportError(5,…)`）。
        const bool all_source = expr_is_all_type(ctx, value_id);
        if (type.value() != ValueType::Binary && !all_source) {
            return common::Status::failure(
                "codegen: byteset assignment requires a byteset value "
                "(inferred " +
                std::string(value_type_label(type.value())) + ", value kind " +
                ast::expr_kind_name(value->kind) + ")");
        }
        if (auto status = emit_expr(ctx, value_id, 0); !status.ok()) {
            return status;
        }
        if (ctx.expr_all_valid) {
            emit_all_as_byteset(ctx);
        } else if (all_source && ctx.expr_bin_owner == BinOwner::None) {
            // 静态 ALL 但无运行期三寄存器（通用型变量/成员读取：ECL 10051
            // 已禁止所有写入路径，p33a/b/c 实测，该形态不可达）——按
            // “裸 4B 块指针 + 借用”容错，不发射 MReportError。内联运算符
            // （`相加` 等）已由 emit_bin_concat_expr 置 Owned，保持不动，
            // 否则会丢失临时块的释放（泄漏）。
            ctx.expr_bin_owner = BinOwner::Borrowed;
        }
    }
    const BinOwner owner = ctx.expr_bin_owner;
    ensure_bin_copy_helper(ctx);
    ctx.emitter.push_r32(Reg::eax);  // 保留源块（[esp]）
    ctx.emitter.push_r32(Reg::eax);  // copy helper 实参
    ctx.emitter.call_label(ctx.bin_copy_helper);
    ctx.emitter.add_r32_imm32(Reg::esp, 4);  // eax = 新拷贝，[esp] = 源
    auto target = resolve_lvalue(ctx, target_id);
    if (!target.ok()) {
        return target.status();
    }
    const LValue& lvalue = target.value();
    // W20c：结构/类字节集成员同样先释放旧块再写新块（ECL §4.1）。成员的
    // 旧值只可能是 NULL 或本程序深拷贝出的堆块，MFree 可安全处理常量。
    const bool free_old = !lvalue.is_struct && !lvalue.is_array;
    if (auto status = emit_store_bin_eax(ctx, target_id,
                                         owner == BinOwner::Owned, free_old);
        !status.ok()) {
        return status;
    }
    ctx.emitter.pop_r32(Reg::ecx);  // 源块
    if (owner == BinOwner::Owned) {
        ctx.emitter.mov_r32_r32(Reg::eax, Reg::ecx);
        emit_bin_free_eax(ctx);
    }
    ctx.expr_bin_owner = BinOwner::None;
    return {};
}

// W20c4：b[i] ＝ 整数：写低 8 位。
common::Status emit_assign_byteset_element(Context& ctx,
                                           const ast::Expr& target,
                                           ast::ExprId value_id) {
    if (auto status = emit_byteset_element_address(
            ctx, target, Reg::edx);
        !status.ok()) {
        return status;
    }
    ctx.emitter.push_r32(Reg::edx);
    if (auto status = emit_expr(ctx, value_id, 0); !status.ok()) {
        return status;
    }
    emit_value_to_int(ctx, type_of(ctx, value_id));
    ctx.emitter.pop_r32(Reg::edx);
    ctx.emitter.mov_m8_r8(mem(Reg::edx), Reg8::al);
    return {};
}

// W20c2d：把 source_reg 指向的类对象深拷贝到 temp_reg 临时块（已分配，
// 尺寸为静态目标类的 storage_size）。按源对象 +0 运行期类编号分派，
// 复制实际类字段并递归克隆拥有型字段（文本/字节集/数组/嵌套类）。
common::Status emit_class_clone_to(Context& ctx,
                                   const ClassLayout& source_class,
                                   Reg temp_reg, Reg source_reg) {
    struct Branch {
        const ClassLayout* cls = nullptr;
        LabelId label = 0;
    };
    std::vector<Branch> branches;
    branches.push_back(Branch{&source_class, ctx.emitter.create_label()});
    for (const ClassLayout& candidate : ctx.data_layout.classes) {
        if (candidate.type_code == source_class.type_code) continue;
        if (!candidate.derived_from(source_class.type_code)) continue;
        branches.push_back(Branch{&candidate, ctx.emitter.create_label()});
    }
    X86Emitter& e = ctx.emitter;
    const LabelId cloned = e.create_label();
    e.push_r32(temp_reg);
    e.push_r32(source_reg);  // 栈：[esp]=源对象，+4=临时块
    e.mov_r32_mem(Reg::ecx, mem(Reg::esp));
    e.mov_r32_mem(Reg::ecx, mem(Reg::ecx));  // 运行期类编号
    for (std::size_t i = 1; i < branches.size(); ++i) {
        emit_class_identity_cmp(ctx, Reg::ecx, *branches[i].cls);
        e.jcc_label(Condition::e, branches[i].label);
    }
    // 未命中：按静态源类兜底。
    e.jmp_label(branches[0].label);
    for (const Branch& branch : branches) {
        e.bind_label(branch.label);
        e.push_r32(Reg::ebx);
        e.push_r32(Reg::esi);
        // 栈：esi_old、ebx_old、源对象、临时块。
        e.mov_r32_mem(Reg::esi, mem(Reg::esp, 8));
        e.mov_r32_mem(Reg::ebx, mem(Reg::esp, 12));
        e.mov_r32_r32(Reg::edx, Reg::ebx);
        e.mov_r32_r32(Reg::eax, Reg::esi);
        emit_struct_copy(ctx, branch.cls->size);
        std::vector<std::uint32_t> clone_path;
        if (auto status = emit_owned_fields_clone_fields(
                ctx, branch.cls->fields, 0, clone_path);
            !status.ok()) {
            return status;
        }
        e.pop_r32(Reg::esi);
        e.pop_r32(Reg::ebx);
        e.jmp_label(cloned);
    }
    e.bind_label(cloned);
    e.add_r32_imm32(Reg::esp, 8);
    return {};
}

// W20c2d：按运行期类编号析构 ptr_reg 指向的对象：先按派生 → 基调用
// `_销毁` 链，再递归释放该实际类的拥有型字段；**不释放对象块本身**
//（调用方可能复用该块安装新值，或随后自行 MFree）。ptr_reg 可为 eax。
common::Status emit_class_runtime_destroy_ptr(Context& ctx,
                                              const ClassLayout& static_cls,
                                              Reg ptr_reg) {
    struct Branch {
        const ClassLayout* cls = nullptr;
        LabelId label = 0;
    };
    std::vector<Branch> branches;
    branches.push_back(Branch{&static_cls, ctx.emitter.create_label()});
    const bool static_owned =
        class_hierarchy_has_owned_fields(ctx, static_cls);
    for (const ClassLayout& candidate : ctx.data_layout.classes) {
        if (candidate.type_code == static_cls.type_code) continue;
        if (!candidate.derived_from(static_cls.type_code)) continue;
        if (!class_hierarchy_has_owned_fields(ctx, candidate) &&
            !class_hierarchy_has_dtor(ctx, candidate)) {
            continue;
        }
        branches.push_back(
            Branch{&candidate, ctx.emitter.create_label()});
    }
    X86Emitter& e = ctx.emitter;
    const LabelId done = e.create_label();
    e.push_r32(ptr_reg);  // [esp] = 对象块
    e.mov_r32_mem(Reg::eax, mem(Reg::esp));
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, done);
    e.mov_r32_mem(Reg::ecx, mem(Reg::eax));
    for (std::size_t i = 1; i < branches.size(); ++i) {
        emit_class_identity_cmp(ctx, Reg::ecx, *branches[i].cls);
        e.jcc_label(Condition::e, branches[i].label);
    }
    e.jmp_label(branches[0].label);
    for (const Branch& branch : branches) {
        e.bind_label(branch.label);
        for (const ClassLayout* item : class_dtor_lineage(ctx, *branch.cls)) {
            if (item->dtor_tag == 0) continue;
            e.mov_r32_mem(Reg::eax, mem(Reg::esp));
            if (auto status = emit_class_lifecycle_call_ptr(
                    ctx, item->dtor_tag, Reg::eax, false);
                !status.ok()) {
                return status;
            }
        }
        if (branch.cls == &static_cls ? static_owned
                                      : class_hierarchy_has_owned_fields(
                                            ctx, *branch.cls)) {
            e.mov_r32_mem(Reg::eax, mem(Reg::esp));
            if (auto status = emit_owned_fields_destroy_ptr(
                    ctx, branch.cls->fields, Reg::eax);
                !status.ok()) {
                return status;
            }
        }
        e.jmp_label(done);
    }
    e.bind_label(done);
    e.add_r32_imm32(Reg::esp, 4);
    return {};
}

// W20c2（本批）：销毁 EAX 中 owned 类对象块（可空）：按运行期类编号
// 调用 `_销毁` 链、释放拥有型字段，再 _krnl_MFree 块本身。ECL 实测：
// 类返回值作为语句/临时实参丢弃时同样触发 `_销毁`。
common::Status emit_class_assign_indirect(
    Context& ctx, ast::ExprId target_id, ast::ExprId value_id,
    const ClassLayout& target_class, const ClassLayout& source_class) {
    // B27-R3：662 透明解包（借用源不得进入临时对象销毁路径）。
    value_id = transparent_clone_const_arg(ctx, value_id);
    if (auto status = validate_member_arrays_copy(ctx, target_class.fields);
        !status.ok()) {
        return status;
    }
    if (auto status = validate_member_arrays_copy(ctx, source_class.fields);
        !status.ok()) {
        return status;
    }
    const ast::Expr* value_expr = ast::expr_at(ctx.program, value_id);
    const bool choose = is_choose_call(ctx, value_expr);
    if (choose) {
        // 多项选择选中一个借用对象指针；现有 clone-new 会克隆该对象。
        if (auto status = emit_class_choose_address(ctx, *value_expr);
            !status.ok()) {
            return status;
        }
    } else if (auto status = emit_expr(ctx, value_id, 0); !status.ok()) {
        return status;
    }
    // class-model 2a C2：owned 类返回值已是新克隆块，直接充当临时块并
    // 安装到目标槽，避免二次克隆；安装后临时块归目标所有，不得 MFree
    // （否则目标悬空）。多项选择分支是借用，绝不能按 owned 转移。
    const bool source_owned =
        !choose && ctx.expr_class_owner == ClassOwner::Owned;
    ctx.emitter.push_r32(Reg::eax);  // [esp] = 源对象
    if (auto status = emit_lvalue_address(ctx, target_id, Reg::eax);
        !status.ok()) {
        return status;
    }
    ctx.emitter.push_r32(Reg::eax);  // 栈：[esp]=目标槽，+4=源对象
    X86Emitter& e = ctx.emitter;
    const LabelId done = e.create_label();
    // 自赋值直接跳过。
    e.mov_r32_mem(Reg::ecx, mem(Reg::esp));
    e.mov_r32_mem(Reg::ecx, mem(Reg::ecx));
    e.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));
    e.cmp_r32_r32(Reg::ecx, Reg::edx);
    e.jcc_label(Condition::e, done);
    // 1) 临时块 + 按源运行期类深拷贝。
    if (source_owned) {
        e.push_r32(Reg::edx);  // 栈：[esp]=临时块(=源)，+4=目标槽，+8=源
    } else {
        e.push_imm32(target_class.storage_size);
        emit_heap_call(ctx, "_krnl_MMalloc");
        e.add_r32_imm32(Reg::esp, 4);
        e.push_r32(Reg::eax);  // 栈：[esp]=临时块，+4=目标槽，+8=源对象
        e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 8));
        if (auto status = emit_class_clone_to(ctx, source_class, Reg::eax,
                                              Reg::ecx);
            !status.ok()) {
            return status;
        }
    }
    // 2) 析构目标旧对象（只析构内容，块本身随后释放）。
    e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
    e.mov_r32_mem(Reg::eax, mem(Reg::eax));
    if (auto status = emit_class_runtime_destroy_ptr(ctx, target_class,
                                                     Reg::eax);
        !status.ok()) {
        return status;
    }
    // 3) 安装新块（class-model 2a C2）：ECL 实测整体赋值更换对象地址——
    //    旧块析构后 MFree（非空），目标槽直接写临时块指针；临时块所有权
    //    转移给目标，不再整块复制/不释放临时块。
    {
        const LabelId no_old = e.create_label();
        e.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));  // 目标槽地址
        e.mov_r32_mem(Reg::eax, mem(Reg::edx));     // 旧对象块
        e.test_r32_r32(Reg::eax, Reg::eax);
        e.jcc_label(Condition::e, no_old);
        e.push_r32(Reg::eax);
        emit_heap_call(ctx, "_krnl_MFree");
        e.add_r32_imm32(Reg::esp, 4);
        e.bind_label(no_old);
    }
    e.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));  // 重载目标槽地址
    e.mov_r32_mem(Reg::eax, mem(Reg::esp));     // 临时块（新对象）
    e.mov_mem_r32(mem(Reg::edx), Reg::eax);
    e.add_r32_imm32(Reg::esp, 4);  // 丢弃临时块槽
    e.bind_label(done);
    e.add_r32_imm32(Reg::esp, 8);  // 丢弃目标槽 + 源对象
    ++ctx.struct_copies;
    return {};
}

// W20c2b：类整体赋值（值语义）。
// ECL 实测顺序：clone-new(源) → destroy-old(目标) → MFree-old → 目标槽
// 安装新块；源对象块含 +0 运行期类编号，因此基类型变量可以持有派生对象
// 并保留覆盖派发。局部类变量用栈槽直接寻址；全局/成员/元素类目标走槽
// 地址路径（emit_class_assign_indirect）。
common::Status emit_class_assign(Context& ctx, ast::ExprId target_id,
                                 ast::ExprId value_id) {
    // B27-R3：`d = 复制易包常量(c)` 的 662 透明解包后源类型码才是类 TAG。
    value_id = transparent_clone_const_arg(ctx, value_id);
    const ast::Expr* target_expr = ast::expr_at(ctx.program, target_id);
    const VariableSlot* slot = nullptr;
    const ClassLayout* target_class = nullptr;
    if (target_expr != nullptr &&
        target_expr->kind == ast::ExprKind::RefExpr) {
        const ast::Ref* target_ref =
            ast::ref_at(ctx.program, target_expr->ref);
        if (target_ref == nullptr ||
            target_ref->kind != ast::RefKind::Variable) {
            return common::Status::failure(
                "codegen: class assignment target must be a variable");
        }
        if (const VariableSlot* found = find_slot(ctx, target_ref->tag);
            found != nullptr && found->is_class) {
            slot = found;
            target_class = ctx.data_layout.find_class(found->class_type);
        } else if (const DataVariable* data =
                       find_data(ctx, target_ref->tag);
                   data != nullptr && data->is_class) {
            target_class =
                ctx.data_layout.find_class(data->class_type);
        } else if (const StructField* field =
                       find_self_field(ctx, target_ref->tag);
                   field != nullptr && field->is_class) {
            target_class =
                ctx.data_layout.find_class(field->type_code);
        }
    }
    if (target_class == nullptr && target_expr != nullptr &&
        (target_expr->kind == ast::ExprKind::RefExpr ||
         target_expr->kind == ast::ExprKind::Member)) {
        auto target_code = expression_type_code(ctx, target_id, 0);
        if (target_code.ok()) {
            target_class =
                ctx.data_layout.find_class(target_code.value());
        }
    }
    if (target_class == nullptr) {
        return common::Status::failure(
            "codegen: class assignment target has no layout");
    }
    const ast::Expr* value_expr = ast::expr_at(ctx.program, value_id);
    const bool choose = is_choose_call(ctx, value_expr);
    const ClassLayout* source_class = nullptr;
    if (choose) {
        // 每个分支必须是目标类或其派生类；返回静态目标类，让
        // emit_class_clone_to 按运行期类编号覆盖整棵派生树。
        auto selected =
            choose_class_layout(ctx, *value_expr, *target_class);
        if (!selected.ok()) return selected.status();
        source_class = selected.value();
    } else {
        auto value_code = expression_type_code(ctx, value_id, 0);
        if (!value_code.ok()) return value_code.status();
        source_class = ctx.data_layout.find_class(value_code.value());
        if (source_class == nullptr) {
            return common::Status::failure(
                "codegen: class assignment source is not a class");
        }
        if (source_class->type_code != target_class->type_code &&
            !source_class->derived_from(target_class->type_code)) {
            return common::Status::failure(
                "codegen: cannot assign class \"" +
                std::string(ast::string_at(ctx.program, source_class->name)) +
                "\" to \"" +
                std::string(ast::string_at(ctx.program, target_class->name)) +
                "\"");
        }
    }
    if (slot == nullptr || slot->is_class_param) {
        // W20c2d：全局/程序集类变量、结构/类内类字段、类元素目标。
        // W20c2（本批）：类参数目标的“对象指针槽地址”是 [ebp+disp]，
        // 与间接目标一样走 emit_lvalue_address。
        return emit_class_assign_indirect(ctx, target_id, value_id,
                                          *target_class, *source_class);
    }
    // W20b2 阶段 2a：类整体赋值 = 按运行期类编号析构目标 → 释放目标数组
    // → 裸拷贝 → 按源类字段递归克隆源数组。动态/不支持元素仍报错。
    if (auto status = validate_member_arrays_copy(
            ctx, target_class->fields);
        !status.ok()) {
        return status;
    }
    if (auto status = validate_member_arrays_copy(
            ctx, source_class->fields);
        !status.ok()) {
        return status;
    }

    if (choose) {
        if (auto status = emit_class_choose_address(ctx, *value_expr);
            !status.ok()) {
            return status;
        }
    } else if (auto status = emit_expr(ctx, value_id, 0); !status.ok()) {
        return status;
    }
    // W20c2（本批）：owned 类返回值已是新克隆块，直接充当临时块，避免
    // 二次克隆并防止源块泄漏；安装后只释放临时块本身（字段所有权转移）。
    // 多项选择分支是借用，保持 ClassOwner::None 语义。
    const bool source_owned =
        !choose && ctx.expr_class_owner == ClassOwner::Owned;
    ctx.emitter.push_r32(Reg::eax);  // 源对象块指针
    // 自赋值（同一对象指针）直接跳过，避免析构后从已析构对象拷贝。
    const LabelId done = ctx.emitter.create_label();
    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::ebp, slot->disp));
    ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
    ctx.emitter.jcc_label(Condition::e, done);
    // W20c：类整体赋值按 ECL §4.2 的顺序 clone-new → free-old → install。
    // 1) 分配临时块（按目标静态类的最大对象尺寸），克隆源实际类字段。
    if (source_owned) {
        // 栈：[esp]=临时块(=源)，+4=源对象（同一指针）。
        ctx.emitter.push_r32(Reg::eax);
    } else {
        ctx.emitter.push_imm32(target_class->storage_size);
        emit_heap_call(ctx, "_krnl_MMalloc");
        ctx.emitter.add_r32_imm32(Reg::esp, 4);
        ctx.emitter.push_r32(Reg::eax);  // 栈：[esp]=临时块，+4=源对象
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, 4));
        if (auto status = emit_class_clone_to(ctx, *source_class, Reg::eax,
                                              Reg::ecx);
            !status.ok()) {
            return status;
        }
    }
    // 2) 按目标运行期类型析构旧对象并释放其剩余字段。
    if (auto status =
            emit_class_runtime_destructor(ctx, *target_class, *slot);
        !status.ok()) {
        return status;
    }
    if (auto status =
            emit_class_owned_fields_destroy(ctx, *target_class, *slot);
        !status.ok()) {
        return status;
    }
    // 3) 安装新块（class-model 2a C2）：ECL 实测整体赋值更换对象地址——
    //    旧块析构后 MFree（非空），槽直接写临时块指针；临时块所有权转移
    //    给局部变量，不再整块复制/不释放临时块（owned 源块安装后仍有效）。
    {
        const LabelId no_old = ctx.emitter.create_label();
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebp, slot->disp));
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, no_old);
        ctx.emitter.push_r32(Reg::eax);
        emit_heap_call(ctx, "_krnl_MFree");
        ctx.emitter.add_r32_imm32(Reg::esp, 4);
        ctx.emitter.bind_label(no_old);
    }
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));  // 临时块（新对象）
    ctx.emitter.mov_mem_r32(mem(Reg::ebp, slot->disp), Reg::eax);
    ctx.emitter.add_r32_imm32(Reg::esp, 4);  // 丢弃临时块槽
    ctx.emitter.bind_label(done);
    ctx.emitter.add_r32_imm32(Reg::esp, 4);  // 丢弃源对象指针
    ++ctx.struct_copies;
    return {};
}

// W35a：把 eax 中的文本指针写入目标左值（先释放目标旧值）。
// 旧值可能是 NULL/econst（MFree 内部跳过），因此无需运行期分支。
common::Status emit_store_text_eax(Context& ctx, ast::ExprId target_id) {
    // EPK/模块导出方法的文本形参：目标是“调用方 4B 文本槽地址”。
    // C38-1（4c）：ECL 外部 ABI 下被调方写槽前释放槽内旧值（p11 OBJ：
    // `if (old) MFree(old); [slot]=new`），调用方随后只释放槽当前值。
    // 新旧指针相等时跳过（`s = s` 自赋值不 double-free）；旧值可能是
    // econst/借用串，由 emit_text_free_eax 的 epk-aware `_ecxx_epk_free`
    // / `_krnl_MFree` 门控跳过。
    auto target = resolve_lvalue(ctx, target_id);
    const bool external_slot =
        target.ok() && !target.value().is_global &&
        target.value().slot.text_external_slot;
    ctx.emitter.push_r32(Reg::eax);  // 新值
    if (auto status = emit_lvalue_address(ctx, target_id, Reg::eax);
        !status.ok()) {
        return status;
    }
    if (!external_slot) {
        ctx.emitter.push_r32(Reg::eax);  // 目标地址
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::eax));  // 旧值
        emit_text_free_eax(ctx);
        ctx.emitter.pop_r32(Reg::edx);   // 目标地址
    } else {
        ctx.emitter.mov_r32_r32(Reg::edx, Reg::eax);  // 调用方槽地址
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::edx));  // 槽内旧值
        const LabelId keep = ctx.emitter.create_label();
        ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
        ctx.emitter.jcc_label(Condition::e, keep);  // 旧值 NULL
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));  // 新值
        ctx.emitter.cmp_r32_r32(Reg::ecx, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, keep);  // old == new
        ctx.emitter.push_r32(Reg::edx);             // 保存槽地址
        ctx.emitter.mov_r32_r32(Reg::eax, Reg::ecx);  // 旧值
        emit_text_free_eax(ctx);  // 可能改写 ecx/edx（cdecl）
        ctx.emitter.pop_r32(Reg::edx);
        ctx.emitter.bind_label(keep);
    }
    ctx.emitter.pop_r32(Reg::eax);   // 新值
    ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    return {};
}

// W20c4：把 eax 中的新字节集块写入目标左值（仿文本 emit_store_text_eax）。
// 前置：eax = 新块；[esp] = 源块（仅 protect_source 时读取，用于别名比较）。
// 后置：栈平衡，[esp] 仍为源块（由调用方决定是否释放）。
//   protect_source  源块是 Owned 临时块：若它与目标旧块相同，跳过旧块释放，
//                   留给调用方在写入后释放一次（防 double-free）。
//   free_old        目标旧块是否可安全释放（W20c：结构/类字节集成员也释放）。
common::Status emit_store_bin_eax(Context& ctx, ast::ExprId target_id,
                                  bool protect_source, bool free_old) {
    ctx.emitter.push_r32(Reg::eax);  // 新块
    if (auto status = emit_lvalue_address(ctx, target_id, Reg::eax);
        !status.ok()) {
        return status;
    }
    ctx.emitter.push_r32(Reg::eax);  // 目标地址
    // 栈：[esp] = 目标地址，[esp+4] = 新块，[esp+8] = 源块。
    LabelId skip = 0;
    if (protect_source && free_old) {
        skip = ctx.emitter.create_label();
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, 8));  // 源块
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp));     // 目标地址
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::edx));     // 目标旧块
        ctx.emitter.cmp_r32_r32(Reg::ecx, Reg::edx);
        ctx.emitter.jcc_label(Condition::e, skip);
    }
    if (free_old) {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::eax));  // 旧块
        emit_bin_free_eax(ctx);  // 内部跳过 NULL
    }
    if (skip != 0) ctx.emitter.bind_label(skip);
    ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp));     // 目标地址
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));  // 新块
    ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    ctx.emitter.add_r32_imm32(Reg::esp, 8);  // 弹新块 + 目标地址
    return {};
}

// 取标记组件/取事件组件/取所找到组件 → 目标 8B 窗口单元槽。
//
// ECL 1.2.5.7 实测（Libfn.obj 反汇编 + ECL OBJ）：
//   _krnln_fnGetSpecTagUnit/GetEventUnit/GetFoundUnit(pRet, argc, args)
//   返回 pRet = {obj, unit, typeCode}（COFF 路径），运行期按目标声明类型做
//   `cmp typeCode,<type>; je ok; MReportError(5, methodTag, ecodeOffset)`。
//   LinkImage 路径由 _krnl_MCallKrnlLibCmd 直接返回 eax/edx/ecx 三值。
common::Status emit_unit_result_assign(Context& ctx, ast::ExprId target_id,
                                       const ast::Expr& call,
                                       std::uint32_t type_code) {
    const ast::Ref* ref = ast::ref_at(ctx.program, call.ref);
    if (ref == nullptr) {
        return common::Status::failure(
            "codegen: 窗口单元返回值命令缺少引用");
    }
    ValueType result_type = ValueType::Int;
    // capture_unit_result：调用后 eax=obj / edx=unit / ecx=typeCode。
    if (auto status = emit_library_call(
            ctx, *ref, call.kids, true, &result_type, call.expr_a,
            call.extra, true);
        !status.ok()) {
        return status;
    }
    const std::uint32_t expected = type_code & ~0x20000000u;
    // 保存 obj/unit；类型检查与目标求址都可能改写寄存器。
    ctx.emitter.push_r32(Reg::eax);  // obj
    ctx.emitter.push_r32(Reg::edx);  // unit
    const LabelId ok = ctx.emitter.create_label();
    ctx.emitter.cmp_r32_imm32(Reg::ecx, expected);
    ctx.emitter.jcc_label(Condition::e, ok);
    ctx.emitter.push_imm32(static_cast<std::uint32_t>(ctx.emitter.size()));
    ctx.emitter.push_imm32(ctx.method.tag);
    ctx.emitter.push_imm32(kErrorUnitTypeMismatch);
    emit_extern_call(ctx, "_krnl_MReportError");
    ctx.emitter.add_r32_imm32(Reg::esp, 12);
    ctx.emitter.bind_label(ok);
    if (auto status =
            emit_storage_address(ctx, target_id, Reg::edx, 0);
        !status.ok()) {
        return status;
    }
    ctx.emitter.pop_r32(Reg::ecx);  // unit
    ctx.emitter.mov_mem_r32(mem(Reg::edx, 4), Reg::ecx);
    ctx.emitter.pop_r32(Reg::eax);  // obj
    ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    return {};
}

// `窗口.控件` 对象成员（ECL .e 的 Member(RefExpr 窗口, 控件 TAG)）整体赋值：
// 编译期即可确定 {窗口对象 TAG, 控件 TAG}，按 8B 常量浅拷贝写入目标槽。
common::Status emit_object_ref_assign(Context& ctx, ast::ExprId target_id,
                                      const ObjectRefInfo& object) {
    if (auto status =
            emit_storage_address(ctx, target_id, Reg::eax, 0);
        !status.ok()) {
        return status;
    }
    ctx.emitter.mov_mem_imm32(mem(Reg::eax), object.window_tag);
    ctx.emitter.mov_mem_imm32(mem(Reg::eax, 4), object.unit_tag);
    return {};
}

// 组件型对象整体赋值的源类型码：静态 `窗口.控件`/裸控件对象引用，或
// 组件变量/字段/成员数组元素。分支/源必须是可确定类型码的组件值。
common::Result<std::uint32_t> component_assign_source_type(
    Context& ctx, ast::ExprId id) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) {
        return common::Status::failure(
            "codegen: 组件型对象赋值源表达式缺失");
    }
    if (expr->kind == ast::ExprKind::Member ||
        expr->kind == ast::ExprKind::RefExpr) {
        auto object = object_ref_type_code(ctx, *expr);
        if (object.ok()) return object.value() & ~0x20000000u;
    }
    auto component = component_ref_type_code(ctx, id);
    if (component.ok()) return component.value() & ~0x20000000u;
    return common::Status::failure(
        "codegen: 无法确定组件型对象赋值源的类型（不是组件变量/字段/"
        "数组元素或窗口控件对象）");
}

// ---------- 结构/类 `多项选择` 整体赋值（ECL 1.2.5.7 OBJ 实测） ----------
//
// ECL 把 `多项选择(index, 分支1, …)` 内联为“1 基运行期索引惰性选中一个
// 分支的块/对象指针”，随后走与普通整体赋值相同的 clone-new → 析构旧 →
// 安装路径。分支本身是借用（变量/成员/数组元素），绝不能标 Owned，否则会
// 释放源全局/局部。越界 `MReportError(9, methodTag, ecode_offset)`。
// 见 docs/reference/struct-select-assign-abi.md §3/§5。

namespace {

bool choose_branch_addressable(const ast::Expr* expr) noexcept {
    return expr != nullptr &&
           (expr->kind == ast::ExprKind::RefExpr ||
            expr->kind == ast::ExprKind::Member ||
            expr->kind == ast::ExprKind::Index);
}

common::Status validate_choose_index(Context& ctx, const ast::Expr& call,
                                     std::uint32_t branch_count) {
    if (branch_count == 0) {
        return common::Status::failure(
            "codegen: 多项选择 requires an index and at least one value");
    }
    const ast::ExprId index_id =
        ctx.program.arena.expr_children[call.kids.begin];
    auto index_type = infer_expr(ctx, index_id, 0);
    if (!index_type.ok()) return index_type.status();
    const ValueType kind = index_type.value();
    if (kind != ValueType::Int && kind != ValueType::Bool &&
        kind != ValueType::Float && kind != ValueType::Double) {
        return common::Status::failure(
            "codegen: 多项选择 的索引值参数必须是数值（ECL 10044）");
    }
    if (const auto constant = fold_const_number(ctx.program, index_id);
        constant.has_value()) {
        const double value = *constant;
        if (value != static_cast<double>(static_cast<std::int64_t>(value)) ||
            value < 1.0 || value > static_cast<double>(branch_count)) {
            return common::Status::failure(
                "错误(10085): “多项选择”命令的索引值参数小于一或超出了"
                "所提供参数表范围。");
        }
    }
    return {};
}

}  // namespace

bool is_choose_call(const Context& ctx, const ast::Expr* expr) {
    if (expr == nullptr || expr->kind != ast::ExprKind::CallExpr) return false;
    const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
    if (ref == nullptr || ref->kind != ast::RefKind::Core ||
        ref->tag != kCommandChoose) {
        return false;
    }
    return expr->kids.count >= 2 &&
           expr->kids.begin + expr->kids.count <=
               ctx.program.arena.expr_children.size();
}

common::Result<const StructLayout*> choose_struct_layout(
    Context& ctx, const ast::Expr& call) {
    if (!is_choose_call(ctx, &call)) {
        return common::Status::failure(
            "codegen: 表达式不是 多项选择 调用");
    }
    const std::uint32_t branch_count = call.kids.count - 1;
    if (auto status = validate_choose_index(ctx, call, branch_count);
        !status.ok()) {
        return status;
    }
    const StructLayout* common_layout = nullptr;
    for (std::uint32_t i = 0; i < branch_count; ++i) {
        const ast::ExprId id =
            ctx.program.arena.expr_children[call.kids.begin + i + 1];
        const ast::Expr* branch = ast::expr_at(ctx.program, id);
        if (!choose_branch_addressable(branch)) {
            return common::Status::failure(
                "codegen: 多项选择 结构分支必须是可寻址结构值"
                "（变量/成员/数组元素）；分支 " +
                std::to_string(i + 1) + " 是 " +
                std::string(branch != nullptr
                                ? ast::expr_kind_name(branch->kind)
                                : "缺失表达式"));
        }
        auto code = expression_type_code(ctx, id, 0);
        if (!code.ok()) return code.status();
        const StructLayout* layout =
            ctx.data_layout.find_struct(code.value() & ~0x20000000u);
        if (layout == nullptr) {
            return common::Status::failure(
                "codegen: 多项选择 结构分支不是结构值（分支 " +
                std::to_string(i + 1) + "，类型码 0x" +
                tag_hex(code.value()) + "）");
        }
        if (common_layout == nullptr) {
            common_layout = layout;
        } else if (layout != common_layout) {
            return common::Status::failure(kChooseBranchTypeMismatch);
        }
    }
    return common_layout;
}

bool is_select_call(const Context& ctx, const ast::Expr* expr) {
    if (expr == nullptr || expr->kind != ast::ExprKind::CallExpr) return false;
    const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
    if (ref == nullptr || ref->kind != ast::RefKind::Core ||
        ref->tag != kCommandSelect) {
        return false;
    }
    return expr->kids.count == 3 &&
           expr->kids.begin + expr->kids.count <=
               ctx.program.arena.expr_children.size();
}

common::Result<const StructLayout*> select_struct_layout(
    Context& ctx, const ast::Expr& call) {
    if (!is_select_call(ctx, &call)) {
        return common::Status::failure("codegen: 表达式不是 选择 调用");
    }
    const StructLayout* common_layout = nullptr;
    for (std::uint32_t i = 1; i <= 2; ++i) {
        const ast::ExprId id =
            ctx.program.arena.expr_children[call.kids.begin + i];
        const ast::Expr* branch = ast::expr_at(ctx.program, id);
        if (!choose_branch_addressable(branch)) {
            return common::Status::failure(
                "codegen: 选择 结构分支必须是可寻址结构值"
                "（变量/成员/数组元素）；分支 " +
                std::to_string(i) + " 是 " +
                std::string(branch != nullptr
                                ? ast::expr_kind_name(branch->kind)
                                : "缺失表达式"));
        }
        auto code = expression_type_code(ctx, id, 0);
        if (!code.ok()) return code.status();
        const StructLayout* layout =
            ctx.data_layout.find_struct(code.value() & ~0x20000000u);
        if (layout == nullptr) {
            return common::Status::failure(
                "codegen: 选择 结构分支不是结构值（分支 " +
                std::to_string(i) + "，类型码 0x" + tag_hex(code.value()) +
                "）");
        }
        if (common_layout == nullptr) {
            common_layout = layout;
        } else if (layout != common_layout) {
            return common::Status::failure(kChooseBranchTypeMismatch);
        }
    }
    return common_layout;
}

// `选择(cond, s1, s2)` → EAX = 选中分支的结构块指针（借用，不解引用）。
common::Status emit_struct_select_address(Context& ctx,
                                          const ast::Expr& call) {
    if (!is_select_call(ctx, &call)) {
        return common::Status::failure("codegen: 表达式不是 选择 调用");
    }
    const ast::ExprId cond_id =
        ctx.program.arena.expr_children[call.kids.begin];
    const ast::ExprId true_id =
        ctx.program.arena.expr_children[call.kids.begin + 1];
    const ast::ExprId false_id =
        ctx.program.arena.expr_children[call.kids.begin + 2];
    if (auto status = emit_expr(ctx, cond_id, 0); !status.ok()) {
        return status;
    }
    emit_normalize_bool(ctx, type_of(ctx, cond_id));
    const LabelId pick_false = ctx.emitter.create_label();
    const LabelId done = ctx.emitter.create_label();
    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.jcc_label(Condition::e, pick_false);
    if (auto status = emit_struct_address(ctx, true_id, Reg::eax, 0);
        !status.ok()) {
        return status;
    }
    ctx.emitter.jmp_label(done);
    ctx.emitter.bind_label(pick_false);
    if (auto status = emit_struct_address(ctx, false_id, Reg::eax, 0);
        !status.ok()) {
        return status;
    }
    ctx.emitter.bind_label(done);
    return {};
}

common::Result<const ClassLayout*> choose_class_layout(
    Context& ctx, const ast::Expr& call, const ClassLayout& target) {
    if (!is_choose_call(ctx, &call)) {
        return common::Status::failure(
            "codegen: 表达式不是 多项选择 调用");
    }
    const std::uint32_t branch_count = call.kids.count - 1;
    if (auto status = validate_choose_index(ctx, call, branch_count);
        !status.ok()) {
        return status;
    }
    for (std::uint32_t i = 0; i < branch_count; ++i) {
        const ast::ExprId id =
            ctx.program.arena.expr_children[call.kids.begin + i + 1];
        const ast::Expr* branch = ast::expr_at(ctx.program, id);
        if (!choose_branch_addressable(branch)) {
            return common::Status::failure(
                "codegen: 多项选择 类对象分支必须是可寻址类值"
                "（变量/成员/数组元素）；分支 " +
                std::to_string(i + 1) + " 是 " +
                std::string(branch != nullptr
                                ? ast::expr_kind_name(branch->kind)
                                : "缺失表达式"));
        }
        auto code = expression_type_code(ctx, id, 0);
        if (!code.ok()) return code.status();
        const ClassLayout* layout =
            ctx.data_layout.find_class(code.value());
        if (layout == nullptr) {
            layout = ctx.data_layout.find_class(code.value() & ~0x20000000u);
        }
        if (layout == nullptr) {
            return common::Status::failure(
                "codegen: 多项选择 类对象分支不是类值（分支 " +
                std::to_string(i + 1) + "，类型码 0x" +
                tag_hex(code.value()) + "）");
        }
        if (!layout->derived_from(target.type_code)) {
            return common::Status::failure(
                "codegen: 多项选择 类对象分支类型不匹配（目标 \"" +
                std::string(ast::string_at(ctx.program, target.name)) +
                "\"，分支 " + std::to_string(i + 1) + " 类型码 0x" +
                tag_hex(code.value()) + "）");
        }
    }
    // 返回静态目标类：emit_class_clone_to 会按运行期类编号覆盖整棵派生树。
    return &target;
}

// 发射分支选择骨架：索引存栈（0 偏移），按 1 基比较后跳到唯一选中分支；
// 每个分支内才计算块/对象地址（惰性，ECL 同款）。返回时 target = 选中块。
common::Status emit_choose_branch_address(Context& ctx,
                                          const ast::Expr& call,
                                          Reg target) {
    if (!is_choose_call(ctx, &call)) {
        return common::Status::failure(
            "codegen: 表达式不是 多项选择 调用");
    }
    const std::uint32_t branch_count = call.kids.count - 1;
    const auto child = [&ctx, &call](std::uint32_t index) {
        return ctx.program.arena.expr_children[call.kids.begin + index];
    };
    X86Emitter& e = ctx.emitter;
    auto index_type = infer_expr(ctx, child(0), 0);
    if (!index_type.ok()) return index_type.status();
    e.sub_r32_imm32(Reg::esp, 4);
    if (auto status = emit_expr(ctx, child(0), 0); !status.ok()) {
        return status;
    }
    emit_value_to_int(ctx, index_type.value());
    e.mov_mem_r32(mem(Reg::esp), Reg::eax);
    const LabelId invalid = e.create_label();
    const LabelId done = e.create_label();
    e.mov_r32_mem(Reg::ecx, mem(Reg::esp));
    e.cmp_r32_imm32(Reg::ecx, 1);
    e.jcc_label(Condition::l, invalid);
    e.cmp_r32_imm32(Reg::ecx, static_cast<std::int32_t>(branch_count));
    e.jcc_label(Condition::g, invalid);
    std::vector<LabelId> labels;
    labels.reserve(branch_count);
    for (std::uint32_t i = 0; i < branch_count; ++i) {
        labels.push_back(e.create_label());
        e.cmp_r32_imm32(Reg::ecx, static_cast<std::int32_t>(i + 1));
        e.jcc_label(Condition::e, labels.back());
    }
    e.jmp_label(invalid);  // 理论上不可达
    for (std::uint32_t i = 0; i < branch_count; ++i) {
        e.bind_label(labels[i]);
        if (auto status = emit_struct_address(ctx, child(i + 1), target, 0);
            !status.ok()) {
            return status;
        }
        e.jmp_label(done);
    }
    e.bind_label(invalid);
    // ECL：MReportError(9, methodTag, ecode_offset)，随后终止进程。
    e.push_imm32(static_cast<std::uint32_t>(e.size()));
    e.push_imm32(ctx.method.tag);
    e.push_imm32(9);
    emit_extern_call(ctx, "_krnl_MReportError");
    e.add_r32_imm32(Reg::esp, 12);
    e.push_imm32(1);
    emit_extern_call(ctx, "_krnl_MExitProcess");
    e.add_r32_imm32(Reg::esp, 4);
    e.mov_r32_imm32(Reg::eax, 0);
    e.bind_label(done);
    e.add_r32_imm32(Reg::esp, 4);
    return {};
}

common::Status emit_struct_choose_address(Context& ctx,
                                          const ast::Expr& call) {
    return emit_choose_branch_address(ctx, call, Reg::eax);
}

common::Status emit_class_choose_address(Context& ctx,
                                         const ast::Expr& call) {
    return emit_choose_branch_address(ctx, call, Reg::eax);
}

// `目标 ＝ 多项选择(index, 控件1, 控件2, …)`：组件对象值的选择。
//
// ECL 的组件值是 8B {obj,unit}；多项选择对索引与全部分支急切求值，再按
// 1 基索引取一对 dword 写入目标 8B 槽（运行期越界按零值，与 emit_choose_expr
// 的零值约定一致）。分支必须是目标类型的组件值；静态 `窗口.控件` 分支由
// emit_component_source_pair 压 {obj,unit} 常量，组件变量/字段分支取 8B 槽。
common::Status emit_component_choose_assign(Context& ctx,
                                            ast::ExprId target_id,
                                            const ast::Expr& call,
                                            std::uint32_t type_code) {
    if (call.kids.count < 2 ||
        call.kids.begin + call.kids.count >
            ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: 多项选择 requires an index and at least one value");
    }
    const std::uint32_t branch_count = call.kids.count - 1;
    const auto child = [&ctx, &call](std::uint32_t index) {
        return ctx.program.arena.expr_children[call.kids.begin + index];
    };
    const std::uint32_t expected = type_code & ~0x20000000u;
    auto index_type = infer_expr(ctx, child(0), 0);
    if (!index_type.ok()) return index_type.status();
    const ValueType index_kind = index_type.value();
    if (index_kind != ValueType::Int && index_kind != ValueType::Bool &&
        index_kind != ValueType::Float && index_kind != ValueType::Double) {
        return common::Status::failure(
            "codegen: 多项选择 的索引值参数必须是数值（ECL 10044）");
    }
    // 常量索引越界：与 infer_choose_type 同口径报 ECL 10085。
    if (const auto constant = fold_const_number(ctx.program, child(0));
        constant.has_value()) {
        const double value = *constant;
        if (value != static_cast<double>(static_cast<std::int64_t>(value)) ||
            value < 1.0 || value > static_cast<double>(branch_count)) {
            return common::Status::failure(
                "错误(10085): “多项选择”命令的索引值参数小于一或超出了"
                "所提供参数表范围。");
        }
    }
    // 先校验全部分支类型，避免发射到一半才失败。
    for (std::uint32_t i = 0; i < branch_count; ++i) {
        auto source = component_assign_source_type(ctx, child(i + 1));
        if (!source.ok()) return source.status();
        if (source.value() != expected) {
            return common::Status::failure(
                "codegen: 组件型对象整体赋值分支类型不匹配（目标 0x" +
                tag_hex(expected) + "，分支 " + std::to_string(i) + " 0x" +
                tag_hex(source.value()) + "）");
        }
    }
    X86Emitter& e = ctx.emitter;
    const std::uint32_t frame = 4 + 8 * branch_count;
    e.sub_r32_imm32(Reg::esp, frame);  // +0 index，+4 起 8B/分支
    if (auto status = emit_expr(ctx, child(0), 0); !status.ok())
        return status;
    emit_value_to_int(ctx, index_kind);
    e.mov_mem_r32(mem(Reg::esp), Reg::eax);
    for (std::uint32_t i = 0; i < branch_count; ++i) {
        if (auto status =
                emit_component_source_pair(ctx, child(i + 1), expected);
            !status.ok()) {
            return status;
        }
        // emit_component_source_pair：栈顶 [esp]=obj、[esp+4]=unit；
        // frame 基址在 [esp+8]，分支 i 槽 = frame +4+8*i。
        e.mov_r32_mem(Reg::ecx, mem(Reg::esp));
        e.mov_mem_r32(mem(Reg::esp, 12 + 8 * i), Reg::ecx);
        e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 4));
        e.mov_mem_r32(mem(Reg::esp, 16 + 8 * i), Reg::ecx);
        e.add_r32_imm32(Reg::esp, 8);
    }
    if (auto status = emit_storage_address(ctx, target_id, Reg::edx, 0);
        !status.ok()) {
        return status;
    }
    e.push_r32(Reg::edx);  // 目标地址；frame 基址移到 [esp+4]
    const LabelId invalid = e.create_label();
    const LabelId done = e.create_label();
    e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 4));  // index
    e.cmp_r32_imm32(Reg::ecx, 1);
    e.jcc_label(Condition::l, invalid);
    e.cmp_r32_imm32(Reg::ecx, static_cast<std::int32_t>(branch_count));
    e.jcc_label(Condition::g, invalid);
    e.dec_r32(Reg::ecx);
    e.lea_r32_mem(Reg::edx, mem(Reg::esp, Reg::ecx, 8, 8));
    e.mov_r32_mem(Reg::eax, mem(Reg::edx));
    e.mov_r32_mem(Reg::ecx, mem(Reg::edx, 4));
    e.jmp_label(done);
    e.bind_label(invalid);
    e.xor_r32_r32(Reg::eax, Reg::eax);
    e.xor_r32_r32(Reg::ecx, Reg::ecx);
    e.bind_label(done);
    e.pop_r32(Reg::edx);  // 目标地址
    e.mov_mem_r32(mem(Reg::edx), Reg::eax);
    e.mov_mem_r32(mem(Reg::edx, 4), Reg::ecx);
    e.add_r32_imm32(Reg::esp, frame);
    return {};
}

// 组件型对象整体赋值（ECL 1.2.5.7 p8 实测）：纯 8B {obj,unit} 值拷贝，
// 不调用 MWriteProperty、不构造/析构目标对象。只接受同类型组件左值
// （变量/字段/成员数组元素）。
common::Status emit_component_assign(Context& ctx, ast::ExprId target_id,
                                     ast::ExprId value_id,
                                     std::uint32_t type_code) {
    const ast::Expr* value_expr = ast::expr_at(ctx.program, value_id);
    if (value_expr != nullptr &&
        value_expr->kind == ast::ExprKind::CallExpr) {
        const ast::Ref* ref = ast::ref_at(ctx.program, value_expr->ref);
        if (ref != nullptr && is_unit_result_command(ctx, *ref)) {
            return emit_unit_result_assign(ctx, target_id, *value_expr,
                                           type_code);
        }
        // `Grid ＝ 多项选择(index, 窗口.高级表格1, …)`：源类型是命令元数据
        // 的通用型 0x80000000，但运行期值是 8B 组件 {obj,unit}；按分支
        // 选择一对 dword。非多项选择的通用型源仍走下方类型不匹配诊断。
        if (ref != nullptr && ref->kind == ast::RefKind::Core &&
            ref->tag == kCommandChoose) {
            return emit_component_choose_assign(ctx, target_id, *value_expr,
                                                type_code);
        }
    }
    // 静态窗口对象引用（`List ＝ 窗口_模板导入.[成员:...]`）：8B 常量拷贝。
    if (value_expr != nullptr &&
        (value_expr->kind == ast::ExprKind::Member ||
         value_expr->kind == ast::ExprKind::RefExpr)) {
        auto object = resolve_object_ref_expr(ctx, *value_expr, 0);
        if (object.ok() && object.value().window_tag != 0 &&
            object.value().unit_tag != 0) {
            return emit_object_ref_assign(ctx, target_id, object.value());
        }
    }
    auto value_code = expression_type_code(ctx, value_id, 0);
    if (!value_code.ok()) return value_code.status();
    const std::uint32_t source_type = value_code.value() & ~0x20000000u;
    const std::uint32_t target_type = type_code & ~0x20000000u;
    if (source_type != target_type) {
        return common::Status::failure(
            "codegen: 组件型对象整体赋值类型不匹配（目标 0x" +
            std::to_string(target_type) + "，源 0x" +
            std::to_string(source_type) + "）");
    }
    // 用户方法返回组件的赋值源（ECL OBJ 实测）：EDX:EAX = {obj,unit}，
    // 直接覆盖目标 8B 槽，不释放旧对象、不 clone。
    if (value_expr != nullptr &&
        value_expr->kind == ast::ExprKind::CallExpr) {
        if (auto status = emit_expr(ctx, value_id, 0); !status.ok()) {
            return status;
        }
        ctx.emitter.push_r32(Reg::edx);  // unit
        ctx.emitter.push_r32(Reg::eax);  // obj
        if (auto status =
                emit_storage_address(ctx, target_id, Reg::edx, 0);
            !status.ok()) {
            return status;
        }
        ctx.emitter.pop_r32(Reg::eax);  // obj
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
        ctx.emitter.pop_r32(Reg::ecx);  // unit
        ctx.emitter.mov_mem_r32(mem(Reg::edx, 4), Reg::ecx);
        return {};
    }
    if (value_expr == nullptr ||
        (value_expr->kind != ast::ExprKind::RefExpr &&
         value_expr->kind != ast::ExprKind::Member &&
         value_expr->kind != ast::ExprKind::Index)) {
        return common::Status::failure(
            "codegen: 组件型对象整体赋值的源必须是同类型组件变量/字段/"
            "数组元素");
    }
    if (auto status =
            emit_storage_address(ctx, value_id, Reg::eax, 0);
        !status.ok()) {
        return status;
    }
    // 先取源 8B（obj/unit），再求目标地址，避免求址改写寄存器。
    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::eax));
    ctx.emitter.push_r32(Reg::ecx);
    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::eax, 4));
    ctx.emitter.push_r32(Reg::ecx);
    if (auto status =
            emit_storage_address(ctx, target_id, Reg::edx, 0);
        !status.ok()) {
        return status;
    }
    ctx.emitter.pop_r32(Reg::ecx);
    ctx.emitter.mov_mem_r32(mem(Reg::edx, 4), Reg::ecx);
    ctx.emitter.pop_r32(Reg::eax);
    ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    return {};
}

namespace {

bool is_date_type_code(std::uint32_t code) {
    return (code & ~0x20000000u) == kDtDate;
}

std::string date_type_label(std::uint32_t code) {
    switch (code & ~0x20000000u) {
        case kDtDate: return "日期时间型";
        case kDtInt:
        case 0x80000001u: return "整数型";
        case kDtBool: return "逻辑型";
        case kDtDouble: return "双精度小数型";
        case kDtText: return "文本型";
        case kDtBin: return "字节集";
        default: return "未知类型";
    }
}

// 表达式是否为控件/窗口日期时间型属性（UD_DATE_TIME=1004）。ECL 1.2.5.7
// 实测（tmp/r-rest/date_typecheck）：日期时间型只与日期时间型互赋，与
// 整数/双精度等互转报 `错误(10044)`。
bool is_date_control_property(Context& ctx, ast::ExprId id) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr || expr->kind != ast::ExprKind::Member) return false;
    ControlPropertyAccess access;
    bool is_property = false;
    if (!resolve_control_property(ctx, *expr, access, is_property).ok() ||
        !is_property) {
        return false;
    }
    return access.property != nullptr && access.property->ud_type == 1004;
}

// 属性读/写赋值两侧的日期类型检查（任一侧是日期属性才参与；类型未知时
// 保守放行，与 bind 的 10044 判定一致）。
common::Status check_date_property_assignment(Context& ctx, ast::ExprId lhs,
                                              ast::ExprId rhs) {
    if (!is_date_control_property(ctx, lhs) &&
        !is_date_control_property(ctx, rhs)) {
        return {};
    }
    auto source = expression_type_code(ctx, rhs, 0);
    auto target = expression_type_code(ctx, lhs, 0);
    if (!source.ok() || !target.ok()) return {};
    const bool source_date = is_date_type_code(source.value());
    const bool target_date = is_date_type_code(target.value());
    if (source_date == target_date) return {};
    return common::Status::failure(
        "codegen: ECL_10044: 错误(10044): 不能将“" +
        date_type_label(source.value()) + "”数据转换到“" +
        date_type_label(target.value()) + "”数据。");
}

// ---------- C88：ECL 自赋值 ± 整数值常量的整数优化 ----------
// ECL 1.2.5.7 只对 `v ＝ v ＋ c` / `v ＝ c ＋ v` / `v ＝ v － c`（c 为
// int32 范围内的整数值常量）在整数型/长整数型目标上发整数 add/adc、
// sub/sbb，不经过 double（batch62 §2.7）。目标不同、右侧是变量/×÷、
// Double/Float 目标一律保持原有 double 语义。

// 整数值常量（按 ECL 的 f64 值定型：`.e` 的 0x17 整数值 f64 也是 Int）。
bool self_assign_integer_constant(const ast::Program& program,
                                  ast::ExprId id, std::int32_t& out) {
    const ast::Expr* expr = ast::expr_at(program, id);
    if (expr == nullptr || expr->kind != ast::ExprKind::Literal) return false;
    const auto kind = static_cast<ast::LitKind>(expr->lit_kind);
    if (kind == ast::LitKind::Int) {
        const auto value = static_cast<std::int64_t>(expr->value);
        if (!ecl_int_literal_is_int(value)) return false;
        out = static_cast<std::int32_t>(value);
        return true;
    }
    if (kind == ast::LitKind::Double) {
        const double value = ecl_double_from_bits(expr->value);
        if (!ecl_double_literal_is_int(value)) return false;
        out = static_cast<std::int32_t>(value);
        return true;
    }
    return false;
}

// 两个表达式是否引用同一存储位置（普通局部/全局/成员/self 成员）。
// 只识别 RefExpr(Variable) 与 Member 链；数组元素/调用结果不参与 ECL 的
// 自赋值优化，保持保守（不匹配即走原路径）。
bool same_assign_target(const ast::Program& program, ast::ExprId a,
                        ast::ExprId b) {
    if (a == b) return true;
    const ast::Expr* left = ast::expr_at(program, a);
    const ast::Expr* right = ast::expr_at(program, b);
    if (left == nullptr || right == nullptr) return false;
    if (left->kind != right->kind) return false;
    switch (left->kind) {
        case ast::ExprKind::RefExpr: {
            const ast::Ref* lref = ast::ref_at(program, left->ref);
            const ast::Ref* rref = ast::ref_at(program, right->ref);
            return lref != nullptr && rref != nullptr &&
                   lref->tag != 0 && rref->tag != 0 &&
                   lref->kind == ast::RefKind::Variable &&
                   rref->kind == ast::RefKind::Variable &&
                   lref->tag == rref->tag;
        }
        case ast::ExprKind::Member: {
            const ast::Ref* lref = ast::ref_at(program, left->ref);
            const ast::Ref* rref = ast::ref_at(program, right->ref);
            return lref != nullptr && rref != nullptr &&
                   lref->tag != 0 && rref->tag != 0 &&
                   lref->tag == rref->tag &&
                   same_assign_target(program, left->expr_a, right->expr_a);
        }
        default:
            return false;
    }
}

// 目标是否“整数型”（不含字节型/短整数型/逻辑型等其它 4B 类型）。
bool lvalue_is_plain_integer(const LValue& target) noexcept {
    const std::uint32_t code = target.type_code & ~0x20000000u;
    return target.type == ValueType::Int && (code == 0 || code == kDtInt);
}

// 尝试按 ECL 的自赋值优化发射；返回 true 表示已发射完毕，调用方必须
// 直接返回（不能再走 `emit_expr(rhs) + emit_store_lvalue` 的 double 路径）。
common::Result<bool> try_emit_self_addsub_const(Context& ctx,
                                                const ast::Stmt& stmt,
                                                const LValue& target) {
    if (!lvalue_is_plain_integer(target) &&
        target.type != ValueType::Long) {
        return false;
    }
    const ast::Expr* rhs = ast::expr_at(ctx.program, stmt.expr_b);
    if (rhs == nullptr || rhs->kind != ast::ExprKind::Binary) return false;
    const std::uint16_t op = rhs->u16a;
    if (op != kOpAdd && op != kOpSub) return false;
    if (rhs->kids.count != 2) return false;
    if (rhs->kids.begin + 2 > ctx.program.arena.expr_children.size()) {
        return false;
    }
    const ast::ExprId left_id =
        ctx.program.arena.expr_children[rhs->kids.begin];
    const ast::ExprId right_id =
        ctx.program.arena.expr_children[rhs->kids.begin + 1];
    std::int32_t constant = 0;
    bool matched = false;
    if (same_assign_target(ctx.program, left_id, stmt.expr_a) &&
        self_assign_integer_constant(ctx.program, right_id, constant)) {
        matched = true;
    } else if (op == kOpAdd &&
               same_assign_target(ctx.program, right_id, stmt.expr_a) &&
               self_assign_integer_constant(ctx.program, left_id,
                                            constant)) {
        matched = true;
    }
    if (!matched) return false;
    const bool is_add = op == kOpAdd;
    const std::uint32_t low = static_cast<std::uint32_t>(constant);
    if (lvalue_is_plain_integer(target)) {
        // 整数型：32 位 add/sub，保留 int32 回绕；写回时按声明宽度窄化。
        emit_load_lvalue_int(ctx, target);
        if (is_add) {
            ctx.emitter.add_r32_imm32(Reg::eax, low);
        } else {
            ctx.emitter.sub_r32_imm32(Reg::eax, low);
        }
        emit_store_eax_as_int(ctx, target);
        return true;
    }
    // 长整数型：64 位 add/adc、sub/sbb（EDX:EAX，lo 在低地址）。
    if (auto status = emit_lvalue_storage(ctx, target, Reg::ecx);
        !status.ok()) {
        return status;
    }
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ecx));
    ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::ecx, 4));
    const std::uint32_t high = constant < 0 ? 0xFFFFFFFFu : 0u;
    if (is_add) {
        ctx.emitter.add_r32_imm32(Reg::eax, low);
        ctx.emitter.adc_r32_imm32(Reg::edx, high);
    } else {
        ctx.emitter.sub_r32_imm32(Reg::eax, low);
        ctx.emitter.sbb_r32_imm32(Reg::edx, high);
    }
    // 重新求存储地址可能占用 eax/edx，先保存结果。
    ctx.emitter.push_r32(Reg::eax);
    ctx.emitter.push_r32(Reg::edx);
    if (auto status = emit_lvalue_storage(ctx, target, Reg::ecx);
        !status.ok()) {
        return status;
    }
    ctx.emitter.pop_r32(Reg::edx);
    ctx.emitter.pop_r32(Reg::eax);
    ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
    ctx.emitter.mov_mem_r32(mem(Reg::ecx, 4), Reg::edx);
    return true;
}

// 第三方/模块库「盒式对象」变量整体赋值：ECL 不是 4B 浅拷贝，而是
//   1) 克隆源到新 4B 块（MMalloc(4) + 类型复制命令 state bit7）；
//   2) 释放并 MFree 目标旧块；
//   3) 把新块指针写回目标槽（含 `参考 盒式对象` 参数的调用方槽）。
// 证据：ECL 1.2.5.7 编译 `retMap ＝ map`（`参数 retMap, 存取键值表, 参考`）
// 生成 `MMalloc(4)` → `_e2ee_mapClone(new, src)` → `_e2ee_mapRelease(old)` →
// `MFree(old)` → 写回目标槽（`tmp/jmap_probe_ecl.obj`）。旧实现落入通用
// 标量存储，把源槽里的 4B 块指针直接写入目标槽；被调方退出时 MFree 自己
// 的块，调用方槽留下悬空指针，`map.取文本` 收到空对象后解引用 AV
// （master_1228_box_dynamic(1).e `/customs/smft/container/...`）。
common::Status emit_support_box_clone_assign(
    Context& ctx, const LValue& target, const SupportBoxInfo& box,
    ast::ExprId source_expr) {
    X86Emitter& e = ctx.emitter;
    StructLayout lifecycle;
    lifecycle.type_code = box.type_code;
    lifecycle.from_support_element = true;
    lifecycle.lifecycle_copy = box.copy;
    lifecycle.lifecycle_dtor = box.dtor;

    // targetSlotAddr（局部/全局槽地址或参考参数调用方槽地址）压栈保存。
    if (auto status = emit_lvalue_storage(ctx, target, Reg::edx);
        !status.ok()) {
        return status;
    }
    e.push_r32(Reg::edx);
    // 源盒式变量求值得到其 4B 块指针。
    if (auto status = emit_expr(ctx, source_expr, 0); !status.ok()) {
        return status;
    }
    e.push_r32(Reg::eax);  // [esp]=srcBlock [esp+4]=targetSlotAddr

    // newBlock = MMalloc(4)。
    e.push_imm32(4);
    emit_heap_call(ctx, "_krnl_MMalloc");
    e.add_r32_imm32(Reg::esp, 4);
    e.push_r32(Reg::eax);  // [esp]=newBlock [esp+4]=srcBlock [esp+8]=targetSlotAddr

    // 复制命令 args[0]=newBlock（目标）、args[1]=srcBlock（源）。
    e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 0));
    e.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));
    if (auto status =
            emit_support_copy_call(ctx, lifecycle, Reg::ecx, Reg::edx);
        !status.ok()) {
        return status;
    }

    // 释放目标旧块：oldBlock = *targetSlotAddr（为空则跳过）。
    const LabelId no_old = e.create_label();
    e.mov_r32_mem(Reg::eax, mem(Reg::esp, 8));
    e.mov_r32_mem(Reg::eax, mem(Reg::eax));
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, no_old);
    e.push_r32(Reg::eax);  // 保存 oldBlock 供析构/MFree
    if (box.dtor != kNoLifecycleCommand) {
        if (auto status =
                emit_support_lifecycle_call(ctx, lifecycle, Reg::eax, false);
            !status.ok()) {
            return status;
        }
    }
    e.pop_r32(Reg::eax);
    e.push_r32(Reg::eax);
    emit_heap_call(ctx, "_krnl_MFree");
    e.add_r32_imm32(Reg::esp, 4);
    e.bind_label(no_old);

    // 安装 newBlock 到目标槽。
    e.pop_r32(Reg::eax);                    // newBlock
    e.add_r32_imm32(Reg::esp, 4);           // 丢弃 srcBlock
    e.pop_r32(Reg::edx);                    // targetSlotAddr
    e.mov_mem_r32(mem(Reg::edx), Reg::eax);
    return {};
}

}  // namespace

common::Status emit_assign(Context& ctx, const ast::Stmt& stmt) {
    if (auto status =
            check_date_property_assignment(ctx, stmt.expr_a, stmt.expr_b);
        !status.ok()) {
        return status;
    }
    const ast::Expr* target_expr =
        ast::expr_at(ctx.program, stmt.expr_a);
    // W24/P5：控件/窗口/菜单属性写（`按钮1.标题 ＝ "已改"`）。必须最先
    // 分派，绝不能落入“接收者不是结构/类”的成员路径。
    if (target_expr != nullptr &&
        target_expr->kind == ast::ExprKind::Member) {
        ControlPropertyAccess access;
        bool is_property = false;
        if (auto status = resolve_control_property(ctx, *target_expr, access,
                                                   is_property);
            !status.ok()) {
            return status;
        }
        if (is_property) {
            return emit_control_property_write(ctx, access, stmt.expr_b);
        }
    }
    // 嵌套属性成员写（`编辑框.字体.字号 ＝ …` / `画板.字体.字体名称 ＝ …`）：
    // 内层属性返回支持库元素型块指针，外层按合成布局字段偏移写入。
    if (target_expr != nullptr &&
        target_expr->kind == ast::ExprKind::Member) {
        NestedPropertyField nested;
        if (resolve_nested_property_field(ctx, *target_expr, nested)) {
            return emit_nested_property_field_write(ctx, nested, stmt.expr_b);
        }
    }
    // W20b2：类型分派前先识别成员数组整体赋值，绝不能按 4B 标量存指针。
    if (target_expr != nullptr &&
        target_expr->kind == ast::ExprKind::Member) {
        auto member = resolve_member_info(ctx, *target_expr, 0);
        if (member.ok() && member.value().field->is_array) {
            return emit_member_array_assign(ctx, stmt.expr_a, stmt.expr_b);
        }
        // B-array-from-struct-member：声明为标量的结构/基本类型成员在
        // 运行期被当作数组块使用（真实样本模块体
        // `参_返回数据.表体 ＝ 局部表体数组`，成员 VarDecl 是单个结构）。
        // 右侧是数组变量/字面量时按成员数组整体赋值发射，不能走结构整值
        // 复制（那会把数组块头当结构字段拷贝）。resolve_array_ref 的宽松
        // 成员路径只对基本标量/结构/类元素开放。
        if (member.ok() && !member.value().field->is_array) {
            const ast::Expr* rhs_expr =
                ast::expr_at(ctx.program, stmt.expr_b);
            bool rhs_is_array = false;
            if (rhs_expr != nullptr &&
                (rhs_expr->kind == ast::ExprKind::RefExpr ||
                 rhs_expr->kind == ast::ExprKind::Member)) {
                // 只按“右侧是数组变量”判定。数组字面量在字节集/文本
                // 标量成员上下文歧义大（`{}` 是字节集、`{1,2}` 是数值
                // 数组），不当作宽松成员数组源，交给普通标量赋值路径。
                auto rhs_array =
                    expression_is_array_variable(ctx, *rhs_expr);
                rhs_is_array = rhs_array.ok() && rhs_array.value();
            }
            if (rhs_is_array) {
                auto loose = resolve_array_ref(ctx, *target_expr);
                if (loose.ok()) {
                    return emit_member_array_assign(ctx, stmt.expr_a,
                                                    stmt.expr_b);
                }
            }
        }
    }
    if (target_expr != nullptr &&
        target_expr->kind == ast::ExprKind::RefExpr) {
        const ast::Ref* ref = ast::ref_at(ctx.program, target_expr->ref);
        if (ref != nullptr && ref->kind == ast::RefKind::Variable) {
            if (const StructField* field = find_self_field(ctx, ref->tag);
                field != nullptr && field->is_array) {
                return emit_member_array_assign(ctx, stmt.expr_a,
                                                stmt.expr_b);
            }
        }
    }
    // W30：数组变量整体赋值（`a ＝ {1,2,3}` / `a ＝ b`）。成员数组已在
    // 上面单独分派；这里只处理普通局部/全局/数组参数目标。
    if (target_expr != nullptr &&
        (target_expr->kind == ast::ExprKind::RefExpr ||
         target_expr->kind == ast::ExprKind::Member)) {
        const ast::Expr* value_expr =
            ast::expr_at(ctx.program, stmt.expr_b);
        bool value_is_array_source =
            value_expr != nullptr &&
            (value_expr->kind == ast::ExprKind::Array ||
             value_expr->kind == ast::ExprKind::RefExpr ||
             value_expr->kind == ast::ExprKind::Member);
        // 数组返回调用（`分割文本`/`分割字节集` 等）返回调用方拥有的数组块，
        // 必须走数组整体赋值路径，不能落入标量/字节集赋值把块头当数据。
        if (!value_is_array_source && value_expr != nullptr &&
            value_expr->kind == ast::ExprKind::CallExpr) {
            ValueType element_type = ValueType::Int;
            std::uint32_t element_type_code = 0;
            value_is_array_source = call_returns_array_value(
                ctx, *value_expr, element_type, element_type_code);
        }
        if (value_is_array_source) {
            auto target_array = resolve_array_ref(ctx, *target_expr);
            if (target_array.ok() && !target_array.value().is_member) {
                return emit_array_variable_assign(
                    ctx, stmt.expr_a, stmt.expr_b, target_array.value());
            }
        }
    }
    if (target_expr != nullptr &&
        target_expr->kind == ast::ExprKind::Index) {
        // 数组优先：字节集数组的下标写元素（4B 指针），不是写单字节。
        const bool base_is_array =
            array_ref_for_index(ctx, *target_expr).ok();
        // W20c4：字节集下标写单字节；其余下标仍走数组元素赋值。
        auto base_code =
            expression_type_code(ctx, target_expr->expr_a, 0);
        if (!base_is_array && base_code.ok() &&
            base_code.value() == kDtBin) {
            return emit_assign_byteset_element(ctx, *target_expr,
                                               stmt.expr_b);
        }
        return emit_assign_array_element(ctx, *target_expr, stmt.expr_b);
    }
    if (target_expr != nullptr &&
        (target_expr->kind == ast::ExprKind::RefExpr ||
         target_expr->kind == ast::ExprKind::Member)) {
        auto target_code = expression_type_code(ctx, stmt.expr_a, 0);
        if (target_code.ok() &&
            is_binary_type_code(target_code.value())) {
            return emit_byteset_assign(ctx, stmt.expr_a, stmt.expr_b);
        }
        if (target_code.ok() &&
            support_object_kind(ctx, target_code.value() & ~0x20000000u) ==
                SupportObjectKind::Component) {
            return emit_component_assign(ctx, stmt.expr_a, stmt.expr_b,
                                         target_code.value() & ~0x20000000u);
        }
        if (target_code.ok() &&
            ctx.data_layout.find_class(target_code.value()) != nullptr) {
            return emit_class_assign(ctx, stmt.expr_a, stmt.expr_b);
        }
        if (target_code.ok() &&
            ctx.data_layout.find_struct(target_code.value()) != nullptr) {
            return emit_struct_assign(ctx, stmt.expr_a, stmt.expr_b);
        }
        // 盒式对象变量整体赋值：源为盒式变量时按 ECL 克隆协议；源为
        // 调用返回等临时值时不走这里（保持原有所有权传递路径）。
        const ast::Expr* value_expr = ast::expr_at(ctx.program, stmt.expr_b);
        if (target_code.ok() && value_expr != nullptr &&
            value_expr->kind == ast::ExprKind::RefExpr) {
            const ast::Ref* source_ref =
                ast::ref_at(ctx.program, value_expr->ref);
            auto source_code = expression_type_code(ctx, stmt.expr_b, 0);
            SupportBoxInfo target_box;
            SupportBoxInfo source_box;
            if (source_ref != nullptr &&
                source_ref->kind == ast::RefKind::Variable &&
                source_code.ok() &&
                find_support_box_info(ctx.program, target_code.value(),
                                      &target_box) &&
                find_support_box_info(ctx.program, source_code.value(),
                                      &source_box) &&
                target_box.type_code == source_box.type_code &&
                target_box.copy != kNoLifecycleCommand) {
                auto target_lv = resolve_lvalue(ctx, stmt.expr_a);
                if (!target_lv.ok()) return target_lv.status();
                const LValue& lv = target_lv.value();
                const bool target_is_local_or_global =
                    lv.is_global || lv.slot.param_index == 0xFFFFFFFFu;
                if (lv.member_expr == 0 && !lv.is_member && !lv.is_array &&
                    (target_is_local_or_global || lv.slot.is_reference)) {
                    return emit_support_box_clone_assign(
                        ctx, lv, target_box, stmt.expr_b);
                }
            }
        }
    }
    // W20b2 阶段 2a：数组源不得隐式退化为块指针赋给标量左值。
    if (target_expr != nullptr &&
        (target_expr->kind == ast::ExprKind::RefExpr ||
         target_expr->kind == ast::ExprKind::Member)) {
        const ast::Expr* value_expr =
            ast::expr_at(ctx.program, stmt.expr_b);
        bool value_is_array = false;
        if (value_expr != nullptr) {
            if (value_expr->kind == ast::ExprKind::Array) {
                value_is_array = true;
            } else if (value_expr->kind == ast::ExprKind::RefExpr) {
                const ast::Ref* ref =
                    ast::ref_at(ctx.program, value_expr->ref);
                if (ref != nullptr && ref->kind == ast::RefKind::Variable) {
                    if (const VariableSlot* slot = find_slot(ctx, ref->tag);
                        slot != nullptr && slot->is_array) {
                        value_is_array = true;
                    }
                    if (!value_is_array) {
                        const DataVariable* data = find_data(ctx, ref->tag);
                        value_is_array = data != nullptr && data->is_array;
                    }
                }
            } else if (value_expr->kind == ast::ExprKind::Member) {
                auto member = resolve_member_info(ctx, *value_expr, 0);
                value_is_array =
                    member.ok() && member.value().field->is_array;
            }
        }
        if (value_is_array) {
            return common::Status::failure(
                "codegen: 不能把数组整体赋给标量左值（目标不是成员数组）");
        }
    }
    auto target = resolve_lvalue(ctx, stmt.expr_a);
    if (!target.ok()) {
        return target.status();
    }
    if (target.value().is_struct) {
        return common::Status::failure(
            "codegen: struct assignment target has no layout");
    }
    // 批 3i：变体型目标走 clone-new → clear/free-old → install（ECL 协议），
    // 不能按 4B 指针浅拷贝（会与局部退出清理构成双重释放）。
    if (target.value().type == ValueType::Variant) {
        return emit_variant_assign(ctx, stmt.expr_a, stmt.expr_b);
    }
    // 内建 `对象` 目标：来源也是对象块（ValueType::Object）时走
    // clone-new（ObjCopy=AddRef）→ ObjClear/MFree(old) → install（ECL
    // tmp/objprobe/assign/ecl.dis）。来源是库返回的 4B 句柄（当前按 Int
    // 建模）时保持原有浅存储，避免把非块指针当 8B 块传给 ObjCopy。
    if (target.value().type == ValueType::Object) {
        auto source_type = infer_expr(ctx, stmt.expr_b, 0);
        if (source_type.ok() &&
            source_type.value() == ValueType::Object) {
            return emit_object_assign(ctx, stmt.expr_a, stmt.expr_b);
        }
    }
    // W35a：文本目标的值语义 —— 借用源深拷贝、owned 源转移所有权、
    // 常量源直接存指针；写入前释放目标旧值。
    if (target.value().type == ValueType::Text) {
        if (auto status = emit_expr(ctx, stmt.expr_b, 0); !status.ok()) {
            return status;
        }
        // C9-5：通用型右值赋给文本左值：ECL 先校验 ECX==0x80000004，
        // 通过后接管 EAX 文本指针（p4 0x14a..0x15f）；非法 dt 报错误码 5
        // 后写入空文本，绝不把整数当指针。owned 值直接接管；借用值深拷贝
        // （ALL 变量/形参来源），避免局部退出时双重释放。
        if (ctx.expr_all_valid) {
            const bool owned = ctx.expr_all_owned;
            emit_all_check_text(ctx);
            if (!owned) emit_text_deep_copy_eax(ctx);
            return emit_store_text_eax(ctx, stmt.expr_a);
        }
        if (type_of(ctx, stmt.expr_b) == ValueType::Text &&
            ctx.expr_owner == TextOwner::Borrowed) {
            emit_text_deep_copy_eax(ctx);
        }
        return emit_store_text_eax(ctx, stmt.expr_a);
    }
    // C88：ECL 的 `v ＝ v ＋ c` / `v ＝ c ＋ v` / `v ＝ v － c` 整数优化。
    if (auto handled = try_emit_self_addsub_const(ctx, stmt, target.value());
        !handled.ok()) {
        return handled.status();
    } else if (handled.value()) {
        return {};
    }
    if (auto status = emit_expr(ctx, stmt.expr_b, 0); !status.ok()) {
        return status;
    }
    ValueType store_type = type_of(ctx, stmt.expr_b);
    if (ctx.expr_all_valid && target.value().type == ValueType::Statement) {
        // C90-1a：ECL 1.2.5.7 语句型↔通用型 ABI 有缺陷（b83 §2.8），
        // 不能把 ALL 的 lo 静默符号扩展后写入语句型。
        return common::Status::failure(
            "codegen: 语句型变量不能接收通用型值（ECL 1.2.5.7 "
            "语句型↔通用型 ABI 有缺陷，不复刻）");
    }
    if (ctx.expr_all_valid) {
        // C9-5：通用型右值赋给数值左值：按 dt 分派（p4 的整数/双精度/
        // 逻辑赋值）。目标 8B/4B 表示由 emit_all_to_scalar 直接给出，
        // 因此把 store_type 改成规范化后的类型（emit_store_lvalue 不再
        // 重复转换）。
        const ValueType target_type = target.value().type;
        store_type = (target_type == ValueType::Double ||
                      target_type == ValueType::Long ||
                      target_type == ValueType::Float)
                         ? target_type
                         : ValueType::Int;
        emit_all_to_scalar(ctx, store_type);
    }
    if (auto status = emit_store_lvalue(ctx, target.value(), store_type);
        !status.ok()) {
        return status;
    }
    // 赋值语句丢弃表达式结果；double 结果在 st0，必须弹出保持 x87 平衡。
    if (target.value().type == ValueType::Double) {
        ctx.emitter.fstp_st(0);
    }
    return {};
}

namespace {
// T22c：变体型连续赋值目标类型 → ECL 10044 文案中的类型名。
const char* variant_chain_type_label(ValueType type) {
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

// T19/B108：结构类型的 ECL 10044 文案使用**实际类型名**（如“盒”），
// 而不是泛化的“自定义数据类型”。type_code 解析不到时退回泛化名。
std::string variant_chain_struct_label(Context& ctx, std::uint32_t type_code) {
    if (type_code != 0) {
        if (const StructLayout* layout = ctx.data_layout.find_struct(type_code);
            layout != nullptr && layout->name != 0) {
            return std::string(ast::string_at(ctx.program, layout->name));
        }
    }
    return std::string("自定义数据类型");
}

// T19/B108：变体型连续赋值目标的 ECL 10044 类型名。类实例目标的
// LValue.type 可能是 Int（类链另有专用分支），必须经 expression_type_code
// 查布局以得到实际类型名（如“盒”）。
std::string variant_chain_target_type_label(Context& ctx, ast::ExprId target_id,
                                            const LValue& target) {
    if (auto code = expression_type_code(ctx, target_id, 0); code.ok()) {
        if (const StructLayout* layout =
                ctx.data_layout.find_struct(code.value());
            layout != nullptr && layout->name != 0) {
            return std::string(ast::string_at(ctx.program, layout->name));
        }
        if (const ClassLayout* layout =
                ctx.data_layout.find_class(code.value());
            layout != nullptr && layout->name != 0) {
            return std::string(ast::string_at(ctx.program, layout->name));
        }
    }
    if (target.is_struct) {
        return variant_chain_struct_label(ctx, target.type_code);
    }
    return std::string(variant_chain_type_label(target.type));
}

// T19/B108：源非变体型而目标为变体型时 ECL 报 10044，文案里的源类型名。
//   通用型源          → “通用型”
//   数组字面量源      → “<元素类型> 数组”（`{1,2}` 为“字节型 数组”）
//   结构/类源         → 实际类型名
//   其余              → variant_chain_type_label
std::string variant_chain_source_type_label(Context& ctx, ast::ExprId source,
                                            ValueType type, bool source_all,
                                            bool source_array_literal) {
    if (source_all) return std::string("通用型");
    if (source_array_literal) {
        const ast::Expr* expr = ast::expr_at(ctx.program, source);
        ValueType elem = ValueType::Int;
        if (expr != nullptr && expr->kids.count != 0 &&
            expr->kids.begin < ctx.program.arena.expr_children.size()) {
            if (auto inferred = infer_expr(
                    ctx, ctx.program.arena.expr_children[expr->kids.begin], 0);
                inferred.ok()) {
                elem = inferred.value();
            }
        }
        const char* elem_label =
            elem == ValueType::Double  ? "双精度小数型"
            : elem == ValueType::Text  ? "文本型"
            : elem == ValueType::Bool  ? "逻辑型"
            : elem == ValueType::Float ? "小数型"
            : elem == ValueType::Long  ? "长整数型"
                                       : "字节型";
        return std::string(elem_label) + " 数组";
    }
    // 结构/类实例源：ECL 使用实际类型名（如“盒”）。注意类实例的
    // chain_type 推断可能是 Int（类链另有专用分支），不能按 chain_type
    // 出标签，必须经 expression_type_code 查布局。
    if (auto code = expression_type_code(ctx, source, 0); code.ok()) {
        if (const StructLayout* layout =
                ctx.data_layout.find_struct(code.value());
            layout != nullptr && layout->name != 0) {
            return std::string(ast::string_at(ctx.program, layout->name));
        }
        if (const ClassLayout* layout =
                ctx.data_layout.find_class(code.value());
            layout != nullptr && layout->name != 0) {
            return std::string(ast::string_at(ctx.program, layout->name));
        }
    }
    if (type == ValueType::Struct) return std::string("自定义数据类型");
    return std::string(variant_chain_type_label(type));
}

// T22c/B112：两个表达式是否为同一**整变量**（ECL `连续赋值(a, a, b)` 报
// 10092）。ECL 1.2.5.7 实测（tmp/b112）：10092 只对局部/参数/程序集/全局
// 整变量同名报；成员目标 `(s.x, s.x)` 与数组元素 `(a[1], a[1])` 均接受，
// 不得报错。因此这里只比较 RefExpr/Variable 整链，与 bind 的
// is_same_whole_variable 同口径。
bool same_whole_variable(const ast::Program& program, ast::ExprId a,
                         ast::ExprId b) {
    if (a == 0 || b == 0) return false;
    const ast::Expr* ea = ast::expr_at(program, a);
    const ast::Expr* eb = ast::expr_at(program, b);
    if (ea == nullptr || eb == nullptr) return false;
    if (ea->kind != ast::ExprKind::RefExpr ||
        eb->kind != ast::ExprKind::RefExpr) {
        return false;
    }
    const ast::Ref* ra = ast::ref_at(program, ea->ref);
    const ast::Ref* rb = ast::ref_at(program, eb->ref);
    if (ra == nullptr || rb == nullptr) return false;
    if (ra->kind != ast::RefKind::Variable ||
        rb->kind != ast::RefKind::Variable) {
        return false;
    }
    return ra->tag != 0 && ra->tag == rb->tag && ra->lib == rb->lib;
}
}  // namespace

common::Status emit_assign_chain(Context& ctx, const ast::Stmt& stmt) {
    // W20c4：字节集连续赋值。每个目标各自深拷贝一份独立堆块（绝不共享
    // .rdata 常量块或临时块）；Owned 源在循环结束后释放一次。
    // `{1,2,3}` 源字面量的 ArrayHint 依赖目标类型（txt 只能在赋值目标已知
    // 时标记），这里按首个目标的左值类型识别为字节集源。
    const ast::Expr* chain_source = ast::expr_at(ctx.program, stmt.expr_a);
    const bool source_array_literal =
        chain_source != nullptr && chain_source->kind == ast::ExprKind::Array;
    // 连续赋值分派依赖源表达式的推断类型；这里显式调用 infer_expr 填充
    // memo（type_of 只读 memo，未推断时回落 Int —— 对象/Variant 源会被
    // 误判成整数而走裸 4B 浅存）。
    ValueType chain_type = ValueType::Int;
    if (auto inferred = infer_expr(ctx, stmt.expr_a, 0); inferred.ok()) {
        chain_type = inferred.value();
    }
    // C10-3：通用型（ALL）源。ECL p32 OBJ：源只求值一次并保存为 12B
    // {lo,hi,dt}，每个目标各自按 dt 校验/分派后存储；文本/字节集临时块
    // 在链尾释放。这里先用静态类型判定分支（首个目标决定消费点）。
    // 只有 CallExpr 会产生运行期三寄存器；通用型变量/成员读取（ECL 10051
    // 已禁止写入，读值无定义）继续走既有链路径，不扩大改动面。
    const bool source_all =
        expr_is_all_type(ctx, stmt.expr_a) && chain_source != nullptr &&
        chain_source->kind == ast::ExprKind::CallExpr;
    ValueType first_target_type = ValueType::Int;
    bool have_first_target = false;
    if (source_all && stmt.kids.count != 0 &&
        stmt.kids.begin < ctx.program.arena.expr_children.size()) {
        auto first_target = resolve_lvalue(
            ctx, ctx.program.arena.expr_children[stmt.kids.begin]);
        if (first_target.ok() && !first_target.value().is_struct) {
            first_target_type = first_target.value().type;
            have_first_target = true;
        }
    }
    bool binary_chain = chain_type == ValueType::Binary;
    if (!binary_chain && source_all && have_first_target &&
        first_target_type == ValueType::Binary) {
        binary_chain = true;
    }
    if (!binary_chain && source_array_literal && stmt.kids.count != 0 &&
        stmt.kids.begin < ctx.program.arena.expr_children.size()) {
        auto first_target = resolve_lvalue(
            ctx, ctx.program.arena.expr_children[stmt.kids.begin]);
        binary_chain = first_target.ok() &&
                       !first_target.value().is_struct &&
                       first_target.value().type == ValueType::Binary;
    }
    // T19/B108：源不是变体型而任一目标为变体型 → ECL 10044（不做任何隐式
    // 转换）。此前整数/双精度/结构/通用型源会静默落入通用 4B 链路径（把
    // 数值塞进变体型槽），文本/字节集/对象源则报不相关的
    // “target is not ...”诊断。这里统一在求值前拦截并复用 ECL 文案。
    if (chain_type != ValueType::Variant) {
        bool has_variant_target = false;
        for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
            if (stmt.kids.begin + i >=
                ctx.program.arena.expr_children.size()) {
                break;
            }
            const ast::ExprId target_id =
                ctx.program.arena.expr_children[stmt.kids.begin + i];
            const ast::Expr* target_expr =
                ast::expr_at(ctx.program, target_id);
            if (target_expr == nullptr) continue;
            if (target_expr->kind == ast::ExprKind::Index) {
                auto arr = array_ref_for_index(ctx, *target_expr);
                if (arr.ok() &&
                    arr.value().element_type == ValueType::Variant &&
                    !arr.value().element_is_struct &&
                    !arr.value().element_is_class &&
                    !arr.value().element_is_component) {
                    has_variant_target = true;
                    break;
                }
                continue;
            }
            if (target_expr->kind != ast::ExprKind::RefExpr &&
                target_expr->kind != ast::ExprKind::Member) {
                continue;
            }
            auto target = resolve_lvalue(ctx, target_id);
            if (target.ok() && !target.value().is_struct &&
                target.value().type == ValueType::Variant) {
                has_variant_target = true;
                break;
            }
        }
        if (has_variant_target) {
            return common::Status::failure(
                std::string("codegen: ECL_10044: 错误(10044): 不能将“") +
                variant_chain_source_type_label(
                    ctx, stmt.expr_a, chain_type, source_all,
                    source_array_literal) +
                "”数据转换到“变体型”数据。");
        }
    }
    // B112：目标含**数组元素**（`Index`）的连续赋值。变体型源由下方专用
    // 分支处理（已支持元素深拷贝）；其余源类型逐目标复用普通赋值发射
    // （`emit_assign` → `emit_assign_array_element`），避免 `resolve_lvalue`
    // 对 Index 报 “codegen not implemented for assignment target Index”。
    // 仅对**纯读取**源（变量/成员/元素/字面量）或单目标链回退，避免
    // 多目标时重复求值带副作用的源（ECL 源只求值一次）。纯读取源重复读取
    // 值不变，语义等价。
    if (chain_type != ValueType::Variant && chain_source != nullptr) {
        bool has_index_target = false;
        for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
            if (stmt.kids.begin + i >=
                ctx.program.arena.expr_children.size()) {
                break;
            }
            const ast::Expr* target_expr = ast::expr_at(
                ctx.program,
                ctx.program.arena.expr_children[stmt.kids.begin + i]);
            if (target_expr != nullptr &&
                target_expr->kind == ast::ExprKind::Index) {
                has_index_target = true;
                break;
            }
        }
        const bool pure_source =
            chain_source->kind == ast::ExprKind::RefExpr ||
            chain_source->kind == ast::ExprKind::Member ||
            chain_source->kind == ast::ExprKind::Index ||
            chain_source->kind == ast::ExprKind::Literal ||
            chain_source->kind == ast::ExprKind::Array;
        if (has_index_target && (pure_source || stmt.kids.count == 1)) {
            for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
                if (stmt.kids.begin + i >=
                    ctx.program.arena.expr_children.size()) {
                    return common::Status::failure(
                        "codegen: assignment chain target index out of range");
                }
                ast::Stmt assignment = stmt;
                assignment.expr_a =
                    ctx.program.arena.expr_children[stmt.kids.begin + i];
                assignment.expr_b = stmt.expr_a;
                if (auto status = emit_assign(ctx, assignment);
                    !status.ok()) {
                    return status;
                }
            }
            return {};
        }
    }
    if (binary_chain) {
        if (source_array_literal) {
            if (auto status = emit_byteset_literal(ctx, *chain_source);
                !status.ok()) {
                return status;
            }
        } else if (auto status = emit_expr(ctx, stmt.expr_a, 0);
                   !status.ok()) {
            return status;
        }
        // C10-3：通用型源在字节集连续赋值时校验 dt==字节集（错误码 5），
        // 合法值按 owned 临时块参与“每目标深拷贝 + 链尾释放一次”。
        if (ctx.expr_all_valid) emit_all_as_byteset(ctx);
        const BinOwner owner = ctx.expr_bin_owner;
        ensure_bin_copy_helper(ctx);
        ctx.emitter.push_r32(Reg::eax);  // 源块
        for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
            if (stmt.kids.begin + i >=
                ctx.program.arena.expr_children.size()) {
                return common::Status::failure(
                    "codegen: assignment chain target index out of range");
            }
            const ast::ExprId target_id =
                ctx.program.arena.expr_children[stmt.kids.begin + i];
            // B113：带副作用字节集源 + 多目标中的数组元素目标。
            // emit_store_bin_eax 已用 emit_lvalue_address 取址（支持 Index）；
            // 这里补元素类型校验，并沿用链级“每目标深拷贝 + 释放旧元素”。
            const ast::Expr* bin_target_expr =
                ast::expr_at(ctx.program, target_id);
            if (bin_target_expr != nullptr &&
                bin_target_expr->kind == ast::ExprKind::Index) {
                auto found = array_ref_for_index(ctx, *bin_target_expr);
                if (!found.ok()) return found.status();
                const ArrayRef& ref = found.value();
                if (ref.element_is_component || ref.element_is_class ||
                    ref.element_is_struct ||
                    ref.element_type != ValueType::Binary) {
                    return common::Status::failure(
                        "codegen: byteset assignment chain target is not a "
                        "byteset");
                }
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));  // 源块
                ctx.emitter.push_r32(Reg::eax);
                ctx.emitter.call_label(ctx.bin_copy_helper);
                ctx.emitter.add_r32_imm32(Reg::esp, 4);  // eax = 副本
                if (auto status = emit_store_bin_eax(
                        ctx, target_id, owner == BinOwner::Owned, true);
                    !status.ok()) {
                    return status;
                }
                continue;
            }
            auto target = resolve_lvalue(ctx, target_id);
            if (!target.ok()) {
                return target.status();
            }
            if (target.value().is_struct ||
                target.value().type != ValueType::Binary) {
                return common::Status::failure(
                    "codegen: byteset assignment chain target is not a "
                    "byteset");
            }
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));  // 源块
            ctx.emitter.push_r32(Reg::eax);
            ctx.emitter.call_label(ctx.bin_copy_helper);
            ctx.emitter.add_r32_imm32(Reg::esp, 4);  // eax = 副本
            const LValue& lvalue = target.value();
            const bool free_old = !lvalue.is_struct && !lvalue.is_array;
            if (auto status = emit_store_bin_eax(
                    ctx, target_id, owner == BinOwner::Owned, free_old);
                !status.ok()) {
                return status;
            }
        }
        ctx.emitter.pop_r32(Reg::eax);  // 源块
        if (owner == BinOwner::Owned) emit_bin_free_eax(ctx);
        ctx.expr_bin_owner = BinOwner::None;
        return {};
    }

    // W35a：文本连续赋值。每个目标都必须拥有独立的值（值语义）：
    // owned/借用源为每个目标深拷贝，循环结束后释放 owned 源临时串；
    // 常量源则各目标共享 econst 指针（MFree 安全）。
    const bool text_chain =
        chain_type == ValueType::Text ||
        (source_all && have_first_target &&
         first_target_type == ValueType::Text);
    if (text_chain) {
        if (auto status = emit_expr(ctx, stmt.expr_a, 0); !status.ok()) {
            return status;
        }
        // C10-3：通用型源在文本连续赋值时校验 ECX==0x80000004（错误码 5），
        // 合法值按 owned 临时串“每目标深拷贝 + 链尾释放一次”。ECL 对首个
        // 目标直接转移临时串、后续目标深拷贝；ecxx 统一深拷贝，值语义等价。
        TextOwner owner = ctx.expr_owner;
        if (ctx.expr_all_valid) {
            const bool all_owned = ctx.expr_all_owned;
            emit_all_check_text(ctx);
            owner = all_owned ? TextOwner::Owned : TextOwner::Borrowed;
            ctx.expr_owner = owner;
        }
        ctx.emitter.push_r32(Reg::eax);  // 源指针
        for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
            if (stmt.kids.begin + i >=
                ctx.program.arena.expr_children.size()) {
                return common::Status::failure(
                    "codegen: assignment chain target index out of range");
            }
            const ast::ExprId target_id =
                ctx.program.arena.expr_children[stmt.kids.begin + i];
            ControlPropertyAccess access;
            bool is_property = false;
            if (const ast::Expr* target_expr =
                    ast::expr_at(ctx.program, target_id);
                target_expr != nullptr &&
                target_expr->kind == ast::ExprKind::Member) {
                if (auto status = resolve_control_property(
                        ctx, *target_expr, access, is_property);
                    !status.ok()) {
                    return status;
                }
            }
            if (is_property) {
                auto property_type =
                    property_value_type(*access.property);
                if (!property_type.ok() ||
                    property_type.value() != ValueType::Text) {
                    return common::Status::failure(
                        "codegen: 控件/窗口 \"" + access.control_name +
                        "\" 的属性 \"" + access.property->name +
                        "\" 不是文本属性，拒绝文本连续赋值");
                }
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
                if (auto status = emit_control_property_write_prepared(
                        ctx, access, ValueType::Text, TextOwner::None);
                    !status.ok()) {
                    return status;
                }
                continue;
            }
            // B113：带副作用文本源 + 多目标中的数组元素目标。emit_store_text_eax
            // 已经用 emit_lvalue_address 取址（支持 Index）；这里只补元素类型
            // 校验并沿用链级“每目标深拷贝（Const 共享）/释放旧元素”语义。
            const ast::Expr* text_target_expr =
                ast::expr_at(ctx.program, target_id);
            if (text_target_expr != nullptr &&
                text_target_expr->kind == ast::ExprKind::Index) {
                auto found = array_ref_for_index(ctx, *text_target_expr);
                if (!found.ok()) return found.status();
                const ArrayRef& ref = found.value();
                if (ref.element_is_component || ref.element_is_class ||
                    ref.element_is_struct ||
                    ref.element_type != ValueType::Text) {
                    return common::Status::failure(
                        "codegen: text assignment chain target is not text");
                }
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
                if (owner != TextOwner::Const) {
                    emit_text_deep_copy_eax(ctx);
                }
                if (auto status = emit_store_text_eax(ctx, target_id);
                    !status.ok()) {
                    return status;
                }
                continue;
            }
            auto target = resolve_lvalue(ctx, target_id);
            if (!target.ok()) return target.status();
            if (target.value().is_struct ||
                target.value().type != ValueType::Text) {
                return common::Status::failure(
                    "codegen: text assignment chain target is not text");
            }
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            if (owner != TextOwner::Const) {
                emit_text_deep_copy_eax(ctx);
            }
            if (auto status = emit_store_text_eax(ctx, target_id);
                !status.ok()) {
                return status;
            }
        }
        ctx.emitter.pop_r32(Reg::eax);
        if (owner == TextOwner::Owned) {
            emit_text_free_eax(ctx);
        }
        return {};
    }

    // T22c：变体型连续赋值（ECL tmp/t22c-probes 实测）。
    //   - pA/pF：源只求值一次，每个目标各自 clone-new 独立 16B 块
    //     （VariantCopy）后析构/释放旧块并安装；改一个目标不影响其它
    //     目标或源（绝不共享块指针）。
    //   - pB：owned 源（库/方法返回的临时 16B 块）在链尾释放一次。
    //   - pC/pD：变体型源 + 非变体型目标（整数/文本）→ ECL 10044；
    //     pE：源与某目标指向同一变量 → ECL 10092。
    if (chain_type == ValueType::Variant) {
        X86Emitter& e = ctx.emitter;
        // 先做静态目标校验（类型 + 源==目标），再求值源，避免发出半截
        // 代码。目标必须是变体型：ECL 不做任何转换（10044）。
        for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
            if (stmt.kids.begin + i >=
                ctx.program.arena.expr_children.size()) {
                return common::Status::failure(
                    "codegen: assignment chain target index out of range");
            }
            const ast::ExprId target_id =
                ctx.program.arena.expr_children[stmt.kids.begin + i];
            const ast::Expr* target_expr =
                ast::expr_at(ctx.program, target_id);
            if (target_expr != nullptr &&
                target_expr->kind == ast::ExprKind::Index) {
                // B108：数组/成员数组元素目标。ECL 支持变体型元素；元素
                // 类型不符时用元素类型名报 10044。
                auto arr = array_ref_for_index(ctx, *target_expr);
                if (!arr.ok()) return arr.status();
                const ArrayRef& ref = arr.value();
                if (ref.element_is_component || ref.element_is_class ||
                    ref.element_is_struct ||
                    ref.element_type != ValueType::Variant) {
                    std::string label;
                    if (ref.element_is_struct &&
                        ref.element_struct != nullptr) {
                        label = std::string(ast::string_at(
                            ctx.program, ref.element_struct->name));
                    } else if (ref.element_is_class &&
                               ref.element_class != nullptr) {
                        label = std::string(ast::string_at(
                            ctx.program, ref.element_class->name));
                    } else {
                        label = variant_chain_type_label(
                            ref.element_is_struct ? ValueType::Struct
                                                  : ref.element_type);
                    }
                    return common::Status::failure(
                        std::string("codegen: ECL_10044: 错误(10044): 不能将"
                                    "“变体型”数据转换到“") +
                        label + "”数据。");
                }
            } else {
                auto target = resolve_lvalue(ctx, target_id);
                if (!target.ok()) return target.status();
                if (target.value().is_struct ||
                    target.value().type != ValueType::Variant) {
                    const std::string label = variant_chain_target_type_label(
                        ctx, target_id, target.value());
                    return common::Status::failure(
                        std::string("codegen: ECL_10044: 错误(10044): 不能将"
                                    "“变体型”数据转换到“") +
                        label + "”数据。");
                }
            }
            if (same_whole_variable(ctx.program, stmt.expr_a, target_id)) {
                return common::Status::failure(
                    "codegen: ECL_10092: 错误(10092): 不能将变量自身赋值"
                    "给自身。");
            }
        }
        if (auto status = emit_expr(ctx, stmt.expr_a, 0); !status.ok()) {
            return status;
        }
        if (type_of(ctx, stmt.expr_a) != ValueType::Variant) {
            return common::Status::failure(
                "codegen: 变体型连续赋值需要变体型源（ECL 10044）");
        }
        const bool source_owned = ctx.expr_variant_owned;
        e.push_r32(Reg::eax);  // [esp] = 源块
        for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
            const ast::ExprId target_id =
                ctx.program.arena.expr_children[stmt.kids.begin + i];
            const ast::Expr* target_expr =
                ast::expr_at(ctx.program, target_id);
            // eax = 源块的独立深拷贝（新 16B VARIANT 块）。
            e.mov_r32_mem(Reg::eax, mem(Reg::esp));
            emit_variant_copy_new_from(ctx, Reg::eax);
            e.push_r32(Reg::eax);  // [esp] = 新块，+4 = 源块
            // B108：数组/成员数组元素目标直接取元素地址；其余走左值存储。
            if (target_expr != nullptr &&
                target_expr->kind == ast::ExprKind::Index) {
                if (auto status = emit_array_element_address(
                        ctx, *target_expr, Reg::edx);
                    !status.ok()) {
                    return status;
                }
            } else {
                auto target = resolve_lvalue(ctx, target_id);
                if (!target.ok()) return target.status();
                if (auto status =
                        emit_lvalue_storage(ctx, target.value(), Reg::edx);
                    !status.ok()) {
                    return status;
                }
            }
            e.push_r32(Reg::edx);  // [esp] = 目标地址，+4 = 新块，+8 = 源块
            e.mov_r32_mem(Reg::ecx, mem(Reg::edx));  // 旧块
            const LabelId skip_free = e.create_label();
            e.cmp_r32_mem(Reg::ecx, mem(Reg::esp, 8));  // 旧 == 源？
            e.jcc_label(Condition::e, skip_free);
            e.cmp_r32_mem(Reg::ecx, mem(Reg::esp, 4));  // 旧 == 新？
            e.jcc_label(Condition::e, skip_free);
            emit_variant_clear_free(ctx, Reg::ecx);
            e.bind_label(skip_free);
            e.pop_r32(Reg::edx);
            e.pop_r32(Reg::eax);  // 新块
            e.mov_mem_r32(mem(Reg::edx), Reg::eax);  // 安装
        }
        e.pop_r32(Reg::eax);  // 源块
        if (source_owned) emit_variant_clear_free(ctx, Reg::eax);
        ctx.expr_variant_owned = false;
        return {};
    }
    // 本批（§1）：对象连续赋值（ECL comobj_chain OBJ）。源只求值一次：
    //   源 Owned（库返回的临时块）：首目标**转移**（清旧+安装），其余目标
    //       各 clone-new（ObjCopy/AddRef）；
    //   源非 Owned（对象变量/成员/元素）：全部目标各自 clone-new。
    // 每个目标清旧前都做“旧块 == 源块 / 旧块 == 新块”守卫，杜绝 double-free。
    if (chain_type == ValueType::Object) {
        X86Emitter& e = ctx.emitter;
        if (auto status = emit_expr(ctx, stmt.expr_a, 0); !status.ok()) {
            return status;
        }
        const bool source_owned = ctx.expr_object_owner == ObjectOwner::Owned;
        e.push_r32(Reg::eax);  // [esp] = 源块
        // B114：目标可为对象数组元素（Index）。元素槽地址经
        // emit_array_element_address 计算，其余（变量/成员）仍走
        // resolve_lvalue + emit_lvalue_storage。元素必须是内建 `对象`
        //（类/结构/组件元素走各自专用链分支）。
        auto object_target_slot = [&](ast::ExprId tid,
                                      Reg reg) -> common::Status {
            const ast::Expr* target_expr = ast::expr_at(ctx.program, tid);
            if (target_expr != nullptr &&
                target_expr->kind == ast::ExprKind::Index) {
                auto found = array_ref_for_index(ctx, *target_expr);
                if (!found.ok()) return found.status();
                const ArrayRef& ref = found.value();
                if (ref.element_is_component || ref.element_is_class ||
                    ref.element_is_struct ||
                    ref.element_type != ValueType::Object) {
                    return common::Status::failure(
                        "codegen: object assignment chain target is not an "
                        "object");
                }
                return emit_array_element_address(ctx, *target_expr, reg);
            }
            auto target = resolve_lvalue(ctx, tid);
            if (!target.ok()) return target.status();
            if (target.value().is_struct ||
                target.value().type != ValueType::Object) {
                return common::Status::failure(
                    "codegen: object assignment chain target is not an "
                    "object");
            }
            return emit_lvalue_storage(ctx, target.value(), reg);
        };
        bool transferred = false;
        for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
            if (stmt.kids.begin + i >=
                ctx.program.arena.expr_children.size()) {
                return common::Status::failure(
                    "codegen: assignment chain target index out of range");
            }
            const ast::ExprId target_id =
                ctx.program.arena.expr_children[stmt.kids.begin + i];
            if (source_owned && !transferred) {
                // 首目标转移：ObjClear/MFree 旧目标 → 直接安装源块。
                if (auto status = object_target_slot(target_id, Reg::edx);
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
                e.mov_r32_mem(Reg::eax, mem(Reg::esp));
                e.mov_mem_r32(mem(Reg::edx), Reg::eax);  // 转移 install
                transferred = true;
                continue;
            }
            // 其余目标：克隆新块（ObjCopy/AddRef）→ 清旧 → 安装。
            e.mov_r32_mem(Reg::eax, mem(Reg::esp));  // 源块
            emit_object_copy_new_from(ctx, Reg::eax);
            e.push_r32(Reg::eax);  // [esp] = 新块，+4 源块
            if (auto status = object_target_slot(target_id, Reg::edx);
                !status.ok()) {
                return status;
            }
            e.push_r32(Reg::edx);  // [esp] = 目标地址，+4 新块，+8 源块
            e.mov_r32_mem(Reg::ecx, mem(Reg::edx));  // 旧块
            const LabelId skip_free = e.create_label();
            e.cmp_r32_mem(Reg::ecx, mem(Reg::esp, 8));  // 旧 == 源？
            e.jcc_label(Condition::e, skip_free);
            e.cmp_r32_mem(Reg::ecx, mem(Reg::esp, 4));  // 旧 == 新？
            e.jcc_label(Condition::e, skip_free);
            emit_object_clear_free(ctx, Reg::ecx);
            e.bind_label(skip_free);
            e.pop_r32(Reg::edx);
            e.pop_r32(Reg::eax);  // 新块
            e.mov_mem_r32(mem(Reg::edx), Reg::eax);
        }
        if (source_owned && !transferred) {
            // 源 Owned 但没有目标接管（零目标）：释放临时源块。
            e.mov_r32_mem(Reg::eax, mem(Reg::esp));
            emit_object_clear_free(ctx, Reg::eax);
        }
        e.add_r32_imm32(Reg::esp, 4);  // 丢弃源块槽
        ctx.expr_object_owner = ObjectOwner::None;
        return {};
    }
    // 类源连续赋值（ECL pD_chain_class 运行/OBJ 实测：`连续赋值 (c, a, b)`
    // 源只求值一次，每个目标各自 clone-new 深拷贝源对象、按运行期类析构
    // 并释放目标旧块后安装新块；之后修改源/其它目标互不影响）。此前落到
    // 下面的标量通用路径，把源对象块指针 4B 浅存，导致别名/双释放。
    {
        const ClassLayout* chain_source_class = nullptr;
        if (auto source_code = expression_type_code(ctx, stmt.expr_a, 0);
            source_code.ok()) {
            chain_source_class =
                ctx.data_layout.find_class(source_code.value());
        }
        if (chain_source_class != nullptr) {
            X86Emitter& e = ctx.emitter;
            if (auto status = emit_expr(ctx, stmt.expr_a, 0);
                !status.ok()) {
                return status;
            }
            const bool source_owned =
                ctx.expr_class_owner == ClassOwner::Owned;
            e.push_r32(Reg::eax);  // [esp] = 源对象块
            bool transferred = false;
            for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
                if (stmt.kids.begin + i >=
                    ctx.program.arena.expr_children.size()) {
                    return common::Status::failure(
                        "codegen: assignment chain target index out of range");
                }
                const ast::ExprId target_id =
                    ctx.program.arena.expr_children[stmt.kids.begin + i];
                auto target_code = expression_type_code(ctx, target_id, 0);
                if (!target_code.ok()) return target_code.status();
                const ClassLayout* target_class =
                    ctx.data_layout.find_class(target_code.value());
                if (target_class == nullptr) {
                    return common::Status::failure(
                        "codegen: class assignment chain target is not a "
                        "class");
                }
                if (chain_source_class->type_code != target_class->type_code &&
                    !chain_source_class->derived_from(
                        target_class->type_code)) {
                    return common::Status::failure(
                        "codegen: cannot assign class \"" +
                        std::string(ast::string_at(ctx.program,
                                                    chain_source_class->name)) +
                        "\" to \"" +
                        std::string(ast::string_at(ctx.program,
                                                    target_class->name)) +
                        "\" in assignment chain");
                }
                if (auto status = emit_lvalue_address(ctx, target_id,
                                                       Reg::edx);
                    !status.ok()) {
                    return status;
                }
                e.push_r32(Reg::edx);  // [esp]=目标槽地址，+4=源块
                if (source_owned && !transferred) {
                    // 首目标转移 owned 源块：旧块 == 源块时跳过析构/释放。
                    e.mov_r32_mem(Reg::ecx, mem(Reg::esp, 4));  // 源块
                    e.mov_r32_mem(Reg::eax, mem(Reg::edx));     // 旧块
                    const LabelId same = e.create_label();
                    e.cmp_r32_r32(Reg::eax, Reg::ecx);
                    e.jcc_label(Condition::e, same);
                    if (auto status = emit_class_runtime_destroy_ptr(
                            ctx, *target_class, Reg::eax);
                        !status.ok()) {
                        return status;
                    }
                    e.mov_r32_mem(Reg::edx, mem(Reg::esp));  // 目标槽地址
                    e.mov_r32_mem(Reg::eax, mem(Reg::edx));
                    const LabelId no_free = e.create_label();
                    e.test_r32_r32(Reg::eax, Reg::eax);
                    e.jcc_label(Condition::e, no_free);
                    e.push_r32(Reg::eax);
                    emit_heap_call(ctx, "_krnl_MFree");
                    e.add_r32_imm32(Reg::esp, 4);
                    e.bind_label(no_free);
                    e.bind_label(same);
                    e.mov_r32_mem(Reg::edx, mem(Reg::esp));
                    e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
                    e.mov_mem_r32(mem(Reg::edx), Reg::eax);
                    e.add_r32_imm32(Reg::esp, 4);  // 丢目标槽
                    transferred = true;
                } else {
                    // 其余目标：按源运行期类 clone-new，再析构/释放旧块。
                    e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
                    if (auto status = emit_clone_class_element_eax(
                            ctx, *chain_source_class);
                        !status.ok()) {
                        return status;
                    }
                    e.push_r32(Reg::eax);  // [esp]=新块，+4=目标槽，+8=源块
                    e.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));
                    e.mov_r32_mem(Reg::ecx, mem(Reg::edx));  // 旧块
                    const LabelId same = e.create_label();
                    e.cmp_r32_mem(Reg::ecx, mem(Reg::esp, 8));  // 旧==源？
                    e.jcc_label(Condition::e, same);
                    e.cmp_r32_mem(Reg::ecx, mem(Reg::esp));  // 旧==新？
                    e.jcc_label(Condition::e, same);
                    if (auto status = emit_class_runtime_destroy_ptr(
                            ctx, *target_class, Reg::ecx);
                        !status.ok()) {
                        return status;
                    }
                    e.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));
                    e.mov_r32_mem(Reg::eax, mem(Reg::edx));
                    const LabelId no_free = e.create_label();
                    e.test_r32_r32(Reg::eax, Reg::eax);
                    e.jcc_label(Condition::e, no_free);
                    e.push_r32(Reg::eax);
                    emit_heap_call(ctx, "_krnl_MFree");
                    e.add_r32_imm32(Reg::esp, 4);
                    e.bind_label(no_free);
                    e.bind_label(same);
                    e.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));
                    e.mov_r32_mem(Reg::eax, mem(Reg::esp));  // 新块
                    e.mov_mem_r32(mem(Reg::edx), Reg::eax);
                    e.add_r32_imm32(Reg::esp, 8);  // 丢新块+目标槽
                }
            }
            if (source_owned && !transferred) {
                // 零目标 / 全部跳过转移：释放未被目标接管的临时源块。
                e.mov_r32_mem(Reg::eax, mem(Reg::esp));
                if (auto status = emit_class_runtime_destroy_ptr(
                        ctx, *chain_source_class, Reg::eax);
                    !status.ok()) {
                    return status;
                }
                e.mov_r32_mem(Reg::eax, mem(Reg::esp));
                const LabelId no_free = e.create_label();
                e.test_r32_r32(Reg::eax, Reg::eax);
                e.jcc_label(Condition::e, no_free);
                e.push_r32(Reg::eax);
                emit_heap_call(ctx, "_krnl_MFree");
                e.add_r32_imm32(Reg::esp, 4);
                e.bind_label(no_free);
            }
            e.add_r32_imm32(Reg::esp, 4);  // 丢弃源块槽
            ctx.expr_class_owner = ClassOwner::None;
            return {};
        }
    }
    // B113：结构源连续赋值（ECL tmp/b113 实测）：
    //   - 借用/纯读取源（变量/成员/元素/多项选择）→ 逐目标复用普通赋值
    //     发射（emit_struct_assign / emit_assign_array_element）。纯读取源
    //     重复求值不改变值，语义等价；
    //   - owned 源（结构返回调用/元素型属性）→ 源只求值一次，首目标**转移**
    //     源块（析构/释放旧块后安装），其余目标 clone-new 深拷贝；链尾释放
    //     未被接管的临时源块。每目标均在析构旧块前做“旧==源/旧==新”守卫。
    // 目标可为整结构变量/结构成员（emit_lvalue_address 求 4B 指针槽地址），
    // 也可为结构数组元素（Index → 元素槽地址）。
    if (chain_type == ValueType::Struct && !source_all) {
        const ast::Expr* struct_src_expr =
            ast::expr_at(ctx.program, stmt.expr_a);
        const StructLayout* struct_src_layout = nullptr;
        if (auto src_code = expression_type_code(ctx, stmt.expr_a, 0);
            src_code.ok()) {
            struct_src_layout =
                ctx.data_layout.find_struct(src_code.value());
        }
        if (struct_src_layout != nullptr) {
            const bool struct_choose = is_choose_call(ctx, struct_src_expr);
            const bool struct_src_owned =
                !struct_choose && struct_src_expr != nullptr &&
                (struct_src_expr->kind == ast::ExprKind::CallExpr ||
                 is_owned_struct_property_value(ctx, *struct_src_expr));
            if (!struct_src_owned) {
                for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
                    if (stmt.kids.begin + i >=
                        ctx.program.arena.expr_children.size()) {
                        return common::Status::failure(
                            "codegen: assignment chain target index out of "
                            "range");
                    }
                    ast::Stmt assignment = stmt;
                    assignment.expr_a = ctx.program.arena.expr_children[
                        stmt.kids.begin + i];
                    assignment.expr_b = stmt.expr_a;
                    if (auto status = emit_assign(ctx, assignment);
                        !status.ok()) {
                        return status;
                    }
                }
                return {};
            }
            if (auto status = validate_member_arrays_copy(
                    ctx, struct_src_layout->fields);
                !status.ok()) {
                return status;
            }
            X86Emitter& e = ctx.emitter;
            if (auto status = emit_expr(ctx, stmt.expr_a, 0); !status.ok()) {
                return status;
            }
            if (ctx.expr_struct_owner != StructOwner::Owned) {
                return common::Status::failure(
                    "codegen: 结构连续赋值源不是 owned 结构块");
            }
            e.push_r32(Reg::eax);  // [esp] = 源块
            bool struct_transferred = false;
            for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
                if (stmt.kids.begin + i >=
                    ctx.program.arena.expr_children.size()) {
                    return common::Status::failure(
                        "codegen: assignment chain target index out of range");
                }
                const ast::ExprId target_id =
                    ctx.program.arena.expr_children[stmt.kids.begin + i];
                auto target_code = expression_type_code(ctx, target_id, 0);
                if (!target_code.ok()) return target_code.status();
                const StructLayout* target_layout =
                    ctx.data_layout.find_struct(target_code.value());
                if (target_layout == nullptr) {
                    return common::Status::failure(
                        "codegen: 结构连续赋值目标不是结构值");
                }
                if (target_layout != struct_src_layout) {
                    return common::Status::failure(
                        "codegen: struct assignment type mismatch");
                }
                if (auto status =
                        emit_lvalue_address(ctx, target_id, Reg::edx);
                    !status.ok()) {
                    return status;
                }
                e.push_r32(Reg::edx);  // [esp]=目标槽，+4=源块
                if (!struct_transferred) {
                    // 首目标转移 owned 源块：旧块 == 源块时跳过析构/释放。
                    e.mov_r32_mem(Reg::ecx, mem(Reg::edx));  // 旧块
                    const LabelId same = e.create_label();
                    e.cmp_r32_mem(Reg::ecx, mem(Reg::esp, 4));
                    e.jcc_label(Condition::e, same);
                    if (auto status = emit_destroy_struct_element_block(
                            ctx, *target_layout, Reg::ecx);
                        !status.ok()) {
                        return status;
                    }
                    e.bind_label(same);
                    e.mov_r32_mem(Reg::edx, mem(Reg::esp));
                    e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
                    e.mov_mem_r32(mem(Reg::edx), Reg::eax);
                    e.add_r32_imm32(Reg::esp, 4);  // 丢目标槽
                    struct_transferred = true;
                } else {
                    // 其余目标：按源布局 clone-new，再析构/释放旧块后安装。
                    e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));  // 源块
                    if (auto status = emit_clone_struct_element_eax(
                            ctx, *struct_src_layout);
                        !status.ok()) {
                        return status;
                    }
                    e.push_r32(Reg::eax);  // [esp]=新块，+4=目标槽，+8=源块
                    e.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));  // 目标槽
                    e.mov_r32_mem(Reg::ecx, mem(Reg::edx));     // 旧块
                    const LabelId same = e.create_label();
                    e.cmp_r32_mem(Reg::ecx, mem(Reg::esp, 8));  // 旧==源？
                    e.jcc_label(Condition::e, same);
                    e.cmp_r32_mem(Reg::ecx, mem(Reg::esp));  // 旧==新？
                    e.jcc_label(Condition::e, same);
                    if (auto status = emit_destroy_struct_element_block(
                            ctx, *target_layout, Reg::ecx);
                        !status.ok()) {
                        return status;
                    }
                    e.bind_label(same);
                    e.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));
                    e.mov_r32_mem(Reg::eax, mem(Reg::esp));  // 新块
                    e.mov_mem_r32(mem(Reg::edx), Reg::eax);
                    e.add_r32_imm32(Reg::esp, 8);  // 丢新块+目标槽
                }
            }
            if (!struct_transferred) {
                // 零目标/无目标接管：析构并释放临时源块。
                e.mov_r32_mem(Reg::eax, mem(Reg::esp));
                if (auto status = emit_destroy_struct_element_block(
                        ctx, *struct_src_layout, Reg::eax);
                    !status.ok()) {
                    return status;
                }
            }
            e.add_r32_imm32(Reg::esp, 4);  // 丢弃源块槽
            ctx.expr_struct_owner = StructOwner::None;
            return {};
        }
    }

    // C10-3：通用型源 + 数值/逻辑目标（ECL p32 OBJ 0x203..0x2e9）：源值
    // 只求值一次并保存为 12B {lo,hi,dt}，每个目标各自按 dt 做数值分派后
    // 存储；结束后 dt∈{文本,字节集} 释放源临时块。控件属性目标按既有
    // 通用链路径处理（不改动该形态）。
    if (source_all) {
        bool has_property_target = false;
        for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
            if (stmt.kids.begin + i >=
                ctx.program.arena.expr_children.size()) {
                break;
            }
            const ast::Expr* target_expr = ast::expr_at(
                ctx.program, ctx.program.arena.expr_children[
                                 stmt.kids.begin + i]);
            if (target_expr == nullptr ||
                target_expr->kind != ast::ExprKind::Member) {
                continue;
            }
            ControlPropertyAccess access;
            bool is_property = false;
            if (auto status = resolve_control_property(
                    ctx, *target_expr, access, is_property);
                status.ok() && is_property) {
                has_property_target = true;
                break;
            }
        }
        if (!has_property_target) {
            if (auto status = emit_expr(ctx, stmt.expr_a, 0); !status.ok()) {
                return status;
            }
            if (!ctx.expr_all_valid) {
                // 静态 ALL 但没有运行期三寄存器（例如未建模的 DLL 通用型
                // 返回）：保持旧 4B 规则，避免把既有可编译代码变成错误。
                ctx.emitter.push_r32(Reg::eax);
                for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
                    if (stmt.kids.begin + i >=
                        ctx.program.arena.expr_children.size()) {
                        return common::Status::failure(
                            "codegen: assignment chain target index out of "
                            "range");
                    }
                    const ast::ExprId target_id =
                        ctx.program.arena.expr_children[stmt.kids.begin + i];
                    auto target = resolve_lvalue(ctx, target_id);
                    if (!target.ok()) return target.status();
                    if (target.value().is_struct) {
                        return common::Status::failure(
                            "codegen not implemented for struct in "
                            "assignment chain");
                    }
                    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
                    if (auto status = emit_store_lvalue(
                            ctx, target.value(), ValueType::Int);
                        !status.ok()) {
                        return status;
                    }
                    if (target.value().type == ValueType::Double) {
                        ctx.emitter.fstp_st(0);
                    }
                }
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
                ctx.emitter.add_r32_imm32(Reg::esp, 4);
                return {};
            }
            ctx.emitter.sub_r32_imm32(Reg::esp, 12);
            ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);
            ctx.emitter.mov_mem_r32(mem(Reg::esp, 4), Reg::edx);
            ctx.emitter.mov_mem_r32(mem(Reg::esp, 8), Reg::ecx);
            for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
                if (stmt.kids.begin + i >=
                    ctx.program.arena.expr_children.size()) {
                    return common::Status::failure(
                        "codegen: assignment chain target index out of range");
                }
                const ast::ExprId target_id =
                    ctx.program.arena.expr_children[stmt.kids.begin + i];
                auto target = resolve_lvalue(ctx, target_id);
                if (!target.ok()) return target.status();
                if (target.value().is_struct) {
                    return common::Status::failure(
                        "codegen not implemented for struct in assignment "
                        "chain");
                }
                const ValueType target_type = target.value().type;
                if (target_type == ValueType::Text ||
                    target_type == ValueType::Binary ||
                    target_type == ValueType::Statement) {
                    // 混合类型连续赋值（数值首个目标 + 文本/字节集/语句型
                    // 目标）需要逐目标做不同消费转换；当前不支持，明确报错，
                    // 避免按整数指针写入文本/字节集槽或截断语句型 8B。
                    return common::Status::failure(
                        "codegen not implemented for mixed-type generic "
                        "assignment chain");
                }
                const ValueType store_type =
                    (target_type == ValueType::Double ||
                     target_type == ValueType::Long ||
                     target_type == ValueType::Float)
                        ? target_type
                        : ValueType::Int;
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
                ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, 8));
                emit_all_to_scalar(ctx, store_type);
                if (auto status =
                        emit_store_lvalue(ctx, target.value(), store_type);
                    !status.ok()) {
                    return status;
                }
                if (target_type == ValueType::Double) {
                    ctx.emitter.fstp_st(0);  // 丢弃本次赋值保留的副本
                }
            }
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, 8));
            emit_all_release_if_owned(ctx);
            ctx.emitter.add_r32_imm32(Reg::esp, 12);
            ctx.expr_all_valid = false;
            ctx.expr_all_owned = false;
            return {};
        }
    }
    if (auto status = emit_expr(ctx, stmt.expr_a, 0); !status.ok()) {
        return status;
    }
    const ValueType value_type = type_of(ctx, stmt.expr_a);
    const bool double_value = value_type == ValueType::Double;
    // C90-1a：语句型连续赋值按 8B 成对暂存（EDX:EAX）。
    const bool pair_value = value_type == ValueType::Statement;
    if (double_value) {
        ctx.emitter.sub_r32_imm32(Reg::esp, 8);
        ctx.emitter.fstp_mem64(mem(Reg::esp));
    } else if (pair_value) {
        ctx.emitter.push_r32(Reg::edx);
        ctx.emitter.push_r32(Reg::eax);
    } else {
        ctx.emitter.push_r32(Reg::eax);
    }

    for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
        if (stmt.kids.begin + i >= ctx.program.arena.expr_children.size()) {
            return common::Status::failure(
                "codegen: assignment chain target index out of range");
        }
        const ast::ExprId target_id =
            ctx.program.arena.expr_children[stmt.kids.begin + i];
        ControlPropertyAccess access;
        bool is_property = false;
        if (const ast::Expr* target_expr =
                ast::expr_at(ctx.program, target_id);
            target_expr != nullptr &&
            target_expr->kind == ast::ExprKind::Member) {
            if (auto status = resolve_control_property(
                    ctx, *target_expr, access, is_property);
                !status.ok()) {
                return status;
            }
        }
        if (is_property) {
            if (double_value) {
                ctx.emitter.fld_mem64(mem(Reg::esp));
            } else {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            }
            std::uint32_t source_type_code = 0;
            if (auto code = expression_type_code(ctx, stmt.expr_a, 0);
                code.ok()) {
                source_type_code = code.value();
            }
            if (auto status = emit_control_property_write_prepared(
                    ctx, access, value_type, TextOwner::None,
                    expr_is_all_type(ctx, stmt.expr_a), source_type_code);
                !status.ok()) {
                return status;
            }
            continue;
        }
        // B113：多目标 + 带副作用标量源且目标含数组元素
        //（`连续赋值(造整数(), ia[1], ia[2])`）。源已在循环前只求值一次
        // 并暂存于栈；这里直接按元素地址写入，镜像
        // emit_assign_array_element 尾部的元素类型转换，避免
        // resolve_lvalue 对 Index 报“not implemented for assignment target Index”。
        const ast::Expr* index_target_expr =
            ast::expr_at(ctx.program, target_id);
        if (index_target_expr != nullptr &&
            index_target_expr->kind == ast::ExprKind::Index) {
            auto found = array_ref_for_index(ctx, *index_target_expr);
            if (!found.ok()) return found.status();
            const ArrayRef& ref = found.value();
            const bool scalar_element =
                !ref.element_is_component && !ref.element_is_class &&
                !ref.element_is_struct &&
                ref.element_type != ValueType::Variant &&
                ref.element_type != ValueType::Object &&
                ref.element_type != ValueType::Text &&
                ref.element_type != ValueType::Binary;
            if (!scalar_element) {
                return common::Status::failure(
                    "codegen: 多目标连续赋值的数组元素暂只支持数值/逻辑/"
                    "语句型元素");
            }
            if (pair_value && ref.element_type != ValueType::Statement) {
                return common::Status::failure(
                    "codegen: 语句型连续赋值只能写入语句型目标");
            }
            if (auto status = emit_array_element_address(
                    ctx, *index_target_expr, Reg::edx);
                !status.ok()) {
                return status;
            }
            ctx.emitter.mov_r32_r32(Reg::ecx, Reg::edx);  // 元素地址
            if (double_value) {
                ctx.emitter.fld_mem64(mem(Reg::esp));  // st0 = 值
            } else if (pair_value) {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
                ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));
            } else {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            }
            if (ref.element_type == ValueType::Long) {
                emit_value_to_long(ctx, value_type);
                ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
                ctx.emitter.mov_mem_r32(mem(Reg::ecx, 4), Reg::edx);
            } else if (ref.element_type == ValueType::Statement) {
                if (auto status = emit_value_to_statement(ctx, value_type);
                    !status.ok()) {
                    return status;
                }
                ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
                ctx.emitter.mov_mem_r32(mem(Reg::ecx, 4), Reg::edx);
            } else if (ref.element_type == ValueType::Float) {
                emit_value_to_float(ctx, value_type);
                ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
            } else if (ref.element_size == 8) {
                emit_value_to_double(ctx, value_type);
                ctx.emitter.fld_st(0);
                ctx.emitter.fstp_mem64(mem(Reg::ecx));
                ctx.emitter.fstp_st(0);  // 丢弃本次赋值保留的副本
            } else {
                emit_value_to_int(ctx, value_type);
                emit_array_element_store_int(ctx, ref, Reg::ecx);
            }
            continue;
        }
        auto target = resolve_lvalue(ctx, target_id);
        if (!target.ok()) return target.status();
        if (target.value().is_struct) {
            return common::Status::failure(
                "codegen not implemented for struct in assignment chain");
        }
        // 类目标必须走上面的类源分支（深拷贝/析构旧值）；能到达这里说明
        // 源类型无法静态识别为类，绝不能再按 4B 标量浅存对象块指针。
        if (auto target_code = expression_type_code(ctx, target_id, 0);
            target_code.ok() &&
            ctx.data_layout.find_class(target_code.value()) != nullptr) {
            return common::Status::failure(
                "codegen: class assignment chain requires a class source");
        }
        if (double_value) {
            ctx.emitter.fld_mem64(mem(Reg::esp));
        } else if (pair_value) {
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));
        } else {
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
        }
        if (pair_value && target.value().type != ValueType::Statement) {
            return common::Status::failure(
                "codegen: 语句型连续赋值只能写入语句型目标");
        }
        if (auto status = emit_store_lvalue(ctx, target.value(), value_type);
            !status.ok()) {
            return status;
        }
        if (target.value().type == ValueType::Double) {
            ctx.emitter.fstp_st(0);  // 丢弃本次赋值保留的副本
        }
    }

    if (double_value) {
        ctx.emitter.fld_mem64(mem(Reg::esp));
        ctx.emitter.add_r32_imm32(Reg::esp, 8);
        ctx.emitter.fstp_st(0);  // 语句丢弃结果
    } else if (pair_value) {
        ctx.emitter.add_r32_imm32(Reg::esp, 8);  // 丢弃成对暂存值
    } else {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
        ctx.emitter.add_r32_imm32(Reg::esp, 4);
    }
    return {};
}

common::Status emit_return(Context& ctx, const ast::Stmt& stmt_in) {
    // B27-R3：`返回(复制易包常量(x))` 的 662 透明解包，让类/结构返回值
    // 按实参本身的 kind/所有权走 clone-new 或 owned 转移。ALL 返回类型
    // 不解包：其 ABI 依赖 662 发射器给出的 {lo,hi,dt} 三寄存器原样转发。
    ast::Stmt stmt = stmt_in;
    if ((ctx.method.ret_type & ~0x20000000u) != kDtAll) {
        stmt.expr_a = transparent_clone_const_arg(ctx, stmt.expr_a);
    }
    // 0x0D 外部易包方法的 19B 声明桩：bind 为保留派发签名补了合成的
    // `Return Empty`（LitKind::Empty，推断类型 unknown）。本地桩体在派发
    // 模式下不会执行；按“无返回表达式”路径发射防御性默认值，避免把
    // Empty 当作结构/类基址（`struct base Literal`）或组件 8B 槽。
    const bool empty_literal_return = [&] {
        if (stmt.expr_a == 0) return false;
        const ast::Expr* expr = ast::expr_at(ctx.program, stmt.expr_a);
        return expr != nullptr && expr->kind == ast::ExprKind::Literal &&
               static_cast<ast::LitKind>(expr->lit_kind) ==
                   ast::LitKind::Empty;
    }();
    // W20c2（本批）：类返回值 ABI（ECL 实测）：被调方克隆一个新对象块、
    // 析构自己的局部后把块指针放在 EAX 返回，所有权转移给调用方。
    if (const ClassLayout* ret_class =
            ctx.data_layout.find_class(ctx.method.ret_type);
        ret_class != nullptr) {
        if (stmt.expr_a == 0 || empty_literal_return) {
            // 无返回表达式（ECL 报 10022）；防御性返回空块指针。
            ctx.emitter.mov_r32_imm32(Reg::eax, 0);
            ctx.emitter.jmp_label(ctx.epilogue);
            ctx.terminated = true;
            return {};
        }
        const ast::Expr* ret_expr =
            ast::expr_at(ctx.program, stmt.expr_a);
        if (ret_expr != nullptr &&
            ret_expr->kind == ast::ExprKind::CallExpr) {
            // 转发类调用结果：所有权直接转移，不再克隆（ECL 实测只有
            // 一次分配）。
            if (auto status = emit_expr(ctx, stmt.expr_a, 0);
                !status.ok()) {
                return status;
            }
            if (ctx.expr_class_owner != ClassOwner::Owned) {
                return common::Status::failure(
                    "codegen: 类返回表达式未产生 owned 对象块");
            }
        } else {
            if (auto status = emit_expr(ctx, stmt.expr_a, 0);
                !status.ok()) {
                return status;
            }
            // 源对象块指针（借用）压栈，按静态返回类分配足够容纳整条
            // 继承树的对象块（调用方可能以基类槽接收），再按运行期类
            // 深拷贝（不调用 `_初始化`）。
            std::uint32_t block_size = 0;
            for (const std::uint32_t tag : ret_class->chain) {
                if (const ClassLayout* item =
                        ctx.data_layout.find_class(tag);
                    item != nullptr && item->storage_size > block_size) {
                    block_size = item->storage_size;
                }
            }
            if (block_size == 0) {
                block_size = align4(
                    ret_class->size == 0 ? 4u : ret_class->size);
            }
            ctx.emitter.push_r32(Reg::eax);  // 源对象块
            ctx.emitter.push_imm32(block_size);
            emit_heap_call(ctx, "_krnl_MMalloc");
            ctx.emitter.add_r32_imm32(Reg::esp, 4);
            ctx.emitter.push_r32(Reg::eax);  // [esp]=新块，+4=源块
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, 4));
            if (auto status = emit_class_clone_to(ctx, *ret_class,
                                                  Reg::eax, Reg::ecx);
                !status.ok()) {
                return status;
            }
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            ctx.emitter.add_r32_imm32(Reg::esp, 8);
        }
        ctx.emitter.jmp_label(ctx.epilogue);
        ctx.terminated = true;
        return {};
    }
    // W20c1b：结构返回值（ECL 实测 ABI）：被调方在 EAX 返回一个**新堆块**
    //（MMalloc + 深拷贝拥有型字段），随后释放自己的局部；调用方拥有该块。
    if (const StructLayout* ret_struct =
            ctx.data_layout.find_struct(ctx.method.ret_type);
        ret_struct != nullptr) {
        const std::uint32_t size = ret_struct->size;
        if (stmt.expr_a == 0 || empty_literal_return) {
            // 无表达式：返回全零块（防御；ECL 通常要求显式返回值）。
            ctx.emitter.push_imm32(size);
            emit_heap_call(ctx, "_krnl_MMalloc");
            ctx.emitter.add_r32_imm32(Reg::esp, 4);
            std::uint32_t offset = 0;
            for (; offset + 4 <= size; offset += 4) {
                ctx.emitter.mov_mem_imm32(
                    mem(Reg::eax, static_cast<std::int32_t>(offset)), 0);
            }
            for (; offset < size; ++offset) {
                ctx.emitter.mov_m8_imm8(
                    mem(Reg::eax, static_cast<std::int32_t>(offset)), 0);
            }
            // 阶段 1：零块中的嵌套结构槽需构造有效内层块。
            if (struct_fields_have_owned_fields(ctx, ret_struct->fields)) {
                ctx.emitter.push_r32(Reg::ebx);
                ctx.emitter.mov_r32_r32(Reg::ebx, Reg::eax);
                auto construct = emit_container_construct_fields(
                    ctx, ret_struct->fields);
                ctx.emitter.pop_r32(Reg::ebx);
                if (!construct.ok()) return construct;
            }
        } else {
            const ast::Expr* ret_expr =
                ast::expr_at(ctx.program, stmt.expr_a);
            if (ret_expr != nullptr &&
                ret_expr->kind == ast::ExprKind::CallExpr) {
                // 转发结构调用结果：所有权直接转移，不再克隆
                //（ECL 实测：`返回 (f())` 只有一次分配）。
                if (auto status = emit_expr(ctx, stmt.expr_a, 0);
                    !status.ok()) {
                    return status;
                }
                if (ctx.expr_struct_owner != StructOwner::Owned) {
                    return common::Status::failure(
                        "codegen: 结构返回表达式未产生 owned 块");
                }
            } else {
                if (auto status =
                        emit_struct_address(ctx, stmt.expr_a, Reg::eax, 0);
                    !status.ok()) {
                    return status;
                }
                auto clone_plan = support_element_clone_plan(*ret_struct);
                if (!clone_plan.ok()) return clone_plan.status();
                ctx.emitter.push_r32(Reg::eax);  // 源块
                ctx.emitter.push_imm32(size);
                emit_heap_call(ctx, "_krnl_MMalloc");
                ctx.emitter.add_r32_imm32(Reg::esp, 4);
                ctx.emitter.push_r32(Reg::eax);  // [esp]=新块,[esp+4]=源块
                emit_clear_block(ctx, Reg::eax, size);
                if (clone_plan.value()) {
                    // 元素型支持库对象：新块 + 库 bit7 复制命令（ECL P6/P7
                    // OBJ：被调方把局部 CopyConstructor 成新块后返回）。
                    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, 4));
                    if (auto status = emit_support_copy_call(
                            ctx, *ret_struct, Reg::eax, Reg::ecx);
                        !status.ok()) {
                        return status;
                    }
                } else {
                    ctx.emitter.mov_r32_r32(Reg::edx, Reg::eax);
                    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
                    emit_struct_copy(ctx, size);
                    if (struct_fields_have_owned_fields(ctx,
                                                        ret_struct->fields)) {
                        ctx.emitter.push_r32(Reg::ebx);
                        ctx.emitter.push_r32(Reg::esi);
                        ctx.emitter.mov_r32_mem(Reg::ebx, mem(Reg::esp, 8));
                        ctx.emitter.mov_r32_mem(Reg::esi, mem(Reg::esp, 12));
                        std::vector<std::uint32_t> clone_path;
                        if (auto status = emit_owned_fields_clone_fields(
                                ctx, ret_struct->fields, 0, clone_path);
                            !status.ok()) {
                            return status;
                        }
                        ctx.emitter.pop_r32(Reg::esi);
                        ctx.emitter.pop_r32(Reg::ebx);
                    }
                }
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
                ctx.emitter.add_r32_imm32(Reg::esp, 8);
            }
        }
        ctx.emitter.jmp_label(ctx.epilogue);
        ctx.terminated = true;
        return {};
    }
    // 用户方法返回组件型支持库对象（ECL OBJ 实测 ABI）：EDX:EAX = {obj,unit}，
    // 无隐藏返回槽、普通 `ret N`；不 clone、不转移（直接复制源 8B 槽两 dword）。
    if (method_returns_support_component(ctx)) {
        const std::uint32_t ret_code = ctx.method.ret_type & ~0x20000000u;
        if (stmt.expr_a == 0 || empty_literal_return) {
            ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
            ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
        } else {
            // 静态窗口/控件对象引用（`窗口_主`、`按钮_测试`、`窗口.控件`）：
            // ECL OBJ 实测直接发 TAG 对——窗口 EAX=0x52 对象 TAG、
            // EDX=0x06 自身 TAG；控件 EAX=所属窗口对象 0x52 TAG、
            // EDX=控件 0x16 TAG（docs/reference/krnln-window-return-abi.md
            // §0.2、§2.1）。8B 局部/形参/全局 RefExpr 的 TAG 不在这些空间，
            // 不命中，落到下面的槽读取路径。
            const ast::Expr* ret_expr =
                ast::expr_at(ctx.program, stmt.expr_a);
            if (ret_expr != nullptr &&
                (ret_expr->kind == ast::ExprKind::RefExpr ||
                 ret_expr->kind == ast::ExprKind::Member)) {
                auto object = resolve_object_ref_expr(ctx, *ret_expr, 0);
                if (object.ok() && object.value().window_tag != 0 &&
                    object.value().unit_tag != 0) {
                    auto object_code =
                        object_ref_type_code(ctx, *ret_expr);
                    if (!object_code.ok()) return object_code.status();
                    if ((object_code.value() & ~0x20000000u) != ret_code) {
                        return common::Status::failure(
                            "codegen: 组件型返回值类型不匹配（目标 0x" +
                            tag_hex(ret_code) + "，源 0x" +
                            tag_hex(object_code.value() & ~0x20000000u) +
                            "）");
                    }
                    ctx.emitter.mov_r32_imm32(Reg::eax,
                                              object.value().window_tag);
                    ctx.emitter.mov_r32_imm32(Reg::edx,
                                              object.value().unit_tag);
                    ctx.emitter.jmp_label(ctx.epilogue);
                    ctx.terminated = true;
                    return {};
                }
            }
            // 组件型方法 `返回 (取标记组件 (1))`：ECL 1.2.5.7 在被调方内
            // 按目标声明类型做运行期检查后直接转发 EDX:EAX={obj,unit}，
            // 调用方无隐藏返回槽（tmp/r22-r2/win-ret_ecl.dis 0x19c-0x20b）。
            // `expression_type_code` 对单元命令返回 kDtAll，不能走下面的
            // 静态比较；只有单元结果命令走此特判，其它 kDtAll 源照旧拒绝。
            if (ret_expr != nullptr &&
                ret_expr->kind == ast::ExprKind::CallExpr) {
                const ast::Ref* call_ref =
                    ast::ref_at(ctx.program, ret_expr->ref);
                if (call_ref != nullptr &&
                    is_unit_result_command(ctx, *call_ref)) {
                    if (auto status = emit_unit_result_value(
                            ctx, *ret_expr, ret_code);
                        !status.ok()) {
                        return status;
                    }
                    ctx.emitter.jmp_label(ctx.epilogue);
                    ctx.terminated = true;
                    return {};
                }
            }
            auto src = expression_type_code(ctx, stmt.expr_a, 0);
            if (!src.ok()) return src.status();
            if ((src.value() & ~0x20000000u) != ret_code) {
                return common::Status::failure(
                    "codegen: 组件型返回值类型不匹配（目标 0x" +
                    tag_hex(ret_code) + "，源 0x" +
                    tag_hex(src.value() & ~0x20000000u) + "）");
            }
            if (ret_expr != nullptr &&
                ret_expr->kind == ast::ExprKind::CallExpr) {
                // 转发被调方法返回值：EDX:EAX 已是 {obj,unit}。
                if (auto status = emit_expr(ctx, stmt.expr_a, 0);
                    !status.ok()) {
                    return status;
                }
            } else {
                // 变量/形参/全局/字段/数组元素：8B 槽取两半。
                if (auto status = emit_storage_address(
                        ctx, stmt.expr_a, Reg::eax, 0);
                    !status.ok()) {
                    return status;
                }
                ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::eax, 4));
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::eax));
            }
        }
        ctx.emitter.jmp_label(ctx.epilogue);
        ctx.terminated = true;
        return {};
    }
    // C9-5：通用型（ALL, 0x80000000）返回值 ABI = {lo=EAX, hi=EDX, dt=ECX}
    // （docs/reference/generic-runtime-type-plan.md §3）。ECL 1.2.5.7 对
    // **具体类型**返回表达式只写 EAX、EDX/ECX 为垃圾（p1/p4/p16 缺陷）；
    // ecxx 默认实现正确 ABI（按表达式实际类型同时写 EAX/EDX/ECX），与
    // ECL 该缺陷行为不同，不复刻。
    if ((ctx.method.ret_type & ~0x20000000u) == kDtAll) {
        if (stmt.expr_a == 0 || empty_literal_return) {
            ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
            ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
            ctx.emitter.xor_r32_r32(Reg::ecx, Reg::ecx);
            ctx.emitter.jmp_label(ctx.epilogue);
            ctx.terminated = true;
            return {};
        }
        auto src_code = expression_type_code(ctx, stmt.expr_a, 0);
        // C10-3 / 批 101c：默认复刻 ECL 1.2.5.7——具体类型返回只写自然
        // 宽度寄存器（4B 值仅 EAX；double/日期/长整数写 EDX:EAX），
        // EDX/ECX 保持求值残留。`--strict-all-return` 恢复正确 ABI。
        const bool ecl_lean_all_return = !ctx.options.strict_all_return;
        // 批 101c：`通用型` 方法返回数值字面量数组 `{1,2}` 时，ECL 生成
        // **字节集字面量**（OBJ 仅 `mov eax,econst`），不是整数数组块。
        // ArrayHint 只存在于 txt 解析期且不写入 `.e`，因此这里按同一规则
        // （ByteSet 提示或纯数值字面量数组）兜底识别。
        const ast::Expr* ret_node = ast::expr_at(ctx.program, stmt.expr_a);
        const bool byteset_array_literal =
            ret_node != nullptr &&
            ret_node->kind == ast::ExprKind::Array &&
            (ret_node->u8b ==
                 static_cast<std::uint8_t>(ast::ArrayHint::ByteSet) ||
             is_plain_numeric_array_literal(ctx, stmt.expr_a));
        // B27-R3：662 在 ALL 返回中仍是透明节点，发射器已写好
        // {lo,hi,dt}，必须原样转发；不能因聚合实参的静态类型码变具体而
        // 走数值/变体型转换（否则变体型会被额外克隆）。
        const bool clone_const_wrapper = [&] {
            const ast::Expr* node =
                ast::expr_at(ctx.program, stmt.expr_a);
            if (node == nullptr ||
                node->kind != ast::ExprKind::CallExpr) {
                return false;
            }
            const ast::Ref* node_ref =
                ast::ref_at(ctx.program, node->ref);
            return node_ref != nullptr &&
                   node_ref->kind == ast::RefKind::Core &&
                   node_ref->tag == kCommandCloneConstData;
        }();
        const bool forward_all =
            clone_const_wrapper ||
            (src_code.ok() &&
             (src_code.value() & ~0x20000000u) == kDtAll);
        if (byteset_array_literal) {
            if (auto status = emit_byteset_literal(ctx, *ret_node);
                !status.ok()) {
                return status;
            }
        } else if (auto status = emit_expr(ctx, stmt.expr_a, 0);
                   !status.ok()) {
            return status;
        }
        if (!forward_all) {
            const ValueType value_type =
                byteset_array_literal ? ValueType::Binary
                                      : type_of(ctx, stmt.expr_a);
            if (byteset_array_literal) {
                // 静态 econst 块，不做深拷贝；strict 时补 EDX/ECX。
                if (!ecl_lean_all_return) {
                    ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
                    ctx.emitter.mov_r32_imm32(Reg::ecx, kDtBin);
                }
            } else if (value_type == ValueType::Double) {
                // double/日期时间在 ST0 → EDX:EAX 位模式（ECL ALL 8B 约定）。
                ctx.emitter.sub_r32_imm32(Reg::esp, 8);
                ctx.emitter.fstp_mem64(mem(Reg::esp));
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
                // R13-1：ECL 对 Double 仍写 EDX:EAX（compat 只抑制 ECX
                // 的 dt 写入），EDX 永不休略。
                ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));
                ctx.emitter.add_r32_imm32(Reg::esp, 8);
            } else if (value_type == ValueType::Long) {
                // 值已在 EDX:EAX。
            } else if (value_type == ValueType::Float) {
                // float32 原始位在 EAX，高半为 0。
                if (!ecl_lean_all_return) {
                    ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
                }
            } else if (value_type == ValueType::Text) {
                // 借用文本（参数/局部/成员）先深拷贝；常量(econst)/owned
                // 临时块直接转移（ECL p3 0x202/0x22e 深拷贝形态）。
                if (ctx.expr_owner == TextOwner::Borrowed) {
                    emit_text_deep_copy_eax(ctx);
                }
                if (!ecl_lean_all_return) {
                    ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
                }
            } else if (value_type == ValueType::Binary) {
                if (ctx.expr_bin_owner != BinOwner::Owned) {
                    emit_bin_deep_copy_eax(ctx);
                }
                if (!ecl_lean_all_return) {
                    ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
                }
            } else if (value_type == ValueType::Variant) {
                if (!ctx.expr_variant_owned) {
                    emit_variant_copy_new_from(ctx, Reg::eax);
                }
                if (!ecl_lean_all_return) {
                    ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
                }
            } else if (value_type == ValueType::Struct ||
                       value_type == ValueType::Object) {
                // 块指针在 EAX；dt 取声明类型码（结构/类/对象由消费点
                // 按需解释）。
                if (!ecl_lean_all_return) {
                    ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
                }
            } else if (!src_code.ok() ||
                       !type_is_support_component(ctx, src_code.value())) {
                // Int/Bool/Byte/Short 等 4B 值：高半清零。
                if (!ecl_lean_all_return) {
                    ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
                }
            }
            // 组件型：EDX:EAX = {obj,unit} 已是 8B 值，保持。
            if (!byteset_array_literal) {
                std::uint32_t dt =
                    src_code.ok() ? all_dt_for_type_code(src_code.value()) : 0;
                if (dt == 0) {
                    // C10-3：内联运算符（`相加` 等 reserved 伪命令）没有
                    // 声明返回类型码时，静态类型不可用；按表达式实际值类型
                    // 兜底，否则字节集/文本返回会写出 ECX=0，消费点整片报错。
                    switch (value_type) {
                        case ValueType::Text: dt = kDtText; break;
                        case ValueType::Binary: dt = kDtBin; break;
                        case ValueType::Int: dt = kDtInt; break;
                        case ValueType::Float: dt = kDtFloat; break;
                        case ValueType::Double: dt = kDtDouble; break;
                        case ValueType::Long: dt = kDtInt64; break;
                        case ValueType::Bool: dt = kDtBool; break;
                        default: break;
                    }
                }
                if (!ecl_lean_all_return) {
                    ctx.emitter.mov_r32_imm32(Reg::ecx, dt);
                }
            }
        } else if (!ctx.expr_all_owned && !clone_const_wrapper) {
            // 批 68：返回**借用**的 ALL 值（形参/局部/全局，或非 owned 的
            // 转发）。ECL p3 OBJ：文本按 strlen+1、字节集按 size+8 深拷贝，
            // 调用方拥有返回值；其它 dt 原样转发三寄存器。ECL p3 在拷贝时
            // 先保存 ECX，拷贝后 EDX=0、ECX 保持原 dt。
            const LabelId done = ctx.emitter.create_label();
            const LabelId copy_text = ctx.emitter.create_label();
            const LabelId copy_bin = ctx.emitter.create_label();
            // T41：按 ECL 直接按 dt 判定深拷贝；hi/dt 即 12B 读取来源的
            // 残留，不做 sanitize（错位/残留由程序编写者规避）。
            ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtText);
            ctx.emitter.jcc_label(Condition::e, copy_text);
            ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtBin);
            ctx.emitter.jcc_label(Condition::e, copy_bin);
            ctx.emitter.jmp_label(done);
            ctx.emitter.bind_label(copy_text);
            ctx.emitter.push_r32(Reg::ecx);  // 保存 dt（helper 会改写 ECX）
            emit_text_deep_copy_eax(ctx);
            ctx.emitter.pop_r32(Reg::ecx);
            ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
            ctx.emitter.jmp_label(done);
            ctx.emitter.bind_label(copy_bin);
            ctx.emitter.push_r32(Reg::ecx);
            emit_bin_deep_copy_eax(ctx);
            ctx.emitter.pop_r32(Reg::ecx);
            ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
            ctx.emitter.bind_label(done);
            ctx.expr_all_owned = false;
        }
        // forward_all：原样转发 EAX/EDX/ECX（ECL p16/p6b 三寄存器约定）。
        ctx.emitter.jmp_label(ctx.epilogue);
        ctx.terminated = true;
        return {};
    }
    const ValueType ret_type = method_return_type(ctx.method);
    if (stmt.expr_a == 0 || empty_literal_return) {
        if (ret_type == ValueType::Double) {
            ctx.emitter.fldz();
        } else {
            ctx.emitter.mov_r32_imm32(Reg::eax, 0);
            if (ret_type == ValueType::Long ||
                ret_type == ValueType::Statement) {
                ctx.emitter.mov_r32_imm32(Reg::edx, 0);
            }
        }
    } else {
        // W20c4：字节集返回位置的 `{1,2,3}` 是字节集字面量（.rdata 静态块）。
        // parse_txt 只在赋值目标已知时打 ArrayHint::ByteSet；返回位置按方法
        // 返回类型识别，绝不能走普通数组字面量（元素是 4B 整数）。
        const ast::Expr* ret_expr = ast::expr_at(ctx.program, stmt.expr_a);
        const bool bin_literal =
            ret_type == ValueType::Binary && ret_expr != nullptr &&
            ret_expr->kind == ast::ExprKind::Array;
        if (bin_literal) {
            if (auto status = emit_byteset_literal(ctx, *ret_expr);
                !status.ok()) {
                return status;
            }
        } else if (auto status = emit_expr(ctx, stmt.expr_a, 0);
                   !status.ok()) {
            return status;
        }
        const ValueType value_type = type_of(ctx, stmt.expr_a);
        if (ret_type == ValueType::Double) {
            emit_value_to_double(ctx, value_type);
        } else if (ret_type == ValueType::Float) {
            // 小数返回值放在 eax 的 4B 原始位（ECL ABI 实测，不是 x87 st0）。
            if (value_type == ValueType::Text ||
                value_type == ValueType::Binary ||
                value_type == ValueType::Struct) {
                return common::Status::failure(
                    "codegen: cannot return non-numeric value from "
                    "float-returning method");
            }
            emit_value_to_float(ctx, value_type);
        } else if (ret_type == ValueType::Long) {
            // 长整数返回值在 EDX:EAX（ECL OBJ id64 实测）。
            if (value_type == ValueType::Text ||
                value_type == ValueType::Binary ||
                value_type == ValueType::Struct) {
                return common::Status::failure(
                    "codegen: cannot return non-numeric value from "
                    "long-returning method");
            }
            emit_value_to_long(ctx, value_type);
        } else if (ret_type == ValueType::Statement) {
            // C90-1a：语句型返回值原样是 EDX:EAX（ECL 导出 thunk 不做
            // 任何转换，b83 §4.1）；整数/逻辑源按符号扩展（不复刻 ECL
            // 只写低 dword 的缺陷）。
            if (ctx.expr_all_valid) {
                return common::Status::failure(
                    "codegen: 语句型方法不能返回通用型值（ECL 1.2.5.7 "
                    "语句型↔通用型 ABI 有缺陷，不复刻）");
            }
            if (auto status = emit_value_to_statement(ctx, value_type);
                !status.ok()) {
                return status;
            }
        } else if (ret_type == ValueType::Text) {
            // W35a：文本返回值即 eax 中的 GBK C 串指针。返回值所有权转移
            // 给调用方，因此这里必须保证是独立堆块：借用（变量/参数/成员）
            // 先深拷贝；owned 临时串直接转移；常量（econst）可直接返回。
            if (value_type == ValueType::Text &&
                ctx.expr_owner == TextOwner::Borrowed) {
                emit_text_deep_copy_eax(ctx);
            }
            // 被调方法尾部不释放返回值；epilogue 只释放本地文本变量，
            // 借用返回已在此复制，不会与清理冲突。
        } else if (ret_type == ValueType::Binary) {
            // W20c4：字节集返回值所有权转移给调用方。Borrowed/Const 先
            // 深拷贝为独立堆块，Owned 直接转移；被调方尾部不释放返回值
            //（局部变量由 epilogue 释放，返回的借用值已复制）。
            if ((bin_literal || value_type == ValueType::Binary) &&
                ctx.expr_bin_owner != BinOwner::Owned) {
                emit_bin_deep_copy_eax(ctx);
            }
        } else if (ret_type == ValueType::Variant) {
            // 批 3i：变体型返回值所有权转移给调用方。借用值（局部/参数）
            // 先克隆成独立 16B 块；owned 库临时值直接转移。被调方尾声只
            // 释放自己的变体型局部，不会与返回值冲突。
            if (value_type != ValueType::Variant) {
                return common::Status::failure(
                    "codegen: cannot return non-variant value from "
                    "variant-returning method");
            }
            if (!ctx.expr_variant_owned) {
                emit_variant_copy_new_from(ctx, Reg::eax);
            }
        } else if (value_type == ValueType::Double ||
                   value_type == ValueType::Float) {
            emit_value_to_int(ctx, value_type);
        }
    }
    ctx.emitter.jmp_label(ctx.epilogue);
    ctx.terminated = true;
    return {};
}

// 同名本地方法是否有真实实现体（排除 19B 声明桩，与
// bind/module_import.cpp 的 method_has_implementation 同口径）。
bool module_method_has_implementation(const ast::Program& program,
                                      ast::StringId name) {
    if (name == 0) return false;
    for (const ast::Method& method : program.methods) {
        if (method.name != name) continue;
        const ast::Stmt* body = ast::stmt_at(program, method.body);
        if (body == nullptr || body->kind != ast::StmtKind::Block) continue;
        const bool declaration_stub =
            method.extra.code_len == 19 && method.extra.seg0.count <= 1 &&
            method.extra.seg1.count == 0 && method.extra.seg2.count == 0 &&
            method.extra.seg3.count == 0 && method.extra.seg4.count == 0;
        if (!declaration_stub) return true;
    }
    return false;
}

// 未绑定模块调用（RefKind::Module 未命中 EPK 派发）的专用诊断：必须带
// 方法名、TAG、lib=0xFFFE，并区分“未回绑”与“无实现体（19B 声明桩）”。
// 禁止退化为泛化的 statement/expression 未实现或静默空调用。
std::string module_call_error(const ast::Program& program,
                              const ast::Ref& ref, std::uint32_t arg_count) {
    const std::string name(ast::string_at(program, ref.name));
    std::string message = "codegen not implemented for module method \"";
    message += name.empty() ? std::string("<unnamed>") : name;
    message += "\" (tag " + tag_hex(ref.tag) + ", lib=0xFFFE): ";
    // 同名方法的形参表（声明桩/实现体）：模块 `.ec` 版本不一致时消费者
    // 只有旧签名声明桩，调用点仍引用模块 TAG。把“查到同名方法但签名
    // 不符”显式写出，避免只看到泛化的“未绑定”。
    std::size_t same_name_count = 0;
    std::string same_name_detail;
    for (const ast::Method& method : program.methods) {
        if (method.name == 0 || method.name != ref.name) continue;
        ++same_name_count;
        if (same_name_count > 3) continue;
        if (!same_name_detail.empty()) same_name_detail += "、";
        same_name_detail += "形参 " +
                            std::to_string(method.params.count) + " 个（TAG " +
                            tag_hex(method.tag) + "）";
    }
    if (!module_method_has_implementation(program, ref.name)) {
        message += "模块方法无实现体（19B 声明桩），不得静默发射空调用";
        message += "；已定位到同名声明桩";
        if (same_name_count != 0) {
            message += " " + std::to_string(same_name_count) + " 个：" +
                       same_name_detail;
        }
        message += "；调用实参 " + std::to_string(arg_count) +
                   " 个（模块实现未填充：模块 .ec 版本/形参不符时不回绑）";
    } else {
        message += "模块方法未绑定（RefKind::Module 未回绑到本地实现）";
        if (same_name_count != 0) {
            message += "；同名方法 " + std::to_string(same_name_count) +
                       " 个：" + same_name_detail;
        }
        message += "；调用实参 " + std::to_string(arg_count) +
                   " 个（形参/类型不符时不回绑）";
    }
    return message;
}

// T9：未回绑的 0x500 旧方法 TAG 降级 warning。predicate 见
// method_codegen_internal.h::is_unresolved_private_old_module_tag。
void warn_unresolved_private_old_module_tag(Context& ctx,
                                            const ast::Ref& ref) {
    if (ctx.warnings == nullptr) return;
    if (!ctx.old_module_tag_warned.insert(ref.tag).second) return;
    std::string message = "codegen: 非公开方法内的 0x500 旧方法 TAG ";
    message += tag_hex(ref.tag);
    const std::string name(ast::string_at(ctx.program, ref.name));
    if (!name.empty()) {
        message += " \"" + name + "\"";
    }
    message +=
        " 未回绑；ECL 不在 exe 内联该私有方法，按空实现（返回 0）降级，"
        "旧引用的实参不参与求值";
    ctx.warnings->push_back(std::move(message));
}

// B143：0x500 符号名占位接收者的模块调用降级 warning（按引用 TAG 去重）。
// ECL 对已删除全局变量的陈旧引用按外部占位符号放行且不发射调用机器码，
// 这里同样按占位值（0）发射并非静默：记录一条可定位诊断。
void warn_symbol_placeholder_module_call(Context& ctx, const ast::Ref& ref) {
    if (ctx.warnings == nullptr) return;
    if (!ctx.symbol_placeholder_call_warned.insert(ref.tag).second) return;
    std::string message = "codegen: 0x500 符号名变量接收者的模块调用 ";
    message += tag_hex(ref.tag);
    const std::string name(ast::string_at(ctx.program, ref.name));
    if (!name.empty()) message += " \"" + name + "\"";
    message +=
        " 未回绑（接收者声明已丢失，无法唯一确定类类型）；ECL 对该陈旧引用"
        "按占位放行，这里发射占位值（返回 0），不伪造类实现调用";
    ctx.warnings->push_back(std::move(message));
}

// ---------- N5-2：复制易包常量（krnln 662，CloneConstData） ----------
//
// 证据 docs/reference/n5-all-residual-plan.md §1.1 p4/p4b、§2.2：
//   元数据 ret=ALL、arg[0]=ALL、reserved=46、has_impl=false，静态库没有
//   CloneConstData 命令入口 → 编译器专用内联。
//   普通 exe（ECL OBJ p4/p4b）：不做深拷贝，直接透传实参；返回 dt 保持
//   实参运行期类型（文本 0x80000004、字节集 0x80000005、整数 0x80000301、
//   双精度 0x80000601）。
//   模块模式（EPK/LinkImage）：文本/字节集必须深拷贝为独立副本，并释放
//   原 owned 临时块；否则模块返回值会与库临时块共享生命周期。
common::Status emit_inline_clone_const_data(Context& ctx,
                                            const ast::Range& args,
                                            bool need_value) {
    if (args.count != 1 ||
        args.begin + args.count > ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: 复制易包常量 requires exactly one argument");
    }
    const ast::ExprId arg_id = ctx.program.arena.expr_children[args.begin];
    const ast::Expr* arg = ast::expr_at(ctx.program, arg_id);
    if (arg == nullptr) {
        return common::Status::failure(
            "codegen: 复制易包常量 的实参无效");
    }
    const bool module_mode = ctx.options.module_mode;

    // 语句丢弃：只求值，不产生副本；模块模式/普通模式都释放 owned 临时。
    if (!need_value) {
        if (auto status = emit_expr(ctx, arg_id, 0); !status.ok()) {
            return status;
        }
        if (ctx.expr_all_valid) {
            // 原 owned 临时块（文本/字节集）在语句位置直接释放。
            if (ctx.expr_all_owned) emit_all_release_if_owned(ctx);
        } else {
            const ValueType type = type_of(ctx, arg_id);
            if (type == ValueType::Double) {
                ctx.emitter.fstp_st(0);  // 丢弃 st0 中的双精度结果
            } else if (type == ValueType::Text &&
                       ctx.expr_owner == TextOwner::Owned) {
                emit_text_free_eax(ctx);
            } else if (type == ValueType::Binary &&
                       ctx.expr_bin_owner == BinOwner::Owned) {
                emit_bin_free_eax(ctx);
            } else if (type == ValueType::Struct &&
                       ctx.expr_struct_owner == StructOwner::Owned) {
                // B27-R3：语句位置丢弃的 owned 聚合临时块按既有析构语义
                // 清理（ECL 对照缺失，保守处理，见 doc §4.2/§6 R3）。
                auto code = expression_type_code(ctx, arg_id, 0);
                const StructLayout* layout =
                    code.ok() ? ctx.data_layout.find_struct(code.value())
                              : nullptr;
                if (layout != nullptr) {
                    if (auto status = emit_destroy_struct_element_block(
                            ctx, *layout, Reg::eax);
                        !status.ok()) {
                        return status;
                    }
                }
            } else if (type == ValueType::Variant && ctx.expr_variant_owned) {
                emit_variant_clear_free(ctx, Reg::eax);
            } else if (type == ValueType::Object &&
                       ctx.expr_object_owner == ObjectOwner::Owned) {
                emit_object_clear_free(ctx, Reg::eax);
            } else if (ctx.expr_class_owner == ClassOwner::Owned) {
                // C28-1：语句位置丢弃的 owned 类临时块（如
                // `复制易包常量(返回类())`）。复用普通方法语句丢弃返回值的
                // 既有清理路径：按运行期类 `_销毁` 链 → 拥有型字段 →
                // MFree 对象块。只对 Owned（库/方法返回的新块）执行；
                // 借用变量直通时 expr_class_owner=None，不释放调用方对象。
                auto code = expression_type_code(ctx, arg_id, 0);
                const ClassLayout* layout =
                    code.ok() ? ctx.data_layout.find_class(code.value())
                              : nullptr;
                if (layout != nullptr) {
                    if (auto status =
                            emit_class_free_owned_block(ctx, *layout);
                        !status.ok()) {
                        return status;
                    }
                }
            }
        }
        ctx.expr_owner = TextOwner::None;
        ctx.expr_bin_owner = BinOwner::None;
        ctx.expr_all_valid = false;
        ctx.expr_all_owned = false;
        ctx.expr_class_owner = ClassOwner::None;
        return {};
    }

    // 1) `{...}` 数组/字节集字面量：构造静态字节集块，dt=0x80000005。
    if (arg->kind == ast::ExprKind::Array) {
        if (auto status = emit_byteset_literal(ctx, *arg); !status.ok()) {
            return status;
        }
        bool owned = false;
        if (module_mode) {
            emit_bin_deep_copy_eax(ctx);
            owned = true;
        }
        ctx.emitter.mov_r32_imm32(Reg::edx, 0);
        ctx.emitter.mov_r32_imm32(Reg::ecx, kDtBin);
        ctx.expr_owner = TextOwner::None;
        ctx.expr_bin_owner = BinOwner::None;
        ctx.expr_all_valid = true;
        ctx.expr_all_owned = owned;
        return {};
    }

    // 2) 通用型实参：emit_expr 后三寄存器已就位 {lo=EAX,hi=EDX,dt=ECX}。
    if (expr_is_all_type(ctx, arg_id)) {
        if (auto status = emit_expr(ctx, arg_id, 0); !status.ok()) {
            return status;
        }
        const bool source_owned = ctx.expr_all_owned;
        if (module_mode) {
            // 运行期按 ECX 分派：文本/字节集深拷贝并释放原 owned 临时块；
            // 其它 dt（数值/逻辑/长整数/日期）原样保留。
            const LabelId done = ctx.emitter.create_label();
            const LabelId not_text = ctx.emitter.create_label();
            ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtText);
            ctx.emitter.jcc_label(Condition::ne, not_text);
            ctx.emitter.push_r32(Reg::eax);  // 原临时块指针
            emit_text_deep_copy_eax(ctx);    // 结果在 eax（clobber ecx/edx）
            ctx.emitter.push_r32(Reg::eax);  // 新副本
            if (source_owned) {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
                ctx.emitter.mov_r32_imm32(Reg::ecx, kDtText);
                emit_all_release_if_owned(ctx);
            }
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            ctx.emitter.add_r32_imm32(Reg::esp, 8);
            ctx.emitter.mov_r32_imm32(Reg::edx, 0);
            ctx.emitter.mov_r32_imm32(Reg::ecx, kDtText);
            ctx.emitter.jmp_label(done);
            ctx.emitter.bind_label(not_text);
            ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtBin);
            ctx.emitter.jcc_label(Condition::ne, done);
            ctx.emitter.push_r32(Reg::eax);
            emit_bin_deep_copy_eax(ctx);
            ctx.emitter.push_r32(Reg::eax);
            if (source_owned) {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
                ctx.emitter.mov_r32_imm32(Reg::ecx, kDtBin);
                emit_all_release_if_owned(ctx);
            }
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            ctx.emitter.add_r32_imm32(Reg::esp, 8);
            ctx.emitter.mov_r32_imm32(Reg::edx, 0);
            ctx.emitter.mov_r32_imm32(Reg::ecx, kDtBin);
            ctx.emitter.bind_label(done);
            ctx.expr_all_owned = true;  // 文本/字节集已是独立副本
        } else {
            // 普通 exe：ECL 直通，dt/所有权保持实参原样。
            ctx.expr_all_owned = source_owned;
        }
        ctx.expr_owner = TextOwner::None;
        ctx.expr_bin_owner = BinOwner::None;
        ctx.expr_all_valid = true;
        return {};
    }

    // 3) 具体类型实参：按静态类型给出 {lo=EAX,hi=EDX,dt=ECX}。
    // 这里必须显式 infer_expr（memo 可能尚未填充，type_of 会回落 Int，
    // 导致 double 字面量误走整数分支并漏掉 st0 弹出）。
    auto inferred = infer_expr(ctx, arg_id, 0);
    if (!inferred.ok()) return inferred.status();
    const ValueType type = inferred.value();
    auto code_result = expression_type_code(ctx, arg_id, 0);
    std::uint32_t type_code = code_result.ok() ? code_result.value() : 0;
    if (type_code == 0) type_code = actual_dt(type);
    // B26：ValueType::Double 同时代表日期时间型与双精度（内部都是 8B OLE
    // 双精度）。662 的返回值必须保持实参的运行期类型码：日期字面量/日期
    // 常量/日期变量/`到时间` 均返回 0x80000003，而不是 0x80000601。
    // 证据 docs/reference/b26-copy-epk-const.md §3.2。
    const bool date_arg = (type_code & ~0x20000000u) == kDtDate;
    switch (type) {
        case ValueType::Text: {
            if (auto status = emit_expr(ctx, arg_id, 0); !status.ok()) {
                return status;
            }
            const TextOwner source = ctx.expr_owner;
            bool owned = source == TextOwner::Owned;
            if (module_mode || source == TextOwner::Borrowed) {
                // 模块模式要求副本独立；借用源也必须复制后再返回。
                if (source == TextOwner::Owned) {
                    ctx.emitter.push_r32(Reg::eax);  // 原 owned 临时块
                    emit_text_deep_copy_eax(ctx);
                    ctx.emitter.push_r32(Reg::eax);
                    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
                    emit_text_free_eax(ctx);
                    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
                    ctx.emitter.add_r32_imm32(Reg::esp, 8);
                } else {
                    emit_text_deep_copy_eax(ctx);
                }
                owned = true;
            }
            ctx.emitter.mov_r32_imm32(Reg::edx, 0);
            ctx.emitter.mov_r32_imm32(Reg::ecx, kDtText);
            ctx.expr_bin_owner = BinOwner::None;
            ctx.expr_owner = owned ? TextOwner::Owned : source;
            ctx.expr_all_valid = true;
            ctx.expr_all_owned = owned;
            return {};
        }
        case ValueType::Binary: {
            if (auto status = emit_expr(ctx, arg_id, 0); !status.ok()) {
                return status;
            }
            const BinOwner source = ctx.expr_bin_owner;
            bool owned = source == BinOwner::Owned;
            if (module_mode || source == BinOwner::Borrowed) {
                if (source == BinOwner::Owned) {
                    ctx.emitter.push_r32(Reg::eax);
                    emit_bin_deep_copy_eax(ctx);
                    ctx.emitter.push_r32(Reg::eax);
                    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
                    emit_bin_free_eax(ctx);
                    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
                    ctx.emitter.add_r32_imm32(Reg::esp, 8);
                } else {
                    emit_bin_deep_copy_eax(ctx);
                }
                owned = true;
            }
            ctx.emitter.mov_r32_imm32(Reg::edx, 0);
            ctx.emitter.mov_r32_imm32(Reg::ecx, kDtBin);
            ctx.expr_owner = TextOwner::None;
            ctx.expr_bin_owner = owned ? BinOwner::Owned : source;
            ctx.expr_all_valid = true;
            ctx.expr_all_owned = owned;
            return {};
        }
        case ValueType::Double: {
            // ECL 实测（tmp/n5-all/p4b/p4c/p4d）：`.e` 把所有数字字面量都
            // 存成 8B double，但 ECL 把“整数值且在 int32 范围内”的数值
            // 字面量当作整数型——`复制易包常量(42)`、`(42.0)`、`(2.0)` 返回
            // dt=0x80000301；`(2.5)`、`(2147483648.0)` 返回 0x80000601。
            // 仅对字面量/常量做该判定；double 变量仍走 x87→EDX:EAX。
            double literal = 0.0;
            bool is_number_literal = false;
            if (arg->kind == ast::ExprKind::Literal) {
                const auto kind =
                    static_cast<ast::LitKind>(arg->lit_kind);
                if (kind == ast::LitKind::Double) {
                    std::memcpy(&literal, &arg->value, sizeof(literal));
                    is_number_literal = true;
                } else if (kind == ast::LitKind::Const) {
                    const ast::Ref* ref = ast::ref_at(ctx.program, arg->ref);
                    const ast::ConstDecl* decl =
                        ref != nullptr ? find_const_decl(ctx.program, ref->tag)
                                       : nullptr;
                    if (decl != nullptr &&
                        decl->kind == ast::LitKind::Double) {
                        std::memcpy(&literal, &decl->value, sizeof(literal));
                        is_number_literal = true;
                    }
                }
            } else if (arg->kind == ast::ExprKind::RefExpr) {
                const ast::Ref* ref = ast::ref_at(ctx.program, arg->ref);
                const ast::ConstDecl* decl =
                    ref != nullptr && ref->kind == ast::RefKind::Constant
                        ? find_const_decl(ctx.program, ref->tag)
                        : nullptr;
                if (decl != nullptr && decl->kind == ast::LitKind::Double) {
                    std::memcpy(&literal, &decl->value, sizeof(literal));
                    is_number_literal = true;
                }
            }
            if (!date_arg && is_number_literal && literal >= -2147483648.0 &&
                literal <= 2147483647.0 && literal == std::trunc(literal)) {
                ctx.emitter.mov_r32_imm32(
                    Reg::eax, static_cast<std::uint32_t>(
                                  static_cast<std::int32_t>(literal)));
                ctx.emitter.mov_r32_imm32(Reg::edx, 0);
                ctx.emitter.mov_r32_imm32(Reg::ecx, kDtInt);
                break;
            }
            if (auto status = emit_expr(ctx, arg_id, 0); !status.ok()) {
                return status;
            }
            // x87 st0 → 8B 临时 → EDX:EAX（lo=EAX、hi=EDX）。
            ctx.emitter.sub_r32_imm32(Reg::esp, 8);
            ctx.emitter.fstp_mem64(mem(Reg::esp));
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));
            ctx.emitter.add_r32_imm32(Reg::esp, 8);
            ctx.emitter.mov_r32_imm32(Reg::ecx,
                                      date_arg ? kDtDate : kDtDouble);
            break;
        }
        case ValueType::Float: {
            if (auto status = emit_expr(ctx, arg_id, 0); !status.ok()) {
                return status;
            }
            ctx.emitter.mov_r32_imm32(Reg::edx, 0);
            ctx.emitter.mov_r32_imm32(Reg::ecx, kDtFloat);
            break;
        }
        case ValueType::Long: {
            if (auto status = emit_expr(ctx, arg_id, 0); !status.ok()) {
                return status;
            }
            // 8B 值已在 EDX:EAX，只补 dt。
            ctx.emitter.mov_r32_imm32(Reg::ecx, kDtInt64);
            break;
        }
        case ValueType::Int:
        case ValueType::Bool: {
            if (auto status = emit_expr(ctx, arg_id, 0); !status.ok()) {
                return status;
            }
            std::uint32_t dt = all_dt_for_type_code(type_code);
            if (dt == 0) dt = actual_dt(type);
            ctx.emitter.mov_r32_imm32(Reg::edx, 0);
            ctx.emitter.mov_r32_imm32(Reg::ecx, dt);
            break;
        }
        // B27-R3：聚合类型实参在普通/模块 exe 中都是 4B 槽内块指针的
        // 透明直通（hi=0，dt=实参静态类型码）。所有权标记
        // （expr_struct_owner/expr_variant_owned/expr_object_owner）由
        // 上面的 emit_expr 保留，供赋值/实参清理按实参本身决策。
        case ValueType::Struct:
        case ValueType::Variant:
        case ValueType::Object: {
            if (auto status = emit_expr(ctx, arg_id, 0); !status.ok()) {
                return status;
            }
            std::uint32_t dt = all_dt_for_type_code(type_code);
            if (dt == 0) dt = actual_dt(type);
            ctx.emitter.mov_r32_imm32(Reg::edx, 0);
            ctx.emitter.mov_r32_imm32(Reg::ecx, dt);
            break;
        }
        default:
            return common::Status::failure(
                "codegen: 复制易包常量 暂不支持该实参类型（仅支持通用型/"
                "文本/字节集/数值/长整数/逻辑）");
    }
    ctx.expr_owner = TextOwner::None;
    ctx.expr_bin_owner = BinOwner::None;
    ctx.expr_all_valid = true;
    ctx.expr_all_owned = false;
    return {};
}

// ---------- 调试映射 / 直接源码位置（仅 debug_map） ----------

// 从表达式树取主 ref（Assign 的 LHS 变量/成员）。先自身 ref，再沿
// Index/Member 的基址回溯；找不到返回 0。
void debug_expr_ref(Context& ctx, ast::ExprId id, std::uint32_t& tag,
                    std::string& name, std::uint32_t depth) {
    if (tag != 0 || depth > 64) return;
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) return;
    if (expr->ref != 0) {
        const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
        if (ref != nullptr && ref->tag != 0) {
            tag = ref->tag;
            name = std::string(ast::string_at(ctx.program, ref->name));
            return;
        }
    }
    if (expr->kind == ast::ExprKind::Index ||
        expr->kind == ast::ExprKind::Member) {
        debug_expr_ref(ctx, expr->expr_a, tag, name, depth + 1);
        return;
    }
    for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
        const std::uint32_t index = expr->kids.begin + i;
        if (index >= ctx.program.arena.expr_children.size()) break;
        debug_expr_ref(ctx, ctx.program.arena.expr_children[index], tag, name,
                       depth + 1);
        if (tag != 0) return;
    }
}

void debug_stmt_ref(Context& ctx, const ast::Stmt& stmt, std::uint32_t& tag,
                    std::string& name) {
    switch (stmt.kind) {
        case ast::StmtKind::Assign:
        case ast::StmtKind::AssignChain:
            debug_expr_ref(ctx, stmt.expr_a, tag, name, 0);
            return;
        case ast::StmtKind::CallStmt: {
            const ast::Ref* ref = ast::ref_at(ctx.program, stmt.ref);
            if (ref != nullptr) {
                tag = ref->tag;
                name = std::string(ast::string_at(ctx.program, ref->name));
            }
            return;
        }
        default:
            return;
    }
}

std::string debug_hex_tag(std::uint32_t tag) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "0x%08X", tag);
    return buffer;
}

std::string debug_statement_summary(Context& ctx, const ast::Stmt& stmt,
                                    std::uint32_t& ref_tag,
                                    std::string& ref_name) {
    debug_stmt_ref(ctx, stmt, ref_tag, ref_name);
    std::string label;
    switch (stmt.kind) {
        case ast::StmtKind::Assign:
        case ast::StmtKind::AssignChain:
            label = "赋值";
            break;
        case ast::StmtKind::CallStmt:
            label = "调用";
            break;
        case ast::StmtKind::If:
            label = "如果";
            break;
        case ast::StmtKind::IfTrue:
            label = "如果真";
            break;
        case ast::StmtKind::Judge:
            label = "判断";
            break;
        case ast::StmtKind::Loop:
            label = "循环";
            break;
        case ast::StmtKind::Return:
            label = "返回";
            break;
        case ast::StmtKind::Break:
            label = "跳出循环";
            break;
        case ast::StmtKind::Continue:
            label = "到循环尾";
            break;
        default:
            label = ast::stmt_kind_name(stmt.kind);
            break;
    }
    if (ref_tag != 0) {
        label += ' ';
        label += ref_name.empty() ? std::string("<匿名>") : ref_name;
        label += " (TAG ";
        label += debug_hex_tag(ref_tag);
        label += ')';
    }
    return label;
}

// 预格式化位置串（GBK）。COFF 错误回调的 text 含 `tag, offset`，只写
// 只读表、运行期查表（零稳态指令）；LinkImage 的 642 回调 text 为空
//（错误行由 krnln 直出），因此只有该模式在语句入口写 debug-only 全局
// 指针 `_ecxx_dbg_location`。
std::string debug_location_text(Context& ctx, const ast::Stmt& stmt) {
    if (!ctx.options.debug_locations) return {};
    if (stmt.loc.file_id == 0 || stmt.loc.line == 0) return {};
    if (stmt.kind == ast::StmtKind::Empty ||
        stmt.kind == ast::StmtKind::Comment ||
        stmt.kind == ast::StmtKind::TextCode ||
        stmt.kind == ast::StmtKind::Block) {
        return {};
    }
    std::string file(ast::string_at(ctx.program, stmt.loc.file_id));
    if (file.empty()) return {};
    std::uint32_t ref_tag = 0;
    std::string ref_name;
    const std::string summary =
        debug_statement_summary(ctx, stmt, ref_tag, ref_name);
    std::string text = "ecxx-debug: at ";
    text += file;
    text += ':';
    text += std::to_string(stmt.loc.line);
    text += ':';
    text += std::to_string(stmt.loc.column);
    text += "  ";
    text += summary;
    auto gbk = common::utf8_to_gbk(text);
    if (!gbk.ok()) return {};

    if (ctx.options.call_abi == CallAbi::kLinkImage) {
        TextConstant constant;
        constant.symbol = "__ecxx_dbg_loc_" +
                          std::to_string(ctx.symbol_scope) + "_" +
                          std::to_string(ctx.debug_statements.size());
        constant.bytes.assign(gbk.value().begin(), gbk.value().end());
        constant.bytes.push_back(0);
        const std::string symbol = constant.symbol;
        ctx.text_constants.push_back(std::move(constant));
        const std::size_t start = ctx.emitter.size();
        ctx.emitter.mov_mem_imm32(mem_abs(0), 0);
        ctx.fixups.push_back(ctx.fixup(
            static_cast<std::uint32_t>(start + 2), "_ecxx_dbg_location"));
        ctx.fixups.push_back(
            ctx.fixup(static_cast<std::uint32_t>(start + 6), symbol));
    }
    return gbk.take();
}

// 记录每条语句的 [start,end)；析构时 emitter 已推进到语句末尾。
struct DebugStatementScope {
    Context& ctx;
    const ast::Stmt& stmt;
    std::size_t start = 0;
    bool active = false;
    std::string location_text;

    DebugStatementScope(Context& context, const ast::Stmt& statement)
        : ctx(context), stmt(statement) {
        active = ctx.options.debug_map;
        start = ctx.emitter.size();
    }
    ~DebugStatementScope() {
        if (!active) return;
        DebugStatementInfo info;
        info.method_tag = ctx.method.tag;
        info.start = static_cast<std::uint32_t>(start);
        info.end = static_cast<std::uint32_t>(ctx.emitter.size());
        info.file = std::string(ast::string_at(ctx.program, stmt.loc.file_id));
        info.line = stmt.loc.line;
        info.column = stmt.loc.column;
        info.kind = ast::stmt_kind_name(stmt.kind);
        debug_stmt_ref(ctx, stmt, info.ref_tag, info.ref_name);
        info.location_text = std::move(location_text);
        ctx.debug_statements.push_back(std::move(info));
    }
};

common::Status emit_statement(Context& ctx, ast::StmtId id,
                              std::uint32_t depth) {
    if (ctx.terminated) return {};
    if (depth > kMaxDepth) {
        return common::Status::failure(
            "codegen: statement nesting exceeds 512");
    }
    const ast::Stmt* stmt = ast::stmt_at(ctx.program, id);
    if (stmt == nullptr) {
        return common::Status::failure("codegen: null or invalid statement");
    }
    // IDE 注释块（块首 0x200000）：ECL 对其**不生成任何指令**；若按普通块
    // 发射，被注释掉的 `判断循环首 (真)` 会变成真实死循环（zyJson
    // `_StrToLongW`，接单系统登录卡死）。见 ast::block_is_commented。
    if (ast::block_is_commented(ctx.program, *stmt)) {
        return {};
    }
    DebugStatementScope debug_scope(ctx, *stmt);
    if (debug_scope.active) {
        debug_scope.location_text = debug_location_text(ctx, *stmt);
    }
    switch (stmt->kind) {
        case ast::StmtKind::Empty:
        case ast::StmtKind::Comment:  // W23a：注释不生成代码
        // 文本代码行（`6A idx0 lib=FFFF flags=0x40`）：模块 .ec 保留的
        // 源文本行，不是可执行字节码。parse_e 解析为 TextCode 并保存原始
        // blob；e2t 渲染为注释。ECL 编译模块时同样不产生可执行指令，因此
        // 这里不发射任何代码（不改变寄存器/栈）。
        case ast::StmtKind::TextCode:
            return {};
        case ast::StmtKind::Block:
            return emit_block(ctx, *stmt, depth);
        case ast::StmtKind::Assign:
            return emit_assign(ctx, *stmt);
        case ast::StmtKind::AssignChain:
            return emit_assign_chain(ctx, *stmt);
        case ast::StmtKind::Return:
            return emit_return(ctx, *stmt);
        case ast::StmtKind::Break:
            if (ctx.loops.empty()) {
                return common::Status::failure(
                    "codegen: 跳出循环 is not inside a loop");
            }
            ctx.emitter.jmp_label(ctx.loops.back().break_label);
            return {};
        case ast::StmtKind::Continue:
            if (ctx.loops.empty()) {
                return common::Status::failure(
                    "codegen: 到循环尾 is not inside a loop");
            }
            ctx.emitter.jmp_label(ctx.loops.back().continue_label);
            return {};
        case ast::StmtKind::If:
            return emit_if(ctx, *stmt, false);
        case ast::StmtKind::IfTrue:
            return emit_if(ctx, *stmt, true);
        case ast::StmtKind::Judge:
            return emit_judge(ctx, *stmt);
        case ast::StmtKind::Loop:
            return emit_loop_statement(ctx, id, *stmt);
        case ast::StmtKind::CallStmt: {
            if (ctx.options.skip_call_statements) {
                if (ctx.warnings != nullptr) {
                    ctx.warnings->push_back(
                        "statement CallStmt at offset " +
                        std::to_string(stmt->offset) +
                        " skipped (skip_call_statements enabled)");
                }
                return {};
            }
            const ast::Ref* ref = ast::ref_at(ctx.program, stmt->ref);
            if (ref == nullptr) {
                return common::Status::failure(statement_error(*stmt));
            }
            // C10-2：`6A lib=0xFFFF(tag≠0)` 是 IDE“缩略程序块”占位标记
            // （flags=8 + 备注 `*** 缩略程序块 ***`，tag 是隐藏块的长度/
            // 序号，见 docs/reference/c10-2-seg2-and-pad.md）。它不是
            // krnln 命令，编译期按空语句处理；否则会把 tag 当成 krnln
            // 命令序号而报 “command index out of range”。
            if (ref->kind == ast::RefKind::Core && ref->lib == 0xFFFFu &&
                ref->module_lib == ast::kNoModuleLibrary) {
                return {};
            }
            // W37：发布期调试命令——整条语句删除（不发射调用、不登记
            // 符号、不求值实参副作用，docs/reference/debug-commands.md）。
            const ReleaseTrim release_trim = classify_release_trim(ctx, *ref);
            if (release_trim == ReleaseTrim::DisabledCommand ||
                release_trim == ReleaseTrim::DebugVersionFalse ||
                release_trim == ReleaseTrim::DebugVersionTrue) {
                // DebugVersionTrue 在语句位置没有副作用，直接空操作。
                return {};
            }
            // W20c1 阶段 0：作为语句丢弃结果的取地址命令。
            const VariableAddressKind address_kind =
                variable_address_command(ctx, *ref);
            if (address_kind != VariableAddressKind::None) {
                return emit_variable_address_call(
                    ctx, stmt->kids,
                    address_kind == VariableAddressKind::Data);
            }
            if (ref->kind == ast::RefKind::Dll) {
                return emit_dll_call(ctx, *ref, stmt->kids, false, nullptr);
            }
            if (ref->kind == ast::RefKind::Method) {
                if (ctx.options.epk_dispatch != nullptr) {
                    const auto found =
                        ctx.options.epk_dispatch->find(ref->tag);
                    // B131：派发表同时按模块侧 module_tag 建立键；某个模块
                    // 的 module_tag 可能与消费者自身同数值的方法 TAG 撞车
                    // （关检融合：模块 13 的 module_tag 0x04010003 与消费者
                    // `取命令行参数` 同 TAG）。Method 引用的合法派发只可能
                    // 指向其消费者声明桩（consumer_tag），因此必须校验
                    // consumer_tag==ref.tag，否则会把普通用户方法调用误劫持
                    // 成模块方法（实参个数/签名随模块桩变化）。
                    if (found != ctx.options.epk_dispatch->end() &&
                        found->second.consumer_tag == ref->tag) {
                        const ast::Range args = call_argument_range(
                            ctx, stmt->kids, stmt->expr_a, stmt->extra);
                        return emit_epk_dispatch_call(
                            ctx, *ref, found->second, true, args,
                            stmt->expr_a, nullptr);
                    }
                }
                const ast::Range args = call_argument_range(
                    ctx, stmt->kids, stmt->expr_a, stmt->extra);
                return emit_user_call(ctx, *ref, true, args, stmt->expr_a);
            }
            if (ref->kind == ast::RefKind::Module) {
                if (ctx.options.epk_dispatch != nullptr) {
                    const auto found =
                        ctx.options.epk_dispatch->find(ref->tag);
                    if (found != ctx.options.epk_dispatch->end()) {
                        const ast::Range args = call_argument_range(
                            ctx, stmt->kids, stmt->expr_a, stmt->extra);
                        return emit_epk_dispatch_call(
                            ctx, *ref, found->second, true, args,
                            stmt->expr_a, nullptr);
                    }
                }
                if (symbol_placeholder_module_call(ctx, *ref, stmt->expr_a)) {
                    // B143：0x500 符号名占位接收者，接收者声明已丢失。
                    // ECL 按外部占位符号放行且不发射调用；这里空实现。
                    warn_symbol_placeholder_module_call(ctx, *ref);
                    return {};
                }
                if (is_unresolved_private_old_module_tag(ctx, *ref)) {
                    // T9：ECL 不在 exe 内联该私有方法；显式空实现（不求值
                    // 实参、不静默吞 Status），并计入 warning。
                    warn_unresolved_private_old_module_tag(ctx, *ref);
                    return {};
                }
                const ast::Range args = call_argument_range(
                    ctx, stmt->kids, stmt->expr_a, stmt->extra);
                return common::Status::failure(
                    module_call_error(ctx.program, *ref, args.count));
            }
            if (ref->kind != ast::RefKind::Core &&
                ref->kind != ast::RefKind::Lib) {
                return common::Status::failure(statement_error(*stmt));
            }
            if (ref->kind == ast::RefKind::Core) {
                switch (ref->tag) {
                    case kCommandEnd:
                        return emit_end_statement(ctx, stmt->kids);
                    case kCommandRedefineArray:
                        return emit_redefine_array(ctx, stmt->kids);
                    case kCommandCopyArray:
                        return emit_copy_array(ctx, stmt->kids);
                    case kCommandAppendElement:
                        return emit_append_element(ctx, stmt->kids);
                    case kCommandClearArray:
                        return emit_clear_array(ctx, stmt->kids);
                    case kCommandBytesetLength:
                        return emit_byteset_length(ctx, stmt->kids);
                    case kCommandIsMissing:
                        return emit_inline_is_missing(ctx, stmt->kids);
                    case kCommandCloneConstData:
                        // N5-2：语句位置只求值并释放 owned 临时块。
                        return emit_inline_clone_const_data(ctx, stmt->kids,
                                                            false);
                    case kCommandChoose: {
                        // 语句位置：仍按 ECL 急切求值，结果丢弃（文本/
                        // 字节集拥有结果需释放）。infer_choose_type 只读
                        // kids，这里构造一个不带 ref 的临时表达式。
                        ast::Expr wrapper;
                        wrapper.kind = ast::ExprKind::CallExpr;
                        wrapper.kids = stmt->kids;
                        auto inferred = infer_choose_type(ctx, wrapper, 0);
                        if (!inferred.ok()) return inferred.status();
                        const ValueType type = inferred.value();
                        for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                            const ast::ExprId id =
                                ctx.program.arena.expr_children[
                                    stmt->kids.begin + i];
                            const ValueType branch_type = type_of(ctx, id);
                            if (auto status = emit_expr(ctx, id, 0);
                                !status.ok()) {
                                return status;
                            }
                            // N5-1：ALL 分支结果丢弃：dt∈{文本,字节集} 时
                            // 释放临时块（ECL 同款），数值分支无副作用。
                            if (ctx.expr_all_valid) {
                                emit_all_release_if_owned(ctx);
                                continue;
                            }
                            if (branch_type == ValueType::Double ||
                                branch_type == ValueType::Float) {
                                emit_value_to_double(ctx, branch_type);
                                ctx.emitter.fstp_st(0);
                            }
                            if ((type == ValueType::Text &&
                                 ctx.expr_owner == TextOwner::Owned)) {
                                emit_text_free_eax(ctx);
                            } else if (type == ValueType::Binary &&
                                       ctx.expr_bin_owner ==
                                           BinOwner::Owned) {
                                emit_bin_free_eax(ctx);
                            }
                        }
                        ctx.expr_owner = TextOwner::None;
                        ctx.expr_bin_owner = BinOwner::None;
                        return {};
                    }
                    case kCommandXchgVar:
                        return emit_xchg_var(ctx, stmt->kids);
                    case kCommandForceXchgVar:
                        return emit_force_xchg_var(ctx, stmt->kids);
                    case kCommandHex:
                        return emit_inline_numeric_text(ctx, stmt->kids, 16, 8,
                                                        "十六进制");
                    case kCommandBinary:
                        return emit_inline_numeric_text(ctx, stmt->kids, 2, 32,
                                                        "二进制");
                    case kCommandAppName:
                        return emit_inline_app_name(ctx, stmt->kids);
                    case kCommandRemoveElement:
                        return emit_remove_element(ctx, stmt->kids);
                    case kCommandInsertElement:
                        return emit_insert_element(ctx, stmt->kids);
                    case kCommandMachineCode:
                        return emit_inline_machine_code(ctx, stmt->kids);
                    default:
                        break;
                }
            }
            if (ref->kind == ast::RefKind::Core &&
                is_inline_operator(ref->tag)) {
                return common::Status::failure(statement_error(*stmt));
            }
            return emit_library_call(ctx, *ref, stmt->kids, false, nullptr,
                                     stmt->expr_a, stmt->extra);
        }
        default:
            return common::Status::failure(statement_error(*stmt));
    }
}

// W20c2a：按 TAG 发出一次类方法调用（self 为对象块指针）。
}  // namespace
common::Status emit_call_expr(Context& ctx, const ast::Expr& expr) {
    const ast::Ref* ref = ast::ref_at(ctx.program, expr.ref);
    if (ref == nullptr) {
        return common::Status::failure(expression_error(expr));
    }
    // W37：发布期删除的库命令：不发射调用、不求值实参；表达式位置只
    // 给出类型默认值（0/NULL），保证栈与寄存器约定完整。
    const ReleaseTrim release_trim = classify_release_trim(ctx, *ref);
    if (release_trim == ReleaseTrim::DebugVersionTrue) {
        // W37-P0：调试版 `是否为调试版` 内联为真（结果类型 Bool）。
        ctx.emitter.mov_r32_imm32(Reg::eax, 1);
        ctx.expr_owner = TextOwner::Const;
        ctx.expr_bin_owner = BinOwner::Const;
        return {};
    }
    if (release_trim == ReleaseTrim::DisabledCommand ||
        release_trim == ReleaseTrim::DebugVersionFalse) {
        ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
        ctx.expr_owner = TextOwner::Const;    // eax = NULL 文本
        ctx.expr_bin_owner = BinOwner::Const; // eax = NULL 字节集块
        return {};
    }
    // W18：结束 是 void 语句命令，不能作为表达式（ECL 10066）。
    if (ref->kind == ast::RefKind::Core && ref->tag == kCommandEnd) {
        return common::Status::failure(
            "codegen: 结束 has no return value (ECL error 10066)");
    }
    // W20c1 阶段 0：spec 取变量地址/取变量数据地址 内联发射。
    const VariableAddressKind address_kind =
        variable_address_command(ctx, *ref);
    if (address_kind != VariableAddressKind::None) {
        return emit_variable_address_call(
            ctx, expr.kids, address_kind == VariableAddressKind::Data);
    }
    // krnln reserved 1..56 的无实现伪命令（编译器内联）。
    if (ref->kind == ast::RefKind::Core) {
        switch (ref->tag) {
            case kCommandSelect:
                return emit_select_expr(ctx, expr);
            case kCommandChoose:
                return emit_choose_expr(ctx, expr);
            case kCommandXchgVar:
            case kCommandForceXchgVar:
                return common::Status::failure(
                    std::string("codegen: ") +
                    (ref->tag == kCommandXchgVar ? "交换变量"
                                                 : "强制交换变量") +
                    " has no return value (ECL 10066)");
            case kCommandIsMissing:
                return emit_inline_is_missing(ctx, expr.kids);
            case kCommandCloneConstData:
                // N5-2：表达式位置返回 ALL {lo=EAX,hi=EDX,dt=ECX}。
                return emit_inline_clone_const_data(ctx, expr.kids, true);
            case kCommandHex:
                return emit_inline_numeric_text(ctx, expr.kids, 16, 8,
                                                "十六进制");
            case kCommandBinary:
                return emit_inline_numeric_text(ctx, expr.kids, 2, 32,
                                                "二进制");
            case kCommandAppName:
                return emit_inline_app_name(ctx, expr.kids);
            case kCommandSelf:
                // krnln 类自身（#673）：ECL OBJ 实测返回 `[ebp+8]`，即
                // “保存对象指针的 4B 槽地址”（`&槽`），**不再解引用**。
                // class-model 2a 后该地址与 `取变量数据地址(局部类变量)`
                // 相同（ECL 一致）。非类方法没有 self 参数，必须明确报错
                // 而不是发 0。
                if (ctx.current_class == nullptr) {
                    return common::Status::failure(
                        "codegen: 类自身 只能在类方法中使用（当前方法不是"
                        "类方法，ECL 无 self 参数）");
                }
                ctx.emitter.mov_r32_mem(Reg::eax,
                                        mem(Reg::ebp, ctx.self_disp));
                ctx.expr_owner = TextOwner::None;
                ctx.expr_bin_owner = BinOwner::None;
                return {};
            case kCommandFindFile:
                if (!find_file_inline_enabled(ctx.method.tag)) break;
                return emit_find_file_expr(ctx, expr);
            case kCommandRemoveElement:
                return emit_remove_element(ctx, expr.kids);
            case kCommandInsertElement:
            case kCommandMachineCode:
                return common::Status::failure(
                    std::string("codegen: ") +
                    (ref->tag == kCommandInsertElement ? "插入成员"
                                                       : "置入代码") +
                    " has no return value (ECL 10066)");
            default:
                break;
        }
    }
    if (ref->kind == ast::RefKind::Dll) {
        return emit_dll_call(ctx, *ref, expr.kids, true, nullptr);
    }
    if (ref->kind == ast::RefKind::Method) {
        // G2：txt 绑定后声明式模块方法可能被绑定为消费者声明桩 TAG；
        // 打开了 --epk-dispatch 且该 TAG 有 EPK 目标时改走派发。
        // B131：派发表也按模块侧 module_tag 建键，可能与消费者同数值的
        // 方法 TAG 撞车；Method 引用的合法派发只指向消费者声明桩，必须
        // 校验 consumer_tag==ref.tag（详见语句路径同类注释）。
        if (ctx.options.epk_dispatch != nullptr) {
            const auto found = ctx.options.epk_dispatch->find(ref->tag);
            if (found != ctx.options.epk_dispatch->end() &&
                found->second.consumer_tag == ref->tag) {
                const ast::Range args = call_argument_range(
                    ctx, expr.kids, expr.expr_a, expr.extra);
                return emit_epk_dispatch_call(ctx, *ref, found->second, false,
                                              args, expr.expr_a, nullptr);
            }
        }
        const ast::Range args =
            call_argument_range(ctx, expr.kids, expr.expr_a, expr.extra);
        return emit_user_call(ctx, *ref, false, args, expr.expr_a);
    }
    if (ref->kind == ast::RefKind::Module) {
        if (ctx.options.epk_dispatch != nullptr) {
            const auto found = ctx.options.epk_dispatch->find(ref->tag);
            if (found != ctx.options.epk_dispatch->end()) {
                const ast::Range args = call_argument_range(
                    ctx, expr.kids, expr.expr_a, expr.extra);
                return emit_epk_dispatch_call(ctx, *ref, found->second, false,
                                              args, expr.expr_a, nullptr);
            }
        }
        if (symbol_placeholder_module_call(ctx, *ref, expr.expr_a)) {
            // B143：0x500 符号名变量接收者（声明已丢失），接收者类型无法
            // 唯一确定。ECL 按外部占位符号放行且不发射调用机器码；这里
            // 发射占位值 EAX=0（表达式形态）并计 warning，不伪造类调用。
            warn_symbol_placeholder_module_call(ctx, *ref);
            ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
            ctx.expr_owner = TextOwner::None;
            ctx.expr_bin_owner = BinOwner::None;
            ctx.expr_all_valid = false;
            return {};
        }
        if (is_unresolved_private_old_module_tag(ctx, *ref)) {
            // T9：非公开方法内的死 0x500 旧 TAG。ECL 不在 exe 内联该私有
            // 方法；这里显式降级为“空实现返回 0”（EAX=0），不求值实参，
            // 并计入 warning——不静默吞 Status。与 stage1 同形。
            warn_unresolved_private_old_module_tag(ctx, *ref);
            ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
            ctx.expr_owner = TextOwner::None;
            ctx.expr_bin_owner = BinOwner::None;
            ctx.expr_all_valid = false;
            return {};
        }
        const ast::Range args =
            call_argument_range(ctx, expr.kids, expr.expr_a, expr.extra);
        return common::Status::failure(
            module_call_error(ctx.program, *ref, args.count));
    }
    if (ref->kind == ast::RefKind::Core) {
        if (ref->tag == kCommandArrayCount) {
            return emit_array_count(ctx, expr.kids);
        }
        if (ref->tag == kCommandArrayUBound) {
            return emit_array_ubound(ctx, expr.kids);
        }
    }
    if (ref->kind == ast::RefKind::Lib ||
        (ref->kind == ast::RefKind::Core && !is_inline_operator(ref->tag))) {
        // ECL 1.2.5.7：取标记组件/取事件组件/取所找到组件 在任意表达式
        // 位置都返回 8B 组件值。capture_unit_result 让调用后寄存器保留
        // {obj=eax, unit=edx, typeCode=ecx}，供对象实参等消费方直接使用。
        return emit_library_call(ctx, *ref, expr.kids, true, nullptr,
                                 expr.expr_a, expr.extra,
                                 is_unit_result_command(ctx, *ref));
    }
    if (ref->kind != ast::RefKind::Core) {
        return common::Status::failure(expression_error(expr));
    }
    const std::uint16_t op = static_cast<std::uint16_t>(ref->tag);
    if (op == kOpNeg || op == kOpNot) {
        if (expr.kids.count != 1 ||
            expr.kids.begin + expr.kids.count >
                ctx.program.arena.expr_children.size()) {
            return common::Status::failure(
                "codegen: unary operator requires one operand");
        }
        return emit_unary_op(
            ctx, op, ctx.program.arena.expr_children[expr.kids.begin]);
    }
    if (expr.kids.count > 2 && is_foldable_inline_operator(op)) {
        return emit_variadic_inline(ctx, op, expr.kids);
    }
    if (expr.kids.count != 2 ||
        expr.kids.begin + expr.kids.count >
            ctx.program.arena.expr_children.size()) {
        return common::Status::failure(expression_error(expr));
    }
    return emit_binary_op(
        ctx, op, ctx.program.arena.expr_children[expr.kids.begin],
        ctx.program.arena.expr_children[expr.kids.begin + 1]);
}

// ---------- W20c1：结构地址 / 成员读写 / 整值复制 ----------

common::Status emit_member_address(Context& ctx, const ast::Expr& expr,
                                   Reg target, std::uint32_t depth) {
    if (expr.kind != ast::ExprKind::Member) {
        return common::Status::failure(
            "codegen: expression is not a member access");
    }
    if (auto status =
            emit_struct_root_address(ctx, expr.expr_a, target, depth + 1);
        !status.ok()) {
        return status;
    }
    auto member = resolve_member_info(ctx, expr, depth);
    if (!member.ok()) return member.status();
    ++ctx.member_accesses;
    if (member.value().field->offset != 0) {
        ctx.emitter.add_r32_imm32(target, member.value().field->offset);
    }
    return {};
}

// 结构变量/嵌套结构成员的块地址（用于整值赋值/复制）。
// 阶段 1：嵌套结构成员的块首 = 指针槽再解引用一次。
common::Status emit_struct_address(Context& ctx, ast::ExprId id, Reg target,
                                   std::uint32_t depth) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr != nullptr && expr->kind == ast::ExprKind::Member) {
        auto member = resolve_member_info(ctx, *expr, depth);
        if (!member.ok()) return member.status();
        // 结构成员或类成员（类成员槽内也是 4B 对象块指针）。
        if (!member.value().field->is_struct &&
            !member.value().field->is_class) {
            return common::Status::failure(
                "codegen: target expression is not a struct/class value");
        }
        if (auto status = emit_member_address(ctx, *expr, target, depth);
            !status.ok()) {
            return status;
        }
        ctx.emitter.mov_r32_mem(target, mem(target));
        return {};
    }
    return emit_struct_root_address(ctx, id, target, depth);
}

// dest=edx, src=eax，按紧凑大小逐 4 字节 + 尾字节复制。
void emit_struct_copy(Context& ctx, std::uint32_t size) {
    std::uint32_t offset = 0;
    for (; offset + 4 <= size; offset += 4) {
        ctx.emitter.mov_r32_mem(
            Reg::ecx, mem(Reg::eax, static_cast<std::int32_t>(offset)));
        ctx.emitter.mov_mem_r32(
            mem(Reg::edx, static_cast<std::int32_t>(offset)), Reg::ecx);
    }
    for (; offset < size; ++offset) {
        ctx.emitter.movzx_r32_m8(
            Reg::ecx, mem(Reg::eax, static_cast<std::int32_t>(offset)));
        ctx.emitter.mov_m8_r8(
            mem(Reg::edx, static_cast<std::int32_t>(offset)), Reg8::cl);
    }
}

// 循环体顶层语句是否无条件跳出/返回（只看顶层，不递归进 If/Loop）。
common::Status emit_block(Context& ctx, const ast::Stmt& block,
                          std::uint32_t depth) {
    return emit_statements(ctx, block.kids, depth);
}

common::Status emit_class_free_owned_block(Context& ctx,
                                           const ClassLayout& static_cls) {
    ctx.emitter.push_r32(Reg::eax);  // 保存对象块（可空）
    if (auto status =
            emit_class_runtime_destroy_ptr(ctx, static_cls, Reg::eax);
        !status.ok()) {
        return status;
    }
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
    ctx.emitter.push_r32(Reg::eax);
    emit_heap_call(ctx, "_krnl_MFree");
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
    ctx.emitter.add_r32_imm32(Reg::esp, 4);  // 丢弃保存的块指针
    return {};
}

// W20c2d：非局部类目标（全局/程序集类变量、类字段、类元素）的整体赋值。
// 顺序与局部类变量一致：clone-new → destroy-old → install。
// 栈布局：[esp]=目标 4B 指针槽地址，+4=源对象；临时块另压在最上。
common::Status emit_class_lifecycle_call(Context& ctx, std::uint32_t method_tag,
                                         const VariableSlot& slot,
                                         bool constructor) {
    if (method_tag == 0) return {};
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebp, slot.disp));
    if (auto status = emit_class_lifecycle_call_ptr(ctx, method_tag, Reg::eax,
                                                    constructor);
        !status.ok()) {
        return status;
    }
    return {};
}

// W20c：对象块指针在寄存器中时的生命周期调用（类字段析构用）。
common::Status emit_class_lifecycle_call_ptr(Context& ctx,
                                             std::uint32_t method_tag,
                                             Reg ptr_reg, bool constructor) {
    if (method_tag == 0) return {};
    if (ctx.options.user_methods == nullptr) {
        return common::Status::failure(
            "codegen not implemented for class lifecycle (no method table)");
    }
    const UserMethodTarget* target = find_user_target(ctx, method_tag);
    if (target == nullptr) {
        return common::Status::failure(
            "codegen: unknown class lifecycle method tag " +
            std::to_string(method_tag));
    }
    if (!target->emitted) {
        return common::Status::failure(
            "codegen: class lifecycle method " +
            method_display_name(*target) +
            " is not emitted (unreachable or missing body)");
    }
    // class-model 2a：生命周期方法收 `&槽`。调用方先压 4B 临时槽（内为
    // 对象块指针），再把该槽地址作为 self 压栈（ECL OBJ：
    // `push obj; mov eax,esp; push eax; call _初始化/_销毁`）。
    // 注意：被调方法不保存 EBX，多级 ctor/dtor 的调用点必须从栈重载对象。
    ctx.emitter.push_r32(ptr_reg);
    ctx.emitter.mov_r32_r32(Reg::eax, Reg::esp);
    ctx.emitter.push_r32(Reg::eax);
    const std::size_t call_start = ctx.emitter.size();
    ctx.emitter.call_rel32(0);
    ctx.fixups.push_back(ctx.fixup(
        static_cast<std::uint32_t>(call_start + 1), target->symbol,
        kRelRel32));
    if (ctx.options.call_abi == CallAbi::kLinkImage) {
        // ECL callee-clean：`_初始化/_销毁` 的 `ret 4` 已弹掉 `&槽`，
        // 只剩对象临时槽由调用方清理。这类编译器生成的生命周期方法
        // 不应有声明参数；若有，无法按 N 平衡，明确报错。
        if (target->params.count != 0) {
            return common::Status::failure(
                "codegen: LinkImage ABI 下带参数的类生命周期方法暂不支持"
                "（" + method_display_name(*target) + "）");
        }
        ctx.emitter.add_r32_imm32(Reg::esp, 4);
    } else {
        // ecxx COFF 方法普通 `ret`（调用方清栈）：`&槽` + 对象槽两个。
        ctx.emitter.add_r32_imm32(Reg::esp, 8);
    }
    ++ctx.user_calls;
    if (constructor) {
        ++ctx.class_ctors;
    } else {
        ++ctx.class_dtors;
    }
    return {};
}

common::Status emit_default_return(Context& ctx) {
    // W20c1b：结构返回方法隐式落尾时，返回全零块（调用方会拥有并释放）。
    // 阶段 1：零块内的嵌套结构槽必须先构造出有效内层块，否则调用方
    // 赋值/析构会解引用空槽。
    if (const StructLayout* structure =
            ctx.data_layout.find_struct(ctx.method.ret_type);
        structure != nullptr) {
        ctx.emitter.push_imm32(structure->size);
        emit_heap_call(ctx, "_krnl_MMalloc");
        ctx.emitter.add_r32_imm32(Reg::esp, 4);
        std::uint32_t offset = 0;
        for (; offset + 4 <= structure->size; offset += 4) {
            ctx.emitter.mov_mem_imm32(
                mem(Reg::eax, static_cast<std::int32_t>(offset)), 0);
        }
        for (; offset < structure->size; ++offset) {
            ctx.emitter.mov_m8_imm8(
                mem(Reg::eax, static_cast<std::int32_t>(offset)), 0);
        }
        ctx.emitter.push_r32(Reg::eax);  // 保存返回块（构造成员会改写 eax）
        if (struct_fields_have_owned_fields(ctx, structure->fields)) {
            ctx.emitter.push_r32(Reg::ebx);
            ctx.emitter.mov_r32_r32(Reg::ebx, Reg::eax);
            auto status =
                emit_container_construct_fields(ctx, structure->fields);
            ctx.emitter.pop_r32(Reg::ebx);
            if (!status.ok()) return status;
        }
        {
            ast::Ref lifecycle_ref;
            if (support_element_lifecycle(ctx, *structure, true,
                                          lifecycle_ref)) {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
                if (auto status = emit_support_lifecycle_call(
                        ctx, *structure, Reg::eax, true);
                    !status.ok()) {
                    return status;
                }
            }
        }
        ctx.emitter.pop_r32(Reg::eax);  // 返回块
        ctx.emitter.jmp_label(ctx.epilogue);
        return {};
    }
    // C9-5：通用型（ALL）隐式落尾：EAX=lo / EDX=hi / ECX=dt 全部清零
    //（dt=0 表示空白，消费点会报运行期错误）。
    if ((ctx.method.ret_type & ~0x20000000u) == kDtAll) {
        ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
        ctx.emitter.xor_r32_r32(Reg::ecx, Reg::ecx);
        ctx.emitter.jmp_label(ctx.epilogue);
        return {};
    }
    // 组件型返回：隐式落尾防御性返回 {obj=0, unit=0}（ECL 10022 会拒绝
    // 缺返回，ecxx 的 return_check 对库类型码放行，两寄存器保持一致）。
    if (method_returns_support_component(ctx)) {
        ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
        ctx.emitter.jmp_label(ctx.epilogue);
        return {};
    }
    const ValueType type = method_return_type(ctx.method);
    if (type == ValueType::Double) {
        ctx.emitter.fldz();
    } else if (type == ValueType::Statement) {
        // C90-1a：语句型隐式落尾返回全零 8B（EDX:EAX）。
        ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
    } else if (type == ValueType::Bool) {
        // ECL 语义：逻辑返回值的隐式返回为真（窗口“可否被关闭”事件
        // 未显式返回时必须允许关闭；test1 ECL 参考实测）。
        ctx.emitter.mov_r32_imm32(Reg::eax, 1);
    } else {
        // Int/Text 的 0 是合法“空值”（Text 为空指针）。
        ctx.emitter.mov_r32_imm32(Reg::eax, 0);
    }
    ctx.emitter.jmp_label(ctx.epilogue);
    return {};
}

}  // namespace detail
}  // namespace ecxx::codegen
