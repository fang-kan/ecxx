#include "codegen/method_codegen_internal.h"

namespace ecxx::codegen {
namespace detail {
// 数组返回调用：库命令元数据 CMD_INFO.state bit6（0x40）表示返回数组，
// 返回值是 ECL 数组块（`{nDims,dims...,elements...}`）。用户方法返回类型
// 也可带 DT_IS_ARY（0x20000000）。返回 false 表示不是数组返回调用；调用方
// 据此区分标量调用与可整体赋值的数组源。
bool call_returns_array_value(Context& ctx, const ast::Expr& expr,
                              ValueType& element_type,
                              std::uint32_t& element_type_code) {
    if (expr.kind != ast::ExprKind::CallExpr) return false;
    const ast::Ref* ref = ast::ref_at(ctx.program, expr.ref);
    if (ref == nullptr) return false;
    if (ref->kind == ast::RefKind::Method) {
        const ast::Method* method = nullptr;
        if (ctx.options.user_methods != nullptr) {
            const auto found = ctx.options.user_methods->by_tag.find(ref->tag);
            if (found != ctx.options.user_methods->by_tag.end() &&
                found->second < ctx.program.methods.size()) {
                method = &ctx.program.methods[found->second];
            }
        }
        if (method == nullptr) {
            for (const ast::Method& candidate : ctx.program.methods) {
                if (candidate.tag == ref->tag) {
                    method = &candidate;
                    break;
                }
            }
        }
        if (method == nullptr || (method->ret_type & 0x20000000u) == 0) {
            return false;
        }
        element_type_code = method->ret_type & ~0x20000000u;
        element_type = value_type_from_code(element_type_code);
        return true;
    }
    if (ref->kind != ast::RefKind::Core && ref->kind != ast::RefKind::Lib) {
        return false;
    }
    const libmeta::LibraryInfo* info = library_metadata_for_ref(ctx, *ref);
    if (info == nullptr || ref->tag >= info->commands.size()) return false;
    const libmeta::CommandInfo& command = info->commands[ref->tag];
    const bool returns_array = (command.state & 0x40u) != 0 ||
                               (command.ret_type & 0x20000000u) != 0;
    if (!returns_array) return false;
    std::uint32_t raw = command.ret_type & ~0x20000000u;
    // 库元数据的返回类型可能是库内类型下标（如 eAPI `取系统进程列表`
    // ret=9 = `进程信息`），与变量/参数声明同规则打包为
    // `(lib_high << 16) | low`（同 expression_type_code 的打包规则），
    // 否则结构元素数组的类型匹配会误判。系统类型 0x8000xxxx、0 和已带
    // 高 16 位的类型码保持不变。
    if (raw != 0 && (raw & 0xFFFF0000u) == 0) {
        std::uint32_t high = 0;
        if (ref->kind == ast::RefKind::Core) {
            high = 1u;
        } else if (ref->module_lib != ast::kNoModuleLibrary &&
                   ref->module_lib < ctx.program.module_libraries.size()) {
            high = kModuleLibTypeBase + ref->module_lib;
        } else if (ref->lib != 0xFFFFu) {
            high = static_cast<std::uint32_t>(ref->lib) + 1u;
        }
        if (high != 0) raw = (high << 16) | raw;
    }
    element_type_code = raw;
    element_type = value_type_from_code(element_type_code);
    return true;
}

namespace {
common::Result<ValueType> infer_children(Context& ctx, const ast::Expr& expr,
                                         std::uint32_t depth,
                                         ValueType& left, ValueType& right);
common::Result<TypeEnumValue> resolve_type_enum_value(
    Context& ctx, const ast::Expr& expr);
common::Result<ValueType> infer_select_type(Context& ctx,
                                            const ast::Expr& expr,
                                            std::uint32_t depth);
void emit_store_data_long(Context& ctx, const DataVariable& data,
                          std::uint32_t offset = 0);
common::Status emit_bin_static_block(Context& ctx,
                                     const std::uint8_t* data,
                                     std::size_t count);
bool is_byteset_select_literal(Context& ctx, ast::ExprId id);
common::Status resolve_array_literal_scalar(Context& ctx,
                                            const ast::Expr& element,
                                            ast::LitKind& kind,
                                            std::uint64_t& value);
common::Status emit_text_array_literal_heap(Context& ctx,
                                            const ast::Expr& expr);
common::Status emit_array_literal(Context& ctx, const ast::Expr& expr);
common::Status emit_expr_node(Context& ctx, ast::ExprId id,
                              std::uint32_t depth);
TextOwner default_text_owner(Context& ctx, ast::ExprId id);
BinOwner default_bin_owner(Context& ctx, ast::ExprId id);
common::Result<ValueType> infer_children(Context& ctx, const ast::Expr& expr,
                                         std::uint32_t depth,
                                         ValueType& left, ValueType& right) {
    if (expr.kids.count != 2) {
        return common::Status::failure(
            "codegen: binary operator requires two operands");
    }
    if (expr.kids.begin + expr.kids.count > ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: expression child index out of range");
    }
    auto lhs = infer_expr(ctx, ctx.program.arena.expr_children[expr.kids.begin],
                          depth + 1);
    if (!lhs.ok()) return lhs.status();
    auto rhs = infer_expr(
        ctx, ctx.program.arena.expr_children[expr.kids.begin + 1], depth + 1);
    if (!rhs.ok()) return rhs.status();
    left = lhs.value();
    right = rhs.value();
    return ValueType::Int;
}

// 库类型枚举常量（`.e` 段 5 opcode 0x23）。字节码只存
// `code = (lib+1)<<16 | (type_index+1)` 与元素序号；没有字面值。ECL 中
// 该字面量取元素声明的默认值（LIB_DATA_TYPE_ELEMENT::m_nDefault；与
// `support_enum_element` 对 LDT_ENUM 成员的处理一致）。元素默认值在
// 本机 `.fne` 元数据里按需读取，不依赖预生成 JSON。
common::Result<TypeEnumValue> resolve_type_enum_value(
    Context& ctx, const ast::Expr& expr) {
    const ast::Ref* ref = ast::ref_at(ctx.program, expr.ref);
    if (ref == nullptr || ref->kind != ast::RefKind::TypeEnum) {
        return common::Status::failure(
            "codegen: type enum literal has no type reference");
    }
    if (ref->module_lib == ast::kNoModuleLibrary &&
        ref->lib >= ctx.program.libraries.size()) {
        return common::Status::failure(
            "codegen: 类型枚举支持库索引越界: " + std::to_string(ref->lib));
    }
    const std::string short_name = library_short_name(ctx, *ref);
    const libmeta::LibraryInfo* info = nullptr;
    if (short_name == "krnln") {
        if (auto status = ensure_krnln(ctx, ref->lib); !status.ok()) {
            return status;
        }
        info = ctx.krnln;
    } else {
        auto metadata = static_library_metadata(ctx, short_name);
        if (!metadata.ok()) return metadata.status();
        info = metadata.value();
    }
    if (info == nullptr) {
        return common::Status::failure(
            "codegen: 类型枚举缺少支持库元数据: " + short_name);
    }
    const std::uint32_t type_field = ref->tag & 0xFFFFu;
    if (type_field == 0 || type_field - 1 >= info->types.size()) {
        return common::Status::failure(
            "codegen: 类型枚举类型序号越界: " +
            std::to_string(type_field));
    }
    const libmeta::DataTypeInfo& type = info->types[type_field - 1];
    // R23-4：u32c 是 0x23 的原始元素字段（0=缺省，非 0 为 1 基），
    // 元数据元素表是 0 基，因此非 0 时减 1。
    const std::uint32_t element_index =
        expr.u32c == 0 ? 0 : expr.u32c - 1;
    if (element_index >= type.elements.size()) {
        return common::Status::failure(
            "codegen: 类型枚举元素序号越界: " +
            std::to_string(element_index) + "（类型 \"" + type.name +
            "\" 元素数 " + std::to_string(type.elements.size()) + "）");
    }
    const libmeta::DataTypeElementInfo& element =
        type.elements[element_index];
    TypeEnumValue out;
    out.type = value_type_from_code(element.type);
    if (out.type == ValueType::Text) {
        if (element.has_default()) out.text = element.default_text;
    } else if (out.type == ValueType::Double) {
        out.double_value = static_cast<double>(element.default_value);
    } else {
        out.int_value = static_cast<std::uint32_t>(element.default_value);
    }
    return out;
}

// `选择(cond, a, b)`（krnln 命令 201，reserved 40，fn==NULL）：ECL 实测
// 三个实参**全部求值**（先 cond、再 a、再 b），返回选中分支的值。静态类型
// 取两分支的共同类型；`空` 字面量向另一分支类型靠拢；通用型分支不参与
// 冲突，混合时结果取具体分支类型（N5-1 证据 tmp/n5-all/p1-select）。
common::Result<ValueType> infer_select_type(Context& ctx,
                                            const ast::Expr& expr,
                                            std::uint32_t depth) {
    auto inferred = infer_select_choose(ctx, expr, depth, false);
    if (!inferred.ok()) return inferred.status();
    return inferred.value().type;
}

// `多项选择(index, v1, v2, …)`（krnln 命令 202，reserved 41，fn==NULL）。
// ECL 语义（参考 et/docs/exe-semantics.md §1.4，W102 实测）：
//   - 索引与全部分支实参按源码顺序**急切求值**（未选分支也会求值）；
//   - 常量索引必须在 1..N，越界报 ECL 10085；
//   - 运行期越界是 ECL 未定义路径；ecxx 返回零值并析构已求值临时盒。
// 分支类型采用与 `选择` 相同的共同类型规则（Empty 向另一分支靠拢）。
void emit_store_data_long(Context& ctx, const DataVariable& data, std::uint32_t offset) {
    const std::size_t lo = ctx.emitter.size();
    ctx.emitter.mov_mem_r32(mem_abs(offset), Reg::eax);
    ctx.fixups.push_back(ctx.fixup(
        static_cast<std::uint32_t>(lo + 2), data.symbol));
    const std::size_t hi = ctx.emitter.size();
    ctx.emitter.mov_mem_r32(mem_abs(offset + 4), Reg::edx);
    ctx.fixups.push_back(ctx.fixup(
        static_cast<std::uint32_t>(hi + 2), data.symbol));
}

common::Status emit_bin_static_block(Context& ctx,
                                     const std::uint8_t* data,
                                     std::size_t count) {
    StaticBlock block;
    block.symbol = "__ecxx_binconst_" + symbol_scope_id(ctx) + "_" +
                   std::to_string(ctx.static_blocks.size());
    block.bytes.assign(kBinHeaderSize + count, 0);
    block.bytes[0] = 1;
    block.bytes[4] = static_cast<std::uint8_t>(count & 0xFFu);
    block.bytes[5] = static_cast<std::uint8_t>((count >> 8) & 0xFFu);
    block.bytes[6] = static_cast<std::uint8_t>((count >> 16) & 0xFFu);
    block.bytes[7] = static_cast<std::uint8_t>((count >> 24) & 0xFFu);
    for (std::size_t i = 0; i < count; ++i) {
        block.bytes[kBinHeaderSize + i] = data[i];
    }
    const std::size_t start = ctx.emitter.size();
    ctx.emitter.mov_r32_imm32(Reg::eax, 0);
    ctx.fixups.push_back(
        ctx.fixup(static_cast<std::uint32_t>(start + 1), block.symbol,
                  kRelDir32));
    ctx.static_blocks.push_back(std::move(block));
    ctx.expr_bin_owner = BinOwner::Const;
    return {};
}

// 字节集上下文实参判定：`.e` 字节码在字节集形参位置保留 `{...}` 数值
// 数组字面量（hint=0），模块 .ec 还大量使用 `选择(cond, {...}, {...})`。
// ECL 实测（tmp/b3b2/probe-dll/probe-select）：
//   - DLL 字节集形参 `{}` / `{65,66,0}` 按字节集静态块传数据指针；
//     空 `{}` 是 {ref=1,len=0} 的静态块（与 ECL 生成的块一致）；
//   - `b ＝ 选择 (真, {1,2,3}, {4})` 取选中分支的字节集。
// 只接受纯数值数组字面量与同类选择，不猜测其它表达式类型。
bool is_byteset_select_literal(Context& ctx, ast::ExprId id) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr || expr->kind != ast::ExprKind::CallExpr) {
        return false;
    }
    const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
    if (ref == nullptr || ref->kind != ast::RefKind::Core ||
        ref->tag != kCommandSelect || expr->kids.count != 3 ||
        expr->kids.begin + 3 > ctx.program.arena.expr_children.size()) {
        return false;
    }
    for (std::uint32_t i = 1; i < 3; ++i) {
        const ast::ExprId branch =
            ctx.program.arena.expr_children[expr->kids.begin + i];
        if (is_empty_literal(ctx, branch)) continue;
        if (!is_plain_numeric_array_literal(ctx, branch)) return false;
    }
    return true;
}

common::Status resolve_array_literal_scalar(Context& ctx,
                                            const ast::Expr& element,
                                            ast::LitKind& kind,
                                            std::uint64_t& value) {
    // txt 的 `#常量` 是 RefExpr/Constant（`.e` 为 Literal/Const）。
    const ast::Ref* ref = ast::ref_at(ctx.program, element.ref);
    const bool constant_ref =
        element.kind == ast::ExprKind::RefExpr && ref != nullptr &&
        ref->kind == ast::RefKind::Constant;
    kind = constant_ref ? ast::LitKind::Const
                        : static_cast<ast::LitKind>(element.lit_kind);
    value = element.value;
    if (kind != ast::LitKind::Const) return {};
    const ast::ConstDecl* decl =
        ref != nullptr ? find_const_decl(ctx.program, ref->tag) : nullptr;
    if (decl == nullptr) {
        return common::Status::failure(
            "codegen: array literal constant reference not found");
    }
    if (decl->kind == ast::LitKind::Const ||
        decl->kind == ast::LitKind::ByteSet) {
        // 资源常量是字节集载荷，不能当数值元素静默取 decl->value。
        return common::Status::failure(
            "codegen: 资源常量 \"" +
            std::string(ast::string_at(ctx.program, decl->name)) +
            "\" 是字节集，不能作为数值数组字面量元素");
    }
    if (decl->kind != ast::LitKind::Int && decl->kind != ast::LitKind::Bool &&
        decl->kind != ast::LitKind::Double &&
        decl->kind != ast::LitKind::Date) {
        return common::Status::failure(
            "codegen not implemented for array literal element " +
            std::string(ast::lit_kind_name(decl->kind)));
    }
    kind = decl->kind;
    value = decl->value;
    return {};
}

// 以指定元素类型/紧凑宽度构造定长数组静态块（字节 1B、短整数 2B、
// Int/Bool/Float 4B、Double 8B）。窄元素写值按 ECL 语义截断低 8/16 位；
// Double → Int/Bool 按 ECL 实测向零截断（`{1.9,2.1}` 传入整数型数组得 1/2）；
// Float 元素按 float32 位模式（就近舍入）写入。
common::Status emit_text_array_literal_heap(Context& ctx,
                                            const ast::Expr& expr) {
    if (expr.kids.begin + expr.kids.count >
        ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: array literal element index out of range");
    }
    const std::uint32_t count = expr.kids.count;
    const std::uint32_t block_bytes = align4(8u + count * 4u);
    ctx.emitter.push_r32(Reg::edi);
    ctx.emitter.push_imm32(block_bytes);
    emit_heap_call(ctx, "_krnl_MMalloc");
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
    ctx.emitter.mov_r32_r32(Reg::edi, Reg::eax);
    ctx.emitter.mov_mem_imm32(mem(Reg::edi, 0), 1);
    ctx.emitter.mov_mem_imm32(mem(Reg::edi, 4), count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const ast::Expr* element = ast::expr_at(
            ctx.program,
            ctx.program.arena.expr_children[expr.kids.begin + i]);
        if (element == nullptr) {
            return common::Status::failure(
                "codegen: array literal element is missing");
        }
        if (auto status = emit_text_element_pointer(ctx, *element);
            !status.ok()) {
            return status;
        }
        ctx.emitter.mov_mem_r32(
            mem(Reg::edi, static_cast<std::int32_t>(8u + i * 4u)),
            Reg::eax);
    }
    ctx.emitter.mov_r32_r32(Reg::eax, Reg::edi);
    ctx.emitter.pop_r32(Reg::edi);
    return {};
}

common::Status emit_array_literal(Context& ctx, const ast::Expr& expr) {
    if (expr.u8b ==
        static_cast<std::uint8_t>(ast::ArrayHint::ByteSet)) {
        return emit_byteset_literal(ctx, expr);
    }
    if (expr.kids.begin + expr.kids.count >
        ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: array literal element index out of range");
    }
    ValueType element_type = ValueType::Int;
    for (std::uint32_t i = 0; i < expr.kids.count; ++i) {
        const ast::Expr* element = ast::expr_at(
            ctx.program,
            ctx.program.arena.expr_children[expr.kids.begin + i]);
        if (element == nullptr ||
            (element->kind != ast::ExprKind::Literal &&
             element->kind != ast::ExprKind::RefExpr)) {
            return common::Status::failure(
                "codegen not implemented for array literal element");
        }
        ast::LitKind kind = ast::LitKind::Int;
        std::uint64_t element_value = 0;
        if (auto status = resolve_array_literal_scalar(ctx, *element, kind,
                                                       element_value);
            !status.ok()) {
            return status;
        }
        if (kind == ast::LitKind::ByteSet) {
            return common::Status::failure(
                "codegen not implemented for array literal element");
        }
        if (kind == ast::LitKind::Double || kind == ast::LitKind::Date ||
            (kind == ast::LitKind::Int &&
             !ecl_int_literal_is_int(
                 static_cast<std::int64_t>(element_value)))) {
            // 批 67：字面量按值定型；>int32 的整数字面量是 Double，
            // 数组字面量的公共元素类型也随之提升为 8B。
            element_type = ValueType::Double;
        }
        if (kind != ast::LitKind::Int && kind != ast::LitKind::Bool &&
            kind != ast::LitKind::Double && kind != ast::LitKind::Date) {
            return common::Status::failure(
                "codegen not implemented for array literal element " +
                std::string(ast::lit_kind_name(kind)));
        }
    }
    // 无目标类型提示的字面量默认整数型 4B；任一元素为双精度则 8B。
    const std::uint32_t element_size =
        element_type == ValueType::Double ? 8u : 4u;
    return emit_array_static_block(ctx, expr, element_type, element_size);
}

// W20b2 阶段 2a：成员数组整赋值（值语义深拷贝）。
// RHS 为数组字面量时按目标元素类型构造静态块；否则必须是数组变量/成员，
// 元素宽必须一致（Int/Bool 互通）。顺序：先克隆（自赋值安全）→ 释放目标
// 旧块 → 写回槽。新块维头来自 RHS 运行期头，因此目标维数可随之改变。
// 发射常量值（`#名称`）。`.e` 字面量把常量编码为 Literal/Const + ref；
// txt 直接产生 RefExpr/Constant。两条通路共用本 helper，按常量声明类型
// 复用标量路径（Int/Bool/Double/Date/Text/ByteSet）。
common::Status emit_const_decl_value(Context& ctx, const ast::Expr& expr) {
    const ast::Ref* const_ref = ast::ref_at(ctx.program, expr.ref);
    const ast::ConstDecl* decl =
        const_ref != nullptr ? find_const_decl(ctx.program, const_ref->tag)
                             : nullptr;
    if (decl == nullptr) {
        return common::Status::failure(
            missing_const_reference_error(ctx.program, const_ref));
    }
    switch (decl->kind) {
        case ast::LitKind::Empty:
            ctx.emitter.mov_r32_imm32(Reg::eax, 0);
            return {};
        case ast::LitKind::Bool:
            ctx.emitter.mov_r32_imm32(
                Reg::eax, decl->value != 0 ? 1u : 0u);
            return {};
        case ast::LitKind::Int: {
            // 批 67：常量值同样按 ECL 规则定型（>int32 → Double/f64）。
            const auto value = static_cast<std::int64_t>(decl->value);
            if (ecl_int_literal_is_int(value)) {
                ctx.emitter.mov_r32_imm32(
                    Reg::eax,
                    static_cast<std::uint32_t>(decl->value & 0xFFFFFFFFu));
                return {};
            }
            const double as_double = static_cast<double>(value);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &as_double, sizeof(bits));
            ctx.emitter.push_imm32(static_cast<std::uint32_t>(
                (bits >> 32) & 0xFFFFFFFFu));
            ctx.emitter.push_imm32(
                static_cast<std::uint32_t>(bits & 0xFFFFFFFFu));
            ctx.emitter.fld_mem64(mem(Reg::esp));
            ctx.emitter.add_r32_imm32(Reg::esp, 8);
            return {};
        }
        case ast::LitKind::Double: {
            const double value = ecl_double_from_bits(decl->value);
            if (ecl_double_literal_is_int(value)) {
                ctx.emitter.mov_r32_imm32(
                    Reg::eax,
                    static_cast<std::uint32_t>(
                        static_cast<std::int64_t>(value)));
                return {};
            }
            const std::uint32_t low = static_cast<std::uint32_t>(
                decl->value & 0xFFFFFFFFu);
            const std::uint32_t high = static_cast<std::uint32_t>(
                (decl->value >> 32) & 0xFFFFFFFFu);
            ctx.emitter.push_imm32(high);
            ctx.emitter.push_imm32(low);
            ctx.emitter.fld_mem64(mem(Reg::esp));
            ctx.emitter.add_r32_imm32(Reg::esp, 8);
            return {};
        }
        case ast::LitKind::Date: {
            const std::uint32_t low = static_cast<std::uint32_t>(
                decl->value & 0xFFFFFFFFu);
            const std::uint32_t high = static_cast<std::uint32_t>(
                (decl->value >> 32) & 0xFFFFFFFFu);
            ctx.emitter.push_imm32(high);
            ctx.emitter.push_imm32(low);
            ctx.emitter.fld_mem64(mem(Reg::esp));
            ctx.emitter.add_r32_imm32(Reg::esp, 8);
            return {};
        }
        case ast::LitKind::Text: {
            ast::Expr literal = expr;
            literal.lit_kind =
                static_cast<std::uint8_t>(ast::LitKind::Text);
            literal.text = decl->text;
            return emit_text_literal(ctx, literal);
        }
        case ast::LitKind::ByteSet:
        case ast::LitKind::Const: {
            // `.e` 资源常量解析为 ByteSet，txt 工程的 `"<资源>"` 常量解析为
            // Const（decl->bytes 为完整资源载荷）；两者同为字节集，走同一
            // 静态块发射路径。
            if (decl->bytes.begin + decl->bytes.count >
                ctx.program.arena.blobs.size()) {
                return common::Status::failure(
                    "codegen: constant bytes out of range");
            }
            // 同一声明常量（同 TAG）在一个方法内只发射一个静态块：重复
            // 引用共享同一符号/地址；不同 TAG 即使值相同也各自成块。
            std::string symbol;
            const auto existing = ctx.const_block_symbols.find(decl->tag);
            if (decl->tag != 0 &&
                existing != ctx.const_block_symbols.end()) {
                symbol = existing->second;
            } else {
                StaticBlock block;
                block.symbol = decl->tag != 0
                                   ? "__ecxx_binconst_" + tag_hex(decl->tag)
                                   : "__ecxx_binconst_" +
                                         symbol_scope_id(ctx) + "_0_" +
                                         std::to_string(
                                             ctx.static_blocks.size());
                block.bytes.assign(kBinHeaderSize, 0);
                block.bytes.insert(
                    block.bytes.end(),
                    ctx.program.arena.blobs.begin() +
                        static_cast<std::ptrdiff_t>(decl->bytes.begin),
                    ctx.program.arena.blobs.begin() +
                        static_cast<std::ptrdiff_t>(decl->bytes.end()));
                const std::uint32_t length = decl->bytes.count;
                block.bytes[0] = 1;
                block.bytes[4] = static_cast<std::uint8_t>(length & 0xFF);
                block.bytes[5] =
                    static_cast<std::uint8_t>((length >> 8) & 0xFF);
                block.bytes[6] =
                    static_cast<std::uint8_t>((length >> 16) & 0xFF);
                block.bytes[7] =
                    static_cast<std::uint8_t>((length >> 24) & 0xFF);
                symbol = block.symbol;
                if (decl->tag != 0) {
                    ctx.const_block_symbols.emplace(decl->tag, symbol);
                }
                ctx.static_blocks.push_back(std::move(block));
            }
            const std::size_t start = ctx.emitter.size();
            ctx.emitter.mov_r32_imm32(Reg::eax, 0);
            ctx.fixups.push_back(
                ctx.fixup(static_cast<std::uint32_t>(start + 1), symbol));
            return {};
        }
        default:
            return common::Status::failure(
                "codegen: unsupported constant kind " +
                std::string(ast::lit_kind_name(decl->kind)));
    }
}

