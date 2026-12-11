// ecxx — test_codegen_runtime.cpp C39-2/B27/R13-R14/B26/C34 运行期
// 批 51：自 src/cli/tests/test_codegen.cpp 纯移动拆分；测试名/注册顺序/full_only 不变。
#include "cli/tests/test_internal.h"

namespace ecxx::cli {
namespace detail {

// ---------- C39-2：普通 COFF 文本形参统一槽地址 ABI ----------


// 单文本形参目标 + 单调用方（COFF，默认 temp spill）。with_local 时调用方
// 声明文本局部 t（用于左值实参）；make_arg 构造实参表达式。
namespace {
template <typename MakeArg>
common::Result<codegen::GeneratedMethod> r39_generate_coff_text_call(
    std::uint32_t param_flags, bool with_local, bool have_arg,
    MakeArg make_arg) {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kParam = 0x255F1A01u;
    constexpr std::uint32_t kLocal = 0x025F1A01u;
    constexpr std::uint32_t kOwner = 0x095F1A01u;
    constexpr std::uint32_t kTarget = 0x045F1A01u;
    constexpr std::uint32_t kCaller = 0x045F1A02u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w50_param(builder, kParam, kText, "s", param_flags));
    if (with_local) {
        program.vars.push_back(w17_var_decl(builder, kLocal, kText, "t"));
    }
    ast::Assembly assembly;
    assembly.name = builder.intern("R39CoffText");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("改文本");
    target.tag = kTarget;
    target.owner = kOwner;
    target.params = ast::Range{0, 1};
    target.ret_type = kInt;
    target.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCaller;
    caller.owner = kOwner;
    if (with_local) caller.locals = ast::Range{1, 1};
    std::vector<ast::ExprId> args;
    if (have_arg) args.push_back(make_arg(builder));
    caller.body = w17_block(
        builder, {w50_user_call_stmt(builder, kTarget, 0, args)});
    program.methods.push_back(target);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    return codegen::generate_method_ex(program, program.methods[1],
                                       layout.value(), options);
}
}  // namespace

namespace {
bool r39_code_has(const codegen::GeneratedMethod& code,
                  const std::vector<std::uint8_t>& marker) {
    return std::search(code.code.begin(), code.code.end(), marker.begin(),
                       marker.end()) != code.code.end();
}
}  // namespace


// C39-2：COFF 左值文本实参直接压变量槽地址，不建 4B 临时槽。
Status test_r39_coff_text_param_lvalue_slot() {
    constexpr std::uint32_t kLocal = 0x025F1A01u;
    auto generated = r39_generate_coff_text_call(
        0u, true, true,
        [](ast::AstBuilder& builder) { return w17_variable(builder, kLocal); });
    if (!generated.ok()) {
        return fail("r39_coff_text_param_lvalue_slot: " +
                    generated.status().message());
    }
    if (r39_code_has(generated.value(), {0x8D, 0x0C, 0x24})) {
        return fail(
            "r39_coff_text_param_lvalue_slot: 左值仍建 4B 文本临时槽");
    }
    if (!r39_code_has(generated.value(), {0x8D, 0x45}) &&
        !r39_code_has(generated.value(), {0x8D, 0x85})) {
        return fail(
            "r39_coff_text_param_lvalue_slot: 未压变量槽地址");
    }
    return {};
}

// C39-2：COFF 字面量文本实参物化 4B 临时槽；调用后读“槽当前值”释放，
// 且调用方按声明帧 + T 区一起清栈。
Status test_r39_coff_text_param_temp_slot_free() {
    auto generated = r39_generate_coff_text_call(
        0u, false, true, [](ast::AstBuilder& builder) {
            return w25_text_literal(builder, "LITERAL");
        });
    if (!generated.ok()) {
        return fail("r39_coff_text_param_temp_slot_free: " +
                    generated.status().message());
    }
    // 唯一形参的 T 槽在 [esp+0]：lea ecx,[esp]; mov [ecx],eax; push ecx。
    if (!r39_code_has(generated.value(),
                      {0x8D, 0x0C, 0x24, 0x89, 0x01, 0x51})) {
        return fail(
            "r39_coff_text_param_temp_slot_free: 字面量未物化 4B 临时槽");
    }
    // 清理：读形参槽（[esp+0] 的槽地址）→ 解引用 → emit_text_free_eax。
    if (!r39_code_has(generated.value(),
                      {0x8B, 0x04, 0x24, 0x8B, 0x00, 0x50})) {
        return fail(
            "r39_coff_text_param_temp_slot_free: 调用后未释放槽当前值");
    }
    if (w25_count_fixups(generated.value(), "_krnl_MFree") != 1) {
        return fail(
            "r39_coff_text_param_temp_slot_free: 释放点数量不为 1");
    }
    // 声明帧 4B + T 区 4B 一起清理。
    if (!r39_code_has(generated.value(), {0x83, 0xC4, 0x08})) {
        return fail(
            "r39_coff_text_param_temp_slot_free: 调用帧清理字节不是 8");
    }
    return {};
}

// C39-2：省略的可空文本形参必须物化“内容为 0 的 4B 槽”并压槽地址
//（不能 push 0 当槽地址），且调用后仍按槽当前值清理。
Status test_r39_coff_text_param_optional_omitted() {
    auto generated = r39_generate_coff_text_call(
        4u, false, false,
        [](ast::AstBuilder& builder) { return w17_int_literal(builder, 0); });
    if (!generated.ok()) {
        return fail("r39_coff_text_param_optional_omitted: " +
                    generated.status().message());
    }
    // 可空标志 4B 已先压，T 槽位于 [esp+4]。
    if (!r39_code_has(generated.value(),
                      {0x8D, 0x4C, 0x24, 0x04, 0x89, 0x01, 0x51})) {
        return fail(
            "r39_coff_text_param_optional_omitted: 省略文本未物化零值 4B"
            " 槽并压槽地址");
    }
    if (w25_count_fixups(generated.value(), "_krnl_MFree") != 1) {
        return fail(
            "r39_coff_text_param_optional_omitted: 省略槽未登记调用后清理");
    }
    return {};
}

// C39-2：DLL 文本参数规则完全不变——压 char* 指针值，不建文本槽。
Status test_r39_dll_text_param_pointer_value() {
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kLocal = 0x025F1B01u;
    constexpr std::uint32_t kParam = 0x255F1B01u;
    constexpr std::uint32_t kOwner = 0x095F1B01u;
    constexpr std::uint32_t kMethod = 0x045F1B01u;
    constexpr std::uint32_t kDll = 0x0A5F1B01u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kLocal, kText, "t"));
    program.vars.push_back(w50_param(builder, kParam, kText, "s", 0u));
    ast::DllDecl dll;
    dll.tag = kDll;
    dll.name = builder.intern("probe_arg");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("probe_arg");
    dll.ret_type = 0x80000301u;
    dll.params = ast::Range{1, 1};
    program.dlls.push_back(dll);
    ast::Assembly assembly;
    assembly.name = builder.intern("R39DllText");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method method;
    method.name = builder.intern("测试");
    method.tag = kMethod;
    method.owner = kOwner;
    method.locals = ast::Range{0, 1};
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    {
        ast::Ref ref;
        ref.kind = ast::RefKind::Dll;
        ref.tag = kDll;
        ref.name = builder.intern("probe_arg");
        ref.bound = 1;
        call.ref = builder.add_ref(ref);
        call.kids = builder.add_expr_children(
            std::vector<ast::ExprId>{w17_variable(builder, kLocal)});
    }
    method.body = w17_block(builder, {builder.add_stmt(call)});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dll_calls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dll_calls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("r39_dll_text_param_pointer_value: " +
                    generated.status().message());
    }
    if (generated.value().dll_calls != 1) {
        return fail("r39_dll_text_param_pointer_value: DLL 调用点计数不正确");
    }
    // DLL 路径不得出现文本槽构造/清理（lea ecx,[esp] + 释放序列）。
    if (r39_code_has(generated.value(), {0x8D, 0x0C, 0x24, 0x89, 0x01})) {
        return fail(
            "r39_dll_text_param_pointer_value: DLL 文本实参被误建 4B 槽");
    }
    return {};
}

// C28-1：`复制易包常量(返回类())` 语句丢弃 → owned 类块必须按 ECL 语义
// 清理（运行期 `_销毁` 链 + 拥有型字段 + MFree），不是静默泄漏。
Status test_c28_clone_const_class_statement_release() {
    const auto generated = n5b_generate_class_662(false, 1);
    if (!generated.ok()) return generated.status();
    const auto& code = generated.value();
    if (!w25_has_fixup(code, "w50_m0")) {
        return fail("c28_clone_const_class_statement_release: 缺少 造类 调用");
    }
    if (!w25_has_fixup(code, "w50_m1")) {
        return fail("c28_clone_const_class_statement_release: 未调用 `_销毁`");
    }
    if (!w25_has_fixup(code, "_krnl_MFree")) {
        return fail(
            "c28_clone_const_class_statement_release: owned 类块未 MFree");
    }
    if (w25_has_fixup(code, "_krnl_MMalloc")) {
        return fail(
            "c28_clone_const_class_statement_release: 语句位置不应克隆");
    }
    if (n5b_has_clone_symbol(code)) {
        return fail(
            "c28_clone_const_class_statement_release: 不应调用 CloneConstData");
    }
    return {};
}

// C28-1 负例：借用类变量经 662 直通语句丢弃时不得释放调用方对象。
// 与“同方法、无该语句”的基线比较 MFree/_销毁/MMalloc 引用数必须相同。
Status test_c28_clone_const_class_statement_borrow() {
    const auto with = n5b_generate_class_662(true, 1);
    if (!with.ok()) return with.status();
    const auto baseline = n5b_generate_class_662(true, 0);
    if (!baseline.ok()) return baseline.status();
    const codegen::GeneratedMethod& a = with.value();
    const codegen::GeneratedMethod& b = baseline.value();
    if (w25_has_fixup(a, "w50_m0")) {
        return fail(
            "c28_clone_const_class_statement_borrow: 借用直通不应调用 造类");
    }
    if (w25_count_fixups(a, "_krnl_MFree") !=
            w25_count_fixups(b, "_krnl_MFree") ||
        w25_count_fixups(a, "w50_m1") != w25_count_fixups(b, "w50_m1") ||
        w25_count_fixups(a, "_krnl_MMalloc") !=
            w25_count_fixups(b, "_krnl_MMalloc")) {
        return fail(
            "c28_clone_const_class_statement_borrow: 借用块被释放/克隆"
            "（MFree=" +
            std::to_string(w25_count_fixups(a, "_krnl_MFree") -
                           w25_count_fixups(b, "_krnl_MFree")) +
            " dtor=" +
            std::to_string(w25_count_fixups(a, "w50_m1") -
                           w25_count_fixups(b, "w50_m1")) +
            " alloc=" +
            std::to_string(w25_count_fixups(a, "_krnl_MMalloc") -
                           w25_count_fixups(b, "_krnl_MMalloc")) +
            "）");
    }
    return {};
}

// B26：日期字面量经 662 → dt=0x80000003，值仍是 8B OLE double；
// 普通 exe 直通（无深拷贝/释放），不产生 CloneConstData 调用。
Status test_n5b_clone_const_date_literal_dt() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const ast::ExprId call = w50e_call_expr(
        builder, ast::RefKind::Core, 662u,
        {n5b_date_literal(builder, 43832.127835648149)});
    program.methods.push_back(c95_all_callee(builder, kC95Callee, call));
    auto generated = c95_generate(program, 0, {});
    if (!generated.ok()) return generated.status();
    const auto& code = generated.value();
    if (!n5b_has_reg_imm32(code, 0xB9, kN5bDate)) {
        return fail("n5b_clone_const_date_literal_dt: 未写 ECX=0x80000003");
    }
    if (n5b_has_reg_imm32(code, 0xB9, kC95Double) ||
        n5b_has_reg_imm32(code, 0xB9, kC95Int)) {
        return fail(
            "n5b_clone_const_date_literal_dt: 日期 dt 被归一成 Double/Int");
    }
    if (n5b_has_clone_symbol(code)) {
        return fail(
            "n5b_clone_const_date_literal_dt: 不应调用 CloneConstData");
    }
    if (w25_has_fixup(code, "_krnl_MMalloc") ||
        w25_has_fixup(code, "_krnl_MFree")) {
        return fail("n5b_clone_const_date_literal_dt: 日期值不应深拷贝/释放");
    }
    return {};
}

// B26：日期常量 `#日期1`（ConstDecl.kind=Date）经 662 → dt=0x80000003。
Status test_n5b_clone_const_date_const_dt() {
    constexpr std::uint32_t kDateConst = 0x2A260901u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.consts.push_back(n5b_date_const(
        builder, kDateConst, "日期1", 43832.127835648149));
    const ast::ExprId call = w50e_call_expr(
        builder, ast::RefKind::Core, 662u,
        {cretb_constant_ref(builder, kDateConst)});
    program.methods.push_back(c95_all_callee(builder, kC95Callee, call));
    auto generated = c95_generate(program, 0, {});
    if (!generated.ok()) return generated.status();
    const auto& code = generated.value();
    if (!n5b_has_reg_imm32(code, 0xB9, kN5bDate)) {
        return fail("n5b_clone_const_date_const_dt: 未写 ECX=0x80000003");
    }
    if (n5b_has_reg_imm32(code, 0xB9, kC95Double) ||
        n5b_has_reg_imm32(code, 0xB9, kC95Int)) {
        return fail(
            "n5b_clone_const_date_const_dt: 日期 dt 被归一成 Double/Int");
    }
    if (n5b_has_clone_symbol(code)) {
        return fail("n5b_clone_const_date_const_dt: 不应调用 CloneConstData");
    }
    return {};
}

// B26：日期时间型变量（slot.type_code=0x80000003）经 662 → dt=0x80000003。
Status test_n5b_clone_const_date_variable_dt() {
    constexpr std::uint32_t kDateLocal = 0x2A260911u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kDateLocal, kN5bDate, "d"));
    const ast::ExprId call = w50e_call_expr(
        builder, ast::RefKind::Core, 662u,
        {w17_variable(builder, kDateLocal)});
    ast::Method method = c95_all_callee(builder, kC95Callee, call);
    method.locals = ast::Range{local_index, 1};
    program.methods.push_back(method);
    auto generated = c95_generate(program, 0, {});
    if (!generated.ok()) return generated.status();
    const auto& code = generated.value();
    if (!n5b_has_reg_imm32(code, 0xB9, kN5bDate)) {
        return fail("n5b_clone_const_date_variable_dt: 未写 ECX=0x80000003");
    }
    if (n5b_has_reg_imm32(code, 0xB9, kC95Double) ||
        n5b_has_reg_imm32(code, 0xB9, kC95Int)) {
        return fail(
            "n5b_clone_const_date_variable_dt: 日期 dt 被归一成 Double/Int");
    }
    if (n5b_has_clone_symbol(code)) {
        return fail(
            "n5b_clone_const_date_variable_dt: 不应调用 CloneConstData");
    }
    return {};
}

// ---------- B27-R3：662 聚合类型透明节点（普通 exe） ----------
//
// 证据 docs/reference/b27-clone-aggregate.md §2/§4：
//   - 662 位置零指令/零分配，返回 {lo=实参块指针, hi=0, dt=实参类型码}；
//   - 赋值处克隆来自赋值语句本身；参考/按值实参透明到“槽地址”级；
//   - 类形参若把借用对象按临时对象销毁会 UAF，必须直通。

// 构造一个空体标记方法（generated 方法调用它，fixup 符号 w50_m0 证明
// 662 之后的语句仍可达）。
ast::Method r27_marker_method(ast::AstBuilder& builder, std::uint32_t tag,
                              std::uint32_t owner) {
    ast::Method marker;
    marker.name = builder.intern("r27_marker_" + std::to_string(tag));
    marker.tag = tag;
    marker.owner = owner;
    marker.body = w17_block(builder, {});
    return marker;
}

