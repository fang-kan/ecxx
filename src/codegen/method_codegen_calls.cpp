#include "codegen/method_codegen_internal.h"

#include "codegen/linkimage_diag.h"

namespace ecxx::codegen {
namespace detail {
namespace {
std::string dll_type_label(const Context& ctx, std::uint32_t type_code);
bool dll_scalar_type_known(std::uint32_t type_code) noexcept;
common::Result<std::uint32_t> flatten_dll_struct(
    Context& ctx, const StructLayout& layout, std::uint32_t src_base,
    std::uint32_t wire_base, std::vector<DllWireField>& out,
    std::uint32_t depth, std::vector<std::uint32_t> src_chain = {});
common::Result<std::uint32_t> flatten_dll_field_list(
    Context& ctx, const std::vector<StructField>& fields,
    std::uint32_t src_base, std::uint32_t wire_base,
    std::vector<DllWireField>& out, std::uint32_t depth,
    std::vector<std::uint32_t> src_chain = {});
void dll_emit_value_as_int(Context& ctx, ast::ExprId id);
common::Status validate_dll_lvalue(Context& ctx, ast::ExprId id);
const ast::VarDecl* dll_param_decl(const Context& ctx,
                                   const ast::DllDecl& dll,
                                   std::uint32_t index);
common::Status plan_dll_argument(Context& ctx, const ast::DllDecl& dll,
                                 std::uint32_t index, ast::ExprId id,
                                 DllArgPlan& plan);
void emit_dll_source_chain(Context& ctx, const DllWireField& field,
                           Reg target, LabelId skip);
void emit_dll_pack(Context& ctx, const std::vector<DllWireField>& fields,
                   std::uint32_t wire_base, std::uint32_t pushed);
void emit_dll_unpack(Context& ctx, const std::vector<DllWireField>& fields,
                     std::uint32_t wire_base, std::uint32_t saved);
// R14-3：ECL 文本写回语义（dll-array-writeback-evidence.md §2.3）：
// 新旧指针相同则跳过；否则 MFree(旧串)；新串 NULL 或空串 → 槽写 NULL；
// 否则 strlen+1 → MMalloc → 深拷贝（不采纳 DLL 指针）。
void emit_dll_text_assign(Context& ctx, const Mem& dst, const Mem& wire);
// R14-3：结构/类元素数组调用后逐元素字段级写回（写回后 MFree 临时块）。
void emit_dll_array_writeback(Context& ctx, const DllArgPlan& plan,
                              std::uint32_t pack_bytes);
common::Result<bool> array_literal_matches(Context& ctx,
                                           const ast::Expr& expr,
                                           ValueType target);
std::uint32_t array_literal_pointer_block_size(const ast::Expr& expr);
common::Status emit_array_literal_pointer_block(
    Context& ctx, const ast::Expr& expr, ValueType element_type,
    std::uint32_t block_bytes);
// R26-C5：把文本/字节集数组字面量的指针块写到“形参声明帧之上”的预留区
// 内，offset 为块首相对当前 esp 的静态偏移（块不插入声明帧）。
common::Status emit_array_literal_pointer_block_at(
    Context& ctx, const ast::Expr& expr, ValueType element_type,
    std::uint32_t block_bytes, std::int32_t offset);
void emit_push_struct_temp_slot(Context& ctx, std::uint32_t& call_bytes);
// R26-C5：数组字面量/省略可空数组的 4B 临时槽写到形参声明帧之上的预留区
// （offset 为槽相对当前 esp 的静态偏移），再压隐藏 owner 与槽地址。
void emit_push_array_temp_slot(Context& ctx, bool have_block,
                               std::int32_t offset, bool optional = false,
                               bool provided = true);
// 旧行为（ECXX_LINKIMAGE_ARRAY_TEMP_EXTRA=0）：4B 临时槽内插在形参帧里，
// 会把索引更大的形参 [ebp+disp] 整体挤偏（已废弃，仅用于 bisect）。
void emit_push_array_temp_slot_link_image(Context& ctx, bool have_block,
                                          std::uint32_t& call_bytes,
                                          bool optional = false,
                                          bool provided = true);
// R27-C3：LinkImage 也把 4B 临时槽写进形参声明帧之上的 array extra 区
// （静态偏移，不再 sub esp），并把原始块指针另存到 orig 槽，供调用后
// “块指针是否被替换”的比较门控使用。
void emit_push_array_temp_slot_link_image_at(Context& ctx, bool have_block,
                                             std::int32_t offset,
                                             std::int32_t orig_offset);
// 回退开关（默认开；只影响 LinkImage/EPK 分支，COFF 不受影响）。
bool linkimage_array_temp_extra_enabled();
bool linkimage_array_temp_free_enabled();
// R27-C4：COFF 下把用户方法实参临时槽（结构/类/非左值参考/组件 8B/窗口
// 8B/属性参考/空槽）从“声明帧内插”改为“声明帧之上的统一 temp spill 区”。
// 默认开；ECXX_COFF_TEMP_SPILL=0 回退旧内插行为（A/B 与字节门禁用）。
// R27-C5：LinkImage/EPK（ECL 外部 4B 帧 + callee-clean `ret N`）复用同一
// T 区；开关为 ECXX_LINKIMAGE_TEMP_SPILL=0（与 ECXX_LINKIMAGE_ARRAY_TEMP_*
// 相互独立）。
bool coff_temp_spill_enabled();
bool linkimage_temp_spill_enabled();
void emit_push_array_temp_slot_external(Context& ctx, bool have_block,
                                        std::uint32_t higher_param_bytes,
                                        std::uint32_t temp_index);
// R14-3：需要调用期临时块（owned 槽 + 8B scratch）的数组变换。
// 文本/标量元素数组直传内部数据区，无临时块。
bool dll_array_uses_temp(const DllArgPlan& plan) {
    return plan.array_transform == DllArrayTransform::BinaryPtrTemp ||
           plan.array_transform == DllArrayTransform::StructFlat ||
           plan.array_transform == DllArrayTransform::ClassFlat;
}

// R15-1（D）：空动态文本数组的 DLL 观感。ECL 对 `文本型,"0"` 在方法序言
// 就 MMalloc(8) 建 `[1][0]` 块；这里在调用点对空块兜底压共享空数组数据区
// （块+8，非 NULL），与 ECL `emptytxt` 探针对齐。
void emit_empty_array_data_pointer(Context& ctx, Reg target) {
    if (ctx.empty_array_symbol.empty()) {
        StaticBlock block;
        block.symbol = "__ecxx_bin_empty_array_m" + symbol_scope_id(ctx);
        // R17-6：12B = [nDims=1][dim0=0][元素 0=0]；与
        // `emit_empty_array_constant`/`emit_empty_bin_pointer` 的共享块
        // 同尺寸同布局（符号名相同，尺寸必须一致）。
        block.bytes.assign(12, 0);
        block.bytes[0] = 1;  // nDims=1, dim[0]=0
        ctx.empty_array_symbol = block.symbol;
        ctx.static_blocks.push_back(std::move(block));
    }
    const std::size_t start = ctx.emitter.size();
    ctx.emitter.mov_r32_imm32(target, 0);
    ctx.fixups.push_back(ctx.fixup(
        static_cast<std::uint32_t>(start + 1), ctx.empty_array_symbol,
        kRelDir32));
    ctx.emitter.add_r32_imm32(target, 8);
}

std::string dll_type_label(const Context& ctx, std::uint32_t type_code) {
    if (const StructLayout* structure =
            ctx.data_layout.find_struct(type_code);
        structure != nullptr) {
        return std::string(ast::string_at(ctx.program, structure->name));
    }
    if (const ClassLayout* klass = ctx.data_layout.find_class(type_code);
        klass != nullptr) {
        return std::string(ast::string_at(ctx.program, klass->name));
    }
    switch (type_code) {
        case 0x80000000u: return "通用型";
        case 0x80000001u:
        case 0x80000301u: return "整数型";
        case 0x80000002u: return "逻辑型";
        case 0x80000003u: return "日期时间型";
        case 0x80000004u: return "文本型";
        case 0x80000005u: return "字节集";
        case 0x80000006u: return "子程序指针";
        case 0x80000101u: return "字节型";
        case 0x80000201u: return "短整数型";
        case 0x80000401u: return "长整数型";
        case 0x80000501u: return "小数型";
        case 0x80000601u: return "双精度小数型";
        case kDtComObject: return "对象";
        case kDtVariant: return "变体型";
        default: {
            // 未知类型码按 8 位十六进制输出，与其它诊断的 TAG 形态一致
            // （此前 `"0x" + std::to_string` 把十进制值冠以 0x，易误读）。
            static constexpr char kHex[] = "0123456789ABCDEF";
            std::string text = "0x";
            text.reserve(10);
            for (int i = 7; i >= 0; --i) {
                text.push_back(kHex[(type_code >> (4 * i)) & 0x0Fu]);
            }
            return text;
        }
    }
}

// 结构成员/元素是否为内置标量（不含文本/字节集/结构/类）。
bool dll_scalar_type_known(std::uint32_t type_code) noexcept {
    switch (type_code) {
        case 0x80000000u:
        case 0x80000001u:
        case 0x80000301u:
        case 0x80000002u:
        case 0x80000003u:
        case 0x80000101u:
        case 0x80000201u:
        case 0x80000401u:
        case 0x80000501u:
        case 0x80000601u:
            return true;
        default:
            return false;
    }
}

// 把结构布局按 pack(1) 展平为线格式字段。wire_base 是起始线偏移。
// src_chain 是嵌套结构的 4B 指针槽路径（顶层为空）。
common::Result<std::uint32_t> flatten_dll_struct(Context& ctx, const StructLayout& layout, std::uint32_t src_base, std::uint32_t wire_base, std::vector<DllWireField>& out, std::uint32_t depth, std::vector<std::uint32_t> src_chain) {
    return flatten_dll_field_list(ctx, layout.fields, src_base, wire_base, out,
                                  depth, std::move(src_chain));
}

// R14-3：字段列表的展平实现（结构体与类元素共用：类字段以 +0 对象头为
// 0 号线格式字段，成员偏移从 4 起，因此同一套 pack(1) 规则适用）。
common::Result<std::uint32_t> flatten_dll_field_list(Context& ctx, const std::vector<StructField>& fields, std::uint32_t src_base, std::uint32_t wire_base, std::vector<DllWireField>& out, std::uint32_t depth, std::vector<std::uint32_t> src_chain) {
    if (depth > kMaxDepth) {
        return common::Status::failure(
            "codegen: DLL struct nesting exceeds 512");
    }
    std::uint32_t cursor = wire_base;
    for (const StructField& field : fields) {
        const std::string field_name =
            std::string(ast::string_at(ctx.program, field.name));
        if (field.is_array) {
            if (field.is_dynamic) {
                return common::Status::failure(
                    "codegen not implemented for DLL struct member array \"" +
                    field_name + "\" (dynamic)");
            }
            if (field.array_unsupported) {
                return common::Status::failure(
                    "codegen not implemented for DLL struct member array \"" +
                    field_name + "\" (element type " +
                    field.array_unsupported_type + ")");
            }
            const ClassLayout* element_class =
                ctx.data_layout.find_class(field.type_code);
            const StructLayout* element_struct =
                ctx.data_layout.find_struct(field.type_code);
            DllWireField item;
            item.src_offset = src_base + field.offset;
            item.wire_offset = cursor;
            item.array_data_offset = field.array_data_offset;
            item.element_count = field.array_element_count;
            item.src_chain = src_chain;
            if (element_class != nullptr) {
                // R15-1：类元素成员数组 = count×递归 wire（含每元素 +0 合成
                // 头）；写回同样递归（dll-nested-array-evidence §3.2）。
                DllWireField header;
                header.kind = DllWireKind::Dword;
                header.src_offset = 0;
                header.wire_offset = 0;
                item.element_fields.push_back(header);
                auto nested_end = flatten_dll_field_list(
                    ctx, element_class->fields, 0, 4, item.element_fields,
                    depth + 1);
                if (!nested_end.ok()) return nested_end.status();
                item.element_wire_size = nested_end.value();
                item.kind = DllWireKind::ClassArray;
            } else if (element_struct != nullptr) {
                auto nested_end = flatten_dll_struct(
                    ctx, *element_struct, 0, 0, item.element_fields,
                    depth + 1);
                if (!nested_end.ok()) return nested_end.status();
                item.element_wire_size = nested_end.value();
                item.kind = DllWireKind::StructArray;
            } else if (field.type == ValueType::Text) {
                item.kind = DllWireKind::TextArray;
                item.element_wire_size = 4;
            } else if (field.type == ValueType::Binary) {
                item.kind = DllWireKind::BinaryArray;
                item.element_wire_size = 4;
            } else if (!dll_scalar_type_known(field.type_code)) {
                return common::Status::failure(
                    "codegen not implemented for DLL struct member array \"" +
                    field_name + "\" (element type " +
                    dll_type_label(ctx, field.type_code) + ")");
            } else {
                const std::uint32_t element_width =
                    scalar_type_size(field.type_code);
                switch (element_width) {
                    case 1: item.kind = DllWireKind::ByteArray; break;
                    case 2: item.kind = DllWireKind::ShortArray; break;
                    case 4: item.kind = DllWireKind::DwordArray; break;
                    default: item.kind = DllWireKind::QwordArray; break;
                }
                item.element_wire_size = element_width;
            }
            const std::uint64_t total =
                static_cast<std::uint64_t>(item.element_wire_size) *
                field.array_element_count;
            if (total > kMaxDllStructWireBytes ||
                cursor + total > kMaxDllStructWireBytes) {
                return common::Status::failure(
                    "codegen: DLL struct argument is too large for stack "
                    "temporary");
            }
            out.push_back(std::move(item));
            cursor += static_cast<std::uint32_t>(total);
            continue;
        }
        if (field.is_struct) {
            // 批 3e：内部布局把嵌套结构成员改为 4B 指针槽；DLL 线格式
            // 按 ECL 实测（dll-codegen-plan §3.5 s6）递归展平，不是指针。
            // 子字段源地址相对内层块，指针槽路径追加当前槽偏移。
            const StructLayout* nested =
                ctx.data_layout.find_struct(field.type_code);
            if (nested == nullptr) {
                return common::Status::failure(
                    "codegen: DLL 结构参数的嵌套结构成员 \"" + field_name +
                    "\" 布局缺失");
            }
            std::vector<std::uint32_t> child_chain = src_chain;
            child_chain.push_back(src_base + field.offset);
            auto nested_end = flatten_dll_struct(
                ctx, *nested, 0, cursor, out, depth + 1,
                std::move(child_chain));
            if (!nested_end.ok()) return nested_end.status();
            cursor = nested_end.value();
            if (cursor > kMaxDllStructWireBytes) {
                return common::Status::failure(
                    "codegen: DLL struct argument is too large for stack "
                    "temporary");
            }
            continue;
        }
        if (field.is_class ||
            ctx.data_layout.find_class(field.type_code) != nullptr) {
            // R15-1：嵌套类成员 = 4B 对象块指针；线格式递归内联整对象
            // （含其 +0 vtable、字段、文本指针）。先放合成 +0 Dword，再按
            // 内层块首递归字段（dll-nested-array-evidence §6.1.2.7）。
            const ClassLayout* nested =
                ctx.data_layout.find_class(field.type_code);
            if (nested == nullptr) {
                return common::Status::failure(
                    "codegen: DLL 结构参数的嵌套类成员 \"" + field_name +
                    "\" 布局缺失");
            }
            std::vector<std::uint32_t> child_chain = src_chain;
            child_chain.push_back(src_base + field.offset);
            if (cursor + 4 > kMaxDllStructWireBytes) {
                return common::Status::failure(
                    "codegen: DLL struct argument is too large for stack "
                    "temporary");
            }
            DllWireField header;
            header.kind = DllWireKind::Dword;
            header.src_offset = 0;
            header.wire_offset = cursor;
            header.src_chain = child_chain;
            out.push_back(std::move(header));
            cursor += 4;
            auto nested_end = flatten_dll_field_list(
                ctx, nested->fields, 0, cursor, out, depth + 1,
                std::move(child_chain));
            if (!nested_end.ok()) return nested_end.status();
            cursor = nested_end.value();
            if (cursor > kMaxDllStructWireBytes) {
                return common::Status::failure(
                    "codegen: DLL struct argument is too large for stack "
                    "temporary");
            }
            continue;
        }
        DllWireField item;
        item.src_offset = src_base + field.offset;
        item.wire_offset = cursor;
        item.src_chain = src_chain;
        if (field.type == ValueType::Text) {
            item.kind = DllWireKind::Text;
            cursor += 4;
        } else if (field.type == ValueType::Binary) {
            item.kind = DllWireKind::Binary;
            cursor += 4;
        } else {
            switch (field.type_code) {
                case 0x80000101u:  // 字节型
                    item.kind = DllWireKind::Byte;
                    cursor += 1;
                    break;
                case 0x80000201u:  // 短整数型
                    item.kind = DllWireKind::Short;
                    cursor += 2;
                    break;
                case 0x80000003u:  // 日期时间型
                case 0x80000401u:  // 长整数型
                case 0x80000601u:  // 双精度
                    item.kind = DllWireKind::Qword;
                    cursor += 8;
                    break;
                case 0x80000000u:
                case 0x80000001u:
                case 0x80000301u:
                case 0x80000002u:
                case 0x80000006u:  // 子程序指针（4B 代码地址）
                    // container-writer.md:129 明确子程序指针为 4B；DLL 结构
                    // 参数里的 `子程序指针` 成员按 4B 指针槽展平，内部布局
                    // 已由 SubPtr 赋值写入方法地址（method_codegen_expr
                    // SubPtr 路径）。
                case 0x80000501u:  // 小数型（4B 原始位）
                    item.kind = DllWireKind::Dword;
                    cursor += 4;
                    break;
                default:
                    return common::Status::failure(
                        "codegen not implemented for DLL struct member \"" +
                        field_name + "\" (type " +
                        dll_type_label(ctx, field.type_code) + ")");
            }
        }
        if (cursor > kMaxDllStructWireBytes) {
            return common::Status::failure(
                "codegen: DLL struct argument is too large for stack "
                "temporary");
        }
        out.push_back(item);
    }
    return cursor;
}

// R14-3/R15-1：类元素数组线格式 = 递归 pack(1)（+0 对象头、成员按声明
// 宽度；嵌套结构/类与成员数组递归内联）。线宽与 class.size **无关**：
// class.size 是对象块字节数（窄标量占 4B 槽），临时块必须按展平结果分配
// （dll-nested-array-evidence §0.2）。
common::Result<std::uint32_t> flatten_dll_class_element(
    Context& ctx, const ClassLayout& cls, std::vector<DllWireField>& out) {
    DllWireField header;
    header.kind = DllWireKind::Dword;
    header.src_offset = 0;
    header.wire_offset = 0;
    out.push_back(header);
    return flatten_dll_field_list(ctx, cls.fields, 0, 4, out, 0);
}

// 发出一次右值到整数（Double/Float 向零截断）。
void dll_emit_value_as_int(Context& ctx, ast::ExprId id) {
    const ValueType type = type_of(ctx, id);
    if (type == ValueType::Double || type == ValueType::Float) {
        emit_value_to_int(ctx, type);
    }
}

common::Status validate_dll_lvalue(Context& ctx, ast::ExprId id) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) {
        return common::Status::failure(
            "codegen: DLL reference argument is not an expression");
    }
    if (expr->kind == ast::ExprKind::Index) {
        auto array = array_ref_for_index(ctx, *expr);
        if (!array.ok()) {
            // R22-R4：字节集元素 `b[i]` 也是可写左值（单字节），与
            // emit_expr/emit_lvalue_address 的字节集回退保持一致。
            auto base_code = expression_type_code(ctx, expr->expr_a, 0);
            if (base_code.ok() && is_binary_type_code(base_code.value())) {
                return {};
            }
            return common::Status::failure(
                "codegen: DLL reference argument is not an lvalue");
        }
        return {};
    }
    auto lvalue = resolve_lvalue(ctx, id);
    if (!lvalue.ok()) {
        return common::Status::failure(
            "codegen: DLL reference argument is not an lvalue");
    }
    return {};
}

const ast::VarDecl* dll_param_decl(const Context& ctx,
                                   const ast::DllDecl& dll,
                                   std::uint32_t index) {
    const std::uint32_t var_index = dll.params.begin + index;
    if (index >= dll.params.count || var_index >= ctx.program.vars.size()) {
        return nullptr;
    }
    return &ctx.program.vars[var_index];
}

common::Status plan_dll_argument(Context& ctx, const ast::DllDecl& dll,
                                 std::uint32_t index, ast::ExprId id,
                                 DllArgPlan& plan) {
    const ast::VarDecl* decl = dll_param_decl(ctx, dll, index);
    if (decl == nullptr) {
        return common::Status::failure(
            "codegen: DLL parameter declaration index out of range");
    }
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr ||
        (expr->kind == ast::ExprKind::Literal &&
         static_cast<ast::LitKind>(expr->lit_kind) == ast::LitKind::Empty)) {
        return common::Status::failure(
            "codegen not implemented for DLL argument " + std::to_string(index) +
            " of \"" + std::string(ast::string_at(ctx.program, dll.name)) +
            "\" (missing argument)");
    }
    plan.id = id;
    plan.type_code = decl->type;
    const bool is_array = decl->dims != 0 || (decl->flags & 8u) != 0;
    const bool is_reference = (decl->flags & 2u) != 0;
    const std::uint32_t code = decl->type;

    if (is_array) {
        const std::uint32_t element_code = code & ~0x20000000u;
        const StructLayout* element_struct =
            ctx.data_layout.find_struct(element_code);
        const ClassLayout* element_class =
            ctx.data_layout.find_class(element_code);
        // R14-3：类元素数组线格式是对象块拷贝，+0 必须是 2b vtable 方法表。
        // CLASS-MODEL 2b-4 / B16-2：LinkImage/EPK 的 const vtable 落地后，
        // ECL `-p` EPK 金标准实测（tmp/r15-1/epkcls，经 el.exe 运行）确认
        // 类数组线格式与 COFF 同构：递归 pack(1)、+0=EPK const vtable 指针、
        // 调用走 `_krnl_MCallDllCmd` 后逐元素字段写回、文本成员数组不写回。
        // 因此 LinkImage 不再单独拒绝，与 COFF 共用同一套展平/写回路径；
        // 仅保留“无 vtable 模型”的拒绝（LinkImage 下该开关恒为真）。
        if (element_class != nullptr && !ctx.options.class_model_vtable) {
            return common::Status::failure(
                "codegen not implemented for DLL class array element type " +
                dll_type_label(ctx, element_code) +
                " (requires class vtable model)");
        }
        // R13-2c：ECL 1.2.5.7 接受文本/字节集元素数组（ECL OBJ 取证见
        // docs/reference/dll-text-array-evidence.md §2/§3）。文本数组直接传
        // 内部 char* 数据区指针，零分配；字节集数组需临时 4B 指针数组。
        // 注意不要把文本/字节集加进 dll_scalar_type_known：它还被结构成员
        // 数组判定复用（flatten_dll_struct），会误放行结构内文本成员数组。
        const bool element_is_text = element_code == 0x80000004u;
        const bool element_is_binary = element_code == 0x80000005u;
        if (element_struct == nullptr && element_class == nullptr &&
            !element_is_text && !element_is_binary &&
            !dll_scalar_type_known(element_code)) {
            return common::Status::failure(
                "codegen not implemented for DLL array element type " +
                dll_type_label(ctx, element_code));
        }
        if (expr->kind != ast::ExprKind::RefExpr &&
            expr->kind != ast::ExprKind::Member) {
            return common::Status::failure(
                "codegen: DLL array argument " + std::to_string(index) +
                " requires an array variable");
        }
        auto array = resolve_array_ref(ctx, *expr);
        if (!array.ok()) return array.status();
        const std::uint32_t declared = code & ~0x20000000u;
        const std::uint32_t actual =
            array.value().element_type_code & ~0x20000000u;
        if (declared != 0 && declared != actual) {
            return common::Status::failure(
                "codegen: DLL array argument element type mismatch (declared " +
                dll_type_label(ctx, declared) + ", actual " +
                dll_type_label(ctx, actual) + ")");
        }
        if (element_struct != nullptr) {
            // 批 3e/R15-1：结构元素数组按递归 pack(1) 展平为连续元素块；
            // 嵌套结构/类、标量/文本/字节集/结构成员数组均内联。
            auto wire_end = flatten_dll_struct(ctx, *element_struct, 0, 0,
                                               plan.array_element_fields, 0);
            if (!wire_end.ok()) return wire_end.status();
            plan.array_transform = DllArrayTransform::StructFlat;
            plan.array_writeback = true;
            plan.array_element_layout = element_struct;
            plan.array_element_wire_size = wire_end.value();
        } else if (element_class != nullptr) {
            // R14-3/R15-1：类元素数组按递归 pack(1) 展平（+0 对象头 +
            // 字段），临时块大小用展平结果，**不是** class.size。
            auto wire_end = flatten_dll_class_element(
                ctx, *element_class, plan.array_element_fields);
            if (!wire_end.ok()) return wire_end.status();
            plan.array_transform = DllArrayTransform::ClassFlat;
            plan.array_writeback = true;
            plan.array_element_class = element_class;
            plan.array_element_wire_size = wire_end.value();
        } else if (element_is_binary) {
            // ECL：字节集元素数组在调用期新建 4B 指针数组，每元素 =
            // 元素块 ? 元素块+8 : 0，调用后 MFree；元素本身不复制。
            plan.array_transform = DllArrayTransform::BinaryPtrTemp;
        } else if (element_is_text) {
            // ECL：文本元素数组直接传内部 char* 数据区，零分配/零复制；
            // 也正因为 DLL 可改写元素槽，清理该数组时不得逐元素 MFree。
            plan.array_transform = DllArrayTransform::TextDirect;
        }
        plan.kind = DllArgPlan::Kind::Array;
        plan.array = array.value();
        plan.push_bytes = 4;
        // R15-1：登记“曾传给 DLL 的文本数组”，覆盖成员数组（用成员
        // StructField.tag 作身份）。清理时元素释放走安全释放。
        if (element_is_text) {
            if (plan.array.is_member) {
                // R17-6：LinkImage/EPK 成员文本数组同样登记；safe-free 在
                // 宿主 `ecxx_epk_free`（help+0x20）里做进程堆门控。
                if (plan.array.member_tag != 0) {
                    ctx.dll_text_array_tags.insert(plan.array.member_tag);
                }
            } else if (plan.array.slot.tag != 0) {
                ctx.dll_text_array_tags.insert(plan.array.slot.tag);
            }
        }
        return {};
    }

    if (ctx.data_layout.find_struct(code) != nullptr) {
        const StructLayout* layout = ctx.data_layout.find_struct(code);
        auto actual = expression_type_code(ctx, id, 0);
        if (!actual.ok()) return actual.status();
        if (actual.value() != code) {
            return common::Status::failure(
                "codegen: DLL struct argument type mismatch (expected " +
                dll_type_label(ctx, code) + ", actual " +
                dll_type_label(ctx, actual.value()) + ")");
        }
        // B98：结构数组元素 `arr[i]` 也是合法左值；emit_struct_address 的
        // Index 分支（D25/W20c2c）已按“元素槽内 4B 块指针”发射，与 ECL
        // 的 `push [元素槽]` 一致。元素类型已在上面按声明结构校验过，
        // 非结构元素/索引越界仍走类型或数组诊断，不放宽到 CallExpr。
        if (expr->kind != ast::ExprKind::RefExpr &&
            expr->kind != ast::ExprKind::Member &&
            expr->kind != ast::ExprKind::Index) {
            return common::Status::failure(
                "codegen: DLL struct argument is not an lvalue");
        }
        plan.kind = DllArgPlan::Kind::Struct;
        plan.layout = layout;
        plan.push_bytes = 4;
        auto wire_end = flatten_dll_struct(ctx, *layout, 0, 0,
                                           plan.wire_fields, 0);
        if (!wire_end.ok()) return wire_end.status();
        plan.wire_size = wire_end.value();
        return {};
    }

    // 内建 `对象` / 类实例实参：ECL 一律压 4B 对象块指针，值参/`参考` 相同，
    // 不做深拷贝（tmp/b144/probe_ecl.dis 0x4012c1/0x40130a：对象块指针；
    // tmp/b144/probe2_ecl.dis 0x401103：类对象块指针 +0 为 vtable）。对象
    // 与类实参不能走下面的标量 `参考` 取槽地址路径，因此单独成 Kind::Object。
    const bool declared_object = (code & ~0x20000000u) == kDtComObject;
    const ClassLayout* declared_class =
        declared_object
            ? nullptr
            : ctx.data_layout.find_class(code & ~0x20000000u);
    if (declared_object || declared_class != nullptr) {
        auto inferred = infer_expr(ctx, id, 0);
        if (!inferred.ok()) return inferred.status();
        const ValueType actual = inferred.value();
        bool accepted = false;
        if (declared_object) {
            accepted = actual == ValueType::Object;
        } else {
            if (!ctx.options.class_model_vtable) {
                return common::Status::failure(
                    "codegen not implemented for DLL class argument type " +
                    dll_type_label(ctx, code) +
                    " (requires class vtable model)");
            }
            auto actual_code = expression_type_code(ctx, id, 0);
            if (actual_code.ok()) {
                const ClassLayout* actual_class =
                    ctx.data_layout.find_class(actual_code.value());
                // 派生类实例可传给基类形参（对象块前缀布局兼容）。
                accepted = actual_class != nullptr &&
                           actual_class->derived_from(
                               declared_class->type_code);
            }
        }
        if (!accepted) {
            return common::Status::failure(
                "codegen: DLL object/class argument " + std::to_string(index) +
                " type mismatch (declared " + dll_type_label(ctx, code) +
                ", actual " + value_type_label(actual) + ")");
        }
        plan.kind = DllArgPlan::Kind::Object;
        plan.push_bytes = 4;
        return {};
    }

    // 批 3e：公共 DLL 声明按名复用到模块后，消费者侧参数类型可能是模块
    // 旧 TAG（client SetWaitableTimer 的 pDueTime = 0x41C61C31，消费者
    // `.e` 无对应 TypeDecl；模块自己的类型是 0x41E00001）。ECL 用模块
    // 声明布局编译。实参本身是已知结构时按实参布局走 DLL wire，不静默
    // 当整数/对象。
    if (code >= 0x00010000u) {
        auto actual_code = expression_type_code(ctx, id, 0);
        if (actual_code.ok()) {
            const StructLayout* actual_layout = ctx.data_layout.find_struct(
                actual_code.value() & ~0x20000000u);
            if (actual_layout != nullptr &&
                (expr->kind == ast::ExprKind::RefExpr ||
                 expr->kind == ast::ExprKind::Member)) {
                plan.kind = DllArgPlan::Kind::Struct;
                plan.layout = actual_layout;
                plan.push_bytes = 4;
                auto wire_end = flatten_dll_struct(
                    ctx, *actual_layout, 0, 0, plan.wire_fields, 0);
                if (!wire_end.ok()) return wire_end.status();
                plan.wire_size = wire_end.value();
                return {};
            }
        }
    }

    auto inferred = infer_expr(ctx, id, 0);
    if (!inferred.ok()) return inferred.status();
    const ValueType actual = inferred.value();

    switch (code) {
        case 0:  // 未声明类型：按 4B 整数/指针原样传递
        case 0x80000000u:
        case 0x80000001u:
        case 0x80000301u:
        case 0x80000002u:
            plan.kind = DllArgPlan::Kind::Int;
            break;
        case 0x80000101u: plan.kind = DllArgPlan::Kind::Byte; break;
        case 0x80000201u: plan.kind = DllArgPlan::Kind::Short; break;
        case 0x80000601u: plan.kind = DllArgPlan::Kind::Double; break;
        case 0x80000003u: plan.kind = DllArgPlan::Kind::Date; break;
        case 0x80000004u: plan.kind = DllArgPlan::Kind::Text; break;
        case 0x80000005u: plan.kind = DllArgPlan::Kind::Binary; break;
        case 0x80000401u:
            // 批 3d：DLL 64 位整数实参按值占 8B。ECL OBJ 实测
            // （tmp/b3d/probe-i64b.dis，SetFilePointerEx_）先 push hi 再
            // push lo，栈上内存即 {lo, hi}。
            plan.kind = DllArgPlan::Kind::Long;
            break;
        case 0x80000501u:
            // 小数型实参按 4B IEEE-754 float 压栈，不提升为 double
            // （ECL OBJ tmp/r-codegen/dllf.dis）。
            plan.kind = DllArgPlan::Kind::Float;
            break;
        case 0x80000006u:
            // 子程序指针按 4B 代码地址原样压栈（ECL 实测 CreateThread
            // 的 lpStartAddress 即 `push <方法地址>`）。
            plan.kind = DllArgPlan::Kind::Int;
            break;
        case kDtVariant:
            // T22m（docs/reference/ecl-variant-abi-probes.md §2）：DLL
            // `变体型`/`参考 变体型` 形参一律压 4B「16B COM VARIANT 块
            // 指针」，值参与 `参考` 逐指令相同，不走标量取槽地址。
            plan.kind = DllArgPlan::Kind::Variant;
            break;
        default:
            if (code >= 0x00010000u) {
                return common::Status::failure(
                    "codegen not implemented for DLL object/class argument "
                    "type " + dll_type_label(ctx, code));
            }
            return common::Status::failure(
                "codegen not implemented for DLL argument type " +
                dll_type_label(ctx, code));
    }

    const bool numeric =
        plan.kind == DllArgPlan::Kind::Int ||
        plan.kind == DllArgPlan::Kind::Byte ||
        plan.kind == DllArgPlan::Kind::Short ||
        plan.kind == DllArgPlan::Kind::Double ||
        plan.kind == DllArgPlan::Kind::Date ||
        plan.kind == DllArgPlan::Kind::Long ||
        plan.kind == DllArgPlan::Kind::Float;
    if (numeric) {
        // 声明为通用型（0x80000000）的 DLL 形参接受任意 4B 值：模块 .ec
        // 用它接收文本指针（如 Win32 字符串参数）。非 ALL 的数值形参仍
        // 拒绝文本/字节集/结构，避免把指针静默当整数。
        if (code != kDtAll &&
            (actual == ValueType::Text || actual == ValueType::Binary ||
             actual == ValueType::Struct ||
             actual == ValueType::Variant)) {
            return common::Status::failure(
                "codegen: DLL numeric argument " + std::to_string(index) +
                " cannot accept " + dll_type_label(ctx, code) + " (actual " +
                value_type_label(actual) + ")");
        }
    } else if (plan.kind == DllArgPlan::Kind::Text) {
        if (actual != ValueType::Text) {
            return common::Status::failure(
                "codegen: DLL text argument " + std::to_string(index) +
                " requires a text value");
        }
    } else if (plan.kind == DllArgPlan::Kind::Variant) {
        // 变体型实参必须是变体型左值：emit_expr 对变体型变量/成员/元素
        // 取 4B 块指针。其它类型（整数/文本等）在此报错，避免把普通值
        // 当块指针压栈静默错编。
        if (actual != ValueType::Variant) {
            return common::Status::failure(
                "codegen: DLL variant argument " + std::to_string(index) +
                " requires a variant value (inferred " +
                value_type_label(actual) + ")");
        }
    } else if (plan.kind == DllArgPlan::Kind::Binary) {
        // ECL 实测（tmp/b3b2/probe-dll）：字节集形参接受纯数值数组字面量
        // `{}` / `{65,66,0}`（`{}` 是空字节集块）以及 `选择` 两分支同类
        // 字面量。ECL 按字节集静态块的数据指针传入。
        if (actual != ValueType::Binary &&
            !is_byteset_context_value(ctx, id)) {
            return common::Status::failure(
                "codegen: DLL byteset argument " + std::to_string(index) +
                " requires a byteset value (inferred " +
                std::string(value_type_label(actual)) + ", value kind " +
                ast::expr_kind_name(expr->kind) + ")");
        }
    }

    // 标量 `参考`：文本/字节集/结构/数组与不加参考相同。
    if (is_reference && numeric) {
        // 批 3e：ECL 允许 DLL 参考实参传非左值（模块 .ec 窗口_激活 传
        // 字面量 0）。ECL OBJ 实测（tmp/b3e/eclprobe.dis）：帧内 4B 临时
        // 槽写入右值，DLL 收槽地址；被调方写回只改临时槽。
        if (ast::value_cat(ctx.program, id) != ast::ValueCat::LValue) {
            plan.temp_ref = true;
        } else if (auto status = validate_dll_lvalue(ctx, id); !status.ok()) {
            return status;
        }
        plan.kind = DllArgPlan::Kind::ScalarRef;
    }
    plan.push_bytes =
        (plan.kind == DllArgPlan::Kind::Double ||
         plan.kind == DllArgPlan::Kind::Date ||
         plan.kind == DllArgPlan::Kind::Long)
            ? 8u
            : 4u;
    return {};
}

// 批 3e：沿嵌套结构 4B 指针槽链把叶子块基址载入 target；初始基址是
// ebx（顶层内部结构块）。链上任何一层为空（未构造的嵌套成员）跳到 skip。
void emit_dll_source_chain(Context& ctx, const DllWireField& field,
                           Reg target, LabelId skip) {
    X86Emitter& e = ctx.emitter;
    for (std::size_t i = 0; i < field.src_chain.size(); ++i) {
        const Reg base = i == 0 ? Reg::ebx : target;
        e.mov_r32_mem(
            target, mem(base, static_cast<std::int32_t>(field.src_chain[i])));
        e.test_r32_r32(target, target);
        e.jcc_label(Condition::e, skip);
    }
}