common::Status emit_expr_node(Context& ctx, ast::ExprId id,
                              std::uint32_t depth) {
    if (depth > kMaxDepth) {
        return common::Status::failure(
            "codegen: expression nesting exceeds 512");
    }
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) {
        return common::Status::failure(
            "codegen: null or invalid expression");
    }
    // 首次发射该表达式前完成整棵子树的类型推断（memo，O(n)）。
    if (!expr_type_ready(ctx, id)) {
        auto inferred = infer_expr(ctx, id, depth);
        if (!inferred.ok()) return inferred.status();
    }
    switch (expr->kind) {
        case ast::ExprKind::Literal: {
            const auto kind = static_cast<ast::LitKind>(expr->lit_kind);
            switch (kind) {
                case ast::LitKind::Empty:
                    ctx.emitter.mov_r32_imm32(Reg::eax, 0);
                    return {};
                case ast::LitKind::Bool:
                    ctx.emitter.mov_r32_imm32(
                        Reg::eax, expr->value != 0 ? 1u : 0u);
                    return {};
                case ast::LitKind::Int: {
                    // 批 67：ECL 按值定型。int32 范围 → Int 立即数；
                    // 否则是 Double，按 f64 舍入发射（不再截断低 32 位）。
                    const auto value =
                        static_cast<std::int64_t>(expr->value);
                    if (ecl_int_literal_is_int(value)) {
                        ctx.emitter.mov_r32_imm32(
                            Reg::eax,
                            static_cast<std::uint32_t>(
                                expr->value & 0xFFFFFFFFu));
                        return {};
                    }
                    const double as_double = static_cast<double>(value);
                    std::uint64_t bits = 0;
                    std::memcpy(&bits, &as_double, sizeof(bits));
                    ctx.emitter.push_imm32(static_cast<std::uint32_t>(
                        (bits >> 32) & 0xFFFFFFFFu));
                    ctx.emitter.push_imm32(
                        static_cast<std::uint32_t>(bits & 0xFFFFFFFFu));
                    ctx.emitter.fld_mem64(mem(Reg::esp));
                    ctx.emitter.add_r32_imm32(Reg::esp, 8);
                    return {};
                }
                case ast::LitKind::Double: {
                    // 批 67：整数值且在 int32 范围的 f64 字面量按 Int 发射
                    // （ECL `2.0`/`1.0e3` → 0x80000301 Int）。
                    const double value = ecl_double_from_bits(expr->value);
                    if (ecl_double_literal_is_int(value)) {
                        ctx.emitter.mov_r32_imm32(
                            Reg::eax,
                            static_cast<std::uint32_t>(
                                static_cast<std::int64_t>(value)));
                        return {};
                    }
                    const std::uint32_t low =
                        static_cast<std::uint32_t>(expr->value & 0xFFFFFFFFu);
                    const std::uint32_t high = static_cast<std::uint32_t>(
                        (expr->value >> 32) & 0xFFFFFFFFu);
                    ctx.emitter.push_imm32(high);
                    ctx.emitter.push_imm32(low);
                    ctx.emitter.fld_mem64(mem(Reg::esp));
                    ctx.emitter.add_r32_imm32(Reg::esp, 8);
                    return {};
                }
                case ast::LitKind::Date: {
                    // 日期时间与双精度同为 8B IEEE754；模块声明桩的默认
                    // 返回值（append_default_return）使用 Date 字面量。
                    const std::uint32_t low =
                        static_cast<std::uint32_t>(expr->value & 0xFFFFFFFFu);
                    const std::uint32_t high = static_cast<std::uint32_t>(
                        (expr->value >> 32) & 0xFFFFFFFFu);
                    ctx.emitter.push_imm32(high);
                    ctx.emitter.push_imm32(low);
                    ctx.emitter.fld_mem64(mem(Reg::esp));
                    ctx.emitter.add_r32_imm32(Reg::esp, 8);
                    return {};
                }
                case ast::LitKind::Text:
                    return emit_text_literal(ctx, *expr);
                case ast::LitKind::ByteSet: {
                    // `.e` 资源常量（parse_e 映射为 ByteSet）与
                    // module_import 的默认空返回值（无 blob）都落成
                    // econst 静态块；不能被当成“未实现字面量”拒绝。
                    const ast::Ref* ref =
                        ast::ref_at(ctx.program, expr->ref);
                    const ast::ConstDecl* decl =
                        ref != nullptr
                            ? find_const_decl(ctx.program, ref->tag)
                            : nullptr;
                    if (decl != nullptr &&
                        decl->kind == ast::LitKind::ByteSet) {
                        if (decl->bytes.begin + decl->bytes.count >
                            ctx.program.arena.blobs.size()) {
                            return common::Status::failure(
                                "codegen: 字节集常量数据越界");
                        }
                        return emit_bin_static_block(
                            ctx,
                            decl->bytes.count == 0
                                ? nullptr
                                : ctx.program.arena.blobs.data() +
                                      decl->bytes.begin,
                            decl->bytes.count);
                    }
                    return emit_bin_static_block(ctx, nullptr, 0);
                }
                case ast::LitKind::SubPtr: {
                    // ECL 实测（docs/reference/edge-callback-crash.md §3.1）：
                    // `&方法` 的运行期值**不是**裸方法代码地址，而是按目标
                    // 签名生成的 stdcall 适配 thunk（ECL 0x4040c1 → 真实
                    // Environment_callback 0x403c74，thunk 尾声 `ret 0x10`）。
                    // 因此 COFF 路径由 program_object 在方法布局完成后为每个
                    // 被取址方法追加 thunk，并把 imm32 的 addend 指向 thunk。
                    // 这里仍只发 `mov eax,imm32`：
                    //   COFF：program_object 写入 thunk（或裸方法）在 ecode
                    //         内的偏移作 addend，并登记对 `ecode` 节符号的
                    //         DIR32 重定位（S=节基址，A=偏移）；
                    //   LinkImage：program_object 同样为目标方法生成适配
                    //         thunk（批 87）；mov eax,imm32 + DIR32 方法符号
                    //         由 link_image 解析成 thunk 的 code 内偏移
                    //         （@code fixup kind3 装载时加 code 基址）。
                    const ast::Ref* sub_ref =
                        ast::ref_at(ctx.program, expr->ref);
                    if (sub_ref == nullptr ||
                        sub_ref->kind != ast::RefKind::SubPtr) {
                        return common::Status::failure(
                            "codegen: SubPtr literal has no method reference");
                    }
                    const UserMethodTarget* target =
                        find_user_target(ctx, sub_ref->tag);
                    if (target == nullptr) {
                        return common::Status::failure(
                            "codegen: SubPtr target method tag " +
                            std::to_string(sub_ref->tag) +
                            " is not emitted");
                    }
                    const std::size_t start = ctx.emitter.size();
                    ctx.emitter.mov_r32_imm32(Reg::eax, 0);
                    if (ctx.options.call_abi == CallAbi::kLinkImage) {
                        // LinkImage：方法符号 → 代码 fixup kind3。
                        ctx.fixups.push_back(ctx.fixup(
                            static_cast<std::uint32_t>(start + 1),
                            target->symbol, kRelDir32));
                        return {};
                    }
                    // COFF：program_object 把方法偏移写入 imm32，并把该字段
                    // 改成对 `ecode` 节符号的 DIR32 重定位（S=节基址，
                    // A=方法偏移），链接后即方法绝对地址。
                    ctx.fixups.push_back(ctx.fixup(
                        static_cast<std::uint32_t>(start + 1),
                        target->symbol, kRelMethodDelta));
                    return {};
                }
                case ast::LitKind::TypeEnum: {
                    auto value = resolve_type_enum_value(ctx, *expr);
                    if (!value.ok()) return value.status();
                    if (value.value().type == ValueType::Text) {
                        return emit_gbk_text_constant(ctx, value.value().text);
                    }
                    if (value.value().type == ValueType::Double) {
                        std::uint64_t bits = 0;
                        std::memcpy(&bits, &value.value().double_value,
                                    sizeof(bits));
                        ctx.emitter.push_imm32(static_cast<std::uint32_t>(
                            (bits >> 32) & 0xFFFFFFFFu));
                        ctx.emitter.push_imm32(
                            static_cast<std::uint32_t>(bits & 0xFFFFFFFFu));
                        ctx.emitter.fld_mem64(mem(Reg::esp));
                        ctx.emitter.add_r32_imm32(Reg::esp, 8);
                        return {};
                    }
                    ctx.emitter.mov_r32_imm32(Reg::eax,
                                              value.value().int_value);
                    return {};
                }
                case ast::LitKind::Const:
                    return emit_const_decl_value(ctx, *expr);
                default:
                    return common::Status::failure(
                        std::string(
                            "codegen not implemented for literal ") +
                        ast::lit_kind_name(kind));
            }
        }
        case ast::ExprKind::RefExpr: {
            const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
            // txt 路径的 `#常量` 是 RefExpr/Constant；与 `.e` 的
            // Literal/Const 一样按常量值发射（数组字面量元素也走这里）。
            if (ref != nullptr && ref->kind == ast::RefKind::Constant) {
                return emit_const_decl_value(ctx, *expr);
            }
            if (ref == nullptr || ref->kind != ast::RefKind::Variable) {
                return common::Status::failure(
                    "codegen: reference is not a variable");
            }
            if (const VariableSlot* slot = find_slot(ctx, ref->tag);
                slot != nullptr) {
                if (slot->is_struct) {
                    // 结构表达式按块地址参与（成员访问由 Member 节点处理）。
                    // W20c1b：结构参数槽内是“调用方槽地址”，需二次解引用。
                    if (emit_struct_param_base(ctx, *slot, Reg::eax)) {
                        return {};
                    }
                    // 阶段 3：顶层结构局部槽内是堆块指针。
                    ctx.emitter.mov_r32_mem(Reg::eax,
                                            mem(Reg::ebp, slot->disp));
                    return {};
                }
                emit_load_variable(ctx, *slot);
                return {};
            }
            if (const DataVariable* data = find_data(ctx, ref->tag);
                data != nullptr) {
                if (data->is_struct || data->is_class) {
                    // 阶段 3：全局/程序集成员结构槽内是堆块指针；
                    // W20c2d：全局/成员类变量槽内是对象块指针。
                    emit_load_data_dword(ctx, *data, 0, Reg::eax);
                    return {};
                }
                emit_load_data_variable(ctx, *data);
                return {};
            }
            // W20c2a：类方法内的未限定成员变量 => [self + 偏移]。
            if (const StructField* field = find_self_field(ctx, ref->tag);
                field != nullptr) {
                if (field->is_array) {
                    // W20b2：成员数组表达式只加载 4B 块指针，绝不按元素
                    // 类型（尤其 double）解释槽内容。
                    if (field->array_unsupported) {
                        return common::Status::failure(
                            member_array_unsupported_message(ctx.program,
                                                             *field));
                    }
                    ++ctx.self_member_accesses;
                    // class-model 2a：self 参数是 `&槽`，先解引用到对象块。
                    ctx.emitter.mov_r32_mem(
                        Reg::edx, mem(Reg::ebp, ctx.self_disp));
                    ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::edx));
                    ctx.emitter.mov_r32_mem(
                        Reg::eax, mem(Reg::edx, field->offset));
                    return {};
                }
                if (field->is_component) {
                    return common::Status::failure(
                        "codegen: 组件型字段 \"" +
                        std::string(ast::string_at(ctx.program, field->name)) +
                        "\" 不能作为标量值使用（请访问属性或整体赋值）");
                }
                ++ctx.self_member_accesses;
                // class-model 2a：`[ebp+self_disp]` 是 `&槽`，再解引用
                // 一次得到对象块；后续字段偏移都相对对象块。
                ctx.emitter.mov_r32_mem(Reg::edx,
                                        mem(Reg::ebp, ctx.self_disp));
                ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::edx));
                if (field->is_struct || field->is_class) {
                    // 阶段 1：嵌套结构/类成员的槽内是内层块指针。
                    ctx.emitter.mov_r32_mem(Reg::eax,
                                            mem(Reg::edx, field->offset));
                    return {};
                }
                if (field->type == ValueType::Double) {
                    ctx.emitter.fld_mem64(mem(Reg::edx, field->offset));
                } else if (field->type == ValueType::Long ||
                           field->type == ValueType::Statement) {
                    // 8B self 字段（长整数/语句型）：edx 是对象块基址，
                    // 需先保留基址。
                    ctx.emitter.mov_r32_r32(Reg::ecx, Reg::edx);
                    ctx.emitter.mov_r32_mem(
                        Reg::eax, mem(Reg::ecx, field->offset));
                    ctx.emitter.mov_r32_mem(
                        Reg::edx, mem(Reg::ecx, field->offset + 4));
                } else if (field->type_code == kDtByte) {
                    // 字节成员零扩展；短整数成员符号扩展（ECL 值语义）。
                    ctx.emitter.movzx_r32_m8(
                        Reg::eax, mem(Reg::edx, field->offset));
                } else if (field->type_code == kDtShort) {
                    ctx.emitter.movsx_r32_m16(
                        Reg::eax, mem(Reg::edx, field->offset));
                } else {
                    // 长整数/日期（槽 8B）：32 位表达式取低 4B；日期已按
                    // Double 走 fld_mem64，此分支只剩长整数。
                    ctx.emitter.mov_r32_mem(
                        Reg::eax, mem(Reg::edx, field->offset));
                }
                return {};
            }
            // W23a：窗口对象引用按对象 TAG 值参与。
            if (const WindowVariableRef* window = find_window_ref(ctx, *ref);
                window != nullptr) {
                ctx.emitter.mov_r32_imm32(Reg::eax, window->object_tag);
                return {};
            }
            return common::Status::failure(
                "codegen: variable reference not in layout");
        }
        case ast::ExprKind::Member: {
            // LDT_ENUM 成员是编译期整数常量（ECL 模块代码大量使用）。
            if (const ast::Ref* member_ref =
                    ast::ref_at(ctx.program, expr->ref);
                member_ref != nullptr) {
                auto base_code =
                    expression_type_code(ctx, expr->expr_a, depth + 1);
                if (base_code.ok()) {
                    if (const libmeta::DataTypeElementInfo* element =
                            support_enum_element(ctx, base_code.value(),
                                                 member_ref->tag);
                        element != nullptr) {
                        ctx.emitter.mov_r32_imm32(
                            Reg::eax,
                            static_cast<std::uint32_t>(
                                element->default_value));
                        return {};
                    }
                }
            }
            ControlPropertyAccess access;
            bool is_property = false;
            if (auto status = resolve_control_property(ctx, *expr, access,
                                                       is_property);
                !status.ok()) {
                return status;
            }
            if (is_property) {
                return emit_control_property_read(ctx, access);
            }
            NestedPropertyField nested;
            if (resolve_nested_property_field(ctx, *expr, nested)) {
                return emit_nested_property_field_read(ctx, nested);
            }
            if (auto status =
                    emit_member_address(ctx, *expr, Reg::edx, depth);
                !status.ok()) {
                return status;
            }
            auto member = resolve_member_info(ctx, *expr, depth);
            if (!member.ok()) return member.status();
            const StructField& field = *member.value().field;
            if (field.is_component) {
                return common::Status::failure(
                    "codegen: 组件型字段 \"" +
                    std::string(ast::string_at(ctx.program, field.name)) +
                    "\" 不能作为标量值使用（请访问属性或整体赋值）");
            }
            if (field.is_struct || field.is_class) {
                // 阶段 1：成员地址是 4B 指针槽，结构/类值 = 槽内指针。
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
                return {};
            }
            if (field.is_array) {
                // W20b2：成员数组表达式只加载 4B 块指针。
                if (field.array_unsupported) {
                    return common::Status::failure(
                        member_array_unsupported_message(ctx.program, field));
                }
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
                return {};
            }
            if (field.type == ValueType::Double) {
                ctx.emitter.fld_mem64(mem(Reg::edx));
            } else if (field.type == ValueType::Long ||
                       field.type == ValueType::Statement) {
                // 8B 槽（长整数/语句型）：EDX:EAX（edx 是存储地址，
                // 先转存到 ecx）。
                ctx.emitter.mov_r32_r32(Reg::ecx, Reg::edx);
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ecx));
                ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::ecx, 4));
            } else if (field.type_code == kDtByte) {
                ctx.emitter.movzx_r32_m8(Reg::eax, mem(Reg::edx));
            } else if (field.type_code == kDtShort) {
                ctx.emitter.movsx_r32_m16(Reg::eax, mem(Reg::edx));
            } else {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
            }
            return {};
        }
        case ast::ExprKind::Index: {
            // 链式调用结果包装（占位基址）：直接发射被包调用。
            if (chain_index_is_call(ctx, *expr)) {
                return emit_expr(ctx, expr->expr_b, depth + 1);
            }
            // 数组优先：字节集数组元素类型码同样是 kDtBin，先按数组解析。
            auto found = array_ref_for_index(ctx, *expr);
            if (!found.ok()) {
                // W20c4：字节集下标是 1 基单字节，返回无符号整数。
                auto base_code =
                    expression_type_code(ctx, expr->expr_a, 0);
                if (base_code.ok() && base_code.value() == kDtBin) {
                    if (auto status = emit_byteset_element_address(
                            ctx, *expr, Reg::edx);
                        !status.ok()) {
                        return status;
                    }
                    ctx.emitter.movzx_r32_m8(Reg::eax, mem(Reg::edx));
                    return {};
                }
                return found.status();
            }
            if (found.value().element_is_component) {
                return common::Status::failure(
                    "codegen: 组件型数组元素不能作为标量值使用"
                    "（请访问属性或整体赋值）");
            }
            if (auto status = emit_array_element_address(
                    ctx, *expr, Reg::edx);
                !status.ok()) {
                return status;
            }
            emit_array_element_load(ctx, found.value(), Reg::edx);
            return {};
        }
        case ast::ExprKind::Array:
            return emit_array_literal(ctx, *expr);
        case ast::ExprKind::Binary:
            if (expr->kids.count != 2 ||
                expr->kids.begin + expr->kids.count >
                    ctx.program.arena.expr_children.size()) {
                return common::Status::failure(
                    "codegen: binary operator requires two operands");
            }
            return emit_binary_op(
                ctx, op_of(ctx.program, *expr),
                ctx.program.arena.expr_children[expr->kids.begin],
                ctx.program.arena.expr_children[expr->kids.begin + 1]);
        case ast::ExprKind::Unary: {
            if (expr->kids.count != 1 ||
                expr->kids.begin + expr->kids.count >
                    ctx.program.arena.expr_children.size()) {
                return common::Status::failure(
                    "codegen: unary operator requires one operand");
            }
            return emit_unary_op(
                ctx, op_of(ctx.program, *expr),
                ctx.program.arena.expr_children[expr->kids.begin]);
        }
        case ast::ExprKind::CallExpr: {
            const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
            if (ref != nullptr && ref->kind == ast::RefKind::Core &&
                ref->tag == kCommandBytesetLength) {
                return emit_byteset_length(ctx, expr->kids);
            }
            return emit_call_expr(ctx, *expr);
        }
        default:
            return common::Status::failure(expression_error(*expr));
    }
}

// W35a：按表达式形态给出文本结果的默认所有权（安全兜底）。
// 调用类表达式由各自的发射函数显式设置 Owned；这里默认按借用处理，
// 避免把未识别来源误判为 owned 后释放 → double-free。
TextOwner default_text_owner(Context& ctx, ast::ExprId id) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) return TextOwner::Borrowed;
    switch (expr->kind) {
        case ast::ExprKind::Literal: {
            const auto kind = static_cast<ast::LitKind>(expr->lit_kind);
            if (kind == ast::LitKind::Text || kind == ast::LitKind::Empty) {
                return TextOwner::Const;
            }
            if (kind == ast::LitKind::Const) {
                const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
                const ast::ConstDecl* decl =
                    ref != nullptr ? find_const_decl(ctx.program, ref->tag)
                                   : nullptr;
                if (decl != nullptr && (decl->kind == ast::LitKind::Text ||
                                        decl->kind == ast::LitKind::Empty)) {
                    return TextOwner::Const;
                }
            }
            return TextOwner::Borrowed;
        }
        case ast::ExprKind::RefExpr:
        case ast::ExprKind::Member:
        case ast::ExprKind::Index:
            return TextOwner::Borrowed;
        default:
            // CallExpr / Binary 等由发射函数设置；未设置时保守按借用。
            return TextOwner::Borrowed;
    }
}

// W20c4：字节集结果的默认所有权（安全兜底）。
// 字面量/字节集常量落 econst → Const；变量/成员/下标 → Borrowed。
// 调用类表达式由发射函数显式设置 Owned；未识别来源保守按借用。
BinOwner default_bin_owner(Context& ctx, ast::ExprId id) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) return BinOwner::Borrowed;
    switch (expr->kind) {
        case ast::ExprKind::Literal: {
            const auto kind = static_cast<ast::LitKind>(expr->lit_kind);
            if (kind == ast::LitKind::ByteSet) return BinOwner::Const;
            if (kind == ast::LitKind::Const) {
                const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
                const ast::ConstDecl* decl =
                    ref != nullptr ? find_const_decl(ctx.program, ref->tag)
                                   : nullptr;
                if (decl != nullptr &&
                    (decl->kind == ast::LitKind::ByteSet ||
                     decl->kind == ast::LitKind::Const)) {
                    // Const 是 txt 的资源常量（字节集），与 ByteSet 同属
                    // econst 静态块，不得按 owned 释放。
                    return BinOwner::Const;
                }
            }
            return BinOwner::Borrowed;
        }
        case ast::ExprKind::Array:
            // 只有字节集字面量（ArrayHint::ByteSet）才是 Binary 类型。
            return BinOwner::Const;
        case ast::ExprKind::RefExpr:
        case ast::ExprKind::Member:
        case ast::ExprKind::Index:
            return BinOwner::Borrowed;
        default:
            // CallExpr 由发射函数设置；未设置时保守按借用。
            return BinOwner::Borrowed;
    }
}

// 表达式发射入口：保存外层所有权状态，本次节点发射完成后把结果来源写回
// ctx.expr_owner / ctx.expr_bin_owner，供父节点决定转移/深拷贝/直接存指针。
}  // namespace

// B100-R8 Q5/项2：整数字面量数组锚点（非空、元素全是整数字面量）。
// ECL 把这类 `{1}`/`{1,2}` 在 `＋` 中当字节集常量；两个锚点相加是字节集
// 拼接（运行期长度/字节 = 两侧拼接，tmp/r8q/probe2）。
bool is_integer_literal_array_anchor(const Context& ctx, ast::ExprId id) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr || expr->kind != ast::ExprKind::Array) return false;
    if (expr->kids.count == 0) return false;
    if (expr->kids.begin + expr->kids.count >
        ctx.program.arena.expr_children.size()) {
        return false;
    }
    for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
        const ast::Expr* element = ast::expr_at(
            ctx.program, ctx.program.arena.expr_children[expr->kids.begin + i]);
        if (element == nullptr || element->kind != ast::ExprKind::Literal) {
            return false;
        }
        const auto kind = static_cast<ast::LitKind>(element->lit_kind);
        // B101：字节集锚点 = **所有元素都在 0..255**（ECL 1.2.5.7 实测
        // b101-literal-array-probes §4.2）：`{256}`/`{300}`/`{1,300}` 都不是
        // 锚点，`{255}` 是。此前接受任意 int32 整数，导致漏报。
        if (kind == ast::LitKind::Int) {
            const std::int64_t number =
                static_cast<std::int64_t>(element->value);
            if (number < 0 || number > 255) return false;
            continue;
        }
        // .e 段 5 的数值常量一律 0x17 double（parse_e.cpp），`{1}` 的
        // 元素是 1.0；按值是否 0..255 整数判定，`{1.5}`/`{256.0}` 不是锚点。
        if (kind != ast::LitKind::Double) return false;
        double number = 0.0;
        std::memcpy(&number, &element->value, sizeof(number));
        if (!std::isfinite(number) || number != std::trunc(number) ||
            number < 0.0 || number > 255.0) {
            return false;
        }
    }
    return true;
}

bool literal_array_add_is_byteset(Context& ctx, ast::ExprId left,
                                  ast::ExprId right) {
    if (!is_integer_literal_array_anchor(ctx, left) &&
        !is_integer_literal_array_anchor(ctx, right)) {
        return false;
    }
    // 另一侧可以是空 `{}` / 双精度字面量数组（ECL 有整数锚点时同样按
    // 字节集转换）；非字面量数组（真实数组变量）仍走普通数组规则。
    return is_byteset_context_value(ctx, left) &&
           is_byteset_context_value(ctx, right);
}

common::Result<ValueType> infer_binary_type(ValueType left, ValueType right,
                                            std::uint16_t op) {
    if (left == ValueType::Struct || right == ValueType::Struct) {
        return common::Status::failure(
            "codegen: struct value is not allowed in a binary operator");
    }
    // C90-1a：语句型是不透明 8B 值。ECL 只接受 =/≠ 且代码生成有缺陷
    // （只 test EAX，b83 §2.5）；ecxx 支持完整 64 位比较，但算术/位运算
    // 必须明确拒绝（ECL 算术报 10072，不能静默提升为 double）。
    if (left == ValueType::Statement || right == ValueType::Statement) {
        if (op >= kOpEq && op <= kOpApprox) {
            if (left != right) {
                return common::Status::failure(
                    "codegen: 语句型只能与语句型比较（左=" +
                    std::string(value_type_label(left)) + "，右=" +
                    std::string(value_type_label(right)) + "）");
            }
            return ValueType::Bool;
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
    if (left == ValueType::Binary || right == ValueType::Binary) {
        if (left == ValueType::Binary && right == ValueType::Binary) {
            // ECL 实测：`+` 拼接；`= ≠ < > ≤ ≥` 按块内容比较；≈ 按相等。
            if (op == kOpAdd) return ValueType::Binary;
            if (op >= kOpEq && op <= kOpApprox) return ValueType::Bool;
        }
        return common::Status::failure(
            "codegen not implemented for byteset operator " +
            std::to_string(op));
    }
    const bool any_text =
        left == ValueType::Text || right == ValueType::Text;
    if (any_text) {
        if (op == kOpAdd && left == ValueType::Text &&
            right == ValueType::Text) {
            return ValueType::Text;  // 文本连接
        }
        // W30：文本比较（ECL 实测按无符号字节序；≈ 是右串为左串前缀）。
        if (op >= kOpEq && op <= kOpApprox) return ValueType::Bool;
        return common::Status::failure(
            "codegen not implemented for text operator " +
            std::to_string(op));
    }
    // 批 3d：长整数参与位运算时结果仍是 Long（比较固定 Bool）。
    const bool any_long = left == ValueType::Long ||
                          right == ValueType::Long;
    if (op >= kOpEq && op <= kOpApprox) {
        // 比较结果是逻辑型（ECL：到文本(1＞0) 输出“真”，不是 1）。
        return ValueType::Bool;
    }
    if (op == kOpAnd || op == kOpOr) return ValueType::Bool;
    if (op == kOpBitAnd || op == kOpBitOr || op == kOpBitXor) {
        // ECL 实测：位运算接受小数型/双精度操作数，按向零截断转成 32 位
        // 整数（`位或 (-1.9, 2)`=-1、`位与 (5.9, 3.2)`=1）。.e 段 5 的
        // 数值常量统一是 0x17 double，不能仅凭 Double 判为非法。
        return any_long ? ValueType::Long : ValueType::Int;
    }
    if (op == kOpIntDiv) {
        // 批 3i：ECL 的 `＼` 不是整数 idiv，而是 krnln 命令 17
        // `_krnln_fnIDiv`（双精度除法 + _modf 取整数部分），结果类型
        // **Double**（int64-variant-libconst-plan.md §1）。Int 操作数同样
        // 返回截断后的 double。
        return ValueType::Double;
    }
    if (op == kOpMod) {
        // ECL 的 `％` 统一调用 krnln 命令 18（_krnln_fnMod → __CIfmod），
        // 无论 Int/Long/浮点，结果都是双精度余数（probe-intmod OBJ：
        // `imod(整数,整数)` 仍 fild → MCallKrnlnLibCmd → fistp）。
        return ValueType::Double;
    }
    if (op == kOpMul || op == kOpDiv || op == kOpAdd || op == kOpSub) {
        // 批 67：ECL 1.2.5.7 的 ＋ － × ÷ 一律提升为 double（两个 Int
        // 变量、Int 与 Long 混合、Long 与 Long 全部 fild/fadd...）；结果
        // 静态/运行期类型都是 Double（batch62 §2.3）。窄化只发生在赋值/
        // 参数/返回（emit_value_to_int/long）。
        return ValueType::Double;
    }
    return common::Status::failure(
        "codegen: unsupported binary operator " + std::to_string(op));
}

namespace {
// 662 `复制易包常量` 在 ECL 中被静态内联成实参类型（R12-N5 §4.3，p6h：
// 662(到长整数) + 到长整数 → 结果 Long，不触发 ALL→Double）。ecxx 发射期
// 仍按 ALL 三寄存器携带运行期值，但**静态推断**要按实参具体类型参与合并。
// 返回 nullopt 表示按真正的 ALL 分支处理。
std::optional<ValueType> clone_const_concrete_type(Context& ctx,
                                                   ast::ExprId id,
                                                   std::uint32_t depth) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr || expr->kind != ast::ExprKind::CallExpr ||
        expr->kids.count != 1 ||
        expr->kids.begin + 1 > ctx.program.arena.expr_children.size()) {
        return std::nullopt;
    }
    const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
    if (ref == nullptr || ref->kind != ast::RefKind::Core ||
        ref->tag != kCommandCloneConstData) {
        return std::nullopt;
    }
    const ast::ExprId arg_id =
        ctx.program.arena.expr_children[expr->kids.begin];
    auto code = expression_type_code(ctx, arg_id, depth + 1);
    if (!code.ok() || (code.value() & ~0x20000000u) == kDtAll) {
        return std::nullopt;
    }
    auto inferred = infer_expr(ctx, arg_id, depth + 1);
    if (!inferred.ok()) return std::nullopt;
    return inferred.value();
}

// `选择` 的窗口/控件/菜单对象分支。返回分支的 8B 组件类型码（窗口
// 0x00010001、控件/菜单库类型码），0 表示普通标量分支。
//   - 静态对象引用（窗口对象字面量 / 控件）走 resolve_object_ref_expr；
//   - 窗口/控件类型的变量/参数/字段/数组元素走 expression_type_code +
//     存储槽（槽内是 8B `{lo=obj, hi=unit}`）。
// 只识别 RefExpr/Member/Index 存储或静态引用，不把调用结果当对象分支
// （调用返回组件沿用既有 32 位标量行为）。
std::uint32_t select_branch_object_type_code(Context& ctx, ast::ExprId id,
                                             std::uint32_t depth) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) return 0;
    if (expr->kind == ast::ExprKind::RefExpr ||
        expr->kind == ast::ExprKind::Member) {
        auto object = resolve_object_ref_expr(ctx, *expr, 0);
        if (object.ok() && object.value().type_code != 0) {
            const std::uint32_t code =
                object.value().type_code & ~0x20000000u;
            if (code == kWindowTypeCode ||
                type_is_support_component(ctx, code)) {
                return code;
            }
        }
    }
    if (expr->kind == ast::ExprKind::RefExpr ||
        expr->kind == ast::ExprKind::Member ||
        expr->kind == ast::ExprKind::Index) {
        auto code = expression_type_code(ctx, id, depth + 1);
        if (code.ok()) {
            const std::uint32_t actual = code.value() & ~0x20000000u;
            if (actual == kWindowTypeCode ||
                type_is_support_component(ctx, actual)) {
                return actual;
            }
        }
    }
    return 0;
}

// 把 `选择` 的对象分支求值到 EAX=obj（窗口对象/单元 TAG）、EDX=unit
// （自身/控件/菜单 TAG）。ECL 实测（docs/reference/
// select-window-object-abi.md）：窗口对象字面量是立即数，窗口型变量/参数
// 是槽内 8B 读取。`空` 字面量 → {0,0}。
common::Status emit_select_object_value(Context& ctx, ast::ExprId id) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) {
        return common::Status::failure(
            "codegen: 选择 的对象分支表达式缺失");
    }
    if (is_empty_literal(ctx, id)) {
        ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
        return {};
    }
    if (expr->kind == ast::ExprKind::RefExpr ||
        expr->kind == ast::ExprKind::Member) {
        auto object = resolve_object_ref_expr(ctx, *expr, 0);
        if (object.ok()) {
            ctx.emitter.mov_r32_imm32(Reg::eax, object.value().window_tag);
            ctx.emitter.mov_r32_imm32(Reg::edx, object.value().unit_tag);
            return {};
        }
    }
    // 窗口/控件类型的变量/参数/字段/数组元素：槽内 8B {obj, unit}。
    if (auto status = emit_storage_address(ctx, id, Reg::edx, 0);
        !status.ok()) {
        return status;
    }
    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::edx, 4));
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
    ctx.emitter.mov_r32_r32(Reg::edx, Reg::ecx);
    return {};
}
}  // namespace