Status test_r27_clone_const_struct_transparent() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kStructTag = 0x41A7C001u;
    constexpr std::uint32_t kFieldX = 0x0B27C001u;
    constexpr std::uint32_t kFieldT = 0x0B27C002u;
    constexpr std::uint32_t kParam = 0x25A7C001u;
    constexpr std::uint32_t kLocal = 0x03A7C002u;
    constexpr std::uint32_t kOwner = 0x09A7C001u;
    constexpr std::uint32_t kMarkerTag = 0x04A7C001u;
    constexpr std::uint32_t kDtTag = 0x04A7C002u;
    constexpr std::uint32_t kAssignTag = 0x04A7C003u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStructTag, "点",
                   {{kFieldX, kInt, "x"}, {kFieldT, kText, "t"}});
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w50_param(builder, kParam, kStructTag, "s"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kLocal, kStructTag, "s2"));
    ast::Assembly assembly;
    assembly.name = builder.intern("R27结构");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    ast::Method dt = c95_all_callee(
        builder, kDtTag,
        w50e_call_expr(builder, ast::RefKind::Core, 662u,
                       {w17_variable(builder, kParam)}));
    dt.owner = kOwner;
    dt.params = ast::Range{param_index, 1};
    ast::Method assign;
    assign.name = builder.intern("赋值");
    assign.tag = kAssignTag;
    assign.owner = kOwner;
    assign.params = ast::Range{param_index, 1};
    assign.locals = ast::Range{local_index, 1};
    assign.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kLocal),
                    w50e_call_expr(builder, ast::RefKind::Core, 662u,
                                   {w17_variable(builder, kParam)})),
         w50_user_call_stmt(builder, kMarkerTag, 0, {})});
    program.methods.push_back(
        r27_marker_method(builder, kMarkerTag, kOwner));
    program.methods.push_back(dt);
    program.methods.push_back(assign);

    auto dt_code = c95_generate(program, 1, {});
    if (!dt_code.ok()) {
        return fail("r27_clone_const_struct_transparent[dt]: " +
                    dt_code.status().to_string());
    }
    const auto& code = dt_code.value();
    if (!n5b_has_reg_imm32(code, 0xB9, kStructTag) ||
        !n5b_has_reg_imm32(code, 0xBA, 0)) {
        return fail(
            "r27_clone_const_struct_transparent[dt]: 662(struct) 未写 "
            "ECX=结构类型码/EDX=0");
    }
    if (w25_has_fixup(code, "_krnl_MMalloc") ||
        w25_has_fixup(code, "_krnl_MFree")) {
        return fail(
            "r27_clone_const_struct_transparent[dt]: 662 透明不应分配/释放");
    }
    if (n5b_has_clone_symbol(code)) {
        return fail(
            "r27_clone_const_struct_transparent[dt]: 不应调用 CloneConstData");
    }

    auto assign_code = c95_generate(program, 2, {});
    if (!assign_code.ok()) {
        return fail("r27_clone_const_struct_transparent[assign]: " +
                    assign_code.status().to_string());
    }
    const auto& acode = assign_code.value();
    // 借用源 `s2 = 662(s)`：clone-new 来自赋值语句（MMalloc）。
    if (!w25_has_fixup(acode, "_krnl_MMalloc")) {
        return fail(
            "r27_clone_const_struct_transparent[assign]: 缺少赋值处 clone-new");
    }
    if (n5b_has_clone_symbol(acode)) {
        return fail(
            "r27_clone_const_struct_transparent[assign]: 不应调用 "
            "CloneConstData");
    }
    if (!w25_has_fixup(acode, "w50_m0")) {
        return fail(
            "r27_clone_const_struct_transparent[assign]: 缺少运行 marker 调用");
    }
    return {};
}

Status test_r27_clone_const_class_transparent() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kClassTag = 0x49A7C101u;
    constexpr std::uint32_t kMember = 0x0B27C101u;
    constexpr std::uint32_t kClassParam = 0x25A7C101u;
    constexpr std::uint32_t kClassLocal = 0x03A7C102u;
    constexpr std::uint32_t kOwner = 0x09A7C101u;
    constexpr std::uint32_t kMarkerTag = 0x04A7C101u;
    constexpr std::uint32_t kDtTag = 0x04A7C102u;
    constexpr std::uint32_t kAssignTag = 0x04A7C103u;
    constexpr std::uint32_t kTargetTag = 0x04A7C104u;
    constexpr std::uint32_t kCallTag = 0x04A7C105u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kMember, kInt, "a"));
    ast::Assembly klass;
    klass.name = builder.intern("R27类");
    klass.tag = kClassTag;
    klass.members = ast::Range{0, 1};
    program.assemblies.push_back(klass);
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w50_param(builder, kClassParam, kClassTag, "c"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kClassLocal, kClassTag, "d"));

    ast::Method dt = c95_all_callee(
        builder, kDtTag,
        w50e_call_expr(builder, ast::RefKind::Core, 662u,
                       {w17_variable(builder, kClassParam)}));
    dt.owner = kOwner;
    dt.params = ast::Range{param_index, 1};
    ast::Method assign;
    assign.name = builder.intern("赋值");
    assign.tag = kAssignTag;
    assign.owner = kOwner;
    assign.params = ast::Range{param_index, 1};
    assign.locals = ast::Range{local_index, 1};
    assign.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kClassLocal),
                    w50e_call_expr(builder, ast::RefKind::Core, 662u,
                                   {w17_variable(builder, kClassParam)})),
         w50_user_call_stmt(builder, kMarkerTag, 0, {})});
    // `改类(662(c))`：类形参必须压调用方槽地址，不得销毁借用的 c。
    ast::Method target;
    target.name = builder.intern("改类");
    target.tag = kTargetTag;
    target.owner = kOwner;
    target.params = ast::Range{param_index, 1};
    target.body = w17_block(builder, {});
    ast::Method call;
    call.name = builder.intern("调用");
    call.tag = kCallTag;
    call.owner = kOwner;
    call.params = ast::Range{param_index, 1};
    call.body = w17_block(
        builder,
        {w50_user_call_stmt(
             builder, kTargetTag, 0,
             {w50e_call_expr(builder, ast::RefKind::Core, 662u,
                             {w17_variable(builder, kClassParam)})}),
         w50_user_call_stmt(builder, kMarkerTag, 0, {})});
    program.methods.push_back(
        r27_marker_method(builder, kMarkerTag, kOwner));
    program.methods.push_back(dt);
    program.methods.push_back(assign);
    program.methods.push_back(target);
    program.methods.push_back(call);

    auto dt_code = c95_generate(program, 1, {});
    if (!dt_code.ok()) {
        return fail("r27_clone_const_class_transparent[dt]: " +
                    dt_code.status().to_string());
    }
    const auto& code = dt_code.value();
    if (!n5b_has_reg_imm32(code, 0xB9, kClassTag) ||
        !n5b_has_reg_imm32(code, 0xBA, 0)) {
        return fail(
            "r27_clone_const_class_transparent[dt]: 662(class) 未写 "
            "ECX=类类型码/EDX=0");
    }
    if (w25_has_fixup(code, "_krnl_MMalloc") ||
        w25_has_fixup(code, "_krnl_MFree")) {
        return fail(
            "r27_clone_const_class_transparent[dt]: 662 透明不应分配/释放");
    }
    if (n5b_has_clone_symbol(code)) {
        return fail(
            "r27_clone_const_class_transparent[dt]: 不应调用 CloneConstData");
    }

    auto assign_code = c95_generate(program, 2, {});
    if (!assign_code.ok()) {
        return fail("r27_clone_const_class_transparent[assign]: " +
                    assign_code.status().to_string());
    }
    if (!w25_has_fixup(assign_code.value(), "w50_m0")) {
        return fail(
            "r27_clone_const_class_transparent[assign]: 缺少运行 marker 调用");
    }
    if (n5b_has_clone_symbol(assign_code.value())) {
        return fail(
            "r27_clone_const_class_transparent[assign]: 不应调用 "
            "CloneConstData");
    }

    auto call_code = c95_generate(program, 4, {});
    if (!call_code.ok()) {
        return fail("r27_clone_const_class_transparent[call]: " +
                    call_code.status().to_string());
    }
    const auto& ccode = call_code.value();
    // 关键安全点：借用类对象不得进入临时对象销毁路径（无 MFree/MMalloc）。
    if (w25_has_fixup(ccode, "_krnl_MFree") ||
        w25_has_fixup(ccode, "_krnl_MMalloc")) {
        return fail(
            "r27_clone_const_class_transparent[call]: 类形参把借用对象按临时"
            "对象销毁（潜在 UAF）");
    }
    if (!w25_has_fixup(ccode, "w50_m3") ||
        !w25_has_fixup(ccode, "w50_m0")) {
        return fail(
            "r27_clone_const_class_transparent[call]: 缺少目标/运行 marker 调用");
    }
    return {};
}

Status test_r27_clone_const_variant_object_transparent() {
    constexpr std::uint32_t kVariant = 0x00010031u;
    constexpr std::uint32_t kComObject = 0x00010030u;
    constexpr std::uint32_t kVParam = 0x25A7C201u;
    constexpr std::uint32_t kWParam = 0x25A7C202u;
    constexpr std::uint32_t kOParam = 0x25A7C203u;
    constexpr std::uint32_t kPParam = 0x25A7C204u;
    constexpr std::uint32_t kOwner = 0x09A7C201u;
    constexpr std::uint32_t kMarkerTag = 0x04A7C201u;
    constexpr std::uint32_t kVdtTag = 0x04A7C202u;
    constexpr std::uint32_t kOdtTag = 0x04A7C203u;
    constexpr std::uint32_t kVAssignTag = 0x04A7C204u;
    constexpr std::uint32_t kOAssignTag = 0x04A7C205u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kVParam, kVariant, "v"));
    program.vars.push_back(w50_param(builder, kWParam, kVariant, "w"));
    program.vars.push_back(w50_param(builder, kOParam, kComObject, "o"));
    program.vars.push_back(w50_param(builder, kPParam, kComObject, "p"));
    ast::Assembly assembly;
    assembly.name = builder.intern("R27变体对象");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    ast::Method vdt = c95_all_callee(
        builder, kVdtTag,
        w50e_call_expr(builder, ast::RefKind::Core, 662u,
                       {w17_variable(builder, kVParam)}));
    vdt.owner = kOwner;
    vdt.params = ast::Range{0, 1};
    ast::Method odt = c95_all_callee(
        builder, kOdtTag,
        w50e_call_expr(builder, ast::RefKind::Core, 662u,
                       {w17_variable(builder, kOParam)}));
    odt.owner = kOwner;
    odt.params = ast::Range{2, 1};
    ast::Method vassign;
    vassign.name = builder.intern("赋变体");
    vassign.tag = kVAssignTag;
    vassign.owner = kOwner;
    vassign.params = ast::Range{0, 2};
    vassign.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kWParam),
                    w50e_call_expr(builder, ast::RefKind::Core, 662u,
                                   {w17_variable(builder, kVParam)})),
         w50_user_call_stmt(builder, kMarkerTag, 0, {})});
    ast::Method oassign;
    oassign.name = builder.intern("赋对象");
    oassign.tag = kOAssignTag;
    oassign.owner = kOwner;
    oassign.params = ast::Range{2, 2};
    oassign.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kPParam),
                    w50e_call_expr(builder, ast::RefKind::Core, 662u,
                                   {w17_variable(builder, kOParam)})),
         w50_user_call_stmt(builder, kMarkerTag, 0, {})});
    program.methods.push_back(
        r27_marker_method(builder, kMarkerTag, kOwner));
    program.methods.push_back(vdt);
    program.methods.push_back(odt);
    program.methods.push_back(vassign);
    program.methods.push_back(oassign);

    auto vdt_code = c95_generate(program, 1, {});
    if (!vdt_code.ok()) {
        return fail("r27_clone_const_variant_object_transparent[vdt]: " +
                    vdt_code.status().to_string());
    }
    if (!n5b_has_reg_imm32(vdt_code.value(), 0xB9, kVariant) ||
        !n5b_has_reg_imm32(vdt_code.value(), 0xBA, 0)) {
        return fail(
            "r27_clone_const_variant_object_transparent[vdt]: 未写 "
            "ECX=0x10031/EDX=0");
    }
    if (w25_has_fixup(vdt_code.value(), "_krnl_MMalloc") ||
        w25_has_fixup(vdt_code.value(), "_krnl_MFree") ||
        n5b_has_clone_symbol(vdt_code.value())) {
        return fail(
            "r27_clone_const_variant_object_transparent[vdt]: 662 透明不应"
            "分配/释放/调用 CloneConstData");
    }

    auto odt_code = c95_generate(program, 2, {});
    if (!odt_code.ok()) {
        return fail("r27_clone_const_variant_object_transparent[odt]: " +
                    odt_code.status().to_string());
    }
    if (!n5b_has_reg_imm32(odt_code.value(), 0xB9, kComObject) ||
        !n5b_has_reg_imm32(odt_code.value(), 0xBA, 0)) {
        return fail(
            "r27_clone_const_variant_object_transparent[odt]: 未写 "
            "ECX=0x10030/EDX=0");
    }
    if (w25_has_fixup(odt_code.value(), "_krnl_MMalloc") ||
        w25_has_fixup(odt_code.value(), "_krnl_MFree") ||
        n5b_has_clone_symbol(odt_code.value())) {
        return fail(
            "r27_clone_const_variant_object_transparent[odt]: 662 透明不应"
            "分配/释放/调用 CloneConstData");
    }

    auto vassign_code = c95_generate(program, 3, {});
    if (!vassign_code.ok()) {
        return fail("r27_clone_const_variant_object_transparent[vassign]: " +
                    vassign_code.status().to_string());
    }
    // 变体型赋值处的 VariantCopy 来自赋值语句（不是 662）。
    if (!w25_has_fixup(vassign_code.value(), "_krnln_fnVariantCopy")) {
        return fail(
            "r27_clone_const_variant_object_transparent[vassign]: 缺少赋值处 "
            "VariantCopy");
    }
    if (!w25_has_fixup(vassign_code.value(), "w50_m0") ||
        n5b_has_clone_symbol(vassign_code.value())) {
        return fail(
            "r27_clone_const_variant_object_transparent[vassign]: 缺少运行 "
            "marker 或误调 CloneConstData");
    }

    auto oassign_code = c95_generate(program, 4, {});
    if (!oassign_code.ok()) {
        return fail("r27_clone_const_variant_object_transparent[oassign]: " +
                    oassign_code.status().to_string());
    }
    if (!w25_has_fixup(oassign_code.value(), "_krnln_fnObjCopy")) {
        return fail(
            "r27_clone_const_variant_object_transparent[oassign]: 缺少赋值处 "
            "ObjCopy");
    }
    if (!w25_has_fixup(oassign_code.value(), "w50_m0") ||
        n5b_has_clone_symbol(oassign_code.value())) {
        return fail(
            "r27_clone_const_variant_object_transparent[oassign]: 缺少运行 "
            "marker 或误调 CloneConstData");
    }
    return {};
}