// R15-1：递归 pack。ebx = 当前内部块，edi = 当前元素线格式起点；
// 保留 ebx/edi/esi（可用 eax/ecx/edx）。字段 wire_offset 相对 edi。
void emit_dll_pack_fields(Context& ctx,
                          const std::vector<DllWireField>& fields) {
    X86Emitter& e = ctx.emitter;
    const auto dst = [&](std::uint32_t offset) {
        return mem(Reg::edi, static_cast<std::int32_t>(offset));
    };
    for (const DllWireField& field : fields) {
        const bool indirect = !field.src_chain.empty();
        const LabelId skip = e.create_label();
        bool saved_base = false;
        if (indirect) {
            emit_dll_source_chain(ctx, field, Reg::edx, skip);
            e.push_r32(Reg::ebx);
            e.mov_r32_r32(Reg::ebx, Reg::edx);
            saved_base = true;
        }
        const auto src = [&](std::uint32_t offset) {
            return mem(Reg::ebx, static_cast<std::int32_t>(offset));
        };
        auto finish_field = [&]() {
            if (saved_base) e.pop_r32(Reg::ebx);
            e.bind_label(skip);
        };
        if (field.kind == DllWireKind::ByteArray ||
            field.kind == DllWireKind::ShortArray ||
            field.kind == DllWireKind::DwordArray ||
            field.kind == DllWireKind::QwordArray) {
            e.mov_r32_mem(Reg::ecx, src(field.src_offset));
            const LabelId empty = e.create_label();
            e.test_r32_r32(Reg::ecx, Reg::ecx);
            e.jcc_label(Condition::e, empty);
            std::uint32_t width = 4;
            switch (field.kind) {
                case DllWireKind::ByteArray: width = 1; break;
                case DllWireKind::ShortArray: width = 2; break;
                case DllWireKind::DwordArray: width = 4; break;
                default: width = 8; break;
            }
            for (std::uint32_t i = 0; i < field.element_count; ++i) {
                const std::uint32_t element_offset =
                    field.array_data_offset + i * width;
                const std::uint32_t out_offset = field.wire_offset + i * width;
                if (width == 1) {
                    e.movzx_r32_m8(Reg::eax, mem(Reg::ecx, element_offset));
                    e.mov_m8_r8(dst(out_offset), Reg8::al);
                } else if (width == 2) {
                    e.movzx_r32_m16(Reg::eax, mem(Reg::ecx, element_offset));
                    e.mov_m16_r16(dst(out_offset), Reg16::ax);
                } else if (width == 4) {
                    e.mov_r32_mem(Reg::eax, mem(Reg::ecx, element_offset));
                    e.mov_mem_r32(dst(out_offset), Reg::eax);
                } else {
                    e.mov_r32_mem(Reg::eax, mem(Reg::ecx, element_offset));
                    e.mov_mem_r32(dst(out_offset), Reg::eax);
                    e.mov_r32_mem(
                        Reg::eax, mem(Reg::ecx, element_offset + 4));
                    e.mov_mem_r32(dst(out_offset + 4), Reg::eax);
                }
            }
            e.bind_label(empty);
            finish_field();
            continue;
        }
        if (field.kind == DllWireKind::TextArray ||
            field.kind == DllWireKind::BinaryArray) {
            // 文本成员数组：线格式内联 count×4B 内部 char*；字节集成员
            // 数组：内联 count×(块?块+8:0)。数组块为空时留空（未定义）。
            e.mov_r32_mem(Reg::ecx, src(field.src_offset));
            const LabelId empty = e.create_label();
            e.test_r32_r32(Reg::ecx, Reg::ecx);
            e.jcc_label(Condition::e, empty);
            if (field.kind == DllWireKind::TextArray) {
                for (std::uint32_t i = 0; i < field.element_count; ++i) {
                    e.mov_r32_mem(
                        Reg::eax,
                        mem(Reg::ecx, static_cast<std::int32_t>(
                                         field.array_data_offset + i * 4)));
                    e.mov_mem_r32(dst(field.wire_offset + i * 4), Reg::eax);
                }
            } else {
                for (std::uint32_t i = 0; i < field.element_count; ++i) {
                    e.mov_r32_mem(
                        Reg::eax,
                        mem(Reg::ecx, static_cast<std::int32_t>(
                                         field.array_data_offset + i * 4)));
                    const LabelId zero = e.create_label();
                    const LabelId done = e.create_label();
                    e.test_r32_r32(Reg::eax, Reg::eax);
                    e.jcc_label(Condition::e, zero);
                    e.add_r32_imm32(Reg::eax, kBinHeaderSize);
                    e.jmp_label(done);
                    e.bind_label(zero);
                    e.xor_r32_r32(Reg::eax, Reg::eax);
                    e.bind_label(done);
                    e.mov_mem_r32(dst(field.wire_offset + i * 4), Reg::eax);
                }
            }
            e.bind_label(empty);
            finish_field();
            continue;
        }
        if (field.kind == DllWireKind::StructArray ||
            field.kind == DllWireKind::ClassArray) {
            // 结构/类成员数组：每元素 4B 块指针 → 递归内联元素 wire。
            e.mov_r32_mem(Reg::ecx, src(field.src_offset));
            const LabelId empty = e.create_label();
            e.test_r32_r32(Reg::ecx, Reg::ecx);
            e.jcc_label(Condition::e, empty);
            for (std::uint32_t i = 0; i < field.element_count; ++i) {
                // 每轮重新取数组块（递归会改写 ecx/edx）。
                e.mov_r32_mem(
                    Reg::eax,
                    mem(Reg::ecx, static_cast<std::int32_t>(
                                     field.array_data_offset + i * 4)));
                const LabelId null_child = e.create_label();
                e.test_r32_r32(Reg::eax, Reg::eax);
                e.jcc_label(Condition::e, null_child);
                e.push_r32(Reg::ebx);
                e.push_r32(Reg::edi);
                e.mov_r32_r32(Reg::ebx, Reg::eax);
                e.add_r32_imm32(
                    Reg::edi, field.wire_offset + i * field.element_wire_size);
                emit_dll_pack_fields(ctx, field.element_fields);
                e.pop_r32(Reg::edi);
                e.pop_r32(Reg::ebx);
                e.bind_label(null_child);
                e.mov_r32_mem(Reg::ecx, src(field.src_offset));
            }
            e.bind_label(empty);
            finish_field();
            continue;
        }
        switch (field.kind) {
            case DllWireKind::Byte:
                e.movzx_r32_m8(Reg::eax, src(field.src_offset));
                e.mov_m8_r8(dst(field.wire_offset), Reg8::al);
                break;
            case DllWireKind::Short:
                e.movzx_r32_m16(Reg::eax, src(field.src_offset));
                e.mov_m16_r16(dst(field.wire_offset), Reg16::ax);
                break;
            case DllWireKind::Dword:
            case DllWireKind::Text:
                e.mov_r32_mem(Reg::eax, src(field.src_offset));
                e.mov_mem_r32(dst(field.wire_offset), Reg::eax);
                break;
            case DllWireKind::Qword:
                e.mov_r32_mem(Reg::eax, src(field.src_offset));
                e.mov_mem_r32(dst(field.wire_offset), Reg::eax);
                e.mov_r32_mem(Reg::eax, src(field.src_offset + 4));
                e.mov_mem_r32(dst(field.wire_offset + 4), Reg::eax);
                break;
            case DllWireKind::Binary: {
                const LabelId zero = e.create_label();
                const LabelId done = e.create_label();
                e.mov_r32_mem(Reg::eax, src(field.src_offset));
                e.test_r32_r32(Reg::eax, Reg::eax);
                e.jcc_label(Condition::e, zero);
                e.add_r32_imm32(Reg::eax, kBinHeaderSize);
                e.jmp_label(done);
                e.bind_label(zero);
                e.xor_r32_r32(Reg::eax, Reg::eax);
                e.bind_label(done);
                e.mov_mem_r32(dst(field.wire_offset), Reg::eax);
                break;
            }
            default:
                break;
        }
        finish_field();
    }
}

// 内部结构块（ebx）→ 栈临时区（esp + wire 偏移）。
void emit_dll_pack(Context& ctx, const std::vector<DllWireField>& fields,
                   std::uint32_t wire_base, std::uint32_t pushed) {
    ctx.emitter.lea_r32_mem(
        Reg::edi,
        mem(Reg::esp, static_cast<std::int32_t>(pushed + wire_base)));
    emit_dll_pack_fields(ctx, fields);
}

// R14-3：ECL 文本字段写回 helper（dll-array-writeback-evidence.md §2.3）。
// dst / wire 的基址必须是调用后仍有效的寄存器（ebx/edi；_krnl_MFree、
// _krnl_MMalloc 与 textcopy helper 都保留 callee-saved 寄存器）。
void emit_dll_text_assign(Context& ctx, const Mem& dst, const Mem& wire) {
    X86Emitter& e = ctx.emitter;
    const LabelId done = e.create_label();
    const LabelId store_null = e.create_label();
    e.mov_r32_mem(Reg::eax, wire);  // new
    e.mov_r32_mem(Reg::ecx, dst);   // old
    e.cmp_r32_r32(Reg::eax, Reg::ecx);
    e.jcc_label(Condition::e, done);  // 指针相同：不释放、不复制
    e.push_r32(Reg::eax);             // 保存 new（MFree 破坏 caller-saved）
    e.push_r32(Reg::ecx);             // old
    emit_heap_call(ctx, "_krnl_MFree");
    e.add_r32_imm32(Reg::esp, 4);
    e.pop_r32(Reg::eax);  // new
    e.test_r32_r32(Reg::eax, Reg::eax);
    e.jcc_label(Condition::e, store_null);  // NULL → 槽写 0
    e.movzx_r32_m8(Reg::edx, mem(Reg::eax));
    e.test_r32_r32(Reg::edx, Reg::edx);
    e.jcc_label(Condition::e, store_null);  // 非 NULL 空串 → 槽写 0
    emit_text_deep_copy_eax(ctx);  // MMalloc(strlen+1) + 复制
    e.mov_mem_r32(dst, Reg::eax);
    e.jmp_label(done);
    e.bind_label(store_null);
    e.mov_mem_imm32(dst, 0);
    e.bind_label(done);
}

// R15-1：递归写回。ebx = 当前内部块，edi = 当前元素线格式起点；
// 保留 ebx/edi/esi（可用 eax/ecx/edx）。语义严格按
// dll-nested-array-evidence §6.1.5：标量/文本/结构/类字段递归写回，
// 标量成员数组复制（MOtherHelp(2) COW + clamp），文本/字节集成员数组跳过。
void emit_dll_writeback_fields(Context& ctx,
                               const std::vector<DllWireField>& fields) {
    X86Emitter& e = ctx.emitter;
    // 成员数组在构造期固定维数；array_data_offset = 4 + 4*nDims。
    const auto emit_runtime_count = [&](std::uint32_t array_data_offset,
                                        std::uint32_t declared) {
        std::uint32_t dims = 0;
        if (array_data_offset >= 4 &&
            (array_data_offset - 4) % 4 == 0) {
            dims = (array_data_offset - 4) / 4;
        }
        if (dims == 0) {
            e.xor_r32_r32(Reg::eax, Reg::eax);
            return;
        }
        e.mov_r32_imm32(Reg::eax, 1);
        for (std::uint32_t d = 0; d < dims; ++d) {
            e.imul_r32_mem(
                Reg::eax,
                mem(Reg::edx,
                    static_cast<std::int32_t>(4 + 4 * d)));
        }
        const LabelId clamp_ok = e.create_label();
        e.cmp_r32_imm32(Reg::eax, declared);
        e.jcc_label(Condition::be, clamp_ok);
        e.mov_r32_imm32(Reg::eax, declared);
        e.bind_label(clamp_ok);
    };
    for (const DllWireField& field : fields) {
        const bool indirect = !field.src_chain.empty();
        const LabelId skip = e.create_label();
        bool saved_base = false;
        if (indirect) {
            emit_dll_source_chain(ctx, field, Reg::edx, skip);
            e.push_r32(Reg::ebx);
            e.mov_r32_r32(Reg::ebx, Reg::edx);
            saved_base = true;
        }
        const auto slot = [&](std::uint32_t offset) {
            return mem(Reg::ebx, static_cast<std::int32_t>(offset));
        };
        const auto wire = [&](std::uint32_t offset) {
            return mem(Reg::edi, static_cast<std::int32_t>(offset));
        };
        auto finish_field = [&]() {
            if (saved_base) e.pop_r32(Reg::ebx);
            e.bind_label(skip);
        };
        if (field.kind == DllWireKind::ByteArray ||
            field.kind == DllWireKind::ShortArray ||
            field.kind == DllWireKind::DwordArray ||
            field.kind == DllWireKind::QwordArray) {
            std::uint32_t width = 4;
            switch (field.kind) {
                case DllWireKind::ByteArray: width = 1; break;
                case DllWireKind::ShortArray: width = 2; break;
                case DllWireKind::DwordArray: width = 4; break;
                default: width = 8; break;
            }
            e.mov_r32_mem(Reg::edx, slot(field.src_offset));
            e.test_r32_r32(Reg::edx, Reg::edx);
            e.jcc_label(Condition::e, skip);
            // MOtherHelp(2, width, &slot, &wire)：const 块 COW 克隆守卫。
            e.lea_r32_mem(Reg::eax, wire(field.wire_offset));
            e.push_r32(Reg::eax);
            e.lea_r32_mem(Reg::eax, slot(field.src_offset));
            e.push_r32(Reg::eax);
            e.push_imm32(width);
            e.mov_r32_imm32(Reg::eax, 2);
            emit_extern_call(ctx, "_krnl_MOtherHelp");
            e.add_r32_imm32(Reg::esp, 12);
            e.mov_r32_mem(Reg::edx, slot(field.src_offset));
            e.test_r32_r32(Reg::edx, Reg::edx);
            e.jcc_label(Condition::e, skip);
            emit_runtime_count(field.array_data_offset,
                               field.element_count);
            e.mov_r32_r32(Reg::ecx, Reg::eax);  // count
            e.lea_r32_mem(Reg::edx,
                          mem(Reg::edx, static_cast<std::int32_t>(
                                           field.array_data_offset)));
            e.push_r32(Reg::edi);
            e.add_r32_imm32(Reg::edi, field.wire_offset);
            const LabelId copy_loop = e.create_label();
            const LabelId copy_done = e.create_label();
            e.bind_label(copy_loop);
            e.test_r32_r32(Reg::ecx, Reg::ecx);
            e.jcc_label(Condition::e, copy_done);
            if (width == 1) {
                e.movzx_r32_m8(Reg::eax, mem(Reg::edi));
                e.mov_m8_r8(mem(Reg::edx), Reg8::al);
                e.inc_r32(Reg::edi);
                e.inc_r32(Reg::edx);
            } else if (width == 2) {
                e.movzx_r32_m16(Reg::eax, mem(Reg::edi));
                e.mov_m16_r16(mem(Reg::edx), Reg16::ax);
                e.add_r32_imm32(Reg::edi, 2);
                e.add_r32_imm32(Reg::edx, 2);
            } else if (width == 4) {
                e.mov_r32_mem(Reg::eax, mem(Reg::edi));
                e.mov_mem_r32(mem(Reg::edx), Reg::eax);
                e.add_r32_imm32(Reg::edi, 4);
                e.add_r32_imm32(Reg::edx, 4);
            } else {
                e.mov_r32_mem(Reg::eax, mem(Reg::edi));
                e.mov_mem_r32(mem(Reg::edx), Reg::eax);
                e.mov_r32_mem(Reg::eax, mem(Reg::edi, 4));
                e.mov_mem_r32(mem(Reg::edx, 4), Reg::eax);
                e.add_r32_imm32(Reg::edi, 8);
                e.add_r32_imm32(Reg::edx, 8);
            }
            e.dec_r32(Reg::ecx);
            e.jmp_label(copy_loop);
            e.bind_label(copy_done);
            e.pop_r32(Reg::edi);
            finish_field();
            continue;
        }
        if (field.kind == DllWireKind::StructArray ||
            field.kind == DllWireKind::ClassArray) {
            e.mov_r32_mem(Reg::edx, slot(field.src_offset));
            e.test_r32_r32(Reg::edx, Reg::edx);
            e.jcc_label(Condition::e, skip);
            emit_runtime_count(field.array_data_offset,
                               field.element_count);
            // 栈：[saved edi][count][data]。递归保留 edi；动态值全部进栈。
            e.lea_r32_mem(Reg::edx,
                          mem(Reg::edx, static_cast<std::int32_t>(
                                           field.array_data_offset)));
            e.push_r32(Reg::edx);  // data
            e.push_r32(Reg::eax);  // count
            e.push_r32(Reg::edi);  // saved wire base
            e.add_r32_imm32(Reg::edi, field.wire_offset);
            const LabelId elem_loop = e.create_label();
            const LabelId null_child = e.create_label();
            const LabelId elem_done = e.create_label();
            e.bind_label(elem_loop);
            e.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));  // count
            e.test_r32_r32(Reg::eax, Reg::eax);
            e.jcc_label(Condition::e, elem_done);
            e.sub_mem_imm32(mem(Reg::esp, 4), 1);
            e.mov_r32_mem(Reg::edx, mem(Reg::esp, 8));  // data
            e.mov_r32_mem(Reg::eax, mem(Reg::edx));     // child
            e.add_mem_imm32(mem(Reg::esp, 8), 4);
            e.test_r32_r32(Reg::eax, Reg::eax);
            e.jcc_label(Condition::e, null_child);
            e.push_r32(Reg::ebx);
            e.mov_r32_r32(Reg::ebx, Reg::eax);
            emit_dll_writeback_fields(ctx, field.element_fields);
            e.pop_r32(Reg::ebx);
            e.bind_label(null_child);
            e.add_r32_imm32(Reg::edi, field.element_wire_size);
            e.jmp_label(elem_loop);
            e.bind_label(elem_done);
            e.pop_r32(Reg::edi);
            e.add_r32_imm32(Reg::esp, 8);
            finish_field();
            continue;
        }
        if (field.kind == DllWireKind::TextArray ||
            field.kind == DllWireKind::BinaryArray) {
            // ECL 实测：文本/字节集成员数组写回完全跳过。
            finish_field();
            continue;
        }
        switch (field.kind) {
            case DllWireKind::Byte:
                e.movzx_r32_m8(Reg::eax, wire(field.wire_offset));
                e.mov_mem_r32(slot(field.src_offset), Reg::eax);
                break;
            case DllWireKind::Short:
                e.movzx_r32_m16(Reg::eax, wire(field.wire_offset));
                e.mov_mem_r32(slot(field.src_offset), Reg::eax);
                break;
            case DllWireKind::Dword:
                e.mov_r32_mem(Reg::eax, wire(field.wire_offset));
                e.mov_mem_r32(slot(field.src_offset), Reg::eax);
                break;
            case DllWireKind::Text:
                // ECL 文本赋值：新旧相同跳过；否则释放旧串 + 深拷贝。
                emit_dll_text_assign(ctx, slot(field.src_offset),
                                     wire(field.wire_offset));
                break;
            case DllWireKind::Qword:
                e.mov_r32_mem(Reg::eax, wire(field.wire_offset));
                e.mov_mem_r32(slot(field.src_offset), Reg::eax);
                e.mov_r32_mem(Reg::eax, wire(field.wire_offset + 4));
                e.mov_mem_r32(slot(field.src_offset + 4), Reg::eax);
                break;
            case DllWireKind::Binary:
                // ECL：字节集字段不写回（不释放旧块、不复制新块）。
                break;
            default:
                break;
        }
        finish_field();
    }
}

// R14-3：调用后逐元素、按声明字段顺序写回结构/类元素数组。写回后临时块
// 由调用方 MFree。esp = 调用后临时区首；scratch(0)=数据区指针、
// scratch(4)=count。
void emit_dll_array_writeback(Context& ctx, const DllArgPlan& plan,
                              std::uint32_t pack_bytes) {
    X86Emitter& e = ctx.emitter;
    const auto scratch = [&](std::uint32_t extra) {
        return mem(Reg::esp,
                   static_cast<std::int32_t>(plan.array_scratch_offset + extra));
    };
    const Mem owned_mem = mem(
        Reg::esp, static_cast<std::int32_t>(pack_bytes + plan.owned_slot * 4));
    const LabelId done = e.create_label();
    const LabelId loop = e.create_label();
    const LabelId skip = e.create_label();
    e.mov_r32_mem(Reg::ecx, scratch(4));  // count
    e.test_r32_r32(Reg::ecx, Reg::ecx);
    e.jcc_label(Condition::e, done);
    e.mov_r32_mem(Reg::esi, scratch(0));  // 数据区
    e.mov_r32_mem(Reg::edi, owned_mem);   // 线格式块
    e.bind_label(loop);
    e.dec_mem(scratch(4));  // 循环计数放内存：helper 调用会破坏 eax/ecx/edx
    e.mov_r32_mem(Reg::ebx, mem(Reg::esi));  // 元素块
    e.test_r32_r32(Reg::ebx, Reg::ebx);
    e.jcc_label(Condition::e, skip);  // 防御：NULL 元素（ECL 会解引用崩溃）
    emit_dll_writeback_fields(ctx, plan.array_element_fields);
    e.bind_label(skip);
    e.add_r32_imm32(Reg::esi, 4);
    e.add_r32_imm32(Reg::edi, plan.array_element_wire_size);
    e.cmp_mem_imm32(scratch(4), 0);
    e.jcc_label(Condition::ne, loop);
    e.bind_label(done);
}

// 栈临时区（esp + wire）→ 内部结构块（ebx）。
void emit_dll_unpack(Context& ctx, const std::vector<DllWireField>& fields,
                     std::uint32_t wire_base, std::uint32_t saved) {
    ctx.emitter.lea_r32_mem(
        Reg::edi,
        mem(Reg::esp, static_cast<std::int32_t>(saved + wire_base)));
    emit_dll_writeback_fields(ctx, fields);
}

// 解析数组字面量元素的有效字面量类别：普通字面量直接取 lit_kind；`#常量`
// 元素（.e 的 Literal/Const 或 txt 的 RefExpr/Constant）取常量声明的
// kind——ECL 实测数组字面量元素按常量值的类型参与类型检查。无法解析（非
// 字面量/非常量引用）返回 false，调用方按不兼容处理。
bool array_literal_element_kind(Context& ctx, const ast::Expr& element,
                                ast::LitKind& kind) {
    const ast::Ref* ref = ast::ref_at(ctx.program, element.ref);
    const ast::LitKind literal_kind =
        static_cast<ast::LitKind>(element.lit_kind);
    const bool constant_ref =
        (element.kind == ast::ExprKind::Literal &&
         literal_kind == ast::LitKind::Const) ||
        (element.kind == ast::ExprKind::RefExpr && ref != nullptr &&
         ref->kind == ast::RefKind::Constant);
    if (constant_ref) {
        const ast::ConstDecl* decl =
            ref != nullptr ? find_const_decl(ctx.program, ref->tag) : nullptr;
        if (decl == nullptr) return false;
        kind = decl->kind;
        return true;
    }
    if (element.kind != ast::ExprKind::Literal) return false;
    kind = literal_kind;
    return true;
}

// W20c3b：数组字面量能否按形参元素类型发射。
//   Text   只接受文本字面量/文本常量元素；
//   Bool   只接受逻辑字面量/逻辑常量元素（ECL 实测逻辑型数组与数值型数组
//          互不转换：`{真}` 传给整数型数组报 10044）；
//   Binary 只接受内层 `{…}` 字节集字面量（元素均为数值/逻辑字面量）；
//   其余（数值型）接受数值/日期字面量与常量（Double 向 Int/Bool 截断）。
// `#常量` 元素按常量声明的 kind 参与判断（ECL 实测：数组字面量元素取常量
// 值的类型，见 docs/reference/array-element-type-abi.md）。
// 返回 false 表示元素确实不兼容，由调用方报明确的 element type mismatch。
common::Result<bool> array_literal_matches(Context& ctx,
                                           const ast::Expr& expr,
                                           ValueType target) {
    if (expr.kids.begin + expr.kids.count >
        ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: array literal element index out of range");
    }
    for (std::uint32_t i = 0; i < expr.kids.count; ++i) {
        const ast::Expr* element = ast::expr_at(
            ctx.program,
            ctx.program.arena.expr_children[expr.kids.begin + i]);
        if (element == nullptr) {
            return common::Status::failure(
                "codegen: array literal element is missing");
        }
        if (target == ValueType::Binary) {
            if (element->kind != ast::ExprKind::Array) return false;
            if (element->kids.begin + element->kids.count >
                ctx.program.arena.expr_children.size()) {
                return common::Status::failure(
                    "codegen: array literal element index out of range");
            }
            for (std::uint32_t j = 0; j < element->kids.count; ++j) {
                const ast::Expr* inner = ast::expr_at(
                    ctx.program, ctx.program.arena.expr_children[
                                     element->kids.begin + j]);
                if (inner == nullptr ||
                    inner->kind != ast::ExprKind::Literal) {
                    return false;
                }
                const auto kind =
                    static_cast<ast::LitKind>(inner->lit_kind);
                if (kind != ast::LitKind::Int &&
                    kind != ast::LitKind::Bool &&
                    kind != ast::LitKind::Double) {
                    return false;
                }
            }
            continue;
        }
        ast::LitKind kind = ast::LitKind::Empty;
        if (!array_literal_element_kind(ctx, *element, kind)) return false;
        if (target == ValueType::Text) {
            if (kind == ast::LitKind::Text || kind == ast::LitKind::Empty) {
                continue;
            }
            return false;
        }
        if (target == ValueType::Bool) {
            if (kind == ast::LitKind::Bool) continue;
            return false;
        }
        // 数值型形参（字节/短整数/整数/长整数/小数/双精度/日期）：接受数值
        // 或日期元素；逻辑型/文本型数组不能转换到数值型数组（ECL 10044）。
        if (kind == ast::LitKind::Int || kind == ast::LitKind::Double ||
            kind == ast::LitKind::Date) {
            continue;
        }
        return false;
    }
    return true;
}

// Text/Binary 元素数组的块大小：[nDims][dim0][元素指针…]，元素 4B。
std::uint32_t array_literal_pointer_block_size(const ast::Expr& expr) {
    return align4(8u + expr.kids.count * 4u);
}

// 在调用方栈帧内构造“元素为 4B 指针”的数组字面量块：
// 文本元素指向静态文本常量，字节集元素指向静态字节集常量块。
// 块随本次调用的实参帧一起由 callBytes 清理。
common::Status emit_array_literal_pointer_block(
    Context& ctx, const ast::Expr& expr, ValueType element_type,
    std::uint32_t block_bytes) {
    if (expr.kids.begin + expr.kids.count >
        ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: array literal element index out of range");
    }
    ctx.emitter.sub_r32_imm32(Reg::esp, block_bytes);
    ctx.emitter.mov_mem_imm32(mem(Reg::esp), 1);  // nDims
    ctx.emitter.mov_mem_imm32(mem(Reg::esp, 4), expr.kids.count);  // dim0
    for (std::uint32_t i = 0; i < expr.kids.count; ++i) {
        const ast::Expr* element = ast::expr_at(
            ctx.program,
            ctx.program.arena.expr_children[expr.kids.begin + i]);
        if (element == nullptr) {
            return common::Status::failure(
                "codegen: array literal element is missing");
        }
        if (element_type == ValueType::Text) {
            if (auto status = emit_text_element_pointer(ctx, *element);
                !status.ok()) {
                return status;
            }
        } else {
            if (auto status = emit_byteset_literal(ctx, *element);
                !status.ok()) {
                return status;
            }
        }
        ctx.emitter.mov_mem_r32(
            mem(Reg::esp, static_cast<std::int32_t>(8u + i * 4u)),
            Reg::eax);
    }
    ctx.emitter.mov_r32_r32(Reg::eax, Reg::esp);
    return {};
}

// R26-C5：与 emit_array_literal_pointer_block 相同，但块写在调用方
// “形参声明帧之上”的预留区内（[esp+offset]），不再 `sub esp`。字面量实参
// 的块若内插在声明帧里，会把后续形参的 [ebp+disp] 挤偏 4B/块字节
// （docs/reference/b26-all-array-param.md §3.5）。
common::Status emit_array_literal_pointer_block_at(
    Context& ctx, const ast::Expr& expr, ValueType element_type,
    std::uint32_t block_bytes, std::int32_t offset) {
    if (expr.kids.begin + expr.kids.count >
        ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: array literal element index out of range");
    }
    (void)block_bytes;  // 预留区大小由预扫描统计，这里只按静态偏移写。
    ctx.emitter.mov_mem_imm32(
        mem(Reg::esp, offset), 1);  // nDims
    ctx.emitter.mov_mem_imm32(
        mem(Reg::esp, offset + 4), expr.kids.count);  // dim0
    for (std::uint32_t i = 0; i < expr.kids.count; ++i) {
        const ast::Expr* element = ast::expr_at(
            ctx.program,
            ctx.program.arena.expr_children[expr.kids.begin + i]);
        if (element == nullptr) {
            return common::Status::failure(
                "codegen: array literal element is missing");
        }
        if (element_type == ValueType::Text) {
            if (auto status = emit_text_element_pointer(ctx, *element);
                !status.ok()) {
                return status;
            }
        } else {
            if (auto status = emit_byteset_literal(ctx, *element);
                !status.ok()) {
                return status;
            }
        }
        ctx.emitter.mov_mem_r32(
            mem(Reg::esp,
                offset + static_cast<std::int32_t>(8u + i * 4u)),
            Reg::eax);
    }
    ctx.emitter.lea_r32_mem(Reg::eax, mem(Reg::esp, offset));
    return {};
}

// W20c1b：把 eax 中的结构块指针放进新的 4B 临时栈槽，再把槽地址压栈作为
// 结构实参（ECL ABI：实参是“槽地址”，槽内是块指针）。实参 4B 已由参数帧
// 统计计入；此处只额外累计临时槽 4B。
void emit_push_struct_temp_slot(Context& ctx, std::uint32_t& call_bytes) {
    ctx.emitter.sub_r32_imm32(Reg::esp, 4);
    ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);
    ctx.emitter.mov_r32_r32(Reg::eax, Reg::esp);
    ctx.emitter.push_r32(Reg::eax);
    call_bytes += 4;
}

// 把 eax 中的块指针放进“形参声明帧之上”的 4B 临时栈槽，再把槽地址压栈
// 作为数组实参。实参本身 8B（槽地址 + 所有权标志地址）已由调用前的参数帧
// 统计计入；临时槽不占声明帧，只在预扫描预留的 array extra 区里按静态偏移
// 写入。隐藏实参传 0（临时实参没有调用方所有权标志）。
// R26-C5：先前实现在此 `sub esp,4` 内插临时槽，导致索引更大的形参
// （[ebp+disp] 固定的后续形参）整体错位 4B —— docs/reference/
// b26-all-array-param.md §3.5 / p_lit_mix 探针。
void emit_push_array_temp_slot(Context& ctx, bool have_block,
                               std::int32_t offset, bool optional,
                               bool provided) {
    ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::esp, offset));
    if (have_block) {
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    } else {
        // 省略/显式空的可空数组实参：ECL/EPK 被调方按非空空数组块编译
        // （取数组成员数直接解引用块头），传 NULL 会 0xC0000005。
        // 写 econst 空头 {nDims=1, dim[0]=0}，与 ECL 一致。
        emit_empty_array_constant(ctx, Reg::eax);
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    }
    // 可空数组的存在标志位于形参帧内、临时槽之下：callee 的
    // [ebp+slot+8] 读取该值；临时槽在更高地址侧（不计入声明帧）。
    if (optional) ctx.emitter.push_imm32(provided ? 1u : 0u);
    ctx.emitter.push_imm32(0);   // 隐藏 owner（已计入帧）
    ctx.emitter.push_r32(Reg::edx);  // 槽地址（已计入帧）
}

bool linkimage_array_temp_extra_enabled() {
    static const bool enabled = [] {
        const char* raw = std::getenv("ECXX_LINKIMAGE_ARRAY_TEMP_EXTRA");
        return raw == nullptr || raw[0] == '\0' ||
               std::strcmp(raw, "0") != 0;
    }();
    return enabled;
}

bool linkimage_array_temp_free_enabled() {
    static const bool enabled = [] {
        const char* raw = std::getenv("ECXX_LINKIMAGE_ARRAY_TEMP_FREE");
        return raw == nullptr || raw[0] == '\0' ||
               std::strcmp(raw, "0") != 0;
    }();
    return enabled;
}

bool coff_temp_spill_enabled() {
    static const bool enabled = [] {
        const char* raw = std::getenv("ECXX_COFF_TEMP_SPILL");
        return raw == nullptr || raw[0] == '\0' ||
               std::strcmp(raw, "0") != 0;
    }();
    return enabled;
}

bool linkimage_temp_spill_enabled() {
    static const bool enabled = [] {
        const char* raw = std::getenv("ECXX_LINKIMAGE_TEMP_SPILL");
        return raw == nullptr || raw[0] == '\0' ||
               std::strcmp(raw, "0") != 0;
    }();
    return enabled;
}

// G2：ECL 外部数组 ABI —— 只压 4B 数组槽地址（无所有权标志）。
// 临时块仍放在一个 4B 栈槽内；该槽不计入被调方 `ret N`，由调用方在
// 返回后清理（emit_user_call 的 remaining 补偿）。
// G3-C 旧行为：LinkImage 内部调用也用 4B 形参帧，但临时槽直接放在形参帧
// 内（低地址侧），由调用方在 ret N 之后清理。R27-C3 起默认改用下面的
// `_at` 版本（ECXX_LINKIMAGE_ARRAY_TEMP_EXTRA=0 才回退到这里）。
void emit_push_array_temp_slot_link_image(Context& ctx, bool have_block,
                                          std::uint32_t& call_bytes,
                                          bool optional, bool provided) {
    ctx.emitter.sub_r32_imm32(Reg::esp, 4);
    if (have_block) {
        ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);
    } else {
        // 省略/显式空的可空数组实参：写 econst 空数组块地址（非 NULL）。
        emit_empty_array_constant(ctx, Reg::eax);
        ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);
    }
    ctx.emitter.mov_r32_r32(Reg::edx, Reg::esp);  // 临时槽地址
    // 批 86（C86-1）：可空数组存在标志位于声明帧内、临时槽之下。
    if (optional) {
        ctx.emitter.push_imm32(provided ? 1u : 0u);
        call_bytes += 4;
    }
    ctx.emitter.push_r32(Reg::edx);               // 4B 数组槽地址
    call_bytes += 8;                              // 槽地址 + 临时槽
}

// R27-C3：与 emit_push_array_temp_slot 同款，但把“原始块指针”另存一份到
// orig 槽。调用后被调方若把槽改成新堆块（重定义/清除/加入成员），当前
// 块 != orig；调用方据此只在“确实被替换”时 help+0x20 MFree 新块。静态
// 字面量块、调用方栈内 inline 块、空槽（0）都因相等而跳过 —— 不引入
// HeapValidate（LinkImage help 向量无此项）。
void emit_push_array_temp_slot_link_image_at(Context& ctx, bool have_block,
                                             std::int32_t offset,
                                             std::int32_t orig_offset) {
    ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::esp, offset));
    if (have_block) {
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    } else {
        // 省略/显式空的可空数组实参：槽与 orig 都指向同一 econst 空数组块，
        // 调用后比较门控 temp == orig 自然跳过释放；被调方重定义数组时写回
        // 新堆块，槽 != orig → 释放新块（不泄漏）。
        emit_empty_array_constant(ctx, Reg::eax);
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    }
    ctx.emitter.lea_r32_mem(Reg::ecx, mem(Reg::esp, orig_offset));
    ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
    ctx.emitter.push_r32(Reg::edx);  // 4B 数组槽地址（声明帧）
}

void emit_push_array_temp_slot_external(Context& ctx, bool have_block,
                                        std::uint32_t higher_param_bytes,
                                        std::uint32_t temp_index) {
    // extra 区在形参帧之上；当前 esp 距 extra 区起点 = 已压的高位形参字节。
    const std::int32_t offset = static_cast<std::int32_t>(
        higher_param_bytes + temp_index * 4u);
    ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::esp, offset));
    if (have_block) {
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    } else {
        // 省略/显式空的可空数组实参：EPK/外部被调方按非空空数组块编译，
        // 写 NULL 会被无判空 helper 解引用（0xC0000005）。写 econst 空头；
        // 调用后的 safe-free 以 HeapValidate 门控跳过 econst 常量区。
        emit_empty_array_constant(ctx, Reg::eax);
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    }
    ctx.emitter.push_r32(Reg::edx);  // 槽地址（形参帧 4B）
}