// `选择`/`多项选择` 共用的静态推断。`choose=false` 时为三个实参的选择，
// `choose=true` 时为索引 + N 个备选。ALL 分支不参与具体类型的冲突合并：
//   - 至少一个具体分支 → 结果取具体分支的共同类型（ALL 分支在选中点做
//     运行期转换）；
//   - 没有具体分支但有 ALL 分支 → 结果 ALL（12B，all_layout=true）。
// R13-1（R12-N5 §1.2）：真 ALL + 具体数值分支 → Double（Bool/Text/Binary
// 保持各自类型）；纯具体分支保留旧共同类型规则（Float+Float→Float、
// Long+Long→Long）。
common::Result<SelectChooseInference> infer_select_choose(
    Context& ctx, const ast::Expr& expr, std::uint32_t depth, bool choose) {
    const std::uint32_t minimum = choose ? 2u : 3u;
    if (expr.kids.count < minimum ||
        expr.kids.begin + expr.kids.count >
            ctx.program.arena.expr_children.size() ||
        (!choose && expr.kids.count != 3)) {
        return common::Status::failure(
            choose ? "codegen: 多项选择 requires an index and at least one value"
                   : "codegen: 选择 requires exactly three arguments");
    }
    const auto child = [&ctx, &expr](std::uint32_t index) {
        return ctx.program.arena.expr_children[expr.kids.begin + index];
    };
    // 分支起始下标（选择：kids[1..2]；多项选择：kids[1..N]）。
    constexpr std::uint32_t first_branch = 1;
    const std::uint32_t branch_count =
        choose ? expr.kids.count - 1 : 2u;

    // B100 R3 Q4：常量选择器静态折叠——只合并/检查选中分支，未选中分支
    // 允许异构（ECL 1.2.5.7：`多项选择(1, 10, "a")` 合法，输出 10）。
    bool constant_selector = false;
    std::uint32_t selected_branch = 0;
    if (choose) {
        auto index_type = infer_expr(ctx, child(0), depth + 1);
        if (!index_type.ok()) return index_type.status();
        const ValueType index = index_type.value();
        if (index != ValueType::Int && index != ValueType::Bool &&
            index != ValueType::Float && index != ValueType::Double) {
            return common::Status::failure(
                "codegen: 多项选择 的索引值参数必须是数值（ECL 10044）");
        }
        // 常量索引越界：ECL 10085。
        if (const auto constant = fold_const_number(ctx.program, child(0));
            constant.has_value()) {
            const double value = *constant;
            if (!(value >= 1.0) ||
                value > static_cast<double>(branch_count) ||
                value != static_cast<double>(
                             static_cast<std::int64_t>(value))) {
                return common::Status::failure(
                    "错误(10085): “多项选择”命令的索引值参数小于一或超出了"
                    "所提供参数表范围。");
            }
            constant_selector = true;
            selected_branch = static_cast<std::uint32_t>(
                static_cast<std::int64_t>(value) - 1);
        }
    } else {
        auto condition = infer_expr(ctx, child(0), depth + 1);
        if (!condition.ok()) return condition.status();
        // 常量条件（真/假、可折叠常量表达式）同样只取选中分支。
        if (const auto constant = fold_const_number(ctx.program, child(0))) {
            constant_selector = true;
            selected_branch = *constant != 0.0 ? 0u : 1u;
        }
    }

    // 窗口/控件/菜单对象分支：`选择(cond, 窗口A, 窗口B)` 的结果是 8B
    // `{lo=obj, hi=unit}` 组件值（ECL 实测，docs/reference/
    // select-window-object-abi.md）。常量选择器只看选中分支；非常量要求
    // 所有非空分支都是同一组件类型。`多项选择` 暂不启用（发射器未实现
    // 对象布局），保持既有标量行为。
    if (!choose) {
        const auto branch_object = [&](std::uint32_t index) {
            return select_branch_object_type_code(
                ctx, child(first_branch + index), depth);
        };
        if (constant_selector) {
            const std::uint32_t code = branch_object(selected_branch);
            if (code != 0) {
                SelectChooseInference object_out;
                object_out.constant_selector = true;
                object_out.selected_branch = selected_branch;
                object_out.type = ValueType::Int;  // 对象值按 Int 建模
                object_out.result_type_code = code;
                object_out.object_type_code = code;
                return object_out;
            }
        } else {
            std::uint32_t common_object = 0;
            bool all_objects = true;
            bool any_object = false;
            for (std::uint32_t i = 0; i < branch_count; ++i) {
                const ast::ExprId id = child(first_branch + i);
                if (is_empty_literal(ctx, id)) continue;
                const std::uint32_t code = branch_object(i);
                if (code == 0) {
                    all_objects = false;
                    break;
                }
                any_object = true;
                if (common_object == 0) {
                    common_object = code;
                } else if (common_object != code) {
                    return common::Status::failure(
                        "错误(10084): “选择”和“多项选择”命令的各备选参数数据"
                        "类型必须相同或可以互相转换。");
                }
            }
            if (all_objects && any_object) {
                SelectChooseInference object_out;
                object_out.type = ValueType::Int;
                object_out.result_type_code = common_object;
                object_out.object_type_code = common_object;
                return object_out;
            }
        }
    }

    // 纯具体分支的共同类型：Long 只有两侧同为 Long 时才保留（同型先命中
    // `result == branch`）；Float+Int 等混合升 Double。
    const auto numeric = [](ValueType type) {
        return type == ValueType::Int || type == ValueType::Bool ||
               type == ValueType::Float || type == ValueType::Double ||
               type == ValueType::Long;
    };
    SelectChooseInference out;
    // 常量选择器候选：先按普通规则合并所有分支；只有合并失败（ECL 会
    // 因选中分支合法而未选中分支异构而成功）时才退化为静态折叠。
    // 这样 `选择(真, ALL文本, "X")` 等既有 ECL 字节形状保持不变。
    const bool selector_constant_candidate = constant_selector;
    const std::uint32_t candidate_selected = selected_branch;
    constant_selector = false;
    bool have_concrete = false;
    bool saw_all = false;
    // R14-1：ValueType 把 Date(0x80000003) 与 Double(0x80000601) 都映射为
    // Double，混合分支需要再按表达式类型码区分。只有“真 ALL + 全部具体
    // 分支都是 Date”才把结果静态类型保持 Date；出现 Double/Int/… 即按
    // 现有规则（Double）处理。
    const auto concrete_type_code = [&](ast::ExprId id,
                                        bool clone_const_transparent) {
        ast::ExprId source = id;
        if (clone_const_transparent) {
            // 662 按实参类型参与合并：类型码同样取实参。
            const ast::Expr* call = ast::expr_at(ctx.program, id);
            if (call == nullptr || call->kind != ast::ExprKind::CallExpr ||
                call->kids.count != 1 ||
                call->kids.begin + 1 >
                    ctx.program.arena.expr_children.size()) {
                return std::uint32_t{0};
            }
            source = ctx.program.arena.expr_children[call->kids.begin];
        }
        auto code = expression_type_code(ctx, source, depth + 1);
        if (!code.ok()) return std::uint32_t{0};
        return code.value() & ~0x20000000u;
    };
    bool only_date_concrete = true;  // 目前所有具体分支都是 Date
    bool saw_date_concrete = false;
    ValueType result = ValueType::Int;
    // 合并一个分支：ok(true)=已合并，ok(false)=类型冲突。
    const auto merge_one = [&](std::uint32_t i)
        -> common::Result<bool> {
        const ast::ExprId id = child(first_branch + i);
        auto branch_type = infer_expr(ctx, id, depth + 1);
        if (!branch_type.ok()) return branch_type.status();
        if (is_empty_literal(ctx, id)) return true;  // 空值向其它分支靠拢
        // 662 按实参具体类型参与合并（ECL 静态内联）；其余 kDtAll 是真 ALL。
        const std::optional<ValueType> transparent =
            clone_const_concrete_type(ctx, id, depth);
        if (!transparent && expr_is_all_type(ctx, id)) {
            saw_all = true;
            return true;
        }
        const ValueType branch =
            transparent ? *transparent : branch_type.value();
        const bool branch_date =
            branch == ValueType::Double &&
            concrete_type_code(id, transparent.has_value()) == kDtDate;
        if (branch_date) {
            saw_date_concrete = true;
        } else {
            only_date_concrete = false;
        }
        // R14-1b：日期时间型不参与数值互转。ECL 实测（tmp/r14-1b/a1-a9、
        // a11）Date 与 Double/Int/Float/Long 任意顺序混合都报 10084，纯
        // Date+Date 才接受（b5/b8）。ALL 分支不参与具体类型合并。
        if (saw_date_concrete && !only_date_concrete) return false;
        if (!have_concrete) {
            result = branch;
            have_concrete = true;
            return true;
        }
        if (result == branch) return true;
        if (numeric(result) && numeric(branch)) {
            if (result == ValueType::Double || branch == ValueType::Double ||
                result == ValueType::Float || branch == ValueType::Float) {
                result = ValueType::Double;
            } else if (result == ValueType::Bool &&
                       branch == ValueType::Bool) {
                result = ValueType::Bool;
            } else {
                result = ValueType::Int;
            }
            return true;
        }
        return false;
    };
    const auto merge_all = [&](std::uint32_t count, std::uint32_t first)
        -> common::Result<bool> {
        for (std::uint32_t i = 0; i < count; ++i) {
            auto merged = merge_one(first + i);
            if (!merged.ok()) return merged.status();
            if (!merged.value()) return false;
        }
        return true;
    };
    auto merged_all = merge_all(branch_count, 0);
    if (!merged_all.ok()) return merged_all.status();
    bool conflict = !merged_all.value();
    if (conflict && selector_constant_candidate) {
        // 常量选择器：未选中分支异构不参与合并，退化为只处理选中分支。
        constant_selector = true;
        selected_branch = candidate_selected;
        have_concrete = false;
        saw_all = false;
        result = ValueType::Int;
        only_date_concrete = true;
        saw_date_concrete = false;
        auto merged_selected = merge_one(selected_branch);
        if (!merged_selected.ok()) return merged_selected.status();
        conflict = false;
    }
    if (conflict) {
        return common::Status::failure(
            "错误(10084): “选择”和“多项选择”命令的各备选参数数据类型必须"
            "相同或可以互相转换。");
    }
    out.constant_selector = constant_selector;
    out.selected_branch = selected_branch;
    out.has_all_branch = saw_all;
    if (!have_concrete) {
        out.type = ValueType::Int;  // ALL 布局占位
        out.all_layout = saw_all;
        return out;
    }
    // R13-1：真 ALL + 具体数值 → Double（ECL p6a/p6b/p19/p11）。Bool/Date
    // 保持；Text/Binary 保持具体类型。纯具体分支不受影响。
    if (saw_all && (result == ValueType::Int || result == ValueType::Float ||
                    result == ValueType::Double || result == ValueType::Long)) {
        result = ValueType::Double;
    }
    out.type = result;
    out.all_layout = false;
    // R14-1：混合分支的静态类型码。真 ALL + 全 Date 具体分支 → kDtDate
    // （ECL p13：dt 0x80000003，选中 ALL 时检查 ECX==3）；其余按实际类型。
    // R14-1b：纯具体 Date+Date（无 ALL）同样保持 kDtDate（ECL b5/b8 实测
    // 取运行时数据类型 = 0x80000003；ValueType 会把 Date 误映射成 Double）。
    // 走到这里时已保证 Date 与非 Date 具体分支不会共存（上方的 10084
    // 检查），因此 only_date_concrete && saw_date_concrete 即“全 Date”。
    const bool all_date_concrete = only_date_concrete && saw_date_concrete;
    if (result == ValueType::Double && all_date_concrete) {
        out.result_type_code = kDtDate;
    } else {
        out.result_type_code = actual_dt(result);
    }
    return out;
}

common::Result<ValueType> infer_choose_type(Context& ctx,
                                            const ast::Expr& expr,
                                            std::uint32_t depth) {
    auto inferred = infer_select_choose(ctx, expr, depth, true);
    if (!inferred.ok()) return inferred.status();
    return inferred.value().type;
}

common::Result<std::uint32_t> select_choose_type_code(
    Context& ctx, const ast::Expr& expr, std::uint32_t depth) {
    const ast::Ref* ref = ast::ref_at(ctx.program, expr.ref);
    if (ref == nullptr) {
        return common::Status::failure("codegen: 选择 缺少命令引用");
    }
    auto inferred =
        infer_select_choose(ctx, expr, depth, ref->tag == kCommandChoose);
    if (!inferred.ok()) return inferred.status();
    // 全 ALL：12B 转发。纯具体分支：ECL 实测静态 dt = 实际共同类型
    // （T47 p7/p7b：Int/Text/Double/Long/Bool/Float 均返回 actual_dt；
    // Date+Date 返回 kDtDate）。旧实现返回 kDtAll 会让嵌套 `选择` 被外层
    // 误当 ALL 分支（读取未设置的 EDX/ECX，运行期挂死，T47 p1b/p6b）。
    if (inferred.value().all_layout) return kDtAll;
    // R14-1：混合 Date 结果保留 kDtDate，不能再归一成 Double。
    if (inferred.value().result_type_code != 0) {
        return inferred.value().result_type_code;
    }
    return actual_dt(inferred.value().type);
}

// 未打 ByteSet 提示的数值数组字面量（`{1,2}`）。在字节集二元运算上下文
// 里 ECL 把它当作字节集字面量（`a = {1,2}` / `a + {3,4}`）；其它上下文仍
// 是普通数组块。
bool is_plain_numeric_array_literal(const Context& ctx, ast::ExprId id) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr || expr->kind != ast::ExprKind::Array) return false;
    if (expr->u8b == static_cast<std::uint8_t>(ast::ArrayHint::ByteSet)) {
        return false;
    }
    if (expr->kids.begin + expr->kids.count >
        ctx.program.arena.expr_children.size()) {
        return false;
    }
    for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
        const ast::Expr* element = ast::expr_at(
            ctx.program,
            ctx.program.arena.expr_children[expr->kids.begin + i]);
        if (element == nullptr || element->kind != ast::ExprKind::Literal) {
            return false;
        }
        const auto kind = static_cast<ast::LitKind>(element->lit_kind);
        if (kind != ast::LitKind::Int && kind != ast::LitKind::Bool &&
            kind != ast::LitKind::Double) {
            return false;
        }
    }
    return true;
}

common::Result<ValueType> infer_expr(Context& ctx, ast::ExprId id,
                                     std::uint32_t depth) {
    if (id == 0 || id > ctx.program.arena.exprs.size()) {
        return common::Status::failure(
            "codegen: expression id out of range");
    }
    if (depth > kMaxDepth) {
        return common::Status::failure(
            "codegen: expression nesting exceeds 512");
    }
    if (expr_type_ready(ctx, id)) return ctx.workspace->expr_types[id];

    const ast::Expr& expr = ctx.program.arena.exprs[id - 1];
    ValueType type = ValueType::Int;
    switch (expr.kind) {
        case ast::ExprKind::Literal: {
            const auto kind = static_cast<ast::LitKind>(expr.lit_kind);
            switch (kind) {
                case ast::LitKind::Bool:
                    type = ValueType::Bool;
                    break;
                case ast::LitKind::Empty:
                    type = ValueType::Int;
                    break;
                case ast::LitKind::Int:
                case ast::LitKind::Double:
                    // 批 67：ECL 按值定型（int32 范围的整数值 → Int，否则
                    // Double）；`1.0`/`1.0e3` 也是 Int，`2147483648`/`2.5`
                    // 是 Double（batch62 §2.2）。
                    type = ecl_numeric_literal_type(
                        kind, expr.value);
                    break;
                case ast::LitKind::Date:
                    // 日期时间按 8B IEEE754 与双精度同一槽宽参与推断
                    // （模块声明桩默认返回值可能是 Date 字面量）。
                    type = ValueType::Double;
                    break;
                case ast::LitKind::Text:
                    type = ValueType::Text;
                    break;
                case ast::LitKind::ByteSet:
                    type = ValueType::Binary;
                    break;
                case ast::LitKind::SubPtr:
                    // 子程序指针是 4B 代码地址；按整数槽参与表达式/实参
                    // 编组（库命令的 dt 在调用点按声明类型改为 0x80000006）。
                    type = ValueType::Int;
                    break;
                case ast::LitKind::Const: {
                    const ast::Ref* const_ref =
                        ast::ref_at(ctx.program, expr.ref);
                    const ast::ConstDecl* decl =
                        const_ref != nullptr
                            ? find_const_decl(ctx.program, const_ref->tag)
                            : nullptr;
                    if (decl == nullptr) {
                        return common::Status::failure(
                            missing_const_reference_error(ctx.program,
                                                          const_ref));
                    }
                    switch (decl->kind) {
                        case ast::LitKind::Bool:
                            type = ValueType::Bool;
                            break;
                        case ast::LitKind::Empty:
                            type = ValueType::Int;
                            break;
                        case ast::LitKind::Int:
                        case ast::LitKind::Double:
                            // 批 67：常量声明同样按值定型（batch62 §5.1）。
                            type = ecl_numeric_literal_type(decl->kind,
                                                            decl->value);
                            break;
                        case ast::LitKind::Date:
                            type = ValueType::Double;
                            break;
                        case ast::LitKind::Text:
                            type = ValueType::Text;
                            break;
                        case ast::LitKind::ByteSet:
                        case ast::LitKind::Const:
                            // txt 的资源常量声明为 Const，载荷在 bytes 中，
                            // 与 `.e` 的 ByteSet 同为字节集。
                            type = ValueType::Binary;
                            break;
                        default:
                            return common::Status::failure(
                                "codegen: unsupported constant kind " +
                                std::string(ast::lit_kind_name(decl->kind)));
                    }
                    break;
                }
                case ast::LitKind::TypeEnum: {
                    auto value = resolve_type_enum_value(ctx, expr);
                    if (!value.ok()) return value.status();
                    type = value.value().type;
                    break;
                }
                default:
                    return common::Status::failure(
                        std::string(
                            "codegen not implemented for literal ") +
                        ast::lit_kind_name(kind));
            }
            break;
        }
        case ast::ExprKind::RefExpr: {
            const ast::Ref* ref = ast::ref_at(ctx.program, expr.ref);
            if (ref == nullptr) {
                return common::Status::failure(
                    "codegen: null variable reference");
            }
            if (ref->kind != ast::RefKind::Variable) {
                return common::Status::failure(
                    std::string("codegen not implemented for reference ") +
                    ast::ref_kind_name(ref->kind));
            }
            if (const StructField* field = find_self_field(ctx, ref->tag);
                field != nullptr && field->is_component) {
                return common::Status::failure(
                    "codegen: 组件型字段 \"" +
                    std::string(ast::string_at(ctx.program, field->name)) +
                    "\" 不能作为标量值使用（请访问属性或整体赋值）");
            }
            auto found = variable_type(ctx, *ref);
            if (!found.ok()) return found.status();
            type = found.value();
            break;
        }
        case ast::ExprKind::Member: {
            // `窗口.控件` 是 8B {obj,unit} 静态对象引用，不是窗口属性；
            // 标量推断沿用窗口引用的 Int 约定（组件赋值/比较路径另行按
            // 8B 语义发射）。
            if (const ast::Ref* member_ref =
                    ast::ref_at(ctx.program, expr.ref);
                member_ref != nullptr && window_unit_tag(member_ref->tag)) {
                auto object = resolve_object_ref_expr(ctx, expr, 0);
                if (object.ok() && object.value().unit_tag != 0) {
                    type = ValueType::Int;
                    break;
                }
            }
            if (const ast::Ref* member_ref =
                    ast::ref_at(ctx.program, expr.ref);
                member_ref != nullptr) {
                auto base_code =
                    expression_type_code(ctx, expr.expr_a, depth + 1);
                if (base_code.ok()) {
                    if (const libmeta::DataTypeElementInfo* element =
                            support_enum_element(ctx, base_code.value(),
                                                 member_ref->tag);
                        element != nullptr) {
                        type = value_type_from_code(element->type);
                        break;
                    }
                }
            }
            ControlPropertyAccess access;
            bool is_property = false;
            if (auto status = resolve_control_property(ctx, expr, access,
                                                       is_property);
                !status.ok()) {
                return status;
            }
            if (is_property) {
                auto property_type = property_value_type(*access.property);
                if (!property_type.ok()) {
                    return common::Status::failure(
                        "codegen: 控件/窗口 \"" + access.control_name +
                        "\" 的属性 \"" + access.property->name + "\"：" +
                        property_type.status().to_string());
                }
                type = property_type.value();
                break;
            }
            NestedPropertyField nested;
            if (resolve_nested_property_field(ctx, expr, nested)) {
                type = nested.field->type;
                break;
            }
            auto member = resolve_member_info(ctx, expr, depth + 1);
            if (!member.ok()) return member.status();
            const StructField& field = *member.value().field;
            if (field.is_component) {
                return common::Status::failure(
                    "codegen: 组件型字段 \"" +
                    std::string(ast::string_at(ctx.program, field.name)) +
                    "\" 不能作为标量值使用（请访问属性或整体赋值）");
            }
            type = field.is_struct ? ValueType::Struct : field.type;
            break;
        }
        case ast::ExprKind::Index: {
            // 链式调用结果包装（占位基址）：值类型 = 被包调用表达式。
            if (chain_index_is_call(ctx, expr)) {
                auto call_type = infer_expr(ctx, expr.expr_b, depth + 1);
                if (!call_type.ok()) return call_type.status();
                type = call_type.value();
                break;
            }
            // 数组优先：字节集数组元素本身是 Binary，不能当字节集下标。
            // 链式下标 a[i][j]… 由 array_ref_for_index 回溯数组基址。
            auto resolved = array_ref_for_index(ctx, expr);
            if (resolved.ok()) {
                if (resolved.value().element_is_component) {
                    return common::Status::failure(
                        "codegen: 组件型数组元素不能作为标量值使用"
                        "（请访问属性或整体赋值）");
                }
                type = resolved.value().element_type;
                break;
            }
            // W20c4：字节集下标返回单字节整数。
            auto base_code = expression_type_code(ctx, expr.expr_a,
                                                  depth + 1);
            if (base_code.ok() && base_code.value() == kDtBin) {
                type = ValueType::Int;
                break;
            }
            // R22-R4：局部 TAG 未声明时不要退回笼统的
            // “index of non-array variable”；类型推断先于发射，精确诊断
            // 必须在这里同样可见（杂项_epk.e `Arr` 0x250252AB）。
            if (const ast::Expr* base_expr =
                    ast::expr_at(ctx.program, expr.expr_a);
                base_expr != nullptr &&
                base_expr->kind == ast::ExprKind::RefExpr) {
                if (const ast::Ref* unbound =
                        ast::ref_at(ctx.program, base_expr->ref);
                    unbound != nullptr) {
                    std::string undeclared =
                        undeclared_local_variable_message(ctx, *unbound);
                    if (!undeclared.empty()) {
                        return common::Status::failure(std::move(undeclared));
                    }
                }
            }
            return common::Status::failure(
                "codegen not implemented for index of non-array variable");
        }
        case ast::ExprKind::Array: {
            if (expr.u8b ==
                static_cast<std::uint8_t>(ast::ArrayHint::ByteSet)) {
                type = ValueType::Binary;
                break;
            }
            type = ValueType::Int;  // 数组块指针
            break;
        }
        case ast::ExprKind::Binary: {
            if (expr.kids.count == 2 &&
                expr.kids.begin + expr.kids.count <=
                    ctx.program.arena.expr_children.size()) {
                const std::uint16_t binary_op = op_of(ctx.program, expr);
                if (binary_op == kOpEq || binary_op == kOpNe) {
                    const ast::ExprId left_id =
                        ctx.program.arena.expr_children[expr.kids.begin];
                    const ast::ExprId right_id =
                        ctx.program.arena.expr_children[expr.kids.begin + 1];
                    auto left_component =
                        component_ref_type_code(ctx, left_id);
                    auto right_component =
                        component_ref_type_code(ctx, right_id);
                    if (left_component.ok() && right_component.ok()) {
                        if (left_component.value() !=
                            right_component.value()) {
                            return common::Status::failure(
                                "codegen: 组件引用相等比较的类型不一致"
                                "（左 0x" +
                                tag_hex(left_component.value()) + "，右 0x" +
                                tag_hex(right_component.value()) + "）");
                        }
                        type = ValueType::Bool;
                        break;
                    }
                }
            }
            ValueType left = ValueType::Int;
            ValueType right = ValueType::Int;
            auto status =
                infer_children(ctx, expr, depth, left, right);
            if (!status.ok()) return status.status();
            const ast::ExprId left_id =
                ctx.program.arena.expr_children[expr.kids.begin];
            const ast::ExprId right_id =
                ctx.program.arena.expr_children[expr.kids.begin + 1];
            // B100-R8 Q5/项2：`{1}＋{2}` / `{1}＋{}` 是字节集常量拼接
            // （ECL 实测），两侧都按字节集参与推断。
            if (op_of(ctx.program, expr) == kOpAdd &&
                literal_array_add_is_byteset(ctx, left_id, right_id)) {
                left = ValueType::Binary;
                right = ValueType::Binary;
            }
            // 字节集上下文里的 `{1,2}` 字面量与 `选择(cond,{..},{..})`
            // 按字节集参与运算（只在另一侧已是 Binary 时提升，避免把普通
            // 数值数组误判为字节集）。
            if (right == ValueType::Binary &&
                is_byteset_context_value(ctx, left_id)) {
                left = ValueType::Binary;
            }
            if (left == ValueType::Binary &&
                is_byteset_context_value(ctx, right_id)) {
                right = ValueType::Binary;
            }
            // C10-3：通用型（ALL）操作数在字节集上下文按字节集处理
            // （`ALL() ＋ 字节集`）。运行期按 ECX 校验 0x80000005，
            // 见 emit_all_as_byteset。
            if (right == ValueType::Binary && left != ValueType::Binary &&
                expr_is_all_type(ctx, left_id)) {
                left = ValueType::Binary;
            }
            if (left == ValueType::Binary && right != ValueType::Binary &&
                expr_is_all_type(ctx, right_id)) {
                right = ValueType::Binary;
            }
            // 通用型操作数在文本上下文按文本处理（`"表头:" ＋ 取值(k)`，
            // 取值 ret=0x80000000；模块 .ec 大量使用）。
            if (left == ValueType::Text && right != ValueType::Text &&
                right != ValueType::Binary &&
                expr_is_all_type(ctx, right_id)) {
                right = ValueType::Text;
            }
            if (right == ValueType::Text && left != ValueType::Text &&
                left != ValueType::Binary &&
                expr_is_all_type(ctx, left_id)) {
                left = ValueType::Text;
            }
            auto result = infer_binary_type(
                left, right, op_of(ctx.program, expr));
            if (!result.ok()) {
                const ast::Expr* lhs_node = ast::expr_at(ctx.program, left_id);
                const ast::Expr* rhs_node = ast::expr_at(ctx.program, right_id);
                return common::Status::failure(
                    result.status().message() + " (left=" +
                    value_type_label(left) + "/" +
                    (lhs_node != nullptr ? ast::expr_kind_name(lhs_node->kind)
                                         : "?") +
                    ", right=" + value_type_label(right) + "/" +
                    (rhs_node != nullptr ? ast::expr_kind_name(rhs_node->kind)
                                         : "?") +
                    ")");
            }
            type = result.value();
            break;
        }
        case ast::ExprKind::CallExpr: {
            // 核心库内联运算符的调用形态（如 `位与(a,b)`）不是库调用；
            // 其余 Core/Lib 且 reserved==0 的才是 krnln 静态调用。
            const ast::Ref* ref = ast::ref_at(ctx.program, expr.ref);
            if (ref == nullptr) {
                return common::Status::failure(expression_error(expr));
            }
            // krnln reserved 1..56 的无实现伪命令：编译器内联。
            // （选择/是否为空/十六进制/二进制/取程序名称）
            // 注意：这里只能写 type 后 break，让函数末尾统一写
            // expr_types/expr_ready。直接 return 会绕过 memo，使调用方
            // type_of() 回落 Int（窗口事件文本参数/文本运算符误报的根因）。
            if (ref->kind == ast::RefKind::Core) {
                // 伪命令内联处理完后必须结束**外层**表达式 switch，让函数
                // 末尾统一写 expr_types/expr_ready。内层 switch 的 break
                // 只跳出自身，继续往下会落入库命令解析（误报“未实现”）。
                bool inline_handled = true;
                switch (ref->tag) {
                    case kCommandSelect: {
                        auto selected = infer_select_type(ctx, expr, depth);
                        if (!selected.ok()) return selected.status();
                        type = selected.value();
                        break;
                    }
                    case kCommandChoose: {
                        auto selected = infer_choose_type(ctx, expr, depth);
                        if (!selected.ok()) return selected.status();
                        type = selected.value();
                        break;
                    }
                    case kCommandXchgVar:
                    case kCommandForceXchgVar:
                        // VOID 伪命令用于表达式：ECL 10066。
                        return common::Status::failure(
                            "codegen: " +
                            std::string(ref->tag == kCommandXchgVar
                                            ? "交换变量"
                                            : "强制交换变量") +
                            " has no return value (ECL 10066)");
                    case kCommandIsMissing:
                        type = ValueType::Bool;
                        break;
                    case kCommandHex:
                    case kCommandBinary:
                    case kCommandRemoveElement:
                        type = ValueType::Int;
                        break;
                    case kCommandAppName:
                        type = ValueType::Text;
                        break;
                    case kCommandCloneConstData: {
                        // N5-2：662（CloneConstData）ret=ALL 且 has_impl=false，
                        // 由 emit_inline_clone_const_data 专用内联；静态类型
                        // 按 ALL 的 4B 布局建模为 Int，运行期 dt 由发射器在
                        // expr_all_valid/ECX 中携带。
                        type = ValueType::Int;
                        // B27-R3 / R32-1：662 是实参的透明节点（模块/EPK
                        // 模式同样适用）。结构/变体型/对象实参的静态类型
                        // 取实参（类变量本就按 Int 建模）；文本/字节集/数值
                        // 保持 Int 占位，避免影响既有 选择/二元运算/返回
                        // 转发的推断。
                        if (expr.kids.count == 1 &&
                            expr.kids.begin + 1 <=
                                ctx.program.arena.expr_children.size()) {
                            auto arg_type = infer_expr(
                                ctx,
                                ctx.program.arena.expr_children[
                                    expr.kids.begin],
                                depth + 1);
                            if (arg_type.ok() &&
                                (arg_type.value() == ValueType::Struct ||
                                 arg_type.value() == ValueType::Variant ||
                                 arg_type.value() == ValueType::Object)) {
                                type = arg_type.value();
                            }
                        }
                        break;
                    }
                    case kCommandSelf:
                        // krnln 类自身（#673）：类方法隐藏 self 对象指针，
                        // 元数据声明返回整数型 0x80000301。
                        type = ValueType::Int;
                        break;
                    case kCommandFindFile:
                        if (!find_file_inline_enabled(ctx.method.tag)) {
                            inline_handled = false;
                            break;
                        }
                        type = ValueType::Text;
                        break;
                    case kCommandInsertElement:
                    case kCommandMachineCode:
                        // VOID 伪命令用于表达式：ECL 10066。
                        return common::Status::failure(
                            std::string("codegen: ") +
                            (ref->tag == kCommandInsertElement
                                 ? "插入成员"
                                 : "置入代码") +
                            " has no return value (ECL 10066)");
                    default:
                        inline_handled = false;
                        break;
                }
                if (inline_handled) break;  // 跳出外层 switch → memo
            }
            // W37：发布期被删除的库命令仍可能出现在表达式里；不解析其
            // 返回值，按整数 0 处理（表达式结果不参与用户可见行为）。
            const ReleaseTrim release_trim = classify_release_trim(ctx, *ref);
            if (release_trim == ReleaseTrim::DisabledCommand) {
                type = ValueType::Int;
                break;
            }
            if (release_trim == ReleaseTrim::DebugVersionFalse) {
                type = ValueType::Bool;
                break;
            }
            if (release_trim == ReleaseTrim::DebugVersionTrue) {
                type = ValueType::Bool;
                break;
            }
            // W18：结束 无返回值；ECL 实测把它用作表达式时报 10066。
            if (ref->kind == ast::RefKind::Core && ref->tag == kCommandEnd) {
                return common::Status::failure(
                    "codegen: 结束 has no return value (ECL error 10066)");
            }
            // W20c1 阶段 0：spec 取变量地址/取变量数据地址 内联，结果整数。
            if (variable_address_command(ctx, *ref) !=
                VariableAddressKind::None) {
                type = ValueType::Int;
                break;
            }
            if (ref->kind == ast::RefKind::Dll) {
                const ast::DllDecl* dll = find_dll_decl(ctx, ref->tag);
                if (dll == nullptr) {
                    return common::Status::failure(
                        "codegen: unknown DLL command tag " +
                        std::to_string(ref->tag));
                }
                auto returns = classify_dll_return(ctx, *dll);
                if (!returns.ok()) return returns.status();
                switch (returns.value()) {
                    case DllReturnKind::None:
                        return common::Status::failure(
                            "codegen: DLL command \"" +
                            std::string(ast::string_at(ctx.program,
                                                       dll->name)) +
                            "\" has no return value");
                    case DllReturnKind::Byte:
                    case DllReturnKind::Short:
                    case DllReturnKind::Int:
                        // B109：`.DLL命令` 声明返回 逻辑型 时，4B 返回值与
                        // 整数同 ABI，但静态类型必须是 Bool，否则
                        // `到文本 (DLL逻辑返回)` 按整数输出 "0"（ECL 输出
                        // “真/假”）。ECL 实测 d01_dll_returns。
                        type = dll->ret_type == 0x80000002u ? ValueType::Bool
                                                            : ValueType::Int;
                        break;
                    case DllReturnKind::Double:
                    case DllReturnKind::Date:
                        type = ValueType::Double;
                        break;
                    case DllReturnKind::Long:
                        type = ValueType::Long;
                        break;
                    case DllReturnKind::Float:
                        type = ValueType::Float;
                        break;
                    case DllReturnKind::Text:
                        type = ValueType::Text;
                        break;
                }
                break;
            }
            if (ref->kind == ast::RefKind::Method) {
                if (ctx.options.user_methods != nullptr) {
                    const UserMethodTarget* target =
                        find_user_target(ctx, ref->tag);
                    if (target == nullptr) {
                        return common::Status::failure(
                            "codegen: unknown or ambiguous user method tag " +
                            std::to_string(ref->tag));
                    }
                    if (target->ret_type == 0) {
                        return common::Status::failure(
                            "codegen: method " +
                            method_display_name(*target) +
                            " has no return value");
                    }
                    // 自定义结构返回值按 Struct 参与表达式/赋值推断（与
                    // emit_user_call 的 returns_struct 判定一致；模块 .ec
                    // `arr[i] ＝ 序列化(...)` 依赖该推断）。
                    type = ctx.data_layout.find_struct(target->ret_type) !=
                                   nullptr
                               ? ValueType::Struct
                               : value_type_from_code(target->ret_type);
                    break;
                }
                const ast::Method* found_method = nullptr;
                for (const ast::Method& method : ctx.program.methods) {
                    if (method.tag == ref->tag) {
                        found_method = &method;
                        break;
                    }
                }
                if (found_method == nullptr) {
                    return common::Status::failure(
                        "codegen: unknown user method tag " +
                        std::to_string(ref->tag));
                }
                if (found_method->ret_type == 0) {
                    return common::Status::failure(
                        "codegen: method \"" +
                        std::string(ast::string_at(ctx.program,
                                                   found_method->name)) +
                        "\" has no return value");
                }
                type = ctx.data_layout.find_struct(found_method->ret_type) !=
                               nullptr
                           ? ValueType::Struct
                           : value_type_from_code(found_method->ret_type);
                break;
            }
            // G2：声明式模块（0x0D 外部易包）方法作为表达式。返回类型取
            // 消费者声明桩；与实际派发调用的签名一致。
            if (ref->kind == ast::RefKind::Module &&
                ctx.options.epk_dispatch != nullptr) {
                const auto found = ctx.options.epk_dispatch->find(ref->tag);
                if (found != ctx.options.epk_dispatch->end()) {
                    const ast::Method* stub = nullptr;
                    if (found->second.consumer_index <
                            ctx.program.methods.size() &&
                        ctx.program.methods[found->second.consumer_index]
                                .tag == found->second.consumer_tag) {
                        stub = &ctx.program.methods
                                    [found->second.consumer_index];
                    } else {
                        for (const ast::Method& method :
                             ctx.program.methods) {
                            if (method.tag == found->second.consumer_tag) {
                                stub = &method;
                                break;
                            }
                        }
                    }
                    if (stub == nullptr) {
                        return common::Status::failure(
                            "codegen: EPK 派发找不到声明桩 TAG " +
                            std::to_string(found->second.consumer_tag));
                    }
                    if (stub->ret_type == 0) {
                        return common::Status::failure(
                            "codegen: EPK 方法 \"" +
                            found->second.epk_name +
                            "\" 的声明桩无返回值，不能用作表达式");
                    }
                    type = ctx.data_layout.find_struct(stub->ret_type) !=
                                   nullptr
                               ? ValueType::Struct
                               : value_type_from_code(stub->ret_type);
                    break;
                }
            }
            if (ref->kind == ast::RefKind::Core &&
                (ref->tag == kCommandArrayCount ||
                 ref->tag == kCommandArrayUBound)) {
                type = ValueType::Int;
                break;
            }
            if (ref->kind == ast::RefKind::Core &&
                !is_inline_operator(ref->tag)) {
                auto resolved = resolve_library_command(ctx, *ref);
                if (!resolved.ok()) return resolved.status();
                const CommandReturn& returns = resolved.value().returns;
                if (!returns.has_value || !returns.supported) {
                    return common::Status::failure(
                        "codegen not implemented for library command " +
                        command_label(*resolved.value().info) +
                        " as expression (return type 0x" +
                        std::to_string(returns.dt) + ")");
                }
                type = returns.type;
                break;
            }
            if (ref->kind == ast::RefKind::Lib) {
                auto resolved = resolve_library_command(ctx, *ref);
                if (!resolved.ok()) return resolved.status();
                const CommandReturn& returns = resolved.value().returns;
                if (!returns.has_value || !returns.supported) {
                    return common::Status::failure(
                        "codegen not implemented for library command " +
                        command_label(*resolved.value().info) +
                        " as expression (return type 0x" +
                        std::to_string(returns.dt) + ")");
                }
                type = returns.type;
                break;
            }
            // DLL 调用出现在表达式位置：返回类型来自 DllDecl.ret_type。
            // 旧实现只发射（emit_dll_call）不推断，任何把 DLL 返回值用于
            // 运算/赋值/实参的方法都被整方法降级（ECL 合法）。
            if (ref->kind == ast::RefKind::Dll) {
                const ast::DllDecl* decl = nullptr;
                for (const ast::DllDecl& candidate : ctx.program.dlls) {
                    if (candidate.tag == ref->tag) {
                        decl = &candidate;
                        break;
                    }
                }
                if (decl == nullptr) {
                    return common::Status::failure(
                        "codegen: unknown DLL tag " +
                        std::to_string(ref->tag));
                }
                if (decl->ret_type == 0) {
                    return common::Status::failure(
                        "codegen: DLL \"" +
                        std::string(ast::string_at(ctx.program, decl->name)) +
                        "\" has no return value");
                }
                type = value_type_from_code(decl->ret_type);
                break;
            }
            // B143：0x500 符号名变量占位接收者的模块调用。接收者声明已
            // 丢失、无法唯一确定类类型；ECL 对该陈旧引用按占位放行，发射
            // 占位值（见 emit_call_expr 的 Module 分支）。同名候选返回类型
            // 一致时沿用其类型，否则按整数推断。
            if (symbol_placeholder_module_call(ctx, *ref, expr.expr_a)) {
                type = symbol_placeholder_module_return_type(ctx, *ref);
                break;
            }
            // T9：未回绑的 0x500 旧 TAG（仅非公开方法内）按“空实现返回 0”
            // 处理，推断为整数，使 emit_expr_node 的预推断不提前失败；实际
            // 发射见 emit_call_expr 的 Module 分支。ECL 不在 exe 内联该私有
            // 方法（见 docs/reference/selfhost-s6-codegen.md §8.60 补充）。
            if (is_unresolved_private_old_module_tag(ctx, *ref)) {
                type = ValueType::Int;
                break;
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
                auto operand = infer_expr(
                    ctx, ctx.program.arena.expr_children[expr.kids.begin],
                    depth + 1);
                if (!operand.ok()) return operand.status();
                if (op == kOpNot) {
                    type = ValueType::Bool;
                } else {
                    // 一元负把 Float 提升为 Double（ECL 实测 `－f` 是
                    // `-1.100000023842`）。
                    type = operand.value() == ValueType::Float
                               ? ValueType::Double
                               : operand.value();
                }
                break;
            }
            const std::uint32_t count = expr.kids.count;
            if (count < 2 ||
                expr.kids.begin + count >
                    ctx.program.arena.expr_children.size()) {
                return common::Status::failure(expression_error(expr));
            }
            if (count != 2 && !is_foldable_inline_operator(op)) {
                return common::Status::failure(expression_error(expr));
            }
            // n 元内联运算符按左结合逐项推断（与 txt 的 Binary 树一致）。
            // 字节集上下文里的 `{1,2}` / `选择(...,{..},{..})` 按字节集
            // 参与（与 infer_expr 的 Binary 分支、emit_binary_op 保持一致）；
            // .e 字节码会把 `bin ＋ {0} ＋ {0}` 保留为 3 实参 CallExpr，
            // 而不是 Binary 树。
            ValueType acc = ValueType::Int;
            ast::ExprId acc_id = 0;
            for (std::uint32_t i = 0; i < count; ++i) {
                const ast::ExprId operand_id =
                    ctx.program.arena.expr_children[expr.kids.begin + i];
                auto operand = infer_expr(ctx, operand_id, depth + 1);
                if (!operand.ok()) return operand.status();
                if (i == 0) {
                    acc = operand.value();
                    acc_id = operand_id;
                    continue;
                }
                ValueType left = acc;
                ValueType right = operand.value();
                // B100-R8 项2：n 元 `{1}＋{2}＋…` 同样按字节集起点。
                if (op == kOpAdd &&
                    literal_array_add_is_byteset(ctx, acc_id, operand_id)) {
                    left = ValueType::Binary;
                    right = ValueType::Binary;
                }
                if (right == ValueType::Binary &&
                    is_byteset_context_value(ctx, acc_id)) {
                    left = ValueType::Binary;
                }
                if (left == ValueType::Binary &&
                    is_byteset_context_value(ctx, operand_id)) {
                    right = ValueType::Binary;
                }
                // C10-3：通用型操作数在字节集链式拼接中按字节集处理。
                if (right == ValueType::Binary && left != ValueType::Binary &&
                    expr_is_all_type(ctx, acc_id)) {
                    left = ValueType::Binary;
                }
                if (left == ValueType::Binary && right != ValueType::Binary &&
                    expr_is_all_type(ctx, operand_id)) {
                    right = ValueType::Binary;
                }
                if (left == ValueType::Text && right != ValueType::Text &&
                    right != ValueType::Binary &&
                    expr_is_all_type(ctx, operand_id)) {
                    right = ValueType::Text;
                }
                if (right == ValueType::Text && left != ValueType::Text &&
                    left != ValueType::Binary &&
                    expr_is_all_type(ctx, acc_id)) {
                    left = ValueType::Text;
                }
                auto result = infer_binary_type(left, right, op);
                if (!result.ok()) {
                    const ast::Expr* rhs_node =
                        ast::expr_at(ctx.program, operand_id);
                    return common::Status::failure(
                        result.status().message() + " (left=" +
                        value_type_label(left) + ", right=" +
                        value_type_label(right) + "/" +
                        (rhs_node != nullptr
                             ? ast::expr_kind_name(rhs_node->kind)
                             : "?") +
                        ", operand " + std::to_string(i) + ")");
                }
                acc = result.value();
                acc_id = operand_id;
            }
            type = acc;
            break;
        }
        case ast::ExprKind::Unary: {
            if (expr.kids.count != 1 ||
                expr.kids.begin + expr.kids.count >
                    ctx.program.arena.expr_children.size()) {
                return common::Status::failure(
                    "codegen: unary operator requires one operand");
            }
            auto operand = infer_expr(
                ctx, ctx.program.arena.expr_children[expr.kids.begin],
                depth + 1);
            if (!operand.ok()) return operand.status();
            const std::uint16_t op = op_of(ctx.program, expr);
            // C90-1a：语句型不参与一元运算（ECL 1.2.5.7 语义不可依赖；
            // 按 4B 求值会静默只读 EAX）。
            if (operand.value() == ValueType::Statement) {
                return common::Status::failure(
                    "codegen: 语句型（条件语句型）不支持一元运算 "
                    + std::to_string(op) + "（不复刻 ECL 1.2.5.7 缺陷）");
            }
            if (op == kOpNot) {
                type = ValueType::Bool;
            } else if (op == kOpNeg) {
                // 批 67：ECL 一元负恒为 Double（Int 变量 fild DWORD +
                // fchs，Long fild QWORD + fchs；`取运行时数据类型(-1)` =
                // 0x80000601，batch62 §2.5）。
                switch (operand.value()) {
                    case ValueType::Int:
                    case ValueType::Bool:
                    case ValueType::Long:
                    case ValueType::Float:
                    case ValueType::Double:
                        type = ValueType::Double;
                        break;
                    default:
                        type = operand.value();
                        break;
                }
            } else {
                return common::Status::failure(
                    "codegen: unsupported unary operator " +
                    std::to_string(op));
            }
            break;
        }
        default:
            return common::Status::failure(expression_error(expr));
    }

    ctx.workspace->expr_types[id] = type;
    ctx.workspace->expr_stamp[id] = ctx.workspace->generation;
    return type;
}