// R32-1 §3.1：模块/EPK 模式下 662 对结构仍是透明节点。赋值按赋值语句
// clone-new；参考/按值实参压调用方槽地址；`返回(662(局部))` 走结构返回
// clone 路径（不再报“未产生 owned 块”）。文本/字节集不受影响（N5-2 仍
// 深拷贝，见 n5b_clone_const_module_copy）。
Status test_r32_clone_const_module_struct() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kStructTag = 0x41A8C001u;
    constexpr std::uint32_t kFieldX = 0x0B28C001u;
    constexpr std::uint32_t kFieldT = 0x0B28C002u;
    constexpr std::uint32_t kParam = 0x25A8C001u;
    constexpr std::uint32_t kLocal = 0x03A8C002u;
    constexpr std::uint32_t kOwner = 0x09A8C001u;
    constexpr std::uint32_t kMarkerTag = 0x04A8C001u;
    constexpr std::uint32_t kDtTag = 0x04A8C002u;
    constexpr std::uint32_t kAssignTag = 0x04A8C003u;
    constexpr std::uint32_t kRetTag = 0x04A8C004u;
    constexpr std::uint32_t kTargetTag = 0x04A8C005u;
    constexpr std::uint32_t kCallTag = 0x04A8C006u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStructTag, "点",
                   {{kFieldX, kInt, "x"}, {kFieldT, kText, "t"}});
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w50_param(builder, kParam, kStructTag, "s"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kLocal, kStructTag, "s2"));
    ast::Assembly assembly;
    assembly.name = builder.intern("R32结构");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    ast::Method dt = c95_all_callee(
        builder, kDtTag,
        w50e_call_expr(builder, ast::RefKind::Core, 662u,
                       {w17_variable(builder, kParam)}));
    dt.owner = kOwner;
    dt.params = ast::Range{param_index, 1};
    ast::Method assign;
    assign.name = builder.intern("赋值");
    assign.tag = kAssignTag;
    assign.owner = kOwner;
    assign.params = ast::Range{param_index, 1};
    assign.locals = ast::Range{local_index, 1};
    assign.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kLocal),
                    w50e_call_expr(builder, ast::RefKind::Core, 662u,
                                   {w17_variable(builder, kParam)})),
         w50_user_call_stmt(builder, kMarkerTag, 0, {})});
    ast::Method ret;
    ret.name = builder.intern("构造");
    ret.tag = kRetTag;
    ret.owner = kOwner;
    ret.ret_type = kStructTag;
    ret.locals = ast::Range{local_index, 1};
    ret.body = w17_block(
        builder, {w17_return(builder,
                             w50e_call_expr(builder, ast::RefKind::Core, 662u,
                                            {w17_variable(builder, kLocal)}))});
    ast::Method target;
    target.name = builder.intern("改点");
    target.tag = kTargetTag;
    target.owner = kOwner;
    target.params = ast::Range{param_index, 1};
    target.body = w17_block(builder, {});
    ast::Method call;
    call.name = builder.intern("调用");
    call.tag = kCallTag;
    call.owner = kOwner;
    call.params = ast::Range{param_index, 1};
    call.body = w17_block(
        builder,
        {w50_user_call_stmt(
             builder, kTargetTag, 0,
             {w50e_call_expr(builder, ast::RefKind::Core, 662u,
                             {w17_variable(builder, kParam)})}),
         w50_user_call_stmt(builder, kMarkerTag, 0, {})});
    program.methods.push_back(
        r27_marker_method(builder, kMarkerTag, kOwner));
    program.methods.push_back(dt);       // 1
    program.methods.push_back(assign);   // 2
    program.methods.push_back(ret);      // 3
    program.methods.push_back(target);   // 4
    program.methods.push_back(call);     // 5

    codegen::MethodCodegenOptions options;
    options.module_mode = true;
    auto dt_code = c95_generate(program, 1, options);
    if (!dt_code.ok()) {
        return fail("r32_clone_const_module_struct[dt]: " +
                    dt_code.status().to_string());
    }
    const auto& code = dt_code.value();
    if (!n5b_has_reg_imm32(code, 0xB9, kStructTag) ||
        !n5b_has_reg_imm32(code, 0xBA, 0)) {
        return fail(
            "r32_clone_const_module_struct[dt]: 662(struct) 未写 "
            "ECX=结构类型码/EDX=0");
    }
    if (n5b_has_clone_symbol(code) || w25_has_fixup(code, "_krnl_MMalloc")) {
        return fail(
            "r32_clone_const_module_struct[dt]: 662 透明不应分配/调用 "
            "CloneConstData");
    }

    auto assign_code = c95_generate(program, 2, options);
    if (!assign_code.ok()) {
        return fail("r32_clone_const_module_struct[assign]: " +
                    assign_code.status().to_string());
    }
    if (!w25_has_fixup(assign_code.value(), "_krnl_MMalloc")) {
        return fail(
            "r32_clone_const_module_struct[assign]: 缺少赋值处 clone-new");
    }
    if (n5b_has_clone_symbol(assign_code.value()) ||
        !w25_has_fixup(assign_code.value(), "w50_m0")) {
        return fail(
            "r32_clone_const_module_struct[assign]: 误调 CloneConstData 或"
            "缺少运行 marker");
    }

    auto ret_code = c95_generate(program, 3, options);
    if (!ret_code.ok()) {
        return fail("r32_clone_const_module_struct[ret]: " +
                    ret_code.status().to_string());
    }
    if (!w25_has_fixup(ret_code.value(), "_krnl_MMalloc") ||
        n5b_has_clone_symbol(ret_code.value())) {
        return fail(
            "r32_clone_const_module_struct[ret]: 结构返回未 clone 或误调 "
            "CloneConstData");
    }

    auto call_code = c95_generate(program, 5, options);
    if (!call_code.ok()) {
        return fail("r32_clone_const_module_struct[call]: " +
                    call_code.status().to_string());
    }
    const auto& ccode = call_code.value();
    if (w25_has_fixup(ccode, "_krnl_MMalloc") ||
        w25_has_fixup(ccode, "_krnl_MFree")) {
        return fail(
            "r32_clone_const_module_struct[call]: 借用结构实参被当作"
            "临时块分配/释放（潜在 UAF）");
    }
    if (!w25_has_fixup(ccode, "w50_m4") ||
        !w25_has_fixup(ccode, "w50_m0")) {
        return fail(
            "r32_clone_const_module_struct[call]: 缺少目标/运行 marker 调用");
    }
    return {};
}

// R32-1 §3.1/§3.2：模块/EPK 下类/变体型/对象赋值 662 透明；Object 的
// LinkImage 生命周期走 MCallKrnlLibCmd（582 复制 / 585 清除），不再引用
// 静态库实体 `_krnln_fnObjCopy/ObjClear`。
Status test_r32_clone_const_module_class_variant_object() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kVariant = 0x00010031u;
    constexpr std::uint32_t kComObject = 0x00010030u;
    constexpr std::uint32_t kClassTag = 0x49A8C101u;
    constexpr std::uint32_t kMember = 0x0B28C101u;
    constexpr std::uint32_t kClassParam = 0x25A8C101u;
    constexpr std::uint32_t kClassTarget = 0x25A8C102u;
    constexpr std::uint32_t kVParam = 0x25A8C103u;
    constexpr std::uint32_t kVTemp = 0x25A8C104u;
    constexpr std::uint32_t kOParam = 0x25A8C105u;
    constexpr std::uint32_t kOTemp = 0x25A8C106u;
    constexpr std::uint32_t kOwner = 0x09A8C101u;
    constexpr std::uint32_t kMarkerTag = 0x04A8C101u;
    constexpr std::uint32_t kClassAssignTag = 0x04A8C102u;
    constexpr std::uint32_t kVAssignTag = 0x04A8C103u;
    constexpr std::uint32_t kOAssignTag = 0x04A8C104u;
    constexpr std::uint32_t kTargetTag = 0x04A8C105u;
    constexpr std::uint32_t kCallTag = 0x04A8C106u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kMember, kInt, "a"));
    ast::Assembly klass;
    klass.name = builder.intern("R32类");
    klass.tag = kClassTag;
    klass.members = ast::Range{0, 1};
    program.assemblies.push_back(klass);
    const std::uint32_t class_param_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w50_param(builder, kClassParam, kClassTag, "c"));
    program.vars.push_back(
        w50_param(builder, kClassTarget, kClassTag, "d"));
    const std::uint32_t variant_param_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w50_param(builder, kVParam, kVariant, "v"));
    program.vars.push_back(w50_param(builder, kVTemp, kVariant, "w"));
    const std::uint32_t object_param_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w50_param(builder, kOParam, kComObject, "o"));
    program.vars.push_back(w50_param(builder, kOTemp, kComObject, "p"));

    ast::Method class_assign;
    class_assign.name = builder.intern("赋类");
    class_assign.tag = kClassAssignTag;
    class_assign.owner = kOwner;
    class_assign.params = ast::Range{class_param_index, 2};
    class_assign.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kClassTarget),
                    w50e_call_expr(builder, ast::RefKind::Core, 662u,
                                   {w17_variable(builder, kClassParam)})),
         w50_user_call_stmt(builder, kMarkerTag, 0, {})});
    ast::Method variant_assign;
    variant_assign.name = builder.intern("赋变体");
    variant_assign.tag = kVAssignTag;
    variant_assign.owner = kOwner;
    variant_assign.params = ast::Range{variant_param_index, 2};
    variant_assign.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kVTemp),
                    w50e_call_expr(builder, ast::RefKind::Core, 662u,
                                   {w17_variable(builder, kVParam)})),
         w50_user_call_stmt(builder, kMarkerTag, 0, {})});
    ast::Method object_assign;
    object_assign.name = builder.intern("赋对象");
    object_assign.tag = kOAssignTag;
    object_assign.owner = kOwner;
    object_assign.params = ast::Range{object_param_index, 2};
    object_assign.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kOTemp),
                    w50e_call_expr(builder, ast::RefKind::Core, 662u,
                                   {w17_variable(builder, kOParam)})),
         w50_user_call_stmt(builder, kMarkerTag, 0, {})});
    ast::Method target;
    target.name = builder.intern("改类");
    target.tag = kTargetTag;
    target.owner = kOwner;
    target.params = ast::Range{class_param_index, 1};
    target.body = w17_block(builder, {});
    ast::Method call;
    call.name = builder.intern("调用");
    call.tag = kCallTag;
    call.owner = kOwner;
    call.params = ast::Range{class_param_index, 1};
    call.body = w17_block(
        builder,
        {w50_user_call_stmt(
             builder, kTargetTag, 0,
             {w50e_call_expr(builder, ast::RefKind::Core, 662u,
                             {w17_variable(builder, kClassParam)})}),
         w50_user_call_stmt(builder, kMarkerTag, 0, {})});
    program.methods.push_back(
        r27_marker_method(builder, kMarkerTag, kOwner));
    program.methods.push_back(class_assign);   // 1
    program.methods.push_back(variant_assign);  // 2
    program.methods.push_back(object_assign);   // 3
    program.methods.push_back(target);          // 4
    program.methods.push_back(call);            // 5

    codegen::MethodCodegenOptions options;
    options.module_mode = true;
    auto class_code = c95_generate(program, 1, options);
    if (!class_code.ok()) {
        return fail("r32_clone_const_module_cvo[class]: " +
                    class_code.status().to_string());
    }
    if (n5b_has_clone_symbol(class_code.value()) ||
        !w25_has_fixup(class_code.value(), "w50_m0")) {
        return fail(
            "r32_clone_const_module_cvo[class]: 误调 CloneConstData 或缺少"
            "运行 marker");
    }

    auto variant_code = c95_generate(program, 2, options);
    if (!variant_code.ok()) {
        return fail("r32_clone_const_module_cvo[variant]: " +
                    variant_code.status().to_string());
    }
    if (!w25_has_fixup(variant_code.value(), "_krnln_fnVariantCopy") ||
        n5b_has_clone_symbol(variant_code.value())) {
        return fail(
            "r32_clone_const_module_cvo[variant]: 缺少赋值处 VariantCopy 或"
            "误调 CloneConstData");
    }

    codegen::MethodCodegenOptions link_options;
    link_options.module_mode = true;
    link_options.call_abi = codegen::CallAbi::kLinkImage;
    auto object_code = c95_generate(program, 3, link_options);
    if (!object_code.ok()) {
        return fail("r32_clone_const_module_cvo[object]: " +
                    object_code.status().to_string());
    }
    const auto& ocode = object_code.value();
    // LinkImage 下 `_krnl_MCallKrnlLibCmd`（help 0x0C）重定位到
    // `__ecxx_help_0x0c`，不保留原名符号。
    if (!w25_has_fixup(ocode, "__ecxx_help_0x0c")) {
        return fail(
            "r32_clone_const_module_cvo[object]: LinkImage 对象生命周期未走 "
            "MCallKrnlLibCmd(help 0x0C)");
    }
    if (w25_has_fixup(ocode, "_krnln_fnObjCopy") ||
        w25_has_fixup(ocode, "_krnln_fnObjClear")) {
        return fail(
            "r32_clone_const_module_cvo[object]: LinkImage 仍引用静态库 "
            "ObjCopy/ObjClear 实体");
    }
    if (n5b_has_clone_symbol(ocode) ||
        !w25_has_fixup(ocode, "w50_m0")) {
        return fail(
            "r32_clone_const_module_cvo[object]: 误调 CloneConstData 或缺少"
            "运行 marker");
    }

    auto call_code = c95_generate(program, 5, options);
    if (!call_code.ok()) {
        return fail("r32_clone_const_module_cvo[call]: " +
                    call_code.status().to_string());
    }
    const auto& ccode = call_code.value();
    if (w25_has_fixup(ccode, "_krnl_MMalloc") ||
        w25_has_fixup(ccode, "_krnl_MFree")) {
        return fail(
            "r32_clone_const_module_cvo[call]: 类形参把借用对象按临时对象"
            "销毁（潜在 UAF）");
    }
    if (!w25_has_fixup(ccode, "w50_m4") ||
        !w25_has_fixup(ccode, "w50_m0")) {
        return fail(
            "r32_clone_const_module_cvo[call]: 缺少目标/运行 marker 调用");
    }
    return {};
}

// `&方法`（RefKind::SubPtr）必须物化为 ECL 语义的 stdcall 适配 thunk：
//   push ebp; mov ebp,esp; push esi/edi; 搬运 N 字节外部参数帧;
//   call 裸 cdecl 方法; mov esp,ebp; pop ebp; ret N
// 数组/通用型形参（内部 cdecl 帧与 ECL 外部 stdcall 帧不同构）不做静默
// 翻译：保留裸地址并产生 warning。证据：
// docs/reference/edge-callback-crash.md §3.1/§3.4/§6.1。
Status test_subptr_stdcall_thunk() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("subptr_stdcall_thunk: cannot create temp directory");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"subptr_stdcall_thunk\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"SubPtr stdcall thunk\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1, , SubPtr thunk\n"
        "\n"
        ".子程序 目标, 整数型\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n"
        "\n"
        ".子程序 通用目标, 整数型\n"
        ".参数 值, 通用型\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 p, 子程序指针\n"
        ".局部变量 q, 子程序指针\n"
        "    p ＝ &目标\n"
        "    q ＝ &通用目标\n"
        "    返回 (0)\n";
    Status status = w13b_write_project(
        directory, {{"配置.config.json", config},
                    {"代码/main.e.txt", body}});
    ast::Program program;
    if (status.ok()) status = w16_load_txt_probe(directory, program);
    codegen::ProgramObjectOptions options;
    auto generated =
        status.ok() ? codegen::generate_program_object(program, options)
                    : common::Result<codegen::ProgramObject>(status);
    remove_directory_tree(directory);
    if (!status.ok()) return status;
    if (!generated.ok()) return generated.status();
    const codegen::ProgramObject& object = generated.value();

    const codegen::ProgramMethodInfo* target = nullptr;
    const codegen::ProgramMethodInfo* generic_target = nullptr;
    const codegen::ProgramMethodInfo* startup = nullptr;
    for (const codegen::ProgramMethodInfo& method : object.methods) {
        if (method.name == "目标") target = &method;
        if (method.name == "通用目标") generic_target = &method;
        if (method.startup) startup = &method;
    }
    if (target == nullptr || generic_target == nullptr || startup == nullptr) {
        return fail("subptr_stdcall_thunk: 方法未发射");
    }
    // 2 个整数型形参 → N = 8，恰好一个 thunk（通用型目标不支持）。
    if (object.subptr_thunks.size() != 1) {
        return fail("subptr_stdcall_thunk: thunk 数=" +
                    std::to_string(object.subptr_thunks.size()) + "（期望 1）");
    }
    const codegen::ProgramMethodInfo& thunk = object.subptr_thunks.front();
    if (thunk.tag != target->tag) {
        return fail("subptr_stdcall_thunk: thunk 目标 TAG 不符");
    }
    bool warned = false;
    for (const std::string& warning : object.warnings) {
        if (warning.find("通用目标") != std::string::npos &&
            warning.find("保留裸 cdecl 方法地址") != std::string::npos) {
            warned = true;
        }
    }
    if (!warned) {
        return fail("subptr_stdcall_thunk: 通用型目标未产生裸地址 warning");
    }

    auto parsed = parse_coff_object(object.object);
    if (!parsed.ok()) return parsed.status();
    const ParsedCoff& coff = parsed.value();
    const ParsedCoffSection* text = nullptr;
    for (const ParsedCoffSection& section : coff.sections) {
        if (section.name == ".text") text = &section;
    }
    if (text == nullptr) return fail("subptr_stdcall_thunk: 缺少 .text 节");
    if (thunk.offset + thunk.size > text->data.size()) {
        return fail("subptr_stdcall_thunk: thunk 越界");
    }
    // 固定 thunk 形状（2 参数 = 8B）：搬运 8B 后 call 裸方法，`ret 8`。
    static constexpr std::uint8_t kPrefix[] = {
        0x55, 0x8B, 0xEC, 0x56, 0x57, 0x8D, 0x75, 0x08, 0x83, 0xEC, 0x08,
        0x8B, 0xFC, 0xB9, 0x02, 0x00, 0x00, 0x00, 0xF3, 0xA5, 0xE8};
    // 尾声恢复 callee-saved esi/edi 后 `ret N`。
    static constexpr std::uint8_t kSuffix[] = {
        0x8D, 0x65, 0xF8, 0x5F, 0x5E, 0x5D, 0xC2, 0x08, 0x00};
    if (thunk.size != sizeof(kPrefix) + 4 + sizeof(kSuffix)) {
        return fail("subptr_stdcall_thunk: thunk 字节数=" +
                    std::to_string(thunk.size));
    }
    if (std::memcmp(text->data.data() + thunk.offset, kPrefix,
                    sizeof(kPrefix)) != 0) {
        return fail("subptr_stdcall_thunk: thunk 序言/搬运形状不符");
    }
    if (std::memcmp(text->data.data() + thunk.offset + sizeof(kPrefix) + 4,
                    kSuffix, sizeof(kSuffix)) != 0) {
        return fail("subptr_stdcall_thunk: thunk 尾声（ret N）不符");
    }
    std::uint32_t rel32 = 0;
    if (!read_u32_at(text->data, thunk.offset + sizeof(kPrefix), rel32)) {
        return fail("subptr_stdcall_thunk: thunk call 越界");
    }
    const std::int64_t expected =
        static_cast<std::int64_t>(target->offset) -
        static_cast<std::int64_t>(thunk.offset + sizeof(kPrefix) + 4);
    if (static_cast<std::int32_t>(rel32) != static_cast<std::int32_t>(expected)) {
        return fail("subptr_stdcall_thunk: thunk call 未指向裸方法");
    }
    // `mov eax,imm32` 的 addend 必须被改写成 thunk 偏移，并带 ecode DIR32。
    bool addend_ok = false;
    bool relocation_ok = false;
    for (std::size_t i = 0; i + 5 <= startup->size; ++i) {
        const std::size_t at = startup->offset + i;
        if (at + 5 > text->data.size() || text->data[at] != 0xB8) continue;
        std::uint32_t imm = 0;
        if (!read_u32_at(text->data, at + 1, imm)) continue;
        if (imm != thunk.offset) continue;
        addend_ok = true;
        const std::uint32_t relocation_offset =
            static_cast<std::uint32_t>(at + 1);
        for (const ParsedCoffRelocation& relocation : text->relocations) {
            if (relocation.offset != relocation_offset ||
                relocation.type != 0x0006 ||
                relocation.symbol_index >= coff.symbols.size()) {
                continue;
            }
            if (coff.symbols[relocation.symbol_index].name == "ecode") {
                relocation_ok = true;
            }
        }
    }
    if (!addend_ok) {
        return fail("subptr_stdcall_thunk: `&目标` addend 未指向 thunk");
    }
    if (!relocation_ok) {
        return fail("subptr_stdcall_thunk: thunk addend 缺少 ecode DIR32");
    }
    return {};
}