// 自定义调用约定：cdecl，实参从右向左压栈，调用方 add esp,n*4。
// int/bool 4B、double 8B、文本指针 4B；参考/数组/结构参数暂不支持。
// G2：explicit_target / epk_dispatch 非空时走声明式模块（外部易包）派发：
// 参数按 ECL 外部用户方法 ABI 编组（数组 4B），调用后由被调方 `ret N`
// 清理，派发器尾跳转到 EPK 导出入口。
}  // namespace
common::Status emit_dll_call(Context& ctx, const ast::Ref& ref,
                             const ast::Range& args, bool need_value,
                             ValueType* result_type) {
    const ast::DllDecl* dll = find_dll_decl(ctx, ref.tag);
    if (dll == nullptr) {
        return common::Status::failure(
            "codegen: unknown DLL command tag " + std::to_string(ref.tag));
    }
    if (ctx.options.dll_calls == nullptr) {
        return common::Status::failure(
            "codegen: DLL call table not provided");
    }
    auto returns = classify_dll_return(ctx, *dll);
    if (!returns.ok()) return returns.status();
    const DllReturnKind ret = returns.value();
    const std::string command_name =
        std::string(ast::string_at(ctx.program, dll->name));
    if (need_value && ret == DllReturnKind::None) {
        return common::Status::failure(
            "codegen: DLL command \"" + command_name +
            "\" has no return value");
    }
    if (args.begin + args.count > ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: DLL call argument index out of range");
    }
    if (args.count != dll->params.count) {
        return common::Status::failure(
            "codegen not implemented for DLL argument count of \"" +
            command_name + "\" (expected " +
            std::to_string(dll->params.count) + ", got " +
            std::to_string(args.count) + ")");
    }

    std::vector<DllArgPlan> plans(args.count);
    std::uint32_t pack_bytes = 0;
    std::uint32_t arg_bytes = 0;
    std::uint32_t owned_slots = 0;
    for (std::uint32_t i = 0; i < args.count; ++i) {
        DllArgPlan& plan = plans[i];
        const ast::ExprId id = ctx.program.arena.expr_children[args.begin + i];
        if (auto status = plan_dll_argument(ctx, *dll, i, id, plan);
            !status.ok()) {
            return status;
        }
        plan.owned_slot = -1;
        if (plan.kind == DllArgPlan::Kind::Text ||
            plan.kind == DllArgPlan::Kind::Binary ||
            dll_array_uses_temp(plan)) {
            // 展平/临时数组的堆块也登记到 owned 安全槽，调用后 _krnl_MFree。
            plan.owned_slot = static_cast<std::int32_t>(owned_slots++);
        }
        if (plan.kind == DllArgPlan::Kind::Struct) {
            plan.temp_offset = pack_bytes;
            pack_bytes += plan.wire_size;
            if (pack_bytes > kMaxDllStructWireBytes) {
                return common::Status::failure(
                    "codegen: DLL struct argument is too large for stack "
                    "temporary");
            }
        } else if (plan.temp_ref) {
            plan.temp_offset = pack_bytes;
            pack_bytes += 4;
            if (pack_bytes > kMaxDllStructWireBytes) {
                return common::Status::failure(
                    "codegen: DLL reference temporary is too large for "
                    "stack temporary");
            }
        } else if (dll_array_uses_temp(plan)) {
            plan.array_scratch_offset = pack_bytes;
            pack_bytes += 8;
            if (pack_bytes > kMaxDllStructWireBytes) {
                return common::Status::failure(
                    "codegen: DLL flattened array is too large for stack "
                    "temporary");
            }
        }
        arg_bytes += plan.push_bytes;
    }

    // 全部参数类型检查通过后才登记运行期表项（避免失败路径留下表项）。
    const std::uint32_t index = ctx.options.dll_calls->intern(ctx.program, *dll);

    const std::uint32_t owned_bytes = owned_slots * 4u;
    const bool cdecl_call =
        !ast::string_at(ctx.program, dll->func_name).empty() &&
        ast::string_at(ctx.program, dll->func_name).front() == '@';

    X86Emitter& e = ctx.emitter;
    // 头：保存的 esp（4B）+ 返回值槽（8B）+ owned 实参指针槽（4B×N）。
    e.push_r32(Reg::esp);
    const std::uint32_t result_disp = pack_bytes + owned_bytes;
    e.sub_r32_imm32(Reg::esp, 8);
    if (owned_bytes != 0) e.sub_r32_imm32(Reg::esp, owned_bytes);
    if (pack_bytes != 0) e.sub_r32_imm32(Reg::esp, pack_bytes);
    e.mov_mem_imm32(mem(Reg::esp, static_cast<std::int32_t>(result_disp)), 0);
    e.mov_mem_imm32(
        mem(Reg::esp, static_cast<std::int32_t>(result_disp + 4)), 0);

    struct OwnedTemp {
        std::uint32_t offset = 0;  // 相对调用后 esp（临时区首）
        std::uint32_t slot = 0;
        bool binary = false;
    };
    std::vector<OwnedTemp> owned_temps;

    std::uint32_t pushed = 0;
    for (std::uint32_t step = 0; step < args.count; ++step) {
        const std::uint32_t i = args.count - 1 - step;
        DllArgPlan& plan = plans[i];
        const ast::ExprId id = plan.id;
        switch (plan.kind) {
            case DllArgPlan::Kind::Struct: {
                if (auto status =
                        emit_struct_address(ctx, id, Reg::ebx, 0);
                    !status.ok()) {
                    return status;
                }
                emit_dll_pack(ctx, plan.wire_fields, plan.temp_offset, pushed);
                e.lea_r32_mem(
                    Reg::eax,
                    mem(Reg::esp,
                        static_cast<std::int32_t>(pushed + plan.temp_offset)));
                e.push_r32(Reg::eax);
                pushed += 4;
                break;
            }
            case DllArgPlan::Kind::Double:
            case DllArgPlan::Kind::Date: {
                if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                    return status;
                }
                emit_value_to_double(ctx, type_of(ctx, id));
                e.sub_r32_imm32(Reg::esp, 8);
                e.fstp_mem64(mem(Reg::esp));
                pushed += 8;
                break;
            }
            case DllArgPlan::Kind::Long: {
                // 8B 按值：先 push hi、再 push lo（栈上内存 {lo,hi}），
                // 与 ECL OBJ 的 SetFilePointerEx_ 压栈顺序一致。
                if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                    return status;
                }
                emit_value_to_long(ctx, type_of(ctx, id));
                e.push_r32(Reg::edx);
                e.push_r32(Reg::eax);
                pushed += 8;
                break;
            }
            case DllArgPlan::Kind::Float: {
                // 小数型按 4B IEEE-754 位模式压栈（不提升为 double）。
                if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                    return status;
                }
                emit_value_to_float(ctx, type_of(ctx, id));
                e.push_r32(Reg::eax);
                pushed += 4;
                break;
            }
            case DllArgPlan::Kind::Text: {
                if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                    return status;
                }
                if (ctx.expr_owner == TextOwner::Owned) {
                    owned_temps.push_back(OwnedTemp{
                        pushed + 4,
                        static_cast<std::uint32_t>(plan.owned_slot), false});
                }
                e.push_r32(Reg::eax);
                pushed += 4;
                break;
            }
            case DllArgPlan::Kind::Binary: {
                if (is_byteset_context_value(ctx, id)) {
                    if (auto status =
                            emit_byteset_context_value(ctx, id);
                        !status.ok()) {
                        return status;
                    }
                } else if (auto status = emit_expr(ctx, id, 0);
                           !status.ok()) {
                    return status;
                }
                if (ctx.expr_bin_owner == BinOwner::Owned) {
                    owned_temps.push_back(OwnedTemp{
                        pushed + 4,
                        static_cast<std::uint32_t>(plan.owned_slot), true});
                }
                const LabelId zero = e.create_label();
                const LabelId done = e.create_label();
                e.test_r32_r32(Reg::eax, Reg::eax);
                e.jcc_label(Condition::e, zero);
                e.add_r32_imm32(Reg::eax, kBinHeaderSize);
                e.jmp_label(done);
                e.bind_label(zero);
                e.xor_r32_r32(Reg::eax, Reg::eax);
                e.bind_label(done);
                e.push_r32(Reg::eax);
                pushed += 4;
                break;
            }
            case DllArgPlan::Kind::Array: {
                if (plan.array_transform == DllArrayTransform::BinaryPtrTemp) {
                    // R13-2c：字节集元素数组 → 临时 4B 指针数组（ECL OBJ
                    // docs/reference/dll-text-array-evidence.md §3）：元素 =
                    // 块 ? 块+8 : 0；count=0 跳过 MMalloc、压 0，调用后
                    // 仍 MFree(0)。元素本身不复制、不释放。
                    const auto scratch = [&](std::uint32_t extra) {
                        return mem(Reg::esp,
                                   static_cast<std::int32_t>(
                                       pushed + plan.array_scratch_offset +
                                       extra));
                    };
                    const auto owned_slot_mem = [&]() {
                        return mem(
                            Reg::esp,
                            static_cast<std::int32_t>(
                                pushed + pack_bytes + plan.owned_slot * 4));
                    };
                    emit_array_block(ctx, plan.array, Reg::ebx);
                    const LabelId array_null = e.create_label();
                    const LabelId dims_done = e.create_label();
                    const LabelId count_ready = e.create_label();
                    const LabelId dims_loop = e.create_label();
                    const LabelId no_alloc = e.create_label();
                    const LabelId after_alloc = e.create_label();
                    const LabelId elem_loop = e.create_label();
                    const LabelId elem_skip = e.create_label();
                    const LabelId elems_done = e.create_label();
                    e.test_r32_r32(Reg::ebx, Reg::ebx);
                    e.jcc_label(Condition::e, array_null);
                    e.mov_r32_mem(Reg::ecx, mem(Reg::ebx));  // nDims
                    e.mov_r32_imm32(Reg::edx, 1);            // count
                    e.xor_r32_r32(Reg::esi, Reg::esi);
                    e.test_r32_r32(Reg::ecx, Reg::ecx);
                    e.jcc_label(Condition::e, dims_done);
                    e.bind_label(dims_loop);
                    e.imul_r32_mem(Reg::edx, mem(Reg::ebx, Reg::esi, 4, 4));
                    e.inc_r32(Reg::esi);
                    e.cmp_r32_r32(Reg::esi, Reg::ecx);
                    e.jcc_label(Condition::b, dims_loop);
                    e.bind_label(dims_done);
                    e.jmp_label(count_ready);
                    e.bind_label(array_null);
                    e.xor_r32_r32(Reg::edx, Reg::edx);
                    e.bind_label(count_ready);
                    e.mov_mem_r32(scratch(0), Reg::ebx);  // 源块（可为 0）
                    e.mov_mem_r32(scratch(4), Reg::edx);  // count
                    e.test_r32_r32(Reg::edx, Reg::edx);
                    e.jcc_label(Condition::e, no_alloc);
                    // tmp = MMalloc(count * 4)
                    e.mov_r32_r32(Reg::eax, Reg::edx);
                    e.shl_r32_imm8(Reg::eax, 2);
                    e.push_r32(Reg::eax);
                    emit_heap_call(ctx, "_krnl_MMalloc");
                    e.add_r32_imm32(Reg::esp, 4);
                    e.jmp_label(after_alloc);
                    e.bind_label(no_alloc);
                    e.xor_r32_r32(Reg::eax, Reg::eax);
                    e.bind_label(after_alloc);
                    e.mov_mem_r32(owned_slot_mem(), Reg::eax);
                    e.mov_r32_r32(Reg::edi, Reg::eax);
                    // MMalloc 破坏 caller-saved 寄存器：从 scratch 重读。
                    e.mov_r32_mem(Reg::ecx, scratch(4));  // count
                    e.mov_r32_mem(Reg::ebx, scratch(0));  // 源块
                    e.test_r32_r32(Reg::ecx, Reg::ecx);
                    e.jcc_label(Condition::e, elems_done);
                    e.xor_r32_r32(Reg::esi, Reg::esi);
                    e.bind_label(elem_loop);
                    // 元素块 = [data + i*4]，data = 块 + 4 + 4*nDims。
                    e.mov_r32_mem(Reg::edx, mem(Reg::ebx));  // nDims
                    e.lea_r32_mem(Reg::edx,
                                  mem(Reg::ebx, Reg::edx, 4, 4));
                    e.mov_r32_mem(Reg::edx,
                                  mem(Reg::edx, Reg::esi, 4, 0));
                    e.test_r32_r32(Reg::edx, Reg::edx);
                    e.jcc_label(Condition::e, elem_skip);
                    e.add_r32_imm32(Reg::edx, kBinHeaderSize);
                    e.bind_label(elem_skip);
                    e.mov_mem_r32(mem(Reg::edi), Reg::edx);
                    e.add_r32_imm32(Reg::edi, 4);
                    e.inc_r32(Reg::esi);
                    e.cmp_r32_r32(Reg::esi, Reg::ecx);
                    e.jcc_label(Condition::b, elem_loop);
                    e.bind_label(elems_done);
                    e.mov_r32_mem(Reg::eax, owned_slot_mem());
                    e.push_r32(Reg::eax);
                    pushed += 4;
                    break;
                }
                if (!plan.array_writeback) {
                    emit_array_block(ctx, plan.array, Reg::eax);
                    const LabelId zero = e.create_label();
                    const LabelId done = e.create_label();
                    e.test_r32_r32(Reg::eax, Reg::eax);
                    e.jcc_label(Condition::e, zero);
                    // 数据区 = 块 + 4 + 4*块头 nDims（运行期维数）。
                    e.mov_r32_mem(Reg::ecx, mem(Reg::eax));
                    e.lea_r32_mem(Reg::eax, mem(Reg::eax, Reg::ecx, 4, 4));
                    e.jmp_label(done);
                    e.bind_label(zero);
                    // R15-1（D）：空块不压 NULL，压共享空数组数据区（+8）。
                    emit_empty_array_data_pointer(ctx, Reg::eax);
                    e.bind_label(done);
                    e.push_r32(Reg::eax);
                    pushed += 4;
                    break;
                }
                // R14-3：结构/类元素数组 → 连续 pack(1) 元素块，调用后
                // 逐元素字段级写回（ECL OBJ：dll-array-writeback-evidence.md
                // §2/§3）。元素槽是 4B 指针，必须逐个解引用并按元素线格式
                // 复制，不能把内部指针数组直接传 DLL。count=0 时 ECL 不
                // MMalloc、压 0、跳过写回、调用后 MFree(0)。
                const auto scratch = [&](std::uint32_t extra) {
                    return mem(Reg::esp,
                               static_cast<std::int32_t>(
                                   pushed + plan.array_scratch_offset + extra));
                };
                const auto owned_slot_mem = [&]() {
                    return mem(
                        Reg::esp,
                        static_cast<std::int32_t>(pushed + pack_bytes +
                                                  plan.owned_slot * 4));
                };
                emit_array_block(ctx, plan.array, Reg::ebx);
                const LabelId array_null = e.create_label();
                const LabelId dims_done = e.create_label();
                const LabelId count_ready = e.create_label();
                const LabelId dims_loop = e.create_label();
                const LabelId no_alloc = e.create_label();
                const LabelId after_alloc = e.create_label();
                const LabelId elem_loop = e.create_label();
                const LabelId elem_skip = e.create_label();
                const LabelId elems_stack_done = e.create_label();
                const LabelId elems_done = e.create_label();
                e.test_r32_r32(Reg::ebx, Reg::ebx);
                e.jcc_label(Condition::e, array_null);
                e.mov_r32_mem(Reg::ecx, mem(Reg::ebx));  // nDims
                e.xor_r32_r32(Reg::edx, Reg::edx);       // count=0（nDims=0）
                e.xor_r32_r32(Reg::esi, Reg::esi);
                e.test_r32_r32(Reg::ecx, Reg::ecx);
                e.jcc_label(Condition::e, dims_done);
                e.mov_r32_imm32(Reg::edx, 1);  // count=Π dims
                e.bind_label(dims_loop);
                e.imul_r32_mem(Reg::edx, mem(Reg::ebx, Reg::esi, 4, 4));
                e.inc_r32(Reg::esi);
                e.cmp_r32_r32(Reg::esi, Reg::ecx);
                e.jcc_label(Condition::b, dims_loop);
                e.bind_label(dims_done);
                // data = 块 + 4 + 4*nDims（写回需要数据区指针，存 scratch(0)）
                e.lea_r32_mem(Reg::ebx, mem(Reg::ebx, Reg::ecx, 4, 4));
                e.jmp_label(count_ready);
                e.bind_label(array_null);
                e.xor_r32_r32(Reg::edx, Reg::edx);  // count=0
                e.xor_r32_r32(Reg::ebx, Reg::ebx);  // data=0
                e.bind_label(count_ready);
                e.mov_mem_r32(scratch(0), Reg::ebx);  // 数据区指针
                e.mov_mem_r32(scratch(4), Reg::edx);  // count
                e.test_r32_r32(Reg::edx, Reg::edx);
                e.jcc_label(Condition::e, no_alloc);
                e.mov_r32_r32(Reg::eax, Reg::edx);
                e.imul_r32_r32_imm32(Reg::eax, Reg::eax,
                                     plan.array_element_wire_size);
                e.push_r32(Reg::eax);
                emit_heap_call(ctx, "_krnl_MMalloc");
                e.add_r32_imm32(Reg::esp, 4);
                e.jmp_label(after_alloc);
                e.bind_label(no_alloc);
                e.xor_r32_r32(Reg::eax, Reg::eax);
                e.bind_label(after_alloc);
                e.mov_mem_r32(owned_slot_mem(), Reg::eax);
                e.mov_r32_r32(Reg::edi, Reg::eax);
                e.mov_r32_mem(Reg::ecx, scratch(4));  // count
                e.mov_r32_mem(Reg::ebx, scratch(0));  // 数据区指针
                e.test_r32_r32(Reg::ecx, Reg::ecx);
                e.jcc_label(Condition::e, elems_done);
                // 循环计数放栈：递归 pack helper 会改写 ecx。
                e.push_r32(Reg::ecx);
                e.xor_r32_r32(Reg::esi, Reg::esi);
                e.bind_label(elem_loop);
                e.mov_r32_mem(Reg::ecx, mem(Reg::esp));  // count
                e.cmp_r32_r32(Reg::esi, Reg::ecx);
                e.jcc_label(Condition::ae, elems_stack_done);
                // 元素块指针 = [data + i*4]
                e.mov_r32_mem(Reg::edx, mem(Reg::ebx, Reg::esi, 4, 0));
                e.test_r32_r32(Reg::edx, Reg::edx);
                e.jcc_label(Condition::e, elem_skip);
                e.push_r32(Reg::ebx);
                e.mov_r32_r32(Reg::ebx, Reg::edx);
                emit_dll_pack_fields(ctx, plan.array_element_fields);
                e.pop_r32(Reg::ebx);
                e.bind_label(elem_skip);
                e.add_r32_imm32(Reg::edi, plan.array_element_wire_size);
                e.inc_r32(Reg::esi);
                e.jmp_label(elem_loop);
                e.bind_label(elems_stack_done);
                e.add_r32_imm32(Reg::esp, 4);
                e.bind_label(elems_done);
                e.mov_r32_mem(Reg::eax, owned_slot_mem());
                e.push_r32(Reg::eax);
                pushed += 4;
                break;
            }
            case DllArgPlan::Kind::ScalarRef:
                if (plan.temp_ref) {
                    if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                        return status;
                    }
                    if ((plan.type_code & ~0x20000000u) == 0x80000501u) {
                        // 参考 小数型 的右值临时槽：存 4B float 位，
                        // 不走整数截断。
                        emit_value_to_float(ctx, type_of(ctx, id));
                    } else {
                        dll_emit_value_as_int(ctx, id);
                    }
                    e.mov_mem_r32(
                        mem(Reg::esp,
                            static_cast<std::int32_t>(pushed +
                                                      plan.temp_offset)),
                        Reg::eax);
                    e.lea_r32_mem(
                        Reg::eax,
                        mem(Reg::esp,
                            static_cast<std::int32_t>(pushed +
                                                      plan.temp_offset)));
                } else if (auto status =
                               emit_lvalue_address(ctx, id, Reg::eax);
                           !status.ok()) {
                    return status;
                }
                e.push_r32(Reg::eax);
                pushed += 4;
                break;
            case DllArgPlan::Kind::Byte:
                if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                    return status;
                }
                dll_emit_value_as_int(ctx, id);
                e.and_r32_imm32(Reg::eax, 0xFFu);
                e.push_r32(Reg::eax);
                pushed += 4;
                break;
            case DllArgPlan::Kind::Short:
                if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                    return status;
                }
                dll_emit_value_as_int(ctx, id);
                e.movzx_r32_r16(Reg::eax, Reg16::ax);
                e.push_r32(Reg::eax);
                pushed += 4;
                break;
            case DllArgPlan::Kind::Int:
                if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                    return status;
                }
                dll_emit_value_as_int(ctx, id);
                e.push_r32(Reg::eax);
                pushed += 4;
                break;
            case DllArgPlan::Kind::Variant:
                // T22m §2：压 4B「16B COM VARIANT 块指针」。emit_expr 对
                // 变体型变量/结构成员/数组元素统一取块指针（`push DWORD
                // PTR [槽]`），值参与 `参考` 相同；`参考` 不走取槽地址。
                if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                    return status;
                }
                e.push_r32(Reg::eax);
                pushed += 4;
                break;
            case DllArgPlan::Kind::Object:
                // 内建 `对象` / 类实例：emit_expr 返回 4B 对象块指针（对象
                // 变量为 MMalloc(8) 块；类实例为 +0 vtable 的对象块）。ECL
                // OBJ 直接压该指针，值参与 `参考` 相同。
                if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                    return status;
                }
                e.push_r32(Reg::eax);
                pushed += 4;
                break;
        }
    }

    // W35：`mov eax,<import index>` 的立即数位置在 LinkImage 里进 @reloc1
    // 表 2（loader 仅保存/按 delta 调整，EPK 加载 delta=0）；COFF 路径不变。
    const std::size_t dll_index_operand = e.size() + 1;  // B8 id
    e.mov_r32_imm32(Reg::eax, index);
    if (ctx.options.call_abi == CallAbi::kLinkImage) {
        ctx.fixups.push_back(ctx.fixup(
            static_cast<std::uint32_t>(dll_index_operand),
            kLinkImageReloc1IndexSymbol, kRelDir32));
    }
    emit_extern_call(ctx, "_krnl_MCallDllCmd");
    if (cdecl_call) e.add_r32_imm32(Reg::esp, arg_bytes);

    // 调用后 esp = 临时区首。
    // owned 实参指针必须搬到头部安全槽：后续返回处理/结构拷回可能调用
    // 其他函数，会把位于 esp 下方的实参帧覆盖。但搬移会改写 eax/edx，
    // 因此先把返回值落进结果槽（纯存储，不调用），再搬移。
    const bool need = need_value && ret != DllReturnKind::None;
    const auto result_mem = [&](std::uint32_t extra = 0) {
        return mem(Reg::esp,
                   static_cast<std::int32_t>(result_disp + extra));
    };
    const auto save_owned_temps = [&]() {
        for (const OwnedTemp& temp : owned_temps) {
            e.mov_r32_mem(
                Reg::eax,
                mem(Reg::esp, -static_cast<std::int32_t>(temp.offset)));
            e.mov_mem_r32(
                mem(Reg::esp,
                    static_cast<std::int32_t>(pack_bytes + temp.slot * 4)),
                Reg::eax);
        }
    };
    if (need) {
        switch (ret) {
            case DllReturnKind::Text:
                // 先保存原始指针；owned 搬移后再复制成独立堆串
                // （ECL：strlen+1 复制到 MMalloc）。
                e.mov_mem_r32(result_mem(), Reg::eax);
                save_owned_temps();
                e.mov_r32_mem(Reg::eax, result_mem());
                emit_text_deep_copy_eax(ctx);
                e.mov_mem_r32(result_mem(), Reg::eax);
                break;
            case DllReturnKind::Double:
                e.fstp_mem64(result_mem());
                save_owned_temps();
                break;
            case DllReturnKind::Float:
                // 小数型返回在 x87 ST0（32 位），fstp dword 取回。
                e.fstp_mem32(result_mem());
                save_owned_temps();
                break;
            case DllReturnKind::Date:
            case DllReturnKind::Long:
                // 64 位返回值：EDX:EAX（低 dword 在 eax，高 dword 在 edx）。
                e.mov_mem_r32(result_mem(), Reg::eax);
                e.mov_mem_r32(result_mem(4), Reg::edx);
                save_owned_temps();
                break;
            default:
                e.mov_mem_r32(result_mem(), Reg::eax);
                save_owned_temps();
                break;
        }
    } else {
        if (ret == DllReturnKind::Double || ret == DllReturnKind::Float) {
            // 语句丢弃 double/小数：弹出 st0 保持 x87 栈平衡。
            e.fstp_st(0);
        }
        save_owned_temps();
    }

    // R14-3：结构/类元素数组调用后逐元素字段级写回（ECL OBJ：
    // dll-array-writeback-evidence.md §2.2/§3.2）。写回在释放临时块之前；
    // 多数组实参按声明序（未单独取证，推断）。
    for (const DllArgPlan& plan : plans) {
        if (!plan.array_writeback || plan.owned_slot < 0) continue;
        emit_dll_array_writeback(ctx, plan, pack_bytes);
    }

    // 结构实参拷回内部槽（在临时区释放前）。
    for (const DllArgPlan& plan : plans) {
        if (plan.kind != DllArgPlan::Kind::Struct) continue;
        if (auto status = emit_struct_address(ctx, plan.id, Reg::ebx, 0);
            !status.ok()) {
            return status;
        }
        emit_dll_unpack(ctx, plan.wire_fields, plan.temp_offset, 0);
    }

    // 批 3e：释放结构元素数组的展平临时块（ECL OBJ 同样在调用后释放）。
    // R13-2c：字节集元素数组的临时指针数组同样调用后 MFree（count=0 时
    // owned_slot 为 0，MFree(0) 与 ECL 一致）。
    for (const DllArgPlan& plan : plans) {
        if (!dll_array_uses_temp(plan) || plan.owned_slot < 0) continue;
        e.mov_r32_mem(
            Reg::eax,
            mem(Reg::esp,
                static_cast<std::int32_t>(pack_bytes +
                                          plan.owned_slot * 4)));
        emit_text_free_eax(ctx);
    }

    // 释放 owned 文本/字节集临时实参（静态库路径同一所有权模型）。
    for (const OwnedTemp& temp : owned_temps) {
        e.mov_r32_mem(
            Reg::eax,
            mem(Reg::esp,
                static_cast<std::int32_t>(pack_bytes + temp.slot * 4)));
        if (temp.binary) {
            const LabelId skip = e.create_label();
            e.test_r32_r32(Reg::eax, Reg::eax);
            e.jcc_label(Condition::e, skip);
            e.sub_r32_imm32(Reg::eax, kBinHeaderSize);
            emit_bin_free_eax(ctx);
            e.bind_label(skip);
        } else {
            emit_text_free_eax(ctx);
        }
    }

    // 取回返回值（文本/整数在 eax；double/日期在 st0；长整数 EDX:EAX）。
    if (need && ret == DllReturnKind::Long) {
        e.mov_r32_mem(
            Reg::eax,
            mem(Reg::esp, static_cast<std::int32_t>(result_disp)));
        e.mov_r32_mem(
            Reg::edx,
            mem(Reg::esp, static_cast<std::int32_t>(result_disp + 4)));
    } else if (need && ret != DllReturnKind::Double &&
               ret != DllReturnKind::Date) {
        // 小数型与库命令/局部变量同一表达式约定：结果低 32 位 float 位
        // 在 eax（原始 DLL 返回已 fstp dword 存入结果槽）。
        e.mov_r32_mem(
            Reg::eax,
            mem(Reg::esp, static_cast<std::int32_t>(result_disp)));
    }
    if (need && (ret == DllReturnKind::Double ||
                 ret == DllReturnKind::Date)) {
        e.fld_mem64(mem(Reg::esp, static_cast<std::int32_t>(result_disp)));
    }

    // 释放头与临时区，并做 ESP 平衡检查（错误码 6）。
    if (pack_bytes != 0) e.add_r32_imm32(Reg::esp, pack_bytes);
    if (owned_bytes != 0) e.add_r32_imm32(Reg::esp, owned_bytes);
    e.add_r32_imm32(Reg::esp, 8);
    e.pop_r32(Reg::ecx);
    const LabelId esp_ok = e.create_label();
    e.cmp_r32_r32(Reg::ecx, Reg::esp);
    e.jcc_label(Condition::e, esp_ok);
    e.push_imm32(static_cast<std::uint32_t>(e.size()));
    e.push_imm32(ctx.method.tag);
    e.push_imm32(6);
    emit_extern_call(ctx, "_krnl_MReportError");
    e.add_r32_imm32(Reg::esp, 12);
    e.bind_label(esp_ok);

    // 返回值扩展。
    if (need) {
        switch (ret) {
            case DllReturnKind::Byte:
                e.and_r32_imm32(Reg::eax, 0xFFu);
                if (result_type != nullptr) *result_type = ValueType::Int;
                break;
            case DllReturnKind::Short:
                e.movsx_r32_r16(Reg::eax, Reg16::ax);
                if (result_type != nullptr) *result_type = ValueType::Int;
                break;
            case DllReturnKind::Int:
                // B109：声明返回 逻辑型 的 DLL 命令静态类型为 Bool（ABI 同为
                // 4B；否则 `到文本(DLL逻辑返回)` 会按整数输出）。
                if (result_type != nullptr) {
                    *result_type = dll->ret_type == 0x80000002u
                                       ? ValueType::Bool
                                       : ValueType::Int;
                }
                break;
            case DllReturnKind::Double:
            case DllReturnKind::Date:
                if (result_type != nullptr) *result_type = ValueType::Double;
                break;
            case DllReturnKind::Long:
                if (result_type != nullptr) *result_type = ValueType::Long;
                break;
            case DllReturnKind::Float:
                if (result_type != nullptr) *result_type = ValueType::Float;
                break;
            case DllReturnKind::Text:
                if (result_type != nullptr) *result_type = ValueType::Text;
                break;
            case DllReturnKind::None:
                break;
        }
    }
    ctx.expr_owner = (need && ret == DllReturnKind::Text) ? TextOwner::Owned
                                                          : TextOwner::None;
    ctx.expr_bin_owner = BinOwner::None;
    ctx.expr_struct_owner = StructOwner::None;
    ++ctx.dll_calls;
    return {};
}

// ---------- W20d：用户方法调用 ----------

// W20c2a：接收者形态的调用把 receiver 也放在实参表首位
// （CallKind::ReceiverExpr/ReceiverStmt）；codegen 用独立 receiver 求值，
// 需要从实参区间里剔除这一项。
ast::Range call_argument_range(const Context& ctx, const ast::Range& args,
                               ast::ExprId receiver, std::uint32_t extra_index) {
    if (receiver == 0 || args.count == 0) return args;
    const ast::NodeExtra* extra = ast::extra_at(ctx.program, extra_index);
    if (extra == nullptr) return args;
    const auto kind = static_cast<ast::CallKind>(extra->call_kind);
    if (kind != ast::CallKind::ReceiverExpr &&
        kind != ast::CallKind::ReceiverStmt) {
        return args;
    }
    // 只有 kids 首位确实就是 receiver 节点时才剔除；CLI 归一化后接收者
    // 已移出 kids。
    if (args.begin >= ctx.program.arena.expr_children.size() ||
        ctx.program.arena.expr_children[args.begin] != receiver) {
        return args;
    }
    ast::Range stripped = args;
    ++stripped.begin;
    --stripped.count;
    return stripped;
}

bool is_empty_literal(const Context& ctx, ast::ExprId id) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    return expr != nullptr && expr->kind == ast::ExprKind::Literal &&
           static_cast<ast::LitKind>(expr->lit_kind) == ast::LitKind::Empty;
}

// N6-A：组件型 `参考` 形参的实参是否需要调用方 8B 组件槽临时。
// ECL OBJ（docs/reference/n6-n7-ownership-plan.md §2.1，tmp/n6-n7/
// p_optcomp{2,3}/）显示三种形态都压“指向调用方 8B 组件槽的地址”：
//   变量/成员         → 直接压其槽地址；
//   调用结果 `f()`    → 先物化 EDX:EAX 到 8B 临时，再压临时地址；
//   省略 / 显式空值   → 清零 8B 临时，压临时地址（**不是**空指针）。
// 后两种各需 8B 调用帧临时，计入 call_bytes（调用后随栈清理一起弹掉）。
// 窗口/控件/菜单对象引用（`f(窗口1)`）同样是 8B 组件槽：ECL 把
// {obj=0x52…, unit=0x06…} 物化到调用方临时块后压其地址
// （docs/reference/ref-window-param-abi.md，tmp/refabi_ecl.epk
// code+0x1A..0x37）。对象表达式没有可写的 4B 变量槽，必须走临时块。
bool component_ref_arg_needs_temp(Context& ctx, ast::Range args,
                                  std::uint32_t index) {
    if (index >= args.count) return true;
    const ast::ExprId id = ctx.program.arena.expr_children[args.begin + index];
    if (is_empty_literal(ctx, id)) return true;
    const ast::Expr* arg = ast::expr_at(ctx.program, id);
    if (arg == nullptr) return false;
    if (arg->kind == ast::ExprKind::CallExpr) return true;
    if (arg->kind == ast::ExprKind::RefExpr ||
        arg->kind == ast::ExprKind::Member) {
        return resolve_object_ref_expr(ctx, *arg, 0).ok();
    }
    return false;
}

// C38-1（4b）：EPK/模块文本形参的“左值直接传槽”判定。只认变量、成员与
// 文本数组元素（`emit_lvalue_address` 能求出 4B 槽地址）；字面量、调用
// 结果（含 662 解包）、通用型变量（12B ALL 布局，按右值分派）和不能取址
// 的引用（常量/枚举）仍走右值临时槽路径。复用既有左值/类型判定，不另立
// ABI。
bool text_lvalue_slot_arg(Context& ctx, ast::ExprId id) {
    if (id == 0 || is_empty_literal(ctx, id)) return false;
    if (ast::value_cat(ctx.program, id) != ast::ValueCat::LValue) {
        return false;
    }
    if (expr_is_all_type(ctx, id)) return false;
    auto inferred = infer_expr(ctx, id, 0);
    if (!inferred.ok() || inferred.value() != ValueType::Text) return false;
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) return false;
    if (expr->kind == ast::ExprKind::Index) {
        auto array = array_ref_for_index(ctx, *expr);
        return array.ok() && array.value().element_type == ValueType::Text;
    }
    // 控件/窗口属性不是内存左值：读取需 MReadProperty，引用语义只改
    // 临时槽、不回写控件（W24），不能直接传存储地址。
    if (expr->kind == ast::ExprKind::Member) {
        ControlPropertyAccess access;
        bool is_property = false;
        if (auto status =
                resolve_control_property(ctx, *expr, access, is_property);
            !status.ok() || is_property) {
            return false;
        }
    }
    auto lvalue = resolve_lvalue(ctx, id);
    return lvalue.ok() && lvalue.value().type == ValueType::Text;
}

// 批 66：字节集形参的“左值直接传槽地址”判定（与 text_lvalue_slot_arg
// 同构）。只认变量、结构成员与字节集数组元素（emit_lvalue_address 能求出
// 4B 槽地址）；字面量、调用结果、通用型变量（12B ALL 布局）和不能取址的
// 引用（常量/枚举）走右值临时槽路径。控件/窗口属性不是内存左值，同样
// 走临时槽（读取经 MReadProperty，写回不更新控件）。
bool bin_lvalue_slot_arg(Context& ctx, ast::ExprId id) {
    if (id == 0 || is_empty_literal(ctx, id)) return false;
    if (ast::value_cat(ctx.program, id) != ast::ValueCat::LValue) {
        return false;
    }
    if (expr_is_all_type(ctx, id)) return false;
    auto inferred = infer_expr(ctx, id, 0);
    if (!inferred.ok() || inferred.value() != ValueType::Binary) return false;
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) return false;
    if (expr->kind == ast::ExprKind::Index) {
        auto array = array_ref_for_index(ctx, *expr);
        return array.ok() && array.value().element_type == ValueType::Binary;
    }
    if (expr->kind == ast::ExprKind::Member) {
        ControlPropertyAccess access;
        bool is_property = false;
        if (auto status =
                resolve_control_property(ctx, *expr, access, is_property);
            !status.ok() || is_property) {
            return false;
        }
    }
    auto lvalue = resolve_lvalue(ctx, id);
    return lvalue.ok() && lvalue.value().type == ValueType::Binary;
}

// C39-1：文本实参位置的 662（`复制易包常量`）透明解包。ECL 对
// `写回(复制易包常量(t))` 等同 `写回(t)`——t 被被调方写回；而模块/EPK
// 的 `transparent_clone_const_arg` 对文本故意保留 662（赋值/返回需要
// 深拷贝），导致实参位置漏写回。这里只解包“662 的唯一实参最终是文本
// 左值”的情形（含嵌套 662），返回该左值 ExprId；其余原样返回，保持
// 模块 662 深拷贝与右值临时槽语义。仅由文本形参发射入口调用。
ast::ExprId unwrap_text_arg_lvalue(Context& ctx, ast::ExprId id,
                                   std::uint32_t depth = 0) {
    if (depth >= kMaxDepth) return id;
    if (id == 0 || id > ctx.program.arena.exprs.size()) return id;
    const ast::Expr& expr = ctx.program.arena.exprs[id - 1];
    if (expr.kind != ast::ExprKind::CallExpr || expr.kids.count != 1) {
        return id;
    }
    if (expr.kids.begin + 1 > ctx.program.arena.expr_children.size()) {
        return id;
    }
    const ast::Ref* ref = ast::ref_at(ctx.program, expr.ref);
    if (ref == nullptr || ref->kind != ast::RefKind::Core ||
        ref->tag != kCommandCloneConstData) {
        return id;
    }
    const ast::ExprId inner =
        ctx.program.arena.expr_children[expr.kids.begin];
    const ast::ExprId resolved =
        unwrap_text_arg_lvalue(ctx, inner, depth + 1);
    if (text_lvalue_slot_arg(ctx, resolved)) return resolved;
    return id;
}