// B27-R3 §4.1 / R32-1：662 透明解包。ECL 静态编译 OBJ 中 662 位置
// 零指令/零分配，值与实参完全相同；赋值处的克隆来自赋值语句自身。
// 模块模式（LinkImage/EPK）下文本/字节集/数组/标量必须保留 662，让
// emit_inline_clone_const_data 继续做模块深拷贝；只有结构/类/变体型/
// 对象四类聚合按 ECL p2–p6/p13 实测透明（docs/reference/r32-clone-module.md
// §3.1）。嵌套 662 逐层判定，深度上限沿用 kMaxDepth。
ast::ExprId transparent_clone_const_arg(Context& ctx, ast::ExprId id) {
    const auto is_aggregate_arg = [&ctx](ast::ExprId arg) {
        auto code = expression_type_code(ctx, arg, 0);
        if (!code.ok()) return false;
        const std::uint32_t raw = code.value();
        const std::uint32_t masked = raw & ~0x20000000u;
        return (raw != 0 &&
                (ctx.data_layout.find_struct(raw) != nullptr ||
                 ctx.data_layout.find_class(raw) != nullptr)) ||
               masked == kDtVariant || masked == kDtComObject;
    };
    for (std::uint32_t depth = 0; depth < kMaxDepth; ++depth) {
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
        const ast::ExprId arg = ctx.program.arena.expr_children[expr.kids.begin];
        if (ctx.options.module_mode && !is_aggregate_arg(arg)) return id;
        id = arg;
    }
    return id;
}

void emit_load_variable(Context& ctx, const VariableSlot& slot) {
    // 批 68：普通 ALL 槽 = 12B MDATA {lo,hi,dt}；`参考 ALL` 槽内是指向
    // 调用方 12B MDATA 的 4B 指针（先解引用）。被调方每次使用都重新读，
    // 与 ECL 一致；形参/局部均为借用（expr_all_owned=false）。
    if (slot.is_all) {
        if (slot.is_reference) {
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::ebp, slot.disp));
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ecx));
            ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::ecx, 4));
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::ecx, 8));
        } else {
            // T41（S6a-5d）：ECL 口径——形参/局部按 `[ebp+disp]` 原样读
            // 12B {lo,hi,dt}，无信任掩码/无 sanitize。普通 ALL 形参在
            // callee 布局 0B，hi/dt 落在相邻实参/调用方栈残留上（ECL 同）。
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebp, slot.disp));
            ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::ebp, slot.disp + 4));
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::ebp, slot.disp + 8));
        }
        ctx.expr_all_valid = true;
        ctx.expr_all_owned = false;
        return;
    }
    // W20c2（本批）：类参数槽里是“调用方 4B 对象指针槽地址”，对象块指针
    // 需二次解引用（与结构参数同一寻址模型）。
    if (slot.is_class_param) {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebp, slot.disp));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::eax));
        return;
    }
    // W20c3b：数组参数槽里是调用方数组槽地址，块指针需二次解引用；
    // 空指针按空数组。
    if (slot.is_array && slot.is_array_param) {
        const LabelId zero = ctx.emitter.create_label();
        const LabelId done = ctx.emitter.create_label();
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebp, slot.disp));
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, zero);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::eax));
        ctx.emitter.jmp_label(done);
        ctx.emitter.bind_label(zero);
        ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.bind_label(done);
        return;
    }
    // W20c3a：参考参数槽里是调用方数据地址；读取即解引用。
    if (slot.is_reference) {
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::ebp, slot.disp));
        if (slot.type == ValueType::Double) {
            ctx.emitter.fld_mem64(mem(Reg::edx));
        } else if (slot.type == ValueType::Long ||
                   slot.type == ValueType::Statement) {
            // 参考 8B（长整数/语句型）：槽内是调用方 8B 数据地址。
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
            ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::edx, 4));
        } else if (is_byte_type_code(slot.type_code)) {
            // R14-2：参考字节型按 1B 零扩展读（与数组元素/成员一致）。
            ctx.emitter.movzx_r32_m8(Reg::eax, mem(Reg::edx));
        } else if (is_short_type_code(slot.type_code)) {
            // R14-2：参考短整数按 2B 符号扩展读（-1 存 0xFFFF → -1）。
            ctx.emitter.movsx_r32_m16(Reg::eax, mem(Reg::edx));
        } else {
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
        }
        return;
    }
    // 数组槽始终是 4B 块指针，与元素类型无关（W20b1：double 动态数组
    // 取数组成员数/复制数组时尤其重要）。
    if (!slot.is_array && slot.type == ValueType::Double) {
        ctx.emitter.fld_mem64(mem(Reg::ebp, slot.disp));
    } else if (!slot.is_array && (slot.type == ValueType::Long ||
                                  slot.type == ValueType::Statement)) {
        // 8B 槽（长整数/语句型）：EDX:EAX（lo 在低地址）。
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebp, slot.disp));
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::ebp, slot.disp + 4));
    } else if (!slot.is_array && is_byte_type_code(slot.type_code)) {
        // R14-2：窄局部/形参按声明宽度读取并扩展（ECL 被调方同款：
        // 字节 `and eax,0xff`、短整数 `cwde`）。
        ctx.emitter.movzx_r32_m8(Reg::eax, mem(Reg::ebp, slot.disp));
    } else if (!slot.is_array && is_short_type_code(slot.type_code)) {
        ctx.emitter.movsx_r32_m16(Reg::eax, mem(Reg::ebp, slot.disp));
    } else {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebp, slot.disp));
    }
}

void emit_load_data_variable(Context& ctx, const DataVariable& data, std::uint32_t offset) {
    const std::size_t start = ctx.emitter.size();
    // T41（S6a-T31）：全局/程序集成员 ALL 变量按 ECL **0B 占位**（data
    // 布局游标不前进，相邻成员重叠），读取仍按 `[符号+0/4/8]` 12B——hi/dt
    // 来自相邻数据，无 sanitize。三分量各带一次符号重定位。
    // 借用语义（expr_all_owned=false）。
    if (data.is_all) {
        ctx.emitter.mov_r32_mem(Reg::eax, mem_abs(offset));
        ctx.fixups.push_back(ctx.fixup(
            static_cast<std::uint32_t>(start + 2), data.symbol));
        const std::size_t hi = ctx.emitter.size();
        ctx.emitter.mov_r32_mem(Reg::edx, mem_abs(offset + 4));
        ctx.fixups.push_back(ctx.fixup(
            static_cast<std::uint32_t>(hi + 2), data.symbol));
        const std::size_t dt = ctx.emitter.size();
        ctx.emitter.mov_r32_mem(Reg::ecx, mem_abs(offset + 8));
        ctx.fixups.push_back(ctx.fixup(
            static_cast<std::uint32_t>(dt + 2), data.symbol));
        ctx.expr_all_valid = true;
        ctx.expr_all_owned = false;
        return;
    }
    if (!data.is_array && data.type == ValueType::Double) {
        ctx.emitter.fld_mem64(mem_abs(offset));
    } else if (!data.is_array && (data.type == ValueType::Long ||
                                  data.type == ValueType::Statement)) {
        // 全局/程序集成员 8B（长整数/语句型）：两个 dword 都要带符号重定位。
        ctx.emitter.mov_r32_mem(Reg::eax, mem_abs(offset));
        ctx.fixups.push_back(ctx.fixup(
            static_cast<std::uint32_t>(start + 2), data.symbol));
        const std::size_t hi = ctx.emitter.size();
        ctx.emitter.mov_r32_mem(Reg::edx, mem_abs(offset + 4));
        ctx.fixups.push_back(ctx.fixup(
            static_cast<std::uint32_t>(hi + 2), data.symbol));
        return;
    } else if (!data.is_array && is_byte_type_code(data.type_code)) {
        // R14-2：全局/程序集成员字节型按 1B 零扩展读（符号重定位经
        // emit_data_address 一次完成）。
        emit_data_address(ctx, data, offset, Reg::edx);
        ctx.emitter.movzx_r32_m8(Reg::eax, mem(Reg::edx));
        return;
    } else if (!data.is_array && is_short_type_code(data.type_code)) {
        emit_data_address(ctx, data, offset, Reg::edx);
        ctx.emitter.movsx_r32_m16(Reg::eax, mem(Reg::edx));
        return;
    } else {
        ctx.emitter.mov_r32_mem(Reg::eax, mem_abs(offset));
    }
    ctx.fixups.push_back(ctx.fixup(
        static_cast<std::uint32_t>(start + 2), data.symbol));
}

// 全局/程序集成员长整数：EDX:EAX 写入 [symbol+offset] 的 8B。
void emit_store_data_int(Context& ctx, const DataVariable& data, std::uint32_t offset) {
    // R14-2：窄整数全局按声明类型截断/扩展后再写（槽仍 4B，高字节
    // 零扩展；读路径按 1B/2B 扩展，语义与 ECL 一致）。
    if (!data.is_array) emit_normalize_narrow_int(ctx, data.type_code);
    const std::size_t start = ctx.emitter.size();
    ctx.emitter.mov_mem_r32(mem_abs(offset), Reg::eax);
    ctx.fixups.push_back(ctx.fixup(
        static_cast<std::uint32_t>(start + 2), data.symbol));
}

void emit_store_data_double(Context& ctx, const DataVariable& data, std::uint32_t offset) {
    const std::size_t start = ctx.emitter.size();
    ctx.emitter.fstp_mem64(mem_abs(offset));
    ctx.fixups.push_back(ctx.fixup(
        static_cast<std::uint32_t>(start + 2), data.symbol));
}

// 数据区变量（或其紧凑结构成员）的地址写入 target。
void emit_data_address(Context& ctx, const DataVariable& data,
                       std::uint32_t offset, Reg target) {
    const std::size_t start = ctx.emitter.size();
    ctx.emitter.mov_r32_imm32(target, offset);
    ctx.fixups.push_back(ctx.fixup(
        static_cast<std::uint32_t>(start + 1), data.symbol));
}

// W20c1 槽位审计：字节/短整数成员占用 4B 槽，写入时把值截到值宽度并
// 零扩展/清零高字节（ECL：字节 300 → 44,0,0,0；短整数 -1 → FF,FF,0,0，
// 不做符号扩展）。长整数成员槽为 8B，表达式只有 32 位，写入时按符号
// 扩展填满高 4B（ECL 的整数→长整数提升规则）。
void emit_store_member_slot(Context& ctx, Reg base, std::int32_t offset,
                            const LValue& target) {
    if (lvalue_int64_member(target)) {
        // 高 4B = eax 的符号扩展；避免占用 edx（类成员路径中 edx 是基址）。
        ctx.emitter.mov_r32_r32(Reg::ecx, Reg::eax);
        ctx.emitter.sar_r32_imm8(Reg::ecx, 31);
        ctx.emitter.mov_mem_r32(mem(base, offset), Reg::eax);
        ctx.emitter.mov_mem_r32(mem(base, offset + 4), Reg::ecx);
        return;
    }
    if (lvalue_byte_member(target)) {
        ctx.emitter.movzx_r32_r8(Reg::eax, Reg8::al);
    } else if (lvalue_short_member(target)) {
        ctx.emitter.movzx_r32_r16(Reg::eax, Reg16::ax);
    }
    ctx.emitter.mov_mem_r32(mem(base, offset), Reg::eax);
}

// 左值的存储地址 → reg（不得为 esp）。
//   成员（Member / 未限定 self 成员）→ MemberPath，含嵌套结构指针解引用；
//   普通变量 → 槽地址（局部 lea、全局符号、参考参数调用方地址）。
common::Status emit_lvalue_storage(Context& ctx, const LValue& target,
                                   Reg reg) {
    if (target.member_expr != 0) {
        return emit_storage_address(ctx, target.member_expr, reg, 0);
    }
    if (target.is_global) {
        if (target.data == nullptr) {
            return common::Status::failure(
                "codegen: global lvalue has no data layout");
        }
        emit_data_address(ctx, *target.data, 0, reg);
        return {};
    }
    if (target.slot.is_reference) {
        ctx.emitter.mov_r32_mem(reg, mem(Reg::ebp, target.slot.disp));
        return {};
    }
    ctx.emitter.lea_r32_mem(reg, mem(Reg::ebp, target.slot.disp));
    return {};
}