// C39-2：`&方法` stdcall thunk 的文本形参桥接。外部调用者（COM/DLL/
// 调用子程序/模块机器码）按 4B 指针值传文本；cdecl 目标方法接收“文本槽
// 地址”。thunk 必须在转发帧后追加 4B 本地槽、存值并改传槽地址，否则
// edge 回调会把字符串指针当槽解引用 → 0xC000041D/0xC0000005。
Status test_subptr_stdcall_thunk_text_slot_bridge() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("subptr_stdcall_thunk_text_bridge: cannot create temp dir");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"subptr_text\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"SubPtr text bridge\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1, , SubPtr text\n"
        "\n"
        ".子程序 文本目标, 整数型\n"
        ".参数 s, 文本型\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 p, 子程序指针\n"
        "    p ＝ &文本目标\n"
        "    返回 (0)\n";
    Status status = w13b_write_project(
        directory, {{"配置.config.json", config},
                    {"代码/main.e.txt", body}});
    ast::Program program;
    if (status.ok()) status = w16_load_txt_probe(directory, program);
    codegen::ProgramObjectOptions options;
    auto generated =
        status.ok() ? codegen::generate_program_object(program, options)
                    : common::Result<codegen::ProgramObject>(status);
    remove_directory_tree(directory);
    if (!status.ok()) return status;
    if (!generated.ok()) return generated.status();
    const codegen::ProgramObject& object = generated.value();
    if (object.subptr_thunks.size() != 1) {
        return fail(
            "subptr_stdcall_thunk_text_bridge: thunk 数=" +
            std::to_string(object.subptr_thunks.size()) + "（期望 1）");
    }
    // 签名信息：文本形参位于外部帧偏移 0，且内外帧同为 4B。
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    std::size_t target_index = program.methods.size();
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        if (ast::string_at(program, program.methods[i].name) == "文本目标") {
            target_index = i;
        }
    }
    if (target_index == program.methods.size()) {
        return fail("subptr_stdcall_thunk_text_bridge: 目标方法缺失");
    }
    const codegen::SubPtrThunkInfo signature = codegen::subptr_thunk_info(
        program, layout.value(), program.methods[target_index]);
    if (!signature.supported || signature.external_bytes != 4u ||
        signature.text_param_offsets.size() != 1 ||
        signature.text_param_offsets[0] != 0u) {
        return fail(
            "subptr_stdcall_thunk_text_bridge: 文本形参签名/偏移不符");
    }

    auto parsed = parse_coff_object(object.object);
    if (!parsed.ok()) return parsed.status();
    const ParsedCoff& coff = parsed.value();
    const ParsedCoffSection* text = nullptr;
    for (const ParsedCoffSection& section : coff.sections) {
        if (section.name == ".text") text = &section;
    }
    if (text == nullptr) return fail("subptr_stdcall_thunk_text_bridge: 缺 .text");
    const codegen::ProgramMethodInfo& thunk = object.subptr_thunks.front();
    if (thunk.offset + thunk.size > text->data.size()) {
        return fail("subptr_stdcall_thunk_text_bridge: thunk 越界");
    }
    const auto thunk_has = [&](const std::vector<std::uint8_t>& marker) {
        const auto begin = text->data.begin() + thunk.offset;
        const auto end = begin + thunk.size;
        return std::search(begin, end, marker.begin(), marker.end()) != end;
    };
    // C91-1：转发帧 4B + 本地文本槽 4B；rep movsd 后对文本形参：
    //   mov eax,[esp]; call 复制 helper; mov [esp+4],eax;
    //   lea eax,[esp+4]; mov [esp],eax
    // （ECL §2.1：外部 char* 先复制成自有堆块，再以槽地址入帧）。
    if (!thunk_has({0x8B, 0x04, 0x24, 0xE8})) {
        return fail(
            "subptr_stdcall_thunk_text_bridge: 缺少文本指针复制 helper 调用");
    }
    if (!thunk_has({0x89, 0x44, 0x24, 0x04, 0x8D, 0x44, 0x24, 0x04, 0x89,
                    0x04, 0x24})) {
        return fail(
            "subptr_stdcall_thunk_text_bridge: 缺少槽地址桥接");
    }
    // 调用后按槽当前值释放：mov eax,[ebp-12]（slot base）+ push eax +
    // call _krnl_MFree + add esp,4。
    if (!thunk_has({0x8B, 0x45, 0xF4, 0x50, 0xE8})) {
        return fail(
            "subptr_stdcall_thunk_text_bridge: 缺少槽当前值释放序列");
    }
    if (!thunk_has({0x83, 0xC4, 0x04})) {
        return fail(
            "subptr_stdcall_thunk_text_bridge: 缺少 MFree 调用后栈平衡");
    }
    // 形参类型标记必须与 text_param_offsets 平行（文本 = 1）。
    if (signature.text_param_is_text.size() != 1 ||
        signature.text_param_is_text[0] == 0) {
        return fail(
            "subptr_stdcall_thunk_text_bridge: text_param_is_text 标记不符");
    }
    // 外部 stdcall 仍 ret 4（形参帧字节不变）。
    if (!thunk_has({0xC2, 0x04, 0x00})) {
        return fail("subptr_stdcall_thunk_text_bridge: thunk 尾声不符");
    }
    // W9：复制 helper 的 NULL 分支（外部传 NULL）在 push ebx/esi/edi 之前
    // 跳转，必须 `mov eax,econst; ret` 独立返回；不得落入非 NULL 路径的
    // pop edi/esi/ebx 序列（否则每次 NULL 调用多弹 12B，ESP 失衡）。
    {
        bool null_returns = false;
        for (std::size_t i = 0; i + 10 <= thunk.offset; ++i) {
            if (text->data[i] != 0xB8 || text->data[i + 5] != 0xC3) continue;
            if (text->data[i + 6] == 0x5F && text->data[i + 7] == 0x5E &&
                text->data[i + 8] == 0x5B &&
                text->data[i + 9] == 0xC3) {
                null_returns = true;
                break;
            }
        }
        if (!null_returns) {
            return fail(
                "subptr_stdcall_thunk_text_bridge: 复制 helper NULL 分支未"
                "独立返回（栈失衡）");
        }
    }
    return {};
}

// ---------- R13-1：N5 残余（Float/Long 混合分支、数组元素 ALL、compat） ----------
//
// 证据：docs/reference/n5-remaining-evidence.md §1（ECL p6a/p6b/p19/p6j/p6k）、
// §2（p7/p15 数组元素）、§3（p6-flag/p14 通用型返回寄存器）。


namespace {
constexpr std::uint32_t kR13Float = 0x80000501u;
constexpr std::uint32_t kR13Long = 0x80000401u;
constexpr std::uint32_t kR13Bool = 0x80000002u;
}  // namespace

// 直接调用选择推断（不发射）。失败时原样返回 Status，供“应报错”用例
// 断言 10084 文案；成功用例经 r13_infer_select 转成断言。
namespace {
common::Result<codegen::detail::SelectChooseInference> r13_infer_select_raw(
    ast::Program& program, ast::ExprId select_id,
    const codegen::UserMethodTable& table, bool choose) {
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::CodegenSharedCache shared;
    codegen::CodegenWorkspace workspace;
    const std::size_t slots = program.arena.exprs.size() + 1;
    workspace.expr_types.assign(slots, codegen::ValueType::Int);
    workspace.expr_stamp.assign(slots, 0);
    workspace.generation = 1;
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.shared_cache = &shared;
    options.workspace = &workspace;
    if (program.methods.size() < 2) {
        return common::Status::failure("r13_n5: 缺少可用于推断的方法");
    }
    codegen::detail::Context ctx(program, program.methods[1],
                                 layout.value(), options, nullptr);
    ctx.shared = &shared;
    ctx.workspace = &workspace;
    if (auto status = codegen::detail::build_layout(ctx); !status.ok()) {
        return common::Status::failure("r13_n5: 方法布局失败: " +
                                       status.to_string());
    }
    const ast::Expr* expr = ast::expr_at(program, select_id);
    if (expr == nullptr) {
        return common::Status::failure("r13_n5: 选择表达式无效");
    }
    return codegen::detail::infer_select_choose(ctx, *expr, 0, choose);
}
}  // namespace

// 直接调用选择推断（不发射），验证 R12-N5 §1.2 的静态类型规则。
namespace {
Status r13_infer_select(ast::Program& program, ast::ExprId select_id,
                        const codegen::UserMethodTable& table,
                        codegen::detail::SelectChooseInference& out,
                        std::uint32_t& type_code, bool choose = false) {
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::CodegenSharedCache shared;
    codegen::CodegenWorkspace workspace;
    const std::size_t slots = program.arena.exprs.size() + 1;
    workspace.expr_types.assign(slots, codegen::ValueType::Int);
    workspace.expr_stamp.assign(slots, 0);
    workspace.generation = 1;
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.shared_cache = &shared;
    options.workspace = &workspace;
    if (program.methods.size() < 2) {
        return fail("r13_n5: 缺少可用于推断的方法");
    }
    codegen::detail::Context ctx(program, program.methods[1],
                                 layout.value(), options, nullptr);
    ctx.shared = &shared;
    ctx.workspace = &workspace;
    if (auto status = codegen::detail::build_layout(ctx); !status.ok()) {
        return fail("r13_n5: 方法布局失败: " + status.to_string());
    }
    const ast::Expr* expr = ast::expr_at(program, select_id);
    if (expr == nullptr) return fail("r13_n5: 选择表达式无效");
    auto inferred = codegen::detail::infer_select_choose(ctx, *expr, 0, choose);
    if (!inferred.ok()) {
        return fail("r13_n5: 选择推断失败: " +
                    inferred.status().to_string());
    }
    auto code = codegen::detail::select_choose_type_code(ctx, *expr, 0);
    if (!code.ok()) {
        return fail("r13_n5: 选择类型码失败: " + code.status().to_string());
    }
    out = inferred.value();
    type_code = code.value();
    return {};
}
}  // namespace


// 静态推断：真 ALL + 数值 → Double（Int/Float/Long）；+Bool 保持 Bool；
// 纯 Float/Long 保持具体类型；662 按实参类型参与合并（p6h）。
Status test_r13_n5_select_inference() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t kIntVar = 0x25E00001u;
    const std::uint32_t kFloatVar = 0x25E00002u;
    const std::uint32_t kLongVar = 0x25E00003u;
    const std::uint32_t kBoolVar = 0x25E00004u;
    const std::uint32_t main_tag = 0x04E00001u;
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    const std::uint32_t local_begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kIntVar, kC95Int, "n"));
    program.vars.push_back(w17_var_decl(builder, kFloatVar, kR13Float, "f"));
    program.vars.push_back(w17_var_decl(builder, kLongVar, kR13Long, "l"));
    program.vars.push_back(w17_var_decl(builder, kBoolVar, kR13Bool, "b"));
    ast::Method main;
    main.name = builder.intern("_启动子程序");
    main.tag = main_tag;
    main.ret_type = kC95Int;
    main.locals = ast::Range{local_begin, 4};
    main.body = w17_block(builder, {});
    program.methods.push_back(main);
    const codegen::UserMethodTable table = w50_user_table(program);
    const ast::ExprId all_call = w50_user_call(builder, kC95Callee, 0, {});
    const auto make_select = [&](ast::ExprId a, ast::ExprId b) {
        return w50e_call_expr(builder, ast::RefKind::Core, 201u,
                              {w50b_bool_literal(builder, true), a, b});
    };
    struct Case {
        ast::ExprId select;
        codegen::ValueType type;
        std::uint32_t type_code;
        const char* name;
    };
    const Case cases[] = {
        {make_select(all_call, w17_variable(builder, kIntVar)),
         codegen::ValueType::Double, kC95Double, "all_int"},
        {make_select(all_call, w17_variable(builder, kFloatVar)),
         codegen::ValueType::Double, kC95Double, "all_float"},
        {make_select(all_call, w17_variable(builder, kLongVar)),
         codegen::ValueType::Double, kC95Double, "all_long"},
        {make_select(all_call, w17_variable(builder, kBoolVar)),
         codegen::ValueType::Bool, kR13Bool, "all_bool"},
        {make_select(w17_variable(builder, kFloatVar),
                     w17_variable(builder, kFloatVar)),
         codegen::ValueType::Float, kR13Float, "pure_float"},
        {make_select(w17_variable(builder, kLongVar),
                     w17_variable(builder, kLongVar)),
         codegen::ValueType::Long, kR13Long, "pure_long"},
        // ECL 662 静态内联成实参类型（p6h）：Long+Long 仍是 Long。
        {make_select(w50e_call_expr(builder, ast::RefKind::Core, 662u,
                                    {w17_variable(builder, kLongVar)}),
                     w17_variable(builder, kLongVar)),
         codegen::ValueType::Long, kR13Long, "clone_const_long"},
    };
    for (const Case& item : cases) {
        codegen::detail::SelectChooseInference inferred;
        std::uint32_t type_code = 0;
        if (auto status = r13_infer_select(program, item.select, table,
                                           inferred, type_code);
            !status.ok()) {
            return status;
        }
        if (inferred.type != item.type || type_code != item.type_code) {
            return fail(std::string("r13_n5_select_inference[") + item.name +
                        "]: type=" +
                        codegen::detail::value_type_label(inferred.type) +
                        " dt=0x" +
                        std::to_string(type_code));
        }
    }
    return {};
}