// W20c3b：数组字面量能否按形参元素类型发射。
//   Text   只接受文本字面量元素；
//   Binary 只接受内层 `{…}` 字节集字面量（元素均为数值/逻辑字面量）；
//   Int/Bool/Double 接受数值/逻辑字面量（Double 向 Int/Bool 截断）。
// 返回 false 表示元素确实不兼容，由调用方报明确的 element type mismatch。
common::Status emit_user_call_impl(
    Context& ctx, const ast::Ref& ref, bool as_statement, ast::Range args,
    ast::ExprId receiver, ValueType* result_type,
    const UserMethodTarget* explicit_target,
    const ExternalEpkDispatch* epk_dispatch) {
    if (ctx.options.user_methods == nullptr && explicit_target == nullptr) {
        return common::Status::failure(
            "codegen not implemented for user method call (no method table)");
    }
    const bool is_epk = epk_dispatch != nullptr;
    // G3-C：LinkImage/EPK 方法体统一使用 ECL 外部 4B 数组形参帧（只有
    // 槽地址，没有隐藏的所有权标志地址）；COFF/静态路径保持 8B 内部帧。
    const bool link_image_abi =
        ctx.options.call_abi == CallAbi::kLinkImage;
    const UserMethodTarget* target = explicit_target;
    bool target_module_export = false;
    if (target == nullptr) {
        const UserMethodTable& table = *ctx.options.user_methods;
        if (table.duplicate_tags.find(ref.tag) !=
            table.duplicate_tags.end()) {
            return common::Status::failure(
                "codegen: ambiguous user method tag " +
                std::to_string(ref.tag));
        }
        target = find_user_target(ctx, ref.tag);
        if (target == nullptr) {
            return common::Status::failure(
                "codegen: unknown user method tag " +
                std::to_string(ref.tag));
        }
        if (!target->emitted) {
            return common::Status::failure(
                "codegen: call to method " + method_display_name(*target) +
                " is not emitted (unreachable or missing body)");
        }
    }
    if (!as_statement && target->ret_type == 0) {
        return common::Status::failure(
            "codegen: method " + method_display_name(*target) +
            " has no return value");
    }
    // EPK/模块导出方法：文本形参按 ECL 外部 ABI 传“调用方 4B 文本槽
    // 地址”。同一 EPK 内部的调用也必须遵循，否则被调方会把槽地址当
    // 文本指针。非导出目标保持既有直接指针约定。
    target_module_export =
        link_image_abi && ctx.options.link_image_export_tags != nullptr &&
        ctx.options.link_image_export_tags->find(target->tag) !=
            ctx.options.link_image_export_tags->end();
    // C38-1（4b）：编译模块自身（EPK/LinkImage module）时，模块内部调用
    // 的所有用户方法也使用 ECL 模块 ABI（文本形参为调用方 4B 槽地址）。
    // ECL p20 实测：私有模块方法 `改文本(t)` 同样写回调用方变量；该 ABI
    // 由模块编译单元统一决定，与被调方法是否公开无关。只作用于
    // LinkImage/module 通路，COFF/普通 exe 不受影响。
    const bool module_slot_abi = link_image_abi && ctx.options.module_mode;
    // C39-2：文本临时槽所在区域。EPK 派发/模块导出沿用 external 区；其余
    // （普通 COFF、非模块 LinkImage）用 R27-C4 temp spill 区。
    const bool text_external_region =
        is_epk || target_module_export || module_slot_abi;
    // W20c2（本批）：类返回值 ABI（ECL 实测）：被调方克隆新对象块、析构
    // 自己的局部后把块指针放在 EAX 返回，所有权转移给调用方。
    const ClassLayout* ret_class =
        target->ret_type != 0
            ? ctx.data_layout.find_class(target->ret_type)
            : nullptr;
    const bool returns_class = ret_class != nullptr;
    // W20c1b：结构返回值（ECL 实测 ABI）：被调方分配新堆块、深拷贝返回值
    // 后把块指针放在 EAX 返回，所有权转移给调用方。
    const StructLayout* ret_struct =
        target->ret_type != 0
            ? ctx.data_layout.find_struct(target->ret_type)
            : nullptr;
    if (args.begin + args.count >
        ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: user method call argument index out of range");
    }
    // 链式调用占位接收者（0x0500FFFE）表示隐式 self，不是真实接收者。
    if (receiver != 0 && is_placeholder_receiver_expr(ctx, receiver)) {
        receiver = 0;
    }
    if (target->params.begin + target->params.count >
        ctx.program.vars.size()) {
        return common::Status::failure(
            "codegen: user method parameter index out of range");
    }
    // 批 68：含 `置入代码` 的 ALL 形参目标（手写机器码扫描 ECL 形参帧）
    // 保持旧 4B 传参；其余目标使用 12B MDATA。
    const bool legacy_all_target = target->legacy_all_params;
    // W20c2a：目标是否为类方法；类方法多一个隐式 self 参数。
    const ClassLayout* target_class = nullptr;
    if (target->index < ctx.program.methods.size()) {
        target_class = ctx.data_layout.find_class(
            ctx.program.methods[target->index].owner);
    }
    if (is_epk && target_class != nullptr) {
        return common::Status::failure(
            "codegen: EPK 派发只支持公开普通子程序，类方法不进入导出表: " +
            method_display_name(*target));
    }
    // W20c2c：`.e` 二进制里的接收者形态只把“裸变量”（RefExpr）识别为
    // receiver；`arr[i].方法()` / `obj.成员.方法()` 的接收者会留在实参
    // 表首位。这里按类型确认首位实参确实是被调类的对象后，把它提升为
    // 显式接收者并从实参表剔除（等价于文本工程的 expr_a）。
    // 形参可省略（flags&4 可空）时，`receiver + 部分实参` 的数量会小于
    // params+1；只要求提升后实参数不超过形参数，缺参由下方逐参校验。
    // 非精确计数（< params+1）时，若第一形参本身就是同一个类对象，则
    // 首位更可能是真实实参而非接收者，保持不提升（不漏放类型错误）。
    if (receiver == 0 && target_class != nullptr && args.count > 0 &&
        args.count <= target->params.count + 1) {
        const ast::ExprId first =
            ctx.program.arena.expr_children[args.begin];
        auto first_code = expression_type_code(ctx, first, 0);
        if (first_code.ok()) {
            const ClassLayout* first_class =
                ctx.data_layout.find_class(first_code.value());
            if (first_class != nullptr &&
                (first_class->type_code == target_class->type_code ||
                 first_class->derived_from(target_class->type_code))) {
                bool promote = args.count == target->params.count + 1;
                if (!promote && target->params.count != 0) {
                    const ClassLayout* first_param_class =
                        ctx.data_layout.find_class(
                            ctx.program.vars[target->params.begin].type);
                    promote = first_param_class == nullptr ||
                              !first_class->derived_from(
                                  first_param_class->type_code);
                }
                if (promote) {
                    receiver = first;
                    ++args.begin;
                    --args.count;
                }
            }
        }
    }
    if (args.count > target->params.count) {
        return common::Status::failure(
            "codegen: too many arguments for method " +
            method_display_name(*target) + " (expected " +
            std::to_string(target->params.count) + ", got " +
            std::to_string(args.count) + ")");
    }
    // class-model 2a：显式接收者求值统一为“4B 槽地址”（`&槽`）。
    //  - 左值（变量/成员/数组元素）：emit_lvalue_address 给出其 4B 槽地址；
    //  - 非左值（调用结果等）：对象块指针存入方法帧隐藏槽，再压槽地址；
    //    调用后销毁临时对象并 MFree（ECL OBJ cls5）。
    std::int32_t temp_receiver_disp = 0;
    std::uint32_t receiver_frame_bytes =
        (target_class != nullptr && receiver != 0) ? 4u : 0u;
    if (target_class != nullptr) {
        if (receiver != 0) {
            // 显式接收者：先求值并暂存，再按源码顺序求实参。
            const ast::Expr* receiver_expr =
                ast::expr_at(ctx.program, receiver);
            const bool lvalue_receiver =
                receiver_expr != nullptr &&
                (receiver_expr->kind == ast::ExprKind::RefExpr ||
                 receiver_expr->kind == ast::ExprKind::Member ||
                 receiver_expr->kind == ast::ExprKind::Index);
            if (lvalue_receiver) {
                if (auto status =
                        emit_lvalue_address(ctx, receiver, Reg::eax);
                    !status.ok()) {
                    return status;
                }
                ctx.emitter.push_r32(Reg::eax);
            } else {
                if (auto status = emit_expr(ctx, receiver, 0);
                    !status.ok()) {
                    return status;
                }
                const bool owned_temp =
                    ctx.expr_class_owner == ClassOwner::Owned;
                const auto slot = ctx.class_receiver_slots.find(receiver);
                if (slot != ctx.class_receiver_slots.end()) {
                    ctx.emitter.mov_mem_r32(
                        mem(Reg::ebp, slot->second), Reg::eax);
                    ctx.emitter.lea_r32_mem(
                        Reg::eax, mem(Reg::ebp, slot->second));
                    ctx.emitter.push_r32(Reg::eax);  // &隐藏槽
                    if (owned_temp) temp_receiver_disp = slot->second;
                } else {
                    // 兜底：调用栈 4B 物化。ABI 仍正确（传 &槽），
                    // 临时对象清理按 backlog；此处只保证栈平衡。
                    ctx.emitter.sub_r32_imm32(Reg::esp, 4);
                    ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);
                    ctx.emitter.mov_r32_r32(Reg::eax, Reg::esp);
                    ctx.emitter.push_r32(Reg::eax);
                    receiver_frame_bytes = 8;
                }
            }
        } else if (ctx.current_class == nullptr ||
                   !ctx.current_class->derived_from(
                       target_class->type_code)) {
            return common::Status::failure(
                "codegen not implemented for class method call without receiver"
                " (target=" + method_display_name(*target) +
                " target_class=" + std::to_string(target_class->type_code) +
                " current_class=" +
                std::to_string(ctx.current_class != nullptr
                                   ? ctx.current_class->type_code
                                   : 0u) +
                " args=" + std::to_string(args.count) +
                " params=" + std::to_string(target->params.count) + ")");
        }
    } else if (receiver != 0) {
        const ast::Method& target_method = ctx.program.methods[target->index];
        // 批 3（G）：目标 owner 是 0x19 窗口程序集、方法没有类 self 时，
        // `窗口_主界面.方法()` 的接收者只是名字限定，不是 self 对象，按
        // 平坦调用发射。ECL 对该形态是否求值接收者没有 OBJ 证据；这里只在
        // 接收者是无副作用的限定表达式（裸变量/字面量）时丢弃，其它形态
        // （调用/运算/属性读写等可能带副作用）明确报错，不猜测求值语义。
        const bool window_assembly =
            (target_method.owner >> 24) == 0x19u;
        // B98：导入模块的隐藏程序集（`__ecmod*`）与普通程序集同属
        // owner 0x09 的平坦程序集，其方法不是类方法。ECL 实测
        // （b98-real-project-blockers §2.2）：源码 `X.方法(a,b)` 的 X 只是
        // 名字限定，目标 thunk 只收 2 个实参并 `ret 8`，receiver 不求值
        // 也不传递。这里的模块方法在绑定后确实没有类布局
        // （target_class==nullptr），伪造 self 会传错 ABI；因此在接收者
        // 无副作用、丢弃后实参个数正好等于形参个数时按平坦调用发射。
        // 带副作用的接收者（调用/运算/属性写等）与类方法仍报错，不在
        // 缺少 ABI 证据时猜测求值语义。
        const bool module_assembly =
            (target_method.owner >> 24) == 0x09u;
        const ast::Expr* receiver_expr =
            ast::expr_at(ctx.program, receiver);
        const bool pure_qualifier =
            receiver_expr != nullptr &&
            (receiver_expr->kind == ast::ExprKind::RefExpr ||
             receiver_expr->kind == ast::ExprKind::Literal);
        const bool flat_qualifier =
            module_assembly && pure_qualifier &&
            args.count == target->params.count;
        if ((window_assembly && pure_qualifier) || flat_qualifier) {
            receiver = 0;  // 丢弃名字限定，继续平坦调用。
        } else {
            const std::string target_name(
                ast::string_at(ctx.program, target_method.name));
            std::string owner_info;
            for (const ast::Assembly& assembly : ctx.program.assemblies) {
                if (assembly.tag != target_method.owner) continue;
                owner_info =
                    " owner_name=" +
                    std::string(ast::string_at(ctx.program, assembly.name)) +
                    " owner_attr=" + std::to_string(assembly.attr) +
                    " owner_base=" + std::to_string(assembly.base);
                break;
            }
            const std::string reason =
                window_assembly
                    ? "receiver of window-assembly method may have side"
                      " effects and cannot be discarded safely"
                    : "receiver is given but user method is not a class"
                      " method";
            return common::Status::failure(
                "codegen: " + reason + " (target=" + target_name + " tag=" +
                std::to_string(target_method.tag) +
                " owner=" + std::to_string(target_method.owner) + owner_info +
                " receiver_expr=" + std::to_string(receiver) + ")");
        }
    }

    // W20c2b：虚调用候选。静态接收者类型为基类时，所有派生类的
    // most-derived 覆盖都可能在运行期命中；对象块 +0 存运行期类编号。
    struct VirtualCandidate {
        const ClassLayout* cls = nullptr;  // 运行期类身份判定（vtable/id）
        const UserMethodTarget* target = nullptr;
    };
    std::vector<VirtualCandidate> virtual_candidates;
    if (target_class != nullptr) {
        const ast::Method& static_method = ctx.program.methods[target->index];
        const auto same_signature = [&ctx,
                                     &static_method](const UserMethodTarget&
                                                         candidate) {
            if (candidate.ret_type != static_method.ret_type) return false;
            if (candidate.params.count != static_method.params.count) {
                return false;
            }
            for (std::uint32_t i = 0; i < static_method.params.count; ++i) {
                const ast::VarDecl& left =
                    ctx.program.vars[static_method.params.begin + i];
                const ast::VarDecl& right =
                    ctx.program.vars[candidate.params.begin + i];
                if (left.type != right.type || left.dims != right.dims ||
                    left.flags != right.flags) {
                    return false;
                }
            }
            return true;
        };
        for (const ClassLayout& candidate_class : ctx.data_layout.classes) {
            if (!candidate_class.derived_from(target_class->type_code)) {
                continue;
            }
            const auto effective = candidate_class.virtual_methods.find(
                static_method.name);
            if (effective == candidate_class.virtual_methods.end() ||
                effective->second == target->tag) {
                continue;
            }
            const UserMethodTarget* override_target =
                find_user_target(ctx, effective->second);
            if (override_target == nullptr) {
                return common::Status::failure(
                    "codegen: unknown virtual override tag " +
                    std::to_string(effective->second) + " for method " +
                    method_display_name(*target));
            }
            if (!override_target->emitted) {
                return common::Status::failure(
                    "codegen: virtual override " +
                    method_display_name(*override_target) +
                    " is not emitted (unreachable or missing body)");
            }
            if (!same_signature(*override_target)) {
                return common::Status::failure(
                    "codegen: override signature mismatch: " +
                    method_display_name(*override_target) + " vs " +
                    method_display_name(*target));
            }
            virtual_candidates.push_back(
                VirtualCandidate{&candidate_class, override_target});
        }
    }

    // 参数类型/修饰校验，并累计实参帧字节数。
    std::vector<ValueType> param_types;
    std::vector<std::uint32_t> param_flags;
    std::vector<bool> param_arrays;
    // 阶段 2c：数组形参的元素紧凑宽度（字节 1/短整数 2/其余 4/8）；
    // 非数组形参占位 0。
    std::vector<std::uint32_t> param_element_sizes;
    // W35a：每个形参实际压栈字节数（用于调用后定位 owned 文本临时实参）。
    std::vector<std::uint32_t> param_actual_bytes;
    // 可空标量/文本参数：值之后额外压 4B 存在标志（ECL ABI）。
    std::vector<bool> param_optional;
    // W20c1b：结构参数（非数组）。实参总是“4B 临时槽地址”，槽内是块指针；
    // 调用后在清理阶段按需释放以 owned 结构返回值充当的临时槽与块。
    std::vector<bool> param_structs;
    std::vector<const StructLayout*> param_struct_layouts;
    // W20c2（本批）：类参数（非数组）。实参总是“调用方 4B 对象指针槽
    // 地址”；以 owned 类返回值充当的临时实参在调用后销毁并释放对象块。
    std::vector<const ClassLayout*> param_classes;
    // W24：窗口/控件/菜单对象形参（8B {窗口对象 TAG, 自身/控件/菜单 TAG}）。
    std::vector<bool> param_objects;
    // ECL 外部 ABI（EPK 派发）：支持库数据类型形参（如 e2ee `网站服务器`）
    // 传调用方 4B 槽地址（引用语义；被调方解引用取对象指针），不是按
    // 整数型传槽值。
    std::vector<bool> param_library_objects;
    // comp_ref：组件型 `参考` 形参（4B 调用方 8B 组件槽地址）。
    std::vector<bool> param_component_refs;
    // R26-C4：成员数组实参的真实 owner=1 槽在形参帧之上的预留区（每槽
    // 一个下标）；0xFFFFFFFF 表示该形参不是成员数组实参。槽不能插在声明
    // 帧内部，否则会挤占后续形参的 [ebp+disp] 偏移。
    std::vector<std::uint32_t> param_member_owner_slot;
    std::uint32_t member_owner_count = 0;
    // R26-C5：数组字面量/省略可空数组的 4B 临时槽与文本/字节集字面量的
    // 指针块都放在形参声明帧之上的 array extra 区；这里记录各形参在区内的
    // 偏移（0xFFFFFFFF = 不需要）。临时槽/块不能内插声明帧，否则会把
    // 索引更大的形参 [ebp+disp] 挤偏（b26-all-array-param.md §3.5）。
    std::vector<std::uint32_t> param_array_temp_off;
    std::vector<std::uint32_t> param_array_inline_off;
    // R27-C3：LinkImage 临时槽的“原始块指针”槽偏移（0xFFFFFFFF = 无）。
    // 调用后当前块 != orig 才释放，跨宿主安全（b27 §4.4c）。
    std::vector<std::uint32_t> param_array_orig_off;
    // 批 66：字节集形参临时槽的“原始 owner 是否 Owned”标志（LinkImage
    // 非 EPK 的比较门控用；0xFFFFFFFF = 无）。1 = 原始块归调用方所有，
    // 调用后无条件释放槽当前值；0 = const/借用，仅当槽值被替换时才释放。
    std::vector<std::uint32_t> param_bin_owned_off;
    std::uint32_t array_extra_bytes = 0;
    // R27-C4（COFF）：结构/类/非左值参考/组件 8B/窗口 8B/属性参考/空槽
    // 的临时值统一放在形参声明帧之上的 temp spill 区 T；这里记录各形参
    // 在 T 区内的偏移（0xFFFFFFFF = 不需要）与 T 区总字节。内存从低到高：
    //   [声明帧 P][member owner M][array extra A][temp spill T][external][link]
    std::vector<std::uint32_t> param_temp_off;
    std::uint32_t temp_extra_bytes = 0;
    // R27-C4/R27-C5：COFF 与 LinkImage/EPK（ECL 外部 4B 帧 + callee-clean
    // `ret N`）都用同一套 temp spill 区 T；两条路径的开关独立，关闭时各自
    // 回退到老的“声明帧内插”。
    const bool temp_spill =
        (is_epk || link_image_abi) ? linkimage_temp_spill_enabled()
                                   : coff_temp_spill_enabled();
    param_types.reserve(target->params.count);
    param_flags.reserve(target->params.count);
    param_arrays.reserve(target->params.count);
    param_element_sizes.reserve(target->params.count);
    param_actual_bytes.reserve(target->params.count);
    param_optional.reserve(target->params.count);
    param_structs.reserve(target->params.count);
    param_struct_layouts.reserve(target->params.count);
    param_classes.reserve(target->params.count);
    param_objects.reserve(target->params.count);
    // 按形参下标标记（其余分支不逐个 push，容量先按形参数固定）。
    param_component_refs.assign(target->params.count, false);
    param_library_objects.assign(target->params.count, false);
    param_member_owner_slot.assign(target->params.count, 0xFFFFFFFFu);
    param_array_temp_off.assign(target->params.count, 0xFFFFFFFFu);
    param_array_inline_off.assign(target->params.count, 0xFFFFFFFFu);
    param_array_orig_off.assign(target->params.count, 0xFFFFFFFFu);
    param_bin_owned_off.assign(target->params.count, 0xFFFFFFFFu);
    param_temp_off.assign(target->params.count, 0xFFFFFFFFu);
    // 批 101：present `通用型` 实参的自然宽度判定（预扫描写入、发射期读）。
    enum class AllPresentValue {
        kNone,
        kValue4,
        kValue8,
        kComponent8,
        kBoxed12,
    };
    std::vector<AllPresentValue> param_all_present(
        target->params.count, AllPresentValue::kNone);
    std::uint32_t call_bytes = 0;
    // G2：EPK 外部 ABI 的数组字面量/空实参需要 4B 临时槽，但该槽必须
    // 位于整个形参帧之上（高于数组槽地址），否则会插入形参偏移。
    // 统一在压参前预留 extra 区（见下方 sub esp, external_extra_bytes）。
    std::uint32_t external_temp_count = 0;
    // R32-C2：EPK 文本数组字面量的 inline 指针块大小（0 = 无）。inline
    // 块与 4B 临时槽共用 external extra 区，但必须排在所有槽之后：发射
    // 期 external_temp_index 按形参降序从 0 递增，而本表按升序记录，若不
    // 分区会与第一个发射的槽重叠（同一字节既是槽又是块）。
    std::vector<std::uint32_t> epk_inline_block_bytes(target->params.count, 0);
    // LinkImage 内部调用模块导出方法时，文本槽地址指向的 4B 临时值同样
    // 放在形参帧之上的 extra 区（与 EPK 派发一致），避免插入形参偏移。
    std::uint32_t link_text_temp_count = 0;
    // R27-C4：预扫描的 temp spill 判定，必须与发射期分支逐一对应。
    // （1）`通用型 参考` 窗口对象：发射期物化 8B {obj,unit} 临时块。
    const auto window_ref_temp_size =
        [&](std::uint32_t index) -> std::uint32_t {
        if (index >= args.count) return 0;
        const ast::VarDecl& decl =
            ctx.program.vars[target->params.begin + index];
        if ((decl.type & ~0x20000000u) != kDtAll) return 0;
        const ast::ExprId id =
            ctx.program.arena.expr_children[args.begin + index];
        const ast::Expr* arg = ast::expr_at(ctx.program, id);
        if (arg == nullptr || arg->kind != ast::ExprKind::RefExpr) return 0;
        const ast::Ref* ref = ast::ref_at(ctx.program, arg->ref);
        if (ref == nullptr ||
            (ref->kind != ast::RefKind::Variable &&
             ref->kind != ast::RefKind::Window)) {
            return 0;
        }
        const WindowVariableRef* window = find_window_ref(ctx, *ref);
        if (window == nullptr || (window->object_tag >> 24) != 0x52u) {
            return 0;
        }
        std::uint32_t unit = window->self_tag;
        if ((unit >> 24) != 0x06u) {
            unit = window_self_tag_for_object(ctx, window->object_tag);
        }
        return (unit >> 24) == 0x06u ? 8u : 0u;
    };
    // （2）控件/窗口属性作参考实参：MReadProperty 结果存 4B 临时槽。
    const auto property_ref_temp_size =
        [&](std::uint32_t index) -> std::uint32_t {
        if (index >= args.count) return 0;
        const ast::ExprId id =
            ctx.program.arena.expr_children[args.begin + index];
        const ast::Expr* arg = ast::expr_at(ctx.program, id);
        if (arg == nullptr || arg->kind != ast::ExprKind::Member) return 0;
        ControlPropertyAccess access;
        bool is_property = false;
        if (!resolve_control_property(ctx, *arg, access, is_property).ok() ||
            !is_property) {
            return 0;
        }
        return 4u;
    };
    // ECL 实测（repro5/repro8，`通用型` 按值形参接收组件）：
    //   组件实参 = 8B {lo=窗口对象 TAG/组件 obj, hi=设计期 unit TAG}，
    //   被调方内联汇编读 [ebp+8]=lo、[ebp+0xc]=hi。窗口/控件/菜单对象
    //   引用与组件型支持库对象（记录集/数据库连接等）都走该口径；
    //   不能按标量 4B 传（旧实现只压低半，hi 为栈残留）。`参考 通用型`
    //   组件形参走既有 4B 地址 + 4B 标志路径，不在此列。
    const auto expr_is_component_value = [&](ast::ExprId id) -> bool {
        const ast::Expr* expr = ast::expr_at(ctx.program, id);
        if (expr == nullptr) return false;
        if (component_ref_type_code(ctx, id).ok()) return true;
        if (auto object = resolve_object_ref_expr(ctx, *expr, 0);
            object.ok()) {
            return object.value().window_tag != 0 &&
                   object.value().unit_tag != 0;
        }
        if (expr->kind == ast::ExprKind::CallExpr) {
            auto code = expression_type_code(ctx, id, 0);
            return code.ok() &&
                   support_object_kind(ctx, code.value()) ==
                       SupportObjectKind::Component;
        }
        return false;
    };
    // 组件值求值到 EAX=lo（窗口对象 TAG / 组件 obj）、EDX=hi（设计期
    // unit TAG）。与 ECL repro5/repro8 的 `push hi; push lo` 一致。
    const auto emit_component_pair_argument =
        [&](ast::ExprId id) -> common::Status {
        const ast::Expr* arg = ast::expr_at(ctx.program, id);
        if (arg == nullptr) {
            return common::Status::failure(
                "codegen: component argument expression is missing");
        }
        // 窗口/控件/菜单静态对象引用：MDATA {窗口对象 TAG, unit TAG}。
        if (auto object = resolve_object_ref_expr(ctx, *arg, 0);
            object.ok()) {
            const ObjectRefInfo& info = object.value();
            if (info.window_tag != 0 && info.unit_tag != 0) {
                ctx.emitter.mov_r32_imm32(Reg::eax, info.window_tag);
                ctx.emitter.mov_r32_imm32(Reg::edx, info.unit_tag);
                return {};
            }
        }
        // 组件型方法/库命令返回：EDX:EAX = {obj,unit}。
        if (arg->kind == ast::ExprKind::CallExpr) {
            return emit_expr(ctx, id, 0);
        }
        if (arg->kind == ast::ExprKind::RefExpr) {
            const ast::Ref* ref = ast::ref_at(ctx.program, arg->ref);
            if (ref == nullptr) {
                return common::Status::failure(
                    "codegen: component argument reference is missing");
            }
            if (const VariableSlot* slot = find_slot(ctx, ref->tag);
                slot != nullptr && slot->is_component) {
                if (slot->is_reference) {
                    ctx.emitter.mov_r32_mem(Reg::ecx,
                                            mem(Reg::ebp, slot->disp));
                    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ecx));
                    ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::ecx, 4));
                } else {
                    ctx.emitter.mov_r32_mem(Reg::eax,
                                            mem(Reg::ebp, slot->disp));
                    ctx.emitter.mov_r32_mem(
                        Reg::edx, mem(Reg::ebp, slot->disp + 4));
                }
                return {};
            }
            if (const DataVariable* data = find_data(ctx, ref->tag);
                data != nullptr && data->is_component) {
                emit_load_data_dword(ctx, *data, 0, Reg::eax);
                emit_load_data_dword(ctx, *data, 4, Reg::edx);
                return {};
            }
            if (const StructField* field = find_self_field(ctx, ref->tag);
                field != nullptr && field->is_component) {
                ctx.emitter.mov_r32_mem(Reg::ecx,
                                        mem(Reg::ebp, ctx.self_disp));
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::ecx));
                ctx.emitter.mov_r32_mem(
                    Reg::eax, mem(Reg::ecx, field->offset));
                ctx.emitter.mov_r32_mem(
                    Reg::edx, mem(Reg::ecx, field->offset + 4));
                return {};
            }
        }
        if (arg->kind == ast::ExprKind::Member ||
            arg->kind == ast::ExprKind::Index) {
            if (auto status =
                    emit_storage_address(ctx, id, Reg::ecx, 0);
                !status.ok()) {
                return status;
            }
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ecx));
            ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::ecx, 4));
            return {};
        }
        return emit_expr(ctx, id, 0);
    };
    // 批 101：present `通用型`（ALL）实参按 ECL 的“实参静态类型自然宽度”
    // 压栈（b99 §3.3/§3.4、b100 样本2、batch65 §0 #2/#3）：
    //   * 整数族/逻辑/字节/短整数/文本/字节集/小数 → 4B value；
    //   * 长整数/双精度/日期 → 8B value（EDX:EAX / 8B double）；
    //   * 窗口/控件/菜单对象、组件型支持库对象 → 8B {obj,unit}；
    //   * 通用型值实参（运行期 {lo,hi,dt}）→ 12B MDATA 原样转发；
    //   * 聚合（变体/对象/结构/类）→ 保持 12B 装箱（ECL 未取证）；
    //   * 可空再 +4B 存在标志，不可空无标志。
    // 省略/显式空 `()` 走 16B 帧（all_frame_arg），不在此表。
    // 预扫描与发射期共用本判定，避免字节数/偏移分叉。
    const auto classify_all_present =
        [&](std::uint32_t index) -> AllPresentValue {
        if (index >= args.count) return AllPresentValue::kNone;
        const ast::VarDecl& decl =
            ctx.program.vars[target->params.begin + index];
        if (decl.dims != 0 || (decl.flags & 8u) != 0) {
            return AllPresentValue::kNone;
        }
        if ((decl.type & ~0x20000000u) != kDtAll) {
            return AllPresentValue::kNone;
        }
        if ((decl.flags & 2u) != 0) {
            // `参考 通用型` 保持既有 4B 指针/12B 槽语义。
            return AllPresentValue::kNone;
        }
        ast::ExprId id =
            ctx.program.arena.expr_children[args.begin + index];
        id = transparent_clone_const_arg(ctx, id);
        // 省略/显式空由 all_frame_arg 分支处理（16B）。
        if (is_empty_literal(ctx, id)) return AllPresentValue::kNone;
        ValueType arg_type = type_of(ctx, id);
        if (auto inferred = infer_expr(ctx, id, 0); inferred.ok()) {
            arg_type = inferred.value();
        }
        // 窗口/控件/菜单对象、组件型支持库对象：ECL 压 8B {lo,hi}。
        if (expr_is_component_value(id)) return AllPresentValue::kComponent8;
        // 通用型值：ECL 压 12B {lo,hi,dt} 原样转发（batch65 §2.1）。
        if (expr_is_all_type(ctx, id)) return AllPresentValue::kBoxed12;
        if (arg_type == ValueType::Variant ||
            arg_type == ValueType::Object ||
            arg_type == ValueType::Struct) {
            return AllPresentValue::kBoxed12;
        }
        auto code = expression_type_code(ctx, id, 0);
        if (code.ok() &&
            (ctx.data_layout.find_struct(code.value()) != nullptr ||
             ctx.data_layout.find_class(code.value()) != nullptr ||
             support_object_kind(ctx, code.value()) !=
                 SupportObjectKind::None)) {
            return AllPresentValue::kBoxed12;
        }
        switch (arg_type) {
            case ValueType::Long:
            case ValueType::Double:
                return AllPresentValue::kValue8;
            case ValueType::Statement:
                // B103：语句型→普通 `通用型` 按 12B MDATA 装箱（lo/hi 原样
                // + dt=条件语句型 0x80000008），与具体实参的装箱路径同宽。
                return AllPresentValue::kBoxed12;
            case ValueType::Text:
            case ValueType::Binary:
            case ValueType::Float:
            case ValueType::Int:
            case ValueType::Bool:
                return AllPresentValue::kValue4;
            default:
                return AllPresentValue::kBoxed12;
        }
    };
    for (std::uint32_t i = 0; i < target->params.count; ++i) {
        const ast::VarDecl& decl =
            ctx.program.vars[target->params.begin + i];
        const bool is_array = decl.dims != 0 || (decl.flags & 8u) != 0;
        param_arrays.push_back(is_array);
        if (is_array) {
            // G3-B：ECL 导出方法的数组形参是外部 4B 帧（只压槽地址），
            // 消费端按 is_epk 分支只压 4B；EPK 方法体由 ECL 编译，同样
            // 按 4B 访问。ecxx 生成的 EPK 导出方法目前仍是内部 8B 帧
            // （G1 已知风险），只影响“ecxx EPK + ecxx 派发”组合。
            // W20c3b：数组参数压 8B —— 调用方数组槽地址 + 调用方所有权
            // 标志地址（后者可为 0）。结构/类元素数组走同一 ABI；元素
            // 布局由声明类型码在两侧按同一 DataLayout 解析。
            const ValueType param_type =
                value_type_from_code(decl.type);
            param_types.push_back(param_type);
            param_flags.push_back(decl.flags);
            param_element_sizes.push_back(
                scalar_type_size(decl.type & ~0x20000000u));
            // G2：ECL 外部用户方法 ABI 的数组形参只占 4B（数组槽地址），
            // 没有 ecxx 内部的“所有权标志地址”隐藏实参。
            call_bytes += (is_epk || link_image_abi) ? 4u : 8u;
            // 可空数组形参（`数组 可空`）：追加 4B 存在标志（callee
            // `是否为空` 读取）。内部 ABI 标志在隐藏所有权标志之后；
            // 批 86（C86-1）LinkImage ABI 只有 4B 槽地址 + 4B 存在标志。
            // B132：EPK 外部派发与 LinkImage 同口径，同样压 4B 存在标志
            // （`link_image_cleanup_bytes` 与被调方 `ret N` 都已计入）。
            const bool array_optional = (decl.flags & 4u) != 0;
            if (array_optional) call_bytes += 4u;
            // 数组字面量/省略实参需要额外 4B 临时槽（emit_push_array_temp_slot）。
            bool needs_temp = true;
            // R26-C4：成员数组实参需要 4B 真实 owner 槽（恒写 1）。槽放在
            // 形参帧之上统一预留的 extra 区，不能插在声明帧内部（会挤占
            // 后续形参的 [ebp+disp]）；这里只决定预留区大小并记录槽下标。
            // 预扫描阶段用 resolve_array_ref 判定，不能只在发射 lambda 里加。
            bool member_array_arg = false;
            std::uint32_t inline_block = 0;
            if (i < args.count) {
                const ast::ExprId id =
                    ctx.program.arena.expr_children[args.begin + i];
                const ast::Expr* arg = ast::expr_at(ctx.program, id);
                if (!is_empty_literal(ctx, id) && arg != nullptr &&
                    arg->kind != ast::ExprKind::Array) {
                    needs_temp = false;
                    if (auto resolved = resolve_array_ref(ctx, *arg);
                        resolved.ok() && resolved.value().is_member) {
                        member_array_arg = true;
                    }
                }
                // 文本/字节集元素数组字面量需在调用帧内构造指针块；
                // 块字节计入该形参的实参帧（call 后随 add esp 一起清理）。
                if (arg != nullptr &&
                    arg->kind == ast::ExprKind::Array &&
                    (param_type == ValueType::Text ||
                     param_type == ValueType::Binary)) {
                    inline_block = array_literal_pointer_block_size(*arg);
                }
            }
            if (is_epk) {
                if (inline_block != 0) {
                    if (param_type == ValueType::Binary) {
                        // R32-C2：ECL 源码本身不接受字节集数组字面量实参
                        // （10040/10044），只支持文本数组字面量。保持拒绝，
                        // 不实现字节集数组 inline 块。
                        return common::Status::failure(
                            "codegen: ECL 10044：不能将文本型数组转换到"
                            "字节集数组（方法 " +
                            method_display_name(*target) + "）");
                    }
                    // R32-C2：文本数组字面量的 inline 指针块放进 external
                    // extra 区（复用 LinkImage 已验证的“形参帧之上静态块”
                    // 布局），不内插形参帧；偏移在所有临时槽之后统一分配。
                    epk_inline_block_bytes[i] = inline_block;
                }
                if (needs_temp) ++external_temp_count;
                // 形参帧含 4B 数组槽地址；`数组 可空` 再追加 4B 存在标志
                // （与 LinkImage/ECL 外部帧及 link_image_cleanup_bytes、
                // 被调方 `ret N` 同口径）。临时槽在 extra 区。
                param_actual_bytes.push_back(
                    4u + (array_optional ? 4u : 0u));
            } else if (link_image_abi) {
                if (linkimage_array_temp_extra_enabled()) {
                    // R27-C3：物理压栈只有 4B 槽地址；临时槽（+ orig 副本）
                    // 与 inline 指针块都放进 array extra 区，静态偏移写入。
                    if (needs_temp) {
                        param_array_temp_off[i] = array_extra_bytes;
                        array_extra_bytes += 4u;
                        // 原始块指针副本，供调用后比较门控。
                        param_array_orig_off[i] = array_extra_bytes;
                        array_extra_bytes += 4u;
                    }
                    if (inline_block != 0) {
                        param_array_inline_off[i] = array_extra_bytes;
                        array_extra_bytes += inline_block;
                    }
                    param_actual_bytes.push_back(
                        4u + (array_optional ? 4u : 0u));
                } else {
                    // 旧行为：临时槽内插声明帧（会把后续形参挤偏，仅 bisect）。
                    call_bytes += inline_block;
                    param_actual_bytes.push_back(
                        (needs_temp ? 8u : 4u) + inline_block +
                        (array_optional ? 4u : 0u));
                }
            } else {
                // R26-C5：临时槽与文本/字节集 inline 块放进形参帧之上的
                // array extra 区（不计入声明帧宽度），声明帧恒为 8B
                // （+可空标志 4B）。区域字节统一计入 call_bytes（随
                // add esp,call_bytes 清理）。
                if (needs_temp) {
                    param_array_temp_off[i] = array_extra_bytes;
                    array_extra_bytes += 4u;
                }
                if (inline_block != 0) {
                    param_array_inline_off[i] = array_extra_bytes;
                    array_extra_bytes += inline_block;
                }
                // R26-C4：成员数组 owner 槽在形参帧之上的 extra 区，占 4B
                // 调用帧字节（随 add esp,call_bytes 清理），但不属于该形参
                // 的声明帧宽度，故不计入 param_actual_bytes。
                if (member_array_arg) {
                    param_member_owner_slot[i] = member_owner_count++;
                    call_bytes += 4u;
                }
                param_actual_bytes.push_back(8u + (array_optional ? 4u : 0u));
            }
            param_optional.push_back(false);
            param_structs.push_back(false);
            param_struct_layouts.push_back(nullptr);
            param_classes.push_back(nullptr);
            param_objects.push_back(false);
            continue;
        }
        if (is_window_unit_param_type(ctx, decl.type)) {
            // W24：窗口/控件/菜单对象形参，ECL OBJ 实测压 8B：
            // {lo=窗口对象 TAG, hi=窗口自身/控件/菜单 TAG}。
            param_types.push_back(ValueType::Int);
            param_flags.push_back(decl.flags);
            param_element_sizes.push_back(0);
            param_structs.push_back(false);
            param_struct_layouts.push_back(nullptr);
            param_classes.push_back(nullptr);
            // comp_ref：组件型 `参考` 形参压 4B 调用方 8B 组件槽地址。
            const bool component_ref = (decl.flags & 2u) != 0;
            param_objects.push_back(!component_ref);
            if (component_ref) param_component_refs[i] = true;
            // 可空对象参数：8B {lo,hi} 之前再压 4B 存在标志（ECL ABI）。
            const bool object_optional = (decl.flags & 4u) != 0;
            std::uint32_t frame =
                (component_ref ? 4u : 8u) + (object_optional ? 4u : 0u);
            // comp_ref：调用结果（物化 EDX:EAX）与省略/空实参（清零）都需要
            // 调用方 8B 组件槽临时，压其地址（docs/reference/
            // n6-n7-ownership-plan.md §2.1）。R27-C4：COFF 下临时 8B 放进
            // 形参声明帧之上的 temp spill 区（不计入声明帧宽度）；旧行为
            // （LinkImage/EPK/回退开关）仍计入本次调用帧。
            if (component_ref && component_ref_arg_needs_temp(ctx, args, i)) {
                if (temp_spill) {
                    param_temp_off[i] = temp_extra_bytes;
                    temp_extra_bytes += 8u;
                } else {
                    frame += 8u;
                }
            }
            call_bytes += frame;
            param_actual_bytes.push_back(frame);
            param_optional.push_back(object_optional);
            continue;
        }
        if (const ClassLayout* klass =
                ctx.data_layout.find_class(decl.type);
            klass != nullptr) {
            // W20c2（本批）：类参数压“调用方 4B 对象指针槽地址”。变量/
            // 成员/数组元素实参直接压其槽地址（引用语义，可写回调用方）；
            // 类返回值临时实参需额外 4B 临时槽（形参 8B：槽 + 地址），
            // 调用后销毁临时对象。
            param_types.push_back(ValueType::Int);
            param_flags.push_back(decl.flags);
            param_element_sizes.push_back(0);
            param_structs.push_back(false);
            param_struct_layouts.push_back(nullptr);
            param_classes.push_back(klass);
            param_objects.push_back(false);
            const bool class_optional = (decl.flags & 4u) != 0;
            call_bytes += 4 + (class_optional ? 4u : 0u);
            bool direct = false;
            if (i < args.count) {
                const ast::ExprId id =
                    ctx.program.arena.expr_children[args.begin + i];
                const ast::Expr* arg = ast::expr_at(ctx.program, id);
                direct = arg != nullptr && !is_empty_literal(ctx, id) &&
                         (arg->kind == ast::ExprKind::RefExpr ||
                          arg->kind == ast::ExprKind::Member ||
                          arg->kind == ast::ExprKind::Index);
            }
            if (temp_spill && !direct) {
                param_temp_off[i] = temp_extra_bytes;
                temp_extra_bytes += 4u;
            }
            // R27-C4：COFF temp spill 下声明帧恒为 4B（+可空标志），临时槽
            // 不再计入 param_actual_bytes（否则清理偏移/高位和错位）。
            param_actual_bytes.push_back(
                (temp_spill ? 4u : (direct ? 4u : 8u)) +
                (class_optional ? 4u : 0u));
            param_optional.push_back(class_optional);
            continue;
        }
        if (const StructLayout* structure =
                ctx.data_layout.find_struct(decl.type);
            structure != nullptr) {
            // W20c1b：ECL 结构参数 ABI —— 压栈的是“4B 槽地址”，槽内是
            // 结构块指针。阶段 3：变量/成员/数组元素实参直接压其槽地址
            //（被调方整值赋值可写回调用方槽）；只有结构返回值临时块需要
            // 额外 4B 临时槽（形参 8B：临时槽 + 地址）。
            bool direct = false;
            if (i < args.count) {
                const ast::ExprId id =
                    ctx.program.arena.expr_children[args.begin + i];
                const ast::Expr* arg = ast::expr_at(ctx.program, id);
                direct = arg != nullptr &&
                         (arg->kind == ast::ExprKind::RefExpr ||
                          arg->kind == ast::ExprKind::Member ||
                          arg->kind == ast::ExprKind::Index);
            }
            param_types.push_back(ValueType::Struct);
            param_flags.push_back(decl.flags);
            param_element_sizes.push_back(0);
            param_structs.push_back(true);
            param_struct_layouts.push_back(structure);
            param_classes.push_back(nullptr);
            param_objects.push_back(false);
            // 4B 地址在此计入；非 direct 的 4B 临时槽由
            // emit_push_struct_temp_slot 追加。
            const bool struct_optional = (decl.flags & 4u) != 0;
            call_bytes += 4 + (struct_optional ? 4u : 0u);
            if (temp_spill && !direct) {
                param_temp_off[i] = temp_extra_bytes;
                temp_extra_bytes += 4u;
            }
            // R27-C4：COFF temp spill 下声明帧恒为 4B（+可空标志）。
            param_actual_bytes.push_back(
                (temp_spill ? 4u : (direct ? 4u : 8u)) +
                (struct_optional ? 4u : 0u));
            param_optional.push_back(struct_optional);
            continue;
        }
        if (is_epk && !param_arrays[i]) {
            // ECL 外部 ABI：支持库数据类型形参（非组件/元素/枚举/结构/类，
            // 如 e2ee `网站服务器`、`存取列表`）传调用方 4B 槽地址（引用
            // 语义）；EPK 被调方（ECL 编译）经 `[ebp+n]` 槽地址解引用取
            // 对象指针。ecxx 旧实现按整数型传槽值（对象指针），被调方再
            // 解引用得到垃圾 → `全局_连接池.创建(http服务器,…)` 崩在
            // e2ee 内部（e2ee_request_CacheProxy_CacheGetList）。
            const std::uint32_t lib_code = decl.type & ~0x20000000u;
            const std::uint32_t lib_high = (lib_code >> 16) & 0xFFFFu;
            if ((lib_code & 0x80000000u) == 0 && lib_high >= 2u &&
                lib_high < 0x8000u && lib_high != 0x41u &&
                lib_high != 0x49u &&
                support_object_kind(ctx, lib_code) ==
                    SupportObjectKind::None) {
                param_types.push_back(ValueType::Int);
                param_flags.push_back(decl.flags);
                param_element_sizes.push_back(0);
                param_structs.push_back(false);
                param_struct_layouts.push_back(nullptr);
                param_classes.push_back(nullptr);
                param_objects.push_back(false);
                param_library_objects[i] = true;
                const bool lib_optional = (decl.flags & 4u) != 0;
                bool direct = false;
                if (i < args.count) {
                    const ast::ExprId id =
                        ctx.program.arena.expr_children[args.begin + i];
                    const ast::Expr* arg = ast::expr_at(ctx.program, id);
                    direct = arg != nullptr && !is_empty_literal(ctx, id) &&
                             (arg->kind == ast::ExprKind::RefExpr ||
                              arg->kind == ast::ExprKind::Member ||
                              arg->kind == ast::ExprKind::Index);
                }
                call_bytes += 4 + (lib_optional ? 4u : 0u);
                if (temp_spill && !direct) {
                    param_temp_off[i] = temp_extra_bytes;
                    temp_extra_bytes += 4u;
                }
                param_actual_bytes.push_back(
                    (temp_spill ? 4u : (direct ? 4u : 8u)) +
                    (lib_optional ? 4u : 0u));
                param_optional.push_back(lib_optional);
                continue;
            }
        }
        const ValueType type = value_type_from_code(decl.type);
        // G3-B：ECL 导出方法的文本形参是“调用方 4B 文本槽地址”（被调方
        // 经 `[ebp+n]` 再解引用，赋值会写回槽）。EPK 派发时为每个非参考
        // 文本实参预留一个 extra 临时槽（位于形参帧之上）。
        // ECL 外部 ABI 下文本形参（含 `参考`，其语义与普通文本形参同为
        // 槽地址）都需要一个 4B 临时值槽。
        // C39-2：文本形参统一走“调用方 4B 槽地址”ABI。EPK/LinkImage 导出
        // 的临时槽放 external 区（每个文本形参一个）；普通 COFF/LinkImage
        // 非导出实参放 temp spill 区（仅非左值实参需要，见下）。
        if (type == ValueType::Text || type == ValueType::Binary) {
            // 批 66：字节集形参与文本同构，EPK/模块导出的右值/省略实参同样
            // 需要 4B 临时槽。预扫描对所有字节集形参各计一个（左值不用，
            // 多预留无害，与文本一致）。
            if (is_epk) {
                ++external_temp_count;
            } else if (target_module_export || module_slot_abi) {
                ++link_text_temp_count;
            }
        }
        param_types.push_back(type);
        param_flags.push_back(decl.flags);
        param_element_sizes.push_back(0);
        param_structs.push_back(false);
        param_struct_layouts.push_back(nullptr);
        param_classes.push_back(nullptr);
        param_objects.push_back(false);
        // W20c3a：参考参数只压 4B 地址（double 参考同样是指针）。
        // 变体型形参复用参考 ABI（ECL：调用方 4B 槽地址）；`参考 变体型`
        // 与普通 `变体型` 等价。
        const bool is_reference_param =
            (decl.flags & 2u) != 0 || type == ValueType::Variant;
        // 批 68：普通 `通用型` 形参占 12B MDATA；`参考 通用型` 仍 4B 指针。
        const bool all_param = !legacy_all_target &&
                               (decl.type & ~0x20000000u) == kDtAll;
        const std::uint32_t bytes =
            is_reference_param ? 4u
                               : (all_param ? 12u : value_type_size(type));
        // 可空参数：值之后再加 4B 存在标志（ECL ABI）。参考参数同样适用
        // （tmp/b3b2/probe-opt：`参考 可空` 整数参数）。
        const bool optional = (decl.flags & 4u) != 0;
        // 批 99b/100：可空 `通用型`（ALL）形参的「省略实参」与「显式空
        // `()`」在 ECL 中同形，调用方压 16B：`push 0`（存在标志）+
        // `push [ebp+0]` + `push [ebp-4]` + `push [ebp-8]`
        // （b99 §2.3 0x40d6；b99-all-omitted-16b.md 样本2 四形态）。
        //   * 普通 ALL 目标：声明帧本就是 12B + 可空标志 4B = 16B，
        //     只改变帧内容（调用方栈垃圾 vs 旧零 MDATA），字节数不变；
        //   * legacy ALL 目标（含 `置入代码` 的私有 COM 派发器）：callee
        //     帧仍是 4B 值 + 4B 标志，省略/空从旧 8B 升到 16B（+8B），
        //     由调用方按 cdecl / `add esp,remaining` 清理（LinkImage 下由
        //     link_callee_cleanup 扣掉 `ret` 只清 4B 的部分）。
        // 判定必须与发射期逐字段等价（is_reference ⇔ flags&2、
        // optional ⇔ flags&4、形参声明同源）：尤其 `!param_arrays[i]`
        // 与发射期 `!param_arrays[i]` 一致。数组形参在上方 `is_array`
        // 分支已 `continue`（走 4B 槽地址 + 可空标志的数组 ABI），本就
        // 到不了这里；这里显式排除，防止后续调整分支顺序后预扫描多计
        // 8B 而发射期不压，导致调用方 `add esp,remaining` 失衡。
        bool all_frame_arg = false;
        if (!is_reference_param && !param_arrays[i] && optional &&
            (decl.type & ~0x20000000u) == kDtAll) {
            if (i >= args.count) {
                all_frame_arg = true;
            } else {
                const ast::ExprId arg_id =
                    ctx.program.arena.expr_children[args.begin + i];
                all_frame_arg = is_empty_literal(ctx, arg_id);
            }
        }
        const bool legacy_frame_all = legacy_all_target && all_frame_arg;
        std::uint32_t actual_bytes =
            bytes + (optional ? 4u : 0u) + (legacy_frame_all ? 8u : 0u);
        // 批 101：present `通用型` 按实参静态类型压自然宽度。判定与发射期
        // 共用 classify_all_present（省略/显式空已由 all_frame_arg 处理，
        // 分类返回 kNone → 保持上面的 16B 口径）。
        param_all_present[i] = classify_all_present(i);
        if (i < args.count) {
            switch (param_all_present[i]) {
                case AllPresentValue::kValue4:
                    actual_bytes = 4u + (optional ? 4u : 0u);
                    break;
                case AllPresentValue::kValue8:
                    actual_bytes = 8u + (optional ? 4u : 0u);
                    break;
                case AllPresentValue::kComponent8:
                    actual_bytes = 8u + (optional ? 4u : 0u);
                    break;
                case AllPresentValue::kBoxed12:
                    // legacy 目标（手写机器码扫描 4B 值 + 4B 标志）对
                    // ALL 值/聚合实参保持旧 4B；普通目标压 12B MDATA。
                    if (!legacy_all_target) {
                        actual_bytes = 12u + (optional ? 4u : 0u);
                    }
                    break;
                case AllPresentValue::kNone:
                    break;
            }
        }
        call_bytes += actual_bytes;
        // R27-C4：非左值参考 / 窗口参考 / 属性参考的临时槽在 COFF 下放进
        // 形参声明帧之上的 temp spill 区。判定顺序必须与发射期一致：
        // 窗口 8B → 空值(不建槽) → 非左值(4/8B) → 左值属性(4B)。
        if (temp_spill && is_reference_param && type != ValueType::Text &&
            i < args.count) {
            const ast::ExprId arg_id =
                ctx.program.arena.expr_children[args.begin + i];
            const ast::Expr* arg = ast::expr_at(ctx.program, arg_id);
            if (arg != nullptr && !is_empty_literal(ctx, arg_id)) {
                std::uint32_t temp_size = window_ref_temp_size(i);
                bool nonlvalue_temp = false;
                if (temp_size == 0) {
                    if (all_param) {
                        // 批 68：`参考 通用型` 的 ALL 左值直接传其 12B 槽
                        // 地址；具体类型实参（含左值）必须装箱到 12B 临时
                        // 槽（不复刻 ECL 的越界读 dt 缺陷）。
                        const bool arg_all =
                            expr_is_all_type(ctx, arg_id);
                        if (arg_all && ast::value_cat(ctx.program, arg_id) ==
                                           ast::ValueCat::LValue) {
                            temp_size = 0;
                        } else {
                            nonlvalue_temp = true;
                            temp_size = 12u;
                        }
                    } else if (ast::value_cat(ctx.program, arg_id) !=
                               ast::ValueCat::LValue) {
                        nonlvalue_temp = true;
                        temp_size = (type == ValueType::Double ||
                                     type == ValueType::Long ||
                                     type == ValueType::Statement)
                                        ? 8u
                                        : 4u;
                    } else {
                        temp_size = property_ref_temp_size(i);
                    }
                }
                if (temp_size != 0) {
                    param_temp_off[i] = temp_extra_bytes;
                    temp_extra_bytes += temp_size;
                    // R27-C5：LinkImage 的 `参考 文本型/字节集` 非左值临时块
                    // 在调用后按“槽当前值 vs 原始块指针”比较门控释放
                    // （LinkImage help 向量无 HeapValidate）。原始指针另存
                    // 4B。EPK 外部派发在 COFF consumer 内，可走 safe free，
                    // 不需要 orig 槽。
                    if (nonlvalue_temp && link_image_abi && !is_epk &&
                        (type == ValueType::Text ||
                         type == ValueType::Binary)) {
                        param_array_orig_off[i] = temp_extra_bytes;
                        temp_extra_bytes += 4u;
                    }
                }
            }
        }
        // 批 59：省略带 `参考` 的可空形参时，ECL 在调用方物化一个清零
        // 临时槽并压槽地址；被调方可能无条件按参考写入（zyJson `创建`
        // 的 `参考 可空` 错误码/位置就是如此），传 NULL 会 SIGSEGV。
        // 槽大小：标量 4B；双精度/长整数 8B（tmp/rG-ref ECL OBJ 0xd0-0x104
        // 对 8B 槽连续清零两次，被调方 `mov [ebx]`/`mov [ebx+4]`）。
        // EPK/模块导出走 external 区（与省略文本一致），其余走 temp spill
        // 区；关闭 temp spill 的旧开关由发射期内插回退。
        if (is_reference_param && type != ValueType::Text && optional &&
            (i >= args.count ||
             is_empty_literal(
                 ctx, ctx.program.arena.expr_children[args.begin + i]))) {
            const std::uint32_t slot_size =
                all_param ? 12u
                          : ((type == ValueType::Double ||
                              type == ValueType::Long ||
                              type == ValueType::Statement)
                                 ? 8u
                                 : 4u);
            if (text_external_region) {
                if (is_epk) {
                    external_temp_count += slot_size / 4u;
                } else {
                    link_text_temp_count += slot_size / 4u;
                }
            } else if (temp_spill) {
                param_temp_off[i] = temp_extra_bytes;
                temp_extra_bytes += slot_size;
            }
        }
        // C39-2：普通 COFF/非模块 LinkImage 的文本临时槽（4B，content=值）。
        // 左值实参直接传调用方槽地址，不需要临时槽；字面量/调用结果/ALL/
        // 空/省略需要物化 0 或值的 4B 槽。判定必须与发射期完全一致。
        if (type == ValueType::Text && !text_external_region &&
            temp_spill && param_temp_off[i] == 0xFFFFFFFFu) {
            bool lvalue = false;
            if (i < args.count) {
                const ast::ExprId arg_id =
                    ctx.program.arena.expr_children[args.begin + i];
                const ast::ExprId text_id =
                    unwrap_text_arg_lvalue(ctx, arg_id);
                lvalue = !is_empty_literal(ctx, text_id) &&
                         text_lvalue_slot_arg(ctx, text_id);
            }
            if (!lvalue) {
                param_temp_off[i] = temp_extra_bytes;
                temp_extra_bytes += 4u;
            }
        }
        // 批 66：普通 COFF/非模块 LinkImage 的字节集临时槽（4B，content=
        // 块指针）。与文本同构：左值传调用方槽地址（无需临时槽）；右值/
        // 字面量/ALL/空/省略需要物化 0 或值的 4B 槽。判定必须与发射期
        // 完全一致（662 透明解包 + bin_lvalue_slot_arg）。
        if (type == ValueType::Binary) {
            bool lvalue = false;
            if (i < args.count) {
                ast::ExprId arg_id =
                    ctx.program.arena.expr_children[args.begin + i];
                arg_id = transparent_clone_const_arg(ctx, arg_id);
                lvalue = bin_lvalue_slot_arg(ctx, arg_id);
            }
            if (!lvalue) {
                if (!text_external_region && temp_spill &&
                    param_temp_off[i] == 0xFFFFFFFFu) {
                    param_temp_off[i] = temp_extra_bytes;
                    temp_extra_bytes += 4u;
                }
                // R27-C5 模式：LinkImage 非 EPK 另存原始块指针 + owned 标志，
                // 供调用后比较门控（orig 槽 + 4B 标志；见清理段）。
                if (link_image_abi && !is_epk && temp_spill) {
                    if (param_array_orig_off[i] == 0xFFFFFFFFu) {
                        param_array_orig_off[i] = temp_extra_bytes;
                        temp_extra_bytes += 4u;
                    }
                    if (param_bin_owned_off[i] == 0xFFFFFFFFu) {
                        param_bin_owned_off[i] = temp_extra_bytes;
                        temp_extra_bytes += 4u;
                    }
                }
            }
        }
        param_actual_bytes.push_back(actual_bytes);
        param_optional.push_back(optional);
    }

    // R32-C2：EPK external 区布局 = [全部 4B 临时槽][文本数组字面量 inline
    // 指针块]。发射期槽按降序从 external_temp_index=0 起分配，落在
    // [0, slots*4)；inline 块从 slots*4 起按形参升序排布，二者不重叠。
    if (is_epk) {
        std::uint32_t inline_off = external_temp_count * 4u;
        for (std::uint32_t i = 0; i < target->params.count; ++i) {
            const std::uint32_t bytes = epk_inline_block_bytes[i];
            if (bytes == 0) continue;
            param_array_inline_off[i] = inline_off;
            inline_off += bytes;
        }
        external_temp_count = inline_off / 4u;
    }

    // G2：EPK/导出方法文本或数组临时槽 extra 区字节数（位于形参帧之上、
    // 预留保存槽之下）。内存从低到高：[声明帧 P][M][A][T][external][link]，
    // 因此 external 区的静态偏移必须叠加 M+A+T。
    const std::uint32_t external_extra_bytes =
        is_epk ? external_temp_count * 4u : link_text_temp_count * 4u;
    // R26-C5/R27-C4：数组字面量临时槽/inline 块与 temp spill 区整体计入
    // 调用帧（区域内每个槽/块已按字节累计）；声明帧宽度里不含它们。
    call_bytes += array_extra_bytes + temp_extra_bytes;
    // 形参 i 的高位（已先压栈）实参字节和：临时槽地址 =
    // 当前 esp + higher_param_bytes + temp_index*4。
    std::vector<std::uint32_t> epk_higher_param_bytes(
        target->params.count + 1, 0);
    if (is_epk || link_text_temp_count != 0 || member_owner_count != 0 ||
        array_extra_bytes != 0 || temp_extra_bytes != 0) {
        for (std::uint32_t i = target->params.count; i-- > 0;) {
            epk_higher_param_bytes[i] =
                epk_higher_param_bytes[i + 1] + param_actual_bytes[i];
        }
    }

    // W35a：以 owned 临时文本作为实参的形参下标（调用后由调用方释放）。
    std::vector<std::uint32_t> owned_text_param_indices;
    // LinkImage 内部调用模块导出方法：owned 文本实参经 extra 区 4B 槽
    // 传递，调用后需先读槽内最终指针再释放。
    std::vector<std::uint32_t> slot_text_param_indices;
    // 批 66：以 4B 临时槽传递的字节集实参（右值/字面量/ALL/空/省略）。
    // 调用后与文本同构：读“槽当前值”（被调方可能已写回新块）再释放；
    // 不再按调用前压入的旧指针释放（owned_bin 旧路径已删除）。
    std::vector<std::uint32_t> slot_bin_param_indices;
    // R27-C4：以非左值临时串/字节集充当 `参考 文本型/字节集` 实参的形参
    // 下标。槽内是调用方拥有的临时块；调用后（返回值保存之后）按当前槽
    // 值门控释放（只放块）。ECL OBJ 同样在调用后 MFree 槽内当前值。
    std::vector<std::uint32_t> ref_text_temp_indices;
    std::vector<std::uint32_t> ref_bin_temp_indices;
    // 批 68：普通 ALL 形参实参帧里的 12B MDATA。若实参是 owned ALL 值
    // （库/方法返回的文本/字节集临时）或具体文本/字节集装箱产生的 owned
    // 块，调用后按运行期 dt 释放（被调方只借用）。
    std::vector<std::uint32_t> owned_all_param_indices;
    // B106 缺陷 B：普通 `通用型` 形参实参为 owned 变体型临时块（方法返回）。
    // 被调方只借用该 4B 块指针，调用后由调用方 VariantClear+MFree 释放。
    // 与 owned_all_param_indices 分立：后者按 dt 只释放文本/字节集。
    std::vector<std::uint32_t> owned_all_variant_indices;
    // 批 101：普通 ALL 形参以 4B 原值（文本/字节集指针）传递的 owned
    // 临时实参；调用后直接释放（静态类型已知，不需要读 dt）。
    // second=true 表示字节集块，false 表示文本。
    std::vector<std::pair<std::uint32_t, bool>> owned_all_scalar_indices;
    // 批 68：`参考 通用型` 装箱的 12B 临时槽（同上，按槽内 dt 释放）。
    std::vector<std::uint32_t> ref_all_temp_indices;
    // B106 缺陷 C：`参考 通用型` 的 owned 变体型临时实参。变体型走
    // all_ref_aggregate 通用非左值路径，临时槽内放 4B 16B VARIANT 块指针；
    // 不按 dt 分派，调用后对槽内块直接 VariantClear+MFree。
    std::vector<std::uint32_t> ref_all_variant_temp_indices;
    // R27-C5：LinkImage 的同类临时块用“槽当前值 vs 原始块指针”比较门控
    // （LinkImage help 向量无 HeapValidate），单独登记。
    std::vector<std::uint32_t> link_ref_text_temp_indices;
    std::vector<std::uint32_t> link_ref_bin_temp_indices;
    // 批 3i：以 owned Variant 临时块作为实参的形参下标。
    std::vector<std::uint32_t> owned_variant_param_indices;
    // W20c1b：以“结构返回值临时块”作为实参的形参下标（调用后销毁并释放）。
    std::vector<std::uint32_t> owned_struct_param_indices;
    // W20c2（本批）：以“owned 类对象临时槽”作为实参的形参下标。
    std::vector<std::uint32_t> owned_class_param_indices;
    // W24：以“控件/窗口属性值临时槽”作为参考实参的形参下标（仅文本属性
    // 需要调用后释放 MReadProperty 返回的临时串）。
    std::vector<std::uint32_t> ref_text_property_indices;
    // R26-C5：以数组字面量/省略可空数组临时槽作为实参的形参下标。调用后
    // 对槽内“当前块”按 HeapValidate 门控释放（只放块、不碰元素）。
    // R27-C3：EPK 外部派发复用该表（COFF consumer 可用 safe free）；LinkImage
    // 内部调用另用 link_array_temp_param_indices（比较 orig 门控 + help+0x20）。
    std::vector<std::uint32_t> array_temp_param_indices;
    std::vector<std::uint32_t> link_array_temp_param_indices;

    // G1.6：LinkImage ABI 下被调方法用 `ret N` 清理形参槽。调用方在调用后
    // 仍需读取部分实参槽（owned 临时文本/字节集/结构/类、参考属性临时串），
    // 但 `ret N` 会把最低地址的 N 字节参数帧弹掉。这里在实参帧上方预留
    // 每形参一个 4B 保存槽，调用前把需要清理的指针复制进去；`ret N` 不会
    // 触及这些槽，调用后从这里读取即可。
    // G2：EPK 导出方法同样是 ECL callee-clean `ret N`；即使当前 COFF
    // 调用 ABI，派发调用也复用 LinkImage 的实参帧/保存槽逻辑。
    const bool callee_clean_abi =
        ctx.options.call_abi == CallAbi::kLinkImage || is_epk;
    std::uint32_t link_callee_cleanup = 0;
    if (callee_clean_abi && target->index < ctx.program.methods.size()) {
        link_callee_cleanup = link_image_cleanup_bytes(
            ctx, ctx.program.methods[target->index],
            target_class != nullptr);
    }
    const std::uint32_t link_reserve_bytes =
        callee_clean_abi
            ? static_cast<std::uint32_t>(target->params.count) * 4u
            : 0u;
    if (link_reserve_bytes != 0) {
        ctx.emitter.sub_r32_imm32(Reg::esp, link_reserve_bytes);
    }
    // 数组临时槽放在预留保存槽与形参帧之间（高地址侧），目标方法只看到
    // 形参帧的 N 字节，不会破坏后续形参偏移。
    if (external_extra_bytes != 0) {
        ctx.emitter.sub_r32_imm32(Reg::esp, external_extra_bytes);
    }
    // R27-C4：temp spill 区 T 位于 external extra 之下、array extra 之上
    // （内存从低到高 [P][M][A][T][external][link]）。临时值按静态偏移写入
    // 此区，不再 sub esp 内插声明帧。
    if (temp_extra_bytes != 0) {
        ctx.emitter.sub_r32_imm32(Reg::esp, temp_extra_bytes);
    }
    // R26-C5：数组字面量/省略可空数组的 4B 临时槽与文本/字节集字面量
    // inline 块统一预留在形参声明帧之上（低地址侧、紧贴 external extra）。
    // 内插声明帧会挤偏索引更大的形参 [ebp+disp]（p_lit_mix：3,1 vs 3,3000）。
    if (array_extra_bytes != 0) {
        ctx.emitter.sub_r32_imm32(Reg::esp, array_extra_bytes);
    }
    // R26-C4：成员数组的真实 owner=1 槽统一预留在形参声明帧之上（低地址
    // 侧、紧贴形参帧，与 external extra 区同法）。槽不能插在声明帧内部：
    // 被调方按声明宽度固定 [ebp+disp] 访问后续形参，内插会挤占其偏移。
    // 分配顺序：array extra（高）→ member owner（低），这样 member owner
    // 槽相对 esp 的偏移不变（沿用 R26-C4 的地址公式），array extra 的
    // 地址公式叠加 member_owner_bytes。
    const std::uint32_t member_owner_bytes = member_owner_count * 4u;
    if (member_owner_bytes != 0) {
        ctx.emitter.sub_r32_imm32(Reg::esp, member_owner_bytes);
    }
    // R26-C5：array extra 区某槽/块相对“当前 esp（压本形参前）”的偏移：
    //   higher（已压的高位形参字节和）+ member owner 区 + 区内偏移。
    const auto array_extra_offset = [member_owner_bytes](
                                        std::uint32_t higher,
                                        std::uint32_t inner) {
        return static_cast<std::int32_t>(higher + member_owner_bytes + inner);
    };
    // R27-C4：temp spill 区 T 在 array extra 之上（更高地址）。槽相对
    // “压本形参前 esp”的偏移 = 已压高位形参声明宽度 + M + A + 区内偏移。
    const auto temp_spill_offset = [member_owner_bytes, array_extra_bytes](
                                       std::uint32_t higher,
                                       std::uint32_t inner) {
        return static_cast<std::int32_t>(higher + member_owner_bytes +
                                         array_extra_bytes + inner);
    };
    // 当前形参已压入的额外字节（可空存在标志在类型处理前先压 4B）。
    const auto temp_spill_offset_here = [&](std::uint32_t index) {
        return temp_spill_offset(
            epk_higher_param_bytes[index + 1] +
                (param_optional[index] ? 4u : 0u),
            param_temp_off[index]);
    };
    std::vector<std::uint32_t> link_slot_of_param;
    std::vector<std::uint32_t> link_param_prefix;
    std::uint32_t link_hidden_base = 0;
    std::uint32_t external_temp_index = 0;
    // 批 59：省略或显式空值（`()`）的可空 `参考` 形参 —— 物化一个清零
    // 临时槽并压槽地址，禁止传 NULL（被调方按参考无条件写入）。
    // ECL 两种形态相同：省略（tmp/rG-ref/cons/refcons_ecl.obj 0xd0-0x104）
    // 与显式空（tmp/rG-ref/empty/empty2_ecl.obj 0xf2-0x106）都先
    // `mov [slot],0; push 0(标志); lea [slot]; push 地址`。
    // 槽大小与类型一致：双精度/长整数 8B（被调方写 [ebx]/[ebx+4]），
    // 其余标量 4B。槽位置：EPK/模块导出 external 区；其余 temp spill 区；
    // 关闭 temp spill 时内插调用帧回退。
    const auto push_zero_ref_slot = [&](std::uint32_t index,
                                        std::uint32_t slot_size) {
        if (text_external_region) {
            const std::int32_t off = static_cast<std::int32_t>(
                epk_higher_param_bytes[index + 1] +
                (param_optional[index] ? 4u : 0u) + array_extra_bytes +
                member_owner_bytes + temp_extra_bytes +
                external_temp_index * 4u);
            ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::esp, off));
            ctx.emitter.mov_mem_imm32(mem(Reg::edx), 0);
            if (slot_size >= 8) {
                ctx.emitter.mov_mem_imm32(mem(Reg::edx, 4), 0);
            }
            if (slot_size >= 12) {
                ctx.emitter.mov_mem_imm32(mem(Reg::edx, 8), 0);
            }
            ctx.emitter.push_r32(Reg::edx);
            external_temp_index += slot_size / 4u;
        } else if (temp_spill && index < param_temp_off.size() &&
                   param_temp_off[index] != 0xFFFFFFFFu) {
            const std::int32_t off = temp_spill_offset_here(index);
            ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::esp, off));
            ctx.emitter.mov_mem_imm32(mem(Reg::edx), 0);
            if (slot_size >= 8) {
                ctx.emitter.mov_mem_imm32(mem(Reg::edx, 4), 0);
            }
            if (slot_size >= 12) {
                ctx.emitter.mov_mem_imm32(mem(Reg::edx, 8), 0);
            }
            ctx.emitter.push_r32(Reg::edx);
        } else {
            // 关闭 temp spill 的兼容路径：内插调用帧清零槽。
            ctx.emitter.sub_r32_imm32(Reg::esp, slot_size);
            ctx.emitter.mov_mem_imm32(mem(Reg::esp), 0);
            if (slot_size >= 8) {
                ctx.emitter.mov_mem_imm32(mem(Reg::esp, 4), 0);
            }
            if (slot_size >= 12) {
                ctx.emitter.mov_mem_imm32(mem(Reg::esp, 8), 0);
            }
            ctx.emitter.mov_r32_r32(Reg::eax, Reg::esp);
            ctx.emitter.push_r32(Reg::eax);
            call_bytes += slot_size;
        }
    };
    // 批 66：把 eax 中的字节集块写入按 ECL ABI 物化的 4B 槽并压槽地址
    // （文本槽路径的字节集同构版）。`owned` = 原始块归调用方所有，供
    // LinkImage 非 EPK 的调用后比较门控；const/借用写 0。槽内的原值
    // （orig）与 owned 标志在压槽地址之前写入，偏移相对当前 esp。
    const auto push_bin_temp_slot = [&](std::uint32_t index,
                                        bool owned) -> common::Status {
        const std::uint32_t higher =
            epk_higher_param_bytes[index + 1] +
            (param_optional[index] ? 4u : 0u);
        if (link_image_abi && !is_epk && temp_spill &&
            index < param_array_orig_off.size() &&
            param_array_orig_off[index] != 0xFFFFFFFFu) {
            const std::int32_t orig_off = temp_spill_offset(
                higher, param_array_orig_off[index]);
            ctx.emitter.lea_r32_mem(Reg::ecx, mem(Reg::esp, orig_off));
            ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
            if (param_bin_owned_off[index] != 0xFFFFFFFFu) {
                const std::int32_t owned_off = temp_spill_offset(
                    higher, param_bin_owned_off[index]);
                ctx.emitter.lea_r32_mem(Reg::ecx,
                                        mem(Reg::esp, owned_off));
                ctx.emitter.mov_mem_imm32(mem(Reg::ecx), owned ? 1u : 0u);
            }
        }
        if (text_external_region) {
            emit_push_array_temp_slot_external(
                ctx, true,
                higher + array_extra_bytes + member_owner_bytes +
                    temp_extra_bytes,
                external_temp_index++);
        } else {
            if (!temp_spill || param_temp_off[index] == 0xFFFFFFFFu) {
                return common::Status::failure(
                    "codegen: 字节集临时槽需要 COFF temp spill"
                    "（ECXX_COFF_TEMP_SPILL/ECXX_LINKIMAGE_TEMP_SPILL"
                    " 需为 1）");
            }
            const std::int32_t off = temp_spill_offset_here(index);
            ctx.emitter.lea_r32_mem(Reg::ecx, mem(Reg::esp, off));
            ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
            ctx.emitter.push_r32(Reg::ecx);
        }
        slot_bin_param_indices.push_back(index);
        return {};
    };

    // 批 101：present `通用型` 实参按 ECL 形态求值并压值（不含存在标志，
    // 标志已在循环顶部压入）。调用前完成求值；文本/字节集直接压指针
    // （ECL 的 ALL 实参不是“槽地址”ABI），长整数/双精度压 8B。
    const auto emit_all_present_value =
        [&](ast::ExprId id, ValueType arg_type) -> common::Status {
        if (auto status = emit_expr(ctx, id, 0); !status.ok()) return status;
        switch (arg_type) {
            case ValueType::Long:
                emit_value_to_long(ctx, type_of(ctx, id));
                ctx.emitter.push_r32(Reg::edx);  // hi
                ctx.emitter.push_r32(Reg::eax);  // lo
                break;
            case ValueType::Double:
                emit_value_to_double(ctx, type_of(ctx, id));
                ctx.emitter.sub_r32_imm32(Reg::esp, 8);
                ctx.emitter.fstp_mem64(mem(Reg::esp));
                break;
            case ValueType::Float:
                emit_value_to_float(ctx, type_of(ctx, id));
                ctx.emitter.push_r32(Reg::eax);
                break;
            case ValueType::Text:
            case ValueType::Binary:
                // ECL 直接压文本/字节集块指针。
                ctx.emitter.push_r32(Reg::eax);
                break;
            default:
                emit_value_to_int(ctx, type_of(ctx, id));
                ctx.emitter.push_r32(Reg::eax);
                break;
        }
        return {};
    };

    // 从右向左求值/压栈（与 ABI 的 cdecl 压栈顺序一致）。
    for (std::uint32_t i = target->params.count; i-- > 0;) {
        const ValueType param_type = param_types[i];
        // 变体型形参复用参考 ABI（与 build_layout/预扫描同口径）。
        const bool is_reference = (param_flags[i] & 2u) != 0 ||
                                  param_type == ValueType::Variant;
        // 批 68：普通 `通用型` 形参（12B MDATA）。数组形参走独立 ABI；
        // legacy 目标（手写机器码扫描形参帧）保持旧 4B 传参。
        const bool param_all =
            !legacy_all_target && !param_arrays[i] &&
            (ctx.program.vars[target->params.begin + i].type &
             ~0x20000000u) == kDtAll;
        // 批 99b/100：可空 `通用型`（ALL）的「省略实参」与「显式空 `()`」
        // 都走 ECL 16B 帧（b99 §2.3：push 0; push [ebp+0]; push [ebp-4];
        // push [ebp-8]）。必须与预扫描 `all_frame_arg` 逐字段等价：
        // is_reference ⇔ flags&2、可空 ⇔ flags&4、ALL 判定同源、排除数组。
        bool all_frame_arg = false;
        if (!is_reference && !param_arrays[i] &&
            (param_flags[i] & 4u) != 0 &&
            (ctx.program.vars[target->params.begin + i].type &
             ~0x20000000u) == kDtAll) {
            if (i >= args.count) {
                all_frame_arg = true;
            } else {
                all_frame_arg = is_empty_literal(
                    ctx, ctx.program.arena.expr_children[args.begin + i]);
            }
        }
        const bool legacy_omitted_all = legacy_all_target && all_frame_arg;
        // N6-A：组件型 `参考` 形参需要调用方 8B 组件槽临时（调用结果 /
        // 省略 / 显式空值）时，先在可空标志**之前**预留该临时：
        // ECL ABI 的声明帧是 [4B 槽地址][4B 存在标志]，callee 读
        // [ebp+8]=地址、[ebp+0xC]=标志（tmp/n6-n7/p_optcomp2/ecl4.dis
        // 0x123-0x168）；临时槽必须位于声明帧之上（更高地址），否则会
        // 把标志挤到 [ebp+0x10]。省略/空实参先清零，调用结果稍后物化。
        const bool component_temp =
            param_component_refs[i] &&
            component_ref_arg_needs_temp(ctx, args, i);
        // R27-C4：COFF 下 8B 组件槽临时在 temp spill 区（静态偏移），不再
        // 内插声明帧；先清零，调用结果稍后物化。component_store_off 是
        // “当前形参可空标志压栈之后”的相对偏移（压地址/写值时使用）。
        std::int32_t component_store_off = param_optional[i] ? 4 : 0;
        if (component_temp) {
            if (temp_spill) {
                component_store_off = temp_spill_offset_here(i);
                ctx.emitter.lea_r32_mem(
                    Reg::edx,
                    mem(Reg::esp,
                        temp_spill_offset(
                            epk_higher_param_bytes[i + 1],
                            param_temp_off[i])));
                ctx.emitter.mov_mem_imm32(mem(Reg::edx), 0);
                ctx.emitter.mov_mem_imm32(mem(Reg::edx, 4), 0);
            } else {
                ctx.emitter.sub_r32_imm32(Reg::esp, 8);
                ctx.emitter.mov_mem_imm32(mem(Reg::esp), 0);
                ctx.emitter.mov_mem_imm32(mem(Reg::esp, 4), 0);
            }
        }
        // 可空标量/文本参数：先压 4B 存在标志（值在高地址一侧），再压值。
        // 省略实参或显式空值（`()`）标志为 0；否则为 1。
        if (param_optional[i]) {
            bool provided = i < args.count;
            if (provided) {
                provided = !is_empty_literal(
                    ctx, ctx.program.arena.expr_children[args.begin + i]);
            }
            if (all_frame_arg) {
                // 批 99b/100：ECL 省略/显式空 ALL 帧的首 dword 是
                // `push 0`（6A 00），不是 ecxx 通用的 `68 00 00 00 00`。
                ctx.emitter.push_imm8(0);
            } else if (param_all_present[i] != AllPresentValue::kNone) {
                // 批 101：present ALL 实参的存在标志与 ECL 同形：`6A 01`
                // （b100 样本2 / b99 §3.3 消费者）。
                ctx.emitter.push_imm8(provided ? 1u : 0u);
            } else {
                ctx.emitter.push_imm32(provided ? 1u : 0u);
            }
        }
        if (param_component_refs[i]) {
            // comp_ref：组件型 `参考` 形参 —— 只压 4B 调用方 8B 组件槽
            // 地址。实参本身是组件型参考形参时，emit_lvalue_address 转发
            // 其槽内地址（链式参考）。
            // N6-A：省略/显式空实参同样传地址 —— 指向清零的 8B 调用帧
            // 临时（ECL OBJ tmp/n6-n7/p_optcomp3/ecl.dis 0x9-0x1D：
            // `mov [ebp-8],0; mov [ebp-4],0; push 0(标志); lea eax,[ebp-8];
            // push eax`），被调方解引用得到 {0,0}；传 NULL 会让被调方崩溃。
            // 临时槽已在上方预留；若压过可空标志，它在 esp+4 处。
            // R27-C4：COFF 下槽在 temp spill 区（静态偏移），旧行为仍在
            // 声明帧内 esp+0/+4。
            const auto push_component_temp = [&ctx, component_store_off]() {
                ctx.emitter.lea_r32_mem(
                    Reg::eax,
                    mem(Reg::esp, component_store_off));
                ctx.emitter.push_r32(Reg::eax);
            };
            if (i >= args.count) {
                if ((param_flags[i] & 4u) == 0) {
                    return common::Status::failure(
                        "codegen: too few arguments for method " +
                        method_display_name(*target) + " (expected " +
                        std::to_string(target->params.count) + ", got " +
                        std::to_string(args.count) + ")");
                }
                push_component_temp();
                continue;
            }
            const ast::ExprId id =
                ctx.program.arena.expr_children[args.begin + i];
            if (is_empty_literal(ctx, id)) {
                push_component_temp();
                continue;
            }
            const ast::Expr* arg = ast::expr_at(ctx.program, id);
            if (arg != nullptr && arg->kind == ast::ExprKind::CallExpr) {
                // ECL 实测（component-return-remaining.md §2.2、
                // n6-n7-ownership-plan.md §2.1）：调用结果先物化到调用方
                // 隐藏 8B 帧临时 {obj,unit}，压临时地址（4B）；被调方 4B
                // 槽解引用一次。不 clone/转移/释放。可空形参同样适用：
                // 存在标志已在循环顶部按“实参已提供”压 1。
                const ast::VarDecl& param =
                    ctx.program.vars[target->params.begin + i];
                const std::uint32_t expected =
                    param.type & ~0x20000000u;
                auto code = expression_type_code(ctx, id, 0);
                if (!code.ok()) return code.status();
                const std::uint32_t actual =
                    code.value() & ~0x20000000u;
                if (actual != expected) {
                    return common::Status::failure(
                        "codegen: ECL_10044: 组件参考形参类型不匹配（方法 " +
                        method_display_name(*target) + " 参数 " +
                        std::to_string(i + 1) + "：形参 " +
                        tag_hex(expected) + "，实参 " + tag_hex(actual) +
                        "）");
                }
                if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                    return status;
                }
                // EDX:EAX = {obj,unit} → 预留的 8B 临时 → push 临时地址。
                ctx.emitter.mov_mem_r32(
                    mem(Reg::esp, component_store_off), Reg::eax);
                ctx.emitter.mov_mem_r32(
                    mem(Reg::esp, component_store_off + 4), Reg::edx);
                push_component_temp();
                continue;
            }
            // 窗口/控件/菜单对象引用作组件型 `参考` 实参：ECL 在调用方
            // 物化 8B 组件槽 {lo=窗口对象 TAG 0x52…, hi=自身/控件 TAG
            // 0x06…/0x16…}，再压槽地址（docs/reference/
            // ref-window-param-abi.md；tmp/refabi_ecl.epk code+0x1C..0x2F：
            // `mov edx,unit; mov eax,obj; mov [ebp-8],eax; mov [ebp-4],edx;
            // lea eax,[ebp-8]; push eax`）。对象表达式不是变量，不能像
            // 普通左值那样直接取槽地址；临时块已由预扫描按
            // component_ref_arg_needs_temp 预留（temp spill 区 / 调用帧）。
            if (arg != nullptr &&
                (arg->kind == ast::ExprKind::RefExpr ||
                 arg->kind == ast::ExprKind::Member)) {
                auto object = resolve_object_ref_expr(ctx, *arg, 0);
                if (object.ok()) {
                    const ObjectRefInfo& info = object.value();
                    ctx.emitter.lea_r32_mem(
                        Reg::edx, mem(Reg::esp, component_store_off));
                    ctx.emitter.mov_mem_imm32(mem(Reg::edx),
                                              info.window_tag);
                    ctx.emitter.mov_mem_imm32(mem(Reg::edx, 4),
                                              info.unit_tag);
                    push_component_temp();
                    continue;
                }
            }
            if (auto status = emit_lvalue_address(ctx, id, Reg::eax);
                !status.ok()) {
                return status;
            }
            ctx.emitter.push_r32(Reg::eax);
            continue;
        }
        if (param_objects[i]) {
            // W24：窗口/控件/菜单对象形参（8B）。ECL 从右向左先压 hi
            // （自身/控件/菜单 TAG）、再压 lo（窗口对象 TAG）。
            if (i >= args.count) {
                if ((param_flags[i] & 4u) == 0) {
                    return common::Status::failure(
                        "codegen: too few arguments for method " +
                        method_display_name(*target) + " (expected " +
                        std::to_string(target->params.count) + ", got " +
                        std::to_string(args.count) + ")");
                }
                ctx.emitter.push_imm32(0);
                ctx.emitter.push_imm32(0);
                continue;
            }
            const ast::ExprId id =
                ctx.program.arena.expr_children[args.begin + i];
            if (is_empty_literal(ctx, id)) {
                ctx.emitter.push_imm32(0);
                ctx.emitter.push_imm32(0);
                continue;
            }
            const ast::Expr* arg = ast::expr_at(ctx.program, id);
            if (arg == nullptr) {
                return common::Status::failure(
                    "codegen: object parameter argument is missing");
            }
            auto object = resolve_object_ref_expr(ctx, *arg, 0);
            if (object.ok()) {
                const ObjectRefInfo& info = object.value();
                if (detail::linkimage_diag_enabled()) {
                    detail::linkimage_diag(
                        "epkarg method=%s arg=%u window=0x%08X unit=0x%08X%s",
                        std::string(
                            ast::string_at(ctx.program, ctx.method.name))
                            .c_str(),
                        i, info.window_tag, info.unit_tag,
                        (info.window_tag == 0 || info.unit_tag == 0)
                            ? " NULL_COMPONENT_TAG"
                            : "");
                }
                ctx.emitter.push_imm32(info.unit_tag);
                ctx.emitter.push_imm32(info.window_tag);
                continue;
            }
            // ECL 1.2.5.7 实测（tmp/r-rest/win_getunit）：取标记组件/
            // 取事件组件/取所找到组件 作为任意表达式返回 8B 组件值；对象
            // 实参位置从运行时三值 {obj=eax, unit=edx, typeCode=ecx} 取
            // obj/unit，并按形参声明类型做调用点运行期类型检查。
            if (arg->kind == ast::ExprKind::CallExpr) {
                const ast::Ref* call_ref =
                    ast::ref_at(ctx.program, arg->ref);
                if (call_ref != nullptr &&
                    is_unit_result_command(ctx, *call_ref)) {
                    if (auto status = emit_call_expr(ctx, *arg);
                        !status.ok()) {
                        return status;
                    }
                    const ast::VarDecl& param =
                        ctx.program.vars[target->params.begin + i];
                    const std::uint32_t expected =
                        param.type & ~0x20000000u;
                    // ECL 8B 对象实参约定：先压 hi(unit)、再压 lo(obj)，
                    // 被调方 [ebp+8]=obj、[ebp+0xc]=unit
                    // （tmp/r-unblocked/comp_arg2/ecl.dis 0x216-0x21c）。
                    // 先压栈保存三值，MReportError 可能改写 eax/edx/ecx。
                    ctx.emitter.push_r32(Reg::edx);  // hi/unit 先压
                    ctx.emitter.push_r32(Reg::eax);  // lo/obj 后压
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
                    continue;
                }
            }
            // R21-R3 Fix C：按值组件对象实参（组件字段/数组元素/变量/
            // self 字段）在静态类型已知时必须与形参声明类型精确相等；
            // ECL 实测 `接收编辑框(组合框字段)` 报
            // `错误(10044): 不能将“组合框”数据转换到“编辑框”数据。`
            // （tmp/r21-r3/probe8）。只收紧紧组件对象形参，不把普通
            // 整数/文本/窗口 TAG 实参卷进来。
            {
                const ast::VarDecl& param =
                    ctx.program.vars[target->params.begin + i];
                const std::uint32_t expected =
                    param.type & ~0x20000000u;
                if ((arg->kind == ast::ExprKind::Member ||
                     arg->kind == ast::ExprKind::Index ||
                     arg->kind == ast::ExprKind::RefExpr) &&
                    support_object_kind(ctx, expected) ==
                        SupportObjectKind::Component) {
                    auto code = expression_type_code(ctx, id, 0);
                    if (code.ok()) {
                        const std::uint32_t actual =
                            code.value() & ~0x20000000u;
                        if (actual != 0 && actual != expected) {
                            return common::Status::failure(
                                "codegen: ECL_10044: 组件对象形参类型不匹配"
                                "（形参 " + tag_hex(expected) + "，实参 " +
                                tag_hex(actual) + "）");
                        }
                    }
                }
            }
            // 组件型对象数组元素/组件字段按值传 8B {obj,unit}：从元素
            //（或字段）8B 槽地址读取，先压 unit 再压 obj（ECL 实测）。
            if (arg->kind == ast::ExprKind::Index ||
                arg->kind == ast::ExprKind::Member) {
                auto code = expression_type_code(ctx, id, 0);
                if (code.ok() &&
                    support_object_kind(ctx, code.value()) ==
                        SupportObjectKind::Component) {
                    if (auto status = emit_storage_address(
                            ctx, id, Reg::edx, 0);
                        !status.ok()) {
                        return status;
                    }
                    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::edx, 4));
                    ctx.emitter.push_r32(Reg::ecx);
                    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::edx));
                    ctx.emitter.push_r32(Reg::ecx);
                    continue;
                }
            }
            // 对象形参转发：把当前方法自己的对象形参槽原样传给下层。
            if (arg->kind == ast::ExprKind::RefExpr) {
                const ast::Ref* ref =
                    ast::ref_at(ctx.program, arg->ref);
                const VariableSlot* slot =
                    ref != nullptr ? find_slot(ctx, ref->tag) : nullptr;
                if (slot != nullptr && slot->is_object_param) {
                    ctx.emitter.mov_r32_mem(
                        Reg::ecx, mem(Reg::ebp, slot->disp + 4));
                    ctx.emitter.push_r32(Reg::ecx);
                    ctx.emitter.mov_r32_mem(
                        Reg::ecx, mem(Reg::ebp, slot->disp));
                    ctx.emitter.push_r32(Reg::ecx);
                    continue;
                }
                // 组件型支持库对象（记录集等）按值传 8B {obj, unit}。
                // comp_ref：组件型参考形参槽内是调用方 8B 槽地址，先取
                // 地址再读两半（转发为按值对象实参）。
                if (slot != nullptr && slot->is_component) {
                    if (slot->is_reference) {
                        ctx.emitter.mov_r32_mem(
                            Reg::edx, mem(Reg::ebp, slot->disp));
                        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::edx, 4));
                        ctx.emitter.push_r32(Reg::ecx);
                        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::edx));
                        ctx.emitter.push_r32(Reg::ecx);
                        continue;
                    }
                    ctx.emitter.mov_r32_mem(
                        Reg::ecx, mem(Reg::ebp, slot->disp + 4));
                    ctx.emitter.push_r32(Reg::ecx);
                    ctx.emitter.mov_r32_mem(
                        Reg::ecx, mem(Reg::ebp, slot->disp));
                    ctx.emitter.push_r32(Reg::ecx);
                    continue;
                }
                if (ref != nullptr) {
                    if (const DataVariable* data = find_data(ctx, ref->tag);
                        data != nullptr && data->is_component) {
                        emit_load_data_dword(ctx, *data, 4, Reg::ecx);
                        ctx.emitter.push_r32(Reg::ecx);
                        emit_load_data_dword(ctx, *data, 0, Reg::ecx);
                        ctx.emitter.push_r32(Reg::ecx);
                        continue;
                    }
                }
            }
            // 组件型支持库对象（LDT_WIN_UNIT 类型：数据库连接/记录集等）
            // 的类成员/结构字段以裸 RefExpr 出现时，同样按 8B {obj,unit}
            // 槽地址取值。局部变量/参数/全局成员已在上方分支处理，这里
            // 兜底 self 字段（类方法内未限定成员名）等存储左值。
            if (arg->kind == ast::ExprKind::RefExpr ||
                arg->kind == ast::ExprKind::Index ||
                arg->kind == ast::ExprKind::Member) {
                auto code = expression_type_code(ctx, id, 0);
                if (code.ok() &&
                    support_object_kind(ctx, code.value()) ==
                        SupportObjectKind::Component) {
                    if (auto status = emit_storage_address(
                            ctx, id, Reg::edx, 0);
                        !status.ok()) {
                        return status;
                    }
                    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::edx, 4));
                    ctx.emitter.push_r32(Reg::ecx);
                    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::edx));
                    ctx.emitter.push_r32(Reg::ecx);
                    continue;
                }
            }
            // 用户方法返回组件型支持库对象作为按值对象实参（ECL OBJ 实测，
            // vC/out-C）：EDX:EAX = {obj,unit}，先压 unit、后压 obj。
            if (arg->kind == ast::ExprKind::CallExpr) {
                const std::uint32_t expected =
                    ctx.program.vars[target->params.begin + i].type &
                    ~0x20000000u;
                if (type_is_support_component(ctx, expected)) {
                    auto code = expression_type_code(ctx, id, 0);
                    if (code.ok() &&
                        (code.value() & ~0x20000000u) != expected) {
                        return common::Status::failure(
                            "codegen: 组件型实参类型不匹配（形参 0x" +
                            tag_hex(expected) + "，实参 0x" +
                            tag_hex(code.value() & ~0x20000000u) + "）");
                    }
                    if (auto status = emit_expr(ctx, id, 0);
                        !status.ok()) {
                        return status;
                    }
                    ctx.emitter.push_r32(Reg::edx);  // 先压 unit
                    ctx.emitter.push_r32(Reg::eax);  // 后压 obj
                    continue;
                }
            }
            return common::Status::failure(
                "codegen: object parameter " + std::to_string(i) +
                " of method " + method_display_name(*target) +
                " requires a window/control/menu object argument");
        }
        if (param_arrays[i]) {
            // W20c3b：数组实参。实参必须是数组变量/成员或数组字面量；
            // 省略/空值（可空）传一个内容为 0 的临时槽地址（空数组）。
            // 形参占 8B：先压调用方所有权标志地址，再压数组槽地址；
            // `数组 可空` 再压 4B 存在标志（位于声明帧最高 4B）。
            const bool array_optional = (param_flags[i] & 4u) != 0;
            const ast::VarDecl& array_decl =
                ctx.program.vars[target->params.begin + i];
            const std::uint32_t array_element_code =
                array_decl.type & ~0x20000000u;
            const StructLayout* param_element_struct =
                ctx.data_layout.find_struct(array_element_code);
            const ClassLayout* param_element_class =
                ctx.data_layout.find_class(array_element_code);
            // 非成员数组：owner 槽已有长驻地址（参数读调用方槽、全局读
            // .data、局部 lea 栈槽）。成员数组的 owner=1 槽在形参帧之上的
            // 预留区，由调用点单独写 1 并压槽地址（见下方 is_member 分支）。
            const auto push_array_owner = [&ctx](const ArrayRef& ref) {
                if (ref.is_param) {
                    ctx.emitter.mov_r32_mem(
                        Reg::ecx,
                        mem(Reg::ebp, ref.slot.array_owner_disp));
                    ctx.emitter.push_r32(Reg::ecx);
                } else if (ref.is_global) {
                    emit_data_address(ctx, *ref.data,
                                      ref.data->array_owned_offset, Reg::ecx);
                    ctx.emitter.push_r32(Reg::ecx);
                } else {
                    ctx.emitter.lea_r32_mem(
                        Reg::ecx,
                        mem(Reg::ebp, ref.slot.array_owned_disp));
                    ctx.emitter.push_r32(Reg::ecx);
                }
            };
            if (i >= args.count) {
                if ((param_flags[i] & 4u) == 0) {
                    return common::Status::failure(
                        "codegen: too few arguments for method " +
                        method_display_name(*target) + " (expected " +
                        std::to_string(target->params.count) + ", got " +
                        std::to_string(args.count) + ")");
                }
                if (is_epk) {
                    // R27-C3：记录该临时槽在 external extra 区内的偏移，
                    // 调用后按“当前块”safe free（宿主导出的堆块）。
                    // 可空数组：省略实参 → 存在标志 0（先压标志、后压槽；
                    // 与 LinkImage/ECL 外部帧一致）。
                    if (array_optional) ctx.emitter.push_imm32(0);
                    param_array_temp_off[i] = external_temp_index * 4u;
                    emit_push_array_temp_slot_external(
                        ctx, false,
                        epk_higher_param_bytes[i + 1] + temp_extra_bytes +
                            (array_optional ? 4u : 0u),
                        external_temp_index++);
                    if (linkimage_array_temp_free_enabled()) {
                        array_temp_param_indices.push_back(i);
                    }
                } else if (link_image_abi) {
                    // 可空数组：省略实参 → 存在标志 0（先压标志、后压槽）。
                    if (linkimage_array_temp_extra_enabled()) {
                        if (array_optional) ctx.emitter.push_imm32(0);
                        const std::uint32_t higher_here =
                            epk_higher_param_bytes[i + 1] +
                            (array_optional ? 4u : 0u);
                        emit_push_array_temp_slot_link_image_at(
                            ctx, false,
                            array_extra_offset(higher_here,
                                               param_array_temp_off[i]),
                            array_extra_offset(higher_here,
                                               param_array_orig_off[i]));
                        if (linkimage_array_temp_free_enabled()) {
                            link_array_temp_param_indices.push_back(i);
                        }
                    } else {
                        emit_push_array_temp_slot_link_image(
                            ctx, false, call_bytes, array_optional, false);
                    }
                } else {
                    emit_push_array_temp_slot(
                        ctx, false,
                        array_extra_offset(epk_higher_param_bytes[i + 1],
                                           param_array_temp_off[i]),
                        array_optional, false);
                    array_temp_param_indices.push_back(i);
                }
                continue;
            }
            const ast::ExprId id =
                ctx.program.arena.expr_children[args.begin + i];
            if (is_empty_literal(ctx, id)) {
                if (is_epk) {
                    // R27-C3：记录该临时槽在 external extra 区内的偏移，
                    // 调用后按“当前块”safe free（宿主导出的堆块）。
                    // 显式空值 `()` = 未提供：存在标志 0（先压标志、后压槽）。
                    if (array_optional) ctx.emitter.push_imm32(0);
                    param_array_temp_off[i] = external_temp_index * 4u;
                    emit_push_array_temp_slot_external(
                        ctx, false,
                        epk_higher_param_bytes[i + 1] + temp_extra_bytes +
                            (array_optional ? 4u : 0u),
                        external_temp_index++);
                    if (linkimage_array_temp_free_enabled()) {
                        array_temp_param_indices.push_back(i);
                    }
                } else if (link_image_abi) {
                    // 显式空值 `()` = 未提供：存在标志 0。
                    if (linkimage_array_temp_extra_enabled()) {
                        if (array_optional) ctx.emitter.push_imm32(0);
                        const std::uint32_t higher_here =
                            epk_higher_param_bytes[i + 1] +
                            (array_optional ? 4u : 0u);
                        emit_push_array_temp_slot_link_image_at(
                            ctx, false,
                            array_extra_offset(higher_here,
                                               param_array_temp_off[i]),
                            array_extra_offset(higher_here,
                                               param_array_orig_off[i]));
                        if (linkimage_array_temp_free_enabled()) {
                            link_array_temp_param_indices.push_back(i);
                        }
                    } else {
                        emit_push_array_temp_slot_link_image(
                            ctx, false, call_bytes, array_optional, false);
                    }
                } else {
                    emit_push_array_temp_slot(
                        ctx, false,
                        array_extra_offset(epk_higher_param_bytes[i + 1],
                                           param_array_temp_off[i]),
                        array_optional, false);
                    array_temp_param_indices.push_back(i);
                }
                continue;
            }
            const ast::Expr* arg = ast::expr_at(ctx.program, id);
            if (arg == nullptr) {
                return common::Status::failure(
                    "codegen: array parameter argument is missing");
            }
            if (arg->kind == ast::ExprKind::Array) {
                // 结构/类元素数组没有“元素块指针”字面量语法；ECL 同样
                // 不接受数组字面量作为结构/类数组实参。
                if (param_element_struct != nullptr ||
                    param_element_class != nullptr) {
                    return common::Status::failure(
                        "codegen: array parameter " + std::to_string(i) +
                        " of method " + method_display_name(*target) +
                        " 是结构/类元素数组，不接受数组字面量实参");
                }
                // 字面量按形参元素类型发射（不再要求字面量默认 Int）。
                auto compatible =
                    array_literal_matches(ctx, *arg, param_type);
                if (!compatible.ok()) return compatible.status();
                if (!compatible.value()) {
                    return common::Status::failure(
                        "codegen: array parameter " + std::to_string(i) +
                        " of method " + method_display_name(*target) +
                        " has element type mismatch");
                }
                if (param_type == ValueType::Text ||
                    param_type == ValueType::Binary) {
                    const std::uint32_t block_bytes =
                        array_literal_pointer_block_size(*arg);
                    if (is_epk) {
                        // R32-C2：inline 指针块写在 external extra 区，静态
                        // 偏移 = 已压高位形参 + M/A/T + 区内偏移；不执行
                        // sub esp（否则会挤偏后续形参的 [ebp+disp]）。
                        if (param_array_inline_off[i] == 0xFFFFFFFFu) {
                            return common::Status::failure(
                                "codegen: EPK 数组字面量 inline 块未在预扫描"
                                "预留（方法 " +
                                method_display_name(*target) + "）");
                        }
                        if (auto status = emit_array_literal_pointer_block_at(
                                ctx, *arg, param_type, block_bytes,
                                static_cast<std::int32_t>(
                                    epk_higher_param_bytes[i + 1] +
                                    temp_extra_bytes + array_extra_bytes +
                                    member_owner_bytes +
                                    param_array_inline_off[i]));
                            !status.ok()) {
                            return status;
                        }
                    } else if (!link_image_abi ||
                               linkimage_array_temp_extra_enabled()) {
                        // R26-C5/R27-C3：指针块写进形参帧之上的 array extra
                        // 区（COFF 与 LinkImage 同款；EPK 走上面的
                        // external 区）。
                        if (auto status = emit_array_literal_pointer_block_at(
                                ctx, *arg, param_type, block_bytes,
                                array_extra_offset(
                                    epk_higher_param_bytes[i + 1],
                                    param_array_inline_off[i]));
                            !status.ok()) {
                            return status;
                        }
                    } else if (auto status = emit_array_literal_pointer_block(
                                   ctx, *arg, param_type, block_bytes);
                               !status.ok()) {
                        return status;
                    }
                } else if (auto status = emit_array_static_block(
                               ctx, *arg, param_type,
                               param_element_sizes[i]);
                           !status.ok()) {
                    return status;
                }
                if (is_epk) {
                    // 数组字面量实参存在：存在标志 1（先压标志、后压槽）。
                    if (array_optional) ctx.emitter.push_imm32(1);
                    param_array_temp_off[i] = external_temp_index * 4u;
                    emit_push_array_temp_slot_external(
                        ctx, true,
                        epk_higher_param_bytes[i + 1] + temp_extra_bytes +
                            (array_optional ? 4u : 0u),
                        external_temp_index++);
                    if (linkimage_array_temp_free_enabled()) {
                        array_temp_param_indices.push_back(i);
                    }
                } else if (link_image_abi) {
                    // 数组字面量实参存在：存在标志 1。
                    if (linkimage_array_temp_extra_enabled()) {
                        if (array_optional) ctx.emitter.push_imm32(1);
                        const std::uint32_t higher_here =
                            epk_higher_param_bytes[i + 1] +
                            (array_optional ? 4u : 0u);
                        emit_push_array_temp_slot_link_image_at(
                            ctx, true,
                            array_extra_offset(higher_here,
                                               param_array_temp_off[i]),
                            array_extra_offset(higher_here,
                                               param_array_orig_off[i]));
                        if (linkimage_array_temp_free_enabled()) {
                            link_array_temp_param_indices.push_back(i);
                        }
                    } else {
                        emit_push_array_temp_slot_link_image(
                            ctx, true, call_bytes, array_optional, true);
                    }
                } else {
                    emit_push_array_temp_slot(
                        ctx, true,
                        array_extra_offset(epk_higher_param_bytes[i + 1],
                                           param_array_temp_off[i]),
                        array_optional, true);
                    array_temp_param_indices.push_back(i);
                }
                continue;
            }
            auto array = resolve_array_ref(ctx, *arg);
            if (!array.ok()) {
                return common::Status::failure(
                    "codegen: array parameter " + std::to_string(i) +
                    " of method " + method_display_name(*target) +
                    " requires an array variable or literal");
            }
            // 成员数组作为数组实参：直接传“成员块指针槽”的地址（
            // emit_array_slot_address 已支持成员路径）；成员数组块恒由
            // 容器拥有，隐藏 owner 实参传真实槽地址且值为 1（R26-C4，
            // 见下方 is_member 分支）。
            // W20c3b：结构/类元素必须与形参声明同类型；标量仍按
            // ValueType + 紧凑宽度检查（禁止 byte 数组静默传整数型数组）。
            if (param_element_struct != nullptr) {
                if (!array.value().element_is_struct ||
                    array.value().element_struct == nullptr ||
                    array.value().element_struct->type_code !=
                        param_element_struct->type_code) {
                    return common::Status::failure(
                        "codegen: array parameter " + std::to_string(i) +
                        " of method " + method_display_name(*target) +
                        " has struct element type mismatch");
                }
            } else if (param_element_class != nullptr) {
                if (!array.value().element_is_class ||
                    array.value().element_class == nullptr ||
                    array.value().element_class->type_code !=
                        param_element_class->type_code) {
                    return common::Status::failure(
                        "codegen: array parameter " + std::to_string(i) +
                        " of method " + method_display_name(*target) +
                        " has class element type mismatch");
                }
            } else {
                // 通用型（0x80000000）元素数组参数接受任意元素数组：模块
                // .ec 的 `取所有键(keys 数组 通用型)` 由 ECL 编译，调用方
                // 传文本/结构等数组（client 12 个方法）。ECL 编译期对通用型
                // 数组元素按 8B 步长寻址并读 12B（dt 错位，运行期 UB）；
                // ECL 模块只把通用型数组作线格式转发，从不索引。ecxx 保留
                // 4B 具体类型寻址作为扩展（b26-all-array-param.md §2.2）。
                const bool any_element =
                    (array_decl.type & ~0x20000000u) == kDtAll;
                if (!any_element &&
                    array.value().element_type != param_type) {
                    return common::Status::failure(
                        "codegen: array parameter " + std::to_string(i) +
                        " of method " + method_display_name(*target) +
                        " has element type mismatch");
                }
                if (!any_element &&
                    array.value().element_size != param_element_sizes[i]) {
                    return common::Status::failure(
                        "codegen: array parameter " + std::to_string(i) +
                        " of method " + method_display_name(*target) +
                        " has element size mismatch (expected " +
                        std::to_string(param_element_sizes[i]) + "B, got " +
                        std::to_string(array.value().element_size) + "B)");
                }
            }
            if ((is_epk || link_image_abi) && array_optional) {
                // 批 86（C86-1）：LinkImage/EPK 外部 ABI 的可空数组实参 =
                // 存在标志 1 + 4B 数组槽地址（ECL 外部帧，无隐藏所有权
                // 实参）。B132：EPK 与 LinkImage 同口径压标志，与被调方
                // `ret N`（link_image_cleanup_bytes）一致。
                ctx.emitter.push_imm32(1);
            }
            if (!is_epk && !link_image_abi) {
                if (array.value().is_member) {
                    // R26-C4：成员数组块恒由容器拥有，隐藏 owner 实参传
                    // “指向值为 1 的 4B 槽的地址”，使被调方 重定义/清除/
                    // 加入成员 按 owned 释放旧成员堆块。槽在形参帧之上的
                    // 预留区，地址 = esp + 高位形参字节 + 槽下标*4（此刻
                    // 本形参的可空标志尚未压栈）。
                    const std::uint32_t slot_index =
                        param_member_owner_slot[i];
                    if (slot_index == 0xFFFFFFFFu) {
                        return common::Status::failure(
                            "codegen: 成员数组实参 owner 槽未在预扫描预留"
                            "（方法 " + method_display_name(*target) + "）");
                    }
                    // epk_higher_param_bytes[i+1] = 已压栈的高位形参字节和
                    // （不含本形参）；region 基址 = 当前 esp + 该偏移。
                    const std::uint32_t offset =
                        epk_higher_param_bytes[i + 1] + slot_index * 4u;
                    ctx.emitter.lea_r32_mem(
                        Reg::ecx,
                        mem(Reg::esp, static_cast<std::int32_t>(offset)));
                    ctx.emitter.mov_mem_imm32(mem(Reg::ecx), 1);
                    // 可空数组：存在的实参 → 标志 1（空数组也是“已提供”）。
                    // 标志在 owner 地址之后（更高地址），不挤占 owner/槽。
                    if (array_optional) ctx.emitter.push_imm32(1);
                    ctx.emitter.push_r32(Reg::ecx);
                } else {
                    // 可空数组：存在的实参 → 标志 1（空数组也是“已提供”）。
                    if (array_optional) ctx.emitter.push_imm32(1);
                    push_array_owner(array.value());
                }
            }
            emit_array_slot_address(ctx, array.value(), Reg::eax);
            ctx.emitter.push_r32(Reg::eax);
            continue;
        }
        if (param_classes[i] != nullptr) {
            // W20c2（本批）：类实参。ECL ABI 是“调用方 4B 对象指针槽
            // 地址”。变量/成员/数组元素直接压其槽地址（引用语义）；类返回
            // 值等临时对象写入新 4B 临时槽并压槽地址，调用后销毁对象块。
            const ClassLayout* expected = param_classes[i];
            // R27-C4：COFF 下 4B 临时槽在 temp spill 区（静态偏移）。
            const auto push_empty_class_slot = [&]() {
                if (temp_spill) {
                    const std::int32_t off = temp_spill_offset_here(i);
                    ctx.emitter.lea_r32_mem(
                        Reg::eax, mem(Reg::esp, off));
                    ctx.emitter.mov_mem_imm32(mem(Reg::eax), 0);
                    ctx.emitter.push_r32(Reg::eax);
                } else {
                    ctx.emitter.sub_r32_imm32(Reg::esp, 4);
                    ctx.emitter.mov_mem_imm32(mem(Reg::esp), 0);
                    ctx.emitter.mov_r32_r32(Reg::eax, Reg::esp);
                    ctx.emitter.push_r32(Reg::eax);
                    call_bytes += 4;
                }
            };
            if (i >= args.count) {
                if ((param_flags[i] & 4u) == 0) {
                    return common::Status::failure(
                        "codegen: too few arguments for method " +
                        method_display_name(*target) + " (expected " +
                        std::to_string(target->params.count) + ", got " +
                        std::to_string(args.count) + ")");
                }
                push_empty_class_slot();
                continue;
            }
            ast::ExprId id =
                ctx.program.arena.expr_children[args.begin + i];
            // B27-R3：662 透明解包 —— 借用类变量压槽地址（不进入临时
            // 对象销毁路径，消除把调用方对象当临时释放的 UAF 雷）。
            id = transparent_clone_const_arg(ctx, id);
            const ast::Expr* arg = ast::expr_at(ctx.program, id);
            if (arg == nullptr) {
                return common::Status::failure(
                    "codegen: class parameter argument is missing");
            }
            if (is_empty_literal(ctx, id)) {
                push_empty_class_slot();
                continue;
            }
            auto arg_code = expression_type_code(ctx, id, 0);
            if (!arg_code.ok()) return arg_code.status();
            const ClassLayout* arg_class =
                ctx.data_layout.find_class(arg_code.value());
            if (arg_class == nullptr ||
                (arg_class->type_code != expected->type_code &&
                 !arg_class->derived_from(expected->type_code))) {
                return common::Status::failure(
                    "codegen: class parameter " + std::to_string(i) +
                    " of method " + method_display_name(*target) +
                    " has type mismatch");
            }
            if (arg->kind == ast::ExprKind::RefExpr ||
                arg->kind == ast::ExprKind::Member ||
                arg->kind == ast::ExprKind::Index) {
                if (auto status =
                        emit_lvalue_address(ctx, id, Reg::eax);
                    !status.ok()) {
                    return status;
                }
                ctx.emitter.push_r32(Reg::eax);
                continue;
            }
            // 临时对象（类返回值等）：求值到对象块指针，写入 4B 临时槽，
            // 压槽地址。调用后由本方法销毁对象并释放块。
            if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                return status;
            }
            if (temp_spill) {
                const std::int32_t off = temp_spill_offset_here(i);
                ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::esp, off));
                ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
                ctx.emitter.push_r32(Reg::edx);
            } else {
                ctx.emitter.sub_r32_imm32(Reg::esp, 4);
                ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);
                ctx.emitter.mov_r32_r32(Reg::eax, Reg::esp);
                ctx.emitter.push_r32(Reg::eax);
                call_bytes += 4;
            }
            owned_class_param_indices.push_back(i);
            continue;
        }
        if (param_library_objects[i]) {
            // 支持库数据类型形参（EPK 外部 ABI）：左值实参压调用方 4B
            // 槽地址（引用语义，对象指针在槽内）；省略/空值物化内容 0 的
            // 4B 临时槽并压槽地址；非左值求值后写入临时槽再压槽地址。
            if (i >= args.count) {
                if ((param_flags[i] & 4u) == 0) {
                    return common::Status::failure(
                        "codegen: too few arguments for method " +
                        method_display_name(*target) + " (expected " +
                        std::to_string(target->params.count) + ", got " +
                        std::to_string(args.count) + ")");
                }
                if (temp_spill) {
                    const std::int32_t off = temp_spill_offset_here(i);
                    ctx.emitter.lea_r32_mem(Reg::eax, mem(Reg::esp, off));
                    ctx.emitter.mov_mem_imm32(mem(Reg::eax), 0);
                    ctx.emitter.push_r32(Reg::eax);
                } else {
                    ctx.emitter.sub_r32_imm32(Reg::esp, 4);
                    ctx.emitter.mov_mem_imm32(mem(Reg::esp), 0);
                    ctx.emitter.mov_r32_r32(Reg::eax, Reg::esp);
                    ctx.emitter.push_r32(Reg::eax);
                    call_bytes += 4;
                }
                continue;
            }
            const ast::ExprId arg_id =
                ctx.program.arena.expr_children[args.begin + i];
            if (is_empty_literal(ctx, arg_id)) {
                if ((param_flags[i] & 4u) == 0) {
                    return common::Status::failure(
                        "codegen: 支持库对象参数 " + std::to_string(i) +
                        " of method " + method_display_name(*target) +
                        " 不接受空值实参");
                }
                if (temp_spill) {
                    const std::int32_t off = temp_spill_offset_here(i);
                    ctx.emitter.lea_r32_mem(Reg::eax, mem(Reg::esp, off));
                    ctx.emitter.mov_mem_imm32(mem(Reg::eax), 0);
                    ctx.emitter.push_r32(Reg::eax);
                } else {
                    ctx.emitter.sub_r32_imm32(Reg::esp, 4);
                    ctx.emitter.mov_mem_imm32(mem(Reg::esp), 0);
                    ctx.emitter.mov_r32_r32(Reg::eax, Reg::esp);
                    ctx.emitter.push_r32(Reg::eax);
                    call_bytes += 4;
                }
                continue;
            }
            const ast::Expr* arg = ast::expr_at(ctx.program, arg_id);
            if (arg != nullptr &&
                (arg->kind == ast::ExprKind::RefExpr ||
                 arg->kind == ast::ExprKind::Member ||
                 arg->kind == ast::ExprKind::Index)) {
                if (auto status =
                        emit_storage_address(ctx, arg_id, Reg::eax, 0);
                    !status.ok()) {
                    return status;
                }
                ctx.emitter.push_r32(Reg::eax);
                continue;
            }
            if (auto status = emit_expr(ctx, arg_id, 0); !status.ok()) {
                return status;
            }
            if (temp_spill) {
                const std::int32_t off = temp_spill_offset_here(i);
                ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::esp, off));
                ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
                ctx.emitter.push_r32(Reg::edx);
            } else {
                ctx.emitter.sub_r32_imm32(Reg::esp, 4);
                ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);
                ctx.emitter.mov_r32_r32(Reg::eax, Reg::esp);
                ctx.emitter.push_r32(Reg::eax);
                call_bytes += 4;
            }
            continue;
        }
        if (param_structs[i]) {
            // W20c1b：结构实参。求实参结构块地址 → 写入 4B 临时槽 →
            // 压入槽地址（ECL ABI）。结构返回值（CallExpr）产生 owned 块，
            // 调用后由本方法销毁并释放。
            if (i >= args.count) {
                // 省略的可空结构参数：压入内容为 0 的 4B 临时槽地址
                //（槽内块指针为空），与“省略可空参考参数传 0 指针”一致。
                if ((param_flags[i] & 4u) == 0) {
                    return common::Status::failure(
                        "codegen: too few arguments for method " +
                        method_display_name(*target) + " (expected " +
                        std::to_string(target->params.count) + ", got " +
                        std::to_string(args.count) + ")");
                }
                if (temp_spill) {
                    const std::int32_t off = temp_spill_offset_here(i);
                    ctx.emitter.lea_r32_mem(Reg::eax,
                                            mem(Reg::esp, off));
                    ctx.emitter.mov_mem_imm32(mem(Reg::eax), 0);
                    ctx.emitter.push_r32(Reg::eax);
                } else {
                    ctx.emitter.sub_r32_imm32(Reg::esp, 4);
                    ctx.emitter.mov_mem_imm32(mem(Reg::esp), 0);
                    ctx.emitter.mov_r32_r32(Reg::eax, Reg::esp);
                    ctx.emitter.push_r32(Reg::eax);
                    call_bytes += 4;
                }
                continue;
            }
            ast::ExprId id =
                ctx.program.arena.expr_children[args.begin + i];
            // B27-R3：662 透明解包 —— 变量/成员走调用方槽地址（引用语义，
            // ECL p5/p7 实测回写调用方）；右值仍走 owned 临时槽（p8）。
            id = transparent_clone_const_arg(ctx, id);
            const ast::Expr* arg = ast::expr_at(ctx.program, id);
            if (arg == nullptr) {
                return common::Status::failure(
                    "codegen: struct parameter argument is missing");
            }
            if (is_empty_literal(ctx, id)) {
                // 批 3e：可空结构参数（含 `参考 可空`）显式空值与省略同
                // ABI：压内容为 0 的 4B 槽地址（optional-object-abi §1，
                // ECL OBJ tmp/b3e/probe-optstruct.dis 4010f3/4010f5）。
                if ((param_flags[i] & 4u) == 0) {
                    return common::Status::failure(
                        "codegen: 结构参数 " + std::to_string(i) +
                        " of method " + method_display_name(*target) +
                        " 不接受空值实参");
                }
                if (temp_spill) {
                    const std::int32_t off = temp_spill_offset_here(i);
                    ctx.emitter.lea_r32_mem(Reg::eax,
                                            mem(Reg::esp, off));
                    ctx.emitter.mov_mem_imm32(mem(Reg::eax), 0);
                    ctx.emitter.push_r32(Reg::eax);
                } else {
                    ctx.emitter.sub_r32_imm32(Reg::esp, 4);
                    ctx.emitter.mov_mem_imm32(mem(Reg::esp), 0);
                    ctx.emitter.mov_r32_r32(Reg::eax, Reg::esp);
                    ctx.emitter.push_r32(Reg::eax);
                    call_bytes += 4;
                }
                continue;
            }
            const StructLayout* expected = param_struct_layouts[i];
            auto arg_code = expression_type_code(ctx, id, 0);
            if (!arg_code.ok()) return arg_code.status();
            // 0x500 符号名类型别名可能与目标类型使用不同原始码但同一布局；
            // 按布局身份比较（别名在 data_layout 中登记为同一 StructLayout）。
            const StructLayout* arg_layout = ctx.data_layout.find_struct(
                arg_code.value() & ~0x20000000u);
            if (expected == nullptr || arg_layout != expected) {
                return common::Status::failure(
                    "codegen: struct parameter " + std::to_string(i) +
                    " of method " + method_display_name(*target) +
                    " has type mismatch");
            }
            bool owned_argument = false;
            if (arg->kind == ast::ExprKind::CallExpr) {
                if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                    return status;
                }
                if (ctx.expr_struct_owner != StructOwner::Owned) {
                    return common::Status::failure(
                        "codegen: 结构实参的调用未返回 owned 结构块");
                }
                owned_argument = true;
            } else {
                // 阶段 3：直接压调用方 4B 槽地址（变量/成员/数组元素），
                // 与 ECL 的引用式结构参数 ABI 一致。
                if (auto status = emit_storage_address(ctx, id, Reg::eax, 0);
                    !status.ok()) {
                    return status;
                }
                ctx.emitter.push_r32(Reg::eax);
                continue;
            }
            if (temp_spill) {
                const std::int32_t off = temp_spill_offset_here(i);
                ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::esp, off));
                ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
                ctx.emitter.push_r32(Reg::edx);
            } else {
                emit_push_struct_temp_slot(ctx, call_bytes);
            }
            if (owned_argument) owned_struct_param_indices.push_back(i);
            continue;
        }
        if (i >= args.count) {
            // 省略的可空参数给默认零值；可空参考参数按 ECL 语义压清零
            // 临时槽地址（批 59，见下）。
            if ((param_flags[i] & 4u) == 0) {
                return common::Status::failure(
                    "codegen: too few arguments for method " +
                    method_display_name(*target) + " (expected " +
                    std::to_string(target->params.count) + ", got " +
                    std::to_string(args.count) + ")");
            }
            // 批 99b：legacy ALL 目标省略可空 `通用型` 实参 → ECL 16B
            // 形状。存在标志（0）已在上方压入；这里补 3 个当前方法帧
            // dword，最终栈低→高为 {[ebp-8], [ebp-4], [ebp+0], 0}，
            // 与 b99 §2.3 记录的字面指令完全一致（帧内容语义上是垃圾，
            // 只复刻形状）。callee 仍按 4B 值 + 4B 标志读取。
            if (legacy_omitted_all) {
                ctx.emitter.push_mem(mem(Reg::ebp, 0));
                ctx.emitter.push_mem(mem(Reg::ebp, -4));
                ctx.emitter.push_mem(mem(Reg::ebp, -8));
                continue;
            }
            // 批 68/100：省略/显式空的 ALL 形参。`参考 通用型` 物化 12B
            // 清零槽并压槽地址（禁止把 NULL 当被指对象，被调方会按 12B
            // 读取）。普通 ALL 按 ECL 压 16B 帧：存在标志（0，已在上方
            // 压入）+ 3 个当前方法帧 dword，最终栈低→高为
            // {[ebp-8], [ebp-4], [ebp+0], 0}（b99-all-omitted-16b.md）。
            // 帧内容是调用方栈垃圾，不伪造零值：被调方按 12B 读到的 dt
            // 可能非 0，与 ECL 同形同险。
            if (param_all) {
                if (is_reference) {
                    push_zero_ref_slot(i, 12u);
                } else {
                    ctx.emitter.push_mem(mem(Reg::ebp, 0));
                    ctx.emitter.push_mem(mem(Reg::ebp, -4));
                    ctx.emitter.push_mem(mem(Reg::ebp, -8));
                }
                continue;
            }
            // C39-2：省略的可空文本形参必须物化“内容为 0 的 4B 槽”并压
            // 槽地址；被调方按 `[ebp+disp]` 二次解引用，禁止把 0 当槽地址。
            if (param_type == ValueType::Text) {
                ctx.emitter.mov_r32_imm32(Reg::eax, 0);
                if (text_external_region) {
                    emit_push_array_temp_slot_external(
                        ctx, true,
                        epk_higher_param_bytes[i + 1] +
                            (param_optional[i] ? 4u : 0u) +
                            array_extra_bytes + member_owner_bytes +
                            temp_extra_bytes,
                        external_temp_index++);
                } else {
                    if (!temp_spill || param_temp_off[i] == 0xFFFFFFFFu) {
                        return common::Status::failure(
                            "codegen: 文本临时槽需要 COFF temp spill"
                            "（ECXX_COFF_TEMP_SPILL/ECXX_LINKIMAGE_TEMP_SPILL"
                            " 需为 1）");
                    }
                    const std::int32_t off = temp_spill_offset_here(i);
                    ctx.emitter.lea_r32_mem(Reg::ecx, mem(Reg::esp, off));
                    ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
                    ctx.emitter.push_r32(Reg::ecx);
                }
                slot_text_param_indices.push_back(i);
                continue;
            }
            // 批 66：省略的可空字节集形参同文本 —— 物化“内容为 0 的 4B
            // 槽”并压槽地址；被调方 `[ebp+disp]` 二次解引用，传 0 会崩
            //（m14 ECL OBJ 为 `mov [ebp-4],0; push 0(标志); lea; push`）。
            if (param_type == ValueType::Binary) {
                ctx.emitter.mov_r32_imm32(Reg::eax, 0);
                if (auto status = push_bin_temp_slot(i, false);
                    !status.ok()) {
                    return status;
                }
                continue;
            }
            if (is_reference) {
                // 批 59：省略的可空 `参考` 形参压清零临时槽地址（见
                // push_zero_ref_slot），禁止传 NULL。
                push_zero_ref_slot(
                    i, (param_type == ValueType::Double ||
                        param_type == ValueType::Long ||
                        param_type == ValueType::Statement)
                           ? 8u
                           : 4u);
                continue;
            }
            if ((param_type == ValueType::Double ||
                 param_type == ValueType::Long ||
                 param_type == ValueType::Statement) && !is_reference) {
                ctx.emitter.push_imm32(0);
                ctx.emitter.push_imm32(0);
            } else {
                ctx.emitter.push_imm32(0);
            }
            continue;
        }

        ast::ExprId id =
            ctx.program.arena.expr_children[args.begin + i];
        // B27-R3：662 透明解包 —— `参考` 实参若是变量则直接压变量槽地址
        // （ECL p5/p7 的 `lea [ebp-x]`），右值仍走既有临时槽路径（p8）。
        id = transparent_clone_const_arg(ctx, id);
        // 批 100：legacy ALL 目标（含 `置入代码` 的私有 COM 派发器）的
        // 可空 `通用型` 显式空实参 `()` 与省略同形：存在标志（0，已在
        // 上方压入）+ 3 个当前方法帧 dword（16B 帧）。
        if (legacy_all_target && all_frame_arg) {
            ctx.emitter.push_mem(mem(Reg::ebp, 0));
            ctx.emitter.push_mem(mem(Reg::ebp, -4));
            ctx.emitter.push_mem(mem(Reg::ebp, -8));
            continue;
        }
        // 含 `置入代码` 的 ALL 目标（如共享json 的 `转换_组件转地址`）：
        // 组件实参 ECL 压 8B {obj,unit}，手写汇编读 [ebp+8]/[ebp+0xc]。
        // 必须与普通 ALL 目标同形（repro5 ECL dis：push unit; push obj）。
        if (legacy_all_target &&
            param_all_present[i] == AllPresentValue::kComponent8) {
            if (auto status = emit_component_pair_argument(id);
                !status.ok()) {
                return status;
            }
            ctx.emitter.push_r32(Reg::edx);  // hi/unit
            ctx.emitter.push_r32(Reg::eax);  // lo/obj
            continue;
        }
        // 批 101：legacy ALL 目标的 present 真实实参同样按 ECL 的实参
        // 自然宽度发射（同一 ECL 编译器）：4B value + 标志（8B），长整数/
        // 双精度 8B value + 标志（12B）。edge 手写扫描码按 8B/参数读取，
        // present 4B 形态与其 {value, flag=1} 相容；长整数/双精度的 12B
        // 帧超出该手写码假设，这是 ECL 自身行为，按用户决策复刻并记录。
        if (legacy_all_target &&
            (param_all_present[i] == AllPresentValue::kValue4 ||
             param_all_present[i] == AllPresentValue::kValue8)) {
            ValueType arg_type = type_of(ctx, id);
            if (auto inferred = infer_expr(ctx, id, 0); inferred.ok()) {
                arg_type = inferred.value();
            }
            if (auto status = emit_all_present_value(id, arg_type);
                !status.ok()) {
                return status;
            }
            continue;
        }
        // C90-1a：语句型是不透明 8B，只与语句型形参互通；禁止把语句型
        // 按 4B 传进整数/浮点/文本形参，也禁止把其它类型塞进语句型形参
        // （整数字面量按符号扩展赋值是唯一允许的具体源）。
        // B103：按值普通 `通用型`（`param_all && !is_reference`）形参例外
        // —— ECL 接受 `f(s)`（语句型→通用型）并按 8B + `ret 4` 发射
        // （栈不平衡，b103-language-probes.md §1）。ecxx 改按正确的 12B
        // MDATA 装箱（lo/hi 原样 + dt=条件语句型 0x80000008），由
        // emit_box_all_argument 发射，不复刻 ECL 的 8B/4B 失配。
        // `参考 通用型` 是 4B 槽地址 ABI，语句型实参无 ECL 证据，保持拒绝。
        if (!is_empty_literal(ctx, id)) {
            // 必须先 infer 填充 memo；type_of 未推断时回落 Int，会把
            // `参考 语句型` 的左值误判成整数实参。
            ValueType arg_type = type_of(ctx, id);
            if (auto inferred = infer_expr(ctx, id, 0); inferred.ok()) {
                arg_type = inferred.value();
            }
            if (arg_type == ValueType::Statement &&
                param_type != ValueType::Statement &&
                (!param_all || is_reference)) {
                return common::Status::failure(
                    "codegen: 语句型实参只能传给语句型形参（方法 " +
                    method_display_name(*target) + " 参数 " +
                    std::to_string(i + 1) + " 类型为 " +
                    value_type_label(param_type) + "）");
            }
            if (param_type == ValueType::Statement &&
                arg_type != ValueType::Statement &&
                (is_reference || (arg_type != ValueType::Int &&
                                  arg_type != ValueType::Bool))) {
                // `参考 语句型` 只接受语句型左值/右值（4B 槽地址必须指向
                // 8B）；按值形参允许整数/逻辑源，按符号扩展写满 8B。
                return common::Status::failure(
                    "codegen: 语句型形参不能接受 " +
                    std::string(value_type_label(arg_type)) +
                    (is_reference ? "（参考形参需要语句型实参）" : "") +
                    "（方法 " + method_display_name(*target) +
                    " 参数 " + std::to_string(i + 1) + "）");
            }
        }
        // C39-2：所有用户方法的文本形参统一按 ECL ABI 传“调用方 4B 文本槽
        // 地址”（r38 §3.1/§3.2）。必须放在 `参考` 通用分支之前：文本形参
        // 在 build_layout 中已全部标记 is_reference，但它们的右值/空实参
        // 需要的是 4B 文本临时槽，而不是标量参考的 8B/属性槽。
        if (param_type == ValueType::Text) {
            // 662 在实参位置透明（变量/成员/文本数组元素）；模块赋值/返回
            // 的 662 深拷贝不受影响（此处只处理实参消费点）。
            const ast::ExprId text_arg_id = unwrap_text_arg_lvalue(ctx, id);
            const bool empty_argument = is_empty_literal(ctx, text_arg_id);
            // 左值：直接压调用方 4B 槽地址；所有权归调用方，调用后不释放。
            if (!empty_argument && text_lvalue_slot_arg(ctx, text_arg_id)) {
                if (auto status =
                        emit_lvalue_address(ctx, text_arg_id, Reg::eax);
                    !status.ok()) {
                    return status;
                }
                ctx.emitter.push_r32(Reg::eax);
                continue;
            }
            // 右值/字面量/空/ALL：求值到 EAX，物化 4B 临时槽后压槽地址。
            if (!empty_argument) {
                if (auto status = emit_expr(ctx, text_arg_id, 0);
                    !status.ok()) {
                    return status;
                }
                if (!value_type_accepts(ValueType::Text,
                                        type_of(ctx, text_arg_id),
                                        expr_is_all_type(ctx, text_arg_id))) {
                    return common::Status::failure(
                        "codegen: text parameter " + std::to_string(i) +
                        " of method " + method_display_name(*target) +
                        " requires a text argument");
                }
                // C9-5：通用型实参先校验 ECX==0x80000004，失败报错误码 5
                // 后以空文本继续（不把整数当指针）。
                if (ctx.expr_all_valid) emit_all_check_text(ctx);
            } else {
                ctx.emitter.mov_r32_imm32(Reg::eax, 0);
            }
            if (text_external_region) {
                emit_push_array_temp_slot_external(
                    ctx, true,
                    epk_higher_param_bytes[i + 1] +
                        (param_optional[i] ? 4u : 0u) +
                        array_extra_bytes + member_owner_bytes +
                        temp_extra_bytes,
                    external_temp_index++);
            } else {
                if (!temp_spill || param_temp_off[i] == 0xFFFFFFFFu) {
                    return common::Status::failure(
                        "codegen: 文本临时槽需要 COFF temp spill"
                        "（ECXX_COFF_TEMP_SPILL/ECXX_LINKIMAGE_TEMP_SPILL"
                        " 需为 1）");
                }
                const std::int32_t off = temp_spill_offset_here(i);
                ctx.emitter.lea_r32_mem(Reg::ecx, mem(Reg::esp, off));
                ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
                ctx.emitter.push_r32(Reg::ecx);
            }
            // ECL 调用后释放“槽当前值”（econst/EPK const 由门控跳过）。
            slot_text_param_indices.push_back(i);
            continue;
        }
        // 批 66：非数组字节集形参统一按 ECL ABI 传“调用方 4B 槽地址”
        // （参考与非参考逐指令相同，batch64 §2.3）。必须放在 `参考` 通用
        // 分支之前：参考字节集实参同样走本路径。
        if (param_type == ValueType::Binary) {
            const bool empty_argument = is_empty_literal(ctx, id);
            // 左值：直接压调用方槽地址；所有权归调用方，调用后不释放。
            if (!empty_argument && bin_lvalue_slot_arg(ctx, id)) {
                if (auto status = emit_lvalue_address(ctx, id, Reg::eax);
                    !status.ok()) {
                    return status;
                }
                ctx.emitter.push_r32(Reg::eax);
                continue;
            }
            // 右值/字面量/空/ALL：求值到 EAX，物化 4B 临时槽后压槽地址。
            bool owned_argument = false;
            if (!empty_argument) {
                if (is_byteset_context_value(ctx, id)) {
                    if (auto status = emit_byteset_context_value(ctx, id);
                        !status.ok()) {
                        return status;
                    }
                } else {
                    if (auto status = emit_expr(ctx, id, 0);
                        !status.ok()) {
                        return status;
                    }
                    // C10-3：通用型实参可进入字节集形参（ECL 源码级接受，
                    // 运行期校验 ECX==0x80000005；p29 错误码 5）。
                    if (ctx.expr_all_valid) {
                        emit_all_as_byteset(ctx);
                    } else if (type_of(ctx, id) != ValueType::Binary &&
                               !expr_is_all_type(ctx, id)) {
                        return common::Status::failure(
                            "codegen: byteset parameter " +
                            std::to_string(i) + " of method " +
                            method_display_name(*target) +
                            " requires a byteset argument");
                    }
                    owned_argument =
                        ctx.expr_bin_owner == BinOwner::Owned;
                }
            } else {
                ctx.emitter.mov_r32_imm32(Reg::eax, 0);
            }
            if (auto status = push_bin_temp_slot(i, owned_argument);
                !status.ok()) {
                return status;
            }
            continue;
        }
        if (is_reference) {
            // 窗口对象作 `通用型 参考` 实参：窗口不是变量，ECL 在调用方
            // 帧内物化 8B `{obj=0x52…, unit=0x06…}` 临时块，把块地址作为
            // 引用实参（ECL OBJ tmp/r-codegen/winref/out2.dis）。
            if ((ctx.program.vars[target->params.begin + i].type &
                 ~0x20000000u) == kDtAll) {
                const ast::Expr* arg_expr = ast::expr_at(ctx.program, id);
                if (arg_expr != nullptr &&
                    arg_expr->kind == ast::ExprKind::RefExpr) {
                    const ast::Ref* arg_ref =
                        ast::ref_at(ctx.program, arg_expr->ref);
                    if (arg_ref != nullptr &&
                        (arg_ref->kind == ast::RefKind::Variable ||
                         arg_ref->kind == ast::RefKind::Window)) {
                        const WindowVariableRef* window =
                            find_window_ref(ctx, *arg_ref);
                        if (window != nullptr &&
                            (window->object_tag >> 24) == 0x52u) {
                            std::uint32_t unit = window->self_tag;
                            if ((unit >> 24) != 0x06u) {
                                unit = window_self_tag_for_object(
                                    ctx, window->object_tag);
                            }
                            if ((unit >> 24) == 0x06u) {
                                if (temp_spill) {
                                    const std::int32_t off =
                                        temp_spill_offset_here(i);
                                    ctx.emitter.lea_r32_mem(
                                        Reg::edx, mem(Reg::esp, off));
                                    ctx.emitter.mov_mem_imm32(
                                        mem(Reg::edx), window->object_tag);
                                    ctx.emitter.mov_mem_imm32(
                                        mem(Reg::edx, 4), unit);
                                    ctx.emitter.push_r32(Reg::edx);
                                } else {
                                    ctx.emitter.sub_r32_imm32(Reg::esp, 8);
                                    ctx.emitter.mov_mem_imm32(
                                        mem(Reg::esp), window->object_tag);
                                    ctx.emitter.mov_mem_imm32(
                                        mem(Reg::esp, 4), unit);
                                    ctx.emitter.mov_r32_r32(Reg::eax,
                                                            Reg::esp);
                                    ctx.emitter.push_r32(Reg::eax);
                                    call_bytes += 8;
                                }
                                continue;
                            }
                        }
                    }
                }
            }
            // 批 68：`参考 通用型` = 4B 指针 → 12B MDATA。
            //   * ALL 左值：直接压其 12B 槽地址（ECL p4 同形）；
            //   * 具体类型实参（含左值）：装箱到 12B 临时槽，压槽地址
            //     （不复刻 ECL “具体变量越界读 dt”缺陷）；
            //   * 空/省略：push_zero_ref_slot 清 12B。
            // 结构/类/组件型对象作 `参考 通用型` 实参时保持既有“压 4B
            // 槽地址”行为（这些类型没有已证的 12B MDATA 装箱语义）。
            // 标量/文本/字节集/长整数/双精度装箱。
            const bool all_ref_aggregate = [&] {
                if (!param_all) return false;
                const ValueType arg_type = type_of(ctx, id);
                if (arg_type == ValueType::Variant ||
                    arg_type == ValueType::Object ||
                    arg_type == ValueType::Struct) {
                    return true;
                }
                auto arg_code = expression_type_code(ctx, id, 0);
                if (!arg_code.ok()) return false;
                return ctx.data_layout.find_struct(arg_code.value()) !=
                           nullptr ||
                       ctx.data_layout.find_class(arg_code.value()) !=
                           nullptr ||
                       support_object_kind(ctx, arg_code.value()) !=
                           SupportObjectKind::None;
            }();
            if (param_all && !all_ref_aggregate) {
                if (is_empty_literal(ctx, id)) {
                    if (param_optional[i]) {
                        push_zero_ref_slot(i, 12u);
                    } else {
                        ctx.emitter.push_imm32(0);
                    }
                    continue;
                }
                if (expr_is_all_type(ctx, id) &&
                    ast::value_cat(ctx.program, id) ==
                        ast::ValueCat::LValue) {
                    if (auto status =
                            emit_lvalue_address(ctx, id, Reg::eax);
                        !status.ok()) {
                        return status;
                    }
                    ctx.emitter.push_r32(Reg::eax);
                    continue;
                }
                if (!temp_spill ||
                    param_temp_off[i] == 0xFFFFFFFFu) {
                    return common::Status::failure(
                        "codegen: 参考通用型临时槽需要 COFF temp spill"
                        "（ECXX_COFF_TEMP_SPILL/ECXX_LINKIMAGE_TEMP_SPILL"
                        " 需为 1）");
                }
                if (auto status = emit_box_all_argument(ctx, id);
                    !status.ok()) {
                    return status;
                }
                const bool owned_argument =
                    ctx.expr_all_owned ||
                    ctx.expr_owner == TextOwner::Owned ||
                    ctx.expr_bin_owner == BinOwner::Owned;
                // EAX=lo/EDX=hi/ECX=dt；先压 dt 保活，再把三分量写入
                // temp spill 槽（push 后槽偏移 +4）。
                const std::int32_t off = temp_spill_offset_here(i);
                ctx.emitter.push_r32(Reg::ecx);
                ctx.emitter.lea_r32_mem(
                    Reg::ecx, mem(Reg::esp, off + 4));
                ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
                ctx.emitter.mov_mem_r32(mem(Reg::ecx, 4), Reg::edx);
                ctx.emitter.pop_r32(Reg::edx);
                ctx.emitter.mov_mem_r32(mem(Reg::ecx, 8), Reg::edx);
                ctx.emitter.push_r32(Reg::ecx);
                if (owned_argument) {
                    ref_all_temp_indices.push_back(i);
                }
                continue;
            }
            // W30：ECL 实测允许标量参考参数传非左值：在实参帧内分配
            // 临时槽，把右值存进去后压槽地址；调用返回后随实参帧丢弃。
            if (is_empty_literal(ctx, id)) {
                // 批 59：显式空值 `()` 与省略同 ABI —— 可空参考形参压
                // 清零临时槽地址（ECL tmp/rG-ref/empty/empty2_ecl.obj
                // 0xf2-0x106：`mov [ebp-0x14],0; push 0; lea; push`）。
                // 非可空参考维持旧行为（ECL 通常已在编译期拒绝）。
                if (param_optional[i]) {
                    push_zero_ref_slot(
                        i, (param_type == ValueType::Double ||
                            param_type == ValueType::Long ||
                            param_type == ValueType::Statement)
                               ? 8u
                               : 4u);
                } else {
                    ctx.emitter.push_imm32(0);
                }
                continue;
            }
            if (ast::value_cat(ctx.program, id) != ast::ValueCat::LValue) {
                if (param_type == ValueType::Double) {
                    if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                        return status;
                    }
                    emit_value_to_double(ctx, type_of(ctx, id));
                    if (temp_spill) {
                        const std::int32_t off = temp_spill_offset_here(i);
                        ctx.emitter.lea_r32_mem(Reg::edx,
                                                mem(Reg::esp, off));
                        ctx.emitter.fstp_mem64(mem(Reg::edx));
                        ctx.emitter.push_r32(Reg::edx);
                    } else {
                        ctx.emitter.sub_r32_imm32(Reg::esp, 8);
                        ctx.emitter.fstp_mem64(mem(Reg::esp));
                        ctx.emitter.mov_r32_r32(Reg::eax, Reg::esp);
                        ctx.emitter.push_r32(Reg::eax);
                        call_bytes += 8;
                    }
                    continue;
                }
                if (param_type == ValueType::Long ||
                    param_type == ValueType::Statement) {
                    // 参考 8B（长整数/语句型）临时槽：8B 值 + 压槽地址。
                    if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                        return status;
                    }
                    if (param_type == ValueType::Statement) {
                        if (auto status = emit_value_to_statement(
                                ctx, type_of(ctx, id));
                            !status.ok()) {
                            return status;
                        }
                    } else {
                        emit_value_to_long(ctx, type_of(ctx, id));
                    }
                    if (temp_spill) {
                        const std::int32_t off = temp_spill_offset_here(i);
                        ctx.emitter.lea_r32_mem(Reg::ecx,
                                                mem(Reg::esp, off));
                        ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
                        ctx.emitter.mov_mem_r32(mem(Reg::ecx, 4), Reg::edx);
                        ctx.emitter.push_r32(Reg::ecx);
                    } else {
                        ctx.emitter.sub_r32_imm32(Reg::esp, 8);
                        ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);
                        ctx.emitter.mov_mem_r32(mem(Reg::esp, 4), Reg::edx);
                        ctx.emitter.mov_r32_r32(Reg::eax, Reg::esp);
                        ctx.emitter.push_r32(Reg::eax);
                        call_bytes += 8;
                    }
                    continue;
                }
                if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                    return status;
                }
                // B106 缺陷 C：`参考 通用型` 的变体型实参走 all_ref_aggregate
                // 的通用非左值路径（临时槽内放 4B 16B VARIANT 块指针）。owned
                // 临时块调用后须 VariantClear+MFree。在转 int 前捕获所有权。
                const bool owned_variant_ref_arg =
                    (param_all || param_type == ValueType::Variant) &&
                    ctx.expr_variant_owned &&
                    type_of(ctx, id) == ValueType::Variant;
                if (param_type == ValueType::Float) {
                    emit_value_to_float(ctx, type_of(ctx, id));
                } else if (param_type != ValueType::Text &&
                           param_type != ValueType::Binary) {
                    emit_value_to_int(ctx, type_of(ctx, id));
                    // R14-2：窄整数参考形参的调用方临时槽按声明类型归一化。
                    emit_normalize_narrow_int(
                        ctx, ctx.program.vars[target->params.begin + i].type);
                }
                if (temp_spill) {
                    const std::int32_t off = temp_spill_offset_here(i);
                    ctx.emitter.lea_r32_mem(Reg::ecx, mem(Reg::esp, off));
                    ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
                    // R27-C5：LinkImage 另存原始块指针，供调用后比较门控。
                    if (link_image_abi &&
                        param_array_orig_off[i] != 0xFFFFFFFFu) {
                        const std::int32_t orig_off = temp_spill_offset(
                            epk_higher_param_bytes[i + 1] +
                                (param_optional[i] ? 4u : 0u),
                            param_array_orig_off[i]);
                        ctx.emitter.lea_r32_mem(Reg::edx,
                                                mem(Reg::esp, orig_off));
                        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
                    }
                    ctx.emitter.push_r32(Reg::ecx);
                    // R27-C4/C5：参考文本/字节集临时块的调用后释放。
                    // 只登记确实是 Owned 临时块的情形（借用/常量指针不释放，
                    // 避免把静态串交给 MFree）。LinkImage 走比较门控 +
                    // help+0x20；COFF/EPK 走 safe free。
                    const bool link_gated =
                        link_image_abi &&
                        param_array_orig_off[i] != 0xFFFFFFFFu;
                    if (param_type == ValueType::Text &&
                        ctx.expr_owner == TextOwner::Owned) {
                        if (link_gated) {
                            link_ref_text_temp_indices.push_back(i);
                        } else {
                            ref_text_temp_indices.push_back(i);
                        }
                    } else if (param_type == ValueType::Binary &&
                               ctx.expr_bin_owner == BinOwner::Owned) {
                        if (link_gated) {
                            link_ref_bin_temp_indices.push_back(i);
                        } else {
                            ref_bin_temp_indices.push_back(i);
                        }
                    }
                    // B106 缺陷 C：槽内 4B 是 owned 16B VARIANT 块指针。
                    if (owned_variant_ref_arg) {
                        ref_all_variant_temp_indices.push_back(i);
                    }
                } else {
                    ctx.emitter.sub_r32_imm32(Reg::esp, 4);
                    ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);
                    ctx.emitter.mov_r32_r32(Reg::eax, Reg::esp);
                    ctx.emitter.push_r32(Reg::eax);
                    call_bytes += 4;
                }
                continue;
            }
            // W24：参考实参是控件/窗口属性（`是否包含键 (编辑框.内容)`）。
            // ECL OBJ 实测：MReadProperty → 结果存入 4B 临时槽 → 压槽地址；
            // 被调方写回只改临时槽，不更新属性（refprop 探针实测）。
            const ast::Expr* ref_arg = ast::expr_at(ctx.program, id);
            if (ref_arg != nullptr &&
                ref_arg->kind == ast::ExprKind::Member) {
                ControlPropertyAccess access;
                bool is_property = false;
                if (auto status = resolve_control_property(
                        ctx, *ref_arg, access, is_property);
                    !status.ok()) {
                    return status;
                }
                if (is_property) {
                    auto property_type =
                        property_value_type(*access.property);
                    if (!property_type.ok()) {
                        return common::Status::failure(
                            "codegen: 控件/窗口 \"" + access.control_name +
                            "\" 的属性 \"" + access.property->name + "\"：" +
                            property_type.status().to_string());
                    }
                    if (property_type.value() == ValueType::Double) {
                        return common::Status::failure(
                            "codegen not implemented for double property "
                            "reference argument");
                    }
                    if (auto status =
                            emit_control_property_read(ctx, access);
                        !status.ok()) {
                        return status;
                    }
                    if (temp_spill) {
                        // R27-C4：属性值 4B 临时槽在 temp spill 区；
                        // param_actual_bytes 保持纯声明宽度 4B。
                        const std::int32_t off = temp_spill_offset_here(i);
                        ctx.emitter.lea_r32_mem(Reg::edx,
                                                mem(Reg::esp, off));
                        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
                        ctx.emitter.push_r32(Reg::edx);
                    } else {
                        emit_push_struct_temp_slot(ctx, call_bytes);
                        param_actual_bytes[i] += 4;  // 4B 槽 + 4B 临时值
                    }
                    if (property_type.value() == ValueType::Text) {
                        ref_text_property_indices.push_back(i);
                    }
                    continue;
                }
            }
            if (auto status = emit_lvalue_address(ctx, id, Reg::eax);
                !status.ok()) {
                return status;
            }
            ctx.emitter.push_r32(Reg::eax);
            continue;
        }
        // 批 68：普通 `通用型` 形参压 12B MDATA {lo,hi,dt}（先压 dt、再
        // hi、最后 lo）。ALL 值原样透传；具体实参装箱。绝不再对 ALL 形参
        // 调用 emit_all_to_scalar（文本/字节集值会落错误码 2 弹框）。
        // 批 100：可空 ALL 的显式空实参 `()` 与省略同形（ECL 样本2）：
        // 存在标志（0，已在上方压入）+ 3 个当前方法帧 dword，共 16B；
        // 不再把空值装箱成 dt=整数型 的 12B MDATA。
        if (param_all) {
            if (all_frame_arg) {
                ctx.emitter.push_mem(mem(Reg::ebp, 0));
                ctx.emitter.push_mem(mem(Reg::ebp, -4));
                ctx.emitter.push_mem(mem(Reg::ebp, -8));
                continue;
            }
            // 组件实参：8B {lo=obj, hi=unit}，先压 hi 再压 lo（存在标志
            // 已在上方压入）。
            if (param_all_present[i] == AllPresentValue::kComponent8) {
                if (auto status = emit_component_pair_argument(id);
                    !status.ok()) {
                    return status;
                }
                ctx.emitter.push_r32(Reg::edx);  // hi/unit
                ctx.emitter.push_r32(Reg::eax);  // lo/obj
                continue;
            }
            // 批 101：具体类型 present 实参按 ECL 自然宽度压 4B/8B
            // （存在标志已在上方压入）；ALL 值/聚合保持 12B MDATA。
            if (param_all_present[i] == AllPresentValue::kValue4 ||
                param_all_present[i] == AllPresentValue::kValue8) {
                ValueType arg_type = type_of(ctx, id);
                if (auto inferred = infer_expr(ctx, id, 0); inferred.ok()) {
                    arg_type = inferred.value();
                }
                if (auto status = emit_all_present_value(id, arg_type);
                    !status.ok()) {
                    return status;
                }
                if (arg_type == ValueType::Text &&
                    ctx.expr_owner == TextOwner::Owned) {
                    owned_all_scalar_indices.emplace_back(i, false);
                } else if (arg_type == ValueType::Binary &&
                           ctx.expr_bin_owner == BinOwner::Owned) {
                    owned_all_scalar_indices.emplace_back(i, true);
                }
                continue;
            }
            if (auto status = emit_box_all_argument(ctx, id); !status.ok()) {
                return status;
            }
            if (ctx.expr_all_owned ||
                ctx.expr_owner == TextOwner::Owned ||
                ctx.expr_bin_owner == BinOwner::Owned) {
                owned_all_param_indices.push_back(i);
            }
            // B106 缺陷 B：owned 变体型临时块传入按值 `通用型` 形参时，
            // 被调方只借用 4B 块指针；调用后单独 VariantClear+MFree。
            if (ctx.expr_variant_owned) {
                owned_all_variant_indices.push_back(i);
            }
            ctx.emitter.push_r32(Reg::ecx);  // dt
            ctx.emitter.push_r32(Reg::edx);  // hi
            ctx.emitter.push_r32(Reg::eax);  // lo
            continue;
        }
        if (param_type == ValueType::Double) {
            if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                return status;
            }
            // C9-5：通用型实参按 dt 分派到双精度（未知 dt → 错误 2）。
            if (ctx.expr_all_valid) {
                emit_all_to_scalar(ctx, ValueType::Double);
            } else {
                emit_value_to_double(ctx, type_of(ctx, id));
            }
            ctx.emitter.sub_r32_imm32(Reg::esp, 8);
            ctx.emitter.fstp_mem64(mem(Reg::esp));
            continue;
        }
        if (param_type == ValueType::Long) {
            // 长整数按值传 8B：先压 hi 再压 lo（ECL OBJ id64 实测）。
            if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                return status;
            }
            if (ctx.expr_all_valid) {
                emit_all_to_scalar(ctx, ValueType::Long);
            } else {
                emit_value_to_long(ctx, type_of(ctx, id));
            }
            ctx.emitter.push_r32(Reg::edx);
            ctx.emitter.push_r32(Reg::eax);
            continue;
        }
        if (param_type == ValueType::Statement) {
            // C90-1a：语句型按值传 8B（先压 hi 再压 lo，与长整数同构；
            // ECL 内部方法 ABI b83 §2.1）。整数/逻辑源按符号扩展，
            // 通用型源在下方显式拒绝。
            if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                return status;
            }
            if (ctx.expr_all_valid) {
                return common::Status::failure(
                    "codegen: 语句型形参不能接收通用型实参（ECL 1.2.5.7 "
                    "语句型↔通用型 ABI 有缺陷，不复刻）");
            }
            if (auto status = emit_value_to_statement(ctx, type_of(ctx, id));
                !status.ok()) {
                return status;
            }
            ctx.emitter.push_r32(Reg::edx);
            ctx.emitter.push_r32(Reg::eax);
            continue;
        }
        if (param_type == ValueType::Float) {
            // 用户方法的小数形参压 4B float 原始位（ECL ABI 实测）。
            if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                return status;
            }
            if (ctx.expr_all_valid) {
                emit_all_to_scalar(ctx, ValueType::Float);
            } else {
                emit_value_to_float(ctx, type_of(ctx, id));
            }
            ctx.emitter.push_r32(Reg::eax);
            continue;
        }

        if (param_type == ValueType::Text) {
            // C39-2：所有文本形参已在循环顶部（is_reference 之前）统一
            // 处理，此处不可达；保留空分支保护后续维护者不要误加第二套 ABI。
            return common::Status::failure(
                "codegen: internal: text parameter reached legacy branch");
        }

        if (param_type == ValueType::Binary) {
            // 批 66：所有非数组字节集形参已在 `参考` 分支之前统一按
            // “4B 槽地址”处理；此处不可达（保留保护，禁止再出现按值压栈
            // 的第二套 ABI）。
            return common::Status::failure(
                "codegen: internal: binary parameter reached legacy branch");
        }

        if (param_type == ValueType::Variant) {
            // 批 3i：变体型按 4B 16B VARIANT 块指针传值（被调方借用）。
            // owned 临时块（库返回）在调用返回后由调用方释放。
            if (is_empty_literal(ctx, id)) {
                ctx.emitter.mov_r32_imm32(Reg::eax, 0);
            } else {
                if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                    return status;
                }
                if (type_of(ctx, id) != ValueType::Variant) {
                    return common::Status::failure(
                        "codegen: variant parameter " + std::to_string(i) +
                        " of method " + method_display_name(*target) +
                        " requires a variant argument");
                }
                if (ctx.expr_variant_owned) {
                    owned_variant_param_indices.push_back(i);
                }
            }
            ctx.emitter.push_r32(Reg::eax);
            continue;
        }

        if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
            return status;
        }
        // C9-5：通用型实参进入整数形参：按 dt 分派（ECL p19b = 43）。
        if (ctx.expr_all_valid) {
            emit_all_to_scalar(ctx, ValueType::Int);
        } else {
            emit_value_to_int(ctx, type_of(ctx, id));
        }
        // R14-2：窄整数形参按声明类型截断/扩展后再压栈（ECL 传原始值、
        // 被调方再归一化；这里两侧都归一化，语义一致）。
        emit_normalize_narrow_int(
            ctx, ctx.program.vars[target->params.begin + i].type);
        ctx.emitter.push_r32(Reg::eax);
    }

    // 类方法：self 最后压栈，位于 [ebp+8]；声明参数位于其后。
    const std::uint32_t self_bytes = target_class != nullptr ? 4u : 0u;
    if (callee_clean_abi && link_reserve_bytes != 0) {
        // 实参帧内偏移（不含 self；self 尚未压栈）。链式/临时实参的指针
        // 位于形参槽或其上方 4B（结构/类临时槽）。
        link_param_prefix.assign(target->params.count, 0);
        std::uint32_t running = 0;
        for (std::uint32_t i = 0; i < target->params.count; ++i) {
            link_param_prefix[i] = running;
            running += param_actual_bytes[i];
        }
        link_slot_of_param.assign(target->params.count, 0xFFFFFFFFu);
        std::uint32_t slot = 0;
        const auto save_source = [&](std::uint32_t index, bool plus_four) {
            link_slot_of_param[index] = slot;
            const std::uint32_t source =
                link_param_prefix[index] + (plus_four ? 4u : 0u);
            ctx.emitter.mov_r32_mem(
                Reg::eax, mem(Reg::esp, static_cast<std::int32_t>(source)));
            ctx.emitter.mov_mem_r32(
                mem(Reg::esp,
                    static_cast<std::int32_t>(call_bytes +
                                              external_extra_bytes +
                                              slot * 4u)),
                Reg::eax);
            ++slot;
        };
        // 顺序必须与调用后清理顺序一致（text→bin→variant→参考属性→
        // 结构→类）。
        for (const std::uint32_t index : owned_text_param_indices) {
            save_source(index, false);
        }
        for (const std::uint32_t index : slot_text_param_indices) {
            // 保存的是形参帧内的槽地址（extra 区临时值在 ret N 之后仍由
            // 本方法清理，地址有效），调用后解引用得到最终文本指针。
            save_source(index, false);
        }
        for (const std::uint32_t index : slot_bin_param_indices) {
            // 批 66：同上。保存 4B 槽地址，调用后解引用得到被调方写回的
            // 当前块指针（可能已被替换）。
            save_source(index, false);
        }
        for (const auto& entry : owned_all_scalar_indices) {
            save_source(entry.first, false);
        }
        for (const std::uint32_t index : owned_variant_param_indices) {
            save_source(index, false);
        }
        // R27-C5：temp spill 下结构/类/属性临时块改从 T 区清理，不再依赖
        // “槽地址之上 4B”的相邻假设，无需保存槽。
        const auto saved_via_spill = [&](std::uint32_t index) {
            return temp_spill && index < param_temp_off.size() &&
                   param_temp_off[index] != 0xFFFFFFFFu;
        };
        for (const std::uint32_t index : ref_text_property_indices) {
            if (!saved_via_spill(index)) save_source(index, true);
        }
        for (const std::uint32_t index : owned_struct_param_indices) {
            if (!saved_via_spill(index)) save_source(index, true);
        }
        for (const std::uint32_t index : owned_class_param_indices) {
            if (!saved_via_spill(index)) save_source(index, true);
        }
        const std::uint32_t cleanable = call_bytes + self_bytes;
        if (link_callee_cleanup > cleanable) {
            return common::Status::failure(
                "codegen: LinkImage callee-clean 槽 " +
                std::to_string(link_callee_cleanup) +
                " 大于调用方实参帧 " + std::to_string(cleanable) +
                "（方法 " + method_display_name(*target) + "）");
        }
        // EPK：调用后 caller 先 add esp,12 抵消派发器下移，再越过
        // external/array/temp spill 区到达预留保存槽（R27-C5：EPK 也可能
        // 有 T 区，距离必须叠加 temp_extra_bytes；EPK 的 A/M 恒 0）。
        link_hidden_base =
            is_epk ? external_extra_bytes + temp_extra_bytes +
                         array_extra_bytes + member_owner_bytes
                   : cleanable - link_callee_cleanup + external_extra_bytes;
    }
    // T41：普通 ALL 形参不再发送信任掩码（EDX/ECX 魔数）。调用方按实参
    // 自然宽度压栈，被调方按 ECL 直接读 12B 栈残留。
    const auto emit_direct_call = [&ctx](const UserMethodTarget& callee) {
        const std::size_t call_start = ctx.emitter.size();
        ctx.emitter.call_rel32(0);
        ctx.fixups.push_back(ctx.fixup(
            static_cast<std::uint32_t>(call_start + 1), callee.symbol,
            kRelRel32));
    };
    // G2：`__ecxx_epk_dispatch(cleanup, key, epk_name)`。实参帧已按
    // ECL 外部 ABI 压好；派发器成功时弹出自己的 12B 后尾跳到导出入口，
    // 目标方法以 `ret N`（N=cleanup）清理形参并返回原调用方。
    // 批 82（C82-1）：LinkImage（独立 exe）走 ECL 原生派发——
    //   实参帧 → `mov eax,index` → `call help+0x34`
    // index 是 import 键表下标（同键去重）；help+0x34 由 krnln 装载映像时
    // 填入 trampoline，解析后尾跳到 EPK 导出入口，目标 `ret N` 清形参。
    // 不再需要 `_ecxx_epk_dispatch` / `add esp,12`：EPK 与消费者同一
    // krnln 实例/堆，也无需 `_ecxx_epk_own_text/_bin` 转换。
    const auto emit_epk_call = [&]() -> common::Status {
        if (!is_epk) {
            emit_direct_call(*target);
            return {};
        }
        if (ctx.options.call_abi == CallAbi::kLinkImage) {
            if (ctx.shared == nullptr) {
                return common::Status::failure(
                    "codegen: LinkImage EPK 派发缺少会话共享缓存");
            }
            const std::string& key = epk_dispatch->key_utf8;
            auto& index_map = ctx.shared->epk_import_index;
            std::uint32_t index = 0;
            const auto found = index_map.find(key);
            if (found == index_map.end()) {
                index = static_cast<std::uint32_t>(
                    ctx.shared->epk_import_keys.size());
                index_map.emplace(key, index);
                ctx.shared->epk_import_keys.push_back(key);
            } else {
                index = found->second;
            }
            // `B8 <index>`：操作数登记为 DIR32 伪符号，link_image 收集
            // 映像内偏移写入 import 记录后原样保留 index（基准 0）。
            if (detail::linkimage_diag_enabled()) {
                detail::linkimage_diag(
                    "epkcall method=%s key=%s index=%u code=+%u",
                    std::string(ast::string_at(ctx.program, ctx.method.name))
                        .c_str(),
                    key.c_str(), index,
                    static_cast<unsigned>(ctx.emitter.size()));
            }
            const std::size_t operand = ctx.emitter.size() + 1;
            ctx.emitter.mov_r32_imm32(Reg::eax, index);
            ctx.fixups.push_back(ctx.fixup(
                static_cast<std::uint32_t>(operand),
                kLinkImageEpkImportIndexSymbol, kRelDir32));
            const std::string help_symbol =
                help_symbol_for_offset(0x34);
            emit_extern_call(ctx, help_symbol.c_str());
            return {};
        }
        // shift = 实际形参帧字节（目标方法只看这 N 字节）；generic 形参
        // cleanup=0 时仍需把 4B 实参移到返回地址之后。
        ctx.emitter.push_imm32(call_bytes + self_bytes);
        if (auto status =
                emit_gbk_text_constant(ctx, epk_dispatch->key_utf8);
            !status.ok()) {
            return status;
        }
        ctx.emitter.push_r32(Reg::eax);
        if (auto status =
                emit_gbk_text_constant(ctx, epk_dispatch->epk_name);
            !status.ok()) {
            return status;
        }
        ctx.emitter.push_r32(Reg::eax);
        emit_extern_call(ctx, "_ecxx_epk_dispatch");
        // 派发器把形参下移 12B 覆盖 [cleanup][key][epk_name] 后尾跳转；
        // 目标 `ret N` 返回时 esp 比普通 callee-clean 低 12B。这里补回，
        // 使后续 LinkImage 保存槽/remaining 清理与直接调用一致。
        ctx.emitter.add_r32_imm32(Reg::esp, 12);
        // G3-D：EPK 导出方法可能返回其映像内 const 文本/字节集指针。
        // 在调用边界统一转成宿主堆块（堆返回值原样保留），后续赋值/
        // 实参/丢弃释放都按普通所有权处理，不会把常驻指针交给 MFree。
        if (target->ret_type != 0) {
            const ValueType ret = value_type_from_code(target->ret_type);
            const char* own_symbol =
                ret == ValueType::Text     ? "_ecxx_epk_own_text"
                : ret == ValueType::Binary ? "_ecxx_epk_own_bin"
                                           : nullptr;
            if (own_symbol != nullptr) {
                ctx.emitter.push_r32(Reg::eax);
                emit_extern_call(ctx, own_symbol);
                ctx.emitter.add_r32_imm32(Reg::esp, 4);
            }
        }
        return {};
    };
    if (target_class != nullptr) {
        if (receiver != 0) {
            // 显式接收者暂存在实参帧与所有调用方临时区之上；esp 到接收者
            // 暂存的距离 = 形参帧 + external 文本/数组临时区 + LinkImage
            // 预留保存槽。
            // T5：原实现只加了 link_reserve，漏掉 external_extra_bytes。
            // 模块映像（EPK/LinkImage module）类方法带文本形参时，文本实参
            // 的 4B 临时槽位于 external 区，接收者读取会错位到该槽/保存槽，
            // 被调方把文本指针当成 self 对象写回，破坏后续文本常量
            // （r32-clone-module/p3 的 `c.置文本("hi")` 乱码）。exe 路径
            // external_extra=0，字节不变。
            ctx.emitter.mov_r32_mem(
                Reg::eax,
                mem(Reg::esp,
                    static_cast<std::int32_t>(call_bytes +
                                              external_extra_bytes +
                                              link_reserve_bytes)));
        } else {
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebp, ctx.self_disp));
        }
        ctx.emitter.push_r32(Reg::eax);  // self 位于 [esp]
        if (virtual_candidates.empty()) {
            emit_direct_call(*target);
        } else {
            // 运行期类编号派发：对象块 +0 = 类编号。
            const LabelId done = ctx.emitter.create_label();
            std::vector<std::pair<LabelId, const UserMethodTarget*>>
                branches;
            branches.reserve(virtual_candidates.size());
            // class-model 2a：EAX 是 `&槽`；`[eax]` = 对象块，
            // `[[eax]]` = 对象块 +0 的运行期类编号。
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::eax, 0));
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::ecx, 0));
            for (const VirtualCandidate& candidate : virtual_candidates) {
                const LabelId label = ctx.emitter.create_label();
                emit_class_identity_cmp(ctx, Reg::ecx, *candidate.cls);
                ctx.emitter.jcc_label(Condition::e, label);
                branches.emplace_back(label, candidate.target);
            }
            // 未命中：静态实现（未知/基类运行期编号的安全兜底）。
            emit_direct_call(*target);
            ctx.emitter.jmp_label(done);
            for (const auto& [label, callee] : branches) {
                ctx.emitter.bind_label(label);
                emit_direct_call(*callee);
                ctx.emitter.jmp_label(done);
            }
            ctx.emitter.bind_label(done);
        }
    } else if (auto status = emit_epk_call(); !status.ok()) {
        return status;
    }
    // R14-2：用户方法窄整数（字节/短整数）返回只有 EAX 低 8/16 位有效；
    // 由调用方按声明类型归一化（ECL OBJ §3.4：`and eax,0xff` / `cwde`）。
    if (!as_statement && target->ret_type != 0) {
        emit_normalize_narrow_int(ctx, target->ret_type);
    }
    // 显式接收者先求值并暂存于实参之下；call 之后一并清理，
    // 否则同一表达式内的后续调用/文本连接会读到错位的栈顶。
    // class-model 2a：隐藏帧槽只压 `&槽` 4B；兜底物化在调用栈时为 8B。
    const std::uint32_t receiver_temp_bytes = receiver_frame_bytes;
    const std::uint32_t cleanup_bytes =
        call_bytes + self_bytes + receiver_temp_bytes;

    const ValueType ret_type = value_type_from_code(target->ret_type);
    const bool returns_text = target->ret_type != 0 &&
                              ret_type == ValueType::Text;
    const bool returns_double = target->ret_type != 0 &&
                                ret_type == ValueType::Double;
    const bool returns_bin = target->ret_type != 0 &&
                             ret_type == ValueType::Binary;
    const bool returns_long = target->ret_type != 0 &&
                              (ret_type == ValueType::Long ||
                               ret_type == ValueType::Statement);
    const bool returns_variant = target->ret_type != 0 &&
                                 ret_type == ValueType::Variant;
    const bool returns_struct = ret_struct != nullptr;
    // 组件型支持库对象返回：EDX:EAX = {obj,unit}，与 Long 同样 8B 保存，
    // 避免调用后 owned 临时实参清理改写 EDX 冲掉 unit。
    const bool returns_component =
        target->ret_type != 0 &&
        type_is_support_component(ctx, target->ret_type);
    // C9-5：用户方法声明通用型（0x80000000）返回。被调方按
    // {lo=EAX, hi=EDX, dt=ECX} 写三寄存器（emit_return ALL 分支），
    // 调用方捕获并置 Context::expr_all_valid（generic-runtime-type-plan §3）。
    const bool returns_all = target->ret_type != 0 &&
                             (target->ret_type & ~0x20000000u) == kDtAll &&
                             ret_struct == nullptr && ret_class == nullptr &&
                             !returns_component;

    // class-model 2a：非左值显式接收者（`f().m()`）的临时对象由本方法
    // 拥有；调用后按运行期类 `_销毁` 并 MFree。返回对象若与临时接收者
    // 别名（防御性）则跳过，避免 double-free。销毁期间保存返回值。
    if (temp_receiver_disp != 0) {
        if (returns_double) {
            ctx.emitter.sub_r32_imm32(Reg::esp, 8);
            ctx.emitter.fstp_mem64(mem(Reg::esp));
        } else if (returns_long || returns_component) {
            ctx.emitter.push_r32(Reg::edx);
            ctx.emitter.push_r32(Reg::eax);
        } else if (returns_all) {
            ctx.emitter.push_r32(Reg::ecx);
            ctx.emitter.push_r32(Reg::edx);
            ctx.emitter.push_r32(Reg::eax);
        } else {
            ctx.emitter.push_r32(Reg::eax);
        }
        const LabelId skip = ctx.emitter.create_label();
        ctx.emitter.mov_r32_mem(Reg::eax,
                                mem(Reg::ebp, temp_receiver_disp));
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, skip);
        if (returns_class) {
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
            ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
            ctx.emitter.jcc_label(Condition::e, skip);
        }
        if (auto status = emit_class_free_owned_block(ctx, *target_class);
            !status.ok()) {
            return status;
        }
        ctx.emitter.bind_label(skip);
        ctx.emitter.mov_mem_imm32(mem(Reg::ebp, temp_receiver_disp), 0);
        if (returns_double) {
            ctx.emitter.fld_mem64(mem(Reg::esp));
            ctx.emitter.add_r32_imm32(Reg::esp, 8);
        } else if (returns_long || returns_component) {
            ctx.emitter.pop_r32(Reg::eax);
            ctx.emitter.pop_r32(Reg::edx);
        } else if (returns_all) {
            ctx.emitter.pop_r32(Reg::eax);
            ctx.emitter.pop_r32(Reg::edx);
            ctx.emitter.pop_r32(Reg::ecx);
        } else {
            ctx.emitter.pop_r32(Reg::eax);
        }
    }

    // W35a：方法返回文本的所有权转移给调用方（被调方已保证返回值是独立
    // 堆块）。作为语句丢弃时由调用方释放。
    if (as_statement && returns_text) {
        emit_text_free_eax(ctx);
    }
    // W20c4：字节集返回同理（被调方 Borrowed/Const 已深拷贝、Owned 转移）。
    if (as_statement && returns_bin) {
        emit_bin_free_eax(ctx);
    }
    // 批 3i：变体型返回丢弃时按命令 609 + MFree 释放（被调方已克隆/转移）。
    if (as_statement && returns_variant) {
        emit_variant_clear_free(ctx, Reg::eax);
    }
    // W20c1b：结构返回丢弃时，按 ECL 实测销毁拥有型字段再释放临时块。
    if (as_statement && returns_struct) {
        ctx.emitter.push_r32(Reg::eax);  // 保存返回块
        // C9-3：EPK 返回块内的库元素/类资源属于 EPK 侧实例，语句丢弃时
        // 只释放宿主堆块与文本/字节集等宿主拥有字段，不调用库析构
        // （R9-4 cons_e1 实测 200 次 exit 0）。普通方法仍按 ECL 语义析构。
        if (auto status = emit_struct_destroy_for_layout(
                ctx, *ret_struct, Reg::eax, /*skip_support_lifecycle=*/is_epk);
            !status.ok()) {
            return status;
        }
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
        // 元素型支持库对象返回块：先调库析构命令再 MFree（ECL 返回块由
        // 调用方析构；只释放块会让库内部资源泄漏）。
        {
            ast::Ref lifecycle_ref;
            if (!is_epk && support_element_lifecycle(ctx, *ret_struct, false,
                                                     lifecycle_ref)) {
                if (auto status = emit_support_lifecycle_call(
                        ctx, *ret_struct, Reg::eax, false);
                    !status.ok()) {
                    return status;
                }
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            }
        }
        ctx.emitter.push_r32(Reg::eax);
        emit_heap_call(ctx, "_krnl_MFree");
        ctx.emitter.add_r32_imm32(Reg::esp, 4);
        ctx.emitter.add_r32_imm32(Reg::esp, 4);  // 丢弃保存的块指针
    }
    // C9-5：通用型返回值作为语句丢弃：dt ∈ {文本, 字节集} 时 MFree
    // （ECL p3 OBJ）。必须在临时实参清理前执行，三寄存器此时仍有效。
    if (as_statement && returns_all) {
        emit_all_release_if_owned(ctx);
    }
    // W20c2（本批）：类返回丢弃时按 ECL 实测调用 `_销毁`、释放拥有型字段
    // 并 MFree 对象块。
    if (as_statement && returns_class) {
        if (is_epk) {
            // C9-3：EPK 返回的类对象由 EPK 侧类实现构造；语句丢弃时只
            // MFree 宿主堆对象块，不调用本地副本的 `_销毁`（跨实例释放）。
            ctx.emitter.push_r32(Reg::eax);
            emit_heap_call(ctx, "_krnl_MFree");
            ctx.emitter.add_r32_imm32(Reg::esp, 4);
        } else if (auto status =
                       emit_class_free_owned_block(ctx, *ret_class);
                   !status.ok()) {
            return status;
        }
    }

    // W35a：调用后释放以 owned 临时文本传入的实参（形参按值传递，被调方
    // 只借用）。返回指针先保存；若与某个实参相同则跳过该实参（防御性）。
    // W20c4：owned 临时字节集实参同样释放。
    bool double_dropped = false;
    const bool owned_temp_cleanup =
        !owned_text_param_indices.empty() ||
        !slot_text_param_indices.empty() ||
        !slot_bin_param_indices.empty() ||
        !owned_all_param_indices.empty() ||
        !owned_all_variant_indices.empty() ||
        !owned_all_scalar_indices.empty() ||
        !ref_all_temp_indices.empty() ||
        !ref_all_variant_temp_indices.empty() ||
        !owned_variant_param_indices.empty() ||
        !owned_struct_param_indices.empty() ||
        !owned_class_param_indices.empty() ||
        !ref_text_property_indices.empty() ||
        !ref_text_temp_indices.empty() ||
        !ref_bin_temp_indices.empty() ||
        !link_ref_text_temp_indices.empty() ||
        !link_ref_bin_temp_indices.empty() ||
        !array_temp_param_indices.empty() ||
        !link_array_temp_param_indices.empty();
    // 批 77：COFF 目标为 raw-ret（方法体末尾 `置入代码` 自带 `ret N`）时，
    // 被调方返回后 ESP 比 cdecl 假设高 N 字节。这里先 `sub esp,N` 复位到
    // cdecl 布局，后续 owned 临时清理按原实参帧偏移读取；返回值的保存
    // push 也在复位之后，否则会覆盖最低 N 字节的实参槽。收尾按全量
    // cleanup_bytes 清理（见下方 COFF 清理分支），而非 remaining = 全量-N。
    const bool coff_raw_reset =
        !callee_clean_abi && target->raw_ret_cleanup != 0xFFFFFFFFu &&
        target->raw_ret_cleanup != 0;
    const bool coff_raw_reset_done = coff_raw_reset && owned_temp_cleanup;
    if (coff_raw_reset_done) {
        if (target->raw_ret_cleanup > cleanup_bytes) {
            return common::Status::failure(
                "codegen: raw ret 清理字节 " +
                std::to_string(target->raw_ret_cleanup) +
                " 大于调用方实参帧 " + std::to_string(cleanup_bytes) +
                "（方法 " + method_display_name(*target) + "）");
        }
        ctx.emitter.sub_r32_imm32(Reg::esp, target->raw_ret_cleanup);
    }
    if (owned_temp_cleanup) {
        std::uint32_t prefix = 0;
        std::vector<std::uint32_t> param_offsets(target->params.count, 0);
        for (std::uint32_t i = 0; i < target->params.count; ++i) {
            param_offsets[i] = self_bytes + prefix;
            prefix += param_actual_bytes[i];
        }
        std::uint32_t saved = 0;
        // LinkImage：`ret N` 已弹掉实参帧最低的 N 字节，指针从调用前
        // 复制到预留区的保存槽读取；非 LinkImage 保持原有实参帧偏移。
        const auto cleanup_offset = [&](std::uint32_t index, bool plus_four) {
            if (callee_clean_abi &&
                index < link_slot_of_param.size() &&
                link_slot_of_param[index] != 0xFFFFFFFFu) {
                return link_hidden_base + link_slot_of_param[index] * 4u +
                       saved;
            }
            return param_offsets[index] + saved + (plus_four ? 4u : 0u);
        };
        if (!as_statement) {
            if (returns_double) {
                ctx.emitter.sub_r32_imm32(Reg::esp, 8);
                ctx.emitter.fstp_mem64(mem(Reg::esp));
                saved = 8;
            } else if (returns_long || returns_component) {
                ctx.emitter.push_r32(Reg::edx);
                ctx.emitter.push_r32(Reg::eax);
                saved = 8;
            } else if (returns_all) {
                // C9-5：ALL 三寄存器 {lo=EAX, hi=EDX, dt=ECX} 整组保活。
                ctx.emitter.push_r32(Reg::ecx);
                ctx.emitter.push_r32(Reg::edx);
                ctx.emitter.push_r32(Reg::eax);
                saved = 12;
            } else {
                ctx.emitter.push_r32(Reg::eax);
                saved = 4;
            }
        } else if (returns_double) {
            // 语句丢弃 double 返回：先存入栈，释放后再弹掉，保证 x87 平衡。
            ctx.emitter.sub_r32_imm32(Reg::esp, 8);
            ctx.emitter.fstp_mem64(mem(Reg::esp));
            saved = 8;
            double_dropped = true;
        }
        // R27-C4：temp spill 区基址（COFF）。esp 指向 self（类方法）或
        // param0 帧首；跳过 self + 声明帧 + M + A 即达 T 区首。返回值保存
        // 栈（saved）也会下移 esp，必须在保存之后计算。
        const std::uint32_t temp_base =
            self_bytes + call_bytes - temp_extra_bytes -
            link_callee_cleanup + saved;
        for (const std::uint32_t index : owned_text_param_indices) {
            const std::uint32_t offset = cleanup_offset(index, false);
            const bool alias_check =
                !as_statement && (returns_text || returns_all);
            LabelId skip = 0;
            if (alias_check) {
                skip = ctx.emitter.create_label();
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip);
            } else {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
            }
            emit_text_free_eax(ctx);
            if (alias_check) ctx.emitter.bind_label(skip);
        }
        // LinkImage 内部调用导出方法：owned 文本实参位于 extra 区 4B 槽，
        // 先从保存的槽地址读出最终指针（被调方可能写回新值）再释放。
        for (const std::uint32_t index : slot_text_param_indices) {
            const std::uint32_t offset = cleanup_offset(index, false);
            const bool alias_check =
                !as_statement && (returns_text || returns_all);
            LabelId skip = 0;
            if (alias_check) {
                skip = ctx.emitter.create_label();
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::eax));
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip);
            } else {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::eax));
            }
            emit_text_free_eax(ctx);
            if (alias_check) ctx.emitter.bind_label(skip);
        }
        // 批 66：字节集临时槽（右值/字面量/ALL/空/省略）。ECL 在调用后
        // 读**槽当前值**（被调方可能已释放旧块并写回新块）再 MFree：
        //   * COFF/EPK 派发：HeapValidate 门控（const/静态块判假跳过）；
        //   * LinkImage 非 EPK：无 HeapValidate，改用“原始 owner + 原始
        //     指针”比较门控：原始块 Owned → 无条件释放当前值；否则仅当
        //     当前值 != 原始指针（被调方替换过）时释放。
        for (const std::uint32_t index : slot_bin_param_indices) {
            const std::uint32_t offset = cleanup_offset(index, false);
            const bool alias_check =
                !as_statement && (returns_bin || returns_all);
            LabelId skip = 0;
            if (alias_check) {
                skip = ctx.emitter.create_label();
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::eax));
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip);
            } else {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::eax));
            }
            const bool link_gated =
                link_image_abi && !is_epk && temp_spill &&
                index < param_array_orig_off.size() &&
                param_array_orig_off[index] != 0xFFFFFFFFu &&
                param_bin_owned_off[index] != 0xFFFFFFFFu;
            if (link_gated) {
                const std::int32_t orig_off = static_cast<std::int32_t>(
                    temp_base + param_array_orig_off[index]);
                const std::int32_t owned_off = static_cast<std::int32_t>(
                    temp_base + param_bin_owned_off[index]);
                const LabelId free_now = ctx.emitter.create_label();
                const LabelId done = ctx.emitter.create_label();
                ctx.emitter.mov_r32_mem(Reg::ecx,
                                        mem(Reg::esp, owned_off));
                ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
                ctx.emitter.jcc_label(Condition::ne, free_now);
                ctx.emitter.mov_r32_mem(Reg::ecx,
                                        mem(Reg::esp, orig_off));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, done);
                ctx.emitter.bind_label(free_now);
                ctx.emitter.push_r32(Reg::eax);
                emit_heap_call(ctx, "_krnl_MFree");
                ctx.emitter.add_r32_imm32(Reg::esp, 4);
                ctx.emitter.bind_label(done);
            } else {
                emit_safe_text_free_eax(ctx);
            }
            if (alias_check) ctx.emitter.bind_label(skip);
        }
        // 批 68：普通 ALL 形参实参帧里的 12B MDATA。owned ALL 值/具体
        // 文本/字节集装箱产生的临时块被调方只借用，调用后按 dt 释放
        // （dt∈{文本,字节集} 且 lo≠0；与返回指针别名时跳过）。
        for (const std::uint32_t index : owned_all_param_indices) {
            const std::uint32_t offset = cleanup_offset(index, false);
            const bool alias_check =
                !as_statement &&
                (returns_text || returns_bin || returns_all);
            LabelId skip = 0;
            if (alias_check) {
                skip = ctx.emitter.create_label();
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip);
            } else {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
            }
            ctx.emitter.mov_r32_mem(
                Reg::ecx, mem(Reg::esp, offset + 8));
            emit_all_release_if_owned(ctx);
            if (alias_check) ctx.emitter.bind_label(skip);
        }
        // B106 缺陷 B：普通 `通用型` 形参的 owned 变体型临时实参。lo 即 16B
        // VARIANT 块指针；不按 dt 分派，直接 VariantClear+MFree（ECL OBJ：
        // 变体型进通用型形参后由调用方清理）。与返回块别名时跳过。
        for (const std::uint32_t index : owned_all_variant_indices) {
            const std::uint32_t offset = cleanup_offset(index, false);
            const bool alias_check =
                !as_statement && (returns_variant || returns_all);
            LabelId skip = 0;
            if (alias_check) {
                skip = ctx.emitter.create_label();
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip);
            } else {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
            }
            emit_variant_clear_free(ctx, Reg::eax);
            if (alias_check) ctx.emitter.bind_label(skip);
        }
        // 批 101：普通 ALL present 实参以 4B 原值传递的 owned 临时文本/
        // 字节集（静态类型已知，直接按其类型释放；与返回指针别名时跳过）。
        for (const auto& entry : owned_all_scalar_indices) {
            const std::uint32_t index = entry.first;
            const bool is_bin = entry.second;
            const std::uint32_t offset = cleanup_offset(index, false);
            const bool alias_check =
                !as_statement &&
                (returns_text || returns_bin || returns_all);
            LabelId skip = 0;
            if (alias_check) {
                skip = ctx.emitter.create_label();
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip);
            } else {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
            }
            if (is_bin) {
                emit_bin_free_eax(ctx);
            } else {
                emit_text_free_eax(ctx);
            }
            if (alias_check) ctx.emitter.bind_label(skip);
        }
        // 批 68：`参考 通用型` 装箱的 12B 临时槽同理（temp spill 区）。
        for (const std::uint32_t index : ref_all_temp_indices) {
            const std::uint32_t offset =
                temp_spill ? temp_base + param_temp_off[index]
                           : cleanup_offset(index, true);
            const bool alias_check =
                !as_statement &&
                (returns_text || returns_bin || returns_all);
            LabelId skip = 0;
            if (alias_check) {
                skip = ctx.emitter.create_label();
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip);
            } else {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
            }
            ctx.emitter.mov_r32_mem(
                Reg::ecx, mem(Reg::esp, offset + 8));
            emit_all_release_if_owned(ctx);
            if (alias_check) ctx.emitter.bind_label(skip);
        }
        // B106 缺陷 C：`参考 通用型` 的 owned 变体型临时槽（all_ref_aggregate
        // 通用非左值路径，槽内 4B 为 16B VARIANT 块指针）。调用后直接
        // VariantClear+MFree，ECL OBJ（tmp/b106/refall）为黄金。与返回块
        // 别名时跳过。
        for (const std::uint32_t index : ref_all_variant_temp_indices) {
            const std::uint32_t offset =
                temp_spill ? temp_base + param_temp_off[index]
                           : cleanup_offset(index, true);
            const bool alias_check =
                !as_statement && (returns_variant || returns_all);
            LabelId skip = 0;
            if (alias_check) {
                skip = ctx.emitter.create_label();
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip);
            } else {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
            }
            emit_variant_clear_free(ctx, Reg::eax);
            if (alias_check) ctx.emitter.bind_label(skip);
        }
        // 批 3i：释放 owned Variant 临时实参（VariantClear + MFree）。
        for (const std::uint32_t index : owned_variant_param_indices) {
            const std::uint32_t offset = cleanup_offset(index, false);
            const bool alias_check = !as_statement && returns_variant;
            LabelId skip = 0;
            if (alias_check) {
                skip = ctx.emitter.create_label();
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip);
            } else {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
            }
            emit_variant_clear_free(ctx, Reg::eax);
            if (alias_check) ctx.emitter.bind_label(skip);
        }
        // R27-C4：释放非左值 `参考 文本型/字节集` 临时块（只放块）。槽内
        // 是调用方拥有的临时串；ECL OBJ 在调用后读槽当前值 MFree。放在
        // 返回值保存之后；与返回指针别名时跳过（防御性）。
        for (const std::uint32_t index : ref_text_temp_indices) {
            const std::uint32_t offset =
                temp_spill ? temp_base + param_temp_off[index]
                                : cleanup_offset(index, true);
            const bool alias_check =
                !as_statement && (returns_text || returns_all);
            LabelId skip = 0;
            if (alias_check) {
                skip = ctx.emitter.create_label();
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip);
            } else {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
            }
            // 门控释放（HeapValidate）：静态/借用指针判假跳过，只放堆块。
            emit_safe_text_free_eax(ctx);
            if (alias_check) ctx.emitter.bind_label(skip);
        }
        for (const std::uint32_t index : ref_bin_temp_indices) {
            const std::uint32_t offset =
                temp_spill ? temp_base + param_temp_off[index]
                                : cleanup_offset(index, true);
            const bool alias_check =
                !as_statement && (returns_bin || returns_all);
            LabelId skip = 0;
            if (alias_check) {
                skip = ctx.emitter.create_label();
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip);
            } else {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
            }
            emit_bin_free_eax(ctx);
            if (alias_check) ctx.emitter.bind_label(skip);
        }
        // R27-C5：LinkImage 参考文本/字节集非左值临时块。LinkImage 方法码
        // 不能引用 HeapValidate，改用“槽当前值 vs 原始块指针”比较门控：
        // 相等 = 仍是调用方拥有的临时块 → help+0x20 释放；不等 = 被调方
        // 写回了新值（所有权不明）→ 跳过，避免 double free。只放块。
        for (const std::uint32_t index : link_ref_text_temp_indices) {
            if (param_array_orig_off[index] == 0xFFFFFFFFu) continue;
            const std::int32_t offset = static_cast<std::int32_t>(
                temp_base + param_temp_off[index]);
            const std::int32_t orig_offset = static_cast<std::int32_t>(
                temp_base + param_array_orig_off[index]);
            const LabelId skip = ctx.emitter.create_label();
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, orig_offset));
            ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
            ctx.emitter.jcc_label(Condition::ne, skip);
            if (!as_statement && (returns_text || returns_all)) {
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip);
            }
            ctx.emitter.push_r32(Reg::eax);
            emit_heap_call(ctx, "_krnl_MFree");
            ctx.emitter.add_r32_imm32(Reg::esp, 4);
            ctx.emitter.bind_label(skip);
        }
        for (const std::uint32_t index : link_ref_bin_temp_indices) {
            if (param_array_orig_off[index] == 0xFFFFFFFFu) continue;
            const std::int32_t offset = static_cast<std::int32_t>(
                temp_base + param_temp_off[index]);
            const std::int32_t orig_offset = static_cast<std::int32_t>(
                temp_base + param_array_orig_off[index]);
            const LabelId skip = ctx.emitter.create_label();
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, orig_offset));
            ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
            ctx.emitter.jcc_label(Condition::ne, skip);
            if (!as_statement && (returns_bin || returns_all)) {
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip);
            }
            ctx.emitter.push_r32(Reg::eax);
            emit_heap_call(ctx, "_krnl_MFree");
            ctx.emitter.add_r32_imm32(Reg::esp, 4);
            ctx.emitter.bind_label(skip);
        }
        // W24：释放参考实参为控件/窗口文本属性时由 MReadProperty 产生的
        // 临时串（旧行为：临时槽位于实参槽地址之上 4B；R27-C4 COFF 下
        // 改从 temp spill 区读取）。
        for (const std::uint32_t index : ref_text_property_indices) {
            const std::uint32_t offset =
                temp_spill ? temp_base + param_temp_off[index]
                                : cleanup_offset(index, true);
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
            emit_text_free_eax(ctx);
        }
        // W20c1b：释放以结构返回值临时块充当的实参。实参帧里 [槽][&槽]
        // 相邻，块指针位于 &槽 之上 4B（offset+4）；块内容已被被调方借用，
        // 返回后销毁拥有型字段再释放块（ECL 实测同样清理）。
        for (const std::uint32_t index : owned_struct_param_indices) {
            const StructLayout* layout = param_struct_layouts[index];
            if (layout == nullptr) continue;
            const std::uint32_t offset =
                temp_spill ? temp_base + param_temp_off[index]
                                : cleanup_offset(index, true);
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
            ctx.emitter.push_r32(Reg::eax);  // 保存临时块
            if (auto status = emit_struct_destroy_for_layout(
                    ctx, *layout, Reg::eax, false);
                !status.ok()) {
                return status;
            }
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            {
                ast::Ref lifecycle_ref;
                if (support_element_lifecycle(ctx, *layout, false,
                                              lifecycle_ref)) {
                    if (auto status = emit_support_lifecycle_call(
                            ctx, *layout, Reg::eax, false);
                        !status.ok()) {
                        return status;
                    }
                    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
                }
            }
            ctx.emitter.push_r32(Reg::eax);
            emit_heap_call(ctx, "_krnl_MFree");
            ctx.emitter.add_r32_imm32(Reg::esp, 4);
            ctx.emitter.add_r32_imm32(Reg::esp, 4);  // 丢弃保存的块指针
        }
        // W20c2（本批）：销毁以 owned 类返回值充当的临时实参。实参帧里
        // [槽地址][临时槽] 相邻，对象块指针位于槽地址之上 4B（offset+4）；
        // 调用后按运行期类 `_销毁`、释放拥有型字段并 MFree 对象块。
        // 若返回值与被清理的临时块别名（防御性），跳过以免 double free。
        for (const std::uint32_t index : owned_class_param_indices) {
            const ClassLayout* layout = param_classes[index];
            if (layout == nullptr) continue;
            const std::uint32_t offset =
                temp_spill ? temp_base + param_temp_off[index]
                                : cleanup_offset(index, true);
            const bool alias_check = !as_statement && returns_class;
            LabelId skip = 0;
            if (alias_check) {
                skip = ctx.emitter.create_label();
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip);
            }
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
            if (auto status = emit_class_free_owned_block(ctx, *layout);
                !status.ok()) {
                return status;
            }
            if (alias_check) ctx.emitter.bind_label(skip);
        }
        // R26-C5：释放数组字面量/省略可空数组临时槽的“当前块”。被调方
        // `重定义数组` 会把新堆块经槽地址写回，调用方返回后必须释放，
        // 否则每次调用泄漏一个数组块（ECL 在调用后无条件 MFree 临时槽）。
        // 只释放块、不释放元素（与 ECL 一致）。HeapValidate 门控：静态
        // 字面量块 / 调用方栈内 inline 块 / 空槽 0 判假跳过；被调方分配的
        // _krnl_MMalloc 块判真后 MFree。位置在返回值保存到安全槽之后。
        if (!array_temp_param_indices.empty() ||
            !link_array_temp_param_indices.empty()) {
            // esp 指向 self（类方法）或 param0 帧首；跳过 self 与实参帧、
            // 成员数组 owner 区即达 array extra 区首（array extra 在
            // member owner 之上）。R27-C4：temp spill 区 T 又在 array extra
            // 之上，故基址要同时减去 temp_extra_bytes。LinkImage/EPK 的被
            // 调方 `ret N` 已弹掉最低 N 字节，故再减去 link_callee_cleanup
            // （COFF 为 0，逐字节不变）。EPK 的 array_extra_bytes=0，临时
            // 槽偏移落在 external 区，基址 = external 区首（= M+A+T，EPK
            // 的 M/A 恒 0）；R27-C5 起 EPK 也可能有 T 区，故不再恒为 0。
            const std::uint32_t array_base =
                is_epk ? temp_extra_bytes + array_extra_bytes +
                             member_owner_bytes + saved
                       : self_bytes + call_bytes - array_extra_bytes -
                             temp_extra_bytes - link_callee_cleanup + saved;
            for (const std::uint32_t index : array_temp_param_indices) {
                const std::uint32_t offset =
                    array_base + param_array_temp_off[index];
                ctx.emitter.mov_r32_mem(
                    Reg::eax,
                    mem(Reg::esp, static_cast<std::int32_t>(offset)));
                emit_safe_text_free_eax(ctx);
            }
            // R27-C3：LinkImage 内部调用不能引用 HeapValidate（help 向量
            // 无此项），改用“当前块 vs 原始块指针”比较门控：
            //   temp == orig → 未被替换（静态/栈块/空槽）→ 跳过；
            //   temp != orig → 被调方写回新堆块 → help+0x20 MFree。
            // 只释放块、不释放元素（与 ECL 一致）。
            for (const std::uint32_t index : link_array_temp_param_indices) {
                if (param_array_orig_off[index] == 0xFFFFFFFFu) continue;
                const std::int32_t offset = static_cast<std::int32_t>(
                    array_base + param_array_temp_off[index]);
                const std::int32_t orig_offset = static_cast<std::int32_t>(
                    array_base + param_array_orig_off[index]);
                const LabelId skip = ctx.emitter.create_label();
                ctx.emitter.mov_r32_mem(Reg::eax,
                                        mem(Reg::esp, offset));
                ctx.emitter.mov_r32_mem(Reg::ecx,
                                        mem(Reg::esp, orig_offset));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip);
                // 走 LinkImage help+0x20（_krnl_MFree）；宿主负责门控。
                ctx.emitter.push_r32(Reg::eax);
                emit_heap_call(ctx, "_krnl_MFree");
                ctx.emitter.add_r32_imm32(Reg::esp, 4);
                ctx.emitter.bind_label(skip);
            }
        }
        if (!as_statement) {
            if (returns_double) {
                ctx.emitter.fld_mem64(mem(Reg::esp));
                ctx.emitter.add_r32_imm32(Reg::esp, 8);
            } else if (returns_long || returns_component) {
                ctx.emitter.pop_r32(Reg::eax);
                ctx.emitter.pop_r32(Reg::edx);
            } else if (returns_all) {
                ctx.emitter.pop_r32(Reg::eax);
                ctx.emitter.pop_r32(Reg::edx);
                ctx.emitter.pop_r32(Reg::ecx);
            } else {
                ctx.emitter.pop_r32(Reg::eax);
            }
        } else if (double_dropped) {
            ctx.emitter.add_r32_imm32(Reg::esp, 8);
        }
        if (as_statement && returns_double) double_dropped = true;
    }

    if (callee_clean_abi) {
        // 被调方 `ret N` 已清理形参槽 + self；调用方只清剩余部分
        // （ecxx 数组实参多出的所有权标志、临时槽、预留保存槽、显式
        // 接收者暂存）。
        const std::uint32_t pushed = call_bytes + self_bytes +
                                     link_reserve_bytes +
                                     external_extra_bytes +
                                     receiver_temp_bytes;
        if (link_callee_cleanup > pushed) {
            return common::Status::failure(
                "codegen: LinkImage callee-clean 槽 " +
                std::to_string(link_callee_cleanup) +
                " 大于调用方压栈 " + std::to_string(pushed) +
                "（方法 " + method_display_name(*target) + "）");
        }
        const std::uint32_t remaining = pushed - link_callee_cleanup;
        if (remaining != 0) {
            ctx.emitter.add_r32_imm32(Reg::esp, remaining);
        }
    } else if (cleanup_bytes != 0) {
        // 批 61：目标方法体末尾的 `置入代码` 自带 `ret`/`ret imm16` 时，
        // 被调方已弹出 raw_ret_cleanup 字节实参帧（ECL callee-clean 语义），
        // 调用方只清剩余部分（显式接收者暂存、数组所有权标志差量等）。
        // 与上方 LinkImage 的 `remaining = pushed - link_callee_cleanup`
        // 同构。
        std::uint32_t remaining = cleanup_bytes;
        if (target->raw_ret_cleanup != 0xFFFFFFFFu) {
            if (target->raw_ret_cleanup > cleanup_bytes) {
                return common::Status::failure(
                    "codegen: raw ret 清理字节 " +
                    std::to_string(target->raw_ret_cleanup) +
                    " 大于调用方实参帧 " + std::to_string(cleanup_bytes) +
                    "（方法 " + method_display_name(*target) + "）");
            }
            // 批 77：进入 owned 临时清理时已在块前 `sub esp,N` 复位，
            // 这里按全量清理；否则沿用批 61 的差值清理。
            if (!coff_raw_reset_done) {
                remaining -= target->raw_ret_cleanup;
            }
        }
        if (remaining != 0) {
            ctx.emitter.add_r32_imm32(Reg::esp, remaining);
        }
    }

    ++ctx.user_calls;
    const UserMethodTarget* self = find_user_target(ctx, ctx.method.tag);
    if (self != nullptr && self->index == target->index) {
        ++ctx.recursive_calls;
    }

    if (as_statement) {
        // 语句丢弃返回值；double 的 st0 必须弹出保持 x87 平衡
        //（上面的临时实参清理已弹过时不再重复）。
        if (returns_double &&
            ((owned_text_param_indices.empty() &&
              slot_text_param_indices.empty() &&
              slot_bin_param_indices.empty() &&
              owned_struct_param_indices.empty() &&
              owned_class_param_indices.empty()) ||
             !double_dropped)) {
            ctx.emitter.fstp_st(0);
        }
    } else if (result_type != nullptr) {
        *result_type = returns_struct ? ValueType::Struct : ret_type;
    }
    ctx.expr_owner = returns_text ? TextOwner::Owned : TextOwner::None;
    ctx.expr_bin_owner = returns_bin ? BinOwner::Owned : BinOwner::None;
    ctx.expr_variant_owned = returns_variant && !as_statement;
    // C9-5：通用型返回值携带运行期 dt（ECX = 0x80000004 文本 /
    // 0x80000301 整数…）；文本/字节集块归调用方（赋值接管、消费释放）。
    ctx.expr_all_valid = returns_all && !as_statement;
    ctx.expr_all_owned = returns_all && !as_statement;
    ctx.expr_struct_owner =
        returns_struct && !as_statement ? StructOwner::Owned
                                        : StructOwner::None;
    // W20c2（本批）：类返回值块所有权转移给调用方（非语句位置）。
    ctx.expr_class_owner =
        returns_class && !as_statement ? ClassOwner::Owned
                                       : ClassOwner::None;
    return {};
}

// 普通用户方法调用（保持既有接口）。
common::Status emit_user_call(Context& ctx, const ast::Ref& ref, bool as_statement, ast::Range args, ast::ExprId receiver, ValueType* result_type) {
    return emit_user_call_impl(ctx, ref, as_statement, args, receiver,
                               result_type, nullptr, nullptr);
}

// G2：声明式模块（0x0D 外部易包）调用。以消费者声明桩的签名/形参布局
// 编组实参，运行期按 `<方法名>@<GUID>` 在已加载 EPK 中查找并尾跳转。
}  // namespace detail
}  // namespace ecxx::codegen