// 保存 st0 的一份副本到目标，原值仍留在 st0（赋值表达式返回被赋值）。
common::Status emit_store_lvalue(Context& ctx, const LValue& target,
                                 ValueType value_type) {
    // 成员左值（含嵌套结构成员）：统一经 MemberPath 求存储地址。地址计算
    // 可能占用 eax，因此在需要保留 eax 的数值路径前后压栈保护。
    if (target.member_expr != 0) {
        if (target.type == ValueType::Statement) {
            // C90-1a：语句型成员/嵌套成员写满 8B（ECL 只写低 dword 的
            // 标量赋值缺陷不复刻；整数源按符号扩展）。
            if (auto status = emit_value_to_statement(ctx, value_type);
                !status.ok()) {
                return status;
            }
            ctx.emitter.push_r32(Reg::eax);
            ctx.emitter.push_r32(Reg::edx);
            if (auto status = emit_lvalue_storage(ctx, target, Reg::eax);
                !status.ok()) {
                return status;
            }
            ctx.emitter.mov_r32_r32(Reg::ecx, Reg::eax);
            ctx.emitter.pop_r32(Reg::edx);
            ctx.emitter.pop_r32(Reg::eax);
            ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
            ctx.emitter.mov_mem_r32(mem(Reg::ecx, 4), Reg::edx);
            return {};
        }
        if (target.type == ValueType::Long) {
            emit_value_to_long(ctx, value_type);
            ctx.emitter.push_r32(Reg::eax);
            ctx.emitter.push_r32(Reg::edx);
            if (auto status = emit_lvalue_storage(ctx, target, Reg::eax);
                !status.ok()) {
                return status;
            }
            ctx.emitter.mov_r32_r32(Reg::ecx, Reg::eax);
            ctx.emitter.pop_r32(Reg::edx);
            ctx.emitter.pop_r32(Reg::eax);
            ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
            ctx.emitter.mov_mem_r32(mem(Reg::ecx, 4), Reg::edx);
            return {};
        }
        if (target.type == ValueType::Double) {
            emit_value_to_double(ctx, value_type);
            ctx.emitter.fld_st(0);
            if (auto status = emit_lvalue_storage(ctx, target, Reg::edx);
                !status.ok()) {
                return status;
            }
            ctx.emitter.fstp_mem64(mem(Reg::edx));
            return {};
        }
        if (target.type == ValueType::Float) {
            emit_value_to_float(ctx, value_type);
            ctx.emitter.push_r32(Reg::eax);
            if (auto status = emit_lvalue_storage(ctx, target, Reg::edx);
                !status.ok()) {
                return status;
            }
            ctx.emitter.pop_r32(Reg::eax);
            ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
            return {};
        }
        if (value_type == ValueType::Double ||
            value_type == ValueType::Float) {
            emit_value_to_int(ctx, value_type);
        }
        ctx.emitter.push_r32(Reg::eax);
        if (auto status = emit_lvalue_storage(ctx, target, Reg::edx);
            !status.ok()) {
            return status;
        }
        ctx.emitter.pop_r32(Reg::eax);
        emit_store_member_slot(ctx, Reg::edx, 0, target);
        return {};
    }
    // W20c3a：参考参数写入调用方数据（double 写 8 字节）。
    if (target.slot.is_reference) {
        if (target.type == ValueType::Statement) {
            // C90-1a：`参考 语句型` 槽内是调用方 8B 值的地址，写两个 dword。
            if (auto status = emit_value_to_statement(ctx, value_type);
                !status.ok()) {
                return status;
            }
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::ebp, target.slot.disp));
            ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
            ctx.emitter.mov_mem_r32(mem(Reg::ecx, 4), Reg::edx);
            return {};
        }
        if (target.type == ValueType::Long) {
            emit_value_to_long(ctx, value_type);
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::ebp, target.slot.disp));
            ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
            ctx.emitter.mov_mem_r32(mem(Reg::ecx, 4), Reg::edx);
            return {};
        }
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::ebp, target.slot.disp));
        if (target.type == ValueType::Double) {
            emit_value_to_double(ctx, value_type);
            ctx.emitter.fld_st(0);
            ctx.emitter.fstp_mem64(mem(Reg::edx));
            return {};
        }
        if (target.type == ValueType::Float) {
            emit_value_to_float(ctx, value_type);
            ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
            return {};
        }
        if (value_type == ValueType::Double ||
            value_type == ValueType::Float) {
            emit_value_to_int(ctx, value_type);
        }
        // R14-2：参考的窄整数目标按声明类型截断/扩展，并只写声明宽度
        // （引用可能指向 1B/2B 打包数组元素，写 4B 会越界改邻元素）。
        emit_normalize_narrow_int(ctx, target.type_code);
        if (is_byte_type_code(target.type_code)) {
            ctx.emitter.mov_m8_r8(mem(Reg::edx), Reg8::al);
        } else if (is_short_type_code(target.type_code)) {
            ctx.emitter.mov_m16_r16(mem(Reg::edx), Reg16::ax);
        } else {
            ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
        }
        return {};
    }
    if (target.type == ValueType::Statement) {
        // C90-1a：局部/形参/全局语句型写满 8B（不复刻 ECL 只写低 dword）。
        if (auto status = emit_value_to_statement(ctx, value_type);
            !status.ok()) {
            return status;
        }
        if (target.is_global) {
            emit_store_data_long(ctx, *target.data);
        } else {
            ctx.emitter.mov_mem_r32(mem(Reg::ebp, target.slot.disp), Reg::eax);
            ctx.emitter.mov_mem_r32(mem(Reg::ebp, target.slot.disp + 4),
                                    Reg::edx);
        }
        return {};
    }
    if (target.type == ValueType::Long) {
        emit_value_to_long(ctx, value_type);
        if (target.is_global) {
            emit_store_data_long(ctx, *target.data);
        } else {
            ctx.emitter.mov_mem_r32(mem(Reg::ebp, target.slot.disp), Reg::eax);
            ctx.emitter.mov_mem_r32(mem(Reg::ebp, target.slot.disp + 4),
                                    Reg::edx);
        }
        return {};
    }
    if (target.type == ValueType::Double) {
        emit_value_to_double(ctx, value_type);
        ctx.emitter.fld_st(0);
        if (target.is_global) {
            emit_store_data_double(ctx, *target.data);
        } else {
            ctx.emitter.fstp_mem64(mem(Reg::ebp, target.slot.disp));
        }
        return {};
    }
    if (target.type == ValueType::Float) {
        emit_value_to_float(ctx, value_type);
        if (target.is_global) {
            emit_store_data_int(ctx, *target.data);
        } else {
            ctx.emitter.mov_mem_r32(mem(Reg::ebp, target.slot.disp), Reg::eax);
        }
        return {};
    }
    if (value_type == ValueType::Double || value_type == ValueType::Float) {
        emit_value_to_int(ctx, value_type);
    }
    // R14-2：字节型 b=300 → 44、短整数 s=70000 → 4464（ECL 实测）；
    // 槽仍 4B，高字节零扩展，读路径按宽度符号扩展。
    emit_normalize_narrow_int(ctx, target.type_code);
    if (target.is_global) {
        emit_store_data_int(ctx, *target.data);
    } else {
        ctx.emitter.mov_mem_r32(mem(Reg::ebp, target.slot.disp), Reg::eax);
    }
    return {};
}

// 成员链是否以数组元素（Index）为根（D25）。静态 MemberPath 无法表达
// 运行期下标，这类成员左值/取址改用 emit_member_address 逐级寻址。
bool member_chain_has_index(const ast::Program& program, ast::ExprId id) {
    const ast::Expr* expr = ast::expr_at(program, id);
    const std::size_t limit = program.arena.exprs.size() + 1;
    for (std::size_t guard = 0; expr != nullptr && guard < limit; ++guard) {
        if (expr->kind == ast::ExprKind::Index) return true;
        if (expr->kind != ast::ExprKind::Member) return false;
        expr = ast::expr_at(program, expr->expr_a);
    }
    return false;
}

common::Result<LValue> resolve_lvalue(Context& ctx, ast::ExprId id) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) {
        return common::Status::failure(
            "codegen: assignment target is not an expression");
    }
    if (expr->kind == ast::ExprKind::Member) {
        // 枚举成员是编译期常量，不是内存左值。
        if (const ast::Ref* member_ref =
                ast::ref_at(ctx.program, expr->ref);
            member_ref != nullptr) {
            auto base_code =
                expression_type_code(ctx, expr->expr_a, 0);
            if (base_code.ok() &&
                support_enum_element(ctx, base_code.value(),
                                     member_ref->tag) != nullptr) {
                return common::Status::failure(
                    "codegen: 枚举成员是常量，不能作为赋值目标或取地址");
            }
        }
        const bool via_index = member_chain_has_index(ctx.program, id);
        MemberPath path;
        if (!via_index) {
            auto resolved = resolve_member_path(ctx, id, 0);
            if (!resolved.ok()) return resolved.status();
            path = std::move(resolved.value());
        }
        auto member = resolve_member_info(ctx, *expr, 0);
        if (!member.ok()) return member.status();
        const StructField& field = *member.value().field;
        if (field.is_array) {
            if (field.array_unsupported) {
                return common::Status::failure(
                    member_array_unsupported_message(ctx.program, field));
            }
            // W20b2：阶段 1 禁止成员数组整体赋值（深拷贝留阶段 2）。
            return common::Status::failure(
                "codegen: 成员数组整体赋值尚未实现（阶段 2） (成员 \"" +
                std::string(ast::string_at(ctx.program, field.name)) +
                "\", tag " + std::to_string(field.tag) + ")");
        }
        LValue value;
        if (!via_index) {
            value.is_global = path.root == PathRoot::GlobalSlot;
            value.slot = path.slot;
            value.data = path.data;
            value.is_class_member = path.root == PathRoot::ClassSlot ||
                                    path.root == PathRoot::SelfSlot;
        }
        value.is_member = true;
        value.member_expr = id;
        value.member_offset = 0;  // 统一由 member_expr 求址
        value.type = field.is_struct ? ValueType::Struct : field.type;
        value.type_code = field.type_code;
        value.is_struct = field.is_struct;
        value.size = field.size;
        return value;
    }
    if (expr->kind == ast::ExprKind::CallExpr) {
        // ECL 的“赋值”只接受变量/数组：方法调用作左值在可达方法里报
        // 10051（docs/reference/remaining-codegen-abi.md §6）。
        // 不实现“写穿调用返回值”的 ABI。
        return common::Status::failure(
            "codegen: ECL_10051: 错误(10051): “赋值”库命令的参数“被赋值"
            "的变量或变量数组”需要直接提供数组或非数组变量。");
    }
    if (expr->kind != ast::ExprKind::RefExpr) {
        return common::Status::failure(
            std::string("codegen not implemented for assignment target ") +
            ast::expr_kind_name(expr->kind));
    }
    const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
    if (ref == nullptr || ref->kind != ast::RefKind::Variable) {
        return common::Status::failure(
            "codegen: assignment target must be a variable");
    }
    LValue value;
    if (const VariableSlot* slot = find_slot(ctx, ref->tag);
        slot != nullptr) {
        value.slot = *slot;
        value.type = slot->is_struct ? ValueType::Struct : slot->type;
        value.type_code = slot->type_code;
        value.is_struct = slot->is_struct;
        value.size = slot->size;
        return value;
    }
    if (const DataVariable* data = find_data(ctx, ref->tag);
        data != nullptr) {
        value.is_global = true;
        value.data = data;
        value.type = data->is_struct ? ValueType::Struct : data->type;
        value.type_code = data->type_code;
        value.is_struct = data->is_struct;
        value.size = data->size;
        return value;
    }
    // W20c2a：类方法内未加限定的成员变量 => self + 偏移。
    if (const StructField* field = find_self_field(ctx, ref->tag);
        field != nullptr) {
        if (field->is_array) {
            if (field->array_unsupported) {
                return common::Status::failure(
                    member_array_unsupported_message(ctx.program, *field));
            }
            return common::Status::failure(
                "codegen: 成员数组整体赋值尚未实现（阶段 2） (成员 \"" +
                std::string(ast::string_at(ctx.program, field->name)) +
                "\", tag " + std::to_string(field->tag) + ")");
        }
        value.slot.tag = 0;
        value.slot.type = ValueType::Int;
        value.slot.size = 4;
        value.slot.disp = ctx.self_disp;  // 槽内即对象块指针
        value.is_member = true;
        value.is_class_member = true;
        value.member_expr = id;  // 未限定 self 成员：MemberPath 求址
        value.member_offset = 0;
        value.type = field->is_struct ? ValueType::Struct : field->type;
        value.type_code = field->type_code;
        value.is_struct = field->is_struct;
        value.size = field->size;
        return value;
    }
    return common::Status::failure(
        "codegen: assignment target variable not in layout");
}

// ---------- 表达式发射 ----------

common::Status emit_variable_address_call(Context& ctx,
                                          const ast::Range& args,
                                          bool data_address) {
    if (args.count != 1 ||
        args.begin + args.count >
            ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: 取变量地址/取变量数据地址 requires exactly one "
            "argument");
    }
    const ast::ExprId id = ctx.program.arena.expr_children[args.begin];
    const ast::Expr* arg = ast::expr_at(ctx.program, id);
    if (arg == nullptr) {
        return common::Status::failure(
            "codegen: 取变量地址/取变量数据地址 argument is missing");
    }
    if (ast::value_cat(ctx.program, id) != ast::ValueCat::LValue) {
        return common::Status::failure(
            "codegen: 取变量地址/取变量数据地址 的实参必须是变量、成员或"
            "数组元素");
    }
    // 1) 数组元素：标量元素返回元素地址；文本/字节集元素的数据地址是
    //    元素槽内保存的指针（与标量变量规则一致）。
    if (arg->kind == ast::ExprKind::Index) {
        auto array = array_ref_for_index(ctx, *arg);
        if (!array.ok()) {
            // 字节集下标 b[i] 是单字节元素地址；其余错误原样返回。
            auto base_code = expression_type_code(ctx, arg->expr_a, 0);
            if (base_code.ok() &&
                is_binary_type_code(base_code.value())) {
                return emit_byteset_element_address(ctx, *arg, Reg::eax);
            }
            return array.status();
        }
        if (auto status =
                emit_array_element_address(ctx, *arg, Reg::edx);
            !status.ok()) {
            return status;
        }
        if (data_address &&
            (array.value().element_type == ValueType::Text ||
             array.value().element_type == ValueType::Binary)) {
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
            if (array.value().element_type == ValueType::Binary) {
                emit_binary_data_pointer(ctx, Reg::eax);
            }
            return {};
        }
        ctx.emitter.mov_r32_r32(Reg::eax, Reg::edx);
        return {};
    }
    // 2) 数组变量：数据地址 = 元素区首地址；变量地址 = 槽地址。
    auto is_array = expression_is_array_variable(ctx, *arg);
    if (!is_array.ok()) return is_array.status();
    if (is_array.value()) {
        auto array = resolve_array_ref(ctx, *arg);
        if (!array.ok()) return array.status();
        if (data_address) {
            emit_array_data_address(ctx, array.value(), Reg::eax);
        } else {
            emit_array_slot_address(ctx, array.value(), Reg::eax);
        }
        return {};
    }
    // 3) 文本/字节集数据地址：槽内保存的堆指针。
    auto type = infer_expr(ctx, id, 0);
    if (!type.ok()) return type.status();
    if (auto status = emit_storage_address(ctx, id, Reg::eax, 0);
        !status.ok()) {
        return status;
    }
    if (data_address &&
        (type.value() == ValueType::Text ||
         type.value() == ValueType::Binary)) {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::eax));
        if (type.value() == ValueType::Binary) {
            emit_binary_data_pointer(ctx, Reg::eax);
        }
    }
    return {};
}

// W20c4：字节集字面量 {1,2,3}。构造只读静态块
// [u32 ref=1][u32 size][data]；赋值时再由 bin_copy helper 深拷贝进堆块。
// 结果在 econst（受 _krnl_MFree 常量保护区覆盖），所有权记为 Const：
// 不主动交给 _krnl_MFree。
// 调用方需已确认目标是字节集（数组字面量仍走 emit_array_literal）。
common::Status emit_byteset_literal(Context& ctx, const ast::Expr& expr) {
    if (expr.kids.begin + expr.kids.count >
        ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: byteset literal element index out of range");
    }
    StaticBlock block;
    block.symbol = "__ecxx_bin_" + symbol_scope_id(ctx) + "_" +
                   std::to_string(ctx.static_blocks.size());
    block.bytes.assign(kBinHeaderSize + expr.kids.count, 0);
    const auto put_u32 = [&block](std::uint32_t offset,
                                  std::uint32_t value) {
        block.bytes[offset] = static_cast<std::uint8_t>(value & 0xFF);
        block.bytes[offset + 1] =
            static_cast<std::uint8_t>((value >> 8) & 0xFF);
        block.bytes[offset + 2] =
            static_cast<std::uint8_t>((value >> 16) & 0xFF);
        block.bytes[offset + 3] =
            static_cast<std::uint8_t>((value >> 24) & 0xFF);
    };
    put_u32(0, 1);  // ref/flags
    put_u32(4, expr.kids.count);
    for (std::uint32_t i = 0; i < expr.kids.count; ++i) {
        const ast::Expr* element = ast::expr_at(
            ctx.program,
            ctx.program.arena.expr_children[expr.kids.begin + i]);
        if (element == nullptr) {
            return common::Status::failure(
                "codegen not implemented for byteset literal element");
        }
        // B112：`#常量`（Literal/Const 或 txt 的 RefExpr/Constant）按常量
        // 声明折叠为数值元素。ECL 接受 `连续赋值 ({#K}, bin)`（tmp/b112）。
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
        if (decl == nullptr &&
            element->kind != ast::ExprKind::Literal) {
            return common::Status::failure(
                "codegen not implemented for byteset literal element");
        }
        const auto kind = decl != nullptr
                              ? decl->kind
                              : static_cast<ast::LitKind>(element->lit_kind);
        const std::uint64_t value =
            decl != nullptr ? decl->value : element->value;
        if (kind == ast::LitKind::Double) {
            double number = 0.0;
            std::memcpy(&number, &value, sizeof(number));
            block.bytes[kBinHeaderSize + i] =
                static_cast<std::uint8_t>(static_cast<std::int64_t>(number));
            continue;
        }
        if (kind != ast::LitKind::Int) {
            // ECL 10044：字节集字面量只接受数值元素；逻辑/文本等数组不能
            // 转换到字节集（`b ＝ {真, 假}` / `b ＝ {"a"}`）。bind 阶段已报
            // 10044，此处兜底禁止按 1/0 静默发射。
            return common::Status::failure(
                "codegen: byteset literal element " +
                std::string(ast::lit_kind_name(kind)) +
                " is not convertible to byteset (ECL 10044)");
        }
        block.bytes[kBinHeaderSize + i] =
            static_cast<std::uint8_t>(value & 0xFFu);
    }
    const std::size_t start = ctx.emitter.size();
    ctx.emitter.mov_r32_imm32(Reg::eax, 0);
    ctx.fixups.push_back(
        ctx.fixup(static_cast<std::uint32_t>(start + 1), block.symbol,
                  kRelDir32));
    ctx.static_blocks.push_back(std::move(block));
    ctx.expr_bin_owner = BinOwner::Const;
    return {};
}

// B101 项 5：进入**通用型实参**（声明 0x80000000 / 省略）的数值字面量数组。
// ECL 1.2.5.7 把它编组为 dt=0x80000005（字节集）的常量，数据是元素按
// “自然宽度”拼接（0..255 → 1B；int32 内其余整数 → 4B；非整数/超 int32
// → 8B），**没有数组计数头**（docs/reference/b101-literal-array-probes.md
// §8）。与 is_plain_numeric_array_literal 的区别：这里只接受 Int/Double
// 字面量元素（逻辑/日期/文本/常量元素保持既有路径）；空 `{}` 也算，产出
// 0 字节数据。
bool is_generic_numeric_array_literal(const Context& ctx, ast::ExprId id) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr || expr->kind != ast::ExprKind::Array) return false;
    if (expr->u8b == static_cast<std::uint8_t>(ast::ArrayHint::ByteSet)) {
        return false;
    }
    if (expr->kids.begin + expr->kids.count >
        ctx.program.arena.expr_children.size()) {
        return false;
    }
    for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
        const ast::Expr* element = ast::expr_at(
            ctx.program, ctx.program.arena.expr_children[expr->kids.begin + i]);
        if (element == nullptr || element->kind != ast::ExprKind::Literal) {
            return false;
        }
        const auto kind = static_cast<ast::LitKind>(element->lit_kind);
        if (kind != ast::LitKind::Int && kind != ast::LitKind::Double) {
            return false;
        }
    }
    return true;
}

// 发射上面的自然宽度字节集常量块 `[u32 ref=1][u32 len][元素字节...]`
// （符号前缀 `__ecxx_bin` → econst，受 _krnl_MFree 常量保护区覆盖）。
// 结果指针在 eax，所有权 Const。
common::Status emit_generic_numeric_array_block(Context& ctx,
                                                const ast::Expr& expr) {
    if (expr.kids.begin + expr.kids.count >
        ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: array literal element index out of range");
    }
    const std::uint32_t count = expr.kids.count;
    std::vector<double> values;
    values.reserve(count);
    bool any_wide = false;   // 非整数或超 int32 → 8B
    bool all_byte = true;    // 全部 0..255 → 1B
    for (std::uint32_t i = 0; i < count; ++i) {
        const ast::Expr* element = ast::expr_at(
            ctx.program, ctx.program.arena.expr_children[expr.kids.begin + i]);
        if (element == nullptr || element->kind != ast::ExprKind::Literal) {
            return common::Status::failure(
                "codegen: natural array block requires numeric literals");
        }
        const auto kind = static_cast<ast::LitKind>(element->lit_kind);
        double number = 0.0;
        if (kind == ast::LitKind::Double) {
            std::memcpy(&number, &element->value, sizeof(number));
        } else if (kind == ast::LitKind::Int) {
            number = static_cast<double>(
                static_cast<std::int64_t>(element->value));
        } else {
            return common::Status::failure(
                "codegen: natural array block requires numeric literals");
        }
        const bool integral = std::isfinite(number) &&
                              number == std::trunc(number) &&
                              number >= -2147483648.0 &&
                              number <= 2147483647.0;
        if (!integral) {
            any_wide = true;
        } else if (number < 0.0 || number > 255.0) {
            all_byte = false;
        }
        values.push_back(number);
    }
    const std::uint32_t element_width =
        any_wide ? 8u : (all_byte ? 1u : 4u);
    const std::uint32_t data_bytes = count * element_width;
    StaticBlock block;
    block.symbol = "__ecxx_binnat_" + symbol_scope_id(ctx) + "_" +
                   std::to_string(ctx.static_blocks.size());
    block.bytes.assign(kBinHeaderSize + data_bytes, 0);
    const auto put_u32 = [&block](std::uint32_t offset,
                                  std::uint32_t value) {
        block.bytes[offset] = static_cast<std::uint8_t>(value & 0xFF);
        block.bytes[offset + 1] =
            static_cast<std::uint8_t>((value >> 8) & 0xFF);
        block.bytes[offset + 2] =
            static_cast<std::uint8_t>((value >> 16) & 0xFF);
        block.bytes[offset + 3] =
            static_cast<std::uint8_t>((value >> 24) & 0xFF);
    };
    put_u32(0, 1);           // ref/flags
    put_u32(4, data_bytes);  // 元素自然宽度拼接后的字节数
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t offset = kBinHeaderSize + i * element_width;
        if (element_width == 8) {
            std::uint64_t bits = 0;
            std::memcpy(&bits, &values[i], sizeof(bits));
            put_u32(offset, static_cast<std::uint32_t>(bits & 0xFFFFFFFFu));
            put_u32(offset + 4,
                    static_cast<std::uint32_t>((bits >> 32) & 0xFFFFFFFFu));
        } else if (element_width == 4) {
            put_u32(offset, static_cast<std::uint32_t>(
                                static_cast<std::int32_t>(values[i])));
        } else {
            block.bytes[offset] = static_cast<std::uint8_t>(
                static_cast<std::int32_t>(values[i]) & 0xFF);
        }
    }
    const std::size_t start = ctx.emitter.size();
    ctx.emitter.mov_r32_imm32(Reg::eax, 0);
    ctx.fixups.push_back(
        ctx.fixup(static_cast<std::uint32_t>(start + 1), block.symbol,
                  kRelDir32));
    ctx.static_blocks.push_back(std::move(block));
    ctx.expr_bin_owner = BinOwner::Const;
    return {};
}

// G3-D：把一段已解析的字节集数据（资源常量/默认空返回值）落成 econst
// 静态块 `{ref=1,len,data...}`，结果指针在 eax，所有权 Const。
bool is_byteset_context_value(Context& ctx, ast::ExprId id) {
    return is_plain_numeric_array_literal(ctx, id) ||
           is_byteset_select_literal(ctx, id);
}

// 按字节集语义发射实参：数值数组字面量 → 静态字节集块；选择取选中
// 分支的字节集块。结果在 eax，所有权为 Const（静态块，绝不释放）。
common::Status emit_byteset_context_value(Context& ctx, ast::ExprId id, std::uint32_t depth) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr != nullptr && expr->kind == ast::ExprKind::Array &&
        is_plain_numeric_array_literal(ctx, id)) {
        return emit_byteset_literal(ctx, *expr);
    }
    if (expr == nullptr || !is_byteset_select_literal(ctx, id)) {
        return emit_expr(ctx, id, depth);
    }
    const ast::ExprId cond_id =
        ctx.program.arena.expr_children[expr->kids.begin];
    const auto emit_branch = [&ctx](ast::ExprId branch) -> common::Status {
        if (is_empty_literal(ctx, branch)) {
            ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
            return {};
        }
        const ast::Expr* node = ast::expr_at(ctx.program, branch);
        if (node == nullptr || node->kind != ast::ExprKind::Array) {
            return common::Status::failure(
                "codegen: 字节集选择分支不是数值数组字面量");
        }
        return emit_byteset_literal(ctx, *node);
    };
    if (auto status = emit_expr(ctx, cond_id, depth + 1); !status.ok()) {
        return status;
    }
    emit_normalize_bool(ctx, type_of(ctx, cond_id));
    ctx.emitter.push_r32(Reg::eax);
    if (auto status = emit_branch(
            ctx.program.arena.expr_children[expr->kids.begin + 1]);
        !status.ok()) {
        return status;
    }
    ctx.emitter.push_r32(Reg::eax);
    if (auto status = emit_branch(
            ctx.program.arena.expr_children[expr->kids.begin + 2]);
        !status.ok()) {
        return status;
    }
    ctx.emitter.mov_r32_r32(Reg::ecx, Reg::eax);  // false 分支
    ctx.emitter.pop_r32(Reg::edx);                // true 分支
    ctx.emitter.pop_r32(Reg::eax);                // cond
    const LabelId pick_true = ctx.emitter.create_label();
    const LabelId done = ctx.emitter.create_label();
    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.jcc_label(Condition::ne, pick_true);
    ctx.emitter.mov_r32_r32(Reg::eax, Reg::ecx);
    ctx.emitter.jmp_label(done);
    ctx.emitter.bind_label(pick_true);
    ctx.emitter.mov_r32_r32(Reg::eax, Reg::edx);
    ctx.emitter.bind_label(done);
    ctx.expr_bin_owner = BinOwner::Const;
    return {};
}

// 数组字面量元素的编译期标量。普通 Literal 直接取自身；`Const`（`#名称`）
// 按常量声明的实际字面量展开（ECL 对 `{ #常量, ... }` 同样按常量值构造
// 数组块）。文本/字节集常量不在此路径：文本元素走
// emit_text_element_pointer/“文本数组堆块”，字节集元素走字节集字面量路径。
common::Status emit_array_static_block(Context& ctx, const ast::Expr& expr,
                                       ValueType element_type,
                                       std::uint32_t element_size) {
    if (expr.kids.begin + expr.kids.count >
        ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: array literal element index out of range");
    }
    if (element_size == 0) element_size = value_type_size(element_type);
    const std::uint32_t data_offset = 8;  // 1 维
    const std::uint32_t block_size =
        align4(data_offset + expr.kids.count * element_size);
    StaticBlock block;
    block.symbol = "__ecxx_arr_" + symbol_scope_id(ctx) + "_" +
                   std::to_string(ctx.static_blocks.size());
    block.bytes.assign(block_size, 0);
    const auto put_u32 = [&block](std::uint32_t offset,
                                  std::uint32_t value) {
        block.bytes[offset] = static_cast<std::uint8_t>(value & 0xFF);
        block.bytes[offset + 1] =
            static_cast<std::uint8_t>((value >> 8) & 0xFF);
        block.bytes[offset + 2] =
            static_cast<std::uint8_t>((value >> 16) & 0xFF);
        block.bytes[offset + 3] =
            static_cast<std::uint8_t>((value >> 24) & 0xFF);
    };
    put_u32(0, 1);  // nDims
    put_u32(4, expr.kids.count);  // dim[0]
    for (std::uint32_t i = 0; i < expr.kids.count; ++i) {
        const ast::Expr* element = ast::expr_at(
            ctx.program,
            ctx.program.arena.expr_children[expr.kids.begin + i]);
        if (element == nullptr ||
            (element->kind != ast::ExprKind::Literal &&
             element->kind != ast::ExprKind::RefExpr)) {
            return common::Status::failure(
                "codegen not implemented for array literal element");
        }
        ast::LitKind kind = ast::LitKind::Int;
        std::uint64_t element_value = 0;
        if (auto status = resolve_array_literal_scalar(ctx, *element, kind,
                                                       element_value);
            !status.ok()) {
            return status;
        }
        if (kind != ast::LitKind::Int && kind != ast::LitKind::Bool &&
            kind != ast::LitKind::Double && kind != ast::LitKind::Date) {
            return common::Status::failure(
                "codegen not implemented for array literal element " +
                std::string(ast::lit_kind_name(kind)));
        }
        const std::uint32_t offset = data_offset + i * element_size;
        // 批 67：>int32 的 Int 字面量按 ECL 的 f64 值参与元素转换。
        const bool value_is_double =
            kind == ast::LitKind::Double || kind == ast::LitKind::Date ||
            (kind == ast::LitKind::Int &&
             !ecl_int_literal_is_int(
                 static_cast<std::int64_t>(element_value)));
        const auto value_as_double = [&]() {
            if (kind == ast::LitKind::Double ||
                kind == ast::LitKind::Date) {
                double wide = 0.0;
                std::memcpy(&wide, &element_value, sizeof(wide));
                return wide;
            }
            if (kind == ast::LitKind::Bool) {
                return element_value != 0 ? 1.0 : 0.0;
            }
            return static_cast<double>(
                static_cast<std::int64_t>(element_value));
        };
        if (element_type == ValueType::Float) {
            // 小数元素：float32 位模式（ECL 1.1 就近舍入为 CD CC 8C 3F）。
            float number = 0.0f;
            if (value_is_double) {
                number = static_cast<float>(value_as_double());
            } else {
                const std::int32_t integer =
                    kind == ast::LitKind::Bool
                        ? (element_value != 0 ? 1 : 0)
                        : static_cast<std::int32_t>(
                              static_cast<std::uint32_t>(element_value));
                number = static_cast<float>(integer);
            }
            std::uint32_t bits = 0;
            std::memcpy(&bits, &number, sizeof(bits));
            put_u32(offset, bits);
        } else if (element_size == 8) {
            std::uint64_t bits = element_value;
            if (value_is_double &&
                kind != ast::LitKind::Double &&
                kind != ast::LitKind::Date) {
                const double value = value_as_double();
                std::memcpy(&bits, &value, sizeof(bits));
            } else if (!value_is_double) {
                const double value =
                    kind == ast::LitKind::Bool
                        ? (element_value != 0 ? 1.0 : 0.0)
                        : static_cast<double>(static_cast<std::int32_t>(
                              static_cast<std::uint32_t>(element_value)));
                std::memcpy(&bits, &value, sizeof(bits));
            }
            put_u32(offset, static_cast<std::uint32_t>(bits & 0xFFFFFFFFu));
            put_u32(offset + 4,
                    static_cast<std::uint32_t>((bits >> 32) & 0xFFFFFFFFu));
        } else {
            std::uint32_t value = 0;
            if (kind == ast::LitKind::Double) {
                double number = 0.0;
                std::memcpy(&number, &element_value, sizeof(number));
                value = static_cast<std::uint32_t>(
                    static_cast<std::int32_t>(number));
            } else {
                value = kind == ast::LitKind::Bool
                            ? (element_value != 0 ? 1u : 0u)
                            : static_cast<std::uint32_t>(element_value);
            }
            // 窄元素只写低 8/16 位（与运行期赋值截断一致）。
            if (element_size == 1) {
                block.bytes[offset] = static_cast<std::uint8_t>(value & 0xFF);
            } else if (element_size == 2) {
                block.bytes[offset] =
                    static_cast<std::uint8_t>(value & 0xFF);
                block.bytes[offset + 1] =
                    static_cast<std::uint8_t>((value >> 8) & 0xFF);
            } else {
                put_u32(offset, value);
            }
        }
    }
    const std::size_t start = ctx.emitter.size();
    ctx.emitter.mov_r32_imm32(Reg::eax, 0);
    ctx.fixups.push_back(
        ctx.fixup(static_cast<std::uint32_t>(start + 1), block.symbol));
    ctx.static_blocks.push_back(std::move(block));
    return {};
}