// 混合数值发射：ALL(文本) + Double 具体分支赋给 Double 局部。选中 ALL
// 后释放临时块（MFree）；dt 分派包含 0x80000601；不深拷贝（无 MMalloc）。
Status test_r13_n5_select_mixed_double_release() {
    const std::uint32_t kLocal = 0x25E01001u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kLocal, kC95Double, "d"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    const ast::ExprId select = w50e_call_expr(
        builder, ast::RefKind::Core, 201u,
        {w50b_bool_literal(builder, true),
         w50_user_call(builder, kC95Callee, 0, {}),
         w17_double_literal(builder, 3.5)});
    program.methods.push_back(c95_main(
        builder, {w17_assign(builder, w17_variable(builder, kLocal), select)},
        ast::Range{local_index, 1}));
    auto main = c95_generate(program, 1, {});
    if (!main.ok()) return main.status();
    const auto& code = main.value();
    if (!w25_has_u32(code, kC95Double) ||
        !w25_has_fixup(code, "_krnl_MReportError") ||
        !w25_has_fixup(code, "_krnl_MFree")) {
        return fail("r13_n5_select_mixed_double_release: 缺少 Double 分派/"
                    "错误检查/临时块释放");
    }
    if (w25_has_fixup(code, "_krnl_MMalloc")) {
        return fail("r13_n5_select_mixed_double_release: 数值选择不应深拷贝");
    }
    return {};
}

// 纯具体 Float/Long 选择：不进入 ALL 分派（无 MReportError），Float 无
// x87 double 转换（无 fnstcw）。
Status test_r13_n5_select_pure_float_long() {
    const std::uint32_t kFloatLocal = 0x25E02001u;
    const std::uint32_t kLongLocal = 0x25E02002u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kFloatLocal, kR13Float, "f"));
    program.vars.push_back(
        w17_var_decl(builder, kLongLocal, kR13Long, "l"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    const ast::ExprId float_select = w50e_call_expr(
        builder, ast::RefKind::Core, 201u,
        {w50b_bool_literal(builder, true),
         w17_variable(builder, kFloatLocal),
         w17_variable(builder, kFloatLocal)});
    const ast::ExprId long_select = w50e_call_expr(
        builder, ast::RefKind::Core, 201u,
        {w50b_bool_literal(builder, true),
         w17_variable(builder, kLongLocal),
         w17_variable(builder, kLongLocal)});
    program.methods.push_back(c95_main(
        builder,
        {w17_assign(builder, w17_variable(builder, kFloatLocal),
                    float_select),
         w17_assign(builder, w17_variable(builder, kLongLocal),
                    long_select)},
        ast::Range{local_index, 2}));
    auto main = c95_generate(program, 1, {});
    if (!main.ok()) return main.status();
    const auto& code = main.value();
    if (w25_has_fixup(code, "_krnl_MReportError")) {
        return fail("r13_n5_select_pure_float_long: 纯具体分支不应做 ALL 检查");
    }
    // fnstcw WORD PTR [esp] = D9 3C 24；纯 Float/Long 选择不经过 double。
    static const std::uint8_t kFnstcw[] = {0xD9, 0x3C, 0x24};
    if (std::search(code.code.begin(), code.code.end(), kFnstcw,
                    kFnstcw + 3) != code.code.end()) {
        return fail("r13_n5_select_pure_float_long: 不应有 x87 double 转换");
    }
    return {};
}

// ---------- R14-1：选择/多项选择 的 Date 混合 ALL ----------
//
// 证据 docs/reference/n5-remaining-evidence.md §1.2/§1.3（ECL p13）：
//   真 ALL + 具体 Date → 静态结果保持 Date（0x80000003）；选中 ALL 时
//   `cmp ecx,0x80000003; je; MReportError(5)` 后 EDX:EAX 8B 直取；
//   真 ALL + Double → 仍是 0x80000601；Date+Double（无 ALL）→ Double。


namespace {
constexpr std::uint32_t kR14Date = 0x80000003u;
}  // namespace

// `mov dword ptr [esp+8], imm32`：库命令通用型/省略形参的 MDATA dt 编码
// （probe p1/p3 的 `取运行时数据类型` 实参，ECL 同款 C7 44 24 08）。
namespace {
bool r14_has_mdata_dt(const codegen::GeneratedMethod& code,
                      std::uint32_t dt) {
    const std::uint8_t pattern[8] = {
        0xC7, 0x44, 0x24, 0x08,
        static_cast<std::uint8_t>(dt & 0xFFu),
        static_cast<std::uint8_t>((dt >> 8) & 0xFFu),
        static_cast<std::uint8_t>((dt >> 16) & 0xFFu),
        static_cast<std::uint8_t>((dt >> 24) & 0xFFu)};
    return std::search(code.code.begin(), code.code.end(), pattern,
                       pattern + 8) != code.code.end();
}
}  // namespace


// C23-5：纯具体 Float+Long 混合 `选择`/`多项选择`（无 ALL 分支）静态
// 归一为 Double；通用型消费点（`取运行时数据类型`）的静态 dt 是
// 0x80000601，且不做 ALL 分支的按 dt 分派（无 MReportError）。
// R23-R2 ECL OBJ 实测：tmp/r23-r2/probes/sel_fl、sel_vars，ECL/ecxx
// stdout 逐字节一致；本用例只做现状回归，不改 codegen。
Status test_c23_select_mixed_float_long() {
    constexpr std::uint32_t kFloatLocal = 0x25E04001u;
    constexpr std::uint32_t kLongLocal = 0x25E04002u;
    constexpr std::uint32_t kIntLocal = 0x25E04003u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kFloatLocal, kR13Float, "f"));
    program.vars.push_back(
        w17_var_decl(builder, kLongLocal, kR13Long, "l"));
    program.vars.push_back(
        w17_var_decl(builder, kIntLocal, kC95Int, "d"));
    const ast::ExprId select = w50e_call_expr(
        builder, ast::RefKind::Core, 201u,
        {w50b_bool_literal(builder, true),
         w17_variable(builder, kFloatLocal),
         w17_variable(builder, kLongLocal)});
    const ast::ExprId choose = w50e_call_expr(
        builder, ast::RefKind::Core, 202u,
        {w17_int_literal(builder, 1),
         w17_variable(builder, kFloatLocal),
         w17_variable(builder, kLongLocal)});
    program.methods.push_back(c95_main(
        builder,
        {w17_assign(builder, w17_variable(builder, kIntLocal),
                    w50e_call_expr(builder, ast::RefKind::Core, 671u,
                                   {select})),
         w17_assign(builder, w17_variable(builder, kIntLocal),
                    w50e_call_expr(builder, ast::RefKind::Core, 671u,
                                   {choose}))},
        ast::Range{local_index, 3}));
    const codegen::UserMethodTable table = w50_user_table(program);

    struct Case {
        ast::ExprId expr;
        bool choose;
        const char* name;
    };
    const Case cases[] = {
        {select, false, "select"},
        {choose, true, "choose"},
    };
    for (const Case& item : cases) {
        codegen::detail::SelectChooseInference inferred;
        std::uint32_t type_code = 0;
        if (auto status = r13_infer_select(program, item.expr, table,
                                           inferred, type_code, item.choose);
            !status.ok()) {
            return status;
        }
        if (inferred.type != codegen::ValueType::Double) {
            return fail(std::string("c23_select_mixed_float_long[") +
                        item.name + "]: type=" +
                        codegen::detail::value_type_label(inferred.type) +
                        "（应为 Double）");
        }
        // T47 ECL p7b：纯具体分支静态 dt = 实际共同类型（Float+Long→Double）。
        if (type_code != kC95Double) {
            return fail(std::string("c23_select_mixed_float_long[") +
                        item.name + "]: type_code=" +
                        std::to_string(type_code));
        }
    }

    auto main = c95_generate(program, 1, {});
    if (!main.ok()) return main.status();
    // `取运行时数据类型(选择(...))` 的 MDATA 静态 dt = 0x80000601。
    if (!r14_has_mdata_dt(main.value(), kC95Double)) {
        return fail("c23_select_mixed_float_long: 缺少 Double dt 0x80000601");
    }
    if (w25_has_fixup(main.value(), "_krnl_MReportError")) {
        return fail("c23_select_mixed_float_long: 纯具体分支不应做 ALL 分派");
    }
    return {};
}

// 静态推断：真 ALL + Date 变量 → type=Double 但类型码保持 kDtDate；
// 真 ALL + Double 变量 → kDtDouble；纯 Date+Date（无 ALL）→ kDtDate
// （R14-1b，ECL b5/b8 实测）；多项选择同规则。
// Date+Double（无 ALL）在 ECL 是 10084，单独由 r14_date2_mixed_10084 覆盖。
Status test_r14_date_select_inference() {
    constexpr std::uint32_t kDateVar = 0x25F00001u;
    constexpr std::uint32_t kDoubleVar = 0x25F00002u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    const std::uint32_t local_begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kDateVar, kR14Date, "d"));
    program.vars.push_back(
        w17_var_decl(builder, kDoubleVar, kC95Double, "x"));
    ast::Method main;
    main.name = builder.intern("_启动子程序");
    main.tag = kC95Main;
    main.ret_type = kC95Int;
    main.locals = ast::Range{local_begin, 2};
    main.body = w17_block(builder, {});
    program.methods.push_back(main);
    const codegen::UserMethodTable table = w50_user_table(program);
    const ast::ExprId all_call = w50_user_call(builder, kC95Callee, 0, {});
    const auto make_select = [&](ast::ExprId a, ast::ExprId b) {
        return w50e_call_expr(builder, ast::RefKind::Core, 201u,
                              {w50b_bool_literal(builder, true), a, b});
    };
    const ast::ExprId date_var = w17_variable(builder, kDateVar);
    const ast::ExprId double_var = w17_variable(builder, kDoubleVar);
    struct Case {
        ast::ExprId expr;
        codegen::ValueType type;
        std::uint32_t type_code;
        const char* name;
        bool choose;
    };
    const Case cases[] = {
        {make_select(all_call, date_var), codegen::ValueType::Double,
         kR14Date, "all_date", false},
        {make_select(all_call, double_var), codegen::ValueType::Double,
         kC95Double, "all_double", false},
        {make_select(date_var, date_var), codegen::ValueType::Double,
         kR14Date, "date_date_no_all", false},
        {w50e_call_expr(builder, ast::RefKind::Core, 202u,
                        {w17_int_literal(builder, 1), all_call, date_var,
                         date_var}),
         codegen::ValueType::Double, kR14Date, "choose_all_date", true},
    };
    for (const Case& item : cases) {
        codegen::detail::SelectChooseInference inferred;
        std::uint32_t type_code = 0;
        if (auto status = r13_infer_select(program, item.expr, table,
                                           inferred, type_code, item.choose);
            !status.ok()) {
            return status;
        }
        if (inferred.type != item.type || type_code != item.type_code) {
            return fail(std::string("r14_date_select_inference[") + item.name +
                        "]: type=" +
                        codegen::detail::value_type_label(inferred.type) +
                        " dt=0x" + std::to_string(type_code));
        }
        if (item.type_code == kR14Date &&
            inferred.result_type_code != kR14Date) {
            return fail(std::string("r14_date_select_inference[") + item.name +
                        "]: 混合结果未保留 kDtDate");
        }
    }
    return {};
}

// 发��：ALL(Date ALL) + Date 具体分支 → 选中点 `cmp ecx,0x80000003`，
// 不进入 Double 数值分派（无 0x80000601）；owned ALL 临时块释放。
Status test_r14_date_select_emit() {
    constexpr std::uint32_t kDateLocal = 0x25F01001u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kDateLocal, kR14Date, "d"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    const ast::ExprId select = w50e_call_expr(
        builder, ast::RefKind::Core, 201u,
        {w50b_bool_literal(builder, true),
         w50_user_call(builder, kC95Callee, 0, {}),
         w17_variable(builder, kDateLocal)});
    program.methods.push_back(c95_main(
        builder,
        {w17_assign(builder, w17_variable(builder, kDateLocal), select)},
        ast::Range{local_index, 1}));
    auto main = c95_generate(program, 1, {});
    if (!main.ok()) return main.status();
    const auto& code = main.value();
    if (!w25_has_u32(code, kR14Date) ||
        !w25_has_fixup(code, "_krnl_MReportError")) {
        return fail("r14_date_select_emit: 缺少 Date dt 检查");
    }
    if (w25_has_u32(code, kC95Double)) {
        return fail("r14_date_select_emit: Date 结果不应走 Double 分派");
    }
    if (w25_has_fixup(code, "_krnl_MMalloc")) {
        return fail("r14_date_select_emit: Date 选择不应深拷贝");
    }
    if (!w25_has_fixup(code, "_krnl_MFree")) {
        return fail("r14_date_select_emit: 缺少 ALL 临时块释放");
    }
    return {};
}

// 多项选择同位同步：ALL + 两个 Date 分支 → kDtDate 检查、无 Double 分派、
// 释放 ALL 临时块。
Status test_r14_date_choose_emit() {
    constexpr std::uint32_t kDateLocal = 0x25F02001u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kDateLocal, kR14Date, "d"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    const ast::ExprId choose = w50e_call_expr(
        builder, ast::RefKind::Core, 202u,
        {w17_int_literal(builder, 1),
         w50_user_call(builder, kC95Callee, 0, {}),
         w17_variable(builder, kDateLocal),
         w17_variable(builder, kDateLocal)});
    program.methods.push_back(c95_main(
        builder,
        {w17_assign(builder, w17_variable(builder, kDateLocal), choose)},
        ast::Range{local_index, 1}));
    auto main = c95_generate(program, 1, {});
    if (!main.ok()) return main.status();
    const auto& code = main.value();
    if (!w25_has_u32(code, kR14Date) ||
        !w25_has_fixup(code, "_krnl_MReportError")) {
        return fail("r14_date_choose_emit: 缺少 Date dt 检查");
    }
    if (w25_has_u32(code, kC95Double)) {
        return fail("r14_date_choose_emit: Date 结果不应走 Double 分派");
    }
    if (!w25_has_fixup(code, "_krnl_MFree")) {
        return fail("r14_date_choose_emit: 缺少 ALL 临时块释放");
    }
    return {};
}