// 文本元素数组字面量（`a = {"x", "y"}`）：运行期分配堆块
// `[nDims=1][count][元素指针…]`，元素指向 econst 文本常量（Const）。
// 对应 ECL 的 econst 静态数组块；ecxx 的 StaticBlock 不支持块内重定位，
// 因此改为堆块，赋值时直接安装（元素是只读常量，无需再深拷贝）。
common::Status emit_member_array_assign(Context& ctx, ast::ExprId target_id,
                                        ast::ExprId value_id) {
    const ast::Expr* target_expr = ast::expr_at(ctx.program, target_id);
    if (target_expr == nullptr) {
        return common::Status::failure(
            "codegen: 成员数组整体赋值目标缺失");
    }
    auto target = resolve_array_ref(ctx, *target_expr);
    if (!target.ok()) return target.status();
    const ArrayRef array = target.value();

    const ast::Expr* value = ast::expr_at(ctx.program, value_id);
    if (value == nullptr) {
        return common::Status::failure(
            "codegen: 成员数组整体赋值缺少右侧表达式");
    }
    // 数组返回调用（如 `分割文本(...)`）：返回值是调用方拥有的数组堆块，
    // ECL 直接把所有权转入目标数组（不复制、不释放源）。文本元素数组的
    // 元素指针属于该块，随目标槽一起在后续释放。
    bool owned_source = false;
    if (value->kind == ast::ExprKind::CallExpr) {
        ValueType source_element = ValueType::Int;
        std::uint32_t source_element_code = 0;
        if (!call_returns_array_value(ctx, *value, source_element,
                                      source_element_code)) {
            return common::Status::failure(
                "codegen: 成员数组整体赋值需要数组源（右侧调用不返回数组，"
                "offset=" +
                std::to_string(value->offset) + "）");
        }
        if (array.element_is_struct || array.element_is_class) {
            return common::Status::failure(
                "codegen: 成员数组整体赋值不支持把调用返回数组写入结构/类"
                "元素数组");
        }
        if (array.element_type != source_element) {
            return common::Status::failure(
                "codegen: 成员数组整体赋值元素类型不匹配（目标码 0x" +
                std::to_string(array.element_type_code) + "，源码 0x" +
                std::to_string(source_element_code) + "）");
        }
        if (auto status = emit_expr(ctx, value_id, 0); !status.ok()) {
            return status;
        }
        owned_source = true;
    }
    if (owned_source) {
        // eax 已是独立堆块，直接走“释放旧目标 → 写槽”。
    } else if (value->kind == ast::ExprKind::Array) {
        if (value->u8b ==
            static_cast<std::uint8_t>(ast::ArrayHint::ByteSet)) {
            return common::Status::failure(
                "codegen: 成员数组整体赋值不接受字节集字面量");
        }
        if (array.element_is_struct || array.element_is_class) {
            return common::Status::failure(
                "codegen: 结构/类元素成员数组不支持数组字面量整体赋值"
                "（阶段 2c）");
        }
        // 变体型数组只接受变体型数组源；字面量恒为数值/文本数组
        // （ECL pE/pI → 10044），绝不可把静态标量块当 16B 块指针克隆。
        if (array.element_type == ValueType::Variant) {
            return common::Status::failure(
                "codegen: 数组字面量不能赋给变体型元素数组（ECL 10044）");
        }
        if (array.element_type == ValueType::Text) {
            // 文本元素字面量：构造 `{nDims,count,econst指针...}` 独立堆块，
            // 元素是只读 text 常量（MFree 的 econst 保护区不会释放它们）。
            if (auto status = emit_text_array_literal_heap(ctx, *value);
                !status.ok()) {
                return status;
            }
            owned_source = true;
        } else if (auto status = emit_array_static_block(
                       ctx, *value, array.element_type, array.element_size);
                   !status.ok()) {
            return status;
        }
    } else {
        if (value->kind != ast::ExprKind::RefExpr &&
            value->kind != ast::ExprKind::Member) {
            return common::Status::failure(
                "codegen: 成员数组整体赋值需要数组源（右侧不是数组变量或"
                "字面量，kind=" +
                std::string(ast::expr_kind_name(value->kind)) + " offset=" +
                std::to_string(value->offset) + "）");
        }
        auto source = resolve_array_ref(ctx, *value);
        if (!source.ok()) return source.status();
        const ArrayRef src = source.value();
        if (array.element_is_struct || src.element_is_struct ||
            array.element_is_class || src.element_is_class) {
            const bool both_struct =
                array.element_is_struct && src.element_is_struct &&
                array.element_struct != nullptr &&
                src.element_struct != nullptr &&
                array.element_struct->type_code ==
                    src.element_struct->type_code;
            const bool both_class =
                array.element_is_class && src.element_is_class &&
                array.element_class != nullptr &&
                src.element_class != nullptr &&
                array.element_class->type_code ==
                    src.element_class->type_code;
            if (!both_struct && !both_class) {
                return common::Status::failure(
                    "codegen: 成员数组整体赋值结构/类元素类型不匹配");
            }
        } else {
            const bool target_text = array.element_type == ValueType::Text;
            const bool source_text = src.element_type == ValueType::Text;
            const bool target_bin = array.element_type == ValueType::Binary;
            const bool source_bin = src.element_type == ValueType::Binary;
            if (target_text != source_text || target_bin != source_bin) {
                return common::Status::failure(
                    "codegen: 成员数组整体赋值元素类型不匹配（文本/字节集/"
                    "非文本）");
            }
            // 变体型数组只能与变体型数组互换（ECL pF/pG/pL/pM/pN 10044）。
            if ((array.element_type == ValueType::Variant ||
                 src.element_type == ValueType::Variant) &&
                array.element_type != src.element_type) {
                return common::Status::failure(
                    "codegen: 成员数组整体赋值变体型元素类型不匹配"
                    "（ECL 10044）");
            }
        }
        if (array.element_size != src.element_size) {
            return common::Status::failure(
                "codegen: 成员数组整体赋值元素宽度不匹配（目标 " +
                std::to_string(array.element_size) + "B，源 " +
                std::to_string(src.element_size) + "B）");
        }
        if (auto status = emit_expr(ctx, value_id, 0); !status.ok()) {
            return status;
        }
    }

    // eax = 源块。借用/常量源先克隆（自赋值安全）；数组返回调用已是
    // owned 堆块，直接转移所有权。随后释放目标旧块并写回。
    if (!owned_source) {
        if (auto status = emit_clone_array_block_eax(
                ctx, array.element_size, array.element_type,
                array.element_struct, array.element_class);
            !status.ok()) {
            return status;
        }
    }
    ctx.emitter.push_r32(Reg::eax);  // 新块
    emit_member_array_slot_address(ctx, array, Reg::edx);
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::edx));
    if (auto status = emit_free_array_block(
            ctx, Reg::eax, array.element_type, array.element_size,
            array.element_struct, array.element_class,
            dll_text_array_needs_safe_free(ctx, array));
        !status.ok()) {
        return status;
    }
    emit_member_array_slot_address(ctx, array, Reg::ecx);
    ctx.emitter.pop_r32(Reg::eax);
    ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
    return {};
}

// W30：数组变量整体赋值（`a ＝ {1,2,3}` / `a ＝ b`）。ECL 实测接受，
// 语义与成员数组一致：先克隆源块为新堆块（自赋值安全），再释放目标
// 旧块及元素，最后写槽并置 owned=1。数组字面量按目标元素类型构造静态
// 块，随后也克隆为独立堆块。
common::Status emit_array_variable_assign(Context& ctx, ast::ExprId target_id,
                                          ast::ExprId value_id,
                                          const ArrayRef& array) {
    (void)target_id;
    const ast::Expr* value = ast::expr_at(ctx.program, value_id);
    if (value == nullptr) {
        return common::Status::failure(
            "codegen: 数组整体赋值缺少右侧表达式");
    }
    bool literal_heap = false;
    bool owned_call = false;
    if (value->kind == ast::ExprKind::CallExpr) {
        // 数组返回调用（如 `分割文本(...)`/`分割字节集(...)`）：返回块是
        // 调用方拥有的独立堆块，ECL 直接把所有权转入目标数组（不克隆、
        // 不释放源）。文本/字节集元素指针属于该块，随目标槽在后续释放。
        ValueType source_element = ValueType::Int;
        std::uint32_t source_element_code = 0;
        if (!call_returns_array_value(ctx, *value, source_element,
                                      source_element_code)) {
            return common::Status::failure(
                "codegen: 数组整体赋值需要数组源（右侧调用不返回数组，"
                "offset=" +
                std::to_string(value->offset) + "）");
        }
        // 结构/类元素（含支持库数据类型数组，如 eAPI `取系统进程列表`
        // 返回 `进程信息[]`）：按打包后的元素类型码精确匹配；标量元素仍
        // 按 ValueType 匹配（Int/Bool 互通等）。
        const std::uint32_t target_code =
            array.element_type_code & ~0x20000000u;
        const std::uint32_t source_code =
            source_element_code & ~0x20000000u;
        const bool source_is_struct =
            ctx.data_layout.find_struct(source_code) != nullptr;
        const bool source_is_class =
            ctx.data_layout.find_class(source_code) != nullptr;
        bool element_match = true;
        if (array.element_is_struct || source_is_struct) {
            element_match = array.element_is_struct &&
                            target_code == source_code;
        } else if (array.element_is_class || source_is_class) {
            element_match = array.element_is_class &&
                            target_code == source_code;
        } else {
            element_match = array.element_type == source_element;
        }
        if (!element_match) {
            return common::Status::failure(
                "codegen: 数组整体赋值元素类型不匹配（目标码 " +
                tag_hex(target_code) + "，源码 " +
                tag_hex(source_code) + "）");
        }
        if (auto status = emit_expr(ctx, value_id, 0); !status.ok()) {
            return status;
        }
        owned_call = true;
    } else if (value->kind == ast::ExprKind::Array) {
        if (value->u8b ==
            static_cast<std::uint8_t>(ast::ArrayHint::ByteSet)) {
            return common::Status::failure(
                "codegen: 数组变量整体赋值不接受字节集字面量");
        }
        if (array.element_is_struct || array.element_is_class) {
            return common::Status::failure(
                "codegen: 结构/类元素数组不支持数组字面量整体赋值");
        }
        // 变体型数组不接受字面量（ECL pE/pI → 10044）：静态标量块不是
        // 4B 块指针数组，按 Variant 克隆会解引用整数/越界。
        if (array.element_type == ValueType::Variant) {
            return common::Status::failure(
                "codegen: 数组字面量不能赋给变体型元素数组（ECL 10044）");
        }
        if (array.element_type == ValueType::Text) {
            // 文本元素数组字面量：堆块内放 econst 常量指针，已是独立副本，
            // 不再走“克隆静态块”流程。
            if (auto status = emit_text_array_literal_heap(ctx, *value);
                !status.ok()) {
                return status;
            }
            literal_heap = true;
        } else if (auto status = emit_array_static_block(
                       ctx, *value, array.element_type, array.element_size);
                   !status.ok()) {
            return status;
        }
    } else if (value->kind == ast::ExprKind::RefExpr ||
               value->kind == ast::ExprKind::Member) {
        auto source_is_array = expression_is_array_variable(ctx, *value);
        if (!source_is_array.ok()) return source_is_array.status();
        if (!source_is_array.value()) {
            // 宽松路径（B-array-from-struct-member）：目标数组 ← 声明为
            // 标量的结构成员（真实样本 `参_返回申报要素数组 ＝
            // tmpInfo.goodModelLs`，goodModelLs 的 VarDecl 是 `文本型`，
            // 但程序在其它位置按数组使用该槽）。ECL 的强类型检查会报
            // 10044，但该构造在原始 `.e` 中真实存在且会进入 codegen：
            // 槽在运行期是 4B 数组块指针，因此按“源槽值 = 数组块指针”
            // 继续走整数组克隆/释放/写槽，绝不按标量 4B 浅写目标槽。
            // 仅接受 Member（结构/类成员）且静态元素类型码必须与目标
            // 数组元素类型一致；其余形态仍走原有错误。
            if (value->kind != ast::ExprKind::Member) {
                return common::Status::failure(
                    "codegen: 数组整体赋值需要数组源（右侧不是数组变量或"
                    "字面量）");
            }
            auto source_code = expression_type_code(ctx, value_id, 0);
            if (!source_code.ok()) return source_code.status();
            const std::uint32_t target_element_code =
                array.element_type_code & ~0x20000000u;
            const std::uint32_t source_element_code =
                source_code.value() & ~0x20000000u;
            if (source_element_code != target_element_code) {
                return common::Status::failure(
                    "codegen: 数组整体赋值元素类型不匹配（目标码 0x" +
                    tag_hex(target_element_code) + "，源码 0x" +
                    tag_hex(source_element_code) + "）");
            }
            // 源槽值即运行期数组块指针；后续克隆流程与数组变量源一致。
        } else {
        auto source = resolve_array_ref(ctx, *value);
        if (!source.ok()) return source.status();
        const ArrayRef& src = source.value();
        if (array.element_is_struct || src.element_is_struct ||
            array.element_is_class || src.element_is_class) {
            const bool both_struct =
                array.element_is_struct && src.element_is_struct &&
                array.element_struct != nullptr &&
                src.element_struct != nullptr &&
                array.element_struct->type_code ==
                    src.element_struct->type_code;
            const bool both_class =
                array.element_is_class && src.element_is_class &&
                array.element_class != nullptr &&
                src.element_class != nullptr &&
                array.element_class->type_code ==
                    src.element_class->type_code;
            if (!both_struct && !both_class) {
                return common::Status::failure(
                    "codegen: 数组整体赋值结构/类元素类型不匹配");
            }
        } else {
            const bool target_text = array.element_type == ValueType::Text;
            const bool source_text = src.element_type == ValueType::Text;
            const bool target_bin = array.element_type == ValueType::Binary;
            const bool source_bin = src.element_type == ValueType::Binary;
            if (target_text != source_text || target_bin != source_bin) {
                return common::Status::failure(
                    "codegen: 数组整体赋值元素类型不匹配（文本/字节集/"
                    "非文本）");
            }
            // 变体型数组只能与变体型数组互换（ECL pF/pG/pL/pM/pN 10044）。
            if ((array.element_type == ValueType::Variant ||
                 src.element_type == ValueType::Variant) &&
                array.element_type != src.element_type) {
                return common::Status::failure(
                    "codegen: 数组整体赋值变体型元素类型不匹配"
                    "（ECL 10044）");
            }
            if (array.element_size != src.element_size) {
                return common::Status::failure(
                    "codegen: 数组整体赋值元素宽度不匹配（目标 " +
                    std::to_string(array.element_size) + "B，源 " +
                    std::to_string(src.element_size) + "B）");
            }
        }
        }
        if (auto status = emit_expr(ctx, value_id, 0); !status.ok()) {
            return status;
        }
    } else {
        return common::Status::failure(
            "codegen: 数组整体赋值需要数组源（右侧不是数组变量或字面量）");
    }

    if (owned_call) {
        // eax 已是调用方拥有的独立堆块：保存新块 → 释放目标旧块及元素 →
        // 写槽并置 owned=1。
        ctx.emitter.push_r32(Reg::eax);
        if (auto status = emit_release_owned_with_elements(ctx, array);
            !status.ok()) {
            return status;
        }
        ctx.emitter.pop_r32(Reg::eax);
        emit_array_store_block(ctx, array, Reg::eax);
        emit_array_owned_set(ctx, array, 1);
        return {};
    }

    if (literal_heap) {
        // eax 已是由字面量构造的独立堆块（元素为 econst 文本常量）。
        ctx.emitter.push_r32(Reg::eax);
        if (auto status = emit_release_owned_with_elements(ctx, array);
            !status.ok()) {
            return status;
        }
        ctx.emitter.pop_r32(Reg::eax);
        emit_array_store_block(ctx, array, Reg::eax);
        emit_array_owned_set(ctx, array, 1);
        return {};
    }

    if (auto status = emit_clone_array_block_eax(
            ctx, array.element_size, array.element_type,
            array.element_struct, array.element_class);
        !status.ok()) {
        return status;
    }
    ctx.emitter.push_r32(Reg::eax);  // 新块
    if (auto status = emit_release_owned_with_elements(ctx, array);
        !status.ok()) {
        return status;
    }
    ctx.emitter.pop_r32(Reg::eax);
    emit_array_store_block(ctx, array, Reg::eax);
    emit_array_owned_set(ctx, array, 1);
    return {};
}

// 取数组成员数：编译期内联，按块头 nDims/dims 求元素总数。
common::Status emit_array_count(Context& ctx, const ast::Range& args) {
    if (args.count != 1 ||
        args.begin + args.count >
            ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: 取数组成员数 requires one argument");
    }
    const ast::ExprId argument =
        ctx.program.arena.expr_children[args.begin];
    const ast::Expr* arg = ast::expr_at(ctx.program, argument);
    if (arg == nullptr) {
        return common::Status::failure(
            "codegen: 取数组成员数 argument is missing");
    }
    // 实参声明类型是“通用型”：ECL 接受任意表达式，非数组在运行期返回
    // -1（`取数组成员数(a[1])`/整数变量 → -1，ECL 实测）。数组变量/
    // 成员/字面量仍走块头计数路径。
    auto is_array = expression_is_array_variable(ctx, *arg);
    if (!is_array.ok()) return is_array.status();
    bool array_expression = is_array.value() ||
                            arg->kind == ast::ExprKind::Array;
    if (!array_expression && arg->kind == ast::ExprKind::CallExpr) {
        ValueType element_type = ValueType::Int;
        std::uint32_t element_code = 0;
        array_expression =
            call_returns_array_value(ctx, *arg, element_type, element_code);
    }
    if (!array_expression) {
        // 非数组表达式：ECL 的通用型实参在运行期返回 -1。
        ctx.emitter.mov_r32_imm32(Reg::eax, 0xFFFFFFFFu);
        return {};
    }
    if (arg->kind == ast::ExprKind::RefExpr ||
        arg->kind == ast::ExprKind::Member) {
        auto resolved = resolve_array_ref(ctx, *arg);
        if (!resolved.ok()) return resolved.status();
    }
    if (auto status = emit_expr(ctx, argument, 0); !status.ok()) {
        return status;
    }

    // eax = 块指针。空数组（未定义/已清除）返回 0。
    const LabelId zero = ctx.emitter.create_label();
    const LabelId done = ctx.emitter.create_label();
    const LabelId out = ctx.emitter.create_label();
    const LabelId loop = ctx.emitter.create_label();
    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.jcc_label(Condition::e, zero);
    ctx.emitter.push_r32(Reg::esi);
    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::eax));
    ctx.emitter.mov_r32_imm32(Reg::edx, 1);
    ctx.emitter.xor_r32_r32(Reg::esi, Reg::esi);
    ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
    ctx.emitter.jcc_label(Condition::e, done);
    ctx.emitter.bind_label(loop);
    ctx.emitter.imul_r32_mem(
        Reg::edx, mem(Reg::eax, Reg::esi, 4, 4));
    ctx.emitter.inc_r32(Reg::esi);
    ctx.emitter.cmp_r32_r32(Reg::esi, Reg::ecx);
    ctx.emitter.jcc_label(Condition::b, loop);
    ctx.emitter.bind_label(done);
    ctx.emitter.mov_r32_r32(Reg::eax, Reg::edx);
    ctx.emitter.pop_r32(Reg::esi);
    ctx.emitter.jmp_label(out);
    ctx.emitter.bind_label(zero);
    ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.bind_label(out);
    return {};
}

// ---------- W20b1：动态数组命令 ----------

// _krnl_MMalloc/_krnl_MFree 已由 W18 文本连接 helper 静态链接验证：
//   void* __cdecl _krnl_MMalloc(uint32_t size);
//   void  __cdecl _krnl_MFree(void* ptr);   // 内部判空
// 直接发出一次外部 cdecl 调用（不做数组堆统计）。
//
// W35：LinkImage ABI 下，krnln 的 13 个 helper 不通过 COFF 符号调用，而是
// `call <__ecxx_help_0xNN>`：link_image 会在 code 末尾追加
// `FF 25 <help_off>` thunk 并把该操作数写进 fixup 表（kind0）。
common::Status emit_select_expr(Context& ctx, const ast::Expr& expr) {
    if (expr.kids.count != 3 ||
        expr.kids.begin + 3 > ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: 选择 requires exactly three arguments");
    }
    auto inferred = infer_select_choose(ctx, expr, 0, false);
    if (!inferred.ok()) return inferred.status();
    const ValueType result_type = inferred.value().type;
    const bool all_layout = inferred.value().all_layout;
    const auto child = [&ctx, &expr](std::uint32_t index) {
        return ctx.program.arena.expr_children[expr.kids.begin + index];
    };
    // B100 R3 Q4：常量条件静态折叠——只发射选中分支（与 ECL 一致；
    // 未选中分支可以异构，不再触发 10084）。
    if (inferred.value().constant_selector) {
        if (inferred.value().object_type_code != 0) {
            return emit_select_object_value(
                ctx, child(1 + inferred.value().selected_branch));
        }
        return emit_expr(
            ctx, child(1 + inferred.value().selected_branch), 0);
    }
    const ast::ExprId cond_id = child(0);
    const ast::ExprId true_id = child(1);
    const ast::ExprId false_id = child(2);
    const bool true_all = expr_is_all_type(ctx, true_id);
    const bool false_all = expr_is_all_type(ctx, false_id);

    // 窗口/控件/菜单对象分支：8B `{lo=obj, hi=unit}` 物化到调用方临时槽，
    // 结果 EDX:EAX = {obj, unit}（ECL 实测，docs/reference/
    // select-window-object-abi.md）。条件按 bool 归一化后 test/jz。
    if (inferred.value().object_type_code != 0) {
        constexpr std::uint32_t kSlot = 0;
        constexpr std::uint32_t kFrame = 8;
        ctx.emitter.sub_r32_imm32(Reg::esp, kFrame);
        if (auto status = emit_expr(ctx, cond_id, 0); !status.ok())
            return status;
        emit_normalize_bool(ctx, type_of(ctx, cond_id));
        const LabelId pick_false = ctx.emitter.create_label();
        const LabelId done = ctx.emitter.create_label();
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, pick_false);
        if (auto status = emit_select_object_value(ctx, true_id);
            !status.ok()) {
            return status;
        }
        ctx.emitter.mov_mem_r32(mem(Reg::esp, kSlot), Reg::eax);
        ctx.emitter.mov_mem_r32(mem(Reg::esp, kSlot + 4), Reg::edx);
        ctx.emitter.jmp_label(done);
        ctx.emitter.bind_label(pick_false);
        if (auto status = emit_select_object_value(ctx, false_id);
            !status.ok()) {
            return status;
        }
        ctx.emitter.mov_mem_r32(mem(Reg::esp, kSlot), Reg::eax);
        ctx.emitter.mov_mem_r32(mem(Reg::esp, kSlot + 4), Reg::edx);
        ctx.emitter.bind_label(done);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, kSlot));
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, kSlot + 4));
        ctx.emitter.add_r32_imm32(Reg::esp, kFrame);
        ctx.expr_owner = TextOwner::None;
        ctx.expr_bin_owner = BinOwner::None;
        ctx.expr_all_valid = false;
        ctx.expr_all_owned = false;
        return {};
    }

    // 两侧全 ALL：ECL p1d OBJ 保留 12B {lo=EAX,hi=EDX,dt=ECX}；选中点按
    // dt∈{4,5} 深拷贝并释放两侧原临时块，最后把三寄存器原样传出。
    if (all_layout) {
        constexpr std::uint32_t kCondSlot = 0;
        constexpr std::uint32_t kTrueSlot = 4;
        constexpr std::uint32_t kFalseSlot = 16;
        constexpr std::uint32_t kResultSlot = 28;
        constexpr std::uint32_t kFrame = 40;
        ctx.emitter.sub_r32_imm32(Reg::esp, kFrame);
        if (auto status = emit_expr(ctx, cond_id, 0); !status.ok())
            return status;
        emit_normalize_bool(ctx, type_of(ctx, cond_id));
        ctx.emitter.mov_mem_r32(mem(Reg::esp, kCondSlot), Reg::eax);
        const auto store_branch = [&](ast::ExprId id, bool branch_all,
                                      std::uint32_t offset) -> common::Status {
            if (!branch_all) {
                // `空` 字面量：{0,0,0}。
                ctx.emitter.mov_mem_imm32(mem(Reg::esp, offset), 0);
                ctx.emitter.mov_mem_imm32(mem(Reg::esp, offset + 4), 0);
                ctx.emitter.mov_mem_imm32(mem(Reg::esp, offset + 8), 0);
                return {};
            }
            if (auto status = emit_expr(ctx, id, 0); !status.ok())
                return status;
            ctx.emitter.mov_mem_r32(mem(Reg::esp, offset), Reg::eax);
            ctx.emitter.mov_mem_r32(mem(Reg::esp, offset + 4), Reg::edx);
            ctx.emitter.mov_mem_r32(mem(Reg::esp, offset + 8), Reg::ecx);
            return {};
        };
        if (auto status = store_branch(true_id, true_all, kTrueSlot);
            !status.ok()) {
            return status;
        }
        if (auto status = store_branch(false_id, false_all, kFalseSlot);
            !status.ok()) {
            return status;
        }
        // 选中分支：载入三寄存器；cond 槽改为保存选中 dt。
        const LabelId pick_false = ctx.emitter.create_label();
        const LabelId have_value = ctx.emitter.create_label();
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, kCondSlot));
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, pick_false);
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, kTrueSlot + 8));
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, kTrueSlot + 4));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, kTrueSlot));
        ctx.emitter.jmp_label(have_value);
        ctx.emitter.bind_label(pick_false);
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, kFalseSlot + 8));
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, kFalseSlot + 4));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, kFalseSlot));
        ctx.emitter.bind_label(have_value);
        ctx.emitter.mov_mem_r32(mem(Reg::esp, kCondSlot), Reg::ecx);
        // dt∈{4,5} 且指针非空时深拷贝选中值（文本按 strlen+1，字节集按
        // 块大小+8），随后 edx=0，dt 从槽恢复（ECL p1d OBJ 0x215-0x24d）。
        const LabelId skip_copy = ctx.emitter.create_label();
        const LabelId do_copy = ctx.emitter.create_label();
        const LabelId copy_bin = ctx.emitter.create_label();
        const LabelId copied = ctx.emitter.create_label();
        ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtText);
        ctx.emitter.jcc_label(Condition::e, do_copy);
        ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtBin);
        ctx.emitter.jcc_label(Condition::e, do_copy);
        ctx.emitter.jmp_label(skip_copy);
        ctx.emitter.bind_label(do_copy);
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, skip_copy);
        // 文本/字节集按 dt 选择拷贝 helper：ecx 先存槽，helper 可能改写。
        ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtBin);
        ctx.emitter.jcc_label(Condition::e, copy_bin);
        emit_text_deep_copy_eax(ctx);
        ctx.emitter.jmp_label(copied);
        ctx.emitter.bind_label(copy_bin);
        emit_bin_deep_copy_eax(ctx);
        ctx.emitter.bind_label(copied);
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, kCondSlot));
        ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
        ctx.emitter.bind_label(skip_copy);
        ctx.emitter.mov_mem_r32(mem(Reg::esp, kResultSlot), Reg::eax);
        ctx.emitter.mov_mem_r32(mem(Reg::esp, kResultSlot + 4), Reg::edx);
        ctx.emitter.mov_mem_r32(mem(Reg::esp, kResultSlot + 8), Reg::ecx);
        // 释放两侧原临时块（dt∈{4,5} 且指针非空）。
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, kTrueSlot + 8));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, kTrueSlot));
        emit_all_release_if_owned(ctx);
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, kFalseSlot + 8));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, kFalseSlot));
        emit_all_release_if_owned(ctx);
        // 结果三寄存器 + 空块归一化（ECL p1d 0x2f2-0x31d：文本 0xf、
        // 字节集 0x7 的空 econst 指针）。
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, kResultSlot + 8));
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, kResultSlot + 4));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, kResultSlot));
        const LabelId have_result = ctx.emitter.create_label();
        const LabelId check_bin_empty = ctx.emitter.create_label();
        ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtText);
        ctx.emitter.jcc_label(Condition::ne, check_bin_empty);
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::ne, have_result);
        if (auto status = emit_empty_text_pointer(ctx); !status.ok()) {
            return status;
        }
        ctx.emitter.jmp_label(have_result);
        ctx.emitter.bind_label(check_bin_empty);
        ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtBin);
        ctx.emitter.jcc_label(Condition::ne, have_result);
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::ne, have_result);
        if (auto status = emit_empty_bin_pointer(ctx); !status.ok()) {
            return status;
        }
        ctx.emitter.bind_label(have_result);
        ctx.emitter.add_r32_imm32(Reg::esp, kFrame);
        ctx.expr_owner = TextOwner::None;
        ctx.expr_bin_owner = BinOwner::None;
        ctx.expr_all_valid = true;
        ctx.expr_all_owned = true;
        return {};
    }

    // R13-1：数值结果 + ALL 分支（p1b/p6a/p6b/p19/p12）。分支急切求值后
    // 落槽，选中后才按 dt 分派；选中后释放**所有** ALL 分支临时块（ECL
    // p6a3 OBJ：未选中分支也释放）。Double 归一化到 st0，Bool 检查
    // ECX==0x80000002（失败错误码 5），其余按 Int。
    if ((result_type == ValueType::Int || result_type == ValueType::Bool ||
         result_type == ValueType::Double) &&
        (true_all || false_all)) {
        constexpr std::uint32_t kCondSlot = 0;
        constexpr std::uint32_t kTrueSlot = 4;
        constexpr std::uint32_t kFalseSlot = 16;
        constexpr std::uint32_t kResultSlot = 28;
        const bool double_result = result_type == ValueType::Double;
        const bool bool_result = result_type == ValueType::Bool;
        // R14-1：Date 与 Double 共用 ValueType::Double；混合分支的静态结果
        // 类型码为 kDtDate 时按日期处理（选中 ALL 检查 ECX==3，8B 直取）。
        const bool date_result =
            double_result && inferred.value().result_type_code == kDtDate;
        const std::uint32_t frame = kResultSlot + (double_result ? 8u : 4u);
        bool true_owned = false;
        bool false_owned = false;
        ctx.emitter.sub_r32_imm32(Reg::esp, frame);
        if (auto status = emit_expr(ctx, cond_id, 0); !status.ok())
            return status;
        emit_normalize_bool(ctx, type_of(ctx, cond_id));
        ctx.emitter.mov_mem_r32(mem(Reg::esp, kCondSlot), Reg::eax);
        const auto store_branch = [&](ast::ExprId id, bool branch_all,
                                      std::uint32_t offset, bool& owned_out)
            -> common::Status {
            if (auto status = emit_expr(ctx, id, 0); !status.ok())
                return status;
            if (branch_all) {
                ctx.emitter.mov_mem_r32(mem(Reg::esp, offset), Reg::eax);
                ctx.emitter.mov_mem_r32(mem(Reg::esp, offset + 4), Reg::edx);
                ctx.emitter.mov_mem_r32(mem(Reg::esp, offset + 8), Reg::ecx);
                owned_out = ctx.expr_all_owned;
            } else if (double_result) {
                if (ctx.expr_all_valid) {
                    emit_all_to_scalar(ctx, ValueType::Double);
                } else {
                    emit_value_to_double(ctx, type_of(ctx, id));
                }
                ctx.emitter.fstp_mem64(mem(Reg::esp, offset));
            } else if (bool_result) {
                if (ctx.expr_all_valid) {
                    emit_all_check_bool(ctx);
                    ctx.expr_all_valid = false;
                    ctx.expr_all_owned = false;
                } else {
                    emit_normalize_bool(ctx, type_of(ctx, id));
                }
                ctx.emitter.mov_mem_r32(mem(Reg::esp, offset), Reg::eax);
            } else {
                if (ctx.expr_all_valid) {
                    emit_all_to_scalar(ctx, ValueType::Int);
                } else {
                    emit_value_to_int(ctx, type_of(ctx, id));
                }
                ctx.emitter.mov_mem_r32(mem(Reg::esp, offset), Reg::eax);
            }
            return {};
        };
        if (auto status = store_branch(true_id, true_all, kTrueSlot, true_owned);
            !status.ok()) {
            return status;
        }
        if (auto status =
                store_branch(false_id, false_all, kFalseSlot, false_owned);
            !status.ok()) {
            return status;
        }
        // 选中分支取值 → 结果槽。
        const auto pick = [&](bool branch_all, std::uint32_t offset) {
            if (branch_all) {
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, offset + 8));
                ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, offset + 4));
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                if (date_result) {
                    // ECL p13 0x5cb-0x5fb：选中 ALL 时只检查 ECX==3，值保持
                    // EDX:EAX 8B 位模式（不调 emit_all_to_scalar，不做 x87
                    // 归一化）。
                    emit_all_check_date(ctx);
                } else if (double_result) {
                    emit_all_to_scalar(ctx, ValueType::Double);
                } else if (bool_result) {
                    emit_all_check_bool(ctx);
                } else {
                    emit_all_to_scalar(ctx, ValueType::Int);
                }
            } else if (date_result) {
                // 具体 Date 分支：8B 位模式直取（不经 x87 fld，值不变）。
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, offset + 4));
            } else if (double_result) {
                ctx.emitter.fld_mem64(mem(Reg::esp, offset));
            } else {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
            }
            if (date_result) {
                ctx.emitter.mov_mem_r32(mem(Reg::esp, kResultSlot), Reg::eax);
                ctx.emitter.mov_mem_r32(mem(Reg::esp, kResultSlot + 4),
                                        Reg::edx);
            } else if (double_result) {
                ctx.emitter.fstp_mem64(mem(Reg::esp, kResultSlot));
            } else {
                ctx.emitter.mov_mem_r32(mem(Reg::esp, kResultSlot), Reg::eax);
            }
        };
        const LabelId pick_false = ctx.emitter.create_label();
        const LabelId done = ctx.emitter.create_label();
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, kCondSlot));
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, pick_false);
        pick(true_all, kTrueSlot);
        ctx.emitter.jmp_label(done);
        ctx.emitter.bind_label(pick_false);
        pick(false_all, kFalseSlot);
        ctx.emitter.bind_label(done);
        // 释放所有 ALL 分支临时块（仅 owned；662 内联的借用/常量不释放）。
        if (true_all && true_owned) {
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, kTrueSlot + 8));
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, kTrueSlot));
            emit_all_release_if_owned(ctx);
        }
        if (false_all && false_owned) {
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, kFalseSlot + 8));
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, kFalseSlot));
            emit_all_release_if_owned(ctx);
        }
        if (double_result) {
            ctx.emitter.fld_mem64(mem(Reg::esp, kResultSlot));
        } else {
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, kResultSlot));
        }
        ctx.emitter.add_r32_imm32(Reg::esp, frame);
        ctx.expr_owner = TextOwner::None;
        ctx.expr_bin_owner = BinOwner::None;
        ctx.expr_all_valid = false;
        ctx.expr_all_owned = false;
        return {};
    }
    if (result_type == ValueType::Int || result_type == ValueType::Bool) {
        if (auto status = emit_expr(ctx, cond_id, 0); !status.ok())
            return status;
        emit_normalize_bool(ctx, type_of(ctx, cond_id));
        ctx.emitter.push_r32(Reg::eax);
        if (auto status = emit_expr(ctx, true_id, 0); !status.ok())
            return status;
        ctx.emitter.push_r32(Reg::eax);
        if (auto status = emit_expr(ctx, false_id, 0); !status.ok())
            return status;
        ctx.emitter.mov_r32_r32(Reg::ecx, Reg::eax);
        ctx.emitter.pop_r32(Reg::edx);
        ctx.emitter.pop_r32(Reg::eax);
        const LabelId pick_true = ctx.emitter.create_label();
        const LabelId done = ctx.emitter.create_label();
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::ne, pick_true);
        ctx.emitter.mov_r32_r32(Reg::eax, Reg::ecx);
        ctx.emitter.jmp_label(done);
        ctx.emitter.bind_label(pick_true);
        ctx.emitter.mov_r32_r32(Reg::eax, Reg::edx);
        ctx.emitter.bind_label(done);
        ctx.expr_owner = TextOwner::None;
        ctx.expr_bin_owner = BinOwner::None;
        return {};
    }
    if (result_type == ValueType::Double) {
        if (auto status = emit_expr(ctx, cond_id, 0); !status.ok())
            return status;
        emit_normalize_bool(ctx, type_of(ctx, cond_id));
        ctx.emitter.push_r32(Reg::eax);
        if (auto status = emit_expr(ctx, true_id, 0); !status.ok())
            return status;
        if (ctx.expr_all_valid) {
            emit_all_to_scalar(ctx, ValueType::Double);
        } else {
            emit_value_to_double(ctx, type_of(ctx, true_id));
        }
        ctx.emitter.sub_r32_imm32(Reg::esp, 8);
        ctx.emitter.fstp_mem64(mem(Reg::esp));
        if (auto status = emit_expr(ctx, false_id, 0); !status.ok())
            return status;
        if (ctx.expr_all_valid) {
            emit_all_to_scalar(ctx, ValueType::Double);
        } else {
            emit_value_to_double(ctx, type_of(ctx, false_id));
        }
        ctx.emitter.sub_r32_imm32(Reg::esp, 8);
        ctx.emitter.fstp_mem64(mem(Reg::esp));
        // 栈：[false 8B][true 8B][cond 4B]。
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));
        const LabelId pick_false = ctx.emitter.create_label();
        const LabelId done = ctx.emitter.create_label();
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, pick_false);
        ctx.emitter.fld_mem64(mem(Reg::esp, 8));
        ctx.emitter.jmp_label(done);
        ctx.emitter.bind_label(pick_false);
        ctx.emitter.fld_mem64(mem(Reg::esp));
        ctx.emitter.bind_label(done);
        // 栈帧 = cond 4B + true 8B + false 8B = 20B；此处曾误写 24，
        // 多弹 4B 破坏调用方 esp（批 3e 收尾修正）。
        ctx.emitter.add_r32_imm32(Reg::esp, 20);
        ctx.expr_owner = TextOwner::None;
        ctx.expr_bin_owner = BinOwner::None;
        return {};
    }
    // R13-1：纯具体 Float（无 ALL，ECL p6j：4B float 位直接选择，不经 x87
    // double、无 dt 检查）。
    if (result_type == ValueType::Float) {
        if (auto status = emit_expr(ctx, cond_id, 0); !status.ok())
            return status;
        emit_normalize_bool(ctx, type_of(ctx, cond_id));
        ctx.emitter.push_r32(Reg::eax);
        if (auto status = emit_expr(ctx, true_id, 0); !status.ok())
            return status;
        if (ctx.expr_all_valid) {
            emit_all_to_scalar(ctx, ValueType::Float);
        } else {
            emit_value_to_float(ctx, type_of(ctx, true_id));
        }
        ctx.emitter.push_r32(Reg::eax);
        if (auto status = emit_expr(ctx, false_id, 0); !status.ok())
            return status;
        if (ctx.expr_all_valid) {
            emit_all_to_scalar(ctx, ValueType::Float);
        } else {
            emit_value_to_float(ctx, type_of(ctx, false_id));
        }
        ctx.emitter.mov_r32_r32(Reg::ecx, Reg::eax);
        ctx.emitter.pop_r32(Reg::edx);
        ctx.emitter.pop_r32(Reg::eax);
        const LabelId pick_true = ctx.emitter.create_label();
        const LabelId done = ctx.emitter.create_label();
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::ne, pick_true);
        ctx.emitter.mov_r32_r32(Reg::eax, Reg::ecx);
        ctx.emitter.jmp_label(done);
        ctx.emitter.bind_label(pick_true);
        ctx.emitter.mov_r32_r32(Reg::eax, Reg::edx);
        ctx.emitter.bind_label(done);
        ctx.expr_owner = TextOwner::None;
        ctx.expr_bin_owner = BinOwner::None;
        ctx.expr_all_valid = false;
        ctx.expr_all_owned = false;
        return {};
    }
    // R13-1：纯具体 Long（无 ALL，ECL p6k：两分支 EDX:EAX 直选，不经
    // double）。
    if (result_type == ValueType::Long) {
        constexpr std::uint32_t kCondSlot = 0;
        constexpr std::uint32_t kTrueSlot = 4;
        constexpr std::uint32_t kFalseSlot = 12;
        constexpr std::uint32_t kFrame = 20;
        ctx.emitter.sub_r32_imm32(Reg::esp, kFrame);
        if (auto status = emit_expr(ctx, cond_id, 0); !status.ok())
            return status;
        emit_normalize_bool(ctx, type_of(ctx, cond_id));
        ctx.emitter.mov_mem_r32(mem(Reg::esp, kCondSlot), Reg::eax);
        const auto store_branch = [&](ast::ExprId id,
                                      std::uint32_t offset) -> common::Status {
            if (auto status = emit_expr(ctx, id, 0); !status.ok())
                return status;
            if (ctx.expr_all_valid) {
                emit_all_to_scalar(ctx, ValueType::Long);
            } else {
                emit_value_to_long(ctx, type_of(ctx, id));
            }
            ctx.emitter.mov_mem_r32(mem(Reg::esp, offset), Reg::eax);
            ctx.emitter.mov_mem_r32(mem(Reg::esp, offset + 4), Reg::edx);
            return {};
        };
        if (auto status = store_branch(true_id, kTrueSlot); !status.ok())
            return status;
        if (auto status = store_branch(false_id, kFalseSlot); !status.ok())
            return status;
        const LabelId pick_false = ctx.emitter.create_label();
        const LabelId done = ctx.emitter.create_label();
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, kCondSlot));
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, pick_false);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, kTrueSlot));
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, kTrueSlot + 4));
        ctx.emitter.jmp_label(done);
        ctx.emitter.bind_label(pick_false);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, kFalseSlot));
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, kFalseSlot + 4));
        ctx.emitter.bind_label(done);
        ctx.emitter.add_r32_imm32(Reg::esp, kFrame);
        ctx.expr_owner = TextOwner::None;
        ctx.expr_bin_owner = BinOwner::None;
        ctx.expr_all_valid = false;
        ctx.expr_all_owned = false;
        return {};
    }
    if (result_type == ValueType::Text || result_type == ValueType::Binary) {
        const bool text = result_type == ValueType::Text;
        // N5-1：至少一侧 ALL 的混合分支。ECL p1/p1c OBJ：各分支急切求值，
        // ALL 分支在选中点做目标类型 dt 检查（MReportError(5)）；选中值
        // 深拷贝，所有临时块（ALL 源 + 具体 owned 源）在结果产生后释放。
        if (true_all || false_all) {
            constexpr std::uint32_t kCondSlot = 0;
            constexpr std::uint32_t kTrueSlot = 4;
            constexpr std::uint32_t kFalseSlot = 8;
            constexpr std::uint32_t kTrueDtSlot = 12;
            constexpr std::uint32_t kFalseDtSlot = 16;
            constexpr std::uint32_t kResultSlot = 20;
            constexpr std::uint32_t kFrame = 24;
            ctx.emitter.sub_r32_imm32(Reg::esp, kFrame);
            if (auto status = emit_expr(ctx, cond_id, 0); !status.ok())
                return status;
            emit_normalize_bool(ctx, type_of(ctx, cond_id));
            ctx.emitter.mov_mem_r32(mem(Reg::esp, kCondSlot), Reg::eax);
            bool true_owned = false;
            bool false_owned = false;
            const auto store_branch =
                [&](ast::ExprId id, bool branch_all, std::uint32_t ptr_slot,
                    std::uint32_t dt_slot,
                    bool& owned_out) -> common::Status {
                if (auto status = emit_expr(ctx, id, 0); !status.ok())
                    return status;
                if (branch_all) {
                    // 先落 dt（ECL 每个 ALL 分支求值后立即落栈），**选中
                    // 后**才做目标类型检查（未选分支不得触发 MReportError）。
                    ctx.emitter.mov_mem_r32(mem(Reg::esp, dt_slot),
                                            Reg::ecx);
                    owned_out = ctx.expr_all_owned;
                } else {
                    owned_out = text ? ctx.expr_owner == TextOwner::Owned
                                     : ctx.expr_bin_owner == BinOwner::Owned;
                }
                ctx.emitter.mov_mem_r32(mem(Reg::esp, ptr_slot), Reg::eax);
                return {};
            };
            if (auto status = store_branch(true_id, true_all, kTrueSlot,
                                           kTrueDtSlot, true_owned);
                !status.ok()) {
                return status;
            }
            if (auto status = store_branch(false_id, false_all, kFalseSlot,
                                           kFalseDtSlot, false_owned);
                !status.ok()) {
                return status;
            }
            // 选中值深拷贝（ECL：选中 ALL 源必然拷贝；具体 owned 临时源
            // 拷贝后释放原块）。ALL 分支在选中路径做 dt 检查。
            const LabelId pick_false = ctx.emitter.create_label();
            const LabelId copy_value = ctx.emitter.create_label();
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, kCondSlot));
            ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
            ctx.emitter.jcc_label(Condition::e, pick_false);
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, kTrueSlot));
            if (true_all) {
                ctx.emitter.mov_r32_mem(Reg::ecx,
                                        mem(Reg::esp, kTrueDtSlot));
                if (text) {
                    emit_all_check_text(ctx);
                } else {
                    emit_all_check_bin(ctx);
                }
            }
            ctx.emitter.jmp_label(copy_value);
            ctx.emitter.bind_label(pick_false);
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, kFalseSlot));
            if (false_all) {
                ctx.emitter.mov_r32_mem(Reg::ecx,
                                        mem(Reg::esp, kFalseDtSlot));
                if (text) {
                    emit_all_check_text(ctx);
                } else {
                    emit_all_check_bin(ctx);
                }
            }
            ctx.emitter.bind_label(copy_value);
            if (text) {
                emit_text_deep_copy_eax(ctx);
            } else {
                emit_bin_deep_copy_eax(ctx);
            }
            ctx.emitter.mov_mem_r32(mem(Reg::esp, kResultSlot), Reg::eax);
            // 释放两侧临时块：ALL 源按运行期 dt，具体 owned 源直接释放。
            const auto release_branch =
                [&](bool branch_all, std::uint32_t ptr_slot,
                    std::uint32_t dt_slot, bool owned) {
                    // 只有 owned 临时块才释放：662 内联的借用/常量源
                    // （expr_all_owned=false）不能被 MFree。
                    if (branch_all && owned) {
                        ctx.emitter.mov_r32_mem(Reg::ecx,
                                                mem(Reg::esp, dt_slot));
                        ctx.emitter.mov_r32_mem(Reg::eax,
                                                mem(Reg::esp, ptr_slot));
                        emit_all_release_if_owned(ctx);
                    } else if (owned) {
                        ctx.emitter.mov_r32_mem(Reg::eax,
                                                mem(Reg::esp, ptr_slot));
                        if (text) {
                            emit_text_free_eax(ctx);
                        } else {
                            emit_bin_free_eax(ctx);
                        }
                    }
                };
            release_branch(true_all, kTrueSlot, kTrueDtSlot, true_owned);
            release_branch(false_all, kFalseSlot, kFalseDtSlot, false_owned);
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, kResultSlot));
            ctx.emitter.add_r32_imm32(Reg::esp, kFrame);
            if (text) {
                ctx.expr_owner = TextOwner::Owned;
                ctx.expr_bin_owner = BinOwner::None;
            } else {
                ctx.expr_owner = TextOwner::None;
                ctx.expr_bin_owner = BinOwner::Owned;
            }
            ctx.expr_all_valid = false;
            ctx.expr_all_owned = false;
            return {};
        }
        if (auto status = emit_expr(ctx, cond_id, 0); !status.ok())
            return status;
        emit_normalize_bool(ctx, type_of(ctx, cond_id));
        ctx.emitter.push_r32(Reg::eax);  // cond
        if (auto status = emit_expr(ctx, true_id, 0); !status.ok())
            return status;
        const TextOwner true_text = ctx.expr_owner;
        const BinOwner true_bin = ctx.expr_bin_owner;
        ctx.emitter.push_r32(Reg::eax);  // true
        if (auto status = emit_expr(ctx, false_id, 0); !status.ok())
            return status;
        const TextOwner false_text = ctx.expr_owner;
        const BinOwner false_bin = ctx.expr_bin_owner;
        ctx.emitter.mov_r32_r32(Reg::ecx, Reg::eax);  // false
        ctx.emitter.pop_r32(Reg::edx);                // true
        ctx.emitter.pop_r32(Reg::eax);                // cond

        const auto owned = [text](TextOwner to, BinOwner bo) {
            return text ? to == TextOwner::Owned : bo == BinOwner::Owned;
        };
        const auto borrowed = [text](TextOwner to, BinOwner bo) {
            return text ? to == TextOwner::Borrowed
                        : bo == BinOwner::Borrowed;
        };
        const bool true_owned = owned(true_text, true_bin);
        const bool false_owned = owned(false_text, false_bin);
        // 任一分支是借用变量时必须复制选中值：调用方无法在编译期知道
        // 运行期选中哪个分支，直接按 owned/const 标记会误释放借用串。
        const bool needs_copy =
            borrowed(true_text, true_bin) || borrowed(false_text, false_bin);

        const LabelId pick_false = ctx.emitter.create_label();
        const LabelId pick_true = ctx.emitter.create_label();
        const LabelId done = ctx.emitter.create_label();
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::ne, pick_true);
        ctx.emitter.jmp_label(pick_false);

        // 选中 false：ecx=选中值，edx=未选中 true 值。
        ctx.emitter.bind_label(pick_false);
        ctx.emitter.sub_r32_imm32(Reg::esp, 12);
        ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::ecx);
        ctx.emitter.mov_mem_r32(mem(Reg::esp, 4), Reg::edx);
        ctx.emitter.mov_mem_r32(mem(Reg::esp, 8), Reg::ecx);
        if (needs_copy) {
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            if (text) {
                emit_text_deep_copy_eax(ctx);
            } else {
                emit_bin_deep_copy_eax(ctx);
            }
            ctx.emitter.mov_mem_r32(mem(Reg::esp, 8), Reg::eax);
            if (false_owned) {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
                if (text) {
                    emit_text_free_eax(ctx);
                } else {
                    emit_bin_free_eax(ctx);
                }
            }
        }
        if (true_owned) {
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
            if (text) {
                emit_text_free_eax(ctx);
            } else {
                emit_bin_free_eax(ctx);
            }
        }
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 8));
        ctx.emitter.add_r32_imm32(Reg::esp, 12);
        ctx.emitter.jmp_label(done);

        // 选中 true：edx=选中值，ecx=未选中 false 值。
        ctx.emitter.bind_label(pick_true);
        ctx.emitter.sub_r32_imm32(Reg::esp, 12);
        ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::edx);
        ctx.emitter.mov_mem_r32(mem(Reg::esp, 4), Reg::ecx);
        ctx.emitter.mov_mem_r32(mem(Reg::esp, 8), Reg::edx);
        if (needs_copy) {
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            if (text) {
                emit_text_deep_copy_eax(ctx);
            } else {
                emit_bin_deep_copy_eax(ctx);
            }
            ctx.emitter.mov_mem_r32(mem(Reg::esp, 8), Reg::eax);
            if (true_owned) {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
                if (text) {
                    emit_text_free_eax(ctx);
                } else {
                    emit_bin_free_eax(ctx);
                }
            }
        }
        if (false_owned) {
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
            if (text) {
                emit_text_free_eax(ctx);
            } else {
                emit_bin_free_eax(ctx);
            }
        }
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 8));
        ctx.emitter.add_r32_imm32(Reg::esp, 12);
        ctx.emitter.jmp_label(done);
        ctx.emitter.bind_label(done);

        if (text) {
            ctx.expr_owner = needs_copy
                                 ? TextOwner::Owned
                                 : (true_text == TextOwner::Const &&
                                            false_text == TextOwner::Const
                                        ? TextOwner::Const
                                        : (true_owned || false_owned
                                               ? TextOwner::Owned
                                               : TextOwner::Borrowed));
            ctx.expr_bin_owner = BinOwner::None;
        } else {
            ctx.expr_bin_owner =
                needs_copy ? BinOwner::Owned
                           : (true_bin == BinOwner::Const &&
                                      false_bin == BinOwner::Const
                                  ? BinOwner::Const
                                  : (true_owned || false_owned
                                         ? BinOwner::Owned
                                         : BinOwner::Borrowed));
            ctx.expr_owner = TextOwner::None;
        }
        return {};
    }
    return common::Status::failure(
        "codegen: 选择 不支持该结果类型（结构/类分支未实现）");
}