// `取运行时数据类型(选择(...))` 的通用型实参 MDATA dt = kDtDate（不能被
// ValueType::Double 归一成 0x80000601）。
Status test_r14_date_runtime_type_dt() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kDateLocal = 0x25F03001u;
    constexpr std::uint32_t kIntLocal = 0x25F03002u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kDateLocal, kR14Date, "d"));
    program.vars.push_back(w17_var_decl(builder, kIntLocal, kC95Int, "n"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    const ast::ExprId select = w50e_call_expr(
        builder, ast::RefKind::Core, 201u,
        {w50b_bool_literal(builder, true),
         w50_user_call(builder, kC95Callee, 0, {}),
         w17_variable(builder, kDateLocal)});
    const ast::ExprId runtime_type = w50e_call_expr(
        builder, ast::RefKind::Core, 671u, {select});
    program.methods.push_back(c95_main(
        builder,
        {w17_assign(builder, w17_variable(builder, kIntLocal),
                    runtime_type)},
        ast::Range{local_index, 2}));
    auto main = c95_generate(program, 1, {});
    if (!main.ok()) return main.status();
    const auto& code = main.value();
    if (!r14_has_mdata_dt(code, kR14Date)) {
        return fail("r14_date_runtime_type_dt: MDATA dt 不是 kDtDate");
    }
    if (r14_has_mdata_dt(code, kC95Double)) {
        return fail("r14_date_runtime_type_dt: Date 被归一成 Double");
    }
    return {};
}

// ---------- R14-1b：Date 的两个剩余缺口 ----------
//
// 证据 tmp/r14-1b（ECL 1.2.5.7）：
//   a1-a9/a11：Date 与 Double/Int/Float/Long 任意顺序混合（含多项选择）
//   都报 10084；a10 证明不可达子程序不报错（ecxx prune 天然一致）。
//   b1-b4/b6/b7：纯 Int+Int / Double+Double / Text+Text / Bool+Bool 的静态
//   dt 依次是 0x80000301/0x80000601/0x80000004/0x80000002，ecxx 旧行为
//   （kDtAll → actual_dt）已一致；b5/b8：纯 Date+Date = 0x80000003。

// Date 与任何非 Date 具体分支（Double/Int/Float/Long）混合 → 10084；
// 分支顺序无关，多项选择同规则。
Status test_r14_date2_mixed_10084() {
    constexpr std::uint32_t kDateVar = 0x25F10001u;
    constexpr std::uint32_t kDoubleVar = 0x25F10002u;
    constexpr std::uint32_t kIntVar = 0x25F10003u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    const std::uint32_t local_begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kDateVar, kR14Date, "d"));
    program.vars.push_back(
        w17_var_decl(builder, kDoubleVar, kC95Double, "x"));
    program.vars.push_back(w17_var_decl(builder, kIntVar, kC95Int, "n"));
    program.methods.push_back(
        c95_main(builder, {}, ast::Range{local_begin, 3}));
    const codegen::UserMethodTable table = w50_user_table(program);
    const ast::ExprId date_var = w17_variable(builder, kDateVar);
    const ast::ExprId double_var = w17_variable(builder, kDoubleVar);
    const ast::ExprId int_var = w17_variable(builder, kIntVar);
    // B100 R3 Q4：常量选择器只检查选中分支（ECL 1.2.5.7），Date 混合规则
    // 只对**非常量**选择器生效，因此这里用整数变量做条件/索引（不可折叠）。
    const ast::ExprId index = w17_variable(builder, kIntVar);
    const auto select = [&](ast::ExprId a, ast::ExprId b) {
        return w50e_call_expr(builder, ast::RefKind::Core, 201u,
                              {int_var, a, b});
    };
    const auto choose = [&](ast::ExprId a, ast::ExprId b) {
        return w50e_call_expr(builder, ast::RefKind::Core, 202u,
                              {index, a, b});
    };
    struct Case {
        ast::ExprId expr;
        bool choose;
        const char* name;
    };
    const Case cases[] = {
        {select(date_var, double_var), false, "select_date_double"},
        {select(double_var, date_var), false, "select_double_date"},
        {select(date_var, int_var), false, "select_date_int"},
        {select(int_var, date_var), false, "select_int_date"},
        {choose(date_var, double_var), true, "choose_date_double"},
        {choose(double_var, date_var), true, "choose_double_date"},
        {choose(date_var, int_var), true, "choose_date_int"},
    };
    for (const Case& item : cases) {
        auto inferred = r13_infer_select_raw(program, item.expr, table,
                                             item.choose);
        if (inferred.ok()) {
            return fail(std::string("r14_date2_mixed_10084[") + item.name +
                        "]: 应报 10084 但推断成功");
        }
        if (inferred.status().to_string().find("10084") == std::string::npos) {
            return fail(std::string("r14_date2_mixed_10084[") + item.name +
                        "]: 诊断不是 10084: " +
                        inferred.status().to_string());
        }
    }
    return {};
}

// 纯具体分支静态类型：T47 ECL p7/p7b 实测 dt = 实际共同类型
// （Int/Double/Text/Bool），Date+Date 保留 kDtDate。
Status test_r14_date2_pure_dt() {
    constexpr std::uint32_t kDateVar = 0x25F11001u;
    constexpr std::uint32_t kDoubleVar = 0x25F11002u;
    constexpr std::uint32_t kIntVar = 0x25F11003u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    const std::uint32_t local_begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kDateVar, kR14Date, "d"));
    program.vars.push_back(
        w17_var_decl(builder, kDoubleVar, kC95Double, "x"));
    program.vars.push_back(w17_var_decl(builder, kIntVar, kC95Int, "n"));
    program.methods.push_back(
        c95_main(builder, {}, ast::Range{local_begin, 3}));
    const codegen::UserMethodTable table = w50_user_table(program);
    const ast::ExprId date_var = w17_variable(builder, kDateVar);
    const ast::ExprId double_var = w17_variable(builder, kDoubleVar);
    const ast::ExprId int_var = w17_variable(builder, kIntVar);
    const ast::ExprId index = w17_int_literal(builder, 1);
    const ast::ExprId text_a = w25_text_literal(builder, "a");
    const ast::ExprId text_b = w25_text_literal(builder, "b");
    const ast::ExprId bool_a = w50b_bool_literal(builder, true);
    const ast::ExprId bool_b = w50b_bool_literal(builder, false);
    const auto select = [&](ast::ExprId a, ast::ExprId b) {
        return w50e_call_expr(builder, ast::RefKind::Core, 201u,
                              {w50b_bool_literal(builder, true), a, b});
    };
    const auto choose = [&](ast::ExprId a, ast::ExprId b) {
        return w50e_call_expr(builder, ast::RefKind::Core, 202u,
                              {index, a, b});
    };
    struct Case {
        ast::ExprId expr;
        codegen::ValueType type;
        std::uint32_t type_code;
        bool choose;
        const char* name;
    };
    const Case cases[] = {
        {select(date_var, date_var), codegen::ValueType::Double, kR14Date,
         false, "select_date_date"},
        {choose(date_var, date_var), codegen::ValueType::Double, kR14Date,
         true, "choose_date_date"},
        {select(int_var, int_var), codegen::ValueType::Int, 0x80000301u,
         false, "select_int_int"},
        {select(double_var, double_var), codegen::ValueType::Double,
         kC95Double, false, "select_double_double"},
        {select(text_a, text_b), codegen::ValueType::Text, kC95Text, false,
         "select_text_text"},
        {select(bool_a, bool_b), codegen::ValueType::Bool, kR13Bool, false,
         "select_bool_bool"},
        {choose(int_var, int_var), codegen::ValueType::Int, 0x80000301u, true,
         "choose_int_int"},
    };
    for (const Case& item : cases) {
        codegen::detail::SelectChooseInference inferred;
        std::uint32_t type_code = 0;
        if (auto status = r13_infer_select(program, item.expr, table, inferred,
                                           type_code, item.choose);
            !status.ok()) {
            return status;
        }
        if (inferred.type != item.type || type_code != item.type_code) {
            return fail(std::string("r14_date2_pure_dt[") + item.name +
                        "]: type=" +
                        codegen::detail::value_type_label(inferred.type) +
                        " dt=0x" + std::to_string(type_code));
        }
    }
    return {};
}

// `取运行时数据类型(选择(true, d, d))` / 多项选择的通用型实参 MDATA dt
// 必须是 kDtDate（旧实现因 kDtAll 归一成 0x80000601）。
Status test_r14_date2_pure_runtime_dt() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kDateLocal = 0x25F12001u;
    constexpr std::uint32_t kIntLocal = 0x25F12002u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kDateLocal, kR14Date, "d"));
    program.vars.push_back(w17_var_decl(builder, kIntLocal, kC95Int, "n"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    const ast::ExprId date_var = w17_variable(builder, kDateLocal);
    const ast::ExprId select = w50e_call_expr(
        builder, ast::RefKind::Core, 201u,
        {w50b_bool_literal(builder, true), date_var, date_var});
    const ast::ExprId choose = w50e_call_expr(
        builder, ast::RefKind::Core, 202u,
        {w17_int_literal(builder, 1), date_var, date_var});
    const ast::ExprId select_dt = w50e_call_expr(
        builder, ast::RefKind::Core, 671u, {select});
    const ast::ExprId choose_dt = w50e_call_expr(
        builder, ast::RefKind::Core, 671u, {choose});
    program.methods.push_back(c95_main(
        builder,
        {w17_assign(builder, w17_variable(builder, kIntLocal), select_dt),
         w17_assign(builder, w17_variable(builder, kIntLocal), choose_dt)},
        ast::Range{local_index, 2}));
    auto main = c95_generate(program, 1, {});
    if (!main.ok()) return main.status();
    const auto& code = main.value();
    if (!r14_has_mdata_dt(code, kR14Date)) {
        return fail("r14_date2_pure_runtime_dt: MDATA dt 不是 kDtDate");
    }
    if (r14_has_mdata_dt(code, kC95Double)) {
        return fail("r14_date2_pure_runtime_dt: Date 被归一成 Double");
    }
    return {};
}

// ---------- B26：日期字面量在通用型消费点的 dt ----------
//
// 证据 docs/reference/b26-copy-epk-const.md §3.2/§4.1：ECL 的日期字面量
// `[Y年M月D日H时M分S秒]` 运行期 dt 就是 0x80000003；旧实现
// expression_type_code 把它落成 kDtInt/kDtDouble。

// `取运行时数据类型([日期字面量])` 的通用型实参 MDATA dt = kDtDate。
Status test_r26_date_literal_runtime_type_dt() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过。
    }
    constexpr std::uint32_t kIntLocal = 0x2A26A001u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kIntLocal, kC95Int, "n"));
    const ast::ExprId runtime_type = w50e_call_expr(
        builder, ast::RefKind::Core, 671u,
        {n5b_date_literal(builder, 43832.127835648149)});
    program.methods.push_back(c95_main(
        builder,
        {w17_assign(builder, w17_variable(builder, kIntLocal), runtime_type)},
        ast::Range{local_index, 1}));
    auto main = c95_generate(program, 0, {});
    if (!main.ok()) return main.status();
    if (!r14_has_mdata_dt(main.value(), kR14Date)) {
        return fail("r26_date_literal_runtime_type_dt: MDATA dt 不是 kDtDate");
    }
    if (r14_has_mdata_dt(main.value(), kC95Double)) {
        return fail("r26_date_literal_runtime_type_dt: 日期被归一成 Double");
    }
    return {};
}

// `选择(k, [日期], [日期])`：纯具体 Date+Date 静态结果 dt = kDtDate；
// 混合 ALL + 日期字面量分支时选中点 `cmp ecx,0x80000003`，不进入 Double
// 数值分派。
Status test_r26_select_date_literal_dt() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过。
    }
    constexpr std::uint32_t kDateLocal = 0x2A26B001u;
    constexpr std::uint32_t kIntLocal = 0x2A26B002u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    const std::uint32_t local_begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kDateLocal, kR14Date, "d"));
    program.vars.push_back(w17_var_decl(builder, kIntLocal, kC95Int, "n"));
    const ast::ExprId pure_select = w50e_call_expr(
        builder, ast::RefKind::Core, 201u,
        {w50b_bool_literal(builder, true),
         n5b_date_literal(builder, 43832.127835648149),
         n5b_date_literal(builder, 43832.127835648149)});
    const ast::ExprId all_select = w50e_call_expr(
        builder, ast::RefKind::Core, 201u,
        {w50b_bool_literal(builder, true),
         w50_user_call(builder, kC95Callee, 0, {}),
         n5b_date_literal(builder, 43832.127835648149)});
    const ast::ExprId pure_dt = w50e_call_expr(
        builder, ast::RefKind::Core, 671u, {pure_select});
    const ast::ExprId all_dt = w50e_call_expr(
        builder, ast::RefKind::Core, 671u, {all_select});
    program.methods.push_back(c95_main(
        builder,
        {w17_assign(builder, w17_variable(builder, kDateLocal), pure_select),
         w17_assign(builder, w17_variable(builder, kIntLocal), pure_dt),
         w17_assign(builder, w17_variable(builder, kIntLocal), all_dt)},
        ast::Range{local_begin, 2}));
    const codegen::UserMethodTable table = w50_user_table(program);

    struct Case {
        ast::ExprId expr;
        const char* name;
    };
    const Case cases[] = {
        {pure_select, "pure"},
        {all_select, "all"},
    };
    for (const Case& item : cases) {
        codegen::detail::SelectChooseInference inferred;
        std::uint32_t type_code = 0;
        if (auto status = r13_infer_select(program, item.expr, table, inferred,
                                           type_code, false);
            !status.ok()) {
            return status;
        }
        if (inferred.type != codegen::ValueType::Double ||
            inferred.result_type_code != kR14Date || type_code != kR14Date) {
            return fail(
                std::string("r26_select_date_literal_dt[") + item.name +
                "]: type=" +
                codegen::detail::value_type_label(inferred.type) + " dt=0x" +
                std::to_string(type_code) + " result=0x" +
                std::to_string(inferred.result_type_code));
        }
    }

    auto main = c95_generate(program, 1, {});
    if (!main.ok()) return main.status();
    const auto& code = main.value();
    // ALL + 日期字面量分支：选中点按 kDtDate 校验（cmp ecx,0x80000003）。
    if (!w25_has_fixup(code, "_krnl_MReportError") ||
        !w25_has_u32(code, kR14Date)) {
        return fail("r26_select_date_literal_dt: 缺少 Date dt 检查");
    }
    if (w25_has_u32(code, kC95Double) ||
        r14_has_mdata_dt(code, kC95Double)) {
        return fail("r26_select_date_literal_dt: 日期结果不应走 Double 分派");
    }
    if (!r14_has_mdata_dt(code, kR14Date)) {
        return fail("r26_select_date_literal_dt: MDATA dt 不是 kDtDate");
    }
    return {};
}

// ---------- R14-2：窄整数转换作表达式 + 窄变量/形参/返回值截断 ----------
//
// 证据 docs/reference/narrow-int-expr-evidence.md §3/§4/§6：
//   到字节(629)/到短整数(630) 只写返回槽低 8/16 位；表达式按 Int 建模，
//   Int 消费点零扩展（and eax,0xff）/符号扩展（movsx eax,ax）；字节型
//   变量/形参/返回 0..255（无符号），短整数 -32768..32767（有符号）。


namespace {
constexpr std::uint32_t kR14NarrowByte = 0x80000101u;
constexpr std::uint32_t kR14NarrowShort = 0x80000201u;
constexpr std::uint32_t kR14NarrowInt = 0x80000301u;
}  // namespace

// `and eax,0xff`（imm32 组：81 E0 FF 00 00 00）。
namespace {
const std::vector<std::uint8_t> kR14AndEaxFF = {0x81, 0xE0, 0xFF,
                                                0x00, 0x00, 0x00};
}  // namespace
// `movsx eax,ax`（0F BF C0，ECL 的 cwde 等价）。
namespace {
const std::vector<std::uint8_t> kR14MovsxEaxAx = {0x0F, 0xBF, 0xC0};
}  // namespace

namespace {
bool r14_has_bytes(const codegen::GeneratedMethod& code,
                   const std::vector<std::uint8_t>& pattern) {
    return std::search(code.code.begin(), code.code.end(), pattern.begin(),
                       pattern.end()) != code.code.end();
}
}  // namespace

namespace {
std::size_t r14_count_bytes(const codegen::GeneratedMethod& code,
                            const std::vector<std::uint8_t>& pattern) {
    std::size_t count = 0;
    auto it = code.code.begin();
    while ((it = std::search(it, code.code.end(), pattern.begin(),
                             pattern.end())) != code.code.end()) {
        ++count;
        it += pattern.size();
    }
    return count;
}
}  // namespace


// 到字节/到短整数 作表达式：可用、调用静态库实体、返回值物化归一化
// （Byte → and eax,0xff；Short → movsx eax,ax）。
Status test_r14_narrow_expr_byte_short() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln：跳过。
    }
    constexpr std::uint32_t kIntLocal = 0x25F20001u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kIntLocal, kR14NarrowInt, "n"));
    const ast::ExprId to_byte = w50e_call_expr(
        builder, ast::RefKind::Core, 629u,
        {w17_int_literal(builder, -1)});
    const ast::ExprId to_short = w50e_call_expr(
        builder, ast::RefKind::Core, 630u,
        {w17_int_literal(builder, -1)});
    program.methods.push_back(c95_main(
        builder,
        {w17_assign(builder, w17_variable(builder, kIntLocal), to_byte),
         w17_assign(builder, w17_variable(builder, kIntLocal), to_short)},
        ast::Range{local_index, 1}));
    auto main = c95_generate(program, 0, {});
    if (!main.ok()) return main.status();
    const auto& code = main.value();
    if (!w25_has_fixup(code, "_krnln_fnToByte") ||
        !w25_has_fixup(code, "_krnln_fnToShort")) {
        return fail("r14_narrow_expr_byte_short: 缺少 ToByte/ToShort 调用");
    }
    if (r14_count_bytes(code, kR14AndEaxFF) < 1) {
        return fail("r14_narrow_expr_byte_short: 到字节返回未零扩展");
    }
    if (r14_count_bytes(code, kR14MovsxEaxAx) < 1) {
        return fail("r14_narrow_expr_byte_short: 到短整数返回未符号扩展");
    }
    return {};
}

// 通用型/省略实参的 MDATA 静态 dt：到字节/到短整数 与字节/短整数变量
// 必须写真实类型码（0x80000101/0x80000201），不能退化成 Int。
Status test_r14_narrow_runtime_type_dt() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kByteLocal = 0x25F21001u;
    constexpr std::uint32_t kShortLocal = 0x25F21002u;
    constexpr std::uint32_t kIntLocal = 0x25F21003u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kByteLocal, kR14NarrowByte, "b"));
    program.vars.push_back(
        w17_var_decl(builder, kShortLocal, kR14NarrowShort, "s"));
    program.vars.push_back(
        w17_var_decl(builder, kIntLocal, kR14NarrowInt, "n"));
    const auto runtime_type = [&](ast::ExprId arg) {
        return w50e_call_expr(builder, ast::RefKind::Core, 671u, {arg});
    };
    const ast::ExprId to_byte = w50e_call_expr(
        builder, ast::RefKind::Core, 629u,
        {w17_int_literal(builder, -1)});
    const ast::ExprId to_short = w50e_call_expr(
        builder, ast::RefKind::Core, 630u,
        {w17_int_literal(builder, -1)});
    program.methods.push_back(c95_main(
        builder,
        {w17_assign(builder, w17_variable(builder, kByteLocal),
                    w17_int_literal(builder, 300)),
         w17_assign(builder, w17_variable(builder, kShortLocal),
                    w17_int_literal(builder, 70000)),
         w17_assign(builder, w17_variable(builder, kIntLocal),
                    runtime_type(w17_variable(builder, kByteLocal))),
         w17_assign(builder, w17_variable(builder, kIntLocal),
                    runtime_type(w17_variable(builder, kShortLocal))),
         w17_assign(builder, w17_variable(builder, kIntLocal),
                    runtime_type(to_byte)),
         w17_assign(builder, w17_variable(builder, kIntLocal),
                    runtime_type(to_short))},
        ast::Range{local_index, 3}));
    auto main = c95_generate(program, 0, {});
    if (!main.ok()) return main.status();
    const auto& code = main.value();
    if (!r14_has_mdata_dt(code, kR14NarrowByte)) {
        return fail("r14_narrow_runtime_type_dt: 缺少 Byte MDATA dt");
    }
    if (!r14_has_mdata_dt(code, kR14NarrowShort)) {
        return fail("r14_narrow_runtime_type_dt: 缺少 Short MDATA dt");
    }
    return {};
}

// 窄局部变量赋值截断与读回扩展：b=300 → 44、s=70000 → 4464；
// 读回按 1B 零扩展 / 2B 符号扩展。
Status test_r14_narrow_var_truncate() {
    constexpr std::uint32_t kByteLocal = 0x25F22001u;
    constexpr std::uint32_t kShortLocal = 0x25F22002u;
    constexpr std::uint32_t kIntLocal = 0x25F22003u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kByteLocal, kR14NarrowByte, "b"));
    program.vars.push_back(
        w17_var_decl(builder, kShortLocal, kR14NarrowShort, "s"));
    program.vars.push_back(
        w17_var_decl(builder, kIntLocal, kR14NarrowInt, "n"));
    program.methods.push_back(c95_main(
        builder,
        {w17_assign(builder, w17_variable(builder, kByteLocal),
                    w17_int_literal(builder, 300)),
         w17_assign(builder, w17_variable(builder, kShortLocal),
                    w17_int_literal(builder, 70000)),
         w17_assign(builder, w17_variable(builder, kIntLocal),
                    w17_variable(builder, kByteLocal)),
         w17_assign(builder, w17_variable(builder, kIntLocal),
                    w17_variable(builder, kShortLocal))},
        ast::Range{local_index, 3}));
    auto main = c95_generate(program, 0, {});
    if (!main.ok()) return main.status();
    const auto& code = main.value();
    if (r14_count_bytes(code, kR14AndEaxFF) < 1) {
        return fail("r14_narrow_var_truncate: 字节变量赋值未截断");
    }
    if (r14_count_bytes(code, kR14MovsxEaxAx) < 1) {
        return fail("r14_narrow_var_truncate: 短整数变量赋值未归一化");
    }
    if (!r14_has_bytes(code, {0x0F, 0xB6, 0x45})) {
        return fail("r14_narrow_var_truncate: 字节变量未按 1B 零扩展读");
    }
    if (!r14_has_bytes(code, {0x0F, 0xBF, 0x45})) {
        return fail("r14_narrow_var_truncate: 短整数变量未按 2B 符号扩展读");
    }
    return {};
}

// 全局/程序集成员窄变量：写入截断/扩展，读取按宽度扩展（绝对地址）。
Status test_r14_narrow_global_truncate() {
    constexpr std::uint32_t kByteGlobal = 0x25F23001u;
    constexpr std::uint32_t kShortGlobal = 0x25F23002u;
    constexpr std::uint32_t kIntLocal = 0x25F23003u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.vars.push_back(
        w17_var_decl(builder, kByteGlobal, kR14NarrowByte, "gb"));
    program.vars.push_back(
        w17_var_decl(builder, kShortGlobal, kR14NarrowShort, "gs"));
    program.globals = ast::Range{0, 2};
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kIntLocal, kR14NarrowInt, "n"));
    program.methods.push_back(c95_main(
        builder,
        {w17_assign(builder, w17_variable(builder, kByteGlobal),
                    w17_int_literal(builder, 300)),
         w17_assign(builder, w17_variable(builder, kShortGlobal),
                    w17_int_literal(builder, 70000)),
         w17_assign(builder, w17_variable(builder, kIntLocal),
                    w17_variable(builder, kByteGlobal)),
         w17_assign(builder, w17_variable(builder, kIntLocal),
                    w17_variable(builder, kShortGlobal))},
        ast::Range{local_index, 1}));
    auto main = c95_generate(program, 0, {});
    if (!main.ok()) return main.status();
    const auto& code = main.value();
    if (r14_count_bytes(code, kR14AndEaxFF) < 1) {
        return fail("r14_narrow_global_truncate: 全局字节赋值未截断");
    }
    if (r14_count_bytes(code, kR14MovsxEaxAx) < 1) {
        return fail("r14_narrow_global_truncate: 全局短整数赋值未归一化");
    }
    if (!r14_has_bytes(code, {0x0F, 0xB6, 0x02})) {
        return fail("r14_narrow_global_truncate: 全局字节未按 1B 零扩展读");
    }
    if (!r14_has_bytes(code, {0x0F, 0xBF, 0x02})) {
        return fail("r14_narrow_global_truncate: 全局短整数未按 2B 符号扩展读");
    }
    return {};
}

// 用户方法窄形参/窄返回：调用方传参前与消费返回值时归一化；被调方读
// 窄槽时按 1B/2B 扩展。
Status test_r14_narrow_user_param_return() {
    constexpr std::uint32_t kByteParam = 0x25F24001u;
    constexpr std::uint32_t kShortParam = 0x25F24002u;
    constexpr std::uint32_t kIntLocal = 0x25F24003u;
    constexpr std::uint32_t kCallee = 0x04F24001u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.vars.push_back(w50_param(builder, kByteParam, kR14NarrowByte, "b"));
    program.vars.push_back(
        w50_param(builder, kShortParam, kR14NarrowShort, "s"));
    ast::Method callee;
    callee.name = builder.intern("取窄值");
    callee.tag = kCallee;
    callee.ret_type = kR14NarrowByte;
    callee.params = ast::Range{0, 2};
    callee.body = w17_block(
        builder,
        {w17_return(builder,
                    w17_binary(builder, 19,
                               w17_variable(builder, kByteParam),
                               w17_variable(builder, kShortParam)))});
    program.methods.push_back(callee);
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kIntLocal, kR14NarrowInt, "n"));
    const ast::ExprId call = w50_user_call(
        builder, kCallee, 0,
        {w17_int_literal(builder, 300), w17_int_literal(builder, 70000)});
    program.methods.push_back(c95_main(
        builder,
        {w17_assign(builder, w17_variable(builder, kIntLocal), call)},
        ast::Range{local_index, 1}));

    auto callee_code = c95_generate(program, 0, {});
    if (!callee_code.ok()) return callee_code.status();
    if (!r14_has_bytes(callee_code.value(), {0x0F, 0xB6, 0x45})) {
        return fail("r14_narrow_user_param_return: 被调方未按 1B 读字节形参");
    }
    if (!r14_has_bytes(callee_code.value(), {0x0F, 0xBF, 0x45})) {
        return fail("r14_narrow_user_param_return: 被调方未按 2B 读短整数形参");
    }

    auto main_code = c95_generate(program, 1, {});
    if (!main_code.ok()) return main_code.status();
    const auto& code = main_code.value();
    // 两个实参各一次归一化 + 返回值一次 = 至少 2 次 and（字节）。
    if (r14_count_bytes(code, kR14AndEaxFF) < 2) {
        return fail("r14_narrow_user_param_return: 字节实参/返回未零扩展");
    }
    if (r14_count_bytes(code, kR14MovsxEaxAx) < 1) {
        return fail("r14_narrow_user_param_return: 短整数实参未符号扩展");
    }
    return {};
}

// 数组元素 ALL 消费：文本元素直接转移（无 MMalloc）；数值元素完整 dt
// 分派（Byte/Short/Int/Long/Float/Double）；Long 元素写 8B。
Status test_r13_n5_array_all_dispatch() {
    const std::uint32_t kTextArr = 0x25E03001u;
    const std::uint32_t kIntArr = 0x25E03002u;
    const std::uint32_t kLongArr = 0x25E03003u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    const auto array_decl = [&](std::uint32_t tag, std::uint32_t type,
                                const char* name) {
        ast::VarDecl decl = w17_var_decl(builder, tag, type, name);
        decl.dims = 1;
        std::uint32_t lens[1] = {0};
        decl.dim_lens = builder.add_dim_lens(lens);
        return decl;
    };
    program.vars.push_back(array_decl(kTextArr, kC95Text, "ta"));
    program.vars.push_back(array_decl(kIntArr, kC95Int, "ia"));
    program.vars.push_back(array_decl(kLongArr, kR13Long, "la"));
    const std::uint32_t kTextCallee = 0x04E03001u;
    program.methods.push_back(c95_all_callee(
        builder, kTextCallee, w25_text_literal(builder, "X")));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w17_double_literal(builder, 100.0)));
    const ast::ExprId text_all = w50_user_call(builder, kTextCallee, 0, {});
    const ast::ExprId num_all = w50_user_call(builder, kC95Callee, 0, {});
    const auto element = [&](std::uint32_t tag) {
        return w22_index_const(builder, w17_variable(builder, tag), 1);
    };
    const auto assign = [&](std::uint32_t tag, ast::ExprId value) {
        ast::Stmt stmt;
        stmt.kind = ast::StmtKind::Assign;
        stmt.expr_a = element(tag);
        stmt.expr_b = value;
        return builder.add_stmt(stmt);
    };
    program.methods.push_back(c95_main(
        builder,
        {assign(kTextArr, text_all), assign(kIntArr, num_all),
         assign(kLongArr, num_all)},
        ast::Range{local_index, 3}));
    auto main = c95_generate(program, 2, {});
    if (!main.ok()) return main.status();
    const auto& code = main.value();
    if (!w25_has_fixup(code, "_krnl_MReportError") ||
        !w25_has_u32(code, kC95Double)) {
        return fail("r13_n5_array_all_dispatch: 缺少数值元素 dt 分派");
    }
    // 文本元素 ALL 直接转移：不应有深拷贝。R15-1 后动态文本局部数组
    // （`文本型,"0"`）序言固定 `MMalloc(8)` 建 [1][0] 空块（ECL emptytxt），
    // 因此允许且仅允许这 1 个分配点。
    std::size_t malloc_sites = 0;
    for (const codegen::GlobalFixup& fixup : code.fixups) {
        if (fixup.symbol == "_krnl_MMalloc") ++malloc_sites;
    }
    if (malloc_sites > 1) {
        return fail("r13_n5_array_all_dispatch: 文本/数值元素不应深拷贝"
                    " (MMalloc 调用点 " +
                    std::to_string(malloc_sites) + ")");
    }
    return {};
}

// 批 101c：默认复刻 ECL（Double 返回仍写 EDX:EAX，只省略 ECX(dt)；
// ECL p14 `mov edx,0x400c0000` 必须保留）；`--strict-all-return` 补 ECX。
Status test_r13_n5_compat_double_keeps_edx() {
    struct Case {
        bool strict;
        bool want_edx;
        bool want_dt;
        const char* name;
    };
    static const std::uint8_t kMovEdxEsp4[] = {0x8B, 0x54, 0x24, 0x04};
    static const std::uint8_t kMovEcxDouble[] = {0xB9, 0x01, 0x06,
                                                 0x00, 0x80};
    const Case cases[] = {
        {false, true, false, "default-ecl"},
        {true, true, true, "strict"},
    };
    for (const Case& item : cases) {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        program.methods.push_back(c95_all_callee(
            builder, kC95Callee, w17_double_literal(builder, 3.5)));
        codegen::MethodCodegenOptions options;
        options.strict_all_return = item.strict;
        auto callee = c95_generate(program, 0, options);
        if (!callee.ok()) return callee.status();
        const auto& code = callee.value();
        const bool has_edx =
            std::search(code.code.begin(), code.code.end(), kMovEdxEsp4,
                        kMovEdxEsp4 + 4) != code.code.end();
        const bool has_dt =
            std::search(code.code.begin(), code.code.end(), kMovEcxDouble,
                        kMovEcxDouble + 5) != code.code.end();
        if (has_edx != item.want_edx || has_dt != item.want_dt) {
            return fail(std::string("r13_n5_compat_double_keeps_edx[") +
                        item.name + "]: edx=" + std::to_string(has_edx) +
                        " dt=" + std::to_string(has_dt));
        }
    }
    return {};
}

// R13-6 P2：未知 DLL 形参类型（陈旧模块 TAG 0x41C61C31）诊断必须按
// 8 位十六进制输出，不能把十进制值冠以 0x（旧输出 0x1103502385）。
Status test_r13_p2_dll_unknown_type_hex() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kStaleType = 0x41C61C31u;
    constexpr std::uint32_t kMethodTag = 0x04D60001u;
    constexpr std::uint32_t kOwner = 0x09D60001u;
    constexpr std::uint32_t kDllTag = 0x0AD60001u;
    constexpr std::uint32_t kParamTag = 0x25D60001u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kParamTag, kStaleType, "p"));
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("foo");
    dll.dll_name = builder.intern("kernel32");
    dll.func_name = builder.intern("lstrlenA");
    dll.ret_type = kInt;
    dll.params = ast::Range{0, 1};
    program.dlls.push_back(dll);
    ast::Assembly assembly;
    assembly.name = builder.intern("dlltype");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    {
        ast::Ref ref;
        ref.kind = ast::RefKind::Dll;
        ref.tag = kDllTag;
        ref.name = builder.intern("foo");
        ref.bound = 1;
        call.ref = builder.add_ref(ref);
        call.kids = builder.add_expr_children(
            std::vector<ast::ExprId>{w25_text_literal(builder, "x")});
    }
    ast::Method method;
    method.name = builder.intern("测试");
    method.tag = kMethodTag;
    method.owner = kOwner;
    method.params = ast::Range{0, 1};
    method.body = w17_block(builder, {builder.add_stmt(call)});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dll_calls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dll_calls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (generated.ok()) {
        return fail("r13_p2_dll_unknown_type_hex: 未知类型参数未报错");
    }
    const std::string message = generated.status().message();
    if (message.find("0x41C61C31") == std::string::npos ||
        message.find("0x1103502385") != std::string::npos) {
        return fail("r13_p2_dll_unknown_type_hex: 诊断未用十六进制: " +
                    message);
    }
    return {};
}