// `多项选择(index, v1, …)` 发射：索引与全部分支急切求值后按 1 基索引
// 取槽。常量越界在 infer 阶段已报 10085；运行期越界返回零值（ECL 此处是
// 未定义路径，见 et/docs/exe-semantics.md §1.4）。
common::Status emit_choose_expr(Context& ctx, const ast::Expr& expr) {
    auto inferred = infer_select_choose(ctx, expr, 0, true);
    if (!inferred.ok()) return inferred.status();
    const ValueType result_type = inferred.value().type;
    const bool all_layout = inferred.value().all_layout;
    const std::uint32_t branch_count = expr.kids.count - 1;
    const auto child = [&ctx, &expr](std::uint32_t index) {
        return ctx.program.arena.expr_children[expr.kids.begin + index];
    };
    // B100 R3 Q4：常量索引静态折叠——只发射选中分支（ECL 实测
    // `多项选择(1, 10, "a", 20, "b")` 输出 10；未选中分支异构合法）。
    if (inferred.value().constant_selector) {
        return emit_expr(
            ctx, child(1 + inferred.value().selected_branch), 0);
    }
    const ast::ExprId index_id = child(0);
    std::vector<bool> branch_all(branch_count, false);
    for (std::uint32_t i = 0; i < branch_count; ++i) {
        branch_all[i] = expr_is_all_type(ctx, child(i + 1));
    }

    // 全 ALL：ECL p2b（与 p1d 同款）保留 12B {lo,hi,dt}，选中点按
    // dt∈{4,5} 深拷贝并释放全部临时块。
    if (all_layout) {
        const std::uint32_t branch_base = 4;
        const std::uint32_t result_slot = branch_base + 12 * branch_count;
        const std::uint32_t frame = result_slot + 12;
        ctx.emitter.sub_r32_imm32(Reg::esp, frame);
        if (auto status = emit_expr(ctx, index_id, 0); !status.ok())
            return status;
        emit_value_to_int(ctx, type_of(ctx, index_id));
        ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);  // index
        for (std::uint32_t i = 0; i < branch_count; ++i) {
            const std::uint32_t offset = branch_base + 12 * i;
            if (!branch_all[i]) {  // `空` 字面量
                ctx.emitter.mov_mem_imm32(mem(Reg::esp, offset), 0);
                ctx.emitter.mov_mem_imm32(mem(Reg::esp, offset + 4), 0);
                ctx.emitter.mov_mem_imm32(mem(Reg::esp, offset + 8), 0);
                continue;
            }
            if (auto status = emit_expr(ctx, child(i + 1), 0); !status.ok())
                return status;
            ctx.emitter.mov_mem_r32(mem(Reg::esp, offset), Reg::eax);
            ctx.emitter.mov_mem_r32(mem(Reg::esp, offset + 4), Reg::edx);
            ctx.emitter.mov_mem_r32(mem(Reg::esp, offset + 8), Reg::ecx);
        }
        const LabelId invalid = ctx.emitter.create_label();
        const LabelId have_value = ctx.emitter.create_label();
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
        ctx.emitter.cmp_r32_imm32(Reg::ecx, 1);
        ctx.emitter.jcc_label(Condition::l, invalid);
        ctx.emitter.cmp_r32_imm32(
            Reg::ecx, static_cast<std::int32_t>(branch_count));
        ctx.emitter.jcc_label(Condition::g, invalid);
        ctx.emitter.dec_r32(Reg::ecx);
        // eax = &branch[ecx] = esp + 4 + 12*ecx（lea 3*x 再 shl 2）。
        ctx.emitter.mov_r32_r32(Reg::eax, Reg::ecx);
        ctx.emitter.lea_r32_mem(Reg::eax, mem(Reg::eax, Reg::eax, 2, 0));
        ctx.emitter.shl_r32_imm8(Reg::eax, 2);
        ctx.emitter.lea_r32_mem(Reg::eax, mem(Reg::esp, Reg::eax, 1,
                                              branch_base));
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::eax, 8));
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::eax, 4));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::eax));
        ctx.emitter.jmp_label(have_value);
        ctx.emitter.bind_label(invalid);
        ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
        ctx.emitter.xor_r32_r32(Reg::ecx, Reg::ecx);
        ctx.emitter.bind_label(have_value);
        // 保存选中 dt 到 index 槽（index 已用完）。
        ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::ecx);
        const LabelId skip_copy = ctx.emitter.create_label();
        const LabelId do_copy = ctx.emitter.create_label();
        const LabelId copy_bin = ctx.emitter.create_label();
        const LabelId copied = ctx.emitter.create_label();
        ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtText);
        ctx.emitter.jcc_label(Condition::e, do_copy);
        ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtBin);
        ctx.emitter.jcc_label(Condition::e, do_copy);
        ctx.emitter.jmp_label(skip_copy);
        ctx.emitter.bind_label(do_copy);
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, skip_copy);
        ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtBin);
        ctx.emitter.jcc_label(Condition::e, copy_bin);
        emit_text_deep_copy_eax(ctx);
        ctx.emitter.jmp_label(copied);
        ctx.emitter.bind_label(copy_bin);
        emit_bin_deep_copy_eax(ctx);
        ctx.emitter.bind_label(copied);
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
        ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
        ctx.emitter.bind_label(skip_copy);
        ctx.emitter.mov_mem_r32(mem(Reg::esp, result_slot), Reg::eax);
        ctx.emitter.mov_mem_r32(mem(Reg::esp, result_slot + 4), Reg::edx);
        ctx.emitter.mov_mem_r32(mem(Reg::esp, result_slot + 8), Reg::ecx);
        // 释放全部分支临时块。
        for (std::uint32_t i = 0; i < branch_count; ++i) {
            const std::uint32_t offset = branch_base + 12 * i;
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, offset + 8));
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
            emit_all_release_if_owned(ctx);
        }
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, result_slot + 8));
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, result_slot + 4));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, result_slot));
        const LabelId have_result = ctx.emitter.create_label();
        const LabelId check_bin_empty = ctx.emitter.create_label();
        ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtText);
        ctx.emitter.jcc_label(Condition::ne, check_bin_empty);
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::ne, have_result);
        if (auto status = emit_empty_text_pointer(ctx); !status.ok()) {
            return status;
        }
        ctx.emitter.jmp_label(have_result);
        ctx.emitter.bind_label(check_bin_empty);
        ctx.emitter.cmp_r32_imm32(Reg::ecx, kDtBin);
        ctx.emitter.jcc_label(Condition::ne, have_result);
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::ne, have_result);
        if (auto status = emit_empty_bin_pointer(ctx); !status.ok()) {
            return status;
        }
        ctx.emitter.bind_label(have_result);
        ctx.emitter.add_r32_imm32(Reg::esp, frame);
        ctx.expr_owner = TextOwner::None;
        ctx.expr_bin_owner = BinOwner::None;
        ctx.expr_all_valid = true;
        ctx.expr_all_owned = true;
        return {};
    }

    const bool any_all = std::any_of(
        branch_all.begin(), branch_all.end(), [](bool all) { return all; });

    // R13-1：数值结果 + ALL 分支。分支急切求值落槽（ALL 存 12B，具体分支
    // 就地转换），选中后才按 dt 分派；随后释放**每个** owned ALL 分支临时
    // 块（ECL p11/p20：每个 ALL 分支独立检查/释放）。Bool 结果检查
    // ECX==0x80000002，Double 归一化到 st0。
    if ((result_type == ValueType::Int || result_type == ValueType::Bool ||
         result_type == ValueType::Double) &&
        any_all) {
        const bool double_result = result_type == ValueType::Double;
        const bool bool_result = result_type == ValueType::Bool;
        // R14-1：与 `选择` 同步——混合 Date 结果保持日期静态类型，选中 ALL
        // 时检查 ECX==3 并 8B 直取。
        const bool date_result =
            double_result && inferred.value().result_type_code == kDtDate;
        constexpr std::uint32_t kBranchBase = 4;
        constexpr std::uint32_t kStride = 12;
        const std::uint32_t result_slot =
            kBranchBase + kStride * branch_count;
        const std::uint32_t frame =
            result_slot + (double_result ? 8u : 4u);
        std::vector<bool> branch_owned(branch_count, false);
        ctx.emitter.sub_r32_imm32(Reg::esp, frame);
        if (auto status = emit_expr(ctx, index_id, 0); !status.ok())
            return status;
        emit_value_to_int(ctx, type_of(ctx, index_id));
        ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);  // index
        for (std::uint32_t i = 0; i < branch_count; ++i) {
            const std::uint32_t offset = kBranchBase + kStride * i;
            if (auto status = emit_expr(ctx, child(i + 1), 0); !status.ok())
                return status;
            if (branch_all[i]) {
                ctx.emitter.mov_mem_r32(mem(Reg::esp, offset), Reg::eax);
                ctx.emitter.mov_mem_r32(mem(Reg::esp, offset + 4), Reg::edx);
                ctx.emitter.mov_mem_r32(mem(Reg::esp, offset + 8), Reg::ecx);
                branch_owned[i] = ctx.expr_all_owned;
            } else if (double_result) {
                emit_value_to_double(ctx, type_of(ctx, child(i + 1)));
                ctx.emitter.fstp_mem64(mem(Reg::esp, offset));
            } else if (bool_result) {
                emit_normalize_bool(ctx, type_of(ctx, child(i + 1)));
                ctx.emitter.mov_mem_r32(mem(Reg::esp, offset), Reg::eax);
            } else {
                emit_value_to_int(ctx, type_of(ctx, child(i + 1)));
                ctx.emitter.mov_mem_r32(mem(Reg::esp, offset), Reg::eax);
            }
        }
        const LabelId invalid = ctx.emitter.create_label();
        const LabelId done = ctx.emitter.create_label();
        std::vector<LabelId> pick(branch_count);
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
        ctx.emitter.cmp_r32_imm32(Reg::ecx, 1);
        ctx.emitter.jcc_label(Condition::l, invalid);
        ctx.emitter.cmp_r32_imm32(
            Reg::ecx, static_cast<std::int32_t>(branch_count));
        ctx.emitter.jcc_label(Condition::g, invalid);
        for (std::uint32_t i = 0; i < branch_count; ++i) {
            pick[i] = ctx.emitter.create_label();
            ctx.emitter.cmp_r32_imm32(
                Reg::ecx, static_cast<std::int32_t>(i + 1));
            ctx.emitter.jcc_label(Condition::e, pick[i]);
        }
        ctx.emitter.jmp_label(invalid);
        for (std::uint32_t i = 0; i < branch_count; ++i) {
            const std::uint32_t offset = kBranchBase + kStride * i;
            ctx.emitter.bind_label(pick[i]);
            if (branch_all[i]) {
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, offset + 8));
                ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, offset + 4));
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                if (date_result) {
                    // ECL p13 同款：只检查 ECX==3，EDX:EAX 8B 直取。
                    emit_all_check_date(ctx);
                } else if (double_result) {
                    emit_all_to_scalar(ctx, ValueType::Double);
                } else if (bool_result) {
                    emit_all_check_bool(ctx);
                } else {
                    emit_all_to_scalar(ctx, ValueType::Int);
                }
            } else if (date_result) {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
                ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, offset + 4));
            } else if (double_result) {
                ctx.emitter.fld_mem64(mem(Reg::esp, offset));
            } else {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
            }
            if (date_result) {
                ctx.emitter.mov_mem_r32(mem(Reg::esp, result_slot), Reg::eax);
                ctx.emitter.mov_mem_r32(mem(Reg::esp, result_slot + 4),
                                        Reg::edx);
            } else if (double_result) {
                ctx.emitter.fstp_mem64(mem(Reg::esp, result_slot));
            } else {
                ctx.emitter.mov_mem_r32(mem(Reg::esp, result_slot), Reg::eax);
            }
            ctx.emitter.jmp_label(done);
        }
        ctx.emitter.bind_label(invalid);
        if (double_result) {
            ctx.emitter.fldz();
            ctx.emitter.fstp_mem64(mem(Reg::esp, result_slot));
        } else {
            ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
            ctx.emitter.mov_mem_r32(mem(Reg::esp, result_slot), Reg::eax);
        }
        ctx.emitter.bind_label(done);
        // 释放所有 owned ALL 分支临时块（含未选中分支）。
        for (std::uint32_t i = 0; i < branch_count; ++i) {
            if (!branch_all[i] || !branch_owned[i]) continue;
            const std::uint32_t offset = kBranchBase + kStride * i;
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, offset + 8));
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, offset));
            emit_all_release_if_owned(ctx);
        }
        if (double_result) {
            ctx.emitter.fld_mem64(mem(Reg::esp, result_slot));
        } else {
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, result_slot));
        }
        ctx.emitter.add_r32_imm32(Reg::esp, frame);
        ctx.expr_owner = TextOwner::None;
        ctx.expr_bin_owner = BinOwner::None;
        ctx.expr_all_valid = false;
        ctx.expr_all_owned = false;
        return {};
    }

    if (result_type == ValueType::Int || result_type == ValueType::Bool) {
        const std::uint32_t frame = 4 + 4 * branch_count;
        ctx.emitter.sub_r32_imm32(Reg::esp, frame);
        if (auto status = emit_expr(ctx, index_id, 0); !status.ok())
            return status;
        emit_value_to_int(ctx, type_of(ctx, index_id));
        ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);  // index
        for (std::uint32_t i = 0; i < branch_count; ++i) {
            if (auto status = emit_expr(ctx, child(i + 1), 0); !status.ok())
                return status;
            emit_value_to_int(ctx, type_of(ctx, child(i + 1)));
            ctx.emitter.mov_mem_r32(mem(Reg::esp, 4 + 4 * i), Reg::eax);
        }
        const LabelId invalid = ctx.emitter.create_label();
        const LabelId done = ctx.emitter.create_label();
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
        ctx.emitter.cmp_r32_imm32(Reg::ecx, 1);
        ctx.emitter.jcc_label(Condition::l, invalid);
        ctx.emitter.cmp_r32_imm32(
            Reg::ecx, static_cast<std::int32_t>(branch_count));
        ctx.emitter.jcc_label(Condition::g, invalid);
        ctx.emitter.dec_r32(Reg::ecx);
        ctx.emitter.mov_r32_mem(
            Reg::eax, mem(Reg::esp, Reg::ecx, 4, 4));
        ctx.emitter.jmp_label(done);
        ctx.emitter.bind_label(invalid);
        ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.bind_label(done);
        ctx.emitter.add_r32_imm32(Reg::esp, frame);
        ctx.expr_owner = TextOwner::None;
        ctx.expr_bin_owner = BinOwner::None;
        return {};
    }

    if (result_type == ValueType::Double) {
        const std::uint32_t frame = 4 + 8 * branch_count;
        ctx.emitter.sub_r32_imm32(Reg::esp, frame);
        if (auto status = emit_expr(ctx, index_id, 0); !status.ok())
            return status;
        emit_value_to_int(ctx, type_of(ctx, index_id));
        ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);
        for (std::uint32_t i = 0; i < branch_count; ++i) {
            if (auto status = emit_expr(ctx, child(i + 1), 0); !status.ok())
                return status;
            if (ctx.expr_all_valid) {
                emit_all_to_scalar(ctx, ValueType::Double);
            } else {
                emit_value_to_double(ctx, type_of(ctx, child(i + 1)));
            }
            ctx.emitter.fstp_mem64(mem(Reg::esp, 4 + 8 * i));
        }
        const LabelId invalid = ctx.emitter.create_label();
        const LabelId done = ctx.emitter.create_label();
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
        ctx.emitter.cmp_r32_imm32(Reg::ecx, 1);
        ctx.emitter.jcc_label(Condition::l, invalid);
        ctx.emitter.cmp_r32_imm32(
            Reg::ecx, static_cast<std::int32_t>(branch_count));
        ctx.emitter.jcc_label(Condition::g, invalid);
        ctx.emitter.dec_r32(Reg::ecx);
        ctx.emitter.fld_mem64(mem(Reg::esp, Reg::ecx, 8, 4));
        ctx.emitter.jmp_label(done);
        ctx.emitter.bind_label(invalid);
        ctx.emitter.fldz();
        ctx.emitter.bind_label(done);
        ctx.emitter.add_r32_imm32(Reg::esp, frame);
        ctx.expr_owner = TextOwner::None;
        ctx.expr_bin_owner = BinOwner::None;
        ctx.expr_all_valid = false;
        ctx.expr_all_owned = false;
        return {};
    }

    // R13-1：纯具体 Float 结果（ECL p6j 同规则；4B 位直接选择）。
    if (result_type == ValueType::Float) {
        const std::uint32_t frame = 4 + 4 * branch_count;
        ctx.emitter.sub_r32_imm32(Reg::esp, frame);
        if (auto status = emit_expr(ctx, index_id, 0); !status.ok())
            return status;
        emit_value_to_int(ctx, type_of(ctx, index_id));
        ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);
        for (std::uint32_t i = 0; i < branch_count; ++i) {
            if (auto status = emit_expr(ctx, child(i + 1), 0); !status.ok())
                return status;
            if (ctx.expr_all_valid) {
                emit_all_to_scalar(ctx, ValueType::Float);
            } else {
                emit_value_to_float(ctx, type_of(ctx, child(i + 1)));
            }
            ctx.emitter.mov_mem_r32(mem(Reg::esp, 4 + 4 * i), Reg::eax);
        }
        const LabelId invalid = ctx.emitter.create_label();
        const LabelId done = ctx.emitter.create_label();
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
        ctx.emitter.cmp_r32_imm32(Reg::ecx, 1);
        ctx.emitter.jcc_label(Condition::l, invalid);
        ctx.emitter.cmp_r32_imm32(
            Reg::ecx, static_cast<std::int32_t>(branch_count));
        ctx.emitter.jcc_label(Condition::g, invalid);
        ctx.emitter.dec_r32(Reg::ecx);
        ctx.emitter.mov_r32_mem(
            Reg::eax, mem(Reg::esp, Reg::ecx, 4, 4));
        ctx.emitter.jmp_label(done);
        ctx.emitter.bind_label(invalid);
        ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.bind_label(done);
        ctx.emitter.add_r32_imm32(Reg::esp, frame);
        ctx.expr_owner = TextOwner::None;
        ctx.expr_bin_owner = BinOwner::None;
        ctx.expr_all_valid = false;
        ctx.expr_all_owned = false;
        return {};
    }

    // R13-1：纯具体 Long 结果（ECL p6k 同规则；EDX:EAX 直接选择）。
    if (result_type == ValueType::Long) {
        const std::uint32_t frame = 4 + 8 * branch_count;
        ctx.emitter.sub_r32_imm32(Reg::esp, frame);
        if (auto status = emit_expr(ctx, index_id, 0); !status.ok())
            return status;
        emit_value_to_int(ctx, type_of(ctx, index_id));
        ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);
        for (std::uint32_t i = 0; i < branch_count; ++i) {
            if (auto status = emit_expr(ctx, child(i + 1), 0); !status.ok())
                return status;
            if (ctx.expr_all_valid) {
                emit_all_to_scalar(ctx, ValueType::Long);
            } else {
                emit_value_to_long(ctx, type_of(ctx, child(i + 1)));
            }
            ctx.emitter.mov_mem_r32(mem(Reg::esp, 4 + 8 * i), Reg::eax);
            ctx.emitter.mov_mem_r32(mem(Reg::esp, 8 + 8 * i), Reg::edx);
        }
        const LabelId invalid = ctx.emitter.create_label();
        const LabelId done = ctx.emitter.create_label();
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
        ctx.emitter.cmp_r32_imm32(Reg::ecx, 1);
        ctx.emitter.jcc_label(Condition::l, invalid);
        ctx.emitter.cmp_r32_imm32(
            Reg::ecx, static_cast<std::int32_t>(branch_count));
        ctx.emitter.jcc_label(Condition::g, invalid);
        ctx.emitter.dec_r32(Reg::ecx);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, Reg::ecx, 8, 4));
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, Reg::ecx, 8, 8));
        ctx.emitter.jmp_label(done);
        ctx.emitter.bind_label(invalid);
        ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
        ctx.emitter.bind_label(done);
        ctx.emitter.add_r32_imm32(Reg::esp, frame);
        ctx.expr_owner = TextOwner::None;
        ctx.expr_bin_owner = BinOwner::None;
        ctx.expr_all_valid = false;
        ctx.expr_all_owned = false;
        return {};
    }

    if (result_type != ValueType::Text && result_type != ValueType::Binary) {
        return common::Status::failure(
            "codegen: 多项选择 的分支类型未实现: " +
            std::string(ast::expr_kind_name(ast::ExprKind::CallExpr)));
    }
    const bool text = result_type == ValueType::Text;
    // 混合 ALL 分支：逐分支做目标类型 dt 检查/深拷贝（ECL p2 OBJ：每个
    // ALL 分支独立 `cmp ecx,0x80000004`，选中后深拷贝并释放临时块）。
    if (std::any_of(branch_all.begin(), branch_all.end(),
                    [](bool all) { return all; })) {
        const std::uint32_t ptr_base = 4;
        const std::uint32_t dt_base = ptr_base + 4 * branch_count;
        const std::uint32_t result_slot = dt_base + 4 * branch_count;
        const std::uint32_t frame = result_slot + 4;
        ctx.emitter.sub_r32_imm32(Reg::esp, frame);
        if (auto status = emit_expr(ctx, index_id, 0); !status.ok())
            return status;
        emit_value_to_int(ctx, type_of(ctx, index_id));
        ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);
        std::vector<bool> owned(branch_count, false);
        for (std::uint32_t i = 0; i < branch_count; ++i) {
            if (auto status = emit_expr(ctx, child(i + 1), 0); !status.ok())
                return status;
            if (branch_all[i]) {
                ctx.emitter.mov_mem_r32(
                    mem(Reg::esp, dt_base + 4 * i), Reg::ecx);
                owned[i] = ctx.expr_all_owned;
            } else {
                owned[i] = text ? ctx.expr_owner == TextOwner::Owned
                                : ctx.expr_bin_owner == BinOwner::Owned;
            }
            ctx.emitter.mov_mem_r32(mem(Reg::esp, ptr_base + 4 * i),
                                    Reg::eax);
        }
        // 选中分支：ECL p2 OBJ 是跳转表，每个 ALL 目的地址做自己的
        // `cmp ecx,0x80000004`；这里用比较链实现同样的“选中才检查”。
        const LabelId invalid = ctx.emitter.create_label();
        const LabelId do_copy = ctx.emitter.create_label();
        std::vector<LabelId> pick(branch_count);
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
        ctx.emitter.cmp_r32_imm32(Reg::ecx, 1);
        ctx.emitter.jcc_label(Condition::l, invalid);
        ctx.emitter.cmp_r32_imm32(
            Reg::ecx, static_cast<std::int32_t>(branch_count));
        ctx.emitter.jcc_label(Condition::g, invalid);
        for (std::uint32_t i = 0; i < branch_count; ++i) {
            pick[i] = ctx.emitter.create_label();
            ctx.emitter.cmp_r32_imm32(
                Reg::ecx, static_cast<std::int32_t>(i + 1));
            ctx.emitter.jcc_label(Condition::e, pick[i]);
        }
        ctx.emitter.jmp_label(invalid);
        for (std::uint32_t i = 0; i < branch_count; ++i) {
            ctx.emitter.bind_label(pick[i]);
            ctx.emitter.mov_r32_mem(Reg::eax,
                                    mem(Reg::esp, ptr_base + 4 * i));
            if (branch_all[i]) {
                ctx.emitter.mov_r32_mem(
                    Reg::ecx, mem(Reg::esp, dt_base + 4 * i));
                if (text) {
                    emit_all_check_text(ctx);
                } else {
                    emit_all_check_bin(ctx);
                }
            }
            ctx.emitter.jmp_label(do_copy);
        }
        ctx.emitter.bind_label(invalid);
        ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.bind_label(do_copy);
        if (text) {
            emit_text_deep_copy_eax(ctx);
        } else {
            emit_bin_deep_copy_eax(ctx);
        }
        ctx.emitter.mov_mem_r32(mem(Reg::esp, result_slot), Reg::eax);
        for (std::uint32_t i = 0; i < branch_count; ++i) {
            if (branch_all[i] && owned[i]) {
                ctx.emitter.mov_r32_mem(Reg::ecx,
                                        mem(Reg::esp, dt_base + 4 * i));
                ctx.emitter.mov_r32_mem(Reg::eax,
                                        mem(Reg::esp, ptr_base + 4 * i));
                emit_all_release_if_owned(ctx);
            } else if (owned[i]) {
                ctx.emitter.mov_r32_mem(Reg::eax,
                                        mem(Reg::esp, ptr_base + 4 * i));
                if (text) {
                    emit_text_free_eax(ctx);
                } else {
                    emit_bin_free_eax(ctx);
                }
            }
        }
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, result_slot));
        ctx.emitter.add_r32_imm32(Reg::esp, frame);
        ctx.expr_owner = text ? TextOwner::Owned : TextOwner::None;
        ctx.expr_bin_owner = text ? BinOwner::None : BinOwner::Owned;
        ctx.expr_all_valid = false;
        ctx.expr_all_owned = false;
        return {};
    }
    const std::uint32_t frame = 4 + 4 * branch_count;
    ctx.emitter.sub_r32_imm32(Reg::esp, frame);
    if (auto status = emit_expr(ctx, index_id, 0); !status.ok())
        return status;
    emit_value_to_int(ctx, type_of(ctx, index_id));
    ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);
    std::vector<bool> owned(branch_count, false);
    for (std::uint32_t i = 0; i < branch_count; ++i) {
        if (auto status = emit_expr(ctx, child(i + 1), 0); !status.ok())
            return status;
        owned[i] = text ? ctx.expr_owner == TextOwner::Owned
                        : ctx.expr_bin_owner == BinOwner::Owned;
        ctx.emitter.mov_mem_r32(mem(Reg::esp, 4 + 4 * i), Reg::eax);
    }
    // 选中值深拷贝（借用/常量 → 拥有；拥有值拷贝后旧块由下面统一释放）。
    const LabelId invalid = ctx.emitter.create_label();
    const LabelId selected = ctx.emitter.create_label();
    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
    ctx.emitter.cmp_r32_imm32(Reg::ecx, 1);
    ctx.emitter.jcc_label(Condition::l, invalid);
    ctx.emitter.cmp_r32_imm32(
        Reg::ecx, static_cast<std::int32_t>(branch_count));
    ctx.emitter.jcc_label(Condition::g, invalid);
    ctx.emitter.dec_r32(Reg::ecx);
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, Reg::ecx, 4, 4));
    if (text) {
        emit_text_deep_copy_eax(ctx);
    } else {
        emit_bin_deep_copy_eax(ctx);
    }
    ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);  // 复用 index 槽
    ctx.emitter.jmp_label(selected);
    ctx.emitter.bind_label(invalid);
    ctx.emitter.mov_mem_imm32(mem(Reg::esp), 0);
    ctx.emitter.bind_label(selected);
    for (std::uint32_t i = 0; i < branch_count; ++i) {
        if (!owned[i]) continue;
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4 + 4 * i));
        if (text) {
            emit_text_free_eax(ctx);
        } else {
            emit_bin_free_eax(ctx);
        }
    }
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
    ctx.emitter.add_r32_imm32(Reg::esp, frame);
    ctx.expr_owner = text ? TextOwner::Owned : TextOwner::None;
    ctx.expr_bin_owner = text ? BinOwner::None : BinOwner::Owned;
    return {};
}

// `交换变量(a, b)`（krnln 命令 669，reserved 50，fn==NULL，语句命令）。
// ECL 语义（et/docs/exe-semantics.md §5，实测）：只交换值/指针，不触发
// `_销毁`/`_初始化`；要求两侧类型完全一致；支持变量、数组元素、结构成员
// （4/8 字节槽）。ECL 对窄数组元素按 4 字节交换会越界破坏相邻元素（UB），
// 这里按声明宽度交换（ete 同样选择不复刻 UB）。
common::Status emit_expr(Context& ctx, ast::ExprId id, std::uint32_t depth) {
    const TextOwner outer = ctx.expr_owner;
    const BinOwner outer_bin = ctx.expr_bin_owner;
    const StructOwner outer_struct = ctx.expr_struct_owner;
    const ClassOwner outer_class = ctx.expr_class_owner;
    const bool outer_variant = ctx.expr_variant_owned;
    const ObjectOwner outer_object = ctx.expr_object_owner;
    const bool outer_all_valid = ctx.expr_all_valid;
    const bool outer_all_owned = ctx.expr_all_owned;
    const std::size_t temp_roots_before = ctx.temp_struct_roots.size();
    ctx.expr_owner = TextOwner::None;
    ctx.expr_bin_owner = BinOwner::None;
    ctx.expr_struct_owner = StructOwner::None;
    ctx.expr_class_owner = ClassOwner::None;
    ctx.expr_variant_owned = false;
    ctx.expr_object_owner = ObjectOwner::None;
    // C9-5：ALL 结果标记只描述“本次 emit_expr 产出的值”，生产者重新置位。
    ctx.expr_all_valid = false;
    ctx.expr_all_owned = false;
    ++ctx.temp_root_cleanup_depth;
    auto status = emit_expr_node(ctx, id, depth);
    --ctx.temp_root_cleanup_depth;
    if (!status.ok()) {
        ctx.expr_owner = outer;
        ctx.expr_bin_owner = outer_bin;
        ctx.expr_struct_owner = outer_struct;
        ctx.expr_class_owner = outer_class;
        ctx.expr_variant_owned = outer_variant;
        ctx.expr_object_owner = outer_object;
        ctx.expr_all_valid = outer_all_valid;
        ctx.expr_all_owned = outer_all_owned;
        return status;
    }
    if (ctx.expr_owner == TextOwner::None &&
        type_of(ctx, id) == ValueType::Text) {
        ctx.expr_owner = default_text_owner(ctx, id);
    }
    if (ctx.expr_bin_owner == BinOwner::None &&
        type_of(ctx, id) == ValueType::Binary) {
        ctx.expr_bin_owner = default_bin_owner(ctx, id);
    }
    // 本批（§1）：对象表达式默认是借用（变量/成员/数组元素/参数）；
    // 库返回已在 emit_library_call 显式置 Owned。
    if (ctx.expr_object_owner == ObjectOwner::None &&
        type_of(ctx, id) == ValueType::Object) {
        ctx.expr_object_owner = ObjectOwner::Borrowed;
    }
    // 批 3c：本表达式创建了 `f().成员` 的临时结构根。结果若引用根内部
    // 存储（文本/字节集/嵌套结构/类），先复制成独立值再释放根。
    if (ctx.temp_struct_roots.size() > temp_roots_before) {
        const std::size_t roots_count =
            ctx.temp_struct_roots.size() - temp_roots_before;
        // extra_slots 个 4B 槽位于根之上保存结果；释放根后一次性丢弃
        // “根 + 结果槽”（结果已取回寄存器/x87）。
        const auto drop_slots = [&ctx, roots_count](std::uint32_t extra_slots) {
            ctx.emitter.add_r32_imm32(
                Reg::esp,
                static_cast<std::uint32_t>((extra_slots + roots_count) * 4));
        };
        const ValueType type = type_of(ctx, id);
        if (type == ValueType::Text) {
            if (ctx.expr_owner != TextOwner::Owned) {
                emit_text_deep_copy_eax(ctx);
                ctx.expr_owner = TextOwner::Owned;
            }
            ctx.emitter.push_r32(Reg::eax);
            if (auto released = emit_release_temp_struct_roots(
                    ctx, temp_roots_before, 1);
                !released.ok()) {
                return released;
            }
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            drop_slots(1);
        } else if (type == ValueType::Binary) {
            if (ctx.expr_bin_owner != BinOwner::Owned) {
                emit_bin_deep_copy_eax(ctx);
                ctx.expr_bin_owner = BinOwner::Owned;
            }
            ctx.emitter.push_r32(Reg::eax);
            if (auto released = emit_release_temp_struct_roots(
                    ctx, temp_roots_before, 1);
                !released.ok()) {
                return released;
            }
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            drop_slots(1);
        } else if (type == ValueType::Struct) {
            auto code = expression_type_code(ctx, id, 0);
            const StructLayout* layout =
                code.ok() ? ctx.data_layout.find_struct(code.value())
                          : nullptr;
            if (layout == nullptr) {
                return common::Status::failure(
                    "codegen: 结构返回值成员的结构布局缺失");
            }
            if (auto cloned =
                    emit_clone_struct_element_eax(ctx, *layout);
                !cloned.ok()) {
                return cloned;
            }
            ctx.expr_struct_owner = StructOwner::Owned;
            ctx.emitter.push_r32(Reg::eax);
            if (auto released = emit_release_temp_struct_roots(
                    ctx, temp_roots_before, 1);
                !released.ok()) {
                return released;
            }
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            drop_slots(1);
        } else if (type == ValueType::Double ||
                   type == ValueType::Float) {
            ctx.emitter.sub_r32_imm32(Reg::esp, 8);
            ctx.emitter.fstp_mem64(mem(Reg::esp));
            if (auto released = emit_release_temp_struct_roots(
                    ctx, temp_roots_before, 2);
                !released.ok()) {
                return released;
            }
            ctx.emitter.fld_mem64(mem(Reg::esp));
            drop_slots(2);
        } else {
            // 类对象成员：克隆对象块（整块复制 + 拥有型字段深拷贝）后再
            // 释放临时结构根；其余标量直接取回。
            auto code = expression_type_code(ctx, id, 0);
            const ClassLayout* class_layout =
                code.ok() ? ctx.data_layout.find_class(code.value()) : nullptr;
            if (class_layout != nullptr) {
                if (auto cloned =
                        emit_clone_class_element_eax(ctx, *class_layout);
                    !cloned.ok()) {
                    return cloned;
                }
                ctx.expr_class_owner = ClassOwner::Owned;
            }
            ctx.emitter.push_r32(Reg::eax);
            if (auto released = emit_release_temp_struct_roots(
                    ctx, temp_roots_before, 1);
                !released.ok()) {
                return released;
            }
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            drop_slots(1);
        }
    }
    return {};
}

// ---------- W19：控制流 ----------

}  // namespace detail

std::string missing_const_reference_error(const ast::Program& program,
                                          const ast::Ref* ref) {
    if (ref == nullptr) return "codegen: constant reference not found";
    const std::string name(ast::string_at(program, ref->name));
    if (ref->symbol_named != 0 && !name.empty()) {
        // 名字来自 `.e` 0x500 符号名段：旧导入常量 TAG，当前常量表中
        // 该名字不唯一（跨模块同名）或不存在，无法确定性迁移。
        return "模块预编译体引用了常量表之外的旧常量 TAG " +
               detail::tag_hex(ref->tag) + "（0x500 名 " + name +
               "；当前常量表无唯一同名常量，可能跨模块同名或已删除，"
               "值不可恢复）";
    }
    return "codegen: constant reference not found (TAG " +
           detail::tag_hex(ref->tag) +
           "，常量声明表/模块常量表之外，值不可恢复)";
}

}  // namespace ecxx::codegen