// R22-R4：字节集元素 `b[i]` 作 DLL `参考` 实参。plan_dll_argument 的
// validate_dll_lvalue 与发射侧 emit_lvalue_address 都必须按 kDtBin 接受
// 单字节元素（最小样本 tmp/r22-r4/probe_refbin）。
Status test_r22r4_byteset_reference_argument() {
    constexpr std::uint32_t kBin = 0x80000005u;
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kLocal = 0x255E0A01u;
    constexpr std::uint32_t kParam1 = 0x255E0A02u;
    constexpr std::uint32_t kParam2 = 0x255E0A03u;
    constexpr std::uint32_t kDllTag = 0x0A5E0A01u;
    constexpr std::uint32_t kMethodTag = 0x045E0A01u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kLocal, kBin, "b"));
    program.vars.push_back(w50_param(builder, kParam1, kInt, "p1", 2u));  // 参考
    program.vars.push_back(w50_param(builder, kParam2, kInt, "p2", 2u));  // 参考
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("SwapBytes");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@swap_bytes");
    dll.ret_type = kInt;
    dll.params = ast::Range{static_cast<std::uint32_t>(program.vars.size()) - 2,
                            2};
    program.dlls.push_back(dll);

    const auto index_of = [&builder](ast::ExprId base, std::uint32_t index) {
        ast::Expr expr;
        expr.kind = ast::ExprKind::Index;
        expr.expr_a = base;
        expr.u8a = static_cast<std::uint8_t>(ast::IndexKind::Const);
        expr.u32a = index;
        return builder.add_expr(expr);
    };
    ast::Method method;
    method.name = builder.intern("传元素");
    method.tag = kMethodTag;
    method.locals = ast::Range{0, 1};
    const ast::ExprId byteset = w17_variable(builder, kLocal);
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {index_of(byteset, 1), index_of(byteset, 2)})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("r22r4_byteset_reference_argument: " +
                    generated.status().message());
    }
    if (generated.value().dll_calls != 1) {
        return fail("r22r4_byteset_reference_argument: DLL 调用点计数不正确");
    }
    return {};
}

// R22-R4：局部 TAG 在槽/全局/self 字段均无声明时，数组引用解析应报
// “引用了未声明变量”并带方法名/局部 TAG，而不是笼统的
// “array variable not in layout”（杂项_epk.e `Arr` 0x250252AB）。
Status test_r22r4_undeclared_local_array_diagnostic() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kMethodTag = 0x040252A0u;
    constexpr std::uint32_t kArrTag = 0x250252ABu;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    ast::Ref ref;
    ref.kind = ast::RefKind::Variable;
    ref.tag = kArrTag;
    ref.name = builder.intern("Arr");
    ref.bound = 1;
    ast::Expr base_expr;
    base_expr.kind = ast::ExprKind::RefExpr;
    base_expr.ref = builder.add_ref(ref);
    const ast::ExprId base = builder.add_expr(base_expr);

    ast::Expr index_expr;
    index_expr.kind = ast::ExprKind::Index;
    index_expr.expr_a = base;
    index_expr.u8a = static_cast<std::uint8_t>(ast::IndexKind::Const);
    index_expr.u32a = 1;
    const ast::ExprId index = builder.add_expr(index_expr);

    ast::Method method;
    method.name = builder.intern("模块化_oriJson2SA_添加随附单证信息");
    method.tag = kMethodTag;
    method.ret_type = kInt;
    method.body = w17_block(builder, {w17_return(builder, index)});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value());
    if (generated.ok()) {
        return fail("r22r4_undeclared_local_array: 未声明局部数组未报错");
    }
    const std::string message = generated.status().message();
    if (message.find("未声明变量") == std::string::npos ||
        message.find("\"Arr\"") == std::string::npos ||
        message.find("0x250252AB") == std::string::npos ||
        message.find("模块化_oriJson2SA_添加随附单证信息") == std::string::npos ||
        message.find("array variable not in layout") != std::string::npos) {
        return fail("r22r4_undeclared_local_array: 诊断不精确: " + message);
    }
    return {};
}

// ---------- C34-1：数据型属性项 flags ----------


namespace {
codegen::StaticLibraryInfo r34_props_library() {
    codegen::StaticLibraryInfo lib;
    lib.short_name = "props";
    lib.interface_prefix = "props";
    lib.type_count = 2;
    lib.types.resize(2);
    // 类型 0：2 个属性，flags = ud_type | state<<16（ECL eDB 实测值）。
    lib.types[0].name = "属性类型";
    lib.types[0].eg_name = "PropType";
    lib.types[0].property_count = 2;
    lib.types[0].property_flags = {0x000003E9u, 0x000403EDu};
    // 类型 1：property_count 与 flags 长度不一致，缺失项补 0。
    lib.types[1].name = "缺项类型";
    lib.types[1].eg_name = "Missing";
    lib.types[1].property_count = 3;
    lib.types[1].property_flags = {0x000007D1u};
    return lib;
}
}  // namespace


// 属性项 20B：+0x0C = flags，其余（前 12B、+0x10）为 0；
// property_count==0 时 +0x28 保持 0 且无 property 重定位（C28 已覆盖）。
Status test_r34_typeinfo_property_flags() {
    std::size_t checks = 0;
    std::vector<codegen::StaticLibraryInfo> libraries;
    libraries.push_back(r34_props_library());
    const std::vector<std::uint32_t> used = {0x00010002u, 0x00010001u};
    std::vector<codegen::TypeInfoRelocation> relocations;
    auto built = codegen::build_used_type_table(
        libraries, used, {}, &relocations, nullptr);
    if (!built.ok()) return built.status();
    const auto& table = built.value();
    if (auto status = count_u64(checks, table.typeinfos.size(), 2u * 56u,
                                "r34 typeinfos size");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, relocations.size(), 2,
                                "r34 property relocation count");
        !status.ok()) {
        return status;
    }
    const std::size_t entry0 = 0;
    const std::size_t entry1 = 56;
    if (auto status = count_u64(
            checks, c28_read_u32(table.typeinfos, entry0 + 0x24), 2,
            "r34 entry0 property count");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(
            checks, relocations[0].index, 0, "r34 entry0 relocation index");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks,
                                relocations[0].relocate_property ? 1u : 0u,
                                1u, "r34 entry0 relocate property");
        !status.ok()) {
        return status;
    }
    const std::size_t props0 =
        c28_read_u32(table.typeinfos, entry0 + 0x28);
    if (props0 + 2 * 20 > table.typeinfos_extra.size()) {
        return fail("r34: entry0 属性表越界");
    }
    for (std::size_t i = 0; i < 2; ++i) {
        const std::size_t base = props0 + i * 20;
        for (std::size_t b = 0; b < 12; ++b) {
            if (table.typeinfos_extra[base + b] != 0) {
                return fail("r34: 属性项前缀未清零");
            }
        }
        const std::uint32_t expected = i == 0 ? 0x000003E9u : 0x000403EDu;
        if (auto status = count_u64(
                checks, c28_read_u32(table.typeinfos_extra, base + 0x0C),
                expected, "r34 entry0 property flags");
            !status.ok()) {
            return status;
        }
        if (auto status = count_u64(
                checks, c28_read_u32(table.typeinfos_extra, base + 0x10), 0,
                "r34 entry0 property pick");
            !status.ok()) {
            return status;
        }
    }
    // 类型 1：3 个属性项，flags 依次 0x7D1 / 0 / 0。
    if (auto status = count_u64(
            checks, c28_read_u32(table.typeinfos, entry1 + 0x24), 3,
            "r34 entry1 property count");
        !status.ok()) {
        return status;
    }
    const std::size_t props1 =
        c28_read_u32(table.typeinfos, entry1 + 0x28);
    if (props1 + 3 * 20 > table.typeinfos_extra.size()) {
        return fail("r34: entry1 属性表越界");
    }
    const std::uint32_t expected1[3] = {0x000007D1u, 0, 0};
    for (std::size_t i = 0; i < 3; ++i) {
        if (auto status = count_u64(
                checks,
                c28_read_u32(table.typeinfos_extra, props1 + i * 20 + 0x0C),
                expected1[i], "r34 entry1 property flags");
            !status.ok()) {
            return status;
        }
    }
    return {};
}

// p2-props 的 typeinfos/typeinfos_extra 必须与 ECL 保留 OBJ 逐字节相同。
// 依赖本机 eDB.fne；缺失时跳过（与其它 eDB 用例口径一致）。
Status test_r34_p2_typeinfos_extra_ecl() {
    auto eDB = libmeta::load_library("eDB");
    if (!eDB.ok()) return {};  // 本机无 eDB：跳过
    const std::string root = w16_repo_root();
    if (root.empty()) return {};
    const std::string fixture = common::path_join(
        root, common::path_join(
                  "tests", common::path_join(
                               "fixtures", "r34-get-object-type")));
    const std::string golden = common::path_join(fixture, "golden");
    const std::string typeinfos_path = common::path_join(
        golden, "p2-props.ecl.typeinfos.bin");
    const std::string extra_path = common::path_join(
        golden, "p2-props.ecl.typeinfos_extra.bin");
    if (!common::path_exists(typeinfos_path) ||
        !common::path_exists(extra_path)) {
        return fail("r34_p2_typeinfos_extra_ecl: 缺少 golden fixture");
    }
    auto libraries = codegen::load_static_libraries(
        {"krnln", "eDB"}, "C:\\", link::default_target_profile(), true);
    if (!libraries.ok()) {
        return fail("r34_p2_typeinfos_extra_ecl: 加载库失败: " +
                    libraries.status().to_string());
    }
    // 数据库连接 / 记录集（eDB 局部下标 0/1 → 全局类型码 0x00020001/2）。
    const std::vector<std::uint32_t> used = {0x00020001u, 0x00020002u};
    auto built = codegen::build_used_type_table(
        libraries.value().libraries, used, {}, nullptr, nullptr);
    if (!built.ok()) return built.status();
    auto expected_typeinfos = common::read_all(typeinfos_path);
    auto expected_extra = common::read_all(extra_path);
    if (!expected_typeinfos.ok()) return expected_typeinfos.status();
    if (!expected_extra.ok()) return expected_extra.status();
    std::size_t checks = 0;
    if (auto status = count_bytes(checks, built.value().typeinfos,
                                  expected_typeinfos.value(),
                                  "r34 p2 typeinfos ecl bytes");
        !status.ok()) {
        return status;
    }
    if (auto status = count_bytes(checks, built.value().typeinfos_extra,
                                  expected_extra.value(),
                                  "r34 p2 typeinfos_extra ecl bytes");
        !status.ok()) {
        return status;
    }
    return {};
}

// W35a 回归（2026-11-23）：文本比较的 owned 临时串释放必须落在**本侧**。
// 缺陷：emit_text_compare 在调用 helper 后把栈上的左/右保存槽读反，
//   `f(..) ＝ 变量` 释放的是右侧借用变量（变量槽指向已释放块 → UAF，
//   自举窗口 t2e 崩溃根因）；`变量 ＝ f(..)` 释放左侧变量。
// 判据（JIT）：`("AAA" ＋ "BBB") ＝ "AAABBB"` 与镜像形态只应 free 拼接
// 产生的堆临时串（_krnl_MMalloc），econst 常量区命中必须为 0。
namespace {
ast::ExprId w35a_concat_compare(ast::AstBuilder& builder,
                                bool owned_on_left) {
    constexpr std::uint16_t kAdd = 19;
    constexpr std::uint16_t kEq = 38;
    const ast::ExprId left = w25_text_literal(builder, "AAA");
    const ast::ExprId right = w25_text_literal(builder, "BBB");
    const ast::ExprId concat = w17_binary(builder, kAdd, left, right);
    const ast::ExprId literal = w25_text_literal(builder, "AAABBB");
    return owned_on_left ? w17_binary(builder, kEq, concat, literal)
                         : w17_binary(builder, kEq, literal, concat);
}

Status w35a_run_compare(bool owned_on_left) {
    if (sizeof(void*) != 4) return {};
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kOwner = 0x095F2A01u;
    constexpr std::uint32_t kMethod = 0x045F2A01u;
    const std::string label = owned_on_left
                                  ? "w35a_text_compare_owned_operand_only(left)"
                                  : "w35a_text_compare_owned_operand_only(right)";
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::Assembly assembly;
    assembly.name = builder.intern("W35aCompare");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method method;
    method.name = builder.intern("比较");
    method.tag = kMethod;
    method.owner = kOwner;
    method.ret_type = kInt;
    method.body = w17_block(
        builder,
        {w17_return(builder, w35a_concat_compare(builder, owned_on_left))});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::MethodCodegenOptions options;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) return generated.status();
    W17JitMemory memory;
    if (auto status = w17_prepare(generated.value(), layout.value(), memory);
        !status.ok()) {
        return status;
    }
    for (std::vector<std::uint8_t>& constant : memory.constants) {
        w17_jit_add_constant_zone(constant.data(), constant.size());
    }
    const std::int32_t frees_before = g_w17_free_count;
    const std::int32_t constants_before = g_w17_constant_free_hits;
    g_w17_last_free_pointer = nullptr;
    const int result = ecxx_jit_invoke0(memory.code);
    const std::int32_t frees = g_w17_free_count - frees_before;
    const std::int32_t constant_hits =
        g_w17_constant_free_hits - constants_before;
    void* const freed_pointer = g_w17_last_free_pointer;
    w17_jit_clear_constant_zones();
    if (result != 1) {
        return fail(label + ": 比较结果应为真（result=" +
                    std::to_string(result) + "）");
    }
    if (frees != 1 || constant_hits != 0 || freed_pointer == nullptr) {
        return fail(label + ": 释放了比较操作数而非 owned 临时串（heap=" +
                    std::to_string(frees) + " econst=" +
                    std::to_string(constant_hits) + "）");
    }
    return {};
}
}  // namespace

// `f(..) ＝ 变量` / `变量 ＝ f(..)`：owned 侧（拼接临时串）释放，
// 借用/常量侧绝不 MFree（防 use-after-free）。
Status test_w35a_text_compare_owned_operand_only() {
    if (auto status = w35a_run_compare(true); !status.ok()) return status;
    return w35a_run_compare(false);
}


// IDE 注释块（块首第二个 u32=0x200000）：块内源码被 `'` 整段注释掉。
// ECL 不为其生成任何指令；ecxx 曾照常发射，被注释的 `判断循环首 (真)`
// 变成真实死循环（zyJson `_StrToLongW` → 接单系统登录卡死）。
namespace {
common::Result<codegen::GeneratedMethod> ict_generate(bool with_loop,
                                                       std::uint32_t flags) {
    constexpr std::uint32_t kOwner = 0x095F2B01u;
    constexpr std::uint32_t kMethodTag = 0x045F2B01u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::Assembly assembly;
    assembly.name = builder.intern("IDEComment");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method method;
    method.name = builder.intern("m");
    method.tag = kMethodTag;
    method.owner = kOwner;
    method.ret_type = 0x80000301u;  // Int
    std::vector<ast::StmtId> body;
    if (with_loop) {
        ast::Stmt loop;
        loop.kind = ast::StmtKind::Loop;
        loop.u16a = 3;  // 判断循环首
        loop.u16b = 4;
        const ast::ExprId cond[] = {w50b_bool_literal(builder, true)};
        loop.kids = builder.add_expr_children(cond);
        ast::NodeExtra extra;
        extra.block_flags = flags;
        loop.extra = builder.add_extra(extra);
        body.push_back(builder.add_stmt(loop));
    }
    body.push_back(w17_return(builder, w17_int_literal(builder, 7)));
    method.body = w17_block(builder, body);
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    return codegen::generate_method_ex(program, program.methods[0],
                                       layout.value(), options);
}
}  // namespace

Status test_ide_commented_block_no_code() {
    auto commented = ict_generate(true, 0x00200000u);
    if (!commented.ok()) return commented.status();
    auto without = ict_generate(false, 0u);
    if (!without.ok()) return without.status();
    if (commented.value().code != without.value().code) {
        return fail("IDE 注释块生成了代码（应与不含该块的方法逐字节相同）");
    }
    // 对照：同样 loop 但未标记注释时必须生成代码，证明上面的相等不是
    // “块根本没被解析进方法体”。
    auto active = ict_generate(true, 0u);
    if (!active.ok()) return active.status();
    if (active.value().code == without.value().code) {
        return fail("对照失败：未注释的判断循环首未生成任何代码");
    }
    return {};
}

}  // namespace detail
}  // namespace ecxx::cli
